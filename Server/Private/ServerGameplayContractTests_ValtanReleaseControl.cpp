#include "ServerGameplayContractTests_Runner.h"
#include "Server_Defines.h"
#include "ServerGameplayContractTests.h"
#include "GameRoom.h"
#include "ValtanBrain.h"
#include "BossCombatRuntime.h"
#include "Network/PacketWriter.h"
#include "ClientSession.h"
#include "WorldDestructionBootstrapContractTests.h"
#include <Windows.h>
#include <process.h>
#include <cstdlib>

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 검사 호출 · main(Main.cpp)
int CServerGameplayContractRunner::Run_ValtanPatternControl()
{
	TESTS tests;

	Run_ValtanReleaseControl(tests);
	std::cout << "Valtan pattern control failures=" << tests.failures << '\n';

	return tests.failures == 0 ? 0 : 1;
}

struct CServerGameplayContractRunner::CValtanReleaseControlChecks final
{
	static auto Start_Battle(auto& room, auto& owner, auto& battle, auto& epoch, auto& pinned, auto& reason)
	{
		const auto verdict = room.Evaluate_ValtanPatternFlowStart(owner, battle, epoch, pinned, reason);
		++battle.iRequestSequence;

		return verdict;
	}

	static auto Compare_Mechanics(
		const VALTAN_BATTLE_PREVIEW_MECHANIC_WIRE& left, const VALTAN_BATTLE_PREVIEW_MECHANIC_WIRE& right)
	{
		return left.iHealthBar != right.iHealthBar ? left.iHealthBar > right.iHealthBar
												   : left.iTriggerOrder < right.iTriggerOrder;
	}

	static void Sort_Mechanics(VALTAN_BATTLE_PREVIEW_WIRE& value)
	{

		std::sort(value.Mechanics.begin(), value.Mechanics.end(), &CValtanReleaseControlChecks::Compare_Mechanics);
	}

	static size_t Remove_PatternIds(auto& entries)
	{
		const size_t oldSize = entries.size();

		for (auto it = entries.begin(); it != entries.end();)
		{
			const auto& id = *it;

			if (id == "VALTAN_CROSS" || id == "VALTAN_THREE")
			{
				it = entries.erase(it);
			}
			else
			{
				++it;
			}
		}

		return oldSize - entries.size();
	}

	static bool Move_PhaseBoundary(VALTAN_BATTLE_PREVIEW_WIRE& value, const string_view patternId, const uint32_t bar)
	{
		auto mechanic = value.Mechanics.begin();

		for (; mechanic != value.Mechanics.end(); ++mechanic)
		{
			const auto& row = *mechanic;

			if (row.strPatternId == patternId)
			{
				break;
			}
		}

		if (mechanic == value.Mechanics.end())
		{
			return false;
		}

		const auto oldBar = mechanic->iHealthBar;
		mechanic->iHealthBar = bar;

		for (auto& window : value.Windows)
		{
			if (window.iGameplayPhase == 3u)
			{
				continue;
			}

			if (window.iMinimumHealthBarExclusive == oldBar)
			{
				window.iMinimumHealthBarExclusive = bar;
			}

			if (window.iMaximumHealthBarInclusive == oldBar)
			{
				window.iMaximumHealthBarInclusive = bar;
			}
		}

		return true;
	}

	static size_t Remove_Mechanics(auto& entries)
	{
		const size_t oldSize = entries.size();

		for (auto it = entries.begin(); it != entries.end();)
		{
			const auto& row = *it;

			if (row.strPatternId == "VALTAN_STRUGGLING")
			{
				it = entries.erase(it);
			}
			else
			{
				++it;
			}
		}

		return oldSize - entries.size();
	}

	static size_t Remove_Mechanics2(auto& entries)
	{
		const size_t oldSize = entries.size();

		for (auto it = entries.begin(); it != entries.end();)
		{
			const auto& row = *it;

			if (row.strPatternId == "VALTAN_ARENA_BREAK_109")
			{
				it = entries.erase(it);
			}
			else
			{
				++it;
			}
		}

		return oldSize - entries.size();
	}

	static std::ptrdiff_t Count_MechanicOccurrences(auto& id, auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& row = *it;

			if (row.strPatternId == id)
			{
				++count;
			}
		}

		return count;
	}

	static auto Occurrences(const SERVER_WORLD_ENTITY& value, const string_view id)
	{

		return CValtanReleaseControlChecks::Count_MechanicOccurrences(
			id,
			value.MechanicOccurrences.begin(),
			value.MechanicOccurrences.end());
	}

	static size_t Remove_Mechanics3(auto& entries)
	{
		const size_t oldSize = entries.size();

		for (auto it = entries.begin(); it != entries.end();)
		{
			const auto& row = *it;

			if (row.strPatternId != "VALTAN_ARENA_BREAK_109" && row.strPatternId != "VALTAN_STRUGGLING")
			{
				it = entries.erase(it);
			}
			else
			{
				++it;
			}
		}

		return oldSize - entries.size();
	}
};

using CValtanReleaseControlChecks = CServerGameplayContractRunner::CValtanReleaseControlChecks;

