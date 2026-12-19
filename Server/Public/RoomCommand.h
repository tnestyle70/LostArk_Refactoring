#pragma once

#include "Server_Defines.h"

// 큐 명령의 발신 연결을 SESSION_ID와 INVALID_SESSION_ID로 식별한다.
#include "ServerIds.h"
// 월드 전환 때 플레이어 재화 상태를 값으로 담는 SERVER_PURSE 정의가 필요하다.
#include "ServerPlayer.h"
// 검증된 C2S 메시지와 인벤토리 snapshot을 명령 안에 값으로 보관한다.
#include "Network/PacketMessages.h"

// 월드 전환 인벤토리 snapshot 목록을 명령 자체가 소유한다.

NS_BEGIN(LostArk::Server)

// 여기서는 shared_ptr 멤버 선언에 필요한 타입만 전방 선언한다. 실제 세션 등록은 GameRoom이 수행한다.
class CClientSession;
// Room은 같은 World 상태와 Tick을 공유하고 서로의 Event를 Broadcast 받는 세션 집합이다.
// 현재 구현은 여러 공유 월드, 세션별 Character Select arena, 독립 Colosseum 경기 룸을 사용한다.
// 세션의 바인딩에서 목적 룸을 고른다. 이 enum은 wire 패킷 번호와 별개인 서버 내부의 명령 종류다.
// 표의 열에는 서버 내부 종류, Shared 패킷·메시지 이름, 룸 handler, 잘못된 payload의 기존 종료 정책을 적는다.
// 이 목록은 선언과 형식이 확인된 함수 포인터 표를 만드는 데만 쓰며 실제 분기 코드는 아래 처리기에 있다.
#define LOSTARK_FOR_EACH_ROOM_PACKET(APPLY)                                                                            \
	APPLY(MOVE, C2S_MOVE, Handle_Move, NAMED)                                                                          \
	APPLY(USE_SKILL, C2S_USE_SKILL, Handle_UseSkill, NAMED)                                                            \
	APPLY(RELEASE_SKILL, C2S_RELEASE_SKILL, Handle_ReleaseSkill, NAMED)                                                \
	APPLY(UPDATE_SKILL_AIM, C2S_UPDATE_SKILL_AIM, Handle_UpdateSkillAim, NAMED)                                        \
	APPLY(USE_ESTHER_SKILL, C2S_USE_ESTHER_SKILL, Handle_UseEstherSkill, NAMED)                                        \
	APPLY(USE_SQUAREHOLE, C2S_USE_SQUAREHOLE, Handle_UseSquareHole, NAMED)                                             \
	APPLY(REVIVE_PLAYER, C2S_REVIVE_PLAYER, Handle_RevivePlayer, NAMED)                                                \
	APPLY(DEBUG_KILL_SELF, C2S_DEBUG_KILL_SELF, Handle_DebugKillSelf, NAMED)                                           \
	APPLY(DEBUG_KILL_GATE_BOSSES, C2S_DEBUG_KILL_GATE_BOSSES, Handle_DebugKillGateBosses, NAMED)                       \
	APPLY(SET_COOLDOWN_MODE, C2S_SET_COOLDOWN_MODE, Handle_SetCooldownMode, NAMED)                                     \
	APPLY(DEBUG_ENTER_KOUKUSAYDON_ARENA, C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA, Handle_DebugEnterKoukuSaydonArena, NAMED)  \
	APPLY(DEBUG_TELEPORT_TO_PLACEMENT, C2S_DEBUG_TELEPORT_TO_PLACEMENT, Handle_DebugTeleportToPlacement, NAMED)        \
	APPLY(DEBUG_TELEPORT_TO_POSITION, C2S_DEBUG_TELEPORT_TO_POSITION, Handle_DebugTeleportToPosition, NAMED)           \
	APPLY(DEBUG_MARIO_JUMP, C2S_DEBUG_MARIO_JUMP, Handle_DebugMarioJump, NAMED)                                        \
	APPLY(MARIO_MOVE, C2S_MARIO_MOVE, Handle_MarioMove, NAMED)                                                         \
	APPLY(MARIO_RETURN, C2S_MARIO_RETURN, Handle_MarioReturn, NAMED)                                                   \
	APPLY(DEBUG_SET_MADNESS_FORM, C2S_DEBUG_SET_MADNESS_FORM, Handle_DebugSetMadnessForm, NAMED)                       \
	APPLY(SET_VEHICLE_RIDING, C2S_SET_VEHICLE_RIDING, Handle_SetVehicleRiding, NAMED)                                  \
	APPLY(SET_HONOR_TITLE, C2S_SET_HONOR_TITLE, Handle_SetHonorTitle, NAMED)                                           \
	APPLY(DEBUG_BINGO_FILL, C2S_DEBUG_BINGO_FILL, Handle_DebugBingoFill, NAMED)                                        \
	APPLY(DEBUG_BINGO_BOMB, C2S_DEBUG_BINGO_BOMB, Handle_DebugBingoBomb, NAMED)                                        \
	APPLY(DEBUG_BINGO_HAMMER, C2S_DEBUG_BINGO_HAMMER, Handle_DebugBingoHammer, NAMED)                                  \
	APPLY(DEBUG_RESUMMON_WAVE_MONSTERS, C2S_DEBUG_RESUMMON_WAVE_MONSTERS, Handle_DebugResummonWaveMonsters, NAMED)     \
	APPLY(DEBUG_USE_ESTHER, C2S_DEBUG_USE_ESTHER, Handle_DebugUseEsther, NAMED)                                        \
	APPLY(INTERACTION_SLOT, C2S_INTERACTION_SLOT, Handle_InteractionSlot, NAMED)                                       \
	APPLY(DEBUG_SET_KOUKU_HUD_MODE, C2S_DEBUG_SET_KOUKU_HUD_MODE, Handle_DebugSetKoukuHudMode, NAMED)                  \
	APPLY(CHANGE_CHARACTER_CLASS, C2S_CHANGE_CHARACTER_CLASS, Handle_ChangeCharacterClass, NAMED)                      \
	APPLY(SPAWN_WORLD_ENTITY, C2S_SPAWN_WORLD_ENTITY, Handle_SpawnWorldEntity, NAMED)                                  \
	APPLY(VALTAN_TEST, C2S_VALTAN_TEST_REQUEST, Handle_ValtanTest, NAMED)                                              \
	APPLY(VALTAN_PATTERN_FLOW_START, C2S_DEBUG_VALTAN_PATTERN_FLOW_START, Handle_ValtanPatternFlowStart, NAMED)        \
	APPLY(                                                                                                             \
		VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT,                                                                        \
		C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT,                                                              \
		Handle_ValtanPatternFlowStopAfterCurrent,                                                                      \
		NAMED)                                                                                                         \
	APPLY(KOUKUSAYDON_PATTERN_TEST, C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST, Handle_KoukuSaydonPatternTest, NAMED)  \
	APPLY(KOUKUSAYDON_DRAFT_CHUNK, C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK, Handle_KoukuSaydonDraftChunk, NAMED)             \
	APPLY(KOUKUSAYDON_RAID, C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST, Handle_KoukuRaidRequest, NAMED)                        \
	APPLY(DEBUG_GIVE_ITEM, C2S_DEBUG_GIVE_ITEM, Handle_DebugGiveItem, NAMED)                                           \
	APPLY(USE_ITEM, C2S_USE_ITEM, Handle_UseItem, NAMED)                                                               \
	APPLY(SET_EQUIPMENT, C2S_SET_EQUIPMENT, Handle_SetEquipment, NAMED)                                                \
	APPLY(BUY_ITEMS, C2S_BUY_ITEMS, Handle_BuyItems, NAMED)                                                            \
	APPLY(RESTORE_CHARACTER, C2S_RESTORE_CHARACTER, Handle_RestoreCharacter, NAMED)                                    \
	APPLY(UPGRADE_EQUIPMENT, C2S_UPGRADE_EQUIPMENT, Handle_UpgradeEquipment, NAMED)                                    \
	APPLY(CAPTURE_CHARACTER, C2S_CAPTURE_CHARACTER, Handle_CaptureCharacter, NAMED)                                    \
	APPLY(REPAIR_EQUIPMENT, C2S_REPAIR_EQUIPMENT, Handle_RepairEquipment, NAMED)                                       \
	APPLY(DESPAWN_ALL_WORLD_ENTITIES, C2S_DESPAWN_ALL_WORLD_ENTITIES, Handle_DespawnAllWorldEntities, NAMED)           \
	APPLY(CONFIRM_NPC_ENTRY, C2S_CONFIRM_NPC_ENTRY, Handle_ConfirmNpcEntry, NAMED)                                     \
	APPLY(INTERACT_TRIGGER, C2S_INTERACT_TRIGGER, Handle_InteractTrigger, NAMED)                                       \
	APPLY(DEBUG_WORLD_PLAYBACK, C2S_DEBUG_WORLD_PLAYBACK, Handle_DebugWorldPlayback, NAMED)                            \
	APPLY(MAHARAKA_AI_TUNING, C2S_MAHARAKA_AI_TUNING, Handle_MaharakaAITuning, NAMED)                                  \
	APPLY(RETURN_TO_BERN, C2S_RETURN_TO_BERN, Handle_ReturnToBern, NAMED)                                              \
	APPLY(GUIDE_CONTROL, C2S_GUIDE_CONTROL, Handle_GuideControl, NAMED)                                                \
	APPLY(PARTY_INVITE, C2S_PARTY_INVITE, Handle_PartyInvite, SESSION_CLOSE)                                           \
	APPLY(PARTY_INVITE_RESPOND, C2S_PARTY_INVITE_RESPOND, Handle_PartyInviteRespond, SESSION_CLOSE)                    \
	APPLY(RAID_ENTRY_PROPOSE, C2S_RAID_ENTRY_PROPOSE, Handle_RaidEntryPropose, SESSION_CLOSE)                          \
	APPLY(RAID_ENTRY_RESPOND, C2S_RAID_ENTRY_RESPOND, Handle_RaidEntryRespond, SESSION_CLOSE)                          \
	APPLY(COLOSSEUM_QUEUE_JOIN, C2S_COLOSSEUM_QUEUE_JOIN, Handle_ColosseumQueueJoin, NAMED)                            \
	APPLY(COLOSSEUM_QUEUE_LEAVE, C2S_COLOSSEUM_QUEUE_LEAVE, Handle_ColosseumQueueLeave, NAMED)                         \
	APPLY(COLOSSEUM_RECRUIT, C2S_COLOSSEUM_RECRUIT, Handle_ColosseumRecruit, NAMED)                                    \
	APPLY(COLOSSEUM_LOAD_READY, C2S_COLOSSEUM_LOAD_READY, Handle_ColosseumLoadReady, NAMED)                            \
	APPLY(COLOSSEUM_RETURN, C2S_COLOSSEUM_RETURN, Handle_ColosseumReturn, NAMED)                                       \
	APPLY(GATE_PROGRESS_PROPOSE, C2S_GATE_PROGRESS_PROPOSE, Handle_GateProgressPropose, SESSION_CLOSE)                 \
	APPLY(GATE_PROGRESS_RESPOND, C2S_GATE_PROGRESS_RESPOND, Handle_GateProgressRespond, SESSION_CLOSE)                 \
	APPLY(CHAT, C2S_CHAT, Handle_Chat, SESSION_CLOSE)                                                                  \
	APPLY(ROOM_PING, C2S_ROOM_PING, Handle_RoomPing, SESSION_CLOSE)

