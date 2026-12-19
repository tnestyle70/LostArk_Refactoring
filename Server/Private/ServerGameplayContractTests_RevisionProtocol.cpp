#include "ServerGameplayContractTests_Runner.h"
#include "Server_Defines.h"
#include "ServerGameplayContractTests.h"
#include "ClientSession.h"
#include "GameplayCatalog.h"
#include "GameRoom.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
#include "ServerApp.h"
#include "ValtanBrain.h"
#include "WorldBootstrap.h"
#include "WorldDestructionBootstrapContractTests.h"
#include <Windows.h>
#include <process.h>
#include <cstdlib>

using namespace LostArk::Shared;

#include "ServerGameplayContractTests_PinnedGenerationFixture.h"

namespace ranges = std::ranges;

NS_BEGIN(LostArk::Server)

struct CServerGameplayContractRunner::CRevisionProtocolChecks final
{
	static void Try_CompetingReset(const wstring& mutexName, atomic_bool& secondThreadWasRefused)
	{
		void* competingMutex = nullptr;
		string competingStatus;
		secondThreadWasRefused.store(
			!CGameData_Manager::Acquire_NamedRuntimeGameplayProcessMutex(
				mutexName.c_str(),
				competingMutex,
				competingStatus) &&
			nullptr == competingMutex &&
			"Another Server process owns the runtime gameplay activation lock" == competingStatus);
		CGameData_Manager::Release_RuntimeGameplayProcessMutex(competingMutex);
	}

	static auto Queue_Ready(auto& app, auto& request, const SESSION_ID sessionId)
	{
		CGameData_Manager::SERVER_CONTROL_EVENT event{};
		event.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_RESPONSE;
		event.iSessionId = sessionId;
		event.RevisionResponse.iTransactionSequence = request.iTransactionSequence;
		event.RevisionResponse.CandidateRevision = request.CandidateRevision;
		event.RevisionResponse.eStatus = DATA_REVISION_PREPARE_STATUS::READY;
		event.RevisionResponse.iRequiredPresentationLaneMask = request.iRequiredPresentationLaneMask;
		event.RevisionResponse.iPreparedPresentationLaneMask = request.iRequiredPresentationLaneMask;

		return app.m_GameData.Queue_ServerControlEvent(std::move(event));
	}

	static auto Find_HealthThreshold(const CGameplayCatalog& source, const string_view patternId)
	{
		const auto* definitions = source.Find_BossPatterns("ENCOUNTER_VALTAN");

		if (nullptr == definitions)
		{
			return uint32_t{0u};
		}

		const auto found =
			ranges::find(definitions->begin(), definitions->end(), patternId, &BOSS_PATTERN_DEFINITION::strPatternId);

		return definitions->end() == found ? uint32_t{0u} : found->iTriggerHealthBar;
	}

	static auto Count_ThresholdOccurrence(auto& thresholdBoss)
	{
		return static_cast<size_t>(std::ranges::count(
			thresholdBoss.MechanicOccurrences,
			"VALTAN_ARMOR_BREAK_OPENING",
			&SERVER_BOSS_MECHANIC_OCCURRENCE::strPatternId));
	}

	static bool Replace_BootstrapRow(string& text, const string_view before, const string_view after)
	{
		const size_t at = text.find(before);

		if (string::npos == at || string::npos != text.find(before, at + before.size()))
		{
			return false;
		}

		text.replace(at, before.size(), after);

		return true;
	}

	static bool Remove_BootstrapRow(string& text, const string_view row)
	{
		const size_t at = text.find(row);

		if (string::npos == at || (0u != at && '\n' != text[at - 1u]) ||
			string::npos != text.find(row, at + row.size()))
		{
			return false;
		}

		const size_t lineEnd = text.find('\n', at);
		text.erase(at, string::npos == lineEnd ? text.size() - at : lineEnd - at + 1u);

		const size_t headerEnd = text.find('\n');
		const size_t countTab = text.rfind('\t', headerEnd);
		size_t countEnd = headerEnd;

		if (string::npos == headerEnd || string::npos == countTab || countTab + 1u >= countEnd)
		{
			return false;
		}

		if (0u != countEnd && '\r' == text[countEnd - 1u])
		{
			--countEnd;
		}

		const unsigned long count = std::stoul(text.substr(countTab + 1u, countEnd - countTab - 1u));

		if (0u == count)
		{
			return false;
		}

		text.replace(countTab + 1u, countEnd - countTab - 1u, std::to_string(count - 1u));

		return true;
	}

	static shared_ptr<CGameplayCatalog> Load_BootstrapVariant(
		auto& candidateRevision,
		const wstring_view suffix,
		const string& bytes,
		shared_ptr<CGameplayCatalog> generation = nullptr,
		GameplayDataRevision definitionRevision = {})
	{
		const std::filesystem::path root =
			std::filesystem::temp_directory_path() /
			(L"LostArkGameplayV19Variant-" + std::to_wstring(GetCurrentProcessId()) + L"-" + wstring(suffix));
		error_code error;
		std::filesystem::remove_all(root, error);
		error.clear();
		std::filesystem::create_directories(root, error);

		const std::filesystem::path bootstrap = root / L"Gameplay.bootstrap";

		if (!error)
		{
			ofstream stream(bootstrap, std::ios::binary | std::ios::trunc);
			stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));

			if (!stream.good())
			{
				error = std::make_error_code(std::errc::io_error);
			}
		}

		const std::filesystem::path canonical =
			error ? std::filesystem::path{} : std::filesystem::canonical(bootstrap, error);

		if (nullptr == generation)
		{
			generation = std::make_shared<CGameplayCatalog>();
		}

		GameplayDataRevision bootstrapRevision{};
		string status;

		// CServerGameplayContractRunner::Run_RevisionProtocol에서 검사에 사용할 데이터 변형을 불러오는 worker에 입력과 결과를 전달한다. worker를 기다리는 동안 호출 측이 문맥을 보유한다.
		struct VARIANT_LOAD_CONTEXT final
		{
			shared_ptr<CGameplayCatalog>* pGeneration = nullptr;
			const std::filesystem::path* pBootstrap = nullptr;
			GameplayDataRevision* pBootstrapRevision = nullptr;
			const GameplayDataRevision* pDefinitionRevision = nullptr;
			string* pStatus = nullptr;
			bool isLoaded = false;
		};

		if (!definitionRevision.Is_Valid())
		{
			definitionRevision = candidateRevision;
		}

		VARIANT_LOAD_CONTEXT context{&generation, &canonical, &bootstrapRevision, &definitionRevision, &status, false};

		struct TEST_LOAD final
		{
			static void Run(void* opaque)
			{
				VARIANT_LOAD_CONTEXT& context = *static_cast<VARIANT_LOAD_CONTEXT*>(opaque);
				context.isLoaded = CGameData_Manager::Hash_GameplayFileForAdmission(
									   *context.pBootstrap,
									   *context.pBootstrapRevision,
									   *context.pStatus) &&
								   (*context.pGeneration)
									   ->Load_FromBootstrap(
										   *context.pBootstrap,
										   *context.pBootstrapRevision,
										   *context.pDefinitionRevision);
			}
		};

		const auto load = &TEST_LOAD::Run;
		const bool loaded =
			!error && nullptr != generation && Run_WithContractWorkerStack(load, &context) && context.isLoaded;

		std::filesystem::remove_all(root, error);

		return loaded ? generation : nullptr;
	}

	static bool Zero_SourceAction(string& text, const string& prefix)
	{
		const size_t row = text.find(prefix);

		if (string::npos == row)
		{
			return false;
		}

		const size_t action = row + prefix.size();
		const size_t actionEnd = text.find('\t', action);

		if (string::npos == actionEnd)
		{
			return false;
		}

		text.replace(action, actionEnd - action, "0");

		return true;
	}

	static bool Has_ZeroSourcePatterns(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& pattern = *it;

			if (pattern.strPatternId == "KOUKUSAYDON_G1_PATTERN_1" && 0u == pattern.iSourcePrimaryActionId)
			{
				return true;
			}
		}

		return false;
	}

	static auto Make_ProductSequenceBootstrap(
		auto& bootstrapText, auto& publishedSequenceRows, const string& sequenceId, const vector<string>& patternIds)
	{
		string text = bootstrapText;

		if (publishedSequenceRows.empty())
		{
			return string{};
		}

		for (const auto& row : publishedSequenceRows)
		{
			if (!CRevisionProtocolChecks::Remove_BootstrapRow(text, row))
			{
				return string{};
			}
		}

		const auto headerEnd = text.find('\n');
		const auto countTab = text.rfind('\t', headerEnd);

		if (string::npos == headerEnd || string::npos == countTab)
		{
			return string{};
		}

		auto countEnd = headerEnd;

		if (0u != countEnd && '\r' == text[countEnd - 1u])
		{
			--countEnd;
		}

		const auto oldCount = std::stoul(text.substr(countTab + 1u, countEnd - countTab - 1u));
		text.replace(countTab + 1u, countEnd - countTab - 1u, std::to_string(oldCount + 1u + patternIds.size()));

		if (!text.empty() && '\n' != text.back())
		{
			text += '\n';
		}

		text += "PATTERNSEQUENCE\tENCOUNTER_VALTAN\t" + sequenceId + "\tORDERED_ONCE_THEN_IDLE\t100\t" +
				std::to_string(patternIds.size()) + "\n";

		for (size_t index = 0u; index < patternIds.size(); ++index)
		{
			text += "PATTERNSEQUENCESTEP\tENCOUNTER_VALTAN\t" + sequenceId + "\t" + std::to_string(index) + "\t" +
					patternIds[index] + "\n";
		}

		return text;
	}

	static bool Rejects_SequenceVariant(
		auto& candidateRevisionContext, const wstring_view suffix, const string& bytes, const string_view statusNeedle)
	{
		auto rollbackCatalog = std::make_shared<CGameplayCatalog>();

		if (!rollbackCatalog->Load())
		{
			return false;
		}

		const GameplayDataRevision before = rollbackCatalog->Get_ActiveRevision();
		const auto beforeSequence = rollbackCatalog->Find_BossPatternSequence("ENCOUNTER_VALTAN")->PatternIds;

		return nullptr == CRevisionProtocolChecks::Load_BootstrapVariant(
							  candidateRevisionContext,
							  suffix,
							  bytes,
							  rollbackCatalog) &&
			   before == rollbackCatalog->Get_ActiveRevision() &&
			   beforeSequence == rollbackCatalog->Find_BossPatternSequence("ENCOUNTER_VALTAN")->PatternIds &&
			   string::npos != rollbackCatalog->Get_Status().find(statusNeedle);
	}

	static auto Rejects_RuntimeRefinement(
		auto& bootstrapText,
		auto& candidateRevisionContext,
		const wchar_t* suffix,
		const string& before,
		const string& after,
		const string_view reason)
	{
		string changed = bootstrapText;

		return CRevisionProtocolChecks::Replace_BootstrapRow(changed, before, after) &&
			   CRevisionProtocolChecks::Rejects_SequenceVariant(candidateRevisionContext, suffix, changed, reason);
	}

	static auto Append_TestPattern(string text, const string_view patternRow, const string_view category)
	{
		const size_t headerEnd = text.find('\n');

		if (string::npos == headerEnd)
		{
			return string{};
		}

		const size_t rowCountTab = text.rfind('\t', headerEnd);
		size_t rowCountEnd = headerEnd;

		if (0u != rowCountEnd && '\r' == text[rowCountEnd - 1u])
		{
			--rowCountEnd;
		}

		if (string::npos == rowCountTab || rowCountTab + 1u >= rowCountEnd)
		{
			return string{};
		}

		const unsigned long rowCount = std::stoul(text.substr(rowCountTab + 1u, rowCountEnd - rowCountTab - 1u));
		text.replace(rowCountTab + 1u, rowCountEnd - rowCountTab - 1u, std::to_string(rowCount + 5u));

		if (!text.empty() && '\n' != text.back())
		{
			text.push_back('\n');
		}

		text.append(patternRow);
		text.append(
			"\nPATTERNPOLICY\tENCOUNTER_VALTAN\t"
			"VALTAN_TEST_ANIMATION\t");
		text.append(category);
		text.append(
			"\t1\t3\tNONE\tNONE"
			"\nPATTERNSOURCE\tENCOUNTER_VALTAN\t"
			"VALTAN_TEST_ANIMATION\t420638\t0\t0\t0\t0\t0\t0"
			"\nPATTERNSTAGE\tENCOUNTER_VALTAN\t"
			"VALTAN_TEST_ANIMATION\t0\tSTEP_01\t"
			"valtan.test.animation.step-01\tACTIVE\t100\tNONE\t"
			"0\t0\t0\t0\t0\t0\t0\t0\t-\t0\t0\t0\t0"
			"\nPATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\t"
			"VALTAN_TEST_ANIMATION\t"
			"valtan.test.animation.step-01\tTIMEOUT\t-\n");

		return text;
	}

	static auto Make_TestBoss(auto& testCatalog)
	{
		SERVER_WORLD_ENTITY boss{};
		boss.iNetEntityId = 74003u;
		boss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		boss.eAction = SERVER_ENTITY_ACTION::IDLE;
		boss.strArchetypeId = "BOSS_VALTAN";
		boss.strEncounterId = "ENCOUNTER_VALTAN";
		boss.iCurrentHp = 60000u;
		boss.iMaximumHp = 60000u;
		boss.iMaximumHealthBars = 160u;
		boss.iLastEvaluatedHealthBar = 160u;
		boss.iLastHealthMechanicGenerationEpoch = 1u;
		boss.iPhase = 1u;
		boss.fPositionX = 151.f;
		boss.fPositionY = 22.97f;
		boss.fPositionZ = -122.f;
		boss.fEngageDistance = 35.f;
		boss.fMoveSpeed = 3.f;
		boss.bIntroPatternConsumed = true;
		boss.bScriptedPatternPlayback = true;
		boss.PinnedDefinitionRevision = testCatalog->Get_ActiveRevision();

		return boss;
	}

	static void Tune_ManagedCandidate(
		auto& managedWeightVariant,
		auto& managedWeightRowsReady,
		const string_view rotationId,
		const uint32_t ordinal,
		const string_view patternId,
		const uint32_t oldWeight,
		const uint32_t newWeight,
		const bool enabled)
	{
		const string before = "PATTERNROTATIONCANDIDATE\tENCOUNTER_VALTAN\t" + string(rotationId) + "\t" +
							  std::to_string(ordinal) + "\t" + string(patternId) + "\t" + std::to_string(oldWeight) +
							  ("VALTAN_DASH_CHARGE" == patternId ? "\t0" : "\t1");
		const string after = "PATTERNROTATIONCANDIDATE\tENCOUNTER_VALTAN\t" + string(rotationId) + "\t" +
							 std::to_string(ordinal) + "\t" + string(patternId) + "\t" + std::to_string(newWeight) +
							 "\t" + (enabled ? "1" : "0");

		managedWeightRowsReady = managedWeightRowsReady &&
								 CRevisionProtocolChecks::Replace_BootstrapRow(managedWeightVariant, before, after);
	}

	static bool Evaluate_ManagedWindow(
		auto& managedWeightCatalog,
		auto& valtanRoom,
		auto& pinFixture,
		const uint32_t healthBar,
		const uint32_t serverTick,
		VALTAN_DECISION_TRACE& outTrace)
	{
		if (nullptr == managedWeightCatalog)
		{
			return false;
		}

		auto boss = make_unique<SERVER_WORLD_ENTITY>();
		boss->iNetEntityId = 74001u;
		boss->eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		boss->eAction = SERVER_ENTITY_ACTION::IDLE;
		boss->strArchetypeId = "BOSS_VALTAN";
		boss->strEncounterId = "ENCOUNTER_VALTAN";
		boss->iMaximumHp = 60000u;
		boss->iMaximumHealthBars = 160u;
		boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, healthBar);
		boss->iLastEvaluatedHealthBar = healthBar;
		boss->iLastHealthMechanicGenerationEpoch = 1u;
		boss->iPhase = 1u;
		boss->fPositionX = 151.f;
		boss->fPositionY = 22.97f;
		boss->fPositionZ = -122.f;
		boss->fCollisionRadius = 2.6f;
		boss->fEngageDistance = 35.f;
		boss->fMoveSpeed = 3.f;
		boss->bIntroPatternConsumed = true;
		boss->bAutomaticPatternSequenceTestOverride = true;
		boss->PinnedDefinitionRevision = managedWeightCatalog->Get_ActiveRevision();
		boss->ArmorPlates.push_back({0u, 4000u, 50u});
		boss->ArmorPlates.push_back({1u, 4000u, 50u});
		map<PLAYER_ID, SERVER_PLAYER> players;
		SERVER_PLAYER player = pinFixture->Target;
		player.iCurrentHp = (std::max)(player.iCurrentHp, 1u);
		player.isCombatReady = true;
		player.fPositionX = boss->fPositionX + 6.f;
		player.fPositionY = boss->fPositionY;
		player.fPositionZ = boss->fPositionZ;
		players.emplace(player.iPlayerId, std::move(player));

		auto brain = make_unique<CValtanBrain>();
		vector<DAMAGE_EVENT> damageEvents;
		brain->Update(
			*boss,
			players,
			*managedWeightCatalog,
			valtanRoom->m_ServerNavigation,
			1.f / 30.f,
			serverTick,
			{},
			damageEvents,
			managedWeightCatalog.get(),
			1u);

		const VALTAN_DECISION_TRACE* trace = brain->Get_LatestDecisionTrace();

		if (nullptr == trace || VALTAN_DECISION_SOURCE::WEIGHTED != trace->eSource ||
			VALTAN_DECISION_RESULT::SELECTED != trace->eResult)
		{
			return false;
		}

		outTrace = *trace;

		return true;
	}

	static const VALTAN_DECISION_CANDIDATE_TRACE* Find_TraceCandidate(
		const VALTAN_DECISION_TRACE& trace, const string_view patternId)
	{
		const auto found = ranges::find(
			trace.Candidates.begin(),
			trace.Candidates.end(),
			patternId,
			&VALTAN_DECISION_CANDIDATE_TRACE::strPatternId);

		return trace.Candidates.end() == found ? nullptr : &*found;
	}

	static auto Find_CompatibilityWeight(const auto& managedPatterns, const string_view patternId)
	{
		if (nullptr == managedPatterns)
		{
			return uint32_t{0u};
		}

		const auto found = ranges::find(
			managedPatterns->begin(),
			managedPatterns->end(),
			patternId,
			&BOSS_PATTERN_DEFINITION::strPatternId);

		return managedPatterns->end() == found ? uint32_t{0u} : found->iSelectionWeight;
	}

	static auto Make_Frame(const C2S_DATA_REVISION_PREPARE_REQUEST& value)
	{
		CPacketWriter writer;
		PACKET_FRAME frame{};
		frame.ePacketType = PACKET_TYPE::C2S_DATA_REVISION_PREPARE_REQUEST;

		if (Write_Message(writer, value))
		{
			const auto payload = writer.Get_Buffer();
			frame.Payload.assign(payload.begin(), payload.end());
		}

		return frame;
	}

	static auto Queue_RepeatedReady(auto& app, auto& repeatedRequest, const SESSION_ID sessionId)
	{
		CGameData_Manager::SERVER_CONTROL_EVENT event{};
		event.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_RESPONSE;
		event.iSessionId = sessionId;
		event.RevisionResponse.iTransactionSequence = repeatedRequest.iTransactionSequence;
		event.RevisionResponse.CandidateRevision = repeatedRequest.CandidateRevision;
		event.RevisionResponse.eStatus = DATA_REVISION_PREPARE_STATUS::READY;
		event.RevisionResponse.iRequiredPresentationLaneMask = repeatedRequest.iRequiredPresentationLaneMask;
		event.RevisionResponse.iPreparedPresentationLaneMask = repeatedRequest.iRequiredPresentationLaneMask;

		return app.m_GameData.Queue_ServerControlEvent(std::move(event));
	}

	static auto Environment(const wchar_t* name)
	{
		array<wchar_t, 32768> value{};
		const auto length = GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size()));

		return length && length < value.size() ? wstring(value.data(), length) : wstring{};
	}

	static auto Read(const std::filesystem::path& path)
	{
		ifstream f(path, std::ios::binary);

		return string(std::istreambuf_iterator<char>(f), {});
	}

	static void Collect(auto& sessions, auto& decoded, auto& results, auto& snapshots)
	{
		for (size_t i = 0; i < sessions.size(); ++i)
		{
			for (const auto& frame : sessions[i]->m_OutboundFrames)
			{
				PACKET_HEADER header{};

				if (!Read_Packet_Header(frame.Bytes, header))
				{
					decoded = false;
					continue;
				}

				CPacketReader reader(span<const uint8_t>(frame.Bytes).subspan(PACKET_HEADER_BYTES));

				if (header.ePacketType == PACKET_TYPE::S2C_BALANCE_RESULT)
				{
					S2C_BALANCE_RESULT value;
					decoded = Read_Message(reader, value) && reader.Get_RemainingSize() == 0u && decoded;
					results[i].push_back(std::move(value));
				}
				else if (header.ePacketType == PACKET_TYPE::S2C_BALANCE_SNAPSHOT)
				{
					S2C_BALANCE_SNAPSHOT value;
					decoded = Read_Message(reader, value) && reader.Get_RemainingSize() == 0u && decoded;
					snapshots[i].push_back(std::move(value));
				}
			}

			sessions[i]->m_OutboundFrames.clear();
			sessions[i]->m_iQueuedOutboundBytes = 0u;
		}
	}

	static bool Submit(auto& app, auto& sessions, size_t owner, PACKET_TYPE type, const C2S_BALANCE_PATCH& value)
	{
		CPacketWriter writer;

		if (!Write_Message(writer, value))
		{
			return false;
		}

		PACKET_FRAME frame;
		frame.ePacketType = type;

		const auto payload = writer.Get_Buffer();
		frame.Payload.assign(payload.begin(), payload.end());
		app->On_SessionFrame(sessions[owner]->Get_SessionId(), frame);

		return true;
	}

	static bool Submit(auto& app, auto& sessions, size_t owner, PACKET_TYPE type, const C2S_BALANCE_QUERY& value)
	{
		CPacketWriter writer;

		if (!Write_Message(writer, value))
		{
			return false;
		}

		PACKET_FRAME frame;
		frame.ePacketType = type;

		const auto payload = writer.Get_Buffer();
		frame.Payload.assign(payload.begin(), payload.end());
		app->On_SessionFrame(sessions[owner]->Get_SessionId(), frame);

		return true;
	}

	static auto Report(const auto& began, const auto& budget, const auto& app, bool completed)
	{
		const auto elapsed =
			std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();

		std::cout << "[NUMERIC_SETTLE] completed=" << completed << " elapsedMs=" << elapsed
				  << " budgetMs=" << std::chrono::duration_cast<std::chrono::milliseconds>(budget).count()
				  << " requester=" << app->m_GameData.m_NumericBalanceRequester
				  << " persisting=" << app->m_GameData.m_NumericBalancePersisting
				  << " workerValid=" << app->m_GameData.m_NumericBalanceWorker.valid() << '\n';

		return completed;
	}

	static auto Settle(
		auto& app, auto& sessionsContext, auto& decodedContext, auto& resultsContext, auto& snapshotsContext)
	{
#if defined(_DEBUG)
		constexpr auto budget = std::chrono::seconds(180);
#else
		constexpr auto budget = std::chrono::seconds(45);
#endif
		const auto began = std::chrono::steady_clock::now();
		const auto until = began + budget;

		do
		{
			app->Update_FixedTick(1.f / 30.f, {});
			CRevisionProtocolChecks::Collect(sessionsContext, decodedContext, resultsContext, snapshotsContext);

			if (app->m_GameData.m_NumericBalanceRequester == INVALID_SESSION_ID &&
				!app->m_GameData.m_NumericBalanceWorker.valid())
			{
				return CRevisionProtocolChecks::Report(began, budget, app, true);
			}

			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		} while (std::chrono::steady_clock::now() < until);

		return CRevisionProtocolChecks::Report(began, budget, app, false);
	}

	static bool Check_Players(auto& expectedHp, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& p = *it;

			if (!(p.second.iMaximumHp == expectedHp))
			{
				return false;
			}
		}

		return true;
	}

	static bool Has_0(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& r = *it;

			if (r.eResult == BALANCE_APPLY_RESULT::STALE_REVISION)
			{
				return true;
			}
		}

		return false;
	}

	static bool Match(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& r = *it;

			if (r.iRequestSequence == 4u && r.eResult == BALANCE_APPLY_RESULT::INVALID_CHANGE)
			{
				return true;
			}
		}

		return false;
	}

	static bool Match2(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& r = *it;

			if (r.iRequestSequence == 5u && r.eResult == BALANCE_APPLY_RESULT::SAVE_FAILED)
			{
				return true;
			}
		}

		return false;
	}

	static bool Has_RestartedEntries(auto& percentId, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& entry = *it;

			if (entry.eDomain == BALANCE_DOMAIN::PATTERN_DAMAGE && entry.strId == percentId && entry.fValue == 8.)
			{
				return true;
			}
		}

		return false;
	}

	static std::ptrdiff_t Count_RestartedEntries(auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& entry = *it;

			if (entry.eDomain == BALANCE_DOMAIN::STAGGER)
			{
				++count;
			}
		}

		return count;
	}

	static bool Match3(auto& staggerPatch, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& result = *it;

			if (result.iRequestSequence == staggerPatch.iRequestSequence &&
				result.eResult == BALANCE_APPLY_RESULT::APPLIED)
			{
				return true;
			}
		}

		return false;
	}
};

