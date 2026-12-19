#include "Valtan_Internal.h"

NS_BEGIN(Client)

using namespace ValtanDetail;

// 넓은 시간 간격도 마지막 256회만 조사한다. 첫 표본에서는 아직 살아 있는 발생만 복원한다.
static bool Is_ValtanCueTimeValid(const f32_t fValue)
{
	return isfinite(fValue) && fValue >= 0.f;
}

static void Append_ValtanLiveCue(
	const VALTAN_PATTERN_EFFECT_OCCURRENCE_SCAN_DESC& Desc,
	vector<VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE>& OutSamples,
	uint64_t iEpoch,
	double fOccurrenceWallSeconds)
{
	const double Current = Desc.fCurrentActionAgeSeconds;
	const double PlaybackRate = Desc.fPlaybackRate;
	const f32_t fInitialSampleSeconds =
		static_cast<f32_t>((max)(0.0, (Current - fOccurrenceWallSeconds) * PlaybackRate));

	if (!isfinite(fInitialSampleSeconds) || fInitialSampleSeconds >= Desc.fLiveSourceDurationSeconds)
	{
		return;
	}

	OutSamples.push_back({iEpoch, static_cast<f32_t>(fOccurrenceWallSeconds), fInitialSampleSeconds});
}

// 직전 스냅샷 이후 경과한 발생 구간을 재생 시각으로 바꾼다.
bool_t Resolve_ValtanPatternEffectOccurrenceScan(
	const VALTAN_PATTERN_EFFECT_OCCURRENCE_SCAN_DESC& Desc, vector<VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE>& OutSamples)
{
	OutSamples.clear();
	constexpr double EpsilonSeconds = 0.00001;

	// 판단 1. Desc.fPlaybackRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Is_ValtanCueTimeValid(Desc.fCurrentActionAgeSeconds) ||
		!Is_ValtanCueTimeValid(Desc.fFirstOccurrenceWallSeconds) || !isfinite(Desc.fPlaybackRate) ||
		Desc.fPlaybackRate <= 0.f || !Is_ValtanCueTimeValid(Desc.fLiveSourceDurationSeconds) ||
		(Desc.bHasPreviousActionAge && (!Is_ValtanCueTimeValid(Desc.fPreviousActionAgeSeconds) ||
										static_cast<double>(Desc.fPreviousActionAgeSeconds) >
											static_cast<double>(Desc.fCurrentActionAgeSeconds) + EpsilonSeconds)) ||
		(Desc.bEachLoop && (!isfinite(Desc.fLoopWallDurationSeconds) || Desc.fLoopWallDurationSeconds <= 0.f)))
	{
		return false;
	}

	if (Desc.fLiveSourceDurationSeconds <= 0.f)
	{
		return true;
	}

	const double Current = static_cast<double>(Desc.fCurrentActionAgeSeconds);
	const double First = static_cast<double>(Desc.fFirstOccurrenceWallSeconds);
	const double PlaybackRate = static_cast<double>(Desc.fPlaybackRate);
	const double LiveSourceDuration = static_cast<double>(Desc.fLiveSourceDurationSeconds);

	if (Current + EpsilonSeconds < First)
	{
		return true;
	}

	if (!Desc.bEachLoop)
	{
		if (Desc.bHasPreviousActionAge && static_cast<double>(Desc.fPreviousActionAgeSeconds) + EpsilonSeconds >= First)
		{
			return true;
		}

		Append_ValtanLiveCue(Desc, OutSamples, 0u, First);
		return true;
	}

	const double Loop = static_cast<double>(Desc.fLoopWallDurationSeconds);
	const double UpperQuotient = floor((Current + EpsilonSeconds - First) / Loop);

	if (!isfinite(UpperQuotient) || UpperQuotient < 0.0 ||
		UpperQuotient >= static_cast<double>((numeric_limits<uint64_t>::max)()))
	{
		return false;
	}

	const uint64_t iUpperEpoch = static_cast<uint64_t>(UpperQuotient);
	uint64_t iLowerEpoch = 0u;

	if (Desc.bHasPreviousActionAge)
	{
		const double Previous = (min)(Current, static_cast<double>(Desc.fPreviousActionAgeSeconds));

		if (Previous + EpsilonSeconds >= First)
		{
			const double PreviousQuotient = floor((Previous + EpsilonSeconds - First) / Loop);

			if (!isfinite(PreviousQuotient) || PreviousQuotient < 0.0 ||
				PreviousQuotient >= static_cast<double>((numeric_limits<uint64_t>::max)()))
			{
				return true;
			}

			iLowerEpoch = static_cast<uint64_t>(PreviousQuotient) + 1u;
		}
	}

	/* initialSample < liveDuration is equivalent to occurrence wall time being
	   strictly newer than this threshold.  Deriving the first live epoch avoids
	   an O(snapshot-age / loop-duration) scan. */
	const double LiveThreshold = Current - LiveSourceDuration / PlaybackRate;

	if (LiveThreshold >= First)
	{
		const double LiveQuotient = floor((LiveThreshold - First) / Loop);

		if (!isfinite(LiveQuotient) || LiveQuotient < 0.0 ||
			LiveQuotient >= static_cast<double>((numeric_limits<uint64_t>::max)()))
		{
			return true;
		}

		iLowerEpoch = (max)(iLowerEpoch, static_cast<uint64_t>(LiveQuotient) + 1u);
	}

	if (iLowerEpoch > iUpperEpoch)
	{
		return true;
	}

	const uint64_t iLatestBoundedEpoch = iUpperEpoch >= VALTAN_MAX_PATTERN_EFFECT_OCCURRENCES_PER_SCAN - 1u
											 ? iUpperEpoch - (VALTAN_MAX_PATTERN_EFFECT_OCCURRENCES_PER_SCAN - 1u)
											 : 0u;

	iLowerEpoch = (max)(iLowerEpoch, iLatestBoundedEpoch);
	OutSamples.reserve(static_cast<size_t>(iUpperEpoch - iLowerEpoch + 1u));

	for (uint64_t iEpoch = iLowerEpoch;; ++iEpoch)
	{
		Append_ValtanLiveCue(Desc, OutSamples, iEpoch, First + static_cast<double>(iEpoch) * Loop);

		if (iEpoch == iUpperEpoch)
		{
			break;
		}
	}

	return true;
}

bool_t CValtan::Build_DefaultParticleRoot(
	const float4x4_t& ownerWorld, const BOSS_DEFAULT_PARTICLE_ENTRY& particle, float4x4_t& root) const
{
	if (!m_pBodyModelCom->Has_Bone(particle.boneName.c_str()))
	{
		return false;
	}

	/* 두 리그의 가져오기 단위는 0.01과 1이다. 미터
		   단위 이동은 유지하고 본의 균일 단위 스케일만 제거한
		   다음 그려지는 몸체와 같은 배우 루트를 적용한다. */
	const matrix_t bone = m_pBodyModelCom->Get_BoneMatrix(particle.boneName.c_str());
	vector_t scale{}, rotation{}, translation{};

	if (!XMMatrixDecompose(&scale, &rotation, &translation, bone))
	{
		return false;
	}

	float3_t axes{};

	XMStoreFloat3(&axes, scale);

	// 판단 1. axes.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!isfinite(axes.x) || !isfinite(axes.y) || !isfinite(axes.z) || axes.x <= 0.f || axes.y <= 0.f ||
		axes.z <= 0.f || fabs(axes.y / axes.x - 1.f) > 0.001f || fabs(axes.z / axes.x - 1.f) > 0.001f)
	{
		return false;
	}

	float4x4_t anchor{};

	XMStoreFloat4x4(
		&anchor,
		XMMatrixRotationQuaternion(rotation) * XMMatrixTranslationFromVector(translation) *
			XMLoadFloat4x4(&ownerWorld));
	EFFECT_TRANSFORM_DESC local{};
	local.vPosition = particle.position;
	local.vRotationDegrees = particle.rotationDegrees;
	local.vScale = particle.scale;

	return CEffectPresentationService::Build_CueScalePolicyRoot(
		local,
		VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE,
		{1.f, 1.f, 1.f},
		anchor,
		root);
}

