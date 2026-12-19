// 발탄 아레나의 입장 준비·복제·프레임 갱신과 레이드 연출·UI·패턴 미리보기 및 종료 정리를 연결한다.

#include <WinSock2.h>
#include "Client_StdDefines.h"
#include <dinput.h>
/* imgui.h의 placement new 도우미 선언을
프로젝트 헤더보다 먼저 읽어야 하므로
Level_CharacterSelect.cpp와 같은 include 순서를 따른다.
Release에서도 이 번역 단위가 사용하는 헤더다. */
#include "imgui.h"
#include "UITextOcclusion.h"
#include "Level_ValtanArena.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "ValtanArenaPresentation.h"
#include "Camera_Free.h"
#ifdef _DEBUG
#include "CameraTool.h"
#include "ClassSelectionTimeline.h"
#endif
#include "Character.h"
#include "CombatHUDViewModel.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "HUDRuntimeView.h"
#include "MvpAwardCatalog.h"
#include "MvpResultView.h"
#include "UILayoutRuntime.h"
#include "UIInputRouter.h"
#include "ItemCatalog.h"
#include "LevelRegistry.h"
#include "LevelTransitionService.h"
#include "ClientWindowDisplay.h"
#include "ClientUIManager.h"
#include "UISoundPlayer.h"
#include "MapAssetRenderUtils.h"
#include "NetworkManager.h"
#include "NetworkPlayerCommandSink.h"
#include "NetworkWorldEntityCommandSink.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "Transform.h"
#include "Valtan.h"
#include "ActorCatalog.h"
#include "Loading_EffectCatalog.h"
#include "Effect_Presentation.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Runtime.h"
#include "ValtanPatternTree.h"
#include "ValtanCinematicEffectLibrary.h"
#include "WorldGameplayDocument.h"
#include "Gameplay/WorldCollisionContract.h"
#include "DataJson.h"
#include "DeployPropObject.h"
#include <cstdio>
#include <cstdlib>

using namespace Client::ValtanArenaPresentation;

using namespace LostArk::Shared;

NS_BEGIN(Client::ValtanArenaPresentation)
f32_t g_ValtanFreeCameraSpeed = CCamera_Free::DEFAULT_ARENA_MOVE_SPEED;

// 환경 설정의 레이드 클리어 시험 모드를 읽어 명시적으로 활성화된 경우인지 확인한다.
bool_t Is_RaidClearTestModeEnabled()
{
	char* value = nullptr;
	size_t valueLength = 0u;

	if (0 != _dupenv_s(&value, &valueLength, RAID_CLEAR_TEST_MODE_ENV))
	{
		return false;
	}

	const bool_t enabled = nullptr != value && 2u == valueLength && '1' == value[0];
	std::free(value);

	return enabled;
}

// std::filesystem::is_regular_file(adjacent) 조건이 맞는 경우 adjacent를 반환한다.
std::filesystem::path Find_ValtanWorldDataFile(const std::filesystem::path& fileName)
{
	wchar_t modulePath[32768]{};
	const DWORD length = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(std::size(modulePath)));

	if (0u == length || length >= std::size(modulePath))
	{
		return {};
	}

	const std::filesystem::path moduleDirectory = std::filesystem::path(modulePath).parent_path();
	const std::filesystem::path adjacent = moduleDirectory / L"DataFiles" / L"World" / fileName;

	// 판단 1. 실행 파일 옆과 그 상위의 데이터 배치를 차례로 확인한다. 작업 디렉터리가 바뀌어도 발탄 아레나가 같은 월드
	// 문서를 찾게 한다.
	if (std::filesystem::is_regular_file(adjacent))
	{
		return adjacent;
	}

	const std::filesystem::path parent = moduleDirectory.parent_path() / L"DataFiles" / L"World" / fileName;

	return std::filesystem::is_regular_file(parent) ? parent : adjacent;
}

// 초기화에 실패한 단계명과 상태를 결합해 디버그 출력에 남기고 E_FAIL을 반환한다.
HRESULT Report_InitFailure(const char_t* pStage, const string& status)
{
	const string detail = string(pStage) + " " + status;

	OutputDebugStringA((detail + "\n").c_str());
	Client::CLevelTransitionService::Report_Recovery(
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_ACTIVATION_LEVEL_CREATE_FAILED,
		"level-valtan.initialize",
		detail,
		E_FAIL);

	return E_FAIL;
}
NS_END

CLevel_ValtanArena* CLevel_ValtanArena::s_pActiveInstance = nullptr;

NS_BEGIN(Client)
// 호출 위치 · CLevel_ValtanArena::Initialize
// m_eRaidPreludeBgmState 값이 nextState와 같은 경우 이 단계에서 반환한다. nextState 값을 m_eRaidPreludeBgmState에 기록한다. CRuntimeAssetRoot::Resolve에 pAssetId를 인자로 전달한다.
void CLevel_ValtanArena::Transition_RaidPreludeBgm(const RAID_PRELUDE_BGM_STATE nextState)
{
	// 판단 1. 전주곡 상태가 그대로면 음원을 다시 시작하지 않는다. 새 상태로 전환할 때만 그 상태의 파일을 확인해 다음
	// 음악으로 넘어간다.
	if (m_eRaidPreludeBgmState == nextState)
	{
		return;
	}

	const wchar_t* pAssetId = nullptr;

	switch (nextState)
	{
	case RAID_PRELUDE_BGM_STATE::M01_PROGRESS:
		pAssetId = VALTAN_BGM_M01_ASSET_ID;
		break;
	case RAID_PRELUDE_BGM_STATE::M04_POST_MINIBOSS:
		pAssetId = VALTAN_BGM_M04_ASSET_ID;
		break;
	case RAID_PRELUDE_BGM_STATE::NONE:
		CGameInstance::Get().Stop_Music();
		m_eRaidPreludeBgmState = nextState;
		return;
	default:
		return;
	}

	m_eRaidPreludeBgmState = nextState;

	const std::filesystem::path musicPath = CRuntimeAssetRoot::Resolve(pAssetId);

	if (musicPath.empty() || !std::filesystem::is_regular_file(musicPath) ||
		FAILED(CGameInstance::Get().Play_Music(musicPath.wstring(), 1.f, true)))
	{
#ifdef _DEBUG
		OutputDebugStringA(
			"[Level_ValtanArena] Prelude BGM transition was isolated because "
			"the runtime WAV could not be played.\n");
#endif
	}
}

// 호출 위치 · CLevel_ValtanArena::Initialize
void CLevel_ValtanArena::Handle_WorldEntityDespawned(const string_view placementId, const string_view archetypeId)
{
	// 판단 1. 가운데 발탄의 제거 응답이 도착해야 대기 중인 디버그 철수가 완료된다. 다른 배치가 사라진 알림으로 보스
	// 제거를 완료 처리하지 않는다.
	if (placementId == "boss.valtan.center" && m_bDebugValtanDespawnPending)
	{
		End_CinematicCamera();
		m_bDebugValtanDespawnPending = false;
		m_iDebugValtanCommandStartedMs = 0u;
		m_LastSourceCinematicInput = {};
		m_SourceDeathInput = {};
		m_bSourceDeathStarted = false;
		m_bSourceDeathFinished = true;
		m_strDebugValtanBossCommandStatus = "Server despawned Valtan; Play Pattern can prepare it again.";
	}

	if (RAID_PRELUDE_BGM_STATE::M01_PROGRESS != m_eRaidPreludeBgmState ||
		VALTAN_STAGE_TWO_ARCHETYPE_ID != archetypeId || 0u != placementId.rfind(VALTAN_STAGE_TWO_PLACEMENT_PREFIX, 0u))
	{
		return;
	}

	/* stage02.miniboss는 루가루 한 마리이며
	ALL_WAVES_CLEARED로 끝난다. 서버가 보낸 신뢰성 있는 제거 통지를
	2스테이지 완료 시점으로 사용한다. 클라이언트 타이머나 위치로 추정하지 않는다. */
	Transition_RaidPreludeBgm(RAID_PRELUDE_BGM_STATE::M04_POST_MINIBOSS);
}

NS_END

// 시네마틱·워크벤치·배치 미리보기 등이 현재 소품을 사용 중인지 검사한다. 구조 변경이 안전하지 않으면 사유를 반환한다.
#ifdef _DEBUG
bool_t CLevel_ValtanArena::Can_ChangeMapAuthoringStructure(string& outReason) const
{
	if (m_SourceCinematicPlayer.Has_ActiveInstances() || m_bCinematicCameraApplied ||
		m_ActionWorkbenchCinematicPlayer.Has_ActiveInstances() || m_EffectCinematicEditorPlayer.Has_ActiveInstances() ||
		m_MapAssetManager.Has_DebugPlacementPreview() || m_PendingWorkbenchDestruction.has_value() ||
		m_ActionWorkbenchDestruction.Get_Runtime().Is_Staged() ||
		m_WorldDestructionDebrisPresentationRuntime.Get_ActiveActorCount() > 0u)
	{
		outReason = "Stop cinematic/destruction previews and restore map overrides before editing Valtan objects.";
		return false;
	}

	// 판단 1. m_DeployRuntime.Get_Entries()의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& entry : m_DeployRuntime.Get_Entries())
	{
		if (entry.object &&
			(entry.object->Is_AnimationAuthoringPreviewActive() || entry.object->Is_PhysicsPreviewActive() ||
			 entry.object->Is_DebrisPreviewActive() || entry.object->Is_DestructionDebrisPresentationActive() ||
			 entry.object->Is_TransientDestructionSuppressed()))
		{
			outReason =
				"A Deploy animation or destruction presentation owns the live prop; stop it before changing map structure.";
			return false;
		}
	}

	return true;
}

// 가상 호출 경로 · IMapAuthoringHost::Make_MapAuthoringTargets(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
CWorldSequencePlayer::TARGET_SET CLevel_ValtanArena::Make_MapAuthoringTargets()
{
	return SourceCinematicTargets();
}
#endif

NS_BEGIN(Client)
void CLevel_ValtanArena::Update(f32_t fTimeDelta)
{
	__super::Update(fTimeDelta);

	if (SERVER_WORLD_TRANSFER_PUMP_RESULT::NONE !=
		CLevelTransitionService::Pump_ServerApprovedWorldTransfer(LEVEL::VALTAN_ARENA))
	{
#ifdef _DEBUG
		End_ReferenceCamera(false);
#endif
		End_CinematicCamera();
		return;
	}

	Update_MapPresentation(fTimeDelta);

	if (!Update_Replication())
	{
		return;
	}

	// 응답이 늦게 온 경우에도 큐를 비우고, 송신 대기 중에는 결과가 없는 프레임에도 재시도·기한을 검사한다.
	const auto& network = CNetworkManager::Get();

	if (m_PendingTestRequest.Is_Active() || network.Has_ValtanTestResults())
	{
		Update_TestTransaction();
	}

	if (Is_DebugValtanBossCommandPending() || network.Has_WorldEntitySpawnResults())
	{
		Update_DebugValtanBossCommand();
	}

	// 판단 1. 입력과 별개로 지형 파괴와 보스 stage의 카메라를 진행한 뒤 이번 프레임의 UI·Controller 권한을 정한다.
	Update_WorldDestructionPresentation(fTimeDelta);
	Update_PlayerCamera(fTimeDelta);
	Update_RaidHUDAndController(fTimeDelta);
}
// 생성한 발탄 아레나 레벨을 현재 활성 인스턴스로 등록한다.
CLevel_ValtanArena::CLevel_ValtanArena(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CLevel{pDevice, pContext}
{
	s_pActiveInstance = this;
}
CLevel_ValtanArena::~CLevel_ValtanArena()
{
	string destructionStatus;
	(void)Debug_StopActionWorkbenchDestruction(destructionStatus);
#ifdef _DEBUG
	Debug_StopEffectCinematic();
	m_EffectCinematicEditorPlayer.Clear();
#endif
	Debug_StopActionWorkbenchCinematic();
	m_ActionWorkbenchCinematicPlayer.Clear();

	// 판단 1. 현재 레벨이 등록한 활성 인스턴스일 때만 그 전역 참조를 지운다. 전주곡이 재생 중이었다면 레벨 수명이 끝날
	// 때 음악도 정리한다.
	if (this == s_pActiveInstance)
	{
		s_pActiveInstance = nullptr;
	}
#ifdef _DEBUG
	CCameraTool::Clear_ActorPreviewContext(ETOUI(LEVEL::VALTAN_ARENA));
	End_ReferenceCamera(false);
#endif
	End_CinematicCamera();
	m_SourceCinematicPlayer.Clear();
	Clear_TriggerMarkers();
	m_MapEffectPlayer.Clear();

	if (RAID_PRELUDE_BGM_STATE::NONE != m_eRaidPreludeBgmState)
	{
		CGameInstance::Get().Stop_Music();
	}

	m_Replication.Reset();
	m_WorldDestructionDebrisPresentationRuntime.Clear();
	m_WorldDestructionDebrisPresentationDocument.Clear();
	m_WorldDestructionProjectionDocument.Clear();
}
HRESULT CLevel_ValtanArena::Initialize()
{
	if (FAILED(__super::Initialize()))
	{
		return E_FAIL;
	}

	m_PartyInteraction.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::VALTAN_ARENA));
	m_ChatBubbleView.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::VALTAN_ARENA));
	m_InteractKeyPrompt.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::VALTAN_ARENA), "LV_LUT_HEARTRB_ED");

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(LEVEL::VALTAN_ARENA);
	const auto mapLoad = m_MapAssetManager.Load_AreaWithSelfMotions(pEntry);

	if (mapLoad == CMapAssetManager::AREA_LOAD_RESULT::PLACEMENTS_FAILED)
	{
		return Report_InitFailure(
			"[Level_ValtanArena][MapArea]",
			nullptr == pEntry || nullptr == pEntry->pMapAreaId ? "Valtan level descriptor has no map area"
															   : m_MapAssetManager.Get_Status());
	}

	// 문서가 없으면 기존 리더가 움직임 없음으로 처리한다. 속도를 임의로 만들지 않는다.
	if (mapLoad == CMapAssetManager::AREA_LOAD_RESULT::SELF_MOTIONS_FAILED)
	{
		return Report_InitFailure(
			"[Level_ValtanArena][MapMotion]",
			"The authored optional map self-motion document is invalid.");
	}
#ifdef _DEBUG
	/* 정적 배치 묶음에 들어가지 못한 배치 하나는 별도 드로 호출 하나가 된다.
	   대체 드로 수로 원래 무거운 맵인지 정적 배치 경로가 깨졌는지 구분한다. */
	OutputDebugStringA(("[Level_ValtanArena][MapArea] " + m_MapAssetManager.Get_Status() + "\n").c_str());
#endif
	if (!m_DeployRuntime.Load_Area(ETOUI(LEVEL::VALTAN_ARENA), pEntry->pMapAreaId))
	{
		m_MapAssetManager.Clear();
		return Report_InitFailure("[Level_ValtanArena][DeployProp]", m_DeployRuntime.Get_Status());
	}

	/* 저작 Deploy 카탈로그에는 이후 트리거가 골라
	   세울 기둥 8개가 모두 있다. 제품의 초기
	   상태는 HIDDEN이므로 서버 동기화를 기다리지
	   않고 첫 발탄 렌더 전에 모두 숨긴다. */
	vector<pair<uint64_t, DEPLOY_PROP_STATE>> hiddenPillars;
	hiddenPillars.reserve(VALTAN_ALL_PILLAR_PLACEMENT_IDS.size());

	// 판단 1. hiddenPillars에 넣을 값은 VALTAN_ALL_PILLAR_PLACEMENT_IDS의 각 항목에서 가져온다.
	for (const uint64_t placementId : VALTAN_ALL_PILLAR_PLACEMENT_IDS)
	{
		hiddenPillars.emplace_back(placementId, DEPLOY_PROP_STATE::DESPAWNED);
	}

	if (!m_DeployRuntime.Set_States(hiddenPillars))
	{
		m_DeployRuntime.Clear();
		m_MapAssetManager.Clear();
		return Report_InitFailure("[Level_ValtanArena][EncounterProps]", m_DeployRuntime.Get_Status());
	}

	string destructionStatus;

	if (!m_WorldDestructionProjectionDocument.Load(
			Find_ValtanWorldDataFile(L"LV_LUT_HEARTRB_ED.worlddestruction.json"),
			destructionStatus) ||
		m_WorldDestructionProjectionDocument.Get_AreaId() != pEntry->pMapAreaId)
	{
		m_WorldDestructionProjectionDocument.Clear();
		m_DeployRuntime.Clear();
		m_MapAssetManager.Clear();
		return Report_InitFailure("[Level_ValtanArena][WorldDestruction]", destructionStatus);
	}

	if (!m_WorldDestructionDebrisPresentationDocument.Load(
			Find_ValtanWorldDataFile(L"LV_LUT_HEARTRB_ED.worlddestructionpresentation.json"),
			destructionStatus) ||
		!m_WorldDestructionDebrisPresentationDocument.Validate_Against(
			m_WorldDestructionProjectionDocument,
			destructionStatus) ||
		m_WorldDestructionDebrisPresentationDocument.Get_AreaId() != pEntry->pMapAreaId)
	{
		m_WorldDestructionDebrisPresentationDocument.Clear();
		m_WorldDestructionProjectionDocument.Clear();
		m_DeployRuntime.Clear();
		m_MapAssetManager.Clear();
		return Report_InitFailure("[Level_ValtanArena][DestructionDebrisDocument]", destructionStatus);
	}

	if (!m_WorldDestructionDebrisPresentationRuntime
			 .Initialize(ETOUI(LEVEL::VALTAN_ARENA), m_pDevice, m_pContext, m_DeployRuntime, destructionStatus))
	{
		m_WorldDestructionDebrisPresentationRuntime.Clear();
		m_WorldDestructionDebrisPresentationDocument.Clear();
		m_WorldDestructionProjectionDocument.Clear();
		m_DeployRuntime.Clear();
		m_MapAssetManager.Clear();
		return Report_InitFailure("[Level_ValtanArena][DestructionDebrisRuntime]", destructionStatus);
	}

	auto mapLightPresentation = make_shared<CMapLightPresentationRuntime>();

	if (!mapLightPresentation->Load_Runtime(pEntry->pMapAreaId))
	{
		m_WorldDestructionDebrisPresentationRuntime.Clear();
		m_DeployRuntime.Clear();
		m_MapAssetManager.Clear();
		m_WorldDestructionDebrisPresentationDocument.Clear();
		m_WorldDestructionProjectionDocument.Clear();
		return Report_InitFailure("[Level_ValtanArena][MapLight]", mapLightPresentation->Get_Status());
	}

	m_pMapLightPresentation = std::move(mapLightPresentation);

	if (!Ready_CinematicCamera())
	{
		m_MapEffectPlayer.Clear();
		m_pMapLightPresentation->Clear();
		m_pMapLightPresentation.reset();
		m_WorldDestructionDebrisPresentationRuntime.Clear();
		m_DeployRuntime.Clear();
		m_MapAssetManager.Clear();
		m_WorldDestructionDebrisPresentationDocument.Clear();
		m_WorldDestructionProjectionDocument.Clear();
		return E_FAIL;
	}

	if (FAILED(Ready_Layer_Camera(TEXT("Layer_Camera"))))
	{
		m_MapEffectPlayer.Clear();
		m_pMapLightPresentation->Clear();
		m_pMapLightPresentation.reset();
		m_WorldDestructionDebrisPresentationRuntime.Clear();
		m_DeployRuntime.Clear();
		m_MapAssetManager.Clear();
		m_WorldDestructionDebrisPresentationDocument.Clear();
		m_WorldDestructionProjectionDocument.Clear();
		return Report_InitFailure("[Level_ValtanArena][Camera]", "Camera layer could not be created");
	}

	CClientReplication::DESC replicationDesc{};
	replicationDesc.pDevice = m_pDevice;
	replicationDesc.pContext = m_pContext;
	replicationDesc.iPrototypeLevelIndex = ETOUI(LEVEL::VALTAN_ARENA);
	replicationDesc.iLayerLevelIndex = ETOUI(LEVEL::VALTAN_ARENA);
	replicationDesc.strMapAreaId = pEntry->pMapAreaId;
	replicationDesc.strPlayerLayerTag = TEXT("Layer_Player");
	replicationDesc.strWorldEntityLayerTag = TEXT("Layer_WorldEntity");
	replicationDesc.pDeployPropRuntime = &m_DeployRuntime;
	replicationDesc.pWorldDestructionProjection = &m_WorldDestructionProjectionDocument;
	// Server 지형 갱신이 도착하면 Release에서도 로컬 AW 파괴 preview를 먼저 복원한다.
	replicationDesc.beforeWorldDestructionProjection = [this](string& status)
	{
		const bool active = !m_strWorkbenchDestructionPattern.empty();

		if (!Debug_StopActionWorkbenchDestruction(status))
		{
			return false;
		}

		if (active)
		{
			m_strWorkbenchDestructionFailure =
				"Wall preview stopped for Server world update; restart local Play when the arena is idle.";
		}

		return true;
	};
	replicationDesc.onWorldEntityDespawned = [this](const string_view placementId, const string_view archetypeId)
	{
		Handle_WorldEntityDespawned(placementId, archetypeId);
	};
	Ready_SourceCinematics();

	if (!m_Replication.Initialize(replicationDesc))
	{
		m_MapEffectPlayer.Clear();
		m_pMapLightPresentation->Clear();
		m_pMapLightPresentation.reset();
		m_WorldDestructionDebrisPresentationRuntime.Clear();
		m_DeployRuntime.Clear();
		m_MapAssetManager.Clear();
		m_WorldDestructionDebrisPresentationDocument.Clear();
		m_WorldDestructionProjectionDocument.Clear();
		return Report_InitFailure("[Level_ValtanArena][Replication]", "Client replication could not be initialized");
	}

	m_pPlayerCommandSink = make_shared<CNetworkPlayerCommandSink>();
	m_pWorldEntityCommandSink = make_shared<CNetworkWorldEntityCommandSink>();
	m_PlayerController.Set_CommandSink(m_pPlayerCommandSink);
	m_PlayerController.Set_MovementSurfaceResolver(
		[this](const float3_t& origin, const float3_t& direction, float3_t& surface)
		{
			const bool_t mapHit = m_MapAssetManager.Try_PickMovementSurface(origin, direction, surface);
			const f32_t limit = mapHit ? XMVectorGetX(XMVector3Length(XMLoadFloat3(&surface) - XMLoadFloat3(&origin)))
									   : (numeric_limits<f32_t>::max)();

			// 부서지는 바닥과 펼쳐지는 다리는 맵 배치가 아닌 Deploy가 상태를 소유한다.
			return m_DeployRuntime.Try_PickMovementSurface(origin, direction, limit, surface) || mapHit;
		});
	m_PlayerController.Set_ItemTargetResolver(
		[this](const float3_t& origin, const float3_t& direction)
		{
			return m_Replication.Find_ItemTargetPlayerFromRay(origin, direction);
		});

	if (!m_PlayerController.Initialize_TargetingPreview(ETOUI(LEVEL::VALTAN_ARENA)))
	{
		return Report_InitFailure(
			"[Level_ValtanArena][TargetingPreview]",
			"Ground-target preview object could not be initialized");
	}

	if (!m_PlayerController.Initialize_ClickMoveEffect(ETOUI(LEVEL::VALTAN_ARENA)))
	{
		return Report_InitFailure(
			"[Level_ValtanArena][ClickMoveEffect]",
			"Click-move effect object could not be initialized");
	}

	/* 저작 슬롯은 기본적으로 표시
	상태다. Change_Level을
	호출한 프레임은 이전
	레벨 Update 뒤 새 레벨의
	Render가 먼저 올 수
	있다. 사망 패널·버튼과
	클리어 전면 BgFlash가 한
	프레임 나타나지 않도록 각
	뷰를 불러오자마자 숨긴다. */
	m_pDeadSceneView = std::make_unique<CUILayoutRuntime>(
		m_pDevice,
		m_pContext,
		ETOUI(LEVEL::VALTAN_ARENA),
		TEXT("Layer_UI"),
		L"UI/DeadScene/DeadSceneUI.json");
	m_pDeadSceneView->Set_SlotVisible("DeadScene_Dim", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_PanelBg", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_WingedArch", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_Effect", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_ReviveButton", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_SpectateButton", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_SpectateBorder", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_TitleTextMarker", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_ReviveMessageMarker", false);

	m_pRaidClearView = std::make_unique<CUILayoutRuntime>(
		m_pDevice,
		m_pContext,
		ETOUI(LEVEL::VALTAN_ARENA),
		TEXT("Layer_UI"),
		L"UI/RaidClear/RaidClear_Layout.json");
	m_pRaidClearView->Set_SlotVisible("RaidClear_Dim", false);

	for (const char* const szSlotId : RAIDCLEAR_FADING_SLOTS)
	{
		m_pRaidClearView->Set_SlotVisible(szSlotId, false);
	}

	m_pRaidClearView->Set_SlotVisible("RaidClear_TitleTextBox", false);
	m_pRaidClearView->Set_SlotVisible("RaidClear_ReturnButton", false);

	/* 시상 화면은 숨긴 채 생성한다. Update_RaidClear가 클리어 표시 종료 시점에 연다. */
	m_pMvpResultView = std::make_unique<CMvpResultView>(m_pDevice, m_pContext, ETOUI(LEVEL::VALTAN_ARENA));
	m_GateProgressView.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::VALTAN_ARENA));
	/* 레이드 이름의 원본 GameMsg 키는 tip.name.scene_group_index_name_contents_commanderraid_37051_1이다. */
	m_GateProgressView.Set_Raid(
		L"\xB9C8\xC218\xAD70\xB2E8\xC7A5 \xBC1C\xD0C4",
		CMvpAwardCatalog::Get().Find_DifficultyText("normal"),
		1u);
	m_GateProgressView.Set_Progress(1u, 0u);
	/* 월드 문서가 없으면 장식용 표식만 생략하고 레벨 플레이는 계속한다. */
	(void)Load_TriggerMarkers();

	/* First screen migrated off the ImGui interim UI rendering (see
	.md/TJ/08-31/2026-08-31_ImGui_런타임UI_전환_PLAN.md) -- real CUI_Sprite GameObjects on this
	Level's own new "Layer_UI" instead of CHUDRuntimeView's ImGui foreground-drawlist draws.
	Get_SlotRect/Set_SlotVisible/Set_SlotTexture below are unchanged calls; only the type and
	construction differ. */
	m_pItemAnnounceView = std::make_unique<CUILayoutRuntime>(
		m_pDevice,
		m_pContext,
		ETOUI(LEVEL::VALTAN_ARENA),
		TEXT("Layer_UI"),
		L"UI/ItemAnnounce/ItemAnnounce_Layout.json");
	m_pItemAnnounceView->Set_AllSlotsVisible(false);
	{
		f32_t fWidth = 0.f, fHeight = 0.f;
		(void)m_pItemAnnounceView
			->Get_SlotRect("ItemAnnounce_Band", m_fItemAnnounceBandX, m_fItemAnnounceBandY, fWidth, fHeight);
	}

	Transition_RaidPreludeBgm(RAID_PRELUDE_BGM_STATE::M01_PROGRESS);

	return S_OK;
}

