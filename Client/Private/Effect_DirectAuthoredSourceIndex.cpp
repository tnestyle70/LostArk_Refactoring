#include "EffectAuthoringPaths.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "Effect_DirectAuthoredSourceIndex.h"
#include "DataJson.h"
#include "Loading_EffectCatalogParser.h"
#include "ProjectDataRoot.h"
#include <cctype>
#include <cwchar>

#pragma comment(lib, "bcrypt.lib")

// 대표 호출 위치 · CEffectDirectAuthoredSourceIndex::Build
// Path 경로를 바이너리 스트림 Input으로 열어 읽는다. 읽은 데이터를 strOutText에 기록한다. Buffer의 str 결과를 strOutText에 기록한다.
static bool_t Read_TextFile(const std::filesystem::path& Path, string& strOutText, string& strOutStatus)
{
	strOutText.clear();
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		strOutStatus = "Could not open EffectCatalog.json: " + Path.string();
		return false;
	}

	ostringstream Buffer;
	Buffer << Input.rdbuf();

	if (!Input.good() && !Input.eof())
	{
		strOutStatus = "Could not read EffectCatalog.json: " + Path.string();
		return false;
	}

	strOutText = Buffer.str();

	return true;
}

// 호출 위치 · CEffectDirectAuthoredSourceIndex::Build (Path에 Entry.SourceDocumentPath 전달)
// Path 경로를 바이너리 스트림 Input으로 열어 읽는다.
static bool_t Read_BoundedBinaryFile(
	const std::filesystem::path& Path, const std::uintmax_t iMaximumBytes, string& strOutBytes, string& strOutStatus)
{
	strOutBytes.clear();
	error_code Error;
	const std::uintmax_t iFileSize = std::filesystem::file_size(Path, Error);

	if (Path.empty() || Error || 0u == iFileSize || iFileSize > iMaximumBytes)
	{
		strOutStatus = "Registry-bound test source is missing, empty, or too large: " + Path.string();
		return false;
	}

	ifstream Input(Path, std::ios::binary);

	if (!Input)
	{
		strOutStatus = "Could not open registry-bound test source: " + Path.string();
		return false;
	}

	strOutBytes.assign(std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>());

	// 판단 1. 처음 조회한 바이트 수와 실제 읽은 바이트 수가 같아야 한다. 읽는 동안 바뀐 파일이나 중간까지만 읽힌 파일을 완전한 인덱스로 받지 않는다.
	if (strOutBytes.size() != iFileSize)
	{
		strOutBytes.clear();
		strOutStatus = "Could not read complete registry-bound test source: " + Path.string();
		return false;
	}

	strOutStatus.clear();

	return true;
}

// 호출 위치 · CEffectDirectAuthoredSourceIndex::Build (eOutClass에 Entry.eCharacterClass 전달)
// Owner.eClass 값을 eOutClass에 대응시켜 기록한다.
static bool_t Try_ParsePlayerOwner(
	const string_view strAssetId, CHARACTER_CLASS_ID& eOutClass, LostArk::Shared::SKILL_ID& iOutSkillId)
{
	// Try_ParsePlayerOwner의 Prefixes 표에서 한 행을 구성한다. Prefix, eClass를 같은 행에서 읽는다.
	struct OWNER_PREFIX final
	{
		string_view Prefix;
		CHARACTER_CLASS_ID eClass = CHARACTER_CLASS_ID::END;
	};
	static constexpr array<OWNER_PREFIX, 7u> Prefixes = {
		OWNER_PREFIX{"effect.artist.skill.", CHARACTER_CLASS_ID::ARTIST},
		OWNER_PREFIX{"effect.dimensionmaster.skill.", CHARACTER_CLASS_ID::DIMENSIONMASTER},
		OWNER_PREFIX{"effect.gunslinger.skill.", CHARACTER_CLASS_ID::GUNSLINGER},
		OWNER_PREFIX{"effect.lancemaster.skill.", CHARACTER_CLASS_ID::LANCE_MASTER},
		OWNER_PREFIX{"effect.slayer.skill.", CHARACTER_CLASS_ID::SLAYER},
		OWNER_PREFIX{"effect.warlord.skill.", CHARACTER_CLASS_ID::WARLORD},
		OWNER_PREFIX{"effect.guardianknight.skill.", CHARACTER_CLASS_ID::GUARDIANKNIGHT}};

	for (const OWNER_PREFIX& Owner : Prefixes)
	{
		if (!strAssetId.starts_with(Owner.Prefix))
		{
			continue;
		}

		const string_view Tail = strAssetId.substr(Owner.Prefix.size());
		const size_t iSkillEnd = Tail.find('.');
		const string_view SkillToken = Tail.substr(0u, iSkillEnd);

		// 판단 1. SkillToken에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
		if (SkillToken.empty())
		{
			return false;
		}

		uint32_t iSkillId = 0u;

		for (const char Character : SkillToken)
		{
			if (Character < '0' || Character > '9')
			{
				return false;
			}

			const uint32_t iDigit = static_cast<uint32_t>(Character - '0');

			if (iSkillId > ((numeric_limits<uint32_t>::max)() - iDigit) / 10u)
			{
				return false;
			}

			iSkillId = iSkillId * 10u + iDigit;
		}

		if (0u == iSkillId)
		{
			return false;
		}

		eOutClass = Owner.eClass;
		iOutSkillId = static_cast<LostArk::Shared::SKILL_ID>(iSkillId);
		return true;
	}

	return false;
}

// 대표 호출 위치 · CEffectDirectAuthoredSourceIndex::Build
// AssetId의 값을 출력 참조 strOutAssetId로 옮긴다.
static bool_t Try_DeriveAssetId(const std::filesystem::path& Path, string& strOutAssetId)
{
	constexpr string_view EffectSuffix = ".effect.json";
	const string Name = Path.filename().string();

	if (!Name.ends_with(EffectSuffix))
	{
		return false;
	}

	const auto parent = Path.parent_path();
	const bool registeredRoot =
		Path.is_absolute() && parent.filename() == "Authored" && parent.parent_path().filename() == "Effects";

	// 판단 1. 등록된 루트에서는 파일 이름과 저장 자산 ID가 다를 수 있어 인덱스에서 ID를 확인한다. 파일명에서 유도한 값도 길이와 형식을 검증한 뒤 쓴다.
	string AssetId = registeredRoot ? Client::CEffectAuthoringPaths::Get_AssetId(Path)
									: Name.substr(0u, Name.size() - EffectSuffix.size());

	if (AssetId.empty() || AssetId.size() > 128u ||
		!std::all_of(
			AssetId.begin(),
			AssetId.end(),
			[](const char Character)
			{
				const unsigned char Value = static_cast<unsigned char>(Character);

				return 0 != std::isalnum(Value) || Character == '_' || Character == '-' || Character == '.';
			}))
	{
		return false;
	}

	strOutAssetId = std::move(AssetId);

	return true;
}

