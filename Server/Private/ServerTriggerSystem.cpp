#include "ServerTriggerSystem.h"
#include "Server_Defines.h"
#include "GameRoom.h"
#include "Gameplay/WorldCollisionContract.h"
#include "Gameplay/MaharakaWaterpangContract.h"

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 게임의 자동 진입과 G 입력은 같은 룸 동작을 호출한다. 독립 검사와 디버그 재생의 대체 동작은 호출 동안만 차용한다.
struct TRIGGER_ROOM_ACTIONS final
{
	bool Has_Target() const
	{
		return pRoom || pTargetOwner || (pTarget && *pTarget);
	}

	bool Activate_TriggerTarget(WORLD_TRIGGER_ACTION_KIND kind, const string& id) const
	{
		// 판단 1. 실제 룸이 공급되면 재생 방식에 맞춰 룸의 디버그 또는 일반 발동 경로를 사용한다. 분리된 구성의 대상 소유자는 룸이 없는 호출에서만 선택한다.
		if (pRoom)
		{
			if (bDebugPlayback)
			{
				return pRoom->Activate_DebugTriggerTarget(iDebugPlayerId, bReplay, kind, id);
			}

			return pRoom->Activate_TriggerTarget(kind, id);
		}

		if (pTargetOwner)
		{
			return pTargetOwner->Activate_TriggerTarget(kind, id);
		}

		return (*pTarget)(kind, id);
	}

	SERVER_TRIGGER_MOVE_ENTRY_RESULT Begin_MarioTriggerMove(
		const WORLD_BOOTSTRAP_PLACEMENT& trigger, SERVER_PLAYER& player, uint32_t tick) const
	{
		// 판단 1. 마리오 이동은 실제 룸이 있으면 룸이 판정한다. 없는 경우에만 별도로 전달받은 이동 소유자와 콜백을 순서대로 확인해 한 요청을 중복 실행하지 않는다.
		if (pRoom)
		{
			return pRoom->Begin_MarioTriggerMove(trigger, player, tick);
		}

		if (pMovement)
		{
			return pMovement->Begin_MarioTriggerMove(trigger, player, tick);
		}

		if (pMove && *pMove)
		{
			return (*pMove)(trigger, player, tick);
		}

		return SERVER_TRIGGER_MOVE_ENTRY_RESULT::USE_DEFAULT;
	}
	CGameRoom* pRoom;
	const SERVER_TRIGGER_TARGET_HANDLER* pTarget = nullptr;
	const SERVER_TRIGGER_MOVE_ENTRY_HANDLER* pMove = nullptr;
	const ITriggerTarget* pTargetOwner = nullptr;
	const ITriggerMove* pMovement = nullptr;
	LostArk::Shared::PLAYER_ID iDebugPlayerId{};
	bool bDebugPlayback = false;
	bool bReplay = false;
};

static constexpr float DEGREES_TO_RADIANS = 0.0174532925f;
static constexpr float RADIANS_TO_DEGREES = 57.2957795f;

/* Which trigger actions still fire the moment a player steps into the box.
	   EVERYTHING ELSE waits for the player to press G inside the box: the Server
	   offers the prompt on entry and the G request fires it (Activate_Interact /
	   Activate_Here), re-checking the volume. A row is one (world, action kind,
	   optional id prefix); WORLD_ID::END matches every world, and a null prefix
	   matches every placement id of that kind. These are scripted flows whose entry IS
	   the flow, so making them wait for G would stall the raid or the cutscene:
		PLAY_SEQUENCE, any world   cutscene / mechanic beats (Kouku Mario intro, paper, showtime)
		CLAIM_CARD_MAZE_TELESCOPE  card maze strike volume (never fired by entry or G anyway)
		VALTAN_ARENA spawn group   corridor waves (Stage_1, Stage_2, Stage_MiniBoss_Spawn)
		VALTAN_ARENA encounter     boss start (Stage_Boss)
		KOUKUSAYDON_ARENA spawn group  start-area book waves (ids Book1_Monsters, Book2_Monsters)
		BERN movePlayer            castle / library travel boxes (ids castle, castle.2, library, library.2)
	   Everything the PLAYER does to move -- Mario crossings (jump down, climb, cross a gap),
	   the Mario terminal exits, jump.*, the Valtan start box and the other Valtan movePlayer
	   boxes -- is deliberately NOT here: it waits for G. A Mario lane box still goes through
	   the room's Mario admission (SERVER_TRIGGER_MOVE_ENTRY_HANDLER) when G runs it.
	   Delete a row to make that kind G-only. Add a row to make one fire on entry.
	   An authored requiresInteract flag always wins over this table. */
// 자동 진입 처리에서 월드·트리거 동작·배치 ID 접두사를 한 행으로 대조한다.
struct AUTO_ENTRY_RULE final
{
	LostArk::Shared::WORLD_ID eWorld;
	LostArk::Server::WORLD_TRIGGER_ACTION_KIND eKind;
	const char* pIdPrefix;
};

static constexpr AUTO_ENTRY_RULE AUTO_ENTRY_RULES[] = {
	{LostArk::Shared::WORLD_ID::END, LostArk::Server::WORLD_TRIGGER_ACTION_KIND::PLAY_SEQUENCE, nullptr},
	{LostArk::Shared::WORLD_ID::END, LostArk::Server::WORLD_TRIGGER_ACTION_KIND::CLAIM_CARD_MAZE_TELESCOPE, nullptr},
	{LostArk::Shared::WORLD_ID::VALTAN_ARENA,
	 LostArk::Server::WORLD_TRIGGER_ACTION_KIND::ACTIVATE_SPAWN_GROUP,
	 nullptr},
	{LostArk::Shared::WORLD_ID::VALTAN_ARENA, LostArk::Server::WORLD_TRIGGER_ACTION_KIND::ACTIVATE_ENCOUNTER, nullptr},
	{LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA,
	 LostArk::Server::WORLD_TRIGGER_ACTION_KIND::ACTIVATE_SPAWN_GROUP,
	 "Book"},
	{LostArk::Shared::WORLD_ID::BERN, LostArk::Server::WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER, "castle"},
	{LostArk::Shared::WORLD_ID::BERN, LostArk::Server::WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER, "library"},
};

/* Valtan boss start. The Stage_Boss box starts the boss encounter and also sends
	   the player who fired it to the Stage_Boss_ArenaEntry box, at that box's centre.
	   Every player who fires it is sent, including ones who arrive after the boss is
	   already up, so a raid does not have to walk in one by one. */
static constexpr const char* VALTAN_BOSS_START_TRIGGER_ID = "Stage_Boss";
static constexpr const char* VALTAN_ARENA_ENTRY_TRIGGER_ID = "Stage_Boss_ArenaEntry";

/* Debug F1 "Normal Monster 1/2". Only these four boxes are handed to the buttons;
	   Stage_MiniBoss_Spawn, Stage_3 (a movePlayer, unrelated to Stage_2's group
	   spawn.valtan.stage03), Stage_Boss and every other box keep firing. */
static constexpr LostArk::Server::WAVE_MONSTER_BUTTON_ROW WAVE_MONSTER_BUTTON_ROWS[] = {
	{LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA,
	 LostArk::Shared::WAVE_MONSTER_BUTTON::NORMAL_MONSTER_1,
	 "Book1_Monsters",
	 "spawn.kouku.book1"},
	{LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA,
	 LostArk::Shared::WAVE_MONSTER_BUTTON::NORMAL_MONSTER_2,
	 "Book2_Monsters",
	 "spawn.kouku.book2"},
	{LostArk::Shared::WORLD_ID::VALTAN_ARENA,
	 LostArk::Shared::WAVE_MONSTER_BUTTON::NORMAL_MONSTER_1,
	 "Stage_1",
	 "spawn.valtan.stage01"},
	{LostArk::Shared::WORLD_ID::VALTAN_ARENA,
	 LostArk::Shared::WAVE_MONSTER_BUTTON::NORMAL_MONSTER_2,
	 "Stage_2",
	 "spawn.valtan.stage03"},
};

