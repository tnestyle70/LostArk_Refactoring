#pragma once

#include "Shared_Defines.h"

NS_BEGIN(LostArk::Shared)

// 호환되지 않는 형식 변경 시 Client와 Server의 버전을 함께 올린다.
// 아래 상수는 U8이며, 입장 요청은 버전과 월드 ID를 각각 U16으로 기록한다.
inline constexpr uint8_t NETWORK_PROTOCOL_VERSION = 135;

// 월드의 고정 식별자다. 이미 배포한 값은 순서를 바꿔 다시 배정하지 않는다.
enum class WORLD_ID : uint8_t
{
	BERN = 1,
	VALTAN_ARENA = 2,
	TRAINING_GROUND = 3,
	CHARACTER_SELECT_ARENA = 4,
	KOUKUSAYDON_ARENA = 5,
	MAHARAKA = 6,
	COLOSSEUM = 7,
	END
};

// 정의된 월드 ID인지 확인한다. 실제 입장 허용 여부는 서버가 결정한다.
constexpr bool Is_Known_World_Id(const WORLD_ID worldId)
{
	return WORLD_ID::BERN == worldId || WORLD_ID::VALTAN_ARENA == worldId || WORLD_ID::TRAINING_GROUND == worldId ||
		   WORLD_ID::CHARACTER_SELECT_ARENA == worldId || WORLD_ID::KOUKUSAYDON_ARENA == worldId ||
		   WORLD_ID::MAHARAKA == worldId || WORLD_ID::COLOSSEUM == worldId;
}

// 캐릭터를 생성하거나 월드에 입장할 때 Client와 Server가 공유하는 직업 ID다.
enum class CHARACTER_CLASS_ID : uint8_t
{
	LANCE_MASTER = 0,
	GUNSLINGER = 1,
	SLAYER = 2,
	ARTIST = 3,
	DESTROYER = 4,
	DIMENSIONMASTER = 5,
	WARLORD = 6,
	GUARDIANKNIGHT = 7,
	END
};

// END는 직업 수를 나타내므로 수신한 직업 ID로 허용하지 않는다.
constexpr bool Is_Known_Character_Class(const CHARACTER_CLASS_ID characterClass)
{
	return static_cast<uint8_t>(characterClass) < static_cast<uint8_t>(CHARACTER_CLASS_ID::END);
}

enum class PLAYER_SKILL_KIND : uint8_t
{
	ACTIVE = 0,
	COMBO = 1,
	HOLD = 2,
	// 방어 중 피격되면 반격 단계로 넘어간다. 입력 슬롯과 보스 카운터 성공 여부는 서버에서 따로 판정한다.
	COUNTER = 3,
	/* KNOCKDOWN 상태에서 일어나는 단일 clip이며 해당 상태에서만 시작한다. */
	STANDUP = 4,
	END
};

// protocol에 값이 있어도 runtime bundle이 준비되지 않을 수 있어 실제 입장 지원 class를 별도로 제한한다.
// 주요 호출 · CCharacter::Get_PresentationScale(Character.cpp), CCharacter::Load_ClipChains(Character.cpp)
constexpr bool Is_Supported_Playable_Character_Class(const CHARACTER_CLASS_ID characterClass)
{
	return CHARACTER_CLASS_ID::LANCE_MASTER == characterClass || CHARACTER_CLASS_ID::GUNSLINGER == characterClass ||
		   CHARACTER_CLASS_ID::SLAYER == characterClass || CHARACTER_CLASS_ID::ARTIST == characterClass ||
		   CHARACTER_CLASS_ID::DIMENSIONMASTER == characterClass || CHARACTER_CLASS_ID::WARLORD == characterClass ||
		   CHARACTER_CLASS_ID::GUARDIANKNIGHT == characterClass;
}

// 플레이어의 제어 주체가 인간인지 Server의 guide·Waterpang·Colosseum AI인지 구분하는 복제 값이다.
enum class PLAYER_CONTROL_KIND : uint8_t
{
	HUMAN = 0,
	GUIDE_AI = 1,
	WATERPANG_AI = 2,
	COLOSSEUM_MERCENARY_AI = 3
};

