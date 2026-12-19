#include "PacketMessageFields.h"
#include "Shared_Defines.h"
#include <cctype>

NS_BEGIN(LostArk::Shared)

using namespace PacketFields;

NS_BEGIN(PacketFields)

// 닉네임을 검사할 때 UTF-8 다중 바이트 문자의 두 번째 이후 바이트는 10으로 시작해야 한다.
bool Is_Utf8Continuation(const uint8_t value) noexcept
{
	return 0x80u == (value & 0xC0u);
}

// 닉네임의 공백 검사에는 실행 환경의 로캘과 무관한 ASCII 기준을 쓴다.
bool Is_AsciiWhitespace(const char value) noexcept
{
	return ' ' == value || '\t' == value || '\n' == value || '\r' == value || '\f' == value || '\v' == value;
}

// 월드 스냅샷에서 복원한 이동 상태가 허용 범위에 드는지 검사한다.
bool Is_Valid_Locomotion(PLAYER_LOCOMOTION_STATE state)
{
	return static_cast<uint8_t>(state) < static_cast<uint8_t>(PLAYER_LOCOMOTION_STATE::END);
}

// 호출 · PacketFields::Is_Valid_PlayerSnapshot(PacketMessages_World.cpp)
bool Is_Valid_PlayerAction(const PLAYER_ACTION_STATE state)
{
	return static_cast<uint8_t>(state) < static_cast<uint8_t>(PLAYER_ACTION_STATE::END);
}

// 호출 · PacketFields::Is_Valid_PlayerSnapshot(PacketMessages_World.cpp)
bool Is_Valid_Stance(const PLAYER_STANCE_ID stance)
{
	return static_cast<uint8_t>(stance) < static_cast<uint8_t>(PLAYER_STANCE_ID::END);
}

// 호출 · PacketFields::Is_Valid_PlayerSnapshot(PacketMessages_World.cpp)
bool Is_Valid_PlayerAttachmentSlot(const PLAYER_ATTACHMENT_SLOT slot)
{
	return static_cast<uint8_t>(slot) < static_cast<uint8_t>(PLAYER_ATTACHMENT_SLOT::END);
}

// 호출 · PacketFields::Is_Valid_PlayerSnapshot(PacketMessages_World.cpp)
bool Is_Valid_Cooldowns(const vector<SKILL_COOLDOWN_SNAPSHOT>& cooldowns)
{
	if (cooldowns.size() > MAX_PLAYER_COOLDOWNS)
	{
		return false;
	}

	for (size_t i = 0; i < cooldowns.size(); ++i)
	{
		if (cooldowns[i].iSkillId == INVALID_SKILL_ID || 0 == cooldowns[i].iCooldownEndTick)
		{
			return false;
		}

		for (size_t j = i + 1; j < cooldowns.size(); ++j)
		{
			// 판단 1. 한 스킬의 재사용 종료 틱이 두 줄에 나뉘면 적용할 시각이 모호하다. 같은 스킬 ID가 다시 나오면 목록을 거절한다.
			if (cooldowns[i].iSkillId == cooldowns[j].iSkillId)
			{
				return false;
			}
		}
	}

	return true;
}

/* NONE mode는 빈 slot만 허용한다. 나머지 mode는 빈 값 또는 8개 icon 범위의 index를 허용한다. */
// 호출 · PacketFields::Is_Valid_PlayerSnapshot(PacketMessages_World.cpp)
bool Is_Valid_KoukuHudSlots(const PLAYER_SNAPSHOT& snapshot)
{
	for (size_t slot = 0u; slot < KOUKU_HUD_SLOT_COUNT; ++slot)
	{
		const int8_t index = snapshot.ModeSkillIndexBySlot[slot];

		if (index < KOUKU_HUD_SLOT_EMPTY || index >= static_cast<int8_t>(KOUKU_HUD_SLOT_COUNT))
		{
			return false;
		}

		// 판단 1. 쿠크 전용 HUD가 꺼져 있으면 모드 스킬을 가리키는 슬롯이 남아서는 안 된다. 이전 모드가 일반 HUD에 섞이는 것을 거른다.
		if (KOUKU_HUD_MODE::NONE == snapshot.eKoukuHudMode && KOUKU_HUD_SLOT_EMPTY != index)
		{
			return false;
		}
	}

	return true;
}

// Stable ID와 item ID는 같은 문자 집합을 사용하며 바이트 상한은 호출자가 정한다.
static bool Is_StableIdCharacter(unsigned char character)
{
	return 0 != isalnum(character) || character == '_' || character == '-' || character == '.';
}

