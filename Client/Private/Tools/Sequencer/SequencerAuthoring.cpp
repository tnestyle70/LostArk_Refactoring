// 개발 도구의 공용 시퀀서 세션에 앱의 월드·미리보기·서버 승인 명령을 연결한다.
// WinSock 선언을 Windows 계열 헤더보다 먼저 준비하고 ImGui 입력 타입을 이어서 읽는다.
#include "Client_StdDefines.h"
#include <WinSock2.h>
#include "ClientPresentationResources.h"
#include "KoukuRaidPlaybackSession.h"
#include "imgui.h"
#include "DevTool_Manager.h"
#include "ActionWorkbenchSessions.h"

// 공용 shell과 보스·캐릭터·Object 편집 세션의 생성 및 연결 계약이다.
#include "SequencerTool.h"
#include "ValtanActionWorkbench.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "CharacterActionWorkbench.h"
#include "WorldObjectTool.h"
#include "Animation_Tool.h"
#include "BalanceTool.h"
#include "ValtanBossTool.h"
#include "CharacterPreviewPanel.h"

// Character 세션의 이펙트 편집기와 공유 리소스 분류를 기존 소유자에 연결한다.
#include "Effect_Tool.h"
#include "Effect_Tool_V2.h"
#include "EffectAuthoringSequencer.h"
#include "EffectResourceCatalog.h"

// 현재 Level의 배치 정책을 조회하고 MapTool에 같은 편집 세션을 차용해 준다.
#include "MapTool.h"

NS_BEGIN(Client)

// 공용 preview 기반과 세션을 준비한다.
// 직접 호출 · CDevTool_Manager::Activate_DebugTool(DeveloperToolLifecycle.cpp)
HRESULT CDevTool_Manager::Configure_SequencerWorkspace(const bool_t bShowWindow)
{
	// 판단 1. 창을 보이는 요청에만 기존 선택·열기 정책을 적용한다.
	if (FAILED(Ensure_AnimationPreview()))
	{
		return E_FAIL;
	}

	// 시퀀서 상태와 편집기는 한 도메인이 소유하고 저작 도구에는 차용 포인터만 건넨다.
	m_ActionWorkbenches.Ensure_Valtan(m_ToolWorkspace.Find_Animation());
	Ensure_KoukuPatternSession();

	if (!m_pWorldObjectTool)
	{
		m_pWorldObjectTool = make_unique<CWorldObjectTool>();
		Connect_WorldObjectCompositionCallbacks();
	}

	if (!m_ActionWorkbenches.Sequence())
	{
		m_ActionWorkbenches.Ensure_Sequence();
		m_WorldObjectCatalogSource.Invalidate();
	}

	Ensure_CharacterCompositionSession();

	const bool firstOpen = !m_ActionWorkbenches.Sequencer();

	if (firstOpen)
	{
		m_ActionWorkbenches.Ensure_Sequencer(m_pWorldObjectTool.get());
		Connect_SequencerMovieCallbacks();

		/* Map Tool의 통합 컷신 화면도 같은 Sequence 세션을 프레임 동안 차용한다.
		   별도 소유자나 문서 복사본을 만들지 않는다. */
		if (m_ToolWorkspace.Find_Map())
		{
			m_ToolWorkspace.Find_Map()->Set_SequenceCompositionSession(m_ActionWorkbenches.Sequence());
			/* Valtan Area에는 발탄 Workbench를 연결한다. Sequence 세션은
			   KoukuSaydon composition을 읽으므로 발탄 문서의 편집 세션으로 대체하지 않는다. */
			m_ToolWorkspace.Find_Map()->Set_ValtanCompositionSession(m_ActionWorkbenches.Valtan());
		}

		if (m_ToolWorkspace.Find_Map())
		{
			m_ToolWorkspace.Find_Map()->Set_ObjectCompositionSession(m_pWorldObjectTool.get());
		}

		m_ActionWorkbenches.Sequencer()->Set_AuthoringCommands(*this);
	}

	if (bShowWindow)
	{
		m_ActionWorkbenches.Open_SequencerForLevel(firstOpen);
	}

	return S_OK;
}

