#pragma once

#include "Client_Defines.h"
#include "ArenaCameraProfile.h"
#include "ClientReplication.h"
#include "DeployPropRuntime.h"
#include "Level.h"
#include "ILevelScenePresentation.h"
#include "MapAssetManager.h"
#ifdef _DEBUG
#include "MapAuthoringHost.h"
#endif
#include "ValtanCinematicCameraDocument.h"
#include "PartyInteractionView.h"
#include "PlayerController.h"
#include "RaidEntryPreviewView.h"
#include "SystemMenuButtonsView.h"
#include "WorldPlayerChatBubbleView.h"
#include "WorldPlayerNameplateView.h"

NS_BEGIN(Engine)
class CTransform;
NS_END

NS_BEGIN(Client)

// 추적 카메라와 서버 복제로 생성한 플레이어 표현을 연결한다.
class CCamera_Free;
class CCharacter;

// 맵의 조명·이펙트와 관찰용 트리거를 연결한다.
class CMapLightPresentationRuntime;
class CMapEffectPlayer;
class CTrigger_Box;

// 상호작용 안내와 서버 명령 제출 경계를 연결한다.
class CInteractKeyPromptView;
class IPlayerCommandSink;

// 베른의 맵·복제 상태·카메라·NPC 상호작용을 연결하는 Level이다.
// 외부에는 플레이어 상태 조회와 제품 UI·카메라·맵 저작 연결을 제공한다.
// 수리·상점 등 공용 창은 MainApp에 열기를 요청하고, 월드 입장은 서버 승인을 따른다.
class CLevel_Bern final : public CLevel,
						  public ILevelScenePresentation
#ifdef _DEBUG
	,
						  public IMapAuthoringHost
