#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "Gameplay/WorldCollisionContract.h"
#include <cctype>
#include <cstdlib>
#include <new>
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

namespace ranges = std::ranges;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Update_ValtanStageMotion(GameRoom_ValtanSimulation.cpp), CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Apply_WorldDestructionStageEntry(const SERVER_WORLD_ENTITY& boss, const uint32_t serverTick)
{
	if (!m_WorldDestructionRuntime.Is_Initialized() || 0u == boss.iNetEntityId || 0u == boss.iPatternSequence ||
		boss.strPatternId.empty() || boss.strPatternStageId.empty() || boss.strActionId.empty())
	{
		return true;
	}

	WORLD_DESTRUCTION_ACTION_TUPLE action{};
	action.strPatternId = boss.strPatternId;
	action.strStageId = boss.strPatternStageId;
	action.strActionId = boss.strActionId;
	action.iStageIndex = boss.iPatternStageIndex;
	WORLD_DESTRUCTION_TRANSACTION transaction{};
	string status;
	const WORLD_DESTRUCTION_PREPARE_RESULT result =
		m_WorldDestructionRuntime
			.Prepare_StageTrigger(action, boss.iNetEntityId, boss.iPatternSequence, serverTick, transaction, status);

	if (WORLD_DESTRUCTION_PREPARE_RESULT::NO_MATCH == result ||
		WORLD_DESTRUCTION_PREPARE_RESULT::DUPLICATE_REQUEST == result ||
		WORLD_DESTRUCTION_PREPARE_RESULT::NO_CHANGE == result)
	{
		if (result != WORLD_DESTRUCTION_PREPARE_RESULT::NO_MATCH && action.strPatternId == "VALTAN_ARENA_BREAK_109" &&
			action.strStageId == "IMPACT")
		{
			Remove_RemainingWorldPickups(serverTick);
		}

		return true;
	}

	vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE> liveEvents;

	// 판단 1. 파괴 전이가 준비된 뒤 이 전이를 알릴 사건도 먼저 구성한다. 사건 구성에 실패하면 이 단계의 지형 변경을 확정하지 않는다.
	if (WORLD_DESTRUCTION_PREPARE_RESULT::READY == result &&
		!Build_WorldDestructionLiveEvents(transaction, boss, liveEvents, status))
	{
		m_strStatus = std::move(status);
		return false;
	}

	if (WORLD_DESTRUCTION_PREPARE_RESULT::READY != result ||
		!Commit_WorldDestructionTransaction(transaction, liveEvents, serverTick, status))
	{
		m_strStatus = std::move(status);
		return false;
	}

	if (!liveEvents.empty())
	{
		const uint64_t lastSequence = liveEvents.back().iEventSequence;

		m_iNextWorldDestructionEventSequence =
			(numeric_limits<uint64_t>::max)() == lastSequence ? 0u : lastSequence + 1u;
	}

	return true;
}

bool CGameRoom::Append_WallPair(
	auto& stagedPairs,
	map<string, size_t>& stagedIndexByGroupId,
	const uint32_t epoch,
	const uint32_t resetTick,
	const WORLD_DESTRUCTION_TRANSACTION& transaction)
{
	return Append_UniqueDestructionTransitions(transaction, epoch, resetTick, stagedPairs, stagedIndexByGroupId);
}

// 시험 시작에 필요한 벽 파괴 설정을 준비한다. 벽에 적용할 변화는 월드 파괴 transaction으로 모은다.
bool CGameRoom::Break_EveryWallForTest(const SERVER_WORLD_ENTITY& boss, const uint32_t resetTick, string& status)
{
	// CGameRoom::Break_EveryWallForTest에서 벽에 적용할 바인딩과 그에 대응하는 파괴 전이를 한 쌍으로 모은다.
	struct WALL_PAIR final
	{
		const string& Get_GroupId() const
		{
			return Transition.strGroupId;
		}
		WORLD_DESTRUCTION_BINDING_APPLICATION Application;
		WORLD_DESTRUCTION_STATE_TRANSITION Transition;
	};

	const WORLD_DESTRUCTION_DESCRIPTOR_GRAPH& graph = m_WorldDestructionBootstrap.Get_DescriptorGraph();
	const uint32_t epoch = m_WorldDestructionRuntime.Get_EncounterEpoch();
	vector<WALL_PAIR> stagedPairs;
	map<string, size_t> stagedIndexByGroupId;

	for (const WORLD_DESTRUCTION_BINDING_DESCRIPTOR& binding : graph.Bindings)
	{
		// 판단 1. 일반 벽은 충돌 접촉에 연결된 항목만 준비한다. 바깥 고리는 단계 진입 동작으로 별도 준비해 같은 시험에서 다른 발동 규칙을 보존한다.
		if (WORLD_DESTRUCTION_TRIGGER_KIND::COLLIDER_CONTACT != binding.eTriggerKind)
		{
			continue;
		}

		WORLD_DESTRUCTION_TRANSACTION contactTransaction{};

		if (WORLD_DESTRUCTION_PREPARE_RESULT::READY != m_WorldDestructionRuntime.Prepare_ContactTrigger(
														   binding.strImpactReceiverId,
														   boss.iNetEntityId,
														   resetTick,
														   resetTick,
														   contactTransaction,
														   status) ||
			!Append_WallPair(stagedPairs, stagedIndexByGroupId, epoch, resetTick, contactTransaction))
		{
			status = "Valtan test wall clear failed on an ordinary wall: " + status;
			return false;
		}
	}

	WORLD_DESTRUCTION_ACTION_TUPLE outerAction{};
	outerAction.strPatternId = FINAL_ARENA_PATTERN_ID;
	outerAction.strStageId = FINAL_ARENA_STAGE_ID;
	outerAction.strActionId = FINAL_ARENA_ACTION_ID;
	outerAction.iStageIndex = 2u;
	WORLD_DESTRUCTION_TRANSACTION outerTransaction{};
	const uint32_t outerPatternSequence =
		(numeric_limits<uint32_t>::max)() == boss.iPatternSequence ? 1u : boss.iPatternSequence + 1u;

	if (WORLD_DESTRUCTION_PREPARE_RESULT::READY != m_WorldDestructionRuntime.Prepare_StageTrigger(
													   outerAction,
													   boss.iNetEntityId,
													   outerPatternSequence,
													   resetTick,
													   outerTransaction,
													   status) ||
		!Append_WallPair(stagedPairs, stagedIndexByGroupId, epoch, resetTick, outerTransaction))
	{
		status = "Valtan test wall clear failed on the outer ring: " + status;
		return false;
	}

	std::ranges::sort(stagedPairs, {}, &WALL_PAIR::Get_GroupId);
	WORLD_DESTRUCTION_TRANSACTION wallTransaction{};
	wallTransaction.iEncounterEpoch = epoch;
	wallTransaction.iRequestTick = resetTick;

	for (WALL_PAIR& pair : stagedPairs)
	{
		wallTransaction.BindingApplications.push_back(std::move(pair.Application));
		wallTransaction.Transitions.push_back(std::move(pair.Transition));
	}

	return Commit_WorldDestructionTransaction(wallTransaction, {}, resetTick, status);
}