static void Report_DefaultParticle(const BOSS_DEFAULT_PARTICLE_ENTRY& particle, const string& reason)
{
	OutputDebugStringA(
		("[Valtan][DefaultParticle] " + particle.occurrenceId + " / " + particle.effectAssetId + ": " + reason + "\n")
			.c_str());
}

// 대표 호출 위치 · CValtan::Apply_NetworkState
// 현재 액션의 V2 이펙트 occurrence별 시작·재생 기준 시각을 구성한다.
bool ValtanDetail::Build_EffectV2OccurrenceClocksForAction(
	const shared_ptr<Engine::CModel>& pModel,
	const unordered_map<string, vector<Client::BOSS_PATTERN_ANIMATION_CLIP>>& Bindings,
	const string_view strActionId,
	vector<Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK>& OutClocks)
{
	OutClocks.clear();

	const auto Found = Bindings.find(string(strActionId));

	if (Bindings.end() == Found || Found->second.empty())
	{
		return true;
	}

	return Build_EffectV2OccurrenceClocks(
		pModel,
		span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(Found->second.data(), Found->second.size()),
		OutClocks);
}

// 호출 위치 · Build_EffectV2OccurrenceClocksForAction
// 출력 OutClocks의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool ValtanDetail::Build_EffectV2OccurrenceClocks(
	const shared_ptr<Engine::CModel>& pModel,
	const span<const Client::BOSS_PATTERN_ANIMATION_CLIP> Clips,
	vector<Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK>& OutClocks)
{
	OutClocks.clear();

	// 판단 1. Clips에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Clips.empty())
	{
		return true;
	}

	vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Timings;

	// 판단 2. OutClocks.reserve도 Clips를 사용하므로 먼저 Build_PatternTimeline의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Build_PatternTimeline(pModel, Clips, Timings) || Timings.size() != Clips.size())
	{
		return false;
	}

	OutClocks.reserve(Clips.size());
	f32_t fStageWallStartSeconds = 0.f;

	for (size_t iClip = 0u; iClip < Clips.size(); ++iClip)
	{
		f32_t fSourceDurationSeconds = 0.f;
		f32_t fWallDurationSeconds = 0.f;

		if (!Client::CActionPresentationTimeline::Resolve_ClipDuration(
				Timings[iClip],
				fSourceDurationSeconds,
				fWallDurationSeconds) ||
			(Clips[iClip].bLoop && iClip + 1u != Clips.size()))
		{
			OutClocks.clear();
			return false;
		}

		Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK Clock;
		Clock.strClipOccurrenceId = Clips[iClip].strClipOccurrenceId;
		Clock.fStageWallStartSeconds = fStageWallStartSeconds;
		Clock.fSourceStartSeconds = Timings[iClip].fSourceStartSeconds;
		Clock.fSourceDurationSeconds = fSourceDurationSeconds;
		Clock.fLoopWallDurationSeconds = fWallDurationSeconds;
		Clock.fPlaybackRate = Timings[iClip].fPlayRate;
		Clock.bLoop = Timings[iClip].bLoop;
		OutClocks.push_back(move(Clock));
		fStageWallStartSeconds += fWallDurationSeconds;
	}

	return true;
}

// 대표 호출 위치 · CValtan::Spawn_DuePatternEffectCues (Center에 center->second 전달)
// 로컬 미리보기가 사용할 대상의 수평 회전각을 찾아 출력한다.
bool ValtanDetail::Try_ReadLocalPreviewTargetYaw(
	const shared_ptr<CTransform>& Target, const float3_t& Center, f32_t& OutYawDegrees)
{
	// 판단 1. Target의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!Target)
	{
		return false;
	}

	float3_t Position{};

	XMStoreFloat3(&Position, Target->Get_State(STATE::POSITION));

	const f32_t dx = Position.x - Center.x;
	const f32_t dz = Position.z - Center.z;

	// 판단 2. dx가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!isfinite(dx) || !isfinite(dz) || !isfinite(Position.y) || !isfinite(Center.y) ||
		dx * dx + dz * dz <= 0.000001f)
	{
		return false;
	}

	OutYawDegrees = XMConvertToDegrees(atan2(dx, dz));

	return true;
}

// 호출 위치 · CValtan::Spawn_DuePatternEffectCues (slot에 Cue.strAnchorSlotId 전달)
// 아레나 중심에서 대상 추적을 적용하는 큐 앵커인지 구분한다.
static bool Is_ArenaCenterTargetFollowCueAnchor(const string_view slot)
{
	return slot == "arena.center.target-follow";
}

// 발탄에 연결된 기본 파티클 재생을 멈추고 해당 실행 상태를 정리한다.
void CValtan::Stop_DefaultParticles()
{
	for (const auto& occurrence : m_DefaultParticleOccurrences)
	{
		CEffectPresentationService::Stop_WorldRoot({occurrence.iWorldRootHandle});
	}

	m_DefaultParticleOccurrences.clear();
	m_bDefaultParticlesAttempted = false;
}

// 호출 위치 · CValtan::Update_Late
void CValtan::Update_DefaultParticles(const f32_t /*fTimeDelta*/)
{
	if (m_isReplicationDormant || m_isGhostPresentationHidden || m_isPatternBodyHidden ||
		m_isCinematicPresentationSuppressed || m_DeathPresentationClock.Has_Started() || m_iState == VALTAN_STATE::DEAD)
	{
		Stop_DefaultParticles();
		return;
	}

	const BOSS_ACTOR_ENTRY* actor = CActorCatalog::Find_Boss(m_strPresentationPartArchetypeId);

	if (nullptr == actor || actor->defaultParticles.empty() || nullptr == m_pBodyModelCom)
	{
		return;
	}

	float4x4_t ownerWorld{};

	if (!Try_Get_PresentationRootMatrix(&ownerWorld))
	{
		return;
	}

	if (!m_bDefaultParticlesAttempted)
	{
		m_bDefaultParticlesAttempted = true;

		// 판단 1. m_DefaultParticleOccurrences에 넣을 값은 actor->defaultParticles의 각 항목에서 가져온다.
		for (const auto& particle : actor->defaultParticles)
		{
			float4x4_t root{};
			f32_t duration = 0.f;

			// 판단 1-1. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!Build_DefaultParticleRoot(ownerWorld, particle, root) ||
				!CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(particle.effectAssetId, duration) ||
				!isfinite(duration) || duration <= 0.f)
			{
				Report_DefaultParticle(particle, "source bone or prepared Product duration unavailable");
				continue;
			}

			EFFECT_SPAWN_DESC spawn;
			spawn.strEffectAssetId = particle.effectAssetId;
			spawn.strOccurrenceId = particle.occurrenceId;
			spawn.pBossOwner = static_pointer_cast<CValtan>(shared_from_this());
			spawn.bOwnerSustainedSourceLoops = true;
			EFFECT_WORLD_ROOT_HANDLE handle;
			string status;

			if (!CEffectPresentationService::Spawn_WorldRoot(spawn, root, handle, status))
			{
				Report_DefaultParticle(particle, status);
				continue;
			}

			m_DefaultParticleOccurrences.push_back({particle.occurrenceId, handle.iValue});
		}
	}

	for (size_t index = m_DefaultParticleOccurrences.size(); index-- > 0u;)
	{
		auto& occurrence = m_DefaultParticleOccurrences[index];
		const auto particle = ranges::find(
			actor->defaultParticles,
			occurrence.strOccurrenceId,
			&BOSS_DEFAULT_PARTICLE_ENTRY::occurrenceId);
		float4x4_t root{};

		// 살아 있는 핸들은 기존 Effect 고정 틱에서 한 번씩 진행한다.
		// 여기서는 생성 앵커만 갱신해 이미 날아가는 월드 공간 입자의 위치를 유지한다.
		const EFFECT_WORLD_ROOT_HANDLE handle{occurrence.iWorldRootHandle};

		if (particle == actor->defaultParticles.end() || !Build_DefaultParticleRoot(ownerWorld, *particle, root) ||
			!CEffectPresentationService::Update_WorldRoot(handle, root))
		{
			if (particle != actor->defaultParticles.end())
			{
				Report_DefaultParticle(*particle, "source anchor or admitted owner handle was lost");
			}

			CEffectPresentationService::Stop_WorldRoot(handle);
			m_DefaultParticleOccurrences.erase(m_DefaultParticleOccurrences.begin() + index);
		}
	}
}

