#include "Loading_EffectDocumentCodec_Internal.h"
#include "Client_StdDefines.h"
#include <cctype>
#include <climits>

using namespace Client::EffectDocumentCodecDetail;

NS_BEGIN(Client::EffectDocumentCodecDetail)

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// 원본 요소의 최대 파티클 수에 배율을 적용해 허용할 발생 수 상한을 계산한다.
uint64_t SourceScaledParticleCeiling(const Client::EFFECT_ELEMENT_DESC& Element)
{
	const uint64_t iMaximum = Element.Detail.Particle.iMaxParticles;

	if (!Element.SourceRecipe.bEnabled)
	{
		return iMaximum;
	}

	const double fScaled =
		std::round(static_cast<double>(iMaximum) * static_cast<double>(Element.Detail.Particle.SourceScale.fCount));

	return static_cast<uint64_t>((std::max)(0.0, fScaled));
}

bool_t ValidatePortableAuthoredParticleRuntimeCarrier(const Client::EFFECT_ELEMENT_DESC& Element, string& strOutError);

bool_t ValidatePortableAuthoredParticleEventRoutes(const Client::EFFECT_DOCUMENT_DESC& Document, string& strOutError);

bool_t Validate_AuthoredRuntimeExtensions(const Client::EFFECT_DOCUMENT_DESC& Document, string& strOutError);

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// Value가 비어 있는 경우 또는 Value.size() 값이 128u 초과인 경우 false를 반환한다. Value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_StableId(const string& Value)
{
	if (Value.empty() || Value.size() > 128u)
	{
		return false;
	}

	return std::all_of(
		Value.begin(),
		Value.end(),
		[](const char_t Character)
		{
			const unsigned char Value = static_cast<unsigned char>(Character);

			return 0 != std::isalnum(Value) || Character == '_' || Character == '.' || Character == '-';
		});
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// Value의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
bool_t Has_VisibleCharacter(const string& Value)
{
	return std::any_of(
		Value.begin(),
		Value.end(),
		[](const char_t Character)
		{
			return 0 == std::isspace(static_cast<unsigned char>(Character));
		});
}

// Value.x, Value.y 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t Is_Finite(const float2_t& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y);
}

// Value.x, Value.y, Value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t Is_Finite(const float3_t& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z);
}

// Value.x, Value.y, Value.z, Value.w 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t Is_Finite(const float4_t& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z) && std::isfinite(Value.w);
}

// 메시·텍스처 등의 리소스 슬롯 종류에 대응하는 파일 종류를 돌려준다. 대응 항목이 없으면 END다.
Client::EFFECT_RESOURCE_FILE_KIND FileKindForSlot(const Client::EFFECT_RESOURCE_SLOT eSlot)
{
	if (Client::EFFECT_RESOURCE_SLOT::MESH_MODEL == eSlot)
	{
		return Client::EFFECT_RESOURCE_FILE_KIND::MODEL;
	}

	if (eSlot >= Client::EFFECT_RESOURCE_SLOT::BASE_TEXTURE && eSlot <= Client::EFFECT_RESOURCE_SLOT::DISSOLVE_TEXTURE)
	{
		return Client::EFFECT_RESOURCE_FILE_KIND::TEXTURE;
	}

	return Client::EFFECT_RESOURCE_FILE_KIND::END;
}

