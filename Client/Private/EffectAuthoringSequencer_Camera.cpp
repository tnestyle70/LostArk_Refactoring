// 시퀀서 카메라 행을 읽고 검증·편집하며 현재 시각의 카메라를 샘플링하고 미리보기 종료 시 제어를 해제한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "EffectAuthoringSequencer.h"
#include "Timeline_Playback.h"
#include "EffectSequenceDataParser.h"
#include "Camera.h"
#include "Camera_Free.h"
#include "CameraTool.h"
#include "CompositionTimeline.h"
#include "DataJson.h"
#include "EffectEditingSession.h"
#include "Effect_Object.h"
#include "Effect_Presentation.h"
#include "GameInstance.h"
#include "ProjectDataRoot.h"
#include "ValtanCinematicCameraController.h"
#include <numeric>
#include <ostream>

NS_BEGIN(Client)

// m_Camera.lock() 값이 camera와 같은 경우 이 단계에서 반환한다. camera 값을 m_Camera에 기록한다.
void CEffectAuthoringSequencer::Set_Camera(const shared_ptr<Engine::CCamera>& camera)
{
	if (m_Camera.lock() == camera)
	{
		return;
	}

	Stop();
	m_Camera = camera;
}

// true 값을 m_RecoveryCameraOpen에 기록한다.
bool CEffectAuthoringSequencer::Ensure_RecoveryCameraSaved(string& status)
{
	if (!m_RecoveryCameraSession.Is_Dirty())
	{
		return true;
	}

	m_RecoveryCameraOpen = true;
	status = "Save camera source in Sequence Camera Tool first. Arrangement Save does not commit the Product camera.";
	m_RecoveryCameraStatus = status;

	return false;
}

// Camera Preview는 Effect/Animation occurrence를 만들지 않는다. 현재 Model View의 root에
// 기존 sampler를 적용하며 별도 시계를 써서 Append 대상인 저장 커서와 dirty를 보존한다.
bool CEffectAuthoringSequencer::Preview_CameraSource(
	const string& effectId, const string& cameraId, const float4x4_t& root)
{
	RESOURCE_ENTRY resource;
	resource.kind = TRACK_KIND::CAMERA;
	resource.cameraEffectId = effectId;
	resource.cameraSourceId = cameraId;

	return Preview_CameraResource(resource, &root);
}

// Runtime override token은 sampler instance의 수명에만 묶인다. 같은 도구 계열의
// 숨은 instance가 Stop될 때 현재 보이는 다른 instance의 카메라를 해제하지 않는다.
uint64_t CEffectAuthoringSequencer::Camera_Owner(const void* sampler)
{
	return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(sampler));
}

// 두 방향의 외적을 구한다. 계산 입력은 XMVector3Normalize(XMLoadFloat3(&up)), XMVector3Normalize(direction)이다.
bool CEffectAuthoringSequencer::Camera_ValidUp(const float3_t& eye, const float3_t& target, const float3_t& up)
{
	const float values[] = {up.x, up.y, up.z};

	for (float value : values)
	{
		// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(value) || std::abs(value) > 100000.f)
		{
			return false;
		}
	}

	const auto direction = XMLoadFloat3(&target) - XMLoadFloat3(&eye);
	const float directionSq = XMVectorGetX(XMVector3LengthSq(direction));
	const float upSq = XMVectorGetX(XMVector3LengthSq(XMLoadFloat3(&up)));

	if (!std::isfinite(directionSq) || directionSq <= .000001f || !std::isfinite(upSq) || upSq <= .000001f)
	{
		return false;
	}

	const float crossSq = XMVectorGetX(
		XMVector3LengthSq(XMVector3Cross(XMVector3Normalize(XMLoadFloat3(&up)), XMVector3Normalize(direction))));

	return std::isfinite(crossSq) && crossSq > .000001f;
}

// fov를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool CEffectAuthoringSequencer::Camera_ConvertFov(float& fov, const float aspect, const bool toHorizontal)
{
	// 판단 1. fov가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fov) || fov <= 1.f || fov >= 179.f || !std::isfinite(aspect) || aspect <= 0.f)
	{
		return false;
	}

	const float tangent = std::tan(XMConvertToRadians(fov) * .5f);
	const float converted = XMConvertToDegrees(2.f * std::atan(toHorizontal ? tangent * aspect : tangent / aspect));

	if (!std::isfinite(converted) || converted <= 1.f || converted >= 179.f)
	{
		return false;
	}

	fov = converted;

	return true;
}

// aspect가 유한한 경우 그리고 aspect 값이 0.f 초과인 경우 true를 반환한다.
bool CEffectAuthoringSequencer::Camera_CurrentAspect(float& aspect)
{
	const auto* projection = CGameInstance::Get().Get_Transform(D3DTS::PROJ);

	// 판단 1. projection->_11가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!projection || !std::isfinite(projection->_11) || projection->_11 <= 0.f || !std::isfinite(projection->_22) ||
		projection->_22 <= 0.f)
	{
		return false;
	}

	aspect = projection->_22 / projection->_11;

	return std::isfinite(aspect) && aspect > 0.f;
}

bool CEffectAuthoringSequencer::Camera_ToModelPose(
	const float4x4_t& root, VALTAN_CINEMATIC_CAMERA_POSE& pose, string& status)
{
	const auto world = XMLoadFloat4x4(&root);

	if (XMMatrixIsNaN(world) || XMMatrixIsInfinite(world))
	{
		status = "The preview model root is not finite; the camera key was preserved.";
		return false;
	}

	vector_t determinant;
	const auto inverse = XMMatrixInverse(&determinant, world);
	const float det = XMVectorGetX(determinant);

	// 판단 1. 모델의 사전 배율이 작아도 유효할 수 있다. 행렬식에 고정 임계값을 두지 않고 특이행렬이나 유한하지 않은 역행렬만 거절한다.
	if (!std::isfinite(det) || det == 0.f || XMMatrixIsNaN(inverse) || XMMatrixIsInfinite(inverse))
	{
		status = "The preview model root cannot be inverted; the camera key was preserved.";
		return false;
	}

	auto candidate = pose;

	XMStoreFloat3(&candidate.vEye, XMVector3TransformCoord(XMLoadFloat3(&pose.vEye), inverse));
	XMStoreFloat3(&candidate.vLookAt, XMVector3TransformCoord(XMLoadFloat3(&pose.vLookAt), inverse));
	XMStoreFloat3(&candidate.vUp, XMVector3TransformNormal(XMLoadFloat3(&pose.vUp), inverse));

	if (!candidate.hasUp || !Camera_ValidUp(candidate.vEye, candidate.vLookAt, candidate.vUp))
	{
		status = "The model-relative camera basis is invalid; the camera key was preserved.";
		return false;
	}

	pose = candidate;
	status.clear();

	return true;
}

bool CEffectAuthoringSequencer::Validate_CameraRows(const vector<CAMERA_ROW>& rows)
{
	return CEffectRecoveryCamera::Validate(rows, m_Status);
}

