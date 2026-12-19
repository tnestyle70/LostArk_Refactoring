#include "Effect_DirectAuthoredSourceIndex.h"
#include "../../Build/Tool_Defines.h"
#include "ProjectDataRoot.h"
#include "ValtanPatternEffectCueAuthoring.h"
#include "ValtanPatternTree.h"

NS_BEGIN(ValtanPatternEffectCueAuthoringTestsDetail)
using namespace Client;

// 대표 호출 위치 · Select_Stage
// 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(const bool_t bCondition, const char* const pMessage)
{
	if (!bCondition)
	{
		throw runtime_error(pMessage);
	}
}

// ValtanPatternEffectCueAuthoringContractTests.cpp의 CaptureCue에서 Numbers·Strings 필드에 값을 기록한다.
// 검사 코드의 CaptureCue, CaptureCueGraph에서 같은 값으로 묶이는 strLocation, Strings, Numbers를 이 형식으로 전달한다.
struct CUE_SNAPSHOT final
{
	// Before와 CaptureCueGraph(Tree)를 비교할 때 cue 그래프의 모든 저장 필드를 검사한다.
	bool operator==(const CUE_SNAPSHOT&) const = default;
	string strLocation;
	array<string, 13u> Strings;
	array<uint32_t, 15u> Numbers{};
};

// 호출 위치 · CaptureCueGraph
// 호출자에게 돌려주는 결과는 Result이다.
static CUE_SNAPSHOT CaptureCue(const string& strLocation, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue)
{
	CUE_SNAPSHOT Result;
	Result.strLocation = strLocation;
	Result.Strings = {
		Cue.strBindingId,
		Cue.strOccurrenceId,
		Cue.strPatternId,
		Cue.strStageId,
		Cue.strActionId,
		Cue.strClipOccurrenceId,
		Cue.strEffectAssetId,
		Cue.strV1EffectAssetId,
		Cue.strAnchorSlotId,
		Cue.strFollowPolicy,
		Cue.strStopPolicy,
		Cue.strRepeatPolicy,
		Cue.strScalePolicy,
	};
	Result.Numbers = {
		static_cast<uint32_t>(Cue.eFollowPolicy),
		static_cast<uint32_t>(Cue.eStopPolicy),
		static_cast<uint32_t>(Cue.eScalePolicy),
		Cue.bHasExplicitScalePolicy ? 1u : 0u,
		Cue.bUsesStageClock ? 1u : 0u,
		Cue.iStageOffsetMs,
		Cue.iSourceStartMs,
		Cue.iSourceEndMs,
		Cue.iStageDurationMs,
		Cue.bHasSourceEnd ? 1u : 0u,
		std::bit_cast<uint32_t>(Cue.vWorldScale.x),
		std::bit_cast<uint32_t>(Cue.vWorldScale.y),
		std::bit_cast<uint32_t>(Cue.vWorldScale.z),
		std::bit_cast<uint32_t>(Cue.LocalTransform.vPosition.x),
		std::bit_cast<uint32_t>(Cue.LocalTransform.vPosition.y),
	};

	/* Fold the remaining transform values into the location without losing
		   their exact bit identity. This keeps the snapshot compact while still
		   detecting any mutation outside the requested cue. */
	for (const float Value :
		 {Cue.LocalTransform.vPosition.z,
		  Cue.LocalTransform.vRotationDegrees.x,
		  Cue.LocalTransform.vRotationDegrees.y,
		  Cue.LocalTransform.vRotationDegrees.z,
		  Cue.LocalTransform.vScale.x,
		  Cue.LocalTransform.vScale.y,
		  Cue.LocalTransform.vScale.z})
	{
		Result.strLocation += ":" + to_string(std::bit_cast<uint32_t>(Value));
	}

	return Result;
}

