#include "imgui.h"
#include "Client_StdDefines.h"
#include "Animation_Tool_Internal.h"
#include "ValtanBossTool.h"
#include "BalanceTool.h"
#include "ActionPresentationTimeline.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "Level_ValtanArena.h"
#include "Model.h"
#include "SoundCueCatalog.h"
#include "Valtan.h"
#include <charconv>
#include <cerrno>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <io.h>

NS_BEGIN(Client)

// m_bValtanPatternSoundCuesReady 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
bool_t CAnimation_Tool::Ensure_ValtanCompositionPatternSounds(string& strOutStatus)
{
	if (!m_bValtanPatternSoundCuesReady)
	{
		(void)Reload_ValtanPatternSoundCues();
	}

	strOutStatus = m_strValtanPatternSoundCueStatus;

	return m_bValtanPatternSoundCuesReady;
}

// 발탄 패턴 음향 큐를 다시 읽고 그 결과 상태를 strOutStatus에 전달한다.
bool_t CAnimation_Tool::Reload_ValtanCompositionPatternSounds(string& strOutStatus)
{
	const bool_t bReloaded = Reload_ValtanPatternSoundCues();
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return bReloaded;
}

// 미저장 음향 초안이 있었는지 기록한 뒤 원본 재로드 결과와 폐기 여부를 상태에 전달한다.
bool_t CAnimation_Tool::Discard_ValtanCompositionPatternSoundDraftAndReload(string& strOutStatus)
{
	const bool_t bDiscardedDraft = m_bValtanPatternSoundCuesDirty;

	if (!Reload_ValtanPatternSoundCues())
	{
		strOutStatus = m_strValtanPatternSoundCueStatus;
		return false;
	}

	m_strValtanPatternSoundCueStatus =
		bDiscardedDraft ? "Discarded the unsaved Pattern Sound composition draft and reloaded the physical owner."
						: "Reloaded the Pattern Sound composition owner; no draft required discard.";
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return true;
}

// m_pValtanBossTool가 null인 경우 false를 반환한다. m_pValtanBossTool에 Can_CommitPatternSoundGeneration를 전달한다. 이 단계에 사용하는 인자는 strOutStatus이다.
bool_t CAnimation_Tool::Can_CommitValtanCompositionPatternSoundGeneration(string& strOutStatus)
{
	// 판단 1. m_pValtanBossTool의 멤버 Can_CommitPatternSoundGeneration에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pValtanBossTool)
	{
		strOutStatus = "Pattern Sound Save/Load requires Valtan Boss Tool to be available.";
		return false;
	}

	return m_pValtanBossTool->Can_CommitPatternSoundGeneration(strOutStatus);
}

// Can_CommitValtanCompositionPatternSoundGeneration에서 strOutStatus를 먼저 확인한다.
bool_t CAnimation_Tool::Retry_ValtanCompositionPatternSoundRuntimeApply(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus)
{
	// 판단 1. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
	if (!Can_CommitValtanCompositionPatternSoundGeneration(strOutStatus))
	{
		return false;
	}

	if (!ExpectedRevision.Is_Valid())
	{
		m_bValtanPatternSoundRuntimeApplyReady = false;
		m_ValtanPatternSoundRuntimeAppliedRevision = {};
		strOutStatus =
			"Pattern Sound runtime apply rejected because Valtan Boss Tool supplied no valid expected Pattern revision.";
		return false;
	}

	if (m_bValtanPatternSoundCuesDirty)
	{
		strOutStatus = "Pattern Sound runtime apply is blocked by an unsaved Sound owner draft.";
		return false;
	}

	if (!Reload_ValtanPatternSoundCues())
	{
		m_bValtanPatternSoundRuntimeApplyReady = false;
		m_ValtanPatternSoundRuntimeAppliedRevision = {};
		strOutStatus = m_strValtanPatternSoundCueStatus;
		return false;
	}

	string ApplyStatus;
	const bool_t bApplied = Apply_ValtanCompositionPatternSoundsToActiveConsumers(ExpectedRevision, ApplyStatus);

	m_strValtanPatternSoundCueStatus =
		bApplied
			? "Pattern Sound source rejoined and applied to every active consumer at exact Server revision " +
				  LostArk::Shared::Format_GameplayDataRevision(ExpectedRevision) + ". " + ApplyStatus
			: "Pattern Sound source rejoined, but one or more active consumers preserved their previous cache. Complete Play/Restart remain blocked until Retry Apply succeeds or the Arena is re-entered. " +
				  ApplyStatus;
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return bApplied;
}

bool_t CAnimation_Tool::Is_ValtanCompositionPatternSoundRuntimeReady(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus) const
{
	// 판단 1. ExpectedRevision가 유효하지 않은 경우 false를 반환한다.
	if (!ExpectedRevision.Is_Valid())
	{
		strOutStatus = "Pattern Sound runtime apply requires one valid Server-active Pattern revision.";
		return false;
	}

	if (m_bValtanPatternSoundCuesDirty)
	{
		strOutStatus = "Pattern Sound playback is blocked by an unsaved Sound owner draft.";
		return false;
	}

	if (!m_bValtanPatternSoundRuntimeApplyReady || m_ValtanPatternSoundRuntimeAppliedRevision != ExpectedRevision)
	{
		strOutStatus =
			m_strValtanPatternSoundCueStatus.empty()
				? "Pattern Sound active-consumer apply is pending for the exact Server-active Pattern revision."
				: m_strValtanPatternSoundCueStatus;
		return false;
	}

	strOutStatus = "Pattern Sound consumers are pinned to Server revision " +
				   LostArk::Shared::Format_GameplayDataRevision(ExpectedRevision) + ".";

	return true;
}

// 정확한 저장 리비전 확인 전에 기존 패턴 음향의 런타임 적용 확인을 폐기하고 사유를 기록한다.
void CAnimation_Tool::Invalidate_ValtanCompositionPatternSoundRuntimeApply(const string& strStatus)
{
	m_bValtanPatternSoundRuntimeApplyReady = false;
	m_ValtanPatternSoundRuntimeAppliedRevision = {};
	m_strValtanPatternSoundCueStatus =
		strStatus.empty() ? "Pattern Sound runtime receipt was invalidated before exact revision commit." : strStatus;
}

// 직접 호출 · CAnimation_Tool::Rebuild_ValtanPatternPreviewSounds(Animation_Tool_ValtanPlayback.cpp)
// m_bValtanPatternSoundCuesDirty 값을 인자 bOutDirty에 기록한다.
const Client::VALTAN_PATTERN_SOUND_CUE_DOCUMENT* CAnimation_Tool::Get_ValtanCompositionPatternSoundDraft(
	bool_t& bOutDirty, string& strOutStatus) const
{
	bOutDirty = m_bValtanPatternSoundCuesDirty;
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return m_bValtanPatternSoundCuesReady ? &m_ValtanPatternSoundCues : nullptr;
}

// Event 항목을 Admitted 끝에 추가해 수집한 순서를 보존한다.
vector<string> CAnimation_Tool::Collect_ValtanCompositionPatternSoundEvents() const
{
	const vector<string> AllEvents = CSoundCueCatalog::Collect_EventNames("Valtan");
	vector<string> Admitted;
	Admitted.reserve(AllEvents.size());

	// 판단 1. Admitted에 넣을 값은 AllEvents의 각 항목에서 가져온다.
	for (const string& Event : AllEvents)
	{
		if (IsValtanSoundAuthoringCandidate(Event))
		{
			Admitted.push_back(Event);
		}
	}

	return Admitted;
}

