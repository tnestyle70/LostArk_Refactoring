#include <WinSock2.h>
#include "Client_StdDefines.h"
#include <dinput.h>
#include "imgui.h"
#include "UITextOcclusion.h"
#include <DirectXColors.h>
#include "Level_Bern.h"
#include "BernEntrance.h"
#include "ActorCatalog.h"
#include "Camera_Free.h"
#include "CombatHUDViewModel.h"
#include "EffectFailureDiagnostic.h"
#include "Effect_Presentation.h"
#include "InteractKeyPromptView.h"
#include "Character.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "HUDRuntimeView.h"
#include "ItemCatalog.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"
#include "LevelRegistry.h"
#include "LevelTransitionService.h"
#include "CharacterRoster.h"
#include "CharacterSelectionState.h"
#include "ClientWindowDisplay.h"
#include "ClientUIManager.h"
#include "MapLightPresentationRuntime.h"
#include "MapEffectPlayer.h"
#include "NetworkManager.h"
#include "NetworkPlayerCommandSink.h"
#include "PlayerCommandSink.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "Transform.h"
#include "Trigger_Box.h"
#include "ValtanCinematicCameraController.h"
#include "WorldGameplayDocument.h"
#include <cfloat>

using namespace Client::BernEntrance;

using namespace LostArk::Shared;

NS_BEGIN(Client::BernEntrance)
bool_t s_hasPresentedBernEntranceThisSession = false;

optional<f32_t> s_bernEntranceFovYOverride = 35.f;

// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_EntranceStableId(const string& value)
{
	return !value.empty() && value.size() <= 128u &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const char_t character)
			   {
				   return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
						  (character >= '0' && character <= '9') || '_' == character || '-' == character ||
						  '.' == character;
			   });
}

bool_t Is_ExactEntranceObject(const DATA_JSON_VALUE& value, const initializer_list<const char_t*> keys)
{
	// 판단 1. keys의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
	if (!value.Is_Object() || value.Get_Object().size() != keys.size())
	{
		return false;
	}

	return std::all_of(
		keys.begin(),
		keys.end(),
		[&value](const char_t* key)
		{
			return nullptr != value.Find(key);
		});
}

// JSON 항목에서 문자열 값을 읽어 outValue에 기록한다.
bool_t Read_EntranceString(const DATA_JSON_VALUE& parent, const char_t* key, string& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String() || value->Get_String().empty())
	{
		return false;
	}

	outValue = value->Get_String();

	return true;
}

// JSON 숫자가 실수 표기로 저장된 경우에는 정수 입력으로 받아들이지 않는다. 검사한 결과를 outValue에 전달한다.
bool_t Read_EntranceUnsigned(
	const DATA_JSON_VALUE& parent, const char_t* key, const uint32_t maximum, uint32_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || value->Was_FloatingPointToken())
	{
		return false;
	}

	const double number = value->Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > static_cast<double>(maximum) || std::floor(number) != number)
	{
		return false;
	}

	outValue = static_cast<uint32_t>(number);

	return true;
}

// JSON 항목에서 숫자 값을 읽어 components[index]에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool_t Read_EntranceFloat3(const DATA_JSON_VALUE& parent, const char_t* key, float3_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 3u != value->Get_Array().size())
	{
		return false;
	}

	f32_t components[3]{};

	for (size_t index = 0u; index < 3u; ++index)
	{
		const DATA_JSON_VALUE& component = value->Get_Array()[index];

		if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
			std::abs(component.Get_Number()) > BERN_ENTRANCE_MAX_WORLD_COORDINATE)
		{
			return false;
		}

		components[index] = static_cast<f32_t>(component.Get_Number());
	}

	outValue = float3_t(components[0], components[1], components[2]);

	return true;
}

