// 저작 세션이 소유한 도구의 지연 생성·열기·표시 상태를 한곳에서 조율한다.
// 세션 사이의 연결은 SequencerAuthoring.cpp, Movie 연결은 ClassMovieAuthoring.cpp에 둔다.
#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "ClientPresentationResources.h"
#include "imgui.h"
#include "DevTool_Manager.h"
#include "DeveloperToolRegistry.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "RenderingWorkbench.h"
#include "CharacterPreviewPanel.h"
#include "Animation_Tool.h"
#include "BalanceTool.h"
#include "ValtanBossTool.h"
#include "KoukuSaydonBossTool.h"
#include "ValtanActionWorkbench.h"
#include "KoukuSaydonActionWorkbench.h"
#include "NetworkPlayerCommandSink.h"
#include "NetworkManager.h"
#include "Effect_Tool.h"
#include "Effect_Tool_V2.h"
#include "SequencerTool.h"
#include "WorldObjectTool.h"

#ifdef _DEBUG
#include "MapTool.h"
#include "WorldSceneTool.h"
#include "WorldLevelTool.h"
#include "CameraTool.h"
#endif

// m_Editors.Ensure_HUDLayout에 m_pDevice.Get(), m_pContext.Get()를 인자로 전달한다.
#ifdef _DEBUG
HRESULT CDevTool_Manager::Ready_DebugTools()
{
	Initialize_ProfilerDiagnostics();
	m_Editors.Ensure_HUDLayout(m_pDevice.Get(), m_pContext.Get());

	return S_OK;
}
#endif

HRESULT CDevTool_Manager::Open_DebugTool(DEBUG_TOOL tool)
{
	return Activate_DebugTool(tool, true);
}

HRESULT CDevTool_Manager::Prepare_DebugTool(DEBUG_TOOL tool)
{
	const auto* entry = Find_DeveloperTool(tool);

	if (!entry || !entry->canPrepare)
	{
		return E_INVALIDARG;
	}

	return Activate_DebugTool(tool, false);
}

// 별칭은 부모의 초기화·표시·포커스부터 끝낸 뒤 대상만 선택한다. Prepare는 창과 입력을 변경하지 않는다.
HRESULT CDevTool_Manager::Activate_DebugTool(const DEBUG_TOOL eTool, const bool_t bShowWindow)
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Open");
	const auto* entry = Find_DeveloperTool(eTool);

	// 판단 1. entry의 멤버 activationParent에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!entry)
	{
		return E_INVALIDARG;
	}

	if (entry->activationParent != DEBUG_TOOL::NONE)
	{
		const HRESULT parent = Activate_DebugTool(entry->activationParent, bShowWindow);

		if (!entry->activate)
		{
			return parent;
		}

		// 판단 2. parent의 성공을 전제로 entry->activate이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
		if (FAILED(parent))
		{
			return E_FAIL;
		}

		return bShowWindow ? entry->activate(*this, eTool, true) : S_OK;
	}

	if (!entry->activate)
	{
		return E_INVALIDARG;
	}

	const HRESULT result = entry->activate(*this, eTool, bShowWindow);

	if (FAILED(result) || !bShowWindow)
	{
		return result;
	}

	Set_DebugToolVisible(eTool, true);

	if (entry->takesInput)
	{
		SetInputOwner(eTool);
	}

	RequestFocus(eTool);

	return S_OK;
}

HRESULT CDevTool_Manager::Ensure_AnimationPreview()
{
	// Resources 선택에는 공용 CModel 미리보기 소유자가 필요하지만 이 준비 과정은
	// Animation Tool 창을 표시하거나 포커스를 옮기지 않는다. 명시적인 열기는 Open_DebugTool을 거친다.
	m_ToolWorkspace.Ensure_Animation(m_pDevice.Get(), m_pContext.Get(), m_ActionWorkbenches);

	return S_OK;
}