// Occurrence.strClipName를 키로 Durations에서 대응 항목을 찾는다.
bool_t CAnimation_Tool::Resolve_ValtanCompositionPatternSoundWindow(
	const VALTAN_STAGE_VIEW& Stage,
	const string& strClipOccurrenceId,
	uint32_t& iOutMinimumStartMs,
	uint32_t& iOutMaximumStartMs,
	bool_t& bOutLoop,
	string& strOutStatus) const
{
	const auto Clip = std::ranges::find(
		Stage.ClipOccurrences,
		strClipOccurrenceId,
		&VALTAN_CLIP_OCCURRENCE_VIEW::strClipOccurrenceId);

	if (Stage.ClipOccurrences.end() == Clip || 0u == Stage.iDurationMs)
	{
		strOutStatus = "Pattern Sound occurrence does not resolve one admitted clip/stage wall.";
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = Resolve_Model();

	if (nullptr == pModel)
	{
		m_ValtanPatternSoundDurationModel.reset();
		m_ValtanPatternSoundClipDurations.clear();
	}
	else if (m_ValtanPatternSoundDurationModel.lock() != pModel)
	{
		m_ValtanPatternSoundClipDurations = CollectModelClipSourceDurationSeconds(pModel);
		m_ValtanPatternSoundDurationModel = pModel;
	}

	const unordered_map<string, f32_t>& Durations = m_ValtanPatternSoundClipDurations;

	// 판단 1. Durations에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (Durations.empty())
	{
		strOutStatus = "Pattern Sound timing edit requires the admitted Valtan model source durations.";
		return false;
	}

	vector<ACTION_PRESENTATION_CLIP_TIMING> Timings;
	Timings.reserve(Stage.ClipOccurrences.size());

	// 판단 2. Timings에 넣을 값은 Stage.ClipOccurrences의 각 항목에서 가져온다.
	for (const VALTAN_CLIP_OCCURRENCE_VIEW& Occurrence : Stage.ClipOccurrences)
	{
		const auto Duration = Durations.find(Occurrence.strClipName);

		// 판단 2-1. Durations의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Durations.end() == Duration)
		{
			strOutStatus = "Pattern Sound timing edit is missing model clip: " + Occurrence.strClipName + ".";
			return false;
		}

		ACTION_PRESENTATION_CLIP_TIMING Timing{
			Duration->second,
			Occurrence.iPlayMs,
			Occurrence.fPlayRate,
			Occurrence.bLoop,
			static_cast<f32_t>(Occurrence.iSourceStartMs) * 0.001f};
		f32_t fSourceDurationSeconds = 0.f;
		f32_t fWallDurationSeconds = 0.f;

		// 판단 2-2. Timings.push_back도 Timing를 사용하므로 먼저 Resolve_ClipDuration의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CActionPresentationTimeline::Resolve_ClipDuration(Timing, fSourceDurationSeconds, fWallDurationSeconds))
		{
			strOutStatus =
				"Pattern Sound timing edit rejected invalid clip timing: " + Occurrence.strClipOccurrenceId + ".";
			return false;
		}

		Timings.push_back(Timing);
	}

	const size_t iClipIndex = static_cast<size_t>(Clip - Stage.ClipOccurrences.begin());
	f32_t fResolvedSourceDurationSeconds = 0.f;
	f32_t fResolvedWallDurationSeconds = 0.f;
	f32_t fClipStageWallStartSeconds = 0.f;

	if (!CActionPresentationTimeline::Resolve_ClipDuration(
			Timings[iClipIndex],
			fResolvedSourceDurationSeconds,
			fResolvedWallDurationSeconds) ||
		!CActionPresentationTimeline::Resolve_CueWallOffset(
			Timings,
			iClipIndex,
			Timings[iClipIndex].fSourceStartSeconds,
			0u,
			fClipStageWallStartSeconds))
	{
		strOutStatus = "Pattern Sound timing edit could not resolve the clip on the Stage wall.";
		return false;
	}

	const f64_t fRemainingStageWallSeconds =
		(std::max)(0.0, static_cast<f64_t>(Stage.iDurationMs) * 0.001 - static_cast<f64_t>(fClipStageWallStartSeconds));
	const f64_t fResolvedSourceEndSeconds =
		static_cast<f64_t>(Clip->iSourceStartMs) * 0.001 + static_cast<f64_t>(fResolvedSourceDurationSeconds);
	const f64_t fStageSourceEndSeconds = static_cast<f64_t>(Clip->iSourceStartMs) * 0.001 +
										 fRemainingStageWallSeconds * static_cast<f64_t>(Clip->fPlayRate);
	const f64_t fEffectiveSourceEndMilliseconds =
		1000.0 * (std::min)(fResolvedSourceEndSeconds, fStageSourceEndSeconds);

	// 판단 3. fEffectiveSourceEndMilliseconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fEffectiveSourceEndMilliseconds) ||
		fEffectiveSourceEndMilliseconds <= static_cast<f64_t>(Clip->iSourceStartMs))
	{
		strOutStatus = "Pattern Sound timing edit has no source sample inside the Stage wall.";
		return false;
	}

	const uint64_t iSourceEndExclusiveMs = static_cast<uint64_t>(std::ceil(fEffectiveSourceEndMilliseconds));

	if (iSourceEndExclusiveMs <= Clip->iSourceStartMs)
	{
		strOutStatus = "Pattern Sound timing edit resolved an empty source window.";
		return false;
	}

	iOutMinimumStartMs = Clip->iSourceStartMs;
	iOutMaximumStartMs = static_cast<uint32_t>(
		(std::min)(iSourceEndExclusiveMs - 1u, static_cast<uint64_t>((numeric_limits<uint32_t>::max)())));
	bOutLoop = Clip->bLoop;
	strOutStatus = "Resolved Pattern Sound source window " + std::to_string(iOutMinimumStartMs) + ".." +
				   std::to_string(iOutMaximumStartMs) + " ms.";

	return true;
}

// Can_CommitValtanCompositionPatternSoundGeneration에서 strOutStatus를 먼저 확인한다.
bool_t CAnimation_Tool::Apply_ValtanCompositionPatternSoundsToActiveConsumers(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus)
{
	// 판단 1. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
	if (!Can_CommitValtanCompositionPatternSoundGeneration(strOutStatus))
	{
		return false;
	}

	if (!ExpectedRevision.Is_Valid())
	{
		m_bValtanPatternSoundRuntimeApplyReady = false;
		m_ValtanPatternSoundRuntimeAppliedRevision = {};
		strOutStatus = "Pattern Sound consumer reload requires one valid revision receipt from Valtan Boss Tool.";
		return false;
	}

	string ArenaStatus =
		"No active Valtan Arena; Server Pattern playback admission cannot be established until the primary replicated Valtan consumer exists.";
	bool_t bArenaReloaded = false;

	if (CLevel_ValtanArena* const pArena = CLevel_ValtanArena::Get_Active())
	{
		bArenaReloaded = pArena->Reload_PrimaryValtanPresentationAuthoring(ExpectedRevision, ArenaStatus);
	}

	string PreviewStatus = "No Development preview Valtan is active.";
	bool_t bPreviewReloaded = true;

	if (const shared_ptr<CValtan> Boss = CAnimationTargetService::Resolve_Boss())
	{
		bPreviewReloaded = Boss->Reload_PatternPresentationAuthoring(PreviewStatus);

		if (!bPreviewReloaded)
		{
			PreviewStatus = "Development preview reload rejected: " + PreviewStatus;
		}
	}

	m_bValtanPatternSoundRuntimeApplyReady = bArenaReloaded && bPreviewReloaded;
	m_ValtanPatternSoundRuntimeAppliedRevision =
		m_bValtanPatternSoundRuntimeApplyReady ? ExpectedRevision : LostArk::Shared::GameplayDataRevision{};
	strOutStatus =
		(bArenaReloaded ? ArenaStatus : "ACTIVE ARENA RELOAD REJECTED: " + ArenaStatus) + " " + PreviewStatus +
		" Consumer reload receipt is provisional until Valtan Boss Tool revalidates the exact Server revision.";

	return m_bValtanPatternSoundRuntimeApplyReady;
}

