#include "imgui.h"
#include "Client_StdDefines.h"
#include "CameraTool.h"
#include "EffectRecoveryCamera.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "Camera_Free.h"
#include "Bounding_Sphere.h"
#include "Collider.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "ClientDeveloperTools.h"
#include "Level_KoukuSaydonArena.h"
#include "ProjectDataRoot.h"
#include "ValtanCinematicCameraController.h"

static constexpr f32_t MAX_CAMERA_SHAKE_AMPLITUDE = 2.f;
static constexpr uint32_t MAX_CAMERA_SHAKE_DURATION_MS = 1000u;
static constexpr uint32_t DEFAULT_CAMERA_SHAKE_DURATION_MS = 250u;
static constexpr f32_t MIN_LOOK_AT_DUMMY_RADIUS = 0.05f;
static constexpr f32_t MAX_LOOK_AT_DUMMY_RADIUS = 5.f;
/* Both mirror the document validator so a bad new cut fails here with a
	   reason instead of only at the strict save reparse. */
static constexpr size_t MAX_DOCUMENT_CUE_COUNT = 32u;
static constexpr size_t MAX_DOCUMENT_KEYFRAME_COUNT = 4096u;
static constexpr size_t MAX_CUT_NAME_LENGTH = 128u;
static constexpr uint32_t DEFAULT_DEATH_CUT_DURATION_MS = 10000u;

// 대표 호출 위치 · CCameraTool::Import_RecoveryCameraToStage (value에 cue.strCueId 전달)
// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool_t Is_ValidCutName(const string& value)
{
	return !value.empty() && value.size() <= MAX_CUT_NAME_LENGTH &&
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

class SCOPED_WIN32_HANDLE final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	SCOPED_WIN32_HANDLE& operator=(const SCOPED_WIN32_HANDLE&) = delete;

	// 대표 호출 위치 · CCameraTool::Save
	// INVALID_HANDLE_VALUE 값이 m_Handle와 다른 경우 그리고 m_Handle가 유효한 경우 true를 반환한다.
	bool_t Is_Valid() const
	{
		return INVALID_HANDLE_VALUE != m_Handle && nullptr != m_Handle;
	}

private:
	HANDLE m_Handle = INVALID_HANDLE_VALUE;

public:
	// 생성 인자 handle로 m_Handle를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
	explicit SCOPED_WIN32_HANDLE(const HANDLE handle) : m_Handle(handle)
	{
	}
	// 객체의 수명이 끝날 때 m_Handle에 CloseHandle 적용으로 획득한 자원을 정리한다.
	~SCOPED_WIN32_HANDLE()
	{
		if (INVALID_HANDLE_VALUE != m_Handle && nullptr != m_Handle)
		{
			CloseHandle(m_Handle);
		}
	}
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	SCOPED_WIN32_HANDLE(const SCOPED_WIN32_HANDLE&) = delete;
};

static CAMERA_TOOL_ACTOR_PREVIEW_CONTEXT g_ActorPreviewContext;

// 대표 호출 위치 · CCameraTool::Resolve_RecoveryCameraRoot (value에 g_ActorPreviewContext.vBossPosition 전달)
// value.x, value.y, value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t Is_FiniteActorPosition(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

// 대표 호출 위치 · CCameraTool::Save
// path 경로를 바이너리 스트림 input으로 열어 읽는다. 읽은 데이터를 outText에 기록한다. buffer의 str 결과를 outText에 기록한다.
static bool_t Read_TextFile(const std::filesystem::path& path, string& outText, string& outStatus)
{
	ifstream input(path, std::ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (path.empty() || !input.is_open())
	{
		outStatus = "Camera source is unreadable: " + path.string();
		return false;
	}

	ostringstream buffer;
	buffer << input.rdbuf();

	if (input.bad())
	{
		outStatus = "Camera source read failed: " + path.string();
		return false;
	}

	outText = buffer.str();

	return true;
}

// 호출 위치 · CCameraTool::Save
// candidate의 값을 출력 참조 outPath로 옮긴다.
static bool_t Reserve_UniqueSiblingPath(
	const std::filesystem::path& destination, const wchar_t* marker, std::filesystem::path& outPath, string& outStatus)
{
	static std::atomic_uint64_t sequence{0u};

	for (uint32_t attempt = 0u; attempt < 1024u; ++attempt)
	{
		std::filesystem::path candidate = destination;
		candidate += wstring(marker) + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(++sequence);
		SCOPED_WIN32_HANDLE reservation(CreateFileW(
			candidate.c_str(),
			GENERIC_READ | GENERIC_WRITE,
			0,
			nullptr,
			CREATE_NEW,
			FILE_ATTRIBUTE_TEMPORARY,
			nullptr));

		if (reservation.Is_Valid())
		{
			outPath = std::move(candidate);
			return true;
		}

		const DWORD error = GetLastError();

		// 판단 1. CCameraTool::Save에서 이 반환값을 받으면 m_strStatus 값을 갱신한다.
		if (ERROR_FILE_EXISTS != error && ERROR_ALREADY_EXISTS != error)
		{
			outStatus = "Failed to reserve a unique sibling save path (Win32 " + std::to_string(error) + ").";
			return false;
		}
	}

	outStatus = "Failed to reserve a unique sibling save path after 1024 collisions.";

	return false;
}

// 호출 위치 · CCameraTool::Save (반환값을 saveLockPath에 저장)
// destination에 “.save.lock” 표기를 결합해 파일 경로를 구성한다.
static std::filesystem::path Make_SaveLockPath(const std::filesystem::path& destination)
{
	std::filesystem::path lockPath = destination;
	lockPath += L".save.lock";

	return lockPath;
}

// 호출 위치 · CCameraTool::Save
// path 경로의 파일을 지운다. 삭제 오류는 error_code로 받아 예외가 정리 경로 밖으로 전파되지 않게 한다.
static void Remove_Temporary(const std::filesystem::path& path)
{
	error_code error;
	std::filesystem::remove(path, error);
}

// 호출 위치 · CCameraTool::Apply_PreviewPose
// document.Get_Cues()에서 strCueId 값이 cueId와 일치하는 항목을 찾는다.
static const VALTAN_CINEMATIC_CAMERA_CUE* Find_DocumentCue(
	const CValtanCinematicCameraDocument& document, const string& cueId)
{
	// 판단 1. 찾지 못하면 nullptr를 반환한다.
	const auto found = std::find_if(
		document.Get_Cues().begin(),
		document.Get_Cues().end(),
		[&cueId](const VALTAN_CINEMATIC_CAMERA_CUE& cue)
		{
			return cue.strCueId == cueId;
		});

	if (document.Get_Cues().end() != found)
	{
		return &*found;
	}

	const VALTAN_CINEMATIC_CAMERA_CUE* death = document.Find_DeathCue();

	return nullptr != death && death->strCueId == cueId ? death : nullptr;
}

// 호출 위치 · CCameraTool::Render_AdvancedEditor (easing에 cue->eEasing 전달)
// easing의 VALTAN_CINEMATIC_CAMERA_EASING::LINEAR 분기는 "LINEAR"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
static const char_t* Easing_Label(const VALTAN_CINEMATIC_CAMERA_EASING easing)
{
	// 판단 1. easing의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_CINEMATIC_CAMERA_EASING::LINEAR에는 "LINEAR"이 대응한다.
	switch (easing)
	{
	case VALTAN_CINEMATIC_CAMERA_EASING::LINEAR:
		return "LINEAR";
	case VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP:
		return "SMOOTHSTEP";
	case VALTAN_CINEMATIC_CAMERA_EASING::HOLD:
		return "HOLD";
	default:
		return "INVALID";
	}
}

// 호출 위치 · CCameraTool::Render_AdvancedEditor (interpolation에 cue->eInterpolation 전달)
// interpolation의 VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR 분기는 "LINEAR"로 대응한다.
static const char_t* Interpolation_Label(const VALTAN_CINEMATIC_CAMERA_INTERPOLATION interpolation)
{
	// 판단 1. 별도 분기가 없는 값은 "INVALID"를 반환한다.
	switch (interpolation)
	{
	case VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR:
		return "LINEAR";
	case VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM:
		return "CATMULL_ROM";
	default:
		return "INVALID";
	}
}

// 대표 호출 위치 · CCameraTool::Capture_ViewPose (left에 captured.vEye 전달)
// 축별 차이의 제곱 합에서 제곱근을 구해 두 위치 사이의 거리를 반환한다.
static f32_t Distance(const float3_t& left, const float3_t& right)
{
	const f32_t deltaX = right.x - left.x;
	const f32_t deltaY = right.y - left.y;
	const f32_t deltaZ = right.z - left.z;

	return std::sqrt(deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ);
}

// 대표 호출 위치 · CCameraTool::Capture_ViewPose (value에 captured.vEye 전달)
// value.x, value.y, value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t Is_ValidAuthoringPosition(const float3_t& value)
{
	constexpr f32_t MAX_ABSOLUTE_POSITION = 100000.f;

	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) &&
		   std::abs(value.x) <= MAX_ABSOLUTE_POSITION && std::abs(value.y) <= MAX_ABSOLUTE_POSITION &&
		   std::abs(value.z) <= MAX_ABSOLUTE_POSITION;
}

// 대표 호출 위치 · CCameraTool::Capture_CurrentPose
// pose.vLookAt를 Is_ValidAuthoringPosition에 넘긴다.
static bool_t Is_ValidAuthoringPose(const VALTAN_CINEMATIC_CAMERA_POSE& pose)
{
	return Is_ValidAuthoringPosition(pose.vEye) && Is_ValidAuthoringPosition(pose.vLookAt) &&
		   std::isfinite(pose.fFovYDegrees) && pose.fFovYDegrees >= 10.f && pose.fFovYDegrees <= 120.f &&
		   Distance(pose.vEye, pose.vLookAt) > 0.001f;
}

// 호출 위치 · CCameraTool::Apply_PreviewPose (tracking에 cue->eTrackingMode 전달)
// tracking의 VALTAN_CINEMATIC_TRACKING_MODE::WORLD 분기는 "WORLD"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
static const char_t* Tracking_Label(const VALTAN_CINEMATIC_TRACKING_MODE tracking)
{
	// 판단 1. tracking의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_CINEMATIC_TRACKING_MODE::WORLD에는 "WORLD"이 대응한다.
	switch (tracking)
	{
	case VALTAN_CINEMATIC_TRACKING_MODE::WORLD:
		return "WORLD";
	case VALTAN_CINEMATIC_TRACKING_MODE::BOSS_XZ:
		return "BOSS_XZ";
	case VALTAN_CINEMATIC_TRACKING_MODE::BOSS_FACING:
		return "BOSS_FACING";
	case VALTAN_CINEMATIC_TRACKING_MODE::PLAYER_BOSS_FRAME:
		return "PLAYER_BOSS_FRAME";
	default:
		return "INVALID";
	}
}

NS_BEGIN(Client)
// 호출 위치 · CCameraTool::Capture_CurrentPose
// lookLengthSq가 유한하지 않은 경우 또는 lookLengthSq 값이 0.000001f 이하인 경우 false를 반환한다. captured 값을 인자 outPose에 기록한다. gameInstance.Get_InverseTransform에 D3DTS::VIEW를 인자로 전달한다.
bool_t CCameraTool::Capture_ViewPose(VALTAN_CINEMATIC_CAMERA_POSE& outPose)
{
	CGameInstance& gameInstance = CGameInstance::Get();

	const float4x4_t* inverseView = gameInstance.Get_InverseTransform(D3DTS::VIEW);
	const float4x4_t* projection = gameInstance.Get_Transform(D3DTS::PROJ);

	// 판단 1. projection->_22가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == inverseView || nullptr == projection || !std::isfinite(projection->_22) ||
		projection->_22 <= 0.000001f)
	{
		return false;
	}

	const matrix_t cameraWorld = XMLoadFloat4x4(inverseView);
	const vector_t eye = cameraWorld.r[3];
	const vector_t lookBasis = cameraWorld.r[2];
	const f32_t lookLengthSq = XMVectorGetX(XMVector3LengthSq(lookBasis));

	if (!std::isfinite(lookLengthSq) || lookLengthSq <= 0.000001f)
	{
		return false;
	}

	const f32_t upLengthSq = XMVectorGetX(XMVector3LengthSq(cameraWorld.r[1]));

	if (!std::isfinite(upLengthSq) || upLengthSq <= 0.000001f)
	{
		return false;
	}

	const vector_t look = XMVector3Normalize(lookBasis);
	const vector_t up = XMVector3Normalize(cameraWorld.r[1]);
	const f32_t crossLengthSq = XMVectorGetX(XMVector3LengthSq(XMVector3Cross(up, look)));

	if (!std::isfinite(crossLengthSq) || crossLengthSq <= 0.000001f)
	{
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE captured;

	XMStoreFloat3(&captured.vEye, eye);
	XMStoreFloat3(&captured.vLookAt, eye + look * 10.f);
	XMStoreFloat3(&captured.vUp, up);
	captured.hasUp = true;
	captured.fFovYDegrees = XMConvertToDegrees(2.f * std::atan(1.f / projection->_22));

	// Capture the runtime lens range. Each authoring consumer keeps its own
	// document limits; pose-only Movie edits retain the selected key's FOV.
	if (!Is_ValidAuthoringPosition(captured.vEye) || !Is_ValidAuthoringPosition(captured.vLookAt) ||
		!std::isfinite(captured.fFovYDegrees) || captured.fFovYDegrees <= 1.f || captured.fFovYDegrees >= 179.f ||
		Distance(captured.vEye, captured.vLookAt) <= 0.001f)
	{
		return false;
	}

	outPose = captured;

	return true;
}

bool_t CCameraTool::Resolve_RecoveryCameraRoot(float4x4_t& root, string& status)
{
	// 판단 1. Resource Preview와 native import가 같은 현재 actor frame만 차용한다.
	if (!g_ActorPreviewContext.isValid ||
		g_ActorPreviewContext.iLevelIndex != CGameInstance::Get().Get_CurrentLevelID() ||
		!Is_FiniteActorPosition(g_ActorPreviewContext.vBossPosition) ||
		!std::isfinite(g_ActorPreviewContext.fBossYawDegrees))
	{
		status = "A current Valtan boss frame is required to place the Camera copy.";
		return false;
	}

	const auto& position = g_ActorPreviewContext.vBossPosition;

	XMStoreFloat4x4(
		&root,
		XMMatrixRotationY(XMConvertToRadians(g_ActorPreviewContext.fBossYawDegrees)) *
			XMMatrixTranslation(position.x, position.y, position.z));
	status.clear();

	return true;
}