bool_t Parse_BernEntranceCamera(
	const std::filesystem::path& path, VALTAN_CINEMATIC_CAMERA_CUE& outCue, string& outStatus)
{
	ifstream input(path, std::ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (path.empty() || !input.is_open())
	{
		outStatus = "entrance camera document is unreadable";
		return false;
	}

	ostringstream buffer;
	buffer << input.rdbuf();

	if (input.bad())
	{
		outStatus = "entrance camera document read failed";
		return false;
	}

	DATA_JSON_VALUE root;
	string parseError;
	DATA_JSON_PARSE_LIMITS limits{};
	limits.iMaximumBytes = 256u * 1024u;
	limits.iMaximumDepth = 16u;
	limits.iMaximumValues = 4096u;

	if (!CDataJson::Parse(buffer.str(), root, parseError, limits))
	{
		outStatus = "entrance camera parse failed: " + parseError;
		return false;
	}

	if (!Is_ExactEntranceObject(root, {"schema", "formatVersion", "levelId", "provenance", "cue"}))
	{
		outStatus = "entrance camera root has unexpected properties";
		return false;
	}

	string schema;
	string levelId;
	string provenance;
	uint32_t formatVersion = 0u;

	if (!Read_EntranceString(root, "schema", schema) || BERN_ENTRANCE_CAMERA_SCHEMA != schema ||
		!Read_EntranceUnsigned(root, "formatVersion", BERN_ENTRANCE_CAMERA_FORMAT_VERSION, formatVersion) ||
		BERN_ENTRANCE_CAMERA_FORMAT_VERSION != formatVersion || !Read_EntranceString(root, "levelId", levelId) ||
		"BERN" != levelId || !Read_EntranceString(root, "provenance", provenance) || "PROJECT_AUTHORED" != provenance)
	{
		outStatus = "entrance camera header is invalid";
		return false;
	}

	const DATA_JSON_VALUE* cueValue = root.Find("cue");

	// 판단 2. cueValue의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == cueValue ||
		!Is_ExactEntranceObject(
			*cueValue,
			{"cueId", "durationMs", "interpolation", "easing", "shakeAmplitude", "shakeDurationMs", "keyframes"}))
	{
		outStatus = "entrance camera cue has unexpected properties";
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_CUE cue;
	string interpolation;
	string easing;

	if (!Read_EntranceString(*cueValue, "cueId", cue.strCueId) || !Is_EntranceStableId(cue.strCueId) ||
		!Read_EntranceUnsigned(*cueValue, "durationMs", BERN_ENTRANCE_MAX_DURATION_MS, cue.iDurationMs) ||
		0u == cue.iDurationMs || !Read_EntranceString(*cueValue, "interpolation", interpolation) ||
		!Read_EntranceString(*cueValue, "easing", easing))
	{
		outStatus = "entrance camera cue identity is invalid";
		return false;
	}

	if ("LINEAR" == interpolation)
	{
		cue.eInterpolation = VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR;
	}
	else if ("CATMULL_ROM" == interpolation)
	{
		cue.eInterpolation = VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM;
	}
	else
	{
		outStatus = "entrance camera interpolation is unsupported";
		return false;
	}

	if ("LINEAR" == easing)
	{
		cue.eEasing = VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
	}
	else if ("SMOOTHSTEP" == easing)
	{
		cue.eEasing = VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP;
	}
	else if ("HOLD" == easing)
	{
		cue.eEasing = VALTAN_CINEMATIC_CAMERA_EASING::HOLD;
	}
	else
	{
		outStatus = "entrance camera easing is unsupported";
		return false;
	}

	const DATA_JSON_VALUE* amplitude = cueValue->Find("shakeAmplitude");

	// 판단 3. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 amplitude의 JSON 형식을 먼저 확인한다.
	if (nullptr == amplitude || !amplitude->Is_Number() || !std::isfinite(amplitude->Get_Number()) ||
		amplitude->Get_Number() < 0.0 ||
		amplitude->Get_Number() > static_cast<double>(BERN_ENTRANCE_MAX_SHAKE_AMPLITUDE) ||
		!Read_EntranceUnsigned(*cueValue, "shakeDurationMs", BERN_ENTRANCE_MAX_SHAKE_DURATION_MS, cue.iShakeDurationMs))
	{
		outStatus = "entrance camera shake is invalid";
		return false;
	}

	cue.fShakeAmplitude = static_cast<f32_t>(amplitude->Get_Number());

	if ((cue.fShakeAmplitude > 0.f) != (0u != cue.iShakeDurationMs) || cue.iShakeDurationMs > cue.iDurationMs)
	{
		outStatus = "entrance camera shake pair is invalid";
		return false;
	}

	const DATA_JSON_VALUE* keyframes = cueValue->Find("keyframes");

	if (nullptr == keyframes || !keyframes->Is_Array() || keyframes->Get_Array().size() < 2u ||
		keyframes->Get_Array().size() > BERN_ENTRANCE_MAX_KEYFRAME_COUNT)
	{
		outStatus = "entrance camera keyframe array is invalid";
		return false;
	}

	unordered_set<string> sceneIds;
	uint32_t previousTime = 0u;

	for (size_t index = 0u; index < keyframes->Get_Array().size(); ++index)
	{
		const DATA_JSON_VALUE& keyframeValue = keyframes->Get_Array()[index];

		if (!Is_ExactEntranceObject(keyframeValue, {"sceneId", "timeMs", "eye", "lookAt", "fovYDegrees"}))
		{
			outStatus = "entrance camera keyframe has unexpected properties";
			return false;
		}

		VALTAN_CINEMATIC_CAMERA_KEYFRAME keyframe;
		const DATA_JSON_VALUE* fov = keyframeValue.Find("fovYDegrees");

		// 실패 조건 1. 베른 입장 카메라 키가 어느 장면과 시각에 속하는지 확인한다.
		// 실패 조건 2. 위치·방향 등 자세 자료도 해석할 수 있어야 그 키를 다음 프레임의 보간에 사용할 수 있다.
		if (!Read_EntranceString(keyframeValue, "sceneId", keyframe.strSceneId) ||
			!Is_EntranceStableId(keyframe.strSceneId) || !sceneIds.insert(keyframe.strSceneId).second ||
			!Read_EntranceUnsigned(keyframeValue, "timeMs", cue.iDurationMs, keyframe.iTimeMs) ||
			!Read_EntranceFloat3(keyframeValue, "eye", keyframe.vEye) ||
			!Read_EntranceFloat3(keyframeValue, "lookAt", keyframe.vLookAt) || nullptr == fov || !fov->Is_Number() ||
			!std::isfinite(fov->Get_Number()) || fov->Get_Number() < 10.0 || fov->Get_Number() > 120.0 ||
			(0u == index && 0u != keyframe.iTimeMs) || (index > 0u && keyframe.iTimeMs <= previousTime))
		{
			outStatus = "entrance camera keyframe is invalid";
			return false;
		}

		keyframe.fFovYDegrees = static_cast<f32_t>(fov->Get_Number());

		const vector_t eye = XMLoadFloat3(&keyframe.vEye);
		const vector_t lookAt = XMLoadFloat3(&keyframe.vLookAt);

		// 판단 4. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
		if (XMVectorGetX(XMVector3LengthSq(lookAt - eye)) <= 0.000001f)
		{
			outStatus = "entrance camera eye and lookAt must differ";
			return false;
		}

		previousTime = keyframe.iTimeMs;
		cue.Keyframes.push_back(keyframe);
	}

	if (previousTime != cue.iDurationMs)
	{
		outStatus = "entrance camera final keyframe must match cue duration";
		return false;
	}

	outCue = std::move(cue);
	outStatus = "entrance camera cue is ready";

	return true;
}
NS_END

CLevel_Bern* CLevel_Bern::s_pActiveInstance = nullptr;

NS_BEGIN(Client)
CLevel_Bern::CLevel_Bern(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext) : CLevel{pDevice, pContext}
{
	s_pActiveInstance = this;
}

NS_END

#ifdef _DEBUG
bool_t CLevel_Bern::Can_ChangeMapAuthoringStructure(string& outReason) const
{
	if (m_bEntranceCinematicApplied || m_MapAssetManager.Has_DebugPlacementPreview())
	{
		outReason = "Wait for the entrance cinematic or restore the map preview before editing Bern objects.";
		return false;
	}

	return true;
}

// 가상 호출 경로 · IMapAuthoringHost::Make_MapAuthoringTargets(MapAuthoringHost.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
CWorldSequencePlayer::TARGET_SET CLevel_Bern::Make_MapAuthoringTargets()
{
	CWorldSequencePlayer::TARGET_SET targets;
	targets.levelIndex = ETOUI(LEVEL::BERN);
	targets.pCatalog = &m_MapAssetManager.Get_Catalog();
	targets.pPlacements = &m_MapAssetManager.Get_MutablePlacements();
	// 베른은 Deploy 원본 쌍을 선언하지 않으므로 레벨이 기존에 소유한 빈 Deploy 컨테이너를 사용한다.
	targets.pDeployRuntime = &m_MapAuthoringDeploy;
	targets.device = m_pDevice;
	targets.context = m_pContext;

	return targets;
}
#endif

NS_BEGIN(Client)
void CLevel_Bern::Update(f32_t fTimeDelta)
{
	__super::Update(fTimeDelta);
	m_MapAssetManager.Advance_StaticBatchFrame(fTimeDelta);

	// 판단 1. 캐릭터 선택 복귀·서버 월드 이동·복구가 요청되면 이전 베른의 맵 연출·입력까지 진행하지 않는다.
	if (m_bReturningToCharacterSelect)
	{
		Clear_EntranceGeometryOverrides();
		return;
	}

	if (SERVER_WORLD_TRANSFER_PUMP_RESULT::NONE !=
		CLevelTransitionService::Pump_ServerApprovedWorldTransfer(LEVEL::BERN))
	{
		Clear_EntranceGeometryOverrides();
		return;
	}

	Update_MapPresentation(fTimeDelta);

	if (!Update_Replication())
	{
		return;
	}

	if (!Bind_CameraAndAwaitTransitionOrRestore())
	{
		return;
	}

	// F1 렌더 도중 카메라를 바꾸지 않고, Debug/Release 모두 이 Level 갱신 경계에서 요청을 소비한다.
	Consume_DebugEntranceReplay();
	Update_EntranceCinematic(fTimeDelta);
	Update_InteractionsAndController(fTimeDelta);
}

HRESULT CLevel_Bern::Render()
{
	if (FAILED(__super::Render()))
	{
		return E_FAIL;
	}

	m_PlayerNameplateView.Render(m_NameplatePlayers, &m_Replication.Get_PartyRoster());
	m_ChatBubbleView.Render(m_Replication, m_NameplatePlayers);

	// 판단 1. m_pInteractPrompt의 참조를 얻은 경우에만 멤버 Render_Text에 접근한다.
	if (nullptr != m_pInteractPrompt)
	{
		m_pInteractPrompt->Render_Text();
	}

#ifdef _DEBUG
	CClientWindowDisplay::Update_DebugWindowTitle(TEXT("Bern Castle Network Player Test"));
#endif

	return S_OK;
}

void CLevel_Bern::Render_PartyInviteText()
{
	m_PartyInteraction.Render_InvitePopupText();
	m_PartyInteraction.Render_ContextMenuText();
}

void CLevel_Bern::Render_SystemMenuText()
{
	m_SystemMenuButtons.Render_Text();
}

void CLevel_Bern::Set_MapLightAuthoringOverride(const shared_ptr<CMapLightPresentationRuntime>& preview)
{
	// 판단 1. MainApp이 같은 preview를 매 프레임 전달해도 실패 로그를 반복하지 않는다.
	if (m_pMapLightAuthoringOverride == preview)
	{
		return;
	}

	m_pMapLightAuthoringOverride = preview;
	m_bMapLightSubmissionFailureReported = false;
}

bool_t CLevel_Bern::Reload_MapLights()
{
	const auto* descriptor = CLevelRegistry::Find(LEVEL::BERN);

	// 판단 1. descriptor의 멤버 pMapAreaId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!descriptor || !descriptor->pMapAreaId)
	{
		OutputDebugStringA("[Level_Bern][MapLight] Bern Area descriptor is unavailable; current lights preserved.\n");
		return false;
	}

	// 새 provider의 완전한 로드가 성공한 뒤에만 게시본 owner를 교체한다.
	// 실패한 후보는 기존 광원과 편집 중 preview의 수명/내용을 바꾸지 않는다.
	auto staged = make_shared<CMapLightPresentationRuntime>();

	if (!staged->Load_Runtime(descriptor->pMapAreaId))
	{
		OutputDebugStringA(("[Level_Bern][MapLight] " + staged->Get_Status() + "\n").c_str());
		return false;
	}

	m_pMapLightPresentation = std::move(staged);
	m_bMapLightSubmissionFailureReported = false;

	return true;
}

bool_t CLevel_Bern::Set_FollowCameraProfile(const ARENA_CAMERA_PROFILE& profile, string& outStatus)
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

optional<f32_t> CLevel_Bern::Get_EntranceCinematicFovYOverride()
{
	return s_bernEntranceFovYOverride;
}

// 호출 위치 · CDevTool_Manager::Render_DeveloperTools(DeveloperHubPanel.cpp)
// fovYDegrees 값을 s_bernEntranceFovYOverride에 기록한다.
bool_t CLevel_Bern::Set_EntranceCinematicFovYOverride(const f32_t fovYDegrees)
{
	// 판단 1. fovYDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fovYDegrees) || fovYDegrees < 10.f || fovYDegrees > 120.f)
	{
		return false;
	}

	s_bernEntranceFovYOverride = fovYDegrees;

	return true;
}

// s_bernEntranceFovYOverride의 참조를 해제한다.
void CLevel_Bern::Clear_EntranceCinematicFovYOverride()
{
	s_bernEntranceFovYOverride.reset();
}

f32_t CLevel_Bern::Get_EntranceCinematicAuthoredFovYDegrees()
{
	if (s_pActiveInstance && s_pActiveInstance->m_hasEntranceCameraCue &&
		!s_pActiveInstance->m_EntranceCameraCue.Keyframes.empty())
	{
		return s_pActiveInstance->m_EntranceCameraCue.Keyframes.front().fFovYDegrees;
	}

	return 45.f;
}

bool_t CLevel_Bern::Request_DebugEntranceReplay()
{
	if (m_bDebugEntranceReplayRequested)
	{
		m_strDebugEntranceReplayStatus = "The Bern cutscene is already queued.";
		return false;
	}

	if (!Can_DebugEntranceReplay(m_strDebugEntranceReplayStatus))
	{
		return false;
	}

	m_bDebugEntranceReplayRequested = true;
	m_strDebugEntranceReplayStatus = "Bern cutscene queued for the next level update.";

	return true;
}
CLevel_Bern::~CLevel_Bern()
{
	End_EntranceCinematic();
	Clear_AnchorMarker();

	// 판단 1. m_pMapEffectPlayer의 참조를 얻은 경우에만 멤버 Clear에 접근한다.
	if (nullptr != m_pMapEffectPlayer)
	{
		m_pMapEffectPlayer->Clear();
		m_pMapEffectPlayer.reset();
	}

	// Update가 등록한 provider는 Presentation_Manager가 현재 프레임까지 소유할 수 있다.
	// 게시본과 MainApp의 preview를 Clear하면 그 제출을 무효화하므로 Level 참조만 해제한다.
	m_pMapLightAuthoringOverride.reset();
	m_pMapLightPresentation.reset();

	if (m_bBernBgmStarted)
	{
		CGameInstance::Get().Stop_Music();
	}

	if (this == s_pActiveInstance)
	{
		s_pActiveInstance = nullptr;
	}
}
HRESULT CLevel_Bern::Initialize()
{
	const auto FailActivation = [](const string_view source, const string_view detail)
	{
		// CMainApp이 공통 생성 실패를 보고하기 전에 어느 준비 단계가 진입을 거절했는지 보존한다.
		CLevelTransitionService::Report_Recovery(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_ACTIVATION_LEVEL_CREATE_FAILED,
			source,
			detail,
			E_FAIL);
		return E_FAIL;
	};

	// 판단 1. Load_AreaWithSelfMotions 호출은 Initialize 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (FAILED(__super::Initialize()))
	{
		return FailActivation("bern.level-initialize", "Base level initialization failed.");
	}

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(LEVEL::BERN);
	const auto mapLoad = m_MapAssetManager.Load_AreaWithSelfMotions(pEntry);

	if (mapLoad == CMapAssetManager::AREA_LOAD_RESULT::PLACEMENTS_FAILED)
	{
		OutputDebugStringA(("[Level_Bern] " + m_MapAssetManager.Get_Status() + "\n").c_str());
		return FailActivation("bern.map-area", m_MapAssetManager.Get_Status());
	}

	if (mapLoad == CMapAssetManager::AREA_LOAD_RESULT::SELF_MOTIONS_FAILED)
	{
		return FailActivation("bern.map-motion", m_MapAssetManager.Get_Status());
	}

	// 레벨의 나머지 초기화가 모두 확정될 때까지 제공자를 이 함수 안에서만 소유한다.
	auto mapLightPresentation = make_shared<CMapLightPresentationRuntime>();

	// 판단 2. Ready_EntranceCinematic 호출에 필요한 pEntry의 조건을 먼저 확인한다.
	// !mapLightPresentation->Load_Runtime(pEntry->pMapAreaId)인 경우에는 이 호출을 끝낸다.
	if (!mapLightPresentation->Load_Runtime(pEntry->pMapAreaId))
	{
		OutputDebugStringA(("[Level_Bern][MapLight] " + mapLightPresentation->Get_Status() + "\n").c_str());
		m_MapAssetManager.Clear();
		return FailActivation("bern.map-light", mapLightPresentation->Get_Status());
	}

	if (FAILED(Ready_Layer_Camera(TEXT("Layer_Camera"), pEntry->pMapAreaId)))
	{
		return FailActivation("bern.camera", "Bern camera layer creation failed.");
	}

	auto mapEffectPresentation = make_shared<CMapEffectPlayer>();
	string mapEffectStatus;

	if (!mapEffectPresentation->Load_AmbientArea(ETOUI(LEVEL::BERN), pEntry->pMapAreaId, mapEffectStatus))
	{
		OutputDebugStringA(("[Level_Bern][MapEffect] " + mapEffectStatus + "\n").c_str());
		return FailActivation("bern.map-effect", mapEffectStatus);
	}

	(void)Ready_EntranceCinematic();

	CClientReplication::DESC replicationDesc{};
	replicationDesc.pDevice = m_pDevice;
	replicationDesc.pContext = m_pContext;

	replicationDesc.iPrototypeLevelIndex = ETOUI(LEVEL::BERN);

	replicationDesc.iLayerLevelIndex = ETOUI(LEVEL::BERN);
	replicationDesc.strMapAreaId = pEntry->pMapAreaId;

	replicationDesc.strPlayerLayerTag = TEXT("Layer_Player");
	replicationDesc.strWorldEntityLayerTag = TEXT("Layer_WorldEntity");

	if (!m_Replication.Initialize(replicationDesc))
	{
		m_MapAssetManager.Clear();
		return FailActivation("bern.replication", "Approved Bern replication initialization failed.");
	}

	m_pPlayerCommandSink = make_shared<CNetworkPlayerCommandSink>();
	m_PlayerController.Set_CommandSink(m_pPlayerCommandSink);
	m_PlayerController.Set_MovementSurfaceResolver(
		[this](const float3_t& origin, const float3_t& direction, float3_t& surface)
		{
			return m_MapAssetManager.Try_PickMovementSurface(origin, direction, surface);
		});
	m_PlayerController.Set_ItemTargetResolver(
		[this](const float3_t& origin, const float3_t& direction)
		{
			return m_Replication.Find_ItemTargetPlayerFromRay(origin, direction);
		});

	if (!m_PlayerController.Initialize_TargetingPreview(ETOUI(LEVEL::BERN)))
	{
		return FailActivation("bern.targeting-preview", "Player targeting preview initialization failed.");
	}

	if (!m_PlayerController.Initialize_ClickMoveEffect(ETOUI(LEVEL::BERN)))
	{
		return FailActivation("bern.click-move-effect", "Player click-move Effect initialization failed.");
	}

	if (!Ready_ValtanEntryNpcs(pEntry->pMapAreaId))
	{
		OutputDebugStringA(
			"[Level_Bern] Valtan-entry guide NPC positions unavailable; "
			"right-click entry interaction is disabled.\n");
	}

	if (!Ready_ItemUpgradeNpc(pEntry->pMapAreaId))
	{
		OutputDebugStringA(
			"[Level_Bern] Item Upgrade NPC (npc.bern.schmidt) position "
			"unavailable; right-click interaction is disabled.\n");
	}

	(void)Ready_ShipNpcs(pEntry->pMapAreaId);

	if (!Ready_ServiceNpcs(pEntry->pMapAreaId))
	{
		OutputDebugStringA(
			"[Level_Bern] Repair/shop NPC positions unavailable; right-click "
			"interaction is disabled.\n");
	}

	m_pValtanEntryView = std::make_unique<CRaidEntryPreviewView>(m_pDevice, m_pContext, ETOUI(LEVEL::BERN));
	m_pInteractPrompt = std::make_unique<CInteractKeyPromptView>();
	m_pInteractPrompt->Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::BERN), pEntry->pMapAreaId);
	{
		vector<string> markerTargets;
		string markerStatus;

		if (!CEffectPresentationService::Queue_ProductTargets_Priority(
				{"effect.bern.anchor.marker.marker.full.restore"},
				markerTargets,
				markerStatus))
		{
			Write_EffectFailureDiagnostic("AnchorMarker.Bern", "prepare isolated: " + markerStatus);
		}
	}

	/* First-ever CGameInstance::Draw_Text call for Font_YoonGasiIIM in this
	level appeared to render nothing the first time the Valtan-entry popup
	opened (confirmed determinate rect/measure that frame -- see
	Render_ValtanEntryModalText), then worked normally every time after.
	Off-screen warm-up draw so whatever GPU-side lazy init that first call
	does happens here instead of on the popup's actual first appearance.
	A single space (the original warm-up string here) turned out not to
	actually fix this: DirectXTK's SpriteFont::DrawString skips the
	SpriteBatch::Draw() call entirely for a whitespace glyph whose sprite
	sheet subrect is 1x1 or smaller (true for the space glyph in most
	fonts, this one included), so Begin()/End() ran with zero queued
	sprites and never touched whatever the real first Draw() call lazily
	sets up. Warming up with the exact real string ("레이드 입장") instead
	guarantees at least one non-degenerate glyph quad is actually queued
	and drawn. */
	CGameInstance::Get().Draw_Text(
		TEXT("Font_YoonGasiIIM"),
		L"\xB808\xC774\xB4DC \xC785\xC7A5",
		float2_t(-1000.f, -1000.f),
		Colors::White,
		0.f,
		float2_t(0.5f, 0.5f),
		1.f);

	m_PartyInteraction.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::BERN));
	m_ChatBubbleView.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::BERN));
	m_SystemMenuButtons.Initialize(m_pDevice, m_pContext, ETOUI(LEVEL::BERN));

	const std::filesystem::path musicPath = CRuntimeAssetRoot::Resolve(BERN_CASTLE_BGM_ASSET_ID);

	if (!musicPath.empty() && std::filesystem::is_regular_file(musicPath) &&
		SUCCEEDED(CGameInstance::Get().Play_Music(musicPath.wstring(), 1.f, true)))
	{
		m_bBernBgmStarted = true;
	}
	else
	{
#ifdef _DEBUG
		OutputDebugStringA(
			"[Level_Bern] Bern Castle BGM was isolated because the exact "
			"runtime WAV could not be played.\n");
#endif
	}

	m_pMapLightPresentation = std::move(mapLightPresentation);
	m_pMapEffectPlayer = std::move(mapEffectPresentation);
	m_bMapLightSubmissionFailureReported = false;
	OutputDebugStringA(("[Level_Bern][MapLight] " + m_pMapLightPresentation->Get_Status() + "\n").c_str());

	return S_OK;
}