// 검사 호출 · CServerGameplayContractRunner::Run_ValtanDash(ServerGameplayContractTests_ValtanDash.cpp)
void CGameRoom::Resolve_NavigableStep(
	const CServerNavigation& navigation,
	const float fromX,
	const float fromZ,
	const float targetX,
	const float targetZ,
	float& outX,
	float& outZ)
{
	// 판단 1. 시작점이 유효한 보행 셀이면 경로를 표본 단위로 검사한다. 맵이 없거나 시작점이 이미 밖이면 표본을 적용할 기준이 없어 요청한 목표 좌표를 그대로 돌려준다.
	if (!navigation.Is_Loaded() || !navigation.Is_PointWalkableExact(fromX, fromZ))
	{
		outX = targetX;
		outZ = targetZ;
		return;
	}

	/* 가장 빠른 저작 돌진에서도 여덟 지점으로 나눈 전진 간격이
	   내비게이션 한 칸보다 짧다. 긴 보폭 전체를 되돌리지 않고 벽면
	   가까이에서 멈출 수 있다. */
	constexpr uint32_t SAMPLE_COUNT = 8u;
	float reachedX = fromX;
	float reachedZ = fromZ;

	for (uint32_t sample = 1u; sample <= SAMPLE_COUNT; ++sample)
	{
		const float ratio = static_cast<float>(sample) / static_cast<float>(SAMPLE_COUNT);
		const float sampleX = fromX + (targetX - fromX) * ratio;
		const float sampleZ = fromZ + (targetZ - fromZ) * ratio;

		if (!navigation.Is_PointWalkableExact(sampleX, sampleZ))
		{
			break;
		}

		reachedX = sampleX;
		reachedZ = sampleZ;
	}

	outX = reachedX;
	outZ = reachedZ;
}

// 호출 · CGameRoom::CGameRoom(GameRoom.cpp)
bool CGameRoom::Initialize_WorldPickups()
{
	vector<WORLD_PICKUP_DESCRIPTOR> descriptors;

	if (!Load_ValtanWorldPickups(descriptors, m_strStatus))
	{
		return false;
	}

	vector<WORLD_PICKUP_RUNTIME> staged;

	for (const WORLD_PICKUP_DESCRIPTOR& descriptor : descriptors)
	{
		WORLD_DESTRUCTION_GROUP_STATE wall{};
		SERVER_NAV_POINT landing{};

		// 판단 1. 각 픽업은 대응하는 벽 상태와 걸을 수 있는 착지 위치가 모두 있어야 한다. 둘 중 하나가 빠지면 해당 지점의 픽업을 초기 상태로 확정할 수 없다.
		if (!m_WorldDestructionRuntime.Find_GroupState(descriptor.strWallGroupId, wall) ||
			!m_ServerNavigation.Is_PointWalkableExact(descriptor.fLandingX, descriptor.fLandingZ) ||
			!m_ServerNavigation.Sample_Position(descriptor.fLandingX, descriptor.fLandingZ, landing) ||
			std::fabs(landing.y - descriptor.fLandingY) > 1.5f)
		{
			m_strStatus = "World pickup wall or navigation landing is invalid: " + descriptor.strPlacementId;
			return false;
		}

		WORLD_PICKUP_RUNTIME pickup{};
		pickup.Descriptor = descriptor;
		staged.push_back(std::move(pickup));
	}

	m_WorldPickups = std::move(staged);
	Reset_WorldPickups(1u);

	return true;
}