// 주요 호출 · PacketFields::Is_Valid_ValtanPatternFlowSlot, PacketFields::Is_Valid_TestLifecycle(PacketMessages_Boss.cpp)
bool Is_Valid_StableId(const string& value, const bool allowEmpty)
{
	return (allowEmpty && value.empty()) || (!value.empty() && value.size() <= MAX_STABLE_NETWORK_ID_BYTES &&
											 all_of(value.begin(), value.end(), Is_StableIdCharacter));
}

// 주요 호출 · PacketFields::Is_Valid_TestLifecycle(PacketMessages_Boss.cpp), PacketFields::Is_Valid_ValtanPatternFlowLifecycle(PacketMessages_Boss.cpp)
bool Is_Valid_BoundedReason(const string& value, const size_t maximumBytes, const bool allowEmpty)
{
	return value.size() <= maximumBytes && (allowEmpty || !value.empty()) && string::npos == value.find('\0');
}

// 호출 · PacketFields::Is_Valid_DataRevisionPrepareIdentity(PacketMessages_Revision.cpp), PacketFields::Is_Valid_DataRevisionPrepareResponse(PacketMessages_Revision.cpp)
bool Is_Valid_PresentationLaneMask(const uint32_t mask) noexcept
{
	return 0u == (mask & ~GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK);
}

// 주요 호출 · PacketFields::Read_RequiredPinnedRevisions, PacketFields::Write_RequiredPinnedRevisions
bool Are_Valid_RequiredPinnedRevisions(
	const GameplayDataRevision& activeRevision, const vector<GameplayDataRevision>& revisions)
{
	if (!activeRevision.Is_Valid() || revisions.size() > MAX_REQUIRED_PINNED_GAMEPLAY_REVISIONS)
	{
		return false;
	}

	for (size_t index = 0; index < revisions.size(); ++index)
	{
		// 판단 1. 유지 목록은 활성 세대와 별개로 과거 실행에 필요한 세대를 담는다. 미지정 값이나 활성 세대 자체가 들어 있으면 거절한다.
		if (!revisions[index].Is_Valid() || revisions[index] == activeRevision)
		{
			return false;
		}

		for (size_t other = index + 1u; other < revisions.size(); ++other)
		{
			if (revisions[index] == revisions[other])
			{
				return false;
			}
		}
	}

	return true;
}

// 호출 · Write_Message(PacketMessages_World.cpp)
bool Write_RequiredPinnedRevisions(
	CPacketWriter& writer, const GameplayDataRevision& activeRevision, const vector<GameplayDataRevision>& revisions)
{
	// 판단 1. 활성 리비전과 유지 목록의 관계를 확인한 후 활성 세대를 먼저 쓴다. 뒤 항목이 어느 스냅샷과 함께 쓰일지 정하는 순서다.
	if (!Are_Valid_RequiredPinnedRevisions(activeRevision, revisions) ||
		!Write_GameplayDataRevision(writer, activeRevision))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(revisions.size()));

	for (const GameplayDataRevision& revision : revisions)
	{
		if (!Write_GameplayDataRevision(writer, revision))
		{
			return false;
		}
	}

	return true;
}

// 호출 · Read_Message(PacketMessages_World.cpp)
bool Read_RequiredPinnedRevisions(
	CPacketReader& reader, GameplayDataRevision& activeRevision, vector<GameplayDataRevision>& revisions)
{
	GameplayDataRevision decodedActive{};
	uint8_t count = 0;

	if (!Read_GameplayDataRevision(reader, decodedActive) || !reader.Read_U8(count) ||
		count > MAX_REQUIRED_PINNED_GAMEPLAY_REVISIONS)
	{
		return false;
	}

	vector<GameplayDataRevision> decoded;
	decoded.reserve(count);

	for (uint8_t index = 0; index < count; ++index)
	{
		GameplayDataRevision revision{};

		if (!Read_GameplayDataRevision(reader, revision))
		{
			return false;
		}

		decoded.push_back(revision);
	}

	// 판단 1. 활성 세대와 유지할 항목을 지역 값에 모은 다음 최종 중복·유효성 검사를 통과해야 호출자의 목록을 교체한다.
	if (!Are_Valid_RequiredPinnedRevisions(decodedActive, decoded))
	{
		return false;
	}

	activeRevision = decodedActive;
	revisions = move(decoded);

	return true;
}

// 아이템 ID에 허용하는 문자는 Is_Valid_StableId의 규칙을 따른다.
// 패킷에 실을 수 있는 길이는 일반 stable ID보다 짧은 아이템 ID 전용 상한으로 제한한다.
// 주요 호출 · PacketFields::Is_Valid_InventoryItems(PacketMessages_Inventory.cpp), PacketFields::Is_Valid_ShopBasket(PacketMessages_Inventory.cpp)
bool Is_Valid_ItemId(const string& value)
{
	return !value.empty() && value.size() <= MAX_ITEM_ID_BYTES &&
		   all_of(value.begin(), value.end(), Is_StableIdCharacter);
}