// 정의된 PLAYER_CONTROL_KIND 값인지 검사한다. 제어 방식을 선택하거나 변경하지 않는다.
// 호출 · PacketFields::Is_Valid_PlayerSnapshot(PacketMessages_World.cpp)
constexpr bool Is_Known_Player_Control_Kind(PLAYER_CONTROL_KIND kind)
{
	return kind == PLAYER_CONTROL_KIND::HUMAN || kind == PLAYER_CONTROL_KIND::GUIDE_AI ||
		   kind == PLAYER_CONTROL_KIND::WATERPANG_AI || kind == PLAYER_CONTROL_KIND::COLOSSEUM_MERCENARY_AI;
}

// Client→Server 요청과 Server→Client 응답·복제 메시지의 타입을 함께 정의한다.
enum class PACKET_TYPE : uint16_t
{
	INVALID,

	C2S_ENTER_WORLD,

	S2C_ENTER_ACCEPTED,
	S2C_ENTER_REJECTED,
	S2C_PLAYER_SPAWNED,
	S2C_WORLD_ENTITY_SPAWNED,

	C2S_SPAWN_WORLD_ENTITY,

	S2C_WORLD_ENTITY_SPAWN_RESULT,

	C2S_MOVE,
	C2S_USE_SKILL,
	C2S_RELEASE_SKILL,
	C2S_UPDATE_SKILL_AIM,
	C2S_USE_ESTHER_SKILL,
	C2S_REVIVE_PLAYER,

	C2S_DEBUG_KILL_SELF,
	C2S_CHANGE_CHARACTER_CLASS,

	S2C_CHARACTER_CLASS_CHANGE_RESULT,
	S2C_WORLD_SNAPSHOT,

	C2S_CHAT,
	S2C_CHAT,

	S2C_PLAYER_DESPAWNED,
	S2C_WORLD_ENTITY_DESPAWNED,

	S2C_WORLD_DESTRUCTION_FULL_SYNC,
	S2C_WORLD_DESTRUCTION_DELTA,

	S2C_ENCOUNTER_PROP_SYNC,

	C2S_VALTAN_TEST_REQUEST,
	S2C_VALTAN_TEST_RESULT,

	C2S_DEBUG_GIVE_ITEM,
	S2C_INVENTORY_SNAPSHOT,

	C2S_USE_ITEM,
	C2S_DESPAWN_ALL_WORLD_ENTITIES,
	C2S_CONFIRM_NPC_ENTRY,

	// 방이 전투 객체의 생성과 소멸을 소유한다. 패킷 번호는 기존 항목 뒤에 추가해 호환되는 번호를 보존한다.
	S2C_COMBAT_OBJECT_SPAWNED,
	S2C_COMBAT_OBJECT_DESPAWNED,

	// 즉시 요청 결과와 별도로 version이 붙은 완료·중단 lifecycle을 전달해 저작 도구가 실행을 추적한다.
	// 발탄 패턴 테스트 요청과 서버의 승인 결과를 구분한다.
	S2C_VALTAN_TEST_LIFECYCLE,

	// 새 데이터 적용 요청을 받으면 서버가 준비할 리비전을 알린다.
	// 클라이언트가 준비 결과를 회신하면 서버가 최종 적용 여부를 통지한다.
	C2S_DATA_REVISION_PREPARE_REQUEST,
	S2C_DATA_REVISION_PREPARE,
	C2S_DATA_REVISION_PREPARE_RESPONSE,
	S2C_DATA_REVISION_RESULT,

	// Debug 의사결정 추적 조회다. Release도 packet을 인식하고 REJECTED_RELEASE_BUILD로 답한다.
	C2S_VALTAN_DECISION_TRACE_QUERY,
	S2C_VALTAN_DECISION_TRACE_RESPONSE,

	// Boss Tool의 순서 있는 패턴 재생·정지·lifecycle 계약이다. packet 식별과 실행 허용 정책은 별도로 처리한다.
	C2S_DEBUG_VALTAN_PATTERN_FLOW_START,
	S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT,
	C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT,
	S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE,

	// 같은 CGameRoom의 NetEntityId로 초대·수락·거절한다. nickname을 방 밖 플레이어 조회 key로 쓰지 않는다.
	C2S_PARTY_INVITE,
	S2C_PARTY_INVITE_RECEIVED,
	C2S_PARTY_INVITE_RESPOND,
	S2C_PARTY_ROSTER,
	S2C_PARTY_TRANSFER_RESULT,