// 대표 호출 위치 · MakeUniqueCueIdentity
// 이 단계에서 Result의 끝에 원소를 추가한다.
static vector<CUE_SNAPSHOT> CaptureCueGraph(const VALTAN_PATTERN_TREE_VIEW& Tree)
{
	vector<CUE_SNAPSHOT> Result;

	// 판단 1. 기믹과 일반 회전 패턴은 둘 다 연출 큐를 소유한다. 두 그룹의 단계별 occurrence를 모아 편집 전후 그래프를 비교한다.
	for (const auto* const pGroup : {&Tree.Gimmicks, &Tree.Rotation})
	{
		for (const VALTAN_PATTERN_VIEW& Pattern : *pGroup)
		{
			for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
			{
				const string Prefix = Pattern.strPatternId + "/" + Stage.strStageId;

				for (size_t iCue = 0u; iCue < Stage.ProductCues.size(); ++iCue)
				{
					Result.push_back(CaptureCue(Prefix + "/flat/" + to_string(iCue), Stage.ProductCues[iCue]));
				}

				for (size_t iClip = 0u; iClip < Stage.ClipOccurrences.size(); ++iClip)
				{
					const VALTAN_CLIP_OCCURRENCE_VIEW& Clip = Stage.ClipOccurrences[iClip];

					for (size_t iCue = 0u; iCue < Clip.ProductCues.size(); ++iCue)
					{
						Result.push_back(CaptureCue(
							Prefix + "/nested/" + Clip.strClipOccurrenceId + "/" + to_string(iCue),
							Clip.ProductCues[iCue]));
					}
				}

				if (Stage.ProductCue.has_value())
				{
					Result.push_back(CaptureCue(Prefix + "/primary", *Stage.ProductCue));
				}
			}
		}
	}

	return Result;
}

// 호출 위치 · VerifyEffectCueAuthoringContract (반환값을 ScannedFiles에 저장)
// 검사 조건 중 !Error가 참인지 확인해 이 경로의 회귀를 검출한다.
static vector<EFFECT_DIRECT_AUTHORED_SCANNED_FILE> ScanAuthoredEffects(const filesystem::path& AuthoredRoot)
{
	constexpr string_view Suffix = ".effect.json";
	vector<EFFECT_DIRECT_AUTHORED_SCANNED_FILE> Result;
	error_code Error;

	for (filesystem::recursive_directory_iterator
			 Iterator(AuthoredRoot, filesystem::directory_options::skip_permission_denied, Error),
		 End;
		 !Error && Iterator != End;
		 Iterator.increment(Error))
	{
		// 판단 1. 저작 폴더에는 디렉터리와 에셋 이외의 항목도 있다. 실제 파일만 확인해 저작 이펙트 ID 목록을 만든다.
		if (!Iterator->is_regular_file(Error) || Error)
		{
			continue;
		}

		const string Name = Iterator->path().filename().string();

		if (!Name.ends_with(Suffix))
		{
			continue;
		}

		EFFECT_DIRECT_AUTHORED_SCANNED_FILE File;
		File.strEffectAssetId = Name.substr(0u, Name.size() - Suffix.size());
		File.Path = Iterator->path();
		Result.push_back(std::move(File));
	}

	Require(!Error, "Effect authored source scan failed");
	Require(!Result.empty(), "Effect authored source scan was empty");

	return Result;
}