// Reload_PatternPresentationAuthoring으로 발탄 패턴의 연출 저작 데이터를 다시 읽는다. 실패하면 상태 문자열을 디버그 출력에 남긴다.
void CValtan::Load_PatternEffectCues()
{
	string Status;

	if (!Reload_PatternPresentationAuthoring(Status))
	{
		OutputDebugStringA(("[Client][Valtan] pattern Effect cues isolated: " + Status + "\n").c_str());
	}
}

bool_t CValtan::Reload_PatternEffectCues_WhileAdmitted(string& Status)
{
	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT Document;

	// 판단 1. 제품 큐의 패턴·애니메이션·자산 검증 후 실제 모델에 적용할 수 있는지만 여기서 추가로 확인한다.
	if (!CValtanPatternEffectCueDocument::Load_ForProductPrewarm(Document, Status))
	{
		return false;
	}

	unordered_map<string, vector<VALTAN_PATTERN_EFFECT_CUE>> Staged;
	unordered_map<string, float3_t> StagedArenaCenters;
	unordered_set<string> StagedNearestAimActions;
	const bool needsArenaCenters =
		ranges::any_of(Document.Cues, Is_ArenaCenterCueAnchor, &VALTAN_PATTERN_EFFECT_CUE::strAnchorSlotId);

	if (needsArenaCenters)
	{
		CEncounterPatternReference encounter;

		if (!encounter.Load(
				CProjectDataRoot::Resolve(filesystem::path(L"Encounters") / L"Valtan" / L"ValtanEncounter.json"),
				Status))
		{
			Status = "Valtan arena-center Product admission rejected: " + Status;
			return false;
		}

		float3_t ArenaCenter{};

		if (!Try_ReadValtanArenaCenter(ArenaCenter, Status))
		{
			return false;
		}

		for (const ENCOUNTER_PATTERN_REFERENCE& pattern : encounter.Get_Patterns())
		{
			for (const auto& stage : pattern.stages)
			{
				if (stage.aimTargetPolicy == "NEAREST_EACH_TICK")
				{
					StagedNearestAimActions.insert(stage.actionId);
				}
			}

			// 판단 2. pattern.serverMotion의 멤버 landingPosition에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!pattern.serverMotion.has_value() ||
				(pattern.serverMotion->kind != "LEAP_TO_ANCHOR" && pattern.serverMotion->kind != "LEAP_TO_TARGET"))
			{
				continue;
			}

			const array<f32_t, 3u>& landing = pattern.serverMotion->landingPosition;

			if (!isfinite(landing[0]) || !isfinite(landing[1]) || !isfinite(landing[2]))
			{
				Status = "Valtan Product arena-center landing is not finite: " + pattern.patternId;
				return false;
			}

			StagedArenaCenters.emplace(pattern.patternId, ArenaCenter);
		}
	}

	unordered_map<string, vector<Client::ACTION_PRESENTATION_CLIP_TIMING>> TimingsByAction;

	for (const VALTAN_PATTERN_EFFECT_CUE& Cue : Document.Cues)
	{
		// 판단 2. 앵커 종류마다 좌표의 출처가 다르다. 모델 본을 요구하면 서버 좌표로만 놓는 연출이 누락된다.
		const bool_t bArenaCenter = Is_ArenaCenterCueAnchor(Cue.strAnchorSlotId);
		const bool_t bSnapshot = Is_PatternTargetSnapshotCueAnchor(Cue.strAnchorSlotId) ||
								 Is_PatternLandingSnapshotCueAnchor(Cue.strAnchorSlotId) ||
								 Is_MapCueAnchor(Cue.strAnchorSlotId);
		const bool_t bModelBone = !bArenaCenter && !bSnapshot && "root" != Cue.strAnchorSlotId;

		if ((bArenaCenter && !StagedArenaCenters.contains(Cue.strPatternId)) ||
			(bSnapshot && Cue.eFollowPolicy != EFFECT_FOLLOW_POLICY::SNAPSHOT) ||
			(bModelBone && (nullptr == m_pBodyModelCom || !m_pBodyModelCom->Has_Bone(Cue.strAnchorSlotId.c_str()))))
		{
			Status = "Valtan pattern Effect cue anchor rejected: " + Cue.strBindingId;
			return false;
		}

		const auto Binding = m_PatternClipByActionId.find(Cue.strActionId);

		// 판단 3. 단계 기준 큐도 행동이 일치해야 한다. 클립이 필요한 경우만 아래에서 모델의 재생 길이를 대조한다.
		if (m_PatternClipByActionId.end() == Binding)
		{
			Status = "Valtan pattern Effect cue action binding rejected: " + Cue.strOccurrenceId;
			return false;
		}

		if (Cue.bUsesStageClock)
		{
			if (!Cue.strClipOccurrenceId.empty() || Cue.iStartMs >= Cue.iStageDurationMs)
			{
				Status = "Valtan stage-clock Effect cue binding rejected: " + Cue.strOccurrenceId;
				return false;
			}

			Staged[Cue.strActionId].push_back(Cue);
			continue;
		}

		const auto Clip =
			ranges::find(Binding->second, Cue.strClipOccurrenceId, &BOSS_PATTERN_ANIMATION_CLIP::strClipOccurrenceId);

		if (Binding->second.end() == Clip)
		{
			Status = "Valtan pattern Effect cue clip occurrence rejected: " + Cue.strOccurrenceId;
			return false;
		}

		if (!Cue.bUsesLegacyStageWallTime)
		{
			auto Timings = TimingsByAction.find(Cue.strActionId);

			if (TimingsByAction.end() == Timings)
			{
				vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Built;

				if (!Build_PatternTimeline(
						m_pBodyModelCom,
						span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(Binding->second.data(), Binding->second.size()),
						Built))
				{
					Status = "Valtan pattern Effect cue timeline rejected: " + Cue.strOccurrenceId;
					return false;
				}

				Timings = TimingsByAction.emplace(Cue.strActionId, move(Built)).first;
			}

			const size_t iClipIndex = static_cast<size_t>(Clip - Binding->second.begin());
			f32_t fSourceDurationSeconds = 0.f;
			f32_t fWallDurationSeconds = 0.f;
			f32_t fCueStartWallSeconds = 0.f;

			// 드래그로 옮긴 composition ONCE 큐는 실제 재생 검사와 같이 루프 경계에서 돌아가지 않는 누적 시계를 사용한다.
			const bool_t bCompositionLoopOnce =
				iClipIndex < Timings->second.size() && Cue.strBindingId.starts_with("cue.valtan.composition.") &&
				VALTAN_PATTERN_EFFECT_REPEAT_POLICY::ONCE == Cue.eRepeatPolicy && Timings->second[iClipIndex].bLoop;
			const f32_t fCueSourceSeconds = static_cast<f32_t>(Cue.iStartMs) * 0.001f;

			// 판단 4. 원본 ms를 초로 바꿔 실제 클립 구간에 있는지 검사한다. 이어서 앞 클립 길이와 배속을 반영해
			// 행동 시작부터 몇 초 뒤에 발생할지 구한다. 반복 클립에 한 번만 배치한 조합 큐는 누적 시간으로 계산한다.
			if (iClipIndex >= Timings->second.size() ||
				!Client::CActionPresentationTimeline::Resolve_ClipDuration(
					Timings->second[iClipIndex],
					fSourceDurationSeconds,
					fWallDurationSeconds) ||
				fCueSourceSeconds < Timings->second[iClipIndex].fSourceStartSeconds ||
				(!bCompositionLoopOnce &&
				 fCueSourceSeconds >= Timings->second[iClipIndex].fSourceStartSeconds + fSourceDurationSeconds) ||
				!Client::CActionPresentationTimeline::Resolve_CueWallOffset(
					Timings->second,
					iClipIndex,
					bCompositionLoopOnce ? Timings->second[iClipIndex].fSourceStartSeconds : fCueSourceSeconds,
					0u,
					fCueStartWallSeconds))
			{
				Status = "Valtan pattern Effect cue source start rejected: " + Cue.strOccurrenceId;
				return false;
			}

			if (bCompositionLoopOnce)
			{
				fCueStartWallSeconds += (fCueSourceSeconds - Timings->second[iClipIndex].fSourceStartSeconds) /
										Timings->second[iClipIndex].fPlayRate;
			}

			if (fCueStartWallSeconds * 1000.f >= static_cast<f32_t>(Cue.iStageDurationMs))
			{
				Status = "Valtan pattern Effect cue source start rejected: " + Cue.strOccurrenceId;
				return false;
			}

			if (Cue.bHasSourceEnd)
			{
				const bool_t bTimedOnceTail = VALTAN_PATTERN_EFFECT_REPEAT_POLICY::ONCE == Cue.eRepeatPolicy;
				f32_t fCueEndWallSeconds =
					bTimedOnceTail ? fCueStartWallSeconds + (static_cast<f32_t>(Cue.iEndMs) - Cue.iStartMs) * .001f /
																Timings->second[iClipIndex].fPlayRate
								   : 0.f;

				// 판단 5. 한 번 재생하는 연출은 남은 길이만큼 다음 단계까지 이어질 수 있다.
				// 반복 연출은 클립의 각 바퀴에서 끝을 다시 구해야 하므로 같은 종료 시각을 재사용할 수 없다.
				if ((!bTimedOnceTail && !Client::CActionPresentationTimeline::Resolve_CueEndWallOffset(
											Timings->second,
											iClipIndex,
											static_cast<f32_t>(Cue.iEndMs) * 0.001f,
											0u,
											fCueEndWallSeconds)) ||
					Cue.iEndMs > 600000u || !isfinite(fCueEndWallSeconds) ||
					fCueEndWallSeconds <= fCueStartWallSeconds ||
					(!bTimedOnceTail && !Timings->second[iClipIndex].bLoop &&
					 fCueEndWallSeconds * 1000.f > static_cast<f32_t>(Cue.iStageDurationMs) + 0.01f))
				{
					Status = "Valtan pattern Effect cue source end rejected: " + Cue.strOccurrenceId;
					return false;
				}
			}
		}

		Staged[Cue.strActionId].push_back(Cue);
	}

	for (auto& [ActionId, Cues] : Staged)
	{
		sort(Cues.begin(), Cues.end(), Compare_CueTime<VALTAN_PATTERN_EFFECT_CUE>);
	}

	// 모두 통과한 뒤 행동별 목록과 앵커를 한꺼번에 넘긴다. 이전 목록에서 발생시킨 기록은 새 목록에 적용하지 않는다.
	m_PatternEffectCuesByActionId = move(Staged);
	m_PatternArenaCenterAnchors = move(StagedArenaCenters);
	m_PatternNearestAimActions = move(StagedNearestAimActions);
	m_AttemptedPatternEffectOccurrenceKeys.clear();
	m_bPatternEffectCueScanAgeValid = false;
	m_fPatternEffectCueScanAgeSeconds = 0.f;
	Status =
		"Reloaded " + to_string(m_PatternEffectCuesByActionId.size()) + " Valtan Pattern Effect action binding(s).";

	return true;
}

