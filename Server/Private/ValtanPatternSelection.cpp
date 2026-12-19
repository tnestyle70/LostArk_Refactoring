// 체력 구간과 다음 패턴 선택을 담당한다.

#include "ValtanBrain.h"
#include "Server_Defines.h"
#include "BossCombatRuntime.h"
#include "Gameplay/CombatCollisionContract.h"
#include "Gameplay/EstherStrikeContract.h"
#include "Gameplay/KoukuTargetTracking.h"
#include "Gameplay/WorldCollisionContract.h"
#include "PlayerSkillSystem.h"
#include "ServerCombatHitRuntime.h"
#include "ServerCombatGeometry.h"
#include "ValtanPattern.h"

NS_BEGIN(LostArk::Server::ValtanPattern)

static bool Has_Window(
	const std::vector<BOSS_PATTERN_ROTATION_DEFINITION>& entries,
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern)
{
	for (const auto& rotation : entries)
	{
		if (rotation.Window.iGameplayPhase == boss.iPhase &&
			rotation.Window.iToHealthBar <= pattern.iTriggerHealthBar &&
			pattern.iTriggerHealthBar <= rotation.Window.iFromHealthBar)
		{
			return true;
		}
	}

	return false;
}

static bool Compare_TriggerHealthBar(const BOSS_PATTERN_DEFINITION* left, const BOSS_PATTERN_DEFINITION* right)
{
	if (left->iTriggerHealthBar != right->iTriggerHealthBar)
	{
		return left->iTriggerHealthBar > right->iTriggerHealthBar;
	}

	if (left->iTriggerOrder != right->iTriggerOrder)
	{
		return left->iTriggerOrder < right->iTriggerOrder;
	}

	return left->strPatternId < right->strPatternId;
}

// Update가 넘긴 현재 체력 줄과 이전 평가 기록으로 새 체력 기믹을 예약한다.
// 체력 경계 내림차순, trigger 순서, pattern ID 순으로 정렬하여 대기열 순서를 안정화한다.
// 정의 revision/세대가 유효하지 않거나 기록 상한을 넘으면 reset 필요 상태를 남긴다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
void QueueCrossedHealthBarPatterns(
	SERVER_WORLD_ENTITY& boss,
	const vector<BOSS_PATTERN_DEFINITION>& patterns,
	const uint32_t currentHealthBar,
	const LostArk::Shared::GameplayDataRevision& definitionRevision,
	const uint16_t definitionGenerationEpoch,
	const uint32_t serverTick,
	const BOSS_BATTLE_PREVIEW_DEFINITION* battlePreview)
{
	// 판단 1. 어느 게시 세대의 체력 기믹인지 식별할 수 없으면 예약을 중단하고 이력 재설정을 표시한다. 이미 실행한 기믹과 신규 정의를 같은 항목으로 기록하지 않는다.
	if (!definitionRevision.Is_Valid() || 0u == definitionGenerationEpoch)
	{
		boss.bMechanicLedgerRequiresReset = true;
		return;
	}

	const bool definitionGenerationChanged = 0u != boss.iLastHealthMechanicGenerationEpoch &&
											 boss.iLastHealthMechanicGenerationEpoch != definitionGenerationEpoch;
	vector<const BOSS_PATTERN_DEFINITION*> crossed;

	for (const BOSS_PATTERN_DEFINITION& pattern : patterns)
	{
		// 판단 2. PATTERN에서 읽은 선택 방식과 현재 phase가 일치해야 한다. 이미 예약한 패턴은 다시 넣지 않는다.
		if (pattern.eSelection != BOSS_PATTERN_SELECTION::HEALTH_BAR || boss.iPhase < pattern.iMinimumPhase ||
			boss.iPhase > pattern.iMaximumPhase)
		{
			continue;
		}

		if (FindMechanicOccurrence(boss, pattern.strPatternId) != nullptr)
		{
			continue;
		}

		if (battlePreview != nullptr)
		{
			// 판단 2-1. 미리보기는 입장 연출 중 지나간 HP도 회수한다. 최대 체력에서는 첫 피해를 기다린다.
			// 유령의 40줄로 체력이 바뀐 뒤 이전 130/115줄 기믹이 들어오지 않도록 현재 회전 구간만 허용한다.
			if (boss.iCurrentHp >= boss.iMaximumHp || !Has_Window(battlePreview->Rotations, boss, pattern))
			{
				continue;
			}
		}
		else if (!definitionGenerationChanged && boss.iLastEvaluatedHealthBar <= pattern.iTriggerHealthBar)
		{
			// 판단 2-2. 같은 게시 세대의 일반 전투에서 직전 HP가 이미 기준 이하면 이번 틱에 넘은 경계가 아니다.
			// 새 세대는 발동 HP가 달라질 수 있어 이전 정의로 평가한 줄 수를 사용하지 않는다.
			continue;
		}

		// 판단 3. 예를 들어 기준이 115줄이면 116 → 114도 통과한다. 아직 116줄이면 다음 평가를 기다린다.
		// 한 틱에 여러 경계를 통과할 수 있으므로 여기서 시작하지 않고 아래 정렬 후 발생 기록에 순서대로 넣는다.
		if (currentHealthBar > pattern.iTriggerHealthBar)
		{
			continue;
		}

		crossed.push_back(&pattern);
	}

	std::sort(crossed.begin(), crossed.end(), Compare_TriggerHealthBar);

	for (const BOSS_PATTERN_DEFINITION* pattern : crossed)
	{
		if (boss.MechanicOccurrences.size() >= CValtanBrain::MAX_MECHANIC_OCCURRENCE_COUNT)
		{
			boss.bMechanicLedgerRequiresReset = true;
			continue;
		}

		SERVER_BOSS_MECHANIC_OCCURRENCE occurrence{};
		occurrence.strPatternId = pattern->strPatternId;
		// 이번 체력 경계 평가에 사용한 Catalog revision을 실행 기록에 고정한다.
		// 현재 실행 중인 패턴의 revision과 새로 활성화된 정의 세대가 다를 수 있기 때문이다.
		occurrence.PinnedDefinitionRevision = definitionRevision;
		occurrence.iTriggerHealthBar = pattern->iTriggerHealthBar;
		occurrence.iQueuedTick = serverTick;
		boss.MechanicOccurrences.push_back(std::move(occurrence));
		boss.PendingPatternIds.push_back(pattern->strPatternId);
		boss.TriggeredPatternIds.push_back(pattern->strPatternId);
	}

	boss.iLastEvaluatedHealthBar = currentHealthBar;
	boss.iLastHealthMechanicGenerationEpoch = definitionGenerationEpoch;
}