// 직접 호출 · CDevTool_Manager::Sample_ValtanCinematic(SequencerPreviewSampling.cpp)
bool_t CLevel_ValtanArena::Debug_SampleActionWorkbenchCinematic(
	const string_view patternId,
	const uint32_t patternClockMs,
	const bool_t paused,
	const shared_ptr<CValtan>& previewBoss,
	string& status)
{
	// Engine::CProfilerScope sampleScope(CGameInstance::Get().Get_Profiler(), "Valtan.Workbench.CinematicSample");
	const auto& PREVIEWS = VALTAN_SOURCE_CINEMATIC_ROUTES;
	const auto preview = std::find_if(
		PREVIEWS.begin(),
		PREVIEWS.end(),
		[&](const VALTAN_SOURCE_CINEMATIC_ROUTE& value)
		{
			return value.patternId == patternId;
		});

	// 판단 1. PREVIEWS의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 Debug_StopActionWorkbenchCinematic을 호출한다.
	if (preview == PREVIEWS.end())
	{
		Debug_StopActionWorkbenchCinematic();
		return true;
	}

	if (!previewBoss || !previewBoss->Is_LocalPatternAuthoringPreview() || nullptr == previewBoss->Get_Transform())
	{
		status = "Sequencer cinematic requires its non-authoritative Valtan arena clone.";
		Debug_StopActionWorkbenchCinematic();
		return false;
	}

	if (!m_strSourceCinematic.empty())
	{
		status = "Sequencer cinematic yielded to the active Server source cinematic.";
		Debug_StopActionWorkbenchCinematic();
		return false;
	}

	if (!m_bSourceCinematicsReady)
	{
		if (m_bSourceCinematicsPreparationPending)
		{
			Ready_SourceCinematics();
		}

		if (!m_bSourceCinematicsReady)
		{
			status = "Sequencer cinematic source is unavailable: " + m_strSourceCinematicPreparationStatus;
			Debug_StopActionWorkbenchCinematic();
			return false;
		}
	}

	auto targets = SourceCinematicTargets();
	// 편집기 샘플은 Map Tool처럼 CMainApp이 일반 이펙트 생성을 적용한
	// 뒤 실행한다. 같은 프레임의 탐색에는 이 경로가 방금 생성한 월드 루트만 승인한다.
	targets.bCommitWorldRootEffectsAfterSpawn = true;

	if (m_ActionWorkbenchCinematicPlayer.Get_Document().Get_AreaId().empty())
	{
		/* Ready_SourceCinematics가
		   m_SourceCinematicPlayer를 준비할 때 로더의 Area 결과를 한
		   번 소비한다. Load_PreparedArea를 다시 호출하면
		   실패해 원본 카메라는 움직이는 동안 Workbench에 일반 패턴
		   모델만 남는다. 이미 검증된 문서로 독립 플레이어를 구성한다. */
		string admissionStatus;

		if (!m_ActionWorkbenchCinematicPlayer
				 .Set_Document(m_SourceCinematicPlayer.Get_Document(), targets, admissionStatus))
		{
			status = "Sequencer cinematic document is unavailable: " + admissionStatus;
			Debug_StopActionWorkbenchCinematic();
			return false;
		}
	}

	const string instanceId = "world.sequence.instance.valtan.source-preview." + string(preview->suffix);
	const CWorldSequenceDocument& document = m_ActionWorkbenchCinematicPlayer.Get_Document();
	const WORLD_SEQUENCE_INSTANCE* instance = document.Find_Instance(instanceId);
	const WORLD_SEQUENCE_TEMPLATE* sequence =
		nullptr == instance ? nullptr : document.Find_Template(instance->templateId);
	const WORLD_SEQUENCE_TRACK* actorTrack = nullptr;

	// 판단 2. sequence의 참조를 얻은 경우에만 멤버 tracks에 접근한다.
	if (nullptr != sequence)
	{
		const auto found = std::find_if(
			sequence->tracks.begin(),
			sequence->tracks.end(),
			[](const WORLD_SEQUENCE_TRACK& track)
			{
				return track.slotId == "actor";
			});

		if (found != sequence->tracks.end())
		{
			actorTrack = &*found;
		}
	}

	const ENCOUNTER_PATTERN_REFERENCE* pattern = m_ValtanEncounterReference.Find_Pattern(string(patternId));
	const ENCOUNTER_STAGE_REFERENCE* firstStage = nullptr;

	if (nullptr != pattern)
	{
		const auto found = std::find_if(
			pattern->stages.begin(),
			pattern->stages.end(),
			[&](const ENCOUNTER_STAGE_REFERENCE& stage)
			{
				return stage.stageId == preview->firstStageId;
			});

		if (found != pattern->stages.end())
		{
			firstStage = &*found;
		}
	}

	// 판단 3. instance의 멤버 position에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == instance || nullptr == sequence || nullptr == actorTrack || actorTrack->keys.empty() ||
		nullptr == firstStage)
	{
		status = "Sequencer cinematic source contract is incomplete: " + string(patternId) + ".";
		Debug_StopActionWorkbenchCinematic();
		return false;
	}

	const uint64_t sourceStartMs = static_cast<uint64_t>(firstStage->iStartOffsetMs) + preview->stageOffsetMs;

	// 판단 4. 원본 시네마틱은 저작된 구간 동안만 배우를 소유한다.
	// 마지막 자세로 계속 고정하면 포효 뒤 피자 공격 등 이후
	// 스테이지의 일반 패턴 배우까지 가려진다.
	if (patternClockMs < sourceStartMs || static_cast<uint64_t>(patternClockMs) >= sourceStartMs + sequence->durationMs)
	{
		Debug_StopActionWorkbenchCinematic();
		return true;
	}

	const shared_ptr<CValtan> previousBoss = m_pActionWorkbenchCinematicBoss.lock();

	if (m_strActionWorkbenchCinematicPatternId != patternId || previousBoss != previewBoss)
	{
		/* editor.cutscene.valtan.entrance와 동일하게
		   구성한다. Map Tool의 행은 기본 발탄과 무채색 발탄만 소유한다. 별도
		   원본 추출 자료인 Actor64를 이 비교 미리보기에 추가하지 않는다. */
		constexpr array<string_view, 1u> entranceCompanions = {"entrance.colorless"};

		if (!m_ActionWorkbenchCinematicPlayer.Prepare_InstanceResources(instanceId, targets) ||
			!m_ActionWorkbenchCinematicPlayer
				 .Prewarm_ObjectInstances(instanceId, preview->suffix == "entrance" ? 2u : 1u, targets))
		{
			status =
				"Sequencer cinematic resource preparation failed: " + m_ActionWorkbenchCinematicPlayer.Get_Status();
			Debug_StopActionWorkbenchCinematic();
			return false;
		}

		if (preview->suffix == "entrance")
		{
			for (const string_view suffix : entranceCompanions)
			{
				const string companionId = "world.sequence.instance.valtan.source-preview." + string(suffix);

				if (!m_ActionWorkbenchCinematicPlayer.Prepare_InstanceResources(companionId, targets) ||
					!m_ActionWorkbenchCinematicPlayer.Prewarm_ObjectInstances(companionId, 2u, targets))
				{
					status = "Sequencer entrance companion preparation failed: " +
							 m_ActionWorkbenchCinematicPlayer.Get_Status();
					Debug_StopActionWorkbenchCinematic();
					return false;
				}
			}
		}

		Debug_StopActionWorkbenchCinematic();
		m_strActionWorkbenchCinematicPatternId.assign(patternId);
		m_pActionWorkbenchCinematicBoss = previewBoss;
		m_ActionWorkbenchCinematicRestoreWorld = *previewBoss->Get_Transform()->Get_WorldMatrixPtr();
		m_bActionWorkbenchCinematicRestoreValid = true;
	}

	const f32_t sourceClockMs =
		patternClockMs <= sourceStartMs
			? 0.f
			: static_cast<f32_t>((std::min)(static_cast<uint64_t>(patternClockMs) - sourceStartMs,
											static_cast<uint64_t>(sequence->durationMs)));
	const WORLD_SEQUENCE_TRANSFORM_KEY sample =
		CWorldSequencePlayer::Sample_Track(*sequence, *actorTrack, sourceClockMs);
	constexpr array<string_view, 1u> entranceCompanions = {"entrance.colorless"};

	if (patternClockMs < sourceStartMs && m_bActionWorkbenchCinematicSourcePlaying)
	{
		m_ActionWorkbenchCinematicPlayer.Stop_All(targets, true);
		m_bActionWorkbenchCinematicSourcePlaying = false;
	}

	if (patternClockMs >= sourceStartMs && !m_bActionWorkbenchCinematicSourcePlaying)
	{
		m_ActionWorkbenchCinematicPlayer.Set_Paused(paused);
		bool_t played = m_ActionWorkbenchCinematicPlayer.Play(instanceId, targets);

		if (played && preview->suffix == "entrance")
		{
			for (const string_view suffix : entranceCompanions)
			{
				const string companionId = "world.sequence.instance.valtan.source-preview." + string(suffix);

				if (!m_ActionWorkbenchCinematicPlayer.Play(companionId, targets))
				{
					played = false;
					break;
				}
			}
		}

		if (!played)
		{
			status = "Sequencer cinematic play failed: " + m_ActionWorkbenchCinematicPlayer.Get_Status();
			Debug_StopActionWorkbenchCinematic();
			return false;
		}

		m_bActionWorkbenchCinematicSourcePlaying = true;
	}

	if (m_bActionWorkbenchCinematicSourcePlaying)
	{
		m_ActionWorkbenchCinematicPlayer.Set_Paused(paused);
		bool_t sampled = m_ActionWorkbenchCinematicPlayer.Seek_InstanceToMs(instanceId, sourceClockMs, targets, false);

		if (sampled && preview->suffix == "entrance")
		{
			for (const string_view suffix : entranceCompanions)
			{
				const string companionId = "world.sequence.instance.valtan.source-preview." + string(suffix);

				if (!m_ActionWorkbenchCinematicPlayer.Seek_InstanceToMs(companionId, sourceClockMs, targets, false))
				{
					sampled = false;
					break;
				}
			}
		}

		if (!sampled)
		{
			status = "Sequencer cinematic sample failed: " + m_ActionWorkbenchCinematicPlayer.Get_Status();
			Debug_StopActionWorkbenchCinematic();
			return false;
		}
	}

	const matrix_t restoreWorld = XMLoadFloat4x4(&m_ActionWorkbenchCinematicRestoreWorld);
	const float3_t scale(
		XMVectorGetX(XMVector3Length(restoreWorld.r[0])),
		XMVectorGetX(XMVector3Length(restoreWorld.r[1])),
		XMVectorGetX(XMVector3Length(restoreWorld.r[2])));
	const vector_t quaternion = XMQuaternionNormalize(XMLoadFloat4(&sample.rotationQuaternion));
	matrix_t world = XMMatrixRotationQuaternion(quaternion);
	world.r[0] *= scale.x * sample.scaleMultiplier.x;
	world.r[1] *= scale.y * sample.scaleMultiplier.y;
	world.r[2] *= scale.z * sample.scaleMultiplier.z;
	world.r[3] = XMVectorSet(
		instance->position.x + sample.positionOffset.x,
		instance->position.y + sample.positionOffset.y,
		instance->position.z + sample.positionOffset.z,
		1.f);

	const shared_ptr<CTransform> transform = previewBoss->Get_Transform();
	transform->Set_State(STATE::RIGHT, world.r[0]);
	transform->Set_State(STATE::UP, world.r[1]);
	transform->Set_State(STATE::LOOK, world.r[2]);
	transform->Set_State(STATE::POSITION, world.r[3]);
	/* 독립된 원본 플레이어가 시네마틱 몸체·애니메이션·부착물·이펙트를
	   그린다. 로컬 Pattern 복제본은 Stage
	   카메라 큐가 추적하는 표현용 기준 위치만 제공한다. */
	previewBoss->Set_CinematicPresentationSuppressed(m_bActionWorkbenchCinematicSourcePlaying);
	status = "Source cinematic: " + string(preview->suffix) +
			 " | actor / effects / sound / subtitles: shared source clock " +
			 std::to_string(static_cast<uint32_t>(sourceClockMs)) + " ms" + (paused ? " (paused)" : "");

	return true;
}

// false 값을 m_bActionWorkbenchCinematicRestoreValid에 기록한다. m_ActionWorkbenchCinematicPlayer.Stop_All에 true를 인자로 전달한다.
void CLevel_ValtanArena::Debug_StopActionWorkbenchCinematic()
{
	if (m_strActionWorkbenchCinematicPatternId.empty() && m_pActionWorkbenchCinematicBoss.expired() &&
		!m_bActionWorkbenchCinematicRestoreValid && !m_bActionWorkbenchCinematicSourcePlaying)
	{
		return;
	}

	m_ActionWorkbenchCinematicPlayer.Stop_All(SourceCinematicTargets(), true);

	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const shared_ptr<CValtan> boss = m_pActionWorkbenchCinematicBoss.lock())
	{
		boss->Set_CinematicPresentationSuppressed(false);

		if (m_bActionWorkbenchCinematicRestoreValid && boss->Get_Transform())
		{
			const matrix_t restore = XMLoadFloat4x4(&m_ActionWorkbenchCinematicRestoreWorld);
			boss->Get_Transform()->Set_State(STATE::RIGHT, restore.r[0]);
			boss->Get_Transform()->Set_State(STATE::UP, restore.r[1]);
			boss->Get_Transform()->Set_State(STATE::LOOK, restore.r[2]);
			boss->Get_Transform()->Set_State(STATE::POSITION, restore.r[3]);
		}
	}

	m_strActionWorkbenchCinematicPatternId.clear();
	m_pActionWorkbenchCinematicBoss.reset();
	m_bActionWorkbenchCinematicRestoreValid = false;
	m_bActionWorkbenchCinematicSourcePlaying = false;
}

bool_t CLevel_ValtanArena::Debug_PrepareActionWorkbenchDestruction(const VALTAN_PATTERN_VIEW& pattern, string& status)
{
	// Only this cinematic's deterministic stage events are supported here;
	// 충돌로 시작하는 파괴는 Server Exact 재생에서 확인한다.
	if (pattern.strPatternId != "VALTAN_ARENA_BREAK_109")
	{
		return true;
	}

	CWorldDestructionDocument source;

	if (!source.Load(
			CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanWorldEvents.json"),
			"LV_LUT_HEARTRB_ED",
			"ENCOUNTER_VALTAN",
			status))
	{
		return false;
	}

	DESTRUCTION_SIMULATION_PROFILE profile;
	profile.profileId = "preview.workbench.valtan.arena-break-109";
	profile.groupId = "preview.group.workbench.valtan.arena-break-109";
	profile.isPreviewGroundEnabled = false;
	uint64_t durationMs = 0u;

	for (const auto& stage : pattern.Stages)
	{
		durationMs += stage.iDurationMs;
	}

	if (durationMs == 0u || durationMs > 60000u)
	{
		status = "Wall preview requires a pattern duration within 60 seconds.";
		return false;
	}

	profile.fDurationSeconds = static_cast<float>(durationMs) * 0.001f;
	CWorldDestructionDocument combined;
	combined.Reset_Empty();

	if (!combined.Add_Group(profile.groupId, status))
	{
		return false;
	}

	set<string> groups;

	for (const auto& binding : source.Get_Bindings())
	{
		// 판단 1. 이번 순회가 찾는 패턴 ID는 pattern다. binding.patternId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (!binding.isEnabled || binding.patternId != pattern.strPatternId ||
			binding.eTriggerKind != DESTRUCTION_TRIGGER_KIND::STAGE_ENTER)
		{
			continue;
		}

		uint32_t stageStartMs = 0u;
		const VALTAN_STAGE_VIEW* matchedStage = nullptr;

		for (const auto& stage : pattern.Stages)
		{
			if (stage.strStageId == binding.stageId)
			{
				matchedStage = &stage;
				break;
			}

			stageStartMs += stage.iDurationMs;
		}

		const auto* mutation = source.Find_Mutation(binding.mutationId);
		const auto* group = mutation ? source.Find_Group(mutation->groupId) : nullptr;
		const auto* debris = group ? m_WorldDestructionDebrisPresentationDocument.Find_Group(group->groupId) : nullptr;
		const auto* projection = group ? m_WorldDestructionProjectionDocument.Find_Group(group->groupId) : nullptr;

		// 판단 2. groups의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!matchedStage || !mutation || !group || !debris || !projection || projection->bRemovesGround ||
			debris->strMutationId != mutation->mutationId || projection->strMutationId != mutation->mutationId ||
			!groups.insert(group->groupId).second || stageStartMs + binding.iOffsetMs >= durationMs)
		{
			status = "Wall preview binding/profile join failed: " + binding.bindingId;
			return false;
		}

		set<uint64_t> publishedMembers(projection->MemberPlacementIds.begin(), projection->MemberPlacementIds.end());
		publishedMembers.insert(
			projection->SuppressionAliasPlacementIds.begin(),
			projection->SuppressionAliasPlacementIds.end());

		if (publishedMembers != set<uint64_t>(group->memberPlacementIds.begin(), group->memberPlacementIds.end()))
		{
			status = "Wall projection is stale relative to WorldEvents: " + group->groupId;
			return false;
		}

		set<uint64_t> projectedMembers;

		// 판단 3. members에 넣을 값은 debris->Emitters의 각 항목에서 가져온다.
		for (const auto& emitter : debris->Emitters)
		{
			DESTRUCTION_SIMULATION_ELEMENT element;
			element.elementId = binding.bindingId + "." + std::to_string(emitter.iSourceRuntimePlacementId);
			element.sourceRuntimePlacementId = emitter.iSourceRuntimePlacementId;
			element.suppressionAliasPlacementIds = emitter.SuppressionAliasPlacementIds;
			element.vSpawnOffset = emitter.vSpawnOffset;
			element.vDirection = emitter.vDirection;
			element.fSpeedMetersPerSecond = emitter.fSpeedMetersPerSecond;
			element.fGravityScale = emitter.fGravityScale;
			element.fLifetimeSeconds = emitter.fLifetimeSeconds;
			element.Trigger.eKind = DESTRUCTION_SIMULATION_TRIGGER_KIND::TIMELINE_TIME;
			element.Trigger.fTimeSeconds = (stageStartMs + binding.iOffsetMs) * 0.001f;
			vector<uint64_t> members = emitter.SuppressionAliasPlacementIds;
			members.push_back(emitter.iSourceRuntimePlacementId);

			for (uint64_t member : members)
			{
				// 판단 3-1. projectedMembers의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!projectedMembers.insert(member).second || !combined.Add_Member(profile.groupId, member, status))
				{
					status = "Duplicate wall preview member: " + std::to_string(member);
					return false;
				}
			}

			profile.Elements.push_back(std::move(element));
		}

		if (projectedMembers != set<uint64_t>(group->memberPlacementIds.begin(), group->memberPlacementIds.end()))
		{
			status = "Wall preview members differ from WorldEvents: " + group->groupId;
			return false;
		}
	}

	if (profile.Elements.empty() || !CDestructionSimulationDocument::Validate_Profile(profile, status))
	{
		if (status.empty())
		{
			status = "No wall events were found for this pattern.";
		}

		return false;
	}

	// ImGui 재생 조작은 값만 준비한다. 타입별 명령을 처리한 뒤 CMainApp이 소비한다.
	m_ActionWorkbenchDestructionGroup = std::move(combined);
	m_PendingWorkbenchDestruction = std::move(profile);
	m_strWorkbenchDestructionPattern = pattern.strPatternId;
	m_strWorkbenchDestructionFailure.clear();

	return true;
}

// 직접 호출 · CDevTool_Manager::Sample_ValtanCinematic(SequencerPreviewSampling.cpp)
// m_strWorkbenchDestructionFailure가 비어 있지 않은 경우 false를 반환한다. 입력 status를 m_ActionWorkbenchDestruction.Sample_ExternalTime에 전달한다.
bool_t CLevel_ValtanArena::Debug_SampleActionWorkbenchDestruction(
	const string_view patternId, const uint32_t clockMs, string& status)
{
	// Engine::CProfilerScope sampleScope(CGameInstance::Get().Get_Profiler(), "Valtan.Workbench.DestructionSample");
	// 판단 1. 파괴 미리보기는 지정된 발탄 아레나 파괴 패턴만 소유한다. 다른 패턴으로 이동하면 지난 파괴 상태를 먼저
	// 정리해 새 패턴의 배경에 남기지 않는다.
	if (patternId != "VALTAN_ARENA_BREAK_109")
	{
		return Debug_StopActionWorkbenchDestruction(status);
	}

	if (!m_strWorkbenchDestructionFailure.empty())
	{
		status = m_strWorkbenchDestructionFailure;
		return false;
	}

	auto fail = [&](string failure)
	{
		string cleanup;

		if (!Debug_StopActionWorkbenchDestruction(cleanup))
		{
			failure += "; " + cleanup;
		}

		m_strWorkbenchDestructionFailure = std::move(failure);
		status = m_strWorkbenchDestructionFailure;
		return false;
	};

	if (!m_strSourceCinematic.empty() || m_WorldDestructionDebrisPresentationRuntime.Get_ActiveActorCount() != 0u)
	{
		return fail("Local wall preview yielded to active Server destruction/cinematic playback.");
	}

	if (m_strWorkbenchDestructionPattern != patternId)
	{
		return fail("Wall preview is not prepared; restart local Play.");
	}

	if (m_PendingWorkbenchDestruction)
	{
		m_ActionWorkbenchDestruction.Clear();

		if (m_ActionWorkbenchDestruction.Get_Runtime().Is_Staged())
		{
			return fail(m_ActionWorkbenchDestruction.Get_Runtime().Get_Status());
		}

		m_ActionWorkbenchDestruction.Request_StageProfile(
			*m_PendingWorkbenchDestruction,
			m_PendingWorkbenchDestruction->groupId,
			m_ActionWorkbenchDestructionGroup,
			m_DeployRuntime,
			ETOUI(LEVEL::VALTAN_ARENA));
		m_PendingWorkbenchDestruction.reset();
	}

	if (!m_ActionWorkbenchDestruction.Sample_ExternalTime(clockMs * 0.001f, status))
	{
		return fail(status);
	}

	return true;
}

// m_PendingWorkbenchDestruction에 보관한 참조를 해제한다. m_ActionWorkbenchDestruction에 Clear를 호출해 보관한 상태를 비운다.
bool_t CLevel_ValtanArena::Debug_StopActionWorkbenchDestruction(string& status)
{
	m_ActionWorkbenchDestruction.Clear();

	if (m_ActionWorkbenchDestruction.Get_Runtime().Is_Staged())
	{
		status = m_ActionWorkbenchDestruction.Get_Runtime().Get_Status();
		return false;
	}

	m_PendingWorkbenchDestruction.reset();
	m_strWorkbenchDestructionPattern.clear();
	m_strWorkbenchDestructionFailure.clear();

	return true;
}

void CLevel_ValtanArena::Render_PartyInviteText()
{
	m_PartyInteraction.Render_InvitePopupText();
	m_PartyInteraction.Render_ContextMenuText();
}

void CLevel_ValtanArena::Drain_ChatLines(vector<CClientReplication::CHAT_LINE>& outLines)
{
	m_Replication.Drain_ChatLines(outLines);
}

void CLevel_ValtanArena::Collect_MinimapMarkers(CClientReplication::MINIMAP_MARKER_SNAPSHOT& outSnapshot) const
{
	m_Replication.Collect_MinimapMarkers(outSnapshot);
}

bool_t CLevel_ValtanArena::Try_Get_AuthoringPreviewPlacement(
	float3_t& OutPosition, f32_t& fOutYawDegrees, string& strOutSource) const
{
	OutPosition = {};
	fOutYawDegrees = 0.f;
	strOutSource.clear();

	static constexpr string_view AREA_ID = "LV_LUT_HEARTRB_ED";
	static constexpr string_view BOSS_PLACEMENT_ID = "boss.valtan.center";
	CWorldGameplayDocument document;
	string loadStatus;

	if (!document.Load(
			CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / string(AREA_ID) / "Gameplay.world.json"),
			string(AREA_ID),
			loadStatus))
	{
		strOutSource = "canonical Valtan gameplay placement load failed: " + loadStatus;
		return false;
	}

	const WORLD_GAMEPLAY_PLACEMENT* const placement = document.Find(string(BOSS_PLACEMENT_ID));

	// 판단 1. placement->position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == placement || WORLD_PLACEMENT_KIND::BOSS != placement->eKind ||
		placement->archetypeId != "BOSS_VALTAN" || !std::isfinite(placement->position.x) ||
		!std::isfinite(placement->position.y) || !std::isfinite(placement->position.z) ||
		!std::isfinite(placement->yawDegrees))
	{
		strOutSource = "canonical boss.valtan.center placement is missing or invalid";
		return false;
	}

	OutPosition = placement->position;
	fOutYawDegrees = placement->yawDegrees;
	strOutSource = "Gameplay.world.json / boss.valtan.center / Server test transform";

	return true;
}

bool_t CLevel_ValtanArena::Reload_PrimaryValtanPresentationAuthoring(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus)
{
	return m_Replication.Reload_PrimaryValtanPresentationAuthoring(ExpectedRevision, strOutStatus);
}

bool_t CLevel_ValtanArena::Reload_PrimaryValtanCombatObjectSoundCues(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus)
{
	return m_Replication.Reload_PrimaryValtanCombatObjectSoundCues(ExpectedRevision, strOutStatus);
}

bool_t CLevel_ValtanArena::Can_Play_PrimaryValtanPresentation(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus) const
{
	return m_Replication.Can_Play_PrimaryValtanPresentation(ExpectedRevision, strOutStatus);
}

void CLevel_ValtanArena::Debug_ResetCompletePlayPreparation()
{
	m_CompletePlayPreparation.reset();
}

bool_t CLevel_ValtanArena::Get_PrimaryValtanPatternSoundSourceReceipt(
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& OutReceipt, string& strOutStatus) const
{
	return m_Replication.Get_PrimaryValtanPatternSoundSourceReceipt(OutReceipt, strOutStatus);
}

void CLevel_ValtanArena::Update_MapPresentation(f32_t fTimeDelta)
{
#ifdef _DEBUG
	// 판단 1. 맵 편집기가 배치 자세를 잡고 있는 프레임에는 일반 맵 표현이 그 값을 덮지 않게 한다. 조명 표현도 준비된
	// 대상이 있을 때만 갱신한다.
	if (!m_bMapAuthoringActive)
#endif
		m_MapAssetManager.Update_SelfMotions(fTimeDelta);

	if (nullptr != m_pMapLightPresentation && !m_pMapLightPresentation->Submit_Frame() &&
		!m_bMapLightSubmissionFailureReported)
	{
		m_bMapLightSubmissionFailureReported = true;
		OutputDebugStringA(("[Level_ValtanArena][MapLight] " + m_pMapLightPresentation->Get_Status() + "\n").c_str());
	}
}