// 호출 · CServerTriggerSystem::Place_PlayerAtValtanTestBait, CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
bool CServerTriggerSystem::Update_PlayerMotion(SERVER_PLAYER& player, const float fixedDeltaSeconds) const
{
	if (PLAYER_ACTION_STATE::TRIGGER_MOVE != player.eAction && PLAYER_ACTION_STATE::WALL_CLIMB != player.eAction)
	{
		return false;
	}

	// 판단 1. 트리거 이동 상태인데 실행 정보나 지속시간이 없으면 다음 위치를 계산할 수 없다. 남은 이동 정보를 비우고 계속 잘못된 보간을 하지 않게 한다.
	if (!player.TriggerMove.isActive || player.TriggerMove.fDurationSeconds <= 0.f)
	{
		player.TriggerMove = {};
		player.eAction = PLAYER_ACTION_STATE::NONE;
		player.iActionStartTick = 0;
		player.PendingCommand.Clear();
		return false;
	}

	if (0u == player.iCurrentHp)
	{
		player.TriggerMove = {};
		return false;
	}

	SERVER_TRIGGER_MOVE& move = player.TriggerMove;

	if (move.fHeldSeconds < move.fHoldSeconds)
	{
		/* Bern travel: the player stays where they stand while the Client darkens the screen;
		   the displacement starts on the tick after the hold is used up. */
		move.fHeldSeconds = (std::min)(move.fHoldSeconds, move.fHeldSeconds + fixedDeltaSeconds);
		return true;
	}

	move.fElapsedSeconds = (std::min)(move.fDurationSeconds, move.fElapsedSeconds + fixedDeltaSeconds);

	const float ratio = move.fElapsedSeconds / move.fDurationSeconds;

	if (move.TrackSamples.empty())
	{
		player.fPositionX = move.fStartX + (move.fTargetX - move.fStartX) * ratio;
		player.fPositionY =
			move.fStartY + (move.fTargetY - move.fStartY) * ratio + 4.f * move.fArcHeight * ratio * (1.f - ratio);
		player.fPositionZ = move.fStartZ + (move.fTargetZ - move.fStartZ) * ratio;
	}
	else
	{
		/* TrackMove samples are absolute original positions.  The Server owns
		interpolation between them so every recipient sees its replicated truth,
		rather than a Client-side spline approximation. */
		const float elapsedMs = move.fElapsedSeconds * 1000.f;
		const SERVER_TRIGGER_MOVE_SAMPLE* before = &move.TrackSamples.front();
		const SERVER_TRIGGER_MOVE_SAMPLE* after = &move.TrackSamples.back();

		for (size_t index = 1u; index < move.TrackSamples.size(); ++index)
		{
			if (elapsedMs <= static_cast<float>(move.TrackSamples[index].iTimeMs))
			{
				after = &move.TrackSamples[index];
				before = &move.TrackSamples[index - 1u];
				break;
			}
		}

		const float spanMs = static_cast<float>(after->iTimeMs - before->iTimeMs);
		const float local = spanMs > 0.f ? (elapsedMs - static_cast<float>(before->iTimeMs)) / spanMs : 1.f;
		player.fPositionX = before->fPositionX + (after->fPositionX - before->fPositionX) * local;
		player.fPositionY = before->fPositionY + (after->fPositionY - before->fPositionY) * local;
		player.fPositionZ = before->fPositionZ + (after->fPositionZ - before->fPositionZ) * local;
	}

	// 판단 2. 강제 이동 경과가 끝에 닿으면 최종 목표 좌표를 정확히 적용하고 종료 상태로 전환한다. 마지막 보간의 오차가 다음 보행 시작점에 남지 않게 한다.
	if (ratio >= 1.f)
	{
		player.fPositionX = move.fTargetX;
		player.fPositionY = move.fTargetY;
		player.fPositionZ = move.fTargetZ;

		if (KOUKU_HUD_MODE::END != move.eKoukuHudModeOnArrival)
		{
			player.Clear_KoukuInteractionState();
			player.eKoukuAreaHudMode = move.eKoukuHudModeOnArrival;
			player.eMadnessForm = KOUKU_HUD_MODE::NONE == move.eKoukuHudModeOnArrival ? PLAYER_MADNESS_FORM::NORMAL
																					  : PLAYER_MADNESS_FORM::CLOWN;
		}

		move = {};
		player.eAction = PLAYER_ACTION_STATE::NONE;
		player.iActionStartTick = 0;
		player.PendingCommand.Clear();
	}

	return true;
}

// GameRoom_FixedTick.cpp의 Update_TriggersAndTransfers에서 현재 플레이어와 updateTick을 넘긴다. 진입 판정은 전달받은 전환·표시 사건 목록에 결과를 추가한다.
void CServerTriggerSystem::Evaluate_Entries(
	CGameRoom& room,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges)
{
	Evaluate_PlayerEntries({&room}, players, actionStartTick, outTransfers, outPromptEdges);
}

void CServerTriggerSystem::Evaluate_Entries(
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	const SERVER_TRIGGER_TARGET_HANDLER& activateTarget,
	vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges,
	const SERVER_TRIGGER_MOVE_ENTRY_HANDLER& moveEntry)
{
	Evaluate_PlayerEntries(
		{nullptr, &activateTarget, &moveEntry},
		players,
		actionStartTick,
		outTransfers,
		outPromptEdges);
}

void CServerTriggerSystem::Evaluate_Entries(
	const ITriggerTarget& target,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges)
{
	Evaluate_PlayerEntries(
		{nullptr, nullptr, nullptr, &target},
		players,
		actionStartTick,
		outTransfers,
		outPromptEdges);
}

void CServerTriggerSystem::Evaluate_Entries(
	const ITriggerMove& movement,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges)
{
	Evaluate_PlayerEntries(
		{nullptr, nullptr, nullptr, nullptr, &movement},
		players,
		actionStartTick,
		outTransfers,
		outPromptEdges);
}