// 호출 위치 · Is_StrictDescendant
// 경로 성분의 네이티브 문자열을 비교한다. Windows에서는 대소문자를 구분하지 않고 다른 환경에서는 문자열이 정확히 같은지 검사한다.
static bool_t PathComponentEquals(const std::filesystem::path& Left, const std::filesystem::path& Right)
{
	const wstring LeftText = Left.native();
	const wstring RightText = Right.native();
#if defined(_WIN32)
	return 0 == _wcsicmp(LeftText.c_str(), RightText.c_str());
#else
	return LeftText == RightText;
#endif
}

// 대표 호출 위치 · CEffectDirectAuthoredSourceIndex::Build
// 경로 구성요소가 루트와 모두 일치하고 후보에 하위 요소가 더 있는지 검사해 엄격한 하위 경로인지 판정한다.
static bool_t Is_StrictDescendant(const std::filesystem::path& Root, const std::filesystem::path& Candidate)
{
	auto RootIterator = Root.begin();
	auto CandidateIterator = Candidate.begin();

	// 판단 1. 순회 중 조건을 만족한 항목은 false로 반환한다. 항목을 찾지 못했을 때 호출자가 받는 값은 CandidateIterator !=
	// Candidate.end()이다.
	for (; RootIterator != Root.end(); ++RootIterator, ++CandidateIterator)
	{
		if (CandidateIterator == Candidate.end() || !PathComponentEquals(*RootIterator, *CandidateIterator))
		{
			return false;
		}
	}

	return CandidateIterator != Candidate.end();
}

// 대표 호출 위치 · CEffectDirectAuthoredSourceIndex::Validate_RegistryBoundTestCatalogProvenanceFresh (Value에 Expected.strSourceDocumentRawSha256 전달)
// SHA-256 문자열이 64자리인지 확인하고 각 문자가 허용된 16진수 표기인지 검사한다.
static bool_t Is_LowerHexSha256(const string_view Value)
{
	return Value.size() == 64u && std::all_of(
									  Value.begin(),
									  Value.end(),
									  [](const char Character)
									  {
										  return (Character >= '0' && Character <= '9') ||
												 (Character >= 'a' && Character <= 'f');
									  });
}

// 호출 위치 · CEffectDirectAuthoredSourceIndex::Build
static string Compute_Sha256Hex(const string_view Value)
{
	BCRYPT_ALG_HANDLE Algorithm = nullptr;
	BCRYPT_HASH_HANDLE Hash = nullptr;
	DWORD iObjectSize = 0u;
	DWORD iResultSize = 0u;
	vector<uint8_t> Object;
	array<uint8_t, 32u> Digest{};
	bool_t bSuccess = false;

	// 판단 1. 입력 바이트를 Windows 암호 공급자에 넘겨 SHA-256 값을 누적한다. BCryptFinishHash로 최종 다이제스트를 얻는다.
	if (Value.size() <= (numeric_limits<ULONG>::max)() &&
		BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) >= 0 &&
		BCryptGetProperty(
			Algorithm,
			BCRYPT_OBJECT_LENGTH,
			reinterpret_cast<PUCHAR>(&iObjectSize),
			sizeof(iObjectSize),
			&iResultSize,
			0u) >= 0)
	{
		Object.resize(iObjectSize);
		bSuccess = BCryptCreateHash(Algorithm, &Hash, Object.data(), iObjectSize, nullptr, 0u, 0u) >= 0 &&
				   BCryptHashData(
					   Hash,
					   reinterpret_cast<PUCHAR>(const_cast<char*>(Value.data())),
					   static_cast<ULONG>(Value.size()),
					   0u) >= 0 &&
				   BCryptFinishHash(Hash, Digest.data(), static_cast<ULONG>(Digest.size()), 0u) >= 0;
	}

	if (nullptr != Hash)
	{
		BCryptDestroyHash(Hash);
	}

	if (nullptr != Algorithm)
	{
		BCryptCloseAlgorithmProvider(Algorithm, 0u);
	}

	if (!bSuccess)
	{
		return {};
	}

	ostringstream Output;
	Output << std::hex << std::setfill('0');

	for (const uint8_t Byte : Digest)
	{
		Output << std::setw(2) << static_cast<uint32_t>(Byte);
	}

	return Output.str();
}

// 대표 호출 위치 · CEffectDirectAuthoredSourceIndex::Build (ExpectedPath에 File.Path 전달)
// 해당 검증에서 처리를 중단할 때 strOutStatus에 “Registry-bound test catalog authoringPath/Effect ID changed.”를 기록하고 해당 요청을 종료한다.
static bool_t Try_ResolveCatalogAuthoredPath(
	const std::filesystem::path& AuthoredRoot,
	const string_view strAuthoringPath,
	const string_view strExpectedAssetId,
	const std::filesystem::path& ExpectedPath,
	string& strOutStatus)
{
	if (strAuthoringPath.empty() || strAuthoringPath.find('\\') != string_view::npos ||
		strAuthoringPath.find(':') != string_view::npos || strAuthoringPath.starts_with('/') ||
		strAuthoringPath.ends_with('/') || strAuthoringPath.find("//") != string_view::npos)
	{
		strOutStatus = "Registry-bound test catalog authoringPath is unsafe.";
		return false;
	}

	const std::filesystem::path RelativePath{string(strAuthoringPath)};
	vector<string> Components;

	// 판단 1. Components에 넣을 값은 RelativePath의 각 항목에서 가져온다.
	for (const std::filesystem::path& Component : RelativePath)
	{
		const string Token = Component.generic_string();

		if (Token.empty() || Token == "." || Token == "..")
		{
			Components.clear();
			break;
		}

		Components.push_back(Token);
	}

	string strDerivedAssetId;

	if (RelativePath.empty() || RelativePath.is_absolute() || RelativePath.has_root_path() ||
		RelativePath.generic_string() != string(strAuthoringPath) || Components.size() < 3u ||
		Components[0] != "Effects" || Components[1] != "Authored" ||
		!Try_DeriveAssetId(RelativePath, strDerivedAssetId) || strDerivedAssetId != strExpectedAssetId)
	{
		strOutStatus = "Registry-bound test catalog authoringPath/Effect ID changed.";
		return false;
	}

	error_code Error;
	const std::filesystem::path CanonicalAuthoredRoot = std::filesystem::weakly_canonical(AuthoredRoot, Error);

	if (Error || CanonicalAuthoredRoot.empty())
	{
		strOutStatus = "Registry-bound test Authored root is unavailable.";
		return false;
	}

	std::filesystem::path ResolvedPath = CanonicalAuthoredRoot;

	for (size_t iComponent = 2u; iComponent < Components.size(); ++iComponent)
	{
		ResolvedPath /= Components[iComponent];
	}

	Error.clear();
	ResolvedPath = Client::CEffectAuthoringPaths::Resolve(ResolvedPath);

	// 판단 2. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (ResolvedPath.empty())
	{
		strOutStatus = "Invalid Effect authoring path index.";
		return false;
	}

	ResolvedPath = std::filesystem::weakly_canonical(ResolvedPath, Error);

	if (Error || ResolvedPath.empty() || !Is_StrictDescendant(CanonicalAuthoredRoot, ResolvedPath) ||
		!std::filesystem::is_regular_file(ResolvedPath, Error) || Error)
	{
		strOutStatus = "Registry-bound test catalog authoringPath no longer resolves to an admitted file.";
		return false;
	}

	Error.clear();

	const std::filesystem::path CanonicalExpectedPath = std::filesystem::weakly_canonical(ExpectedPath, Error);

	if (Error || CanonicalExpectedPath.empty())
	{
		strOutStatus = "Registry-bound test expected document path is unavailable.";
		return false;
	}

	Error.clear();

	if (!std::filesystem::equivalent(ResolvedPath, CanonicalExpectedPath, Error) || Error)
	{
		strOutStatus = "Registry-bound test catalog authoringPath changed after open.";
		return false;
	}

	return true;
}