// 직접 호출 · CEffectAuthoringSequencer::Load_Sequence(EffectAuthoringSequencer.cpp)
// document, required, out를 CEffectRecoveryCamera의 Parse에 전달해 얻은 결과를 반환한다.
bool CEffectAuthoringSequencer::Parse_CameraRows(
	const DATA_JSON_VALUE& document, const bool required, vector<CAMERA_ROW>& out)
{
	return CEffectRecoveryCamera::Parse(document, required, out, m_Status);
}

// 출력 문서에 cameras, cameraId, displayName 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
void CEffectAuthoringSequencer::Write_CameraRows(std::ostream& out) const
{
	out << ",\n  \"cameras\": [";

	for (size_t i = 0; i < m_CameraRows.size(); ++i)
	{
		const auto& row = m_CameraRows[i];
		out << (i ? ",\n" : "\n") << "    {\"cameraId\": \"" << CDataJson::Escape(row.id) << "\", \"displayName\": \""
			<< CDataJson::Escape(row.label) << "\", \"source\": \"" << CDataJson::Escape(row.source)
			<< "\", \"space\": \"" << (row.modelRelative ? "MODEL_ROOT" : "WORLD") << "\", \"fovAxis\": \""
			<< (row.horizontalFov ? "HORIZONTAL" : "VERTICAL") << "\", \"startMs\": " << row.startMs
			<< ", \"durationMs\": " << row.cue.iDurationMs << ", \"muted\": " << (row.muted ? "true" : "false")
			<< ", \"interpolation\": \""
			<< (row.cue.eInterpolation == VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM ? "CATMULL_ROM" : "LINEAR")
			<< "\", \"easing\": \""
			<< (row.cue.eEasing == VALTAN_CINEMATIC_CAMERA_EASING::HOLD         ? "HOLD"
				: row.cue.eEasing == VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP ? "SMOOTHSTEP"
																				: "LINEAR")
			<< "\", \"keys\": [";

		for (size_t j = 0; j < row.cue.Keyframes.size(); ++j)
		{
			const auto& key = row.cue.Keyframes[j];
			const auto& up = row.upVectors[j];
			out << (j ? ", " : "") << "{\"keyId\": \"" << CDataJson::Escape(key.strSceneId)
				<< "\", \"timeMs\": " << key.iTimeMs << ", \"eye\": [" << key.vEye.x << ", " << key.vEye.y << ", "
				<< key.vEye.z << "], \"lookAt\": [" << key.vLookAt.x << ", " << key.vLookAt.y << ", " << key.vLookAt.z
				<< "], \"up\": [" << up.x << ", " << up.y << ", " << up.z << "], \"fovDegrees\": " << key.fFovYDegrees;

			if (key.cutBefore)
			{
				out << ", \"cutBefore\": true";
			}

			out << "}";
		}

		out << "]";

		// 판단 1. 직접 만든 카메라 행에는 원본 참조가 없다. 원본 이펙트에서 가져온 행에만 카메라 ID와 기준 시각·배속을 함께 저장해 다음 편집에서 연결을 복원한다.
		if (!row.sourceEffectId.empty())
		{
			out << ", \"sourceCamera\": {\"effectId\": \"" << CDataJson::Escape(row.sourceEffectId)
				<< "\", \"cameraId\": \"" << CDataJson::Escape(row.sourceCameraId)
				<< "\", \"clockAtStartMs\": " << row.sourceClockAtStartMs << ", \"playRate\": " << row.sourcePlayRate
				<< "}";
		}

		out << "}";
	}

	out << "\n  ]";
}