CMapAssetManager& CLevel_Bern::Get_GeometryDiagnosticMapAssetManager()
{
	return m_MapAssetManager;
}

void CLevel_Bern::Update_MapPresentation(f32_t fTimeDelta)
{
#ifdef _DEBUG
	if (!m_bMapAuthoringActive)
#endif
		m_MapAssetManager.Update_SelfMotions(fTimeDelta);

	// 판단 1. m_pMapEffectPlayer의 참조를 얻은 경우에만 멤버 Update_LevelPresentation에 접근한다.
	if (nullptr != m_pMapEffectPlayer)
	{
		m_pMapEffectPlayer->Update_LevelPresentation(fTimeDelta);
	}

	// 저작 preview는 게시 광원을 대체한다. 두 문서를 함께 제출해 같은 빛을 중복 가산하지 않는다.
	const auto& lights = m_pMapLightAuthoringOverride ? m_pMapLightAuthoringOverride : m_pMapLightPresentation;

	if (lights && !lights->Submit_Frame() && !m_bMapLightSubmissionFailureReported)
	{
		m_bMapLightSubmissionFailureReported = true;
		OutputDebugStringA(("[Level_Bern][MapLight] " + lights->Get_Status() + "\n").c_str());
	}
}

// CLevelTransitionService::Request_LobbyAfterConnectionLoss에 m_Replication, "level-bern.network-connection-lost"를 넘겨 요청을 제출한다. m_Replication에 Update를 호출해 현재 프레임의 갱신을 맡긴다.
bool CLevel_Bern::Update_Replication()
{
	if (!m_Replication.Update())
	{
		OutputDebugStringA("[Level_Bern] Failed to apply replication event.\n");
	}

	if (m_Replication.Has_PendingConnectionLoss() && CLevelTransitionService::Request_LobbyAfterConnectionLoss(
														 m_Replication,
														 "level-bern.network-connection-lost",
														 "Bern replication observed a disconnected Server session."))
	{
		Clear_EntranceGeometryOverrides();
		return false;
	}

	return true;
}

bool CLevel_Bern::Bind_CameraAndAwaitTransitionOrRestore()
{
	if (!Bind_CameraToLocalCharacter())
	{
		OutputDebugStringA("[Level_Bern] Failed to bind local character camera.\n");
	}

	// 판단 1. CLevel_Bern::Update에서 이 반환값을 받으면 Consume_DebugEntranceReplay 단계에 들어가기 전에 반환한다.
	if (CLevelTransitionService::Is_Pending())
	{
		Clear_EntranceGeometryOverrides();
		return false;
	}

	Try_Send_CharacterRestore();

	if (CCharacterSelectionState::Is_RestorePending())
	{
		Clear_EntranceGeometryOverrides();

		// 복원 응답을 기다리는 동안 Controller는 입력 해제·수신만 처리한다. 실제 대기 시작부터 5초를 잰다.
		const auto restoreNow = std::chrono::steady_clock::now();

		if (!m_CharacterRestoreStarted)
		{
			m_CharacterRestoreStarted = restoreNow;
		}

		m_PlayerController.Update({});

		if (restoreNow - *m_CharacterRestoreStarted >= std::chrono::seconds(5))
		{
			CLevelTransitionService::Report_Recovery(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_IDENTITY_COMMIT_FAILED,
				"character.restore-timeout",
				"Character restore was not confirmed. The saved slot was preserved.",
				E_FAIL);
			CNetworkManager::Get().Close_ServerConnection();
			CLevelTransitionService::Request_Load(LEVEL::LOBBY, "character.restore-timeout");
		}

		return false;
	}

	m_CharacterRestoreStarted.reset();

	if (CLevelTransitionService::Is_Pending())
	{
		Clear_EntranceGeometryOverrides();
		return false;
	}

	return true;
}

void CLevel_Bern::Update_InteractionsAndController(f32_t fTimeDelta)
{
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	m_PlayerController.Set_LocalCharacter(localCharacter);

	const bool_t modalWasOpen = Is_ValtanEntryModalOpen();

	Poll_RaidEntryVote();
	Poll_ColosseumQueueState();

	const bool_t modalOwnedInput = modalWasOpen || Is_ValtanEntryModalOpen();

	// 판단 1. 이번 프레임의 서버 통지로 입장 창이 열리거나 닫혀도 그 클릭은 뒤의 파티·월드 선택에 넘기지 않는다.
	if (modalOwnedInput)
	{
		CGameInstance::Get().SetMouseButtonBlocked(DIM::LB, true);
		CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	}

	m_Replication.Collect_PlayerViews(m_NameplatePlayers);
	m_PartyInteraction.Register_TextOccluders();
	using PartyInput = CPartyInteractionView::INPUT_MODE;
	const auto partyInput = modalOwnedInput ? PartyInput::SUSPENDED
											: (m_pCamera && m_pCamera->Is_FollowEnabled() ? PartyInput::WORLD_AND_POPUPS
																						  : PartyInput::POPUPS_ONLY);

	if (m_PartyInteraction.Update(m_Replication, m_pPlayerCommandSink, m_NameplatePlayers, partyInput))
	{
		CGameInstance::Get().SetMouseButtonBlocked(DIM::LB, true);
		CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	}
#ifdef _DEBUG
	Update_ValtanEntryDebugPreviewKey();
#endif
	Update_SystemMenuButtons();
	Update_ValtanEntryInteraction();

	if (m_isWalkingToValtanEntryNpc && !Is_ValtanEntryModalOpen())
	{
		Advance_ValtanEntryWalk();
	}

	// 창을 연 입력과 닫은 입력은 같은 프레임의 NPC 선택·이동·스킬에 다시 쓰지 않는다.
	const bool_t entryBlocksWorld = modalOwnedInput || Is_ValtanEntryModalOpen();

	if (Is_ValtanEntryModalOpen())
	{
		if (!CUIInputRouter::Get().Is_CinematicSuppressed() &&
			!(m_bEntranceCinematicApplied && !m_bEntranceCinematicDone) && !m_bReturningToCharacterSelect &&
			!CLevelTransitionService::Is_Pending() && !m_Replication.Has_PendingConnectionLoss())
		{
			Update_ValtanEntryModal(fTimeDelta);
		}

		CGameInstance::Get().SetMouseButtonBlocked(DIM::LB, true);
		CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	}

	if (Is_ValtanEntryModalOpen())
	{
		const auto viewport = CGameInstance::Get().Get_ViewportSize();
		CUITextOcclusion::Get().Add_Occluder(UI_TEXT_LAYER::MODAL, 0.f, 0.f, viewport.x, viewport.y);
	}

	Update_ItemUpgradeNpcInteraction();

	if (m_isWalkingToItemUpgradeNpc)
	{
		Advance_ItemUpgradeNpcWalk();
	}

	Update_ShipNpcInteraction();

	if (m_iWalkingToShipNpc >= 0)
	{
		Advance_ShipNpcWalk();
	}

	Update_ShipCamera(fTimeDelta);
	Update_ServiceNpcInteraction();

	if (m_isWalkingToServiceNpc)
	{
		Advance_ServiceNpcWalk();
	}

	// 판단 2. m_pInteractPrompt의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pInteractPrompt)
	{
		m_pInteractPrompt->Update(
			fTimeDelta,
			localCharacter,
			CCombatHUDViewModel::Get().Get_InteractPromptTriggerId(),
			nullptr != m_pCamera && !m_pCamera->Is_PresentationOverrideActive());
	}

	Update_AnchorMarker(fTimeDelta);
	m_PlayerController.Update(
		{.gameplayCommands = !entryBlocksWorld && nullptr != m_pCamera && m_pCamera->Is_FollowEnabled(),
		 .debugPlacement = !entryBlocksWorld && nullptr != m_pCamera && !m_pCamera->Is_FollowRequested() &&
						   !m_pCamera->Is_PresentationOverrideActive()});
}

HRESULT CLevel_Bern::Ready_Layer_Camera(const wstring_t& strLayerTag, const string& areaId)
{
	if (!CArenaCameraProfile::Load(ARENA_CAMERA_MAP::BERN, m_FollowCameraProfile, m_strFollowCameraProfileStatus))
	{
		OutputDebugStringA(("[Level_Bern][FollowCamera] " + m_strFollowCameraProfileStatus + "\n").c_str());
	}

	const float3_t positionOffset = m_FollowCameraProfile.positionOffset;
	const float3_t lookOffset = CArenaCameraProfile::LookOffset(m_FollowCameraProfile);
	float3_t minimum{};
	float3_t maximum{};
	float3_t focus(0.f, 0.f, 0.f);

	f32_t span = 80.f;

	if (m_MapAssetManager.Try_Get_PlacementBounds(minimum, maximum))
	{
		focus =
			float3_t((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f, (minimum.z + maximum.z) * 0.5f);

		span = (std::max)(maximum.x - minimum.x, maximum.z - minimum.z);

		span = (std::clamp)(span, 40.f, 5000.f);
	}

	const f32_t distance = (std::max)(40.f, span * 0.7f);
	float3_t initialEye(focus.x - distance, focus.y + distance * 0.65f, focus.z - distance);
	float3_t initialAt = focus;
	const auto applyPlayerFraming = [&initialEye, &initialAt, &positionOffset, &lookOffset](const float3_t& position)
	{
		initialEye =
			float3_t(position.x + positionOffset.x, position.y + positionOffset.y, position.z + positionOffset.z);
		initialAt = float3_t(position.x + lookOffset.x, position.y + lookOffset.y, position.z + lookOffset.z);
	};
	LostArk::Shared::S2C_PLAYER_SPAWNED approvedSpawn{};

	if (CNetworkManager::Get().Try_Get_LocalSpawn(approvedSpawn))
	{
		applyPlayerFraming(float3_t(approvedSpawn.fPositionX, approvedSpawn.fPositionY, approvedSpawn.fPositionZ));
	}
	else
	{
		/* ENTER_ACCEPTED로 베른이 먼저 열리고 다음 프레임에서 로컬 플레이어
		스폰을 받을 수 있다. 그 사이에는 서버가 게시한 스폰 문서의 위치를 기준으로
		카메라를 잡아 약 50,000개 배치의 맵 전체를 비추는 일을 피한다. */
		const std::filesystem::path documentPath =
			CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / areaId / "Gameplay.world.json");
		CWorldGameplayDocument document;
		string status;

		if (!documentPath.empty() && document.Load(documentPath, areaId, status))
		{
			const auto& placements = document.Get_Placements();
			const auto authoredSpawn = std::find_if(
				placements.begin(),
				placements.end(),
				[](const WORLD_GAMEPLAY_PLACEMENT& placement)
				{
					return placement.isEnabled && WORLD_PLACEMENT_KIND::PLAYER_SPAWN == placement.eKind;
				});

			if (placements.end() != authoredSpawn)
			{
				applyPlayerFraming(authoredSpawn->position);
			}
		}
	}

	CCamera_Free::CAMERA_FREE_DESC cameraDesc{};

	/*
	 * Server spawn이 이미 도착했으면 그 위치를 사용하고, 아직이면 authored
	 * player spawn을 사용한다. map bounds는 문서도 없을 때의 마지막 fallback이다.
	 */
	cameraDesc.vEye = initialEye;

	cameraDesc.vAt = initialAt;

	cameraDesc.fFovy = m_FollowCameraProfile.fovYDegrees;
	cameraDesc.fNear = 0.1f;
	cameraDesc.fFar = (std::max)(2000.f, span * 8.f);

	cameraDesc.fSpeedPerSec = CCamera_Free::DEFAULT_ARENA_MOVE_SPEED;

	cameraDesc.fRotationPerSec = 90.f;
	cameraDesc.fMouseSensor = 0.1f;

	/*
	 * Player Spawn 이후 사용할 Follow Camera 설정이다.
	 * Initialize 시점에는 Player가 없으므로 비활성화한다.
	 */
	cameraDesc.pFollowTarget = nullptr;

	cameraDesc.vPositionOffset = positionOffset;
	cameraDesc.vLookOffset = lookOffset;
	cameraDesc.fFollowResponse = m_FollowCameraProfile.followResponse;
	cameraDesc.fFollowRollDegrees = m_FollowCameraProfile.rotationDegrees.z;
	cameraDesc.isFollowEnabled = false;

	shared_ptr<CGameObject> gameObject;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(LEVEL::BERN),
				TEXT("Prototype_GameObject_Camera_Free"),
				ETOUI(LEVEL::BERN),
				strLayerTag,
				&cameraDesc,
				&gameObject)))
	{
		return E_FAIL;
	}

	m_pCamera = dynamic_pointer_cast<CCamera_Free>(gameObject);

	// 판단 1. 입력 nullptr == m_pCamera에 대응하는 반환값은 E_FAIL이다. 이 조건을 통과하지 않은 입력에는 S_OK를 사용한다.
	if (nullptr == m_pCamera)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(ETOUI(LEVEL::BERN), strLayerTag, gameObject);

		return E_FAIL;
	}

	return S_OK;
}