// SelectNormalPattern의 tick/sequence 입력을 섞는다. 선택 과정을 trace 값으로 재현할 수 있다.
// 호출 · ValtanPattern::SelectNormalPattern
uint64_t MixDecisionRandom(uint64_t value)
{
	value ^= value >> 30u;
	value *= 0xbf58476d1ce4e5b9ull;
	value ^= value >> 27u;
	value *= 0x94d049bb133111ebull;
	value ^= value >> 31u;

	return value;
}

// 결정 직전 boss 상태와 가장 앞선 대기 항목을 복사한다. 선택 자체나 boss 상태는 변경하지 않는다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
VALTAN_DECISION_TRACE MakeDecisionTraceHeader(
	const SERVER_WORLD_ENTITY& boss, const uint32_t serverTick, const uint32_t currentHealthBar)
{
	VALTAN_DECISION_TRACE trace{};
	trace.iServerTick = serverTick;
	trace.iPatternSequenceBeforeDecision = boss.iPatternSequence;
	trace.iExpectedPatternSequence =
		(numeric_limits<uint32_t>::max)() == boss.iPatternSequence ? 1u : boss.iPatternSequence + 1u;
	trace.iCurrentHp = boss.iCurrentHp;
	trace.iMaximumHp = boss.iMaximumHp;
	trace.iHealthBar = currentHealthBar;
	trace.iGameplayPhase = boss.iPhase;
	trace.iTargetNetEntityId = boss.iTargetEntityId;
	trace.bIntroPatternConsumed = boss.bIntroPatternConsumed;
	trace.strRotationId = boss.strRotationId;
	trace.iRotationStepIndex = boss.iRotationStepIndex;

	if (boss.PendingPatternFollowup.Is_Pending())
	{
		trace.strPendingPatternId = boss.PendingPatternFollowup.strPatternId;
		trace.ePendingSource = VALTAN_DECISION_SOURCE::FORCED_TEST;
	}
	else if (!boss.PendingPatternIds.empty())
	{
		trace.strPendingPatternId = boss.PendingPatternIds.front();

		const SERVER_BOSS_MECHANIC_OCCURRENCE* occurrence = FindMechanicOccurrence(boss, trace.strPendingPatternId);
		trace.ePendingSource = nullptr != occurrence && SERVER_BOSS_MECHANIC_STATE::QUEUED == occurrence->eState
								   ? VALTAN_DECISION_SOURCE::FORCED_HEALTH_BAR
								   : VALTAN_DECISION_SOURCE::FORCED_TEST;
	}

	return trace;
}