bool CEffectAuthoringSequencer::Read_RecoveryCameras(
	const EFFECT_RESOURCE_KEY& key, vector<CAMERA_ROW>& rows, vector<CLIP>& animations)
{
	animations.clear();

	if (key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT || !key.strStableId.ends_with(".restore"))
	{
		rows.clear();
		return true;
	}

	EFFECT_RECOVERY_CAMERA_DOCUMENT recovery;

	if (!key.Is_Valid() || !CEffectRecoveryCamera::Load(key.strStableId, recovery, m_Status))
	{
		return false;
	}

	if (!recovery.exists)
	{
		rows.clear();
		return true;
	}

	if (recovery.asset != m_AssetName || recovery.sequence != m_SelectedSequence)
	{
		m_Status = "Recovery camera preset must match its character and skill.";
		return false;
	}

	const auto& root = recovery.document;
	const auto version = recovery.version;
	auto staged = std::move(recovery.rows);

	for (auto& camera : staged)
	{
		camera.sourceEffectId = key.strStableId;
		camera.sourceCameraId = camera.id;
		camera.sourceClockAtStartMs = camera.startMs;
	}

	if (!staged.empty() && (m_UseKouku || !m_ModelRoot || m_DefaultAnchorSlotId != "root"))
	{
		m_Status = "Select Model root / root anchor to preview this character camera preset.";
		return false;
	}

	if (version == 4u)
	{
		bool customAnimation = false;
		vector<SOUND_ROW> sounds;
		vector<COLLIDER_ROW> colliders;

		if (!Parse_AdditionalRows(root, version, animations, customAnimation, sounds, colliders))
		{
			return false;
		}

		// 판단 1. Animation과 Effect는 각자 저장된 수명을 유지한다. native clip별 ms 올림으로
		// Artist Alt V는 Animation 6001 ms / Effect 6000 ms이며 전체 시계는 DurationMs가
		// 두 track 끝의 최댓값을 사용한다. Parse_AdditionalRows의 clip/상한/겹침 검증은 유지한다.
		for (const auto& row : animations)
		{
			if (!row.memberId.empty())
			{
				m_Status = "Recovery animation must use this character's model root.";
				return false;
			}
		}

		if (!animations.empty() && (m_UseKouku || !m_ModelRoot || m_DefaultAnchorSlotId != "root"))
		{
			m_Status = "Select Model root / root anchor to preview this recovery animation.";
			return false;
		}

		if (!sounds.empty() || !colliders.empty())
		{
			m_Status = "Recovery camera preview uses its Effect, Animation and Camera rows only.";
		}
		else
		{
			m_Status.clear();
		}
	}
	else
	{
		m_Status.clear();
	}

	rows = std::move(staged);

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Preview_CameraResource
// true 값을 m_CameraOwned에 기록한다. 입력 clockMs와 root, camera->Get_AspectRatio()를 CEffectRecoveryCamera::Sample에 전달한다.
bool CEffectAuthoringSequencer::Sample_Camera(
	const uint32_t clockMs, const float4x4_t& root, const vector<CAMERA_ROW>* overrideRows)
{
	const auto& rows = overrideRows ? *overrideRows : (m_Transient ? m_TransientCameraRows : m_CameraRows);
	const CAMERA_ROW* active = nullptr;

	for (const auto& row : rows)
	{
		if (!row.muted && CTimeline_Playback::Is_Active(clockMs, row.startMs, row.cue.iDurationMs))
		{
			if (active)
			{
				m_Status = "Overlapping camera rows cannot own the view simultaneously.";
				return false;
			}

			active = &row;
		}
	}

	if (!active)
	{
		Release_Camera();
		return true;
	}

	const auto camera = m_Camera.lock();

	// 판단 1. camera의 멤버 Is_PresentationOverrideOwnedBy에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!camera)
	{
		m_Status = "This Level has not supplied an authoring camera.";
		return false;
	}

	const auto followCamera = std::dynamic_pointer_cast<CCamera_Free>(camera);

	if (followCamera && !followCamera->Is_FollowEnabled())
	{
		Release_Camera();
		return true;
	}

	if (m_CameraOwned && !camera->Is_PresentationOverrideOwnedBy(Camera_Owner(this)))
	{
		m_CameraOwned = false;
		m_Status = "Effect camera was preempted by another presentation owner.";
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE pose;
	float3_t up;

	if (!CEffectRecoveryCamera::Sample(*active, clockMs, root, camera->Get_AspectRatio(), pose, up, m_Status))
	{
		return false;
	}

	if (!camera->Begin_PresentationOverride(
			Camera_Owner(this),
			Engine::CCamera::PRESENTATION_PRIORITY::AUTHORING_PREVIEW))
	{
		m_Status = "Effect camera is unavailable while another cinematic or preview owns the view.";
		return false;
	}

	m_CameraOwned = true;

	if (!camera->Apply_PresentationPoseWithUp(Camera_Owner(this), pose.vEye, pose.vLookAt, up, pose.fFovYDegrees))
	{
		m_Status = "Effect camera pose was rejected.";
		Release_Camera();
		return false;
	}

	return true;
}

// row.cue.Keyframes.size() 값이 row.upVectors.size()와 다른 경우 false를 반환한다.
bool CEffectAuthoringSequencer::Sort_CameraKeys(CAMERA_ROW& row)
{
	if (row.cue.Keyframes.size() != row.upVectors.size())
	{
		m_Status = "Camera key/up-vector count differs.";
		return false;
	}

	// 판단 1. 시각이 같은 키는 원래 인덱스 순서를 유지하며 상향 벡터도 함께 옮긴다.
	vector<pair<uint32_t, size_t>> order;
	order.reserve(row.cue.Keyframes.size());

	for (size_t index = 0; index < row.cue.Keyframes.size(); ++index)
	{
		order.emplace_back(row.cue.Keyframes[index].iTimeMs, index);
	}

	std::ranges::sort(order);

	auto keys = row.cue.Keyframes;
	auto ups = row.upVectors;

	for (size_t i = 0; i < order.size(); ++i)
	{
		row.cue.Keyframes[i] = std::move(keys[order[i].second]);
		row.upVectors[i] = ups[order[i].second];
	}

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Resolve_CameraResource
// row.cue.Keyframes.size() 값이 row.upVectors.size()와 다른 경우 또는 time 값이 row.cue.iDurationMs 초과인 경우 false를 반환한다. CCameraTool::Capture_ViewPose에 pose를 인자로 전달한다.
bool CEffectAuthoringSequencer::Capture_CameraKey(CAMERA_ROW& row, const uint32_t time)
{
	if (row.cue.Keyframes.size() != row.upVectors.size() || time > row.cue.iDurationMs)
	{
		m_Status = "Cannot capture into inconsistent camera keys or outside their duration.";
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE pose;
	float3_t up;
	const auto* view = CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW);

	if (!view || !CCameraTool::Capture_ViewPose(pose))
	{
		m_Status = "Current camera pose is unavailable.";
		return false;
	}

	XMStoreFloat3(&up, XMLoadFloat4x4(view).r[1]);

	if (row.horizontalFov)
	{
		float aspect = 0.f;

		if (!Camera_CurrentAspect(aspect) || !Camera_ConvertFov(pose.fFovYDegrees, aspect, true))
		{
			m_Status = "Cannot capture horizontal FOV from the current projection.";
			return false;
		}
	}

	if (row.modelRelative)
	{
		float4x4_t root;

		// 판단 1. XMLoadFloat4x4도 root를 사용하므로 먼저 Resolve_Root의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Resolve_Root(root))
		{
			return false;
		}

		const auto inverse = XMMatrixInverse(nullptr, XMLoadFloat4x4(&root));

		XMStoreFloat3(&pose.vEye, XMVector3TransformCoord(XMLoadFloat3(&pose.vEye), inverse));
		XMStoreFloat3(&pose.vLookAt, XMVector3TransformCoord(XMLoadFloat3(&pose.vLookAt), inverse));
		XMStoreFloat3(&up, XMVector3TransformNormal(XMLoadFloat3(&up), inverse));
	}

	if (!Camera_ValidUp(pose.vEye, pose.vLookAt, up))
	{
		m_Status = "Captured camera has a degenerate basis.";
		return false;
	}

	auto found = std::ranges::find(row.cue.Keyframes, time, &VALTAN_CINEMATIC_CAMERA_KEYFRAME::iTimeMs);
	VALTAN_CINEMATIC_CAMERA_KEYFRAME key;
	key.strSceneId =
		found == row.cue.Keyframes.end() ? CEffectEditingSession::New_Id("camera.key.") : found->strSceneId;
	key.iTimeMs = time;
	key.vEye = pose.vEye;
	key.vLookAt = pose.vLookAt;
	key.fFovYDegrees = pose.fFovYDegrees;

	// 판단 2. row.cue.Keyframes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 row.cue.Keyframes에 결과를 추가한다.
	if (found == row.cue.Keyframes.end())
	{
		row.cue.Keyframes.push_back(key);
		row.upVectors.push_back(up);
	}
	else
	{
		row.upVectors[static_cast<size_t>(found - row.cue.Keyframes.begin())] = up;
		*found = key;
	}

	if (!Sort_CameraKeys(row))
	{
		return false;
	}

	row.source = "PROJECT_TUNED";

	return true;
}

// m_CameraOwned를 false로 되돌린다.
void CEffectAuthoringSequencer::Release_Camera()
{
	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto camera = m_Camera.lock();
		m_CameraOwned && camera && camera->Is_PresentationOverrideOwnedBy(Camera_Owner(this)))
	{
		camera->End_PresentationOverride(Camera_Owner(this));
	}

	m_CameraOwned = false;
}

bool CEffectAuthoringSequencer::Resolve_CameraResource(const RESOURCE_ENTRY& resource, CAMERA_ROW& row)
{
	if (resource.cameraEffectId.empty())
	{
		row = {};
		row.id = CEffectEditingSession::New_Id("camera.row.");
		row.label = "Current camera view";
		row.cue.strCueId = row.id;
		row.cue.iDurationMs = 1000u;
		row.modelRelative = m_ModelRoot;
		return Capture_CameraKey(row, 0u) && Validate_CameraRows({row});
	}

	EFFECT_RECOVERY_CAMERA_DOCUMENT document;
	const vector<CAMERA_ROW>* rows = nullptr;

	// 판단 1. 선택 시점의 표시 snapshot을 저장 정본으로 쓰지 않는다. source 편집 중이면 같은
	// authoring session의 검증된 draft를, 그 외에는 최신 디스크의 해당 cut만 값으로 가져온다.
	if (m_RecoveryCameraSession.EffectId() == resource.cameraEffectId)
	{
		rows = &m_RecoveryCameraSession.Rows();
	}
	else
	{
		if (!CEffectRecoveryCamera::Load(resource.cameraEffectId, document, m_Status))
		{
			return false;
		}

		rows = &document.rows;
	}

	const auto source = Find_TimelineRow(*rows, resource.cameraSourceId);

	if (source == rows->end())
	{
		m_Status = "The camera source no longer exists. Refresh Cameras; existing sequence rows are preserved.";
		return false;
	}

	row = *source;
	row.sourceEffectId = resource.cameraEffectId;
	row.sourceCameraId = source->id;
	row.sourceClockAtStartMs = source->startMs;
	row.sourcePlayRate = 1.f;

	return Validate_CameraRows({row});
}

// true 값을 m_Active에 기록한다. 0.0 값을 m_CameraResourceClockMs에 대응시켜 기록한다.
bool CEffectAuthoringSequencer::Preview_CameraResource(const RESOURCE_ENTRY& resource, const float4x4_t* rootOverride)
{
	CAMERA_ROW row;

	if (!Resolve_CameraResource(resource, row))
	{
		return false;
	}

	const auto camera = m_Camera.lock();

	// 판단 1. camera의 멤버 Get_AspectRatio에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!camera)
	{
		m_Status = "This Level has not supplied an authoring camera.";
		return false;
	}

	const auto follow = std::dynamic_pointer_cast<CCamera_Free>(camera);

	if (follow && !follow->Is_FollowEnabled())
	{
		m_Status = "Switch to Follow camera (F6) to preview this Camera resource.";
		return false;
	}

	float4x4_t root;

	if (rootOverride)
	{
		root = *rootOverride;
	}
	// 판단 2. CEffectRecoveryCamera::Sample도 root를 사용하므로 먼저 Resolve_Root의 결과를 확인한다. 이 경우에는 false를 반환한다.
	else if (!Resolve_Root(root))
	{
		return false;
	}

	row.startMs = 0u;
	row.muted = false;
	VALTAN_CINEMATIC_CAMERA_POSE pose;
	float3_t up;

	if (!CEffectRecoveryCamera::Sample(row, 0u, root, camera->Get_AspectRatio(), pose, up, m_Status))
	{
		return false;
	}

	Stop();
	m_CameraResourceRoot = root;
	m_CameraResourcePreviewRows = {std::move(row)};
	m_CameraResourceClockMs = 0.0;

	if (!Sample_Camera(0u, m_CameraResourceRoot, &m_CameraResourcePreviewRows))
	{
		Stop();
		return false;
	}

	m_Active = true;
	m_Paused = false;
	m_SkipNextPlaybackDelta = true;
	m_Interaction = true;
	m_Status = "Camera preview only. Append adds the selected cut at the unchanged sequence cursor.";

	return true;
}

// Has_PendingBoxEdit 검사를 통과한 경우 false를 반환한다. row를 m_CameraRows의 끝에 추가한다. row 항목을 m_CameraRows 끝에 추가해 수집한 순서를 보존한다.
bool CEffectAuthoringSequencer::Append_CameraResource(const RESOURCE_ENTRY& resource)
{
	TIMELINE_EDIT edit(*this);

	if (Has_PendingBoxEdit())
	{
		m_Status = "Apply or Revert Box Detail before appending a Camera. Existing rows are preserved.";
		return false;
	}

	CAMERA_ROW row;

	// 판단 1. CEffectEditingSession::New_Id도 row를 사용하므로 먼저 Resolve_CameraResource의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Resolve_CameraResource(resource, row))
	{
		return false;
	}

	row.id = CEffectEditingSession::New_Id("camera.row.");
	row.cue.strCueId = row.id;
	row.startMs = ClockMs();
	row.muted = false;

	auto staged = m_CameraRows;

	// 판단 2. staged에 넣을 값은 m_TransientCameraRows의 각 항목에서 가져온다.
	for (auto preview : m_TransientCameraRows)
	{
		preview.id = CEffectEditingSession::New_Id("camera.row.");
		preview.cue.strCueId = preview.id;
		staged.push_back(std::move(preview));
	}

	staged.push_back(row);

	if (!Validate_CameraRows(staged))
	{
		return false;
	}

	if (!m_CameraResourcePreviewRows.empty() || !m_AnimationResourcePreviewRows.empty())
	{
		Stop();
	}

	if (!Commit_TransientPreview())
	{
		return false;
	}

	m_CameraRows.push_back(std::move(row));
	m_Dirty = true;
	m_BoxDetailOpen = true;
	Select_TimelineRow(TRACK_KIND::CAMERA, m_CameraRows.back().id);

	if (m_Active && !Sample())
	{
		Stop();
		return true;
	}

	m_Status = "Appended Camera at " + std::to_string(ClockMs()) + " ms. Sequence Save preserves its source link.";

	return true;
}

// 화면의 “Preview Camera” 항목의 입력 분기에서 Preview_CameraResource를 호출해 편집 명령을 적용한다.
void CEffectAuthoringSequencer::Render_CameraResourceActions(const RESOURCE_ENTRY& resource)
{
	ImGui::TextWrapped("%s / %u ms", resource.label.c_str(), resource.durationMs);

	// 판단 1. ‘Preview Camera’에 선택 입력이 들어온 프레임에만 Preview_CameraResource을 호출한다.
	if (ImGui::Button("Preview Camera"))
	{
		Preview_CameraResource(resource);
	}

	ImGui::SameLine();

	if (ImGui::Button("Append Camera at Cursor"))
	{
		Append_CameraResource(resource);
	}

	if (!m_CameraResourcePreviewRows.empty())
	{
		ImGui::SameLine();

		if (ImGui::Button("Stop Camera Preview"))
		{
			Stop();
		}
	}

	// 판단 2. m_CameraResourcePreviewRows에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!m_CameraResourcePreviewRows.empty())
	{
		int time = static_cast<int>(m_CameraResourceClockMs);
		const auto duration = m_CameraResourcePreviewRows.front().cue.iDurationMs;

		// 판단 2-1. ‘Camera preview time’의 값이 실제로 바뀐 경우에만 m_CameraResourceClockMs에 time 값을 저장한다.
		if (ImGui::SliderInt("Camera preview time", &time, 0, static_cast<int>(duration - 1u), "%d ms"))
		{
			m_CameraResourceClockMs = time;
			m_Paused = true;

			if (!Sample())
			{
				Stop();
			}
		}
	}

	if (!resource.cameraEffectId.empty())
	{
		if (ImGui::Button("Open Sequence Camera Tool"))
		{
			CAMERA_ROW row;

			if (Resolve_CameraResource(resource, row))
			{
				Open_RecoveryCameraTool(row);
			}
		}

		ImGui::TextDisabled(
			"Preview uses the current Model View / world anchor. Camera keys retain their original source.");
	}
}

// 슬라이더를 건드린 첫 프레임에만 키와 상향 벡터를 복사한다.
static EFFECT_CAMERA_ROW& Edit_CameraRow(const EFFECT_CAMERA_ROW& original, optional<EFFECT_CAMERA_ROW>& edited)
{
	if (!edited)
	{
		edited = original;
	}

	return *edited;
}

static bool Render_CameraKey(const EFFECT_CAMERA_ROW& original, optional<EFFECT_CAMERA_ROW>& edited, size_t keyIndex)
{
	const auto& current = edited ? *edited : original;
	const auto& key = current.cue.Keyframes[keyIndex];
	int time = static_cast<int>(key.iTimeMs);
	auto eye = key.vEye, lookAt = key.vLookAt, up = current.upVectors[keyIndex];
	float fov = key.fFovYDegrees;
	bool keyChanged = false;
	ImGui::PushID(key.strSceneId.c_str());
	ImGui::SetNextItemWidth(110.f);

	const bool timeChanged = ImGui::DragInt("Time", &time, 1.f, 0, int(current.cue.iDurationMs), "%d ms");
	keyChanged |= timeChanged;
	ImGui::SameLine();
	ImGui::SetNextItemWidth(190.f);
	keyChanged |= ImGui::DragFloat3("Eye", &eye.x, .01f);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(190.f);
	keyChanged |= ImGui::DragFloat3("Look at", &lookAt.x, .01f);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(110.f);
	keyChanged |= ImGui::DragFloat(current.horizontalFov ? "FOV X" : "FOV Y", &fov, .1f, 1.01f, 178.99f);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(190.f);
	keyChanged |= ImGui::DragFloat3("Up", &up.x, .01f);
	ImGui::PopID();

	// 판단 1. 키의 시각과 자세는 같은 후보 행에서 바꾼다. 검증 전에는 저장된 행이 유지된다.
	if (keyChanged)
	{
		auto& draft = Edit_CameraRow(original, edited);
		auto& target = draft.cue.Keyframes[keyIndex];

		if (timeChanged)
		{
			target.iTimeMs = static_cast<uint32_t>((std::clamp)(time, 0, int(draft.cue.iDurationMs)));
		}

		target.vEye = eye;
		target.vLookAt = lookAt;
		target.fFovYDegrees = fov;
		draft.upVectors[keyIndex] = up;
	}

	return keyChanged;
}
void CEffectAuthoringSequencer::Render_CameraEditor()
{
	auto& rows = m_Transient ? m_TransientCameraRows : m_CameraRows;

	// 판단 1. ‘Add Camera from current view’에 선택 입력이 들어온 프레임에만 row.id에
	// CEffectEditingSession::New_Id("camera.row.") 값을 저장한다.
	if (ImGui::Button("Add Camera from current view"))
	{
		CAMERA_ROW row;
		row.id = CEffectEditingSession::New_Id("camera.row.");
		row.label = "Camera";
		row.startMs = (std::min)(ClockMs(), MAX_SEQUENCE_MS - 1000u);
		row.cue.iDurationMs = 1000u;
		row.modelRelative = m_ModelRoot;
		row.cue.strCueId = row.id;

		if (Capture_CameraKey(row, 0u))
		{
			auto staged = rows;
			staged.push_back(row);

			if (Validate_CameraRows(staged))
			{
				TIMELINE_EDIT edit(*this);
				rows = std::move(staged);
				m_SelectedCamera = row.id;
				m_Dirty = true;
			}
		}
	}

	if (m_Transient)
	{
		ImGui::SameLine();

		if (ImGui::Button("Append preview and cameras"))
		{
			if (Commit_TransientPreview())
			{
				return;
			}
		}
	}

	auto found = Find_TimelineRow(rows, m_SelectedCamera);

	if (found == rows.end())
	{
		return;
	}

	if (!found->sourceEffectId.empty())
	{
		if (ImGui::Button("Open Sequence Camera Tool"))
		{
			(void)Open_RecoveryCameraTool(*found);
		}

		ImGui::TextWrapped(
			"Edit and save this camera in its original recovery sequence. Action arrangement Save does not replace the Product camera source.");
		return;
	}

	if (found->id.starts_with("character.camera.preview."))
	{
		ImGui::TextWrapped(
			"This saved arrangement has no exact original camera link. Reopen the Product action to edit its canonical camera; these arrangement keys remain separate.");
	}

	ImGui::PushID("CameraRowEditor");

	// UI는 scalar 사본을 읽고 첫 변경에서만 전체 camera 후보를 만든다. 읽기 프레임에는
	// 모든 key/string을 복사하지 않으며, 실패한 Sort/Validate는 원래 rows를 보존한다.
	optional<CAMERA_ROW> edited;

	bool changed = false;
	int start = static_cast<int>(found->startMs), duration = static_cast<int>(found->cue.iDurationMs);
	ImGui::SetNextItemWidth(150.f);
	changed |= ImGui::DragInt("Camera start", &start, 10.f, 0, MAX_SEQUENCE_MS - duration, "%d ms");
	ImGui::SameLine();
	ImGui::SetNextItemWidth(150.f);
	changed |= ImGui::DragInt("Camera duration", &duration, 10.f, 1, MAX_SEQUENCE_MS - start, "%d ms");

	if (changed)
	{
		auto& draft = Edit_CameraRow(*found, edited);
		draft.startMs = static_cast<uint32_t>((std::clamp)(start, 0, int(MAX_SEQUENCE_MS - 1u)));
		draft.cue.iDurationMs = static_cast<uint32_t>((std::clamp)(duration, 1, int(MAX_SEQUENCE_MS - draft.startMs)));
	}

	int space = found->modelRelative ? 1 : 0;

	if (ImGui::Combo("Camera space", &space, "World\0Model root\0"))
	{
		Edit_CameraRow(*found, edited).modelRelative = space == 1;
		changed = true;
	}

	int axis = found->horizontalFov ? 1 : 0;

	if (ImGui::Combo("Camera FOV axis", &axis, "Vertical\0Horizontal\0"))
	{
		float aspect = 0.f;
		auto converted = found->cue.Keyframes;

		bool valid = Camera_CurrentAspect(aspect);

		if (valid)
		{
			for (auto& key : converted)
			{
				if (!Camera_ConvertFov(key.fFovYDegrees, aspect, axis == 1))
				{
					valid = false;
					break;
				}
			}
		}

		if (valid)
		{
			auto& draft = Edit_CameraRow(*found, edited);
			draft.cue.Keyframes = std::move(converted);
			draft.horizontalFov = axis == 1;
			changed = true;
		}
		else
		{
			m_Status = "The current projection cannot convert every camera key to that FOV axis.";
		}
	}

	int interpolation = static_cast<int>(found->cue.eInterpolation), easing = static_cast<int>(found->cue.eEasing);

	if (ImGui::Combo("Camera curve", &interpolation, "Linear\0Catmull-Rom\0"))
	{
		Edit_CameraRow(*found, edited).cue.eInterpolation =
			static_cast<VALTAN_CINEMATIC_CAMERA_INTERPOLATION>(interpolation);
		changed = true;
	}

	ImGui::SameLine();

	if (ImGui::Combo("Camera easing", &easing, "Linear\0Smoothstep\0Hold\0"))
	{
		Edit_CameraRow(*found, edited).cue.eEasing = static_cast<VALTAN_CINEMATIC_CAMERA_EASING>(easing);
		changed = true;
	}

	if (ImGui::Button("Capture key at cursor"))
	{
		const auto& current = edited ? *edited : *found;
		const auto age =
			ClockMs() > current.startMs ? (std::min)(ClockMs() - current.startMs, current.cue.iDurationMs) : 0u;

		changed |= Capture_CameraKey(Edit_CameraRow(*found, edited), age);
	}

	ImGui::SameLine();

	if (ImGui::Button("Remove camera row"))
	{
		TIMELINE_EDIT edit(*this);
		rows.erase(found);
		m_SelectedCamera.clear();
		m_Dirty = true;

		if (m_Active && !Sample())
		{
			Stop();
		}

		ImGui::PopID();
		return;
	}

	ImGui::TextWrapped("%s", found->source.c_str());

	if (ImGui::BeginChild("CameraKeys", {0.f, 155.f}, ImGuiChildFlags_Borders))
	{
		// key widget은 고정 한 줄이다. 입력 중에는 기존 전체 제출을 유지해 화면 밖으로
		// 이동한 active drag와 release의 상태 갱신을 생략하지 않는다.
		const size_t keyCount = (edited ? *edited : *found).cue.Keyframes.size();
		const bool inputActive = ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
								 ImGui::IsMouseReleased(ImGuiMouseButton_Left) ||
								 ImGui::GetDragDropPayload() != nullptr;

		if (inputActive)
		{
			for (size_t keyIndex = 0; keyIndex < keyCount; ++keyIndex)
			{
				changed |= Render_CameraKey(*found, edited, keyIndex);
			}
		}
		else
		{
			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int>(keyCount), ImGui::GetFrameHeightWithSpacing());

			while (clipper.Step())
			{
				for (int keyIndex = clipper.DisplayStart; keyIndex < clipper.DisplayEnd; ++keyIndex)
				{
					changed |= Render_CameraKey(*found, edited, static_cast<size_t>(keyIndex));
				}
			}
		}
	}

	ImGui::EndChild();

	if (changed)
	{
		auto& draft = *edited;

		if (!Sort_CameraKeys(draft))
		{
			ImGui::PopID();
			return;
		}

		draft.source = "PROJECT_TUNED";

		auto staged = rows;
		staged[static_cast<size_t>(found - rows.begin())] = draft;

		if (Validate_CameraRows(staged))
		{
			if (!m_Transient)
			{
				Begin_TimelineEdit();
			}

			rows = std::move(staged);
			m_Dirty = true;

			if (m_Active && !Sample())
			{
				Stop();
			}
		}
	}

	ImGui::PopID();
}

void CEffectAuthoringSequencer::Render_RecoveryCameraTool()
{
	if (!m_RecoveryCameraOpen || !m_RecoveryCameraDraft)
	{
		return;
	}

	ImGui::SetNextWindowSize({820.f, 720.f}, ImGuiCond_FirstUseEver);
	ImGui::PushID(this);

	if (ImGui::Begin("Sequence Camera Tool##Recovery", &m_RecoveryCameraOpen))
	{
		ImGui::TextWrapped("%s", m_RecoveryCameraSession.EffectId().c_str());

		// 판단 1. ‘Save camera source’에 선택 입력이 들어온 프레임에만 Save_CameraDraft을 호출한다.
		if (ImGui::Button("Save camera source"))
		{
			(void)Save_CameraDraft();
		}

		ImGui::SameLine();

		if (ImGui::Button("Publish saved cameras"))
		{
			if (m_RecoveryCameraSession.Is_Dirty())
			{
				m_RecoveryCameraStatus = "Save the camera source before Publish. Unsaved keys were preserved.";
			}
			else if (
				CEffectPresentationService::Reload_ProductCamera(
					m_RecoveryCameraSession.EffectId(),
					m_RecoveryCameraStatus))
			{
				m_RecoveryCameraPending = false;
			}
		}

		ImGui::SameLine();
		ImGui::TextDisabled(
			"%s",
			m_RecoveryCameraSession.Is_Dirty() ? "Unsaved"
			: m_RecoveryCameraPending          ? "Saved; Publish pending"
											   : "Saved");
		ImGui::TextWrapped(
			"Save keeps canonical camera keys. Publish updates Client camera playback; Server skill timing remains with the existing action owner.");

		if (ImGui::BeginCombo("Cut", m_RecoveryCameraDraft->label.c_str()))
		{
			// 현재 초안을 적용하면 목록이 교체되므로 먼저 사본을 만들어 순회한다.
			const auto rows = m_RecoveryCameraSession.Rows();

			for (const auto& row : rows)
			{
				if (ImGui::Selectable((row.label + "###" + row.id).c_str(), row.id == m_RecoveryCameraDraft->id))
				{
					if (Apply_CameraDraft())
					{
						m_RecoveryCameraDraft = row;
						m_RecoveryCameraEditor = {};
					}
				}
			}

			ImGui::EndCombo();
		}

		const auto& previews = !m_CameraResourcePreviewRows.empty()
								   ? m_CameraResourcePreviewRows
								   : (m_Transient ? m_TransientCameraRows : m_CameraRows);
		const auto previewClock =
			!m_CameraResourcePreviewRows.empty() ? static_cast<uint32_t>(m_CameraResourceClockMs) : ClockMs();

		auto preview = previews.begin();

		for (; preview != previews.end(); ++preview)
		{
			if (preview->sourceEffectId == m_RecoveryCameraSession.EffectId() &&
				preview->sourceCameraId == m_RecoveryCameraDraft->id)
			{
				break;
			}
		}

		uint32_t localMs = 0u;

		if (preview != previews.end() && previewClock >= preview->startMs)
		{
			const auto sourceMs = preview->sourceClockAtStartMs +
								  static_cast<uint32_t>((previewClock - preview->startMs) * preview->sourcePlayRate);

			if (sourceMs >= m_RecoveryCameraDraft->startMs)
			{
				localMs = (std::min)(sourceMs - m_RecoveryCameraDraft->startMs, m_RecoveryCameraDraft->cue.iDurationMs);
			}
		}

		const auto edit = CSequenceCameraEditor::Render(*m_RecoveryCameraDraft, m_RecoveryCameraEditor, localMs, this);

		// Apply가 화면에 투영된 행 벡터를 교체하기 전에 탐색 위치를 계산한다.
		optional<uint32_t> seek;

		if (edit.seekLocalMs && preview != previews.end())
		{
			const auto sourceMs = m_RecoveryCameraDraft->startMs + *edit.seekLocalMs;

			if (sourceMs >= preview->sourceClockAtStartMs)
			{
				const auto target =
					preview->startMs +
					static_cast<uint32_t>((sourceMs - preview->sourceClockAtStartMs) / preview->sourcePlayRate);

				if (target <= preview->startMs + preview->cue.iDurationMs)
				{
					seek = !m_CameraResourcePreviewRows.empty() ? (std::min)(target, preview->cue.iDurationMs - 1u)
																: (std::min)(target, DurationMs());
				}
			}

			if (!seek)
			{
				m_RecoveryCameraStatus =
					"This key is outside the selected Action clip window; its canonical value remains editable.";
			}
		}

		if (edit.changed)
		{
			m_RecoveryCameraPending = true;
			(void)Apply_CameraDraft();
		}

		if (seek)
		{
			Pause(true);

			if (!m_CameraResourcePreviewRows.empty())
			{
				m_CameraResourceClockMs = *seek;

				if (!Sample())
				{
					Stop();
				}
			}
			else
			{
				(void)Seek(*seek);
			}
		}

		ImGui::TextWrapped("%s", m_RecoveryCameraStatus.c_str());
	}

	ImGui::End();
	ImGui::PopID();
}

// row.sourceEffectId가 비어 있는 경우 false를 반환한다. true 값을 m_RecoveryCameraOpen에 기록한다. m_RecoveryCameraSession에 Open를 호출해 화면이나 편집 세션을 연다. 입력에는 row.sourceEffectId, m_RecoveryCameraStatus를 사용한다.
bool CEffectAuthoringSequencer::Open_RecoveryCameraTool(const CAMERA_ROW& row)
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (row.sourceEffectId.empty())
	{
		m_Status = "The selected row has no canonical recovery camera owner.";
		return false;
	}

	if (m_RecoveryCameraSession.EffectId() != row.sourceEffectId)
	{
		if (m_RecoveryCameraDraft && m_RecoveryCameraSession.Is_Dirty())
		{
			m_Status = "Save the current Sequence Camera Tool draft before opening another source.";
			return false;
		}

		if (!m_RecoveryCameraSession.Open(row.sourceEffectId, m_RecoveryCameraStatus))
		{
			m_Status = m_RecoveryCameraStatus;
			return false;
		}

		m_RecoveryCameraDraft.reset();
		m_RecoveryCameraPending = false;
	}

	if (!m_RecoveryCameraDraft || m_RecoveryCameraDraft->id != row.sourceCameraId)
	{
		if (m_RecoveryCameraDraft && !m_RecoveryCameraSession.Apply(*m_RecoveryCameraDraft, m_RecoveryCameraStatus))
		{
			return false;
		}

		const auto& cameras = m_RecoveryCameraSession.Rows();
		const auto camera = Find_TimelineRow(cameras, row.sourceCameraId);

		// 판단 2. cameras의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (camera == cameras.end())
		{
			m_Status = "Original camera cut is no longer present.";
			return false;
		}

		m_RecoveryCameraDraft = *camera;
		m_RecoveryCameraEditor = {};
	}

	m_RecoveryCameraOpen = true;

	return true;
}