	// 발탄 클리어 또는 쿠크 마지막 관문 클리어 후 각 플레이어가 보내는 Bern 복귀 요청이다.
	// Bern 복귀 요청 sequence를 보내고 기존 S2C_ENTER_ACCEPTED·S2C_ENTER_REJECTED로 이동 결과를 받는다.
	C2S_RETURN_TO_BERN,

	// 룸 소유 combat object의 의미 있는 타격을 reliable 단발 event로 보낸다. 합칠 수 있는 위치 snapshot과 달리 순서 장벽이며 같은 tick의 despawn 뒤에도 전달될 수 있다.
	S2C_COMBAT_OBJECT_PRESENTATION_EVENT,

	// 쿠크 저작 진입도 Server 방 이동을 거친다. stage 이동은 PLAYER_SPAWN placement를 지정하며 Client world Transform을 전송하지 않는다.
	C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA,
	C2S_DEBUG_TELEPORT_TO_PLACEMENT,

	// Server가 시작을 확정한 world sequence instance를 방 전체에 reliable event로 전달한다. Client는 표현을 담당한다.
	S2C_WORLD_SEQUENCE_PLAY,

	// 파티 레이드 입장 전원 수락 투표. 입장을 propose -> prompt -> respond -> vote로
	// 통일한다(솔로는 1명 투표). Append-only이므로 이전 payload를 이 identity로 재해석하지 않는다.
	C2S_RAID_ENTRY_PROPOSE,
	S2C_RAID_ENTRY_PROMPT,
	C2S_RAID_ENTRY_RESPOND,
	S2C_RAID_ENTRY_VOTE,

	// 쿠크 패턴 재생 요청·결과·lifecycle이다. Release는 게시 패턴을 허용하고 draft·Mario test override는 typed 결과로 거부한다.
	C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST,
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT,
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE,

	C2S_DEBUG_TELEPORT_TO_POSITION,
	S2C_DEBUG_TELEPORT_TO_POSITION_RESULT,

	// F1의 광기 외형 전환 요청·결과다. Release에서도 packet은 인식하지만 실행은 typed 결과로 거부한다.
	C2S_DEBUG_SET_MADNESS_FORM,
	S2C_DEBUG_SET_MADNESS_FORM_RESULT,

	// Server가 trigger 안의 session에 제안을 보내고 이탈 시 거둔다. Client는 입력만 전달하며 위치·조건 재검증과 실행은 Server가 맡는다.
	S2C_INTERACT_PROMPT,
	C2S_INTERACT_TRIGGER,

	// Server 상호작용 mode의 slot 입력, HUD mode 변경 결과, Server 시계 기준 scene profile cue를 전달한다.
	C2S_INTERACTION_SLOT,
	C2S_DEBUG_SET_KOUKU_HUD_MODE,
	S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT,
	S2C_SCENE_PROFILE_APPLY,

	// Mario 점프 요청·결과와 좌우 이동·정지를 typed 명령으로 보낸다.
	// DEBUG가 포함된 packet 이름을 유지하지만 유효한 Mario 상태의 점프는 Release에서도 처리한다.
	C2S_DEBUG_MARIO_JUMP,
	S2C_DEBUG_MARIO_JUMP_RESULT,
	C2S_MARIO_MOVE,
	C2S_DEBUG_WORLD_PLAYBACK,
	S2C_DEBUG_WORLD_PLAYBACK_RESULT,
	S2C_KOUKUSAYDON_BUNDLE_STATE,

