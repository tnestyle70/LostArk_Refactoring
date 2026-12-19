#include "Loading_EffectDocumentCodec_Internal.h"
#include "Client_StdDefines.h"
#include "Effect_RuntimeBinary.h"
#include "Effect_MaterialTemplate.h"
#include "RuntimeAssetRoot.h"
#include "SourceCharacterMaterialParameters.h"
#include <cctype>
#include <climits>

using namespace Client::EffectDocumentCodecDetail;

#include "Loading_EffectDocumentParser.h"

NS_BEGIN(Client)
// Document.Elements의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
bool_t CEffectDocumentCodec::Requires_DocumentOwnedRuntimeProjection(const EFFECT_DOCUMENT_DESC& Document)
{
	return Document.iLoadedFormatVersion == EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION &&
		   (!Document.RuntimeExtensions.Is_Empty() ||
			std::any_of(
				Document.Elements.begin(),
				Document.Elements.end(),
				[](const EFFECT_ELEMENT_DESC& Element)
				{
					// Target Beam2 is sampled directly by Playback::Sample_Trail.
					// Only adapter-backed carriers require a projection.
					return !Element.RuntimeCarrier.Is_Empty() &&
						   Element.RuntimeCarrier.eKind != EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1;
				}));
}

bool_t CEffectDocumentCodec::Parse(string_view Json, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError)
{
	return CEffectDocumentParser::Parse_Document(Json, OutDocument, strOutError);
}

bool_t CEffectDocumentCodec::Parse_Value(
	const DATA_JSON_VALUE& Root, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError)
{
	return CEffectDocumentParser::Parse_Value(Root, OutDocument, strOutError);
}

string CEffectDocumentCodec::Serialize(const EFFECT_DOCUMENT_DESC& Document)
{
	return CEffectDocumentParser::Write_Document(Document);
}

static bool_t Read_DocumentBytes(const std::filesystem::path& Path, string& Text, string& strOutError)
{
	// 판단 1. 저작 도구에서만 원문을 읽는다. 제품은 Load_Product로 들어온다.
	ifstream Input(Path, std::ios::binary | std::ios::ate);

	if (!Input)
	{
		strOutError = "Effect document could not be opened.";
		return false;
	}

	const std::streamoff FileBytes = Input.tellg();

	if (FileBytes < 0)
	{
		strOutError = "Effect document byte count could not be read.";
		return false;
	}

	if (0 == FileBytes || static_cast<uint64_t>(FileBytes) > CEffectDocumentCodec::MAXIMUM_DOCUMENT_BYTES)
	{
		strOutError = "Effect document byte count is outside its limit: actualBytes=" + std::to_string(FileBytes) +
					  ", limitBytes=" + std::to_string(CEffectDocumentCodec::MAXIMUM_DOCUMENT_BYTES) + ".";
		return false;
	}

	Text.resize(static_cast<size_t>(FileBytes));
	Input.seekg(0, std::ios::beg);
	Input.read(Text.data(), static_cast<std::streamsize>(FileBytes));

	if (!Input || Input.peek() != std::char_traits<char>::eof() || Input.bad())
	{
		strOutError = "Effect document read was incomplete or its byte count changed.";
		return false;
	}

	return true;
}

bool_t CEffectDocumentCodec::Load(
	const std::filesystem::path& Path, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError)
{
	string Text;

	// 판단 1. Parse도 Text를 사용하므로 먼저 Read_DocumentBytes의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_DocumentBytes(Path, Text, strOutError))
	{
		return false;
	}

	return Parse(Text, OutDocument, strOutError);
}

bool_t CEffectDocumentCodec::Load_Product(
	const std::filesystem::path& Path,
	EFFECT_DOCUMENT_DESC& OutDocument,
	string& strOutError,
	const array<unsigned char, 32>* pExpectedSourceHash)
{
	auto binaryPath = Path;
	binaryPath += L".lbin";

	// 판단 1. 저작용 JSON 해석과 이전 버전 보정은 게시할 때 끝낸다.
	EFFECT_DOCUMENT_DESC document;

	if (!CEffectRuntimeBinary::Read(binaryPath, document, strOutError, pExpectedSourceHash))
	{
		return false;
	}

	if (document.bSourceContract || !Validate(document, strOutError))
	{
		if (document.bSourceContract)
		{
			strOutError = "An authoring source contract cannot be used as a product effect.";
		}

		return false;
	}

	OutDocument = std::move(document);
	strOutError.clear();

	return true;
}