bool_t CLevel_Bern::Bind_CameraToLocalCharacter()
{
	// 판단 1. m_pCamera의 멤버 Set_FollowTarget에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCamera)
	{
		return false;
	}

	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	/*
	 * 아직 Local Spawn Event가 도착하지 않았거나
	 * Local Character가 Despawn된 상태다.
	 */
	if (nullptr == localCharacter)
	{
		m_pCameraTarget.reset();

		m_pCamera->Set_FollowTarget(nullptr);
		m_pCamera->Set_FollowEnabled(false);

		return true;
	}

	/*
	 * 이미 같은 Character에 연결되어 있으면 매 프레임
	 * Camera Target을 다시 설정하지 않는다.
	 */
	CCharacter::Set_MapPresentationSizeProfile(m_FollowCameraProfile);

	if (m_pCameraTarget.lock() == localCharacter)
	{
		return true;
	}

	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	if (nullptr == transform)
	{
		return false;
	}

	m_pCameraTarget = localCharacter;

	m_pCamera->Set_FollowTarget(transform);
	m_pCamera->Set_FollowEnabled(true);

	return true;
}

bool_t CLevel_Bern::Ready_ValtanEntryNpcs(const string& areaId)
{
	// 두 안내 NPC는 비활성화된 기존 changeLevel 트리거
	// 옆의 실제 배치다.
	// Data/Worlds/LV_BER_BERNCASTLE/Gameplay.world.json의
	// trigger.bern.to-valtan과 발탄 배치를 참조한다. 서버
	// Handle_ConfirmNpcEntry도 같은 두 ID를 검사해
	// 위치만으로 짝을 추측하지 않는다.
	static constexpr const char* GUIDE_NPC_PLACEMENT_IDS[] = {
		"npc.bern.beda.guide",
		"npc.bern.aylara",
	};

	const std::filesystem::path documentPath =
		CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / areaId / "Gameplay.world.json");
	error_code pathError;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (documentPath.empty() || !std::filesystem::is_regular_file(documentPath, pathError) || pathError)
	{
		return false;
	}

	CWorldGameplayDocument document;
	string status;

	if (!document.Load(documentPath, areaId, status))
	{
		return false;
	}

	// 성 내부의 유일한 NPC이며 서버 Handle_ConfirmNpcEntry도 같은 배치 ID를 사용한다.
	static constexpr const char* COLOSSEUM_NPC_PLACEMENT_ID = "npc.bern.25184_1.2";
	VALTAN_ENTRY_NPC colosseumNpc{};
	bool_t hasColosseumNpc = false;
	vector<VALTAN_ENTRY_NPC> staged;

	// 판단 2. staged에 넣을 값은 document.Get_Placements()의 각 항목에서 가져온다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		if (WORLD_PLACEMENT_KIND::NPC != placement.eKind)
		{
			continue;
		}

		if (placement.placementId == COLOSSEUM_NPC_PLACEMENT_ID)
		{
			colosseumNpc = {placement.placementId, placement.position, true};
			hasColosseumNpc = true;
			continue;
		}

		const bool_t isGuide = std::any_of(
			std::begin(GUIDE_NPC_PLACEMENT_IDS),
			std::end(GUIDE_NPC_PLACEMENT_IDS),
			[&placement](const char* pId)
			{
				return placement.placementId == pId;
			});

		if (!isGuide)
		{
			continue;
		}

		staged.push_back({placement.placementId, placement.position});
	}

	// 판단 3. 목록 맨 앞의 발탄 안내자를 O 키 디버그 미리보기(front())가 계속 가리키도록 다른 NPC는 안내자 뒤에 둔다.
	if (hasColosseumNpc)
	{
		staged.push_back(std::move(colosseumNpc));
	}

	m_ValtanEntryNpcs = std::move(staged);

	return !m_ValtanEntryNpcs.empty();
}

void CLevel_Bern::Update_ValtanEntryInteraction()
{
	const bool_t isRightMouseDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(DIM::RB) & 0x80);

	const bool_t isRightMousePressed = isRightMouseDown && !m_wasRightMouseDownForNpcInteract;

	m_wasRightMouseDownForNpcInteract = isRightMouseDown;

	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	if (Is_ValtanEntryModalOpen() || !isRightMousePressed ||
		0 == (CGameInstance::Get().Get_DIMouseState(DIM::RB) & 0x80) || m_ValtanEntryNpcs.empty() ||
		nullptr == localCharacter || nullptr == m_pCamera || !m_pCamera->Is_FollowEnabled())
	{
		return;
	}

	/* CPartyInteractionView의 플레이어
	우클릭과 같이 월드 광선과 NPC 위치의 구를 교차 검사한다.
	화면 어디서든 NPC를 클릭할 수 있도록
	NPC_CLICK_RADIUS는 넓게 잡는다. 창을 열려면
	Advance_ValtanEntryWalk와 서버
	Handle_ConfirmNpcEntry가 확인하는 작은
	INTERACTION_RADIUS 안까지 걸어가야
	한다. */
	vector_t rayOrigin{}, rayDirection{};

	if (!CPlayerController::Try_PickWorldRay(rayOrigin, rayDirection))
	{
		return;
	}

	rayDirection = XMVector3Normalize(rayDirection);

	constexpr f32_t NPC_CLICK_RADIUS = 1.5f;
	f32_t fBestRayParameter = FLT_MAX;
	const VALTAN_ENTRY_NPC* pHit = nullptr;

	for (const VALTAN_ENTRY_NPC& npc : m_ValtanEntryNpcs)
	{
		const vector_t vNpcPos = XMLoadFloat3(&npc.vPosition);
		const f32_t fRayParameter = XMVectorGetX(XMVector3Dot(XMVectorSubtract(vNpcPos, rayOrigin), rayDirection));

		if (fRayParameter < 0.f)
		{
			continue;
		}

		const vector_t vClosestPoint = XMVectorAdd(rayOrigin, XMVectorScale(rayDirection, fRayParameter));
		const f32_t fDistanceSq = XMVectorGetX(XMVector3LengthSq(XMVectorSubtract(vNpcPos, vClosestPoint)));

		if (fDistanceSq > NPC_CLICK_RADIUS * NPC_CLICK_RADIUS)
		{
			continue;
		}

		if (fRayParameter < fBestRayParameter)
		{
			fBestRayParameter = fRayParameter;
			pHit = &npc;
		}
	}

	// 판단 1. pHit의 멤버 strPlacementId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pHit)
	{
		return;
	}

	m_PlayerController.Suppress_MoveClickThisFrame();
	CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	m_strValtanEntryNpcPlacementId = pHit->strPlacementId;
	m_isWalkingToValtanEntryNpc = true;

	/* 캐릭터가 서 있는 방향에서 상호작용 거리 안쪽에
	멈춘다. NPC의 위치와 정확히 겹치지 않는다. */
	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	// 판단 2. transform의 참조를 얻은 경우에만 멤버 Get_State에 접근한다.
	if (nullptr != transform)
	{
		const vector_t vCharacterPos = transform->Get_State(STATE::POSITION);
		vector_t vTowardCharacter = XMVectorSubtract(vCharacterPos, XMLoadFloat3(&pHit->vPosition));
		vTowardCharacter = XMVectorSetY(vTowardCharacter, 0.f);
		constexpr f32_t INTERACTION_RADIUS = 3.f;
		float3_t goal{};

		if (XMVectorGetX(XMVector3LengthSq(vTowardCharacter)) < 0.01f)
		{
			goal = pHit->vPosition;
		}
		else
		{
			vTowardCharacter = XMVector3Normalize(vTowardCharacter);
			XMStoreFloat3(
				&goal,
				XMVectorAdd(
					XMLoadFloat3(&pHit->vPosition),
					XMVectorScale(vTowardCharacter, INTERACTION_RADIUS * 0.7f)));
			goal.y = pHit->vPosition.y;
		}

		m_PlayerController.Request_MoveToPoint(goal);
	}
}

void CLevel_Bern::Advance_ValtanEntryWalk()
{
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();
	const auto npcIt = std::find_if(
		m_ValtanEntryNpcs.begin(),
		m_ValtanEntryNpcs.end(),
		[this](const VALTAN_ENTRY_NPC& npc)
		{
			return npc.strPlacementId == m_strValtanEntryNpcPlacementId;
		});

	if (nullptr == localCharacter || m_ValtanEntryNpcs.end() == npcIt)
	{
		m_isWalkingToValtanEntryNpc = false;
		return;
	}

	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	// 판단 1. transform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == transform)
	{
		return;
	}

	// 서버 Handle_ConfirmNpcEntry가 다시 확인하는 상호작용 거리와 같은 범위를 사용한다.
	constexpr f32_t INTERACTION_RADIUS = 3.f;
	const vector_t vCharacterPos = transform->Get_State(STATE::POSITION);
	const vector_t vDelta = XMVectorSubtract(vCharacterPos, XMLoadFloat3(&npcIt->vPosition));
	const f32_t fDistanceSq = XMVectorGetX(XMVector3LengthSq(XMVectorSetY(vDelta, 0.f)));

	if (fDistanceSq > INTERACTION_RADIUS * INTERACTION_RADIUS)
	{
		return;
	}

	m_isWalkingToValtanEntryNpc = false;

	// 판단 2. m_pValtanEntryView의 참조를 얻은 경우에만 멤버 Open_ColosseumOffer에 접근한다.
	if (nullptr != m_pValtanEntryView)
	{
		if (npcIt->isColosseum)
		{
			// 원본 타이머 대화상자는 15초 안에 수락·거절을 받고 수락하면 대기 창으로 넘어간다.
			m_pValtanEntryView->Open_ColosseumOffer();

			/* 원본 로딩 캐릭터는 편안하게 선 자세다. 전환 순간에 캡처할 프레임이 이 자세를
			보이도록 직업 전투 대기에서 커스터마이징 대기로 미리 바꾼다. */
			if (const shared_ptr<CCharacter> pLocal = Get_LocalCharacter();
				nullptr != pLocal && nullptr != pLocal->Get_Spec())
			{
				if (const char_t* pClip = pLocal->Get_Spec()->AnimationClips[ETOUI(CHARACTER_ANIM::CUSTOMIZING_IDLE)])
				{
					(void)pLocal->Set_Animation(pClip, true);
				}
			}
		}
		else
		{
			m_pValtanEntryView->Open();
		}
	}
#ifdef _DEBUG
	OutputDebugStringA("[Level_Bern][ValtanEntryText] modal opened this frame\n");
#endif
}

bool_t CLevel_Bern::Ready_ItemUpgradeNpc(const string& areaId)
{
	// Data/Worlds/LV_BER_BERNCASTLE/Gameplay.world.json에서 확인한 실제 배치는
	// npc.bern.schmidt이며 원형은 NPC_SCHMIDT, 위치는 (143.069, 46.8328629, -104.165001)다.
	constexpr const char* ITEM_UPGRADE_NPC_PLACEMENT_ID = "npc.bern.schmidt";

	const std::filesystem::path documentPath =
		CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / areaId / "Gameplay.world.json");
	error_code pathError;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (documentPath.empty() || !std::filesystem::is_regular_file(documentPath, pathError) || pathError)
	{
		return false;
	}

	CWorldGameplayDocument document;
	string status;

	if (!document.Load(documentPath, areaId, status))
	{
		return false;
	}

	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		// 판단 2. 이번 순회의 ID 기준은 ITEM_UPGRADE_NPC_PLACEMENT_ID이다. placement.placementId 값이 다르면 이 항목을 건너뛴다.
		if (WORLD_PLACEMENT_KIND::NPC != placement.eKind || placement.placementId != ITEM_UPGRADE_NPC_PLACEMENT_ID)
		{
			continue;
		}

		m_vItemUpgradeNpcPosition = placement.position;
		m_hasItemUpgradeNpc = true;
		return true;
	}

	return false;
}

