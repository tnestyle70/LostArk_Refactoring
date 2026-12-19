#include "Effect_ScreenOverlayPresentation.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "Presentation_Manager.h"
#include "RuntimeAssetRoot.h"
#include "DirectXTK/DDSTextureLoader.h"

using namespace Engine;

NS_BEGIN(EffectScreenOverlayPresentationPrivate)

constexpr size_t MAX_SCREEN_OVERLAY_ROWS = 64u;
constexpr size_t MAX_SCREEN_OVERLAY_DOCUMENT_BYTES = 4u * 1024u * 1024u;
constexpr size_t MAX_SCREEN_OVERLAY_DOCUMENT_DEPTH = 16u;
constexpr size_t MAX_SCREEN_OVERLAY_DOCUMENT_VALUES = 10'000u;

// 대표 호출 위치 · ReadU32 (eType에 DATA_JSON_TYPE::NUMBER 전달)
// pValue가 유효한 경우 그리고 pValue->Get_Type() 값이 eType와 같은 경우 pValue를 반환한다. 그 밖에는 nullptr를 반환한다.
const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& Object, const char_t* pName, const DATA_JSON_TYPE eType)
{
	const DATA_JSON_VALUE* pValue = Object.Find(pName);

	return nullptr != pValue && pValue->Get_Type() == eType ? pValue : nullptr;
}

// 호출 위치 · ParseScreenOverlaySourceDocument
// 입력 JSON 값을 객체 형식으로 읽는다.
bool_t HasOnlyFields(const DATA_JSON_VALUE& Object, const initializer_list<string_view> Fields)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 Object의 JSON 형식을 먼저 확인한다.
	if (!Object.Is_Object() || Object.Get_Object().size() != Fields.size())
	{
		return false;
	}

	for (const auto& [Name, Value] : Object.Get_Object())
	{
		(void)Value;

		if (std::find(Fields.begin(), Fields.end(), Name) == Fields.end())
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · ParseScreenOverlaySourceDocument
// Value가 비어 있는 경우 또는 Value.size() 값이 128u 초과인 경우 false를 반환한다. Value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t IsStableId(const string& Value)
{
	if (Value.empty() || Value.size() > 128u)
	{
		return false;
	}

	return std::all_of(
		Value.begin(),
		Value.end(),
		[](const char_t Value)
		{
			return (Value >= 'a' && Value <= 'z') || (Value >= 'A' && Value <= 'Z') || (Value >= '0' && Value <= '9') ||
				   Value == '.' || Value == '_' || Value == '-';
		});
}

// 호출 위치 · ParseScreenOverlaySourceDocument (OutValue에 Staged.Desc.iSourceOrder 전달)
// Object에서 pName로 지정한 필드를 숫자 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool_t ReadU32(const DATA_JSON_VALUE& Object, const char_t* pName, uint32_t& OutValue)
{
	const DATA_JSON_VALUE* pValue = Required(Object, pName, DATA_JSON_TYPE::NUMBER);

	// 판단 1. pValue의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || pValue->Was_FloatingPointToken() || !std::isfinite(pValue->Get_Number()) ||
		pValue->Get_Number() < 0.0 || pValue->Get_Number() > static_cast<double>((numeric_limits<uint32_t>::max)()))
	{
		return false;
	}

	const double Value = pValue->Get_Number();
	OutValue = static_cast<uint32_t>(Value);

	return static_cast<double>(OutValue) == Value;
}

// 호출 위치 · ParseScreenOverlaySourceDocument (OutValue에 Staged.fStartSeconds 전달)
// Object에서 pName로 지정한 필드를 숫자 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool_t ReadFloat(
	const DATA_JSON_VALUE& Object, const char_t* pName, const f32_t fMinimum, const f32_t fMaximum, f32_t& OutValue)
{
	const DATA_JSON_VALUE* pValue = Required(Object, pName, DATA_JSON_TYPE::NUMBER);

	// 판단 1. pValue의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || !std::isfinite(pValue->Get_Number()) ||
		pValue->Get_Number() < static_cast<double>(fMinimum) || pValue->Get_Number() > static_cast<double>(fMaximum))
	{
		return false;
	}

	OutValue = static_cast<f32_t>(pValue->Get_Number());

	return std::isfinite(OutValue);
}

