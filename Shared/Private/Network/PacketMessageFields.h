#pragma once

#include "Network/PacketMessages.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"

NS_BEGIN(LostArk::Shared)

// 각 메시지의 구현 파일에서 공유한다. 외부 호출자는 PacketMessages.h의 Read_Message와 Write_Message를 사용한다.
NS_BEGIN(PacketFields)

// 보스 패턴 요청과 실행 상태, 판정 기록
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
	const GameplayDataRevision& replacementDefinitionRevision);
bool Is_Valid_TestResult(const uint8_t rawOperation, const uint8_t rawResult);
bool Is_Valid_TestLifecycle(const S2C_VALTAN_TEST_LIFECYCLE& message);
bool Is_Valid_ValtanBattlePreview(const VALTAN_BATTLE_PREVIEW_WIRE& preview, size_t& encodedBytes);
bool Is_Valid_ValtanPatternFlowStart(const C2S_DEBUG_VALTAN_PATTERN_FLOW_START& message);
bool Is_Valid_ValtanPatternFlowStop(const C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& message);
bool Is_Accepted_ValtanPatternFlowResult(const VALTAN_PATTERN_FLOW_RESULT result);
bool Is_Valid_ValtanPatternFlowResult(const S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& message);
bool Is_Valid_ValtanPatternFlowLifecycle(const S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& message);
bool Is_Valid_ValtanDecisionTraceCandidate(const VALTAN_DECISION_TRACE_CANDIDATE_WIRE& candidate);
bool Is_Valid_ValtanDecisionTrace(const VALTAN_DECISION_TRACE_WIRE& trace);
bool Is_Valid_ValtanDecisionTraceQuery(const C2S_VALTAN_DECISION_TRACE_QUERY& message);
bool Is_Valid_ValtanDecisionTraceResponse(const S2C_VALTAN_DECISION_TRACE_RESPONSE& message);
bool Write_ValtanDecisionTrace(CPacketWriter& writer, const VALTAN_DECISION_TRACE_WIRE& trace);
bool Read_ValtanDecisionTrace(CPacketReader& reader, VALTAN_DECISION_TRACE_WIRE& trace);
bool Is_Valid_KoukuSaydonTestOperation(const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION operation);
bool Is_Valid_KoukuSaydonTestScope(const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE& scope);
bool Is_Valid_KoukuSaydonTestRequestShape(
	const uint32_t requestSequence,
	const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION operation,
	const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE& scope,
	const string& patternId,
	const string& bundleId,
	const uint32_t expectedEpoch);
bool Write_KoukuSaydonTestScope(
	LostArk::Shared::CPacketWriter& writer, const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE& scope);
bool Read_KoukuSaydonTestScope(
	LostArk::Shared::CPacketReader& reader, LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE& scope);
bool Is_Valid_KoukuRaidFlowPreview(const LostArk::Shared::KOUKU_RAID_FLOW_PREVIEW_WIRE& flow, size_t& bytes);

// 여러 메시지에서 공유하는 문자, 식별자와 스냅샷 검증
bool Is_Utf8Continuation(const uint8_t value) noexcept;
bool Is_AsciiWhitespace(const char value) noexcept;
bool Is_Valid_Locomotion(LostArk::Shared::PLAYER_LOCOMOTION_STATE state);
bool Is_Valid_PlayerAction(const LostArk::Shared::PLAYER_ACTION_STATE state);
bool Is_Valid_Stance(const LostArk::Shared::PLAYER_STANCE_ID stance);
bool Is_Valid_PlayerAttachmentSlot(const LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot);
bool Is_Valid_Cooldowns(const vector<LostArk::Shared::SKILL_COOLDOWN_SNAPSHOT>& cooldowns);
bool Is_Valid_KoukuHudSlots(const LostArk::Shared::PLAYER_SNAPSHOT& snapshot);
bool Is_Valid_StableId(const string& value, const bool allowEmpty);
bool Is_Valid_BoundedReason(const string& value, const size_t maximumBytes, const bool allowEmpty);
bool Is_Valid_PresentationLaneMask(const uint32_t mask) noexcept;
bool Are_Valid_RequiredPinnedRevisions(
	const LostArk::Shared::GameplayDataRevision& activeRevision,
	const vector<LostArk::Shared::GameplayDataRevision>& revisions);
