#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "PlayerSkillSystem.h"
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

static constexpr uint32_t VEHICLE_SKILL_TICK_HZ = 30u;
static constexpr float VEHICLE_SKILL_DEGREES_TO_RADIANS = 0.0174532925f;

/* 기본 선박 아홉 종을 가리키는 EFTable_VoyageShip 기본 키다. */
static constexpr LostArk::Shared::VEHICLE_ID SHIP_VEHICLE_ID_FIRST = 8200u;
static constexpr LostArk::Shared::VEHICLE_ID SHIP_VEHICLE_ID_LAST = 8208u;
/* BernSea 내비게이션 높이는 수면 10.8m에 여유 0.15m를 둔다. Client가 modelLiftMeters로
   선저를 맞추면 선체가 수면 바로 위에 뜬다. 높이를 변경할 때는 두 값을 만드는
   Tools/ShipPipeline/build_sea_nav.py의 SEA_SURFACE_Y - SHIP_DRAFT_M도 함께 맞춘다. */
static constexpr char SHIP_SEA_REGION_ID[] = "BernSea";
static constexpr float SHIP_SEA_NAV_LEVEL_Y = 10.95f;
static constexpr float SHIP_SEA_LEVEL_TOLERANCE_M = 0.6f;
static constexpr float SHIP_DEPARTURE_FIRST_RING_M = 4.f;
static constexpr float SHIP_DEPARTURE_RING_STEP_M = 2.f;
static constexpr float SHIP_DEPARTURE_MAX_SEARCH_M = 100.f;
static constexpr float SHIP_RADIANS_TO_DEGREES = 57.2957795f;

// 호출 · CGameRoom::Apply_SetVehicleRiding
static bool Is_ShipVehicleId(const LostArk::Shared::VEHICLE_ID vehicleId)
{
	return vehicleId >= SHIP_VEHICLE_ID_FIRST && vehicleId <= SHIP_VEHICLE_ID_LAST;
}

// 주요 호출 · CGameRoom::Apply_SetVehicleRiding, CGameRoom::Enforce_VehicleRidingState
static bool Is_VehicleRidingWorld(const LostArk::Shared::WORLD_ID worldId, const LostArk::Shared::VEHICLE_ID vehicleId)
{
	return LostArk::Shared::WORLD_ID::BERN == worldId || LostArk::Shared::WORLD_ID::CHARACTER_SELECT_ARENA == worldId ||
		   (vehicleId == LostArk::Shared::ANCIENT_SEA_VEHICLE_ID &&
			(worldId == LostArk::Shared::WORLD_ID::VALTAN_ARENA ||
			 worldId == LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA));
}

// 호출 · CGameRoom::Try_StartVehicleSkill
static uint32_t Vehicle_TicksFromMs(const uint32_t milliseconds)
{
	return (milliseconds * VEHICLE_SKILL_TICK_HZ + 999u) / 1000u;
}

