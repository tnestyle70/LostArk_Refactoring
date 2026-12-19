#include "Loading_BossValtanAnimationBinding.h"
#include "../../Build/Tool_Defines.h"
#include "ClientReplication.h"

NS_BEGIN(ValtanPatternAnimationBindingDocumentTestsDetail)
using namespace Client;

// 호출 위치 · VerifyAuthoritativeFreshnessGate, VerifyBodyVisibilityV4Parser. 호출자에게 돌려주는 결과는 condition이다.
static bool_t Require(const bool_t condition, const string& message)
{
	if (!condition)
	{
		cerr << "ValtanPatternAnimationBindingDocumentContracts: " << message << '\n';
	}

	return condition;
}

// 호출 위치 · VerifyContract. 검사 조건 중 !gate.Can_Play(revisionOne, status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool_t VerifyAuthoritativeFreshnessGate()
{
	CPrimaryValtanPresentationFreshnessGate gate;
	LostArk::Shared::GameplayDataRevision revisionOne{};
	revisionOne.Bytes[0] = 1u;
	LostArk::Shared::GameplayDataRevision revisionTwo{};
	revisionTwo.Bytes[0] = 2u;
	string status;

	// 판단 1. 게시 표현이 아직 승인되지 않은 리비전의 Complete Play를 거절해야 한다. 승인 전과 뒤를 같은 리비전으로 비교해 실제 게이트가 작동하는지 본다.
	if (!Require(
			!gate.Can_Play(revisionOne, status),
			"unadmitted authoritative presentation gate allowed Complete Play"))
	{
		return false;
	}

	gate.Admit(revisionOne, "authoritative primary spawn reloaded");

	if (!Require(
			gate.Can_Play(revisionOne, status),
			"exact authoritative presentation revision rejected Complete Play"))
	{
		return false;
	}

	gate.Reject("authoritative cache reload failed");

	if (!Require(
			!gate.Can_Play(revisionOne, status) && status.find("authoritative cache reload failed") != string::npos,
			"stale authoritative presentation gate did not retain its diagnostic"))
	{
		return false;
	}

	/* A despawn/no-consumer edge does not touch the gate. The original
		   rejection therefore remains latched until an explicit world reset or
		   successful primary-consumer reload/spawn. */
	if (!Require(
			!gate.Can_Play(revisionOne, status),
			"despawn/no-consumer lifecycle cleared a rejected freshness gate"))
	{
		return false;
	}

	gate.Admit(revisionOne, "authoritative primary spawn reloaded");

	if (!Require(
			!gate.Can_Play(revisionTwo, status),
			"a stale presentation receipt admitted a different Server revision"))
	{
		return false;
	}

	if (!Require(gate.Can_Play(revisionOne, status), "revision mismatch rejection corrupted the admitted receipt"))
	{
		return false;
	}

	gate.Admit(revisionTwo, "authoritative primary reload advanced revision");

	return Require(gate.Can_Play(revisionTwo, status), "successful exact-revision reload did not reopen Complete Play");
}

// 호출 위치 · VerifyContract.
static string ReadText(const filesystem::path& path)
{
	ifstream input(path, ios::binary);

	return {istreambuf_iterator<char>(input), istreambuf_iterator<char>()};
}

// 호출 위치 · VerifyContract. 이 단계에서 outClips의 기존 원소를 비운다.
static bool_t Read_ValtanClipMap(const filesystem::path& path, vector<string>& outClips)
{
	ifstream input(path, ios::binary);
	string magic;
	string asset;
	uint32_t version = 0u;
	size_t count = 0u;

	if (!input || !(input >> magic >> version >> quoted(asset) >> count) || magic != "LOSTARK_CLIP_MAP" ||
		1u != version || asset != "Valtan" || 0u == count || count > 4096u)
	{
		return false;
	}

	unordered_set<string> unique;
	outClips.clear();
	outClips.reserve(count);

	// 판단 1. 클립 맵 헤더에 선언한 개수만큼 실제 클립 이름을 읽는다. 이름이 빠지거나 잘렸으면 모델이 해당 애니메이션을 가진 것으로 간주하지 않는다.
	for (size_t index = 0u; index < count; ++index)
	{
		string clip;

		if (!(input >> quoted(clip)) || clip.empty() || !unique.insert(clip).second)
		{
			return false;
		}

		string remainder;
		std::getline(input, remainder);
		outClips.push_back(std::move(clip));
	}

	return outClips.size() == count;
}