static bool Has_SameSoundTimeline(
	const VALTAN_CLIP_OCCURRENCE_VIEW& Baseline, const VALTAN_CLIP_OCCURRENCE_VIEW& Candidate)
{
	return Baseline.strClipOccurrenceId == Candidate.strClipOccurrenceId &&
		   Baseline.strClipName == Candidate.strClipName && Baseline.strMappingBasis == Candidate.strMappingBasis &&
		   Baseline.iSourceStartMs == Candidate.iSourceStartMs && Baseline.iPlayMs == Candidate.iPlayMs &&
		   Baseline.fPlayRate == Candidate.fPlayRate && Baseline.bLoop == Candidate.bLoop;
}

// m_bValtanPatternSoundCuesReady 조건이 꺼진 경우 false를 반환한다. strStageId, strPatternId, strActionId, iDurationMs 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
bool_t CAnimation_Tool::Validate_ValtanCompositionPatternSoundStageDependencies(
	const VALTAN_PATTERN_VIEW& BaselinePattern,
	const VALTAN_STAGE_VIEW& BaselineStage,
	const VALTAN_STAGE_VIEW& CandidateStage,
	string& strOutStatus) const
{
	if (!m_bValtanPatternSoundCuesReady)
	{
		strOutStatus =
			"Pattern/Animation mutation requires the admitted Pattern Sound source before dependency validation.";
		return false;
	}

	if (BaselinePattern.strPatternId.empty() || BaselineStage.strStageId.empty() ||
		BaselineStage.strStageId != CandidateStage.strStageId)
	{
		strOutStatus =
			"Pattern Sound dependency admission requires one exact baseline/candidate Pattern and Stage identity.";
		return false;
	}

	vector<const VALTAN_PATTERN_SOUND_CUE*> Rows;

	// 판단 1. Rows에 넣을 값은 m_ValtanPatternSoundCues.Cues의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_SOUND_CUE& Cue : m_ValtanPatternSoundCues.Cues)
	{
		if (Cue.strPatternId == BaselinePattern.strPatternId && Cue.strStageId == BaselineStage.strStageId)
		{
			Rows.push_back(&Cue);
		}
	}

	/* Do not manufacture a model requirement for a Stage that owns no Sound
	   dependency.  The loaded source inventory above is still mandatory so an
	   unavailable owner cannot be mistaken for an empty Stage. */
	// 판단 2. Rows에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Rows.empty())
	{
		strOutStatus = "No Pattern Sound dependency is attached to this Stage.";
		return true;
	}

	const bool_t bValidateTimingWindow =
		BaselineStage.strActionId != CandidateStage.strActionId ||
		BaselineStage.iDurationMs != CandidateStage.iDurationMs ||
		BaselineStage.ClipOccurrences.size() != CandidateStage.ClipOccurrences.size() ||
		!std::equal(
			BaselineStage.ClipOccurrences.begin(),
			BaselineStage.ClipOccurrences.end(),
			CandidateStage.ClipOccurrences.begin(),
			Has_SameSoundTimeline);

	for (const VALTAN_PATTERN_SOUND_CUE* const pCue : Rows)
	{
		const VALTAN_PATTERN_SOUND_CUE& Cue = *pCue;

		if (Cue.strActionId != BaselineStage.strActionId || Cue.strActionId != CandidateStage.strActionId)
		{
			strOutStatus =
				"Pattern Sound row no longer resolves the exact Pattern/Stage/action tuple: " + Cue.strOccurrenceId +
				".";
			return false;
		}

		const size_t iBaselineClipCount = static_cast<size_t>(std::ranges::count(
			BaselineStage.ClipOccurrences,
			Cue.strClipOccurrenceId,
			&VALTAN_CLIP_OCCURRENCE_VIEW::strClipOccurrenceId));
		const size_t iCandidateClipCount = static_cast<size_t>(std::ranges::count(
			CandidateStage.ClipOccurrences,
			Cue.strClipOccurrenceId,
			&VALTAN_CLIP_OCCURRENCE_VIEW::strClipOccurrenceId));
		const auto BaselineClip = std::ranges::find(
			BaselineStage.ClipOccurrences,
			Cue.strClipOccurrenceId,
			&VALTAN_CLIP_OCCURRENCE_VIEW::strClipOccurrenceId);
		const auto CandidateClip = std::ranges::find(
			CandidateStage.ClipOccurrences,
			Cue.strClipOccurrenceId,
			&VALTAN_CLIP_OCCURRENCE_VIEW::strClipOccurrenceId);

		if (1u != iBaselineClipCount || 1u != iCandidateClipCount ||
			BaselineStage.ClipOccurrences.end() == BaselineClip ||
			CandidateStage.ClipOccurrences.end() == CandidateClip)
		{
			strOutStatus =
				"Pattern Sound row would dangle or become ambiguous because its clipOccurrenceId does not resolve exactly once: " +
				Cue.strClipOccurrenceId + ".";
			return false;
		}

		if (BaselineClip->strClipName != CandidateClip->strClipName &&
			"PROJECT_AUTHORED" != CandidateClip->strMappingBasis)
		{
			strOutStatus =
				"Pattern Sound-qualified clipOccurrenceId can change its resource only through an explicit PROJECT_AUTHORED slot replacement: " +
				Cue.strClipOccurrenceId + ".";
			return false;
		}

		/* Canonical Save must preserve exact owner/action/occurrence identity for
		   every Sound row, including legacy rows.  A pre-existing timing debt in
		   an otherwise unchanged Stage is not re-admitted here: strict source
		   window admission is required only when this save changes a field that
		   can affect the Sound wall clock.  Direct Stage mutations that alter
		   those fields therefore cannot create or extend that debt. */
		if (!bValidateTimingWindow)
		{
			continue;
		}

		uint32_t iMinimumStartMs = 0u;
		uint32_t iMaximumStartMs = 0u;
		bool_t bLoop = false;

		if (!Resolve_ValtanCompositionPatternSoundWindow(
				CandidateStage,
				Cue.strClipOccurrenceId,
				iMinimumStartMs,
				iMaximumStartMs,
				bLoop,
				strOutStatus))
		{
			strOutStatus = "Pattern Sound dependency timing rejected " + Cue.strOccurrenceId + ": " + strOutStatus;
			return false;
		}

		if (Cue.iStartMs < iMinimumStartMs || Cue.iStartMs > iMaximumStartMs ||
			(VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy && !bLoop))
		{
			strOutStatus =
				"Pattern Sound row is outside the candidate clip/Stage window or keeps each_loop on a non-loop clip: " +
				Cue.strOccurrenceId + ".";
			return false;
		}
	}

	strOutStatus =
		"Validated " + std::to_string(Rows.size()) + " Pattern Sound dependency row(s) against the candidate Stage" +
		(bValidateTimingWindow ? " with strict timing admission." : "; unchanged timing debt was not expanded.");

	return true;
}