bool CLevel_ValtanArena::Update_Replication()
{
	const bool_t replicationUpdated = m_Replication.Update();

	if (!replicationUpdated)
	{
		OutputDebugStringA("[Level_ValtanArena] Failed to apply replication event.\n");

		if (m_Replication.Has_FatalWorldDestructionFailure())
		{
			// 판단 1. 소켓을 닫고 로비로 직접 돌아가는 경로이므로 파괴 상태 적용 실패 이유를 전환 서비스에 먼저 보관한다.
			string presentationStatus;

			if (!m_Replication.Try_Consume_PresentationFailure(presentationStatus))
			{
				presentationStatus = "World destruction projection rejected the Server sync.";
			}

			CLevelTransitionService::Report_Recovery(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_REPLICATION_FAILED,
				"level-valtan.world-destruction-sync",
				"[Level_ValtanArena][WorldDestructionSync] " + presentationStatus,
				E_FAIL);
#ifdef _DEBUG
			End_ReferenceCamera(false);
#endif
			End_CinematicCamera();
			CNetworkManager::Get().Close_ServerConnection();

			if (!CLevelTransitionService::Request_Load(LEVEL::LOBBY, "world-destruction-projection-failed"))
			{
				OutputDebugStringA("[Level_ValtanArena] World destruction recovery request was rejected; retrying.\n");
			}

			return false;
		}
	}

	if (m_Replication.Has_PendingConnectionLoss())
	{
#ifdef _DEBUG
		End_ReferenceCamera(false);
#endif
		End_CinematicCamera();
		(void)CLevelTransitionService::Request_LobbyAfterConnectionLoss(
			m_Replication,
			"level-valtan.network-connection-lost",
			"Valtan replication observed a disconnected Server session.");
		return false;
	}

	if (!Apply_EncounterPropPresentation())
	{
		CLevelTransitionService::Report_Recovery(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_REPLICATION_FAILED,
			"level-valtan.encounter-prop-sync",
			"[Level_ValtanArena][EncounterPropSync] " + m_DeployRuntime.Get_Status(),
			E_FAIL);
#ifdef _DEBUG
		End_ReferenceCamera(false);
#endif
		End_CinematicCamera();
		CNetworkManager::Get().Close_ServerConnection();
		(void)CLevelTransitionService::Request_Load(LEVEL::LOBBY, "encounter-prop-projection-failed");
		return false;
	}

	return true;
}

// 입력 fTimeDelta를 Update_CinematicCamera에 전달한다.
void CLevel_ValtanArena::Update_PlayerCamera(f32_t fTimeDelta)
{
	Bind_CameraToLocalCharacter();
#ifdef _DEBUG
	Update_ReferenceCamera();
#endif
	Update_CinematicCamera(fTimeDelta);
}

void CLevel_ValtanArena::Update_RaidHUDAndController(f32_t fTimeDelta)
{
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	m_PlayerController.Set_LocalCharacter(localCharacter);
	bool_t cameraAcceptsGameplay = nullptr != m_pCamera && m_pCamera->Is_FollowEnabled() && !m_bCinematicCameraApplied;
#ifdef _DEBUG
	cameraAcceptsGameplay = cameraAcceptsGameplay && !m_bReferenceCameraApplied;
#endif
	// 클리어·초대 UI와 이름표가 수신한 현재 명단을 공유한다. 방금 교체된 캐릭터에도 가시성을 적용한다.
	m_Replication.Collect_PlayerViews(m_NameplatePlayers);
	Sync_CinematicPlayerVisibility();
	Update_StatusEffectText(fTimeDelta);
	m_InteractKeyPrompt.Update(
		fTimeDelta,
		m_Replication.Get_LocalCharacter(),
		CCombatHUDViewModel::Get().Get_InteractPromptTriggerId(),
		!Is_MvpResultVisible());
	Update_TriggerMarkerClocks(fTimeDelta);
	// 클리어·MVP가 먼저 입력을 받는다. 일반 전투에서는 수신 초대 팝업만 열어 우클릭 이동을 보존한다.
	{
		LostArk::Shared::S2C_RAID_MVP_RESULT MvpResult{};

		while (nullptr != m_pPlayerCommandSink && m_pPlayerCommandSink->Consume_RaidMvpResult(MvpResult))
		{
			m_RaidMvpResult = std::move(MvpResult);
			m_bHasRaidMvpResult = true;
			m_bRaidMvpResultFresh = true;
		}
	}
	Update_RaidClear(fTimeDelta);

	// 판단 1. m_pMvpResultView의 참조를 얻은 경우에만 멤버 Set_StageCharacter에 접근한다.
	if (nullptr != m_pMvpResultView)
	{
		// MVP 각 패널에는 해당 수상자의 실제 캐릭터를 연결해 결과 화면을 갱신한다.
		for (size_t iStageSlot = 0; iStageSlot < 4u; ++iStageSlot)
		{
			m_pMvpResultView->Set_StageCharacter(iStageSlot, m_MvpStageCharacters[iStageSlot].lock());
		}

		m_pMvpResultView->Update(fTimeDelta);
	}

	m_GateProgressView.Set_Progress(1u, m_fRaidClearElapsedSeconds >= 0.f ? 1u : 0u);
	Update_EntryAssembly(fTimeDelta);

	const bool_t isRaidClearActive = m_fRaidClearElapsedSeconds >= 0.f;

	if (isRaidClearActive)
	{
		m_PartyInteraction.Update_TransferNotice(m_Replication);
	}

	m_PartyInteraction.Register_TextOccluders();

	if (!isRaidClearActive && m_PartyInteraction.Update(
								  m_Replication,
								  m_pPlayerCommandSink,
								  m_NameplatePlayers,
								  Is_CinematicHUDSuppressed() ? CPartyInteractionView::INPUT_MODE::SUSPENDED
															  : CPartyInteractionView::INPUT_MODE::POPUPS_ONLY))
	{
		CGameInstance::Get().SetMouseButtonBlocked(DIM::LB, true);
		CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	}

	if (isRaidClearActive)
	{
		CGameInstance::Get().SetMouseButtonBlocked(DIM::LB, true);
		CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	}

	bool_t debugPlacementEnabled = nullptr != m_pCamera && !m_pCamera->Is_FollowRequested() &&
								   !m_pCamera->Is_PresentationOverrideActive() && !m_bCinematicCameraApplied &&
								   !isRaidClearActive;
#ifdef _DEBUG
	debugPlacementEnabled = debugPlacementEnabled && !m_bReferenceCameraApplied;
#endif
	m_PlayerController.Update(
		{.gameplayCommands = cameraAcceptsGameplay && !isRaidClearActive, .debugPlacement = debugPlacementEnabled});
	Update_DeadScene(isRaidClearActive, fTimeDelta);
	Update_ItemAnnounce(fTimeDelta);
#ifdef _DEBUG
	Update_EffectCinematicEditor(fTimeDelta);
	Update_DebugRaidClearKey();
#endif
	// 관전 버튼이 확정한 대상의 HUD를 sprite Update_Late 제출 전에 같은 프레임에 맞춘다.
	// 이 호출은 표시만 갱신하며 로컬 입력이나 개인 창의 요청을 다시 소비하지 않는다.
	CClientUIManager::Get().Refresh_RaidHudPresentation();
}
NS_END

NS_BEGIN(Client::ValtanArenaPresentation)
// GetTickCount64에서 얻은 값을 uint64_t 형으로 변환해 반환한다.
uint64_t Get_TestMonotonicMilliseconds()
{
	return static_cast<uint64_t>(GetTickCount64());
}

// 직접 호출 · CLevel_ValtanArena::Update_TestTransaction
// 열거값을 VALTAN_TEST_RESULT::ARMED → "Armed one bar above the target. Press Cross to play it.", VALTAN_TEST_RESULT::QUEUED → "The Server queued the requested arena preset." 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char_t* Describe_TestResult(const LostArk::Shared::VALTAN_TEST_RESULT result)
{
	using LostArk::Shared::VALTAN_TEST_RESULT;

	// 판단 1. result의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_TEST_RESULT::QUEUED에는 "The Server queued the
	// requested arena preset."이 대응한다.
	switch (result)
	{
	case VALTAN_TEST_RESULT::ARMED:
		return "Armed one bar above the target. Press Cross to play it.";
	case VALTAN_TEST_RESULT::QUEUED:
		return "The Server queued the requested arena preset.";
	case VALTAN_TEST_RESULT::DUPLICATE_IGNORED:
		return "Already handled that request; treating it as confirmed.";
	case VALTAN_TEST_RESULT::REJECTED_RELEASE_BUILD:
		return "Release Server: tests are Debug-only.";
	case VALTAN_TEST_RESULT::REJECTED_WRONG_WORLD:
		return "This session is not a member of the Valtan room.";
	case VALTAN_TEST_RESULT::REJECTED_NO_BOSS:
		return "No Valtan is active. Enter the encounter trigger first.";
	case VALTAN_TEST_RESULT::REJECTED_BOSS_DEAD:
		return "Valtan is dead. Leave and re-enter to reset the room.";
	case VALTAN_TEST_RESULT::REJECTED_UNKNOWN_HEALTH_BAR:
		return "That bar carries no authored pattern.";
	case VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE:
		return "The Server rejected this arena preset.";
	case VALTAN_TEST_RESULT::REJECTED_NOT_ARMED:
		return "Arm the same bar before crossing it.";
	case VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED:
		return "Move into engage range and act once, then retry.";
	default:
		return "Unknown test verdict.";
	}
}
NS_END

#ifdef _DEBUG
bool_t CLevel_ValtanArena::Begin_ReferenceCamera(const REFERENCE_CAMERA_VIEW view)
{
	// 판단 1. m_pCamera의 멤버 Is_FollowRequested에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pCamera || REFERENCE_CAMERA_VIEW::NONE == view || m_bCinematicCameraApplied ||
		m_ValtanCinematicCameraController.Is_Active())
	{
		return false;
	}

	const VALTAN_REFERENCE_CAMERA_POSE* pose = nullptr;

	switch (view)
	{
	case REFERENCE_CAMERA_VIEW::TOP_DOWN:
		pose = &VALTAN_REFERENCE_TOP_DOWN;
		break;
	case REFERENCE_CAMERA_VIEW::EXTERIOR:
		pose = &VALTAN_REFERENCE_EXTERIOR;
		break;
	default:
		return false;
	}

	const bool_t showSpaceHole = REFERENCE_CAMERA_VIEW::TOP_DOWN == view;

	if (!Set_ReferencePhaseProxyVisible(showSpaceHole))
	{
		return false;
	}

	if (!m_bReferenceCameraApplied)
	{
		m_bReferenceCameraRestoreFollowRequested = m_pCamera->Is_FollowRequested();
		m_pReferenceCameraRestoreTarget = m_pCamera->Get_FollowTarget();
		/* F6 전환을 계속 사용할 수 있도록 대상을 연결해 두고
		고정 연출 자세가 활성인 동안에는 추적만 멈춘다. */
		m_pCamera->Set_FollowEnabled(false);

		if (!m_pCamera->Begin_PresentationOverride(
				VALTAN_REFERENCE_CAMERA_OWNER_ID,
				CCamera::PRESENTATION_PRIORITY::REFERENCE_TEST))
		{
			m_pCamera->Set_FollowTarget(m_pReferenceCameraRestoreTarget.lock());
			m_pCamera->Set_FollowEnabled(m_bReferenceCameraRestoreFollowRequested);
			m_pReferenceCameraRestoreTarget.reset();
			m_bReferenceCameraRestoreFollowRequested = false;
			(void)Set_ReferencePhaseProxyVisible(false);
			return false;
		}

		m_bReferenceCameraApplied = true;
	}

	if (!m_pCamera
			 ->Apply_PresentationPose(VALTAN_REFERENCE_CAMERA_OWNER_ID, pose->vEye, pose->vLookAt, pose->fFovYDegrees))
	{
		End_ReferenceCamera(false);
		return false;
	}

	m_eReferenceCameraView = view;

	return true;
}

// 호출 위치 · CLevel_ValtanArena::Begin_ReferenceCamera
// visible 값을 m_bReferenceSpaceHoleVisible에 기록한다. m_MapAssetManager.Restore_DebugSourceLevelVisibility에 sourceLevel, VALTAN_REFERENCE_PHASE_PLACEMENT_COUNT를 인자로 전달한다.
bool_t CLevel_ValtanArena::Set_ReferencePhaseProxyVisible(const bool_t visible)
{
	const string sourceLevel(VALTAN_REFERENCE_PHASE_SOURCE_LEVEL);
	const bool_t applied =
		visible
			? m_MapAssetManager.Set_DebugSourceLevelVisible(sourceLevel, true, VALTAN_REFERENCE_PHASE_PLACEMENT_COUNT)
			: m_MapAssetManager.Restore_DebugSourceLevelVisibility(sourceLevel, VALTAN_REFERENCE_PHASE_PLACEMENT_COUNT);

	if (!applied)
	{
		OutputDebugStringA("[Level_ValtanArena][ReferenceCamera] Debug-only SpaceHole proxy visibility failed.\n");
		return false;
	}

	m_bReferenceSpaceHoleVisible = visible;

	return true;
}

void CLevel_ValtanArena::Update_ReferenceCamera()
{
	// 판단 1. 참조 카메라의 적용 상태와 실제 카메라 존재 여부를 확인한다. 참조 보기를 종료한 뒤 입력이나 공간 표시가
	// 이전 카메라 상태로 계속 작동하지 않게 한다.
	if (!m_bReferenceCameraApplied)
	{
		if (m_bReferenceSpaceHoleVisible)
		{
			(void)Set_ReferencePhaseProxyVisible(false);
		}

		return;
	}

	if (nullptr == m_pCamera)
	{
		if (m_bReferenceSpaceHoleVisible)
		{
			(void)Set_ReferencePhaseProxyVisible(false);
		}

		m_pReferenceCameraRestoreTarget.reset();
		m_bReferenceCameraRestoreFollowRequested = false;
		m_bReferenceCameraApplied = false;
		m_eReferenceCameraView = REFERENCE_CAMERA_VIEW::NONE;
		return;
	}

	/* F6는 추적·자유 카메라 전환의 단일 단축키다. 기준 자세가 카메라를
	점유 중이라면 같은 입력으로 점유를 끝내고 사용자가 요청한 모드로 전환한다. */
	if (GetForegroundWindow() == g_hWnd && !ImGui::GetIO().WantTextInput &&
		!CUIInputRouter::Get().Is_TextInputActive() && CGameInstance::Get().Get_DIKeyPressed(DIK_F6))
	{
		End_ReferenceCamera(true);
	}
}

// 호출 위치 · CLevel_ValtanArena::Update
// m_bReferenceCameraApplied 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_bReferenceCameraRestoreFollowRequested에 기록한다. m_pReferenceCameraRestoreTarget를 초기화해 이 객체가 보유한 값을 해제한다.
void CLevel_ValtanArena::End_ReferenceCamera(const bool_t toggleFollowRequested)
{
	if (m_bReferenceSpaceHoleVisible)
	{
		(void)Set_ReferencePhaseProxyVisible(false);
	}

	if (!m_bReferenceCameraApplied)
	{
		return;
	}

	const bool_t restoreFollowRequested =
		toggleFollowRequested ? !m_bReferenceCameraRestoreFollowRequested : m_bReferenceCameraRestoreFollowRequested;
	const shared_ptr<CTransform> restoreTarget = m_pReferenceCameraRestoreTarget.lock();

	// 판단 1. m_pCamera의 참조를 얻은 경우에만 멤버 End_PresentationOverride에 접근한다.
	if (nullptr != m_pCamera)
	{
		(void)m_pCamera->End_PresentationOverride(VALTAN_REFERENCE_CAMERA_OWNER_ID);
		m_pCamera->Set_FollowTarget(restoreTarget);
		m_pCamera->Set_FollowEnabled(restoreFollowRequested);
	}

	m_pReferenceCameraRestoreTarget.reset();
	m_bReferenceCameraRestoreFollowRequested = false;
	m_bReferenceCameraApplied = false;
	m_eReferenceCameraView = REFERENCE_CAMERA_VIEW::NONE;
}

// m_eReferenceCameraView의 REFERENCE_CAMERA_VIEW::TOP_DOWN 분기는 "Top Down"로 대응한다. 별도 분기가 없는 값은 "none"를 반환한다.
const char_t* CLevel_ValtanArena::Get_ReferenceCameraViewName() const
{
	// 판단 1. m_eReferenceCameraView의 각 값에 대응하는 문자열을 여기서 선택한다. REFERENCE_CAMERA_VIEW::TOP_DOWN에는 "Top
	// Down"이 대응한다.
	switch (m_eReferenceCameraView)
	{
	case REFERENCE_CAMERA_VIEW::TOP_DOWN:
		return "Top Down";
	case REFERENCE_CAMERA_VIEW::EXTERIOR:
		return "Exterior";
	default:
		return "none";
	}
}

#endif

NS_BEGIN(Client)
HRESULT CLevel_ValtanArena::Render()
{
	if (FAILED(__super::Render()))
	{
		return E_FAIL;
	}

	// 이 월드 공간 라벨은 공통 제품 스프라이트·텍스트 패스를 거치지 않는다.
	if (!Is_CinematicHUDSuppressed())
	{
		/* 시상 화면은 전체 화면 모달이므로 열린 동안 월드 공간 글자를 모두 숨긴다. */
		if (!Is_MvpResultVisible())
		{
			m_PlayerNameplateView.Render(m_NameplatePlayers, &m_Replication.Get_PartyRoster());
			m_ChatBubbleView.Render(m_Replication, m_NameplatePlayers);
			m_StatusEffectTextView.Render();
		}

		m_InteractKeyPrompt.Render_Text();

		/* 시상 화면 글자는 레벨의 다른 표시 위에 마지막으로 그린다. 이미지 레이어는
		   Layer_UI의 CUI_Sprite가 그린다. */
		if (m_bEntryAssemblyOccupied && !Is_MvpResultVisible())
		{
			CRaidGateProgressView::Render_AssemblyCountdown(m_fEntryAssemblySecondsLeft);
		}

		m_GateProgressView.Render_Text();

		// 판단 1. m_pMvpResultView의 참조를 얻은 경우에만 멤버 Render에 접근한다.
		if (nullptr != m_pMvpResultView)
		{
			CUITextLayerScope PageText(UI_TEXT_LAYER::PAGE);

			m_pMvpResultView->Render();
		}
	}

#ifdef _DEBUG
	CClientWindowDisplay::Update_DebugWindowTitle(TEXT("Valtan Arena Map"));
#endif

	return S_OK;
}

void CLevel_ValtanArena::Sync_CinematicPlayerVisibility()
{
	// 입장 배우의 재생과 카메라 반환은 따로 끝난다. 어느 쪽이든 숨김을 소유하면 캐릭터를 숨긴다.
	const bool_t suppressed =
		m_strSourceCinematic == "entrance" || (m_bCinematicCameraApplied && m_bCinematicCameraHidesPlayers);

	for (const auto& player : m_NameplatePlayers)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto character = player.pCharacter.lock())
		{
			character->Set_CinematicPresentationSuppressed(suppressed);
		}
	}
}

bool_t CLevel_ValtanArena::Is_CinematicHUDSuppressed() const
{
	// 원본 배우는 카메라 컷 이후에도 남을 수 있고 복귀 보간은 원본 연출 종료 뒤에도
	// 이어질 수 있다. 각 소유자가 자신이 끝나거나 중지될 때 담당 상태를 해제한다.
	return m_strSourceCinematic == "entrance" || m_strSourceCinematic == "finale" ||
		   (m_bCinematicCameraApplied && m_bCinematicCameraHidesHUD);
}

CPlayerController& CLevel_ValtanArena::Get_DebugPlayerController()
{
	return m_PlayerController;
}

// Is_DebugValtanBossCommandPending 검사를 통과한 경우 false를 반환한다. true 값을 m_bDebugValtanDespawnPending에 기록한다. m_pWorldEntityCommandSink->Request_DespawnAllWorldEntities에 sequence를 넘겨 요청을 제출한다.
bool_t CLevel_ValtanArena::Debug_DespawnValtanBoss(string& status)
{
	Update_DebugValtanBossCommand();

	if (Is_DebugValtanBossCommandPending())
	{
		status = "Wait for the pending Valtan spawn/despawn command.";
		return false;
	}

	if (!Has_DebugValtanBoss())
	{
		status = m_strDebugValtanBossCommandStatus = "Valtan is already despawned.";
		return true;
	}

	// 판단 1. m_pWorldEntityCommandSink의 멤버 Request_DespawnAllWorldEntities에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pWorldEntityCommandSink || !m_iNextDebugValtanRequestSequence)
	{
		status = m_strDebugValtanBossCommandStatus = "Valtan command sink or sequence is unavailable.";
		return false;
	}

	const auto sequence = m_iNextDebugValtanRequestSequence;

	if (!m_pWorldEntityCommandSink->Request_DespawnAllWorldEntities(sequence))
	{
		status = m_strDebugValtanBossCommandStatus = "Valtan despawn request could not be sent.";
		return false;
	}

	m_iNextDebugValtanRequestSequence = sequence == UINT32_MAX ? 0u : sequence + 1u;
	m_bDebugValtanDespawnPending = true;
	m_bDebugValtanCommandFailed = false;
	m_iDebugValtanCommandStartedMs = GetTickCount64();
	status = m_strDebugValtanBossCommandStatus = "Waiting for Server Valtan and dependent despawns.";

	return true;
}

// m_bDebugValtanCommandFailed 조건이 켜진 경우 false를 반환한다. false 값을 인자 ready에 기록한다. m_pWorldEntityCommandSink->Request_SpawnWorldEntity에 "boss.valtan.center", &m_iDebugValtanSpawnToken를 넘겨 요청을 제출한다.
bool_t CLevel_ValtanArena::Debug_EnsureValtanBossForPlay(bool_t& ready, string& status, bool_t retryFailed)
{
	ready = false;
	Update_DebugValtanBossCommand();

	if (retryFailed)
	{
		m_bDebugValtanCommandFailed = false;
	}

	// 판단 1. 보스 생성 명령의 실패·철수·생성 대기는 각각 구별한다. 이미 보스가 있거나 같은 생성 요청을 기다리는 동안
	// 중복 소환을 보내지 않는다.
	if (m_bDebugValtanCommandFailed)
	{
		status = m_strDebugValtanBossCommandStatus;
		return false;
	}

	if (m_bDebugValtanDespawnPending)
	{
		status = m_strDebugValtanBossCommandStatus;
		return true;
	}

	if (Has_DebugValtanBoss())
	{
		ready = true;
		status = "The replicated Valtan presentation is available.";
		return true;
	}

	if (m_iDebugValtanSpawnToken)
	{
		status = m_strDebugValtanBossCommandStatus;
		return true;
	}

	if (!m_pWorldEntityCommandSink ||
		!m_pWorldEntityCommandSink->Request_SpawnWorldEntity("boss.valtan.center", &m_iDebugValtanSpawnToken))
	{
		status = m_strDebugValtanBossCommandStatus = "Valtan spawn request could not be sent.";
		return false;
	}

	m_iDebugValtanCommandStartedMs = GetTickCount64();
	status = m_strDebugValtanBossCommandStatus = "Preparing Valtan: waiting for Server spawn and primary presentation.";

	return true;
}

// 복제 계층이 현재 표시하는 주 발탄 객체를 찾을 수 있는지 확인한다.
bool_t CLevel_ValtanArena::Has_DebugValtanBoss() const
{
	return nullptr != m_Replication.Find_PrimaryValtanPresentation();
}

// primary 조건을 만족하는 경우 primary->Get_PresentationDiagnostic()를 반환한다. 그 밖에는 "No replicated primary Valtan presentation."를 반환한다.
string CLevel_ValtanArena::Get_DebugValtanPresentationDiagnostic() const
{
	const auto primary = m_Replication.Find_PrimaryValtanPresentation();

	return primary ? primary->Get_PresentationDiagnostic() : "No replicated primary Valtan presentation.";
}

void CLevel_ValtanArena::Render_MvpPortraits()
{
	// 판단 1. m_pMvpResultView의 참조를 얻은 경우에만 멤버 Render_Portraits에 접근한다.
	if (nullptr != m_pMvpResultView)
	{
		m_pMvpResultView->Render_Portraits();
	}
}

void CLevel_ValtanArena::Submit_TriggerMarkers()
{
	if (CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::VALTAN_ARENA))
	{
		return;
	}

	for (auto& marker : m_TriggerMarkers)
	{
		if (marker.retired)
		{
			continue;
		}

		// 판단 1. 고정 표식의 전체 범위를 기존 반경 8 m 구 안에 둔다.
		const float3_t center{marker.rootWorld._41, marker.rootWorld._42, marker.rootWorld._43};
		const bool_t visible = CEffectPresentationService::Is_WorldPresentationVisible(center, 8.f, marker.active);

		if (!visible)
		{
			if (marker.active && marker.handle.Is_Valid())
			{
				(void)CEffectPresentationService::Submit_LevelPlacementSample(marker.handle, false);
			}

			marker.active = false;
			continue;
		}

		const bool_t firstSample = !marker.started;

		if (firstSample)
		{
			// 로더가 준비한 대상을 재사용해 이 표식만 적용한다.
			EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
			desc.iLevelIndex = ETOUI(LEVEL::VALTAN_ARENA);
			desc.strPlacementId = "valtan.trigger." + marker.placementId;
			desc.strEffectAssetId = "effect.world.move_destination";
			desc.RootWorld = marker.rootWorld;
			desc.bExternallySampled = true;
			string status;

			if (!CEffectPresentationService::Spawn_LevelPlacement(desc, marker.handle, status))
			{
				marker.retired = true;
				OutputDebugStringA(("[ValtanTriggerMarker] " + marker.placementId + ": " + status + "\n").c_str());
				continue;
			}

			CEffectPresentationService::Commit_PendingWorldRootSpawns({marker.handle});
			marker.started = true;
		}

		const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER provider =
			[root = marker.rootWorld](f32_t, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& sample, string& status)
		{
			sample.RootWorld = root;
			sample.SourceAnchorWorlds.clear();
			status.clear();
			return true;
		};

		if (auto* profiler = CGameInstance::Get().Get_Profiler())
		{
			profiler->Add_Counter(EProfilerCounter::EffectMarkerSamples);

			if (firstSample || !marker.active)
			{
				profiler->Add_Counter(EProfilerCounter::EffectMarkerHistoryRequests);
			}
		}

		const bool_t sampled = CEffectPresentationService::Seek_WorldRoot(
			marker.handle,
			marker.seconds,
			provider,
			firstSample || !marker.active);
		const HRESULT submitted =
			sampled ? CEffectPresentationService::Submit_LevelPlacementSample(marker.handle, true) : E_FAIL;

		if (S_OK != submitted)
		{
			CEffectPresentationService::Stop_WorldRoot(marker.handle);
			marker.handle = {};
			marker.retired = true;
			marker.active = false;
			OutputDebugStringA(("[ValtanTriggerMarker] Sample/submission failed: " + marker.placementId + ": " +
								CEffectPresentationService::Get_Status() + "\n")
								   .c_str());
			continue;
		}

		marker.active = true;
	}
}

// 발탄의 MVP 결과 뷰가 존재하고 표시 중인지 조회해 후속 연출 또는 UI 처리에서 사용할 수 있게 한다.
bool_t CLevel_ValtanArena::Is_MvpResultVisible() const
{
	return nullptr != m_pMvpResultView && m_pMvpResultView->Is_Visible();
}

void CLevel_ValtanArena::Hide_MvpResult()
{
	// 판단 1. m_pMvpResultView의 참조를 얻은 경우에만 멤버 Hide에 접근한다.
	if (nullptr != m_pMvpResultView)
	{
		m_pMvpResultView->Hide();
	}
}

