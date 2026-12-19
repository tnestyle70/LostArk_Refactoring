#include "PacketMessageFields.h"

NS_BEGIN(LostArk::Shared)

// 도구 명령과 서버의 처리 결과
// PacketMessages.h에서 선언한 순서대로 송신과 수신을 한 쌍씩 확인한다.
using namespace PacketFields;

NS_BEGIN(PacketFields)

// 워터팡 AI 설정의 요청·응답 writer가 같은 필드 순서와 수치 너비로 설정을 기록하게 한다.
void Write_MaharakaTuning(CPacketWriter& w, const MAHARAKA_AI_TUNING& t)
{
	w.Write_U32(t.iRevision);
	w.Write_U32(t.iBotCount);
	w.Write_U32(t.iDecisionTicks);
	w.Write_U32(t.iMoveRetargetTicks);
	w.Write_U32(t.iSkillIntervalTicks);
	w.Write_F32(t.fTargetRangeM);
	w.Write_F32(t.fMoveProbability);
	w.Write_F32(t.fAggression);
	w.Write_F32(t.fKnockbackRangeM);
	w.Write_U32(t.iKnockbackMs);
}

// 워터팡 AI 설정의 요청·응답 reader가 같은 순서로 필드를 읽어 설정값을 구성한다.
bool Read_MaharakaTuning(CPacketReader& r, MAHARAKA_AI_TUNING& t)
{
	return r.Read_U32(t.iRevision) && r.Read_U32(t.iBotCount) && r.Read_U32(t.iDecisionTicks) &&
		   r.Read_U32(t.iMoveRetargetTicks) && r.Read_U32(t.iSkillIntervalTicks) && r.Read_F32(t.fTargetRangeM) &&
		   r.Read_F32(t.fMoveProbability) && r.Read_F32(t.fAggression) && r.Read_F32(t.fKnockbackRangeM) &&
		   r.Read_U32(t.iKnockbackMs);
}

NS_END