static bool_t Find_UniqueSoundPattern(
	const vector<VALTAN_PATTERN_VIEW>& Patterns, const string& strPatternId, const VALTAN_PATTERN_VIEW*& pOutPattern)
{
	pOutPattern = nullptr;

	// 판단 1. 순회 중 조건을 만족한 항목은 false로 반환한다. 항목을 찾지 못했을 때 호출자가 받는 값은 nullptr != pOutPattern이다.
	for (const VALTAN_PATTERN_VIEW& Pattern : Patterns)
	{
		// 판단 1-1. 이번 순회가 찾는 패턴 ID는 strPatternId다. Pattern.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Pattern.strPatternId != strPatternId)
		{
			continue;
		}

		if (nullptr != pOutPattern)
		{
			return false;
		}

		pOutPattern = &Pattern;
	}

	return nullptr != pOutPattern;
}

static bool_t Find_UniqueSoundStage(
	const VALTAN_PATTERN_VIEW& Pattern, const string& strStageId, const VALTAN_STAGE_VIEW*& pOutStage)
{
	pOutStage = nullptr;

	// 판단 1. 순회 중 조건을 만족한 항목은 false로 반환한다. 항목을 찾지 못했을 때 호출자가 받는 값은 nullptr != pOutStage이다.
	for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
	{
		// 판단 1-1. 이번 순회의 ID 기준은 strStageId이다. Stage.strStageId 값이 다르면 이 항목을 건너뛴다.
		if (Stage.strStageId != strStageId)
		{
			continue;
		}

		if (nullptr != pOutStage)
		{
			return false;
		}

		pOutStage = &Stage;
	}

	return nullptr != pOutStage;
}