#endif
{
public:
	// 재정의하는 가상 함수 · ILevelScenePresentation::Read_CameraEnvironment
	// 베른의 카메라 환경을 반환한다. 선박 카메라가 활성일 때만 추적 카메라 프로필의 선박 안개를 전달하며 시네마틱·캐릭터 선택 조명 플래그는 끈다.
	LEVEL_CAMERA_ENVIRONMENT Read_CameraEnvironment() const override
	{
		return {false, false, m_bShipCameraActive ? &m_FollowCameraProfile.shipFog : nullptr};
	}
	// Level_Manager가 전달한 초 단위 간격으로 복제·입력·NPC 접근·카메라·연출을 진행한다.
	// 재정의하는 가상 함수 · CLevel::Update
	virtual void Update(f32_t fTimeDelta) override;
	// Engine의 월드 렌더 뒤 이름표·말풍선·입장창 글자 등 Level의 표시를 연결한다.
	// 재정의하는 가상 함수 · CLevel::Render
	virtual HRESULT Render() override;

public:
	// 현재 Level과 플레이어 조작 경계
	// MainApp과 도구가 현재 베른 Level에 접근한다. 소유권을 넘기지 않으며 소멸 시 비운다.
	// 대표 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_Chat
	static CLevel_Bern* Get_Active()
	{
		return s_pActiveInstance;
	}
	// 초상화 등에서 복제된 로컬 캐릭터를 공유 참조한다. 생성 전에는 nullptr다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Set_FollowCameraProfile
	// m_Replication.Get_LocalCharacter에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CCharacter> Get_LocalCharacter() const
	{
		return m_Replication.Get_LocalCharacter();
	}
	// UI가 서버 요청을 제출할 명령 경계를 조회한다. 반환 참조는 이 Level 수명 안에서 사용한다.
	// 직접 호출 · CItemUpgradeWindow::Update_ItemUpgradeReforgeButton(ItemUpgradeWindow.cpp)
	const shared_ptr<IPlayerCommandSink>& Get_PlayerCommandSink() const
	{
		return m_pPlayerCommandSink;
	}
	// 탈것 창 등이 Level의 입력 제어기를 통해 승선 요청과 서버 응답 처리를 연결한다.
	// 직접 호출 · CDevTool_Manager::Render_GuideAI(DeveloperToolFrame.cpp)
	CPlayerController& Get_PlayerController();

	// 제품 UI가 읽을 서버 복제 상태
	// 채팅 창이 아직 소비하지 않은 줄을 가져간다. 복제 객체의 대기 목록을 비우는 조회다.
	void Drain_ChatLines(vector<CClientReplication::CHAT_LINE>& outLines);
	// 가이드 상태는 복제 객체가 소유한다. 반환 포인터를 Level 전환을 넘어 보관하지 않는다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	// m_Replication.Get_GuideState에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	const LostArk::Shared::S2C_GUIDE_STATE* Get_GuideState() const
	{
		return m_Replication.Get_GuideState();
	}
	// 파티 UI가 현재 서버 roster를 읽는다. 파티 구성의 정본은 서버다.
	const LostArk::Shared::S2C_PARTY_ROSTER& Get_PartyRoster() const
	{
		return m_Replication.Get_PartyRoster();
	}
	// HUD가 복제된 플레이어 체력 상태를 읽는다.
	const CReplicatedPlayerHealth& Get_PlayerHealth() const
	{
		return m_Replication.Get_PlayerHealth();
	}
	// 미니맵에 필요한 현재 표식을 호출자의 출력 스냅샷에 채운다.
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap
	void Collect_MinimapMarkers(CClientReplication::MINIMAP_MARKER_SNAPSHOT& outSnapshot) const;

	// 제품 UI의 입장창·파티·시스템 메뉴
	// 일반 창이 Escape를 가져가기 전에 현재 입장창의 점유를 확인한다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_SystemMenuButtons
	bool_t Is_ValtanEntryModalOpen() const;
	// 최종 제품 UI의 modal 레이어에서 입장창 글자를 한 번 그린다.
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_ValtanEntryModalText();
	// MainApp의 후속 텍스트 경로에서 파티 초대창과 문맥 메뉴 글자를 그린다.
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_PartyInviteText();
	// MainApp의 HUD 글자 경로에서 우측 하단 시스템 메뉴 설명을 그린다.
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_SystemMenuText();

	// 맵 조명 게시본과 편집 미리보기
	// MainApp의 Light 도구가 같은 Area의 검증된 미리보기를 전달한다. 다음 Update에서
	// 게시본 대신 이 provider를 제출하며, nullptr이면 게시본으로 복귀한다.
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::UpdateLightingPreview
	void Set_MapLightAuthoringOverride(const shared_ptr<CMapLightPresentationRuntime>& preview);
	// 새 게시본의 로드가 성공해야 교체한다. 실패하면 기존 게시본과 미리보기를 보존한다.
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::ReloadPublishedMapLights
	bool_t Reload_MapLights();

	// 추적·승선 카메라
	// 현재 Level의 승선 렌즈 적용 상태가 켜져 있으면 프로필 내부 주소를 반환한다.
	// MainApp이 이 값을 표현 환경의 안개 설정에 사용한다.
	static const ARENA_SHIP_FOG* Get_ActiveShipFog()
	{
		return (nullptr != s_pActiveInstance && s_pActiveInstance->m_bShipCameraActive)
				   ? &s_pActiveInstance->m_FollowCameraProfile.shipFog
				   : nullptr;
	}
	// 현재 추적 프로필과 적용 상태를 조회한다.
	const ARENA_CAMERA_PROFILE& Get_FollowCameraProfile() const
	{
		return m_FollowCameraProfile;
	}
	// 소유 객체의 m_strFollowCameraProfileStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_FollowCameraProfileStatus() const
	{
		return m_strFollowCameraProfileStatus;
	}
	// 프로필 검증과 현재 카메라 적용이 성공하면 Level의 프로필을 교체한다.
	// 실패 이유는 outStatus로 돌려주며, 이 호출 자체는 저작 파일을 저장하지 않는다.
	bool_t Set_FollowCameraProfile(const ARENA_CAMERA_PROFILE& profile, string& outStatus);

	// 입장 연출의 렌즈 조정과 재생 요청
	// 메인 스레드의 프로세스 세션 설정이며 초기 override는 수직 화각 35도다.
	// 설정은 유한한 10~120도만 받으며, 해제해 값이 없으면 다음 샘플부터 저작 트랙을 사용한다.
	// 대표 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	static optional<f32_t> Get_EntranceCinematicFovYOverride();
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	static bool_t Set_EntranceCinematicFovYOverride(f32_t fovYDegrees);
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	static void Clear_EntranceCinematicFovYOverride();
	// 준비된 입장 cue의 첫 키 수직 화각을 반환한다. 아직 준비되지 않았으면 45도다.
	// 대표 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	static f32_t Get_EntranceCinematicAuthoredFovYDegrees();
	// Debug·Release의 F1은 요청만 남기고 다음 Level Update가 기존 연출을 시작한다.
	// 중복·전환·카메라 소유권 충돌은 거절 상태로 알리며 저작 데이터는 저장하지 않는다.
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	bool_t Request_DebugEntranceReplay();
	// F1에서 마지막 재생 요청의 수락·거절·진행 상태를 표시한다.
	// 직접 호출 · CDevTool_Manager::Render_DeveloperTools(DeveloperHubPanel.cpp)
	const string& Get_DebugEntranceReplayStatus() const
	{
		return m_strDebugEntranceReplayStatus;
	}

	// 진단과 Debug 맵 저작 연결
	// Profiler가 준비 상태를 읽도록 Level 소유 맵 런타임을 차용한다.
	// 직접 호출 · CProfilerTool::Sample_Context(ProfilerTool.cpp)
	CMapAssetManager& Get_GeometryDiagnosticMapAssetManager();
#ifdef _DEBUG
	// 도구가 Level의 카메라를 공유 참조한다.
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Focus_WorldLevelPosition
	shared_ptr<CCamera_Free> Get_DebugCamera() const
	{
		return m_pCamera;
	}
	// MapTool은 Level이 소유한 맵 런타임과 배치 목록을 차용해 편집한다.
	// 장치·카탈로그·목록의 반환 참조는 이 Level 수명 안에서 사용한다.
	// 직접 호출 · CMapTool::Runtime_AuthoringTargets(MapTool_Area.cpp)
	CMapAssetManager& Get_AuthoringMapAssetManager() override
	{
		return m_MapAssetManager;
	}
	// 소유 객체의 m_MapAuthoringDeploy에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 직접 호출 · CMapTool::Runtime_AuthoringTargets(MapTool_Area.cpp)
	CDeployPropRuntime& Get_MapAuthoringDeploy()
	{
		return m_MapAuthoringDeploy;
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
	// LEVEL::BERN를 ETOUI에 넘겨 그 결과를 반환한다.
	uint32_t Get_MapAuthoringLevelIndex() const override
	{
		return ETOUI(LEVEL::BERN);
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringLabel
	// 호출자가 이 항목을 구분하거나 표시할 때 사용하는 고정 문자열 "Bern"를 반환한다.
	const char_t* Get_MapAuthoringLabel() const override
	{
		return "Bern";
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
	// 이 Area에는 게시된 DeployProp 원본이 없어 인터페이스 조회는 nullptr를 반환한다.
	// 별도 m_MapAuthoringDeploy는 저작 대상 집합을 구성할 때 사용한다.
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringDeployRuntime
	CDeployPropRuntime* Get_MapAuthoringDeployRuntime() override
	{
		return nullptr;
	}
	// MapTool의 구조 변경 가능 여부를 검사하고, 허용하지 않으면 outReason을 채운다.
	// 재정의하는 가상 함수 · IMapAuthoringHost::Can_ChangeMapAuthoringStructure
	bool_t Can_ChangeMapAuthoringStructure(string& outReason) const override;
	// 편집된 배치 기준으로 자체 이동의 기준점을 갱신한다.
	// 재정의하는 가상 함수 · IMapAuthoringHost::Rebase_MapAuthoringSelfMotions
	void Rebase_MapAuthoringSelfMotions(const vector<MAP_PLACEMENT_RECORD>& records) override
	{
		m_MapAssetManager.Rebase_AuthoringSelfMotions(records);
	}
	// 맵 저작 중에는 자체 이동 갱신을 생략하고 입장 연출 재생과의 충돌을 검사하도록 상태를 전달한다.
	// 가상 호출 경로 · IMapAuthoringHost::Set_MapAuthoringActive(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	void Set_MapAuthoringActive(bool_t active) override
	{
		m_bMapAuthoringActive = active;
	}
	// 시퀀서·MapTool에 넘길 현재 Level의 저작 대상 참조 집합을 구성한다.
	CWorldSequencePlayer::TARGET_SET Make_MapAuthoringTargets() override;
#endif

private:
	// 무입력에도 맵과 서버 복제를 먼저 진행한다. false를 반환한 경계에서는 이번 프레임의 마을 상호작용을 끝낸다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update
	void Update_MapPresentation(f32_t fTimeDelta);
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update
	bool Update_Replication();
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update
	bool Bind_CameraAndAwaitTransitionOrRestore();
	// 마을에 남은 프레임은 입장 창·파티·NPC 순서로 입력을 중재하고 Controller에 최종 권한을 전달한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update
	void Update_InteractionsAndController(f32_t fTimeDelta);
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Update_ValtanEntryModal(f32_t fTimeDelta);

	// 내부 자료형: NPC 접근 대상과 승선 렌즈
	// 레이드·콜로세움 안내 NPC의 저작 배치 ID와 월드 위치다.
	// ID는 서버 입장 요청에, 위치는 클릭 판정과 접근 완료 확인에 사용한다.
	// Level_Bern.cpp의 CLevel_Bern::Update_ValtanEntryInteraction에서 strPlacementId·vPosition 값을 읽는다.
	struct VALTAN_ENTRY_NPC
	{
		string strPlacementId;
		float3_t vPosition{};
		// 성 내부 콜로세움 NPC이면 레이드 창 대신 콜로세움 확인을 연다.
		bool_t isColosseum = false;
	};

	// 서비스 NPC에 도착했을 때 MainApp에 요청할 창의 종류다.
	enum class NPC_SERVICE
	{
		REPAIR,
		SHOP
	};
	// 수리·상점 대상의 배치 ID, 월드 위치와 서비스 종류를 보관한다.
	// 상점 창에는 배치 ID도 전달해 어느 상인의 목록을 열지 구분한다.
	// Level_Bern.cpp의 CLevel_Bern::Update_ServiceNpcInteraction에서 strPlacementId·vPosition 값을 읽는다.
	struct SERVICE_NPC
	{
		string strPlacementId;
		float3_t vPosition{};
		NPC_SERVICE eService = NPC_SERVICE::REPAIR;
	};

	// 승선 카메라의 보간 중인 렌즈다. 거리·초점 높이는 미터, 각도는 도 단위다.
	// 줌 단계 인덱스는 별도 m_iShipZoomStep이 보관한다.
	// Level_Bern.cpp의 CLevel_Bern::Update_ShipCamera에서 distanceMeters·focusOffsetYMeters 값을 읽는다.
	struct SHIP_LENS final
	{
		f32_t distanceMeters = 0.f;
		f32_t pitchDegrees = 0.f;
		f32_t yawDegrees = 0.f;
		f32_t fovXDegrees = 60.f;
		f32_t focusOffsetYMeters = 0.f;
	};

private:
	// 카메라 생성과 복제된 플레이어 연결
	// Initialize가 Area의 카메라 프로필을 읽고 지정 Layer에 카메라를 준비한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize (areaId에 pEntry->pMapAreaId 전달)
	HRESULT Ready_Layer_Camera(const wstring_t& strLayerTag, const string& areaId);
	// 복제된 로컬 캐릭터를 추적 대상으로 연결한다. 아직 생성되지 않았으면 연결을 미룬다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Bind_CameraAndAwaitTransitionOrRestore
	bool_t Bind_CameraToLocalCharacter();
	// 승선 중에는 항구 정박 영역·휠 입력에 따라 항해 렌즈를 보간하고,
	// 하선하면 기존 맵 추적 프로필로 복귀한다. 시간 입력은 초 단위다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Update_ShipCamera(f32_t fTimeDelta);

	// 레이드·콜로세움 안내 NPC와 입장 응답
	// Area의 저작 문서에서 입장 안내 NPC의 배치 ID와 월드 위치를 수집한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize (areaId에 pEntry->pMapAreaId 전달)
	bool_t Ready_ValtanEntryNpcs(const string& areaId);
	// Update가 PlayerController보다 먼저 우클릭 광선으로 NPC를 찾는다.
	// 선택한 프레임의 일반 이동 입력을 억제하고 해당 NPC까지 접근을 요청한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Update_ValtanEntryInteraction();
	// 접근 중인 NPC와 캐릭터의 거리를 매 프레임 확인하고, 도착하면 입장 확인창을 연다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Advance_ValtanEntryWalk();
	// 파티 입장 투표의 복제 이벤트로 확인창을 열거나 닫는다.
	// 거절·시간 초과·취소이면 베른에 남고 서버 승인 없는 이동을 시작하지 않는다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Poll_RaidEntryVote();
	// 콜로세움 대기 상태를 소비한다. 서버의 참가 거절·대기 종료를 대기창에 반영한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Poll_ColosseumQueueState();

	// 강화·수리·상점·선박 NPC 접근
	// Area의 저작 문서에서 강화 NPC 슈미트의 월드 위치를 준비한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize (areaId에 pEntry->pMapAreaId 전달)
	bool_t Ready_ItemUpgradeNpc(const string& areaId);
	// 슈미트 선택을 별도로 판정하고, 일반 이동 입력과 겹치지 않게 접근을 요청한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Update_ItemUpgradeNpcInteraction();
	// 슈미트의 상호작용 범위에 도착하면 MainApp에 강화 창 열기를 요청한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Advance_ItemUpgradeNpcWalk();
	// Area의 수리 NPC와 아이템 카탈로그에 등록된 상인을 수집한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize (areaId에 pEntry->pMapAreaId 전달)
	bool_t Ready_ServiceNpcs(const string& areaId);
	// 우클릭으로 고른 서비스 NPC의 배치 ID를 기억하고 접근을 요청한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Update_ServiceNpcInteraction();
	// 도착하면 MainApp의 Open_RepairWindow 또는 Open_ShopWindow를 호출한다.
	// 대상 NPC나 로컬 캐릭터가 없어지면 접근 대기를 해제한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Advance_ServiceNpcWalk();
	// Area에서 활성화된 NPC_SHIP_ 계열 배치의 월드 위치를 모은다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize (areaId에 pEntry->pMapAreaId 전달)
	bool_t Ready_ShipNpcs(const string& areaId);
	// 선택한 선박 NPC까지 접근하도록 요청하고 목록의 대상 인덱스를 기억한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Update_ShipNpcInteraction();
	// 대상에 도착하면 MainApp에 선박 전용 탈것 창 열기를 요청한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Advance_ShipNpcWalk();

	// 플레이어 복원과 제품 안내
	// 우측 하단 버튼의 옵션 창 열기·캐릭터 선택 복귀 의도를 처리한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Update_SystemMenuButtons();
	// 선택 캐릭터에 보관한 인벤토리·재화·칭호 등의 복원을 요청한다.
	// 전송 성공 전까지 재시도하며, 성공한 요청은 중복 제출하지 않는다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Bind_CameraAndAwaitTransitionOrRestore
	void Try_Send_CharacterRestore();
	// 저작된 정박 트리거 위치에 안내 표식 이펙트를 준비·유지한다.
	// 상호작용 가능 여부와 G키의 실제 동작은 서버가 결정한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_AnchorMarker(f32_t fTimeDelta);
	// Level이 보관한 정박 표식을 중지하고 핸들과 배치 여부를 비운다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::~CLevel_Bern
	void Clear_AnchorMarker();

	// 입장 연출 준비·진행·종료
	// 프로세스 세션의 최초 베른 입장용 카메라 cue를 준비한다.
	// 문서 누락·검증 실패는 연출만 제외하고 Level 진입을 막지 않는다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
	bool_t Ready_EntranceCinematic();
	// 초 단위 시간을 누적해 카메라 cue를 샘플링한다. 연출이 카메라를 소유하는 동안
	// 기존 추적 비활성 계약으로 플레이어 명령을 제한하고 건너뛰기 입력도 처리한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update
	void Update_EntranceCinematic(f32_t fTimeDelta);
	// 연출의 카메라 소유를 끝내고 추적 대상·표시 상태를 복구한다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::~CLevel_Bern
	void End_EntranceCinematic();
	// 컷신의 거리 숨김·대상 geometry override를 종료하고 geometry preview를 AUTO로 되돌린다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update
	void Clear_EntranceGeometryOverrides();
	// 현재 Level·전환·카메라 상태를 검사해 재생 가능 여부와 이유를 반환한다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Request_DebugEntranceReplay
	bool_t Can_DebugEntranceReplay(string& outStatus) const;
	// F1의 재생 요청을 Update에서 소비하고 준비·재생 상태를 갱신한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update
	void Consume_DebugEntranceReplay();
#ifdef _DEBUG
	// Debug 전환 관찰과 입장창 미리보기
	// 저작 문서의 활성 전환 트리거를 관찰용 박스로 준비한다.
	bool_t Ready_DebugLevelChangeTriggers(const string& areaId);
	// O키로 NPC 접근 없이 입장창을 연다. 준비된 첫 NPC의 배치 ID를 사용하며,
	// ID가 없는 미리보기에서는 서버가 실제 입장 요청을 승인하지 않는다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Update_ValtanEntryDebugPreviewKey();
#endif

private:
	// 맵 배치·조명·이펙트 소유 상태
	// 맵 객체의 생성·제거를 맡는다. 네트워크 플레이어의 수명은 m_Replication이 관리한다.
	CMapAssetManager m_MapAssetManager;
#ifdef _DEBUG
	// 이 Area는 DeployProp 원본이 없어 내용은 비어 있다. 저작 대상 집합이 요구하는
	// 런타임 참조의 수명을 Level에 묶기 위해 보관한다.
	CDeployPropRuntime m_MapAuthoringDeploy;
#endif
	// 게시 조명과 편집 미리보기를 공유 참조한다. 프레임 provider도 참조할 수 있으므로
	// Level 종료 때 조명 문서를 Clear하지 않고 Level의 참조만 놓는다.
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightPresentation;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightAuthoringOverride;
	// 맵 이펙트는 Level 종료 때 Clear하고 해제한다. 조명 실패 알림은 반복 출력을 막는다.
	shared_ptr<CMapEffectPlayer> m_pMapEffectPlayer;
	bool_t m_bMapLightSubmissionFailureReported = false;

	// 추적 카메라와 적용 프로필
	// Layer와 카메라를 공유하고, 추적 대상은 weak_ptr로 보관해 캐릭터 수명을 연장하지 않는다.
	shared_ptr<CCamera_Free> m_pCamera = {nullptr};
	weak_ptr<CCharacter> m_pCameraTarget;
	ARENA_CAMERA_PROFILE m_FollowCameraProfile = CArenaCameraProfile::Default(ARENA_CAMERA_MAP::BERN);
	string m_strFollowCameraProfileStatus;

	// 서버 복제·제품 UI·플레이어 입력
	// 복제된 배우·상태와 이름표·말풍선·시스템 메뉴의 표시 상태를 보관한다.
	CClientReplication m_Replication;
	CWorldPlayerNameplateView m_PlayerNameplateView;
	CWorldPlayerChatBubbleView m_ChatBubbleView;
	CSystemMenuButtonsView m_SystemMenuButtons;
	// 캐릭터 선택으로 복귀 중이면 일반 갱신을 멈춰 연결 종료를 접속 손실로 오인하지 않는다.
	bool_t m_bReturningToCharacterSelect = false;
	// 복원 요청의 중복 전송을 막고, steady_clock 시각으로 응답 대기 제한을 검사한다.
	bool_t m_bCharacterRestoreSent = false;
	optional<std::chrono::steady_clock::time_point> m_CharacterRestoreStarted;
	// 이름표를 그릴 플레이어 뷰와 서버 명령 경계, 파티 UI, 입력 제어기를 Level 수명에 묶는다.
	vector<REPLICATED_PLAYER_VIEW> m_NameplatePlayers;
	shared_ptr<IPlayerCommandSink> m_pPlayerCommandSink;
	CPartyInteractionView m_PartyInteraction;
	CPlayerController m_PlayerController;

	// 레이드 안내 NPC·입장창·정박 안내
	// 저작 NPC 목록과 Level이 소유하는 입장 확인창이다.
	vector<VALTAN_ENTRY_NPC> m_ValtanEntryNpcs;
	unique_ptr<CRaidEntryPreviewView> m_pValtanEntryView;
	// 서버 상호작용 상태를 표시하는 G키 안내와 정박 표식 핸들이다.
	// 재시도 간격은 초 단위이며, 표식의 해제는 Clear_AnchorMarker가 담당한다.
	unique_ptr<CInteractKeyPromptView> m_pInteractPrompt;
	uint64_t m_iAnchorMarkerHandle = 0u;
	bool_t m_bAnchorMarkerPlaced = false;
	f32_t m_fAnchorMarkerRetrySeconds = 0.f;
	uint32_t m_iAnchorMarkerAttempts = 0u;
	// 접근 중인 NPC는 배치 ID로 다시 찾는다. 버튼 이전 상태는 클릭 시작을 판정하고,
	// 명령 sequence는 이 Level이 보내는 입장·투표·대기 요청을 구분한다.
	bool_t m_isWalkingToValtanEntryNpc = false;
	string m_strValtanEntryNpcPlacementId;
	bool_t m_wasRightMouseDownForNpcInteract = false;
	uint32_t m_iNextNpcEntryConfirmSequence = 1u;
	// Level이 시작한 베른 배경음만 종료 때 멈추기 위한 상태다.
	bool_t m_bBernBgmStarted = false;

	// 강화 NPC와 서비스 NPC 접근 상태
	// 슈미트의 준비 여부·월드 위치·접근 대기와 우클릭 이전 상태다.
	bool_t m_hasItemUpgradeNpc = false;
	float3_t m_vItemUpgradeNpcPosition{};
	bool_t m_isWalkingToItemUpgradeNpc = false;
	bool_t m_wasRightMouseDownForItemUpgradeNpcInteract = false;
	// 수리·상점 목록과 선택한 배치 ID를 보관한다. 도착하면 접근 대기를 해제하고 창 열기를 요청한다.
	vector<SERVICE_NPC> m_ServiceNpcs;
	bool_t m_isWalkingToServiceNpc = false;
	string m_strServiceNpcPlacementId;
	bool_t m_wasRightMouseDownForServiceNpcInteract = false;

	// 선박 NPC와 승선 렌즈 상태
	// 선박 NPC의 월드 위치 목록과 접근 대상 인덱스다. -1은 접근 대상이 없다는 뜻이다.
	vector<float3_t> m_ShipNpcPositions;
	int32_t m_iWalkingToShipNpc = -1;
	bool_t m_wasRightMouseDownForShipNpcInteract = false;
	// 승선 카메라의 활성 여부, 보간 렌즈, zoomSteps의 0부터 시작하는 단계, 정박 영역 상태다.
	bool_t m_bShipCameraActive = false;
	SHIP_LENS m_ShipLens{};
	uint32_t m_iShipZoomStep = 0u;
	bool_t m_bShipInAnchorVolume = false;

	// 입장 카메라 cue와 추적 복원 상태
	// 검증된 cue와 적용·완료·누적 시간, 건너뛰기 및 추적 복원 대기를 보관한다.
	// 복원할 Transform은 weak_ptr로 보관해 대상의 제거를 막지 않는다.
	VALTAN_CINEMATIC_CAMERA_CUE m_EntranceCameraCue;
	bool_t m_hasEntranceCameraCue = false;
	bool_t m_bEntranceCinematicApplied = false;
	bool_t m_bEntranceCinematicDone = false;
	f32_t m_fEntranceCinematicSeconds = 0.f;
	bool_t m_bEntranceRestoreFollowRequested = false;
	bool_t m_wasEscapeDownForEntranceSkip = false;
	weak_ptr<CTransform> m_pEntranceRestoreTarget;

	// 재생 요청과 Debug 저작 상태
	// 메인 스레드에서 F1 요청부터 컷신 종료까지 갱신하며 Debug·Release가 함께 사용한다.
	bool_t m_bDebugEntranceReplayRequested = false;
	bool_t m_bDebugEntranceReplayActive = false;
	string m_strDebugEntranceReplayStatus;
#ifdef _DEBUG
	// 관찰용 전환 박스와 맵 편집 활성 여부, 입장창 O키의 이전 입력 상태다.
	vector<shared_ptr<CTrigger_Box>> m_DebugLevelChangeTriggers;
	bool_t m_bMapAuthoringActive = false;
	bool_t m_wasODownForValtanEntryDebugPreview = false;
#endif

	// 현재 생성된 베른 Level의 비소유 주소다. 생성자에서 등록하고 해당 인스턴스 소멸 때 비운다.
	static CLevel_Bern* s_pActiveInstance;

private:
	// 공통 생명주기: 생성·소멸, 생성 진입점, 초기화와 프레임 처리
	// Create가 호출하며, 외부 조회에 사용할 현재 베른 Level 주소를 등록한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Create
	CLevel_Bern(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	// 입장 연출·정박 표식·맵 이펙트를 정리하고 조명 참조와 현재 Level 주소를 해제한다.
	virtual ~CLevel_Bern();
	// 진입 descriptor와 승인된 연결을 바탕으로 맵·카메라·복제·NPC 상호작용을 준비한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Create
	virtual HRESULT Initialize() override;
	// 레벨 전환 경로가 장치·컨텍스트로 생성한다. Initialize 실패는 nullptr로 반환한다.
	// 호출 위치 · LevelRegistry.cpp의 CreateBern
	static unique_ptr<CLevel_Bern> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
};

NS_END