// 호출 · CNetworkManager::Send_SpawnWorldEntity(NetworkManager_DevTool.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_SPAWN_WORLD_ENTITY& message)
{
	return Is_Valid_StableId(message.strPlacementId, false) &&
		   writer.Write_String(message.strPlacementId, MAX_STABLE_NETWORK_ID_BYTES);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_SPAWN_WORLD_ENTITY 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_SpawnWorldEntity가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_SPAWN_WORLD_ENTITY& message)
{
	string placementId;

	// 판단 1. 필수 배치 ID가 비었거나 안정 ID 형식을 벗어나면 생성 대상이 없으므로 명령을 넘기지 않는다.
	if (!reader.Read_String(placementId, MAX_STABLE_NETWORK_ID_BYTES) || !Is_Valid_StableId(placementId, false))
	{
		return false;
	}

	C2S_SPAWN_WORLD_ENTITY decoded{};
	decoded.strPlacementId = move(placementId);
	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Send_WorldEntitySpawnResult(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_WORLD_ENTITY_SPAWN_RESULT& message)
{
	const uint8_t rawResult = static_cast<uint8_t>(message.eResult);
	const bool hasEntity = WORLD_ENTITY_SPAWN_RESULT::SPAWNED == message.eResult ||
						   WORLD_ENTITY_SPAWN_RESULT::ALREADY_EXISTS == message.eResult;

	// 판단 1. 엔티티 생성 응답에는 배치 ID와 생성 결과에 맞는 엔티티 식별 정보가 필요하다.
	if (!Is_Valid_StableId(message.strPlacementId, false) ||
		rawResult >= static_cast<uint8_t>(WORLD_ENTITY_SPAWN_RESULT::END) ||
		(hasEntity && INVALID_NET_ENTITY_ID == message.iNetEntityId) ||
		(!hasEntity && INVALID_NET_ENTITY_ID != message.iNetEntityId))
	{
		return false;
	}

	if (!writer.Write_String(message.strPlacementId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(rawResult);
	writer.Write_U32(message.iNetEntityId);

	return true;
}

// 호출 · CNetworkManager::Handle_WorldEntitySpawnResult(NetworkManager_DevTool.cpp)
bool Read_Message(CPacketReader& reader, S2C_WORLD_ENTITY_SPAWN_RESULT& message)
{
	S2C_WORLD_ENTITY_SPAWN_RESULT decoded{};
	uint8_t rawResult = 0;

	if (!reader.Read_String(decoded.strPlacementId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U8(rawResult) ||
		!reader.Read_U32(decoded.iNetEntityId))
	{
		return false;
	}

	decoded.eResult = static_cast<WORLD_ENTITY_SPAWN_RESULT>(rawResult);

	const bool hasEntity = WORLD_ENTITY_SPAWN_RESULT::SPAWNED == decoded.eResult ||
						   WORLD_ENTITY_SPAWN_RESULT::ALREADY_EXISTS == decoded.eResult;

	// 판단 1. 배치 ID·결과·엔티티 유무가 함께 맞아야 요청한 배치의 생성 결과로 받아들인다.
	if (!Is_Valid_StableId(decoded.strPlacementId, false) ||
		rawResult >= static_cast<uint8_t>(WORLD_ENTITY_SPAWN_RESULT::END) ||
		(hasEntity && INVALID_NET_ENTITY_ID == decoded.iNetEntityId) ||
		(!hasEntity && INVALID_NET_ENTITY_ID != decoded.iNetEntityId))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_SetCooldownMode(NetworkManager_DevTool.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_SET_COOLDOWN_MODE& message)
{
	// 판단 1. 재사용 대기 모드는 요청 순번과 대상 월드, 알려진 모드 중 하나로 정한다.
	if (!message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) || message.eMode >= COOLDOWN_MODE::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eMode));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_SET_COOLDOWN_MODE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_SetCooldownMode가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_SET_COOLDOWN_MODE& message)
{
	C2S_SET_COOLDOWN_MODE staged;
	uint16_t world{};
	uint8_t mode{};

	if (!reader.Read_U32(staged.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(mode))
	{
		return false;
	}

	staged.eWorldId = static_cast<WORLD_ID>(world);
	staged.eMode = static_cast<COOLDOWN_MODE>(mode);
	CPacketWriter validation;

	// 판단 1. 수신 값도 송신과 같은 검사를 거쳐 없는 모드를 실행 설정으로 넘기지 않는다.
	if (!Write_Message(validation, staged))
	{
		return false;
	}

	message = staged;

	return true;
}

// 호출 · CGameRoom::Handle_SetCooldownMode(GameRoom_PlayerCommands.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_SET_COOLDOWN_MODE_RESULT& message)
{
	// 판단 1. 대기 모드 변경 결과를 원래 요청과 연결할 수 있어야 하고 결과와 모드를 모두 알아야 한다.
	if (!message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) || message.eMode >= COOLDOWN_MODE::END ||
		message.eResult >= SET_COOLDOWN_MODE_RESULT::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eMode));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));

	return true;
}