// eKind가 EFFECT_ELEMENT_KIND::END보다 작으면 KIND_TOKENS에서 대응하는 토큰을 읽고, 범위를 넘으면 "invalid"를 반환한다.
const char_t* CEffectDocumentCodec::To_Token(const EFFECT_ELEMENT_KIND eKind)
{
	return eKind < EFFECT_ELEMENT_KIND::END ? KIND_TOKENS[static_cast<size_t>(eKind)] : "invalid";
}

// eSlot가 EFFECT_RESOURCE_SLOT::END보다 작으면 SLOT_TOKENS에서 대응하는 토큰을 읽고, 범위를 넘으면 "invalid"를 반환한다.
const char_t* CEffectDocumentCodec::To_Token(const EFFECT_RESOURCE_SLOT eSlot)
{
	return eSlot < EFFECT_RESOURCE_SLOT::END ? SLOT_TOKENS[static_cast<size_t>(eSlot)] : "invalid";
}

// eProfile가 EFFECT_RENDER_PROFILE::END보다 작으면 PROFILE_TOKENS에서 대응하는 토큰을 읽고, 범위를 넘으면 "invalid"를 반환한다.
const char_t* CEffectDocumentCodec::To_Token(const EFFECT_RENDER_PROFILE eProfile)
{
	return eProfile < EFFECT_RENDER_PROFILE::END ? PROFILE_TOKENS[static_cast<size_t>(eProfile)] : "invalid";
}

// eBackend가 EFFECT_MATERIAL_EXECUTION_BACKEND::END보다 작으면 MATERIAL_EXECUTION_BACKEND_TOKENS에서 대응하는 토큰을 읽고, 범위를 넘으면 "invalid"를 반환한다.
const char_t* CEffectDocumentCodec::To_Token(const EFFECT_MATERIAL_EXECUTION_BACKEND eBackend)
{
	return eBackend < EFFECT_MATERIAL_EXECUTION_BACKEND::END
			   ? MATERIAL_EXECUTION_BACKEND_TOKENS[static_cast<size_t>(eBackend)]
			   : "invalid";
}

// 호출 위치 · CEffectDocumentCodec::Is_SafeElementResourceAssetId
// eKind 값이 EFFECT_ELEMENT_KIND::END 이상인 경우 또는 eSlot 값이 EFFECT_RESOURCE_SLOT::END 이상인 경우 false를 반환한다.
bool_t CEffectDocumentCodec::Is_ResourceSlotAllowed(const EFFECT_ELEMENT_KIND eKind, const EFFECT_RESOURCE_SLOT eSlot)
{
	if (eKind >= EFFECT_ELEMENT_KIND::END || eSlot >= EFFECT_RESOURCE_SLOT::END)
	{
		return false;
	}

	if (EFFECT_RESOURCE_SLOT::MESH_MODEL == eSlot)
	{
		return EFFECT_ELEMENT_KIND::MESH == eKind || EFFECT_ELEMENT_KIND::PARTICLE == eKind;
	}

	return true;
}

// CRuntimeAssetRoot::Resolve에 RelativePath를 인자로 전달한다.
bool_t CEffectDocumentCodec::Is_SafeResourceAssetId(const string& strAssetId, EFFECT_RESOURCE_FILE_KIND* pOutKind)
{
	if (strAssetId.empty() || strAssetId.size() > MAX_RESOURCE_ID_BYTES ||
		(0u != strAssetId.rfind("Effect/", 0u) && 0u != strAssetId.rfind("Character/SourceMaterials/", 0u)) ||
		string::npos != strAssetId.find('\\') || string::npos != strAssetId.find(':'))
	{
		return false;
	}

	const std::filesystem::path RelativePath(strAssetId);

	if (RelativePath.is_absolute() || RelativePath.has_root_path() ||
		RelativePath.lexically_normal().generic_string() != strAssetId)
	{
		return false;
	}

	for (const std::filesystem::path& Component : RelativePath)
	{
		const string Value = Component.generic_string();

		// 판단 1. 저장한 자산 ID는 리소스 디렉터리 아래의 경로다. 현재·상위 디렉터리로 되돌아가는 구성요소를 허용하지 않은 뒤 확장자와 실제 파일 종류를 확인한다.
		if (Value.empty() || Value == "." || Value == "..")
		{
			return false;
		}
	}

	string Extension = RelativePath.extension().string();
	std::transform(
		Extension.begin(),
		Extension.end(),
		Extension.begin(),
		[](const char_t Character)
		{
			return static_cast<char_t>(std::tolower(static_cast<unsigned char>(Character)));
		});
	EFFECT_RESOURCE_FILE_KIND eKind = EFFECT_RESOURCE_FILE_KIND::END;

	if (Extension == ".wmodel")
	{
		eKind = EFFECT_RESOURCE_FILE_KIND::MODEL;
	}
	else if (Extension == ".dds")
	{
		eKind = EFFECT_RESOURCE_FILE_KIND::TEXTURE;
	}
	else
	{
		return false;
	}

	// Character mesh particles share the original character material textures.
	// Keep this namespace texture-only; model and arbitrary resource paths
	// still require their existing admission rules.
	if (0u == strAssetId.rfind("Character/SourceMaterials/", 0u) && eKind != EFFECT_RESOURCE_FILE_KIND::TEXTURE)
	{
		return false;
	}

	const std::filesystem::path Resolved = CRuntimeAssetRoot::Resolve(RelativePath);
	error_code Error;

	if (Resolved.empty() || !std::filesystem::is_regular_file(Resolved, Error) || Error)
	{
		return false;
	}

	if (nullptr != pOutKind)
	{
		*pOutKind = eKind;
	}

	return true;
}

