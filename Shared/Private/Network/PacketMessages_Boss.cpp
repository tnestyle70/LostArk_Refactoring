#include "PacketMessageFields.h"

NS_BEGIN(LostArk::Shared)

// 보스 패턴, 기믹과 레이드 실행
// PacketMessages.h에서 선언한 순서대로 송신과 수신을 한 쌍씩 확인한다.
using namespace PacketFields;

NS_BEGIN(PacketFields)

// 요청 sequence는 기본값 0을 허용하지 않는다. targetHealthBar의 의미·허용 범위는 operation별로 아래에서 검사한다.
// 호출 · Read_Message, Write_Message
bool Is_Valid_TestRequest(
	const uint32_t requestSequence,
	const uint8_t rawOperation,
	const uint32_t targetHealthBar,
	const string& bossPlacementId,
	const string& patternId,
	const uint32_t predecessorEpoch,
	const uint32_t predecessorPatternSequence,
	const uint32_t expectedNextRequestSequence,
	const GameplayDataRevision& expectedDefinitionRevision,
	const GameplayDataRevision& replacementDefinitionRevision)
{
	if (0u == requestSequence || rawOperation >= static_cast<uint8_t>(VALTAN_TEST_OPERATION::END))
	{
		return false;
	}

	if (Is_RestartTestOperation(rawOperation))
	{
		return 0u == targetHealthBar && 0u != predecessorEpoch && 0u != predecessorPatternSequence &&
			   0u == expectedNextRequestSequence && expectedDefinitionRevision.Is_Valid() &&
			   replacementDefinitionRevision.Is_Valid() && Is_Valid_StableId(bossPlacementId, false) &&
			   Is_Valid_StableId(patternId, false);
	}

	if (replacementDefinitionRevision.Is_Valid())
	{
		return false;
	}

	if (Is_PlayPatternIdTestOperation(rawOperation))
	{
		return 0u == targetHealthBar && 0u == predecessorEpoch && 0u == predecessorPatternSequence &&
			   0u == expectedNextRequestSequence && expectedDefinitionRevision.Is_Valid() &&
			   Is_Valid_StableId(bossPlacementId, false) && Is_Valid_StableId(patternId, false);
	}

	if (static_cast<uint8_t>(VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID) == rawOperation)
	{
		return 0u == targetHealthBar && 0u == predecessorEpoch && 0u == expectedNextRequestSequence &&
			   expectedDefinitionRevision.Is_Valid() && Is_Valid_StableId(bossPlacementId, false) &&
			   Is_Valid_StableId(patternId, false);
	}

	if (Is_NextTestOperation(rawOperation))
	{
		return 0u == targetHealthBar && 0u != predecessorEpoch && 0u != predecessorPatternSequence &&
			   expectedDefinitionRevision.Is_Valid() &&
			   (static_cast<uint8_t>(VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID) != rawOperation ||
				0u != expectedNextRequestSequence) &&
			   Is_Valid_StableId(bossPlacementId, false) && Is_Valid_StableId(patternId, false);
	}

	if (0u != predecessorEpoch || 0u != predecessorPatternSequence || 0u != expectedNextRequestSequence ||
		expectedDefinitionRevision.Is_Valid())
	{
		return false;
	}

	/* 기존 operation은 stable ID를 전송하지 않으므로 숨은 ID 입력을 거부해 전송됐다는 오해를 막는다. */
	if (!bossPlacementId.empty() || !patternId.empty())
	{
		return false;
	}

	// 판단 1. 특정 타임라인 행을 선택할 때는 그 행의 고정 명령 ID를 쓰며, 이때 ID는 0보다 커야 한다.
	// STOP은 특정 행을 지정하지 않으므로 명령 ID로 정확히 0을 보낸다.
	if (static_cast<uint8_t>(VALTAN_TEST_OPERATION::PLAY_TIMELINE_ROW) == rawOperation)
	{
		return 0u != targetHealthBar;
	}

	if (static_cast<uint8_t>(VALTAN_TEST_OPERATION::START_FIGHT_PAGE) == rawOperation)
	{
		return 0u != targetHealthBar;
	}

	if (static_cast<uint8_t>(VALTAN_TEST_OPERATION::STOP_TIMELINE_ROW) == rawOperation)
	{
		return 0u == targetHealthBar;
	}

	if (static_cast<uint8_t>(VALTAN_TEST_OPERATION::SET_ARENA_PRESET) == rawOperation)
	{
		return targetHealthBar >= static_cast<uint32_t>(VALTAN_ARENA_PRESET::FRESH) &&
			   targetHealthBar < static_cast<uint32_t>(VALTAN_ARENA_PRESET::END);
	}

	// 판단 2. 이 operation은 체력 구간 대신 기믹·Debug 장면을 직접 지정하므로 targetHealthBar는 0이어야 한다.
	if (static_cast<uint8_t>(VALTAN_TEST_OPERATION::PLAY_ENTRANCE) == rawOperation ||
		static_cast<uint8_t>(VALTAN_TEST_OPERATION::PLAY_PILLAR_CYCLE) == rawOperation ||
		static_cast<uint8_t>(VALTAN_TEST_OPERATION::PLAY_WALL_ATTACK) == rawOperation ||
		static_cast<uint8_t>(VALTAN_TEST_OPERATION::SHOW_FINAL_ARENA) == rawOperation ||
		static_cast<uint8_t>(VALTAN_TEST_OPERATION::BREAK_EVERY_WALL) == rawOperation)
	{
		return 0u == targetHealthBar;
	}

	return 0u != targetHealthBar;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_TestResult(const uint8_t rawOperation, const uint8_t rawResult)
{
	if (rawResult >= static_cast<uint8_t>(VALTAN_TEST_RESULT::END))
	{
		return false;
	}

	// 판단 1. 다시 시작하기 동작은 여타 테스트 동작과 기대하는 결과가 다르므로 해당 동작에서 가능한 결과만 승인한다.
	if (Is_RestartTestOperation(rawOperation))
	{
		const auto result = static_cast<VALTAN_TEST_RESULT>(rawResult);

		return VALTAN_TEST_RESULT::QUEUED == result || VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED == result ||
			   VALTAN_TEST_RESULT::REJECTED_RELEASE_BUILD == result ||
			   VALTAN_TEST_RESULT::REJECTED_WRONG_WORLD == result || VALTAN_TEST_RESULT::REJECTED_NO_BOSS == result ||
			   VALTAN_TEST_RESULT::REJECTED_BOSS_DEAD == result ||
			   VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE == result ||
			   VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED == result ||
			   VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST == result ||
			   VALTAN_TEST_RESULT::REJECTED_STALE_TEST == result || VALTAN_TEST_RESULT::REJECTED_NOT_OWNER == result;
	}

	if (static_cast<uint8_t>(VALTAN_TEST_OPERATION::PLAY_PATTERN_ID) == rawOperation &&
		VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST == static_cast<VALTAN_TEST_RESULT>(rawResult))
	{
		return true;
	}

	if (!Is_NextTestOperation(rawOperation))
	{
		return rawResult < static_cast<uint8_t>(VALTAN_TEST_RESULT::CLEARED);
	}

	const auto result = static_cast<VALTAN_TEST_RESULT>(rawResult);

	if (VALTAN_TEST_RESULT::ARMED == result || VALTAN_TEST_RESULT::DUPLICATE_IGNORED == result ||
		VALTAN_TEST_RESULT::REJECTED_UNKNOWN_HEALTH_BAR == result || VALTAN_TEST_RESULT::REJECTED_NOT_ARMED == result ||
		VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED == result)
	{
		return false;
	}

	const bool clear = static_cast<uint8_t>(VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID) == rawOperation;

	return !(clear && VALTAN_TEST_RESULT::QUEUED == result) && !(!clear && VALTAN_TEST_RESULT::CLEARED == result);
}

// 발탄 시험 요청·응답의 Write_Message가 공통 식별 필드를 같은 순서로 writer에 기록할 때 쓴다.
template <typename TMessage>
bool Write_TestIdentity(CPacketWriter& writer, const TMessage& message, const uint8_t operation)
{
	// 판단 1. 안정 식별 정보를 쓰는 발탄 테스트 동작에서만 추가 필드를 기록한다. 다른 동작에 이 바이트를 붙이면 다음 필드의 경계가 달라진다.
	if (!Is_StableTestOperation(operation))
	{
		return true;
	}

	if (!writer.Write_String(message.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	if (Is_NextTestOperation(operation))
	{
		writer.Write_U32(message.iPredecessorRoomTestEpoch);
		writer.Write_U32(message.iPredecessorPatternSequence);
		writer.Write_U32(message.iExpectedNextRequestSequence);
		return Write_GameplayDataRevision(writer, message.ExpectedDefinitionRevision);
	}
	else if (Is_RestartTestOperation(operation))
	{
		writer.Write_U32(message.iPredecessorRoomTestEpoch);
		writer.Write_U32(message.iPredecessorPatternSequence);

		if (!Write_GameplayDataRevision(writer, message.ExpectedDefinitionRevision))
		{
			return false;
		}

		return Write_GameplayDataRevision(writer, message.ReplacementDefinitionRevision);
	}
	else if (
		Is_PlayPatternIdTestOperation(operation) &&
		!Write_GameplayDataRevision(writer, message.ExpectedDefinitionRevision))
	{
		return false;
	}

	return true;
}

// 발탄 시험 요청·응답의 Read_Message가 공통 필드와 동작 값을 읽는다. 이후 메시지별 필드 판정은 각 오버로드에서 이어 간다.
template <typename TMessage> bool Read_TestIdentity(CPacketReader& reader, TMessage& message, const uint8_t operation)
{
	// 판단 1. 송신 측이 식별 정보를 생략한 동작은 바이트를 읽지 않고 통과시킨다. 다음 필드에서 읽기를 이어가야 한다.
	if (!Is_StableTestOperation(operation))
	{
		return true;
	}

	if (!reader.Read_String(message.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(message.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	if (Is_NextTestOperation(operation))
	{
		return reader.Read_U32(message.iPredecessorRoomTestEpoch) &&
			   reader.Read_U32(message.iPredecessorPatternSequence) &&
			   reader.Read_U32(message.iExpectedNextRequestSequence) &&
			   Read_GameplayDataRevision(reader, message.ExpectedDefinitionRevision);
	}

	if (Is_RestartTestOperation(operation))
	{
		return reader.Read_U32(message.iPredecessorRoomTestEpoch) &&
			   reader.Read_U32(message.iPredecessorPatternSequence) &&
			   Read_GameplayDataRevision(reader, message.ExpectedDefinitionRevision) &&
			   Read_GameplayDataRevision(reader, message.ReplacementDefinitionRevision);
	}

	if (Is_PlayPatternIdTestOperation(operation))
	{
		return Read_GameplayDataRevision(reader, message.ExpectedDefinitionRevision);
	}

	return true;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_TestLifecycle(const S2C_VALTAN_TEST_LIFECYCLE& message)
{
	const uint8_t rawState = static_cast<uint8_t>(message.eState);

	if (0u == message.iRequestSequence || 0u == message.iRoomTestEpoch ||
		!Is_Valid_StableId(message.strPatternId, false) ||
		rawState >= static_cast<uint8_t>(VALTAN_TEST_LIFECYCLE_STATE::END) ||
		!message.PinnedDefinitionRevision.Is_Valid())
	{
		return false;
	}

	// 판단 1. 실제 진행 상태에 필요한 패턴 순번이 없으면 어떤 실행의 변화인지 식별할 수 없어 생명주기 통지를 거절한다.
	if (0u == message.iPatternSequence && (VALTAN_TEST_LIFECYCLE_STATE::ACTIVE == message.eState ||
										   VALTAN_TEST_LIFECYCLE_STATE::COMPLETED == message.eState ||
										   VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED == message.eState ||
										   VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER == message.eState))
	{
		return false;
	}

	const bool aborted = VALTAN_TEST_LIFECYCLE_STATE::ABORTED == message.eState;

	return Is_Valid_BoundedReason(message.strReason, MAX_VALTAN_TEST_LIFECYCLE_REASON_BYTES, !aborted) &&
		   (aborted || message.strReason.empty());
}

// Writer가 일부를 기록하기 전에 수와 문자열, HP 단위와 전체 frame 크기를 검사한다.
// catalog 의미 검증은 Server admission이 맡고 Reader는 임시 객체를 완성한 뒤에만 호출자 입력을 교체한다.
// 호출 · PacketFields::Is_Valid_ValtanPatternFlowStart
bool Is_Valid_ValtanBattlePreview(const VALTAN_BATTLE_PREVIEW_WIRE& preview, size_t& encodedBytes)
{
	// 판단 1. 발탄 전투 미리보기는 검사할 구간이 하나 이상 있어야 한다. 구간 수가 한도를 넘으면 개별 패턴과 기믹을 검사하기 전에 중단한다.
	if (preview.Windows.empty() || preview.Windows.size() > MAX_VALTAN_BATTLE_PREVIEW_WINDOWS ||
		preview.Mechanics.empty() || preview.Mechanics.size() > MAX_VALTAN_BATTLE_PREVIEW_MECHANICS)
	{
		return false;
	}

	encodedBytes += sizeof(uint8_t) * 2u;

	for (const auto& window : preview.Windows)
	{
		if (!Is_Valid_StableId(window.strWindowId, false) || !Is_Valid_StableId(window.strSelectionSetId, false) ||
			!Is_Valid_StableId(window.strCompatibilityRotationId, false) || window.iGameplayPhase < 1u ||
			window.iGameplayPhase > 3u || window.iMaximumHealthBarInclusive > 1000u ||
			window.iMaximumHealthBarInclusive <= window.iMinimumHealthBarExclusive || window.PatternIds.empty() ||
			window.PatternIds.size() > MAX_VALTAN_BATTLE_PREVIEW_STEPS_PER_WINDOW)
		{
			return false;
		}

		encodedBytes += sizeof(uint16_t) * 3u + window.strWindowId.size() + window.strSelectionSetId.size() +
						window.strCompatibilityRotationId.size() + sizeof(uint32_t) * 3u + sizeof(uint8_t);

		for (const auto& id : window.PatternIds)
		{
			if (!Is_Valid_StableId(id, false))
			{
				return false;
			}

			encodedBytes += sizeof(uint16_t) + id.size();
		}
	}

	for (const auto& mechanic : preview.Mechanics)
	{
		if (!Is_Valid_StableId(mechanic.strMechanicId, false) || !Is_Valid_StableId(mechanic.strPatternId, false) ||
			mechanic.iHealthBar < 1u || mechanic.iHealthBar > 1000u || mechanic.iTriggerOrder < 1u ||
			mechanic.iTriggerOrder > 100000u)
		{
			return false;
		}

		encodedBytes += sizeof(uint16_t) * 2u + mechanic.strMechanicId.size() + mechanic.strPatternId.size() +
						sizeof(uint32_t) * 2u;
	}

	return true;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_ValtanPatternFlowStart(const C2S_DEBUG_VALTAN_PATTERN_FLOW_START& message)
{
	if (0u == message.iRequestSequence || !message.ExpectedDefinitionRevision.Is_Valid() ||
		!Is_Valid_StableId(message.strBossPlacementId, false) || !Is_Valid_StableId(message.strFlowId, false) ||
		!Is_Valid_ValtanPatternFlowRevision(message.strFlowRevision, false) ||
		!Is_Valid_StableId(message.strStartSlotId, false) ||
		message.iInterStepPursuitMs < MIN_VALTAN_PATTERN_FLOW_INTER_STEP_PURSUIT_MS ||
		message.iInterStepPursuitMs > MAX_VALTAN_PATTERN_FLOW_INTER_STEP_PURSUIT_MS || message.Slots.empty() ||
		message.Slots.size() > MAX_VALTAN_PATTERN_FLOW_SLOTS)
	{
		return false;
	}

	/* slot 중복·시작 slot 포함·정의 조회는 Server가 판정한다. 형식이 맞는 요청은 typed 거절 결과를 받을 수 있게 한다. */
	if (!all_of(message.Slots.begin(), message.Slots.end(), Is_Valid_ValtanPatternFlowSlot))
	{
		return false;
	}

	/* 직접 구성한 wire ID가 길어도 전체 payload와 header가 공용 64 KiB frame 상한 안에 들도록 검사한다. */
	size_t encodedBytes = sizeof(uint32_t) * 2u + GAMEPLAY_DATA_REVISION_BYTES + sizeof(uint8_t);

	for (const string_view value :
		 {string_view(message.strBossPlacementId),
		  string_view(message.strFlowId),
		  string_view(message.strFlowRevision),
		  string_view(message.strStartSlotId)})
	{
		encodedBytes += sizeof(uint16_t) + value.size();
	}

	for (const VALTAN_PATTERN_FLOW_SLOT_WIRE& slot : message.Slots)
	{
		encodedBytes += sizeof(uint16_t) + slot.strSlotId.size();
		encodedBytes += sizeof(uint16_t) + slot.strPatternId.size();
	}

	encodedBytes += sizeof(uint8_t);

	// 판단 1. 전투 미리보기 사본은 그 사본을 지원하는 발탄 흐름에서만 검증한다. 다른 흐름에 미리보기 필드가 붙으면 시작 요청이 일관되지 않다.
	if (message.BattlePreview && (message.strFlowId != VALTAN_BATTLE_PATTERNS_FLOW_ID ||
								  !Is_Valid_ValtanBattlePreview(*message.BattlePreview, encodedBytes)))
	{
		return false;
	}

	return encodedBytes <= MAX_PACKET_BYTES - PACKET_HEADER_BYTES;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_ValtanPatternFlowStop(const C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& message)
{
	return 0u != message.iControlSequence && Is_Valid_StableId(message.strFlowId, false) &&
		   0u != message.iRoomFlowEpoch;
}

// 주요 호출 · PacketFields::Is_Valid_ValtanPatternFlowResult, Read_Message
bool Is_Accepted_ValtanPatternFlowResult(const VALTAN_PATTERN_FLOW_RESULT result)
{
	return VALTAN_PATTERN_FLOW_RESULT::QUEUED == result || VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED == result;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_ValtanPatternFlowResult(const S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& message)
{
	const uint8_t rawCommand = static_cast<uint8_t>(message.eCommand);
	const uint8_t rawResult = static_cast<uint8_t>(message.eResult);

	if (0u == message.iCommandSequence || rawCommand >= static_cast<uint8_t>(VALTAN_PATTERN_FLOW_COMMAND::END) ||
		rawResult >= static_cast<uint8_t>(VALTAN_PATTERN_FLOW_RESULT::END) ||
		!Is_Valid_StableId(message.strFlowId, false))
	{
		return false;
	}

	const bool accepted = Is_Accepted_ValtanPatternFlowResult(message.eResult);
	const bool stopRejection = VALTAN_PATTERN_FLOW_COMMAND::STOP_AFTER_CURRENT == message.eCommand && !accepted;

	if (!Is_Valid_ValtanPatternFlowRevision(message.strFlowRevision, stopRejection))
	{
		return false;
	}

	// 판단 1. 제어 요청을 수락한 경우와 거절한 경우가 요구하는 실행 정보가 다르므로 결과에 맞는 필드를 대조한다.
	if (accepted)
	{
		return 0u != message.iRoomFlowEpoch && message.PinnedDefinitionRevision.Is_Valid() && message.strReason.empty();
	}

	return !message.PinnedDefinitionRevision.Is_Valid() &&
		   Is_Valid_BoundedReason(message.strReason, MAX_VALTAN_PATTERN_FLOW_REASON_BYTES, false);
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_ValtanPatternFlowLifecycle(const S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& message)
{
	const uint8_t rawState = static_cast<uint8_t>(message.eState);

	if (0u == message.iRequestSequence || !Is_Valid_StableId(message.strBossPlacementId, false) ||
		!Is_Valid_StableId(message.strFlowId, false) ||
		!Is_Valid_ValtanPatternFlowRevision(message.strFlowRevision, false) ||
		!Is_Valid_StableId(message.strStartSlotId, false) ||
		rawState >= static_cast<uint8_t>(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::END) || 0u == message.iSlotCount ||
		message.iSlotCount > MAX_VALTAN_PATTERN_FLOW_SLOTS)
	{
		return false;
	}

	const bool rejected = VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED == message.eState;
	const bool aborted = VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED == message.eState;

	// 판단 1. 시작 전 거절과 이미 방에서 실행 중인 흐름은 같은 실행 회차를 요구할 수 없다. 거절 통지를 별도로 판정한다.
	if (rejected)
	{
		return 0u == message.iRoomFlowEpoch && 0u == message.iPatternSequence && message.strCurrentSlotId.empty() &&
			   message.strCurrentPatternId.empty() && 0u == message.iCurrentSlotOrdinal &&
			   !message.PinnedDefinitionRevision.Is_Valid() &&
			   Is_Valid_BoundedReason(message.strReason, MAX_VALTAN_PATTERN_FLOW_REASON_BYTES, false);
	}

	if (0u == message.iRoomFlowEpoch || !message.PinnedDefinitionRevision.Is_Valid() ||
		!Is_Valid_StableId(message.strCurrentSlotId, false) || !Is_Valid_StableId(message.strCurrentPatternId, false) ||
		0u == message.iCurrentSlotOrdinal || message.iCurrentSlotOrdinal > message.iSlotCount ||
		(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING != message.eState && 0u == message.iPatternSequence))
	{
		return false;
	}

	return Is_Valid_BoundedReason(message.strReason, MAX_VALTAN_PATTERN_FLOW_REASON_BYTES, !aborted) &&
		   (aborted || message.strReason.empty());
}

// 호출 · PacketFields::Is_Valid_ValtanDecisionTrace
bool Is_Valid_ValtanDecisionTraceCandidate(const VALTAN_DECISION_TRACE_CANDIDATE_WIRE& candidate)
{
	// 판단 1. 후보의 패턴을 식별할 수 있고 제외 마스크에 알려진 이유만 있어야 선택 기록을 도구에서 재현할 수 있다.
	if (!Is_Valid_StableId(candidate.strPatternId, false) ||
		0u != (candidate.iExclusionMask & ~VALTAN_DECISION_TRACE_KNOWN_EXCLUSION_MASK) ||
		candidate.iWeightEndExclusive < candidate.iWeightBeginInclusive)
	{
		return false;
	}

	const uint64_t interval = candidate.iWeightEndExclusive - candidate.iWeightBeginInclusive;

	if (0u == candidate.iEffectiveWeight)
	{
		return 0u == candidate.iWeightBeginInclusive && 0u == candidate.iWeightEndExclusive;
	}

	return interval == candidate.iEffectiveWeight;
}

// 주요 호출 · PacketFields::Is_Valid_ValtanDecisionTraceResponse, PacketFields::Read_ValtanDecisionTrace
bool Is_Valid_ValtanDecisionTrace(const VALTAN_DECISION_TRACE_WIRE& trace)
{
	const uint8_t rawSource = static_cast<uint8_t>(trace.eSource);
	const uint8_t rawPendingSource = static_cast<uint8_t>(trace.ePendingSource);
	const uint8_t rawResult = static_cast<uint8_t>(trace.eResult);

	// 판단 1. 추적 행에는 기록 순번과 대상 패턴 회차가 필요하다. 이 둘이 없으면 다른 실행의 후보 목록과 구별할 수 없다.
	//   추적·기대 회차 번호, 현재/최대 HP와 페이즈 및 표적 거리가 실제 전투 범위인지 먼저 본다. 거리 NaN은 0 거리로 대체하지 않는다.
	//   선택·대기 출처와 결과 열거값, 선택적인 세 ID와 후보 목록 크기를 확인한다. 총 가중치가 양수인 추첨만 티켓이 그보다 작아야 한다. 실패한 추적은 유효한 선택 기록으로 인정하지 않는다.
	if (0u == trace.iTraceSequence || 0u == trace.iExpectedPatternSequence || 0u == trace.iMaximumHp ||
		trace.iMaximumHp > MAX_BOSS_HP || trace.iCurrentHp > trace.iMaximumHp || 0u == trace.iGameplayPhase ||
		!isfinite(trace.fTargetDistance) || trace.fTargetDistance < 0.f ||
		rawSource >= static_cast<uint8_t>(VALTAN_DECISION_TRACE_SOURCE::END) ||
		rawPendingSource >= static_cast<uint8_t>(VALTAN_DECISION_TRACE_SOURCE::END) ||
		rawResult >= static_cast<uint8_t>(VALTAN_DECISION_TRACE_RESULT::END) ||
		!Is_Valid_StableId(trace.strRotationId, true) || !Is_Valid_StableId(trace.strPendingPatternId, true) ||
		!Is_Valid_StableId(trace.strSelectedPatternId, true) ||
		trace.Candidates.size() > MAX_VALTAN_DECISION_TRACE_CANDIDATES ||
		(0u != trace.iTotalWeight && trace.iRandomTicket >= trace.iTotalWeight))
	{
		return false;
	}

	size_t selectedCount = 0u;

	for (size_t index = 0u; index < trace.Candidates.size(); ++index)
	{
		const VALTAN_DECISION_TRACE_CANDIDATE_WIRE& candidate = trace.Candidates[index];

		if (!Is_Valid_ValtanDecisionTraceCandidate(candidate))
		{
			return false;
		}

		for (size_t other = index + 1u; other < trace.Candidates.size(); ++other)
		{
			if (candidate.strPatternId == trace.Candidates[other].strPatternId)
			{
				return false;
			}
		}

		if (candidate.isSelected)
		{
			++selectedCount;

			if (candidate.strPatternId != trace.strSelectedPatternId)
			{
				return false;
			}
		}
	}

	if (VALTAN_DECISION_TRACE_RESULT::SELECTED == trace.eResult)
	{
		return !trace.strSelectedPatternId.empty() && 1u == selectedCount;
	}

	return trace.strSelectedPatternId.empty() && 0u == selectedCount;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_ValtanDecisionTraceQuery(const C2S_VALTAN_DECISION_TRACE_QUERY& message)
{
	return 0u != message.iRequestSequence && Is_Valid_StableId(message.strBossPlacementId, false);
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_ValtanDecisionTraceResponse(const S2C_VALTAN_DECISION_TRACE_RESPONSE& message)
{
	const uint8_t rawResult = static_cast<uint8_t>(message.eResult);

	// 판단 1. 추적 조회 응답 역시 요청 번호와 보스 배치가 있어야 클라이언트가 대기 중인 조회에 연결할 수 있다.
	if (0u == message.iRequestSequence || !Is_Valid_StableId(message.strBossPlacementId, false) ||
		rawResult >= static_cast<uint8_t>(VALTAN_DECISION_TRACE_QUERY_RESULT::END))
	{
		return false;
	}

	if (VALTAN_DECISION_TRACE_QUERY_RESULT::TRACE == message.eResult)
	{
		return message.DefinitionRevision.Is_Valid() && Is_Valid_ValtanDecisionTrace(message.Trace);
	}

	return Has_Empty_ValtanDecisionTracePayload(message);
}

// 호출 · Write_Message
bool Write_ValtanDecisionTrace(CPacketWriter& writer, const VALTAN_DECISION_TRACE_WIRE& trace)
{
	// 판단 1. 보스 판단 기록과 후보들의 관계를 먼저 검사한다. 일관되지 않은 기록으로 wire 버퍼를 채우지 않는다.
	if (!Is_Valid_ValtanDecisionTrace(trace))
	{
		return false;
	}

	Write_U64(writer, trace.iTraceSequence);
	writer.Write_U32(trace.iServerTick);
	writer.Write_U32(trace.iPatternSequenceBeforeDecision);
	writer.Write_U32(trace.iExpectedPatternSequence);
	writer.Write_U64(trace.iCurrentHp);
	writer.Write_U64(trace.iMaximumHp);
	writer.Write_U32(trace.iHealthBar);
	writer.Write_U8(trace.iGameplayPhase);
	writer.Write_U32(trace.iTargetNetEntityId);
	writer.Write_F32(trace.fTargetDistance);
	writer.Write_U8(trace.isIntroPatternConsumed ? 1u : 0u);
	writer.Write_U32(trace.iRotationStepIndex);
	writer.Write_U8(static_cast<uint8_t>(trace.eSource));
	writer.Write_U8(static_cast<uint8_t>(trace.eResult));

	if (!writer.Write_String(trace.strRotationId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(trace.strPendingPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(trace.ePendingSource));

	if (!writer.Write_String(trace.strSelectedPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	Write_U64(writer, trace.iRawRandomInput);
	Write_U64(writer, trace.iMixedRandomValue);
	Write_U64(writer, trace.iTotalWeight);
	Write_U64(writer, trace.iRandomTicket);
	writer.Write_U8(trace.isMaximumConsecutiveRelaxed ? 1u : 0u);
	writer.Write_U8(trace.areCandidatesTruncated ? 1u : 0u);
	writer.Write_U16(static_cast<uint16_t>(trace.Candidates.size()));

	for (const VALTAN_DECISION_TRACE_CANDIDATE_WIRE& candidate : trace.Candidates)
	{
		if (!writer.Write_String(candidate.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
		{
			return false;
		}

		writer.Write_U32(candidate.iExclusionMask);
		writer.Write_U32(candidate.iAuthoredWeight);
		writer.Write_U32(candidate.iEffectiveWeight);
		writer.Write_U32(candidate.iCooldownRemainingTicks);
		writer.Write_U32(candidate.iConsecutiveUses);
		writer.Write_U32(candidate.iMaximumConsecutiveUses);
		Write_U64(writer, candidate.iWeightBeginInclusive);
		Write_U64(writer, candidate.iWeightEndExclusive);
		writer.Write_U8(candidate.isSelected ? 1u : 0u);
	}

	return true;
}

// 호출 · Read_Message
bool Read_ValtanDecisionTrace(CPacketReader& reader, VALTAN_DECISION_TRACE_WIRE& trace)
{
	VALTAN_DECISION_TRACE_WIRE decoded{};
	uint8_t rawIntroConsumed = 0u;
	uint8_t rawSource = 0u;
	uint8_t rawResult = 0u;
	uint8_t rawPendingSource = 0u;
	uint8_t rawRelaxed = 0u;
	uint8_t rawTruncated = 0u;
	uint16_t candidateCount = 0u;

	// 판단 1. 추적 순번과 서버 틱을 포함한 고정 부분부터 읽어 각 후보가 어느 결정에 속하는지 정한다.
	//   추적 순번·서버 틱·회차·HP·페이즈와 표적을 먼저 읽는다. 입장 소비는 0/1, 선택 출처·결과는 등록된 값일 때에만 이어서 회전·대기·선택 패턴을 읽는다.
	//   난수 입력·혼합값·총 가중치·티켓 뒤에는 완화/잘림 플래그가 0/1이어야 하고 후보 수는 상한 안이어야 한다. 이후에만 후보 배열을 읽는다.
	//   어느 지점에서든 실패하면 뒤 필드는 읽지 않고 호출자의 trace도 교체하지 않는다. 앞에서 소비한 바이트와 실패한 문자열의 길이 필드는 reader에서 복구되지 않는다.
	if (!Read_U64(reader, decoded.iTraceSequence) || !reader.Read_U32(decoded.iServerTick) ||
		!reader.Read_U32(decoded.iPatternSequenceBeforeDecision) ||
		!reader.Read_U32(decoded.iExpectedPatternSequence) || !reader.Read_U64(decoded.iCurrentHp) ||
		!reader.Read_U64(decoded.iMaximumHp) || !reader.Read_U32(decoded.iHealthBar) ||
		!reader.Read_U8(decoded.iGameplayPhase) || !reader.Read_U32(decoded.iTargetNetEntityId) ||
		!reader.Read_F32(decoded.fTargetDistance) || !reader.Read_U8(rawIntroConsumed) || rawIntroConsumed > 1u ||
		!reader.Read_U32(decoded.iRotationStepIndex) || !reader.Read_U8(rawSource) ||
		rawSource >= static_cast<uint8_t>(VALTAN_DECISION_TRACE_SOURCE::END) || !reader.Read_U8(rawResult) ||
		rawResult >= static_cast<uint8_t>(VALTAN_DECISION_TRACE_RESULT::END) ||
		!reader.Read_String(decoded.strRotationId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strPendingPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U8(rawPendingSource) ||
		rawPendingSource >= static_cast<uint8_t>(VALTAN_DECISION_TRACE_SOURCE::END) ||
		!reader.Read_String(decoded.strSelectedPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!Read_U64(reader, decoded.iRawRandomInput) || !Read_U64(reader, decoded.iMixedRandomValue) ||
		!Read_U64(reader, decoded.iTotalWeight) || !Read_U64(reader, decoded.iRandomTicket) ||
		!reader.Read_U8(rawRelaxed) || rawRelaxed > 1u || !reader.Read_U8(rawTruncated) || rawTruncated > 1u ||
		!reader.Read_U16(candidateCount) || candidateCount > MAX_VALTAN_DECISION_TRACE_CANDIDATES)
	{
		return false;
	}

	decoded.isIntroPatternConsumed = 0u != rawIntroConsumed;
	decoded.eSource = static_cast<VALTAN_DECISION_TRACE_SOURCE>(rawSource);
	decoded.eResult = static_cast<VALTAN_DECISION_TRACE_RESULT>(rawResult);
	decoded.ePendingSource = static_cast<VALTAN_DECISION_TRACE_SOURCE>(rawPendingSource);
	decoded.isMaximumConsecutiveRelaxed = 0u != rawRelaxed;
	decoded.areCandidatesTruncated = 0u != rawTruncated;
	decoded.Candidates.reserve(candidateCount);

	for (uint16_t index = 0u; index < candidateCount; ++index)
	{
		VALTAN_DECISION_TRACE_CANDIDATE_WIRE candidate{};
		uint8_t rawSelected = 0u;

		if (!reader.Read_String(candidate.strPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!reader.Read_U32(candidate.iExclusionMask) || !reader.Read_U32(candidate.iAuthoredWeight) ||
			!reader.Read_U32(candidate.iEffectiveWeight) || !reader.Read_U32(candidate.iCooldownRemainingTicks) ||
			!reader.Read_U32(candidate.iConsecutiveUses) || !reader.Read_U32(candidate.iMaximumConsecutiveUses) ||
			!Read_U64(reader, candidate.iWeightBeginInclusive) || !Read_U64(reader, candidate.iWeightEndExclusive) ||
			!reader.Read_U8(rawSelected) || rawSelected > 1u)
		{
			return false;
		}

		candidate.isSelected = 0u != rawSelected;
		decoded.Candidates.push_back(move(candidate));
	}

	if (!Is_Valid_ValtanDecisionTrace(decoded))
	{
		return false;
	}

	trace = move(decoded);

	return true;
}

// 호출 · PacketFields::Is_Valid_KoukuSaydonTestRequestShape, Write_Message
bool Is_Valid_KoukuSaydonTestOperation(const KOUKUSAYDON_PATTERN_TEST_OPERATION operation)
{
	return static_cast<uint8_t>(operation) < static_cast<uint8_t>(KOUKUSAYDON_PATTERN_TEST_OPERATION::END);
}

// 주요 호출 · PacketFields::Is_Valid_KoukuSaydonTestRequestShape, PacketFields::Read_KoukuSaydonTestScope
bool Is_Valid_KoukuSaydonTestScope(const KOUKUSAYDON_PATTERN_TEST_SCOPE& scope)
{
	return Is_Known_World_Id(scope.eWorldId) && Is_Valid_StableId(scope.strEncounterId, false) &&
		   Is_Valid_StableId(scope.strBossPlacementId, true) && Is_Valid_StableId(scope.strBossArchetypeId, true) &&
		   (scope.strGateId.empty() || scope.strGateId == "GATE1" || scope.strGateId == "GATE2" ||
			scope.strGateId == "GATE3" || scope.strGateId == "BINGO") &&
		   scope.ExpectedGameplayRevision.Is_Valid() && 0u != scope.iExpectedSourceRevision;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_KoukuSaydonTestRequestShape(
	const uint32_t requestSequence,
	const KOUKUSAYDON_PATTERN_TEST_OPERATION operation,
	const KOUKUSAYDON_PATTERN_TEST_SCOPE& scope,
	const string& patternId,
	const string& bundleId,
	const uint32_t expectedEpoch)
{
	using OP = KOUKUSAYDON_PATTERN_TEST_OPERATION;

	// 판단 1. 쿠크 테스트의 동작과 범위, 요청 순번이 유효해야 이후의 패턴·번들 ID가 어떤 선택을 뜻하는지 판단할 수 있다.
	if (0u == requestSequence || !Is_Valid_KoukuSaydonTestOperation(operation) || !Is_Valid_KoukuSaydonTestScope(scope))
	{
		return false;
	}

	if (operation == OP::STOP)
	{
		return expectedEpoch != 0u && patternId.empty() && Is_Valid_StableId(bundleId, true);
	}

	if (operation == OP::PLAY_BUNDLE || operation == OP::RESTART_BUNDLE)
	{
		return patternId.empty() && Is_Valid_StableId(bundleId, false) && !scope.strGateId.empty() &&
			   (operation == OP::RESTART_BUNDLE ? expectedEpoch != 0u : expectedEpoch == 0u);
	}

	return bundleId.empty() && expectedEpoch == 0u && Is_Valid_StableId(scope.strBossPlacementId, false) &&
		   Is_Valid_StableId(scope.strBossArchetypeId, false) &&
		   (operation == OP::PLAY_SELECTED ? Is_Valid_StableId(patternId, false) : patternId.empty());
}

// 호출 · Write_Message
bool Write_KoukuSaydonTestScope(CPacketWriter& writer, const KOUKUSAYDON_PATTERN_TEST_SCOPE& scope)
{
	// 판단 1. 쿠크 테스트 범위에 맞는 월드와 실행 대상인지 확인한 후 그 범위를 패킷에 쓴다.
	if (!Is_Valid_KoukuSaydonTestScope(scope))
	{
		return false;
	}

	writer.Write_U16(static_cast<uint16_t>(scope.eWorldId));

	if (!writer.Write_String(scope.strEncounterId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	if (!writer.Write_String(scope.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	if (!writer.Write_String(scope.strBossArchetypeId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	if (!Write_GameplayDataRevision(writer, scope.ExpectedGameplayRevision))
	{
		return false;
	}

	writer.Write_U32(scope.iExpectedSourceRevision);
	writer.Write_U8(scope.DraftRowsRevision.Is_Valid() ? 1u : 0u);

	if (scope.DraftRowsRevision.Is_Valid() && !Write_GameplayDataRevision(writer, scope.DraftRowsRevision))
	{
		return false;
	}

	return writer.Write_String(scope.strGateId, MAX_STABLE_NETWORK_ID_BYTES);
}

// 호출 · Read_Message
bool Read_KoukuSaydonTestScope(CPacketReader& reader, KOUKUSAYDON_PATTERN_TEST_SCOPE& scope)
{
	KOUKUSAYDON_PATTERN_TEST_SCOPE decoded{};
	uint16_t rawWorld = 0u;
	uint8_t hasDraft = 0u;

	// 판단 1. 범위를 구성하는 월드와 조우 ID 등을 모두 읽어야 테스트가 대상으로 삼는 전투를 식별할 수 있다.
	if (!reader.Read_U16(rawWorld) || !reader.Read_String(decoded.strEncounterId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strBossArchetypeId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!Read_GameplayDataRevision(reader, decoded.ExpectedGameplayRevision) ||
		!reader.Read_U32(decoded.iExpectedSourceRevision) || !reader.Read_U8(hasDraft) || hasDraft > 1u ||
		(hasDraft && !Read_GameplayDataRevision(reader, decoded.DraftRowsRevision)) ||
		!reader.Read_String(decoded.strGateId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(rawWorld);

	if (!Is_Valid_KoukuSaydonTestScope(decoded))
	{
		return false;
	}

	scope = move(decoded);

	return true;
}

// 요청 전체를 쓰기 전에 wire 상한을 계산한다. stable ID의 의미와 관문 소유권은 Server가 게시본에 대조한다.
// 호출 · Write_Message
bool Is_Valid_KoukuRaidFlowPreview(const KOUKU_RAID_FLOW_PREVIEW_WIRE& flow, size_t& bytes)
{
	// 판단 1. 쿠크 실행 미리보기는 흐름 ID와 출처 식별 정보가 유효해야 한다. 그래야 편집한 경로를 원래 레이드 정의에 연결할 수 있다.
	if (!Is_Valid_StableId(flow.strFlowId, false) || !Is_Valid_StableId(flow.strLoopStartEntryId, true) ||
		!Is_Valid_StableId(flow.strBingoSpecialPatternId, true) || flow.Entries.empty() ||
		flow.Entries.size() > MAX_KOUKU_RAID_FLOW_PREVIEW_ENTRIES ||
		flow.EntryGroups.size() > MAX_KOUKU_RAID_FLOW_PREVIEW_GROUPS)
	{
		return false;
	}

	bytes += sizeof(uint16_t) * 4u + sizeof(uint8_t) + flow.strFlowId.size() + flow.strLoopStartEntryId.size() +
			 flow.strBingoSpecialPatternId.size();

	for (const auto& entry : flow.Entries)
	{
		if (!Is_Valid_StableId(entry.strEntryId, false) || !Is_Valid_StableId(entry.strTargetId, false) ||
			entry.iWaitAfterMs > 600000u)
		{
			return false;
		}

		bytes += sizeof(uint16_t) * 2u + entry.strEntryId.size() + entry.strTargetId.size() + sizeof(uint8_t) +
				 sizeof(uint32_t);
	}

	for (const auto& group : flow.EntryGroups)
	{
		if (!Is_Valid_StableId(group.strGroupId, false) || !Is_Valid_StableId(group.strStartEntryId, false) ||
			!Is_Valid_StableId(group.strEndEntryId, false) ||
			(group.RepeatUntilHealthBars && *group.RepeatUntilHealthBars > 1000u) ||
			(!group.RepeatUntilHealthBars && group.bTransitionAtGroupEnd))
		{
			return false;
		}

		bytes += sizeof(uint16_t) * 3u + group.strGroupId.size() + group.strStartEntryId.size() +
				 group.strEndEntryId.size() + sizeof(uint8_t) * 2u +
				 (group.RepeatUntilHealthBars ? sizeof(uint32_t) : 0u);
	}

	return true;
}

NS_END

// 호출 · Read_Message, CNetworkManager::Send_DebugKillGateBosses(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_KILL_GATE_BOSSES& message)
{
	// 판단 1. 어느 월드의 어떤 보스를 종료할지 식별할 요청 순번과 보스 원형 ID가 필요하다.
	if (!message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.strExpectedBossArchetypeId.empty() || message.strExpectedBossArchetypeId.size() > 128u)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));

	return writer.Write_String(message.strExpectedBossArchetypeId, 128u);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_KILL_GATE_BOSSES 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugKillGateBosses가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_KILL_GATE_BOSSES& message)
{
	C2S_DEBUG_KILL_GATE_BOSSES staged{};
	uint16_t world{};

	if (!reader.Read_U32(staged.iRequestSequence) || !reader.Read_U16(world) ||
		!reader.Read_String(staged.strExpectedBossArchetypeId, 128u))
	{
		return false;
	}

	staged.eWorldId = static_cast<WORLD_ID>(world);
	CPacketWriter validation;

	// 판단 1. 읽어 둔 원형 ID가 송신 측과 같은 길이·필수값 검사를 통과해야 현재 관문의 처치 요청으로 넘긴다.
	if (!Write_Message(validation, staged))
	{
		return false;
	}

	message = move(staged);

	return true;
}

// 호출 · Read_Message, CGameRoom::Handle_DebugKillGateBosses(GameRoom_GateProgress.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_KILL_GATE_BOSSES_RESULT& message)
{
	// 판단 1. 처치 수와 결과가 어긋나지 않아야 한다. 관문의 보스 두 마리를 넘는 수는 통지하지 않는다.
	if (!message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eResult >= DEBUG_KILL_GATE_BOSSES_RESULT::END || message.iKilledCount > 2u ||
		(message.eResult == DEBUG_KILL_GATE_BOSSES_RESULT::ACCEPTED ? !message.iKilledCount
																	: message.iKilledCount != 0u))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U8(message.iKilledCount);

	return true;
}

// 호출 · CNetworkManager::Handle_DebugKillGateBossesResult(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_KILL_GATE_BOSSES_RESULT& message)
{
	S2C_DEBUG_KILL_GATE_BOSSES_RESULT staged{};
	uint16_t world{};
	uint8_t result{};

	if (!reader.Read_U32(staged.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(result) ||
		!reader.Read_U8(staged.iKilledCount))
	{
		return false;
	}

	staged.eWorldId = static_cast<WORLD_ID>(world);
	staged.eResult = static_cast<DEBUG_KILL_GATE_BOSSES_RESULT>(result);
	CPacketWriter validation;

	// 판단 1. 승인·거절 결과와 실제 처치 수의 조합을 다시 검사해 불가능한 처치 결과를 배제한다.
	if (!Write_Message(validation, staged))
	{
		return false;
	}

	message = staged;

	return true;
}

// 호출 · CNetworkManager::Send_DebugEnterKoukuSaydonArena(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA& message)
{
	// 판단 1. 디버그 입장 요청은 순번 하나로 식별한다. 기본값 0이면 전송하지 않는다.
	if (0u == message.iRequestSequence)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugEnterKoukuSaydonArena가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA& message)
{
	C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA decoded{};

	// 판단 1. 쿠크 아레나 입장에 대응시킬 수 있는 0이 아닌 요청 순번만 받는다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_MarioMove(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_MARIO_MOVE& message)
{
	// 판단 1. 마리오 레일 이동에 사용할 입력 순번·월드·방향을 정할 수 있어야 한다.
	if (0u == message.iClientSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eDirection >= MARIO_DIRECTION::END)
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eDirection));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_MARIO_MOVE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_MarioMove가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_MARIO_MOVE& message)
{
	C2S_MARIO_MOVE decoded{};
	uint16_t world = 0u;
	uint8_t direction = 0u;

	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U16(world) || !reader.Read_U8(direction))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eDirection = static_cast<MARIO_DIRECTION>(direction);

	// 판단 1. 전송 정수를 이동 방향으로 바꾼 뒤 등록된 방향과 월드인지 확인한다.
	if (0u == decoded.iClientSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		decoded.eDirection >= MARIO_DIRECTION::END)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugMarioJump(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_MARIO_JUMP& message)
{
	// 판단 1. 디버그 점프에는 좌우 중 한 방향이 필요하다. 미지정 방향을 움직임으로 보내지 않는다.
	if (0u == message.iClientSequence || !Is_Known_World_Id(message.eWorldId) ||
		(message.eDirection != MARIO_DIRECTION::LEFT && message.eDirection != MARIO_DIRECTION::RIGHT))
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eDirection));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_MARIO_JUMP 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugMarioJump가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_MARIO_JUMP& message)
{
	C2S_DEBUG_MARIO_JUMP decoded{};
	uint16_t world = 0u;
	uint8_t direction = 0u;

	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U16(world) || !reader.Read_U8(direction))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eDirection = static_cast<MARIO_DIRECTION>(direction);

	// 판단 1. 좌우 값만 레일 점프 요청으로 받아 임의의 방향 바이트가 이동을 만들지 않게 한다.
	if (0u == decoded.iClientSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		(decoded.eDirection != MARIO_DIRECTION::LEFT && decoded.eDirection != MARIO_DIRECTION::RIGHT))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Handle_DebugMarioJump(GameRoom_KoukuPlayerCommands.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_MARIO_JUMP_RESULT& message)
{
	// 판단 1. 점프 결과는 원래 입력 순번과 월드에 대응하고 알려진 결과 코드로 표현돼야 한다.
	if (0u == message.iClientSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eResult >= DEBUG_MARIO_JUMP_RESULT::END)
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));

	return true;
}

// 호출 · CNetworkManager::Handle_DebugMarioJumpResult(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_MARIO_JUMP_RESULT& message)
{
	S2C_DEBUG_MARIO_JUMP_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t result = 0u;

	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U16(world) || !reader.Read_U8(result))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eResult = static_cast<DEBUG_MARIO_JUMP_RESULT>(result);

	// 판단 1. 읽은 결과 코드가 점프 결과 범위 안이어야 해당 입력에 대한 서버 응답으로 전달한다.
	if (0u == decoded.iClientSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		decoded.eResult >= DEBUG_MARIO_JUMP_RESULT::END)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_MarioReturn(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_MARIO_RETURN& message)
{
	// 판단 1. 어떤 입력과 월드의 마리오 복귀인지 정해진 경우만 서버로 보낸다.
	if (0u == message.iClientSequence || !Is_Known_World_Id(message.eWorldId))
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_MARIO_RETURN 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_MarioReturn가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_MARIO_RETURN& message)
{
	C2S_MARIO_RETURN decoded{};
	uint16_t world = 0u;

	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U16(world))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);

	// 판단 1. 복귀 명령의 월드와 입력 순번을 확인한 후 방에 전달할 값을 완성한다.
	if (0u == decoded.iClientSequence || !Is_Known_World_Id(decoded.eWorldId))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Handle_MarioReturn(GameRoom_KoukuPlayerCommands.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_MARIO_RETURN_RESULT& message)
{
	// 판단 1. 복귀 응답에 알 수 없는 결과나 원래 요청을 찾을 수 없는 순번을 담지 않는다.
	if (0u == message.iClientSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eResult >= MARIO_RETURN_RESULT::END)
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));

	return true;
}

// 호출 · CNetworkManager::Handle_MarioReturnResult(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_MARIO_RETURN_RESULT& message)
{
	S2C_MARIO_RETURN_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t result = 0u;

	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U16(world) || !reader.Read_U8(result))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eResult = static_cast<MARIO_RETURN_RESULT>(result);

	// 판단 1. 수신한 월드·순번·복귀 결과가 서로 해석 가능한 값이어야 클라이언트에 넘긴다.
	if (0u == decoded.iClientSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		decoded.eResult >= MARIO_RETURN_RESULT::END)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugBingoFill(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_BINGO_FILL& message)
{
	// 판단 1. 빙고 칸 마스크에 실제 보드 밖의 비트가 있으면 채우기 명령을 쓰지 않는다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		0u != (message.iCellMask & ~KOUKU_BINGO_ALL_CELLS_MASK))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U32(message.iCellMask);
	writer.Write_U8(message.bReset ? 1u : 0u);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_BINGO_FILL 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugBingoFill가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_BINGO_FILL& message)
{
	C2S_DEBUG_BINGO_FILL decoded{};
	uint16_t rawWorldId = 0u;
	uint8_t rawReset = 0u;

	// 판단 1. 보드 마스크의 허용 비트와 초기화 플래그의 0·1 표현을 모두 확인한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence || !reader.Read_U16(rawWorldId) ||
		!Is_Known_World_Id(static_cast<WORLD_ID>(rawWorldId)) || !reader.Read_U32(decoded.iCellMask) ||
		0u != (decoded.iCellMask & ~KOUKU_BINGO_ALL_CELLS_MASK) || !reader.Read_U8(rawReset) || rawReset > 1u)
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(rawWorldId);
	decoded.bReset = 0u != rawReset;
	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugBingoBomb(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_BINGO_BOMB& message)
{
	// 판단 1. 디버그 폭탄은 어느 월드에 보낼 요청인지 식별돼야 한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_BINGO_BOMB 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugBingoBomb가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_BINGO_BOMB& message)
{
	C2S_DEBUG_BINGO_BOMB decoded{};
	uint16_t rawWorldId = 0u;

	// 판단 1. 폭탄 요청의 월드 번호가 실제 월드를 가리키는지 확인한 뒤 내부 enum으로 바꾼다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence || !reader.Read_U16(rawWorldId) ||
		!Is_Known_World_Id(static_cast<WORLD_ID>(rawWorldId)))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(rawWorldId);
	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugBingoHammer(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_BINGO_HAMMER& message)
{
	// 판단 1. 디버그 망치의 요청 순번이 없거나 월드를 모르면 어느 보드의 실행인지 구별할 수 없다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_BINGO_HAMMER 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugBingoHammer가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_BINGO_HAMMER& message)
{
	C2S_DEBUG_BINGO_HAMMER decoded{};
	uint16_t rawWorldId = 0u;

	// 판단 1. 잘린 순번이나 알려지지 않은 월드는 빙고 망치 요청으로 넘기지 않는다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence || !reader.Read_U16(rawWorldId) ||
		!Is_Known_World_Id(static_cast<WORLD_ID>(rawWorldId)))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(rawWorldId);
	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugSetMadnessForm(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_SET_MADNESS_FORM& message)
{
	// 판단 1. 광기 변신 요청은 해당 월드가 알고 있는 변신 종류로만 작성한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		!Is_Valid_PlayerMadnessForm(message.eForm))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eForm));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_SET_MADNESS_FORM 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugSetMadnessForm가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_SET_MADNESS_FORM& message)
{
	C2S_DEBUG_SET_MADNESS_FORM decoded{};
	uint16_t world = 0u;
	uint8_t form = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(form))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eForm = static_cast<PLAYER_MADNESS_FORM>(form);

	// 판단 1. 숫자로 읽은 변신 형태가 등록된 값이어야 캐릭터 상태 변경에 사용할 수 있다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		!Is_Valid_PlayerMadnessForm(decoded.eForm))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Handle_DebugSetMadnessForm(GameRoom_KoukuPlayerCommands.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_SET_MADNESS_FORM_RESULT& message)
{
	// 판단 1. 변신 응답은 무엇을 요청했는지 구별되는 순번·월드와 유효한 변신 결과를 담는다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eResult >= DEBUG_MADNESS_FORM_RESULT::END || !Is_Valid_PlayerMadnessForm(message.eActiveForm))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U8(static_cast<uint8_t>(message.eActiveForm));

	return true;
}

// 호출 · CNetworkManager::Handle_DebugSetMadnessFormResult(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_SET_MADNESS_FORM_RESULT& message)
{
	S2C_DEBUG_SET_MADNESS_FORM_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t result = 0u;
	uint8_t form = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(result) ||
		!reader.Read_U8(form))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eResult = static_cast<DEBUG_MADNESS_FORM_RESULT>(result);
	decoded.eActiveForm = static_cast<PLAYER_MADNESS_FORM>(form);

	// 판단 1. 광기 변신 결과와 형태를 각각 검사해 결과 코드를 변신 상태로 잘못 해석하지 않게 한다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		decoded.eResult >= DEBUG_MADNESS_FORM_RESULT::END || !Is_Valid_PlayerMadnessForm(decoded.eActiveForm))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugKoukuHudMode(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_SET_KOUKU_HUD_MODE& message)
{
	// 판단 1. 쿠크 HUD 모드 변경은 월드와 요청 순번에 등록된 모드가 연결될 때만 보낸다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) || !Is_Valid_KoukuHudMode(message.eMode))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eMode));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_SET_KOUKU_HUD_MODE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugSetKoukuHudMode가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_SET_KOUKU_HUD_MODE& message)
{
	C2S_DEBUG_SET_KOUKU_HUD_MODE decoded{};
	uint16_t world = 0u;
	uint8_t mode = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(mode))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eMode = static_cast<KOUKU_HUD_MODE>(mode);

	// 판단 1. 정수로 읽힌 모드를 HUD 표시 종류로 쓸 수 있는지 확인하고 변경 명령을 확정한다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) || !Is_Valid_KoukuHudMode(decoded.eMode))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Handle_DebugSetKoukuHudMode(GameRoom_KoukuPlayerCommands.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT& message)
{
	// 판단 1. 모드 변경 결과는 알려진 결과 값과 실제 HUD 모드를 함께 전달해야 한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eResult >= DEBUG_KOUKU_HUD_MODE_RESULT::END || !Is_Valid_KoukuHudMode(message.eActiveOverride))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U8(static_cast<uint8_t>(message.eActiveOverride));

	return true;
}

// 호출 · CNetworkManager::Handle_DebugSetKoukuHUDModeResult(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT& message)
{
	S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t result = 0u;
	uint8_t mode = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(result) ||
		!reader.Read_U8(mode))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eResult = static_cast<DEBUG_KOUKU_HUD_MODE_RESULT>(result);
	decoded.eActiveOverride = static_cast<KOUKU_HUD_MODE>(mode);

	// 판단 1. HUD 모드뿐 아니라 그 변경을 승인했는지 나타내는 결과도 인식할 수 있어야 한다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		decoded.eResult >= DEBUG_KOUKU_HUD_MODE_RESULT::END || !Is_Valid_KoukuHudMode(decoded.eActiveOverride))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 주요 호출 · CNetworkManager::Send_ValtanTest(NetworkManager_Boss.cpp), CNetworkManager::Send_ValtanNextPatternCommand(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_VALTAN_TEST_REQUEST& message)
{
	const uint8_t rawOperation = static_cast<uint8_t>(message.eOperation);

	// 판단 1. 발탄 테스트 명령은 동작마다 필요한 대상·체력·패턴 값이 다르다. 그 조합을 먼저 확인한다.
	if (!Is_Valid_TestRequest(
			message.iRequestSequence,
			rawOperation,
			message.iTargetHealthBar,
			message.strBossPlacementId,
			message.strPatternId,
			message.iPredecessorRoomTestEpoch,
			message.iPredecessorPatternSequence,
			message.iExpectedNextRequestSequence,
			message.ExpectedDefinitionRevision,
			message.ReplacementDefinitionRevision))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U8(rawOperation);
	writer.Write_U32(message.iTargetHealthBar);

	return Write_TestIdentity(writer, message, rawOperation);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_VALTAN_TEST_REQUEST 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ValtanTest가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_VALTAN_TEST_REQUEST& message)
{
	C2S_VALTAN_TEST_REQUEST decoded{};
	uint8_t rawOperation = 0;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U8(rawOperation) ||
		!reader.Read_U32(decoded.iTargetHealthBar))
	{
		return false;
	}

	if (!Read_TestIdentity(reader, decoded, rawOperation))
	{
		return false;
	}

	// 판단 1. 동작 번호를 읽기만 해서는 유효한 요청이 아니다. 해당 동작에 허용된 인자 조합을 확인해 인계한다.
	if (!Is_Valid_TestRequest(
			decoded.iRequestSequence,
			rawOperation,
			decoded.iTargetHealthBar,
			decoded.strBossPlacementId,
			decoded.strPatternId,
			decoded.iPredecessorRoomTestEpoch,
			decoded.iPredecessorPatternSequence,
			decoded.iExpectedNextRequestSequence,
			decoded.ExpectedDefinitionRevision,
			decoded.ReplacementDefinitionRevision))
	{
		return false;
	}

	decoded.eOperation = static_cast<VALTAN_TEST_OPERATION>(rawOperation);
	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Send_ValtanTestResult(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_VALTAN_TEST_RESULT& message)
{
	const uint8_t rawOperation = static_cast<uint8_t>(message.eOperation);
	const uint8_t rawResult = static_cast<uint8_t>(message.eResult);

	// 판단 1. 결과에 되돌려 주는 동작과 대상도 발탄 테스트 요청의 계약을 만족해야 한다.
	if (!Is_Valid_TestRequest(
			message.iRequestSequence,
			rawOperation,
			message.iTargetHealthBar,
			message.strBossPlacementId,
			message.strPatternId,
			message.iPredecessorRoomTestEpoch,
			message.iPredecessorPatternSequence,
			message.iExpectedNextRequestSequence,
			message.ExpectedDefinitionRevision,
			message.ReplacementDefinitionRevision) ||
		!Is_Valid_TestResult(rawOperation, rawResult))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U8(rawOperation);
	writer.Write_U32(message.iTargetHealthBar);
	writer.Write_U8(rawResult);
	writer.Write_U32(message.iCurrentHealthBar);

	return Write_TestIdentity(writer, message, rawOperation);
}

// 호출 · CNetworkManager::Handle_ValtanTestResult(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_VALTAN_TEST_RESULT& message)
{
	S2C_VALTAN_TEST_RESULT decoded{};
	uint8_t rawOperation = 0;
	uint8_t rawResult = 0;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U8(rawOperation) ||
		!reader.Read_U32(decoded.iTargetHealthBar) || !reader.Read_U8(rawResult) ||
		!reader.Read_U32(decoded.iCurrentHealthBar))
	{
		return false;
	}

	if (!Read_TestIdentity(reader, decoded, rawOperation))
	{
		return false;
	}

	// 판단 1. 요청 정보와 실행 결과를 한 쌍으로 해석할 수 있어야 원래 테스트에 결과를 연결한다.
	if (!Is_Valid_TestRequest(
			decoded.iRequestSequence,
			rawOperation,
			decoded.iTargetHealthBar,
			decoded.strBossPlacementId,
			decoded.strPatternId,
			decoded.iPredecessorRoomTestEpoch,
			decoded.iPredecessorPatternSequence,
			decoded.iExpectedNextRequestSequence,
			decoded.ExpectedDefinitionRevision,
			decoded.ReplacementDefinitionRevision) ||
		!Is_Valid_TestResult(rawOperation, rawResult))
	{
		return false;
	}

	decoded.eOperation = static_cast<VALTAN_TEST_OPERATION>(rawOperation);
	decoded.eResult = static_cast<VALTAN_TEST_RESULT>(rawResult);
	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Flush_ValtanPatternIdTestLifecycle(GameRoom_ValtanPatternPlayback.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_VALTAN_TEST_LIFECYCLE& message)
{
	// 판단 1. 발탄 테스트의 진행 통지는 그 실행을 가리키는 정보와 상태 조합이 맞아야 한다.
	if (!Is_Valid_TestLifecycle(message))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U32(message.iRoomTestEpoch);
	writer.Write_U32(message.iPatternSequence);

	if (!writer.Write_String(message.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eState));

	if (!Write_GameplayDataRevision(writer, message.PinnedDefinitionRevision))
	{
		return false;
	}

	return writer.Write_String(message.strReason, MAX_VALTAN_TEST_LIFECYCLE_REASON_BYTES);
}

// 호출 · CNetworkManager::Handle_ValtanTestLifecycle(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_VALTAN_TEST_LIFECYCLE& message)
{
	S2C_VALTAN_TEST_LIFECYCLE decoded{};
	uint8_t rawState = 0;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U32(decoded.iRoomTestEpoch) ||
		!reader.Read_U32(decoded.iPatternSequence) ||
		!reader.Read_String(decoded.strPatternId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U8(rawState) ||
		rawState >= static_cast<uint8_t>(VALTAN_TEST_LIFECYCLE_STATE::END) ||
		!Read_GameplayDataRevision(reader, decoded.PinnedDefinitionRevision) ||
		!reader.Read_String(decoded.strReason, MAX_VALTAN_TEST_LIFECYCLE_REASON_BYTES))
	{
		return false;
	}

	decoded.eState = static_cast<VALTAN_TEST_LIFECYCLE_STATE>(rawState);

	// 판단 1. 복원한 진행 상태가 발탄 테스트 생명주기 규칙을 통과해야 호출자의 이전 통지를 교체한다.
	if (!Is_Valid_TestLifecycle(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 주요 호출 · CNetworkManager::Send_ValtanPatternFlowStart(NetworkManager_Boss.cpp), Client::CValtanPatternFlowService::Start(ValtanPatternFlowService.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_VALTAN_PATTERN_FLOW_START& message)
{
	// 판단 1. 발탄 패턴 흐름은 실행할 목록과 시작 요청의 식별 정보가 서로 맞을 때만 전송한다.
	if (!Is_Valid_ValtanPatternFlowStart(message))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	if (!Write_GameplayDataRevision(writer, message.ExpectedDefinitionRevision) ||
		!writer.Write_String(message.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strFlowId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strFlowRevision, VALTAN_PATTERN_FLOW_REVISION_HEX_BYTES) ||
		!writer.Write_String(message.strStartSlotId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iInterStepPursuitMs);
	writer.Write_U8(static_cast<uint8_t>(message.Slots.size()));

	for (const VALTAN_PATTERN_FLOW_SLOT_WIRE& slot : message.Slots)
	{
		if (!writer.Write_String(slot.strSlotId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!writer.Write_String(slot.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
		{
			return false;
		}
	}

	writer.Write_U8(message.BattlePreview ? 1u : 0u);

	// 판단 2. 시험 프리뷰가 있으면 구간 수와 각 구간의 기믹·반복 설정을 같은 순서로 본문에 덧붙인다. 생략한 요청은 프리뷰 길이나 빈 행을 쓰지 않는다.
	if (message.BattlePreview)
	{
		const auto& preview = *message.BattlePreview;
		writer.Write_U8(static_cast<uint8_t>(preview.Windows.size()));

		for (const auto& window : preview.Windows)
		{
			if (!writer.Write_String(window.strWindowId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!writer.Write_String(window.strSelectionSetId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!writer.Write_String(window.strCompatibilityRotationId, MAX_STABLE_NETWORK_ID_BYTES))
			{
				return false;
			}

			writer.Write_U32(window.iGameplayPhase);
			writer.Write_U32(window.iMaximumHealthBarInclusive);
			writer.Write_U32(window.iMinimumHealthBarExclusive);
			writer.Write_U8(static_cast<uint8_t>(window.PatternIds.size()));

			for (const auto& id : window.PatternIds)
			{
				if (!writer.Write_String(id, MAX_STABLE_NETWORK_ID_BYTES))
				{
					return false;
				}
			}
		}

		writer.Write_U8(static_cast<uint8_t>(preview.Mechanics.size()));

		for (const auto& mechanic : preview.Mechanics)
		{
			if (!writer.Write_String(mechanic.strMechanicId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!writer.Write_String(mechanic.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
			{
				return false;
			}

			writer.Write_U32(mechanic.iHealthBar);
			writer.Write_U32(mechanic.iTriggerOrder);
		}
	}

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_VALTAN_PATTERN_FLOW_START 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ValtanPatternFlowStart가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_VALTAN_PATTERN_FLOW_START& message)
{
	C2S_DEBUG_VALTAN_PATTERN_FLOW_START decoded{};
	uint8_t slotCount = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) ||
		!Read_GameplayDataRevision(reader, decoded.ExpectedDefinitionRevision) ||
		!reader.Read_String(decoded.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strFlowId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strFlowRevision, VALTAN_PATTERN_FLOW_REVISION_HEX_BYTES) ||
		!reader.Read_String(decoded.strStartSlotId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(decoded.iInterStepPursuitMs) || !reader.Read_U8(slotCount) || 0u == slotCount)
	{
		return false;
	}

	decoded.Slots.reserve(slotCount);

	for (size_t index = 0u; index < slotCount; ++index)
	{
		VALTAN_PATTERN_FLOW_SLOT_WIRE slot{};

		if (!reader.Read_String(slot.strSlotId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!reader.Read_String(slot.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
		{
			return false;
		}

		decoded.Slots.push_back(move(slot));
	}

	uint8_t hasPreview = 0u;

	if (!reader.Read_U8(hasPreview) || hasPreview > 1u)
	{
		return false;
	}

	// 판단 1. 존재 비트가 켜졌을 때만 한도 안의 구간을 임시 프리뷰에 복원한다. 뒤 구간에서 실패하면 reader에는 읽은 바이트가 반영되지만 미완성 프리뷰를 채택하지 않는다.
	if (hasPreview)
	{
		VALTAN_BATTLE_PREVIEW_WIRE preview;
		uint8_t windowCount = 0u;

		if (!reader.Read_U8(windowCount) || windowCount == 0u || windowCount > MAX_VALTAN_BATTLE_PREVIEW_WINDOWS)
		{
			return false;
		}

		preview.Windows.reserve(windowCount);

		for (size_t index = 0u; index < windowCount; ++index)
		{
			VALTAN_BATTLE_PREVIEW_WINDOW_WIRE window;
			uint8_t stepCount = 0u;

			if (!reader.Read_String(window.strWindowId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!reader.Read_String(window.strSelectionSetId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!reader.Read_String(window.strCompatibilityRotationId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!reader.Read_U32(window.iGameplayPhase) || !reader.Read_U32(window.iMaximumHealthBarInclusive) ||
				!reader.Read_U32(window.iMinimumHealthBarExclusive) || !reader.Read_U8(stepCount) || stepCount == 0u ||
				stepCount > MAX_VALTAN_BATTLE_PREVIEW_STEPS_PER_WINDOW)
			{
				return false;
			}

			window.PatternIds.reserve(stepCount);

			for (size_t step = 0u; step < stepCount; ++step)
			{
				string id;

				if (!reader.Read_String(id, MAX_STABLE_NETWORK_ID_BYTES))
				{
					return false;
				}

				window.PatternIds.push_back(move(id));
			}

			preview.Windows.push_back(move(window));
		}

		uint8_t mechanicCount = 0u;

		if (!reader.Read_U8(mechanicCount) || mechanicCount == 0u ||
			mechanicCount > MAX_VALTAN_BATTLE_PREVIEW_MECHANICS)
		{
			return false;
		}

		preview.Mechanics.reserve(mechanicCount);

		for (size_t index = 0u; index < mechanicCount; ++index)
		{
			VALTAN_BATTLE_PREVIEW_MECHANIC_WIRE mechanic;

			if (!reader.Read_String(mechanic.strMechanicId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!reader.Read_String(mechanic.strPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!reader.Read_U32(mechanic.iHealthBar) || !reader.Read_U32(mechanic.iTriggerOrder))
			{
				return false;
			}

			preview.Mechanics.push_back(move(mechanic));
		}

		decoded.BattlePreview = move(preview);
	}

	// 판단 2. 선택적인 전투 미리보기까지 복원한 뒤 전체 시작 요청의 유효성을 검사한다.
	if (!Is_Valid_ValtanPatternFlowStart(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_ValtanPatternFlowStopAfterCurrent(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& message)
{
	// 판단 1. 현재 패턴 이후 중지할 흐름 ID와 실행 회차가 명시되어야 다른 실행을 끊지 않는다.
	if (!Is_Valid_ValtanPatternFlowStop(message))
	{
		return false;
	}

	writer.Write_U32(message.iControlSequence);

	if (!writer.Write_String(message.strFlowId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iRoomFlowEpoch);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ValtanPatternFlowStopAfterCurrent가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& message)
{
	C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT decoded{};

	// 판단 1. 중지 제어 순번·흐름 ID·방 실행 회차를 함께 확인해 대상이 없는 중지 요청을 거른다.
	if (!reader.Read_U32(decoded.iControlSequence) ||
		!reader.Read_String(decoded.strFlowId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(decoded.iRoomFlowEpoch) || !Is_Valid_ValtanPatternFlowStop(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Send_ValtanPatternFlowResult(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& message)
{
	// 판단 1. 패턴 흐름 제어의 결과는 해당 제어 순번과 결과 상태의 규칙을 만족해야 한다.
	if (!Is_Valid_ValtanPatternFlowResult(message))
	{
		return false;
	}

	writer.Write_U32(message.iCommandSequence);
	writer.Write_U8(static_cast<uint8_t>(message.eCommand));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));

	if (!writer.Write_String(message.strFlowId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strFlowRevision, VALTAN_PATTERN_FLOW_REVISION_HEX_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iRoomFlowEpoch);

	if (Is_Accepted_ValtanPatternFlowResult(message.eResult) &&
		!Write_GameplayDataRevision(writer, message.PinnedDefinitionRevision))
	{
		return false;
	}

	return writer.Write_String(message.strReason, MAX_VALTAN_PATTERN_FLOW_REASON_BYTES);
}

// 호출 · CNetworkManager::Handle_DebugValtanPatternFlowResult(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& message)
{
	S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT decoded{};
	uint8_t rawCommand = 0u;
	uint8_t rawResult = 0u;

	if (!reader.Read_U32(decoded.iCommandSequence) || !reader.Read_U8(rawCommand) ||
		rawCommand >= static_cast<uint8_t>(VALTAN_PATTERN_FLOW_COMMAND::END) || !reader.Read_U8(rawResult) ||
		rawResult >= static_cast<uint8_t>(VALTAN_PATTERN_FLOW_RESULT::END) ||
		!reader.Read_String(decoded.strFlowId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strFlowRevision, VALTAN_PATTERN_FLOW_REVISION_HEX_BYTES) ||
		!reader.Read_U32(decoded.iRoomFlowEpoch))
	{
		return false;
	}

	decoded.eCommand = static_cast<VALTAN_PATTERN_FLOW_COMMAND>(rawCommand);
	decoded.eResult = static_cast<VALTAN_PATTERN_FLOW_RESULT>(rawResult);

	if (Is_Accepted_ValtanPatternFlowResult(decoded.eResult) &&
		!Read_GameplayDataRevision(reader, decoded.PinnedDefinitionRevision))
	{
		return false;
	}

	// 판단 1. 설명 문자열까지 읽고 제어 결과의 필드를 함께 검증한 뒤 결과를 공개한다.
	if (!reader.Read_String(decoded.strReason, MAX_VALTAN_PATTERN_FLOW_REASON_BYTES) ||
		!Is_Valid_ValtanPatternFlowResult(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Flush_ValtanPatternFlowLifecycle(GameRoom_ValtanTest.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& message)
{
	// 판단 1. 발탄 패턴 흐름 통지는 현재 실행의 수명 상태를 표현할 수 있는 필드 조합이어야 한다.
	if (!Is_Valid_ValtanPatternFlowLifecycle(message))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U32(message.iRoomFlowEpoch);
	writer.Write_U32(message.iPatternSequence);

	if (!writer.Write_String(message.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strFlowId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strFlowRevision, VALTAN_PATTERN_FLOW_REVISION_HEX_BYTES) ||
		!writer.Write_String(message.strStartSlotId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strCurrentSlotId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strCurrentPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U16(message.iCurrentSlotOrdinal);
	writer.Write_U16(message.iSlotCount);
	writer.Write_U8(static_cast<uint8_t>(message.eState));

	if (VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED != message.eState &&
		!Write_GameplayDataRevision(writer, message.PinnedDefinitionRevision))
	{
		return false;
	}

	return writer.Write_String(message.strReason, MAX_VALTAN_PATTERN_FLOW_REASON_BYTES);
}

// 호출 · CNetworkManager::Handle_DebugValtanPatternFlowLifecycle(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& message)
{
	S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE decoded{};
	uint8_t rawState = 0u;

	// 판단 1. 요청·방 세대·패턴 회차를 읽은 다음 보스 배치, 흐름 ID·리비전, 시작/현재 슬롯과 패턴 ID를 각각의 길이 제한으로 읽는다.
	//   현재 슬롯 순번과 슬롯 수 뒤의 상태 바이트가 END 미만이어야 후속 검증으로 간다. 잘렸거나 상태가 틀리면 읽은 위치는 전진한 채 임시 결과만 폐기한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U32(decoded.iRoomFlowEpoch) ||
		!reader.Read_U32(decoded.iPatternSequence) ||
		!reader.Read_String(decoded.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strFlowId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strFlowRevision, VALTAN_PATTERN_FLOW_REVISION_HEX_BYTES) ||
		!reader.Read_String(decoded.strStartSlotId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strCurrentSlotId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strCurrentPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U16(decoded.iCurrentSlotOrdinal) || !reader.Read_U16(decoded.iSlotCount) ||
		!reader.Read_U8(rawState) || rawState >= static_cast<uint8_t>(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::END))
	{
		return false;
	}

	decoded.eState = static_cast<VALTAN_PATTERN_FLOW_LIFECYCLE_STATE>(rawState);

	if (VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED != decoded.eState &&
		!Read_GameplayDataRevision(reader, decoded.PinnedDefinitionRevision))
	{
		return false;
	}

	// 판단 2. 흐름 종료 사유와 실행 상태를 모두 받았을 때만 완성된 통지로 교체한다.
	if (!reader.Read_String(decoded.strReason, MAX_VALTAN_PATTERN_FLOW_REASON_BYTES) ||
		!Is_Valid_ValtanPatternFlowLifecycle(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_ValtanDecisionTraceQuery(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_VALTAN_DECISION_TRACE_QUERY& message)
{
	// 판단 1. 보스 판단 기록은 배치 ID와 어디까지 읽었는지 나타내는 순번으로 요청한다.
	if (!Is_Valid_ValtanDecisionTraceQuery(message))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	if (!writer.Write_String(message.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	Write_U64(writer, message.iAfterTraceSequence);

	return true;
}

// 호출 · CServerApp::On_SessionFrame(ServerPacketRouter.cpp)
bool Read_Message(CPacketReader& reader, C2S_VALTAN_DECISION_TRACE_QUERY& message)
{
	C2S_VALTAN_DECISION_TRACE_QUERY decoded{};

	// 판단 1. 응답 받을 대상과 마지막 기록 순번을 복원해 해당 보스의 후속 기록만 요청할 수 있게 한다.
	if (!reader.Read_U32(decoded.iRequestSequence) ||
		!reader.Read_String(decoded.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!Read_U64(reader, decoded.iAfterTraceSequence) || !Is_Valid_ValtanDecisionTraceQuery(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameData_Manager::Process_ValtanDecisionTraceQuery(GameData_Manager.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_VALTAN_DECISION_TRACE_RESPONSE& message)
{
	// 판단 1. 판단 기록 응답은 보스·요청과 선택적인 기록 본문이 서로 맞는지 검사한다.
	if (!Is_Valid_ValtanDecisionTraceResponse(message))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	if (!writer.Write_String(message.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eResult));

	if (VALTAN_DECISION_TRACE_QUERY_RESULT::TRACE != message.eResult)
	{
		return true;
	}

	return Write_GameplayDataRevision(writer, message.DefinitionRevision) &&
		   Write_ValtanDecisionTrace(writer, message.Trace);
}

// 호출 · CNetworkManager::Handle_ValtanDecisionTraceResponse(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_VALTAN_DECISION_TRACE_RESPONSE& message)
{
	S2C_VALTAN_DECISION_TRACE_RESPONSE decoded{};
	uint8_t rawResult = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) ||
		!reader.Read_String(decoded.strBossPlacementId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U8(rawResult) ||
		rawResult >= static_cast<uint8_t>(VALTAN_DECISION_TRACE_QUERY_RESULT::END))
	{
		return false;
	}

	decoded.eResult = static_cast<VALTAN_DECISION_TRACE_QUERY_RESULT>(rawResult);

	if (VALTAN_DECISION_TRACE_QUERY_RESULT::TRACE == decoded.eResult &&
		(!Read_GameplayDataRevision(reader, decoded.DefinitionRevision) ||
		 !Read_ValtanDecisionTrace(reader, decoded.Trace)))
	{
		return false;
	}

	// 판단 1. 선택 기록의 유무와 응답의 나머지 필드가 함께 유효해야 추적 결과를 인계한다.
	if (!Is_Valid_ValtanDecisionTraceResponse(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 주요 호출 · Read_Message, CNetworkManager::Send_KoukuSaydonPatternTestDraft(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK& message)
{
	// 판단 1. 쿠크 편집 초안은 조각의 시작·길이가 선언한 전체 바이트 범위 안에 있어야 한다.
	if (!message.iRequestSequence || !message.iTotalBytes || message.iTotalBytes > MAX_KOUKUSAYDON_DRAFT_BYTES ||
		message.iOffsetBytes >= message.iTotalBytes || message.strBytes.empty() ||
		message.strBytes.size() > MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES ||
		message.strBytes.size() > message.iTotalBytes - message.iOffsetBytes || !message.RowsRevision.Is_Valid())
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U32(message.iOffsetBytes);
	writer.Write_U32(message.iTotalBytes);

	return Write_GameplayDataRevision(writer, message.RowsRevision) &&
		   writer.Write_String(message.strBytes, MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_KoukuSaydonDraftChunk가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK& message)
{
	C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK decoded;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U32(decoded.iOffsetBytes) ||
		!reader.Read_U32(decoded.iTotalBytes) || !Read_GameplayDataRevision(reader, decoded.RowsRevision) ||
		!reader.Read_String(decoded.strBytes, MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES))
	{
		return false;
	}

	CPacketWriter validation;

	// 판단 1. 받은 조각을 송신과 같은 범위 검사에 통과시킨 뒤 조립 쪽에 넘긴다.
	if (!Write_Message(validation, decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 주요 호출 · CNetworkManager::Send_KoukuSaydonPatternTest(NetworkManager_Boss.cpp), CNetworkManager::Send_KoukuSaydonPatternTestDraft(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& message)
{
	// 판단 1. 선택 패턴·번들과 실행 범위가 동작 종류에 맞아야 한다. 마리오 시작 단계는 따로 제한한다.
	if (!Is_Valid_KoukuSaydonTestRequestShape(
			message.iRequestSequence,
			message.eOperation,
			message.Scope,
			message.strPatternId,
			message.strBundleId,
			message.iExpectedRunEpoch) ||
		message.iMarioTestStartStage > 4u ||
		(message.iMarioTestStartStage != 0u &&
		 message.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED) ||
		(message.iMarioTestStartStage == 0u && message.iMarioTestSeed != 0u))
	{
		return false;
	}

	writer.Write_U8(message.iMarioTestStartStage);
	writer.Write_U32(message.iMarioTestSeed);
	writer.Write_U32(message.iExpectedRunEpoch);
	writer.Write_U32(message.iRequestSequence);
	writer.Write_U8(static_cast<uint8_t>(message.eOperation));

	return Write_KoukuSaydonTestScope(writer, message.Scope) &&
		   writer.Write_String(message.strPatternId, MAX_STABLE_NETWORK_ID_BYTES) &&
		   writer.Write_String(message.strBundleId, MAX_STABLE_NETWORK_ID_BYTES);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_KoukuSaydonPatternTest가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& message)
{
	C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST decoded{};
	uint8_t rawOperation = 0u;

	if (!reader.Read_U8(decoded.iMarioTestStartStage) || !reader.Read_U32(decoded.iMarioTestSeed) ||
		!reader.Read_U32(decoded.iExpectedRunEpoch) || !reader.Read_U32(decoded.iRequestSequence) ||
		!reader.Read_U8(rawOperation) || !Read_KoukuSaydonTestScope(reader, decoded.Scope) ||
		!reader.Read_String(decoded.strPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strBundleId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	decoded.eOperation = static_cast<KOUKUSAYDON_PATTERN_TEST_OPERATION>(rawOperation);

	// 판단 1. 마리오 시작 단계와 시드 조합까지 검사해 다른 테스트 동작에 단계 옵션이 붙지 않게 한다.
	if (!Is_Valid_KoukuSaydonTestRequestShape(
			decoded.iRequestSequence,
			decoded.eOperation,
			decoded.Scope,
			decoded.strPatternId,
			decoded.strBundleId,
			decoded.iExpectedRunEpoch) ||
		decoded.iMarioTestStartStage > 4u ||
		(decoded.iMarioTestStartStage != 0u &&
		 decoded.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED) ||
		(decoded.iMarioTestStartStage == 0u && decoded.iMarioTestSeed != 0u))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · Read_Message, CGameRoom::Broadcast_KoukuBundleState(GameRoom_KoukuTest.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_KOUKUSAYDON_BUNDLE_STATE& message)
{
	using STATE = KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE;

	// 판단 1. 쿠크 번들 상태는 실행 회차와 공통 시작 틱이 있어야 멤버들을 같은 재생으로 묶을 수 있다.
	if (!Is_Known_World_Id(message.eWorldId) || !Is_Valid_StableId(message.strEncounterId, false) ||
		!Is_Valid_StableId(message.strBundleId, true) || message.iRunEpoch == 0u || message.iCommonStartTick == 0u ||
		message.eState >= STATE::END || !message.PinnedGameplayRevision.Is_Valid() ||
		message.iPinnedSourceRevision == 0u || message.Members.empty() ||
		message.Members.size() > MAX_KOUKUSAYDON_BUNDLE_MEMBERS)
	{
		return false;
	}

	for (size_t i = 0; i < message.Members.size(); ++i)
	{
		const auto& member = message.Members[i];

		if (!Is_Valid_StableId(member.strMarioEntryPatternId, true) || member.iMarioEntryStage > 4u ||
			!isfinite(member.fMarioEntryX) || !isfinite(member.fMarioEntryY) || !isfinite(member.fMarioEntryZ) ||
			!isfinite(member.fMarioEntryYawDegrees) ||
			(member.strMarioEntryPatternId.empty()
				 ? (member.iMarioEntryStage || member.iMarioEntryStartTick || member.iMarioEntryHoldMs ||
					member.fMarioEntryX != 0.f || member.fMarioEntryY != 0.f || member.fMarioEntryZ != 0.f ||
					member.fMarioEntryYawDegrees != 0.f)
				 : (!member.iMarioEntryStage || !member.iMarioEntryStartTick || !member.iMarioEntryHoldMs ||
					member.iMarioEntryHoldMs > 600000u)))
		{
			return false;
		}

		if (!Is_Valid_StableId(member.strMemberId, false) || !Is_Valid_StableId(member.strPatternId, false) ||
			member.iBossNetEntityId == INVALID_NET_ENTITY_ID || member.iStartTick == 0u || member.eState >= STATE::END)
		{
			return false;
		}

		for (size_t j = 0; j < i; ++j)
		{
			if (message.Members[j].strMemberId == member.strMemberId ||
				message.Members[j].iBossNetEntityId == member.iBossNetEntityId)
			{
				return false;
			}
		}
	}

	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));

	if (!writer.Write_String(message.strEncounterId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strBundleId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iRunEpoch);
	writer.Write_U32(message.iCommonStartTick);
	writer.Write_U32(message.iServerTick);
	writer.Write_U8(static_cast<uint8_t>(message.eState));

	if (!Write_GameplayDataRevision(writer, message.PinnedGameplayRevision))
	{
		return false;
	}

	writer.Write_U32(message.iPinnedSourceRevision);
	writer.Write_U8(message.DraftRowsRevision.Is_Valid() ? 1u : 0u);

	if (message.DraftRowsRevision.Is_Valid() && !Write_GameplayDataRevision(writer, message.DraftRowsRevision))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.Members.size()));

	for (const auto& member : message.Members)
	{
		if (!writer.Write_String(member.strMemberId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!writer.Write_String(member.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
		{
			return false;
		}

		writer.Write_U32(member.iBossNetEntityId);
		writer.Write_U32(member.iPatternSequence);
		writer.Write_U32(member.iStartTick);
		writer.Write_U8(static_cast<uint8_t>(member.eState));

		if (!writer.Write_String(member.strMarioEntryPatternId, MAX_STABLE_NETWORK_ID_BYTES))
		{
			return false;
		}

		writer.Write_U32(member.iMarioEntryStartTick);
		writer.Write_U32(member.iMarioEntryHoldMs);
		writer.Write_U8(member.iMarioEntryStage);
		writer.Write_F32(member.fMarioEntryX);
		writer.Write_F32(member.fMarioEntryY);
		writer.Write_F32(member.fMarioEntryZ);
		writer.Write_F32(member.fMarioEntryYawDegrees);
	}

	return true;
}

// 호출 · CNetworkManager::Handle_KoukuSaydonBundleState(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_KOUKUSAYDON_BUNDLE_STATE& message)
{
	S2C_KOUKUSAYDON_BUNDLE_STATE decoded;
	uint16_t world = 0;
	uint8_t state = 0, count = 0, hasDraft = 0;

	if (!reader.Read_U16(world) || !reader.Read_String(decoded.strEncounterId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strBundleId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U32(decoded.iRunEpoch) ||
		!reader.Read_U32(decoded.iCommonStartTick) || !reader.Read_U32(decoded.iServerTick) || !reader.Read_U8(state) ||
		!Read_GameplayDataRevision(reader, decoded.PinnedGameplayRevision) ||
		!reader.Read_U32(decoded.iPinnedSourceRevision) || !reader.Read_U8(hasDraft) || hasDraft > 1u ||
		(hasDraft && !Read_GameplayDataRevision(reader, decoded.DraftRowsRevision)) || !reader.Read_U8(count) ||
		count == 0 || count > MAX_KOUKUSAYDON_BUNDLE_MEMBERS)
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eState = static_cast<KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE>(state);

	for (uint8_t i = 0; i < count; ++i)
	{
		KOUKUSAYDON_BUNDLE_MEMBER_STATE member;

		if (!reader.Read_String(member.strMemberId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!reader.Read_String(member.strPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!reader.Read_U32(member.iBossNetEntityId) || !reader.Read_U32(member.iPatternSequence) ||
			!reader.Read_U32(member.iStartTick) || !reader.Read_U8(state))
		{
			return false;
		}

		if (!reader.Read_String(member.strMarioEntryPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!reader.Read_U32(member.iMarioEntryStartTick) || !reader.Read_U32(member.iMarioEntryHoldMs) ||
			!reader.Read_U8(member.iMarioEntryStage) || !reader.Read_F32(member.fMarioEntryX) ||
			!reader.Read_F32(member.fMarioEntryY) || !reader.Read_F32(member.fMarioEntryZ) ||
			!reader.Read_F32(member.fMarioEntryYawDegrees))
		{
			return false;
		}

		member.eState = static_cast<KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE>(state);
		decoded.Members.push_back(move(member));
	}

	CPacketWriter validation;

	// 판단 1. 멤버를 모두 복원하고 번들 전체를 다시 검증해 한 멤버가 잘못된 상태를 통째로 배제한다.
	if (!Write_Message(validation, decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · Read_Message, CGameRoom::Send_KoukuSaydonPatternTestResult(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& message)
{
	const bool accepted = KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED == message.eResult ||
						  KOUKUSAYDON_PATTERN_TEST_RESULT::DUPLICATE_IGNORED == message.eResult ||
						  KOUKUSAYDON_PATTERN_TEST_RESULT::STOPPED == message.eResult;

	// 판단 1. 쿠크 패턴 테스트의 결과는 요청의 동작·범위와 인식할 수 있는 결과 값을 함께 보낸다.
	//   원래 요청의 형태와 결과 enum, 고정 게임/원본 버전, 결과 패턴 ID와 사유를 확인한다. 결과 패턴 ID를 비워도 되는지는 승인 여부에 달렸다.
	//   승인이면 방 세대·보스가 있고 기대 버전 쌍과 고정 버전 쌍이 같아야 한다. 거절이면 방 세대·보스·패턴 회차·단계·결과 패턴을 비워야 한다. 이 사전 검사 실패로 writer에 결과 본문이 추가되지 않는다.
	if (!Is_Valid_KoukuSaydonTestRequestShape(
			message.iRequestSequence,
			message.eOperation,
			message.Scope,
			message.strRequestedPatternId,
			message.strBundleId,
			message.iExpectedRunEpoch) ||
		static_cast<uint8_t>(message.eResult) >= static_cast<uint8_t>(KOUKUSAYDON_PATTERN_TEST_RESULT::END) ||
		!message.PinnedGameplayRevision.Is_Valid() || 0u == message.iPinnedSourceRevision ||
		!Is_Valid_StableId(message.strResolvedPatternId, !accepted) ||
		!Is_Valid_BoundedReason(message.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES, true) ||
		(accepted && (0u == message.iRoomTestEpoch || INVALID_NET_ENTITY_ID == message.iBossNetEntityId ||
					  message.Scope.ExpectedGameplayRevision != message.PinnedGameplayRevision ||
					  message.Scope.iExpectedSourceRevision != message.iPinnedSourceRevision)) ||
		(!accepted &&
		 (0u != message.iRoomTestEpoch || INVALID_NET_ENTITY_ID != message.iBossNetEntityId ||
		  0u != message.iPatternSequence || 0u != message.iStageIndex || !message.strResolvedPatternId.empty())))
	{
		return false;
	}

	writer.Write_U32(message.iExpectedRunEpoch);
	writer.Write_U32(message.iCommonStartTick);

	if (!writer.Write_String(message.strBundleId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U8(static_cast<uint8_t>(message.eOperation));

	if (!Write_KoukuSaydonTestScope(writer, message.Scope) ||
		!writer.Write_String(message.strRequestedPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U32(message.iRoomTestEpoch);
	writer.Write_U32(message.iBossNetEntityId);

	if (!writer.Write_String(message.strResolvedPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iPatternSequence);
	writer.Write_U32(message.iStageIndex);

	if (!Write_GameplayDataRevision(writer, message.PinnedGameplayRevision))
	{
		return false;
	}

	writer.Write_U32(message.iPinnedSourceRevision);

	return writer.Write_String(message.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES);
}

// 호출 · CNetworkManager::Handle_DebugKoukuSaydonPatternTestResult(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& message)
{
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT decoded{};
	uint8_t rawOperation = 0u;
	uint8_t rawResult = 0u;

	// 판단 1. 예상 세대·공통 틱·번들과 요청·작업·범위를 먼저 읽고 요청 패턴과 서버 판정, 배정된 방 세대·보스·패턴·단계를 이어 읽는다.
	//   마지막 고정 게임/원본 버전과 사유까지 있어야 결과 조합을 판정할 수 있다. 범위나 문자열 일부까지 소비했어도 실패 시 message는 교체하지 않고 남은 필드는 읽지 않는다.
	if (!reader.Read_U32(decoded.iExpectedRunEpoch) || !reader.Read_U32(decoded.iCommonStartTick) ||
		!reader.Read_String(decoded.strBundleId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U8(rawOperation) ||
		!Read_KoukuSaydonTestScope(reader, decoded.Scope) ||
		!reader.Read_String(decoded.strRequestedPatternId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U8(rawResult) ||
		!reader.Read_U32(decoded.iRoomTestEpoch) || !reader.Read_U32(decoded.iBossNetEntityId) ||
		!reader.Read_String(decoded.strResolvedPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(decoded.iPatternSequence) || !reader.Read_U32(decoded.iStageIndex) ||
		!Read_GameplayDataRevision(reader, decoded.PinnedGameplayRevision) ||
		!reader.Read_U32(decoded.iPinnedSourceRevision) ||
		!reader.Read_String(decoded.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES))
	{
		return false;
	}

	decoded.eOperation = static_cast<KOUKUSAYDON_PATTERN_TEST_OPERATION>(rawOperation);
	decoded.eResult = static_cast<KOUKUSAYDON_PATTERN_TEST_RESULT>(rawResult);
	CPacketWriter validationWriter;

	// 판단 2. 원래 요청과 결과를 함께 재검증해 어느 패턴 테스트의 응답인지 식별되는 경우만 넘긴다.
	if (!Write_Message(validationWriter, decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · Read_Message, CGameRoom::Flush_KoukuSaydonPatternTestLifecycle(GameRoom_KoukuTest.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE& message)
{
	const bool terminalAbort = KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ABORTED == message.eState;

	// 판단 1. 테스트 실행 통지는 방 테스트 회차와 보스 엔티티가 있어야 개별 실행의 상태를 가리킨다.
	//   양의 요청 번호, 허용된 테스트 작업과 범위, 실제 룸 세대·보스·패턴·수명주기 값을 요구한다. 고정 버전 두 개는 요청 범위의 기대값과 각각 같아야 한다.
	//   중단 종료는 빈 사유를 허용하지 않으며 활성·패턴완료·완료 상태는 회차 번호가 필요하다. 첫 위반이면 바이트를 쓰기 전에 전송을 거절한다.
	if (0u == message.iRequestSequence || !Is_Valid_KoukuSaydonTestOperation(message.eOperation) ||
		!Is_Valid_KoukuSaydonTestScope(message.Scope) || 0u == message.iRoomTestEpoch ||
		INVALID_NET_ENTITY_ID == message.iBossNetEntityId || !Is_Valid_StableId(message.strPatternId, false) ||
		static_cast<uint8_t>(message.eState) >= static_cast<uint8_t>(KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::END) ||
		!message.PinnedGameplayRevision.Is_Valid() ||
		message.Scope.ExpectedGameplayRevision != message.PinnedGameplayRevision ||
		0u == message.iPinnedSourceRevision || message.Scope.iExpectedSourceRevision != message.iPinnedSourceRevision ||
		!Is_Valid_BoundedReason(message.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES, !terminalAbort) ||
		((KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE == message.eState ||
		  KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PATTERN_COMPLETED == message.eState ||
		  KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED == message.eState) &&
		 0u == message.iPatternSequence))
	{
		return false;
	}

	writer.Write_U32(message.iCommonStartTick);

	if (!writer.Write_String(message.strBundleId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strMemberId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U8(static_cast<uint8_t>(message.eOperation));

	if (!Write_KoukuSaydonTestScope(writer, message.Scope))
	{
		return false;
	}

	writer.Write_U32(message.iRoomTestEpoch);
	writer.Write_U32(message.iBossNetEntityId);

	if (!writer.Write_String(message.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iPatternSequence);
	writer.Write_U32(message.iStageIndex);
	writer.Write_U8(static_cast<uint8_t>(message.eState));

	if (!Write_GameplayDataRevision(writer, message.PinnedGameplayRevision))
	{
		return false;
	}

	writer.Write_U32(message.iPinnedSourceRevision);

	return writer.Write_String(message.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES);
}

// 호출 · CNetworkManager::Handle_DebugKoukuSaydonPatternTestLifecycle(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE& message)
{
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE decoded{};
	uint8_t rawOperation = 0u;
	uint8_t rawState = 0u;

	// 판단 1. 공통 시작 틱과 번들·멤버를 읽고 요청 번호·작업·범위, 실제 방 세대·보스, 패턴·회차·단계를 순서대로 임시 메시지에 담는다.
	//   상태·고정 리비전·원본 버전·사유가 모두 읽혀야 의미 검증으로 넘어간다. 실패 뒤 reader는 앞부분까지 소비된 상태지만 호출자의 수명주기 메시지는 그대로다.
	if (!reader.Read_U32(decoded.iCommonStartTick) ||
		!reader.Read_String(decoded.strBundleId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strMemberId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U8(rawOperation) ||
		!Read_KoukuSaydonTestScope(reader, decoded.Scope) || !reader.Read_U32(decoded.iRoomTestEpoch) ||
		!reader.Read_U32(decoded.iBossNetEntityId) ||
		!reader.Read_String(decoded.strPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(decoded.iPatternSequence) || !reader.Read_U32(decoded.iStageIndex) ||
		!reader.Read_U8(rawState) || !Read_GameplayDataRevision(reader, decoded.PinnedGameplayRevision) ||
		!reader.Read_U32(decoded.iPinnedSourceRevision) ||
		!reader.Read_String(decoded.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES))
	{
		return false;
	}

	decoded.eOperation = static_cast<KOUKUSAYDON_PATTERN_TEST_OPERATION>(rawOperation);
	decoded.eState = static_cast<KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE>(rawState);
	CPacketWriter validationWriter;

	// 판단 2. 진행 통지의 보스·회차·상태를 송신 형식으로 다시 검증해 이전 실행과 혼동하지 않게 한다.
	if (!Write_Message(validationWriter, decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 주요 호출 · Read_Message, CNetworkManager::Send_KoukuRaid(NetworkManager_Boss.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& m)
{
	// 판단 1. 쿠크 레이드 요청은 전용 아레나와 기준 게임 리비전, 저작 리비전을 명시해야 한다.
	if (!m.iRequestSequence || m.eWorldId != WORLD_ID::KOUKUSAYDON_ARENA ||
		m.eOperation >= KOUKUSAYDON_RAID_OPERATION::END || !m.ExpectedGameplayRevision.Is_Valid() ||
		!m.iActionSourceRevision || !m.iSequenceSourceRevision ||
		(m.strStartGateId != "GATE1" && m.strStartGateId != "GATE2" && m.strStartGateId != "GATE3" &&
		 m.strStartGateId != "BINGO") ||
		(m.eOperation == KOUKUSAYDON_RAID_OPERATION::START ? m.iExpectedRunEpoch != 0u : m.iExpectedRunEpoch == 0u) ||
		!Is_Valid_BoundedReason(
			m.strReason,
			MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES,
			m.eOperation != KOUKUSAYDON_RAID_OPERATION::FAILED) ||
		(m.eOperation != KOUKUSAYDON_RAID_OPERATION::FAILED && !m.strReason.empty()))
	{
		return false;
	}

	size_t bytes = sizeof(uint32_t) * 4u + sizeof(uint16_t) * 3u + sizeof(uint8_t) * 2u + GAMEPLAY_DATA_REVISION_BYTES +
				   m.strStartGateId.size() + m.strReason.size();

	if (m.FlowPreview &&
		(m.eOperation != KOUKUSAYDON_RAID_OPERATION::START || !Is_Valid_KoukuRaidFlowPreview(*m.FlowPreview, bytes)))
	{
		return false;
	}

	if (bytes > MAX_PACKET_BYTES - PACKET_HEADER_BYTES)
	{
		return false;
	}

	writer.Write_U32(m.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(m.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(m.eOperation));

	if (!Write_GameplayDataRevision(writer, m.ExpectedGameplayRevision) ||
		!writer.Write_String(m.strStartGateId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(m.iActionSourceRevision);
	writer.Write_U32(m.iSequenceSourceRevision);
	writer.Write_U32(m.iExpectedRunEpoch);

	if (!writer.Write_String(m.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES))
	{
		return false;
	}

	writer.Write_U8(m.FlowPreview ? 1u : 0u);

	// 판단 2. 쿠크 실행별 흐름을 지정한 요청은 흐름 ID와 회차별 항목을 함께 보낸다. 문자열 쓰기 실패로 중단되면 이 writer에 이미 들어간 앞 필드는 남는다.
	if (m.FlowPreview)
	{
		const auto& flow = *m.FlowPreview;

		if (!writer.Write_String(flow.strFlowId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!writer.Write_String(flow.strLoopStartEntryId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!writer.Write_String(flow.strBingoSpecialPatternId, MAX_STABLE_NETWORK_ID_BYTES))
		{
			return false;
		}

		writer.Write_U16(static_cast<uint16_t>(flow.Entries.size()));

		for (const auto& entry : flow.Entries)
		{
			if (!writer.Write_String(entry.strEntryId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!writer.Write_String(entry.strTargetId, MAX_STABLE_NETWORK_ID_BYTES))
			{
				return false;
			}

			writer.Write_U8(entry.bBundle ? 1u : 0u);
			writer.Write_U32(entry.iWaitAfterMs);
		}

		writer.Write_U8(static_cast<uint8_t>(flow.EntryGroups.size()));

		for (const auto& group : flow.EntryGroups)
		{
			if (!writer.Write_String(group.strGroupId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!writer.Write_String(group.strStartEntryId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!writer.Write_String(group.strEndEntryId, MAX_STABLE_NETWORK_ID_BYTES))
			{
				return false;
			}

			writer.Write_U8(group.RepeatUntilHealthBars ? 1u : 0u);

			if (group.RepeatUntilHealthBars)
			{
				writer.Write_U32(*group.RepeatUntilHealthBars);
			}

			writer.Write_U8(group.bTransitionAtGroupEnd ? 1u : 0u);
		}
	}

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_KoukuRaidRequest가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& message)
{
	C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST m;
	uint16_t world{};
	uint8_t op{};

	if (!reader.Read_U32(m.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(op) ||
		!Read_GameplayDataRevision(reader, m.ExpectedGameplayRevision) ||
		!reader.Read_String(m.strStartGateId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(m.iActionSourceRevision) || !reader.Read_U32(m.iSequenceSourceRevision) ||
		!reader.Read_U32(m.iExpectedRunEpoch) ||
		!reader.Read_String(m.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES))
	{
		return false;
	}

	m.eWorldId = static_cast<WORLD_ID>(world);
	m.eOperation = static_cast<KOUKUSAYDON_RAID_OPERATION>(op);
	uint8_t hasPreview = 0u;

	if (!reader.Read_U8(hasPreview) || hasPreview > 1u)
	{
		return false;
	}

	// 판단 1. 프리뷰가 있으면 이름 뒤의 개수로 목록을 제한한 뒤 각 항목을 지역 flow에 모은다. 한 항목만 잘려도 완성된 실행 설정으로 넘기지 않는다.
	if (hasPreview)
	{
		KOUKU_RAID_FLOW_PREVIEW_WIRE flow;
		uint16_t entryCount = 0u;

		if (!reader.Read_String(flow.strFlowId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!reader.Read_String(flow.strLoopStartEntryId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!reader.Read_String(flow.strBingoSpecialPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
			!reader.Read_U16(entryCount) || entryCount == 0u || entryCount > MAX_KOUKU_RAID_FLOW_PREVIEW_ENTRIES)
		{
			return false;
		}

		flow.Entries.reserve(entryCount);

		for (size_t index = 0u; index < entryCount; ++index)
		{
			KOUKU_RAID_FLOW_ENTRY_WIRE entry;
			uint8_t bundle = 0u;

			if (!reader.Read_String(entry.strEntryId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!reader.Read_String(entry.strTargetId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U8(bundle) ||
				bundle > 1u || !reader.Read_U32(entry.iWaitAfterMs))
			{
				return false;
			}

			entry.bBundle = bundle != 0u;
			flow.Entries.push_back(move(entry));
		}

		uint8_t groupCount = 0u;

		if (!reader.Read_U8(groupCount) || groupCount > MAX_KOUKU_RAID_FLOW_PREVIEW_GROUPS)
		{
			return false;
		}

		flow.EntryGroups.reserve(groupCount);

		for (size_t index = 0u; index < groupCount; ++index)
		{
			KOUKU_RAID_FLOW_GROUP_WIRE group;
			uint8_t hasHp = 0u, atGroupEnd = 0u;

			if (!reader.Read_String(group.strGroupId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!reader.Read_String(group.strStartEntryId, MAX_STABLE_NETWORK_ID_BYTES) ||
				!reader.Read_String(group.strEndEntryId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U8(hasHp) ||
				hasHp > 1u)
			{
				return false;
			}

			if (hasHp)
			{
				uint32_t hp = 0u;

				if (!reader.Read_U32(hp))
				{
					return false;
				}

				group.RepeatUntilHealthBars = hp;
			}

			if (!reader.Read_U8(atGroupEnd) || atGroupEnd > 1u)
			{
				return false;
			}

			group.bTransitionAtGroupEnd = atGroupEnd != 0u;
			flow.EntryGroups.push_back(move(group));
		}

		m.FlowPreview = move(flow);
	}

	CPacketWriter validation;

	// 판단 2. 선택적인 흐름 미리보기까지 복원한 뒤 같은 레이드 요청 검사를 거쳐 방에 넘긴다.
	if (!Write_Message(validation, m))
	{
		return false;
	}

	message = move(m);

	return true;
}

// 주요 호출 · Read_Message, CGameRoom::Handle_KoukuRaidRequest(GameRoom_KoukuRaidFlow.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_KOUKUSAYDON_RAID_STATE& m)
{
	// 판단 1. 실행 중인 쿠크 레이드에는 참가자 명단이 필요하고 한 파티의 네 자리를 넘길 수 없다.
	if ((m.bPatternFlowPreview && !m.iRunEpoch) || m.ParticipantPlayerIds.size() > 4u ||
		(m.iRunEpoch && m.ParticipantPlayerIds.empty()) ||
		(!m.iRunEpoch && (!m.ParticipantPlayerIds.empty() || m.iReadyMask)) ||
		(m.iReadyMask >> m.ParticipantPlayerIds.size()) != 0u)
	{
		return false;
	}

	for (size_t i = 0; i < m.ParticipantPlayerIds.size(); ++i)
	{
		if (m.ParticipantPlayerIds[i] == INVALID_PLAYER_ID ||
			find(m.ParticipantPlayerIds.begin(), m.ParticipantPlayerIds.begin() + i, m.ParticipantPlayerIds[i]) !=
				m.ParticipantPlayerIds.begin() + i)
		{
			return false;
		}
	}

	if (m.iRunEpoch && find(m.ParticipantPlayerIds.begin(), m.ParticipantPlayerIds.end(), m.iOwnerPlayerId) ==
						   m.ParticipantPlayerIds.end())
	{
		return false;
	}

	// 판단 2. 쿠크 월드와 요청 번호·유효 단계부터 확인한다. 실행 세대가 있으면 소유자도 있어야 하고, 세대가 없으면 소유자 없는 중단 결과만 허용한다.
	//   고정 리비전과 원본 버전, 관문 이름, 선택 ID·항목 번호·사유를 검사한다. 준비 단계는 마감만 있고, 입장 패턴은 빙고에서만 비워야 한다.
	//   연출 단계에는 시작·종료와 재생 패턴이 모두 필요하다. 3관문 입장 대기는 시작 시각만 두고 패턴·흐름 항목을 비워야 한다. 맞지 않으면 직렬화를 시작하지 않는다.
	if (m.eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || !m.iRequestSequence ||
		m.ePhase == KOUKUSAYDON_RAID_PHASE::INACTIVE || m.ePhase >= KOUKUSAYDON_RAID_PHASE::END ||
		(m.iRunEpoch ? m.iOwnerPlayerId == INVALID_PLAYER_ID
					 : (m.ePhase != KOUKUSAYDON_RAID_PHASE::ABORTED || m.iOwnerPlayerId != INVALID_PLAYER_ID)) ||
		!m.PinnedGameplayRevision.Is_Valid() || !m.iActionSourceRevision || !m.iSequenceSourceRevision ||
		(m.strGateId != "GATE1" && m.strGateId != "GATE2" && m.strGateId != "GATE3" && m.strGateId != "BINGO") ||
		!Is_Valid_StableId(m.strSequenceCompositionId, true) || !Is_Valid_StableId(m.strSequencePatternId, true) ||
		!Is_Valid_StableId(m.strFlowEntryId, true) || m.iFlowEntryIndex > 256u ||
		!Is_Valid_BoundedReason(m.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES, true) ||
		(m.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING &&
		 (!m.iRunEpoch || m.iStartTick || !m.iEndTick || m.strSequenceCompositionId.empty() ||
		  (m.strGateId == "BINGO" ? !m.strSequencePatternId.empty() : m.strSequencePatternId.empty()))) ||
		(m.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC &&
		 (!m.iRunEpoch || !m.iStartTick || !m.iEndTick || m.strSequenceCompositionId.empty() ||
		  m.strSequencePatternId.empty())) ||
		(m.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY &&
		 (!m.iRunEpoch || m.strGateId != "GATE3" || !m.iStartTick || m.iEndTick || !m.strSequencePatternId.empty() ||
		  !m.strFlowEntryId.empty() || m.iFlowEntryIndex)))
	{
		return false;
	}

	writer.Write_U16(static_cast<uint16_t>(m.eWorldId));
	writer.Write_U32(m.iRequestSequence);
	writer.Write_U32(m.iRunEpoch);
	writer.Write_U8(static_cast<uint8_t>(m.ePhase));

	if (!writer.Write_String(m.strGateId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(m.strSequenceCompositionId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(m.strSequencePatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(m.strFlowEntryId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!Write_GameplayDataRevision(writer, m.PinnedGameplayRevision) ||
		!writer.Write_String(m.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES))
	{
		return false;
	}

	writer.Write_U32(m.iSequenceSourceRevision);
	writer.Write_U32(m.iStartTick);
	writer.Write_U32(m.iEndTick);
	writer.Write_U32(m.iServerTick);
	writer.Write_U32(m.iFlowEntryIndex);
	writer.Write_U32(m.iActionSourceRevision);
	writer.Write_U32(m.iOwnerPlayerId);
	writer.Write_U8(static_cast<uint8_t>(m.ParticipantPlayerIds.size()));

	for (const auto id : m.ParticipantPlayerIds)
	{
		writer.Write_U32(id);
	}

	writer.Write_U8(m.iReadyMask);
	writer.Write_U8(m.bPatternFlowPreview ? 1u : 0u);

	return true;
}

// 호출 · CNetworkManager::Handle_KoukuSaydonRaidState(NetworkManager_Boss.cpp)
bool Read_Message(CPacketReader& reader, S2C_KOUKUSAYDON_RAID_STATE& message)
{
	S2C_KOUKUSAYDON_RAID_STATE m;
	uint16_t world{};
	uint8_t phase{};

	// 판단 1. 월드·요청·실행 세대·단계, 관문과 시퀀스/패턴/흐름 항목 ID를 전송 순서대로 읽는다.
	//   고정 리비전·사유 뒤에 원본 버전·시작/종료/서버 틱·항목 위치·행동 버전·소유자가 따른다. 첫 실패에서 뒤는 읽지 않으며 reader는 되감지 않는다. 호출자의 상태 대신 지역 m만 부분적으로 채워진다.
	if (!reader.Read_U16(world) || !reader.Read_U32(m.iRequestSequence) || !reader.Read_U32(m.iRunEpoch) ||
		!reader.Read_U8(phase) || !reader.Read_String(m.strGateId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(m.strSequenceCompositionId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(m.strSequencePatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(m.strFlowEntryId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!Read_GameplayDataRevision(reader, m.PinnedGameplayRevision) ||
		!reader.Read_String(m.strReason, MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES) ||
		!reader.Read_U32(m.iSequenceSourceRevision) || !reader.Read_U32(m.iStartTick) || !reader.Read_U32(m.iEndTick) ||
		!reader.Read_U32(m.iServerTick) || !reader.Read_U32(m.iFlowEntryIndex) ||
		!reader.Read_U32(m.iActionSourceRevision) || !reader.Read_U32(m.iOwnerPlayerId))
	{
		return false;
	}

	uint8_t count = 0u;

	if (!reader.Read_U8(count) || count > 4u)
	{
		return false;
	}

	for (unsigned i = 0; i < count; ++i)
	{
		PLAYER_ID id{};

		if (!reader.Read_U32(id))
		{
			return false;
		}

		m.ParticipantPlayerIds.push_back(id);
	}

	uint8_t flowPreview = 0u;

	if (!reader.Read_U8(m.iReadyMask) || !reader.Read_U8(flowPreview) || flowPreview > 1u)
	{
		return false;
	}

	m.bPatternFlowPreview = flowPreview != 0u;
	m.eWorldId = static_cast<WORLD_ID>(world);
	m.ePhase = static_cast<KOUKUSAYDON_RAID_PHASE>(phase);
	CPacketWriter validation;

	// 판단 2. 미리보기와 참가자 목록을 포함한 레이드 상태 전체가 일치해야 기존 표시 상태를 교체한다.
	if (!Write_Message(validation, m))
	{
		return false;
	}

	message = move(m);

	return true;
}

NS_END
