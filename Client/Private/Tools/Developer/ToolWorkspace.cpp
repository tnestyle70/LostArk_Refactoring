#include "ToolWorkspace.h"
#include "Client_StdDefines.h"
#include "ActionWorkbenchSessions.h"
#include "Animation_Tool.h"
#include "CameraTool.h"
#include "CharacterPreviewPanel.h"
#include "Effect_Tool.h"
#include "Effect_Tool_V2.h"
#include "MapTool.h"

NS_BEGIN(Client)
// leftDown 값을 m_wasLeftDown에 기록한다.
bool CViewportPickMouse::Detect_LeftPress(bool leftDown)
{
	const bool pressed = leftDown && !m_wasLeftDown;

	m_wasLeftDown = leftDown;

	return pressed;
}

// m_suppressMouse를 false로 되돌린다.
void CViewportPickMouse::Release_IfButtonsUp(bool leftDown, bool rightDown)
{
	if (!leftDown && !rightDown)
	{
		m_suppressMouse = false;
	}
}

// document 값을 m_document에 기록한다.
bool CWorldObjectCatalogSource::Update_IfChanged(
	const CWorldSequenceDocument* document, uint64_t generation, uint32_t revision)
{
	// 판단 1. m_document 갱신에 필요한 m_document의 조건을 먼저 확인한다. m_document == document && m_generation ==
	// generation && m_revision == revision인 경우에는 false를 반환한다.
	if (m_document == document && m_generation == generation && m_revision == revision)
	{
		return false;
	}

	m_document = document;
	m_generation = generation;
	m_revision = revision;

	return true;
}

// m_document를 nullptr로 되돌린다.
void CWorldObjectCatalogSource::Invalidate()
{
	m_document = nullptr;
	m_generation = UINT64_MAX;
}

NS_END

// 입력 device와 context를 mapTool->Initialize에 전달한다. mapTool에 Initialize를 호출해 초기화를 요청한다. 입력에는 device, context를 사용한다.
#ifdef _DEBUG
bool CToolWorkspace::Open_Map(ID3D11Device* device, ID3D11DeviceContext* context)
{
	if (!m_pMapTool)
	{
		auto mapTool = std::make_unique<CMapTool>();

		// 판단 1. m_pMapTool 갱신은 Initialize 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (FAILED(mapTool->Initialize(device, context)))
		{
			return false;
		}

		m_pMapTool = std::move(mapTool);
	}

	m_pMapTool->SetOpen(true);

	return m_pMapTool->IsOpen();
}
#endif

NS_BEGIN(Client)
void CToolWorkspace::Ensure_CharacterPreview(ID3D11Device* device, ID3D11DeviceContext* context)
{
	// 판단 1. m_pCharacterPreviewPanel가 비어 있을 때만 CCharacterPreviewPanel를 만들어 공유 참조로 보관한다.
	if (!m_pCharacterPreviewPanel)
	{
		m_pCharacterPreviewPanel = std::make_shared<CCharacterPreviewPanel>(device, context);
	}
}

// 입력 device와 context를 Ensure_CharacterPreview에 전달한다.
void CToolWorkspace::Ensure_Animation(
	ID3D11Device* device, ID3D11DeviceContext* context, CActionWorkbenchSessions& workbenches)
{
	Ensure_CharacterPreview(device, context);
	workbenches.Ensure_Balance(false);
	workbenches.Ensure_ValtanBoss();

	if (!m_pAnimationTool)
	{
		m_pAnimationTool = std::make_unique<CAnimation_Tool>(
			m_pCharacterPreviewPanel,
			workbenches.Balance(),
			workbenches.ValtanBoss(),
			device,
			context);
	}
}

void CToolWorkspace::Ensure_Effect(ID3D11Device* device, ID3D11DeviceContext* context, CBalanceTool* balance)
{
	// 판단 1. m_pEffectTool가 비어 있을 때만 CEffect_Tool를 만들어 단독 소유한다.
	if (!m_pEffectTool)
	{
		m_pEffectTool = std::make_unique<CEffect_Tool>(device, context, m_pCharacterPreviewPanel, balance);
	}
}

// 입력 device와 context를 Ensure_CharacterPreview에 전달한다.
void CToolWorkspace::Open_EffectV2(
	ID3D11Device* device, ID3D11DeviceContext* context, CKoukuSaydonPresentationPlayer* player)
{
	Ensure_CharacterPreview(device, context);

	if (!m_pEffectToolV2)
	{
		m_pEffectToolV2 = std::make_unique<CEffect_Tool_V2>(device, context);
	}

	m_pEffectToolV2->Configure_AuthoringWorkspace(m_pCharacterPreviewPanel, player);
	m_pEffectToolV2->Activate();
}
NS_END

// 직접 호출 · CDevTool_Manager::Sample_ValtanCinematic(SequencerPreviewSampling.cpp)
// m_pCameraTool가 비어 있을 때만 CCameraTool를 만들어 단독 소유한다.
CCameraTool& CToolWorkspace::Ensure_Camera()
{
	if (!m_pCameraTool)
	{
		m_pCameraTool = std::make_unique<CCameraTool>();
	}

	return *m_pCameraTool;
}

NS_BEGIN(Client)
// 입력 player를 m_pEffectTool->Set_AuthoringPlayer에 전달한다.
void CToolWorkspace::Set_AuthoringPlayer(CKoukuSaydonPresentationPlayer* player)
{
	if (m_pEffectTool)
	{
		m_pEffectTool->Set_AuthoringPlayer(player);
	}

	if (m_pEffectToolV2)
	{
		m_pEffectToolV2->Set_AuthoringPlayer(player);
	}
}

// m_pCameraTool에 On_LevelChanged를 호출해 레벨 전환을 통지한다.
void CToolWorkspace::Release_PreviousLevelBindings()
{
	if (m_pCameraTool)
	{
		m_pCameraTool->On_LevelChanged();
	}

	if (m_pEffectToolV2)
	{
		m_pEffectToolV2->On_LevelChanged();
	}
}

// m_pCharacterPreviewPanel에 On_LevelChanged를 호출해 레벨 전환을 통지한다.
void CToolWorkspace::Sync_ActiveLevel()
{
	if (m_pCharacterPreviewPanel)
	{
		m_pCharacterPreviewPanel->On_LevelChanged();
	}

	if (m_pAnimationTool)
	{
		m_pAnimationTool->On_LevelChanged();
	}
}

void CToolWorkspace::Release_Animation()
{
	m_pAnimationTool.reset();
}

// m_pEffectTool, m_pEffectToolV2의 참조를 해제한다.
void CToolWorkspace::Release_Effects()
{
	m_pEffectTool.reset();
	m_pEffectToolV2.reset();
}

void CToolWorkspace::Release_CharacterPreview()
{
	// 판단 1. m_pCharacterPreviewPanel의 참조를 해제한다.
	if (m_pCharacterPreviewPanel)
	{
		m_pCharacterPreviewPanel->Release(true);
	}

	m_pCharacterPreviewPanel.reset();
}

// m_pCameraTool, m_pMapTool의 참조를 해제한다.
void CToolWorkspace::Release_CameraAndMap()
{
	m_pCameraTool.reset();
	m_pMapTool.reset();
}
// CToolWorkspace의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CToolWorkspace::CToolWorkspace() = default;
CToolWorkspace::~CToolWorkspace() = default;
NS_END