// 직접 호출 · CValtanBossTool::Set_ServerArenaPreset(ValtanBossTool.cpp)
// Submit_Test에 LostArk::Shared::VALTAN_TEST_OPERATION::SET_ARENA_PRESET를 넘겨 요청을 제출한다.
bool_t CLevel_ValtanArena::Set_ArenaPreset(const LostArk::Shared::VALTAN_ARENA_PRESET preset, string& outStatus)
{
	const bool_t submitted =
		Submit_Test(LostArk::Shared::VALTAN_TEST_OPERATION::SET_ARENA_PRESET, static_cast<uint32_t>(preset));

	outStatus = m_strTestStatus;

	return submitted;
}

// 대기 중인 오디션 요청이 활성 상태이고 작업이 전장 프리셋 지정일 때만 프리셋 설정 응답을 기다리는 것으로 본다.
bool_t CLevel_ValtanArena::Is_ArenaPresetRequestPending() const
{
	return m_PendingTestRequest.Is_Active() &&
		   LostArk::Shared::VALTAN_TEST_OPERATION::SET_ARENA_PRESET == m_PendingTestRequest.eOperation;
}

// 반환할 snapshot의 iActiveCollisionCount에 diagnostics.iActiveWallCollisionCount를 기록한다. iActiveNavigationRegionCount에는 diagnostics.iActiveNavBlockerRegionCount를 대응시킨다.
CLevel_ValtanArena::ARENA_ACTIVE_STATE CLevel_ValtanArena::Get_ArenaActiveState() const
{
	ARENA_ACTIVE_STATE snapshot{};
	snapshot.bSynchronized = m_Replication.Is_WorldDestructionSynchronized();
	static constexpr string_view OUTER_RING_GROUP_PREFIX = "destroyable.group.valtan.outerwall109.";
	static constexpr string_view THREE_OCLOCK_GROUP_PREFIX = "destroyable.group.valtan.floor84.";
	static constexpr string_view NINE_OCLOCK_GROUP_PREFIX = "destroyable.group.valtan.floor30.";
	uint32_t ordinaryActive = 0u;
	uint32_t outerActive = 0u;
	uint32_t threeActive = 0u;
	uint32_t nineActive = 0u;

	for (const LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE& group : m_Replication.Get_WorldDestructionGroupStates())
	{
		const string_view groupId(group.strGroupId);
		const bool_t active = LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_STATE::INTACT == group.eState;

		if (groupId.starts_with(OUTER_RING_GROUP_PREFIX))
		{
			++snapshot.iOuterRingGroupCount;
			outerActive += active ? 1u : 0u;
		}
		else if (groupId.starts_with(THREE_OCLOCK_GROUP_PREFIX))
		{
			++snapshot.iThreeOClockGroupCount;
			threeActive += active ? 1u : 0u;
		}
		else if (groupId.starts_with(NINE_OCLOCK_GROUP_PREFIX))
		{
			++snapshot.iNineOClockGroupCount;
			nineActive += active ? 1u : 0u;
		}
		else
		{
			++snapshot.iOrdinaryGroupCount;
			ordinaryActive += active ? 1u : 0u;
		}
	}

	// 판단 1. 그룹 상태를 한 건도 받지 않았을 때는 전체 수와 온전한 수가 둘 다 0이다.
	// 실제 그룹이 들어온 뒤 모두 온전할 때만 해당 벽이나 바닥을 활성으로 표시한다.
	snapshot.bOrdinaryWallsActive =
		0u != snapshot.iOrdinaryGroupCount && ordinaryActive == snapshot.iOrdinaryGroupCount;
	snapshot.bOuterRingActive = 0u != snapshot.iOuterRingGroupCount && outerActive == snapshot.iOuterRingGroupCount;
	snapshot.bThreeOClockFloorActive =
		0u != snapshot.iThreeOClockGroupCount && threeActive == snapshot.iThreeOClockGroupCount;
	snapshot.bNineOClockFloorActive =
		0u != snapshot.iNineOClockGroupCount && nineActive == snapshot.iNineOClockGroupCount;
	snapshot.iDebrisActorCount =
		static_cast<uint32_t>(m_WorldDestructionDebrisPresentationRuntime.Get_ActiveActorCount());

	const LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS& diagnostics =
		m_Replication.Get_WorldDestructionDiagnostics();

	snapshot.iActiveCollisionCount = diagnostics.iActiveWallCollisionCount;
	snapshot.iActiveNavigationRegionCount = diagnostics.iActiveNavBlockerRegionCount;
	snapshot.iNavigationRevision = diagnostics.iNavigationRevision;

	return snapshot;
}

// m_ValtanEncounterReference.Load에 status를 인자로 전달한다. m_ValtanCinematicCameraController에 Initialize를 호출해 초기화를 요청한다. 입력에는 &m_ValtanCinematicCameraDocument, m_ValtanEncounterReference.Get_FixedTickHz()를 사용한다.
bool_t CLevel_ValtanArena::Ready_CinematicCamera()
{
	string status;

	// 판단 1. 발탄 컷신은 Encounter의 패턴 ID, 카메라 문서, 지역 맵 이펙트가 함께 맞아야 재생한다. 어느
	// 입력이든 준비 실패하면 부분적인 장면으로 시작하지 않는다.
	if (!m_ValtanEncounterReference.Load(CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanEncounter.json"), status))
	{
		(void)Report_InitFailure("[Level_ValtanArena][EncounterReference]", status);
		return false;
	}

	if (!m_ValtanCinematicCameraDocument.Load(
			CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanCinematicCamera.json"),
			m_ValtanEncounterReference,
			status) ||
		!m_ValtanCinematicCameraController.Initialize(
			&m_ValtanCinematicCameraDocument,
			m_ValtanEncounterReference.Get_FixedTickHz()))
	{
		m_ValtanCinematicCameraDocument.Clear();
		m_ValtanEncounterReference.Clear();
		(void)Report_InitFailure("[Level_ValtanArena][CinematicCamera]", status);
		return false;
	}

	if (!m_MapEffectPlayer.Load_Area(
			ETOUI(LEVEL::VALTAN_ARENA),
			m_WorldDestructionProjectionDocument.Get_AreaId(),
			m_DeployRuntime,
			m_WorldDestructionProjectionDocument,
			m_ValtanEncounterReference,
			status))
	{
		m_MapEffectPlayer.Clear();
		m_ValtanCinematicCameraController.Reset();
		m_ValtanCinematicCameraDocument.Clear();
		m_ValtanEncounterReference.Clear();
		(void)Report_InitFailure("[Level_ValtanArena][MapEffectPresentation]", status);
		return false;
	}

	return true;
}

// 호출 위치 · CLevel_ValtanArena::Update_PlayerCamera
void CLevel_ValtanArena::Update_CinematicCamera(const f32_t fTimeDelta)
{
	const VALTAN_PRESENTATION_STATE& boss = m_Replication.Get_ValtanPresentationState();
	VALTAN_CINEMATIC_CAMERA_INPUT input{};
	// 유령 단계에서도 본체 ID는 BOSS_VALTAN이다. 엔딩의 사망 조건은 최종 단계 본체에만 적용한다.
	// 보조 유령이나 2페이즈 전환 중 본체의 사망·재등장은 엔딩을 시작하지 않는다.
	input.isFinalBossPhase =
		boss.isValid && boss.strArchetypeId == "BOSS_VALTAN" && boss.BossCombat.iGameplayPhase == 3u;
	input.isBossDead = input.isFinalBossPhase && LostArk::Shared::WORLD_ENTITY_ACTION::DEAD == boss.eAction;
	input.isValid = boss.isValid;
	input.iNetEntityId = boss.iNetEntityId;
	input.iServerTick = boss.iServerTick;
	input.strPatternId = boss.strPatternId;
	input.strStageActionId = boss.strActionId;
	input.iPatternSequence = boss.iPatternSequence;
	input.iStageIndex = boss.iPatternStageIndex;
	input.iActionStartTick = boss.iActionStartTick;

	// 판단 1. input.iStageIndex를 pattern->stages의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (const auto* pattern = m_ValtanEncounterReference.Find_Pattern(input.strPatternId);
		pattern && input.iStageIndex < pattern->stages.size())
	{
		input.strStageId = pattern->stages[input.iStageIndex].stageId;
	}

	input.vBossPosition = boss.vPosition;
	input.fBossYawDegrees = boss.fYawDegrees;
	vector<BOSS_STAGE_CAMERA_SAMPLE> cameraInvocations;
	input.hasStageCameraInvocations =
		!input.isBossDead && CValtan::Has_StageEnvironmentOwners() &&
		CValtan::Get_ActiveStageCameraInvocations(input.strStageActionId, cameraInvocations);

	if (input.hasStageCameraInvocations)
	{
		float age = 0.f;

		if (CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				input.iServerTick,
				input.iActionStartTick,
				static_cast<float>(m_ValtanEncounterReference.Get_FixedTickHz()),
				age))
		{
			for (const auto& invocation : cameraInvocations)
			{
				if (age * 1000.f >= invocation.iStartMs &&
					age * 1000.f < double(invocation.iStartMs) + invocation.iDurationMs)
				{
					input.strInvokedCameraCueId = invocation.strCueId;
					input.iCameraStartOffsetMs = invocation.iStartMs;
					input.iCameraDurationMs = invocation.iDurationMs;
				}
			}
		}
	}

	const auto localTransform = m_Replication.Get_CameraTarget();

	// 판단 2. localTransform의 참조를 얻은 경우에만 멤버 Get_State에 접근한다.
	if (nullptr != localTransform)
	{
		XMStoreFloat3(&input.vLocalPlayerPosition, localTransform->Get_State(STATE::POSITION));
		input.hasLocalPlayerPosition = true;
	}

#ifdef _DEBUG
	CAMERA_TOOL_ACTOR_PREVIEW_CONTEXT previewContext{};
	previewContext.isValid = input.isValid;
	previewContext.iLevelIndex = ETOUI(LEVEL::VALTAN_ARENA);
	previewContext.vBossPosition = input.vBossPosition;
	previewContext.fBossYawDegrees = input.fBossYawDegrees;
	previewContext.hasLocalPlayerPosition = input.hasLocalPlayerPosition;
	previewContext.vLocalPlayerPosition = input.vLocalPlayerPosition;
	CCameraTool::Publish_ActorPreviewContext(previewContext);
#endif

	// 맵 이펙트는 카메라 큐 유무와 별개로 서버 보스의 현재 stage를 샘플한다. 카메라 도구를 사용해도 이 시계는 계속 진행한다.
	m_MapEffectPlayer.Set_ServerPickups(m_Replication.Get_WorldPickups(), m_Replication.Get_LastServerTick());
	m_MapEffectPlayer.Update_ServerPresentation(boss, fTimeDelta);

	if (nullptr == m_pCamera)
	{
		End_CinematicCamera();
		return;
	}

	m_SourceCinematicPlayer.Update_SoundTails(fTimeDelta);

	const bool_t entranceWasPlaying = m_strSourceCinematic == "entrance";

	Prepare_SourceCinematicInput(input);
	VALTAN_CINEMATIC_CAMERA_POSE pose{};
	const bool_t hasCameraPose = m_ValtanCinematicCameraController.Update(input, fTimeDelta, pose);

	// 판단 3. 카메라·배우·이펙트·대사는 같은 서버 행동 시작 틱을 사용한다.
	// 카메라 컷이 먼저 끝날 수 있으므로 원본 연출은 자기 종료 시점까지 진행한다.
	if (!Update_SourceCinematic(input))
	{
		End_CinematicCamera();
		return;
	}

	if (!hasCameraPose)
	{
		// 마지막 후속 카메라 자세까지 같은 owner가 제출한다. 큐가 없는 평상시에는 반환할 카메라가 없다.
		if (m_bCinematicCameraApplied || m_ValtanCinematicCameraController.Is_ExitTransitionActive())
		{
			if (!Update_CinematicCameraExitTransition(fTimeDelta))
			{
				End_CinematicCameraOverride();
			}
		}
		else if (entranceWasPlaying != (m_strSourceCinematic == "entrance"))
		{
			// 입장 배우의 수명은 카메라와 다르다. 경계에서는 직전 명단에도 숨김·복원을 마친다.
			Sync_CinematicPlayerVisibility();
		}

		return;
	}

#ifdef _DEBUG
	// 서버 카메라 큐를 적용하기 전에 로컬 비교 카메라의 권한을 반환한다.
	End_ReferenceCamera(false);
#endif

	// 입장·엔딩 장면의 HUD 숨김은 복귀 블렌드까지 적용한다.
	// 전투 카메라가 이어지면 새 장면의 표시 조건으로 교체한다.
	m_bCinematicCameraHidesHUD = input.isBossDead || input.strPatternId == "VALTAN_ENTRANCE_CINEMATIC";
	m_bCinematicCameraHidesPlayers = input.strPatternId == "VALTAN_ENTRANCE_CINEMATIC";

	if (!m_bCinematicCameraApplied)
	{
		m_bCinematicRestoreFollowRequested = m_pCamera->Is_FollowRequested();
		m_pCinematicRestoreTarget = m_pCamera->Get_FollowTarget();
		m_pCamera->Set_FollowEnabled(false);
		m_pCamera->Set_FollowTarget(nullptr);

		if (!m_pCamera->Begin_PresentationOverride(
				static_cast<uint64_t>(input.iNetEntityId),
				CCamera::PRESENTATION_PRIORITY::SERVER_CINEMATIC))
		{
			m_pCamera->Set_FollowTarget(m_pCinematicRestoreTarget.lock());
			m_pCamera->Set_FollowEnabled(m_bCinematicRestoreFollowRequested);
			End_CinematicCamera();
			return;
		}

		m_bCinematicCameraApplied = true;
		m_iCinematicCameraOwnerId = static_cast<uint64_t>(input.iNetEntityId);
	}
	else if (nullptr != m_pCamera->Get_FollowTarget())
	{
		m_pCinematicRestoreTarget = m_pCamera->Get_FollowTarget();
		m_pCamera->Set_FollowEnabled(false);
		m_pCamera->Set_FollowTarget(nullptr);
	}

	if (m_iCinematicCameraOwnerId != static_cast<uint64_t>(input.iNetEntityId))
	{
		End_CinematicCamera();
		return;
	}

	if (!(pose.hasUp
			  ? m_pCamera->Apply_PresentationPoseWithUp(
					m_iCinematicCameraOwnerId,
					pose.vEye,
					pose.vLookAt,
					pose.vUp,
					pose.fFovYDegrees)
			  : m_pCamera
					->Apply_PresentationPose(m_iCinematicCameraOwnerId, pose.vEye, pose.vLookAt, pose.fFovYDegrees)))
	{
		End_CinematicCamera();
	}
}

// 호출 위치 · CLevel_ValtanArena::Update_CinematicCamera
// rotation.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool_t CLevel_ValtanArena::Update_CinematicCameraExitTransition(const f32_t fTimeDelta)
{
	// 판단 1. m_pCamera의 멤버 Apply_PresentationPoseWithUp에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_bCinematicCameraApplied || nullptr == m_pCamera || 0u == m_iCinematicCameraOwnerId ||
		!m_bCinematicRestoreFollowRequested || !m_ValtanCinematicCameraController.Is_ExitTransitionActive())
	{
		return false;
	}

	const shared_ptr<CTransform> followTarget = m_pCinematicRestoreTarget.lock();

	// 판단 2. followTarget의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == followTarget)
	{
		return false;
	}

	const vector_t targetPosition = followTarget->Get_State(STATE::POSITION);
	const float3_t positionOffset = m_FollowCameraProfile.positionOffset;
	const float3_t lookOffset = CArenaCameraProfile::LookOffset(m_FollowCameraProfile);
	VALTAN_CINEMATIC_CAMERA_POSE followPose{};

	XMStoreFloat3(&followPose.vEye, XMVectorSetW(targetPosition + XMLoadFloat3(&positionOffset), 1.f));
	XMStoreFloat3(&followPose.vLookAt, XMVectorSetW(targetPosition + XMLoadFloat3(&lookOffset), 1.f));
	followPose.fFovYDegrees = m_FollowCameraProfile.fovYDegrees;

	const auto rotation = m_FollowCameraProfile.rotationDegrees;
	const auto basis = XMMatrixRotationRollPitchYaw(
		XMConvertToRadians(rotation.x),
		XMConvertToRadians(rotation.y),
		XMConvertToRadians(rotation.z));

	XMStoreFloat3(&followPose.vUp, basis.r[1]);
	followPose.hasUp = true;

	VALTAN_CINEMATIC_CAMERA_POSE transitionPose{};

	if (!m_ValtanCinematicCameraController.Update_ExitTransition(followPose, fTimeDelta, transitionPose) ||
		!m_pCamera->Apply_PresentationPoseWithUp(
			m_iCinematicCameraOwnerId,
			transitionPose.vEye,
			transitionPose.vLookAt,
			transitionPose.vUp,
			transitionPose.fFovYDegrees))
	{
		return false;
	}

	if (!m_ValtanCinematicCameraController.Is_ExitTransitionActive())
	{
		End_CinematicCameraOverride();
	}

	return true;
}

void CLevel_ValtanArena::End_CinematicCameraOverride()
{
	// 판단 1. 카메라 해제는 이 레벨이 실제 적용한 연출에 대해서만 수행한다. 적용 때 발급받은 소유자 ID로 반납해 후속
	// 연출의 제어권을 건드리지 않는다.
	if (m_bCinematicCameraApplied && nullptr != m_pCamera)
	{
		if (0u != m_iCinematicCameraOwnerId)
		{
			m_pCamera->End_PresentationOverride(m_iCinematicCameraOwnerId);
		}

		m_pCamera->Set_FollowTarget(m_pCinematicRestoreTarget.lock());
		m_pCamera->Set_FollowEnabled(m_bCinematicRestoreFollowRequested);
	}

	m_pCinematicRestoreTarget.reset();
	m_bCinematicRestoreFollowRequested = false;
	m_bCinematicCameraApplied = false;
	m_bCinematicCameraHidesHUD = false;
	m_bCinematicCameraHidesPlayers = false;
	m_iCinematicCameraOwnerId = 0u;
	m_ValtanCinematicCameraController.Cancel_ExitTransition();
	Sync_CinematicPlayerVisibility();
}

void CLevel_ValtanArena::End_CinematicCamera()
{
	Stop_SourceCinematic();
	// 카메라 종료는 stage 이펙트나 배치 표면의 수명에 영향을 주지 않는다. 맵 오브젝트는 레벨 소유다.
	End_CinematicCameraOverride();
}

// 호출 위치 · CLevel_ValtanArena::Update
void CLevel_ValtanArena::Update_WorldDestructionPresentation(const f32_t fTimeDelta)
{
	const uint64_t generation = m_Replication.Get_WorldDestructionPresentationGeneration();

	if (generation != m_iObservedWorldDestructionPresentationGeneration)
	{
		if (!m_WorldDestructionDebrisPresentationRuntime.Reset_Presentation())
		{
			OutputDebugStringA(("[Level_ValtanArena][DestructionTransition] " +
								m_WorldDestructionDebrisPresentationRuntime.Get_Status() + "\n")
								   .c_str());
			/* 정리 실패 시 관측한 세대를 그대로 두고 다음 프레임에
			   다시 시도한다. 기존 전환 상태를 한꺼번에 복구하기
			   전까지 새 세대의 패킷을 샘플하지 않는다. */
			return;
		}

		m_iObservedWorldDestructionPresentationGeneration = generation;
	}

	if (m_Replication.Is_WorldDestructionSynchronized())
	{
		string transitionStatus;

		if (!m_WorldDestructionDebrisPresentationRuntime.Update_SourceTransitions(
				m_WorldDestructionProjectionDocument,
				m_WorldDestructionDebrisPresentationDocument,
				m_Replication.Get_WorldDestructionGroupStates(),
				m_Replication.Get_WorldDestructionServerTick(),
				m_ValtanEncounterReference.Get_FixedTickHz(),
				fTimeDelta,
				transitionStatus))
		{
			/* 이 레이어는 표현만 담당한다. 복제 계층이 이미 적용한
			   지속 Deploy 상태·충돌·내비게이션·낙하는 루트 또는
			   페이드 샘플이 실패해도 보존한다. */
			OutputDebugStringA(("[Level_ValtanArena][DestructionTransition] " + transitionStatus + "\n").c_str());
		}
	}

	/* 109 충격은 모든 그룹의 큐가 같은 프레임에 나온다.
	먼저 모아 배우 예산을 균등하게 나눠 앞 그룹이
	전부 써서 뒤쪽 원형 구역이 빠지는 일을 막는다. */
	vector<WORLD_DESTRUCTION_DEBRIS_CUE> pendingCues;
	LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE event;

	while (m_Replication.Try_Consume_WorldDestructionLiveEvent(event))
	{
		const WORLD_DESTRUCTION_DEBRIS_PROFILE* profile =
			m_WorldDestructionDebrisPresentationDocument.Find_Group(event.strGroupId);

		// 판단 1. profile의 멤버 strMutationId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == profile)
		{
			/* 무너지는 바닥 구역처럼 상태만 바꾸는 그룹에는 잔해
			생성 정의가 없다. 지속되는 지형 상태는 이미 적용됐다. */
			continue;
		}

		// 판단 2. 이번 순회의 ID 기준은 event이다. profile->strMutationId 값이 다르면 이 항목을 건너뛴다.
		if (profile->strMutationId != event.strMutationId)
		{
			OutputDebugStringA(
				"[Level_ValtanArena][DestructionDebris] "
				"Ignored a cue whose group/mutation does not match the published presentation.\n");
			continue;
		}

		const WORLD_DESTRUCTION_PROJECTION_GROUP* projectionGroup =
			m_WorldDestructionProjectionDocument.Find_Group(event.strGroupId);

		if (nullptr == projectionGroup || projectionGroup->strMutationId != event.strMutationId)
		{
			OutputDebugStringA(
				"[Level_ValtanArena][DestructionDebris] "
				"Ignored a cue with no joined projection group.\n");
			continue;
		}

		WORLD_DESTRUCTION_DEBRIS_CUE cue;
		cue.groupId = profile->strGroupId;
		cue.eventSequence = event.iEventSequence;
		cue.randomSeed = event.iRandomSeed;
		cue.emitters.reserve(profile->Emitters.size());

		// 판단 3. cue.emitters에 넣을 값은 profile->Emitters의 각 항목에서 가져온다.
		for (const WORLD_DESTRUCTION_DEBRIS_EMITTER& emitter : profile->Emitters)
		{
			WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE emitterCue;
			emitterCue.sourceRuntimePlacementId = emitter.iSourceRuntimePlacementId;
			emitterCue.suppressionAliasPlacementIds = emitter.SuppressionAliasPlacementIds;
			emitterCue.spawnOffset = emitter.vSpawnOffset;
			emitterCue.direction = emitter.vDirection;
			emitterCue.speedMetersPerSecond = emitter.fSpeedMetersPerSecond;
			emitterCue.gravityScale = emitter.fGravityScale;
			emitterCue.lifetimeSeconds = emitter.fLifetimeSeconds;
			emitterCue.suppressSource = !projectionGroup->bRemovesGround;
			cue.emitters.push_back(std::move(emitterCue));
		}

		pendingCues.push_back(std::move(cue));
	}

	/* 서버 이벤트 순서를 유지하고 각 큐에 배정할 수량만 계산한다. */
	size_t pendingEmitterCount = 0u;

	for (const WORLD_DESTRUCTION_DEBRIS_CUE& pendingCue : pendingCues)
	{
		pendingEmitterCount += pendingCue.emitters.size();
	}

	const uint32_t emitterShare = CWorldDestructionDebrisPresentationRuntime::Resolve_CueEmitterShare(
		m_WorldDestructionDebrisPresentationRuntime.Get_ActiveActorCount(),
		pendingCues.size(),
		pendingEmitterCount);

	for (const WORLD_DESTRUCTION_DEBRIS_CUE& pendingCue : pendingCues)
	{
		string cueStatus;

		if (!m_WorldDestructionDebrisPresentationRuntime.Play_Cue(pendingCue, emitterShare, cueStatus))
		{
			OutputDebugStringA(("[Level_ValtanArena][DestructionDebris] " + cueStatus + "\n").c_str());
		}
	}

	string status;

	if (!m_WorldDestructionDebrisPresentationRuntime.Post_Physics_Update(fTimeDelta, status))
	{
		OutputDebugStringA(("[Level_ValtanArena][DestructionDebris] " + status + "\n").c_str());
	}
}

// 호출 위치 · CLevel_ValtanArena::Update_RaidHUDAndController
void CLevel_ValtanArena::Update_StatusEffectText(const f32_t fTimeDelta)
{
	for (const REPLICATED_PLAYER_VIEW& player : m_NameplatePlayers)
	{
		const REPLICATED_PLAYER_HEALTH health = m_Replication.Get_PlayerHealth().Find(player.iNetEntityId);

		if (!health.hasSnapshot || health.iCurrentHp == 0u)
		{
			continue;
		}

		CStatusEffectTextView::REQUEST request{};
		request.iOwnerEntityId = player.iNetEntityId;
		request.pAnchor = player.pCharacter;

		if (health.isPatternBound && 0u != health.iPatternBindEndTick)
		{
			// 판단 1. 여러 스냅샷의 서버 기한이 같으면 같은 사건으로 취급한다.
			request.iOccurrenceKey = health.iPatternBindEndTick;
			request.strWord = L"\uC18D\uBC15";
			request.iColorRgb = 0x8041D9u;
			m_StatusEffectTextView.Submit(request);
		}

		if (0u != health.iInvulnerabilityZonePulseTick)
		{
			request.iOccurrenceKey = health.iInvulnerabilityZonePulseTick;
			request.strWord = L"\uBB34\uC801";
			request.iColorRgb = 0x3399FFu;
			m_StatusEffectTextView.Submit(request);
		}

		if (0u != health.iRonaunGrantTick)
		{
			request.iOccurrenceKey = health.iRonaunGrantTick;
			request.strWord = L"\uB85C\uB098\uC6B4\uC758 \uAE30\uC6B4";
			request.iColorRgb = 0xFFFFFFu;
			m_StatusEffectTextView.Submit(request);
		}
	}

	m_StatusEffectTextView.Update(fTimeDelta);
}

