#include "Loading_EffectDocumentCodec_Internal.h"
#include "Client_StdDefines.h"
#include "Effect_MaterialTemplate.h"
#include <cctype>
#include <climits>

using namespace Client::EffectDocumentCodecDetail;

NS_BEGIN(Client::EffectDocumentCodecDetail)

enum class AUTHORING_OVERRIDE_TARGET_STATUS : uint8_t
{
	FOUND,
	MISSING,
	INVALID_ID,
	AMBIGUOUS
};

enum class AUTHORING_RESOURCE_TARGET_STORAGE : uint8_t
{
	RESOURCE_BINDING,
	MATERIAL_EXECUTION_LANE,
	SOURCE_MATERIAL_TEXTURE
};

// EffectDocumentCodecDetail::Get_AuthoringResourceTargetAssetId가 Target로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct AUTHORING_RESOURCE_TARGET final
{
	AUTHORING_RESOURCE_TARGET_STORAGE eStorage = AUTHORING_RESOURCE_TARGET_STORAGE::RESOURCE_BINDING;
	size_t iIndex = 0u;
	Client::EFFECT_RESOURCE_FILE_KIND eExpectedKind = Client::EFFECT_RESOURCE_FILE_KIND::END;
};

// 호출 위치 · EffectDocumentCodecDetail::Resolve_AuthoringResourceTarget
// strValue 문자열의 시작 부분이 strPrefix와 일치하는지 검사한다.
bool_t Starts_With(const string_view strValue, const string_view strPrefix)
{
	return strValue.size() >= strPrefix.size() && 0 == strValue.compare(0u, strPrefix.size(), strPrefix);
}

// 대표 호출 위치 · EffectDocumentCodecDetail::Read_AuthoringOverrides
// strSlotId 값이 Client::EFFECT_MESH_SHAPE_SLOT_ID와 같은 경우 Out.eExpectedKind에 Client::EFFECT_RESOURCE_FILE_KIND::MODEL 열거값을 기록한다.
AUTHORING_OVERRIDE_TARGET_STATUS Resolve_AuthoringResourceTarget(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId, AUTHORING_RESOURCE_TARGET& Out)
{
	Out = {};

	if (strSlotId.empty())
	{
		return AUTHORING_OVERRIDE_TARGET_STATUS::INVALID_ID;
	}

	string_view strTargetId;

	if (Starts_With(strSlotId, Client::EFFECT_MATERIAL_EXECUTION_LANE_STABLE_SLOT_PREFIX))
	{
		if (!Client::Try_ParseEffectMaterialExecutionLaneStableSlotId(strSlotId, strTargetId))
		{
			return AUTHORING_OVERRIDE_TARGET_STATUS::INVALID_ID;
		}

		size_t iMatchCount = 0u;

		for (size_t i = 0u; i < Element.Material.Execution.TextureLanes.size(); ++i)
		{
			// 판단 1. .strLaneId와 strTargetId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
			if (Element.Material.Execution.TextureLanes[i].strLaneId != strTargetId)
			{
				continue;
			}

			Out.eStorage = AUTHORING_RESOURCE_TARGET_STORAGE::MATERIAL_EXECUTION_LANE;
			Out.iIndex = i;
			Out.eExpectedKind = Client::EFFECT_RESOURCE_FILE_KIND::TEXTURE;
			++iMatchCount;
		}

		return 0u == iMatchCount ? AUTHORING_OVERRIDE_TARGET_STATUS::MISSING
								 : (1u == iMatchCount ? AUTHORING_OVERRIDE_TARGET_STATUS::FOUND
													  : AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS);
	}

	if (Starts_With(strSlotId, Client::EFFECT_SOURCE_MATERIAL_TEXTURE_STABLE_SLOT_PREFIX))
	{
		if (!Client::Try_ParseEffectSourceMaterialTextureStableSlotId(strSlotId, strTargetId))
		{
			return AUTHORING_OVERRIDE_TARGET_STATUS::INVALID_ID;
		}

		size_t iMatchCount = 0u;

		for (size_t i = 0u; i < Element.Material.SourceMaterial.Textures.size(); ++i)
		{
			if (Element.Material.SourceMaterial.Textures[i].strName != strTargetId)
			{
				continue;
			}

			Out.eStorage = AUTHORING_RESOURCE_TARGET_STORAGE::SOURCE_MATERIAL_TEXTURE;
			Out.iIndex = i;
			Out.eExpectedKind = Client::EFFECT_RESOURCE_FILE_KIND::TEXTURE;
			++iMatchCount;
		}

		return 0u == iMatchCount ? AUTHORING_OVERRIDE_TARGET_STATUS::MISSING
								 : (1u == iMatchCount ? AUTHORING_OVERRIDE_TARGET_STATUS::FOUND
													  : AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS);
	}

	size_t iMatchCount = 0u;

	for (size_t i = 0u; i < Element.ResourceBindings.size(); ++i)
	{
		if (Element.ResourceBindings[i].strSlotId != strSlotId)
		{
			continue;
		}

		Out.eStorage = AUTHORING_RESOURCE_TARGET_STORAGE::RESOURCE_BINDING;
		Out.iIndex = i;
		++iMatchCount;
	}

	if (0u == iMatchCount)
	{
		return AUTHORING_OVERRIDE_TARGET_STATUS::MISSING;
	}

	if (1u != iMatchCount)
	{
		return AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS;
	}

	if (strSlotId == Client::EFFECT_MESH_SHAPE_SLOT_ID)
	{
		Out.eExpectedKind = Client::EFFECT_RESOURCE_FILE_KIND::MODEL;
	}
	else
	{
		const Client::EFFECT_MATERIAL_INPUT_SLOT_DESC* pInput =
			Client::Find_EffectMaterialInput(Element.Material.strTemplateId, strSlotId);

		// 판단 2. pInput의 멤버 eAllowedResourceKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pInput)
		{
			return AUTHORING_OVERRIDE_TARGET_STATUS::INVALID_ID;
		}

		Out.eExpectedKind = pInput->eAllowedResourceKind;
	}

	return Out.eExpectedKind == Client::EFFECT_RESOURCE_FILE_KIND::END ? AUTHORING_OVERRIDE_TARGET_STATUS::INVALID_ID
																	   : AUTHORING_OVERRIDE_TARGET_STATUS::FOUND;
}

// 대상의 저장 위치와 인덱스에 따라 원본 요소의 재질 실행 자원 또는 일반 자원 바인딩에 들어 있는 에셋 ID를 조회한다.
const string& Get_AuthoringResourceTargetAssetId(
	const Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_RESOURCE_TARGET& Target)
{
	switch (Target.eStorage)
	{
	case AUTHORING_RESOURCE_TARGET_STORAGE::MATERIAL_EXECUTION_LANE:
		return Element.Material.Execution.TextureLanes[Target.iIndex].strAssetId;
	case AUTHORING_RESOURCE_TARGET_STORAGE::SOURCE_MATERIAL_TEXTURE:
		return Element.Material.SourceMaterial.Textures[Target.iIndex].strAssetId;
	case AUTHORING_RESOURCE_TARGET_STORAGE::RESOURCE_BINDING:
	default:
		return Element.ResourceBindings[Target.iIndex].strAssetId;
	}
}

// 편집 가능한 요소에서도 읽기용 조회와 같은 대상 선택 규칙을 따라 실제 저장 필드의 문자열 참조를 반환한다.
string& Get_AuthoringResourceTargetAssetId(
	Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_RESOURCE_TARGET& Target)
{
	return const_cast<string&>(
		Get_AuthoringResourceTargetAssetId(static_cast<const Client::EFFECT_ELEMENT_DESC&>(Element), Target));
}

// EffectDocumentCodecDetail::Get_AuthoringScalarTargetValue가 Target로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct AUTHORING_SCALAR_TARGET final
{
	bool_t bHasSourceMaterial = false;
	size_t iSourceMaterialIndex = 0u;
	vector<size_t> ExecutionIndices;
};

// 대표 호출 위치 · CEffectDocumentCodec::Set_AuthoringColorOverride
// strName가 비어 있는 경우 AUTHORING_OVERRIDE_TARGET_STATUS::INVALID_ID를 반환한다.
AUTHORING_OVERRIDE_TARGET_STATUS Resolve_AuthoringScalarTarget(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strName, AUTHORING_SCALAR_TARGET& Out)
{
	Out = {};

	if (strName.empty())
	{
		return AUTHORING_OVERRIDE_TARGET_STATUS::INVALID_ID;
	}

	size_t iSourceMatchCount = 0u;

	for (size_t i = 0u; i < Element.Material.SourceMaterial.Scalars.size(); ++i)
	{
		if (Element.Material.SourceMaterial.Scalars[i].strName != strName)
		{
			continue;
		}

		Out.bHasSourceMaterial = true;
		Out.iSourceMaterialIndex = i;
		++iSourceMatchCount;
	}

	// 판단 1. 원본 재질에서 같은 스칼라 이름이 두 번 나오면 덮어쓸 대상이 모호하다. 유일한 원본과 실행 패킷의 모든 대응 슬롯을 구분해 함께 갱신할 수 있게 한다.
	if (iSourceMatchCount > 1u)
	{
		return AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS;
	}

	for (size_t i = 0u; i < Element.Material.Execution.Scalars.size(); ++i)
	{
		if (Element.Material.Execution.Scalars[i].strName != strName)
		{
			continue;
		}

		Out.ExecutionIndices.push_back(i);
	}

	return Out.bHasSourceMaterial || !Out.ExecutionIndices.empty() ? AUTHORING_OVERRIDE_TARGET_STATUS::FOUND
																   : AUTHORING_OVERRIDE_TARGET_STATUS::MISSING;
}