bool_t CCameraTool::Import_RecoveryCameraToStage(
	const string& effectId,
	const string& cameraId,
	const string& patternId,
	const string& stageId,
	const uint32_t remainingMs,
	string& outCueId,
	uint32_t& outDurationMs,
	string& status)
{
	// 판단 1. MainApp의 동기 callback만 호출한다. 원본 recovery 파일이나 다른 Camera draft를 저장하지 않는다.
	if ((m_bKoukuSource || !m_bLoaded) && !Select_Source(false))
	{
		status = m_strStatus;
		return false;
	}

	// 판단 2. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_bLoaded || !m_Encounter.Is_Ready())
	{
		status = "Load the Valtan Camera source before importing a resource.";
		return false;
	}

	const auto* pattern = m_Encounter.Find_Pattern(patternId);

	// 판단 3. pattern의 멤버 stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!pattern)
	{
		status = "Save the Pattern and reload Camera Tool before importing this Stage.";
		return false;
	}

	const auto stage = std::find_if(
		pattern->stages.begin(),
		pattern->stages.end(),
		[&](const auto& value)
		{
			return value.stageId == stageId;
		});

	// 판단 4. pattern->stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (stage == pattern->stages.end())
	{
		status = "Save the selected Stage and reload Camera Tool before importing it.";
		return false;
	}

	if (std::any_of(
			m_DraftCues.begin(),
			m_DraftCues.end(),
			[&](const auto& cue)
			{
				return cue.strPatternId == patternId && cue.strStageId == stageId;
			}))
	{
		status = "This Stage already owns a Camera cut. Select another Stage; existing Camera edits were preserved.";
		return false;
	}

	if (m_DraftCues.size() >= MAX_DOCUMENT_CUE_COUNT)
	{
		status = "The Valtan Camera document already contains its maximum number of cuts.";
		return false;
	}

	const auto camera = Find_CurrentCamera();

	if (!camera)
	{
		status = "The current Camera owner is unavailable.";
		return false;
	}

	EFFECT_CAMERA_ROW resource;
	VALTAN_CINEMATIC_CAMERA_CUE cue;
	float4x4_t root;

	// 판단 5. CEffectRecoveryCamera::Build_WorldCue도 root를 사용하므로 먼저 Resolve_RecoveryCameraRoot의 결과를 확인한다.
	// 이 경우에는 false를 반환한다.
	if (!Resolve_RecoveryCameraRoot(root, status))
	{
		return false;
	}

	if (!CEffectRecoveryCamera::Load_Resource(effectId, cameraId, resource, status) ||
		!CEffectRecoveryCamera::Build_WorldCue(resource, root, camera->Get_AspectRatio(), cue, status))
	{
		return false;
	}

	if (!cue.iDurationMs || cue.iDurationMs > remainingMs || cue.iDurationMs > stage->iDurationMs)
	{
		status =
			"The complete Camera resource does not fit in this Stage. Extend/save the Stage and reload Camera Tool, or choose an earlier cursor.";
		return false;
	}

	// schema를 늘리지 않고 두 원본 stable ID를 저장 ID 안에 그대로 남긴다.
	// cut 순서나 표시 이름은 출처 identity가 아니므로 길이를 잘라 맞추지 않는다.
	const string copyPrefix = "copy." + effectId + "." + cameraId + ".";

	for (uint32_t ordinal = 1u; ordinal <= 1024u; ++ordinal)
	{
		cue.strCueId = copyPrefix + std::to_string(ordinal);

		if (!Find_DraftCue(cue.strCueId))
		{
			break;
		}
	}

	if (Find_DraftCue(cue.strCueId))
	{
		status = "No unused Camera copy ID is available.";
		return false;
	}

	if (!Is_ValidCutName(cue.strCueId) || !Is_ValidCutName(cue.strCueId + ".s." + std::to_string(cue.Keyframes.size())))
	{
		status =
			"The complete source Effect/Camera IDs exceed the native 128-character identity limit; no copy was created.";
		return false;
	}

	cue.strPatternId = patternId;
	cue.strStageId = stageId;
	cue.strStageActionId = stage->actionId;
	cue.iStageIndex = static_cast<uint32_t>(stage - pattern->stages.begin());

	for (size_t index = 0u; index < cue.Keyframes.size(); ++index)
	{
		cue.Keyframes[index].strSceneId = cue.strCueId + ".s." + std::to_string(index + 1u);
	}

	// 전체 후보를 기존 strict parser로 검증한 뒤에만 두 owner 사이의 추가를 시작한다.
	auto candidate = m_DraftCues;
	candidate.push_back(cue);
	CValtanCinematicCameraDocument staged;
	string text;

	if (!m_LoadedDocument
			 .Stage_CameraDraft(candidate, m_hasDraftDeathCue, m_DraftDeathCue, m_Encounter, staged, text, status))
	{
		return false;
	}

	m_strRecoveryImportId = cue.strCueId;
	m_strRecoveryImportPreviousSelection = m_strSelectedCueId;
	m_bRecoveryImportPreviousDirty = m_bDirty;
	m_DraftCues = std::move(candidate);
	// 현재 Camera Tool의 선택·재생은 유지한다. 새 행의 Edit 명령이 선택을 넘긴다.
	Mark_Dirty("Imported a WORLD Camera copy. Save this Camera owner, then save/publish the Pattern invocation.");
	outCueId = cue.strCueId;
	outDurationMs = cue.iDurationMs;
	status = m_strStatus;

	return true;
}

void CCameraTool::Rollback_RecoveryCameraImport(const string& cueId)
{
	// 판단 1. callback 이후 같은 UI 명령의 invocation commit이 실패한 경우만 사용한다.
	if (cueId.empty() || cueId != m_strRecoveryImportId)
	{
		return;
	}

	const auto found = std::find_if(
		m_DraftCues.begin(),
		m_DraftCues.end(),
		[&](const auto& cue)
		{
			return cue.strCueId == cueId;
		});

	if (found == m_DraftCues.end())
	{
		return;
	}

	m_DraftCues.erase(found);
	m_strSelectedCueId = m_strRecoveryImportPreviousSelection;
	m_bDirty = m_bRecoveryImportPreviousDirty;
	m_bPreviewDraftStale = true;
	m_strRecoveryImportId.clear();
	m_strStatus =
		"Camera import was rolled back because the Pattern invocation could not be added. Previous drafts were preserved.";
}

// true 값을 m_bOpen에 기록한다. Select_Source에 kouku를 인자로 전달한다.
void CCameraTool::Open()
{
	m_bOpen = true;
	m_bFocusPending = true;

	const bool kouku = CLevel_KoukuSaydonArena::Get_Active() != nullptr;

	if (!m_bLoaded || (!m_bDirty && m_bKoukuSource != kouku))
	{
		(void)Select_Source(kouku);
	}
}

// request.strCueId가 비어 있는 경우 false를 반환한다. true 값을 m_bOpen에 기록한다. request.strCueId 값을 m_strPendingOpenCueId에 대응시켜 기록한다.
bool_t CCameraTool::Open_Cue(const CAMERA_TOOL_OPEN_REQUEST& request)
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (request.strCueId.empty())
	{
		m_strStatus = "Camera deep link rejected an empty cue ID.";
		return false;
	}

	m_strPendingOpenCueId = request.strCueId;
	m_bOpen = true;
	m_bFocusPending = true;

	if ((m_bKoukuSource || !m_bLoaded) && !Select_Source(false))
	{
		m_strPendingOpenCueId.clear();
		return false;
	}

	if (nullptr == Find_DraftCue(request.strCueId))
	{
		m_strPendingOpenCueId.clear();
		m_strStatus = "Camera cue was not found: " + request.strCueId;
		return false;
	}

	Select_Cue(request.strCueId);
	m_strPendingOpenCueId.clear();
	m_strStatus = "Opened camera cue from Valtan Boss Tool: " + request.strCueId;

	return true;
}

// 직접 호출 · CDevTool_Manager::Update_Camera(AuthoringPreviewUpdate.cpp)
// cue가 null인 경우 또는 0u 값이 cue->iDurationMs와 같은 경우 이 단계에서 반환한다.
void CCameraTool::Update(const f32_t timeDelta, const bool_t toolVisible)
{
	if (!toolVisible || !m_bOpen)
	{
		Deactivate();
		return;
	}

	Handle_PreviewPreemption();
	Update_LookAtDummy();

	// 판단 1. 도구가 재생 중이고 미리보기 자세를 소유할 때만 경과 시간을 더한다. 같은 카메라를 다른 재생 주체와 동시에 진행하지 않는다.
	if (!m_bPlaying || !m_bPreviewOwned || !std::isfinite(timeDelta) || timeDelta < 0.f)
	{
		return;
	}

	const VALTAN_CINEMATIC_CAMERA_CUE* cue = Get_SelectedCue();

	if (nullptr == cue || 0u == cue->iDurationMs)
	{
		m_bPlaying = false;
		return;
	}

	m_fPreviewSeconds += (std::min)(timeDelta, 0.1f) * m_fPreviewRate;

	const f32_t durationSeconds = static_cast<f32_t>(cue->iDurationMs) * 0.001f;

	if (m_fPreviewSeconds >= durationSeconds)
	{
		m_fPreviewSeconds = durationSeconds;
		m_bPlaying = false;
	}

	if (!Apply_PreviewPose())
	{
		m_bPlaying = false;
	}
}