// 호출 위치 · VerifyEffectCueAuthoringContract
// 검사 조건 중 Input.good() || Input.eof()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyRegistryBoundTestSourceIndexContract(
	const filesystem::path& CatalogPath,
	const filesystem::path& TestCatalogPath,
	const filesystem::path& AuthoredRoot,
	const vector<EFFECT_DIRECT_AUTHORED_SCANNED_FILE>& ScannedFiles,
	const EFFECT_DIRECT_AUTHORED_SOURCE_INDEX& FreshIndex)
{
	constexpr string_view CANDIDATE_ID = "effect.dimensionmaster.skill.2050230.mirror-particle-canary.unified";
	constexpr string_view SOURCE_ID = "effect.dimensionmaster.skill.2050230.unified";
	constexpr string_view SOURCE_SHA256 = "afab680bd36b4efcc4baf654c4848a1f3571a29cbc338b0ed58fec940de60e09";
	const auto FindCandidate = [&](const EFFECT_DIRECT_AUTHORED_SOURCE_INDEX& Index)
	{
		return ranges::find(
			Index.Entries,
			CANDIDATE_ID,
			&Client::EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY::strEffectAssetId);
	};
	const auto FreshCandidate = FindCandidate(FreshIndex);

	Require(
		FreshCandidate != FreshIndex.Entries.end() && FreshCandidate->bRegistryBoundTestOnly &&
			FreshCandidate->bTestSourceFreshnessValid && FreshCandidate->strSourceEffectAssetId == SOURCE_ID &&
			FreshCandidate->strSourceDocumentRawSha256 == SOURCE_SHA256 && !FreshCandidate->SourceDocumentPath.empty(),
		"registry-bound test source-index metadata was not admitted fresh");
	string LiveStatus;

	Require(
		CEffectDirectAuthoredSourceIndex::Validate_RegistryBoundTestCatalogProvenanceFresh(
			CatalogPath,
			TestCatalogPath,
			AuthoredRoot,
			*FreshCandidate,
			LiveStatus),
		"fresh registry-bound test live provenance was rejected");

	ifstream Input(TestCatalogPath, ios::binary);
	ostringstream Buffer;
	Buffer << Input.rdbuf();
	Require(Input.good() || Input.eof(), "could not read EffectTestCatalog for stale-pin fixture");
	string StaleCatalog = Buffer.str();
	const size_t iPin = StaleCatalog.find(SOURCE_SHA256);

	Require(
		iPin != string::npos && StaleCatalog.find(SOURCE_SHA256, iPin + SOURCE_SHA256.size()) == string::npos,
		"test source pin fixture was absent or ambiguous");
	StaleCatalog.replace(iPin, SOURCE_SHA256.size(), 64u, '0');

	error_code TempError;
	const filesystem::path TempRoot = filesystem::temp_directory_path(TempError);

	Require(!TempError && !TempRoot.empty(), "temporary directory is unavailable for stale-pin fixture");

	const filesystem::path StaleCatalogPath =
		TempRoot /
		("lostark-effect-catalog-stale-pin-" + to_string(static_cast<uint32_t>(GetCurrentProcessId())) + ".json");

	// 이 하네스가 사용하는 SCOPED_TEMP_FILE의 테스트 동작을 묶는다. ~SCOPED_TEMP_FILE에서 접근할 수 있다.
	struct SCOPED_TEMP_FILE final
	{
		filesystem::path Path;
		// 테스트가 지정한 임시 파일을 종료 시 정리한다.
		~SCOPED_TEMP_FILE()
		{
			error_code RemoveError;
			filesystem::remove(Path, RemoveError);
		}
	} Cleanup{StaleCatalogPath};
	{
		ofstream Output(StaleCatalogPath, ios::binary | ios::trunc);
		Output.write(StaleCatalog.data(), static_cast<streamsize>(StaleCatalog.size()));
		Require(Output.good(), "could not write stale-pin EffectTestCatalog fixture");
	}
	LiveStatus.clear();
	Require(
		!CEffectDirectAuthoredSourceIndex::Validate_RegistryBoundTestCatalogProvenanceFresh(
			CatalogPath,
			StaleCatalogPath,
			AuthoredRoot,
			*FreshCandidate,
			LiveStatus) &&
			!LiveStatus.empty(),
		"live test provenance did not reject a catalog pin changed after open");

	EFFECT_DIRECT_AUTHORED_SOURCE_INDEX StaleIndex;
	string Status;

	Require(
		CEffectDirectAuthoredSourceIndex::
			Build(CatalogPath, StaleCatalogPath, AuthoredRoot, ScannedFiles, {}, {}, {}, StaleIndex, Status),
		"stale test pin incorrectly failed the whole Tool source index");

	const auto StaleCandidate = FindCandidate(StaleIndex);

	Require(
		StaleCandidate != StaleIndex.Entries.end() && StaleCandidate->bRegistryBoundTestOnly &&
			!StaleCandidate->bTestSourceFreshnessValid && StaleIndex.iUnavailableCount >= 1u,
		"stale test pin was not preserved as a freshness-locked Tool row");
	cout << "Registry-bound Effect Test: fresh, changed and stale source pins passed\n";
}

// 호출 위치 · VerifyEffectCueAuthoringContract.
// 기믹·반복 두 패턴 그룹에서 요청한 스테이지를 찾아 반환한다. 일치 항목이 없을 때는 조회 실패를 전달한다.
static const VALTAN_STAGE_VIEW* FindStage(
	const VALTAN_PATTERN_TREE_VIEW& Tree, const string& strPatternId, const string& strStageId)
{
	for (const auto* const pGroup : {&Tree.Gimmicks, &Tree.Rotation})
	{
		const auto Pattern = ranges::find(*pGroup, strPatternId, &Client::VALTAN_PATTERN_VIEW::strPatternId);

		if (pGroup->end() == Pattern)
		{
			continue;
		}

		const auto Stage = ranges::find(Pattern->Stages, strStageId, &Client::VALTAN_STAGE_VIEW::strStageId);

		return Pattern->Stages.end() == Stage ? nullptr : &*Stage;
	}

	return nullptr;
}