void CLevel_Bern::Update_ItemUpgradeNpcInteraction()
{
	const bool_t isRightMouseDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(DIM::RB) & 0x80);

	const bool_t isRightMousePressed = isRightMouseDown && !m_wasRightMouseDownForItemUpgradeNpcInteract;

	m_wasRightMouseDownForItemUpgradeNpcInteract = isRightMouseDown;

	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	if (!m_hasItemUpgradeNpc || !isRightMousePressed || 0 == (CGameInstance::Get().Get_DIMouseState(DIM::RB) & 0x80) ||
		nullptr == localCharacter || nullptr == m_pCamera || !m_pCamera->Is_FollowEnabled())
	{
		return;
	}

	vector_t rayOrigin{}, rayDirection{};

	if (!CPlayerController::Try_PickWorldRay(rayOrigin, rayDirection))
	{
		return;
	}

	rayDirection = XMVector3Normalize(rayDirection);

	constexpr f32_t NPC_CLICK_RADIUS = 1.5f;
	const vector_t vNpcPos = XMLoadFloat3(&m_vItemUpgradeNpcPosition);
	const f32_t fRayParameter = XMVectorGetX(XMVector3Dot(XMVectorSubtract(vNpcPos, rayOrigin), rayDirection));

	if (fRayParameter < 0.f)
	{
		return;
	}

	const vector_t vClosestPoint = XMVectorAdd(rayOrigin, XMVectorScale(rayDirection, fRayParameter));
	const f32_t fDistanceSq = XMVectorGetX(XMVector3LengthSq(XMVectorSubtract(vNpcPos, vClosestPoint)));

	if (fDistanceSq > NPC_CLICK_RADIUS * NPC_CLICK_RADIUS)
	{
		return;
	}

	m_PlayerController.Suppress_MoveClickThisFrame();
	CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	m_isWalkingToItemUpgradeNpc = true;

	/* Update_ValtanEntryInteraction과
	같이 캐릭터가 서 있는 쪽의 상호작용 거리 안에 멈춰
	NPC 중심과 겹치지 않는다. */
	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	// 판단 1. transform의 참조를 얻은 경우에만 멤버 Get_State에 접근한다.
	if (nullptr != transform)
	{
		const vector_t vCharacterPos = transform->Get_State(STATE::POSITION);
		vector_t vTowardCharacter = XMVectorSubtract(vCharacterPos, vNpcPos);
		vTowardCharacter = XMVectorSetY(vTowardCharacter, 0.f);
		constexpr f32_t INTERACTION_RADIUS = 3.f;
		float3_t goal{};

		if (XMVectorGetX(XMVector3LengthSq(vTowardCharacter)) < 0.01f)
		{
			goal = m_vItemUpgradeNpcPosition;
		}
		else
		{
			vTowardCharacter = XMVector3Normalize(vTowardCharacter);
			XMStoreFloat3(&goal, XMVectorAdd(vNpcPos, XMVectorScale(vTowardCharacter, INTERACTION_RADIUS * 0.7f)));
			goal.y = m_vItemUpgradeNpcPosition.y;
		}

		m_PlayerController.Request_MoveToPoint(goal);
	}
}

void CLevel_Bern::Advance_ItemUpgradeNpcWalk()
{
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	// 판단 1. localCharacter의 멤버 Get_Transform에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == localCharacter)
	{
		m_isWalkingToItemUpgradeNpc = false;
		return;
	}

	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	if (nullptr == transform)
	{
		return;
	}

	// Update_ItemUpgradeNpcInteraction이 캐릭터를 멈추게 한 것과 같은 상호작용 범위를 사용한다.
	constexpr f32_t INTERACTION_RADIUS = 3.f;
	const vector_t vCharacterPos = transform->Get_State(STATE::POSITION);
	const vector_t vDelta = XMVectorSubtract(vCharacterPos, XMLoadFloat3(&m_vItemUpgradeNpcPosition));
	const f32_t fDistanceSq = XMVectorGetX(XMVector3LengthSq(XMVectorSetY(vDelta, 0.f)));

	if (fDistanceSq > INTERACTION_RADIUS * INTERACTION_RADIUS)
	{
		return;
	}

	m_isWalkingToItemUpgradeNpc = false;
	CClientUIManager::Get().Open_ItemUpgradeWindow();
}

bool_t CLevel_Bern::Ready_ServiceNpcs(const string& areaId)
{
	// Data/UI/WorldMap/WorldMapNpcSymbols.json에서
	// 모루 기호(Minimap_Symbol_158)가 붙은 두 배치가 수리 NPC다. 위의
	// 장비 강화 NPC인 npc.bern.schmidt는 망치 기호를 쓴다.
	static constexpr const char* REPAIR_NPC_PLACEMENT_IDS[] = {
		"npc.bern.src.31",
		"npc.bern.src.48",
	};

	const std::filesystem::path documentPath =
		CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / areaId / "Gameplay.world.json");
	error_code pathError;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (documentPath.empty() || !std::filesystem::is_regular_file(documentPath, pathError) || pathError)
	{
		return false;
	}

	CWorldGameplayDocument document;
	string status;

	if (!document.Load(documentPath, areaId, status))
	{
		return false;
	}

	vector<SERVICE_NPC> staged;

	// 판단 2. staged에 넣을 값은 document.Get_Placements()의 각 항목에서 가져온다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		if (WORLD_PLACEMENT_KIND::NPC != placement.eKind)
		{
			continue;
		}

		const bool_t isRepair = std::any_of(
			std::begin(REPAIR_NPC_PLACEMENT_IDS),
			std::end(REPAIR_NPC_PLACEMENT_IDS),
			[&placement](const char* pId)
			{
				return placement.placementId == pId;
			});

		if (isRepair)
		{
			staged.push_back({placement.placementId, placement.position, NPC_SERVICE::REPAIR});
		}
		else if (nullptr != CItemCatalog::Find_ShopByNpc(placement.placementId))
		{
			staged.push_back({placement.placementId, placement.position, NPC_SERVICE::SHOP});
		}
	}

	m_ServiceNpcs = std::move(staged);

	return !m_ServiceNpcs.empty();
}

void CLevel_Bern::Update_ServiceNpcInteraction()
{
	const bool_t isRightMouseDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(DIM::RB) & 0x80);

	const bool_t isRightMousePressed = isRightMouseDown && !m_wasRightMouseDownForServiceNpcInteract;

	m_wasRightMouseDownForServiceNpcInteract = isRightMouseDown;

	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	if (m_ServiceNpcs.empty() || !isRightMousePressed || 0 == (CGameInstance::Get().Get_DIMouseState(DIM::RB) & 0x80) ||
		nullptr == localCharacter || nullptr == m_pCamera || !m_pCamera->Is_FollowEnabled())
	{
		return;
	}

	vector_t rayOrigin{}, rayDirection{};

	if (!CPlayerController::Try_PickWorldRay(rayOrigin, rayDirection))
	{
		return;
	}

	rayDirection = XMVector3Normalize(rayDirection);

	constexpr f32_t NPC_CLICK_RADIUS = 1.5f;
	f32_t fBestRayParameter = FLT_MAX;
	const SERVICE_NPC* pHit = nullptr;

	for (const SERVICE_NPC& npc : m_ServiceNpcs)
	{
		const vector_t vNpcPos = XMLoadFloat3(&npc.vPosition);
		const f32_t fRayParameter = XMVectorGetX(XMVector3Dot(XMVectorSubtract(vNpcPos, rayOrigin), rayDirection));

		if (fRayParameter < 0.f)
		{
			continue;
		}

		const vector_t vClosestPoint = XMVectorAdd(rayOrigin, XMVectorScale(rayDirection, fRayParameter));
		const f32_t fDistanceSq = XMVectorGetX(XMVector3LengthSq(XMVectorSubtract(vNpcPos, vClosestPoint)));

		if (fDistanceSq > NPC_CLICK_RADIUS * NPC_CLICK_RADIUS)
		{
			continue;
		}

		if (fRayParameter < fBestRayParameter)
		{
			fBestRayParameter = fRayParameter;
			pHit = &npc;
		}
	}

	// 판단 1. pHit의 멤버 strPlacementId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pHit)
	{
		return;
	}

	m_PlayerController.Suppress_MoveClickThisFrame();
	CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	m_strServiceNpcPlacementId = pHit->strPlacementId;
	m_isWalkingToServiceNpc = true;

	/* Update_ItemUpgradeNpcInteraction과 같은 방식으로 캐릭터가
	다가온 방향의 상호작용 범위 안쪽에 멈춘다. */
	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	// 판단 2. transform의 참조를 얻은 경우에만 멤버 Get_State에 접근한다.
	if (nullptr != transform)
	{
		const vector_t vNpcPos = XMLoadFloat3(&pHit->vPosition);
		const vector_t vCharacterPos = transform->Get_State(STATE::POSITION);
		vector_t vTowardCharacter = XMVectorSubtract(vCharacterPos, vNpcPos);
		vTowardCharacter = XMVectorSetY(vTowardCharacter, 0.f);
		constexpr f32_t INTERACTION_RADIUS = 3.f;
		float3_t goal{};

		if (XMVectorGetX(XMVector3LengthSq(vTowardCharacter)) < 0.01f)
		{
			goal = pHit->vPosition;
		}
		else
		{
			vTowardCharacter = XMVector3Normalize(vTowardCharacter);
			XMStoreFloat3(&goal, XMVectorAdd(vNpcPos, XMVectorScale(vTowardCharacter, INTERACTION_RADIUS * 0.7f)));
			goal.y = pHit->vPosition.y;
		}

		m_PlayerController.Request_MoveToPoint(goal);
	}
}

void CLevel_Bern::Advance_ServiceNpcWalk()
{
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();
	const auto npcIt = std::find_if(
		m_ServiceNpcs.begin(),
		m_ServiceNpcs.end(),
		[this](const SERVICE_NPC& npc)
		{
			return npc.strPlacementId == m_strServiceNpcPlacementId;
		});

	if (nullptr == localCharacter || m_ServiceNpcs.end() == npcIt)
	{
		m_isWalkingToServiceNpc = false;
		return;
	}

	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	// 판단 1. transform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == transform)
	{
		return;
	}

	// Update_ServiceNpcInteraction이 캐릭터를 멈추게 한 것과 같은 상호작용 범위를 사용한다.
	constexpr f32_t INTERACTION_RADIUS = 3.f;
	const vector_t vCharacterPos = transform->Get_State(STATE::POSITION);
	const vector_t vDelta = XMVectorSubtract(vCharacterPos, XMLoadFloat3(&npcIt->vPosition));
	const f32_t fDistanceSq = XMVectorGetX(XMVector3LengthSq(XMVectorSetY(vDelta, 0.f)));

	if (fDistanceSq > INTERACTION_RADIUS * INTERACTION_RADIUS)
	{
		return;
	}

	m_isWalkingToServiceNpc = false;

	// 판단 2. NPC_SERVICE::SHOP 상태에 들어온 경우의 동작은 Open_ShopWindow 호출로 처리한다.
	if (NPC_SERVICE::SHOP == npcIt->eService)
	{
		CClientUIManager::Get().Open_ShopWindow(npcIt->strPlacementId);
	}
	else
	{
		CClientUIManager::Get().Open_RepairWindow();
	}
}

bool_t CLevel_Bern::Ready_ShipNpcs(const string& areaId)
{
	m_ShipNpcPositions.clear();
	m_iWalkingToShipNpc = -1;

	const std::filesystem::path documentPath =
		CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / areaId / "Gameplay.world.json");
	error_code pathError;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (documentPath.empty() || !std::filesystem::is_regular_file(documentPath, pathError) || pathError)
	{
		Write_EffectFailureDiagnostic(
			"ship.npc.ready",
			"area=" + areaId + " count=0 reason=world document missing: " + documentPath.string());
		return false;
	}

	CWorldGameplayDocument document;
	string status;

	// 판단 2. Write_EffectFailureDiagnostic도 areaId를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!document.Load(documentPath, areaId, status))
	{
		Write_EffectFailureDiagnostic(
			"ship.npc.ready",
			"area=" + areaId + " count=0 reason=world document rejected: " + status);
		return false;
	}

	constexpr const char* SHIP_NPC_ARCHETYPE_PREFIX = "NPC_SHIP_";

	// 판단 3. m_ShipNpcPositions에 넣을 값은 document.Get_Placements()의 각 항목에서 가져온다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		if (WORLD_PLACEMENT_KIND::NPC == placement.eKind && placement.isEnabled &&
			0 == placement.archetypeId.rfind(SHIP_NPC_ARCHETYPE_PREFIX, 0))
		{
			m_ShipNpcPositions.push_back(placement.position);
		}
	}

	Write_EffectFailureDiagnostic(
		"ship.npc.ready",
		"area=" + areaId + " count=" + std::to_string(m_ShipNpcPositions.size()) + " doc=" + documentPath.string());

	return !m_ShipNpcPositions.empty();
}