// 주요 호출 · CGameRoom::Apply_WorldPickupDestruction, CGameRoom::Initialize_WorldPickups
void CGameRoom::Reset_WorldPickups(const uint32_t serverTick)
{
	m_iWorldPickupEncounterEpoch = m_WorldDestructionRuntime.Get_EncounterEpoch();

	for (WORLD_PICKUP_RUNTIME& pickup : m_WorldPickups)
	{
		pickup.Snapshot = {};
		pickup.Snapshot.strPlacementId = pickup.Descriptor.strPlacementId;
		pickup.Snapshot.fPositionX = pickup.Descriptor.fStartX;
		pickup.Snapshot.fPositionY = pickup.Descriptor.fStartY;
		pickup.Snapshot.fPositionZ = pickup.Descriptor.fStartZ;
		pickup.Snapshot.iStateStartTick = serverTick == 0u ? 1u : serverTick;
	}

	for (auto& [playerId, player] : m_Players)
	{
		(void)playerId;
		player.bRonaunGuard = false;
		player.iRonaunGrantTick = 0u;
	}
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp), CGameRoom::Update_PlayersAndCombatObjects(GameRoom_FixedTick.cpp)
void CGameRoom::Update_WorldPickups(const uint32_t serverTick, const bool allowCollection)
{
	// 판단 1. 발탄 조우 세대가 바뀌면 이전 전투의 획득물 장부를 비운다. 같은 배치 ID의 새 보상과 앞선 실행의 획득 상태를 섞지 않는다.
	if (m_eWorldId == WORLD_ID::VALTAN_ARENA &&
		m_iWorldPickupEncounterEpoch != m_WorldDestructionRuntime.Get_EncounterEpoch())
	{
		Reset_WorldPickups(serverTick);
	}

	for (auto& [playerId, player] : m_Players)
	{
		(void)playerId;

		if (m_eWorldId != WORLD_ID::VALTAN_ARENA || player.iCurrentHp == 0u ||
			player.eAction == PLAYER_ACTION_STATE::DEAD || player.Is_Guide())
		{
			player.bRonaunGuard = false;
			player.iRonaunGrantTick = 0u;
		}
	}

	if (m_eWorldId != WORLD_ID::VALTAN_ARENA || !allowCollection)
	{
		return;
	}

	for (WORLD_PICKUP_RUNTIME& pickup : m_WorldPickups)
	{
		const auto& descriptor = pickup.Descriptor;
		auto& snapshot = pickup.Snapshot;

		// 판단 2. 낙하 픽업은 시작 틱이 아직 오지 않았으면 대기한다. 도달한 뒤에만 경과 틱으로 낙하와 착지 상태를 진행한다.
		if (snapshot.eState == WORLD_PICKUP_STATE::FALLING)
		{
			if (static_cast<int32_t>(serverTick - snapshot.iStateStartTick) < 0)
			{
				continue;
			}

			const uint32_t elapsed = serverTick - snapshot.iStateStartTick;
			const float t = (std::min)(1.f, static_cast<float>(elapsed) / descriptor.iFallDurationTicks);
			snapshot.fPositionX = descriptor.fStartX + (descriptor.fLandingX - descriptor.fStartX) * t;
			snapshot.fPositionY = descriptor.fStartY + (descriptor.fLandingY - descriptor.fStartY) * t;
			snapshot.fPositionZ = descriptor.fStartZ + (descriptor.fLandingZ - descriptor.fStartZ) * t;

			if (elapsed < descriptor.iFallDurationTicks)
			{
				continue;
			}

			snapshot.eState = WORLD_PICKUP_STATE::GROUNDED;
			snapshot.iStateStartTick = serverTick == 0u ? 1u : serverTick;
		}

		if (snapshot.eState != WORLD_PICKUP_STATE::GROUNDED)
		{
			continue;
		}

		SERVER_NAV_POINT ground{};

		if (!m_ServerNavigation.Is_PointWalkableExact(descriptor.fLandingX, descriptor.fLandingZ) ||
			!m_ServerNavigation.Sample_Position(descriptor.fLandingX, descriptor.fLandingZ, ground) ||
			std::fabs(ground.y - descriptor.fLandingY) > 1.5f)
		{
			snapshot.eState = WORLD_PICKUP_STATE::REMOVED;
			snapshot.iStateStartTick = serverTick == 0u ? 1u : serverTick;
			continue;
		}

		for (auto& [playerId, player] : m_Players)
		{
			(void)playerId;

			if (player.Is_Guide() || player.bRonaunGuard || player.iCurrentHp == 0u || !player.isCombatReady ||
				player.eAction == PLAYER_ACTION_STATE::DEAD || player.eAction == PLAYER_ACTION_STATE::FALLING ||
				player.eAction == PLAYER_ACTION_STATE::GRABBED || player.bKnockbackBallistic ||
				!std::isfinite(player.fPositionX) || !std::isfinite(player.fPositionY) ||
				!std::isfinite(player.fPositionZ))
			{
				continue;
			}

			// 높이를 포함한 서버 플레이어 AABB와 구의 겹침을 검사한다.
			const float dx =
				(std::max)(0.f,
						   std::fabs(player.fPositionX - snapshot.fPositionX) - WorldCollision::PLAYER_HALF_EXTENT_X);
			const float dy =
				(std::max)(0.f,
						   std::fabs(player.fPositionY + WorldCollision::PLAYER_CENTER_OFFSET_Y - snapshot.fPositionY) -
							   WorldCollision::PLAYER_HALF_EXTENT_Y);
			const float dz =
				(std::max)(0.f,
						   std::fabs(player.fPositionZ - snapshot.fPositionZ) - WorldCollision::PLAYER_HALF_EXTENT_Z);

			if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz) ||
				dx * dx + dy * dy + dz * dz > descriptor.fPickupRadiusM * descriptor.fPickupRadiusM)
			{
				continue;
			}

			player.bRonaunGuard = true;
			player.iRonaunGrantTick = serverTick == 0u ? 1u : serverTick;
			snapshot.eState = WORLD_PICKUP_STATE::COLLECTED;
			snapshot.iStateStartTick = player.iRonaunGrantTick;
			break;
		}
	}
}

