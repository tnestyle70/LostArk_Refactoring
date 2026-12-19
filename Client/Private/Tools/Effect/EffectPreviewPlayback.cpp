// 이펙트·캐릭터 시퀀서의 Play/Seek/Stop과 프레임 샘플링을 소유한다.
// V1 발생 객체와 V2 핸들은 기존 행별 재생기를 통해 제어하고 쿠크 모델은 참조 세대를 확인한다.
#include "EffectAuthoringSequencer.h"
#include "Timeline_Playback.h"
#include "Character.h"
#include "Effect_Object.h"
#include "Level_Development.h"
#include "Model.h"

NS_BEGIN(Client)

// 직접 호출 · CAuthoringPreviewSession::Update_RecoveryCamera(AuthoringPreviewSession.cpp)
void CEffectAuthoringSequencer::Update(const float dt, const bool active)
{
	if (!active)
	{
		Stop();
		return;
	}

	if (!m_Active)
	{
		return;
	}

	// Play·Seek·준비 직후에는 첫 dt를 소비만 하고 커서를 그대로 샘플한다.
	optional<double> deltaMs;

	if (!m_SkipNextPlaybackDelta && !m_Paused && std::isfinite(dt) && dt >= 0.f)
	{
		deltaMs = dt * 1000.0;
	}

	m_SkipNextPlaybackDelta = false;

	const auto source = Read_PlaybackSource();

	// 판단 1. PLAYBACK_SOURCE::TIMELINE 상태에 들어온 경우의 동작은 Update_TimelinePlayback 호출로 처리한다.
	if (source == PLAYBACK_SOURCE::TIMELINE)
	{
		Update_TimelinePlayback(deltaMs);
	}
	else
	{
		Update_ResourcePlayback(source, deltaMs);
	}
}