using CRevisionProtocolChecks = CServerGameplayContractRunner::CRevisionProtocolChecks;

// 검사 호출 · CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp)
void CServerGameplayContractRunner::Run_RevisionProtocol(TESTS& tests)
{

	{
		auto revisionRoomStorage = make_unique<CGameRoom>(WORLD_ID::TRAINING_GROUND);
		CGameRoom& revisionRoom = *revisionRoomStorage;
		const GameplayDataRevision activeRevision = revisionRoom.m_GameplayCatalog.Get_ActiveRevision();
		GameplayDataRevision candidateRevision = activeRevision;
		candidateRevision.Bytes[0] ^= 0x80u;

		if (!candidateRevision.Is_Valid() || candidateRevision == activeRevision)
		{
			candidateRevision.Bytes[0] = 1u;
		}

		constexpr SESSION_ID ACCEPTED_SESSION = 71001u;
		auto acceptedSession = std::make_shared<CClientSession>(
			ACCEPTED_SESSION,
			INVALID_SOCKET,
			CClientSession::FRAME_HANDLER{},
			CClientSession::CLOSED_HANDLER{});

		acceptedSession->m_isSendRunning.store(true);
		SERVER_PLAYER acceptedPlayer{};
		acceptedPlayer.iPlayerId = 71001u;
		acceptedPlayer.iNetEntityId = 71001u;
		SERVER_WORLD_ENTITY requiredPinEntity{};
		requiredPinEntity.PinnedDefinitionRevision = candidateRevision;
		revisionRoom.m_WorldEntities.push_back(requiredPinEntity);

		const bool sentAccepted = revisionRoom.Send_Accepted(acceptedSession, acceptedPlayer);
		S2C_ENTER_ACCEPTED decodedAccepted{};
		bool acceptedPins = false;

		if (sentAccepted && 1u == acceptedSession->m_OutboundFrames.size())
		{
			const auto& bytes = acceptedSession->m_OutboundFrames.front().Bytes;
			PACKET_HEADER header{};

			if (Read_Packet_Header(bytes, header) && PACKET_TYPE::S2C_ENTER_ACCEPTED == header.ePacketType)
			{
				CPacketReader reader{
					span<const uint8_t>(bytes.data() + PACKET_HEADER_BYTES, bytes.size() - PACKET_HEADER_BYTES)};

				acceptedPins = Read_Message(reader, decodedAccepted) && 0u == reader.Get_RemainingSize() &&
							   activeRevision == decodedAccepted.ActiveGameplayRevision &&
							   1u == decodedAccepted.RequiredPinnedGameplayRevisions.size() &&
							   candidateRevision == decodedAccepted.RequiredPinnedGameplayRevisions.front();
			}
		}

		revisionRoom.m_WorldEntities.pop_back();
		acceptedSession->Request_Close();
		tests.Require(acceptedPins, "Publish active and required gameplay revision identities on enter accepted");

		namespace fs = std::filesystem;
		vector<wchar_t> pathBuffer(32768u);
		fs::path dataRoot;
		const DWORD configuredLength = GetEnvironmentVariableW(
			L"LOSTARK_SERVER_DATA_ROOT",
			pathBuffer.data(),
			static_cast<DWORD>(pathBuffer.size()));

		if (0u != configuredLength && configuredLength < pathBuffer.size())
		{
			dataRoot = fs::path(pathBuffer.data()).lexically_normal();
		}
		else
		{
			const DWORD moduleLength =
				GetModuleFileNameW(nullptr, pathBuffer.data(), static_cast<DWORD>(pathBuffer.size()));

			if (0u != moduleLength && moduleLength < pathBuffer.size())
			{
				dataRoot = fs::path(pathBuffer.data()).parent_path().parent_path() / L"DataFiles";
			}
		}

		error_code pathError;
		const fs::path bootstrapPath = fs::canonical(dataRoot / L"Gameplay" / L"Gameplay.bootstrap", pathError);
		const fs::path domainHashRoot =
			fs::temp_directory_path() / (L"LostArkValtanDomainHashContract-" + std::to_wstring(GetCurrentProcessId()));
		error_code domainHashError;
		fs::remove_all(domainHashRoot, domainHashError);
		fs::create_directories(domainHashRoot, domainHashError);
		string bootstrapText;

		if (!pathError && !domainHashError)
		{
			ifstream source(bootstrapPath, std::ios::binary);
			bootstrapText.assign(std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>());
		}

		string valtanOnlyText = bootstrapText;
		string nonValtanText = bootstrapText;
		const string valtanNeedle = "DAMAGE\tdamage.valtan.swing\t220";
		const string nonValtanNeedle = "DAMAGE\tdamage.player.17000\t100";
		const size_t valtanNeedleAt = valtanOnlyText.find(valtanNeedle);
		const size_t nonValtanNeedleAt = nonValtanText.find(nonValtanNeedle);

		if (string::npos != valtanNeedleAt)
		{
			valtanOnlyText.replace(valtanNeedleAt, valtanNeedle.size(), "DAMAGE\tdamage.valtan.swing\t221");
		}

		if (string::npos != nonValtanNeedleAt)
		{
			nonValtanText.replace(nonValtanNeedleAt, nonValtanNeedle.size(), "DAMAGE\tdamage.player.17000\t101");
		}

		const fs::path valtanOnlyBootstrap = domainHashRoot / L"ValtanOnly.bootstrap";
		const fs::path nonValtanBootstrap = domainHashRoot / L"NonValtan.bootstrap";

		if (!bootstrapText.empty())
		{
			ofstream valtanOnly(valtanOnlyBootstrap, std::ios::binary | std::ios::trunc);
			valtanOnly.write(valtanOnlyText.data(), static_cast<std::streamsize>(valtanOnlyText.size()));
			ofstream nonValtan(nonValtanBootstrap, std::ios::binary | std::ios::trunc);
			nonValtan.write(nonValtanText.data(), static_cast<std::streamsize>(nonValtanText.size()));
		}

		GameplayDataRevision baseNonValtanRevision{};
		GameplayDataRevision valtanOnlyNonValtanRevision{};
		GameplayDataRevision changedNonValtanRevision{};
		string domainHashStatus;
		const bool domainHashContract = string::npos != valtanNeedleAt && string::npos != nonValtanNeedleAt &&
										CGameData_Manager::Build_NonValtanGameplayRevisionForAdmission(
											bootstrapPath,
											baseNonValtanRevision,
											domainHashStatus) &&
										CGameData_Manager::Build_NonValtanGameplayRevisionForAdmission(
											valtanOnlyBootstrap,
											valtanOnlyNonValtanRevision,
											domainHashStatus) &&
										CGameData_Manager::Build_NonValtanGameplayRevisionForAdmission(
											nonValtanBootstrap,
											changedNonValtanRevision,
											domainHashStatus) &&
										baseNonValtanRevision == valtanOnlyNonValtanRevision &&
										baseNonValtanRevision != changedNonValtanRevision;

		tests.Require(
			domainHashContract,
			"Allow repeated Valtan-only bootstrap changes while rejecting stale non-Valtan gameplay drift");
		fs::remove_all(domainHashRoot, domainHashError);

		auto baseGeneration = revisionRoom.Get_ActiveGameplayGeneration();
		auto candidateGeneration = std::make_shared<CGameplayCatalog>();
		const bool candidateLoaded =
			nullptr != baseGeneration && !pathError &&
			candidateGeneration->Load_FromBootstrap(bootstrapPath, activeRevision, candidateRevision);

		auto valtanRoom = std::make_shared<CGameRoom>(WORLD_ID::VALTAN_ARENA, baseGeneration);
		auto privateRoom = std::make_shared<CGameRoom>(WORLD_ID::CHARACTER_SELECT_ARENA, baseGeneration);
		auto pinFixture = make_unique<PINNED_MECHANIC_GENERATION_FIXTURE>();
		pinFixture->Boss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		pinFixture->Boss.strArchetypeId = "BOSS_VALTAN";
		pinFixture->Boss.strEncounterId = "ENCOUNTER_VALTAN";
		pinFixture->Boss.iCurrentHp = 49125u;
		pinFixture->Boss.iMaximumHp = 60000u;
		pinFixture->Boss.iMaximumHealthBars = 160u;
		pinFixture->Boss.iLastEvaluatedHealthBar = 131u;
		pinFixture->Boss.iPhase = 1u;
		pinFixture->Boss.fPositionX = 151.f;
		pinFixture->Boss.fPositionY = 22.97f;
		pinFixture->Boss.fPositionZ = -122.f;
		pinFixture->Boss.fEngageDistance = 35.f;
		pinFixture->Boss.fMoveSpeed = 3.f;
		pinFixture->Boss.bIntroPatternConsumed = true;
		pinFixture->Boss.bAutomaticPatternSequenceTestOverride = true;
		pinFixture->Boss.PinnedDefinitionRevision = activeRevision;
		pinFixture->Target.iPlayerId = 71004u;
		pinFixture->Target.iNetEntityId = 71004u;
		pinFixture->Target.iCurrentHp = 10000u;
		pinFixture->Target.iMaximumHp = 10000u;
		pinFixture->Target.fPositionX = 151.f;
		pinFixture->Target.fPositionY = 22.97f;
		pinFixture->Target.fPositionZ = -128.f;
		pinFixture->Target.isCombatReady = true;
		pinFixture->Players.emplace(pinFixture->Target.iPlayerId, pinFixture->Target);
		pinFixture->Brain.Update(
			pinFixture->Boss,
			pinFixture->Players,
			*baseGeneration,
			valtanRoom->m_ServerNavigation,
			1.f / 30.f,
			10u,
			{},
			pinFixture->DamageEvents);
		pinFixture->Boss.iCurrentHp = 48750u;
		pinFixture->Brain.Update(
			pinFixture->Boss,
			pinFixture->Players,
			*baseGeneration,
			valtanRoom->m_ServerNavigation,
			1.f / 30.f,
			11u,
			{},
			pinFixture->DamageEvents);

		auto queuedUnderActive = pinFixture->Boss.MechanicOccurrences.begin();

		for (; queuedUnderActive != pinFixture->Boss.MechanicOccurrences.end(); ++queuedUnderActive)
		{
			const SERVER_BOSS_MECHANIC_OCCURRENCE& occurrence = *queuedUnderActive;

			if ("VALTAN_FLOOR_WIPE_130" == occurrence.strPatternId)
			{
				break;
			}
		}

		const bool capturedQueuedOccurrenceGeneration =
			pinFixture->Boss.MechanicOccurrences.end() != queuedUnderActive &&
			activeRevision == queuedUnderActive->PinnedDefinitionRevision &&
			SERVER_BOSS_MECHANIC_STATE::QUEUED == queuedUnderActive->eState && !pinFixture->Boss.strPatternId.empty();

		valtanRoom->m_WorldEntities.push_back(pinFixture->Boss);

		const fs::path runtimePersistenceRoot =
			fs::temp_directory_path() /
			(L"lostark-server-runtime-active-contract-" + std::to_wstring(::GetCurrentProcessId()));
		error_code runtimePersistenceError;
		fs::remove_all(runtimePersistenceRoot, runtimePersistenceError);

		auto appStorage = make_unique<CServerApp>();
		CServerApp& app = *appStorage;
		app.m_GameData.m_RuntimeActiveGameplayRootOverride = runtimePersistenceRoot;
		app.m_GameData.m_isRuntimeActivePersistenceEnabled = true;
		app.m_GameData.m_pActiveGameplayGeneration = baseGeneration;
		app.m_GameData.m_ActiveGameplayBootstrapContentRevision = activeRevision;
		app.m_GameData.m_ActiveNonValtanGameplayRevision = activeRevision;
		app.m_Rooms.m_SharedGameRooms.emplace(WORLD_ID::VALTAN_ARENA, valtanRoom);
		constexpr SESSION_ID REQUESTER_SESSION = 71002u;
		constexpr SESSION_ID PARTICIPANT_SESSION = 71003u;
		auto requester = std::make_shared<CClientSession>(
			REQUESTER_SESSION,
			INVALID_SOCKET,
			CClientSession::FRAME_HANDLER{},
			CClientSession::CLOSED_HANDLER{});
		auto participant = std::make_shared<CClientSession>(
			PARTICIPANT_SESSION,
			INVALID_SOCKET,
			CClientSession::FRAME_HANDLER{},
			CClientSession::CLOSED_HANDLER{});

		requester->m_isSendRunning.store(true);
		participant->m_isSendRunning.store(true);
		app.m_SessionManager.m_Sessions.emplace(REQUESTER_SESSION, requester);
		app.m_SessionManager.m_Sessions.emplace(PARTICIPANT_SESSION, participant);
		CSession_Manager::SESSION_GAMEPLAY_BINDING requesterBinding{};
		requesterBinding.eWorldId = WORLD_ID::VALTAN_ARENA;
		requesterBinding.pSimulation = valtanRoom;
		CSession_Manager::SESSION_GAMEPLAY_BINDING participantBinding{};
		participantBinding.eWorldId = WORLD_ID::CHARACTER_SELECT_ARENA;
		participantBinding.iPrivateArenaOwnerSessionId = PARTICIPANT_SESSION;
		participantBinding.pSimulation = privateRoom;
		app.m_SessionManager.m_GameplayBindingBySessionId.emplace(REQUESTER_SESSION, requesterBinding);
		app.m_SessionManager.m_GameplayBindingBySessionId.emplace(PARTICIPANT_SESSION, participantBinding);
		app.m_Rooms.m_CharacterSelectArenas.emplace(PARTICIPANT_SESSION, privateRoom);

		C2S_DATA_REVISION_PREPARE_REQUEST request{};
		request.iTransactionSequence = 71u;
		request.BaseRevision = activeRevision;
		request.CandidateRevision = candidateRevision;
		request.iRequiredPresentationLaneMask = GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK;
		CGameData_Manager::SERVER_CONTROL_EVENT begin{};
		begin.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_REQUEST;
		begin.iSessionId = REQUESTER_SESSION;
		begin.RevisionRequest = request;
		begin.pCandidateGeneration = candidateGeneration;
		begin.BaseBootstrapContentRevision = activeRevision;
		begin.CandidateBootstrapContentRevision = activeRevision;
		begin.BaseNonValtanGameplayRevision = activeRevision;
		begin.CandidateNonValtanGameplayRevision = activeRevision;

		const bool queuedBegin = app.m_GameData.Queue_ServerControlEvent(std::move(begin));
		app.m_GameData.Update_GameData(app.m_Rooms);

		const bool preparedEveryClient =
			queuedBegin && candidateLoaded && app.m_GameData.m_DataRevisionTransaction.Is_Active() &&
			1u == requester->m_OutboundFrames.size() && 1u == participant->m_OutboundFrames.size();

		const bool queuedReady = CRevisionProtocolChecks::Queue_Ready(app, request, REQUESTER_SESSION) &&
								 CRevisionProtocolChecks::Queue_Ready(app, request, PARTICIPANT_SESSION);

		app.m_GameData.Update_GameData(app.m_Rooms);
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION packagedRuntime{};
		packagedRuntime.eSource = RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE;
		packagedRuntime.Revision = activeRevision;
		packagedRuntime.BootstrapContentRevision = activeRevision;
		packagedRuntime.NonValtanGameplayRevision = activeRevision;
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION interruptedCandidateRuntime{};
		interruptedCandidateRuntime.eSource = RUNTIME_GAMEPLAY_GENERATION_SOURCE::CANDIDATE;
		interruptedCandidateRuntime.Revision = candidateRevision;
		interruptedCandidateRuntime.BootstrapContentRevision = activeRevision;
		interruptedCandidateRuntime.NonValtanGameplayRevision = activeRevision;

		const fs::path interruptedRuntimeRoot =
			fs::temp_directory_path() /
			(L"lostark-server-runtime-interrupted-contract-" + std::to_wstring(::GetCurrentProcessId()));
		error_code interruptedRuntimeError;
		fs::remove_all(interruptedRuntimeRoot, interruptedRuntimeError);
		string interruptedRuntimeStatus;
		const bool persistedBeforeJournalCleanup = CGameData_Manager::Persist_RuntimeGameplayActivation(
			interruptedRuntimeRoot,
			7001u,
			packagedRuntime,
			interruptedCandidateRuntime,
			interruptedRuntimeStatus);
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION recoveredInterruptedRuntime{};
		bool recoveredInterruptedPointer = false;
		const bool recoveredPromotedPointerWithJournal = persistedBeforeJournalCleanup &&
														 CGameData_Manager::Recover_RuntimeActiveGameplayPointer(
															 interruptedRuntimeRoot,
															 packagedRuntime,
															 recoveredInterruptedRuntime,
															 recoveredInterruptedPointer,
															 interruptedRuntimeStatus) &&
														 recoveredInterruptedPointer &&
														 candidateRevision == recoveredInterruptedRuntime.Revision;

		CGameData_Manager::Complete_RuntimeGameplayActivation(interruptedRuntimeRoot);
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION recoveredAfterJournalCleanup{};
		bool recoveredAfterJournalCleanupPointer = false;
		const bool recoveredCandidateAfterRestartCleanup = CGameData_Manager::Recover_RuntimeActiveGameplayPointer(
															   interruptedRuntimeRoot,
															   packagedRuntime,
															   recoveredAfterJournalCleanup,
															   recoveredAfterJournalCleanupPointer,
															   interruptedRuntimeStatus) &&
														   recoveredAfterJournalCleanupPointer &&
														   candidateRevision == recoveredAfterJournalCleanup.Revision;

		fs::remove_all(interruptedRuntimeRoot, interruptedRuntimeError);
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION recoveredRuntime{};
		bool recoveredPointer = false;
		string runtimeRecoveryStatus;
		const bool recoveredCommittedCandidate =
			CGameData_Manager::Recover_RuntimeActiveGameplayPointer(
				runtimePersistenceRoot,
				packagedRuntime,
				recoveredRuntime,
				recoveredPointer,
				runtimeRecoveryStatus) &&
			recoveredPointer && RUNTIME_GAMEPLAY_GENERATION_SOURCE::CANDIDATE == recoveredRuntime.eSource &&
			candidateRevision == recoveredRuntime.Revision &&
			activeRevision == recoveredRuntime.BootstrapContentRevision &&
			activeRevision == recoveredRuntime.NonValtanGameplayRevision;
		const bool committedEveryRoom =
			queuedReady && !app.m_GameData.m_DataRevisionTransaction.Is_Active() &&
			candidateRevision == app.m_GameData.m_pActiveGameplayGeneration->Get_ActiveRevision() &&
			candidateRevision == valtanRoom->Get_ActiveGameplayGeneration()->Get_ActiveRevision() &&
			candidateRevision == privateRoom->Get_ActiveGameplayGeneration()->Get_ActiveRevision() &&
			nullptr != valtanRoom->Resolve_GameplayGeneration(activeRevision) &&
			2u == requester->m_OutboundFrames.size() && 2u == participant->m_OutboundFrames.size();

		tests.Require(
			capturedQueuedOccurrenceGeneration && preparedEveryClient && committedEveryRoom &&
				recoveredCommittedCandidate && recoveredPromotedPointerWithJournal &&
				recoveredCandidateAfterRestartCleanup,
			"Commit one candidate across every room and durable restart pointer only after every bound client READY");

		/* Model an A occurrence that held the boss at 158 bars while the process
		committed B. The first idle B evaluation must reconcile the untriggered
		159 mechanic even though there can no longer be a 160 -> 159 crossing.
		No target deliberately delays consumption for one tick, proving the queued
		occurrence itself, rather than the idle boss pin, owns B. */
		SERVER_WORLD_ENTITY& reconcileBoss = pinFixture->ReconcileBoss;
		reconcileBoss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		reconcileBoss.strArchetypeId = "BOSS_VALTAN";
		reconcileBoss.strEncounterId = "ENCOUNTER_VALTAN";
		reconcileBoss.iCurrentHp = 59250u;
		reconcileBoss.iMaximumHp = 60000u;
		reconcileBoss.iMaximumHealthBars = 160u;
		reconcileBoss.iLastEvaluatedHealthBar = 158u;
		reconcileBoss.iLastHealthMechanicGenerationEpoch = 1u;
		reconcileBoss.iPhase = 1u;
		reconcileBoss.fPositionX = 151.f;
		reconcileBoss.fPositionY = 22.97f;
		reconcileBoss.fPositionZ = -122.f;
		reconcileBoss.fEngageDistance = 35.f;
		reconcileBoss.fMoveSpeed = 3.f;
		reconcileBoss.bIntroPatternConsumed = true;
		reconcileBoss.bAutomaticPatternSequenceTestOverride = true;
		reconcileBoss.PinnedDefinitionRevision = activeRevision;
		pinFixture->Brain.Update(
			reconcileBoss,
			pinFixture->ReconcilePlayers,
			*candidateGeneration,
			valtanRoom->m_ServerNavigation,
			1.f / 30.f,
			20u,
			{},
			pinFixture->DamageEvents,
			candidateGeneration.get(),
			2u);

		auto reconciledOccurrence = reconcileBoss.MechanicOccurrences.begin();

		for (; reconciledOccurrence != reconcileBoss.MechanicOccurrences.end(); ++reconciledOccurrence)
		{
			const SERVER_BOSS_MECHANIC_OCCURRENCE& occurrence = *reconciledOccurrence;

			if ("VALTAN_ARMOR_BREAK_OPENING" == occurrence.strPatternId)
			{
				break;
			}
		}

		const bool reconciledBelowThresholdWithoutTarget =
			reconcileBoss.MechanicOccurrences.end() != reconciledOccurrence &&
			SERVER_BOSS_MECHANIC_STATE::QUEUED == reconciledOccurrence->eState &&
			candidateRevision == reconciledOccurrence->PinnedDefinitionRevision && reconcileBoss.strPatternId.empty();

		pinFixture->ReconcilePlayers.emplace(pinFixture->Target.iPlayerId, pinFixture->Target);
		pinFixture->Brain.Update(
			reconcileBoss,
			pinFixture->ReconcilePlayers,
			*candidateGeneration,
			valtanRoom->m_ServerNavigation,
			1.f / 30.f,
			21u,
			{},
			pinFixture->DamageEvents,
			candidateGeneration.get(),
			2u);

		const bool delayedReconciledOccurrenceUsesCandidate =
			reconcileBoss.MechanicOccurrences.end() != reconciledOccurrence &&
			SERVER_BOSS_MECHANIC_STATE::ACTIVE == reconciledOccurrence->eState &&
			"VALTAN_ARMOR_BREAK_OPENING" == reconcileBoss.strPatternId &&
			candidateRevision == reconcileBoss.PinnedDefinitionRevision;

		tests.Require(
			reconciledBelowThresholdWithoutTarget && delayedReconciledOccurrenceUsesCandidate,
			"Reconcile an untriggered threshold below current HP on generation change and pin delayed consumption to the evaluating catalog");

		/* Keep occurrence execution on A while changing the non-transition armour
		break from 159 to 158 in B. Falling to 159 must not be interpreted by A's
		threshold table; the exact 158 crossing must queue one B occurrence and
		pin B. The 109 phase boundary is independently topology-locked below. */
		const fs::path thresholdRoot = fs::temp_directory_path() / (L"LostArkValtanThresholdGenerationContract-" +
																	std::to_wstring(GetCurrentProcessId()));
		error_code thresholdError;
		fs::remove_all(thresholdRoot, thresholdError);
		fs::create_directories(thresholdRoot, thresholdError);
		string thresholdBootstrapText = bootstrapText;
		const string thresholdA =
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_ARMOR_BREAK_OPENING\tvaltan.mechanic.armor-break-opening\tHEALTH_BAR\t0\t0\t159\t1\t0\t0\t0\t100\t4\tANY\tANY\t0";
		const string thresholdB =
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_ARMOR_BREAK_OPENING\tvaltan.mechanic.armor-break-opening\tHEALTH_BAR\t0\t0\t158\t1\t0\t0\t0\t100\t4\tANY\tANY\t0";
		const size_t thresholdRowAt = thresholdBootstrapText.find(thresholdA);

		if (string::npos != thresholdRowAt)
		{
			thresholdBootstrapText.replace(thresholdRowAt, thresholdA.size(), thresholdB);
		}

		const fs::path thresholdBootstrap = thresholdRoot / L"Gameplay.bootstrap";

		if (!thresholdError && string::npos != thresholdRowAt)
		{
			ofstream stream(thresholdBootstrap, std::ios::binary | std::ios::trunc);
			stream.write(thresholdBootstrapText.data(), static_cast<std::streamsize>(thresholdBootstrapText.size()));
		}

		GameplayDataRevision thresholdBootstrapRevision{};
		GameplayDataRevision thresholdDefinitionRevision = candidateRevision;
		thresholdDefinitionRevision.Bytes[8] ^= 0x40u;

		if (!thresholdDefinitionRevision.Is_Valid() || thresholdDefinitionRevision == activeRevision ||
			thresholdDefinitionRevision == candidateRevision)
		{
			thresholdDefinitionRevision.Bytes[9] ^= 1u;
		}

		string thresholdStatus;
		auto thresholdGeneration = std::make_shared<CGameplayCatalog>();
		const bool thresholdAdmissionInputsReady = !thresholdError && string::npos != thresholdRowAt;
		bool thresholdGenerationLoaded = false;

		if (thresholdAdmissionInputsReady)
		{
			// Hashing and catalog validation have sizeable but bounded call trees. Keep
			// this synthetic second generation off the already-large contract-test
			// driver frame so the executable remains valid on the default 1 MiB
			// Windows thread stack used by production Server.exe.
			// CServerGameplayContractRunner::Run_RevisionProtocol에서 별도 스택에서 체력 임계값용 데이터 세대를 읽을 때 사용할 입력과 결과 보관 위치를 묶는다.
			struct THRESHOLD_GENERATION_LOAD_CONTEXT final
			{
				shared_ptr<CGameplayCatalog>* pGeneration = nullptr;
				const fs::path* pBootstrap = nullptr;
				GameplayDataRevision* pBootstrapRevision = nullptr;
				const GameplayDataRevision* pDefinitionRevision = nullptr;
				string* pStatus = nullptr;
				bool isLoaded = false;
			};

			THRESHOLD_GENERATION_LOAD_CONTEXT loadContext{
				&thresholdGeneration,
				&thresholdBootstrap,
				&thresholdBootstrapRevision,
				&thresholdDefinitionRevision,
				&thresholdStatus,
				false};

			struct TEST_LOAD_THRESHOLD_GENERATION final
			{
				static void Run(void* opaque)
				{
					THRESHOLD_GENERATION_LOAD_CONTEXT& context =
						*static_cast<THRESHOLD_GENERATION_LOAD_CONTEXT*>(opaque);

					context.isLoaded = CGameData_Manager::Hash_GameplayFileForAdmission(
										   *context.pBootstrap,
										   *context.pBootstrapRevision,
										   *context.pStatus) &&
									   (*context.pGeneration)
										   ->Load_FromBootstrap(
											   *context.pBootstrap,
											   *context.pBootstrapRevision,
											   *context.pDefinitionRevision);
				}
			};

			const auto loadThresholdGeneration = &TEST_LOAD_THRESHOLD_GENERATION::Run;
			thresholdGenerationLoaded =
				Run_WithContractWorkerStack(loadThresholdGeneration, &loadContext) && loadContext.isLoaded;
		}

		tests.Require(
			thresholdGenerationLoaded &&
				159u == CRevisionProtocolChecks::Find_HealthThreshold(*baseGeneration, "VALTAN_ARMOR_BREAK_OPENING") &&
				158u ==
					CRevisionProtocolChecks::Find_HealthThreshold(*thresholdGeneration, "VALTAN_ARMOR_BREAK_OPENING"),
			"Stage exact A159 and B158 non-transition threshold generations for routing");
		SERVER_WORLD_ENTITY& thresholdBoss = pinFixture->ThresholdBoss;
		thresholdBoss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		thresholdBoss.strArchetypeId = "BOSS_VALTAN";
		thresholdBoss.strEncounterId = "ENCOUNTER_VALTAN";
		thresholdBoss.iCurrentHp = 59625u;
		thresholdBoss.iMaximumHp = 60000u;
		thresholdBoss.iMaximumHealthBars = 160u;
		thresholdBoss.iLastEvaluatedHealthBar = 160u;
		thresholdBoss.iLastHealthMechanicGenerationEpoch = 1u;
		thresholdBoss.iPhase = 1u;
		thresholdBoss.fPositionX = 151.f;
		thresholdBoss.fPositionY = 22.97f;
		thresholdBoss.fPositionZ = -122.f;
		thresholdBoss.fEngageDistance = 35.f;
		thresholdBoss.fMoveSpeed = 3.f;
		thresholdBoss.bIntroPatternConsumed = true;
		thresholdBoss.bAutomaticPatternSequenceTestOverride = true;
		thresholdBoss.PinnedDefinitionRevision = activeRevision;
		pinFixture->ReconcilePlayers.clear();

		if (thresholdGenerationLoaded)
		{
			const auto* definitions = thresholdGeneration->Find_BossPatterns("ENCOUNTER_VALTAN");

			if (nullptr != definitions)
			{
				for (const BOSS_PATTERN_DEFINITION& definition : *definitions)
				{
					if (BOSS_PATTERN_SELECTION::HEALTH_BAR != definition.eSelection ||
						"VALTAN_ARMOR_BREAK_OPENING" == definition.strPatternId)
					{
						continue;
					}

					SERVER_BOSS_MECHANIC_OCCURRENCE completed{};
					completed.strPatternId = definition.strPatternId;
					completed.PinnedDefinitionRevision = thresholdDefinitionRevision;
					completed.eState = SERVER_BOSS_MECHANIC_STATE::COMPLETED;
					completed.iTriggerHealthBar = definition.iTriggerHealthBar;
					thresholdBoss.MechanicOccurrences.push_back(std::move(completed));
				}
			}

			pinFixture->Brain.Update(
				thresholdBoss,
				pinFixture->ReconcilePlayers,
				*baseGeneration,
				valtanRoom->m_ServerNavigation,
				1.f / 30.f,
				30u,
				{},
				pinFixture->DamageEvents,
				thresholdGeneration.get(),
				2u);
		}

		const bool oldOnlyCrossingDidNotQueue =
			thresholdGenerationLoaded && 0u == CRevisionProtocolChecks::Count_ThresholdOccurrence(thresholdBoss) &&
			159u == thresholdBoss.iLastEvaluatedHealthBar && 2u == thresholdBoss.iLastHealthMechanicGenerationEpoch;

		tests.Require(
			oldOnlyCrossingDidNotQueue,
			"Ignore the old A159-only crossing while active B owns threshold evaluation");
		thresholdBoss.iCurrentHp = 59250u;

		if (thresholdGenerationLoaded)
		{
			pinFixture->Brain.Update(
				thresholdBoss,
				pinFixture->ReconcilePlayers,
				*baseGeneration,
				valtanRoom->m_ServerNavigation,
				1.f / 30.f,
				31u,
				{},
				pinFixture->DamageEvents,
				thresholdGeneration.get(),
				2u);
		}

		auto thresholdOccurrence = thresholdBoss.MechanicOccurrences.begin();

		for (; thresholdOccurrence != thresholdBoss.MechanicOccurrences.end(); ++thresholdOccurrence)
		{
			const SERVER_BOSS_MECHANIC_OCCURRENCE& occurrence = *thresholdOccurrence;

			if ("VALTAN_ARMOR_BREAK_OPENING" == occurrence.strPatternId)
			{
				break;
			}
		}

		const bool activeCrossingQueuedExactCandidate =
			1u == CRevisionProtocolChecks::Count_ThresholdOccurrence(thresholdBoss) &&
			thresholdBoss.MechanicOccurrences.end() != thresholdOccurrence &&
			158u == thresholdOccurrence->iTriggerHealthBar &&
			thresholdDefinitionRevision == thresholdOccurrence->PinnedDefinitionRevision;

		tests.Require(
			activeCrossingQueuedExactCandidate,
			"Evaluate new threshold crossings from active B while an old A occurrence catalog advances independently");
		fs::remove_all(thresholdRoot, thresholdError);

		{
			// Load()의 별도 staged 객체를 거치지 않고 같은 Catalog에 직접 재로드한다.
			// header/후반 검증이 거부한 후보의 무력화 scalar가 이전 정의에 섞이면 안 된다.
			auto reloadGeneration = std::make_shared<CGameplayCatalog>(*baseGeneration);
			const uint32_t previousStagger = reloadGeneration->Get_RaidStaggerMaximum();
			const GameplayDataRevision previousRevision = reloadGeneration->Get_ActiveRevision();
			const GameplayDataRevision previousPresentation = reloadGeneration->Get_ValtanPresentationGenerationId();
			const string previousExport = reloadGeneration->Export_BootstrapBytes();
			const auto malformed = CRevisionProtocolChecks::Load_BootstrapVariant(
				candidateRevision,
				L"raid-stagger-header-reject",
				"INVALID_BOOTSTRAP_HEADER\n",
				reloadGeneration,
				previousRevision);

			tests.Require(
				previousStagger > 0u && nullptr == malformed &&
					reloadGeneration->Get_RaidStaggerMaximum() == previousStagger &&
					reloadGeneration->Get_ActiveRevision() == previousRevision &&
					reloadGeneration->Get_ValtanPresentationGenerationId() == previousPresentation &&
					reloadGeneration->Export_BootstrapBytes() == previousExport &&
					reloadGeneration->Get_Status() == "Gameplay bootstrap header is invalid",
				"Direct catalog reload rejects a malformed header while preserving raid stagger and the admitted generation");

			string changedStaggerText = bootstrapText;
			const string staggerPrefix = "\nRAIDSTAGGER\t";
			const size_t staggerRow = changedStaggerText.find(staggerPrefix);
			const size_t staggerEnd =
				staggerRow == string::npos ? string::npos : changedStaggerText.find('\n', staggerRow + 1u);
			const bool staggerRowReady = previousStagger > 0u && previousStagger < 1000000000u &&
										 staggerRow != string::npos && staggerEnd != string::npos;

			if (staggerRowReady)
			{
				const size_t valueStart = staggerRow + staggerPrefix.size();
				changedStaggerText.replace(valueStart, staggerEnd - valueStart, std::to_string(previousStagger + 1u));

				if (changedStaggerText.back() != '\n')
				{
					changedStaggerText += '\n';
				}
			}

			const auto rejected = staggerRowReady ? CRevisionProtocolChecks::Load_BootstrapVariant(
														candidateRevision,
														L"raid-stagger-late-reject",
														changedStaggerText + "INVALID_TRAILING_ROW\n",
														reloadGeneration,
														previousRevision)
												  : nullptr;

			// 변경된 무력화 수치를 읽은 뒤 로드가 실패하도록 한다.
			// 실패 반환만 확인하면 이미 복사된 수치를 놓치므로 기존 레이드 값까지 원복됐는지 검사한다.
			tests.Require(
				staggerRowReady && nullptr == rejected &&
					reloadGeneration->Get_RaidStaggerMaximum() == previousStagger &&
					reloadGeneration->Get_ActiveRevision() == previousRevision &&
					reloadGeneration->Export_BootstrapBytes() == previousExport &&
					reloadGeneration->Get_Status() == "Gameplay bootstrap has trailing rows or missing definitions",
				"A late direct reload failure restores the previous raid stagger after reading a changed value");

			const auto committed = staggerRowReady ? CRevisionProtocolChecks::Load_BootstrapVariant(
														 candidateRevision,
														 L"raid-stagger-commit",
														 changedStaggerText,
														 reloadGeneration,
														 previousRevision)
												   : nullptr;

			tests.Require(
				nullptr != committed && reloadGeneration->Get_RaidStaggerMaximum() == previousStagger + 1u,
				"A valid direct reload commits a changed raid stagger after earlier rejections");
		}
		{

			const string koukuSourcePrefix = "PATTERNSOURCE\tENCOUNTER_KOUKUSAYDON_G1\tKOUKUSAYDON_G1_PATTERN_1\t";
			string zeroSourceText = bootstrapText;
			const bool zeroSourceReady = CRevisionProtocolChecks::Zero_SourceAction(zeroSourceText, koukuSourcePrefix);
			const auto zeroSourceCatalog = zeroSourceReady ? CRevisionProtocolChecks::Load_BootstrapVariant(
																 candidateRevision,
																 L"kouku-source-action-zero",
																 zeroSourceText)
														   : nullptr;
			const auto* zeroSourcePatterns = nullptr == zeroSourceCatalog
												 ? nullptr
												 : zeroSourceCatalog->Find_BossPatterns("ENCOUNTER_KOUKUSAYDON_G1");

			const bool preservedZero =
				nullptr != zeroSourcePatterns &&
				CRevisionProtocolChecks::Has_ZeroSourcePatterns(zeroSourcePatterns->begin(), zeroSourcePatterns->end());
			string duplicateZeroText = zeroSourceText;
			const size_t sourceAt = duplicateZeroText.find(koukuSourcePrefix);
			const size_t sourceEnd = string::npos == sourceAt ? string::npos : duplicateZeroText.find('\n', sourceAt);

			if (string::npos != sourceEnd)
			{
				duplicateZeroText.insert(sourceEnd + 1u, duplicateZeroText.substr(sourceAt, sourceEnd - sourceAt + 1u));
			}

			auto duplicateZeroCatalog = std::make_shared<CGameplayCatalog>();
			const bool duplicateRejected =
				string::npos != sourceEnd &&
				nullptr == CRevisionProtocolChecks::Load_BootstrapVariant(
							   candidateRevision,
							   L"kouku-source-action-zero-duplicate",
							   duplicateZeroText,
							   duplicateZeroCatalog) &&
				duplicateZeroCatalog->Get_Status() == "Boss pattern source timing has no owner or is duplicated";

			tests.Require(
				preservedZero && duplicateRejected,
				"Load referenced Kouku action zero and reject duplicate zero-valued source rows");
		}
		string truncatedMotionBootstrap = bootstrapText;
		const string motionRowPrefix = "PATTERNMOTION\tENCOUNTER_VALTAN\tVALTAN_HIGH_JUMP\t";
		const size_t motionRowAt = truncatedMotionBootstrap.find(motionRowPrefix);
		const size_t motionRowEnd =
			string::npos == motionRowAt ? string::npos : truncatedMotionBootstrap.find('\n', motionRowAt);
		size_t tenthMotionTab = motionRowAt;

		for (uint32_t tabIndex = 0u; tabIndex < 10u && string::npos != tenthMotionTab; ++tabIndex)
		{
			tenthMotionTab = truncatedMotionBootstrap.find('\t', 0u == tabIndex ? tenthMotionTab : tenthMotionTab + 1u);
		}

		const bool madeTruncatedMotionRow = string::npos != motionRowAt && string::npos != motionRowEnd &&
											string::npos != tenthMotionTab && tenthMotionTab < motionRowEnd;

		if (madeTruncatedMotionRow)
		{
			truncatedMotionBootstrap.erase(tenthMotionTab, motionRowEnd - tenthMotionTab);
		}

		auto motionRollbackCatalog = std::make_shared<CGameplayCatalog>();
		const bool motionRollbackBaselineLoaded = motionRollbackCatalog->Load();
		const GameplayDataRevision motionRollbackRevision = motionRollbackCatalog->Get_ActiveRevision();
		const bool rejectedTruncatedMotionRow =
			madeTruncatedMotionRow && motionRollbackBaselineLoaded &&
			nullptr == CRevisionProtocolChecks::Load_BootstrapVariant(
						   candidateRevision,
						   L"truncated-pattern-motion",
						   truncatedMotionBootstrap,
						   motionRollbackCatalog) &&
			motionRollbackRevision == motionRollbackCatalog->Get_ActiveRevision() &&
			string::npos != motionRollbackCatalog->Get_Status().find("Boss pattern motion row is invalid");

		tests.Require(
			rejectedTruncatedMotionRow,
			"Reject a truncated PATTERNMOTION row and preserve the active gameplay generation");

		// The packaged Product order is user authored. Build small admitted variants
		// from its definitions instead of assuming the old fixed 28-step program.
		vector<string> publishedSequenceRows;
		istringstream publishedRows(bootstrapText);

		for (string row; std::getline(publishedRows, row);)
		{
			if (!row.empty() && '\r' == row.back())
			{
				row.pop_back();
			}

			if (row.starts_with("PATTERNSEQUENCE\tENCOUNTER_VALTAN\t") ||
				row.starts_with("PATTERNSEQUENCESTEP\tENCOUNTER_VALTAN\t"))
			{
				publishedSequenceRows.push_back(std::move(row));
			}
		}

		const vector<string> maximumSequenceOrder(MAX_VALTAN_PATTERN_FLOW_SLOTS, "VALTAN_WHIRLWIND");
		const string maximumSequenceBootstrap = CRevisionProtocolChecks::Make_ProductSequenceBootstrap(
			bootstrapText,
			publishedSequenceRows,
			"sequence.valtan.contract.maximum",
			maximumSequenceOrder);
		const auto maximumSequenceCatalog = CRevisionProtocolChecks::Load_BootstrapVariant(
			candidateRevision,
			L"sequence-maximum",
			maximumSequenceBootstrap);
		const BOSS_PATTERN_SEQUENCE_DEFINITION* maximumLoadedSequence =
			nullptr == maximumSequenceCatalog ? nullptr
											  : maximumSequenceCatalog->Find_BossPatternSequence("ENCOUNTER_VALTAN");

		tests.Require(
			nullptr != maximumLoadedSequence && maximumLoadedSequence->PatternIds == maximumSequenceOrder &&
				maximumLoadedSequence->iExpectedStepCount == MAX_VALTAN_PATTERN_FLOW_SLOTS,
			"Load the maximum 255-step saved Product sequence");

		const vector<string> overflowSequenceOrder(MAX_VALTAN_PATTERN_FLOW_SLOTS + 1u, "VALTAN_WHIRLWIND");
		const string overflowSequenceBootstrap = CRevisionProtocolChecks::Make_ProductSequenceBootstrap(
			bootstrapText,
			publishedSequenceRows,
			"sequence.valtan.contract.overflow",
			overflowSequenceOrder);
		const vector<string> repeatOrder{"VALTAN_WHIRLWIND", "VALTAN_FIST_IN_OUT", "VALTAN_WHIRLWIND"};
		const string sequenceBootstrap = CRevisionProtocolChecks::Make_ProductSequenceBootstrap(
			bootstrapText,
			publishedSequenceRows,
			"sequence.valtan.contract.repeat",
			repeatOrder);
		const string sequenceHeader = "PATTERNSEQUENCE\tENCOUNTER_VALTAN\tsequence.valtan.contract.repeat\t"
									  "ORDERED_ONCE_THEN_IDLE\t100\t3";
		const vector<string> sequenceSteps{
			"PATTERNSEQUENCESTEP\tENCOUNTER_VALTAN\tsequence.valtan.contract.repeat\t0\tVALTAN_WHIRLWIND",
			"PATTERNSEQUENCESTEP\tENCOUNTER_VALTAN\tsequence.valtan.contract.repeat\t1\tVALTAN_FIST_IN_OUT",
			"PATTERNSEQUENCESTEP\tENCOUNTER_VALTAN\tsequence.valtan.contract.repeat\t2\tVALTAN_WHIRLWIND"};
		string nonUniformSequenceBootstrap = sequenceBootstrap;
		bool madeNonUniformSequence = CRevisionProtocolChecks::Replace_BootstrapRow(
			nonUniformSequenceBootstrap,
			sequenceSteps[0u],
			sequenceSteps[0u] + "\t100");

		madeNonUniformSequence = CRevisionProtocolChecks::Replace_BootstrapRow(
									 nonUniformSequenceBootstrap,
									 sequenceSteps[1u],
									 sequenceSteps[1u] + "\t900") &&
								 madeNonUniformSequence;
		madeNonUniformSequence = CRevisionProtocolChecks::Replace_BootstrapRow(
									 nonUniformSequenceBootstrap,
									 sequenceSteps[2u],
									 sequenceSteps[2u] + "\t0") &&
								 madeNonUniformSequence;

		const auto nonUniformSequenceCatalog = CRevisionProtocolChecks::Load_BootstrapVariant(
			candidateRevision,
			L"sequence-non-uniform-pursuit",
			nonUniformSequenceBootstrap);
		const BOSS_PATTERN_SEQUENCE_DEFINITION* nonUniformSequence =
			nullptr == nonUniformSequenceCatalog
				? nullptr
				: nonUniformSequenceCatalog->Find_BossPatternSequence("ENCOUNTER_VALTAN");

		tests.Require(
			madeNonUniformSequence && nullptr != nonUniformSequence &&
				vector<uint32_t>{100u, 900u} == nonUniformSequence->TransitionPursuitMs &&
				vector<uint32_t>{3u, 27u} == nonUniformSequence->TransitionPursuitTicks,
			"Load distinct pursuit timing for each saved Product sequence transition");
		string missingSequenceBootstrap = sequenceBootstrap;
		bool removedSequence = CRevisionProtocolChecks::Remove_BootstrapRow(missingSequenceBootstrap, sequenceHeader);

		for (const string& row : sequenceSteps)
		{
			removedSequence =
				CRevisionProtocolChecks::Remove_BootstrapRow(missingSequenceBootstrap, row) && removedSequence;
		}

		string missingSequenceStepBootstrap = sequenceBootstrap;
		const bool removedFinalSequenceStep =
			CRevisionProtocolChecks::Remove_BootstrapRow(missingSequenceStepBootstrap, sequenceSteps.back());
		string invalidSequencePursuitBootstrap = sequenceBootstrap;
		const bool madeInvalidSequencePursuit = CRevisionProtocolChecks::Replace_BootstrapRow(
			invalidSequencePursuitBootstrap,
			sequenceHeader,
			"PATTERNSEQUENCE\tENCOUNTER_VALTAN\tsequence.valtan.contract.repeat\t"
			"ORDERED_ONCE_THEN_IDLE\t0\t3");
		string duplicateSequenceStepBootstrap = sequenceBootstrap;
		const bool madeDuplicateSequenceStep = CRevisionProtocolChecks::Replace_BootstrapRow(
			duplicateSequenceStepBootstrap,
			sequenceSteps[1u],
			"PATTERNSEQUENCESTEP\tENCOUNTER_VALTAN\tsequence.valtan.contract.repeat\t0\tVALTAN_FIST_IN_OUT");
		string nonContiguousSequenceBootstrap = sequenceBootstrap;
		const bool madeNonContiguousSequence = CRevisionProtocolChecks::Replace_BootstrapRow(
			nonContiguousSequenceBootstrap,
			sequenceSteps[1u],
			"PATTERNSEQUENCESTEP\tENCOUNTER_VALTAN\tsequence.valtan.contract.repeat\t2\tVALTAN_FIST_IN_OUT");
		string outOfBoundsSequenceBootstrap = sequenceBootstrap;
		const bool madeOutOfBoundsSequence = CRevisionProtocolChecks::Replace_BootstrapRow(
			outOfBoundsSequenceBootstrap,
			sequenceSteps[2u],
			"PATTERNSEQUENCESTEP\tENCOUNTER_VALTAN\tsequence.valtan.contract.repeat\t3\tVALTAN_WHIRLWIND");
		string unknownSequenceStepBootstrap = sequenceBootstrap;
		const bool madeUnknownSequenceStep = CRevisionProtocolChecks::Replace_BootstrapRow(
			unknownSequenceStepBootstrap,
			sequenceSteps[1u],
			"PATTERNSEQUENCESTEP\tENCOUNTER_VALTAN\tsequence.valtan.contract.repeat\t1\tVALTAN_UNKNOWN_SEQUENCE_STEP");
		const string dashTimeoutRecoveryRow = "PATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\tVALTAN_DASH_CHARGE\t"
											  "valtan.attack.dash-charge.active\tTIMEOUT\t";
		string divergentDashRecoveryBootstrap = bootstrapText;
		const bool madeDivergentDashRecovery = CRevisionProtocolChecks::Replace_BootstrapRow(
			divergentDashRecoveryBootstrap,
			dashTimeoutRecoveryRow,
			"PATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\tVALTAN_DASH_CHARGE\t"
			"valtan.attack.dash-charge.active\tTIMEOUT\tvaltan.unknown.recovery");
		const string counterProxyRow = "PATTERNSTAGECOUNTERPROXY\tENCOUNTER_VALTAN\tVALTAN_TRASH\t"
									   "valtan.sequence.center-trash-rush-if.step-07\t"
									   "BOSS_LOCAL_CIRCLE\t1\t0\t2.25\t0";
		string invalidPartDamageBootstrap = bootstrapText;
		const bool madeInvalidPartDamage = CRevisionProtocolChecks::Replace_BootstrapRow(
			invalidPartDamageBootstrap,
			counterProxyRow,
			"PATTERNSTAGEPARTDAMAGE\tENCOUNTER_VALTAN\tVALTAN_DASH_CHARGE\t"
			"valtan.attack.dash-charge.recovery\tUNKNOWN");
		string invalidCounterProxyBootstrap = bootstrapText;
		const bool madeInvalidCounterProxy = CRevisionProtocolChecks::Replace_BootstrapRow(
			invalidCounterProxyBootstrap,
			counterProxyRow,
			"PATTERNSTAGECOUNTERPROXY\tENCOUNTER_VALTAN\tVALTAN_TRASH\t"
			"valtan.sequence.center-trash-rush-if.step-07\t"
			"BOSS_LOCAL_CIRCLE\t1\t0\t21\t0");
		const string forwardArcRow = "PATTERNSTAGECOUNTERPROXY\tENCOUNTER_VALTAN\tVALTAN_TRIPLE_COUNTER\t"
									 "valtan.reactive.triple-counter.first\t"
									 "BOSS_FORWARD_ARC\t0\t0\t0\t180";
		string invalidForwardArcBootstrap = bootstrapText;
		const bool madeInvalidForwardArc = CRevisionProtocolChecks::Replace_BootstrapRow(
			invalidForwardArcBootstrap,
			forwardArcRow,
			"PATTERNSTAGECOUNTERPROXY\tENCOUNTER_VALTAN\tVALTAN_TRIPLE_COUNTER\t"
			"valtan.reactive.triple-counter.first\t"
			"BOSS_FORWARD_ARC\t0\t0\t1\t180");
		const string magicResponseRow = "PATTERNSTAGERESPONSE\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
										"valtan.authoring.stagger-slot.channel\t"
										"ACCUMULATED_HEALTH_DAMAGE\t1000";
		string invalidMagicResponseBootstrap = bootstrapText;
		const bool madeInvalidMagicResponse = CRevisionProtocolChecks::Replace_BootstrapRow(
			invalidMagicResponseBootstrap,
			magicResponseRow,
			"PATTERNSTAGERESPONSE\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
			"valtan.authoring.stagger-slot.channel\tUNKNOWN\t1000");
		string zeroMagicResponseBootstrap = bootstrapText;
		const bool madeZeroMagicResponse = CRevisionProtocolChecks::Replace_BootstrapRow(
			zeroMagicResponseBootstrap,
			magicResponseRow,
			"PATTERNSTAGERESPONSE\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
			"valtan.authoring.stagger-slot.channel\t"
			"ACCUMULATED_HEALTH_DAMAGE\t0");
		const string magicVerticalOffsetRow = "PATTERNSTAGEVERTICALOFFSET\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
											  "valtan.authoring.stagger-slot.channel\t0.5";
		string zeroMagicVerticalOffsetBootstrap = bootstrapText;
		const bool madeZeroMagicVerticalOffset = CRevisionProtocolChecks::Replace_BootstrapRow(
			zeroMagicVerticalOffsetBootstrap,
			magicVerticalOffsetRow,
			"PATTERNSTAGEVERTICALOFFSET\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
			"valtan.authoring.stagger-slot.channel\t0");
		const string magicFollowupRow = "PATTERNSTAGEFOLLOWUP\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
										"valtan.authoring.stagger-slot.channel\t"
										"HEALTH_DAMAGE_THRESHOLD_REACHED\tVALTAN_GROGGY_FOLLOWUP";
		string unknownMagicFollowupBootstrap = bootstrapText;
		const bool madeUnknownMagicFollowup = CRevisionProtocolChecks::Replace_BootstrapRow(
			unknownMagicFollowupBootstrap,
			magicFollowupRow,
			"PATTERNSTAGEFOLLOWUP\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
			"valtan.authoring.stagger-slot.channel\t"
			"HEALTH_DAMAGE_THRESHOLD_REACHED\tVALTAN_UNKNOWN_FOLLOWUP");
		string selfMagicFollowupBootstrap = bootstrapText;
		const bool madeSelfMagicFollowup = CRevisionProtocolChecks::Replace_BootstrapRow(
			selfMagicFollowupBootstrap,
			magicFollowupRow,
			"PATTERNSTAGEFOLLOWUP\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
			"valtan.authoring.stagger-slot.channel\t"
			"HEALTH_DAMAGE_THRESHOLD_REACHED\tVALTAN_STAGGER_SLOT");
		const string magicTimeoutRow = "PATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
									   "valtan.authoring.stagger-slot.channel\tTIMEOUT\t"
									   "valtan.authoring.stagger-slot.final-attack";
		string bothMagicBranchKindsBootstrap = bootstrapText;
		const bool madeBothMagicBranchKinds = CRevisionProtocolChecks::Replace_BootstrapRow(
			bothMagicBranchKindsBootstrap,
			magicTimeoutRow,
			"PATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\tVALTAN_STAGGER_SLOT\t"
			"valtan.authoring.stagger-slot.channel\t"
			"HEALTH_DAMAGE_THRESHOLD_REACHED\t"
			"valtan.authoring.stagger-slot.final-attack");
		const string groggyTerminalRow = "PATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\tVALTAN_GROGGY_FOLLOWUP\t"
										 "valtan.followup.groggy.active\tTIMEOUT\t-";
		string cyclicMagicFollowupBootstrap = bootstrapText;
		const bool madeCyclicMagicFollowup = CRevisionProtocolChecks::Replace_BootstrapRow(
			cyclicMagicFollowupBootstrap,
			groggyTerminalRow,
			"PATTERNSTAGEFOLLOWUP\tENCOUNTER_VALTAN\tVALTAN_GROGGY_FOLLOWUP\t"
			"valtan.followup.groggy.active\tTIMEOUT\tVALTAN_STAGGER_SLOT");
		const string rearTargetPolicyRow = "PATTERNPOLICY\tENCOUNTER_VALTAN\tVALTAN_CATCH_BREATH\t"
										   "NORMAL\t1\t3\tLOCK_RANDOM_ALIVE_BEHIND_ON_START\t"
										   "LOCK_FACING_ON_START";
		string invalidRearTargetPolicyBootstrap = bootstrapText;
		const bool madeInvalidRearTargetPolicy = CRevisionProtocolChecks::Replace_BootstrapRow(
			invalidRearTargetPolicyBootstrap,
			rearTargetPolicyRow,
			"PATTERNPOLICY\tENCOUNTER_VALTAN\tVALTAN_CATCH_BREATH\t"
			"NORMAL\t1\t3\tLOCK_RANDOM_ALIVE_BEHIND_ON_START_BROKEN\t"
			"LOCK_FACING_ON_START");
		const string trashCounterStagePrefix = "PATTERNSTAGE\tENCOUNTER_VALTAN\tVALTAN_TRASH\t6\tSTEP_07\t"
											   "valtan.sequence.center-trash-rush-if.step-07\tWINDUP\t1000";
		string invalidTrashCounterKindBootstrap = bootstrapText;
		const bool madeInvalidTrashCounterKind = CRevisionProtocolChecks::Replace_BootstrapRow(
			invalidTrashCounterKindBootstrap,
			trashCounterStagePrefix,
			"PATTERNSTAGE\tENCOUNTER_VALTAN\tVALTAN_TRASH\t6\tSTEP_07\t"
			"valtan.sequence.center-trash-rush-if.step-07\tACTIVE\t1000");
		const string trashGroggyExitRow = "PATTERNSTAGEACTION\tENCOUNTER_VALTAN\tVALTAN_TRASH\t"
										  "valtan.sequence.center-trash-rush-if.groggy\t2\tEXIT\t"
										  "SET_BOSS_FLAG\tboss.flag.groggy\t0\t0";
		string unpairedTrashGroggyBootstrap = bootstrapText;
		const bool removedTrashGroggyExit =
			CRevisionProtocolChecks::Remove_BootstrapRow(unpairedTrashGroggyBootstrap, trashGroggyExitRow);
		const string trashCounterBranchRow = "PATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\tVALTAN_TRASH\t"
											 "valtan.sequence.center-trash-rush-if.step-07\tCOUNTER_HIT\t"
											 "valtan.sequence.center-trash-rush-if.groggy";
		string crossPatternTrashCounterBootstrap = bootstrapText;
		const bool madeCrossPatternTrashCounter = CRevisionProtocolChecks::Replace_BootstrapRow(
			crossPatternTrashCounterBootstrap,
			trashCounterBranchRow,
			"PATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\tVALTAN_TRASH\t"
			"valtan.sequence.center-trash-rush-if.step-07\tCOUNTER_HIT\t"
			"valtan.sequence.rush-if.groggy");
		const string trashCounterTimeoutRow = "PATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\tVALTAN_TRASH\t"
											  "valtan.sequence.center-trash-rush-if.step-07\tTIMEOUT\t"
											  "valtan.sequence.center-trash-rush-if.step-08";
		string duplicateTrashCounterBranchBootstrap = bootstrapText;
		const bool madeDuplicateTrashCounterBranch = CRevisionProtocolChecks::Replace_BootstrapRow(
			duplicateTrashCounterBranchBootstrap,
			trashCounterTimeoutRow,
			trashCounterBranchRow);
		const string portalVolleyRow = "PATTERNSTAGEVOLLEY\tENCOUNTER_VALTAN\t"
									   "VALTAN_GHOST_PORTAL_ONCE\tvaltan.ghost.portal-once.active\t"
									   "0\tENTER\tcombatobject.valtan.ghost.portal-charge\t"
									   "BOSS_RELATIVE\t3\tRADIAL\t13.5\t30\t120\t0\t3\t1\t0\t"
									   "0\t0\t0\t0\tNONE";
		string wrappingPortalVolleyBootstrap = bootstrapText;
		const bool madeWrappingPortalVolley = CRevisionProtocolChecks::Replace_BootstrapRow(
			wrappingPortalVolleyBootstrap,
			portalVolleyRow,
			"PATTERNSTAGEVOLLEY\tENCOUNTER_VALTAN\t"
			"VALTAN_GHOST_PORTAL_ONCE\tvaltan.ghost.portal-once.active\t"
			"0\tENTER\tcombatobject.valtan.ghost.portal-charge\t"
			"BOSS_RELATIVE\t3\tRADIAL\t13.5\t30\t121\t0\t3\t1\t0\t"
			"0\t0\t0\t0\tNONE");
		string nonEquilateralPortalVolleyBootstrap = bootstrapText;
		const bool madeNonEquilateralPortalVolley = CRevisionProtocolChecks::Replace_BootstrapRow(
			nonEquilateralPortalVolleyBootstrap,
			portalVolleyRow,
			"PATTERNSTAGEVOLLEY\tENCOUNTER_VALTAN\t"
			"VALTAN_GHOST_PORTAL_ONCE\tvaltan.ghost.portal-once.active\t"
			"0\tENTER\tcombatobject.valtan.ghost.portal-charge\t"
			"BOSS_RELATIVE\t3\tRADIAL\t13.5\t30\t119\t0\t3\t1\t0\t"
			"0\t0\t0\t0\tNONE");
		const string highJumpVolleyRow = "PATTERNSTAGEVOLLEY\tENCOUNTER_VALTAN\tVALTAN_HIGH_JUMP\t"
										 "valtan.attack.high-jump.airborne\t0\tENTER\t"
										 "combatobject.valtan.high-jump.target-axe\tPER_ALIVE_PLAYER\t"
										 "1\tSINGLE\t0\t0\t0\t0\t36\t3\t0\t1333\t4\t14\t1\tBOSS_SPAWN_POSITION";
		string excessiveHighJumpScheduleBootstrap = bootstrapText;
		const bool madeExcessiveHighJumpSchedule = CRevisionProtocolChecks::Replace_BootstrapRow(
			excessiveHighJumpScheduleBootstrap,
			highJumpVolleyRow,
			"PATTERNSTAGEVOLLEY\tENCOUNTER_VALTAN\tVALTAN_HIGH_JUMP\t"
			"valtan.attack.high-jump.airborne\t0\tENTER\t"
			"combatobject.valtan.high-jump.target-axe\tPER_ALIVE_PLAYER\t"
			"1\tSINGLE\t0\t0\t0\t0\t36\t9\t500\t1333\t4\t14\t1\tBOSS_SPAWN_POSITION");

		tests.Require(
			madeWrappingPortalVolley && CRevisionProtocolChecks::Rejects_SequenceVariant(
											candidateRevision,
											L"volley-radial-wrap",
											wrappingPortalVolleyBootstrap,
											"Boss pattern stage volley layout is invalid"),
			"Reject a radial volley whose count and angle step wrap beyond 360 degrees");
		tests.Require(
			madeNonEquilateralPortalVolley && CRevisionProtocolChecks::Rejects_SequenceVariant(
												  candidateRevision,
												  L"volley-ghost-portal-non-equilateral",
												  nonEquilateralPortalVolleyBootstrap,
												  "exact simultaneous triangle volley"),
			"Reject a ghost portal volley that no longer owns the exact equilateral triangle");
		tests.Require(
			madeExcessiveHighJumpSchedule && CRevisionProtocolChecks::Rejects_SequenceVariant(
												 candidateRevision,
												 L"volley-spawn-count",
												 excessiveHighJumpScheduleBootstrap,
												 "Boss pattern stage volley row is invalid"),
			"Reject a volley schedule whose spawnCount exceeds eight");
		tests.Require(
			!overflowSequenceBootstrap.empty() && CRevisionProtocolChecks::Rejects_SequenceVariant(
													  candidateRevision,
													  L"sequence-overflow",
													  overflowSequenceBootstrap,
													  "sequence row is invalid"),
			"Reject a 256-step saved Product sequence and preserve the active gameplay generation");
		tests.Require(
			removedSequence && removedFinalSequenceStep && madeInvalidSequencePursuit && madeDuplicateSequenceStep &&
				madeNonContiguousSequence && madeOutOfBoundsSequence && madeUnknownSequenceStep &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"sequence-missing",
					missingSequenceBootstrap,
					"exclusive pattern sequence") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"sequence-final-step-missing",
					missingSequenceStepBootstrap,
					"tagged shape is incomplete") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"sequence-invalid-pursuit",
					invalidSequencePursuitBootstrap,
					"sequence row is invalid") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"sequence-duplicate",
					duplicateSequenceStepBootstrap,
					"ordered contract") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"sequence-non-contiguous",
					nonContiguousSequenceBootstrap,
					"ordered contract") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"sequence-out-of-bounds",
					outOfBoundsSequenceBootstrap,
					"ordered contract") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"sequence-unknown-step",
					unknownSequenceStepBootstrap,
					"ordered contract"),
			"Reject missing, invalid-pursuit, incomplete, duplicate-ordinal, non-contiguous, out-of-bounds or unknown sequence rows without replacing the active generation");
		tests.Require(
			madeDivergentDashRecovery && CRevisionProtocolChecks::Rejects_SequenceVariant(
											 candidateRevision,
											 L"dash-charge-divergent-recovery",
											 divergentDashRecoveryBootstrap,
											 "branch or action contract"),
			"Reject a Dash outcome whose target action is absent from its pinned pattern graph");
		tests.Require(
			madeInvalidPartDamage && madeInvalidCounterProxy && madeInvalidRearTargetPolicy &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"stage-part-damage-invalid",
					invalidPartDamageBootstrap,
					"part-damage row is invalid") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"stage-counter-proxy-invalid",
					invalidCounterProxyBootstrap,
					"counter-proxy geometry is invalid") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"rear-target-policy-invalid",
					invalidRearTargetPolicyBootstrap,
					"pattern policy row is invalid"),
			"Reject invalid Dash part-damage, trash counter-proxy, and rear-target policy refinements transactionally");
		tests.Require(
			madeInvalidForwardArc && madeInvalidMagicResponse && madeZeroMagicResponse && madeZeroMagicVerticalOffset &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"stage-forward-arc-invalid",
					invalidForwardArcBootstrap,
					"counter-proxy geometry is invalid") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"stage-response-unknown",
					invalidMagicResponseBootstrap,
					"stage response row is invalid") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"stage-response-zero",
					zeroMagicResponseBootstrap,
					"stage response row is invalid") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"pattern-stage-vertical-offset-zero",
					zeroMagicVerticalOffsetBootstrap,
					"vertical-offset row is invalid"),
			"Reject malformed forward-arc, accumulated-health response and Stage vertical-offset tagged rows transactionally");
		tests.Require(
			madeUnknownMagicFollowup && madeSelfMagicFollowup && madeBothMagicBranchKinds && madeCyclicMagicFollowup &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"magic-followup-unknown",
					unknownMagicFollowupBootstrap,
					"branch or action contract") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"magic-followup-self",
					selfMagicFollowupBootstrap,
					"branch or action contract") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"magic-followup-both",
					bothMagicBranchKindsBootstrap,
					"follow-up has no stage owner or is duplicated") &&
				CRevisionProtocolChecks::Rejects_SequenceVariant(
					candidateRevision,
					L"magic-followup-cycle",
					cyclicMagicFollowupBootstrap,
					"follow-up graph is cyclic or dangling"),
			"Reject unknown, self, local-plus-cross and cyclic magic-orb follow-up graphs without replacing the active generation");
		tests.Require(
			madeInvalidTrashCounterKind && CRevisionProtocolChecks::Rejects_SequenceVariant(
											   candidateRevision,
											   L"trash-counter-stage-kind",
											   invalidTrashCounterKindBootstrap,
											   "branch or action contract"),
			"Reject a non-WINDUP managed Counter stage without replacing the active generation");
		tests.Require(
			removedTrashGroggyExit && CRevisionProtocolChecks::Rejects_SequenceVariant(
										  candidateRevision,
										  L"trash-counter-groggy-unpaired",
										  unpairedTrashGroggyBootstrap,
										  "branch or action contract"),
			"Reject an unpaired managed Groggy flag without replacing the active generation");
		tests.Require(
			madeCrossPatternTrashCounter && CRevisionProtocolChecks::Rejects_SequenceVariant(
												candidateRevision,
												L"trash-counter-cross-pattern",
												crossPatternTrashCounterBootstrap,
												""),
			"Reject a cross-pattern managed Counter target without replacing the active generation");
		tests.Require(
			madeDuplicateTrashCounterBranch && CRevisionProtocolChecks::Rejects_SequenceVariant(
												   candidateRevision,
												   L"trash-counter-duplicate-branch",
												   duplicateTrashCounterBranchBootstrap,
												   "branch"),
			"Reject a duplicate managed Counter branch without replacing the active generation");

		const string finalePrefix =
			"PATTERNFINALE\tENCOUNTER_VALTAN\tVALTAN_GHOST_FINALE\tGHOST_PORTAL_LOOP\tBOSS_VALTAN_GHOST\t";
		const string finaleChildren = "\tVALTAN_WHIRLWIND\tVALTAN_FOUR_SLASH\tVALTAN_SEQUENCE_FOUR"
									  "\tVALTAN_CROSS";
		const string finaleRow = finalePrefix + "10\t10\t1" + finaleChildren;
		const string dynamicFinaleRow = finalePrefix + "10\t10\t2" + finaleChildren;
		string dynamicFinaleBootstrap = bootstrapText;
		const bool madeDynamicFinale =
			CRevisionProtocolChecks::Replace_BootstrapRow(dynamicFinaleBootstrap, finaleRow, dynamicFinaleRow);
		const auto dynamicFinaleCatalog = madeDynamicFinale ? CRevisionProtocolChecks::Load_BootstrapVariant(
																  candidateRevision,
																  L"finale-data-driven",
																  dynamicFinaleBootstrap)
															: nullptr;
		const auto* dynamicFinalePatterns =
			nullptr == dynamicFinaleCatalog ? nullptr : dynamicFinaleCatalog->Find_BossPatterns("ENCOUNTER_VALTAN");

		const auto dynamicFinale = nullptr == dynamicFinalePatterns ? vector<BOSS_PATTERN_DEFINITION>::const_iterator{}
																	: std::ranges::find(
																		  *dynamicFinalePatterns,
																		  "VALTAN_GHOST_FINALE",
																		  &BOSS_PATTERN_DEFINITION::strPatternId);

		tests.Require(
			nullptr != dynamicFinalePatterns && dynamicFinale != dynamicFinalePatterns->end() &&
				2u == dynamicFinale->Finale.iMaximumActiveGhosts &&
				dynamicFinale->Finale.GhostPatternIds ==
					vector<string>{"VALTAN_WHIRLWIND", "VALTAN_FOUR_SLASH", "VALTAN_SEQUENCE_FOUR", "VALTAN_CROSS"},
			"Load the canonical four-child finale pool and retain its authored capacity");
		tests.Require(
			nullptr != dynamicFinalePatterns && dynamicFinale != dynamicFinalePatterns->end() &&
				dynamicFinale->Finale.iAuxiliarySpawnIntervalMs == 5000u &&
				dynamicFinale->Finale.iPortalSpawnIntervalMs == 0u,
			"Retain the saved five-second auxiliary delay while disabling automatic triangle portals");

		const string intervalPrefix = "PATTERNFINALEINTERVAL\tENCOUNTER_VALTAN\tVALTAN_GHOST_FINALE\t";
		tests.Require(
			CRevisionProtocolChecks::Rejects_RuntimeRefinement(
				bootstrapText,
				candidateRevision,
				L"finale-aux-interval-overflow",
				intervalPrefix + "5000\t0",
				intervalPrefix + "600001\t0",
				"interval row is invalid") &&
				CRevisionProtocolChecks::Rejects_RuntimeRefinement(
					bootstrapText,
					candidateRevision,
					L"finale-portal-interval-overflow",
					intervalPrefix + "5000\t0",
					intervalPrefix + "5000\t600001",
					"interval row is invalid"),
			"Finale interval bounds reject malformed rows without replacing the active generation");
		tests.Require(
			CRevisionProtocolChecks::Rejects_RuntimeRefinement(
				bootstrapText,
				candidateRevision,
				L"finale-half-extent",
				finaleRow,
				finalePrefix + "0.5\t10\t1" + finaleChildren,
				"finale row is invalid") &&
				CRevisionProtocolChecks::Rejects_RuntimeRefinement(
					bootstrapText,
					candidateRevision,
					L"finale-maximum-active-zero",
					finaleRow,
					finalePrefix + "10\t10\t0" + finaleChildren,
					"finale row is invalid") &&
				CRevisionProtocolChecks::Rejects_RuntimeRefinement(
					bootstrapText,
					candidateRevision,
					L"finale-maximum-active-overflow",
					finaleRow,
					finalePrefix + "10\t10\t65" + finaleChildren,
					"finale row is invalid") &&
				CRevisionProtocolChecks::Rejects_RuntimeRefinement(
					bootstrapText,
					candidateRevision,
					L"finale-empty-children",
					finaleRow,
					finalePrefix + "10\t10\t1",
					"finale row is invalid") &&
				CRevisionProtocolChecks::Rejects_RuntimeRefinement(
					bootstrapText,
					candidateRevision,
					L"finale-duplicate-child",
					finaleRow,
					finalePrefix + "10\t10\t1\tVALTAN_WHIRLWIND\tVALTAN_FOUR_SLASH"
								   "\tVALTAN_SEQUENCE_FOUR\tVALTAN_CROSS\tVALTAN_CHARGE"
								   "\tVALTAN_CHARGE",
					"child pattern identity") &&
				CRevisionProtocolChecks::Rejects_RuntimeRefinement(
					bootstrapText,
					candidateRevision,
					L"finale-missing-child",
					finaleRow,
					finalePrefix + "10\t10\t1\tVALTAN_WHIRLWIND\tVALTAN_FOUR_SLASH"
								   "\tVALTAN_SEQUENCE_FOUR\tVALTAN_CROSS\tVALTAN_CHARGE"
								   "\tVALTAN_UNKNOWN_GHOST_ATTACK",
					"auxiliary skill pool is invalid"),
			"Finale rejects invalid ranges, empty/duplicate children and unresolved references transactionally");

		const string targetPortalRow =
			"PATTERNSTAGEMOTION\tENCOUNTER_VALTAN\tVALTAN_WARP\tvaltan.sequence.warp.step-02\tPORTAL_TARGET_RUSH\t300\t12.3076925\t16";
		const string cornerPortalPrefix =
			"PATTERNSTAGEMOTION\tENCOUNTER_VALTAN\tVALTAN_GHOST_FINALE\tvaltan.sequence.ghost-finale.step-02\tPORTAL_CROSS_ARENA\t";

		tests.Require(
			CRevisionProtocolChecks::Rejects_RuntimeRefinement(
				bootstrapText,
				candidateRevision,
				L"portal-target-speed",
				targetPortalRow,
				"PATTERNSTAGEMOTION\tENCOUNTER_VALTAN\tVALTAN_WARP\tvaltan.sequence.warp.step-02\tPORTAL_TARGET_RUSH\t300\t0\t16",
				"stage motion policy is invalid") &&
				CRevisionProtocolChecks::Rejects_RuntimeRefinement(
					bootstrapText,
					candidateRevision,
					L"portal-corner",
					cornerPortalPrefix + "0\t22\t22",
					cornerPortalPrefix + "4\t22\t22",
					"stage motion policy is invalid") &&
				CRevisionProtocolChecks::Rejects_RuntimeRefinement(
					bootstrapText,
					candidateRevision,
					L"portal-extent",
					cornerPortalPrefix + "0\t22\t22",
					cornerPortalPrefix + "0\t0.5\t22",
					"stage motion policy is invalid"),
			"Portal target and corner policies reject malformed rows without replacing the active generation");

		const string trashMissBranch =
			"PATTERNSTAGEBRANCH\tENCOUNTER_VALTAN\tVALTAN_TRASH\tvaltan.sequence.center-trash-rush-if.rush-miss\tTIMEOUT\t";

		tests.Require(
			CRevisionProtocolChecks::Rejects_RuntimeRefinement(
				bootstrapText,
				candidateRevision,
				L"trash-cycle",
				trashMissBranch + "valtan.sequence.center-trash-rush-if.recharge-wait-02",
				trashMissBranch + "valtan.sequence.center-trash-rush-if.step-07",
				"cyclic or dangling"),
			"Server rejects reintroduced trash retry cycles while preserving the previous immutable catalog");
		GameplayDataRevision repeatRevision = candidateRevision;
		repeatRevision.Bytes[0] ^= 0x25u;
		GameplayDataRevision reorderedRevision = candidateRevision;
		reorderedRevision.Bytes[0] ^= 0x52u;

		const vector<string> reorderedOrder{"VALTAN_FOUR_SLASH", "VALTAN_WHIRLWIND", "VALTAN_FIST_IN_OUT"};
		const auto repeatGeneration = CRevisionProtocolChecks::Load_BootstrapVariant(
			candidateRevision,
			L"sequence-repeated-occurrences",
			sequenceBootstrap,
			nullptr,
			repeatRevision);
		const auto reorderedGeneration = CRevisionProtocolChecks::Load_BootstrapVariant(
			candidateRevision,
			L"sequence-reordered-generation",
			CRevisionProtocolChecks::Make_ProductSequenceBootstrap(
				bootstrapText,
				publishedSequenceRows,
				"sequence.valtan.contract.reordered",
				reorderedOrder),
			nullptr,
			reorderedRevision);
		const bool repeatedStepsAdmitted =
			nullptr != repeatGeneration && nullptr != reorderedGeneration &&
			repeatGeneration->Find_BossPatternSequence("ENCOUNTER_VALTAN")->PatternIds == repeatOrder &&
			reorderedGeneration->Find_BossPatternSequence("ENCOUNTER_VALTAN")->PatternIds == reorderedOrder;

		tests.Require(
			repeatedStepsAdmitted,
			"Admit A/B/A as three distinct ordered Product occurrences without deduplicating pattern IDs");

		if (repeatedStepsAdmitted)
		{
			auto productRoomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA, repeatGeneration);
			CGameRoom& productRoom = *productRoomStorage;
			const bool activated = productRoom.Is_Ready() && productRoom.Activate_Encounter("boss.valtan.center");
			SERVER_WORLD_ENTITY* productBoss = productRoom.Find_TestBoss();
			SERVER_PLAYER productPlayer{};
			productPlayer.iPlayerId = 73601u;
			productPlayer.iNetEntityId = 73602u;
			productPlayer.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
			productPlayer.iCurrentHp = productPlayer.iMaximumHp = 1000000000u;
			productPlayer.isCombatReady = true;

			if (nullptr != productBoss)
			{
				productPlayer.fPositionX = productBoss->fPositionX + 2.f;
				productPlayer.fPositionY = productBoss->fPositionY;
				productPlayer.fPositionZ = productBoss->fPositionZ;
			}

			productRoom.m_Players.emplace(productPlayer.iPlayerId, productPlayer);
			productRoom.m_PlayerIdByEntityId.emplace(productPlayer.iNetEntityId, productPlayer.iPlayerId);
			productRoom.Tick(1.f / 30.f);

			const bool startedFirst = activated && nullptr != productBoss &&
									  productBoss->strPatternId == repeatOrder.front() &&
									  productBoss->ProductSequencePinnedDefinitionRevision == repeatRevision;
			string sequenceStatus;
			const bool committedDuringFirst =
				startedFirst &&
				productRoom.Stage_GameplayGeneration(73603u, repeatRevision, reorderedGeneration, sequenceStatus) &&
				productRoom.Commit_GameplayGeneration(73603u);
			vector<string> observed;
			uint32_t lastSequence = 0u;
			bool everyOldOccurrencePinned = committedDuringFirst;

			if (committedDuringFirst)
			{
				for (uint32_t tick = 0u; tick < 1500u && productRoom.Is_Ready(); ++tick)
				{
					if (!productBoss->strPatternId.empty() && productBoss->iPatternSequence != lastSequence)
					{
						observed.push_back(productBoss->strPatternId);
						lastSequence = productBoss->iPatternSequence;
					}

					everyOldOccurrencePinned = everyOldOccurrencePinned &&
											   productBoss->PinnedDefinitionRevision == repeatRevision &&
											   productBoss->ProductSequencePinnedDefinitionRevision == repeatRevision;

					if (productBoss->strPatternId.empty() && productBoss->iRotationStepIndex == repeatOrder.size())
					{
						break;
					}

					productRoom.Tick(1.f / 30.f);
				}
			}

			vector<GameplayDataRevision> sequencePins;
			const bool pinsBuilt = productRoom.Build_RequiredPinnedGameplayRevisions(sequencePins);
			productRoom.m_GameplayCatalog.Collect_Garbage(sequencePins);

			const auto terminalSequence = nullptr == productBoss ? 0u : productBoss->iPatternSequence;

			for (uint32_t tick = 0u; tick < 90u && productRoom.Is_Ready(); ++tick)
			{
				productRoom.Tick(1.f / 30.f);
			}

			const bool heldOldTerminal =
				pinsBuilt && nullptr != productBoss &&
				sequencePins.end() != std::find(sequencePins.begin(), sequencePins.end(), repeatRevision) &&
				productRoom.Resolve_ValtanGameplayCatalog(*productBoss) == repeatGeneration.get() &&
				productBoss->strPatternId.empty() && terminalSequence == productBoss->iPatternSequence &&
				productBoss->iRotationStepIndex == repeatOrder.size() &&
				SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == productBoss->PatternTerminalReceipt.eResult;

			tests.Require(
				committedDuringFirst && everyOldOccurrencePinned && observed == repeatOrder && heldOldTerminal,
				"A running Product sequence keeps A/B/A and its catalog through hot reload, pursuit gaps, duplicate occurrences and terminal idle");

			const bool reset =
				nullptr != productBoss &&
				productRoom.Reset_ValtanTestState(*productBoss, productRoom.m_iServerTick, sequenceStatus);
			const bool releasedAtReset = reset && !productBoss->ProductSequencePinnedDefinitionRevision.Is_Valid();
			observed.clear();
			lastSequence = nullptr == productBoss ? 0u : productBoss->iPatternSequence;
			bool everyNewOccurrencePinned = releasedAtReset;

			for (uint32_t tick = 0u; releasedAtReset && tick < 1500u && productRoom.Is_Ready(); ++tick)
			{
				productRoom.Tick(1.f / 30.f);

				if (!productBoss->strPatternId.empty() && productBoss->iPatternSequence != lastSequence)
				{
					observed.push_back(productBoss->strPatternId);
					lastSequence = productBoss->iPatternSequence;
				}

				everyNewOccurrencePinned = everyNewOccurrencePinned &&
										   productBoss->PinnedDefinitionRevision == reorderedRevision &&
										   productBoss->ProductSequencePinnedDefinitionRevision == reorderedRevision;

				if (productBoss->strPatternId.empty() && productBoss->iRotationStepIndex == reorderedOrder.size())
				{
					break;
				}
			}

			auto freshRoom = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA, reorderedGeneration);
			const bool freshActivated = freshRoom->Is_Ready() && freshRoom->Activate_Encounter("boss.valtan.center");
			freshRoom->m_Players.emplace(productPlayer.iPlayerId, productPlayer);
			freshRoom->m_PlayerIdByEntityId.emplace(productPlayer.iNetEntityId, productPlayer.iPlayerId);
			freshRoom->Tick(1.f / 30.f);

			const auto* freshBoss = freshRoom->Find_TestBoss();
			tests.Require(
				everyNewOccurrencePinned && observed == reorderedOrder && freshActivated && nullptr != freshBoss &&
					freshBoss->strPatternId == reorderedOrder.front() &&
					freshBoss->ProductSequencePinnedDefinitionRevision == reorderedRevision,
				"Explicit reset releases the old Product sequence and a fresh encounter or reset starts the new C/A/B order at its first occurrence");
		}

		constexpr string_view TEST_PATTERN_ID = "VALTAN_TEST_ANIMATION";
		constexpr string_view TEST_STAGE_ACTION_ID = "valtan.test.animation.step-01";

		const string validTestRow = "PATTERN\tENCOUNTER_VALTAN\tVALTAN_TEST_ANIMATION\t"
									"valtan.test.animation\tAUDITION_ONLY\t"
									"0\t0\t0\t0\t0\t0\t0\t1\t1\tANY\tANY\t0";
		const string validTestBootstrap =
			CRevisionProtocolChecks::Append_TestPattern(bootstrapText, validTestRow, "NORMAL");
		const shared_ptr<CGameplayCatalog> testCatalog =
			CRevisionProtocolChecks::Load_BootstrapVariant(candidateRevision, L"test-only", validTestBootstrap);
		const string invalidTestHealthBootstrap = CRevisionProtocolChecks::Append_TestPattern(
			bootstrapText,
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_TEST_ANIMATION\t"
			"valtan.test.animation\tAUDITION_ONLY\t"
			"1\t160\t0\t0\t0\t0\t0\t1\t1\tANY\tANY\t0",
			"NORMAL");
		const string invalidTestTriggerBootstrap = CRevisionProtocolChecks::Append_TestPattern(
			bootstrapText,
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_TEST_ANIMATION\t"
			"valtan.test.animation\tAUDITION_ONLY\t"
			"0\t0\t100\t1\t0\t0\t0\t1\t1\tANY\tANY\t0",
			"NORMAL");
		const string invalidTestWeightBootstrap = CRevisionProtocolChecks::Append_TestPattern(
			bootstrapText,
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_TEST_ANIMATION\t"
			"valtan.test.animation\tAUDITION_ONLY\t"
			"0\t0\t0\t0\t1\t1\t0\t1\t1\tANY\tANY\t0",
			"NORMAL");
		const string invalidTestMechanicBootstrap =
			CRevisionProtocolChecks::Append_TestPattern(bootstrapText, validTestRow, "MECHANIC");
		string invalidTestIntroBootstrap = validTestBootstrap;
		const bool madeTestIntro = CRevisionProtocolChecks::Replace_BootstrapRow(
			invalidTestIntroBootstrap,
			"ENCOUNTERINTRO\tENCOUNTER_VALTAN\tVALTAN_ENTRANCE_WHIRLWIND",
			"ENCOUNTERINTRO\tENCOUNTER_VALTAN\t"
			"VALTAN_TEST_ANIMATION");
		const shared_ptr<CGameplayCatalog> invalidTestHealthCatalog = CRevisionProtocolChecks::Load_BootstrapVariant(
			candidateRevision,
			L"test-health-fields",
			invalidTestHealthBootstrap);
		const shared_ptr<CGameplayCatalog> invalidTestTriggerCatalog = CRevisionProtocolChecks::Load_BootstrapVariant(
			candidateRevision,
			L"test-trigger-fields",
			invalidTestTriggerBootstrap);
		const shared_ptr<CGameplayCatalog> invalidTestWeightCatalog = CRevisionProtocolChecks::Load_BootstrapVariant(
			candidateRevision,
			L"test-weight-fields",
			invalidTestWeightBootstrap);
		const shared_ptr<CGameplayCatalog> invalidTestMechanicCatalog = CRevisionProtocolChecks::Load_BootstrapVariant(
			candidateRevision,
			L"test-mechanic",
			invalidTestMechanicBootstrap);
		const shared_ptr<CGameplayCatalog> invalidTestIntroCatalog =
			madeTestIntro ? CRevisionProtocolChecks::Load_BootstrapVariant(
								candidateRevision,
								L"test-intro",
								invalidTestIntroBootstrap)
						  : nullptr;
		const vector<BOSS_PATTERN_DEFINITION>* testPatterns =
			nullptr == testCatalog ? nullptr : testCatalog->Find_BossPatterns("ENCOUNTER_VALTAN");

		const auto testPattern =
			nullptr == testPatterns
				? vector<BOSS_PATTERN_DEFINITION>::const_iterator{}
				: std::ranges::find(*testPatterns, "VALTAN_TEST_ANIMATION", &BOSS_PATTERN_DEFINITION::strPatternId);
		const bool loadedTestOnly = nullptr != testPatterns && testPatterns->end() != testPattern &&
									BOSS_PATTERN_SELECTION::TEST_ONLY == testPattern->eSelection &&
									0u == testPattern->iMinimumHealthBar && 0u == testPattern->iMaximumHealthBar &&
									0u == testPattern->iTriggerHealthBar && 0u == testPattern->iTriggerOrder &&
									0u == testPattern->iSelectionWeight && 0u == testPattern->iMaximumConsecutiveUses;

		tests.Require(
			loadedTestOnly && madeTestIntro && nullptr == invalidTestHealthCatalog &&
				nullptr == invalidTestTriggerCatalog && nullptr == invalidTestWeightCatalog &&
				nullptr == invalidTestMechanicCatalog && nullptr == invalidTestIntroCatalog,
			"Admit zero-gated test-only patterns and reject health, trigger, weight, mechanic, or intro promotion fields");

		if (loadedTestOnly)
		{
			map<PLAYER_ID, SERVER_PLAYER> testPlayers;
			SERVER_PLAYER testTarget{};
			testTarget.iPlayerId = 74002u;
			testTarget.iNetEntityId = 74002u;
			testTarget.iCurrentHp = 10000u;
			testTarget.iMaximumHp = 10000u;
			testTarget.fPositionX = 151.f;
			testTarget.fPositionY = 22.97f;
			testTarget.fPositionZ = -128.f;
			testTarget.isCombatReady = true;
			testPlayers.emplace(testTarget.iPlayerId, testTarget);

			SERVER_WORLD_ENTITY automaticBoss = CRevisionProtocolChecks::Make_TestBoss(testCatalog);
			CValtanBrain automaticBrain;
			vector<DAMAGE_EVENT> testDamageEvents;
			automaticBrain.Update(
				automaticBoss,
				testPlayers,
				*testCatalog,
				valtanRoom->m_ServerNavigation,
				1.f / 30.f,
				22000u,
				{},
				testDamageEvents);

			const VALTAN_DECISION_TRACE* automaticTrace = automaticBrain.Get_LatestDecisionTrace();

			const auto automaticCandidate = nullptr == automaticTrace
												? vector<VALTAN_DECISION_CANDIDATE_TRACE>::const_iterator{}
												: std::ranges::find(
													  automaticTrace->Candidates,
													  "VALTAN_TEST_ANIMATION",
													  &VALTAN_DECISION_CANDIDATE_TRACE::strPatternId);
			const bool excludedFromAutomaticSelection =
				nullptr != automaticTrace &&
				(automaticTrace->Candidates.end() == automaticCandidate ||
				 (0u != (automaticCandidate->iExclusionMask & VALTAN_EXCLUDE_WRONG_SELECTION_KIND) &&
				  0u == automaticCandidate->iEffectiveWeight && !automaticCandidate->bSelected)) &&
				TEST_PATTERN_ID != automaticBoss.strPatternId &&
				TEST_PATTERN_ID != automaticTrace->strSelectedPatternId;

			SERVER_WORLD_ENTITY forcedBoss = CRevisionProtocolChecks::Make_TestBoss(testCatalog);
			forcedBoss.iNetEntityId = 74004u;
			forcedBoss.PendingPatternIds.emplace_back(TEST_PATTERN_ID);
			CValtanBrain forcedBrain;
			testDamageEvents.clear();

			const uint32_t targetHpBefore = testPlayers.begin()->second.iCurrentHp;
			forcedBrain.Update(
				forcedBoss,
				testPlayers,
				*testCatalog,
				valtanRoom->m_ServerNavigation,
				1.f / 30.f,
				22001u,
				{},
				testDamageEvents);

			const VALTAN_DECISION_TRACE* forcedTrace = forcedBrain.Get_LatestDecisionTrace();
			const bool forcedStableIdExecuted =
				TEST_PATTERN_ID == forcedBoss.strPatternId && TEST_STAGE_ACTION_ID == forcedBoss.strActionId &&
				SERVER_ENTITY_ACTION::PATTERN_ACTIVE == forcedBoss.eAction && 1u == forcedBoss.iPatternSequence &&
				forcedBoss.PendingPatternIds.empty() && forcedBoss.TriggeredPatternIds.empty() &&
				forcedBoss.MechanicOccurrences.empty() && nullptr != forcedTrace &&
				VALTAN_DECISION_SOURCE::FORCED_TEST == forcedTrace->eSource &&
				VALTAN_DECISION_RESULT::SELECTED == forcedTrace->eResult &&
				TEST_PATTERN_ID == forcedTrace->strPendingPatternId &&
				TEST_PATTERN_ID == forcedTrace->strSelectedPatternId && testDamageEvents.empty() &&
				targetHpBefore == testPlayers.begin()->second.iCurrentHp;

			tests.Require(
				excludedFromAutomaticSelection && forcedStableIdExecuted,
				"Exclude test-only from every automatic weight roll and execute it only through its pending stable ID");
		}

		string mixedTaggedRows = bootstrapText;
		const bool madeMixedTaggedRows = CRevisionProtocolChecks::Replace_BootstrapRow(
			mixedTaggedRows,
			"PATTERNROTATIONSTEP\tENCOUNTER_VALTAN\trotation.valtan.28.14\t0\tVALTAN_WHIRLWIND",
			"PATTERNROTATIONSTEP\tENCOUNTER_VALTAN\trotation.valtan.160.130\t0\tVALTAN_WHIRLWIND");
		string duplicateManagedCandidate = bootstrapText;
		const bool madeDuplicateManagedCandidate = CRevisionProtocolChecks::Replace_BootstrapRow(
			duplicateManagedCandidate,
			"PATTERNROTATIONCANDIDATE\tENCOUNTER_VALTAN\trotation.valtan.160.130\t1\tVALTAN_DASH_CHARGE\t30\t0",
			"PATTERNROTATIONCANDIDATE\tENCOUNTER_VALTAN\trotation.valtan.160.130\t1\tVALTAN_WHIRLWIND\t30\t0");
		string missingManagedOrdinal = bootstrapText;
		const bool madeMissingManagedOrdinal = CRevisionProtocolChecks::Replace_BootstrapRow(
			missingManagedOrdinal,
			"PATTERNROTATIONCANDIDATE\tENCOUNTER_VALTAN\trotation.valtan.160.130\t4\tVALTAN_HIGH_JUMP\t14\t1",
			"PATTERNROTATIONCANDIDATE\tENCOUNTER_VALTAN\trotation.valtan.160.130\t5\tVALTAN_HIGH_JUMP\t14\t1");
		string mismatchedManagedWindow = bootstrapText;
		const bool madeMismatchedManagedWindow = CRevisionProtocolChecks::Replace_BootstrapRow(
			mismatchedManagedWindow,
			"PATTERNROTATIONWINDOW\tENCOUNTER_VALTAN\trotation.valtan.160.130\twindow.valtan.phase1.160.130\t1\tselectionset.valtan.160.130\t160\t130\t6",
			"PATTERNROTATIONWINDOW\tENCOUNTER_VALTAN\trotation.valtan.160.130\twindow.valtan.phase1.160.130\t1\tselectionset.valtan.160.130\t159\t130\t6");
		string invalidManagedPhase = bootstrapText;
		const bool madeInvalidManagedPhase = CRevisionProtocolChecks::Replace_BootstrapRow(
			invalidManagedPhase,
			"PATTERNROTATIONWINDOW\tENCOUNTER_VALTAN\trotation.valtan.160.130\twindow.valtan.phase1.160.130\t1\tselectionset.valtan.160.130\t160\t130\t6",
			"PATTERNROTATIONWINDOW\tENCOUNTER_VALTAN\trotation.valtan.160.130\twindow.valtan.phase1.160.130\t4\tselectionset.valtan.160.130\t160\t130\t6");
		string collidingHealthMechanic = bootstrapText;
		const bool madeCollidingHealthMechanic = CRevisionProtocolChecks::Replace_BootstrapRow(
			collidingHealthMechanic,
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_FOUR_PILLARS_105\tvaltan.mechanic.four-pillars-105\tHEALTH_BAR\t0\t0\t100\t1\t0\t0\t0\t100\t4\tANY\tANY\t0",
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_FOUR_PILLARS_105\tvaltan.mechanic.four-pillars-105\tHEALTH_BAR\t0\t0\t84\t1\t0\t0\t0\t100\t4\tANY\tANY\t0");
		string divergentPhaseTopology = bootstrapText;
		const bool madeDivergentPhaseTopology = CRevisionProtocolChecks::Replace_BootstrapRow(
			divergentPhaseTopology,
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_ARENA_BREAK_109\tvaltan.mechanic.arena-break-109\tHEALTH_BAR\t0\t0\t109\t1\t0\t0\t0\t100\t6\tANY\tANY\t0",
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_ARENA_BREAK_109\tvaltan.mechanic.arena-break-109\tHEALTH_BAR\t0\t0\t100\t2\t0\t0\t0\t100\t6\tANY\tANY\t0");

		tests.Require(
			madeMixedTaggedRows && madeDuplicateManagedCandidate && madeMissingManagedOrdinal &&
				madeMismatchedManagedWindow && madeInvalidManagedPhase && madeCollidingHealthMechanic &&
				madeDivergentPhaseTopology &&
				nullptr ==
					CRevisionProtocolChecks::Load_BootstrapVariant(candidateRevision, L"mixed", mixedTaggedRows) &&
				nullptr == CRevisionProtocolChecks::Load_BootstrapVariant(
							   candidateRevision,
							   L"duplicate",
							   duplicateManagedCandidate) &&
				nullptr == CRevisionProtocolChecks::Load_BootstrapVariant(
							   candidateRevision,
							   L"missing",
							   missingManagedOrdinal) &&
				nullptr == CRevisionProtocolChecks::Load_BootstrapVariant(
							   candidateRevision,
							   L"window-mismatch",
							   mismatchedManagedWindow) &&
				nullptr == CRevisionProtocolChecks::Load_BootstrapVariant(
							   candidateRevision,
							   L"phase-four",
							   invalidManagedPhase) &&
				nullptr == CRevisionProtocolChecks::Load_BootstrapVariant(
							   candidateRevision,
							   L"health-order-collision",
							   collidingHealthMechanic) &&
				nullptr == CRevisionProtocolChecks::Load_BootstrapVariant(
							   candidateRevision,
							   L"phase-topology",
							   divergentPhaseTopology),
			"Reject v20 mixed tags, malformed managed windows, duplicate health mechanic order, and divergent phase-transition topology");

		string managedWeightVariant = bootstrapText;
		bool managedWeightRowsReady = CRevisionProtocolChecks::Replace_BootstrapRow(
			managedWeightVariant,
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_FIST_IN_OUT\tvaltan.attack.fist-in-out\tNORMAL\t1\t130\t0\t0\t14\t1\t0\t16\t1\tANY\tANY\t0",
			"PATTERN\tENCOUNTER_VALTAN\tVALTAN_FIST_IN_OUT\tvaltan.attack.fist-in-out\tNORMAL\t1\t160\t0\t0\t14\t1\t0\t16\t1\tANY\tANY\t0");

		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.160.130",
			0u,
			"VALTAN_WHIRLWIND",
			20u,
			100u,
			true);
		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.160.130",
			1u,
			"VALTAN_DASH_CHARGE",
			30u,
			1u,
			true);
		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.160.130",
			2u,
			"VALTAN_FOUR_SLASH",
			12u,
			1u,
			true);
		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.160.130",
			3u,
			"VALTAN_FIST_IN_OUT",
			14u,
			1u,
			true);
		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.160.130",
			4u,
			"VALTAN_HIGH_JUMP",
			14u,
			1u,
			true);
		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.130.109",
			0u,
			"VALTAN_WHIRLWIND",
			20u,
			1u,
			true);
		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.130.109",
			1u,
			"VALTAN_DASH_CHARGE",
			30u,
			100u,
			true);
		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.130.109",
			2u,
			"VALTAN_FOUR_SLASH",
			12u,
			1u,
			true);
		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.130.109",
			3u,
			"VALTAN_FIST_IN_OUT",
			14u,
			2u,
			true);
		CRevisionProtocolChecks::Tune_ManagedCandidate(
			managedWeightVariant,
			managedWeightRowsReady,
			"rotation.valtan.130.109",
			4u,
			"VALTAN_HIGH_JUMP",
			14u,
			1u,
			false);

		const shared_ptr<CGameplayCatalog> managedWeightCatalog = managedWeightRowsReady
																	  ? CRevisionProtocolChecks::Load_BootstrapVariant(
																			candidateRevision,
																			L"managed-window-weights",
																			managedWeightVariant)
																	  : nullptr;

		// CServerGameplayContractRunner::Run_RevisionProtocol에서 가중치 선택과 발탄 판단 기록을 한 검사 환경에서 비교할 수 있도록 필요한 실행 상태를 보관한다.
		struct MANAGED_WEIGHT_TRACE_FIXTURE final
		{
			VALTAN_DECISION_TRACE TicketZero;
			VALTAN_DECISION_TRACE TicketBoundary;
			VALTAN_DECISION_TRACE OpeningDifference;
			VALTAN_DECISION_TRACE SecondDifference;
			bool hasTicketZero = false;
			bool hasTicketBoundary = false;
			bool hasWindowDifference = false;
		};

		auto managedTraceFixture = make_unique<MANAGED_WEIGHT_TRACE_FIXTURE>();

		if (nullptr != managedWeightCatalog)
		{
			for (uint32_t tick = 1u;
				 tick <= 20000u && (!managedTraceFixture->hasTicketZero || !managedTraceFixture->hasTicketBoundary ||
									!managedTraceFixture->hasWindowDifference);
				 ++tick)
			{
				VALTAN_DECISION_TRACE opening{};

				if (!CRevisionProtocolChecks::Evaluate_ManagedWindow(
						managedWeightCatalog,
						valtanRoom,
						pinFixture,
						159u,
						tick,
						opening) ||
					104u != opening.iTotalWeight)
				{
					continue;
				}

				if (!managedTraceFixture->hasTicketZero && 0u == opening.iRandomTicket)
				{
					managedTraceFixture->TicketZero = opening;
					managedTraceFixture->hasTicketZero = true;
				}

				if (!managedTraceFixture->hasTicketBoundary && 100u == opening.iRandomTicket)
				{
					managedTraceFixture->TicketBoundary = opening;
					managedTraceFixture->hasTicketBoundary = true;
				}

				if (!managedTraceFixture->hasWindowDifference && opening.iRandomTicket >= 1u &&
					opening.iRandomTicket < 100u)
				{
					VALTAN_DECISION_TRACE second{};

					if (CRevisionProtocolChecks::Evaluate_ManagedWindow(
							managedWeightCatalog,
							valtanRoom,
							pinFixture,
							129u,
							tick,
							second) &&
						104u == second.iTotalWeight && opening.iRandomTicket == second.iRandomTicket)
					{
						managedTraceFixture->OpeningDifference = opening;
						managedTraceFixture->SecondDifference = second;
						managedTraceFixture->hasWindowDifference = true;
					}
				}
			}
		}

		const VALTAN_DECISION_CANDIDATE_TRACE* zeroWhirlwind =
			CRevisionProtocolChecks::Find_TraceCandidate(managedTraceFixture->TicketZero, "VALTAN_WHIRLWIND");
		const VALTAN_DECISION_CANDIDATE_TRACE* boundaryDash =
			CRevisionProtocolChecks::Find_TraceCandidate(managedTraceFixture->TicketBoundary, "VALTAN_DASH_CHARGE");
		const VALTAN_DECISION_CANDIDATE_TRACE* openingWhirlwind =
			CRevisionProtocolChecks::Find_TraceCandidate(managedTraceFixture->OpeningDifference, "VALTAN_WHIRLWIND");
		const VALTAN_DECISION_CANDIDATE_TRACE* openingDash =
			CRevisionProtocolChecks::Find_TraceCandidate(managedTraceFixture->OpeningDifference, "VALTAN_DASH_CHARGE");
		const VALTAN_DECISION_CANDIDATE_TRACE* secondWhirlwind =
			CRevisionProtocolChecks::Find_TraceCandidate(managedTraceFixture->SecondDifference, "VALTAN_WHIRLWIND");
		const VALTAN_DECISION_CANDIDATE_TRACE* secondDash =
			CRevisionProtocolChecks::Find_TraceCandidate(managedTraceFixture->SecondDifference, "VALTAN_DASH_CHARGE");
		const VALTAN_DECISION_CANDIDATE_TRACE* secondHighJump =
			CRevisionProtocolChecks::Find_TraceCandidate(managedTraceFixture->SecondDifference, "VALTAN_HIGH_JUMP");
		const auto* managedPatterns =
			nullptr == managedWeightCatalog ? nullptr : managedWeightCatalog->Find_BossPatterns("ENCOUNTER_VALTAN");

		const array<string_view, 5u> expectedCandidateOrder{
			"VALTAN_WHIRLWIND",
			"VALTAN_DASH_CHARGE",
			"VALTAN_FOUR_SLASH",
			"VALTAN_FIST_IN_OUT",
			"VALTAN_HIGH_JUMP"};
		bool exactManagedCandidateOrder =
			managedTraceFixture->OpeningDifference.Candidates.size() >= expectedCandidateOrder.size();

		for (size_t index = 0u; exactManagedCandidateOrder && index < expectedCandidateOrder.size(); ++index)
		{
			exactManagedCandidateOrder =
				expectedCandidateOrder[index] == managedTraceFixture->OpeningDifference.Candidates[index].strPatternId;
		}

		tests.Require(
			managedWeightRowsReady && nullptr != managedWeightCatalog && managedTraceFixture->hasTicketZero &&
				managedTraceFixture->hasTicketBoundary && managedTraceFixture->hasWindowDifference &&
				exactManagedCandidateOrder && nullptr != zeroWhirlwind && nullptr != boundaryDash &&
				nullptr != openingWhirlwind && nullptr != openingDash && nullptr != secondWhirlwind &&
				nullptr != secondDash && nullptr != secondHighJump &&
				"VALTAN_WHIRLWIND" == managedTraceFixture->TicketZero.strSelectedPatternId &&
				zeroWhirlwind->bSelected && 100u == zeroWhirlwind->iAuthoredWeight &&
				0u == zeroWhirlwind->iWeightBeginInclusive && 100u == zeroWhirlwind->iWeightEndExclusive &&
				"VALTAN_DASH_CHARGE" == managedTraceFixture->TicketBoundary.strSelectedPatternId &&
				boundaryDash->bSelected && 100u == boundaryDash->iWeightBeginInclusive &&
				101u == boundaryDash->iWeightEndExclusive &&
				"VALTAN_WHIRLWIND" == managedTraceFixture->OpeningDifference.strSelectedPatternId &&
				"VALTAN_DASH_CHARGE" == managedTraceFixture->SecondDifference.strSelectedPatternId &&
				100u == openingWhirlwind->iAuthoredWeight && 100u == openingWhirlwind->iEffectiveWeight &&
				1u == openingDash->iAuthoredWeight && 1u == secondWhirlwind->iAuthoredWeight &&
				100u == secondDash->iAuthoredWeight && 0u == secondWhirlwind->iWeightBeginInclusive &&
				1u == secondWhirlwind->iWeightEndExclusive && 1u == secondDash->iWeightBeginInclusive &&
				101u == secondDash->iWeightEndExclusive &&
				0u != (secondHighJump->iExclusionMask & VALTAN_EXCLUDE_DISABLED) &&
				1u == secondHighJump->iAuthoredWeight && 0u == secondHighJump->iEffectiveWeight &&
				20u == CRevisionProtocolChecks::Find_CompatibilityWeight(managedPatterns, "VALTAN_WHIRLWIND") &&
				30u == CRevisionProtocolChecks::Find_CompatibilityWeight(managedPatterns, "VALTAN_DASH_CHARGE"),
			"Consume strict v22 managed candidate ordinal, per-window weight/enabled overrides, exact ticket boundaries, and truthful trace intervals without mutating compatibility weights");

		SERVER_WORLD_ENTITY& forcedOccurrenceBoss = valtanRoom->m_WorldEntities.back();
		const bool runningOldPatternStayedPinned = activeRevision == forcedOccurrenceBoss.PinnedDefinitionRevision;
		/* Model the ordinary end-of-tick retirement of the pattern that crossed
		   130 bars. The room may publish B on the idle entity, but the queued
		   occurrence itself must keep A live and select from A next tick. */
		forcedOccurrenceBoss.strPatternId.clear();
		forcedOccurrenceBoss.strPatternStageId.clear();
		forcedOccurrenceBoss.strActionId.clear();
		forcedOccurrenceBoss.eAction = SERVER_ENTITY_ACTION::IDLE;
		forcedOccurrenceBoss.PinnedDefinitionRevision = candidateRevision;

		const CGameplayCatalog* forcedOccurrenceCatalog =
			valtanRoom->Resolve_ValtanGameplayCatalog(forcedOccurrenceBoss);
		const bool queuedOldGenerationStayedLive =
			valtanRoom->Build_RequiredPinnedGameplayRevisions(pinFixture->RequiredPins) &&
			pinFixture->RequiredPins.end() !=
				std::find(pinFixture->RequiredPins.begin(), pinFixture->RequiredPins.end(), activeRevision) &&
			nullptr != forcedOccurrenceCatalog && activeRevision == forcedOccurrenceCatalog->Get_ActiveRevision();

		if (nullptr != forcedOccurrenceCatalog)
		{
			pinFixture->Brain.Update(
				forcedOccurrenceBoss,
				pinFixture->Players,
				*forcedOccurrenceCatalog,
				valtanRoom->m_ServerNavigation,
				1.f / 30.f,
				12u,
				{},
				pinFixture->DamageEvents);
		}

		auto forcedOccurrence = forcedOccurrenceBoss.MechanicOccurrences.begin();

		for (; forcedOccurrence != forcedOccurrenceBoss.MechanicOccurrences.end(); ++forcedOccurrence)
		{
			const SERVER_BOSS_MECHANIC_OCCURRENCE& occurrence = *forcedOccurrence;

			if ("VALTAN_FLOOR_WIPE_130" == occurrence.strPatternId)
			{
				break;
			}
		}

		const bool forcedMechanicStartedFromOldGeneration =
			forcedOccurrenceBoss.MechanicOccurrences.end() != forcedOccurrence &&
			SERVER_BOSS_MECHANIC_STATE::ACTIVE == forcedOccurrence->eState &&
			"VALTAN_FLOOR_WIPE_130" == forcedOccurrenceBoss.strPatternId &&
			activeRevision == forcedOccurrenceBoss.PinnedDefinitionRevision;

		if (forcedOccurrenceBoss.MechanicOccurrences.end() != forcedOccurrence)
		{
			forcedOccurrence->eState = SERVER_BOSS_MECHANIC_STATE::COMPLETED;
		}

		forcedOccurrenceBoss.strPatternId.clear();
		forcedOccurrenceBoss.strPatternStageId.clear();
		forcedOccurrenceBoss.strActionId.clear();
		forcedOccurrenceBoss.eAction = SERVER_ENTITY_ACTION::IDLE;
		forcedOccurrenceBoss.PinnedDefinitionRevision = candidateRevision;

		const CGameplayCatalog* nextNormalCatalog = valtanRoom->Resolve_ValtanGameplayCatalog(forcedOccurrenceBoss);
		const bool laterNormalUsesNewGeneration =
			nullptr != nextNormalCatalog && candidateRevision == nextNormalCatalog->Get_ActiveRevision();

		tests.Require(
			runningOldPatternStayedPinned && queuedOldGenerationStayedLive && forcedMechanicStartedFromOldGeneration &&
				laterNormalUsesNewGeneration,
			"Run a threshold mechanic from its queued old generation after commit, then return normal selection to the new generation");

		GameplayDataRevision secondCandidateRevision = candidateRevision;
		secondCandidateRevision.Bytes[2] ^= 0x20u;

		if (!secondCandidateRevision.Is_Valid() || secondCandidateRevision == candidateRevision ||
			secondCandidateRevision == activeRevision)
		{
			secondCandidateRevision.Bytes[3] ^= 1u;
		}

		auto secondCandidate = std::make_shared<CGameplayCatalog>();
		const bool secondCandidateLoaded =
			secondCandidate->Load_FromBootstrap(bootstrapPath, activeRevision, secondCandidateRevision);
		C2S_DATA_REVISION_PREPARE_REQUEST abortRequest{};
		abortRequest.iTransactionSequence = 72u;
		abortRequest.BaseRevision = candidateRevision;
		abortRequest.CandidateRevision = secondCandidateRevision;
		abortRequest.iRequiredPresentationLaneMask = GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK;
		CGameData_Manager::SERVER_CONTROL_EVENT abortBegin{};
		abortBegin.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_REQUEST;
		abortBegin.iSessionId = REQUESTER_SESSION;
		abortBegin.RevisionRequest = abortRequest;
		abortBegin.pCandidateGeneration = secondCandidate;
		abortBegin.BaseBootstrapContentRevision = activeRevision;
		abortBegin.CandidateBootstrapContentRevision = activeRevision;
		abortBegin.BaseNonValtanGameplayRevision = activeRevision;
		abortBegin.CandidateNonValtanGameplayRevision = activeRevision;
		(void)app.m_GameData.Queue_ServerControlEvent(std::move(abortBegin));
		app.m_GameData.Update_GameData(app.m_Rooms);
		CGameData_Manager::SERVER_CONTROL_EVENT nack{};
		nack.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_RESPONSE;
		nack.iSessionId = REQUESTER_SESSION;
		nack.RevisionResponse.iTransactionSequence = abortRequest.iTransactionSequence;
		nack.RevisionResponse.CandidateRevision = secondCandidateRevision;
		nack.RevisionResponse.eStatus = DATA_REVISION_PREPARE_STATUS::NACK;
		nack.RevisionResponse.iRequiredPresentationLaneMask = abortRequest.iRequiredPresentationLaneMask;
		nack.RevisionResponse.strReason = "contract NACK";
		CGameData_Manager::SERVER_CONTROL_EVENT innocentReady{};
		innocentReady.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_RESPONSE;
		innocentReady.iSessionId = PARTICIPANT_SESSION;
		innocentReady.RevisionResponse.iTransactionSequence = abortRequest.iTransactionSequence;
		innocentReady.RevisionResponse.CandidateRevision = secondCandidateRevision;
		innocentReady.RevisionResponse.eStatus = DATA_REVISION_PREPARE_STATUS::READY;
		innocentReady.RevisionResponse.iRequiredPresentationLaneMask = abortRequest.iRequiredPresentationLaneMask;
		innocentReady.RevisionResponse.iPreparedPresentationLaneMask = abortRequest.iRequiredPresentationLaneMask;
		(void)app.m_GameData.Queue_ServerControlEvent(std::move(nack));
		app.m_GameData.Update_GameData(app.m_Rooms);

		const bool abortedBeforeLateReady = !app.m_GameData.m_DataRevisionTransaction.Is_Active();
		(void)app.m_GameData.Queue_ServerControlEvent(std::move(innocentReady));
		app.m_GameData.Update_GameData(app.m_Rooms);

		const bool rolledBackWithoutClosingInnocent =
			secondCandidateLoaded && abortedBeforeLateReady && !app.m_GameData.m_DataRevisionTransaction.Is_Active() &&
			candidateRevision == app.m_GameData.m_pActiveGameplayGeneration->Get_ActiveRevision() &&
			candidateRevision == valtanRoom->Get_ActiveGameplayGeneration()->Get_ActiveRevision() &&
			participant->m_isSendRunning.load();

		// 방 하나가 게시를 거부한 뒤 다른 방의 늦은 READY를 전달한다.
		// 같은 거래는 모든 방에서 취소돼야 하고 정상 응답을 보낸 세션은 유지돼야 한다.
		tests.Require(
			rolledBackWithoutClosingInnocent,
			"Abort every room on NACK and ignore an innocent next-drain READY for the exact aborted transaction");

		C2S_DATA_REVISION_PREPARE_REQUEST staleBootstrapRequest = abortRequest;
		staleBootstrapRequest.iTransactionSequence = 73u;
		GameplayDataRevision staleBootstrapBaseline = activeRevision;
		staleBootstrapBaseline.Bytes[6] ^= 0x40u;

		if (!staleBootstrapBaseline.Is_Valid() || staleBootstrapBaseline == activeRevision)
		{
			staleBootstrapBaseline.Bytes[7] ^= 1u;
		}

		CGameData_Manager::SERVER_CONTROL_EVENT staleBootstrap{};
		staleBootstrap.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_REQUEST;
		staleBootstrap.iSessionId = REQUESTER_SESSION;
		staleBootstrap.RevisionRequest = staleBootstrapRequest;
		staleBootstrap.pCandidateGeneration = secondCandidate;
		staleBootstrap.BaseBootstrapContentRevision = activeRevision;
		staleBootstrap.CandidateBootstrapContentRevision = activeRevision;
		staleBootstrap.BaseNonValtanGameplayRevision = activeRevision;
		staleBootstrap.CandidateNonValtanGameplayRevision = staleBootstrapBaseline;

		const size_t beforeStaleBootstrapResult = requester->m_OutboundFrames.size();
		(void)app.m_GameData.Queue_ServerControlEvent(std::move(staleBootstrap));
		app.m_GameData.Update_GameData(app.m_Rooms);
		tests.Require(
			!app.m_GameData.m_DataRevisionTransaction.Is_Active() && requester->m_isSendRunning.load() &&
				requester->m_OutboundFrames.size() == beforeStaleBootstrapResult + 1u &&
				candidateRevision == app.m_GameData.m_pActiveGameplayGeneration->Get_ActiveRevision() &&
				activeRevision == app.m_GameData.m_ActiveGameplayBootstrapContentRevision &&
				activeRevision == app.m_GameData.m_ActiveNonValtanGameplayRevision,
			"Reject a stale full-bootstrap candidate baseline before PREPARE can roll back non-Valtan rows");

		const size_t beforeIdempotent = requester->m_OutboundFrames.size();
		app.On_SessionFrame(REQUESTER_SESSION, CRevisionProtocolChecks::Make_Frame(request));
		S2C_DATA_REVISION_RESULT idempotentResult{};
		bool decodedIdempotentResult = false;

		if (requester->m_OutboundFrames.size() == beforeIdempotent + 1u)
		{
			const auto& bytes = requester->m_OutboundFrames.back().Bytes;
			PACKET_HEADER header{};

			if (Read_Packet_Header(bytes, header) && PACKET_TYPE::S2C_DATA_REVISION_RESULT == header.ePacketType)
			{
				CPacketReader resultReader{
					span<const uint8_t>(bytes.data() + PACKET_HEADER_BYTES, bytes.size() - PACKET_HEADER_BYTES)};

				decodedIdempotentResult =
					Read_Message(resultReader, idempotentResult) && 0u == resultReader.Get_RemainingSize();
			}
		}

		const bool idempotentVerdict = decodedIdempotentResult &&
									   DATA_REVISION_RESULT::COMMITTED == idempotentResult.eResult &&
									   candidateRevision == idempotentResult.ActiveRevision;
		const char* idempotentContract =
			"Answer an already-active retry with the only truthful typed COMMITTED terminal state";

		tests.Require(requester->m_isSendRunning.load() && idempotentVerdict, idempotentContract);

		C2S_DATA_REVISION_PREPARE_REQUEST repeatedRequest = abortRequest;
		repeatedRequest.iTransactionSequence = 74u;
		CGameData_Manager::SERVER_CONTROL_EVENT repeatedBegin{};
		repeatedBegin.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_REQUEST;
		repeatedBegin.iSessionId = REQUESTER_SESSION;
		repeatedBegin.RevisionRequest = repeatedRequest;
		repeatedBegin.pCandidateGeneration = secondCandidate;
		repeatedBegin.BaseBootstrapContentRevision = activeRevision;
		repeatedBegin.CandidateBootstrapContentRevision = activeRevision;
		repeatedBegin.BaseNonValtanGameplayRevision = activeRevision;
		repeatedBegin.CandidateNonValtanGameplayRevision = activeRevision;
		(void)app.m_GameData.Queue_ServerControlEvent(std::move(repeatedBegin));
		app.m_GameData.Update_GameData(app.m_Rooms);

		const bool repeatedPrepared = app.m_GameData.m_DataRevisionTransaction.Is_Active();

		const bool repeatedReady =
			CRevisionProtocolChecks::Queue_RepeatedReady(app, repeatedRequest, REQUESTER_SESSION) &&
			CRevisionProtocolChecks::Queue_RepeatedReady(app, repeatedRequest, PARTICIPANT_SESSION);

		app.m_GameData.Update_GameData(app.m_Rooms);
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION recoveredSecondRuntime{};
		bool recoveredSecondPointer = false;
		runtimeRecoveryStatus.clear();

		const bool recoveredSecondCommit = CGameData_Manager::Recover_RuntimeActiveGameplayPointer(
											   runtimePersistenceRoot,
											   packagedRuntime,
											   recoveredSecondRuntime,
											   recoveredSecondPointer,
											   runtimeRecoveryStatus) &&
										   recoveredSecondPointer &&
										   secondCandidateRevision == recoveredSecondRuntime.Revision;

		tests.Require(
			repeatedPrepared && repeatedReady && !app.m_GameData.m_DataRevisionTransaction.Is_Active() &&
				secondCandidateRevision == app.m_GameData.m_pActiveGameplayGeneration->Get_ActiveRevision() &&
				secondCandidateRevision == valtanRoom->Get_ActiveGameplayGeneration()->Get_ActiveRevision() &&
				secondCandidateRevision == privateRoom->Get_ActiveGameplayGeneration()->Get_ActiveRevision() &&
				activeRevision == app.m_GameData.m_ActiveNonValtanGameplayRevision && recoveredSecondCommit,
			"Commit a second Valtan-only candidate in the same Server process without requiring the packaged bootstrap baseline");

		string resetStatus;
		const bool resetEscapesMissingOrRetiredDurableCandidate =
			CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged(
				runtimePersistenceRoot,
				packagedRuntime,
				resetStatus) &&
			CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged(
				runtimePersistenceRoot,
				packagedRuntime,
				resetStatus);
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION packagedAfterCandidateReset{};
		bool packagedPointerAfterCandidateReset = false;
		const bool candidateResetSelectedPackaged =
			resetEscapesMissingOrRetiredDurableCandidate &&
			CGameData_Manager::Recover_RuntimeActiveGameplayPointer(
				runtimePersistenceRoot,
				packagedRuntime,
				packagedAfterCandidateReset,
				packagedPointerAfterCandidateReset,
				resetStatus) &&
			packagedPointerAfterCandidateReset &&
			RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE == packagedAfterCandidateReset.eSource &&
			packagedRuntime.Revision == packagedAfterCandidateReset.Revision &&
			packagedRuntime.BootstrapContentRevision == packagedAfterCandidateReset.BootstrapContentRevision &&
			packagedRuntime.NonValtanGameplayRevision == packagedAfterCandidateReset.NonValtanGameplayRevision;

		const fs::path packagedResetRoot =
			fs::temp_directory_path() /
			(L"lostark-server-runtime-packaged-reset-contract-" + std::to_wstring(::GetCurrentProcessId()));
		error_code packagedResetError;
		fs::remove_all(packagedResetRoot, packagedResetError);
		fs::create_directories(packagedResetRoot, packagedResetError);
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION oldPackaged = packagedRuntime;
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION newPackaged = packagedRuntime;
		newPackaged.Revision.Bytes[16] ^= 0x20u;
		newPackaged.BootstrapContentRevision.Bytes[17] ^= 0x40u;
		newPackaged.NonValtanGameplayRevision.Bytes[18] ^= 0x80u;

		const bool wroteOldPackagedPointer =
			!packagedResetError &&
			CGameData_Manager::Rollback_RuntimeGameplayActivation(packagedResetRoot, oldPackaged, resetStatus);
		const bool resetAcrossPackagedDrift =
			wroteOldPackagedPointer &&
			CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged(packagedResetRoot, newPackaged, resetStatus) &&
			CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged(packagedResetRoot, newPackaged, resetStatus);
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION recoveredNewPackaged{};
		bool recoveredNewPackagedPointer = false;
		const bool recoveredResetPackage =
			resetAcrossPackagedDrift &&
			CGameData_Manager::Recover_RuntimeActiveGameplayPointer(
				packagedResetRoot,
				newPackaged,
				recoveredNewPackaged,
				recoveredNewPackagedPointer,
				resetStatus) &&
			recoveredNewPackagedPointer &&
			RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE == recoveredNewPackaged.eSource &&
			newPackaged.Revision == recoveredNewPackaged.Revision &&
			newPackaged.BootstrapContentRevision == recoveredNewPackaged.BootstrapContentRevision &&
			newPackaged.NonValtanGameplayRevision == recoveredNewPackaged.NonValtanGameplayRevision;

		const bool restoredOldPointerForCorruptJournal =
			CGameData_Manager::Rollback_RuntimeGameplayActivation(packagedResetRoot, oldPackaged, resetStatus);
		bool wroteCorruptJournal = false;

		if (restoredOldPointerForCorruptJournal)
		{
			ofstream journal(packagedResetRoot / L"active-generation.journal.json", std::ios::binary | std::ios::trunc);
			constexpr string_view corruptJournal = "{\"schema\":\"corrupt-runtime-journal\"}";
			journal.write(corruptJournal.data(), static_cast<std::streamsize>(corruptJournal.size()));
			wroteCorruptJournal = journal.good();
		}

		const bool corruptJournalResetRejected =
			wroteCorruptJournal &&
			!CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged(packagedResetRoot, newPackaged, resetStatus);
		error_code corruptJournalRemoveError;
		fs::remove(packagedResetRoot / L"active-generation.journal.json", corruptJournalRemoveError);
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION pointerAfterCorruptJournal{};
		bool pointerAfterCorruptJournalPresent = false;
		const bool corruptJournalPreservedOldPointer = corruptJournalResetRejected && !corruptJournalRemoveError &&
													   CGameData_Manager::Recover_RuntimeActiveGameplayPointer(
														   packagedResetRoot,
														   oldPackaged,
														   pointerAfterCorruptJournal,
														   pointerAfterCorruptJournalPresent,
														   resetStatus) &&
													   pointerAfterCorruptJournalPresent &&
													   oldPackaged.Revision == pointerAfterCorruptJournal.Revision;

		bool wroteCorruptPointer = false;
		{
			ofstream pointer(packagedResetRoot / L"active-generation.json", std::ios::binary | std::ios::trunc);
			constexpr string_view corruptPointer = "{\"schema\":\"corrupt-runtime-pointer\"}";
			pointer.write(corruptPointer.data(), static_cast<std::streamsize>(corruptPointer.size()));
			wroteCorruptPointer = pointer.good();
		}
		const bool corruptPointerResetRejected =
			wroteCorruptPointer &&
			!CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged(packagedResetRoot, newPackaged, resetStatus);

		fs::remove_all(packagedResetRoot, packagedResetError);
		tests.Require(
			candidateResetSelectedPackaged && recoveredResetPackage && corruptJournalPreservedOldPointer &&
				corruptPointerResetRejected,
			"Reset a missing or retired candidate to packaged idempotently and reject corrupt durable state without mutation");

		// Never contend with a user's running Server. Only the name is test-
		// owned; creation, refusal and release use the production Win32 path.
		const wstring mutexName =
			L"Local\\LostArk.Server.ValtanRuntimeActivation.Contract." + std::to_wstring(GetCurrentProcessId());
		void* ownerMutex = nullptr;
		string mutexStatus;
		const bool acquiredOwnerMutex =
			CGameData_Manager::Acquire_NamedRuntimeGameplayProcessMutex(mutexName.c_str(), ownerMutex, mutexStatus) &&
			nullptr != ownerMutex && mutexStatus.empty();
		atomic_bool secondThreadWasRefused{false};

		thread competingResetThread(
			&CRevisionProtocolChecks::Try_CompetingReset,
			std::cref(mutexName),
			std::ref(secondThreadWasRefused));

		competingResetThread.join();
		CGameData_Manager::Release_RuntimeGameplayProcessMutex(ownerMutex);

		const bool ownerReleased = nullptr == ownerMutex;
		const bool acquiredAfterRelease =
			CGameData_Manager::Acquire_NamedRuntimeGameplayProcessMutex(mutexName.c_str(), ownerMutex, mutexStatus) &&
			nullptr != ownerMutex && mutexStatus.empty();

		CGameData_Manager::Release_RuntimeGameplayProcessMutex(ownerMutex);
		tests.Require(
			acquiredOwnerMutex && secondThreadWasRefused.load() && ownerReleased && acquiredAfterRelease &&
				nullptr == ownerMutex,
			"Acquire, refuse a concurrent owner, release and reacquire through the production mutex path in an isolated namespace");

		const bool rejectedNullMutexName =
			!CGameData_Manager::Acquire_NamedRuntimeGameplayProcessMutex(nullptr, ownerMutex, mutexStatus) &&
			nullptr == ownerMutex && !mutexStatus.empty();
		const bool rejectedEmptyMutexName =
			!CGameData_Manager::Acquire_NamedRuntimeGameplayProcessMutex(L"", ownerMutex, mutexStatus) &&
			nullptr == ownerMutex && !mutexStatus.empty();

		tests.Require(
			rejectedNullMutexName && rejectedEmptyMutexName,
			"Reject a missing mutex namespace instead of creating an unprotected unnamed lock");
		fs::remove_all(runtimePersistenceRoot, runtimePersistenceError);

		valtanRoom->m_WorldEntities.pop_back();
		valtanRoom->m_GameplayCatalog.Collect_Garbage({candidateRevision});
		tests.Require(
			nullptr == valtanRoom->Resolve_GameplayGeneration(activeRevision),
			"Collect an old immutable gameplay generation after its final occurrence pin is released");

		auto capacityRoomStorage = make_unique<CGameRoom>(WORLD_ID::TRAINING_GROUND, baseGeneration);
		CGameRoom& capacityRoom = *capacityRoomStorage;
		SERVER_WORLD_ENTITY capacityBasePin{};
		capacityBasePin.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		capacityBasePin.strPatternId = "VALTAN_GENERATION_CAPACITY_PIN";
		capacityBasePin.PinnedDefinitionRevision = activeRevision;
		capacityRoom.m_WorldEntities.push_back(capacityBasePin);
		bool filledGenerationCapacity = capacityRoom.Is_Ready();
		GameplayDataRevision capacityActive = activeRevision;

		for (uint32_t ordinal = 1u;
			 filledGenerationCapacity && ordinal < CGameplayCatalogGenerations::MAX_GENERATION_COUNT;
			 ++ordinal)
		{
			GameplayDataRevision generationRevision = activeRevision;
			generationRevision.Bytes[28] ^= 0x5au;
			generationRevision.Bytes[29] = static_cast<uint8_t>(ordinal);

			auto generation = std::make_shared<CGameplayCatalog>();
			string capacityStatus;
			filledGenerationCapacity =
				generation->Load_FromBootstrap(bootstrapPath, activeRevision, generationRevision) &&
				capacityRoom.Stage_GameplayGeneration(100u + ordinal, capacityActive, generation, capacityStatus) &&
				capacityRoom.Commit_GameplayGeneration(100u + ordinal);

			if (!filledGenerationCapacity)
			{
				break;
			}

			SERVER_WORLD_ENTITY pin = capacityBasePin;
			pin.PinnedDefinitionRevision = generationRevision;
			capacityRoom.m_WorldEntities.push_back(std::move(pin));
			capacityActive = generationRevision;
		}

		GameplayDataRevision overflowRevision = activeRevision;
		overflowRevision.Bytes[28] ^= 0xa5u;
		overflowRevision.Bytes[29] ^= 0xffu;

		auto overflowGeneration = std::make_shared<CGameplayCatalog>();
		string overflowStatus;
		const bool rejectedGenerationOverflow =
			filledGenerationCapacity &&
			CGameplayCatalogGenerations::MAX_GENERATION_COUNT == capacityRoom.m_GameplayCatalog.Get_GenerationCount() &&
			overflowGeneration->Load_FromBootstrap(bootstrapPath, activeRevision, overflowRevision) &&
			!capacityRoom.Stage_GameplayGeneration(999u, capacityActive, overflowGeneration, overflowStatus) &&
			overflowStatus.find("capacity") != string::npos;

		if (!rejectedGenerationOverflow)
		{
			std::cout << "[STATUS] generation capacity count=" << capacityRoom.m_GameplayCatalog.Get_GenerationCount()
					  << ", filled=" << filledGenerationCapacity << ", status=" << overflowStatus << '\n';
		}

		tests.Require(
			rejectedGenerationOverflow,
			"Fail-close the seventeenth immutable gameplay generation while sixteen occurrence revisions remain pinned");

		const fs::path pathContractRoot =
			fs::temp_directory_path() / (L"LostArkCandidatePathContract-" + std::to_wstring(GetCurrentProcessId()));
		const fs::path siblingRoot = fs::path(pathContractRoot.native() + L"Evil");
		error_code pathContractError;
		fs::remove_all(pathContractRoot, pathContractError);
		pathContractError.clear();
		fs::remove_all(siblingRoot, pathContractError);
		fs::create_directories(pathContractRoot / L"nested", pathContractError);
		fs::create_directories(siblingRoot, pathContractError);
		{
			ofstream validFile(pathContractRoot / L"nested" / L"payload.bin", std::ios::binary | std::ios::trunc);
			validFile << "candidate-path-contract";
			ofstream siblingFile(siblingRoot / L"payload.bin", std::ios::binary | std::ios::trunc);
			siblingFile << "sibling-prefix-contract";
		}
		const fs::path canonicalContractRoot = fs::canonical(pathContractRoot, pathContractError);
		fs::path resolvedArtifact;
		string pathContractStatus;
		const bool admittedNested = !pathContractError && CGameData_Manager::Resolve_CandidateArtifactForAdmission(
															  canonicalContractRoot,
															  "nested/payload.bin",
															  resolvedArtifact,
															  pathContractStatus);
		const bool rejectedDriveQualified = !CGameData_Manager::Resolve_CandidateArtifactForAdmission(
			canonicalContractRoot,
			"C:/Windows/System32/kernel32.dll",
			resolvedArtifact,
			pathContractStatus);
		const bool rejectedParent = !CGameData_Manager::Resolve_CandidateArtifactForAdmission(
			canonicalContractRoot,
			"../LostArkCandidatePathContract-" + std::to_string(GetCurrentProcessId()) + "Evil/payload.bin",
			resolvedArtifact,
			pathContractStatus);
		const bool rejectedSiblingAbsolute = !CGameData_Manager::Resolve_CandidateArtifactForAdmission(
			canonicalContractRoot,
			siblingRoot.string() + "/payload.bin",
			resolvedArtifact,
			pathContractStatus);
		bool rejectedParentLink = true;
		pathContractError.clear();
		fs::create_directory_symlink(siblingRoot, pathContractRoot / L"parent-link", pathContractError);

		if (!pathContractError)
		{
			rejectedParentLink = !CGameData_Manager::Resolve_CandidateArtifactForAdmission(
				canonicalContractRoot,
				"parent-link/payload.bin",
				resolvedArtifact,
				pathContractStatus);
		}

		tests.Require(
			admittedNested && rejectedDriveQualified && rejectedParent && rejectedSiblingAbsolute && rejectedParentLink,
			"Admit only canonical descendant candidate files and reject drive, sibling-prefix, parent, and parent-link escapes");
		pathContractError.clear();
		fs::remove_all(pathContractRoot, pathContractError);
		pathContractError.clear();
		fs::remove_all(siblingRoot, pathContractError);
		requester->Request_Close();
		participant->Request_Close();
		app.m_SessionManager.m_Sessions.clear();
		app.m_SessionManager.m_GameplayBindingBySessionId.clear();
		app.m_Rooms.m_CharacterSelectArenas.clear();
		app.m_Rooms.m_SharedGameRooms.clear();
		app.m_GameData.m_pActiveGameplayGeneration.reset();
	}
}