// 호출 위치 · VerifyEffectCueAuthoringContract (반환값을 pStage에 저장)
// 기믹·반복 두 패턴 그룹에서 요청한 스테이지를 찾아 반환한다. 일치 항목이 없을 때는 조회 실패를 전달한다.
static VALTAN_STAGE_VIEW* FindStage(
	VALTAN_PATTERN_TREE_VIEW& Tree, const string& strPatternId, const string& strStageId)
{
	for (auto* const pGroup : {&Tree.Gimmicks, &Tree.Rotation})
	{
		const auto Pattern = ranges::find(*pGroup, strPatternId, &Client::VALTAN_PATTERN_VIEW::strPatternId);

		if (pGroup->end() == Pattern)
		{
			continue;
		}

		const auto Stage = ranges::find(Pattern->Stages, strStageId, &Client::VALTAN_STAGE_VIEW::strStageId);

		return Pattern->Stages.end() == Stage ? nullptr : &*Stage;
	}

	return nullptr;
}

// ValtanPatternEffectCueAuthoringContractTests.cpp의 VerifyEffectCueAuthoringContract에서 iFirstSourceStartMs·iUpdateSourceStartMs 값을 읽는다.
// 검사 코드의 VerifyEffectCueAuthoringContract에서 같은 값으로 묶이는 strPatternId, strStageId, strActionId를 이 형식으로 전달한다.
struct STAGE_SELECTION final
{
	string strPatternId;
	string strStageId;
	string strActionId;
	string strFirstClipOccurrenceId;
	uint32_t iFirstSourceStartMs = 0u;
	string strUpdateClipOccurrenceId;
	uint32_t iUpdateSourceStartMs = 0u;
	bool_t bMovesClip = false;
};

// 호출 위치 · VerifyEffectCueAuthoringContract (반환값을 Selection에 저장)
// 검사 조건 중 nullptr != pFallbackPattern && nullptr != pFallbackStage가 참인지 확인해 이 경로의 회귀를 검출한다.
static STAGE_SELECTION Select_Stage(const VALTAN_PATTERN_TREE_VIEW& Tree)
{
	const VALTAN_PATTERN_VIEW* pFallbackPattern = nullptr;
	const VALTAN_STAGE_VIEW* pFallbackStage = nullptr;

	for (const auto* const pGroup : {&Tree.Gimmicks, &Tree.Rotation})
	{
		for (const VALTAN_PATTERN_VIEW& Pattern : *pGroup)
		{
			// 판단 1. 저작 정본이 관리하는 패턴만 편집 표본으로 고른다. 임시 또는 다른 도구가 관리하는 패턴에 성공한 편집을 정본 검증으로 세지 않는다.
			if (!Pattern.bAuthoringMasterManaged)
			{
				continue;
			}

			for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
			{
				if ("WAIT" == Stage.strSequenceRole || Stage.bSuppressAnimation || Stage.ClipOccurrences.empty() ||
					Stage.ProductCues.size() >= 128u)
				{
					continue;
				}

				if (nullptr == pFallbackStage)
				{
					pFallbackPattern = &Pattern;
					pFallbackStage = &Stage;
				}

				if (Stage.ClipOccurrences.size() >= 2u)
				{
					pFallbackPattern = &Pattern;
					pFallbackStage = &Stage;
					break;
				}
			}

			if (nullptr != pFallbackStage && pFallbackStage->ClipOccurrences.size() >= 2u)
			{
				break;
			}
		}

		if (nullptr != pFallbackStage && pFallbackStage->ClipOccurrences.size() >= 2u)
		{
			break;
		}
	}

	Require(
		nullptr != pFallbackPattern && nullptr != pFallbackStage,
		"canonical graph has no editable animation Stage for Effect cue oracle");

	const VALTAN_CLIP_OCCURRENCE_VIEW& First = pFallbackStage->ClipOccurrences.front();
	const VALTAN_CLIP_OCCURRENCE_VIEW& Update =
		pFallbackStage->ClipOccurrences.size() >= 2u ? pFallbackStage->ClipOccurrences[1u] : First;

	return {
		pFallbackPattern->strPatternId,
		pFallbackStage->strStageId,
		pFallbackStage->strActionId,
		First.strClipOccurrenceId,
		First.iSourceStartMs,
		Update.strClipOccurrenceId,
		Update.iSourceStartMs,
		First.strClipOccurrenceId != Update.strClipOccurrenceId,
	};
}