// 호출 위치 · CEffectAuthoringSequencer::Seek
bool CEffectAuthoringSequencer::Play(const bool paused)
{
	if (!m_Transient && m_AnimationResourcePreviewRows.empty() && m_CameraResourcePreviewRows.empty() &&
		!m_WorldEffectPreview && Has_EffectTimelineSourceError())
	{
		m_Status = m_EditorTimelineSourceError;
		return false;
	}

	if (!m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
	{
		Stop();
	}

	if (m_WorldEffectPreview)
	{
		m_Active = true;
		m_Paused = paused;
		m_SkipNextPlaybackDelta = true;
		return Sample(true);
	}

	if (!m_Transient && m_Effects.empty() && m_CameraRows.empty() && m_Sounds.empty() && m_Colliders.empty() &&
		(!m_UseKouku && (m_CustomAnimation ? m_AnimationRows.empty() : m_SelectedSequence.empty())))
	{
		m_Status = "Select a model animation or append an Effect first.";
		return false;
	}

	if (!Validate_CameraRows(m_Transient ? m_TransientCameraRows : m_CameraRows))
	{
		return false;
	}

	if (!m_TransientAnimationRows.empty())
	{
		if (!Validate_AnimationRows(m_TransientAnimationRows))
		{
			return false;
		}
	}
	else if (!m_KoukuEffectPreview && m_CustomAnimation && !Validate_AnimationRows(m_AnimationRows))
	{
		return false;
	}

	if (!m_Transient)
	{
		if (!Validate_SoundRows(m_Sounds) || !Validate_ColliderRows(m_Colliders))
		{
			return false;
		}

		for (const auto& row : m_Colliders)
		{
			if (!Validate_Anchor(row.anchorSlotId, m_ModelRoot, m_UseKouku))
			{
				return false;
			}
		}
	}

	const bool wasActive = m_Active;

	if (!Begin_Model())
	{
		return false;
	}

	float4x4_t root;

	// 판단 1. Stage_Row도 root를 사용하므로 먼저 Resolve_Root의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve_Root(root) || !Sample_Camera(ClockMs(), root))
	{
		if (!wasActive)
		{
			Stop();
		}

		return false;
	}

	if (m_Transient)
	{
		// Play와 Restart는 이 시퀀서에 표시한 미리보기 전용 행도 함께 제어한다.
		auto staged = *m_Transient;

		Prepare_PlaybackRow(staged, wasActive);

		if (!Stage_Row(staged, root) || !Sample_Row(staged, root))
		{
			Release_Row(staged);

			if (!wasActive)
			{
				Stop();
			}

			m_Status = "Preview preserved: " + m_Status;
			return false;
		}

		Release_Row(*m_Transient);
		m_Transient = std::move(staged);
	}
	else
	{
		auto staged = m_Effects;

		for (auto& row : staged)
		{
			Prepare_PlaybackRow(row, wasActive);
		}

		for (auto& row : staged)
		{
			if (!Stage_Row(row, root) || !Sample_Row(row, root))
			{
				for (auto& rollback : staged)
				{
					Release_Row(rollback);
				}

				if (!wasActive)
				{
					Stop();
				}

				m_Status = "Preview preserved: " + m_Status;
				return false;
			}
		}

		for (auto& row : m_Effects)
		{
			Release_Row(row);
		}

		m_Effects = std::move(staged);
	}

	m_Active = true;
	m_Paused = paused;
	m_SkipNextPlaybackDelta = true;
	m_Interaction = true;

	if (!Sample_Camera(ClockMs(), root))
	{
		Stop();
		return false;
	}

	if (!Sample_Sounds(true))
	{
		Stop();
		return false;
	}

	m_Status = "Playing all tracks on the same cursor.";

	return true;
}

// 직접 호출 · CCharacterActionWorkbench::Prepare_Preview(CharacterActionWorkbench.cpp)
// true 값을 m_Paused에 기록한다. Play에 true를 인자로 전달한다.
bool CEffectAuthoringSequencer::Seek(const uint32_t clockMs)
{
	if (!m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
	{
		Stop();
	}

	m_ClockMs = (std::min)(clockMs, DurationMs());
	m_Paused = true;

	if (!m_Active)
	{
		return Play(true);
	}

	if (!Sample(true))
	{
		Stop();
		return false;
	}

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Update_TimelinePlayback
// paused 값을 m_Paused에 기록한다. m_AnimationResourcePreviewRows에 empty를 전달한다.
void CEffectAuthoringSequencer::Pause(const bool paused)
{
	if (m_Paused && !paused)
	{
		m_SkipNextPlaybackDelta = true;
	}

	m_Paused = paused;

	if (m_Active && m_AnimationResourcePreviewRows.empty() && m_CameraResourcePreviewRows.empty() &&
		!m_WorldEffectPreview && !Sample_Sounds(false))
	{
		Stop();
	}
}

void CEffectAuthoringSequencer::Stop()
{
	if (m_WorldEffectPreview)
	{
#ifdef _DEBUG
		if (CLevel_Development::Get_Active(LEVEL::MAHARAKA) == m_WorldEffectPreview->level)
		{
			m_WorldEffectPreview->player->Stop_All(m_WorldEffectPreview->targets, true);
			m_WorldEffectPreview->level->Set_WaterpangEffectAuthoringActive(false);
		}
#endif
		m_WorldEffectPreview.reset();
	}

	m_PendingWorldEffectPreview.reset();
#ifdef _DEBUG
	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto character = m_WaterGunPreviewCharacter.lock())
	{
		character->Set_WaterGunPreviewForced(m_PreviousWaterGunPreviewForced);
	}
#endif
	m_WaterGunPreviewCharacter.reset();
	m_WaterGunEffectId.clear();
	m_WaterGunClips.clear();
	Stop_Sounds();
	Release_Camera();
	m_TransientCameraRows.clear();
	m_TransientAnimationRows.clear();
	m_CameraResourcePreviewRows.clear();
	m_CameraResourceClockMs = 0.0;

	for (auto& row : m_Effects)
	{
		Release_Row(row);
		// 정지 뒤 Play와 Seek는 기존 !wasActive 준비 경로에서 history를 다시 만든다.
		// runtime을 해제한 행의 소유 참조만 놓아 중지한 본별 deque가 메모리에 남지 않게 한다.
		// 다른 staging 사본의 shared_ptr와 고정된 resource snapshot은 그대로 보존한다.
		row.history.reset();
		row.anchorHistory.reset();
		row.recordedAge = -1.f;
	}

	m_bEffectPreviewSelected = false;

	if (m_Transient)
	{
		Release_Row(*m_Transient);
		m_Transient.reset();
	}

	if (m_KoukuEffectPreview && m_KoukuEffectPreview->model)
	{
		m_KoukuEffectPreview->model->Stop();
	}

	m_KoukuEffectPreview.reset();
	m_PendingKoukuEffectPreview.reset();
	m_Kouku.Stop();
	Release_EffectPreviewModelClock();
	m_ValtanEffectPreview.reset();
	m_Active = false;
	m_Paused = false;
	m_SkipNextPlaybackDelta = false;
	m_AnimationResourcePreviewRows.clear();
	m_AnimationResourceClockMs = 0.0;

	if (m_AnimationResourcePreviewState)
	{
		const auto& previous = *m_AnimationResourcePreviewState;

		// 판단 2. 저장된 Animation/Pattern owner가 없는 경우 새 preview 모델은 계속 선택 상태다.
		// 이때 이전 inventory metadata만 복원하면 panel target과 어긋나므로 현재 선택을 유지한다.
		if (previous.hasModelOwner)
		{
			m_AssetName = previous.assetName;
			m_InventoryGeneration = previous.inventoryGeneration;
		}

		m_DefaultAnchorSlotId = previous.defaultAnchorSlotId;
		m_ModelRoot = previous.modelRoot;
		m_UseKouku = previous.useKouku;
		m_AnimationResourcePreviewState.reset();
	}
}

// Play가 복사한 후보에서만 재생 핸들을 분리한다. 준비 실패 시 현재 재생 중인 행과 과거 본 위치를 보존한다.
void CEffectAuthoringSequencer::Prepare_PlaybackRow(EFFECT_ROW& row, bool wasActive) const
{
	row.v1.reset();
	row.v2 = 0u;
	row.playback.Reset_Sample();
	row.productSpawnPivot.reset();
	row.productSpawnOwner.reset();

	if (!wasActive || m_ClockMs == 0.0 || (!row.previewElementIds.empty() && m_ClockMs == row.previewStartMs))
	{
		row.history.reset();
		row.anchorHistory.reset();
		row.recordedAge = -1.f;
		return;
	}

	if (row.history)
	{
		row.history = std::make_shared<EFFECT_V2_PIVOT_HISTORY>(*row.history);
	}

	if (row.anchorHistory)
	{
		row.anchorHistory = std::make_shared<V1_ANCHOR_HISTORY>(*row.anchorHistory);
	}
}

// 월드에만 배치한 V1/V2 이펙트는 현재 캐릭터의 모델 시계를 사용하지 않는다.
// 모델이 필요한 경우 대상 검증과 쿠크 참조 준비를 마친 뒤에만 이전 편집기의 시계를 반환받는다.
bool CEffectAuthoringSequencer::Begin_Model()
{
	if (m_ValtanEffectPreview)
	{
		const auto model = CAnimationTargetService::Resolve_Model();

		// 판단 1. model의 멤버 Get_CurrentAnimIndex에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!model || CAnimationTargetService::Resolve_AssetName() != "Valtan" ||
			m_ValtanEffectPreview->modelGeneration != CAnimationTargetService::Resolve_TargetGeneration())
		{
			m_Status = "Valtan source preview model was replaced.";
			return false;
		}

		Claim_EffectPreviewModelClock();

		if (m_Model.expired())
		{
			m_Model = model;
			m_ModelGeneration = m_ValtanEffectPreview->modelGeneration;
			m_PreviousClip = model->Get_CurrentAnimIndex();
			m_PreviousLoop = model->Is_AnimLoop();
			m_PreviousPaused = true;
			float duration = 0.f;
			model->Get_AnimationProgress(m_PreviousClip, m_PreviousPosition, duration);
		}

		return Sample_Model(ClockMs());
	}

	if (m_KoukuEffectPreview && !m_KoukuEffectPreview->model)
	{
		return true;
	}

	if (m_KoukuEffectPreview)
	{
		auto& model = *m_KoukuEffectPreview->model;

		if (!model.Is_Active() && !model.Begin(ClockMs() + m_KoukuEffectPreview->modelStartMs, true))
		{
			m_Status = model.Status();
			return false;
		}

		Claim_EffectPreviewModelClock();
		return Sample_Model(ClockMs());
	}

	if (m_UseKouku && m_AnimationResourcePreviewRows.empty())
	{
		const bool alreadyActive = m_Kouku.Is_Active();

		if (!alreadyActive && !m_Kouku.Begin(ClockMs(), true))
		{
			m_Status = m_Kouku.Status();
			return false;
		}

		Claim_EffectPreviewModelClock();
		return !alreadyActive || Sample_Model(ClockMs());
	}

	if (m_AnimationResourcePreviewRows.empty() && m_TransientAnimationRows.empty() && !m_CustomAnimation &&
		m_SelectedSequence.empty())
	{
		return true;
	}

	const auto model = CAnimationTargetService::Resolve_Model();

	if (!model || !m_Panel || !m_Panel->Is_PreviewActive() ||
		m_InventoryGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
		m_AssetName != CAnimationTargetService::Resolve_AssetName())
	{
		m_Status = "Model target changed. Reload its saved animation bindings.";
		return false;
	}

	Claim_EffectPreviewModelClock();

	if (m_Model.expired())
	{
		m_Model = model;
		m_ModelGeneration = m_InventoryGeneration;
		m_PreviousClip = model->Get_CurrentAnimIndex();
		m_PreviousPaused = model->Is_AnimPaused();
		m_PreviousLoop = model->Is_AnimLoop();
		float duration = 0.f;
		model->Get_AnimationProgress(m_PreviousClip, m_PreviousPosition, duration);
	}

	const auto* sequence = Selected_Sequence();
	const auto skillId = !m_AnimationResourcePreviewRows.empty()
							 ? 0u
							 : (m_CustomAnimation ? m_CharacterActionSkillId : (sequence ? sequence->skillId : 0u));

	if (!Apply_CharacterPreviewStance(skillId))
	{
		return false;
	}

	return Sample_Model(
		m_AnimationResourcePreviewRows.empty() ? ClockMs() : static_cast<uint32_t>(m_AnimationResourceClockMs));
}

void CEffectAuthoringSequencer::Claim_EffectPreviewModelClock()
{
	if (s_pModelClockOwner == this)
	{
		return;
	}

	if (s_pModelClockOwner)
	{
		s_pModelClockOwner->Stop();
	}

	s_pModelClockOwner = this;
}

// 같은 재생기가 모델 기반 occurrence에서 월드 이펙트로 전환해도 원래 포즈는 여기서 한 번만 되돌린다.
void CEffectAuthoringSequencer::Release_EffectPreviewModelClock()
{
	if (s_pModelClockOwner != this)
	{
		return;
	}

	Restore_CharacterPreviewStance();

	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto model = m_Model.lock(); model && model == CAnimationTargetService::Resolve_Model() &&
										   m_ModelGeneration == CAnimationTargetService::Resolve_TargetGeneration())
	{
		model->Set_Animation(m_PreviousClip, m_PreviousLoop);
		model->Skip_Blend();
		model->Set_AnimTrackPosition(m_PreviousClip, m_PreviousPosition);
		model->Play_Animation(0.f);
		model->Set_AnimPaused(m_PreviousPaused);
	}

	m_Model.reset();
	m_ModelGeneration = 0u;
	s_pModelClockOwner = nullptr;
}