// 발생 시각과 이펙트 내부의 재생 위치는 별개다. 한 행을 다른 시각으로 옮겨도 잘라 둔 시작 프레임은 유지해야 한다.
static uint32_t Resolve_CuePlaybackOffsetMs(const VALTAN_PATTERN_EFFECT_CUE& Cue, const string_view EffectAssetId)
{
	// 판단 1. 작성자가 명시한 0도 이펙트를 처음부터 재생하라는 지시다.
	if (Cue.bHasPlaybackOffset)
	{
		return Cue.iPlaybackOffsetMs;
	}

	// 판단 2. 예전 전체 복원 자산은 원본 클립과 같은 0초를 공유했다. 개별 조합이나 단계 기준 큐에는 이 규칙이 없다.
	if (!Cue.bUsesStageClock && !Cue.bUsesLegacyStageWallTime &&
		!Cue.strBindingId.starts_with("cue.valtan.composition.") &&
		EffectAssetId.starts_with("effect.valtan.action.") && EffectAssetId.ends_with(".full.restore"))
	{
		return Cue.iStartMs;
	}

	return 0u;
}

// 제품과 저작 미리보기가 같은 큐를 소비한다. 현재 시각까지 발생한 항목만 선별해 EFFECT_SPAWN_DESC로 전달한다.
void CValtan::Spawn_DuePatternEffectCues(const f32_t fActionAgeSeconds)
{
	const bool_t bLocalPreview = !m_isServerAuthoritative && m_bLocalPatternAuthoringPreview;

	// 판단 1. 원본 시네마틱이 가시성을 점유해도 로컬 저작 큐의 시각은
	// 유지한다. 실제 제품 큐는 기존 표현 억제 조건을 따른다.
	if (m_isCinematicPresentationSuppressed && !bLocalPreview)
	{
		return;
	}

	const string& PatternId = bLocalPreview ? m_strLocalPreviewPatternId : m_strServerPatternId;
	const string& ActionId = bLocalPreview ? m_strLocalPreviewActionId : m_strServerActionId;
	const uint32_t iStageIndex = bLocalPreview ? m_iLocalPreviewStageIndex : m_iServerPatternStageIndex;

	if ((!m_isServerAuthoritative && !bLocalPreview) || !isfinite(fActionAgeSeconds) || fActionAgeSeconds < 0.f ||
		PatternId.empty() || ActionId.empty() ||
		(!bLocalPreview && (0u == m_iServerActionStartTick || 0u == m_iServerPatternSequence)))
	{
		return;
	}

	f32_t fPreviewTimelineSeconds = fActionAgeSeconds;

	if (bLocalPreview)
	{
		const auto StageStart = m_LocalPreviewStageStartMsByActionId.find(ActionId);

		if (StageStart == m_LocalPreviewStageStartMsByActionId.end())
		{
			return;
		}

		fPreviewTimelineSeconds += static_cast<f32_t>(StageStart->second) * 0.001f;
	}

	const bool_t bHasPreviousActionAge =
		m_bPatternEffectCueScanAgeValid && m_fPatternEffectCueScanAgeSeconds <= fActionAgeSeconds + 0.00001f;
	const f32_t fPreviousActionAgeSeconds = m_fPatternEffectCueScanAgeSeconds;

	m_bPatternEffectCueScanAgeValid = true;
	m_fPatternEffectCueScanAgeSeconds = fActionAgeSeconds;

	const auto& EffectCues = bLocalPreview ? m_LocalPreviewEffectCuesByActionId : m_PatternEffectCuesByActionId;
	const auto Found = EffectCues.find(ActionId);

	if (EffectCues.end() == Found)
	{
		return;
	}

	const auto& ClipBindings = bLocalPreview ? m_LocalPreviewClipByActionId : m_PatternClipByActionId;
	const auto Binding = ClipBindings.find(ActionId);

	if (ClipBindings.end() == Binding)
	{
		return;
	}

	vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Timings;

	if (!Binding->second.empty() &&
		!Build_PatternTimeline(
			m_pBodyModelCom,
			span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(Binding->second.data(), Binding->second.size()),
			Timings))
	{
		return;
	}

	const shared_ptr<CValtan> Owner = static_pointer_cast<CValtan>(shared_from_this());

	for (const VALTAN_PATTERN_EFFECT_CUE& Cue : Found->second)
	{
		// 판단 2. 이번 순회가 찾는 패턴 ID는 PatternId다. Cue.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Cue.strPatternId != PatternId || Cue.iStageIndex != iStageIndex)
		{
			continue;
		}

		size_t iClipIndex = 0u;

		if (Cue.bUsesStageClock)
		{
			if (!Cue.strClipOccurrenceId.empty() || Cue.iStartMs >= Cue.iStageDurationMs)
			{
				continue;
			}
		}
		else
		{
			const auto Clip = ranges::find(
				Binding->second,
				Cue.strClipOccurrenceId,
				&BOSS_PATTERN_ANIMATION_CLIP::strClipOccurrenceId);

			// 판단 3. Binding->second의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (Binding->second.end() == Clip)
			{
				continue;
			}

			iClipIndex = static_cast<size_t>(Clip - Binding->second.begin());

			// 판단 4. iClipIndex를 Timings의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (iClipIndex >= Timings.size())
			{
				continue;
			}
		}

		const string* pEffectAssetId = &Cue.strEffectAssetId;
#ifdef _DEBUG
		if (!m_isServerAuthoritative && Is_PatternEffectV1TestEnabled() && !Cue.strV1EffectAssetId.empty())
		{
			pEffectAssetId = &Cue.strV1EffectAssetId;
		}
#endif

		f32_t fFirstOccurrenceWallSeconds = 0.f;
		f32_t fSourceDurationSeconds = 0.f;
		f32_t fLoopWallDurationSeconds = 0.f;

		if (Cue.bUsesStageClock || Cue.bUsesLegacyStageWallTime)
		{
			fFirstOccurrenceWallSeconds = static_cast<f32_t>(Cue.iStartMs) * 0.001f;
		}
		else
		{
			const bool_t bCompositionLoopOnce = Cue.strBindingId.starts_with("cue.valtan.composition.") &&
												VALTAN_PATTERN_EFFECT_REPEAT_POLICY::ONCE == Cue.eRepeatPolicy &&
												Timings[iClipIndex].bLoop;
			const f32_t fCueSourceSeconds = static_cast<f32_t>(Cue.iStartMs) * 0.001f;

			if (!Client::CActionPresentationTimeline::Resolve_ClipDuration(
					Timings[iClipIndex],
					fSourceDurationSeconds,
					fLoopWallDurationSeconds) ||
				!Client::CActionPresentationTimeline::Resolve_CueWallOffset(
					Timings,
					iClipIndex,
					bCompositionLoopOnce ? Timings[iClipIndex].fSourceStartSeconds : fCueSourceSeconds,
					0u,
					fFirstOccurrenceWallSeconds))
			{
				continue;
			}

			if (bCompositionLoopOnce)
			{
				// 옮겨 놓은 독립 ONCE 큐는 루프 경계를 넘어 누적한 원본 시계로
				// 검사한다. 뒤쪽 루프에 배치한 큐도 저작된 Stage 시각에 한 번 발생한다.
				if (fCueSourceSeconds < Timings[iClipIndex].fSourceStartSeconds)
				{
					continue;
				}

				fFirstOccurrenceWallSeconds +=
					(fCueSourceSeconds - Timings[iClipIndex].fSourceStartSeconds) / Timings[iClipIndex].fPlayRate;

				if (fFirstOccurrenceWallSeconds >= static_cast<f32_t>(Cue.iStageDurationMs) * 0.001f)
				{
					continue;
				}
			}

			if (VALTAN_PATTERN_EFFECT_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy && !Timings[iClipIndex].bLoop)
			{
				continue;
			}
		}

		const f32_t fPlaybackRate =
			(Cue.bUsesStageClock || Cue.bUsesLegacyStageWallTime) ? 1.f : Timings[iClipIndex].fPlayRate;
		const uint32_t iSourceSeekOffsetMs = Resolve_CuePlaybackOffsetMs(Cue, *pEffectAssetId);

		// 이동 오라는 서버 돌진이 진행되는 Stage를 따라간다.
		// 편집한 원본 잘라내기와 독립적으로 원본 속도와 시작을
		// 유지하고 벽 충돌·사망·승인된 동작 종료 때 정리한다.
		const bool_t bChargeMotionCue = PatternId == "VALTAN_DASH_CHARGE" &&
										ActionId == "valtan.attack.dash-charge.active" &&
										*pEffectAssetId == "effect.valtan.source.fx_mn_rpbf_00_n.par_n_rpbf_dash_01_1";
		f32_t fLiveSourceDurationSeconds = 0.f;

		if (bChargeMotionCue)
		{
			fLiveSourceDurationSeconds =
				(static_cast<f32_t>(Cue.iStageDurationMs) * 0.001f - fFirstOccurrenceWallSeconds) * fPlaybackRate;

			if (fLiveSourceDurationSeconds <= 0.f)
			{
				continue;
			}
		}
		else if (Cue.bHasSourceEnd)
		{
			fLiveSourceDurationSeconds = static_cast<f32_t>(Cue.iEndMs - Cue.iStartMs) * 0.001f;
		}
		else if (!CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(
					 *pEffectAssetId,
					 fLiveSourceDurationSeconds))
		{
			OutputDebugStringA(
				("[Client][Valtan] natural pattern Effect duration is not prepared: " + *pEffectAssetId + "\n")
					.c_str());
			continue;
		}

		if (!bChargeMotionCue && !Cue.bHasSourceEnd)
		{
			fLiveSourceDurationSeconds =
				(max)(0.f, fLiveSourceDurationSeconds - static_cast<f32_t>(iSourceSeekOffsetMs) * 0.001f);
		}

		// 직전과 현재 표본 사이에 발생한 횟수와 재생할 위치를 구한다. 첫 표본이 늦게 도착해도 이미 지난 만큼 건너뛴다.
		VALTAN_PATTERN_EFFECT_OCCURRENCE_SCAN_DESC ScanDesc;
		ScanDesc.fPreviousActionAgeSeconds = fPreviousActionAgeSeconds;
		ScanDesc.fCurrentActionAgeSeconds = fActionAgeSeconds;
		ScanDesc.fFirstOccurrenceWallSeconds = fFirstOccurrenceWallSeconds;
		ScanDesc.fLoopWallDurationSeconds = fLoopWallDurationSeconds;
		ScanDesc.fPlaybackRate = fPlaybackRate;
		ScanDesc.fLiveSourceDurationSeconds = fLiveSourceDurationSeconds;
		ScanDesc.bHasPreviousActionAge = bHasPreviousActionAge;
		ScanDesc.bEachLoop = VALTAN_PATTERN_EFFECT_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy;
		vector<VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE> Samples;

		if (!Resolve_ValtanPatternEffectOccurrenceScan(ScanDesc, Samples))
		{
			continue;
		}

		// 재생기가 비교할 끝 위치는 이펙트 원본의 처음부터 센다. 앞에서 잘라낸 재생 위치를 구간 길이에 한 번 더한다.
		uint32_t iCueDurationMs = 0u;

		if (bChargeMotionCue)
		{
			iCueDurationMs = static_cast<uint32_t>(ceil(fLiveSourceDurationSeconds * 1000.f)) + iSourceSeekOffsetMs;
		}
		else if (Cue.bHasSourceEnd)
		{
			iCueDurationMs = Cue.iEndMs - Cue.iStartMs + iSourceSeekOffsetMs;
		}

		for (const VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE& Sample : Samples)
		{
			const string AttemptKey = Cue.strOccurrenceId + "/loop:" + to_string(Sample.iLoopEpoch);

			if (m_AttemptedPatternEffectOccurrenceKeys.contains(AttemptKey))
			{
				continue;
			}

			/* 승인된 서버 occurrence마다 표현을 한 번만
			   요청한다. 준비나 복제 실패를 스냅샷마다 재시도하면 뒤늦게
			   성공한 앞선 요청과 중복될 수 있다. */
			m_AttemptedPatternEffectOccurrenceKeys.insert(AttemptKey);

			// JSON에서 확정한 자산·앵커·변환에 이번 발생의 소유자와 종료 위치를 더한다.
			// 같은 자산을 반복하더라도 아래 발생 ID에 회차가 포함되므로 각 재생 인스턴스를 구분할 수 있다.
			EFFECT_SPAWN_DESC Desc;
			Desc.strEffectAssetId = *pEffectAssetId;
			Desc.pBossOwner = Owner;
			Desc.strAnchorSlotId = Cue.strAnchorSlotId;
			Desc.LocalTransform = Cue.LocalTransform;
			Desc.eFollowPolicy = Cue.eFollowPolicy;
			Desc.eScalePolicy = Cue.eScalePolicy;
			Desc.vWorldScale = Cue.vWorldScale;
			Desc.eStopPolicy = bChargeMotionCue ? EFFECT_STOP_POLICY::CUE_END : Cue.eStopPolicy;
			Desc.iCueDurationMs = iCueDurationMs;
			// 잘라낸 ONCE 큐에서 남은 연출은 소유 애니메이션의 Stage를 지나서도 마저 재생한다.
			Desc.bPreserveBossActionTail =
				!bChargeMotionCue && Cue.bHasSourceEnd && !Cue.bUsesLegacyStageWallTime &&
				VALTAN_PATTERN_EFFECT_REPEAT_POLICY::ONCE == Cue.eRepeatPolicy &&
				(fFirstOccurrenceWallSeconds + fLiveSourceDurationSeconds / fPlaybackRate) * 1000.f >
					static_cast<f32_t>(Cue.iStageDurationMs);
			Desc.iActionStartTick = bLocalPreview ? m_iLocalPreviewEffectGeneration : m_iServerActionStartTick;
			Desc.iCueStartMs = Cue.iStartMs;
			Desc.strOccurrenceId =
				bLocalPreview
					? ("valtan:local-preview:generation:" + to_string(m_iLocalPreviewEffectGeneration) + "/stage:" +
					   to_string(iStageIndex) + "/cue:" + Cue.strOccurrenceId + "/loop:" + to_string(Sample.iLoopEpoch))
					: ("valtan:action-start:" + to_string(m_iServerActionStartTick) + "/sequence:" +
					   to_string(m_iServerPatternSequence) + "/stage:" + to_string(m_iServerPatternStageIndex) +
					   "/cue:" + Cue.strOccurrenceId + "/loop:" + to_string(Sample.iLoopEpoch));
			Desc.fPlaybackRate = fPlaybackRate;
			Desc.fInitialSampleTimeSeconds =
				Sample.fInitialSampleSeconds + static_cast<f32_t>(iSourceSeekOffsetMs) * 0.001f;

			if (bLocalPreview)
			{
				Desc.bExternallySampled = true;
				Desc.fLocalBossPreviewClockOffsetSeconds = static_cast<f64_t>(Desc.fInitialSampleTimeSeconds) -
														   static_cast<f64_t>(fPreviewTimelineSeconds) * fPlaybackRate;
			}

			string Status;
			bool_t spawned = false;

			if (Is_MapCueAnchor(Cue.strAnchorSlotId))
			{
				// MAP 앵커는 월드의 절대 좌표를 사용한다. 보스나 루트의 자세를 캡처해 고정하는 방식과 구분한다.
				float4x4_t anchor{}, root{};

				XMStoreFloat4x4(&anchor, XMMatrixIdentity());

				if (Cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::SNAPSHOT &&
					CEffectPresentationService::Build_CueScalePolicyRoot(
						Cue.LocalTransform,
						Cue.eScalePolicy,
						Cue.vWorldScale,
						anchor,
						root))
				{
					EFFECT_WORLD_ROOT_HANDLE handle;
					spawned = CEffectPresentationService::Spawn_WorldRoot(Desc, root, handle, Status);
				}
				else
				{
					Status = "Map cue requires snapshot follow and a finite world transform.";
				}
			}
			else if (Is_PatternLandingSnapshotCueAnchor(Cue.strAnchorSlotId))
			{
				const auto& Landing = bLocalPreview ? m_LocalPreviewPatternLanding : m_PatternLanding;

				if (Landing.isValid)
				{
					float4x4_t anchor{}, root{};
					const f32_t yaw = bLocalPreview ? m_fPresentationYawDegrees : m_fServerPatternFacingYawDegrees;

					XMStoreFloat4x4(
						&anchor,
						XMMatrixRotationY(XMConvertToRadians(yaw)) *
							XMMatrixTranslation(Landing.fPositionX, Landing.fPositionY, Landing.fPositionZ));

					if (Cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::SNAPSHOT &&
						CEffectPresentationService::Build_CueScalePolicyRoot(
							Cue.LocalTransform,
							Cue.eScalePolicy,
							Cue.vWorldScale,
							anchor,
							root))
					{
						EFFECT_WORLD_ROOT_HANDLE handle;
						spawned = CEffectPresentationService::Spawn_WorldRoot(Desc, root, handle, Status);
					}
					else
					{
						Status = "Pattern landing cue requires snapshot follow and a finite transform.";
					}
				}
				else
				{
					Status = "Pattern landing cue has no admitted landing pose for this occurrence.";
				}
			}
			else if (Is_PatternTargetSnapshotCueAnchor(Cue.strAnchorSlotId))
			{
				float4x4_t anchor{}, root{};

				if (!bLocalPreview && m_bServerPatternTargetIdentityStable && m_bHasServerPatternTargetSnapshotPose &&
					m_iServerPatternTargetPoseSequence == m_iServerPatternSequence &&
					m_iServerPatternTargetNetEntityId != LostArk::Shared::INVALID_NET_ENTITY_ID &&
					isfinite(m_vServerPatternTargetSnapshotPosition.x) &&
					isfinite(m_vServerPatternTargetSnapshotPosition.y) &&
					isfinite(m_vServerPatternTargetSnapshotPosition.z) &&
					isfinite(m_fServerPatternTargetSnapshotYawDegrees))
				{
					/* 해당 서버 스냅샷의 대상 변환을 기준으로 한다.
					   대상 방향을 부모 회전으로 놓고 기존 스케일 정책의
					   루트 계산에서 저작된 로컬 yaw를 합성한다. */
					XMStoreFloat4x4(
						&anchor,
						XMMatrixRotationY(XMConvertToRadians(m_fServerPatternTargetSnapshotYawDegrees)) *
							XMMatrixTranslation(
								m_vServerPatternTargetSnapshotPosition.x,
								m_vServerPatternTargetSnapshotPosition.y,
								m_vServerPatternTargetSnapshotPosition.z));

					if (CEffectPresentationService::Build_CueScalePolicyRoot(
							Cue.LocalTransform,
							Cue.eScalePolicy,
							Cue.vWorldScale,
							anchor,
							root))
					{
						EFFECT_WORLD_ROOT_HANDLE handle;
						spawned = CEffectPresentationService::Spawn_WorldRoot(Desc, root, handle, Status);
					}
					else
					{
						Status = "Pattern-target snapshot cue local transform is invalid.";
					}
				}
				else
				{
					Status = "Pattern-target snapshot cue has no admitted finite target pose.";
				}
			}
			else if (Is_ArenaCenterCueAnchor(Cue.strAnchorSlotId))
			{
				const auto& ArenaCenters =
					bLocalPreview ? m_LocalPreviewArenaCenterAnchors : m_PatternArenaCenterAnchors;
				const auto center = ArenaCenters.find(Cue.strPatternId);
				const bool_t bTargetFollow = Is_ArenaCenterTargetFollowCueAnchor(Cue.strAnchorSlotId);
				float4x4_t anchor{}, root{};
				const bool_t bAllowTargetChanges =
					!bLocalPreview && m_PatternNearestAimActions.contains(Cue.strActionId);
				const bool_t bHasAdmittedTargetFollowPose =
					bLocalPreview ||
					(bAllowTargetChanges
						 ? m_bHasServerCurrentPatternTargetPose
						 : (m_bServerPatternTargetIdentityStable && m_bHasServerPatternTargetSnapshotPose &&
							m_iServerPatternTargetPoseSequence == m_iServerPatternSequence &&
							m_iServerPatternTargetNetEntityId != LostArk::Shared::INVALID_NET_ENTITY_ID));

				if (center != ArenaCenters.end() && (!bTargetFollow || bHasAdmittedTargetFollowPose))
				{
					f32_t previewTargetYaw = m_fPresentationYawDegrees;

					if (bLocalPreview && bTargetFollow && !m_LocalPreviewAimByActionId.empty())
					{
						previewTargetYaw = m_fLocalPreviewAimYawDegrees;
					}
					else if (bLocalPreview && bTargetFollow)
					{
						(void)Try_ReadLocalPreviewTargetYaw(
							m_LocalPreviewFollowTarget.lock(),
							center->second,
							previewTargetYaw);
					}

					const f32_t yaw =
						bTargetFollow
							? (bLocalPreview ? previewTargetYaw : m_fServerPatternCurrentYawDegrees) +
								  VALTAN_TARGET_FOLLOW_ROOT_YAW_OFFSET_DEGREES
							: (Cue.strAnchorSlotId == "arena.center.facing"
								   ? (bLocalPreview ? m_fPresentationYawDegrees : m_fServerPatternFacingYawDegrees)
								   : 0.f);

					/* 위치는 정본 아레나 중심에 고정한다. 고정 방향
					   큐는 발생 시점의 방향을 쓰고 추적 큐는 최근 승인된
					   서버 틱의 yaw로 같은 루트 핸들을 갱신한다. */
					if (CValtanPatternEffectCueDocument::Try_BuildArenaCenterAnchor(
							Cue.strAnchorSlotId,
							center->second,
							yaw,
							anchor) &&
						CEffectPresentationService::Build_CueScalePolicyRoot(
							Cue.LocalTransform,
							Cue.eScalePolicy,
							Cue.vWorldScale,
							anchor,
							root))
					{
						EFFECT_WORLD_ROOT_HANDLE handle;
						spawned = CEffectPresentationService::Spawn_WorldRoot(Desc, root, handle, Status);

						if (spawned && bTargetFollow)
						{
							PATTERN_TARGET_FOLLOW_EFFECT_ROOT FollowRoot;
							FollowRoot.iWorldRootHandle = handle.iValue;
							FollowRoot.iPatternSequence = m_iServerPatternSequence;
							FollowRoot.bAllowTargetChanges = bAllowTargetChanges;
							FollowRoot.iTargetNetEntityId = bAllowTargetChanges
																? m_iServerCurrentPatternTargetNetEntityId
																: m_iServerPatternTargetNetEntityId;
							FollowRoot.vArenaCenter = center->second;
							FollowRoot.LocalTransform = Cue.LocalTransform;
							FollowRoot.eScalePolicy = Cue.eScalePolicy;
							FollowRoot.vWorldScale = Cue.vWorldScale;
							auto& FollowRoots = bLocalPreview ? m_LocalPreviewTargetFollowEffectRoots
															  : m_PatternTargetFollowEffectRoots;

							FollowRoots.push_back(move(FollowRoot));
						}
					}
					else
					{
						Status = "Arena-center cue local transform is invalid.";
					}
				}
				else if (bTargetFollow && !bHasAdmittedTargetFollowPose)
				{
					Status = "Arena-center target-follow cue has no admitted locked target pose.";
				}
				else
				{
					Status = "Arena-center cue has no admitted landing anchor.";
				}
			}
			else
			{
				spawned = CEffectPresentationService::Spawn(Desc, Status);
			}

			if (!spawned)
			{
				OutputDebugStringA(("[Client][Valtan] pattern Effect spawn isolated: " + Status + "\n").c_str());
			}
		}
	}
}