void CServerTriggerSystem::Evaluate_PlayerEntries(
	const TRIGGER_ROOM_ACTIONS& room,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges)
{
	outTransfers.clear();
	outPromptEdges.clear();

	/* Bern travel: a player who has just landed inside another travel box does not fire it.
	   A box only fires on a fresh step in, so the castle and library pairs cannot bounce the
	   player back and forth; they have to walk out and in again. */
	unordered_set<LostArk::Shared::PLAYER_ID> landed;

	// 판단 1. 베른은 강제 이동이 끝난 참가자와 아직 이동 중인 참가자를 따로 모은다. 도착 위치의 후속 트리거를 다른 방의 일반 접촉과 같은 방식으로 중복 발동하지 않는다.
	if (LostArk::Shared::WORLD_ID::BERN == m_eWorldId)
	{
		for (const auto& [playerId, player] : players)
		{
			if (!player.Is_Human())
			{
				continue;
			}

			if (LostArk::Shared::PLAYER_ACTION_STATE::TRIGGER_MOVE == player.eAction ||
				LostArk::Shared::PLAYER_ACTION_STATE::WALL_CLIMB == player.eAction)
			{
				m_TriggerMoveInFlight.insert(playerId);
			}
			else if (0u != m_TriggerMoveInFlight.erase(playerId))
			{
				landed.insert(playerId);
			}
		}
	}

	for (RUNTIME_TRIGGER& trigger : m_Triggers)
	{
		/* The telescope box is a strike volume the room measures the hammer
		   against; walking into it runs nothing and offers nothing. */
		if (!trigger.Definition.TriggerActions.empty() &&
			WORLD_TRIGGER_ACTION_KIND::CLAIM_CARD_MAZE_TELESCOPE == trigger.Definition.TriggerActions.front().eKind)
		{
			continue;
		}

		/* Debug rooms hand the four wave-monster boxes to the F1 buttons: walking
		   in neither raises the wave nor offers G. Release never sets the flag. */
		if (Is_WaveMonsterSuppressed(trigger))
		{
			continue;
		}

		/* A box that does not fire on entry only offers itself: the player presses
		   G inside it and the Server checks the volume again. */
		const bool firesOnEntry = Fires_OnEntry(trigger);
		unordered_set<LostArk::Shared::PLAYER_ID> currentInside;

		for (auto& [playerId, player] : players)
		{
			if (!player.Is_Human())
			{
				continue;
			}

			// 판단 2. 트리거 내부 판정은 살아 있고 실제 영역에 든 플레이어에만 적용한다. 사망했거나 밖에 선 플레이어를 이번 틱의 진입자로 세지 않는다.
			if (0u == player.iCurrentHp || !Contains(trigger, player))
			{
				continue;
			}

			// Keep membership unset during the jump: landing creates the entry edge.
			if (m_eWorldId == LostArk::Shared::WORLD_ID::MAHARAKA && player.TriggerMove.isActive &&
				!trigger.Definition.TriggerActions.empty() &&
				trigger.Definition.TriggerActions.front().eKind == WORLD_TRIGGER_ACTION_KIND::PLAY_SEQUENCE &&
				trigger.Definition.TriggerActions.front().strTargetId ==
					LostArk::Shared::MAHARAKA_WATERPANG_INTRO_INSTANCE)
			{
				continue;
			}

			currentInside.insert(playerId);

			const bool wasInside = trigger.PlayersInside.contains(playerId);

			if (!firesOnEntry)
			{
				/* It offers, once, on the edge. A spent one-shot (a test that kept
				   the latch, see Set_HonourTriggerOnce) has nothing left to offer. */
				if (!wasInside && !(trigger.Definition.isTriggerOnce && trigger.hasFired))
				{
					outPromptEdges.push_back({playerId, trigger.Definition.strPlacementId, true});
				}

				continue;
			}

			if (wasInside || landed.contains(playerId) || (trigger.Definition.isTriggerOnce && trigger.hasFired))
			{
				continue;
			}

			bool fired = false;
			const auto ownedEntry =
				WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER == trigger.Definition.TriggerActions.front().eKind
					? room.Begin_MarioTriggerMove(trigger.Definition, player, actionStartTick)
					: SERVER_TRIGGER_MOVE_ENTRY_RESULT::USE_DEFAULT;

			if (SERVER_TRIGGER_MOVE_ENTRY_RESULT::RETRY_WHILE_INSIDE == ownedEntry)
			{
				/* Contact was detected but not admitted. Do not turn a
				   temporary authority lock into a consumed entry edge. */
				currentInside.erase(playerId);
				continue;
			}

			if (SERVER_TRIGGER_MOVE_ENTRY_RESULT::STARTED == ownedEntry)
			{
				fired = true;
				player.TriggerMove.strSourcePlacementId = trigger.Definition.strPlacementId;
			}
			else
			{
				fired = Run_Action(trigger, player, actionStartTick, outTransfers, room);
			}

			// 판단 3. 실제로 발동한 뒤에만 진입을 기록하고 이동이 시작됐는지 추적한다. 다음 평가 전에 짧은 이동이 끝났더라도 도착 사건을 놓치지 않게 한다.
			if (fired)
			{
				Log_Fire(trigger, playerId, "ENTER");

				/* A Bern move can finish before the next evaluation sees it in flight, so the
				   landing is recorded the moment it starts. */
				if (LostArk::Shared::WORLD_ID::BERN == m_eWorldId &&
					(LostArk::Shared::PLAYER_ACTION_STATE::TRIGGER_MOVE == player.eAction ||
					 LostArk::Shared::PLAYER_ACTION_STATE::WALL_CLIMB == player.eAction))
				{
					m_TriggerMoveInFlight.insert(playerId);
				}

				/* An owned entry fires without going through Run_Action, so the
				   one-shot latch is still set here for that path. It is a no-op
				   unless Set_HonourTriggerOnce kept isTriggerOnce. */
				if (trigger.Definition.isTriggerOnce)
				{
					trigger.hasFired = true;
				}
			}
			else if (
				LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId &&
				WORLD_TRIGGER_ACTION_KIND::PLAY_SEQUENCE == trigger.Definition.TriggerActions.front().eKind)
			{
				// Raid admission may wait for another player's G-key transfer. A
				// rejected sequence must not consume this player's only entry edge.
				currentInside.erase(playerId);
			}
			else if (
				LostArk::Shared::PLAYER_ACTION_STATE::NONE != player.eAction &&
				LostArk::Shared::PLAYER_ACTION_STATE::TRIGGER_MOVE != player.eAction &&
				LostArk::Shared::PLAYER_ACTION_STATE::WALL_CLIMB != player.eAction &&
				(WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER == trigger.Definition.TriggerActions.front().eKind ||
				 WORLD_TRIGGER_ACTION_KIND::CHANGE_LEVEL == trigger.Definition.TriggerActions.front().eKind))
			{
				/* Only a box that fires on entry gets here. Contact was made while
				   the player was busy (skill, hit reaction), so the entry edge is
				   not spent: the next tick tries again until the action ends or they
				   leave. A trigger move in flight is excluded so a box crossed
				   mid-arc never chains into another teleport. */
				currentInside.erase(playerId);
			}
		}

		/* Leaving withdraws the offer, so a Client never keeps a prompt for a
		   box it has walked out of. */
		if (!firesOnEntry)
		{
			for (const LostArk::Shared::PLAYER_ID previous : trigger.PlayersInside)
			{
				if (!currentInside.contains(previous))
				{
					outPromptEdges.push_back({previous, trigger.Definition.strPlacementId, false});
				}
			}
		}

		trigger.PlayersInside = std::move(currentInside);
	}
}

// GameRoom_PartyWorld.cpp에서 특정 배치 ID의 상호작용을 요청할 때 사용한다. 서버가 해당 플레이어와 트리거 상태를 확인한 뒤 동작을 적용한다.
bool CServerTriggerSystem::Activate_Interact(
	CGameRoom& room,
	const LostArk::Shared::PLAYER_ID playerId,
	const string& triggerPlacementId,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers)
{
	return Activate_Placement({&room}, playerId, triggerPlacementId, players, actionStartTick, outTransfers);
}

bool CServerTriggerSystem::Activate_Interact(
	const LostArk::Shared::PLAYER_ID playerId,
	const string& triggerPlacementId,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	const SERVER_TRIGGER_TARGET_HANDLER& activateTarget,
	const SERVER_TRIGGER_MOVE_ENTRY_HANDLER& moveEntry)
{
	return Activate_Placement(
		{nullptr, &activateTarget, &moveEntry},
		playerId,
		triggerPlacementId,
		players,
		actionStartTick,
		outTransfers);
}

