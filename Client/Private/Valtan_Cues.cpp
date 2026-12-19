#include "Valtan_Internal.h"

NS_BEGIN(Client)

using namespace ValtanDetail;

// Reload_PatternPresentationAuthoring으로 발탄 패턴의 연출 저작 데이터를 다시 읽는다. 실패하면 상태 문자열을 디버그 출력에 남긴다.
void CValtan::Load_PatternSoundCues()
{
	string Status;

	if (!Reload_PatternPresentationAuthoring(Status))
	{
		OutputDebugStringA(("[Client][Valtan] pattern Sound cues isolated: " + Status + "\n").c_str());
	}
}

bool_t CValtan::Reload_PatternSoundCues_WhileAdmitted(string& Status)
{
	VALTAN_PATTERN_SOUND_CUE_DOCUMENT Document;
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT SourceReceipt;

	if (!CValtanPatternSoundCueDocument::Load_Source(Document, SourceReceipt, Status))
	{
		return false;
	}

	unordered_map<string, vector<VALTAN_PATTERN_SOUND_CUE>> Staged;
	unordered_map<string, vector<Client::ACTION_PRESENTATION_CLIP_TIMING>> TimingsByAction;

	/* 효과 큐 판독은 잘못된 행이
	있으면 전체 준비를 중단한다.
	보스 음성과 타격음은 게임
	판정에 참여하지 않으므로
	잘못된 Sound 큐만 건너뛰고
	다른 정상 큐를 계속
	등록한다. */
	size_t iRejectedCueCount = 0u;

	for (const VALTAN_PATTERN_SOUND_CUE& Cue : Document.Cues)
	{
		const auto Binding = m_PatternClipByActionId.find(Cue.strActionId);

		// 판단 1. m_PatternClipByActionId의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (m_PatternClipByActionId.end() == Binding)
		{
			OutputDebugStringA(
				("[Client][Valtan] pattern Sound cue action binding rejected: " + Cue.strOccurrenceId + "\n").c_str());
			++iRejectedCueCount;
			continue;
		}

		const auto Clip =
			ranges::find(Binding->second, Cue.strClipOccurrenceId, &BOSS_PATTERN_ANIMATION_CLIP::strClipOccurrenceId);

		if (Binding->second.end() == Clip)
		{
			OutputDebugStringA(
				("[Client][Valtan] pattern Sound cue clip occurrence rejected: " + Cue.strOccurrenceId + "\n").c_str());
			++iRejectedCueCount;
			continue;
		}

		auto Timings = TimingsByAction.find(Cue.strActionId);

		if (TimingsByAction.end() == Timings)
		{
			vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Built;

			if (!Build_PatternTimeline(
					m_pBodyModelCom,
					span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(Binding->second.data(), Binding->second.size()),
					Built))
			{
				OutputDebugStringA(
					("[Client][Valtan] pattern Sound cue timeline rejected: " + Cue.strOccurrenceId + "\n").c_str());
				++iRejectedCueCount;
				continue;
			}

			Timings = TimingsByAction.emplace(Cue.strActionId, move(Built)).first;
		}

		const size_t iClipIndex = static_cast<size_t>(Clip - Binding->second.begin());
		f32_t fSourceDurationSeconds = 0.f;
		f32_t fWallDurationSeconds = 0.f;
		f32_t fCueStartWallSeconds = 0.f;

		// 판단 2. iClipIndex를 Timings->second의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (iClipIndex >= Timings->second.size() ||
			!Client::CActionPresentationTimeline::Resolve_ClipDuration(
				Timings->second[iClipIndex],
				fSourceDurationSeconds,
				fWallDurationSeconds) ||
			static_cast<f32_t>(Cue.iStartMs) * 0.001f >=
				Timings->second[iClipIndex].fSourceStartSeconds + fSourceDurationSeconds ||
			!Client::CActionPresentationTimeline::Resolve_CueWallOffset(
				Timings->second,
				iClipIndex,
				static_cast<f32_t>(Cue.iStartMs) * 0.001f,
				0u,
				fCueStartWallSeconds) ||
			fCueStartWallSeconds * 1000.f >= static_cast<f32_t>(Cue.iStageDurationMs))
		{
			OutputDebugStringA(
				("[Client][Valtan] pattern Sound cue source start rejected: " + Cue.strOccurrenceId + "\n").c_str());
			++iRejectedCueCount;
			continue;
		}

		if (VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy && !Timings->second[iClipIndex].bLoop)
		{
			OutputDebugStringA(("[Client][Valtan] each_loop pattern Sound cue references a non-loop clip: " +
								Cue.strOccurrenceId + "\n")
								   .c_str());
			++iRejectedCueCount;
			continue;
		}

		Staged[Cue.strActionId].push_back(Cue);
	}

	if (0u != iRejectedCueCount)
	{
		OutputDebugStringA(("[Client][Valtan] pattern Sound cues: " + to_string(iRejectedCueCount) +
							" cue(s) isolated individually, remaining cues still loaded.\n")
							   .c_str());
	}

	for (auto& [ActionId, Cues] : Staged)
	{
		sort(Cues.begin(), Cues.end(), Compare_CueTime<VALTAN_PATTERN_SOUND_CUE>);
	}

	m_PatternSoundCuesByActionId = move(Staged);
	m_PatternSoundSourceReceipt = move(SourceReceipt);
	m_AttemptedPatternSoundOccurrenceKeys.clear();
	m_bPatternSoundCueScanAgeValid = false;
	m_fPatternSoundCueScanAgeSeconds = 0.f;
	Status = "Reloaded " + to_string(m_PatternSoundCuesByActionId.size()) +
			 " Valtan Pattern Sound action binding(s); isolated " + to_string(iRejectedCueCount) + " invalid cue(s).";

	return true;
}

