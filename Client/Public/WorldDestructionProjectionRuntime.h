#pragma once

#include "Client_Defines.h"
#include "DeployPropCatalog.h"
#include "Network/PacketMessages.h"
#include "WorldDestructionProjectionDocument.h"

NS_BEGIN(Client)

// CWorldDestructionProjectionRuntime::Apply_Full에서 지역 선언에 쓰는 형식이다.
struct WORLD_DESTRUCTION_PROJECTION_TRANSACTION final
{
	string strCombatRuntimeRevision;
	uint32_t iEncounterEpoch = 0u;
	uint32_t iServerTick = 0u;
	vector<pair<uint64_t, DEPLOY_PROP_STATE>> PlacementStates;
	vector<LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE> GroupStates;
	vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE> LiveEvents;
	uint64_t iLastEventSequence = 0u;
};

class CWorldDestructionProjectionRuntime final
{
public:
	// 호출 위치 · CWorldDestructionProjectionRuntime::Apply_Full
	bool_t Stage_Full(
		const CWorldDestructionProjectionDocument& document,
		const LostArk::Shared::S2C_WORLD_DESTRUCTION_FULL_SYNC& message,
		WORLD_DESTRUCTION_PROJECTION_TRANSACTION& outTransaction,
		string& outStatus) const;
	// 호출 위치 · CWorldDestructionProjectionRuntime::Apply_Delta
	bool_t Stage_Delta(
		const CWorldDestructionProjectionDocument& document,
		const LostArk::Shared::S2C_WORLD_DESTRUCTION_DELTA& message,
		WORLD_DESTRUCTION_PROJECTION_TRANSACTION& outTransaction,
		string& outStatus) const;
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Initialize
	void Reset();

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldDestructionFullSync
	// 월드 파괴 전체 동기화를 임시 트랜잭션에 준비하고 배치 상태 적용이 성공하면 커밋한다. 준비나 상태 적용에 실패하면 기존 투영 상태를 보존하고 이유를 전달한다.
	template <typename TStateSink>
	bool_t Apply_Full(
		const CWorldDestructionProjectionDocument& document,
		const LostArk::Shared::S2C_WORLD_DESTRUCTION_FULL_SYNC& message,
		TStateSink& stateSink,
		string& outStatus)
	{
		WORLD_DESTRUCTION_PROJECTION_TRANSACTION transaction;
		// 판단 1. Client::CClientReplication::Apply_WorldDestructionFullSync에서 이 반환값을 받으면 m_strPendingPresentationFailure 값을 갱신한다.
		if (!Stage_Full(document, message, transaction, outStatus))
		{
			return false;
		}
		if (!stateSink.Set_States(transaction.PlacementStates))
		{
			outStatus = "World destruction projection sink rolled back";
			return false;
		}
		Commit(std::move(transaction));
		outStatus = "Applied persistent world destruction full sync";
		return true;
	}

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldDestructionDelta
	// 파괴 증분을 검증하고 변경된 배치 상태를 적용한 뒤 커밋한다. 성공 시 요청한 호출부에 실시간 이벤트를 넘기며 중복 증분과 실제 반영을 상태 문구로 구분한다.
	template <typename TStateSink>
	bool_t Apply_Delta(
		const CWorldDestructionProjectionDocument& document,
		const LostArk::Shared::S2C_WORLD_DESTRUCTION_DELTA& message,
		TStateSink& stateSink,
		string& outStatus,
		vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE>* pOutLiveEvents = nullptr)
	{
		WORLD_DESTRUCTION_PROJECTION_TRANSACTION transaction;
		// 판단 1. Client::CClientReplication::Apply_WorldDestructionDelta에서 이 반환값을 받으면 m_strPendingPresentationFailure 값을 갱신한다.
		if (!Stage_Delta(document, message, transaction, outStatus))
		{
			return false;
		}
		if (!transaction.PlacementStates.empty() && !stateSink.Set_States(transaction.PlacementStates))
		{
			outStatus = "World destruction delta sink rolled back";
			return false;
		}
		const bool_t changed = !transaction.PlacementStates.empty();
		vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE> liveEvents = std::move(transaction.LiveEvents);
		Commit(std::move(transaction));
		if (nullptr != pOutLiveEvents)
		{
			*pOutLiveEvents = std::move(liveEvents);
		}
		outStatus = changed ? "Applied persistent world destruction delta"
							: "Ignored duplicate persistent world destruction delta";
		return true;
	}

	// 호출 위치 · ClientReplication.h의 CClientReplication::Is_WorldDestructionSynchronized
	// 현재 m_isSynchronized 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Synchronized() const
	{
		return m_isSynchronized;
	}
	// 소유 객체의 m_strCombatRuntimeRevision에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_CombatRuntimeRevision() const
	{
		return m_strCombatRuntimeRevision;
	}
	// 호출 위치 · ClientReplication.h의 CClientReplication::Get_WorldDestructionEncounterEpoch
	// 이 객체에 저장된 m_iEncounterEpoch 값을 반환한다.
	uint32_t Get_EncounterEpoch() const
	{
		return m_iEncounterEpoch;
	}
	// 호출 위치 · ClientReplication.h의 CClientReplication::Get_WorldDestructionServerTick
	// 이 객체에 저장된 m_iServerTick 값을 반환한다.
	uint32_t Get_ServerTick() const
	{
		return m_iServerTick;
	}
	// 이 객체에 저장된 m_iLastEventSequence 값을 반환한다.
	uint64_t Get_LastEventSequence() const
	{
		return m_iLastEventSequence;
	}
	// 소유 객체의 m_GroupStates에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 위치 · CClientReplication::Get_WorldDestructionGroupStates(ClientReplication.h).
	const vector<LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE>& Get_GroupStates() const
	{
		return m_GroupStates;
	}

private:
	// 대표 호출 위치 · CWorldDestructionProjectionRuntime::Apply_Full
	void Commit(WORLD_DESTRUCTION_PROJECTION_TRANSACTION transaction);

	string m_strCombatRuntimeRevision;
	uint32_t m_iEncounterEpoch = 0u;
	uint32_t m_iServerTick = 0u;
	uint64_t m_iLastEventSequence = 0u;
	vector<LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE> m_GroupStates;
	bool_t m_isSynchronized = false;
};

NS_END