bool CServerTriggerSystem::Activate_Interact(
	const ITriggerTarget& target,
	const LostArk::Shared::PLAYER_ID playerId,
	const string& triggerPlacementId,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers)
{
	return Activate_Placement(
		{nullptr, nullptr, nullptr, &target},
		playerId,
		triggerPlacementId,
		players,
		actionStartTick,
		outTransfers);
}

bool CServerTriggerSystem::Activate_Interact(
	const ITriggerMove& movement,
	const LostArk::Shared::PLAYER_ID playerId,
	const string& triggerPlacementId,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers)
{
	return Activate_Placement(
		{nullptr, nullptr, nullptr, nullptr, &movement},
		playerId,
		triggerPlacementId,
		players,
		actionStartTick,
		outTransfers);
}

bool CServerTriggerSystem::Activate_Placement(
	const TRIGGER_ROOM_ACTIONS& room,
	const LostArk::Shared::PLAYER_ID playerId,
	const string& triggerPlacementId,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers)
{
	const auto found = players.find(playerId);

	if (players.end() == found || 0u == found->second.iCurrentHp || Is_KeyDebounced(playerId, actionStartTick))
	{
		return false;
	}

	for (RUNTIME_TRIGGER& trigger : m_Triggers)
	{
		if (trigger.Definition.strPlacementId != triggerPlacementId || trigger.Definition.TriggerActions.empty() ||
			Fires_OnEntry(trigger) || Is_WaveMonsterSuppressed(trigger) ||
			WORLD_TRIGGER_ACTION_KIND::CLAIM_CARD_MAZE_TELESCOPE == trigger.Definition.TriggerActions.front().eKind ||
			(trigger.Definition.isTriggerOnce && trigger.hasFired))
		{
			continue;
		}

		/* The offer was sent when they entered; they may have walked out since,
		   so membership is tested again rather than trusted. */
		// 판단 1. 배치 ID를 명시한 키 입력도 플레이어가 현재 그 트리거 안에 있어야 한다. ID 일치만으로 먼 곳의 장치를 작동시키지 않는다.
		if (!Contains(trigger, found->second))
		{
			return false;
		}

		const bool fired = Run_KeyTrigger(trigger, found->second, actionStartTick, outTransfers, room);

		if (fired)
		{
			Log_Fire(trigger, playerId, "KEY");
			m_LastKeyActivationTick[playerId] = actionStartTick;
		}

		return fired;
	}

	return false;
}

// GameRoom_PartyWorld.cpp에서 현재 위치의 상호작용을 처리할 때 사용한다. 처리 건수로 활성화된 트리거가 있었는지 구분한다.
uint32_t CServerTriggerSystem::Activate_Here(
	CGameRoom& room,
	const LostArk::Shared::PLAYER_ID playerId,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers)
{
	return Activate_Overlaps({&room}, playerId, players, actionStartTick, outTransfers);
}

uint32_t CServerTriggerSystem::Activate_Here(
	const LostArk::Shared::PLAYER_ID playerId,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	const SERVER_TRIGGER_TARGET_HANDLER& activateTarget,
	const SERVER_TRIGGER_MOVE_ENTRY_HANDLER& moveEntry)
{
	return Activate_Overlaps({nullptr, &activateTarget, &moveEntry}, playerId, players, actionStartTick, outTransfers);
}

uint32_t CServerTriggerSystem::Activate_Here(
	const ITriggerTarget& target,
	const LostArk::Shared::PLAYER_ID playerId,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers)
{
	return Activate_Overlaps({nullptr, nullptr, nullptr, &target}, playerId, players, actionStartTick, outTransfers);
}

uint32_t CServerTriggerSystem::Activate_Overlaps(
	const TRIGGER_ROOM_ACTIONS& room,
	const LostArk::Shared::PLAYER_ID playerId,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers)
{
	const auto found = players.find(playerId);

	if (players.end() == found || 0u == found->second.iCurrentHp || Is_KeyDebounced(playerId, actionStartTick))
	{
		return 0u;
	}

	uint32_t used = 0u;

	for (RUNTIME_TRIGGER& trigger : m_Triggers)
	{
		/* The telescope box is a strike volume the room measures the hammer
		   against; G inside it runs nothing, exactly like walking in. A box that
		   fires on entry is not G's to run either. */
		if (trigger.Definition.TriggerActions.empty() ||
			WORLD_TRIGGER_ACTION_KIND::CLAIM_CARD_MAZE_TELESCOPE == trigger.Definition.TriggerActions.front().eKind ||
			Fires_OnEntry(trigger) || Is_WaveMonsterSuppressed(trigger) ||
			(trigger.Definition.isTriggerOnce && trigger.hasFired) || !Contains(trigger, found->second))
		{
			continue;
		}

		if (Run_KeyTrigger(trigger, found->second, actionStartTick, outTransfers, room))
		{
			Log_Fire(trigger, playerId, "KEY");
			++used;
		}
	}

	// 판단 1. 겹친 트리거 중 실제로 하나 이상 발동했을 때만 마지막 키 틱을 갱신한다. 실행 가능한 장치가 없었던 입력까지 다음 시도의 재입력 제한에 넣지 않는다.
	if (0u != used)
	{
		m_LastKeyActivationTick[playerId] = actionStartTick;
	}

	return used;
}

void CServerTriggerSystem::Set_WorldId(const LostArk::Shared::WORLD_ID worldId)
{
	m_eWorldId = worldId;
}

void CServerTriggerSystem::Set_FireLog(ITriggerLog& log)
{
	m_FireLog = {};
	m_pTriggerLog = &log;
}

void CServerTriggerSystem::Set_FireLog(function<void(const string&)> sink)
{
	m_pTriggerLog = nullptr;
	m_FireLog = std::move(sink);
}

void CServerTriggerSystem::Set_Navigation(const CServerNavigation& navigation)
{
	m_pNavigation = &navigation;
}

void CServerTriggerSystem::Set_GroundSampler(function<bool(float, float, float&)> sampler)
{
	m_pNavigation = nullptr;
	m_GroundSampler = std::move(sampler);
}

void CServerTriggerSystem::Set_HonourTriggerOnce(const bool honour)
{
	m_bHonourTriggerOnce = honour;
}

void CServerTriggerSystem::Set_SuppressWaveMonsterTriggers(const bool suppress)
{
	m_bSuppressWaveMonsterTriggers = suppress;
}

// 호출 · CGameRoom::Handle_DebugResummonWaveMonsters(GameRoom_PartyWorld.cpp)
const LostArk::Server::WAVE_MONSTER_BUTTON_ROW* CServerTriggerSystem::Find_WaveMonsterButton(
	const LostArk::Shared::WORLD_ID worldId, const LostArk::Shared::WAVE_MONSTER_BUTTON button)
{
	for (const WAVE_MONSTER_BUTTON_ROW& row : WAVE_MONSTER_BUTTON_ROWS)
	{
		if (row.eWorld == worldId && row.eButton == button)
		{
			return &row;
		}
	}

	return nullptr;
}

// 호출 · CServerTriggerSystem::Is_WaveMonsterSuppressed
bool CServerTriggerSystem::Is_WaveMonsterTrigger(
	const LostArk::Shared::WORLD_ID worldId, const WORLD_BOOTSTRAP_PLACEMENT& placement)
{
	if (WORLD_BOOTSTRAP_KIND::TRIGGER_BOX != placement.eKind || 1u != placement.TriggerActions.size() ||
		WORLD_TRIGGER_ACTION_KIND::ACTIVATE_SPAWN_GROUP != placement.TriggerActions.front().eKind)
	{
		return false;
	}

	const string& spawnGroupId = placement.TriggerActions.front().strTargetId;

	for (const WAVE_MONSTER_BUTTON_ROW& row : WAVE_MONSTER_BUTTON_ROWS)
	{
		// 판단 1. 웨이브 버튼은 월드·배치 ID·소환 그룹이 모두 같은 등록 행으로 식별한다. 같은 종류의 소환 동작을 쓰는 다른 트리거는 여기에 포함되지 않는다.
		if (row.eWorld == worldId && placement.strPlacementId == row.pTriggerPlacementId &&
			spawnGroupId == row.pSpawnGroupId)
		{
			return true;
		}
	}

	return false;
}