// 대표 호출 위치 · EffectDocumentCodecDetail::Read_AuthoringOverrides
// 원본 재질 스칼라가 있으면 그 값을 읽고 없으면 대응하는 실행 스칼라를 읽는다.
f32_t Get_AuthoringScalarTargetValue(const Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_SCALAR_TARGET& Target)
{
	return Target.bHasSourceMaterial ? Element.Material.SourceMaterial.Scalars[Target.iSourceMaterialIndex].fValue
									 : Element.Material.Execution.Scalars[Target.ExecutionIndices.front()].fValue;
}

// 대표 호출 위치 · CEffectDocumentCodec::Set_AuthoringScalarOverride
// Target.ExecutionIndices의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
bool_t Is_AuthoringScalarTargetConsistent(
	const Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_SCALAR_TARGET& Target)
{
	const f32_t fValue = Get_AuthoringScalarTargetValue(Element, Target);

	return std::all_of(
		Target.ExecutionIndices.begin(),
		Target.ExecutionIndices.end(),
		[&Element, fValue](const size_t iIndex)
		{
			return Element.Material.Execution.Scalars[iIndex].fValue == fValue;
		});
}

// 호출 위치 · CEffectDocumentCodec::Build_GenericAuthoredElementReimportStage
// 원본 재질과 실행 스칼라에 연결된 저작 대상들을 찾아 동일 편집 값을 반영한다.
void Set_AuthoringScalarTargetValue(
	Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_SCALAR_TARGET& Target, const f32_t fValue)
{
	if (Target.bHasSourceMaterial)
	{
		Element.Material.SourceMaterial.Scalars[Target.iSourceMaterialIndex].fValue = fValue;
	}

	for (const size_t iIndex : Target.ExecutionIndices)
	{
		Element.Material.Execution.Scalars[iIndex].fValue = fValue;
	}
}

enum class AUTHORING_COLOR_EXECUTION_TARGET_STORAGE : uint8_t
{
	MATERIAL_EXECUTION_VECTOR,
	MATERIAL_EXECUTION_ARTIST_PARAMETER,
	MATERIAL_EXECUTION_COLOR
};

// EffectDocumentCodecDetail::AUTHORING_COLOR_TARGET가 ExecutionTargets의 원소로 보관한다. 한 원소에는 eStorage, iIndex 값이 함께 들어간다.
struct AUTHORING_COLOR_EXECUTION_TARGET final
{
	AUTHORING_COLOR_EXECUTION_TARGET_STORAGE eStorage =
		AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_VECTOR;
	size_t iIndex = 0u;
};

// EffectDocumentCodecDetail::Get_AuthoringColorTargetValue가 Target로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct AUTHORING_COLOR_TARGET final
{
	bool_t bHasSourceMaterial = false;
	size_t iSourceMaterialIndex = 0u;
	vector<AUTHORING_COLOR_EXECUTION_TARGET> ExecutionTargets;
};

const float4_t& Get_AuthoringColorExecutionTargetValue(
	const Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_COLOR_EXECUTION_TARGET& Target);

// 대표 호출 위치 · CEffectDocumentCodec::Set_AuthoringColorOverride
// strName가 비어 있는 경우 AUTHORING_OVERRIDE_TARGET_STATUS::INVALID_ID를 반환한다.
AUTHORING_OVERRIDE_TARGET_STATUS Resolve_AuthoringColorTarget(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strName, AUTHORING_COLOR_TARGET& Out)
{
	Out = {};

	if (strName.empty())
	{
		return AUTHORING_OVERRIDE_TARGET_STATUS::INVALID_ID;
	}

	size_t iSourceMatchCount = 0u;

	for (size_t i = 0u; i < Element.Material.SourceMaterial.Vectors.size(); ++i)
	{
		if (Element.Material.SourceMaterial.Vectors[i].strName != strName)
		{
			continue;
		}

		Out.bHasSourceMaterial = true;
		Out.iSourceMaterialIndex = i;
		++iSourceMatchCount;
	}

	// 판단 1. 한 원본 재질에 같은 색 이름이 여럿이면 사용자가 고른 대상을 특정할 수 없다. 유일한 원본과 실행 벡터·색 행의 대응 위치를 모아 반환한다.
	if (iSourceMatchCount > 1u)
	{
		return AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS;
	}

	const auto Find = [&](const auto& Rows, const AUTHORING_COLOR_EXECUTION_TARGET_STORAGE eStorage)
	{
		for (size_t i = 0u; i < Rows.size(); ++i)
		{
			if (Rows[i].strName != strName)
			{
				continue;
			}

			Out.ExecutionTargets.push_back({eStorage, i});
		}
	};

	Find(Element.Material.Execution.Vectors, AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_VECTOR);
	Find(
		Element.Material.Execution.ArtistParameters,
		AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_ARTIST_PARAMETER);
	Find(Element.Material.Execution.Colors, AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_COLOR);

	return Out.bHasSourceMaterial || !Out.ExecutionTargets.empty() ? AUTHORING_OVERRIDE_TARGET_STATUS::FOUND
																   : AUTHORING_OVERRIDE_TARGET_STATUS::MISSING;
}

// 호출 위치 · EffectDocumentCodecDetail::Is_AuthoringColorTargetConsistent
// Element, Target.ExecutionTargets.front()를 Get_AuthoringColorExecutionTargetValue에 넘긴다.
const float4_t& Get_AuthoringColorTargetValue(
	const Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_COLOR_TARGET& Target)
{
	if (Target.bHasSourceMaterial)
	{
		return Element.Material.SourceMaterial.Vectors[Target.iSourceMaterialIndex].vValue;
	}

	return Get_AuthoringColorExecutionTargetValue(Element, Target.ExecutionTargets.front());
}

// 호출 위치 · EffectDocumentCodecDetail::Get_AuthoringColorTargetValue
// 저장 위치 종류와 인덱스로 재질 실행 색상의 실제 보관 위치를 선택해 반환한다.
const float4_t& Get_AuthoringColorExecutionTargetValue(
	const Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_COLOR_EXECUTION_TARGET& Target)
{
	switch (Target.eStorage)
	{
	case AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_VECTOR:
		return Element.Material.Execution.Vectors[Target.iIndex].vValue;
	case AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_ARTIST_PARAMETER:
		return Element.Material.Execution.ArtistParameters[Target.iIndex].vValue;
	case AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_COLOR:
	default:
		return Element.Material.Execution.Colors[Target.iIndex].vValue;
	}
}

// 대표 호출 위치 · CEffectDocumentCodec::Set_AuthoringColorOverride
// Target.ExecutionTargets의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
bool_t Is_AuthoringColorTargetConsistent(
	const Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_COLOR_TARGET& Target)
{
	const float4_t& vValue = Get_AuthoringColorTargetValue(Element, Target);

	return std::all_of(
		Target.ExecutionTargets.begin(),
		Target.ExecutionTargets.end(),
		[&Element, &vValue](const AUTHORING_COLOR_EXECUTION_TARGET& ExecutionTarget)
		{
			const float4_t& vExecutionValue = Get_AuthoringColorExecutionTargetValue(Element, ExecutionTarget);

			return vExecutionValue.x == vValue.x && vExecutionValue.y == vValue.y && vExecutionValue.z == vValue.z &&
				   vExecutionValue.w == vValue.w;
		});
}

// 직접 호출 위치 · CEffectDocumentCodec::Build_GenericAuthoredElementReimportStage(Loading_EffectDocumentCodec_AuthoringOverrides.cpp), CEffectDocumentCodec::Reset_AuthoringColorOverride(Loading_EffectDocumentCodec_AuthoringOverrides.cpp), CEffectDocumentCodec::Set_AuthoringColorOverride(Loading_EffectDocumentCodec_AuthoringOverrides.cpp).
void Set_AuthoringColorTargetValue(
	Client::EFFECT_ELEMENT_DESC& Element, const AUTHORING_COLOR_TARGET& Target, const float4_t& vValue)
{
	// 판단 1. 원본 재질 벡터가 연결된 경우 그 색을 갱신하고 실행 대상 종류에 따라 해당 색상 필드에도 vValue를 반영한다.
	if (Target.bHasSourceMaterial)
	{
		Element.Material.SourceMaterial.Vectors[Target.iSourceMaterialIndex].vValue = vValue;
	}

	for (const AUTHORING_COLOR_EXECUTION_TARGET& ExecutionTarget : Target.ExecutionTargets)
	{
		switch (ExecutionTarget.eStorage)
		{
		case AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_VECTOR:
			Element.Material.Execution.Vectors[ExecutionTarget.iIndex].vValue = vValue;
			break;
		case AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_ARTIST_PARAMETER:
			Element.Material.Execution.ArtistParameters[ExecutionTarget.iIndex].vValue = vValue;
			break;
		case AUTHORING_COLOR_EXECUTION_TARGET_STORAGE::MATERIAL_EXECUTION_COLOR:
		default:
			Element.Material.Execution.Colors[ExecutionTarget.iIndex].vValue = vValue;
			break;
		}
	}
}

// 대표 호출 위치 · CEffectDocumentCodec::Set_AuthoringColorOverride
// x, y, z, w 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Same_Float4(const float4_t& Left, const float4_t& Right)
{
	return Left.x == Right.x && Left.y == Right.y && Left.z == Right.z && Left.w == Right.w;
}

/* Artist overrides are only meaningful against slots and parameters the
	   compiler already produced for this element. Anything else would let the
	   tool invent a lane the source never had, so it is rejected here rather
	   than silently dropped. */
