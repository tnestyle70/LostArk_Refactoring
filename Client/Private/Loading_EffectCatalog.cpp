#include "EffectAuthoringPaths.h"
#include "Client_StdDefines.h"
#include "Loading_EffectCatalogParser.h"
#include "Loading_EffectIndex.h"
#include "Loading_EffectCatalog.h"
#include "EffectFailureDiagnostic.h"
#include "DataJson.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_MaterialProgramRegistry.h"
#include "Effect_OccurrenceTuning.h"
#include "Effect_ScreenOverlayPresentation.h"
#include "Effect_VisualProgramCorpus.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include <cfloat>
#include <new>

// 성공한 Win32 핸들을 보관하고 범위를 벗어날 때 CloseHandle로 회수한다. 조기 반환에서도 같은 소멸 경로를 거친다.
struct Client::EFFECT_PRODUCT_LOAD_SOURCE_LEASE final
{
	// 객체의 수명이 끝날 때 Handle에 CloseHandle 적용으로 획득한 자원을 정리한다.
	~EFFECT_PRODUCT_LOAD_SOURCE_LEASE()
	{
		if (Handle != INVALID_HANDLE_VALUE)
		{
			CloseHandle(Handle);
		}
	}
	HANDLE Handle = INVALID_HANDLE_VALUE;
};

NS_BEGIN(Client::EffectCatalogSource)

static map<string, shared_ptr<const Client::EFFECT_DOCUMENT_DESC>, std::less<>> g_Effects;
static map<string, shared_ptr<const DIRECT_AUTHORED_RUNTIME_SOURCE>, std::less<>> g_DirectAuthoredSources;
// ID와 파일명이 다른 등록 항목만 역조회한다. 대형 파일의 입자 본문은 처음 재생할 때 읽는다.
static map<string, string, std::less<>> g_AuthoredFileAliases;
static map<string, shared_ptr<const Client::EFFECT_ASSEMBLY_DESC>, std::less<>> g_Assemblies;
static map<string, shared_ptr<const Client::EFFECT_COMPONENT_DESC>, std::less<>> g_Components;
static map<string, shared_ptr<const Client::EFFECT_COMPILED_RUNTIME_DOCUMENT>, std::less<>> g_RuntimeAuthorities;
static map<string, shared_ptr<const Client::EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY>, std::less<>> g_RuntimeProgramEntries;
static shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_CORPUS> g_pVisualProgramCorpus;
static map<string, shared_ptr<const Client::EFFECT_VISUAL_PROGRAM>, std::less<>> g_VisualPrograms;
static map<string, shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>, std::less<>>
	g_VisualProjections;
static map<string, shared_ptr<const Client::EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING>, std::less<>>
	g_ScreenOverlayProductBindings;
static shared_ptr<const Client::CEffectMaterialProgramRegistry> g_pMaterialProgramRegistry;
static uint64_t g_iRuntimeRevision = 0u;
static uint32_t g_iCatalogOwnerThreadId = 0u;
static string g_strStatus = "Effect catalog has not been loaded.";

// 대표 호출 위치 · EffectCatalogSource::Read_U32 (eType에 Client::DATA_JSON_TYPE::NUMBER 전달)
// pValue가 유효한 경우 그리고 pValue->Get_Type() 값이 eType와 같은 경우 pValue를 반환한다. 그 밖에는 nullptr를 반환한다.
const Client::DATA_JSON_VALUE* Required(
	const Client::DATA_JSON_VALUE& Object, const char* pName, const Client::DATA_JSON_TYPE eType)
{
	const Client::DATA_JSON_VALUE* pValue = Object.Find(pName);

	return nullptr != pValue && pValue->Get_Type() == eType ? pValue : nullptr;
}

// 대표 호출 위치 · EffectCatalogSource::Parse_Assembly
// SHA-256 문자열이 64자리인지 확인하고 각 문자가 허용된 16진수 표기인지 검사한다.
bool Is_LowerHexSha256(const string& Value)
{
	return 64u == Value.size() && std::all_of(
									  Value.begin(),
									  Value.end(),
									  [](const char Character)
									  {
										  return (Character >= '0' && Character <= '9') ||
												 (Character >= 'a' && Character <= 'f');
									  });
}

// 대표 호출 위치 · CEffectCatalog::Stage_DebugDirectAuthoredReplacement
// CanonicalPath 값을 인자 OutPath에 기록한다.
bool Resolve_DebugDirectAuthoredDocumentPath(
	const string& EffectAssetId,
	const std::filesystem::path& AuthoredPath,
	std::filesystem::path& OutPath,
	string& strOutError)
{
	OutPath.clear();

	const auto registeredPath = CEffectCatalog::Get_DirectAuthoredPath(EffectAssetId);

	if (registeredPath.empty() || EffectAssetId.empty() || AuthoredPath.empty() || !AuthoredPath.is_absolute() ||
		AuthoredPath.filename() != registeredPath.filename())
	{
		strOutError = "Debug direct authored replacement path or filename is invalid.";
		return false;
	}

	const std::filesystem::path AuthoredRoot =
		Client::CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"Authored");
	error_code Error;
	const std::filesystem::path CanonicalRoot = std::filesystem::weakly_canonical(AuthoredRoot, Error);

	if (Error || CanonicalRoot.empty() || !std::filesystem::is_directory(CanonicalRoot, Error) || Error)
	{
		strOutError = "Debug direct authored root is unavailable.";
		return false;
	}

	const std::filesystem::path CanonicalPath = std::filesystem::weakly_canonical(AuthoredPath, Error);

	// 판단 1. 등록 경로와 전달된 경로를 실제 경로로 풀어 같은 저작 루트 아래의 동일 자산 파일인지 비교한다. 같은 이름만으로 다른 폴더의 문서를 열지 않는다.
	if (Error || CanonicalPath.empty() || !std::filesystem::is_regular_file(CanonicalPath, Error) || Error)
	{
		strOutError = "Debug direct authored document is unavailable.";
		return false;
	}

	const std::filesystem::path ExpectedPath = std::filesystem::weakly_canonical(registeredPath, Error);

	if (Error || ExpectedPath.empty() || ExpectedPath.parent_path() != CanonicalRoot ||
		!std::filesystem::equivalent(CanonicalPath, ExpectedPath, Error) || Error)
	{
		strOutError = "Debug direct authored document escaped its exact authoring path.";
		return false;
	}

	OutPath = CanonicalPath;
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · CEffectCatalog::Stage_DebugDirectAuthoredReplacement
// 0u 값이 g_iCatalogOwnerThreadId와 같은 경우 또는 CurrentThreadId 값이 g_iCatalogOwnerThreadId와 다른 경우 false를 반환한다.
bool Validate_DebugCatalogOwnerThread(string& strOutError)
{
	const uint32_t CurrentThreadId = static_cast<uint32_t>(GetCurrentThreadId());

	if (0u == g_iCatalogOwnerThreadId || CurrentThreadId != g_iCatalogOwnerThreadId)
	{
		strOutError = "Debug direct authored replacement must run on the catalog owner/main thread.";
		return false;
	}

	strOutError.clear();

	return true;
}

bool Is_NormalizedOccurrenceTuningSourcePath(const string_view Value)
{
	constexpr string_view Prefix = "Effects/AuthoredCorrections/";
	constexpr string_view Suffix = ".occurrence-tuning.json";

	// 판단 1. Effects/AuthoredCorrections/ 아래 조정 문서인지 접두·접미와 경로 구성요소를 검사해 정규화된 경로만 허용한다.
	if (!Value.starts_with(Prefix) || !Value.ends_with(Suffix) || Value.size() > 1024u ||
		Value.find('\\') != string_view::npos || Value.find(':') != string_view::npos || Value.starts_with('/') ||
		Value.find("//") != string_view::npos ||
		std::any_of(
			Value.begin(),
			Value.end(),
			[](const unsigned char Character)
			{
				return Character < 0x20u || Character == 0x7fu;
			}))
	{
		return false;
	}

	size_t Begin = 0u;

	while (Begin < Value.size())
	{
		const size_t End = Value.find('/', Begin);
		const string_view Segment = Value.substr(Begin, End == string_view::npos ? Value.size() - Begin : End - Begin);

		if (Segment.empty() || Segment == "." || Segment == "..")
		{
			return false;
		}

		if (End == string_view::npos)
		{
			break;
		}

		Begin = End + 1u;
	}

	return true;
}

// 호출 위치 · EffectCatalogSource::Has_ExactOrderedKeys
// Keys의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
bool Has_ExactKeys(const Client::DATA_JSON_VALUE& Value, const initializer_list<string_view> Keys)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 Value의 JSON 형식을 먼저 확인한다.
	if (!Value.Is_Object() || Value.Get_Object().size() != Keys.size())
	{
		return false;
	}

	return std::all_of(
		Keys.begin(),
		Keys.end(),
		[&Value](const auto Key)
		{
			return Value.Get_Object().contains(Key);
		});
}

// 호출 위치 · EffectCatalogSource::CEffectCatalogParser::Parse_Document (반환값을 bOrdinary에 저장)
// JSON 키 집합뿐 아니라 삽입 순서와 개수가 Keys의 순서·개수와 일치하는지 검사한다.
bool Has_ExactOrderedKeys(const Client::DATA_JSON_VALUE& Value, const initializer_list<string_view> Keys)
{
	if (!Has_ExactKeys(Value, Keys) || Value.Get_ObjectInsertionOrder().size() != Keys.size())
	{
		return false;
	}

	size_t Index = 0u;

	// 판단 1. Keys의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const string_view Key : Keys)
	{
		if (Value.Get_ObjectInsertionOrder()[Index++] != Key)
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · EffectCatalogSource::Parse_Assembly
// Value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool Is_StableId(const string& Value)
{
	return !Value.empty() && Value.size() <= 256u &&
		   std::all_of(
			   Value.begin(),
			   Value.end(),
			   [](const char Character)
			   {
				   return (Character >= 'a' && Character <= 'z') || (Character >= 'A' && Character <= 'Z') ||
						  (Character >= '0' && Character <= '9') || Character == '_' || Character == '-' ||
						  Character == '.';
			   });
}

bool Read_U32(const Client::DATA_JSON_VALUE& Object, const char* pName, uint32_t& iOutValue);

// Object에서 pName로 지정한 필드를 숫자 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool Read_U64Exact(const Client::DATA_JSON_VALUE& Object, const char* pName, uint64_t& iOutValue)
{
	const Client::DATA_JSON_VALUE* Value = Required(Object, pName, Client::DATA_JSON_TYPE::NUMBER);

	// 판단 1. Value의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == Value || Value->Was_FloatingPointToken() || !std::isfinite(Value->Get_Number()) ||
		Value->Get_Number() != std::floor(Value->Get_Number()) || Value->Get_Number() < 0.0 ||
		Value->Get_Number() > 9007199254740991.0)
	{
		return false;
	}

	iOutValue = static_cast<uint64_t>(Value->Get_Number());

	return true;
}
bool Read_StringExact(
	const Client::DATA_JSON_VALUE& Object,
	const char* pName,
	string& strOutValue,
	bool bAllowEmpty,
	size_t iMaximumLength);
bool Read_ShaExact(const Client::DATA_JSON_VALUE& Object, const char* pName, string& strOutValue);

// 대표 호출 위치 · EffectCatalogSource::Stage_SourceScreenOverlayBinding
// Path 경로를 바이너리 스트림 Input으로 열어 읽는다.
bool Read_BoundedSourceFile(
	const std::filesystem::path& Path, const std::uintmax_t iMaximumBytes, string& strOutBytes, string& strOutError)
{
	strOutBytes.clear();
	error_code FileError;
	const std::uintmax_t iFileBytes = std::filesystem::file_size(Path, FileError);

	if (FileError || 0u == iFileBytes || iFileBytes > iMaximumBytes)
	{
		strOutError = "source file is missing, empty, or exceeds its size limit";
		return false;
	}

	ifstream Input(Path, std::ios::binary);

	if (!Input)
	{
		strOutError = "source file could not be opened";
		return false;
	}

	strOutBytes.assign(std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>());

	// 판단 1. 열기 전 크기를 제한하고 실제 읽은 바이트 수가 그 크기와 같은지 확인한다. 읽다가 잘린 소스를 파서에 넘기지 않는다.
	if (strOutBytes.size() != iFileBytes)
	{
		strOutError = "source file read was incomplete";
		strOutBytes.clear();
		return false;
	}

	strOutError.clear();

	return true;
}

// 호출 위치 · EffectCatalogSource::CEffectCatalogParser::Parse_Document
// Staged의 값을 출력 참조 OutBinding로 옮긴다.
bool Stage_SourceScreenOverlayBinding(
	const string& EffectAssetId,
	const string& RelativePath,
	Client::EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING& OutBinding,
	string& strOutError)
{
	const string ExpectedPath = "Effects/ScreenOverlays/" + EffectAssetId + ".screen-overlay.json";

	if (RelativePath != ExpectedPath)
	{
		strOutError = "screen-overlay source path does not match its Effect ID";
		return false;
	}

	const std::filesystem::path SourcePath = CProjectDataRoot::Resolve(std::filesystem::path(RelativePath));
	string Text;

	if (SourcePath.empty() || !Read_BoundedSourceFile(SourcePath, 4u * 1024u * 1024u, Text, strOutError))
	{
		if (strOutError.empty())
		{
			strOutError = "screen-overlay source path escaped project Data";
		}

		return false;
	}

	CEffectScreenOverlayPresentation::SOURCE_DOCUMENT_MANIFEST Manifest;

	// 판단 1. Staged.Resources.reserve도 Manifest를 사용하므로 먼저 Parse_SourceDocument의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!CEffectScreenOverlayPresentation::Parse_SourceDocument(Text, Manifest, strOutError) ||
		Manifest.strPresentationId != EffectAssetId + ".screen-overlay")
	{
		if (strOutError.empty())
		{
			strOutError = "screen-overlay source presentation identity mismatches its Effect";
		}

		return false;
	}

	EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING Staged;
	Staged.strEffectAssetId = EffectAssetId;
	Staged.strPresentationId = Manifest.strPresentationId;
	Staged.iByteCount = static_cast<uint64_t>(Text.size());
	Staged.strSha256 = CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(Text);
	Staged.strUtf8Json = std::move(Text);
	Staged.Resources.reserve(Manifest.TextureAssetIds.size());

	// 판단 2. Staged.Resources에 넣을 값은 Manifest.TextureAssetIds의 각 항목에서 가져온다.
	for (const string& ResourceId : Manifest.TextureAssetIds)
	{
		const std::filesystem::path ResourcePath = CRuntimeAssetRoot::Resolve(std::filesystem::path(ResourceId));
		string ResourceBytes;

		if (ResourcePath.empty() ||
			!Read_BoundedSourceFile(ResourcePath, 512u * 1024u * 1024u, ResourceBytes, strOutError))
		{
			strOutError = "screen-overlay source resource rejected: " + ResourceId + "; " + strOutError;
			return false;
		}

		EFFECT_SCREEN_OVERLAY_RESOURCE_IDENTITY Resource;
		Resource.strAssetId = ResourceId;
		Resource.iByteCount = static_cast<uint64_t>(ResourceBytes.size());
		Resource.strSha256 = CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(ResourceBytes);
		Staged.Resources.push_back(std::move(Resource));
	}

	OutBinding = std::move(Staged);
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · CEffectCatalog::Load
// 입력 strOutError와 CatalogPath, Text를 Read_BoundedSourceFile에 전달한다.
bool Stage_SourceDirectAuthoredCatalog(
	map<string, shared_ptr<const DIRECT_AUTHORED_RUNTIME_SOURCE>, std::less<>>& OutSources,
	map<string, shared_ptr<const Client::EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING>, std::less<>>& OutScreenOverlayBindings,
	string& strOutError)
{
	const std::filesystem::path CatalogPath =
		CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"EffectCatalog.json");
	const std::filesystem::path AuthoredRoot =
		CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"Authored");
	string Text;

	// 판단 1. CEffectCatalogParser::Parse_Document도 Text를 사용하므로 먼저 Read_BoundedSourceFile의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (CatalogPath.empty() || AuthoredRoot.empty() ||
		!Read_BoundedSourceFile(CatalogPath, 16u * 1024u * 1024u, Text, strOutError))
	{
		if (strOutError.empty())
		{
			strOutError = "Effect source catalog path escaped project Data";
		}

		return false;
	}

	return CEffectCatalogParser::Parse_Document(Text, AuthoredRoot, OutSources, OutScreenOverlayBindings, strOutError);
}