void CLevel_Bern::Update_ShipNpcInteraction()
{
	const bool_t isRightMouseDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(DIM::RB) & 0x80);

	const bool_t isRightMousePressed = isRightMouseDown && !m_wasRightMouseDownForShipNpcInteract;

	m_wasRightMouseDownForShipNpcInteract = isRightMouseDown;

	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	if (m_ShipNpcPositions.empty() || !isRightMousePressed ||
		0 == (CGameInstance::Get().Get_DIMouseState(DIM::RB) & 0x80) || nullptr == localCharacter ||
		nullptr == m_pCamera || !m_pCamera->Is_FollowEnabled())
	{
		return;
	}

	vector_t rayOrigin{}, rayDirection{};

	if (!CPlayerController::Try_PickWorldRay(rayOrigin, rayDirection))
	{
		return;
	}

	rayDirection = XMVector3Normalize(rayDirection);

	/* 두 NPC가 가까이 있어 함께 선택될 수 있으면 클릭 광선에 더 가까운 NPC를 선택한다. */
	constexpr f32_t NPC_CLICK_RADIUS = 1.5f;
	int32_t iPicked = -1;
	f32_t fBestDistanceSq = NPC_CLICK_RADIUS * NPC_CLICK_RADIUS;

	for (size_t i = 0; i < m_ShipNpcPositions.size(); ++i)
	{
		const vector_t vNpcPos = XMLoadFloat3(&m_ShipNpcPositions[i]);
		const f32_t fRayParameter = XMVectorGetX(XMVector3Dot(XMVectorSubtract(vNpcPos, rayOrigin), rayDirection));

		if (fRayParameter < 0.f)
		{
			continue;
		}

		const vector_t vClosestPoint = XMVectorAdd(rayOrigin, XMVectorScale(rayDirection, fRayParameter));
		const f32_t fDistanceSq = XMVectorGetX(XMVector3LengthSq(XMVectorSubtract(vNpcPos, vClosestPoint)));

		if (fDistanceSq <= fBestDistanceSq)
		{
			fBestDistanceSq = fDistanceSq;
			iPicked = static_cast<int32_t>(i);
		}
	}

	if (iPicked < 0)
	{
		return;
	}

	m_PlayerController.Suppress_MoveClickThisFrame();
	CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	m_iWalkingToShipNpc = iPicked;
	Write_EffectFailureDiagnostic(
		"ship.npc.clicked",
		"index=" + std::to_string(iPicked) +
			" npc=" + std::to_string(m_ShipNpcPositions[static_cast<size_t>(iPicked)].x) + "," +
			std::to_string(m_ShipNpcPositions[static_cast<size_t>(iPicked)].y) + "," +
			std::to_string(m_ShipNpcPositions[static_cast<size_t>(iPicked)].z));

	/* 캐릭터가 서 있는 방향에서 상호작용 범위 바로 안쪽에 멈춘다. */
	const float3_t& npcPosition = m_ShipNpcPositions[static_cast<size_t>(iPicked)];
	const vector_t vNpcPos = XMLoadFloat3(&npcPosition);
	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	// 판단 1. transform의 참조를 얻은 경우에만 멤버 Get_State에 접근한다.
	if (nullptr != transform)
	{
		vector_t vTowardCharacter = XMVectorSubtract(transform->Get_State(STATE::POSITION), vNpcPos);
		vTowardCharacter = XMVectorSetY(vTowardCharacter, 0.f);
		constexpr f32_t INTERACTION_RADIUS = 3.f;
		float3_t goal{};

		if (XMVectorGetX(XMVector3LengthSq(vTowardCharacter)) < 0.01f)
		{
			goal = npcPosition;
		}
		else
		{
			vTowardCharacter = XMVector3Normalize(vTowardCharacter);
			XMStoreFloat3(&goal, XMVectorAdd(vNpcPos, XMVectorScale(vTowardCharacter, INTERACTION_RADIUS * 0.7f)));
			goal.y = npcPosition.y;
		}

		m_PlayerController.Request_MoveToPoint(goal);
	}
}

void CLevel_Bern::Advance_ShipNpcWalk()
{
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	if (nullptr == localCharacter || static_cast<size_t>(m_iWalkingToShipNpc) >= m_ShipNpcPositions.size())
	{
		m_iWalkingToShipNpc = -1;
		return;
	}

	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	// 판단 1. transform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == transform)
	{
		return;
	}

	constexpr f32_t INTERACTION_RADIUS = 3.f;
	const vector_t vDelta = XMVectorSubtract(
		transform->Get_State(STATE::POSITION),
		XMLoadFloat3(&m_ShipNpcPositions[static_cast<size_t>(m_iWalkingToShipNpc)]));

	if (XMVectorGetX(XMVector3LengthSq(XMVectorSetY(vDelta, 0.f))) > INTERACTION_RADIUS * INTERACTION_RADIUS)
	{
		return;
	}

	m_iWalkingToShipNpc = -1;
	Write_EffectFailureDiagnostic(
		"ship.window.open",
		"requested: the character is inside the ship NPC interaction radius");
	CClientUIManager::Get().Open_ShipWindow();
}

void CLevel_Bern::Clear_AnchorMarker()
{
	if (0u != m_iAnchorMarkerHandle)
	{
		EFFECT_WORLD_ROOT_HANDLE handle{};
		handle.iValue = m_iAnchorMarkerHandle;
		CEffectPresentationService::Stop_WorldRoot(handle);
	}

	m_iAnchorMarkerHandle = 0u;
	m_bAnchorMarkerPlaced = false;
}

bool_t CLevel_Bern::Ready_EntranceCinematic()
{
	if (s_hasPresentedBernEntranceThisSession)
	{
		m_bEntranceCinematicDone = true;
		return true;
	}

	const std::filesystem::path path = CProjectDataRoot::Resolve(L"Encounters/Bern/BernEntranceCamera.json");
	error_code fileError;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (path.empty() || !std::filesystem::is_regular_file(path, fileError))
	{
		return false;
	}

	string status;

	if (!Parse_BernEntranceCamera(path, m_EntranceCameraCue, status))
	{
		OutputDebugStringA(("[Level_Bern] Entrance cinematic was isolated: " + status + "\n").c_str());
		m_EntranceCameraCue = VALTAN_CINEMATIC_CAMERA_CUE{};
		return false;
	}

	m_hasEntranceCameraCue = true;

	return true;
}

// 호출 위치 · CLevel_Bern::Update
void CLevel_Bern::Update_EntranceCinematic(const f32_t fTimeDelta)
{
	if (!m_hasEntranceCameraCue || m_bEntranceCinematicDone || nullptr == m_pCamera)
	{
		return;
	}

	if (!m_bEntranceCinematicApplied)
	{
		m_bEntranceRestoreFollowRequested = m_pCamera->Is_FollowRequested();
		m_pEntranceRestoreTarget = m_pCamera->Get_FollowTarget();
		m_pCamera->Set_FollowEnabled(false);
		m_pCamera->Set_FollowTarget(nullptr);

		// 판단 1. m_bEntranceCinematicApplied 갱신은 Begin_PresentationOverride 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두
		// 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (!m_pCamera->Begin_PresentationOverride(
				BERN_ENTRANCE_CINEMATIC_OWNER_ID,
				CCamera::PRESENTATION_PRIORITY::SERVER_CINEMATIC))
		{
			Clear_EntranceGeometryOverrides();
			m_pCamera->Set_FollowTarget(m_pEntranceRestoreTarget.lock());
			m_pCamera->Set_FollowEnabled(m_bEntranceRestoreFollowRequested);
			m_bEntranceCinematicDone = true;

			if (m_bDebugEntranceReplayActive)
			{
				m_bDebugEntranceReplayActive = false;
				m_strDebugEntranceReplayStatus = "Cannot start Bern cutscene: camera ownership changed.";
			}

			return;
		}

		m_bEntranceCinematicApplied = true;
		m_fEntranceCinematicSeconds = 0.f;
	}
	else if (nullptr != m_pCamera->Get_FollowTarget())
	{
		/* 로컬 캐릭터가 스폰되면 복제 계층이 추적 카메라 대상을 다시
		   연결한다. 입장 연출 카메라가 화면을 소유하는 동안 연결을 잠시
		   풀되 복귀할 최신 대상은 보관한다. */
		m_pEntranceRestoreTarget = m_pCamera->Get_FollowTarget();
		m_pCamera->Set_FollowEnabled(false);
		m_pCamera->Set_FollowTarget(nullptr);
	}

	// Esc의 첫 눌림·연출 완료·자세 적용 실패 모두 End_EntranceCinematic에서 카메라와 맵 표현을 반환한다.
	const bool_t isEscapeDown = 0 != (CGameInstance::Get().Get_DIKeyState(DIK_ESCAPE) & 0x80);

	const bool_t wasEscapePressed = isEscapeDown && !m_wasEscapeDownForEntranceSkip;

	m_wasEscapeDownForEntranceSkip = isEscapeDown;

	if (wasEscapePressed)
	{
		s_hasPresentedBernEntranceThisSession = true;
		End_EntranceCinematic();
		return;
	}

	if (std::isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		m_fEntranceCinematicSeconds += (std::min)(fTimeDelta, 0.1f) * BERN_ENTRANCE_PLAYBACK_RATE;
	}

	VALTAN_CINEMATIC_CAMERA_POSE pose{};
	const bool_t sampled =
		CValtanCinematicCameraController::Sample_Cue(m_EntranceCameraCue, m_fEntranceCinematicSeconds, pose);

	if (sampled && s_bernEntranceFovYOverride)
	{
		pose.fFovYDegrees = *s_bernEntranceFovYOverride;
	}

	if (!sampled ||
		!m_pCamera
			 ->Apply_PresentationPose(BERN_ENTRANCE_CINEMATIC_OWNER_ID, pose.vEye, pose.vLookAt, pose.fFovYDegrees))
	{
		if (m_bDebugEntranceReplayActive)
		{
			m_bDebugEntranceReplayActive = false;
			m_strDebugEntranceReplayStatus = "Bern cutscene stopped: camera pose or ownership is unavailable.";
		}

		End_EntranceCinematic();
		return;
	}

	// 로드·소유권 획득·자세 적용이 실패하면 최초 방문 연출을 재생한 것으로 기록하지 않는다.
	s_hasPresentedBernEntranceThisSession = true;

	if (m_fEntranceCinematicSeconds >= static_cast<f32_t>(m_EntranceCameraCue.iDurationMs) * 0.001f)
	{
		End_EntranceCinematic();
	}
}

void CLevel_Bern::End_EntranceCinematic()
{
	Clear_EntranceGeometryOverrides();

	if (m_bEntranceCinematicApplied && nullptr != m_pCamera)
	{
		(void)m_pCamera->End_PresentationOverride(BERN_ENTRANCE_CINEMATIC_OWNER_ID);
		m_pCamera->Set_FollowTarget(m_pEntranceRestoreTarget.lock());
		m_pCamera->Set_FollowEnabled(m_bEntranceRestoreFollowRequested);
	}

	m_pEntranceRestoreTarget.reset();
	m_bEntranceRestoreFollowRequested = false;
	m_bEntranceCinematicApplied = false;
	m_bEntranceCinematicDone = true;

	if (m_bDebugEntranceReplayActive)
	{
		m_bDebugEntranceReplayActive = false;
		m_strDebugEntranceReplayStatus = "Bern cutscene completed.";
	}
}

// 재생 준비·실패·전환·종료는 이 Level이 쓰던 임시 geometry 상태만 반환한다.
// 모델 저작 결과와 일반 LOD/HLOD 정책은 Runtime의 기본 선택으로 남기며,
// 컷신 카메라가 전체 맵 비율·거리 숨김·성 전용 프록시를 다시 활성화하지 않는다.
void CLevel_Bern::Clear_EntranceGeometryOverrides()
{
	m_MapAssetManager.End_CutsceneDistanceCull();
	m_MapAssetManager.End_CutsceneTargetedGeometry();
	m_MapAssetManager.Set_CutsceneGeometryPreviewMode(Engine::MESH_LOD_PREVIEW_MODE::AUTO, false);
}

bool_t CLevel_Bern::Can_DebugEntranceReplay(string& outStatus) const
{
	// 판단 1. 현재 활성 레벨과 BERN의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (s_pActiveInstance != this || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::BERN) ||
		nullptr == m_pCamera)
	{
		outStatus = "Enter Bern before starting its cutscene.";
		return false;
	}

	if (m_bEntranceCinematicApplied || m_bDebugEntranceReplayActive ||
		(m_hasEntranceCameraCue && !m_bEntranceCinematicDone))
	{
		outStatus = "The Bern cutscene is already playing or waiting to start.";
		return false;
	}

	if (m_bReturningToCharacterSelect || CLevelTransitionService::Is_Pending() ||
		CCharacterSelectionState::Is_RestorePending() || m_Replication.Has_PendingConnectionLoss())
	{
		outStatus = "Finish the level transfer or character restore before replaying.";
		return false;
	}

	if (m_pCamera->Is_PresentationOverrideActive())
	{
		outStatus = "Another presentation currently owns the camera.";
		return false;
	}
#ifdef _DEBUG
	// 판단 2. Release에는 저작 도구가 없으므로 이 추가 충돌 검사만 Debug 경계에 남긴다.
	if (m_bMapAuthoringActive || m_MapAssetManager.Has_DebugPlacementPreview() ||
		m_PlayerController.Is_DebugPlayerPlacementArmed() || m_PlayerController.Is_DebugPlayerPlacementPending())
	{
		outStatus = "Finish the map preview or Move Player operation before replaying.";
		return false;
	}
