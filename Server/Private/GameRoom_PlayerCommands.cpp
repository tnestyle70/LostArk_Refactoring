#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "Gameplay/WorldCollisionContract.h"
#include "Gameplay/KoukuArenaReadyAreas.h"
#include "Gameplay/CombatCollisionContract.h"
#include "Gameplay/EstherStrikeContract.h"
#include <cctype>
#include <cstdlib>
#include <new>
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 주요 호출 · CGameRoom::Handle_Move, CGameRoom::Update_Colosseum(GameRoom_Colosseum.cpp)
void CGameRoom::Execute_PlayerMove(SERVER_PLAYER& player, const LostArk::Shared::C2S_MOVE& move)
{
	if (player.iColosseumMatchId && !player.bColosseumCombatActive &&
		m_eColosseumPhase != LostArk::Shared::COLOSSEUM_MATCH_PHASE::RECRUITING)
	{
		return;
	}

	const bool entryTerraceMove = m_KoukuRaid.Is_Running() && m_KoukuRaid.Get_Run().State.ePhase ==
																  LostArk::Shared::KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY;

	if (m_KoukuRaid.Is_InputBlocked() && !entryTerraceMove)
	{
		return;
	}

	const SESSION_ID sessionId = player.iSessionId;

	if (entryTerraceMove &&
		(move.eIntent != LostArk::Shared::PLAYER_MOVE_INTENT::GROUND_GOAL ||
		 !LostArk::Shared::Is_KoukuGate3EntryTerrace(player.fPositionX, player.fPositionY, player.fPositionZ) ||
		 !LostArk::Shared::Is_KoukuGate3EntryTerrace(move.fGoalX, player.fPositionY, move.fGoalZ)))
	{
		return;
	}

	string validationFailure;

	// 판단 1. 이미 처리한 이동보다 새 순번만 목적지로 채택한다. 순서가 뒤바뀐 패킷으로 플레이어가 이전에 찍은 위치로 돌아가지 않게 한다.
	if (!Is_NewerSequence(move.iClientSequence, player.iLastMoveSequence))
	{
		validationFailure =
			"packet=C2S_MOVE validation=stale-sequence receivedSequence=" + std::to_string(move.iClientSequence) +
			" lastSequence=" + std::to_string(player.iLastMoveSequence);
	}
	else if (!std::isfinite(move.fGoalX) || !std::isfinite(move.fGoalZ))
	{
		validationFailure = "packet=C2S_MOVE validation=non-finite-goal";
	}
	else if (std::abs(move.fGoalX) > MAX_ABS_MOVE_GOAL || std::abs(move.fGoalZ) > MAX_ABS_MOVE_GOAL)
	{
		validationFailure = "packet=C2S_MOVE validation=out-of-range-goal goalX=" + std::to_string(move.fGoalX) +
							" goalZ=" + std::to_string(move.fGoalZ);
	}

	if (!validationFailure.empty())
	{
		if (const shared_ptr<CClientSession> session = Find_Session(sessionId))
		{
			session->Request_Close(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_CLIENT_COMMAND_VALIDATION_FAILED,
				WSAEINVAL,
				validationFailure);
		}

		return;
	}

	player.iLastMoveSequence = move.iClientSequence;

	if (player.Has_TimeStop(m_iServerTick))
	{
		return;
	}

	// 판단 2. 카드 미로에서 독립 사냥 권한을 갖지 않은 플레이어 등 기믹의 이동 제한을 확인한다. 유효한 좌표를 보내도 현재 역할이 허용해야 실제 이동한다.
	if (((player.CardMaze.flags & 1u) && !m_KoukuCardMaze.Board.Is_SoloHunter(player.iPlayerId)) ||
		player.CardMaze.transferStartTick)
	{
		return;
	}

	if (LostArk::Shared::WORLD_ID::VALTAN_ARENA == m_eWorldId &&
		VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase &&
		!(VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_FINISH == m_ValtanTimelineTest.ePhase &&
		  player.iPlayerId == m_ValtanTimelineTest.iOwnerPlayerId))
	{
		return;
	}

	// 판단 3. 비행 의도는 실제 탑승 중인 탈것과 탑승 가능 상태·비행 단계를 확인한다. 지상 플레이어의 일반 이동 입력으로 비행을 활성화하지 않는다.
	if (move.eIntent == LostArk::Shared::PLAYER_MOVE_INTENT::VEHICLE_FLIGHT)
	{
		if (player.iVehicleId == LostArk::Shared::ANCIENT_SEA_VEHICLE_ID && Can_RideVehicle(player) &&
			player.eVehicleFlightPhase == LostArk::Shared::VEHICLE_FLIGHT_PHASE::FLYING &&
			std::isfinite(move.fVerticalInput) && std::abs(move.fVerticalInput) <= 1.f &&
			move.fGoalX * move.fGoalX + move.fGoalZ * move.fGoalZ <= 1.0001f)
		{
			player.fVehicleFlightInputX = move.fGoalX;
			player.fVehicleFlightInputZ = move.fGoalZ;
			player.fVehicleFlightInputY = move.fVerticalInput;
			player.fVehicleFlightInputAge = 0.f;
		}

		return;
	}

	/* 공격이 끝난 망치 휘두르기는 사냥꾼의 이동 입력으로 마무리한다.
	남은 자세 재생 시간 동안 이동을 막지 않는다. */
	(void)Cancel_MazeHammerRecovery(player, m_iServerTick);

	if (0u != player.iMarioStage || player.bPatternBound ||
		LostArk::Shared::PLAYER_ACTION_STATE::NONE != player.eAction || 0u == player.iCurrentHp ||
		player.fKnockbackRemainingSeconds > 0.f)
	{
		if (0u != player.iCurrentHp && player.fKnockbackRemainingSeconds <= 0.f && Is_MoveCancellableAction(player))
		{
			/* 스탠스 교체가 화면에 반영된 뒤 이동
			취소가 열린다. 후반 동작을 이동으로 끝내도
			새 스탠스는 유지한다. */
			if (const PLAYER_SKILL_DEFINITION* cancelled = m_GameplayCatalog.Find_Skill(player.iCurrentSkillId))
			{
				CPlayerSkillSystem::Commit_StanceChange(player, *cancelled, m_GameplayCatalog);
			}

			/* 다른 행동 해제와 같은 경로로 끝낸다. eAction만
			지우고 스킬 ID와 시작 틱을 남기면 다음 소비자가
			종료된 행동을 여전히 사용하게 된다. */
			player.eAction = LostArk::Shared::PLAYER_ACTION_STATE::NONE;
			player.iCurrentSkillId = LostArk::Shared::INVALID_SKILL_ID;
			player.iActionStartTick = 0u;
			player.fActionElapsedSeconds = 0.f;
			player.iComboStage = 0u;
			player.hasBufferedComboInput = false;
			player.PendingCommand.Clear();
			player.Clear_SkillTarget();
			(void)Commit_MoveGoal(player, move.fGoalX, move.fGoalZ);
			return;
		}

		if (0u != player.iCurrentHp && player.fKnockbackRemainingSeconds <= 0.f && Is_BufferableComboAction(player))
		{
			player.PendingCommand.Set_Move(move);
		}

		return;
	}

	(void)Commit_MoveGoal(player, move.fGoalX, move.fGoalZ);
}

