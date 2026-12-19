#pragma once

#include "Network/PacketMessages.h"

NS_BEGIN(Client)

// 서버의 도착 순서대로 레벨에 전달한다. eType은 이번에 읽어야 할 메시지 멤버를 지정한다.
enum class CLIENT_REPLICATION_EVENT_TYPE
{
	PLAYER_SPAWNED,
	WORLD_ENTITY_SPAWNED,
	COMBAT_OBJECT_SPAWNED,
	COMBAT_OBJECT_PRESENTATION,
	WORLD_ENTITY_DESPAWNED,
	COMBAT_OBJECT_DESPAWNED,
	PLAYER_DESPAWNED,
	WORLD_SNAPSHOT,
	WORLD_DESTRUCTION_FULL_SYNC,
	WORLD_DESTRUCTION_DELTA,
	ENCOUNTER_PROP_SYNC,
	INVENTORY_SNAPSHOT,
	RESTORE_CHARACTER_RESULT,
	UPGRADE_EQUIPMENT_RESULT,
	CAPTURE_CHARACTER_RESULT,
	PARTY_INVITE_RECEIVED,
	PARTY_ROSTER,
	PARTY_TRANSFER_RESULT,
	RAID_ENTRY_PROMPT,
	RAID_ENTRY_VOTE,
	CHAT_RECEIVED,
	GUIDE_PROMPT,
	GUIDE_STATE,
	WORLD_SEQUENCE_PLAY,
	KOUKUSAYDON_BUNDLE_STATE,
	KOUKUSAYDON_RAID_STATE,
	INTERACT_PROMPT
};

// 판단 1. 생성 → 상태 갱신 → 제거 사이의 순서를 지킨다. 해석한 표본끼리는 틱 사건을 이어 붙일 수 있다.
constexpr bool Can_CoalesceAdjacentReplicationEvents(
	const CLIENT_REPLICATION_EVENT_TYPE previous, const CLIENT_REPLICATION_EVENT_TYPE incoming)
{
	return CLIENT_REPLICATION_EVENT_TYPE::WORLD_SNAPSHOT == previous &&
		   CLIENT_REPLICATION_EVENT_TYPE::WORLD_SNAPSHOT == incoming;
}

// 판단 2. 원시 프레임에서는 종류만 안다. 교체 시 피해 이력을 읽을 수 없어 밀린 큐에서만 사용한다.
constexpr bool Can_CoalesceAdjacentInboundFrames(
	const LostArk::Shared::PACKET_TYPE previous, const LostArk::Shared::PACKET_TYPE incoming)
{
	return LostArk::Shared::PACKET_TYPE::S2C_WORLD_SNAPSHOT == previous &&
		   LostArk::Shared::PACKET_TYPE::S2C_WORLD_SNAPSHOT == incoming;
}

// 프레임 해석 뒤 메시지 값을 소유한다. Update에서 한 건을 꺼내 적용한 뒤 다음 건으로 교체한다.
struct CLIENT_REPLICATION_EVENT
{
	CLIENT_REPLICATION_EVENT_TYPE eType = CLIENT_REPLICATION_EVENT_TYPE::PLAYER_SPAWNED;

	LostArk::Shared::S2C_PLAYER_SPAWNED PlayerSpawned;
	LostArk::Shared::S2C_WORLD_ENTITY_SPAWNED WorldEntitySpawned;
	LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED CombatObjectSpawned;
	LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT CombatObjectPresentation;
	LostArk::Shared::S2C_WORLD_ENTITY_DESPAWNED WorldEntityDespawned;
	LostArk::Shared::S2C_COMBAT_OBJECT_DESPAWNED CombatObjectDespawned;
	LostArk::Shared::S2C_PLAYER_DESPAWNED PlayerDespawned;
	LostArk::Shared::S2C_WORLD_SNAPSHOT WorldSnapshot;
	LostArk::Shared::S2C_WORLD_DESTRUCTION_FULL_SYNC WorldDestructionFullSync;
	LostArk::Shared::S2C_WORLD_DESTRUCTION_DELTA WorldDestructionDelta;
	LostArk::Shared::S2C_ENCOUNTER_PROP_SYNC EncounterPropSync;
	LostArk::Shared::S2C_INVENTORY_SNAPSHOT InventorySnapshot;
	LostArk::Shared::S2C_RESTORE_CHARACTER_RESULT RestoreCharacterResult;
	LostArk::Shared::S2C_UPGRADE_EQUIPMENT_RESULT UpgradeEquipmentResult;
	LostArk::Shared::S2C_CAPTURE_CHARACTER_RESULT CaptureCharacterResult;
	LostArk::Shared::S2C_PARTY_INVITE_RECEIVED PartyInviteReceived;
	LostArk::Shared::S2C_PARTY_ROSTER PartyRoster;
	LostArk::Shared::S2C_PARTY_TRANSFER_RESULT PartyTransferResult;
	LostArk::Shared::S2C_RAID_ENTRY_PROMPT RaidEntryPrompt;
	LostArk::Shared::S2C_RAID_ENTRY_VOTE RaidEntryVote;
	LostArk::Shared::S2C_CHAT ChatReceived;
	LostArk::Shared::S2C_GUIDE_PROMPT GuidePrompt;
	LostArk::Shared::S2C_GUIDE_STATE GuideState;
	LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY WorldSequencePlay;
	LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE KoukuBundleState;
	LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE KoukuRaidState;
	LostArk::Shared::S2C_INTERACT_PROMPT InteractPrompt;
};

NS_END