// 호출 · CGameRoom::Commit_WorldDestructionTransaction
void CGameRoom::Apply_WorldPickupDestruction(
	const WORLD_DESTRUCTION_TRANSACTION& transaction, const uint32_t serverTick)
{
	using LostArk::Shared::WORLD_PICKUP_STATE;

	// 판단 1. 파괴 결과가 참조하는 경기장 세대와 획득물 장부의 세대가 달라졌으면 장부를 초기화한 뒤 새 파괴 바인딩을 적용한다.
	if (m_iWorldPickupEncounterEpoch != m_WorldDestructionRuntime.Get_EncounterEpoch())
	{
		Reset_WorldPickups(serverTick);
	}

	// 돌진도 같은 외벽 파괴 경로를 쓴다. 남은 획득물을 모두
	// 정리하는 시점은 저작된 전장 파괴 STAGE를 적용할 때다.
	const auto& bindings = m_WorldDestructionBootstrap.Get_DescriptorGraph().Bindings;

	for (const auto& application : transaction.BindingApplications)
	{
		auto binding = bindings.begin();

		for (; binding != bindings.end(); ++binding)
		{
			const auto& row = *binding;

			if (row.strBindingId == application.strBindingId)
			{
				break;
			}
		}

		if (binding != bindings.end() && application.eTriggerKind == WORLD_DESTRUCTION_TRIGGER_KIND::STAGE &&
			binding->strPatternId == "VALTAN_ARENA_BREAK_109" && binding->strStageId == "IMPACT")
		{
			Remove_RemainingWorldPickups(serverTick);
			return;
		}
	}

	for (const auto& transition : transaction.Transitions)
	{
		if (transition.ePreviousState != WORLD_DESTRUCTION_STATE::INTACT ||
			transition.eNextState == WORLD_DESTRUCTION_STATE::INTACT)
		{
			continue;
		}

		for (WORLD_PICKUP_RUNTIME& pickup : m_WorldPickups)
		{
			if (pickup.Descriptor.strWallGroupId != transition.strGroupId ||
				pickup.Snapshot.eState != WORLD_PICKUP_STATE::WALL)
			{
				continue;
			}

			pickup.Snapshot.eState = WORLD_PICKUP_STATE::FALLING;
			pickup.Snapshot.iStateStartTick = serverTick == 0u ? 1u : serverTick;
		}
	}
}

// 호출 · CGameRoom::Apply_WorldDestructionStageEntry, CGameRoom::Apply_WorldPickupDestruction
void CGameRoom::Remove_RemainingWorldPickups(const uint32_t serverTick)
{
	using LostArk::Shared::WORLD_PICKUP_STATE;

	for (WORLD_PICKUP_RUNTIME& pickup : m_WorldPickups)
	{
		if (pickup.Snapshot.eState == WORLD_PICKUP_STATE::COLLECTED ||
			pickup.Snapshot.eState == WORLD_PICKUP_STATE::REMOVED)
		{
			continue;
		}

		pickup.Snapshot.eState = WORLD_PICKUP_STATE::REMOVED;
		pickup.Snapshot.iStateStartTick = serverTick == 0u ? 1u : serverTick;
	}
}

// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Apply_WorldDestructionBodyContact(
	SERVER_WORLD_ENTITY& boss,
	const float previousX,
	const float previousY,
	const float previousZ,
	const uint32_t serverTick)
{
	if (!m_WorldDestructionRuntime.Is_Initialized() || 0u == boss.iNetEntityId || boss.fCollisionRadius <= 0.f ||
		0u == serverTick)
	{
		return true;
	}

	vector<string> contacts;

	m_ServerCollisionSystem.Collect_BossCircleContacts(
		previousX,
		previousY,
		previousZ,
		boss.fPositionX,
		boss.fPositionY,
		boss.fPositionZ,
		boss.fCollisionRadius,
		contacts);

	return Apply_WorldDestructionContacts(boss, contacts, serverTick);
}

// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Apply_WorldDestructionPatternHitContact(SERVER_WORLD_ENTITY& boss, const uint32_t serverTick)
{
	if (!m_WorldDestructionRuntime.Is_Initialized() || !boss.bPatternWallContact || 0u == boss.iNetEntityId ||
		boss.fCollisionRadius <= 0.f || 0u == serverTick)
	{
		return true;
	}

	vector<string> contacts;

	m_ServerCollisionSystem.Collect_BossPatternHitContacts(
		boss.ePatternHitShape,
		boss.fPositionX,
		boss.fPositionY,
		boss.fPositionZ,
		boss.fYawDegrees,
		boss.fCollisionRadius,
		boss.fPatternHitOuterRadius,
		boss.fPatternHitInnerRadius,
		boss.fPatternHitAngleDegrees,
		boss.fPatternHitLength,
		boss.fPatternHitHalfWidth,
		contacts);

	return Apply_WorldDestructionContacts(boss, contacts, serverTick);
}

