#include "ProjectDataRoot.h"
#include "../../Build/Tool_Defines.h"
#include "DataJson.h"
#include "EffectV2_Document.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Runtime.h"
#include "ValtanPatternTree.h"
#include "Loading_BossValtanGeneration.h"
#include "Loading_EffectIndex.h"

NS_BEGIN(ValtanPresentationGenerationAdmissionTestsDetail)
static uint64_t g_EffectV2CatalogInvalidations = 0u;
NS_END
using namespace ValtanPresentationGenerationAdmissionTestsDetail;

/* This existing CPU contract executable has no Effect runtime or GPU objects.
   Count the catalog invalidation boundary while exercising its real mutation,
   parser, filesystem baseline and Save receipt code. */
// 제품 효과 캐시 대신 테스트 카운터를 올려 게시 세대가 달라질 때 캐시 무효화가 일어났는지 검증한다.
NS_BEGIN(Client)
void CEffectV2Runtime::Invalidate_Caches()
{
	++g_EffectV2CatalogInvalidations;
}
NS_END

NS_BEGIN(ValtanPresentationGenerationAdmissionTestsDetail)
constexpr const char* TEMPORARY_ROOT_PREFIX = "LostArk.ValtanPresentationGenerationAdmission.";

class SCOPED_RESOURCE_ROOT final
{
public:
	// 호출 위치 · Run_ValtanPresentationGenerationAdmissionContractTests (반환값을 resourceRootConfigured에 저장)
	// path를 LOSTARK_RESOURCE_ROOT에 적용하고 Windows가 변경에 성공했는지 돌려준다.
	bool Set(const filesystem::path& path)
	{
		return FALSE != SetEnvironmentVariableW(L"LOSTARK_RESOURCE_ROOT", path.c_str());
	}

private:
	wstring m_Previous;
	bool m_bHadValue = false;

public:
	// 테스트가 리소스 루트를 바꾸기 전에 원래 환경 변수의 존재 여부와 값을 보관한다.
	SCOPED_RESOURCE_ROOT()
	{
		const DWORD required = GetEnvironmentVariableW(L"LOSTARK_RESOURCE_ROOT", nullptr, 0u);

		if (0u == required)
		{
			return;
		}

		vector<wchar_t> value(required);
		const DWORD copied = GetEnvironmentVariableW(L"LOSTARK_RESOURCE_ROOT", value.data(), required);

		if (0u != copied && copied < required)
		{
			m_bHadValue = true;
			m_Previous.assign(value.data(), copied);
		}
	}
	// 테스트 범위가 끝나면 원래 리소스 경로를 복원하거나 기존에 없던 환경 변수를 제거한다.
	~SCOPED_RESOURCE_ROOT()
	{
		SetEnvironmentVariableW(L"LOSTARK_RESOURCE_ROOT", m_bHadValue ? m_Previous.c_str() : nullptr);
	}
};

// ValtanPresentationGenerationAdmissionContractTests.cpp의 Run_ValtanPresentationGenerationAdmissionContractTests에서 Path 필드에 값을 기록한다.
// ValtanPresentationGenerationAdmissionContractTests.cpp의 Run_ValtanPresentationGenerationAdmissionContractTests에서 Path 값을 읽는다.
// 검사 코드의 Run_ValtanPresentationGenerationAdmissionContractTests에서 같은 값으로 묶이는 Path를 이 형식으로 전달한다.
struct SCOPED_TEMPORARY_ROOT final
{
	filesystem::path Path;

	// 소유한 임시 폴더의 이름 접두사를 확인한 뒤에만 테스트 파일을 정리한다.
	~SCOPED_TEMPORARY_ROOT()
	{
		if (Path.empty() || !Path.filename().string().starts_with(TEMPORARY_ROOT_PREFIX))
		{
			return;
		}

		error_code ignored;
		filesystem::remove_all(Path, ignored);
	}
};

// 호출 위치 · Run_ValtanPresentationGenerationAdmissionContractTests
// 이 단계에서 error의 기존 원소를 비운다.
static filesystem::path Create_TemporaryRoot(string& status)
{
	error_code error;
	const filesystem::path base = filesystem::temp_directory_path(error);

	if (error)
	{
		status = "Could not resolve the temporary directory: " + error.message();
		return {};
	}

	const auto nonce = chrono::steady_clock::now().time_since_epoch().count();

	// 판단 1. 독립된 임시 폴더를 제한 횟수만큼 시도한다. 같은 이름을 쓰는 다른 실행의 표본을 재사용해 통과시키지 않는다.
	for (unsigned int attempt = 0u; attempt < 16u; ++attempt)
	{
		const filesystem::path candidate = base / (TEMPORARY_ROOT_PREFIX + to_string(nonce) + "." + to_string(attempt));
		error.clear();

		if (filesystem::create_directories(candidate, error))
		{
			return candidate;
		}

		if (error)
		{
			status = "Could not create the temporary presentation root: " + error.message();
			return {};
		}
	}

	status = "Could not allocate a unique temporary presentation root.";

	return {};
}

