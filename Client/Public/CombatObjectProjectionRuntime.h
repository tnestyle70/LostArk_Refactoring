#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

enum class COMBAT_OBJECT_PRESENTATION_KIND : uint8_t
{
	NONE,
	EFFECT_V1_WORLD_ROOT,
	EFFECT_V2_GROUP,
	EFFECT_V1_LEVEL_ROOT,
	KOUKU_TARGETED_GROUP
};

// CCombatObjectProjectionRuntime::Apply_Spawn에서 지역 선언에 쓰고, ClientReplication_WaterGun.cpp의 CClientReplication::Spawn_WaterGunProjectile에서 매개변수로 받는다.
struct COMBAT_OBJECT_PRESENTATION_HANDLE final
{
	// 대표 호출 위치 · CCombatObjectProjectionRuntime::Reset
	// COMBAT_OBJECT_PRESENTATION_KIND::NONE 값이 eKind와 다른 경우 그리고 0u 값이 iValue와 다른 경우 true를 반환한다.
	bool_t Is_Valid() const
	{
		return COMBAT_OBJECT_PRESENTATION_KIND::NONE != eKind && 0u != iValue;
	}
	// 대표 호출 위치 · CCombatObjectProjectionRuntime::Apply_Spawn
	// 전투 오브젝트 표현 값의 종류를 NONE으로, 숫자 값을 0으로 되돌려 이전 표현 상태를 비운다.
	void Reset()
	{
		eKind = COMBAT_OBJECT_PRESENTATION_KIND::NONE;
		iValue = 0u;
	}
	// COMBAT_OBJECT_PRESENTATION_HANDLE의 eKind·iValue 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const COMBAT_OBJECT_PRESENTATION_HANDLE&) const = default;
	COMBAT_OBJECT_PRESENTATION_KIND eKind = COMBAT_OBJECT_PRESENTATION_KIND::NONE;
	uint64_t iValue = 0u;
};

// ClientReplication.cpp의 CClientReplication::Apply_CombatObjectSpawn에서 지역 선언에 쓰고, CClientReplication::Draw_CombatObjectHitAreaDebug에서 매개변수로 받는다.
struct COMBAT_OBJECT_PROJECTION_RECORD final
{
	LostArk::Shared::COMBAT_OBJECT_ID iCombatObjectId = LostArk::Shared::INVALID_COMBAT_OBJECT_ID;
	LostArk::Shared::NET_ENTITY_ID iSourceNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	uint32_t iSpawnTick = 0u;
	uint32_t iLastSpawnServerTick = 0u;
	uint32_t iNextPresentationRetryTick = 0u;
	uint8_t iPresentationAttemptCount = 0u;
	string strCombatObjectArchetypeId;
	string strClientVisualId;
	float fUniformScale = 1.f;
	LostArk::Shared::COMBAT_OBJECT_SNAPSHOT Snapshot{};
	COMBAT_OBJECT_PRESENTATION_HANDLE PresentationHandle;
	// A terminal hit ends only this visual; snapshots must not respawn it.
	bool_t bPresentationCompleted = false;
};

