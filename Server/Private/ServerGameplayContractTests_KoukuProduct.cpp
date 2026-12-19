#include "ServerGameplayContractTests_Runner.h"
#include "Server_Defines.h"
#include "ServerGameplayContractTests.h"
#include "ClientSession.h"
#include "GameplayCatalog.h"
#include "GameRoom.h"
#include "KoukuSaydonBrain.h"
#include "Gameplay/WorldCollisionContract.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
#include "ServerApp.h"
#include "ServerNavigation.h"
#include "WorldBootstrap.h"
#include "WorldDestructionBootstrapContractTests.h"
#include <Windows.h>
#include <process.h>
#include <cstdlib>

using namespace LostArk::Shared;

namespace ranges = std::ranges;

NS_BEGIN(LostArk::Server)

// 검사 호출 · main(Main.cpp)
int CServerGameplayContractRunner::Run_KoukuDraft()
{
	TESTS tests{};
	CGameplayCatalog catalog;

	if (!catalog.Load())
	{
		std::cout << catalog.Get_Status() << '\n';
		return 1;
	}

	Run_KoukuDraftContracts(tests, catalog);
	std::cout << "failures : " << tests.failures << '\n';

	return tests.failures == 0 ? 0 : 1;
}

// 검사 호출 · main(Main.cpp)
int CServerGameplayContractRunner::Run_KoukuProductOnly()
{
	int result = 1;

	struct TEST_EXECUTE final
	{
		static void Run(void* output)
		{
			std::cout << std::unitbuf;
			TESTS tests{};
			CGameplayCatalog catalog;

			if (!catalog.Load())
			{
				std::cout << catalog.Get_Status() << '\n';
				return;
			}

			Run_KoukuSaydonLogicRuntimeContracts(tests, catalog);
			Run_KoukuMarioEntryContact(tests);
			Run_KoukuProduct(tests, catalog);
			std::cout << "failures : " << tests.failures << '\n';
			*static_cast<int*>(output) = tests.failures == 0 ? 0 : 1;
		}
	};

	const auto execute = &TEST_EXECUTE::Run;

	return Run_WithContractWorkerStack(execute, &result) ? result : 1;
}

struct CServerGameplayContractRunner::CKoukuProductChecks final
{
	enum class MARIO_SCENARIO
	{
		NO_ENTRY,
		RETURN_AFTER_CHAIN,
		RETURN_EARLY,
		PARTY,
		DEATH,
		DISCONNECT,
		LAST_TICK_ENTRY,
		NO_FOLLOWUP,
		CANCEL
	};

	enum class PARENT_ENTRY
	{
		AUTHORED_STAGE,
		LIVE_COUNTER,
		REQUEST_STAGE,
		AFTER_WINDOW,
		LAST_TICK,
		LAST_TICK_SINGLE,
		MULTI_WINDOW
	};

	enum class ENTRY_FOLLOWUP_CASE
	{
		NORMAL_INSIDE,
		NO_CONTACT,
		DESTINATION_REJECT,
		LAST_TICK_REJECT,
		LAST_TICK_DESTINATION_REJECT,
		LAST_TICK_SUCCESS,
		PARTY_SUCCESS,
		SOLO_WAIT,
		AUTHORED_TIMEOUT
	};

	static auto Count_Cues(auto& entry, auto& play, bool& duplicateBody)
	{
		size_t count = 0u;
		duplicateBody = false;

		for (const auto& frame : entry.Frames)
		{
			CPacketReader reader(frame.Payload);

			if (frame.ePacketType == PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY)
			{
				S2C_WORLD_SEQUENCE_PLAY decoded;

				if (Read_Message(reader, decoded) && decoded.iCombatBodyNetEntityId == play.iCombatBodyNetEntityId)
				{
					++count;
				}
			}
			else if (frame.ePacketType == PACKET_TYPE::S2C_WORLD_ENTITY_SPAWNED)
			{
				S2C_WORLD_ENTITY_SPAWNED decoded;

				if (Read_Message(reader, decoded) && decoded.iNetEntityId == play.iCombatBodyNetEntityId)
				{
					duplicateBody = true;
				}
			}
		}

		return count;
	}

	static auto Seed_OwnedObject(CGameRoom& room, const SERVER_PLAYER& player)
	{
		auto transaction = room.m_CombatObjectRuntime.Begin_Transaction();
		SERVER_COMBAT_OBJECT object{};
		object.iCombatObjectId = 993u;
		object.iSourceNetEntityId = player.iNetEntityId;
		object.iSourcePlayerId = player.iPlayerId;
		object.fRemainingMilliseconds = 1000.f;
		transaction.Objects.push_back(object);

		return room.m_CombatObjectRuntime.Commit(std::move(transaction));
	}

	static void Set_Count(string& bytes, const uint32_t count)
	{
		const auto end = bytes.find('\n'), column = bytes.rfind('\t', end);
		bytes.replace(column + 1u, end - column - 1u, std::to_string(count));
	}

	static auto Load(auto& path, auto& generation, const string& bytes)
	{
		{
			ofstream file(path, std::ios::binary | std::ios::trunc);
			file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
		}
		GameplayDataRevision hash;
		string status;

		return CGameData_Manager::Hash_GameplayFileForAdmission(path, hash, status) &&
			   generation->Load_FromBootstrap(std::filesystem::canonical(path), hash, hash);
	}

	static bool Check_Selected(auto& marioCandidates, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& id = *it;

			if (!(marioCandidates.contains(id)))
			{
				return false;
			}
		}