bool_t CLevel_ValtanArena::Apply_EncounterPropPresentation()
{
	const LostArk::Shared::S2C_ENCOUNTER_PROP_SYNC& props = m_Replication.Get_EncounterPropState();

	// 판단 1. props.Slots에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (props.Slots.empty())
	{
		return true;
	}

	if (props.strPropSetId != VALTAN_PILLAR_SET_ID || props.Slots.size() != VALTAN_PILLAR_SLOT_IDS.size())
	{
		OutputDebugStringA("[Level_ValtanArena][EncounterProps] Unknown prop set or slot count.\n");
		return false;
	}

	if (props.iEncounterEpoch == m_iObservedEncounterPropEpoch &&
		props.iServerTick == m_iObservedEncounterPropServerTick)
	{
		return true;
	}

	vector<pair<uint64_t, DEPLOY_PROP_STATE>> states;
	states.reserve(props.Slots.size());

	/* 슬롯마다 큐 하나를 처리한다. 자기 틱에 파괴된 슬롯을
	   아직 서 있는 이웃 슬롯과 합치지 않는다. */
	vector<WORLD_DESTRUCTION_DEBRIS_CUE> burstCues;

	for (size_t index = 0u; index < props.Slots.size(); ++index)
	{
		const LostArk::Shared::ENCOUNTER_PROP_SLOT_WIRE& slot = props.Slots[index];

		if (slot.strSlotId != VALTAN_PILLAR_SLOT_IDS[index])
		{
			OutputDebugStringA("[Level_ValtanArena][EncounterProps] Slot order or identity is invalid.\n");
			return false;
		}

		DEPLOY_PROP_STATE deployState = DEPLOY_PROP_STATE::INTACT;

		switch (slot.eState)
		{
		case LostArk::Shared::ENCOUNTER_PROP_STATE::HIDDEN:
			deployState = DEPLOY_PROP_STATE::DESPAWNED;
			break;
		case LostArk::Shared::ENCOUNTER_PROP_STATE::SPAWNING:
		case LostArk::Shared::ENCOUNTER_PROP_STATE::INTACT:
		case LostArk::Shared::ENCOUNTER_PROP_STATE::BREAKING:
			deployState = DEPLOY_PROP_STATE::INTACT;
			break;
		default:
			return false;
		}

		/* 서버가 같은 BREAKING 상태를 여러
		   번 보내도 슬롯의 상태 버전별로 파편을 한
		   번만 생성한다. */
		if (LostArk::Shared::ENCOUNTER_PROP_STATE::BREAKING == slot.eState && 0u != slot.iStateVersion &&
			m_FiredEncounterPropBurstVersions[index] != slot.iStateVersion)
		{
			WORLD_DESTRUCTION_DEBRIS_CUE burstCue{};
			burstCue.groupId = slot.strSlotId;
			burstCue.eventSequence = slot.iStateVersion;
			burstCue.randomSeed = slot.iOccurrenceSequence;
			WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE emitter{};
			emitter.sourceRuntimePlacementId = VALTAN_PILLAR_SLOT_PLACEMENT_IDS[index];
			emitter.direction = float3_t(0.f, 1.f, 0.f);
			emitter.speedMetersPerSecond = VALTAN_PILLAR_BURST_SPEED_METERS_PER_SECOND;
			emitter.gravityScale = VALTAN_PILLAR_BURST_GRAVITY_SCALE;
			emitter.lifetimeSeconds = VALTAN_PILLAR_BURST_LIFETIME_SECONDS;
			emitter.spreadDegrees = BURST_DEBRIS_SPREAD_DEGREES;
			burstCue.emitters.push_back(std::move(emitter));
			burstCues.push_back(std::move(burstCue));
			m_FiredEncounterPropBurstVersions[index] = slot.iStateVersion;
		}

		states.emplace_back(VALTAN_PILLAR_SLOT_PLACEMENT_IDS[index], deployState);
	}

	if (!m_DeployRuntime.Set_States(states))
	{
		return false;
	}
#ifdef _DEBUG
	/* 서버에서 적용한 동기화 내용을 기록해 기믹
	이벤트 자체가 오지 않은 경우와 표현 실패를
	구분한다. 상태는 기둥 생성·파괴 때만 바뀌므로
	매 프레임 대신 전환당 한 줄만 남긴다. */
	{
		size_t hiddenCount = 0u;
		size_t intactCount = 0u;
		size_t breakingCount = 0u;

		for (const LostArk::Shared::ENCOUNTER_PROP_SLOT_WIRE& slot : props.Slots)
		{
			if (LostArk::Shared::ENCOUNTER_PROP_STATE::HIDDEN == slot.eState)
			{
				++hiddenCount;
			}
			else if (LostArk::Shared::ENCOUNTER_PROP_STATE::BREAKING == slot.eState)
			{
				++breakingCount;
			}
			else
			{
				++intactCount;
			}
		}

		char_t summary[192]{};
		(void)std::snprintf(
			summary,
			sizeof(summary),
			"[Level_ValtanArena][EncounterProps] sync epoch %u tick %u: "
			"%zu slots, HIDDEN %zu INTACT %zu BREAKING %zu\n",
			props.iEncounterEpoch,
			props.iServerTick,
			props.Slots.size(),
			hiddenCount,
			intactCount,
			breakingCount);
		OutputDebugStringA(summary);
	}
	/* 석비 모델은 맵 추출물과 단위·위쪽
	축이 다르다. 올릴 때 실제 그려진
	크기를 기록해 존재 여부와 크기를 함께
	점검할 수 있게 한다. */
	for (size_t index = 0u; index < props.Slots.size(); ++index)
	{
		// 판단 2. INTACT와 props.Slots가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (LostArk::Shared::ENCOUNTER_PROP_STATE::INTACT != props.Slots[index].eState)
		{
			continue;
		}

		const shared_ptr<CDeployPropObject> raised = m_DeployRuntime.Find(VALTAN_PILLAR_SLOT_PLACEMENT_IDS[index]);
		float3_t center{};
		float3_t halfExtents{};

		if (nullptr == raised || !raised->Get_WorldBounds(center, halfExtents))
		{
			continue;
		}

		char_t line[192]{};
		(void)std::snprintf(
			line,
			sizeof(line),
			"[Level_ValtanArena][EncounterProps] %s raised at "
			"(%.2f, %.2f, %.2f) height %.2fm radius %.2fm\n",
			props.Slots[index].strSlotId.c_str(),
			center.x,
			center.y,
			center.z,
			halfExtents.y * 2.f,
			(std::max)(halfExtents.x, halfExtents.z));
		OutputDebugStringA(line);
	}
#endif
	for (const WORLD_DESTRUCTION_DEBRIS_CUE& burstCue : burstCues)
	{
		string cueStatus;

		/* 저작된 12조각 파편 정의가 없어도 서버의 HIDDEN
		   상태가 석비를 제거한다. 큐를 거절하면 파편 표현만
		   생략한다. */
		if (!m_WorldDestructionDebrisPresentationRuntime.Play_Cue(burstCue, 1u, cueStatus))
		{
			OutputDebugStringA(("[Level_ValtanArena][EncounterProps] " + cueStatus + "\n").c_str());
		}
	}

	m_iObservedEncounterPropEpoch = props.iEncounterEpoch;
	m_iObservedEncounterPropServerTick = props.iServerTick;

	return true;
}

// 호출 위치 · CLevel_ValtanArena::Update_RaidHUDAndController
void CLevel_ValtanArena::Update_DeadScene(const bool_t isBlockedByRaidClear, const f32_t fTimeDelta)
{
	// 판단 1. m_pDeadSceneView의 멤버 Update에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pDeadSceneView)
	{
		return;
	}

	m_pDeadSceneView->Update(fTimeDelta);

	using LostArk::Shared::PLAYER_ACTION_STATE;
	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	const bool_t isDead = !isBlockedByRaidClear && player.isValid && PLAYER_ACTION_STATE::DEAD == player.eAction;

	/* 기존 Render_DeadScene에서 화면 전체에 그리던 AddRectFilled(IM_COL32(0,0,0,160))
	처리를 White1x1에 색을 입힌 실제 DeadScene_Dim 슬롯이 담당한다. */
	m_pDeadSceneView->Set_SlotVisible("DeadScene_Dim", isDead && !m_Replication.Is_Spectating());
	m_pDeadSceneView->Set_SlotVisible("DeadScene_PanelBg", isDead && !m_Replication.Is_Spectating());
	m_pDeadSceneView->Set_SlotVisible("DeadScene_WingedArch", isDead && !m_Replication.Is_Spectating());
	m_pDeadSceneView->Set_SlotVisible("DeadScene_Effect", isDead && !m_Replication.Is_Spectating());
	m_pDeadSceneView->Set_SlotVisible("DeadScene_ReviveButton", isDead);
	// 관전은 표현 대상을 바꾼다. 부활은 타입이 지정된 게임플레이 명령으로 제출한다.
	m_pDeadSceneView->Set_SlotVisible("DeadScene_SpectateButton", isDead);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_SpectateBorder", isDead);
	/* CRaidHUDPresenter::Render_DeathText의 글자 위치를 잡는 저작 도구용 표식이다.
	실제 플레이에서는 생존·사망 상태에 관계없이 숨긴다. */
	m_pDeadSceneView->Set_SlotVisible("DeadScene_TitleTextMarker", false);
	m_pDeadSceneView->Set_SlotVisible("DeadScene_ReviveMessageMarker", false);

	if (!isDead)
	{
		CCombatHUDViewModel::Get().Set_DeadSceneTextRects({});
		return;
	}

	/* CRaidHUDPresenter::Render_DeathText() in the product text pass has no access to this Level's
	m_pDeadSceneView -- push the live, Tool-editable rects through the same Level -> ViewModel ->
	UI path the rest of the combat HUD uses instead of hand-copying these numbers into
	MainApp.cpp, which is exactly what went stale and made the title/button text drift off after
	the panel was repositioned in the Tool. The "부활"/"관전하기" labels are drawn ON their own
	buttons, so those two read the button slots' own rects directly -- DeadScene_ReviveMessageMarker
	is a separate free-standing box above the revive button, unrelated to that label. */
	{
		HUD_DEADSCENE_TEXT_RECTS textRects;
		textRects.isSpectating = m_Replication.Is_Spectating();
		textRects.isValid = m_pDeadSceneView->Get_SlotRect(
								"DeadScene_TitleTextMarker",
								textRects.fTitleX,
								textRects.fTitleY,
								textRects.fTitleWidth,
								textRects.fTitleHeight) &&
							m_pDeadSceneView->Get_SlotRect(
								"DeadScene_ReviveButton",
								textRects.fReviveTextX,
								textRects.fReviveTextY,
								textRects.fReviveTextWidth,
								textRects.fReviveTextHeight) &&
							m_pDeadSceneView->Get_SlotRect(
								"DeadScene_SpectateButton",
								textRects.fSpectateX,
								textRects.fSpectateY,
								textRects.fSpectateWidth,
								textRects.fSpectateHeight) &&
							m_pDeadSceneView->Get_SlotRect(
								"DeadScene_ReviveMessageMarker",
								textRects.fMessageX,
								textRects.fMessageY,
								textRects.fMessageWidth,
								textRects.fMessageHeight);
		CCombatHUDViewModel::Get().Set_DeadSceneTextRects(textRects);
	}

	f32_t spectateX = 0.f, spectateY = 0.f, spectateWidth = 0.f, spectateHeight = 0.f;

	if (m_pDeadSceneView->Get_SlotRect("DeadScene_SpectateButton", spectateX, spectateY, spectateWidth, spectateHeight))
	{
		auto& router = CUIInputRouter::Get();

		const auto width = m_pDeadSceneView->Get_ResolutionWidth();
		const auto height = m_pDeadSceneView->Get_ResolutionHeight();

		if (router.Is_Hovered(spectateX, spectateY, spectateWidth, spectateHeight, width, height))
		{
			router.Claim_Mouse_This_Frame();

			if (router.Is_Clicked(spectateX, spectateY, spectateWidth, spectateHeight, width, height) &&
				m_Replication.Cycle_SpectateTarget())
			{
				Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
				Bind_CameraToLocalCharacter();
			}
		}
	}

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	if (!m_pDeadSceneView->Get_SlotRect("DeadScene_ReviveButton", fX, fY, fWidth, fHeight))
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fResolutionWidth = m_pDeadSceneView->Get_ResolutionWidth();
	const f32_t fResolutionHeight = m_pDeadSceneView->Get_ResolutionHeight();

	if (Router.Is_Hovered(fX, fY, fWidth, fHeight, fResolutionWidth, fResolutionHeight))
	{
		Router.Claim_Mouse_This_Frame();

		// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
		if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fResolutionWidth, fResolutionHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			m_PlayerController.Request_Revive();
		}
	}
}

void CLevel_ValtanArena::Update_TestTransaction()
{
	LostArk::Shared::S2C_VALTAN_TEST_RESULT result{};

	while (CNetworkManager::Get().Try_Consume_ValtanTestResult(result))
	{
		// 판단 1. result.iRequestSequence와 m_PendingTestRequest.iSequence가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서
		// 건너뛴다.
		if (!m_PendingTestRequest.Is_Active() || result.iRequestSequence != m_PendingTestRequest.iSequence)
		{
			continue;
		}

		if (result.eOperation != m_PendingTestRequest.eOperation ||
			result.iTargetHealthBar != m_PendingTestRequest.iTargetHealthBar)
		{
			/* 순번만으로 응답을 식별할 수 없다. 서버가 돌려준 원래 요청
			전체가 일치할 때까지 기다려 다른 UI 동작을 완료 처리하지 않는다. */
			m_strTestStatus = "Ignored a mismatched Server verdict; retrying the exact request.";
			continue;
		}

		m_PendingTestRequest = {};
		m_strTestStatus = Describe_TestResult(result.eResult);
	}

	if (!m_PendingTestRequest.Is_Active())
	{
		return;
	}

	const uint64_t now = Get_TestMonotonicMilliseconds();

	if (now - m_PendingTestRequest.iLastSentAtMilliseconds < TEST_RETRY_INTERVAL_MILLISECONDS)
	{
		return;
	}

	if (m_PendingTestRequest.iRetryCount >= TEST_MAX_RETRY_COUNT)
	{
		m_PendingTestRequest = {};
		m_strTestStatus = "Server verdict timed out after three bounded retries.";
		return;
	}

	++m_PendingTestRequest.iRetryCount;
	m_PendingTestRequest.iLastSentAtMilliseconds = now;

	const bool_t sent = CNetworkManager::Get().Send_ValtanTest(
		m_PendingTestRequest.iSequence,
		m_PendingTestRequest.eOperation,
		m_PendingTestRequest.iTargetHealthBar);

	m_strTestStatus = sent ? "Waiting for the Server verdict after a bounded retry..."
						   : "The bounded retry could not be sent; it will not retry immediately.";
}

// 디버그 발탄 보스 명령에 대한 서버 월드 엔티티 생성 결과를 소비해 요청 상태를 갱신한다.
void CLevel_ValtanArena::Update_DebugValtanBossCommand()
{
	S2C_WORLD_ENTITY_SPAWN_RESULT result{};
	uint64_t token = 0u;

	while (CNetworkManager::Get().Try_Consume_WorldEntitySpawnResult(result, &token))
	{
		// 판단 1. 이번 순회의 ID 기준은 "boss.valtan.center"이다. result.strPlacementId 값이 다르면 이 항목을 건너뛴다.
		if (!m_iDebugValtanSpawnToken || token != m_iDebugValtanSpawnToken ||
			result.strPlacementId != "boss.valtan.center")
		{
			continue;
		}

		if (result.eResult == WORLD_ENTITY_SPAWN_RESULT::REJECTED)
		{
			m_iDebugValtanSpawnToken = 0u;
			m_iDebugValtanCommandStartedMs = 0u;
			m_bDebugValtanCommandFailed = true;
			m_strDebugValtanBossCommandStatus = "Server rejected the Valtan spawn request.";
		}
	}

	if (m_iDebugValtanSpawnToken && Has_DebugValtanBoss())
	{
		m_iDebugValtanSpawnToken = 0u;
		m_iDebugValtanCommandStartedMs = 0u;
		m_strDebugValtanBossCommandStatus = "Valtan Server spawn and primary presentation are ready.";
	}

	if (Is_DebugValtanBossCommandPending() && GetTickCount64() - m_iDebugValtanCommandStartedMs > 10000u)
	{
		m_iDebugValtanSpawnToken = 0u;
		m_bDebugValtanDespawnPending = false;
		m_iDebugValtanCommandStartedMs = 0u;
		m_bDebugValtanCommandFailed = true;
		m_strDebugValtanBossCommandStatus = "Valtan command timed out before its replicated result; retry the command.";
	}
}

// 호출 위치 · CLevel_ValtanArena::Set_ArenaPreset
bool_t CLevel_ValtanArena::Submit_Test(
	const LostArk::Shared::VALTAN_TEST_OPERATION operation, const uint32_t explicitCommandPayload)
{
	if (nullptr == m_Replication.Get_LocalCharacter())
	{
		m_strTestStatus = "Wait for the local character snapshot before sending a test.";
		return false;
	}

	// 판단 1. 현재 플레이어가 있고 이전 테스트의 응답을 기다리지 않을 때만 새 명령을 보낸다. 요청을 하나씩 관리해야
	// 서버 결과가 어느 실행에 대한 것인지 명확하다.
	if (m_PendingTestRequest.Is_Active())
	{
		m_strTestStatus = "Another test transaction must finish before this request.";
		return false;
	}

	/* 레벨의 기존 패턴·체력바·타임라인 브라우저는 제거됐다. 이 응답 추적은
	   화면에 보이는 서버 아레나 프리셋에만 사용한다. 제품 패턴 재생은
	   ValtanBossTool의 고정 ID와 revision CAS로 제출한다. */
	if (LostArk::Shared::VALTAN_TEST_OPERATION::SET_ARENA_PRESET != operation)
	{
		m_strTestStatus = "Legacy Valtan Pattern test controls are retired; use Complete Play.";
		return false;
	}

	if (explicitCommandPayload < static_cast<uint32_t>(LostArk::Shared::VALTAN_ARENA_PRESET::FRESH) ||
		explicitCommandPayload >= static_cast<uint32_t>(LostArk::Shared::VALTAN_ARENA_PRESET::END))
	{
		m_strTestStatus = "Arena preset identity is invalid.";
		return false;
	}

	const uint32_t sequence = 0u == m_iNextTestRequestSequence ? 1u : m_iNextTestRequestSequence;

	if (!CNetworkManager::Get().Send_ValtanTest(sequence, operation, explicitCommandPayload))
	{
		m_strTestStatus = "Could not send the test request.";
		return false;
	}

	m_iNextTestRequestSequence = (numeric_limits<uint32_t>::max)() == sequence ? 1u : sequence + 1u;
	m_PendingTestRequest.iSequence = sequence;
	m_PendingTestRequest.eOperation = operation;
	m_PendingTestRequest.iTargetHealthBar = explicitCommandPayload;
	m_PendingTestRequest.iLastSentAtMilliseconds = Get_TestMonotonicMilliseconds();
	m_PendingTestRequest.iRetryCount = 0u;
	m_strTestStatus = "Waiting for the Server verdict...";

	return true;
}

bool_t CLevel_ValtanArena::Load_TriggerMarkers()
{
	/* 쿠크세이튼과 같은 방식으로 서버가 게시한 문서에서 트리거 박스
	   중심을 읽어 표식을 둔다. 위치를 복사하거나 추측하지 않는다. */
	static constexpr const char* VALTAN_AREA_ID = "LV_LUT_HEARTRB_ED";

	/* 서버의 보스 입장 ID를 그대로 쓴다. Stage_Boss에 들어가면 보스가 시작되고
	   플레이어는 Stage_Boss_ArenaEntry 박스로 이동한다. */
	static constexpr const char* BOSS_ENTRY_TRIGGER_ID = "Stage_Boss";
	static constexpr const char* BOSS_ARRIVAL_TRIGGER_ID = "Stage_Boss_ArenaEntry";
	CWorldGameplayDocument document;
	string status;

	if (!document.Load(
			CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / string(VALTAN_AREA_ID) / "Gameplay.world.json"),
			string(VALTAN_AREA_ID),
			status))
	{
		OutputDebugStringA(("[ValtanTriggerMarker] " + status + "\n").c_str());
		return false;
	}

	vector<TRIGGER_MARKER> staged;

	m_bEntryAssemblyLoaded = false;

	// 판단 1. staged에 넣을 값은 document.Get_Placements()의 각 항목에서 가져온다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		if (WORLD_PLACEMENT_KIND::TRIGGER_BOX != placement.eKind || !placement.isEnabled)
		{
			continue;
		}

		if (placement.placementId == "Stage_Boss_Assembly")
		{
			m_EntryAssemblyPosition = placement.position;
			m_EntryAssemblyHalfExtents = placement.halfExtents;
			m_fEntryAssemblyYaw = placement.yawDegrees;
			m_bEntryAssemblyLoaded = true;
			continue;
		}

		/* 표식은 플레이어가 밟고 출발할 박스에 둔다. 도착을 제외한
		   이동 박스와 보스 진입 박스가 대상이다.
		   Stage_Boss는 activateEncounter이지만
		   ArenaEntry로 이동시키므로 출발점이다. 웨이브
		   활성 지점과 Stage_MiniBoss의 목적지에 있는
		   Stage_MiniBoss_Spawn은 도착 지점이므로
		   생략한다. */
		if (1u != placement.triggerEvents.size())
		{
			continue;
		}

		const bool bossEntry = BOSS_ENTRY_TRIGGER_ID == placement.placementId;
		const bool departureMove = WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER == placement.triggerEvents.front().eKind &&
								   BOSS_ARRIVAL_TRIGGER_ID != placement.placementId;

		if (!bossEntry && !departureMove)
		{
			continue;
		}

		TRIGGER_MARKER marker;
		marker.placementId = placement.placementId;
		XMStoreFloat4x4(
			&marker.rootWorld,
			XMMatrixTranslation(placement.position.x, placement.position.y, placement.position.z));
		staged.push_back(std::move(marker));
	}

	Clear_TriggerMarkers();
	m_TriggerMarkers = std::move(staged);

	return true;
}

// m_strEntryAuraAsset, m_TriggerMarkers에 보관한 항목을 비운다. m_EntryAuraHandle를 {}로 되돌린다.
void CLevel_ValtanArena::Clear_TriggerMarkers()
{
	CEffectPresentationService::Stop_WorldRoot(m_EntryAuraHandle);
	m_EntryAuraHandle = {};
	m_strEntryAuraAsset.clear();

	for (auto& marker : m_TriggerMarkers)
	{
		CEffectPresentationService::Stop_WorldRoot(marker.handle);
	}

	m_TriggerMarkers.clear();
}

// 호출 위치 · CLevel_ValtanArena::Update_RaidHUDAndController
// deltaSeconds가 유한하지 않은 경우 또는 deltaSeconds 값이 0.f 미만인 경우 이 단계에서 반환한다.
void CLevel_ValtanArena::Update_TriggerMarkerClocks(const f32_t deltaSeconds)
{
	// 판단 1. 트리거 마커의 경과 시간은 유효한 양의 방향 프레임 시간으로만 전진한다. 이미 사라진 마커와 아직 시계가
	// 시작되지 않은 마커는 갱신에서 뺀다.
	if (!std::isfinite(deltaSeconds) || deltaSeconds < 0.f)
	{
		return;
	}

	for (auto& marker : m_TriggerMarkers)
	{
		if (marker.retired)
		{
			continue;
		}

		if (marker.clockStarted)
		{
			marker.seconds = std::fmod(marker.seconds + deltaSeconds, 7.f);
		}

		marker.clockStarted = true;
	}
}

// 호출 위치 · CLevel_ValtanArena::Update_RaidHUDAndController
// m_fEntryAssemblyYaw를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다. humans 항목을 정렬해 후속 작업에 넘긴다.
void CLevel_ValtanArena::Update_EntryAssembly(const f32_t deltaSeconds)
{
	using Intent = CRaidGateProgressView::INTENT;
	S2C_GATE_PROGRESS_STATE state{};

	while (m_pPlayerCommandSink && m_pPlayerCommandSink->Consume_GateProgressState(state))
	{
		// 판단 1. 이번 순회의 ID 기준은 WORLD_ID::VALTAN_ARENA이다. state.eWorldId 값이 다르면 이 항목을 건너뛴다.
		if (state.eWorldId != WORLD_ID::VALTAN_ARENA)
		{
			continue;
		}

		m_EntryGateState = state;

		if (state.bClosed)
		{
			m_GateProgressView.Close_Prompt();

			if (state.eResult != GATE_PROGRESS_VOTE_RESULT::ALL_ACCEPTED)
			{
				m_GateProgressView.Show_Notice(
					L"\uB808\uC774\uB4DC \uC785\uC7A5\uC774 \uCDE8\uC18C\uB418\uC5C8\uC2B5\uB2C8\uB2E4.",
					4.f);
			}
		}
	}

	const bool available = m_bEntryAssemblyLoaded && !m_EntryGateState.iCurrentGate &&
						   !CCombatHUDViewModel::Get().Get_Boss().isValid && !Is_CinematicHUDSuppressed() &&
						   m_fRaidClearElapsedSeconds < 0.f;

	const auto& roster = m_Replication.Get_PartyRoster();
	vector<const REPLICATED_PLAYER_VIEW*> humans;

	// 판단 2. humans에 넣을 값은 m_NameplatePlayers의 각 항목에서 가져온다.
	for (const auto& player : m_NameplatePlayers)
	{
		if (player.eControlKind == PLAYER_CONTROL_KIND::HUMAN)
		{
			humans.push_back(&player);
		}
	}

	std::sort(
		humans.begin(),
		humans.end(),
		[](const auto* a, const auto* b)
		{
			return a->iPlayerId < b->iPlayerId;
		});

	// 판단 3. roster.Members에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!roster.Members.empty())
	{
		const auto leader = std::find_if(
			humans.begin(),
			humans.end(),
			[&](const auto* player)
			{
				return player->iNetEntityId == roster.Members.front().iNetEntityId;
			});

		if (leader != humans.end())
		{
			std::rotate(humans.begin(), leader, leader + 1);
		}
	}

	bool occupied = available && !humans.empty() && humans.size() <= 4u;
	vector<PLAYER_ID> participants;
	const float yaw = XMConvertToRadians(m_fEntryAssemblyYaw), cosine = std::cos(yaw), sine = std::sin(yaw);

	for (const auto* player : humans)
	{
		participants.push_back(player->iPlayerId);

		const auto character = player->pCharacter.lock();

		// 판단 4. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!character || !character->Get_Transform() ||
			!m_Replication.Get_PlayerHealth().Find(player->iNetEntityId).iCurrentHp)
		{
			occupied = false;
			continue;
		}

		float3_t position;

		XMStoreFloat3(&position, character->Get_Transform()->Get_State(STATE::POSITION));

		const float dx = position.x - m_EntryAssemblyPosition.x, dz = position.z - m_EntryAssemblyPosition.z;
		occupied =
			occupied &&
			std::abs(cosine * dx - sine * dz) <= m_EntryAssemblyHalfExtents.x + WorldCollision::PLAYER_HALF_EXTENT_X &&
			std::abs(sine * dx + cosine * dz) <= m_EntryAssemblyHalfExtents.z + WorldCollision::PLAYER_HALF_EXTENT_Z &&
			std::abs(position.y + WorldCollision::PLAYER_CENTER_OFFSET_Y - m_EntryAssemblyPosition.y) <=
				m_EntryAssemblyHalfExtents.y + WorldCollision::PLAYER_HALF_EXTENT_Y;
	}

	const auto tick = m_Replication.Get_LastServerTick();

	if (!occupied || participants != m_EntryAssemblyParticipants)
	{
		m_bEntryAssemblyOccupied = false;
		m_iEntryAssemblyStartTick = 0u;
		m_EntryAssemblyParticipants = participants;
		m_fEntryAssemblySecondsLeft = 10.f;
	}

	if (occupied)
	{
		if (!m_bEntryAssemblyOccupied)
		{
			m_iEntryAssemblyStartTick = tick;
		}

		m_bEntryAssemblyOccupied = true;

		const auto elapsed = tick - m_iEntryAssemblyStartTick;

		if (elapsed > 0x7fffffffu)
		{
			m_iEntryAssemblyStartTick = tick;
			m_fEntryAssemblySecondsLeft = 10.f;
		}
		else
		{
			m_fEntryAssemblySecondsLeft = (std::max)(0.f, 10.f - static_cast<float>(elapsed) / 30.f);
		}
	}

	m_GateProgressView.Set_Button(
		m_bRaidClearReturnAvailable ? CRaidGateProgressView::BUTTON::EXIT : CRaidGateProgressView::BUTTON::NONE,
		true);

	const auto intent = m_GateProgressView.Update(deltaSeconds);

	if (m_pPlayerCommandSink && intent == Intent::EXIT)
	{
		m_pPlayerCommandSink->Request_ReturnToBern(m_iNextReturnToBernSequence++);
	}

	if (!available)
	{
		CEffectPresentationService::Stop_WorldRoot(m_EntryAuraHandle);
		m_EntryAuraHandle = {};
		m_strEntryAuraAsset.clear();
		return;
	}

	const string asset = occupied ? "effect.world.entry_aura.active" : "effect.world.entry_aura";

	if (asset == m_strEntryAuraAsset)
	{
		return;
	}

	EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
	desc.iLevelIndex = ETOUI(LEVEL::VALTAN_ARENA);
	desc.strPlacementId = "valtan.entry.assembly";
	desc.strEffectAssetId = asset;
	desc.bOwnerSustainedSourceLoops = true;
	XMStoreFloat4x4(
		&desc.RootWorld,
		XMMatrixRotationY(yaw) *
			XMMatrixTranslation(m_EntryAssemblyPosition.x, m_EntryAssemblyPosition.y, m_EntryAssemblyPosition.z));
	EFFECT_WORLD_ROOT_HANDLE staged;
	string status;

	if (!CEffectPresentationService::Spawn_LevelPlacement(desc, staged, status))
	{
		return;
	}

	CEffectPresentationService::Commit_PendingWorldRootSpawns({staged});

	if (!CEffectPresentationService::Update_WorldRoot(staged, desc.RootWorld))
	{
		CEffectPresentationService::Stop_WorldRoot(staged);
		return;
	}

	CEffectPresentationService::Stop_WorldRoot(m_EntryAuraHandle);
	m_EntryAuraHandle = staged;
	m_strEntryAuraAsset = asset;
}
NS_END