NS_BEGIN(Client)
// 효과 도구와 검증 하네스가 같은 저작 카탈로그를 연다. 새 파일의 파싱·해시 오류는 해당 reader가 보고한다.
std::filesystem::path CEffectDirectAuthoredSourceIndex::Resolve_TestCatalogPath()
{
	const std::filesystem::path directory = CProjectDataRoot::Resolve(L"Effects");

	if (directory.empty())
	{
		return {};
	}

	const std::filesystem::path currentName = L"EffectTestCatalog.json";
	const std::filesystem::path legacyName = L"EffectAuditionCatalog.json";
	error_code error;
	const auto currentStatus = std::filesystem::symlink_status(directory / currentName, error);

	if (currentStatus.type() == std::filesystem::file_type::not_found &&
		std::filesystem::exists(std::filesystem::symlink_status(directory / legacyName, error)))
	{
		return CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / legacyName);
	}

	return CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / currentName);
}

// Row에서 "effectAssetId" 필드를 찾아 스키마 조건을 검사한다.
bool CEffectDirectAuthoredSourceIndex::Validate_RegistryBoundTestCatalogProvenanceFresh(
	const std::filesystem::path& ProductCatalogPath,
	const std::filesystem::path& TestCatalogPath,
	const std::filesystem::path& AuthoredRoot,
	const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Expected,
	string& strOutStatus)
{
	strOutStatus.clear();

	if (ProductCatalogPath.empty() || TestCatalogPath.empty() || AuthoredRoot.empty() ||
		!Expected.bRegistryBoundTestOnly || Expected.strEffectAssetId.empty() || Expected.Path.empty() ||
		Expected.strSourceEffectAssetId.empty() || Expected.SourceDocumentPath.empty() ||
		!Is_LowerHexSha256(Expected.strSourceDocumentRawSha256) ||
		Expected.strEffectAssetId == Expected.strSourceEffectAssetId)
	{
		strOutStatus = "Registry-bound test open-time provenance is incomplete.";
		return false;
	}

	const auto ReadCatalog = [&strOutStatus](
								 const std::filesystem::path& Path,
								 const string_view strLabel,
								 DATA_JSON_VALUE& OutRoot,
								 const DATA_JSON_VALUE*& pOutEffects)
	{
		error_code FileError;
		const std::uintmax_t iCatalogBytes = std::filesystem::file_size(Path, FileError);

		if (FileError || 0u == iCatalogBytes || iCatalogBytes > 16u * 1024u * 1024u)
		{
			strOutStatus = string(strLabel) + " is missing, empty, or too large for live test validation.";
			return false;
		}

		string Text;
		string Error;

		// 판단 1. CDataJson::Parse도 Text를 사용하므로 먼저 Read_TextFile의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Read_TextFile(Path, Text, Error))
		{
			strOutStatus = Error;
			return false;
		}

		DATA_JSON_PARSE_LIMITS Limits;
		Limits.iMaximumBytes = 16u * 1024u * 1024u;
		Limits.iMaximumDepth = 16u;
		Limits.iMaximumValues = 100'000u;

		if (!CDataJson::Parse(Text, OutRoot, Error, Limits))
		{
			strOutStatus = string(strLabel) + " changed to an invalid root during test: " + Error;
			return false;
		}

		pOutEffects =
			Client::EffectCatalogSource::CEffectCatalogParser::Read_Entries(OutRoot, strLabel == "EffectCatalog.json");

		if (!pOutEffects)
		{
			strOutStatus = string(strLabel) + " version/effects changed during test.";
			return false;
		}

		return true;
	};
	DATA_JSON_VALUE ProductRoot;
	DATA_JSON_VALUE TestRoot;
	const DATA_JSON_VALUE* pProductEffects = nullptr;
	const DATA_JSON_VALUE* pTestEffects = nullptr;

	if (!ReadCatalog(ProductCatalogPath, "EffectCatalog.json", ProductRoot, pProductEffects) ||
		!ReadCatalog(TestCatalogPath, "EffectTestCatalog.json", TestRoot, pTestEffects))
	{
		return false;
	}

	const DATA_JSON_VALUE* pTestRow = nullptr;
	const DATA_JSON_VALUE* pSourceRow = nullptr;
	size_t iTestRows = 0u;
	size_t iSourceRows = 0u;

	for (const DATA_JSON_VALUE& Row : pTestEffects->Get_Array())
	{
		// 판단 2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!Row.Is_Object())
		{
			continue;
		}

		const DATA_JSON_VALUE* pAssetId = Row.Find("effectAssetId");

		// 판단 3. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pAssetId의 JSON 형식을 먼저 확인한다.
		if (nullptr == pAssetId || !pAssetId->Is_String())
		{
			continue;
		}

		if (pAssetId->Get_String() == Expected.strEffectAssetId)
		{
			pTestRow = &Row;
			++iTestRows;
		}
	}

	for (const DATA_JSON_VALUE& Row : pProductEffects->Get_Array())
	{
		if (!Row.Is_Object())
		{
			continue;
		}

		const DATA_JSON_VALUE* pAssetId = Row.Find("effectAssetId");

		if (nullptr == pAssetId || !pAssetId->Is_String())
		{
			continue;
		}

		if (pAssetId->Get_String() == Expected.strSourceEffectAssetId)
		{
			pSourceRow = &Row;
			++iSourceRows;
		}

		if (pAssetId->Get_String() == Expected.strEffectAssetId)
		{
			++iTestRows;
		}
	}

	for (const DATA_JSON_VALUE& Row : pTestEffects->Get_Array())
	{
		if (!Row.Is_Object())
		{
			continue;
		}

		const DATA_JSON_VALUE* pAssetId = Row.Find("effectAssetId");

		if (nullptr != pAssetId && pAssetId->Is_String() && pAssetId->Get_String() == Expected.strSourceEffectAssetId)
		{
			++iSourceRows;
		}
	}

	// 판단 4. pTestRow의 멤버 Get_ObjectInsertionOrder에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (1u != iTestRows || nullptr == pTestRow || 1u != iSourceRows || nullptr == pSourceRow)
	{
		strOutStatus =
			"Registry-bound test row or its ordinary Product source row disappeared, crossed registries, or became ambiguous after open.";
		return false;
	}

	const vector<string>& TestKeys = pTestRow->Get_ObjectInsertionOrder();
	const bool_t bTestShape = TestKeys ==
								  vector<string>{
									  "effectAssetId",
									  "payloadKind",
									  "authoringPath",
									  "runtimeAdmission",
									  "fidelityClass",
									  "sourceEffectAssetId",
									  "sourceDocumentRawSha256"} ||
							  TestKeys == vector<string>{
											  "effectAssetId",
											  "payloadKind",
											  "authoringPath",
											  "screenOverlayPresentationPath",
											  "runtimeAdmission",
											  "fidelityClass",
											  "sourceEffectAssetId",
											  "sourceDocumentRawSha256"};
	const DATA_JSON_VALUE* pPayloadKind = pTestRow->Find("payloadKind");
	const DATA_JSON_VALUE* pAuthoringPath = pTestRow->Find("authoringPath");
	const DATA_JSON_VALUE* pRuntimeAdmission = pTestRow->Find("runtimeAdmission");
	const DATA_JSON_VALUE* pFidelityClass = pTestRow->Find("fidelityClass");
	const DATA_JSON_VALUE* pSourceEffectAssetId = pTestRow->Find("sourceEffectAssetId");
	const DATA_JSON_VALUE* pSourceDocumentRawSha256 = pTestRow->Find("sourceDocumentRawSha256");

	// 판단 4-1. 시청용 시험 행은 정해진 조정 표식과 원본 이펙트 ID·문서 해시를 보존해야 한다.
	// 저작 경로도 해당 자산 경계에서 해석되어야 시험 카탈로그에 넣을 수 있다.
	if (!bTestShape || nullptr == pPayloadKind || !pPayloadKind->Is_String() ||
		pPayloadKind->Get_String() != "DIRECT_AUTHORED_DOCUMENT" || nullptr == pAuthoringPath ||
		!pAuthoringPath->Is_String() || nullptr == pRuntimeAdmission || !pRuntimeAdmission->Is_String() ||
		pRuntimeAdmission->Get_String() != "REGISTRY_BOUND_AUDITION_ONLY" || nullptr == pFidelityClass ||
		!pFidelityClass->Is_String() || pFidelityClass->Get_String() != "PROJECT_TUNED_APPROX" ||
		nullptr == pSourceEffectAssetId || !pSourceEffectAssetId->Is_String() ||
		pSourceEffectAssetId->Get_String() != Expected.strSourceEffectAssetId || nullptr == pSourceDocumentRawSha256 ||
		!pSourceDocumentRawSha256->Is_String() ||
		pSourceDocumentRawSha256->Get_String() != Expected.strSourceDocumentRawSha256 ||
		!Try_ResolveCatalogAuthoredPath(
			AuthoredRoot,
			pAuthoringPath->Get_String(),
			Expected.strEffectAssetId,
			Expected.Path,
			strOutStatus))
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Registry-bound test row was reclassified or retargeted after open.";
		}

		return false;
	}

	const vector<string>& SourceKeys = pSourceRow->Get_ObjectInsertionOrder();
	const bool_t bSourceShape =
		SourceKeys == vector<string>{"effectAssetId", "payloadKind", "authoringPath"} ||
		SourceKeys == vector<string>{"effectAssetId", "payloadKind", "authoringPath", "screenOverlayPresentationPath"};
	const DATA_JSON_VALUE* pSourcePayloadKind = pSourceRow->Find("payloadKind");
	const DATA_JSON_VALUE* pSourceAuthoringPath = pSourceRow->Find("authoringPath");

	if (!bSourceShape || nullptr == pSourcePayloadKind || !pSourcePayloadKind->Is_String() ||
		pSourcePayloadKind->Get_String() != "DIRECT_AUTHORED_DOCUMENT" || nullptr == pSourceAuthoringPath ||
		!pSourceAuthoringPath->Is_String() ||
		!Try_ResolveCatalogAuthoredPath(
			AuthoredRoot,
			pSourceAuthoringPath->Get_String(),
			Expected.strSourceEffectAssetId,
			Expected.SourceDocumentPath,
			strOutStatus))
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Registry-bound test ordinary source row was reclassified or retargeted after open.";
		}

		return false;
	}

	strOutStatus.clear();

	return true;
}