// 카메라와 이펙트가 본을 조회하기 전에 편집 중인 모델을 같은 시각에 맞춘다.
// 쿠크 전용 참조 모델은 자체 배치와 시계가 있으므로 일반 클립 선택에 섞지 않는다.
bool CEffectAuthoringSequencer::Sample_Model(const uint32_t clockMs)
{
	if (m_KoukuEffectPreview)
	{
		// 판단 1. m_KoukuEffectPreview->model의 멤버 Sample에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!m_KoukuEffectPreview->model)
		{
			return true;
		}

		if (!m_KoukuEffectPreview->model->Sample(clockMs + m_KoukuEffectPreview->modelStartMs, true) ||
			!m_KoukuEffectPreview->model->Place_Root(m_KoukuEffectPreview->playerRoot))
		{
			m_Status = "Kouku source animation preview owner changed.";
			return false;
		}

		return true;
	}

	// 판단 2. m_ValtanEffectPreview의 멤버 clips에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ValtanEffectPreview && m_UseKouku && m_AnimationResourcePreviewRows.empty())
	{
		const EFFECT_ROW* effect = nullptr;

		for (const auto& row : m_Effects)
		{
			if (row.key.strStableId == m_SourceModelEffectId)
			{
				effect = &row;
				break;
			}
		}

		const auto localMs =
			effect ? static_cast<uint32_t>(CTimeline_Playback::Local_Milliseconds(clockMs, effect->startMs)) : clockMs;

		if (!m_Kouku.Is_Active() || !m_Kouku.Sample(localMs, true))
		{
			m_Status = "Kouku model preview owner changed.";
			return false;
		}

		if (effect)
		{
			float4x4_t root;

			if (!Resolve_RowPivot(*effect, m_WorldRoot, root) || !m_Kouku.Place_Root(root))
			{
				m_Status = "The source model could not use its Effect group placement.";
				return false;
			}
		}

		return true;
	}

	// 단독 리소스, 발탄 참조, 복구용 임시 클립, 직접 편집, 선택 시퀀스 순으로 한 트랙만 사용한다.
	const bool recoveryAnimation = !m_TransientAnimationRows.empty();
	span<const CLIP> clips;

	if (!m_AnimationResourcePreviewRows.empty())
	{
		clips = m_AnimationResourcePreviewRows;
	}
	else if (m_ValtanEffectPreview)
	{
		clips = m_ValtanEffectPreview->clips;
	}
	else if (recoveryAnimation)
	{
		clips = m_TransientAnimationRows;
	}
	else if (m_CustomAnimation)
	{
		clips = m_AnimationRows;
	}
	else
	{
		const auto* sequence = Selected_Sequence();

		if (!sequence || m_SelectedSequence.empty())
		{
			return true;
		}

		clips = sequence->clips;
	}

	const auto model = m_Model.lock();

	if (!model || model != CAnimationTargetService::Resolve_Model() ||
		m_ModelGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		m_Status = "Preview model target was replaced.";
		return false;
	}

	const CLIP* selected = CAnimation_Playback::Find_PoseClip(clips, clockMs, m_CustomAnimation);

	if (!selected)
	{
		// 판단 3. 빈 트랙에서 다른 애니메이션의 마지막 본 위치를 그대로 쓰지 않도록 원래 자세로 복원한다.
		if (m_CustomAnimation || recoveryAnimation)
		{
			model->Set_Animation(m_PreviousClip, m_PreviousLoop);
			model->Skip_Blend();

			if (!model->Set_AnimTrackPosition(m_PreviousClip, m_PreviousPosition))
			{
				return false;
			}

			model->Play_Animation(0.f);
			m_Panel->Synchronize_PreviewWeapon();
		}

		model->Set_AnimPaused(true);
		return true;
	}

	if (!CAnimation_Playback::Sample_Clip(model, *selected, clockMs, m_Status))
	{
		return false;
	}

	m_Panel->Synchronize_PreviewWeapon();

	return true;
}