// 일반 가중치 선택과 대상 부재의 제외 이유 기록에 사용한다. 반환 정의는 patterns에서 차용한다.
// 강제 제외 조건과 연속 사용 제한을 나눠, 다른 후보가 없을 때만 연속 사용 제한을 완화한다.
// 후보 기록 상한은 trace만 제한하며 실제 선택 후보 목록을 자르지는 않는다.
// 호출 · ValtanPattern::SelectPattern, CValtanBrain::Update(ValtanBrain.cpp)
VALTAN_PATTERN_SELECTION_RESULT SelectNormalPattern(
	const SERVER_WORLD_ENTITY& boss,
	const vector<BOSS_PATTERN_DEFINITION>& patterns,
	const string& introPatternId,
	const uint32_t currentHealthBar,
	const float targetDistance,
	const uint32_t serverTick,
	VALTAN_DECISION_TRACE trace,
	const VALTAN_DECISION_SOURCE source,
	const BOSS_PATTERN_ROTATION_DEFINITION* managedRotation,
	const bool hasValidTarget)
{
	// ValtanPattern::SelectNormalPattern에서 실행 후보 패턴을 복사하지 않고 정의 포인터와 선택 가중치를 함께 보관한다. 가중치 추첨이 끝나면 선택된 정의를 읽는다.
	struct WEIGHTED_PATTERN_VIEW final
	{
		const BOSS_PATTERN_DEFINITION* pPattern = nullptr;
		uint32_t iSelectionWeight = 0u;
	};

	const bool hasManagedSelectionSet =
		nullptr != managedRotation &&
		BOSS_PATTERN_ROTATION_SELECTION_MODE::WEIGHTED_POOL == managedRotation->eSelectionMode;
	vector<WEIGHTED_PATTERN_VIEW> eligible;
	vector<WEIGHTED_PATTERN_VIEW> repeatAllowed;
	vector<const BOSS_PATTERN_DEFINITION*> evaluationOrder;
	evaluationOrder.reserve(patterns.size());

	if (hasManagedSelectionSet)
	{
		// 판단 1. 가중치 구간의 순서는 저작된 candidate 순서를 따른다.
		// 선택 집합 밖의 정의는 제외 이유를 기록하기 위해 뒤에 붙이며 추첨에는 넣지 않는다.
		for (const BOSS_PATTERN_ROTATION_CANDIDATE& candidate : managedRotation->Candidates)
		{
			auto definition = patterns.begin();

			for (; definition != patterns.end(); ++definition)
			{
				const BOSS_PATTERN_DEFINITION& pattern = *definition;

				if (pattern.strPatternId == candidate.strPatternId)
				{
					break;
				}
			}

			if (patterns.end() != definition)
			{
				evaluationOrder.push_back(&*definition);
			}
		}

		for (const BOSS_PATTERN_DEFINITION& pattern : patterns)
		{
			const bool belongsToManagedSet =
				managedRotation->Candidates.end() != std::ranges::find(
														 managedRotation->Candidates,
														 pattern.strPatternId,
														 &BOSS_PATTERN_ROTATION_CANDIDATE::strPatternId);

			if (!belongsToManagedSet)
			{
				evaluationOrder.push_back(&pattern);
			}
		}
	}
	else
	{
		for (const BOSS_PATTERN_DEFINITION& pattern : patterns)
		{
			evaluationOrder.push_back(&pattern);
		}
	}

	for (const BOSS_PATTERN_DEFINITION* patternDefinition : evaluationOrder)
	{
		const BOSS_PATTERN_DEFINITION& pattern = *patternDefinition;
		const BOSS_PATTERN_ROTATION_CANDIDATE* managedCandidate = nullptr;

		// 판단 2. 저작 도구가 지정한 선택 목록이 있으면 실제 가중 후보 안에서 패턴을 찾는다. 등록된 모든 일반 패턴을 같은 확률 풀에 섞지 않는다.
		if (hasManagedSelectionSet)
		{
			auto candidate = managedRotation->Candidates.begin();

			for (; candidate != managedRotation->Candidates.end(); ++candidate)
			{
				const BOSS_PATTERN_ROTATION_CANDIDATE& row = *candidate;

				if (row.strPatternId == pattern.strPatternId)
				{
					break;
				}
			}

			if (managedRotation->Candidates.end() != candidate)
			{
				managedCandidate = &*candidate;
			}
		}

		const uint32_t authoredSelectionWeight =
			nullptr == managedCandidate ? pattern.iSelectionWeight : managedCandidate->iSelectionWeight;
		uint32_t exclusionMask = VALTAN_EXCLUDE_NONE;

		if (BOSS_PATTERN_SELECTION::NORMAL != pattern.eSelection)
		{
			exclusionMask |= VALTAN_EXCLUDE_WRONG_SELECTION_KIND;
		}

		if (pattern.strPatternId == introPatternId)
		{
			exclusionMask |= VALTAN_EXCLUDE_INTRO_ROW;
		}

		if (hasManagedSelectionSet && nullptr == managedCandidate)
		{
			exclusionMask |= VALTAN_EXCLUDE_NOT_IN_SELECTION_SET;
		}

		if (!CValtanBrain::Is_ArmorRequirementMet(boss, pattern.eArmorRequirement))
		{
			exclusionMask |= VALTAN_EXCLUDE_ARMOR_MISMATCH;
		}

		if (!CValtanBrain::Is_PhaseRequirementMet(boss, pattern.ePhaseRequirement))
		{
			exclusionMask |= VALTAN_EXCLUDE_PHASE_REQUIREMENT;
		}

		if (boss.iPhase < pattern.iMinimumPhase || boss.iPhase > pattern.iMaximumPhase)
		{
			exclusionMask |= VALTAN_EXCLUDE_PHASE_RANGE;
		}

		if (currentHealthBar < pattern.iMinimumHealthBar || currentHealthBar > pattern.iMaximumHealthBar)
		{
			exclusionMask |= VALTAN_EXCLUDE_HEALTH_BAR_RANGE;
		}

		if (!hasValidTarget)
		{
			exclusionMask |= VALTAN_EXCLUDE_NO_TARGET;
		}
		else
		{
			if (targetDistance < pattern.fMinimumRange)
			{
				exclusionMask |= VALTAN_EXCLUDE_BELOW_MINIMUM_RANGE;
			}

			if (targetDistance > pattern.fMaximumRange)
			{
				exclusionMask |= VALTAN_EXCLUDE_ABOVE_MAXIMUM_RANGE;
			}
		}

		const uint32_t cooldownRemaining = PatternCooldownRemainingTicks(boss, pattern, serverTick);

		if (0u != cooldownRemaining)
		{
			exclusionMask |= VALTAN_EXCLUDE_COOLDOWN;
		}

		const bool maximumConsecutiveRejected = BOSS_PATTERN_SELECTION::NORMAL == pattern.eSelection &&
												pattern.iMaximumConsecutiveUses > 0u &&
												pattern.strPatternId == boss.strLastPatternId &&
												boss.iConsecutivePatternUses >= pattern.iMaximumConsecutiveUses;

		if (maximumConsecutiveRejected)
		{
			exclusionMask |= VALTAN_EXCLUDE_SOFT_REPEAT_BLOCKED;
		}

		if (BOSS_PATTERN_SELECTION::NORMAL == pattern.eSelection &&
			((nullptr != managedCandidate && !managedCandidate->bEnabled) ||
			 (nullptr == managedCandidate && 0u == authoredSelectionWeight)))
		{
			exclusionMask |= VALTAN_EXCLUDE_DISABLED;
		}

		// 판단 3. 후보별 선택 진단은 고정 상한 안에서만 쌓는다. 분석용 trace가 커져도 게임의 패턴 후보 전체를 잘라내는 조건으로 쓰지 않는다.
		if (trace.Candidates.size() < CValtanBrain::MAX_DECISION_CANDIDATE_COUNT)
		{
			VALTAN_DECISION_CANDIDATE_TRACE candidate{};
			candidate.strPatternId = pattern.strPatternId;
			candidate.iExclusionMask = exclusionMask;
			candidate.iAuthoredWeight = authoredSelectionWeight;
			candidate.iCooldownRemainingTicks = cooldownRemaining;
			candidate.iConsecutiveUses =
				pattern.strPatternId == boss.strLastPatternId ? boss.iConsecutivePatternUses : 0u;
			candidate.iMaximumConsecutiveUses = pattern.iMaximumConsecutiveUses;
			candidate.bSoftRepeatBlocked = maximumConsecutiveRejected;
			trace.Candidates.push_back(std::move(candidate));
		}
		else
		{
			trace.bCandidatesTruncated = true;
		}

		const uint32_t hardMask = exclusionMask & ~VALTAN_EXCLUDE_SOFT_REPEAT_BLOCKED;

		if (VALTAN_EXCLUDE_NONE != hardMask)
		{
			continue;
		}

		eligible.push_back({&pattern, authoredSelectionWeight});

		if (!maximumConsecutiveRejected)
		{
			repeatAllowed.push_back({&pattern, authoredSelectionWeight});
		}
	}

	// 거리/phase/갑옷/재사용 대기 등 강제 조건은 풀지 않는다.
	// 연속 사용 제한을 지키는 후보만 비었을 때 그 제한 하나를 완화한다.
	const bool relaxMaximumConsecutive = repeatAllowed.empty() && !eligible.empty();
	trace.bMaximumConsecutiveRelaxed = relaxMaximumConsecutive;

	const auto& candidates = relaxMaximumConsecutive ? eligible : repeatAllowed;

	// 판단 4. 연속 사용 제한을 완화하는 재선택에서는 기존 후보의 제외 사유를 다시 본다. 연속 횟수 외의 조건까지 풀어 불가능한 패턴을 허용하지 않는다.
	if (relaxMaximumConsecutive)
	{
		for (VALTAN_DECISION_CANDIDATE_TRACE& candidate : trace.Candidates)
		{
			if (0u == (candidate.iExclusionMask & VALTAN_EXCLUDE_SOFT_REPEAT_BLOCKED))
			{
				continue;
			}

			const uint32_t hardMask = candidate.iExclusionMask & ~VALTAN_EXCLUDE_SOFT_REPEAT_BLOCKED;

			if (VALTAN_EXCLUDE_NONE != hardMask)
			{
				continue;
			}

			candidate.iExclusionMask |= VALTAN_EXCLUDE_SOFT_REPEAT_RELAXED;
			candidate.bSoftRepeatRelaxed = true;
		}
	}

	// 누적 가중치의 반열린 구간 [begin, end)에 ticket이 들어가는 후보를 고른다.
	// 목록 순서가 구간 경계를 정하므로 추첨 입력과 구간을 함께 trace에 남긴다.
	uint64_t totalWeight = 0u;

	for (const WEIGHTED_PATTERN_VIEW& pattern : candidates)
	{
		totalWeight += pattern.iSelectionWeight;
	}

	trace.eSource = source;
	trace.iTotalWeight = totalWeight;

	if (0u == totalWeight)
	{
		trace.eResult = VALTAN_DECISION_RESULT::NO_ELIGIBLE_PATTERN;
		return {nullptr, std::move(trace)};
	}

	const uint64_t rawRandomInput =
		(static_cast<uint64_t>(serverTick) << 32u) | static_cast<uint64_t>(boss.iPatternSequence + 1u);
	const uint64_t random = MixDecisionRandom(rawRandomInput);
	trace.iRawRandomInput = rawRandomInput;
	trace.iMixedRandomValue = random;

	const uint64_t selectedTicket = random % totalWeight;
	trace.iRandomTicket = selectedTicket;
	uint64_t weightBegin = 0u;
	const BOSS_PATTERN_DEFINITION* selectedPattern = nullptr;

	for (const WEIGHTED_PATTERN_VIEW& weighted : candidates)
	{
		const BOSS_PATTERN_DEFINITION* pattern = weighted.pPattern;
		const uint64_t weightEnd = weightBegin + weighted.iSelectionWeight;
		auto traced =
			std::ranges::find(trace.Candidates, pattern->strPatternId, &VALTAN_DECISION_CANDIDATE_TRACE::strPatternId);

		if (trace.Candidates.end() != traced)
		{
			traced->iEffectiveWeight = weighted.iSelectionWeight;
			traced->iWeightBeginInclusive = weightBegin;
			traced->iWeightEndExclusive = weightEnd;
		}

		if (nullptr == selectedPattern && selectedTicket >= weightBegin && selectedTicket < weightEnd)
		{
			selectedPattern = pattern;

			if (trace.Candidates.end() != traced)
			{
				traced->bSelected = true;
			}
		}

		weightBegin = weightEnd;
	}

	if (nullptr != selectedPattern)
	{
		trace.eResult = VALTAN_DECISION_RESULT::SELECTED;
		trace.strSelectedPatternId = selectedPattern->strPatternId;
		return {selectedPattern, std::move(trace)};
	}

	// 선택 ticket은 totalWeight 미만이며 모든 후보의 가중치 구간을 기록한다.
	// 끝까지 선택되지 않았다면 마지막 후보를 반환하는 기존 방어 경로를 유지한다.
	trace.eResult = VALTAN_DECISION_RESULT::SELECTED;
	trace.strSelectedPatternId = candidates.back().pPattern->strPatternId;

	for (VALTAN_DECISION_CANDIDATE_TRACE& candidate : trace.Candidates)
	{
		if (candidate.strPatternId == candidates.back().pPattern->strPatternId)
		{
			candidate.bSelected = true;
			break;
		}
	}

	return {candidates.back().pPattern, std::move(trace)};
}