// 주요 호출 · Is_Valid_WorldEntitySpawnOwner, Read_Message(PacketMessages_World.cpp)
bool Is_Valid_WorldEntityKind(const WORLD_ENTITY_KIND kind)
{
	return static_cast<uint8_t>(kind) < static_cast<uint8_t>(WORLD_ENTITY_KIND::END);
}

// 호출 · PacketFields::Is_Valid_WorldEntitySnapshot(PacketMessages_World.cpp)
bool Is_Valid_WorldEntityAction(const WORLD_ENTITY_ACTION action)
{
	return static_cast<uint8_t>(action) < static_cast<uint8_t>(WORLD_ENTITY_ACTION::END);
}

// 호출 · PacketFields::Is_Valid_WorldEntitySnapshot(PacketMessages_World.cpp)
bool Is_Default_BossCombatSnapshot(const BOSS_COMBAT_SNAPSHOT& snapshot)
{
	return 0u == snapshot.iStateRevision && 0u == snapshot.iAlivePartMask && 0u == snapshot.iFlags &&
		   0u == snapshot.iCurrentStagger && 0u == snapshot.iMaximumStagger && 0u == snapshot.iCurrentShield &&
		   0u == snapshot.iMaximumShield && 0u == snapshot.iResponseProgress && 0u == snapshot.iResponseThreshold &&
		   BOSS_MECHANIC_GAUGE_KIND::NONE == snapshot.eMechanicGaugeKind && 0u == snapshot.iCurrentMechanicGauge &&
		   0u == snapshot.iMaximumMechanicGauge && 1u == snapshot.iGameplayPhase;
}

// 호출 · PacketFields::Is_Valid_WorldEntitySnapshot(PacketMessages_World.cpp)
bool Is_Valid_BossCombatSnapshot(const BOSS_COMBAT_SNAPSHOT& snapshot)
{
	const bool hasShield = Has_BossCombatFlag(snapshot.iFlags, BOSS_COMBAT_STATE_FLAG::SHIELDED);
	const bool isInvulnerable = Has_BossCombatFlag(snapshot.iFlags, BOSS_COMBAT_STATE_FLAG::INVULNERABLE);
	const bool isGhostHidden = Has_BossCombatFlag(snapshot.iFlags, BOSS_COMBAT_STATE_FLAG::GHOST_HIDDEN);

	return 0u != snapshot.iStateRevision && 0u == (snapshot.iFlags & ~BOSS_COMBAT_STATE_KNOWN_FLAG_MASK) &&
		   snapshot.iCurrentStagger <= snapshot.iMaximumStagger && snapshot.iCurrentShield <= snapshot.iMaximumShield &&
		   snapshot.iResponseProgress <= snapshot.iResponseThreshold &&
		   // 판단 1. 기믹 게이지가 없는 보스는 현재·최대 게이지도 비어 있어야 한다. 게이지가 있는 경우에는 해당 종류에 맞는 범위를 검사한다.
		   (snapshot.eMechanicGaugeKind == BOSS_MECHANIC_GAUGE_KIND::NONE
				? (snapshot.iCurrentMechanicGauge == 0u && snapshot.iMaximumMechanicGauge == 0u)
				: ((snapshot.eMechanicGaugeKind == BOSS_MECHANIC_GAUGE_KIND::STAGGER ||
					snapshot.eMechanicGaugeKind == BOSS_MECHANIC_GAUGE_KIND::BOSS_HP) &&
				   snapshot.iMaximumMechanicGauge > 0u &&
				   snapshot.iCurrentMechanicGauge <= snapshot.iMaximumMechanicGauge)) &&
		   (hasShield == (0u != snapshot.iCurrentShield)) &&
		   (!isGhostHidden || (isInvulnerable && snapshot.iGameplayPhase >= 3u)) && 0u != snapshot.iGameplayPhase;
}

// 호출 · PacketFields::Is_Valid_WorldEntitySnapshot(PacketMessages_World.cpp)
bool Is_Default_PortalRushRouteSnapshot(const PORTAL_RUSH_ROUTE_SNAPSHOT& route)
{
	return !route.isValid && 0.f == route.fStartX && 0.f == route.fStartY && 0.f == route.fStartZ &&
		   0.f == route.fEndX && 0.f == route.fEndY && 0.f == route.fEndZ;
}