// 주요 호출 · CGameRoom::Apply_WorldDestructionBodyContact, CGameRoom::Apply_WorldDestructionPatternHitContact
bool CGameRoom::Apply_WorldDestructionContacts(
	SERVER_WORLD_ENTITY& boss, const vector<string>& contactPlacementIds, const uint32_t serverTick)
{
	if (contactPlacementIds.empty())
	{
		return true;
	}

	for (const string& contactId : contactPlacementIds)
	{
		WORLD_DESTRUCTION_TRANSACTION transaction{};
		string status;

		/* 접촉 순번은 방 틱이다. 파괴가 시작된 벽은
		   NO_CHANGE를 돌려, 몸체가 계속 닿아도
		   틱마다 장부에 중복 기록하지 않는다. */
		const WORLD_DESTRUCTION_PREPARE_RESULT result =
			m_WorldDestructionRuntime
				.Prepare_ContactTrigger(contactId, boss.iNetEntityId, serverTick, serverTick, transaction, status);

		// 판단 1. 몸이나 무기가 벽과 닿았다고 매 틱 새 파괴 사건이 생기지는 않는다. 이번 접촉에서 준비된 전이만 사건과 지형 상태에 적용한다.
		if (WORLD_DESTRUCTION_PREPARE_RESULT::READY != result)
		{
			continue;
		}

		vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE> liveEvents;

		if (!Build_WorldDestructionLiveEvents(transaction, boss, liveEvents, status) ||
			!Commit_WorldDestructionTransaction(transaction, liveEvents, serverTick, status))
		{
			/* 몸이나 도끼가 닿는 동안 기하 접촉은
			   매 틱 발생한다. 거절은 해당 접촉에서
			   끝내고 방의 진행은 유지한다. */
			m_strStatus = std::move(status);
			continue;
		}

		if (!liveEvents.empty())
		{
			const uint64_t lastSequence = liveEvents.back().iEventSequence;

			m_iNextWorldDestructionEventSequence =
				(numeric_limits<uint64_t>::max)() == lastSequence ? lastSequence : lastSequence + 1u;
		}
	}

	return true;
}

// 호출 · CGameRoom::Update_ValtanStageMotion(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Apply_WorldDestructionImpact(
	SERVER_WORLD_ENTITY& boss, const string& receiverPlacementId, const uint32_t serverTick, bool& outTriggered)
{
	outTriggered = false;

	if (!m_WorldDestructionRuntime.Is_Initialized() || receiverPlacementId.empty() || 0u == boss.iNetEntityId ||
		0u == boss.iPatternSequence || boss.strPatternId.empty() || boss.strPatternStageId.empty() ||
		boss.strActionId.empty())
	{
		return true;
	}

	WORLD_DESTRUCTION_ACTION_TUPLE action{};
	action.strPatternId = boss.strPatternId;
	action.strStageId = boss.strPatternStageId;
	action.strActionId = boss.strActionId;
	action.iStageIndex = boss.iPatternStageIndex;
	WORLD_DESTRUCTION_TRANSACTION transaction{};
	string status;
	const WORLD_DESTRUCTION_PREPARE_RESULT result = m_WorldDestructionRuntime.Prepare_ImpactTrigger(
		action,
		receiverPlacementId,
		boss.iNetEntityId,
		boss.iPatternSequence,
		serverTick,
		transaction,
		status);

	if (WORLD_DESTRUCTION_PREPARE_RESULT::NO_MATCH == result ||
		WORLD_DESTRUCTION_PREPARE_RESULT::DUPLICATE_REQUEST == result ||
		WORLD_DESTRUCTION_PREPARE_RESULT::NO_CHANGE == result)
	{
		return true;
	}

	vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE> liveEvents;

	if (WORLD_DESTRUCTION_PREPARE_RESULT::READY != result ||
		!Build_WorldDestructionLiveEvents(transaction, boss, liveEvents, status) ||
		!Commit_WorldDestructionTransaction(transaction, liveEvents, serverTick, status))
	{
		m_strStatus = std::move(status);
		return false;
	}

	if (!liveEvents.empty())
	{
		const uint64_t lastSequence = liveEvents.back().iEventSequence;

		m_iNextWorldDestructionEventSequence =
			(numeric_limits<uint64_t>::max)() == lastSequence ? 0u : lastSequence + 1u;
	}

	// 판단 1. 벽 파괴 확정 뒤에 보스 패턴에 벽 접촉 결과를 전달한다. 이 전달이 실패하면 이미 반영된 지형 변경 단계와 구분되는 이유를 남긴다.
	if (!CBossCombatRuntime::Publish_PatternOutcome(boss, BOSS_PATTERN_STAGE_OUTCOME::WALL_CONTACT, serverTick))
	{
		m_strStatus = "Valtan impact could not publish WALL_CONTACT";
		return false;
	}

	outTriggered = true;

	return true;
}

// 주요 호출 · CGameRoom::Apply_WorldDestructionContacts, CGameRoom::Apply_WorldDestructionImpact
bool CGameRoom::Commit_WorldDestructionTransaction(
	const WORLD_DESTRUCTION_TRANSACTION& transaction,
	const vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE>& liveEvents,
	const uint32_t serverTick,
	string& status)
{
	vector<SERVER_COLLISION_STATE_CHANGE> collisionChanges;
	vector<SERVER_NAVIGATION_CONDITION_CHANGE> navigationChanges;

	Build_WorldDestructionStateChanges(transaction, collisionChanges, navigationChanges);

	SERVER_COLLISION_STATE_STAGE collisionStage{};
	SERVER_NAVIGATION_CONDITION_STAGE navigationStage{};

	if (!m_ServerCollisionSystem.Prepare_StateChanges(collisionChanges, collisionStage, status) ||
		!m_ServerNavigation.Prepare_ConditionChanges(navigationChanges, navigationStage, status) ||
		!m_WorldDestructionRuntime.Commit(transaction, status))
	{
		return false;
	}

	m_ServerCollisionSystem.Commit_StateChanges(std::move(collisionStage));
	m_ServerNavigation.Commit_ConditionChanges(std::move(navigationStage));
	Apply_WorldPickupDestruction(transaction, serverTick);

	if (!navigationChanges.empty())
	{
		Invalidate_DynamicNavigationPaths();
	}

	// 판단 1. 배치·충돌·이동 조건을 확정한 뒤 송신한 변화분이 실패할 수도 있다. 이때 실패 상태는 이미 바뀐 지형을 기준으로 기록된다.
	if (!Broadcast_WorldDestructionDelta(transaction.Transitions, liveEvents, serverTick))
	{
		status = "World destruction delta broadcast failed after commit";
		return false;
	}

	return true;
}