// m_CameraResourcePreviewRows가 비어 있지 않은 경우 PLAYBACK_SOURCE::CAMERA_RESOURCE를 반환한다.
CEffectAuthoringSequencer::PLAYBACK_SOURCE CEffectAuthoringSequencer::Read_PlaybackSource() const
{
	if (!m_CameraResourcePreviewRows.empty())
	{
		return PLAYBACK_SOURCE::CAMERA_RESOURCE;
	}

	if (!m_AnimationResourcePreviewRows.empty())
	{
		return PLAYBACK_SOURCE::ANIMATION_RESOURCE;
	}

	return PLAYBACK_SOURCE::TIMELINE;
}

// 호출 위치 · CEffectAuthoringSequencer::Sample
// Sample_Model의 처리 결과를 호출자가 받는 반환값으로 전달한다.
bool CEffectAuthoringSequencer::Sample_Resource(const PLAYBACK_SOURCE source)
{
	if (source == PLAYBACK_SOURCE::CAMERA_RESOURCE)
	{
		return Sample_Camera(
			static_cast<uint32_t>(m_CameraResourceClockMs),
			m_CameraResourceRoot,
			&m_CameraResourcePreviewRows);
	}

	return Sample_Model(static_cast<uint32_t>(m_AnimationResourceClockMs));
}