// 호출 위치 · ParseScreenOverlaySourceDocument (OutValue에 Staged.Desc.vPosition 전달)
// Object에서 pName로 지정한 필드를 배열 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool_t ReadFloat2(
	const DATA_JSON_VALUE& Object, const char_t* pName, const f32_t fMinimum, const f32_t fMaximum, float2_t& OutValue)
{
	const DATA_JSON_VALUE* pValue = Required(Object, pName, DATA_JSON_TYPE::ARRAY);

	// 판단 1. pValue의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || pValue->Get_Array().size() != 2u)
	{
		return false;
	}

	float2_t Staged;

	for (size_t i = 0u; i < 2u; ++i)
	{
		const DATA_JSON_VALUE& Component = pValue->Get_Array()[i];

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 Component의 JSON 형식을 먼저 확인한다.
		if (!Component.Is_Number() || !std::isfinite(Component.Get_Number()) ||
			Component.Get_Number() < static_cast<double>(fMinimum) ||
			Component.Get_Number() > static_cast<double>(fMaximum))
		{
			return false;
		}

		(&Staged.x)[i] = static_cast<f32_t>(Component.Get_Number());
	}

	OutValue = Staged;

	return true;
}

// 호출 위치 · ParseScreenOverlaySourceDocument (OutValue에 Staged.Desc.vTint 전달)
// Object에서 "tint" 필드를 배열 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool_t ReadTint(const DATA_JSON_VALUE& Object, float4_t& OutValue)
{
	const DATA_JSON_VALUE* pValue = Required(Object, "tint", DATA_JSON_TYPE::ARRAY);

	// 판단 1. pValue의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || pValue->Get_Array().size() != 4u)
	{
		return false;
	}

	float4_t Staged;

	for (size_t i = 0u; i < 4u; ++i)
	{
		const DATA_JSON_VALUE& Component = pValue->Get_Array()[i];
		const double Maximum = i < 3u ? 64.0 : 1.0;

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 Component의 JSON 형식을 먼저 확인한다.
		if (!Component.Is_Number() || !std::isfinite(Component.Get_Number()) || Component.Get_Number() < 0.0 ||
			Component.Get_Number() > Maximum)
		{
			return false;
		}

		(&Staged.x)[i] = static_cast<f32_t>(Component.Get_Number());
	}

	OutValue = Staged;

	return true;
}

// 대표 호출 위치 · ResolveEffectDdsAssetId
// Relative 값을 인자 OutRelativePath에 기록한다.
bool_t IsEffectDdsAssetIdSyntax(const string& AssetId, std::filesystem::path& OutRelativePath)
{
	if (AssetId.empty() || AssetId.size() > 512u || 0u != AssetId.rfind("Effect/", 0u) ||
		string::npos != AssetId.find('\\') || string::npos != AssetId.find(':'))
	{
		return false;
	}

	const std::filesystem::path Relative = std::filesystem::path(AssetId);

	if (Relative.empty() || Relative.is_absolute() || Relative.has_root_path() || Relative.begin() == Relative.end() ||
		Relative.lexically_normal().generic_string() != AssetId)
	{
		return false;
	}

	// 판단 1. 상대 DDS 경로를 구성 요소마다 검사해 빈 이름과 상위 이동을 막는다. 마지막 확장자는 대소문자 차이를 허용해 실제 텍스처 종류만 구분한다.
	for (const std::filesystem::path& Component : Relative)
	{
		const string Value = Component.generic_string();

		if (Value.empty() || Value == "." || Value == "..")
		{
			return false;
		}
	}

	string Extension = Relative.extension().string();
	std::transform(
		Extension.begin(),
		Extension.end(),
		Extension.begin(),
		[](const char_t Value)
		{
			return Value >= 'A' && Value <= 'Z' ? static_cast<char_t>(Value - 'A' + 'a') : Value;
		});

	if (Extension != ".dds")
	{
		return false;
	}

	OutRelativePath = Relative;

	return true;
}

// 호출 위치 · CEffectScreenOverlayPresentation::Stage_AndCommit (AssetId에 Source.strTextureAssetId 전달)
// IsEffectDdsAssetIdSyntax(AssetId, Relative) 검사를 통과하지 못한 경우 false를 반환한다. CRuntimeAssetRoot::Resolve에 Relative를 인자로 전달한다.
bool_t ResolveEffectDdsAssetId(const string& AssetId, std::filesystem::path& OutPath)
{
	std::filesystem::path Relative;

	if (!IsEffectDdsAssetIdSyntax(AssetId, Relative))
	{
		return false;
	}

	OutPath = CRuntimeAssetRoot::Resolve(Relative);
	error_code Error;

	return !OutPath.empty() && std::filesystem::is_regular_file(OutPath, Error) && !Error;
}

// Effect_ScreenOverlayPresentation.cpp의 ParseScreenOverlaySourceDocument에서 strOverlayId·strTextureAssetId 필드에 값을 기록한다.
// Effect_ScreenOverlayPresentation.cpp의 CEffectScreenOverlayPresentation::Stage_AndCommit에서 Desc·fAlphaEnd 값을 읽는다.
struct PARSED_SOURCE_OVERLAY final
{
	string strOverlayId;
	string strTextureAssetId;
	f32_t fStartSeconds = 0.f;
	f32_t fLifetimeSeconds = 0.f;
	f32_t fAlphaStart = 1.f;
	f32_t fAlphaEnd = 0.f;
	PRESENTATION_SCREEN_OVERLAY_DESC Desc;
};