void CValtan::Update_PatternTargetFollowEffectRoots()
{
	auto FollowRoot = m_PatternTargetFollowEffectRoots.begin();

	// 판단 1. 추적 대상이 사라지거나 다른 배우로 바뀌면 자연 종료 중인 이펙트는 마지막 유효 행렬을 유지한다. 새 대상의
	// 좌표로 순간 이동시키지 않는다.
	while (FollowRoot != m_PatternTargetFollowEffectRoots.end())
	{
		const bool_t bSameAdmittedTarget =
			FollowRoot->iWorldRootHandle != 0u && FollowRoot->iPatternSequence == m_iServerPatternSequence &&
			m_iServerPatternTargetPoseSequence == m_iServerPatternSequence &&
			(FollowRoot->bAllowTargetChanges
				 ? (m_bHasServerCurrentPatternTargetPose &&
					m_iServerCurrentPatternTargetNetEntityId != LostArk::Shared::INVALID_NET_ENTITY_ID)
				 : (m_bServerPatternTargetIdentityStable && m_bHasServerPatternTargetSnapshotPose &&
					FollowRoot->iTargetNetEntityId == m_iServerPatternTargetNetEntityId &&
					m_iServerPatternTargetNetEntityId != LostArk::Shared::INVALID_NET_ENTITY_ID));

		if (!bSameAdmittedTarget)
		{
			/* 대상이 사라지거나 교체되면 자연 종료 Effect를 마지막 유효
			   루트에 고정한다. 새 대상을 찾거나 yaw를 0으로 다시 쓰지 않는다. */
			FollowRoot = m_PatternTargetFollowEffectRoots.erase(FollowRoot);
			continue;
		}

		float4x4_t Anchor{}, Root{};

		if (!CValtanPatternEffectCueDocument::Try_BuildArenaCenterAnchor(
				"arena.center.target-follow",
				FollowRoot->vArenaCenter,
				m_fServerPatternCurrentYawDegrees + VALTAN_TARGET_FOLLOW_ROOT_YAW_OFFSET_DEGREES,
				Anchor) ||
			!CEffectPresentationService::Build_CueScalePolicyRoot(
				FollowRoot->LocalTransform,
				FollowRoot->eScalePolicy,
				FollowRoot->vWorldScale,
				Anchor,
				Root) ||
			!CEffectPresentationService::Update_WorldRoot(EFFECT_WORLD_ROOT_HANDLE{FollowRoot->iWorldRootHandle}, Root))
		{
			/* 루트 갱신에 실패해도 서비스에는 마지막 승인 행렬이 남아
			   있다. 이 갱신 항목만 제거해 기존 행렬을 유지한다. */
			FollowRoot = m_PatternTargetFollowEffectRoots.erase(FollowRoot);
			continue;
		}

		++FollowRoot;
	}
}