// m_bValtanPatternSoundCuesReady 조건이 꺼진 경우 false를 반환한다. 입력 BaselinePatterns와 Cue.strPatternId, pBaselinePattern를 FindUniquePattern에 전달한다.
bool_t CAnimation_Tool::Validate_ValtanCompositionPatternSoundGraphDependencies(
	const vector<VALTAN_PATTERN_VIEW>& BaselinePatterns,
	const vector<VALTAN_PATTERN_VIEW>& CandidatePatterns,
	string& strOutStatus) const
{
	if (!m_bValtanPatternSoundCuesReady)
	{
		strOutStatus = "Canonical Save requires the admitted Pattern Sound source before dependency validation.";
		return false;
	}

	// 판단 1. m_ValtanPatternSoundCues.Cues에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_ValtanPatternSoundCues.Cues.empty())
	{
		strOutStatus = "The admitted Pattern Sound source has no dependency rows.";
		return true;
	}

	unordered_set<string> ValidatedStages;

	for (const VALTAN_PATTERN_SOUND_CUE& Cue : m_ValtanPatternSoundCues.Cues)
	{
		const string StageKey = Cue.strPatternId + "/" + Cue.strStageId;

		// 판단 2. ValidatedStages의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (!ValidatedStages.insert(StageKey).second)
		{
			continue;
		}

		const VALTAN_PATTERN_VIEW* pBaselinePattern = nullptr;
		const VALTAN_PATTERN_VIEW* pCandidatePattern = nullptr;
		const VALTAN_STAGE_VIEW* pBaselineStage = nullptr;
		const VALTAN_STAGE_VIEW* pCandidateStage = nullptr;

		if (!Find_UniqueSoundPattern(BaselinePatterns, Cue.strPatternId, pBaselinePattern) ||
			!Find_UniqueSoundPattern(CandidatePatterns, Cue.strPatternId, pCandidatePattern) ||
			!Find_UniqueSoundStage(*pBaselinePattern, Cue.strStageId, pBaselineStage) ||
			!Find_UniqueSoundStage(*pCandidatePattern, Cue.strStageId, pCandidateStage))
		{
			strOutStatus =
				"Pattern Sound dependency does not resolve exactly one candidate Pattern/Stage: " + StageKey + ".";
			return false;
		}

		if (!Validate_ValtanCompositionPatternSoundStageDependencies(
				*pBaselinePattern,
				*pBaselineStage,
				*pCandidateStage,
				strOutStatus))
		{
			return false;
		}
	}

	strOutStatus = "Validated all " + std::to_string(m_ValtanPatternSoundCues.Cues.size()) +
				   " Pattern Sound row(s) against the complete candidate Pattern graph.";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Apply_PatternSoundOccurrenceTiming(ValtanActionWorkbench.cpp)
// Staged의 내용을 m_ValtanPatternSoundCues로 이동해 보관한다. 입력 Stage와 iMinimumStartMs, iMaximumStartMs를 Resolve_ValtanCompositionPatternSoundWindow에 전달한다.
bool_t CAnimation_Tool::Patch_ValtanCompositionPatternSound(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const string& strOccurrenceId,
	const string& strSoundEvent,
	const uint32_t iStartMs,
	const VALTAN_PATTERN_SOUND_REPEAT_POLICY eRepeatPolicy,
	string& strOutStatus)
{
	const string StableOccurrenceId = strOccurrenceId;
	const string StableSoundEvent = strSoundEvent;
	string AuthoringRevision;
	string AuthoringStatus;
	bool_t bCanonicalDraftDirty = false;

	if (Is_ValtanCompositionPatternTransactionActive() || nullptr == m_pBalanceTool ||
		!m_pBalanceTool->Get_ValtanAuthoringState(AuthoringRevision, bCanonicalDraftDirty, AuthoringStatus))
	{
		strOutStatus =
			Is_ValtanCompositionPatternTransactionActive()
				? "Pattern Sound patch is blocked while Create New Pattern owns the Pattern dependency transaction."
				: "Pattern Sound patch requires an admitted Pattern/Animation source generation: " + AuthoringStatus;
		return false;
	}

	if (!m_bValtanPatternSoundCuesReady || StableOccurrenceId.empty() ||
		(eRepeatPolicy != VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE &&
		 eRepeatPolicy != VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP))
	{
		strOutStatus = "Pattern Sound patch requires one admitted stable occurrence.";
		return false;
	}

	const vector<string> Events = Collect_ValtanCompositionPatternSoundEvents();

	// 판단 1. Events의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Events.end() == std::find(Events.begin(), Events.end(), StableSoundEvent))
	{
		strOutStatus = "Pattern Sound patch rejected an event without admitted Valtan assets.";
		return false;
	}

	uint32_t iMinimumStartMs = 0u;
	uint32_t iMaximumStartMs = 0u;
	bool_t bLoop = false;
	auto Current = m_ValtanPatternSoundCues.Cues.begin();

	for (; Current != m_ValtanPatternSoundCues.Cues.end(); ++Current)
	{
		const auto& Cue = *Current;

		if (Cue.strOccurrenceId == StableOccurrenceId && Cue.strPatternId == Pattern.strPatternId &&
			Cue.strStageId == Stage.strStageId && Cue.strActionId == Stage.strActionId)
		{
			break;
		}
	}

	if (m_ValtanPatternSoundCues.Cues.end() == Current || !Resolve_ValtanCompositionPatternSoundWindow(
															  Stage,
															  Current->strClipOccurrenceId,
															  iMinimumStartMs,
															  iMaximumStartMs,
															  bLoop,
															  strOutStatus))
	{
		if (m_ValtanPatternSoundCues.Cues.end() == Current)
		{
			strOutStatus = "Pattern Sound patch did not resolve the exact selected tuple.";
		}

		return false;
	}

	if (iStartMs < iMinimumStartMs || iStartMs > iMaximumStartMs ||
		(VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP == eRepeatPolicy && !bLoop))
	{
		strOutStatus =
			"Pattern Sound patch is outside the model/Stage source window or requests each_loop on a non-loop clip.";
		return false;
	}

	VALTAN_PATTERN_SOUND_CUE_DOCUMENT Staged = m_ValtanPatternSoundCues;
	VALTAN_PATTERN_SOUND_CUE& Candidate =
		Staged.Cues[static_cast<size_t>(Current - m_ValtanPatternSoundCues.Cues.begin())];

	Candidate.strSoundEvent = StableSoundEvent;
	Candidate.strSoundBank = string(ValtanSoundBankForEvent(StableSoundEvent));
	Candidate.iStartMs = iStartMs;
	Candidate.eRepeatPolicy = eRepeatPolicy;

	if (Candidate == *Current)
	{
		strOutStatus = "Pattern Sound draft is unchanged.";
		return true;
	}

	m_ValtanPatternSoundCues = std::move(Staged);
	m_bValtanPatternSoundCuesDirty = true;
	++m_iValtanPatternSoundDraftGeneration;
	m_strValtanPatternSoundCueStatus = "UNSAVED Pattern Sound occurrence: " + StableOccurrenceId + ".";
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Apply_SoundTimelinePlacement(ValtanActionWorkbench.cpp)
// true 값을 m_bValtanPatternSoundCuesDirty에 기록한다. 입력 TargetStage와 strTargetClipOccurrenceId, iMinimumStartMs를 Resolve_ValtanCompositionPatternSoundWindow에 전달한다.
bool_t CAnimation_Tool::Patch_ValtanCompositionPatternSoundPlacement(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& SourceStage,
	const VALTAN_STAGE_VIEW& TargetStage,
	const string& strOccurrenceId,
	const string& strTargetClipOccurrenceId,
	const uint32_t iStartMs,
	const uint32_t iPlaybackOffsetMs,
	const optional<uint32_t> iPlaybackDurationMs,
	const VALTAN_PATTERN_SOUND_REPEAT_POLICY eRepeatPolicy,
	string& strOutStatus)
{
	string AuthoringRevision, AuthoringStatus;
	bool_t bCanonicalDraftDirty = false;

	if (Is_ValtanCompositionPatternTransactionActive() || !m_pBalanceTool ||
		!m_pBalanceTool->Get_ValtanAuthoringState(AuthoringRevision, bCanonicalDraftDirty, AuthoringStatus) ||
		!m_bValtanPatternSoundCuesReady)
	{
		strOutStatus = "Pattern Sound placement requires the admitted authoring draft: " + AuthoringStatus;
		return false;
	}

	auto Current = m_ValtanPatternSoundCues.Cues.begin();

	for (; Current != m_ValtanPatternSoundCues.Cues.end(); ++Current)
	{
		const auto& Cue = *Current;

		if (Cue.strOccurrenceId == strOccurrenceId && Cue.strPatternId == Pattern.strPatternId &&
			Cue.strStageId == SourceStage.strStageId && Cue.strActionId == SourceStage.strActionId)
		{
			break;
		}
	}

	auto Target = Pattern.Stages.begin();

	for (; Target != Pattern.Stages.end(); ++Target)
	{
		const auto& Stage = *Target;

		if (Stage.strStageId == TargetStage.strStageId && Stage.strActionId == TargetStage.strActionId)
		{
			break;
		}
	}

	uint32_t iMinimumStartMs = 0u, iMaximumStartMs = 0u;
	bool_t bLoop = false;

	// 판단 1. m_ValtanPatternSoundCues.Cues의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Current == m_ValtanPatternSoundCues.Cues.end() || Target == Pattern.Stages.end() ||
		iPlaybackOffsetMs > 600000u ||
		(iPlaybackDurationMs && (!*iPlaybackDurationMs || *iPlaybackDurationMs > 600000u)) ||
		(eRepeatPolicy != VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE &&
		 eRepeatPolicy != VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP) ||
		!Resolve_ValtanCompositionPatternSoundWindow(
			TargetStage,
			strTargetClipOccurrenceId,
			iMinimumStartMs,
			iMaximumStartMs,
			bLoop,
			strOutStatus) ||
		iStartMs < iMinimumStartMs || iStartMs > iMaximumStartMs ||
		(eRepeatPolicy == VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP && !bLoop))
	{
		strOutStatus =
			"Pattern Sound placement rejected an invalid selected row, target clip, playback range, or source clock.";
		return false;
	}

	VALTAN_PATTERN_SOUND_CUE Candidate = *Current;
	Candidate.strStageId = TargetStage.strStageId;
	Candidate.strActionId = TargetStage.strActionId;
	Candidate.strClipOccurrenceId = strTargetClipOccurrenceId;
	Candidate.iStartMs = iStartMs;
	Candidate.iStageDurationMs = TargetStage.iDurationMs;
	Candidate.iStageIndex = static_cast<uint32_t>(Target - Pattern.Stages.begin());
	Candidate.eRepeatPolicy = eRepeatPolicy;
	Candidate.bHasPlaybackOffset = true;
	Candidate.iPlaybackOffsetMs = iPlaybackOffsetMs;
	Candidate.bHasPlaybackDuration = iPlaybackDurationMs.has_value();
	Candidate.iPlaybackDurationMs = iPlaybackDurationMs.value_or(0u);

	if (Candidate == *Current)
	{
		strOutStatus = "Pattern Sound placement is unchanged.";
		return true;
	}

	*Current = std::move(Candidate);
	m_bValtanPatternSoundCuesDirty = true;
	++m_iValtanPatternSoundDraftGeneration;
	m_strValtanPatternSoundCueStatus = "UNSAVED Pattern Sound placement: " + strOccurrenceId + ".";
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return true;
}

// document 값을 m_ValtanPatternSoundCues에 기록한다. 입력 status를 Ensure_ValtanCompositionPatternSounds에 전달한다.
bool_t CAnimation_Tool::Restore_ValtanCompositionSoundHistory(
	const VALTAN_PATTERN_SOUND_CUE_DOCUMENT& document, string& status)
{
	if (Is_ValtanCompositionPatternTransactionActive() || !Can_CommitValtanCompositionPatternSoundGeneration(status) ||
		!Ensure_ValtanCompositionPatternSounds(status))
	{
		return false;
	}

	string bytes;

	// 판단 1. m_ValtanPatternSoundCues 갱신에 필요한 document의 조건을 먼저 확인한다.
	// !CValtanPatternSoundCueDocument::Serialize_TransactionCandidate(document, bytes, status)인 경우에는
	// false를 반환한다.
	if (!CValtanPatternSoundCueDocument::Serialize_TransactionCandidate(document, bytes, status))
	{
		return false;
	}

	string currentBytes;

	if (CValtanPatternSoundCueDocument::Serialize_TransactionCandidate(
			m_ValtanPatternSoundCues,
			currentBytes,
			status) &&
		currentBytes == bytes)
	{
		return true;
	}

	m_ValtanPatternSoundCues = document;
	m_bValtanPatternSoundCuesDirty = bytes != m_strValtanPatternSoundCueBaselineSourceBytes;
	++m_iValtanPatternSoundDraftGeneration;
	m_bValtanPatternSoundRuntimeApplyReady = false;
	m_ValtanPatternSoundRuntimeAppliedRevision = {};

	return true;
}

void CAnimation_Tool::Restore_PatternSoundDraft(
	const VALTAN_PATTERN_SOUND_CUE_DOCUMENT& PreviousDraft, bool_t bPreviousDirty, const string& strOutStatus)
{
	m_ValtanPatternSoundCues = PreviousDraft;
	m_bValtanPatternSoundCuesDirty = bPreviousDirty;
	++m_iValtanPatternSoundDraftGeneration;
	m_strValtanPatternSoundCueStatus = strOutStatus;
}

// Ensure_ValtanCompositionPatternSounds(strOutStatus) 검사를 통과하지 못한 경우 false를 반환한다. 입력 strOutStatus를 Ensure_ValtanCompositionPatternSounds에 전달한다.
bool_t CAnimation_Tool::Apply_ValtanCompositionPatternSoundDraftTransaction(
	const function<bool(string&)>& Mutation, string& strOutStatus)
{
	if (!Mutation)
	{
		strOutStatus = "Pattern Sound transaction requires a mutation.";
		return false;
	}

	// 판단 1. Restore_PatternSoundDraft 호출은 Ensure_ValtanCompositionPatternSounds 단계를 통과한 뒤에 실행한다. 앞 단계가
	// 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Ensure_ValtanCompositionPatternSounds(strOutStatus))
	{
		return false;
	}

	const auto PreviousDraft = m_ValtanPatternSoundCues;
	const bool_t bPreviousDirty = m_bValtanPatternSoundCuesDirty;

	try
	{
		if (Mutation(strOutStatus))
		{
			return true;
		}
	}
	catch (...)
	{
		Restore_PatternSoundDraft(PreviousDraft, bPreviousDirty, strOutStatus);
		throw;
	}

	Restore_PatternSoundDraft(PreviousDraft, bPreviousDirty, strOutStatus);

	return false;
}

// 직접 호출 · CValtanActionWorkbench::Apply_CompositionTransfer(ValtanActionWorkbench.cpp)
// Staged의 내용을 m_ValtanPatternSoundCues로 이동해 보관한다. 입력 Stage와 strClipOccurrenceId, iMinimumStartMs를 Resolve_ValtanCompositionPatternSoundWindow에 전달한다.
bool_t CAnimation_Tool::Add_ValtanCompositionPatternSound(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const string& strClipOccurrenceId,
	const string& strSoundEvent,
	const uint32_t iStartMs,
	const VALTAN_PATTERN_SOUND_REPEAT_POLICY eRepeatPolicy,
	VALTAN_PATTERN_SOUND_CUE_ROW_ID& OutCreatedRowId,
	string& strOutStatus,
	const optional<uint32_t> iPlaybackOffsetMs,
	const optional<uint32_t> iPlaybackDurationMs)
{
	string AuthoringRevision;
	string AuthoringStatus;
	bool_t bCanonicalDraftDirty = false;

	if (Is_ValtanCompositionPatternTransactionActive() || nullptr == m_pBalanceTool ||
		!m_pBalanceTool->Get_ValtanAuthoringState(AuthoringRevision, bCanonicalDraftDirty, AuthoringStatus))
	{
		strOutStatus =
			Is_ValtanCompositionPatternTransactionActive()
				? "Pattern Sound Add is blocked while Create New Pattern owns the Pattern dependency transaction."
				: "Pattern Sound Add requires an admitted Pattern/Animation source generation: " + AuthoringStatus;
		return false;
	}

	if (!m_bValtanPatternSoundCuesReady || Pattern.strPatternId.empty() || Stage.strStageId.empty() ||
		Stage.strActionId.empty() || strClipOccurrenceId.empty() ||
		(eRepeatPolicy != VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE &&
		 eRepeatPolicy != VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP))
	{
		strOutStatus = "Pattern Sound Add requires one admitted Pattern/Stage/clip occurrence.";
		return false;
	}

	const vector<string> Events = Collect_ValtanCompositionPatternSoundEvents();

	if (Events.end() == std::find(Events.begin(), Events.end(), strSoundEvent))
	{
		strOutStatus = "Pattern Sound Add rejected an event without admitted Valtan assets.";
		return false;
	}

	uint32_t iMinimumStartMs = 0u;
	uint32_t iMaximumStartMs = 0u;
	bool_t bLoop = false;

	// 판단 1. Row.strPatternId 갱신은 Resolve_ValtanCompositionPatternSoundWindow 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면
	// 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Resolve_ValtanCompositionPatternSoundWindow(
			Stage,
			strClipOccurrenceId,
			iMinimumStartMs,
			iMaximumStartMs,
			bLoop,
			strOutStatus))
	{
		return false;
	}

	if (iStartMs < iMinimumStartMs || iStartMs > iMaximumStartMs ||
		(VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP == eRepeatPolicy && !bLoop))
	{
		strOutStatus =
			"Pattern Sound Add is outside the selected clip source window or requests each_loop on a non-loop clip.";
		return false;
	}

	VALTAN_PATTERN_SOUND_CUE_ADD_ROW Row;
	Row.strPatternId = Pattern.strPatternId;
	Row.strStageId = Stage.strStageId;
	Row.strActionId = Stage.strActionId;
	Row.strClipOccurrenceId = strClipOccurrenceId;
	Row.strSoundEvent = strSoundEvent;
	Row.strSoundBank = string(ValtanSoundBankForEvent(strSoundEvent));
	Row.eRepeatPolicy = eRepeatPolicy;
	Row.iStartMs = iStartMs;
	Row.bHasPlaybackOffset = iPlaybackOffsetMs.has_value();
	Row.iPlaybackOffsetMs = iPlaybackOffsetMs.value_or(0u);
	Row.bHasPlaybackDuration = iPlaybackDurationMs.has_value();
	Row.iPlaybackDurationMs = iPlaybackDurationMs.value_or(0u);

	const unordered_map<string, f32_t> Durations = CollectModelClipSourceDurationSeconds(Resolve_Model());
	VALTAN_PATTERN_SOUND_CUE_DOCUMENT Staged = m_ValtanPatternSoundCues;
	VALTAN_PATTERN_SOUND_CUE_ROW_ID CreatedRowId;
	string AddStatus;

	if (!CValtanPatternSoundCueDocument::Add_AuthoringRow(Staged, Row, Durations, CreatedRowId, AddStatus))
	{
		strOutStatus = "Pattern Sound Add rejected; admitted draft preserved: " + AddStatus;
		return false;
	}

	m_ValtanPatternSoundCues = std::move(Staged);
	m_bValtanPatternSoundCuesDirty = true;
	++m_iValtanPatternSoundDraftGeneration;
	OutCreatedRowId = CreatedRowId;
	m_strValtanPatternSoundCueStatus = "UNSAVED Pattern Sound row added: " + CreatedRowId.strBindingId + " / " +
									   CreatedRowId.strOccurrenceId + ". " + AddStatus;
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return true;
}