// 주요 호출 · CGameRoom::Commit_WorldDestructionTransaction, CGameRoom::Refresh_KoukuSupportSurfaces(GameRoom_KoukuTest.cpp)
void CGameRoom::Invalidate_DynamicNavigationPaths()
{
	for (auto& [playerId, player] : m_Players)
	{
		(void)playerId;
		player.MovePath.clear();
		player.iMovePathIndex = 0u;

		if (!player.hasMoveGoal)
		{
			continue;
		}

		// 판단 1. 옛 경로를 지운 뒤에도 목표가 있으면 달라진 지형에서 다시 탐색한다. 도달할 수 없으면 목표도 해제해 이전 경로로 걷지 않게 한다.
		if (!m_ServerNavigation.Find_Path(
				player.fPositionX,
				player.fPositionZ,
				player.fMoveGoalX,
				player.fMoveGoalZ,
				player.MovePath))
		{
			player.hasMoveGoal = false;
			continue;
		}

		const SERVER_NAV_POINT& goal = player.MovePath.back();
		player.fMoveGoalX = goal.x;
		player.fMoveGoalZ = goal.z;
	}

	for (SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		entity.MovePath.clear();
		entity.iMovePathIndex = 0u;
		entity.iNextPathReplanTick = m_iServerTick;
	}
}