// 호출 위치 · EffectCatalogSource::Stage_SourceDirectAuthoredCatalog
// Entry에서 "effectAssetId" 필드를 문자열로 요구한다. 같은 문서에 필요한 "authoringPath", "screenOverlayPresentationPath"도 각 필드 형식에 맞춰 읽는다.
bool CEffectCatalogParser::Parse_Document(
	string_view Text,
	const std::filesystem::path& AuthoredRoot,
	DOCUMENT_SOURCES& OutSources,
	SCREEN_OVERLAYS& OutScreenOverlayBindings,
	string& strOutError)
{
	DATA_JSON_VALUE Root;
	DATA_JSON_PARSE_LIMITS Limits;
	Limits.iMaximumBytes = 16u * 1024u * 1024u;
	Limits.iMaximumDepth = 16u;
	Limits.iMaximumValues = 100'000u;
	string ParseError;

	// 판단 1. Read_Entries도 Root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(Text, Root, ParseError, Limits))
	{
		strOutError = "Effect source catalog JSON is invalid: " + ParseError;
		return false;
	}

	const auto* pEffects = Read_Entries(Root, true);

	// 판단 2. pEffects의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!pEffects)
	{
		strOutError = "Effect source catalog version or effects array is invalid";
		return false;
	}

	map<string, shared_ptr<const DIRECT_AUTHORED_RUNTIME_SOURCE>, std::less<>> StagedSources;
	map<string, shared_ptr<const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING>, std::less<>> StagedScreenOverlayBindings;
	set<string, std::less<>> DirectAssetIds;
	set<string> fileNames;
	error_code rootError;
	const auto canonicalRoot = std::filesystem::canonical(AuthoredRoot, rootError);

	if (rootError || canonicalRoot.empty())
	{
		strOutError = "Effect authored root is unavailable";
		return false;
	}

	// 판단 3. pEffects->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& Entry : pEffects->Get_Array())
	{
		// 판단 3-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!Entry.Is_Object())
		{
			strOutError = "Effect source catalog contains a non-object row";
			return false;
		}

		const DATA_JSON_VALUE* pPayloadKind = Entry.Find("payloadKind");

		// 판단 3-2. pPayloadKind의 멤버 Is_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pPayloadKind)
		{
			continue;
		}

		// 판단 3-3. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pPayloadKind의 JSON 형식을 먼저 확인한다.
		if (!pPayloadKind->Is_String())
		{
			strOutError = "Effect source catalog payloadKind is not a string";
			return false;
		}

		if (pPayloadKind->Get_String() != "DIRECT_AUTHORED_DOCUMENT")
		{
			continue;
		}

		const DATA_JSON_VALUE* pRuntimeAdmission = Entry.Find("runtimeAdmission");

		if (nullptr != pRuntimeAdmission)
		{
			strOutError = "EffectCatalog.json cannot contain test admission; use EffectTestCatalog.json";
			return false;
		}

		const bool_t bOrdinary = Has_ExactOrderedKeys(Entry, {"effectAssetId", "payloadKind", "authoringPath"});
		const bool_t bOrdinaryWithOverlay = Has_ExactOrderedKeys(
			Entry,
			{"effectAssetId", "payloadKind", "authoringPath", "screenOverlayPresentationPath"});

		if (!bOrdinary && !bOrdinaryWithOverlay)
		{
			strOutError = "Effect source catalog direct-authored row shape is invalid";
			return false;
		}

		const DATA_JSON_VALUE* pAssetId = Required(Entry, "effectAssetId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pAuthoringPath = Required(Entry, "authoringPath", DATA_JSON_TYPE::STRING);
		constexpr string_view prefix = "Effects/Authored/";
		constexpr string_view suffix = ".effect.json";

		// 판단 3-4. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!pAssetId || !Is_StableId(pAssetId->Get_String()) || !pAuthoringPath)
		{
			strOutError = "Invalid direct-authored Effect ID or path";
			return false;
		}

		const string_view relative = pAuthoringPath->Get_String();

		if (!relative.starts_with(prefix) || !relative.ends_with(suffix) ||
			relative.size() <= prefix.size() + suffix.size())
		{
			strOutError = "Effect document must be a file directly under Effects/Authored";
			return false;
		}

		const string stem(relative.substr(prefix.size(), relative.size() - prefix.size() - suffix.size()));

		if (!Is_StableId(stem) || stem.front() == '.' || stem.back() == '.' || stem.find("..") != string::npos)
		{
			strOutError = "Invalid Effect document filename: " + stem;
			return false;
		}

		const auto mapped = CEffectAuthoringPaths::Resolve(canonicalRoot / (stem + string(suffix)));

		if (mapped.empty())
		{
			strOutError = "Invalid Effect authoring path index";
			return false;
		}

		string fileKey = mapped.filename().string();
		std::transform(
			fileKey.begin(),
			fileKey.end(),
			fileKey.begin(),
			[](char c)
			{
				return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
			});

		// 판단 3-5. fileNames의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!fileNames.emplace(std::move(fileKey)).second)
		{
			strOutError = "Two Effect IDs reference the same authored filename: " + stem;
			return false;
		}

		if (!DirectAssetIds.emplace(pAssetId->Get_String()).second)
		{
			strOutError = "Duplicate direct-authored source Effect ID: " + pAssetId->Get_String();
			return false;
		}

		error_code FileError;
		const auto fileName = mapped.filename();
		const auto SourcePath = std::filesystem::canonical(canonicalRoot / fileName, FileError);

		if (FileError || SourcePath.parent_path() != canonicalRoot || SourcePath.filename() != fileName ||
			!std::filesystem::is_regular_file(SourcePath, FileError) || FileError)
		{
			strOutError = "Effect direct-authored source file is missing or unsafe: " + pAssetId->Get_String();
			return false;
		}

		if (bOrdinaryWithOverlay)
		{
			const DATA_JSON_VALUE* pOverlayPath =
				Required(Entry, "screenOverlayPresentationPath", DATA_JSON_TYPE::STRING);
			EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING Binding;

			if (nullptr == pOverlayPath || !Stage_SourceScreenOverlayBinding(
											   pAssetId->Get_String(),
											   pOverlayPath->Get_String(),
											   Binding,
											   strOutError))
			{
				return false;
			}

			if (!StagedScreenOverlayBindings
					 .emplace(
						 pAssetId->Get_String(),
						 std::make_shared<const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING>(std::move(Binding)))
					 .second)
			{
				strOutError = "Duplicate source screen-overlay Effect ID";
				return false;
			}
		}

		auto Source = std::make_shared<DIRECT_AUTHORED_RUNTIME_SOURCE>();
		Source->DocumentPath = SourcePath;

		if (!StagedSources.emplace(pAssetId->Get_String(), std::move(Source)).second)
		{
			strOutError = "Duplicate Product direct-authored source Effect ID: " + pAssetId->Get_String();
			return false;
		}
	}

	if (StagedSources.empty())
	{
		strOutError = "Effect source catalog contains no direct-authored documents";
		return false;
	}

	OutSources = std::move(StagedSources);
	OutScreenOverlayBindings = std::move(StagedScreenOverlayBindings);
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · EffectCatalogSource::Parse_Component (iOutValue에 Emitter.iSourceElementIndex 전달)
// Object에서 pName로 지정한 필드를 숫자 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool Read_U32(const Client::DATA_JSON_VALUE& Object, const char* pName, uint32_t& iOutValue)
{
	const Client::DATA_JSON_VALUE* pValue = Required(Object, pName, Client::DATA_JSON_TYPE::NUMBER);

	// 판단 1. pValue의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || !std::isfinite(pValue->Get_Number()) ||
		pValue->Get_Number() != std::floor(pValue->Get_Number()) || pValue->Get_Number() < 0.0 ||
		pValue->Get_Number() > static_cast<double>(UINT32_MAX))
	{
		return false;
	}

	iOutValue = static_cast<uint32_t>(pValue->Get_Number());

	return true;
}

// 호출 위치 · EffectCatalogSource::Parse_Assembly (fOutValue에 Cue.fStartDelaySeconds 전달)
// Object에서 pName로 지정한 필드를 숫자 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool Read_Float(const Client::DATA_JSON_VALUE& Object, const char* pName, f32_t& fOutValue)
{
	const Client::DATA_JSON_VALUE* pValue = Required(Object, pName, Client::DATA_JSON_TYPE::NUMBER);

	// 판단 1. pValue의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || !std::isfinite(pValue->Get_Number()) || pValue->Get_Number() < -FLT_MAX ||
		pValue->Get_Number() > FLT_MAX)
	{
		return false;
	}

	fOutValue = static_cast<f32_t>(pValue->Get_Number());

	return true;
}

// 호출 위치 · EffectCatalogSource::Parse_Transform (vOutValue에 OutTransform.vPosition 전달)
// Object에서 pName로 지정한 필드를 배열 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool Read_Float3(const Client::DATA_JSON_VALUE& Object, const char* pName, float3_t& vOutValue)
{
	const Client::DATA_JSON_VALUE* pValue = Required(Object, pName, Client::DATA_JSON_TYPE::ARRAY);

	// 판단 1. pValue의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || 3u != pValue->Get_Array().size())
	{
		return false;
	}

	f32_t Values[3]{};

	for (size_t i = 0u; i < 3u; ++i)
	{
		const Client::DATA_JSON_VALUE& Item = pValue->Get_Array()[i];

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 Item의 JSON 형식을 먼저 확인한다.
		if (!Item.Is_Number() || !std::isfinite(Item.Get_Number()) || Item.Get_Number() < -FLT_MAX ||
			Item.Get_Number() > FLT_MAX)
		{
			return false;
		}

		Values[i] = static_cast<f32_t>(Item.Get_Number());
	}

	vOutValue = {Values[0], Values[1], Values[2]};

	return true;
}

// 호출 위치 · EffectCatalogSource::Parse_Assembly (OutTransform에 Cue.LocalTransform 전달)
// Value의 "position" 필드를 OutTransform.vPosition에 대응시켜 읽는다. 함께 확인하는 필드는 "rotationDegrees", "scale"이다.
bool Parse_Transform(const Client::DATA_JSON_VALUE& Value, Client::EFFECT_TRANSFORM_DESC& OutTransform)
{
	return Value.Is_Object() && Read_Float3(Value, "position", OutTransform.vPosition) &&
		   Read_Float3(Value, "rotationDegrees", OutTransform.vRotationDegrees) &&
		   Read_Float3(Value, "scale", OutTransform.vScale) && OutTransform.vScale.x > 0.f &&
		   OutTransform.vScale.y > 0.f && OutTransform.vScale.z > 0.f;
}

// 호출 위치 · EffectCatalogSource::Parse_Assembly (Transform에 Cue.LocalTransform 전달)
// x, y, z 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool Is_Identity(const Client::EFFECT_TRANSFORM_DESC& Transform)
{
	return Transform.vPosition.x == 0.f && Transform.vPosition.y == 0.f && Transform.vPosition.z == 0.f &&
		   Transform.vRotationDegrees.x == 0.f && Transform.vRotationDegrees.y == 0.f &&
		   Transform.vRotationDegrees.z == 0.f && Transform.vScale.x == 1.f && Transform.vScale.y == 1.f &&
		   Transform.vScale.z == 1.f;
}

