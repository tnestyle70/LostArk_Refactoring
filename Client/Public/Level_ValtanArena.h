#pragma once

// 발탄 아레나의 복제 상태·맵·카메라·전투 UI와 패턴 저작 미리보기를 연결하는 Level 계약을 정의한다.

#include "Client_Defines.h"
#include "ArenaCameraProfile.h"
#include "ClientReplication.h"
#include "DeployPropRuntime.h"
#include "EncounterPatternReference.h"
#include "Level.h"
#include "ILevelScenePresentation.h"
#include "ILevelWorldPresentation.h"
#include "MapAssetManager.h"
#include "MapEffectPlayer.h"
#include "MapLightPresentationRuntime.h"
#include "PartyInteractionView.h"
#include "PlayerController.h"
#include "InteractKeyPromptView.h"
#include "RaidGateProgressView.h"
#include "StatusEffectTextView.h"
#include "WorldPlayerChatBubbleView.h"
#include "ValtanCinematicCameraController.h"
#include "ValtanCinematicCameraDocument.h"
#include "WorldDestructionDebrisPresentationDocument.h"
#include "WorldDestructionDebrisPresentationRuntime.h"
#include "WorldDestructionProjectionDocument.h"
#include "WorldPlayerNameplateView.h"
#include "WorldSequencePlayer.h"
#include "DestructionSimulationController.h"
#ifdef _DEBUG
#include "MapAuthoringHost.h"
#endif

NS_BEGIN(Engine)
class CTransform;
NS_END

NS_BEGIN(Client)

struct VALTAN_PATTERN_VIEW;
struct CLASS_MOVIE_TIMELINE;
struct EFFECT_DOCUMENT_DESC;
class EFFECT_V2_CATALOG_SNAPSHOT;
class CCamera_Free;
class CCharacter;
class IPlayerCommandSink;
class IWorldEntityCommandSink;
class CMapAssetObject;
class CUILayoutRuntime;
class CMvpResultView;

class CLevel_ValtanArena final : public CLevel,
								 public ILevelScenePresentation,
								 public ILevelWorldPresentation
#ifdef _DEBUG
	,
								 public IMapAuthoringHost
#endif
{
public:
	// 재정의하는 가상 함수 · ILevelScenePresentation::Read_CameraEnvironment
	// 발탄의 시네마틱 카메라 활성 상태를 공통 카메라 환경에 반영한다. 선택창 조명과 선박 안개는 사용하지 않는다.
	LEVEL_CAMERA_ENVIRONMENT Read_CameraEnvironment() const override
	{
		return {Is_CinematicCameraActive(), false, nullptr};
	}
	// 재정의하는 가상 함수 · ILevelScenePresentation::Keeps_RaidPlayer
	// 발탄 레벨에서는 관문 연출에 쓰는 레이드 재생기를 유지하도록 월드 프레임에 알린다.
	bool Keeps_RaidPlayer() const override
	{
		return true;
	}
	// 재정의하는 가상 함수 · CLevel::Update
	virtual void Update(f32_t fTimeDelta) override;
	// 재정의하는 가상 함수 · CLevel::Render
	virtual HRESULT Render() override;

	// 대표 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_Chat
	// s_pActiveInstance에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	static CLevel_ValtanArena* Get_Active()
	{
		return s_pActiveInstance;
	}
	// 호출 위치 · CLevel_ValtanArena::Read_CameraEnvironment
	// 현재 m_bCinematicCameraApplied 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_CinematicCameraActive() const
	{
		return m_bCinematicCameraApplied;
	}
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	void Sync_CinematicPlayerVisibility();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Render
	bool_t Is_CinematicHUDSuppressed() const;
	// 소유 객체의 m_strSourceCinematicPreparationStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_ValtanArenaControls(RaidArenaControls.cpp)
	const string& Get_SourceCinematicPreparationStatus() const
	{
		return m_strSourceCinematicPreparationStatus;
	}
	// 재정의하는 가상 함수 · ILevelScenePresentation::Collect_SourceCinematicSubtitles
	void Collect_SourceCinematicSubtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>& out) const override
	{
		m_SourceCinematicPlayer.Collect_Subtitles(out);
		// Release의 Action Workbench도 같은 자막 renderer에 독립 preview clock을 제출한다.
		m_ActionWorkbenchCinematicPlayer.Collect_Subtitles(out);
	}

	// 제품 UI와 편집기 명령은 레벨이 소유한 동일한 타입별 컨트롤러를 사용한다.
	// 직접 호출 · CDevTool_Manager::Render_GuideAI(DeveloperToolFrame.cpp)
	CPlayerController& Get_DebugPlayerController();

	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_ValtanArenaControls
	bool_t Debug_DespawnValtanBoss(string& status);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_BattlePatterns
	bool_t Debug_EnsureValtanBossForPlay(bool_t& ready, string& status, bool_t retryFailed = false);
	/* 원본 시네마틱을 사용하는 패턴은 기준점의 로컬 편집 복제본을
       저작 배우 트랙으로 교체한다. 움직이는 주체를 보며 원본
       월드 공간 카메라를 편집할 수 있다. */
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_ValtanCinematic (patternId에 valtanPreview.strPatternId 전달)
	bool_t Debug_SampleActionWorkbenchCinematic(
		string_view patternId,
		uint32_t patternClockMs,
		bool_t paused,
		const shared_ptr<CValtan>& previewBoss,
		string& status);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::~CLevel_ValtanArena
	void Debug_StopActionWorkbenchCinematic();