// Object 저장으로 패턴 편집기가 먼저 생겨도 같은 입장·미리보기 연결을 사용한다.
void CDevTool_Manager::Ensure_KoukuPatternSession()
{
	if (m_ActionWorkbenches.KoukuPattern())
	{
		return;
	}

	m_ActionWorkbenches.Ensure_KoukuPattern();
	Connect_CompositionServices(m_ActionWorkbenches.CompositionWorkbench());
	m_WorldObjectCatalogSource.Invalidate();
}

// 같은 워크벤치의 두 문서가 요청 시점의 실제 모델과 카메라를 조회한다.
void CDevTool_Manager::Connect_CompositionServices(CKoukuCompositionWorkbench& workbench)
{
	// 패턴과 Sequence는 같은 워크벤치를 빌리므로 문서별로 명령을 중복 등록하지 않는다.
	workbench.Set_AuthoringCommands(*this);
}

// Object 저장 전후에 연결 Composition의 미저장 상태를 확인하고 기존 Reload·Publish 순서를 유지한다.
void CDevTool_Manager::Connect_WorldObjectCompositionCallbacks()
{
	m_pWorldObjectTool->Set_AuthoringCommands(*this);
}

// Character 편집 세션을 처음 만들 때 공유 이펙트 편집기와 자원 열기 명령을 연결한다.
void CDevTool_Manager::Ensure_CharacterCompositionSession()
{
	if (!m_ActionWorkbenches.Character())
	{
		if (!m_ToolWorkspace.Find_Effect())
		{
			m_ToolWorkspace.Ensure_Effect(m_pDevice.Get(), m_pContext.Get(), m_ActionWorkbenches.Balance());
			m_ToolWorkspace.Find_Effect()->Configure_AuthoringWorkspace(m_Presentation.Find_RaidPlayer());
#ifdef _DEBUG
			Connect_EffectMovieEditor();
#endif
		}

		m_ActionWorkbenches.Ensure_Character(
			m_ToolWorkspace.Share_CharacterPreview(),
			m_ToolWorkspace.Find_Effect()->Create_CompositionSequencer("character.actions"),
			m_ToolWorkspace.Find_Animation());
		m_ActionWorkbenches.Character()->Set_AuthoringCommands(*this);
	}
}

bool CDevTool_Manager::Start_SequenceGate(string_view gate, string& status)
{
	return m_KoukuCompletePlay.Try_StartGate(gate, status);
}

void CDevTool_Manager::Change_SequencerTarget(COMPOSITION_WORKBENCH_TARGET target)
{
	Stop_CompositionPreview(m_AuthoringPreview.Get_Owner());

	if (m_ActionWorkbenches.Valtan())
	{
		m_ActionWorkbenches.Valtan()->Set_PreviewOwnerActive(false);
	}

	// 판단 1. COMPOSITION_WORKBENCH_TARGET::EFFECT 상태에 들어온 경우의 동작은 Connect_EffectWorkspace 호출로 처리한다.
	if (target == COMPOSITION_WORKBENCH_TARGET::EFFECT)
	{
		// Character가 먼저 연 경우에도 같은 기본 문서·리소스 트리와 최신 player를 연결한다.
		Connect_EffectWorkspace();
		m_ActionWorkbenches.Sequencer()->Register_Session(COMPOSITION_CATEGORY::EFFECT, m_ToolWorkspace.Find_Effect());
	}

	SetInputOwner(
		target == COMPOSITION_WORKBENCH_TARGET::WORLD_OBJECT
			? DEBUG_TOOL::WORLD_OBJECT
			: (target == COMPOSITION_WORKBENCH_TARGET::SEQUENCE ? DEBUG_TOOL::SEQUENCER_BENCHMARK
																: DEBUG_TOOL::SEQUENCER));
}