// saved의 내용을 m_CameraRows로 이동해 보관한다.
bool CEffectAuthoringSequencer::Refresh_RecoveryCameraDraft()
{
	auto saved = m_CameraRows, transient = m_TransientCameraRows, testRows = m_CameraResourcePreviewRows;

	if (!Project_CameraRows(saved, false) || !Project_CameraRows(transient, true) ||
		!Project_CameraRows(testRows, false))
	{
		return false;
	}

	m_CameraRows = std::move(saved);
	m_TransientCameraRows = std::move(transient);
	m_CameraResourcePreviewRows = std::move(testRows);

	if (m_Active && !Sample())
	{
		return false;
	}

	return true;
}

// 임시 시퀀스 편집 여부에 맞는 카메라 행 목록을 선택한 뒤 실제 레이아웃 행 수만큼 화면 공간을 배정한다.
void CEffectAuthoringSequencer::Draw_CameraRows(const float labels, const float rowHeight, const float width)
{
	auto& rows = m_Transient ? m_TransientCameraRows : m_CameraRows;
	vector<CompositionTimeline::DISPLAY_INTERVAL> intervals;

	// 판단 1. intervals에 넣을 값은 rows의 각 항목에서 가져온다.
	for (const auto& row : rows)
	{
		intervals.push_back({row.id, double(row.startMs), double(row.cue.iDurationMs), 0., {}});
	}

	const auto layout =
		CompositionTimeline::AllocateDisplayRows(std::move(intervals), 8. * 1000. / (std::max)(m_Zoom, .001f));
	const auto origin = ImGui::GetCursorScreenPos();

	for (size_t lane = 0; lane < layout.rowCount; ++lane)
	{
		ImGui::GetWindowDrawList()->AddText(
			{origin.x + 5.f, origin.y + lane * rowHeight + 4.f},
			IM_COL32(180, 170, 210, 255),
			"Camera");
	}

	for (auto& row : rows)
	{
		ImGui::PushID(row.id.c_str());

		const float top = origin.y + layout.occurrenceRows.at(row.id) * rowHeight;
		const float left = origin.x + labels + row.startMs * m_Zoom * .001f;
		const float right =
			(std::max)(left + 8.f, origin.x + labels + (row.startMs + row.cue.iDurationMs) * m_Zoom * .001f);

		CompositionTimeline::DrawBox(
			ImGui::GetWindowDrawList(),
			{left, top},
			{right, top + rowHeight - 3.f},
			row.muted ? IM_COL32(73, 75, 81, 200) : IM_COL32(115, 80, 185, 230),
			m_SelectedCamera == row.id,
			row.label.c_str(),
			false,
			false);
		ImGui::SetCursorScreenPos({left, top});
		ImGui::InvisibleButton("Camera cut", {right - left, rowHeight - 3.f});

		if (ImGui::IsItemActivated())
		{
			Select_TimelineRow(TRACK_KIND::CAMERA, row.id);
			m_Interaction = true;
		}

		if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
		{
			(void)Open_RecoveryCameraTool(row);
		}

		if (ImGui::BeginPopupContextItem("Camera menu"))
		{
			// 판단 2. ‘Open Sequence Camera Tool’에 선택 입력이 들어온 프레임에만 Open_RecoveryCameraTool을 호출한다.
			if (ImGui::MenuItem("Open Sequence Camera Tool"))
			{
				(void)Open_RecoveryCameraTool(row);
			}

			if (row.sourceEffectId.empty() && ImGui::MenuItem(row.muted ? "Unmute" : "Mute"))
			{
				auto staged = rows;
				staged[static_cast<size_t>(&row - rows.data())].muted = !row.muted;

				if (Validate_CameraRows(staged))
				{
					TIMELINE_EDIT edit(*this);
					row.muted = !row.muted;
					m_Dirty = true;
				}
			}

			ImGui::EndPopup();
		}

		ImGui::PopID();
	}

	ImGui::SetCursorScreenPos({origin.x, origin.y + layout.rowCount * rowHeight});
	ImGui::Dummy({width, 1.f});
}