// 호출 위치 · VerifyContract. 이 단계에서 unique에 원소를 삽입한다.
static void Add_BoundModelClips(const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& document, vector<string>& inOutClips)
{
	unordered_set<string> unique(inOutClips.begin(), inOutClips.end());

	for (const BOSS_PATTERN_ANIMATION_BINDING& binding : document.Bindings)
	{
		// 판단 1. 바인딩 여러 개가 같은 모델 클립을 재사용할 수 있다. 이름을 한 번만 목록에 넣어 실제 사용 가능한 클립 집합을 만든다.
		for (const BOSS_PATTERN_ANIMATION_CLIP& clip : binding.Clips)
		{
			if (unique.insert(clip.strClipName).second)
			{
				inOutClips.push_back(clip.strClipName);
			}
		}
	}
}

// 호출 위치 · VerifyContract. 검사 조건 중 CValtanPatternAnimationBindingDocument::Validate( document, "BOSS_VALTAN", clips, status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool_t VerifyBodyVisibilityV4Parser()
{
	const string valid = R"json({
  "schema": "lostark.valtan-pattern-bindings",
  "formatVersion": 4,
  "bossArchetypeId": "BOSS_VALTAN",
  "bindings": [
    {
      "actionId": "valtan.test.warp-leg",
      "bodyVisibility": { "hiddenFromMs": 0, "hiddenToMs": 300 },
      "clips": [
        {
          "clipOccurrenceId": "valtan.test.warp-leg.clip-01",
          "clip": "mesh_att_battle_18_02",
          "mappingBasis": "PROJECT_AUTHORED",
          "sourceStartMs": 0,
          "playMs": 0,
          "playRate": 1.0,
          "loop": true
        }
      ]
    }
  ]
})json";
	string status;
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT document;

	if (!Require(
			CValtanPatternAnimationBindingDocument::Parse_Text(valid, document, status) &&
				1u == document.Bindings.size() && document.Bindings[0].bHasBodyHiddenWindow &&
				0u == document.Bindings[0].iBodyHiddenFromMs && 300u == document.Bindings[0].iBodyHiddenToMs,
			"Product v4 body visibility window did not parse: " + status))
	{
		return false;
	}

	const vector<string> clips{"mesh_att_battle_18_02"};

	// 판단 1. 문법을 통과한 가시성 문서도 보스와 모델 클립 구성에 연결돼야 유효하다. 파서 성공과 제품 바인딩 검증을 따로 요구한다.
	if (!Require(
			CValtanPatternAnimationBindingDocument::Validate(document, "BOSS_VALTAN", clips, status),
			"Product v4 body visibility window did not validate: " + status))
	{
		return false;
	}

	string legacyWithWindow = valid;
	const string versionFour = "\"formatVersion\": 4";
	const size_t versionOffset = legacyWithWindow.find(versionFour);
	legacyWithWindow.replace(versionOffset, versionFour.size(), "\"formatVersion\": 3");
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT rejected;

	if (!Require(
			!CValtanPatternAnimationBindingDocument::Parse_Text(legacyWithWindow, rejected, status),
			"Product v3 admitted a v4-only body visibility field"))
	{
		return false;
	}

	string inverted = valid;
	const string validWindow = "\"hiddenFromMs\": 0, \"hiddenToMs\": 300";
	const size_t windowOffset = inverted.find(validWindow);
	inverted.replace(windowOffset, validWindow.size(), "\"hiddenFromMs\": 300, \"hiddenToMs\": 0");

	return Require(
		!CValtanPatternAnimationBindingDocument::Parse_Text(inverted, rejected, status),
		"Product v4 admitted an inverted body visibility window");
}