// 호출 위치 · EffectDocumentCodecDetail::ApplyArtist31470TrackAElementData(Loading_EffectDocumentCodec_Artist31470.cpp)
bool_t CEffectDocumentCodec::Is_SafeElementResourceAssetId(
	const EFFECT_ELEMENT_KIND eElementKind,
	const string_view strSlotId,
	const string& strAssetId,
	EFFECT_RESOURCE_FILE_KIND* pOutKind)
{
	EFFECT_RESOURCE_FILE_KIND eKind = EFFECT_RESOURCE_FILE_KIND::END;

	if (strSlotId == EFFECT_MESH_SHAPE_SLOT_ID)
	{
		// 판단 1. 이펙트 리소스 에셋 ID에서 파일 종류를 파악하고 해당 요소의 바인딩에 허용되는 안전한 ID인지 검증한다.
		if (!Is_ResourceSlotAllowed(eElementKind, EFFECT_RESOURCE_SLOT::MESH_MODEL))
		{
			return false;
		}

		if (0u == strAssetId.rfind("Character/", 0u))
		{
			if (!Is_SafeModelCueAssetIdInternal(strAssetId))
			{
				return false;
			}

			eKind = EFFECT_RESOURCE_FILE_KIND::MODEL;
		}
		else if (!Is_SafeResourceAssetId(strAssetId, &eKind) || eKind != EFFECT_RESOURCE_FILE_KIND::MODEL)
		{
			return false;
		}
	}
	else if (!Is_SafeResourceAssetId(strAssetId, &eKind) || eKind != EFFECT_RESOURCE_FILE_KIND::TEXTURE)
	{
		return false;
	}

	if (nullptr != pOutKind)
	{
		*pOutKind = eKind;
	}

	return true;
}

bool_t CEffectDocumentCodec::Is_SafeModelCueAssetId(const string& strAssetId)
{
	return Is_SafeModelCueAssetIdInternal(strAssetId);
}
NS_END

NS_BEGIN(Client::EffectDocumentCodecDetail)

// 호출 위치 · EffectDocumentCodecDetail::Save_EffectDocumentAtomic (반환값을 Temporary에 저장)
// 원자 카운터와 대상 경로를 결합해 동시 저장 트랜잭션마다 구분되는 임시 경로를 만든다.
std::filesystem::path Make_EffectSaveTransactionPath(
	const std::filesystem::path& Destination, const wstring_view strRole)
{
	static std::atomic_uint64_t TransactionCounter = 0u;
	const uint64_t iCounter = TransactionCounter.fetch_add(1u, std::memory_order_relaxed);
	const auto iClock = std::chrono::steady_clock::now().time_since_epoch().count();

	return Destination.wstring() + L"." + wstring(strRole) + L"." + std::to_wstring(iClock) + L"." +
		   std::to_wstring(iCounter);
}