bool Write_RequiredPinnedRevisions(
	LostArk::Shared::CPacketWriter& writer,
	const LostArk::Shared::GameplayDataRevision& activeRevision,
	const vector<LostArk::Shared::GameplayDataRevision>& revisions);
bool Read_RequiredPinnedRevisions(
	LostArk::Shared::CPacketReader& reader,
	LostArk::Shared::GameplayDataRevision& activeRevision,
	vector<LostArk::Shared::GameplayDataRevision>& revisions);
bool Is_Valid_ItemId(const string& value);
bool Is_Valid_WorldEntityKind(const LostArk::Shared::WORLD_ENTITY_KIND kind);
bool Is_Valid_WorldEntityAction(const LostArk::Shared::WORLD_ENTITY_ACTION action);
bool Is_Default_BossCombatSnapshot(const LostArk::Shared::BOSS_COMBAT_SNAPSHOT& snapshot);
bool Is_Valid_BossCombatSnapshot(const LostArk::Shared::BOSS_COMBAT_SNAPSHOT& snapshot);
bool Is_Default_PortalRushRouteSnapshot(const LostArk::Shared::PORTAL_RUSH_ROUTE_SNAPSHOT& route);
bool Is_Valid_PortalRushRouteSnapshot(const LostArk::Shared::PORTAL_RUSH_ROUTE_SNAPSHOT& route);
bool Is_Valid_BossCombatEvent(const LostArk::Shared::BOSS_COMBAT_EVENT& event);
bool Is_Valid_CombatObjectSnapshot(const LostArk::Shared::COMBAT_OBJECT_SNAPSHOT& snapshot);
bool Is_Valid_DestructionState(const LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_STATE state);
void Write_U64(LostArk::Shared::CPacketWriter& writer, const uint64_t value);
bool Read_U64(LostArk::Shared::CPacketReader& reader, uint64_t& value);
bool Is_NextTestOperation(const uint8_t rawOperation);
bool Is_RestartTestOperation(const uint8_t rawOperation);
bool Is_PlayPatternIdTestOperation(const uint8_t rawOperation);
bool Is_StableTestOperation(const uint8_t rawOperation);
bool Is_Valid_ValtanPatternFlowRevision(const string& revision, const bool allowEmpty);
bool Is_Valid_ValtanPatternFlowSlot(const VALTAN_PATTERN_FLOW_SLOT_WIRE& slot);
bool Has_Empty_ValtanDecisionTracePayload(const S2C_VALTAN_DECISION_TRACE_RESPONSE& message);
bool ValidGuideText(string_view text, size_t limit, bool emptyAllowed = false);

// 개발 도구 명령
void Write_MaharakaTuning(LostArk::Shared::CPacketWriter& w, const LostArk::Shared::MAHARAKA_AI_TUNING& t);
bool Read_MaharakaTuning(LostArk::Shared::CPacketReader& r, LostArk::Shared::MAHARAKA_AI_TUNING& t);

// 아이템과 장비
bool Is_Valid_InventoryItems(const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& items);
bool Is_Valid_ShopBasket(const LostArk::Shared::C2S_BUY_ITEMS& message);

// 파티 명단과 대전 상태
bool Is_Valid_ColosseumMatch(const LostArk::Shared::S2C_COLOSSEUM_MATCH_FOUND& match);
bool ValidColosseumState(const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& state);
void WriteColosseumPlayer(
	LostArk::Shared::CPacketWriter& writer, const LostArk::Shared::COLOSSEUM_MATCH_PLAYER_STATE& row);
bool ReadColosseumPlayer(LostArk::Shared::CPacketReader& reader, LostArk::Shared::COLOSSEUM_MATCH_PLAYER_STATE& row);
bool ValidRoster(const LostArk::Shared::S2C_PARTY_ROSTER& roster);
bool ValidRoomPingPoint(float x, float y, float z);
bool ValidGuidePrompt(const LostArk::Shared::S2C_GUIDE_PROMPT& value);
bool ValidGuideState(const LostArk::Shared::S2C_GUIDE_STATE& value);