// 호출 위치 · Run_ValtanPatternAnimationBindingDocumentContractTests. 검사 조건 중 expectedWarpVisibilityToMs.size() == warpVisibilityCount가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool_t VerifyContract()
{
	// 판단 1. 실제 표현 리비전의 승인 게이트가 먼저 통과해야 후속 바인딩 검증을 신뢰할 수 있다. 실패하면 뒤의 연출 표본으로 결과를 덮지 않는다.
	if (!VerifyAuthoritativeFreshnessGate())
	{
		return false;
	}

	if (!VerifyBodyVisibilityV4Parser())
	{
		return false;
	}

	const filesystem::path repository = filesystem::current_path();
	const filesystem::path source = repository / "Data/Animation/Authored/Valtan/Valtan.patternbindings.json";
	const filesystem::path clipMap = repository / "Data/Animation/Reference/Valtan/Valtan.clipmap";
	const string sourceText = ReadText(source);
	string status;
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT sourceDocument;

	if (!Require(
			!sourceText.empty() &&
				CValtanPatternAnimationBindingDocument::Parse_Text(sourceText, sourceDocument, status),
			"real Valtan binding source did not parse: " + status))
	{
		return false;
	}

	vector<string> availableClips;

	if (!Require(Read_ValtanClipMap(clipMap, availableClips), "real Valtan clip-map contract did not parse"))
	{
		return false;
	}

	/* The Product model also carries death/respawn clips that are not part
		   of the read-only skill reference map. Preserve the real admitted
		   binding union while the runtime continues to supply this same vector
		   from CModel::Get_AnimationName. */
	Add_BoundModelClips(sourceDocument, availableClips);
	unordered_map<string, f32_t> clipSourceDurations;
	clipSourceDurations.reserve(availableClips.size());

	for (const string& clip : availableClips)
	{
		clipSourceDurations.emplace(clip, 120.f);
	}

	if (!Require(
			CValtanPatternAnimationBindingDocument::Validate(sourceDocument, "BOSS_VALTAN", availableClips, status),
			"real Valtan binding/available-clip join failed: " + status))
	{
		return false;
	}

	const unordered_map<string, uint32_t> expectedWarpVisibilityToMs{
		{"valtan.sequence.warp.step-02", 300u},
		{"valtan.sequence.warp.step-03", 600u},
		{"valtan.sequence.warp.step-04", 600u},
		{"valtan.sequence.warp.step-05", 600u},
		{"valtan.sequence.warp.step-06", 600u},
		{"valtan.sequence.warp.step-07", 600u},
		{"valtan.sequence.warp.step-08", 600u},
		{"valtan.sequence.warp.step-09", 600u},
		{"valtan.sequence.warp.step-10", 300u},
	};
	size_t warpVisibilityCount = 0u;

	for (const BOSS_PATTERN_ANIMATION_BINDING& binding : sourceDocument.Bindings)
	{
		if (binding.strActionId.rfind("valtan.sequence.warp.step-", 0u) != 0u || !binding.bHasBodyHiddenWindow)
		{
			continue;
		}

		const auto expected = expectedWarpVisibilityToMs.find(binding.strActionId);

		if (!Require(
				expectedWarpVisibilityToMs.end() != expected && 0u == binding.iBodyHiddenFromMs &&
					expected->second == binding.iBodyHiddenToMs,
				"real Warp leg has a drifted body visibility window"))
		{
			return false;
		}

		++warpVisibilityCount;
	}

	if (!Require(
			expectedWarpVisibilityToMs.size() == warpVisibilityCount,
			"real Warp Product does not expose the nine authored hidden body windows"))
	{
		return false;
	}

	string rejectedCommittedBytes;

	if (!Require(
			!CValtanPatternAnimationBindingDocument::Save_Atomic(
				sourceDocument,
				"Valtan",
				"BOSS_VALTAN",
				availableClips,
				clipSourceDurations,
				sourceText,
				rejectedCommittedBytes,
				status) &&
				rejectedCommittedBytes.empty() && ReadText(source) == sourceText &&
				status.find("read-only generated Product") != string::npos,
			"generated Valtan pattern binding Product exposed a direct Save path"))
	{
		return false;
	}

	/* Projection and owner mutation are covered by the Valtan pipeline tests;
		   this native boundary proves a Product consumer cannot write the generated
		   binding document even when it supplies the exact current bytes. */
	return true;
}
NS_END
using namespace ValtanPatternAnimationBindingDocumentTestsDetail;

// 호출 위치 · Main.cpp의 main. 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_ValtanPatternAnimationBindingDocumentContractTests()
{
	if (!VerifyContract())
	{
		return 1;
	}

	cout << "Valtan pattern animation binding document contracts: PASS\n";

	return 0;
}