// m_bValtanPatternSoundCuesReady 조건이 꺼진 경우 false를 반환한다. Staged의 내용을 m_ValtanPatternSoundCues로 이동해 보관한다. 입력 RowId와 Staged, RemoveStatus를 CValtanPatternSoundCueDocument::Remove_AuthoringRow에 전달한다.
bool_t CAnimation_Tool::Remove_ValtanCompositionPatternSound(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const VALTAN_PATTERN_SOUND_CUE_ROW_ID& RowId,
	string& strOutStatus)
{
	string AuthoringRevision;
	string AuthoringStatus;
	bool_t bCanonicalDraftDirty = false;

	if (Is_ValtanCompositionPatternTransactionActive() || nullptr == m_pBalanceTool ||
		!m_pBalanceTool->Get_ValtanAuthoringState(AuthoringRevision, bCanonicalDraftDirty, AuthoringStatus))
	{
		strOutStatus =
			Is_ValtanCompositionPatternTransactionActive()
				? "Pattern Sound Remove is blocked while Create New Pattern owns the Pattern dependency transaction."
				: "Pattern Sound Remove requires an admitted Pattern/Animation source generation: " + AuthoringStatus;
		return false;
	}

	if (!m_bValtanPatternSoundCuesReady)
	{
		strOutStatus = "Pattern Sound Remove requires the admitted typed source draft.";
		return false;
	}

	auto Exact = m_ValtanPatternSoundCues.Cues.begin();

	for (; Exact != m_ValtanPatternSoundCues.Cues.end(); ++Exact)
	{
		const auto& Cue = *Exact;

		if (Cue.strBindingId == RowId.strBindingId && Cue.strOccurrenceId == RowId.strOccurrenceId &&
			Cue.strPatternId == Pattern.strPatternId && Cue.strStageId == Stage.strStageId &&
			Cue.strActionId == Stage.strActionId)
		{
			break;
		}
	}

	if (m_ValtanPatternSoundCues.Cues.end() == Exact)
	{
		strOutStatus = "Pattern Sound Remove did not resolve the exact selected Pattern/Stage row.";
		return false;
	}

	VALTAN_PATTERN_SOUND_CUE_DOCUMENT Staged = m_ValtanPatternSoundCues;
	string RemoveStatus;

	// 판단 1. m_ValtanPatternSoundCues 갱신에 필요한 RowId의 조건을 먼저 확인한다.
	// !CValtanPatternSoundCueDocument::Remove_AuthoringRow(Staged, RowId, RemoveStatus)인 경우에는 false를
	// 반환한다.
	if (!CValtanPatternSoundCueDocument::Remove_AuthoringRow(Staged, RowId, RemoveStatus))
	{
		strOutStatus = "Pattern Sound Remove rejected; admitted draft preserved: " + RemoveStatus;
		return false;
	}

	m_ValtanPatternSoundCues = std::move(Staged);
	m_bValtanPatternSoundCuesDirty = true;
	++m_iValtanPatternSoundDraftGeneration;
	m_strValtanPatternSoundCueStatus = "UNSAVED Pattern Sound row removed: " + RowId.strBindingId + " / " +
									   RowId.strOccurrenceId + ". " + RemoveStatus;
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return true;
}