// 호출 · PacketFields::Is_Valid_WorldEntitySnapshot(PacketMessages_World.cpp)
bool Is_Valid_PortalRushRouteSnapshot(const PORTAL_RUSH_ROUTE_SNAPSHOT& route)
{
	const float deltaX = route.fEndX - route.fStartX;
	const float deltaZ = route.fEndZ - route.fStartZ;

	return route.isValid && isfinite(route.fStartX) && isfinite(route.fStartY) && isfinite(route.fStartZ) &&
		   isfinite(route.fEndX) && isfinite(route.fEndY) && isfinite(route.fEndZ) && isfinite(deltaX) &&
		   isfinite(deltaZ) && deltaX * deltaX + deltaZ * deltaZ > 0.000001f;
}

// 호출 · PacketFields::Are_BossCombatEventsCanonical(PacketMessages_World.cpp)
bool Is_Valid_BossCombatEvent(const BOSS_COMBAT_EVENT& event)
{
	return 0u != event.iEventSequence && 0u != event.iEventTick && event.iBossNetEntityId != INVALID_NET_ENTITY_ID &&
		   BOSS_COMBAT_EVENT_KIND::PART_BROKEN == event.eKind && 0u != event.iPartMask;
}

// 호출 · PacketFields::Are_CombatObjectSnapshotsCanonical(PacketMessages_World.cpp)
bool Is_Valid_CombatObjectSnapshot(const COMBAT_OBJECT_SNAPSHOT& snapshot)
{
	return snapshot.iCombatObjectId != INVALID_COMBAT_OBJECT_ID &&
		   snapshot.iSourceNetEntityId != INVALID_NET_ENTITY_ID && isfinite(snapshot.fPositionX) &&
		   isfinite(snapshot.fPositionY) && isfinite(snapshot.fPositionZ) && isfinite(snapshot.fYawDegrees) &&
		   snapshot.PinnedDefinitionRevision.Is_Valid();
}

// 호출 · PacketFields::Is_Valid_DestructionStateWire(PacketMessages_World.cpp)
bool Is_Valid_DestructionState(const WORLD_DESTRUCTION_RUNTIME_STATE state)
{
	return static_cast<uint8_t>(state) < static_cast<uint8_t>(WORLD_DESTRUCTION_RUNTIME_STATE::END);
}

// 주요 호출 · PacketFields::Write_ValtanDecisionTrace(PacketMessages_Boss.cpp), PacketFields::Write_DestructionDiagnostics(PacketMessages_World.cpp)
void Write_U64(CPacketWriter& writer, const uint64_t value)
{
	writer.Write_U32(static_cast<uint32_t>(value));
	writer.Write_U32(static_cast<uint32_t>(value >> 32));
}

// 주요 호출 · PacketFields::Read_ValtanDecisionTrace(PacketMessages_Boss.cpp), PacketFields::Read_DestructionDiagnostics(PacketMessages_World.cpp)
bool Read_U64(CPacketReader& reader, uint64_t& value)
{
	uint32_t low = 0;
	uint32_t high = 0;

	// 판단 1. 상위와 하위 32비트를 모두 읽은 뒤 64비트 값으로 결합한다. 잘린 상위 부분을 0으로 메운 값으로 처리하지 않는다.
	if (!reader.Read_U32(low) || !reader.Read_U32(high))
	{
		return false;
	}

	value = static_cast<uint64_t>(low) | (static_cast<uint64_t>(high) << 32);

	return true;
}

// 주요 호출 · PacketFields::Is_StableTestOperation, PacketFields::Is_Valid_TestRequest(PacketMessages_Boss.cpp)
bool Is_NextTestOperation(const uint8_t rawOperation)
{
	return static_cast<uint8_t>(VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID) == rawOperation ||
		   static_cast<uint8_t>(VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID) == rawOperation ||
		   static_cast<uint8_t>(VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID) == rawOperation;
}

// 주요 호출 · PacketFields::Is_StableTestOperation, PacketFields::Is_Valid_TestRequest(PacketMessages_Boss.cpp)
bool Is_RestartTestOperation(const uint8_t rawOperation)
{
	return static_cast<uint8_t>(VALTAN_TEST_OPERATION::RESTART_PATTERN_ID) == rawOperation;
}

// 주요 호출 · PacketFields::Is_StableTestOperation, PacketFields::Is_Valid_TestRequest(PacketMessages_Boss.cpp)
bool Is_PlayPatternIdTestOperation(const uint8_t rawOperation)
{
	return static_cast<uint8_t>(VALTAN_TEST_OPERATION::PLAY_PATTERN_ID) == rawOperation;
}

