#include "Effect_Presentation_Internal.h"

// 카메라를 점유한 효과만 해당 프레임의 시점을 바꾸고 해제할 수 있다.

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// 대표 호출 위치 · Remove_At
// m_CameraEffect, m_CameraCharacter의 참조를 해제한다.
void CEffectPresentationService::Release_ProductCamera()
{
	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto camera = m_FrameCamera.lock();
		camera && camera->Is_PresentationOverrideOwnedBy(PRODUCT_CAMERA_OWNER))
	{
		camera->End_PresentationOverride(PRODUCT_CAMERA_OWNER);
	}

	m_CameraEffect.reset();
	m_CameraCharacter.reset();
}

// 편집기에서 명시적으로 다시 불러올 때만 카메라 문서를 읽는다.
// 호출 위치 · CEffectPresentationService::Replace_ProductPreparedTarget
// 입력 effectId와 prepared, error를 Stage_ProductCamera에 전달한다.
void CEffectPresentationService::Prepare_ProductCamera(
	const string& effectId, const uint64_t revision, const bool force)
{
	if (!effectId.ends_with(".restore"))
	{
		return;
	}

	auto& entry = m_ProductCameraCache[effectId];

	// 판단 1. 같은 리비전에 준비한 복구 카메라는 강제 요청이 없으면 재사용한다. 파일을 다시 읽어 준비하는 비용과 표시 자료 교체는 변경된 버전이나 명시적 갱신에만 발생한다.
	if (!force && entry.revision == revision)
	{
		return;
	}

	entry.revision = revision;
	shared_ptr<const PRODUCT_CAMERA_PREPARED> prepared;
	string error;

	if (!Stage_ProductCamera(effectId, prepared, error))
	{
		OutputDebugStringA(("[Client][EffectCamera] " + effectId + ": " + error + "\n").c_str());
		return;
	}

	entry.value = std::move(prepared);
}

// 프레임 카메라가 바뀌면 기존 제품 카메라의 점유를 풀고 새 카메라의 약한 참조와 현재 레벨을 기록한다.
void CEffectPresentationService::Set_FrameCamera(const shared_ptr<CCamera_Free>& camera)
{
	if (m_FrameCamera.lock() != camera)
	{
		Release_ProductCamera();
		m_FrameCamera = camera;
	}

	m_FrameCameraLevel = CGameInstance::Get().Get_CurrentLevelID();
}

// character가 유효해야 character.Is_LocallyControlled의 결과를 돌려준다. 조건이 맞지 않으면 false를 반환한다.
bool_t CEffectPresentationService::Is_CameraPresentationOwner(const CCharacter* character)
{
	// 판단 1. character의 멤버 Get_Transform에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!character)
	{
		return false;
	}

	const auto camera = m_FrameCamera.lock();

	if (camera && m_FrameCameraLevel == CGameInstance::Get().Get_CurrentLevelID())
	{
		return camera->Get_FollowTarget() == character->Get_Transform();
	}

	return character->Is_LocallyControlled();
}