// 호출 위치 · Run_ValtanPresentationGenerationAdmissionContractTests (targetRoot에 fixture.Path 전달)
// relativePath로 원본·대상 경로를 구성하고 입력 파일을 격리된 리소스 루트에 복사한다.
static bool Copy_FixtureFile(
	const filesystem::path& sourceRoot,
	const filesystem::path& targetRoot,
	const filesystem::path& relativePath,
	string& status)
{
	error_code error;
	const filesystem::path destination = targetRoot / relativePath;
	filesystem::create_directories(destination.parent_path(), error);

	if (error)
	{
		status = "Could not create a presentation fixture directory: " + error.message();
		return false;
	}

	if (!filesystem::copy_file(
			sourceRoot / relativePath,
			destination,
			filesystem::copy_options::overwrite_existing,
			error))
	{
		status = "Could not copy presentation fixture file " + relativePath.generic_string() + ": " + error.message();
		return false;
	}

	return true;
}

// 수령 정보는 서버와 비교하는 원문 경로다. 제품 이펙트는 그 경로에 대응하는 게시본만 복사한다.
static bool Copy_ExactClosure(
	const filesystem::path& repositoryRoot,
	const filesystem::path& target,
	const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt,
	string& status)
{
	Client::CLoading_EffectIndex index;

	if (!index.Load(repositoryRoot / "Data", status) ||
		!Copy_FixtureFile(repositoryRoot, target, "Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap", status))
	{
		return false;
	}

	map<string, filesystem::path> products;
	products.emplace("Data/Effects/EffectCatalog.json", "Data/Effects/EffectCatalog.json.lbin");

	// 판단 1. 표현 색인이 실제로 가리키는 저작 파일들을 수집해 격리본에 복사한다. 일부만 우연히 존재하는 환경에서 승인 범위를 검증하지 않게 한다.
	for (const auto& [id, entry] : index.Get_Entries())
	{
		products.emplace(
			"Data/" + entry.strAuthoredPath,
			Client::CLoading_EffectIndex::Get_BinaryPath("Data/" + entry.strResolvedPath));
	}

	for (const auto& artifact : receipt.Artifacts)
	{
		const auto found = products.find(artifact.strRelativePath);
		const auto path = found == products.end() ? filesystem::path(artifact.strRelativePath) : found->second;

		if (!Copy_FixtureFile(repositoryRoot, target, path, status))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · Run_ValtanPresentationGenerationAdmissionContractTests (expected에 drift.pExpected 전달)
// 테스트 파일에서 지정한 원문을 바꿔 저장한다. 읽기·치환·쓰기 단계가 실패하면 status로 원인을 전달한다.
static bool Replace_FixtureText(
	const filesystem::path& path, const string& expected, const string& replacement, string& status)
{
	ifstream input(path, ios::binary);

	if (!input)
	{
		status = "Could not open the presentation fixture for mutation: " + path.string();
		return false;
	}

	string bytes{istreambuf_iterator<char>(input), istreambuf_iterator<char>()};
	const size_t offset = bytes.find(expected);

	// 판단 1. 바꿀 원문이 없거나 둘 이상이면 표본이 의도한 한 곳만 손상된다고 보장할 수 없다. 문자열 교체 전에 실패를 돌려준다.
	if (string::npos == offset || string::npos != bytes.find(expected, offset + expected.size()))
	{
		status = "Presentation fixture mutation source was not unique: " + expected;
		return false;
	}

	bytes.replace(offset, expected.size(), replacement);
	ofstream output(path, ios::binary | ios::trunc);

	if (!output)
	{
		status = "Could not open the presentation fixture mutation output: " + path.string();
		return false;
	}

	output.write(bytes.data(), static_cast<streamsize>(bytes.size()));
	output.flush();

	if (!output.good())
	{
		status = "Could not write the presentation fixture mutation: " + path.string();
		return false;
	}

	return true;
}

// 호출 위치 · Run_ValtanPresentationGenerationAdmissionContractTests
// 이 단계에서 bindings의 끝에 원소를 추가한다.
static bool Duplicate_FirstBindingRow(const filesystem::path& path, string& outBindingId, string& status)
{
	ifstream input(path, ios::binary);

	if (!input)
	{
		status = "Could not open the Effect V2 binding fixture.";
		return false;
	}

	string bytes{istreambuf_iterator<char>(input), istreambuf_iterator<char>()};
	vector<Client::EFFECT_V2_BINDING> bindings;
	string parseError;

	// 판단 1. 유효한 V2 바인딩을 파싱해 실제 첫 행을 얻은 경우에만 복제한다. 입력 자체가 잘못된 경우를 중복 바인딩 거절로 오인하지 않는다.
	if (!Client::CEffectV2Document::Parse_Bindings(bytes, "BOSS_VALTAN", bindings, parseError) || bindings.empty())
	{
		status = "Could not parse the strict v2 binding fixture: " + parseError;
		return false;
	}

	outBindingId = bindings.front().strBindingId;
	bindings.push_back(bindings.front());
	bytes = Client::CEffectV2Document::Serialize_Bindings("BOSS_VALTAN", bindings);
	ofstream output(path, ios::binary | ios::trunc);

	if (!output)
	{
		status = "Could not open the duplicated Effect V2 binding output.";
		return false;
	}

	output.write(bytes.data(), static_cast<streamsize>(bytes.size()));
	output.flush();

	return output.good();
}

// 호출 위치 · Collect_ReachableV2Closure
// path에서 JSON 검사 입력을 읽어 파싱하고 실패 이유는 status에 남긴다.
static bool Load_JsonFixture(const filesystem::path& path, Client::DATA_JSON_VALUE& outRoot, string& status)
{
	ifstream input(path, ios::binary);

	if (!input)
	{
		status = "Could not open the Effect V2 closure fixture: " + path.string();
		return false;
	}

	const string bytes{istreambuf_iterator<char>(input), istreambuf_iterator<char>()};

	if (!Client::CDataJson::Parse(bytes, outRoot, status))
	{
		status = "Could not parse the Effect V2 closure fixture " + path.string() + ": " + status;
		return false;
	}

	return true;
}

// 호출 위치 · Collect_ReachableV2Closure
// owner에서 resource 항목을 꺼내 테스트가 사용할 V2 리소스 식별 정보를 읽는다.
static bool Read_V2Resource(
	const Client::DATA_JSON_VALUE& owner, const string& context, string& outKind, string& outId, string& status)
{
	const Client::DATA_JSON_VALUE* const resource = owner.Find("resource");

	if (nullptr == resource || !resource->Is_Object() || 2u != resource->Get_Object().size())
	{
		status = context + " has no exact resource { kind, id } object.";
		return false;
	}

	const Client::DATA_JSON_VALUE* const kind = resource->Find("kind");
	const Client::DATA_JSON_VALUE* const id = resource->Find("id");

	if (nullptr == kind || !kind->Is_String() || ("LEAF" != kind->Get_String() && "GROUP" != kind->Get_String()) ||
		nullptr == id || !id->Is_String() || id->Get_String().empty())
	{
		status = context + " has an invalid v2 resource identity.";
		return false;
	}

	outKind = kind->Get_String();
	outId = id->Get_String();

	return true;
}

// 호출 위치 · Run_ValtanPresentationGenerationAdmissionContractTests (반환값을 collectedV2Closure에 저장)
// 이 단계에서 outClosure의 기존 원소를 비운다.
static bool Collect_ReachableV2Closure(const filesystem::path& repositoryRoot, set<string>& outClosure, string& status)
{
	constexpr const char* bindingRelative = "Data/Valtan/Published/BOSS_VALTAN.effectv2bindings.json";
	Client::DATA_JSON_VALUE bindingRoot;

	if (!Load_JsonFixture(repositoryRoot / bindingRelative, bindingRoot, status))
	{
		return false;
	}

	const Client::DATA_JSON_VALUE* const bindings = bindingRoot.Find("bindings");

	// 판단 1. 표현 문서가 실제 바인딩 배열을 제공해야 도달 가능한 자산을 추적할 수 있다. 빈 목록으로 잘못 승인하기 전에 형식을 확인한다.
	if (nullptr == bindings || !bindings->Is_Array())
	{
		status = "Effect V2 binding closure fixture has no bindings array.";
		return false;
	}

	outClosure.clear();
	outClosure.insert(bindingRelative);
	set<string> groupIds;
	set<string> leafIds;

	for (const Client::DATA_JSON_VALUE& binding : bindings->Get_Array())
	{
		if (!binding.Is_Object() || 6u != binding.Get_Object().size() || nullptr == binding.Find("bindingId") ||
			nullptr == binding.Find("scope") || nullptr == binding.Find("clock") || nullptr == binding.Find("anchor") ||
			nullptr == binding.Find("stopPolicy"))
		{
			status = "Effect V2 binding closure fixture contains a non-v2 row.";
			return false;
		}

		string kind;
		string id;

		if (!Read_V2Resource(binding, "Effect V2 binding closure fixture row", kind, id, status))
		{
			return false;
		}

		(kind == "GROUP" ? groupIds : leafIds).insert(id);
	}

	/* Combat-object visuals are a second typed BOSS_VALTAN owner lane.  They
		   are not duplicated into animation bindings, but their groups are part
		   of the same entry-required presentation closure. */
	Client::DATA_JSON_VALUE bossCatalog;

	if (!Load_JsonFixture(repositoryRoot / "Data/Actors/BossCatalog.json", bossCatalog, status))
	{
		return false;
	}

	const Client::DATA_JSON_VALUE* const bosses = bossCatalog.Find("bosses");

	if (nullptr == bosses || !bosses->Is_Array())
	{
		status = "Effect V2 owner closure fixture has no bosses array.";
		return false;
	}

	size_t valtanOwnerCount = 0u;

	for (const Client::DATA_JSON_VALUE& boss : bosses->Get_Array())
	{
		const Client::DATA_JSON_VALUE* const archetypeId = boss.Is_Object() ? boss.Find("archetypeId") : nullptr;

		if (nullptr == archetypeId || !archetypeId->Is_String() || "BOSS_VALTAN" != archetypeId->Get_String())
		{
			continue;
		}

		++valtanOwnerCount;

		const Client::DATA_JSON_VALUE* const visuals = boss.Find("combatObjectVisuals");

		if (nullptr == visuals || !visuals->Is_Array())
		{
			status = "Effect V2 owner closure fixture has invalid combatObjectVisuals.";
			return false;
		}

		for (const Client::DATA_JSON_VALUE& visual : visuals->Get_Array())
		{
			const Client::DATA_JSON_VALUE* const owner = visual.Is_Object() ? visual.Find("effectV2Group") : nullptr;

			if (nullptr == owner)
			{
				continue;
			}

			if (!owner->Is_Object())
			{
				status = "Effect V2 owner closure fixture has an invalid group object.";
				return false;
			}

			const Client::DATA_JSON_VALUE* const groupId = owner->Find("groupId");

			if (nullptr == groupId || !groupId->Is_String() || groupId->Get_String().empty())
			{
				status = "Effect V2 owner closure fixture has an invalid group identity.";
				return false;
			}

			groupIds.insert(groupId->Get_String());
		}
	}

	if (1u != valtanOwnerCount)
	{
		status = "Effect V2 owner closure fixture has no unique BOSS_VALTAN.";
		return false;
	}

	for (const string& groupId : groupIds)
	{
		const string groupRelative = "Data/Effects/V2/Groups/" + groupId + ".effectv2group.json";
		outClosure.insert(groupRelative);
		Client::DATA_JSON_VALUE groupRoot;

		if (!Load_JsonFixture(repositoryRoot / groupRelative, groupRoot, status))
		{
			return false;
		}

		const Client::DATA_JSON_VALUE* const children = groupRoot.Find("children");

		if (nullptr == children || !children->Is_Array())
		{
			status = "Effect V2 group closure fixture has no children array: " + groupId;
			return false;
		}

		for (const Client::DATA_JSON_VALUE& child : children->Get_Array())
		{
			if (!child.Is_Object() || 6u != child.Get_Object().size() || nullptr == child.Find("childId") ||
				nullptr == child.Find("startMs") || nullptr == child.Find("durationMs") ||
				nullptr == child.Find("stop") || nullptr == child.Find("localTransform"))
			{
				status = "Effect V2 group closure fixture has a non-v2 child: " + groupId;
				return false;
			}

			string kind;
			string id;

			if (!Read_V2Resource(child, "Effect V2 group closure fixture child " + groupId, kind, id, status))
			{
				return false;
			}

			if ("GROUP" == kind)
			{
				status = "Effect V2 group closure fixture contains a nested group: " + groupId + "/" + id;
				return false;
			}

			leafIds.insert(id);
		}
	}

	for (const string& leafId : leafIds)
	{
		outClosure.insert("Data/Effects/V2/Authored/" + leafId + ".effectv2.json");
	}

	return true;
}
NS_END

// 호출 위치 · Main.cpp의 main
// 검사 조건 중 Client::VALTAN_CANONICAL_READ_FAILURE_KIND::NONE == diagnostic.eFailure가 참인지 확인해 이 경로의 회귀를 검출한다.
int Run_ValtanPresentationGenerationAdmissionContractTests()
{
	using Client::CValtanPresentationGenerationReadAdmission;
	using Client::VALTAN_PRESENTATION_GENERATION_RECEIPT;

	int failures = 0;
	const auto require = [&failures](const bool condition, const char* message)
	{
		if (condition)
		{
			return;
		}

		++failures;
		cerr << "FAIL presentation generation admission: " << message << '\n';
	};

	VALTAN_PRESENTATION_GENERATION_RECEIPT receipt;
	string status;
	{
		CValtanPresentationGenerationReadAdmission admission;
		Client::VALTAN_CANONICAL_READ_DIAGNOSTIC diagnostic;
		const bool acquired = admission.Acquire_PackagedBaseline(receipt, diagnostic);
		status = diagnostic.strStatus;

		if (!acquired)
		{
			cerr << "  admission detail: " << status << '\n';
		}

		require(acquired, "current typed presentation sources were not admitted");
		require(
			Client::VALTAN_CANONICAL_READ_FAILURE_KIND::NONE == diagnostic.eFailure,
			"successful presentation admission returned a failure kind");
		require(receipt.Is_Valid(), "successful admission returned no source receipt");
		require(admission.Validate_StillCurrent(diagnostic), "typed presentation sources changed before commit");
		status = diagnostic.strStatus;
	}

	// 판단 1. 유효한 승인 영수증이 생긴 경우에만 그 영수증으로 아티팩트를 다시 열어 본다. 검증 실패와 이후 읽기 실패를 구별한다.
	if (receipt.Is_Valid())
	{
		{
			CValtanPresentationGenerationReadAdmission admission;

			require(
				admission.Acquire_Receipt(receipt.ServerGameplayRevision, receipt, status),
				"current typed sources did not re-open for the Server revision");
			require(admission.Validate_StillCurrent(status), "re-opened typed sources changed before commit");
		}
		{
			CValtanPresentationGenerationReadAdmission exactAdmission;

			require(
				exactAdmission.Acquire_ExactReceipt(receipt.ServerGameplayRevision, receipt, status),
				"the exact prepared presentation receipt was rejected");
			require(
				exactAdmission.Validate_StillCurrent(status),
				"the exact prepared presentation receipt changed before commit");
		}

		LostArk::Shared::GameplayDataRevision invalidRevision{};
		CValtanPresentationGenerationReadAdmission invalidRevisionAdmission;

		require(
			!invalidRevisionAdmission.Acquire_Receipt(invalidRevision, receipt, status),
			"an invalid Server gameplay revision was admitted");

		auto currentServerRevision = receipt.ServerGameplayRevision;
		currentServerRevision.Bytes[0] ^= 0xffu;
		{
			CValtanPresentationGenerationReadAdmission currentServerAdmission;

			require(
				currentServerAdmission.Acquire_Receipt(currentServerRevision, receipt, status),
				"a valid Server gameplay revision did not pin the current typed closure");
			VALTAN_PRESENTATION_GENERATION_RECEIPT currentServerReceipt;

			require(
				currentServerAdmission.Try_Get_CurrentReceipt(currentServerReceipt) &&
					currentServerReceipt.ServerGameplayRevision == currentServerRevision,
				"the current typed closure did not retain the caller's Server revision");
		}

		auto staleWorldEntryReceipt = receipt;
		staleWorldEntryReceipt.PresentationGenerationId.Bytes[0] ^= 0xffu;
		staleWorldEntryReceipt.Artifacts.pop_back();
		{
			CValtanPresentationGenerationReadAdmission staleReceiptAdmission;

			require(
				staleReceiptAdmission.Acquire_Receipt(receipt.ServerGameplayRevision, staleWorldEntryReceipt, status),
				"stale world-entry generation/inventory blocked the current typed closure");
			VALTAN_PRESENTATION_GENERATION_RECEIPT refreshedReceipt;

			require(
				staleReceiptAdmission.Try_Get_CurrentReceipt(refreshedReceipt) && refreshedReceipt == receipt,
				"admission retained stale world-entry presentation identity");
		}
		{
			CValtanPresentationGenerationReadAdmission staleExactAdmission;

			require(
				!staleExactAdmission
					 .Acquire_ExactReceipt(receipt.ServerGameplayRevision, staleWorldEntryReceipt, status),
				"a stale receipt was admitted as an exact prepared generation");
		}

		/* Simulate ordinary local authoring after world entry. Re-opening must stage
		   the current typed sources rather than comparing them with the historical
		   receipt, while a write during the held transaction must still fail its
		   final currentness check. */
		SCOPED_TEMPORARY_ROOT fixture;
		fixture.Path = Create_TemporaryRoot(status);
		require(!fixture.Path.empty(), "could not create a physical-generation mismatch fixture");

		const filesystem::path repositoryRoot = Client::CProjectDataRoot::Get().parent_path();

		const bool fixtureCopied =
			!fixture.Path.empty() && Copy_ExactClosure(repositoryRoot, fixture.Path, receipt, status);

		require(fixtureCopied, "could not copy the current typed presentation closure");

		VALTAN_PRESENTATION_GENERATION_RECEIPT fixtureReceipt;
		bool fixtureAdmitted = false;

		if (fixtureCopied)
		{
			CValtanPresentationGenerationReadAdmission fixtureAdmission;
			fixtureAdmitted = fixtureAdmission.Acquire_PackagedBaselineFromRoot(fixture.Path, fixtureReceipt, status);
			require(fixtureAdmitted, "the copied typed presentation closure was rejected");
			require(
				!fixtureAdmitted || fixtureReceipt == receipt,
				"the copied typed closure changed its current receipt");
		}

		bool artifactChanged = false;
		string changedArtifactPath;

		// 판단 1-1. 정상 승인된 기준에 실제 산출물 항목이 있어야 그 파일 하나를 변경할 수 있다. 이후 거절 이유를 문서 준비 실패와 구별하는 기준이다.
		if (fixtureAdmitted && !fixtureReceipt.Artifacts.empty())
		{
			changedArtifactPath = fixtureReceipt.Artifacts.front().strRelativePath;

			const filesystem::path changedArtifact = fixture.Path / filesystem::path(changedArtifactPath);
			ofstream stream(changedArtifact, ios::binary | ios::app);

			if (stream)
			{
				stream.put('\n');
				stream.flush();
				artifactChanged = stream.good();
			}
		}

		require(artifactChanged, "could not mutate one copied presentation artifact");

		// 판단 1-2. 실제로 파일을 바꾼 뒤 같은 후보를 다시 승인해 이전 receipt가 새 바이트를 보증하지 않는지 확인한다. 정상 기준 파일로 되돌리는 단계도 이 변경 여부에 맞춘다.
		if (artifactChanged)
		{
			CValtanPresentationGenerationReadAdmission changedAdmission;
			status = "stale successful admission status";

			const bool reopened = changedAdmission.Acquire_ReceiptFromRoot(
				fixture.Path,
				fixtureReceipt.ServerGameplayRevision,
				fixtureReceipt,
				status);

			require(reopened, "changed local presentation bytes were compared with the world-entry receipt");
			VALTAN_PRESENTATION_GENERATION_RECEIPT changedReceipt;

			require(
				reopened && changedAdmission.Try_Get_CurrentReceipt(changedReceipt) && changedReceipt != fixtureReceipt,
				"re-open did not pin the newly validated physical closure");
			require(
				reopened && changedAdmission.Validate_StillCurrent(status),
				"unchanged staged presentation sources failed currentness validation");

			CValtanPresentationGenerationReadAdmission changedExactAdmission;

			require(
				!changedExactAdmission.Acquire_ExactReceiptFromRoot(
					fixture.Path,
					fixtureReceipt.ServerGameplayRevision,
					fixtureReceipt,
					status),
				"changed physical bytes were admitted as an exact prepared generation");

			const filesystem::path changedArtifact = fixture.Path / filesystem::path(changedArtifactPath);
			ofstream stream(changedArtifact, ios::binary | ios::app);
			bool changedDuringAdmission = false;

			if (stream)
			{
				stream.put('\n');
				stream.flush();
				changedDuringAdmission = stream.good();
			}

			require(changedDuringAdmission, "could not mutate a presentation source during held admission");
			require(
				!changedDuringAdmission || !changedAdmission.Validate_StillCurrent(status),
				"concurrent presentation write passed the transactional currentness check");
		}

		/* The typed closure includes the BOSS_VALTAN Effect V2 entry artifact plus
		   only its reachable groups/leaves. Semantic drift must still fail at the
		   owning parser even though stale world-entry receipts are not gates. */

		/* This reader owns BossCatalog's header and Effect V2 references. The
		   full material rows remain ActorCatalog's responsibility; keep both
		   valid header forms and malformed optional fields covered here. */
		SCOPED_TEMPORARY_ROOT catalogFixture;
		catalogFixture.Path = Create_TemporaryRoot(status);

		const bool catalogCopied =
			!catalogFixture.Path.empty() && Copy_ExactClosure(repositoryRoot, catalogFixture.Path, receipt, status);

		require(catalogCopied, "could not prepare the BossCatalog header fixture");

		if (catalogCopied)
		{
			// 검사 코드의 Run_ValtanPresentationGenerationAdmissionContractTests에서 같은 값으로 묶이는 bAccepted를 이 형식으로 전달한다.
			struct CATALOG_HEADER_CASE final
			{
				const char* pOptionalFields;
				bool bAccepted;
			};
			const CATALOG_HEADER_CASE cases[]{
				{"", true},
				{",\"modelMaterialOverrides\":[]", true},
				{",\"modelMaterialOverrides\":null", false},
				{",\"modelMaterialOverrides\":{}", false},
				{",\"unknownMaterialOverrides\":[]", false},
			};

			for (const CATALOG_HEADER_CASE& test : cases)
			{
				ofstream output(catalogFixture.Path / "Data/Actors/BossCatalog.json", ios::binary | ios::trunc);
				output << "{\"schema\":\"lostark.boss-catalog\",\"formatVersion\":8,"
						  "\"bosses\":[{\"archetypeId\":\"BOSS_VALTAN\",\"combatObjectVisuals\":[]}]"
					   << test.pOptionalFields << "}";
				output.flush();

				const bool written = output.good();
				output.close();
				require(written, "could not write the BossCatalog header fixture");

				if (!written)
				{
					continue;
				}

				CValtanPresentationGenerationReadAdmission catalogAdmission;
				auto candidateReceipt = receipt;
				const bool admitted =
					catalogAdmission.Acquire_PackagedBaselineFromRoot(catalogFixture.Path, candidateReceipt, status);

				require(admitted == test.bAccepted, "BossCatalog optional material header admission changed");

				if (!test.bAccepted)
				{
					require(
						status == "BossCatalog Effect V2 owner header is invalid.",
						"malformed BossCatalog header lost its exact diagnostic");
					require(candidateReceipt == receipt, "rejected BossCatalog header changed the previous receipt");
				}
			}
		}

		const string v2BindingRelative = "Data/Valtan/Published/BOSS_VALTAN.effectv2bindings.json";
		const string v2GroupRelative = "Data/Effects/V2/Groups/boss.valtan.impact.effectv2group.json";
		const string v2LeafRelative = "Data/Effects/V2/Authored/boss.valtan.hit_1.effectv2.json";
		set<string> v2Closure;

		for (const auto& artifact : receipt.Artifacts)
		{
			if (artifact.strRelativePath == v2BindingRelative ||
				artifact.strRelativePath.starts_with("Data/Effects/V2/Groups/") ||
				artifact.strRelativePath.starts_with("Data/Effects/V2/Authored/"))
			{
				v2Closure.insert(artifact.strRelativePath);
			}
		}

		set<string> expectedV2Closure;
		const bool collectedV2Closure = Collect_ReachableV2Closure(repositoryRoot, expectedV2Closure, status);

		require(collectedV2Closure, "could not derive the source-reachable BOSS_VALTAN Effect V2 closure");
		require(
			collectedV2Closure && v2Closure == expectedV2Closure && v2Closure.contains(v2BindingRelative) &&
				v2Closure.contains(v2GroupRelative) && v2Closure.contains(v2LeafRelative),
			"typed admission did not resolve the exact source-reachable BOSS_VALTAN Effect V2 closure");

		// 검사 코드의 Run_ValtanPresentationGenerationAdmissionContractTests에서 지역 값 또는 입출력 형식으로 사용한다.
		struct V2_REPLACE_CASE final
		{
			const char* pRelative;
			const char* pExpected;
			const char* pReplacement;
			const char* pStatus;
			const char* pFailure;
		};
		const V2_REPLACE_CASE replaceCases[]{
			{"Data/Valtan/Published/BOSS_VALTAN.effectv2bindings.json",
			 "\"id\": \"boss.valtan.hand_1\"",
			 "\"id\": \"../boss.valtan.hand_1\"",
			 "BOSS_VALTAN Effect V2 bindings failed strict v2 admission: id must be a stable ID.",
			 "unsafe Effect V2 binding identity was not rejected with exact diagnostics"},
			{"Data/Effects/V2/Groups/boss.valtan.impact.effectv2group.json",
			 "\"groupId\": \"boss.valtan.impact\"",
			 "\"groupId\": \"boss.valtan.other\"",
			 "BOSS_VALTAN Effect V2 group failed strict v2 admission: boss.valtan.impact: ",
			 "mismatched Effect V2 group identity was not rejected with exact diagnostics"},
			{"Data/Effects/V2/Groups/boss.valtan.impact.effectv2group.json",
			 "\"id\": \"boss.valtan.hit_1\"",
			 "\"id\": \"boss.valtan.impact\"",
			 "BOSS_VALTAN Effect V2 group boss.valtan.impact.children[0] refers to a group instead of an authored leaf: boss.valtan.impact",
			 "nested Effect V2 group reference was not rejected with exact diagnostics"},
			{"Data/Effects/V2/Authored/boss.valtan.hit_1.effectv2.json",
			 "\"effectId\": \"boss.valtan.hit_1\"",
			 "\"effectId\": \"boss.valtan.other\"",
			 "BOSS_VALTAN Effect V2 leaf identity is invalid: boss.valtan.hit_1",
			 "mismatched Effect V2 leaf identity was not rejected with exact diagnostics"},
		};

		for (const V2_REPLACE_CASE& drift : replaceCases)
		{
			SCOPED_TEMPORARY_ROOT driftFixture;
			driftFixture.Path = Create_TemporaryRoot(status);
			bool prepared =
				!driftFixture.Path.empty() && Copy_ExactClosure(repositoryRoot, driftFixture.Path, receipt, status) &&
				Replace_FixtureText(driftFixture.Path / drift.pRelative, drift.pExpected, drift.pReplacement, status);

			require(prepared, "could not prepare an Effect V2 semantic drift fixture");

			if (!prepared)
			{
				continue;
			}

			CValtanPresentationGenerationReadAdmission driftAdmission;
			status = "stale successful admission status";

			const bool admitted =
				driftAdmission.Acquire_PackagedBaselineFromRoot(driftFixture.Path, fixtureReceipt, status);

			require(!admitted && status == drift.pStatus, drift.pFailure);
		}

		// 검사 코드의 Run_ValtanPresentationGenerationAdmissionContractTests에서 지역 값 또는 입출력 형식으로 사용한다.
		struct V2_MISSING_CASE final
		{
			const char* pRelative;
			const char* pStatus;
			const char* pFailure;
		};
		const V2_MISSING_CASE missingCases[]{
			{"Data/Valtan/Published/BOSS_VALTAN.effectv2bindings.json",
			 "BOSS_VALTAN Effect V2 bindings is missing or is not a regular file: Data/Valtan/Published/BOSS_VALTAN.effectv2bindings.json",
			 "missing BOSS_VALTAN Effect V2 binding artifact was not rejected exactly"},
			{"Data/Effects/V2/Groups/boss.valtan.impact.effectv2group.json",
			 "BOSS_VALTAN Effect V2 group boss.valtan.impact is missing or is not a regular file: Data/Effects/V2/Groups/boss.valtan.impact.effectv2group.json",
			 "missing referenced Effect V2 group was not rejected exactly"},
			{"Data/Effects/V2/Authored/boss.valtan.hit_1.effectv2.json",
			 "BOSS_VALTAN Effect V2 leaf boss.valtan.hit_1 is missing or is not a regular file: Data/Effects/V2/Authored/boss.valtan.hit_1.effectv2.json",
			 "missing referenced Effect V2 leaf was not rejected exactly"},
		};

		for (const V2_MISSING_CASE& missing : missingCases)
		{
			SCOPED_TEMPORARY_ROOT missingFixture;
			missingFixture.Path = Create_TemporaryRoot(status);
			bool prepared =
				!missingFixture.Path.empty() && Copy_ExactClosure(repositoryRoot, missingFixture.Path, receipt, status);
			error_code removeError;
			prepared =
				prepared && filesystem::remove(missingFixture.Path / missing.pRelative, removeError) && !removeError;
			require(prepared, "could not prepare a missing Effect V2 artifact fixture");

			if (!prepared)
			{
				continue;
			}

			CValtanPresentationGenerationReadAdmission missingAdmission;
			status = "stale successful admission status";

			const bool admitted =
				missingAdmission.Acquire_PackagedBaselineFromRoot(missingFixture.Path, fixtureReceipt, status);

			require(!admitted && status == missing.pStatus, missing.pFailure);
		}

		SCOPED_TEMPORARY_ROOT duplicateFixture;
		duplicateFixture.Path = Create_TemporaryRoot(status);
		string duplicatedBindingId;
		bool duplicatePrepared =
			!duplicateFixture.Path.empty() &&
			Copy_ExactClosure(repositoryRoot, duplicateFixture.Path, receipt, status) &&
			Duplicate_FirstBindingRow(duplicateFixture.Path / v2BindingRelative, duplicatedBindingId, status);

		require(duplicatePrepared, "could not prepare a duplicate Effect V2 binding fixture");

		// 판단 1-3. 중복 항목을 담은 후보를 만드는 데 성공한 경우에만 승인 거절과 진단을 검사한다. 준비 실패를 중복 검출의 성공으로 세지 않는다.
		if (duplicatePrepared)
		{
			CValtanPresentationGenerationReadAdmission duplicateAdmission;
			status = "stale successful admission status";

			const bool admitted =
				duplicateAdmission.Acquire_PackagedBaselineFromRoot(duplicateFixture.Path, fixtureReceipt, status);
			const string expectedDuplicateStatus = "BOSS_VALTAN Effect V2 bindings failed strict v2 admission: "
												   "duplicate Effect V2 bindingId: " +
												   duplicatedBindingId;

			require(
				!admitted && status == expectedDuplicateStatus,
				"duplicate Effect V2 binding identity was not rejected with exact diagnostics");
		}
	}

	{
		/* The Product document parser checks the referenced physical assets.
		   This CPU executable lives below Tools rather than beside Client's
		   Resources, so supply the real fixture pack through its normal root
		   contract and restore the process environment when the block exits. */
		SCOPED_RESOURCE_ROOT resourceRoot;
		const auto fixtureResourceRoot = Client::CProjectDataRoot::Get().parent_path() / "Client/Bin/Resources";

		const bool resourceRootConfigured = resourceRoot.Set(fixtureResourceRoot);

		require(resourceRootConfigured, "could not configure the Effect V2 fixture resource root");
		auto& catalog = Client::CEffectV2Catalog::Get();

		const bool loaded = resourceRootConfigured && catalog.Reload_BossValtan(status);

		require(loaded, "Effect V2 catalog fixture did not load");

		if (!loaded)
		{
			cerr << "  catalog detail: " << status << '\n';
		}

		const auto baseline = catalog.Get_Snapshot();

		// 판단 2. 읽힌 기준 세대의 실제 발탄 바인딩을 복사해 후보를 만든다. 비어 있는 가짜 바인딩으로는 원본 ID와 후보의 승인·보존 동작을 비교할 수 없다.
		if (loaded && baseline && !baseline->Get_BossValtanBindings().empty())
		{
			auto candidate = baseline->Get_BossValtanBindings().front();
			const string sourceId = candidate.strBindingId;
			candidate.strAnchorSlotId = "root";
			candidate.eFollowPolicy = Client::EFFECT_V2_FOLLOW_POLICY::SNAPSHOT_AT_START;
			candidate.eRotationBasis = Client::EFFECT_V2_ROTATION_BASIS::WORLD;
			candidate.LocalTransform.vTranslation = {1.25f, 2.5f, -0.5f};
			candidate.LocalTransform.vRotation = {10.f, 20.f, 30.f};
			candidate.LocalTransform.vScale = {1.1f, 1.2f, 1.3f};
			require(catalog.Stage_UpdateBossValtanBinding(candidate, status), "valid V2 full-detail edit was rejected");

			const auto staged = catalog.Get_Snapshot();

			require(
				staged && staged != baseline && catalog.Has_BossValtanBindingDraft(),
				"V2 detail edit did not stage one new dirty snapshot");
			string baselineBytes, candidateBytes, readSetBytes;
			uint64_t revision = 0u;
			bool dirty = false;

			require(
				catalog.Prepare_BossValtanBindingDraftSave(
					baselineBytes,
					candidateBytes,
					readSetBytes,
					revision,
					dirty,
					status) &&
					dirty,
				"valid V2 detail edit did not enter the existing Save preparation");
			vector<Client::EFFECT_V2_BINDING> reopened;

			require(
				Client::CEffectV2Document::Parse_Bindings(candidateBytes, "BOSS_VALTAN", reopened, status),
				"prepared V2 detail bytes did not reopen with the Product parser");
			bool foundEditedRow = false;

			for (const auto& row : reopened)
			{
				if (row.strBindingId == sourceId)
				{
					foundEditedRow = row.strAnchorSlotId == "root" &&
									 row.eRotationBasis == Client::EFFECT_V2_ROTATION_BASIS::WORLD &&
									 row.LocalTransform.vTranslation.x == 1.25f &&
									 row.LocalTransform.vRotation.z == 30.f && row.LocalTransform.vScale.y == 1.2f;
				}
			}

			require(foundEditedRow, "V2 detail Save lost typed anchor/transform or stable identity");

			const auto invalidations = g_EffectV2CatalogInvalidations;
			auto invalid = candidate;
			invalid.strAnchorSlotId.clear();
			require(
				!catalog.Stage_UpdateBossValtanBinding(invalid, status) && catalog.Get_Snapshot() == staged,
				"invalid V2 anchor replaced the previous snapshot");
			invalid = candidate;
			invalid.eClockBasis = Client::EFFECT_V2_CLOCK_BASIS::END;
			require(
				!catalog.Stage_UpdateBossValtanBinding(invalid, status) && catalog.Get_Snapshot() == staged,
				"invalid V2 clock replaced the previous snapshot");
			invalid = candidate;
			invalid.strStageId = "FOREIGN_STAGE";
			require(
				!catalog.Stage_UpdateBossValtanBinding(invalid, status) && catalog.Get_Snapshot() == staged,
				"V2 detail changed its immutable owning Stage");
			require(
				!catalog.Accept_BossValtanBindingDraftSave(revision + 1u, candidateBytes, status) &&
					catalog.Get_Snapshot() == staged && catalog.Has_BossValtanBindingDraft(),
				"stale V2 Save receipt discarded the pending draft");
			require(
				!catalog.Accept_BossValtanBindingDraftSave(revision, candidateBytes, status) &&
					catalog.Get_Snapshot() == staged && catalog.Has_BossValtanBindingDraft(),
				"uncommitted V2 Save bytes were acknowledged as a disk commit");
			require(
				g_EffectV2CatalogInvalidations == invalidations,
				"rejected V2 mutation or Save receipt invalidated runtime caches");
			require(
				catalog.Discard_BossValtanBindingDraftAndReload(status) && !catalog.Has_BossValtanBindingDraft(),
				"V2 CPU fixture could not discard its memory-only edit");
		}
	}

	cout << "ValtanPresentationGenerationAdmissionContractTests: " << (0 == failures ? "PASS" : "FAIL")
		 << " (Pattern Sound remains an independent typed receipt)\n";

	return failures;
}