// 호출 위치 · CValtan::Apply_LocalPatternPresentationSample
void CValtan::Update_LocalPreviewPatternAim(const string_view actionId, const f32_t fActionAgeSeconds)
{
	const auto Found = m_LocalPreviewAimByActionId.find(string(actionId));

	if (Found == m_LocalPreviewAimByActionId.end() || !m_pTransformCom || !isfinite(fActionAgeSeconds) ||
		fActionAgeSeconds < 0.f)
	{
		return;
	}

	const LOCAL_PATTERN_AIM_WINDOW& Window = Found->second;

	// 판단 1. 서버와 같은 30Hz Stage 시각으로 조향한다. 일시정지한 표본은 회전을 더 진행하지 않는다.
	const uint64_t elapsedTicks = static_cast<uint64_t>(floor(double(fActionAgeSeconds) * 30.0 + 0.00001));

	if (m_strLocalPreviewAimActionId != actionId || elapsedTicks < m_iLocalPreviewAimElapsedTicks)
	{
		m_strLocalPreviewAimActionId.assign(actionId);
		m_iLocalPreviewAimElapsedTicks = 0u;
	}

	if (!Window.bTrack)
	{
		return;
	}

	const auto Target = m_LocalPreviewFollowTarget.lock();

	if (m_bLocalPreviewUsesSceneTarget)
	{
		const auto Character = CAnimationTargetService::Resolve_SceneCharacter();

		if (!Character || Character->Get_Transform() != Target)
		{
			return;
		}
	}

	float3_t Origin{};

	XMStoreFloat3(&Origin, m_pTransformCom->Get_State(STATE::POSITION));

	if (Window.bArenaCenterPivot)
	{
		const auto Center = m_LocalPreviewArenaCenterAnchors.find(m_strLocalPreviewPatternId);

		if (Center == m_LocalPreviewArenaCenterAnchors.end())
		{
			return;
		}

		Origin = Center->second;
	}

	f32_t targetYaw = m_fLocalPreviewAimYawDegrees;

	if (!Try_ReadLocalPreviewTargetYaw(Target, Origin, targetYaw))
	{
		return;
	}

	if (!m_bLocalPreviewAimInitialized)
	{
		m_bLocalPreviewAimInitialized = true;

		if (m_bLocalPreviewAimSeedsTarget)
		{
			m_fLocalPreviewAimYawDegrees = targetYaw;
		}
	}

	const uint64_t endTicks = (uint64_t(Window.iEndMs) * 30u + 999u) / 1000u;

	if (endTicks != 0u)
	{
		// 탐색에서 놓친 고정 틱은 허용된 마지막 틱까지만 다시 계산한다.
		// ValtanBrain과 같이 종료 경계 자체는 제외한다.
		const uint64_t trackedTicks = (min)(elapsedTicks, endTicks - 1u);

		if (trackedTicks >= m_iLocalPreviewAimElapsedTicks)
		{
			if (Window.bHasResponseScale)
			{
				m_fLocalPreviewAimYawDegrees = static_cast<f32_t>(LostArk::Shared::KoukuTargetTracking::RotateOnlyYaw(
					m_fLocalPreviewAimYawDegrees,
					targetYaw,
					trackedTicks - m_iLocalPreviewAimElapsedTicks,
					endTicks - m_iLocalPreviewAimElapsedTicks,
					Window.fResponseScale));
			}
			else if (elapsedTicks < endTicks)
			{
				m_fLocalPreviewAimYawDegrees = targetYaw;
			}

			m_iLocalPreviewAimElapsedTicks = trackedTicks;
		}
	}

	m_fPresentationYawDegrees = m_fLocalPreviewAimYawDegrees;
	m_pTransformCom->Rotation(0.f, m_fPresentationYawDegrees, 0.f);
}

