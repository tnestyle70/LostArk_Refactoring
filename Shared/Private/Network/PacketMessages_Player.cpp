#include "PacketMessageFields.h"

NS_BEGIN(LostArk::Shared)

// 플레이어 생성, 이동과 행동 요청
// PacketMessages.h에서 선언한 순서대로 송신과 수신을 한 쌍씩 확인한다.
using namespace PacketFields;

NS_BEGIN(PacketFields)

// 스킬 사용 메시지의 Write_Message와 Read_Message가 목표 지정 방식의 enum 범위를 검증할 때 사용한다.
bool Is_Valid_SkillTargetIntent(const SKILL_TARGET_INTENT_KIND intent)
{
	return static_cast<uint8_t>(intent) < static_cast<uint8_t>(SKILL_TARGET_INTENT_KIND::END);
}

NS_END

// 호출 · CGameRoom::Send_Spawned(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_PLAYER_SPAWNED& spawned)
{
	// 판단 1. 생성할 플레이어의 제어 종류와 플레이어 ID가 있어야 이후에 등장 상태를 연결할 수 있다.
	if (!Is_Known_Player_Control_Kind(spawned.eControlKind) || spawned.iPlayerId == INVALID_PLAYER_ID)
	{
		return false;
	}

	//netid가 유효한지 검사
	if (spawned.iNetEntityId == INVALID_NET_ENTITY_ID)
	{
		return false;
	}

	//character class가 end인지 검사
	const uint8_t rawCharacterClass = static_cast<uint8_t>(spawned.eCharacterClass);

	if (rawCharacterClass >= static_cast<uint8_t>(CHARACTER_CLASS_ID::END))
	{
		return false;
	}

	if (!Is_Valid_PlayerNickname(spawned.strNickName) || !Is_Valid_VoiceType(spawned.iVoiceType) ||
		!Is_Valid_PlayerAppearance(spawned.strAppearanceJson, spawned.eCharacterClass))
	{
		return false;
	}

	//position X/Y/Z가 finite인지 검사
	if (!isfinite(spawned.fPositionX) || !isfinite(spawned.fPositionY) || !isfinite(spawned.fPositionZ))
	{
		return false;
	}

	//yawDegrees가 finite인지 검사
	if (!isfinite(spawned.fYawDegrees))
	{
		return false;
	}

	if (!Is_Valid_StableId(spawned.strWaterpangNpcArchetypeId, true) ||
		(!spawned.strWaterpangNpcArchetypeId.empty() && spawned.eControlKind != PLAYER_CONTROL_KIND::WATERPANG_AI))
	{
		return false;
	}

	// ID는 U32, class와 control kind는 U8, nickname은 길이가 붙은 문자열로 기록한다.
	// 위치와 yaw는 F32로 기록해 부동소수점 값을 보존한다.
	writer.Write_U32(spawned.iPlayerId);
	writer.Write_U32(spawned.iNetEntityId);

	writer.Write_U8(rawCharacterClass);
	writer.Write_U8(static_cast<uint8_t>(spawned.eControlKind));

	if (!writer.Write_String(spawned.strNickName, MAX_NICKNAME_BYTES))
	{
		return false;
	}

	writer.Write_F32(spawned.fPositionX);
	writer.Write_F32(spawned.fPositionY);
	writer.Write_F32(spawned.fPositionZ);
	writer.Write_F32(spawned.fYawDegrees);
	writer.Write_U8(spawned.iVoiceType);

	return writer.Write_String(spawned.strWaterpangNpcArchetypeId, MAX_STABLE_NETWORK_ID_BYTES) &&
		   writer.Write_String(spawned.strAppearanceJson, MAX_PLAYER_APPEARANCE_BYTES);
}