// Value에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "version", "componentAssetId", "displayName"도 각 필드 형식에 맞춰 읽는다.
bool Parse_Component(
	const Client::DATA_JSON_VALUE& Value, Client::EFFECT_COMPONENT_DESC& OutComponent, string& strOutError)
{
	const DATA_JSON_VALUE* pSchema = Required(Value, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pVersion = Required(Value, "version", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* pAssetId = Required(Value, "componentAssetId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pDisplayName = Required(Value, "displayName", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pType = Required(Value, "componentType", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pSource = Required(Value, "source", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* pEmitters = Required(Value, "emitters", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pDocument = Required(Value, "document", DATA_JSON_TYPE::OBJECT);

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (nullptr == pSchema || pSchema->Get_String() != "lostark.effect-component" || nullptr == pVersion ||
		pVersion->Get_Number() != 1.0 || nullptr == pAssetId || !Is_StableId(pAssetId->Get_String()) ||
		nullptr == pDisplayName || pDisplayName->Get_String().empty() || nullptr == pType ||
		pType->Get_String().empty() || nullptr == pSource || nullptr == pEmitters || nullptr == pDocument)
	{
		strOutError = "Effect Component header is invalid.";
		return false;
	}

	EFFECT_COMPONENT_DESC Staged;
	Staged.strComponentAssetId = pAssetId->Get_String();
	Staged.strDisplayName = pDisplayName->Get_String();
	Staged.strComponentType = pType->Get_String();

	const DATA_JSON_VALUE* pSourceEffect = Required(*pSource, "effectAssetId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pGroup = Required(*pSource, "groupId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pNodes = Required(*pSource, "sourceNodes", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pSourceSha = Required(*pSource, "sourceElementSha256", DATA_JSON_TYPE::STRING);

	if (nullptr == pSourceEffect || !Is_StableId(pSourceEffect->Get_String()) || nullptr == pGroup ||
		!Is_StableId(pGroup->Get_String()) || nullptr == pNodes || nullptr == pSourceSha ||
		!Is_LowerHexSha256(pSourceSha->Get_String()))
	{
		strOutError = "Effect Component source provenance is invalid.";
		return false;
	}

	Staged.strSourceEffectAssetId = pSourceEffect->Get_String();
	Staged.strSourceGroupId = pGroup->Get_String();
	Staged.strSourceElementSha256 = pSourceSha->Get_String();

	// 판단 2. Staged.SourceNodes에 넣을 값은 pNodes->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& Node : pNodes->Get_Array())
	{
		// 판단 2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 Node의 JSON 형식을 먼저 확인한다.
		if (!Node.Is_String())
		{
			strOutError = "Effect Component source node is invalid.";
			return false;
		}

		Staged.SourceNodes.push_back(Node.Get_String());
	}

	if (!CEffectDocumentCodec::Parse_Value(*pDocument, Staged.Document, strOutError) ||
		Staged.Document.strEffectAssetId != Staged.strComponentAssetId)
	{
		return false;
	}

	map<string, const EFFECT_ELEMENT_DESC*, std::less<>> Elements;

	for (const EFFECT_ELEMENT_DESC& Element : Staged.Document.Elements)
	{
		Elements.emplace(Element.strElementId, &Element);
	}

	if (Elements.size() != Staged.Document.Elements.size() || pEmitters->Get_Array().size() != Elements.size())
	{
		strOutError = "Effect Component Emitter/Element identity is invalid.";
		return false;
	}

	// 판단 3. pEmitters->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& EmitterValue : pEmitters->Get_Array())
	{
		const DATA_JSON_VALUE* pEmitterId = Required(EmitterValue, "emitterId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pElementId = Required(EmitterValue, "elementId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pRenderer = Required(EmitterValue, "renderer", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pVisible = Required(EmitterValue, "visible", DATA_JSON_TYPE::BOOLEAN);
		EFFECT_COMPONENT_EMITTER_DESC Emitter;

		// 판단 3-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (nullptr == pEmitterId || !Is_StableId(pEmitterId->Get_String()) || nullptr == pElementId ||
			!Is_StableId(pElementId->Get_String()) || nullptr == pRenderer || pRenderer->Get_String().empty() ||
			nullptr == pVisible || !Read_U32(EmitterValue, "sourceElementIndex", Emitter.iSourceElementIndex) ||
			!Read_U32(EmitterValue, "resourceBindingCount", Emitter.iResourceBindingCount) ||
			!Read_U32(EmitterValue, "moduleCount", Emitter.iModuleCount))
		{
			strOutError = "Effect Component Emitter metadata is invalid.";
			return false;
		}

		const auto ElementIterator = Elements.find(pElementId->Get_String());

		if (Elements.end() == ElementIterator ||
			Emitter.iResourceBindingCount != ElementIterator->second->ResourceBindings.size() ||
			Emitter.iModuleCount != ElementIterator->second->SourceRecipe.Modules.size() ||
			pVisible->Get_Boolean() != ElementIterator->second->bVisible)
		{
			strOutError = "Effect Component Emitter payload does not match its Element.";
			return false;
		}

		Emitter.strEmitterId = pEmitterId->Get_String();
		Emitter.strElementId = pElementId->Get_String();
		Emitter.strRendererType = pRenderer->Get_String();
		Emitter.bVisible = pVisible->Get_Boolean();
		Staged.Emitters.push_back(std::move(Emitter));
	}

	OutComponent = std::move(Staged);

	return true;
}

// Value의 "ownerControls" 필드를 읽는다. 해석된 값은 OutAssembly에 기록한다.
bool Parse_Assembly(
	const Client::DATA_JSON_VALUE& Value, Client::EFFECT_ASSEMBLY_DESC& OutAssembly, string& strOutError)
{
	const DATA_JSON_VALUE* pSchema = Required(Value, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pVersion = Required(Value, "version", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* pAssetId = Required(Value, "effectAssetId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pDisplayName = Required(Value, "displayName", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pSourceSha = Required(Value, "sourceDocumentSha256", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pSourceFileSha = Required(Value, "sourceDocumentFileSha256", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pParticleSystem = Required(Value, "particleSystem", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* pModelCues = Required(Value, "modelCues", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pComponentCues = Required(Value, "componentCues", DATA_JSON_TYPE::ARRAY);
	uint32_t iSourceVersion = 0u;

	// 판단 1. 조립 문서의 스키마·버전과 원본 저작 버전을 먼저 확인한다.
	// 서로 다른 형식의 조립물을 같은 컴포넌트/큐 목록으로 해석하지 않는다.
	if (nullptr == pSchema || pSchema->Get_String() != "lostark.effect-assembly" || nullptr == pVersion ||
		pVersion->Get_Number() != 1.0 || nullptr == pAssetId || !Is_StableId(pAssetId->Get_String()) ||
		nullptr == pDisplayName || pDisplayName->Get_String().empty() || nullptr == pSourceSha ||
		!Is_LowerHexSha256(pSourceSha->Get_String()) || nullptr == pSourceFileSha ||
		!Is_LowerHexSha256(pSourceFileSha->Get_String()) || nullptr == pParticleSystem || nullptr == pModelCues ||
		nullptr == pComponentCues || !Read_U32(Value, "sourceAuthoringVersion", iSourceVersion) ||
		iSourceVersion < EFFECT_AUTHORING_MIN_SUPPORTED_VERSION || iSourceVersion > EFFECT_AUTHORING_FORMAT_VERSION)
	{
		strOutError = "Effect Assembly header is invalid.";
		return false;
	}

	DATA_JSON_VALUE::OBJECT HeaderFields;
	HeaderFields.emplace("schema", DATA_JSON_VALUE::String("lostark.effect-authoring"));
	HeaderFields.emplace("version", DATA_JSON_VALUE::Number(static_cast<double>(iSourceVersion)));
	HeaderFields.emplace("effectAssetId", *pAssetId);
	HeaderFields.emplace("displayName", *pDisplayName);
	HeaderFields.emplace("particleSystem", *pParticleSystem);
	HeaderFields.emplace("modelCues", *pModelCues);

	if (const auto* controls = Value.Find("ownerControls"))
	{
		HeaderFields.emplace("ownerControls", *controls);
	}

	HeaderFields.emplace("elements", DATA_JSON_VALUE::Array({}));
	EFFECT_DOCUMENT_DESC HeaderDocument;

	if (!CEffectDocumentCodec::Parse_Value(
			DATA_JSON_VALUE::Object(std::move(HeaderFields)),
			HeaderDocument,
			strOutError))
	{
		return false;
	}

	EFFECT_ASSEMBLY_DESC Staged;
	Staged.strEffectAssetId = pAssetId->Get_String();
	Staged.strDisplayName = pDisplayName->Get_String();
	Staged.iSourceAuthoringVersion = iSourceVersion;
	Staged.strSourceDocumentSha256 = pSourceSha->Get_String();
	Staged.strSourceDocumentFileSha256 = pSourceFileSha->Get_String();
	Staged.ParticleSystem = HeaderDocument.ParticleSystem;
	Staged.ModelCues = std::move(HeaderDocument.ModelCues);
	Staged.OwnerControls = std::move(HeaderDocument.OwnerControls);
	unordered_set<string> CueIds;
	unordered_set<string> ComponentIds;

	// 판단 2. Staged.ComponentCues에 넣을 값은 pComponentCues->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& CueValue : pComponentCues->Get_Array())
	{
		const DATA_JSON_VALUE* pCueId = Required(CueValue, "cueId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pComponentId = Required(CueValue, "componentAssetId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pVisible = Required(CueValue, "visible", DATA_JSON_TYPE::BOOLEAN);
		const DATA_JSON_VALUE* pAnchor = Required(CueValue, "anchor", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pTransform = Required(CueValue, "localTransform", DATA_JSON_TYPE::OBJECT);
		EFFECT_COMPONENT_CUE_DESC Cue;

		// 판단 2-1. CueIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 판단 2-2. 컴포넌트 큐 ID는 고유해야 하고 실제 컴포넌트에 연결돼야 한다.
		// 가시성·앵커·지연과 지원하는 변환까지 읽힌 경우에만 조립 대상으로 인정한다.
		if (nullptr == pCueId || !Is_StableId(pCueId->Get_String()) || !CueIds.insert(pCueId->Get_String()).second ||
			nullptr == pComponentId || !Is_StableId(pComponentId->Get_String()) ||
			!ComponentIds.insert(pComponentId->Get_String()).second || nullptr == pVisible ||
			!pVisible->Get_Boolean() || nullptr == pAnchor || pAnchor->Get_String() != "root" ||
			nullptr == pTransform || !Read_Float(CueValue, "startDelaySeconds", Cue.fStartDelaySeconds) ||
			Cue.fStartDelaySeconds < 0.f || !Parse_Transform(*pTransform, Cue.LocalTransform) ||
			!Is_Identity(Cue.LocalTransform))
		{
			strOutError = "Effect Assembly Component cue is invalid or requires an unsupported transform.";
			return false;
		}

		Cue.strCueId = pCueId->Get_String();
		Cue.strComponentAssetId = pComponentId->Get_String();
		Cue.bVisible = pVisible->Get_Boolean();
		Cue.strAnchorSlotId = pAnchor->Get_String();
		Staged.ComponentCues.push_back(std::move(Cue));
	}

	if (Staged.ComponentCues.empty())
	{
		strOutError = "Effect Assembly has no Component cues.";
		return false;
	}

	OutAssembly = std::move(Staged);

	return true;
}

// 합성 원본 요소와 출처 순번으로 임시 이펙트 문서를 구성한다. 검증이 끝난 뒤 OutDocument를 교체한다.
bool Compile_Assembly(
	const Client::EFFECT_ASSEMBLY_DESC& Assembly,
	const map<string, shared_ptr<const Client::EFFECT_COMPONENT_DESC>, std::less<>>& Components,
	Client::EFFECT_DOCUMENT_DESC& OutDocument,
	string& strOutError)
{
	// EffectCatalogSource::Compile_Assembly의 IndexedElements에서 iSourceIndex, Element를 함께 보관한다.
	struct INDEXED_ELEMENT final
	{
		uint32_t iSourceIndex = 0u;
		EFFECT_ELEMENT_DESC Element;
	};
	vector<INDEXED_ELEMENT> IndexedElements;
	set<uint32_t> SourceIndices;
	unordered_set<string> ElementIds;

	// 판단 1. IndexedElements에 넣을 값은 Assembly.ComponentCues의 각 항목에서 가져온다.
	for (const EFFECT_COMPONENT_CUE_DESC& Cue : Assembly.ComponentCues)
	{
		const auto ComponentIterator = Components.find(Cue.strComponentAssetId);

		// 판단 1-1. Components의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Components.end() == ComponentIterator ||
			ComponentIterator->second->strSourceEffectAssetId != Assembly.strEffectAssetId)
		{
			strOutError = "Effect Assembly references a missing or foreign Component: " + Cue.strComponentAssetId;
			return false;
		}

		const EFFECT_COMPONENT_DESC& Component = *ComponentIterator->second;
		map<string, const EFFECT_ELEMENT_DESC*, std::less<>> Elements;

		for (const EFFECT_ELEMENT_DESC& Element : Component.Document.Elements)
		{
			Elements.emplace(Element.strElementId, &Element);
		}

		// 판단 1-2. IndexedElements에 넣을 값은 Component.Emitters의 각 항목에서 가져온다.
		for (const EFFECT_COMPONENT_EMITTER_DESC& Emitter : Component.Emitters)
		{
			const auto ElementIterator = Elements.find(Emitter.strElementId);

			// 판단 1-2-1. SourceIndices의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (Elements.end() == ElementIterator || !SourceIndices.insert(Emitter.iSourceElementIndex).second ||
				!ElementIds.insert(Emitter.strElementId).second)
			{
				strOutError = "Effect Assembly has a duplicate or missing Emitter Element.";
				return false;
			}

			INDEXED_ELEMENT Indexed;
			Indexed.iSourceIndex = Emitter.iSourceElementIndex;
			Indexed.Element = *ElementIterator->second;
			Indexed.Element.Detail.Timing.fStartDelaySeconds += Cue.fStartDelaySeconds;

			if (!std::isfinite(Indexed.Element.Detail.Timing.fStartDelaySeconds))
			{
				strOutError = "Effect Assembly produced a non-finite timeline.";
				return false;
			}

			IndexedElements.push_back(std::move(Indexed));
		}
	}

	std::sort(
		IndexedElements.begin(),
		IndexedElements.end(),
		[](const INDEXED_ELEMENT& Left, const INDEXED_ELEMENT& Right)
		{
			return Left.iSourceIndex < Right.iSourceIndex;
		});
	EFFECT_DOCUMENT_DESC Staged;
	Staged.iLoadedFormatVersion = Assembly.iSourceAuthoringVersion;
	Staged.strEffectAssetId = Assembly.strEffectAssetId;
	Staged.strDisplayName = Assembly.strDisplayName;
	Staged.ParticleSystem = Assembly.ParticleSystem;
	Staged.ModelCues = Assembly.ModelCues;
	Staged.OwnerControls = Assembly.OwnerControls;
	Staged.Elements.reserve(IndexedElements.size());

	for (INDEXED_ELEMENT& Indexed : IndexedElements)
	{
		Staged.Elements.push_back(std::move(Indexed.Element));
	}

	if (!CEffectDocumentCodec::Validate_Drawable(Staged, strOutError))
	{
		return false;
	}

	OutDocument = std::move(Staged);

	return true;
}

// 제품은 게시된 파일만 등록한다. 저작용 JSON과 이름 변경 색인은 도구의 저장·등록 때만 읽는다.
static bool Stage_ProductCatalog(DOCUMENT_SOURCES& sources, string& status)
{
	CLoading_EffectIndex index;
	const auto dataRoot = CProjectDataRoot::Get();

	// 판단 1. std::filesystem::canonical도 dataRoot를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!index.Load(dataRoot, status))
	{
		return false;
	}

	error_code error;
	const auto root = std::filesystem::canonical(dataRoot, error);
	const auto authored = root / "Effects/Authored";

	if (error || std::filesystem::canonical(authored, error) != authored || error)
	{
		status = "Effect product directory is missing or unsafe.";
		return false;
	}

	DOCUMENT_SOURCES staged;

	for (const auto& [id, entry] : index.Get_Entries())
	{
		const auto logical = root / entry.strResolvedPath;
		const auto binary = CLoading_EffectIndex::Get_BinaryPath(logical);

		if (std::filesystem::canonical(binary, error) != binary || error ||
			!std::filesystem::is_regular_file(binary, error) || error)
		{
			status = "Published Effect document is missing or unsafe: " + id;
			return false;
		}

		auto source = std::make_shared<DIRECT_AUTHORED_RUNTIME_SOURCE>();
		source->DocumentPath = logical;
		source->SourceHash = entry.Source.Hash;
		staged.emplace(id, std::move(source));
	}

	sources = std::move(staged);

	return true;
}

enum class DOCUMENT_READ_MODE
{
	PRODUCT,
	AUTHORING
};

bool Parse_DirectAuthoredRuntimeDocument(
	const string& EffectAssetId,
	const DIRECT_AUTHORED_RUNTIME_SOURCE& Source,
	DOCUMENT_READ_MODE eMode,
	Client::EFFECT_DOCUMENT_DESC& OutDocument,
	string& strOutError)
{
	// 제품 코덱은 바이너리의 길이·지문을 확인하고 저작 코덱은 원문 크기를 직접 제한한다.
	EFFECT_DOCUMENT_DESC Document;
	const bool bLoaded =
		eMode == DOCUMENT_READ_MODE::PRODUCT
			? CEffectDocumentCodec::Load_Product(Source.DocumentPath, Document, strOutError, &Source.SourceHash)
			: CEffectDocumentCodec::Load(Source.DocumentPath, Document, strOutError);

	if (!bLoaded)
	{
		strOutError = "Effect " + EffectAssetId + ": " + strOutError;
		return false;
	}

	// 판단 1. 제품/도구 모드에 맞는 경로에서 읽은 뒤 직접 저작본이 허용하는 문서 형식과 자산 식별을 확인한다. 하위 오류가 남아 있으면 그대로 보존한다.
	if (Document.bSourceContract ||
		(Document.iLoadedFormatVersion != EFFECT_AUTHORING_FORMAT_VERSION &&
		 Document.iLoadedFormatVersion != EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION) ||
		Document.strEffectAssetId != EffectAssetId)
	{
		if (strOutError.empty())
		{
			strOutError = "authored source document identity or drawable admission mismatched";
		}

		return false;
	}

	OutDocument = std::move(Document);
	strOutError.clear();

	return true;
}

// 호출 위치 · CEffectCatalog::Find (반환값을 Loaded에 저장)
// SourceIterator 값이 g_DirectAuthoredSources.end()와 같은 경우 또는 SourceIterator->second가 null인 경우 nullptr를 반환한다. g_Effects에 EffectAssetId를 첫 인자로 넘겨 항목을 생성한다.
shared_ptr<const Client::EFFECT_DOCUMENT_DESC> Load_DirectAuthoredRuntimeDocument(
	const string& EffectAssetId, string& strOutError)
{
	const auto Existing = g_Effects.find(EffectAssetId);

	// 판단 1. Existing가 g_Effects의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (Existing != g_Effects.end())
	{
		strOutError.clear();
		return Existing->second;
	}

	const auto SourceIterator = g_DirectAuthoredSources.find(EffectAssetId);

	// 판단 2. g_DirectAuthoredSources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (SourceIterator == g_DirectAuthoredSources.end() || nullptr == SourceIterator->second)
	{
		strOutError = "direct authored runtime metadata is absent";
		return nullptr;
	}

	EFFECT_DOCUMENT_DESC Document;

	if (!Parse_DirectAuthoredRuntimeDocument(
			EffectAssetId,
			*SourceIterator->second,
			DOCUMENT_READ_MODE::PRODUCT,
			Document,
			strOutError))
	{
		return nullptr;
	}

	shared_ptr<const EFFECT_DOCUMENT_DESC> Committed =
		std::make_shared<const EFFECT_DOCUMENT_DESC>(std::move(Document));
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> SourceProjection;

	if (CEffectDocumentCodec::Requires_DocumentOwnedRuntimeProjection(*Committed))
	{
		if (!CEffectVisualProgramCorpusCodec::Create_DocumentOwnedRuntimeProjection(
				Committed,
				SourceProjection,
				strOutError) ||
			nullptr == SourceProjection || !SourceProjection->Is_Valid() ||
			SourceProjection->Get_EffectAssetId() != EffectAssetId ||
			SourceProjection->Get_ProjectionKind() != EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
			SourceProjection->Get_DocumentShared().get() != Committed.get())
		{
			if (strOutError.empty())
			{
				strOutError = "source-owned runtime projection is invalid";
			}

			return nullptr;
		}
	}

	const auto [Iterator, Inserted] = g_Effects.emplace(EffectAssetId, std::move(Committed));

	if (!Inserted)
	{
		strOutError = "direct authored runtime cache identity is duplicate";
		return nullptr;
	}

	// 판단 3. g_VisualProjections의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 g_Effects.erase을 호출한다.
	if (nullptr != SourceProjection && !g_VisualProjections.emplace(EffectAssetId, std::move(SourceProjection)).second)
	{
		g_Effects.erase(Iterator);
		strOutError = "source-owned runtime projection identity is duplicate";
		return nullptr;
	}

	strOutError.clear();

	return Iterator->second;
}
NS_END

using namespace Client::EffectCatalogSource;

NS_BEGIN(Client)
// UINT64_MAX 값이 g_iRuntimeRevision와 같은 경우 false를 반환한다. StagedDirectAuthoredSources의 내용을 g_DirectAuthoredSources로 이동해 보관한다. CEffectMaterialProgramRegistry::Create_Empty에 iStagedCatalogRevision, Error를 인자로 전달한다.
bool_t CEffectCatalog::Load(string& strOutStatus)
{
	// CEffectCatalog::Load의 StatusGuard에서 Target, Previous를 함께 보관한다.
	struct STATUS_ROLLBACK_GUARD final
	{
		string& Target;
		string Previous;
		bool_t bCommitted = false;
		// bCommitted가 설정되기 전에 범위를 벗어나면 Previous에 보관한 이전 값을 Target에 되돌린다.
		~STATUS_ROLLBACK_GUARD()
		{
			if (!bCommitted)
			{
				Target = std::move(Previous);
			}
		}
	} StatusGuard{g_strStatus, g_strStatus};

	if (UINT64_MAX == g_iRuntimeRevision)
	{
		strOutStatus = "Effect source catalog revision is exhausted.";
		g_strStatus = strOutStatus;
		return false;
	}

	const uint64_t iStagedCatalogRevision = g_iRuntimeRevision + 1u;
	DOCUMENT_SOURCES StagedDirectAuthoredSources;
	string Error;

	if (!Stage_ProductCatalog(StagedDirectAuthoredSources, Error))
	{
		strOutStatus = "Effect product index rejected: " + Error;
		g_strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const CEffectMaterialProgramRegistry> StagedMaterialProgramRegistry =
		CEffectMaterialProgramRegistry::Create_Empty(iStagedCatalogRevision, iStagedCatalogRevision, Error);

	if (nullptr == StagedMaterialProgramRegistry)
	{
		strOutStatus = "Empty Effect material registry could not be created: " + Error;
		g_strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const EFFECT_VISUAL_PROGRAM_CORPUS> StagedVisualProgramCorpus =
		std::make_shared<const EFFECT_VISUAL_PROGRAM_CORPUS>();

	map<string, string, std::less<>> stagedAliases;

	for (const auto& [id, source] : StagedDirectAuthoredSources)
	{
		const auto stem = source->DocumentPath.stem().stem().string();

		// 판단 1. 직접 저작 파일의 이름과 실제 자산 ID가 달라도 별칭이 기존 등록 키와 부딪히면 안 된다. 리비전과 재질 레지스트리 후보까지 준비된 뒤에 카탈로그를 교체한다.
		if (stem != id)
		{
			if (StagedDirectAuthoredSources.contains(stem))
			{
				strOutStatus = g_strStatus = "Effect filename conflicts with another registered ID: " + stem;
				return false;
			}

			stagedAliases.emplace(stem, id);
		}
	}

	// 새 목록을 모두 확인한 뒤 이전 문서와 원문 기반 미리보기 상태를 함께 비운다.
	g_Effects.clear();
	g_DirectAuthoredSources = std::move(StagedDirectAuthoredSources);
	g_AuthoredFileAliases = std::move(stagedAliases);
	g_Assemblies.clear();
	g_Components.clear();
	g_RuntimeAuthorities.clear();
	g_RuntimeProgramEntries.clear();
	g_pVisualProgramCorpus = std::move(StagedVisualProgramCorpus);
	g_VisualPrograms.clear();
	g_VisualProjections.clear();
	g_ScreenOverlayProductBindings.clear();
	g_pMaterialProgramRegistry = std::move(StagedMaterialProgramRegistry);
	g_iRuntimeRevision = iStagedCatalogRevision;
	g_iCatalogOwnerThreadId = static_cast<uint32_t>(GetCurrentThreadId());
	g_strStatus = "Loaded " + std::to_string(g_DirectAuthoredSources.size()) +
				  " published Effects from Data/Effects/EffectCatalog.json.lbin (pending first use=" +
				  std::to_string(g_DirectAuthoredSources.size()) + ", material bindings=0, visual projections=0).";
	strOutStatus = g_strStatus;
	StatusGuard.bCommitted = true;

	return true;
}

// OutRequest.iCatalogRevision에 iCapturedCatalogRevision 값을 기록한다. Registry가 관리하는 상태의 조회를 Get_CatalogRevision에 맡긴다.
bool_t CEffectCatalog::Capture_ProductLoadStageRequest(
	const string& strEffectAssetId, EFFECT_PRODUCT_LOAD_STAGE_REQUEST& OutRequest, string& strOutStatus)
{
	OutRequest = {};

	if (0u == g_iRuntimeRevision || strEffectAssetId.empty() ||
		g_iCatalogOwnerThreadId != static_cast<uint32_t>(GetCurrentThreadId()))
	{
		strOutStatus = "Product Effect load-stage capture requires the catalog owner thread.";
		return false;
	}

	const uint64_t iCapturedCatalogRevision = g_iRuntimeRevision;
	const auto Source = g_DirectAuthoredSources.find(strEffectAssetId);

	// 판단 1. Source->second의 멤버 DocumentPath에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (Source == g_DirectAuthoredSources.end() || nullptr == Source->second || Source->second->DocumentPath.empty())
	{
		strOutStatus = "Product Effect load-stage source registration is unavailable: " + strEffectAssetId;
		return false;
	}

	const shared_ptr<const CEffectMaterialProgramRegistry> Registry = g_pMaterialProgramRegistry;

	if (nullptr == Registry || Registry->Get_CatalogRevision() != iCapturedCatalogRevision ||
		0u == Registry->Get_GenerationId())
	{
		strOutStatus = "Product Effect load-stage material registry is unavailable or stale: " + strEffectAssetId;
		return false;
	}

	shared_ptr<const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING> Overlay;
	const auto OverlayBinding = g_ScreenOverlayProductBindings.find(strEffectAssetId);

	// 판단 2. OverlayBinding가 g_ScreenOverlayProductBindings의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (OverlayBinding != g_ScreenOverlayProductBindings.end())
	{
		Overlay = OverlayBinding->second;

		if (nullptr == Overlay || Overlay->strEffectAssetId != strEffectAssetId)
		{
			strOutStatus = "Product Effect load-stage screen-overlay identity is invalid: " + strEffectAssetId;
			return false;
		}
	}

	OutRequest.iCatalogRevision = iCapturedCatalogRevision;
	OutRequest.strEffectAssetId = strEffectAssetId;
	OutRequest.DocumentPath = Source->second->DocumentPath;
	OutRequest.pSourceRegistrationIdentity = Source->second;

	const auto Document = g_Effects.find(strEffectAssetId);

	if (Document != g_Effects.end())
	{
		OutRequest.pExpectedDocument = Document->second;
	}

	const auto Projection = g_VisualProjections.find(strEffectAssetId);

	if (Projection != g_VisualProjections.end())
	{
		OutRequest.pExpectedVisualProjection = Projection->second;
	}

	if (nullptr != OutRequest.pExpectedVisualProjection && nullptr == OutRequest.pExpectedDocument)
	{
		OutRequest = {};
		strOutStatus = "Product Effect load-stage projection has no loaded document: " + strEffectAssetId;
		return false;
	}

	OutRequest.pMaterialProgramRegistry = Registry;
	OutRequest.pScreenOverlayBinding = std::move(Overlay);
	strOutStatus = "Captured Product Effect load-stage source: " + strEffectAssetId;

	return true;
}

// 메인 스레드가 요청을 만들 때 묶어 둔 문서와 재질·화면 효과가 같은 카탈로그에 속해야 한다.
static bool_t Validate_ProductLoadRequest(const EFFECT_PRODUCT_LOAD_STAGE_REQUEST& Request, string& strOutStatus)
{
	if (0u == Request.iCatalogRevision || Request.strEffectAssetId.empty() || Request.DocumentPath.empty() ||
		nullptr == Request.pSourceRegistrationIdentity ||
		Request.DocumentPath != Request.pSourceRegistrationIdentity->DocumentPath ||
		nullptr == Request.pMaterialProgramRegistry)
	{
		strOutStatus = "Product Effect load-stage request is invalid.";
		return false;
	}

	if (Request.pMaterialProgramRegistry->Get_CatalogRevision() != Request.iCatalogRevision ||
		0u == Request.pMaterialProgramRegistry->Get_GenerationId() ||
		(nullptr != Request.pExpectedVisualProjection && nullptr == Request.pExpectedDocument) ||
		(nullptr != Request.pScreenOverlayBinding &&
		 Request.pScreenOverlayBinding->strEffectAssetId != Request.strEffectAssetId))
	{
		strOutStatus = "Product Effect load-stage captured dependency identity is invalid.";
		return false;
	}

	return true;
}

// 이미 읽은 문서는 같은 ID와 같은 문서 인스턴스를 참조하는 렌더링 정보까지 함께 재사용한다.
static bool_t Reuse_LoadedProductDocument(EFFECT_PRODUCT_LOAD_STAGE_RESULT& Staged, string& strOutStatus)
{
	const auto& Request = Staged.Request;

	if (Request.pExpectedDocument->strEffectAssetId != Request.strEffectAssetId ||
		(nullptr != Request.pExpectedVisualProjection &&
		 Request.pExpectedVisualProjection->Get_DocumentShared().get() != Request.pExpectedDocument.get()))
	{
		strOutStatus = "Product Effect loaded-stage identity is invalid.";
		return false;
	}

	Staged.pDocument = Request.pExpectedDocument;
	Staged.pVisualProjection = Request.pExpectedVisualProjection;

	return true;
}

// 작업자가 읽은 게시본을 반영 중에 교체하지 못하도록 결과가 읽기 핸들을 보유한다.
static bool_t Open_ProductDocument(EFFECT_PRODUCT_LOAD_STAGE_RESULT& Staged, string& strOutStatus)
{
	auto& Request = Staged.Request;
	const auto binary = CLoading_EffectIndex::Get_BinaryPath(Request.DocumentPath);
	auto Lease = std::make_shared<EFFECT_PRODUCT_LOAD_SOURCE_LEASE>();
	Lease->Handle = CreateFileW(
		binary.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_FLAG_SEQUENTIAL_SCAN,
		nullptr);

	if (Lease->Handle == INVALID_HANDLE_VALUE)
	{
		strOutStatus = "Product Effect worker cannot lock source for reading: " + Request.strEffectAssetId +
					   " (Windows error " + std::to_string(GetLastError()) + ")";
		return false;
	}

	error_code Error;
	const auto SourceByteCount = std::filesystem::file_size(binary, Error);

	if (Error || SourceByteCount == 0u)
	{
		strOutStatus = "Product Effect worker source is missing or empty: " + Request.strEffectAssetId;
		return false;
	}

	const auto SourceWriteTime = std::filesystem::last_write_time(binary, Error);

	if (Error || (Request.iSourceByteCount != 0u &&
				  (Request.iSourceByteCount != SourceByteCount || Request.SourceWriteTime != SourceWriteTime)))
	{
		strOutStatus = "Product Effect source changed before worker staging: " + Request.strEffectAssetId;
		return false;
	}

	Request.iSourceByteCount = SourceByteCount;
	Request.SourceWriteTime = SourceWriteTime;
	// 판단 1. 메인 스레드가 반영을 확인할 때까지 작업자도 이 결과를 소유한다.
	Staged.pSourceReadLease = std::move(Lease);

	return true;
}

// 파일을 열 때 기록한 크기와 수정 시각을 파싱 직후 다시 확인한다.
static bool_t Verify_ProductDocumentSource(const EFFECT_PRODUCT_LOAD_STAGE_REQUEST& Request, string& strOutStatus)
{
	const auto binary = CLoading_EffectIndex::Get_BinaryPath(Request.DocumentPath);
	error_code Error;

	if (std::filesystem::file_size(binary, Error) != Request.iSourceByteCount || Error ||
		std::filesystem::last_write_time(binary, Error) != Request.SourceWriteTime || Error)
	{
		strOutStatus = "Product Effect source changed during worker staging: " + Request.strEffectAssetId;
		return false;
	}

	return true;
}

static bool_t Prepare_ProductVisualProjection(EFFECT_PRODUCT_LOAD_STAGE_RESULT& Staged, string& strOutStatus)
{
	// 판단 1. 문서가 자체 렌더링 정보를 요구하는 경우에만 생성하고, 방금 읽은 문서와의 연결을 확인한다.
	if (!CEffectDocumentCodec::Requires_DocumentOwnedRuntimeProjection(*Staged.pDocument))
	{
		return true;
	}

	if (!CEffectVisualProgramCorpusCodec::Create_DocumentOwnedRuntimeProjection(
			Staged.pDocument,
			Staged.pVisualProjection,
			strOutStatus) ||
		nullptr == Staged.pVisualProjection || !Staged.pVisualProjection->Is_Valid() ||
		Staged.pVisualProjection->Get_EffectAssetId() != Staged.Request.strEffectAssetId ||
		Staged.pVisualProjection->Get_DocumentShared().get() != Staged.pDocument.get())
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Product Effect worker projection is invalid.";
		}

		return false;
	}

	return true;
}

// CLoading_Effect::Prepare_Target은 완성된 문서와 렌더링 정보로 장치 자원을 준비한다.
bool_t CEffectCatalog::Stage_ProductLoadTarget(
	const EFFECT_PRODUCT_LOAD_STAGE_REQUEST& Request,
	shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT>& OutResult,
	string& strOutStatus)
{
	// Engine::CProfilerScope profile(CGameInstance::Get().Get_Profiler(), "Effect.Prepare.Document");
	const EFFECT_SLOW_SCOPE_DIAGNOSTIC Timer{"V1.prepare.document", Request.strEffectAssetId, {}};
	OutResult.reset();

	if (!Validate_ProductLoadRequest(Request, strOutStatus))
	{
		return false;
	}

	// 판단 1. 어느 단계에서든 실패하면 임시 결과와 읽기 핸들을 함께 회수한다.
	auto Staged = std::make_shared<EFFECT_PRODUCT_LOAD_STAGE_RESULT>();
	Staged->Request = Request;

	if (nullptr != Request.pExpectedDocument)
	{
		if (!Reuse_LoadedProductDocument(*Staged, strOutStatus))
		{
			return false;
		}
	}
	else
	{
		if (!Open_ProductDocument(*Staged, strOutStatus))
		{
			return false;
		}

		EFFECT_DOCUMENT_DESC Document;

		if (!Parse_DirectAuthoredRuntimeDocument(
				Request.strEffectAssetId,
				*Request.pSourceRegistrationIdentity,
				DOCUMENT_READ_MODE::PRODUCT,
				Document,
				strOutStatus))
		{
			return false;
		}

		if (!Verify_ProductDocumentSource(Staged->Request, strOutStatus))
		{
			return false;
		}

		Staged->pDocument = std::make_shared<const EFFECT_DOCUMENT_DESC>(std::move(Document));

		if (!Prepare_ProductVisualProjection(*Staged, strOutStatus))
		{
			return false;
		}
	}

	OutResult = std::move(Staged);
	strOutStatus.clear();

	return true;
}
NS_END

// 유효한 커밋 확인 기록을 덮어쓰면 terminate한다. 이동이 허용된 경우 결과·게시 여부를 인계하고 Other의 기록을 무효화한다.
Client::EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT& Client::EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT::operator=(
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT&& Other) noexcept
{
	if (this == &Other)
	{
		return *this;
	}

	if (Is_Valid())
	{
		std::terminate();
	}

	m_pResult = std::move(Other.m_pResult);
	m_strPreviousCatalogStatus = std::move(Other.m_strPreviousCatalogStatus);
	m_bPublishedNewDocument = Other.m_bPublishedNewDocument;
	Other.Invalidate();

	return *this;
}

// 유효한 상태이며 m_bPublishedNewDocument가 설정되어 있을 때만 true를 반환한다.
bool Client::EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT::Has_NewPublication() const
{
	return Is_Valid() && m_bPublishedNewDocument;
}

// Other의 상태를 이동 대입 경로로 인계해 생성·대입에서 같은 소유권 이전 절차를 사용한다.
Client::EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT::EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT(
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT&& Other) noexcept
{
	*this = std::move(Other);
}

NS_BEGIN(Client)
// 로드 결과와 문서가 있고 요청의 카탈로그 리비전이 0이 아니며 이펙트 ID가 비어 있지 않은지 확인한다.
bool EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT::Is_Valid() const
{
	return nullptr != m_pResult && nullptr != m_pResult->pDocument && 0u != m_pResult->Request.iCatalogRevision &&
		   !m_pResult->Request.strEffectAssetId.empty();
}

// m_strPreviousCatalogStatus에 보관한 항목을 비운다. m_pResult의 참조를 해제한다.
void EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT::Invalidate() noexcept
{
	m_pResult.reset();
	m_strPreviousCatalogStatus.clear();
	m_bPublishedNewDocument = false;
}

bool_t CEffectCatalog::Commit_ProductLoadStage(
	const shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT>& pResult,
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT& OutCommitReceipt,
	shared_ptr<const EFFECT_DOCUMENT_DESC>& OutDocument,
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& OutVisualProjection,
	string& strOutStatus)
{
	OutDocument.reset();
	OutVisualProjection.reset();

	if (OutCommitReceipt.Is_Valid())
	{
		strOutStatus = "Product Effect load-stage output receipt is still unconsumed.";
		return false;
	}

	// 판단 1. 워커가 준비한 문서와 재질 레지스트리는 요청 당시의 카탈로그에 속한다. 소유 스레드·현재 버전·레지스트리 객체가 일치해야 공개 자료를 바꿀 수 있다.
	// 판단 1-1. 로드 결과 반영은 카탈로그 소유 스레드에서 현재 리비전에만 허용한다.
	// 결과 문서와 재질 레지스트리 객체까지 요청과 같아야 이전 작업이 현재 카탈로그를 덮지 않는다.
	if (nullptr == pResult || nullptr == pResult->pDocument || 0u == pResult->Request.iCatalogRevision ||
		pResult->Request.strEffectAssetId.empty() ||
		pResult->pDocument->strEffectAssetId != pResult->Request.strEffectAssetId ||
		g_iCatalogOwnerThreadId != static_cast<uint32_t>(GetCurrentThreadId()) ||
		g_iRuntimeRevision != pResult->Request.iCatalogRevision ||
		nullptr == pResult->Request.pMaterialProgramRegistry ||
		pResult->Request.pMaterialProgramRegistry->Get_CatalogRevision() != pResult->Request.iCatalogRevision ||
		g_pMaterialProgramRegistry.get() != pResult->Request.pMaterialProgramRegistry.get())
	{
		strOutStatus = "Product Effect load-stage commit is stale or invalid.";
		return false;
	}

	// 판단 1-1. 이미 공개된 문서를 재사용하면 같은 객체를 받아야 한다. 함께 받은 투영 정보도 같은 자산 ID와 문서 객체를 가리키는지 먼저 검사한다.
	// 판단 1-2. 요청 당시 문서·시각 투영을 실제 결과의 포인터와 대조한다.
	// 투영이 다른 자산이나 문서를 가리키면 해당 결과를 카탈로그에 넣지 않는다.
	if ((nullptr != pResult->Request.pExpectedVisualProjection && nullptr == pResult->Request.pExpectedDocument) ||
		(nullptr != pResult->Request.pExpectedDocument &&
		 pResult->pDocument.get() != pResult->Request.pExpectedDocument.get()) ||
		(nullptr != pResult->Request.pExpectedDocument &&
		 pResult->pVisualProjection.get() != pResult->Request.pExpectedVisualProjection.get()) ||
		(nullptr != pResult->pVisualProjection &&
		 (!pResult->pVisualProjection->Is_Valid() ||
		  pResult->pVisualProjection->Get_EffectAssetId() != pResult->Request.strEffectAssetId ||
		  pResult->pVisualProjection->Get_DocumentShared().get() != pResult->pDocument.get())))
	{
		strOutStatus = "Product Effect load-stage result identity is invalid.";
		return false;
	}

	const string& EffectAssetId = pResult->Request.strEffectAssetId;
	string CommittedStatus = "Committed Loader-worker Product Effect document: " + EffectAssetId;
	string CommittedOutStatus = CommittedStatus;
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT CommitReceipt;
	CommitReceipt.m_pResult = pResult;
	CommitReceipt.m_strPreviousCatalogStatus = g_strStatus;

	const auto Source = g_DirectAuthoredSources.find(EffectAssetId);

	// 판단 2. 같은 자산 ID가 가리키는 원본 등록과 경로를 다시 읽는다. 워커가 준비하는 사이 원본이 교체됐다면 준비 결과가 최신 등록을 덮어쓰지 않게 한다.
	if (Source == g_DirectAuthoredSources.end() || nullptr == Source->second ||
		Source->second.get() != pResult->Request.pSourceRegistrationIdentity.get() ||
		Source->second->DocumentPath != pResult->Request.DocumentPath)
	{
		strOutStatus = "Product Effect source registration changed during worker staging.";
		return false;
	}

	const auto CurrentOverlay = g_ScreenOverlayProductBindings.find(EffectAssetId);
	const bool_t bHasCurrentOverlay = CurrentOverlay != g_ScreenOverlayProductBindings.end();

	// 판단 2-1. 오버레이·문서·투영은 요청 시점의 존재 여부와 객체 주소를 대조한다. 중간에 새로 등록되거나 교체된 객체도 변경으로 다룬다.
	if (bHasCurrentOverlay != (nullptr != pResult->Request.pScreenOverlayBinding) ||
		(bHasCurrentOverlay && (nullptr == CurrentOverlay->second ||
								CurrentOverlay->second.get() != pResult->Request.pScreenOverlayBinding.get())))
	{
		strOutStatus = "Product Effect screen-overlay identity changed during worker staging.";
		return false;
	}

	const auto CurrentDocument = g_Effects.find(EffectAssetId);
	const bool_t bHasCurrentDocument = CurrentDocument != g_Effects.end();

	if (bHasCurrentDocument != (nullptr != pResult->Request.pExpectedDocument) ||
		(bHasCurrentDocument && CurrentDocument->second.get() != pResult->Request.pExpectedDocument.get()))
	{
		strOutStatus = "Product Effect document identity changed during worker staging.";
		return false;
	}

	const auto CurrentProjection = g_VisualProjections.find(EffectAssetId);
	const bool_t bHasCurrentProjection = CurrentProjection != g_VisualProjections.end();

	if (bHasCurrentProjection != (nullptr != pResult->Request.pExpectedVisualProjection) ||
		(bHasCurrentProjection && CurrentProjection->second.get() != pResult->Request.pExpectedVisualProjection.get()))
	{
		strOutStatus = "Product Effect projection identity changed during worker staging.";
		return false;
	}

	// 판단 3. 이미 있던 문서는 재사용한다. 처음 공개하는 문서만 워커가 원본 파일을 계속 잡고 있는지 확인하고, 이번 삽입을 되돌릴 수 있게 기록한다.
	if (!bHasCurrentDocument)
	{
		CommitReceipt.m_bPublishedNewDocument = true;

		if (nullptr == pResult->pSourceReadLease || pResult->pSourceReadLease->Handle == INVALID_HANDLE_VALUE ||
			0u == pResult->Request.iSourceByteCount)
		{
			strOutStatus = "Product Effect staged source has no retained read lease.";
			return false;
		}

		decltype(g_Effects)::iterator InsertedDocument;
		bool_t bDocumentInserted = false;

		try
		{
			std::tie(InsertedDocument, bDocumentInserted) = g_Effects.emplace(EffectAssetId, pResult->pDocument);
		}
		catch (const std::bad_alloc&)
		{
			strOutStatus.clear();
			return false;
		}
		catch (...)
		{
			strOutStatus.clear();
			return false;
		}

		if (!bDocumentInserted)
		{
			strOutStatus = "Product Effect staged document commit is duplicate.";
			return false;
		}

		if (nullptr != pResult->pVisualProjection)
		{
			try
			{
				// 판단 3-1. 투영 등록이 중복되거나 할당이 실패하면 방금 넣은 문서를 제거한다. 호출자는 문서와 투영이 함께 준비된 뒤에만 성공과 복구 정보를 받는다.
				if (!g_VisualProjections.emplace(EffectAssetId, pResult->pVisualProjection).second)
				{
					g_Effects.erase(InsertedDocument);
					strOutStatus = "Product Effect staged projection commit is duplicate.";
					return false;
				}
			}
			catch (const std::bad_alloc&)
			{
				g_Effects.erase(InsertedDocument);
				strOutStatus.clear();
				return false;
			}
			catch (...)
			{
				g_Effects.erase(InsertedDocument);
				strOutStatus.clear();
				return false;
			}
		}
	}

	OutDocument = pResult->pDocument;
	OutVisualProjection = pResult->pVisualProjection;
	g_strStatus.swap(CommittedStatus);
	strOutStatus.swap(CommittedOutStatus);
	OutCommitReceipt = std::move(CommitReceipt);

	return true;
}

// 커밋 확인 기록을 요청하지 않는 호출을 위해 지역 기록을 넘긴다. 문서·시각 투영 출력과 성공 여부는 상세 구현을 따른다.
bool_t CEffectCatalog::Commit_ProductLoadStage(
	const shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT>& pResult,
	shared_ptr<const EFFECT_DOCUMENT_DESC>& OutDocument,
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& OutVisualProjection,
	string& strOutStatus)
{
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT IgnoredReceipt;

	return Commit_ProductLoadStage(pResult, IgnoredReceipt, OutDocument, OutVisualProjection, strOutStatus);
}

// Request.pExpectedDocument가 유효한 경우 또는 Request.pExpectedVisualProjection가 유효한 경우 false를 반환한다. g_strStatus와 CommitReceipt.m_strPreviousCatalogStatus의 내용을 교환해 준비한 결과를 반영한다.
bool_t CEffectCatalog::Rollback_ProductLoadStage(
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT&& CommitReceipt, string& strOutStatus)
{
	if (!CommitReceipt.Is_Valid() || g_iCatalogOwnerThreadId != static_cast<uint32_t>(GetCurrentThreadId()))
	{
		strOutStatus = "Product Effect load-stage rollback receipt or owner is invalid.";
		return false;
	}

	const shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT>& Result = CommitReceipt.m_pResult;
	const EFFECT_PRODUCT_LOAD_STAGE_REQUEST& Request = Result->Request;
	const string& EffectAssetId = Request.strEffectAssetId;
	const auto Source = g_DirectAuthoredSources.find(EffectAssetId);
	const auto Document = g_Effects.find(EffectAssetId);
	const auto Projection = g_VisualProjections.find(EffectAssetId);
	const auto CurrentOverlay = g_ScreenOverlayProductBindings.find(EffectAssetId);
	const bool_t bHasProjection = Projection != g_VisualProjections.end();
	const bool_t bHasCurrentOverlay = CurrentOverlay != g_ScreenOverlayProductBindings.end();

	// 판단 1-1. 롤백은 리비전과 등록 원본·문서·투영·오버레이·재질 세대가 아직 해당 작업의 것일 때만 가능하다.
	// 하나라도 바뀌면 더 최근 결과를 되돌리지 않는다.
	if (g_iRuntimeRevision != Request.iCatalogRevision || Source == g_DirectAuthoredSources.end() ||
		nullptr == Source->second || Source->second.get() != Request.pSourceRegistrationIdentity.get() ||
		Source->second->DocumentPath != Request.DocumentPath || Document == g_Effects.end() ||
		Document->second.get() != Result->pDocument.get() || bHasProjection != (nullptr != Result->pVisualProjection) ||
		(bHasProjection && Projection->second.get() != Result->pVisualProjection.get()) ||
		bHasCurrentOverlay != (nullptr != Request.pScreenOverlayBinding) ||
		(bHasCurrentOverlay &&
		 (nullptr == CurrentOverlay->second || CurrentOverlay->second.get() != Request.pScreenOverlayBinding.get())) ||
		nullptr == Request.pMaterialProgramRegistry ||
		Request.pMaterialProgramRegistry->Get_CatalogRevision() != Request.iCatalogRevision ||
		0u == Request.pMaterialProgramRegistry->Get_GenerationId() ||
		g_pMaterialProgramRegistry.get() != Request.pMaterialProgramRegistry.get())
	{
		strOutStatus = "Product Effect load-stage rollback exact identity is stale.";
		return false;
	}

	if (!CommitReceipt.m_bPublishedNewDocument)
	{
		CommitReceipt.Invalidate();
		strOutStatus = "Product Effect load-stage reused catalog identities; rollback is a no-op.";
		return true;
	}

	if (nullptr != Request.pExpectedDocument || nullptr != Request.pExpectedVisualProjection)
	{
		strOutStatus = "Product Effect load-stage rollback publication receipt is inconsistent.";
		return false;
	}

	string RolledBackStatus = "Rolled back Loader-worker Product Effect catalog publication: " + EffectAssetId;

	if (bHasProjection)
	{
		g_VisualProjections.erase(Projection);
	}

	g_Effects.erase(Document);
	g_strStatus.swap(CommitReceipt.m_strPreviousCatalogStatus);
	CommitReceipt.Invalidate();
	strOutStatus.swap(RolledBackStatus);

	return true;
}

// 입력 strEffectAssetId로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutCandidate로 옮긴다.
bool_t CEffectCatalog::Stage_DebugDirectAuthoredReplacement(
	const string& strEffectAssetId,
	const std::filesystem::path& AuthoredPath,
	shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT>& OutCandidate,
	string& strOutStatus)
{
	OutCandidate.reset();
#if !defined(_DEBUG)
	(void)strEffectAssetId;
	(void)AuthoredPath;
	strOutStatus = "Direct authored runtime replacement is available only in a Debug Client.";
	return false;
#else
	if (!Validate_DebugCatalogOwnerThread(strOutStatus) || 0u == g_iRuntimeRevision || strEffectAssetId.empty())
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Effect source catalog is not loaded.";
		}

		return false;
	}

	const auto SourceIterator = g_DirectAuthoredSources.find(strEffectAssetId);
	// 판단 1. SourceIterator->second의 멤버 DocumentPath에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (SourceIterator == g_DirectAuthoredSources.end() || nullptr == SourceIterator->second ||
		g_Assemblies.contains(strEffectAssetId) || g_RuntimeAuthorities.contains(strEffectAssetId) ||
		g_RuntimeProgramEntries.contains(strEffectAssetId) || Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId))
	{
		strOutStatus = "Debug replacement target is not one direct-authored Product Effect.";
		return false;
	}

	std::filesystem::path CanonicalAuthoredPath;
	// 판단 2. Parse_DirectAuthoredRuntimeDocument도 strEffectAssetId를 사용하므로 먼저
	// Resolve_DebugDirectAuthoredDocumentPath의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve_DebugDirectAuthoredDocumentPath(strEffectAssetId, AuthoredPath, CanonicalAuthoredPath, strOutStatus))
	{
		return false;
	}

	DIRECT_AUTHORED_RUNTIME_SOURCE CandidateSource;
	CandidateSource.DocumentPath = std::move(CanonicalAuthoredPath);
	EFFECT_DOCUMENT_DESC ParsedDocument;
	string Error;
	if (!Parse_DirectAuthoredRuntimeDocument(
			strEffectAssetId,
			CandidateSource,
			DOCUMENT_READ_MODE::AUTHORING,
			ParsedDocument,
			Error))
	{
		strOutStatus = "Debug direct authored document rejected: " + Error;
		return false;
	}

	shared_ptr<const EFFECT_DOCUMENT_DESC> StagedDocument =
		std::make_shared<const EFFECT_DOCUMENT_DESC>(std::move(ParsedDocument));
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> StagedProjection;
	if (CEffectDocumentCodec::Requires_DocumentOwnedRuntimeProjection(*StagedDocument))
	{
		// 판단 2-1. 테스트용 원본 문서에서 만든 투영은 지정 자산의 어댑터 패킷이고 바로 그 임시 문서를 가리켜야 한다.
		// 생성 오류 또는 잘못된 투영을 상태 메시지로 돌려준다.
		if (!CEffectVisualProgramCorpusCodec::Create_DocumentOwnedRuntimeProjection(
				StagedDocument,
				StagedProjection,
				Error) ||
			nullptr == StagedProjection || !StagedProjection->Is_Valid() ||
			StagedProjection->Get_EffectAssetId() != strEffectAssetId ||
			StagedProjection->Get_ProjectionKind() != EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
			StagedProjection->Get_DocumentShared().get() != StagedDocument.get())
		{
			strOutStatus = "Debug source-owned runtime projection rejected: " +
						   (Error.empty() ? string("invalid projection identity") : Error);
			return false;
		}
	}

	const auto PreviousDocument = g_Effects.find(strEffectAssetId);
	const auto PreviousProjection = g_VisualProjections.find(strEffectAssetId);
	const bool_t bHadPreviousDocument = PreviousDocument != g_Effects.end();
	const bool_t bHadPreviousProjection = PreviousProjection != g_VisualProjections.end();
	const bool_t bPreviousDocumentRequiresProjection =
		bHadPreviousDocument && nullptr != PreviousDocument->second &&
		CEffectDocumentCodec::Requires_DocumentOwnedRuntimeProjection(*PreviousDocument->second);
	if (bHadPreviousProjection != bPreviousDocumentRequiresProjection)
	{
		strOutStatus = "Loaded direct-authored document/projection state is inconsistent.";
		return false;
	}

	shared_ptr<EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT> Staged(new EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT());
	Staged->m_strEffectAssetId = strEffectAssetId;
	Staged->m_iRuntimeRevision = g_iRuntimeRevision;
	Staged->m_iStagingThreadId = static_cast<uint32_t>(GetCurrentThreadId());
	Staged->m_ExpectedAuthoredSourcePath = SourceIterator->second->DocumentPath;
	Staged->m_bHadPreviousDocument = bHadPreviousDocument;
	Staged->m_bHadPreviousVisualProjection = bHadPreviousProjection;
	if (bHadPreviousDocument)
	{
		Staged->m_pPreviousDocument = PreviousDocument->second;
	}
	if (bHadPreviousProjection)
	{
		Staged->m_pPreviousVisualProjection = PreviousProjection->second;
	}
	Staged->m_pDocument = std::move(StagedDocument);
	Staged->m_pVisualProjection = std::move(StagedProjection);
	Staged->m_strPreviousCatalogStatus = g_strStatus;
	OutCandidate = std::move(Staged);
	strOutStatus = "Staged direct-authored runtime replacement for " + strEffectAssetId +
				   " at existing catalog revision " + std::to_string(g_iRuntimeRevision) + ".";
	return true;
#endif
}

// EffectAssetId를 키로 g_DirectAuthoredSources에서 대상 항목을 찾아 이후 처리 대상을 결정한다.
bool_t CEffectCatalog::Commit_DebugDirectAuthoredReplacement(
	const shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT>& pCandidate, string& strOutStatus)
{
#if !defined(_DEBUG)
	(void)pCandidate;
	strOutStatus = "Direct authored runtime replacement is available only in a Debug Client.";
	return false;
#else
	// 판단 1. pCandidate의 멤버 m_strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Validate_DebugCatalogOwnerThread(strOutStatus) || nullptr == pCandidate ||
		nullptr == pCandidate->m_pDocument || pCandidate->m_strEffectAssetId.empty() ||
		pCandidate->m_iStagingThreadId != static_cast<uint32_t>(GetCurrentThreadId()) ||
		pCandidate->m_iRuntimeRevision != g_iRuntimeRevision ||
		pCandidate->m_pDocument->strEffectAssetId != pCandidate->m_strEffectAssetId)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Debug direct authored replacement candidate is stale or invalid.";
		}

		return false;
	}

	const string& EffectAssetId = pCandidate->m_strEffectAssetId;
	const auto SourceIterator = g_DirectAuthoredSources.find(EffectAssetId);
	// 판단 2. g_DirectAuthoredSources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (SourceIterator == g_DirectAuthoredSources.end() || nullptr == SourceIterator->second ||
		SourceIterator->second->DocumentPath != pCandidate->m_ExpectedAuthoredSourcePath)
	{
		strOutStatus = "Debug direct authored replacement source metadata changed after staging.";
		return false;
	}

	const auto CurrentDocument = g_Effects.find(EffectAssetId);
	const auto CurrentProjection = g_VisualProjections.find(EffectAssetId);
	const bool_t bHasCurrentDocument = CurrentDocument != g_Effects.end();
	const bool_t bHasCurrentProjection = CurrentProjection != g_VisualProjections.end();
	if (bHasCurrentDocument != pCandidate->m_bHadPreviousDocument ||
		(bHasCurrentDocument && CurrentDocument->second.get() != pCandidate->m_pPreviousDocument.get()) ||
		bHasCurrentProjection != pCandidate->m_bHadPreviousVisualProjection ||
		(bHasCurrentProjection && CurrentProjection->second.get() != pCandidate->m_pPreviousVisualProjection.get()))
	{
		strOutStatus = "Debug direct authored runtime pointers changed after staging.";
		return false;
	}

	if (pCandidate->m_bHadPreviousDocument)
	{
		CurrentDocument->second = pCandidate->m_pDocument;
	}
	// 판단 3. g_Effects의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
	else if (!g_Effects.emplace(EffectAssetId, pCandidate->m_pDocument).second)
	{
		strOutStatus = "Debug direct authored document commit identity became duplicate.";
		return false;
	}

	if (nullptr != pCandidate->m_pVisualProjection)
	{
		if (pCandidate->m_bHadPreviousVisualProjection)
		{
			CurrentProjection->second = pCandidate->m_pVisualProjection;
		}
		else if (!g_VisualProjections.emplace(EffectAssetId, pCandidate->m_pVisualProjection).second)
		{
			if (pCandidate->m_bHadPreviousDocument)
			{
				g_Effects.find(EffectAssetId)->second = pCandidate->m_pPreviousDocument;
			}
			else
			{
				g_Effects.erase(EffectAssetId);
			}

			strOutStatus = "Debug direct authored projection commit identity became duplicate.";
			return false;
		}
	}
	else if (pCandidate->m_bHadPreviousVisualProjection)
	{
		g_VisualProjections.erase(CurrentProjection);
	}

	g_strStatus = "Debug hot-reloaded direct-authored Effect " + EffectAssetId + " at unchanged catalog revision " +
				  std::to_string(g_iRuntimeRevision) + "; active occurrences retained their previous document.";
	strOutStatus = g_strStatus;
	return true;
#endif
}

// 입력 strOutStatus를 Validate_DebugCatalogOwnerThread에 전달한다.
bool_t CEffectCatalog::Restore_DebugDirectAuthoredReplacement(
	const shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT>& pCandidate, string& strOutStatus)
{
#if !defined(_DEBUG)
	(void)pCandidate;
	strOutStatus = "Direct authored runtime replacement is available only in a Debug Client.";
	return false;
#else
	// 판단 1. pCandidate의 멤버 m_strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Validate_DebugCatalogOwnerThread(strOutStatus) || nullptr == pCandidate ||
		nullptr == pCandidate->m_pDocument ||
		pCandidate->m_iStagingThreadId != static_cast<uint32_t>(GetCurrentThreadId()) ||
		pCandidate->m_iRuntimeRevision != g_iRuntimeRevision)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Debug direct authored restore candidate is stale or invalid.";
		}

		return false;
	}

	const string& EffectAssetId = pCandidate->m_strEffectAssetId;
	const auto SourceIterator = g_DirectAuthoredSources.find(EffectAssetId);
	const auto CurrentDocument = g_Effects.find(EffectAssetId);
	const auto CurrentProjection = g_VisualProjections.find(EffectAssetId);
	const bool_t bHasCurrentProjection = CurrentProjection != g_VisualProjections.end();
	// 판단 2. g_DirectAuthoredSources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	// 판단 2-1. 직접 저작본을 복원할 때 원본 경로와 현재 문서/투영 포인터를 교체 당시 값과 비교한다.
	// 이후 다른 작업이 바꾼 값을 예전 포인터로 덮지 않는다.
	if (SourceIterator == g_DirectAuthoredSources.end() || nullptr == SourceIterator->second ||
		SourceIterator->second->DocumentPath != pCandidate->m_ExpectedAuthoredSourcePath ||
		CurrentDocument == g_Effects.end() || CurrentDocument->second.get() != pCandidate->m_pDocument.get() ||
		bHasCurrentProjection != (nullptr != pCandidate->m_pVisualProjection) ||
		(bHasCurrentProjection && CurrentProjection->second.get() != pCandidate->m_pVisualProjection.get()))
	{
		strOutStatus = "Debug direct authored replacement cannot restore changed runtime pointers.";
		return false;
	}

	if (pCandidate->m_bHadPreviousDocument)
	{
		CurrentDocument->second = pCandidate->m_pPreviousDocument;
	}
	else
	{
		g_Effects.erase(CurrentDocument);
	}

	if (pCandidate->m_bHadPreviousVisualProjection)
	{
		if (bHasCurrentProjection)
		{
			CurrentProjection->second = pCandidate->m_pPreviousVisualProjection;
		}
		else if (!g_VisualProjections.emplace(EffectAssetId, pCandidate->m_pPreviousVisualProjection).second)
		{
			if (pCandidate->m_bHadPreviousDocument)
			{
				g_Effects.find(EffectAssetId)->second = pCandidate->m_pDocument;
			}
			else
			{
				g_Effects.emplace(EffectAssetId, pCandidate->m_pDocument);
			}

			strOutStatus = "Debug direct authored previous projection restore became duplicate.";
			return false;
		}
	}
	else if (bHasCurrentProjection)
	{
		g_VisualProjections.erase(CurrentProjection);
	}

	g_strStatus = pCandidate->m_strPreviousCatalogStatus;
	strOutStatus = "Restored previous direct-authored runtime pointers for " + EffectAssetId + " at catalog revision " +
				   std::to_string(g_iRuntimeRevision) + ".";
	return true;