#ifdef _DEBUG
	// 원본 몸체 편집은 Effect Tool이 담당하고 이 레벨은 원본 장면의 재생 시각을 제공한다.
	// Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_PlayEffectCinematic에서 paused·selectionActive 필드에 값을 기록한다.
	// ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor에서 active·available 값을 읽는다.
	struct EFFECT_CINEMATIC_EDITOR_STATE final
	{
		bool available = false, active = false, paused = true, loop = false;
		double clockMs = 0., durationMs = 0., playbackRate = 1.;
		bool selectionActive = false, selectionRepeat = false;
		string status;
	};
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Prepare_EffectCinematicEditor
	shared_ptr<const CLASS_MOVIE_TIMELINE> Debug_GetEffectCinematicTimeline();
	// 소유 객체의 m_EffectCinematicEditorState에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const EFFECT_CINEMATIC_EDITOR_STATE& Debug_GetEffectCinematicState() const
	{
		return m_EffectCinematicEditorState;
	}
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool_t Debug_PlayEffectCinematic(string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool_t Debug_SeekEffectCinematic(double timeMs, string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	void Debug_PauseEffectCinematic(bool paused);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::~CLevel_ValtanArena
	void Debug_StopEffectCinematic();
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool_t Debug_PreviewCinematicEffect(const EFFECT_DOCUMENT_DESC& document, string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool_t Debug_SelectCinematicEffectOccurrence(const string& trackId, string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool_t Debug_PlayCinematicEffectSelection(
		const EFFECT_DOCUMENT_DESC& full,
		const EFFECT_DOCUMENT_DESC& selected,
		const vector<string>& ids,
		double startMs,
		double endMs,
		bool repeat,
		string& status);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_PlayCinematicEffectSelection
	bool_t Debug_PreviewCinematicEffectSelection(
		const EFFECT_DOCUMENT_DESC& full,
		const EFFECT_DOCUMENT_DESC& selected,
		const vector<string>& ids,
		double startMs,
		double endMs,
		string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool_t Debug_ClearCinematicEffectPreviews(string& status);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool_t Debug_SetEffectCinematicPlaybackRate(double rate);

#endif
	// Preview는 Server 상태를 변경하지 않으며 Stop 시 같은 Level이 파괴 표시를 복원한다.
	// 호출 위치 · ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Play_EffectivePreview
	bool_t Debug_PrepareActionWorkbenchDestruction(const VALTAN_PATTERN_VIEW& pattern, string& status);
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_ValtanCinematic (patternId에 valtanPreview.strPatternId 전달)
	bool_t Debug_SampleActionWorkbenchDestruction(string_view patternId, uint32_t clockMs, string& status);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::~CLevel_ValtanArena
	bool_t Debug_StopActionWorkbenchDestruction(string& status);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_BattlePatterns
	bool_t Has_DebugValtanBoss() const;
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	// m_bDebugValtanDespawnPending 조건이 켜진 경우 또는 m_iDebugValtanSpawnToken 값이 0u와 다른 경우 true를 반환한다.
	bool_t Is_DebugValtanBossCommandPending() const
	{
		return m_bDebugValtanDespawnPending || m_iDebugValtanSpawnToken != 0u;
	}
	// 소유 객체의 m_strDebugValtanBossCommandStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_ValtanArenaControls(RaidArenaControls.cpp)
	const string& Get_DebugValtanBossCommandStatus() const
	{
		return m_strDebugValtanBossCommandStatus;
	}
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_ValtanArenaControls
	string Get_DebugValtanPresentationDiagnostic() const;
#ifdef _DEBUG
	/* 쿠크 아레나와 같은 방식으로 Map Tool이 현재 맵을
	   빌려 배치를 제자리에서 편집한다. 맵의 소유자는 레벨이다. */
	// 직접 호출 · CMapTool::Runtime_AuthoringTargets(MapTool_Area.cpp)
	CMapAssetManager& Get_AuthoringMapAssetManager() override
	{
		return m_MapAssetManager;
	}
	// 소유 객체의 m_DeployRuntime에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 직접 호출 · CMapTool::Runtime_AuthoringTargets(MapTool_Area.cpp)
	CDeployPropRuntime& Get_MapAuthoringDeploy()
	{
		return m_DeployRuntime;
	}
	// 소유 객체의 m_pDevice에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Runtime_AuthoringTargets(MapTool_Area.cpp)
	const ComPtr<ID3D11Device>& Get_MapAuthoringDevice() const
	{
		return m_pDevice;
	}
	// 소유 객체의 m_pContext에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Runtime_AuthoringTargets(MapTool_Area.cpp)
	const ComPtr<ID3D11DeviceContext>& Get_MapAuthoringContext() const
	{
		return m_pContext;
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringLevelIndex
	// LEVEL::VALTAN_ARENA를 ETOUI에 넘겨 그 결과를 반환한다.
	uint32_t Get_MapAuthoringLevelIndex() const override
	{
		return ETOUI(LEVEL::VALTAN_ARENA);
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringLabel
	// 호출자가 이 항목을 구분하거나 표시할 때 사용하는 고정 문자열 "Valtan"를 반환한다.
	const char_t* Get_MapAuthoringLabel() const override
	{
		return "Valtan";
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
	// 발탄 레벨이 소유한 배치 소품 런타임의 주소를 맵 저작 도구에 제공한다. 도구는 레벨 수명 안에서 사용한다.
	CDeployPropRuntime* Get_MapAuthoringDeployRuntime() override
	{
		return &m_DeployRuntime;
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Can_ChangeMapAuthoringStructure
	bool_t Can_ChangeMapAuthoringStructure(string& outReason) const override;
	// 재정의하는 가상 함수 · IMapAuthoringHost::Rebase_MapAuthoringSelfMotions
	// 발탄 레벨의 저작 배치 기록을 맵 런타임에 전달해 자체 모션의 기준을 다시 잡는다.
	void Rebase_MapAuthoringSelfMotions(const vector<MAP_PLACEMENT_RECORD>& records) override
	{
		m_MapAssetManager.Rebase_AuthoringSelfMotions(records);
	}
	// active를 m_bMapAuthoringActive에 저장해 이 객체의 다음 처리에서도 사용한다.
	// 가상 호출 경로 · IMapAuthoringHost::Set_MapAuthoringActive(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	void Set_MapAuthoringActive(bool_t active) override
	{
		m_bMapAuthoringActive = active;
	}
	// SourceCinematicTargets에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	CWorldSequencePlayer::TARGET_SET Make_MapAuthoringTargets() override;
#endif
	/* 클리어 표시가 끝나면 쿠크세이튼과 같은 CMvpResultView 시상 화면을 연다.
	   초상화는 호스트의 렌더 타깃을 CMainApp 초상화 패스에서 그린다. */
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Submit_Portraits
	void Render_MvpPortraits();
	/* 활성 트리거 박스마다 쿠크세이튼과 같은 목적지 이펙트로
	   위치를 표시한다. CMainApp이 쿠크 표시 호출과
	   함께 월드 렌더 전에 호출한다. */
	// 재정의하는 가상 함수 · ILevelWorldPresentation::Submit_WorldPresentation
	void Submit_WorldPresentation(const string& profileId) override;
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Submit_WorldPresentation
	void Submit_TriggerMarkers();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Render
	bool_t Is_MvpResultVisible() const;
	/* 시상 화면에서 CMainApp이 Escape 누름을 감지하면 화면 자체 닫기 버튼과 같은 경로로 닫는다. */
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_SystemOptionWindow
	void Hide_MvpResult();

	// 소유 객체의 m_FollowCameraProfile에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const ARENA_CAMERA_PROFILE& Get_FollowCameraProfile() const
	{
		return m_FollowCameraProfile;
	}
	// 소유 객체의 m_strFollowCameraProfileStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_FollowCameraProfileStatus() const
	{
		return m_strFollowCameraProfileStatus;
	}
	bool_t Set_FollowCameraProfile(const ARENA_CAMERA_PROFILE& profile, string& outStatus);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Focus_WorldLevelPosition
	// m_pCamera의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<CCamera_Free> Get_DebugCamera() const
	{
		return m_pCamera;
	}
#ifdef _DEBUG
	// 디버그 카메라 이동 속도를 즉시 적용하고 프로세스가 종료될 때까지 이 아레나의 값을 보관한다.
	// 호출 위치 · VehicleDebugPanel.cpp의 CameraDebugControls::Render 내부 람다
	bool_t Set_DebugCameraSpeed(f32_t metersPerSecond);
#endif

	/* CGameInstance::Draw_Text는 SpriteBatch로 즉시 제출하지만 초대 팝업
	   이미지는 이후 CImGuiLayer::EndFrame()에서 합성한다.
	   CPartyInteractionView::Render_InvitePopupText의 순서를 따른다. */
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_PartyInviteText();
	// 발탄 아레나가 받은 채팅 행을 복제 상태에서 꺼내 outLines에 전달한다.
	void Drain_ChatLines(vector<CClientReplication::CHAT_LINE>& outLines);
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
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap
	// 입력 outSnapshot를 m_Replication.Collect_MinimapMarkers에 전달한다.
	void Collect_MinimapMarkers(CClientReplication::MINIMAP_MARKER_SNAPSHOT& outSnapshot) const;
	/* 입장 스냅샷이 로컬 플레이어를 생성하기 전에는 nullptr다. 캐릭터 정보 창은
	   생성된 복제 플레이어를 읽기 전용으로 빌려 실시간 초상화를 그린다. */
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Set_FollowCameraProfile
	// m_Replication.Get_LocalCharacter에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CCharacter> Get_LocalCharacter() const
	{
		return m_Replication.Get_LocalCharacter();
	}
	// MainApp는 카메라와 같은 대상의 표시 값만 읽으며 로컬 command sink를 교체하지 않는다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Refresh_CombatHUDSubject
	// m_Replication.Get_CameraPlayerSnapshot에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	const LostArk::Shared::PLAYER_SNAPSHOT* Get_CameraPlayerSnapshot() const
	{
		return m_Replication.Get_CameraPlayerSnapshot();
	}
	// 대표 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Refresh_CombatHUDSubject
	// m_Replication.Get_LastServerTick에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint32_t Get_PresentationServerTick() const
	{
		return m_Replication.Get_LastServerTick();
	}
	// 소유 객체의 m_pPlayerCommandSink에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CSequencePlaybackSession::Poll_Results(SequencePlaybackSession.cpp)
	const shared_ptr<IPlayerCommandSink>& Get_PlayerCommandSink() const
	{
		return m_pPlayerCommandSink;
	}
	/* 발탄 패턴의 로컬 저작 기준 위치는 서버도 시험
	   재생에 사용하는 boss.valtan.center다.
	   Gameplay.world.json에서 읽고
	   로컬 플레이어나 일시적인 복제 자세로 추정하지 않는다. */
	// 호출 위치 · CharacterPreviewPanel.cpp의 Try_ResolveRaidPreviewPlacement
	bool_t Try_Get_AuthoringPreviewPlacement(float3_t& OutPosition, f32_t& fOutYawDegrees, string& strOutSource) const;
	/* Workbench에서 저작본을 갱신하면 Development의 미리보기뿐
	   아니라 서버에서 복제한 주 발탄도 갱신해야 한다. 레벨의 복제 담당을 단일
	   경로로 사용하고 Complete Play에 사용할 revision이
	   반영되었는지 전달한다. */
	// 호출 위치 · Animation_Tool_CompositionSounds.cpp의 CAnimation_Tool::Apply_ValtanCompositionPatternSoundsToActiveConsumers
	// m_Replication.Reload_PrimaryValtanPresentationAuthoring에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Reload_PrimaryValtanPresentationAuthoring(
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus);
	// m_Replication.Reload_PrimaryValtanCombatObjectSoundCues에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Reload_PrimaryValtanCombatObjectSoundCues(
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus);
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Acquire_ServerPlaybackAdmission
	// m_Replication.Can_Play_PrimaryValtanPresentation에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Can_Play_PrimaryValtanPresentation(
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus) const;
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Update_PlayPreparation
	bool_t Debug_PrepareCompletePlayResources(const VALTAN_PATTERN_VIEW& pattern, bool_t& ready, string& status);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_BattlePatterns
	// m_CompletePlayPreparation이 보유한 객체 참조를 해제한다.
	void Debug_ResetCompletePlayPreparation();
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Acquire_ServerPlaybackAdmission
	// m_Replication.Get_PrimaryValtanPatternSoundSourceReceipt에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Get_PrimaryValtanPatternSoundSourceReceipt(
		VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& OutReceipt, string& strOutStatus) const;
	// Level_ValtanArena.cpp의 CLevel_ValtanArena::Get_ArenaActiveState에서 bNineOClockFloorActive·bOrdinaryWallsActive 필드에 값을 기록한다.
	// ValtanBossTool.cpp의 CValtanBossTool::Get_ServerArenaActiveState에서 bNineOClockFloorActive·bOrdinaryWallsActive 값을 읽는다.
	struct ARENA_ACTIVE_STATE final
	{
		bool_t bSynchronized = false;
		bool_t bOrdinaryWallsActive = false;
		bool_t bOuterRingActive = false;
		bool_t bThreeOClockFloorActive = false;
		bool_t bNineOClockFloorActive = false;
		uint32_t iOrdinaryGroupCount = 0u;
		uint32_t iOuterRingGroupCount = 0u;
		uint32_t iThreeOClockGroupCount = 0u;
		uint32_t iNineOClockGroupCount = 0u;
		uint32_t iDebrisActorCount = 0u;
		uint32_t iActiveCollisionCount = 0u;
		uint32_t iActiveNavigationRegionCount = 0u;
		uint64_t iNavigationRevision = 0u;
	};

	/* Workbench와 아레나 프리셋 조작은 활성 레벨이 소유한
	   요청 순번과 제한된 재시도 경로를 공유한다. 호출부가 직접
	   패킷을 보내거나 로컬 벽 표시를 바꾸지 않는다. */
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Set_ServerArenaPreset
	bool_t Set_ArenaPreset(LostArk::Shared::VALTAN_ARENA_PRESET preset, string& outStatus);
	// 소유 객체의 m_strTestStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CValtanBossTool::Get_ServerArenaPresetStatus(ValtanBossTool.cpp)
	const string& Get_ArenaTestStatus() const
	{
		return m_strTestStatus;
	}
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Is_ServerArenaPresetPending
	bool_t Is_ArenaPresetRequestPending() const;
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Get_ServerArenaActiveState (반환값을 source에 저장)
	ARENA_ACTIVE_STATE Get_ArenaActiveState() const;

private:
	// 전투·기믹 전환·유령 단계 모두 복제된 HP·stage·지형을 받는다. 월드 이동과 복구는 이전 레벨 프레임을 끝낸다.
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	void Update_MapPresentation(f32_t fTimeDelta);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	bool Update_Replication();
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	void Update_PlayerCamera(f32_t fTimeDelta);
	// 클리어·초대 UI가 포인터를 먼저 소비한다. 카메라와 클리어 상태로 남은 게임 명령의 권한을 정한다.
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	void Update_RaidHUDAndController(f32_t fTimeDelta);

	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	HRESULT Ready_Layer_Camera(const wstring_t& strLayerTag);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Stop_SourceCinematic
	CWorldSequencePlayer::TARGET_SET SourceCinematicTargets();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	void Ready_SourceCinematics();
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera
	void Prepare_SourceCinematicInput(VALTAN_CINEMATIC_CAMERA_INPUT& input);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera
	bool_t Update_SourceCinematic(const VALTAN_CINEMATIC_CAMERA_INPUT& input);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::End_CinematicCamera
	void Stop_SourceCinematic(bool_t preserveSoundTail = false);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	bool_t Ready_CinematicCamera();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_DeadScene
	bool_t Bind_CameraToLocalCharacter();
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_PlayerCamera
	void Update_CinematicCamera(f32_t fTimeDelta);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera
	bool_t Update_CinematicCameraExitTransition(f32_t fTimeDelta);
	// 마지막 복귀 자세 제출 또는 중단 시 해당 보스의 override를 반환하고 저장해 둔 추적 대상을 복원한다.
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::End_CinematicCamera
	void End_CinematicCameraOverride();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	void End_CinematicCamera();
	enum class RAID_PRELUDE_BGM_STATE : uint8_t
	{
		NONE,
		M01_PROGRESS,
		M04_POST_MINIBOSS
	};
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize (nextState에 RAID_PRELUDE_BGM_STATE::M01_PROGRESS 전달)
	void Transition_RaidPreludeBgm(RAID_PRELUDE_BGM_STATE nextState);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize 내부 람다
	void Handle_WorldEntityDespawned(string_view placementId, string_view archetypeId);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	void Update_WorldDestructionPresentation(f32_t fTimeDelta);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidHUDAndController
	void Update_StatusEffectText(f32_t fTimeDelta);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_Replication
	bool_t Apply_EncounterPropPresentation();
	/* 로컬 플레이어가 사망하면 원본 deadscene.gfx 패널과 부활 버튼을
	표시한다. Handle_RevivePlayer가 VALTAN_ARENA로 제한하며
	부활 횟수·비용·재사용 대기시간 제한은 없다. */
	/* 사망 화면은 이 레벨 Layer_UI의 CUI_Sprite 게임 오브젝트다.
	CObject_Manager의 Update/Update_Late/Render가 그리므로
	레벨에서 Render_DeadScene()을 별도로 호출하지 않는다. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidHUDAndController
	void Update_DeadScene(bool_t isBlockedByRaidClear, f32_t fTimeDelta);
	/* Valtan clear celebration overlay: real EFUI_EPICGATECOMMONCLEAR trace (BgFlash/Emblem
	art + "던전 클리어" headline). Edge-triggers off CCombatHUDViewModel's already-replicated
	primary-boss death latch. The reliable DEAD despawn is the normal terminal edge because the
	Server removes the boss before it builds the following world snapshot, then
	runs a fixed real-derived reveal/hold timeline (EpicGateCommonClearFrame's own
	startFrame=90/holdFrame=296 at the source's 40fps) instead of looping forever. */
	/* 클리어 화면도 이 레벨 Layer_UI의 CUI_Sprite 게임 오브젝트다.
	CObject_Manager의 Update/Update_Late/Render가
	그리므로 Render_RaidClear()를 별도로 호출하지 않는다. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidHUDAndController
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_RaidClear(f32_t fTimeDelta);
	/* 획득 안내는 원본 EFUI_ANNOUNCE ItemSlotAnnounceListItem
	레이아웃(Tools/LpkPipeline/build_item_announce_ui.py)을
	사용한다. 첫 프레임에는
	m_bItemAnnounceBaselineCaptured로 기존 소지품만 기록한다. 이후
	CCombatHUDViewModel의 복제 인벤토리를 직전 프레임과 비교해 새 itemId를
	FIFO에 넣는다. 각 항목을 같은 자리에 등장시키고
	ITEM_ANNOUNCE_HOLD_SECONDS 동안 유지한 뒤 사라지면 다음 항목을 표시한다. */
	/* m_pItemAnnounceView의 슬롯은 사망·클리어 UI처럼 이
	레벨의 레이어에 추가한 CUI_Sprite다. CObject_Manager가
	매 프레임 갱신하고 그리므로 Render_ItemAnnounce()가
	따로 필요하지 않다. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidHUDAndController
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_ItemAnnounce(f32_t fTimeDelta);
	/* 등장·유지 타임라인을 0에서 시작하고 일회성 소리를 예약한다. 실제 클리어를
	감지하는 Update_RaidClear와 디버그 강제 실행
	Update_DebugRaidClearKey가 공유해 같은 소리를 사용한다. */
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidClear
	void Trigger_RaidClear();
#ifdef _DEBUG
	// O 키로 Update_RaidClear의
	// 클리어 화면을 즉시 띄워 보스
	// 처치 없이 확인한다. 예전 사망 화면
	// 테스트 키를 재사용한다.
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidHUDAndController
	void Update_DebugRaidClearKey();
	enum class REFERENCE_CAMERA_VIEW : uint8_t
	{
		NONE,
		TOP_DOWN,
		EXTERIOR
	};
	bool_t Begin_ReferenceCamera(REFERENCE_CAMERA_VIEW view);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::End_ReferenceCamera
	bool_t Set_ReferencePhaseProxyVisible(bool_t visible);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_PlayerCamera
	void Update_ReferenceCamera();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	void End_ReferenceCamera(bool_t toggleFollowRequested);
	const char_t* Get_ReferenceCameraViewName() const;
#endif
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	void Update_TestTransaction();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	void Update_DebugValtanBossCommand();
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Set_ArenaPreset (반환값을 submitted에 저장)
	bool_t Submit_Test(LostArk::Shared::VALTAN_TEST_OPERATION operation, uint32_t explicitCommandPayload = 0u);
	// Level_ValtanArena.cpp의 CLevel_ValtanArena::Submit_Test에서 eOperation·iLastSentAtMilliseconds 필드에 값을 기록한다.
	struct TEST_PENDING_REQUEST final
	{
		// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
		// 0u 값이 iSequence와 다른지 확인한다.
		bool_t Is_Active() const
		{
			return 0u != iSequence;
		}
		uint32_t iSequence = 0u;
		LostArk::Shared::VALTAN_TEST_OPERATION eOperation = LostArk::Shared::VALTAN_TEST_OPERATION::SET_ARENA_PRESET;
		uint32_t iTargetHealthBar = 0u;
		uint64_t iLastSentAtMilliseconds = 0u;
		uint32_t iRetryCount = 0u;
	};

private:
	CMapAssetManager m_MapAssetManager;
#ifdef _DEBUG
	bool_t m_bMapAuthoringActive = false;
#endif
	CDeployPropRuntime m_DeployRuntime;
	CMapEffectPlayer m_MapEffectPlayer;
	// Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_PrepareCompletePlayResources에서 patternId·v1Revision 필드에 값을 기록한다.
	// Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_PrepareCompletePlayResources에서 v1Ids·v2Snapshot 값을 읽는다.
	struct COMPLETE_PLAY_PREPARATION
	{
		string patternId;
		vector<string> v1Ids, worldIds;
		vector<pair<string, string>> v2Ids;
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> v2Snapshot;
		uint64_t v1Revision = 0, v2Generation = 0, v2Revision = 0;
		uint32_t worldRevision = 0;
		size_t v2Index = 0, worldIndex = 0;
	};
	optional<COMPLETE_PLAY_PREPARATION> m_CompletePlayPreparation;
	CWorldSequencePlayer m_SourceCinematicPlayer;
	string m_strSourceCinematic;
	uint32_t m_iSourceCinematicSequence = 0u;
	uint64_t m_iSourceCinematicEntity = 0u;
	bool_t m_bSourceCinematicsReady = false;
	bool_t m_bSourceCinematicsPreparationPending = false;
	string m_strSourceCinematicPreparationStatus;
	bool_t m_bSourceDeathStarted = false;
	bool_t m_bSourceDeathFinished = false;
	VALTAN_CINEMATIC_CAMERA_INPUT m_LastSourceCinematicInput{};
	VALTAN_CINEMATIC_CAMERA_INPUT m_SourceDeathInput{};
	weak_ptr<CValtan> m_pSourceCinematicBoss;
#ifdef _DEBUG
	CWorldSequencePlayer m_EffectCinematicEditorPlayer;
	EFFECT_CINEMATIC_EDITOR_STATE m_EffectCinematicEditorState;
	shared_ptr<const CLASS_MOVIE_TIMELINE> m_EffectCinematicEditorTimeline;
	double m_EffectCinematicSelectionStartMs = 0., m_EffectCinematicSelectionEndMs = 0.;
	string m_strEffectCinematicSelectedTrackId;
	weak_ptr<CValtan> m_EffectCinematicSuppressedBoss;
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Start_EffectCinematicEditor
	bool_t Prepare_EffectCinematicEditor(string& status);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Sample_EffectCinematicEditor
	bool_t Start_EffectCinematicEditor(string& status);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_PreviewCinematicEffect (timeMs에 m_EffectCinematicEditorState.clockMs 전달)
	bool_t Sample_EffectCinematicEditor(double timeMs, bool discontinuous, string& status);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidHUDAndController
	void Update_EffectCinematicEditor(f32_t dt);
#endif
	// Level이 preview 수명을 소유하고 종료·Server 갱신에서 원래 표시 상태를 복원한다.
	CWorldSequencePlayer m_ActionWorkbenchCinematicPlayer;
	CDestructionSimulationController m_ActionWorkbenchDestruction;
	CWorldDestructionDocument m_ActionWorkbenchDestructionGroup;
	optional<DESTRUCTION_SIMULATION_PROFILE> m_PendingWorkbenchDestruction;
	string m_strWorkbenchDestructionPattern;
	string m_strWorkbenchDestructionFailure;
	string m_strActionWorkbenchCinematicPatternId;
	weak_ptr<CValtan> m_pActionWorkbenchCinematicBoss;
	float4x4_t m_ActionWorkbenchCinematicRestoreWorld{};
	bool_t m_bActionWorkbenchCinematicRestoreValid = false;
	bool_t m_bActionWorkbenchCinematicSourcePlaying = false;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightPresentation;
	bool_t m_bMapLightSubmissionFailureReported = false;
	shared_ptr<CCamera_Free> m_pCamera = {nullptr};
	weak_ptr<CCharacter> m_pCameraTarget;
	ARENA_CAMERA_PROFILE m_FollowCameraProfile = CArenaCameraProfile::Default(ARENA_CAMERA_MAP::VALTAN);
	string m_strFollowCameraProfileStatus;
	weak_ptr<CTransform> m_pCinematicRestoreTarget;
	bool_t m_bCinematicRestoreFollowRequested = false;
	bool_t m_bCinematicCameraApplied = false;
	bool_t m_bCinematicCameraHidesHUD = false;
	bool_t m_bCinematicCameraHidesPlayers = false;
	uint64_t m_iCinematicCameraOwnerId = 0u;
	CEncounterPatternReference m_ValtanEncounterReference;
	CValtanCinematicCameraDocument m_ValtanCinematicCameraDocument;
	CValtanCinematicCameraController m_ValtanCinematicCameraController;
	CWorldDestructionProjectionDocument m_WorldDestructionProjectionDocument;
	CWorldDestructionDebrisPresentationDocument m_WorldDestructionDebrisPresentationDocument;
	CWorldDestructionDebrisPresentationRuntime m_WorldDestructionDebrisPresentationRuntime;
	uint64_t m_iObservedWorldDestructionPresentationGeneration = 0u;
	uint32_t m_iObservedEncounterPropEpoch = 0u;
	uint32_t m_iObservedEncounterPropServerTick = 0u;
	/* 서버는 슬롯이 BREAKING인 동안 같은
	   상태를 반복 전송한다. 파편을 만든 슬롯의 상태
	   버전을 기억해 파괴마다 한 번만 생성하며 중간
	   동기화를 놓쳐도 다음 파괴를 감지한다. */
	array<uint32_t, 4> m_FiredEncounterPropBurstVersions = {0u, 0u, 0u, 0u};
	CClientReplication m_Replication;
	RAID_PRELUDE_BGM_STATE m_eRaidPreludeBgmState = RAID_PRELUDE_BGM_STATE::NONE;
	CWorldPlayerNameplateView m_PlayerNameplateView;
	CStatusEffectTextView m_StatusEffectTextView;
	vector<REPLICATED_PLAYER_VIEW> m_NameplatePlayers;
	shared_ptr<IPlayerCommandSink> m_pPlayerCommandSink;
	CPartyInteractionView m_PartyInteraction;
	CWorldPlayerChatBubbleView m_ChatBubbleView;
	// Level_ValtanArena.cpp의 CLevel_ValtanArena::Submit_TriggerMarkers에서 active·handle 필드에 값을 기록한다.
	// Level_ValtanArena.cpp의 CLevel_ValtanArena::Submit_TriggerMarkers에서 placementId·rootWorld 값을 읽는다.
	struct TRIGGER_MARKER final
	{
		string placementId;
		EFFECT_WORLD_ROOT_HANDLE handle;
		float4x4_t rootWorld{};
		f32_t seconds = 0.f;
		bool_t started = false;
		bool_t clockStarted = false;
		bool_t active = false;
		bool_t retired = false;
	};
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	bool_t Load_TriggerMarkers();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::~CLevel_ValtanArena
	void Clear_TriggerMarkers();
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidHUDAndController
	void Update_TriggerMarkerClocks(f32_t deltaSeconds);
	/* 서버 결과로 시상 화면을 연다. bReplayLast면 이미 표시한 결과도 사용한다.
	   받은 결과가 전혀 없을 때의 예시 화면은 Debug 빌드에만 표시한다. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidClear
	void Show_MvpResult(bool_t bReplayLast);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidHUDAndController
	void Update_EntryAssembly(f32_t deltaSeconds);
	vector<TRIGGER_MARKER> m_TriggerMarkers;
	CPlayerController m_PlayerController;
	unique_ptr<CUILayoutRuntime> m_pDeadSceneView;
	unique_ptr<CUILayoutRuntime> m_pRaidClearView;
	unique_ptr<CMvpResultView> m_pMvpResultView;
	/* 서버가 마지막으로 보낸 시상 결과(S2C_RAID_MVP_RESULT)다. 클리어 시상
	   화면에서 처음 표시할 때까지 새 결과로 취급하고 이후에도 디버그 재생을 위해 보관한다. */
	LostArk::Shared::S2C_RAID_MVP_RESULT m_RaidMvpResult{};
	bool_t m_bHasRaidMvpResult = false;
	bool_t m_bRaidMvpResultFresh = false;
	/* 시상 화면을 열 때 서버 결과의 플레이어를 각 패널에 연결한다. 0은
	   MVP, 1..3은 나머지 열이다. */
	weak_ptr<CCharacter> m_MvpStageCharacters[4];
	/* 발탄은 이 레벨에서 한 관문이다. 클리어 표시가 시작되면 관문 진행 패널을 완료로 표시한다. */
	CRaidGateProgressView m_GateProgressView;
	float3_t m_EntryAssemblyPosition{};
	float3_t m_EntryAssemblyHalfExtents{};
	f32_t m_fEntryAssemblyYaw = 0.f;
	bool_t m_bEntryAssemblyLoaded = false;
	bool_t m_bEntryAssemblyOccupied = false;
	f32_t m_fEntryAssemblySecondsLeft = 10.f;
	uint32_t m_iEntryAssemblyStartTick = 0u;
	vector<LostArk::Shared::PLAYER_ID> m_EntryAssemblyParticipants;
	LostArk::Shared::S2C_GATE_PROGRESS_STATE m_EntryGateState{};
	EFFECT_WORLD_ROOT_HANDLE m_EntryAuraHandle;
	string m_strEntryAuraAsset;

	/* 서버가 현재 Area의 오르기·내려가기 트리거 상호작용을 허용할 때 플레이어
	머리 위에 원본 G 키를 표시한다. 클라이언트 표시 전용이다. */
	CInteractKeyPromptView m_InteractKeyPrompt;
	bool_t m_bRaidClearReturnAvailable = false;
	/* 서버가 복제한 보스 eAction 변화를 Update_RaidClear에서 감지하고
	이후 경과 시간을 기록한다. 음수면 클리어 화면이 닫혀 있다. */
	bool_t m_bRaidClearWasBossDead = false;
	f32_t m_fRaidClearElapsedSeconds = -1.f;
	/* 클리어 소리는 시간 측정 시작이 아니라 빈 도입 구간이 끝난 뒤 한 번
	재생한다. 테스트가 RAIDCLEAR_TOTAL_SECONDS로 바로 건너뛰어도 잘못
	트리거되지 않도록 재생 여부를 보관한다. */
	bool_t m_bRaidClearCuePlayed = false;
	// RaidClear_ReturnButton만 생성하는 요청 순번이다.
	// CLevel_Bern::m_iNextNpcEntryConfirmSequence.
	uint32_t m_iNextReturnToBernSequence = 1u;
	unique_ptr<CUILayoutRuntime> m_pItemAnnounceView;
	/* Update_ItemAnnounce가 첫 프레임의 인벤토리 스냅샷을 기존 소지품
	기준으로 저장하기 전까지 false다. */
	bool_t m_bItemAnnounceBaselineCaptured = false;
	vector<string> m_ItemAnnounceObservedItemIds;
	vector<string> m_ItemAnnounceQueue;
	string m_strItemAnnounceCurrentItemId;
	/* 음수면 현재 표시 중인 획득 안내가 없다. 대기열에 다음 항목이 있어도 다음
	Update_ItemAnnounce 때 꺼낸다. */
	f32_t m_fItemAnnounceElapsedSeconds = -1.f;
	/* 등장 연출이 끝난 뒤 띠가 정착할 저작 위치다. 도입부에서는 왼쪽에서 이 위치로 이동한다. */
	f32_t m_fItemAnnounceBandX = 0.f;
	f32_t m_fItemAnnounceBandY = 0.f;
	/* 현재 아이콘에 적용한 빛 반사 프레임이다. 0은 표시 없음이며 프레임 번호가 바뀔 때만 텍스처를
	교체한다. */
	int32_t m_iItemAnnounceSweepFrame = 0;
#ifdef _DEBUG
	// O 키로 발탄 처치를 기다리지 않고 클리어 화면을 확인한다.
	bool_t m_bDebugRaidClearKeyDown = false;
	weak_ptr<CTransform> m_pReferenceCameraRestoreTarget;
	bool_t m_bReferenceCameraRestoreFollowRequested = false;
	bool_t m_bReferenceCameraApplied = false;
	bool_t m_bReferenceSpaceHoleVisible = false;
	REFERENCE_CAMERA_VIEW m_eReferenceCameraView = REFERENCE_CAMERA_VIEW::NONE;
#endif
	shared_ptr<IWorldEntityCommandSink> m_pWorldEntityCommandSink;
	uint32_t m_iNextDebugValtanRequestSequence = 1u;
	uint64_t m_iDebugValtanSpawnToken = 0u;
	uint64_t m_iDebugValtanCommandStartedMs = 0u;
	bool_t m_bDebugValtanDespawnPending = false;
	bool_t m_bDebugValtanCommandFailed = false;
	string m_strDebugValtanBossCommandStatus;
	uint32_t m_iNextTestRequestSequence = 1u;
	TEST_PENDING_REQUEST m_PendingTestRequest;
	string m_strTestStatus;

	static CLevel_ValtanArena* s_pActiveInstance;

private:
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Create
	CLevel_ValtanArena(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CLevel_ValtanArena();
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Create
	virtual HRESULT Initialize() override;
	// 호출 위치 · LevelRegistry.cpp의 CreateValtanArena
	static unique_ptr<CLevel_ValtanArena> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
};

NS_END
