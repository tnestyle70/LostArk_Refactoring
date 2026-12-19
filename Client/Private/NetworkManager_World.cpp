// World 도메인의 typed 요청을 wire에 쓰고, 응답을 해당 소비자에 전달한다.
#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"

using namespace LostArk::Shared;

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 S2C_WORLD_ENTITY_SPAWNED를 읽어 WORLD_ENTITY_SPAWNED 복제 이벤트로 큐에 넘긴다.

void CNetworkManager::Handle_WorldEntitySpawned(LostArk::Shared::CPacketReader& reader)
{
	S2C_WORLD_ENTITY_SPAWNED spawned{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, spawned) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	if (!Is_AnnouncedWorldRevision(spawned.PinnedDefinitionRevision))
	{
		const string revision = Format_GameplayDataRevision(spawned.PinnedDefinitionRevision);

		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
			PACKET_TYPE::S2C_WORLD_ENTITY_SPAWNED,
			"World-entity spawn referenced unannounced pinned revision " +
				(revision.empty() ? string{"INVALID"} : revision) + ".");
		return;
	}

	if (!Is_PresentationRevisionAvailable(spawned.PinnedDefinitionRevision))
	{
		Record_PresentationIsolation(spawned.PinnedDefinitionRevision, "World-entity spawn");

		const string revision = Format_GameplayDataRevision(spawned.PinnedDefinitionRevision);

		m_SessionDiagnostic.Record_Event(
			"presentation.authoritative-entity-forwarded",
			"World entity " + std::to_string(spawned.iNetEntityId) +
				" remains authoritative while revision-dependent presentation "
				"lanes are isolated for unavailable revision " +
				(revision.empty() ? string{"INVALID"} : revision) + ".");
	}

	Client::CLIENT_REPLICATION_EVENT event{};

	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::WORLD_ENTITY_SPAWNED;

	event.WorldEntitySpawned = std::move(spawned);
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 S2C_COMBAT_OBJECT_SPAWNED를 읽어 COMBAT_OBJECT_SPAWNED 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_CombatObjectSpawned(LostArk::Shared::CPacketReader& reader)
{
	S2C_COMBAT_OBJECT_SPAWNED spawned{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, spawned) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	if (!Is_PresentationRevisionAvailable(spawned.PinnedDefinitionRevision))
	{
		Record_PresentationIsolation(spawned.PinnedDefinitionRevision, "Combat-object spawn");
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::COMBAT_OBJECT_SPAWNED;
	event.CombatObjectSpawned = std::move(spawned);
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// Read_Message(reader, presentation) 검사를 통과하지 못한 경우 또는 0 값이 reader.Get_RemainingSize()와 다른 경우 이 단계에서 반환한다. 입력 reader와 presentation를 Read_Message에 전달한다.
void CNetworkManager::Handle_CombatObjectPresentationEvent(LostArk::Shared::CPacketReader& reader)
{
	S2C_COMBAT_OBJECT_PRESENTATION_EVENT presentation{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, presentation) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	if (!Is_PresentationRevisionAvailable(presentation.PinnedDefinitionRevision))
	{
		Record_PresentationIsolation(presentation.PinnedDefinitionRevision, "Combat-object presentation event");
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::COMBAT_OBJECT_PRESENTATION;
	event.CombatObjectPresentation = std::move(presentation);
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 S2C_WORLD_ENTITY_DESPAWNED를 읽어 WORLD_ENTITY_DESPAWNED 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_WorldEntityDespawned(LostArk::Shared::CPacketReader& reader)
{
	S2C_WORLD_ENTITY_DESPAWNED despawned{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, despawned) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::WORLD_ENTITY_DESPAWNED;
	event.WorldEntityDespawned = despawned;
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 S2C_COMBAT_OBJECT_DESPAWNED를 읽어 COMBAT_OBJECT_DESPAWNED 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_CombatObjectDespawned(LostArk::Shared::CPacketReader& reader)
{
	S2C_COMBAT_OBJECT_DESPAWNED despawned{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, despawned) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::COMBAT_OBJECT_DESPAWNED;
	event.CombatObjectDespawned = despawned;
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 S2C_WORLD_SEQUENCE_PLAY를 읽어 WORLD_SEQUENCE_PLAY 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_WorldSequencePlay(LostArk::Shared::CPacketReader& reader)
{
	S2C_WORLD_SEQUENCE_PLAY play{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, play) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::WORLD_SEQUENCE_PLAY;
	event.WorldSequencePlay = std::move(play);
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 S2C_INTERACT_PROMPT를 읽어 INTERACT_PROMPT 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_InteractPrompt(LostArk::Shared::CPacketReader& reader)
{
	S2C_INTERACT_PROMPT prompt{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, prompt) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::INTERACT_PROMPT;
	event.InteractPrompt = std::move(prompt);
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 S2C_WORLD_SNAPSHOT를 읽어 WORLD_SNAPSHOT 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_WorldSnapshot(LostArk::Shared::CPacketReader& reader)
{
	// 월드 표본을 디코딩한 뒤 승인된 월드 ID와 활성 gameplay revision을 검사한다. 유효한 표본만 복제 큐에 넣는다.
	S2C_WORLD_SNAPSHOT snapshot{};

	if (!Read_Message(reader, snapshot) || 0 != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_WORLD_SNAPSHOT,
			"S2C_WORLD_SNAPSHOT payload decode or trailing-byte validation failed.");
		return;
	}

	if (snapshot.eWorldId != m_eWorldId)
	{
		const string detail = "S2C_WORLD_SNAPSHOT world mismatch: expected " +
							  std::to_string(static_cast<uint16_t>(m_eWorldId)) + ", received " +
							  std::to_string(static_cast<uint16_t>(snapshot.eWorldId)) + ".";

		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
			PACKET_TYPE::S2C_WORLD_SNAPSHOT,
			detail);
		return;
	}

	if (snapshot.ActiveGameplayRevision != m_GameplayRevisionState.ServerActiveRevision)
	{
		const string expected = Format_GameplayDataRevision(m_GameplayRevisionState.ServerActiveRevision);
		const string received = Format_GameplayDataRevision(snapshot.ActiveGameplayRevision);
		const string detail = "S2C_WORLD_SNAPSHOT active gameplay revision mismatch: expected " +
							  (expected.empty() ? string{"INVALID"} : expected) + ", received " +
							  (received.empty() ? string{"INVALID"} : received) + ".";

		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
			PACKET_TYPE::S2C_WORLD_SNAPSHOT,
			detail);
		return;
	}

	m_SessionDiagnostic.Record_ServerTick(snapshot.iServerTick);
	Record_WorldRevisionSet(snapshot.ActiveGameplayRevision, snapshot.RequiredPinnedGameplayRevisions);
	vector<NET_ENTITY_ID> isolatedEntityIds;

	// 판단 1. isolatedEntityIds에 넣을 값은 snapshot.Entities의 각 항목에서 가져온다.
	for (const WORLD_ENTITY_SNAPSHOT& entity : snapshot.Entities)
	{
		if (!Is_AnnouncedWorldRevision(entity.PinnedDefinitionRevision))
		{
			const string revision = Format_GameplayDataRevision(entity.PinnedDefinitionRevision);

			Fail_Protocol(
				WSAEINVAL,
				SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
				PACKET_TYPE::S2C_WORLD_SNAPSHOT,
				"World entity " + std::to_string(entity.iNetEntityId) + " referenced unannounced pinned revision " +
					(revision.empty() ? string{"INVALID"} : revision) + ".");
			return;
		}

		if (!Is_PresentationRevisionAvailable(entity.PinnedDefinitionRevision))
		{
			isolatedEntityIds.push_back(entity.iNetEntityId);
			Record_PresentationIsolation(entity.PinnedDefinitionRevision, "World-entity occurrence");
		}
	}

	// 판단 2. 표현을 준비하지 못한 개체도 서버의 행은 보존한다. CClientReplication이 개체별 표현을 보완하고 발탄 HUD의 실제 전투 값은 계속 갱신한다.
	// 정확한 표현 세대 없이는 복원할 수 없는 전투 객체 occurrence와 보스 일회성 표현 사건은 아래 단계에서 걸러낸다.
	for (const COMBAT_OBJECT_SNAPSHOT& object : snapshot.CombatObjects)
	{
		if (!Is_AnnouncedWorldRevision(object.PinnedDefinitionRevision))
		{
			const string revision = Format_GameplayDataRevision(object.PinnedDefinitionRevision);

			Fail_Protocol(
				WSAEINVAL,
				SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
				PACKET_TYPE::S2C_WORLD_SNAPSHOT,
				"Combat object " + std::to_string(object.iCombatObjectId) + " from entity " +
					std::to_string(object.iSourceNetEntityId) + " referenced unannounced pinned revision " +
					(revision.empty() ? string{"INVALID"} : revision) + ".");
			return;
		}

		if (!Is_PresentationRevisionAvailable(object.PinnedDefinitionRevision))
		{
			Record_PresentationIsolation(object.PinnedDefinitionRevision, "Combat-object occurrence");
		}
	}

	snapshot.CombatObjects.erase(
		std::remove_if(
			snapshot.CombatObjects.begin(),
			snapshot.CombatObjects.end(),
			[this](const COMBAT_OBJECT_SNAPSHOT& object)
			{
				return !Is_PresentationRevisionAvailable(object.PinnedDefinitionRevision);
			}),
		snapshot.CombatObjects.end());

	if (!isolatedEntityIds.empty())
	{
		snapshot.BossCombatEvents.erase(
			std::remove_if(
				snapshot.BossCombatEvents.begin(),
				snapshot.BossCombatEvents.end(),
				[&isolatedEntityIds](const BOSS_COMBAT_EVENT& event)
				{
					return isolatedEntityIds.end() !=
						   std::find(isolatedEntityIds.begin(), isolatedEntityIds.end(), event.iBossNetEntityId);
				}),
			snapshot.BossCombatEvents.end());
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::WORLD_SNAPSHOT;
	event.WorldSnapshot = std::move(snapshot);
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// S2C_WORLD_DESTRUCTION_FULL_SYNC 본문을 reader에서 읽는다. 디코딩 실패나 뒤에 남은 바이트는 프로토콜 오류로 처리한다.
void CNetworkManager::Handle_WorldDestructionFullSync(LostArk::Shared::CPacketReader& reader)
{
	S2C_WORLD_DESTRUCTION_FULL_SYNC sync{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, sync) || 0 != reader.Get_RemainingSize() || WORLD_ID::VALTAN_ARENA != m_eWorldId)
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::WORLD_DESTRUCTION_FULL_SYNC;
	event.WorldDestructionFullSync = std::move(sync);
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// S2C_ENCOUNTER_PROP_SYNC 본문을 reader에서 읽는다. 디코딩 실패나 뒤에 남은 바이트는 프로토콜 오류로 처리한다.
void CNetworkManager::Handle_EncounterPropSync(LostArk::Shared::CPacketReader& reader)
{
	S2C_ENCOUNTER_PROP_SYNC sync{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, sync) || 0 != reader.Get_RemainingSize() || WORLD_ID::VALTAN_ARENA != m_eWorldId)
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::ENCOUNTER_PROP_SYNC;
	event.EncounterPropSync = std::move(sync);
	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// S2C_WORLD_DESTRUCTION_DELTA 본문을 reader에서 읽는다. 디코딩 실패나 뒤에 남은 바이트는 프로토콜 오류로 처리한다.
void CNetworkManager::Handle_WorldDestructionDelta(LostArk::Shared::CPacketReader& reader)
{
	S2C_WORLD_DESTRUCTION_DELTA delta{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, delta) || 0 != reader.Get_RemainingSize() || WORLD_ID::VALTAN_ARENA != m_eWorldId)
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::WORLD_DESTRUCTION_DELTA;
	event.WorldDestructionDelta = std::move(delta);
	Enqueue_ReplicationEvent(std::move(event));
}