#endif
}

// 입력 strEffectAssetId로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutCandidate로 옮긴다.
bool_t CEffectCatalog::Stage_DebugDirectAuthoredRegistration(
	const string& strEffectAssetId,
	const std::filesystem::path& AuthoredPath,
	shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION>& OutCandidate,
	string& strOutStatus)
{
	OutCandidate.reset();
#if !defined(_DEBUG)
	(void)strEffectAssetId;
	(void)AuthoredPath;
	strOutStatus = "Direct authored runtime registration is available only in a Debug Client.";
	return false;
#else
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Validate_DebugCatalogOwnerThread(strOutStatus) || 0u == g_iRuntimeRevision || !Is_StableId(strEffectAssetId))
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Effect source catalog is not loaded.";
		}

		return false;
	}
	// 판단 1-1. 직접 저작 테스트 자산 ID는 문서·조립·컴포넌트·런타임 프로그램·화면 바인딩 어디에도 선점되어 있으면 안 된다.
	// 기존 카탈로그 항목이나 예약 ID와 충돌하면 등록을 거절한다.
	if (g_DirectAuthoredSources.contains(strEffectAssetId) || g_Effects.contains(strEffectAssetId) ||
		g_Assemblies.contains(strEffectAssetId) || g_Components.contains(strEffectAssetId) ||
		g_RuntimeAuthorities.contains(strEffectAssetId) || g_RuntimeProgramEntries.contains(strEffectAssetId) ||
		g_VisualPrograms.contains(strEffectAssetId) || g_VisualProjections.contains(strEffectAssetId) ||
		g_ScreenOverlayProductBindings.contains(strEffectAssetId) ||
		Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId))
	{
		strOutStatus = "Debug direct-authored registration target already exists in the loaded catalog.";
		return false;
	}

	std::filesystem::path CanonicalAuthoredPath;
	if (!Resolve_DebugDirectAuthoredDocumentPath(strEffectAssetId, AuthoredPath, CanonicalAuthoredPath, strOutStatus))
	{
		return false;
	}

	const std::filesystem::path CatalogPath =
		CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"EffectCatalog.json");
	string CatalogRawBefore;
	string Error;
	// 판단 2. Read_BoundedSourceFile도 CatalogPath를 사용하므로 먼저 Read_BoundedSourceFile의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (CatalogPath.empty() || !Read_BoundedSourceFile(CatalogPath, 16u * 1024u * 1024u, CatalogRawBefore, Error))
	{
		strOutStatus = "Debug source catalog read failed: " + Error;
		return false;
	}

	map<string, shared_ptr<const DIRECT_AUTHORED_RUNTIME_SOURCE>, std::less<>> StagedSources;
	map<string, shared_ptr<const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING>, std::less<>> StagedScreenOverlayBindings;
	if (!Stage_SourceDirectAuthoredCatalog(StagedSources, StagedScreenOverlayBindings, Error))
	{
		strOutStatus = "Debug registration source catalog rejected: " + Error;
		return false;
	}
	string CatalogRawAfter;
	if (!Read_BoundedSourceFile(CatalogPath, 16u * 1024u * 1024u, CatalogRawAfter, Error) ||
		CatalogRawAfter != CatalogRawBefore)
	{
		strOutStatus = "EffectCatalog changed while the registration candidate was staged.";
		return false;
	}
	if (StagedSources.size() != g_DirectAuthoredSources.size() + 1u)
	{
		strOutStatus = "Debug registration requires EffectCatalog to add exactly one direct-authored row.";
		return false;
	}
	const auto StagedTarget = StagedSources.find(strEffectAssetId);
	// 판단 3. StagedSources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (StagedTarget == StagedSources.end() || nullptr == StagedTarget->second ||
		StagedTarget->second->DocumentPath != CanonicalAuthoredPath)
	{
		strOutStatus = "Debug registration target path is not the one staged by EffectCatalog.";
		return false;
	}
	for (const auto& [ExistingId, ExistingSource] : g_DirectAuthoredSources)
	{
		const auto CandidateSource = StagedSources.find(ExistingId);

		if (nullptr == ExistingSource || CandidateSource == StagedSources.end() || nullptr == CandidateSource->second ||
			CandidateSource->second->DocumentPath != ExistingSource->DocumentPath)
		{
			strOutStatus = "Debug registration refuses a changed existing direct-authored row: " + ExistingId;
			return false;
		}
	}
	const auto ScreenOverlayEquals =
		[](const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING& Left, const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING& Right)
	{
		if (Left.iByteCount != Right.iByteCount || Left.strEffectAssetId != Right.strEffectAssetId ||
			Left.strPresentationId != Right.strPresentationId || Left.strSha256 != Right.strSha256 ||
			Left.strUtf8Json != Right.strUtf8Json || Left.Resources.size() != Right.Resources.size())
		{
			return false;
		}

		for (size_t iResource = 0u; iResource < Left.Resources.size(); ++iResource)
		{
			const auto& LeftResource = Left.Resources[iResource];
			const auto& RightResource = Right.Resources[iResource];

			if (LeftResource.iByteCount != RightResource.iByteCount ||
				LeftResource.strAssetId != RightResource.strAssetId ||
				LeftResource.strSha256 != RightResource.strSha256)
			{
				return false;
			}
		}

		return true;
	};
	if (StagedScreenOverlayBindings.size() != g_ScreenOverlayProductBindings.size() ||
		StagedScreenOverlayBindings.contains(strEffectAssetId))
	{
		strOutStatus = "Debug registration cannot add or remove screen-overlay ownership.";
		return false;
	}
	for (const auto& [ExistingId, ExistingBinding] : g_ScreenOverlayProductBindings)
	{
		const auto CandidateBinding = StagedScreenOverlayBindings.find(ExistingId);

		if (nullptr == ExistingBinding || CandidateBinding == StagedScreenOverlayBindings.end() ||
			nullptr == CandidateBinding->second || !ScreenOverlayEquals(*ExistingBinding, *CandidateBinding->second))
		{
			strOutStatus = "Debug registration refuses changed screen-overlay ownership: " + ExistingId;
			return false;
		}
	}

	EFFECT_DOCUMENT_DESC ParsedDocument;
	if (!Parse_DirectAuthoredRuntimeDocument(
			strEffectAssetId,
			*StagedTarget->second,
			DOCUMENT_READ_MODE::AUTHORING,
			ParsedDocument,
			Error))
	{
		strOutStatus = "Debug direct-authored registration document rejected: " + Error;
		return false;
	}
	shared_ptr<const EFFECT_DOCUMENT_DESC> StagedDocument =
		std::make_shared<const EFFECT_DOCUMENT_DESC>(std::move(ParsedDocument));
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> StagedProjection;
	if (CEffectDocumentCodec::Requires_DocumentOwnedRuntimeProjection(*StagedDocument))
	{
		if (!CEffectVisualProgramCorpusCodec::Create_DocumentOwnedRuntimeProjection(
				StagedDocument,
				StagedProjection,
				Error) ||
			nullptr == StagedProjection || !StagedProjection->Is_Valid() ||
			StagedProjection->Get_EffectAssetId() != strEffectAssetId ||
			StagedProjection->Get_ProjectionKind() != EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
			StagedProjection->Get_DocumentShared().get() != StagedDocument.get())
		{
			strOutStatus = "Debug registration source-owned projection rejected: " +
						   (Error.empty() ? string("invalid projection identity") : Error);
			return false;
		}
	}

	shared_ptr<EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION> Staged(new EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION());
	Staged->m_strEffectAssetId = strEffectAssetId;
	Staged->m_iRuntimeRevision = g_iRuntimeRevision;
	Staged->m_iStagingThreadId = static_cast<uint32_t>(GetCurrentThreadId());
	Staged->m_ExpectedAuthoredSourcePath = std::move(CanonicalAuthoredPath);
	Staged->m_strExpectedSourceCatalogRawBytes = std::move(CatalogRawAfter);
	Staged->m_pDocument = std::move(StagedDocument);
	Staged->m_pVisualProjection = std::move(StagedProjection);
	Staged->m_strPreviousCatalogStatus = g_strStatus;
	OutCandidate = std::move(Staged);
	strOutStatus = "Staged one direct-authored catalog registration for " + strEffectAssetId +
				   " at existing catalog revision " + std::to_string(g_iRuntimeRevision) + ".";
	return true;