	// Debug 빙고 cell 채우기는 별도 결과 없이 world snapshot의 board 상태로 반영한다.
	//디버그용 빙고 - 빙고 채우기, 빙고 폭탄, 빙고 해머
	C2S_DEBUG_BINGO_FILL,
	// Debug 빙고 폭탄은 요청자 자신의 player에 표시하고 기존 snapshot으로 반영한다.
	C2S_DEBUG_BINGO_BOMB,
	// 디버그에서만 사용하는 명령으로 빙고 보드의 임의의 행 또는 열에서 망치를 시작한다.
	C2S_DEBUG_BINGO_HAMMER,
	// H키 탑승 전환의 요청·판정이다. 탑승 상태는 snapshot에 담고 결과는 요청이 처리되지 않은 이유를 전달한다.
	C2S_SET_VEHICLE_RIDING,
	S2C_SET_VEHICLE_RIDING_RESULT,
	C2S_MARIO_RETURN,
	S2C_MARIO_RETURN_RESULT,
	// 칭호 변경 요청·판정을 전달하며 장착된 칭호는 player snapshot으로 복제한다.
	C2S_SET_HONOR_TITLE,
	S2C_SET_HONOR_TITLE_RESULT,
	// 일반 스퀘어홀은 Server가 목적지를 검증하고 노래 action을 시작한다. 만료 시 재검증해 이동하며 중단되면 예약 이동을 취소한다. Colosseum에서는 노래 없이 Bern 전환을 예약한다.
	C2S_USE_SQUAREHOLE,
	// 관문 완료 뒤 리더·솔로가 다음 관문을 제안하고 멤버가 응답한다. Server가 완료 mask·투표·전환을 소유해 하나의 상태로 복제한다.
	C2S_GATE_PROGRESS_PROPOSE,
	C2S_GATE_PROGRESS_RESPOND,
	S2C_GATE_PROGRESS_STATE,
	C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST,
	S2C_KOUKUSAYDON_RAID_STATE,
	// 완료 관문 보스에 대한 플레이어별 기록 기여도를 레이드 보상 화면에 전달한다.
	S2C_RAID_MVP_RESULT,
	// 가방과 장비 slot 사이의 장착·해제 요청이다.
	C2S_SET_EQUIPMENT,
	// Debug wave 그룹의 살아 있는 몬스터를 제거하고 처음부터 재소환한다. Release에서는 무시하며 별도 결과 packet은 없다.
	C2S_DEBUG_RESUMMON_WAVE_MONSTERS,
	// Debug는 gauge·roster 순서를 건너뛰고 이름으로 Esther를 소환한다. Release에서는 무시하며 소환 상태는 world snapshot에 담는다.
	C2S_DEBUG_USE_ESTHER,
	C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK,
	C2S_DEBUG_KILL_GATE_BOSSES,
	S2C_DEBUG_KILL_GATE_BOSSES_RESULT,
	C2S_SET_COOLDOWN_MODE,
	S2C_SET_COOLDOWN_MODE_RESULT,
	C2S_ROOM_PING,
	S2C_ROOM_PING,
	S2C_GUIDE_PROMPT,
	S2C_GUIDE_STATE,
	// Server가 상점·재고·가격·가방을 확인해 장바구니 전체를 적용하거나 보존하고 inventory snapshot으로 답한다.
	C2S_BUY_ITEMS,
	C2S_BALANCE_QUERY,
	S2C_BALANCE_SNAPSHOT,
	C2S_BALANCE_PATCH,
	S2C_BALANCE_RESULT,
	// 베른에 들어간 직후 저장해 둔 캐릭터의 인벤토리·화폐·칭호를 한 번 복원하는 요청이다.
	// 수락한 복원 요청마다 전용 응답 패킷으로 처리 결과를 돌려준다.
	// 복원 성공 응답은 서버가 확정한 인벤토리 스냅샷 뒤에 신뢰성 전송 큐에 넣는다.
	C2S_RESTORE_CHARACTER,
	S2C_RESTORE_CHARACTER_RESULT,
	// 이미 배포한 콜로세움 패킷 번호 범위를 유지하고 수리·워터팡 조정 항목은 뒤에 추가한다.
	C2S_COLOSSEUM_QUEUE_JOIN = 113,
	C2S_COLOSSEUM_QUEUE_LEAVE = 114,
	S2C_COLOSSEUM_QUEUE_STATE = 115,
	S2C_COLOSSEUM_MATCH_FOUND = 116,
	C2S_REPAIR_EQUIPMENT = 117,
	C2S_MAHARAKA_AI_TUNING = 118,
	S2C_MAHARAKA_AI_TUNING = 119,
	C2S_COLOSSEUM_RECRUIT = 120,
	S2C_COLOSSEUM_MATCH_STATE = 121,
	C2S_GUIDE_CONTROL = 122,
	C2S_COLOSSEUM_LOAD_READY = 123,
	C2S_COLOSSEUM_RETURN = 124,
	C2S_UPGRADE_EQUIPMENT = 125,
	S2C_UPGRADE_EQUIPMENT_RESULT = 126,
	C2S_CAPTURE_CHARACTER = 127,
	S2C_CAPTURE_CHARACTER_RESULT = 128
};