// 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_Elements
// Value의 "resources", "scalars", "colors" 필드를 읽는다. 해석된 값은 Out에 기록한다.
bool_t Read_AuthoringOverrides(
	const Client::DATA_JSON_VALUE& Value, Client::EFFECT_ELEMENT_DESC& Out, string& strOutError)
{
	if (!Validate_ExactFields(Value, {"resources", "scalars", "colors"}, "Effect authoring overrides", strOutError))
	{
		return false;
	}

	const Client::DATA_JSON_VALUE* pResources = Value.Find("resources");
	const Client::DATA_JSON_VALUE* pScalars = Value.Find("scalars");
	const Client::DATA_JSON_VALUE* pColors = Value.Find("colors");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pResources의 JSON 형식을 먼저 확인한다.
	if (nullptr == pResources || !pResources->Is_Array() || nullptr == pScalars || !pScalars->Is_Array() ||
		nullptr == pColors || !pColors->Is_Array())
	{
		strOutError = "Effect authoring override arrays are invalid.";
		return false;
	}

	if (pResources->Get_Array().empty() && pScalars->Get_Array().empty() && pColors->Get_Array().empty())
	{
		strOutError = "Effect authoring overrides must be omitted when no override exists.";
		return false;
	}

	set<string> Seen;

	// 판단 2. pResources->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const Client::DATA_JSON_VALUE& Row : pResources->Get_Array())
	{
		Client::EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC Override;

		if (!Row.Is_Object() ||
			!Validate_ExactFields(
				Row,
				{"slotId", "assetId", "compilerAssetId"},
				"Effect authoring override resource",
				strOutError) ||
			!Read_String(Row, "slotId", Override.strSlotId, strOutError) ||
			!Read_String(Row, "assetId", Override.strAssetId, strOutError) ||
			!Read_String(Row, "compilerAssetId", Override.strCompilerAssetId, strOutError))
		{
			return false;
		}

		// 판단 2-1. Seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Seen.insert("r:" + Override.strSlotId).second)
		{
			strOutError = "Effect authoring override resource slot is duplicated: " + Override.strSlotId;
			return false;
		}

		AUTHORING_RESOURCE_TARGET Target;
		const AUTHORING_OVERRIDE_TARGET_STATUS eTargetStatus =
			Resolve_AuthoringResourceTarget(Out, Override.strSlotId, Target);

		if (eTargetStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND)
		{
			strOutError =
				"Effect authoring override resource target is missing, invalid, or ambiguous: " + Override.strSlotId;
			return false;
		}

		Client::EFFECT_RESOURCE_FILE_KIND eArtistKind = Client::EFFECT_RESOURCE_FILE_KIND::END;
		Client::EFFECT_RESOURCE_FILE_KIND eCompilerKind = Client::EFFECT_RESOURCE_FILE_KIND::END;

		// 판단 2-2. 저작자가 고른 자원 경로는 대상 종류에 안전해야 하고 슬롯·저작 종류와 컴파일러 자원 종류가 일치해야 한다.
		// 잘못된 덮어쓰기는 문제의 슬롯 ID와 함께 거절한다.
		if (Override.strAssetId.empty() ||
			!Client::CEffectDocumentCodec::Is_SafeElementResourceAssetId(
				Out.eKind,
				Override.strSlotId,
				Override.strAssetId,
				&eArtistKind) ||
			eArtistKind != Target.eExpectedKind ||
			(!Override.strCompilerAssetId.empty() && (!Client::CEffectDocumentCodec::Is_SafeElementResourceAssetId(
														  Out.eKind,
														  Override.strSlotId,
														  Override.strCompilerAssetId,
														  &eCompilerKind) ||
													  eCompilerKind != Target.eExpectedKind)))
		{
			strOutError = "Effect authoring override resource path or declared kind is invalid: " + Override.strSlotId;
			return false;
		}

		if (Get_AuthoringResourceTargetAssetId(Out, Target) != Override.strAssetId)
		{
			strOutError =
				"Effect authoring override resource does not match its effective target: " + Override.strSlotId;
			return false;
		}

		if (Override.strAssetId == Override.strCompilerAssetId)
		{
			strOutError = "Effect authoring override resource is a no-op delta: " + Override.strSlotId;
			return false;
		}

		Out.AuthoringOverrides.ResourceBindings.push_back(std::move(Override));
	}

	for (const Client::DATA_JSON_VALUE& Row : pScalars->Get_Array())
	{
		Client::EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC Scalar;

		if (!Row.Is_Object() ||
			!Validate_ExactFields(
				Row,
				{"name", "value", "compilerValue"},
				"Effect authoring override scalar",
				strOutError) ||
			!Read_String(Row, "name", Scalar.strName, strOutError) ||
			!Read_Float(Row, "value", Scalar.fValue, strOutError) ||
			!Read_Float(Row, "compilerValue", Scalar.fCompilerValue, strOutError))
		{
			return false;
		}

		// 판단 3. Scalar.fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (Scalar.strName.empty() || !std::isfinite(Scalar.fValue) || !std::isfinite(Scalar.fCompilerValue) ||
			!Seen.insert("p:" + Scalar.strName).second)
		{
			strOutError = "Effect authoring override scalar is invalid.";
			return false;
		}

		AUTHORING_SCALAR_TARGET Target;
		AUTHORING_COLOR_TARGET WrongTypeTarget;
		const AUTHORING_OVERRIDE_TARGET_STATUS eTargetStatus =
			Resolve_AuthoringScalarTarget(Out, Scalar.strName, Target);
		const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
			Resolve_AuthoringColorTarget(Out, Scalar.strName, WrongTypeTarget);

		if (eTargetStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
			eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
			eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS)
		{
			strOutError =
				"Effect authoring override scalar target is missing, ambiguous, or declared as another type: " +
				Scalar.strName;
			return false;
		}

		if (!Is_AuthoringScalarTargetConsistent(Out, Target) ||
			Get_AuthoringScalarTargetValue(Out, Target) != Scalar.fValue)
		{
			strOutError = "Effect authoring override scalar does not match its effective target: " + Scalar.strName;
			return false;
		}

		if (Scalar.fValue == Scalar.fCompilerValue)
		{
			strOutError = "Effect authoring override scalar is a no-op delta: " + Scalar.strName;
			return false;
		}

		Out.AuthoringOverrides.Scalars.push_back(std::move(Scalar));
	}

	for (const Client::DATA_JSON_VALUE& Row : pColors->Get_Array())
	{
		Client::EFFECT_AUTHORING_COLOR_OVERRIDE_DESC Color;

		if (!Row.Is_Object() ||
			!Validate_ExactFields(
				Row,
				{"name", "value", "compilerValue"},
				"Effect authoring override color",
				strOutError) ||
			!Read_String(Row, "name", Color.strName, strOutError) ||
			!Read_Array(Row, "value", &Color.vValue.x, 4u, strOutError) ||
			!Read_Array(Row, "compilerValue", &Color.vCompilerValue.x, 4u, strOutError))
		{
			return false;
		}

		// 판단 4. Seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (Color.strName.empty() || !Is_Finite(Color.vValue) || !Is_Finite(Color.vCompilerValue) ||
			!Seen.insert("p:" + Color.strName).second)
		{
			strOutError = "Effect authoring override color is invalid.";
			return false;
		}

		AUTHORING_COLOR_TARGET Target;
		AUTHORING_SCALAR_TARGET WrongTypeTarget;
		const AUTHORING_OVERRIDE_TARGET_STATUS eTargetStatus = Resolve_AuthoringColorTarget(Out, Color.strName, Target);
		const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
			Resolve_AuthoringScalarTarget(Out, Color.strName, WrongTypeTarget);

		if (eTargetStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
			eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
			eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS)
		{
			strOutError =
				"Effect authoring override color target is missing, ambiguous, or declared as another type: " +
				Color.strName;
			return false;
		}

		if (!Is_AuthoringColorTargetConsistent(Out, Target) ||
			!Same_Float4(Get_AuthoringColorTargetValue(Out, Target), Color.vValue))
		{
			strOutError = "Effect authoring override color does not match its effective target: " + Color.strName;
			return false;
		}

		if (Same_Float4(Color.vValue, Color.vCompilerValue))
		{
			strOutError = "Effect authoring override color is a no-op delta: " + Color.strName;
			return false;
		}

		Out.AuthoringOverrides.Colors.push_back(std::move(Color));
	}

	return true;
}