enum class ROOM_COMMAND_TYPE
{
	REGISTER_SESSION,
	ENTER_WORLD,
#define LOSTARK_ROOM_KIND(Kind, Message, Handler, Error) Kind,
	LOSTARK_FOR_EACH_ROOM_PACKET(LOSTARK_ROOM_KIND)
#undef LOSTARK_ROOM_KIND
	LEAVE
};

// 서버 내부에서만 사용하는 등록·입장·퇴장 자료다. 세션 등록은 처리될 때까지 연결을 살려 둔다.
// 사용처 · CGameRoom::Drain_TickCommands(GameRoom.cpp), CGameRoom::Enqueue_Detailed(GameRoom.cpp)
struct ROOM_REGISTER_SESSION
{
	shared_ptr<CClientSession> pSession;
};

// 사용처 · CGameRoom::Drain_TickCommands(GameRoom.cpp)
struct ROOM_ENTER_WORLD
{
	Shared::C2S_ENTER_WORLD Message;
	// SERVER_WORLD_TRANSFER_REQUEST::strSpawnPlacementOverrideId를 옮기는 서버 내부 값이다.
	// CRoom_Manager::Transfer_SessionWorld에서 만든 입장 명령만 설정한다. wire 입장 메시지에는 넣지 않는다.
	string strSpawnPlacementOverrideId;
	// 서버가 확인한 레이드 복귀 NPC placement ID를 Join까지 운반한다. 문자열을 명령 자체가 소유한다.
	string strRaidReturnNpcPlacementId;
	// 권위 있는 서버 월드 전환만 출발 월드를 설정한다. 클라이언트 입장 패킷에서는 채우지 않는다.
	LostArk::Shared::WORLD_ID eEntrySourceWorldId = LostArk::Shared::WORLD_ID::BERN;
	// SERVER_WORLD_TRANSFER_REQUEST의 서버 내부 운반 상태다. wire 메시지 필드가 아니다.
	// 명시적인 carry flag가 있어야 비어 있는 가방·재화도 전환한 실제 상태로 복원할 수 있다.
	bool bHasCarriedCharacterState = false;
	vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT> CarriedInventory;
	// 인벤토리와 함께 출발 월드의 재화 상태를 값으로 운반한다.
	SERVER_PURSE CarriedPurse;
	// ENTER_WORLD가 출발 월드의 장착 칭호를 복원할 때 사용한다. 전환 요청의 iHonorTitleId에서 오며
	// Lobby의 새 입장처럼 운반 상태가 없으면 INVALID_HONOR_TITLE_ID다.
	LostArk::Shared::HONOR_TITLE_ID iCarriedHonorTitleId = LostArk::Shared::INVALID_HONOR_TITLE_ID;
};