// 선택 리소스의 독립 커서는 저작 타임라인을 건드리지 않는다. 종료 시 Stop이 편집 대상과 커서를 돌려준다.
// 호출 위치 · CEffectAuthoringSequencer::Update
void CEffectAuthoringSequencer::Update_ResourcePlayback(const PLAYBACK_SOURCE source, const optional<double> deltaMs)
{
	const bool camera = source == PLAYBACK_SOURCE::CAMERA_RESOURCE;
	double& clockMs = camera ? m_CameraResourceClockMs : m_AnimationResourceClockMs;
	const double duration = camera ? m_CameraResourcePreviewRows.front().cue.iDurationMs
								   : m_AnimationResourcePreviewRows.front().durationMs;

	if (deltaMs)
	{
		clockMs = (std::min)(duration, clockMs + *deltaMs);
	}

	if (!Sample_Resource(source))
	{
		Stop();
		return;
	}

	if (!m_Paused && clockMs >= duration)
	{
		Stop();
		m_Status = camera ? "Camera preview finished. Append adds the selected cut to the timeline."
						  : "Animation preview finished. Append adds the selected resource to the timeline.";
	}
}

// 호출 위치 · CEffectAuthoringSequencer::Update
void CEffectAuthoringSequencer::Update_TimelinePlayback(const optional<double> deltaMs)
{
	// 같은 프레임의 커서 제한과 종료 판정은 같은 트랙 끝을 사용한다. 정지 자세는 길이를 조회할 필요가 없다.
	const double endMs = m_Paused ? 0.0 : DurationMs();

	if (deltaMs)
	{
		m_ClockMs = (std::min)(endMs, m_ClockMs + *deltaMs);
	}

	if (!Sample())
	{
		Stop();
		return;
	}

	if (m_Paused || !(m_ClockMs >= endMs))
	{
		return;
	}

	if (!(Uses_TransientLoop() ? m_Transient->previewLoop : m_Loop))
	{
		Pause(true);
		return;
	}

	const bool elementPreview = Is_ElementPreview();

	Stop_Sounds();
	m_ClockMs = elementPreview ? m_Transient->previewStartMs : 0u;

	// 판단 1. 월드 표식과 반복 정책이 있는 쿠크 occurrence는 준비된 표현을 다시 샘플한다.
	// 일반 시퀀스는 기존 Play 경로를 통해 다음 반복의 자원을 준비한다.
	if ((m_KoukuEffectPreview && m_KoukuEffectPreview->loopPolicy.has_value()) || m_WorldEffectPreview)
	{
		if (!Sample(true))
		{
			Stop();
		}
	}
	else if (!Play())
	{
		Stop();
	}
}