#ifdef _DEBUG
void CLevel_ValtanArena::Update_DebugRaidClearKey()
{
	// 판단 1. 텍스트를 입력 중이면 O 키를 레이드 클리어 단축키로 소비하지 않는다. 키를 누른 첫 프레임만 처리해 길게
	// 누른 입력이 여러 번 실행되지 않게 한다.
	if (ImGui::GetIO().WantTextInput || CUIInputRouter::Get().Is_TextInputActive())
	{
		return;
	}

	const HWND hForeground = GetForegroundWindow();
	DWORD foregroundProcessId = {};
	const bool_t windowFocused = nullptr != hForeground &&
								 0 != GetWindowThreadProcessId(hForeground, &foregroundProcessId) &&
								 GetCurrentProcessId() == foregroundProcessId;
	const bool_t oDown = windowFocused && CUIInputRouter::Get().Is_ShortcutKeyDown('O');

	/* 보스를 처치하지 않아도 Update_RaidClear의 타임라인을 0부터
	시작하는 클라이언트 전용 테스트다. 서버 명령을 보내지 않는다. */
	if (oDown && !m_bDebugRaidClearKeyDown)
	{
		Trigger_RaidClear();
	}

	m_bDebugRaidClearKeyDown = oDown;
}
#endif

/* 원본 EpicGateCommonClearFrame은 TweenMax.delayedCall(startFrame/40,
...)로 비어 있는 시작 구간을 기다리고
resultMc.gotoAndPlay(startFrame)로 표시한다. currentFrame이 totalFrames에
닿으면 onUpdateFrameCheck()가 즉시 숨긴다. result_101의 startFrame=90,
holdFrame=296, 40fps를 기준으로 아래 시간을 정한다. 원본 309프레임
전체 도형 대신 등장·유지·종료의 외곽 흐름을 재현한다. */

NS_BEGIN(Client)
void CLevel_ValtanArena::Update_RaidClear(f32_t fTimeDelta)
{
	if (nullptr == m_pRaidClearView)
	{
		return;
	}

	/* CCombatHUDViewModel::Get_BossDeadRaw()에서 표시
	필터를 거치지 않은 사망 여부를 읽는다. CClientReplication은
	DEAD 스냅샷이나, 보통 다음 스냅샷 전에 도착해 보스를 제거하는 신뢰성 있는
	DEAD 제거 통지에서 값을 설정한다. 그래서 BossCombat revision
	검증이 클리어 종료 시점을 가리지 않는다. */
	const bool_t isBossDead = CCombatHUDViewModel::Get().Get_BossDeadRaw();

	/* 사망을 새로 감지할 때만 시작한다. 보스가 살아
	있다는 이유로 화면을 닫지 않아 Update_DebugRaidClearKey()로
	시작한 테스트도 자체 타임라인을 끝까지 재생한다. */
	const bool_t waitForFinale = m_bSourceDeathStarted && !m_bSourceDeathFinished;

	// 판단 1. 보스가 살아 있다 죽는 경계를 한 번만 감지하되 최종 연출을 기다릴 때는 죽음 상태를 미리 소비하지 않는다.
	// 피날레가 끝나야 클리어 화면을 시작할 수 있다.
	if (isBossDead && !m_bRaidClearWasBossDead && !waitForFinale)
	{
		Trigger_RaidClear();
	}

	if (!waitForFinale)
	{
		m_bRaidClearWasBossDead = isBossDead;
	}

	/* Release에는 Debug O 키가 없다. 명시한
	   프로세스 환경 설정으로 QA가 복귀 버튼을 미리 열 수 있으며
	   클리어 전 테스트 이동은 서버도 같은 설정을 켜야 허용한다.
	   기본 제품 흐름은 서버가 확정한 사망으로 시작한다. */
	if (!isBossDead && m_fRaidClearElapsedSeconds < 0.f && Is_RaidClearTestModeEnabled())
	{
		m_fRaidClearElapsedSeconds = RAIDCLEAR_TOTAL_SECONDS;
		OutputDebugStringA("[Level_ValtanArena] Raid Clear Release test mode enabled.\n");
	}

	const f32_t fPreviousElapsedSeconds = m_fRaidClearElapsedSeconds;

	if (m_fRaidClearElapsedSeconds >= 0.f)
	{
		m_fRaidClearElapsedSeconds += fTimeDelta;
	}

	/* 쿠크세이튼처럼 클리어 표시가 끝나는 순간 시상 화면을 연다. 실제 프레임이 종료
	   시각을 지날 때 처리하므로 위의 테스트가 이미 지난 시각으로 건너뛰면 생략한다. */
	if (nullptr != m_pMvpResultView && fPreviousElapsedSeconds >= 0.f &&
		fPreviousElapsedSeconds < RAIDCLEAR_TOTAL_SECONDS && m_fRaidClearElapsedSeconds >= RAIDCLEAR_TOTAL_SECONDS)
	{
		Show_MvpResult(false);
	}

	const bool_t isMvpVisible = nullptr != m_pMvpResultView && m_pMvpResultView->Is_Visible();

	/* 원본 epicgatecommonclear.gfx는
	소리를 내장하지 않아 추출한
	Sound/UI/System/sys_raid_success1__457395004.wav를
	이곳에서 재생한다.

	빈 RAIDCLEAR_REVEAL_SECONDS
	구간이 지나 화면이 나타날 때 5.77초짜리
	소리를 시작한다. 테스트에서
	RAIDCLEAR_TOTAL_SECONDS로 건너뛴 뒤에는 소리가
	나지 않도록 재생 여부를 기록한다. */
	if (!m_bRaidClearCuePlayed && m_fRaidClearElapsedSeconds >= RAIDCLEAR_REVEAL_SECONDS &&
		m_fRaidClearElapsedSeconds < RAIDCLEAR_TOTAL_SECONDS)
	{
		m_bRaidClearCuePlayed = true;

		const std::filesystem::path soundPath =
			CRuntimeAssetRoot::Resolve(L"Sound/UI/System/sys_raid_success1__457395004.wav");

		CGameInstance::Get().Play_Sound(soundPath.wstring(), 1.f);
	}

	const bool_t isShowing = m_fRaidClearElapsedSeconds >= 0.f && m_fRaidClearElapsedSeconds < RAIDCLEAR_TOTAL_SECONDS;

	/* The celebration overlay auto-hides at RAIDCLEAR_TOTAL_SECONDS and never
	resets itself back to -1 afterward (only a fresh Trigger_RaidClear does),
	so this stays true for the rest of this Level's session once reached --
	exactly the "그 자리" moment the button replaces the finished overlay with. */
	const bool_t isAfterRaidClear = m_fRaidClearElapsedSeconds >= RAIDCLEAR_TOTAL_SECONDS;

	/* result_101의 309프레임에서 추출한 배경 섬광,
	문장 뒤·주위의 EFUI_Effect 발광·입자 플립북
	5개와 문장을 표시한다. 간소화한 타임라인에서는 이들을 함께
	나타내고 숨긴다. Initialize 인근 익명
	네임스페이스의 RAIDCLEAR_FADING_SLOTS로 첫
	렌더 전에도 모두 숨긴다. */
	m_pRaidClearView->Set_SlotVisible("RaidClear_Dim", isShowing);

	for (const char* const szSlotId : RAIDCLEAR_FADING_SLOTS)
	{
		m_pRaidClearView->Set_SlotVisible(szSlotId, isShowing);
	}

	/* DeadScene_TitleTextMarker처럼 저작 위치를 잡는 표식이다. 실제 글자는
	제품 텍스트 패스의 CRaidHUDPresenter::Render_RaidClearText()가 그린다. */
	m_pRaidClearView->Set_SlotVisible("RaidClear_TitleTextBox", false);
	/* 클리어 화면의 기존 복귀 버튼 대신 시상 화면을 닫은 뒤 좌측 상단
	   관문 진행 패널의 퇴장 버튼이 같은 이동을 요청한다. */
	m_pRaidClearView->Set_SlotVisible("RaidClear_ReturnButton", false);
	m_bRaidClearReturnAvailable = isAfterRaidClear && !isMvpVisible;

	if (isShowing)
	{
		const f32_t fRevealAlpha = (m_fRaidClearElapsedSeconds < RAIDCLEAR_REVEAL_SECONDS)
									   ? (m_fRaidClearElapsedSeconds / RAIDCLEAR_REVEAL_SECONDS)
									   : 1.f;

		for (const char* const szSlotId : RAIDCLEAR_FADING_SLOTS)
		{
			m_pRaidClearView->Set_SlotAlpha(szSlotId, fRevealAlpha);
		}
	}

	m_pRaidClearView->Update(fTimeDelta);

	HUD_RAIDCLEAR_TEXT_RECTS textRects;
	textRects.isValid = isShowing && m_pRaidClearView->Get_SlotRect(
										 "RaidClear_TitleTextBox",
										 textRects.fTitleX,
										 textRects.fTitleY,
										 textRects.fTitleWidth,
										 textRects.fTitleHeight);
	textRects.isButtonValid = false;
	CCombatHUDViewModel::Get().Set_RaidClearTextRects(textRects);
}

void CLevel_ValtanArena::Trigger_RaidClear()
{
	m_fRaidClearElapsedSeconds = 0.f;
	m_bRaidClearCuePlayed = false;
}

// 호출 위치 · CLevel_ValtanArena::Update_RaidClear
void CLevel_ValtanArena::Show_MvpResult(const bool_t bReplayLast)
{
	if (nullptr == m_pMvpResultView)
	{
		return;
	}

	// 판단 1. 무대 캐릭터를 정리한 뒤 서버에서 받은 새 MVP 결과나 명시적으로 다시 보는 결과만 배치한다. 이전 회차의
	// 순위가 새 화면에 자동으로 나타나지 않게 한다.
	for (weak_ptr<CCharacter>& pStaged : m_MvpStageCharacters)
	{
		pStaged.reset();
	}

	if (m_bHasRaidMvpResult && (m_bRaidMvpResultFresh || bReplayLast))
	{
		vector<LostArk::Shared::PLAYER_ID> StagePlayerIds;
		const MVP_RESULT_DATA Data = CMvpAwardCatalog::Get().Build_ServerPage(
			VALTAN_RAID_GROUP_ID,
			VALTAN_DIFFICULTY_ID,
			VALTAN_MVP_PARTY_SIZE,
			m_RaidMvpResult,
			StagePlayerIds);

		vector<REPLICATED_PLAYER_VIEW> Players;

		m_Replication.Collect_PlayerViews(Players);

		for (size_t iSlot = 0; iSlot < StagePlayerIds.size() && iSlot < 4u; ++iSlot)
		{
			for (const REPLICATED_PLAYER_VIEW& Player : Players)
			{
				if (Player.iPlayerId == StagePlayerIds[iSlot])
				{
					m_MvpStageCharacters[iSlot] = Player.pCharacter;
					break;
				}
			}
		}

		m_bRaidMvpResultFresh = false;
		m_pMvpResultView->Show(Data);
		return;
	}
#ifdef _DEBUG
	/* O 키 클리어 테스트에는 서버 시상 결과가 없다. */
	m_MvpStageCharacters[0] = m_Replication.Get_LocalCharacter();
	m_pMvpResultView->Show(
		CMvpAwardCatalog::Get()
			.Build_PreviewPage(VALTAN_RAID_GROUP_ID, 1, VALTAN_DIFFICULTY_ID, VALTAN_MVP_PARTY_SIZE));
#endif
}
NS_END

/* 클리어 화면의 CUI_Sprite는 CRenderer/RENDERGROUP::UI
경로에서 그린다. Update_RaidClear는 표시·알파·텍스처를
갱신하고 별도 Render_RaidClear()는 두지 않는다. */

NS_BEGIN(Client::ValtanArenaPresentation)
// 직접 호출 · CLevel_ValtanArena::Update_ItemAnnounce
// 발표할 품질 수치에 대응하는 아이템 표시 등급을 고정된 등급 표에서 선택한다.
const ITEM_ANNOUNCE_QUALITY_TIER& Item_AnnounceQualityTier(const int32_t iQuality)
{
	const ITEM_ANNOUNCE_QUALITY_TIER* pTier = &ITEM_ANNOUNCE_QUALITY_TIERS[0];

	// 판단 1. 품질이 넘은 구간 중 가장 높은 기준의 표시 등급을 고른다. 아직 어떤 기준에도 못 미치면 첫 등급을
	// 유지한다.
	for (const ITEM_ANNOUNCE_QUALITY_TIER& Tier : ITEM_ANNOUNCE_QUALITY_TIERS)
	{
		if (iQuality >= Tier.iCut)
		{
			pTier = &Tier;
		}
	}

	return *pTier;
}

// 아이템 ID를 바이트 단위로 해시해 같은 ID에 재현 가능한 발표용 품질 값을 부여한다.
int32_t Item_AnnounceQuality(const string& strItemId)
{
	uint32_t iHash = 2166136261u;

	for (const unsigned char c : strItemId)
	{
		iHash = (iHash ^ c) * 16777619u;
	}

	return 70 + static_cast<int32_t>(iHash % 21u);
}

uint32_t Item_GradeRgb(const string& strGrade)
{
	// 판단 1. 보상 문서의 등급 문자열을 표시 색에 대응한다. RGB는 화면 표시에만 사용하고 보상 아이템의 실제 등급
	// ID는 그대로 둔다.
	if ("ancient" == strGrade)
	{
		return 0xe3c7a1u;
	}

	if ("relic" == strGrade)
	{
		return 0xff6000u;
	}

	if ("legend" == strGrade)
	{
		return 0xfe9600u;
	}

	if ("epic" == strGrade)
	{
		return 0xce43fcu;
	}

	if ("rare" == strGrade)
	{
		return 0x00b5ffu;
	}

	if ("uncommon" == strGrade)
	{
		return 0x91fe02u;
	}

	return 0xffffffu;
}

bool_t Has_HangulFinalConsonant(const wchar_t lastCharacter)
{
	if (lastCharacter < 0xAC00 || lastCharacter > 0xD7A3)
	{
		return false;
	}

	return 0 != (lastCharacter - 0xAC00) % 28;
}

// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다. 먼저 필요한 출력 길이를 구한 뒤 같은 변환기로 버퍼를 채운다.
bool_t ConvertUtf8ToWide(const string& strUtf8, wstring& outWide)
{
	outWide.clear();

	// 판단 1. strUtf8에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (strUtf8.empty())
	{
		return false;
	}

	const int iRequiredLength = MultiByteToWideChar(
		CP_UTF8,
		MB_ERR_INVALID_CHARS,
		strUtf8.data(),
		static_cast<int>(strUtf8.size()),
		nullptr,
		0);

	if (iRequiredLength <= 0)
	{
		return false;
	}

	outWide.resize(static_cast<size_t>(iRequiredLength));

	return iRequiredLength == MultiByteToWideChar(
								  CP_UTF8,
								  MB_ERR_INVALID_CHARS,
								  strUtf8.data(),
								  static_cast<int>(strUtf8.size()),
								  outWide.data(),
								  iRequiredLength);
}
NS_END

NS_BEGIN(Client)
void CLevel_ValtanArena::Update_ItemAnnounce(f32_t fTimeDelta)
{
	if (nullptr == m_pItemAnnounceView)
	{
		return;
	}

	/* 매 프레임 관측한 itemId 집합을 직전의 기록과
	비교한다. 물약 보충처럼 같은 ID의 수량만 늘면 다시 넣지 않고
	이 뷰가 처음 본 ID만 안내 대기열에 넣는다. */
	const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& currentInventory =
		CCombatHUDViewModel::Get().Get_Inventory().Items;

	if (!m_bItemAnnounceBaselineCaptured)
	{
		// 판단 1. m_ItemAnnounceObservedItemIds에 넣을 값은 currentInventory의 각 항목에서 가져온다.
		for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& item : currentInventory)
		{
			m_ItemAnnounceObservedItemIds.push_back(item.strItemId);
		}

		m_bItemAnnounceBaselineCaptured = true;
	}
	else
	{
		for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& item : currentInventory)
		{
			if (std::find(m_ItemAnnounceObservedItemIds.begin(), m_ItemAnnounceObservedItemIds.end(), item.strItemId) !=
				m_ItemAnnounceObservedItemIds.end())
			{
				continue;
			}

			m_ItemAnnounceObservedItemIds.push_back(item.strItemId);
			m_ItemAnnounceQueue.push_back(item.strItemId);
		}
	}

	/* 시상 화면이 열린 동안 획득 안내를 숨기고 타이머도
	멈춘다. 대기 중인 아이템은 시상 화면을 닫은 뒤
	표시한다. */
	if (Is_MvpResultVisible())
	{
		for (const char* pSlot : ITEM_ANNOUNCE_ART_SLOTS)
		{
			m_pItemAnnounceView->Set_SlotVisible(pSlot, false);
		}

		CCombatHUDViewModel::Get().Set_ItemAnnounceTextRects(HUD_ITEMANNOUNCE_TEXT_RECTS{});
		return;
	}

	if (m_fItemAnnounceElapsedSeconds >= 0.f)
	{
		m_fItemAnnounceElapsedSeconds += fTimeDelta;

		if (m_fItemAnnounceElapsedSeconds >= ITEM_ANNOUNCE_TOTAL_SECONDS)
		{
			m_fItemAnnounceElapsedSeconds = -1.f;
		}
	}

	if (m_fItemAnnounceElapsedSeconds < 0.f && !m_ItemAnnounceQueue.empty())
	{
		m_strItemAnnounceCurrentItemId = m_ItemAnnounceQueue.front();
		m_ItemAnnounceQueue.erase(m_ItemAnnounceQueue.begin());
		m_fItemAnnounceElapsedSeconds = 0.f;

		const ITEM_DEFINITION* pDefinition = CItemCatalog::Find_ById(m_strItemAnnounceCurrentItemId);

		if (nullptr != pDefinition && !pDefinition->strIconPath.empty())
		{
			m_pItemAnnounceView->Set_SlotTexture("ItemAnnounce_Icon", pDefinition->strIconPath);
		}

		/* 품질 게이지는 트랙의 quality/100만큼 마스크를 열고 값이 도달한
		등급 색으로 테두리를 그린다. */
		const int32_t iQuality = Item_AnnounceQuality(m_strItemAnnounceCurrentItemId);

		m_pItemAnnounceView->Set_SlotTexture(
			"ItemAnnounce_QualityGauge",
			"UI/ItemAnnounce/ItemAnnounce_QualityGauge_" + std::to_string(Item_AnnounceQualityTier(iQuality).iFrame) +
				".png");
		m_pItemAnnounceView->Set_SlotFillRatio("ItemAnnounce_QualityGauge", iQuality / 100.f);
		m_iItemAnnounceSweepFrame = 0;

		const std::filesystem::path soundPath =
			CRuntimeAssetRoot::Resolve(L"Sound/UI/System/sys_item_itemgetepic1__202768724.wav");

		CGameInstance::Get().Play_Sound(soundPath.wstring(), 1.f);
	}

	/* 시상 중에는 위에서 안내와 타이머 처리를 보류한다. 여기까지 진행한 프레임에는 표시
	중인 안내가 있는지 확인해 해당 슬롯과 텍스트만 갱신한다. */
	const bool_t isShowing = m_fItemAnnounceElapsedSeconds >= 0.f;
	HUD_ITEMANNOUNCE_TEXT_RECTS textRects;

	if (!isShowing)
	{
		for (const char* pSlot : ITEM_ANNOUNCE_ART_SLOTS)
		{
			m_pItemAnnounceView->Set_SlotVisible(pSlot, false);
		}

		CCombatHUDViewModel::Get().Set_ItemAnnounceTextRects(textRects);
		return;
	}

	/* 획득 안내의 원본 타임라인은 ITEM_ANNOUNCE_* 상수로 재생한다. */
	const f32_t fElapsed = m_fItemAnnounceElapsedSeconds;
	const f32_t fFrame = fElapsed * ITEM_ANNOUNCE_FPS;
	const f32_t fChromeIn = (std::min)(fFrame / ITEM_ANNOUNCE_CHROME_IN_FRAMES, 1.f);
	const f32_t fTextIn = (std::min)(fFrame / ITEM_ANNOUNCE_TEXT_IN_FRAMES, 1.f);
	const f32_t fListIn = (std::min)(fElapsed / ITEM_ANNOUNCE_LIST_FADE_IN_SECONDS, 1.f);
	const f32_t fFadeOut = 1.f - (std::clamp)((fElapsed - ITEM_ANNOUNCE_INTRO_SECONDS - ITEM_ANNOUNCE_HOLD_SECONDS) /
												  ITEM_ANNOUNCE_FADE_OUT_SECONDS,
											  0.f,
											  1.f);
	const f32_t fItemAlpha = fListIn * fFadeOut;

	for (const char* pSlot : ITEM_ANNOUNCE_ART_SLOTS)
	{
		m_pItemAnnounceView->Set_SlotVisible(pSlot, true);
	}

	m_pItemAnnounceView->Set_SlotPosition(
		"ItemAnnounce_Band",
		m_fItemAnnounceBandX - (1.f - fChromeIn) * ITEM_ANNOUNCE_SLIDE_REF_PX,
		m_fItemAnnounceBandY);
	m_pItemAnnounceView->Set_SlotAlpha("ItemAnnounce_Band", fChromeIn * fItemAlpha);
	m_pItemAnnounceView->Set_SlotAlpha("ItemAnnounce_SlotFrame", fChromeIn * fItemAlpha);
	m_pItemAnnounceView->Set_SlotAlpha("ItemAnnounce_Icon", fChromeIn * fItemAlpha);
	m_pItemAnnounceView->Set_SlotAlpha("ItemAnnounce_QualityPlate", fItemAlpha);
	m_pItemAnnounceView->Set_SlotAlpha("ItemAnnounce_QualityWell", fItemAlpha);
	m_pItemAnnounceView->Set_SlotAlpha("ItemAnnounce_QualityGauge", fItemAlpha);

	/* 아이템을 처음 갱신하는 프레임의 타임라인 번호는 1이다. */
	const int32_t iTimelineFrame = static_cast<int32_t>(fFrame) + 1;
	const bool_t bSweeping =
		iTimelineFrame >= ITEM_ANNOUNCE_SWEEP_FIRST_FRAME && iTimelineFrame <= ITEM_ANNOUNCE_SWEEP_LAST_FRAME;

	if (bSweeping && iTimelineFrame != m_iItemAnnounceSweepFrame)
	{
		m_iItemAnnounceSweepFrame = iTimelineFrame;
		m_pItemAnnounceView->Set_SlotTexture(
			"ItemAnnounce_Sweep",
			"UI/ItemAnnounce/ItemAnnounce_Sweep_" + std::to_string(iTimelineFrame) + ".png");
	}

	m_pItemAnnounceView->Set_SlotVisible("ItemAnnounce_Sweep", bSweeping);
	m_pItemAnnounceView->Set_SlotAlpha("ItemAnnounce_Sweep", fItemAlpha);

	const int32_t iQuality = Item_AnnounceQuality(m_strItemAnnounceCurrentItemId);
	const ITEM_ANNOUNCE_QUALITY_TIER* pTier = &Item_AnnounceQualityTier(iQuality);

	textRects.isValid = m_pItemAnnounceView->Get_SlotRect(
							"ItemAnnounce_TextBox",
							textRects.fTextX,
							textRects.fTextY,
							textRects.fTextWidth,
							textRects.fTextHeight) &&
						m_pItemAnnounceView->Get_SlotRect(
							"ItemAnnounce_QualityLabelBox",
							textRects.fQualityLabelX,
							textRects.fQualityLabelY,
							textRects.fQualityLabelWidth,
							textRects.fQualityLabelHeight) &&
						m_pItemAnnounceView->Get_SlotRect(
							"ItemAnnounce_QualityValueBox",
							textRects.fQualityValueX,
							textRects.fQualityValueY,
							textRects.fQualityValueWidth,
							textRects.fQualityValueHeight);

	if (textRects.isValid)
	{
		/* 안내 글자는 별도 페이드와 함께 스테이지 좌표로 10 px 이동해 들어온다. */
		textRects.fTextX -= (1.f - fTextIn) * ITEM_ANNOUNCE_SLIDE_REF_PX;
		textRects.fTextAlpha = fTextIn * fItemAlpha;
		textRects.fQualityAlpha = fItemAlpha;
		textRects.strQualityValue = std::to_wstring(iQuality);
		textRects.iQualityRgb = pTier->iColor;

		const ITEM_DEFINITION* pDefinition = CItemCatalog::Find_ById(m_strItemAnnounceCurrentItemId);
		wstring strItemName;

		if (nullptr != pDefinition && ConvertUtf8ToWide(pDefinition->strDisplayName, strItemName))
		{
			// GameMsg sys.common.item_get "{0}을 획득하였습니다." -- the particle follows the
			// Has_HangulFinalConsonant로 아이템 이름 끝 글자의 받침을 확인해 조사를 고른다. 이름과 조사를
			// 분리해 CRaidHUDPresenter::Render_ItemAnnounceText가 이름만 등급 색으로 그릴 수 있다.
			textRects.strSuffix = Has_HangulFinalConsonant(strItemName.back())
									  ? L"\xC744 \xD68D\xB4DD\xD558\xC600\xC2B5\xB2C8\xB2E4."
									  :                                                      // "을 획득하였습니다."
									  L"\xB97C \xD68D\xB4DD\xD558\xC600\xC2B5\xB2C8\xB2E4."; // "를 획득하였습니다."
			textRects.strItemName = std::move(strItemName);
			textRects.iNameRgb = Item_GradeRgb(pDefinition->strGrade);
		}
	}

	CCombatHUDViewModel::Get().Set_ItemAnnounceTextRects(textRects);
}
NS_END