class CCombatObjectProjectionRuntime final
{
public:
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectSpawn
	// m_Records에 staged.iCombatObjectId를 첫 인자로 넘겨 항목을 생성한다. 입력 message와 presentationHandle, presentationStatus를 sink.Spawn에 전달한다. sink가 해당 처리를 맡는다.
	template <typename TPresentationSink>
	bool_t Apply_Spawn(
		const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& message, TPresentationSink& sink, string& outStatus)
	{
		COMBAT_OBJECT_PROJECTION_RECORD staged;
		bool_t isDuplicate = false;
		if (!Stage_Spawn(message, staged, isDuplicate, outStatus))
		{
			return false;
		}
		// 판단 1. 같은 생성 메시지가 다시 도착해도 표현 객체가 하나 더 생기면 안 된다. 준비 단계에서 확인한 중복은 실제 Spawn 호출 전에 처리한다.
		if (isDuplicate)
		{
			outStatus = "Ignored duplicate combat-object spawn";
			return true;
		}

		string presentationStatus;
		COMBAT_OBJECT_PRESENTATION_HANDLE presentationHandle;
		if (!sink.Spawn(message, presentationHandle, presentationStatus) || !presentationHandle.Is_Valid())
		{
			presentationHandle.Reset();
			staged.iPresentationAttemptCount = 1u;
			staged.iNextPresentationRetryTick = Next_RetryTick(message.iServerTick);
			outStatus = presentationStatus.empty() ? "Combat-object visual admission failed; logical state was kept"
												   : presentationStatus;
		}
		else
		{
			staged.iPresentationAttemptCount = 1u;
			outStatus = "Applied combat-object spawn";
		}
		staged.PresentationHandle = presentationHandle;
		m_Records.emplace(staged.iCombatObjectId, std::move(staged));
		return true;
	}

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (serverTick에 snapshot.iServerTick 전달)
	// 0u 값이 serverTick와 같은 경우 false를 반환한다. 입력 objects와 orderedIds, outStatus를 Stage_Snapshot에 전달한다.
	template <typename TPresentationSink>
	bool_t Apply_Snapshot(
		const uint32_t serverTick,
		const vector<LostArk::Shared::COMBAT_OBJECT_SNAPSHOT>& objects,
		TPresentationSink& sink,
		string& outStatus)
	{
		if (0u == serverTick)
		{
			outStatus = "Combat-object full snapshot has no Server tick";
			return false;
		}
		vector<LostArk::Shared::COMBAT_OBJECT_ID> orderedIds;
		if (!Stage_Snapshot(objects, orderedIds, outStatus))
		{
			return false;
		}

		bool_t presentationSucceeded = true;
		for (size_t index = 0u; index < orderedIds.size(); ++index)
		{
			auto record = m_Records.find(orderedIds[index]);
			if (record->second.bPresentationCompleted)
			{
				record->second.Snapshot = objects[index];
				continue;
			}
			if (!record->second.PresentationHandle.Is_Valid() && record->second.iPresentationAttemptCount < 3u &&
				Has_ReachedTick(serverTick, record->second.iNextPresentationRetryTick))
			{
				LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED retry{};
				retry.iCombatObjectId = record->second.iCombatObjectId;
				retry.iSourceNetEntityId = record->second.iSourceNetEntityId;
				retry.iSpawnTick = record->second.iSpawnTick;
				retry.iServerTick = serverTick;
				retry.strCombatObjectArchetypeId = record->second.strCombatObjectArchetypeId;
				retry.strClientVisualId = record->second.strClientVisualId;
				retry.fPositionX = objects[index].fPositionX;
				retry.fPositionY = objects[index].fPositionY;
				retry.fPositionZ = objects[index].fPositionZ;
				retry.fYawDegrees = objects[index].fYawDegrees;
				retry.fUniformScale = record->second.fUniformScale;
				retry.PinnedDefinitionRevision = record->second.Snapshot.PinnedDefinitionRevision;
				string retryStatus;
				COMBAT_OBJECT_PRESENTATION_HANDLE retryHandle;
				++record->second.iPresentationAttemptCount;
				// 판단 1. sink.Spawn(retry, retryHandle, retryStatus) && retryHandle.Is_Valid()에 따라 실행 대상이 갈린다. 이 조건이면
				// record->second.PresentationHandle 갱신을 수행하고 반대쪽은 record->second.iNextPresentationRetryTick 갱신을
				// 수행한다.
				if (sink.Spawn(retry, retryHandle, retryStatus) && retryHandle.Is_Valid())
				{
					record->second.PresentationHandle = retryHandle;
				}
				else
				{
					record->second.iNextPresentationRetryTick = Next_RetryTick(serverTick);
					presentationSucceeded = false;
				}
			}
			if (record->second.PresentationHandle.Is_Valid() &&
				!sink.Update(record->second.PresentationHandle, objects[index]))
			{
				sink.Stop(record->second.PresentationHandle);
				record->second.PresentationHandle.Reset();
				record->second.iNextPresentationRetryTick = Next_RetryTick(serverTick);
				presentationSucceeded = false;
			}
			record->second.Snapshot = objects[index];
		}
		outStatus = presentationSucceeded ? "Applied full combat-object snapshot"
										  : "Combat-object root update failed; logical state was kept";
		return true;
	}