// 주요 호출 · CGameRoom::Leave(GameRoom_Admission.cpp), CGameRoom::Apply_DebugReturnToKoukuStart(GameRoom_KoukuPlayerCommands.cpp)
void CServerTriggerSystem::Remove_Player(const LostArk::Shared::PLAYER_ID playerId)
{
	for (RUNTIME_TRIGGER& trigger : m_Triggers)
	{
		trigger.PlayersInside.erase(playerId);
	}

	m_LastKeyActivationTick.erase(playerId);
	m_TriggerMoveInFlight.erase(playerId);
}

// 호출 · CGameRoom::Stop_KoukuRaid(GameRoom_KoukuRaidFlow.cpp), CGameRoom::Finish_MaharakaWaterpangMatch(GameRoom_MaharakaAI.cpp)
void CServerTriggerSystem::Reset_SequenceActivation(const string& instanceId)
{
	for (RUNTIME_TRIGGER& trigger : m_Triggers)
	{
		for (const WORLD_TRIGGER_ACTION& action : trigger.Definition.TriggerActions)
		{
			// 판단 1. 재생을 끝낸 인스턴스를 가리키는 시퀀스 동작만 1회 발동 표시를 푼다. 같은 방에 있는 다른 시퀀스의 발동 기록은 유지한다.
			if (action.eKind == WORLD_TRIGGER_ACTION_KIND::PLAY_SEQUENCE && action.strTargetId == instanceId)
			{
				trigger.hasFired = false;
				break;
			}
		}
	}
}

// 검사 호출 · CServerGameplayContractRunner::Run_WorldPlayback(ServerGameplayContractTests_WorldPlayback.cpp)
LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT CServerTriggerSystem::Debug_Activate(
	CGameRoom& room,
	const LostArk::Shared::PLAYER_ID playerId,
	const string& triggerId,
	const bool replay,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t tick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& transfers)
{
	TRIGGER_ROOM_ACTIONS actions{&room};
	actions.iDebugPlayerId = playerId;
	actions.bDebugPlayback = true;
	actions.bReplay = replay;

	return Debug_ActivateTarget(playerId, triggerId, replay, players, tick, transfers, actions);
}

LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT CServerTriggerSystem::Debug_Activate(
	const LostArk::Shared::PLAYER_ID playerId,
	const string& triggerId,
	const bool replay,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t tick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& transfers,
	const ITriggerTarget& target)
{
	return Debug_ActivateTarget(
		playerId,
		triggerId,
		replay,
		players,
		tick,
		transfers,
		{nullptr, nullptr, nullptr, &target});
}

LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT CServerTriggerSystem::Debug_ActivateTarget(
	const LostArk::Shared::PLAYER_ID playerId,
	const string& triggerId,
	const bool replay,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t tick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& transfers,
	const TRIGGER_ROOM_ACTIONS& actions)
{
	using Result = LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT;
#ifndef _DEBUG
	(void)playerId;
	(void)triggerId;
	(void)replay;
	(void)players;
	(void)tick;
	(void)transfers;
	(void)actions;
	return Result::DISABLED;
#else
	const auto player = players.find(playerId);
	if (player == players.end() || !player->second.iCurrentHp || player->second.TriggerMove.isActive)
	{
		return Result::INVALID_PLAYER;
	}

	for (RUNTIME_TRIGGER& trigger : m_Triggers)
	{
		if (trigger.Definition.strPlacementId != triggerId)
		{
			continue;
		}

		if (!replay && trigger.Definition.isTriggerOnce && trigger.hasFired)
		{
			return Result::ALREADY_USED;
		}

		// 판단 1. 디버그는 진입 조건만 건너뛴다. 트리거의 실제 동작과 한 번 실행한 기록은 일반 진입과 공유한다.
		if (!Run_Action(trigger, player->second, tick, transfers, actions))
		{
			return Result::ACTION_REJECTED;
		}

		return Result::ACCEPTED;
	}
	return Result::INVALID_TARGET;
#endif
}

// 주요 호출 · CServerTriggerSystem::Contains, CGameRoom::Collect_ValtanEntryParticipants(GameRoom_GateProgress.cpp)
bool CServerTriggerSystem::Contains_Placement(const WORLD_BOOTSTRAP_PLACEMENT& box, const SERVER_PLAYER& player)
{
	const float deltaX = player.fPositionX - box.fPositionX;
	const float deltaZ = player.fPositionZ - box.fPositionZ;
	const float yaw = box.fYawDegrees * DEGREES_TO_RADIANS;
	const float cosine = std::cos(yaw);
	const float sine = std::sin(yaw);
	const float localX = cosine * deltaX - sine * deltaZ;
	const float localZ = sine * deltaX + cosine * deltaZ;
	const float playerCenterY = player.fPositionY + LostArk::Shared::WorldCollision::PLAYER_CENTER_OFFSET_Y;

	return std::abs(localX) <= box.fHalfExtentX + LostArk::Shared::WorldCollision::PLAYER_HALF_EXTENT_X &&
		   std::abs(playerCenterY - box.fPositionY) <=
			   box.fHalfExtentY + LostArk::Shared::WorldCollision::PLAYER_HALF_EXTENT_Y &&
		   std::abs(localZ) <= box.fHalfExtentZ + LostArk::Shared::WorldCollision::PLAYER_HALF_EXTENT_Z;
}