		return true;
	}

	static auto Mario_Scenario(
		auto& tests,
		auto& noEntryCompletionTick,
		auto& marioCandidates,
		const MARIO_SCENARIO scenario,
		const uint32_t seed = 71023u,
		const bool immediateRevive = false)
	{
		const bool noFollowup = scenario == MARIO_SCENARIO::NO_FOLLOWUP || scenario == MARIO_SCENARIO::CANCEL;
		const bool enterPortal = scenario != MARIO_SCENARIO::NO_ENTRY && !noFollowup;
		const bool interruptedScenario = scenario == MARIO_SCENARIO::DEATH || scenario == MARIO_SCENARIO::DISCONNECT;
		const uint8_t marioStage = scenario == MARIO_SCENARIO::DEATH ? 2u : 3u;
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		const auto* placement = room->Find_Placement("boss.koukusaydon.g3.saydon");
		SERVER_WORLD_ENTITY boss{};

		if (!room->Is_Ready() || !placement || !room->Build_WorldEntity(*placement, room->m_iNextNetEntityId++, boss))
		{
			tests.Require(false, "Load Mario scenario from the published Gate 3 placement");
			return vector<string>{};
		}

		// Fix the test's two-completion/six-candidate scenario explicitly. Live authoring may
		// select a different count or pool without changing this optional runtime contract.
		{
			auto generation = std::make_shared<CGameplayCatalog>(room->m_GameplayCatalog.Active());
			auto* definitions =
				const_cast<vector<BOSS_PATTERN_DEFINITION>*>(generation->Find_BossPatterns("ENCOUNTER_KOUKUSAYDON_G1"));

			if (definitions)
			{
				for (auto& definition : *definitions)
				{
					if (definition.strPatternId == "KOUKUSAYDON_G1_PATTERN_34")
					{
						for (auto& window : definition.LogicWindows)
						{
							if (window.eKind == BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT)
							{
								window.iCompletionCount = 2u;
								window.PatternIds = {
									"KOUKUSAYDON_G1_PATTERN_38",
									"KOUKUSAYDON_G1_PATTERN_39",
									"KOUKUSAYDON_G1_PATTERN_40",
									"KOUKUSAYDON_G1_PATTERN_43",
									"KOUKUSAYDON_G1_PATTERN_52",
									"KOUKUSAYDON_G1_PATTERN_46"};
								window.OnSuccess.clear();

								if (!noFollowup)
								{
									BOSS_PATTERN_LOGIC_RESULT followup{};
									followup.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::FOLLOWUP_PATTERN;
									followup.strPatternId = "KOUKUSAYDON_G1_PATTERN_33";
									window.OnSuccess = {followup};
								}
							}
						}
					}
				}
			}

			// This fixture exercises optional success with no entrant, independently of
			// a designer-authored failure policy on the current product's entry window.
			if (definitions)
			{
				for (auto& definition : *definitions)
				{
					if (definition.strPatternId == "KOUKUSAYDON_G1_PATTERN_34")
					{
						for (auto& window : definition.LogicWindows)
						{
							if (window.eKind == BOSS_PATTERN_LOGIC_KIND::ENTER_AREA)
							{
								window.OnTimeout.clear();
								window.iDurationMs = 100000u;
								definition.iTimelineDurationMs =
									(std::max)(definition.iTimelineDurationMs, window.iStartMs + window.iDurationMs);
							}
						}
					}
				}
			}

			room->m_pKoukuPublishedProductGeneration = std::move(generation);
		}
		const auto bossId = boss.iNetEntityId;
		room->m_WorldEntities.push_back(boss);
		SERVER_PLAYER player{};
		player.iPlayerId = 923u;
		player.iNetEntityId = 924u;
		player.iSessionId = 925u;
		player.iCurrentHp = player.iMaximumHp = 100000u;
		player.isCombatReady = true;
		player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
		player.fPositionX = boss.fPositionX;
		player.fPositionY = boss.fPositionY;
		player.fPositionZ = boss.fPositionZ;

		if (!enterPortal || scenario == MARIO_SCENARIO::LAST_TICK_ENTRY)
		{
			player.fPositionX += 25.f;
		}

		room->m_Players.emplace(player.iPlayerId, player);

		if (interruptedScenario)
		{
			// A disconnected transport may already be expired; the room bindings still own departure cleanup.
			room->m_Sessions.emplace(player.iSessionId, weak_ptr<CClientSession>{});
			room->m_PlayerIdBySessionId.emplace(player.iSessionId, player.iPlayerId);
			room->m_PlayerIdByEntityId.emplace(player.iNetEntityId, player.iPlayerId);
		}

		if (scenario == MARIO_SCENARIO::PARTY)
		{
			auto other = player;
			other.iPlayerId = 926u;
			other.iNetEntityId = 927u;
			other.iSessionId = 928u;
			other.fPositionX += 25.f;
			room->m_Players.emplace(other.iPlayerId, other);
		}

		C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request{};
		request.iRequestSequence = 1u;
		request.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
		request.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
		request.Scope.strGateId = "GATE3";
		request.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
		request.Scope.strBossPlacementId = "boss.koukusaydon.g3.saydon";
		request.Scope.strBossArchetypeId = "BOSS_KOUKUSAYDON_G3_SAYDON";
		request.Scope.ExpectedGameplayRevision = room->m_GameplayCatalog.Get_ActiveRevision();
		request.Scope.iExpectedSourceRevision =
			CKoukuSaydonBrain::Resolve_ProductSourceRevision(room->m_GameplayCatalog.Active());
		request.strPatternId = "KOUKUSAYDON_G1_PATTERN_34";
		request.iMarioTestStartStage = marioStage;
		request.iMarioTestSeed = seed;
		CPacketWriter requestWriter;
		C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST decoded{};
		bool codec = Write_Message(requestWriter, request);
		CPacketReader requestReader(requestWriter.Get_Buffer());
		codec = codec && Read_Message(requestReader, decoded) && decoded.iMarioTestStartStage == marioStage &&
				decoded.iMarioTestSeed == seed;

		auto oldPayload = requestWriter.Get_Buffer();
		oldPayload.erase(oldPayload.begin(), oldPayload.begin() + 5u);
		CPacketReader oldReader(oldPayload);
		codec = codec && !Read_Message(oldReader, decoded) && decoded.iMarioTestStartStage == marioStage;

		auto invalid = request;
		invalid.iMarioTestStartStage = 5u;
		CPacketWriter invalidWriter;
		tests.Require(
			codec && !Write_Message(invalidWriter, invalid),
			"Round-trip Mario test state and reject old or invalid request payload transactionally");
		S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result{};
		const bool queued =
			KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED == room->Evaluate_KoukuSaydonPatternTest(925u, request, result);

		if (!queued)
		{
			std::cerr << "Mario admission: " << result.strReason << '\n';
			tests.Require(false, "Admit actual Mario phase 1 with its dependency closure");
			return vector<string>{};
		}

		vector<string> selected;
		uint32_t completed = 0u, phase2Tick = 0u, completionTick = 0u, returnTick = 0u;
		bool bounded = true, retained = false, wire = false, returnStarted = false, aborted = false, waited = false;
		bool entryCommitted = false, landedBeforeCount = false, terminalCompleted = false, mechanicFailed = false;
		uint32_t finalChildStartTick = 0u, finalChildDurationTicks = 0u;

		for (uint32_t tick = 1u; tick < 2400u; ++tick)
		{
			room->m_iServerTick = tick;

			if (returnStarted && room->m_Players.contains(player.iPlayerId) &&
				room->m_Players.at(player.iPlayerId).TriggerMove.isActive)
			{
				room->Update_Players(1.f / 30.f);
			}

			if (scenario == MARIO_SCENARIO::LAST_TICK_ENTRY && tick == noEntryCompletionTick &&
				!room->m_KoukuSaydonPatternTest.Members.empty())
			{
				const auto& anchor = room->m_KoukuSaydonPatternTest.Members.front().MarioEntryAnchor;

				if (anchor)
				{
					auto& entrant = room->m_Players.at(player.iPlayerId);
					entrant.fPositionX = anchor->fPositionX;
					entrant.fPositionY = anchor->fPositionY;
					entrant.fPositionZ = anchor->fPositionZ;
				}
			}

			room->Prepare_KoukuTestTick(tick);
			auto* live =
				room->Find_KoukuSaydonArenaBoss(request.Scope.strBossPlacementId, request.Scope.strBossArchetypeId);

			if (room->m_KoukuSaydonPatternTest.Members.empty())
			{
				const auto receipt = room->m_KoukuSaydonPatternTestReceiptBySessionId.find(player.iSessionId);

				if (scenario == MARIO_SCENARIO::DISCONNECT)
				{
					aborted = room->Is_Ready() && room->m_Players.empty() && room->m_Sessions.empty() &&
							  room->m_PlayerIdBySessionId.empty() && room->m_PlayerIdByEntityId.empty() && !live &&
							  room->m_KoukuMario.Get_NextEntryStage() == 1u &&
							  room->m_PendingKoukuSaydonPatternTestLifecycle.empty() &&
							  receipt == room->m_KoukuSaydonPatternTestReceiptBySessionId.end() &&
							  room->Get_Status() == "Replayable arena reset after the room became empty";
				}
				else
				{
					aborted =
						scenario == MARIO_SCENARIO::DEATH && room->Get_Status().find("entrant died") != string::npos &&
						receipt != room->m_KoukuSaydonPatternTestReceiptBySessionId.end() &&
						receipt->second.LastLifecycle &&
						receipt->second.LastLifecycle->eState == KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ABORTED &&
						receipt->second.LastLifecycle->strReason == room->Get_Status();
				}

				bounded = bounded && aborted;
				break;
			}

			if (scenario == MARIO_SCENARIO::DEATH &&
				room->m_KoukuSaydonPatternTest.ePhase == CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
			{
				const auto receipt = room->m_KoukuSaydonPatternTestReceiptBySessionId.find(player.iSessionId);
				mechanicFailed =
					live && live->iNetEntityId == bossId && live->iCurrentHp &&
					receipt != room->m_KoukuSaydonPatternTestReceiptBySessionId.end() &&
					receipt->second.LastLifecycle &&
					receipt->second.LastLifecycle->eState == KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED &&
					!room->m_KoukuSaydonPatternTest.Members.front().bCompletionChainSuccessQueued;
				bounded = bounded && mechanicFailed;
				break;
			}

			if (!live || !room->Update_KoukuSaydonBoss(*live, tick))
			{
				bounded = false;
				break;
			}

			if (room->m_KoukuSaydonPatternTest.ePhase == CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
			{
				const auto receipt = room->m_KoukuSaydonPatternTestReceiptBySessionId.find(player.iSessionId);
				terminalCompleted =
					noFollowup && receipt != room->m_KoukuSaydonPatternTestReceiptBySessionId.end() &&
					receipt->second.LastLifecycle &&
					receipt->second.LastLifecycle->eState == KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED;
				bounded = bounded && terminalCompleted && completed == 1u && finalChildDurationTicks &&
						  tick + 1u >= finalChildStartTick + finalChildDurationTicks && live->strPatternId.empty() &&
						  room->m_KoukuMario.Get_PendingEntries().empty();

				if (terminalCompleted)
				{
					completed = 2u;
					completionTick = tick;
				}

				break;
			}

			room->Commit_KoukuMarioEntries();
			// Committing the entry can append Mario objects and reallocate world entities.
			live = room->Find_KoukuSaydonArenaBoss(request.Scope.strBossPlacementId, request.Scope.strBossArchetypeId);

			if (!live)
			{
				bounded = false;
				break;
			}

			const auto& member = room->m_KoukuSaydonPatternTest.Members.front();

			if (noFollowup && member.bCompletionChainStarted && member.iCompletionChainCompleted == 1u &&
				member.ePhase == CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::ACTIVE && !finalChildStartTick)
			{
				finalChildStartTick = live->iPatternStartTick;
				string childStatus;
				const auto* child = CKoukuSaydonBrain::Find_AnimationOnlyPattern(
					*room->Resolve_KoukuProductCatalog(),
					live->strPatternId,
					childStatus);

				if (child)
				{
					uint32_t totalMs = 0u;

					for (const auto& stage : child->Stages)
					{
						totalMs += stage.iDurationMs;
						finalChildDurationTicks += CKoukuSaydonLogicRuntime::Ticks_FromMs(stage.iDurationMs);
					}

					if (child->bFixedTimelineClock)
					{
						finalChildDurationTicks = CKoukuSaydonLogicRuntime::Ticks_FromMs(totalMs);
					}
				}
			}

			entryCommitted = entryCommitted || member.bMarioEntryConsumed;

			if (member.bCompletionChainStarted && selected.empty())
			{
				selected.assign(
					member.PatternIds.begin() + member.iCompletionChainFirstIndex,
					member.PatternIds.begin() + member.iCompletionChainFirstIndex + member.iCompletionChainCount);
			}

			bounded = bounded && member.iCompletionChainCompleted >= completed &&
					  member.iCompletionChainCompleted <= completed + 1u;
			completed = member.iCompletionChainCompleted;

			if (completed == 2u && !completionTick)
			{
				completionTick = tick;
			}

			if (member.bMarioReturnCompleted && !returnTick)
			{
				returnTick = tick;
				landedBeforeCount = completed < 2u;
			}

			if (completed < 2u && member.bCompletionChainStarted)
			{
				bounded = bounded &&
						  std::find(member.PatternIds.begin(), member.PatternIds.end(), "KOUKUSAYDON_G1_PATTERN_33") ==
							  member.PatternIds.end();
				retained = retained || member.MarioEntryAnchor.has_value();
				S2C_KOUKUSAYDON_BUNDLE_STATE state{}, decodedState{};
				CPacketWriter writer;

				if (room->Build_KoukuBundleState(state) && Write_Message(writer, state))
				{
					CPacketReader reader(writer.Get_Buffer());
					wire = Read_Message(reader, decodedState) &&
						   decodedState.Members.front().iBossNetEntityId == bossId &&
						   (member.ePhase != CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::ACTIVE ||
							decodedState.Members.front().iStartTick == live->iPatternStartTick) &&
						   (member.bMarioEntryConsumed
								? decodedState.Members.front().strMarioEntryPatternId.empty()
								: decodedState.Members.front().strMarioEntryPatternId == request.strPatternId &&
									  decodedState.Members.front().iMarioEntryStage == marioStage);

					auto truncated = writer.Get_Buffer();
					truncated.pop_back();
					CPacketReader shortReader(truncated);
					wire =
						wire && !Read_Message(shortReader, decodedState) && decodedState.iRunEpoch == state.iRunEpoch;

					auto oldState = writer.Get_Buffer();
					oldState.resize(oldState.size() - (27u + state.Members.front().strMarioEntryPatternId.size()));
					CPacketReader oldStateReader(oldState);
					auto invalidState = state;
					invalidState.Members.front().iMarioEntryStage = 5u;
					CPacketWriter invalidStateWriter;
					wire = wire && !Read_Message(oldStateReader, decodedState) &&
						   !Write_Message(invalidStateWriter, invalidState);
				}
			}

			if (scenario == MARIO_SCENARIO::CANCEL && member.bCompletionChainStarted && !completed)
			{
				room->Clear_KoukuSaydonPatternTest(false, "Mario chain contract cancellation");

				const auto receipt = room->m_KoukuSaydonPatternTestReceiptBySessionId.find(player.iSessionId);
				tests.Require(
					room->m_KoukuSaydonPatternTest.Members.empty() &&
						receipt != room->m_KoukuSaydonPatternTestReceiptBySessionId.end() &&
						receipt->second.LastLifecycle &&
						receipt->second.LastLifecycle->eState == KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ABORTED,
					"Cancellation before child completion aborts rather than completing the two-pattern chain");
				return selected;
			}

			if (member.bCompletionChainAwaitingReturn && member.bMarioSoloReturnRequired &&
				!member.bMarioReturnCompleted)
			{
				waited = waited || tick > completionTick;
				bounded = bounded && live->strPatternId.empty() && !member.bCompletionChainSuccessQueued &&
						  std::find(member.PatternIds.begin(), member.PatternIds.end(), "KOUKUSAYDON_G1_PATTERN_33") ==
							  member.PatternIds.end();

				if (interruptedScenario && tick == completionTick + 5u)
				{
					if (scenario == MARIO_SCENARIO::DEATH)
					{
						auto& entrant = room->m_Players.at(player.iPlayerId);
						entrant.iCurrentHp = 0u;
						entrant.eAction = PLAYER_ACTION_STATE::DEAD;

						if (immediateRevive)
						{
							room->Update_MarioControlState(entrant);
							entrant.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
							C2S_REVIVE_PLAYER revive{};
							revive.iClientSequence = 1u;
							room->Handle_RevivePlayer(player.iSessionId, revive);
							tests.Require(
								entrant.iCurrentHp == entrant.iMaximumHp && entrant.isCombatReady,
								"The next command drain can revive a returned Mario corpse before test preparation");
						}
					}
					else
					{
						room->Leave(player.iSessionId, PLAYER_DESPAWN_REASON::DISCONNECTED, false);
					}

					continue;
				}
			}

			const bool returnEarly = scenario == MARIO_SCENARIO::RETURN_EARLY && member.bMarioEntryConsumed;
			const bool returnAfter =
				(scenario == MARIO_SCENARIO::RETURN_AFTER_CHAIN || scenario == MARIO_SCENARIO::LAST_TICK_ENTRY) &&
				completionTick && tick >= completionTick + 60u;

			if (!returnStarted && (returnEarly || returnAfter))
			{
				auto& entrant = room->m_Players.at(player.iPlayerId);

				// This fixture owns chain/return ordering; ball-hit admission is covered
				// by DebugTeleport. Complete the assigned published ball challenge before
				// asking the real typed command to begin its authoritative return motion.
				for (const auto& ball : room->m_WorldBootstrap.Get_MarioBalls())
				{
					if (ball.stage == entrant.iMarioStage && ball.layout == entrant.iMarioLayoutVariant &&
						ball.color + 1u == entrant.iMarioRequiredColor &&
						room->m_KoukuMario.Count_MatchingBalls(room->m_WorldBootstrap.Get_MarioBalls(), entrant) < 3u)
					{
						room->m_KoukuMario.Pop_Balls(entrant.iMarioStage, static_cast<uint16_t>(1u << ball.slot));
					}
				}

				tests.Require(
					room->m_KoukuMario.Count_MatchingBalls(room->m_WorldBootstrap.Get_MarioBalls(), entrant) == 3u,
					"Prepare three assigned-colour balls before the real Mario chain return command");
				bool began = false;

				if (returnEarly)
				{
					C2S_MARIO_RETURN command{};
					command.iClientSequence = 1u;
					command.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
					began = room->Apply_MarioReturn(entrant, command).eResult == MARIO_RETURN_RESULT::ACCEPTED;

					const auto motion = entrant.TriggerMove;
					began = began &&
							room->Apply_MarioReturn(entrant, command).eResult == MARIO_RETURN_RESULT::ACCEPTED &&
							entrant.TriggerMove.fElapsedSeconds == motion.fElapsedSeconds;
				}
				else
				{
					// The current product pins a pattern-owned landing. The typed Return
					// command consumes it; replaying the static exit action would bypass it.
					C2S_MARIO_RETURN command{};
					command.iClientSequence = 1u;
					command.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
					began = room->Apply_MarioReturn(entrant, command).eResult == MARIO_RETURN_RESULT::ACCEPTED;
				}

				tests.Require(
					began && entrant.TriggerMove.isActive && !member.bMarioReturnCompleted,
					"Start terminal return through authored motion and keep the solo gate closed before landing");

				if (!began)
				{
					bounded = false;
					break;
				}

				room->Complete_KoukuMarioReturn(entrant, "Mario3_Trigger_12", tick);
				bounded = bounded && !member.bMarioReturnCompleted;
				returnStarted = true;
			}

			if (member.PatternIds[member.iPatternIndex] == "KOUKUSAYDON_G1_PATTERN_33")
			{
				phase2Tick = tick;

				if (member.bMarioReturnCompleted)
				{
					room->Complete_KoukuMarioReturn(room->m_Players.at(player.iPlayerId), "Mario3_Trigger_12", tick);
					room->Prepare_KoukuTestTick(tick);
				}

				bounded =
					bounded &&
					std::count(member.PatternIds.begin(), member.PatternIds.end(), "KOUKUSAYDON_G1_PATTERN_33") == 1;
				break;
			}
		}

		if (scenario == MARIO_SCENARIO::NO_ENTRY)
		{
			noEntryCompletionTick = completionTick;
		}

		tests.Require(
			bounded && retained && wire && selected.size() == 2u &&
				set<string>(selected.begin(), selected.end()).size() == 2u &&
				CKoukuProductChecks::Check_Selected(marioCandidates, selected.begin(), selected.end()) &&
				completed == 2u &&
				(noFollowup ? terminalCompleted && !phase2Tick
							: (interruptedScenario ? (scenario == MARIO_SCENARIO::DEATH ? phase2Tick > completionTick
																						: aborted && !phase2Tick)
												   : phase2Tick > completionTick)),
			"Count two distinct Server-selected real pattern completions and preserve optional terminal or followup behavior");

		const auto expectedNextStage =
			scenario == MARIO_SCENARIO::DISCONNECT ? 1u : (enterPortal ? marioStage + 1u : marioStage);

		tests.Require(
			entryCommitted == enterPortal && room->m_KoukuMario.Get_NextEntryStage() == expectedNextStage,
			"Advance the successful-entry count once and reset it after the last real session leaves");

		if (scenario == MARIO_SCENARIO::RETURN_AFTER_CHAIN || scenario == MARIO_SCENARIO::LAST_TICK_ENTRY)
		{
			tests.Require(
				waited && returnTick > completionTick && phase2Tick >= returnTick &&
					!room->m_Players.at(player.iPlayerId).iMarioStage,
				"Wait for the solo entrant's actual terminal landing even when entry commits on the last child tick");
		}

		if (scenario == MARIO_SCENARIO::RETURN_EARLY)
		{
			tests.Require(
				landedBeforeCount && phase2Tick == completionTick + 1u,
				"A solo return completed first still waits for two patterns and queues phase 2 once");
		}

		if (scenario == MARIO_SCENARIO::NO_ENTRY || scenario == MARIO_SCENARIO::PARTY)
		{
			tests.Require(
				!waited && !returnStarted && phase2Tick == completionTick + 1u,
				"No entrant and a multiplayer entry both keep the existing immediate two-pattern success path");
		}

		if (scenario == MARIO_SCENARIO::DISCONNECT)
		{
			tests.Require(
				waited && aborted && !phase2Tick,
				"A solo entrant disconnect retains explicit departure cleanup without phase-2 success");
		}

		if (scenario == MARIO_SCENARIO::DEATH)
		{
			tests.Require(
				waited && phase2Tick > completionTick &&
					room->m_KoukuSaydonPatternTest.Members.front().bCompletionChainSuccessQueued,
				"A dead or immediately revived Mario entrant releases the solo return gate and continues phase 2");
			auto& raid = room->m_KoukuRaid.Get_Run();
			raid.pCatalog = room->m_pKoukuPublishedProductGeneration;
			raid.iOwnerSessionId = player.iSessionId;
			raid.PlayerIds = {player.iPlayerId};
			raid.iPrimaryBossId = bossId;
			raid.bEntryRunning = true;
			raid.iTestEpoch = result.iRoomTestEpoch;
			raid.State.iRunEpoch = 1u;
			raid.State.strGateId = "GATE3";
			raid.State.ePhase = KOUKUSAYDON_RAID_PHASE::COMBAT;
			raid.State.PinnedGameplayRevision = room->m_GameplayCatalog.Get_ActiveRevision();
			auto& entrant = room->m_Players.at(player.iPlayerId);
			room->Update_MarioControlState(entrant);
			entrant.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
			C2S_REVIVE_PLAYER revive{};
			revive.iClientSequence = immediateRevive ? 2u : 1u;
			room->Handle_RevivePlayer(player.iSessionId, revive);

			const auto* live =
				room->Find_KoukuSaydonArenaBoss(request.Scope.strBossPlacementId, request.Scope.strBossArchetypeId);

			// 마리오에서 사망한 뒤 부활 명령을 처리한다.
			// 캐릭터만 복귀하고 진행 중인 2페이즈 회차와 생존 보스는 유지돼야 한다.
			tests.Require(
				entrant.iCurrentHp == entrant.iMaximumHp && entrant.isCombatReady &&
					entrant.eAction == PLAYER_ACTION_STATE::NONE && !entrant.iMarioStage &&
					room->m_KoukuRaid.Is_Running() && live && live->iNetEntityId == bossId && live->iCurrentHp &&
					live->strPatternId == "KOUKUSAYDON_G1_PATTERN_33",
				"Typed revival after Mario death preserves the same living boss and the running phase-2 occurrence");
		}

		return selected;
	}

	static auto Find_LogicWindows(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& window = *it;

			if (window.eKind == BOSS_PATTERN_LOGIC_KIND::ENTER_AREA && !window.CardRegions.empty() &&
				window.OnSuccess.size() == 1u &&
				window.OnSuccess.front().eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER)
			{
				return it;
			}
		}

		return last;
	}

	static bool Has_LogicWindows(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& window = *it;

			if (window.eKind == BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT)
			{
				return false;
			}
		}

		return true;
	}

	static void Parent_MarioEntry(auto& tests, const PARENT_ENTRY scenario)
	{
		const string parentId = "KOUKUSAYDON_CONTRACT_PLAIN_ENTRY";
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		const auto* placement = room->Find_Placement("boss.koukusaydon.g3.saydon");
		SERVER_WORLD_ENTITY boss{};

		if (!room->Is_Ready() || !placement || !room->Build_WorldEntity(*placement, room->m_iNextNetEntityId++, boss))
		{
			tests.Require(false, "Load parent Mario entry scenario from the published Gate 3 placement");
			return;
		}

		const uint8_t authoredStage = scenario == PARENT_ENTRY::LIVE_COUNTER ? 0u : 1u;
		const uint8_t expectedStage = scenario == PARENT_ENTRY::LIVE_COUNTER    ? 3u
									  : scenario == PARENT_ENTRY::REQUEST_STAGE ? 2u
									  : scenario == PARENT_ENTRY::MULTI_WINDOW  ? 4u
																				: 1u;
		const bool finalTick = scenario == PARENT_ENTRY::LAST_TICK || scenario == PARENT_ENTRY::LAST_TICK_SINGLE;
		auto generation = std::make_shared<CGameplayCatalog>(room->m_GameplayCatalog.Active());
		auto* definitions =
			const_cast<vector<BOSS_PATTERN_DEFINITION>*>(generation->Find_BossPatterns("ENCOUNTER_KOUKUSAYDON_G1"));

		if (definitions)
		{
			auto source = definitions->begin();

			for (; source != definitions->end(); ++source)
			{
				const auto& pattern = *source;

				if (pattern.strPatternId == "KOUKUSAYDON_G1_PATTERN_88")
				{
					break;
				}
			}

			if (source != definitions->end() && !source->Stages.empty())
			{
				auto entry = source->LogicWindows.begin();

				for (; entry != source->LogicWindows.end(); ++entry)
				{
					const auto& window = *entry;

					if (window.eKind == BOSS_PATTERN_LOGIC_KIND::ENTER_AREA && !window.CardRegions.empty())
					{
						break;
					}
				}

				if (entry != source->LogicWindows.end())
				{
					auto plain = *source;
					auto portal = *entry;
					plain.strPatternId = parentId;
					plain.strActionId = "contract.plain.mario.entry";
					plain.ParentChildren.clear();
					plain.strParentLoopStartOccurrenceId.clear();
					plain.WorldSequences.clear();
					plain.MechanicTriggers.clear();
					plain.SceneProfiles.clear();
					plain.BossMotion.reset();
					plain.bResetBossToSpawn = false;
					plain.ResetBossYawDegrees.reset();
					plain.Stages.resize(1u);
					plain.iExpectedStageCount = 1u;
					plain.Stages.front().iDurationMs = 3000u;
					plain.Stages.front().Motion = {};
					plain.Stages.front().Actions.clear();
					plain.Stages.front().Branches.clear();
					plain.iTimelineDurationMs = 3000u;
					portal.strWindowId = parentId + ".logic.1";
					portal.iStartMs = 100u;
					portal.iDurationMs = 1000u;
					portal.OnTimeout.clear();
					plain.LogicWindows = {portal};
					definitions->push_back(std::move(plain));
				}
			}
		}

		BOSS_LOGIC_REGION region{};
		uint32_t windowStartMs = 0u, windowEndMs = 0u;
		bool authored = false, chainFree = false;

		if (definitions)
		{
			for (auto& definition : *definitions)
			{
				if (definition.strPatternId == parentId)
				{

					chainFree = CKoukuProductChecks::Has_LogicWindows(
						definition.LogicWindows.begin(),
						definition.LogicWindows.end());

					for (auto& window : definition.LogicWindows)
					{
						if (window.strWindowId == parentId + ".logic.1" &&
							window.eKind == BOSS_PATTERN_LOGIC_KIND::ENTER_AREA && !window.CardRegions.empty())
						{
							BOSS_PATTERN_LOGIC_RESULT entry{};
							entry.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER;
							entry.iMarioEntryStage = authoredStage;
							window.OnSuccess = {entry};
							region = window.CardRegions.front();
							windowStartMs = window.iStartMs;
							windowEndMs = window.iStartMs + window.iDurationMs;
							authored = true;
						}
					}

					if (scenario == PARENT_ENTRY::MULTI_WINDOW && authored)
					{
						auto first = definition.LogicWindows.begin();

						for (; first != definition.LogicWindows.end(); ++first)
						{
							const auto& window = *first;

							if (window.strWindowId == parentId + ".logic.1")
							{
								break;
							}
						}

						auto second = *first;
						second.strWindowId = parentId + ".logic.second-entry";
						second.OnSuccess.front().iMarioEntryStage = 4u;

						for (auto& firstRegion : first->CardRegions)
						{
							firstRegion.fCenterX += 50.f;
						}

						definition.LogicWindows.push_back(std::move(second));
					}

					if (finalTick && authored)
					{
						BOSS_PATTERN_LOGIC_WINDOW stagger{};
						stagger.strWindowId = parentId + ".logic.lasttick";
						stagger.eKind = BOSS_PATTERN_LOGIC_KIND::STAGGER_WINDOW;
						stagger.iStartMs = windowStartMs;
						stagger.iDurationMs = windowEndMs - windowStartMs;
						stagger.iThreshold = 1000u;
						stagger.bEndsPatternOnSuccess = true;
						definition.LogicWindows.push_back(stagger);
					}
				}
			}
		}

		string status;
		const auto* parent = CKoukuSaydonBrain::Find_AnimationOnlyPattern(*generation, parentId, status);
		tests.Require(
			authored && chainFree && parent && CKoukuSaydonLogicRuntime::Has_MarioEntry(*parent) &&
				CKoukuSaydonLogicRuntime::Find_MarioEntryResult(*parent) &&
				CKoukuSaydonLogicRuntime::Find_MarioEntryResult(*parent)->iMarioEntryStage == authoredStage,
			"An isolated plain ENTER_AREA pattern carries authored Mario entry independently of the saved P88 Parent");

		if (!authored)
		{
			return;
		}

		room->m_pKoukuPublishedProductGeneration = std::move(generation);
		room->m_WorldEntities.push_back(boss);
		SERVER_PLAYER player{};
		player.iPlayerId = 940u;
		player.iNetEntityId = 941u;
		player.iSessionId = 942u;
		player.iCurrentHp = player.iMaximumHp = 100000u;
		player.isCombatReady = true;
		player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
		player.fPositionX = boss.fPositionX + 25.f;
		player.fPositionY = boss.fPositionY;
		player.fPositionZ = boss.fPositionZ;
		room->m_Players.emplace(player.iPlayerId, player);

		if (scenario == PARENT_ENTRY::LIVE_COUNTER)
		{
			room->m_KoukuMario.Set_NextEntryStage(3u);
		}

		C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request{};
		request.iRequestSequence = 1u;
		request.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
		request.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
		request.Scope.strGateId = "GATE3";
		request.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
		request.Scope.strBossPlacementId = "boss.koukusaydon.g3.saydon";
		request.Scope.strBossArchetypeId = "BOSS_KOUKUSAYDON_G3_SAYDON";
		request.Scope.ExpectedGameplayRevision = room->m_GameplayCatalog.Get_ActiveRevision();
		request.Scope.iExpectedSourceRevision =
			CKoukuSaydonBrain::Resolve_ProductSourceRevision(room->m_GameplayCatalog.Active());
		request.strPatternId = parentId;

		if (scenario == PARENT_ENTRY::REQUEST_STAGE)
		{
			request.iMarioTestStartStage = 2u;
			request.iMarioTestSeed = 7u;
		}

		S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result{};
		const bool queued = KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED ==
							room->Evaluate_KoukuSaydonPatternTest(player.iSessionId, request, result);

		if (!queued)
		{
			std::cerr << "Parent Mario admission: " << result.strReason << '\n';
		}

		tests.Require(
			queued,
			"Admit a chain-free Gate 3 Parent as a Mario entry pattern, including the request's test stage");

		if (!queued)
		{
			return;
		}

		const uint32_t enterMs = scenario == PARENT_ENTRY::AFTER_WINDOW ? windowEndMs + 1000u : windowStartMs + 500u;
		bool bounded = true, spliced = false, moved = false, stageOk = false, wire = false, anchorCleared = false,
			 pendingClear = false, secondReached = false;
		bool singleCompletionQueued = false;
		uint32_t memberStart = 0u, entryTick = 0u, completionTick = 0u;

		for (uint32_t tick = 1u; tick < 6000u; ++tick)
		{
			room->m_iServerTick = tick;
			room->Prepare_KoukuTestTick(tick);
			auto* live =
				room->Find_KoukuSaydonArenaBoss(request.Scope.strBossPlacementId, request.Scope.strBossArchetypeId);

			if (room->m_KoukuSaydonPatternTest.Members.empty())
			{
				bounded = false;
				break;
			}

			if (!live || !room->Update_KoukuSaydonBoss(*live, tick))
			{
				bounded = false;
				break;
			}

			if (room->m_KoukuSaydonPatternTest.Members.empty())
			{
				bounded = false;
				break;
			}

			if (scenario == PARENT_ENTRY::LAST_TICK_SINGLE && room->m_KoukuSaydonPatternTest.Members.front().bCompleted)
			{
				singleCompletionQueued = room->m_KoukuSaydonPatternTest.Members.size() == 1u &&
										 room->m_KoukuMario.Get_PendingEntries().size() == 1u &&
										 room->m_KoukuSaydonPatternTest.Members.front().MarioEntryAnchor.has_value();
				completionTick = tick;
			}

			room->Commit_KoukuMarioEntries();

			if (room->m_KoukuSaydonPatternTest.ePhase == CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
			{
				if (scenario == PARENT_ENTRY::LAST_TICK_SINGLE && singleCompletionQueued)
				{
					entryTick = room->m_Players.at(player.iPlayerId).iMarioStage ? tick : 0u;
					secondReached = true;
					anchorCleared = true;
					pendingClear = room->m_KoukuMario.Get_PendingEntries().empty();
				}
				else
				{
					bounded = false;
				}

				break;
			}

			auto& member = room->m_KoukuSaydonPatternTest.Members.front();

			if (!spliced && member.MarioEntryAnchor &&
				member.ePhase == CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::ACTIVE)
			{
				// The single-member regression deliberately ends the whole run on the entry tick.
				if (scenario != PARENT_ENTRY::LAST_TICK_SINGLE)
				{
					member.PatternIds.push_back("KOUKUSAYDON_G1_PATTERN_38");
					member.TransitionTicks.resize(member.PatternIds.size() - 1u, 1u);
				}

				spliced = true;
				memberStart = member.iMarioEntryStartTick;
				stageOk = member.iMarioEntryStage ==
							  (scenario == PARENT_ENTRY::MULTI_WINDOW ? authoredStage : expectedStage) &&
						  member.strMarioEntryPatternId == parentId && !member.bMarioEntryConsumed;
				S2C_KOUKUSAYDON_BUNDLE_STATE state{}, decoded{};
				CPacketWriter writer;
				wire = room->Build_KoukuBundleState(state) && Write_Message(writer, state);

				if (wire)
				{
					CPacketReader reader(writer.Get_Buffer());
					wire = Read_Message(reader, decoded) && !decoded.Members.empty() &&
						   decoded.Members.front().strMarioEntryPatternId.empty() &&
						   decoded.Members.front().iMarioEntryHoldMs == 0u;
				}
			}

			if (spliced && !moved && tick - memberStart >= CKoukuSaydonLogicRuntime::Ticks_FromMs(enterMs))
			{
				auto& entrant = room->m_Players.at(player.iPlayerId);
				entrant.fPositionX = region.fCenterX;
				entrant.fPositionY = region.fCenterY;
				entrant.fPositionZ = region.fCenterZ;

				// The stagger threshold is crossed on the same next tick that judges the entrant inside the region.
				if (finalTick)
				{
					live->iKoukuItemStaggerCredit = live->iKoukuItemStaggerMaximum;
				}

				moved = true;
			}

			if (member.bMarioEntryConsumed && !entryTick)
			{
				entryTick = tick;
			}

			if (member.iPatternIndex == 1u)
			{
				secondReached = true;
				completionTick = tick;
				anchorCleared = !member.MarioEntryAnchor.has_value();
				pendingClear = room->m_KoukuMario.Get_PendingEntries().empty();
				room->Clear_KoukuSaydonPatternTest(false, "Parent Mario entry contract end");
				break;
			}
		}

		const auto& entrant = room->m_Players.at(player.iPlayerId);

		if (!(bounded && spliced && stageOk && wire && secondReached && anchorCleared && pendingClear) ||
			(scenario != PARENT_ENTRY::AFTER_WINDOW && !entryTick))
		{
			std::cout << "[ParentMario] scenario=" << static_cast<unsigned>(scenario) << " tick=" << room->m_iServerTick
					  << " start=" << memberStart << " entry=" << entryTick << " completion=" << completionTick
					  << " bounded=" << bounded << " spliced=" << spliced << " stageOk=" << stageOk << " wire=" << wire
					  << " moved=" << moved << " second=" << secondReached << " anchorCleared=" << anchorCleared
					  << " pendingClear=" << pendingClear << " hp=" << entrant.iCurrentHp
					  << " ready=" << entrant.isCombatReady << " form=" << static_cast<unsigned>(entrant.eMadnessForm)
					  << " action=" << static_cast<unsigned>(entrant.eAction) << " xyz=" << entrant.fPositionX << ','
					  << entrant.fPositionY << ',' << entrant.fPositionZ << " status=" << room->Get_Status() << '\n';
		}

		tests.Require(
			bounded && spliced && stageOk && wire && secondReached && anchorCleared && pendingClear,
			"A chain-free entry Parent pins its own anchor without a Client hold and drops the portal when the pattern completes");

		if (scenario == PARENT_ENTRY::AFTER_WINDOW)
		{
			tests.Require(
				moved && !entryTick && entrant.iMarioStage == 0u && room->m_KoukuMario.Get_NextEntryStage() == 1u,
				"A chain-free Mario entry closes when its ENTER_AREA window ends");
		}
		else if (finalTick)
		{
			tests.Require(
				moved && entryTick && entryTick == completionTick &&
					(scenario != PARENT_ENTRY::LAST_TICK_SINGLE || singleCompletionQueued) &&
					entrant.iMarioStage == expectedStage &&
					room->m_KoukuMario.Get_NextEntryStage() == static_cast<uint8_t>(expectedStage + 1u),
				"An entry queued on the pattern's final tick still commits before the portal closes");
		}
		else
		{
			// 저작 단계·진행 카운터·시험 명령의 단계로 각각 진입시킨다.
			// 셋 모두 올바른 마리오 단계에 도착하면서 진행 횟수는 한 번만 증가해야 한다.
			tests.Require(
				moved && entryTick &&
					entryTick - memberStart >= CKoukuSaydonLogicRuntime::Ticks_FromMs(windowStartMs) &&
					entrant.iMarioStage == expectedStage &&
					room->m_KoukuMario.Get_NextEntryStage() == static_cast<uint8_t>(expectedStage + 1u),
				"Authored stage, live counter and request test stage each enter the expected Mario stage and advance the counter once");
		}
	}

	static void Entry_Followup(auto& tests, const ENTRY_FOLLOWUP_CASE scenario, const bool hasNext)
	{
		const string entryId = "KOUKUSAYDON_CONTRACT_ENTRY_FOLLOWUP";
		const string successId = "KOUKUSAYDON_G1_PATTERN_33";
		const string nextId = "KOUKUSAYDON_G1_PATTERN_38";
		const bool lastTick = scenario == ENTRY_FOLLOWUP_CASE::LAST_TICK_REJECT ||
							  scenario == ENTRY_FOLLOWUP_CASE::LAST_TICK_SUCCESS ||
							  scenario == ENTRY_FOLLOWUP_CASE::LAST_TICK_DESTINATION_REJECT;
		const bool successful = scenario == ENTRY_FOLLOWUP_CASE::LAST_TICK_SUCCESS ||
								scenario == ENTRY_FOLLOWUP_CASE::PARTY_SUCCESS ||
								scenario == ENTRY_FOLLOWUP_CASE::SOLO_WAIT;
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		const auto* placement = room->Find_Placement("boss.koukusaydon.g3.saydon");
		SERVER_WORLD_ENTITY boss{};

		if (!room->Is_Ready() || !placement || !room->Build_WorldEntity(*placement, room->m_iNextNetEntityId++, boss))
		{
			tests.Require(false, "Load the actual Gate 3 room for entry-success followup regression");
			return;
		}

		auto generation = std::make_shared<CGameplayCatalog>(room->m_GameplayCatalog.Active());
		auto* definitions =
			const_cast<vector<BOSS_PATTERN_DEFINITION>*>(generation->Find_BossPatterns("ENCOUNTER_KOUKUSAYDON_G1"));

		if (!definitions)
		{
			tests.Require(false, "Resolve the entry followup fixture catalog");
			return;
		}

		auto source = definitions->begin();

		for (; source != definitions->end(); ++source)
		{
			const auto& pattern = *source;

			if (pattern.strPatternId == "KOUKUSAYDON_G1_PATTERN_88")
			{
				break;
			}
		}

		if (source == definitions->end() || source->Stages.empty())
		{
			tests.Require(false, "Resolve a published Mario entry stage for the isolated fixture");
			return;
		}

		auto sourceEntry = source->LogicWindows.begin();

		for (; sourceEntry != source->LogicWindows.end(); ++sourceEntry)
		{
			const auto& window = *sourceEntry;

			if (window.eKind == BOSS_PATTERN_LOGIC_KIND::ENTER_AREA && !window.CardRegions.empty())
			{
				break;
			}
		}

		if (sourceEntry == source->LogicWindows.end())
		{
			tests.Require(false, "Resolve a published Mario entry Collider for the isolated fixture");
			return;
		}

		auto plain = *source;
		auto portal = *sourceEntry;
		plain.strPatternId = entryId;
		plain.strActionId = "contract.entry.success.followup";
		plain.ParentChildren.clear();
		plain.strParentLoopStartOccurrenceId.clear();
		plain.WorldSequences.clear();
		plain.MechanicTriggers.clear();
		plain.SceneProfiles.clear();
		plain.BossMotion.reset();
		plain.bResetBossToSpawn = false;
		plain.ResetBossYawDegrees.reset();
		plain.Stages.resize(1u);
		plain.iExpectedStageCount = 1u;
		plain.Stages.front().iDurationMs = 1200u;
		plain.Stages.front().Motion = {};
		plain.Stages.front().Actions.clear();
		plain.Stages.front().Branches.clear();
		plain.iTimelineDurationMs = 1200u;
		portal.strWindowId = entryId + ".logic.1";
		portal.iStartMs = 0u;
		portal.iDurationMs = 1200u;
		portal.OnFail.clear();
		portal.OnTimeout.clear();
		BOSS_PATTERN_LOGIC_RESULT entry{};
		entry.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER;
		entry.iMarioEntryStage = 1u;
		entry.strPatternId = successId;
		portal.OnSuccess = {entry};

		auto region = portal.CardRegions.front();
		region.eAnchor = BOSS_LOGIC_REGION_ANCHOR::WORLD;
		region.fCenterX = boss.fPositionX + 25.f;
		region.fCenterY = boss.fPositionY;
		region.fCenterZ = boss.fPositionZ;
		portal.CardRegions = {region};

		if (scenario == ENTRY_FOLLOWUP_CASE::AUTHORED_TIMEOUT)
		{
			BOSS_PATTERN_LOGIC_RESULT timeout{};
			timeout.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE;
			timeout.iDamageAmount = 17u;
			portal.OnTimeout = {timeout};
		}

		plain.LogicWindows = {portal};

		if (lastTick)
		{
			BOSS_PATTERN_LOGIC_WINDOW stagger{};
			stagger.strWindowId = entryId + ".stagger";
			stagger.eKind = BOSS_PATTERN_LOGIC_KIND::STAGGER_WINDOW;
			stagger.iDurationMs = 1200u;
			stagger.iThreshold = 1000u;
			stagger.bEndsPatternOnSuccess = true;
			plain.LogicWindows.push_back(stagger);
		}

		definitions->push_back(std::move(plain));
		room->m_pKoukuPublishedProductGeneration = std::move(generation);
		room->m_WorldEntities.push_back(boss);
		SERVER_PLAYER player{};
		player.iPlayerId = 950u;
		player.iNetEntityId = 951u;
		player.iSessionId = 952u;
		player.iCurrentHp = player.iMaximumHp = 100000u;
		player.isCombatReady = true;
		player.eMadnessForm =
			scenario == ENTRY_FOLLOWUP_CASE::NORMAL_INSIDE ? PLAYER_MADNESS_FORM::NORMAL : PLAYER_MADNESS_FORM::CLOWN;
		player.fPositionX = region.fCenterX + 30.f;
		player.fPositionY = region.fCenterY;
		player.fPositionZ = region.fCenterZ;
		room->m_Players.emplace(player.iPlayerId, player);

		if (successful && scenario != ENTRY_FOLLOWUP_CASE::SOLO_WAIT)
		{
			auto partner = player;
			partner.iPlayerId = 953u;
			partner.iNetEntityId = 954u;
			partner.iSessionId = 955u;
			partner.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
			room->m_Players.emplace(partner.iPlayerId, partner);
		}

		if (scenario == ENTRY_FOLLOWUP_CASE::DESTINATION_REJECT ||
			scenario == ENTRY_FOLLOWUP_CASE::LAST_TICK_DESTINATION_REJECT)
		{
			auto* intro = const_cast<WORLD_BOOTSTRAP_PLACEMENT*>(room->Find_Placement("Mario1_Intro"));

			if (!intro)
			{
				tests.Require(false, "Resolve the actual Mario1 destination for failed entry commit");
				return;
			}

			intro->isEnabled = false;
		}

		C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request{};
		request.iRequestSequence = 1u;
		request.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
		request.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
		request.Scope.strGateId = "GATE3";
		request.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
		request.Scope.strBossPlacementId = "boss.koukusaydon.g3.saydon";
		request.Scope.strBossArchetypeId = "BOSS_KOUKUSAYDON_G3_SAYDON";
		request.Scope.ExpectedGameplayRevision = room->m_GameplayCatalog.Get_ActiveRevision();
		request.Scope.iExpectedSourceRevision =
			CKoukuSaydonBrain::Resolve_ProductSourceRevision(room->m_GameplayCatalog.Active());
		request.strPatternId = entryId;
		S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result{};

		if (room->Evaluate_KoukuSaydonPatternTest(player.iSessionId, request, result) !=
			KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED)
		{
			std::cerr << "Entry followup admission: " << result.strReason << '\n';
			tests.Require(false, "Admit a plain MARIO_ENTER stage1 with a P33 success followup");
			return;
		}

		bool spliced = false, moved = false, sawPending = false, consumed = false, settled = false;
		bool sawSuccess = false, sawNext = false, keptWait = false, soloHeld = false, completed = false;
		uint32_t startTick = 0u, completionTick = 0u, soloWaitTicks = 0u, settledTick = 0u;

		for (uint32_t tick = 1u; tick < 180u; ++tick)
		{
			room->m_iServerTick = tick;
			room->Prepare_KoukuTestTick(tick);
			auto& run = room->m_KoukuSaydonPatternTest;

			if (run.ePhase == CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
			{
				completed = true;
				settled = true;
				settledTick = tick;
				break;
			}

			if (run.Members.empty())
			{
				break;
			}

			auto& member = run.Members.front();

			if (member.PatternIds[member.iPatternIndex] != entryId)
			{
				sawSuccess = member.PatternIds[member.iPatternIndex] == successId &&
							 member.bCompletionChainSuccessQueued &&
							 std::count(member.PatternIds.begin(), member.PatternIds.end(), successId) == 1;
				sawNext = member.PatternIds[member.iPatternIndex] == nextId && !member.bCompletionChainSuccessQueued &&
						  std::count(member.PatternIds.begin(), member.PatternIds.end(), successId) == 0;
				keptWait = sawNext && completionTick &&
						   member.iNextStartTick == CKoukuSaydonLogicRuntime::Add_Ticks(completionTick, 9u);
				settled = true;
				settledTick = tick;
				break;
			}

			auto* live =
				room->Find_KoukuSaydonArenaBoss(request.Scope.strBossPlacementId, request.Scope.strBossArchetypeId);

			if (!live)
			{
				break;
			}

			if (!spliced && member.ePhase == CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::ACTIVE)
			{
				spliced = true;
				startTick = member.iMarioEntryStartTick;

				if (hasNext)
				{
					member.PatternIds.push_back(nextId);
					member.TransitionTicks.resize(member.PatternIds.size() - 1u, 9u);
				}
			}

			if (spliced && !moved && tick - startTick >= 6u && scenario != ENTRY_FOLLOWUP_CASE::NO_CONTACT &&
				scenario != ENTRY_FOLLOWUP_CASE::AUTHORED_TIMEOUT)
			{
				auto& entrant = room->m_Players.at(player.iPlayerId);
				entrant.fPositionX = region.fCenterX;
				entrant.fPositionY = region.fCenterY;
				entrant.fPositionZ = region.fCenterZ;

				if (lastTick)
				{
					live->iKoukuItemStaggerCredit = live->iKoukuItemStaggerMaximum;
				}

				moved = true;
			}

			if (!room->Update_KoukuSaydonBoss(*live, tick))
			{
				break;
			}

			if (!completionTick && live->strPatternId.empty())
			{
				completionTick = tick;
			}

			if (!room->m_KoukuMario.Get_PendingEntries().empty())
			{
				sawPending = true;

				if (scenario == ENTRY_FOLLOWUP_CASE::LAST_TICK_REJECT)
				{
					// contact와 room commit 사이의 자격 변경도 성공으로 소비하면 안 된다.
					room->m_Players.at(player.iPlayerId).eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
				}
			}

			room->Commit_KoukuMarioEntries();
			consumed = consumed || room->m_Players.at(player.iPlayerId).iMarioStage == 1u;
			// 입장 commit이 stage 객체를 추가하면 world vector가 옮겨질 수 있으므로 boss를 다시 빌린다.
			live = room->Find_KoukuSaydonArenaBoss(request.Scope.strBossPlacementId, request.Scope.strBossArchetypeId);

			if (scenario == ENTRY_FOLLOWUP_CASE::SOLO_WAIT && consumed && member.bCompletionChainAwaitingReturn &&
				live && live->strPatternId.empty())
			{
				soloHeld = !member.bCompletionChainSuccessQueued && member.bMarioSoloReturnRequired &&
						   !member.bMarioReturnCompleted;

				if (++soloWaitTicks >= 5u)
				{
					settled = true;
					break;
				}
			}
		}

		const auto& entrant = room->m_Players.at(player.iPlayerId);
		const bool successPath =
			scenario == ENTRY_FOLLOWUP_CASE::SOLO_WAIT ? soloHeld && !sawSuccess && !sawNext : sawSuccess;
		const bool failurePath = !sawSuccess && (hasNext ? sawNext && keptWait : completed);
		const bool timing = !lastTick || (sawPending && completionTick == startTick + 6u &&
										  (successful || settledTick == completionTick + 1u));

		// FIXED_DAMAGE는 방어만 우회하며 공용 월드 피격의 정수 ±10% 변동을 유지한다.
		// raw17은16~18HP가 된다. 표본 serial·event 개수·HP 합계를 함께 검사해 누락과 중복을 구별한다.
		uint32_t timeoutEvents = 0u;
		uint64_t timeoutDamage = 0u;

		for (const auto& event : room->m_TickDamageEvents)
		{
			if (event.iTargetNetEntityId == player.iNetEntityId && !event.isOutgoing)
			{
				++timeoutEvents;
				timeoutDamage += event.iAmount;
			}
		}

		const bool timeoutPreserved =
			scenario != ENTRY_FOLLOWUP_CASE::AUTHORED_TIMEOUT ||
			(entrant.iIncomingDamageSampleSerial == 1u && timeoutEvents == 1u && timeoutDamage >= 16u &&
			 timeoutDamage <= 18u && entrant.iCurrentHp + timeoutDamage == 100000u);
		const bool passed = settled && spliced && timing && timeoutPreserved && consumed == successful &&
							room->m_KoukuMario.Get_PendingEntries().empty() &&
							room->m_KoukuMario.Get_NextEntryStage() == (successful ? 2u : 1u) &&
							(successful ? successPath : failurePath);

		std::cout << "[EntrySuccessFollowup] case=" << static_cast<unsigned>(scenario) << " next=" << hasNext
				  << " passed=" << passed << " consumed=" << consumed << " success=" << sawSuccess
				  << " schedule=" << sawNext << " completion=" << completionTick << " hp=" << entrant.iCurrentHp
				  << '\n';
		// 진입을 승인한 경우와 거절한 경우에 후속 패턴 예약을 비교한다.
		// 거절된 요청이 타임아웃이나 마지막 틱의 예약까지 소비하면 실행 순서가 달라진다.
		tests.Require(
			passed,
			"Plain Mario entry followup requires an actual commit; rejection preserves timeout, schedule and solo/last-tick boundaries");
	}

	static auto Load2(auto& bytes, auto& fixture, const string& extra, uint8_t& outStage)
	{
		string copy = bytes + extra;
		const auto headerEnd = copy.find('\n');
		const auto headerCount = copy.rfind('\t', headerEnd);
		copy.replace(
			headerCount + 1u,
			headerEnd - headerCount - 1u,
			std::to_string(std::count(copy.begin(), copy.end(), '\n') - 1u));

		const std::filesystem::path directory =
			std::filesystem::temp_directory_path() /
			(L"LostArkMarioStageContract-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
			 std::to_wstring(++fixture));
		error_code error;
		std::filesystem::create_directories(directory, error);

		const std::filesystem::path path = directory / L"Gameplay.bootstrap";
		{
			ofstream output(path, std::ios::binary | std::ios::trunc);
			output.write(copy.data(), static_cast<std::streamsize>(copy.size()));
		}
		GameplayDataRevision revision;
		string status;
		CGameplayCatalog generation;
		const bool loaded = !error && CGameData_Manager::Hash_GameplayFileForAdmission(path, revision, status) &&
							generation.Load_FromBootstrap(std::filesystem::canonical(path), revision, revision);

		outStage = 255u;

		const auto* pattern =
			loaded ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(generation, "KOUKUSAYDON_G1_PATTERN_88", status)
				   : nullptr;
		const auto* entry = pattern ? CKoukuSaydonLogicRuntime::Find_MarioEntryResult(*pattern) : nullptr;

		if (entry)
		{
			outStage = entry->iMarioEntryStage;
		}

		if (!loaded)
		{
			std::cout << "[STATUS] Mario stage fixture " << fixture << ": " << generation.Get_Status() << '\n';
		}

		std::filesystem::remove_all(directory, error);

		return loaded;
	}

	static bool Has_WorldEntities(const auto& gateEstherId, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& entity = *it;

			if (entity.iNetEntityId == gateEstherId && entity.isEstherSummon)
			{
				return false;
			}
		}

		return true;
	}

	static auto Esther_Removed(auto& arenaRoom, auto& gateEstherId)
	{

		return CKoukuProductChecks::Has_WorldEntities(
			gateEstherId,
			arenaRoom->m_WorldEntities.begin(),
			arenaRoom->m_WorldEntities.end());
	}

	static bool Has_Lifecycle2(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& entry = *it;

			if (KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ABORTED == entry.Message.eState)
			{
				return false;
			}
		}

		return true;
	}

	static bool Has_Lifecycle(const auto& secondKoukuId, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& entry = *it;

			if (secondKoukuId == entry.Message.iBossNetEntityId &&
				KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED == entry.Message.eState)
			{
				return true;
			}
		}

		return false;
	}

	static bool Is_HasLifecycle3Match(const auto& secondKoukuId, const auto& sequenceBeforeDespawn, const auto& entry)
	{
		return secondKoukuId == entry.Message.iBossNetEntityId &&
			   // Run termination identifies its owner occurrence; it has no member stage.
			   sequenceBeforeDespawn == entry.Message.iPatternSequence && 0u == entry.Message.iStageIndex &&
			   entry.Message.strMemberId.empty() && 2u == entry.Message.iRequestSequence &&
			   KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ABORTED == entry.Message.eState;
	}

	static bool Has_Lifecycle3(const auto& secondKoukuId, const auto& sequenceBeforeDespawn, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& entry = *it;

			if (Is_HasLifecycle3Match(secondKoukuId, sequenceBeforeDespawn, entry))
			{
				return true;
			}
		}

		return false;
	}

	static SERVER_WORLD_ENTITY* Raise_GateSaydon(CGameRoom& target)
	{
		const WORLD_BOOTSTRAP_PLACEMENT* placement = target.Find_Placement("boss.koukusaydon.g1.saydon");
		SERVER_WORLD_ENTITY raised{};

		if (nullptr == placement || !target.Build_WorldEntity(*placement, target.m_iNextNetEntityId, raised))
		{
			return nullptr;
		}

		++target.m_iNextNetEntityId;
		target.m_WorldEntities.push_back(raised);

		return target.Find_KoukuSaydonArenaBoss("boss.koukusaydon.g1.saydon", "BOSS_KOUKUSAYDON_G1_SAYDON");
	}

	static bool Has_Cues(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& cue = *it;

			if (cue.bStarted)
			{
				return true;
			}
		}

		return false;
	}

	static SERVER_WORLD_ENTITY* Find_Owner(auto& gazeRoom)
	{
		return gazeRoom->Find_KoukuSaydonArenaBoss("boss.koukusaydon.g1.saydon", "BOSS_KOUKUSAYDON_G1_SAYDON");
	}

	static auto Looks_AtCenter(const auto& centerX, const auto& centerZ, const SERVER_WORLD_ENTITY& entity)
	{
		const float x = centerX - entity.fPositionX;
		const float z = centerZ - entity.fPositionZ;
		const float distance = std::sqrt(x * x + z * z);
		const float yaw = (entity.fYawDegrees + 90.f) * 0.017453292519943295f;

		return distance > 0.f && (std::sin(yaw) * x + std::cos(yaw) * z) / distance > 0.9999f;
	}

	static void Exercise_ProductionGaze(auto& tests, auto& patterns, const bool exhaustCloneIds)
	{
		auto gazeRoom = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		SERVER_WORLD_ENTITY* raised = CKoukuProductChecks::Raise_GateSaydon(*gazeRoom);
		const bool ready = gazeRoom->Is_Ready() && nullptr != raised;

		if (!ready)
		{
			tests.Require(false, "Build the production Saydon gaze room and owner");
			return;
		}

		const NET_ENTITY_ID ownerId = raised->iNetEntityId;
		const float centerX = raised->fSpawnPositionX;
		const float centerZ = raised->fSpawnPositionZ;
		const float beforeY = raised->fPositionY;
		const float beforeYaw = raised->fYawDegrees;
		const size_t beforeCount = gazeRoom->m_WorldEntities.size();

		if (exhaustCloneIds)
		{
			gazeRoom->m_iNextNetEntityId = (numeric_limits<NET_ENTITY_ID>::max)() - 1u;
		}

		const NET_ENTITY_ID beforeNextId = gazeRoom->m_iNextNetEntityId;
		C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request{};
		request.iRequestSequence = 1u;
		request.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
		request.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
		request.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
		request.Scope.strBossPlacementId = "boss.koukusaydon.g1.saydon";
		request.Scope.strBossArchetypeId = "BOSS_KOUKUSAYDON_G1_SAYDON";
		request.Scope.ExpectedGameplayRevision = gazeRoom->m_GameplayCatalog.Get_ActiveRevision();
		request.Scope.iExpectedSourceRevision =
			CKoukuSaydonBrain::Resolve_ProductSourceRevision(gazeRoom->m_GameplayCatalog.Active());
		request.strPatternId = "KOUKUSAYDON_G1_PATTERN_2";
		S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result{};
		const bool queued = KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED ==
							gazeRoom->Evaluate_KoukuSaydonPatternTest(8199u, request, result);
		bool triggerFired = false;

		for (uint32_t tick = 0u; queued && !triggerFired && tick < 120u; ++tick)
		{
			gazeRoom->Update_WorldEntities(1.f / 30.f);
			++gazeRoom->m_iServerTick;

			const auto& cues = gazeRoom->m_KoukuSaydonPatternTest.Members.front().LogicLedger.MechanicTriggers;

			triggerFired = CKoukuProductChecks::Has_Cues(cues.begin(), cues.end());
		}

		SERVER_WORLD_ENTITY* owner = CKoukuProductChecks::Find_Owner(gazeRoom);

		if (exhaustCloneIds)
		{
			/* Two valid children stage before the third would get the zero
					ID. No actor or ID counter may commit from that partial set. */
			tests.Require(
				queued && triggerFired && nullptr != owner && gazeRoom->m_WorldEntities.size() == beforeCount &&
					gazeRoom->m_iNextNetEntityId == beforeNextId && owner->fPositionX == centerX &&
					owner->fPositionY == beforeY && owner->fPositionZ == centerZ && owner->fYawDegrees == beforeYaw &&
					gazeRoom->m_PendingKoukuMechanicTriggers.empty() &&
					gazeRoom->Get_Status().find("clone admission failed") != string::npos,
				"Preserve the production gaze owner and IDs when the third staged clone cannot be admitted");
			return;
		}

		bool admitted = queued && triggerFired && nullptr != owner &&
						gazeRoom->m_WorldEntities.size() == beforeCount + 3u &&
						gazeRoom->m_iNextNetEntityId == beforeNextId + 3u;

		if (!admitted)
		{
			std::cerr << "Production gaze admission: " << gazeRoom->Get_Status() << '\n';
			tests.Require(false, "Commit three production gaze clones at the teleport trigger tick");
			return;
		}

		const float dx = owner->fPositionX - centerX;
		const float dz = owner->fPositionZ - centerZ;
		const float radius = std::sqrt(dx * dx + dz * dz);

		auto gazeDefinition = patterns->begin();

		for (; gazeDefinition != patterns->end(); ++gazeDefinition)
		{
			const auto& pattern = *gazeDefinition;

			if (pattern.strPatternId == "KOUKUSAYDON_G1_PATTERN_2")
			{
				break;
			}
		}

		const BOSS_PATTERN_MECHANIC_TRIGGER* expectedTeleport = nullptr;

		if (gazeDefinition != patterns->end())
		{
			for (const auto& trigger : gazeDefinition->MechanicTriggers)
			{
				if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::REAL_GAZE_TELEPORT)
				{
					expectedTeleport = &trigger;
				}
			}
		}

		vector<uint8_t> ownerPayload;
		S2C_WORLD_ENTITY_SPAWNED ownerMessage{};
		const bool ownerWritten = gazeRoom->Build_WorldEntitySpawnedPayload(*owner, ownerPayload);
		CPacketReader ownerReader{ownerPayload};
		admitted = admitted && ownerWritten && Read_Message(ownerReader, ownerMessage) && expectedTeleport &&
				   std::abs(owner->fPositionX - expectedTeleport->fTeleportX) < 0.001f &&
				   std::abs(owner->fPositionY - expectedTeleport->fTeleportY) < 0.001f &&
				   std::abs(owner->fPositionZ - expectedTeleport->fTeleportZ) < 0.001f &&
				   gazeRoom->m_ServerNavigation.Is_PointWalkableExact(owner->fPositionX, owner->fPositionZ) &&
				   CKoukuProductChecks::Looks_AtCenter(centerX, centerZ, *owner);
		size_t cloneCount = 0u;

		for (const auto& clone : gazeRoom->m_WorldEntities)
		{
			if (!clone.bKoukuGazeClone)
			{
				continue;
			}

			++cloneCount;
			vector<uint8_t> payload;
			S2C_WORLD_ENTITY_SPAWNED message{};
			const bool written = gazeRoom->Build_WorldEntitySpawnedPayload(clone, payload);
			CPacketReader reader{payload};
			const float cloneX = clone.fPositionX - centerX;
			const float cloneZ = clone.fPositionZ - centerZ;
			admitted =
				admitted && written && Read_Message(reader, message) &&
				Is_Valid_WorldEntitySpawnOwner(message, &ownerMessage) && clone.iOwnerBossNetEntityId == ownerId &&
				clone.iKoukuCloneOwnerSequence == owner->iPatternSequence &&
				clone.strPatternId == "KOUKUSAYDON_G1_PATTERN_5" && clone.iActionStartTick == gazeRoom->m_iServerTick &&
				clone.iPatternStartTick == gazeRoom->m_iServerTick &&
				clone.PinnedDefinitionRevision == owner->PinnedDefinitionRevision &&
				gazeRoom->m_ServerNavigation.Is_PointWalkableExact(clone.fPositionX, clone.fPositionZ) &&
				std::abs(std::sqrt(cloneX * cloneX + cloneZ * cloneZ) - radius) < 0.002f &&
				std::abs(clone.fPositionY - owner->fPositionY) < 0.001f &&
				CKoukuProductChecks::Looks_AtCenter(centerX, centerZ, clone);
		}

		tests.Require(
			admitted && 3u == cloneCount,
			"Commit production Pattern 2 into three Pattern 5 clones on the real navgrid with inward yaw and valid spawn owners");
		gazeRoom->Update_WorldEntities(1.f / 30.f);
		++gazeRoom->m_iServerTick;
		tests.Require(
			gazeRoom->m_WorldEntities.size() == beforeCount + 3u && gazeRoom->m_iNextNetEntityId == beforeNextId + 3u,
			"Keep the production gaze trigger one-shot across the next room tick");
		owner = CKoukuProductChecks::Find_Owner(gazeRoom);

		if (nullptr != owner)
		{
			gazeRoom->m_KoukuSaydonBrain.Complete_Pattern(*owner, gazeRoom->m_iServerTick);
		}

		gazeRoom->Update_WorldEntities(1.f / 30.f);
		++gazeRoom->m_iServerTick;

		// 시선 패턴 소유자의 종료 지점을 지난다.
		// 그 실행에서 만든 세 분신이 모두 정리돼야 다음 패턴에 이전 배치가 남지 않는다.
		tests.Require(
			nullptr != CKoukuProductChecks::Find_Owner(gazeRoom) &&
				0u == CKoukuProductChecks::Find_Owner(gazeRoom)->iPatternStartTick &&
				gazeRoom->m_WorldEntities.size() == beforeCount &&
				(std::ranges::find(gazeRoom->m_WorldEntities, true, &SERVER_WORLD_ENTITY::bKoukuGazeClone) ==
				 gazeRoom->m_WorldEntities.end()),
			"Remove all three production gaze clones on the owning pattern termination edge");
	}

	static auto Hash_Rows(auto& path, auto& error, auto& status, const string& bytes, GameplayDataRevision& hash)
	{
		{
			ofstream output(path, std::ios::binary | std::ios::trunc);
			output.write(bytes.data(), bytes.size());
		}
		return !error && CGameData_Manager::Hash_GameplayFileForAdmission(path, hash, status);
	}

	static void Validate_Madness(
		auto& rows,
		auto& madnessStart,
		auto& madnessEnd,
		auto& pathContext,
		auto& errorContext,
		auto& statusContext,
		auto& catalog,
		auto& tests,
		const string& fields,
		const bool expected)
	{
		auto candidateRows = rows;
		candidateRows.replace(
			madnessStart,
			madnessEnd - madnessStart,
			"KOUKUMADNESS\tENCOUNTER_KOUKUSAYDON_G1\t100\t15000" + fields);
		GameplayDataRevision candidateHash;
		CGameplayCatalog candidate;
		const bool accepted =
			CKoukuProductChecks::Hash_Rows(pathContext, errorContext, statusContext, candidateRows, candidateHash) &&
			candidate.Load_DraftKoukuProduct(catalog, candidateRows, candidateHash);

		tests.Require(
			accepted == expected,
			"v37 Madness admits exactly its 4/12-column variants and rejects malformed tuning");

		if (accepted)
		{
			const auto* source = catalog.Find_KoukuMadnessPolicy("ENCOUNTER_KOUKUSAYDON_G1");
			const auto* active = candidate.Find_KoukuMadnessPolicy("ENCOUNTER_KOUKUSAYDON_G1");
			// 승인된 밸런스 배율을 둔 채 시퀀스만 임시 편집한다.
			// 시퀀스 초안에 들어 있는 기본값이 서버가 승인한 배율을 덮지 않아야 한다.
			tests.Require(
				source && active && active->iDamageGainPercent == source->iDamageGainPercent &&
					active->iBallMultiplierPercent == source->iBallMultiplierPercent &&
					active->iDollMultiplierPercent == source->iDollMultiplierPercent,
				"Sequence draft preserves admitted Balance Test multipliers instead of replacing them with draft defaults");
		}
	}

	static size_t Remove_WorldEntities(auto& placement, auto& entries)
	{
		const size_t oldSize = entries.size();

		for (auto it = entries.begin(); it != entries.end();)
		{
			const auto& entity = *it;

			if (entity.strPlacementId == placement->strPlacementId)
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

using CKoukuProductChecks = CServerGameplayContractRunner::CKoukuProductChecks;

// 검사 호출 · CServerGameplayContractRunner::Run_KoukuProductOnly, CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp)
void CServerGameplayContractRunner::Run_KoukuMarioEntryContact(TESTS& tests)
{
	for (const bool maze : {false, true})
	{
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		SERVER_PLAYER entrant{};
		entrant.iPlayerId = 99701u;
		entrant.iNetEntityId = 99702u;
		entrant.iCurrentHp = entrant.iMaximumHp = 1000u;
		entrant.isCombatReady = true;
		entrant.iShield = 100000u;
		entrant.iInvulnerableEndTick = 10000u;
		entrant.iMarioStage = maze ? 0u : 2u;
		entrant.eKoukuAreaHudMode = maze ? KOUKU_HUD_MODE::MAZE : KOUKU_HUD_MODE::MARIO;
		room->m_Players.emplace(entrant.iPlayerId, entrant);

		auto partner = entrant;
		partner.iPlayerId = 99703u;
		partner.iNetEntityId = 99704u;
		partner.iMarioStage = 0u;
		partner.eKoukuAreaHudMode = KOUKU_HUD_MODE::NONE;
		partner.isCombatReady = false;
		room->m_Players.emplace(partner.iPlayerId, partner);
		room->Update_KoukuPlayerModes(100u);
		tests.Require(
			room->m_Players.at(entrant.iPlayerId).iKoukuMinigameEndTick == 2800u &&
				!room->m_Players.at(partner.iPlayerId).iKoukuMinigameEndTick,
			"The Server starts one ninety-second minigame deadline only for its participant");
		room->Update_KoukuPlayerModes(2799u);
		tests.Require(
			room->m_Players.at(entrant.iPlayerId).iCurrentHp == 1000u,
			"The minigame participant remains alive one tick before the ninety-second deadline");
		room->Update_KoukuPlayerModes(2800u);
		tests.Require(
			!room->m_Players.at(entrant.iPlayerId).iCurrentHp &&
				!room->m_Players.at(entrant.iPlayerId).iKoukuMinigameEndTick &&
				(maze ? !room->m_Players.at(partner.iPlayerId).iCurrentHp
					  : room->m_Players.at(partner.iPlayerId).iCurrentHp == 1000u),
			"Mario timeout kills only its entrant; card maze timeout kills the party through shields and invulnerability");
		auto& escaped = room->m_Players.at(entrant.iPlayerId);
		escaped.iCurrentHp = 1000u;
		escaped.iMarioStage = 0u;
		escaped.eKoukuAreaHudMode = KOUKU_HUD_MODE::NONE;
		escaped.iKoukuMinigameEndTick = 2900u;
		room->Update_KoukuPlayerModes(2899u);
		tests.Require(
			!escaped.iKoukuMinigameEndTick && escaped.iCurrentHp == 1000u,
			"Leaving the minigame clears its deadline instead of carrying it into the next run");
	}

	for (const uint8_t source : {1u, 2u})
	{
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		const auto* policy = room->m_GameplayCatalog.Active().Find_KoukuMadnessPolicy("ENCOUNTER_KOUKUSAYDON_G1");
		tests.Require(
			policy && policy->iBallGainPercent == 10u && policy->iBallMultiplierPercent == 200u &&
				policy->iDollGainPercent == 10u && policy->iDollMultiplierPercent == 200u &&
				policy->iSpecialIntervalMs == 1000u,
			"The published ball and doll policy independently owns twenty percent madness per second");

		if (!policy)
		{
			continue;
		}

		SERVER_WORLD_ENTITY boss{};
		boss.iNetEntityId = 99601u;
		boss.iPatternSequence = 1u;
		boss.iCurrentHp = boss.iMaximumHp = 1000u;
		BOSS_PATTERN_DEFINITION pattern{};
		pattern.strPatternId = "contract.shield.madness";
		auto& world = pattern.WorldSequences.emplace_back();
		world.strOccurrenceId = "contract.special.world";
		world.bAuthoredMadness = true;
		world.strInstanceId = source == 1u ? "world.object.instance.kouku.mario_circus_ball.aura"
										   : "world.object.instance.kouku.odd_doll.att_battle_2_01";
		auto& window = pattern.LogicWindows.emplace_back();
		window.strWindowId = "contract.special.contact";
		window.strOwnerWorldOccurrenceId = world.strOccurrenceId;
		window.eKind = BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP;
		window.iDurationMs = 1000u;
		window.iRepeatIntervalMs = 100u;
		auto& region = window.CardRegions.emplace_back();
		region.strRegionId = "contract.special.region";
		region.bCircle = true;
		region.fRadiusM = 2.f;
		region.fHalfX = region.fHalfZ = 2.f;
		BOSS_PATTERN_LOGIC_RESULT hit{};
		hit.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE;
		hit.iDamageAmount = 10u;
		BOSS_PATTERN_LOGIC_RESULT madness{};
		madness.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::MADNESS_GAUGE_ADD_PERCENT;
		madness.iPercent = 99u;
		window.OnSuccess = {hit, madness};
		SERVER_PLAYER player{};
		player.iPlayerId = 99602u;
		player.iNetEntityId = 99603u;
		player.iCurrentHp = player.iMaximumHp = 1000u;
		player.iShield = 100000u;
		player.iMaximumMadness = 100u;
		player.isCombatReady = true;
		player.iMadnessDamageGainPercent = 99u;
		map<PLAYER_ID, SERVER_PLAYER> players{{player.iPlayerId, player}};
		KOUKUSAYDON_LOGIC_LEDGER ledger;
		KOUKUSAYDON_LOGIC_OUTPUT output;
		vector<DAMAGE_EVENT> damage;
		CKoukuSaydonLogicRuntime::Build(pattern, boss, 100u, ledger);
		tests.Require(
			ledger.Windows.front().iMadnessSource == source,
			"Authored special contact resolves its exact WORLD occurrence and ball/doll instance identity");

		for (uint32_t tick = 100u; tick < 130u; tick += 3u)
		{
			CKoukuSaydonLogicRuntime::Update(
				boss,
				pattern,
				ledger,
				players,
				room->m_GameplayCatalog.Active(),
				policy,
				tick,
				damage,
				output);
		}

		const auto& target = players.at(player.iPlayerId);
		tests.Require(
			target.iCurrentHp == 1000u && target.iShield < 100000u && target.iCurrentMadness == 20u &&
				target.iMadnessDamageGainPercent == 99u && damage.empty(),
			"Ten shield-absorbed 100-ms ball/doll hits add twenty percent madness without HP damage, combat text or double gain");
		enum class CONTACT_CASE
		{
			INVULNERABLE,
			HOLY_CHARM,
			ZERO_DAMAGE,
			OUTSIDE,
			TIME_STOP,
			DEAD,
			NOT_READY,
			CLOWN
		};

		for (const auto scenario :
			 {CONTACT_CASE::INVULNERABLE,
			  CONTACT_CASE::HOLY_CHARM,
			  CONTACT_CASE::ZERO_DAMAGE,
			  CONTACT_CASE::OUTSIDE,
			  CONTACT_CASE::TIME_STOP,
			  CONTACT_CASE::DEAD,
			  CONTACT_CASE::NOT_READY,
			  CONTACT_CASE::CLOWN})
		{
			auto& contactPlayer = players.at(player.iPlayerId);
			contactPlayer = player;
			window.OnSuccess.front().iDamageAmount = 10u;

			switch (scenario)
			{
			case CONTACT_CASE::INVULNERABLE:
				contactPlayer.iInvulnerableEndTick = 1000u;
				break;
			case CONTACT_CASE::HOLY_CHARM:
				contactPlayer.iHolyCharmProtectionEndTick = 1000u;
				break;
			case CONTACT_CASE::ZERO_DAMAGE:
				window.OnSuccess.front().iDamageAmount = 0u;
				break;
			case CONTACT_CASE::OUTSIDE:
				contactPlayer.fPositionX = 20.f;
				break;
			case CONTACT_CASE::TIME_STOP:
				contactPlayer.iTimeStopEndTick = 1000u;
				break;
			case CONTACT_CASE::DEAD:
				contactPlayer.iCurrentHp = 0u;
				break;
			case CONTACT_CASE::NOT_READY:
				contactPlayer.isCombatReady = false;
				break;
			case CONTACT_CASE::CLOWN:
				contactPlayer.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
				break;
			}

			damage.clear();
			output = {};
			CKoukuSaydonLogicRuntime::Build(pattern, boss, 100u, ledger);

			for (uint32_t tick = 100u; tick < 130u; ++tick)
			{
				CKoukuSaydonLogicRuntime::Update(
					boss,
					pattern,
					ledger,
					players,
					room->m_GameplayCatalog.Active(),
					policy,
					tick,
					damage,
					output);
			}

			const bool independentGain = scenario == CONTACT_CASE::INVULNERABLE ||
										 scenario == CONTACT_CASE::HOLY_CHARM || scenario == CONTACT_CASE::ZERO_DAMAGE;

			tests.Require(
				contactPlayer.iCurrentMadness == (independentGain ? 20u : 0u) && damage.empty() &&
					contactPlayer.iCurrentHp == (scenario == CONTACT_CASE::DEAD ? 0u : 1000u) &&
					contactPlayer.iMadnessDamageGainPercent == 99u &&
					(!independentGain || contactPlayer.iShield == player.iShield),
				"Special contact charges without HP/shield loss or text; outside, time stop, dead, unready and clown do not charge");
		}
	}
#ifdef _DEBUG
	for (const bool cancelled : {false, true})
	{
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		SERVER_WORLD_ENTITY boss{};
		boss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		boss.iNetEntityId = 99891u;
		boss.iCurrentHp = boss.iMaximumHp = 1000u;
		boss.strArchetypeId = "BOSS_KOUKUSAYDON_G2_KOUKU";
		boss.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
		boss.strPlacementId = "contract.world.combat.owner";
		boss.fCollisionRadius = 1.f;
		boss.PinnedDefinitionRevision = room->m_GameplayCatalog.Get_ActiveRevision();
		room->m_WorldEntities.clear();
		room->m_WorldEntities.push_back(boss);
		room->m_iNextNetEntityId = 99892u;
		S2C_WORLD_SEQUENCE_PLAY play{};
		play.strSequenceInstanceId = "world.object.contract.combat";
		play.iRunEpoch = 9u;
		play.strMemberId = "contract.member";
		play.strCueId = "contract.cue";
		play.strOccurrenceId = "contract.occurrence";
		play.iBossNetEntityId = boss.iNetEntityId;
		play.iStartTick = 1u;
		play.bUntilDestroyed = true;
		BOSS_PATTERN_WORLD_COMBAT_BODY body;
		body.iMaximumHp = 100u;
		body.fRadiusM = 1.f;

		const bool staged = room->Stage_KoukuWorldBody(body, play);
		tests.Require(
			staged && play.iCombatBodyNetEntityId == 99892u && room->m_KoukuDamageableWorldCues.size() == 1u &&
				room->m_KoukuDamageableWorldCues.front().Play.iCombatBodyNetEntityId == play.iCombatBodyNetEntityId,
			"Only admitted Server WORLD bodies stamp their exact target identity into the owned PLAY");

		if (!staged)
		{
			continue;
		}

		room->m_KoukuSaydonPatternTest.PinnedGameplayRevision = room->m_GameplayCatalog.Get_ActiveRevision();
		room->m_KoukuSaydonPatternTest.WorldPlays.push_back(play);
		CGameRoom::STAGED_PLAYER_ENTRY entry;
		entry.Player.iPlayerId = 99893u;
		entry.Player.iNetEntityId = 99894u;
		string status;

		bool duplicateBody = false;
		tests.Require(
			room->Build_PlayerEntryFrames(entry, {}, status) &&
				CKoukuProductChecks::Count_Cues(entry, play, duplicateBody) == 1u && !duplicateBody,
			"Late join replays one live combat WORLD cue with its body ID and no duplicate world-entity spawn");
		room->Update_KoukuWorldBodies(2u);

		if (cancelled)
		{
			room->Cancel_KoukuWorldBodies(play.strMemberId);
		}
		else
		{
			for (auto& entity : room->m_WorldEntities)
			{
				if (entity.iNetEntityId == play.iCombatBodyNetEntityId)
				{
					entity.iCurrentHp = 0u;
				}
			}
		}

		tests.Require(
			room->Build_PlayerEntryFrames(entry, {}, status) &&
				CKoukuProductChecks::Count_Cues(entry, play, duplicateBody) == 0u,
			"Late join does not revive a cancelled or zero-HP WORLD combat body before cleanup");
		room->Update_KoukuWorldBodies(3u);

		tests.Require(
			room->m_KoukuDamageableWorldCues.empty() && room->m_KoukuSaydonPatternTest.WorldPlays.empty() &&
				(std::ranges::find(
					 room->m_WorldEntities,
					 play.iCombatBodyNetEntityId,
					 &SERVER_WORLD_ENTITY::iNetEntityId) == room->m_WorldEntities.end()),
			"Death and explicit cancellation retire the exact combat body and owned cue together");
	}
	for (const uint8_t source : {1u, 2u})
	{
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		SERVER_WORLD_ENTITY boss{};
		boss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		boss.iNetEntityId = 99001u;
		boss.iCurrentHp = boss.iMaximumHp = 1000u;
		boss.strPatternId = "test.damageable.contact";
		boss.iPatternSequence = 3u;
		SERVER_WORLD_ENTITY body{};
		body.eKind = WORLD_BOOTSTRAP_KIND::WORLD_OBJECT;
		body.iNetEntityId = 99002u;
		body.iCurrentHp = body.iMaximumHp = 1000u;
		room->m_WorldEntities.push_back(boss);
		room->m_WorldEntities.push_back(body);
		CGameRoom::KOUKU_DAMAGEABLE_WORLD_CUE cue{};
		cue.Play.iBossNetEntityId = boss.iNetEntityId;
		cue.iBodyId = body.iNetEntityId;
		cue.Play.iRunEpoch = 7u;
		cue.Play.iPatternSequence = boss.iPatternSequence;
		cue.Play.strMemberId = "contact.member";
		cue.Play.strOccurrenceId = "contact.world";
		cue.iMadnessSource = source;
		cue.iNextMadnessTick = 30u;
		cue.MadnessPolicy.iMaximum = 100u;
		cue.MadnessPolicy.iClownHoldMs = 15000u;
		room->m_KoukuDamageableWorldCues.push_back(cue);
		room->m_KoukuSaydonPatternTest.iRoomTestEpoch = 7u;
		auto& member = room->m_KoukuSaydonPatternTest.Members.emplace_back();
		member.strMemberId = cue.Play.strMemberId;
		BOSS_PATTERN_DEFINITION ownedContact;
		ownedContact.strPatternId = boss.strPatternId;
		auto& ownedWindow = ownedContact.LogicWindows.emplace_back();
		ownedWindow.strOwnerWorldOccurrenceId = cue.Play.strOccurrenceId;
		ownedWindow.eKind = BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP;
		ownedWindow.iDurationMs = 10000u;
		ownedWindow.iRepeatIntervalMs = 100u;
		auto& ownedRegion = ownedWindow.CardRegions.emplace_back();
		ownedRegion.fHalfX = ownedRegion.fHalfZ = 10.f;
		BOSS_PATTERN_LOGIC_RESULT burn;
		burn.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE;
		burn.iDamageAmount = 10u;
		ownedWindow.OnSuccess.push_back(burn);
		CKoukuSaydonLogicRuntime::Build(ownedContact, boss, 1u, member.LogicLedger);
		SERVER_PLAYER player{};
		player.iPlayerId = 99003u;
		player.iNetEntityId = 99004u;
		player.iCurrentHp = player.iMaximumHp = 1000u;
		player.isCombatReady = true;
		player.iMaximumMadness = 100u;
		player.fPositionZ = source == 1u ? 1.f : 3.f;
		room->m_Players.emplace(player.iPlayerId, player);

		auto outside = player;
		outside.iPlayerId = 99005u;
		outside.fPositionX = 3.f;
		outside.fPositionZ = 0.f;
		room->m_Players.emplace(outside.iPlayerId, outside);

		auto upper = player;
		upper.iPlayerId = 99006u;
		upper.fPositionY = 4.f;
		room->m_Players.emplace(upper.iPlayerId, upper);
		room->Update_KoukuWorldBodies(29u);
		tests.Require(
			!room->m_Players.at(player.iPlayerId).iCurrentMadness,
			"Special Madness contact respects its first interval");
		room->Update_KoukuWorldBodies(30u);
		room->Update_KoukuWorldBodies(30u);
		tests.Require(
			room->m_Players.at(player.iPlayerId).iCurrentMadness == 20u &&
				!room->m_Players.at(outside.iPlayerId).iCurrentMadness &&
				!room->m_Players.at(upper.iPlayerId).iCurrentMadness,
			"Ball circle and doll sector apply tuned gain once per interval and exclude outside/other-floor players");
		room->Update_KoukuWorldBodies(60u);
		tests.Require(
			room->m_Players.at(player.iPlayerId).iCurrentMadness == 40u,
			"A surviving special object repeats contact gain on the Server clock");
		room->m_WorldEntities.back().iCurrentHp = 0u;
		room->Update_KoukuWorldBodies(90u);
		tests.Require(
			room->m_Players.at(player.iPlayerId).iCurrentMadness == 40u && room->m_KoukuDamageableWorldCues.empty(),
			"Destroying a special object cancels its Madness contact and its cue together");
		vector<DAMAGE_EVENT> ownedDamage;
		KOUKUSAYDON_LOGIC_OUTPUT ownedOutput;
		CKoukuSaydonLogicRuntime::Update(
			boss,
			ownedContact,
			member.LogicLedger,
			room->m_Players,
			room->m_GameplayCatalog,
			nullptr,
			90u,
			ownedDamage,
			ownedOutput);
		// WORLD 오브젝트를 파괴한 뒤 다시 접촉을 평가한다.
		// 파괴된 배치의 피해·광기 구간부터 닫혀야 사라진 몸체가 다음 접촉에 영향을 주지 않는다.
		tests.Require(
			member.LogicLedger.RetiredWorldOccurrences.contains(cue.Play.strOccurrenceId) &&
				member.LogicLedger.Windows.front().bClosed && ownedDamage.empty() &&
				room->m_Players.at(player.iPlayerId).iCurrentHp == 1000u,
			"WORLD body destruction retires the exact authored damage/madness window before any subsequent contact result");
	}
	BOSS_PATTERN_DEFINITION root{};
	BOSS_PATTERN_LOGIC_WINDOW entry{};
	entry.eKind = BOSS_PATTERN_LOGIC_KIND::ENTER_AREA;
	entry.iStartMs = 2998u;
	BOSS_PATTERN_LOGIC_RESULT result{};
	result.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER;
	entry.OnSuccess.push_back(result);
	BOSS_LOGIC_REGION region{};
	region.eAnchor = BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT;
	region.fHalfX = region.fHalfY = region.fHalfZ = 1.f;
	entry.CardRegions.push_back(region);
	root.LogicWindows.push_back(entry);
	SERVER_WORLD_ENTITY anchor{};
	anchor.fPositionX = -.07f;
	anchor.fPositionY = 1.32f;
	anchor.fPositionZ = 942.33f;
	const auto contactTick = CKoukuSaydonLogicRuntime::Ticks_FromMs(entry.iStartMs);
	CServerCollisionSystem collision;
	string status;
	tests.Require(collision.Initialize({}, status), "Initialize Mario contact movement collision");
	collision.Set_BlockingBodies({{anchor.fPositionX, anchor.fPositionZ, 1.f, anchor.fPositionY + 1.f, 1.f, 990u}});
	const array interruptible{
		PLAYER_ACTION_STATE::NONE,
		PLAYER_ACTION_STATE::SKILL,
		PLAYER_ACTION_STATE::INTERACTION,
		PLAYER_ACTION_STATE::KNOCKDOWN,
		PLAYER_ACTION_STATE::FEAR,
		PLAYER_ACTION_STATE::ESTHER_CAST};
	for (const float yaw : {0.f, 43.f, 90.f})
	{
		anchor.fYawDegrees = yaw;

		const float radians = yaw * .017453292519943295f;
		const float rightX = std::cos(radians), rightZ = -std::sin(radians);
		SERVER_PLAYER player{};
		player.iPlayerId = 991u;
		player.iNetEntityId = 992u;
		player.iCurrentHp = 100u;
		player.isCombatReady = true;
		player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
		player.fPositionX = anchor.fPositionX + rightX * 1.5f;
		player.fPositionY = anchor.fPositionY;
		player.fPositionZ = anchor.fPositionZ + rightZ * 1.5f;

		const float proposedX = anchor.fPositionX + rightX * 1.4f;
		const float proposedZ = anchor.fPositionZ + rightZ * 1.4f;
		float x = 0.f, y = 0.f, z = 0.f;
		bool blocked = false;
		const bool moved =
			collision.Resolve_PlayerMove(player, proposedX, anchor.fPositionY, proposedZ, x, y, z, blocked);

		player.fPositionX = x;
		player.fPositionY = y;
		player.fPositionZ = z;

		const bool constrained = std::hypot(x - proposedX, z - proposedZ) > 0.001f;
		const bool beforeEntry = CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(root, anchor, player, contactTick - 1u);
		const bool touchingEntry = CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(root, anchor, player, contactTick);
		const auto oldPrecision = std::cout.precision(9);
		std::cout << "[MarioContactProbe] yaw=" << yaw << " proposed=(" << proposedX << ',' << proposedZ << ") actual=("
				  << x << ',' << z << ") moved=" << moved << " blocked=" << blocked << " constrained=" << constrained
				  << " before=" << beforeEntry << " touching=" << touchingEntry << '\n';
		std::cout.precision(oldPrecision);
		// A successful tangent slide clears blocked; the clipped destination
		// proves the body's collision was consumed during this short tick.
		tests.Require(
			moved && constrained && !beforeEntry && touchingEntry,
			"A real boss-body stop point touches the Mario entry on its first active tick, including movement skin");

		auto outside = player;
		outside.fPositionX += rightX * .01f;
		outside.fPositionZ += rightZ * .01f;
		tests.Require(
			!CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(root, anchor, outside, contactTick),
			"Mario body contact does not admit a player still outside the contact margin");

		for (const auto action : interruptible)
		{
			player.eAction = action;
			tests.Require(
				CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(root, anchor, player, contactTick),
				"Mario body contact does not wait for ordinary actions, knockdown or fear to finish");
		}

		for (int invalid = 0; invalid < 9; ++invalid)
		{
			auto rejected = player;

			switch (invalid)
			{
			case 0:
				rejected.iCurrentHp = 0u;
				break;
			case 1:
				rejected.eAction = PLAYER_ACTION_STATE::FALLING;
				break;
			case 2:
				rejected.eAction = PLAYER_ACTION_STATE::GRABBED;
				break;
			case 3:
				rejected.bPatternBound = true;
				break;
			case 4:
				rejected.iAttachmentOwnerNetEntityId = 7u;
				break;
			case 5:
				rejected.bArenaEjectionActive = true;
				break;
			case 6:
				rejected.TriggerMove.isActive = true;
				break;
			case 7:
				rejected.iMarioStage = 1u;
				break;
			case 8:
				rejected.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
				break;
			}

			tests.Require(
				!CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(root, anchor, rejected, contactTick),
				"Mario entry requires Clown and preserves death, fall, attachment, binding and existing-transfer ownership");
		}

		// A non-chain entry honours the window end; a chain root (honorWindowEnd false) stays open past it.
		{
			auto ended = root;
			ended.LogicWindows.front().iDurationMs = 1000u;

			const auto afterEnd = CKoukuSaydonLogicRuntime::Ticks_FromMs(entry.iStartMs + 1000u);
			tests.Require(
				CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(ended, anchor, player, afterEnd) &&
					!CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(ended, anchor, player, afterEnd, true) &&
					CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(ended, anchor, player, afterEnd - 1u, true),
				"The room can require every Mario entry to close at its authored ENTER_AREA deadline");
		}
	}
	{
		BOSS_PATTERN_DEFINITION chainOnly{}, none{};
		BOSS_PATTERN_LOGIC_WINDOW chain{};
		chain.eKind = BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT;
		chainOnly.LogicWindows.push_back(chain);
		tests.Require(
			CKoukuSaydonLogicRuntime::Find_MarioEntryResult(root) == &root.LogicWindows.front().OnSuccess.front() &&
				CKoukuSaydonLogicRuntime::Has_MarioEntry(root) && CKoukuSaydonLogicRuntime::Has_MarioEntry(chainOnly) &&
				!CKoukuSaydonLogicRuntime::Find_MarioEntryResult(chainOnly) &&
				!CKoukuSaydonLogicRuntime::Has_MarioEntry(none),
			"A Mario entry pattern is a chain root or an ENTER_AREA window whose sole Success is MARIO_ENTER with regions");
	}

	for (uint8_t stage = 1u; stage <= 4u; ++stage)
	{
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		tests.Require(room->Is_Ready(), "Load actual Mario stage navigation for contact admission");

		for (const auto action : interruptible)
		{
			SERVER_PLAYER player{};
			player.iPlayerId = 994u;
			player.iNetEntityId = 995u;
			player.iCurrentHp = player.iMaximumHp = 100u;
			player.isCombatReady = true;
			player.eAction = action;
			player.iCurrentSkillId = 34010u;
			player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
			player.iActionStartTick = 1u;
			player.fActionElapsedSeconds = .1f;
			player.iComboStage = 2u;
			player.Projectiles.emplace_back();
			player.hasMoveGoal = true;
			player.fKnockbackRemainingSeconds = 1.f;
			player.iKnockdownEndTick = player.iFearEndTick = 60u;
			player.strFearPresentationId = "contact-test";
			player.CooldownEndTickBySkillId.emplace(34010u, 600u);
			tests.Require(
				CKoukuProductChecks::Seed_OwnedObject(*room, player),
				"Stage the entry action's delayed combat object");

			const bool entered = room->Enter_MarioFromPattern(player, stage);
			tests.Require(
				entered && player.iMarioStage == stage && player.eAction == PLAYER_ACTION_STATE::NONE &&
					player.iCurrentSkillId == INVALID_SKILL_ID && player.Projectiles.empty() && !player.hasMoveGoal &&
					player.fKnockbackRemainingSeconds == 0.f && !player.iKnockdownEndTick && !player.iFearEndTick &&
					player.strFearPresentationId.empty() && player.isCombatReady && player.iCurrentHp == 100u &&
					player.CooldownEndTickBySkillId.at(34010u) == 600u &&
					room->m_CombatObjectRuntime.Get_LiveObjects().empty(),
				"All four Mario stages interrupt the contacting action and cancel its objects only after admission");
			tests.Require(!room->Enter_MarioFromPattern(player, stage), "Committed Mario entry remains one-shot");
		}
	}
	{
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		SERVER_PLAYER player{};
		player.iPlayerId = 996u;
		player.iNetEntityId = 997u;
		player.iCurrentHp = 100u;
		player.isCombatReady = true;
		player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
		player.eAction = PLAYER_ACTION_STATE::SKILL;
		player.iCurrentSkillId = 34010u;
		player.Projectiles.emplace_back();
		player.fPositionX = 5.f;
		player.fPositionZ = 942.f;
		tests.Require(
			CKoukuProductChecks::Seed_OwnedObject(*room, player),
			"Stage a live action before a rejected Mario layout");
		auto& groups = const_cast<vector<SPAWN_GROUP_DEFINITION>&>(room->m_SpawnGroupBootstrap.Get_Groups());
		auto group = groups.begin();

		for (; group != groups.end(); ++group)
		{
			const auto& row = *group;

			if (row.strSpawnGroupId == "spawn.mario1.source")
			{
				break;
			}
		}

		if (group == groups.end() || group->Waves.empty() || group->Waves.front().Entries.empty())
		{
			tests.Require(false, "Resolve the actual Mario source anchor for failed-admission preservation");
		}
		else
		{
			group->Waves.front().Entries.front().strAnchorId = "missing.mario.contact.test.anchor";
		}

		tests.Require(
			!room->Enter_MarioFromPattern(player, 1u) && !player.iMarioStage &&
				player.eAction == PLAYER_ACTION_STATE::SKILL && player.iCurrentSkillId == 34010u &&
				player.Projectiles.size() == 1u && player.fPositionX == 5.f && player.fPositionZ == 942.f &&
				room->m_CombatObjectRuntime.Get_LiveObjects().size() == 1u,
			"A post-destination Mario layout failure preserves the live action, position and delayed combat object");
	}
	for (const auto& [id, stage] :
		 array<pair<const char*, uint8_t>, 2u>{{{"Mario1_Trigger_1", 1u}, {"Mario4_Tigger_3", 4u}}})
	{
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		const auto* trigger = room->Find_Placement(id);

		if (!trigger)
		{
			tests.Require(false, "Resolve the exact authored Mario lane trigger ID");
			continue;
		}

		SERVER_PLAYER player{};
		player.iPlayerId = 998u;
		player.iNetEntityId = 999u;
		player.iCurrentHp = 100u;
		player.isCombatReady = true;
		player.iMarioStage = stage;
		player.bMarioRailReady = true;
		player.strMarioRailArrivalId = "preserved";
		player.fPositionX = trigger->fPositionX;
		player.fPositionY = trigger->fPositionY;
		player.fPositionZ = trigger->fPositionZ;

		for (const auto action :
			 {PLAYER_ACTION_STATE::SKILL, PLAYER_ACTION_STATE::INTERACTION, PLAYER_ACTION_STATE::TRIGGER_MOVE})
		{
			auto contacting = player;
			contacting.eAction = action;
			contacting.iCurrentSkillId = 34010u;
			contacting.TriggerMove.isActive = action == PLAYER_ACTION_STATE::TRIGGER_MOVE;
			contacting.TriggerMove.strSourcePlacementId.clear(); // Debug Mario jump has no trigger owner.
			tests.Require(
				room->Begin_MarioTriggerMove(*trigger, contacting, 100u) == SERVER_TRIGGER_MOVE_ENTRY_RESULT::STARTED &&
					contacting.TriggerMove.isActive && contacting.iCurrentSkillId == INVALID_SKILL_ID &&
					contacting.iMarioStage == stage && contacting.bMarioRailReady &&
					contacting.strMarioRailArrivalId == "preserved",
				"Actual Mario lane contacts interrupt skill, interaction and jump while preserving the current rail");
			contacting.TriggerMove.strSourcePlacementId = id;
			contacting.TriggerMove.fElapsedSeconds = .1f;
			tests.Require(
				room->Begin_MarioTriggerMove(*trigger, contacting, 101u) == SERVER_TRIGGER_MOVE_ENTRY_RESULT::STARTED &&
					contacting.TriggerMove.fElapsedSeconds == .1f,
				"The same active Mario trigger cannot restart its transfer");
		}

		CServerTriggerSystem triggers;
		triggers.Set_WorldId(WORLD_ID::KOUKUSAYDON_ARENA);

		// Exercise automatic contact policy independently of the installed interaction flag.
		auto contactTrigger = *trigger;
		contactTrigger.requiresInteract = false;
		contactTrigger.isTriggerOnce = false;
		tests.Require(
			triggers.Initialize({contactTrigger}, status),
			"Load actual Mario geometry with repeatable automatic contact policy");
		player.bPatternBound = true;
		map<PLAYER_ID, SERVER_PLAYER> players{{player.iPlayerId, player}};
		vector<SERVER_WORLD_TRANSFER_REQUEST> transfers;
		vector<SERVER_INTERACT_PROMPT_EDGE> prompts;

		struct CMarioAdmission final : ITriggerMove
		{
			SERVER_TRIGGER_MOVE_ENTRY_RESULT Begin_MarioTriggerMove(
				const WORLD_BOOTSTRAP_PLACEMENT& box, SERVER_PLAYER& target, uint32_t tick) const override
			{
				return Room.Begin_MarioTriggerMove(box, target, tick);
			}
			CGameRoom& Room;

		public:
			explicit CMarioAdmission(CGameRoom& owner) : Room(owner)
			{
			}
		};

		const CMarioAdmission move(*room);
		// Mario crossings and exits are G boxes; the G press goes through the same room-owned admission.
		(void)
			triggers.Activate_Interact(move, player.iPlayerId, contactTrigger.strPlacementId, players, 102u, transfers);
		tests.Require(
			!players.at(player.iPlayerId).TriggerMove.isActive,
			"An owned Mario G press preserves a temporary authority lock");
		players.at(player.iPlayerId).bPatternBound = false;
		(void)
			triggers.Activate_Interact(move, player.iPlayerId, contactTrigger.strPlacementId, players, 103u, transfers);
		tests.Require(
			players.at(player.iPlayerId).TriggerMove.isActive,
			"A rejected Mario G press succeeds on the next press after unlock without leaving the box");

		auto unrelated = *trigger;
		unrelated.strPlacementId = "ordinary.movePlayer";
		tests.Require(
			room->Begin_MarioTriggerMove(unrelated, player, 104u) == SERVER_TRIGGER_MOVE_ENTRY_RESULT::USE_DEFAULT,
			"Mario action interruption does not change unrelated world movePlayer contracts");
	}
#endif
}

// 검사 호출 · CServerGameplayContractRunner::Run_KoukuProductOnly, CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp)
void CServerGameplayContractRunner::Run_KoukuProduct(TESTS& tests, CGameplayCatalog& catalog)
{
	// 게시용 owner의 기본 종료 표식만 시간을 소유하지 않는다. 실제 제어 분기와 저작 intro는 그대로 보존한다.
	{
		BOSS_PATTERN_DEFINITION owner{};
		owner.strPatternId = "contract.parent.owner";
		owner.iTimelineDurationMs = 1000u;
		owner.ParentChildren.push_back({"contract.parent.child.1", "contract.child", 0u, 1000u});
		auto& stage = owner.Stages.emplace_back();
		stage.strStageId = "STAGE_1";
		stage.strActionId = owner.strPatternId + ".parent-owner";
		stage.eStageKind = BOSS_PATTERN_STAGE_KIND::ACTIVE;
		stage.iDurationMs = 34u;
		tests.Require(
			CKoukuSaydonBrain::Parent_SequenceIntroMs(owner) == 0u,
			"A sequential synthetic owner without branch has zero authored intro");
		stage.Branches.emplace_back();
		tests.Require(
			CKoukuSaydonBrain::Parent_SequenceIntroMs(owner) == 0u,
			"The publisher terminal TIMEOUT branch preserves first child at zero");
		stage.Branches.front().strNextActionId = "contract.next.action";
		tests.Require(
			CKoukuSaydonBrain::Parent_SequenceIntroMs(owner) == 34u,
			"A TIMEOUT to an authored action retains the stage duration");
		stage.Branches.front().strNextActionId.clear();
		stage.Branches.front().strNextPatternId = "contract.next.pattern";
		tests.Require(
			CKoukuSaydonBrain::Parent_SequenceIntroMs(owner) == 34u,
			"A TIMEOUT to another pattern retains the stage duration");
		stage.Branches.front().strNextPatternId.clear();
		stage.Branches.front().eOutcome = BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT;
		tests.Require(
			CKoukuSaydonBrain::Parent_SequenceIntroMs(owner) == 34u,
			"A non-TIMEOUT terminal outcome retains the stage duration");
		stage.Branches.front().eOutcome = BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT;
		stage.Branches.emplace_back();
		tests.Require(
			CKoukuSaydonBrain::Parent_SequenceIntroMs(owner) == 34u,
			"Multiple terminal branches cannot impersonate a synthetic owner");
		stage.Branches.resize(1u);
		stage.strActionId = "contract.real.intro";
		tests.Require(
			CKoukuSaydonBrain::Parent_SequenceIntroMs(owner) == 34u,
			"An ordinary 34ms intro remains authored time with the publisher terminal branch");
	}

	Run_KoukuDraftContracts(tests, catalog);
#ifdef _DEBUG
	{
		namespace fs = std::filesystem;
		vector<wchar_t> buffer(32768u);
		fs::path dataRoot;
		const DWORD configured =
			GetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", buffer.data(), static_cast<DWORD>(buffer.size()));

		if (configured && configured < buffer.size())
		{
			dataRoot = buffer.data();
		}
		else
		{
			GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
			dataRoot = fs::path(buffer.data()).parent_path().parent_path() / L"DataFiles";
		}

		ifstream input(dataRoot / L"Gameplay" / L"Gameplay.bootstrap", std::ios::binary);
		string base((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

		if (!base.empty() && base.back() != '\n')
		{
			base += '\n';
		}

		const auto baseRows = static_cast<uint32_t>(std::count(base.begin(), base.end(), '\n') - 1);

		const auto directory =
			fs::temp_directory_path() / (L"LostArkBootstrapCapacity-" + std::to_wstring(GetCurrentProcessId()));
		error_code error;
		fs::create_directories(directory, error);

		const auto path = directory / L"Gameplay.bootstrap";
		auto generation = make_unique<CGameplayCatalog>(catalog);

		tests.Require(
			!base.empty() && baseRows < GAMEPLAY_BOOTSTRAP_MAX_ROWS && !error,
			"Bootstrap capacity fixture starts from the valid published product");

		if (!base.empty() && baseRows < GAMEPLAY_BOOTSTRAP_MAX_ROWS && !error)
		{
			string rows = base;

			for (auto index = baseRows; index < GAMEPLAY_BOOTSTRAP_MAX_ROWS; ++index)
			{
				rows += "DAMAGE\tcontract.capacity." + std::to_string(index) + "\t1\n";
			}

			CKoukuProductChecks::Set_Count(rows, GAMEPLAY_BOOTSTRAP_MAX_ROWS);
			tests.Require(
				CKoukuProductChecks::Load(path, generation, rows),
				"The complete catalog admits exactly 131072 valid bounded rows");

			auto accepted = generation->Get_ActiveRevision();
			rows += "DAMAGE\tcontract.capacity.overflow\t1\n";
			CKoukuProductChecks::Set_Count(rows, GAMEPLAY_BOOTSTRAP_MAX_ROWS + 1u);
			tests.Require(
				!CKoukuProductChecks::Load(path, generation, rows) && generation->Get_ActiveRevision() == accepted &&
					generation->Find_DamageRatePercent("contract.capacity." + std::to_string(baseRows)) == 1u,
				"One row beyond the shared bound is rejected without replacing the admitted catalog");
			rows.clear();
			rows.shrink_to_fit();

			string bytes = base + "DAMAGE\tcontract.capacity.bytes\t1\n";
			CKoukuProductChecks::Set_Count(bytes, baseRows + 1u);
			// Leading zeroes keep this numeric field equal to one while exercising the exact byte boundary.
			bytes.insert(bytes.size() - 2u, GAMEPLAY_BOOTSTRAP_MAX_BYTES - bytes.size(), '0');
			tests.Require(
				bytes.size() == GAMEPLAY_BOOTSTRAP_MAX_BYTES && CKoukuProductChecks::Load(path, generation, bytes),
				"The complete catalog admits an exact 64 MiB valid UTF-8 bootstrap");
			accepted = generation->Get_ActiveRevision();
			bytes += '\n';
			tests.Require(
				!CKoukuProductChecks::Load(path, generation, bytes) && generation->Get_ActiveRevision() == accepted &&
					generation->Find_DamageRatePercent("contract.capacity.bytes") == 1u &&
					generation->Get_Status().find("byte size") != string::npos,
				"One byte beyond 64 MiB is rejected before admission and preserves the prior catalog");
			bytes = base + "DAMAGE\tcontract.capacity.trailing\t1\n";
			tests.Require(
				!CKoukuProductChecks::Load(path, generation, bytes) && generation->Get_ActiveRevision() == accepted,
				"Raising capacity still rejects undeclared trailing rows and preserves the catalog");
			bytes = base;
			CKoukuProductChecks::Set_Count(bytes, baseRows + 1u);
			tests.Require(
				!CKoukuProductChecks::Load(path, generation, bytes) && generation->Get_ActiveRevision() == accepted,
				"Raising capacity still rejects a truncated declared row set and preserves the catalog");

			const auto* bingo = catalog.Find_KoukuRaidGate("BINGO");
			const string specialRow = bingo ? "RAIDBINGOSPECIAL\tBINGO\t" + bingo->strBingoSpecialPatternId : string{};
			const auto specialAt = specialRow.empty() ? string::npos : base.find(specialRow);
			tests.Require(
				bingo && !bingo->strBingoSpecialPatternId.empty() && specialAt != string::npos,
				"Published Bingo flow pins one explicit stable special Parent");

			if (specialAt != string::npos)
			{
				const auto specialEnd = base.find('\n', specialAt);
				auto missing = base;
				missing.erase(specialAt, specialEnd + 1u - specialAt);
				CKoukuProductChecks::Set_Count(missing, baseRows - 1u);
				tests.Require(
					!CKoukuProductChecks::Load(path, generation, missing) &&
						generation->Get_ActiveRevision() == accepted,
					"Missing Bingo special binding rejects and preserves the admitted catalog");

				for (const auto& row :
					 {string{"RAIDBINGOSPECIAL\tGATE3\t"} + bingo->strBingoSpecialPatternId,
					  string{"RAIDBINGOSPECIAL\tBINGO\tmissing.special.parent"},
					  string{"RAIDBINGOSPECIAL\tBINGO\tKOUKUSAYDON_G1_PATTERN_94"}})
				{
					auto invalid = base;
					invalid.replace(specialAt, specialEnd - specialAt, row);
					tests.Require(
						!CKoukuProductChecks::Load(path, generation, invalid) &&
							generation->Get_ActiveRevision() == accepted,
						"Wrong gate, missing pattern and non-Parent special references reject transactionally");
				}

				auto duplicate = base + specialRow + "\n";
				CKoukuProductChecks::Set_Count(duplicate, baseRows + 1u);
				tests.Require(
					!CKoukuProductChecks::Load(path, generation, duplicate) &&
						generation->Get_ActiveRevision() == accepted,
					"Duplicate Bingo special owner rows reject without replacing the pinned generation");
			}
		}

		fs::remove_all(directory, error);
	}
	// These use the published composition, real room and the same command
	// admission/terminal receipts consumed by Complete Play and its F1 test.
	using MARIO_SCENARIO = CKoukuProductChecks::MARIO_SCENARIO;
	uint32_t noEntryCompletionTick = 0u;
	const set<string> marioCandidates{
		"KOUKUSAYDON_G1_PATTERN_38",
		"KOUKUSAYDON_G1_PATTERN_39",
		"KOUKUSAYDON_G1_PATTERN_40",
		"KOUKUSAYDON_G1_PATTERN_43",
		"KOUKUSAYDON_G1_PATTERN_52",
		"KOUKUSAYDON_G1_PATTERN_46"};

	(void)
		CKoukuProductChecks::Mario_Scenario(tests, noEntryCompletionTick, marioCandidates, MARIO_SCENARIO::NO_FOLLOWUP);
	(void)CKoukuProductChecks::Mario_Scenario(tests, noEntryCompletionTick, marioCandidates, MARIO_SCENARIO::CANCEL);
	// Select a reproducible Server seed that includes the summon Parent; the
	// actual room still performs the selection and runs its published duration.
	uint32_t summonSeed = 0u;
	for (; summonSeed < 1000u; ++summonSeed)
	{
		vector<string> candidates{
			"KOUKUSAYDON_G1_PATTERN_38",
			"KOUKUSAYDON_G1_PATTERN_39",
			"KOUKUSAYDON_G1_PATTERN_40",
			"KOUKUSAYDON_G1_PATTERN_43",
			"KOUKUSAYDON_G1_PATTERN_52",
			"KOUKUSAYDON_G1_PATTERN_46"};
		mt19937 random(summonSeed);

		for (size_t i = candidates.size(); i > 1u; --i)
		{
			std::swap(candidates[i - 1u], candidates[random() % i]);
		}

		if (candidates[0] == "KOUKUSAYDON_G1_PATTERN_52" || candidates[1] == "KOUKUSAYDON_G1_PATTERN_52")
		{
			break;
		}
	}
	const auto summonOrder = CKoukuProductChecks::Mario_Scenario(
		tests,
		noEntryCompletionTick,
		marioCandidates,
		MARIO_SCENARIO::NO_FOLLOWUP,
		summonSeed);
	tests.Require(
		std::find(summonOrder.begin(), summonOrder.end(), "KOUKUSAYDON_G1_PATTERN_52") != summonOrder.end(),
		"The actual two-pattern chain can select and complete the timed summon Parent");
	const auto firstMarioOrder =
		CKoukuProductChecks::Mario_Scenario(tests, noEntryCompletionTick, marioCandidates, MARIO_SCENARIO::NO_ENTRY);
	const auto secondMarioOrder = CKoukuProductChecks::Mario_Scenario(
		tests,
		noEntryCompletionTick,
		marioCandidates,
		MARIO_SCENARIO::RETURN_AFTER_CHAIN);
	// 같은 마리오 시험 시드를 서버 완료 경로에 두 번 넣는다.
	// 결과 순서가 같고 비어 있지 않아야 두 번 모두 실행을 건너뛴 경우가 성공으로 보이지 않는다.
	tests.Require(
		!firstMarioOrder.empty() && firstMarioOrder == secondMarioOrder,
		"Replay the same Mario test seed through the same Server completion path");
	(void)CKoukuProductChecks::Mario_Scenario(
		tests,
		noEntryCompletionTick,
		marioCandidates,
		MARIO_SCENARIO::RETURN_EARLY);
	(void)CKoukuProductChecks::Mario_Scenario(tests, noEntryCompletionTick, marioCandidates, MARIO_SCENARIO::PARTY);
	(void)CKoukuProductChecks::Mario_Scenario(tests, noEntryCompletionTick, marioCandidates, MARIO_SCENARIO::DEATH);
	(void)CKoukuProductChecks::Mario_Scenario(
		tests,
		noEntryCompletionTick,
		marioCandidates,
		MARIO_SCENARIO::DEATH,
		71023u,
		true);
	(void)
		CKoukuProductChecks::Mario_Scenario(tests, noEntryCompletionTick, marioCandidates, MARIO_SCENARIO::DISCONNECT);
	(void)CKoukuProductChecks::Mario_Scenario(
		tests,
		noEntryCompletionTick,
		marioCandidates,
		MARIO_SCENARIO::LAST_TICK_ENTRY);
	for (const auto& [patternId, expectedStage] :
		 array<pair<const char*, uint8_t>, 2u>{{{"KOUKUSAYDON_G1_PATTERN_88", 1u}, {"KOUKUSAYDON_G1_PATTERN_91", 2u}}})
	{
		// Exercise the unmodified saved Parent, including its damaging WORLD rows.
		// Its 4.667-second opening is followed by real children through 41.109 seconds;
		// the late portal must admit one entrant and preserve the authored P33 handoff.
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		const auto* placement = room->Find_Placement("boss.koukusaydon.g3.saydon");
		SERVER_WORLD_ENTITY boss{};
		string status;
		const auto* parent =
			CKoukuSaydonBrain::Find_AnimationOnlyPattern(room->m_GameplayCatalog.Active(), patternId, status);

		const auto entry =
			parent ? CKoukuProductChecks::Find_LogicWindows(parent->LogicWindows.begin(), parent->LogicWindows.end())
				   : vector<BOSS_PATTERN_LOGIC_WINDOW>::const_iterator{};
		const bool sourceReady = room->Is_Ready() && placement && parent && entry != parent->LogicWindows.end() &&
								 !parent->ParentChildren.empty() &&
								 entry->OnSuccess.front().strPatternId == "KOUKUSAYDON_G1_PATTERN_33" &&
								 room->Build_WorldEntity(*placement, room->m_iNextNetEntityId++, boss);

		tests.Require(
			sourceReady,
			"Published P88 retains its real Parent children, late Mario window and P33 success handoff");

		if (sourceReady)
		{
			const auto portal = entry->CardRegions.front();
			const auto enterMs = entry->iStartMs + 500u;
			room->m_WorldEntities.push_back(boss);

			for (unsigned ordinal = 0u; ordinal < 2u; ++ordinal)
			{
				SERVER_PLAYER player{};
				player.iPlayerId = 970u + ordinal;
				player.iNetEntityId = 980u + ordinal;
				player.iSessionId = 990u + ordinal;
				player.iCurrentHp = player.iMaximumHp = 100000u;
				player.isCombatReady = true;
				player.eMadnessForm = ordinal ? PLAYER_MADNESS_FORM::NORMAL : PLAYER_MADNESS_FORM::CLOWN;
				player.fPositionX = boss.fPositionX + 25.f + ordinal;
				player.fPositionY = boss.fPositionY;
				player.fPositionZ = boss.fPositionZ;
				room->m_Players.emplace(player.iPlayerId, player);
			}

			C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request{};
			request.iRequestSequence = 1u;
			request.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
			request.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
			request.Scope.strGateId = "GATE3";
			request.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
			request.Scope.strBossPlacementId = placement->strPlacementId;
			request.Scope.strBossArchetypeId = placement->strArchetypeId;
			request.Scope.ExpectedGameplayRevision = room->m_GameplayCatalog.Get_ActiveRevision();
			request.Scope.iExpectedSourceRevision =
				CKoukuSaydonBrain::Resolve_ProductSourceRevision(room->m_GameplayCatalog.Active());
			request.strPatternId = parent->strPatternId;
			S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result{};
			const bool queued =
				room->Evaluate_KoukuSaydonPatternTest(990u, request, result) == KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED;
			bool moved = false, entered = false, reachedPhaseTwo = false, lateChild = false;
			uint32_t rootStart = 0u, entryTick = 0u;

			for (uint32_t tick = 1u; queued && tick < 2400u; ++tick)
			{
				room->m_iServerTick = tick;
				room->Prepare_KoukuTestTick(tick);
				room->Update_KoukuPatternTails(tick);
				auto* live = room->Find_KoukuSaydonArenaBoss(placement->strPlacementId, placement->strArchetypeId);

				if (!live || room->m_KoukuSaydonPatternTest.Members.empty())
				{
					break;
				}

				const auto& member = room->m_KoukuSaydonPatternTest.Members.front();

				if (member.MarioEntryAnchor && !rootStart)
				{
					rootStart = member.iMarioEntryStartTick;
				}

				if (rootStart && !moved && tick - rootStart >= CKoukuSaydonLogicRuntime::Ticks_FromMs(enterMs))
				{
					auto& player = room->m_Players.at(970u);
					player.fPositionX = portal.fCenterX;
					player.fPositionY = portal.fCenterY;
					player.fPositionZ = portal.fCenterZ;
					lateChild = live->strPatternId != parent->strPatternId && !live->strPatternId.empty();
					moved = true;
				}

				reachedPhaseTwo = live->strPatternId == "KOUKUSAYDON_G1_PATTERN_33";

				if (reachedPhaseTwo)
				{
					break;
				}

				room->Prepare_KoukuTestTick(tick);
				room->Commit_KoukuMarioEntries();
				live = room->Find_KoukuSaydonArenaBoss(placement->strPlacementId, placement->strArchetypeId);

				if (!live || !room->Update_KoukuSaydonBoss(*live, tick))
				{
					break;
				}

				room->Commit_KoukuMechanicTriggers(tick);
				room->Commit_KoukuMarioEntries();

				if (room->m_Players.at(970u).iMarioStage && !entered)
				{
					entered = true;
					entryTick = tick;
				}

				if (room->m_KoukuSaydonPatternTest.ePhase == CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
				{
					break;
				}
			}

			const auto& entrant = room->m_Players.at(970u);

			if (!(queued && lateChild && entered && reachedPhaseTwo))
			{
				std::cout << "[SavedP88] queued=" << queued << " child=" << lateChild << " entered=" << entered
						  << " phaseTwo=" << reachedPhaseTwo << " tick=" << room->m_iServerTick << " root=" << rootStart
						  << " entry=" << entryTick << " hp=" << entrant.iCurrentHp
						  << " form=" << unsigned(entrant.eMadnessForm) << " status=" << room->Get_Status() << '\n';
			}

			tests.Require(
				queued && lateChild && entered && reachedPhaseTwo && entrant.iMarioStage == expectedStage &&
					room->m_KoukuMario.Get_NextEntryStage() == expectedStage + 1u &&
					entryTick - rootStart == CKoukuSaydonLogicRuntime::Ticks_FromMs(enterMs),
				"Actual Mario 1 and 2 commit on the first contacting tick during their saved child, before child damage, then reach P33");
		}
	}
	// Plain entry is an optional runtime contract, separate from the saved P88 Parent.
	// Use a small synthetic generation so authored children, fire and clip clocks remain unchanged.
	// LAST_TICK ends the plain entry through stagger on the very tick the entrant is judged inside the
	// Mario window, so the queued entry and the pattern completion race within one boss update.
	using PARENT_ENTRY = CKoukuProductChecks::PARENT_ENTRY;

	CKoukuProductChecks::Parent_MarioEntry(tests, PARENT_ENTRY::AUTHORED_STAGE);
	CKoukuProductChecks::Parent_MarioEntry(tests, PARENT_ENTRY::LIVE_COUNTER);
	CKoukuProductChecks::Parent_MarioEntry(tests, PARENT_ENTRY::REQUEST_STAGE);
	CKoukuProductChecks::Parent_MarioEntry(tests, PARENT_ENTRY::AFTER_WINDOW);
	CKoukuProductChecks::Parent_MarioEntry(tests, PARENT_ENTRY::LAST_TICK);
	CKoukuProductChecks::Parent_MarioEntry(tests, PARENT_ENTRY::LAST_TICK_SINGLE);
	CKoukuProductChecks::Parent_MarioEntry(tests, PARENT_ENTRY::MULTI_WINDOW);

	// 실제 P130처럼 일반 ENTER_AREA의 MARIO_ENTER에 후속을 연결한다.
	// 저장 문서와 배치는 각 room의 복사본에서만 바꾸며, 실제 입장 commit과 종료 경계를 함께 검사한다.
	using ENTRY_FOLLOWUP_CASE = CKoukuProductChecks::ENTRY_FOLLOWUP_CASE;

	for (const auto scenario :
		 {ENTRY_FOLLOWUP_CASE::NORMAL_INSIDE,
		  ENTRY_FOLLOWUP_CASE::NO_CONTACT,
		  ENTRY_FOLLOWUP_CASE::DESTINATION_REJECT,
		  ENTRY_FOLLOWUP_CASE::LAST_TICK_REJECT,
		  ENTRY_FOLLOWUP_CASE::LAST_TICK_DESTINATION_REJECT,
		  ENTRY_FOLLOWUP_CASE::LAST_TICK_SUCCESS,
		  ENTRY_FOLLOWUP_CASE::PARTY_SUCCESS,
		  ENTRY_FOLLOWUP_CASE::SOLO_WAIT,
		  ENTRY_FOLLOWUP_CASE::AUTHORED_TIMEOUT})
	{
		CKoukuProductChecks::Entry_Followup(tests, scenario, false);
		CKoukuProductChecks::Entry_Followup(tests, scenario, true);
	}
	{
		// PATTERNLOGICOUTCOME: an 11th field on MARIO_ENTER is the authored stage 1..4; other kinds keep the fear-only rule.
		namespace fs = std::filesystem;
		vector<wchar_t> buffer(32768u);
		fs::path dataRoot;
		const DWORD configured =
			GetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", buffer.data(), static_cast<DWORD>(buffer.size()));

		if (configured && configured < buffer.size())
		{
			dataRoot = buffer.data();
		}
		else
		{
			GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
			dataRoot = fs::path(buffer.data()).parent_path().parent_path() / L"DataFiles";
		}

		ifstream input(dataRoot / L"Gameplay" / L"Gameplay.bootstrap", std::ios::binary);
		string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

		if (!bytes.empty() && bytes.back() != '\n')
		{
			bytes += '\n';
		}

		const string row =
			"PATTERNLOGICOUTCOME\tENCOUNTER_KOUKUSAYDON_G1\tKOUKUSAYDON_G1_PATTERN_88\tKOUKUSAYDON_G1_PATTERN_88.logic.1\tSUCCESS\t0\t";

		// Replace this fixture's exact outcome ordinal; the saved product may already own it.
		for (auto at = bytes.find(row); at != string::npos; at = bytes.find(row))
		{
			const auto end = bytes.find('\n', at);
			bytes.erase(at, (end == string::npos ? bytes.size() : end + 1u) - at);
		}

		unsigned fixture = 0u;

		uint8_t stage = 255u;
		tests.Require(
			!bytes.empty() && CKoukuProductChecks::Load2(bytes, fixture, row + "MARIO_ENTER\t0\t0\t-\t2\n", stage) &&
				stage == 2u,
			"An 11-field MARIO_ENTER outcome row carries the authored Mario stage");
		tests.Require(
			CKoukuProductChecks::Load2(bytes, fixture, row + "MARIO_ENTER\t0\t0\t-\n", stage) && stage == 0u,
			"A 10-field MARIO_ENTER outcome row keeps the live room counter");
		tests.Require(
			!CKoukuProductChecks::Load2(bytes, fixture, row + "MARIO_ENTER\t0\t0\t-\t5\n", stage) &&
				!CKoukuProductChecks::Load2(bytes, fixture, row + "MARIO_ENTER\t0\t0\t-\t0\n", stage) &&
				!CKoukuProductChecks::Load2(bytes, fixture, row + "INSTANT_DEATH\t0\t0\t-\t2\n", stage),
			"Mario stages outside 1..4 and an 11th field on a non-fear, non-Mario outcome are rejected");
	}
	for (uint8_t stage = 1u; stage <= 4u; ++stage)
	{
		auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
		SERVER_PLAYER player{};
		player.iPlayerId = 930u;
		player.iNetEntityId = 931u;
		player.iCurrentHp = player.iMaximumHp = 100000u;
		player.isCombatReady = true;
		player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;

		const bool entered = room->Enter_MarioFromPattern(player, stage);
		const auto after = player;
		const bool duplicateRejected = !room->Enter_MarioFromPattern(player, stage) &&
									   player.iMarioStage == after.iMarioStage && player.fPositionX == after.fPositionX;

		if (!entered)
		{
			std::cerr << "Mario stage " << unsigned(stage) << ": " << room->Get_Status() << '\n';
		}

		tests.Require(
			entered && duplicateRejected && player.iMarioStage == stage,
			"Enter each published Mario Intro through existing mode/layout setup and reject duplicate entry");
	}
#endif

	{
		const auto* koukuParts = catalog.Find_BossParts("BOSS_KOUKUSAYDON_G1_KOUKU");
		const auto* valtanParts = catalog.Find_BossParts("BOSS_VALTAN");
		const auto* patterns = catalog.Find_BossPatterns("ENCOUNTER_KOUKUSAYDON_G1");
		const auto* sequence = catalog.Find_BossPatternSequence("ENCOUNTER_KOUKUSAYDON_G1");
		const uint32_t productSourceRevision = CKoukuSaydonBrain::Resolve_ProductSourceRevision(catalog);

		/* The Gate 1 Saydon owns every Product pattern; the first one in the
		authored Play All order is the reference occurrence these tests run. */
		const string firstProductId =
			nullptr != sequence && !sequence->PatternIds.empty() ? sequence->PatternIds.front() : string{};

		const auto firstProduct =
			nullptr == patterns ? vector<BOSS_PATTERN_DEFINITION>::const_iterator{}
								: std::ranges::find(*patterns, firstProductId, &BOSS_PATTERN_DEFINITION::strPatternId);
		const size_t firstProductStageCount =
			nullptr != patterns && patterns->end() != firstProduct ? firstProduct->Stages.size() : 0u;
		const uint32_t firstProductLastStage =
			0u == firstProductStageCount ? 0u : static_cast<uint32_t>(firstProductStageCount - 1u);
		string animationStatus;
		const bool exactProduct = 0u != productSourceRevision && nullptr != patterns &&
								  patterns->end() != firstProduct && nullptr != sequence &&
								  "KOUKUSAYDON_G1_PLAY_ALL" == sequence->strSequenceId &&
								  !sequence->PatternIds.empty() && !firstProductId.empty() &&
								  CKoukuSaydonBrain::Validate_AnimationOnlyPattern(*firstProduct, animationStatus);

		tests.Require(
			(nullptr == koukuParts || koukuParts->empty()) && nullptr != valtanParts && !valtanParts->empty(),
			"Admit an unarmoured KoukuSaydon boss while retaining Valtan exact parts");
		tests.Require(exactProduct, "Admit the exact KoukuSaydon Saydon animation-only Product sequence");

		if (exactProduct)
		{
			SERVER_WORLD_ENTITY boss{};
			boss.iNetEntityId = 777u;
			boss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
			boss.eAction = SERVER_ENTITY_ACTION::IDLE;
			boss.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
			boss.strArchetypeId = "BOSS_KOUKUSAYDON_G1_KOUKU";
			boss.strPlacementId = "boss.koukusaydon.g1.kouku";
			boss.iCurrentHp = 1000000u;
			boss.iMaximumHp = 1000000u;
			boss.PinnedDefinitionRevision = catalog.Get_ActiveRevision();
			CKoukuSaydonBrain brain;
			string status;
			const bool began = brain.Begin_Pattern(boss, *firstProduct, catalog.Get_ActiveRevision(), 1u, status);
			vector<string> visitedActions;

			if (began)
			{
				visitedActions.push_back(boss.strActionId);
			}

			KOUKUSAYDON_BRAIN_UPDATE_RESULT terminal = KOUKUSAYDON_BRAIN_UPDATE_RESULT::IDLE;

			for (uint32_t tick = 1u; began && tick < 700u; ++tick)
			{
				const string previousAction = boss.strActionId;
				terminal = brain.Update(boss, catalog, tick, status);

				if (KOUKUSAYDON_BRAIN_UPDATE_RESULT::STAGE_CHANGED == terminal && boss.strActionId != previousAction)
				{
					visitedActions.push_back(boss.strActionId);
				}

				if (KOUKUSAYDON_BRAIN_UPDATE_RESULT::PATTERN_COMPLETED == terminal ||
					KOUKUSAYDON_BRAIN_UPDATE_RESULT::ABORTED_INVALID_DEFINITION == terminal)
				{
					break;
				}
			}

			tests.Require(
				began && firstProductStageCount == visitedActions.size() &&
					KOUKUSAYDON_BRAIN_UPDATE_RESULT::PATTERN_COMPLETED == terminal && boss.strPatternId.empty() &&
					SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == boss.PatternTerminalReceipt.eResult &&
					boss.PatternTerminalReceipt.iPatternSequence == boss.iPatternSequence,
				"Run every stage of the first KoukuSaydon Product on the fixed Server clock");

			BOSS_PATTERN_DEFINITION unsupported = *firstProduct;
			unsupported.Stages.front().Actions.push_back({});

			const bool rejectsAction = !CKoukuSaydonBrain::Validate_AnimationOnlyPattern(unsupported, status);
			unsupported = *firstProduct;
			unsupported.Stages.front().eHitShape = BOSS_PATTERN_HIT_SHAPE::CIRCLE;

			const bool rejectsHit = !CKoukuSaydonBrain::Validate_AnimationOnlyPattern(unsupported, status);
			unsupported = *firstProduct;
			unsupported.Stages.front().eHitActivationKind = BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW;

			const bool rejectsHitWindow = !CKoukuSaydonBrain::Validate_AnimationOnlyPattern(unsupported, status);
			unsupported = *firstProduct;
			unsupported.Stages.front().Motion.eKind = BOSS_PATTERN_STAGE_MOTION_KIND::FORWARD;

			const bool rejectsMotion = !CKoukuSaydonBrain::Validate_AnimationOnlyPattern(unsupported, status);
			unsupported = *firstProduct;
			unsupported.Stages.front().Branches.push_back(
				{BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT, unsupported.Stages[1u].strActionId, {}});

			const bool rejectsBranch = !CKoukuSaydonBrain::Validate_AnimationOnlyPattern(unsupported, status);
			tests.Require(
				rejectsAction && rejectsHit && rejectsHitWindow && rejectsMotion && rejectsBranch,
				"Fail closed on KoukuSaydon action hit motion and non-timeout branch data");

			{
				/* Different boss bodies share one authored Product order. Selection
				must retain that order and each retained pattern's outgoing pause. */
				vector<BOSS_PATTERN_DEFINITION> mixedPatterns(3u, patterns->front());
				mixedPatterns[0].strPatternId = "KOUKUSAYDON_TEST_KOUKU_FIRST";
				mixedPatterns[1].strPatternId = "KOUKUSAYDON_TEST_SAYDON";
				mixedPatterns[2].strPatternId = "KOUKUSAYDON_TEST_KOUKU_LAST";
				mixedPatterns[0].TestBossArchetypeIds = {"BOSS_KOUKUSAYDON_G2_KOUKU"};
				mixedPatterns[1].TestBossArchetypeIds = {"BOSS_KOUKUSAYDON_G1_SAYDON"};
				mixedPatterns[2].TestBossArchetypeIds = {"BOSS_KOUKUSAYDON_G2_KOUKU"};
				BOSS_PATTERN_SEQUENCE_DEFINITION mixedSequence = *sequence;
				mixedSequence.PatternIds = {
					mixedPatterns[0].strPatternId,
					mixedPatterns[1].strPatternId,
					mixedPatterns[2].strPatternId};
				mixedSequence.iExpectedStepCount = 3u;
				mixedSequence.TransitionPursuitTicks = {7u, 19u};
				vector<string> selectedIds;
				vector<uint32_t> selectedTransitions;
				string selectionStatus;
				const bool koukuSelected =
					CKoukuSaydonBrain::Select_AnimationOnlySequence(
						mixedPatterns,
						mixedSequence,
						"BOSS_KOUKUSAYDON_G2_KOUKU",
						selectedIds,
						selectedTransitions,
						selectionStatus) &&
					selectedIds == vector<string>{mixedPatterns[0].strPatternId, mixedPatterns[2].strPatternId} &&
					selectedTransitions == vector<uint32_t>{7u};
				const bool saydonSelected = CKoukuSaydonBrain::Select_AnimationOnlySequence(
												mixedPatterns,
												mixedSequence,
												"BOSS_KOUKUSAYDON_G1_SAYDON",
												selectedIds,
												selectedTransitions,
												selectionStatus) &&
											selectedIds == vector<string>{mixedPatterns[1].strPatternId} &&
											selectedTransitions.empty();
				const bool emptyPreserved = !CKoukuSaydonBrain::Select_AnimationOnlySequence(
												mixedPatterns,
												mixedSequence,
												"BOSS_KOUKUSAYDON_G2_BIG_SAYDON",
												selectedIds,
												selectedTransitions,
												selectionStatus) &&
											!selectionStatus.empty() &&
											selectedIds == vector<string>{mixedPatterns[1].strPatternId} &&
											selectedTransitions.empty();

				tests.Require(
					koukuSelected && saydonSelected && emptyPreserved,
					"Select Play All by boss body in authored order and preserve selection on no compatible Product");
			}

			{
				/* G2 Big Saydon is tuned above the floor. A saved Y must survive
				the same entity build and fixed ticks that consume the world bootstrap. */
				auto heightRoom = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
				const auto* bigPlacement = heightRoom->Find_Placement("boss.koukusaydon.g2.big-saydon");
				const auto* regularPlacement = heightRoom->Find_Placement("boss.koukusaydon.g1.saydon");
				const bool heightFixtureReady = heightRoom->Is_Ready() && nullptr != bigPlacement &&
												nullptr != regularPlacement &&
												heightRoom->m_ServerNavigation.Is_Loaded();

				tests.Require(
					heightFixtureReady,
					"Load the saved Big Saydon height contract placements and navigation");

				if (heightFixtureReady)
				{
					constexpr float authoredHeight = 8.63f;
					WORLD_BOOTSTRAP_PLACEMENT raisedPlacement = *bigPlacement;
					raisedPlacement.fPositionY = authoredHeight;

					auto raisedBoss = make_unique<SERVER_WORLD_ENTITY>();
					SERVER_NAV_POINT bigGround{};
					const bool raisedBuilt =
						heightRoom->m_ServerNavigation.Is_PointWalkableExact(
							raisedPlacement.fPositionX,
							raisedPlacement.fPositionZ) &&
						heightRoom->m_ServerNavigation.Sample_Position(
							raisedPlacement.fPositionX,
							raisedPlacement.fPositionZ,
							bigGround) &&
						heightRoom->Build_WorldEntity(raisedPlacement, heightRoom->m_iNextNetEntityId, *raisedBoss);

					tests.Require(
						raisedBuilt && std::abs(bigGround.y - authoredHeight) > 0.1f &&
							std::abs(raisedBoss->fPositionX - raisedPlacement.fPositionX) < 0.001f &&
							std::abs(raisedBoss->fPositionZ - raisedPlacement.fPositionZ) < 0.001f &&
							std::abs(raisedBoss->fPositionY - authoredHeight) < 0.001f &&
							std::abs(raisedBoss->fSpawnPositionY - authoredHeight) < 0.001f,
						"Keep Big Saydon saved Y 8.63 in current and spawn transforms without shifting walkable XZ");
					bool heightPersisted = raisedBuilt;

					if (raisedBuilt)
					{
						const NET_ENTITY_ID raisedId = raisedBoss->iNetEntityId;
						++heightRoom->m_iNextNetEntityId;
						heightRoom->m_WorldEntities.push_back(std::move(*raisedBoss));

						for (uint32_t tick = 0u; heightPersisted && tick < 90u; ++tick)
						{
							++heightRoom->m_iServerTick;
							heightRoom->Update_WorldEntities(1.f / 30.f);

							const auto live = ranges::find(
								heightRoom->m_WorldEntities.begin(),
								heightRoom->m_WorldEntities.end(),
								raisedId,
								&SERVER_WORLD_ENTITY::iNetEntityId);

							heightPersisted = heightRoom->m_WorldEntities.end() != live &&
											  SERVER_ENTITY_ACTION::IDLE == live->eAction &&
											  live->strPatternId.empty() &&
											  std::abs(live->fPositionY - authoredHeight) < 0.001f &&
											  std::abs(live->fSpawnPositionY - authoredHeight) < 0.001f;
						}
					}

					tests.Require(
						heightPersisted,
						"Keep the spawned Big Saydon authored height through 90 arena fixed ticks");
					WORLD_BOOTSTRAP_PLACEMENT regularRaised = *regularPlacement;
					regularRaised.fPositionY = authoredHeight;

					auto regularBoss = make_unique<SERVER_WORLD_ENTITY>();
					SERVER_NAV_POINT regularGround{};
					const bool regularBuilt =
						heightRoom->m_ServerNavigation.Sample_Position(
							regularRaised.fPositionX,
							regularRaised.fPositionZ,
							regularGround) &&
						heightRoom->Build_WorldEntity(regularRaised, heightRoom->m_iNextNetEntityId, *regularBoss);

					tests.Require(
						regularBuilt && std::abs(regularGround.y - authoredHeight) > 0.1f &&
							std::abs(regularBoss->fPositionY - regularGround.y) < 0.001f &&
							std::abs(regularBoss->fSpawnPositionY - regularGround.y) < 0.001f,
						"Keep ordinary arena bosses on navigation height despite a different authored Y");
				}
			}

			{
				/* Every published gate boss placement is disabled, including Gate 1
				Kouku. Explicitly activate that original actor before testing that
				a test owned by another boss keeps it idle. All-despawn removes
				both disabled-placement actors, while preserving unrelated Esther. */
				auto arenaRoom = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
				const WORLD_BOOTSTRAP_PLACEMENT* gateSaydon = arenaRoom->Find_Placement("boss.koukusaydon.g1.saydon");
				const WORLD_BOOTSTRAP_PLACEMENT* gateKouku = arenaRoom->Find_Placement("boss.koukusaydon.g1.kouku");
				WORLD_BOOTSTRAP_PLACEMENT enabledTemplate{};

				if (gateKouku)
				{
					enabledTemplate = *gateKouku;
				}

				enabledTemplate.isEnabled = true;

				const bool placementsAdmitted =
					arenaRoom->Is_Ready() && nullptr != gateSaydon && nullptr != gateKouku &&
					CKoukuSaydonBrain::Is_ArenaBossPlacement(WORLD_ID::KOUKUSAYDON_ARENA, *gateSaydon) &&
					CKoukuSaydonBrain::Is_ArenaBossPlacement(WORLD_ID::KOUKUSAYDON_ARENA, *gateKouku) &&
					!CKoukuSaydonBrain::Is_ArenaBossPlacement(WORLD_ID::KOUKUSAYDON_ARENA, enabledTemplate) &&
					nullptr == arenaRoom->Find_KoukuSaydonTestBoss() &&
					!CKoukuSaydonBrain::Is_ArenaBossPlacement(WORLD_ID::CHARACTER_SELECT_ARENA, *gateSaydon);

				tests.Require(
					placementsAdmitted,
					"Admit only disabled KoukuSaydon gate boss placements for the arena Debug spawn");

				SERVER_WORLD_ENTITY originalKouku{};
				const bool originalBuilt =
					placementsAdmitted &&
					arenaRoom->Build_WorldEntity(*gateKouku, arenaRoom->m_iNextNetEntityId, originalKouku);

				if (originalBuilt)
				{
					++arenaRoom->m_iNextNetEntityId;
					arenaRoom->m_WorldEntities.push_back(std::move(originalKouku));
				}

				SERVER_WORLD_ENTITY gateEsther{};
				gateEsther.iNetEntityId = arenaRoom->m_iNextNetEntityId++;
				gateEsther.eKind = WORLD_BOOTSTRAP_KIND::NPC;
				gateEsther.strPlacementId = "fixture.kouku.gate.esther";
				gateEsther.isEstherSummon = true;
				gateEsther.iCurrentHp = gateEsther.iMaximumHp = 1u;
				gateEsther.iEstherStrikeMs = 600000u;

				const NET_ENTITY_ID gateEstherId = gateEsther.iNetEntityId;
				arenaRoom->m_WorldEntities.push_back(std::move(gateEsther));

				SERVER_WORLD_ENTITY gateBoss{};
				const bool built =
					originalBuilt && arenaRoom->Build_WorldEntity(*gateSaydon, arenaRoom->m_iNextNetEntityId, gateBoss);
				bool idle = built;
				NET_ENTITY_ID gateId = INVALID_NET_ENTITY_ID;

				if (built)
				{
					gateId = gateBoss.iNetEntityId;
					++arenaRoom->m_iNextNetEntityId;
					arenaRoom->m_WorldEntities.push_back(gateBoss);

					for (uint32_t tick = 0u; idle && tick < 90u; ++tick)
					{
						/* Advance the room clock the way the fixed tick does, so
						the brain sees 90 distinct ticks rather than one. */
						++arenaRoom->m_iServerTick;
						arenaRoom->Update_WorldEntities(1.f / 30.f);

						const auto live = ranges::find(
							arenaRoom->m_WorldEntities.begin(),
							arenaRoom->m_WorldEntities.end(),
							gateId,
							&SERVER_WORLD_ENTITY::iNetEntityId);
						const SERVER_WORLD_ENTITY* testBoss = arenaRoom->Find_KoukuSaydonTestBoss();
						idle = arenaRoom->m_WorldEntities.end() != live && live->strPatternId.empty() &&
							   SERVER_ENTITY_ACTION::IDLE == live->eAction && live->iCurrentHp == live->iMaximumHp &&
							   CKoukuSaydonBrain::Is_ArenaBoss(WORLD_ID::KOUKUSAYDON_ARENA, *live) &&
							   !CKoukuSaydonBrain::Is_GateOneBoss(WORLD_ID::KOUKUSAYDON_ARENA, *live) &&
							   nullptr != testBoss && testBoss->iNetEntityId != gateId;
					}
				}

				tests.Require(
					built && idle,
					"Keep a Debug-activated KoukuSaydon gate boss idle without a brain or pattern");

				/* Match the actual F1 Gate 1 destination in Client Get_DebugGates
				and Server KOUKU_GATES. A farther player-spawn placement would
				miss a collision introduced by snapping the raised boss. */
				arenaRoom->Refresh_PlayerBlockingBodies();
				tests.Require(
					built && std::abs(gateBoss.fPositionX - gateSaydon->fPositionX) < 0.001f &&
						std::abs(gateBoss.fPositionZ - gateSaydon->fPositionZ) < 0.001f &&
						arenaRoom->m_ServerCollisionSystem
							.Is_PlayerPositionClear(-2.45f, 1.32f, 740.37f, INVALID_NET_ENTITY_ID),
					"Keep a raised KoukuSaydon gate boss on its authored XZ so the Gate 1 player position stays clear");

				{
					/* The Debug clown toggle swaps only the replicated madness
					form; the gauge, HP and class stay untouched, and a dead
					player keeps the body its death was authored on. */
					auto formStorage = make_unique<SERVER_PLAYER>();
					SERVER_PLAYER& formPlayer = *formStorage;
					formPlayer.iPlayerId = 321u;
					formPlayer.iNetEntityId = 654u;
					formPlayer.iCurrentHp = formPlayer.iMaximumHp = 100u;
					C2S_DEBUG_SET_MADNESS_FORM formRequest{};
					formRequest.iRequestSequence = 1u;
					formRequest.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
					formRequest.eForm = PLAYER_MADNESS_FORM::CLOWN;

					auto formVerdict = arenaRoom->Apply_DebugMadnessForm(formPlayer, formRequest);
#ifndef _DEBUG
					tests.Require(
						DEBUG_MADNESS_FORM_RESULT::REJECTED_DISABLED == formVerdict.eResult &&
							PLAYER_MADNESS_FORM::NORMAL == formPlayer.eMadnessForm,
						"Release refuses the Debug madness form toggle");
#else
					tests.Require(
						DEBUG_MADNESS_FORM_RESULT::ACCEPTED == formVerdict.eResult &&
							PLAYER_MADNESS_FORM::CLOWN == formVerdict.eActiveForm &&
							PLAYER_MADNESS_FORM::CLOWN == formPlayer.eMadnessForm && 0u == formPlayer.iCurrentMadness &&
							100u == formPlayer.iCurrentHp,
						"Accept the Debug clown form without touching gauge or HP");
					formVerdict = arenaRoom->Apply_DebugMadnessForm(formPlayer, formRequest);
					tests.Require(
						DEBUG_MADNESS_FORM_RESULT::ACCEPTED == formVerdict.eResult,
						"Replay of the same madness form sequence returns the stored verdict");
					formRequest.iRequestSequence = 2u;
					formVerdict = arenaRoom->Apply_DebugMadnessForm(formPlayer, formRequest);
					tests.Require(
						DEBUG_MADNESS_FORM_RESULT::REJECTED_SAME_FORM == formVerdict.eResult &&
							PLAYER_MADNESS_FORM::CLOWN == formPlayer.eMadnessForm,
						"Reject a madness form the player already presents");
					formRequest.iRequestSequence = 3u;
					formRequest.eForm = PLAYER_MADNESS_FORM::NORMAL;
					formPlayer.iCurrentHp = 0u;
					formPlayer.eAction = PLAYER_ACTION_STATE::DEAD;
					formVerdict = arenaRoom->Apply_DebugMadnessForm(formPlayer, formRequest);
					tests.Require(
						DEBUG_MADNESS_FORM_RESULT::REJECTED_PLAYER_STATE == formVerdict.eResult &&
							PLAYER_MADNESS_FORM::CLOWN == formPlayer.eMadnessForm,
						"Reject a madness form change on a dead player");
					formPlayer.iCurrentHp = 100u;
					formPlayer.eAction = PLAYER_ACTION_STATE::NONE;
					formRequest.iRequestSequence = 4u;
					formVerdict = arenaRoom->Apply_DebugMadnessForm(formPlayer, formRequest);
					tests.Require(
						DEBUG_MADNESS_FORM_RESULT::ACCEPTED == formVerdict.eResult &&
							PLAYER_MADNESS_FORM::NORMAL == formPlayer.eMadnessForm,
						"Return the player body through the same Debug toggle");
#endif
				}

#ifdef _DEBUG
				{
					/* The test scope may name the explicitly activated Gate 1 Kouku, but a
					Saydon-body pattern must not play on the Kouku body. */
					C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST saydonRequest{};
					saydonRequest.iRequestSequence = 1u;
					saydonRequest.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
					saydonRequest.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
					saydonRequest.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
					saydonRequest.Scope.strBossPlacementId = "boss.koukusaydon.g1.kouku";
					saydonRequest.Scope.strBossArchetypeId = "BOSS_KOUKUSAYDON_G1_KOUKU";
					saydonRequest.Scope.ExpectedGameplayRevision = arenaRoom->m_GameplayCatalog.Get_ActiveRevision();
					saydonRequest.Scope.iExpectedSourceRevision =
						CKoukuSaydonBrain::Resolve_ProductSourceRevision(arenaRoom->m_GameplayCatalog.Active());
					saydonRequest.strPatternId = firstProductId;
					S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT saydonResult{};
					const KOUKUSAYDON_PATTERN_TEST_RESULT saydonVerdict =
						built && idle ? arenaRoom->Evaluate_KoukuSaydonPatternTest(8102u, saydonRequest, saydonResult)
									  : KOUKUSAYDON_PATTERN_TEST_RESULT::END;

					tests.Require(
						KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_UNSUPPORTED_PATTERN == saydonVerdict &&
							CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE ==
								arenaRoom->m_KoukuSaydonPatternTest.ePhase,
						"Reject a Saydon-body pattern test on the Gate 1 Kouku boss");
				}

				/* Exercise the room dispatch with the original Kouku still first
				in its entity list. Updating that idle actor must never abort an
				accepted occurrence owned by a later, Debug-activated boss. */
				const WORLD_BOOTSTRAP_PLACEMENT* secondKoukuPlacement =
					arenaRoom->Find_Placement("boss.koukusaydon.g3.saydon");
				auto secondKouku = make_unique<SERVER_WORLD_ENTITY>();
				const bool secondBuilt =
					nullptr != secondKoukuPlacement &&
					arenaRoom->Build_WorldEntity(*secondKoukuPlacement, arenaRoom->m_iNextNetEntityId, *secondKouku);
				const NET_ENTITY_ID secondKoukuId = secondKouku->iNetEntityId;
				if (secondBuilt)
				{
					++arenaRoom->m_iNextNetEntityId;
					arenaRoom->m_WorldEntities.push_back(std::move(*secondKouku));
				}
				C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST secondRequest{};
				secondRequest.iRequestSequence = 1u;
				secondRequest.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
				secondRequest.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
				secondRequest.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
				secondRequest.Scope.strBossPlacementId = "boss.koukusaydon.g3.saydon";
				secondRequest.Scope.strBossArchetypeId = "BOSS_KOUKUSAYDON_G3_SAYDON";
				secondRequest.Scope.ExpectedGameplayRevision = arenaRoom->m_GameplayCatalog.Get_ActiveRevision();
				secondRequest.Scope.iExpectedSourceRevision =
					CKoukuSaydonBrain::Resolve_ProductSourceRevision(arenaRoom->m_GameplayCatalog.Active());
				// Product admission now pins the exact Gate and placement as well as the body.
				secondRequest.Scope.strGateId = "GATE3";
				const BOSS_PATTERN_DEFINITION* gateThreePattern = nullptr;
				for (const auto& id : sequence->PatternIds)
				{
					auto found = patterns->begin();

					for (; found != patterns->end(); ++found)
					{
						const auto& pattern = *found;

						if (pattern.strPatternId == id && pattern.strGateId == secondRequest.Scope.strGateId &&
							pattern.strTargetBossPlacementId == secondRequest.Scope.strBossPlacementId)
						{
							break;
						}
					}

					if (found != patterns->end())
					{
						gateThreePattern = &*found;
						break;
					}
				}
				secondRequest.strPatternId = gateThreePattern ? gateThreePattern->strPatternId : string{};
				uint32_t gateThreeCompletionTicks = 30u;
				if (gateThreePattern)
				{
					for (const auto& stage : gateThreePattern->Stages)
					{
						gateThreeCompletionTicks += CKoukuSaydonLogicRuntime::Ticks_FromMs(stage.iDurationMs);
					}
				}
				S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT secondResult{};
				const bool secondQueued =
					secondBuilt && gateThreePattern &&
					KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED ==
						arenaRoom->Evaluate_KoukuSaydonPatternTest(8103u, secondRequest, secondResult);
				bool originalStayedIdle = secondQueued;
				for (uint32_t tick = 0u; originalStayedIdle && tick < gateThreeCompletionTicks; ++tick)
				{
					arenaRoom->Update_WorldEntities(1.f / 30.f);
					++arenaRoom->m_iServerTick;

					const SERVER_WORLD_ENTITY* original = arenaRoom->Find_KoukuSaydonTestBoss();
					originalStayedIdle = nullptr != original && original->strPatternId.empty() &&
										 SERVER_ENTITY_ACTION::IDLE == original->eAction;

					if (CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE ==
						arenaRoom->m_KoukuSaydonPatternTest.ePhase)
					{
						break;
					}
				}
				const SERVER_WORLD_ENTITY* completedKouku = arenaRoom->Find_KoukuSaydonArenaBoss(
					secondRequest.Scope.strBossPlacementId,
					secondRequest.Scope.strBossArchetypeId);
				const auto& lifecycle = arenaRoom->m_PendingKoukuSaydonPatternTestLifecycle;

				const bool completed =
					secondQueued && originalStayedIdle && nullptr != completedKouku &&
					completedKouku->strPatternId.empty() &&
					SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == completedKouku->PatternTerminalReceipt.eResult &&
					CKoukuProductChecks::Has_Lifecycle(secondKoukuId, lifecycle.begin(), lifecycle.end()) &&
					CKoukuProductChecks::Has_Lifecycle2(lifecycle.begin(), lifecycle.end());
				tests.Require(
					completed,
					"Complete a raised Gate 3 Saydon pattern through room ticks while the original Kouku stays idle");

				secondRequest.iRequestSequence = 2u;
				secondRequest.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_ALL;
				secondRequest.strPatternId.clear();
				const bool allQueued =
					completed && KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED ==
									 arenaRoom->Evaluate_KoukuSaydonPatternTest(8103u, secondRequest, secondResult);
				uint32_t stageBeforeDespawn = 0u;
				uint32_t sequenceBeforeDespawn = 0u;
				const uint32_t firstStageTicks =
					gateThreePattern && !gateThreePattern->Stages.empty()
						? CKoukuSaydonLogicRuntime::Ticks_FromMs(gateThreePattern->Stages.front().iDurationMs) + 30u
						: 0u;
				for (uint32_t tick = 0u; allQueued && tick < firstStageTicks; ++tick)
				{
					arenaRoom->Update_WorldEntities(1.f / 30.f);
					++arenaRoom->m_iServerTick;

					const SERVER_WORLD_ENTITY* playing = arenaRoom->Find_KoukuSaydonArenaBoss(
						secondRequest.Scope.strBossPlacementId,
						secondRequest.Scope.strBossArchetypeId);

					if (nullptr != playing)
					{
						stageBeforeDespawn = playing->iPatternStageIndex;
						sequenceBeforeDespawn = playing->iPatternSequence;
					}

					if (stageBeforeDespawn > 0u)
					{
						break;
					}
				}
				const bool runningBeforeDespawn =
					allQueued && stageBeforeDespawn > 0u &&
					CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::ACTIVE == arenaRoom->m_KoukuSaydonPatternTest.ePhase;

				const bool removedActive =
					runningBeforeDespawn && arenaRoom->Despawn_KoukuSaydonArenaDebugEntities() &&
					CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE == arenaRoom->m_KoukuSaydonPatternTest.ePhase &&
					nullptr == arenaRoom->Find_KoukuSaydonArenaBoss(
								   secondRequest.Scope.strBossPlacementId,
								   secondRequest.Scope.strBossArchetypeId) &&
					nullptr == arenaRoom->Find_KoukuSaydonTestBoss() &&
					CKoukuProductChecks::Esther_Removed(arenaRoom, gateEstherId) &&
					CKoukuProductChecks::Has_Lifecycle3(
						secondKoukuId,
						sequenceBeforeDespawn,
						lifecycle.begin(),
						lifecycle.end());
				tests.Require(
					removedActive,
					"Abort the active raised-boss Play All owner and remove disabled gate bosses and end the prior gate Esther summon");
#endif

				const bool reverted = built && idle && arenaRoom->Despawn_KoukuSaydonArenaDebugEntities() &&
									  arenaRoom->m_WorldEntities.end() == ranges::find(
																			  arenaRoom->m_WorldEntities.begin(),
																			  arenaRoom->m_WorldEntities.end(),
																			  gateId,
																			  &SERVER_WORLD_ENTITY::iNetEntityId) &&
									  nullptr == arenaRoom->Find_KoukuSaydonTestBoss() &&
									  CKoukuProductChecks::Esther_Removed(arenaRoom, gateEstherId);

				tests.Require(reverted, "Despawn all Debug-activated gate bosses and end the prior gate Esther summon");
			}

#ifdef _DEBUG
			auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);

			/* Every Product plays on the Saydon body, so the test target is
			the Gate 1 Saydon raised from its disabled placement. */

			/* Use the published room, navigation and patterns through the same
			request -> fixed tick -> factory -> wire admission as Complete Play. */

			CKoukuProductChecks::Exercise_ProductionGaze(tests, patterns, false);
			CKoukuProductChecks::Exercise_ProductionGaze(tests, patterns, true);
			for (const char* patternId : {"KOUKUSAYDON_G1_PATTERN_6", "KOUKUSAYDON_G1_PATTERN_7"})
			{
				auto centeredRoom = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
				auto* centeredBoss = CKoukuProductChecks::Raise_GateSaydon(*centeredRoom);

				if (nullptr == centeredBoss)
				{
					tests.Require(false, "Raise the production Dance/Roulette owner");
					continue;
				}

				SERVER_PLAYER cardPlayer{};
				cardPlayer.iPlayerId = 8197u;
				cardPlayer.iNetEntityId = centeredRoom->m_iNextNetEntityId++;
				cardPlayer.iCurrentHp = cardPlayer.iMaximumHp = 100u;
				centeredRoom->m_Players.emplace(cardPlayer.iPlayerId, cardPlayer);
				centeredRoom->Apply_KoukuGateEntryCard(centeredRoom->m_Players.at(cardPlayer.iPlayerId), *centeredBoss);

				const auto assignedSuit = centeredRoom->m_Players.at(cardPlayer.iPlayerId).eMechanicCardSymbol;
				const auto assignedColor = centeredRoom->m_Players.at(cardPlayer.iPlayerId).eMechanicCardColor;
				const float centerX = centeredBoss->fSpawnPositionX;
				const float centerY = centeredBoss->fSpawnPositionY;
				const float centerZ = centeredBoss->fSpawnPositionZ;
				centeredBoss->fPositionX += 5.f;
				centeredBoss->fPositionZ -= 4.f;
				C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request{};
				request.iRequestSequence = 1u;
				request.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
				request.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
				request.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
				request.Scope.strBossPlacementId = "boss.koukusaydon.g1.saydon";
				request.Scope.strBossArchetypeId = "BOSS_KOUKUSAYDON_G1_SAYDON";
				request.Scope.ExpectedGameplayRevision = centeredRoom->m_GameplayCatalog.Get_ActiveRevision();
				request.Scope.iExpectedSourceRevision =
					CKoukuSaydonBrain::Resolve_ProductSourceRevision(centeredRoom->m_GameplayCatalog.Active());
				request.strPatternId = patternId;
				S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result{};
				const bool queued = KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED ==
									centeredRoom->Evaluate_KoukuSaydonPatternTest(8197u, request, result);

				// Spawn reset commits before the first stage's root motion advances in this tick.
				centeredRoom->Prepare_KoukuTestTick(centeredRoom->m_iServerTick + 1u);

				const bool resetAtStartCommit = centeredBoss->fPositionX == centerX &&
												centeredBoss->fPositionY == centerY &&
												centeredBoss->fPositionZ == centerZ &&
												centeredBoss->iPatternStartTick == centeredRoom->m_iServerTick + 1u;

				centeredRoom->Update_WorldEntities(1.f / 30.f);
				++centeredRoom->m_iServerTick;
				centeredBoss = centeredRoom->Find_KoukuSaydonArenaBoss(
					request.Scope.strBossPlacementId,
					request.Scope.strBossArchetypeId);

				const bool rootStartedAtSpawn =
					centeredBoss &&
					(centeredBoss->PatternStageRootMotion.empty() ||
					 (centeredBoss->bPatternStageRootOriginCaptured && centeredBoss->fPatternStageOriginX == centerX &&
					  centeredBoss->fPatternStageOriginY == centerY && centeredBoss->fPatternStageOriginZ == centerZ));

				tests.Require(
					queued && resetAtStartCommit && rootStartedAtSpawn &&
						centeredBoss->iPatternStartTick == centeredRoom->m_iServerTick &&
						MECHANIC_CARD_SYMBOL::NONE != assignedSuit && MECHANIC_CARD_COLOR::NONE != assignedColor,
					"Reset the production Dance or Roulette boss to spawn before root motion and publish its fixed start clock with an encounter card");
				SERVER_WORLD_ENTITY otherGate{};
				otherGate.strArchetypeId = "BOSS_KOUKUSAYDON_G3_SAYDON";
				centeredRoom->Apply_KoukuGateEntryCard(centeredRoom->m_Players.at(cardPlayer.iPlayerId), otherGate);
				centeredRoom->Despawn_KoukuSaydonArenaDebugEntities();
				centeredRoom->Update_KoukuPlayerModes(2u);

				const auto& cleared = centeredRoom->m_Players.at(cardPlayer.iPlayerId);
				tests.Require(
					MECHANIC_CARD_SYMBOL::NONE == cleared.eMechanicCardSymbol &&
						MECHANIC_CARD_COLOR::NONE == cleared.eMechanicCardColor,
					"Remove the assigned suit and color when the Gate 1 Saydon owner leaves");
			}

			SERVER_WORLD_ENTITY* liveBoss = CKoukuProductChecks::Raise_GateSaydon(*room);
			C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST selected{};
			selected.iRequestSequence = 2u;
			selected.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
			selected.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
			selected.Scope.strGateId = "GATE1";
			selected.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
			selected.Scope.strBossPlacementId = "boss.koukusaydon.g1.saydon";
			selected.Scope.strBossArchetypeId = "BOSS_KOUKUSAYDON_G1_SAYDON";
			selected.Scope.ExpectedGameplayRevision = room->m_GameplayCatalog.Get_ActiveRevision();
			selected.Scope.iExpectedSourceRevision =
				CKoukuSaydonBrain::Resolve_ProductSourceRevision(room->m_GameplayCatalog.Active());
			selected.strPatternId = firstProductId;

			S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT rejected{};
			auto wrongScope = selected;
			wrongScope.iRequestSequence = 1u;
			wrongScope.Scope.strBossPlacementId = "boss.valtan.center";
			const bool exactScopeRejected =
				room->Is_Ready() && nullptr != liveBoss &&
				KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_SCOPE_MISMATCH ==
					room->Evaluate_KoukuSaydonPatternTest(8101u, wrongScope, rejected) &&
				CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE == room->m_KoukuSaydonPatternTest.ePhase &&
				room->m_PendingKoukuSaydonPatternTestLifecycle.empty();

			auto wrongGameplayRevision = selected;
			wrongGameplayRevision.iRequestSequence = 1u;
			wrongGameplayRevision.Scope.ExpectedGameplayRevision.Bytes.front() ^= 0xffu;
			const bool gameplayRevisionRejected =
				exactScopeRejected &&
				KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_REVISION_MISMATCH ==
					room->Evaluate_KoukuSaydonPatternTest(8101u, wrongGameplayRevision, rejected) &&
				rejected.eResult == KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_REVISION_MISMATCH &&
				rejected.Scope.ExpectedGameplayRevision == wrongGameplayRevision.Scope.ExpectedGameplayRevision &&
				rejected.PinnedGameplayRevision == selected.Scope.ExpectedGameplayRevision &&
				rejected.iPinnedSourceRevision == selected.Scope.iExpectedSourceRevision &&
				0u == rejected.iRoomTestEpoch && INVALID_NET_ENTITY_ID == rejected.iBossNetEntityId &&
				rejected.strResolvedPatternId.empty() &&
				CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE == room->m_KoukuSaydonPatternTest.ePhase &&
				room->m_PendingKoukuSaydonPatternTestLifecycle.empty();

			auto wrongSourceRevision = selected;
			wrongSourceRevision.iRequestSequence = 1u;
			wrongSourceRevision.Scope.iExpectedSourceRevision =
				(numeric_limits<uint32_t>::max)() == selected.Scope.iExpectedSourceRevision
					? selected.Scope.iExpectedSourceRevision - 1u
					: selected.Scope.iExpectedSourceRevision + 1u;
			const bool sourceRevisionRejected =
				gameplayRevisionRejected &&
				KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_SOURCE_REVISION_MISMATCH ==
					room->Evaluate_KoukuSaydonPatternTest(8101u, wrongSourceRevision, rejected) &&
				rejected.eResult == KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_SOURCE_REVISION_MISMATCH &&
				rejected.Scope.iExpectedSourceRevision == wrongSourceRevision.Scope.iExpectedSourceRevision &&
				rejected.PinnedGameplayRevision == selected.Scope.ExpectedGameplayRevision &&
				rejected.iPinnedSourceRevision == selected.Scope.iExpectedSourceRevision &&
				0u == rejected.iRoomTestEpoch && INVALID_NET_ENTITY_ID == rejected.iBossNetEntityId &&
				rejected.strResolvedPatternId.empty() &&
				CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE == room->m_KoukuSaydonPatternTest.ePhase &&
				room->m_PendingKoukuSaydonPatternTestLifecycle.empty();

			S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT selectedResult{};
			const bool selectedQueued =
				sourceRevisionRejected &&
				KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED ==
					room->Evaluate_KoukuSaydonPatternTest(8101u, selected, selectedResult) &&
				selectedResult.Scope.eWorldId == selected.Scope.eWorldId &&
				selectedResult.Scope.strEncounterId == selected.Scope.strEncounterId &&
				selectedResult.Scope.strBossPlacementId == selected.Scope.strBossPlacementId &&
				selectedResult.Scope.strBossArchetypeId == selected.Scope.strBossArchetypeId &&
				selectedResult.Scope.ExpectedGameplayRevision == selected.Scope.ExpectedGameplayRevision &&
				selectedResult.Scope.iExpectedSourceRevision == selected.Scope.iExpectedSourceRevision &&
				selectedResult.PinnedGameplayRevision == selected.Scope.ExpectedGameplayRevision &&
				selectedResult.iPinnedSourceRevision == selected.Scope.iExpectedSourceRevision &&
				firstProductId == selectedResult.strResolvedPatternId &&
				1u == room->m_PendingKoukuSaydonPatternTestLifecycle.size() &&
				KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING ==
					room->m_PendingKoukuSaydonPatternTestLifecycle.front().Message.eState;

			bool runtimeAdvanced = selectedQueued;
			for (uint32_t tick = 1u; runtimeAdvanced && tick < 700u; ++tick)
			{
				// The room prepares all due members before any per-boss update.
				room->Prepare_KoukuTestTick(tick);
				runtimeAdvanced = room->Update_KoukuSaydonBoss(*liveBoss, tick);
				room->m_iServerTick = tick;

				if (CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE == room->m_KoukuSaydonPatternTest.ePhase)
				{
					break;
				}
			}
			vector<uint32_t> liveStageIndices;
			size_t patternCompletedCount = 0u;
			size_t completedCount = 0u;
			bool exactLifecycleIdentity = selectedQueued;
			uint32_t occurrenceSequence = 0u;
			for (const auto& targeted : room->m_PendingKoukuSaydonPatternTestLifecycle)
			{
				const auto& lifecycle = targeted.Message;
				exactLifecycleIdentity =
					exactLifecycleIdentity && 8101u == targeted.iSessionId &&
					selected.iRequestSequence == lifecycle.iRequestSequence &&
					selected.eOperation == lifecycle.eOperation &&
					selected.Scope.eWorldId == lifecycle.Scope.eWorldId &&
					selected.Scope.strEncounterId == lifecycle.Scope.strEncounterId &&
					selected.Scope.strBossPlacementId == lifecycle.Scope.strBossPlacementId &&
					selected.Scope.strBossArchetypeId == lifecycle.Scope.strBossArchetypeId &&
					selected.Scope.ExpectedGameplayRevision == lifecycle.Scope.ExpectedGameplayRevision &&
					selected.Scope.ExpectedGameplayRevision == lifecycle.PinnedGameplayRevision &&
					selected.Scope.iExpectedSourceRevision == lifecycle.Scope.iExpectedSourceRevision &&
					selected.Scope.iExpectedSourceRevision == lifecycle.iPinnedSourceRevision &&
					firstProductId == lifecycle.strPatternId;

				if (KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE == lifecycle.eState)
				{
					liveStageIndices.push_back(lifecycle.iStageIndex);

					if (0u == occurrenceSequence)
					{
						occurrenceSequence = lifecycle.iPatternSequence;
					}

					exactLifecycleIdentity = exactLifecycleIdentity && occurrenceSequence == lifecycle.iPatternSequence;
				}
				else if (KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PATTERN_COMPLETED == lifecycle.eState)
				{
					++patternCompletedCount;
					exactLifecycleIdentity = exactLifecycleIdentity &&
											 occurrenceSequence == lifecycle.iPatternSequence &&
											 firstProductLastStage == lifecycle.iStageIndex;
				}
				else if (KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED == lifecycle.eState)
				{
					++completedCount;
					// PATTERN_COMPLETED above carries the last stage; COMPLETED closes the run.
					exactLifecycleIdentity = exactLifecycleIdentity &&
											 occurrenceSequence == lifecycle.iPatternSequence &&
											 0u == lifecycle.iStageIndex && lifecycle.strMemberId.empty();
				}
			}
			vector<uint32_t> expectedLiveStages;
			for (uint32_t stage = 0u; stage < firstProductStageCount; ++stage)
			{
				expectedLiveStages.push_back(stage);
			}
			tests.Require(
				runtimeAdvanced && exactLifecycleIdentity && 0u != occurrenceSequence &&
					expectedLiveStages == liveStageIndices && 1u == patternCompletedCount && 1u == completedCount &&
					CGameRoom::KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE == room->m_KoukuSaydonPatternTest.ePhase &&
					liveBoss->strPatternId.empty() && SERVER_ENTITY_ACTION::IDLE == liveBoss->eAction,
				"Publish exact KoukuSaydon Pending Active stage Live and terminal lifecycle edges");

			S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT duplicateResult{};
			const size_t lifecycleCountBeforeStaleRequest = room->m_PendingKoukuSaydonPatternTestLifecycle.size();
			auto staleSourceIdentity = selected;
			staleSourceIdentity.Scope.iExpectedSourceRevision = wrongSourceRevision.Scope.iExpectedSourceRevision;
			S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT staleSourceResult{};
			const bool staleSourceRejected =
				KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_STALE_REQUEST ==
					room->Evaluate_KoukuSaydonPatternTest(8101u, staleSourceIdentity, staleSourceResult) &&
				KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_STALE_REQUEST == staleSourceResult.eResult &&
				lifecycleCountBeforeStaleRequest == room->m_PendingKoukuSaydonPatternTestLifecycle.size();
			const bool duplicateReconciled =
				staleSourceRejected &&
				KOUKUSAYDON_PATTERN_TEST_RESULT::DUPLICATE_IGNORED ==
					room->Evaluate_KoukuSaydonPatternTest(8101u, selected, duplicateResult) &&
				duplicateResult.Scope.ExpectedGameplayRevision == selected.Scope.ExpectedGameplayRevision &&
				duplicateResult.Scope.iExpectedSourceRevision == selected.Scope.iExpectedSourceRevision &&
				duplicateResult.PinnedGameplayRevision == selected.Scope.ExpectedGameplayRevision &&
				duplicateResult.iPinnedSourceRevision == selected.Scope.iExpectedSourceRevision &&
				occurrenceSequence == duplicateResult.iPatternSequence &&
				// Duplicate verdicts reconcile to the last run-terminal lifecycle edge.
				0u == duplicateResult.iStageIndex;

			auto playAll = selected;
			playAll.iRequestSequence = 3u;
			playAll.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_ALL;
			playAll.strPatternId.clear();
			S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT playAllResult{};
			vector<string> expectedGateOneOrder;
			vector<uint32_t> expectedGateOneTransitions;
			vector<size_t> expectedGateOneIndices;
			for (size_t index = 0; index < sequence->PatternIds.size(); ++index)
			{
				auto definition = patterns->begin();

				for (; definition != patterns->end(); ++definition)
				{
					const auto& pattern = *definition;

					if (pattern.strPatternId == sequence->PatternIds[index])
					{
						break;
					}
				}

				if (definition != patterns->end() && definition->strGateId == playAll.Scope.strGateId &&
					definition->strTargetBossPlacementId == playAll.Scope.strBossPlacementId)
				{
					expectedGateOneOrder.push_back(definition->strPatternId);
					expectedGateOneIndices.push_back(index);
				}
			}
			// Only selected adjacent occurrences have a transition; the final one has none.
			for (size_t index = 0; index + 1 < expectedGateOneIndices.size(); ++index)
			{
				expectedGateOneTransitions.push_back(sequence->TransitionPursuitTicks[expectedGateOneIndices[index]]);
			}
			const bool playAllQueued =
				duplicateReconciled && !expectedGateOneOrder.empty() &&
				KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED ==
					room->Evaluate_KoukuSaydonPatternTest(8101u, playAll, playAllResult) &&
				expectedGateOneOrder == room->m_KoukuSaydonPatternTest.Members.front().PatternIds &&
				expectedGateOneTransitions == room->m_KoukuSaydonPatternTest.Members.front().TransitionTicks &&
				playAllResult.Scope.ExpectedGameplayRevision == playAll.Scope.ExpectedGameplayRevision &&
				playAllResult.Scope.iExpectedSourceRevision == playAll.Scope.iExpectedSourceRevision &&
				playAllResult.PinnedGameplayRevision == playAll.Scope.ExpectedGameplayRevision &&
				playAllResult.iPinnedSourceRevision == playAll.Scope.iExpectedSourceRevision &&
				expectedGateOneOrder.front() == playAllResult.strResolvedPatternId;
			tests.Require(
				exactScopeRejected && gameplayRevisionRejected && sourceRevisionRejected && staleSourceRejected &&
					selectedQueued && duplicateReconciled && playAllQueued,
				"Scope Play Selected retries and Play All consume only the Server Product sequence");

			/* Evaluate stages PENDING locally, while Handle sends the result frame
			   immediately. The room can only flush PENDING/ACTIVE after the fixed
			   world update, so the real reliable session FIFO must expose the verdict
			   before either lifecycle edge. */
			constexpr SESSION_ID FIFO_SESSION = 8102u;
			auto fifoRoom = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
			auto fifoSession = std::make_shared<CClientSession>(
				FIFO_SESSION,
				INVALID_SOCKET,
				CClientSession::FRAME_HANDLER{},
				CClientSession::CLOSED_HANDLER{});
			fifoSession->m_isSendRunning.store(true);
			fifoRoom->m_Sessions.emplace(FIFO_SESSION, fifoSession);
			(void)CKoukuProductChecks::Raise_GateSaydon(*fifoRoom);
			auto fifoRequest = selected;
			fifoRequest.iRequestSequence = 1u;
			fifoRequest.Scope.ExpectedGameplayRevision = fifoRoom->m_GameplayCatalog.Get_ActiveRevision();
			fifoRequest.Scope.iExpectedSourceRevision =
				CKoukuSaydonBrain::Resolve_ProductSourceRevision(fifoRoom->m_GameplayCatalog.Active());
			fifoRoom->Handle_KoukuSaydonPatternTest(FIFO_SESSION, fifoRequest);
			fifoRoom->Tick(1.f / 30.f);

			// CServerGameplayContractRunner::Run_KoukuProduct에서 시험 세션의 큐에서 꺼낸 쿠크 응답과 생명주기 사건을 수신 순서대로 보유한다. isResult로 읽을 메시지를 고른다.
			struct KOUKU_FIFO_EDGE final
			{
				bool isResult = false;
				S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT Result{};
				S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE Lifecycle{};
			};

			vector<KOUKU_FIFO_EDGE> fifoEdges;
			for (const auto& outbound : fifoSession->m_OutboundFrames)
			{
				if (PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT != outbound.ePacketType &&
					PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE != outbound.ePacketType)
				{
					continue;
				}

				PACKET_HEADER header{};

				if (!Read_Packet_Header(outbound.Bytes, header) || outbound.Bytes.size() < PACKET_HEADER_BYTES)
				{
					continue;
				}

				CPacketReader reader{span<const uint8_t>(
					outbound.Bytes.data() + PACKET_HEADER_BYTES,
					outbound.Bytes.size() - PACKET_HEADER_BYTES)};
				KOUKU_FIFO_EDGE edge{};

				if (PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT == header.ePacketType)
				{
					edge.isResult = Read_Message(reader, edge.Result) && 0u == reader.Get_RemainingSize();

					if (edge.isResult)
					{
						fifoEdges.push_back(std::move(edge));
					}
				}
				else if (
					PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE == header.ePacketType &&
					Read_Message(reader, edge.Lifecycle) && 0u == reader.Get_RemainingSize())
				{
					fifoEdges.push_back(std::move(edge));
				}
			}
			const bool resultBeforeLifecycle =
				fifoRoom->Is_Ready() && 3u == fifoEdges.size() && fifoEdges[0u].isResult &&
				KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED == fifoEdges[0u].Result.eResult && !fifoEdges[1u].isResult &&
				KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING == fifoEdges[1u].Lifecycle.eState &&
				!fifoEdges[2u].isResult &&
				KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE == fifoEdges[2u].Lifecycle.eState &&
				0u == fifoEdges[2u].Lifecycle.iStageIndex && firstProductId == fifoEdges[2u].Lifecycle.strPatternId &&
				fifoRequest.iRequestSequence == fifoEdges[0u].Result.iRequestSequence &&
				fifoEdges[0u].Result.iRequestSequence == fifoEdges[1u].Lifecycle.iRequestSequence &&
				fifoEdges[0u].Result.iRequestSequence == fifoEdges[2u].Lifecycle.iRequestSequence;
			const bool fifoExactRevisionEcho =
				resultBeforeLifecycle &&
				fifoRequest.Scope.ExpectedGameplayRevision == fifoEdges[0u].Result.Scope.ExpectedGameplayRevision &&
				fifoRequest.Scope.ExpectedGameplayRevision == fifoEdges[0u].Result.PinnedGameplayRevision &&
				fifoRequest.Scope.iExpectedSourceRevision == fifoEdges[0u].Result.Scope.iExpectedSourceRevision &&
				fifoRequest.Scope.iExpectedSourceRevision == fifoEdges[0u].Result.iPinnedSourceRevision &&
				fifoRequest.Scope.ExpectedGameplayRevision == fifoEdges[1u].Lifecycle.Scope.ExpectedGameplayRevision &&
				fifoRequest.Scope.ExpectedGameplayRevision == fifoEdges[1u].Lifecycle.PinnedGameplayRevision &&
				fifoRequest.Scope.iExpectedSourceRevision == fifoEdges[1u].Lifecycle.Scope.iExpectedSourceRevision &&
				fifoRequest.Scope.iExpectedSourceRevision == fifoEdges[1u].Lifecycle.iPinnedSourceRevision &&
				fifoRequest.Scope.ExpectedGameplayRevision == fifoEdges[2u].Lifecycle.Scope.ExpectedGameplayRevision &&
				fifoRequest.Scope.ExpectedGameplayRevision == fifoEdges[2u].Lifecycle.PinnedGameplayRevision &&
				fifoRequest.Scope.iExpectedSourceRevision == fifoEdges[2u].Lifecycle.Scope.iExpectedSourceRevision &&
				fifoRequest.Scope.iExpectedSourceRevision == fifoEdges[2u].Lifecycle.iPinnedSourceRevision;
			tests.Require(
				resultBeforeLifecycle,
				"Send KoukuSaydon QUEUED result before PENDING and first Active Live edge");
			tests.Require(
				fifoExactRevisionEcho,
				"Echo exact KoukuSaydon gameplay and Product source pins on every FIFO edge");
			fifoSession->Request_Close();
#endif
		}
	}
}

// 검사 호출 · CServerGameplayContractRunner::Run_KoukuDraft, CServerGameplayContractRunner::Run_KoukuProduct
void CServerGameplayContractRunner::Run_KoukuDraftContracts(TESTS& tests, CGameplayCatalog& catalog)
{
	{
		KOUKU_RAID_GATE_DEFINITION flow;
		flow.Entries.resize(6u);
		flow.EntryGroups.push_back({"normal", 0u, 2u, 130u, false});
		flow.EntryGroups.push_back({"mechanic", 3u, 3u, nullopt, false});
		flow.EntryGroups.push_back({"final", 4u, 5u, 0u, false});
		tests.Require(
			flow.Resolve_NextCompletedEntry(0u, 600000u, 600000u, 160u) == 1u &&
				flow.Resolve_NextCompletedEntry(2u, 487501u, 600000u, 160u) == 0u,
			"HP normal group advances and repeats above its exact threshold");
		tests.Require(
			flow.Resolve_NextCompletedEntry(0u, 487500u, 600000u, 160u) == 3u &&
				flow.Resolve_NextCompletedEntry(3u, 100000u, 600000u, 160u) == 4u,
			"HP threshold enters its mechanic once after a completed pattern");
		flow.EntryGroups[0].bTransitionAtGroupEnd = true;
		tests.Require(
			flow.Resolve_NextCompletedEntry(0u, 1u, 600000u, 160u) == 1u &&
				flow.Resolve_NextCompletedEntry(2u, 1u, 600000u, 160u) == 3u,
			"Authored group-end boundary finishes the remaining normal patterns");
		tests.Require(
			flow.Resolve_NextCompletedEntry(5u, 1u, 600000u, 160u) == 4u &&
				flow.Resolve_NextCompletedEntry(5u, 0u, 600000u, 160u) == 6u &&
				flow.Resolve_NextCompletedEntry(9u, 0u, 0u, 0u) == 6u,
			"Final HP group repeats until death and bounds invalid cursors");
		flow.Entries.resize(10u);
		flow.EntryGroups = {
			{"normal130", 0u, 1u, 130u, false},
			{"mechanic130", 2u, 2u, nullopt, false},
			{"normal110", 3u, 4u, 110u, true},
			{"mechanic110", 5u, 5u, nullopt, false},
			{"normal85", 6u, 7u, 85u, false},
			{"mechanic85", 8u, 8u, nullopt, false},
			{"final", 9u, 9u, 0u, false}};
		tests.Require(
			flow.Resolve_ReadyEntry(0u, 375000u, 600000u, 160u) == 2u &&
				flow.Resolve_NextCompletedEntry(2u, 375000u, 600000u, 160u) == 5u &&
				flow.Resolve_NextCompletedEntry(2u, 262500u, 600000u, 160u) == 5u &&
				flow.Resolve_NextCompletedEntry(5u, 262500u, 600000u, 160u) == 8u &&
				flow.Resolve_NextCompletedEntry(8u, 262500u, 600000u, 160u) == 9u,
			"Crossing multiple HP thresholds skips unstarted normal groups and preserves each mechanic in order");
		tests.Require(
			flow.Resolve_NextCompletedEntry(3u, 262500u, 600000u, 160u) == 4u &&
				flow.Resolve_NextCompletedEntry(4u, 262500u, 600000u, 160u) == 5u,
			"Already running group-end repeats finish their remaining patterns before the mechanic");
	}
	{
		namespace fs = std::filesystem;
		vector<wchar_t> buffer(32768u);
		fs::path dataRoot;
		const DWORD configured =
			GetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", buffer.data(), static_cast<DWORD>(buffer.size()));

		if (configured && configured < buffer.size())
		{
			dataRoot = buffer.data();
		}
		else
		{
			GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
			dataRoot = fs::path(buffer.data()).parent_path().parent_path() / L"DataFiles";
		}

		ifstream input(dataRoot / L"Gameplay" / L"Gameplay.bootstrap", std::ios::binary);
		string rows, allKoukuRows, line;

		// One selected test carries only its dependencies. P1's real stagger
		// success references P4; the complete published product is a different contract.
		const set<string> selectedIds{"KOUKUSAYDON_G1_PATTERN_1", "KOUKUSAYDON_G1_PATTERN_4"};
		const auto* patterns = catalog.Find_BossPatterns("ENCOUNTER_KOUKUSAYDON_G1");

		while (std::getline(input, line))
		{
			if (!line.empty() && line.back() == '\r')
			{
				line.pop_back();
			}

			const auto tab = line.find('\t'), next = line.find('\t', tab + 1u);

			if (tab == string::npos)
			{
				continue;
			}

			const auto kind = line.substr(0u, tab), owner = line.substr(tab + 1u, next - tab - 1u);
			bool keep = owner == "ENCOUNTER_KOUKUSAYDON_G1" &&
						(kind.starts_with("PATTERN") || kind == "KOUKUMADNESS" ||
						 kind == "KOUKUSAYDONPRODUCTREVISION" || kind == "ENCOUNTERINTRO");

			if (kind == "RAIDGATE" || kind == "RAIDFLOWSTEP" || kind == "RAIDFLOWGROUP" || kind == "RAIDARRIVAL" ||
				kind == "RAIDBINGOSPECIAL")
			{
				keep = true;
			}

			if (kind == "PATTERNTARGET" && patterns)
			{
				keep = (std::ranges::find(*patterns, owner, &BOSS_PATTERN_DEFINITION::strPatternId) != patterns->end());
			}

			if (kind == "PATTERNBUNDLE" || kind == "PATTERNBUNDLEMEMBER")
			{
				const auto* bundle = catalog.Find_BossPatternBundle(owner);
				keep = bundle && bundle->strEncounterId == "ENCOUNTER_KOUKUSAYDON_G1";
			}

			if (keep)
			{
				allKoukuRows += line + "\n";
			}

			bool selected =
				owner == "ENCOUNTER_KOUKUSAYDON_G1" && (kind == "KOUKUMADNESS" || kind == "KOUKUSAYDONPRODUCTREVISION");

			if (owner == "ENCOUNTER_KOUKUSAYDON_G1" && kind.starts_with("PATTERN") && next != string::npos)
			{
				const auto third = line.find('\t', next + 1u);
				selected = selectedIds.contains(line.substr(next + 1u, third - next - 1u));
			}

			if (kind == "PATTERNTARGET")
			{
				selected = selectedIds.contains(owner);
			}

			if (selected)
			{
				rows += line + "\n";
			}
		}

		rows +=
			"PATTERNSEQUENCE\tENCOUNTER_KOUKUSAYDON_G1\tKOUKUSAYDON_G1_PLAY_ALL\tORDERED_ONCE_THEN_IDLE\t100\t2\n"
			"PATTERNSEQUENCESTEP\tENCOUNTER_KOUKUSAYDON_G1\tKOUKUSAYDON_G1_PLAY_ALL\t0\tKOUKUSAYDON_G1_PATTERN_1\t100\n"
			"PATTERNSEQUENCESTEP\tENCOUNTER_KOUKUSAYDON_G1\tKOUKUSAYDON_G1_PLAY_ALL\t1\tKOUKUSAYDON_G1_PATTERN_4\t0\n";

		const DWORD candidateLength =
			GetEnvironmentVariableW(L"LOSTARK_KOUKU_DRAFT_TEST_ROWS", buffer.data(), static_cast<DWORD>(buffer.size()));

		if (candidateLength && candidateLength < buffer.size())
		{
			ifstream candidate(fs::path(buffer.data()), std::ios::binary);
			rows.assign(std::istreambuf_iterator<char>(candidate), std::istreambuf_iterator<char>());
			tests.Require(!rows.empty(), "Read the actual prepared memory draft candidate for native admission");
		}

		const auto directory =
			fs::temp_directory_path() / (L"LostArkDraftContract-" + std::to_wstring(GetCurrentProcessId()));
		error_code error;
		fs::create_directories(directory, error);

		const auto path = directory / L"Draft.rows";
		string status;

		GameplayDataRevision rowsHash;
		CGameplayCatalog draft;
		const bool admitted = CKoukuProductChecks::Hash_Rows(path, error, status, rows, rowsHash) &&
							  draft.Load_DraftKoukuProduct(catalog, rows, rowsHash);

		if (!admitted)
		{
			std::cout << "[DraftAdmission] " << draft.Get_Status() << '\n';
		}

		tests.Require(
			admitted && draft.Has_SameNonKoukuGameplay(catalog) &&
				draft.Get_ActiveRevision() == catalog.Get_ActiveRevision(),
			"Memory draft reparses only Kouku rows against the active player/boss balance without replacing its gameplay identity");

		if (admitted)
		{
			const auto originalSource = CKoukuSaydonBrain::Resolve_ProductSourceRevision(draft);

			if (allKoukuRows.size() > MAX_KOUKUSAYDON_DRAFT_BYTES)
			{
				GameplayDataRevision productRowsHash;
				tests.Require(
					CKoukuProductChecks::Hash_Rows(path, error, status, allKoukuRows, productRowsHash) &&
						!draft.Load_DraftKoukuProduct(catalog, allKoukuRows, productRowsHash) &&
						draft.Has_SameNonKoukuGameplay(catalog) &&
						CKoukuSaydonBrain::Resolve_ProductSourceRevision(draft) == originalSource,
					"A complete product above 16 MiB rejects as a single draft and preserves the admitted selection");
			}

			const auto madnessStart = rows.find("KOUKUMADNESS\t");
			const auto madnessEnd = rows.find('\n', madnessStart);
			tests.Require(
				madnessStart != string::npos && madnessEnd != string::npos,
				"Resolve actual Madness bootstrap row for admission variants");

			if (madnessStart != string::npos && madnessEnd != string::npos)
			{

				CKoukuProductChecks::Validate_Madness(
					rows,
					madnessStart,
					madnessEnd,
					path,
					error,
					status,
					catalog,
					tests,
					"",
					true);
				CKoukuProductChecks::Validate_Madness(
					rows,
					madnessStart,
					madnessEnd,
					path,
					error,
					status,
					catalog,
					tests,
					"\t123\t10\t250\t2.5\t10\t350\t4\t1000",
					true);
				CKoukuProductChecks::Validate_Madness(
					rows,
					madnessStart,
					madnessEnd,
					path,
					error,
					status,
					catalog,
					tests,
					"\t123\t10\t250\t2.5\t10\t350\t4",
					false);
				CKoukuProductChecks::Validate_Madness(
					rows,
					madnessStart,
					madnessEnd,
					path,
					error,
					status,
					catalog,
					tests,
					"\t123\t10\t250\t2.5\t10\t350\t4\t1000\t0",
					false);
				CKoukuProductChecks::Validate_Madness(
					rows,
					madnessStart,
					madnessEnd,
					path,
					error,
					status,
					catalog,
					tests,
					"\t123\t10\t250\tnan\t10\t350\t4\t1000",
					false);
				CKoukuProductChecks::Validate_Madness(
					rows,
					madnessStart,
					madnessEnd,
					path,
					error,
					status,
					catalog,
					tests,
					"\t10001\t10\t250\t2\t10\t350\t4\t1000",
					false);
			}

			auto wrongHash = rowsHash;
			wrongHash.Bytes.front() ^= 1u;

			const string wrongDomain = rows + "PLAYER\tnot.a.kouku.row\n";
			GameplayDataRevision wrongDomainHash;
			const bool rejectedChecksum = !draft.Load_DraftKoukuProduct(catalog, rows, wrongHash);
			const bool rejectedDomain =
				CKoukuProductChecks::Hash_Rows(path, error, status, wrongDomain, wrongDomainHash) &&
				!draft.Load_DraftKoukuProduct(catalog, wrongDomain, wrongDomainHash);

			tests.Require(
				rejectedChecksum && rejectedDomain &&
					CKoukuSaydonBrain::Resolve_ProductSourceRevision(draft) == originalSource &&
					draft.Has_SameNonKoukuGameplay(catalog),
				"Incorrect checksum and out-of-domain rows reject transactionally and preserve the previous draft generation");

			if (const auto* gate = draft.Find_KoukuRaidGate("GATE1");
				gate && !gate->Entries.empty() && gate->strLoopStartEntryId.empty())
			{
				istringstream inputGroups(rows);
				string baseRows, row;

				while (std::getline(inputGroups, row))
				{
					if (!row.starts_with("RAIDFLOWGROUP\tGATE1\t"))
					{
						baseRows += row + "\n";
					}
				}

				const string prefix =
					"RAIDFLOWGROUP\tGATE1\t0\tcontract.hp.group\t" + gate->Entries.front().strEntryId + "\t";
				const string validRows = baseRows + prefix + gate->Entries.back().strEntryId + "\t130\tPATTERN_END\n";
				GameplayDataRevision groupHash;
				CGameplayCatalog grouped;
				const bool groupsAdmitted = CKoukuProductChecks::Hash_Rows(path, error, status, validRows, groupHash) &&
											grouped.Load_DraftKoukuProduct(catalog, validRows, groupHash);
				const auto* loaded = groupsAdmitted ? grouped.Find_KoukuRaidGate("GATE1") : nullptr;
				// HP 구간의 시작·종료를 저장한 행 ID로 다시 찾는다.
				// 현재 배열 위치로만 연결하면 흐름 행을 옮겼을 때 다른 구간을 가리킬 수 있다.
				tests.Require(
					loaded && loaded->EntryGroups.size() == 1u && loaded->EntryGroups.front().iFirstEntry == 0u &&
						loaded->EntryGroups.front().iLastEntry + 1u == loaded->Entries.size() &&
						loaded->EntryGroups.front().RepeatUntilHealthBars == 130u,
					"Native catalog resolves HP group stable endpoints against saved flow rows");

				const string invalidRows = baseRows + prefix + "missing.entry\t130\tPATTERN_END\n";
				const bool groupsRejected =
					CKoukuProductChecks::Hash_Rows(path, error, status, invalidRows, groupHash) &&
					!grouped.Load_DraftKoukuProduct(catalog, invalidRows, groupHash);

				loaded = grouped.Find_KoukuRaidGate("GATE1");
				tests.Require(
					groupsAdmitted && groupsRejected && loaded && loaded->EntryGroups.size() == 1u &&
						grouped.Has_SameNonKoukuGameplay(catalog),
					"Invalid HP group reference preserves the last admitted catalog");
			}

			C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK chunk;
			chunk.iRequestSequence = 1u;
			chunk.iTotalBytes = static_cast<uint32_t>(rows.size());
			chunk.RowsRevision = rowsHash;
			chunk.strBytes = rows.substr(
				0u,
				(std::min)(MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES, (std::max)(size_t{1u}, rows.size() / 2u)));
			CPacketWriter writer;
			bool codec = Write_Message(writer, chunk);
			C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK decoded;
			CPacketReader reader(writer.Get_Buffer());
			codec = codec && Read_Message(reader, decoded) && decoded.strBytes == chunk.strBytes &&
					decoded.RowsRevision == rowsHash && reader.Get_RemainingSize() == 0u;

			auto oversized = chunk;
			oversized.iTotalBytes = static_cast<uint32_t>(MAX_KOUKUSAYDON_DRAFT_BYTES + 1u);
			CPacketWriter invalidWriter;
			tests.Require(
				codec && !Write_Message(invalidWriter, oversized),
				"Draft chunks round-trip exact bytes/hash and reject an oversized declared upload");

			auto room = make_unique<CGameRoom>(WORLD_ID::KOUKUSAYDON_ARENA);
			constexpr SESSION_ID session = 8133u;
			room->m_PlayerIdBySessionId[session] = 8134u;
			room->Handle_KoukuSaydonDraftChunk(session, chunk);

			// Release 저작 재생도 같은 업로드 격리·순서·만료·승인 계약을 확인한다.
			auto newer = chunk;
			newer.iRequestSequence = 2u;
			room->Handle_KoukuSaydonDraftChunk(session, newer);

			auto stale = chunk;
			stale.iOffsetBytes = static_cast<uint32_t>(chunk.strBytes.size());
			stale.strBytes = rows.substr(stale.iOffsetBytes, MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES);
			room->Handle_KoukuSaydonDraftChunk(session, stale);
			tests.Require(
				room->m_KoukuDraftUploads.contains(session) &&
					room->m_KoukuDraftUploads.at(session).iRequestSequence == 2u,
				"Late chunks from an older request cannot discard the newer staged draft");
			room->m_KoukuDraftUploads.erase(session);
			room->Handle_KoukuSaydonDraftChunk(session, chunk);

			auto gap = chunk;
			gap.iOffsetBytes = static_cast<uint32_t>(chunk.strBytes.size() + 1u);
			gap.strBytes = rows.substr(gap.iOffsetBytes, MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES);
			room->Handle_KoukuSaydonDraftChunk(session, gap);
			tests.Require(
				room->m_KoukuDraftUploads.empty(),
				"A non-contiguous draft upload is discarded before admission");
			room->m_eWorldId = WORLD_ID::BERN;
			room->Handle_KoukuSaydonDraftChunk(session, chunk);
			tests.Require(room->m_KoukuDraftUploads.empty(), "Draft upload ignores a different joined world");
			room->m_eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
			room->Handle_KoukuSaydonDraftChunk(session, chunk);
			room->m_KoukuDraftUploads.at(session).iStartedAtMs = 0u;

			auto nextChunk = chunk;
			nextChunk.iOffsetBytes = static_cast<uint32_t>(chunk.strBytes.size());
			nextChunk.strBytes = rows.substr(nextChunk.iOffsetBytes, MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES);
			room->Handle_KoukuSaydonDraftChunk(session, nextChunk);
			tests.Require(room->m_KoukuDraftUploads.empty(), "Expired draft uploads cannot resume from a later chunk");

			for (size_t offset = 0u; offset < rows.size(); offset += MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES)
			{
				chunk.iOffsetBytes = static_cast<uint32_t>(offset);
				chunk.strBytes = rows.substr(offset, MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES);
				room->Handle_KoukuSaydonDraftChunk(session, chunk);
			}

			const auto* definitions = draft.Find_BossPatterns("ENCOUNTER_KOUKUSAYDON_G1");

			// closure의 첫 자식 대신 검증 요청한 부모를 선택한다. 미지정은 기존 선택을 유지하고,
			// 없는 ID나 버퍼 상한 초과는 selected를 비워 아래 실제 placement 검사를 실패시킨다.
			array<char, 512u> requestedPattern{};
			const DWORD requestedLength = GetEnvironmentVariableA(
				"LOSTARK_KOUKU_DRAFT_TEST_PATTERN",
				requestedPattern.data(),
				static_cast<DWORD>(requestedPattern.size()));
			const BOSS_PATTERN_DEFINITION* selected = nullptr;

			if (requestedLength < requestedPattern.size() && definitions)
			{
				for (const auto& pattern : *definitions)
				{
					if (!pattern.strGateId.empty() && !pattern.strTargetBossPlacementId.empty() &&
						(!requestedLength ||
						 pattern.strPatternId == string_view(requestedPattern.data(), requestedLength)))
					{
						selected = &pattern;
						break;
					}
				}
			}

			if (requestedLength)
			{
				std::cout << "[DraftRun] selected pattern=" << (selected ? selected->strPatternId : "<absent>") << '\n';
			}

			auto boss = make_unique<SERVER_WORLD_ENTITY>();
			const auto* placement = selected ? room->Find_Placement(selected->strTargetBossPlacementId) : nullptr;
			bool built = placement && room->Build_WorldEntity(*placement, room->m_iNextNetEntityId++, *boss);

			if (built)
			{

				CKoukuProductChecks::Remove_WorldEntities(placement, room->m_WorldEntities);
				room->m_WorldEntities.push_back(*boss);
				C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request;
				request.iRequestSequence = 1u;
				request.strPatternId = selected->strPatternId;
				request.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
				request.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
				request.Scope.strGateId = selected->strGateId;
				request.Scope.strBossPlacementId = placement->strPlacementId;
				request.Scope.strBossArchetypeId = placement->strArchetypeId;
				request.Scope.ExpectedGameplayRevision = room->m_GameplayCatalog.Get_ActiveRevision();
				request.Scope.iExpectedSourceRevision = originalSource;
				request.Scope.DraftRowsRevision = rowsHash;

				const auto priorPublished = room->m_pKoukuPublishedProductGeneration;
				S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result;
				const auto verdict = room->Evaluate_KoukuSaydonPatternTest(session, request, result);

				if (verdict != KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED)
				{
					std::cout << "[DraftRun] " << result.strReason << '\n';
				}

				tests.Require(
					verdict == KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED && room->m_KoukuDraftUploads.empty() &&
						room->m_KoukuSaydonPatternTest.pProductGeneration &&
						room->m_pKoukuPublishedProductGeneration == priorPublished &&
						result.Scope.DraftRowsRevision == rowsHash,
					"Draft admission pins one run, consumes its upload, echoes exact content identity and preserves the published catalog");
				S2C_KOUKUSAYDON_BUNDLE_STATE state, decodedState;
				CPacketWriter stateWriter;
				bool stateOk = room->Build_KoukuBundleState(state) && Write_Message(stateWriter, state);
				CPacketReader stateReader(stateWriter.Get_Buffer());
				stateOk =
					stateOk && Read_Message(stateReader, decodedState) && decodedState.DraftRowsRevision == rowsHash;
				tests.Require(stateOk, "Persistent run snapshots bind draft presentation to its exact uploaded hash");
				tests.Require(
					room->Evaluate_KoukuSaydonPatternTest(session, request, result) ==
						KOUKUSAYDON_PATTERN_TEST_RESULT::DUPLICATE_IGNORED,
					"An exact draft request retry reuses its receipt without requiring another upload");
				request.Scope.DraftRowsRevision = wrongHash;
				tests.Require(
					room->Evaluate_KoukuSaydonPatternTest(session, request, result) ==
						KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_STALE_REQUEST,
					"A reused draft request sequence cannot substitute a different content hash");
				room->Clear_KoukuSaydonPatternTest();
			}

			tests.Require(built, "Draft contract resolves the selected pattern's real admitted gate boss placement");
		}

		fs::remove(path, error);
		fs::remove(directory, error);
	}
}

NS_END