// 호출 위치 · CEffect_Tool::Refresh_DirectAuthoredEditableIndex(Effect_Tool_CatalogPreview.cpp)
// CatalogPath에서 payloadKind, effectAssetId, runtimeAdmission 등의 값을 Staged에 준비한다. 검증에 성공했을 때 완성한 값을 InOutIndex로 옮긴다.
bool CEffectDirectAuthoredSourceIndex::Build(
	const std::filesystem::path& CatalogPath,
	const std::filesystem::path& TestCatalogPath,
	const std::filesystem::path& AuthoredRoot,
	const vector<EFFECT_DIRECT_AUTHORED_SCANNED_FILE>& ScannedFiles,
	const EFFECT_DIRECT_AUTHORED_OWNER_SET& ValidOwners,
	const EFFECT_DIRECT_AUTHORED_BOSS_OWNER_MAP& ValidBossOwners,
	const EFFECT_DIRECT_AUTHORED_BOSS_COMBAT_OBJECT_OWNER_MAP& ValidBossCombatObjectOwners,
	EFFECT_DIRECT_AUTHORED_SOURCE_INDEX& InOutIndex,
	string& strOutStatus)
{
	string Text;
	string TestText;
	string Error;

	if (CatalogPath.empty() || TestCatalogPath.empty() || AuthoredRoot.empty() ||
		!Read_TextFile(CatalogPath, Text, Error) || !Read_TextFile(TestCatalogPath, TestText, Error))
	{
		strOutStatus = CatalogPath.empty() || TestCatalogPath.empty() || AuthoredRoot.empty()
						   ? "Direct authored source index path is empty."
						   : Error;
		return false;
	}

	error_code CanonicalError;
	const std::filesystem::path CanonicalAuthoredRoot = std::filesystem::weakly_canonical(AuthoredRoot, CanonicalError);

	if (CanonicalError || CanonicalAuthoredRoot.empty() ||
		!std::filesystem::is_directory(CanonicalAuthoredRoot, CanonicalError) || CanonicalError)
	{
		strOutStatus = "Direct authored source index could not canonicalize the Authored root.";
		return false;
	}

	DATA_JSON_VALUE Root;
	DATA_JSON_VALUE TestRoot;
	const auto ParseCatalogRoot = [&Error](
									  const string& Raw,
									  const string_view strLabel,
									  DATA_JSON_VALUE& OutRoot,
									  const DATA_JSON_VALUE*& pOutEffects,
									  string& strStatus)
	{
		if (!CDataJson::Parse(Raw, OutRoot, Error) || !OutRoot.Is_Object())
		{
			strStatus = "Could not parse " + string(strLabel) + ": " + Error;
			return false;
		}

		pOutEffects =
			Client::EffectCatalogSource::CEffectCatalogParser::Read_Entries(OutRoot, strLabel == "EffectCatalog.json");

		if (!pOutEffects)
		{
			strStatus = string(strLabel) + " rejected the exact source-index root contract.";
			return false;
		}

		return true;
	};
	const DATA_JSON_VALUE* pEffects = nullptr;
	const DATA_JSON_VALUE* pTestEffects = nullptr;

	// 판단 1. CatalogRows.reserve도 pEffects를 사용하므로 먼저 ParseCatalogRoot의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ParseCatalogRoot(Text, "EffectCatalog.json", Root, pEffects, strOutStatus) ||
		!ParseCatalogRoot(TestText, "EffectTestCatalog.json", TestRoot, pTestEffects, strOutStatus))
	{
		return false;
	}

	// CEffectDirectAuthoredSourceIndex::Build의 CatalogRows에서 pRow, bTestRegistry를 함께 보관한다.
	struct CATALOG_ROW_REF final
	{
		const DATA_JSON_VALUE* pRow = nullptr;
		bool_t bTestRegistry = false;
	};
	vector<CATALOG_ROW_REF> CatalogRows;
	CatalogRows.reserve(pEffects->Get_Array().size() + pTestEffects->Get_Array().size());

	// 판단 2. CatalogRows에 넣을 값은 pEffects->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& Row : pEffects->Get_Array())
	{
		CatalogRows.push_back({&Row, false});
	}

	for (const DATA_JSON_VALUE& Row : pTestEffects->Get_Array())
	{
		CatalogRows.push_back({&Row, true});
	}

	unordered_map<string, const EFFECT_DIRECT_AUTHORED_SCANNED_FILE*> ScannedByAssetId;
	ScannedByAssetId.reserve(ScannedFiles.size());

	for (const EFFECT_DIRECT_AUTHORED_SCANNED_FILE& File : ScannedFiles)
	{
		ScannedByAssetId.try_emplace(File.strEffectAssetId, &File);
	}

	EFFECT_DIRECT_AUTHORED_SOURCE_INDEX Staged;
	Staged.Entries.reserve(CatalogRows.size());
	unordered_set<string> DirectAssetIds;
	DirectAssetIds.reserve(CatalogRows.size());
	unordered_set<string> DuplicateAssetIds;
	DuplicateAssetIds.reserve(CatalogRows.size());
	unordered_set<string> NonTestDirectAssetIds;
	NonTestDirectAssetIds.reserve(pEffects->Get_Array().size());

	for (const CATALOG_ROW_REF& RowRef : CatalogRows)
	{
		if (RowRef.bTestRegistry)
		{
			continue;
		}

		const DATA_JSON_VALUE& CatalogEntry = *RowRef.pRow;

		if (!CatalogEntry.Is_Object())
		{
			continue;
		}

		const DATA_JSON_VALUE* pPayloadKind = CatalogEntry.Find("payloadKind");
		const DATA_JSON_VALUE* pAssetId = CatalogEntry.Find("effectAssetId");

		if (nullptr != pPayloadKind && pPayloadKind->Get_Type() == DATA_JSON_TYPE::STRING &&
			pPayloadKind->Get_String() == "DIRECT_AUTHORED_DOCUMENT" && nullptr != pAssetId &&
			pAssetId->Get_Type() == DATA_JSON_TYPE::STRING && !pAssetId->Get_String().empty() &&
			nullptr == CatalogEntry.Find("runtimeAdmission"))
		{
			NonTestDirectAssetIds.emplace(pAssetId->Get_String());
		}
	}

	const auto RecordUnavailable = [&Staged](string Status)
	{
		++Staged.iUnavailableCount;

		if (Staged.strFirstUnavailable.empty())
		{
			Staged.strFirstUnavailable = std::move(Status);
		}
	};
	const auto RecordOwnerJoinUnavailable = [&Staged](string Status)
	{
		++Staged.iOwnerJoinUnavailableCount;

		if (Staged.strFirstOwnerJoinUnavailable.empty())
		{
			Staged.strFirstOwnerJoinUnavailable = std::move(Status);
		}
	};

	for (const CATALOG_ROW_REF& RowRef : CatalogRows)
	{
		const DATA_JSON_VALUE& CatalogEntry = *RowRef.pRow;

		if (!CatalogEntry.Is_Object())
		{
			RecordUnavailable(
				RowRef.bTestRegistry ? "EffectTestCatalog.json contains a non-object row."
									 : "EffectCatalog.json contains a non-object row.");
			continue;
		}

		const DATA_JSON_VALUE* pPayloadKind = CatalogEntry.Find("payloadKind");

		// 판단 3. pPayloadKind의 멤버 Get_Type에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pPayloadKind)
		{
			continue;
		}

		if (pPayloadKind->Get_Type() != DATA_JSON_TYPE::STRING)
		{
			RecordUnavailable("EffectCatalog.json contains a non-string payloadKind.");
			continue;
		}

		if (pPayloadKind->Get_String() != "DIRECT_AUTHORED_DOCUMENT")
		{
			continue;
		}

		++Staged.iCatalogDirectCount;

		const DATA_JSON_VALUE* pAssetId = CatalogEntry.Find("effectAssetId");
		const DATA_JSON_VALUE* pAuthoringPath = CatalogEntry.Find("authoringPath");
		const DATA_JSON_VALUE* pScreenOverlayPresentationPath = CatalogEntry.Find("screenOverlayPresentationPath");
		const DATA_JSON_VALUE* pRuntimeAdmission = CatalogEntry.Find("runtimeAdmission");
		const DATA_JSON_VALUE* pFidelityClass = CatalogEntry.Find("fidelityClass");
		const DATA_JSON_VALUE* pSourceEffectAssetId = CatalogEntry.Find("sourceEffectAssetId");
		const DATA_JSON_VALUE* pSourceDocumentRawSha256 = CatalogEntry.Find("sourceDocumentRawSha256");
		const bool_t bOptionalScreenOverlayPathValid =
			nullptr == pScreenOverlayPresentationPath ||
			(pScreenOverlayPresentationPath->Get_Type() == DATA_JSON_TYPE::STRING &&
			 !pScreenOverlayPresentationPath->Get_String().empty() &&
			 pScreenOverlayPresentationPath->Get_String().starts_with("Effects/ScreenOverlays/") &&
			 pScreenOverlayPresentationPath->Get_String().ends_with(".screen-overlay.json"));
		const bool_t bOrdinaryShape =
			(CatalogEntry.Get_Object().size() == 3u && nullptr == pScreenOverlayPresentationPath) ||
			(CatalogEntry.Get_Object().size() == 4u && nullptr != pScreenOverlayPresentationPath);
		const bool_t bTestShape =
			((CatalogEntry.Get_Object().size() == 7u && nullptr == pScreenOverlayPresentationPath) ||
			 (CatalogEntry.Get_Object().size() == 8u && nullptr != pScreenOverlayPresentationPath)) &&
			nullptr != pRuntimeAdmission && nullptr != pFidelityClass && nullptr != pSourceEffectAssetId &&
			nullptr != pSourceDocumentRawSha256;
		const bool_t bTestIdentityValid =
			!bTestShape || (pRuntimeAdmission->Get_Type() == DATA_JSON_TYPE::STRING &&
							pRuntimeAdmission->Get_String() == "REGISTRY_BOUND_AUDITION_ONLY" &&
							pFidelityClass->Get_Type() == DATA_JSON_TYPE::STRING &&
							pFidelityClass->Get_String() == "PROJECT_TUNED_APPROX" &&
							pSourceEffectAssetId->Get_Type() == DATA_JSON_TYPE::STRING &&
							!pSourceEffectAssetId->Get_String().empty() &&
							pSourceDocumentRawSha256->Get_Type() == DATA_JSON_TYPE::STRING &&
							Is_LowerHexSha256(pSourceDocumentRawSha256->Get_String()));
		const bool_t bRegistryShapeValid = RowRef.bTestRegistry ? bTestShape : bOrdinaryShape;

		// 판단 4. pAssetId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!bRegistryShapeValid || nullptr == pAssetId || pAssetId->Get_Type() != DATA_JSON_TYPE::STRING ||
			pAssetId->Get_String().empty() || nullptr == pAuthoringPath ||
			pAuthoringPath->Get_Type() != DATA_JSON_TYPE::STRING || pAuthoringPath->Get_String().empty() ||
			!bOptionalScreenOverlayPathValid || !bTestIdentityValid)
		{
			RecordUnavailable(
				RowRef.bTestRegistry ? "EffectTestCatalog.json contains a malformed test row."
									 : "EffectCatalog.json contains a malformed direct-authored row.");
			continue;
		}

		const string strAssetId = pAssetId->Get_String();

		// 판단 5. DirectAssetIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 RecordUnavailable을 호출한다.
		if (!DirectAssetIds.insert(strAssetId).second)
		{
			if (DuplicateAssetIds.emplace(strAssetId).second)
			{
				RecordUnavailable(
					"EffectCatalog.json invalidated the first direct-authored row for duplicate Effect ID: " +
					strAssetId);
			}

			RecordUnavailable("EffectCatalog.json contains duplicate Effect ID: " + strAssetId);
			continue;
		}

		EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY Entry;
		Entry.strEffectAssetId = strAssetId;

		if (bTestShape)
		{
			Entry.bRegistryBoundTestOnly = true;
			Entry.strSourceEffectAssetId = pSourceEffectAssetId->Get_String();
			Entry.strSourceDocumentRawSha256 = pSourceDocumentRawSha256->Get_String();
		}

		if (Try_ParsePlayerOwner(strAssetId, Entry.eCharacterClass, Entry.iSkillId))
		{
			if (ValidOwners.contains(std::make_pair(Entry.eCharacterClass, Entry.iSkillId)))
			{
				Entry.eOwnerKind = EFFECT_DIRECT_AUTHORED_OWNER_KIND::PLAYER_SKILL;
			}
			else
			{
				RecordOwnerJoinUnavailable("direct authored Effect ID has no PlayerSkills owner: " + strAssetId);
			}
		}
		else
		{
			const auto BossOwner = ValidBossOwners.find(strAssetId);
			const auto CombatObjectOwner = ValidBossCombatObjectOwners.find(strAssetId);
			const bool_t hasBossPatternOwner = ValidBossOwners.end() != BossOwner;
			const bool_t hasBossCombatObjectOwner = ValidBossCombatObjectOwners.end() != CombatObjectOwner;

			if (hasBossPatternOwner && hasBossCombatObjectOwner)
			{
				RecordOwnerJoinUnavailable(
					"direct authored Effect ID has ambiguous boss-pattern and boss-combat-object owners: " +
					strAssetId);
			}
			else if (
				hasBossPatternOwner && !BossOwner->second.strOwnerArchetypeId.empty() &&
				!BossOwner->second.strPatternId.empty() && !BossOwner->second.strStageId.empty() &&
				!BossOwner->second.strActionId.empty())
			{
				Entry.eOwnerKind = EFFECT_DIRECT_AUTHORED_OWNER_KIND::BOSS_PATTERN;
				Entry.strOwnerArchetypeId = BossOwner->second.strOwnerArchetypeId;
				Entry.strPatternId = BossOwner->second.strPatternId;
				Entry.strStageId = BossOwner->second.strStageId;
				Entry.strActionId = BossOwner->second.strActionId;
			}
			else if (
				hasBossCombatObjectOwner && !CombatObjectOwner->second.strOwnerArchetypeId.empty() &&
				!CombatObjectOwner->second.strCombatObjectArchetypeId.empty() &&
				!CombatObjectOwner->second.strClientVisualId.empty())
			{
				Entry.eOwnerKind = EFFECT_DIRECT_AUTHORED_OWNER_KIND::BOSS_COMBAT_OBJECT;
				Entry.strOwnerArchetypeId = CombatObjectOwner->second.strOwnerArchetypeId;
				Entry.strCombatObjectArchetypeId = CombatObjectOwner->second.strCombatObjectArchetypeId;
				Entry.strClientVisualId = CombatObjectOwner->second.strClientVisualId;
			}
			else
			{
				RecordOwnerJoinUnavailable(
					"direct authored Effect ID has no stable player-skill, boss-pattern, or boss-combat-object owner: " +
					strAssetId);
			}
		}

		if (bTestShape && EFFECT_DIRECT_AUTHORED_OWNER_KIND::END != Entry.eOwnerKind)
		{
			const string& strSourceEffectAssetId = pSourceEffectAssetId->Get_String();
			bool_t bSameOwner =
				strSourceEffectAssetId != strAssetId && NonTestDirectAssetIds.contains(strSourceEffectAssetId);

			if (bSameOwner && Entry.eOwnerKind == EFFECT_DIRECT_AUTHORED_OWNER_KIND::PLAYER_SKILL)
			{
				CHARACTER_CLASS_ID eSourceClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
				LostArk::Shared::SKILL_ID iSourceSkillId = LostArk::Shared::INVALID_SKILL_ID;
				bSameOwner = Try_ParsePlayerOwner(strSourceEffectAssetId, eSourceClass, iSourceSkillId) &&
							 eSourceClass == Entry.eCharacterClass && iSourceSkillId == Entry.iSkillId;
			}
			else if (bSameOwner && Entry.eOwnerKind == EFFECT_DIRECT_AUTHORED_OWNER_KIND::BOSS_PATTERN)
			{
				const auto SourceOwner = ValidBossOwners.find(strSourceEffectAssetId);
				bSameOwner = SourceOwner != ValidBossOwners.end() &&
							 SourceOwner->second.strOwnerArchetypeId == Entry.strOwnerArchetypeId &&
							 SourceOwner->second.strPatternId == Entry.strPatternId &&
							 SourceOwner->second.strStageId == Entry.strStageId &&
							 SourceOwner->second.strActionId == Entry.strActionId;
			}
			else if (bSameOwner && Entry.eOwnerKind == EFFECT_DIRECT_AUTHORED_OWNER_KIND::BOSS_COMBAT_OBJECT)
			{
				const auto SourceOwner = ValidBossCombatObjectOwners.find(strSourceEffectAssetId);
				bSameOwner = SourceOwner != ValidBossCombatObjectOwners.end() &&
							 SourceOwner->second.strOwnerArchetypeId == Entry.strOwnerArchetypeId &&
							 SourceOwner->second.strCombatObjectArchetypeId == Entry.strCombatObjectArchetypeId &&
							 SourceOwner->second.strClientVisualId == Entry.strClientVisualId;
			}

			if (!bSameOwner)
			{
				RecordOwnerJoinUnavailable("registry-bound test source owner mismatch: " + strAssetId);
				Entry.eOwnerKind = EFFECT_DIRECT_AUTHORED_OWNER_KIND::END;
				Entry.strOwnerArchetypeId.clear();
				Entry.strPatternId.clear();
				Entry.strStageId.clear();
				Entry.strActionId.clear();
				Entry.strCombatObjectArchetypeId.clear();
				Entry.strClientVisualId.clear();
			}
		}

		const string strAuthoringPath = pAuthoringPath->Get_String();

		if (strAuthoringPath.find('\\') != string::npos || strAuthoringPath.find(':') != string::npos ||
			strAuthoringPath.starts_with('/') || strAuthoringPath.ends_with('/') ||
			strAuthoringPath.find("//") != string::npos)
		{
			RecordUnavailable("unsafe direct authoringPath: " + strAuthoringPath);
			continue;
		}

		const std::filesystem::path RelativePath(strAuthoringPath);

		if (RelativePath.empty() || RelativePath.is_absolute() || RelativePath.has_root_path() ||
			RelativePath.generic_string() != strAuthoringPath)
		{
			RecordUnavailable("noncanonical direct authoringPath: " + strAuthoringPath);
			continue;
		}

		vector<string> Components;

		for (const std::filesystem::path& Component : RelativePath)
		{
			const string Token = Component.generic_string();

			if (Token.empty() || Token == "." || Token == "..")
			{
				Components.clear();
				break;
			}

			Components.push_back(Token);
		}

		string strDerivedAssetId;

		// 판단 6. strDerivedAssetId와 strAssetId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (Components.size() < 3u || Components[0] != "Effects" || Components[1] != "Authored" ||
			!Try_DeriveAssetId(RelativePath, strDerivedAssetId) ||
			(Entry.bRegistryBoundTestOnly && strDerivedAssetId != strAssetId))
		{
			RecordUnavailable("direct authoringPath/Effect ID mismatch: " + strAssetId);
			continue;
		}

		std::filesystem::path ExpectedPath = CanonicalAuthoredRoot;

		for (size_t iComponent = 2u; iComponent < Components.size(); ++iComponent)
		{
			ExpectedPath /= Components[iComponent];
		}

		error_code FileError;
		FileError.clear();
		ExpectedPath = Client::CEffectAuthoringPaths::Resolve(ExpectedPath);

		// 판단 7. 빈 경로로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (ExpectedPath.empty())
		{
			RecordUnavailable("Invalid authoring path index for " + strAssetId);
			continue;
		}

		ExpectedPath = std::filesystem::weakly_canonical(ExpectedPath, FileError);

		if (FileError || ExpectedPath.empty() || !Is_StrictDescendant(CanonicalAuthoredRoot, ExpectedPath) ||
			!std::filesystem::is_regular_file(ExpectedPath, FileError) || FileError)
		{
			RecordUnavailable("direct authoringPath escaped Data/Effects/Authored: " + strAssetId);
			continue;
		}

		const auto Scanned = ScannedByAssetId.find(strAssetId);

		// 판단 8. ScannedByAssetId의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 RecordUnavailable을 호출한다.
		if (Scanned == ScannedByAssetId.end())
		{
			RecordUnavailable("direct authored file is absent from the Authored scan: " + strAssetId);
			continue;
		}

		FileError.clear();

		if (!std::filesystem::equivalent(ExpectedPath, Scanned->second->Path, FileError) || FileError)
		{
			RecordUnavailable("direct authoringPath disagrees with the Authored scan: " + strAssetId);
			continue;
		}

		Entry.LastWriteTime = std::filesystem::last_write_time(ExpectedPath, FileError);

		if (FileError)
		{
			RecordUnavailable("direct authored timestamp is unavailable: " + strAssetId);
			continue;
		}

		Entry.iFileSize = static_cast<uint64_t>(std::filesystem::file_size(ExpectedPath, FileError));

		if (FileError)
		{
			RecordUnavailable("direct authored file size is unavailable: " + strAssetId);
			continue;
		}

		Entry.Path = ExpectedPath;
		Staged.Entries.push_back(std::move(Entry));
	}

	std::erase_if(
		Staged.Entries,
		[&DuplicateAssetIds](const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Entry)
		{
			return DuplicateAssetIds.contains(Entry.strEffectAssetId);
		});
	unordered_map<string, std::filesystem::path> OrdinarySourcePaths;
	OrdinarySourcePaths.reserve(Staged.Entries.size());

	for (const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Entry : Staged.Entries)
	{
		if (!Entry.bRegistryBoundTestOnly)
		{
			OrdinarySourcePaths.emplace(Entry.strEffectAssetId, Entry.Path);
		}
	}

	for (EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Entry : Staged.Entries)
	{
		if (!Entry.bRegistryBoundTestOnly)
		{
			continue;
		}

		const auto Source = OrdinarySourcePaths.find(Entry.strSourceEffectAssetId);
		string SourceBytes;
		string FreshnessStatus;

		if (Source == OrdinarySourcePaths.end())
		{
			Entry.bTestSourceFreshnessValid = false;
			RecordUnavailable("registry-bound test source is not an admitted ordinary row: " + Entry.strEffectAssetId);
			continue;
		}

		Entry.SourceDocumentPath = Source->second;

		if (!Read_BoundedBinaryFile(Entry.SourceDocumentPath, 64u * 1024u * 1024u, SourceBytes, FreshnessStatus) ||
			Compute_Sha256Hex(SourceBytes) != Entry.strSourceDocumentRawSha256)
		{
			Entry.bTestSourceFreshnessValid = false;
			RecordUnavailable("registry-bound test source hash is stale: " + Entry.strEffectAssetId);
		}
	}

	// Local recovery copies are editor documents, not new Product catalog rows.
	// Resolve only an exact sibling ID of an already admitted ordinary skill.
	// Add these after test source validation so they cannot satisfy a pin.
	unordered_set<string> RegisteredAssetIds;

	for (const CATALOG_ROW_REF& RowRef : CatalogRows)
	{
		const DATA_JSON_VALUE* pId = RowRef.pRow->Find("effectAssetId");

		// 판단 9. pId의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
		if (nullptr != pId && pId->Is_String())
		{
			RegisteredAssetIds.insert(pId->Get_String());
		}
	}

	unordered_set<string> ObservedRecoveryIds;

	for (const EFFECT_DIRECT_AUTHORED_SCANNED_FILE& File : ScannedFiles)
	{
		const string& strAssetId = File.strEffectAssetId;

		// Match the longer suffix first so both copies join the same Product.
		const string_view RecoverySuffix = strAssetId.ends_with(".tuning.restore") ? ".tuning.restore"
										   : strAssetId.ends_with(".full.restore") ? ".full.restore"
																				   : ".restore";

		if (!strAssetId.ends_with(RecoverySuffix) || RegisteredAssetIds.contains(strAssetId) ||
			!ObservedRecoveryIds.insert(strAssetId).second)
		{
			continue;
		}

		const auto iMatchingFiles = std::count_if(
			ScannedFiles.begin(),
			ScannedFiles.end(),
			[&strAssetId](const EFFECT_DIRECT_AUTHORED_SCANNED_FILE& Other)
			{
				return Other.strEffectAssetId == strAssetId;
			});
		string strDerivedAssetId;

		if (iMatchingFiles != 1 || !Try_DeriveAssetId(File.Path, strDerivedAssetId) || strDerivedAssetId != strAssetId)
		{
			RecordUnavailable("Editor-only recovery has an ambiguous or mismatched scanned ID: " + strAssetId);
			continue;
		}

		const string strStem = strAssetId.substr(0u, strAssetId.size() - RecoverySuffix.size());

		// A promoted recovery (for example a split BA stage) owns its comparison
		// copies. Otherwise keep the exact original unified sibling.
		const string strPromotedRecoveryId = strStem + ".restore";
		const string strSourceId =
			RegisteredAssetIds.contains(strPromotedRecoveryId) ? strPromotedRecoveryId : strStem + ".unified";
		const auto Source = std::find_if(
			Staged.Entries.begin(),
			Staged.Entries.end(),
			[&strSourceId](const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Entry)
			{
				return Entry.strEffectAssetId == strSourceId && !Entry.bRegistryBoundTestOnly &&
					   Entry.eOwnerKind == EFFECT_DIRECT_AUTHORED_OWNER_KIND::PLAYER_SKILL;
			});

		if (Source == Staged.Entries.end())
		{
			RecordUnavailable("Editor-only recovery has no admitted ordinary player source: " + strAssetId);
			continue;
		}

		string PathStatus;

		if (!Try_ResolveCatalogAuthoredPath(
				CanonicalAuthoredRoot,
				"Effects/Authored/" + strAssetId + ".effect.json",
				strAssetId,
				File.Path,
				PathStatus))
		{
			RecordUnavailable("Editor-only recovery path disagrees with its canonical Authored scan: " + strAssetId);
			continue;
		}

		error_code FileError;
		EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY Entry;
		Entry.Path = std::filesystem::weakly_canonical(File.Path, FileError);

		if (FileError)
		{
			RecordUnavailable("Editor-only recovery path became unavailable: " + strAssetId);
			continue;
		}

		Entry.LastWriteTime = std::filesystem::last_write_time(Entry.Path, FileError);

		if (FileError)
		{
			RecordUnavailable("Editor-only recovery timestamp is unavailable: " + strAssetId);
			continue;
		}

		Entry.iFileSize = static_cast<uint64_t>(std::filesystem::file_size(Entry.Path, FileError));

		if (FileError)
		{
			RecordUnavailable("Editor-only recovery file size is unavailable: " + strAssetId);
			continue;
		}

		Entry.strEffectAssetId = strAssetId;
		Entry.eOwnerKind = EFFECT_DIRECT_AUTHORED_OWNER_KIND::END;
		Entry.eCharacterClass = Source->eCharacterClass;
		Entry.iSkillId = Source->iSkillId;
		Entry.strSourceEffectAssetId = Source->strEffectAssetId;
		Entry.SourceDocumentPath = Source->Path;
		Staged.Entries.push_back(std::move(Entry));
		++Staged.iEditorRecoveryCount;
	}

	std::sort(
		Staged.Entries.begin(),
		Staged.Entries.end(),
		[](const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Left, const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Right)
		{
			return std::tie(
					   Left.eOwnerKind,
					   Left.eCharacterClass,
					   Left.iSkillId,
					   Left.strOwnerArchetypeId,
					   Left.strPatternId,
					   Left.strStageId,
					   Left.strActionId,
					   Left.strCombatObjectArchetypeId,
					   Left.strClientVisualId,
					   Left.strEffectAssetId) <
				   std::tie(
					   Right.eOwnerKind,
					   Right.eCharacterClass,
					   Right.iSkillId,
					   Right.strOwnerArchetypeId,
					   Right.strPatternId,
					   Right.strStageId,
					   Right.strActionId,
					   Right.strCombatObjectArchetypeId,
					   Right.strClientVisualId,
					   Right.strEffectAssetId);
		});
	strOutStatus = "Direct authored source index admitted " +
				   std::to_string(Staged.Entries.size() - Staged.iEditorRecoveryCount) + " / " +
				   std::to_string(Staged.iCatalogDirectCount) + " DIRECT_AUTHORED_DOCUMENT source paths.";
	strOutStatus += " Editor-only recovery paths: " + std::to_string(Staged.iEditorRecoveryCount) +
					" (not Product catalog admission).";

	if (0u != Staged.iUnavailableCount)
	{
		strOutStatus += " Isolated or locked " + std::to_string(Staged.iUnavailableCount) +
						" unavailable rows; first: " + Staged.strFirstUnavailable;
	}

	if (0u != Staged.iOwnerJoinUnavailableCount)
	{
		strOutStatus += " Product owner join isolated for " + std::to_string(Staged.iOwnerJoinUnavailableCount) +
						" editor-ready rows; first: " + Staged.strFirstOwnerJoinUnavailable;
	}

	InOutIndex = std::move(Staged);

	return true;
}
NS_END