// Rows가 비어 있는 경우 true를 반환한다. Staged의 내용을 m_ValtanPatternSoundCues로 이동해 보관한다. Rows의 size 결과를 iOutRemovedRowCount에 기록한다.
bool_t CAnimation_Tool::Stage_ValtanCompositionPatternSoundCascadeForAnimationDelete(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const string& strClipOccurrenceId,
	VALTAN_PATTERN_SOUND_CUE_DOCUMENT& OutPreviousDraft,
	bool_t& bOutPreviousDirty,
	uint64_t& iOutMutationGeneration,
	size_t& iOutRemovedRowCount,
	string& strOutStatus)
{
	OutPreviousDraft = {};
	bOutPreviousDirty = false;
	iOutMutationGeneration = m_iValtanPatternSoundDraftGeneration;
	iOutRemovedRowCount = 0u;

	if (Is_ValtanCompositionPatternTransactionActive() || !m_bValtanPatternSoundCuesReady ||
		Pattern.strPatternId.empty() || Stage.strStageId.empty() || Stage.strActionId.empty() ||
		strClipOccurrenceId.empty())
	{
		strOutStatus =
			"Animation Delete Sound cascade requires one admitted Pattern/Stage/occurrence and an idle Create transaction.";
		return false;
	}

	OutPreviousDraft = m_ValtanPatternSoundCues;
	bOutPreviousDirty = m_bValtanPatternSoundCuesDirty;
	VALTAN_PATTERN_SOUND_CUE_DOCUMENT Staged = m_ValtanPatternSoundCues;
	vector<VALTAN_PATTERN_SOUND_CUE_ROW_ID> Rows;

	// 판단 1. Rows에 넣을 값은 Staged.Cues의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_SOUND_CUE& Cue : Staged.Cues)
	{
		// 판단 1-1. 이번 순회가 찾는 패턴 ID는 Pattern다. Cue.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Cue.strPatternId != Pattern.strPatternId || Cue.strStageId != Stage.strStageId ||
			Cue.strActionId != Stage.strActionId || Cue.strClipOccurrenceId != strClipOccurrenceId)
		{
			continue;
		}

		Rows.push_back({Cue.strBindingId, Cue.strOccurrenceId});
	}

	// 판단 2. Rows에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Rows.empty())
	{
		strOutStatus = "The selected Animation occurrence has no exact Pattern Sound dependency.";
		return true;
	}

	for (const VALTAN_PATTERN_SOUND_CUE_ROW_ID& Row : Rows)
	{
		string RemoveStatus;

		if (!CValtanPatternSoundCueDocument::Remove_AuthoringRow(Staged, Row, RemoveStatus))
		{
			strOutStatus = "Animation Delete Sound cascade was rejected before either owner changed: " + RemoveStatus;
			return false;
		}
	}

	m_ValtanPatternSoundCues = std::move(Staged);
	m_bValtanPatternSoundCuesDirty = true;
	++m_iValtanPatternSoundDraftGeneration;
	iOutMutationGeneration = m_iValtanPatternSoundDraftGeneration;
	iOutRemovedRowCount = Rows.size();
	m_strValtanPatternSoundCueStatus = "UNSAVED cascade: removed " + std::to_string(Rows.size()) +
									   " Pattern Sound row(s) linked to Animation occurrence " + strClipOccurrenceId +
									   ".";
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return true;
}

// 현재 직접 호출 지점은 확인되지 않았다. 인자로 받은 편집 세대가 현재 음향 초안 세대와 일치해야 연쇄 변경을 되돌린다.
bool_t CAnimation_Tool::Restore_ValtanCompositionPatternSoundCascade(
	const VALTAN_PATTERN_SOUND_CUE_DOCUMENT& PreviousDraft,
	const bool_t bPreviousDirty,
	const uint64_t iExpectedMutationGeneration,
	string& strOutStatus)
{
	// 판단 1. 이후 편집이 있으면 거부한다.
	if (m_iValtanPatternSoundDraftGeneration != iExpectedMutationGeneration)
	{
		strOutStatus = "Pattern Sound cascade rollback rejected a stale draft generation; reload before editing again.";
		return false;
	}

	m_ValtanPatternSoundCues = PreviousDraft;
	m_bValtanPatternSoundCuesDirty = bPreviousDirty;
	++m_iValtanPatternSoundDraftGeneration;
	m_strValtanPatternSoundCueStatus = "Pattern Sound draft rolled back with the rejected composition edit.";
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return true;
}