#endif
}

// 입력 strOutStatus를 Validate_DebugCatalogOwnerThread에 전달한다.
bool_t CEffectCatalog::Commit_DebugDirectAuthoredRegistration(
	const shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION>& pCandidate, string& strOutStatus)
{
#if !defined(_DEBUG)
	(void)pCandidate;
	strOutStatus = "Direct authored runtime registration is available only in a Debug Client.";
	return false;
#else
	// 판단 1. pCandidate의 멤버 m_strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Validate_DebugCatalogOwnerThread(strOutStatus) || nullptr == pCandidate ||
		nullptr == pCandidate->m_pDocument || pCandidate->m_strEffectAssetId.empty() ||
		pCandidate->m_iStagingThreadId != static_cast<uint32_t>(GetCurrentThreadId()) ||
		pCandidate->m_iRuntimeRevision != g_iRuntimeRevision ||
		pCandidate->m_pDocument->strEffectAssetId != pCandidate->m_strEffectAssetId)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Debug direct-authored registration candidate is stale or invalid.";
		}

		return false;
	}
	const string& EffectAssetId = pCandidate->m_strEffectAssetId;
	if (g_DirectAuthoredSources.contains(EffectAssetId) || g_Effects.contains(EffectAssetId) ||
		g_Assemblies.contains(EffectAssetId) || g_Components.contains(EffectAssetId) ||
		g_RuntimeAuthorities.contains(EffectAssetId) || g_RuntimeProgramEntries.contains(EffectAssetId) ||
		g_VisualPrograms.contains(EffectAssetId) || g_VisualProjections.contains(EffectAssetId) ||
		g_ScreenOverlayProductBindings.contains(EffectAssetId))
	{
		strOutStatus = "Debug direct-authored registration identity became duplicate.";
		return false;
	}
	const std::filesystem::path CatalogPath =
		CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"EffectCatalog.json");
	string CurrentCatalogRaw;
	string Error;
	if (CatalogPath.empty() || !Read_BoundedSourceFile(CatalogPath, 16u * 1024u * 1024u, CurrentCatalogRaw, Error) ||
		CurrentCatalogRaw != pCandidate->m_strExpectedSourceCatalogRawBytes)
	{
		strOutStatus = "EffectCatalog changed after direct-authored registration staging.";
		return false;
	}

	auto Source = std::make_shared<DIRECT_AUTHORED_RUNTIME_SOURCE>();
	Source->DocumentPath = pCandidate->m_ExpectedAuthoredSourcePath;
	// 판단 2. g_DirectAuthoredSources의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
	if (!g_DirectAuthoredSources.emplace(EffectAssetId, std::move(Source)).second)
	{
		strOutStatus = "Debug direct-authored source registration became duplicate.";
		return false;
	}
	if (!g_Effects.emplace(EffectAssetId, pCandidate->m_pDocument).second)
	{
		g_DirectAuthoredSources.erase(EffectAssetId);
		strOutStatus = "Debug direct-authored document registration became duplicate.";
		return false;
	}
	if (nullptr != pCandidate->m_pVisualProjection &&
		!g_VisualProjections.emplace(EffectAssetId, pCandidate->m_pVisualProjection).second)
	{
		g_Effects.erase(EffectAssetId);
		g_DirectAuthoredSources.erase(EffectAssetId);
		strOutStatus = "Debug direct-authored projection registration became duplicate.";
		return false;
	}

	g_strStatus = "Debug registered direct-authored Effect " + EffectAssetId + " at unchanged catalog revision " +
				  std::to_string(g_iRuntimeRevision) + "; current-session Product prewarm is still required.";
	strOutStatus = g_strStatus;
	return true;