// 호출 위치 · CValtan::Apply_NetworkState
// 현재 패턴 시계에 도달한 사운드 큐를 찾아 정해진 발생원에서 재생한다.
void CValtan::Spawn_DuePatternSoundCues(const f32_t fActionAgeSeconds)
{
	if (!m_isServerAuthoritative || !isfinite(fActionAgeSeconds) || fActionAgeSeconds < 0.f ||
		m_strServerPatternId.empty() || m_strServerActionId.empty() || 0u == m_iServerActionStartTick ||
		0u == m_iServerPatternSequence)
	{
		return;
	}

	const bool_t bHasPreviousActionAge =
		m_bPatternSoundCueScanAgeValid && m_fPatternSoundCueScanAgeSeconds <= fActionAgeSeconds + 0.00001f;
	const f32_t fPreviousActionAgeSeconds = m_fPatternSoundCueScanAgeSeconds;

	m_bPatternSoundCueScanAgeValid = true;
	m_fPatternSoundCueScanAgeSeconds = fActionAgeSeconds;

	const auto Found = m_PatternSoundCuesByActionId.find(m_strServerActionId);

	if (m_PatternSoundCuesByActionId.end() == Found)
	{
		return;
	}

	const auto Binding = m_PatternClipByActionId.find(m_strServerActionId);

	if (m_PatternClipByActionId.end() == Binding || Binding->second.empty())
	{
		return;
	}

	vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Timings;

	if (!Build_PatternTimeline(
			m_pBodyModelCom,
			span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(Binding->second.data(), Binding->second.size()),
			Timings))
	{
		return;
	}

	for (const VALTAN_PATTERN_SOUND_CUE& Cue : Found->second)
	{
		// 판단 1. 이번 순회가 찾는 패턴 ID는 m_strServerPatternId다. Cue.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Cue.strPatternId != m_strServerPatternId || Cue.iStageIndex != m_iServerPatternStageIndex)
		{
			continue;
		}

		const auto Clip =
			ranges::find(Binding->second, Cue.strClipOccurrenceId, &BOSS_PATTERN_ANIMATION_CLIP::strClipOccurrenceId);

		// 판단 2. Binding->second의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Binding->second.end() == Clip)
		{
			continue;
		}

		const size_t iClipIndex = static_cast<size_t>(Clip - Binding->second.begin());

		// 판단 3. iClipIndex를 Timings의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (iClipIndex >= Timings.size())
		{
			continue;
		}

		f32_t fFirstOccurrenceWallSeconds = 0.f;
		f32_t fSourceDurationSeconds = 0.f;
		f32_t fLoopWallDurationSeconds = 0.f;

		if (!Client::CActionPresentationTimeline::Resolve_ClipDuration(
				Timings[iClipIndex],
				fSourceDurationSeconds,
				fLoopWallDurationSeconds) ||
			!Client::CActionPresentationTimeline::Resolve_CueWallOffset(
				Timings,
				iClipIndex,
				static_cast<f32_t>(Cue.iStartMs) * 0.001f,
				0u,
				fFirstOccurrenceWallSeconds))
		{
			continue;
		}

		if (VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy && !Timings[iClipIndex].bLoop)
		{
			continue;
		}

		const vector<string>& Variants = Cue.ResolvedAssetIds;

		if (Variants.empty())
		{
			continue;
		}

		const uint32_t iPlaybackOffsetMs = Cue.bHasPlaybackOffset ? Cue.iPlaybackOffsetMs : 0u;
		uint32_t iMaximumDurationMs = 0u;

		for (const auto& AssetId : Variants)
		{
			uint32_t iAssetDurationMs = 0u;

			if (CGameInstance::Get().Get_SoundDurationMs(
					CRuntimeAssetRoot::Resolve(AssetId).wstring(),
					iAssetDurationMs) &&
				iAssetDurationMs > iPlaybackOffsetMs)
			{
				iMaximumDurationMs = (max)(iMaximumDurationMs, iAssetDurationMs - iPlaybackOffsetMs);
			}
		}

		if (Cue.bHasPlaybackDuration)
		{
			iMaximumDurationMs = (min)(iMaximumDurationMs, Cue.iPlaybackDurationMs);
		}

		if (!iMaximumDurationMs)
		{
			continue;
		}

		VALTAN_PATTERN_EFFECT_OCCURRENCE_SCAN_DESC ScanDesc;
		ScanDesc.fPreviousActionAgeSeconds = fPreviousActionAgeSeconds;
		ScanDesc.fCurrentActionAgeSeconds = fActionAgeSeconds;
		ScanDesc.fFirstOccurrenceWallSeconds = fFirstOccurrenceWallSeconds;
		ScanDesc.fLoopWallDurationSeconds = fLoopWallDurationSeconds;
		ScanDesc.fPlaybackRate = 1.f;
		ScanDesc.fLiveSourceDurationSeconds = iMaximumDurationMs * .001f;
		ScanDesc.bHasPreviousActionAge = bHasPreviousActionAge;
		ScanDesc.bEachLoop = VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy;
		vector<VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE> Samples;

		if (!Resolve_ValtanPatternEffectOccurrenceScan(ScanDesc, Samples))
		{
			continue;
		}

		if (Samples.empty())
		{
			continue;
		}

		for (const VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE& Sample : Samples)
		{
			const string AttemptKey = "valtan:action-start:" + to_string(m_iServerActionStartTick) +
									  "/sequence:" + to_string(m_iServerPatternSequence) +
									  "/stage:" + to_string(m_iServerPatternStageIndex) +
									  "/cue:" + Cue.strOccurrenceId + "/loop:" + to_string(Sample.iLoopEpoch);

			// 판단 4. m_AttemptedPatternSoundOccurrenceKeys의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을
			// 검사한다.
			if (!m_AttemptedPatternSoundOccurrenceKeys.insert(AttemptKey).second)
			{
				continue;
			}

			const size_t iVariant = Variants.size() == 1u ? 0u : (static_cast<size_t>(rand()) % Variants.size());
			const filesystem::path SoundPath = CRuntimeAssetRoot::Resolve(Variants[iVariant]);
			uint32_t iAssetDurationMs = 0u;

			if (!CGameInstance::Get().Get_SoundDurationMs(SoundPath.wstring(), iAssetDurationMs))
			{
				continue;
			}

			const uint32_t iOffsetMs = Cue.bHasPlaybackOffset ? Cue.iPlaybackOffsetMs : 0u;
			const uint32_t iEndMs = Cue.bHasPlaybackDuration
										? (min)(iAssetDurationMs, iOffsetMs + Cue.iPlaybackDurationMs)
										: iAssetDurationMs;
			const uint32_t iAgeMs = iOffsetMs + static_cast<uint32_t>(Sample.fInitialSampleSeconds * 1000.f);

			if (iAgeMs < iEndMs)
			{
				CGameInstance::Get().Play_SoundCue(SoundPath.wstring(), 1.f, iAgeMs, false, 1.f, iEndMs);
			}
		}
	}
}