// 호출 위치 · VerifyEffectCueAuthoringContract
// 이 단계에서 CueIds에 원소를 삽입한다.
static pair<string, string> MakeUniqueCueIdentity(const VALTAN_PATTERN_TREE_VIEW& Tree)
{
	set<string, less<>> CueIds;
	set<string, less<>> OccurrenceIds;

	// 판단 1. 기존 큐 ID와 occurrence ID를 먼저 두 집합으로 모은다. 두 종류 중 어느 쪽에도 겹치지 않는 새 이름만 표본에 쓸 수 있다.
	for (const CUE_SNAPSHOT& Snapshot : CaptureCueGraph(Tree))
	{
		CueIds.insert(Snapshot.Strings[0u]);
		OccurrenceIds.insert(Snapshot.Strings[1u]);
	}

	for (uint32_t iOrdinal = 1u; iOrdinal <= 9999u; ++iOrdinal)
	{
		const string CueId = "cue.valtan.composition.native-oracle." + to_string(iOrdinal);
		const string OccurrenceId = CueId + ".occurrence.01";

		if (!CueIds.contains(CueId) && !OccurrenceIds.contains(OccurrenceId))
		{
			return {CueId, OccurrenceId};
		}
	}

	throw runtime_error("Effect cue oracle exhausted its stable identity namespace");
}

// 호출 위치 · Run_ValtanPatternEffectCueAuthoringContractTests
// 검사 조건 중 CValtanPatternEffectCueAuthoring::Validate_Mirrors( Tree.Rotation.front().Stages.front(), Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLandingEffectCueAuthoringContract()
{
	VALTAN_PATTERN_TREE_VIEW Baseline;
	VALTAN_PATTERN_VIEW Pattern;
	Pattern.strPatternId = "VALTAN_LANDING_TEST";
	Pattern.bAuthoringMasterManaged = true;
	Pattern.ServerMotion.emplace();
	Pattern.ServerMotion->strKind = "LEAP_TO_TARGET";
	VALTAN_STAGE_VIEW Stage;
	Stage.strStageId = "AIRBORNE";
	Stage.strActionId = "valtan.landing-test.airborne";
	Stage.iDurationMs = 8000u;
	Pattern.Stages.push_back(Stage);
	Baseline.Rotation.push_back(Pattern);
	VALTAN_PRODUCT_EFFECT_CUE_VIEW Cue;
	Cue.strBindingId = "cue.valtan.composition.landing-test";
	Cue.strOccurrenceId = Cue.strBindingId + ".occurrence.01";
	Cue.strPatternId = Pattern.strPatternId;
	Cue.strStageId = Stage.strStageId;
	Cue.strActionId = Stage.strActionId;
	Cue.strEffectAssetId = "effect.valtan.landing-test";
	Cue.strAnchorSlotId = "pattern.landing.snapshot";
	Cue.strFollowPolicy = "snapshot";
	Cue.eFollowPolicy = EFFECT_FOLLOW_POLICY::SNAPSHOT;
	Cue.strStopPolicy = "natural";
	Cue.eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
	Cue.strRepeatPolicy = "once";
	Cue.strScalePolicy = "OWNER_RELATIVE";
	Cue.eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
	Cue.bHasExplicitScalePolicy = true;
	Cue.bUsesStageClock = true;
	Cue.iStageOffsetMs = 6906u;
	Cue.iSourceStartMs = 6906u;
	Cue.iStageDurationMs = Stage.iDurationMs;
	VALTAN_EFFECT_CUE_AUTHORING_CONTEXT Context;
	Context.eAdmission = VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::ADMITTED;
	Context.QuerySourceMembership = [](const string&, bool_t& found, string&)
	{
		found = true;
		return true;
	};
	string Status;
	bool_t Changed = false;

	// 판단 1. 표적 도약과 앵커 도약을 각각 시험한다. 착지 이펙트가 두 이동 정책에서 모두 실제 착지 시점에 연결되는지 비교한다.
	for (const string Kind : {"LEAP_TO_TARGET", "LEAP_TO_ANCHOR"})
	{
		auto Tree = Baseline;
		Tree.Rotation.front().ServerMotion->strKind = Kind;
		Require(
			CValtanPatternEffectCueAuthoring::Add(
				Tree,
				Cue.strPatternId,
				Cue.strStageId,
				Cue.strActionId,
				Cue,
				Context,
				Changed,
				Status) &&
				Changed &&
				Tree.Rotation.front().Stages.front().ProductCues.front().strAnchorSlotId == "pattern.landing.snapshot",
			"landing anchor must admit both Server leap kinds");
		Require(
			CValtanPatternEffectCueAuthoring::Validate_Mirrors(Tree.Rotation.front().Stages.front(), Status),
			"landing anchor authoring broke cue mirrors");
	}

	for (uint32_t Case = 0u; Case < 4u; ++Case)
	{
		auto Tree = Baseline;
		auto Invalid = Cue;

		if (Case == 0u)
		{
			Invalid.strAnchorSlotId = "pattern.landing.unknown";
		}

		if (Case == 1u)
		{
			Invalid.strFollowPolicy = "follow";
			Invalid.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
		}

		if (Case == 2u)
		{
			Tree.Rotation.front().ServerMotion.reset();
		}

		if (Case == 3u)
		{
			Tree.Rotation.front().ServerMotion->strKind = "DASH";
		}

		const auto Before = CaptureCueGraph(Tree);
		Changed = true;
		Require(
			!CValtanPatternEffectCueAuthoring::Add(
				Tree,
				Cue.strPatternId,
				Cue.strStageId,
				Cue.strActionId,
				Invalid,
				Context,
				Changed,
				Status) &&
				!Changed && Before == CaptureCueGraph(Tree),
			"invalid landing anchor must preserve the previous authored graph");
	}

	cout << "Valtan landing anchor authoring: 6/6 passed\n";
}