// 호출 위치 · EffectDocumentCodecDetail::Save_EffectDocumentAtomic
// Bytes 값이 ExpectedCanonical와 같은 경우 true를 반환한다.
bool_t Matches_EffectDocumentCanonicalOnDisk(const std::filesystem::path& Path, const string_view ExpectedCanonical)
{
	ifstream Input(Path, std::ios::binary);

	if (!Input)
	{
		return false;
	}

	ostringstream Buffer;
	Buffer << Input.rdbuf();

	if (!Input.eof() && Input.fail())
	{
		return false;
	}

	const string Bytes = Buffer.str();

	// Our previous save already wrote canonical JSON. Avoid parsing that same
	// graph again; formatting-only external edits retain the semantic check.
	// 판단 1. 원시 바이트가 기대 정규 출력과 같으면 추가 파싱이 필요 없다. 다르면 현재 문서를 읽고 다시 정규화해 단순 서식 차이인지 구별한다.
	if (Bytes == ExpectedCanonical)
	{
		return true;
	}

	Client::EFFECT_DOCUMENT_DESC Current;
	string Error;

	return Client::CEffectDocumentCodec::Parse(Bytes, Current, Error) &&
		   Client::CEffectDocumentCodec::Serialize(Current) == ExpectedCanonical;
}