// Reload_PatternPresentationAuthoring으로 발탄 패턴의 연출 저작 데이터를 다시 읽는다. 실패하면 상태 문자열을 디버그 출력에 남긴다.
void CValtan::Load_CombatObjectSoundCues()
{
	string status;

	if (!Reload_PatternPresentationAuthoring(status))
	{
		OutputDebugStringA(("[Client][Valtan] combat-object Sound cues isolated: " + status + "\n").c_str());
	}
}

// 승인된 제품 데이터를 기준으로 전투 오브젝트 사운드 큐를 다시 읽는다.
bool_t CValtan::Reload_CombatObjectSoundCues_WhileAdmitted(string& status)
{
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT document;

	// 판단 1. staged.reserve도 document를 사용하므로 먼저 Load_Source의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CValtanCombatObjectSoundCueDocument::Load_Source(document, status))
	{
		return false;
	}

	unordered_map<string, VALTAN_COMBAT_OBJECT_SOUND_CUE> staged;
	staged.reserve(document.Cues.size());

	for (const VALTAN_COMBAT_OBJECT_SOUND_CUE& cue : document.Cues)
	{
		const string& sourceId = cue.strHitId.empty() ? cue.strPresentationEventId : cue.strHitId;
		const string key = Make_CombatObjectSoundSourceKey(cue.strCombatObjectArchetypeId, sourceId);

		// 판단 2. staged의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!staged.emplace(key, cue).second)
		{
			status = "Duplicate combat-object Sound source: " + cue.strBindingId;
			return false;
		}
	}

	m_CombatObjectSoundCuesBySource = move(staged);
	status = "Reloaded " + to_string(m_CombatObjectSoundCuesBySource.size()) + " combat-object Sound binding(s).";

	return true;
}