// 발탄 아레나의 자유 카메라에 초당 미터 단위 속도를 적용할 수 있을 때만 디버그 속도를 갱신한다.
#ifdef _DEBUG
bool_t CLevel_ValtanArena::Set_DebugCameraSpeed(const f32_t metersPerSecond)
{
	if (nullptr == m_pCamera || !m_pCamera->Set_FreeMoveSpeed(metersPerSecond))
	{
		return false;
	}

	g_ValtanFreeCameraSpeed = metersPerSecond;

	return true;
}
#endif

NS_BEGIN(Client)
// 유효한 추적 카메라 프로필을 발탄 아레나에 적용한다. 검증 실패 시 기존 프로필을 보존한다.
bool_t CLevel_ValtanArena::Set_FollowCameraProfile(const ARENA_CAMERA_PROFILE& profile, string& outStatus)
{
	// 판단 1. m_pCamera->Set_FollowPose도 profile를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CArenaCameraProfile::Validate(profile, outStatus))
	{
		return false;
	}

	if (nullptr == m_pCamera || !m_pCamera->Set_FollowPose(
									profile.positionOffset,
									CArenaCameraProfile::LookOffset(profile),
									profile.rotationDegrees.z,
									profile.fovYDegrees,
									profile.followResponse))
	{
		outStatus = "The active follow camera could not apply these settings.";
		return false;
	}

	m_FollowCameraProfile = profile;

	if (const auto character = Get_LocalCharacter())
	{
		CCharacter::Set_MapPresentationSizeProfile(profile);
	}

	outStatus = "Applied to this map's follow camera. Save to keep these settings.";
	m_strFollowCameraProfileStatus = outStatus;

	return true;
}

bool_t CLevel_ValtanArena::Debug_PrepareCompletePlayResources(
	const VALTAN_PATTERN_VIEW& pattern, bool_t& ready, string& status)
{
	ready = false;

	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (pattern.strPatternId.empty())
	{
		status = "Complete Play has no selected pattern.";
		return false;
	}

	auto& v2Catalog = CEffectV2Catalog::Get();

	if (!m_CompletePlayPreparation || m_CompletePlayPreparation->patternId != pattern.strPatternId)
	{
		COMPLETE_PLAY_PREPARATION staged;
		staged.patternId = pattern.strPatternId;
		set<string> v1;
		set<pair<string, string>> v2;
		set<string> actions, clips;

		for (const auto& stage : pattern.Stages)
		{
			actions.insert(stage.strActionId);
			clips.insert(stage.RuntimeClipNames.begin(), stage.RuntimeClipNames.end());

			if (!stage.strRuntimeClipName.empty())
			{
				clips.insert(stage.strRuntimeClipName);
			}

			// 서버가 제어하는 발탄은 항상 V0를 사용한다. Material
			// V1은 로컬 선택 미리보기이므로 이 명령의 실행을 막지 않는다.
			for (const auto& cue : stage.ProductCues)
			{
				v1.insert(cue.strEffectAssetId);
			}

			for (const auto& object : stage.CombatObjectEffects)
			{
				const auto* visual = CActorCatalog::Find_BossCombatObjectVisual(
					"BOSS_VALTAN",
					object.strCombatObjectArchetypeId,
					object.strClientVisualId);

				// 판단 2. visual의 멤버 activeEffectKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
				if (!visual)
				{
					status = "Complete Play combat visual is unavailable: " + object.strCombatObjectArchetypeId;
					return false;
				}

				// 판단 3. BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1 상태에 들어온 경우의 동작은 insert 호출로 처리한다.
				if (visual->activeEffectKind == BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1)
				{
					v1.insert(visual->effectAssetId);
				}
				else
				{
					v2.emplace("GROUP", visual->effectV2Group.groupId);
				}

				if (!visual->hitEffectAssetId.empty())
				{
					v1.insert(visual->hitEffectAssetId);
				}

				if (!visual->armedEffectAssetId.empty())
				{
					v1.insert(visual->armedEffectAssetId);
				}
			}
		}

		// 본체와 유령 모두 같은 카탈로그 부착물을 사용한다.
		// 기존 준비 캐시로 이미 로드된 기본 리소스를 확인한다.
		for (const auto& actor : CActorCatalog::Get_Bosses())
		{
			if (actor.clientPresentationId == "boss.valtan.client.v1")
			{
				for (const auto& effect : actor.defaultParticles)
				{
					v1.insert(effect.effectAssetId);
				}
			}
		}

		auto snapshot = v2Catalog.Get_RuntimeSnapshot();

		// 판단 4. snapshot의 멤버 Is_Ready에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if ((!snapshot || !snapshot->Is_Ready()) && !v2Catalog.Reload_BossValtanRuntime(status))
		{
			return false;
		}

		snapshot = v2Catalog.Get_RuntimeSnapshot();

		if (!snapshot || !snapshot->Is_Ready())
		{
			status = "Complete Play Valtan V2 runtime bindings are unavailable.";
			return false;
		}

		for (const auto& binding : snapshot->Get_BossValtanBindings())
		{
			if (binding.strPatternId == pattern.strPatternId ||
				(binding.strPatternId.empty() &&
				 (actions.contains(binding.strActionId) || clips.contains(binding.strClip))))
			{
				v2.emplace(
					binding.eResourceKind == EFFECT_V2_RESOURCE_KIND::GROUP ? "GROUP" : "LEAF",
					binding.strResourceId);
			}
		}

		const auto addCinema = [&](const char* suffix)
		{
			staged.worldIds.emplace_back(string("world.sequence.instance.valtan.source-preview.") + suffix);
		};

		if (pattern.strPatternId == "VALTAN_ENTRANCE_CINEMATIC")
		{
			for (const char* suffix : {"entrance", "entrance.colorless"})
			{
				addCinema(suffix);
			}
		}
		else if (pattern.strPatternId == "VALTAN_TRASH")
		{
			addCinema("trash");
		}
		else if (pattern.strPatternId == "VALTAN_SIX_PIZZA_106")
		{
			addCinema("roar");
		}
		else if (pattern.strPatternId == "VALTAN_GHOST_DEATH_AUDITION")
		{
			addCinema("finale");
		}
		else if (pattern.strPatternId == "VALTAN_ARENA_BREAK_109")
		{
			addCinema("phase2");
		}

		const auto& world = m_SourceCinematicPlayer.Get_Document();

		if (!staged.worldIds.empty() && !m_bSourceCinematicsReady && m_bSourceCinematicsPreparationPending)
		{
			Ready_SourceCinematics();
		}

		if (!staged.worldIds.empty() && !m_bSourceCinematicsReady)
		{
			status = "Complete Play source cinematic assembly: " + m_strSourceCinematicPreparationStatus;
			return m_bSourceCinematicsPreparationPending;
		}

		for (const auto& id : staged.worldIds)
		{
			const auto* instance = world.Find_Instance(id);
			const auto* sequence = instance ? world.Find_Template(instance->templateId) : nullptr;

			if (!instance || !instance->enabled || !sequence)
			{
				status = "Complete Play source cinematic instance is unavailable: " + id;
				return false;
			}

			for (const auto& effect : sequence->effectTracks)
			{
				if (effect.resourceKind == "V1_EFFECT")
				{
					v1.insert(effect.resourceId);
				}
				else
				{
					v2.emplace(effect.resourceKind, effect.resourceId);
				}
			}
		}

		v1.erase("");
		staged.v1Ids.assign(v1.begin(), v1.end());
		staged.v2Ids.assign(v2.begin(), v2.end());
		vector<string> registered;

		if (!staged.v1Ids.empty() &&
			!CEffectPresentationService::Queue_ProductTargets_Priority(staged.v1Ids, registered, status))
		{
			return false;
		}

		staged.v1Revision = CEffectCatalog::Get_RuntimeRevision();
		staged.v2Generation = CEffectV2Runtime::Cache_Generation();
		staged.v2Revision = snapshot->Get_Revision();
		staged.worldRevision = world.Get_Revision();
		staged.v2Snapshot = std::move(snapshot);
		m_CompletePlayPreparation = std::move(staged);
	}

	auto& pending = *m_CompletePlayPreparation;
	const auto snapshot = v2Catalog.Get_RuntimeSnapshot();

	if (pending.v1Revision != CEffectCatalog::Get_RuntimeRevision() ||
		pending.v2Generation != CEffectV2Runtime::Cache_Generation() || !snapshot ||
		pending.v2Revision != snapshot->Get_Revision() ||
		pending.worldRevision != m_SourceCinematicPlayer.Get_Document().Get_Revision())
	{
		status =
			"Complete Play resource generation changed while preparing; select Play again for the new saved generation.";
		return false;
	}

	const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(pending.v1Ids);

	if (!pending.v1Ids.empty() && (!probe.strBlockingFailure.empty() || probe.iFailedCount || probe.iUnavailableCount))
	{
		status = "Complete Play Effect preparation failed; no Server start was sent. " + probe.strBlockingFailure;

		for (const auto& id : pending.v1Ids)
		{
			const auto reason = CEffectPresentationService::Get_ProductCuePreparationFailure(id);

			if (!reason.empty())
			{
				status += " " + id + ": " + reason;
			}
		}

		if (probe.iUnavailableCount)
		{
			status += " Unavailable=" + std::to_string(probe.iUnavailableCount);
		}

		return false;
	}

	status = "Preparing Valtan Complete Play: V1 " + std::to_string(probe.iPreparedCount) + "/" +
			 std::to_string(pending.v1Ids.size()) + ", V2 " + std::to_string(pending.v2Index) + "/" +
			 std::to_string(pending.v2Ids.size()) + ", WORLD " + std::to_string(pending.worldIndex) + "/" +
			 std::to_string(pending.worldIds.size()) + ". Server playback has not started.";

	// 판단 5. Release는 로더와 Initialize에서 레이드 리소스를 미리
	// 준비한다. 상주 리소스는 함께 검사해 의존성마다 프레임을 추가하지 않는다.
	// Debug에서는 새로 저장한 저작 리소스를 분할 준비한다.
	while (pending.v2Index < pending.v2Ids.size())
	{
		const auto& [kind, id] = pending.v2Ids[pending.v2Index];
		auto resourceSnapshot = pending.v2Snapshot;

		if ((kind == "GROUP" && !resourceSnapshot->Find_Group(id)) ||
			(kind == "LEAF" && !resourceSnapshot->Find_Document(id)))
		{
			// 판단 5-1. CEffectV2Runtime::Prewarm_Group도 resourceSnapshot를 사용하므로 먼저 Load_ResourceSnapshot의 결과를
			// 확인한다. 이 경우에는 false를 반환한다.
			if (!v2Catalog.Load_ResourceSnapshot(
					kind == "GROUP" ? EFFECT_V2_RESOURCE_KIND::GROUP : EFFECT_V2_RESOURCE_KIND::LEAF,
					id,
					resourceSnapshot,
					status))
			{
				return false;
			}
		}

		EFFECT_V2_GROUP group;

		if (kind == "GROUP")
		{
			const auto* found = resourceSnapshot->Find_Group(id);

			if (!found)
			{
				status = "Complete Play V2 group is unavailable: " + id;
				return false;
			}

			group = *found;
		}
		else if (kind == "LEAF")
		{
			group.strGroupId = id;
			EFFECT_V2_GROUP_CHILD child;
			child.strChildId = "valtan.complete-play.leaf";
			child.strResourceId = child.strEffectId = id;
			group.Children.push_back(std::move(child));
		}
		else
		{
			status = "Complete Play V2 resource kind is invalid: " + kind;
			return false;
		}

		if (!CEffectV2Runtime::Prewarm_Group(group, resourceSnapshot, m_pDevice, m_pContext))
		{
			status = "Complete Play V2 preparation failed: " + id + "; " + CEffectV2Runtime::Last_Error();
			return false;
		}

		++pending.v2Index;
#ifdef _DEBUG
		return true;
#endif
	}

	if (!pending.v1Ids.empty() &&
		(!probe.bCatalogRevisionCurrent || !probe.bSettled || probe.iPreparedCount != pending.v1Ids.size()))
	{
		return true;
	}

	while (pending.worldIndex < pending.worldIds.size())
	{
		const auto& id = pending.worldIds[pending.worldIndex];

		if (!m_SourceCinematicPlayer.Prepare_InstanceResources(id, SourceCinematicTargets()))
		{
			status = "Complete Play WORLD preparation failed: " + id + "; " + m_SourceCinematicPlayer.Get_Status();
			return false;
		}

		++pending.worldIndex;
#ifdef _DEBUG
		return true;
#endif
	}

	ready = true;
	status = "Valtan Complete Play resources are fully prepared.";

	return true;
}

// m_pCamera가 null인 경우 E_FAIL로 실패한다. CArenaCameraProfile::Load에 ARENA_CAMERA_MAP::VALTAN, m_FollowCameraProfile, m_strFollowCameraProfileStatus를 인자로 전달한다.
HRESULT CLevel_ValtanArena::Ready_Layer_Camera(const wstring_t& strLayerTag)
{
	if (!CArenaCameraProfile::Load(ARENA_CAMERA_MAP::VALTAN, m_FollowCameraProfile, m_strFollowCameraProfileStatus))
	{
		OutputDebugStringA(("[Level_ValtanArena][FollowCamera] " + m_strFollowCameraProfileStatus + "\n").c_str());
	}

	float3_t focus(151.25f, 22.97f, -121.75f);
	LostArk::Shared::S2C_PLAYER_SPAWNED approvedSpawn{};

	// 판단 1. 서버가 승인한 생성 위치가 있으면 추적 카메라의 시작 기준으로 쓴다. 카메라 원형을 레이어에 만든 뒤 실제
	// 카메라 객체까지 확보해야 준비가 완료된다.
	if (CNetworkManager::Get().Try_Get_LocalSpawn(approvedSpawn))
	{
		focus = float3_t(approvedSpawn.fPositionX, approvedSpawn.fPositionY, approvedSpawn.fPositionZ);
	}

	const f32_t span = 180.f;
	const float3_t positionOffset = m_FollowCameraProfile.positionOffset;
	const float3_t lookOffset = CArenaCameraProfile::LookOffset(m_FollowCameraProfile);
	CCamera_Free::CAMERA_FREE_DESC cameraDesc{};
	cameraDesc.vEye = float3_t(focus.x + positionOffset.x, focus.y + positionOffset.y, focus.z + positionOffset.z);
	cameraDesc.vAt = float3_t(focus.x + lookOffset.x, focus.y + lookOffset.y, focus.z + lookOffset.z);
	cameraDesc.fFovy = m_FollowCameraProfile.fovYDegrees;
	cameraDesc.fNear = 0.1f;
	cameraDesc.fFar = (std::max)(2000.f, span * 8.f);
	cameraDesc.fSpeedPerSec = g_ValtanFreeCameraSpeed;
	cameraDesc.fRotationPerSec = 90.f;
	cameraDesc.fMouseSensor = 0.1f;
	cameraDesc.vPositionOffset = positionOffset;
	cameraDesc.vLookOffset = lookOffset;
	cameraDesc.fFollowResponse = m_FollowCameraProfile.followResponse;
	cameraDesc.fFollowRollDegrees = m_FollowCameraProfile.rotationDegrees.z;

	shared_ptr<CGameObject> gameObject;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(LEVEL::VALTAN_ARENA),
				TEXT("Prototype_GameObject_Camera_Free"),
				ETOUI(LEVEL::VALTAN_ARENA),
				strLayerTag,
				&cameraDesc,
				&gameObject)))
	{
		return E_FAIL;
	}

	m_pCamera = dynamic_pointer_cast<CCamera_Free>(gameObject);

	if (nullptr == m_pCamera)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(ETOUI(LEVEL::VALTAN_ARENA), strLayerTag, gameObject);
		return E_FAIL;
	}

	return S_OK;
}

// 반환할 targets의 device에 m_pDevice를 기록한다. context에는 m_pContext를 대응시킨다.
CWorldSequencePlayer::TARGET_SET CLevel_ValtanArena::SourceCinematicTargets()
{
	CWorldSequencePlayer::TARGET_SET targets;
	targets.levelIndex = ETOUI(LEVEL::VALTAN_ARENA);
	targets.pCatalog = &m_MapAssetManager.Get_Catalog();
	targets.pPlacements = &m_MapAssetManager.Get_MutablePlacements();
	targets.pDeployRuntime = &m_DeployRuntime;
	targets.device = m_pDevice;
	targets.context = m_pContext;

	return targets;
}

void CLevel_ValtanArena::Ready_SourceCinematics()
{
	if (m_bSourceCinematicsReady)
	{
		return;
	}

	m_bSourceCinematicsPreparationPending = false;

	const auto targets = SourceCinematicTargets();

	if (m_SourceCinematicPlayer.Get_Document().Get_AreaId().empty() &&
		!m_SourceCinematicPlayer.Load_PreparedArea("LV_LUT_HEARTRB_ED", targets))
	{
		m_strSourceCinematicPreparationStatus = m_SourceCinematicPlayer.Get_Status();
		OutputDebugStringA(("[ValtanSourceCinema] " + m_strSourceCinematicPreparationStatus + "\n").c_str());
		return;
	}

	constexpr array<const char*, 6> suffixes = {"entrance", "entrance.colorless", "trash", "roar", "finale", "phase2"};
	vector<string> effects;
	const auto& document = m_SourceCinematicPlayer.Get_Document();

	// 판단 1. effects에 넣을 값은 suffixes의 각 항목에서 가져온다.
	for (const char* suffix : suffixes)
	{
		const string id = string("world.sequence.instance.valtan.source-preview.") + suffix;
		const auto* instance = document.Find_Instance(id);
		const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

		if (!instance || !instance->enabled || !sequence)
		{
			m_strSourceCinematicPreparationStatus = "Source cinematic instance is absent or disabled: " + id;
			return;
		}

		// 판단 1-1. effects에 넣을 값은 sequence->effectTracks의 각 항목에서 가져온다.
		for (const auto& effect : sequence->effectTracks)
		{
			if (effect.resourceKind == "V1_EFFECT")
			{
				effects.push_back(effect.resourceId);
			}
		}
	}

	std::sort(effects.begin(), effects.end());
	effects.erase(std::unique(effects.begin(), effects.end()), effects.end());

	if (!effects.empty())
	{
		vector<string> registered;

		if (!CEffectPresentationService::Queue_ProductTargets_Priority(
				effects,
				registered,
				m_strSourceCinematicPreparationStatus))
		{
			return;
		}

		const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(effects);

		if (probe.iFailedCount || probe.iUnavailableCount || !probe.strBlockingFailure.empty())
		{
			m_strSourceCinematicPreparationStatus =
				"Source cinematic effect preparation failed: " + probe.strBlockingFailure;

			for (const auto& effect : effects)
			{
				const auto failure = CEffectPresentationService::Get_ProductCuePreparationFailure(effect);

				if (!failure.empty())
				{
					m_strSourceCinematicPreparationStatus += " " + effect + ": " + failure;
				}
			}

			return;
		}

		if (!probe.bCatalogRevisionCurrent || !probe.bSettled || probe.iPreparedCount != effects.size())
		{
			// 정상적인 비동기 준비가 진행 중이면 승인된 장면
			// 문서와 풀을 유지하고 같은 동작 시계로 다시 시도한다.
			m_bSourceCinematicsPreparationPending = true;
			m_strSourceCinematicPreparationStatus = "Preparing source cinematic effects " +
													std::to_string(probe.iPreparedCount) + "/" +
													std::to_string(effects.size());
			return;
		}
	}

	for (const char* suffix : suffixes)
	{
		const string id = string("world.sequence.instance.valtan.source-preview.") + suffix;

		if (!m_SourceCinematicPlayer.Prepare_InstanceResources(id, targets) ||
			!m_SourceCinematicPlayer
				 .Prewarm_ObjectInstances(id, string_view(suffix).starts_with("entrance") ? 2u : 1u, targets))
		{
			// Workbench가 조치할 수 있도록 정확한 리소스 실패 사유를 보존한다.
			// Clear()를 호출하면 승인한 장면과 상태 설명이 모두 사라진다.
			m_strSourceCinematicPreparationStatus = id + " / " + m_SourceCinematicPlayer.Get_Status();
			OutputDebugStringA(("[ValtanSourceCinema] " + m_strSourceCinematicPreparationStatus + "\n").c_str());
			return;
		}
	}

	m_bSourceCinematicsReady = true;
	m_strSourceCinematicPreparationStatus = "Source cinematic models, clips and effects are prepared.";
}

void CLevel_ValtanArena::Prepare_SourceCinematicInput(VALTAN_CINEMATIC_CAMERA_INPUT& input)
{
	if (!m_bSourceCinematicsReady && m_bSourceCinematicsPreparationPending)
	{
		Ready_SourceCinematics();
	}

	if (!m_bSourceCinematicsReady)
	{
		return;
	}

	if (input.isValid && input.iNetEntityId && !input.isBossDead)
	{
		m_LastSourceCinematicInput = input;

		if (const auto primary = m_Replication.Find_PrimaryValtanPresentation())
		{
			m_pSourceCinematicBoss = primary;
		}
	}

	// 판단 1. 신뢰성 있는 DEAD 제거 통지는 DEAD 스냅샷보다 먼저 복제
	// 레지스트리를 비울 수 있다. 연출에 필요한 식별 정보만 보관한다.
	const bool_t dead = input.isBossDead ||
						(m_LastSourceCinematicInput.isFinalBossPhase && CCombatHUDViewModel::Get().Get_BossDeadRaw());

	if (dead && !m_bSourceDeathStarted && m_LastSourceCinematicInput.isValid)
	{
		Stop_SourceCinematic();
		m_SourceDeathInput = m_LastSourceCinematicInput;
		m_SourceDeathInput.isBossDead = true;
		m_SourceDeathInput.iPatternSequence = 0u;
		m_SourceDeathInput.iActionStartTick = m_SourceDeathInput.iServerTick;
		m_SourceDeathInput.hasStageCameraInvocations = false;
		m_SourceDeathInput.strStageId.clear();
		m_bSourceDeathStarted = true;
		m_bSourceDeathFinished = false;
	}

	if (m_bSourceDeathStarted && !m_bSourceDeathFinished)
	{
		input = m_SourceDeathInput;
	}
}

bool_t CLevel_ValtanArena::Update_SourceCinematic(const VALTAN_CINEMATIC_CAMERA_INPUT& input)
{
	if (!input.isValid || !input.iNetEntityId || !input.iServerTick || !input.iActionStartTick)
	{
		Stop_SourceCinematic();
		return true;
	}

	f32_t stageAgeSeconds = 0.f;

	if (m_ValtanCinematicCameraController.Is_Active())
	{
		stageAgeSeconds = m_ValtanCinematicCameraController.Get_ElapsedSeconds() +
						  (input.isBossDead ? 0.f : input.iCameraStartOffsetMs * .001f);
	}
	else if (input.isBossDead)
	{
		Stop_SourceCinematic(true);
		return true;
	}
	else if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				 input.iServerTick,
				 input.iActionStartTick,
				 static_cast<f32_t>(m_ValtanEncounterReference.Get_FixedTickHz()),
				 stageAgeSeconds))
	{
		Stop_SourceCinematic();
		return false;
	}

	string selected;
	f32_t sourceOffsetMs = 0.f;

	if (input.isBossDead && m_bSourceDeathStarted && !m_bSourceDeathFinished)
	{
		selected = "finale";
	}
	else if (input.strPatternId == "VALTAN_ENTRANCE_CINEMATIC")
	{
		selected = "entrance";
	}
	else if (
		input.strPatternId == "VALTAN_ARENA_BREAK_109" &&
		(input.strStageId == "WIDE_REVEAL" || input.strStageId == "RECOVERY" ||
		 (input.strStageId == "IMPACT_HOLD" && stageAgeSeconds >= 0.6f)))
	{
		selected = "phase2";
	}
	else if (
		input.strPatternId == "VALTAN_TRASH" &&
		(input.strStageActionId == "valtan.sequence.center-trash-rush-if.step-05" ||
		 input.strStageActionId == "valtan.sequence.center-trash-rush-if.step-06"))
	{
		selected = "trash";
	}
	else if (
		input.strPatternId == "VALTAN_SIX_PIZZA_106" &&
		(input.strStageId == "STEP_04" || input.strStageId == "STEP_05"))
	{
		selected = "roar";
	}

	// 판단 1. selected에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (selected.empty())
	{
		Stop_SourceCinematic(true);
		return true;
	}

	if (!m_bSourceCinematicsReady && m_bSourceCinematicsPreparationPending)
	{
		Ready_SourceCinematics();
	}

	if (!m_bSourceCinematicsReady)
	{
		return false;
	}

	if (!input.isBossDead)
	{
		const auto* pattern = m_ValtanEncounterReference.Find_Pattern(input.strPatternId);

		// 판단 2. input.iStageIndex를 pattern->stages의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (!pattern || input.iStageIndex >= pattern->stages.size())
		{
			return false;
		}

		sourceOffsetMs = static_cast<f32_t>(pattern->stages[input.iStageIndex].iStartOffsetMs);

		if (selected == "phase2")
		{
			sourceOffsetMs -= 2600.f; // Original420629: Att_Battle_12_03+400ms -> Event_02.
		}

		if (selected == "trash" || selected == "roar")
		{
			const auto first = std::find_if(
				pattern->stages.begin(),
				pattern->stages.end(),
				[&](const auto& stage)
				{
					return stage.stageId == (selected == "trash" ? "STEP_05" : "STEP_04");
				});

			// 판단 3. pattern->stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (first == pattern->stages.end())
			{
				return false;
			}

			sourceOffsetMs -= static_cast<f32_t>(first->iStartOffsetMs);
		}
	}

	const auto targets = SourceCinematicTargets();
	const string prefix = "world.sequence.instance.valtan.source-preview.";
	f32_t timeMs = sourceOffsetMs + stageAgeSeconds * 1000.f;
	const bool changed = selected != m_strSourceCinematic || m_iSourceCinematicSequence != input.iPatternSequence ||
						 m_iSourceCinematicEntity != input.iNetEntityId;

	// 보간한 카메라 시계에서 마지막 서버 스냅샷으로 돌아갈 때 몇 밀리초
	// 되감겨 WAV를 다시 탐색하지 않게 한다. 같은 제품
	// occurrence에서만 시간을 제한하고 편집기에서는 뒤로 탐색할 수 있다.
	f32_t previousSourceMs = 0.f;

	if (!changed && m_SourceCinematicPlayer.Try_GetElapsedMs(prefix + selected, previousSourceMs))
	{
		timeMs = (std::max)(timeMs, previousSourceMs);
	}

	const auto& sourceDocument = m_SourceCinematicPlayer.Get_Document();
	const auto* sourceInstance = sourceDocument.Find_Instance(prefix + selected);
	const auto* sourceSequence = sourceInstance ? sourceDocument.Find_Template(sourceInstance->templateId) : nullptr;

	// 판단 4. sourceSequence의 멤버 durationMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!sourceSequence)
	{
		return false;
	}

	if (timeMs < 0.f || timeMs >= static_cast<f32_t>(sourceSequence->durationMs))
	{
		Stop_SourceCinematic(true);
		return true;
	}

	constexpr array<string_view, 1> entranceCompanions = {"entrance.colorless"};

	if (changed)
	{
		if (!m_strSourceCinematic.empty())
		{
			Stop_SourceCinematic();
		}

		bool played = m_SourceCinematicPlayer.Play(prefix + selected, targets);

		if (played && selected == "entrance")
		{
			for (const auto suffix : entranceCompanions)
			{
				if (!m_SourceCinematicPlayer.Play(prefix + string(suffix), targets))
				{
					played = false;
					break;
				}
			}
		}

		if (!played)
		{
			m_SourceCinematicPlayer.Stop_All(targets, true);
			OutputDebugStringA(
				("[ValtanSourceCinema] play failed: " + m_SourceCinematicPlayer.Get_Status() + "\n").c_str());

			if (selected == "finale")
			{
				m_bSourceDeathFinished = true;
			}

			return false;
		}

		m_strSourceCinematic = selected;
		m_iSourceCinematicSequence = input.iPatternSequence;
		m_iSourceCinematicEntity = input.iNetEntityId;

		// 판단 5. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto primary = m_pSourceCinematicBoss.lock())
		{
			primary->Set_CinematicPresentationSuppressed(true);
		}
	}

	// 카메라 컷 중에는 보간한 동작 경과 시각을 사용한다. 카메라
	// 복귀 뒤의 배우·이펙트는 같은 서버 동작 타임스탬프로 마무리한다.
	bool sampled = m_SourceCinematicPlayer.Seek_InstanceToMs(prefix + selected, timeMs, targets, false);

	if (sampled && selected == "entrance")
	{
		for (const auto suffix : entranceCompanions)
		{
			if (!m_SourceCinematicPlayer.Seek_InstanceToMs(prefix + string(suffix), timeMs, targets, false))
			{
				sampled = false;
				break;
			}
		}
	}

	if (!sampled)
	{
		OutputDebugStringA(
			("[ValtanSourceCinema] sample failed: " + m_SourceCinematicPlayer.Get_Status() + "\n").c_str());
		Stop_SourceCinematic();
		return false;
	}

	return true;
}

