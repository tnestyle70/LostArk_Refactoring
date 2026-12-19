#pragma once

#include "Client_Defines.h"
#include "ClientReplication.h"
#include "DeployPropRuntime.h"
#include "Level.h"
#include "ILevelWorldPresentation.h"
#include "MapAssetManager.h"
#include "PlayerController.h"
#include "PartyInteractionView.h"
#include "WorldPlayerNameplateView.h"
#include "WorldPlayerChatBubbleView.h"

NS_BEGIN(Client)

class CCamera_Free;
class CCharacter;
class CMapLightPresentationRuntime;
class IPlayerCommandSink;
class CMaharakaWaterpangPresentation;
class CInteractKeyPromptView;
class CColosseumIntroCutscene;
class CColosseumMatchStart;
class CRaidEntryPreviewView;
class CColosseumLoadingView;
class CColosseumMatchView;

class CLevel_Development final : public CLevel, public ILevelWorldPresentation
{
public:
	// 재정의하는 가상 함수 · CLevel::Update
	virtual void Update(f32_t fTimeDelta) override;
	// 재정의하는 가상 함수 · CLevel::Render
	virtual HRESULT Render() override;

	// 현재 Development·수련장 또는 마하라카 레벨 인스턴스가 기존 카메라를 제공한다.
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Stop (level에 LEVEL::MAHARAKA 전달)
	static CLevel_Development* Get_Active(LEVEL level)
	{
		return s_pActiveInstance && s_pActiveInstance->m_eLevel == level ? s_pActiveInstance : nullptr;
	}
	// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls
	// m_pCamera.lock에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CCamera_Free> Get_DebugCamera() const
	{
		return m_pCamera.lock();
	}
	// 제품 UI는 기존 타입별 컨트롤러와 서버에서 복제한 표식 스냅샷을 빌려 사용한다.
	// 직접 호출 · CPlayerUIInput::Find_ActivePlayerController(PlayerUIInput.cpp)
	CPlayerController& Get_PlayerController();
	// 소유 객체의 m_Replication에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 직접 호출 · CDevTool_Manager::Render_ColosseumAI(DeveloperToolFrame.cpp)
	CClientReplication& Get_Replication();
	// 소유 객체의 m_pPlayerCommandSink에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Find_InventoryCommandSink(PlayerUIInput.cpp)
	const shared_ptr<IPlayerCommandSink>& Get_PlayerCommandSink() const
	{
		return m_pPlayerCommandSink;
	}
	// 개발 레벨의 복제 상태에 저장된 서버 파티 로스터를 조회한다.
	const LostArk::Shared::S2C_PARTY_ROSTER& Get_PartyRoster() const
	{
		return m_Replication.Get_PartyRoster();
	}
	// 개발 레벨의 복제 상태에서 서버가 알려 준 플레이어 체력 정보를 얻는다.
	const CReplicatedPlayerHealth& Get_PlayerHealth() const
	{
		return m_Replication.Get_PlayerHealth();
	}
	// 개발 레벨이 받은 채팅을 복제 상태에서 꺼내 호출자의 lines 목록에 전달한다.
	void Drain_ChatLines(vector<CClientReplication::CHAT_LINE>& lines);
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_PartyInviteText();
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_TravelModalText();
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Is_EscapeOwnedElsewhere
	bool_t Is_TravelModalOpen() const;
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap
	// 입력 outSnapshot를 m_Replication.Collect_MinimapMarkers에 전달한다.
	void Collect_MinimapMarkers(CClientReplication::MINIMAP_MARKER_SNAPSHOT& outSnapshot) const;
	// 마하라카에서만 쿠크·발탄과 같은 방식으로 각 점프(movePlayer) 트리거 박스에 표식을 표시한다.
	// 재정의하는 가상 함수 · ILevelWorldPresentation::Submit_WorldPresentation
	void Submit_WorldPresentation(const string& profileId) override;
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Submit_WorldPresentation
	void Submit_TriggerMarkers();
	// 콜로세움 입장 직후부터 경기 도입 연출이 페이드아웃을 마칠 때까지 true다.
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Render
	bool_t Is_ColosseumIntroActive() const;
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Submit_Portraits
	void Submit_ColosseumLoadingPortraits();
	// 콜로세움의 F1 Developer Tools에서 경기 도입 연출을 다시 재생한다.
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	static void Render_ColosseumIntroControls();
#ifdef _DEBUG
	// 마하라카 맵은 레벨이 계속 소유하고 호출부는 해당 맵을 빌려 사용한다.
	// 직접 호출 · CEffectAuthoringSequencer::Select_MaharakaWorldEffect(EffectAuthoringSequencer.cpp)
	CMapAssetManager& Get_AuthoringMapAssetManager()
	{
		return m_MapAssetManager;
	}
	// 소유 객체의 m_WaterpangDeploy에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 직접 호출 · CEffectAuthoringSequencer::Select_MaharakaWorldEffect(EffectAuthoringSequencer.cpp)
	CDeployPropRuntime& Get_MapAuthoringDeploy()
	{
		return m_WaterpangDeploy;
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
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Apply_RuntimeAuthoringActive
	void Set_MapAuthoringActive(bool_t active);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Stop
	void Set_WaterpangEffectAuthoringActive(bool_t active);
	// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls
	// m_Replication.Get_LocalCharacter에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CCharacter> Get_DebugLocalCharacter() const
	{
		return m_Replication.Get_LocalCharacter();
	}
	// F1의 워터팡 패턴 강제 실행은 레벨의 명령 제출 경로로 타입이 지정된 서버 요청을 보낸다.
	// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls (반환값을 waterpangSink에 저장)
	shared_ptr<IPlayerCommandSink> Get_DebugCommandSink() const
	{
		return m_pPlayerCommandSink;
	}
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Runtime_AuthoringTargets 내부 람다
	// m_Replication.Find_NpcPlacement에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CActorObject> Find_MapAuthoringNpc(const string& placementId) const
	{
		return m_Replication.Find_NpcPlacement(placementId);
	}
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Rebase_RuntimeMotions
	// 개발 레벨에서 저작 도구가 전달한 배치 기록을 맵 런타임에 넘겨 자체 모션의 기준을 다시 잡는다.
	void Rebase_MapAuthoringSelfMotions(const vector<MAP_PLACEMENT_RECORD>& records)
	{
		m_MapAssetManager.Rebase_AuthoringSelfMotions(records);
	}
#endif

private:
	// 전용 맵 편집은 Update에서 반환한다. 서버 월드는 키 입력과 관계없이 복제를 처리하며 마하라카는 맵 시계도 진행한다.
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update
	void Update_MaharakaMap(f32_t fTimeDelta);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update
	bool Update_Replication();
	// 수련장은 Controller로, 섬·경기는 여행·파티와 전용 연출을 처리한 뒤 허용된 명령만 Controller로 보낸다.
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update
	void Update_InteractionsAndController(f32_t fTimeDelta);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_InteractionsAndController
	bool_t Update_TravelAndPartyInput(const shared_ptr<CCamera_Free>& camera, bool_t editing, f32_t delta);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_InteractionsAndController
	void Update_WaterpangPresentation(f32_t dt, bool_t editing);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_InteractionsAndController
	bool_t Can_ControlPlayer(const shared_ptr<CCamera_Free>& camera) const;

	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	HRESULT Ready_Lights();
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	HRESULT Ready_Camera(const wstring_t& strLayerTag);
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_InteractionsAndController
	bool_t Bind_CameraToLocalCharacter();
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_InteractionsAndController
	void Update_ColosseumMatch(f32_t deltaSeconds);

private:
	// 인스턴스가 실행할 레지스트리 항목이다. 맵 편집기는 DEVELOPMENT에서만 열 수 있다.
	LEVEL m_eLevel = LEVEL::DEVELOPMENT;
	CMapAssetManager m_MapAssetManager;
	CDeployPropRuntime m_WaterpangDeploy;
#ifdef _DEBUG
	bool_t m_bMapAuthoringActive = false;
	bool_t m_bWaterpangEffectAuthoringActive = false;
#endif
	// F1 직접 입장은 두 빌드 모두 실제 경기를 생성하지 않는다. 대기열로 입장한 경기는 준비 완료를 기다린다.
	bool_t m_bColosseumPreview = false;
	// 마하라카는 매 프레임 게시 문서에 있는 섬의 원본 조명을 제출한다.
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightPresentation;
	bool_t m_bMapLightSubmissionFailureReported = false;
	bool_t m_isMapEditorWorkspace = false;
	weak_ptr<CCamera_Free> m_pCamera;
	weak_ptr<CCharacter> m_pCameraTarget;
	CClientReplication m_Replication;
	shared_ptr<IPlayerCommandSink> m_pPlayerCommandSink;
	CPlayerController m_PlayerController;
	CPartyInteractionView m_PartyInteraction;
	CWorldPlayerNameplateView m_PlayerNameplateView;
	CWorldPlayerChatBubbleView m_ChatBubbleView;
	vector<REPLICATED_PLAYER_VIEW> m_NameplatePlayers;
	unique_ptr<CRaidEntryPreviewView> m_TravelEntryView;
	uint32_t m_iNextTravelVoteSequence = 1u;
	unique_ptr<CMaharakaWaterpangPresentation> m_Waterpang;
	unique_ptr<CInteractKeyPromptView> m_InteractPrompt;
	unique_ptr<CColosseumIntroCutscene> m_ColosseumIntro;
	// 콜로세움에서 도입 연출이 끝난 뒤 표시할 카운트다운 배너와 게이트다.
	unique_ptr<CColosseumMatchStart> m_ColosseumMatchStart;
	unique_ptr<CColosseumLoadingView> m_ColosseumLoading;
	unique_ptr<CColosseumMatchView> m_ColosseumMatchView;
	// 이 레벨이 준비 완료를 송신한 경기 ID다. 같은 경기에는 한 번만 보내고 송신 실패는 다음 프레임에 재시도한다.
	uint64_t m_iColosseumReadyMatch = 0u;
	uint64_t m_iColosseumLoadingStartedMs = 0u;
	// 마하라카 전용 표식이다. 게시된 뷰어 월드 문서에서 활성 상태이며 동작이 movePlayer 하나인 트리거마다
	// 박스 중심에 effect.world.move_destination을 하나 둔다.
	// Level_Development.cpp의 CLevel_Development::Submit_TriggerMarkers에서 active·iHandleValue 필드에 값을 기록한다.
	// Level_Development.cpp의 CLevel_Development::Submit_TriggerMarkers에서 iHandleValue·placementId 값을 읽는다.
	struct TRIGGER_MARKER final
	{
		string placementId;
		uint64_t iHandleValue = 0u;
		float4x4_t rootWorld{};
		f32_t seconds = 0.f;
		bool_t started = false;
		bool_t clockStarted = false;
		bool_t active = false;
		bool_t retired = false;
	};
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize (pAreaId에 pEntry->pMapAreaId 전달)
	bool_t Load_TriggerMarkers(const char* pAreaId);
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::~CLevel_Development
	void Clear_TriggerMarkers();
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_MaharakaMap
	void Update_TriggerMarkerClocks(f32_t deltaSeconds);
	vector<TRIGGER_MARKER> m_TriggerMarkers;
	static CLevel_Development* s_pActiveInstance;

private:
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Create
	CLevel_Development(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, LEVEL eLevel);

public:
	virtual ~CLevel_Development();
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Create
	virtual HRESULT Initialize() override;
	// 대표 호출 위치 · LevelRegistry.cpp의 CreateMaharaka (eLevel에 LEVEL::MAHARAKA 전달)
	static unique_ptr<CLevel_Development> Create(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, LEVEL eLevel = LEVEL::DEVELOPMENT);
};

NS_END