// TCP 바이트 스트림에서 한 패킷의 끝을 찾기 위해 전체 길이(U32)와 타입(U16)을 먼저 읽는다.
inline constexpr size_t PACKET_HEADER_BYTES = 6;
// Header를 포함한 Frame 하나의 최대 크기는 64 KiB다.
inline constexpr uint32_t MAX_PACKET_BYTES = 64u * 1024u;
// Parser 누적 버퍼는 최대 Frame 4개 분량만 허용해 비정상 입력의 무제한 증가를 막는다.
inline constexpr size_t MAX_BUFFERED_PACKET_BYTES = static_cast<size_t>(MAX_PACKET_BYTES) * 4u;

// PACKET_TYPE 값이 알려진 목록에 있는지만 검사한다.
// payload 형식·허용 방향·현재 게임 상태에서의 실행 가능 여부는 메시지 reader와 수신 handler가 검사한다.
// 호출 · Build_Packet_Frame(PacketFrame.cpp), Read_Packet_Header(PacketFrame.cpp)
constexpr bool Is_Known_Packet_Type(PACKET_TYPE packetType)
{
	// 판단 1. 등록된 패킷 번호만 수신·송신의 메시지 종류로 인정한다. 정의되지 않은 번호는 기본 분기에서 거른다.
	switch (packetType)
	{
	case PACKET_TYPE::C2S_ENTER_WORLD:
	case PACKET_TYPE::S2C_ENTER_ACCEPTED:
	case PACKET_TYPE::S2C_ENTER_REJECTED:
	case PACKET_TYPE::S2C_PLAYER_SPAWNED:
	case PACKET_TYPE::S2C_WORLD_ENTITY_SPAWNED:
	case PACKET_TYPE::S2C_COMBAT_OBJECT_SPAWNED:
	case PACKET_TYPE::C2S_SPAWN_WORLD_ENTITY:
	case PACKET_TYPE::S2C_WORLD_ENTITY_SPAWN_RESULT:
	case PACKET_TYPE::C2S_MOVE:
	case PACKET_TYPE::C2S_USE_SKILL:
	case PACKET_TYPE::C2S_RELEASE_SKILL:
	case PACKET_TYPE::C2S_UPDATE_SKILL_AIM:
	case PACKET_TYPE::C2S_USE_ESTHER_SKILL:
	case PACKET_TYPE::C2S_REVIVE_PLAYER:
	case PACKET_TYPE::C2S_DEBUG_KILL_GATE_BOSSES:
	case PACKET_TYPE::S2C_DEBUG_KILL_GATE_BOSSES_RESULT:
	case PACKET_TYPE::C2S_SET_COOLDOWN_MODE:
	case PACKET_TYPE::S2C_SET_COOLDOWN_MODE_RESULT:
	case PACKET_TYPE::C2S_DEBUG_KILL_SELF:
	case PACKET_TYPE::C2S_CHANGE_CHARACTER_CLASS:
	case PACKET_TYPE::S2C_CHARACTER_CLASS_CHANGE_RESULT:
	case PACKET_TYPE::S2C_WORLD_SNAPSHOT:
	case PACKET_TYPE::C2S_ROOM_PING:
	case PACKET_TYPE::S2C_ROOM_PING:
	case PACKET_TYPE::C2S_CHAT:
	case PACKET_TYPE::S2C_GUIDE_PROMPT:
	case PACKET_TYPE::S2C_GUIDE_STATE:
	case PACKET_TYPE::S2C_CHAT:
	case PACKET_TYPE::S2C_PLAYER_DESPAWNED:
	case PACKET_TYPE::S2C_WORLD_ENTITY_DESPAWNED:
	case PACKET_TYPE::S2C_COMBAT_OBJECT_DESPAWNED:
	case PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE:
	case PACKET_TYPE::C2S_DATA_REVISION_PREPARE_REQUEST:
	case PACKET_TYPE::S2C_DATA_REVISION_PREPARE:
	case PACKET_TYPE::C2S_DATA_REVISION_PREPARE_RESPONSE:
	case PACKET_TYPE::S2C_DATA_REVISION_RESULT:
	case PACKET_TYPE::C2S_VALTAN_DECISION_TRACE_QUERY:
	case PACKET_TYPE::S2C_VALTAN_DECISION_TRACE_RESPONSE:
	case PACKET_TYPE::C2S_DEBUG_VALTAN_PATTERN_FLOW_START:
	case PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT:
	case PACKET_TYPE::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT:
	case PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE:
	case PACKET_TYPE::S2C_WORLD_DESTRUCTION_FULL_SYNC:
	case PACKET_TYPE::S2C_WORLD_DESTRUCTION_DELTA:
	case PACKET_TYPE::S2C_ENCOUNTER_PROP_SYNC:
	case PACKET_TYPE::C2S_VALTAN_TEST_REQUEST:
	case PACKET_TYPE::S2C_VALTAN_TEST_RESULT:
	case PACKET_TYPE::C2S_DEBUG_GIVE_ITEM:
	case PACKET_TYPE::S2C_INVENTORY_SNAPSHOT:
	case PACKET_TYPE::C2S_USE_ITEM:
	case PACKET_TYPE::C2S_DESPAWN_ALL_WORLD_ENTITIES:
	case PACKET_TYPE::C2S_CONFIRM_NPC_ENTRY:
	case PACKET_TYPE::C2S_RETURN_TO_BERN:
	case PACKET_TYPE::S2C_COMBAT_OBJECT_PRESENTATION_EVENT:
	case PACKET_TYPE::C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA:
	case PACKET_TYPE::C2S_DEBUG_TELEPORT_TO_PLACEMENT:
	case PACKET_TYPE::C2S_DEBUG_TELEPORT_TO_POSITION:
	case PACKET_TYPE::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT:
	case PACKET_TYPE::C2S_PARTY_INVITE:
	case PACKET_TYPE::S2C_PARTY_INVITE_RECEIVED:
	case PACKET_TYPE::C2S_PARTY_INVITE_RESPOND:
	case PACKET_TYPE::S2C_PARTY_ROSTER:
	case PACKET_TYPE::S2C_PARTY_TRANSFER_RESULT:
	case PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY:
	case PACKET_TYPE::C2S_RAID_ENTRY_PROPOSE:
	case PACKET_TYPE::S2C_RAID_ENTRY_PROMPT:
	case PACKET_TYPE::C2S_RAID_ENTRY_RESPOND:
	case PACKET_TYPE::S2C_RAID_ENTRY_VOTE:
	case PACKET_TYPE::C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK:
	case PACKET_TYPE::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST:
	case PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT:
	case PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE:
	case PACKET_TYPE::S2C_KOUKUSAYDON_BUNDLE_STATE:
	case PACKET_TYPE::C2S_DEBUG_SET_MADNESS_FORM:
	case PACKET_TYPE::S2C_DEBUG_SET_MADNESS_FORM_RESULT:
	case PACKET_TYPE::S2C_INTERACT_PROMPT:
	case PACKET_TYPE::C2S_INTERACT_TRIGGER:
	case PACKET_TYPE::C2S_DEBUG_WORLD_PLAYBACK:
	case PACKET_TYPE::S2C_DEBUG_WORLD_PLAYBACK_RESULT:
	case PACKET_TYPE::C2S_DEBUG_BINGO_FILL:
	case PACKET_TYPE::C2S_DEBUG_BINGO_BOMB:
	case PACKET_TYPE::C2S_DEBUG_BINGO_HAMMER:
	case PACKET_TYPE::C2S_INTERACTION_SLOT:
	case PACKET_TYPE::C2S_DEBUG_SET_KOUKU_HUD_MODE:
	case PACKET_TYPE::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT:
	case PACKET_TYPE::S2C_SCENE_PROFILE_APPLY:
	case PACKET_TYPE::C2S_DEBUG_MARIO_JUMP:
	case PACKET_TYPE::S2C_DEBUG_MARIO_JUMP_RESULT:
	case PACKET_TYPE::C2S_MARIO_MOVE:
	case PACKET_TYPE::C2S_SET_VEHICLE_RIDING:
	case PACKET_TYPE::S2C_SET_VEHICLE_RIDING_RESULT:
	case PACKET_TYPE::C2S_MARIO_RETURN:
	case PACKET_TYPE::S2C_MARIO_RETURN_RESULT:
	case PACKET_TYPE::C2S_SET_HONOR_TITLE:
	case PACKET_TYPE::S2C_SET_HONOR_TITLE_RESULT:
	case PACKET_TYPE::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST:
	case PACKET_TYPE::S2C_KOUKUSAYDON_RAID_STATE:
	case PACKET_TYPE::C2S_USE_SQUAREHOLE:
	case PACKET_TYPE::C2S_GATE_PROGRESS_PROPOSE:
	case PACKET_TYPE::C2S_GATE_PROGRESS_RESPOND:
	case PACKET_TYPE::S2C_GATE_PROGRESS_STATE:
	case PACKET_TYPE::S2C_RAID_MVP_RESULT:
	case PACKET_TYPE::C2S_SET_EQUIPMENT:
	case PACKET_TYPE::C2S_DEBUG_RESUMMON_WAVE_MONSTERS:
	case PACKET_TYPE::C2S_DEBUG_USE_ESTHER:
	case PACKET_TYPE::C2S_BUY_ITEMS:
	case PACKET_TYPE::C2S_RESTORE_CHARACTER:
	case PACKET_TYPE::S2C_RESTORE_CHARACTER_RESULT:
	case PACKET_TYPE::C2S_UPGRADE_EQUIPMENT:
	case PACKET_TYPE::S2C_UPGRADE_EQUIPMENT_RESULT:
	case PACKET_TYPE::C2S_CAPTURE_CHARACTER:
	case PACKET_TYPE::S2C_CAPTURE_CHARACTER_RESULT:
	case PACKET_TYPE::C2S_MAHARAKA_AI_TUNING:
	case PACKET_TYPE::S2C_MAHARAKA_AI_TUNING:
	case PACKET_TYPE::C2S_REPAIR_EQUIPMENT:
	case PACKET_TYPE::C2S_BALANCE_QUERY:
	case PACKET_TYPE::S2C_BALANCE_SNAPSHOT:
	case PACKET_TYPE::C2S_BALANCE_PATCH:
	case PACKET_TYPE::S2C_BALANCE_RESULT:
	case PACKET_TYPE::C2S_COLOSSEUM_QUEUE_JOIN:
	case PACKET_TYPE::C2S_COLOSSEUM_QUEUE_LEAVE:
	case PACKET_TYPE::S2C_COLOSSEUM_QUEUE_STATE:
	case PACKET_TYPE::S2C_COLOSSEUM_MATCH_FOUND:
	case PACKET_TYPE::C2S_GUIDE_CONTROL:
	case PACKET_TYPE::C2S_COLOSSEUM_RECRUIT:
	case PACKET_TYPE::C2S_COLOSSEUM_LOAD_READY:
	case PACKET_TYPE::C2S_COLOSSEUM_RETURN:
	case PACKET_TYPE::S2C_COLOSSEUM_MATCH_STATE:
		return true;
	default:
		return false;
	}
}

// 닉네임 길이는 UTF-8로 인코딩한 바이트 수로 제한한다.
inline constexpr size_t MAX_NICKNAME_BYTES = 32;

// 생성 voice type은 class별 1~8이다. wire에는 0을 허용하지 않는다.
inline constexpr uint8_t MIN_VOICE_TYPE = 1;
inline constexpr uint8_t MAX_VOICE_TYPE = 8;

// 파티 초대와 명단 전송의 인원 상한이다. 아래 발탄 레이드 인원 상한과 별개다.
inline constexpr size_t MAX_PARTY_MEMBERS = 4;

inline constexpr size_t MAX_VALTAN_RAID_PLAYERS = 8;

// 채팅 wire 본문의 최대 byte 수다. Client의 256-byte 입력 buffer에는 문자열 종료 공간도 필요하다.
inline constexpr size_t MAX_CHAT_TEXT_BYTES = 256;
// 저작 world sequence의 stable instance ID와 같은 byte 상한이다.
inline constexpr size_t MAX_SEQUENCE_INSTANCE_ID_BYTES = 128;
NS_END