// 전체 Effect Cue와 레지스트리 단독 검사가 같은 원본 색인을 만들고 SHA 검증을 실행한다.
static EFFECT_DIRECT_AUTHORED_SOURCE_INDEX Read_VerifiedEffectTestIndex()
{
	string Status;
	const filesystem::path CatalogPath =
		CProjectDataRoot::Resolve(filesystem::path(L"Effects") / L"EffectCatalog.json");
	const auto TestCatalogPath = CEffectDirectAuthoredSourceIndex::Resolve_TestCatalogPath();
	const filesystem::path AuthoredRoot = CProjectDataRoot::Resolve(filesystem::path(L"Effects") / L"Authored");
	EFFECT_DIRECT_AUTHORED_SOURCE_INDEX SourceIndex;
	const auto ScannedFiles = ScanAuthoredEffects(AuthoredRoot);

	if (!CEffectDirectAuthoredSourceIndex::
			Build(CatalogPath, TestCatalogPath, AuthoredRoot, ScannedFiles, {}, {}, {}, SourceIndex, Status))
	{
		throw runtime_error(Status);
	}

	VerifyRegistryBoundTestSourceIndexContract(CatalogPath, TestCatalogPath, AuthoredRoot, ScannedFiles, SourceIndex);

	return SourceIndex;
}

static bool Is_ValtanEffectAsset(const string& EffectAssetId)
{
	return 0u == EffectAssetId.rfind("effect.valtan.", 0u);
}