// 사용처 · CGameRoom::Drain_TickCommands(GameRoom.cpp), CServerApp::On_SessionClosed(ServerPacketRouter.cpp)
struct ROOM_LEAVE
{
	Shared::PLAYER_DESPAWN_REASON eReason = Shared::PLAYER_DESPAWN_REASON::DISCONNECTED;
};

// enum과 variant 모두 같은 순서의 목록을 사용하므로 활성 값이 곧 명령 종류다.
using ROOM_COMMAND_PAYLOAD = variant<
	ROOM_REGISTER_SESSION,
	ROOM_ENTER_WORLD,
#define LOSTARK_ROOM_PAYLOAD(Kind, Message, Handler, Error) Shared::Message,
	LOSTARK_FOR_EACH_ROOM_PACKET(LOSTARK_ROOM_PAYLOAD)
#undef LOSTARK_ROOM_PAYLOAD
		ROOM_LEAVE>;
static_assert(std::variant_size_v<ROOM_COMMAND_PAYLOAD> == static_cast<size_t>(ROOM_COMMAND_TYPE::LEAVE) + 1u);
static_assert(std::is_nothrow_move_constructible_v<ROOM_COMMAND_PAYLOAD>);

// 수신 콜백·월드 전환은 값 하나를 큐에 넘기고 룸 worker는 그 값에서 명령 종류를 얻는다.
// 기본값은 빈 등록 요청이다. Enqueue_Detailed가 발신 연결과 등록 세션을 검사한다.
// 세션 수신 경로가 만든 명령을 룸 worker까지 운반한다. 세션 ID는 연결에서 얻고 메시지 값은 큐가 꺼낼 때까지 명령이 소유한다.
// 주요 사용처 · CGameRoom::Drain_TickCommands(GameRoom.cpp), CGameRoom::Enqueue(GameRoom.cpp)
struct ROOM_COMMAND
{
	// 주요 호출 · CGameRoom::Drain_TickCommands(GameRoom.cpp), CGameRoom::Enqueue_Detailed(GameRoom.cpp)
	ROOM_COMMAND_TYPE Get_Type() const noexcept
	{
		return static_cast<ROOM_COMMAND_TYPE>(m_Payload.index());
	}
	SESSION_ID iSessionId = INVALID_SESSION_ID;