	// 대표 호출 위치 · ClientReplication_WaterGun.cpp의 CClientReplication::Apply_WaterGunImpact (combatObjectId에 event.iCombatObjectId 전달)
	// 전투 오브젝트의 유효한 표현 핸들을 한 번 정지·해제하고 완료 상태를 남긴다. 없는 ID나 이미 완료된 항목은 건너뛴다.
	template <typename TPresentationSink>
	void Complete_Presentation(const LostArk::Shared::COMBAT_OBJECT_ID combatObjectId, TPresentationSink& sink)
	{
		const auto record = m_Records.find(combatObjectId);
		if (record == m_Records.end() || record->second.bPresentationCompleted)
		{
			return;
		}
		if (record->second.PresentationHandle.Is_Valid())
		{
			sink.Stop(record->second.PresentationHandle);
		}
		record->second.PresentationHandle.Reset();
		record->second.bPresentationCompleted = true;
	}

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectDespawn (반환값을 applied에 저장)
	// message.iCombatObjectId 값이 LostArk::Shared::INVALID_COMBAT_OBJECT_ID와 같은 경우 false를 반환한다. m_Records에서 record에 해당하는 항목을 제거한다.
	template <typename TPresentationSink>
	bool_t Apply_Despawn(
		const LostArk::Shared::S2C_COMBAT_OBJECT_DESPAWNED& message, TPresentationSink& sink, string& outStatus)
	{
		if (message.iCombatObjectId == LostArk::Shared::INVALID_COMBAT_OBJECT_ID)
		{
			outStatus = "Combat-object despawn has no stable ID";
			return false;
		}
		const auto record = m_Records.find(message.iCombatObjectId);
		// 판단 1. m_Records의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 true를 반환한다.
		if (record == m_Records.end())
		{
			outStatus = "Ignored duplicate combat-object despawn";
			return true;
		}
		/* A Server despawn (lifetimeMs) ends only the authoritative root pose. The
		   presentation keeps its authored stop policy through Release, so a V1
		   world-root Effect that outlives lifetimeMs completes on its own clock.
		   Remove_Source and Reset still Stop because their owner or world is gone. */
		if (record->second.PresentationHandle.Is_Valid())
		{
			sink.Release(record->second.PresentationHandle);
		}
		m_Records.erase(record);
		outStatus = "Applied combat-object despawn";
		return true;
	}

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntityDespawn (sourceNetEntityId에 despawned.iNetEntityId 전달)
	// sourceNetEntityId가 일치하는 표현을 정지한 뒤 추적 레코드를 제거한다. 제거한 항목 수를 반환한다.
	template <typename TPresentationSink>
	size_t Remove_Source(const LostArk::Shared::NET_ENTITY_ID sourceNetEntityId, TPresentationSink& sink)
	{
		size_t removed = 0u;
		// 판단 1. m_Records에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 record에 이어 받는다.
		for (auto record = m_Records.begin(); record != m_Records.end();)
		{
			// 판단 1-1. 이번 순회가 찾는 엔티티 ID는 sourceNetEntityId다. record->second.iSourceNetEntityId가 다른 항목에는 같은 처리를
			// 적용하지 않는다.
			if (record->second.iSourceNetEntityId != sourceNetEntityId)
			{
				++record;
				continue;
			}
			if (record->second.PresentationHandle.Is_Valid())
			{
				sink.Stop(record->second.PresentationHandle);
			}
			record = m_Records.erase(record);
			++removed;
		}
		return removed;
	}

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	// m_Records에 보관한 항목을 비운다.
	template <typename TPresentationSink> void Reset(TPresentationSink& sink)
	{
		for (const auto& [id, record] : m_Records)
		{
			(void)id;
			if (record.PresentationHandle.Is_Valid())
			{
				sink.Stop(record.PresentationHandle);
			}
		}
		m_Records.clear();
	}

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Draw_CombatObjectHitAreaDebug
	// m_Records의 원소 수를 반환한다.
	size_t Get_Count() const
	{
		return m_Records.size();
	}
	// 대표 호출 위치 · ClientReplication_WaterGun.cpp의 CClientReplication::Apply_WaterGunImpact (combatObjectId에 event.iCombatObjectId 전달)
	const COMBAT_OBJECT_PROJECTION_RECORD* Find(LostArk::Shared::COMBAT_OBJECT_ID combatObjectId) const;
#ifdef _DEBUG
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Draw_CombatObjectHitAreaDebug
	// 현재 투영 중인 전투 오브젝트의 레코드를 순회해 전달된 방문 함수에서 각각 확인하도록 한다.
	template <typename TVisitor> void Visit_Records(TVisitor&& Visitor) const
	{
		for (const auto& [combatObjectId, record] : m_Records)
		{
			(void)combatObjectId;
			std::forward<TVisitor>(Visitor)(record);
		}
	}
#endif

private:
	// 대표 호출 위치 · CCombatObjectProjectionRuntime::Apply_Spawn (tick에 message.iServerTick 전달)
	// 0u 값이 next와 같은 경우 1u를 반환한다. 그 밖에는 next를 반환한다.
	static uint32_t Next_RetryTick(const uint32_t tick)
	{
		const uint32_t next = tick + 30u;
		return 0u == next ? 1u : next;
	}
	// 호출 위치 · CCombatObjectProjectionRuntime::Apply_Snapshot
	// 유효한 두 서버 틱의 차이를 부호 있는 값으로 해석해 대상 틱에 도달하거나 지났는지 판단한다.
	static bool_t Has_ReachedTick(const uint32_t candidate, const uint32_t target)
	{
		return 0u != candidate && 0u != target && static_cast<int32_t>(candidate - target) >= 0;
	}
	// 호출 위치 · CCombatObjectProjectionRuntime::Apply_Spawn
	bool_t Stage_Spawn(
		const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& message,
		COMBAT_OBJECT_PROJECTION_RECORD& outRecord,
		bool_t& outIsDuplicate,
		string& outStatus) const;
	// 호출 위치 · CCombatObjectProjectionRuntime::Apply_Snapshot
	bool_t Stage_Snapshot(
		const vector<LostArk::Shared::COMBAT_OBJECT_SNAPSHOT>& objects,
		vector<LostArk::Shared::COMBAT_OBJECT_ID>& outOrderedIds,
		string& outStatus) const;

	unordered_map<LostArk::Shared::COMBAT_OBJECT_ID, COMBAT_OBJECT_PROJECTION_RECORD> m_Records;
};

NS_END