// 주요 호출 · CGameRoom::Handle_UseSkill, CGameRoom::Update_Colosseum(GameRoom_Colosseum.cpp)
bool CGameRoom::Execute_PlayerSkill(SERVER_PLAYER& player, const LostArk::Shared::C2S_USE_SKILL& useSkill)
{
	if (LostArk::Shared::WORLD_ID::COLOSSEUM == m_eWorldId && m_iColosseumMatchId != 0u &&
		(m_eColosseumPhase != LostArk::Shared::COLOSSEUM_MATCH_PHASE::ACTIVE || !player.bColosseumParticipant ||
		 player.iColosseumMatchId != m_iColosseumMatchId || player.iColosseumTeam >= 2u))
	{
		return false;
	}

	if (m_KoukuRaid.Is_InputBlocked() || player.Has_TimeStop(m_iServerTick))
	{
		return false;
	}

	/* 탑승 중인 퀵슬롯은 탈것이 소유하므로 직업 스킬
	요청을 거부한다. */
	if (LostArk::Shared::INVALID_VEHICLE_ID != player.iVehicleId)
	{
		return Try_StartVehicleSkill(player, useSkill);
	}

	/* 서버가 워터팡 물총을 장착한 동안 Q/W/E/R은
	물총 전용 경로를 사용한다. Client에서 가린
	네 직업 슬롯만 거부하며 다른 키와 월드에는 기존
	규칙을 적용한다. */
	if (LostArk::Shared::WORLD_ID::MAHARAKA == m_eWorldId && Is_MaharakaWaterpangArmed(player))
	{
		if (nullptr != LostArk::Shared::Find_MaharakaWaterGunSkill(useSkill.iSkillId))
		{
			return Try_StartMaharakaWaterGunSkill(player, useSkill);
		}

		const auto* const classSkill = m_GameplayCatalog.Active().Find_Skill(useSkill.iSkillId);

		if (nullptr != classSkill && 1u == classSkill->strInputSlot.size() &&
			nullptr != LostArk::Shared::Find_MaharakaWaterGunSkillBySlot(classSkill->strInputSlot.front()))
		{
			return false;
		}
	}

	/* 쿠크 상호작용 HUD가 열리면 해당 HUD 슬롯만 허용한다.
	Client에서 숨긴 직업 스킬은 서버에서도 거부한다. */
	if (0u != player.iMarioStage || player.bPatternBound || player.fKnockbackRemainingSeconds > 0.f ||
		LostArk::Shared::KOUKU_HUD_MODE::NONE != player.eKoukuHudMode ||
		(0u != player.iSilenceEndTick && !Has_ReachedServerTick(m_iServerTick, player.iSilenceEndTick)))
	{
		return false;
	}

	if (LostArk::Shared::WORLD_ID::VALTAN_ARENA == m_eWorldId &&
		VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase &&
		!(VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_FINISH == m_ValtanTimelineTest.ePhase &&
		  player.iPlayerId == m_ValtanTimelineTest.iOwnerPlayerId))
	{
		return false;
	}

	const uint32_t actionStartTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;
#ifdef _DEBUG
	/* 직업 선택 아레나는 재시도할 때 자원을 채워
	주고 실제 재사용 대기시간을 유지한다.
	실행 중인 동작·순서·직업·조준·스냅샷 검사는
	기존 CPlayerSkillSystem::Try_Start가
	담당한다. */
	if (LostArk::Shared::WORLD_ID::CHARACTER_SELECT_ARENA == m_eWorldId)
	{
		player.iCurrentResource = player.iMaximumResource;
		player.iResourceAccumulator = 0u;
	}
#endif
	if (m_PlayerSkillSystem.Try_StagePendingSkill(player, useSkill, m_GameplayCatalog, &m_ServerNavigation))
	{
		player.isCombatReady = true;
		return true;
	}

	// 판단 1. A valid but currently unavailable skill is rejected as gameplay state;
	// 형식이 깨진 패킷은 이미 ServerApp 수신 경계에서 연결을 종료한다.
	if (m_PlayerSkillSystem
			.Try_Start(player, useSkill, m_GameplayCatalog, actionStartTick, &m_ServerNavigation, m_eCooldownMode))
	{
		player.isCombatReady = true;
		Apply_SkillBuffs(player, useSkill.iSkillId, actionStartTick);
		return true;
	}

	return false;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_MOVE를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp), CServerGameplayContractRunner::Run_KoukuDiceDamageContracts(ServerGameplayContractTests_KoukuRaid.cpp)
void CGameRoom::Handle_Move(const SESSION_ID sessionId, const LostArk::Shared::C2S_MOVE& move)
{
	const bool entryTerraceMove = m_KoukuRaid.Is_Running() && m_KoukuRaid.Get_Run().State.ePhase ==
																  LostArk::Shared::KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY;

	// 판단 1. 쿠크가 일반 입력을 잠근 시점이라도 입구 테라스 이동은 별도 규칙을 쓴다. 허용된 예외를 제외한 이동만 여기서 중단한다.
	if (m_KoukuRaid.Is_InputBlocked() && !entryTerraceMove)
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_MOVE", "missing-player-binding");
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_MOVE", "missing-player-state");
		return;
	}

	Execute_PlayerMove(playerIter->second, move);
}

// 호출 · CGameRoom::Execute_PlayerMove
bool CGameRoom::Is_BufferableComboAction(const SERVER_PLAYER& player) const
{
	if (LostArk::Shared::PLAYER_ACTION_STATE::SKILL != player.eAction || 0u == player.iCurrentHp)
	{
		return false;
	}

	const PLAYER_SKILL_DEFINITION* skill = m_GameplayCatalog.Find_Skill(player.iCurrentSkillId);

	return nullptr != skill && LostArk::Shared::PLAYER_SKILL_KIND::COMBO == skill->eSkillKind;
}

// 호출 · CGameRoom::Execute_PlayerMove, CGameRoom::Update_Colosseum(GameRoom_Colosseum.cpp)
bool CGameRoom::Is_MoveCancellableAction(const SERVER_PLAYER& player) const
{
	if (LostArk::Shared::PLAYER_ACTION_STATE::SKILL != player.eAction || 0u == player.iCurrentHp)
	{
		return false;
	}

	const PLAYER_SKILL_DEFINITION* skill = m_GameplayCatalog.Find_Skill(player.iCurrentSkillId);

	return nullptr != skill && !Is_DodgeSkill(*skill) &&
		   Is_InsideCancelWindow(*skill, player.iComboStage, player.fActionElapsedSeconds, PLAYER_CANCEL_INPUT::MOVE);
}