// Reload_PatternPresentationAuthoring으로 발탄 패턴의 연출 저작 데이터를 다시 읽는다. 실패하면 상태 문자열을 디버그 출력에 남긴다.
void CValtan::Load_PatternShakeCues()
{
	string Status;

	if (!Reload_PatternPresentationAuthoring(Status))
	{
		OutputDebugStringA(("[Client][Valtan] pattern Shake cues isolated: " + Status + "\n").c_str());
	}
}

bool_t CValtan::Reload_PatternShakeCues_WhileAdmitted(string& Status)
{
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT Document;

	if (!CValtanPatternShakeCueDocument::Load_Source(Document, Status))
	{
		return false;
	}

	unordered_map<string, vector<VALTAN_PATTERN_SHAKE_CUE>> Staged;
	unordered_map<string, vector<Client::ACTION_PRESENTATION_CLIP_TIMING>> TimingsByAction;

	/* Load_PatternSoundCues와 같이 잘못된 카메라 흔들림 큐만 제외하고 나머지는 계속 읽는다. */
	size_t iRejectedCueCount = 0u;

	for (const VALTAN_PATTERN_SHAKE_CUE& Cue : Document.Cues)
	{
		const auto Binding = m_PatternClipByActionId.find(Cue.strActionId);

		// 판단 1. m_PatternClipByActionId의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (m_PatternClipByActionId.end() == Binding)
		{
			OutputDebugStringA(
				("[Client][Valtan] pattern Shake cue action binding rejected: " + Cue.strOccurrenceId + "\n").c_str());
			++iRejectedCueCount;
			continue;
		}

		const auto Clip =
			ranges::find(Binding->second, Cue.strClipOccurrenceId, &BOSS_PATTERN_ANIMATION_CLIP::strClipOccurrenceId);

		if (Binding->second.end() == Clip)
		{
			OutputDebugStringA(
				("[Client][Valtan] pattern Shake cue clip occurrence rejected: " + Cue.strOccurrenceId + "\n").c_str());
			++iRejectedCueCount;
			continue;
		}

		auto Timings = TimingsByAction.find(Cue.strActionId);

		if (TimingsByAction.end() == Timings)
		{
			vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Built;

			if (!Build_PatternTimeline(
					m_pBodyModelCom,
					span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(Binding->second.data(), Binding->second.size()),
					Built))
			{
				OutputDebugStringA(
					("[Client][Valtan] pattern Shake cue timeline rejected: " + Cue.strOccurrenceId + "\n").c_str());
				++iRejectedCueCount;
				continue;
			}

			Timings = TimingsByAction.emplace(Cue.strActionId, move(Built)).first;
		}

		const size_t iClipIndex = static_cast<size_t>(Clip - Binding->second.begin());
		f32_t fSourceDurationSeconds = 0.f;
		f32_t fWallDurationSeconds = 0.f;
		f32_t fCueStartWallSeconds = 0.f;

		// 판단 2. iClipIndex를 Timings->second의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (iClipIndex >= Timings->second.size() ||
			!Client::CActionPresentationTimeline::Resolve_ClipDuration(
				Timings->second[iClipIndex],
				fSourceDurationSeconds,
				fWallDurationSeconds) ||
			static_cast<f32_t>(Cue.iStartMs) * 0.001f >=
				Timings->second[iClipIndex].fSourceStartSeconds + fSourceDurationSeconds ||
			!Client::CActionPresentationTimeline::Resolve_CueWallOffset(
				Timings->second,
				iClipIndex,
				static_cast<f32_t>(Cue.iStartMs) * 0.001f,
				0u,
				fCueStartWallSeconds) ||
			fCueStartWallSeconds * 1000.f >= static_cast<f32_t>(Cue.iStageDurationMs))
		{
			OutputDebugStringA(
				("[Client][Valtan] pattern Shake cue source start rejected: " + Cue.strOccurrenceId + "\n").c_str());
			++iRejectedCueCount;
			continue;
		}

		if (VALTAN_PATTERN_SHAKE_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy && !Timings->second[iClipIndex].bLoop)
		{
			OutputDebugStringA(("[Client][Valtan] each_loop pattern Shake cue references a non-loop clip: " +
								Cue.strOccurrenceId + "\n")
								   .c_str());
			++iRejectedCueCount;
			continue;
		}

		Staged[Cue.strActionId].push_back(Cue);
	}

	if (0u != iRejectedCueCount)
	{
		OutputDebugStringA(("[Client][Valtan] pattern Shake cues: " + to_string(iRejectedCueCount) +
							" cue(s) isolated individually, remaining cues still loaded.\n")
							   .c_str());
	}

	for (auto& [ActionId, Cues] : Staged)
	{
		sort(Cues.begin(), Cues.end(), Compare_CueTime<VALTAN_PATTERN_SHAKE_CUE>);
	}

	m_PatternShakeCuesByActionId = move(Staged);
	m_AttemptedPatternShakeOccurrenceKeys.clear();
	m_bPatternShakeCueScanAgeValid = false;
	m_fPatternShakeCueScanAgeSeconds = 0.f;
	Status = "Reloaded " + to_string(m_PatternShakeCuesByActionId.size()) +
			 " Valtan Pattern Shake action binding(s); isolated " + to_string(iRejectedCueCount) + " invalid cue(s).";

	return true;
}