// 호출 · PacketFields::Read_TestIdentity(PacketMessages_Boss.cpp), PacketFields::Write_TestIdentity(PacketMessages_Boss.cpp)
bool Is_StableTestOperation(const uint8_t rawOperation)
{
	return Is_NextTestOperation(rawOperation) || Is_RestartTestOperation(rawOperation) ||
		   Is_PlayPatternIdTestOperation(rawOperation);
}

// 패턴 흐름의 revision은 소문자 16진수로만 전송한다.
static bool Is_LowerHexDigit(unsigned char value)
{
	return ('0' <= value && value <= '9') || ('a' <= value && value <= 'f');
}

// 주요 호출 · PacketFields::Is_Valid_ValtanPatternFlowLifecycle(PacketMessages_Boss.cpp), PacketFields::Is_Valid_ValtanPatternFlowResult(PacketMessages_Boss.cpp)
bool Is_Valid_ValtanPatternFlowRevision(const string& revision, const bool allowEmpty)
{
	// 판단 1. 흐름 리비전이 비어 있는 경우는 호출자가 빈 값을 허용한 상황에서만 유효하다. 일반 실행이 미지정 리비전으로 승인되는 것을 막는다.
	if (revision.empty())
	{
		return allowEmpty;
	}

	return VALTAN_PATTERN_FLOW_REVISION_HEX_BYTES == revision.size() &&
		   all_of(revision.begin(), revision.end(), Is_LowerHexDigit);
}

// PacketMessages_Boss.cpp의 발탄 Flow 검증이 슬롯 목록의 predicate로 넘긴다. 슬롯의 ID와 재생 조건이 허용 범위인지 확인한다.
bool Is_Valid_ValtanPatternFlowSlot(const VALTAN_PATTERN_FLOW_SLOT_WIRE& slot)
{
	return Is_Valid_StableId(slot.strSlotId, false) && Is_Valid_StableId(slot.strPatternId, false);
}

// 호출 · PacketFields::Is_Valid_ValtanDecisionTraceResponse(PacketMessages_Boss.cpp)
bool Has_Empty_ValtanDecisionTracePayload(const S2C_VALTAN_DECISION_TRACE_RESPONSE& message)
{
	return !message.DefinitionRevision.Is_Valid() && 0u == message.Trace.iTraceSequence &&
		   message.Trace.strRotationId.empty() && message.Trace.strPendingPatternId.empty() &&
		   message.Trace.strSelectedPatternId.empty() && message.Trace.Candidates.empty();
}

// 호출 · PacketFields::ValidGuidePrompt(PacketMessages_Party.cpp), PacketFields::ValidGuideState(PacketMessages_Party.cpp)
bool ValidGuideText(string_view text, size_t limit, bool emptyAllowed)
{
	if (text.size() > limit || (!emptyAllowed && text.empty()))
	{
		return false;
	}

	for (size_t offset = 0u; offset < text.size();)
	{
		const auto first = static_cast<unsigned char>(text[offset]);

		if (first < 0x80u)
		{
			// 판단 1. ASCII 제어 문자 중 줄바꿈·탭만 대사에 허용한다. 한 글자가 여러 바이트이면 다음 단계에서 UTF-8 문자 경계도 검사한다.
			if ((first < 0x20u && first != '\n' && first != '\t') || first == 0x7fu)
			{
				return false;
			}

			++offset;
			continue;
		}

		const size_t width = first < 0xe0u ? 2u : first < 0xf0u ? 3u : 4u;

		if (offset + width > text.size() || !Is_Valid_PlayerNickname(text.substr(offset, width)))
		{
			return false;
		}

		offset += width;
	}

	return true;
}

NS_END