// 대표 호출 위치 · EffectDocumentCodecDetail::Read_Int
// pValue가 null인 경우 또는 pValue->Get_Type() 값이 eType와 다른 경우 nullptr를 반환한다. pName로 지정한 JSON 값을 JSON 타입 형식으로 읽는다.
const Client::DATA_JSON_VALUE* Find_Field(
	const Client::DATA_JSON_VALUE& Object, const char_t* pName, const Client::DATA_JSON_TYPE eType, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pValue = Object.Find(pName);

	if (nullptr == pValue || pValue->Get_Type() != eType)
	{
		strOutError = string("Missing or invalid field: ") + pName;
		return nullptr;
	}

	return pValue;
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_Value
// JSON 항목에서 숫자 값을 읽어 OutValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool_t Read_Float(const Client::DATA_JSON_VALUE& Object, const char_t* pName, f32_t& OutValue, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pValue = Find_Field(Object, pName, Client::DATA_JSON_TYPE::NUMBER, strOutError);

	// 판단 1. pValue의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || !std::isfinite(pValue->Get_Number()))
	{
		return false;
	}

	OutValue = static_cast<f32_t>(pValue->Get_Number());

	return std::isfinite(OutValue);
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_ModelCues
// Object, pName, OutValue를 Read_Float에 넘긴다.
bool_t Read_OptionalFloat(
	const Client::DATA_JSON_VALUE& Object, const char_t* pName, f32_t& OutValue, string& strOutError)
{
	if (nullptr == Object.Find(pName))
	{
		return true;
	}

	return Read_Float(Object, pName, OutValue, strOutError);
}

// 호출 위치 · Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_CommonDetail
// JSON 항목에서 숫자 값을 읽어 OutValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool_t Read_Int(const Client::DATA_JSON_VALUE& Object, const char_t* pName, int32_t& OutValue, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pValue = Find_Field(Object, pName, Client::DATA_JSON_TYPE::NUMBER, strOutError);

	// 판단 1. pValue의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || !std::isfinite(pValue->Get_Number()) ||
		pValue->Get_Number() != std::floor(pValue->Get_Number()) ||
		pValue->Get_Number() < static_cast<double>(INT32_MIN) || pValue->Get_Number() > static_cast<double>(INT32_MAX))
	{
		return false;
	}

	OutValue = static_cast<int32_t>(pValue->Get_Number());

	return true;
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_ModelCues
// JSON 항목에서 숫자 값을 읽어 OutValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool_t Read_UInt(const Client::DATA_JSON_VALUE& Object, const char_t* pName, uint32_t& OutValue, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pValue = Find_Field(Object, pName, Client::DATA_JSON_TYPE::NUMBER, strOutError);

	// 판단 1. pValue의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || !std::isfinite(pValue->Get_Number()) ||
		pValue->Get_Number() != std::floor(pValue->Get_Number()) || pValue->Get_Number() < 0.0 ||
		pValue->Get_Number() > static_cast<double>(UINT32_MAX))
	{
		return false;
	}

	OutValue = static_cast<uint32_t>(pValue->Get_Number());

	return true;
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_ModelCues
// Object, pName, OutValue를 Read_UInt에 넘긴다.
bool_t Read_OptionalUInt(
	const Client::DATA_JSON_VALUE& Object, const char_t* pName, uint32_t& OutValue, string& strOutError)
{
	if (nullptr == Object.Find(pName))
	{
		return true;
	}

	return Read_UInt(Object, pName, OutValue, strOutError);
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_V5Detail
// pValue가 null인 경우 false를 반환한다. 입력 JSON 값을 진릿값 형식으로 읽는다. 해석된 결과는 OutValue에 기록한다.
bool_t Read_Bool(const Client::DATA_JSON_VALUE& Object, const char_t* pName, bool_t& OutValue, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pValue = Find_Field(Object, pName, Client::DATA_JSON_TYPE::BOOLEAN, strOutError);

	// 판단 1. pValue의 멤버 Get_Boolean에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pValue)
	{
		return false;
	}

	OutValue = pValue->Get_Boolean();

	return true;
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_ModelCues
// Object, pName, OutValue를 Read_Bool에 넘긴다.
bool_t Read_OptionalBool(
	const Client::DATA_JSON_VALUE& Object, const char_t* pName, bool_t& OutValue, string& strOutError)
{
	if (nullptr == Object.Find(pName))
	{
		return true;
	}

	return Read_Bool(Object, pName, OutValue, strOutError);
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_ModelCues
// JSON 항목에서 문자열 값을 읽어 OutValue에 기록한다.
bool_t Read_String(const Client::DATA_JSON_VALUE& Object, const char_t* pName, string& OutValue, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pValue = Find_Field(Object, pName, Client::DATA_JSON_TYPE::STRING, strOutError);

	// 판단 1. pValue의 멤버 Get_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pValue)
	{
		return false;
	}

	OutValue = pValue->Get_String();

	return true;
}

// 호출 위치 · Loading_EffectDocumentCodec_SourceRecipeIo.cpp의 EffectDocumentCodecDetail::Read_SourceCompilerEvidence
// JSON 항목에서 숫자 값을 읽어 OutValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool_t Read_Double(const Client::DATA_JSON_VALUE& Object, const char_t* pName, f64_t& OutValue, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pValue = Find_Field(Object, pName, Client::DATA_JSON_TYPE::NUMBER, strOutError);

	// 판단 1. pValue의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || !std::isfinite(pValue->Get_Number()))
	{
		return false;
	}

	OutValue = pValue->Get_Number();

	return true;
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_SourceRecipeIo.cpp의 EffectDocumentCodecDetail::Read_SourceRecipe
// pValue가 null인 경우 false를 반환한다. 입력 JSON 값을 문자열 형식으로 읽는다.
bool_t Read_StringArray(
	const Client::DATA_JSON_VALUE& Object, const char_t* pName, vector<string>& OutValues, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pValue = Find_Field(Object, pName, Client::DATA_JSON_TYPE::ARRAY, strOutError);

	// 판단 1. pValue의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pValue)
	{
		return false;
	}

	OutValues.clear();
	OutValues.reserve(pValue->Get_Array().size());

	// 판단 2. OutValues에 넣을 값은 pValue->Get_Array()의 각 항목에서 가져온다.
	for (const Client::DATA_JSON_VALUE& Item : pValue->Get_Array())
	{
		// 판단 2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 Item의 JSON 형식을 먼저 확인한다.
		if (!Item.Is_String())
		{
			strOutError = string("Effect source string array is invalid: ") + pName;
			return false;
		}

		OutValues.push_back(Item.Get_String());
	}

	return true;
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_ModelCues
// JSON 항목에서 숫자 값을 읽어 pOut[iValue]에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool_t Read_Array(
	const Client::DATA_JSON_VALUE& Object, const char_t* pName, f32_t* pOut, const size_t iCount, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pValue = Find_Field(Object, pName, Client::DATA_JSON_TYPE::ARRAY, strOutError);

	// 판단 1. pValue의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || pValue->Get_Array().size() != iCount)
	{
		return false;
	}

	for (size_t iValue = 0u; iValue < iCount; ++iValue)
	{
		const Client::DATA_JSON_VALUE& Item = pValue->Get_Array()[iValue];

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 Item의 JSON 형식을 먼저 확인한다.
		if (!Item.Is_Number() || !std::isfinite(Item.Get_Number()))
		{
			return false;
		}

		pOut[iValue] = static_cast<f32_t>(Item.Get_Number());

		if (!std::isfinite(pOut[iValue]))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_ModelCues
// Object, pName, pOut를 Read_Array에 넘긴다.
bool_t Read_OptionalArray(
	const Client::DATA_JSON_VALUE& Object, const char_t* pName, f32_t* pOut, const size_t iCount, string& strOutError)
{
	if (nullptr == Object.Find(pName))
	{
		return true;
	}

	return Read_Array(Object, pName, pOut, iCount, strOutError);
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_Value
// Object가 JSON 객체가 아닌 경우 false를 반환한다. 입력 JSON 값을 객체 형식으로 읽는다.
bool_t Validate_ExactFields(
	const Client::DATA_JSON_VALUE& Object,
	const initializer_list<string_view> Allowed,
	const string_view Context,
	string& strOutError)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 Object의 JSON 형식을 먼저 확인한다.
	if (!Object.Is_Object())
	{
		strOutError = string(Context) + " must be an object.";
		return false;
	}

	for (const auto& [Name, Value] : Object.Get_Object())
	{
		UNREFERENCED_PARAMETER(Value);

		if (std::find(Allowed.begin(), Allowed.end(), Name) == Allowed.end())
		{
			strOutError = string(Context) + " contains an unknown native-v14 field: " + Name;
			return false;
		}
	}

	return true;
}

// 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_Elements
// Value의 "kind", "admission", "typeDataModuleStableId", "historyId" 필드를 읽는다. 해석된 값은 Out에 기록한다.
bool_t Read_AuthoredRuntimeCarrier(
	const Client::DATA_JSON_VALUE& Value, Client::EFFECT_AUTHORED_RUNTIME_CARRIER_DESC& Out, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pKind = Value.Find("kind");
	const Client::DATA_JSON_VALUE* pAdmission = Value.Find("admission");
	Client::EFFECT_AUTHORED_RUNTIME_CARRIER_DESC Staged;

	// 판단 1. 런타임 carrier는 객체의 버전과 종류·허용 상태를 지원하는 토큰으로 읽어야 한다.
	// 세부 읽기 오류를 보존하고 이유가 없을 때만 형식 오류를 남긴다.
	if (!Value.Is_Object() || nullptr == pKind || !pKind->Is_String() || nullptr == pAdmission ||
		!pAdmission->Is_String() || !Read_UInt(Value, "formatVersion", Staged.iFormatVersion, strOutError) ||
		!Parse_Token(
			pKind->Get_String(),
			AUTHORED_RUNTIME_CARRIER_KIND_TOKENS,
			std::size(AUTHORED_RUNTIME_CARRIER_KIND_TOKENS),
			Staged.eKind) ||
		!Parse_Token(
			pAdmission->Get_String(),
			AUTHORED_RUNTIME_CARRIER_ADMISSION_TOKENS,
			std::size(AUTHORED_RUNTIME_CARRIER_ADMISSION_TOKENS),
			Staged.eAdmission) ||
		Staged.iFormatVersion != Client::EFFECT_AUTHORED_RUNTIME_EXTENSION_PAYLOAD_VERSION)
	{
		if (strOutError.empty())
		{
			strOutError = "Effect authored runtimeCarrier identity is invalid.";
		}

		return false;
	}

	switch (Staged.eKind)
	{
	case Client::EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1:
	case Client::EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1:
	{
		const Client::DATA_JSON_VALUE* pTypeDataModuleStableId = Value.Find("typeDataModuleStableId");

		// 판단 2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pTypeDataModuleStableId의 JSON 형식을 먼저 확인한다.
		if (!Validate_ExactFields(
				Value,
				{"formatVersion", "kind", "admission", "typeDataModuleStableId"},
				"Effect authored Cascade runtimeCarrier",
				strOutError) ||
			nullptr == pTypeDataModuleStableId || !pTypeDataModuleStableId->Is_String())
		{
			if (strOutError.empty())
			{
				strOutError = "Effect authored Cascade runtimeCarrier TypeData join is invalid.";
			}

			return false;
		}

		Staged.strTypeDataModuleStableId = pTypeDataModuleStableId->Get_String();
		break;
	}
	case Client::EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::ANIMATION_TRAIL_BAKED_EDGE_V1:
	{
		const Client::DATA_JSON_VALUE* pHistoryId = Value.Find("historyId");

		if (!Validate_ExactFields(
				Value,
				{"formatVersion", "kind", "admission", "historyId"},
				"Effect authored Animation Trail runtimeCarrier",
				strOutError) ||
			nullptr == pHistoryId || !pHistoryId->Is_String())
		{
			if (strOutError.empty())
			{
				strOutError = "Effect authored Animation Trail runtimeCarrier history join is invalid.";
			}

			return false;
		}

		Staged.strHistoryId = pHistoryId->Get_String();
		break;
	}
	case Client::EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::LIGHT_BAKED_EDGE_ATTACHMENT_V1:
	{
		const Client::DATA_JSON_VALUE* pHistoryId = Value.Find("historyId");
		const Client::DATA_JSON_VALUE* pEdgeLane = Value.Find("edgeLane");

		// 판단 2-1. 구운 라이트의 carrier는 지정된 필드만 가지며 기존 이력 ID와 해당 edge lane을 참조해야 한다.
		// 어느 이력의 어느 지점을 따를지 결정할 수 없으면 거절한다.
		if (!Validate_ExactFields(
				Value,
				{"formatVersion", "kind", "admission", "historyId", "edgeLane"},
				"Effect authored Light runtimeCarrier",
				strOutError) ||
			nullptr == pHistoryId || !pHistoryId->Is_String() || nullptr == pEdgeLane || !pEdgeLane->Is_String() ||
			!Parse_Token(
				pEdgeLane->Get_String(),
				AUTHORED_RUNTIME_BAKED_EDGE_LANE_TOKENS,
				std::size(AUTHORED_RUNTIME_BAKED_EDGE_LANE_TOKENS),
				Staged.eEdgeLane))
		{
			if (strOutError.empty())
			{
				strOutError = "Effect authored Light runtimeCarrier history/lane join is invalid.";
			}

			return false;
		}

		Staged.strHistoryId = pHistoryId->Get_String();
		break;
	}
	default:
		strOutError = "Effect authored runtimeCarrier kind is unsupported.";
		return false;
	}

	Out = std::move(Staged);

	return true;
}

// 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_Value
// Value의 "bakedEdgeHistories" 필드를 읽는다. 해석된 값은 Out에 기록한다.
bool_t Read_AuthoredRuntimeExtensions(
	const Client::DATA_JSON_VALUE& Value, Client::EFFECT_AUTHORED_RUNTIME_EXTENSIONS_DESC& Out, string& strOutError)
{
	const Client::DATA_JSON_VALUE* pHistories = Value.Find("bakedEdgeHistories");
	Client::EFFECT_AUTHORED_RUNTIME_EXTENSIONS_DESC Staged;

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pHistories의 JSON 형식을 먼저 확인한다.
	// 판단 1-1. 런타임 확장은 해당 버전의 고정 필드와 개수 제한이 있는 이력 배열로 시작한다.
	// 자료가 다른 형태이거나 상한을 넘으면 개별 이력에 메모리를 쓰지 않는다.
	if (!Validate_ExactFields(
			Value,
			{"formatVersion", "bakedEdgeHistories"},
			"Effect authored runtimeExtensions",
			strOutError) ||
		!Read_UInt(Value, "formatVersion", Staged.iFormatVersion, strOutError) ||
		Staged.iFormatVersion != Client::EFFECT_AUTHORED_RUNTIME_EXTENSION_PAYLOAD_VERSION || nullptr == pHistories ||
		!pHistories->Is_Array() || pHistories->Get_Array().size() > MAX_AUTHORED_RUNTIME_EDGE_HISTORIES)
	{
		if (strOutError.empty())
		{
			strOutError = "Effect authored runtimeExtensions are invalid.";
		}

		return false;
	}

	size_t iTotalSampleCount = 0u;
	string strPreviousHistoryId;
	Staged.BakedEdgeHistories.reserve(pHistories->Get_Array().size());

	// 판단 2. pHistories->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const Client::DATA_JSON_VALUE& HistoryValue : pHistories->Get_Array())
	{
		const Client::DATA_JSON_VALUE* pHistoryId = HistoryValue.Find("historyId");
		const Client::DATA_JSON_VALUE* pCoordinateBasis = HistoryValue.Find("coordinateBasis");
		const Client::DATA_JSON_VALUE* pSamples = HistoryValue.Find("samples");
		Client::EFFECT_AUTHORED_RUNTIME_EDGE_HISTORY_DESC History;

		// 판단 2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pHistoryId의 JSON 형식을 먼저 확인한다.
		// 판단 2-2. 구운 이력의 좌표와 시각을 해석하려면 정해진 필드, 원본 종료 시각과 재생 상한이 필요하다.
		// 메타데이터를 읽지 못하면 표본을 그 이력에 넣지 않는다.
		if (!Validate_ExactFields(
				HistoryValue,
				{"historyId", "coordinateBasis", "sourceEndTimeSeconds", "playbackClampSeconds", "samples"},
				"Effect authored baked-edge history",
				strOutError) ||
			nullptr == pHistoryId || !pHistoryId->Is_String() || nullptr == pCoordinateBasis ||
			!pCoordinateBasis->Is_String() || nullptr == pSamples || !pSamples->Is_Array() ||
			pSamples->Get_Array().size() < 2u ||
			pSamples->Get_Array().size() > MAX_AUTHORED_RUNTIME_EDGE_SAMPLES_PER_HISTORY ||
			!Parse_Token(
				pCoordinateBasis->Get_String(),
				AUTHORED_RUNTIME_COORDINATE_BASIS_TOKENS,
				std::size(AUTHORED_RUNTIME_COORDINATE_BASIS_TOKENS),
				History.eCoordinateBasis) ||
			!Read_Float(HistoryValue, "sourceEndTimeSeconds", History.fSourceEndTimeSeconds, strOutError) ||
			!Read_Float(HistoryValue, "playbackClampSeconds", History.fPlaybackClampSeconds, strOutError))
		{
			if (strOutError.empty())
			{
				strOutError = "Effect authored baked-edge history is invalid.";
			}

			return false;
		}

		History.strHistoryId = pHistoryId->Get_String();

		// 판단 2-2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!Is_StableId(History.strHistoryId) ||
			(!strPreviousHistoryId.empty() && History.strHistoryId <= strPreviousHistoryId) ||
			History.fSourceEndTimeSeconds <= 0.f ||
			History.fSourceEndTimeSeconds > MAX_AUTHORED_RUNTIME_EDGE_TIME_SECONDS ||
			History.fPlaybackClampSeconds <= 0.f || History.fPlaybackClampSeconds > History.fSourceEndTimeSeconds)
		{
			strOutError = "Effect authored baked-edge history identity/timing is invalid.";
			return false;
		}

		strPreviousHistoryId = History.strHistoryId;
		iTotalSampleCount += pSamples->Get_Array().size();

		if (iTotalSampleCount > MAX_AUTHORED_RUNTIME_EDGE_SAMPLES_TOTAL)
		{
			strOutError = "Effect authored baked-edge history sample budget is exceeded.";
			return false;
		}

		f32_t fPreviousTime = -1.f;
		History.Samples.reserve(pSamples->Get_Array().size());

		// 판단 2-3. History.Samples에 넣을 값은 pSamples->Get_Array()의 각 항목에서 가져온다.
		for (const Client::DATA_JSON_VALUE& SampleValue : pSamples->Get_Array())
		{
			Client::EFFECT_AUTHORED_RUNTIME_EDGE_SAMPLE_DESC Sample;

			// 판단 2-4. 표본의 양쪽 edge와 제어점은 UE3 센티미터 좌표이고 시각은 직전 표본 이후·원본 끝 이내여야 한다.
			// 시간 역전이나 빠진 좌표가 있는 표본으로 궤적을 만들지 않는다.
			if (!Validate_ExactFields(
					SampleValue,
					{"relativeTimeSeconds", "firstEdgeUE3Cm", "controlPointUE3Cm", "secondEdgeUE3Cm"},
					"Effect authored baked-edge sample",
					strOutError) ||
				!Read_Float(SampleValue, "relativeTimeSeconds", Sample.fRelativeTimeSeconds, strOutError) ||
				!Read_Array(SampleValue, "firstEdgeUE3Cm", &Sample.vFirstEdgeUE3Cm.x, 3u, strOutError) ||
				!Read_Array(SampleValue, "controlPointUE3Cm", &Sample.vControlPointUE3Cm.x, 3u, strOutError) ||
				!Read_Array(SampleValue, "secondEdgeUE3Cm", &Sample.vSecondEdgeUE3Cm.x, 3u, strOutError) ||
				Sample.fRelativeTimeSeconds <= fPreviousTime || Sample.fRelativeTimeSeconds < 0.f ||
				Sample.fRelativeTimeSeconds > History.fSourceEndTimeSeconds + 5.0e-5f)
			{
				if (strOutError.empty())
				{
					strOutError = "Effect authored baked-edge sample is invalid.";
				}

				return false;
			}

			const auto CoordinatesBounded = [](const float3_t& Coordinates)
			{
				return Is_Finite(Coordinates) &&
					   std::abs(Coordinates.x) <= MAX_AUTHORED_RUNTIME_EDGE_COORDINATE_UE3_CM &&
					   std::abs(Coordinates.y) <= MAX_AUTHORED_RUNTIME_EDGE_COORDINATE_UE3_CM &&
					   std::abs(Coordinates.z) <= MAX_AUTHORED_RUNTIME_EDGE_COORDINATE_UE3_CM;
			};

			if (!CoordinatesBounded(Sample.vFirstEdgeUE3Cm) || !CoordinatesBounded(Sample.vControlPointUE3Cm) ||
				!CoordinatesBounded(Sample.vSecondEdgeUE3Cm))
			{
				strOutError = "Effect authored baked-edge coordinates are invalid.";
				return false;
			}

			fPreviousTime = Sample.fRelativeTimeSeconds;
			History.Samples.push_back(std::move(Sample));
		}

		if (std::abs(History.Samples.front().fRelativeTimeSeconds) > 1.0e-6f ||
			std::abs(History.Samples.back().fRelativeTimeSeconds - History.fSourceEndTimeSeconds) > 5.0e-5f)
		{
			strOutError = "Effect authored baked-edge history does not close at its declared source interval.";
			return false;
		}

		Staged.BakedEdgeHistories.push_back(std::move(History));
	}

	Out = std::move(Staged);

	return true;
}

// 호출 위치 · Loading_EffectDocumentCodec_SourceValidation.cpp의 CEffectDocumentCodec::Validate_SourceContract
// SHA-256 문자열이 64자리인지 확인하고 각 문자가 허용된 16진수 표기인지 검사한다.
bool_t Is_LowerHexSha256(const string_view Value)
{
	return 64u == Value.size() && std::all_of(
									  Value.begin(),
									  Value.end(),
									  [](const char_t Character)
									  {
										  return (Character >= '0' && Character <= '9') ||
												 (Character >= 'a' && Character <= 'f');
									  });
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_SourceValidation.cpp의 CEffectDocumentCodec::Validate_SourceContract
// Result의 접두사를 EffectPrefix와 비교해 문자열을 분류한다.
string Normalize_SourceModuleClass(const string_view Value)
{
	string Result(Value);
	std::transform(
		Result.begin(),
		Result.end(),
		Result.begin(),
		[](const unsigned char Character)
		{
			return static_cast<char_t>(std::tolower(Character));
		});
	constexpr string_view EffectPrefix = "efparticlemodule";

	if (Result.starts_with(EffectPrefix))
	{
		Result = "particlemodule" + Result.substr(EffectPrefix.size());
	}

	constexpr string_view SeededSuffix = "_seeded";

	if (Result.ends_with(SeededSuffix))
	{
		Result.resize(Result.size() - SeededSuffix.size());
	}

	return Result;
}

// 호출 위치 · Loading_EffectDocumentCodec_SourceValidation.cpp의 CEffectDocumentCodec::Validate_SourceContract
// 원본 모듈 클래스 이름의 표기를 정규화해 같은 클래스인지 정확하게 대조할 수 있게 한다.
string Canonicalize_ExactSourceModuleClass(const string_view Value)
{
	string Result(Value);
	std::transform(
		Result.begin(),
		Result.end(),
		Result.begin(),
		[](const unsigned char Character)
		{
			return static_cast<char_t>(std::tolower(Character));
		});

	return Result;
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_MaterialValidation.cpp의 EffectDocumentCodecDetail::Read_Distribution
// Normalized가 "distributionfloatparticleparameter", "distributionvectorparticleparameter" 허용 토큰 중 하나인지 확인한다.
bool_t Is_ParticleParameterDistribution(const string_view Value)
{
	string Normalized(Value);
	std::transform(
		Normalized.begin(),
		Normalized.end(),
		Normalized.begin(),
		[](const unsigned char Character)
		{
			return static_cast<char_t>(std::tolower(Character));
		});

	return Normalized == "distributionfloatparticleparameter" || Normalized == "distributionvectorparticleparameter";
}

// 호출 위치 · Loading_EffectDocumentCodec_SourceValidation.cpp의 CEffectDocumentCodec::Validate_SourceContract
// Normalized의 접두사를 "unresolved"와 비교해 문자열을 분류한다.
bool_t Is_UnresolvedSourceToken(const string_view Value)
{
	string Normalized(Value);
	std::transform(
		Normalized.begin(),
		Normalized.end(),
		Normalized.begin(),
		[](const unsigned char Character)
		{
			return static_cast<char_t>(std::tolower(Character));
		});

	return Normalized.starts_with("unresolved");
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_SourceValidation.cpp의 CEffectDocumentCodec::Validate_SourceContract
// eType가 EFFECT_RENDERER_TYPE::STANDALONE_MESH인 분기에서는 EFFECT_ELEMENT_KIND::MESH를 반환한다. EFFECT_RENDERER_TYPE::LEGACY_STANDALONE_SPRITE 분기의 결과는 EFFECT_ELEMENT_KIND::SPRITE다.
Client::EFFECT_ELEMENT_KIND Kind_ForRenderer(const Client::EFFECT_RENDERER_TYPE eType)
{
	switch (eType)
	{
	case EFFECT_RENDERER_TYPE::STANDALONE_MESH:
		return EFFECT_ELEMENT_KIND::MESH;
	case EFFECT_RENDERER_TYPE::LEGACY_STANDALONE_SPRITE:
		return EFFECT_ELEMENT_KIND::SPRITE;
	case EFFECT_RENDERER_TYPE::MESH_PARTICLE:
	case EFFECT_RENDERER_TYPE::SPRITE_PARTICLE:
		return EFFECT_ELEMENT_KIND::PARTICLE;
	case EFFECT_RENDERER_TYPE::DECAL_PARTICLE:
		return EFFECT_ELEMENT_KIND::DECAL;
	case EFFECT_RENDERER_TYPE::ANIM_TRAIL:
	case EFFECT_RENDERER_TYPE::CASCADE_RIBBON:
		return EFFECT_ELEMENT_KIND::TRAIL;
	case EFFECT_RENDERER_TYPE::LIGHT_PARTICLE:
		return EFFECT_ELEMENT_KIND::LIGHT;
	case EFFECT_RENDERER_TYPE::SCREEN_POST:
		return EFFECT_ELEMENT_KIND::SCREEN_POST;
	default:
		return EFFECT_ELEMENT_KIND::END;
	}
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Write_Detail
// Value.x, Value.y 값을 출력 스트림에 기록해 해당 자료의 저장 표현을 구성한다.
void Write_Float2(ostringstream& Output, const float2_t& Value)
{
	Output << '[' << Value.x << ", " << Value.y << ']';
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Write_Elements
// Value.x, Value.y, Value.z 값을 출력 스트림에 기록해 해당 자료의 저장 표현을 구성한다.
void Write_Float3(ostringstream& Output, const float3_t& Value)
{
	Output << '[' << Value.x << ", " << Value.y << ", " << Value.z << ']';
}

// 대표 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Write_Elements
// Value.x, Value.y, Value.z 값을 출력 스트림에 기록해 해당 자료의 저장 표현을 구성한다.
void Write_Float4(ostringstream& Output, const float4_t& Value)
{
	Output << '[' << Value.x << ", " << Value.y << ", " << Value.z << ", " << Value.w << ']';
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_SourceRecipeIo.cpp의 EffectDocumentCodecDetail::Write_SourceRecipe
// Values를 순서대로 이스케이프해 따옴표와 쉼표를 포함한 JSON 문자열 배열로 output에 기록한다.
void Write_StringArray(ostringstream& Output, const vector<string>& Values)
{
	Output << '[';

	for (size_t iValue = 0u; iValue < Values.size(); ++iValue)
	{
		if (iValue > 0u)
		{
			Output << ", ";
		}

		Output << '"' << Client::CDataJson::Escape(Values[iValue]) << '"';
	}

	Output << ']';
}

// 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_Elements
// Validate_ExactFields에서 Value, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t Read_Renderer(const Client::DATA_JSON_VALUE& Value, Client::EFFECT_RENDERER_DESC& Out, string& strOutError)
{
	// 판단 1. Find_Field도 Value를 사용하므로 먼저 Validate_ExactFields의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_ExactFields(Value, {"type", "sourceSpace"}, "Effect source renderer", strOutError))
	{
		return false;
	}

	const Client::DATA_JSON_VALUE* pType = Find_Field(Value, "type", Client::DATA_JSON_TYPE::STRING, strOutError);
	const Client::DATA_JSON_VALUE* pSpace =
		Find_Field(Value, "sourceSpace", Client::DATA_JSON_TYPE::STRING, strOutError);

	if (nullptr == pType || nullptr == pSpace ||
		!Parse_Token(pType->Get_String(), RENDERER_TYPE_TOKENS, std::size(RENDERER_TYPE_TOKENS), Out.eType) ||
		!Parse_Token(pSpace->Get_String(), SOURCE_SPACE_TOKENS, std::size(SOURCE_SPACE_TOKENS), Out.eSourceSpace))
	{
		strOutError = "Effect source renderer is invalid.";
		return false;
	}

	return true;
}

NS_END