// 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Parse_Elements
// Read_Bool에서 Value, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t Read_SourcePresentation(
	const Client::DATA_JSON_VALUE& Value, Client::EFFECT_SOURCE_PRESENTATION_DESC& Out, string& strOutError)
{
	// 판단 1. Find_Field도 Value를 사용하므로 먼저 Read_Bool의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_Bool(Value, "enabled", Out.bEnabled, strOutError))
	{
		return false;
	}

	if (!Out.bEnabled)
	{
		return true;
	}

	const Client::DATA_JSON_VALUE* pStatus = Find_Field(Value, "status", Client::DATA_JSON_TYPE::STRING, strOutError);
	const Client::DATA_JSON_VALUE* pParameters =
		Find_Field(Value, "parameters", Client::DATA_JSON_TYPE::ARRAY, strOutError);

	// 판단 1-1. 표현의 상태·버전과 원본 객체·큐·이벤트·발생 번호·시각을 읽는다.
	// 파라미터 배열의 자료형·길이가 유효한 경우에만 개별 입력을 조사한다.
	if (nullptr == pStatus || nullptr == pParameters || !Read_String(Value, "schema", Out.strSchema, strOutError) ||
		!Read_UInt(Value, "version", Out.iVersion, strOutError) ||
		!Read_String(Value, "profileId", Out.strProfileId, strOutError) ||
		!Parse_Token(
			pStatus->Get_String(),
			SOURCE_PRESENTATION_STATUS_TOKENS,
			std::size(SOURCE_PRESENTATION_STATUS_TOKENS),
			Out.eStatus) ||
		!Read_String(Value, "sourceObjectPath", Out.strSourceObjectPath, strOutError) ||
		!Read_String(Value, "sourceActionCueId", Out.strSourceActionCueId, strOutError) ||
		!Read_String(Value, "sourceEventId", Out.strSourceEventId, strOutError) ||
		!Read_UInt(Value, "sourceOccurrenceIndex", Out.iSourceOccurrenceIndex, strOutError) ||
		!Read_Float(Value, "sourceTimeSeconds", Out.fSourceTimeSeconds, strOutError) ||
		pParameters->Get_Array().size() > MAX_SOURCE_PRESENTATION_PARAMETERS)
	{
		return false;
	}

	Out.Parameters.reserve(pParameters->Get_Array().size());

	// 판단 2. Out.Parameters에 넣을 값은 pParameters->Get_Array()의 각 항목에서 가져온다.
	for (const Client::DATA_JSON_VALUE& ParameterValue : pParameters->Get_Array())
	{
		const Client::DATA_JSON_VALUE* pKind = ParameterValue.Is_Object() ? ParameterValue.Find("type") : nullptr;
		const Client::DATA_JSON_VALUE* pParameterStatus =
			ParameterValue.Is_Object() ? ParameterValue.Find("status") : nullptr;
		const Client::DATA_JSON_VALUE* pNumberValue =
			ParameterValue.Is_Object() ? ParameterValue.Find("numberValue") : nullptr;
		Client::EFFECT_SOURCE_PRESENTATION_PARAMETER_DESC Parameter;

		// 판단 2-1. 표현 파라미터의 종류·상태와 숫자·불리언·벡터·문자열 저장 칸을 읽는다.
		// 원본 속성 경로와 각 값이 해석되어야 숫자값을 결과에 기록한다.
		if (nullptr == pKind || !pKind->Is_String() || nullptr == pParameterStatus || !pParameterStatus->Is_String() ||
			nullptr == pNumberValue || !pNumberValue->Is_Number() || !std::isfinite(pNumberValue->Get_Number()) ||
			!Read_String(ParameterValue, "name", Parameter.strName, strOutError) ||
			!Parse_Token(
				pKind->Get_String(),
				SOURCE_PRESENTATION_PARAMETER_KIND_TOKENS,
				std::size(SOURCE_PRESENTATION_PARAMETER_KIND_TOKENS),
				Parameter.eKind) ||
			!Parse_Token(
				pParameterStatus->Get_String(),
				SOURCE_PRESENTATION_PARAMETER_STATUS_TOKENS,
				std::size(SOURCE_PRESENTATION_PARAMETER_STATUS_TOKENS),
				Parameter.eStatus) ||
			!Read_String(ParameterValue, "sourcePropertyPath", Parameter.strSourcePropertyPath, strOutError) ||
			!Read_Bool(ParameterValue, "boolValue", Parameter.bBoolValue, strOutError) ||
			!Read_Array(ParameterValue, "vectorValue", &Parameter.vVectorValue.x, 4u, strOutError) ||
			!Read_String(ParameterValue, "stringValue", Parameter.strStringValue, strOutError))
		{
			return false;
		}

		Parameter.fNumberValue = pNumberValue->Get_Number();
		Out.Parameters.push_back(std::move(Parameter));
	}

	return true;
}

// 호출 위치 · EffectDocumentCodecDetail::Write_SourcePresentation
// iIndex < std::size(SOURCE_PRESENTATION_STATUS_TOKENS) 조건을 만족하는 경우 SOURCE_PRESENTATION_STATUS_TOKENS[iIndex]를 반환한다. 그 밖에는 "unresolved"를 반환한다.
const char_t* SourcePresentationStatusToken(const Client::EFFECT_SOURCE_PRESENTATION_STATUS eStatus)
{
	const size_t iIndex = static_cast<size_t>(eStatus);

	return iIndex < std::size(SOURCE_PRESENTATION_STATUS_TOKENS) ? SOURCE_PRESENTATION_STATUS_TOKENS[iIndex]
																 : "unresolved";
}

// 호출 위치 · Loading_EffectDocumentParser.cpp의 CEffectDocumentParser::Write_Elements
// 출력 문서에 sourcePresentation, enabled, schema 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
void Write_SourcePresentation(ostringstream& Output, const Client::EFFECT_SOURCE_PRESENTATION_DESC& Source)
{
	Output << "      \"sourcePresentation\": { \"enabled\": " << (Source.bEnabled ? "true" : "false");

	if (!Source.bEnabled)
	{
		Output << " }";
		return;
	}

	Output << ", \"schema\": \"" << Client::CDataJson::Escape(Source.strSchema)
		   << "\", \"version\": " << Source.iVersion << ", \"profileId\": \""
		   << Client::CDataJson::Escape(Source.strProfileId) << "\", \"status\": \""
		   << SourcePresentationStatusToken(Source.eStatus) << "\", \"sourceObjectPath\": \""
		   << Client::CDataJson::Escape(Source.strSourceObjectPath) << "\", \"sourceActionCueId\": \""
		   << Client::CDataJson::Escape(Source.strSourceActionCueId) << "\", \"sourceEventId\": \""
		   << Client::CDataJson::Escape(Source.strSourceEventId)
		   << "\", \"sourceOccurrenceIndex\": " << Source.iSourceOccurrenceIndex
		   << ", \"sourceTimeSeconds\": " << Source.fSourceTimeSeconds << ", \"parameters\": [";

	for (size_t iParameter = 0u; iParameter < Source.Parameters.size(); ++iParameter)
	{
		const Client::EFFECT_SOURCE_PRESENTATION_PARAMETER_DESC& Parameter = Source.Parameters[iParameter];
		Output << (0u == iParameter ? "\n" : ",\n") << "        { \"name\": \""
			   << Client::CDataJson::Escape(Parameter.strName) << "\", \"type\": \""
			   << SOURCE_PRESENTATION_PARAMETER_KIND_TOKENS[static_cast<size_t>(Parameter.eKind)]
			   << "\", \"status\": \""
			   << SOURCE_PRESENTATION_PARAMETER_STATUS_TOKENS[static_cast<size_t>(Parameter.eStatus)]
			   << "\", \"sourcePropertyPath\": \"" << Client::CDataJson::Escape(Parameter.strSourcePropertyPath)
			   << "\", \"numberValue\": " << Parameter.fNumberValue
			   << ", \"boolValue\": " << (Parameter.bBoolValue ? "true" : "false") << ", \"vectorValue\": ";
		Write_Float4(Output, Parameter.vVectorValue);
		Output << ", \"stringValue\": \"" << Client::CDataJson::Escape(Parameter.strStringValue) << "\" }";
	}

	if (!Source.Parameters.empty())
	{
		Output << '\n';
	}

	Output << "      ] }";
}

NS_END

NS_BEGIN(Client)
// 같은 슬롯의 기존 리소스 오버라이드를 찾아 갱신한다. 처음 지정하는 슬롯이면 에셋 ID와 컴파일러 에셋 ID를 함께 추가한다.
void CEffectDocumentCodec::Record_AuthoringResourceOverride(
	EFFECT_ELEMENT_DESC& Element, const string& strSlotId, const string& strAssetId, const string& strCompilerAssetId)
{
	auto Existing = std::find_if(
		Element.AuthoringOverrides.ResourceBindings.begin(),
		Element.AuthoringOverrides.ResourceBindings.end(),
		[&strSlotId](const EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC& Row)
		{
			return Row.strSlotId == strSlotId;
		});

	// 판단 1. Existing가 Element.AuthoringOverrides.ResourceBindings의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (Existing != Element.AuthoringOverrides.ResourceBindings.end())
	{
		// Re-binding an already overridden slot must not move the reset
		// target: the compiler baseline stays whatever the compiler produced.
		if (Existing->strCompilerAssetId == strAssetId)
		{
			Element.AuthoringOverrides.ResourceBindings.erase(Existing);
		}
		else
		{
			Existing->strAssetId = strAssetId;
		}

		return;
	}

	if (strCompilerAssetId == strAssetId)
	{
		return;
	}

	Element.AuthoringOverrides.ResourceBindings.push_back({strSlotId, strAssetId, strCompilerAssetId});
}

// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
// Staged의 내용을 Element로 이동해 보관한다. Resolve_AuthoringResourceTarget에 Staged, strStableSlotId, Target를 인자로 전달한다.
bool_t CEffectDocumentCodec::Set_AuthoringResourceOverride(
	EFFECT_ELEMENT_DESC& Element, const string_view strSlotId, const string_view strAssetId, string& strOutError)
{
	strOutError.clear();
	EFFECT_ELEMENT_DESC Staged = Element;
	const string strStableSlotId(strSlotId);
	const string strArtistAssetId(strAssetId);
	AUTHORING_RESOURCE_TARGET Target;

	if (Resolve_AuthoringResourceTarget(Staged, strStableSlotId, Target) != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND)
	{
		strOutError = "Authoring resource override target is missing, invalid, or ambiguous: " + strStableSlotId;
		return false;
	}

	EFFECT_RESOURCE_FILE_KIND eArtistKind = EFFECT_RESOURCE_FILE_KIND::END;

	if (strArtistAssetId.empty() ||
		!Is_SafeElementResourceAssetId(Staged.eKind, strStableSlotId, strArtistAssetId, &eArtistKind) ||
		eArtistKind != Target.eExpectedKind)
	{
		strOutError = "Authoring resource override asset path or kind is invalid: " + strStableSlotId;
		return false;
	}

	auto Existing = std::find_if(
		Staged.AuthoringOverrides.ResourceBindings.begin(),
		Staged.AuthoringOverrides.ResourceBindings.end(),
		[&strStableSlotId](const EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC& Row)
		{
			return Row.strSlotId == strStableSlotId;
		});

	if (Existing != Staged.AuthoringOverrides.ResourceBindings.end() &&
		std::find_if(
			std::next(Existing),
			Staged.AuthoringOverrides.ResourceBindings.end(),
			[&strStableSlotId](const EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC& Row)
			{
				return Row.strSlotId == strStableSlotId;
			}) != Staged.AuthoringOverrides.ResourceBindings.end())
	{
		strOutError = "Authoring resource override target is duplicated: " + strStableSlotId;
		return false;
	}

	const string strEffectiveBefore = Get_AuthoringResourceTargetAssetId(Staged, Target);
	string strCompilerAssetId = strEffectiveBefore;

	// 판단 1. Existing가 Staged.AuthoringOverrides.ResourceBindings의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (Existing != Staged.AuthoringOverrides.ResourceBindings.end())
	{
		if (Existing->strAssetId != strEffectiveBefore || Existing->strAssetId == Existing->strCompilerAssetId)
		{
			strOutError =
				"Authoring resource override metadata is inconsistent with its effective target: " + strStableSlotId;
			return false;
		}

		strCompilerAssetId = Existing->strCompilerAssetId;
	}

	if (!strCompilerAssetId.empty())
	{
		EFFECT_RESOURCE_FILE_KIND eCompilerKind = EFFECT_RESOURCE_FILE_KIND::END;

		if (!Is_SafeElementResourceAssetId(Staged.eKind, strStableSlotId, strCompilerAssetId, &eCompilerKind) ||
			eCompilerKind != Target.eExpectedKind)
		{
			strOutError = "Authoring resource override compiler baseline path or kind is invalid: " + strStableSlotId;
			return false;
		}
	}

	Get_AuthoringResourceTargetAssetId(Staged, Target) = strArtistAssetId;

	if (strArtistAssetId == strCompilerAssetId)
	{
		if (Existing != Staged.AuthoringOverrides.ResourceBindings.end())
		{
			Staged.AuthoringOverrides.ResourceBindings.erase(Existing);
		}
	}
	else if (Existing != Staged.AuthoringOverrides.ResourceBindings.end())
	{
		Existing->strAssetId = strArtistAssetId;
	}
	else
	{
		Staged.AuthoringOverrides.ResourceBindings.push_back({strStableSlotId, strArtistAssetId, strCompilerAssetId});
	}

	Element = std::move(Staged);

	return true;
}

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_ClearSelectedSlot
// strOutError에 보관한 항목을 비운다.
bool_t CEffectDocumentCodec::Reset_AuthoringResourceOverride(
	EFFECT_ELEMENT_DESC& Element, const string_view strSlotId, string& strOutError)
{
	strOutError.clear();
	EFFECT_ELEMENT_DESC Staged = Element;
	const string strStableSlotId(strSlotId);
	AUTHORING_RESOURCE_TARGET Target;

	if (Resolve_AuthoringResourceTarget(Staged, strStableSlotId, Target) != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND)
	{
		strOutError = "Authoring resource reset target is missing, invalid, or ambiguous: " + strStableSlotId;
		return false;
	}

	auto Existing = std::find_if(
		Staged.AuthoringOverrides.ResourceBindings.begin(),
		Staged.AuthoringOverrides.ResourceBindings.end(),
		[&strStableSlotId](const EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC& Row)
		{
			return Row.strSlotId == strStableSlotId;
		});

	// 판단 1. Staged.AuthoringOverrides.ResourceBindings의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 true를 반환한다.
	if (Existing == Staged.AuthoringOverrides.ResourceBindings.end())
	{
		return true;
	}

	if (std::find_if(
			std::next(Existing),
			Staged.AuthoringOverrides.ResourceBindings.end(),
			[&strStableSlotId](const EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC& Row)
			{
				return Row.strSlotId == strStableSlotId;
			}) != Staged.AuthoringOverrides.ResourceBindings.end() ||
		Existing->strAssetId != Get_AuthoringResourceTargetAssetId(Staged, Target))
	{
		strOutError = "Authoring resource reset metadata is duplicated or inconsistent: " + strStableSlotId;
		return false;
	}

	if (!Existing->strCompilerAssetId.empty())
	{
		EFFECT_RESOURCE_FILE_KIND eCompilerKind = EFFECT_RESOURCE_FILE_KIND::END;

		if (!Is_SafeElementResourceAssetId(
				Staged.eKind,
				strStableSlotId,
				Existing->strCompilerAssetId,
				&eCompilerKind) ||
			eCompilerKind != Target.eExpectedKind)
		{
			strOutError = "Authoring resource reset compiler baseline path or kind is invalid: " + strStableSlotId;
			return false;
		}
	}

	Get_AuthoringResourceTargetAssetId(Staged, Target) = Existing->strCompilerAssetId;
	Staged.AuthoringOverrides.ResourceBindings.erase(Existing);
	Element = std::move(Staged);

	return true;
}

// 대표 호출 위치 · Effect_MaterialDomainAuthoring.cpp의 Try_SetEffectMaterialDomainValue
// fValue가 유한하지 않은 경우 false를 반환한다. Staged의 내용을 Element로 이동해 보관한다. 입력 fValue와 Staged, Target를 Set_AuthoringScalarTargetValue에 전달한다.
bool_t CEffectDocumentCodec::Set_AuthoringScalarOverride(
	EFFECT_ELEMENT_DESC& Element, const string_view strName, const f32_t fValue, string& strOutError)
{
	strOutError.clear();

	// 판단 1. fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fValue))
	{
		strOutError = "Authoring scalar override value must be finite.";
		return false;
	}

	EFFECT_ELEMENT_DESC Staged = Element;
	const string strParameterName(strName);
	AUTHORING_SCALAR_TARGET Target;
	AUTHORING_COLOR_TARGET WrongTypeTarget;
	const AUTHORING_OVERRIDE_TARGET_STATUS eStatus = Resolve_AuthoringScalarTarget(Staged, strParameterName, Target);
	const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
		Resolve_AuthoringColorTarget(Staged, strParameterName, WrongTypeTarget);

	if (eStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
		eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
		eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS)
	{
		strOutError =
			"Authoring scalar override target is missing, ambiguous, or declared as another type: " + strParameterName;
		return false;
	}

	if (std::any_of(
			Staged.AuthoringOverrides.Colors.begin(),
			Staged.AuthoringOverrides.Colors.end(),
			[&strParameterName](const EFFECT_AUTHORING_COLOR_OVERRIDE_DESC& Row)
			{
				return Row.strName == strParameterName;
			}))
	{
		strOutError = "Authoring scalar override collides with a color override: " + strParameterName;
		return false;
	}

	auto Existing = std::find_if(
		Staged.AuthoringOverrides.Scalars.begin(),
		Staged.AuthoringOverrides.Scalars.end(),
		[&strParameterName](const EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC& Row)
		{
			return Row.strName == strParameterName;
		});

	if (Existing != Staged.AuthoringOverrides.Scalars.end() &&
		std::find_if(
			std::next(Existing),
			Staged.AuthoringOverrides.Scalars.end(),
			[&strParameterName](const EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC& Row)
			{
				return Row.strName == strParameterName;
			}) != Staged.AuthoringOverrides.Scalars.end())
	{
		strOutError = "Authoring scalar override target is duplicated: " + strParameterName;
		return false;
	}

	if (!Is_AuthoringScalarTargetConsistent(Staged, Target))
	{
		strOutError = "Authoring scalar override compiler/effective mirrors disagree: " + strParameterName;
		return false;
	}

	const f32_t fEffectiveBefore = Get_AuthoringScalarTargetValue(Staged, Target);
	f32_t fCompilerValue = fEffectiveBefore;

	// 판단 2. Existing가 Staged.AuthoringOverrides.Scalars의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (Existing != Staged.AuthoringOverrides.Scalars.end())
	{
		// 판단 2-1. Existing->fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(Existing->fValue) || !std::isfinite(Existing->fCompilerValue) ||
			Existing->fValue != fEffectiveBefore || Existing->fValue == Existing->fCompilerValue)
		{
			strOutError =
				"Authoring scalar override metadata is inconsistent with its effective target: " + strParameterName;
			return false;
		}

		fCompilerValue = Existing->fCompilerValue;
	}

	Set_AuthoringScalarTargetValue(Staged, Target, fValue);

	if (fValue == fCompilerValue)
	{
		if (Existing != Staged.AuthoringOverrides.Scalars.end())
		{
			Staged.AuthoringOverrides.Scalars.erase(Existing);
		}
	}
	else if (Existing != Staged.AuthoringOverrides.Scalars.end())
	{
		Existing->fValue = fValue;
	}
	else
	{
		Staged.AuthoringOverrides.Scalars.push_back({strParameterName, fValue, fCompilerValue});
	}

	Element = std::move(Staged);

	return true;
}

// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Reset_AllAuthoringOverrides
// strOutError에 보관한 항목을 비운다.
bool_t CEffectDocumentCodec::Reset_AuthoringScalarOverride(
	EFFECT_ELEMENT_DESC& Element, const string_view strName, string& strOutError)
{
	strOutError.clear();
	EFFECT_ELEMENT_DESC Staged = Element;
	const string strParameterName(strName);
	AUTHORING_SCALAR_TARGET Target;
	AUTHORING_COLOR_TARGET WrongTypeTarget;
	const AUTHORING_OVERRIDE_TARGET_STATUS eStatus = Resolve_AuthoringScalarTarget(Staged, strParameterName, Target);
	const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
		Resolve_AuthoringColorTarget(Staged, strParameterName, WrongTypeTarget);

	if (eStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
		eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
		eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS)
	{
		strOutError =
			"Authoring scalar reset target is missing, ambiguous, or declared as another type: " + strParameterName;
		return false;
	}

	if (!Is_AuthoringScalarTargetConsistent(Staged, Target))
	{
		strOutError = "Authoring scalar reset compiler/effective mirrors disagree: " + strParameterName;
		return false;
	}

	auto Existing = std::find_if(
		Staged.AuthoringOverrides.Scalars.begin(),
		Staged.AuthoringOverrides.Scalars.end(),
		[&strParameterName](const EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC& Row)
		{
			return Row.strName == strParameterName;
		});

	// 판단 1. Staged.AuthoringOverrides.Scalars의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 true를 반환한다.
	if (Existing == Staged.AuthoringOverrides.Scalars.end())
	{
		return true;
	}

	// 판단 2. Existing->fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 판단 2-1. 되돌릴 스칼라는 같은 이름이 한 번만 나오고 현재 값·컴파일러 기본값이 해당 대상과 맞아야 한다.
	// 기록이 겹치거나 어긋나면 다른 조정값을 초기화하지 않는다.
	if (std::find_if(
			std::next(Existing),
			Staged.AuthoringOverrides.Scalars.end(),
			[&strParameterName](const EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC& Row)
			{
				return Row.strName == strParameterName;
			}) != Staged.AuthoringOverrides.Scalars.end() ||
		!std::isfinite(Existing->fValue) || !std::isfinite(Existing->fCompilerValue) ||
		Existing->fValue != Get_AuthoringScalarTargetValue(Staged, Target))
	{
		strOutError = "Authoring scalar reset metadata is duplicated or inconsistent: " + strParameterName;
		return false;
	}

	Set_AuthoringScalarTargetValue(Staged, Target, Existing->fCompilerValue);
	Staged.AuthoringOverrides.Scalars.erase(Existing);
	Element = std::move(Staged);

	return true;
}

// 대표 호출 위치 · Effect_MaterialDomainAuthoring.cpp의 Try_SetEffectMaterialDomainValue
// Is_Finite(vValue) 검사를 통과하지 못한 경우 false를 반환한다. Staged의 내용을 Element로 이동해 보관한다. 입력 vValue와 Staged, Target를 Set_AuthoringColorTargetValue에 전달한다.
bool_t CEffectDocumentCodec::Set_AuthoringColorOverride(
	EFFECT_ELEMENT_DESC& Element, const string_view strName, const float4_t& vValue, string& strOutError)
{
	strOutError.clear();

	if (!Is_Finite(vValue))
	{
		strOutError = "Authoring color override value must be finite.";
		return false;
	}

	EFFECT_ELEMENT_DESC Staged = Element;
	const string strParameterName(strName);
	AUTHORING_COLOR_TARGET Target;
	AUTHORING_SCALAR_TARGET WrongTypeTarget;
	const AUTHORING_OVERRIDE_TARGET_STATUS eStatus = Resolve_AuthoringColorTarget(Staged, strParameterName, Target);
	const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
		Resolve_AuthoringScalarTarget(Staged, strParameterName, WrongTypeTarget);

	if (eStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
		eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
		eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS)
	{
		strOutError =
			"Authoring color override target is missing, ambiguous, or declared as another type: " + strParameterName;
		return false;
	}

	if (std::any_of(
			Staged.AuthoringOverrides.Scalars.begin(),
			Staged.AuthoringOverrides.Scalars.end(),
			[&strParameterName](const EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC& Row)
			{
				return Row.strName == strParameterName;
			}))
	{
		strOutError = "Authoring color override collides with a scalar override: " + strParameterName;
		return false;
	}

	auto Existing = std::find_if(
		Staged.AuthoringOverrides.Colors.begin(),
		Staged.AuthoringOverrides.Colors.end(),
		[&strParameterName](const EFFECT_AUTHORING_COLOR_OVERRIDE_DESC& Row)
		{
			return Row.strName == strParameterName;
		});

	if (Existing != Staged.AuthoringOverrides.Colors.end() &&
		std::find_if(
			std::next(Existing),
			Staged.AuthoringOverrides.Colors.end(),
			[&strParameterName](const EFFECT_AUTHORING_COLOR_OVERRIDE_DESC& Row)
			{
				return Row.strName == strParameterName;
			}) != Staged.AuthoringOverrides.Colors.end())
	{
		strOutError = "Authoring color override target is duplicated: " + strParameterName;
		return false;
	}

	if (!Is_AuthoringColorTargetConsistent(Staged, Target))
	{
		strOutError = "Authoring color override compiler/effective mirrors disagree: " + strParameterName;
		return false;
	}

	const float4_t vEffectiveBefore = Get_AuthoringColorTargetValue(Staged, Target);
	float4_t vCompilerValue = vEffectiveBefore;

	// 판단 1. Existing가 Staged.AuthoringOverrides.Colors의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (Existing != Staged.AuthoringOverrides.Colors.end())
	{
		if (!Is_Finite(Existing->vValue) || !Is_Finite(Existing->vCompilerValue) ||
			!Same_Float4(Existing->vValue, vEffectiveBefore) || Same_Float4(Existing->vValue, Existing->vCompilerValue))
		{
			strOutError =
				"Authoring color override metadata is inconsistent with its effective target: " + strParameterName;
			return false;
		}

		vCompilerValue = Existing->vCompilerValue;
	}

	Set_AuthoringColorTargetValue(Staged, Target, vValue);

	if (Same_Float4(vValue, vCompilerValue))
	{
		if (Existing != Staged.AuthoringOverrides.Colors.end())
		{
			Staged.AuthoringOverrides.Colors.erase(Existing);
		}
	}
	else if (Existing != Staged.AuthoringOverrides.Colors.end())
	{
		Existing->vValue = vValue;
	}
	else
	{
		Staged.AuthoringOverrides.Colors.push_back({strParameterName, vValue, vCompilerValue});
	}

	Element = std::move(Staged);

	return true;
}

// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Reset_AllAuthoringOverrides
// strOutError에 보관한 항목을 비운다.
bool_t CEffectDocumentCodec::Reset_AuthoringColorOverride(
	EFFECT_ELEMENT_DESC& Element, const string_view strName, string& strOutError)
{
	strOutError.clear();
	EFFECT_ELEMENT_DESC Staged = Element;
	const string strParameterName(strName);
	AUTHORING_COLOR_TARGET Target;
	AUTHORING_SCALAR_TARGET WrongTypeTarget;
	const AUTHORING_OVERRIDE_TARGET_STATUS eStatus = Resolve_AuthoringColorTarget(Staged, strParameterName, Target);
	const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
		Resolve_AuthoringScalarTarget(Staged, strParameterName, WrongTypeTarget);

	if (eStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
		eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
		eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS)
	{
		strOutError =
			"Authoring color reset target is missing, ambiguous, or declared as another type: " + strParameterName;
		return false;
	}

	if (!Is_AuthoringColorTargetConsistent(Staged, Target))
	{
		strOutError = "Authoring color reset compiler/effective mirrors disagree: " + strParameterName;
		return false;
	}

	auto Existing = std::find_if(
		Staged.AuthoringOverrides.Colors.begin(),
		Staged.AuthoringOverrides.Colors.end(),
		[&strParameterName](const EFFECT_AUTHORING_COLOR_OVERRIDE_DESC& Row)
		{
			return Row.strName == strParameterName;
		});

	// 판단 1. Staged.AuthoringOverrides.Colors의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 true를 반환한다.
	if (Existing == Staged.AuthoringOverrides.Colors.end())
	{
		return true;
	}

	// 판단 1-1. 되돌릴 색은 파라미터 이름과 현재/컴파일러의 네 성분을 함께 비교한다.
	// 중복된 항목이나 원래 대상과 다른 색은 리셋하지 않는다.
	if (std::find_if(
			std::next(Existing),
			Staged.AuthoringOverrides.Colors.end(),
			[&strParameterName](const EFFECT_AUTHORING_COLOR_OVERRIDE_DESC& Row)
			{
				return Row.strName == strParameterName;
			}) != Staged.AuthoringOverrides.Colors.end() ||
		!Is_Finite(Existing->vValue) || !Is_Finite(Existing->vCompilerValue) ||
		!Same_Float4(Existing->vValue, Get_AuthoringColorTargetValue(Staged, Target)))
	{
		strOutError = "Authoring color reset metadata is duplicated or inconsistent: " + strParameterName;
		return false;
	}

	Set_AuthoringColorTargetValue(Staged, Target, Existing->vCompilerValue);
	Staged.AuthoringOverrides.Colors.erase(Existing);
	Element = std::move(Staged);

	return true;
}