// 주요 호출 · CServerTriggerSystem::Place_PlayerAtValtanArenaEntry, CServerTriggerSystem::Place_PlayerAtValtanTestBait
bool CServerTriggerSystem::Begin_MovePlayer(
	SERVER_PLAYER& player, const WORLD_TRIGGER_ACTION& action, const uint32_t actionStartTick)
{
	if (PLAYER_ACTION_STATE::NONE != player.eAction || 0u == player.iCurrentHp || 0u == actionStartTick ||
		WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER != action.eKind)
	{
		return false;
	}

	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0;
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.fActionElapsedSeconds = 0.f;
	player.iComboStage = 0;
	player.hasBufferedComboInput = false;
	player.PendingCommand.Clear();
	player.TriggerMove = {};

	const bool wallClimb = WORLD_TRIGGER_MOVE_STYLE::WALL_CLIMB == action.eMoveStyle;

	// 판단 1. 벽 타기는 경로의 첫 표본과 끝 표본으로 출발점·도착점·시간을 정한다. 두 점이 없으면 플레이어의 강제 이동 상태를 만들지 않는다.
	if (wallClimb && action.TrackSamples.size() < 2u)
	{
		return false;
	}

	player.TriggerMove.fStartX = wallClimb ? action.TrackSamples.front().fPositionX : player.fPositionX;
	player.TriggerMove.fStartY = wallClimb ? action.TrackSamples.front().fPositionY : player.fPositionY;
	player.TriggerMove.fStartZ = wallClimb ? action.TrackSamples.front().fPositionZ : player.fPositionZ;
	player.TriggerMove.fTargetX = wallClimb ? action.TrackSamples.back().fPositionX : action.fTargetX;
	player.TriggerMove.fTargetY = wallClimb ? action.TrackSamples.back().fPositionY : action.fTargetY;
	player.TriggerMove.fTargetZ = wallClimb ? action.TrackSamples.back().fPositionZ : action.fTargetZ;
	player.TriggerMove.fDurationSeconds =
		wallClimb ? static_cast<float>(action.TrackSamples.back().iTimeMs) / 1000.f : action.fDurationSeconds;
	player.TriggerMove.fElapsedSeconds = 0.f;
	player.TriggerMove.fArcHeight = wallClimb ? 0.f : action.fArcHeight;

	// 판단 2. 벽 타기의 표본은 플레이어의 강제 이동 상태가 소유하도록 복사한다. 이후 각 틱은 시작 시 승인한 경로와 시간으로 이동을 진행한다.
	if (wallClimb)
	{
		player.TriggerMove.TrackSamples.reserve(action.TrackSamples.size());

		for (const WORLD_TRIGGER_MOVE_SAMPLE& sample : action.TrackSamples)
		{
			player.TriggerMove.TrackSamples.push_back(
				{sample.iTimeMs, sample.fPositionX, sample.fPositionY, sample.fPositionZ});
		}

		player.fPositionX = player.TriggerMove.fStartX;
		player.fPositionY = player.TriggerMove.fStartY;
		player.fPositionZ = player.TriggerMove.fStartZ;
		player.fYawDegrees = action.fFacingYawDegrees;
	}

	player.TriggerMove.eKoukuHudModeOnArrival = action.eKoukuHudModeOnArrival;
	player.TriggerMove.isActive = true;

	const float deltaX = action.fTargetX - player.fPositionX;
	const float deltaZ = action.fTargetZ - player.fPositionZ;

	if (!wallClimb && deltaX * deltaX + deltaZ * deltaZ > 0.000001f)
	{
		player.fYawDegrees = std::atan2(deltaX, deltaZ) * RADIANS_TO_DEGREES;
	}

	player.eAction = wallClimb ? PLAYER_ACTION_STATE::WALL_CLIMB : PLAYER_ACTION_STATE::TRIGGER_MOVE;
	player.iActionStartTick = actionStartTick;

	return true;
}

// 주요 호출 · CGameRoom::Evaluate_ValtanPatternFlowStart(GameRoom_ValtanTest.cpp), CGameRoom::Prepare_ValtanTimelineRowBeforeBrain(GameRoom_ValtanTest.cpp)
bool CServerTriggerSystem::Place_PlayerAtValtanTestBait(SERVER_PLAYER& player, const uint32_t actionStartTick) const
{
	WORLD_TRIGGER_ACTION move{};

	if (!Build_ValtanStageBypassMove("Stage_Boss", move) || !Begin_MovePlayer(player, move, actionStartTick))
	{
		return false;
	}

	return Update_PlayerMotion(player, move.fDurationSeconds) &&
		   LostArk::Shared::PLAYER_ACTION_STATE::NONE == player.eAction;
}

// 주요 호출 · CServerTriggerSystem::Activate_Here, CServerTriggerSystem::Activate_Interact
bool CServerTriggerSystem::Contains(const RUNTIME_TRIGGER& trigger, const SERVER_PLAYER& player)
{
	return Contains_Placement(trigger.Definition, player);
}

// 호출 · CGameRoom::Apply_DebugReturnToKoukuStart(GameRoom_KoukuPlayerCommands.cpp), CGameRoom::Reset_ReplayableArenaWhenEmpty(GameRoom_WorldEntities.cpp)
bool CServerTriggerSystem::Initialize(
	const vector<WORLD_BOOTSTRAP_PLACEMENT>& placements, string& outStatus, const bool enableDebugValtanStageBypass)
{
	vector<RUNTIME_TRIGGER> staged;

	for (const WORLD_BOOTSTRAP_PLACEMENT& placement : placements)
	{
		// The room owns this collider's timed all-player vote; entry and G cannot bypass consent.
		// 판단 1. 발탄 집결 상자는 룸이 참가자 전원의 시간 조건으로 판정한다. 일반 진입 트리거 목록에 동시에 넣어 개인 진입만으로 같은 이벤트가 발동되지 않게 한다.
		if (m_eWorldId == LostArk::Shared::WORLD_ID::VALTAN_ARENA && placement.strPlacementId == "Stage_Boss_Assembly")
		{
			continue;
		}

		if (WORLD_BOOTSTRAP_KIND::TRIGGER_BOX != placement.eKind || !placement.isEnabled)
		{
			continue;
		}

		if (1u != placement.TriggerActions.size() ||
			(WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER != placement.TriggerActions.front().eKind &&
			 WORLD_TRIGGER_ACTION_KIND::CHANGE_LEVEL != placement.TriggerActions.front().eKind &&
			 WORLD_TRIGGER_ACTION_KIND::ACTIVATE_SPAWN_GROUP != placement.TriggerActions.front().eKind &&
			 WORLD_TRIGGER_ACTION_KIND::ACTIVATE_ENCOUNTER != placement.TriggerActions.front().eKind &&
			 WORLD_TRIGGER_ACTION_KIND::PLAY_SEQUENCE != placement.TriggerActions.front().eKind &&
			 WORLD_TRIGGER_ACTION_KIND::CLAIM_CARD_MAZE_TELESCOPE != placement.TriggerActions.front().eKind))
		{
			outStatus = "Enabled trigger requires one supported action: " + placement.strPlacementId;
			return false;
		}

		RUNTIME_TRIGGER runtime{placement};

		/* Product decision (2026-09-19): every authored trigger fires again for
		   every player, any number of times. The authored triggerOnce flag stays
		   in the data and in MapTool, but it used to become a room-wide latch: the
		   first player who fired the box spent it for everyone after them, and it
		   only cleared when the room emptied (Character Select, Valtan, Kouku; Bern
		   and the training ground never reset). Only a test opts back in. */
		if (!m_bHonourTriggerOnce)
		{
			runtime.Definition.isTriggerOnce = false;
		}

		staged.push_back(std::move(runtime));
	}

	m_Triggers = std::move(staged);
#ifdef _DEBUG
	m_bDebugValtanStageBypass = enableDebugValtanStageBypass;
#else
	(void)enableDebugValtanStageBypass;
	m_bDebugValtanStageBypass = false;
#endif
	outStatus = "Initialized server triggers: " + std::to_string(m_Triggers.size()) +
				(m_bDebugValtanStageBypass ? ", ValtanStageBypass=1" : "");

	return true;
}

// 주요 호출 · CServerTriggerSystem::Fires_OnEntry, CServerTriggerSystem::Place_PlayerAtValtanTestBait
bool CServerTriggerSystem::Build_ValtanStageBypassMove(
	const string& triggerPlacementId, WORLD_TRIGGER_ACTION& outAction)
{
	/* These destinations stop just before the next authored trigger. The player
	still walks into every next stage deliberately, while the long blocked route
	and its unkillable test monsters no longer prevent reaching Valtan. */
	// CServerTriggerSystem::Build_ValtanStageBypassMove에서 특정 트리거 배치에 대응하는 목적지 좌표를 보관해 해당 진입 동작에서 사용할 위치를 찾는다.
	struct BYPASS_DESTINATION final
	{
		const char* pTriggerPlacementId;
		float x;
		float y;
		float z;
		float duration;
		float arcHeight;
	};

	/* Stage_1, Stage_2 and Stage_MiniBoss are deliberately absent. Stage_1 and
	Stage_2 build their spawn-group waves and Stage_MiniBoss now authors the
	Lugaru entrance move that places the party under the entrance camera shot,
	so all three have to run their real actions. Stage_2 used to hop 7 m toward
	Stage_3 instead of spawning spawn.valtan.stage03. Stage_3 is absent as well:
	it authors the cliff move in Gameplay.world.json, so that authored action is
	the only truth. The remaining rows keep the shortcut, which is still how boss
	work reaches Valtan without clearing the whole corridor. */
	static constexpr BYPASS_DESTINATION DESTINATIONS[] = {{"Stage_Boss", 154.296f, 22.970f, -125.219f, 0.01f, 0.f}};

	const auto found = std::ranges::find(DESTINATIONS, triggerPlacementId, &BYPASS_DESTINATION::pTriggerPlacementId);

	if (std::end(DESTINATIONS) == found)
	{
		return false;
	}

	WORLD_TRIGGER_ACTION staged{};
	staged.eKind = WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER;
	staged.fTargetX = found->x;
	staged.fTargetY = found->y;
	staged.fTargetZ = found->z;
	staged.fDurationSeconds = found->duration;
	staged.fArcHeight = found->arcHeight;
	outAction = staged;

	return true;
}