bool CDevTool_Manager::Is_ServerPlaybackActive()
{
	const auto* player = m_Presentation.Find_RaidPlayer();

	return (m_pKoukuRaidPlayback && m_pKoukuRaidPlayback->Has_ActiveGate()) ||
		   (player && player->Preview_IsServerClock());
}

shared_ptr<const CWorldSequenceDocument> CDevTool_Manager::Capture_WorldAnimationHistory(bool prepare)
{
	// 판단 1. Capture_TimelineHistory 호출은 Prepare_DebugTool 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (prepare && FAILED(Prepare_DebugTool(DEBUG_TOOL::WORLD_OBJECT)))
	{
		return {};
	}

	return m_pWorldObjectTool ? m_pWorldObjectTool->Capture_TimelineHistory(prepare) : nullptr;
}

bool CDevTool_Manager::Restore_WorldAnimationHistory(
	const shared_ptr<const CWorldSequenceDocument>& expected,
	const shared_ptr<const CWorldSequenceDocument>& desired,
	string& status)
{
	// 판단 1. m_pWorldObjectTool의 멤버 Restore_TimelineHistory에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pWorldObjectTool)
	{
		status = "World animation owner is unavailable. History was preserved.";
		return false;
	}

	return m_pWorldObjectTool->Restore_TimelineHistory(expected, desired, status);
}

bool CDevTool_Manager::Edit_WorldAnimation(const KOUKU_WORLD_ANIMATION_EDIT& edit, string& status)
{
	// 판단 1. m_pWorldObjectTool의 멤버 Edit_AnimationTimeline에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (FAILED(Prepare_DebugTool(DEBUG_TOOL::WORLD_OBJECT)) || !m_pWorldObjectTool)
	{
		status = "World animation owner is unavailable. Existing clips are preserved.";
		return false;
	}

	return m_pWorldObjectTool->Edit_AnimationTimeline(
		edit.instanceId,
		edit.slotId,
		edit.clipName,
		edit.expectedStartMs,
		edit.startMs,
		edit.sourceInMs,
		edit.sourceOutMs,
		status);
}

bool CDevTool_Manager::Save_WorldAnimation(string& status)
{
	// 판단 1. m_pWorldObjectTool의 멤버 Is_Dirty에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pWorldObjectTool)
	{
		status = "World animation draft is unavailable. Save was not completed.";
		return false;
	}

	// Timeline Save는 저작 원본만 저장하며 publish는 별도 명령으로 남긴다.
	const bool saved = !m_pWorldObjectTool->Is_Dirty() || m_pWorldObjectTool->Save_Source(false);
	status = m_pWorldObjectTool->Get_Status();

	if (saved)
	{
		for (auto* owner : {m_ActionWorkbenches.KoukuPattern(), m_ActionWorkbenches.Sequence()})
		{
			if (owner)
			{
				owner->Notify_WorldAnimationSaved();
			}
		}
	}

	return saved;
}

bool CDevTool_Manager::Resolve_PatternModel(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, ANIMATION_BONE_TARGET target, ANIMATION_MODEL_TARGET_VIEW& view)
{
	const auto* player = m_Presentation.Find_RaidPlayer();

	return player && player->Resolve_PatternModelTarget(pattern, target, view);
}

bool CDevTool_Manager::Load_PatternModel(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, string& status)
{
	// 판단 1. Resolve_ActorProfileId 호출은 Find_CharacterPreview 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (FAILED(Ensure_AnimationPreview()) || !m_ToolWorkspace.Find_CharacterPreview())
	{
		status = "Cannot prepare the shared animation preview for bone selection.";
		return false;
	}

	const string asset(CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(pattern.strActorProfileId));

	if (asset.empty() || !m_ToolWorkspace.Find_CharacterPreview()->Select_TargetAsset(asset))
	{
		status = asset.empty() ? "This Pattern has no supported animation model."
							   : m_ToolWorkspace.Find_CharacterPreview()->Get_Status();
		return false;
	}

	status = "Loaded " + asset + ". Choose BODY or WEAPON and the actual anchor bone.";

	return true;
}