// 화면의 “Save” 항목의 입력 분기에서 Save를 호출해 편집 명령을 적용한다.
void CCameraTool::Render()
{
	if (!m_bOpen)
	{
		return;
	}

	if (m_bFocusPending)
	{
		ImGui::SetNextWindowFocus();
		m_bFocusPending = false;
	}

	bool_t open = m_bOpen;

	if (!ImGui::Begin("Cinematic Camera Tool", &open, ImGuiWindowFlags_NoCollapse))
	{
		ImGui::End();
		m_bOpen = open;

		if (!m_bOpen)
		{
			Deactivate();
		}

		return;
	}

	int source = m_bKoukuSource ? 1 : 0;

	// 판단 1. ‘Source’의 값이 실제로 바뀐 경우에만 Select_Source을 호출한다.
	if (ImGui::Combo("Source", &source, "Valtan\0Kouku Area\0"))
	{
		(void)Select_Source(source == 1);
	}

	if (m_bKoukuSource)
	{
		ImGui::TextDisabled("Pattern Camera shots. Automatic Area shots remain in Map Tool.");
	}

	if (ImGui::Button("Reload"))
	{
		if (m_bDirty)
		{
			ImGui::OpenPopup("Discard camera draft?");
		}
		else
		{
			(void)Reload();
		}
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_bLoaded || !m_bDirty);

	if (ImGui::Button("Save"))
	{
		(void)Save();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!m_bLoaded);

	if (ImGui::Button("Validate"))
	{
		CValtanCinematicCameraDocument staged;
		string text;
		string status;

		m_strStatus =
			Validate_Draft(staged, text, status) ? "Camera draft validation passed." : "Validation failed: " + status;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
#ifdef _DEBUG
	if (!m_bKoukuSource)
	{
		if (ImGui::Button("Complete Play (Server/Arena)##CameraTool"))
		{
			if (auto* const app = CClientDeveloperTools::Get().Find_PlaybackCommands())
			{
				(void)app->Debug_CompletePlaySelected(m_strCompletePlayStatus);
			}
			else
			{
				m_strCompletePlayStatus = "Complete Play workspace is unavailable.";
			}
		}

		ImGui::SameLine();
		ImGui::TextDisabled("%s", m_strCompletePlayStatus.c_str());
	}
	else
	{
		ImGui::TextDisabled("Save, then use Play Bundle in Composition Preview for the selected Kouku gate.");
	}
	ImGui::SameLine();
#endif
	ImGui::TextDisabled("%s", m_bDirty ? "UNSAVED DRAFT" : "SOURCE MATCHED");

	if (ImGui::BeginPopupModal("Discard camera draft?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextWrapped("Reload discards the in-memory camera draft. The source file is not changed.");

		if (ImGui::Button("Discard and Reload"))
		{
			(void)Reload();
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	ImGui::Separator();

	if (!m_bLoaded)
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
		ImGui::End();
		m_bOpen = open;

		if (!m_bOpen)
		{
			Deactivate();
		}

		return;
	}

	const ImVec2 available = ImGui::GetContentRegionAvail();
	ImGui::BeginChild("##cameraCueList", ImVec2(260.f, available.y - 42.f), true);
	Render_CueList();
	ImGui::EndChild();
	ImGui::SameLine();
	ImGui::BeginChild("##cameraCueEditor", ImVec2(0.f, available.y - 42.f), true);
	Render_CueEditor();
	ImGui::EndChild();
	ImGui::Separator();
	ImGui::TextWrapped("%s", m_strStatus.c_str());
	ImGui::End();

	m_bOpen = open;

	if (!m_bOpen)
	{
		Deactivate();
	}
}

// false 값을 m_bPlaying에 기록한다. Stop_Preview에 false를 인자로 전달한다.
void CCameraTool::Deactivate()
{
	if (m_bPreviewOwned)
	{
		Stop_Preview(false);
	}

	m_bPlaying = false;
	Reset_LookAtDummy();
}

// false 값을 m_bLookAtDummyEnabled에 기록한다.
void CCameraTool::On_LevelChanged()
{
	Stop_CompositionPreview();
	Deactivate();
	m_pPreviewCamera.reset();
	m_bLookAtDummyEnabled = false;
	m_vLookAtDummyWorld = {};
	m_strStatus = "Level changed. Preview was restored; reload or select a cue.";
}

// cues에서 strCueId 값이 active와 일치하는 항목을 찾는다.
bool_t CCameraTool::Sample_CompositionPreview(const BOSS_STAGE_ENVIRONMENT_SAMPLE& sample, string& status)
{
	// Engine::CProfilerScope sampleScope(CGameInstance::Get().Get_Profiler(), "Camera.Composition.Sample");
	const BOSS_STAGE_CAMERA_SAMPLE* active = nullptr;

	if (sample.bPreview && std::isfinite(sample.fClockMs) && sample.fClockMs >= 0.f)
	{
		for (const auto& camera : sample.CameraInvocations)
		{
			if (camera.iDurationMs && sample.fClockMs >= camera.iStartMs &&
				sample.fClockMs < static_cast<double>(camera.iStartMs) + camera.iDurationMs &&
				(!active || camera.iStartMs >= active->iStartMs))
			{
				active = &camera;
			}
		}
	}

	// 판단 1. active의 멤버 strCueId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!active)
	{
		Stop_CompositionPreview();
		return true;
	}

	// The whole encounter shares one camera document. Stage action IDs change
	// at each cut, so retain this snapshot for the actor preview session.
	const string owner = sample.strOwnerKey;

	if (m_strCompositionOwner != owner)
	{
		// Engine::CProfilerScope loadScope(CGameInstance::Get().Get_Profiler(), "Camera.Composition.DocumentLoad");
		CEncounterPatternReference encounter;
		CValtanCinematicCameraDocument document;

		if (!encounter.Load(CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanEncounter.json"), status) ||
			!document
				 .Load(CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanCinematicCamera.json"), encounter, status))
		{
			Stop_CompositionPreview();
			return false;
		}

		m_CompositionDocument = std::move(document);
		m_strCompositionOwner = owner;
	}

	const CValtanCinematicCameraDocument* previewDocument = &m_CompositionDocument;

	if (m_bLoaded && !m_bKoukuSource && m_bDirty)
	{
		if (m_bPreviewDraftStale)
		{
			CValtanCinematicCameraDocument candidate;
			string text;

			if (!Validate_Draft(candidate, text, status))
			{
				Stop_CompositionPreview();
				return false;
			}

			m_PreviewDocument = std::move(candidate);
			m_bPreviewDraftStale = false;
		}

		previewDocument = &m_PreviewDocument;
	}

	const auto& cues = previewDocument->Get_Cues();
	const auto found = std::find_if(
		cues.begin(),
		cues.end(),
		[&](const auto& cue)
		{
			return cue.strCueId == active->strCueId;
		});

	// 판단 2. cues의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 Stop_CompositionPreview을 호출한다.
	if (found == cues.end())
	{
		status = "Composition Camera cue is unavailable: " + active->strCueId;
		Stop_CompositionPreview();
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE pose{};
	const float localSeconds = (sample.fClockMs - active->iStartMs) * .001f;

	if (!CValtanCinematicCameraController::Sample_Cue(*found, localSeconds, pose))
	{
		status = "Composition Camera sample is invalid.";
		Stop_CompositionPreview();
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_INPUT tracking;
	tracking.vBossPosition = {sample.Root._41, sample.Root._42, sample.Root._43};
	tracking.fBossYawDegrees = XMConvertToDegrees(std::atan2(sample.Root._31, sample.Root._33));

	if (g_ActorPreviewContext.isValid && g_ActorPreviewContext.iLevelIndex == CGameInstance::Get().Get_CurrentLevelID())
	{
		tracking.hasLocalPlayerPosition = g_ActorPreviewContext.hasLocalPlayerPosition;
		tracking.vLocalPlayerPosition = g_ActorPreviewContext.vLocalPlayerPosition;
	}

	if (!CValtanCinematicCameraController::Apply_CueTracking(*found, tracking, pose))
	{
		status = "Composition Camera tracking anchor is unavailable.";
		Stop_CompositionPreview();
		return false;
	}

	const auto camera = Find_CurrentCamera();
	const auto previous = m_pCompositionCamera.lock();

	if (previous && previous != camera)
	{
		Stop_CompositionPreview();
	}

	if (!camera ||
		!camera->Begin_PresentationOverride(COMPOSITION_OWNER_ID, CCamera::PRESENTATION_PRIORITY::AUTHORING_PREVIEW))
	{
		status = "Composition Camera yielded to the active camera owner.";
		return false;
	}

	m_pCompositionCamera = camera;

	if (!(pose.hasUp
			  ? camera->Apply_PresentationPoseWithUp(
					COMPOSITION_OWNER_ID,
					pose.vEye,
					pose.vLookAt,
					pose.vUp,
					pose.fFovYDegrees)
			  : camera->Apply_PresentationPose(COMPOSITION_OWNER_ID, pose.vEye, pose.vLookAt, pose.fFovYDegrees)))
	{
		status = "Composition Camera pose was rejected.";
		Stop_CompositionPreview();
		return false;
	}

	status = "Composition Camera sampled on the Stage clock.";

	return true;
}

// m_strCompositionOwner에 보관한 항목을 비운다.
void CCameraTool::Stop_CompositionPreview()
{
	// 판단 1. m_pCompositionCamera의 참조를 해제한다.
	const auto camera = m_pCompositionCamera.lock();

	if (camera && camera->Is_PresentationOverrideOwnedBy(COMPOSITION_OWNER_ID))
	{
		(void)camera->End_PresentationOverride(COMPOSITION_OWNER_ID);
	}

	m_pCompositionCamera.reset();
	m_strCompositionOwner.clear();
	m_CompositionDocument = {};
}

// context 값을 g_ActorPreviewContext에 기록한다.
void CCameraTool::Publish_ActorPreviewContext(const CAMERA_TOOL_ACTOR_PREVIEW_CONTEXT& context)
{
	if (!context.isValid)
	{
		if (g_ActorPreviewContext.iLevelIndex == context.iLevelIndex)
		{
			g_ActorPreviewContext = {};
		}

		return;
	}

	// 판단 1. 유효하지 않은 보스 위치로 새 미리보기 문맥을 게시하면 이후 배치도 잘못된다. 게시 직전에 위치 성분을 확인한다.
	if (!Is_FiniteActorPosition(context.vBossPosition) || !std::isfinite(context.fBossYawDegrees) ||
		(context.hasLocalPlayerPosition && !Is_FiniteActorPosition(context.vLocalPlayerPosition)))
	{
		if (g_ActorPreviewContext.iLevelIndex == context.iLevelIndex)
		{
			g_ActorPreviewContext = {};
		}

		return;
	}

	g_ActorPreviewContext = context;
}

// 보관 중인 미리보기 컨텍스트가 levelIndex의 레벨에 속할 때만 비운다.
// 직접 호출 위치 · CLevel_ValtanArena::~CLevel_ValtanArena(Level_ValtanArena.cpp).
void CCameraTool::Clear_ActorPreviewContext(const uint32_t levelIndex)
{
	// 판단 1. 다른 레벨의 미리보기 상태는 보존한다.
	if (g_ActorPreviewContext.iLevelIndex == levelIndex)
	{
		g_ActorPreviewContext = {};
	}
}

// 호출 위치 · CCameraTool::Import_RecoveryCameraToStage
// m_bDirty 조건이 켜진 경우 그리고 m_bKoukuSource 값이 kouku와 다른 경우 false를 반환한다. kouku 값을 m_bKoukuSource에 기록한다.
bool_t CCameraTool::Select_Source(const bool_t kouku)
{
	// 판단 1. m_bKoukuSource 갱신에 필요한 m_bKoukuSource의 조건을 먼저 확인한다. m_bDirty && m_bKoukuSource != kouku인
	// 경우에는 false를 반환한다.
	if (m_bDirty && m_bKoukuSource != kouku)
	{
		m_strStatus = "Save or Reload the current Camera draft before changing Source.";
		return false;
	}

	const bool previous = m_bKoukuSource;

	m_bKoukuSource = kouku;

	if (Reload())
	{
		return true;
	}

	m_bKoukuSource = previous;

	return false;
}

// text의 내용을 m_strBaselineText로 이동해 보관한다. 0.f 값을 m_fPreviewSeconds에 대응시켜 기록한다.
bool_t CCameraTool::Reload_Kouku()
{
	const auto path =
		CProjectDataRoot::Resolve(L"Maps/Authoring/LV_LUT_MIDNIGHTC_ED/LV_LUT_MIDNIGHTC_ED.camerashots.json");
	string text;
	vector<CLevel_KoukuSaydonArena::KOUKU_CAMERA_SHOT> shots;

	if (!Read_TextFile(path, text, m_strStatus) ||
		!CLevel_KoukuSaydonArena::Parse_CameraShots(text, shots, m_strStatus))
	{
		return false;
	}

	vector<VALTAN_CINEMATIC_CAMERA_CUE> cues;
	map<string, string> names;
	set<string> ids;

	// 판단 1. cues에 넣을 값은 shots의 각 항목에서 가져온다.
	for (const auto& shot : shots)
	{
		ids.insert(shot.strShotId);

		if (!shot.bPatternOnly)
		{
			continue;
		}

		cues.push_back(CLevel_KoukuSaydonArena::CameraShot_ToCue(shot));
		names.emplace(shot.strShotId, shot.strDisplayName);
	}

	Stop_Preview(false);
	m_CameraPath = path;
	m_strBaselineText = std::move(text);
	m_DraftCues = std::move(cues);
	m_KoukuCameraNames = std::move(names);
	m_KoukuReservedShotIds = std::move(ids);
	m_hasDraftDeathCue = false;
	m_DraftDeathCue = {};
	m_bLoaded = true;
	m_bDirty = false;
	m_bPreviewDraftStale = true;
	m_fPreviewSeconds = 0.f;

	if (!Find_DraftCue(m_strSelectedCueId))
	{
		m_strSelectedCueId = m_DraftCues.empty() ? "" : m_DraftCues.front().strCueId;
	}

	const auto* cue = Get_SelectedCue();

	m_iSelectedKeyframe = cue && !cue->Keyframes.empty() ? 0 : -1;
	m_bLookAtDummyEnabled = false;
	Reset_LookAtDummy();
	m_strStatus = "Loaded Kouku Area Pattern Cameras. Capture Pos edits this Area source.";

	return true;
}

// Read_TextFile(cameraPath, sourceText, status) 검사를 통과하지 못한 경우 false를 반환한다. m_strPendingOpenCueId에 보관한 항목을 비운다. Commit_LoadedDocument에 preferred를 인자로 전달한다.
bool_t CCameraTool::Reload()
{
	if (m_bKoukuSource)
	{
		return Reload_Kouku();
	}

	const std::filesystem::path encounterPath = CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanEncounter.json");
	const std::filesystem::path cameraPath = CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanCinematicCamera.json");
	CEncounterPatternReference stagedEncounter;
	string status;

	if (!stagedEncounter.Load(encounterPath, status))
	{
		m_strStatus = "Encounter reload failed: " + status;
		return false;
	}

	string sourceText;

	// 판단 1. CValtanCinematicCameraDocument::Parse_Text도 sourceText를 사용하므로 먼저 Read_TextFile의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Read_TextFile(cameraPath, sourceText, status))
	{
		m_strStatus = status;
		return false;
	}

	CValtanCinematicCameraDocument stagedDocument;

	if (!CValtanCinematicCameraDocument::Parse_Text(sourceText, stagedEncounter, stagedDocument, status))
	{
		m_strStatus = "Camera reload failed: " + status;
		return false;
	}

	const string preferred = !m_strPendingOpenCueId.empty() ? m_strPendingOpenCueId : m_strSelectedCueId;

	m_CameraPath = cameraPath;
	Commit_LoadedDocument(std::move(stagedEncounter), std::move(stagedDocument), std::move(sourceText), preferred);
	m_strPendingOpenCueId.clear();
	m_strStatus = "Reloaded canonical Valtan cinematic camera document.";

	return true;
}

// m_DraftCues, m_hasDraftDeathCue, m_DraftDeathCue를 m_LoadedDocument.Stage_CameraDraft에 넘긴다.
bool_t CCameraTool::Validate_Draft(
	CValtanCinematicCameraDocument& outDocument, string& outText, string& outStatus) const
{
	if (m_bKoukuSource)
	{
		return m_bLoaded && CLevel_KoukuSaydonArena::Stage_PatternCameraTracks(
								m_strBaselineText,
								m_DraftCues,
								m_KoukuCameraNames,
								outText,
								outStatus);
	}

	if (!m_bLoaded || !m_Encounter.Is_Ready() || !m_LoadedDocument.Is_Ready())
	{
		outStatus = "Camera Tool has no validated source baseline";
		return false;
	}

	return m_LoadedDocument.Stage_CameraDraft(
		m_DraftCues,
		m_hasDraftDeathCue,
		m_DraftDeathCue,
		m_Encounter,
		outDocument,
		outText,
		outStatus);
}

// temporary에 준비한 파일을 m_CameraPath 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
bool_t CCameraTool::Save()
{
	if (m_bKoukuSource)
	{
		auto* level = CLevel_KoukuSaydonArena::Get_Active();
		string text;

		// 판단 1. level의 멤버 Save_CameraShotSource에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!level)
		{
			m_strStatus = "Enter KoukuSaydon to save its Area Camera source.";
			return false;
		}

		if (!CLevel_KoukuSaydonArena::Stage_PatternCameraTracks(
				m_strBaselineText,
				m_DraftCues,
				m_KoukuCameraNames,
				text,
				m_strStatus) ||
			!level->Save_CameraShotSource(m_strBaselineText, text, m_strStatus))
		{
			return false;
		}

		return Reload_Kouku();
	}

	CValtanCinematicCameraDocument stagedDocument;
	string serialized;
	string status;

	if (!Validate_Draft(stagedDocument, serialized, status))
	{
		m_strStatus = "Save rejected invalid camera draft: " + status;
		return false;
	}

	const std::filesystem::path saveLockPath = Make_SaveLockPath(m_CameraPath);
	SCOPED_WIN32_HANDLE saveLock(CreateFileW(
		saveLockPath.c_str(),
		GENERIC_READ | GENERIC_WRITE | DELETE,
		0,
		nullptr,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
		nullptr));

	if (!saveLock.Is_Valid())
	{
		m_strStatus = "Save is already in progress for this camera document. Draft and preview were preserved.";
		return false;
	}

	string currentText;

	// 판단 2. Reserve_UniqueSiblingPath도 m_CameraPath를 사용하므로 먼저 Read_TextFile의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Read_TextFile(m_CameraPath, currentText, status))
	{
		m_strStatus = "Save CAS read failed: " + status;
		return false;
	}

	if (currentText != m_strBaselineText)
	{
		m_strStatus = "Save conflict: source bytes changed after Reload. Draft and preview were preserved.";
		return false;
	}

	std::filesystem::path temporary;

	if (!Reserve_UniqueSiblingPath(m_CameraPath, L".tmp.", temporary, status))
	{
		m_strStatus = "Save failed to reserve a temporary camera document: " + status;
		return false;
	}

	{
		ofstream output(temporary, std::ios::binary | std::ios::trunc);

		if (!output.is_open())
		{
			m_strStatus = "Save failed to create sibling temporary file.";
			return false;
		}

		output.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
		output.flush();

		if (!output.good())
		{
			output.close();
			Remove_Temporary(temporary);
			m_strStatus = "Save failed while flushing the temporary camera document.";
			return false;
		}
	}
	const HANDLE temporaryHandle = CreateFileW(
		temporary.c_str(),
		GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (INVALID_HANDLE_VALUE == temporaryHandle || FALSE == FlushFileBuffers(temporaryHandle))
	{
		if (INVALID_HANDLE_VALUE != temporaryHandle)
		{
			CloseHandle(temporaryHandle);
		}

		Remove_Temporary(temporary);
		m_strStatus = "Save failed to durably flush the temporary camera document.";
		return false;
	}

	CloseHandle(temporaryHandle);

	string temporaryText;
	CValtanCinematicCameraDocument temporaryDocument;

	if (!Read_TextFile(temporary, temporaryText, status) || temporaryText != serialized ||
		!CValtanCinematicCameraDocument::Parse_Text(temporaryText, m_Encounter, temporaryDocument, status))
	{
		Remove_Temporary(temporary);
		m_strStatus = "Save rejected temporary camera document: " + status;
		return false;
	}

	currentText.clear();

	if (!Read_TextFile(m_CameraPath, currentText, status) || currentText != m_strBaselineText)
	{
		Remove_Temporary(temporary);
		m_strStatus = "Save conflict before atomic replace. Disk, draft, and preview were preserved.";
		return false;
	}

	std::filesystem::path replacedBackup;

	if (!Reserve_UniqueSiblingPath(m_CameraPath, L".replaced-backup.", replacedBackup, status))
	{
		Remove_Temporary(temporary);
		m_strStatus = "Save failed to reserve a displaced-byte backup: " + status;
		return false;
	}

	if (FALSE == ReplaceFileW(m_CameraPath.c_str(), temporary.c_str(), replacedBackup.c_str(), 0u, nullptr, nullptr))
	{
		Remove_Temporary(temporary);
		m_strStatus =
			"Camera atomic replace failed. Destination and draft were not committed; any OS recovery backup was preserved at: " +
			replacedBackup.string();
		return false;
	}

	/* ReplaceFile preserves the exact destination bytes that were displaced.
	   Comparing that backup closes the read/rename race left by a plain
	   check-then-MoveFileEx sequence. An uncooperative text editor can still
	   write without observing our sidecar lock; if that happens, restore or
	   preserve its bytes instead of silently losing them. */
	string replacedText;

	if (!Read_TextFile(replacedBackup, replacedText, status) || replacedText != m_strBaselineText)
	{
		string destinationAfterReplace;
		const bool_t destinationIsOurDraft =
			Read_TextFile(m_CameraPath, destinationAfterReplace, status) && destinationAfterReplace == serialized;

		if (destinationIsOurDraft)
		{
			std::filesystem::path displacedRecovery;

			if (!Reserve_UniqueSiblingPath(m_CameraPath, L".conflict-recovery.", displacedRecovery, status))
			{
				m_strStatus =
					"Save conflict detected, but rollback recovery could not be reserved. Concurrent source bytes remain preserved at: " +
					replacedBackup.string();
				return false;
			}

			if (FALSE != ReplaceFileW(
							 m_CameraPath.c_str(),
							 replacedBackup.c_str(),
							 displacedRecovery.c_str(),
							 0u,
							 nullptr,
							 nullptr))
			{
				string displacedText;

				if (Read_TextFile(displacedRecovery, displacedText, status) && displacedText == serialized)
				{
					Remove_Temporary(displacedRecovery);
					m_strStatus =
						"Save conflict detected during replace. Concurrent source bytes were restored; draft and preview were preserved.";
				}
				else
				{
					m_strStatus = "Save conflict detected during rollback. Concurrent bytes were preserved at: " +
								  displacedRecovery.string();
				}

				return false;
			}
		}

		m_strStatus =
			"Save conflict detected during atomic replace. The displaced concurrent source was preserved at: " +
			replacedBackup.string();
		return false;
	}

	Remove_Temporary(replacedBackup);

	m_LoadedDocument = std::move(temporaryDocument);

	if (!m_strCompositionOwner.empty())
	{
		m_CompositionDocument = m_LoadedDocument;
	}

	m_strBaselineText = std::move(serialized);
	m_DraftCues = m_LoadedDocument.Get_Cues();
	m_hasDraftDeathCue = m_LoadedDocument.Has_DeathCue();
	m_DraftDeathCue = m_hasDraftDeathCue ? *m_LoadedDocument.Find_DeathCue() : VALTAN_CINEMATIC_CAMERA_CUE{};
	m_bDirty = false;
	m_bPreviewDraftStale = true;
	m_strStatus =
		"Saved canonical cinematic camera document with locked conflict recovery. Reload the encounter to consume it.";

	return true;
}

// encounter의 내용을 m_Encounter로 이동해 보관한다. m_LoadedDocument의 Get_Cues 결과를 m_DraftCues에 기록한다.
void CCameraTool::Commit_LoadedDocument(
	CEncounterPatternReference encounter,
	CValtanCinematicCameraDocument document,
	string sourceText,
	const string& preferredCueId)
{
	Stop_Preview(false);
	m_Encounter = std::move(encounter);
	m_LoadedDocument = std::move(document);

	if (!m_strCompositionOwner.empty())
	{
		m_CompositionDocument = m_LoadedDocument;
	}

	m_DraftCues = m_LoadedDocument.Get_Cues();
	m_hasDraftDeathCue = m_LoadedDocument.Has_DeathCue();
	m_DraftDeathCue = m_hasDraftDeathCue ? *m_LoadedDocument.Find_DeathCue() : VALTAN_CINEMATIC_CAMERA_CUE{};
	m_strBaselineText = std::move(sourceText);
	m_bLoaded = true;
	m_bDirty = false;
	m_bPreviewDraftStale = true;
	m_iSelectedKeyframe = -1;
	m_fPreviewSeconds = 0.f;

	if (!preferredCueId.empty() && nullptr != Find_DraftCue(preferredCueId))
	{
		m_strSelectedCueId = preferredCueId;
	}
	// 판단 1. m_DraftCues에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	else if (!m_DraftCues.empty())
	{
		m_strSelectedCueId = m_DraftCues.front().strCueId;
	}
	else if (m_hasDraftDeathCue)
	{
		m_strSelectedCueId = m_DraftDeathCue.strCueId;
	}
	else
	{
		m_strSelectedCueId.clear();
	}

	if (const VALTAN_CINEMATIC_CAMERA_CUE* cue = Get_SelectedCue())
	{
		m_iSelectedKeyframe = cue->Keyframes.empty() ? -1 : 0;
	}

	if (m_bLookAtDummyEnabled && (nullptr == Get_SelectedCue() || !Sync_DummyFromSelectedScene(*Get_SelectedCue())))
	{
		m_bLookAtDummyEnabled = false;
		Reset_LookAtDummy();
	}
}

// m_DraftCues에서 strCueId 값이 cueId와 일치하는 항목을 찾는다.
Client::VALTAN_CINEMATIC_CAMERA_CUE* CCameraTool::Find_DraftCue(const string& cueId)
{
	// 판단 1. 검색 결과가 없으면 nullptr를 반환한다.
	const auto found = std::find_if(
		m_DraftCues.begin(),
		m_DraftCues.end(),
		[&cueId](const VALTAN_CINEMATIC_CAMERA_CUE& cue)
		{
			return cue.strCueId == cueId;
		});

	if (m_DraftCues.end() != found)
	{
		return &*found;
	}

	return m_hasDraftDeathCue && m_DraftDeathCue.strCueId == cueId ? &m_DraftDeathCue : nullptr;
}

// m_DraftCues에서 strCueId 값이 cueId와 일치하는 항목을 찾는다.
const Client::VALTAN_CINEMATIC_CAMERA_CUE* CCameraTool::Find_DraftCue(const string& cueId) const
{
	// 판단 1. 검색 결과가 없으면 nullptr를 반환한다.
	const auto found = std::find_if(
		m_DraftCues.begin(),
		m_DraftCues.end(),
		[&cueId](const VALTAN_CINEMATIC_CAMERA_CUE& cue)
		{
			return cue.strCueId == cueId;
		});

	if (m_DraftCues.end() != found)
	{
		return &*found;
	}

	return m_hasDraftDeathCue && m_DraftDeathCue.strCueId == cueId ? &m_DraftDeathCue : nullptr;
}

// 현재 선택한 큐 ID로 초안 큐를 찾는다. 선택 목록의 순번 대신 m_strSelectedCueId를 조회 키로 쓴다.
Client::VALTAN_CINEMATIC_CAMERA_CUE* CCameraTool::Get_SelectedCue()
{
	return Find_DraftCue(m_strSelectedCueId);
}

// 현재 선택 큐 ID를 Find_DraftCue에 넘겨 대응하는 초안 큐를 조회한다.
const Client::VALTAN_CINEMATIC_CAMERA_CUE* CCameraTool::Get_SelectedCue() const
{
	return Find_DraftCue(m_strSelectedCueId);
}

// m_DraftDeathCue.strCueId 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool_t CCameraTool::Is_DeathCueSelected() const
{
	return m_hasDraftDeathCue && m_DraftDeathCue.strCueId == m_strSelectedCueId;
}

// cueId 값을 m_strSelectedCueId에 기록한다. 입력 cueId를 Find_DraftCue에 전달한다.
void CCameraTool::Select_Cue(const string& cueId)
{
	// 판단 1. m_strSelectedCueId 갱신에 필요한 m_strSelectedCueId의 조건을 먼저 확인한다. m_strSelectedCueId == cueId ||
	// nullptr == Find_DraftCue(cueId)인 경우에는 이 호출을 끝낸다.
	if (m_strSelectedCueId == cueId || nullptr == Find_DraftCue(cueId))
	{
		return;
	}

	Stop_Preview(true);
	m_strSelectedCueId = cueId;
	m_iSelectedKeyframe = Get_SelectedCue()->Keyframes.empty() ? -1 : 0;

	if (m_bLookAtDummyEnabled && (nullptr == Get_SelectedCue() || !Sync_DummyFromSelectedScene(*Get_SelectedCue())))
	{
		m_bLookAtDummyEnabled = false;
		Reset_LookAtDummy();
		m_strStatus = "LookAt Dummy was disabled because the selected cue has no valid tracking frame.";
	}
}

// 현재 레벨의 Layer_Camera 첫 오브젝트를 자유 카메라로 조회한다. 해당 객체 또는 기대 타입이 없으면 빈 포인터다.
shared_ptr<Client::CCamera_Free> CCameraTool::Find_CurrentCamera() const
{
	const uint32_t level = CGameInstance::Get().Get_CurrentLevelID();

	return std::dynamic_pointer_cast<CCamera_Free>(CGameInstance::Get().Get_GameObject(level, TEXT("Layer_Camera"), 0));
}

// Is_ValidAuthoringPose(pose) 검사를 통과하지 못한 경우 false를 반환한다. outKeyframe.vEye에 pose.vEye 값을 기록한다.
bool_t CCameraTool::Capture_CurrentPose(
	const VALTAN_CINEMATIC_CAMERA_CUE& cue, VALTAN_CINEMATIC_CAMERA_KEYFRAME& outKeyframe) const
{
	VALTAN_CINEMATIC_CAMERA_POSE pose{};

	// 판단 1. CCameraTool::Insert_CapturedScene에서 이 반환값을 받으면 m_strStatus 값을 갱신한다.
	if (!Capture_ViewPose(pose))
	{
		return false;
	}

	if (m_bLookAtDummyEnabled)
	{
		pose.vLookAt = m_vLookAtDummyWorld;
	}

	if (VALTAN_CINEMATIC_TRACKING_MODE::WORLD != cue.eTrackingMode)
	{
		VALTAN_CINEMATIC_CAMERA_INPUT input{};

		if (!Build_TrackingInput(cue, input) || !CValtanCinematicCameraController::Remove_CueTracking(cue, input, pose))
		{
			return false;
		}
	}

	if (!Is_ValidAuthoringPose(pose))
	{
		return false;
	}

	outKeyframe.vEye = pose.vEye;
	outKeyframe.vLookAt = pose.vLookAt;
	outKeyframe.fFovYDegrees = pose.fFovYDegrees;

	if (m_bKoukuSource)
	{
		outKeyframe.vUp = pose.vUp;
		outKeyframe.hasUp = true;
	}

	return true;
}

// VALTAN_CINEMATIC_TRACKING_MODE::WORLD 값이 cue.eTrackingMode와 같은 경우 true를 반환한다. outInput.vBossPosition에 g_ActorPreviewContext.vBossPosition 값을 기록한다.
bool_t CCameraTool::Build_TrackingInput(
	const VALTAN_CINEMATIC_CAMERA_CUE& cue, VALTAN_CINEMATIC_CAMERA_INPUT& outInput) const
{
	outInput = {};

	// 판단 1. VALTAN_CINEMATIC_TRACKING_MODE::WORLD인 경우의 반환값은 true이다. 다른 상태에서 사용하는 Get_CurrentLevelID 호출까지
	// 진행하지 않는다.
	if (VALTAN_CINEMATIC_TRACKING_MODE::WORLD == cue.eTrackingMode)
	{
		return true;
	}

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	// 판단 2. outInput.vBossPosition 갱신에 필요한 g_ActorPreviewContext의 조건을 먼저 확인한다.
	// !g_ActorPreviewContext.isValid || g_ActorPreviewContext.iLevelIndex != currentLevel인 경우에는 false를
	// 반환한다.
	if (!g_ActorPreviewContext.isValid || g_ActorPreviewContext.iLevelIndex != currentLevel)
	{
		return false;
	}

	outInput.vBossPosition = g_ActorPreviewContext.vBossPosition;
	outInput.fBossYawDegrees = g_ActorPreviewContext.fBossYawDegrees;
	outInput.hasLocalPlayerPosition = g_ActorPreviewContext.hasLocalPlayerPosition;
	outInput.vLocalPlayerPosition = g_ActorPreviewContext.vLocalPlayerPosition;

	return true;
}

// VALTAN_CINEMATIC_TRACKING_MODE::WORLD 값이 cue.eTrackingMode와 같은 경우 true를 반환한다. cue, input를 Build_TrackingInput에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CCameraTool::Resolve_SceneWorldPose(
	const VALTAN_CINEMATIC_CAMERA_CUE& cue,
	const VALTAN_CINEMATIC_CAMERA_KEYFRAME& scene,
	VALTAN_CINEMATIC_CAMERA_POSE& outPose) const
{
	outPose = {scene.vEye, scene.vLookAt, scene.fFovYDegrees, scene.vUp, scene.hasUp};

	// 판단 1. VALTAN_CINEMATIC_TRACKING_MODE::WORLD인 경우의 반환값은 true이다. 다른 상태에서 사용하는 Build_TrackingInput
	// 호출까지 진행하지 않는다.
	if (VALTAN_CINEMATIC_TRACKING_MODE::WORLD == cue.eTrackingMode)
	{
		return true;
	}

	VALTAN_CINEMATIC_CAMERA_INPUT input{};

	return Build_TrackingInput(cue, input) && CValtanCinematicCameraController::Apply_CueTracking(cue, input, outPose);
}

// camera가 null인 경우 false를 반환한다. true 값을 m_bPreviewOwned에 기록한다. Stop_Preview에 false를 인자로 전달한다.
bool_t CCameraTool::Acquire_PreviewCamera()
{
	CValtanCinematicCameraDocument staged;
	string text;
	string status;

	if (m_bPreviewDraftStale)
	{
		if (!Validate_Draft(staged, text, status))
		{
			m_strStatus = "Preview rejected invalid draft: " + status;
			return false;
		}

		m_PreviewDocument = std::move(staged);
		m_bPreviewDraftStale = false;
	}

	shared_ptr<CCamera_Free> camera = Find_CurrentCamera();

	// 판단 1. camera의 멤버 Begin_PresentationOverride에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == camera)
	{
		m_strStatus = "Current level has no CCamera_Free in Layer_Camera.";
		return false;
	}

	shared_ptr<CCamera_Free> previous = m_pPreviewCamera.lock();

	if (nullptr != previous && previous != camera)
	{
		Stop_Preview(false);
	}

	if (!camera->Begin_PresentationOverride(PREVIEW_OWNER_ID, CCamera::PRESENTATION_PRIORITY::AUTHORING_PREVIEW))
	{
		m_strStatus = "Preview refused: a Server cinematic or another presentation owner is active.";
		return false;
	}

	m_pPreviewCamera = camera;
	m_bPreviewOwned = true;

	return true;
}

// cue가 null인 경우 false를 반환한다. CValtanCinematicCameraController::Apply_CueTracking에 trackingInput, pose를 인자로 전달한다.
bool_t CCameraTool::Apply_PreviewPose()
{
	if (!Acquire_PreviewCamera())
	{
		return false;
	}

	const VALTAN_CINEMATIC_CAMERA_CUE* cue =
		m_bKoukuSource ? Get_SelectedCue() : Find_DocumentCue(m_PreviewDocument, m_strSelectedCueId);

	// 판단 1. cue의 멤버 eTrackingMode에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == cue)
	{
		m_strStatus = "Preview cue disappeared during strict staging.";
		Stop_Preview(false);
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE pose{};

	if (!CValtanCinematicCameraController::Sample_Cue(*cue, m_fPreviewSeconds, pose))
	{
		m_strStatus = "Product camera sampler rejected the selected cue.";
		Stop_Preview(false);
		return false;
	}

	if (VALTAN_CINEMATIC_TRACKING_MODE::WORLD != cue->eTrackingMode)
	{
		const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

		if (!g_ActorPreviewContext.isValid || g_ActorPreviewContext.iLevelIndex != currentLevel)
		{
			m_strStatus = string("Preview unavailable: ") + Tracking_Label(cue->eTrackingMode) +
						  " requires the current replicated Valtan actor frame.";
			Stop_Preview(false);
			return false;
		}

		VALTAN_CINEMATIC_CAMERA_INPUT trackingInput{};
		trackingInput.vBossPosition = g_ActorPreviewContext.vBossPosition;
		trackingInput.fBossYawDegrees = g_ActorPreviewContext.fBossYawDegrees;
		trackingInput.hasLocalPlayerPosition = g_ActorPreviewContext.hasLocalPlayerPosition;
		trackingInput.vLocalPlayerPosition = g_ActorPreviewContext.vLocalPlayerPosition;

		if (!CValtanCinematicCameraController::Apply_CueTracking(*cue, trackingInput, pose))
		{
			m_strStatus = string("Preview unavailable: current actor frame does not satisfy ") +
						  Tracking_Label(cue->eTrackingMode) + ".";
			Stop_Preview(false);
			return false;
		}
	}

	shared_ptr<CCamera_Free> camera = m_pPreviewCamera.lock();

	if (nullptr == camera ||
		!(pose.hasUp ? camera->Apply_PresentationPoseWithUp(
						   PREVIEW_OWNER_ID,
						   pose.vEye,
						   pose.vLookAt,
						   pose.vUp,
						   pose.fFovYDegrees)
					 : camera->Apply_PresentationPose(PREVIEW_OWNER_ID, pose.vEye, pose.vLookAt, pose.fFovYDegrees)))
	{
		if (nullptr != camera && camera->Is_PresentationOverrideOwnedBy(PREVIEW_OWNER_ID))
		{
			Stop_Preview(false);
			m_strStatus = "Preview pose was rejected; the prior camera pose was restored.";
		}
		else
		{
			Handle_PreviewPreemption();
		}

		return false;
	}

	m_strStatus = VALTAN_CINEMATIC_TRACKING_MODE::WORLD == cue->eTrackingMode
					  ? "Previewing the exact product camera sampler."
					  : string("Previewing exact product ") + Tracking_Label(cue->eTrackingMode) +
							" tracking from the current replicated actor frame.";

	return true;
}

// 호출 위치 · CCameraTool::Deactivate
void CCameraTool::Stop_Preview(const bool_t resetCursor)
{
	// 판단 1. m_pPreviewCamera의 참조를 해제한다. m_fPreviewSeconds를 0.f로 되돌린다.
	shared_ptr<CCamera_Free> camera = m_pPreviewCamera.lock();

	if (nullptr != camera && camera->Is_PresentationOverrideOwnedBy(PREVIEW_OWNER_ID))
	{
		(void)camera->End_PresentationOverride(PREVIEW_OWNER_ID);
	}

	m_pPreviewCamera.reset();
	m_bPreviewOwned = false;
	m_bPlaying = false;

	if (resetCursor)
	{
		m_fPreviewSeconds = 0.f;
	}
}

void CCameraTool::Handle_PreviewPreemption()
{
	// 판단 1. m_bPreviewOwned 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_bPreviewOwned에 기록한다.
	if (!m_bPreviewOwned)
	{
		return;
	}

	shared_ptr<CCamera_Free> camera = m_pPreviewCamera.lock();

	if (nullptr != camera && camera->Is_PresentationOverrideOwnedBy(PREVIEW_OWNER_ID))
	{
		return;
	}

	m_pPreviewCamera.reset();
	m_bPreviewOwned = false;
	m_bPlaying = false;
	m_strStatus = "Camera preview yielded to a higher-priority Server cinematic owner.";
}

// 현재 도구 창에 “Cut List”, “Death” 항목을 구성해 표시한다.
void CCameraTool::Render_CueList()
{
	Render_CutManagement();
	ImGui::SeparatorText("Cut List");

	for (const VALTAN_CINEMATIC_CAMERA_CUE& cue : m_DraftCues)
	{
		const auto label = m_bKoukuSource ? m_KoukuCameraNames.at(cue.strCueId) + "###" + cue.strCueId : cue.strCueId;

		if (ImGui::Selectable(label.c_str(), cue.strCueId == m_strSelectedCueId))
		{
			Select_Cue(cue.strCueId);
		}

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s / %s", cue.strPatternId.c_str(), cue.strStageId.c_str());
		}
	}

	if (m_hasDraftDeathCue)
	{
		ImGui::SeparatorText("Death");

		if (ImGui::Selectable(m_DraftDeathCue.strCueId.c_str(), Is_DeathCueSelected()))
		{
			Select_Cue(m_DraftDeathCue.strCueId);
		}
	}
}

// 화면의 “New Cut” 항목의 입력 분기에서 Create_Cut를 호출해 편집 명령을 적용한다.
void CCameraTool::Render_CutManagement()
{
	ImGui::SeparatorText("Cut Management");

	if (m_bKoukuSource)
	{
		ImGui::InputTextWithHint("##newCutName", "Camera name", m_szNewCutName, sizeof(m_szNewCutName));

		// 판단 1. ‘New Cut’에 선택 입력이 들어온 프레임에만 Create_Cut을 호출한다.
		if (ImGui::Button("New Cut"))
		{
			(void)Create_Cut();
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(!Get_SelectedCue());

		if (ImGui::Button("Delete Cut"))
		{
			(void)Delete_SelectedCut();
		}

		ImGui::EndDisabled();
		return;
	}

	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint("##newCutName", "cut name (a-z 0-9 . _ -)", m_szNewCutName, sizeof(m_szNewCutName));
	ImGui::Checkbox("Death (clear) cut", &m_bNewCutTargetsDeath);

	if (!m_bNewCutTargetsDeath)
	{
		const vector<ENCOUNTER_PATTERN_REFERENCE>& patterns = m_Encounter.Get_Patterns();

		if (patterns.empty())
		{
			ImGui::TextDisabled("Encounter reference has no patterns.");
		}
		else
		{
			m_iNewCutPatternIndex = (std::clamp)(m_iNewCutPatternIndex, 0, static_cast<int32_t>(patterns.size()) - 1);

			const ENCOUNTER_PATTERN_REFERENCE& pattern = patterns[static_cast<size_t>(m_iNewCutPatternIndex)];
			ImGui::SetNextItemWidth(-1.f);

			if (ImGui::BeginCombo("##newCutPattern", pattern.patternId.c_str()))
			{
				for (size_t index = 0u; index < patterns.size(); ++index)
				{
					if (ImGui::Selectable(
							patterns[index].patternId.c_str(),
							static_cast<int32_t>(index) == m_iNewCutPatternIndex))
					{
						m_iNewCutPatternIndex = static_cast<int32_t>(index);
						m_iNewCutStageIndex = 0;
					}
				}

				ImGui::EndCombo();
			}

			if (pattern.stages.empty())
			{
				ImGui::TextDisabled("Selected pattern has no stages.");
			}
			else
			{
				m_iNewCutStageIndex =
					(std::clamp)(m_iNewCutStageIndex, 0, static_cast<int32_t>(pattern.stages.size()) - 1);

				const string selectedStage =
					pattern.stages[static_cast<size_t>(m_iNewCutStageIndex)].stageId + " | " +
					std::to_string(pattern.stages[static_cast<size_t>(m_iNewCutStageIndex)].iDurationMs) + " ms";

				ImGui::SetNextItemWidth(-1.f);

				if (ImGui::BeginCombo("##newCutStage", selectedStage.c_str()))
				{
					for (size_t index = 0u; index < pattern.stages.size(); ++index)
					{
						const string label = pattern.stages[index].stageId + " | " +
											 std::to_string(pattern.stages[index].iDurationMs) + " ms";

						if (ImGui::Selectable(label.c_str(), static_cast<int32_t>(index) == m_iNewCutStageIndex))
						{
							m_iNewCutStageIndex = static_cast<int32_t>(index);
						}
					}

					ImGui::EndCombo();
				}
			}
		}
	}

	if (ImGui::Button("New Cut"))
	{
		(void)Create_Cut();
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(nullptr == Get_SelectedCue());

	if (ImGui::Button("Delete Cut"))
	{
		ImGui::OpenPopup("Delete camera cut?");
	}

	ImGui::EndDisabled();

	if (ImGui::BeginPopupModal("Delete camera cut?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextWrapped(
			"Delete '%s' from the draft? Save commits the removal; a cut that "
			"the encounter or automated camera contract still expects will "
			"fail those gates until they are updated.",
			m_strSelectedCueId.c_str());

		if (ImGui::Button("Delete"))
		{
			(void)Delete_SelectedCut();
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}
}

// 화면의 “Capture Pos” 항목의 입력 분기에서 Append_CapturedPos를 호출해 편집 명령을 적용한다.
void CCameraTool::Render_CueEditor()
{
	VALTAN_CINEMATIC_CAMERA_CUE* cue = Get_SelectedCue();

	// 판단 1. cue의 멤버 strCueId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == cue)
	{
		ImGui::TextDisabled("Select a camera cut.");
		return;
	}

	ImGui::SeparatorText("Cut Draft");
	ImGui::Text("%s", cue->strCueId.c_str());

	if (m_bKoukuSource)
	{
		char name[129]{};
		(void)strcpy_s(name, m_KoukuCameraNames.at(cue->strCueId).c_str());

		// 판단 2. ‘Camera name’의 값이 실제로 바뀐 경우에만 Mark_Dirty을 호출한다.
		if (ImGui::InputText("Camera name", name, sizeof(name)))
		{
			m_KoukuCameraNames[cue->strCueId] = name;
			Mark_Dirty("Edited Camera display name; stable shot ID is unchanged.");
		}

		if (ImGui::InputScalar("Blend in ms", ImGuiDataType_U32, &cue->iTransitionInMs))
		{
			cue->iTransitionInMs = (std::min)(cue->iTransitionInMs, 10000u);
			Mark_Dirty("Edited Camera entry blend.");
		}

		if (ImGui::InputScalar("Return ms", ImGuiDataType_U32, &cue->iTransitionOutMs))
		{
			cue->iTransitionOutMs = (std::min)(cue->iTransitionOutMs, 10000u);
			Mark_Dirty("Edited Camera return to the moving player.");
		}

		ImGui::TextWrapped(
			"Start previews this path. Bundle Camera box end starts Return ms toward the current player Follow view.");
	}
	else if (!Is_DeathCueSelected())
	{
		ImGui::TextDisabled("Pattern %s  |  Stage %s", cue->strPatternId.c_str(), cue->strStageId.c_str());
	}

	/* Simple flow first: capture positions, review them in the pos list,
	   fine-tune the selected one, then Start plays the connected path. The
	   full editor stays available under Advanced. */
	const bool_t playable = cue->Keyframes.size() >= (m_bKoukuSource ? 1u : 2u);

	if (ImGui::Button("Capture Pos"))
	{
		(void)Append_CapturedPos(*cue);
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(m_iSelectedKeyframe < 0 || cue->Keyframes.empty());

	if (ImGui::Button("Delete Pos"))
	{
		(void)Delete_SelectedPos(*cue);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Start"))
	{
		if (!playable)
		{
			m_strStatus = m_bKoukuSource ? "Capture a position before playing the camera."
										 : "Capture at least two positions before playing the path.";
		}
		else
		{
			m_fPreviewSeconds = 0.f;

			if (Apply_PreviewPose())
			{
				m_bPlaying = true;
			}
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Stop / Restore"))
	{
		Stop_Preview(true);
	}

	const f32_t maximum = static_cast<f32_t>(cue->iDurationMs) * 0.001f;
	f32_t cursor = (std::clamp)(m_fPreviewSeconds, 0.f, maximum);

	if (ImGui::SliderFloat("Time (s)", &cursor, 0.f, maximum, "%.3f"))
	{
		m_fPreviewSeconds = cursor;
		m_bPlaying = false;

		if (playable)
		{
			(void)Apply_PreviewPose();
		}
	}

	Render_KeyframeEditor(*cue);
	Render_AdvancedEditor(*cue);
}

// 화면의 “Capture / Replace Selected Scene” 항목의 입력 분기에서 Stop_Preview를 호출해 편집 명령을 적용한다.
void CCameraTool::Render_KeyframeEditor(VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	ImGui::SeparatorText("Pos List");

	if (ImGui::BeginListBox("##cameraPosList", ImVec2(-1.f, 150.f)))
	{
		for (size_t index = 0u; index < cue.Keyframes.size(); ++index)
		{
			const string label = "P" + std::to_string(index + 1u) + " | " +
								 std::to_string(cue.Keyframes[index].iTimeMs) + " ms | " +
								 cue.Keyframes[index].strSceneId;

			if (ImGui::Selectable(label.c_str(), static_cast<int32_t>(index) == m_iSelectedKeyframe))
			{
				m_iSelectedKeyframe = static_cast<int32_t>(index);
				m_bPlaying = false;
				m_fPreviewSeconds = static_cast<f32_t>(cue.Keyframes[index].iTimeMs) * 0.001f;

				if (cue.Keyframes.size() >= (m_bKoukuSource ? 1u : 2u))
				{
					(void)Apply_PreviewPose();
				}

				if (m_bLookAtDummyEnabled && !Sync_DummyFromSelectedScene(cue))
				{
					Disable_LookAtDummy(
						"LookAt Dummy was disabled because the selected scene has no valid world pose.");
				}
			}
		}

		ImGui::EndListBox();
	}

	ImGui::TextDisabled("Capture Pos appends P1..PN and clicking a pos moves the camera to it.");

	if (m_bKoukuSource)
	{
		ImGui::TextDisabled("One Pos is enough for a fixed camera. Entry and Return are blended by the bundle.");
	}
	else if (cue.Keyframes.size() < 2u)
	{
		ImGui::TextDisabled("Save and playback need at least two positions (a start and an end).");
	}

	if (m_iSelectedKeyframe < 0 || m_iSelectedKeyframe >= static_cast<int32_t>(cue.Keyframes.size()))
	{
		return;
	}

	VALTAN_CINEMATIC_CAMERA_KEYFRAME& key = cue.Keyframes[static_cast<size_t>(m_iSelectedKeyframe)];
	ImGui::SeparatorText("Fine Adjust");
	ImGui::TextDisabled("Scene ID: %s", key.strSceneId.c_str());

	if (ImGui::InputFloat3("Eye", &key.vEye.x, "%.3f"))
	{
		Mark_Dirty("Edited camera key eye.");
	}

	if (ImGui::InputFloat3("LookAt", &key.vLookAt.x, "%.3f"))
	{
		Mark_Dirty("Edited camera key lookAt.");

		if (m_bLookAtDummyEnabled && !Sync_DummyFromSelectedScene(cue))
		{
			Disable_LookAtDummy("LookAt Dummy was disabled because the edited scene has no valid world pose.");
		}
	}

	if (ImGui::InputFloat("FOV Y", &key.fFovYDegrees, 0.25f, 1.f, "%.2f"))
	{
		Mark_Dirty("Edited camera key FOV.");
	}

	// 판단 1. ‘Capture / Replace Selected Scene’에 선택 입력이 들어온 프레임에만 Stop_Preview을 호출한다.
	if (ImGui::Button("Capture / Replace Selected Scene"))
	{
		Stop_Preview(false);

		if (Capture_CurrentPose(cue, key))
		{
			Mark_Dirty("Captured current camera pose into the selected key.");
		}
		else
		{
			m_strStatus = "Camera capture failed: pipeline pose or replicated tracking frame is unavailable.";
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Go To Scene"))
	{
		m_bPlaying = false;
		m_fPreviewSeconds = static_cast<f32_t>(key.iTimeMs) * 0.001f;

		if (cue.Keyframes.size() >= (m_bKoukuSource ? 1u : 2u))
		{
			(void)Apply_PreviewPose();
		}
		else
		{
			m_strStatus = m_bKoukuSource ? "Capture a position before previewing the camera."
										 : "Capture at least two positions before previewing the path.";
		}
	}

	if (m_iSelectedKeyframe > 0)
	{
		const size_t right = static_cast<size_t>(m_iSelectedKeyframe);
		const uint32_t deltaMs = key.iTimeMs - cue.Keyframes[right - 1u].iTimeMs;
		const f32_t arcLength = Calculate_SegmentArcLength(cue, right);
		const f32_t currentSpeed = 0u == deltaMs ? 0.f : arcLength / (static_cast<f32_t>(deltaMs) * 0.001f);
		ImGui::SeparatorText("Speed");
		ImGui::TextDisabled("Arc %.3f units | Current average %.3f units/s", arcLength, currentSpeed);
		ImGui::InputFloat("Target Speed (units/s)", &m_fTargetSegmentSpeed, 0.25f, 1.f, "%.3f");
		ImGui::SameLine();

		if (ImGui::Button("Apply Segment Speed"))
		{
			(void)Apply_SelectedSegmentSpeed(cue, m_fTargetSegmentSpeed);
		}
	}

	Render_LookAtDummyEditor(cue);
}

// 화면의 “Insert Sampled Scene” 항목의 입력 분기에서 Insert_Keyframe를 호출해 편집 명령을 적용한다.
void CCameraTool::Render_AdvancedEditor(VALTAN_CINEMATIC_CAMERA_CUE& cueReference)
{
	if (!ImGui::CollapsingHeader("Advanced (full editor)"))
	{
		return;
	}

	VALTAN_CINEMATIC_CAMERA_CUE* cue = &cueReference;

	uint32_t duration = cue->iDurationMs;

	if (ImGui::InputScalar("Duration (ms)", ImGuiDataType_U32, &duration))
	{
		uint32_t minimumDuration = (std::max)(1u, (std::max)(cue->iTransitionInMs, cue->iShakeDurationMs));

		if (cue->Keyframes.size() >= 2u)
		{
			minimumDuration = (std::max)(minimumDuration, cue->Keyframes[cue->Keyframes.size() - 2u].iTimeMs + 1u);
		}

		const uint32_t maximumDuration = Get_MaximumCueDuration(*cue);

		if (minimumDuration > maximumDuration)
		{
			m_strStatus = "Duration edit rejected: transition, shake, or scene timing exceeds the bound stage.";
			return;
		}

		cue->iDurationMs = (std::clamp)(duration, minimumDuration, maximumDuration);

		// 판단 1. cue->Keyframes에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!cue->Keyframes.empty())
		{
			cue->Keyframes.back().iTimeMs = cue->Keyframes.size() == 1u ? 0u : cue->iDurationMs;
		}

		m_fPreviewSeconds = (std::min)(m_fPreviewSeconds, static_cast<f32_t>(cue->iDurationMs) * 0.001f);
		Mark_Dirty("Edited camera cue duration.");
	}

	int interpolation = static_cast<int>(cue->eInterpolation);
	const char_t* interpolations[] = {"LINEAR", "CATMULL_ROM"};

	// 판단 2. ‘Path Interpolation’의 값이 실제로 바뀐 경우에만 Mark_Dirty을 호출한다.
	if (ImGui::Combo("Path Interpolation", &interpolation, interpolations, 2))
	{
		cue->eInterpolation = static_cast<VALTAN_CINEMATIC_CAMERA_INTERPOLATION>(interpolation);
		Mark_Dirty("Edited camera cue path interpolation.");
	}

	int easing = static_cast<int>(cue->eEasing);
	const char_t* easings[] = {"LINEAR", "SMOOTHSTEP", "HOLD"};

	if (ImGui::Combo("Easing", &easing, easings, 3))
	{
		cue->eEasing = static_cast<VALTAN_CINEMATIC_CAMERA_EASING>(easing);
		Mark_Dirty("Edited camera cue easing.");
	}

	if (!m_bKoukuSource && !Is_DeathCueSelected())
	{
		int tracking = static_cast<int>(cue->eTrackingMode);
		const char_t* modes[] = {"WORLD", "BOSS_XZ", "BOSS_FACING", "PLAYER_BOSS_FRAME"};

		if (ImGui::Combo("Tracking", &tracking, modes, 4))
		{
			cue->eTrackingMode = static_cast<VALTAN_CINEMATIC_TRACKING_MODE>(tracking);
			Mark_Dirty("Edited camera cue tracking mode.");

			if (m_bLookAtDummyEnabled && !Sync_DummyFromSelectedScene(*cue))
			{
				m_bLookAtDummyEnabled = false;
				Reset_LookAtDummy();
				m_strStatus = "LookAt Dummy was disabled because the new tracking frame is unavailable.";
			}
		}

		if (VALTAN_CINEMATIC_TRACKING_MODE::WORLD != cue->eTrackingMode &&
			ImGui::InputFloat3("Tracking Origin", &cue->vTrackingOrigin.x, "%.3f"))
		{
			Mark_Dirty("Edited camera tracking origin.");

			if (m_bLookAtDummyEnabled && !Sync_DummyFromSelectedScene(*cue))
			{
				m_bLookAtDummyEnabled = false;
				Reset_LookAtDummy();
				m_strStatus = "LookAt Dummy was disabled because the tracking origin is invalid.";
			}
		}
	}

	if (!m_bKoukuSource && ImGui::InputFloat("Shake Amplitude", &cue->fShakeAmplitude, 0.01f, 0.1f, "%.3f"))
	{
		cue->fShakeAmplitude = (std::clamp)(cue->fShakeAmplitude, 0.f, MAX_CAMERA_SHAKE_AMPLITUDE);

		if (cue->fShakeAmplitude <= 0.f)
		{
			cue->iShakeDurationMs = 0u;
		}
		else if (0u == cue->iShakeDurationMs)
		{
			cue->iShakeDurationMs = (std::min)(DEFAULT_CAMERA_SHAKE_DURATION_MS, cue->iDurationMs);
		}

		Mark_Dirty("Edited camera shake amplitude.");
	}

	if (!m_bKoukuSource && ImGui::InputScalar("Shake Duration (ms)", ImGuiDataType_U32, &cue->iShakeDurationMs))
	{
		cue->iShakeDurationMs =
			(std::min)(cue->iShakeDurationMs, (std::min)(MAX_CAMERA_SHAKE_DURATION_MS, cue->iDurationMs));

		if (0u == cue->iShakeDurationMs)
		{
			cue->fShakeAmplitude = 0.f;
		}
		else if (cue->fShakeAmplitude <= 0.f)
		{
			cue->fShakeAmplitude = 0.1f;
		}

		Mark_Dirty("Edited camera shake duration.");
	}

	ImGui::TextDisabled("Path %s | Easing %s", Interpolation_Label(cue->eInterpolation), Easing_Label(cue->eEasing));
	ImGui::SliderFloat("Preview Rate (authoring only)", &m_fPreviewRate, 0.1f, 4.f, "%.2fx");

	if (m_iSelectedKeyframe >= 0 && m_iSelectedKeyframe < static_cast<int32_t>(cue->Keyframes.size()))
	{
		VALTAN_CINEMATIC_CAMERA_KEYFRAME& key = cue->Keyframes[static_cast<size_t>(m_iSelectedKeyframe)];
		const bool_t endpoint =
			0 == m_iSelectedKeyframe || m_iSelectedKeyframe == static_cast<int32_t>(cue->Keyframes.size()) - 1;

		ImGui::BeginDisabled(endpoint);
		uint32_t timeMs = key.iTimeMs;

		if (ImGui::InputScalar("Key Time (ms)", ImGuiDataType_U32, &timeMs))
		{
			const size_t selected = static_cast<size_t>(m_iSelectedKeyframe);
			const uint32_t minimumTime = cue->Keyframes[selected - 1u].iTimeMs + 1u;
			const uint32_t maximumTime = cue->Keyframes[selected + 1u].iTimeMs - 1u;
			key.iTimeMs = (std::clamp)(timeMs, minimumTime, maximumTime);
			Mark_Dirty("Edited camera key time.");
		}

		ImGui::EndDisabled();

		if (endpoint)
		{
			ImGui::TextDisabled(
				m_bKoukuSource && cue->Keyframes.size() == 1u
					? "A single Pos stays at 0 ms and holds its pose for the whole duration."
					: "First and final scene times stay bound to 0 and cue duration.");
		}
	}

	if (ImGui::Button("Insert Sampled Scene"))
	{
		(void)Insert_Keyframe(*cue);
	}

	ImGui::SameLine();

	if (ImGui::Button("Capture New Scene"))
	{
		(void)Insert_CapturedScene(*cue);
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(
		m_iSelectedKeyframe <= 0 || m_iSelectedKeyframe >= static_cast<int32_t>(cue->Keyframes.size()) - 1);

	if (ImGui::Button("Delete Scene"))
	{
		(void)Delete_SelectedKeyframe(*cue);
	}

	ImGui::EndDisabled();
}

// “Show LookAt Dummy” 조작을 받으면 m_bLookAtDummyEnabled를 enabled로 갱신해 선택 상태를 다음 프레임에 유지한다.
void CCameraTool::Render_LookAtDummyEditor(VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	ImGui::SeparatorText("LookAt Dummy Collider");
	bool_t enabled = m_bLookAtDummyEnabled;

	// 판단 1. ‘Show LookAt Dummy’의 값이 실제로 바뀐 경우에만 m_bLookAtDummyEnabled에 enabled 값을 저장한다.
	if (ImGui::Checkbox("Show LookAt Dummy", &enabled))
	{
		m_bLookAtDummyEnabled = enabled;

		if (enabled)
		{
			if (!Sync_DummyFromSelectedScene(cue))
			{
				m_bLookAtDummyEnabled = false;
				Reset_LookAtDummy();
				m_strStatus = "LookAt Dummy needs the current replicated tracking frame.";
			}
			else if (!Ensure_LookAtDummy())
			{
				m_strStatus = "LookAt values remain editable, but the debug collider prototype is unavailable.";
			}
		}
		else
		{
			Reset_LookAtDummy();
		}
	}

	if (!m_bLookAtDummyEnabled)
	{
		ImGui::TextDisabled("Enable the dummy to capture its world position as the scene LookAt.");
		return;
	}

	if (ImGui::DragFloat3("Dummy World Position", &m_vLookAtDummyWorld.x, 0.05f, -100000.f, 100000.f, "%.3f"))
	{
		if (Apply_DummyToSelectedScene(cue))
		{
			Mark_Dirty("Applied the moving LookAt Dummy to the selected scene.");
			m_bPlaying = false;

			if (m_iSelectedKeyframe >= 0 && m_iSelectedKeyframe < static_cast<int32_t>(cue.Keyframes.size()))
			{
				m_fPreviewSeconds =
					static_cast<f32_t>(cue.Keyframes[static_cast<size_t>(m_iSelectedKeyframe)].iTimeMs) * 0.001f;
				(void)Apply_PreviewPose();
			}
		}
		else
		{
			m_strStatus = "LookAt Dummy move was rejected because its pose or tracking frame is invalid.";
		}
	}

	f32_t radius = m_fLookAtDummyRadius;

	if (ImGui::DragFloat("Dummy Radius", &radius, 0.01f, MIN_LOOK_AT_DUMMY_RADIUS, MAX_LOOK_AT_DUMMY_RADIUS, "%.2f"))
	{
		if (!std::isfinite(radius))
		{
			m_strStatus = "Dummy Radius was rejected because it is not finite.";
		}
		else
		{
			m_fLookAtDummyRadius = std::clamp(radius, MIN_LOOK_AT_DUMMY_RADIUS, MAX_LOOK_AT_DUMMY_RADIUS);
			Reset_LookAtDummy();
		}
	}

	if (ImGui::Button("Dummy <- Selected Scene LookAt"))
	{
		if (Sync_DummyFromSelectedScene(cue))
		{
			m_strStatus = "Moved LookAt Dummy to the selected scene.";
		}
		else
		{
			Disable_LookAtDummy("LookAt Dummy was disabled because the selected scene has no valid tracking frame.");
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Selected Scene LookAt <- Dummy"))
	{
		if (Apply_DummyToSelectedScene(cue))
		{
			Mark_Dirty("Applied LookAt Dummy to the selected scene.");
		}
		else
		{
			m_strStatus = "LookAt apply failed: dummy overlaps Eye or tracking frame is unavailable.";
		}
	}

	ImGui::TextDisabled("Dragging the dummy updates LookAt live. Its collision is Debug visualization only.");
}

// true 값을 m_bDirty에 기록한다.
void CCameraTool::Mark_Dirty(const char_t* status)
{
	m_bDirty = true;
	m_bPreviewDraftStale = true;
	m_strStatus = status;
}

// cue.Keyframes.size() 값이 2u 미만인 경우 false를 반환한다. 입력 cue와 pose를 CValtanCinematicCameraController::Sample_Cue에 전달한다.
bool_t CCameraTool::Insert_Keyframe(VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	if (cue.Keyframes.size() < 2u)
	{
		m_strStatus = "Insert requires two valid endpoint keys.";
		return false;
	}

	size_t right = 1u;

	if (m_iSelectedKeyframe > 0)
	{
		right = (std::min)(static_cast<size_t>(m_iSelectedKeyframe + 1), cue.Keyframes.size() - 1u);
	}

	const size_t left = right - 1u;
	const uint32_t leftTime = cue.Keyframes[left].iTimeMs;
	const uint32_t rightTime = cue.Keyframes[right].iTimeMs;

	if (rightTime <= leftTime + 1u)
	{
		m_strStatus = "No millisecond gap is available for another key.";
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_KEYFRAME key = cue.Keyframes[left];
	key.strSceneId = Make_UniqueSceneId(cue);

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (key.strSceneId.empty())
	{
		m_strStatus = "No stable scene ID is available for another scene.";
		return false;
	}

	key.iTimeMs = leftTime + (rightTime - leftTime) / 2u;
	VALTAN_CINEMATIC_CAMERA_POSE pose{};

	if (CValtanCinematicCameraController::Sample_Cue(cue, static_cast<f32_t>(key.iTimeMs) * 0.001f, pose))
	{
		key.vEye = pose.vEye;
		key.vLookAt = pose.vLookAt;
		key.fFovYDegrees = pose.fFovYDegrees;
		key.vUp = pose.vUp;
		key.hasUp = pose.hasUp;
	}

	cue.Keyframes.insert(cue.Keyframes.begin() + right, key);
	m_iSelectedKeyframe = static_cast<int32_t>(right);
	Mark_Dirty("Inserted a sampled camera key into the cue draft.");

	return true;
}

// cue.Keyframes.size() 값이 2u 미만인 경우 false를 반환한다. 입력 cue와 scene를 Capture_CurrentPose에 전달한다.
bool_t CCameraTool::Insert_CapturedScene(VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	if (cue.Keyframes.size() < 2u)
	{
		m_strStatus = "Capture insert requires two valid endpoint scenes.";
		return false;
	}

	size_t right = 1u;

	if (m_iSelectedKeyframe > 0)
	{
		right = (std::min)(static_cast<size_t>(m_iSelectedKeyframe + 1), cue.Keyframes.size() - 1u);
	}

	const size_t left = right - 1u;
	const uint32_t leftTime = cue.Keyframes[left].iTimeMs;
	const uint32_t rightTime = cue.Keyframes[right].iTimeMs;

	if (rightTime <= leftTime + 1u)
	{
		m_strStatus = "No millisecond gap is available for another scene.";
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_KEYFRAME scene = cue.Keyframes[left];
	scene.strSceneId = Make_UniqueSceneId(cue);

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (scene.strSceneId.empty())
	{
		m_strStatus = "No stable scene ID is available for another scene.";
		return false;
	}

	scene.iTimeMs = leftTime + (rightTime - leftTime) / 2u;
	Stop_Preview(false);

	if (!Capture_CurrentPose(cue, scene))
	{
		m_strStatus = "Scene capture failed: pipeline pose or tracking frame is unavailable.";
		return false;
	}

	cue.Keyframes.insert(cue.Keyframes.begin() + right, scene);
	m_iSelectedKeyframe = static_cast<int32_t>(right);
	m_fPreviewSeconds = static_cast<f32_t>(scene.iTimeMs) * 0.001f;
	Mark_Dirty("Captured and inserted a new camera scene.");

	return true;
}

// 시작·끝 키를 보호하고 선택된 내부 카메라 키만 삭제한다.
bool_t CCameraTool::Delete_SelectedKeyframe(VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	// 판단 1. 선택 인덱스와 주시점 더미를 다시 맞추고 문서 변경을 표시한다.
	if (cue.Keyframes.size() <= 2u || m_iSelectedKeyframe <= 0 ||
		m_iSelectedKeyframe >= static_cast<int32_t>(cue.Keyframes.size()) - 1)
	{
		m_strStatus = "Only interior keys can be deleted.";
		return false;
	}

	cue.Keyframes.erase(cue.Keyframes.begin() + m_iSelectedKeyframe);
	m_iSelectedKeyframe = (std::min)(m_iSelectedKeyframe, static_cast<int32_t>(cue.Keyframes.size()) - 1);

	if (m_bLookAtDummyEnabled && !Sync_DummyFromSelectedScene(cue))
	{
		m_bLookAtDummyEnabled = false;
		Reset_LookAtDummy();
	}

	Mark_Dirty("Deleted the selected interior camera key.");

	return true;
}

// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다.
bool_t CCameraTool::Create_Cut()
{
	if (m_bKoukuSource)
	{
		const string name(m_szNewCutName);

		if (!m_bLoaded || name.empty() || name.size() > 128u ||
			MultiByteToWideChar(
				CP_UTF8,
				MB_ERR_INVALID_CHARS,
				name.data(),
				static_cast<int>(name.size()),
				nullptr,
				0) <= 0)
		{
			m_strStatus = "Camera name requires 1..128 UTF-8 bytes.";
			return false;
		}

		VALTAN_CINEMATIC_CAMERA_CUE cue;

		for (uint32_t ordinal = 1u; ordinal <= 65u; ++ordinal)
		{
			cue.strCueId = "camera.kouku.pattern." + std::to_string(ordinal);

			if (!Find_DraftCue(cue.strCueId) && !m_KoukuReservedShotIds.contains(cue.strCueId))
			{
				break;
			}
		}

		if (Find_DraftCue(cue.strCueId) || m_KoukuReservedShotIds.contains(cue.strCueId))
		{
			m_strStatus = "Camera shot IDs are exhausted.";
			return false;
		}

		cue.iDurationMs = 3500u;
		cue.iTransitionInMs = 500u;
		cue.iTransitionOutMs = 500u;
		m_KoukuCameraNames[cue.strCueId] = name;

		const auto id = cue.strCueId;

		m_DraftCues.push_back(std::move(cue));
		Select_Cue(id);
		m_szNewCutName[0] = '\0';
		Mark_Dirty("Created a Kouku Camera cut. Capture one position, then Save.");
		return true;
	}

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_bLoaded || !m_Encounter.Is_Ready())
	{
		m_strStatus = "Reload the camera document before creating a cut.";
		return false;
	}

	const string name(m_szNewCutName);

	if (!Is_ValidCutName(name))
	{
		m_strStatus = "Cut name must be 1-128 characters of a-z A-Z 0-9 . _ -";
		return false;
	}

	if (nullptr != Find_DraftCue(name))
	{
		m_strStatus = "Cut name is already used: " + name;
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_CUE cue;
	cue.strCueId = name;

	if (m_bNewCutTargetsDeath)
	{
		if (m_hasDraftDeathCue)
		{
			m_strStatus = "A death cut already exists: " + m_DraftDeathCue.strCueId;
			return false;
		}

		cue.iDurationMs = DEFAULT_DEATH_CUT_DURATION_MS;
	}
	else
	{
		const vector<ENCOUNTER_PATTERN_REFERENCE>& patterns = m_Encounter.Get_Patterns();

		// 판단 2. m_iNewCutPatternIndex가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
		if (patterns.empty() || m_iNewCutPatternIndex < 0 ||
			m_iNewCutPatternIndex >= static_cast<int32_t>(patterns.size()))
		{
			m_strStatus = "Select a valid pattern for the new cut.";
			return false;
		}

		if (m_DraftCues.size() >= MAX_DOCUMENT_CUE_COUNT)
		{
			m_strStatus = "The document already holds the maximum 32 pattern cuts.";
			return false;
		}

		const ENCOUNTER_PATTERN_REFERENCE& pattern = patterns[static_cast<size_t>(m_iNewCutPatternIndex)];

		if (pattern.stages.empty() || m_iNewCutStageIndex < 0 ||
			m_iNewCutStageIndex >= static_cast<int32_t>(pattern.stages.size()))
		{
			m_strStatus = "Select a valid stage for the new cut.";
			return false;
		}

		const ENCOUNTER_STAGE_REFERENCE& stage = pattern.stages[static_cast<size_t>(m_iNewCutStageIndex)];

		if (0u == stage.iDurationMs)
		{
			m_strStatus = "Selected stage has no authored duration.";
			return false;
		}

		const auto taken = std::find_if(
			m_DraftCues.begin(),
			m_DraftCues.end(),
			[&pattern, &stage](const VALTAN_CINEMATIC_CAMERA_CUE& existing)
			{
				return existing.strPatternId == pattern.patternId && existing.strStageId == stage.stageId;
			});

		if (m_DraftCues.end() != taken)
		{
			m_strStatus = "Stage already owns a cut: " + taken->strCueId;
			return false;
		}

		cue.strPatternId = pattern.patternId;
		cue.strStageId = stage.stageId;
		cue.strStageActionId = stage.actionId;
		cue.iStageIndex = static_cast<uint32_t>(m_iNewCutStageIndex);
		cue.iDurationMs = stage.iDurationMs;
	}

	/* The cut starts with an empty pos list on purpose: the author captures
	   P1..PN one by one. The strict save reparse still requires a start and an
	   end, so Save and playback stay fail-closed below two positions. */
	if (m_bNewCutTargetsDeath)
	{
		m_DraftDeathCue = std::move(cue);
		m_hasDraftDeathCue = true;
	}
	else
	{
		m_DraftCues.push_back(std::move(cue));
	}

	m_strSelectedCueId.clear();
	Select_Cue(name);
	m_szNewCutName[0] = '\0';
	Mark_Dirty("Created an empty camera cut. Capture at least two positions, then Save.");

	return true;
}

// cue가 null인 경우 false를 반환한다. m_strSelectedCueId에 보관한 항목을 비운다. Stop_Preview에 true를 인자로 전달한다.
bool_t CCameraTool::Delete_SelectedCut()
{
	VALTAN_CINEMATIC_CAMERA_CUE* cue = Get_SelectedCue();

	if (nullptr == cue)
	{
		m_strStatus = "Select a camera cut to delete.";
		return false;
	}

	if (Is_DeathCueSelected())
	{
		m_hasDraftDeathCue = false;
		m_DraftDeathCue = VALTAN_CINEMATIC_CAMERA_CUE{};
	}
	else
	{
		if (m_DraftCues.size() <= 1u)
		{
			m_strStatus = "The document must keep at least one pattern cut.";
			return false;
		}

		const string cueId = m_strSelectedCueId;

		m_DraftCues.erase(
			std::find_if(
				m_DraftCues.begin(),
				m_DraftCues.end(),
				[&cueId](const VALTAN_CINEMATIC_CAMERA_CUE& candidate)
				{
					return candidate.strCueId == cueId;
				}));
	}

	Stop_Preview(true);
	m_strSelectedCueId.clear();
	m_iSelectedKeyframe = -1;

	if (m_bLookAtDummyEnabled)
	{
		Disable_LookAtDummy(nullptr);
	}

	// 판단 1. m_DraftCues에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!m_DraftCues.empty())
	{
		Select_Cue(m_DraftCues.front().strCueId);
	}
	else if (m_hasDraftDeathCue)
	{
		Select_Cue(m_DraftDeathCue.strCueId);
	}

	Mark_Dirty("Deleted the selected camera cut draft. Save commits the removal.");

	return true;
}

// cue.Keyframes.size() 값이 MAX_DOCUMENT_KEYFRAME_COUNT 이상인 경우 false를 반환한다. 입력 cue와 captured를 Capture_CurrentPose에 전달한다.
bool_t CCameraTool::Append_CapturedPos(VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	if (cue.Keyframes.size() >= MAX_DOCUMENT_KEYFRAME_COUNT)
	{
		m_strStatus = "The cut already holds the maximum 4096 positions.";
		return false;
	}

	if (cue.iDurationMs < cue.Keyframes.size())
	{
		m_strStatus = "Cue duration is too short to keep every pos one millisecond apart.";
		return false;
	}

	Stop_Preview(false);
	VALTAN_CINEMATIC_CAMERA_KEYFRAME captured{};
	captured.fFovYDegrees = 60.f;

	if (!Capture_CurrentPose(cue, captured))
	{
		m_strStatus = "Pos capture failed: pipeline pose or replicated tracking frame is unavailable.";
		return false;
	}

	captured.strSceneId = Make_UniqueSceneId(cue);

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (captured.strSceneId.empty())
	{
		m_strStatus = "No stable scene ID is available for another pos.";
		return false;
	}

	captured.iTimeMs = 0u;
	cue.Keyframes.push_back(captured);
	Respace_PosTimes(cue);
	m_iSelectedKeyframe = static_cast<int32_t>(cue.Keyframes.size()) - 1;
	m_fPreviewSeconds = static_cast<f32_t>(cue.Keyframes[static_cast<size_t>(m_iSelectedKeyframe)].iTimeMs) * 0.001f;

	if (m_bLookAtDummyEnabled && !Sync_DummyFromSelectedScene(cue))
	{
		m_bLookAtDummyEnabled = false;
		Reset_LookAtDummy();
	}

	Mark_Dirty("Captured the current camera into the pos list.");

	return true;
}

// 선택한 카메라 경로점을 삭제하고 남은 점의 시간을 재배치한다.
bool_t CCameraTool::Delete_SelectedPos(VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	// 판단 1. 미리보기 시각·선택 인덱스·주시점 더미를 새 경로에 맞춘다.
	if (m_iSelectedKeyframe < 0 || m_iSelectedKeyframe >= static_cast<int32_t>(cue.Keyframes.size()))
	{
		m_strStatus = "Select a pos to delete.";
		return false;
	}

	cue.Keyframes.erase(cue.Keyframes.begin() + m_iSelectedKeyframe);
	Respace_PosTimes(cue);

	if (cue.Keyframes.empty())
	{
		m_iSelectedKeyframe = -1;
		m_fPreviewSeconds = 0.f;
	}
	else
	{
		m_iSelectedKeyframe = (std::min)(m_iSelectedKeyframe, static_cast<int32_t>(cue.Keyframes.size()) - 1);
		m_fPreviewSeconds =
			static_cast<f32_t>(cue.Keyframes[static_cast<size_t>(m_iSelectedKeyframe)].iTimeMs) * 0.001f;
	}

	if (m_bLookAtDummyEnabled && !Sync_DummyFromSelectedScene(cue))
	{
		m_bLookAtDummyEnabled = false;
		Reset_LookAtDummy();
	}

	Mark_Dirty("Deleted the selected pos and respaced the path.");

	return true;
}

// 0u 값이 count와 같은 경우 이 단계에서 반환한다.
void CCameraTool::Respace_PosTimes(VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	const size_t count = cue.Keyframes.size();

	if (0u == count)
	{
		return;
	}

	// 판단 1. 점이 하나면 간격을 나눌 구간이 없다. 두 점 이상인 경로에서만 양 끝 사이의 시간을 다시 분배한다.
	if (1u == count)
	{
		cue.Keyframes.front().iTimeMs = 0u;
		return;
	}

	for (size_t index = 0u; index < count; ++index)
	{
		cue.Keyframes[index].iTimeMs =
			static_cast<uint32_t>((static_cast<uint64_t>(cue.iDurationMs) * index) / (count - 1u));
	}
}

string CCameraTool::Make_UniqueSceneId(const VALTAN_CINEMATIC_CAMERA_CUE&) const
{
	// 판단 1. 기존 큐·장면에서 이미 사용한 ID를 피하도록 카메라 장면의 새 식별값을 찾는다.
	const auto exists = [this](const string& sceneId)
	{
		const auto cueContains = [&sceneId](const VALTAN_CINEMATIC_CAMERA_CUE& candidate)
		{
			return std::any_of(
				candidate.Keyframes.begin(),
				candidate.Keyframes.end(),
				[&sceneId](const VALTAN_CINEMATIC_CAMERA_KEYFRAME& scene)
				{
					return scene.strSceneId == sceneId;
				});
		};

		return std::any_of(m_DraftCues.begin(), m_DraftCues.end(), cueContains) ||
			   (m_hasDraftDeathCue && cueContains(m_DraftDeathCue));
	};

	for (uint32_t candidate = 1u; candidate <= 999999u; ++candidate)
	{
		const string sceneId = "camera.scene.auto." + std::to_string(candidate);

		if (!exists(sceneId))
		{
			return sceneId;
		}
	}

	return {};
}

CCameraTool::~CCameraTool()
{
	Stop_CompositionPreview();
	Deactivate();
}

// 호출 위치 · CCameraTool::Render_KeyframeEditor
// 0u 값이 rightSceneIndex와 같은 경우 또는 rightSceneIndex 값이 cue.Keyframes.size() 이상인 경우 0을 반환한다. CValtanCinematicCameraController::Apply_CueTracking에 sampleCue, trackingInput, previous를 인자로 전달한다.
f32_t CCameraTool::Calculate_SegmentArcLength(
	const VALTAN_CINEMATIC_CAMERA_CUE& cue, const size_t rightSceneIndex) const
{
	// 판단 1. rightSceneIndex가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
	if (0u == rightSceneIndex || rightSceneIndex >= cue.Keyframes.size())
	{
		return 0.f;
	}

	VALTAN_CINEMATIC_CAMERA_CUE sampleCue = cue;
	sampleCue.fShakeAmplitude = 0.f;
	sampleCue.iShakeDurationMs = 0u;
	VALTAN_CINEMATIC_CAMERA_INPUT trackingInput{};
	const bool_t tracked = VALTAN_CINEMATIC_TRACKING_MODE::WORLD != sampleCue.eTrackingMode;

	if (tracked && !Build_TrackingInput(sampleCue, trackingInput))
	{
		return 0.f;
	}

	const uint32_t startMs = sampleCue.Keyframes[rightSceneIndex - 1u].iTimeMs;
	const uint32_t endMs = sampleCue.Keyframes[rightSceneIndex].iTimeMs;

	if (endMs <= startMs)
	{
		return 0.f;
	}

	constexpr uint32_t SAMPLE_COUNT = 24u;
	VALTAN_CINEMATIC_CAMERA_POSE previous{};

	if (!CValtanCinematicCameraController::Sample_Cue(sampleCue, static_cast<f32_t>(startMs) * 0.001f, previous))
	{
		return Distance(sampleCue.Keyframes[rightSceneIndex - 1u].vEye, sampleCue.Keyframes[rightSceneIndex].vEye);
	}

	if (tracked && !CValtanCinematicCameraController::Apply_CueTracking(sampleCue, trackingInput, previous))
	{
		return 0.f;
	}

	f32_t length = 0.f;

	for (uint32_t sample = 1u; sample <= SAMPLE_COUNT; ++sample)
	{
		const f32_t alpha = static_cast<f32_t>(sample) / static_cast<f32_t>(SAMPLE_COUNT);
		const f32_t timeMs = static_cast<f32_t>(startMs) + static_cast<f32_t>(endMs - startMs) * alpha;
		VALTAN_CINEMATIC_CAMERA_POSE current{};

		if (!CValtanCinematicCameraController::Sample_Cue(sampleCue, timeMs * 0.001f, current))
		{
			return 0.f;
		}

		if (tracked && !CValtanCinematicCameraController::Apply_CueTracking(sampleCue, trackingInput, current))
		{
			return 0.f;
		}

		length += Distance(previous.vEye, current.vEye);
		previous = current;
	}

	return length;
}

// 호출 위치 · CCameraTool::Render_KeyframeEditor
// arcLength가 유한하지 않은 경우 또는 arcLength 값이 0.0001f 이하인 경우 false를 반환한다. 입력 cue를 Get_MaximumCueDuration에 전달한다.
bool_t CCameraTool::Apply_SelectedSegmentSpeed(VALTAN_CINEMATIC_CAMERA_CUE& cue, const f32_t targetSpeed)
{
	// 판단 1. targetSpeed가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (m_iSelectedKeyframe <= 0 || m_iSelectedKeyframe >= static_cast<int32_t>(cue.Keyframes.size()) ||
		!std::isfinite(targetSpeed) || targetSpeed <= 0.01f)
	{
		m_strStatus = "Select a non-first scene and enter a positive speed.";
		return false;
	}

	const size_t right = static_cast<size_t>(m_iSelectedKeyframe);
	const f32_t arcLength = Calculate_SegmentArcLength(cue, right);

	if (!std::isfinite(arcLength) || arcLength <= 0.0001f)
	{
		m_strStatus = "Selected segment has no measurable camera movement.";
		return false;
	}

	const uint32_t oldDelta = cue.Keyframes[right].iTimeMs - cue.Keyframes[right - 1u].iTimeMs;
	const double desiredMilliseconds = static_cast<double>(arcLength) / static_cast<double>(targetSpeed) * 1000.0;

	if (!std::isfinite(desiredMilliseconds) || desiredMilliseconds < 1.0 ||
		desiredMilliseconds > static_cast<double>(CEncounterPatternReference::MAX_STAGE_DURATION_MS))
	{
		m_strStatus = "Target speed produces an out-of-range segment duration.";
		return false;
	}

	const int64_t newDelta = (std::max)(int64_t{1}, static_cast<int64_t>(std::llround(desiredMilliseconds)));
	const int64_t shift = newDelta - static_cast<int64_t>(oldDelta);
	const int64_t newDuration = static_cast<int64_t>(cue.iDurationMs) + shift;

	if (newDuration <= 0 || newDuration > static_cast<int64_t>(Get_MaximumCueDuration(cue)) ||
		newDuration < static_cast<int64_t>(cue.iTransitionInMs) ||
		newDuration < static_cast<int64_t>(cue.iShakeDurationMs))
	{
		m_strStatus = "Segment speed would move this cue beyond its authored stage duration.";
		return false;
	}

	for (size_t index = right; index < cue.Keyframes.size(); ++index)
	{
		const int64_t shifted = static_cast<int64_t>(cue.Keyframes[index].iTimeMs) + shift;

		if (shifted < 0 || shifted > newDuration)
		{
			m_strStatus = "Segment retime overflowed the camera scene clock.";
			return false;
		}
	}

	for (size_t index = right; index < cue.Keyframes.size(); ++index)
	{
		cue.Keyframes[index].iTimeMs =
			static_cast<uint32_t>(static_cast<int64_t>(cue.Keyframes[index].iTimeMs) + shift);
	}

	cue.iDurationMs = static_cast<uint32_t>(newDuration);
	m_fPreviewSeconds = static_cast<f32_t>(cue.Keyframes[right].iTimeMs) * 0.001f;
	Mark_Dirty("Retimed the selected camera segment from its target speed.");

	return true;
}

// pattern->stages에서 stageId 값이 cue.strStageId와 일치하는 항목을 찾는다.
uint32_t CCameraTool::Get_MaximumCueDuration(const VALTAN_CINEMATIC_CAMERA_CUE& cue) const
{
	if (m_bKoukuSource)
	{
		return 120000u;
	}

	if (Is_DeathCueSelected())
	{
		return CEncounterPatternReference::MAX_STAGE_DURATION_MS;
	}

	const ENCOUNTER_PATTERN_REFERENCE* pattern = m_Encounter.Find_Pattern(cue.strPatternId);

	// 판단 1. pattern의 멤버 stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pattern)
	{
		return CEncounterPatternReference::MAX_STAGE_DURATION_MS;
	}

	const auto stage = std::find_if(
		pattern->stages.begin(),
		pattern->stages.end(),
		[&cue](const ENCOUNTER_STAGE_REFERENCE& candidate)
		{
			return candidate.stageId == cue.strStageId;
		});

	return pattern->stages.end() == stage ? CEncounterPatternReference::MAX_STAGE_DURATION_MS : stage->iDurationMs;
}

// m_bLookAtDummyEnabled 조건이 꺼진 경우 false를 반환한다.
bool_t CCameraTool::Ensure_LookAtDummy()
{
	if (!m_bLookAtDummyEnabled)
	{
		return false;
	}

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (nullptr != m_pLookAtDummyCollider && m_iLookAtDummyLevel == currentLevel)
	{
		return true;
	}

	Reset_LookAtDummy();

	// 판단 1. m_fLookAtDummyRadius가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(m_fLookAtDummyRadius))
	{
		Disable_LookAtDummy("LookAt Dummy was disabled because its radius is invalid.");
		return false;
	}

	m_fLookAtDummyRadius = std::clamp(m_fLookAtDummyRadius, MIN_LOOK_AT_DUMMY_RADIUS, MAX_LOOK_AT_DUMMY_RADIUS);
	Engine::CBounding_Sphere::BOUNDING_SPHERE_DESC descriptor{};
	descriptor.vCenter = float3_t(0.f, 0.f, 0.f);
	descriptor.fRadius = m_fLookAtDummyRadius;
	m_pLookAtDummyCollider = std::dynamic_pointer_cast<Engine::CCollider>(CGameInstance::Get().Clone_Prototype(
		currentLevel,
		TEXT("Prototype_Component_Collider_WorldEntity"),
		&descriptor));

	if (nullptr == m_pLookAtDummyCollider)
	{
		return false;
	}

	m_iLookAtDummyLevel = currentLevel;

	return true;
}

// m_bLookAtDummyEnabled 조건이 꺼진 경우 이 단계에서 반환한다. m_pLookAtDummyCollider가 관리하는 상태의 갱신을 Update에 맡긴다.
void CCameraTool::Update_LookAtDummy()
{
	if (!m_bLookAtDummyEnabled)
	{
		return;
	}

	if (!Is_ValidAuthoringPosition(m_vLookAtDummyWorld))
	{
		m_bLookAtDummyEnabled = false;
		Reset_LookAtDummy();
		m_strStatus = "LookAt Dummy was disabled because its world position is invalid.";
		return;
	}

	// 판단 1. Update 호출은 Ensure_LookAtDummy 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Ensure_LookAtDummy())
	{
		return;
	}

	m_pLookAtDummyCollider->Update(
		XMMatrixTranslation(m_vLookAtDummyWorld.x, m_vLookAtDummyWorld.y, m_vLookAtDummyWorld.z));
#ifdef _DEBUG
	(void)CGameInstance::Get().Add_DebugComponent(m_pLookAtDummyCollider);
#endif
}

// m_pLookAtDummyCollider의 참조를 해제한다.
void CCameraTool::Reset_LookAtDummy()
{
	m_pLookAtDummyCollider.reset();
	m_iLookAtDummyLevel = static_cast<uint32_t>(-1);
}

// false 값을 m_bLookAtDummyEnabled에 기록한다.
void CCameraTool::Disable_LookAtDummy(const char_t* status)
{
	m_bLookAtDummyEnabled = false;
	m_vLookAtDummyWorld = {};
	Reset_LookAtDummy();

	if (nullptr != status)
	{
		m_strStatus = status;
	}
}

// true 값을 m_bLookAtDummyEnabled에 기록한다. pose.vLookAt 값을 m_vLookAtDummyWorld에 대응시켜 기록한다.
bool_t CCameraTool::Sync_DummyFromSelectedScene(const VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	if (m_iSelectedKeyframe < 0 || m_iSelectedKeyframe >= static_cast<int32_t>(cue.Keyframes.size()))
	{
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE pose{};

	// 판단 1. m_vLookAtDummyWorld 갱신은 Resolve_SceneWorldPose 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!Resolve_SceneWorldPose(cue, cue.Keyframes[static_cast<size_t>(m_iSelectedKeyframe)], pose) ||
		!Is_ValidAuthoringPose(pose))
	{
		return false;
	}

	m_vLookAtDummyWorld = pose.vLookAt;
	m_bLookAtDummyEnabled = true;

	return true;
}

// Is_ValidAuthoringPosition(m_vLookAtDummyWorld) 검사를 통과하지 못한 경우 false를 반환한다. 입력 cue와 scene, pose를 Resolve_SceneWorldPose에 전달한다.
bool_t CCameraTool::Apply_DummyToSelectedScene(VALTAN_CINEMATIC_CAMERA_CUE& cue)
{
	if (!m_bLookAtDummyEnabled || m_iSelectedKeyframe < 0 ||
		m_iSelectedKeyframe >= static_cast<int32_t>(cue.Keyframes.size()))
	{
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_KEYFRAME& scene = cue.Keyframes[static_cast<size_t>(m_iSelectedKeyframe)];

	if (!Is_ValidAuthoringPosition(m_vLookAtDummyWorld))
	{
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE pose{};

	// 판단 1. Is_ValidAuthoringPose도 pose를 사용하므로 먼저 Resolve_SceneWorldPose의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve_SceneWorldPose(cue, scene, pose))
	{
		return false;
	}

	pose.vLookAt = m_vLookAtDummyWorld;

	if (!Is_ValidAuthoringPose(pose))
	{
		return false;
	}

	if (VALTAN_CINEMATIC_TRACKING_MODE::WORLD != cue.eTrackingMode)
	{
		VALTAN_CINEMATIC_CAMERA_INPUT input{};

		if (!Build_TrackingInput(cue, input) || !CValtanCinematicCameraController::Remove_CueTracking(cue, input, pose))
		{
			return false;
		}
	}

	if (!Is_ValidAuthoringPose(pose))
	{
		return false;
	}

	scene.vLookAt = pose.vLookAt;

	return true;
}
NS_END
