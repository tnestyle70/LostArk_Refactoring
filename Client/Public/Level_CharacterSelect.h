#pragma once

#include "Client_Defines.h"
#include "ArenaCameraProfile.h"
#include "ClientReplication.h"
#include "CharacterCatalog.h"
#include "ClassSelectionPresentation.h"
#include "DeployPropRuntime.h"
#include "Level.h"
#include "LobbyCommandService.h"
#include "MapLightPresentationRuntime.h"
#include "CustomizingCostumeDocument.h"
#include "EquipmentPresentationCatalog.h"
#include "EquipmentPresentationService.h"
#include "MapAssetManager.h"
#include "MapAuthoringHost.h"
#include "Network/SessionDiagnostic.h"
#include "Network/PacketType.h"
#include "PlayerController.h"

NS_BEGIN(Client)

class CCamera_Free;
class CCharacter;
class CLoading_Character;
class CCustomizingView;
class CUILayoutRuntime;
class CCharacterSelectArenaSpawnGate;
class CCharacterSelectShowcase;
class IPlayerCommandSink;
class IWorldEntityCommandSink;
class CMapLightPresentationRuntime;
class CMapEffectPlayer;

// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Load_ClassMovieCategories에서 classId·label 필드에 값을 기록한다.
// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Load_ClassMovieCategories에서 floorSourcePlacementId 값을 읽는다.
struct CHARACTER_SELECT_MOVIE_OPTION
{
	string id;
	string label;
	string floorSourcePlacementId;
	// 바닥 분류에 연결된 직업 무비가 없으면 빈 ID를 보관한다.
	string classId;
};

#ifdef _DEBUG
enum class CHARACTER_SELECT_FLOOR_ENVIRONMENT
{
	SOURCE_STAGE,
	CENTER_FLOOR
};

// LevelNavigationPanel.cpp의 DEVELOPER_ARENA_CONTROLS::Render_CharacterSelectFloor에서 id·label 값을 읽는다.
struct CHARACTER_SELECT_FLOOR_SWAP_OPTION
{
	string id;
	string label;
};

// LevelNavigationPanel.cpp의 DEVELOPER_ARENA_CONTROLS::Render_CharacterSelectFloor에서 environment·offsetMeters 필드에 값을 기록한다.
struct CHARACTER_SELECT_FLOOR_SWAP_SETTINGS
{
	// JSON 기준 오프셋에 더하는 화면 배치값이다. 내비게이션은 원래 배치를 사용한다.
	float3_t offsetMeters = {};
	f32_t yawDegrees = 0.f;
	CHARACTER_SELECT_FLOOR_ENVIRONMENT environment = CHARACTER_SELECT_FLOOR_ENVIRONMENT::SOURCE_STAGE;
	bool_t useShaderDefaultBrightness = false;
};
#endif

class CLevel_CharacterSelect final : public CLevel
#ifdef _DEBUG
	,
									 public IMapAuthoringHost
