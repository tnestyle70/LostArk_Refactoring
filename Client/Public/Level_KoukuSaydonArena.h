#pragma once

// 쿠크 아레나의 복제 상태·맵·월드 연출·제품 UI와 저작 미리보기를 연결하는 Level 상태와 외부 계약을 정의한다.

#include "Client_Defines.h"
#include "DataJsonFwd.h"
#include "ArenaCameraProfile.h"
#include "ClientReplication.h"
#include "DeployPropRuntime.h"
#include "Effect_Presentation.h"
#include "Loading_BossKoukuSaydon.h"
#include "Level.h"
#include "ILevelScenePresentation.h"
#include "ILevelWorldPresentation.h"
#include "MapAuthoringHost.h"
#include "MapAssetManager.h"
#include "MapLightPresentationRuntime.h"
#include "PlayerController.h"
#include "PartyInteractionView.h"
#include "StatusEffectTextView.h"
#include "RaidGateProgressView.h"
#include "InteractKeyPromptView.h"
#include "ValtanCinematicCameraDocument.h"
#include "ValtanCinematicCameraController.h"
#include "WorldPlayerChatBubbleView.h"
#include "WorldPlayerNameplateView.h"
#include "WorldSequencePlayer.h"

NS_BEGIN(Engine)
class CTransform;
NS_END

NS_BEGIN(Client)

class CClientPresentationResources;
class ILevelSceneTools;
class CRenderingProfileService;
class CCamera_Free;
class CCharacter;
class CKoukuSaydon;
class CTrigger_Box;
class IPlayerCommandSink;
class IWorldEntityCommandSink;

class CUILayoutRuntime;
class CKoukuMadnessGaugeView;
class CMvpResultView;

class CLevel_KoukuSaydonArena final : public CLevel,
									  public ILevelScenePresentation,
									  public ILevelRaidPresentation,
									  public ILevelWorldPresentation
#ifdef _DEBUG
	,
									  public IMapAuthoringHost
#endif
{
public:
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::UpdateLightingPreview
	void Set_MapLightAuthoringOverride(shared_ptr<CMapLightPresentationRuntime> lights);
	// Composition의 재생 위치를 옮기거나 중지한 뒤 월드를 그리기 직전에 한 번 호출한다.
	// 재정의하는 가상 함수 · ILevelWorldPresentation::Submit_WorldPresentation
	void Submit_WorldPresentation(const string& profileId) override;
	// Engine이 갱신한 보스·카드의 위치와 이번 관문 시각을 재생기에 전달한다.
	// 재정의하는 가상 함수 · ILevelRaidPresentation::Update_ScenePresentation
	void Update_ScenePresentation(
		f32_t dt,
		const ComPtr<ID3D11Device>& device,
		const ComPtr<ID3D11DeviceContext>& context,
		CClientPresentationResources& resources,
		ILevelSceneTools& tools) override;
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_WorldPresentation
	void Submit_MapLightFrame();
	// 맵 조명 비교는 현재 세션의 표시만 바꾼다. 저작 문서와 관문 조명의 변환을 보존한다.
	enum class MAP_LIGHT_COMPARISON
	{
		CURRENT,
		SOURCE_IMPORT,
		DISABLED
	};
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_RestorationSection
	bool_t Set_MapLightComparison(MAP_LIGHT_COMPARISON mode, string& outStatus);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Return_ToEntryProfile
	// 이 객체에 저장된 m_eMapLightComparison 값을 반환한다.
	MAP_LIGHT_COMPARISON Get_MapLightComparison() const
	{
		return m_eMapLightComparison;
	}
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_SessionBar
	void Reset_MapLightComparison();
	// 호출 위치 · RenderingBenchmark.cpp의 ComparisonConditions
	uint64_t Get_MapLightComparisonFingerprint() const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize
	bool_t Reload_MapLights();
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Load_StageMarkers에서 참조하는 자료형이다.
	struct KOUKU_STAGE_MARKER final
	{
		string strStageId;
		string strPlacementId;
		string strDisplayNameKo;
		string strSourceLevelId;
	};

	/* 저작된 카메라 숏 하나다. 로컬 캐릭터가 박스 안에
	   있는 동안 지정한 자세를 고정해 파티가 움직여도 원본
	   영상처럼 배경을 유지한다. 박스를 벗어나면 일반
	   추적 카메라에 제어를 돌려준다. */
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Create_CameraShot에서 지역 선언에 쓰고, KoukuArenaPresentation::Camera_ShotJson에서 매개변수로 받는다.
	struct KOUKU_CAMERA_SHOT final
	{
		string strShotId;
		string strDisplayName;
		uint32_t iDefaultHoldMs = 3000u;
		bool_t bPatternOnly = false;
		VALTAN_CINEMATIC_CAMERA_EASING eTransitionEasing = VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP;
		/* 값이 비면 박스 체류로 숏의 수명을 정한다. 시퀀스가
		   지정되면 해당 시퀀스의 재생 시간 동안 숏을 유지하므로
		   시퀀스를 작동시킨 트리거가 카메라도 함께 시작한다. */
		string strSequenceInstanceId;
		float3_t vCenter = {};
		float3_t vHalfExtents = {};
		f32_t fYawDegrees = 0.f;
		float3_t vEye = {};
		float3_t vLookAt = {};
		f32_t fFovYDegrees = 60.f;
		uint32_t iBlendInMs = 0u;
		uint32_t iBlendOutMs = 0u;
		uint32_t iPriority = 0u;
		/* 횡스크롤 구간은 구도를 유지한 채 로컬
		   캐릭터를 따라 이동한다. 두 오프셋은 캐릭터
		   위치에 더하며 캐릭터가 없을 때는 저작된
		   eye와 lookAt을 사용한다. */
		bool_t followsPlayer = false;
		float3_t vFollowEyeOffset = {};
		float3_t vFollowLookAtOffset = {};
		/* 트랙이 없는 숏은 저작된 단일 자세를
		   유지한다. 트랙이 있으면 연결된 시퀀스의
		   시각을 기존 시네마틱 샘플러에 전달해 동일한
		   이징과 스플라인을 사용한다. */
		bool_t hasCameraTrack = false;
		VALTAN_CINEMATIC_CAMERA_CUE CameraTrack;
	};

public:
	using WORLD_EMISSION_ANCHOR = function<bool_t(f32_t, float4x4_t&)>;
	using WORLD_EMISSION_RESOLVER = function<bool_t(uint32_t, string_view, string_view, WORLD_EMISSION_ANCHOR&)>;
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_ScenePresentation
	// resolver의 내용을 m_WorldEmissionResolver로 이동해 보관한다.
	void Set_CompositionWorldEmissionResolver(WORLD_EMISSION_RESOLVER resolver)
	{
		m_WorldEmissionResolver = std::move(resolver);
	}
	// 재정의하는 가상 함수 · ILevelScenePresentation::Read_CameraEnvironment
	// 쿠크 연출 또는 로컬 마리오 스테이지가 진행 중이면 시네마틱 카메라 환경을 요청한다. 선택창 조명과 선박 안개는 사용하지 않는다.
	LEVEL_CAMERA_ENVIRONMENT Read_CameraEnvironment() const override
	{
		return {Is_CinematicPresentationActive() || Is_LocalMarioStageActive(), false, nullptr};
	}
	// 재정의하는 가상 함수 · ILevelScenePresentation::Keeps_RaidPlayer
	// 쿠크 레벨에서는 관문 연출에 쓰는 레이드 재생기를 유지하도록 월드 프레임에 알린다.
	bool Keeps_RaidPlayer() const override
	{
		return true;
	}
	// 재정의하는 가상 함수 · ILevelRaidPresentation::Update_GateSceneProfile
	void Update_GateSceneProfile(CRenderingProfileService& profiles, string& status) override;
	// 재정의하는 가상 함수 · ILevelRaidPresentation::Update_AdmittedPresentation
	void Update_AdmittedPresentation() override;
	// 재정의하는 가상 함수 · ILevelRaidPresentation::Consume_PlaybackReset
	void Consume_PlaybackReset(ILevelSceneTools& tools) override;
	// 재정의하는 가상 함수 · CLevel::Update
	virtual void Update(f32_t fTimeDelta) override;
	// 재정의하는 가상 함수 · CLevel::Render
	virtual HRESULT Render() override;
	// 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::RenderHUDBarPositionControls
	bool_t Get_MadnessGaugePosition(float2_t& screenOffset, f32_t& feetOffsetMeters) const;
	// 대표 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::RenderHUDBarPositionControls
	bool_t Set_MadnessGaugePosition(const float2_t& screenOffset, f32_t feetOffsetMeters);
	// 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::RenderHUDBarPositionControls
	bool_t Save_MadnessGaugePosition(string& status);
	// 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::RenderHUDBarPositionControls
	bool_t Reload_MadnessGaugePosition(string& status);
	// 소유 객체의 m_FollowCameraProfile에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const ARENA_CAMERA_PROFILE& Get_FollowCameraProfile() const
	{
		return m_FollowCameraProfile;
	}
	// 소유 객체의 m_EffectiveFollowCameraProfile에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const ARENA_CAMERA_PROFILE& Get_EffectiveFollowCameraProfile() const
	{
		return m_EffectiveFollowCameraProfile;
	}
	// 소유 객체의 m_strFollowCameraProfileStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_FollowCameraProfileStatus() const
	{
		return m_strFollowCameraProfileStatus;
	}
	bool_t Set_FollowCameraProfile(const ARENA_CAMERA_PROFILE& profile, string& outStatus);

	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Open
	// s_pActiveInstance에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	static CLevel_KoukuSaydonArena* Get_Active()
	{
		return s_pActiveInstance;
	}
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap
	// 입력 outSnapshot를 m_Replication.Collect_MinimapMarkers에 전달한다.
	void Collect_MinimapMarkers(CClientReplication::MINIMAP_MARKER_SNAPSHOT& outSnapshot) const
	{
		m_Replication.Collect_MinimapMarkers(outSnapshot);
	}

	/* 현재 광기 변신 외형을 포함한 서버 복제 표현을 읽기 전용으로 제공한다. */
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample
	// m_Replication.Get_LocalCharacter에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CCharacter> Get_LocalCharacter() const
	{
		return m_Replication.Get_LocalCharacter();
	}
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_WorldHealthBars
	// m_Replication.Get_CameraPlayerSnapshot에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	const LostArk::Shared::PLAYER_SNAPSHOT* Get_CameraPlayerSnapshot() const
	{
		return m_Replication.Get_CameraPlayerSnapshot();
	}
	// 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_WorldHealthBars 내부 람다 (entityId에 state.iNetEntityId 전달)
	// m_Replication.Should_ShowKoukuPlayerWorldUI에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Should_ShowPlayerWorldUI(LostArk::Shared::NET_ENTITY_ID entityId) const
	{
		return m_Replication.Should_ShowKoukuPlayerWorldUI(entityId);
	}
	// 호출 위치 · RaidHUDCombatText.cpp의 CRaidHUDPresenter::RenderDamageNumbers (targetId에 damageEvent.Event.iTargetNetEntityId 전달)
	// m_Replication.Should_ShowKoukuDamageWorldUI에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Should_ShowDamageWorldUI(
		LostArk::Shared::NET_ENTITY_ID targetId, LostArk::Shared::PLAYER_ID sourcePlayerId) const
	{
		return m_Replication.Should_ShowKoukuDamageWorldUI(targetId, sourcePlayerId);
	}
	/* CMainApp의 파티 창은 서버 로스터와 각 플레이어의 HP·광기 값을 연결해 읽는다. */
	void Drain_ChatLines(vector<CClientReplication::CHAT_LINE>& outLines)
	{
		m_Replication.Drain_ChatLines(outLines);
	}
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	// 파티 이동 실패 알림의 텍스트를 쿠크 아레나 화면에 그린다.
	void Render_TransferFailureNotice()
	{
		m_PartyTransferNotice.Render_TransferNoticeText();
	}
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	// m_Replication.Get_GuideState에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	const LostArk::Shared::S2C_GUIDE_STATE* Get_GuideState() const
	{
		return m_Replication.Get_GuideState();
	}
	// m_Replication의 Get_PartyRoster에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
	const LostArk::Shared::S2C_PARTY_ROSTER& Get_PartyRoster() const
	{
		return m_Replication.Get_PartyRoster();
	}
	// m_Replication의 Get_PlayerHealth에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
	const CReplicatedPlayerHealth& Get_PlayerHealth() const
	{
		return m_Replication.Get_PlayerHealth();
	}

	/* F1의 "KoukuSaydon Arena" 관문 버튼
	   하나를 정의한다. 서버가 지정된 비활성 보스 배치를 올리고
	   디버그 순간이동으로 요청한 플레이어만 이동시킨다. HUD는
	   지정한 보스 원형을 추적한다. 위치는 Move Player로
	   측정한 저작값이며 서버가 내비게이션·높이·충돌을
	   검사한다. 내비게이션이 없어 보류된 관문은 사유만 표시한다. */
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_ActivateGate에서 지역 선언에 쓰는 형식이다.
	struct KOUKU_DEBUG_GATE final
	{
		const char_t* pLabel = nullptr;
		array<const char_t*, 2> BossPlacementIds = {nullptr, nullptr};
		float3_t vPlayerPosition = {};
		const char_t* pHudFocusArchetypeId = nullptr;
		/* 관문을 올린 뒤 Kouku Boss Tool과 Complete Play가 대상으로
		   삼을 pHudFocusArchetypeId 보스의 배치다. 비어 있으면
		   1관문 쿠크를 유지한다. */
		const char_t* pTestPlacementId = nullptr;
		const char_t* pDeferredReason = nullptr;
	};
	static const array<KOUKU_DEBUG_GATE, 9>& Get_DebugGates();
	// 서버 레이드 표현을 담당하는 공통 소유자다. 편집기도 같은 인스턴스를 사용한다.
	// 직접 호출 · CDevTool_Manager::Render_GuideAI(DeveloperToolFrame.cpp)
	CPlayerController& Get_DebugPlayerController()
	{
		return m_PlayerController;
	}
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Cancel
	void Debug_ReturnToPlayerCamera();
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update
	void Debug_SetSequenceCombatPending(bool_t pending);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_TriggerMoveFade
	void Debug_HoldSequenceCombatFade();
	// 이 클라이언트에 대해 서버가 승인한 마리오 표현 변경만 포함한다.
	const string& Get_GatePresentationProfileId() const;
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update_Readiness (gateId에 state.strGateId 전달)
	bool_t Prepare_ServerRaidGatePresentation(const string& gateId, string& status);
	// 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update_Presentation (gateId에 state.strGateId 전달)
	bool_t Apply_ServerRaidGatePresentation(const string& gateId, uint32_t epoch, string& status);
	// 승인된 로컬 시퀀스는 레벨이 기존에 소유한 Music 채널을 공유한다.
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Notify_SequencePreviewStarted
	void Notify_SequencePlaybackStarted();
	// 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Claim
	void Notify_SequencePlaybackEnded();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_Gate3Auras
	bool_t Is_AtGate3EntryTerrace() const;
	// 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update_Presentation
	bool_t Begin_ServerRaidCinematicPresentation(string& status);
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update
	bool_t End_ServerRaidCinematicPresentation(bool_t restorePrevious, string& status);
	static constexpr size_t NO_ACTIVE_DEBUG_GATE = static_cast<size_t>(-1);