// 호출 위치 · CValtan::Apply_NetworkState
void CValtan::Spawn_DuePatternShakeCues(const f32_t fActionAgeSeconds)
{
	if (!m_isServerAuthoritative || !isfinite(fActionAgeSeconds) || fActionAgeSeconds < 0.f ||
		m_strServerPatternId.empty() || m_strServerActionId.empty() || 0u == m_iServerActionStartTick ||
		0u == m_iServerPatternSequence)
	{
		return;
	}

	const bool_t bHasPreviousActionAge =
		m_bPatternShakeCueScanAgeValid && m_fPatternShakeCueScanAgeSeconds <= fActionAgeSeconds + 0.00001f;
	const f32_t fPreviousActionAgeSeconds = m_fPatternShakeCueScanAgeSeconds;

	m_bPatternShakeCueScanAgeValid = true;
	m_fPatternShakeCueScanAgeSeconds = fActionAgeSeconds;

	const auto Found = m_PatternShakeCuesByActionId.find(m_strServerActionId);

	if (m_PatternShakeCuesByActionId.end() == Found)
	{
		return;
	}

	const auto Binding = m_PatternClipByActionId.find(m_strServerActionId);

	if (m_PatternClipByActionId.end() == Binding || Binding->second.empty())
	{
		return;
	}

	vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Timings;

	if (!Build_PatternTimeline(
			m_pBodyModelCom,
			span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(Binding->second.data(), Binding->second.size()),
			Timings))
	{
		return;
	}

	for (const VALTAN_PATTERN_SHAKE_CUE& Cue : Found->second)
	{
		// 판단 1. 이번 순회가 찾는 패턴 ID는 m_strServerPatternId다. Cue.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Cue.strPatternId != m_strServerPatternId || Cue.iStageIndex != m_iServerPatternStageIndex)
		{
			continue;
		}

		const auto Clip =
			ranges::find(Binding->second, Cue.strClipOccurrenceId, &BOSS_PATTERN_ANIMATION_CLIP::strClipOccurrenceId);

		// 판단 2. Binding->second의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Binding->second.end() == Clip)
		{
			continue;
		}

		const size_t iClipIndex = static_cast<size_t>(Clip - Binding->second.begin());

		// 판단 3. iClipIndex를 Timings의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (iClipIndex >= Timings.size())
		{
			continue;
		}

		f32_t fFirstOccurrenceWallSeconds = 0.f;
		f32_t fSourceDurationSeconds = 0.f;
		f32_t fLoopWallDurationSeconds = 0.f;

		if (!Client::CActionPresentationTimeline::Resolve_ClipDuration(
				Timings[iClipIndex],
				fSourceDurationSeconds,
				fLoopWallDurationSeconds) ||
			!Client::CActionPresentationTimeline::Resolve_CueWallOffset(
				Timings,
				iClipIndex,
				static_cast<f32_t>(Cue.iStartMs) * 0.001f,
				0u,
				fFirstOccurrenceWallSeconds))
		{
			continue;
		}

		if (VALTAN_PATTERN_SHAKE_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy && !Timings[iClipIndex].bLoop)
		{
			continue;
		}

		VALTAN_PATTERN_EFFECT_OCCURRENCE_SCAN_DESC ScanDesc;
		ScanDesc.fPreviousActionAgeSeconds = fPreviousActionAgeSeconds;
		ScanDesc.fCurrentActionAgeSeconds = fActionAgeSeconds;
		ScanDesc.fFirstOccurrenceWallSeconds = fFirstOccurrenceWallSeconds;
		ScanDesc.fLoopWallDurationSeconds = fLoopWallDurationSeconds;
		ScanDesc.fPlaybackRate = Timings[iClipIndex].fPlayRate;
		ScanDesc.fLiveSourceDurationSeconds = Cue.Spec.fDurationSeconds * Timings[iClipIndex].fPlayRate;
		ScanDesc.bHasPreviousActionAge = bHasPreviousActionAge;
		ScanDesc.bEachLoop = VALTAN_PATTERN_SHAKE_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy;
		vector<VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE> Samples;

		if (!Resolve_ValtanPatternEffectOccurrenceScan(ScanDesc, Samples))
		{
			continue;
		}

		if (Samples.empty())
		{
			continue;
		}

		for (const VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE& Sample : Samples)
		{
			const string AttemptKey = "valtan:shake:action-start:" + to_string(m_iServerActionStartTick) +
									  "/sequence:" + to_string(m_iServerPatternSequence) +
									  "/stage:" + to_string(m_iServerPatternStageIndex) +
									  "/cue:" + Cue.strOccurrenceId + "/loop:" + to_string(Sample.iLoopEpoch);

			// 판단 4. m_AttemptedPatternShakeOccurrenceKeys의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을
			// 검사한다.
			if (!m_AttemptedPatternShakeOccurrenceKeys.insert(AttemptKey).second)
			{
				continue;
			}

			/* 카메라 흔들림은 실제 경과시간으로 재생한다. 늦게 받은 스냅샷은 이미 흐른 시점부터 합류한다. */
			Client::CCameraShakeService::Trigger(
				Cue.Spec,
				(max)(0.f, fActionAgeSeconds - Sample.fOccurrenceWallSeconds));
		}
	}
}