bool CEffectAuthoringSequencer::Apply_CameraDraft()
{
	if (!m_RecoveryCameraSession.Apply(*m_RecoveryCameraDraft, m_RecoveryCameraStatus))
	{
		return false;
	}

	if (!Refresh_RecoveryCameraDraft())
	{
		m_RecoveryCameraStatus = "Camera draft is valid; current preview could not refresh: " + m_RecoveryCameraStatus;
	}

	return true;
}

bool CEffectAuthoringSequencer::Save_CameraDraft()
{
	if (!Apply_CameraDraft() || !m_RecoveryCameraSession.Save(m_RecoveryCameraStatus))
	{
		return false;
	}

	const auto& rows = m_RecoveryCameraSession.Rows();
	const auto selected = Find_TimelineRow(rows, m_RecoveryCameraDraft->id);

	if (selected != rows.end())
	{
		m_RecoveryCameraDraft = *selected;
	}

	m_RecoveryCameraPending = true;

	const auto savedStatus = m_RecoveryCameraStatus;

	// 판단 1. 디스크 저장이 끝난 후 편집 초안을 새 저장 상태와 다시 맞춘다. 선택했던 카메라 행과 갱신된 편집 상태를 분리해 처리한다.
	if (!Refresh_RecoveryCameraDraft())
	{
		m_RecoveryCameraStatus = savedStatus + " Preview refresh: " + m_RecoveryCameraStatus;
	}

	return true;
}