// 호출 · CServerTriggerSystem::Debug_Activate, CServerTriggerSystem::Run_Trigger
bool CServerTriggerSystem::Run_Action(
	RUNTIME_TRIGGER& trigger,
	SERVER_PLAYER& player,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	const TRIGGER_ROOM_ACTIONS& room) const
{
	const WORLD_TRIGGER_ACTION& action = trigger.Definition.TriggerActions.front();
	bool fired = false;

	if (WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER == action.eKind)
	{
		fired = Begin_MovePlayer(player, action, actionStartTick);

		// 판단 1. 트리거가 실제로 이동을 시작시켰을 때만 출발 배치 ID를 기록한다. 거절된 이동을 다음 틱의 진행 중 트리거로 취급하지 않는다.
		if (fired)
		{
			player.TriggerMove.strSourcePlacementId = trigger.Definition.strPlacementId;

			/* Every Bern movement box travels behind a blackout: hold the player in place until
			   the Client screen is dark (Shared BERN_TRAVEL_HOLD_MS). Other worlds move at once. */
			if (LostArk::Shared::WORLD_ID::BERN == m_eWorldId)
			{
				player.TriggerMove.fHoldSeconds = static_cast<float>(LostArk::Shared::BERN_TRAVEL_HOLD_MS) / 1000.f;
			}
		}
	}
	else if (WORLD_TRIGGER_ACTION_KIND::CHANGE_LEVEL == action.eKind)
	{
		SERVER_WORLD_TRANSFER_REQUEST transfer{};
		fired = Build_WorldTransfer(player, action, transfer, m_eWorldId);

		if (fired)
		{
			outTransfers.push_back(std::move(transfer));
		}
	}
	// 판단 2. 발탄 전용 시작 트리거는 보스 활성화와 플레이어 입구 이동을 구분한다. 이미 보스가 떠 있어 재활성화가 거절되는 경우도 입장 정책에 맞춰 처리한다.
	else if (
		WORLD_TRIGGER_ACTION_KIND::ACTIVATE_ENCOUNTER == action.eKind &&
		LostArk::Shared::WORLD_ID::VALTAN_ARENA == m_eWorldId &&
		VALTAN_BOSS_START_TRIGGER_ID == trigger.Definition.strPlacementId && room.Has_Target())
	{
		/* Start the boss, then send this player to the arena entrance. The start is
		   refused once the boss is up, which is fine: a later player is still sent. The
		   trigger counts as fired when the player was sent. A player who is busy (skill,
		   hit reaction) is not sent; the boss start is unaffected and stepping out and
		   back in sends them. Without an entrance box only the start runs. */
		fired = room.Activate_TriggerTarget(action.eKind, action.strTargetId);

		if (Place_PlayerAtValtanArenaEntry(player, actionStartTick))
		{
			player.TriggerMove.strSourcePlacementId = trigger.Definition.strPlacementId;
			fired = true;
		}
	}
	else if (
		(WORLD_TRIGGER_ACTION_KIND::ACTIVATE_SPAWN_GROUP == action.eKind ||
		 WORLD_TRIGGER_ACTION_KIND::ACTIVATE_ENCOUNTER == action.eKind ||
		 WORLD_TRIGGER_ACTION_KIND::PLAY_SEQUENCE == action.eKind ||
		 WORLD_TRIGGER_ACTION_KIND::CLAIM_CARD_MAZE_TELESCOPE == action.eKind) &&
		room.Has_Target())
	{
		fired = room.Activate_TriggerTarget(action.eKind, action.strTargetId);
	}

	if (fired && trigger.Definition.isTriggerOnce)
	{
		trigger.hasFired = true;
	}

	return fired;
}

// 호출 · CServerTriggerSystem::Run_Action
bool CServerTriggerSystem::Place_PlayerAtValtanArenaEntry(SERVER_PLAYER& player, const uint32_t actionStartTick) const
{
	auto entry = m_Triggers.begin();

	for (; entry != m_Triggers.end(); ++entry)
	{
		const RUNTIME_TRIGGER& trigger = *entry;

		if (VALTAN_ARENA_ENTRY_TRIGGER_ID == trigger.Definition.strPlacementId)
		{
			break;
		}
	}

	if (m_Triggers.end() == entry)
	{
		return false;
	}

	const WORLD_BOOTSTRAP_PLACEMENT& box = entry->Definition;

	WORLD_TRIGGER_ACTION move{};
	move.eKind = WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER;
	move.fTargetX = box.fPositionX;
	move.fTargetY = box.fPositionY;
	move.fTargetZ = box.fPositionZ;
	/* Same hop the entrance box itself authors, so both moves feel alike. */
	move.fDurationSeconds = 0.8f;
	move.fArcHeight = 0.f;

	if (!box.TriggerActions.empty() && WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER == box.TriggerActions.front().eKind &&
		box.TriggerActions.front().fDurationSeconds > 0.f)
	{
		move.fDurationSeconds = box.TriggerActions.front().fDurationSeconds;
		move.fArcHeight = box.TriggerActions.front().fArcHeight;
	}

	// 판단 1. 저작한 상자의 높이가 바닥과 다르면 중심 XZ에서 찾은 내비게이션 높이로 착지시킨다.
	if (m_pNavigation)
	{
		SERVER_NAV_POINT point{};

		if (m_pNavigation->Is_Loaded() && m_pNavigation->Sample_Position(box.fPositionX, box.fPositionZ, point))
		{
			move.fTargetY = point.y;
		}
	}
	else if (m_GroundSampler)
	{
		float groundY = 0.f;

		if (m_GroundSampler(box.fPositionX, box.fPositionZ, groundY))
		{
			move.fTargetY = groundY;
		}
	}

	return Begin_MovePlayer(player, move, actionStartTick);
}

// 주요 호출 · CServerTriggerSystem::Activate_Here, CServerTriggerSystem::Activate_Interact
void CServerTriggerSystem::Log_Fire(
	const RUNTIME_TRIGGER& trigger, const LostArk::Shared::PLAYER_ID playerId, const char* const pSource) const
{
	if (!m_FireLog && !m_pTriggerLog)
	{
		return;
	}

	const string line = "[Trigger] Fire Trigger=" + trigger.Definition.strPlacementId +
						" Player=" + std::to_string(playerId) + " Source=" + pSource;

	if (m_pTriggerLog)
	{
		m_pTriggerLog->Write_TriggerLog(line);
		return;
	}

	m_FireLog(line);
}