// 호출 위치 · CValtan::Apply_LocalPatternPresentationSample
void CValtan::Update_LocalPreviewTargetFollowEffectRoots(const f32_t fPreviewTimelineSeconds)
{
	if (m_isServerAuthoritative || !m_bLocalPatternAuthoringPreview || !isfinite(fPreviewTimelineSeconds) ||
		fPreviewTimelineSeconds < 0.f)
	{
		return;
	}

	if (m_bLocalPreviewTargetFollowClockValid &&
		abs(fPreviewTimelineSeconds - m_fLocalPreviewTargetFollowClockSeconds) <= 0.00001f)
	{
		return;
	}

	m_bLocalPreviewTargetFollowClockValid = true;
	m_fLocalPreviewTargetFollowClockSeconds = fPreviewTimelineSeconds;

	const auto Target = m_LocalPreviewFollowTarget.lock();
	const auto SceneCharacter =
		m_bLocalPreviewUsesSceneTarget ? CAnimationTargetService::Resolve_SceneCharacter() : nullptr;

	if (!Target || (m_bLocalPreviewUsesSceneTarget && (!SceneCharacter || SceneCharacter->Get_Transform() != Target)))
	{
		// 판단 1. 대상을 잃거나 캐릭터가 교체되면 남은 효과는 마지막 자세에서 멈춘다. 이전
		// transform이 살아 있어도 배우의 identity까지 일치해야 계속 추적한다.
		m_LocalPreviewFollowTarget.reset();
		m_LocalPreviewTargetFollowEffectRoots.clear();
		return;
	}

	auto FollowRoot = m_LocalPreviewTargetFollowEffectRoots.begin();

	while (FollowRoot != m_LocalPreviewTargetFollowEffectRoots.end())
	{
		f32_t yaw = m_fLocalPreviewAimYawDegrees;

		if (m_LocalPreviewAimByActionId.empty() &&
			!Try_ReadLocalPreviewTargetYaw(Target, FollowRoot->vArenaCenter, yaw))
		{
			++FollowRoot;
			continue;
		}

		float4x4_t Anchor{}, Root{};

		if (!CValtanPatternEffectCueDocument::Try_BuildArenaCenterAnchor(
				"arena.center.target-follow",
				FollowRoot->vArenaCenter,
				yaw + VALTAN_TARGET_FOLLOW_ROOT_YAW_OFFSET_DEGREES,
				Anchor) ||
			!CEffectPresentationService::Build_CueScalePolicyRoot(
				FollowRoot->LocalTransform,
				FollowRoot->eScalePolicy,
				FollowRoot->vWorldScale,
				Anchor,
				Root) ||
			!CEffectPresentationService::Update_WorldRoot(EFFECT_WORLD_ROOT_HANDLE{FollowRoot->iWorldRootHandle}, Root))
		{
			FollowRoot = m_LocalPreviewTargetFollowEffectRoots.erase(FollowRoot);
			continue;
		}

		++FollowRoot;
	}
}

void CValtan::Detach_PatternTargetFollowEffectRoots()
{
	/* NATURAL 문서에는 아직 시작하지 않은 요소가 있을 수 있다.
	   핸들을 멈추지 않고 마지막 승인 행렬을 최종 루트로 남긴다. */
	m_PatternTargetFollowEffectRoots.clear();
}

NS_END