// 호출 위치 · CScenePresentation::Update_World(ClientWorldFrame.cpp)
// 카메라 연출 대상 요소의 가시성을 소유자에 맞추고, 같은 레벨의 추적 카메라가 있으면 활성 이펙트에서 적용할 카메라 연출을 선택한다.
void CEffectPresentationService::Prepare_FrameCamera(const f32_t timeDelta)
{
	// A spectator may switch in the middle of an existing action. Reuse the admitted
	// element masks so its private cut/afterimage appears without restarting the skill.
	for (auto& effect : m_ActiveEffects)
	{
		// 판단 1. effect.pObject의 멤버 Set_SubmissionElementSet에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!effect.pObject || effect.CameraSubjectElementIds.empty())
		{
			continue;
		}

		const auto owner = effect.pOwner.lock();
		const bool visible = Is_CameraPresentationOwner(owner.get());

		if (visible == effect.bCameraSubjectElementsVisible)
		{
			continue;
		}

		string status;

		if (effect.pObject->Set_SubmissionElementSet(
				visible ? effect.CameraSubjectElementIds : effect.OtherPlayerElementIds,
				status))
		{
			effect.bCameraSubjectElementsVisible = visible;
		}
		else
		{
			m_Preparation.strStatus = status;
		}
	}

	const auto camera = m_FrameCamera.lock();

	if (!camera || !camera->Is_FollowEnabled() || m_FrameCameraLevel != CGameInstance::Get().Get_CurrentLevelID())
	{
		Release_ProductCamera();
		return;
	}

	const auto target = camera->Get_FollowTarget();

	// Reverse creation order lets clip2 own the rounded boundary shared with clip1.
	for (auto it = m_ActiveEffects.rbegin(); it != m_ActiveEffects.rend(); ++it)
	{
		const auto& effect = *it;
		const auto owner = effect.pOwner.lock();

		// 판단 2. 이번 순회의 인덱스 기준은 m_FrameCameraLevel이다. effect.iLevelIndex 값이 다르면 이 항목을 건너뛴다.
		if (!owner || owner->Get_Transform() != target || !owner->Is_EffectActionCurrent(effect.iActionStartTick) ||
			effect.bFollowAnchorMissing || effect.bExternallySampled || effect.iLevelIndex != m_FrameCameraLevel ||
			!effect.pObject || effect.pObject->Is_RenderFailureIsolated())
		{
			continue;
		}

		const auto cached = m_ProductCameraCache.find(effect.strEffectAssetId);

		// 판단 3. m_ProductCameraCache의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (cached == m_ProductCameraCache.end() || !cached->second.value)
		{
			continue;
		}

		const auto& definition = *cached->second.value;

		if (!owner->Get_Spec() || !owner->Get_Spec()->pAssetName || definition.asset != owner->Get_Spec()->pAssetName ||
			definition.skillId != static_cast<uint32_t>(owner->Get_PlayingSkillId()))
		{
			continue;
		}

		// Predict exactly the clock consumed by Update below: the first sample does not consume dt twice.
		const float age = effect.bPendingInitialSeek
							  ? effect.fPendingInitialSampleTimeSeconds
							  : effect.fElapsedCueTimeSeconds + (std::max)(0.f, timeDelta) * effect.fPlaybackRate;

		// 판단 4. age가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(age) || age < 0.f || age > 600.f)
		{
			continue;
		}

		const auto clockMs = static_cast<uint32_t>(age * 1000.f);

		for (const auto& row : definition.rows)
		{
			if (row.muted || clockMs < row.startMs || clockMs >= row.startMs + row.cue.iDurationMs)
			{
				continue;
			}

			float4x4_t root;
			VALTAN_CINEMATIC_CAMERA_POSE pose;
			float3_t up;
			string error;

			if (!owner->Try_Get_PresentationRootMatrix(&root) ||
				!CEffectRecoveryCamera::Sample(row, clockMs, root, camera->Get_AspectRatio(), pose, up, error))
			{
				m_Preparation.strStatus = "Product recovery camera sample failed: " + error;
				Release_ProductCamera();
				return;
			}

			if (!camera->Begin_PresentationOverride(
					PRODUCT_CAMERA_OWNER,
					Engine::CCamera::PRESENTATION_PRIORITY::DEFAULT))
			{
				m_CameraEffect.reset();
				m_CameraCharacter.reset();
				return;
			}

			if (!camera->Apply_PresentationPoseWithUp(
					PRODUCT_CAMERA_OWNER,
					pose.vEye,
					pose.vLookAt,
					up,
					pose.fFovYDegrees))
			{
				m_Preparation.strStatus = "Product recovery camera pose was rejected.";
				Release_ProductCamera();
				return;
			}

			m_CameraEffect = effect.pObject;
			m_CameraCharacter = owner;
			return;
		}
	}

	Release_ProductCamera();
}

// 입력 effectAssetId와 candidate, status를 Stage_ProductCamera에 전달한다.
bool_t CEffectPresentationService::Reload_ProductCamera(const string& effectAssetId, string& status)
{
	if (!effectAssetId.ends_with(".restore"))
	{
		status = "Camera Publish requires a recovery Effect identity.";
		return false;
	}

	shared_ptr<const PRODUCT_CAMERA_PREPARED> candidate;

	if (!Stage_ProductCamera(effectAssetId, candidate, status))
	{
		return false;
	}

	// 판단 1. 복구용 이펙트를 다시 읽어도 실제 카메라 후보가 없으면 게시를 거절한다. 준비 중인 값이 비어 있다는 이유로 이미 재생할 수 있던 카메라를 교체하지 않는다.
	if (!candidate)
	{
		status = "The saved recovery Effect has no Product camera.";
		return false;
	}

	m_ProductCameraCache[effectAssetId].value = std::move(candidate);
	status = "Saved cameras applied to Client playback. Server action timing is unchanged.";

	return true;
}

NS_END