// 호출 · CNetworkManager::Handle_SetCooldownModeResult(NetworkManager_DevTool.cpp)
bool Read_Message(CPacketReader& reader, S2C_SET_COOLDOWN_MODE_RESULT& message)
{
	S2C_SET_COOLDOWN_MODE_RESULT staged;
	uint16_t world{};
	uint8_t mode{}, result{};

	if (!reader.Read_U32(staged.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(mode) ||
		!reader.Read_U8(result))
	{
		return false;
	}

	staged.eWorldId = static_cast<WORLD_ID>(world);
	staged.eMode = static_cast<COOLDOWN_MODE>(mode);
	staged.eResult = static_cast<SET_COOLDOWN_MODE_RESULT>(result);
	CPacketWriter validation;

	// 판단 1. 모드와 변경 결과를 함께 재검증해 적용 여부가 해석되는 응답만 전달한다.
	if (!Write_Message(validation, staged))
	{
		return false;
	}

	message = staged;

	return true;
}

// 호출 · CNetworkManager::Send_DebugUseEsther(NetworkManager_DevTool.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_USE_ESTHER& message)
{
	// 판단 1. 에스더와 시전 방향을 식별해야 한다. 등록되지 않은 에스더나 유한하지 않은 조준 값은 거절한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) || !Is_Valid_EstherId(message.eEsther) ||
		!isfinite(message.fAimX) || !isfinite(message.fAimZ))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eEsther));
	writer.Write_F32(message.fAimX);
	writer.Write_F32(message.fAimZ);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_USE_ESTHER 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugUseEsther가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_USE_ESTHER& message)
{
	C2S_DEBUG_USE_ESTHER decoded{};
	uint16_t rawWorldId = 0u;
	uint8_t rawEsther = 0u;

	// 판단 1. 에스더 선택과 조준 수치가 유효한 월드 요청으로 복원될 때만 디버그 시전을 허용한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence || !reader.Read_U16(rawWorldId) ||
		!Is_Known_World_Id(static_cast<WORLD_ID>(rawWorldId)) || !reader.Read_U8(rawEsther) ||
		!Is_Valid_EstherId(static_cast<ESTHER_ID>(rawEsther)) || !reader.Read_F32(decoded.fAimX) ||
		!reader.Read_F32(decoded.fAimZ) || !isfinite(decoded.fAimX) || !isfinite(decoded.fAimZ))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(rawWorldId);
	decoded.eEsther = static_cast<ESTHER_ID>(rawEsther);
	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugKillSelf(NetworkManager_DevTool.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_KILL_SELF& message)
{
	// 판단 1. 자기 캐릭터 처치 명령은 입력 순번으로 구별하므로 미지정 순번을 보내지 않는다.
	if (0u == message.iClientSequence)
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_KILL_SELF 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugKillSelf가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_KILL_SELF& message)
{
	C2S_DEBUG_KILL_SELF decoded{};

	// 판단 1. 0번 또는 잘린 입력을 새 처치 명령으로 받아들이지 않는다.
	if (!reader.Read_U32(decoded.iClientSequence) || 0u == decoded.iClientSequence)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugTeleportToPlacement(NetworkManager_DevTool.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_TELEPORT_TO_PLACEMENT& message)
{
	// 판단 1. 배치로 순간이동할 때는 좌표 대신 월드 배치의 안정 ID를 보낸다. 빈 ID는 허용하지 않는다.
	if (0u == message.iRequestSequence || !Is_Valid_StableId(message.strPlacementId, false))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	return writer.Write_String(message.strPlacementId, MAX_STABLE_NETWORK_ID_BYTES);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_TELEPORT_TO_PLACEMENT 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugTeleportToPlacement가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_TELEPORT_TO_PLACEMENT& message)
{
	C2S_DEBUG_TELEPORT_TO_PLACEMENT decoded{};

	// 판단 1. 정해진 길이 안의 유효한 배치 ID를 읽어야 이동 목적지를 조회할 수 있다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence ||
		!reader.Read_String(decoded.strPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!Is_Valid_StableId(decoded.strPlacementId, false))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_DebugTeleportToPosition(NetworkManager_DevTool.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_TELEPORT_TO_POSITION& message)
{
	// 판단 1. 좌표 순간이동은 대상 월드에서 세 축을 모두 유한한 값으로 표현할 수 있어야 한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) || !isfinite(message.fPositionX) ||
		!isfinite(message.fPositionY) || !isfinite(message.fPositionZ))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_F32(message.fPositionX);
	writer.Write_F32(message.fPositionY);
	writer.Write_F32(message.fPositionZ);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_TELEPORT_TO_POSITION 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugTeleportToPosition가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_TELEPORT_TO_POSITION& message)
{
	C2S_DEBUG_TELEPORT_TO_POSITION decoded{};
	uint16_t world = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_F32(decoded.fPositionX) ||
		!reader.Read_F32(decoded.fPositionY) || !reader.Read_F32(decoded.fPositionZ))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);

	// 판단 1. 읽어낸 월드와 위치를 다시 검사해 숫자가 아닌 좌표를 방의 배치 계산에 넘기지 않는다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) || !isfinite(decoded.fPositionX) ||
		!isfinite(decoded.fPositionY) || !isfinite(decoded.fPositionZ))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Handle_DebugTeleportToPlacement(GameRoom_KoukuPlayerCommands.cpp), CGameRoom::Handle_DebugTeleportToPosition(GameRoom_KoukuPlayerCommands.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& message)
{
	// 판단 1. 좌표 이동 결과도 응답 순번·월드·위치가 유효해야 실제로 확정된 위치와 대응한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eResult >= DEBUG_TELEPORT_RESULT::END || !isfinite(message.fPositionX) ||
		!isfinite(message.fPositionY) || !isfinite(message.fPositionZ))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_F32(message.fPositionX);
	writer.Write_F32(message.fPositionY);
	writer.Write_F32(message.fPositionZ);

	return true;
}