// 호출 · Write_Message(PacketMessages_World.cpp)
bool Is_Valid_SequenceInstanceId(const string_view instanceId) noexcept
{
	if (instanceId.empty() || instanceId.size() > MAX_SEQUENCE_INSTANCE_ID_BYTES)
	{
		return false;
	}

	for (const char character : instanceId)
	{
		const auto value = static_cast<unsigned char>(character);
		const bool allowed = (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
							 (value >= '0' && value <= '9') || '_' == value || '-' == value || '.' == value;

		// 판단 1. 시퀀스 인스턴스 ID는 허용된 문자로만 구성해야 한다. 다른 문자를 바꿔 저장하면 원래 식별자와 구별할 수 없어 즉시 거절한다.
		if (!allowed)
		{
			return false;
		}
	}

	return true;
}

// 호출 · GameRoomDetail::Is_Valid_EnterWorld(GameRoom_Helpers.cpp)
bool Is_Valid_VoiceType(const uint8_t voiceType) noexcept
{
	return voiceType >= MIN_VOICE_TYPE && voiceType <= MAX_VOICE_TYPE;
}

// 주요 호출 · PacketFields::ValidGuideText, Client::CCharacterSelectionState::Try_Resolve_ForWorld(CharacterSelectionState.cpp)
bool Is_Valid_PlayerNickname(const string_view nickname) noexcept
{
	if (nickname.empty() || nickname.size() > MAX_NICKNAME_BYTES || Is_AsciiWhitespace(nickname.front()) ||
		Is_AsciiWhitespace(nickname.back()))
	{
		return false;
	}

	const auto* bytes = reinterpret_cast<const uint8_t*>(nickname.data());
	size_t offset = 0u;

	while (offset < nickname.size())
	{
		const uint8_t first = bytes[offset];
		uint32_t codePoint = 0u;
		size_t length = 0u;

		if (first <= 0x7Fu)
		{
			codePoint = first;
			length = 1u;
		}
		else if (first >= 0xC2u && first <= 0xDFu)
		{
			// 판단 1. 2바이트 UTF-8 문자는 뒤에 올 연속 바이트까지 있어야 한다. 잘린 한 글자를 유효한 닉네임의 일부로 받아들이지 않는다.
			if (offset + 1u >= nickname.size() || !Is_Utf8Continuation(bytes[offset + 1u]))
			{
				return false;
			}

			codePoint = ((first & 0x1Fu) << 6u) | (bytes[offset + 1u] & 0x3Fu);
			length = 2u;
		}
		// 판단 2. 3바이트 문자는 뒤의 두 연속 바이트까지 있어야 한다. 첫 바이트가 E0 또는 ED이면 둘째 바이트 범위도 제한해 과잉 인코딩과 서로게이트를 거절한다.
		else if (first >= 0xE0u && first <= 0xEFu)
		{
			if (offset + 2u >= nickname.size() || !Is_Utf8Continuation(bytes[offset + 1u]) ||
				!Is_Utf8Continuation(bytes[offset + 2u]) || (0xE0u == first && bytes[offset + 1u] < 0xA0u) ||
				(0xEDu == first && bytes[offset + 1u] > 0x9Fu))
			{
				return false;
			}

			codePoint = ((first & 0x0Fu) << 12u) | ((bytes[offset + 1u] & 0x3Fu) << 6u) | (bytes[offset + 2u] & 0x3Fu);
			length = 3u;
		}
		// 판단 2-1. 4바이트 접두 뒤의 세 바이트를 모두 확인한다. F0와 F4의 둘째 바이트는 각각 최솟값과 유니코드 최댓값을 넘는 표기를 걸러낸다.
		else if (first >= 0xF0u && first <= 0xF4u)
		{
			if (offset + 3u >= nickname.size() || !Is_Utf8Continuation(bytes[offset + 1u]) ||
				!Is_Utf8Continuation(bytes[offset + 2u]) || !Is_Utf8Continuation(bytes[offset + 3u]) ||
				(0xF0u == first && bytes[offset + 1u] < 0x90u) || (0xF4u == first && bytes[offset + 1u] > 0x8Fu))
			{
				return false;
			}

			codePoint = ((first & 0x07u) << 18u) | ((bytes[offset + 1u] & 0x3Fu) << 12u) |
						((bytes[offset + 2u] & 0x3Fu) << 6u) | (bytes[offset + 3u] & 0x3Fu);
			length = 4u;
		}
		else
		{
			return false;
		}

		if (0u == codePoint || codePoint <= 0x1Fu || (codePoint >= 0x7Fu && codePoint <= 0x9Fu) ||
			(codePoint >= 0xD800u && codePoint <= 0xDFFFu) || codePoint > 0x10FFFFu)
		{
			return false;
		}

		offset += length;
	}

	return true;
}

// 호출 · GameRoomDetail::Is_Valid_EnterWorld(GameRoom_Helpers.cpp)
bool Is_Valid_PlayerAppearance(const string_view text, const CHARACTER_CLASS_ID characterClass)
{
	// 판단 1. 외형을 따로 지정하지 않은 경우와 잘못된 외형 문서를 구분한다. 내용이 있으면 크기·직업·JSON 객체까지 검사한다.
	if (text.empty())
	{
		return true; // 빈 외형 문자열은 해당 직업의 기본 외형을 명시적으로 선택한 값이다.
	}

	if (text.size() > MAX_PLAYER_APPEARANCE_BYTES || characterClass >= CHARACTER_CLASS_ID::END)
	{
		return false;
	}

	static constexpr string_view classes[] =
		{"LanceMaster", "Gunslinger", "Slayer", "Artist", "Destroyer", "DimensionMaster", "Warlord", "GuardianKnight"};
	const auto index = static_cast<size_t>(characterClass);

	if (index >= size(classes))
	{
		return false;
	}

	// Is_Valid_PlayerAppearance에서 외형 JSON과 기대 직업을 한 번의 검증 동안 차용한다. 읽은 위치와 토큰 수, 필수 필드 확인 상태를 보유한다.
	struct PRESET_READER
	{
		// 외형 preset의 구분자·값을 읽기 전에 공백 위치를 건너뛴다. pos는 차용한 문자열 안에서만 이동한다.
		void Space()
		{
			while (pos < text.size() &&
				   (text[pos] == ' ' || text[pos] == '\r' || text[pos] == '\n' || text[pos] == '\t'))
			{
				++pos;
			}
		}

		// 외형 JSON parser가 다음 구분 문자를 기대할 때 쓴다. 공백 뒤에 c가 있어야 그 문자까지 소비한다.
		bool Take(char c)
		{
			Space();

			if (pos == text.size() || text[pos] != c)
			{
				return false;
			}

			++pos;

			return true;
		}

		// 외형 JSON의 키나 문자열 값을 읽으면 원래 문자열 안의 내용을 out에 차용해 돌려준다.
		bool String(string_view& out)
		{
			if (!Take('"'))
			{
				return false;
			}

			const auto start = pos;

			while (pos < text.size() && text[pos] != '"')
			{
				const char c = text[pos++];

				if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
					  c == '-' || c == '.') ||
					pos - start > 96u)
				{
					return false;
				}
			}

			if (pos == text.size())
			{
				return false;
			}

			out = text.substr(start, pos - start);
			++pos;

			return !out.empty();
		}

		// 외형 JSON의 수치 필드를 읽어 out에 전달한다. 허용 문법과 유효한 숫자인지를 함께 확인한다.
		bool Number(double& out)
		{
			Space();

			const auto start = pos;

			if (pos < text.size() && text[pos] == '-')
			{
				++pos;
			}

			if (pos == text.size() || text[pos] < '0' || text[pos] > '9')
			{
				return false;
			}

			if (text[pos] == '0')
			{
				++pos;
			}
			else
			{
				while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9')
				{
					++pos;
				}
			}

			// 판단 2. 소수점은 정수 뒤에 올 수 있지만 뒤에 숫자가 하나 이상 있어야 한다. 점만 소비하고 값이 완성됐다고 처리하지 않는다.
			if (pos < text.size() && text[pos] == '.')
			{
				++pos;

				const auto begin = pos;

				while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9')
				{
					++pos;
				}

				if (begin == pos)
				{
					return false;
				}
			}

			// 판단 3. 지수 부호는 선택 사항이지만 지수 숫자는 필수다. e 또는 E 다음에 부호까지만 온 경우 외형 JSON 숫자를 거절한다.
			if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E'))
			{
				++pos;

				if (pos < text.size() && (text[pos] == '+' || text[pos] == '-'))
				{
					++pos;
				}

				const auto begin = pos;

				while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9')
				{
					++pos;
				}

				if (begin == pos)
				{
					return false;
				}
			}

			const auto result = from_chars(text.data() + start, text.data() + pos, out);

			return result.ec == errc{} && result.ptr == text.data() + pos && isfinite(out) && abs(out) <= 1024.0;
		}

		// 중첩 값을 읽을 때 depth를 전달해 외형 preset이 허용하는 범위 안에서 계산하도록 한다.
		bool Value(unsigned depth)
		{
			if (depth > 6u || ++tokens > 2048u)
			{
				return false;
			}

			Space();

			if (pos == text.size())
			{
				return false;
			}

			if (text[pos] == '{')
			{
				return Object(depth);
			}

			// 판단 4. 빈 배열은 즉시 닫을 수 있다. 원소가 있으면 깊이를 올려 최대 128개까지 읽고 원소 사이 쉼표와 닫힘까지 확인한다.
			if (text[pos] == '[')
			{
				++pos;

				if (Take(']'))
				{
					return true;
				}

				for (unsigned count = 0; count < 128u; ++count)
				{
					if (!Value(depth + 1))
					{
						return false;
					}

					if (Take(']'))
					{
						return true;
					}

					if (!Take(','))
					{
						return false;
					}
				}

				return false;
			}

			if (text.substr(pos, 4) == "true")
			{
				pos += 4;
				return true;
			}

			if (text.substr(pos, 5) == "false")
			{
				pos += 5;
				return true;
			}

			double value = 0;

			return Number(value);
		}

		// 외형 객체의 키와 값을 읽어 직업·버전 등 필수 필드의 확인 여부를 parser에 기록한다.
		bool Object(unsigned depth)
		{
			if (depth > 6u || !Take('{'))
			{
				return false;
			}

			vector<string_view> keys;

			if (Take('}'))
			{
				return depth != 0u;
			}

			for (unsigned count = 0; count < 128u; ++count)
			{
				string_view key;

				if (!String(key) || find(keys.begin(), keys.end(), key) != keys.end() || !Take(':'))
				{
					return false;
				}

				keys.push_back(key);

				// 판단 5. 루트의 schema와 class는 문서의 정체성을 결정하므로 일반 중첩 값처럼 건너뛰지 않는다. 문자열을 읽어 허용한 이름인지 검사한다.
				if (depth == 0u && (key == "schema" || key == "class"))
				{
					string_view value;

					if (!String(value))
					{
						return false;
					}

					if (key == "schema")
					{
						if (value != "lostark.customizing-preset")
						{
							return false;
						}

						schema = true;
					}
					else
					{
						if (value != expectedClass)
						{
							return false;
						}

						character = true;
					}
				}
				else if (depth == 0u && key == "formatVersion")
				{
					double value = 0;

					if (!Number(value) || value != 1.0)
					{
						return false;
					}

					version = true;
				}
				else if (!Value(depth + 1u))
				{
					return false;
				}

				if (Take('}'))
				{
					return true;
				}

				if (!Take(','))
				{
					return false;
				}
			}

			return false;
		}
		string_view text, expectedClass;
		size_t pos = 0u, tokens = 0u;
		bool schema = false, version = false, character = false;
	};

	try
	{
		PRESET_READER reader{text, classes[index]};

		if (!reader.Object(0u))
		{
			return false;
		}

		reader.Space();
		return reader.pos == text.size() && reader.schema && reader.version && reader.character;
	}
	catch (...)
	{
		return false;
	}
}