#endif
}

// g_Effects에서 Document에 해당하는 항목을 제거한다. 입력 strOutStatus를 Validate_DebugCatalogOwnerThread에 전달한다.
bool_t CEffectCatalog::Restore_DebugDirectAuthoredRegistration(
	const shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION>& pCandidate, string& strOutStatus)
{
#if !defined(_DEBUG)
	(void)pCandidate;
	strOutStatus = "Direct authored runtime registration is available only in a Debug Client.";
	return false;
#else
	// 판단 1. pCandidate의 멤버 m_strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Validate_DebugCatalogOwnerThread(strOutStatus) || nullptr == pCandidate ||
		nullptr == pCandidate->m_pDocument ||
		pCandidate->m_iStagingThreadId != static_cast<uint32_t>(GetCurrentThreadId()) ||
		pCandidate->m_iRuntimeRevision != g_iRuntimeRevision)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Debug direct-authored registration restore candidate is stale or invalid.";
		}

		return false;
	}
	const string& EffectAssetId = pCandidate->m_strEffectAssetId;
	const auto Source = g_DirectAuthoredSources.find(EffectAssetId);
	const auto Document = g_Effects.find(EffectAssetId);
	const auto Projection = g_VisualProjections.find(EffectAssetId);
	const bool_t bHasProjection = Projection != g_VisualProjections.end();
	if (Source == g_DirectAuthoredSources.end() || nullptr == Source->second ||
		Source->second->DocumentPath != pCandidate->m_ExpectedAuthoredSourcePath || Document == g_Effects.end() ||
		Document->second.get() != pCandidate->m_pDocument.get() ||
		bHasProjection != (nullptr != pCandidate->m_pVisualProjection) ||
		(bHasProjection && Projection->second.get() != pCandidate->m_pVisualProjection.get()))
	{
		strOutStatus = "Debug direct-authored registration cannot remove changed runtime pointers.";
		return false;
	}
	if (bHasProjection)
	{
		g_VisualProjections.erase(Projection);
	}
	g_Effects.erase(Document);
	g_DirectAuthoredSources.erase(Source);
	g_strStatus = pCandidate->m_strPreviousCatalogStatus;
	strOutStatus = "Removed the staged direct-authored registration for " + EffectAssetId + " at catalog revision " +
				   std::to_string(g_iRuntimeRevision) + ".";
	return true;