// 대표 호출 위치 · CEffectDocumentCodec::Save_Atomic
// Path에 준비한 파일을 Backup 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
bool_t Save_EffectDocumentAtomic(
	const std::filesystem::path& Path,
	const Client::EFFECT_DOCUMENT_DESC& Document,
	const string_view* pExpectedCanonicalDocument,
	string& strOutError,
	string* pOutSavedCanonical = nullptr)
{
	using Client::CEffectDocumentCodec;

	// Authoring save preserves valid partial drafts. The publisher/runtime gate
	// still calls Validate_Drawable before a document can ship or render.
	if (!(Document.bSourceContract ? CEffectDocumentCodec::Validate_SourceContract(Document, strOutError)
								   : CEffectDocumentCodec::Validate(Document, strOutError)))
	{
		return false;
	}

	error_code Error;
	std::filesystem::create_directories(Path.parent_path(), Error);

	if (Error)
	{
		strOutError = "Effect authoring directory creation failed.";
		return false;
	}

	const std::filesystem::path Temporary = Make_EffectSaveTransactionPath(Path, L"tmp");
	const std::filesystem::path Backup = Make_EffectSaveTransactionPath(Path, L"bak");
	const string Json = CEffectDocumentCodec::Serialize(Document);
	{
		ofstream Output(Temporary, std::ios::binary | std::ios::trunc);
		Output.write(Json.data(), static_cast<std::streamsize>(Json.size()));
		Output.flush();

		if (!Output)
		{
			strOutError = "Effect temporary write failed.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}
	Client::EFFECT_DOCUMENT_DESC RoundTrip;

	// 판단 1. CEffectDocumentCodec::Serialize도 RoundTrip를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CEffectDocumentCodec::Load(Temporary, RoundTrip, strOutError))
	{
		std::filesystem::remove(Temporary, Error);
		return false;
	}

	if (CEffectDocumentCodec::Serialize(RoundTrip) != Json)
	{
		strOutError = "Effect temporary round-trip changed the authoring document.";
		std::filesystem::remove(Temporary, Error);
		return false;
	}

	// 판단 2. pExpectedCanonicalDocument의 참조를 얻은 경우에만 멤버 empty에 접근한다.
	if (nullptr != pExpectedCanonicalDocument)
	{
		Error.clear();

		const bool_t bDestinationExists = std::filesystem::exists(Path, Error);

		if (Error)
		{
			strOutError = "Effect destination state could not be checked before save.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}

		if (pExpectedCanonicalDocument->empty())
		{
			if (bDestinationExists)
			{
				strOutError = "Effect destination appeared after this authoring session began; reload before saving.";
				std::filesystem::remove(Temporary, Error);
				return false;
			}
		}
		else
		{
			if (!bDestinationExists || !Matches_EffectDocumentCanonicalOnDisk(Path, *pExpectedCanonicalDocument))
			{
				strOutError =
					"Effect document changed on disk after it was loaded; Reload Saved before applying this draft.";
				std::filesystem::remove(Temporary, Error);
				return false;
			}
		}
	}

	Error.clear();

	const bool_t bHadDestination = std::filesystem::exists(Path, Error) && !Error;

	if (bHadDestination)
	{
		std::filesystem::rename(Path, Backup, Error);

		if (Error)
		{
			strOutError = "Effect destination backup failed.";
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}

	std::filesystem::rename(Temporary, Path, Error);

	if (Error)
	{
		error_code RestoreError;

		if (bHadDestination)
		{
			std::filesystem::rename(Backup, Path, RestoreError);
		}

		std::filesystem::remove(Temporary, RestoreError);
		strOutError = RestoreError ? "Effect document promote and rollback failed." : "Effect document promote failed.";
		return false;
	}

	std::filesystem::remove(Backup, Error);

	if (nullptr != pOutSavedCanonical)
	{
		*pOutSavedCanonical = Json;
	}

	strOutError.clear();

	return true;
}

NS_END

NS_BEGIN(Client)
bool_t CEffectDocumentCodec::Save_Atomic(
	const std::filesystem::path& Path, const EFFECT_DOCUMENT_DESC& Document, string& strOutError)
{
	return Save_EffectDocumentAtomic(Path, Document, nullptr, strOutError);
}

// 예상 정본 문자열을 원자 저장 함수에 넘겨 원본이 같은 경우에만 이펙트 문서를 교체한다.
// 직접 호출 위치 · CEffect_Tool::Try_SaveSelectedAdapterElementAsGenericAuthoredCopy(Effect_Tool_DocumentIo.cpp), CEffect_Tool::Try_PromoteImportedDocument(Effect_Tool_DocumentIo.cpp), CEffect_Tool::Try_SaveDocument(Effect_Tool_DocumentIo.cpp).
bool_t CEffectDocumentCodec::Save_AtomicIfUnchanged(
	const std::filesystem::path& Path,
	const EFFECT_DOCUMENT_DESC& Document,
	const string_view strExpectedCanonicalDocument,
	string& strOutError)
{
	return Save_EffectDocumentAtomic(Path, Document, &strExpectedCanonicalDocument, strOutError);
}

// 예상 정본 원본과 대조해 저장하고, 요청한 호출자에게는 pOutSavedCanonical로 실제 저장한 정본 표현도 넘긴다.
// 직접 호출 위치 · CEffect_Tool::Try_SaveDocument(Effect_Tool_DocumentIo.cpp).
bool_t CEffectDocumentCodec::Save_AtomicIfUnchanged(
	const std::filesystem::path& Path,
	const EFFECT_DOCUMENT_DESC& Document,
	const string_view strExpectedCanonicalDocument,
	string& strOutError,
	string* pOutSavedCanonical)
{
	return Save_EffectDocumentAtomic(Path, Document, &strExpectedCanonicalDocument, strOutError, pOutSavedCanonical);
}

// 수집한 값을 OutAssetIds에 담아 기본 비교 순서대로 정렬한 뒤 호출자에게 돌려준다.
void CEffectDocumentCodec::Collect_ResourceAssetIds(const EFFECT_DOCUMENT_DESC& Document, vector<string>& OutAssetIds)
{
	unordered_set<string> Unique;

	// 판단 1. 모델·애니메이션·재질·요소의 참조를 한 집합에 모은다. 같은 자원이 여러 요소에 쓰여도 한 번만 출력하고, 정렬해 호출자가 매번 같은 순서로 목록을 받게 한다.
	for (const EFFECT_MODEL_CUE_DESC& Cue : Document.ModelCues)
	{
		Unique.insert(Cue.strModelAssetId);

		if (!Cue.strAnimationSetAssetId.empty())
		{
			Unique.insert(Cue.strAnimationSetAssetId);
		}

		if (Cue.SourceMaterialProfile)
		{
			for (const auto& texture : Cue.SourceMaterialProfile->textures)
			{
				Unique.insert(texture.assetId);
			}
		}

		if (Cue.Material)
		{
			for (const EFFECT_NAMED_TEXTURE_DESC& Texture : Cue.Material->SourceMaterial.Textures)
			{
				if (!Texture.strAssetId.empty())
				{
					Unique.insert(Texture.strAssetId);
				}
			}
		}
	}

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		for (const EFFECT_RESOURCE_BINDING_DESC& Binding : Element.ResourceBindings)
		{
			Unique.insert(Binding.strAssetId);
		}

		for (const EFFECT_NAMED_TEXTURE_DESC& Texture : Element.Material.SourceMaterial.Textures)
		{
			if (!Texture.strAssetId.empty())
			{
				Unique.insert(Texture.strAssetId);
			}
		}

		for (const EFFECT_MATERIAL_TEXTURE_LANE_DESC& Lane : Element.Material.Execution.TextureLanes)
		{
			if (!Lane.strAssetId.empty())
			{
				Unique.insert(Lane.strAssetId);
			}
		}
	}

	OutAssetIds.assign(Unique.begin(), Unique.end());
	std::sort(OutAssetIds.begin(), OutAssetIds.end());
}
NS_END