// 호출 · CGameRoom::Commit_PendingPlayerCommand, CGameRoom::Execute_PlayerMove
bool CGameRoom::Commit_MoveGoal(SERVER_PLAYER& player, const float goalX, const float goalZ)
{
	if (m_ServerNavigation.Is_Loaded())
	{
		/* 우클릭 유지 중에는 초당 약 20회 같은
		목적지가 들어온다. 매번 A*를 다시
		돌리면 이동한 시작 칸을 기준으로 비용이
		같은 좌우 대각선 첫 경유점이 번갈아 선택된다.
		장애물 위의

		커서는 몇 m 떨어진 칸에 투영될 수 있어,
		같은 요청인지 판정할 때는 투영 전 입력
		좌표를 비교한다. */
		const float driftX = goalX - player.fMoveRequestX;
		const float driftZ = goalZ - player.fMoveRequestZ;

		// 판단 1. 기존 보행 경로가 남고 새 목표가 허용 오차 안이면 그 경로를 재사용한다. 마우스를 누르고 들어온 거의 같은 목적지마다 A*를 다시 돌리지 않는다.
		if (player.hasMoveGoal && !player.MovePath.empty() &&
			driftX * driftX + driftZ * driftZ <= MOVE_ROUTE_KEEP_DISTANCE * MOVE_ROUTE_KEEP_DISTANCE)
		{
			player.isCombatReady = true;
			return true;
		}

		/* 직선 접근이 가능하면 경유점 없이 목적지로 향하게 하고
		기존 몸체 충돌 처리로 표면을 따라 이동한다.
		직선이 막혔을 때만 경로를 구한다. */
		SERVER_NAV_POINT exactGoal{};

		// 판단 2. 같은 높이에서 목표가 샘플되고 직선 경로가 열렸으면 경로 점 목록을 비우고 정확한 목표를 쓴다. 불필요한 중간 셀을 좇아 도착점이 달라지지 않게 한다.
		if (m_ServerNavigation.Sample_Position(goalX, goalZ, exactGoal, player.fPositionY) &&
			m_ServerNavigation
				.Has_LineOfSight(player.fPositionX, player.fPositionZ, exactGoal.x, exactGoal.z, player.fPositionY))
		{
			player.MovePath.clear();
			player.iMovePathIndex = 0;
			player.fMoveRequestX = goalX;
			player.fMoveRequestZ = goalZ;
			player.fMoveGoalX = exactGoal.x;
			player.fMoveGoalZ = exactGoal.z;
			player.hasMoveGoal = true;
			player.isCombatReady = true;
			return true;
		}
	}

	// 새 목적지가 거절되면 이미 진행 중인 이동을 보존한다.
	vector<SERVER_NAV_POINT> stagedPath;

	// 판단 3. 보행 자료가 있는 방은 새 경로를 임시 목록에서 먼저 탐색한다. 탐색 실패한 목표를 현재 플레이어의 확정 경로로 넘기지 않는다.
	if (m_ServerNavigation.Is_Loaded())
	{
		if (!m_ServerNavigation
				 .Find_Path(player.fPositionX, player.fPositionZ, goalX, goalZ, stagedPath, player.fPositionY))
		{
			return false;
		}

		m_ServerNavigation
			.Smooth_Path(player.fPositionX, player.fPositionZ, goalX, goalZ, stagedPath, player.fPositionY);

		const SERVER_NAV_POINT& goal = stagedPath.back();
		player.fMoveGoalX = goal.x;
		player.fMoveGoalZ = goal.z;
	}
	else
	{
		player.fMoveGoalX = goalX;
		player.fMoveGoalZ = goalZ;
	}

	player.MovePath = std::move(stagedPath);
	player.iMovePathIndex = 0;
	player.fMoveRequestX = goalX;
	player.fMoveRequestZ = goalZ;
	player.hasMoveGoal = true;
	player.isCombatReady = true;

	return true;
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Commit_PendingPlayerCommand(SERVER_PLAYER& player, const uint32_t actionStartTick)
{
	if (PLAYER_PENDING_COMMAND_KIND::NONE == player.PendingCommand.eKind)
	{
		return;
	}

	const SERVER_PENDING_PLAYER_COMMAND pending = player.PendingCommand;
	player.PendingCommand.Clear();
	player.hasBufferedComboInput = false;

	// 판단 1. 예약해 둔 명령도 실제 시점에 속박·시간 정지 같은 상태가 생길 수 있다. 시작 틱의 행동 가능 여부를 다시 확인한다.
	if (player.bPatternBound || player.Has_TimeStop(actionStartTick) ||
		LostArk::Shared::PLAYER_ACTION_STATE::NONE != player.eAction || 0u == player.iCurrentHp ||
		player.fKnockbackRemainingSeconds > 0.f)
	{
		return;
	}

	if (PLAYER_PENDING_COMMAND_KIND::MOVE == pending.eKind)
	{
		if (std::isfinite(pending.fX) && std::isfinite(pending.fZ) && std::abs(pending.fX) <= MAX_ABS_MOVE_GOAL &&
			std::abs(pending.fZ) <= MAX_ABS_MOVE_GOAL)
		{
			(void)Commit_MoveGoal(player, pending.fX, pending.fZ);
		}

		return;
	}

	// 판단 2. 대기 중이던 기술도 실행 시점의 침묵 종료 틱과 사용 조건을 다시 검사한다. 입력을 미리 받은 뒤 상태가 달라졌을 수 있다.
	if (PLAYER_PENDING_COMMAND_KIND::SKILL == pending.eKind)
	{
		if (0u != player.iSilenceEndTick && !Has_ReachedServerTick(actionStartTick, player.iSilenceEndTick))
		{
			return;
		}

		LostArk::Shared::C2S_USE_SKILL command{};
		command.iClientSequence = pending.iClientSequence;
		command.iSkillId = pending.iSkillId;
		command.eTargetIntent = pending.eTargetIntent;
		command.fAimX = pending.fX;
		command.fAimZ = pending.fZ;

		if (m_PlayerSkillSystem.Try_StartPending(
				player,
				command,
				m_GameplayCatalog,
				actionStartTick,
				&m_ServerNavigation,
				m_eCooldownMode))
		{
			player.isCombatReady = true;
			Apply_SkillBuffs(player, command.iSkillId, actionStartTick);
		}
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_USE_SKILL를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp), CServerGameplayContractRunner::Run_PlayerCombos(ServerGameplayContractTests_PlayerCombos.cpp)
void CGameRoom::Handle_UseSkill(const SESSION_ID sessionId, const LostArk::Shared::C2S_USE_SKILL& useSkill)
{
	// 판단 1. 쿠크 레이드가 입력을 막는 단계에는 새 스킬 요청을 받지 않는다. 연출이나 입장 준비 중에 이미 전투가 시작된 것처럼 스킬을 켜지 않는다.
	if (m_KoukuRaid.Is_InputBlocked())
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_USE_SKILL", "missing-player-binding");
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_USE_SKILL", "missing-player-state");
		return;
	}

	(void)Execute_PlayerSkill(playerIter->second, useSkill);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_RELEASE_SKILL를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_ReleaseSkill(const SESSION_ID sessionId, const LostArk::Shared::C2S_RELEASE_SKILL& releaseSkill)
{
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_RELEASE_SKILL", "missing-player-binding");
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_RELEASE_SKILL", "missing-player-state");
		return;
	}

	// 판단 1. 패턴 속박이나 강제 밀침 등 플레이어가 직접 행동을 마칠 수 없는 상태에서는 홀드 해제를 적용하지 않는다.
	if (playerIter->second.bPatternBound || playerIter->second.fKnockbackRemainingSeconds > 0.f ||
		(0u != playerIter->second.iSilenceEndTick &&
		 !Has_ReachedServerTick(m_iServerTick, playerIter->second.iSilenceEndTick)))
	{
		return;
	}

	m_PlayerSkillSystem.Release(playerIter->second, releaseSkill, m_GameplayCatalog);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_UPDATE_SKILL_AIM를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_UpdateSkillAim(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_UPDATE_SKILL_AIM& updateSkillAim)
{
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_UPDATE_SKILL_AIM", "missing-player-binding");
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_UPDATE_SKILL_AIM", "missing-player-state");
		return;
	}

	// 판단 1. 패턴 속박이나 넉백이 방향을 소유하고 있을 때는 클라이언트의 조준 갱신으로 그 자세를 바꾸지 않는다.
	if (playerIter->second.bPatternBound || playerIter->second.fKnockbackRemainingSeconds > 0.f ||
		(0u != playerIter->second.iSilenceEndTick &&
		 !Has_ReachedServerTick(m_iServerTick, playerIter->second.iSilenceEndTick)))
	{
		return;
	}

	m_PlayerSkillSystem.Update_Aim(playerIter->second, updateSkillAim, m_GameplayCatalog);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_USE_ESTHER_SKILL를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_InannaProtection(ServerGameplayContractTests_WorldDestruction.cpp), CServerGameplayContractRunner::Run_WorldDestruction(ServerGameplayContractTests_WorldDestruction.cpp)
void CGameRoom::Handle_UseEstherSkill(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_USE_ESTHER_SKILL& useEstherSkill)
{
	SERVER_PLAYER* pCaster = Find_EstherCaster(sessionId, "C2S_USE_ESTHER_SKILL");

	if (nullptr == pCaster)
	{
		return;
	}

	const ESTHER_ROSTER_ENTRY* pRosterEntry = nullptr;

	if (ESTHER_USE_REJECTION::NONE != m_EstherSkillSystem.Try_Consume(useEstherSkill.iSlotIndex, pRosterEntry) ||
		nullptr == pRosterEntry)
	{
		return;
	}

	Begin_EstherCall(*pCaster, *pRosterEntry, useEstherSkill.fAimX, useEstherSkill.fAimZ);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_USE_ESTHER를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugUseEsther(const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_USE_ESTHER& request)
{
#ifdef _DEBUG
	/* 에스더를 직접 지정하는 경로는 게이지와 로스터 슬롯을 사용하지
	않는다. 해당 월드의 에스더 정의로 일반 슬롯과 같은
	시전·소환 표현을 사용한다. */
	// 판단 1. 요청한 월드와 현재 방이 맞고 에스더 기능을 제공하는 방이어야 한다. 별도 시스템이 없는 방에 전투 보조물을 생성하지 않는다.
	if (request.eWorldId != m_eWorldId || !m_EstherSkillSystem.Is_Enabled())
	{
		return;
	}
	const ESTHER_ROSTER_ENTRY* pRosterEntry = Find_EstherDefinition(request.eEsther);
	if (nullptr == pRosterEntry)
	{
		return;
	}
	SERVER_PLAYER* pCaster = Find_EstherCaster(sessionId, "C2S_DEBUG_USE_ESTHER");
	if (nullptr == pCaster)
	{
		return;
	}
	Begin_EstherCall(*pCaster, *pRosterEntry, request.fAimX, request.fAimZ);
#else
	(void)sessionId;
	(void)request;
#endif
}

// 호출 · CGameRoom::Handle_DebugUseEsther, CGameRoom::Handle_UseEstherSkill
LostArk::Server::SERVER_PLAYER* CGameRoom::Find_EstherCaster(const SESSION_ID sessionId, const char* pCommandName)
{
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	// 판단 1. 에스더 시전자 신원은 연결의 방 바인딩으로 정한다. 바인딩이 없는 세션은 임의 플레이어로 대체하지 않고 연결 오류로 처리한다.
	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		Close_SessionForBindingFailure(sessionId, pCommandName, "missing-player-binding");
		return nullptr;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		Close_SessionForBindingFailure(sessionId, pCommandName, "missing-player-state");
		return nullptr;
	}

	if (playerIter->second.fKnockbackRemainingSeconds > 0.f ||
		LostArk::Shared::INVALID_VEHICLE_ID != playerIter->second.iVehicleId)
	{
		return nullptr;
	}

	/* 시전자는 ESTHER_CAST에 잠기므로 대기 중일 때만
	시작한다. 스킬·넘어짐·낙하·사망 중 거절되면 게이지를 유지한다. */
	if (LostArk::Shared::PLAYER_ACTION_STATE::NONE != playerIter->second.eAction)
	{
		return nullptr;
	}

	/* 게이지를 차감하기 전에 엔티티 ID부터
	검사한다. 출현할 수 없으면 게이지가 보존되고 파티
	전원의 스냅샷에도 가득 찬 상태가 남는다. */
	if (LostArk::Shared::INVALID_NET_ENTITY_ID == m_iNextNetEntityId)
	{
		return nullptr;
	}

	return &playerIter->second;
}

// 호출 · CGameRoom::Handle_DebugUseEsther, CGameRoom::Handle_UseEstherSkill
void CGameRoom::Begin_EstherCall(
	SERVER_PLAYER& caster, const ESTHER_ROSTER_ENTRY& rosterEntry, const float aimX, const float aimZ)
{
	/* 게이지 차감 시점에 조준 방향의 착지
	위치·높이·방향을 고정한다. 지연 동안 시전자가
	움직여도 착지점은 유지하고, 조준점이 시전자와
	겹치면 현재 방향을 유지한 채 발밑에 소환한다. */
	PENDING_ESTHER_SUMMON pending{};
	pending.pRosterEntry = &rosterEntry;
	pending.iCasterPlayerId = caster.iPlayerId;
	pending.fPositionX = caster.fPositionX;
	pending.fPositionY = caster.fPositionY;
	pending.fPositionZ = caster.fPositionZ;
	pending.fYawDegrees = caster.fYawDegrees;
	pending.fRemainingSeconds = ESTHER_SUMMON_DELAY_SECONDS;

	const float directionX = aimX - caster.fPositionX;
	const float directionZ = aimZ - caster.fPositionZ;
	const float directionLengthSq = directionX * directionX + directionZ * directionZ;

	// 판단 1. 조준 방향이 유한하고 충분히 길 때만 정규화해 소환 위치와 각도를 정한다. 0에 가까운 방향으로 나눠 에스더의 위치를 손상시키지 않는다.
	if (std::isfinite(directionX) && std::isfinite(directionZ) && directionLengthSq > 0.0001f)
	{
		pending.fYawDegrees = std::atan2(directionX, directionZ) * RADIANS_TO_DEGREES;

		const float directionLength = std::sqrt(directionLengthSq);
		const float targetX = caster.fPositionX + directionX / directionLength * ESTHER_SUMMON_FORWARD_METERS;
		const float targetZ = caster.fPositionZ + directionZ / directionLength * ESTHER_SUMMON_FORWARD_METERS;
		SERVER_NAV_POINT landing{};

		if (m_ServerNavigation.Sample_Position(targetX, targetZ, landing, caster.fPositionY))
		{
			pending.fPositionX = landing.x;
			pending.fPositionY = landing.y;
			pending.fPositionZ = landing.z;
		}
	}

	m_PendingEstherSummons.push_back(pending);

	/* 시전자가 조준점을 향해 호출 동작을 유지한다. ESTHER_CAST_DURATION_MS가
	지나면 Update_Players가 동작을 NONE으로 되돌린다. */
	caster.eAction = LostArk::Shared::PLAYER_ACTION_STATE::ESTHER_CAST;
	caster.iCurrentSkillId = LostArk::Shared::INVALID_SKILL_ID;
	caster.iActionStartTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;
	caster.fActionElapsedSeconds = 0.f;
	caster.fYawDegrees = pending.fYawDegrees;
	caster.iComboStage = 0u;
	caster.hasBufferedComboInput = false;
	caster.hasMoveGoal = false;
	caster.MovePath.clear();
	caster.iMovePathIndex = 0;
	caster.Clear_SkillTarget();
	caster.PendingCommand.Clear();
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_USE_SQUAREHOLE를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_ColosseumMatchContracts(ServerGameplayContractTests_ColosseumMatch.cpp), CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp)
void CGameRoom::Handle_UseSquareHole(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_USE_SQUAREHOLE& useSquareHole)
{
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_USE_SQUAREHOLE", "missing-player-binding");
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		Close_SessionForBindingFailure(sessionId, "C2S_USE_SQUAREHOLE", "missing-player-state");
		return;
	}

	SERVER_PLAYER& player = playerIter->second;

	/* 이동곡은 에스더 호출과 같은 고정 시간 잠금이다. 지면에
	선 비탑승·대기 플레이어만 시작하며 유효한 도착점을 먼저
	찾는다. Update_Players는 SQUAREHOLE_LOCK_TICKS
	후 화면이 검은 동안
	Finish_SquareHoleSong으로 도착을 처리한다. */
	const bool finishedColosseumReturn =
		m_eWorldId == LostArk::Shared::WORLD_ID::COLOSSEUM && m_iColosseumMatchId != 0u &&
		m_eColosseumPhase == LostArk::Shared::COLOSSEUM_MATCH_PHASE::FINISHED && player.Is_Human() &&
		player.bColosseumParticipant && player.iColosseumMatchId == m_iColosseumMatchId && player.iColosseumTeam < 2u;

	// 판단 1. 클리어한 아레나에서는 패배한 인간 참가자도 같은 베른 이전 절차를 사용할
	// 수 있다. 다른 노래·레이드는 생존과 대기 조건을 유지한다.
	if (!finishedColosseumReturn && (0u == player.iCurrentHp || player.fKnockbackRemainingSeconds > 0.f ||
									 player.bPatternBound || LostArk::Shared::INVALID_VEHICLE_ID != player.iVehicleId ||
									 LostArk::Shared::PLAYER_ACTION_STATE::NONE != player.eAction))
	{
		return;
	}

	if (LostArk::Shared::WORLD_ID::COLOSSEUM == m_eWorldId)
	{
		const string destination = "squarehole." + std::to_string(useSquareHole.iSquareHoleId);

		if (0u == Resolve_BernSquareHoleId(destination) || Has_PendingTransfer(m_PendingWorldTransfers, sessionId))
		{
			return;
		}

		SERVER_WORLD_TRANSFER_REQUEST transfer{};
		transfer.iSessionId = sessionId;
		transfer.eTargetWorldId = LostArk::Shared::WORLD_ID::BERN;
		transfer.eCharacterClass = player.eCharacterClass;
		transfer.strNickName = player.strNickName;
		transfer.iVoiceType = player.iVoiceType;
		transfer.iHonorTitleId = player.iHonorTitleId;
		transfer.strSpawnPlacementOverrideId = destination;
		transfer.iPartyRequestSequence = useSquareHole.iClientSequence;
		// 기존 일괄 이전 절차에서 목적지와 초기 전송 공간을 확보한 뒤
		// 출발한다. 혼자 이전할 때는 베른에 파티를 만들지 않는다.
		transfer.PartyBatchSessionIds.push_back(sessionId);
		m_PendingWorldTransfers.push_back(std::move(transfer));
		return;
	}

	SERVER_NAV_POINT landing{};

	if (!Resolve_SquareHoleDestination(player, useSquareHole.iSquareHoleId, landing))
	{
		return;
	}

	player.eAction = LostArk::Shared::PLAYER_ACTION_STATE::SQUAREHOLE_SONG;
	player.iSquareHoleId = useSquareHole.iSquareHoleId;
	player.iCurrentSkillId = LostArk::Shared::INVALID_SKILL_ID;
	player.iActionStartTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;
	player.fActionElapsedSeconds = 0.f;
	player.iComboStage = 0u;
	player.hasBufferedComboInput = false;
	player.hasMoveGoal = false;
}

// 주요 호출 · CGameRoom::Finish_SquareHoleSong, CGameRoom::Handle_UseSquareHole
bool CGameRoom::Resolve_SquareHoleDestination(
	const SERVER_PLAYER& player, const uint16_t squareHoleId, SERVER_NAV_POINT& ground)
{
	// 판단 1. 스퀘어홀 번호 0은 목적지를 가리키지 않는다. 선박과 일반 이동 목적지를 정하기 전에 빈 선택을 거절한다.
	if (0u == squareHoleId)
	{
		return false;
	}

	/* 맵 이동 목적지는 MapTool World Gameplay에서
	편집한 비활성 triggerBox의 movePlayer 대상 하나다.
	출항 버튼은 좌표를 패킷에 담지 않고 저작된 선박 행을 선택한다. */
	const string placementId =
		WORLD_MAP_SHIP_TRAVEL_DESTINATION_ID == squareHoleId ? "ship" : "squarehole." + std::to_string(squareHoleId);
	const WORLD_BOOTSTRAP_PLACEMENT* destination = Find_Placement(placementId);

	if (nullptr == destination || WORLD_BOOTSTRAP_KIND::TRIGGER_BOX != destination->eKind ||
		1u != destination->TriggerActions.size() ||
		WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER != destination->TriggerActions.front().eKind)
	{
		m_strStatus = "World map travel has no movePlayer placement in this world: " + placementId;
		return false;
	}

	const WORLD_TRIGGER_ACTION& move = destination->TriggerActions.front();
	C2S_DEBUG_TELEPORT_TO_POSITION target{};
	target.eWorldId = m_eWorldId;
	target.fPositionX = move.fTargetX;
	target.fPositionY = move.fTargetY;
	target.fPositionZ = move.fTargetZ;

	/* 관문 전환 때 파티를 옮길 때와 같이 보행 가능 여부와 높이·충돌을
	확인한다. 벽 안이나 NPC 몸체 위에 떨어지는 착지는 거부한다. */
	const DEBUG_TELEPORT_RESULT verdict = Validate_DebugTeleportDestination(player, target, ground);

	if (DEBUG_TELEPORT_RESULT::ACCEPTED != verdict)
	{
		m_strStatus = "World map travel landing was refused: " + placementId +
					  " result=" + std::to_string(static_cast<int>(verdict));
		return false;
	}

	return true;
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Finish_SquareHoleSong(SERVER_PLAYER& player)
{
	const uint16_t squareHoleId = player.iSquareHoleId;
	player.iSquareHoleId = 0u;
	SERVER_NAV_POINT landing{};

	/* 노래가 재생되는 동안 착지가 막혔을 수 있으므로 지금 다시 검사한다.
	거절되면 원위치에 남고 조작 잠금은 정상적으로 풀린다. 이동이 승인되면
	Reset_PlayerForDebugTeleport가 노래 중 옛
	위치를 기준으로 예약한 이동·스킬도 정리한다. */
	if (0u == squareHoleId || !Resolve_SquareHoleDestination(player, squareHoleId, landing))
	{
		return;
	}

	Reset_PlayerForDebugTeleport(player);
	player.fPositionX = landing.x;
	player.fPositionY = landing.y;
	player.fPositionZ = landing.z;
	Update_MarioControlState(player);
	Guide_AnchorArrived(player, true);
}

// 호출 · CGameRoom::Update_PendingEstherSummons
bool CGameRoom::Spawn_EstherSummon(
	const ESTHER_ROSTER_ENTRY& rosterEntry,
	const LostArk::Shared::PLAYER_ID casterPlayerId,
	const float positionX,
	const float positionY,
	const float positionZ,
	const float yawDegrees)
{
	if (nullptr == rosterEntry.pArchetypeId || '\0' == rosterEntry.pArchetypeId[0] || 0u == rosterEntry.iStrikeMs ||
		LostArk::Shared::INVALID_NET_ENTITY_ID == m_iNextNetEntityId)
	{
		return false;
	}

	const uint32_t startTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;

	const string archetypeId = rosterEntry.pArchetypeId;
	SERVER_WORLD_ENTITY staged{};
	staged.iNetEntityId = m_iNextNetEntityId;
	staged.strPlacementId = "esther." + archetypeId + "." + std::to_string(staged.iNetEntityId);
	staged.strArchetypeId = archetypeId;
	staged.eKind = WORLD_BOOTSTRAP_KIND::NPC;
	staged.eAction = SERVER_ENTITY_ACTION::PATTERN_ACTIVE;
	staged.strActionId = ESTHER_ACTION_STRIKE;
	staged.isEstherSummon = true;
	staged.iEstherStrikeMs = rosterEntry.iStrikeMs;
	staged.eEstherId = rosterEntry.eEstherId;
	staged.iEstherCasterPlayerId = casterPlayerId;
	staged.fPositionX = positionX;
	staged.fPositionY = positionY;
	staged.fPositionZ = positionZ;
	staged.fYawDegrees = yawDegrees;
	staged.iActionStartTick = startTick;
	staged.iCurrentHp = 1u;
	staged.iMaximumHp = 1u;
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

// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp)
void CGameRoom::Update_PendingEstherSummons(const float fixedDeltaSeconds)
{
	for (auto iter = m_PendingEstherSummons.begin(); iter != m_PendingEstherSummons.end();)
	{
		iter->fRemainingSeconds -= fixedDeltaSeconds;

		// 판단 1. 소환까지 남은 초를 고정 틱만큼 줄인다. 시간이 남은 항목은 다음 틱에 다시 보고, 만료된 항목만 명단의 소환 정의로 넘긴 뒤 대기열에서 뺀다.
		if (iter->fRemainingSeconds > 0.f)
		{
			++iter;
			continue;
		}

		if (nullptr != iter->pRosterEntry)
		{
			Spawn_EstherSummon(
				*iter->pRosterEntry,
				iter->iCasterPlayerId,
				iter->fPositionX,
				iter->fPositionY,
				iter->fPositionZ,
				iter->fYawDegrees);
		}

		iter = m_PendingEstherSummons.erase(iter);
	}
}

// 호출 · CGameRoom::Update_WorldEntity(GameRoom_WorldEntitySimulation.cpp)
void CGameRoom::Apply_EstherStrikeHits(SERVER_WORLD_ENTITY& summon, const uint32_t serverTick)
{
	namespace EstherStrike = LostArk::Shared::EstherStrike;
	namespace CombatCollision = LostArk::Shared::CombatCollision;
	const EstherStrike::GUARD* guard = EstherStrike::Find_Guard(summon.eEstherId);

	// 판단 1. 에스더의 보호 효과는 지정 시각에 한 번 적용한다. 틱마다 같은 아군에게 보호 버프를 반복 부여하지 않게 적용 여부를 먼저 기록한다.
	if (nullptr != guard && !summon.bEstherSupportApplied &&
		summon.fActionElapsedSeconds * 1000.f >= static_cast<float>(guard->iGrantTimeMs))
	{
		summon.bEstherSupportApplied = true;

		const uint32_t endTick = serverTick + (guard->iDurationMs * 30u + 999u) / 1000u;
		const float radiusSquared = guard->fRadiusM * guard->fRadiusM;
		const float guardYawRadians = summon.fYawDegrees / RADIANS_TO_DEGREES;
		const float centerX = summon.fPositionX + std::sin(guardYawRadians) * guard->fOffsetForwardM;
		const float centerZ = summon.fPositionZ + std::cos(guardYawRadians) * guard->fOffsetForwardM;

		for (auto& [playerId, player] : m_Players)
		{
			(void)playerId;

			const float deltaX = player.fPositionX - centerX;
			const float deltaZ = player.fPositionZ - centerZ;

			if (0u == player.iCurrentHp || LostArk::Shared::PLAYER_ACTION_STATE::DEAD == player.eAction ||
				deltaX * deltaX + deltaZ * deltaZ > radiusSquared)
			{
				continue;
			}

			player.iEstherGuardEndTick = endTick;
			player.iEstherGuardDamageTakenPercent = guard->iDamageTakenPercent;
		}
	}

	const EstherStrike::ZONE* zone = EstherStrike::Find_Zone(summon.eEstherId);

	if (nullptr != zone && !summon.bEstherSupportApplied &&
		summon.fActionElapsedSeconds * 1000.f >= static_cast<float>(zone->iStartMs))
	{
		summon.bEstherSupportApplied = true;
		Open_EstherZone(*zone, summon.fPositionX, summon.fPositionZ, serverTick);
	}

	const EstherStrike::DEFINITION* definition = EstherStrike::Find(summon.eEstherId);

	if (nullptr == definition)
	{
		return;
	}

	const float yawRadians = summon.fYawDegrees / RADIANS_TO_DEGREES;
	const float forwardX = std::sin(yawRadians);
	const float forwardZ = std::cos(yawRadians);
	const float rightX = forwardZ;
	const float rightZ = -forwardX;
	const float elapsedMs = summon.fActionElapsedSeconds * 1000.f;
	const CGameplayCatalog& catalog = m_GameplayCatalog.Active();
	static thread_local mt19937 generator{random_device{}()};

	for (size_t index = 0u; index < definition->iHitCount; ++index)
	{
		const uint32_t bit = 1u << index;
		const EstherStrike::HIT& hit = definition->pHits[index];

		if (0u != (summon.iEstherAppliedHitMask & bit) || elapsedMs < static_cast<float>(hit.iTimeMs))
		{
			continue;
		}

		summon.iEstherAppliedHitMask |= bit;

		const float originX = summon.fPositionX + forwardX * hit.fOffsetForwardM + rightX * hit.fOffsetRightM;
		const float originZ = summon.fPositionZ + forwardZ * hit.fOffsetForwardM + rightZ * hit.fOffsetRightM;
		std::uniform_int_distribution<uint32_t> roll(hit.iDamageMin, hit.iDamageMax);

		for (SERVER_WORLD_ENTITY& target : m_WorldEntities)
		{
			if (&target == &summon || !CServerCombatHitRuntime::Is_PlayerDamageableWorldTarget(target))
			{
				continue;
			}

			const BOSS_RUNTIME_PROFILE* bossProfile = catalog.Find_Boss(target.strArchetypeId);
			const CombatCollision::BODY_CIRCLE_XZ body{
				target.fPositionX,
				target.fPositionZ,
				(WORLD_BOOTSTRAP_KIND::MONSTER == target.eKind || WORLD_BOOTSTRAP_KIND::WORLD_OBJECT == target.eKind)
					? target.fCollisionRadius
					: (nullptr == bossProfile ? 0.f : bossProfile->fCollisionRadius)};
			const bool overlaps =
				EstherStrike::AREA_FORWARD_BOX == hit.iAreaType
					? CombatCollision::Circle_IntersectsForwardBox(
						  body,
						  originX,
						  originZ,
						  forwardX,
						  forwardZ,
						  hit.fRangeM,
						  hit.fWidthM * 0.5f)
					: CombatCollision::Circles_Overlap(CombatCollision::CIRCLE_XZ{originX, originZ, hit.fRangeM}, body);

			if (!overlaps)
			{
				continue;
			}

			SERVER_PLAYER_TO_WORLD_HIT incoming{};
			incoming.iSourcePlayerId = summon.iEstherCasterPlayerId;
			incoming.iSkillId = definition->iSkillId;
			incoming.iRawDamage = roll(generator) * EstherStrike::DAMAGE_MULTIPLIER;
			incoming.fSourceX = summon.fPositionX;
			incoming.fSourceZ = summon.fPositionZ;
			incoming.fFallbackDirectionX = forwardX;
			incoming.fFallbackDirectionZ = forwardZ;
			incoming.iServerTick = serverTick;
			(void)CServerCombatHitRuntime::Apply_PlayerToWorld(target, incoming, m_TickDamageEvents);
		}
	}
}

// 호출 · CGameRoom::Apply_EstherStrikeHits
void CGameRoom::Open_EstherZone(
	const LostArk::Shared::EstherStrike::ZONE& zone,
	const float positionX,
	const float positionZ,
	const uint32_t serverTick)
{
	ESTHER_ZONE_RUNTIME runtime{};
	runtime.pZone = &zone;
	runtime.fPositionX = positionX;
	runtime.fPositionZ = positionZ;
	runtime.iEndTick =
		CKoukuSaydonLogicRuntime::Add_Ticks(serverTick, CKoukuSaydonLogicRuntime::Ticks_FromMs(zone.iDurationMs));
	runtime.iNextPulseTick = serverTick;
	m_EstherZones.push_back(runtime);
}

// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp)
void CGameRoom::Update_EstherZones(const uint32_t serverTick)
{
	for (auto iter = m_EstherZones.begin(); iter != m_EstherZones.end();)
	{
		const EstherStrike::ZONE& zone = *iter->pZone;
		const bool released = CKoukuSaydonLogicRuntime::Has_ReachedTick(serverTick, iter->iEndTick);
		const bool pulse = !released && CKoukuSaydonLogicRuntime::Has_ReachedTick(serverTick, iter->iNextPulseTick);

		// 판단 1. 펄스가 도달한 틱에는 다음 펄스 예정 틱을 갱신한다. 현재 장판이 계속 활성이어도 같은 맥동으로 피해를 반복하지 않는다.
		if (pulse)
		{
			iter->iNextPulseTick =
				CKoukuSaydonLogicRuntime::Add_Ticks(serverTick, CKoukuSaydonLogicRuntime::Ticks_FromMs(zone.iPulseMs));
		}

		const float radiusSquared = zone.fRadiusM * zone.fRadiusM;
		const uint32_t protectUntil = CKoukuSaydonLogicRuntime::Add_Ticks(serverTick, 2u);

		for (auto& [playerId, player] : m_Players)
		{
			const float deltaX = player.fPositionX - iter->fPositionX;
			const float deltaZ = player.fPositionZ - iter->fPositionZ;

			if (0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction ||
				deltaX * deltaX + deltaZ * deltaZ > radiusSquared ||
				(m_KoukuRaid.Is_Running() &&
				 std::find(m_KoukuRaid.Get_Run().PlayerIds.begin(), m_KoukuRaid.Get_Run().PlayerIds.end(), playerId) ==
					 m_KoukuRaid.Get_Run().PlayerIds.end()))
			{
				continue;
			}

			// 판단 2. 구역 해제 시의 회복은 플레이어 최대 HP와 저작한 해제 비율로 계산한다. 구역에 계속 머문 틱의 효과와 해제되는 순간의 회복을 구분한다.
			if (released)
			{
				const uint64_t heal = static_cast<uint64_t>(player.iMaximumHp) * zone.iReleaseHealPercent / 100u;
				const uint32_t before = player.iCurrentHp;
				player.iCurrentHp = static_cast<uint32_t>((std::min)(static_cast<uint64_t>(player.iMaximumHp),
																	 static_cast<uint64_t>(player.iCurrentHp) + heal));

				// 판단 2-1. 실제 HP가 바뀌고 틱 사건 목록에 자리가 있을 때만 이전·이후 값 차이로 회복 사건을 만든다. 적용하려던 양을 실제 회복량으로 과장하지 않는다.
				if (player.iCurrentHp != before && m_TickDamageEvents.size() < MAX_DAMAGE_EVENTS)
				{
					DAMAGE_EVENT healEvent{};
					healEvent.iTargetNetEntityId = player.iNetEntityId;
					healEvent.iAmount = player.iCurrentHp - before;
					healEvent.fPositionX = player.fPositionX;
					healEvent.fPositionY = player.fPositionY;
					healEvent.fPositionZ = player.fPositionZ;
					healEvent.isOutgoing = true;
					healEvent.iSourcePlayerId = playerId;
					healEvent.eHitFlag = DAMAGE_HIT_FLAG::HEAL;
					m_TickDamageEvents.push_back(healEvent);
				}

				continue;
			}

			if (zone.eEstherId == ESTHER_ID::INANNA)
			{
				player.iEstherZoneProtectionEndTick = protectUntil;
			}

			if (0u == player.iInvulnerableEndTick ||
				CKoukuSaydonLogicRuntime::Has_ReachedTick(protectUntil, player.iInvulnerableEndTick))
			{
				player.iInvulnerableEndTick = protectUntil;
			}

			if (pulse && PLAYER_MADNESS_FORM::NORMAL == player.eMadnessForm)
			{
				const uint32_t drain = player.iMaximumMadness * zone.iMadnessDrainPercent / 100u;
				player.iCurrentMadness = player.iCurrentMadness > drain ? player.iCurrentMadness - drain : 0u;

				if (0u == player.iCurrentMadness)
				{
					player.dMadnessRemainder = 0.;
				}
			}
		}

		iter = released ? m_EstherZones.erase(iter) : iter + 1;
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_REVIVE_PLAYER를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp), CServerGameplayContractRunner::Run_KoukuPushContracts(ServerGameplayContractTests_KoukuOverlap.cpp)
void CGameRoom::Handle_RevivePlayer(const SESSION_ID sessionId, const LostArk::Shared::C2S_REVIVE_PLAYER& revivePlayer)
{
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if ((WORLD_ID::VALTAN_ARENA != m_eWorldId && WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId) ||
		sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		return;
	}

	SERVER_PLAYER& player = playerIter->second;

	if (!Is_NewerSequence(revivePlayer.iClientSequence, player.iLastReviveSequence))
	{
		return;
	}

	player.iLastReviveSequence = revivePlayer.iClientSequence;

	if (0u != player.iCurrentHp || PLAYER_ACTION_STATE::DEAD != player.eAction)
	{
		return;
	}

	// 판단 1. A failed destination admission keeps the Mario corpse/pin for retry;
	// 마리오 복귀가 끝나기 전에 부활하면 실패한 필수 복귀 절차를 우회하므로, 마리오 구역 안에서는 부활 요청을 진행하지 않는다.
	if (player.iMarioStage || player.MarioReturnPosition)
	{
		return;
	}

	const PLAYER_RUNTIME_PROFILE* profile = m_GameplayCatalog.Find_Player(player.eCharacterClass);

	if (nullptr == profile)
	{
		return;
	}

	/* 플레이어 상태를 바꾸기 전에 두 레이드의 목적지를 준비한다.
	쿠크는 현재 관문의 시작점, 발탄은 저작된 안전 중앙을 사용한다. */
	float reviveX = player.fPositionX;
	float reviveY = player.fPositionY;
	float reviveZ = player.fPositionZ;
	float reviveYaw = player.fYawDegrees;
	const bool unadmittedCasinoFall = WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId && !Resolve_CurrentKoukuGate() &&
									  player.bKoukuFallDeath && player.KoukuFallRevivePosition;

	if (unadmittedCasinoFall)
	{
		reviveX = (*player.KoukuFallRevivePosition)[0];
		reviveY = (*player.KoukuFallRevivePosition)[1];
		reviveZ = (*player.KoukuFallRevivePosition)[2];
	}

	// 판단 2. 발탄 부활은 해당 전투의 중앙 배치를 찾아 복귀 위치를 정한다. 다른 지역의 기본 스폰을 같은 조건으로 적용하지 않는다.
	if (WORLD_ID::VALTAN_ARENA == m_eWorldId)
	{
		const WORLD_BOOTSTRAP_PLACEMENT* arenaCenter = Find_Placement("boss.valtan.center");

		if (nullptr == arenaCenter)
		{
			return;
		}

		reviveX = arenaCenter->fPositionX;
		reviveY = arenaCenter->fPositionY;
		reviveZ = arenaCenter->fPositionZ;
		reviveYaw = arenaCenter->fYawDegrees;
	}
	// 판단 2-1. 카지노 입장이 성립하지 않은 추락과 일반 쿠크 부활을 구분한다. 정상 부활 경로는 유효한 쿠크 복귀 위치를 얻어야 좌표를 채운다.
	else if (!unadmittedCasinoFall)
	{
		SERVER_NAV_POINT start{};

		if (!Resolve_KoukuRevivePosition(player, start, reviveYaw))
		{
			return;
		}

		reviveX = start.x;
		reviveY = start.y;
		reviveZ = start.z;
	}

	if (m_ServerNavigation.Is_Loaded())
	{
		SERVER_NAV_POINT projected{};

		if (!m_ServerNavigation.Project_Point(reviveX, reviveZ, projected, reviveY))
		{
			return;
		}

		// 내비게이션에서 검사를 통과한 관문 시작점을 부활 위치로 확정한다.
		reviveX = projected.x;
		reviveZ = projected.z;
		reviveY = projected.y;
	}

	// 판단 3. 부활 요청은 Prepare_KoukuTestTick보다 먼저 처리된다. 진입
	// 당시의 사망 상태를 확인할 수 있을 때 실패한 솔로 기믹의 종료를 먼저 확정한다.
	if (WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId &&
		m_KoukuSaydonPatternTest.ePhase != KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
	{
		for (auto& member : m_KoukuSaydonPatternTest.Members)
		{
			if (!member.bMarioSoloReturnRequired || member.bCompletionChainSuccessQueued ||
				member.iMarioEntrantPlayerId != player.iPlayerId ||
				member.iMarioEntrantSessionId != player.iSessionId ||
				member.iMarioEntrantNetEntityId != player.iNetEntityId)
			{
				continue;
			}

			member.bMarioSoloReturnRequired = false;
			m_strStatus = "Mario solo entrant revived; phase 2 continues after phase 1";
			break;
		}
	}

	player.fPositionX = reviveX;
	player.fPositionY = reviveY;
	player.fPositionZ = reviveZ;
	player.fYawDegrees = reviveYaw;
	player.KoukuFallRevivePosition.reset();
	player.bKoukuFallDeath = false;
	player.iCurrentHp = player.iMaximumHp;
	player.iCurrentResource = player.iMaximumResource;
	player.iResourceAccumulator = 0u;
	CPlayerSkillSystem::Reset_Gauges(player, m_GameplayCatalog);
	player.iCurrentMadness = 0u;
	player.dMadnessRemainder = 0.;
	player.iMaximumMadness = SERVER_PLAYER::MADNESS_GAUGE_MAXIMUM;
	player.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
	player.Clear_KoukuInteractionState();

	if (nullptr != Active_KoukuPlayerLedger())
	{
		player.iKoukuSuppressedPatternSequence = Active_KoukuPlayerLedger()->iPatternSequence;
	}

	player.eAction = PLAYER_ACTION_STATE::NONE;
	player.eStance = profile->eDefaultStance;
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.iActionStartTick = 0u;
	player.Clear_Attachment();
	player.Clear_PatternBindStatus();
	player.Clear_SilenceStatus();
	player.fFallVelocityY = 0.f;
	player.iFallDeathTick = 0u;
	player.fFallDeathPlaneY = 0.f;
	player.fActionElapsedSeconds = 0.f;
	player.fSkillAimDirectionX = 0.f;
	player.fSkillAimDirectionZ = 1.f;
	player.hasAppliedSkillDamage = false;
	player.iAppliedHitMask = 0;
	player.iSpawnedProjectileMask = 0;
	player.Projectiles.clear();
	m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);
	player.iComboStage = 0u;
	player.hasBufferedComboInput = false;
	player.PendingCommand.Clear();
	player.CooldownEndTickBySkillId.clear();
	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0u;
	player.TriggerMove = {};
	player.fKnockbackRemainingSeconds = 0.f;
	player.fKnockbackSpeed = 0.f;
	player.bKnockbackBallistic = player.bKnockbackCanLeaveArena = player.bArenaEjectionActive = false;
	player.fKnockbackVelocityY = player.fKnockbackLaunchY = player.fKnockbackSupportY = 0.f;
	player.iEjectionOwnerNetEntityId = INVALID_NET_ENTITY_ID;
	player.iKnockdownEndTick = 0u;
	player.iHitReactionGraceEndTick = 0u;
	// 서버가 부활을 확정한 즉시 다시 전투 참가가 가능하다고
	// 표시해 파티 전멸 복구가 전투를 이어가게 한다.
	player.isCombatReady = true;
	m_ServerTriggerSystem.Remove_Player(player.iPlayerId);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_KILL_SELF를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugKillSelf(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KILL_SELF& debugKillSelf)
{
#ifndef _DEBUG
	/* Evaluate_ValtanTest과 같은 Debug·개발
	빌드 전용 명령이다. Release 서버에서는 이 요청으로 게임
	상태를 변경하지 않는다. */
	(void)sessionId;
	(void)debugKillSelf;
	return;
#else
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);
	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}
	const auto playerIter = m_Players.find(sessionIter->second);
	if (playerIter == m_Players.end())
	{
		return;
	}

	SERVER_PLAYER& player = playerIter->second;
	// 판단 1. 체력이 이미 0이고 행동도 사망이라면 처리할 전환이 없다. 같은 디버그 명령으로 사망 처리를 두 번 실행하지 않는다.
	if (0u == player.iCurrentHp && PLAYER_ACTION_STATE::DEAD == player.eAction)
	{
		return;
	}

	player.iCurrentHp = 0u;
	player.eAction = PLAYER_ACTION_STATE::DEAD;
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.iActionStartTick = 0u;
	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0u;
	player.TriggerMove = {};
	player.fKnockbackRemainingSeconds = 0.f;
	player.fKnockbackSpeed = 0.f;
	player.iKnockdownEndTick = 0u;
	player.hasAppliedSkillDamage = false;
	player.iAppliedHitMask = 0;
	player.iSpawnedProjectileMask = 0;
	player.Projectiles.clear();
	m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);
	player.iComboStage = 0u;
	player.hasBufferedComboInput = false;
	player.PendingCommand.Clear();
#endif
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugEnterKoukuSaydonArena(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA& request)
{
#ifndef _DEBUG
	(void)sessionId;
	(void)request;
	return;
#else
	if (WORLD_ID::CHARACTER_SELECT_ARENA != m_eWorldId || 0u == request.iRequestSequence)
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);
	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}
	const auto playerIter = m_Players.find(sessionIter->second);
	if (playerIter == m_Players.end())
	{
		return;
	}
	const SERVER_PLAYER& player = playerIter->second;
	if (INVALID_SESSION_ID == player.iSessionId || CHARACTER_CLASS_ID::END == player.eCharacterClass ||
		player.strNickName.empty())
	{
		return;
	}

	const bool isAlreadyStaged = Has_PendingTransfer(m_PendingWorldTransfers, sessionId);
	// 판단 1. 같은 세션의 이동이 이미 준비됐으면 다음 이동을 추가하지 않는다. 목적지 준비를 기다리는 동안 다시 누른 입력도 한 번만 반영된다.
	if (isAlreadyStaged)
	{
		return;
	}

	SERVER_WORLD_TRANSFER_REQUEST transfer{};
	transfer.iSessionId = player.iSessionId;
	transfer.eTargetWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
	transfer.eCharacterClass = player.eCharacterClass;
	transfer.strNickName = player.strNickName;
	transfer.iVoiceType = player.iVoiceType;
	transfer.strAppearanceJson = player.strAppearanceJson;
	transfer.iHonorTitleId = player.iHonorTitleId;
	transfer.iPartyRequestSequence = request.iRequestSequence;
	transfer.CarriedInventory = player.Inventory;
	transfer.CarriedPurse = player.Purse;
	m_PendingWorldTransfers.push_back(std::move(transfer));
#endif
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_CHANGE_CHARACTER_CLASS를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_ChangeCharacterClass(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_CHANGE_CHARACTER_CLASS& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (nullptr == session || sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		return;
	}

	SERVER_PLAYER& player = playerIter->second;
	const CHARACTER_CLASS_CHANGE_RESULT result = Apply_CharacterClassChange(player, request);

	if (!Send_CharacterClassChangeResult(session, request, result, player.eCharacterClass))
	{
		session->Request_Close();
		return;
	}

	/* 직업을 바꾼 뒤에는 다른 직업 전용 장비를 착용할 수 없다. */
	// 판단 1. 직업 변경으로 장비를 실제로 벗긴 경우에만 인벤토리를 다시 보낸다. 전송에 실패하면 새 장비 상태를 모르는 세션에 종료를 요청한다.
	if (Unequip_OtherClassItems(player) && !Send_InventorySnapshot(session, 0u, player))
	{
		session->Request_Close();
	}
}

// 호출 · CGameRoom::Handle_ChangeCharacterClass
LostArk::Shared::CHARACTER_CLASS_CHANGE_RESULT CGameRoom::Apply_CharacterClassChange(
	SERVER_PLAYER& player, const LostArk::Shared::C2S_CHANGE_CHARACTER_CLASS& request)
{
	if (WORLD_ID::CHARACTER_SELECT_ARENA != m_eWorldId)
	{
		return CHARACTER_CLASS_CHANGE_RESULT::REJECTED_WRONG_WORLD;
	}

	// 판단 1. 캐릭터 선택 아레나에서도 이미 반영한 직업 변경 순번은 다시 받을 수 없다. 최신 선택이 뒤늦은 요청으로 되돌아가는 것을 막는다.
	if (!Is_NewerSequence(request.iClientSequence, player.iLastClassChangeSequence))
	{
		return CHARACTER_CLASS_CHANGE_RESULT::REJECTED_STALE_SEQUENCE;
	}

	if (!Is_Supported_Playable_Character_Class(request.eCharacterClass) ||
		nullptr == m_GameplayCatalog.Find_Player(request.eCharacterClass))
	{
		return CHARACTER_CLASS_CHANGE_RESULT::REJECTED_UNSUPPORTED_CLASS;
	}

	if (request.eCharacterClass == player.eCharacterClass)
	{
		return CHARACTER_CLASS_CHANGE_RESULT::REJECTED_SAME_CLASS;
	}

	const bool isDead = 0u == player.iCurrentHp && PLAYER_ACTION_STATE::DEAD == player.eAction;

	if ((0u == player.iCurrentHp) != (PLAYER_ACTION_STATE::DEAD == player.eAction))
	{
		return CHARACTER_CLASS_CHANGE_RESULT::REJECTED_STATE;
	}

	const PLAYER_RUNTIME_PROFILE* profile = m_GameplayCatalog.Find_Player(request.eCharacterClass);
	SERVER_PLAYER staged = player;

	// 판단 2. 사망한 상태에서 직업을 바꾸면 현재 쓰러진 위치 대신 자신에게 지정된 스폰으로 되돌릴 후보를 만든다. 유효한 배치를 확보한 뒤 새 상태에 적용한다.
	if (isDead)
	{
		const WORLD_BOOTSTRAP_PLACEMENT* spawn = Find_Placement(player.strSpawnPlacementId);

		if (nullptr == spawn || !spawn->isEnabled || WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN != spawn->eKind)
		{
			return CHARACTER_CLASS_CHANGE_RESULT::REJECTED_STATE;
		}

		staged.fPositionX = spawn->fPositionX;
		staged.fPositionY = spawn->fPositionY;
		staged.fPositionZ = spawn->fPositionZ;
		staged.fYawDegrees = spawn->fYawDegrees;

		// 판단 2-1. 내비게이션이 있으면 직업 변경 후의 후보 스폰을 해당 층의 실제 지면에 투영한다. 투영에 실패한 사본으로 살아 있는 플레이어를 덮지 않는다.
		if (m_ServerNavigation.Is_Loaded())
		{
			SERVER_NAV_POINT projected{};

			if (!m_ServerNavigation.Project_Point(staged.fPositionX, staged.fPositionZ, projected, staged.fPositionY))
			{
				return CHARACTER_CLASS_CHANGE_RESULT::REJECTED_STATE;
			}

			staged.fPositionX = projected.x;
			staged.fPositionY = projected.y;
			staged.fPositionZ = projected.z;
		}
	}

	staged.bRonaunGuard = false;
	staged.iRonaunGrantTick = 0u;
	staged.iEstherGuardEndTick = 0u;
	staged.iEstherGuardDamageTakenPercent = 0;
	staged.eCharacterClass = request.eCharacterClass;
	staged.strAppearanceJson.clear(); // 프리셋은 직업별로 관리한다. 새 직업에는 그 직업의 기본 프리셋을 사용한다.
	staged.iLastClassChangeSequence = request.iClientSequence;
	staged.fMoveGoalX = 0.f;
	staged.fMoveGoalZ = 0.f;
	staged.fMoveSpeed = profile->fMoveSpeed;
	staged.hasMoveGoal = false;
	staged.MovePath.clear();
	staged.iMovePathIndex = 0u;
	staged.iCurrentHp = profile->iMaximumHp;
	staged.iMaximumHp = profile->iMaximumHp;
	staged.iCurrentResource = profile->iMaximumResource;
	staged.iMaximumResource = profile->iMaximumResource;
	staged.iResourceAccumulator = 0u;
	staged.iCurrentMadness = 0u;
	staged.dMadnessRemainder = 0.;
	staged.iMaximumMadness = SERVER_PLAYER::MADNESS_GAUGE_MAXIMUM;
	staged.Clear_MarioControl();
	staged.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
	End_VehicleSkill(staged);
	staged.iVehicleId = INVALID_VEHICLE_ID;
	staged.bShipDockValid = false;
	staged.Clear_KoukuInteractionState();
	staged.eAction = PLAYER_ACTION_STATE::NONE;
	staged.eStance = profile->eDefaultStance;
	staged.iCurrentSkillId = INVALID_SKILL_ID;
	staged.Clear_SkillTarget();
	staged.iActionStartTick = 0u;
	staged.Clear_Attachment();
	staged.Clear_PatternBindStatus();
	staged.Clear_SilenceStatus();
	staged.TriggerMove = {};
	staged.fKnockbackRemainingSeconds = 0.f;
	staged.fKnockbackSpeed = 0.f;
	staged.iKnockdownEndTick = 0u;
	staged.iHitReactionGraceEndTick = 0u;
	staged.fActionElapsedSeconds = 0.f;
	staged.fSkillAimDirectionX = 0.f;
	staged.fSkillAimDirectionZ = 1.f;
	staged.hasAppliedSkillDamage = false;
	staged.iAppliedHitMask = 0;
	staged.iSpawnedProjectileMask = 0;
	staged.Projectiles.clear();
	staged.iComboStage = 0u;
	staged.hasBufferedComboInput = false;
	staged.PendingCommand.Clear();
	staged.hasReleasedHold = false;
	staged.CooldownEndTickBySkillId.clear();
	staged.iWaterGunCastEndTick = 0u;
	staged.iWaterGunSpeedEndTick = 0u;
	staged.isCombatReady = true;

	m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);
	player = std::move(staged);
	m_ServerTriggerSystem.Remove_Player(player.iPlayerId);

	return CHARACTER_CLASS_CHANGE_RESULT::ACCEPTED;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_SET_COOLDOWN_MODE를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_SetCooldownMode(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_SET_COOLDOWN_MODE& request)
{
	S2C_SET_COOLDOWN_MODE_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;
	result.eResult = Apply_SetCooldownMode(sessionId, request);
	result.eMode = m_eCooldownMode;

	const auto session = Find_Session(sessionId);
	CPacketWriter writer;

	if (session && Write_Message(writer, result) &&
		!session->Send_Frame(PACKET_TYPE::S2C_SET_COOLDOWN_MODE_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

// 호출 · CGameRoom::Handle_SetCooldownMode
LostArk::Shared::SET_COOLDOWN_MODE_RESULT CGameRoom::Apply_SetCooldownMode(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_SET_COOLDOWN_MODE& request)
{
	if (request.eWorldId != m_eWorldId || request.eMode >= COOLDOWN_MODE::END)
	{
		return SET_COOLDOWN_MODE_RESULT::WRONG_WORLD;
	}

	const auto owner = m_PlayerIdBySessionId.find(sessionId);

	if (owner == m_PlayerIdBySessionId.end() || !m_Players.contains(owner->second))
	{
		return SET_COOLDOWN_MODE_RESULT::INVALID_PLAYER;
	}

	auto& last = m_CooldownModeRequestSequences[sessionId];

	if (!request.iRequestSequence || static_cast<int32_t>(request.iRequestSequence - last) <= 0)
	{
		return SET_COOLDOWN_MODE_RESULT::STALE_REQUEST;
	}

	last = request.iRequestSequence;

	// 판단 1. 같은 모드를 다시 선택해도 모든 플레이어의 남은 재사용 시간을 다시 계산할 필요가 없다. 방의 모드가 달라지는 호출에서만 보정한다.
	if (m_eCooldownMode != request.eMode)
	{
		for (auto& [id, player] : m_Players)
		{
			CPlayerSkillSystem::Recalculate_Cooldowns(player, m_GameplayCatalog.Active(), m_iServerTick, request.eMode);
		}

		m_eCooldownMode = request.eMode;
	}

	return SET_COOLDOWN_MODE_RESULT::ACCEPTED;
}

// 호출 · CGameRoom::Commit_PendingPlayerCommand, CGameRoom::Execute_PlayerSkill
void CGameRoom::Apply_SkillBuffs(SERVER_PLAYER& caster, const uint32_t skillId, const uint32_t serverTick)
{
	const CGameplayCatalog& catalog = m_GameplayCatalog.Active();
	const vector<CGameplayCatalog::SKILL_BUFF_DEFINITION>* found = catalog.Find_SkillBuffs(skillId);
#ifdef _DEBUG
	/* 어느 스킬이 버프를 요청했고 카탈로그에서 찾았는지 기록한다. HUD
	누락이 조회 단계인지 이후 전달 단계인지 가를 수 있다. */
	std::cout << "[SkillBuff] skill=" << skillId << " tick=" << serverTick
			  << " definitions=" << (nullptr == found ? 0u : found->size()) << '\n';
#endif
	if (nullptr == found)
	{
		return;
	}

	vector<SERVER_PLAYER*> allies;
	allies.reserve(m_Players.size());

	for (auto& entry : m_Players)
	{
		if (LostArk::Shared::WORLD_ID::COLOSSEUM == m_eWorldId && m_iColosseumMatchId != 0u &&
			(!caster.bColosseumParticipant || caster.iColosseumMatchId != m_iColosseumMatchId ||
			 caster.iColosseumTeam >= 2u || !entry.second.bColosseumParticipant ||
			 entry.second.iColosseumMatchId != m_iColosseumMatchId ||
			 entry.second.iColosseumTeam != caster.iColosseumTeam))
		{
			continue;
		}

		allies.push_back(&entry.second);
	}

	/* 보스 약화와 일반 몬스터 기절의 허용 판정은 기존 버프 처리기가 소유한다. */
	vector<SERVER_WORLD_ENTITY*> enemies;

	// 판단 1. 적 대상 후보는 룸의 월드 개체에서 모은다. 살아 있는 보스와 몬스터만 버프 처리로 넘겨 사망한 개체와 비전투 배치를 제외한다.
	for (SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		if ((WORLD_BOOTSTRAP_KIND::BOSS == entity.eKind || WORLD_BOOTSTRAP_KIND::MONSTER == entity.eKind) &&
			0u != entity.iCurrentHp)
		{
			enemies.push_back(&entity);
		}
	}

	CServerBuffRuntime::Apply_SkillBuffs(catalog, skillId, caster, allies, enemies, serverTick);
}

NS_END