// 주요 호출 · CGameRoom::Apply_WorldDestructionContacts, CGameRoom::Apply_WorldDestructionImpact
bool CGameRoom::Build_WorldDestructionLiveEvents(
	const WORLD_DESTRUCTION_TRANSACTION& transaction,
	const SERVER_WORLD_ENTITY& boss,
	vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE>& liveEvents,
	string& status) const
{
	liveEvents.clear();

	// 판단 1. 파괴 전환의 조우 세대와 이벤트 순번이 현재 경기장에 맞아야 실시간 연출을 만들 수 있다. 이전 실행의 벽 붕괴를 다시 방송하지 않는다.
	if (transaction.iEncounterEpoch != m_WorldDestructionRuntime.Get_EncounterEpoch() ||
		0u == transaction.iRequestTick || transaction.BindingApplications.size() != transaction.Transitions.size() ||
		0u == boss.iNetEntityId || !std::isfinite(boss.fPositionX) || !std::isfinite(boss.fPositionY) ||
		!std::isfinite(boss.fPositionZ) || !std::isfinite(boss.fYawDegrees))
	{
		status = "World destruction live-event source is invalid";
		return false;
	}

	size_t eventCount = 0u;

	for (const WORLD_DESTRUCTION_STATE_TRANSITION& transition : transaction.Transitions)
	{
		if (WORLD_DESTRUCTION_STATE::INTACT == transition.ePreviousState &&
			WORLD_DESTRUCTION_STATE::BREAKING == transition.eNextState)
		{
			++eventCount;
		}
	}

	if (eventCount > MAX_WORLD_DESTRUCTION_EVENTS ||
		(0u < eventCount && (0u == m_iNextWorldDestructionEventSequence ||
							 static_cast<uint64_t>(eventCount - 1u) >
								 (numeric_limits<uint64_t>::max)() - m_iNextWorldDestructionEventSequence)))
	{
		status = "World destruction live-event sequence is exhausted";
		return false;
	}

	const float yawRadians = boss.fYawDegrees * DEGREES_TO_RADIANS;
	const float forwardX = std::sin(yawRadians);
	const float forwardZ = std::cos(yawRadians);

	if (!std::isfinite(forwardX) || !std::isfinite(forwardZ))
	{
		status = "World destruction live-event direction is invalid";
		return false;
	}

	liveEvents.reserve(eventCount);
	uint64_t sequence = m_iNextWorldDestructionEventSequence;

	for (size_t index = 0u; index < transaction.Transitions.size(); ++index)
	{
		const WORLD_DESTRUCTION_STATE_TRANSITION& transition = transaction.Transitions[index];
		const WORLD_DESTRUCTION_BINDING_APPLICATION& application = transaction.BindingApplications[index];
		const bool isContact = WORLD_DESTRUCTION_TRIGGER_KIND::COLLIDER_CONTACT == application.eTriggerKind;

		if (application.strMutationId != transition.strMutationId ||
			application.iSourceNetEntityId != boss.iNetEntityId ||
			(isContact ? application.iPatternSequence != transaction.iRequestTick
					   : application.iPatternSequence != boss.iPatternSequence))
		{
			liveEvents.clear();
			status = "World destruction live-event transaction is inconsistent";
			return false;
		}

		if (WORLD_DESTRUCTION_STATE::INTACT != transition.ePreviousState ||
			WORLD_DESTRUCTION_STATE::BREAKING != transition.eNextState)
		{
			continue;
		}

		WORLD_DESTRUCTION_EVENT_WIRE event{};
		event.iEventSequence = sequence++;
		event.strGroupId = transition.strGroupId;
		event.strMutationId = transition.strMutationId;
		event.strBindingId = application.strBindingId;
		event.iPatternSequence = application.iPatternSequence;
		event.iSourceNetEntityId = application.iSourceNetEntityId;
		event.iServerTick = transaction.iRequestTick;
		event.fImpactOriginX = boss.fPositionX;
		event.fImpactOriginY = boss.fPositionY;
		event.fImpactOriginZ = boss.fPositionZ;
		event.fImpactDirectionX = forwardX;
		event.fImpactDirectionY = 0.f;
		event.fImpactDirectionZ = forwardZ;
		event.iRandomSeed = Hash_DestructionEventIdentity(
			transaction.iEncounterEpoch,
			event.iEventSequence,
			transition,
			application,
			transaction.iRequestTick);
		liveEvents.push_back(std::move(event));
	}

	status = liveEvents.empty() ? "World destruction transition has no one-shot live event"
								: "World destruction one-shot live events staged";

	return true;
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
bool CGameRoom::Commit_DueWorldDestruction(const uint32_t serverTick)
{
	if (LostArk::Shared::WORLD_ID::VALTAN_ARENA != m_eWorldId)
	{
		return true;
	}

	WORLD_DESTRUCTION_TRANSACTION transaction{};
	string status;
	const WORLD_DESTRUCTION_PREPARE_RESULT result =
		m_WorldDestructionRuntime.Prepare_DueStateCommits(serverTick, transaction, status);

	// 판단 1. 파괴가 예약되어 있어도 확정 틱이 되지 않아 바뀔 것이 없으면 성공으로 넘어간다. 준비된 전이만 실제 상태에 반영한다.
	if (WORLD_DESTRUCTION_PREPARE_RESULT::NO_CHANGE == result)
	{
		return true;
	}

	if (WORLD_DESTRUCTION_PREPARE_RESULT::READY != result ||
		!Commit_WorldDestructionTransaction(transaction, {}, serverTick, status))
	{
		m_strStatus = std::move(status);
		return false;
	}

	return true;
}

// 주요 호출 · CGameRoom::Activate_TriggerTarget(GameRoom.cpp), CGameRoom::Start_ValtanEntry(GameRoom_GateProgress.cpp)
bool CGameRoom::Activate_Encounter(const string& placementId)
{
	if (m_KoukuRaid.Is_InputBlocked())
	{
		return false;
	}

	const WORLD_BOOTSTRAP_PLACEMENT* placement = Find_Placement(placementId);

	if (nullptr == placement || placement->isEnabled || WORLD_BOOTSTRAP_KIND::BOSS != placement->eKind ||
		m_iNextNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID)
	{
		return false;
	}

	const auto existing =
		ranges::find(m_WorldEntities.begin(), m_WorldEntities.end(), placementId, &SERVER_WORLD_ENTITY::strPlacementId);

	// 판단 1. 같은 배치의 보스가 이미 방에 있으면 중복 생성하지 않는다. 신규 개체 작성과 네트워크 ID 부여는 이 검사가 끝난 뒤에 시작한다.
	if (m_WorldEntities.end() != existing)
	{
		return false;
	}

	SERVER_WORLD_ENTITY staged{};

	if (!Build_WorldEntity(*placement, m_iNextNetEntityId, staged))
	{
		return false;
	}

	++m_iNextNetEntityId;
	m_WorldEntities.push_back(std::move(staged));
	Broadcast_WorldEntitySpawned(m_WorldEntities.back());

	for (auto& [playerId, player] : m_Players)
	{
		(void)playerId;
		Apply_KoukuGateEntryCard(player, m_WorldEntities.back());
	}

	return true;
}

// 주요 호출 · CGameRoom::Update_SpawnGroupsAndEsther(GameRoom_FixedTick.cpp), CGameRoom::Begin_CardMaze(GameRoom_KoukuMiniGames.cpp)
bool CGameRoom::Spawn_Monster(
	const string& spawnGroupId,
	const SPAWN_GROUP_ENTRY& entry,
	const SPAWN_GROUP_ANCHOR& anchor,
	const MONSTER_RUNTIME_PROFILE& profile,
	const uint32_t ordinal)
{
	// 판단 1. 몬스터는 유효한 스폰 그룹과 일치하는 아키타입, 할당할 네트워크 번호가 필요하다. 하나라도 없으면 목록에 새 개체를 넣지 않는다.
	if (spawnGroupId.empty() || entry.strArchetypeId != profile.strArchetypeId ||
		m_iNextNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID)
	{
		return false;
	}

	SERVER_NAV_POINT projected{anchor.fPositionX, anchor.fPositionY, anchor.fPositionZ};
	const bool marioSource = entry.strAnchorId.starts_with("anchor.mario") && spawnGroupId.starts_with("spawn.mario") &&
							 spawnGroupId.ends_with(".source");

	if (marioSource)
	{
		if (!m_ServerNavigation.Sample_Position(anchor.fPositionX, anchor.fPositionZ, projected) ||
			std::abs(projected.y - anchor.fPositionY) > .25f)
		{
			m_strStatus = "Mario source anchor floor mismatch: " + entry.strAnchorId;
			return false;
		}
	}
	else if (
		m_ServerNavigation.Is_Loaded() &&
		!m_ServerNavigation.Project_Point(anchor.fPositionX, anchor.fPositionZ, projected))
	{
		/* 걸을 수 없는 곳에 둔 기준점 때문에 웨이브
		예약 전체가 멈춘 경우를 식별할 수 있도록 스폰
		실패와 해당 기준점을 기록한다. */
		m_strStatus = "Spawn anchor is not on walkable ground: " + entry.strAnchorId + " for " + entry.strArchetypeId;
#ifdef _DEBUG
		OutputDebugStringA(("[GameRoom] " + m_strStatus + "\n").c_str());
#endif
		return false;
	}

	SERVER_WORLD_ENTITY staged{};
	staged.iNetEntityId = m_iNextNetEntityId;
	staged.strPlacementId = spawnGroupId + "." + std::to_string(staged.iNetEntityId) + "." + std::to_string(ordinal);
	staged.strArchetypeId = profile.strArchetypeId;
	staged.strSpawnGroupId = spawnGroupId;
	staged.eKind = WORLD_BOOTSTRAP_KIND::MONSTER;
	staged.eAction = SERVER_ENTITY_ACTION::IDLE;
	staged.fPositionX = projected.x;
	staged.fPositionY = projected.y;
	staged.fPositionZ = projected.z;
	/* 몬스터가 실제로 설 수 있도록 내비게이션에 투영한 기준점을
	주둔 위치로 사용한다. */
	staged.fSpawnPositionX = projected.x;
	staged.fSpawnPositionY = projected.y;
	staged.fSpawnPositionZ = projected.z;
	staged.fYawDegrees = anchor.fYawDegrees;

	// 판단 2. 마리오용 소환은 레인과 실제 스폰 그룹으로 가능한 위치를 찾는다. 다른 진행 구간의 레일을 같은 몬스터 출현 위치로 선택하지 않는다.
	if (marioSource)
	{
		float bestDistance = (numeric_limits<float>::max)();

		for (const auto& lane : MARIO_LANES)
		{
			if (spawnGroupId != "spawn.mario" + std::to_string(lane.stage) + ".source")
			{
				continue;
			}

			const auto* arrival = Find_Placement(lane.arrival);
			const auto* exit = Find_Placement(lane.exit);

			if (!arrival || !exit || arrival->TriggerActions.size() != 1u ||
				arrival->TriggerActions.front().eKind != WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER)
			{
				continue;
			}

			const auto& start = arrival->TriggerActions.front();

			if (std::abs(start.fTargetY - projected.y) > 1.f)
			{
				continue;
			}

			const float dx = exit->fPositionX - start.fTargetX;
			const float dz = exit->fPositionZ - start.fTargetZ;
			const float length = std::hypot(dx, dz);

			if (length < .1f)
			{
				continue;
			}

			const float axisX = dx / length, axisZ = dz / length;
			const float along = (projected.x - start.fTargetX) * axisX + (projected.z - start.fTargetZ) * axisZ;
			const float clamped = (std::clamp)(along, 0.f, length);
			const float distance = std::hypot(
				projected.x - start.fTargetX - axisX * clamped,
				projected.z - start.fTargetZ - axisZ * clamped);

			if (distance >= bestDistance)
			{
				continue;
			}

			bestDistance = distance;
			staged.iMarioPatrolStage = lane.stage;
			staged.fMarioPatrolAxisX = axisX;
			staged.fMarioPatrolAxisZ = axisZ;
			staged.fMarioPatrolMinimum = (std::min)(0.f, -along);
			staged.fMarioPatrolMaximum = (std::max)(0.f, length - along);
		}

		if (!staged.iMarioPatrolStage)
		{
			m_strStatus = "Mario monster has no same-floor authored patrol lane: " + entry.strAnchorId;
			return false;
		}

		const float yaw = anchor.fYawDegrees * .0174532925f;
		staged.bMarioPatrolForward =
			std::sin(yaw) * staged.fMarioPatrolAxisX + std::cos(yaw) * staged.fMarioPatrolAxisZ >= 0.f;
	}

	staged.iCurrentHp = profile.iMaxHp;
	staged.iMaximumHp = profile.iMaxHp;
	staged.iAttackPower = profile.iAttackPower;
	staged.iDefense = profile.iDefense;
	staged.fCollisionRadius = profile.fCollisionRadius;
	staged.fEngageDistance = profile.fEngageRange;
	staged.fTargetReleaseDistance = profile.fTargetReleaseRange;
	staged.fMoveSpeed = profile.fMoveSpeed;
	staged.fTurnSpeedDegreesPerSecond = profile.fTurnSpeedDegreesPerSecond;
	staged.fMoveAcceleration = profile.fAcceleration;
	staged.fMoveDeceleration = profile.fDeceleration;
	staged.fArrivalSlowRadius = profile.fArrivalSlowRadius;
	staged.fAttackRange = profile.fAttackRange;
	staged.iPatternTelegraphMs = profile.iAttackWindupMs;
	staged.iPatternActiveMs = profile.iAttackActiveMs;
	staged.iPatternRecoveryMs = profile.iAttackRecoveryMs;
	staged.iDeadDespawnMs = profile.iDeadDespawnMs;
	staged.fHitKnockbackScale = profile.fHitKnockbackScale;
	staged.fAttackPushRangeM = profile.fAttackPushRangeM;
	staged.iAttackPushMs = profile.iAttackPushMs;
	staged.bAttackKnockdown = profile.bAttackKnockdown;
	staged.iAttackDownMs = profile.iAttackDownMs;
	staged.PinnedDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();

	if (!staged.PinnedDefinitionRevision.Is_Valid())
	{
		return false;
	}

	++m_iNextNetEntityId;
	m_WorldEntities.push_back(std::move(staged));
	Broadcast_WorldEntitySpawned(m_WorldEntities.back());

	return true;
}

std::ptrdiff_t CGameRoom::Count_Monsters(const vector<SERVER_WORLD_ENTITY>& entries, const string& spawnGroupId)
{
	std::ptrdiff_t count = 0;

	for (const auto& entity : entries)
	{
		if (entity.eKind == WORLD_BOOTSTRAP_KIND::MONSTER && entity.strSpawnGroupId == spawnGroupId)
		{
			++count;
		}
	}

	return count;
}

// 호출 · CGameRoom::Update_SpawnGroupsAndEsther(GameRoom_FixedTick.cpp), CGameRoom::Activate_SpawnGroupFromTrigger(GameRoom_PartyWorld.cpp)
uint32_t CGameRoom::Count_SpawnGroupEntities(const string& spawnGroupId) const
{
	return static_cast<uint32_t>(Count_Monsters(m_WorldEntities, spawnGroupId));
}

NS_END