// 호출 위치 · CValtan::Begin_NetworkDeathPresentation
void CValtan::Update_RaidBgm(
	const LostArk::Shared::WORLD_ENTITY_ACTION action, const string_view patternId, const string_view actionId)
{
	if (!m_isRaidBgmEnabled)
	{
		return;
	}

	const bool_t isEntrancePattern = VALTAN_ENTRANCE_PATTERN_ID == patternId;
	const bool_t isCinematicEntrancePattern =
		VALTAN_CINEMATIC_ENTRANCE_PATTERN_ID == patternId || VALTAN_IDLE_CINEMATIC_ENTRANCE_PATTERN_ID == patternId;
	const bool_t isGhostTransition = VALTAN_GHOST_TRANSITION_PATTERN_ID == patternId;
	const bool_t isGhostPhaseEdge = isGhostTransition && VALTAN_GHOST_PHASE_ACTION_ID == actionId;

	if (LostArk::Shared::WORLD_ENTITY_ACTION::DEAD == action || patternId == "VALTAN_GHOST_DEATH_AUDITION")
	{
		Transition_RaidBgm(RAID_BGM_STATE::M09_DEATH);
		return;
	}

	if (isGhostPhaseEdge)
	{
		Transition_RaidBgm(RAID_BGM_STATE::M08_GHOST_PHASE);
		return;
	}

	if (isGhostTransition)
	{
		if (RAID_BGM_STATE::M08_GHOST_PHASE != m_eRaidBgmState)
		{
			Transition_RaidBgm(RAID_BGM_STATE::M07_GHOST_TRANSITION);
		}

		return;
	}

	/* 패킷에서 마지막 전환 Stage가 빠져도 M07을 벗어났다면
	서버의 14줄 전환이 끝난 상태다. 곧바로 M08로 이어간다. */
	// 판단 1. RAID_BGM_STATE::M07_GHOST_TRANSITION 상태에 들어온 경우의 동작은 Transition_RaidBgm 호출로 처리한다.
	if (RAID_BGM_STATE::M07_GHOST_TRANSITION == m_eRaidBgmState)
	{
		Transition_RaidBgm(RAID_BGM_STATE::M08_GHOST_PHASE);
		return;
	}

	// 판단 2. SCENE06A의 Matinee53은 원본 시각 0에서 M05를 시작한다.
	// 뒤이은 회오리까지 같은 음악 소유권을 유지하고 M06으로 한 번만 전환한다.
	if (isCinematicEntrancePattern)
	{
		Transition_RaidBgm(RAID_BGM_STATE::M05_INTRO);
		return;
	}

	if (isEntrancePattern)
	{
		m_hasObservedEntrancePattern = true;
		Transition_RaidBgm(RAID_BGM_STATE::M05_INTRO);
		return;
	}

	// 길이가 정해진 사망 시험은 저작된 끝 시각에 카메라와 조작권을 반환한다.
	// 일반 phase 음악을 다시 시작하기 전에 M09 원본 Stop의 페이드를 끝까지 재생한다.
	if (m_eRaidBgmState == RAID_BGM_STATE::M09_DEATH && m_fRaidBgmNaturalTailRemainingSeconds > 0.f)
	{
		return;
	}

	if (RAID_BGM_STATE::NONE == m_eRaidBgmState || RAID_BGM_STATE::M09_DEATH == m_eRaidBgmState)
	{
		/* 입장 보스가 IDLE로 대기하는 동안은 M05를 시작하지
		않는다. 입장 연출의 정확한 시작은 앞서 확인한
		진입 패턴이다. 첫 스냅샷이 IDLE이 아니면 연출 뒤에
		합류했거나 시험이 1페이즈 안에서 시작한 경우다. */
		if (LostArk::Shared::WORLD_ENTITY_ACTION::IDLE != action)
		{
			m_hasObservedEntrancePattern = false;
			Transition_RaidBgm(RAID_BGM_STATE::M06_PHASE_ONE);
		}

		return;
	}

	/* M05는 입장 회오리 끝까지 유지한다. 서버가 일반
	패턴을 고르기 전의 IDLE 경계를 포함해 입장 이후 첫
	승인 스냅샷에서 M06을 시작한다. */
	if (RAID_BGM_STATE::M05_INTRO == m_eRaidBgmState &&
		(m_hasObservedEntrancePattern || LostArk::Shared::WORLD_ENTITY_ACTION::IDLE != action))
	{
		Transition_RaidBgm(RAID_BGM_STATE::M06_PHASE_ONE);
	}
}