#endif
	outStatus.clear();

	return true;
}

void CLevel_Bern::Consume_DebugEntranceReplay()
{
	if (!m_bDebugEntranceReplayRequested)
	{
		return;
	}

	m_bDebugEntranceReplayRequested = false;

	if (!Can_DebugEntranceReplay(m_strDebugEntranceReplayStatus))
	{
		return;
	}

	// 판단 1. 첫 방문 기록은 프로세스 전체가 공유해 재진입 시 자동 큐 로드를
	// 건너뛸 수 있다. 자동 재생 기록은 유지하고 누락된 큐만 준비한다.
	VALTAN_CINEMATIC_CAMERA_CUE candidate;
	const VALTAN_CINEMATIC_CAMERA_CUE* cue = &m_EntranceCameraCue;

	if (!m_hasEntranceCameraCue)
	{
		const auto path = CProjectDataRoot::Resolve(L"Encounters/Bern/BernEntranceCamera.json");
		string status;

		if (!Parse_BernEntranceCamera(path, candidate, status))
		{
			m_strDebugEntranceReplayStatus = "Cannot start Bern cutscene: " + status;
			return;
		}

		cue = &candidate;
	}

	VALTAN_CINEMATIC_CAMERA_POSE firstPose{};

	if (!CValtanCinematicCameraController::Sample_Cue(*cue, 0.f, firstPose))
	{
		m_strDebugEntranceReplayStatus = "Cannot start Bern cutscene: the first camera pose is invalid.";
		return;
	}

	if (!m_hasEntranceCameraCue)
	{
		m_EntranceCameraCue = std::move(candidate);
		m_hasEntranceCameraCue = true;
	}

	Clear_EntranceGeometryOverrides();
	m_bEntranceCinematicDone = false;
	m_fEntranceCinematicSeconds = 0.f;
	m_wasEscapeDownForEntranceSkip = 0 != (CGameInstance::Get().Get_DIKeyState(DIK_ESCAPE) & 0x80);
	m_bDebugEntranceReplayActive = true;
	m_strDebugEntranceReplayStatus = "Playing Bern cutscene. Esc skips.";
}
NS_END

/* 부두 트리거 앞 수면의 금빛 정박 영역은 EFTable_VoyageAnchorVolume의
   Prop ITR_10297 DockingVolume이다. 저작 뷰어
   문서에 부두 트리거가 있는 위치에만 두어 서버가 제공하는 승선 지점과 맞춘다. */
NS_BEGIN(Client)

CPlayerController& CLevel_Bern::Get_PlayerController()
{
	return m_PlayerController;
}

void CLevel_Bern::Drain_ChatLines(vector<CClientReplication::CHAT_LINE>& outLines)
{
	m_Replication.Drain_ChatLines(outLines);
}

void CLevel_Bern::Collect_MinimapMarkers(CClientReplication::MINIMAP_MARKER_SNAPSHOT& outSnapshot) const
{
	m_Replication.Collect_MinimapMarkers(outSnapshot);
}

bool_t CLevel_Bern::Is_ValtanEntryModalOpen() const
{
	return nullptr != m_pValtanEntryView && m_pValtanEntryView->Is_Open();
}

void CLevel_Bern::Render_ValtanEntryModalText()
{
	// 판단 1. m_pValtanEntryView의 참조를 얻은 경우에만 멤버 RenderText에 접근한다.
	if (nullptr != m_pValtanEntryView)
	{
		m_pValtanEntryView->RenderText();
	}
}

void CLevel_Bern::Update_ValtanEntryModal(f32_t fTimeDelta)
{
	const auto intent = m_pValtanEntryView->Update(fTimeDelta);

	// 판단 1. m_pPlayerCommandSink의 멤버 Request_ColosseumQueueJoin에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pPlayerCommandSink)
	{
		return;
	}

	if (CRaidEntryPreviewView::RAID_ENTRY_INTENT::COLOSSEUM_JOIN == intent.eKind)
	{
		// 콜로세움 초대를 수락하면 서버가 대기열에 넣고 인원이 차면 팀과 BERN → COLOSSEUM 이동을
		// 준비한다. 클라이언트는 Pump_ServerApprovedWorldTransfer에서
		// S2C_ENTER_ACCEPTED를 받은 뒤 따른다. 요청 전송이 거부되면 대기 창을 닫는다.
		CLevelTransitionService::Clear_ColosseumMatch();

		if (!m_pPlayerCommandSink->Request_ColosseumQueueJoin(
				m_iNextNpcEntryConfirmSequence++,
				m_strValtanEntryNpcPlacementId))
		{
			m_pValtanEntryView->Close_ColosseumWait();
		}
	}
	else if (CRaidEntryPreviewView::RAID_ENTRY_INTENT::COLOSSEUM_LEAVE == intent.eKind)
	{
		(void)m_pPlayerCommandSink->Request_ColosseumQueueLeave(m_iNextNpcEntryConfirmSequence++);
	}
	// 판단 2. CRaidEntryPreviewView::RAID_ENTRY_INTENT::PROPOSE 상태에 들어온 경우의 동작은 Request_RaidEntryPropose
	// 호출로 처리한다.
	else if (CRaidEntryPreviewView::RAID_ENTRY_INTENT::PROPOSE == intent.eKind)
	{
		// 입장하기 -> 파티 전원 수락 투표 발의(솔로는 인원 1명 투표). 즉시 전송하지 않고
		// 서버가 파티 전원에게 프롬프트를 보낸다.
		m_pPlayerCommandSink->Request_RaidEntryPropose(
			m_iNextNpcEntryConfirmSequence++,
			m_strValtanEntryNpcPlacementId,
			intent.eTarget);
	}
	// 판단 2-1. CRaidEntryPreviewView::RAID_ENTRY_INTENT::RESPOND 상태에 들어온 경우의 동작은
	// Request_RaidEntryRespond 호출로 처리한다.
	else if (CRaidEntryPreviewView::RAID_ENTRY_INTENT::RESPOND == intent.eKind)
	{
		m_pPlayerCommandSink->Request_RaidEntryRespond(
			m_iNextNpcEntryConfirmSequence++,
			intent.iProposalId,
			intent.bAccepted);
	}
}

// 호출 위치 · CLevel_Bern::Update_InteractionsAndController
void CLevel_Bern::Update_ShipCamera(const f32_t fTimeDelta)
{
	// 판단 1. m_pCamera의 멤버 Set_FollowPose에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCamera)
	{
		return;
	}

	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	const VEHICLE_ACTOR_ENTRY* pVehicle =
		(player.isValid && 0u != player.iVehicleId) ? CActorCatalog::Find_Vehicle(player.iVehicleId) : nullptr;
	const bool_t onShip = nullptr != pVehicle && pVehicle->isShip;
	const ARENA_CAMERA_PROFILE& base = m_FollowCameraProfile;

	if (!onShip)
	{
		if (!m_bShipCameraActive)
		{
			return;
		}

		const float3_t look = CArenaCameraProfile::LookOffset(base);

		if (m_pCamera->Set_FollowPose(
				base.positionOffset,
				look,
				base.rotationDegrees.z,
				base.fovYDegrees,
				base.followResponse))
		{
			m_bShipCameraActive = false;
			Write_EffectFailureDiagnostic(
				"ship.camera.applied",
				"restored the map camera: distance=" + std::to_string(base.focusDistance) +
					" fovY=" + std::to_string(base.fovYDegrees));
		}

		return;
	}

	/* 기본 선박 VoyageShip.Camera_Ocean의 EFTable_CameraSetting
	   1001 줌 단계를 Data/Camera/Bern.camera.json의 "shipCamera"에
	   원본 단위로 저장한다. 원본 선체의 LookInfo 배율은 0.26~0.5이고 여기서는 1이므로
	   ZoomDist와 RelativeZ를 원본 배율로 나눠 탑승 구도를 맞춘다. 피치·요는 2026-09-14
	   복원의 (x, z, -y) 축을 쓰고 FOV는 16:9의 수평 시야각이다. */
	const ARENA_SHIP_CAMERA& lens = base.shipCamera;
	f32_t meshScale = 1.f;

	for (const ARENA_SHIP_MESH_SCALE& row : lens.shipMeshScales)
	{
		if (row.vehicleId == player.iVehicleId)
		{
			meshScale = row.scale;
		}
	}

	bool_t inAnchorVolume = false;

	if (const shared_ptr<CTransform> pTarget = m_pCamera->Get_FollowTarget())
	{
		float3_t position{};

		XMStoreFloat3(&position, pTarget->Get_State(STATE::POSITION));
		inAnchorVolume = lens.anchorVolume.z > 0.f &&
						 std::abs(position.x - lens.anchorVolume.x) <= lens.anchorVolume.z &&
						 std::abs(position.z - lens.anchorVolume.y) <= lens.anchorVolume.z;
	}

	const bool_t boarding = !m_bShipCameraActive;
	const uint32_t previousStep = m_iShipZoomStep;
	const uint32_t stepCount = static_cast<uint32_t>(lens.zoomSteps.size());

	// 승선하거나 정박 영역 경계를 넘으면 해당 구역의 줌 단계를 적용해 항구에서는
	// 가까이, 먼바다에서는 넓게 본다. 휠로 단계 사이를 이동할 수 있다.
	if (boarding || inAnchorVolume != m_bShipInAnchorVolume)
	{
		m_iShipZoomStep = (std::min)((inAnchorVolume ? lens.anchorStep : lens.openSeaStep), stepCount) - 1u;
	}

	m_bShipInAnchorVolume = inAnchorVolume;

	const int32_t wheel = CGameInstance::Get().Get_DIMouseMove(DIMM::WHEEL);

	if (!boarding && 0 != wheel && GetForegroundWindow() == g_hWnd && !CGameInstance::Get().IsMouseInputBlocked() &&
		!ImGui::GetIO().WantCaptureMouse && !CUIInputRouter::Get().Is_MouseClaimedThisFrame() &&
		!m_pCamera->Is_PresentationOverrideActive())
	{
		// 휠을 올리면 ZoomIn이다. 1단계 먼바다에서 2단계 연안, 3단계 선박 순으로 가까워진다.
		if (wheel > 0 && m_iShipZoomStep + 1u < stepCount)
		{
			++m_iShipZoomStep;
		}
		else if (wheel < 0 && m_iShipZoomStep > 0u)
		{
			--m_iShipZoomStep;
		}
	}

	const ARENA_SHIP_CAMERA_STEP& step = lens.zoomSteps[m_iShipZoomStep];
	const SHIP_LENS target{
		step.zoomDistCm * 0.01f / meshScale,
		-step.sourcePitchDegrees,
		step.sourceYawDegrees + 90.f,
		step.fovXDegrees,
		step.relativeZCm * 0.01f / meshScale};

	if (boarding)
	{
		m_ShipLens = target;
	}
	else if (std::isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		// 원본처럼 목표 단계에 설정된 보간 비율로 카메라를 부드럽게 이동한다.
		const f32_t alpha = -std::expm1(-step.interpolationRatio * fTimeDelta);

		m_ShipLens.distanceMeters += (target.distanceMeters - m_ShipLens.distanceMeters) * alpha;
		m_ShipLens.pitchDegrees += (target.pitchDegrees - m_ShipLens.pitchDegrees) * alpha;
		m_ShipLens.yawDegrees += (target.yawDegrees - m_ShipLens.yawDegrees) * alpha;
		m_ShipLens.fovXDegrees += (target.fovXDegrees - m_ShipLens.fovXDegrees) * alpha;
		m_ShipLens.focusOffsetYMeters += (target.focusOffsetYMeters - m_ShipLens.focusOffsetYMeters) * alpha;
	}

	const f32_t fovY =
		XMConvertToDegrees(2.f * atanf(tanf(XMConvertToRadians(m_ShipLens.fovXDegrees) * 0.5f) * 9.f / 16.f));
	const auto rotation = XMMatrixRotationRollPitchYaw(
		XMConvertToRadians(m_ShipLens.pitchDegrees),
		XMConvertToRadians(m_ShipLens.yawDegrees),
		0.f);
	float3_t forward;

	XMStoreFloat3(&forward, XMVector3TransformNormal(XMVectorSet(0.f, 0.f, 1.f, 0.f), rotation));

	const float3_t shipLook(0.f, m_ShipLens.focusOffsetYMeters, 0.f);
	const float3_t eye(
		shipLook.x - forward.x * m_ShipLens.distanceMeters,
		shipLook.y - forward.y * m_ShipLens.distanceMeters,
		shipLook.z - forward.z * m_ShipLens.distanceMeters);
	const bool_t applied =
		boarding ? m_pCamera->Set_FollowPose(eye, shipLook, base.rotationDegrees.z, fovY, lens.followResponse)
				 : m_pCamera->Set_FollowLens(eye, shipLook, fovY);

	/* 승선과 줌 단계 변경마다 한 줄 기록한다. 구도 문제인지 렌즈 적용
	   실패인지, 정박 영역이 단계를 고르지 못했는지 구분할 수 있다. */
	if (boarding || previousStep != m_iShipZoomStep)
	{
		Write_EffectFailureDiagnostic(
			"ship.camera.applied",
			"vehicle=" + std::to_string(player.iVehicleId) + " applied=" + string(applied ? "1" : "0") + " step=" +
				std::to_string(m_iShipZoomStep + 1u) + " anchorVolume=" + string(inAnchorVolume ? "1" : "0") +
				" meshScale=" + std::to_string(meshScale) + " targetDistance=" + std::to_string(target.distanceMeters) +
				" targetPitch=" + std::to_string(target.pitchDegrees) +
				" targetFovX=" + std::to_string(target.fovXDegrees) + " fovY=" + std::to_string(fovY));
	}

	if (boarding && applied)
	{
		m_bShipCameraActive = true;
	}
}