bool CEffectAuthoringSequencer::Capture_FreeCamera(VALTAN_CINEMATIC_CAMERA_POSE& pose, string& status)
{
	const auto camera = std::dynamic_pointer_cast<CCamera_Free>(m_Camera.lock());

	if (!camera || camera->Is_FollowRequested() || camera->Is_PresentationOverrideActive())
	{
		status = "Switch to Free camera (F6) before capturing a key.";
		return false;
	}

	VALTAN_CINEMATIC_CAMERA_POSE captured;

	if (!CCameraTool::Capture_ViewPose(captured))
	{
		status = "The current free camera pose is invalid; the camera key was preserved.";
		return false;
	}

	if (m_RecoveryCameraDraft->modelRelative)
	{
		if (!m_ModelRoot || !m_Panel || !m_Panel->Is_PreviewActive())
		{
			status = "Keep the preview model active in Model root mode before capturing a key.";
			return false;
		}

		float4x4_t root;

		// 판단 1. Camera_ToModelPose도 root를 사용하므로 먼저 Resolve_Root의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Resolve_Root(root))
		{
			status = m_Status;
			return false;
		}

		if (!Camera_ToModelPose(root, captured, status))
		{
			return false;
		}
	}

	pose = captured;
	status.clear();

	return true;
}