// 호출 위치 · Run_ValtanPatternEffectCueAuthoringContractTests
// 검사 조건 중 SourceEffectIds.end() != Effect가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyEffectCueAuthoringContract()
{
	VALTAN_PATTERN_TREE_VIEW Tree;
	string Status;

	if (!CValtanPatternTree::Load(Tree, Status))
	{
		throw runtime_error(Status);
	}

	const auto SourceIndex = Read_VerifiedEffectTestIndex();
	set<string, less<>> SourceEffectIds;

	// 판단 1. 원본 색인에서 실제 이펙트 ID 집합을 만든다. 새 큐가 존재하지 않는 이펙트 이름을 참조한 상태로 저장되는지 구별할 기준이다.
	for (const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Entry : SourceIndex.Entries)
	{
		SourceEffectIds.insert(Entry.strEffectAssetId);
	}

	const auto Effect = std::find_if(SourceEffectIds.begin(), SourceEffectIds.end(), Is_ValtanEffectAsset);

	Require(SourceEffectIds.end() != Effect, "physical Effect catalog has no admitted effect.valtan.* source row");

	const STAGE_SELECTION Selection = Select_Stage(Tree);
	const auto [CueId, OccurrenceId] = MakeUniqueCueIdentity(Tree);
	VALTAN_PRODUCT_EFFECT_CUE_VIEW Cue;
	Cue.strBindingId = CueId;
	Cue.strOccurrenceId = OccurrenceId;
	Cue.strPatternId = Selection.strPatternId;
	Cue.strStageId = Selection.strStageId;
	Cue.strActionId = Selection.strActionId;
	Cue.strClipOccurrenceId = Selection.strFirstClipOccurrenceId;
	Cue.strEffectAssetId = *Effect;
	Cue.strAnchorSlotId = "root";
	Cue.strFollowPolicy = "follow";
	Cue.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	Cue.strStopPolicy = "natural";
	Cue.eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
	Cue.strRepeatPolicy = "once";
	Cue.strScalePolicy = "OWNER_RELATIVE";
	Cue.eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
	Cue.vWorldScale = {1.f, 1.f, 1.f};
	Cue.bHasExplicitScalePolicy = true;
	Cue.LocalTransform.vScale = {1.f, 1.f, 1.f};
	Cue.iSourceStartMs = Selection.iFirstSourceStartMs;

	VALTAN_EFFECT_CUE_AUTHORING_CONTEXT Context;
	Context.QuerySourceMembership =
		[&SourceEffectIds](const string& EffectAssetId, bool_t& bOutContains, string& strOutStatus)
	{
		bOutContains = SourceEffectIds.contains(EffectAssetId);
		strOutStatus = bOutContains ? "Effect source index contains the requested ID."
									: "Effect source index does not contain the requested ID.";
		return true;
	};

	const vector<CUE_SNAPSHOT> OriginalGraph = CaptureCueGraph(Tree);
	bool_t bDirty = false;
	bool_t bChanged = false;

	Require(
		!CValtanPatternEffectCueAuthoring::Add(
			Tree,
			Selection.strPatternId,
			Selection.strStageId,
			Selection.strActionId,
			Cue,
			Context,
			bChanged,
			Status) &&
			!bChanged && !bDirty && OriginalGraph == CaptureCueGraph(Tree),
		"DISPLAY_ONLY admission mutated the Effect cue graph or dirty state");

	Context.eAdmission = VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::ADMITTED;
	Require(
		CValtanPatternEffectCueAuthoring::Add(
			Tree,
			Selection.strPatternId,
			Selection.strStageId,
			Selection.strActionId,
			Cue,
			Context,
			bChanged,
			Status) &&
			bChanged,
		"admitted Effect cue Add failed");
	bDirty = bDirty || bChanged;
	Require(bDirty, "successful Effect cue Add did not dirty its owner");

	const VALTAN_STAGE_VIEW* pStage = FindStage(Tree, Selection.strPatternId, Selection.strStageId);

	Require(
		nullptr != pStage && CValtanPatternEffectCueAuthoring::Validate_Mirrors(*pStage, Status),
		"Effect cue Add did not preserve flat/nested mirrors");

	bDirty = false;

	const vector<CUE_SNAPSHOT> AddedGraph = CaptureCueGraph(Tree);

	Require(
		!CValtanPatternEffectCueAuthoring::Add(
			Tree,
			Selection.strPatternId,
			Selection.strStageId,
			Selection.strActionId,
			Cue,
			Context,
			bChanged,
			Status) &&
			!bChanged && !bDirty && AddedGraph == CaptureCueGraph(Tree),
		"duplicate Effect cue Add changed graph or dirty state");

	VALTAN_PRODUCT_EFFECT_CUE_VIEW UpdatedCue = Cue;
	UpdatedCue.strClipOccurrenceId = Selection.strUpdateClipOccurrenceId;
	UpdatedCue.iSourceStartMs = Selection.iUpdateSourceStartMs;
	UpdatedCue.LocalTransform.vRotationDegrees.y = 37.5f;
	Require(
		!CValtanPatternEffectCueAuthoring::Update(
			Tree,
			Selection.strPatternId,
			Selection.strStageId,
			Selection.strActionId,
			CueId + ".missing",
			OccurrenceId,
			UpdatedCue,
			Context,
			bChanged,
			Status) &&
			!bChanged && !bDirty && AddedGraph == CaptureCueGraph(Tree),
		"missing Effect cue update predecessor changed graph or dirty state");

	VALTAN_PATTERN_TREE_VIEW MissingNestedTree = Tree;
	VALTAN_STAGE_VIEW* pMissingNestedStage = FindStage(MissingNestedTree, Selection.strPatternId, Selection.strStageId);

	Require(nullptr != pMissingNestedStage, "nested predecessor fixture could not resolve its Stage");
	size_t iRemovedNested = 0u;

	for (VALTAN_CLIP_OCCURRENCE_VIEW& Clip : pMissingNestedStage->ClipOccurrences)
	{
		const size_t iBefore = Clip.ProductCues.size();
		std::erase_if(
			Clip.ProductCues,
			[&](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Nested)
			{
				return Nested.strBindingId == CueId && Nested.strOccurrenceId == OccurrenceId;
			});
		iRemovedNested += iBefore - Clip.ProductCues.size();
	}

	Require(1u == iRemovedNested, "nested predecessor fixture did not remove exactly one mirror");

	const vector<CUE_SNAPSHOT> MissingNestedGraph = CaptureCueGraph(MissingNestedTree);
	bChanged = false;
	Require(
		!CValtanPatternEffectCueAuthoring::Update(
			MissingNestedTree,
			Selection.strPatternId,
			Selection.strStageId,
			Selection.strActionId,
			CueId,
			OccurrenceId,
			UpdatedCue,
			Context,
			bChanged,
			Status) &&
			!bChanged && MissingNestedGraph == CaptureCueGraph(MissingNestedTree),
		"missing nested update predecessor changed the corrupted input graph");
	VALTAN_PATTERN_TREE_VIEW MissingNestedRemoveTree = MissingNestedTree;
	bChanged = false;
	Require(
		!CValtanPatternEffectCueAuthoring::Remove(
			MissingNestedRemoveTree,
			Selection.strPatternId,
			Selection.strStageId,
			Selection.strActionId,
			CueId,
			OccurrenceId,
			Cue.strEffectAssetId,
			Cue.strClipOccurrenceId,
			Context,
			bChanged,
			Status) &&
			!bChanged && MissingNestedGraph == CaptureCueGraph(MissingNestedRemoveTree),
		"missing nested remove predecessor changed the corrupted input graph");

	Require(
		CValtanPatternEffectCueAuthoring::Update(
			Tree,
			Selection.strPatternId,
			Selection.strStageId,
			Selection.strActionId,
			CueId,
			OccurrenceId,
			UpdatedCue,
			Context,
			bChanged,
			Status) &&
			bChanged,
		"admitted Effect cue Update failed");
	bDirty = bDirty || bChanged;
	pStage = FindStage(Tree, Selection.strPatternId, Selection.strStageId);
	Require(
		bDirty && nullptr != pStage && CValtanPatternEffectCueAuthoring::Validate_Mirrors(*pStage, Status),
		"Effect cue Update did not preserve owner dirty state and mirrors");
	size_t iUpdatedNestedMatches = 0u;

	for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : pStage->ClipOccurrences)
	{
		for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Nested : Clip.ProductCues)
		{
			if (Nested.strBindingId == CueId && Nested.strOccurrenceId == OccurrenceId)
			{
				++iUpdatedNestedMatches;
				Require(
					Clip.strClipOccurrenceId == Selection.strUpdateClipOccurrenceId &&
						Nested.strClipOccurrenceId == Selection.strUpdateClipOccurrenceId,
					"Effect cue Update did not move its exact nested clip mirror");
			}
		}
	}

	Require(1u == iUpdatedNestedMatches, "Effect cue Update did not leave exactly one nested mirror");

	bDirty = false;

	const vector<CUE_SNAPSHOT> UpdatedGraph = CaptureCueGraph(Tree);

	Require(
		!CValtanPatternEffectCueAuthoring::Remove(
			Tree,
			Selection.strPatternId,
			Selection.strStageId,
			Selection.strActionId,
			CueId,
			OccurrenceId,
			UpdatedCue.strEffectAssetId + ".missing",
			UpdatedCue.strClipOccurrenceId,
			Context,
			bChanged,
			Status) &&
			!bChanged && !bDirty && UpdatedGraph == CaptureCueGraph(Tree),
		"missing Effect cue remove predecessor changed graph or dirty state");

	Require(
		CValtanPatternEffectCueAuthoring::Remove(
			Tree,
			Selection.strPatternId,
			Selection.strStageId,
			Selection.strActionId,
			CueId,
			OccurrenceId,
			UpdatedCue.strEffectAssetId,
			UpdatedCue.strClipOccurrenceId,
			Context,
			bChanged,
			Status) &&
			bChanged,
		"admitted Effect cue Remove failed");
	bDirty = bDirty || bChanged;
	Require(
		bDirty && OriginalGraph == CaptureCueGraph(Tree),
		"Effect cue Add/Update/Remove did not restore the original graph");

	cout << "ValtanPatternEffectCueAuthoringContractTests: 11/11 passed"
		 << (Selection.bMovesClip ? " (cross-clip update)\n" : " (single-clip retime update)\n");
}
NS_END
using namespace ValtanPatternEffectCueAuthoringTestsDetail;

// Effect 원본 고정 계약만 확인할 때 다른 보스 자료의 준비 상태를 요구하지 않는다.
int Run_RegistryBoundEffectTestContractTests()
{
	try
	{
		(void)Read_VerifiedEffectTestIndex();
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "FAIL registry-bound Effect Test: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main (반환값을 EffectCueAuthoringFailures에 저장)
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_ValtanPatternEffectCueAuthoringContractTests()
{
	try
	{
		VerifyLandingEffectCueAuthoringContract();
		VerifyEffectCueAuthoringContract();
		return 0;
	}
	catch (const exception& Error)
	{
		cerr << "FAIL Valtan Effect cue native authoring contract: " << Error.what() << '\n';
		return 1;
	}
}