// 주요 호출 · CServerTriggerSystem::Activate_Here, CServerTriggerSystem::Activate_Interact
bool CServerTriggerSystem::Fires_OnEntry(const RUNTIME_TRIGGER& trigger) const
{
	// 판단 1. 상호작용 키가 필요한 트리거와 실행 동작이 없는 배치는 접촉만으로 발동할 수 없다. 남은 후보에서 월드·동작·배치 접두사가 자동 진입 규칙에 맞는지 찾는다.
	if (trigger.Definition.requiresInteract || trigger.Definition.TriggerActions.empty())
	{
		return false;
	}
#ifdef _DEBUG
	/* The Debug Valtan corridor shortcut hops the player toward the next stage, so
	   it waits for G like any other movement trigger. */
	WORLD_TRIGGER_ACTION shortcut{};
	if (m_bDebugValtanStageBypass && Build_ValtanStageBypassMove(trigger.Definition.strPlacementId, shortcut))
	{
		return false;
	}
#endif
	const WORLD_TRIGGER_ACTION_KIND kind = trigger.Definition.TriggerActions.front().eKind;
	const string& placementId = trigger.Definition.strPlacementId;

	for (const AUTO_ENTRY_RULE& rule : AUTO_ENTRY_RULES)
	{
		if (rule.eKind != kind || (rule.eWorld != LostArk::Shared::WORLD_ID::END && rule.eWorld != m_eWorldId))
		{
			continue;
		}

		if (nullptr == rule.pIdPrefix || placementId.starts_with(rule.pIdPrefix))
		{
			return true;
		}
	}

	return false;
}

// 주요 호출 · CServerTriggerSystem::Activate_Here, CServerTriggerSystem::Activate_Interact
bool CServerTriggerSystem::Is_WaveMonsterSuppressed(const RUNTIME_TRIGGER& trigger) const
{
	return m_bSuppressWaveMonsterTriggers && Is_WaveMonsterTrigger(m_eWorldId, trigger.Definition);
}

// 호출 · CServerTriggerSystem::Run_KeyTrigger
bool CServerTriggerSystem::Run_Trigger(
	RUNTIME_TRIGGER& trigger,
	SERVER_PLAYER& player,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	const TRIGGER_ROOM_ACTIONS& room) const
{
#ifdef _DEBUG
	/* Debug Valtan shortcut: the trigger's own action is replaced by a short hop
	   toward the next stage. Stage_Boss is exempt: it keeps its real activateEncounter
	   action, and Run_Action then sends the player to the arena entrance box exactly as
	   Release does. Both run only on G. */
	WORLD_TRIGGER_ACTION bypassMove{};
	if (m_bDebugValtanStageBypass && "Stage_Boss" != trigger.Definition.strPlacementId &&
		Build_ValtanStageBypassMove(trigger.Definition.strPlacementId, bypassMove))
	{
		const bool moved = Begin_MovePlayer(player, bypassMove, actionStartTick);

		if (moved && trigger.Definition.isTriggerOnce)
		{
			trigger.hasFired = true;
		}

		return moved;
	}
#endif
	/* Stage_Boss's entrance placement lives in Run_Action, so Debug and Release move
	   the player the same way. Place_PlayerAtValtanTestBait is now only used by
	   the Debug pattern test. */
	return Run_Action(trigger, player, actionStartTick, outTransfers, room);
}

// 호출 · CServerTriggerSystem::Activate_Here, CServerTriggerSystem::Activate_Interact
bool CServerTriggerSystem::Run_KeyTrigger(
	RUNTIME_TRIGGER& trigger,
	SERVER_PLAYER& player,
	const uint32_t actionStartTick,
	vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
	const TRIGGER_ROOM_ACTIONS& room) const
{
	/* A movement box the room owns (a Kouku Mario lane) is admitted by the same room
	   handler whether the player stepped in or pressed G: the stage match, authority
	   locks, contact-action interruption and the terminal exit's return destination
	   all live there, so a G press can neither bypass them nor land the player on the
	   raw authored point. Anything else runs the authored action unchanged. */
	if (!trigger.Definition.TriggerActions.empty() &&
		WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER == trigger.Definition.TriggerActions.front().eKind)
	{
		const SERVER_TRIGGER_MOVE_ENTRY_RESULT owned =
			room.Begin_MarioTriggerMove(trigger.Definition, player, actionStartTick);

		// 판단 1. 마리오 이동 소유자가 안에 머물며 재시도하라고 하면 이번 키로는 완료 표시를 남기지 않는다. 다음 입력에서 같은 트리거를 다시 검사할 수 있다.
		if (SERVER_TRIGGER_MOVE_ENTRY_RESULT::RETRY_WHILE_INSIDE == owned)
		{
			return false;
		}

		if (SERVER_TRIGGER_MOVE_ENTRY_RESULT::STARTED == owned)
		{
			player.TriggerMove.strSourcePlacementId = trigger.Definition.strPlacementId;

			if (trigger.Definition.isTriggerOnce)
			{
				trigger.hasFired = true;
			}

			return true;
		}
	}

	return Run_Trigger(trigger, player, actionStartTick, outTransfers, room);
}

// 호출 · CServerTriggerSystem::Activate_Here, CServerTriggerSystem::Activate_Interact
bool CServerTriggerSystem::Is_KeyDebounced(const LostArk::Shared::PLAYER_ID playerId, const uint32_t tick) const
{
	const auto last = m_LastKeyActivationTick.find(playerId);

	return m_LastKeyActivationTick.end() != last && tick - last->second < KEY_ACTIVATION_DEBOUNCE_TICKS;
}

// 호출 · CServerTriggerSystem::Run_Action
bool CServerTriggerSystem::Build_WorldTransfer(
	const SERVER_PLAYER& player,
	const WORLD_TRIGGER_ACTION& action,
	SERVER_WORLD_TRANSFER_REQUEST& outTransfer,
	const LostArk::Shared::WORLD_ID fromWorldId)
{
	if (WORLD_TRIGGER_ACTION_KIND::CHANGE_LEVEL != action.eKind ||
		(WORLD_ID::BERN != action.eTargetWorldId && WORLD_ID::VALTAN_ARENA != action.eTargetWorldId &&
		 WORLD_ID::MAHARAKA != action.eTargetWorldId && WORLD_ID::COLOSSEUM != action.eTargetWorldId) ||
		INVALID_SESSION_ID == player.iSessionId || CHARACTER_CLASS_ID::END == player.eCharacterClass ||
		player.strNickName.empty() || 0u == player.iCurrentHp || PLAYER_ACTION_STATE::NONE != player.eAction)
	{
		return false;
	}

	outTransfer.iSessionId = player.iSessionId;
	outTransfer.eTargetWorldId = action.eTargetWorldId;
	outTransfer.eCharacterClass = player.eCharacterClass;
	outTransfer.strNickName = player.strNickName;
	outTransfer.iVoiceType = player.iVoiceType;
	outTransfer.strAppearanceJson = player.strAppearanceJson;

	/* The Maharaka trips leave and re-enter Bern with the same character, so the worn
	   title, the bag and the purse ride along instead of resetting to a fresh entry.
	   The Bern <-> Valtan boxes keep their established fresh-entry behaviour. */
	if (WORLD_ID::MAHARAKA == action.eTargetWorldId || WORLD_ID::MAHARAKA == fromWorldId ||
		WORLD_ID::COLOSSEUM == action.eTargetWorldId)
	{
		outTransfer.iHonorTitleId = player.iHonorTitleId;
		outTransfer.CarriedInventory = player.Inventory;
		outTransfer.CarriedPurse = player.Purse;
	}

	// An authored landing placement in the target world (empty = its usual free spawn).
	outTransfer.strSpawnPlacementOverrideId = action.strTargetId;

	return true;
}

NS_END