// 호출 · CGameRoom::Update_VehicleSkill
static void Sample_VehicleRootMotion(
	const vector<LostArk::Server::ROOT_MOTION_SAMPLE>& samples,
	const float elapsedSeconds,
	float& outForward,
	float& outLateral)
{
	outForward = 0.f;
	outLateral = 0.f;

	if (samples.empty())
	{
		return;
	}

	const float elapsedMs = elapsedSeconds * 1000.f;

	// 판단 1. 요청 시각이 첫 키보다 앞이면 첫 변위에서 시작한다. 그 뒤만 인접한 두 시각 사이를 보간해 탈것의 이동량을 구한다.
	if (elapsedMs <= static_cast<float>(samples.front().iTimeMs))
	{
		outForward = samples.front().fForward;
		outLateral = samples.front().fLateral;
		return;
	}

	for (size_t index = 1u; index < samples.size(); ++index)
	{
		const auto& previous = samples[index - 1u];
		const auto& current = samples[index];

		if (elapsedMs > static_cast<float>(current.iTimeMs))
		{
			continue;
		}

		const float span = static_cast<float>(current.iTimeMs - previous.iTimeMs);
		const float alpha = span <= 0.f ? 0.f : (elapsedMs - static_cast<float>(previous.iTimeMs)) / span;
		outForward = previous.fForward + (current.fForward - previous.fForward) * alpha;
		outLateral = previous.fLateral + (current.fLateral - previous.fLateral) * alpha;
		return;
	}

	outForward = samples.back().fForward;
	outLateral = samples.back().fLateral;
}

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_SET_VEHICLE_RIDING를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_SetVehicleRiding(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_SET_VEHICLE_RIDING& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	S2C_SET_VEHICLE_RIDING_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;
	result.eResult = VEHICLE_RIDING_RESULT::REJECTED_SESSION;

	const auto binding = m_PlayerIdBySessionId.find(sessionId);
	const auto player = binding == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(binding->second);

	// 판단 1. 세션으로 찾은 플레이어가 여전히 같은 세션 ID를 가질 때만 탑승을 적용한다. 바인딩이 끊긴 요청으로 다른 플레이어의 탈것을 바꾸지 않는다.
	if (player != m_Players.end() && player->second.iSessionId == sessionId)
	{
		result = Apply_SetVehicleRiding(player->second, request);
		std::cout << "[VehicleRiding] player=" << static_cast<unsigned>(player->second.iPlayerId)
				  << " requested=" << request.iVehicleId << " result=" << static_cast<unsigned>(result.eResult)
				  << " active=" << result.iActiveVehicleId << " world=" << static_cast<unsigned>(m_eWorldId) << "\n";
	}

	CPacketWriter writer;

	if (!Write_Message(writer, result) ||
		!session->Send_Frame(PACKET_TYPE::S2C_SET_VEHICLE_RIDING_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT CGameRoom::Commit_SetVehicleRiding(
	SERVER_PLAYER& player,
	LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT& result,
	const LostArk::Shared::VEHICLE_RIDING_RESULT reason)
{
	result.eResult = reason;
	result.iActiveVehicleId = player.iVehicleId;
	player.LastVehicleRidingResult = result;

	return result;
}

// 호출 · CGameRoom::Handle_SetVehicleRiding, CGameRoom::Update_Guides(GameRoom_Guide.cpp)
LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT CGameRoom::Apply_SetVehicleRiding(
	SERVER_PLAYER& player, const LostArk::Shared::C2S_SET_VEHICLE_RIDING& request)
{
	S2C_SET_VEHICLE_RIDING_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;
	result.iActiveVehicleId = player.iVehicleId;

	if (request.eWorldId != m_eWorldId)
	{
		result.eResult = VEHICLE_RIDING_RESULT::REJECTED_WRONG_WORLD;
		return result;
	}

	const S2C_SET_VEHICLE_RIDING_RESULT& previous = player.LastVehicleRidingResult;

	if (0u != request.iRequestSequence && request.iRequestSequence == previous.iRequestSequence)
	{
		return previous;
	}

	if (!Is_NewerSequence(request.iRequestSequence, previous.iRequestSequence))
	{
		result.eResult = VEHICLE_RIDING_RESULT::REJECTED_STALE_SEQUENCE;
		return result;
	}

	if (request.iVehicleId == player.iVehicleId)
	{
		return Commit_SetVehicleRiding(player, result, VEHICLE_RIDING_RESULT::REJECTED_SAME_STATE);
	}

	if (INVALID_VEHICLE_ID == request.iVehicleId)
	{
		End_VehicleSkill(player);
		End_ShipVoyage(player, "left the ship");
		player.iVehicleId = INVALID_VEHICLE_ID;
		return Commit_SetVehicleRiding(player, result, VEHICLE_RIDING_RESULT::ACCEPTED);
	}

	if (!Is_VehicleRidingWorld(m_eWorldId, request.iVehicleId))
	{
		return Commit_SetVehicleRiding(player, result, VEHICLE_RIDING_RESULT::REJECTED_WORLD_NOT_ALLOWED);
	}

	if (nullptr == m_VehicleCatalog.Find_Vehicle(request.iVehicleId))
	{
		return Commit_SetVehicleRiding(player, result, VEHICLE_RIDING_RESULT::REJECTED_UNKNOWN_VEHICLE);
	}

	if (!Can_RideVehicle(player))
	{
		return Commit_SetVehicleRiding(player, result, VEHICLE_RIDING_RESULT::REJECTED_PLAYER_STATE);
	}

	/* 선박은 베른 바다에서만 사용하는 외형이다. 승선하면
	   바다로, 배에서 다른 탈것으로 바꾸면 부두로 이동한다. */
	const bool wasShip = Is_ShipVehicleId(player.iVehicleId);
	const bool nowShip = Is_ShipVehicleId(request.iVehicleId);

	if (nowShip && WORLD_ID::BERN != m_eWorldId)
	{
		return Commit_SetVehicleRiding(player, result, VEHICLE_RIDING_RESULT::REJECTED_WORLD_NOT_ALLOWED);
	}

	if (nowShip && !wasShip)
	{
		// 판단 1. 항해 목적지가 유효한 바다인지 확인한 뒤 현재 탈것 동작을 끝낸다.
		if (!Begin_ShipVoyage(player, request.iVehicleId))
		{
			return Commit_SetVehicleRiding(player, result, VEHICLE_RIDING_RESULT::REJECTED_PLAYER_STATE);
		}
	}
	else
	{
		End_VehicleSkill(player);
	}

	if (wasShip && !nowShip)
	{
		End_ShipVoyage(player, "changed to another vehicle");
	}

	player.iVehicleId = request.iVehicleId;

	return Commit_SetVehicleRiding(player, result, VEHICLE_RIDING_RESULT::ACCEPTED);
}

// 주요 호출 · CGameRoom::Apply_SetVehicleRiding, CGameRoom::Enforce_VehicleRidingState
bool CGameRoom::Can_RideVehicle(const SERVER_PLAYER& player) const
{
	return 0u != player.iCurrentHp &&
		   (PLAYER_ACTION_STATE::NONE == player.eAction || PLAYER_ACTION_STATE::VEHICLE_SKILL == player.eAction) &&
		   !player.bPatternBound && 0u == player.iMarioStage && PLAYER_MADNESS_FORM::NORMAL == player.eMadnessForm &&
		   KOUKU_HUD_MODE::NONE == player.eKoukuHudMode &&
		   INVALID_NET_ENTITY_ID == player.iAttachmentOwnerNetEntityId && player.fKnockbackRemainingSeconds <= 0.f &&
		   !player.TriggerMove.isActive && 0u == player.CardMaze.flags && 0u == player.CardMaze.transferStartTick;
}

// 주요 호출 · CGameRoom::Update_KoukuPlayerTargets(GameRoom_KoukuTargeting.cpp), CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
float CGameRoom::Resolve_PlayerMoveSpeed(const SERVER_PLAYER& player) const
{
	if (LostArk::Shared::INVALID_VEHICLE_ID != player.iVehicleId)
	{
		if (const SERVER_VEHICLE_DEFINITION* vehicle = m_VehicleCatalog.Find_Vehicle(player.iVehicleId))
		{
			/* 쾌속 항해 종료 틱까지 서버 속도를 높인다. 이동 계산과 복제용
			   SNAPSHOT_PLAYER의 fMoveSpeed가 이 함수를 함께
			   사용하므로 속도 변경이 같은 값으로 전달된다. */
			// 판단 1. 배에 쾌속 기능이 있고 종료 틱이 현재보다 뒤일 때만 쾌속 속도를 반환한다. 만료된 틱 값이 남아 있어도 기본 탑승 속도로 계산한다.
			if (vehicle->Has_Boost() && 0u != player.iShipBoostEndTick &&
				static_cast<int32_t>(player.iShipBoostEndTick - m_iServerTick) > 0)
			{
				return vehicle->fBoostMoveSpeed;
			}

			return vehicle->fMoveSpeed;
		}
	}

	/* 마하라카에서 워터팡 물총 E로 받은 속도 증가 효과는 종료 틱까지 보행 속도에
	   적용한다. 월드 조건을 확인해 이전 방의 종료 틱이 다른 방의 이동에 영향을 주지 않게 한다. */
	const bool waterGunSpeedUp = LostArk::Shared::WORLD_ID::MAHARAKA == m_eWorldId &&
								 0u != player.iWaterGunSpeedEndTick &&
								 static_cast<int32_t>(player.iWaterGunSpeedEndTick - m_iServerTick) > 0;

	return player.fMoveSpeed * Resolve_StanceMoveSpeedScale(player) *
		   (waterGunSpeedUp ? player.fWaterGunSpeedScale : 1.f);
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
void CGameRoom::Enforce_VehicleRidingState()
{
	for (auto& [playerId, player] : m_Players)
	{
		(void)playerId;

		if (LostArk::Shared::INVALID_VEHICLE_ID == player.iVehicleId)
		{
			continue;
		}

		// 판단 1. 탑승 중인 월드·탈것 정의·플레이어 상태 중 하나라도 더는 유효하지 않으면 탈것 기술과 항해를 끝내 강제 하차한다.
		if (!Is_VehicleRidingWorld(m_eWorldId, player.iVehicleId) ||
			nullptr == m_VehicleCatalog.Find_Vehicle(player.iVehicleId) || !Can_RideVehicle(player))
		{
			End_VehicleSkill(player);
			End_ShipVoyage(player, "forced dismount");
			player.iVehicleId = LostArk::Shared::INVALID_VEHICLE_ID;
		}
	}
}

// 호출 · CGameRoom::Apply_SetVehicleRiding
bool CGameRoom::Begin_ShipVoyage(SERVER_PLAYER& player, const LostArk::Shared::VEHICLE_ID vehicleId)
{
	if (player.bShipDockValid)
	{
		return true;
	}

	const float startX = player.fPositionX;
	const float startZ = player.fPositionZ;

	// 판단 1. 현재 위치에서 반지름을 늘려 가며 출항할 바다 칸을 찾는다. 가장 가까운 고리에서 바다 구역과 수면 높이를 만족하는 후보를 사용한다.
	for (float radius = SHIP_DEPARTURE_FIRST_RING_M; radius <= SHIP_DEPARTURE_MAX_SEARCH_M;
		 radius += SHIP_DEPARTURE_RING_STEP_M)
	{
		/* 열린 바다 칸을 처음 찾은 가장 가까운 고리를 사용한다. 이 구역의
		   수면은 하나로 이어져 있어 같은 고리 안에서 방향을 다시 비교할 필요가 없다. */
		const int samples = (std::max)(12, static_cast<int>(2.f * 3.14159265f * radius / 2.f));

		for (int sample = 0; sample < samples; ++sample)
		{
			const float angle = 2.f * 3.14159265f * static_cast<float>(sample) / static_cast<float>(samples);
			const float candidateX = startX + std::sin(angle) * radius;
			const float candidateZ = startZ + std::cos(angle) * radius;

			if (!m_ServerNavigation
					 .Is_PointWalkableInRegion(SHIP_SEA_REGION_ID, candidateX, candidateZ, SHIP_SEA_NAV_LEVEL_Y))
			{
				continue;
			}

			SERVER_NAV_POINT sea{};

			if (!m_ServerNavigation.Sample_Position(candidateX, candidateZ, sea, SHIP_SEA_NAV_LEVEL_Y) ||
				std::abs(sea.y - SHIP_SEA_NAV_LEVEL_Y) > SHIP_SEA_LEVEL_TOLERANCE_M)
			{
				continue;
			}

			const float yaw = std::atan2(sea.x - startX, sea.z - startZ) * SHIP_RADIANS_TO_DEGREES;

			// 이 시점까지 모든 거절 조건을 검사한다. 거절 시 진행
			// 중인 탈것 스킬·비행, 위치와 탈것 ID를 함께 보존한다.
			End_VehicleSkill(player);
			player.bShipDockValid = true;
			player.fShipDockX = player.fPositionX;
			player.fShipDockY = player.fPositionY;
			player.fShipDockZ = player.fPositionZ;
			player.fShipDockYawDegrees = player.fYawDegrees;
			Reset_PlayerForDebugTeleport(player);
			player.fPositionX = sea.x;
			player.fPositionY = sea.y;
			player.fPositionZ = sea.z;
			player.fYawDegrees = yaw;
			std::cout << "[ShipBoard] player=" << static_cast<unsigned>(player.iPlayerId) << " ship=" << vehicleId
					  << " pier=(" << player.fShipDockX << ", " << player.fShipDockY << ", " << player.fShipDockZ
					  << ") sea=(" << sea.x << ", " << sea.y << ", " << sea.z << ") yaw=" << yaw
					  << " distance=" << radius << "\n";
			return true;
		}
	}

	std::cout << "[ShipBoard] player=" << static_cast<unsigned>(player.iPlayerId) << " ship=" << vehicleId
			  << " refused: no open sea within " << SHIP_DEPARTURE_MAX_SEARCH_M << " m of (" << startX << ", " << startZ
			  << ")\n";

	return false;
}

// 호출 · CGameRoom::Apply_SetVehicleRiding, CGameRoom::Enforce_VehicleRidingState
void CGameRoom::End_ShipVoyage(SERVER_PLAYER& player, const char* reason)
{
	// 배에서 내릴 때 쾌속 항해를 끝내 부두에서 걷는 동안 보행 속도가 적용되게 한다.
	player.iShipBoostEndTick = 0u;

	if (!player.bShipDockValid)
	{
		return;
	}

	const float seaX = player.fPositionX;
	const float seaZ = player.fPositionZ;

	Reset_PlayerForDebugTeleport(player);
	player.fPositionX = player.fShipDockX;
	player.fPositionY = player.fShipDockY;
	player.fPositionZ = player.fShipDockZ;
	player.fYawDegrees = player.fShipDockYawDegrees;
	player.bShipDockValid = false;
	std::cout << "[ShipBoard] player=" << static_cast<unsigned>(player.iPlayerId) << " back to pier=("
			  << player.fPositionX << ", " << player.fPositionY << ", " << player.fPositionZ << ") from sea=(" << seaX
			  << ", " << seaZ << ") reason=" << (nullptr == reason ? "" : reason) << "\n";
}

// 호출 · CGameRoom::Update_Guides(GameRoom_Guide.cpp), CGameRoom::Execute_PlayerSkill(GameRoom_PlayerCommands.cpp)
bool CGameRoom::Try_StartVehicleSkill(SERVER_PLAYER& player, const LostArk::Shared::C2S_USE_SKILL& command)
{
	const SERVER_VEHICLE_DEFINITION* vehicle = m_VehicleCatalog.Find_Vehicle(player.iVehicleId);
	const SERVER_VEHICLE_SKILL* skill = nullptr == vehicle ? nullptr : vehicle->Find_Skill(command.iSkillId);
	const bool flightToggle = vehicle && vehicle->Has_Flight() && skill && skill->eSlot == VEHICLE_SKILL_SLOT::E;

	// 판단 1. 이미 이륙한 탈것의 비행 전환은 새로운 일반 스킬 사용과 다르게 처리한다. 탑승 자격과 명령 순번을 다시 확인한 뒤 비행 상태를 바꾼다.
	if (flightToggle && player.eVehicleFlightPhase != VEHICLE_FLIGHT_PHASE::GROUNDED)
	{
		if (!Can_RideVehicle(player) || !Is_NewerSequence(command.iClientSequence, player.iLastSkillSequence) ||
			player.eVehicleFlightPhase == VEHICLE_FLIGHT_PHASE::LANDING)
		{
			return false;
		}

		// 비행 중에는 내비게이션의 빈 곳을 건널 수 있다. 착지할 때는 바로 아래에 걸을 수 있는 지면이 있어야 한다.
		SERVER_NAV_POINT landing{};

		if (!m_ServerNavigation.Is_PointWalkableExact(player.fPositionX, player.fPositionZ, player.fPositionY) ||
			!m_ServerNavigation.Sample_Position(player.fPositionX, player.fPositionZ, landing, player.fPositionY) ||
			landing.y > player.fPositionY + .05f)
		{
			return false;
		}

		float x = landing.x, y = landing.y, z = landing.z;
		bool blocked = false;

		if (!m_ServerCollisionSystem.Resolve_PlayerMove(player, landing.x, landing.y, landing.z, x, y, z, blocked) ||
			blocked)
		{
			return false;
		}

		player.VehicleFlightSafeLanding = landing;
		player.fVehicleFlightGroundY = landing.y;
		player.iLastSkillSequence = command.iClientSequence;
		player.eVehicleFlightPhase = VEHICLE_FLIGHT_PHASE::LANDING;
		player.iVehicleFlightPhaseStartTick = m_iServerTick + 1u;

		if (!player.iVehicleFlightPhaseStartTick)
		{
			player.iVehicleFlightPhaseStartTick = 1u;
		}

		player.fVehicleFlightPhaseSeconds = 0.f;
		player.fVehicleFlightStartHeight = (std::max)(0.f, player.fPositionY - player.fVehicleFlightGroundY);
		player.fVehicleFlightInputX = player.fVehicleFlightInputZ = player.fVehicleFlightInputY = 0.f;
		return true;
	}

	/* 쾌속 항해는 클릭 이동을 유지한 채 종료 틱과
	   재사용 대기시간만 갱신한다. VEHICLE_SKILL
	   진입이나 경로 해제를 생략하며 SPACE를 다시
	   누르면 배율을 중첩하지 않고 적용 시간을 갱신한다. */
	const bool shipBoost = vehicle && vehicle->Has_Boost() && skill && VEHICLE_SKILL_SLOT::SPACE == skill->eSlot;

	// 판단 2. 선박 쾌속은 허용 월드와 현재 탑승·행동 상태를 확인한 뒤 시작한다. 같은 키의 일반 기술로 처리해 육지에서 항해 속도가 올라가지 않게 한다.
	if (shipBoost)
	{
		if (!Is_VehicleRidingWorld(m_eWorldId, player.iVehicleId) || PLAYER_ACTION_STATE::NONE != player.eAction ||
			!Can_RideVehicle(player) || !Is_NewerSequence(command.iClientSequence, player.iLastSkillSequence))
		{
			return false;
		}

		const uint32_t boostStartTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;
		const auto boostCooldown = player.CooldownEndTickBySkillId.find(skill->iSkillId);

		if (boostCooldown != player.CooldownEndTickBySkillId.end() &&
			static_cast<int32_t>(boostCooldown->second - boostStartTick) > 0)
		{
			return false;
		}

		player.iLastSkillSequence = command.iClientSequence;
		player.iShipBoostEndTick = boostStartTick + Vehicle_TicksFromMs(skill->iActionDurationMs);

		if (0u == player.iShipBoostEndTick)
		{
			player.iShipBoostEndTick = 1u;
		}

		player.CooldownEndTickBySkillId.insert_or_assign(
			skill->iSkillId,
			boostStartTick + Vehicle_TicksFromMs(skill->iCooldownMs));
		return true;
	}

	if (nullptr == skill || !Is_VehicleRidingWorld(m_eWorldId, player.iVehicleId) ||
		PLAYER_ACTION_STATE::NONE != player.eAction || !Can_RideVehicle(player) ||
		!Is_NewerSequence(command.iClientSequence, player.iLastSkillSequence))
	{
		return false;
	}

	const uint32_t startTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;
	const auto cooldown = player.CooldownEndTickBySkillId.find(skill->iSkillId);

	if (!flightToggle && cooldown != player.CooldownEndTickBySkillId.end() &&
		static_cast<int32_t>(cooldown->second - startTick) > 0)
	{
		return false;
	}

	const float yawRadians = player.fYawDegrees * VEHICLE_SKILL_DEGREES_TO_RADIANS;
	player.iLastSkillSequence = command.iClientSequence;
	player.eAction = PLAYER_ACTION_STATE::VEHICLE_SKILL;
	player.iCurrentSkillId = skill->iSkillId;
	player.iActionStartTick = startTick;
	player.fActionElapsedSeconds = 0.f;
	player.fSkillAimDirectionX = std::sin(yawRadians);
	player.fSkillAimDirectionZ = std::cos(yawRadians);
	player.Clear_SkillTarget();
	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0u;
	player.PendingCommand.Clear();

	if (!flightToggle)
	{
		player.CooldownEndTickBySkillId.insert_or_assign(
			skill->iSkillId,
			startTick + Vehicle_TicksFromMs(skill->iCooldownMs));
	}

	// 판단 3. 비행 전환 입력은 먼저 이륙 상태와 시작 틱을 기록한다. 즉시 최고 높이에 놓지 않고 이후 갱신에서 단계 시간에 맞춰 상승한다.
	if (flightToggle)
	{
		player.eVehicleFlightPhase = VEHICLE_FLIGHT_PHASE::TAKEOFF;
		player.iVehicleFlightPhaseStartTick = startTick;
		player.fVehicleFlightPhaseSeconds = 0.f;
		player.fVehicleFlightGroundY = player.fPositionY;
		player.VehicleFlightSafeLanding = {player.fPositionX, player.fPositionY, player.fPositionZ};
		player.fVehicleFlightStartHeight = 0.f;
		player.fVehicleFlightInputAge = 0.f;
		player.fVehicleFlightInputX = player.fVehicleFlightInputZ = player.fVehicleFlightInputY = 0.f;
		player.fVehicleFlightVelocityX = player.fVehicleFlightVelocityZ = player.fVehicleFlightVelocityY = 0.f;
	}

	return true;
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Update_VehicleSkill(SERVER_PLAYER& player, const float fixedDeltaSeconds)
{
	if (PLAYER_ACTION_STATE::VEHICLE_SKILL != player.eAction)
	{
		return;
	}

	const SERVER_VEHICLE_DEFINITION* vehicle = m_VehicleCatalog.Find_Vehicle(player.iVehicleId);
	const SERVER_VEHICLE_SKILL* skill = nullptr == vehicle ? nullptr : vehicle->Find_Skill(player.iCurrentSkillId);

	if (nullptr == skill)
	{
		End_VehicleSkill(player);
		return;
	}

	if (player.eVehicleFlightPhase != VEHICLE_FLIGHT_PHASE::GROUNDED)
	{
		if (!vehicle->Has_Flight() || !Can_RideVehicle(player))
		{
			End_VehicleSkill(player);
			return;
		}

		player.fActionElapsedSeconds += fixedDeltaSeconds;
		player.fVehicleFlightPhaseSeconds += fixedDeltaSeconds;
		player.fVehicleFlightInputAge += fixedDeltaSeconds;

		const float height = (std::max)(0.f, player.fPositionY - player.fVehicleFlightGroundY);

		// 판단 1. 이륙 시간 대비 경과 비율을 0~1로 제한해 높이를 갱신한다. 프레임이 늦어져도 이륙 목표 위로 초과하지 않게 한다.
		if (player.eVehicleFlightPhase == VEHICLE_FLIGHT_PHASE::TAKEOFF)
		{
			const float t = std::clamp(player.fVehicleFlightPhaseSeconds / vehicle->fFlightTakeoffSeconds, 0.f, 1.f);
			player.fPositionY = player.fVehicleFlightGroundY + vehicle->fFlightHoverHeight * t * t * (3.f - 2.f * t);

			if (t >= 1.f)
			{
				player.eVehicleFlightPhase = VEHICLE_FLIGHT_PHASE::FLYING;
				player.iVehicleFlightPhaseStartTick = m_iServerTick + 1u;

				if (!player.iVehicleFlightPhaseStartTick)
				{
					player.iVehicleFlightPhaseStartTick = 1u;
				}

				player.fVehicleFlightPhaseSeconds = 0.f;
			}
		}
		else if (player.eVehicleFlightPhase == VEHICLE_FLIGHT_PHASE::LANDING)
		{
			// E 입력을 수락한 뒤에도 바닥이나 가로막는 몸체가 달라질 수 있다. 하강을 마치기
			// 전에 바닥을 다시 검사하고, 유효하지 않으면 고도를 유지하며 비행으로 돌아간다.
			SERVER_NAV_POINT landing{};
			bool validLanding =
				m_ServerNavigation.Is_PointWalkableExact(
					player.fPositionX,
					player.fPositionZ,
					player.fVehicleFlightGroundY) &&
				m_ServerNavigation
					.Sample_Position(player.fPositionX, player.fPositionZ, landing, player.fVehicleFlightGroundY) &&
				std::abs(landing.y - player.fVehicleFlightGroundY) <= .05f &&
				m_ServerCollisionSystem.Is_PlayerPositionClear(landing.x, landing.y, landing.z, player.iNetEntityId);

			if (validLanding)
			{
				float x = landing.x, y = landing.y, z = landing.z;
				bool blocked = false;
				validLanding = m_ServerCollisionSystem
								   .Resolve_PlayerMove(player, landing.x, landing.y, landing.z, x, y, z, blocked) &&
							   !blocked;
			}

			if (!validLanding)
			{
				player.eVehicleFlightPhase = VEHICLE_FLIGHT_PHASE::FLYING;
				player.iVehicleFlightPhaseStartTick = m_iServerTick + 1u;

				if (!player.iVehicleFlightPhaseStartTick)
				{
					player.iVehicleFlightPhaseStartTick = 1u;
				}

				player.fVehicleFlightPhaseSeconds = 0.f;
				// E로 이륙 기준보다 낮은 갑판을 겨냥했을 수 있다. 고도 제한이
				// 있는 순항 계산으로 복귀할 때 현재 고도를 유지한다.
				player.fVehicleFlightGroundY =
					(std::max)(player.fVehicleFlightGroundY, player.fPositionY - vehicle->fFlightMaximumHeight);
				player.fVehicleFlightVelocityX = player.fVehicleFlightVelocityZ = player.fVehicleFlightVelocityY = 0.f;
				return;
			}

			player.VehicleFlightSafeLanding = landing;

			const float duration = (std::max)(vehicle->fFlightLandingSeconds,
											  player.fVehicleFlightStartHeight / vehicle->fFlightVerticalSpeed);
			const float t = std::clamp(player.fVehicleFlightPhaseSeconds / duration, 0.f, 1.f);
			player.fPositionY =
				player.fVehicleFlightGroundY + player.fVehicleFlightStartHeight * (1.f - t * t * (3.f - 2.f * t));

			if (t >= 1.f)
			{
				End_VehicleSkill(player);
			}
		}
		else
		{
			const bool liveInput = player.fVehicleFlightInputAge <= .35f;
			const float blend = 1.f - std::exp(-8.f * fixedDeltaSeconds);
			const float targetX = liveInput ? player.fVehicleFlightInputX * vehicle->fFlightSpeed : 0.f;
			const float targetZ = liveInput ? player.fVehicleFlightInputZ * vehicle->fFlightSpeed : 0.f;
			const float targetY = liveInput ? player.fVehicleFlightInputY * vehicle->fFlightVerticalSpeed : 0.f;
			player.fVehicleFlightVelocityX += (targetX - player.fVehicleFlightVelocityX) * blend;
			player.fVehicleFlightVelocityZ += (targetZ - player.fVehicleFlightVelocityZ) * blend;
			player.fVehicleFlightVelocityY += (targetY - player.fVehicleFlightVelocityY) * blend;

			const float nextX = player.fPositionX + player.fVehicleFlightVelocityX * fixedDeltaSeconds;
			const float nextZ = player.fPositionZ + player.fVehicleFlightVelocityZ * fixedDeltaSeconds;
			const float nextY =
				player.fVehicleFlightGroundY + std::clamp(
												   height + player.fVehicleFlightVelocityY * fixedDeltaSeconds,
												   .1f,
												   vehicle->fFlightMaximumHeight);
			float resolvedX = nextX, resolvedY = nextY, resolvedZ = nextZ;
			bool blocked = false;

			// 판단 1-1. 공중 이동은 XZ에서의 보행 가능 여부와 별개로 실제 3차원 충돌 부피를 검사한다.
			if (m_ServerCollisionSystem
					.Resolve_PlayerMove(player, nextX, nextY, nextZ, resolvedX, resolvedY, resolvedZ, blocked))
			{
				player.fPositionX = resolvedX;
				player.fPositionY = resolvedY;
				player.fPositionZ = resolvedZ;
			}

			SERVER_NAV_POINT ground{};

			// 판단 1-2. 지면이 보행 가능하고 높이 표본을 얻어도 착지 위치의 몸체 충돌까지 확인한다. 장애물 안에 비행 상태를 해제하지 않는다.
			if (m_ServerNavigation.Is_PointWalkableExact(player.fPositionX, player.fPositionZ, player.fPositionY) &&
				m_ServerNavigation.Sample_Position(player.fPositionX, player.fPositionZ, ground, player.fPositionY) &&
				ground.y <= player.fPositionY)
			{
				float x = ground.x, y = ground.y, z = ground.z;
				bool landingBlocked = false;

				if (m_ServerCollisionSystem
						.Resolve_PlayerMove(player, ground.x, ground.y, ground.z, x, y, z, landingBlocked) &&
					!landingBlocked)
				{
					player.VehicleFlightSafeLanding = ground;
				}
			}

			if (targetX * targetX + targetZ * targetZ > .0001f)
			{
				const float desiredYaw = std::atan2(targetX, targetZ) / VEHICLE_SKILL_DEGREES_TO_RADIANS;
				const float delta = std::remainder(desiredYaw - player.fYawDegrees, 360.f);
				player.fYawDegrees += std::clamp(delta, -150.f * fixedDeltaSeconds, 150.f * fixedDeltaSeconds);
				player.fYawDegrees = std::remainder(player.fYawDegrees, 360.f);
			}
		}

		return;
	}

	const float previousSeconds = player.fActionElapsedSeconds;
	player.fActionElapsedSeconds += fixedDeltaSeconds;
	float previousForward = 0.f;
	float previousLateral = 0.f;
	float currentForward = 0.f;
	float currentLateral = 0.f;

	Sample_VehicleRootMotion(skill->RootMotion, previousSeconds, previousForward, previousLateral);
	Sample_VehicleRootMotion(skill->RootMotion, player.fActionElapsedSeconds, currentForward, currentLateral);

	const float stepForward = currentForward - previousForward;
	const float stepLateral = currentLateral - previousLateral;

	// 판단 2. 전방 또는 측면 루트 이동량이 있을 때만 기술 조준 기준을 월드 XZ로 변환한다. 화면 방향이 아니라 서버가 기록한 조준 방향으로 탈것을 움직인다.
	if (0.f != stepForward || 0.f != stepLateral)
	{
		const float rightX = player.fSkillAimDirectionZ;
		const float rightZ = -player.fSkillAimDirectionX;
		const float nextX = player.fPositionX + player.fSkillAimDirectionX * stepForward + rightX * stepLateral;
		const float nextZ = player.fPositionZ + player.fSkillAimDirectionZ * stepForward + rightZ * stepLateral;
		SERVER_NAV_POINT reachable{nextX, player.fPositionY, nextZ};

		if (m_ServerNavigation.Is_Loaded())
		{
			bool wasClamped = false;
			CPlayerSkillSystem::Clamp_StepToWalkable(
				m_ServerNavigation,
				player.fPositionX,
				player.fPositionZ,
				nextX,
				nextZ,
				reachable,
				wasClamped,
				player.fPositionY);
		}

		float resolvedX = reachable.x;
		float resolvedY = reachable.y;
		float resolvedZ = reachable.z;
		bool wasBlocked = false;

		if (m_ServerCollisionSystem.Resolve_PlayerMove(
				player,
				reachable.x,
				reachable.y,
				reachable.z,
				resolvedX,
				resolvedY,
				resolvedZ,
				wasBlocked))
		{
			player.fPositionX = resolvedX;
			player.fPositionY = resolvedY;
			player.fPositionZ = resolvedZ;
		}
	}

	if (player.fActionElapsedSeconds * 1000.f >= static_cast<float>(skill->iActionDurationMs))
	{
		End_VehicleSkill(player);
	}
}

bool CGameRoom::Resolve_VehicleGround(
	SERVER_PLAYER& player, SERVER_NAV_POINT& landing, const SERVER_NAV_POINT& candidate)
{
	return m_ServerNavigation.Is_PointWalkableExact(candidate.x, candidate.z, candidate.y) &&
		   m_ServerNavigation.Sample_Position(candidate.x, candidate.z, landing, candidate.y) &&
		   m_ServerCollisionSystem.Is_PlayerPositionClear(landing.x, landing.y, landing.z, player.iNetEntityId);
}

// 주요 호출 · CGameRoom::Apply_SetVehicleRiding, CGameRoom::Begin_ShipVoyage
void CGameRoom::End_VehicleSkill(SERVER_PLAYER& player)
{
	// 판단 1. 비행 중 강제 하차하면 목적지 지면과 점유 상태를 다시 검사한다. 비행 중이던 위치를 곧바로 보행 위치로 사용하지 않는다.
	if (player.eVehicleFlightPhase != VEHICLE_FLIGHT_PHASE::GROUNDED)
	{
		// 강제 하차는 목적지로 즉시 옮기므로 목적지의 지면과
		// 점유를 다시 검사한다. 마지막 안전 위치도 비행
		// 중에 무너지거나 다른 객체가 차지할 수 있다.
		SERVER_NAV_POINT landing{};

		bool supported = Resolve_VehicleGround(player, landing, player.VehicleFlightSafeLanding);
		SERVER_NAV_POINT projected{};

		if (!supported && m_ServerNavigation.Project_PointOnSameLevel(
							  player.VehicleFlightSafeLanding.x,
							  player.VehicleFlightSafeLanding.z,
							  projected,
							  player.VehicleFlightSafeLanding.y))
		{
			supported = Resolve_VehicleGround(player, landing, projected);
		}

		// 판단 1-1. 하차 위치를 지탱할 지면이 없으면 활성 플레이어 스폰을 순회해 대체 지점을 찾는다. 공중 좌표에서 보행 상태로 바로 전환하지 않는다.
		if (!supported)
		{
			for (const auto& spawn : m_WorldBootstrap.Get_Placements())
			{
				if (!spawn.isEnabled || spawn.eKind != WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN)
				{
					continue;
				}

				if (m_ServerNavigation.Project_Point(spawn.fPositionX, spawn.fPositionZ, projected, spawn.fPositionY) &&
					Resolve_VehicleGround(player, landing, projected))
				{
					supported = true;
					break;
				}
			}
		}

		if (supported)
		{
			player.fPositionX = landing.x;
			player.fPositionY = landing.y;
			player.fPositionZ = landing.z;
			player.VehicleFlightSafeLanding = landing;
		}
		else if (
			player.iCurrentHp && player.eAction != PLAYER_ACTION_STATE::DEAD &&
			player.eAction != PLAYER_ACTION_STATE::FALLING)
		{
			// 복구할 지면이 없는 영역에서는 기존 서버 낙하 처리를 사용한다.
			Begin_PlayerFall(player, 0.f, m_iServerTick + 1u);
		}

		player.eVehicleFlightPhase = VEHICLE_FLIGHT_PHASE::GROUNDED;
		player.iVehicleFlightPhaseStartTick = 0u;
		player.fVehicleFlightPhaseSeconds = 0.f;
		player.fVehicleFlightInputX = player.fVehicleFlightInputZ = player.fVehicleFlightInputY = 0.f;
		player.fVehicleFlightVelocityX = player.fVehicleFlightVelocityZ = player.fVehicleFlightVelocityY = 0.f;
	}

	if (PLAYER_ACTION_STATE::VEHICLE_SKILL != player.eAction)
	{
		return;
	}

	player.eAction = PLAYER_ACTION_STATE::NONE;
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.iActionStartTick = 0u;
	player.fActionElapsedSeconds = 0.f;
}

NS_END
