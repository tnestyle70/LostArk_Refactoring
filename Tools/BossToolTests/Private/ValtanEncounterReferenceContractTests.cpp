#include "../../Build/Tool_Defines.h"
#include <Windows.h>
#include "EncounterPatternReference.h"

NS_BEGIN(ValtanEncounterReferenceTestsDetail)
// 호출 위치 · VerifyEncounterTrashActionAdmission. 호출자에게 돌려주는 결과는 condition이다.
static bool Require(const bool condition, const char* message)
{
	if (!condition)
	{
		cerr << "ValtanEncounterReferenceContracts: " << message << '\n';
	}

	return condition;
}

// 호출 위치 · VerifyEncounterTrashActionAdmission.
static string ReadText(const filesystem::path& path)
{
	ifstream stream(path, ios::binary);

	return {istreambuf_iterator<char>(stream), istreambuf_iterator<char>()};
}

static bool Is_FiniteValue(const f32_t value)
{
	return std::isfinite(value);
}

// 호출 위치 · Run_ValtanEncounterReferenceContractTests. 검사 조건 중 nullptr != committedTrash가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyEncounterTrashActionAdmission(const filesystem::path& root)
{
	using namespace Client;
	const auto sourcePath = root / "Data/Encounters/Valtan/ValtanEncounter.json";
	const string original = ReadText(sourcePath);
	CEncounterPatternReference reference;
	string status;
	const bool loaded = reference.Load(sourcePath, status);

	if (!Require(loaded, status.c_str()))
	{
		return false;
	}

	const auto* committedPatterns = reference.Get_Patterns().data();
	const auto committedCount = reference.Get_Patterns().size();
	const auto committedEncounter = reference.Get_EncounterId();
	const auto committedBoss = reference.Get_BossArchetypeId();
	const auto committedTickHz = reference.Get_FixedTickHz();
	const auto* committedTrash = reference.Find_Pattern("VALTAN_TRASH");

	// 판단 1. 최신 조우 문서에서 실제 Trash 패턴이 로드돼야 한다. 필수 패턴 자체가 없는 상태를 잘못된 행동 정의의 거절 성공으로 세지 않는다.
	if (!Require(nullptr != committedTrash, "latest encounter did not load Trash"))
	{
		return false;
	}

	const auto* committedPizza = reference.Find_Pattern("VALTAN_SIX_PIZZA_106");

	// 판단 2. 최신 육피자 패턴이 있고 시작에 생존자 한 명을 고정한 뒤 매 틱 조준하는지 본다. 이동 정의가 있어야 그 내용을 읽는다.
	//   지정 앵커로 도약하기 전에 앵커로 이동하고 실제 착지 앵커 ID 및 세 좌표가 유한해야 한다. 한 항목이라도 사라지면 원본 판정 권한 보존 검증을 중단한다.
	if (!Require(
			nullptr != committedPizza && committedPizza->targetPolicy == "LOCK_RANDOM_ALIVE_ON_START" &&
				committedPizza->aimPolicy == "TRACK_TARGET_EACH_TICK" && committedPizza->serverMotion.has_value() &&
				committedPizza->serverMotion->kind == "LEAP_TO_ANCHOR" &&
				committedPizza->serverMotion->bMoveToAnchorBeforeTakeoff &&
				committedPizza->serverMotion->anchorId == "anchor.valtan.six-pizza-106.landing" &&
				std::all_of(
					committedPizza->serverMotion->landingPosition.begin(),
					committedPizza->serverMotion->landingPosition.end(),
					Is_FiniteValue),
			"encounter Product did not retain six-pizza target/motion authority"))
	{
		return false;
	}

	const auto committedDuration = committedTrash->iTotalDurationMs;
	size_t committedGripStageCount = 0u;

	for (const char* const patternId : {"VALTAN_TRASH", "VALTAN_TRASH_CATCH_IF", "VALTAN_CATCH_BREATH"})
	{
		const auto* capturePattern = reference.Find_Pattern(patternId);

		if (!Require(nullptr != capturePattern, "encounter Product lost a left-hand capture Pattern"))
		{
			return false;
		}

		for (const auto& stage : capturePattern->stages)
		{
			if (!stage.gripLocalOffset.has_value())
			{
				continue;
			}

			++committedGripStageCount;

			if (!Require(
					std::abs(stage.gripLocalOffset->fForwardM) <= 1.e-6f &&
						std::abs(stage.gripLocalOffset->fUpM + 0.9f) <= 1.e-6f &&
						std::abs(stage.gripLocalOffset->fRightM) <= 1.e-6f,
					"encounter Product changed the authored wrist-local correction"))
			{
				return false;
			}
		}
	}

	if (!Require(7u == committedGripStageCount, "encounter Product did not retain all seven stable capture actions"))
	{
		return false;
	}

	const auto* committedStagger = reference.Find_Pattern("VALTAN_STAGGER_SLOT");
	const ENCOUNTER_STAGE_REFERENCE* committedStaggerChannel = nullptr;

	if (nullptr != committedStagger)
	{
		const auto channel =
			ranges::find(committedStagger->stages, "CHANNEL", &Client::ENCOUNTER_STAGE_REFERENCE::stageId);

		if (channel != committedStagger->stages.end())
		{
			committedStaggerChannel = &(*channel);
		}
	}

	if (!Require(
			nullptr != committedStagger && nullptr != committedStaggerChannel &&
				std::abs(committedStaggerChannel->fVerticalOffsetM - 0.5f) <= 1.e-6f,
			"encounter Product did not retain the Stage-owned magic-orb offset"))
	{
		return false;
	}

	// 이 하네스가 사용하는 ScopedEncounterFixture의 테스트 동작을 묶는다. ~ScopedEncounterFixture에서 접근할 수 있다.
	struct ScopedEncounterFixture
	{
		filesystem::path Directory, File;
		bool ownsDirectory = false;
		// 자신이 만든 임시 디렉터리만 검사 종료 시 정리한다.
		~ScopedEncounterFixture()
		{
			if (!ownsDirectory)
			{
				return;
			}

			error_code ignored;
			filesystem::remove(File, ignored);
			filesystem::remove(Directory, ignored);
		}
	} fixture;
	error_code fileError;
	fixture.Directory =
		filesystem::temp_directory_path(fileError) /
		("LostArkEncounterReference-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
	fixture.File = fixture.Directory / "Encounter.json";
	fixture.ownsDirectory = !fileError && filesystem::create_directory(fixture.Directory, fileError);

	if (!Require(fixture.ownsDirectory && !fileError, "encounter reference fixture directory could not be created"))
	{
		return false;
	}

	const auto writeFixture = [&](const string& text)
	{
		ofstream output(fixture.File, ios::binary | ios::trunc);
		output << text;
		output.flush();
		return output.good();
	};
	size_t rejectionCount = 0u;
	const char* stageMotionError = "Encounter stage v4 motion is invalid:";
	const char* stageActionsError = "Encounter stage v4 actions are invalid:";
	const char* stageBranchesError = "Encounter stage v4 branches are invalid:";
	const auto rejectedWithoutCommit =
		[&](const string& text, const char* label, const char* errorPrefix = "Encounter stage v4 field is invalid:")
	{
		if (!Require(writeFixture(text), "encounter fixture write failed"))
		{
			return false;
		}

		const bool rejected = !reference.Load(fixture.File, status);
		const bool preserved =
			reference.Is_Ready() && reference.Get_Patterns().data() == committedPatterns &&
			reference.Get_Patterns().size() == committedCount && reference.Get_EncounterId() == committedEncounter &&
			reference.Get_BossArchetypeId() == committedBoss && reference.Get_FixedTickHz() == committedTickHz &&
			reference.Find_Pattern("VALTAN_TRASH") == committedTrash &&
			committedTrash->iTotalDurationMs == committedDuration;

		if (!Require(
				rejected && preserved && status.find(errorPrefix) == 0u,
				(string("encounter reference accepted or partially committed ") + label + ": " + status).c_str()))
		{
			return false;
		}

		++rejectionCount;
		return true;
	};
	const auto actionText = [](const string& kind,
							   const string& trigger,
							   const string& target,
							   const uint32_t value,
							   const uint32_t duration)
	{
		return "{\"trigger\":\"" + trigger + "\",\"kind\":\"" + kind + "\",\"targetId\":\"" + target +
			   "\",\"value\":" + to_string(value) + ",\"durationMs\":" + to_string(duration) + "}";
	};
	const auto firstGripKey = original.find("\"gripLocalOffset\"");
	const auto firstGripObject = original.find('{', firstGripKey);
	const auto firstGripEnd = original.find('}', firstGripObject);
	const auto firstGripComma = original.rfind(',', firstGripKey);

	if (!Require(
			firstGripKey != string::npos && firstGripObject != string::npos && firstGripEnd != string::npos &&
				firstGripComma != string::npos,
			"encounter Product has no gripLocalOffset fixture"))
	{
		return false;
	}

	auto missingGrip = original;
	missingGrip.erase(firstGripComma, firstGripEnd - firstGripComma + 1u);

	if (!rejectedWithoutCommit(
			missingGrip,
			"missing capture gripLocalOffset",
			"Encounter capture hit fields are incomplete:"))
	{
		return false;
	}

	const auto firstGripUp = original.find("\"upM\"", firstGripObject);
	const auto firstGripUpColon = original.find(':', firstGripUp);
	const auto firstGripUpValue = original.find_first_not_of(" \t\r\n", firstGripUpColon + 1u);
	const auto firstGripUpEnd = original.find_first_of(",}\r\n", firstGripUpValue);

	if (!Require(
			firstGripUp != string::npos && firstGripUpColon != string::npos && firstGripUpValue != string::npos &&
				firstGripUpEnd != string::npos,
			"encounter Product grip up component could not be located"))
	{
		return false;
	}

	auto invalidGrip = original;
	invalidGrip.replace(firstGripUpValue, firstGripUpEnd - firstGripUpValue, "10.01");

	if (!rejectedWithoutCommit(
			invalidGrip,
			"out-of-range capture gripLocalOffset",
			"Encounter capture hit contract is invalid:"))
	{
		return false;
	}

	for (const auto& [kind, target] : array<pair<string, string>, 2>{
			 pair{"DAMAGE_GRABBED_PLAYERS", "damage.valtan.charge-grab-roar"},
			 pair{"EXECUTE_GRABBED_PLAYERS", "boss.attachment.left-hand"}})
	{
		const auto kindAt = original.find('"' + kind + '"');
		const auto begin = original.rfind('{', kindAt);
		const auto end = original.find('}', kindAt);

		if (!Require(
				kindAt != string::npos && begin != string::npos && end != string::npos,
				"latest encounter lost a typed grabbed-player action"))
		{
			return false;
		}

		const auto replaceAction = [&](const string& action)
		{
			auto text = original;
			text.replace(begin, end - begin + 1u, action);
			return text;
		};
		CEncounterPatternReference validFixture;

		if (!Require(
				writeFixture(replaceAction(actionText(kind, "ENTER", target, 0u, 0u))) &&
					validFixture.Load(fixture.File, status),
				"valid typed action fixture was rejected"))
		{
			return false;
		}

		if (!rejectedWithoutCommit(
				replaceAction(actionText(kind, "EXIT", target, 0u, 0u)),
				"typed impact EXIT",
				stageActionsError) ||
			!rejectedWithoutCommit(
				replaceAction(actionText(kind, "ENTER", "boss.attachment.right-hand", 0u, 0u)),
				"typed impact target",
				stageActionsError) ||
			!rejectedWithoutCommit(
				replaceAction(actionText(kind, "ENTER", target, 1u, 0u)),
				"typed impact value",
				stageActionsError) ||
			!rejectedWithoutCommit(
				replaceAction(actionText(kind, "ENTER", target, 0u, 1u)),
				"typed impact duration",
				stageActionsError) ||
			!rejectedWithoutCommit(
				replaceAction(actionText("UNKNOWN_GRABBED_ACTION", "ENTER", target, 0u, 0u)),
				"unknown typed impact",
				stageActionsError) ||
			!rejectedWithoutCommit(
				replaceAction(
					actionText(kind, "ENTER", target, 0u, 0u) + ',' +
					actionText("RETARGET_RANDOM_ALIVE", "ENTER", "boss.target.pattern", 1u, 0u)),
				"shared typed impact transaction",
				stageActionsError))
		{
			return false;
		}

		const auto stageAt = original.rfind("\"stageId\"", begin);
		const auto hitAt = original.find("\"hitShape\"", stageAt);
		const auto noneAt = original.find("\"NONE\"", hitAt);

		if (!Require(
				stageAt != string::npos && hitAt < begin && noneAt < begin,
				"typed impact fixture does not have its own NONE hit stage"))
		{
			return false;
		}

		auto hitConflict = original;
		hitConflict.replace(noneAt, 6u, "\"BOX\"");

		if (!rejectedWithoutCommit(hitConflict, "typed impact with ordinary hit shape", stageActionsError))
		{
			return false;
		}
	}

	const auto branchAt = original.find("\"ANY_PLAYER_GRABBED\"");

	if (!Require(branchAt != string::npos, "latest Trash has no ANY_PLAYER_GRABBED branch"))
	{
		return false;
	}

	auto unknownBranch = original;
	unknownBranch.replace(branchAt, string("\"ANY_PLAYER_GRABBED\"").size(), "\"UNKNOWN_PLAYER_GRABBED\"");

	if (!rejectedWithoutCommit(unknownBranch, "unknown grabbed-player branch", stageBranchesError))
	{
		return false;
	}

	if (!Require(
			nullptr != reference.Find_Pattern("VALTAN_GHOST_FINALE") &&
				nullptr != reference.Find_Pattern("VALTAN_WARP") &&
				nullptr != reference.Find_Pattern("VALTAN_FIST_IN_OUT"),
			"latest encounter lost the finale, portal, or independent donut owner"))
	{
		return false;
	}

	// 검사 코드의 VerifyEncounterTrashActionAdmission에서 지역 값 또는 입출력 형식으로 사용한다.
	struct FieldMutation
	{
		const char* pattern;
		const char* scope;
		const char* field;
		const char* replacement;
		const char* errorPrefix = "Encounter stage v4 field is invalid:";
	};
	const auto replaceField = [](string text, const FieldMutation& mutation)
	{
		const string patternId = '"' + string(mutation.pattern) + '"';
		size_t cursor = text.find("\"patterns\"");
		size_t patternAt = string::npos;

		while (cursor != string::npos)
		{
			cursor = text.find("\"patternId\"", cursor);

			if (cursor == string::npos)
			{
				break;
			}

			const auto colon = text.find(':', cursor);
			const auto value = text.find_first_not_of(" \t\r\n", colon + 1u);

			if (value != string::npos && text.compare(value, patternId.size(), patternId) == 0)
			{
				patternAt = value;
				break;
			}

			++cursor;
		}

		if (patternAt == string::npos)
		{
			return string{};
		}

		const auto nextPatternAt = text.find("\"patternId\"", patternAt + patternId.size());
		cursor = patternAt;

		const string scope = mutation.scope;

		if (!scope.empty())
		{
			if (scope != "finale" && scope != "serverMotion")
			{
				cursor = text.find("\"stages\"", cursor);
			}

			cursor = text.find('"' + scope + '"', cursor);
		}

		if (cursor == string::npos || cursor >= nextPatternAt)
		{
			return string{};
		}

		const auto fieldAt = text.find('"' + string(mutation.field) + '"', cursor);

		if (fieldAt == string::npos || fieldAt >= nextPatternAt)
		{
			return string{};
		}

		const auto colon = text.find(':', fieldAt);
		const auto begin = text.find_first_not_of(" \t\r\n", colon + 1u);

		if (begin == string::npos || begin >= nextPatternAt)
		{
			return string{};
		}

		size_t end = text.find_first_of(",}\r\n", begin);

		if (text[begin] == '[')
		{
			end = text.find(']', begin) + 1u;
		}
		else if (text[begin] == '"')
		{
			end = text.find('"', begin + 1u) + 1u;
		}

		if (end == string::npos || end <= begin || end > nextPatternAt)
		{
			return string{};
		}

		if (mutation.replacement == nullptr)
		{
			const auto separator = text.find_last_not_of(" \t\r\n", fieldAt - 1u);

			if (separator == string::npos || text[separator] != ',')
			{
				return string{};
			}

			text.erase(separator, end - separator);
		}
		else
		{
			text.replace(begin, end - begin, mutation.replacement);
		}

		return text;
	};
	const auto invalidGameplayPhase =
		replaceField(original, {"VALTAN_GHOST_RESPAWN_AUDITION", "STEP_01", "value", "4"});

	if (!Require(!invalidGameplayPhase.empty(), "ghost-respawn gameplay phase fixture was not staged") ||
		!rejectedWithoutCommit(invalidGameplayPhase, "ghost-respawn gameplay phase 4", stageActionsError))
	{
		return false;
	}

	auto dynamicFinale = replaceField(original, {"VALTAN_GHOST_FINALE", "finale", "maximumActiveGhosts", "2"});
	dynamicFinale = replaceField(
		std::move(dynamicFinale),
		{"VALTAN_GHOST_FINALE", "finale", "ghostPatternIds", "[\"VALTAN_FOUR_SLASH\",\"VALTAN_WHIRLWIND\"]"});

	const string canonicalFinaleId = "\"VALTAN_GHOST_FINALE\"";
	const string genericFinaleId = "\"VALTAN_FIXTURE_DYNAMIC_FINALE\"";

	for (size_t at = dynamicFinale.find(canonicalFinaleId); at != string::npos;
		 at = dynamicFinale.find(canonicalFinaleId, at + genericFinaleId.size()))
	{
		dynamicFinale.replace(at, canonicalFinaleId.size(), genericFinaleId);
	}

	CEncounterPatternReference dynamicFinaleReference;

	if (!Require(
			!dynamicFinale.empty() && writeFixture(dynamicFinale) &&
				dynamicFinaleReference.Load(fixture.File, status) &&
				nullptr != dynamicFinaleReference.Find_Pattern("VALTAN_FIXTURE_DYNAMIC_FINALE"),
			"data-driven two-child reordered finale was rejected"))
	{
		return false;
	}

	const char* extensionError = "Encounter pattern extensions are invalid:";

	// Exercise the actual whole-Encounter entry reader, including legacy omission.
	const auto setFinaleInterval = [](string text, const char* key, const char* value)
	{
		const auto finaleAt = text.find("\"finale\"");
		const auto begin = text.find('{', finaleAt);
		const auto end = text.find('}', begin);

		if (finaleAt == string::npos || begin == string::npos || end == string::npos)
		{
			return string{};
		}

		const string token = '"' + string(key) + '"';
		const auto keyAt = text.find(token, begin);

		if (keyAt == string::npos || keyAt >= end)
		{
			if (nullptr != value)
			{
				text.insert(end, "," + token + ":" + value);
			}

			return text;
		}

		const auto colon = text.find(':', keyAt);
		const auto valueAt = text.find_first_not_of(" \t\r\n", colon + 1u);
		const auto valueEnd = text.find_first_of(",}\r\n", valueAt);

		if (colon >= end || valueAt >= end || valueEnd == string::npos)
		{
			return string{};
		}

		if (nullptr != value)
		{
			text.replace(valueAt, valueEnd - valueAt, value);
		}
		else
		{
			const auto commaBefore = text.rfind(',', keyAt);

			if (commaBefore == string::npos || commaBefore < begin)
			{
				return string{};
			}

			text.erase(commaBefore, valueEnd - commaBefore);
		}

		return text;
	};
	auto legacyIntervals = setFinaleInterval(original, "auxiliarySpawnIntervalMs", nullptr);
	legacyIntervals = setFinaleInterval(std::move(legacyIntervals), "portalSpawnIntervalMs", nullptr);

	if (!Require(!legacyIntervals.empty(), "legacy finale interval fixture was not staged"))
	{
		return false;
	}

	size_t intervalAdmissionCount = 0u;

	for (const auto& intervals : array<array<const char*, 2u>, 6u>{
			 array<const char*, 2u>{nullptr, nullptr},
			 array<const char*, 2u>{"5000", nullptr},
			 array<const char*, 2u>{nullptr, "10000"},
			 array<const char*, 2u>{"1", "600000"},
			 array<const char*, 2u>{"5000", "10000"},
			 array<const char*, 2u>{"5000", "0"}})
	{
		auto text = setFinaleInterval(legacyIntervals, "auxiliarySpawnIntervalMs", intervals[0]);
		text = setFinaleInterval(std::move(text), "portalSpawnIntervalMs", intervals[1]);
		CEncounterPatternReference accepted;

		if (!Require(
				!text.empty() && writeFixture(text) && accepted.Load(fixture.File, status) &&
					accepted.Get_Patterns().size() == committedCount &&
					nullptr != accepted.Find_Pattern("VALTAN_GHOST_FINALE"),
				"whole-Encounter optional finale interval admission failed"))
		{
			return false;
		}

		++intervalAdmissionCount;
	}

	for (const char* key : {"auxiliarySpawnIntervalMs", "portalSpawnIntervalMs"})
	{
		for (const char* invalid : {"0", "-1", "600001", "1.5", "null", "true", "\"5000\""})
		{
			if (string_view(key) == "portalSpawnIntervalMs" && string_view(invalid) == "0")
			{
				continue;
			}

			const auto text = setFinaleInterval(legacyIntervals, key, invalid);
			const auto label = string("finale interval ") + key + "=" + invalid;

			if (!Require(!text.empty(), "invalid finale interval fixture was not staged") ||
				!rejectedWithoutCommit(text, label.c_str(), extensionError))
			{
				return false;
			}
		}
	}

	const auto unknownInterval = setFinaleInterval(legacyIntervals, "spawnIntervalMs", "5000");

	if (!rejectedWithoutCommit(unknownInterval, "unknown finale interval property", extensionError))
	{
		return false;
	}

	const auto legacySixPool = replaceField(
		legacyIntervals,
		{"VALTAN_GHOST_FINALE",
		 "finale",
		 "ghostPatternIds",
		 "[\"VALTAN_WHIRLWIND\",\"VALTAN_FOUR_SLASH\",\"VALTAN_SEQUENCE_FOUR\",\"VALTAN_CROSS\",\"VALTAN_CHARGE\",\"VALTAN_CHARGE_2\"]"});
	CEncounterPatternReference legacySixReference;

	if (!Require(
			!legacySixPool.empty() && writeFixture(legacySixPool) && legacySixReference.Load(fixture.File, status),
			"legacy six-child canonical finale was rejected"))
	{
		return false;
	}

	// The current death stage transfers to ghost respawn. Keep the older
	// terminal suppression admission checks on an explicit compatibility fixture.
	auto legacyGhostDeath = replaceField(original, {"VALTAN_GHOST_DEATH_AUDITION", "STEP_01", "branches", nullptr});
	const auto legacySuppression =
		string("23000,\"actions\":[") +
		actionText("SUPPRESS_INTER_STEP_PURSUIT", "EXIT", "boss.sequence.inter-step-pursuit", 0u, 0u) + "]";

	legacyGhostDeath = replaceField(
		std::move(legacyGhostDeath),
		{"VALTAN_GHOST_DEATH_AUDITION", "STEP_01", "durationMs", legacySuppression.c_str()});
	CEncounterPatternReference legacyGhostDeathReference;

	if (!Require(
			!legacyGhostDeath.empty() && writeFixture(legacyGhostDeath) &&
				legacyGhostDeathReference.Load(fixture.File, status),
			(string("legacy terminal suppression fixture was rejected: ") + status).c_str()))
	{
		return false;
	}

	const FieldMutation malformedFields[] = {
		{"VALTAN_GHOST_FINALE", "finale", "kind", "\"UNKNOWN_FINALE\"", extensionError},
		{"VALTAN_GHOST_FINALE", "finale", "ghostArchetypeId", "\"BOSS_VALTAN\"", extensionError},
		{"VALTAN_GHOST_FINALE", "finale", "maximumActiveGhosts", "0", extensionError},
		{"VALTAN_GHOST_FINALE", "finale", "maximumActiveGhosts", "65", extensionError},
		{"VALTAN_GHOST_FINALE", "finale", "maximumActiveGhosts", "true", extensionError},
		{"VALTAN_GHOST_FINALE", "finale", "maximumActiveGhosts", "1,\"unsupported\":1", extensionError},
		{"VALTAN_GHOST_FINALE", "finale", "spawnHalfExtentsM", "[0,10]", extensionError},
		{"VALTAN_GHOST_FINALE", "finale", "spawnHalfExtentsM", "[10,101]", extensionError},
		{"VALTAN_GHOST_FINALE", "finale", "spawnHalfExtentsM", "[10]", extensionError},
		{"VALTAN_GHOST_FINALE",
		 "finale",
		 "ghostPatternIds",
		 "[\"VALTAN_WHIRLWIND\",\"VALTAN_FOUR_SLASH\",\"VALTAN_SEQUENCE_FOUR\",\"VALTAN_CROSS\",\"VALTAN_CHARGE\"]",
		 extensionError},
		{"VALTAN_GHOST_FINALE",
		 "finale",
		 "ghostPatternIds",
		 "[\"VALTAN_FOUR_SLASH\",\"VALTAN_WHIRLWIND\",\"VALTAN_SEQUENCE_FOUR\",\"VALTAN_CROSS\"]",
		 extensionError},
		{"VALTAN_GHOST_FINALE",
		 "finale",
		 "ghostPatternIds",
		 "[\"VALTAN_FOUR_SLASH\",\"VALTAN_WHIRLWIND\"]",
		 extensionError},
		{"VALTAN_GHOST_FINALE", "finale", "ghostPatternIds", "[]", extensionError},
		{"VALTAN_GHOST_FINALE",
		 "finale",
		 "ghostPatternIds",
		 "[\"VALTAN_WHIRLWIND\",\"VALTAN_WHIRLWIND\",\"VALTAN_SEQUENCE_FOUR\"]",
		 extensionError},
		{"VALTAN_GHOST_FINALE",
		 "finale",
		 "ghostPatternIds",
		 "[\"VALTAN_WHIRLWIND\",\"VALTAN_FOUR_SLASH\",\"VALTAN_GHOST_FINALE\"]",
		 extensionError},
		{"VALTAN_GHOST_FINALE", "", "invulnerableWhileRunning", "true", extensionError},
		{"VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK",
		 "serverMotion",
		 "moveToAnchorBeforeTakeoff",
		 "\"true\"",
		 extensionError},
		{"VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK", "serverMotion", "takeoffStartMs", "0", extensionError},
		{"VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK", "serverMotion", "travelStageId", "\"MISSING\"", extensionError},
		{"VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK", "serverMotion", "landingPosition", "[0,0,100001]", extensionError},
		{"VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK", "serverMotion", "apexHeight", "0", extensionError},
		{"VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK",
		 "serverMotion",
		 "moveToAnchorBeforeTakeoff",
		 "true,\"unsupported\":1",
		 extensionError},
		{"VALTAN_GHOST_FINALE", "STEP_02", "cornerIndex", "4", stageMotionError},
		{"VALTAN_GHOST_FINALE", "STEP_02", "cornerIndex", "-1", stageMotionError},
		{"VALTAN_GHOST_FINALE", "STEP_02", "cornerIndex", "true", stageMotionError},
		{"VALTAN_GHOST_FINALE", "STEP_02", "cornerIndex", "1.5", stageMotionError},
		{"VALTAN_GHOST_FINALE", "STEP_02", "halfExtentsM", "[0,22]", stageMotionError},
		{"VALTAN_GHOST_FINALE", "STEP_02", "halfExtentsM", "[22,101]", stageMotionError},
		{"VALTAN_GHOST_FINALE", "STEP_02", "halfExtentsM", "[22]", stageMotionError},
		{"VALTAN_WARP", "STEP_02", "kind", "\"UNKNOWN_MOTION\"", stageMotionError},
		{"VALTAN_WARP", "STEP_02", "kind", "\"PORTAL_TARGET_RUSH\",\"cornerIndex\":0", stageMotionError},
		{"VALTAN_WARP", "STEP_02", "kind", "\"PORTAL_TARGET_RUSH\",\"halfExtentsM\":[22,22]", stageMotionError},
		{"VALTAN_WARP", "STEP_02", "retargetDelayMs", "2301", stageMotionError},
		{"VALTAN_WARP", "STEP_02", "retargetDelayMs", "true", stageMotionError},
		{"VALTAN_WARP", "STEP_02", "speedMps", "0", stageMotionError},
		{"VALTAN_WARP", "STEP_02", "speedMps", "1001", stageMotionError},
		{"VALTAN_WARP", "STEP_02", "distanceM", "0", stageMotionError},
		{"VALTAN_WARP", "STEP_02", "distanceM", "1001", stageMotionError},
		{"VALTAN_CATCH_BREATH", "RELEASE_GRABBED_PLAYERS", "releaseMode", "\"UNKNOWN_EJECTION\"", stageActionsError},
		{"VALTAN_CATCH_BREATH", "RELEASE_GRABBED_PLAYERS", "speedMps", "0", stageActionsError},
		{"VALTAN_CATCH_BREATH", "RELEASE_GRABBED_PLAYERS", "durationMs", "0", stageActionsError},
		{"VALTAN_FIST_IN_OUT", "SPAWN_COMBAT_OBJECT", "value", "2", stageActionsError},
		{"VALTAN_HIGH_JUMP", "AIRBORNE", "spawnCount", "9", stageActionsError},
		{"VALTAN_HIGH_JUMP", "AIRBORNE", "firstSpawnOffsetMs", "8000", stageActionsError},
		{"VALTAN_HIGH_JUMP", "AIRBORNE", "firstSpawnOffsetMs", "true", stageActionsError},
		{"VALTAN_STAGGER_SLOT", "CHANNEL", "verticalOffsetM", "0"},
		{"VALTAN_STAGGER_SLOT", "CHANNEL", "verticalOffsetM", "100.1"},
		{"VALTAN_STAGGER_SLOT", "CHANNEL", "verticalOffsetM", "true"},
		{"VALTAN_STAGGER_SLOT", "CHANNEL", "verticalOffsetM", "0.5,\"motion\":{\"kind\":\"FORWARD\",\"distance\":1}"},
		{"VALTAN_GHOST_DEATH_AUDITION", "STEP_01", "downMs", "0,\"verticalOffsetM\":0.5"},
		{"VALTAN_GHOST_DEATH_AUDITION",
		 "STEP_01",
		 "actionId",
		 "\"valtan.sequence.dead.step-other\"",
		 stageActionsError},
		{"VALTAN_GHOST_DEATH_AUDITION", "STEP_01", "trigger", "\"ENTER\"", stageActionsError},
		{"VALTAN_GHOST_DEATH_AUDITION",
		 "SUPPRESS_INTER_STEP_PURSUIT",
		 "targetId",
		 "\"boss.target.pattern\"",
		 stageActionsError},
		{"VALTAN_GHOST_DEATH_AUDITION", "SUPPRESS_INTER_STEP_PURSUIT", "value", "1", stageActionsError},
		{"VALTAN_GHOST_DEATH_AUDITION", "SUPPRESS_INTER_STEP_PURSUIT", "durationMs", "1", stageActionsError},
		{"VALTAN_GHOST_PORTAL_ONCE", "ACTIVE", "angleStepDegrees", "100.0", stageActionsError},
		{"VALTAN_BIND_SLOT", "STEP_01", "value", "10000", stageActionsError},
		{"VALTAN_SILENCE_SLOT", "STEP_01", "trigger", "\"EXIT\"", stageActionsError},
		{"VALTAN_SILENCE_SLOT", "STEP_01", "value", "0", stageActionsError},
		{"VALTAN_SILENCE_SLOT", "SET_PLAYER_SILENCE", "durationMs", "99", stageActionsError},
		{"VALTAN_TRASH_CATCH_IF", "STEP_07", "outcome", "\"NAVIGATION_BLOCKED\"", stageBranchesError},
		{"VALTAN_TRASH", "GROGGY", "nextActionId", "\"valtan.sequence.center-trash-rush-if.step-07\"", extensionError},
		{"VALTAN_TRASH_CATCH_IF", "GROGGY", "nextActionId", "\"valtan.sequence.rush-if.step-07\"", extensionError},
		{"VALTAN_TRASH_CATCH_SUCCESS",
		 "EXECUTE_TAIL",
		 "nextActionId",
		 "\"valtan.sequence.rush-success.catch-pre-impact\"",
		 extensionError},
		{"VALTAN_TRASH_CATCH_FAIL",
		 "RUSH_MISS",
		 "nextActionId",
		 "\"valtan.sequence.rush-fail.rush-miss\"",
		 stageBranchesError},
		{"VALTAN_GHOST_FINALE",
		 "STEP_10",
		 "durationMs",
		 "1667,\"branches\":[{\"outcome\":\"TIMEOUT\",\"nextActionId\":\"valtan.sequence.ghost-finale.step-01\"}]",
		 extensionError},
		{"VALTAN_WHIRLWIND",
		 "RECOVERY",
		 "durationMs",
		 "1467,\"branches\":[{\"outcome\":\"TIMEOUT\",\"nextActionId\":\"valtan.attack.whirlwind.windup\"}]",
		 extensionError}};

	for (const auto& mutation : malformedFields)
	{
		const bool legacySuppressionMutation = string(mutation.pattern) == "VALTAN_GHOST_DEATH_AUDITION";
		const auto text = replaceField(legacySuppressionMutation ? legacyGhostDeath : original, mutation);
		const string label = string(mutation.pattern) + "/" + mutation.field;

		if (!Require(!text.empty(), ("encounter mutation field not found: " + label).c_str()) ||
			!rejectedWithoutCommit(text, label.c_str(), mutation.errorPrefix))
		{
			return false;
		}
	}

	// TIMEOUT null ends the entry stage. Cycles in the now-unreachable
	// tail of a current finale child still cannot be admitted.
	auto unreachableCycle = original;

	for (const auto& mutation : array<FieldMutation, 3>{
			 FieldMutation{
				 "VALTAN_WHIRLWIND",
				 "WINDUP",
				 "durationMs",
				 "1333,\"branches\":[{\"outcome\":\"TIMEOUT\",\"nextActionId\":null}]"},
			 FieldMutation{
				 "VALTAN_WHIRLWIND",
				 "SPIN",
				 "durationMs",
				 "1200,\"branches\":[{\"outcome\":\"TIMEOUT\",\"nextActionId\":\"valtan.attack.whirlwind.recovery\"}]"},
			 FieldMutation{
				 "VALTAN_WHIRLWIND",
				 "RECOVERY",
				 "durationMs",
				 "1467,\"branches\":[{\"outcome\":\"TIMEOUT\",\"nextActionId\":\"valtan.attack.whirlwind.active\"}]"}})
	{
		unreachableCycle = replaceField(std::move(unreachableCycle), mutation);

		if (!Require(!unreachableCycle.empty(), "unreachable-cycle fixture was not staged"))
		{
			return false;
		}
	}

	if (!rejectedWithoutCommit(unreachableCycle, "unreachable ghost tail cycle", extensionError))
	{
		return false;
	}

	const auto returnAt = original.find("\"RETURN_TO_ARENA_CENTER\"");
	const auto returnBegin = original.rfind('{', returnAt);
	const auto returnEnd = original.find('}', returnAt);

	if (!Require(
			returnAt != string::npos && returnBegin != string::npos && returnEnd != string::npos,
			"portal recovery has no typed arena-center action"))
	{
		return false;
	}

	for (const auto& action : array<string, 4>{
			 actionText("RETURN_TO_ARENA_CENTER", "EXIT", "boss.arena.center", 0u, 0u),
			 actionText("RETURN_TO_ARENA_CENTER", "ENTER", "boss.target.pattern", 1u, 0u),
			 actionText("RETURN_TO_ARENA_CENTER", "ENTER", "boss.arena.center", 2u, 0u),
			 actionText("RETURN_TO_ARENA_CENTER", "ENTER", "boss.arena.center", 1u, 1u)})
	{
		auto text = original;
		text.replace(returnBegin, returnEnd - returnBegin + 1u, action);

		if (!rejectedWithoutCommit(text, "invalid arena-center recovery action", stageActionsError))
		{
			return false;
		}
	}

	cout << "EncounterPatternReference: " << intervalAdmissionCount
		 << " optional interval admissions; latest Trash/portal/finale and " << rejectionCount
		 << " rejection/rollback cases PASS\n";

	return true;
}
NS_END
using namespace ValtanEncounterReferenceTestsDetail;

// 호출 위치 · Main.cpp의 main. 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_ValtanEncounterReferenceContractTests()
{
	if (!VerifyEncounterTrashActionAdmission(filesystem::current_path()))
	{
		return 1;
	}

	cout << "Valtan encounter reference contracts: PASS\n";

	return 0;
}