// 검사 호출 · CServerGameplayContractRunner::Run_NumericBalanceOnly(ServerGameplayContractTests_Runner.cpp)
void CServerGameplayContractRunner::Run_NumericBalanceProtocol(TESTS& tests)
{
	namespace fs = std::filesystem;

	const auto runtimeBefore = CRevisionProtocolChecks::Environment(L"LOSTARK_SERVER_DATA_ROOT");
	const auto authoringBefore = CRevisionProtocolChecks::Environment(L"LOSTARK_PROJECT_DATA_ROOT");
	array<wchar_t, 32768> module{};

	GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));

	const auto runtimeSource = runtimeBefore.empty()
								   ? fs::path(module.data()).parent_path().parent_path() / L"DataFiles"
								   : fs::path(runtimeBefore);
	fs::path authoringSource = authoringBefore;

	if (authoringSource.empty())
	{
		for (auto at = runtimeSource; !at.empty(); at = at.parent_path())
		{
			if (fs::exists(at / L"Data" / L"Balance" / L"PlayerProfiles.json"))
			{
				authoringSource = at / L"Data";
				break;
			}

			if (at == at.root_path())
			{
				break;
			}
		}
	}

	const auto fixture =
		fs::temp_directory_path() / (L"lostark-numeric-contract-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
									 std::to_wstring(GetTickCount64()));

	// CServerGameplayContractRunner::Run_NumericBalanceProtocol에서 revision 저장 검사에서 바꾼 런타임·저작 경로의 환경 변수와 임시 디렉터리를 종료 시 복구한다.
	struct CLEANUP final
	{
		fs::path root;
		wstring runtime, authoring;

		// revision 저장 검사를 끝낼 때 런타임·저작 데이터의 환경 변수와 테스트 디렉터리를 정리한다.
		~CLEANUP()
		{
			SetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", runtime.empty() ? nullptr : runtime.c_str());
			SetEnvironmentVariableW(L"LOSTARK_PROJECT_DATA_ROOT", authoring.empty() ? nullptr : authoring.c_str());
			error_code error;
			const auto target = fs::absolute(root).lexically_normal();

			// Windows TEMP의 끝 구분자는 빈 filename을 남긴다. 부모 비교 전에 제거하여 소유 fixture만 정리한다.
			auto tempRoot = fs::absolute(fs::temp_directory_path()).lexically_normal();

			if (tempRoot.filename().empty())
			{
				tempRoot = tempRoot.parent_path();
			}

			if (target.parent_path() == tempRoot &&
				target.filename().wstring().starts_with(L"lostark-numeric-contract-"))
			{
				fs::remove_all(target, error);
			}
		}
	} cleanup{fixture, runtimeBefore, authoringBefore};

	try
	{
		const auto runtime = fixture / L"Server" / L"Bin" / L"DataFiles";
		const auto authoring = fixture / L"Data";
		fs::create_directories(runtime.parent_path());
		fs::create_directories(authoring);
		fs::copy(runtimeSource, runtime, fs::copy_options::recursive);
		fs::copy(authoringSource / L"Balance", authoring / L"Balance", fs::copy_options::recursive);

		for (const auto* relative :
			 {L"KoukuSaydon/KoukuSaydonComposition.json",
			  L"Encounters/KoukuSaydon/KoukuSaydonEncounter.json",
			  L"Maps/Authoring/LV_LUT_MIDNIGHTC_ED/LV_LUT_MIDNIGHTC_ED.worldsequences.json",
			  L"Valtan/Valtan.legacy-compatibility.json",
			  L"Valtan/Valtan.gameplay.json",
			  L"Encounters/Valtan/ValtanEncounter.json"})
		{
			const auto source = authoringSource / relative;

			if (fs::exists(source))
			{
				fs::create_directories((authoring / relative).parent_path());
				fs::copy_file(source, authoring / relative);
			}
		}

		const fs::path worldMirror = L"Client/Bin/DataFiles/Map/LV_LUT_MIDNIGHTC_ED.worldsequences.json";
		fs::create_directories((fixture / worldMirror).parent_path());
		fs::copy_file(authoringSource.parent_path() / worldMirror, fixture / worldMirror);
		SetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", runtime.c_str());
		SetEnvironmentVariableW(L"LOSTARK_PROJECT_DATA_ROOT", authoring.c_str());

		auto initial = std::make_shared<CGameplayCatalog>();
		const bool loaded = initial->Load();
		tests.Require(
			loaded,
			"Load an isolated exact copy of the real published Server data for numeric network transactions");

		if (!loaded)
		{
			std::cout << initial->Get_Status() << '\n';
			return;
		}

		auto room = std::make_shared<CGameRoom>(WORLD_ID::VALTAN_ARENA, initial);
		auto extra = std::make_shared<CGameRoom>(WORLD_ID::TRAINING_GROUND, initial);
		auto app = make_unique<CServerApp>();
		app->m_GameData.m_pActiveGameplayGeneration = initial;
		app->m_Rooms.m_SharedGameRooms.emplace(WORLD_ID::VALTAN_ARENA, room);
		app->m_Rooms.m_SharedGameRooms.emplace(WORLD_ID::TRAINING_GROUND, extra);
		string status;
		tests.Require(
			room->Is_Ready() && extra->Is_Ready() && app->m_GameData.m_NumericBalanceStore.Initialize(initial, status),
			"Initialize the shared room cohort and Server numeric store without a listener or Client process");
		array<shared_ptr<CClientSession>, 4> sessions;
		array<vector<S2C_BALANCE_RESULT>, 4> results;
		array<vector<S2C_BALANCE_SNAPSHOT>, 4> snapshots;
		bool decoded = true, joined = true;

		for (size_t i = 0; i < sessions.size(); ++i)
		{
			const SESSION_ID id = 99301u + i;
			sessions[i] = std::make_shared<CClientSession>(
				id,
				INVALID_SOCKET,
				CClientSession::FRAME_HANDLER{},
				CClientSession::CLOSED_HANDLER{});
			sessions[i]->m_isSendRunning.store(true);
			app->m_SessionManager.m_Sessions.emplace(id, sessions[i]);
			room->Handle_Register(sessions[i]);
			C2S_ENTER_WORLD enter;
			enter.eWorldId = WORLD_ID::VALTAN_ARENA;
			enter.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
			enter.strNickName = "NumericContract" + std::to_string(i + 1u);
			joined = room->Join(id, enter) && joined;
			CSession_Manager::SESSION_GAMEPLAY_BINDING binding;
			binding.eWorldId = WORLD_ID::VALTAN_ARENA;
			binding.pSimulation = room;
			app->m_SessionManager.m_GameplayBindingBySessionId.emplace(id, std::move(binding));
		}

		tests.Require(
			joined && room->Count_HumanPlayers() == 4u,
			"Admit four transport sessions into the same published raid room");

		CRevisionProtocolChecks::Collect(sessions, decoded, results, snapshots);

		for (size_t i = 0; i < 4u; ++i)
		{
			CRevisionProtocolChecks::Submit(
				app,
				sessions,
				i,
				PACKET_TYPE::C2S_BALANCE_QUERY,
				C2S_BALANCE_QUERY{1u, 0u});
		}

		app->m_GameData.Update_GameData(app->m_Rooms);
		CRevisionProtocolChecks::Collect(sessions, decoded, results, snapshots);

		const auto originalNumeric = app->m_GameData.m_NumericBalanceStore.Get_NumericRevision();
		bool pages = decoded;

		for (const auto& set : snapshots)
		{
			pages = pages && set.size() == 1u && set.front().NumericRevision == originalNumeric &&
					set.front().iPageIndex == 0u && set.front().iPageCount > 1u &&
					set.front().Entries.size() == MAX_BALANCE_PAGE_ENTRIES;
		}

		tests.Require(pages, "All four sessions receive the same bounded authoritative numeric revision and page");

		const auto* player = initial->Find_Player(CHARACTER_CLASS_ID::LANCE_MASTER);
		C2S_BALANCE_PATCH patch;
		patch.iRequestSequence = 2u;
		patch.BaseNumericRevision = originalNumeric;
		patch.Changes = {
			{BALANCE_DOMAIN::PLAYER,
			 "LANCE_MASTER",
			 "maximumHp",
			 double(player->iMaximumHp),
			 double(player->iMaximumHp) + 1000.},
			{BALANCE_DOMAIN::SKILL, "34010", "staggerDamage", double(initial->Find_Skill(34010u)->iStaggerDamage), 17.},
			{BALANCE_DOMAIN::BOSS,
			 "BOSS_VALTAN",
			 "maximumHp",
			 double(initial->Find_Boss("BOSS_VALTAN")->iMaximumHp),
			 double(initial->Find_Boss("BOSS_VALTAN")->iMaximumHp) + 160000.}};
		vector<BALANCE_NUMERIC_ENTRY> initialNumbers;
		GameplayDataRevision initialNumeric;
		initial->Build_NumericBalanceSnapshot(initialNumbers, initialNumeric, status);

		auto percentEntry = initialNumbers.begin();

		for (; percentEntry != initialNumbers.end(); ++percentEntry)
		{
			const auto& entry = *percentEntry;

			if (entry.eDomain == BALANCE_DOMAIN::PATTERN_DAMAGE && entry.strId.starts_with("O|") &&
				entry.strField == "maxHpDamagePercent" && entry.fValue == 10.)
			{
				break;
			}
		}

		tests.Require(
			percentEntry != initialNumbers.end(),
			"Published Kouku includes an editable ten-percent damage outcome");

		if (percentEntry == initialNumbers.end())
		{
			return;
		}

		const auto percentId = percentEntry->strId;
		patch.Changes.push_back({BALANCE_DOMAIN::PATTERN_DAMAGE, percentId, "maxHpDamagePercent", 10., 8.});

		const auto* altV = initial->Find_DamageProfile("damage.player.34630");
		patch.Changes.push_back(
			{BALANCE_DOMAIN::DAMAGE,
			 "damage.player.34630",
			 "bossHealthBarDamage",
			 double(altV->iBossHealthBarDamage),
			 34.});

		const bool sent = CRevisionProtocolChecks::Submit(app, sessions, 2u, PACKET_TYPE::C2S_BALANCE_PATCH, patch);
		app->m_GameData.Update_GameData(app->m_Rooms);

		auto competing = patch;
		competing.iRequestSequence = 3u;
		CRevisionProtocolChecks::Submit(app, sessions, 1u, PACKET_TYPE::C2S_BALANCE_PATCH, competing);
		app->m_GameData.Update_GameData(app->m_Rooms);
		CRevisionProtocolChecks::Collect(sessions, decoded, results, snapshots);

		const bool settled = CRevisionProtocolChecks::Settle(app, sessions, decoded, results, snapshots);
		const auto appliedNumeric = app->m_GameData.m_NumericBalanceStore.Get_NumericRevision();
		bool sameResult = sent && settled && decoded && appliedNumeric != originalNumeric;

		// 판단 1. 저장 요청을 보낸 세션만 요청 번호를 돌려받고 나머지 세션은 같은 변경분을 통지받는다.
		for (size_t i = 0; sameResult && i < results.size(); ++i)
		{
			const uint32_t expectedSequence = (i == 2u ? 2u : 0u);
			sameResult = false;

			for (const S2C_BALANCE_RESULT& result : results[i])
			{
				if (result.eResult == BALANCE_APPLY_RESULT::APPLIED && result.ActiveNumericRevision == appliedNumeric &&
					result.iRequestSequence == expectedSequence)
				{
					sameResult = true;
					break;
				}
			}
		}

		const auto busy = std::ranges::find(results[1], BALANCE_APPLY_RESULT::BUSY, &S2C_BALANCE_RESULT::eResult);
		tests.Require(
			sameResult && busy != results[1].end(),
			"A nonleader session's typed save validates, persists and broadcasts one applied revision to all four; competing in-flight save is BUSY");

		for (const auto& result : results[2])
		{
			if (result.eResult != BALANCE_APPLY_RESULT::APPLIED)
			{
				std::cout << "[NUMERIC] " << result.strReason << '\n';
			}
		}

		if (!settled)
		{
			return; // Dependent checks require this transaction's committed revision.
		}

		const auto committed = app->m_GameData.m_pActiveGameplayGeneration;
		const auto expectedHp = player->iMaximumHp + 1000u;

		tests.Require(
			sameResult && room->Get_ActiveGameplayGeneration() == committed &&
				extra->Get_ActiveGameplayGeneration() == committed &&
				CRevisionProtocolChecks::Check_Players(expectedHp, room->m_Players.begin(), room->m_Players.end()),
			"Every live room commits before the next simulation tick and all four player maximum HP values agree");

		const bool activated = room->Activate_Encounter("boss.valtan.center");
		C2S_VALTAN_TEST_REQUEST play;
		play.iRequestSequence = 1u;
		play.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
		play.strBossPlacementId = "boss.valtan.center";
		play.strPatternId = "VALTAN_FIST_IN_OUT";
		play.ExpectedDefinitionRevision = committed->Get_ActiveRevision();
		room->Handle_ValtanTest(sessions[2]->Get_SessionId(), play);
		room->Tick(1.f / 30.f);
		CRevisionProtocolChecks::Collect(sessions, decoded, results, snapshots);
		auto* replayBoss = room->Find_TestBoss();
		const auto savedBossHp = committed->Find_Boss("BOSS_VALTAN")->iMaximumHp;
		const bool started = activated && replayBoss && replayBoss->strPatternId == play.strPatternId &&
							 replayBoss->iMaximumHp == savedBossHp && replayBoss->iCurrentHp == savedBossHp;
		auto replay = play;
		replay.iRequestSequence = 2u;
		replay.eOperation = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID;
		replay.iPredecessorRoomTestEpoch = room->m_ValtanPatternIdTest.iRoomTestEpoch;
		replay.iPredecessorPatternSequence = room->m_ValtanPatternIdTest.iExpectedPatternSequence;
		replay.ExpectedDefinitionRevision = room->m_ValtanPatternIdTest.PinnedDefinitionRevision;
		replay.ReplacementDefinitionRevision = committed->Get_ActiveRevision();

		if (replayBoss)
		{
			replayBoss->iCurrentHp /= 2u;
		}

		room->Handle_ValtanTest(sessions[2]->Get_SessionId(), replay);
		room->Tick(1.f / 30.f);
		CRevisionProtocolChecks::Collect(sessions, decoded, results, snapshots);
		replayBoss = room->Find_TestBoss();
		tests.Require(
			started && replayBoss && replayBoss->strPatternId == play.strPatternId &&
				replayBoss->iPatternSequence > replay.iPredecessorPatternSequence &&
				replayBoss->iMaximumHp == savedBossHp && replayBoss->iCurrentHp == savedBossHp &&
				room->m_GameplayCatalog.Find_Skill(34010u)->iStaggerDamage == 17u &&
				room->Get_ActiveGameplayGeneration() == committed,
			"Save then Complete Play and Restart reuse the new boss HP and skill values without an executable restart");
		CRevisionProtocolChecks::Submit(app, sessions, 0u, PACKET_TYPE::C2S_BALANCE_PATCH, competing);
		CRevisionProtocolChecks::Settle(app, sessions, decoded, results, snapshots);

		tests.Require(
			CRevisionProtocolChecks::Has_0(results[0].begin(), results[0].end()),
			"A later competing draft is rejected as stale instead of silently overwriting saved numbers");

		const auto disk = runtime / L"Gameplay" / L"Gameplay.bootstrap";
		const auto source = authoring / L"Balance" / L"Profiles" / L"Retail.balanceprofile.json";
		const auto saved = CRevisionProtocolChecks::Read(disk), savedSource = CRevisionProtocolChecks::Read(source);
		auto invalid = patch;
		invalid.iRequestSequence = 4u;
		invalid.BaseNumericRevision = appliedNumeric;
		invalid.Changes = {{BALANCE_DOMAIN::PLAYER, "LANCE_MASTER", "maximumHp", double(expectedHp), 0.}};
		CRevisionProtocolChecks::Submit(app, sessions, 3u, PACKET_TYPE::C2S_BALANCE_PATCH, invalid);
		CRevisionProtocolChecks::Settle(app, sessions, decoded, results, snapshots);

		// 유효하지 않은 수치 후보를 제출한 뒤 메모리에 활성인 값과 저장된 원본·부트스트랩 바이트를 모두 읽는다.
		// 한쪽만 원복된 실패를 놓치지 않기 위해서다.
		tests.Require(
			app->m_GameData.m_pActiveGameplayGeneration == committed && CRevisionProtocolChecks::Read(disk) == saved &&
				CRevisionProtocolChecks::Read(source) == savedSource &&
				CRevisionProtocolChecks::Match(results[3].begin(), results[3].end()),
			"Invalid numeric candidates preserve both active memory and exact saved source/bootstrap bytes");

		auto failing = invalid;
		failing.iRequestSequence = 5u;
		failing.Changes.front().fValue = double(expectedHp) + 1000.;

		const HANDLE locked = CreateFileW(
			disk.c_str(),
			GENERIC_READ,
			FILE_SHARE_READ | FILE_SHARE_WRITE,
			nullptr,
			OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL,
			nullptr);

		CRevisionProtocolChecks::Submit(app, sessions, 0u, PACKET_TYPE::C2S_BALANCE_PATCH, failing);

		const bool failedSettled = CRevisionProtocolChecks::Settle(app, sessions, decoded, results, snapshots);

		if (locked != INVALID_HANDLE_VALUE)
		{
			CloseHandle(locked);
		}

		tests.Require(
			locked != INVALID_HANDLE_VALUE && failedSettled &&
				app->m_GameData.m_pActiveGameplayGeneration == committed &&
				CRevisionProtocolChecks::Read(disk) == saved && CRevisionProtocolChecks::Read(source) == savedSource &&
				CRevisionProtocolChecks::Match2(results[0].begin(), results[0].end()),
			"A real Windows replacement lock yields SAVE_FAILED and rolls back prior source writes without changing any room");
		CGameplayCatalog restarted;
		vector<BALANCE_NUMERIC_ENTRY> restartedEntries;
		GameplayDataRevision restartedNumeric;
		const bool reload =
			restarted.Load() && restarted.Build_NumericBalanceSnapshot(restartedEntries, restartedNumeric, status);

		tests.Require(
			reload && restartedNumeric == appliedNumeric &&
				restarted.Get_ActiveRevision() == initial->Get_ActiveRevision() &&
				restarted.Find_Player(CHARACTER_CLASS_ID::LANCE_MASTER)->iMaximumHp == expectedHp,
			"Restart validates the durable numeric receipt and restores numbers with the same gameplay/presentation parent");

		tests.Require(
			reload && restarted.Find_DamageProfile("damage.player.34630")->iBossHealthBarDamage == 34u &&
				CRevisionProtocolChecks::Has_RestartedEntries(
					percentId,
					restartedEntries.begin(),
					restartedEntries.end()),
			"Kouku ten-to-eight-percent damage and separate ALT_V boss-bar tuning are persisted and restored by the native Server");

		auto newRoom =
			std::make_shared<CGameRoom>(WORLD_ID::CHARACTER_SELECT_ARENA, app->m_GameData.m_pActiveGameplayGeneration);

		tests.Require(
			newRoom->Is_Ready() && newRoom->Get_ActiveGameplayGeneration() == committed &&
				newRoom->m_GameplayCatalog.Find_Player(CHARACTER_CLASS_ID::LANCE_MASTER)->iMaximumHp == expectedHp,
			"A newly created private room starts from the committed numeric generation");

		auto common = restartedEntries.begin();

		for (; common != restartedEntries.end(); ++common)
		{
			const auto& entry = *common;

			if (entry.eDomain == BALANCE_DOMAIN::STAGGER && entry.strId == "RAID_COMMON" &&
				entry.strField == "staggerGaugeMaximum")
			{
				break;
			}
		}

		const bool oneStagger =
			CRevisionProtocolChecks::Count_RestartedEntries(restartedEntries.begin(), restartedEntries.end()) == 1;

		tests.Require(
			oneStagger && common != restartedEntries.end() &&
				common->fValue == double(initial->Get_RaidStaggerMaximum()),
			"Numeric Stagger view exposes exactly one shared raid maximum matching the published catalogue");

		if (oneStagger && common != restartedEntries.end())
		{
			const auto originalMaximum = static_cast<uint32_t>(common->fValue);
			const auto temporaryMaximum = originalMaximum + 1000u;
			bool roundTrip = true;
			auto retainedStagger = std::make_shared<SERVER_WORLD_ENTITY>();

			for (uint32_t turn = 0u; turn != 2u; ++turn)
			{
				const auto before = turn == 0u ? originalMaximum : temporaryMaximum;
				const auto after = turn == 0u ? temporaryMaximum : originalMaximum;
				auto* gaugeBoss = room->Find_TestBoss();

				if (gaugeBoss)
				{
					gaugeBoss->BossCombat.iStaggerMaximum = before;
					gaugeBoss->BossCombat.iStaggerCurrent = before * 3u / 4u;
					gaugeBoss->iKoukuItemStaggerMaximum = before;
					gaugeBoss->iKoukuItemStaggerCredit = before * 3u / 4u;
					retainedStagger->iKoukuItemStaggerMaximum = before;
					retainedStagger->iKoukuItemStaggerCredit = before * 3u / 4u;
					gaugeBoss->KoukuRetainedLogicOwners = {retainedStagger};
				}

				C2S_BALANCE_PATCH staggerPatch;
				staggerPatch.iRequestSequence = 6u + turn;
				staggerPatch.BaseNumericRevision = app->m_GameData.m_NumericBalanceStore.Get_NumericRevision();
				staggerPatch.Changes = {
					{BALANCE_DOMAIN::STAGGER, "RAID_COMMON", "staggerGaugeMaximum", double(before), double(after)}};

				const bool sentStagger =
					CRevisionProtocolChecks::Submit(app, sessions, 0u, PACKET_TYPE::C2S_BALANCE_PATCH, staggerPatch);
				const bool settledStagger = CRevisionProtocolChecks::Settle(app, sessions, decoded, results, snapshots);
				const auto active = app->m_GameData.m_pActiveGameplayGeneration;
				CGameplayCatalog durable;
				gaugeBoss = room->Find_TestBoss();

				const bool ratioPreserved = gaugeBoss && gaugeBoss->BossCombat.iStaggerMaximum == after &&
											gaugeBoss->BossCombat.iStaggerCurrent == after * 3u / 4u &&
											gaugeBoss->iKoukuItemStaggerMaximum == after &&
											gaugeBoss->iKoukuItemStaggerCredit == after * 3u / 4u &&
											retainedStagger->iKoukuItemStaggerMaximum == after &&
											retainedStagger->iKoukuItemStaggerCredit == after * 3u / 4u;

				tests.Require(
					ratioPreserved,
					"Live and retained stagger windows preserve their progress ratio through a numeric maximum edit");

				roundTrip = ratioPreserved && roundTrip && sentStagger && settledStagger && durable.Load() &&
							durable.Get_RaidStaggerMaximum() == after && active->Get_RaidStaggerMaximum() == after &&
							room->Get_ActiveGameplayGeneration() == active &&
							extra->Get_ActiveGameplayGeneration() == active &&
							CRevisionProtocolChecks::Match3(staggerPatch, results[0].begin(), results[0].end());
			}

			tests.Require(
				roundTrip && app->m_GameData.m_NumericBalanceStore.Get_NumericRevision() == appliedNumeric &&
					CRevisionProtocolChecks::Read(source) == savedSource &&
					CRevisionProtocolChecks::Read(disk) == saved,
				"Shared raid stagger Save+Apply roundtrip raises the published maximum by 1000 then restores it, activates every room and restores exact source/bootstrap bytes");
		}

		for (const auto& session : sessions)
		{
			session->Request_Close();
		}

		app->m_SessionManager.m_Sessions.clear();
		app->m_SessionManager.m_GameplayBindingBySessionId.clear();
		app->m_Rooms.m_SharedGameRooms.clear();
		std::cout << "[NUMERIC_4P] revision=" << Format_GameplayDataRevision(appliedNumeric)
				  << " fixture=" << fixture.string() << '\n';
	}
	catch (const exception& error)
	{
		tests.Require(false, "Numeric transport fixture completed without unexpected filesystem/runtime exception");
		std::cout << error.what() << '\n';
	}
}

NS_END