// 호출 위치 · CValtan::Update_RaidBgm
void CValtan::Transition_RaidBgm(const RAID_BGM_STATE nextState)
{
	if (!m_isRaidBgmEnabled || m_eRaidBgmState == nextState)
	{
		return;
	}

	const wchar_t* pAssetId = nullptr;
	bool_t bLoop = false;

	switch (nextState)
	{
	case RAID_BGM_STATE::M05_INTRO:
		pAssetId = VALTAN_BGM_M05_ASSET_ID;
		break;
	case RAID_BGM_STATE::M06_PHASE_ONE:
		pAssetId = VALTAN_BGM_M06_ASSET_ID;
		bLoop = true;
		break;
	case RAID_BGM_STATE::M07_GHOST_TRANSITION:
		pAssetId = VALTAN_BGM_M07_ASSET_ID;
		break;
	case RAID_BGM_STATE::M08_GHOST_PHASE:
		pAssetId = VALTAN_BGM_M08_ASSET_ID;
		bLoop = true;
		break;
	case RAID_BGM_STATE::M09_DEATH:
		pAssetId = VALTAN_BGM_M09_ASSET_ID;
		break;
	case RAID_BGM_STATE::NONE:
		CGameInstance::Get().Stop_Music();
		m_eRaidBgmState = nextState;
		return;
	default:
		return;
	}

	// 판단 1. 새 보스가 음악을 점유하면 이전 보스의 사망 연출이 끝나도 새 음악을 멈추지 않는다.
	if (0u == ++g_iRaidBgmOwnershipGeneration)
	{
		++g_iRaidBgmOwnershipGeneration;
	}

	m_iRaidBgmOwnershipGeneration = g_iRaidBgmOwnershipGeneration;
	/* 로컬 WAV가 없어도 서버 스냅샷의 음악 상태
	전환은 기록한다. 다음 30Hz 스냅샷마다 같은
	파일을 다시 읽는 일을 막는다. */
	m_eRaidBgmState = nextState;
	m_fRaidBgmNaturalTailRemainingSeconds = 0.f;

	const filesystem::path MusicPath = CRuntimeAssetRoot::Resolve(pAssetId);

	if (MusicPath.empty() || !filesystem::is_regular_file(MusicPath) ||
		FAILED(CGameInstance::Get().Play_Music(MusicPath.wstring(), 1.f, bLoop)))
	{
#ifdef _DEBUG
		OutputDebugStringA(
			"[Client][Valtan] raid BGM transition was isolated because the "
			"runtime WAV could not be played.\n");
#endif
	}
	else if (nextState == RAID_BGM_STATE::M09_DEATH)
	{
		uint32_t durationMs = 0u;

		if (CGameInstance::Get().Get_SoundDurationMs(MusicPath.wstring(), durationMs))
		{
			m_fRaidBgmNaturalTailRemainingSeconds = durationMs * .001f;
		}
	}
}

NS_END