void CLevel_Bern::Poll_RaidEntryVote()
{
	// 판단 1. m_pValtanEntryView의 멤버 Open_VoteConfirm에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pValtanEntryView)
	{
		return;
	}

	// 프롬프트 수신 -> 수락/거절 창을 연다(파티원은 입장 UI를 안 열었어도 이 창만 뜬다).
	S2C_RAID_ENTRY_PROMPT prompt{};

	if (m_Replication.Try_Consume_RaidEntryPrompt(prompt))
	{
		m_pValtanEntryView->Open_VoteConfirm(prompt.iProposalId, prompt.eTarget);
	}

	// 종료 통지 -> 거절/타임아웃/취소면 창을 닫고 Bern에 남는다. ALL_ACCEPTED는 서버가
	// 이어서 S2C_ENTER_ACCEPTED를 보내 Pump_ServerApprovedWorldTransfer가 레벨을 전환한다.
	S2C_RAID_ENTRY_VOTE vote{};

	if (m_Replication.Try_Consume_RaidEntryVote(vote) && vote.bClosed &&
		RAID_ENTRY_VOTE_RESULT::ALL_ACCEPTED != vote.eResult)
	{
		m_pValtanEntryView->Close_VoteConfirm(vote.iProposalId);
	}
}

void CLevel_Bern::Poll_ColosseumQueueState()
{
	if (nullptr == m_pValtanEntryView || nullptr == m_pPlayerCommandSink)
	{
		return;
	}

	LostArk::Shared::S2C_COLOSSEUM_QUEUE_STATE state{};

	while (m_pPlayerCommandSink->Consume_ColosseumQueueState(state))
	{
		m_pValtanEntryView->Set_ColosseumQueueState(state);
	}
}

void CLevel_Bern::Update_SystemMenuButtons()
{
	/* 입장 연출 또는 레이드 입장 창이 열린 동안은 이 표시를 숨긴다. */
	const bool_t bEntranceCinematic = m_bEntranceCinematicApplied && !m_bEntranceCinematicDone;
	const CSystemMenuButtonsView::INTENT eIntent =
		m_SystemMenuButtons.Update(!bEntranceCinematic && !Is_ValtanEntryModalOpen());

	// 판단 1. 메뉴 위의 포인터를 먼저 점유해 메뉴를 누른 클릭이 뒤의 월드 명령에도 전달되지 않게 한다.
	if (m_SystemMenuButtons.Is_PointerOver())
	{
		CGameInstance::Get().SetMouseButtonBlocked(DIM::LB, true);
		CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	}

	switch (eIntent)
	{
	case CSystemMenuButtonsView::INTENT::OPEN_OPTIONS:
		CClientUIManager::Get().Open_SystemOptionsWindow();
		break;
	case CSystemMenuButtonsView::INTENT::RETURN_TO_CHARACTER_SELECT:
		if (CLevelTransitionService::Return_ToCharacterSelect())
		{
			m_bReturningToCharacterSelect = true;
		}
		break;
	default:
		break;
	}
}

void CLevel_Bern::Try_Send_CharacterRestore()
{
	// 판단 1. 첫 Update 전에 베른 활성화가 선택한 캐릭터의 신원을 확정한다. 그래픽
	// 준비보다 먼저 복원을 요청해 첫 플레이어 명령이 복원을 앞지르지 않게 한다.
	if (m_bCharacterRestoreSent || !m_pPlayerCommandSink)
	{
		return;
	}

	CHARACTER_WORLD_STATE state{};

	if (!CCharacterSelectionState::Try_Get_ActiveWorldState(state))
	{
		m_bCharacterRestoreSent = true;
		return;
	}

	LostArk::Shared::C2S_RESTORE_CHARACTER request{};
	request.iRequestSequence = CCharacterSelectionState::Next_StateRequestSequence();
	request.Items = state.Items;
	request.iSilver = state.iSilver;
	request.iGold = state.iGold;
	request.iHonorTitleId = state.iHonorTitleId;

	if (m_pPlayerCommandSink->Request_RestoreCharacter(request))
	{
		CCharacterSelectionState::Mark_RestoreRequested(request.iRequestSequence);
		m_bCharacterRestoreSent = true;
	}
}

// 호출 위치 · CLevel_Bern::Update_InteractionsAndController
void CLevel_Bern::Update_AnchorMarker(const f32_t fTimeDelta)
{
	if (m_bAnchorMarkerPlaced || nullptr == m_pInteractPrompt || m_iAnchorMarkerAttempts >= 40u)
	{
		return;
	}

	m_fAnchorMarkerRetrySeconds -= fTimeDelta;

	if (m_fAnchorMarkerRetrySeconds > 0.f)
	{
		return;
	}

	float3_t vCenter{};
	f32_t fYawDegrees = 0.f;

	// 판단 1. m_fAnchorMarkerRetrySeconds 갱신은 Try_Get_DockPoint 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!m_pInteractPrompt->Try_Get_DockPoint(vCenter, fYawDegrees))
	{
		m_iAnchorMarkerAttempts = 40u;
		return;
	}

	m_fAnchorMarkerRetrySeconds = 0.5f;
	++m_iAnchorMarkerAttempts;
	EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
	desc.iLevelIndex = ETOUI(LEVEL::BERN);
	desc.strPlacementId = "bern.anchor.marker";
	desc.strEffectAssetId = "effect.bern.anchor.marker.marker.full.restore";
	desc.bOwnerSustainedSourceLoops = true;
	XMStoreFloat4x4(
		&desc.RootWorld,
		XMMatrixRotationY(XMConvertToRadians(fYawDegrees)) * XMMatrixTranslation(vCenter.x, vCenter.y, vCenter.z));
	EFFECT_WORLD_ROOT_HANDLE staged;
	string status;

	if (!CEffectPresentationService::Spawn_LevelPlacement(desc, staged, status))
	{
		if (m_iAnchorMarkerAttempts == 1u || m_iAnchorMarkerAttempts == 40u)
		{
			Write_EffectFailureDiagnostic("AnchorMarker.Bern", "spawn waiting: " + status);
		}

		return;
	}

	CEffectPresentationService::Commit_PendingWorldRootSpawns({staged});

	// 판단 2. m_iAnchorMarkerHandle 갱신에 필요한 staged의 조건을 먼저 확인한다.
	// !CEffectPresentationService::Update_WorldRoot(staged, desc.RootWorld)인 경우에는 이 호출을 끝낸다.
	if (!CEffectPresentationService::Update_WorldRoot(staged, desc.RootWorld))
	{
		Write_EffectFailureDiagnostic(
			"AnchorMarker.Bern",
			"activation failed: " + CEffectPresentationService::Get_Status());
		CEffectPresentationService::Stop_WorldRoot(staged);
		return;
	}

	m_iAnchorMarkerHandle = staged.iValue;
	m_bAnchorMarkerPlaced = true;
	char line[192]{};

	snprintf(
		line,
		sizeof(line),
		"placed asset=%s pos=(%.2f, %.2f, %.2f) yaw=%.1f attempts=%u",
		desc.strEffectAssetId.c_str(),
		vCenter.x,
		vCenter.y,
		vCenter.z,
		fYawDegrees,
		m_iAnchorMarkerAttempts);
	Write_EffectFailureDiagnostic("AnchorMarker.Bern", line);
}
NS_END

#ifdef _DEBUG
void CLevel_Bern::Update_ValtanEntryDebugPreviewKey()
{
	if (Is_ValtanEntryModalOpen() || ImGui::GetIO().WantTextInput || CUIInputRouter::Get().Is_TextInputActive())
	{
		return;
	}

	const bool_t isODown = 0 != (CGameInstance::Get().Get_DIKeyState(DIK_O) & 0x80);

	const bool_t wasOPressed = isODown && !m_wasODownForValtanEntryDebugPreview;

	m_wasODownForValtanEntryDebugPreview = isODown;

	// 판단 1. m_strValtanEntryNpcPlacementId 갱신에 필요한 m_pValtanEntryView의 조건을 먼저 확인한다. !wasOPressed ||
	// nullptr == m_pValtanEntryView인 경우에는 이 호출을 끝낸다.
	if (!wasOPressed || nullptr == m_pValtanEntryView)
	{
		return;
	}

	m_strValtanEntryNpcPlacementId = m_ValtanEntryNpcs.empty() ? string() : m_ValtanEntryNpcs.front().strPlacementId;
	m_isWalkingToValtanEntryNpc = false;
	m_pValtanEntryView->Open();
}

bool_t CLevel_Bern::Ready_DebugLevelChangeTriggers(const string& areaId)
{
	const std::filesystem::path documentPath =
		CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / areaId / "Gameplay.world.json");
	error_code pathError;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (documentPath.empty() || !std::filesystem::is_regular_file(documentPath, pathError) || pathError)
	{
		OutputDebugStringA(
			("[Level_Bern] Debug gameplay document is unavailable: " + documentPath.string() + "\n").c_str());
		return false;
	}

	CWorldGameplayDocument document;
	string status;

	if (!document.Load(documentPath, areaId, status))
	{
		OutputDebugStringA(("[Level_Bern] Debug gameplay document rejected: " + status + "\n").c_str());
		return false;
	}

	vector<shared_ptr<CTrigger_Box>> staged;
	const auto rollback = [&staged]()
	{
		for (const shared_ptr<CTrigger_Box>& triggerBox : staged)
		{
			// 판단 2. triggerBox의 멤버 Set_AuthoringVisible에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == triggerBox)
			{
				continue;
			}

			CGameInstance::Get().Remove_GameObject_from_Layer(
				ETOUI(LEVEL::BERN),
				TEXT("Layer_DebugWorldGameplay"),
				static_pointer_cast<CGameObject>(triggerBox));
		}

		staged.clear();
	};

	// 판단 3. staged에 넣을 값은 document.Get_Placements()의 각 항목에서 가져온다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		/* 디버그 레이어는 저작 위치를 확인하는 도구다. 베른의
		   실제 박스는 movePlayer이므로
		   changeLevel만 고르면 갑판 이동 표식이 모두 사라진다. */
		const bool_t isEnabledTrigger = placement.isEnabled && WORLD_PLACEMENT_KIND::TRIGGER_BOX == placement.eKind;

		if (!isEnabledTrigger)
		{
			continue;
		}

		CTrigger_Box::TRIGGER_BOX_DESC desc{};
		desc.placementId = placement.placementId;
		desc.position = placement.position;
		desc.halfExtents = placement.halfExtents;
		desc.yawDegrees = placement.yawDegrees;
		desc.isEnabled = true;

		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					ETOUI(LEVEL::BERN),
					TEXT("Prototype_GameObject_TriggerBox"),
					ETOUI(LEVEL::BERN),
					TEXT("Layer_DebugWorldGameplay"),
					&desc,
					&gameObject)))
		{
			rollback();
			OutputDebugStringA(
				("[Level_Bern] Debug Trigger Box clone failed: " + placement.placementId + "\n").c_str());
			return false;
		}

		shared_ptr<CTrigger_Box> triggerBox = dynamic_pointer_cast<CTrigger_Box>(gameObject);

		// 판단 3-1. triggerBox의 멤버 Set_AuthoringVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == triggerBox)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				ETOUI(LEVEL::BERN),
				TEXT("Layer_DebugWorldGameplay"),
				gameObject);
			rollback();
			OutputDebugStringA(
				("[Level_Bern] Debug Trigger Box type mismatch: " + placement.placementId + "\n").c_str());
			return false;
		}

		/* 이 복제본은 위치 진단용이며 입력을 받지 않는다.
		   Map Tool은 별도의 Layer_TriggerBoxes를
		   소유해 F1 → World Gameplay를
		   연 동안만 표시한다. 런타임 사본까지 표시하면
		   Debug 빌드의 일반 베른 화면에 모든 활성
		   트리거가 드러난다. */
		triggerBox->Set_AuthoringVisible(false);
		staged.push_back(std::move(triggerBox));
	}

	m_DebugLevelChangeTriggers = std::move(staged);
	OutputDebugStringA(
		("[Level_Bern] Debug enabled Trigger Boxes ready: " + std::to_string(m_DebugLevelChangeTriggers.size()) + "\n")
			.c_str());

	return true;
}
#endif

NS_BEGIN(Client)
unique_ptr<CLevel_Bern> CLevel_Bern::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto instance = unique_ptr<CLevel_Bern>(new CLevel_Bern(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize()))
	{
		return nullptr;
	}

	return instance;
}
NS_END