bool CDevTool_Manager::Check_LinkedCompositionSave(string& status)
{
	for (auto* editor : {m_ActionWorkbenches.KoukuPattern(), m_ActionWorkbenches.Sequence()})
	{
		// 판단 1. editor의 멤버 Is_PublishRunning에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!editor)
		{
			continue;
		}

		const string owner = editor == m_ActionWorkbenches.KoukuPattern() ? "Pattern" : "Sequence";

		if (editor->Is_PublishRunning())
		{
			status =
				owner +
				" Publish is already running. Wait for it to finish, then retry Object Save. All edits are preserved.";
			return false;
		}

		if (editor->Is_CompositionDirty())
		{
			status =
				"Save " + owner +
				" edits first, including newly created Logic definitions, then retry Object Save. Starting Publish is not required. All edits are preserved.";
			return false;
		}
	}

	return true;
}

bool CDevTool_Manager::Reload_LinkedComposition(bool publishPatterns, string& status)
{
	for (auto* editor : {m_ActionWorkbenches.KoukuPattern(), m_ActionWorkbenches.Sequence()})
	{
		// 판단 1. editor의 멤버 Is_PublishRunning에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!editor)
		{
			continue;
		}

		const string owner = editor == m_ActionWorkbenches.KoukuPattern() ? "Pattern" : "Sequence";

		if (editor->Is_PublishRunning())
		{
			status = "Object is saved; linked reload waits for the running " + owner +
					 " Publish. Retry Object Save after it finishes.";
			return false;
		}

		if (editor->Is_CompositionDirty())
		{
			status = "Object is saved; new " + owner +
					 " edits are preserved. Save them first, then retry Object Save. Starting Publish is not required.";
			return false;
		}
	}

	if (publishPatterns)
	{
		Ensure_KoukuPatternSession();
	}

	for (auto* editor : {m_ActionWorkbenches.KoukuPattern(), m_ActionWorkbenches.Sequence()})
	{
		if (editor && (editor->Has_Composition() || (publishPatterns && editor == m_ActionWorkbenches.KoukuPattern())))
		{
			editor->Notify_WorldAnimationSaved();

			if (!editor->Reload(status))
			{
				return false;
			}
		}
	}

	Refresh_WorldObjectResources();

	if (publishPatterns)
	{
		if (!m_ActionWorkbenches.KoukuPattern()->Publish_AllPatterns(status))
		{
			return false;
		}

		status = "Map applied; linked Pattern publication started. Its status is shown in Composition.";
	}
	else
	{
		status = "Map applied and the linked Sequence source reloaded for the next play.";
	}

	return true;
}

void CDevTool_Manager::Open_CharacterEffectResource(const string& id)
{
	string error;

	if (!CEffectResourceCatalog::Get().Reload_Valtan(error))
	{
		m_strToolStatus = error;
		return;
	}

	auto catalog = CEffectResourceCatalog::Get().Get_Snapshot();

	const auto* entry = catalog ? catalog->Find(id) : nullptr;

	// 판단 1. entry의 멤버 Key에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!entry)
	{
		m_strToolStatus = "Effect resource is not in the active catalog: " + id;
		return;
	}

	if (entry->Key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
	{
		// 판단 2. Open_DebugTool의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 m_ToolWorkspace.Find_Effect을 호출한다.
		if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::EFFECT)))
		{
			(void)m_ToolWorkspace.Find_Effect()->Open_AuthoringResource(entry->Key);
		}
	}
	else if (
		entry->Key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V2_LEAF ||
		entry->Key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V2_GROUP)
	{
		if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::EFFECT_V2)))
		{
			(void)m_ToolWorkspace.Find_EffectV2()->Open_Resource(entry->Key);
		}
	}
	else
	{
		m_strToolStatus = "Effect resource has no supported authoring owner: " + id;
	}
}

NS_END