// 검사 호출 · CServerGameplayContractRunner::Run_ValtanPatternControl, CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp)
void CServerGameplayContractRunner::Run_ValtanReleaseControl(TESTS& tests)
{
	auto storage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
	auto& room = *storage;
	constexpr SESSION_ID owner = 92401u;
	constexpr PLAYER_ID playerId = 92402u;
	const bool ready = room.Is_Ready() && room.Activate_Encounter("boss.valtan.center");
	auto* boss = room.Find_TestBoss();
	tests.Require(ready && boss, "Load the actual Valtan room and disabled boss for common pattern controls");

	if (!ready || !boss)
	{
		return;
	}

	const auto session = std::make_shared<CClientSession>(
		owner,
		INVALID_SOCKET,
		CClientSession::FRAME_HANDLER{},
		CClientSession::CLOSED_HANDLER{});

	session->m_isSendRunning.store(true);
	room.m_Sessions.emplace(owner, session);
	SERVER_PLAYER player{};
	player.iSessionId = owner;
	player.iPlayerId = playerId;
	player.iNetEntityId = 92403u;
	player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
	player.iCurrentHp = player.iMaximumHp = 1000000000u;
	player.fPositionX = boss->fPositionX + 2.f;
	player.fPositionY = boss->fPositionY;
	player.fPositionZ = boss->fPositionZ;
	room.m_Players.emplace(playerId, player);
	room.m_PlayerIdBySessionId.emplace(owner, playerId);
	room.m_PlayerIdByEntityId.emplace(player.iNetEntityId, playerId);

	const auto revision = room.m_GameplayCatalog.Get_ActiveRevision();
	C2S_VALTAN_TEST_REQUEST play{};
	play.iRequestSequence = 1u;
	play.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
	play.strBossPlacementId = "boss.valtan.center";
	play.strPatternId = "VALTAN_FIST_IN_OUT";
	play.ExpectedDefinitionRevision = revision;
	uint32_t bar = 0u;
	const auto hpBefore = boss->iCurrentHp;
	tests.Require(
		room.Evaluate_ValtanTest(owner + 1u, play, bar) == VALTAN_TEST_RESULT::REJECTED_WRONG_WORLD &&
			boss->iCurrentHp == hpBefore && boss->PendingPatternIds.empty(),
		"Common Valtan play rejects a session outside the room before mutation");

	auto stale = play;
	stale.ExpectedDefinitionRevision.Bytes[0] ^= 0x5au;
	tests.Require(
		room.Evaluate_ValtanTest(owner, stale, bar) == VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST &&
			boss->iCurrentHp == hpBefore && boss->PendingPatternIds.empty(),
		"Common Valtan play preserves the boss when the gameplay revision is stale");
	play.iRequestSequence = 2u;

	const auto playVerdict = room.Evaluate_ValtanTest(owner, play, bar);
	room.Tick(1.f / 30.f);
	boss = room.Find_TestBoss();
	tests.Require(
		playVerdict == VALTAN_TEST_RESULT::QUEUED && room.Is_Ready() && boss &&
			boss->strPatternId == play.strPatternId &&
			room.m_ValtanPatternIdTest.ePhase == CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE &&
			!session->m_OutboundFrames.empty(),
		"Complete Play starts the admitted pattern on the fixed tick and emits its lifecycle in both builds");

	for (unsigned tick = 0u; tick < 900u && room.Is_ValtanPatternIdTestRunning(); ++tick)
	{
		room.Tick(1.f / 30.f);
	}

	tests.Require(
		room.Is_Ready() && room.m_ValtanPatternIdTest.ePhase == CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD,
		"Complete Play reaches its authoritative terminal receipt and holds instead of resuming ordinary AI");

	C2S_DEBUG_VALTAN_PATTERN_FLOW_START flow{};
	flow.iRequestSequence = 1u;
	flow.ExpectedDefinitionRevision = revision;
	flow.strBossPlacementId = "boss.valtan.center";
	flow.strFlowId = "flow.valtan.release-contract";
	flow.strFlowRevision = string(64u, 'a');
	flow.strStartSlotId = "flow.slot.000001";
	flow.iInterStepPursuitMs = MIN_VALTAN_PATTERN_FLOW_INTER_STEP_PURSUIT_MS;
	flow.Slots = {{"flow.slot.000001", "VALTAN_FIST_IN_OUT"}};
	uint32_t epoch = 0u;
	GameplayDataRevision pinned{};
	string reason;
	const auto flowVerdict = room.Evaluate_ValtanPatternFlowStart(owner, flow, epoch, pinned, reason);
	tests.Require(
		flowVerdict == VALTAN_PATTERN_FLOW_RESULT::QUEUED && epoch != 0u && pinned == revision,
		"Saved typed pattern flow is admitted with the same owner and pinned gameplay revision in both builds");
	C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT stop{};
	stop.iControlSequence = 1u;
	stop.strFlowId = flow.strFlowId;
	stop.iRoomFlowEpoch = epoch;
	uint32_t stopEpoch = 0u;
	GameplayDataRevision stopRevision{};
	const auto stopVerdict =
		room.Evaluate_ValtanPatternFlowStopAfterCurrent(owner, stop, stopEpoch, stopRevision, reason);

	for (unsigned tick = 0u; tick < 900u && room.Is_ValtanPatternFlowRunning(); ++tick)
	{
		room.Tick(1.f / 30.f);
	}

	boss = room.Find_TestBoss();

	const auto receipt = room.m_ValtanPatternFlowStartSequenceBySessionId.find(owner);
	tests.Require(
		stopVerdict == VALTAN_PATTERN_FLOW_RESULT::QUEUED && stopEpoch == epoch && stopRevision == revision &&
			room.Is_Ready() && !room.Is_ValtanPatternFlowRunning() && boss && boss->bAutomaticPatternSequenceTestHold &&
			receipt != room.m_ValtanPatternFlowStartSequenceBySessionId.end() && receipt->second.LastLifecycle &&
			receipt->second.LastLifecycle->eState == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD,
		"Flow stop completes the current pattern and reports the same terminal hold in both builds");

	//실제 Server-active HEALTH_BAR_ROTATIONS 정본을 같은 typed Flow로 시작한다.
	//빠른 Stop은 아직 ACTIVE가 없어도 nonzero terminal cursor를 보내 Client 점유를 해제해야 한다.
	const auto* canonical = room.m_GameplayCatalog.Active().Find_BossPatternSequence(boss->strEncounterId);
	tests.Require(
		canonical && canonical->eMode == BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS,
		"Battle Patterns fixture uses the actual health-rotation product");

	if (canonical)
	{
		auto battle = flow;
		battle.strFlowId = VALTAN_BATTLE_PATTERNS_FLOW_ID;
		battle.iRequestSequence = 2u;
		battle.iInterStepPursuitMs = canonical->iInterStepPursuitMs;
		battle.Slots.clear();

		for (size_t index = 0; index < canonical->PatternIds.size(); ++index)
		{
			battle.Slots.push_back({"battle.slot." + std::to_string(index + 1u), canonical->PatternIds[index]});
		}

		battle.strStartSlotId = battle.Slots.front().strSlotId;

		auto invalid = battle;
		invalid.Slots.pop_back();
		tests.Require(
			room.Evaluate_ValtanPatternFlowStart(owner, invalid, epoch, pinned, reason) ==
					VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW &&
				!room.Is_ValtanPatternFlowRunning(),
			"Battle Patterns rejects an incomplete canonical inventory before resetting the room");
		++battle.iRequestSequence;

		tests.Require(
			CValtanReleaseControlChecks::Start_Battle(room, owner, battle, epoch, pinned, reason) ==
					VALTAN_PATTERN_FLOW_RESULT::QUEUED &&
				room.m_ValtanPatternFlowTest.Sequence.eMode == BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS &&
				room.m_ValtanPatternFlowTest.iPinnedDefinitionGenerationEpoch ==
					room.m_GameplayCatalog.Get_ActiveGenerationEpoch() &&
				!boss->bIntroPatternConsumed &&
				!room.m_ValtanPatternFlowStartSequenceBySessionId.at(owner).LastLifecycle,
			"Battle Patterns pins the native mode and generation without a guessed initial pending slot");
		stop.iControlSequence = 2u;
		stop.strFlowId = battle.strFlowId;
		stop.iRoomFlowEpoch = epoch;
		tests.Require(
			room.Evaluate_ValtanPatternFlowStopAfterCurrent(owner, stop, stopEpoch, stopRevision, reason) ==
					VALTAN_PATTERN_FLOW_RESULT::QUEUED &&
				!room.Is_ValtanPatternFlowRunning(),
			"Battle Patterns can stop immediately after Start approval before its first fixed tick");

		const auto firstTerminal = room.m_ValtanPatternFlowStartSequenceBySessionId.at(owner).LastLifecycle;
		CPacketWriter firstTerminalWriter;
		tests.Require(
			firstTerminal && firstTerminal->iPatternSequence != 0u && firstTerminal->iCurrentSlotOrdinal == 1u &&
				Write_Message(firstTerminalWriter, *firstTerminal),
			"First Battle Patterns terminal passes the real lifecycle codec with a nonzero cursor");
		tests.Require(
			CValtanReleaseControlChecks::Start_Battle(room, owner, battle, epoch, pinned, reason) ==
				VALTAN_PATTERN_FLOW_RESULT::QUEUED,
			"Battle Patterns restarts after immediate stop");
		room.Tick(1.f / 30.f);
		boss = room.Find_TestBoss();

		const auto active = room.m_ValtanPatternFlowStartSequenceBySessionId.at(owner).LastLifecycle;
		tests.Require(
			room.Is_Ready() && boss && boss->strPatternId == canonical->strEntranceCinematicPatternId && active &&
				active->eState == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE &&
				active->strCurrentPatternId == boss->strPatternId && active->iPatternSequence == boss->iPatternSequence,
			"Actual Battle Patterns first fixed tick starts the authored entrance and reports its real occurrence");
		stop.iControlSequence = 3u;
		stop.iRoomFlowEpoch = epoch;
		tests.Require(
			room.Evaluate_ValtanPatternFlowStopAfterCurrent(owner, stop, stopEpoch, stopRevision, reason) ==
				VALTAN_PATTERN_FLOW_RESULT::QUEUED,
			"Battle Patterns queues Stop after its current entrance");

		for (unsigned tick = 0u; tick < 1800u && room.Is_ValtanPatternFlowRunning(); ++tick)
		{
			room.Tick(1.f / 30.f);
		}

		tests.Require(
			room.Is_Ready() && !room.Is_ValtanPatternFlowRunning(),
			"Battle Patterns entrance reaches Stop hold");
		boss = room.Find_TestBoss();
		tests.Require(
			CValtanReleaseControlChecks::Start_Battle(room, owner, battle, epoch, pinned, reason) ==
				VALTAN_PATTERN_FLOW_RESULT::QUEUED,
			"Battle Patterns owner-exit fixture starts");
		room.Abort_ValtanPatternFlowForOwner(owner, "contract owner exit");

		const auto ownerTerminal = room.m_ValtanPatternFlowStartSequenceBySessionId.at(owner).LastLifecycle;
		CPacketWriter ownerTerminalWriter;
		tests.Require(
			!room.Is_ValtanPatternFlowRunning() && ownerTerminal && Write_Message(ownerTerminalWriter, *ownerTerminal),
			"Owner exit before the first Battle Patterns tick retains a serializable terminal receipt");
	}

	// 판단 1. 현재 게시본에서 선택 메타데이터만 추출한다. 실제 룸의 HP와 Brain을 사용하고 별도 재생기를 만들지 않는다.
	if (canonical)
	{
		const auto& catalog = room.m_GameplayCatalog.Active();
		const auto* definitions = catalog.Find_BossPatterns("ENCOUNTER_VALTAN");
		VALTAN_BATTLE_PREVIEW_WIRE preview;
		set<string> seenWindows;

		for (uint32_t phase = 1u; phase <= 3u; ++phase)
		{
			for (uint32_t health = 1000u; health > 0u; --health)
			{
				const auto* rotation = catalog.Find_BossPatternRotation("ENCOUNTER_VALTAN", phase, health);

				if (!rotation || !seenWindows.insert(rotation->Window.strWindowId).second)
				{
					continue;
				}

				preview.Windows.push_back(
					{rotation->Window.strWindowId,
					 rotation->Window.strSelectionSetId,
					 rotation->strRotationId,
					 phase,
					 rotation->iFromHealthBar,
					 rotation->iToHealthBar,
					 rotation->PatternIds});
			}
		}

		if (definitions)
		{
			for (const auto& pattern : *definitions)
			{
				if (pattern.eSelection == BOSS_PATTERN_SELECTION::HEALTH_BAR)
				{
					preview.Mechanics.push_back(
						{"mechanic.preview." + pattern.strPatternId,
						 pattern.strPatternId,
						 pattern.iTriggerHealthBar,
						 pattern.iTriggerOrder});
				}
			}
		}

		CValtanReleaseControlChecks::Sort_Mechanics(preview);
		BOSS_BATTLE_PREVIEW_DEFINITION staged;
		tests.Require(
			catalog.Build_ValtanBattlePreview(preview, staged, reason) &&
				staged.Rotations.size() == preview.Windows.size(),
			"Battle Preview accepts all actual published windows without changing the catalog");

		if (!preview.Windows.empty() && definitions)
		{
			// 기존 자동 패턴을 이번 실행에서 HP 기믹으로 옮기고 동률 두 항목을 지정한다.

			for (auto& window : preview.Windows)
			{
				CValtanReleaseControlChecks::Remove_PatternIds(window.PatternIds);
			}

			preview.Windows.front().PatternIds = {"VALTAN_FIST_IN_OUT", "VALTAN_FIST_IN_OUT"};
			preview.Mechanics.push_back({"mechanic.preview.cross", "VALTAN_CROSS", 150u, 1u});
			preview.Mechanics.push_back({"mechanic.preview.three", "VALTAN_THREE", 150u, 2u});
			CValtanReleaseControlChecks::Sort_Mechanics(preview);
			tests.Require(
				catalog.Build_ValtanBattlePreview(preview, staged, reason) && staged.Find_Rotation(1u, 160u) &&
					staged.Find_Rotation(1u, 160u)->PatternIds == preview.Windows.front().PatternIds,
				"Battle Preview stages repeated occurrences and same-HP mechanics from published pattern bodies");

			// phase 경계 편집은 양쪽 반복 구간과 필수 기믹을 같은 후보에서 옮긴다.

			auto shiftedPreview = preview;
			const bool shifted =
				CValtanReleaseControlChecks::Move_PhaseBoundary(shiftedPreview, "VALTAN_ARENA_BREAK_109", 120u);

			CValtanReleaseControlChecks::Sort_Mechanics(shiftedPreview);
			BOSS_BATTLE_PREVIEW_DEFINITION shiftedDefinition;
			const bool shiftedBuilt =
				shifted && catalog.Build_ValtanBattlePreview(shiftedPreview, shiftedDefinition, reason);
			auto shiftedArena = shiftedDefinition.Patterns.begin();

			for (; shiftedArena != shiftedDefinition.Patterns.end(); ++shiftedArena)
			{
				const auto& row = *shiftedArena;

				if (row.strPatternId == "VALTAN_ARENA_BREAK_109")
				{
					break;
				}
			}

			bool phaseStagePreserved = false;

			if (shiftedArena != shiftedDefinition.Patterns.end())
			{
				for (const auto& stage : shiftedArena->Stages)
				{
					for (const auto& action : stage.Actions)
					{
						if (stage.strStageId == "IMPACT" &&
							action.eKind == BOSS_PATTERN_STAGE_ACTION_KIND::SET_GAMEPLAY_PHASE &&
							action.eTrigger == BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER && action.iValue == 2u)
						{
							phaseStagePreserved = true;
						}
					}
				}
			}

			tests.Require(
				shiftedBuilt && shiftedArena != shiftedDefinition.Patterns.end() &&
					shiftedArena->iTriggerHealthBar == 120u && phaseStagePreserved &&
					shiftedDefinition.Find_Rotation(1u, 121u) && !shiftedDefinition.Find_Rotation(1u, 120u) &&
					shiftedDefinition.Find_Rotation(2u, 120u) && !shiftedDefinition.Find_Rotation(2u, 121u),
				"Arena boundary HP moves both phase windows while preserving its authored phase-transition stage");

			vector<pair<string, VALTAN_BATTLE_PREVIEW_WIRE>> invalidCases;
			auto invalid = preview;
			invalid.Windows.front().strWindowId = "window.unknown";
			invalidCases.emplace_back("unknown window", invalid);
			invalid = preview;
			invalid.Windows[1u] = invalid.Windows.front();
			invalidCases.emplace_back("duplicate window", invalid);
			invalid = preview;
			--invalid.Windows.front().iMinimumHealthBarExclusive;
			invalidCases.emplace_back("window overlap", invalid);
			invalid = preview;
			++invalid.Windows.front().iMinimumHealthBarExclusive;
			invalidCases.emplace_back("window gap", invalid);
			invalid = preview;
			invalid.Windows.front().iGameplayPhase = 3u;
			invalidCases.emplace_back("changed window phase", invalid);
			invalid = preview;
			invalid.Windows.front().PatternIds = {"VALTAN_UNKNOWN"};
			invalidCases.emplace_back("unknown pattern", invalid);
			invalid = preview;
			invalid.Windows.front().PatternIds = {"VALTAN_GROGGY_FOLLOWUP"};
			invalidCases.emplace_back("follow-up role", invalid);
			invalid = preview;
			invalid.Windows.front().PatternIds = {"VALTAN_CROSS"};
			invalidCases.emplace_back("repeat mechanic overlap", invalid);
			invalid = preview;
			invalid.Windows.front().PatternIds.clear();
			invalidCases.emplace_back("empty repeat", invalid);
			invalid = preview;
			invalid.Mechanics.front().iHealthBar = 1001u;
			invalidCases.emplace_back("HP overflow", invalid);
			invalid = preview;
			invalid.Mechanics.front().iTriggerOrder = 0u;
			invalidCases.emplace_back("invalid trigger order", invalid);
			invalid = preview;
			invalid.Mechanics[1u].iTriggerOrder = invalid.Mechanics.front().iTriggerOrder;
			invalidCases.emplace_back("duplicate same-HP order", invalid);
			invalid = preview;
			invalid.Mechanics[1u].strMechanicId = invalid.Mechanics.front().strMechanicId;
			invalidCases.emplace_back("duplicate mechanic ID", invalid);
			invalid = preview;

			CValtanReleaseControlChecks::Remove_Mechanics(invalid.Mechanics);
			invalidCases.emplace_back("removed phase mechanic", invalid);
			invalid = preview;

			for (auto& row : invalid.Mechanics)
			{
				if (row.strPatternId == "VALTAN_ARENA_BREAK_109")
				{
					--row.iHealthBar;
				}
			}

			invalidCases.emplace_back("arena HP without matching phase windows", invalid);
			invalid = shiftedPreview;

			for (auto& row : invalid.Windows)
			{
				if (row.iGameplayPhase == 1u && row.iMinimumHealthBarExclusive == 120u)
				{
					--row.iMinimumHealthBarExclusive;
				}
			}

			invalidCases.emplace_back("arena phase boundary overlap", invalid);
			invalid = shiftedPreview;

			for (auto& row : invalid.Windows)
			{
				if (row.iGameplayPhase == 2u && row.iMaximumHealthBarInclusive == 120u)
				{
					--row.iMaximumHealthBarInclusive;
				}
			}

			invalidCases.emplace_back("arena phase boundary gap", invalid);
			invalid = preview;

			CValtanReleaseControlChecks::Remove_Mechanics2(invalid.Mechanics);
			invalidCases.emplace_back("removed arena phase mechanic", invalid);
			invalid = preview;
			(void)CValtanReleaseControlChecks::Move_PhaseBoundary(invalid, "VALTAN_STRUGGLING", 16u);
			invalidCases.emplace_back("changed final transition HP with matching window", invalid);
			invalid = preview;

			for (auto& row : invalid.Windows)
			{
				if (row.iGameplayPhase == 3u)
				{
					--row.iMaximumHealthBarInclusive;
				}
			}

			invalidCases.emplace_back("changed ghost reset HP", invalid);
			invalid = preview;

			for (auto& row : invalid.Windows)
			{
				if (row.iGameplayPhase == 3u)
				{
					++row.iMinimumHealthBarExclusive;
				}
			}

			invalidCases.emplace_back("changed ghost final HP", invalid);

			for (const auto& [name, value] : invalidCases)
			{
				const auto prior = staged.Rotations.front().PatternIds;
				tests.Require(
					!catalog.Build_ValtanBattlePreview(value, staged, reason) && !reason.empty() &&
						staged.Rotations.front().PatternIds == prior,
					("Battle Preview rejects " + name + " and preserves the previous staged output").c_str());
			}

			auto previewStart = flow;
			previewStart.iRequestSequence = 100u;
			previewStart.strFlowId = VALTAN_BATTLE_PATTERNS_FLOW_ID;
			previewStart.strFlowRevision = string(64u, 'b');
			previewStart.iInterStepPursuitMs = canonical->iInterStepPursuitMs;
			previewStart.Slots.clear();

			for (size_t index = 0u; index < canonical->PatternIds.size(); ++index)
			{
				previewStart.Slots.push_back(
					{"preview.slot." + std::to_string(index + 1u), canonical->PatternIds[index]});
			}

			previewStart.strStartSlotId = previewStart.Slots.front().strSlotId;
			previewStart.BattlePreview = preview;
			tests.Require(
				room.Evaluate_ValtanPatternFlowStart(owner, previewStart, epoch, pinned, reason) ==
						VALTAN_PATTERN_FLOW_RESULT::QUEUED &&
					room.m_ValtanPatternFlowTest.BattlePreview && pinned == revision && boss->bIntroPatternConsumed &&
					boss->bEntranceCinematicConsumed,
				"Current Battle Preview starts in both builds using published inventory and revision");

			const auto previewEpoch = epoch;
			tests.Require(
				room.Evaluate_ValtanPatternFlowStart(owner, previewStart, epoch, pinned, reason) ==
						VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED &&
					epoch == previewEpoch,
				"Identical Battle Preview retransmission recovers the same run");

			auto changedRetry = previewStart;
			changedRetry.BattlePreview->Windows.front().PatternIds.front() = "VALTAN_THREE";
			tests.Require(
				room.Evaluate_ValtanPatternFlowStart(owner, changedRetry, epoch, pinned, reason) ==
						VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW &&
					room.m_ValtanPatternFlowTest.iRoomFlowEpoch == previewEpoch,
				"The same request sequence cannot replace a pinned preview with changed payload");
			previewStart.BattlePreview->Windows.front().PatternIds.clear();

			const auto* pinnedPreview = room.Resolve_ValtanBattlePreview(*boss);
			tests.Require(
				pinnedPreview && pinnedPreview->Find_Rotation(1u, 160u) &&
					pinnedPreview->Find_Rotation(1u, 160u)->PatternIds ==
						vector<string>{"VALTAN_FIST_IN_OUT", "VALTAN_FIST_IN_OUT"},
				"Changing the caller draft after admission leaves the immutable run unchanged");
			uint32_t invalidSequence = 101u;

			for (const auto& [name, value] : invalidCases)
			{
				auto rejected = previewStart;
				rejected.iRequestSequence = invalidSequence++;
				rejected.BattlePreview = value;

				const auto priorHp = boss->iCurrentHp;
				tests.Require(
					room.Evaluate_ValtanPatternFlowStart(owner, rejected, epoch, pinned, reason) ==
							VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW &&
						room.m_ValtanPatternFlowTest.iRoomFlowEpoch == previewEpoch && boss->iCurrentHp == priorHp &&
						room.Resolve_ValtanBattlePreview(*boss) == pinnedPreview,
					("Invalid live restart preserves the previous Battle Preview: " + name).c_str());
			}

			auto wrongMode = previewStart;
			wrongMode.iRequestSequence = invalidSequence++;
			wrongMode.strFlowId = "flow.valtan.other";
			wrongMode.BattlePreview = preview;
			tests.Require(
				room.Evaluate_ValtanPatternFlowStart(owner, wrongMode, epoch, pinned, reason) ==
						VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW &&
					room.m_ValtanPatternFlowTest.iRoomFlowEpoch == previewEpoch,
				"A different flow ID cannot bypass Battle Preview admission");

			auto stalePreview = previewStart;
			stalePreview.iRequestSequence = invalidSequence++;
			stalePreview.BattlePreview = preview;
			stalePreview.ExpectedDefinitionRevision.Bytes.front() ^= 0x5au;
			tests.Require(
				room.Evaluate_ValtanPatternFlowStart(owner, stalePreview, epoch, pinned, reason) ==
						VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_DEFINITION &&
					room.m_ValtanPatternFlowTest.iRoomFlowEpoch == previewEpoch,
				"Battle Preview still rejects a stale published revision");

			// 현재 Flow는 첫 실제 tick부터 편집한 반복 패턴을 선택해야 한다. 위 일반 Battle
			// Patterns fixture의 입장 연출 검증은 유지하여 제품 경로와 Preview를 구분한다.
			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();
			tests.Require(
				room.Is_Ready() && boss && boss->strPatternId == "VALTAN_FIST_IN_OUT" &&
					boss->strPatternId != canonical->strEntranceCinematicPatternId && boss->PendingPatternIds.empty(),
				"Battle Preview starts its edited repeat pattern on the first tick without the automatic entrance");

			if (boss && boss->strPatternId == "VALTAN_FIST_IN_OUT")
			{
				const auto currentSequence = boss->iPatternSequence;
				boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, 150u);
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();
				tests.Require(
					boss && boss->iPatternSequence == currentSequence && boss->strPatternId == "VALTAN_FIST_IN_OUT" &&
						boss->PendingPatternIds == vector<string>{"VALTAN_CROSS", "VALTAN_THREE"},
					"Actual HP crossing queues same-HP mechanics in edited order while the current pattern continues");

				for (unsigned tick = 0u; tick < 900u && boss && boss->strPatternId != "VALTAN_CROSS"; ++tick)
				{
					room.Tick(1.f / 30.f);
					boss = room.Find_TestBoss();
				}

				// 현재 패턴 도중 HP 기믹을 예약한 뒤 패턴 끝을 지난다.
				// 서버 Brain이 완료 경계 뒤에만 예약을 소비해야 진행 중이던 동작이 잘리지 않는다.
				tests.Require(
					boss && boss->strPatternId == "VALTAN_CROSS" && boss->iPatternSequence != currentSequence &&
						boss->PendingPatternIds == vector<string>{"VALTAN_THREE"},
					"Queued HP mechanic starts through the native Brain only after current pattern completion");

				if (boss)
				{
					const auto occurrences = boss->MechanicOccurrences.size();
					boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, 151u);
					room.Tick(1.f / 30.f);
					boss = room.Find_TestBoss();
					boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, 150u);
					room.Tick(1.f / 30.f);
					boss = room.Find_TestBoss();
					tests.Require(
						boss && boss->MechanicOccurrences.size() == occurrences,
						"Repeated HP crossing cannot duplicate the native once-per-encounter mechanic ledger");
				}
			}

			room.Abort_ValtanPatternFlowForOwner(owner, "preview contract owner exit");
			tests.Require(
				!room.Is_ValtanPatternFlowRunning() && !room.m_ValtanPatternFlowTest.BattlePreview,
				"Owner exit releases the preview value together with its existing Flow");

			auto originalCross = definitions->begin();

			for (; originalCross != definitions->end(); ++originalCross)
			{
				const auto& row = *originalCross;

				if (row.strPatternId == "VALTAN_CROSS")
				{
					break;
				}
			}

			tests.Require(
				originalCross != definitions->end() && originalCross->eSelection == BOSS_PATTERN_SELECTION::NORMAL &&
					originalCross->iTriggerHealthBar == 0u,
				"Preview role and HP edits never alter the published pattern catalog");

			// 실제 admission/reset과 Room tick으로 최대 HP·phase 전환 지연을 검사한다.
			// fixture의 phase만 공통 stage action 소비자와 같은 setter로 바꾸며 HP를 자동으로 내리는 실행은 추가하지 않는다.
			auto boundaryPreview = preview;

			// 입장 연출을 생략하면 FIST_IN_OUT은 게시된 100ms 뒤 정상 완료된다.
			// 네 번의 30Hz tick 동안 같은 패턴이 실행 중인 경계를 검증하도록 실제
			// 게시 FOUR_SLASH의 400ms WINDUP을 사용하고 완료 보류 판정은 그대로 검사한다.
			for (auto& window : boundaryPreview.Windows)
			{
				window.PatternIds = {"VALTAN_FOUR_SLASH"};
			}

			for (auto& mechanic : boundaryPreview.Mechanics)
			{
				if (mechanic.strPatternId == "VALTAN_CROSS")
				{
					mechanic.iHealthBar = boss->iMaximumHealthBars;
				}

				if (mechanic.strPatternId == "VALTAN_THREE")
				{
					mechanic.iHealthBar = 100u;
				}
			}

			CValtanReleaseControlChecks::Sort_Mechanics(boundaryPreview);

			auto boundaryStart = previewStart;
			boundaryStart.iRequestSequence = 2000u;
			boundaryStart.strFlowRevision = string(64u, 'c');
			boundaryStart.BattlePreview = boundaryPreview;

			const bool boundaryAdmitted =
				room.Evaluate_ValtanPatternFlowStart(owner, boundaryStart, epoch, pinned, reason) ==
				VALTAN_PATTERN_FLOW_RESULT::QUEUED;

			tests.Require(boundaryAdmitted, "Battle Preview admits maximum-HP and later-phase boundary mechanics");

			if (boundaryAdmitted)
			{

				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();
				tests.Require(
					boss && boss->iCurrentHp == boss->iMaximumHp &&
						CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_CROSS") == 0,
					"A maximum-HP preview mechanic waits for actual damage instead of running at full health");
				tests.Require(
					boss && boss->strPatternId == "VALTAN_FOUR_SLASH" && boss->strPatternStageId == "WINDUP",
					"The HP boundary fixture starts the real 400ms windup before advancing four server ticks");

				if (boss)
				{
					const auto runningSequence = boss->iPatternSequence;
					--boss->iCurrentHp;
					room.Tick(1.f / 30.f);
					boss = room.Find_TestBoss();
					tests.Require(
						boss && CValtanBrain::Calculate_HealthBar(*boss) == boss->iMaximumHealthBars &&
							CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_CROSS") == 1 &&
							boss->iPatternSequence == runningSequence,
						"The first real damage queues the 160-bar mechanic once while the current pattern continues");

					if (boss)
					{
						boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, 90u);
						room.Tick(1.f / 30.f);
						boss = room.Find_TestBoss();
						tests.Require(
							boss && boss->iPhase == 1u &&
								CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_THREE") == 0,
							"Crossing below a future-phase preview threshold waits for that phase window");

						if (boss)
						{
							(void)CBossCombatRuntime::Set_GameplayPhase(*boss, 2u);
							room.Tick(1.f / 30.f);
							boss = room.Find_TestBoss();
							tests.Require(
								boss && CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_THREE") == 1 &&
									boss->iPatternSequence == runningSequence &&
									boss->strPatternId == "VALTAN_FOUR_SLASH" && boss->strPatternStageId == "WINDUP",
								"Delayed phase entry queues an already reached preview threshold without interrupting the current pattern");

							if (boss)
							{
								boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, 101u);
								room.Tick(1.f / 30.f);
								boss = room.Find_TestBoss();

								if (boss)
								{
									boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, 90u);
								}

								room.Tick(1.f / 30.f);
								boss = room.Find_TestBoss();
								tests.Require(
									boss && CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_THREE") == 1 &&
										CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_CROSS") == 1,
									"Preview catch-up and repeated HP crossings preserve the once-per-encounter ledger");
							}
						}
					}
				}

				room.Abort_ValtanPatternFlowForOwner(owner, "boundary fixture reset");

				const auto* ghostProfile = catalog.Find_Boss("BOSS_VALTAN_GHOST");

				if (ghostProfile)
				{
					for (auto& mechanic : boundaryPreview.Mechanics)
					{
						if (mechanic.strPatternId == "VALTAN_THREE")
						{
							mechanic.iHealthBar = ghostProfile->iMaximumHealthBars;
						}
					}

					CValtanReleaseControlChecks::Sort_Mechanics(boundaryPreview);
					boundaryStart.iRequestSequence = 2001u;
					boundaryStart.strFlowRevision = string(64u, 'd');
					boundaryStart.BattlePreview = boundaryPreview;

					const bool ghostAdmitted =
						room.Evaluate_ValtanPatternFlowStart(owner, boundaryStart, epoch, pinned, reason) ==
						VALTAN_PATTERN_FLOW_RESULT::QUEUED;

					boss = room.Find_TestBoss();

					if (ghostAdmitted && boss)
					{
						(void)CBossCombatRuntime::Set_GameplayPhase(*boss, 3u);
					}

					const bool ghostActivated =
						ghostAdmitted && boss && room.Activate_ValtanGhostPhaseLoop(*boss, catalog);

					tests.Require(
						ghostActivated,
						"Preview boundary fixture uses native ghost activation and its real health reset");

					if (ghostActivated)
					{
						room.Tick(1.f / 30.f);
						boss = room.Find_TestBoss();
						// 유령의 최대 HP에서 기믹을 미리 준비한 경우도 시험한다.
						// 실제 피해가 들어오기 전에는 조건을 검사한 것만으로 패턴을 시작하면 안 된다.
						tests.Require(
							boss && CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_THREE") == 0,
							"The ghost maximum-HP preview mechanic also waits for real damage");

						if (boss)
						{
							--boss->iCurrentHp;
						}

						room.Tick(1.f / 30.f);
						boss = room.Find_TestBoss();
						tests.Require(
							boss && CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_THREE") == 1 &&
								CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_CROSS") == 0 &&
								CValtanReleaseControlChecks::Occurrences(*boss, "VALTAN_ARENA_BREAK_109") == 0,
							"Ghost damage queues its 40-bar preview mechanic without replaying previous-phase thresholds");
					}
				}

				room.Abort_ValtanPatternFlowForOwner(owner, "boundary fixture complete");
			}

			// 120줄의 실제 HP crossing과 기존 Brain 완료 경계를 확인한다. 다른 선택적
			// 기믹은 이 fixture에서만 빼고 필수 stage의 phase 전환은 실제 Room이 실행한다.
			for (auto& window : shiftedPreview.Windows)
			{
				window.PatternIds = {"VALTAN_FOUR_SLASH"};
			}

			CValtanReleaseControlChecks::Remove_Mechanics3(shiftedPreview.Mechanics);

			auto shiftedStart = previewStart;
			shiftedStart.iRequestSequence = 3000u;
			shiftedStart.strFlowRevision = string(64u, 'e');
			shiftedStart.BattlePreview = shiftedPreview;

			const bool shiftedAdmitted =
				room.Evaluate_ValtanPatternFlowStart(owner, shiftedStart, epoch, pinned, reason) ==
				VALTAN_PATTERN_FLOW_RESULT::QUEUED;

			tests.Require(
				shiftedAdmitted,
				"The current Flow admits an edited arena HP boundary through normal preview authority");

			if (shiftedAdmitted)
			{
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();

				if (boss)
				{
					const auto runningSequence = boss->iPatternSequence;
					boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, 121u);
					room.Tick(1.f / 30.f);
					boss = room.Find_TestBoss();
					tests.Require(
						boss && boss->iPhase == 1u && boss->PendingPatternIds.empty() &&
							boss->iPatternSequence == runningSequence,
						"Edited arena mechanic waits while actual boss HP is above the new boundary");

					if (boss)
					{
						boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, 120u);
						room.Tick(1.f / 30.f);
						boss = room.Find_TestBoss();
						tests.Require(
							boss && boss->iPhase == 1u && boss->iPatternSequence == runningSequence &&
								boss->strPatternId == "VALTAN_FOUR_SLASH" && boss->strPatternStageId == "WINDUP" &&
								boss->PendingPatternIds == vector<string>{"VALTAN_ARENA_BREAK_109"},
							"Reaching edited arena HP queues its required mechanic without interrupting the running pattern");

						for (unsigned tick = 0u; tick < 1800u && boss && boss->strPatternId != "VALTAN_ARENA_BREAK_109";
							 ++tick)
						{
							room.Tick(1.f / 30.f);
							boss = room.Find_TestBoss();
						}

						tests.Require(
							boss && boss->strPatternId == "VALTAN_ARENA_BREAK_109" &&
								boss->iPatternSequence != runningSequence && boss->iPhase == 1u,
							"Edited arena mechanic starts only after the previous native pattern completes");

						for (unsigned tick = 0u; tick < 1800u && boss && boss->iPhase == 1u; ++tick)
						{
							room.Tick(1.f / 30.f);
							boss = room.Find_TestBoss();
						}

						const auto* activePreview = boss ? room.Resolve_ValtanBattlePreview(*boss) : nullptr;
						tests.Require(
							boss && boss->iPhase == 2u && boss->strPatternId == "VALTAN_ARENA_BREAK_109" &&
								CValtanBrain::Calculate_HealthBar(*boss) == 120u && activePreview &&
								activePreview->Find_Rotation(2u, 120u),
							"The unchanged arena IMPACT stage enters phase two at the edited boundary with a matching repeat window");
					}
				}

				room.Abort_ValtanPatternFlowForOwner(owner, "edited arena boundary fixture complete");
			}
		}
	}

	auto legacy = play;
	legacy.iRequestSequence = 3u;
	legacy.eOperation = VALTAN_TEST_OPERATION::ARM_HEALTH_BAR;
	tests.Require(
		room.Evaluate_ValtanTest(owner, legacy, bar) == VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE,
		"Retired revision-unaware health-bar controls remain rejected");
#ifdef NDEBUG
	room.m_eWorldId = WORLD_ID::CHARACTER_SELECT_ARENA;
	tests.Require(
		room.Evaluate_ValtanTest(owner, play, bar) == VALTAN_TEST_RESULT::REJECTED_WRONG_WORLD,
		"Release does not enable the unrelated Character Select Valtan test");
	room.m_eWorldId = WORLD_ID::VALTAN_ARENA;
#endif
}

NS_END