#endif
{
private:
	// 서버 연결·복귀를 정하는 축이다. 승인된 아레나는 화면에 관계없이 복제를 진행한다.
	enum class MODE
	{
		CONNECTING,
		SERVER_ARENA,
		RETURNING_TO_LOBBY
	};

	// 같은 아레나 안의 조작 화면이다. 시험에서만 캐릭터를 조작하며 생성창·무비가 이를 추가로 막는다.
	enum class CLASS_BROWSE_STAGE
	{
		CATEGORY,
		PREVIEW,
		TRIAL
	};

	enum class CLASS_PRESENTATION_PREPARATION_STATE
	{
		IDLE,
		WAITING_FOR_PRODUCT_EFFECTS,
		REGISTRATION_FAILURE_ISOLATED
	};

public:
	// 재정의하는 가상 함수 · CLevel::Update
	virtual void Update(f32_t fTimeDelta) override;
	// 재정의하는 가상 함수 · CLevel::Render
	virtual HRESULT Render() override;

	// 소유 객체의 m_ClassSelectionPresentation에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	CClassSelectionPresentation& Get_ClassSelectionPresentation();
	// 소유 객체의 m_ClassSelectionPresentation에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const CClassSelectionPresentation& Get_ClassSelectionPresentation() const
	{
		return m_ClassSelectionPresentation;
	}
	// 직접 호출 · CLevel_CharacterSelect::Render_ClassSelectMovieControls(Level_CharacterSelect.cpp)
	// m_strClassCinemaPreparationFailure가 비어 있는 경우 m_ClassSelectionPresentation.Get_Status()를 반환한다. 그 밖에는 m_strClassCinemaPreparationFailure를 반환한다.
	const string& Get_ClassCinematicStatus() const;

	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Ready_Lights
	bool_t Reload_MapLights();

	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::UpdateLightingPreview
	// preview 값을 m_pMapLightAuthoringOverride에 보관한다.
	void Set_MapLightAuthoringOverride(const shared_ptr<CMapLightPresentationRuntime>& preview);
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

private:
	// 현재 선택 모드의 단계가 확정된 뒤 버튼·외형·클래스 소개 카메라를 갱신한다.
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update
	void Update_MapPresentation(f32_t fTimeDelta);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update
	void Update_SelectionMode();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update
	void Update_SelectionButtons();
#ifdef _DEBUG
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update
	void Update_SelectionPanel();
#endif
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update
	void Update_ShowcasePresentation(f32_t fTimeDelta);

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	bool_t Load_ClassMovieCategories();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize (primaryAreaId에 entry->pMapAreaId 전달)
	bool_t Load_ClassCinematicBackgrounds(
		const string& primaryAreaId, const string& fallbackAreaId, const MAP_LOAD_SCOPE& loadScope);
	const string& Resolve_ClassCinematicBackgroundArea(const string& classId) const;
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Play_ClassCinematic
	bool_t Validate_ClassCinematicPlay(const string& classId);
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassList
	bool_t Reject_ClassCinematicRequest(string reason);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Validate_ClassCinematicPlay
	bool_t Check_ClassCinematicBackground(const string& classId, string& outFailure) const;
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Play_ClassCinematic
	void Update_ClassCinematicBackgroundVisibility();

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	HRESULT Ready_Lights();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	HRESULT Ready_Camera();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	HRESULT Ready_ServerGameplay();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Synchronize_LocalCharacter
	bool_t Bind_CameraTarget(const shared_ptr<CCharacter>& character);
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassList (index에 Entry.iSupportedClassIndex 전달)
	bool_t Request_ClassChange(size_t index);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	void Advance_ClassAssetPreparation();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	void Consume_ClassChangeResults();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	bool_t Advance_DeferredClassPresentation();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Enter_Stage
	bool_t Is_ClassPresentationPreparationPending() const;
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	bool_t Is_AuthoritativeClassReplacementPending() const;
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Request_ClassChange
	void Reset_RequestedClassEffectPreparation();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Return_ServerArenaToLobby
	void Reset_ClassPresentationPreparation();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Commit_ServerArena
	bool_t Synchronize_LocalCharacter();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_Connecting
	void Fail_ServerArena(const string& reason, LostArk::Shared::SESSION_DIAGNOSTIC_REASON diagnosticReason);
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_SelectionPanel
	void Leave_ServerArena();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Fail_ServerArena
	void Return_ServerArenaToLobby(const string& reason, const char_t* pTransitionSource);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_SelectionMode
	void Update_Connecting();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_SelectionMode
	void Update_ServerArena();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_Connecting
	bool_t Commit_ServerArena();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_SelectionPanel
	bool_t Request_SelectedArenaSpawn();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	void Advance_ArenaSpawnRequest();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Request_SelectedArenaSpawn (reason에 ProductDiagnostic.strStatus 전달)
	void Isolate_ValtanSpawnPreparationFailure(const string& reason, bool_t bTimedOut);
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	void Reset_ArenaSpawnRequest();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_Customizing
	void Open_CreateCharacterModal();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_CreateCharacterModalInput
	bool_t Confirm_CreateCharacter();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_CreateCharacterModalInput
	void Cancel_CreateCharacter();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	void Set_CreateCharacterModalVisible(bool_t visible);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update
	void Update_CreateCharacterModalInput();
	// 생성 버튼의 눌림으로 외형 편집을 열고, 편집 중에는 전용 카메라·머리 파츠를 적용한다. 결정과 뒤로 가기는 각각 닉네임 입력과 직업 목록으로 연결한다.
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update
	void Update_Customizing(f32_t fTimeDelta);
	// 외형 화면이 지정한 눈 위치·바라보는 점·시야각을 연출 카메라 override에 적용한다.
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_Customizing
	void Apply_CustomizingCameraPose();
	// 외형 편집 화면에는 검은 무대를 보여준다. 기존 아레나 배치는 잠시 숨겼다가 창이 닫히면 되돌린다.
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_Customizing
	void Open_Customizing();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_Customizing
	void Close_Customizing();
	// 선택한 시착 의상을 기존 장비 미리보기 경로로 적용하고, 최초 사용 시 필요한 두 문서를 준비한다.
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_Customizing
	void Apply_CustomizingCostume();
	// 헤어 그리드는 카탈로그의 HEAD 세트에 같은 장비 적용 경로를 사용한다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_Customizing
	void Apply_CustomizingHair();
	// 선택한 세트를 해당 슬롯에 반영한 뒤 충돌 세트를 제외하고 전체 착장을 다시 적용한다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Apply_CustomizingHair
	void Wear_CustomizingSet(const string& strSetId, const char_t* pWhat);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Apply_CustomizingCostume
	void Remove_CustomizingCostume(const vector<string>& SetIds);
	// 최초 시착에 필요한 의상 문서와 장비 카탈로그를 한 번 준비한다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_Customizing
	bool_t Ensure_EquipmentPresentation();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_SelectionPanel (eStage에 LOBBY_STAGE::VALTAN 전달)
	bool_t Enter_Stage(LOBBY_STAGE eStage);
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	bool_t Is_ProductPointerHovered() const;
	// 직업 목록의 펼침 행·썸네일과 ownerClass 패널은 레벨 Update에서 보임·배치·텍스처를 갱신한다. 실제 스프라이트 제출은 엔진 레이어가 맡는다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	void Update_ClassList();
	// 같은 레벨의 Render에서 목록 Update가 확정한 직업·분류를 읽고 제품 글꼴로 제목과 설명을 그린다.
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Render
	void Render_ClassListText();
	// 돌아가기·소환·소환 취소·생성 버튼의 hover와 클릭을 CUIInputRouter로 판정한다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	void Update_ArenaSpawnButtons();
	// 소개 화면의 미리보기·시험·생성 버튼을 갱신한다. 단계 전환은 동작이 연결된 버튼에서만 요청한다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	void Update_BrowseButtons();
	// 탐색 단계 변경 사유를 같은 로그에 남기기 위해 모든 전환이 이 함수를 거친다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassList (eStage에 CLASS_BROWSE_STAGE::CATEGORY 전달)
	void Set_BrowseStage(CLASS_BROWSE_STAGE eStage, const char* pReason);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update
	void Log_PresentationGate();
	// 생성 화면이 직업 목록을 가릴 때 이전 프레임 sprite와 버튼을 함께 숨긴다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassList
	void Hide_ClassList();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_SelectionButtons
	void Hide_ArenaSpawnButtons();

public:
	// 소환 버튼 글자는 제품 UI의 텍스트 단계에서 출력한다. UI 매니저는 활성 레벨에서 실제 버튼 배치를 읽는다.
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_ArenaSpawnLabels();
	// 소개 버튼이나 시험 배너가 보이는 단계에서 해당 글자를 출력한다.
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_BrowseLabels();
	// 닉네임 창은 외형 편집 위에서도 열리므로 소환 버튼 글자와 별도로 그린다.
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_CreateCharacterModalText();
	// 외형 화면에서 사용하는 제품 글꼴은 UI 텍스트 단계에 제출한다.
	// 호출 위치 · ClientUIFrame.cpp의 Render_LevelText
	void Render_CustomizingText();
	// 외형 편집이 화면을 소유하는 동안 공통 UI가 뒤쪽 전투 HUD를 숨긴다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Render
	bool_t Is_CustomizingOpen() const;
	// 대표 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Build_FrameSample
	// m_ClassSelectionPresentation.Is_Active에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_ClassCinematicActive() const
	{
		return m_ClassSelectionPresentation.Is_Active();
	}
	// 서버 아레나 안에서 선택 직업의 전체 모델과 정보 패널을 보여줄 때 전용 무대·프로필을 사용한다.
	// 대표 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Build_FrameSample
	bool_t Is_ClassShowcaseOpen() const
	{
		return MODE::SERVER_ARENA == m_eMode && CLASS_BROWSE_STAGE::PREVIEW == m_eBrowseStage &&
			   !Is_ClassCinematicActive() && !Is_CustomizingOpen() && !m_isCreateCharacterModalOpen;
	}
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_SelectionPanel
	bool_t Can_PlayClassCinematic() const;
	// 소유 객체의 m_ClassMovieOptions에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Update_EffectV1(AuthoringPreviewUpdate.cpp)
	const vector<CHARACTER_SELECT_MOVIE_OPTION>& Get_ClassMovieOptions() const
	{
		return m_ClassMovieOptions;
	}
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks 내부 람다
	// 이 객체에 저장된 m_iSelectedClassMovieCategory 값을 반환한다.
	size_t Get_SelectedClassMovieCategory() const
	{
		return m_iSelectedClassMovieCategory;
	}
	const string& Get_ClassMovieCategoryId() const;
	const string& Get_ClassMovieId() const;
	const string& Get_ClassMovieLabel() const;
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	bool_t Select_ClassMovieCategory(size_t index);
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	bool_t Select_ClassCinematic(CHARACTER_CLASS_ID characterClass);
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassList
	bool_t Play_ClassCinematic(const string& classId);
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor 내부 람다
	bool_t Play_ClassCinematicSelection(
		const string& classId,
		bool loop,
		const EFFECT_DOCUMENT_DESC& full,
		const EFFECT_DOCUMENT_DESC& selected,
		const vector<string>& drawElementIds,
		double startAgeMs,
		double endAgeMs,
		bool repeat,
		string& status);
	// F1은 구성과 관계없이 활성 레벨이 소유하는 무비 재생기를 제어한다.
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	static void Render_ClassSelectMovieControls();
	// 시험 외의 탐색·외형 편집·무비가 화면을 소유하면 컨트롤러와 전투 HUD 입력을 닫는다.
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_Bars
	bool_t Is_ProductPresentationOpen() const
	{
		return Is_CustomizingOpen() || Is_ClassCinematicActive() || CLASS_BROWSE_STAGE::TRIAL != m_eBrowseStage;
	}
	// 생성 화면이 열리면 목록 무대를 숨기고 닫히면 배치별 원래 가시성을 복구한다.
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ShowcasePresentation
	void Update_CustomizingStageVisibility();
	// 소개 단계는 카메라 override로 직업 전신을 비추고 단계가 끝날 때 소유권을 반환한다.
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update
	void Update_ClassShowcaseCamera();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Set_BrowseStage
	void End_ClassShowcaseCamera();
#ifdef _DEBUG
	// F1은 이번 프레임의 표시 여부만 전달한다. 입장·직업 변경은 이 레벨의 Update가 처리한다.
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameInput
	void Set_SelectionPanelVisible(bool_t visible)
	{
		m_bSelectionPanelVisible = visible;
	}

#endif
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	// s_pActiveInstance에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	static CLevel_CharacterSelect* Get_Active()
	{
		return s_pActiveInstance;
	}
	// 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Update_ClassShowcaseShadowFocus
	bool_t Try_GetClassShowcaseFocus(float3_t& outFocus) const;
	// 디버그 도구가 LV_LOBBY_CLASSSELECT_SL00의 실제 배치를 빌려 수정한다. 배치 수명은 레벨이 관리한다.
	CMapAssetManager& Get_MapAssetManager();
	// 소유 객체의 m_MapAssetManager에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const CMapAssetManager& Get_MapAssetManager() const
	{
		return m_MapAssetManager;
	}
	// 입장 복제로 생긴 로컬 플레이어를 정보창에서 읽는다. 스폰 전에는 비어 있다.
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 Lighting_LocalCharacter
	// m_Replication.Get_LocalCharacter에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CCharacter> Get_LocalCharacter() const
	{
		return m_Replication.Get_LocalCharacter();
	}
	// 정보창 초상은 외형 편집 중에는 시착 모델을, 그 밖에는 복제된 로컬 캐릭터를 사용한다.
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	shared_ptr<CCharacter> Get_CharacterInfoCharacter() const
	{
		return Is_CustomizingOpen() && nullptr != m_pActiveCharacter ? m_pActiveCharacter
																	 : m_Replication.Get_LocalCharacter();
	}
	// 제품·디버그 생성 버튼은 같은 레벨 요청을 남기고 외형 편집 Update가 한 번 소비한다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_BrowseButtons
	void Request_CreateCharacterButtonClick();
	// 제품 UI와 편집 도구는 레벨이 소유하는 같은 명령 컨트롤러를 사용한다.
	// 직접 호출 · CDevTool_Manager::Render_GuideAI(DeveloperToolFrame.cpp)
	CPlayerController& Get_DebugPlayerController();
	// F1의 자유 카메라 속도 조절은 레벨이 소유한 카메라에 적용한다.
	// 대표 호출 위치 · VehicleDebugPanel.cpp의 CurrentCamera
	shared_ptr<CCamera_Free> Get_DebugCamera() const
	{
		return m_pCamera;
	}
	// F1의 레벨 이동도 제품의 직업 선택·로비 입장 경로를 사용한다.
	// 호출 위치 · LevelNavigationPanel.cpp의 CDeveloperLevelNavigation::Request_ThroughLobby
	// Enter_Stage에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Submit_StageEntry(LOBBY_STAGE eStage);
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDeveloperLevelNavigation::Request_ThroughLobby(LevelNavigationPanel.cpp)
	const string& Get_NavigationStatus() const
	{
		return m_strStatus;
	}
#ifdef _DEBUG
	// 맵 도구는 이 레벨의 실제 맵 배치를 빌려 수정한다. 소유권은 레벨에 있다.
	// 직접 호출 · CMapTool::Render_WorkspaceBar(MapTool.cpp)
	CMapAssetManager& Get_AuthoringMapAssetManager() override
	{
		return m_MapAssetManager;
	}
	// 무비 배경도 레벨 소유다. 편집기는 Area ID를 고정해 직업 변경으로 다른 배치 목록을 건드리지 않는다.
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	CMapAssetManager* Find_ClassCinematicBackgroundMapAssets(const string& areaId);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	string Get_ClassCinematicBackgroundArea(const string& classId) const;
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
	// F1 이동 명령은 레벨 버튼과 같은 서비스를 통해 서버 승인과 레벨 전환을 요청한다.
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Initialize
	bool_t Debug_ReloadFloorSwapOptions();
	// 소유 객체의 m_FloorSwapOptions에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · DEVELOPER_ARENA_CONTROLS::Render_CharacterSelectFloor(LevelNavigationPanel.cpp)
	const vector<CHARACTER_SELECT_FLOOR_SWAP_OPTION>& Debug_GetFloorSwapOptions() const
	{
		return m_FloorSwapOptions;
	}
	// 호출 위치 · LevelNavigationPanel.cpp의 DEVELOPER_ARENA_CONTROLS::Render_CharacterSelectFloor
	bool_t Debug_ApplyFloorSwap(const string& optionId, const CHARACTER_SELECT_FLOOR_SWAP_SETTINGS& settings);
	// 호출 위치 · LevelNavigationPanel.cpp의 DEVELOPER_ARENA_CONTROLS::Render_CharacterSelectFloor
	bool_t Debug_ResetFloorSwap();
	// 소유 객체의 m_FloorSwapSelectedId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · DEVELOPER_ARENA_CONTROLS::Render_CharacterSelectFloor(LevelNavigationPanel.cpp)
	const string& Debug_GetFloorSwapSelectedId() const
	{
		return m_FloorSwapSelectedId;
	}
	// 소유 객체의 m_FloorSwapStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · DEVELOPER_ARENA_CONTROLS::Render_CharacterSelectFloor(LevelNavigationPanel.cpp)
	const string& Debug_GetFloorSwapStatus() const
	{
		return m_FloorSwapStatus;
	}
	// 소유 객체의 m_FloorSwapAppliedSettings에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · DEVELOPER_ARENA_CONTROLS::Render_CharacterSelectFloor(LevelNavigationPanel.cpp)
	const CHARACTER_SELECT_FLOOR_SWAP_SETTINGS& Debug_GetFloorSwapSettings() const
	{
		return m_FloorSwapAppliedSettings;
	}
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_SelectionPanel
	bool_t Debug_Request_KoukuSaydonArena();

	// 맵 저작 중에는 주 무대·무비 배경의 자체 이동을 쉬어 배치한 자세를 유지한다. 이 레벨에는 Deploy prop이 없다.
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringLevelIndex
	uint32_t Get_MapAuthoringLevelIndex() const override
	{
		return ETOUI(LEVEL::CHARACTER_SELECT);
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringLabel
	// 호출자가 이 항목을 구분하거나 표시할 때 사용하는 고정 문자열 "Character Select"를 반환한다.
	const char_t* Get_MapAuthoringLabel() const override
	{
		return "Character Select";
	}
	// 캐릭터 선택 레벨 맵 런타임이 보유한 카탈로그를 맵 저작 도구에 제공한다.
	// 가상 호출 경로 · IMapAuthoringHost::Get_MapAuthoringCatalog(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	const CMapAssetCatalog& Get_MapAuthoringCatalog() const override
	{
		return Get_MapAssetManager().Get_Catalog();
	}
	// 캐릭터 선택 레벨 맵 런타임의 수정 가능한 배치 목록을 반환해 현재 레벨의 실제 배치를 편집하게 한다.
	// 가상 호출 경로 · IMapAuthoringHost::Get_MapAuthoringPlacements(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	vector<MAP_RUNTIME_PLACED_ENTRY>& Get_MapAuthoringPlacements() override
	{
		return Get_MapAssetManager().Get_MutablePlacements();
	}
	// 현재 캐릭터 선택 레벨의 맵에서 저작에 사용할 렌더 배치 목록을 제공한다.
	// 가상 호출 경로 · IMapAuthoringHost::Get_MapAuthoringBatches(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	vector<MAP_RUNTIME_STATIC_BATCH_ENTRY>& Get_MapAuthoringBatches() override
	{
		return Get_MapAssetManager().Get_AuthoringBatches();
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Get_MapAuthoringDeployRuntime
	// 캐릭터 선택 레벨에서 맵 저작 도구가 제어할 배치 소품 런타임이 없음을 nullptr로 알린다.
	CDeployPropRuntime* Get_MapAuthoringDeployRuntime() override
	{
		return nullptr;
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Can_ChangeMapAuthoringStructure
	// Is_ClassCinematicActive 검사를 통과한 경우 false를 반환한다.
	bool_t Can_ChangeMapAuthoringStructure(string& outReason) const override
	{
		// 판단 1. 캐릭터 연출이 맵 객체를 사용하는 동안에는 그 객체의 구조를 바꾸지 않는다. 편집 가능 여부를 연출·미리보기 상태와 함께 판정한다.
		if (Is_ClassCinematicActive())
		{
			outReason = "Stop the class selection cinematic before editing map objects.";
			return false;
		}
		if (Is_CustomizingOpen() || m_isCustomizingStageHidden)
		{
			outReason =
				"Close character customization before editing map objects; the stage is hidden while it is open.";
			return false;
		}
		if (m_MapAssetManager.Has_DebugPlacementPreview())
		{
			outReason = "Restore the original central floor (F1 Floor Swap) before editing map objects.";
			return false;
		}
		return true;
	}
	// 재정의하는 가상 함수 · IMapAuthoringHost::Rebase_MapAuthoringSelfMotions
	// 저작 도구가 전달한 records를 캐릭터 선택 맵 런타임에 넘겨 배치 자체 모션의 기준을 다시 맞춘다.
	void Rebase_MapAuthoringSelfMotions(const vector<MAP_PLACEMENT_RECORD>& records) override
	{
		Get_MapAssetManager().Rebase_AuthoringSelfMotions(records);
	}
	// 맵 저작 모드 활성 상태를 기록하고 활성화 시에는 캐릭터 선택 연출 재생을 중지한다.
	void Set_MapAuthoringActive(bool_t active) override
	{
		// 판단 1. 가상 호출 경로 · IMapAuthoringHost::Set_MapAuthoringActive(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
		m_bMapAuthoringActive = active;
		if (active)
		{
			m_ClassSelectionPresentation.Stop();
		}
	}
	// 현재 레벨·D3D 컨텍스트와 맵 런타임 대상을 모아 월드 시퀀스 플레이어가 수정할 대상 집합으로 반환한다.
	// 가상 호출 경로 · IMapAuthoringHost::Make_MapAuthoringTargets(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	CWorldSequencePlayer::TARGET_SET Make_MapAuthoringTargets() override
	{
		CWorldSequencePlayer::TARGET_SET targets;
		targets.levelIndex = ETOUI(LEVEL::CHARACTER_SELECT);
		targets.pCatalog = &m_MapAssetManager.Get_Catalog();
		targets.pPlacements = &m_MapAssetManager.Get_MutablePlacements();
		targets.device = m_pDevice;
		targets.context = m_pContext;
		return targets;
	}
#endif

private:
	static constexpr auto SUPPORTED_CLASSES = CCharacterCatalog::CHARACTER_SELECT_CLASSES;

	// 다섯 시착 의상의 세트 ID, 파츠 카탈로그, 모델에 적용할 서비스를 함께 보관한다.
	CCustomizingCostumeDocument m_CostumeDocument{
		"lostark.customizing-costumes", "UI/Customizing/CustomizingCostumes.json", "costume"};
	CCustomizingCostumeDocument m_HairstyleDocument{
		"lostark.customizing-hairstyles", "UI/Customizing/CustomizingHairstyles.json", "hairstyle"};
	CEquipmentPresentationCatalog m_EquipmentCatalog;
	// 장비 미리보기 서비스는 레벨의 장치를 빌려 처음 사용할 때 만든다.
	unique_ptr<CEquipmentPresentationService> m_pEquipmentPresentation;
	bool_t m_isEquipmentPresentationLoaded = false;
	// 슬롯별 세트 ID를 모아 전체 착장을 적용한다. 머리만 변경해도 나머지 의상 선택을 보존한다.
	array<string, ETOI(EQUIPMENT_SLOT_ID::END)> m_CustomizingOutfit{};

	CMapAssetManager m_MapAssetManager;
	CClassSelectionPresentation m_ClassSelectionPresentation;
	// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Load_ClassCinematicBackgrounds에서 areaId·failure 필드에 값을 기록한다.
	// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Check_ClassCinematicBackground에서 failure 값을 읽는다.
	struct CLASS_CINEMA_BACKGROUND
	{
		string areaId;
		unique_ptr<CMapAssetManager> runtime;
		string failure;
	};
	vector<CLASS_CINEMA_BACKGROUND> m_ClassCinemaBackgrounds;
	// 레벨이 마지막으로 적용한 배경 영역이다. 새 배경을 설치하면 모두 숨긴 상태에서 시작한다.
	string m_strAppliedClassCinemaAreaId;
	string m_strClassCinemaFallbackAreaId;
	string m_strClassCinemaPreparationFailure;
	// 무비 카테고리 선택은 이번 세션의 편집 상태이며 서버가 승인한 직업과 별도로 유지한다.
	vector<CHARACTER_SELECT_MOVIE_OPTION> m_ClassMovieOptions;
	size_t m_iSelectedClassMovieCategory = 0;
	string m_strClassMovieCatalogFailure;
	string m_strClassMovieRequestFailure;
	// 이 맵에는 DeployProp 원본 쌍이 없다. 도구가 유효한 TARGET_SET을 빌릴 수 있도록 빈 소유 객체를 둔다.
	CDeployPropRuntime m_MapAuthoringDeploy;
#ifdef _DEBUG
	bool_t m_bMapAuthoringActive = false;
	// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ReloadFloorSwapOptions에서 optionId 필드에 값을 기록한다.
	struct FLOOR_SWAP_SOURCE_PAIR
	{
		string optionId;
		string floorSourcePlacementId;
		string starSourcePlacementId;
	};
	vector<CHARACTER_SELECT_FLOOR_SWAP_OPTION> m_FloorSwapOptions;
	vector<FLOOR_SWAP_SOURCE_PAIR> m_FloorSwapSources;
	string m_FloorSwapTargetSourceId;
	vector<string> m_FloorSwapHiddenSourceIds;
	uint64_t m_FloorSwapPreviewFloorId = 0u;
	uint64_t m_FloorSwapPreviewStarId = 0u;
	float3_t m_FloorSwapBaseOffset = {};
	// 별의 높이 여유값은 월드 단위로 적용하고 바닥 레이어는 유지한다.
	float3_t m_FloorSwapStarOffset = {};
	CHARACTER_SELECT_FLOOR_SWAP_SETTINGS m_FloorSwapAppliedSettings;
	string m_FloorSwapSelectedId;
	string m_FloorSwapStatus = "Floor swap options not loaded.";
#endif
	bool_t m_isCustomizingStageHidden = false;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightPresentation;
	shared_ptr<CMapEffectPlayer> m_pMapEffectPlayer;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightAuthoringOverride;
	bool_t m_bMapLightSubmissionFailureReported = false;
	unique_ptr<CUILayoutRuntime> m_pClassSelectView = {nullptr};
	unique_ptr<CCustomizingView> m_pCustomizingView;
	int32_t m_iExpandedCategory = -1;
	// 진입 시 직업 소개 화면을 열고, 시험 버튼을 선택한 뒤에만 캐릭터 조작·전투 HUD·소환 버튼을 허용한다.
	CLASS_BROWSE_STAGE m_eBrowseStage = CLASS_BROWSE_STAGE::PREVIEW;
	MODE m_eMode = MODE::CONNECTING;
	int32_t m_iLoggedPresentationOpen = -1;
	bool_t m_bShowcaseCameraActive = false;
	unique_ptr<CCharacterSelectShowcase> m_pClassShowcase;
	string m_strClassShowcaseFailure;
	size_t m_iSelectedClassIndex = 0;
	optional<size_t> m_iPendingClassIndex;
	optional<size_t> m_iRequestedClassIndex;
	optional<size_t> m_iPreparingClassIndex;
	unique_ptr<CLoading_Character> m_pClassAssetPreparation;
	optional<size_t> m_iRequestedClassEffectIndex;
	uint64_t m_iRequestedClassEffectRevision = 0u;
	vector<string> m_RequestedClassEffectTargets;
	uint32_t m_iNextClassChangeSequence = 1u;
	uint32_t m_iNextDespawnRequestSequence = 1u;
	uint32_t m_iNextKoukuArenaRequestSequence = 1u;
	uint32_t m_iPendingClassChangeSequence = 0u;
	CLASS_PRESENTATION_PREPARATION_STATE
	m_eClassPresentationPreparationState = CLASS_PRESENTATION_PREPARATION_STATE::IDLE;
	uint64_t m_iClassPresentationPreparationGeneration = 0u;
	LostArk::Shared::NET_ENTITY_ID m_iClassPresentationNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	CHARACTER_CLASS_ID m_eClassPresentationTargetClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	bool_t m_hasClassPresentationCommitAttempted = false;
	vector<string> m_ClassPresentationEffectTargets;
	string m_strClassPresentationPreparationFailure;
	string m_strClassPresentationCommitWarning;
	shared_ptr<CCharacter> m_pActiveCharacter = {nullptr};
	shared_ptr<CCamera_Free> m_pCamera = {nullptr};
	weak_ptr<CCharacter> m_pCameraTarget;
	ARENA_CAMERA_PROFILE m_FollowCameraProfile = CArenaCameraProfile::Default(ARENA_CAMERA_MAP::CHARACTER_SELECT);
	string m_strFollowCameraProfileStatus;
	CClientReplication m_Replication;
	shared_ptr<IPlayerCommandSink> m_pPlayerCommandSink;
	shared_ptr<IWorldEntityCommandSink> m_pWorldEntityCommandSink;
	CPlayerController m_PlayerController;
	std::chrono::steady_clock::time_point m_ConnectionDeadline{};
#ifdef _DEBUG
	bool_t m_bSelectionPanelVisible = false;
#endif
	std::chrono::steady_clock::time_point m_ClassChangeDeadline{};
	std::chrono::steady_clock::time_point m_ArenaSpawnRequestDeadline{};
	std::chrono::steady_clock::time_point m_ValtanPrewarmDeadline{};
	size_t m_iSelectedArenaSpawnIndex = 0;
	optional<size_t> m_iArenaSpawnIntentIndex;
	optional<size_t> m_iPendingArenaSpawnIndex;
	array<bool_t, 3> m_ArenaSpawnAccepted{};
	unique_ptr<CCharacterSelectArenaSpawnGate> m_pArenaSpawnGate;
	vector<string> m_ValtanEffectPreparationTargets;
	array<char_t, LostArk::Shared::MAX_NICKNAME_BYTES + 1u> m_NicknameDraft{};
	// 라우터가 넘긴 UTF-16 문자를 이 버퍼에서 편집하고 변경마다 생성 확인에 필요한 UTF-8 닉네임을 갱신한다.
	wstring_t m_NicknameDraftW;
	bool_t m_isCreateCharacterModalOpen = false;
	bool_t m_hasCreateCharacterButtonClick = false;
	// 승인된 월드 이동은 열린 소켓을 다음 레벨로 인계한다. 일반 복귀와 실패에서는 현재 레벨이 연결을 닫는다.
	bool_t m_preserveServerConnectionForTransfer = false;
	string m_strStatus = "Waiting for the Lobby-approved Server character.";
	static CLevel_CharacterSelect* s_pActiveInstance;

private:
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Create
	CLevel_CharacterSelect(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CLevel_CharacterSelect();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Create
	virtual HRESULT Initialize() override;
	// 호출 위치 · LevelRegistry.cpp의 CreateCharacterSelect
	static unique_ptr<CLevel_CharacterSelect> Create(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
};

NS_END