// Open_DebugTool의 Effect 요청에서 공용 preview와 저장 영수증을 먼저 연결한다.
void CDevTool_Manager::Connect_EffectWorkspace()
{
	// 판단 1. 도구와 callback은 저작 세션 수명을 공유하며, 재호출해도 기존 편집 객체를 재사용한다.
	m_ToolWorkspace.Ensure_CharacterPreview(m_pDevice.Get(), m_pContext.Get());
	m_ActionWorkbenches.Ensure_Balance();
	m_ToolWorkspace.Ensure_Effect(m_pDevice.Get(), m_pContext.Get(), m_ActionWorkbenches.Balance());

	/* Effect 도구가 만들어지기 전에 Save가 끝났을 수 있다. 첫 열기의 정본 새로고침보다
	   먼저 해당 저장 영수증을 넘겨 어떤 저장 결과를 반영할지 고정한다. */
	if (nullptr != m_ActionWorkbenches.Valtan())
	{
		string ExpectedValtanSourceRevision;

		if (m_ActionWorkbenches.Valtan()->Consume_EffectGraphRefreshRequest(ExpectedValtanSourceRevision))
		{
			m_ToolWorkspace.Find_Effect()->Request_ValtanGraphRefresh(ExpectedValtanSourceRevision);
		}
	}

	m_ToolWorkspace.Find_Effect()->Configure_AuthoringWorkspace(m_Presentation.Find_RaidPlayer());
#ifdef _DEBUG
	Connect_EffectMovieEditor();
#endif
	// Effect 도구가 보관하는 provider의 수명은 이 매니저와 도구의 소유 관계를 따른다.
	m_ToolWorkspace.Find_Effect()->Set_KoukuPatternPreviewProvider(
		[this](const string& effectId, EFFECT_TOOL_KOUKU_PATTERN_PREVIEW& context, string& status)
		{
			return On_KoukuPatternPreviewRequested(effectId, context, status);
		});
}

// 미리보기를 요청한 시점의 편집 문서와 선택을 읽는다. 관문/시퀀스를 전환해도 과거 문서 포인터가 남지 않는다.
bool CDevTool_Manager::On_KoukuPatternPreviewRequested(
	const string& effectId, EFFECT_TOOL_KOUKU_PATTERN_PREVIEW& context, string& status)
{
	status.clear();

	const auto* sequencer = m_ActionWorkbenches.Sequencer();
	CKoukuSaydonActionWorkbench* workbench = nullptr;

	if (sequencer && sequencer->Get_SelectedTarget() == COMPOSITION_WORKBENCH_TARGET::SEQUENCE)
	{
		workbench = m_ActionWorkbenches.Sequence();
	}
	else if (sequencer && sequencer->Is_BossSelected())
	{
		workbench = m_ActionWorkbenches.KoukuPattern();
	}

	// 판단 1. workbench의 멤버 Get_Composition에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!workbench || !workbench->Has_Composition())
	{
		return false;
	}

	return CEffect_Tool::Build_KoukuPatternPreviewContext(
		workbench->Get_Composition(),
		workbench->Get_SelectedPatternId(),
		workbench->Get_SelectedPresentationOccurrenceId(),
		effectId,
		context,
		status);
}