// m_bValtanPatternSoundCuesReady 조건이 꺼진 경우 false를 반환한다. m_iValtanPatternSoundDraftGeneration 값을 인자 iOutDraftGeneration에 기록한다. Read_BoundedFile에 DiskBytes, ReadStatus를 인자로 전달한다.
bool_t CAnimation_Tool::Prepare_ValtanCompositionPatternSoundSave(
	string& strOutBaselineBytes,
	string& strOutCandidateBytes,
	uint64_t& iOutDraftGeneration,
	bool_t& bOutDirty,
	string& strOutStatus) const
{
	strOutBaselineBytes.clear();
	strOutCandidateBytes.clear();
	iOutDraftGeneration = m_iValtanPatternSoundDraftGeneration;
	bOutDirty = m_bValtanPatternSoundCuesDirty;

	if (!m_bValtanPatternSoundCuesReady)
	{
		strOutStatus = "Pattern Sound data is not loaded.";
		return false;
	}

	if (!m_bValtanPatternSoundCuesDirty)
	{
		strOutStatus = "Pattern Sound owner has no staged Composition changes.";
		return true;
	}

	// 판단 1. strOutBaselineBytes 갱신에 필요한 m_strValtanPatternSoundCueBaselineSourceBytes의 조건을 먼저 확인한다.
	// m_strValtanPatternSoundCueBaselineSourceBytes.empty()인 경우에는 false를 반환한다.
	if (m_strValtanPatternSoundCueBaselineSourceBytes.empty())
	{
		strOutStatus = "Pattern Sound draft has no exact source baseline.";
		return false;
	}

	string DiskBytes;
	string ReadStatus;

	// 판단 2. strOutBaselineBytes 갱신은 Read_BoundedFile 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (!Read_BoundedFile(CValtanPatternSoundCueDocument::Resolve_Path(), 512u * 1024u, DiskBytes, ReadStatus) ||
		DiskBytes != m_strValtanPatternSoundCueBaselineSourceBytes)
	{
		strOutStatus =
			"Pattern Sound source changed after this Composition draft began; Load before saving. " + ReadStatus;
		return false;
	}

	if (!CValtanPatternSoundCueDocument::Serialize_TransactionCandidate(
			m_ValtanPatternSoundCues,
			strOutCandidateBytes,
			strOutStatus))
	{
		return false;
	}

	strOutBaselineBytes = m_strValtanPatternSoundCueBaselineSourceBytes;
	strOutStatus = "Prepared Pattern Sound for the rollback-safe Composition Save transaction.";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Accept_PendingSaveOwners(ValtanActionWorkbench_Publish.cpp)
// m_bValtanPatternSoundCuesDirty 조건이 꺼진 경우 또는 m_iValtanPatternSoundDraftGeneration 값이 iExpectedDraftGeneration와 다른 경우 false를 반환한다. Reopened의 내용을 m_ValtanPatternSoundCues로 이동해 보관한다.
bool_t CAnimation_Tool::Accept_ValtanCompositionPatternSoundSave(
	const uint64_t iExpectedDraftGeneration, const string& strExpectedCandidateBytes, string& strOutStatus)
{
	if (!m_bValtanPatternSoundCuesDirty || m_iValtanPatternSoundDraftGeneration != iExpectedDraftGeneration)
	{
		strOutStatus = "Pattern Sound draft changed while the Composition Save transaction was running.";
		return false;
	}

	// Stage index/duration are derived by placement/preview and are not saved.
	// Compare the immutable storage candidate, while retaining generation and
	// exact disk-byte checks, so a successful Save can accept its own draft.
	string CurrentCandidateBytes;

	if (!CValtanPatternSoundCueDocument::Serialize_TransactionCandidate(
			m_ValtanPatternSoundCues,
			CurrentCandidateBytes,
			strOutStatus) ||
		CurrentCandidateBytes != strExpectedCandidateBytes)
	{
		strOutStatus =
			"Pattern Sound authored fields changed while the Composition Save transaction was running. " + strOutStatus;
		return false;
	}

	VALTAN_PATTERN_SOUND_CUE_DOCUMENT Reopened;
	string ReopenedBytes;

	// 판단 1. m_ValtanPatternSoundCues 갱신은 Load_ForAuthoring 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!CValtanPatternSoundCueDocument::Load_ForAuthoring(Reopened, ReopenedBytes, strOutStatus) ||
		ReopenedBytes != strExpectedCandidateBytes)
	{
		strOutStatus =
			"The Composition transaction completed, but Pattern Sound did not reopen as the exact committed draft: " +
			strOutStatus;
		return false;
	}

	m_ValtanPatternSoundCues = std::move(Reopened);
	m_strValtanPatternSoundCueBaselineSourceBytes = std::move(ReopenedBytes);
	m_bValtanPatternSoundCuesDirty = false;
	++m_iValtanPatternSoundDraftGeneration;
	m_bValtanPatternSoundRuntimeApplyReady = false;
	m_ValtanPatternSoundRuntimeAppliedRevision = {};
	m_strValtanPatternSoundCueStatus = "Pattern Sound committed and reopened by the Composition Save transaction.";
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return true;
}

// Can_CommitValtanCompositionPatternSoundGeneration에서 strOutStatus를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CAnimation_Tool::Save_ValtanCompositionPatternSounds(string& strOutStatus)
{
	if (!Can_CommitValtanCompositionPatternSoundGeneration(strOutStatus))
	{
		return false;
	}

	string AuthoringRevision;
	string AuthoringStatus;
	bool_t bCanonicalDraftDirty = false;

	if (Is_ValtanCompositionPatternTransactionActive() || nullptr == m_pBalanceTool ||
		!m_pBalanceTool->Get_ValtanAuthoringState(AuthoringRevision, bCanonicalDraftDirty, AuthoringStatus) ||
		bCanonicalDraftDirty)
	{
		strOutStatus = Is_ValtanCompositionPatternTransactionActive()
						   ? "Finish Create New Pattern before saving Sound changes."
						   : "Save could not prepare the Pattern/Animation data: " + AuthoringStatus;
		return false;
	}

	if (!m_bValtanPatternSoundCuesReady)
	{
		strOutStatus = "Pattern Sound data is not loaded. Use Load and try again.";
		return false;
	}

	if (!m_bValtanPatternSoundCuesDirty)
	{
		strOutStatus = "Pattern Sound source has no staged changes.";
		return true;
	}

	const unordered_map<string, f32_t> Durations = CollectModelClipSourceDurationSeconds(Resolve_Model());
	string SaveStatus;

	// 판단 1. m_bValtanPatternSoundCuesDirty 갱신은 Save_Atomic 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!CValtanPatternSoundCueDocument::Save_Atomic(
			m_ValtanPatternSoundCues,
			Durations,
			m_strValtanPatternSoundCueBaselineSourceBytes,
			SaveStatus))
	{
		m_strValtanPatternSoundCueStatus =
			"Pattern Sound Save rejected; source and admitted draft were preserved: " + SaveStatus;
		strOutStatus = m_strValtanPatternSoundCueStatus;
		return false;
	}

	m_bValtanPatternSoundCuesDirty = false;

	const bool_t bDraftReloaded = Reload_ValtanPatternSoundCues();
	const string DraftStatus = m_strValtanPatternSoundCueStatus;

	if (!bDraftReloaded)
	{
		m_bValtanPatternSoundRuntimeApplyReady = false;
		m_ValtanPatternSoundRuntimeAppliedRevision = {};
	}

	m_strValtanPatternSoundCueStatus =
		"Pattern Sound saved and loaded. " + SaveStatus + " " +
		(bDraftReloaded ? DraftStatus : "The file was saved, but Workbench Load failed: " + DraftStatus);
	strOutStatus = m_strValtanPatternSoundCueStatus;

	return bDraftReloaded;
}

NS_END