// 호출 · CNetworkManager::Handle_DebugTeleportToPositionResult(NetworkManager_DevTool.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& message)
{
	S2C_DEBUG_TELEPORT_TO_POSITION_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t result = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(result) ||
		!reader.Read_F32(decoded.fPositionX) || !reader.Read_F32(decoded.fPositionY) ||
		!reader.Read_F32(decoded.fPositionZ))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eResult = static_cast<DEBUG_TELEPORT_RESULT>(result);

	// 판단 1. 수신한 결과 코드와 좌표를 확인해 해당 순간이동의 결과를 완성한다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		decoded.eResult >= DEBUG_TELEPORT_RESULT::END || !isfinite(decoded.fPositionX) ||
		!isfinite(decoded.fPositionY) || !isfinite(decoded.fPositionZ))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugResummonWaveMonsters(NetworkManager_DevTool.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_RESUMMON_WAVE_MONSTERS& message)
{
	// 판단 1. 몬스터 웨이브를 재소환하려면 대상 월드와 어느 웨이브 버튼인지 구별할 수 있어야 한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eButton >= WAVE_MONSTER_BUTTON::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eButton));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_RESUMMON_WAVE_MONSTERS 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugResummonWaveMonsters가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_RESUMMON_WAVE_MONSTERS& message)
{
	C2S_DEBUG_RESUMMON_WAVE_MONSTERS decoded{};
	uint16_t rawWorldId = 0u;
	uint8_t rawButton = 0u;

	// 판단 1. 버튼 번호가 등록된 범위 안에 있을 때만 재소환 요청으로 해석한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence || !reader.Read_U16(rawWorldId) ||
		!Is_Known_World_Id(static_cast<WORLD_ID>(rawWorldId)) || !reader.Read_U8(rawButton) ||
		rawButton >= static_cast<uint8_t>(WAVE_MONSTER_BUTTON::END))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(rawWorldId);
	decoded.eButton = static_cast<WAVE_MONSTER_BUTTON>(rawButton);
	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DespawnAllWorldEntities(NetworkManager_DevTool.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DESPAWN_ALL_WORLD_ENTITIES& message)
{
	// 판단 1. 엔티티 전체 제거도 독립된 요청 순번을 사용한다. 미지정 값을 명령으로 내보내지 않는다.
	if (0u == message.iRequestSequence)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DESPAWN_ALL_WORLD_ENTITIES 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DespawnAllWorldEntities가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DESPAWN_ALL_WORLD_ENTITIES& message)
{
	C2S_DESPAWN_ALL_WORLD_ENTITIES decoded{};

	// 판단 1. 요청 순번이 들어 있어야 월드의 전체 제거 요청으로 전달한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence)
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_DebugWorldPlayback(NetworkManager_DevTool.cpp), CGameRoom::Apply_DebugRoomPlayerArrival(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_WORLD_PLAYBACK& message)
{
	// 판단 1. 월드 재생 명령은 재생 종류와 대상 월드에 맞게 식별 정보와 옵션을 구성해야 한다.
	if (!message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eOperation >= DEBUG_WORLD_PLAYBACK_OPERATION::END || !Is_Valid_SequenceInstanceId(message.strTargetId))
	{
		return false;
	}

	const bool arrival = message.eOperation == DEBUG_WORLD_PLAYBACK_OPERATION::PLACE_ROOM_PLAYER;

	if (arrival &&
		(message.eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || !message.iRunEpoch || message.iRoomPlayerSlot > 3u ||
		 !Is_Valid_SequenceInstanceId(message.strOccurrenceId) || !isfinite(message.fPositionX) ||
		 !isfinite(message.fPositionY) || !isfinite(message.fPositionZ) || abs(message.fPositionX) > 100000.f ||
		 abs(message.fPositionY) > 100000.f || abs(message.fPositionZ) > 100000.f))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eOperation));

	if (!writer.Write_String(message.strTargetId, MAX_SEQUENCE_INSTANCE_ID_BYTES))
	{
		return false;
	}

	// 판단 2. 도착 알림에만 실행 회차와 발생 ID가 필요하다. 수신자가 같은 자산의 다른 입장 연출과 구별할 수 있도록 두 필드를 함께 보낸다.
	if (arrival)
	{
		writer.Write_U32(message.iRunEpoch);

		if (!writer.Write_String(message.strOccurrenceId, MAX_SEQUENCE_INSTANCE_ID_BYTES))
		{
			return false;
		}

		writer.Write_U8(message.iRoomPlayerSlot);
		writer.Write_F32(message.fPositionX);
		writer.Write_F32(message.fPositionY);
		writer.Write_F32(message.fPositionZ);
	}

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_WORLD_PLAYBACK 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugWorldPlayback가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_WORLD_PLAYBACK& message)
{
	C2S_DEBUG_WORLD_PLAYBACK decoded{};
	uint16_t world = 0;
	uint8_t operation = 0;

	if (!reader.Read_U32(decoded.iRequestSequence) || !decoded.iRequestSequence || !reader.Read_U16(world) ||
		!reader.Read_U8(operation) || operation >= static_cast<uint8_t>(DEBUG_WORLD_PLAYBACK_OPERATION::END) ||
		!reader.Read_String(decoded.strTargetId, MAX_SEQUENCE_INSTANCE_ID_BYTES) ||
		!Is_Valid_SequenceInstanceId(decoded.strTargetId))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eOperation = static_cast<DEBUG_WORLD_PLAYBACK_OPERATION>(operation);

	if (!Is_Known_World_Id(decoded.eWorldId))
	{
		return false;
	}

	if (decoded.eOperation == DEBUG_WORLD_PLAYBACK_OPERATION::PLACE_ROOM_PLAYER &&
		(!reader.Read_U32(decoded.iRunEpoch) ||
		 !reader.Read_String(decoded.strOccurrenceId, MAX_SEQUENCE_INSTANCE_ID_BYTES) ||
		 !reader.Read_U8(decoded.iRoomPlayerSlot) || !reader.Read_F32(decoded.fPositionX) ||
		 !reader.Read_F32(decoded.fPositionY) || !reader.Read_F32(decoded.fPositionZ)))
	{
		return false;
	}

	CPacketWriter validation;

	// 판단 1. 복원한 월드 재생 요청을 동일한 송신 검증에 넣어 지원하지 않는 동작 조합을 배제한다.
	if (!Write_Message(validation, decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Handle_DebugWorldPlayback(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_DEBUG_WORLD_PLAYBACK_RESULT& message)
{
	// 판단 1. 재생 결과는 실행한 월드·동작을 원래 요청과 대응시킬 수 있어야 한다.
	if (message.eResult >= DEBUG_WORLD_PLAYBACK_RESULT::END || !message.iRequestSequence ||
		!Is_Known_World_Id(message.eWorldId) || message.eOperation >= DEBUG_WORLD_PLAYBACK_OPERATION::END ||
		!Is_Valid_SequenceInstanceId(message.strTargetId))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eOperation));

	if (!writer.Write_String(message.strTargetId, MAX_SEQUENCE_INSTANCE_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eResult));

	return true;
}

// 호출 · CNetworkManager::Handle_DebugWorldPlaybackResult(NetworkManager_DevTool.cpp)
bool Read_Message(CPacketReader& reader, S2C_DEBUG_WORLD_PLAYBACK_RESULT& message)
{
	S2C_DEBUG_WORLD_PLAYBACK_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t operation = 0u, result = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(operation) ||
		!reader.Read_String(decoded.strTargetId, MAX_SEQUENCE_INSTANCE_ID_BYTES) || !reader.Read_U8(result))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eOperation = static_cast<DEBUG_WORLD_PLAYBACK_OPERATION>(operation);
	decoded.eResult = static_cast<DEBUG_WORLD_PLAYBACK_RESULT>(result);
	CPacketWriter validation;

	// 판단 1. 요청 순번과 동작에 맞는 재생 결과인지 확인한 뒤 도구의 응답으로 넘긴다.
	if (!Write_Message(validation, decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_MaharakaAITuning(NetworkManager_DevTool.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_MAHARAKA_AI_TUNING& value)
{
	// 판단 1. 마하라카 AI의 조회·저장 등 정해진 작업 범위만 요청할 수 있다.
	if (!value.iRequestSequence || value.eOperation > MAHARAKA_AI_OPERATION::SAVE)
	{
		return false;
	}

	writer.Write_U32(value.iRequestSequence);
	writer.Write_U32(value.iExpectedRevision);
	writer.Write_U8(static_cast<uint8_t>(value.eOperation));
	Write_MaharakaTuning(writer, value.Tuning);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_MAHARAKA_AI_TUNING 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_MaharakaAITuning가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_MAHARAKA_AI_TUNING& value)
{
	C2S_MAHARAKA_AI_TUNING staged;
	uint8_t operation = 0;

	// 판단 1. 요청 순번·기대 리비전과 작업 종류를 읽고 튜닝 본문까지 복원한 경우에만 명령으로 전달한다.
	if (!reader.Read_U32(staged.iRequestSequence) || !reader.Read_U32(staged.iExpectedRevision) ||
		!reader.Read_U8(operation) || operation > static_cast<uint8_t>(MAHARAKA_AI_OPERATION::SAVE) ||
		!staged.iRequestSequence || !Read_MaharakaTuning(reader, staged.Tuning))
	{
		return false;
	}

	staged.eOperation = static_cast<MAHARAKA_AI_OPERATION>(operation);
	value = move(staged);

	return true;
}

// 호출 · CGameRoom::Handle_MaharakaAITuning(GameRoom_MaharakaAI.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_MAHARAKA_AI_TUNING& value)
{
	// 판단 1. AI 튜닝 응답은 계산에 쓸 수 있는 튜닝 수치와 알려진 저장 결과를 함께 담는다.
	if (!value.iRequestSequence || value.eResult > MAHARAKA_AI_RESULT::SAVE_FAILED ||
		!Is_Valid_MaharakaAITuning(value.Tuning) || value.strStatus.size() > 256u)
	{
		return false;
	}

	writer.Write_U32(value.iRequestSequence);
	writer.Write_U8(static_cast<uint8_t>(value.eResult));
	Write_MaharakaTuning(writer, value.Tuning);

	return writer.Write_String(value.strStatus, 256u);
}

// 호출 · CNetworkManager::Handle_MaharakaAITuning(NetworkManager_DevTool.cpp)
bool Read_Message(CPacketReader& reader, S2C_MAHARAKA_AI_TUNING& value)
{
	S2C_MAHARAKA_AI_TUNING staged;
	uint8_t result = 0;

	// 판단 1. 응답으로 받은 튜닝 값을 해당 수치 계약으로 검사해 잘못된 설정을 표시하지 않는다.
	if (!reader.Read_U32(staged.iRequestSequence) || !reader.Read_U8(result) ||
		result > static_cast<uint8_t>(MAHARAKA_AI_RESULT::SAVE_FAILED) || !staged.iRequestSequence ||
		!Read_MaharakaTuning(reader, staged.Tuning) || !Is_Valid_MaharakaAITuning(staged.Tuning) ||
		!reader.Read_String(staged.strStatus, 256u))
	{
		return false;
	}

	staged.eResult = static_cast<MAHARAKA_AI_RESULT>(result);
	value = move(staged);

	return true;
}

NS_END