// 순서형 sequence의 다음 항목 전 추적 대기 tick을 선택한다. 마지막 항목 뒤에는 대기를 만들지 않는다.
// 호출 · ValtanPattern::SelectPattern
uint32_t ResolveSequencePursuitTicksAfter(const BOSS_PATTERN_SEQUENCE_DEFINITION& sequence, const uint32_t stepIndex)
{
	if (stepIndex + 1u >= sequence.PatternIds.size())
	{
		return 0u;
	}

	if (sequence.TransitionPursuitTicks.size() + 1u == sequence.PatternIds.size())
	{
		return sequence.TransitionPursuitTicks[stepIndex];
	}

	return sequence.iInterStepPursuitTicks;
}

// Update의 IDLE/CHASE 경로에서 다음 정의를 선택하며 큐와 순서 커서를 필요에 따라 변경한다.
// 입장 연출, 예약 후속 패턴, 명시 sequence, 입장 공격, 강제 큐를 앞에서부터 검사한다.
// 이후 rotation 모드에 맞춰 순환/가중치/일회 소개를 처리하고 조건부 전체 가중치 선택으로 이어진다.
// nullptr은 대기일 수도 정의 오류일 수도 있으므로 Trace 결과와 reset 상태를 함께 소비해야 한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
const BOSS_PATTERN_DEFINITION* SelectPattern(
	SERVER_WORLD_ENTITY& boss,
	const vector<BOSS_PATTERN_DEFINITION>& patterns,
	const LostArk::Shared::GameplayDataRevision& definitionRevision,
	const string& introPatternId,
	const BOSS_PATTERN_SEQUENCE_DEFINITION* scriptedSequence,
	const BOSS_PATTERN_ROTATION_DEFINITION* rotation,
	const uint32_t currentHealthBar,
	const float targetDistance,
	const uint32_t serverTick,
	VALTAN_DECISION_TRACE& trace)
{
	const bool healthRotations =
		nullptr != scriptedSequence && BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS == scriptedSequence->eMode;

	if (healthRotations && !boss.bIntroPatternConsumed && !boss.bEntranceCinematicConsumed &&
		!boss.bScriptedPatternPlayback && !boss.bAutomaticPatternSequenceTestOverride &&
		!scriptedSequence->strEntranceCinematicPatternId.empty())
	{
		const auto* cinematic = FindPattern(patterns, scriptedSequence->strEntranceCinematicPatternId);

		if (nullptr == cinematic)
		{
			boss.bMechanicLedgerRequiresReset = true;
			trace.eResult = VALTAN_DECISION_RESULT::MECHANIC_RESET_REQUIRED;
			return nullptr;
		}

		// 자동 체력별 순환은 입장 연출 뒤에 저작된 첫 실행 항목부터 시작한다.
		// 이 경로에서는 기존 입장 공격을 별도로 넣지 않도록 소비 상태를 함께 기록한다.
		// 이 소비 처리는 아래의 입장 연출 선택 경로에만 적용한다.
		boss.bEntranceCinematicConsumed = true;
		boss.bIntroPatternConsumed = true;
		trace.eSource = VALTAN_DECISION_SOURCE::INTRO;
		trace.eResult = VALTAN_DECISION_RESULT::SELECTED;
		trace.strSelectedPatternId = cinematic->strPatternId;
		VALTAN_DECISION_CANDIDATE_TRACE candidate{};
		candidate.strPatternId = cinematic->strPatternId;
		candidate.iAuthoredWeight = candidate.iEffectiveWeight = candidate.iWeightEndExclusive = 1u;
		candidate.bSelected = true;
		trace.Candidates.push_back(std::move(candidate));
		return cinematic;
	}

	if (healthRotations)
	{
		scriptedSequence = nullptr;
	}

	// 판단 1. 보류한 후속 패턴은 일반 무작위 선택보다 먼저 검사한다. 발행 당시 세대·루트 회차·깊이가 여전히 유효해야 현재 보스의 후속 실행이 된다.
	if (boss.PendingPatternFollowup.Is_Pending())
	{
		const SERVER_BOSS_PATTERN_FOLLOWUP pending = boss.PendingPatternFollowup;
		trace.strPendingPatternId = pending.strPatternId;
		trace.ePendingSource = VALTAN_DECISION_SOURCE::FORCED_TEST;

		const bool ownsExactCompletedSource =
			pending.PinnedDefinitionRevision.Is_Valid() && pending.PinnedDefinitionRevision == definitionRevision &&
			0u != pending.iSourcePatternSequence && 0u != pending.iRootPatternSequence &&
			pending.iSourcePatternSequence == boss.iPatternSequence &&
			pending.iSourcePatternSequence == boss.PatternTerminalReceipt.iPatternSequence &&
			pending.iRootPatternSequence == boss.PatternTerminalReceipt.iRootPatternSequence &&
			SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == boss.PatternTerminalReceipt.eResult &&
			pending.iDepth > 0u && pending.iDepth <= MAX_PATTERN_FOLLOWUP_DEPTH;
		const BOSS_PATTERN_DEFINITION* followup =
			ownsExactCompletedSource ? FindPattern(patterns, pending.strPatternId) : nullptr;
		const bool validFollowup = nullptr != followup && BOSS_PATTERN_SELECTION::TEST_ONLY == followup->eSelection &&
								   BOSS_PATTERN_TARGET_POLICY::NONE == followup->eTargetPolicy &&
								   BOSS_PATTERN_AIM_POLICY::NONE == followup->eAimPolicy;

		// 판단 1-1. 보류한 후속 참조가 무효가 되면 대기 ID·깊이·루트 순번을 함께 비운다. 끊긴 체인의 자식을 다음 선택에서 정상 실행으로 기록하지 않는다.
		if (!validFollowup)
		{
			boss.PendingPatternFollowup = {};
			boss.iPatternFollowupDepth = 0u;
			boss.iPatternFollowupRootSequence = 0u;
			boss.bMechanicLedgerRequiresReset = true;
			trace.eSource = VALTAN_DECISION_SOURCE::FORCED_TEST;
			trace.eResult = VALTAN_DECISION_RESULT::MECHANIC_RESET_REQUIRED;
			VALTAN_DECISION_CANDIDATE_TRACE candidate{};
			candidate.strPatternId = pending.strPatternId;
			candidate.iExclusionMask = VALTAN_EXCLUDE_UNRESOLVED_DEFINITION;
			trace.Candidates.push_back(std::move(candidate));
			return nullptr;
		}

		boss.PendingPatternFollowup = {};
		boss.iPatternFollowupDepth = pending.iDepth;
		boss.iPatternFollowupRootSequence = pending.iRootPatternSequence;
		trace.eSource = VALTAN_DECISION_SOURCE::FORCED_TEST;
		trace.eResult = VALTAN_DECISION_RESULT::SELECTED;
		trace.strSelectedPatternId = followup->strPatternId;
		VALTAN_DECISION_CANDIDATE_TRACE candidate{};
		candidate.strPatternId = followup->strPatternId;
		candidate.iAuthoredWeight = 1u;
		candidate.iEffectiveWeight = 1u;
		candidate.iWeightEndExclusive = 1u;
		candidate.bSelected = true;
		trace.Candidates.push_back(std::move(candidate));
		return followup;
	}

	// 판단 2. 명시된 자동 sequence는 입장부터 마지막 항목까지의 실행 순서를 소유한다.
	// 마지막 항목 뒤에는 가중치 선택으로 넘어가지 않는다.
	// Debug 강제 대기열과 입장/체력 기믹 시험 재생은 별도 조건으로 이 경로를 우회한다.
	if (!boss.bScriptedPatternPlayback && !boss.bAutomaticPatternSequenceTestOverride &&
		boss.PendingPatternIds.empty() && nullptr != scriptedSequence)
	{
		boss.bIntroPatternConsumed = true;
		trace.bIntroPatternConsumed = true;
		trace.strRotationId = scriptedSequence->strSequenceId;

		if (boss.strRotationId != scriptedSequence->strSequenceId)
		{
			boss.strRotationId = scriptedSequence->strSequenceId;
			boss.iRotationStepIndex = 0u;
			boss.iAutomaticPatternSequenceInterStepPursuitTicks = 0u;
			boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
		}

		if (boss.iRotationStepIndex >= static_cast<uint32_t>(scriptedSequence->PatternIds.size()))
		{
			boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
			trace.iRotationStepIndex = boss.iRotationStepIndex;
			trace.eSource = VALTAN_DECISION_SOURCE::ORDERED;
			trace.eResult = VALTAN_DECISION_RESULT::NO_ELIGIBLE_PATTERN;
			return nullptr;
		}

		if (boss.bAutomaticPatternSequenceStepRunning)
		{
			boss.bMechanicLedgerRequiresReset = true;
			trace.eSource = VALTAN_DECISION_SOURCE::ORDERED;
			trace.eResult = VALTAN_DECISION_RESULT::MECHANIC_RESET_REQUIRED;
			return nullptr;
		}

		if (boss.iAutomaticPatternSequencePursuitTicksRemaining > 0u)
		{
			--boss.iAutomaticPatternSequencePursuitTicksRemaining;
			trace.iRotationStepIndex = boss.iRotationStepIndex;
			trace.eSource = VALTAN_DECISION_SOURCE::ORDERED;
			trace.eResult = VALTAN_DECISION_RESULT::NO_ELIGIBLE_PATTERN;
			return nullptr;
		}

		const string& patternId = scriptedSequence->PatternIds[boss.iRotationStepIndex];
		const BOSS_PATTERN_DEFINITION* step = FindPattern(patterns, patternId);

		// 판단 2-1. 순서형 커서가 가리킨 단계를 찾지 못하면 장부 재설정을 표시하고 진단에 남긴다. 실패를 감춘 채 임의의 일반 패턴을 골라 순서를 바꾸지 않는다.
		if (nullptr == step)
		{
			boss.bMechanicLedgerRequiresReset = true;
			trace.eSource = VALTAN_DECISION_SOURCE::ORDERED;
			trace.eResult = VALTAN_DECISION_RESULT::MECHANIC_RESET_REQUIRED;
			VALTAN_DECISION_CANDIDATE_TRACE candidate{};
			candidate.strPatternId = patternId;
			candidate.iExclusionMask = VALTAN_EXCLUDE_UNRESOLVED_DEFINITION;
			trace.Candidates.push_back(std::move(candidate));
			return nullptr;
		}

		boss.iAutomaticPatternSequenceInterStepPursuitTicks =
			ResolveSequencePursuitTicksAfter(*scriptedSequence, boss.iRotationStepIndex);
		boss.bAutomaticPatternSequenceStepRunning = true;
		trace.iRotationStepIndex = boss.iRotationStepIndex;
		trace.eSource = VALTAN_DECISION_SOURCE::ORDERED;
		trace.eResult = VALTAN_DECISION_RESULT::SELECTED;
		trace.strSelectedPatternId = step->strPatternId;
		VALTAN_DECISION_CANDIDATE_TRACE candidate{};
		candidate.strPatternId = step->strPatternId;
		candidate.iAuthoredWeight = 1u;
		candidate.iEffectiveWeight = 1u;
		candidate.iWeightEndExclusive = 1u;
		candidate.bSelected = true;
		trace.Candidates.push_back(std::move(candidate));
		return step;
	}

	// 기존 입장 및 명시적인 시험 재생은 체력 기믹 대기열보다 입장 공격을 먼저 검사한다.
	// 위에서 입장 연출을 선택한 자동 경로는 이미 입장 공격을 소비했다.
	// 입장 정의가 없어도 소비 상태를 남겨 같은 누락을 매 tick 기다리지 않는다.
	if (!boss.bIntroPatternConsumed && (nullptr == scriptedSequence || boss.bAutomaticPatternSequenceTestOverride))
	{
		const BOSS_PATTERN_DEFINITION* intro = introPatternId.empty() ? nullptr : FindPattern(patterns, introPatternId);

		if (nullptr == intro)
		{
			VALTAN_DECISION_CANDIDATE_TRACE candidate{};
			candidate.strPatternId = introPatternId;
			candidate.iExclusionMask = VALTAN_EXCLUDE_MISSING_DEFINITION;
			trace.Candidates.push_back(std::move(candidate));
			boss.bIntroPatternConsumed = true;
		}
		else if (BOSS_PATTERN_SELECTION::NORMAL != intro->eSelection)
		{
			// 검증되지 않은 정의가 전달되어도 NORMAL이 아닌 입장 공격은 실행하지 않는다.
			// 제외 이유를 기록하고 입장 항목을 소비한다.
			VALTAN_DECISION_CANDIDATE_TRACE candidate{};
			candidate.strPatternId = intro->strPatternId;
			candidate.iExclusionMask = VALTAN_EXCLUDE_WRONG_SELECTION_KIND;
			trace.Candidates.push_back(std::move(candidate));
			boss.bIntroPatternConsumed = true;
		}
		// 판단 3. 도입 패턴의 현재 거리 조건까지 맞았을 때만 도입을 소비한 것으로 기록한다. 너무 멀었던 첫 틱 때문에 이후의 입장 패턴 기회를 잃지 않게 한다.
		else if (targetDistance >= intro->fMinimumRange && targetDistance <= intro->fMaximumRange)
		{
			boss.bIntroPatternConsumed = true;
			boss.bAutomaticPatternSequenceTestOverride = false;
			boss.bAutomaticPatternSequenceTestHold = false;
			trace.eSource = VALTAN_DECISION_SOURCE::INTRO;
			trace.eResult = VALTAN_DECISION_RESULT::SELECTED;
			trace.strSelectedPatternId = intro->strPatternId;
			VALTAN_DECISION_CANDIDATE_TRACE candidate{};
			candidate.strPatternId = intro->strPatternId;
			candidate.iAuthoredWeight = 1u;
			candidate.iEffectiveWeight = 1u;
			candidate.iWeightEndExclusive = 1u;
			candidate.bSelected = true;
			trace.Candidates.push_back(std::move(candidate));
			return intro;
		}
		else if (boss.iCurrentHp < boss.iMaximumHp)
		{
			// 입장 공격의 사거리에 들어오기 전에 이미 피해를 받았다면 입장 공격을 생략한다.
			// 진행 중인 전투를 입장 조건으로 계속 막지 않기 위한 경로다.
			boss.bIntroPatternConsumed = true;
		}
		else
		{
			// 아직 입장 사거리를 기다리는 동안에는 뒤의 대기열이나 일반 선택을 실행하지 않는다.
			// 이번 tick의 선택 결과만 대기 상태로 기록한다.
			trace.eSource = VALTAN_DECISION_SOURCE::INTRO;
			trace.eResult = VALTAN_DECISION_RESULT::WAITING_FOR_INTRO_RANGE;
			VALTAN_DECISION_CANDIDATE_TRACE candidate{};
			candidate.strPatternId = intro->strPatternId;
			candidate.iExclusionMask = VALTAN_EXCLUDE_RANGE;
			trace.Candidates.push_back(std::move(candidate));
			return nullptr;
		}
	}

	// 큐 맨 앞의 stable ID부터 소비한다. 정의를 찾지 못하면 실패 기록을 남기고 reset 여부를 검사한다.
	while (!boss.PendingPatternIds.empty())
	{
		const string patternId = boss.PendingPatternIds.front();
		boss.PendingPatternIds.erase(boss.PendingPatternIds.begin());

		if (boss.PendingPatternIds.empty())
		{
			boss.bAutomaticPatternSequenceTestOverride = false;
			boss.bAutomaticPatternSequenceTestHold = false;
		}

		const SERVER_BOSS_MECHANIC_OCCURRENCE* occurrence = FindMechanicOccurrence(boss, patternId);
		const VALTAN_DECISION_SOURCE pendingSource =
			nullptr != occurrence && SERVER_BOSS_MECHANIC_STATE::QUEUED == occurrence->eState
				? VALTAN_DECISION_SOURCE::FORCED_HEALTH_BAR
				: VALTAN_DECISION_SOURCE::FORCED_TEST;

		trace.strPendingPatternId = patternId;
		trace.ePendingSource = pendingSource;

		// 판단 4. 대기열에서 꺼낸 패턴 ID가 현재 정의에서 실제로 해석될 때만 선택 성공을 기록한다. 예약 출처와 선택 ID를 붙여 어느 요청이 실행됐는지 추적할 수 있다.
		if (const BOSS_PATTERN_DEFINITION* pattern = FindPattern(patterns, patternId))
		{
			trace.eSource = pendingSource;
			trace.eResult = VALTAN_DECISION_RESULT::SELECTED;
			trace.strSelectedPatternId = pattern->strPatternId;
			VALTAN_DECISION_CANDIDATE_TRACE candidate{};
			candidate.strPatternId = pattern->strPatternId;
			candidate.iAuthoredWeight = 1u;
			candidate.iEffectiveWeight = 1u;
			candidate.iWeightEndExclusive = 1u;
			candidate.bSelected = true;
			trace.Candidates.push_back(std::move(candidate));
			return pattern;
		}

		FailMechanic(boss, patternId, SERVER_BOSS_MECHANIC_FAILURE::MISSING_PATTERN_DEFINITION, serverTick);

		if (trace.Candidates.size() < CValtanBrain::MAX_DECISION_CANDIDATE_COUNT)
		{
			VALTAN_DECISION_CANDIDATE_TRACE candidate{};
			candidate.strPatternId = patternId;
			candidate.iExclusionMask = VALTAN_EXCLUDE_UNRESOLVED_DEFINITION;
			trace.Candidates.push_back(std::move(candidate));
		}

		if (boss.bMechanicLedgerRequiresReset)
		{
			trace.eSource = pendingSource;
			trace.eResult = VALTAN_DECISION_RESULT::MECHANIC_RESET_REQUIRED;
			return nullptr;
		}
	}

	if (boss.bAutomaticPatternSequenceTestHold && nullptr != scriptedSequence)
	{
		// ARM_HEALTH_BAR 시험에서는 Debug 명령으로 체력 경계를 넘긴다.
		// 강제 기믹이 대기열에 들어올 때까지 일반 자동 선택을 보류한다.
		trace.eSource = VALTAN_DECISION_SOURCE::NONE;
		trace.eResult = VALTAN_DECISION_RESULT::NO_ELIGIBLE_PATTERN;
		return nullptr;
	}

	// 순서형 일반 패턴은 정상 완료 때 FinishPattern이 다음 순번으로 진행시킨다.
	// 위의 체력 기믹 대기열이 우선이며, 순환 ID가 바뀌면 새 목록의 첫 항목부터 시작한다.
	if (!boss.bScriptedPatternPlayback && nullptr != rotation &&
		BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_LOOP == rotation->eSelectionMode && !rotation->PatternIds.empty())
	{
		if (boss.strRotationId != rotation->strRotationId)
		{
			boss.strRotationId = rotation->strRotationId;
			boss.iRotationStepIndex = 0u;
		}

		boss.iRotationStepIndex %= static_cast<uint32_t>(rotation->PatternIds.size());

		const auto* step = FindPattern(patterns, rotation->PatternIds[boss.iRotationStepIndex]);
		trace.strRotationId = rotation->strRotationId;
		trace.iRotationStepIndex = boss.iRotationStepIndex;
		trace.eSource = VALTAN_DECISION_SOURCE::ORDERED;

		if (nullptr == step || BOSS_PATTERN_SELECTION::NORMAL != step->eSelection)
		{
			boss.bMechanicLedgerRequiresReset = true;
			trace.eResult = VALTAN_DECISION_RESULT::MECHANIC_RESET_REQUIRED;
			return nullptr;
		}

		boss.bAutomaticPatternSequenceStepRunning = true;
		boss.iAutomaticPatternSequenceInterStepPursuitTicks = 0u;
		trace.eResult = VALTAN_DECISION_RESULT::SELECTED;
		trace.strSelectedPatternId = step->strPatternId;
		VALTAN_DECISION_CANDIDATE_TRACE candidate{};
		candidate.strPatternId = step->strPatternId;
		candidate.iAuthoredWeight = candidate.iEffectiveWeight = candidate.iWeightEndExclusive = 1u;
		candidate.bSelected = true;
		trace.Candidates.push_back(std::move(candidate));
		return step;
	}

	if (healthRotations)
	{
		trace.eResult = VALTAN_DECISION_RESULT::NO_ELIGIBLE_PATTERN;
		return nullptr;
	}

	// WEIGHTED_POOL은 첫 일반 선택부터 가중치를 사용한다.
	// candidate는 활성 여부와 가중치를, 패턴은 거리/phase/갑옷/재사용 대기/연속 사용 조건을 소유한다.
	// 앞의 강제 체력 기믹은 이미 대기열 경로에서 처리했다.
	if (!boss.bScriptedPatternPlayback && nullptr != rotation &&
		BOSS_PATTERN_ROTATION_SELECTION_MODE::WEIGHTED_POOL == rotation->eSelectionMode)
	{
		boss.strRotationId = rotation->strRotationId;
		boss.iRotationStepIndex = 0u;
		trace.strRotationId = rotation->strRotationId;
		VALTAN_PATTERN_SELECTION_RESULT result = SelectNormalPattern(
			boss,
			patterns,
			introPatternId,
			currentHealthBar,
			targetDistance,
			serverTick,
			std::move(trace),
			VALTAN_DECISION_SOURCE::WEIGHTED,
			rotation);

		trace = std::move(result.Trace);
		return result.pPattern;
	}

	// ORDERED_INTRO_THEN_WEIGHTED는 목록을 한 번 순서대로 소개한 뒤 가중치 선택으로 넘어간다.
	// 소개 커서는 boss에 남으므로 체력 기믹이 끼어들어도 이어서 진행하고, 순환 ID 변경 시 초기화한다.
	// 소개 뒤의 선택은 목록에 한정되지 않고 조건을 만족하는 전체 일반 패턴을 대상으로 한다.
	if (!boss.bScriptedPatternPlayback && nullptr != rotation &&
		BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_INTRO_THEN_WEIGHTED == rotation->eSelectionMode &&
		!rotation->PatternIds.empty())
	{
		trace.strRotationId = rotation->strRotationId;

		if (boss.strRotationId != rotation->strRotationId)
		{
			boss.strRotationId = rotation->strRotationId;
			boss.iRotationStepIndex = 0u;
		}

		if (boss.iRotationStepIndex < static_cast<uint32_t>(rotation->PatternIds.size()))
		{
			const size_t stepIndex = boss.iRotationStepIndex;
			++boss.iRotationStepIndex;

			const BOSS_PATTERN_DEFINITION* step = FindPattern(patterns, rotation->PatternIds[stepIndex]);

			// 판단 5. 순서형 항목이 실제 일반 패턴이어야 그 순번의 선택으로 기록한다. 자동 흐름의 참조 오류를 다른 종류의 패턴으로 채우지 않는다.
			if (nullptr != step && BOSS_PATTERN_SELECTION::NORMAL == step->eSelection)
			{
				trace.eSource = VALTAN_DECISION_SOURCE::ORDERED;
				trace.eResult = VALTAN_DECISION_RESULT::SELECTED;
				trace.strSelectedPatternId = step->strPatternId;
				VALTAN_DECISION_CANDIDATE_TRACE candidate{};
				candidate.strPatternId = step->strPatternId;
				candidate.iAuthoredWeight = 1u;
				candidate.iEffectiveWeight = 1u;
				candidate.iWeightEndExclusive = 1u;
				candidate.bSelected = true;
				trace.Candidates.push_back(std::move(candidate));
				return step;
			}

			// 정의를 찾지 못하거나 NORMAL이 아닌 소개 항목은 커서를 되돌리지 않는다.
			// 이번 선택은 아래의 가중치 경로로 이어진다.
			if (trace.Candidates.size() < CValtanBrain::MAX_DECISION_CANDIDATE_COUNT)
			{
				VALTAN_DECISION_CANDIDATE_TRACE candidate{};
				candidate.strPatternId = rotation->PatternIds[stepIndex];
				candidate.iExclusionMask =
					nullptr == step ? VALTAN_EXCLUDE_UNRESOLVED_DEFINITION : VALTAN_EXCLUDE_WRONG_SELECTION_KIND;
				trace.Candidates.push_back(std::move(candidate));
			}
		}
	}

	VALTAN_PATTERN_SELECTION_RESULT result = SelectNormalPattern(
		boss,
		patterns,
		introPatternId,
		currentHealthBar,
		targetDistance,
		serverTick,
		std::move(trace),
		VALTAN_DECISION_SOURCE::GLOBAL);

	trace = std::move(result.Trace);

	return result.pPattern;
}

NS_END