// 호출 위치 · CEffectAuthoringSequencer::Play
// forceSeekSounds를 Sample_Sounds에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CEffectAuthoringSequencer::Sample(const bool forceSeekSounds)
{
	const auto source = Read_PlaybackSource();

	if (source != PLAYBACK_SOURCE::TIMELINE)
	{
		return Sample_Resource(source);
	}

	if (m_WorldEffectPreview)
	{
		auto& preview = *m_WorldEffectPreview;

		if (CLevel_Development::Get_Active(LEVEL::MAHARAKA) != preview.level)
		{
			m_Status = "Maharaka World preview ended because its Level changed.";
			return false;
		}

		if (!preview.player->Seek_InstanceToMs(
				preview.instanceId,
				static_cast<float>(m_ClockMs),
				preview.targets,
				forceSeekSounds))
		{
			m_Status = preview.player->Get_Status();
			return false;
		}

		return true;
	}

	if (!Sample_Model(ClockMs()))
	{
		return false;
	}

	float4x4_t root;

	// 판단 1. Sample_Row도 root를 사용하므로 먼저 Resolve_Root의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve_Root(root))
	{
		return false;
	}

	if (!Sample_Camera(ClockMs(), root))
	{
		return false;
	}

	if (m_Transient)
	{
		if (!Sample_Row(*m_Transient, root))
		{
			return false;
		}
	}
	else
	{
		for (auto& row : m_Effects)
		{
			if (!Sample_Row(row, root))
			{
				return false;
			}
		}
	}

	return Sample_Sounds(forceSeekSounds);
}

NS_END