#endif
}

// 호출 위치 · CEffectCatalog::Find_VisualProjection
// strEffectAssetId를 키로 g_Effects에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<const Client::EFFECT_DOCUMENT_DESC> CEffectCatalog::Find(const string& strEffectAssetId)
{
	if (Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId))
	{
		return nullptr;
	}

	const auto Iterator = g_Effects.find(strEffectAssetId);

	// 판단 1. 특별 복구 자산 처리 뒤에는 현재 카탈로그에서 문서를 먼저 찾아 재사용한다. 새 로드가 필요해 실패한 경우에만 반환된 오류를 남긴다.
	if (g_Effects.end() != Iterator)
	{
		return Iterator->second;
	}

	string Error;
	const shared_ptr<const EFFECT_DOCUMENT_DESC> Loaded = Load_DirectAuthoredRuntimeDocument(strEffectAssetId, Error);

	if (nullptr == Loaded && !Error.empty())
	{
		g_strStatus = "Effect direct authored first-use load failed for " + strEffectAssetId + ": " + Error;
		OutputDebugStringA((g_strStatus + "\n").c_str());
	}

	return Loaded;
}

// 호출 위치 · CEffectPresentationService::Spawn(Effect_Presentation.cpp)
// strEffectAssetId를 키로 g_Effects에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<const Client::EFFECT_DOCUMENT_DESC> CEffectCatalog::Find_Loaded(const string& strEffectAssetId)
{
	if (Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId))
	{
		return nullptr;
	}

	const auto Iterator = g_Effects.find(strEffectAssetId);

	return g_Effects.end() == Iterator ? nullptr : Iterator->second;
}

// strEffectAssetId를 키로 g_Assemblies에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<const Client::EFFECT_ASSEMBLY_DESC> CEffectCatalog::Find_Assembly(const string& strEffectAssetId)
{
	if (Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId))
	{
		return nullptr;
	}

	const auto Iterator = g_Assemblies.find(strEffectAssetId);

	return g_Assemblies.end() == Iterator ? nullptr : Iterator->second;
}

// strComponentAssetId를 키로 g_Components에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<const Client::EFFECT_COMPONENT_DESC> CEffectCatalog::Find_Component(const string& strComponentAssetId)
{
	const auto Iterator = g_Components.find(strComponentAssetId);

	return g_Components.end() == Iterator ? nullptr : Iterator->second;
}

// 복원형 런타임 프로그램 ID는 별도 경로에 속하므로 바로 nullptr를 반환한다. 일반 에셋 ID만 현재 권위 데이터 표에서 조회한다.
shared_ptr<const Client::EFFECT_COMPILED_RUNTIME_DOCUMENT> CEffectCatalog::Find_RuntimeAuthority(
	const string& strEffectAssetId)
{
	if (Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId))
	{
		return nullptr;
	}

	const auto Iterator = g_RuntimeAuthorities.find(strEffectAssetId);

	return g_RuntimeAuthorities.end() == Iterator ? nullptr : Iterator->second;
}

// strEffectAssetId를 키로 g_RuntimeProgramEntries에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<const Client::EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> CEffectCatalog::Find_RuntimeProgramEntry(
	const string& strEffectAssetId)
{
	const auto Iterator = g_RuntimeProgramEntries.find(strEffectAssetId);

	return g_RuntimeProgramEntries.end() == Iterator ? nullptr : Iterator->second;
}

// Entry가 null인 경우 nullptr를 반환한다. 그 밖에는 Entry->Get_Program()를 반환한다.
shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> CEffectCatalog::Find_ReconstructedRuntimeProgram(
	const string& strEffectAssetId)
{
	const shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> Entry = Find_RuntimeProgramEntry(strEffectAssetId);

	return nullptr == Entry ? nullptr : Entry->Get_Program();
}

// g_pVisualProgramCorpus에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_CORPUS> CEffectCatalog::Find_VisualProgramCorpus()
{
	return g_pVisualProgramCorpus;
}

// strEffectAssetId를 키로 g_VisualPrograms에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<const Client::EFFECT_VISUAL_PROGRAM> CEffectCatalog::Find_VisualProgram(const string& strEffectAssetId)
{
	const auto Iterator = g_VisualPrograms.find(strEffectAssetId);

	return g_VisualPrograms.end() == Iterator ? nullptr : Iterator->second;
}

// strEffectAssetId를 키로 g_DirectAuthoredSources에서 존재 여부를 확인한다. 찾지 못하면 nullptr다.
shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> CEffectCatalog::Find_VisualProjection(
	const string& strEffectAssetId)
{
	if (g_DirectAuthoredSources.contains(strEffectAssetId) && !g_Effects.contains(strEffectAssetId))
	{
		(void)Find(strEffectAssetId);
	}

	const auto Iterator = g_VisualProjections.find(strEffectAssetId);

	return g_VisualProjections.end() == Iterator ? nullptr : Iterator->second;
}

// strEffectAssetId를 키로 g_VisualProjections에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> CEffectCatalog::Find_VisualProjection_Loaded(
	const string& strEffectAssetId)
{
	const auto Iterator = g_VisualProjections.find(strEffectAssetId);

	return g_VisualProjections.end() == Iterator ? nullptr : Iterator->second;
}

// strEffectAssetId를 키로 g_ScreenOverlayProductBindings에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<const Client::EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING> CEffectCatalog::Find_ScreenOverlayProductBinding(
	const string& strEffectAssetId)
{
	const auto Iterator = g_ScreenOverlayProductBindings.find(strEffectAssetId);

	return g_ScreenOverlayProductBindings.end() == Iterator ? nullptr : Iterator->second;
}