// 호출 위치 · CLevel_ValtanArena::End_CinematicCamera
// m_strSourceCinematic에 보관한 항목을 비운다. m_iSourceCinematicEntity를 0u로 되돌린다.
void CLevel_ValtanArena::Stop_SourceCinematic(const bool_t preserveSoundTail)
{
	if (m_strSourceCinematic.empty())
	{
		if (!preserveSoundTail)
		{
			m_SourceCinematicPlayer.Stop_All(SourceCinematicTargets(), true);
		}

		return;
	}

	if (m_strSourceCinematic == "finale")
	{
		m_bSourceDeathFinished = true;
	}

	m_SourceCinematicPlayer.Stop_All(SourceCinematicTargets(), true, preserveSoundTail);

	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto primary = m_pSourceCinematicBoss.lock())
	{
		primary->Set_CinematicPresentationSuppressed(false);
	}

	m_strSourceCinematic.clear();
	m_iSourceCinematicSequence = 0u;
	m_iSourceCinematicEntity = 0u;
}

// m_pCamera가 null인 경우 false를 반환한다. m_pCamera->Set_SpectateFrozen에 m_Replication.Is_SpectateTargetDead()를 인자로 전달한다.
bool_t CLevel_ValtanArena::Bind_CameraToLocalCharacter()
{
	// 판단 1. m_pCamera의 멤버 Set_SpectateFrozen에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCamera)
	{
		return false;
	}

	m_pCamera->Set_SpectateFrozen(m_Replication.Is_SpectateTargetDead());

	const auto transform = m_Replication.Resolve_CameraTarget();
	const auto localCharacter = m_Replication.Get_CameraCharacter();

	if (nullptr == transform)
	{
		m_pCameraTarget.reset();

		if (m_bCinematicCameraApplied)
		{
			m_pCinematicRestoreTarget.reset();
			return true;
		}
#ifdef _DEBUG
		if (m_bReferenceCameraApplied)
		{
			m_pReferenceCameraRestoreTarget.reset();
			m_pCamera->Set_FollowTarget(nullptr);
			m_pCamera->Set_FollowEnabled(false);
			return true;
		}
#endif
		m_pCamera->Set_FollowTarget(nullptr);
		m_pCamera->Set_FollowEnabled(false);
		return true;
	}

	CCharacter::Set_MapPresentationSizeProfile(m_FollowCameraProfile);

	if (m_pCamera->Get_FollowTarget() == transform)
	{
		return true;
	}

	m_pCameraTarget = localCharacter;

	if (m_bCinematicCameraApplied)
	{
		m_pCinematicRestoreTarget = transform;
		return true;
	}
#ifdef _DEBUG
	if (m_bReferenceCameraApplied)
	{
		m_pReferenceCameraRestoreTarget = transform;
		m_pCamera->Set_FollowTarget(transform);
		m_pCamera->Set_FollowEnabled(false);
		return true;
	}
#endif
	m_pCamera->Set_FollowTarget(transform);
	m_pCamera->Set_FollowEnabled(true);

	return true;
}

NS_END

#ifdef _DEBUG

// timeline의 내용을 m_EffectCinematicEditorTimeline로 이동해 보관한다. CProjectDataRoot가 관리하는 상태의 조회를 Resolve에 맡긴다.
shared_ptr<const CLASS_MOVIE_TIMELINE> CLevel_ValtanArena::Debug_GetEffectCinematicTimeline()
{
	if (m_EffectCinematicEditorTimeline)
	{
		return m_EffectCinematicEditorTimeline;
	}

	CWorldSequenceDocument source;
	string status;
	const auto path =
		CProjectDataRoot::Resolve("Maps/Authoring/LV_LUT_HEARTRB_ED/LV_LUT_HEARTRB_ED.worldsequences.json");

	if (path.empty() || !source.Load(path, "LV_LUT_HEARTRB_ED", {}, {}, status))
	{
		m_EffectCinematicEditorState.status = "Entrance authoring document: " + status;
		return nullptr;
	}

	auto timeline = std::make_shared<CLASS_MOVIE_TIMELINE>();
	timeline->classId = "valtan.entrance";

	// 판단 1. row.boxes에 넣을 값은 EFFECT_CINEMATIC_ENTRANCE_INSTANCES의 각 항목에서 가져온다.
	for (const auto* id : EFFECT_CINEMATIC_ENTRANCE_INSTANCES)
	{
		const auto* instance = source.Find_Instance(id);
		const auto* sequence = instance ? source.Find_Template(instance->templateId) : nullptr;

		if (!instance || !instance->enabled || !sequence || instance->playbackSpeed != 1.f || instance->startDelayMs)
		{
			m_EffectCinematicEditorState.status = "Entrance source instance has an unsupported clock: " + string(id);
			return nullptr;
		}

		timeline->movieDurationMs = (std::max)(timeline->movieDurationMs, static_cast<double>(sequence->durationMs));

		// 판단 1-1. row.boxes에 넣을 값은 sequence->animationTracks의 각 항목에서 가져온다.
		for (const auto& track : sequence->animationTracks)
		{
			CLASS_MOVIE_TIMELINE_ROW row;
			row.kind = "Animation";
			row.id = string(id) + "/" + track.slotId;
			row.label = sequence->displayName;
			CLASS_MOVIE_TIMELINE_BOX box;
			box.id = row.id + "/" + std::to_string(track.startMs);
			box.label = track.displayName.empty() ? track.clipName : track.displayName;
			box.resource = track.clipName;
			box.movieStartMs = track.startMs;
			box.movieEndMs = sequence->durationMs;

			for (const auto& next : sequence->animationTracks)
			{
				if (next.slotId == track.slotId && next.startMs > track.startMs)
				{
					box.movieEndMs = (std::min)(box.movieEndMs, static_cast<double>(next.startMs));
				}
			}

			box.sourceStartMs = track.sourceStartMs;
			box.sourceEndMs = track.sourceStartMs + (box.movieEndMs - box.movieStartMs) * track.playbackRate;
			box.sourceOffsetMs = track.sourceStartMs;
			box.playbackRate = track.playbackRate;
			box.loopAnimation = track.loop;
			row.boxes.push_back(std::move(box));
			timeline->rows.push_back(std::move(row));
		}

		for (const auto& track : sequence->effectTracks)
		{
			if (track.resourceKind != "V1_EFFECT")
			{
				m_EffectCinematicEditorState.status =
					"Entrance editor requires the saved V1 Effect owner: " + track.effectTrackId;
				return nullptr;
			}

			CLASS_MOVIE_TIMELINE_ROW row;
			row.kind = "Effect";
			row.id = track.effectTrackId;
			row.label = track.resourceId;
			CLASS_MOVIE_TIMELINE_BOX box;
			box.id = track.effectTrackId;
			box.label = track.effectTrackId;
			box.resource = track.resourceId;
			box.movieStartMs = sequence->EffectStartMs(track);
			box.movieEndMs = box.movieStartMs + track.durationMs;
			box.sourceEndMs = track.durationMs;
			box.loopAnimation = track.loopEffectToDuration;
			row.boxes.push_back(std::move(box));
			timeline->rows.push_back(std::move(row));
		}
	}

	timeline->sourceDurationMs = timeline->movieDurationMs;

	if (!m_EffectCinematicEditorPlayer.Set_Document(source, SourceCinematicTargets(), status))
	{
		m_EffectCinematicEditorState.status = status;
		return nullptr;
	}

	m_EffectCinematicEditorTimeline = std::move(timeline);
	m_EffectCinematicEditorState.available = true;
	m_EffectCinematicEditorState.durationMs = m_EffectCinematicEditorTimeline->movieDurationMs;
	m_EffectCinematicEditorState.status = "Entrance source actors, animation and Effect occurrences loaded.";

	return m_EffectCinematicEditorTimeline;
}

// m_strSourceCinematic가 비어 있지 않은 경우 또는 m_strActionWorkbenchCinematicPatternId가 비어 있지 않은 경우 false를 반환한다. assets 항목을 정렬해 후속 작업에 넘긴다.
bool_t CLevel_ValtanArena::Prepare_EffectCinematicEditor(string& status)
{
	if (!Debug_GetEffectCinematicTimeline())
	{
		status = m_EffectCinematicEditorState.status;
		return false;
	}

	if (!m_strSourceCinematic.empty() || !m_strActionWorkbenchCinematicPatternId.empty())
	{
		status = "Stop the current cinematic playback before opening the Effect scene preview.";
		return false;
	}

	vector<string> assets;

	// 판단 1. assets에 넣을 값은 m_EffectCinematicEditorTimeline->rows의 각 항목에서 가져온다.
	for (const auto& row : m_EffectCinematicEditorTimeline->rows)
	{
		if (row.kind == "Effect")
		{
			// 판단 1-1. assets에 넣을 값은 row.boxes의 각 항목에서 가져온다.
			for (const auto& box : row.boxes)
			{
				assets.push_back(box.resource);
			}
		}
	}

	std::sort(assets.begin(), assets.end());
	assets.erase(std::unique(assets.begin(), assets.end()), assets.end());
	vector<string> registered;

	if (!CEffectPresentationService::Queue_ProductTargets_Priority(assets, registered, status))
	{
		return false;
	}

	const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(assets);

	if (!probe.bCatalogRevisionCurrent || !probe.bSettled || probe.iPreparedCount != assets.size())
	{
		status = probe.strBlockingFailure.empty()
					 ? "Preparing entrance Effects; press Play again when preparation finishes."
					 : probe.strBlockingFailure;
		return false;
	}

	auto targets = SourceCinematicTargets();
	targets.objectPreparationOwner = &m_SourceCinematicPlayer;

	for (const auto* id : EFFECT_CINEMATIC_ENTRANCE_INSTANCES)
	{
		if (!m_EffectCinematicEditorPlayer.Prepare_InstanceResources(id, targets))
		{
			status = m_EffectCinematicEditorPlayer.Get_Status();
			return false;
		}
	}

	return true;
}

// true 값을 m_EffectCinematicEditorState.active에 기록한다. 입력 status를 Prepare_EffectCinematicEditor에 전달한다.
bool_t CLevel_ValtanArena::Start_EffectCinematicEditor(string& status)
{
	// 판단 1. 이펙트 컷신 에디터가 이미 활성 상태면 입장 시퀀스를 중복 재생하지 않는다. 첫 실행에서 필요한 인스턴스를
	// 준비한 뒤 편집 시계를 시작한다.
	if (m_EffectCinematicEditorState.active)
	{
		return true;
	}

	if (!Prepare_EffectCinematicEditor(status))
	{
		m_EffectCinematicEditorState.status = status;
		return false;
	}

	auto targets = SourceCinematicTargets();
	targets.objectPreparationOwner = &m_SourceCinematicPlayer;
	targets.bCommitWorldRootEffectsAfterSpawn = true;
	m_EffectCinematicEditorPlayer.Set_Paused(true);

	for (const auto* id : EFFECT_CINEMATIC_ENTRANCE_INSTANCES)
	{
		if (!m_EffectCinematicEditorPlayer.Play(id, targets))
		{
			status = m_EffectCinematicEditorPlayer.Get_Status();
			m_EffectCinematicEditorPlayer.Stop_All(targets, true);
			m_EffectCinematicEditorState.status = status;
			return false;
		}
	}

	m_EffectCinematicEditorState.active = true;

	if (const auto boss = m_Replication.Find_PrimaryValtanPresentation())
	{
		m_EffectCinematicSuppressedBoss = boss;
		boss->Set_CinematicPresentationSuppressed(true);
	}

	return true;
}

// timeMs가 유한하지 않은 경우 또는 timeMs 값이 0. 미만인 경우 false를 반환한다. 입력 discontinuous와 id, targets를 m_EffectCinematicEditorPlayer.Seek_InstanceToMs에 전달한다.
bool_t CLevel_ValtanArena::Sample_EffectCinematicEditor(double timeMs, bool discontinuous, string& status)
{
	// 판단 1. timeMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(timeMs) || timeMs < 0.)
	{
		status = "Entrance time must be finite and non-negative.";
		return false;
	}

	if (!Start_EffectCinematicEditor(status))
	{
		return false;
	}

	const double sampled = (std::min)(timeMs, m_EffectCinematicEditorState.durationMs);
	auto targets = SourceCinematicTargets();
	targets.objectPreparationOwner = &m_SourceCinematicPlayer;
	targets.bCommitWorldRootEffectsAfterSpawn = true;
	m_EffectCinematicEditorPlayer.Set_Paused(m_EffectCinematicEditorState.paused);

	for (const auto* id : EFFECT_CINEMATIC_ENTRANCE_INSTANCES)
	{
		if (!m_EffectCinematicEditorPlayer.Seek_InstanceToMs(id, static_cast<f32_t>(sampled), targets, discontinuous))
		{
			status = m_EffectCinematicEditorPlayer.Get_Status();
			m_EffectCinematicEditorState.status = status;
			m_EffectCinematicEditorState.paused = true;
			return false;
		}
	}

	m_EffectCinematicEditorState.clockMs = sampled;

	// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto boss = m_EffectCinematicSuppressedBoss.lock())
	{
		boss->Set_CinematicPresentationSuppressed(true);
	}

	status = m_EffectCinematicEditorState.selectionActive
				 ? "Selected Elements follow the entrance actors and original occurrence clock."
				 : "Entrance actors and all saved Effect occurrences share the original scene clock.";
	m_EffectCinematicEditorState.status = status;

	return true;
}

// false 값을 m_EffectCinematicEditorState.selectionActive에 기록한다. previous.paused 값을 m_EffectCinematicEditorState.paused에 대응시켜 기록한다.
bool_t CLevel_ValtanArena::Debug_PlayEffectCinematic(string& status)
{
	const auto previous = m_EffectCinematicEditorState;

	m_EffectCinematicEditorState.selectionActive = false;
	m_EffectCinematicEditorState.selectionRepeat = false;
	m_EffectCinematicEditorState.paused = false;

	if (Sample_EffectCinematicEditor(0., true, status))
	{
		return true;
	}

	m_EffectCinematicEditorState.paused = previous.paused;
	m_EffectCinematicEditorState.selectionActive = previous.selectionActive;
	m_EffectCinematicEditorState.selectionRepeat = previous.selectionRepeat;

	return false;
}

// true 값을 m_EffectCinematicEditorState.paused에 기록한다. 입력 timeMs와 true, status를 Sample_EffectCinematicEditor에 전달한다.
bool_t CLevel_ValtanArena::Debug_SeekEffectCinematic(double timeMs, string& status)
{
	const bool paused = m_EffectCinematicEditorState.paused;

	m_EffectCinematicEditorState.paused = true;

	if (Sample_EffectCinematicEditor(timeMs, true, status))
	{
		return true;
	}

	m_EffectCinematicEditorState.paused = paused;

	return false;
}

// paused 값을 m_EffectCinematicEditorState.paused에 기록한다. m_EffectCinematicEditorPlayer에 Set_Paused를 전달한다. 이 단계에 사용하는 인자는 paused이다.
void CLevel_ValtanArena::Debug_PauseEffectCinematic(bool paused)
{
	m_EffectCinematicEditorState.paused = paused;
	m_EffectCinematicEditorPlayer.Set_Paused(paused);
}

void CLevel_ValtanArena::Debug_StopEffectCinematic()
{
	m_EffectCinematicEditorPlayer.Stop_All(SourceCinematicTargets(), true);

	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto boss = m_EffectCinematicSuppressedBoss.lock(); boss && m_strSourceCinematic.empty())
	{
		boss->Set_CinematicPresentationSuppressed(false);
	}

	m_EffectCinematicSuppressedBoss.reset();
	m_EffectCinematicEditorState.active = false;
	m_EffectCinematicEditorState.paused = true;
	m_EffectCinematicEditorState.clockMs = 0.;
	// Stop_All은 초안·Solo 필터를 유지해 이후 Seek에서도 같은 선택을 사용한다.
}

// false 값을 m_EffectCinematicEditorState.selectionActive에 기록한다. 입력 status를 Prepare_EffectCinematicEditor에 전달한다.
bool_t CLevel_ValtanArena::Debug_PreviewCinematicEffect(const EFFECT_DOCUMENT_DESC& document, string& status)
{
	if (!Prepare_EffectCinematicEditor(status))
	{
		return false;
	}

	auto targets = SourceCinematicTargets();
	targets.bCommitWorldRootEffectsAfterSpawn = true;

	// 판단 1. 선택한 문서 미리보기에 성공한 뒤에만 실행 중인 에디터 시각으로 샘플한다. 실패한 문서가 켜진 연출의 화면
	// 상태를 다음 시각으로 밀지 않게 한다.
	if (!m_EffectCinematicEditorPlayer.Preview_EffectDocument(document, targets, status))
	{
		return false;
	}

	m_EffectCinematicEditorState.selectionActive = false;
	m_EffectCinematicEditorState.selectionRepeat = false;

	return !m_EffectCinematicEditorState.active ||
		   Sample_EffectCinematicEditor(m_EffectCinematicEditorState.clockMs, true, status);
}

// trackId 값을 m_strEffectCinematicSelectedTrackId에 기록한다. timeline->rows의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
bool_t CLevel_ValtanArena::Debug_SelectCinematicEffectOccurrence(const string& trackId, string& status)
{
	const auto timeline = Debug_GetEffectCinematicTimeline();

	// 판단 1. timeline의 멤버 rows에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!timeline)
	{
		status = m_EffectCinematicEditorState.status;
		return false;
	}

	if (!trackId.empty() && std::none_of(
								timeline->rows.begin(),
								timeline->rows.end(),
								[&](const auto& row)
								{
									return row.kind == "Effect" && std::any_of(
																	   row.boxes.begin(),
																	   row.boxes.end(),
																	   [&](const auto& box)
																	   {
																		   return box.id == trackId;
																	   });
								}))
	{
		status = "The selected Effect occurrence is outside this entrance scene.";
		return false;
	}

	m_strEffectCinematicSelectedTrackId = trackId;
	status = trackId.empty() ? "Element Solo will include every occurrence of its shared Effect."
							 : "Element Solo will isolate occurrence: " + trackId;

	return true;
}

bool_t CLevel_ValtanArena::Debug_PreviewCinematicEffectSelection(
	const EFFECT_DOCUMENT_DESC& full,
	const EFFECT_DOCUMENT_DESC& selected,
	const vector<string>& ids,
	double startMs,
	double endMs,
	string& status)
{
	// 판단 1. startMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(startMs) || !std::isfinite(endMs) || startMs < 0. || endMs <= startMs)
	{
		status = "Select a finite Element playback window.";
		return false;
	}

	if (!Prepare_EffectCinematicEditor(status))
	{
		return false;
	}

	const CLASS_MOVIE_TIMELINE_BOX* occurrence = nullptr;

	if (!m_strEffectCinematicSelectedTrackId.empty())
	{
		for (const auto& row : m_EffectCinematicEditorTimeline->rows)
		{
			if (row.kind == "Effect")
			{
				for (const auto& box : row.boxes)
				{
					if (box.id == m_strEffectCinematicSelectedTrackId && box.resource == full.strEffectAssetId)
					{
						occurrence = &box;
					}
				}
			}
		}

		// 공유 몸체를 교체할 때 관계없는 occurrence 필터를 물려주지 않는다.
		if (!occurrence)
		{
			m_strEffectCinematicSelectedTrackId.clear();
		}
	}

	if (!occurrence)
	{
		for (const auto& row : m_EffectCinematicEditorTimeline->rows)
		{
			if (row.kind == "Effect")
			{
				for (const auto& box : row.boxes)
				{
					if (box.resource == full.strEffectAssetId &&
						(!occurrence || (m_EffectCinematicEditorState.clockMs >= box.movieStartMs &&
										 m_EffectCinematicEditorState.clockMs < box.movieEndMs)))
					{
						occurrence = &box;
					}
				}
			}
		}
	}

	// 판단 2. occurrence의 멤버 movieStartMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!occurrence)
	{
		status = "The selected Effect is outside this entrance sequence.";
		return false;
	}

	const double begin = (std::min)(occurrence->movieStartMs + startMs, occurrence->movieEndMs);
	const double end = (std::min)(occurrence->movieStartMs + endMs, occurrence->movieEndMs);

	if (begin >= end)
	{
		status = "The selected Element is outside its entrance occurrence window.";
		return false;
	}

	auto targets = SourceCinematicTargets();
	targets.bCommitWorldRootEffectsAfterSpawn = true;

	// 판단 3. 범위를 비우면 양쪽 눈을 모두 포함한다. 고정 트랙을 지정하면 해당 occurrence만 고른다.
	if (!m_EffectCinematicEditorPlayer
			 .Preview_EffectSelection(full, selected, ids, m_strEffectCinematicSelectedTrackId, targets, status))
	{
		return false;
	}

	m_EffectCinematicSelectionStartMs = begin;
	m_EffectCinematicSelectionEndMs = end;
	m_EffectCinematicEditorState.selectionActive = true;

	const double clock = (std::clamp)(m_EffectCinematicEditorState.clockMs, begin, end);

	return !m_EffectCinematicEditorState.active || Sample_EffectCinematicEditor(clock, true, status);
}

// repeat 값을 m_EffectCinematicEditorState.selectionRepeat에 기록한다. 입력 status와 m_EffectCinematicSelectionStartMs, true를 Sample_EffectCinematicEditor에 전달한다.
bool_t CLevel_ValtanArena::Debug_PlayCinematicEffectSelection(
	const EFFECT_DOCUMENT_DESC& full,
	const EFFECT_DOCUMENT_DESC& selected,
	const vector<string>& ids,
	double startMs,
	double endMs,
	bool repeat,
	string& status)
{
	if (!Debug_PreviewCinematicEffectSelection(full, selected, ids, startMs, endMs, status))
	{
		return false;
	}

	const bool paused = m_EffectCinematicEditorState.paused;

	m_EffectCinematicEditorState.paused = false;

	// 판단 1. 선택한 부분 재생은 지정한 시작 ms를 먼저 샘플할 수 있어야 한다. 첫 샘플을 준비하지 못하면 재생 중인
	// 것으로 표시하지 않는다.
	if (!Sample_EffectCinematicEditor(m_EffectCinematicSelectionStartMs, true, status))
	{
		m_EffectCinematicEditorState.paused = paused;
		return false;
	}

	m_EffectCinematicEditorState.selectionRepeat = repeat;

	return true;
}

// false 값을 m_EffectCinematicEditorState.selectionActive에 기록한다. 입력 status를 m_EffectCinematicEditorPlayer.Clear_EffectPreviews에 전달한다.
bool_t CLevel_ValtanArena::Debug_ClearCinematicEffectPreviews(string& status)
{
	Debug_StopEffectCinematic();

	if (!m_EffectCinematicEditorPlayer.Clear_EffectPreviews(status))
	{
		return false;
	}

	m_EffectCinematicEditorState.selectionActive = false;
	m_EffectCinematicEditorState.selectionRepeat = false;
	m_strEffectCinematicSelectedTrackId.clear();

	return true;
}

// rate 값을 m_EffectCinematicEditorState.playbackRate에 기록한다.
bool_t CLevel_ValtanArena::Debug_SetEffectCinematicPlaybackRate(double rate)
{
	// 판단 1. rate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(rate) || rate < .05 || rate > 4.)
	{
		return false;
	}

	m_EffectCinematicEditorState.playbackRate = rate;

	return true;
}

// Sample_EffectCinematicEditor에 clock, discontinuous, status를 인자로 전달한다.
void CLevel_ValtanArena::Update_EffectCinematicEditor(f32_t dt)
{
	if (!m_EffectCinematicEditorState.active)
	{
		return;
	}

	// 판단 1. 원본 컷신이나 워크벤치 패턴이 현재 장면을 구동하면 이 에디터 시계는 진행하지 않는다. 일시정지나 유효하지
	// 않은 델타도 자동 진행에서 제외한다.
	if (!m_strSourceCinematic.empty() || !m_strActionWorkbenchCinematicPatternId.empty())
	{
		Debug_StopEffectCinematic();
		m_EffectCinematicEditorState.status = "Entrance editor playback yielded to the active cinematic.";
		return;
	}

	if (m_EffectCinematicEditorState.paused || !std::isfinite(dt) || dt <= 0.f)
	{
		return;
	}

	double clock = m_EffectCinematicEditorState.clockMs + dt * 1000. * m_EffectCinematicEditorState.playbackRate;
	const double end = m_EffectCinematicEditorState.selectionActive ? m_EffectCinematicSelectionEndMs
																	: m_EffectCinematicEditorState.durationMs;
	bool discontinuous = false;

	if (clock >= end)
	{
		if (m_EffectCinematicEditorState.selectionActive && m_EffectCinematicEditorState.selectionRepeat)
		{
			clock = m_EffectCinematicSelectionStartMs +
					std::fmod(
						clock - m_EffectCinematicSelectionStartMs,
						m_EffectCinematicSelectionEndMs - m_EffectCinematicSelectionStartMs);
			discontinuous = true;
		}
		else
		{
			clock = end;
			m_EffectCinematicEditorState.paused = true;
		}
	}

	string status;

	if (!Sample_EffectCinematicEditor(clock, discontinuous, status))
	{
		m_EffectCinematicEditorState.status = status;
		m_EffectCinematicEditorState.paused = true;
	}
}
#endif

NS_BEGIN(Client)
void CLevel_ValtanArena::Submit_WorldPresentation(const string&)
{
	Submit_TriggerMarkers();
}
// 발탄 레이드 레벨을 생성하고 초기화가 끝난 인스턴스만 반환한다.
unique_ptr<CLevel_ValtanArena> CLevel_ValtanArena::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto instance = unique_ptr<CLevel_ValtanArena>(new CLevel_ValtanArena(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize()))
	{
		return nullptr;
	}

	return instance;
}
NS_END