// 호출 · CNetworkManager::Handle_PlayerSpawned(NetworkManager_Player.cpp)
bool Read_Message(CPacketReader& reader, S2C_PLAYER_SPAWNED& spawned)
{
	PLAYER_ID iPlayerId = INVALID_PLAYER_ID;

	NET_ENTITY_ID iNetEntityId = INVALID_NET_ENTITY_ID;

	uint8_t rawCharacterClass = {};
	uint8_t rawControlKind = 0u;
	string nickName;
	string waterpangNpcArchetypeId;

	float positionX = 0.f;
	float positionY = 0.f;
	float positionZ = 0.f;
	float yawDegrees = 0.f;
	uint8_t voiceType = 0u;

	if (!reader.Read_U32(iPlayerId))
	{
		return false;
	}

	if (!reader.Read_U32(iNetEntityId))
	{
		return false;
	}

	if (!reader.Read_U8(rawCharacterClass) || !reader.Read_U8(rawControlKind) ||
		!Is_Known_Player_Control_Kind(static_cast<PLAYER_CONTROL_KIND>(rawControlKind)))
	{
		return false;
	}

	if (!reader.Read_String(nickName, MAX_NICKNAME_BYTES))
	{
		return false;
	}

	if (!reader.Read_F32(positionX))
	{
		return false;
	}

	if (!reader.Read_F32(positionY))
	{
		return false;
	}

	if (!reader.Read_F32(positionZ))
	{
		return false;
	}

	if (!reader.Read_F32(yawDegrees))
	{
		return false;
	}

	if (!reader.Read_U8(voiceType) || !Is_Valid_VoiceType(voiceType))
	{
		return false;
	}

	if (!reader.Read_String(waterpangNpcArchetypeId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!Is_Valid_StableId(waterpangNpcArchetypeId, true) ||
		(!waterpangNpcArchetypeId.empty() &&
		 static_cast<PLAYER_CONTROL_KIND>(rawControlKind) != PLAYER_CONTROL_KIND::WATERPANG_AI))
	{
		return false;
	}

	if (iPlayerId == INVALID_PLAYER_ID)
	{
		return false;
	}

	if (iNetEntityId == INVALID_NET_ENTITY_ID)
	{
		return false;
	}

	if (rawCharacterClass >= static_cast<uint8_t>(CHARACTER_CLASS_ID::END))
	{
		return false;
	}

	if (!Is_Valid_PlayerNickname(nickName))
	{
		return false;
	}

	if (!isfinite(positionX) || !isfinite(positionY) || !isfinite(positionZ) || !isfinite(yawDegrees))
	{
		return false;
	}

	S2C_PLAYER_SPAWNED decoded{};

	decoded.iPlayerId = iPlayerId;
	decoded.strWaterpangNpcArchetypeId = move(waterpangNpcArchetypeId);
	decoded.eControlKind = static_cast<PLAYER_CONTROL_KIND>(rawControlKind);
	decoded.iNetEntityId = iNetEntityId;

	decoded.eCharacterClass = static_cast<CHARACTER_CLASS_ID>(rawCharacterClass);

	decoded.strNickName = move(nickName);

	decoded.fPositionX = positionX;
	decoded.fPositionY = positionY;
	decoded.fPositionZ = positionZ;
	decoded.fYawDegrees = yawDegrees;
	decoded.iVoiceType = voiceType;

	// 판단 1. 마지막 외형 문자열을 읽은 뒤 해당 직업에서 쓸 수 있는 외형인지 검사해야 등장 정보를 넘길 수 있다.
	if (!reader.Read_String(decoded.strAppearanceJson, MAX_PLAYER_APPEARANCE_BYTES) ||
		!Is_Valid_PlayerAppearance(decoded.strAppearanceJson, decoded.eCharacterClass))
	{
		return false;
	}

	spawned = move(decoded);

	return true;
}

// 호출 · CGameRoom::Transfer_PartyTo(GameRoom_PartyWorld.cpp), CGameRoom::Send_Despawned(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_PLAYER_DESPAWNED& message)
{
	// 판단 1. 제거할 플레이어는 네트워크 엔티티 ID로 지정한다. 미지정 ID면 제거 대상을 보낼 수 없다.
	if (message.iNetEntityId == INVALID_NET_ENTITY_ID)
	{
		return false;
	}

	const uint8_t rawReason = static_cast<uint8_t>(message.eReason);

	if (rawReason >= static_cast<uint8_t>(PLAYER_DESPAWN_REASON::END))
	{
		return false;
	}

	//정보 쓰기
	writer.Write_U32(message.iNetEntityId);
	writer.Write_U8(rawReason);

	return true;
}

// 호출 · CNetworkManager::Handle_PlayerDespawned(NetworkManager_Player.cpp)
bool Read_Message(CPacketReader& reader, S2C_PLAYER_DESPAWNED& message)
{
	NET_ENTITY_ID netEntityId = INVALID_NET_ENTITY_ID;
	uint8_t rawReason = {};

	if (!reader.Read_U32(netEntityId))
	{
		return false;
	}

	if (!reader.Read_U8(rawReason))
	{
		return false;
	}

	if (netEntityId == INVALID_NET_ENTITY_ID)
	{
		return false;
	}

	// 판단 1. 제거할 플레이어를 읽은 뒤 사유 바이트가 알려진 종류인지 확인한다.
	if (rawReason >= static_cast<uint8_t>(PLAYER_DESPAWN_REASON::END))
	{
		return false;
	}

	S2C_PLAYER_DESPAWNED decoded{};

	decoded.iNetEntityId = netEntityId;
	decoded.eReason = static_cast<PLAYER_DESPAWN_REASON>(rawReason);

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_MoveGoal(NetworkManager_Player.cpp), CNetworkManager::Send_VehicleFlightInput(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_MOVE& message)
{
	// 판단 1. 이동 의도와 입력 순번을 먼저 확인해 어떤 이동을 해석할지 결정한다.
	if (0u == message.iClientSequence || message.eIntent >= PLAYER_MOVE_INTENT::END || !isfinite(message.fGoalX) ||
		!isfinite(message.fGoalZ) || !isfinite(message.fVerticalInput) ||
		(message.eIntent == PLAYER_MOVE_INTENT::GROUND_GOAL
			 ? message.fVerticalInput != 0.f
			 : (abs(message.fVerticalInput) > 1.f ||
				message.fGoalX * message.fGoalX + message.fGoalZ * message.fGoalZ > 1.0001f)))
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_F32(message.fGoalX);
	writer.Write_F32(message.fGoalZ);
	writer.Write_U8(static_cast<uint8_t>(message.eIntent));
	writer.Write_F32(message.fVerticalInput);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_MOVE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_Move가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_MOVE& message)
{
	C2S_MOVE decoded{};

	uint8_t intent = 0u;

	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_F32(decoded.fGoalX) ||
		!reader.Read_F32(decoded.fGoalZ) || !reader.Read_U8(intent) || !reader.Read_F32(decoded.fVerticalInput))
	{
		return false;
	}

	decoded.eIntent = static_cast<PLAYER_MOVE_INTENT>(intent);

	CPacketWriter validation;

	// 판단 1. 지역 값에 복원한 입력을 송신과 같은 검증에 다시 통과시켜 잘못된 이동 의도를 방으로 넘기지 않는다.
	if (!Write_Message(validation, decoded))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_UseGroundTargetSkill(NetworkManager_Player.cpp), CNetworkManager::Send_UseSkill(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_USE_SKILL& message)
{
	// 판단 1. 스킬을 사용할 때는 입력 순번과 스킬 ID가 있어야 대상 지정과 조준 수치를 해당 시전에 연결한다.
	if (0 == message.iClientSequence || INVALID_SKILL_ID == message.iSkillId ||
		!Is_Valid_SkillTargetIntent(message.eTargetIntent) || !isfinite(message.fAimX) || !isfinite(message.fAimZ))
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U32(message.iSkillId);
	writer.Write_U8(static_cast<uint8_t>(message.eTargetIntent));
	writer.Write_F32(message.fAimX);
	writer.Write_F32(message.fAimZ);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_USE_SKILL 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_UseSkill가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_USE_SKILL& message)
{
	C2S_USE_SKILL decoded{};
	uint8_t rawTargetIntent = 0;

	// 판단 1. 스킬 ID·순번·대상 정보를 읽고 조준 입력의 형식을 검사한 뒤 하나의 시전 요청을 전달한다.
	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U32(decoded.iSkillId) ||
		!reader.Read_U8(rawTargetIntent) || !reader.Read_F32(decoded.fAimX) || !reader.Read_F32(decoded.fAimZ) ||
		0 == decoded.iClientSequence || INVALID_SKILL_ID == decoded.iSkillId ||
		!Is_Valid_SkillTargetIntent(static_cast<SKILL_TARGET_INTENT_KIND>(rawTargetIntent)) ||
		!isfinite(decoded.fAimX) || !isfinite(decoded.fAimZ))
	{
		return false;
	}

	decoded.eTargetIntent = static_cast<SKILL_TARGET_INTENT_KIND>(rawTargetIntent);

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_ReleaseSkill(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_RELEASE_SKILL& message)
{
	// 판단 1. 스킬 해제는 시작한 스킬에 대응해야 한다. 스킬 ID와 입력 순번이 없는 해제는 전송하지 않는다.
	if (0 == message.iClientSequence || INVALID_SKILL_ID == message.iSkillId)
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U32(message.iSkillId);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_RELEASE_SKILL 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ReleaseSkill가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_RELEASE_SKILL& message)
{
	C2S_RELEASE_SKILL decoded{};

	// 판단 1. 누락된 해제 입력이나 미지정 스킬을 현재 시전의 해제 신호로 받지 않는다.
	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U32(decoded.iSkillId) ||
		0 == decoded.iClientSequence || INVALID_SKILL_ID == decoded.iSkillId)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_RevivePlayer(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_REVIVE_PLAYER& message)
{
	// 판단 1. 부활 요청에는 새로운 입력 순번이 필요하다. 0은 요청을 가리키지 않는다.
	if (0u == message.iClientSequence)
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_REVIVE_PLAYER 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_RevivePlayer가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_REVIVE_PLAYER& message)
{
	C2S_REVIVE_PLAYER decoded{};

	// 판단 1. 부활 순번이 끝까지 도착했고 기본값이 아닌지 확인해 요청을 인계한다.
	if (!reader.Read_U32(decoded.iClientSequence) || 0u == decoded.iClientSequence)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_SkillAim(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_UPDATE_SKILL_AIM& message)
{
	// 판단 1. 조준 갱신은 어느 스킬에 대한 값인지가 필요하다. 스킬 ID와 입력 순번, 조준 수치가 맞아야 보낸다.
	if (0 == message.iClientSequence || INVALID_SKILL_ID == message.iSkillId || !isfinite(message.fAimX) ||
		!isfinite(message.fAimZ))
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U32(message.iSkillId);
	writer.Write_F32(message.fAimX);
	writer.Write_F32(message.fAimZ);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_UPDATE_SKILL_AIM 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_UpdateSkillAim가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_UPDATE_SKILL_AIM& message)
{
	C2S_UPDATE_SKILL_AIM decoded{};

	// 판단 1. 스킬과 입력 순번을 지정하고 유효한 조준 좌표를 복원할 때만 기존 시전의 조준을 갱신할 수 있다.
	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U32(decoded.iSkillId) ||
		!reader.Read_F32(decoded.fAimX) || !reader.Read_F32(decoded.fAimZ) || 0 == decoded.iClientSequence ||
		INVALID_SKILL_ID == decoded.iSkillId || !isfinite(decoded.fAimX) || !isfinite(decoded.fAimZ))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_EstherSkill(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_USE_ESTHER_SKILL& message)
{
	// 판단 1. 에스더 시전은 허용 슬롯 중 하나를 사용하므로 입력 순번과 슬롯 범위를 먼저 검사한다.
	if (0 == message.iClientSequence || message.iSlotIndex < MIN_ESTHER_SLOT_INDEX ||
		message.iSlotIndex > MAX_ESTHER_SLOT_INDEX || !isfinite(message.fAimX) || !isfinite(message.fAimZ))
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U8(message.iSlotIndex);
	writer.Write_F32(message.fAimX);
	writer.Write_F32(message.fAimZ);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_USE_ESTHER_SKILL 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_UseEstherSkill가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_USE_ESTHER_SKILL& message)
{
	C2S_USE_ESTHER_SKILL decoded{};

	// 판단 1. 받은 슬롯과 조준 수치를 함께 검사해 대응하는 에스더 시전 요청을 완성한다.
	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U8(decoded.iSlotIndex) ||
		!reader.Read_F32(decoded.fAimX) || !reader.Read_F32(decoded.fAimZ) || 0 == decoded.iClientSequence ||
		decoded.iSlotIndex < MIN_ESTHER_SLOT_INDEX || decoded.iSlotIndex > MAX_ESTHER_SLOT_INDEX ||
		!isfinite(decoded.fAimX) || !isfinite(decoded.fAimZ))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_UseSquareHole(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_USE_SQUAREHOLE& message)
{
	// 판단 1. 스퀘어홀 이동은 실제 목적지를 가리키는 번호와 입력 순번이 필요하다. 둘 중 하나라도 0이면 거절한다.
	if (0 == message.iClientSequence || 0 == message.iSquareHoleId)
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U16(message.iSquareHoleId);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_USE_SQUAREHOLE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_UseSquareHole가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_USE_SQUAREHOLE& message)
{
	C2S_USE_SQUAREHOLE decoded{};

	// 판단 1. 입력 순번과 스퀘어홀 번호를 함께 읽어 목적지 미지정 값을 이동으로 처리하지 않는다.
	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U16(decoded.iSquareHoleId) ||
		0 == decoded.iClientSequence || 0 == decoded.iSquareHoleId)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_SetVehicleRiding(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_SET_VEHICLE_RIDING& message)
{
	// 판단 1. 탈것 탑승 요청이 어느 월드의 어느 요청인지 순번과 월드 번호로 확인한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U32(message.iVehicleId);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_SET_VEHICLE_RIDING 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_SetVehicleRiding가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_SET_VEHICLE_RIDING& message)
{
	C2S_SET_VEHICLE_RIDING decoded{};
	uint16_t world = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U32(decoded.iVehicleId))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);

	// 판단 1. 탈것 탑승·해제 요청의 월드를 해석한 뒤 해당 요청 순번으로 전달한다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Handle_SetVehicleRiding(GameRoom_VehicleRiding.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_SET_VEHICLE_RIDING_RESULT& message)
{
	// 판단 1. 탑승 결과를 전달할 때 원래 요청 순번·월드와 인식 가능한 결과 값이 모두 필요하다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eResult >= VEHICLE_RIDING_RESULT::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U32(message.iActiveVehicleId);

	return true;
}

// 호출 · CNetworkManager::Handle_SetVehicleRidingResult(NetworkManager_Player.cpp)
bool Read_Message(CPacketReader& reader, S2C_SET_VEHICLE_RIDING_RESULT& message)
{
	S2C_SET_VEHICLE_RIDING_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t result = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(result) ||
		!reader.Read_U32(decoded.iActiveVehicleId))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eResult = static_cast<VEHICLE_RIDING_RESULT>(result);

	// 판단 1. 수신한 탑승 결과가 정해진 범위를 벗어나면 표시 상태를 바꿀 응답으로 넘기지 않는다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		decoded.eResult >= VEHICLE_RIDING_RESULT::END)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_InteractionSlot(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_INTERACTION_SLOT& message)
{
	// 판단 1. 상호작용 슬롯 요청은 월드에서 허용하는 슬롯 종류로 제한한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		!Is_Valid_InteractionSlot(message.eSlot))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eSlot));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_INTERACTION_SLOT 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_InteractionSlot가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_INTERACTION_SLOT& message)
{
	C2S_INTERACTION_SLOT decoded{};
	uint16_t world = 0u;
	uint8_t slot = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(slot))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eSlot = static_cast<INTERACTION_SLOT>(slot);

	// 판단 1. 해석한 슬롯이 지원되는 상호작용인지 검사해 일반 입력을 임의의 슬롯으로 보내지 않는다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		!Is_Valid_InteractionSlot(decoded.eSlot))
	{
		return false;
	}

	message = decoded;

	return true;
}

// NetworkProtocolHarness.cpp의 장면 프로필 왕복 검사에서 프로필 ID와 전환·유지 시간(ms)을 기록한다.
bool Write_Message(CPacketWriter& writer, const S2C_SCENE_PROFILE_APPLY& message)
{
	/* profile ID는 sequence instance와 같은 문자·길이 규칙을 쓴다. 실제 presentation 해석은 Client가 맡는다. */
	// 판단 1. 적용할 장면 프로필의 ID 형식과 전환 시간 범위를 검사해 잘못된 블렌드를 기록하지 않는다.
	if (!Is_Valid_SequenceInstanceId(message.strProfileId) || message.iBlendMs > 600000u ||
		message.iDurationMs > 600000u)
	{
		return false;
	}

	if (!writer.Write_String(message.strProfileId, MAX_SEQUENCE_INSTANCE_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iBlendMs);
	writer.Write_U32(message.iDurationMs);

	return true;
}

// NetworkProtocolHarness.cpp의 장면 프로필 왕복 검사에서 ID와 시간(ms)을 읽어 송신값과 대조한다.
bool Read_Message(CPacketReader& reader, S2C_SCENE_PROFILE_APPLY& message)
{
	S2C_SCENE_PROFILE_APPLY decoded{};

	// 판단 1. 프로필 ID와 블렌드 시간을 모두 읽고 범위를 확인해 장면 전환의 입력을 정한다.
	if (!reader.Read_String(decoded.strProfileId, MAX_SEQUENCE_INSTANCE_ID_BYTES) ||
		!Is_Valid_SequenceInstanceId(decoded.strProfileId) || !reader.Read_U32(decoded.iBlendMs) ||
		!reader.Read_U32(decoded.iDurationMs) || decoded.iBlendMs > 600000u || decoded.iDurationMs > 600000u)
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_ChangeCharacterClass(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_CHANGE_CHARACTER_CLASS& message)
{
	// 판단 1. 직업 변경은 등록된 직업과 입력 순번이 있어야 한다. enum의 끝 표식을 새 직업으로 쓰지 않는다.
	if (0u == message.iClientSequence || !Is_Known_Character_Class(message.eCharacterClass))
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U8(static_cast<uint8_t>(message.eCharacterClass));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_CHANGE_CHARACTER_CLASS 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ChangeCharacterClass가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_CHANGE_CHARACTER_CLASS& message)
{
	C2S_CHANGE_CHARACTER_CLASS decoded{};
	uint8_t rawClass = 0;

	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U8(rawClass))
	{
		return false;
	}

	decoded.eCharacterClass = static_cast<CHARACTER_CLASS_ID>(rawClass);

	// 판단 1. 읽은 직업 번호가 실제 선택 가능한 직업인지 확인하고 변경 요청으로 넘긴다.
	if (0u == decoded.iClientSequence || !Is_Known_Character_Class(decoded.eCharacterClass))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Send_CharacterClassChangeResult(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_CHARACTER_CLASS_CHANGE_RESULT& message)
{
	// 판단 1. 직업 변경 결과는 요청 순번과 결과 종류, 전달할 직업을 함께 표현해야 한다.
	if (0u == message.iClientSequence ||
		static_cast<uint8_t>(message.eResult) >= static_cast<uint8_t>(CHARACTER_CLASS_CHANGE_RESULT::END) ||
		!Is_Known_Character_Class(message.eRequestedClass) ||
		!Is_Supported_Playable_Character_Class(message.eActiveClass) ||
		((CHARACTER_CLASS_CHANGE_RESULT::ACCEPTED == message.eResult ||
		  CHARACTER_CLASS_CHANGE_RESULT::REJECTED_SAME_CLASS == message.eResult) &&
		 message.eRequestedClass != message.eActiveClass))
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U8(static_cast<uint8_t>(message.eRequestedClass));
	writer.Write_U8(static_cast<uint8_t>(message.eActiveClass));

	return true;
}

// 호출 · CNetworkManager::Handle_CharacterClassChangeResult(NetworkManager_Player.cpp)
bool Read_Message(CPacketReader& reader, S2C_CHARACTER_CLASS_CHANGE_RESULT& message)
{
	S2C_CHARACTER_CLASS_CHANGE_RESULT decoded{};
	uint8_t rawResult = 0;
	uint8_t rawRequested = 0;
	uint8_t rawActive = 0;

	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U8(rawResult) || !reader.Read_U8(rawRequested) ||
		!reader.Read_U8(rawActive))
	{
		return false;
	}

	decoded.eResult = static_cast<CHARACTER_CLASS_CHANGE_RESULT>(rawResult);
	decoded.eRequestedClass = static_cast<CHARACTER_CLASS_ID>(rawRequested);
	decoded.eActiveClass = static_cast<CHARACTER_CLASS_ID>(rawActive);

	// 판단 1. 대응하는 입력 순번과 알려진 결과·직업인지 확인해 변경 결과를 공개한다.
	if (0u == decoded.iClientSequence || rawResult >= static_cast<uint8_t>(CHARACTER_CLASS_CHANGE_RESULT::END) ||
		!Is_Known_Character_Class(decoded.eRequestedClass) ||
		!Is_Supported_Playable_Character_Class(decoded.eActiveClass) ||
		((CHARACTER_CLASS_CHANGE_RESULT::ACCEPTED == decoded.eResult ||
		  CHARACTER_CLASS_CHANGE_RESULT::REJECTED_SAME_CLASS == decoded.eResult) &&
		 decoded.eRequestedClass != decoded.eActiveClass))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_InteractTrigger(NetworkManager_Player.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_INTERACT_TRIGGER& message)
{
	// 판단 1. 트리거 상호작용은 저작한 배치 ID를 대상으로 한다. 빈 값이나 과도한 길이의 ID를 보내지 않는다.
	if (0u == message.iRequestSequence || message.strTriggerPlacementId.empty() ||
		message.strTriggerPlacementId.size() > MAX_NPC_PLACEMENT_ID_BYTES)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	return writer.Write_String(message.strTriggerPlacementId, MAX_NPC_PLACEMENT_ID_BYTES);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_INTERACT_TRIGGER 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_InteractTrigger가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_INTERACT_TRIGGER& message)
{
	C2S_INTERACT_TRIGGER decoded{};

	// 판단 1. 요청 순번과 트리거 배치의 길이를 확인해 월드에 전달할 상호작용 대상을 정한다.
	if (!reader.Read_U32(decoded.iRequestSequence) ||
		!reader.Read_String(decoded.strTriggerPlacementId, MAX_NPC_PLACEMENT_ID_BYTES) ||
		0u == decoded.iRequestSequence || decoded.strTriggerPlacementId.empty())
	{
		return false;
	}

	message = move(decoded);

	return true;
}

NS_END