// 입력 strEffectAssetId로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutPreparation로 옮긴다.
bool_t CEffectCatalog::Prepare_ReconstructedRuntimeProgram(
	const string& strEffectAssetId,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& OutPreparation,
	string& strOutError)
{
	const shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> Entry = Find_RuntimeProgramEntry(strEffectAssetId);
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Program =
		nullptr == Entry ? nullptr : Entry->Get_Program();

	if (nullptr == Entry || nullptr == Program || Entry->Get_Identity().strEffectAssetId != strEffectAssetId ||
		Entry->Get_Identity().iCatalogRevision == 0u || Program->strRuntimeCatalogAssetId != strEffectAssetId ||
		Program->Admission.bRuntimeExecution || Program->Admission.bProduct)
	{
		strOutError = "Reconstructed Effect program is absent or has invalid admission.";
		return false;
	}

	constexpr array<string_view, 5u> EXPECTED_OWNER_EMITTER_IDS{
		"fx_pc_sdm_07.par_v_sdm_ink_spw_01::action-31470/stage-000/notify-000::FX_PC_SDM_07.par_v_sdm_ink_spw_01.particlespriteemitter_21",
		"fx_pc_sdm_07.par_v_sdm_ink_spw_01::action-31470/stage-000/notify-000::FX_PC_SDM_07.par_v_sdm_ink_spw_01.particlespriteemitter_1",
		"fx_pc_sdm_07.par_v_sdm_ink_spw_01::action-31470/stage-000/notify-000::FX_PC_SDM_07.par_v_sdm_ink_spw_01.particlespriteemitter_6",
		"fx_pc_sdm_07.par_v_sdm_ink_spw_01::action-31470/stage-000/notify-000::FX_PC_SDM_07.par_v_sdm_ink_spw_01.particlespriteemitter_0",
		"fx_pc_sdm_07.par_v_smd_onestroke_weapon_01::action-31470/stage-000/notify-014::FX_PC_SDM_07.par_v_smd_onestroke_weapon_01.particlespriteemitter_6"};
	vector<EFFECT_RECONSTRUCTED_ANCHOR_BINDING> AnchorRequests;
	set<string, std::less<>> RequestIds;

	// 판단 1. AnchorRequests에 넣을 값은 Program->Emitters의 각 항목에서 가져온다.
	for (const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : Program->Emitters)
	{
		// 판단 1-1. AnchorRequests에 넣을 값은 Emitter.AnchorRequests의 각 항목에서 가져온다.
		for (const EFFECT_RUNTIME_PROGRAM_ANCHOR_REQUEST& Request : Emitter.AnchorRequests)
		{
			const string ExpectedRequestId = Emitter.Row.strId + "::anchor:action-cue";

			// 판단 1-1-1. RequestIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (Request.strAnchorRequestId.empty() || Request.strRuntimeAnchorSlotId.empty() ||
				Request.strRuntimeBoneName.empty() || Request.strAnchorRequestId != ExpectedRequestId ||
				!RequestIds.insert(Request.strAnchorRequestId).second)
			{
				strOutError = "Reconstructed Effect typed AnchorRequest is invalid.";
				return false;
			}

			AnchorRequests.push_back({Emitter.Row.strId, Request});
		}
	}

	if (AnchorRequests.size() != EXPECTED_OWNER_EMITTER_IDS.size())
	{
		strOutError = "Reconstructed Effect typed AnchorRequest count is not frozen at 5.";
		return false;
	}

	for (size_t Index = 0u; Index < EXPECTED_OWNER_EMITTER_IDS.size(); ++Index)
	{
		const EFFECT_RECONSTRUCTED_ANCHOR_BINDING& Binding = AnchorRequests[Index];

		if (Binding.strOwnerEmitterId != EXPECTED_OWNER_EMITTER_IDS[Index] ||
			Binding.Request.strAnchorRequestId != Binding.strOwnerEmitterId + "::anchor:action-cue")
		{
			strOutError = "Reconstructed Effect typed AnchorRequest owner tuple is invalid.";
			return false;
		}
	}

	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> Staged(
		new EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION(Entry, std::move(AnchorRequests)));

	OutPreparation = std::move(Staged);
	strOutError.clear();

	return true;
}

bool_t CEffectReconstructedRuntimeBoundary::Prepare_Presentation(
	const string& strEffectAssetId,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& OutPreparation,
	string& strOutError)
{
	return CEffectCatalog::Prepare_ReconstructedRuntimeProgram(strEffectAssetId, OutPreparation, strOutError);
}

// CEffectCatalog::Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId) 검사를 통과한 경우 false를 반환한다.
bool_t CEffectReconstructedRuntimeBoundary::Admit_ProductSpawn(const string& strEffectAssetId, string& strOutError)
{
	if (CEffectCatalog::Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId))
	{
		strOutError = "Reconstructed Effect program is not Product-admitted for spawn.";
		return false;
	}

	strOutError.clear();

	return true;
}

// 직접 호출 · CEffectDocumentRenderer::Prepare_ReconstructedSourceRuntime(Effect_DocumentRenderer_Catalog.cpp)
// pPreparation의 내용을 m_pPreparation로 이동해 보관한다. pPreparation가 관리하는 상태의 조회를 Get_CatalogEntry에 맡긴다.
bool_t CEffectReconstructedRuntimeBoundary::Stage(
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
	const EFFECT_RECONSTRUCTED_RUNTIME_SEAM eSeam,
	string& strOutError)
{
	const shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> Entry =
		nullptr == pPreparation ? nullptr : pPreparation->Get_CatalogEntry();
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Program =
		nullptr == pPreparation ? nullptr : pPreparation->Get_Program();
	const EFFECT_RUNTIME_PROGRAM_CATALOG_IDENTITY* Identity = nullptr == Entry ? nullptr : &Entry->Get_Identity();

	// 판단 1-1. 이 실행 경계는 지정한 도화가 프로그램의 리비전·후보 해시와 방출기·스케줄·모듈·분포를 전제로 한다.
	// 준비 앵커와 비제품 실행 권한까지 확인해야 호출을 받는다.
	if (eSeam >= EFFECT_RECONSTRUCTED_RUNTIME_SEAM::END || nullptr == Entry || nullptr == Program ||
		nullptr == Identity || 0u == Identity->iCatalogRevision ||
		Identity->strEffectAssetId != "effect.artist.skill.31470" ||
		Identity->strProgramId != Program->Identity.strProgramId ||
		Identity->strProgramSha256 != Program->Identity.strProgramSha256 ||
		Identity->strCandidateRawSha256 != Program->Identity.strCandidateRawSha256 || Program->Emitters.size() != 35u ||
		Program->ActionSchedules.size() != 7u || Program->Modules.size() != 399u ||
		Program->Distributions.size() != 629u || pPreparation->Get_AnchorRequests().size() != 5u ||
		Program->Admission.bRuntimeExecution || Program->Admission.bProduct)
	{
		strOutError = "Reconstructed Effect preparation is invalid for the runtime seam.";
		return false;
	}

	m_pPreparation = std::move(pPreparation);
	strOutError.clear();

	return true;
}

// 별도 스테이징 상태가 없을 때만 일반 실행을 허용한다. 스테이징이 실행을 막고 있으면 사유를 반환한다.
bool_t CEffectReconstructedRuntimeBoundary::Admit_Execution(string& strOutError) const
{
	if (!Is_Staged())
	{
		strOutError.clear();
		return true;
	}

	strOutError = "Reconstructed Effect execution is not admitted.";

	return false;
}

// 스테이징된 복원 자료가 일반 표현 제출 경계로 넘어갈 수 있는지 확인하고 차단 상태의 이유를 전달한다.
bool_t CEffectReconstructedRuntimeBoundary::Admit_Submit(string& strOutError) const
{
	if (!Is_Staged())
	{
		strOutError.clear();
		return true;
	}

	strOutError = "Reconstructed Effect presentation submit is not admitted.";

	return false;
}

// 스테이징한 복원 자료가 일반 렌더 경로로 들어오는지 검사한다. 스테이징 상태가 없으면 정상 렌더를 허용한다.
bool_t CEffectReconstructedRuntimeBoundary::Admit_Render(string& strOutError) const
{
	if (!Is_Staged())
	{
		strOutError.clear();
		return true;
	}

	strOutError = "Reconstructed Effect rendering is not admitted.";

	return false;
}

// 호출 위치 · CAnimation_Tool::Consume_EffectTransfer(Animation_Tool.cpp)
// strEffectAssetId를 키로 g_Effects에서 존재 여부를 확인한다.
bool_t CEffectCatalog::Contains(const string& strEffectAssetId)
{
	if (Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId))
	{
		return false;
	}

	return g_Effects.contains(strEffectAssetId) || g_DirectAuthoredSources.contains(strEffectAssetId);
}

// strEffectAssetId가 비어 있는 경우 false를 반환한다. false 값을 인자 bOutContains에 기록한다. StagedSources의 contains(strEffectAssetId) 결과를 bOutContains에 기록한다.
bool_t CEffectCatalog::Try_ContainsSourceRegistrationFresh(
	const string& strEffectAssetId, bool_t& bOutContains, string& strOutStatus)
{
	bOutContains = false;

	// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strEffectAssetId.empty())
	{
		strOutStatus = "Fresh Effect source membership requires one stable Effect ID.";
		return false;
	}

	map<string, shared_ptr<const DIRECT_AUTHORED_RUNTIME_SOURCE>, std::less<>> StagedSources;
	map<string, shared_ptr<const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING>, std::less<>> StagedScreenOverlayBindings;
	string Error;

	if (!Stage_SourceDirectAuthoredCatalog(StagedSources, StagedScreenOverlayBindings, Error))
	{
		strOutStatus = "Fresh Effect source catalog preflight failed: " + Error;
		return false;
	}

	bOutContains = StagedSources.contains(strEffectAssetId);
	strOutStatus = bOutContains ? ("Fresh Effect source catalog contains " + strEffectAssetId + ".")
								: ("Fresh Effect source catalog does not contain " + strEffectAssetId + ".");

	return true;
}

// strEffectAssetId를 g_DirectAuthoredSources의 contains에 넘겨 그 결과를 반환한다.
bool_t CEffectCatalog::Is_DirectAuthoredDocument(const string& strEffectAssetId)
{
	return g_DirectAuthoredSources.contains(strEffectAssetId);
}

std::filesystem::path CEffectCatalog::Get_DirectAuthoredPath(const string& assetId)
{
	const auto found = g_DirectAuthoredSources.find(assetId);

	// 판단 1. found가 g_DirectAuthoredSources의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (found != g_DirectAuthoredSources.end())
	{
		return found->second->DocumentPath;
	}

	// 판단 2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableId(assetId) || g_AuthoredFileAliases.contains(assetId))
	{
		return {};
	}

	return CEffectAuthoringPaths::Resolve(
		CProjectDataRoot::Resolve(std::filesystem::path("Effects/Authored") / (assetId + ".effect.json")));
}

string CEffectCatalog::Get_AssetIdForAuthoredStem(string stem)
{
	const auto found = g_AuthoredFileAliases.find(stem);

	// 판단 1. found가 g_AuthoredFileAliases의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (found != g_AuthoredFileAliases.end())
	{
		return found->second;
	}

	// 판단 2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableId(stem))
	{
		return {};
	}

	const auto path = CProjectDataRoot::Resolve(std::filesystem::path("Effects/Authored") / (stem + ".effect.json"));

	return CEffectAuthoringPaths::Get_AssetId(path);
}

// 복원형 프로그램 ID를 제외하고 일반 런타임 권위 데이터 목록에 해당 에셋 ID가 설치됐는지 확인한다.
bool_t CEffectCatalog::Contains_RuntimeAuthority(const string& strEffectAssetId)
{
	if (Is_ReconstructedRuntimeProgramAssetId(strEffectAssetId))
	{
		return false;
	}

	return g_RuntimeAuthorities.contains(strEffectAssetId);
}

// strEffectAssetId를 g_RuntimeProgramEntries의 contains에 넘겨 그 결과를 반환한다.
bool_t CEffectCatalog::Contains_ReconstructedRuntimeProgram(const string& strEffectAssetId)
{
	return g_RuntimeProgramEntries.contains(strEffectAssetId);
}

// strEffectAssetId 값이 "effect.artist.skill.31470"와 같은지 확인한다.
bool_t CEffectCatalog::Is_ReconstructedRuntimeProgramAssetId(const string& strEffectAssetId)
{
	return strEffectAssetId == "effect.artist.skill.31470";
}

// AssetId 항목을 Result 끝에 추가해 수집한 순서를 보존한다.
vector<string> CEffectCatalog::Get_EffectAssetIds()
{
	set<string, std::less<>> AssetIds;

	for (const auto& [AssetId, Document] : g_Effects)
	{
		if (!Is_ReconstructedRuntimeProgramAssetId(AssetId))
		{
			AssetIds.insert(AssetId);
		}
	}

	for (const auto& [AssetId, Source] : g_DirectAuthoredSources)
	{
		AssetIds.insert(AssetId);
	}

	vector<string> Result;
	Result.reserve(AssetIds.size());

	// 판단 1. Result에 넣을 값은 AssetIds의 각 항목에서 가져온다.
	for (const string& AssetId : AssetIds)
	{
		Result.push_back(AssetId);
	}

	return Result;
}

// g_Components에 설치된 항목의 ID를 새 문자열 목록으로 복사해 반환한다.
vector<string> CEffectCatalog::Get_ComponentAssetIds()
{
	vector<string> Result;
	Result.reserve(g_Components.size());

	for (const auto& [AssetId, Component] : g_Components)
	{
		Result.push_back(AssetId);
	}

	return Result;
}

// g_RuntimeAuthorities에 설치된 항목의 ID를 새 문자열 목록으로 복사해 반환한다.
vector<string> CEffectCatalog::Get_RuntimeAuthorityAssetIds()
{
	vector<string> Result;
	Result.reserve(g_RuntimeAuthorities.size());

	for (const auto& [AssetId, Document] : g_RuntimeAuthorities)
	{
		if (!Is_ReconstructedRuntimeProgramAssetId(AssetId))
		{
			Result.push_back(AssetId);
		}
	}

	return Result;
}

// g_RuntimeProgramEntries에 설치된 항목의 ID를 새 문자열 목록으로 복사해 반환한다.
vector<string> CEffectCatalog::Get_ReconstructedRuntimeProgramAssetIds()
{
	vector<string> Result;
	Result.reserve(g_RuntimeProgramEntries.size());

	for (const auto& [AssetId, Entry] : g_RuntimeProgramEntries)
	{
		Result.push_back(AssetId);
	}

	return Result;
}

// g_VisualPrograms에 설치된 항목의 ID를 새 문자열 목록으로 복사해 반환한다.
vector<string> CEffectCatalog::Get_VisualProgramAssetIds()
{
	vector<string> Result;
	Result.reserve(g_VisualPrograms.size());

	for (const auto& [AssetId, Program] : g_VisualPrograms)
	{
		Result.push_back(AssetId);
	}

	return Result;
}

// g_pMaterialProgramRegistry에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
shared_ptr<const Client::CEffectMaterialProgramRegistry> CEffectCatalog::Acquire_MaterialProgramRegistry()
{
	return g_pMaterialProgramRegistry;
}

// g_iRuntimeRevision에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
uint64_t CEffectCatalog::Get_RuntimeRevision()
{
	return g_iRuntimeRevision;
}

// 호출 위치 · KoukuWorkbenchPresentation::Refresh_V1ResourceDuration(KoukuSaydonActionWorkbench_Presentation.cpp)
// g_strStatus에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
const string& CEffectCatalog::Get_Status()
{
	return g_strStatus;
}

// g_Effects, g_DirectAuthoredSources, g_Assemblies에 보관한 항목을 비운다. g_pVisualProgramCorpus, g_pMaterialProgramRegistry의 참조를 해제한다.
void CEffectCatalog::Clear()
{
	g_Effects.clear();
	g_DirectAuthoredSources.clear();
	g_AuthoredFileAliases.clear();
	g_Assemblies.clear();
	g_Components.clear();
	g_RuntimeAuthorities.clear();
	g_RuntimeProgramEntries.clear();
	g_pVisualProgramCorpus.reset();
	g_VisualPrograms.clear();
	g_VisualProjections.clear();
	g_ScreenOverlayProductBindings.clear();
	g_pMaterialProgramRegistry.reset();
	g_iCatalogOwnerThreadId = 0u;
	g_strStatus = "Effect catalog cleared.";
}
NS_END