#ifdef _DEBUG
	/* IMapAuthoringHost를 통해 Debug Map Tool이 아레나의
	   실제 맵 배치를 제자리에서 편집한다. 런타임 컨테이너는 아레나가 계속 소유한다. */
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringLevelIndex
	uint32_t Get_MapAuthoringLevelIndex() const override
	{
		return ETOUI(LEVEL::KOUKUSAYDON_ARENA);
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringLabel
	// 호출자가 이 항목을 구분하거나 표시할 때 사용하는 고정 문자열 "Kouku"를 반환한다.
	const char_t* Get_MapAuthoringLabel() const override
	{
		return "Kouku";
	}
	// 소유 객체의 m_MapAssetManager에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 가상 호출 경로 · IMapAuthoringHost::Get_AuthoringMapAssetManager(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	CMapAssetManager& Get_AuthoringMapAssetManager() override
	{
		return m_MapAssetManager;
	}
	// m_MapAssetManager의 Get_Catalog에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
	// 가상 호출 경로 · IMapAuthoringHost::Get_MapAuthoringCatalog(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	const CMapAssetCatalog& Get_MapAuthoringCatalog() const override
	{
		return m_MapAssetManager.Get_Catalog();
	}
	// m_MapAssetManager의 Get_MutablePlacements를 호출해 그 결과를 반환한다.
	// 가상 호출 경로 · IMapAuthoringHost::Get_MapAuthoringPlacements(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	vector<MAP_RUNTIME_PLACED_ENTRY>& Get_MapAuthoringPlacements() override
	{
		return m_MapAssetManager.Get_MutablePlacements();
	}
	// m_MapAssetManager의 Get_AuthoringBatches를 호출해 그 결과를 반환한다.
	// 가상 호출 경로 · IMapAuthoringHost::Get_MapAuthoringBatches(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	vector<MAP_RUNTIME_STATIC_BATCH_ENTRY>& Get_MapAuthoringBatches() override
	{
		return m_MapAssetManager.Get_AuthoringBatches();
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringDeployRuntime
	// 쿠크 레벨이 소유한 배치 소품 런타임의 주소를 맵 저작 도구에 제공한다. 도구는 레벨 수명 안에서 사용한다.
	CDeployPropRuntime* Get_MapAuthoringDeployRuntime() override
	{
		return &m_DeployRuntime;
	}
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Apply_RuntimeAuthoringActive
	// active 값을 m_bMapAuthoringActive에 보관한다.
	void Set_MapAuthoringActive(bool_t active) override
	{
		m_bMapAuthoringActive = active;
	}
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Rebase_RuntimeMotions
	// 쿠크 레벨에서 수정된 배치 기록을 맵 런타임에 넘겨 자체 모션의 기준을 편집 결과와 맞춘다.
	void Rebase_MapAuthoringSelfMotions(const vector<MAP_PLACEMENT_RECORD>& records) override
	{
		m_MapAssetManager.Rebase_AuthoringSelfMotions(records);
	}
	// Make_WorldSequenceTargets에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	// 가상 호출 경로 · IMapAuthoringHost::Make_MapAuthoringTargets(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	CWorldSequencePlayer::TARGET_SET Make_MapAuthoringTargets() override
	{
		return Make_WorldSequenceTargets();
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Can_ChangeMapAuthoringStructure
	// Can_ReplaceMapAuthoringTargets 검사를 통과한 경우 true를 반환한다.
	bool_t Can_ChangeMapAuthoringStructure(string& outReason) const override
	{
		if (Can_ReplaceMapAuthoringTargets())
		{
			return true;
		}
		outReason = "Stop active arena/Object/Composition playback before adding, deleting or reloading map objects.";
		return false;
	}
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Can_ReplaceRuntimeAuthoringTargets
	// 아레나 시퀀스·합성 월드 큐·오브젝트 및 마리오 미리보기 등 기존 배치를 참조하는 재생이 없을 때만 맵 저작 대상을 교체할 수 있다.
	bool_t Can_ReplaceMapAuthoringTargets() const
	{
		return !m_SequencePlayer.Has_ActiveInstances() && m_CompositionWorldPreviewCues.empty() &&
			   m_OwnedWorldCues.empty() && (!m_pWorldObjectPreview || !m_pWorldObjectPreview->Has_ActiveInstances()) &&
			   (!m_pMarioBombPlayer || !m_pMarioBombPlayer->Has_ActiveInstances());
	}
#endif
	// 도구 설정은 공유하지만 gaze wire의 실제 렌더 제출은 Debug에서만 수행한다.
	// 호출 위치 · RaidArenaControls.cpp의 CKoukuArenaDebugPanel::Render_Sight
	void Set_DebugGazeView(bool visible, float halfAngleDegrees, float distanceM)
	{
		m_bDebugGazeView = visible;
		m_fDebugGazeHalfAngle = halfAngleDegrees;
		m_fDebugGazeDistance = distanceM;
	}
	// F1은 Level의 현재 표시 상태를 읽어 재입장 시 기본 OFF와 UI 값을 일치시킨다.
	// 호출 위치 · RaidArenaControls.cpp의 CKoukuArenaDebugPanel::Render_Sight (반환값을 gazeVisible에 저장)
	bool Is_DebugGazeViewVisible() const
	{
		return m_bDebugGazeView;
	}
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Focus_WorldLevelPosition
	// m_pCamera의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<CCamera_Free> Get_DebugCamera() const
	{
		return m_pCamera;
	}
	// SequencerPreviewWorld.cpp의 SequencerPreview::Begin_KoukuWorldPreview에서 참조하는 자료형이다.
	struct COMPOSITION_WORLD_PREVIEW_CUE final
	{
		string occurrenceId;
		string instanceId;
		uint32_t startMs = 0u;
		uint32_t durationMs = 0u;
		f32_t playbackSpeed = 1.f;
		float3_t positionOffset{};
		optional<CWorldSequencePlayer::OBJECT_PLACEMENT> placement;
		WORLD_EMISSION_ANCHOR emissionAnchor;
		string bossArchetypeId;
		string actorProfileId;
	};
	// 호출 위치 · SequencerPreviewWorld.cpp의 SequencerPreview::Begin_KoukuWorldPreview (patternId에 pattern.strPatternId 전달)
	bool_t Debug_BeginCompositionWorldPreview(
		const string& patternId,
		vector<COMPOSITION_WORLD_PREVIEW_CUE> cues,
		string& status,
		const CWorldSequenceDocument* sourceDocument = nullptr);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Preview_HasActiveWorldBox 내부 람다
	bool_t Debug_HasVisibleCompositionWorldBox(string_view occurrenceId) const;
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Refresh_WorldPlacementAuthoring 내부 람다 (occurrenceId에 box.strOccurrenceId 전달)
	bool_t Debug_SetCompositionWorldPlacement(
		const string& occurrenceId, const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement, string& status);
	// 대표 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	// m_strCompositionWorldPreviewFailure의 값을 출력 참조 status로 옮긴다.
	bool_t Debug_SampleCompositionWorldPreview(
		const string& patternId,
		bool_t playing,
		uint32_t clockMs,
		string& status,
		const decltype(CWorldSequencePlayer::TARGET_SET::bossAnchor)& bossAnchorOverride = {});
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Stop
	void Debug_StopCompositionWorldPreview();
	// 디버그 카메라 이동 속도를 즉시 적용하고 프로세스가 종료될 때까지 이 아레나의 값을 보관한다.
	// 호출 위치 · VehicleDebugPanel.cpp의 CameraDebugControls::Render 내부 람다
	bool_t Set_DebugCameraSpeed(f32_t metersPerSecond);
	/* 이전 관문 보스 제거, 새 보스 배치, 플레이어
	   순간이동을 서버의 타입별 명령으로 요청하고 HUD와 패턴
	   시험 대상을 새 보스로 정한다. 실제 스폰과 이동은 서버가
	   수행한다. */
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Prepare_ServerPlay
	bool_t Debug_ActivateGate(size_t gateIndex, string& outStatus, bool_t preservePlayerPosition = false);
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	bool_t Debug_DespawnArenaBosses(string& outStatus);
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	bool_t Debug_DespawnFireObjects(string& outStatus);
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	bool_t Debug_ReturnToStart(string& outStatus);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_PlaybackReset
	// m_bDebugStartSucceeded, false를 std의 exchange에 전달해 얻은 결과를 반환한다.
	bool_t Consume_DebugReturnToStartSucceeded()
	{
		return std::exchange(m_bDebugStartSucceeded, false);
	}
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateCommandResults
	void Debug_RetireGateActivation(const string& reason);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_Play
	// 이 객체에 저장된 m_iActiveDebugGate 값을 반환한다.
	size_t Get_ActiveDebugGate() const
	{
		return m_iActiveDebugGate;
	}
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Update_PlayPreparation (gateIndex에 pending.iGateIndex 전달)
	bool_t Is_DebugGateApprovedForServerPlay(size_t gateIndex) const;
	// 같은 관문을 다시 선택하더라도 관문 활성화 요청을 새로 제출할 때마다 값이 바뀐다.
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Prepare_ServerPlay
	uint32_t Get_DebugGateGeneration() const
	{
		return m_iNextDebugGateRequestSequence;
	}
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update_Readiness
	// Prepare_CompletePlayResources에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Debug_PrepareCompletePlayResources(
		const vector<string>& patternIds,
		const vector<string>& bundleIds,
		uint32_t sourceRevision,
		bool& ready,
		string& status,
		bool wholeRaid = false,
		shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft = {});
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update
	// m_CompletePlayPreparation이 보유한 객체 참조를 해제한다.
	void Debug_ResetCompletePlayPreparation()
	{
		m_CompletePlayPreparation.reset();
	}

	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Prepare_ServerPlay
	// m_bCardMazeGatePreparationPending 조건이 켜진 경우 또는 m_bDebugStartPending 조건이 켜진 경우 또는 NO_ACTIVE_DEBUG_GATE 값이 m_iPendingDebugGate와 다른 경우 true를 반환한다.
	bool_t Is_DebugGatePending() const
	{
		return m_bCardMazeGatePreparationPending || m_bDebugStartPending || NO_ACTIVE_DEBUG_GATE != m_iPendingDebugGate;
	}
	// 소유 객체의 m_strDebugGateStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuSaydonBossTool::Update_PlayPreparation(KoukuSaydonBossTool.cpp)
	const string& Get_DebugGateStatus() const
	{
		return m_strDebugGateStatus;
	}
	/* F1 재생 준비가 보스의 존재 여부를 서버 복제 상태에서 읽는다. */
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AttachWindow
	// m_Replication.Find_ArenaBoss에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CKoukuSaydon> Debug_FindArenaBoss(string_view archetypeId) const
	{
		return m_Replication.Find_ArenaBoss(archetypeId);
	}

	// 로컬 저작 미리보기에서 기준으로 삼는 복제 플레이어 위치는 레벨이 소유한다.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Build_State (outPosition에 instance.position 전달)
	bool_t Try_Get_AuthoringPreviewPlacement(float3_t& outPosition, string& outStatus) const;
	// 대표 호출 위치 · SequencerPreviewWorld.cpp의 SequencerPreview::Begin_KoukuWorldPreview
	bool_t Try_Get_AuthoringForwardPlacement(float3_t& outPosition, string& outStatus) const;
	// 신규 Pattern World만 대상 전장에 배치한다. 기존 저장 Transform이나 플레이어 위치는 변경하지 않는다.
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Resolve_PatternPlacement (gateId에 pattern.strGateId 전달)
	bool_t Try_Get_PatternWorldAppendPlacement(
		string_view gateId, string_view targetBossPlacementId, float3_t& outPosition, string& outStatus) const;

	/* F1 스테이지 선택기는 저작된 배치의 고정 ID만 타입별 서버
	   명령 경로로 보낸다. StageMarkers를 불러오기 전에는
	   허용 목록이 비어 모든 요청을 거절한다. 임의의 목적지를 만들거나
	   로컬 캐릭터를 순간이동시키지 않는다. */
	// 호출 위치 · RaidArenaControls.cpp의 DEVELOPER_ARENA_CONTROLS::Render_ServerState (placementId에 marker.strPlacementId 전달)
	bool_t Request_StageTeleport(uint32_t requestSequence, string_view placementId, string& outStatus);
	// 소유 객체의 m_StageMarkers에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · DEVELOPER_ARENA_CONTROLS::Render_ServerState(RaidArenaControls.cpp)
	const vector<KOUKU_STAGE_MARKER>& Get_StageMarkers() const
	{
		return m_StageMarkers;
	}
	// CMainApp이 최종 카메라를 확정한 뒤 Render.World 전에 한 번 호출한다.
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_WorldPresentation
	void Submit_EntranceTriggerMarkers();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_ScenePresentation
	// player 값을 m_pTargetedCombatPresentationPlayer에 기록한다. 입력 player를 m_Replication.Set_TargetedCombatPresentationPlayer에 전달한다.
	void Set_TargetedCombatPresentationPlayer(CKoukuSaydonPresentationPlayer* player)
	{
		m_pTargetedCombatPresentationPlayer = player;
		m_Replication.Set_TargetedCombatPresentationPlayer(player);
	}
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_StatusEffectText
	// 입력 bosses와 cards를 m_Replication.Collect_KoukuPresentationViews에 전달한다.
	void Collect_KoukuPresentationViews(
		vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses, vector<KOUKU_CARD_PRESENTATION_VIEW>& cards) const
	{
		m_Replication.Collect_KoukuPresentationViews(bosses, cards);
	}
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_MazeMarks
	// 입력 targets를 m_Replication.Collect_KoukuMazeTargets에 전달한다.
	void Collect_KoukuMazeTargets(vector<KOUKU_MAZE_TARGET_VIEW>& targets) const
	{
		m_Replication.Collect_KoukuMazeTargets(targets);
	}
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Refresh_SharedPresentation (shotId에 camera->assetId 전달)
	bool_t Sample_CompositionCamera(
		string_view shotId,
		float seconds,
		const float3_t& offset,
		string_view ownerKey,
		uint32_t durationMs,
		bool_t preview);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Sample_CompositionCamera
	bool_t Is_CompositionCameraEnabled() const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Render
	bool_t Is_CinematicPresentationActive() const;
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	bool_t Is_CinematicInputBlocked() const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Trace_CinematicPresentation
	bool_t Should_HideCinematicPlayers() const;
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	void Sync_CinematicPlayerVisibility();
	// 호출 위치 · CLevel_KoukuSaydonArena::Read_CameraEnvironment
	// Is_LocalMarioLightingActive에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_LocalMarioStageActive() const;
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_WorldPresentation
	void Trace_CinematicPresentation(string_view renderingProfile);
	void Stop_CompositionCamera(bool_t force = false);
	// 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Resolve_OccurrenceWorldPivot (instanceId에 world->strSequenceInstanceId 전달)
	bool_t Try_GetCompositionWorldPivot(
		string_view instanceId,
		float4x4_t& out,
		string_view occurrenceId = {},
		uint32_t emissionIndex = 0u,
		const string& bone = {},
		bool_t boneRotation = false,
		const string& effectTrackId = {}) const;
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview (outActor에 member.actor 전달)
	bool_t Create_CompositionPreviewActor(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, shared_ptr<CKoukuSaydon>& outActor, string& status);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Release_BundlePreviewMembers
	void Release_CompositionPreviewActor(const shared_ptr<CKoukuSaydon>& actor);
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Runtime_AuthoringTargets
	// Make_WorldSequenceTargets에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	CWorldSequencePlayer::TARGET_SET Get_CompositionWorldTargets()
	{
		return Make_WorldSequenceTargets();
	}
	// 저작 도구의 목록은 시퀀스 재생 전에도 배치된 중심점을 읽을 수 있다.
	// 대표 호출 위치 · SequencerPreviewOwnership.cpp의 CDevTool_Manager::Refresh_WorldObjectResources
	bool_t Try_GetWorldSequencePlacementBaseline(
		const WORLD_SEQUENCE_INSTANCE& instance,
		float3_t& outPosition,
		const CWorldSequenceDocument* document = nullptr) const;
	// 소유 객체의 m_pPlayerCommandSink에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuCompletePlayPanel::Prepare_Gate(KoukuCompletePlayPanel.cpp)
	const shared_ptr<IPlayerCommandSink>& Get_PlayerCommandSink() const
	{
		return m_pPlayerCommandSink;
	}
	// m_SequencePlayer의 Get_Document에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
	// 직접 호출 · CDevTool_Manager::Refresh_WorldObjectResources(SequencerPreviewOwnership.cpp)
	const CWorldSequenceDocument& Get_WorldSequenceDocument() const
	{
		return m_SequencePlayer.Get_Document();
	}
	// 쿠크 아레나에서 최근 복제받은 보스 번들 상태를 조회한다.
	const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& Get_KoukuBundleState() const
	{
		return m_Replication.Get_KoukuBundleState();
	}
	// 대표 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Refresh_CombatHUDSubject
	// m_Replication.Get_LastServerTick에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint32_t Get_PresentationServerTick() const
	{
		return m_Replication.Get_LastServerTick();
	}
	// 쿠크 아레나의 현재 레이드 진행 상태를 레벨이 소유한 복제 객체에서 조회한다.
	// 직접 호출 위치 · CLevel_KoukuSaydonArena::Can_InteractGateProgress(Level_KoukuSaydonArena.cpp), CLevel_KoukuSaydonArena::Debug_ActivateGate(Level_KoukuSaydonArena.cpp), CLevel_KoukuSaydonArena::Is_DebugGateApprovedForServerPlay(Level_KoukuSaydonArena.cpp).
	const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& Get_KoukuRaidState() const
	{
		return m_Replication.Get_KoukuRaidState();
	}
	// 쿠크 레이드 요청에 대해 복제 객체가 보유한 서버 응답을 읽는다.
	const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& Get_KoukuRaidReply() const
	{
		return m_Replication.Get_KoukuRaidReply();
	}
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Cancel (requestSequence에 request.iRequestSequence 전달)
	// 쿠크 레이드 명령의 requestSequence를 복제기에 등록해 이후 도착할 서버 응답을 해당 요청과 연결한다.
	void Expect_KoukuRaidReply(uint32_t requestSequence)
	{
		m_Replication.Expect_KoukuRaidReply(requestSequence);
	}
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue
	bool_t Can_StartCompositionWorld(
		const string& instanceId, string& status, const CWorldSequenceDocument* sourceDocument = nullptr) const;
	// 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Resolve_OccurrenceWorldPivot (sequenceId에 world->strSequenceInstanceId 전달)
	bool_t Try_GetOwnedCompositionWorldPivot(
		uint32_t runEpoch,
		const string& memberId,
		const string& sequenceId,
		const string& cueId,
		float4x4_t& out,
		uint32_t emissionIndex = 0u,
		uint32_t patternSequence = 0u,
		const string& bone = {},
		bool_t boneRotation = false,
		const string& effectTrackId = {}) const;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Load_Source
	void Get_WorldObjectValidationTargets(WORLD_SEQUENCE_PLACEMENT_MAP&, WORLD_SEQUENCE_DEPLOY_MAP&) const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Poll_Publish
	bool_t Reload_WorldObjectRuntime(string& status);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Begin_Preview (instanceId에 group->objectId 전달)
	bool_t Debug_BeginWorldObjectPreview(
		const CWorldSequenceDocument&,
		const string& instanceId,
		string& status,
		bool_t previewAtCharacter = true,
		const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement = {});
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Seek
	bool_t Debug_SampleWorldObjectPreview(f32_t clockMs, string& status);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Stop_Preview
	void Debug_StopWorldObjectPreview();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_ColliderPreview
	void Debug_DrawWorldObjectColliderPreview() const;
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render
	void Debug_DrawBingoHammerColliders() const;
	// 소유 객체의 m_CameraShots에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · KoukuPresentation::Camera_ReturnMs(KoukuSaydonPresentationPlayer_Sampling.cpp)
	const vector<KOUKU_CAMERA_SHOT>& Get_PublishedCameraShots() const
	{
		return m_CameraShots;
	}
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Prepare_AdmittedRun
	// Load_CameraShots에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Reload_PublishedCameraShots(string& outStatus)
	{
		return Load_CameraShots(outStatus);
	}
	bool_t Ensure_CameraShotAuthoring(string& outStatus);
	bool_t Reload_CameraShotAuthoring(string& outStatus);
	bool_t Create_CameraShot(string_view name, string& outShotId, string& outStatus);
	bool_t Import_RecoveryCameraShot(
		const string& effectId,
		const string& cameraId,
		const float4x4_t& root,
		float aspect,
		string& outShotId,
		string& outStatus);
	bool_t Update_CameraShot(const KOUKU_CAMERA_SHOT& shot, string& outStatus);
	bool_t Capture_CameraShot(string_view shotId, string& outStatus);
	bool_t Duplicate_CameraShot(string_view sourceShotId, string_view name, string& outShotId, string& outStatus);
	bool_t Discard_UnsavedCameraShot(string_view shotId, string& outStatus);
	bool_t Save_CameraShots(string& outStatus);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Reload_Kouku
	// stagedShots의 값을 출력 참조 outShots로 옮긴다.
	static bool_t Parse_CameraShots(string_view text, vector<KOUKU_CAMERA_SHOT>& outShots, string& outStatus);
	static VALTAN_CINEMATIC_CAMERA_CUE CameraShot_ToCue(const KOUKU_CAMERA_SHOT& shot);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Save
	// text의 값을 출력 참조 outText로 옮긴다.
	static bool_t Stage_PatternCameraTracks(
		string_view baseline,
		const vector<VALTAN_CINEMATIC_CAMERA_CUE>& cues,
		const map<string, string>& names,
		string& outText,
		string& outStatus);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Save
	bool_t Save_CameraShotSource(string_view expectedSource, const string& text, string& outStatus);

	// 직접 호출 · CompositionResourceInventory::Refresh_Presentation(CompositionResourceInventory.cpp)
	// m_bCameraAuthoringLoaded이면 m_AuthoringCameraShots 값을 선택하고 그 밖에는 m_CameraShots 값을 돌려준다.
	const vector<KOUKU_CAMERA_SHOT>& Get_CameraShots() const
	{
		return m_bCameraAuthoringLoaded ? m_AuthoringCameraShots : m_CameraShots;
	}

	/* 종이 다리를 펼칠 때 Deploy 오브젝트의 DESPAWNED
	   해제와 펼치기 시퀀스 시작을 같은 프레임에
	   처리한다. 완성 자세가 먼저 보이는 것을 막고 이미
	   펼친 다리에 다시 요청해도 되감지 않는다. */
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Start_ServerRequestedSequence
	bool_t Request_PaperBridgeUnfold(uint64_t leverPlacementId, string& outStatus);

private:
	// 준비·연출·전투·관문 대기 모두 서버 복제를 먼저 읽는다. READY 송신은 CKoukuRaidPlaybackSession이 준비 결과로 결정한다.
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	bool Update_Replication(f32_t fTimeDelta);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	void Update_FollowCamera(f32_t fTimeDelta);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	void Update_LocalCharacter(const shared_ptr<CCharacter>& localCharacter);
	// 관문·MVP 응답은 항상 소비하고, 투표와 미로 준비는 참가자 역할·화면·대기 요청에 따라 진행한다.
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	void Update_RaidProgress(f32_t fTimeDelta);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_GateCommandResults(f32_t fTimeDelta);
	// 서버 PLAY/STOP과 기믹의 퇴장 처리는 전투 입력이 잠겨도 진행한다. 실행 세대·멤버·패턴이 중지 범위를 정한다.
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_EncounterSequences(f32_t fTimeDelta);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Update_AbortedSequenceOwners(const CWorldSequencePlayer::TARGET_SET& targets);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (epoch에 play.iRunEpoch 전달)
	void Stop_SequenceOwner(
		uint32_t epoch, const string& memberId, uint32_t sequence, const CWorldSequencePlayer::TARGET_SET& targets);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_MadnessGauges
	bool Should_ShowMadnessGauge(
		const shared_ptr<CCharacter>& character,
		const vector<KOUKU_CARD_PRESENTATION_VIEW>& players,
		bool gateEntered,
		bool allowPlayerOnlyEntry) const;
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	void Update_CameraAndAudio(f32_t fTimeDelta);
	// 같은 프레임에 갱신한 카메라와 관문 준비 결과로 Controller의 게임 명령·디버그 배치 권한을 정한다.
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	void Update_Controller();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	void Update_MapPresentation(f32_t fTimeDelta);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	void Update_MadnessGauges(f32_t fTimeDelta, const shared_ptr<CCharacter>& localCharacter);

	bool Prepare_EntryRaidResources(string& status);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_ActivateGate
	bool_t Prepare_CardMazeResources(bool_t& ready, string& status);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_RaidProgress
	void Update_CardMazeGatePreparation();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_EntryRaidResources
	// reason의 값을 출력 참조 status로 옮긴다.
	bool Prepare_CompletePlayResources(
		const vector<string>& patternIds,
		const vector<string>& bundleIds,
		uint32_t sourceRevision,
		bool& ready,
		string& status,
		bool wholeRaid,
		shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft,
		bool reloadWorld);
	// 대표 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Make_WorldSequenceTargets 내부 람다
	// failure의 값을 출력 참조 status로 옮긴다.
	bool_t Try_GetCinematicWorldBossAnchor(
		const string& archetype, const string& bone, CWorldSequencePlayer::PLAYER_ANCHOR& out, string& status) const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize (반환값을 sequenceTargets에 저장)
	CWorldSequencePlayer::TARGET_SET Make_WorldSequenceTargets();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Apply_CutsceneSetVisible(bool_t cutsceneVisible);
	// 컷신 전용 보스는 시퀀스가 끝나면 전장에서 숨긴다.
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateCommandResults
	void Update_CutsceneBossRetire(const CWorldSequencePlayer::TARGET_SET& targets);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences (playbackSpeed에 play.fPlaybackSpeed 전달)
	bool_t Start_ServerRequestedSequence(
		const string& instanceId,
		f32_t playbackSpeed,
		const float3_t& positionOffset,
		const CWorldSequencePlayer::TARGET_SET& targets,
		string& outStatus,
		uint32_t durationMs = 0u,
		const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement = {});
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize
	bool_t Load_StageMarkers(string& outStatus);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize
	static bool_t Parse_CameraShotRows(
		const DATA_JSON_VALUE& root, vector<KOUKU_CAMERA_SHOT>& outShots, string& outStatus);
	bool_t Load_CameraShots(string& outStatus);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CameraAndAudio
	void Update_CameraShots(f32_t fTimeDelta);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CameraAndAudio
	void Update_CompositionCamera(f32_t fTimeDelta);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Stop_CompositionCamera
	bool_t Resolve_CompositionFollowPose(VALTAN_CINEMATIC_CAMERA_POSE& outPose) const;
	/* 아레나와 마리오 공간은 1 km 넘게 떨어져
	   있다. 트리거로 넘어갈 때 이동 경로가 보이지
	   않도록 검은 화면을 표시한다. 이동은 서버가
	   결정하고 화면은 복제된 동작 상태만 읽는다. */
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_MapPresentation
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_TriggerMoveFade(f32_t fTimeDelta);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize
	bool_t Load_EntranceTriggerMarkers();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::~CLevel_KoukuSaydonArena
	void Clear_EntranceTriggerMarkers();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_MapPresentation
	void Update_EntranceTriggerMarkerClocks(f32_t deltaSeconds);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Retire_EntranceTriggerMarker(const string& sequenceInstanceId);
	/* 복제 스냅샷에서 플레이어의 상태를 읽어 머리 위 글자로
	   표현한다. 상태 적용 여부는 서버가 결정한다. */
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	void Update_StatusEffectText(f32_t fTimeDelta);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Update_CardMazePresentation(bool localMaze, bool hasMazeRole);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_EntranceTriggerMarkers
	void Submit_JokerTargetMarker();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::~CLevel_KoukuSaydonArena
	void Clear_JokerTargetMarker();
	CKoukuSaydonPresentationPlayer* m_pTargetedCombatPresentationPlayer = nullptr;
	// 조커 표식이 속한 보스·대상 엔티티와 패턴 순번을 함께 보관해 다른 대상이나 패턴의 표식과 구별한다.
	struct JOKER_TARGET_MARKER final
	{
		LostArk::Shared::NET_ENTITY_ID bossId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		LostArk::Shared::NET_ENTITY_ID targetId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		uint32_t patternSequence = 0u;
		bool_t failed = false;
		EFFECT_WORLD_ROOT_HANDLE handle;
	} m_JokerTargetMarker;
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Update_MarioBallBouncePresentation(f32_t fTimeDelta);
	// 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Update_MarioBallBouncePresentation
	void Update_MarioLayoutPresentation();
	/* 현재 배치에서 서버가 공을 터뜨려 슬롯 비트가 새로 설정되면
	   시퀀스 플레이어가 해당 공을 숨기고 원본 파열 연출을 한 번
	   실행한다. 저주 비트가 새로 설정되면 중앙 안내를 예약한다. */
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Update_MarioBallPresentation(f32_t timeDelta);
	// 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Update_MarioBallPresentation
	void Update_MarioCombatPresentation();
	bool_t m_bMarioStageObserved = false;
	string m_strMarioLayoutInstance;
	bool_t m_bMarioLayoutFailed = false;
	bool_t m_bMarioLayoutStarted = false;
	uint32_t m_iMarioBallBounceSnapshotTick = 0u;
	f32_t m_fMarioBallBounceSnapshotSeconds = 0.f;
	bool_t m_bMarioBallBounceRunning = false;
	bool_t m_bMarioBallBounceFailed = false;
	uint32_t m_iMarioDamageTick = 0u;
	bool_t m_bMarioCombatWasActive = false;
	bool_t m_bMarioWasKnockedDown = false;
	string m_strMarioBallLayoutInstance;
	uint16_t m_iMarioPoppedBallsSeen = 0u;
	uint8_t m_iMarioCurseSeen = 0u;
	uint8_t m_iMarioCurseNoticeQueue = 0u;
	int32_t m_iMarioCurseNoticeColor = -1;
	f32_t m_fMarioCurseNoticeSeconds = 0.f;
	static constexpr f32_t MARIO_PROGRESS_HOLD_SECONDS = 1.f;
	static constexpr f32_t MARIO_PROGRESS_FADE_SECONDS = .4f;
	uint8_t m_iMarioProgressColor = 0u;
	uint8_t m_iMarioProgressCount = 0u;
	f32_t m_fMarioProgressNoticeSeconds = 0.f;
	// 마리오 폭탄 발사 표시는 게시 문서의 월드 좌표와 기존 오브젝트 플레이어를 사용하는 표현 전용 기능이다.
	// Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Ready_MarioBombPresentation에서 지역 선언에 쓰는 형식이다.
	// 반복 생성하는 폭탄의 슬롯·생성 시각·이미 중단한 발생을 함께 추적한다. 다음 폭탄이 같은 슬롯을 재사용해도 이전 접촉
	// 통보와 구분한다.
	struct MARIO_BOMB_EMITTER
	{
		uint8_t stage = 0u;
		uint32_t seed = 1u, phaseMs = 0u, durationMs = 0u;
		// 폭탄 슬롯 이름과 아래 두 출생 시각 배열은 같은 인덱스를 쓴다. 한 슬롯을 재활용해도 이전 폭탄의 중지 이력을 새
		// 폭탄과 혼동하지 않는다.
		vector<string> slots;
		vector<int64_t> births;
		vector<int64_t> stoppedBirths;
		float3_t start{}, finish{};
		bool_t failed = false;
	};
	// 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Update_MarioBombPresentation
	bool_t Ready_MarioBombPresentation(string& status);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Update_MarioBombPresentation(uint8_t stage, uint32_t previousObservedTick, double clockMs);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	bool_t Queue_MarioBombContactStop(const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& stopped);
	// 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Update_MarioBombPresentation
	void Consume_MarioBombContactStops(double clockMs);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_RaidProgress
	void Update_DeadScene(f32_t fTimeDelta, bool_t isDead);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CameraShots (반환값을 shot에 저장)
	const KOUKU_CAMERA_SHOT* Find_ActiveCameraShot(const float3_t& vPosition) const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Load_CameraShots
	void Release_CameraShot();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize
	HRESULT Ready_Layer_Camera(const wstring_t& strLayerTag);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_DeadScene
	bool_t Bind_CameraToLocalCharacter();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_FollowCamera
	void Update_SourceFollowCamera(f32_t timeDelta, bool_t immediate = false);
	/* 광각 컷신에서 다른 무대가 보이지 않도록 카메라
	   주변과 주시 방향의 무대만 표시한다. 로컬 플레이어는
	   다른 무대에 서 있을 수 있으므로 거리 판정의
	   기준에서 제외한다. 별도 플래그로 표시를 제한해 시퀀스와
	   게임플레이의 가시성을 보존하며 컷신이 끝나면
	   제한을 해제한다. */
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize
	void Build_CinematicStageAreas();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CameraAndAudio
	void Update_CinematicSurroundings();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CinematicSurroundings
	void Apply_CinematicSurroundings(const vector<uint8_t>& keptAreas);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CinematicSurroundings
	void Restore_CinematicSurroundings();
	vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY> m_PendingMarioBombContactStops;
	uint32_t m_iMarioBombStageStartTick = 0u;
	unique_ptr<CWorldSequencePlayer> m_pMarioBombPlayer;
	vector<MARIO_BOMB_EMITTER> m_MarioBombEmitters;
	uint8_t m_iMarioBombStage = 0u;
	double m_fMarioBombStageStartMs = 0.;
	uint32_t m_iMarioBombSnapshotTick = 0u;
	f32_t m_fMarioBombSnapshotSeconds = 0.f;
	bool_t m_bMarioBombLoadAttempted = false;
	uint32_t m_iCardMazeLastSnapshotTick = 0u;
	f32_t m_fCardMazeSnapshotSeconds = 0.f;
	bool m_bCardMazeMarchPlaying = false;
	/* 서버의 광대 상자가 사라졌음을 확인하거나 미로 역할이 배정되기 전까지
	   망원경 Deploy를 숨긴다. 상자의 생존 플래그로 HUD 안내도 선택한다. */
	vector<KOUKU_MAZE_TARGET_VIEW> m_CardMazeTargetScratch;
	bool m_bCardMazeClownBoxAlive = false;
	bool m_bCardMazeClownBoxDefeated = false;
	bool m_bCardMazeTelescopeShown = false;

#ifdef _DEBUG
	/* 아레나 쪽의 세 _go 박스는 마리오 구간의 유일한
	   입구이며 크기 2×1×2 m의 빈 공간이다.
	   위치를 확인할 수 있도록 맵 편집기·베른이 쓰는 박스
	   표시 경로로 저작 문서를 그린다. 게임플레이 상태는
	   소유하지 않는다. */
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize (areaId에 pEntry->pMapAreaId 전달)
	bool_t Ready_DebugStageEntryTriggers(const string& areaId);
#endif

private:
	CMapAssetManager m_MapAssetManager;
#ifdef _DEBUG
	bool_t m_bMapAuthoringActive = false;
#endif
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Reload_MapLights
	void Debug_InvalidateCompositionMapLights();
	/* 저작 Deploy 목록에는 종이 레버와 종이 다리가
	   각각 두 개 있다. 레버를 당길 때까지 다리는
	   DESPAWNED이므로 첫 렌더 전에 숨겨 이미 펼쳐진 모습이
	   먼저 보이지 않게 한다. */
	CDeployPropRuntime m_DeployRuntime;
	MAP_LIGHT_COMPARISON m_eMapLightComparison = MAP_LIGHT_COMPARISON::CURRENT;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightComparisonSource;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightComparisonGate;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightComparisonPopup;
	size_t m_iMapLightComparisonGate = 0u;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightPresentation;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightAuthoringOverride;
	shared_ptr<CMapLightPresentationRuntime> m_pCompositionMapLightPreview;
	optional<CMapLightDocument> m_CompositionMapLightSource;
	bool_t m_bCompositionMapLightPreviewActive = false;
	string m_strCompositionWorldPreviewFailurePattern;
	string m_strCompositionWorldPreviewFailure;
	CWorldSequencePlayer m_SequencePlayer;
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_CompletePlayResources에서 지역 선언에 쓰는 형식이다.
	// 완주 시작 전 선택한 패턴·묶음에 필요한 자원과 준비 진행 위치를 여러 프레임에 걸쳐 보관한다. 필요한 복제 예약을
	// 끝낸 뒤에 서버 재생을 신청한다.
	struct COMPLETE_PLAY_PREPARATION final
	{
		vector<string> selectedPatterns, selectedBundles;
		KOUKU_SAYDON_PLAY_RESOURCES resources;
		shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft;
		uint32_t sourceRevision = 0u;
		bool wholeRaid = false;
		uint64_t v1Revision = 0u, v2Generation = 0u, worldRevision = 0u;
		// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_CompletePlayResources에서 참조하는 자료형이다.
		struct WORLD_CLONE_RESERVATION final
		{
			string instanceId;
			uint32_t copies = 0u;
		};
		// 완주 준비에 필요한 월드 복제 예약을 순서대로 보관한다. 프레임 예산 안에서 일부만 준비한 뒤 다음 프레임에
		// worldCloneIndex부터 이어갈 수 있다.
		vector<WORLD_CLONE_RESERVATION> worldCloneReservations;
		vector<string> worldSubsetIds;
		size_t worldCloneCount = 0u;
		size_t actorIndex = 0u, v2Index = 0u, worldIndex = 0u;
		size_t worldCloneIndex = 0u, worldSubsetIndex = 0u;
	};
	optional<COMPLETE_PLAY_PREPARATION> m_CompletePlayPreparation;
	// Level 문서/Effect epoch에만 유효한 준비 상태다. 숨긴 clone은 m_SequencePlayer가
	// 소유하고 매 행진 Stop 후 같은 pool로 돌려받는다. Server gameplay 상태는 없다.
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_CardMazeResources에서 지역 선언에 쓰는 형식이다.
	struct CARD_MAZE_PREPARATION final
	{
		uint64_t v1Revision = 0u, v2Generation = 0u, worldRevision = 0u;
		vector<string> v1, instances;
		vector<pair<string, string>> v2;
		vector<pair<string, uint32_t>> clones;
		size_t v2Index = 0u, instanceIndex = 0u, cloneIndex = 0u;
		bool_t ready = false;
	};
	optional<CARD_MAZE_PREPARATION> m_CardMazePreparation;
	bool_t m_bCardMazeGatePreparationPending = false, m_bCardMazeGatePreservePlayerPosition = false;
	uint64_t m_iCardMazePreparationWorldGeneration = 0u;

	bool_t m_bWorldObjectReloadPending = false;
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue에서 지역 선언에 쓰는 형식이다.
	// 서버가 승인한 회차·패턴 순서·멤버와 월드 발생의 재생기를 연결한다. 같은 시퀀스를 다시 실행해도 이전 회차의 정지나
	// 피벗 조회가 새 객체에 닿지 않게 한다.
	struct OWNED_WORLD_CUE final
	{
		uint32_t runEpoch = 0, patternSequence = 0, startTick = 0, durationMs = 0;
		string memberId, cueId, occurrenceId, sequenceId;
		float clockMs = 0.f;
		bool untilDestroyed = false;
		LostArk::Shared::NET_ENTITY_ID combatBodyNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		WORLD_EMISSION_ANCHOR emissionAnchor;
		shared_ptr<CWorldSequencePlayer> player;
	};
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (epoch에 play.iRunEpoch 전달)
	bool Try_AdmitWorldCueEpoch(uint32_t epoch, const CWorldSequencePlayer::TARGET_SET& targets);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Try_AdmitWorldCueEpoch
	void Stop_OwnedWorldCues(const CWorldSequencePlayer::TARGET_SET& targets);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Consume_OwnedWorldCue(
		const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play, const CWorldSequencePlayer::TARGET_SET& targets);
	WORLD_EMISSION_RESOLVER m_WorldEmissionResolver;
	// 아직 소유자를 연결하지 못한 서버 재생 메시지를 도착한 목록에 둔다. 갱신에서 목록을 넘겨 처리하므로 현재 처리 중
	// 새로 들어온 요청과 구별된다.
	vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY> m_PendingOwnedWorldCues;
	// 월드 큐의 키로 활성 재생기를 찾고 각 행의 실행 회차와 패턴 순번을 다시 확인한다. 레벨 정리 때는 남은 행을 모두
	// 순회해 재생을 중지한다.
	map<string, OWNED_WORLD_CUE> m_OwnedWorldCues;
	set<string> m_StoppedWorldOwners;
	set<string> m_ConsumedWorldCueIds;
	uint32_t m_iLatestWorldRunEpoch = 0u;
	unique_ptr<CWorldSequencePlayer> m_pWorldObjectPreview;
	vector<string> m_WorldObjectPreviewInstances;
	// Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_BeginWorldObjectPreview에서 참조하는 자료형이다.
	struct WORLD_OBJECT_PREVIEW_SCREEN_EFFECT final
	{
		uint32_t handle = 0u;
		f32_t startDelayMs = 0.f, playbackSpeed = 1.f, durationMs = 0.f;
	};
	vector<WORLD_OBJECT_PREVIEW_SCREEN_EFFECT> m_WorldObjectPreviewScreenEffects;
	string m_strWorldObjectPreviewNotice;
	// Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_BeginWorldObjectPreview에서 지역 선언에 쓰는 형식이다.
	// 한 관문 객체 미리보기가 점유한 시퀀스와 배치의 원래 표시값을 함께 보관한다. 중단·재개 때 해당 관문의 상태만
	// 복원한다.
	struct GATE_OBJECT_PRESENTATION final
	{
		size_t gateIndex = NO_ACTIVE_DEBUG_GATE;
		unique_ptr<CWorldSequencePlayer> player;
		// 관문 시퀀스 ID와 정지한 시각을 쌍으로 저장해 미리보기 복원 때 각 인스턴스를 원래 위치부터 재개한다.
		vector<pair<string, f32_t>> instances;
		// CLevel_KoukuSaydonArena::GATE_OBJECT_PRESENTATION가 visibility의 원소로 보관한다. 한 원소에는 placementId, previous 값이 함께 들어간다.
		struct VISIBILITY final
		{
			uint64_t placementId;
			bool_t previous, applied;
		};
		// 관문 연출이 바꾸기 전 배치 표시값을 행별로 보관한다. 해제 시 조작했던 배치만 순회해 원래 보임·숨김을 되돌린다.
		vector<VISIBILITY> visibility;
		optional<DEPLOY_PROP_STATE> previousLegacyBook;
		bool_t suspended = true;
		bool_t serverRaidPrepared = false;
	};
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_ActivateGate
	bool_t Debug_PrepareGateObjects(size_t gateIndex, string& status);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Commit_GatePresentation
	bool_t Debug_CommitGateObjects(size_t gateIndex, string& status);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_ActivateGate
	void Debug_CancelGateObjects();
	// 대표 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_UpdateGateObjects
	void Debug_StopGateObjects();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Debug_UpdateGateObjects(f32_t delta);
	// 대표 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_CommitGateObjects
	bool_t Debug_StartGateObjectPresentation(GATE_OBJECT_PRESENTATION& state, string& status);
	// 대표 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_StopGateObjects
	bool_t Debug_ReleaseGateObjectPresentation(GATE_OBJECT_PRESENTATION& state, string& status);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_StopCompositionWorldPreview
	bool_t Debug_SetGateObjectsSuspended(bool_t suspended, string& status);
	unique_ptr<GATE_OBJECT_PRESENTATION> m_pPendingGateObjects;
	unique_ptr<GATE_OBJECT_PRESENTATION> m_pGateObjects;
	// 1관문의 기존 소유자를 빌려 같은 월드 재생 경로를 사용한다.
	GATE_OBJECT_PRESENTATION* m_pServerRaidCinematicBorrowedGateObjects = nullptr;
	GATE_OBJECT_PRESENTATION* m_pWorldObjectPreviewBorrowedGateObjects = nullptr;
	bool_t m_bCompositionWorldPreviewBorrowsGateObjects = false;
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_BeginCompositionWorldPreview에서 참조하는 자료형이다.
	struct COMPOSITION_WORLD_PREVIEW_PLAYBACK final
	{
		COMPOSITION_WORLD_PREVIEW_CUE cue;
		unique_ptr<CWorldSequencePlayer> player;
	};
	// 월드 미리보기 큐를 발생 ID로 찾는다. 같은 시퀀스를 두 번 배치해도 특정 박스의 재생기·피벗만 접근할 수 있다.
	map<string, COMPOSITION_WORLD_PREVIEW_PLAYBACK> m_CompositionWorldPreviewCues;
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_BeginCompositionWorldPreview에서 참조하는 자료형이다.
	struct COMPOSITION_WORLD_PREVIEW_DEPLOY_STATE final
	{
		uint64_t placementId = 0u;
		DEPLOY_PROP_STATE previousState = DEPLOY_PROP_STATE::INTACT;
		DEPLOY_PROP_STATE appliedState = DEPLOY_PROP_STATE::INTACT;
	};
	// 미리보기 동안 바인딩된 Deploy 상태와 교체된 책, 아레나의 독점 표시 상태를 빌려 쓴다.
	vector<COMPOSITION_WORLD_PREVIEW_DEPLOY_STATE> m_CompositionWorldPreviewDeployStates;
	vector<pair<uint64_t, bool_t>> m_CompositionWorldPreviewArenaVisibility;
	string m_strCompositionWorldPreviewPattern;
	bool_t m_bCompositionWorldPreviewClockBound = false;
	bool_t m_bCompositionWorldPreviewStandingArenaVisible = false;
	bool_t m_bCutsceneBossVisible = false;
	bool_t m_bCutsceneSetVisible = false;
	unordered_set<uint64_t> m_RaisedPaperBridges;
	shared_ptr<CCamera_Free> m_pCamera;
	weak_ptr<CCharacter> m_pCameraTarget;
	ARENA_CAMERA_PROFILE m_FollowCameraProfile = CArenaCameraProfile::Default(ARENA_CAMERA_MAP::KOUKU_SAYDON);
	ARENA_CAMERA_PROFILE m_EffectiveFollowCameraProfile = m_FollowCameraProfile;
	bool_t m_bSourceCameraInitialized = false;
	bool_t m_bInsideSourceCameraEntrance = false;
	float3_t m_vSourceCameraPreviousPlayer{};
	f32_t m_fSourceCameraBlendFromDistance = 16.f;
	f32_t m_fSourceCameraBlendElapsed = 3.f;
	string m_strFollowCameraProfileStatus;
	CClientReplication m_Replication;
	shared_ptr<IPlayerCommandSink> m_pPlayerCommandSink;
	shared_ptr<IWorldEntityCommandSink> m_pWorldEntityCommandSink;
	CPlayerController m_PlayerController;
	/* 베른·발탄과 같은 머리 위 이름과 HP 게이지를 사용한다. 이 방도 서버가 닉네임을 복제한다. */
	CWorldPlayerNameplateView m_PlayerNameplateView;
	CWorldPlayerChatBubbleView m_ChatBubbleView;
	CPartyInteractionView m_PartyTransferNotice;
	vector<REPLICATED_PLAYER_VIEW> m_NameplatePlayers;
	vector<KOUKU_STAGE_MARKER> m_StageMarkers;
	unordered_set<string> m_StageMarkerPlacementIds;
	// 자동 샷 선택은 현재 장면의 여러 후보를 순회하며 관객·범위·우선순위를 비교한다. 리소스의 ID는 보관하되 현재 카메라
	// 판정을 단순 인덱스로 고정하지 않는다.
	vector<KOUKU_CAMERA_SHOT> m_CameraShots;
	vector<KOUKU_CAMERA_SHOT> m_AuthoringCameraShots;
	string m_strCameraAuthoringBaseline;
	set<string> m_DirtyCameraShotIds;
	bool_t m_bCameraAuthoringLoaded = false;
	// 처음 로드에 실패하면 저작 도구의 Reload 명령에서만 다시 시도한다.
	bool_t m_bCameraAuthoringLoadAttempted = false;
	string m_strCameraAuthoringLoadFailure;
	// 합성 카메라의 소유자와 샷 ID, 취소·종료된 소유자 키를 기록한다. 끝난 샷의 잔여 처리가 끝날 때까지 카메라 소유권을 조정하는 데 쓴다.
	struct COMPOSITION_CAMERA_TRANSITION final
	{
		string ownerKey;
		string shotId;
		bool_t cinematicTrack = false;
		string cancelledOwnerKey;
		string finishedOwnerKey; // 종료한 행의 잔여 처리가 끝날 때까지 Area 카메라가 소유권을 다시 가져가지 않게 한다.
		VALTAN_CINEMATIC_CAMERA_POSE fromPose;
		VALTAN_CINEMATIC_CAMERA_POSE entryPose;
		f32_t lastSeconds = -1.f;
		VALTAN_CINEMATIC_CAMERA_POSE appliedPose;
		VALTAN_CINEMATIC_CAMERA_EASING easing = VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
		uint32_t blendOutMs = 0u;
		f32_t returnSeconds = 0.f;
		bool_t returning = false;
		bool_t followAtStart = true;
	} m_CompositionCamera;
	string m_strActiveCameraShotId;
	string m_strCinematicDiagnosticKey;
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Build_CinematicStageAreas에서 지역 선언에 쓰는 형식이다.
	struct CINEMATIC_STAGE_AREA final
	{
		f32_t fMinX = 0.f;
		f32_t fMaxX = 0.f;
		f32_t fMinZ = 0.f;
		f32_t fMaxZ = 0.f;
	};
	vector<CINEMATIC_STAGE_AREA> m_CinematicStageAreas;
	// 배치 ID로 어느 컷신 영역 소속인지 찾는 색인이다. 가시성을 갱신할 때 맵 배치 순회는 원본 목록이 맡고 이 표는
	// 해당 배치의 영역만 돌려준다.
	unordered_map<uint64_t, uint32_t> m_CinematicAreaOfPlacement;
	vector<uint8_t> m_CinematicKeptAreas;
	vector<uint8_t> m_CinematicKeptScratch;
	bool_t m_bCinematicSurroundingsApplied = false;
	size_t m_iCinematicSuppressedCount = 0u;
	uint64_t m_iCinematicOwnedSignature = 0u;
	/* 직전 프레임에 실제 적용한 자세다. 카메라 진입·교체·해제 모두
	   플레이어가 마지막으로 본 이 자세에서 전환을 시작한다. */
	float3_t m_vCameraEyeApplied = {};
	float3_t m_vCameraLookApplied = {};
	f32_t m_fCameraFovApplied = 60.f;
	float3_t m_vCameraEyeFrom = {};
	float3_t m_vCameraLookFrom = {};
	f32_t m_fCameraFovFrom = 60.f;
	float3_t m_vCameraEyeTo = {};
	float3_t m_vCameraLookTo = {};
	f32_t m_fCameraFovTo = 60.f;
	f32_t m_fCameraBlendSeconds = 0.f;
	f32_t m_fCameraBlendElapsed = 0.f;
	bool_t m_bCameraShotHeld = false;
	string m_strCameraShotStatus;
	/* 현재 화면에 표시 중인 관문이다. 서버 레이드가 끝나 보스가 사라져도
	   장면은 남을 수 있다. 디버그 관문 요청 승인은 별도로 추적한다. */
	size_t m_iActiveDebugGate = NO_ACTIVE_DEBUG_GATE;
	string m_strGatePresentationProfileId;
	size_t m_iGateLightingIndex = NO_ACTIVE_DEBUG_GATE;
	shared_ptr<CMapLightPresentationRuntime> m_pGateMapLightPresentation;
	uint32_t m_iServerRaidGatePresentationEpoch = 0u;
	optional<CMapLightDocument> m_GateMapLightSource;
	shared_ptr<CMapLightPresentationRuntime> m_pPendingGateMapLights;
	optional<CMapLightDocument> m_PendingGateMapLightSource;
	// Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Begin_ServerRaidCinematicPresentation에서 참조하는 자료형이다.
	struct SERVER_RAID_ENVIRONMENT_BASELINE final
	{
		size_t gateLightingIndex = NO_ACTIVE_DEBUG_GATE;
		string profileId;
		shared_ptr<CMapLightPresentationRuntime> lights;
		optional<CMapLightDocument> source;
	};
	optional<SERVER_RAID_ENVIRONMENT_BASELINE> m_ServerRaidEnvironmentBaseline;
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Begin_ServerEncoreView에서 지역 선언에 쓰는 형식이다.
	struct SERVER_ENCORE_VIEW final
	{
		uint32_t runEpoch = 0u, startTick = 0u;
		VALTAN_CINEMATIC_CAMERA_POSE heldPose;
		VALTAN_CINEMATIC_CAMERA_CUE authoredTrack;
		uint32_t blendOutMs = 0u;
		VALTAN_CINEMATIC_CAMERA_EASING easing = VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
	};
	// 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Begin_ServerRaidCinematicPresentation
	bool_t Begin_ServerEncoreView(string& status);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Begin_ServerEncoreView
	bool_t Acquire_ServerEncoreView(string& status);
	optional<SERVER_ENCORE_VIEW> m_ServerEncoreView;

	bool_t m_bSequenceCombatPending = false;
	bool_t m_bSequenceCombatFadeHeld = false;
	string m_strDebugGateStatus = "Choose a gate. The Server raises its bosses and moves only your player.";
	/* F1 아레나 패널에 표시할 관문 명령 순번과 누적 서버
	   응답이다. 현재 세션 동안만 보관한다. */
	bool m_bDebugGazeView = false;
	float m_fDebugGazeHalfAngle = 45.f;
	float m_fDebugGazeDistance = 30.f;
	// 디버그 관문 승인에 월드 세대와 레이드 epoch를 함께 기록해 대기 중인 승인과 적용할 승인의 범위를 식별한다.
	struct DEBUG_GATE_APPROVAL_SCOPE
	{
		uint64_t iWorldGeneration = 0u;
		uint32_t iRaidEpoch = 0u;
	};
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_RaidProgress
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_RaidClear(f32_t fTimeDelta);
	/* 서버 결과로 시상 화면을 연다. bReplayLast면 이미 표시한 결과도 사용한다.
	   받은 결과가 전혀 없을 때의 예시 화면은 Debug 빌드에만 표시한다. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_RaidClear
	void Show_MvpResult(bool_t bReplayLast);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress
	void Update_Gate3EntryAura();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_EntranceTriggerMarkers
	void Submit_Gate3Auras();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_Gate3Auras
	void Clear_Gate3Auras();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_RaidBgm
	bool_t Try_GetReplicatedLocalPlayerPosition(float3_t& outPosition) const;
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_RaidBgm
	void Start_RaidBgm(const wchar_t* assetId);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_RaidBgm
	void Stop_RaidBgm();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CameraAndAudio
	void Update_RaidBgm();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_RaidProgress
	void Update_GateProgress(f32_t fTimeDelta);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress
	void Apply_GateProgressState(const LostArk::Shared::S2C_GATE_PROGRESS_STATE& State);
	/* 두 서버 관문 진입 경로는 오브젝트와 조명 적용을 공유한다. 레이드 표현이 진행
	   중이면 해당 연출 시계가 지정한 지점에 도달한 뒤 소유권을 바꾼다. */
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Apply_GateProgressState
	void Apply_ServerGate(size_t gateIndex);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Commit_GatePresentation
	bool_t Prepare_GatePresentation(size_t gateIndex, string& status);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Apply_ServerGate
	bool_t Commit_GatePresentation(size_t gateIndex, string& status);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Apply_ServerGate
	bool_t Is_ServerRaidActive() const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Is_LocalRaidLeader
	bool_t Is_LocalGateParticipant() const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress (반환값을 canInteract에 저장)
	bool_t Can_InteractGateProgress() const;
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress
	bool_t Is_LocalRaidLeader() const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress
	bool_t Is_GateVotePromptOpen() const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress
	static CRaidGateProgressView::PROMPT Gate_VotePrompt(LostArk::Shared::GATE_PROGRESS_KIND eKind);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress (iNetEntityId에 m_GateProgress.iProposerNetEntityId 전달)
	wstring_t Find_PlayerNickname(LostArk::Shared::NET_ENTITY_ID iNetEntityId) const;
	/* 시상 제목의 관문 번호는 1부터 시작한다. 디버그 관문 인덱스는 0부터
	   시작하며 NO_ACTIVE_DEBUG_GATE이면 1관문으로 표시한다. */
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Show_MvpResult
	int32_t Current_GateNumber() const;
	DEBUG_GATE_APPROVAL_SCOPE m_PendingDebugGateApproval, m_DebugGateApproval;
	uint32_t m_iNextDebugGateRequestSequence = 1u;
	size_t m_iPendingDebugGate = NO_ACTIVE_DEBUG_GATE;
	// 디버그 관문 배치 요청마다 배치 ID와 요청 토큰을 짝지어 둔다. 응답에서 둘 다 맞는 행만 지워 같은 배치의 늦은
	// 응답으로 새 요청이 완료되지 않게 한다.
	map<string, uint64_t> m_DebugGatePendingPlacements;
	bool_t m_bDebugGateFailed = false;
	bool_t m_bDebugGatePreservesPlayerPosition = false;
	bool_t m_bDebugStartPending = false;
	bool_t m_bDebugStartSucceeded = false;
	f32_t m_fDebugGatePendingSeconds = 0.f;
	/* F1 상태 글자 미리보기에서 이미 표시로 변환한 마지막 요청 순번이다. */
	uint32_t m_iStatusEffectTextPreviewSerial = 0u;
	/* 검은색 전체 화면 슬롯 하나의 알파만 조절한다. 활성
	   직후 첫 프레임에 번쩍이지 않도록 처음에는 숨긴다. */
	unique_ptr<CUILayoutRuntime> m_pTriggerMoveFadeView;
	unique_ptr<CUILayoutRuntime> m_pDeadSceneView;
	bool_t m_bDeadSceneWasActive = false;
	/* 로컬 캐릭터 아래의 광기 게이지다. CCombatHUDViewModel의
	   쿠크세이튼 기믹 상태만 읽으며 유효하지 않으면 숨긴다. */
	unique_ptr<CKoukuMadnessGaugeView> m_pMadnessGaugeView;
	/* 최대 4인인 방의 다른 플레이어에게도 같은 게이지를 표시한다. 월드
	   스냅샷의 플레이어별 광기 값을 사용한다. */
	array<unique_ptr<CKoukuMadnessGaugeView>, 3> m_OtherMadnessGaugeViews;
	/* 현재는 서버 FEAR 상태를 머리 위 글자로 표시한다. Update는
	   복제로 새로 확인한 FEAR마다 한 번 등록하고 Render는 표시 시간이
	   남은 글자를 그린다. 판정은 서버가 소유한다. */
	CStatusEffectTextView m_StatusEffectTextView;
	/* 레이드 클리어 MVP 시상 화면이다. 이 미리보기 경로는 F1
	   Developer Tools가 연다. */
	unique_ptr<CMvpResultView> m_pMvpResultView;
	/* 쿠크세이튼 클리어 연출은 Set의 각 레이어 위치·크기·색이
	   매 프레임 바뀌므로 고유 키프레임 문서를 재생한다.
	   발탄은 고정 영역 문서를 사용한다. */
	unique_ptr<CUILayoutRuntime> m_pRaidClearView;
	/* 클리어 연출을 시작하기 전에는 경과 시간이 음수다. */
	f32_t m_fRaidClearElapsedSeconds = -1.f;
	bool_t m_bRaidClearShowMvp = true;
	uint8_t m_iPendingRaidMvpGate = 0u;
	/* 군단장 레이드 클리어 비트, 투표와 관문 전환은 서버의
	   S2C_GATE_PROGRESS_STATE가 확정한다. 레벨은
	   진행 패널과 클리어 표시를 띄우고 시상 뒤 진행·투표를 안내하며
	   서버가 연 관문의 표현을 적용한다. */
	CRaidGateProgressView m_GateProgressView;
	/* 플레이어가 접근한 상호작용 트리거 박스 위에 원본 G 키 표시를 띄운다. */
	CInteractKeyPromptView m_InteractKeyPrompt;
	LostArk::Shared::S2C_GATE_PROGRESS_STATE m_GateProgress{};
	bool_t m_bGateProgressKnown = false;
	bool_t m_bGateVoteAnswered = false;
	bool_t m_bMvpWasVisible = false;
	/* 서버가 마지막으로 보낸 시상 결과(S2C_RAID_MVP_RESULT)다. 클리어 시상
	   화면에서 처음 표시할 때까지 새 결과로 취급하고 이후에도 디버그 재생을 위해 보관한다. */
	LostArk::Shared::S2C_RAID_MVP_RESULT m_RaidMvpResult{};
	bool_t m_bHasRaidMvpResult = false;
	bool_t m_bRaidMvpResultFresh = false;
	/* 시상 화면을 열 때 서버 결과의 플레이어를 각 패널에 연결한다. 0은
	   MVP, 1..3은 나머지 열이다. */
	weak_ptr<CCharacter> m_MvpStageCharacters[4];
	uint32_t m_iNextGateRequestSequence = 1u;
	array<EFFECT_WORLD_ROOT_HANDLE, 2> m_Gate3AuraHandles{};
	array<string, 2> m_Gate3AuraAttempted{};
	string m_strGate3AuraFailure;
	uint32_t m_iGate3AuraStartTick = 0u;
	uint32_t m_iGate3AuraRunEpoch = 0u;
	bool_t m_bGate3AuraOccupied = false;
	vector<LostArk::Shared::NET_ENTITY_ID> m_Gate3AuraParticipants;
	f32_t m_fGate3AuraSecondsLeft = 10.f;
	// 재생이 시작될 때 한 번 시도한다. 미디어가 없어도 매 프레임 다시 불러오지 않는다.
	bool_t m_bRaidBgmInitialized = false;
	wstring m_strRaidBgmWanted;
	bool_t m_bLocalSequencePlaybackActive = false;
	bool_t m_bRaidBgmStarted = false;
	uint32_t m_iReadyTerraceObservedRunEpoch = 0u;
	LostArk::Shared::KOUKUSAYDON_RAID_PHASE m_eReadyTerraceObservedPhase =
		LostArk::Shared::KOUKUSAYDON_RAID_PHASE::INACTIVE;
	f32_t m_fTriggerMoveFadeAlpha = 0.f;
	/* 짧은 도약과 무대 전환이 TRIGGER_MOVE를 공유한다.
	   캐릭터 이동 속도가 일반 도약으로 가능한 범위를 넘었을
	   때만 화면 전환을 준비한다. */
	float3_t m_vTriggerMoveFadeLastPosition = {};
	bool_t m_bTriggerMoveFadeHasLastPosition = false;
	bool_t m_bTriggerMoveFadeArmed = false;
	// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Load_EntranceTriggerMarkers에서 지역 선언에 쓰는 형식이다.
	struct ENTRANCE_TRIGGER_MARKER final
	{
		string placementId;
		string sequenceInstanceId;
		EFFECT_WORLD_ROOT_HANDLE handle;
		float4x4_t rootWorld{};
		f32_t seconds = 0.f;
		bool_t started = false;
		bool_t clockStarted = false;
		bool_t active = false;
		bool_t retired = false;
	};
	vector<ENTRANCE_TRIGGER_MARKER> m_EntranceTriggerMarkers;

#ifdef _DEBUG
	vector<shared_ptr<CTrigger_Box>> m_DebugStageEntryTriggers;
#endif

	static CLevel_KoukuSaydonArena* s_pActiveInstance;

public:
	/* F1 Developer Tools의 시상 미리보기 진입점이다. */
	/* 원본 순서에 맞춰 던전 클리어 화면을 재생하고 끝나면
	   시상 화면으로 넘긴다. */
	/* 던전 클리어 화면 시작과 일회성 소리를 한곳에서 실행한다. 발탄의
	CLevel_ValtanArena::Trigger_RaidClear처럼 제품
	경로에서도 같은 진입점을 사용해 소리를 빠뜨리지 않게 한다. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Apply_GateProgressState
	void Trigger_RaidClear();
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	void Debug_Play_ClearThenMvp();
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	void Debug_Show_MvpResult();
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_SystemOptionWindow
	void Debug_Hide_MvpResult();
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Is_MvpResultPageOpen
	bool_t Debug_Is_MvpResultVisible() const;
	/* 시상 패널 캐릭터는 화면 밖 전용 타깃에 그리므로
	   CMainApp의 초상화 패스에서 처리한다. */
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Submit_Portraits
	void Render_MvpPortraits();

private:
	// 관문 프로필을 직접 적용한 동안만 이전 값을 보관한다. Level 교체 시 이 소유권도 함께 끝난다.
	string m_strKoukuGateProfileRequest;
	string m_strKoukuGateProfileApplied;
	string m_strSceneProfileBeforeKoukuGate;

private:
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Create
	CLevel_KoukuSaydonArena(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CLevel_KoukuSaydonArena();
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Create
	virtual HRESULT Initialize() override;
	// 호출 위치 · LevelRegistry.cpp의 CreateKoukuSaydonArena
	static unique_ptr<CLevel_KoukuSaydonArena> Create(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
};

NS_END