// 재반입할 요소를 임시 문서에 준비하고 유지할 수 없는 오버라이드를 별도 보고서에 기록한다. 성공 시 요청한 출력에 전달한다.
bool_t CEffectDocumentCodec::Build_GenericAuthoredElementReimportStage(
	const EFFECT_DOCUMENT_DESC& CompilerDocument,
	const EFFECT_DOCUMENT_DESC& ExistingDocument,
	const EFFECT_GENERIC_AUTHORED_ELEMENT_REIMPORT_REQUEST& Request,
	EFFECT_DOCUMENT_DESC& InOutDocument,
	string& strOutError,
	EFFECT_GENERIC_AUTHORED_REIMPORT_REPORT* pOutReport)
{
	strOutError.clear();
	EFFECT_GENERIC_AUTHORED_REIMPORT_REPORT StagedReport;

	if (Request.strElementId.empty() || CompilerDocument.strEffectAssetId.empty() ||
		CompilerDocument.strEffectAssetId != ExistingDocument.strEffectAssetId ||
		CompilerDocument.iFormatVersion != EFFECT_AUTHORING_FORMAT_VERSION ||
		CompilerDocument.iLoadedFormatVersion != EFFECT_AUTHORING_FORMAT_VERSION || CompilerDocument.bSourceContract ||
		ExistingDocument.iFormatVersion != EFFECT_AUTHORING_FORMAT_VERSION ||
		ExistingDocument.iLoadedFormatVersion != EFFECT_AUTHORING_FORMAT_VERSION || ExistingDocument.bSourceContract)
	{
		strOutError = "Generic authored reimport requires matching ordinary v13 Effect identities.";
		return false;
	}

	const string CompilerCanonicalBefore = Serialize(CompilerDocument);
	const string ExistingCanonicalBefore = Serialize(ExistingDocument);
	EFFECT_DOCUMENT_DESC CanonicalCompiler;
	EFFECT_DOCUMENT_DESC CanonicalExisting;

	// 판단 1. FindUniqueElement도 CanonicalCompiler를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Parse(CompilerCanonicalBefore, CanonicalCompiler, strOutError) || !Validate(CanonicalCompiler, strOutError) ||
		Serialize(CanonicalCompiler) != CompilerCanonicalBefore ||
		!Parse(ExistingCanonicalBefore, CanonicalExisting, strOutError) || !Validate(CanonicalExisting, strOutError) ||
		Serialize(CanonicalExisting) != ExistingCanonicalBefore)
	{
		if (strOutError.empty())
		{
			strOutError = "Generic authored reimport inputs did not survive canonical validation.";
		}

		return false;
	}

	const auto FindUniqueElement = [&Request](EFFECT_DOCUMENT_DESC& Document, EFFECT_ELEMENT_DESC*& pOutElement)
	{
		pOutElement = nullptr;

		for (EFFECT_ELEMENT_DESC& Element : Document.Elements)
		{
			// 판단 2. 이번 순회의 ID 기준은 Request이다. Element.strElementId 값이 다르면 이 항목을 건너뛴다.
			if (Element.strElementId != Request.strElementId)
			{
				continue;
			}

			if (nullptr != pOutElement)
			{
				return false;
			}

			pOutElement = &Element;
		}

		return nullptr != pOutElement;
	};
	EFFECT_ELEMENT_DESC* pCompilerElement = nullptr;
	EFFECT_ELEMENT_DESC* pExistingElement = nullptr;

	if (!FindUniqueElement(CanonicalCompiler, pCompilerElement) ||
		!FindUniqueElement(CanonicalExisting, pExistingElement))
	{
		strOutError = "Generic authored reimport requires exactly one compiler and target Element join.";
		return false;
	}

	// 판단 2-1. 재가져오기 입력은 기존과 같은 일반 입자/데칼 요소여야 한다.
	// 원본 렌더러·부착·상속·보정 자료가 남은 컴파일 결과는 한 번 더 낮춰 적용하지 않는다.
	if (pCompilerElement->eKind != pExistingElement->eKind ||
		(pCompilerElement->eKind != EFFECT_ELEMENT_KIND::PARTICLE &&
		 pCompilerElement->eKind != EFFECT_ELEMENT_KIND::DECAL) ||
		!pCompilerElement->AuthoringOverrides.Is_Empty() || !pCompilerElement->SourceRecipe.bEnabled ||
		pCompilerElement->Renderer.eType != EFFECT_RENDERER_TYPE::END ||
		pCompilerElement->Renderer.eSourceSpace != EFFECT_SOURCE_SPACE::END ||
		!pCompilerElement->strSourceNode.empty() || pCompilerElement->ActionCueAttachment.bEnabled ||
		pCompilerElement->TransformInheritance.bEnabled || pCompilerElement->SourcePresentation.bEnabled)
	{
		strOutError = "Generic authored reimport compiler Element is not an ordinary Particle/Decal carrier.";
		return false;
	}

	const auto FindUniqueBinding = [](const EFFECT_ELEMENT_DESC& Element,
									  const string_view strSlotId,
									  const EFFECT_RESOURCE_FILE_KIND eExpectedKind,
									  const EFFECT_RESOURCE_BINDING_DESC*& pOutBinding)
	{
		pOutBinding = nullptr;

		for (const EFFECT_RESOURCE_BINDING_DESC& Binding : Element.ResourceBindings)
		{
			if (Binding.strSlotId != strSlotId)
			{
				continue;
			}

			if (nullptr != pOutBinding)
			{
				return false;
			}

			EFFECT_RESOURCE_FILE_KIND eActualKind = EFFECT_RESOURCE_FILE_KIND::END;

			if (!CEffectDocumentCodec::Is_SafeElementResourceAssetId(
					Element.eKind,
					strSlotId,
					Binding.strAssetId,
					&eActualKind) ||
				eActualKind != eExpectedKind)
			{
				return false;
			}

			pOutBinding = &Binding;
		}

		return nullptr != pOutBinding;
	};

	const EFFECT_RESOURCE_BINDING_DESC* pCompilerMesh = nullptr;
	const EFFECT_RESOURCE_BINDING_DESC* pCompilerBase = nullptr;

	if (pCompilerElement->eKind == EFFECT_ELEMENT_KIND::PARTICLE)
	{
		const bool_t bMesh = pCompilerElement->SourceRecipe.strRendererShape == "mesh";
		const bool_t bSprite = pCompilerElement->SourceRecipe.strRendererShape == "sprite";

		if ((!bMesh && !bSprite) ||
			(bMesh && !FindUniqueBinding(
						  *pCompilerElement,
						  EFFECT_MESH_SHAPE_SLOT_ID,
						  EFFECT_RESOURCE_FILE_KIND::MODEL,
						  pCompilerMesh)) ||
			(bSprite && !FindUniqueBinding(
							*pCompilerElement,
							EFFECT_STANDARD_MATERIAL_INPUTS.front().strSlotId,
							EFFECT_RESOURCE_FILE_KIND::TEXTURE,
							pCompilerBase)))
		{
			strOutError =
				bMesh
					? "Generic authored reimport Mesh Particle has a missing, ambiguous, or unsafe WModel binding."
					: "Generic authored reimport Sprite Particle has a missing, ambiguous, or unsafe Base DDS binding.";
			return false;
		}
	}
	else if (pCompilerElement->SourceRecipe.strRendererShape != "decal")
	{
		strOutError = "Generic authored reimport Decal source recipe shape is invalid.";
		return false;
	}
	else
	{
		/* Validate() above already rejects duplicate, unsafe, or wrong-kind
		   resource slots.  Base is optional for a hidden Decal draft: source
		   DDS may seed it when available, while a source-missing row remains
		   editable until the artist assigns diffuse in the Effect Tool. */
		const auto FindOptionalBase = [](const EFFECT_ELEMENT_DESC& Element) -> const EFFECT_RESOURCE_BINDING_DESC*
		{
			const auto Iterator = std::find_if(
				Element.ResourceBindings.begin(),
				Element.ResourceBindings.end(),
				[](const EFFECT_RESOURCE_BINDING_DESC& Binding)
				{
					return Binding.strSlotId == EFFECT_STANDARD_MATERIAL_INPUTS.front().strSlotId;
				});

			return Iterator == Element.ResourceBindings.end() ? nullptr : &*Iterator;
		};

		pCompilerBase = FindOptionalBase(*pCompilerElement);

		if (nullptr == pCompilerBase && pExistingElement->bVisible)
		{
			strOutError =
				"Generic authored reimport refuses a visible Decal when the compiler no longer produces its Base DDS binding.";
			return false;
		}
	}

	EFFECT_ELEMENT_DESC Reimported = *pCompilerElement;
	Reimported.strElementId = pExistingElement->strElementId;
	Reimported.strDisplayName = pExistingElement->strDisplayName;
	Reimported.strGroupId = pExistingElement->strGroupId;
	Reimported.bVisible = pExistingElement->bVisible;
	Reimported.eCompositionLayer = pExistingElement->eCompositionLayer;
	Reimported.ActionCueAttachment = pExistingElement->ActionCueAttachment;
	Reimported.TransformInheritance = pExistingElement->TransformInheritance;
	Reimported.Detail = pExistingElement->Detail;
	Reimported.AuthoringOverrides = pExistingElement->AuthoringOverrides;

	if (Reimported.eKind == EFFECT_ELEMENT_KIND::PARTICLE)
	{
		Reimported.SourceRecipe = {};

		if (!Apply_PortableAuthoredParticleRuntimeCarrier(*pCompilerElement, Reimported, strOutError))
		{
			return false;
		}
	}

	/* Re-apply artist overrides last, on top of the refreshed compiler stage.
	   Only a target that genuinely vanished is dropped. Invalid identifiers,
	   ambiguous declarations, wrong types and unsafe values fail the complete
	   transaction without changing either input or the prior output. */
	{
		vector<EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC> SurvivingResources;

		for (EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC& Override : Reimported.AuthoringOverrides.ResourceBindings)
		{
			AUTHORING_RESOURCE_TARGET Target;
			const AUTHORING_OVERRIDE_TARGET_STATUS eStatus =
				Resolve_AuthoringResourceTarget(Reimported, Override.strSlotId, Target);

			if (eStatus == AUTHORING_OVERRIDE_TARGET_STATUS::MISSING)
			{
				StagedReport.DroppedOverrides.push_back(
					{EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_KIND::RESOURCE,
					 EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_REASON::RESOURCE_SLOT_VANISHED,
					 Override.strSlotId});
				continue;
			}

			if (eStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND)
			{
				strOutError =
					"Generic authored reimport resource override target is invalid or ambiguous: " + Override.strSlotId;
				return false;
			}

			EFFECT_RESOURCE_FILE_KIND eArtistKind = EFFECT_RESOURCE_FILE_KIND::END;

			if (Override.strAssetId.empty() ||
				!Is_SafeElementResourceAssetId(
					Reimported.eKind,
					Override.strSlotId,
					Override.strAssetId,
					&eArtistKind) ||
				eArtistKind != Target.eExpectedKind)
			{
				strOutError =
					"Generic authored reimport resource override path or kind is invalid: " + Override.strSlotId;
				return false;
			}

			const string strCompilerAssetId = Get_AuthoringResourceTargetAssetId(Reimported, Target);

			if (!strCompilerAssetId.empty())
			{
				EFFECT_RESOURCE_FILE_KIND eCompilerKind = EFFECT_RESOURCE_FILE_KIND::END;

				if (!Is_SafeElementResourceAssetId(
						Reimported.eKind,
						Override.strSlotId,
						strCompilerAssetId,
						&eCompilerKind) ||
					eCompilerKind != Target.eExpectedKind)
				{
					strOutError = "Generic authored reimport compiler resource baseline path or kind is invalid: " +
								  Override.strSlotId;
					return false;
				}
			}

			if (Override.strAssetId == strCompilerAssetId)
			{
				continue;
			}

			Override.strCompilerAssetId = strCompilerAssetId;
			Get_AuthoringResourceTargetAssetId(Reimported, Target) = Override.strAssetId;
			SurvivingResources.push_back(Override);
		}

		Reimported.AuthoringOverrides.ResourceBindings = std::move(SurvivingResources);

		vector<EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC> SurvivingScalars;

		// 판단 3. StagedReport.DroppedOverrides에 넣을 값은 Reimported.AuthoringOverrides.Scalars의 각 항목에서 가져온다.
		for (EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC& Override : Reimported.AuthoringOverrides.Scalars)
		{
			AUTHORING_SCALAR_TARGET Target;
			const AUTHORING_OVERRIDE_TARGET_STATUS eStatus =
				Resolve_AuthoringScalarTarget(Reimported, Override.strName, Target);

			if (eStatus == AUTHORING_OVERRIDE_TARGET_STATUS::MISSING)
			{
				AUTHORING_COLOR_TARGET WrongTypeTarget;
				const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
					Resolve_AuthoringColorTarget(Reimported, Override.strName, WrongTypeTarget);

				if (eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::MISSING)
				{
					StagedReport.DroppedOverrides.push_back(
						{EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_KIND::SCALAR,
						 EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_REASON::SCALAR_PARAMETER_VANISHED,
						 Override.strName});
					continue;
				}

				strOutError =
					"Generic authored reimport scalar override target changed declared type: " + Override.strName;
				return false;
			}

			AUTHORING_COLOR_TARGET WrongTypeTarget;
			const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
				Resolve_AuthoringColorTarget(Reimported, Override.strName, WrongTypeTarget);

			// 판단 3-1. Override.fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (eStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
				eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
				eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS || !std::isfinite(Override.fValue))
			{
				strOutError =
					"Generic authored reimport scalar override target or value is invalid: " + Override.strName;
				return false;
			}

			if (!Is_AuthoringScalarTargetConsistent(Reimported, Target))
			{
				strOutError =
					"Generic authored reimport scalar compiler baselines disagree across effective mirrors: " +
					Override.strName;
				return false;
			}

			const f32_t fCompilerValue = Get_AuthoringScalarTargetValue(Reimported, Target);

			if (!std::isfinite(fCompilerValue))
			{
				strOutError = "Generic authored reimport scalar compiler baseline is not finite: " + Override.strName;
				return false;
			}

			if (Override.fValue == fCompilerValue)
			{
				continue;
			}

			Override.fCompilerValue = fCompilerValue;
			Set_AuthoringScalarTargetValue(Reimported, Target, Override.fValue);
			SurvivingScalars.push_back(Override);
		}

		Reimported.AuthoringOverrides.Scalars = std::move(SurvivingScalars);

		vector<EFFECT_AUTHORING_COLOR_OVERRIDE_DESC> SurvivingColors;

		for (EFFECT_AUTHORING_COLOR_OVERRIDE_DESC& Override : Reimported.AuthoringOverrides.Colors)
		{
			AUTHORING_COLOR_TARGET Target;
			const AUTHORING_OVERRIDE_TARGET_STATUS eStatus =
				Resolve_AuthoringColorTarget(Reimported, Override.strName, Target);

			if (eStatus == AUTHORING_OVERRIDE_TARGET_STATUS::MISSING)
			{
				AUTHORING_SCALAR_TARGET WrongTypeTarget;
				const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
					Resolve_AuthoringScalarTarget(Reimported, Override.strName, WrongTypeTarget);

				if (eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::MISSING)
				{
					StagedReport.DroppedOverrides.push_back(
						{EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_KIND::COLOR,
						 EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_REASON::COLOR_PARAMETER_VANISHED,
						 Override.strName});
					continue;
				}

				strOutError =
					"Generic authored reimport color override target changed declared type: " + Override.strName;
				return false;
			}

			AUTHORING_SCALAR_TARGET WrongTypeTarget;
			const AUTHORING_OVERRIDE_TARGET_STATUS eWrongTypeStatus =
				Resolve_AuthoringScalarTarget(Reimported, Override.strName, WrongTypeTarget);

			if (eStatus != AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
				eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::FOUND ||
				eWrongTypeStatus == AUTHORING_OVERRIDE_TARGET_STATUS::AMBIGUOUS || !Is_Finite(Override.vValue))
			{
				strOutError =
					"Generic authored reimport color override target or value is invalid: " + Override.strName;
				return false;
			}

			if (!Is_AuthoringColorTargetConsistent(Reimported, Target))
			{
				strOutError = "Generic authored reimport color compiler baselines disagree across effective mirrors: " +
							  Override.strName;
				return false;
			}

			const float4_t vCompilerValue = Get_AuthoringColorTargetValue(Reimported, Target);

			if (!Is_Finite(vCompilerValue))
			{
				strOutError = "Generic authored reimport color compiler baseline is not finite: " + Override.strName;
				return false;
			}

			if (Same_Float4(Override.vValue, vCompilerValue))
			{
				continue;
			}

			Override.vCompilerValue = vCompilerValue;
			Set_AuthoringColorTargetValue(Reimported, Target, Override.vValue);
			SurvivingColors.push_back(Override);
		}

		Reimported.AuthoringOverrides.Colors = std::move(SurvivingColors);
	}

	EFFECT_DOCUMENT_DESC Candidate = CanonicalExisting;
	EFFECT_ELEMENT_DESC* pCandidateElement = nullptr;

	if (!FindUniqueElement(Candidate, pCandidateElement))
	{
		strOutError = "Generic authored reimport lost its target during staging.";
		return false;
	}

	*pCandidateElement = std::move(Reimported);

	if (!Validate(Candidate, strOutError))
	{
		return false;
	}

	const string CandidateCanonical = Serialize(Candidate);
	EFFECT_DOCUMENT_DESC Staged;

	if (!Parse(CandidateCanonical, Staged, strOutError) || !Validate(Staged, strOutError) ||
		Serialize(Staged) != CandidateCanonical || Serialize(CompilerDocument) != CompilerCanonicalBefore ||
		Serialize(ExistingDocument) != ExistingCanonicalBefore)
	{
		if (strOutError.empty())
		{
			strOutError = "Generic authored reimport did not survive canonical validation without mutating its inputs.";
		}

		return false;
	}

	const auto SameFloat3 = [](const float3_t& Left, const float3_t& Right)
	{
		return Left.x == Right.x && Left.y == Right.y && Left.z == Right.z;
	};
	const auto SameTransform = [&SameFloat3](const EFFECT_TRANSFORM_DESC& Left, const EFFECT_TRANSFORM_DESC& Right)
	{
		return SameFloat3(Left.vPosition, Right.vPosition) &&
			   SameFloat3(Left.vRotationDegrees, Right.vRotationDegrees) &&
			   SameFloat3(Left.vRevolutionDegreesPerSecond, Right.vRevolutionDegreesPerSecond) &&
			   SameFloat3(Left.vScale, Right.vScale) && SameFloat3(Left.vVelocityPerSecond, Right.vVelocityPerSecond);
	};
	const auto SameAttachment =
		[&SameTransform](const EFFECT_ACTION_CUE_ATTACHMENT_DESC& Left, const EFFECT_ACTION_CUE_ATTACHMENT_DESC& Right)
	{
		return Left.bEnabled == Right.bEnabled && Left.bFollow == Right.bFollow &&
			   Left.eOrientation == Right.eOrientation && Left.strSourceAnchorSlotId == Right.strSourceAnchorSlotId &&
			   Left.strRuntimeAnchorSlotId == Right.strRuntimeAnchorSlotId &&
			   Left.strRuntimeBoneName == Right.strRuntimeBoneName && Left.strModelCueId == Right.strModelCueId &&
			   Left.fSnapshotRootSourceBasisYawDegrees == Right.fSnapshotRootSourceBasisYawDegrees &&
			   SameTransform(Left.SocketLocalTransform, Right.SocketLocalTransform);
	};
	EFFECT_ELEMENT_DESC* pStagedElement = nullptr;

	// 판단 3-2. 임시 결과에서 대상 요소를 고유하게 찾고 표시 이름·그룹·가시성·부착·상속 부모를 기존 요소와 대조한다.
	// 재가져오기가 사용자 배치까지 바꿨으면 병합을 거절한다.
	if (!FindUniqueElement(Staged, pStagedElement) ||
		pStagedElement->strDisplayName != pExistingElement->strDisplayName ||
		pStagedElement->strGroupId != pExistingElement->strGroupId ||
		pStagedElement->bVisible != pExistingElement->bVisible ||
		!SameAttachment(pStagedElement->ActionCueAttachment, pExistingElement->ActionCueAttachment) ||
		pStagedElement->TransformInheritance.bEnabled != pExistingElement->TransformInheritance.bEnabled ||
		pStagedElement->TransformInheritance.strMasterElementId !=
			pExistingElement->TransformInheritance.strMasterElementId)
	{
		strOutError =
			"Generic authored reimport changed target identity, display metadata, visibility, attachment, or transform inheritance.";
		return false;
	}

	InOutDocument = std::move(Staged);

	if (nullptr != pOutReport)
	{
		*pOutReport = std::move(StagedReport);
	}

	strOutError.clear();

	return true;
}
NS_END