// 플레이어 입력과 스킬
bool Is_Valid_SkillTargetIntent(const LostArk::Shared::SKILL_TARGET_INTENT_KIND intent);

// 게임 데이터 리비전과 준비 결과
bool Is_Valid_DataRevisionPrepareIdentity(
	const uint32_t sequence,
	const GameplayDataRevision& baseRevision,
	const GameplayDataRevision& candidateRevision,
	const uint32_t requiredLaneMask);
bool Is_Valid_DataRevisionPrepareResponse(const C2S_DATA_REVISION_PREPARE_RESPONSE& message);
bool Is_Valid_DataRevisionResult(const S2C_DATA_REVISION_RESULT& message);

// 월드 개체와 전투 스냅샷
bool Read_ActiveBuffs(LostArk::Shared::CPacketReader& reader, LostArk::Shared::PLAYER_SNAPSHOT& snapshot);
bool Read_ActiveBuffs(LostArk::Shared::CPacketReader& reader, LostArk::Shared::WORLD_ENTITY_SNAPSHOT& entity);
bool Read_KoukuHudSlots(LostArk::Shared::CPacketReader& reader, LostArk::Shared::PLAYER_SNAPSHOT& snapshot);
bool Is_Valid_PlayerSnapshot(const LostArk::Shared::PLAYER_SNAPSHOT& snapshot);
bool Is_SameOrForwardTick(const uint32_t current, const uint32_t start) noexcept;
bool Is_Valid_WorldEntitySnapshot(const LostArk::Shared::WORLD_ENTITY_SNAPSHOT& snapshot);
bool Is_Valid_DamageEvent(const LostArk::Shared::DAMAGE_EVENT& damage);
bool Are_BossCombatEventsCanonical(const vector<LostArk::Shared::BOSS_COMBAT_EVENT>& events);
bool Are_BossCombatEventsConsistent(
	const vector<LostArk::Shared::WORLD_ENTITY_SNAPSHOT>& entities,
	const vector<LostArk::Shared::BOSS_COMBAT_EVENT>& events);
bool Are_CombatObjectSnapshotsCanonical(const vector<LostArk::Shared::COMBAT_OBJECT_SNAPSHOT>& objects);
bool Are_CombatObjectSourcesPresent(
	const vector<LostArk::Shared::PLAYER_SNAPSHOT>& players,
	const vector<LostArk::Shared::WORLD_ENTITY_SNAPSHOT>& entities,
	const vector<LostArk::Shared::COMBAT_OBJECT_SNAPSHOT>& objects);
bool Is_Valid_CombatRuntimeRevision(const string& revision);
bool Is_Valid_DestructionStateWire(const LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE& state);
bool Are_DestructionStatesCanonical(const vector<LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE>& states);
bool Is_Valid_DestructionEventWire(const LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE& event);
bool Are_DestructionEventsCanonical(const vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE>& events);
bool Write_DestructionStateWire(
	LostArk::Shared::CPacketWriter& writer, const LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE& state);
bool Read_DestructionStateWire(
	LostArk::Shared::CPacketReader& reader, LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE& state);
bool Write_DestructionEventWire(
	LostArk::Shared::CPacketWriter& writer, const LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE& event);
bool Read_DestructionEventWire(
	LostArk::Shared::CPacketReader& reader, LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE& event);
bool Is_Valid_EncounterPropSlots(const vector<LostArk::Shared::ENCOUNTER_PROP_SLOT_WIRE>& slots);
void Write_DestructionDiagnostics(
	LostArk::Shared::CPacketWriter& writer, const LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS& diagnostics);
bool Read_DestructionDiagnostics(
	LostArk::Shared::CPacketReader& reader, LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS& diagnostics);
bool Are_Valid_WorldPickups(const LostArk::Shared::S2C_WORLD_SNAPSHOT& snapshot);
NS_END
NS_END