	// 새 값을 먼저 준비한 뒤 예외 없는 이동으로 교체해 종류와 내용이 어긋나지 않게 한다.
	// 호출 · Decode_RoomMessage(ServerPacketRouter.cpp)
	template <typename Message> Message& Set_Message(Message message) noexcept
	{
		return m_Payload.emplace<Message>(std::move(message));
	}

	// ServerPacketRouter.cpp의 Apply_RoomMessage가 등록표의 Message 타입으로 꺼내 handler에 넘긴다. 반환 참조는 이 명령이 payload를 보유하는 동안 유효하다.
	template <typename Message> const Message& Get_Message() const
	{
		return std::get<Message>(m_Payload);
	}

private:
	ROOM_COMMAND_PAYLOAD m_Payload;

public:
	// 수신 경로가 세션과 명령 종류·payload를 나중에 채울 수 있는 초기 명령을 만든다.
	ROOM_COMMAND() = default;
	// 큐에 넣을 세션 ID와 구체적인 메시지를 받아 값의 소유권을 명령으로 옮긴다.
	template <typename Message>
	ROOM_COMMAND(SESSION_ID sessionId, Message message)
		: iSessionId(sessionId), m_Payload(std::in_place_type<Message>, std::move(message))
	{
	}
};

// 일반 패킷 수신과 룸 실행이 같은 행을 참조한다. 등록·입장·퇴장은 각자의 수명 절차에서 처리한다.
// 사용처 · CGameRoom::Drain_TickCommands(GameRoom.cpp), CServerApp::On_SessionFrame(ServerPacketRouter.cpp)
struct ROOM_PACKET_ROUTE
{
	Shared::PACKET_TYPE ePacketType;
	// 빈 포인터인 기존 경로는 패킷명 진단을 붙이지 않고 해당 세션만 닫는다.
	const char* pMalformedPacketName;
	bool (*Decode)(Shared::CPacketReader&, ROOM_COMMAND&);
	void (*Apply)(class CGameRoom&, const ROOM_COMMAND&);