// Effect_ScreenOverlayPresentation.cpp의 ParseScreenOverlaySourceDocument에서 fMaximumEndSeconds·strPresentationId 필드에 값을 기록한다.
// Effect_ScreenOverlayPresentation.cpp의 CEffectScreenOverlayPresentation::Stage_AndCommit에서 fMaximumEndSeconds·strPresentationId 값을 읽는다.
struct PARSED_SOURCE_DOCUMENT final
{
	string strPresentationId;
	vector<PARSED_SOURCE_OVERLAY> Overlays;
	vector<string> TextureAssetIds;
	f32_t fMaximumEndSeconds = 0.f;
};

// 대표 호출 위치 · CEffectScreenOverlayPresentation::Stage_AndCommit
// StagedDocument의 값을 출력 참조 OutDocument로 옮긴다.
bool_t ParseScreenOverlaySourceDocument(
	const string_view strUtf8Json, PARSED_SOURCE_DOCUMENT& OutDocument, string& strOutError)
{
	strOutError.clear();
	DATA_JSON_VALUE Root;
	DATA_JSON_PARSE_LIMITS Limits;
	Limits.iMaximumBytes = MAX_SCREEN_OVERLAY_DOCUMENT_BYTES;
	Limits.iMaximumDepth = MAX_SCREEN_OVERLAY_DOCUMENT_DEPTH;
	Limits.iMaximumValues = MAX_SCREEN_OVERLAY_DOCUMENT_VALUES;

	// 판단 1. Required도 Root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(strUtf8Json, Root, strOutError, Limits) ||
		!HasOnlyFields(Root, {"schema", "formatVersion", "provenance", "presentationId", "overlays"}))
	{
		if (strOutError.empty())
		{
			strOutError = "Screen overlay root contract is invalid.";
		}

		return false;
	}

	const DATA_JSON_VALUE* pSchema = Required(Root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pVersion = Required(Root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* pProvenance = Required(Root, "provenance", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pPresentationId = Required(Root, "presentationId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pOverlays = Required(Root, "overlays", DATA_JSON_TYPE::ARRAY);

	// 판단 1-1. 화면 오버레이 문서는 지정한 스키마·버전과 프로젝트 조정 출처를 가진다.
	// 표시 ID가 안정적이고 행이 허용 수 이내인 경우에만 개별 자료를 읽는다.
	if (nullptr == pSchema || pSchema->Get_String() != "lostark.effect-screen-overlay" || nullptr == pVersion ||
		pVersion->Was_FloatingPointToken() || pVersion->Get_Number() != 1.0 || nullptr == pProvenance ||
		pProvenance->Get_String() != "PROJECT_TUNED" || nullptr == pPresentationId ||
		!IsStableId(pPresentationId->Get_String()) || nullptr == pOverlays || pOverlays->Get_Array().empty() ||
		pOverlays->Get_Array().size() > MAX_SCREEN_OVERLAY_ROWS)
	{
		strOutError = "Screen overlay schema, version, provenance, identity, or row count is invalid.";
		return false;
	}

	PARSED_SOURCE_DOCUMENT StagedDocument;
	StagedDocument.strPresentationId = pPresentationId->Get_String();
	StagedDocument.Overlays.reserve(pOverlays->Get_Array().size());
	set<string> OverlayIds;
	set<uint32_t> SourceOrders;
	set<string> TextureAssetIds;

	// 판단 2. pOverlays->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& Row : pOverlays->Get_Array())
	{
		if (!HasOnlyFields(
				Row,
				{"id",
				 "sourceOrder",
				 "textureAssetId",
				 "colorSpace",
				 "coverageChannel",
				 "sampler",
				 "timing",
				 "transform",
				 "tint"}))
		{
			strOutError = "Screen overlay row fields are invalid.";
			return false;
		}

		const DATA_JSON_VALUE* pId = Required(Row, "id", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pAssetId = Required(Row, "textureAssetId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pColorSpace = Required(Row, "colorSpace", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pCoverageChannel = Required(Row, "coverageChannel", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pSampler = Required(Row, "sampler", DATA_JSON_TYPE::OBJECT);
		const DATA_JSON_VALUE* pTiming = Required(Row, "timing", DATA_JSON_TYPE::OBJECT);
		const DATA_JSON_VALUE* pTransform = Required(Row, "transform", DATA_JSON_TYPE::OBJECT);
		PARSED_SOURCE_OVERLAY Staged;
		std::filesystem::path RelativeTexturePath;

		// 판단 2-1. OverlayIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 판단 2-2. 오버레이 ID는 화면 안에서 고유해야 한다.
		// 필터·수명과 위치·UV 이동·틴트를 해당 자료형으로 읽지 못하면 중복되거나 불완전한 행을 거절한다.
		if (nullptr == pId || !IsStableId(pId->Get_String()) || !OverlayIds.emplace(pId->Get_String()).second ||
			!ReadU32(Row, "sourceOrder", Staged.Desc.iSourceOrder) ||
			!SourceOrders.emplace(Staged.Desc.iSourceOrder).second || nullptr == pAssetId ||
			!IsEffectDdsAssetIdSyntax(pAssetId->Get_String(), RelativeTexturePath) || nullptr == pColorSpace ||
			nullptr == pCoverageChannel || nullptr == pSampler || nullptr == pTiming || nullptr == pTransform ||
			!HasOnlyFields(*pSampler, {"filter", "address"}) ||
			!HasOnlyFields(*pTiming, {"startSeconds", "lifetimeSeconds", "alphaStart", "alphaEnd"}) ||
			!HasOnlyFields(
				*pTransform,
				{"position", "scale", "rotationDegrees", "angularVelocityDegreesPerSecond", "uvDriftPerSecond"}) ||
			!ReadTint(Row, Staged.Desc.vTint))
		{
			strOutError = "Screen overlay row identity or typed field is invalid.";
			return false;
		}

		const string& ColorSpace = pColorSpace->Get_String();

		if (ColorSpace == "linear")
		{
			Staged.Desc.eColorSpace = PRESENTATION_SCREEN_OVERLAY_COLOR_SPACE::LINEAR;
		}
		else if (ColorSpace == "srgb")
		{
			Staged.Desc.eColorSpace = PRESENTATION_SCREEN_OVERLAY_COLOR_SPACE::SRGB;
		}
		else
		{
			strOutError = "Screen overlay color space is invalid.";
			return false;
		}

		const string& CoverageChannel = pCoverageChannel->Get_String();

		if (CoverageChannel == "r")
		{
			Staged.Desc.eCoverageChannel = PRESENTATION_SCREEN_OVERLAY_CHANNEL::R;
		}
		else if (CoverageChannel == "g")
		{
			Staged.Desc.eCoverageChannel = PRESENTATION_SCREEN_OVERLAY_CHANNEL::G;
		}
		else if (CoverageChannel == "b")
		{
			Staged.Desc.eCoverageChannel = PRESENTATION_SCREEN_OVERLAY_CHANNEL::B;
		}
		else if (CoverageChannel == "a")
		{
			Staged.Desc.eCoverageChannel = PRESENTATION_SCREEN_OVERLAY_CHANNEL::A;
		}
		else
		{
			strOutError = "Screen overlay coverage channel is invalid.";
			return false;
		}

		const DATA_JSON_VALUE* pFilter = Required(*pSampler, "filter", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pAddress = Required(*pSampler, "address", DATA_JSON_TYPE::STRING);

		// 판단 2-2. pFilter의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pFilter || nullptr == pAddress)
		{
			strOutError = "Screen overlay sampler is invalid.";
			return false;
		}

		if (pFilter->Get_String() == "point")
		{
			Staged.Desc.eFilter = PRESENTATION_SCREEN_OVERLAY_FILTER::POINT;
		}
		else if (pFilter->Get_String() == "linear")
		{
			Staged.Desc.eFilter = PRESENTATION_SCREEN_OVERLAY_FILTER::LINEAR;
		}
		else
		{
			strOutError = "Screen overlay filter is invalid.";
			return false;
		}

		if (pAddress->Get_String() == "clamp")
		{
			Staged.Desc.eAddress = PRESENTATION_SCREEN_OVERLAY_ADDRESS::CLAMP;
		}
		else if (pAddress->Get_String() == "wrap")
		{
			Staged.Desc.eAddress = PRESENTATION_SCREEN_OVERLAY_ADDRESS::WRAP;
		}
		else
		{
			strOutError = "Screen overlay address mode is invalid.";
			return false;
		}

		// 판단 2-3. 시작·끝 알파와 수명을 표본 시간에 사용하고 위치·배율·회전·UV 속도는 화면 변환에 쓴다.
		// 한 그룹이라도 읽히지 않으면 합성할 오버레이를 만들지 않는다.
		if (!ReadFloat(*pTiming, "startSeconds", 0.f, 30.f, Staged.fStartSeconds) ||
			!ReadFloat(*pTiming, "lifetimeSeconds", 0.001f, 30.f, Staged.fLifetimeSeconds) ||
			!ReadFloat(*pTiming, "alphaStart", 0.f, 1.f, Staged.fAlphaStart) ||
			!ReadFloat(*pTiming, "alphaEnd", 0.f, 1.f, Staged.fAlphaEnd) ||
			!ReadFloat2(*pTransform, "position", -2.f, 3.f, Staged.Desc.vPosition) ||
			!ReadFloat2(*pTransform, "scale", 0.001f, 4.f, Staged.Desc.vScale) ||
			!ReadFloat(*pTransform, "rotationDegrees", -100000.f, 100000.f, Staged.Desc.fRotationDegrees) ||
			!ReadFloat(
				*pTransform,
				"angularVelocityDegreesPerSecond",
				-100000.f,
				100000.f,
				Staged.Desc.fAngularVelocityDegreesPerSecond) ||
			!ReadFloat2(*pTransform, "uvDriftPerSecond", -1000.f, 1000.f, Staged.Desc.vUvDriftPerSecond))
		{
			strOutError = "Screen overlay timing or transform is invalid.";
			return false;
		}

		const f32_t fEndSeconds = Staged.fStartSeconds + Staged.fLifetimeSeconds;

		// 판단 2-3. fEndSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(fEndSeconds) || fEndSeconds > 60.f)
		{
			strOutError = "Screen overlay lifetime end is invalid.";
			return false;
		}

		Staged.strOverlayId = pId->Get_String();
		Staged.strTextureAssetId = pAssetId->Get_String();
		TextureAssetIds.emplace(Staged.strTextureAssetId);
		StagedDocument.fMaximumEndSeconds = (std::max)(StagedDocument.fMaximumEndSeconds, fEndSeconds);
		StagedDocument.Overlays.push_back(std::move(Staged));
	}

	StagedDocument.TextureAssetIds.assign(TextureAssetIds.begin(), TextureAssetIds.end());
	OutDocument = std::move(StagedDocument);
	strOutError.clear();

	return true;
}

// 호출 위치 · CEffectScreenOverlayPresentation::Stage_AndCommit (eFormat에 SrvDesc.Format 전달)
// eFormat의 DXGI_FORMAT_BC7_UNORM_SRGB 분기는 true로 대응한다. 별도 분기가 없는 값은 false를 반환한다.
bool_t IsSrgbFormat(const DXGI_FORMAT eFormat)
{
	switch (eFormat)
	{
	case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
	case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
	case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
	case DXGI_FORMAT_BC1_UNORM_SRGB:
	case DXGI_FORMAT_BC2_UNORM_SRGB:
	case DXGI_FORMAT_BC3_UNORM_SRGB:
	case DXGI_FORMAT_BC7_UNORM_SRGB:
		return true;
	default:
		return false;
	}
}

// 호출 위치 · CEffectScreenOverlayPresentation::Stage_AndCommit (eFormat에 SrvDesc.Format 전달)
// PRESENTATION_SCREEN_OVERLAY_CHANNEL::R 값이 eChannel와 같은 경우 DXGI_FORMAT_UNKNOWN != eFormat를 반환한다.
bool_t HasCoverageChannel(const DXGI_FORMAT eFormat, const PRESENTATION_SCREEN_OVERLAY_CHANNEL eChannel)
{
	if (PRESENTATION_SCREEN_OVERLAY_CHANNEL::R == eChannel)
	{
		return DXGI_FORMAT_UNKNOWN != eFormat;
	}

	const bool_t bHasRgb = eFormat == DXGI_FORMAT_R8G8B8A8_UNORM || eFormat == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
						   eFormat == DXGI_FORMAT_B8G8R8A8_UNORM || eFormat == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
						   eFormat == DXGI_FORMAT_B8G8R8X8_UNORM || eFormat == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB ||
						   eFormat == DXGI_FORMAT_R16G16B16A16_FLOAT || eFormat == DXGI_FORMAT_R32G32B32A32_FLOAT ||
						   eFormat == DXGI_FORMAT_BC1_UNORM || eFormat == DXGI_FORMAT_BC1_UNORM_SRGB ||
						   eFormat == DXGI_FORMAT_BC2_UNORM || eFormat == DXGI_FORMAT_BC2_UNORM_SRGB ||
						   eFormat == DXGI_FORMAT_BC3_UNORM || eFormat == DXGI_FORMAT_BC3_UNORM_SRGB ||
						   eFormat == DXGI_FORMAT_BC7_UNORM || eFormat == DXGI_FORMAT_BC7_UNORM_SRGB;

	if (PRESENTATION_SCREEN_OVERLAY_CHANNEL::G == eChannel)
	{
		return bHasRgb || eFormat == DXGI_FORMAT_R8G8_UNORM || eFormat == DXGI_FORMAT_R16G16_FLOAT ||
			   eFormat == DXGI_FORMAT_R32G32_FLOAT;
	}

	// 판단 1. PRESENTATION_SCREEN_OVERLAY_CHANNEL::B 상태에서는 호출자에게 bHasRgb를 반환한다.
	if (PRESENTATION_SCREEN_OVERLAY_CHANNEL::B == eChannel)
	{
		return bHasRgb;
	}

	return eFormat == DXGI_FORMAT_R8G8B8A8_UNORM || eFormat == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
		   eFormat == DXGI_FORMAT_B8G8R8A8_UNORM || eFormat == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
		   eFormat == DXGI_FORMAT_R16G16B16A16_FLOAT || eFormat == DXGI_FORMAT_R32G32B32A32_FLOAT ||
		   eFormat == DXGI_FORMAT_BC2_UNORM || eFormat == DXGI_FORMAT_BC2_UNORM_SRGB ||
		   eFormat == DXGI_FORMAT_BC3_UNORM || eFormat == DXGI_FORMAT_BC3_UNORM_SRGB ||
		   eFormat == DXGI_FORMAT_BC7_UNORM || eFormat == DXGI_FORMAT_BC7_UNORM_SRGB;
}
NS_END

using namespace EffectScreenOverlayPresentationPrivate;

NS_BEGIN(Client)

// 화면 오버레이 자원을 준비할 D3D 장치의 COM 참조를 프레젠테이션 객체에 보관한다.
// 생성 위치 · CEffectScreenOverlayPresentation::Create(Effect_ScreenOverlayPresentation.cpp)에서 이 형식의 소유 객체를 생성한다.
CEffectScreenOverlayPresentation::CEffectScreenOverlayPresentation(ComPtr<ID3D11Device> pDevice)
	: m_pDevice(std::move(pDevice))
{
}

// 호출 위치 · EffectCatalogSource::Stage_SourceScreenOverlayBinding(Loading_EffectCatalog.cpp)
// 입력 strUtf8Json로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutManifest로 옮긴다.
bool_t CEffectScreenOverlayPresentation::Parse_SourceDocument(
	const string_view strUtf8Json, SOURCE_DOCUMENT_MANIFEST& OutManifest, string& strOutError)
{
	PARSED_SOURCE_DOCUMENT Parsed;

	if (!ParseScreenOverlaySourceDocument(strUtf8Json, Parsed, strOutError))
	{
		return false;
	}

	SOURCE_DOCUMENT_MANIFEST Staged;
	Staged.strPresentationId = std::move(Parsed.strPresentationId);
	Staged.TextureAssetIds = std::move(Parsed.TextureAssetIds);
	OutManifest = std::move(Staged);
	strOutError.clear();

	return true;
}

// Instance가 null인 경우 nullptr를 반환한다. Instance가 관리하는 상태의 정리를 Stop에 맡긴다.
shared_ptr<Client::CEffectScreenOverlayPresentation> CEffectScreenOverlayPresentation::Clone_PlaybackInstance() const
{
	// 판단 1. m_fMaximumEndSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == m_pDevice || m_PreparedOverlays.empty() || m_strPresentationId.empty() ||
		m_iCommittedGeneration == 0u || !std::isfinite(m_fMaximumEndSeconds) || m_fMaximumEndSeconds <= 0.f)
	{
		return nullptr;
	}

	shared_ptr<CEffectScreenOverlayPresentation> Instance = Create(m_pDevice);

	// 판단 2. Instance의 멤버 m_PreparedOverlays에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Instance)
	{
		return nullptr;
	}

	Instance->m_PreparedOverlays = m_PreparedOverlays;
	Instance->m_strPresentationId = m_strPresentationId;
	Instance->m_iCommittedGeneration = m_iCommittedGeneration;
	Instance->m_fMaximumEndSeconds = m_fMaximumEndSeconds;
	Instance->Stop();

	return Instance;
}

// 직접 호출 · Prepare_ProductScreenOverlayTemplateFromBinding(Effect_Presentation.cpp)
// m_pDevice가 null인 경우 false를 반환한다. m_PreparedOverlays와 StagedOverlays의 내용을 교환해 준비한 결과를 반영한다. Parsed.fMaximumEndSeconds 값을 m_fMaximumEndSeconds에 대응시켜 기록한다.
bool_t CEffectScreenOverlayPresentation::Stage_AndCommit(const string_view strUtf8Json, string& strOutError)
{
	strOutError.clear();

	if (nullptr == m_pDevice)
	{
		strOutError = "Screen overlay staging has no D3D device.";
		return false;
	}

	PARSED_SOURCE_DOCUMENT Parsed;

	// 판단 1. StagedOverlays.reserve도 Parsed를 사용하므로 먼저 ParseScreenOverlaySourceDocument의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!ParseScreenOverlaySourceDocument(strUtf8Json, Parsed, strOutError))
	{
		return false;
	}

	vector<PREPARED_OVERLAY> StagedOverlays;
	StagedOverlays.reserve(Parsed.Overlays.size());
	string StagedPresentationId = Parsed.strPresentationId;

	for (const PARSED_SOURCE_OVERLAY& Source : Parsed.Overlays)
	{
		PREPARED_OVERLAY Staged;
		Staged.strOverlayId = Source.strOverlayId;
		Staged.fStartSeconds = Source.fStartSeconds;
		Staged.fLifetimeSeconds = Source.fLifetimeSeconds;
		Staged.fAlphaStart = Source.fAlphaStart;
		Staged.fAlphaEnd = Source.fAlphaEnd;
		Staged.Desc = Source.Desc;

		std::filesystem::path TexturePath;

		if (!ResolveEffectDdsAssetId(Source.strTextureAssetId, TexturePath))
		{
			strOutError = "Screen overlay texture asset is invalid or missing.";
			return false;
		}

		const DirectX::DDS_LOADER_FLAGS LoaderFlags =
			Staged.Desc.eColorSpace == PRESENTATION_SCREEN_OVERLAY_COLOR_SPACE::SRGB ? DirectX::DDS_LOADER_FORCE_SRGB
																					 : DirectX::DDS_LOADER_IGNORE_SRGB;
		ComPtr<ID3D11Resource> TextureResource;
		DirectX::DDS_ALPHA_MODE eAlphaMode = DirectX::DDS_ALPHA_MODE_UNKNOWN;

		if (FAILED(
				DirectX::CreateDDSTextureFromFileEx(
					m_pDevice.Get(),
					TexturePath.c_str(),
					0u,
					D3D11_USAGE_DEFAULT,
					D3D11_BIND_SHADER_RESOURCE,
					0u,
					0u,
					LoaderFlags,
					&TextureResource,
					&Staged.Desc.pTexture,
					&eAlphaMode)) ||
			nullptr == TextureResource || nullptr == Staged.Desc.pTexture)
		{
			strOutError = "Screen overlay DDS staging failed.";
			return false;
		}

		D3D11_SHADER_RESOURCE_VIEW_DESC SrvDesc{};
		Staged.Desc.pTexture->GetDesc(&SrvDesc);

		const bool_t bSrgb = IsSrgbFormat(SrvDesc.Format);

		if (D3D11_SRV_DIMENSION_TEXTURE2D != SrvDesc.ViewDimension ||
			bSrgb != (Staged.Desc.eColorSpace == PRESENTATION_SCREEN_OVERLAY_COLOR_SPACE::SRGB) ||
			!HasCoverageChannel(SrvDesc.Format, Staged.Desc.eCoverageChannel) ||
			(Staged.Desc.eCoverageChannel == PRESENTATION_SCREEN_OVERLAY_CHANNEL::A &&
			 eAlphaMode == DirectX::DDS_ALPHA_MODE_OPAQUE))
		{
			strOutError = "Screen overlay DDS channel or color-space contract is unavailable.";
			return false;
		}

		StagedOverlays.push_back(std::move(Staged));
	}

	if (m_iCommittedGeneration == (numeric_limits<uint64_t>::max)())
	{
		strOutError = "Screen overlay generation is exhausted.";
		return false;
	}

	m_PreparedOverlays.swap(StagedOverlays);
	m_strPresentationId.swap(StagedPresentationId);
	m_fMaximumEndSeconds = Parsed.fMaximumEndSeconds;
	++m_iCommittedGeneration;
	Stop();

	return true;
}

// 준비한 오버레이가 없으면 S_FALSE다. 있으면 경과 시간을 0으로 되돌리고 재생 상태에 진입한다.
HRESULT CEffectScreenOverlayPresentation::Start()
{
	if (m_PreparedOverlays.empty())
	{
		return S_FALSE;
	}

	m_fElapsedSeconds = 0.f;
	m_bPlaying = true;

	return S_OK;
}

// 직접 호출 · CEffectObject::Initialize(Effect_Object.cpp)
// fElapsedSeconds가 유한하지 않은 경우 또는 fElapsedSeconds 값이 0.f 미만인 경우 E_INVALIDARG를 반환한다. fElapsedSeconds 값을 m_fElapsedSeconds에 기록한다.
HRESULT CEffectScreenOverlayPresentation::Seek(const f32_t fElapsedSeconds)
{
	// 판단 1. fElapsedSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fElapsedSeconds) || fElapsedSeconds < 0.f)
	{
		return E_INVALIDARG;
	}

	if (m_PreparedOverlays.empty())
	{
		return S_FALSE;
	}

	m_fElapsedSeconds = fElapsedSeconds;
	m_bPlaying = fElapsedSeconds < m_fMaximumEndSeconds;

	return m_bPlaying ? S_OK : S_FALSE;
}

// 직접 호출 · CEffectObject::Advance_PreviewWithTransformHistory(Effect_Object.cpp)
// m_bPlaying 조건이 꺼진 경우 S_FALSE를 반환한다.
HRESULT CEffectScreenOverlayPresentation::Update(const f32_t fDeltaSeconds)
{
	if (!m_bPlaying)
	{
		return S_FALSE;
	}

	// 판단 1. fDeltaSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fDeltaSeconds) || fDeltaSeconds < 0.f)
	{
		return E_INVALIDARG;
	}

	const f32_t fNext = m_fElapsedSeconds + fDeltaSeconds;

	if (!std::isfinite(fNext))
	{
		return E_INVALIDARG;
	}

	if (fNext >= m_fMaximumEndSeconds)
	{
		Stop();
		return S_FALSE;
	}

	m_fElapsedSeconds = fNext;

	return S_OK;
}

// m_fElapsedSeconds를 0.f로 되돌린다.
void CEffectScreenOverlayPresentation::Stop()
{
	m_bPlaying = false;
	m_fElapsedSeconds = 0.f;
}

// 취소 요청을 일반 Stop 경로로 보내 현재 진행 중인 작업을 종료한다.
void CEffectScreenOverlayPresentation::Cancel()
{
	Stop();
}

// 재생 중일 때만 현재 오버레이 객체를 이번 프레임의 표현 공급자로 등록한다.
HRESULT CEffectScreenOverlayPresentation::Queue_Frame()
{
	if (!m_bPlaying)
	{
		return S_FALSE;
	}

	const shared_ptr<CEffectScreenOverlayPresentation> Self = weak_from_this().lock();

	return nullptr == Self ? E_FAIL : CPresentation_Manager::Get().Add_FrameProvider(Self);
}

void CEffectScreenOverlayPresentation::Set_BloomIntensity(f32_t value)
{
	m_fBloomIntensity = value;
}

// m_bPlaying 조건이 꺼진 경우 0을 반환한다.
size_t CEffectScreenOverlayPresentation::Get_ActiveOverlayCount() const
{
	if (!m_bPlaying)
	{
		return 0u;
	}

	return static_cast<size_t>(std::count_if(
		m_PreparedOverlays.begin(),
		m_PreparedOverlays.end(),
		[this](const PREPARED_OVERLAY& Overlay)
		{
			const f32_t fEnd = Overlay.fStartSeconds + Overlay.fLifetimeSeconds;

			return m_fElapsedSeconds >= Overlay.fStartSeconds && m_fElapsedSeconds < fEnd;
		}));
}

// pDevice가 null인 경우 nullptr를 반환한다.
shared_ptr<Client::CEffectScreenOverlayPresentation> CEffectScreenOverlayPresentation::Create(
	ComPtr<ID3D11Device> pDevice)
{
	if (nullptr == pDevice)
	{
		return nullptr;
	}

	return std::make_shared<CEffectScreenOverlayPresentation>(std::move(pDevice));
}

// PRESENTATION_FAILURE_SCOPE::NONE 값을 m_eLastFailureScope에 기록한다.
void CEffectScreenOverlayPresentation::Begin_PresentationSubmission()
{
	m_eLastFailureScope = PRESENTATION_FAILURE_SCOPE::NONE;
}

// Presentation의 Get_LastFailureScope 결과를 m_eLastFailureScope에 기록한다.
HRESULT CEffectScreenOverlayPresentation::Submit_Presentation()
{
	CPresentation_Manager& Presentation = CPresentation_Manager::Get();

	const size_t iExpectedCount = Get_ActiveOverlayCount();
	Presentation.Register_ProviderScreenOverlayExpectation(m_PreparedOverlays.size(), iExpectedCount);

	bool_t bSuppressed = false;

	for (const PREPARED_OVERLAY& Overlay : m_PreparedOverlays)
	{
		const f32_t fEnd = Overlay.fStartSeconds + Overlay.fLifetimeSeconds;

		// 판단 1. 오버레이별 시작·재생 구간 안인 것만 제출한다. 셰이더 제출 오류와 이번 프레임의 의도적인 억제를 서로 다른 결과로 알린다.
		if (!m_bPlaying || m_fElapsedSeconds < Overlay.fStartSeconds || m_fElapsedSeconds >= fEnd)
		{
			continue;
		}

		PRESENTATION_SCREEN_OVERLAY_DESC Desc = Overlay.Desc;
		Desc.fBloomIntensity = m_fBloomIntensity;
		Desc.fSampleTimeSeconds = m_fElapsedSeconds - Overlay.fStartSeconds;

		const f32_t fNormalizedLife = std::clamp(Desc.fSampleTimeSeconds / Overlay.fLifetimeSeconds, 0.f, 1.f);
		Desc.fAlpha = Overlay.fAlphaStart + (Overlay.fAlphaEnd - Overlay.fAlphaStart) * fNormalizedLife;

		const HRESULT hResult = Presentation.Add_ScreenOverlay(Desc);

		if (FAILED(hResult))
		{
			m_eLastFailureScope = Presentation.Get_LastFailureScope();
			return hResult;
		}

		bSuppressed = bSuppressed || S_FALSE == hResult;
	}

	return bSuppressed ? S_FALSE : S_OK;
}
NS_END