// 호출 위치 · CDevTool_Manager::Activate_DebugTool
void CDevTool_Manager::Set_DebugToolVisible(const DEBUG_TOOL eTool, const bool_t bVisible)
{
	if (eTool == DEBUG_TOOL::WORLD_OBJECT || eTool == DEBUG_TOOL::SEQUENCER_BENCHMARK)
	{
		if (bVisible && m_ActionWorkbenches.Sequencer())
		{
			m_ActionWorkbenches.Sequencer()->Open(
				eTool == DEBUG_TOOL::WORLD_OBJECT ? COMPOSITION_WORKBENCH_TARGET::WORLD_OBJECT
												  : COMPOSITION_WORKBENCH_TARGET::SEQUENCE);
		}

		if (bVisible || IsWindowVisible(eTool))
		{
			Set_DebugToolVisible(DEBUG_TOOL::SEQUENCER, bVisible);
		}

		return;
	}

	const DEBUG_TOOL eCanonicalTool = SetWindowVisibility(eTool, bVisible);

	if (eCanonicalTool == DEBUG_TOOL::NONE)
	{
		return;
	}

	if (!bVisible)
	{
		// 판단 1. DEBUG_TOOL::SEQUENCER 상태에 들어온 경우의 동작은 Stop_CompositionPreview 호출로 처리한다.
		if (eCanonicalTool == DEBUG_TOOL::SEQUENCER)
		{
			if (m_ActionWorkbenches.Sequencer())
			{
				m_ActionWorkbenches.Sequencer()->Deactivate();
			}

			Stop_CompositionPreview(m_AuthoringPreview.Get_Owner());

			if (InputOwner() == DEBUG_TOOL::WORLD_OBJECT || InputOwner() == DEBUG_TOOL::SEQUENCER_BENCHMARK)
			{
				SetInputOwner(DEBUG_TOOL::NONE);
			}
		}

		if (eCanonicalTool == DEBUG_TOOL::SEQUENCER || eCanonicalTool == DEBUG_TOOL::SEQUENCER_BENCHMARK)
		{
			Stop_CompositionPreview(eCanonicalTool);
		}

		if (eCanonicalTool == DEBUG_TOOL::WORLD_OBJECT && m_pWorldObjectTool)
		{
			m_pWorldObjectTool->Deactivate();
		}

		if (InputOwner() == eCanonicalTool)
		{
			SetInputOwner(
				eCanonicalTool == DEBUG_TOOL::EFFECT && Is_EffectSequencerVisible() ? DEBUG_TOOL::SEQUENCER
																					: DEBUG_TOOL::NONE);
		}

		if (PendingFocus() == eCanonicalTool)
		{
			RequestFocus(DEBUG_TOOL::NONE);
		}

		// 판단 2. Hide와 Close All은 해당 Effect preview를 해제하고 저작 세션이 소유한 편집 draft는 보존한다.
		if (DEBUG_TOOL::EFFECT == eCanonicalTool && !Is_EffectSequencerVisible() && m_ToolWorkspace.Find_Effect())
		{
			m_ToolWorkspace.Find_Effect()->Deactivate_AuthoringWorkspace();
		}
		else if (DEBUG_TOOL::EFFECT_V2 == eCanonicalTool && m_ToolWorkspace.Find_EffectV2())
		{
			m_ToolWorkspace.Find_EffectV2()->Deactivate();
		}
#ifdef _DEBUG
		if (DEBUG_TOOL::MAP == eCanonicalTool && nullptr != m_ToolWorkspace.Find_Map())
		{
			m_ToolWorkspace.Find_Map()->SetOpen(false);
		}
		else if (DEBUG_TOOL::WORLD_SCENE == eCanonicalTool && m_pWorldSceneTool)
		{
			m_pWorldSceneTool->Hide();
		}
		else if (DEBUG_TOOL::CAMERA == eCanonicalTool && nullptr != m_ToolWorkspace.Find_Camera())
		{
			m_ToolWorkspace.Find_Camera()->Deactivate();
		}
#endif
	}
}

void CDevTool_Manager::Hide_AllDebugTools()
{
	for (size_t iTool = static_cast<size_t>(DEBUG_TOOL::NONE) + 1u; iTool < static_cast<size_t>(DEBUG_TOOL::COUNT);
		 ++iTool)
	{
		const DEBUG_TOOL eTool = static_cast<DEBUG_TOOL>(iTool);

		Set_DebugToolVisible(eTool, false);
	}

	m_strToolStatus = "All authoring windows hidden; domain drafts remain owned by their tools.";
}