	static const ROOM_PACKET_ROUTE* Find_Packet(Shared::PACKET_TYPE type);
	static const ROOM_PACKET_ROUTE& Get_Command(ROOM_COMMAND_TYPE type);

private:
	struct TABLE;
	static const TABLE& Get_Table();
};

// ServerApp의 수신 경로는 용량 초과·실패 룸·봉인·정리 대기를 구분해 연결 정책과 진단에 사용한다.
// best-effort 유실과 중복 LEAVE 합침도 허용 결과이므로 bool 성공이 새 명령 보관을 뜻하지는 않는다.
enum class ROOM_COMMAND_ENQUEUE_RESULT : uint8_t
{
	ACCEPTED,
	DROPPED_BEST_EFFORT,
	DEDUPLICATED_CLEANUP,
	REJECTED_INVALID_COMMAND,
	REJECTED_ROOM_NOT_READY,
	REJECTED_ROOM_SEALED,
	REJECTED_PENDING_CLEANUP,
	REJECTED_RELIABLE_CAPACITY,
	REJECTED_BINDING_MISSING
};

// Enqueue와 ServerApp이 연결을 계속 처리할 수 있는 세 결과를 묶는다. 명령 실행 완료 여부는 판정하지 않는다.
// 주요 호출 · CGameRoom::Enqueue(GameRoom.cpp), CServerApp::On_SessionClosed(ServerPacketRouter.cpp)
constexpr bool Is_AcceptedRoomCommandEnqueueResult(const ROOM_COMMAND_ENQUEUE_RESULT result) noexcept
{
	return ROOM_COMMAND_ENQUEUE_RESULT::ACCEPTED == result ||
		   ROOM_COMMAND_ENQUEUE_RESULT::DROPPED_BEST_EFFORT == result ||
		   ROOM_COMMAND_ENQUEUE_RESULT::DEDUPLICATED_CLEANUP == result;
}
NS_END