bool CEffectAuthoringSequencer::Project_CameraRows(vector<CAMERA_ROW>& rows, const bool directPreview)
{
	for (auto& row : rows)
	{
		// 판단 1. 이번 순회의 ID 기준은 m_RecoveryCameraSession이다. row.sourceEffectId 값이 다르면 이 항목을 건너뛴다.
		if (row.sourceEffectId != m_RecoveryCameraSession.EffectId())
		{
			continue;
		}

		const auto& canonical = m_RecoveryCameraSession.Rows();
		const auto original = Find_TimelineRow(canonical, row.sourceCameraId);

		// 판단 2. canonical의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (original == canonical.end())
		{
			m_RecoveryCameraStatus = "Projected camera source disappeared.";
			return false;
		}

		if (directPreview && row.id == row.sourceCameraId)
		{
			const auto effect = row.sourceEffectId;
			row = *original;
			row.sourceEffectId = effect;
			row.sourceCameraId = row.id;
			row.sourceClockAtStartMs = row.startMs;
			continue;
		}

		// 판단 3. row.sourcePlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (row.sourceClockAtStartMs < original->startMs || !std::isfinite(row.sourcePlayRate) ||
			row.sourcePlayRate <= 0.f)
		{
			return false;
		}

		const auto begin = row.sourceClockAtStartMs - original->startMs;
		const auto end =
			(std::min)(original->cue.iDurationMs,
					   begin + static_cast<uint32_t>(std::llround(row.cue.iDurationMs * row.sourcePlayRate)));
		auto sample = *original;
		sample.modelRelative = false;
		sample.horizontalFov = false;
		sample.startMs = 0u;
		sample.muted = false;
		++sample.cue.iDurationMs;
		set<uint32_t> times{begin, end};

		for (const auto& key : original->cue.Keyframes)
		{
			if (key.iTimeMs > begin && key.iTimeMs < end)
			{
				times.insert(key.iTimeMs);
			}
		}

		row.cue.Keyframes.clear();
		row.upVectors.clear();
		row.cue.eInterpolation = original->cue.eInterpolation;
		row.cue.eEasing = original->cue.eEasing;
		row.horizontalFov = original->horizontalFov;
		row.modelRelative = original->modelRelative;
		row.source = original->source;
		float4x4_t identity;

		XMStoreFloat4x4(&identity, XMMatrixIdentity());

		// 판단 4. times에서 key에 대응하는 항목을 찾기 위해 time를 하나씩 대조한다.
		for (const auto time : times)
		{
			VALTAN_CINEMATIC_CAMERA_POSE pose;
			float3_t up;

			if (!CEffectRecoveryCamera::Sample(sample, time, identity, 1.f, pose, up, m_RecoveryCameraStatus))
			{
				return false;
			}

			VALTAN_CINEMATIC_CAMERA_KEYFRAME key;
			key.iTimeMs =
				time == end ? row.cue.iDurationMs : static_cast<uint32_t>((time - begin) / row.sourcePlayRate);
			key.strSceneId = row.id + ".key." + std::to_string(key.iTimeMs);
			key.vEye = pose.vEye;
			key.vLookAt = pose.vLookAt;
			key.fFovYDegrees = pose.fFovYDegrees;

			const auto exact =
				std::ranges::find(original->cue.Keyframes, time, &VALTAN_CINEMATIC_CAMERA_KEYFRAME::iTimeMs);

			key.cutBefore = exact != original->cue.Keyframes.end() && exact->cutBefore;

			if (!row.cue.Keyframes.empty() && row.cue.Keyframes.back().iTimeMs == key.iTimeMs)
			{
				row.cue.Keyframes.back() = key;
				row.upVectors.back() = up;
			}
			else
			{
				row.cue.Keyframes.push_back(std::move(key));
				row.upVectors.push_back(up);
			}
		}
	}

	return CEffectRecoveryCamera::Validate(rows, m_RecoveryCameraStatus);
}

NS_END