// 호출 · Client::CClientReplication::Apply_WorldEntitySpawn(ClientReplication.cpp)
bool Is_Valid_WorldEntitySpawnOwner(const S2C_WORLD_ENTITY_SPAWNED& spawned, const S2C_WORLD_ENTITY_SPAWNED* pOwner)
{
	if (INVALID_NET_ENTITY_ID == spawned.iNetEntityId || !Is_Valid_WorldEntityKind(spawned.eKind) ||
		!spawned.PinnedDefinitionRevision.Is_Valid())
	{
		return false;
	}

	// 판단 1. 소유 보스가 없는 독립 엔티티와 보스가 생성한 종속 엔티티는 서로 다른 소유 규칙을 따른다.
	if (INVALID_NET_ENTITY_ID == spawned.iOwnerBossNetEntityId)
	{
		return nullptr == pOwner;
	}

	return WORLD_ENTITY_KIND::BOSS == spawned.eKind && spawned.iOwnerBossNetEntityId != spawned.iNetEntityId &&
		   nullptr != pOwner && spawned.iOwnerBossNetEntityId == pOwner->iNetEntityId &&
		   WORLD_ENTITY_KIND::BOSS == pOwner->eKind && INVALID_NET_ENTITY_ID == pOwner->iOwnerBossNetEntityId &&
		   pOwner->PinnedDefinitionRevision.Is_Valid() &&
		   spawned.PinnedDefinitionRevision == pOwner->PinnedDefinitionRevision && !spawned.strEncounterId.empty() &&
		   spawned.strEncounterId == pOwner->strEncounterId;
}

// 호출 · CGameRoom::Handle_MaharakaAITuning(GameRoom_MaharakaAI.cpp), parseTuning(GameRoom_MaharakaAI.cpp)
bool Is_Valid_MaharakaAITuning(const MAHARAKA_AI_TUNING& t)
{
	return t.iRevision && t.iBotCount <= 20u && t.iDecisionTicks >= 1u && t.iDecisionTicks <= 300u &&
		   t.iMoveRetargetTicks >= t.iDecisionTicks && t.iMoveRetargetTicks <= 900u && t.iSkillIntervalTicks >= 6u &&
		   t.iSkillIntervalTicks <= 1800u && isfinite(t.fTargetRangeM) && t.fTargetRangeM >= 1.f &&
		   t.fTargetRangeM <= 30.f && isfinite(t.fMoveProbability) && t.fMoveProbability >= 0.f &&
		   t.fMoveProbability <= 1.f && isfinite(t.fAggression) && t.fAggression >= 0.f && t.fAggression <= 1.f &&
		   isfinite(t.fKnockbackRangeM) && t.fKnockbackRangeM >= 0.f && t.fKnockbackRangeM <= 12.f &&
		   t.iKnockbackMs >= 1u && t.iKnockbackMs <= 3000u;
}

NS_END
