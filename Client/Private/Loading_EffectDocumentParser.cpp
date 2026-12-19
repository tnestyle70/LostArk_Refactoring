#include "Loading_EffectDocumentCodec_Internal.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "Effect_MaterialTemplate.h"
#include "RuntimeAssetRoot.h"
#include "SourceCharacterMaterialParameters.h"
#include <cctype>
#include <climits>

using namespace Client::EffectDocumentCodecDetail;
#include "Loading_EffectDocumentParser.h"

NS_BEGIN(Client::EffectDocumentCodecDetail)
// Parse_Value가 v8 이후 문서에서 호출한다. 네 값은 재생기가 함께 쓰는 시스템 전체 설정이다.
// 직접 호출 위치 · CEffectDocumentParser::Parse_Value(Loading_EffectDocumentParser.cpp).
bool_t Read_ParticleSystem(
	const Client::DATA_JSON_VALUE& Root,
	const bool_t bSourceContract,
	Client::EFFECT_PARTICLE_SYSTEM_DESC& StagedSystem,
	string& strOutError)
{
	const Client::DATA_JSON_VALUE* pSystem = Root.Find("particleSystem");

	if (pSystem && pSystem->Is_Object())
	{
		// 판단 1. 호출자의 후보 문서에만 읽으며, 형식이나 수치가 잘못되면 호출자가 후보 전체를 폐기한다.
		if (bSourceContract &&
			!Validate_ExactFields(
				*pSystem,
				{"uniformScaleMultiplier", "yawOffsetDegrees", "directionYawDegrees", "initialSpeedMultiplier"},
				"Effect source-contract particleSystem",
				strOutError))
		{
			return false;
		}

		if (Read_Float(*pSystem, "uniformScaleMultiplier", StagedSystem.fUniformScaleMultiplier, strOutError) &&
			Read_Float(*pSystem, "yawOffsetDegrees", StagedSystem.fYawOffsetDegrees, strOutError) &&
			Read_Float(*pSystem, "directionYawDegrees", StagedSystem.fDirectionYawDegrees, strOutError) &&
			Read_Float(*pSystem, "initialSpeedMultiplier", StagedSystem.fInitialSpeedMultiplier, strOutError))
		{
			return true;
		}
	}

	if (strOutError.empty())
	{
		strOutError = "Effect particleSystem fields are invalid.";
	}

	return false;
}

// 호출 위치 · CEffectDocumentParser::Parse_Elements
// ElementValue에서 "detail" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
bool_t Restore_RetainedAnimationTrailTiling(
	const Client::DATA_JSON_VALUE& ElementValue, Client::EFFECT_ELEMENT_DESC& Element, string& strOutError)
{
	if (Element.RuntimeCarrier.eKind != EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::ANIMATION_TRAIL_BAKED_EDGE_V1)
	{
		return true;
	}

	const auto* pDetail = ElementValue.Find("detail");
	const auto* pTrail = pDetail ? pDetail->Find("trail") : nullptr;

	// An explicit authored value (including zero) always takes precedence.
	if (pTrail && pTrail->Find("tilingDistanceWorldUnits"))
	{
		return true;
	}

	const EFFECT_SOURCE_MODULE_DESC* pTypeData = nullptr;

	for (const auto& Module : Element.SourceRecipe.Modules)
	{
		// 판단 1. 이번 순회가 찾는 이름은 "particlemoduletypedataanimtrail"다. Module.strClassName가 다른 항목에는 같은 처리를 적용하지
		// 않는다.
		if (Module.strClassName != "particlemoduletypedataanimtrail")
		{
			continue;
		}

		if (pTypeData)
		{
			strOutError = "Effect baked trail source TypeData is ambiguous.";
			return false;
		}

		pTypeData = &Module;
	}

	// 판단 2. pTypeData의 멤버 Literals에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!pTypeData)
	{
		return true;
	}

	const EFFECT_SOURCE_LITERAL_DESC* pTiling = nullptr;

	for (const auto& Literal : pTypeData->Literals)
	{
		if (Literal.strPropertyPath != "tilingdistance")
		{
			continue;
		}

		// 판단 3. Literal.fNumber가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (pTiling || Literal.eKind != EFFECT_SOURCE_LITERAL_KIND::NUMBER || !std::isfinite(Literal.fNumber) ||
			Literal.fNumber < 0.0 || Literal.fNumber * 0.01 > numeric_limits<f32_t>::max())
		{
			strOutError = "Effect baked trail source tiling distance is invalid or ambiguous.";
			return false;
		}

		pTiling = &Literal;
	}

	// Disabled recipes still retain source TypeData for baked edge carriers.
	// Read cm once; the renderer already consumes world-distance tiling.
	if (pTiling)
	{
		Element.Detail.Trail.fTilingDistanceWorldUnits = static_cast<f32_t>(pTiling->fNumber * 0.01);
	}

	return true;
}
NS_END

NS_BEGIN(Client)
// 호출 위치 · Loading_EffectDocumentCodec.cpp의 CEffectDocumentCodec::Parse
// Json를 JSON 값 Root으로 해석한다. 해석 오류는 strOutError에 전달한다.
bool_t CEffectDocumentParser::Parse_Document(
	const string_view Json, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError)
{
	DATA_JSON_VALUE Root;

	// 판단 1. Parse_Value도 Root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(Json, Root, strOutError, EFFECT_DOCUMENT_LIMITS))
	{
		return false;
	}

	return Parse_Value(Root, OutDocument, strOutError);
}

// 호출 위치 · CEffectDocumentParser::Parse_Document
bool_t CEffectDocumentParser::Parse_Value(
	const DATA_JSON_VALUE& Root, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError)
{
	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!Root.Is_Object())
	{
		strOutError = "Effect document root must be an object.";
		return false;
	}

	const DATA_JSON_VALUE* pSchema = Root.Find("schema");
	const DATA_JSON_VALUE* pVersion = Root.Find("version");
	const DATA_JSON_VALUE* pAssetId = Root.Find("effectAssetId");
	const DATA_JSON_VALUE* pDisplayName = Root.Find("displayName");
	const DATA_JSON_VALUE* pPurpose = Root.Find("purpose");
	const DATA_JSON_VALUE* pRuntimeExtensions = Root.Find("runtimeExtensions");
	const DATA_JSON_VALUE* pElements = Root.Find("elements");

	// 판단 2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pSchema의 JSON 형식을 먼저 확인한다.
	if ((nullptr != pSchema && (!pSchema->Is_String() || pSchema->Get_String() != EFFECT_DOCUMENT_SCHEMA)) ||
		nullptr == pVersion || !pVersion->Is_Number() || nullptr == pAssetId || !pAssetId->Is_String() ||
		nullptr == pDisplayName || !pDisplayName->Is_String() || nullptr == pElements || !pElements->Is_Array())
	{
		strOutError = "Effect document fields or types are invalid.";
		return false;
	}

	const double Version = pVersion->Get_Number();

	// 판단 3. Version가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(Version) || Version != std::floor(Version) || Version < EFFECT_AUTHORING_MIN_SUPPORTED_VERSION ||
		Version > EFFECT_AUTHORING_MAX_SUPPORTED_VERSION)
	{
		strOutError = "Effect document version is not supported.";
		return false;
	}

	const uint32_t iSourceVersion = static_cast<uint32_t>(Version);
	const bool_t bSourceContract = iSourceVersion == EFFECT_SOURCE_CONTRACT_FORMAT_VERSION;
	const bool_t bRuntimeExtensionDocument = iSourceVersion == EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION;

	if (bSourceContract)
	{
		if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != EFFECT_DOCUMENT_SCHEMA ||
			nullptr == pPurpose || !pPurpose->Is_String() || pPurpose->Get_String() != "source_contract" ||
			!Validate_ExactFields(
				Root,
				{"schema",
				 "version",
				 "purpose",
				 "effectAssetId",
				 "displayName",
				 "bloomIntensity",
				 "particleSystem",
				 "modelCues",
				 "elements"},
				"Effect source-contract document",
				strOutError))
		{
			if (strOutError.empty())
			{
				strOutError = "Native-v14 source-contract root is invalid.";
			}

			return false;
		}
	}
	else if (bRuntimeExtensionDocument)
	{
		if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != EFFECT_DOCUMENT_SCHEMA ||
			nullptr != pPurpose || nullptr == pRuntimeExtensions || !pRuntimeExtensions->Is_Object() ||
			!Validate_ExactFields(
				Root,
				{"schema",
				 "version",
				 "effectAssetId",
				 "displayName",
				 "bloomIntensity",
				 "particleSystem",
				 "modelCues",
				 "sourceModelPreview",
				 "ownerControls",
				 "runtimeExtensions",
				 "elements"},
				"Effect authored-v15 document",
				strOutError))
		{
			if (strOutError.empty())
			{
				strOutError = "Effect authored-v15 root is invalid.";
			}

			return false;
		}
	}
	else if (nullptr != pPurpose)
	{
		strOutError = "Legacy Effect documents cannot declare source-contract purpose.";
		return false;
	}
	else if (nullptr != pRuntimeExtensions)
	{
		strOutError = "Effect runtimeExtensions require authored document version 15.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged;
	Staged.iFormatVersion = EFFECT_AUTHORING_FORMAT_VERSION;
	Staged.iLoadedFormatVersion = iSourceVersion;
	Staged.bSourceContract = bSourceContract;
	Staged.strEffectAssetId = pAssetId->Get_String();
	Staged.strDisplayName = pDisplayName->Get_String();

	// 판단 4. Read_ParticleSystem도 Root를 사용하므로 먼저 Read_Float의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (Root.Find("bloomIntensity") && (!Read_Float(Root, "bloomIntensity", Staged.fBloomIntensity, strOutError) ||
										!Is_ValidEffectBloomIntensity(Staged.fBloomIntensity)))
	{
		strOutError = "Effect bloomIntensity must be finite and between 0 and 16.";
		return false;
	}

	if (bRuntimeExtensionDocument &&
		!Read_AuthoredRuntimeExtensions(*pRuntimeExtensions, Staged.RuntimeExtensions, strOutError))
	{
		return false;
	}

	// 판단 5. v8 이전 문서는 시스템 섹션이 없어 구조체 기본값으로 재생된다.
	if (iSourceVersion >= 8u && !Read_ParticleSystem(Root, bSourceContract, Staged.ParticleSystem, strOutError))
	{
		return false;
	}

	if (!Parse_OwnerControls(Root, Staged, strOutError) || !Parse_SourceModelPreview(Root, Staged, strOutError) ||
		!Parse_ModelCues(Root, Staged, strOutError, bSourceContract) ||
		!Parse_Elements(*pElements, Staged, strOutError, iSourceVersion, bSourceContract, bRuntimeExtensionDocument))
	{
		return false;
	}

	if (!bSourceContract && !Apply_Warlord17090RetainedSourceProjection(Staged, strOutError))
	{
		return false;
	}

	if (!(bSourceContract ? CEffectDocumentCodec::Validate_SourceContract(Staged, strOutError)
						  : CEffectDocumentCodec::Validate(Staged, strOutError)))
	{
		return false;
	}

	OutDocument = std::move(Staged);
	strOutError.clear();

	return true;
}

// 호출 위치 · Loading_EffectDocumentCodec.cpp의 CEffectDocumentCodec::Serialize
// 출력 문서에 schema, version, purpose 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
string CEffectDocumentParser::Write_Document(const EFFECT_DOCUMENT_DESC& Document)
{
	const uint32_t iSerializedVersion = Document.iLoadedFormatVersion;
	const bool_t bSourceContract =
		iSerializedVersion == EFFECT_SOURCE_CONTRACT_FORMAT_VERSION && Document.bSourceContract;
	ostringstream Output;
	Output << std::setprecision(9) << "{\n"
		   << "  \"schema\": \"" << EFFECT_DOCUMENT_SCHEMA << "\",\n"
		   << "  \"version\": " << iSerializedVersion << ",\n";

	// 판단 1. 로드 당시의 문서 버전과 원본 계약 표시가 함께 맞을 때만 원본 계약 필드를 출력한다. 이전 형식을 저장할 때 전용 필드가 섞이는 일을 막는다.
	if (bSourceContract)
	{
		Output << "  \"purpose\": \"source_contract\",\n";
	}

	if (!Document.OwnerControls.empty())
	{
		Output << "  \"ownerControls\": [";

		for (size_t i = 0u; i < Document.OwnerControls.size(); ++i)
		{
			const auto& cue = Document.OwnerControls[i];
			Output << (i ? "," : "") << "{\"controlId\":\"" << CDataJson::Escape(cue.strControlId) << "\",\"kind\":\""
				   << CDataJson::Escape(cue.strKind) << "\",\"parameter\":\"" << CDataJson::Escape(cue.strParameter)
				   << "\",\"mappingBasis\":\"" << CDataJson::Escape(cue.strMappingBasis)
				   << "\",\"sourceTargetType\":" << cue.iSourceTargetType
				   << ",\"onlyLocalPlayer\":" << (cue.bOnlyLocalPlayer ? "true" : "false")
				   << ",\"startSeconds\":" << cue.fStartSeconds << ",\"keys\":[";

			for (size_t k = 0u; k < cue.Keys.size(); ++k)
			{
				const auto& key = cue.Keys[k];
				Output << (k ? "," : "") << "{\"seconds\":" << key.fSeconds << ",\"value\":[" << key.Value.x << ','
					   << key.Value.y << ',' << key.Value.z << ',' << key.Value.w << "]}";
			}

			Output << "]";

			if (!cue.SourceValues.empty())
			{
				Output << ",\"sourceValues\":[";

				for (size_t s = 0u; s < cue.SourceValues.size(); ++s)
				{
					Output << (s ? "," : "") << cue.SourceValues[s];
				}

				Output << "]";
			}

			Output << "}";
		}

		Output << "],\n";
	}

	if (Document.SourceModelPreview)
	{
		const auto& preview = *Document.SourceModelPreview;
		Output << "  \"sourceModelPreview\": {\"gateId\": \"" << CDataJson::Escape(preview.strGateId)
			   << "\", \"actorProfileId\": \"" << CDataJson::Escape(preview.strActorProfileId)
			   << "\", \"targetBossPlacementId\": \"" << CDataJson::Escape(preview.strTargetBossPlacementId)
			   << "\", \"animations\": [";

		for (size_t i = 0u; i < preview.Animations.size(); ++i)
		{
			const auto& animation = preview.Animations[i];
			Output << (i ? ", " : "") << "{\"runtimeClip\": \"" << CDataJson::Escape(animation.strRuntimeClip)
				   << "\", \"startOffsetMs\": " << animation.iStartOffsetMs
				   << ", \"sourceStartMs\": " << animation.iSourceStartMs << ", \"playMs\": " << animation.iPlayMs
				   << ", \"playRate\": " << animation.fPlayRate << ", \"endPolicy\": \""
				   << CDataJson::Escape(animation.strEndPolicy) << "\"}";
		}

		Output << "]},\n";
	}

	Output << "  \"effectAssetId\": \"" << CDataJson::Escape(Document.strEffectAssetId) << "\",\n"
		   << "  \"displayName\": \"" << CDataJson::Escape(Document.strDisplayName) << "\",\n"
		   << "  \"bloomIntensity\": " << Document.fBloomIntensity << ",\n"
		   << "  \"particleSystem\": { \"uniformScaleMultiplier\": " << Document.ParticleSystem.fUniformScaleMultiplier
		   << ", \"yawOffsetDegrees\": " << Document.ParticleSystem.fYawOffsetDegrees
		   << ", \"directionYawDegrees\": " << Document.ParticleSystem.fDirectionYawDegrees
		   << ", \"initialSpeedMultiplier\": " << Document.ParticleSystem.fInitialSpeedMultiplier << " },\n"
		   << "  \"modelCues\": [";
	Write_ModelCues(Output, Document, iSerializedVersion);
	Write_RuntimeExtensions(Output, Document, iSerializedVersion);
	Write_Elements(Output, Document, iSerializedVersion, bSourceContract);
	Output << "]\n}\n";

	return Output.str();
}

// 호출 위치 · CEffectDocumentParser::Parse_Value
bool CEffectDocumentParser::Parse_OwnerControls(
	const DATA_JSON_VALUE& Root, EFFECT_DOCUMENT_DESC& Staged, string& strOutError)
{
	if (const auto* controls = Root.Find("ownerControls"))
	{
		// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 controls의 JSON 형식을 먼저 확인한다.
		if (!controls->Is_Array() || controls->Get_Array().size() > 64u)
		{
			strOutError = "Effect ownerControls must contain at most 64 rows.";
			return false;
		}

		// 판단 2. cue.Keys에 넣을 값은 controls->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : controls->Get_Array())
		{
			EFFECT_OWNER_CONTROL_DESC cue;

			// 판단 2-1. Validate_ExactFields도 value를 사용하므로 먼저 Validate_ExactFields의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!Validate_ExactFields(
					value,
					{"controlId",
					 "kind",
					 "parameter",
					 "mappingBasis",
					 "sourceTargetType",
					 "onlyLocalPlayer",
					 "startSeconds",
					 "keys",
					 "sourceValues"},
					"Effect owner control",
					strOutError) ||
				!Read_String(value, "controlId", cue.strControlId, strOutError) ||
				!Read_String(value, "kind", cue.strKind, strOutError) ||
				!Read_String(value, "parameter", cue.strParameter, strOutError) ||
				!Read_String(value, "mappingBasis", cue.strMappingBasis, strOutError) ||
				!Read_UInt(value, "sourceTargetType", cue.iSourceTargetType, strOutError) ||
				!Read_Bool(value, "onlyLocalPlayer", cue.bOnlyLocalPlayer, strOutError) ||
				!Read_Float(value, "startSeconds", cue.fStartSeconds, strOutError))
			{
				return false;
			}

			const auto* keys = value.Find("keys");

			// 판단 2-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 keys의 JSON 형식을 먼저 확인한다.
			if (!keys || !keys->Is_Array() || keys->Get_Array().size() < 2u || keys->Get_Array().size() > 128u)
			{
				strOutError = "Effect owner control needs 2-128 keys.";
				return false;
			}

			// 판단 2-3. cue.Keys에 넣을 값은 keys->Get_Array()의 각 항목에서 가져온다.
			for (const auto& entry : keys->Get_Array())
			{
				EFFECT_OWNER_CONTROL_KEY key;

				if (!Validate_ExactFields(entry, {"seconds", "value"}, "Effect owner control key", strOutError) ||
					!Read_Float(entry, "seconds", key.fSeconds, strOutError) ||
					!Read_Array(entry, "value", &key.Value.x, 4u, strOutError))
				{
					return false;
				}

				cue.Keys.push_back(key);
			}

			if (const auto* raw = value.Find("sourceValues"))
			{
				if (!raw->Is_Array() || raw->Get_Array().size() > 32u)
				{
					strOutError = "Owner control raw source values exceed 32.";
					return false;
				}

				for (const auto& number : raw->Get_Array())
				{
					if (!number.Is_Number() || !std::isfinite(number.Get_Number()))
					{
						strOutError = "Owner control source value is invalid.";
						return false;
					}

					cue.SourceValues.push_back(static_cast<float>(number.Get_Number()));
				}
			}

			Staged.OwnerControls.push_back(std::move(cue));
		}
	}

	return true;
}

// 호출 위치 · CEffectDocumentParser::Parse_Value
// Root의 "gateId" 필드를 preview.strGateId에 대응시켜 읽는다. 함께 확인하는 필드는 "sourceModelPreview"이다.
bool CEffectDocumentParser::Parse_SourceModelPreview(
	const DATA_JSON_VALUE& Root, EFFECT_DOCUMENT_DESC& Staged, string& strOutError)
{
	if (const auto* value = Root.Find("sourceModelPreview"))
	{
		EFFECT_SOURCE_MODEL_PREVIEW preview;

		// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!value->Is_Object() ||
			!Validate_ExactFields(
				*value,
				{"gateId", "actorProfileId", "targetBossPlacementId", "animations"},
				"Effect source model preview",
				strOutError) ||
			!Read_String(*value, "gateId", preview.strGateId, strOutError) ||
			!Read_String(*value, "actorProfileId", preview.strActorProfileId, strOutError) ||
			!Read_String(*value, "targetBossPlacementId", preview.strTargetBossPlacementId, strOutError))
		{
			return false;
		}

		// Older source recoveries called Bingo ENCORE. Keep one runtime gate
		// identity so the saved Effect and its model/prop preview agree.
		if (preview.strGateId == "ENCORE")
		{
			preview.strGateId = "BINGO";
		}

		const auto* animations = value->Find("animations");

		// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 animations의 JSON 형식을 먼저 확인한다.
		if (!animations || !animations->Is_Array() || animations->Get_Array().empty() ||
			animations->Get_Array().size() > 256u)
		{
			strOutError = "Effect source model preview needs 1-256 animation windows.";
			return false;
		}

		// 판단 3. preview.Animations에 넣을 값은 animations->Get_Array()의 각 항목에서 가져온다.
		for (const auto& entry : animations->Get_Array())
		{
			EFFECT_SOURCE_MODEL_ANIMATION animation;

			if (!entry.Is_Object() ||
				!Validate_ExactFields(
					entry,
					{"runtimeClip", "startOffsetMs", "sourceStartMs", "playMs", "playRate", "endPolicy"},
					"Effect source model animation",
					strOutError) ||
				!Read_String(entry, "runtimeClip", animation.strRuntimeClip, strOutError) ||
				!Read_UInt(entry, "startOffsetMs", animation.iStartOffsetMs, strOutError) ||
				!Read_UInt(entry, "sourceStartMs", animation.iSourceStartMs, strOutError) ||
				!Read_UInt(entry, "playMs", animation.iPlayMs, strOutError) ||
				!Read_Float(entry, "playRate", animation.fPlayRate, strOutError) ||
				!Read_String(entry, "endPolicy", animation.strEndPolicy, strOutError))
			{
				return false;
			}

			preview.Animations.push_back(std::move(animation));
		}

		Staged.SourceModelPreview = std::move(preview);
	}

	return true;
}

// 호출 위치 · CEffectDocumentParser::Parse_Value
// Root의 "startDelaySeconds" 필드를 Cue.fStartDelaySeconds에 대응시켜 읽는다. 함께 확인하는 필드는 "modelCues"이다.
bool CEffectDocumentParser::Parse_ModelCues(
	const DATA_JSON_VALUE& Root, EFFECT_DOCUMENT_DESC& Staged, string& strOutError, bool bSourceContract)
{
	const DATA_JSON_VALUE* pModelCues = Root.Find("modelCues");

	// 판단 1. pModelCues의 참조를 얻은 경우에만 멤버 Is_Array에 접근한다.
	if (nullptr != pModelCues)
	{
		// 판단 1-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pModelCues의 JSON 형식을 먼저 확인한다.
		if (!pModelCues->Is_Array())
		{
			strOutError = "Effect modelCues must be an array.";
			return false;
		}

		Staged.ModelCues.reserve(pModelCues->Get_Array().size());

		// 판단 1-2. pModelCues->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& CueValue : pModelCues->Get_Array())
		{
			// 판단 1-2-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!CueValue.Is_Object() || (bSourceContract && !Validate_ExactFields(
																 CueValue,
																 {"cueId",
																  "modelAssetId",
																  "animationSetAssetId",
																  "clipName",
																  "startDelaySeconds",
																  "durationSeconds",
																  "clipPlayRate",
																  "alphaMode",
																  "opacity",
																  "colorMultiply",
																  "holdLastFrame",
																  "loop",
																  "visible",
																  "castsShadow",
																  "suppressHorizontalRootMotionBone",
																  "rootMotionVerticalAxis",
																  "rootMotionVerticalScale",
																  "afterimage",
																  "localTransform",
																  "assetPreTransform",
																  "material",
																  "materialParameterTracks",
																  "sourceMaterialProfile"},
																 "Effect source-contract Model Cue",
																 strOutError)))
			{
				strOutError = "Effect Model Cue must be an object.";
				return false;
			}

			const DATA_JSON_VALUE* pCueId = CueValue.Find("cueId");
			const DATA_JSON_VALUE* pModelAssetId = CueValue.Find("modelAssetId");
			const DATA_JSON_VALUE* pClipName = CueValue.Find("clipName");
			const DATA_JSON_VALUE* pAlphaMode = CueValue.Find("alphaMode");
			const DATA_JSON_VALUE* pVisible = CueValue.Find("visible");
			EFFECT_MODEL_CUE_DESC Cue;

			// 판단 1-2-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pCueId의 JSON 형식을 먼저 확인한다.
			// 판단 1-3. 모델 큐의 자산·클립·가시성, 수명·속도·반복과 그림자·선택 루트 운동 억제 및 변환을 읽는다.
			// 어느 필드가 실패했는지 기존 진단을 보존하며 큐 추가를 중단한다.
			if (nullptr == pCueId || !pCueId->Is_String() || nullptr == pModelAssetId || !pModelAssetId->Is_String() ||
				nullptr == pClipName || !pClipName->Is_String() || nullptr == pVisible || !pVisible->Is_Boolean() ||
				!Read_Float(CueValue, "startDelaySeconds", Cue.fStartDelaySeconds, strOutError) ||
				!Read_Float(CueValue, "durationSeconds", Cue.fDurationSeconds, strOutError) ||
				!Read_OptionalFloat(CueValue, "clipPlayRate", Cue.fClipPlayRate, strOutError) ||
				!Read_OptionalFloat(CueValue, "opacity", Cue.fOpacity, strOutError) ||
				!Read_OptionalArray(CueValue, "colorMultiply", &Cue.vColorMultiply.x, 4u, strOutError) ||
				!Read_OptionalBool(CueValue, "holdLastFrame", Cue.bHoldLastFrame, strOutError) ||
				!Read_OptionalBool(CueValue, "loop", Cue.bLoop, strOutError) ||
				!Read_OptionalBool(CueValue, "castsShadow", Cue.bCastsShadow, strOutError) ||
				(CueValue.Find("suppressHorizontalRootMotionBone") && !Read_String(
																		  CueValue,
																		  "suppressHorizontalRootMotionBone",
																		  Cue.strSuppressHorizontalRootMotionBone,
																		  strOutError)) ||
				!Read_ModelCueTransform(CueValue, Cue, strOutError))
			{
				if (strOutError.empty())
				{
					strOutError = "Effect Model Cue fields are invalid.";
				}

				return false;
			}

			Cue.strCueId = pCueId->Get_String();
			Cue.strModelAssetId = pModelAssetId->Get_String();

			if (CueValue.Find("animationSetAssetId") &&
				!Read_String(CueValue, "animationSetAssetId", Cue.strAnimationSetAssetId, strOutError))
			{
				return false;
			}

			Cue.strClipName = pClipName->Get_String();

			if (nullptr != pAlphaMode && (!pAlphaMode->Is_String() || !Parse_Token(
																		  pAlphaMode->Get_String(),
																		  MODEL_CUE_ALPHA_MODE_TOKENS,
																		  std::size(MODEL_CUE_ALPHA_MODE_TOKENS),
																		  Cue.eAlphaMode)))
			{
				strOutError = "Effect Model Cue alphaMode is invalid.";
				return false;
			}

			if (const DATA_JSON_VALUE* pMaterial = CueValue.Find("material"))
			{
				EFFECT_MATERIAL_DESC Material;

				if (!pMaterial->Is_Object() ||
					!Read_Material(*pMaterial, Material, Staged.iLoadedFormatVersion, bSourceContract, strOutError))
				{
					return false;
				}

				Cue.Material = std::move(Material);
			}

			if (const auto* value = CueValue.Find("sourceMaterialProfile"))
			{
				WORLD_SEQUENCE_MATERIAL_PROFILE profile;
				const auto* parameters = value->Find("parameters");
				const auto* textures = value->Find("textures");

				if (!value->Is_Object() ||
					!Validate_ExactFields(
						*value,
						{"materialName", "sourceMaterial", "family", "parameters", "textures"},
						"Model Cue source material",
						strOutError) ||
					!Read_String(*value, "materialName", profile.materialName, strOutError) ||
					!Read_String(*value, "sourceMaterial", profile.sourceMaterial, strOutError) ||
					!Read_String(*value, "family", profile.family, strOutError) || !parameters ||
					!SourceCharacterMaterial::Read(*parameters, profile.parameters) || !textures ||
					!textures->Is_Array() || textures->Get_Array().size() > 16u)
				{
					strOutError = "Model Cue source material fields are invalid.";
					return false;
				}

				// 판단 1-2-3. profile.textures에 넣을 값은 textures->Get_Array()의 각 항목에서 가져온다.
				for (const auto& texture : textures->Get_Array())
				{
					WORLD_SEQUENCE_MATERIAL_TEXTURE input;
					string colorSpace;

					// 판단 1-2-3-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
					if (!texture.Is_Object() ||
						!Validate_ExactFields(
							texture,
							{"expressionIndex", "assetId", "colorSpace"},
							"Model Cue source texture",
							strOutError) ||
						!Read_UInt(texture, "expressionIndex", input.expressionIndex, strOutError) ||
						!Read_String(texture, "assetId", input.assetId, strOutError) ||
						!Read_String(texture, "colorSpace", colorSpace, strOutError) ||
						(colorSpace != "srgb" && colorSpace != "linear"))
					{
						return false;
					}

					input.srgb = colorSpace == "srgb";
					profile.textures.push_back(std::move(input));
				}

				if (!CWorldSequenceDocument::Is_ValidMaterialProfile(profile))
				{
					strOutError = "Model Cue source material input contract failed.";
					return false;
				}

				Cue.SourceMaterialProfile = std::move(profile);
			}

			if (const DATA_JSON_VALUE* pTracks = CueValue.Find("materialParameterTracks"))
			{
				if (!Read_MaterialParameterTracks(*pTracks, Cue.MaterialParameterTracks, strOutError))
				{
					return false;
				}
			}

			if ((CueValue.Find("rootMotionVerticalAxis") &&
				 !Read_UInt(CueValue, "rootMotionVerticalAxis", Cue.iRootMotionVerticalAxis, strOutError)) ||
				!Read_OptionalFloat(CueValue, "rootMotionVerticalScale", Cue.fRootMotionVerticalScale, strOutError))
			{
				return false;
			}

			if (const auto* value = CueValue.Find("afterimage"))
			{
				EFFECT_MODEL_CUE_AFTERIMAGE_DESC history;

				if (!value->Is_Object() ||
					!Validate_ExactFields(
						*value,
						{"emissionStartSeconds",
						 "emissionEndSeconds",
						 "sampleIntervalSeconds",
						 "sampleLifetimeSeconds",
						 "maxSamples",
						 "appearanceBasis",
						 "liveOwnerPose",
						 "onlyLocalPlayer",
						 "captureInitialPose",
						 "sourcePartType",
						 "endColor",
						 "sourceColorIntensity"},
						"Model Cue afterimage",
						strOutError) ||
					!Read_Float(*value, "emissionStartSeconds", history.fEmissionStartSeconds, strOutError) ||
					!Read_Float(*value, "emissionEndSeconds", history.fEmissionEndSeconds, strOutError) ||
					!Read_Float(*value, "sampleIntervalSeconds", history.fSampleIntervalSeconds, strOutError) ||
					!Read_Float(*value, "sampleLifetimeSeconds", history.fSampleLifetimeSeconds, strOutError) ||
					!Read_UInt(*value, "maxSamples", history.iMaxSamples, strOutError) ||
					!Read_String(*value, "appearanceBasis", history.strAppearanceBasis, strOutError))
				{
					return false;
				}

				if (!Read_OptionalBool(*value, "liveOwnerPose", history.bLiveOwnerPose, strOutError) ||
					!Read_OptionalBool(*value, "onlyLocalPlayer", history.bOnlyLocalPlayer, strOutError) ||
					!Read_OptionalBool(*value, "captureInitialPose", history.bCaptureInitialPose, strOutError) ||
					!Read_OptionalUInt(*value, "sourcePartType", history.iSourcePartType, strOutError) ||
					!Read_OptionalFloat(*value, "sourceColorIntensity", history.fSourceColorIntensity, strOutError))
				{
					return false;
				}

				if (value->Find("endColor"))
				{
					float4_t color;

					if (!Read_Array(*value, "endColor", &color.x, 4u, strOutError))
					{
						return false;
					}

					history.EndColor = color;
				}

				Cue.Afterimage = std::move(history);
			}

			Cue.bVisible = pVisible->Get_Boolean();
			Staged.ModelCues.push_back(std::move(Cue));
		}
	}

	return true;
}

// 호출 위치 · CEffectDocumentParser::Parse_Value
// ElementValue에서 "renderer", "id", "kind" 등의 필드를 찾아 해당 값으로 저작 문서를 구성한다.
bool CEffectDocumentParser::Parse_Elements(
	const DATA_JSON_VALUE& Elements,
	EFFECT_DOCUMENT_DESC& Staged,
	string& strOutError,
	unsigned iSourceVersion,
	bool bSourceContract,
	bool bRuntimeExtensionDocument)
{
	Staged.Elements.reserve(Elements.Get_Array().size());

	// 판단 1. Elements.Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& ElementValue : Elements.Get_Array())
	{
		if (!bSourceContract && ElementValue.Is_Object() && nullptr != ElementValue.Find("renderer"))
		{
			strOutError = "Legacy Effect element contains native-v14 renderer evidence.";
			return false;
		}

		// 판단 1-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		// 판단 1-2. 요소는 JSON 객체여야 하며 원본 계약/저작 v15에 따라 허용되는 필드가 다르다.
		// 버전에 없는 runtimeCarrier를 섞은 요소는 일반 요소로 통과시키지 않는다.
		if (!ElementValue.Is_Object() ||
			(bSourceContract && !Validate_ExactFields(
									ElementValue,
									{"id",
									 "displayName",
									 "groupId",
									 "sourceNode",
									 "visible",
									 "kind",
									 "renderer",
									 "resources",
									 "unboundResources",
									 "material",
									 "actionCueAttachment",
									 "transformInheritance",
									 "sourceTransformTrack",
									 "detail",
									 "sourceRecipe",
									 "sourcePresentation"},
									"Effect source-contract Element",
									strOutError)) ||
			(bRuntimeExtensionDocument && !Validate_ExactFields(
											  ElementValue,
											  {"id",
											   "displayName",
											   "groupId",
											   "sourceNode",
											   "visible",
											   "kind",
											   "runtimeCarrier",
											   "compositionLayer",
											   "resources",
											   "unboundResources",
											   "material",
											   "actionCueAttachment",
											   "transformInheritance",
											   "sourceTransformTrack",
											   "detail",
											   "sourceRecipe",
											   "sourcePresentation",
											   "authoringOverrides"},
											  "Effect authored-v15 Element",
											  strOutError)))
		{
			strOutError = "Effect Element must be an object.";
			return false;
		}

		const DATA_JSON_VALUE* pId = ElementValue.Find("id");
		const DATA_JSON_VALUE* pKind = ElementValue.Find("kind");
		const DATA_JSON_VALUE* pResources = ElementValue.Find("resources");
		const DATA_JSON_VALUE* pMaterial = ElementValue.Find("material");
		EFFECT_ELEMENT_DESC Element;

		// 판단 1-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pId의 JSON 형식을 먼저 확인한다.
		if (nullptr == pId || !pId->Is_String() || nullptr == pKind || !pKind->Is_String() || nullptr == pResources ||
			!pResources->Is_Array() || nullptr == pMaterial || !pMaterial->Is_Object() ||
			!Parse_Token(pKind->Get_String(), KIND_TOKENS, std::size(KIND_TOKENS), Element.eKind))
		{
			strOutError = "Effect Element identity, kind, resources, or material is invalid.";
			return false;
		}

		if (const DATA_JSON_VALUE* pCompositionLayer = ElementValue.Find("compositionLayer"))
		{
			if (!pCompositionLayer->Is_String() || !Parse_Token(
													   pCompositionLayer->Get_String(),
													   COMPOSITION_LAYER_TOKENS,
													   std::size(COMPOSITION_LAYER_TOKENS),
													   Element.eCompositionLayer))
			{
				strOutError = "Effect Element compositionLayer is invalid.";
				return false;
			}
		}

		Element.strElementId = pId->Get_String();

		if (const DATA_JSON_VALUE* pRuntimeCarrier = ElementValue.Find("runtimeCarrier"))
		{
			if (!bRuntimeExtensionDocument || !pRuntimeCarrier->Is_Object() ||
				!Read_AuthoredRuntimeCarrier(*pRuntimeCarrier, Element.RuntimeCarrier, strOutError))
			{
				if (strOutError.empty())
				{
					strOutError = "Effect runtimeCarrier is valid only in authored-v15 documents.";
				}

				return false;
			}
		}

		if (bSourceContract)
		{
			const DATA_JSON_VALUE* pRenderer = ElementValue.Find("renderer");

			if (nullptr == pRenderer || !pRenderer->Is_Object() ||
				!Read_Renderer(*pRenderer, Element.Renderer, strOutError))
			{
				if (strOutError.empty())
				{
					strOutError = "Effect source-contract renderer is missing.";
				}

				return false;
			}
		}

		if (iSourceVersion >= 6u)
		{
			const DATA_JSON_VALUE* pElementDisplayName = ElementValue.Find("displayName");
			const DATA_JSON_VALUE* pGroupId = ElementValue.Find("groupId");
			const DATA_JSON_VALUE* pSourceNode = ElementValue.Find("sourceNode");
			const DATA_JSON_VALUE* pVisible = ElementValue.Find("visible");

			if (nullptr == pElementDisplayName || !pElementDisplayName->Is_String() || nullptr == pGroupId ||
				!pGroupId->Is_String() || nullptr == pSourceNode || !pSourceNode->Is_String() || nullptr == pVisible ||
				!pVisible->Is_Boolean())
			{
				strOutError = "Effect Element metadata is invalid.";
				return false;
			}

			Element.strDisplayName = pElementDisplayName->Get_String();
			Element.strGroupId = pGroupId->Get_String();
			Element.strSourceNode = pSourceNode->Get_String();
			Element.bVisible = pVisible->Get_Boolean();
		}
		else
		{
			Element.strDisplayName = Element.strElementId;
		}

		if (const auto* TrackValue = ElementValue.Find("sourceTransformTrack"))
		{
			EFFECT_SOURCE_TRANSFORM_TRACK Track;

			if (!Read_SourceTransformTrack(*TrackValue, Track, strOutError))
			{
				return false;
			}

			Element.SourceTransformTrack = std::move(Track);
		}

		if (const DATA_JSON_VALUE* pActionCueAttachment = ElementValue.Find("actionCueAttachment"))
		{
			if (!pActionCueAttachment->Is_Object() ||
				!Read_ActionCueAttachment(*pActionCueAttachment, Element.ActionCueAttachment, strOutError))
			{
				if (strOutError.empty())
				{
					strOutError = "Effect Action cue attachment is invalid.";
				}

				return false;
			}
		}

		const DATA_JSON_VALUE* pTransformInheritance = ElementValue.Find("transformInheritance");

		if ((iSourceVersion >= 13u && nullptr == pTransformInheritance) ||
			(nullptr != pTransformInheritance &&
			 (!pTransformInheritance->Is_Object() ||
			  !Read_TransformInheritance(*pTransformInheritance, Element.TransformInheritance, strOutError))))
		{
			if (strOutError.empty())
			{
				strOutError = "Effect transform inheritance is invalid.";
			}

			return false;
		}

		// 판단 1-3. Element.ResourceBindings에 넣을 값은 pResources->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& ResourceValue : pResources->Get_Array())
		{
			// 판단 1-3-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!ResourceValue.Is_Object() || (bSourceContract && !Validate_ExactFields(
																	  ResourceValue,
																	  {"slotId", "assetId"},
																	  "Effect source-contract resource",
																	  strOutError)))
			{
				strOutError = "Effect resource must be an object.";
				return false;
			}

			const DATA_JSON_VALUE* pSlot = ResourceValue.Find(iSourceVersion >= 6u ? "slotId" : "slot");
			const DATA_JSON_VALUE* pResourceId = ResourceValue.Find("assetId");
			EFFECT_RESOURCE_BINDING_DESC Binding;

			// 판단 1-3-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pSlot의 JSON 형식을 먼저 확인한다.
			if (nullptr == pSlot || !pSlot->Is_String() || nullptr == pResourceId || !pResourceId->Is_String())
			{
				strOutError = "Effect resource binding is invalid.";
				return false;
			}

			Binding.strSlotId = pSlot->Get_String();
			Binding.strAssetId = pResourceId->Get_String();
			Element.ResourceBindings.push_back(std::move(Binding));
		}

		/* Optional: the seeder records every source texture that did not fit a
		   slot so the document keeps the full original reference list. */
		if (const DATA_JSON_VALUE* pUnbound = ElementValue.Find("unboundResources"))
		{
			if (!pUnbound->Is_Array())
			{
				strOutError = "Effect unboundResources must be an array.";
				return false;
			}

			for (const DATA_JSON_VALUE& UnboundValue : pUnbound->Get_Array())
			{
				if (!UnboundValue.Is_String())
				{
					strOutError = "Effect unboundResources entry must be a string.";
					return false;
				}

				Element.UnboundSourceResources.push_back(UnboundValue.Get_String());
			}
		}

		if (!Read_Material(*pMaterial, Element.Material, iSourceVersion, bSourceContract, strOutError))
		{
			return false;
		}

		if (iSourceVersion >= 4u)
		{
			const DATA_JSON_VALUE* pDetail = ElementValue.Find("detail");

			if (nullptr == pDetail || !pDetail->Is_Object() ||
				!Read_CommonDetail(*pDetail, Element.Detail, strOutError))
			{
				return false;
			}

			if (iSourceVersion >= 5u && !Read_V5Detail(*pDetail, Element.Detail, strOutError))
			{
				return false;
			}

			if (iSourceVersion >= 12u && !Read_PresentationDetail(*pDetail, Element.Detail, strOutError))
			{
				if (strOutError.empty())
				{
					strOutError = "Effect presentation Detail is invalid.";
				}

				return false;
			}
		}

		if (iSourceVersion >= 9u)
		{
			const DATA_JSON_VALUE* pSourceRecipe = ElementValue.Find("sourceRecipe");

			if (nullptr == pSourceRecipe || !pSourceRecipe->Is_Object() ||
				!Read_SourceRecipe(*pSourceRecipe, Element.SourceRecipe, bSourceContract, strOutError))
			{
				if (strOutError.empty())
				{
					strOutError = "Effect source recipe is invalid.";
				}

				return false;
			}
		}

		if (!Restore_RetainedAnimationTrailTiling(ElementValue, Element, strOutError))
		{
			return false;
		}

		if (iSourceVersion >= 12u)
		{
			const DATA_JSON_VALUE* pSourcePresentation = ElementValue.Find("sourcePresentation");

			if (nullptr == pSourcePresentation || !pSourcePresentation->Is_Object() ||
				!Read_SourcePresentation(*pSourcePresentation, Element.SourcePresentation, strOutError))
			{
				if (strOutError.empty())
				{
					strOutError = "Effect source presentation is invalid.";
				}

				return false;
			}
		}

		const DATA_JSON_VALUE* pAuthoringOverrides = ElementValue.Find("authoringOverrides");

		// 판단 1-4. pAuthoringOverrides의 참조를 얻은 경우에만 멤버 Is_Object에 접근한다.
		if (nullptr != pAuthoringOverrides)
		{
			if (bSourceContract)
			{
				strOutError = "Effect source-contract Element cannot carry authoring overrides.";
				return false;
			}

			if (!pAuthoringOverrides->Is_Object() ||
				!Read_AuthoringOverrides(*pAuthoringOverrides, Element, strOutError))
			{
				if (strOutError.empty())
				{
					strOutError = "Effect authoring overrides are invalid.";
				}

				return false;
			}
		}

		Staged.Elements.push_back(std::move(Element));
	}

	return true;
}

// 호출 위치 · CEffectDocumentParser::Write_Document
// 출력 문서에 cueId, modelAssetId, clipName 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
void CEffectDocumentParser::Write_ModelCues(
	ostringstream& Output, const EFFECT_DOCUMENT_DESC& Document, unsigned iSerializedVersion)
{
	for (size_t iCue = 0u; iCue < Document.ModelCues.size(); ++iCue)
	{
		const EFFECT_MODEL_CUE_DESC& Cue = Document.ModelCues[iCue];
		Output << (0u == iCue ? "\n" : ",\n") << "    { \"cueId\": \"" << CDataJson::Escape(Cue.strCueId)
			   << "\", \"modelAssetId\": \"" << CDataJson::Escape(Cue.strModelAssetId) << "\", \"clipName\": \""
			   << CDataJson::Escape(Cue.strClipName) << "\", \"startDelaySeconds\": " << Cue.fStartDelaySeconds
			   << ", \"durationSeconds\": " << Cue.fDurationSeconds << ", \"clipPlayRate\": " << Cue.fClipPlayRate
			   << ", \"opacity\": " << Cue.fOpacity << ", \"colorMultiply\": ";
		Write_Float4(Output, Cue.vColorMultiply);

		if (!Cue.strAnimationSetAssetId.empty())
		{
			Output << ", \"animationSetAssetId\": \"" << CDataJson::Escape(Cue.strAnimationSetAssetId) << "\"";
		}

		if (!Cue.strSuppressHorizontalRootMotionBone.empty())
		{
			Output << ", \"suppressHorizontalRootMotionBone\": \""
				   << CDataJson::Escape(Cue.strSuppressHorizontalRootMotionBone) << "\"";
		}

		if (Cue.iRootMotionVerticalAxis != 1u)
		{
			Output << ", \"rootMotionVerticalAxis\": " << Cue.iRootMotionVerticalAxis;
		}

		if (Cue.fRootMotionVerticalScale != 1.f)
		{
			Output << ", \"rootMotionVerticalScale\": " << Cue.fRootMotionVerticalScale;
		}

		if (Cue.Afterimage)
		{
			const auto& history = *Cue.Afterimage;
			Output << ", \"afterimage\": { \"emissionStartSeconds\": " << history.fEmissionStartSeconds
				   << ", \"emissionEndSeconds\": " << history.fEmissionEndSeconds
				   << ", \"sampleIntervalSeconds\": " << history.fSampleIntervalSeconds
				   << ", \"sampleLifetimeSeconds\": " << history.fSampleLifetimeSeconds
				   << ", \"maxSamples\": " << history.iMaxSamples << ", \"appearanceBasis\": \""
				   << CDataJson::Escape(history.strAppearanceBasis) << "\""
				   << ", \"liveOwnerPose\": " << (history.bLiveOwnerPose ? "true" : "false")
				   << ", \"onlyLocalPlayer\": " << (history.bOnlyLocalPlayer ? "true" : "false")
				   << ", \"captureInitialPose\": " << (history.bCaptureInitialPose ? "true" : "false")
				   << ", \"sourcePartType\": " << history.iSourcePartType
				   << ", \"sourceColorIntensity\": " << history.fSourceColorIntensity;

			if (history.EndColor)
			{
				Output << ", \"endColor\": ";
				Write_Float4(Output, *history.EndColor);
			}

			Output << " }";
		}

		Output << ", \"holdLastFrame\": " << (Cue.bHoldLastFrame ? "true" : "false")
			   << ", \"loop\": " << (Cue.bLoop ? "true" : "false") << ", \"alphaMode\": \""
			   << MODEL_CUE_ALPHA_MODE_TOKENS[static_cast<size_t>(Cue.eAlphaMode)] << "\""
			   << ", \"visible\": " << (Cue.bVisible ? "true" : "false")
			   << ", \"castsShadow\": " << (Cue.bCastsShadow ? "true" : "false")
			   << ",\n      \"localTransform\": { \"position\": ";
		Write_Float3(Output, Cue.LocalTransform.vPosition);
		Output << ", \"rotationDegrees\": ";
		Write_Float3(Output, Cue.LocalTransform.vRotationDegrees);
		Output << ", \"revolutionDegreesPerSecond\": ";
		Write_Float3(Output, Cue.LocalTransform.vRevolutionDegreesPerSecond);
		Output << ", \"scale\": ";
		Write_Float3(Output, Cue.LocalTransform.vScale);
		Output << ", \"velocityPerSecond\": ";
		Write_Float3(Output, Cue.LocalTransform.vVelocityPerSecond);
		Output << " },\n      \"assetPreTransform\": { \"scale\": ";
		Write_Float3(Output, Cue.vAssetPreScale);
		Output << ", \"rotationDegrees\": ";
		Write_Float3(Output, Cue.vAssetPreRotationDegrees);
		Output << " }";

		if (Cue.Material)
		{
			Output << ", \"material\": ";
			Write_Material(Output, *Cue.Material);
		}

		if (Cue.SourceMaterialProfile)
		{
			const auto& profile = *Cue.SourceMaterialProfile;
			Output << ", \"sourceMaterialProfile\": { \"materialName\": \"" << CDataJson::Escape(profile.materialName)
				   << "\", \"sourceMaterial\": \"" << CDataJson::Escape(profile.sourceMaterial) << "\", \"family\": \""
				   << CDataJson::Escape(profile.family) << "\", \"parameters\": {";
			bool first = true;

			// 판단 1. profile.parameters의 각 [name, values]를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
			for (const auto& [name, values] : profile.parameters)
			{
				Output << (first ? "" : ",") << "\"" << CDataJson::Escape(name) << "\": [" << values[0] << ","
					   << values[1] << "," << values[2] << "," << values[3] << "]";
				first = false;
			}

			Output << "}, \"textures\": [";
			first = true;

			for (const auto& texture : profile.textures)
			{
				Output << (first ? "" : ",") << "{\"expressionIndex\":" << texture.expressionIndex << ",\"assetId\":\""
					   << CDataJson::Escape(texture.assetId) << "\",\"colorSpace\":\""
					   << (texture.srgb ? "srgb" : "linear") << "\"}";
				first = false;
			}

			Output << "]}";
		}

		if (!Cue.MaterialParameterTracks.empty())
		{
			Output << ", \"materialParameterTracks\": ";
			Write_MaterialParameterTracks(Output, Cue.MaterialParameterTracks);
		}

		Output << " }";
	}

	if (!Document.ModelCues.empty())
	{
		Output << '\n';
	}

	Output << "  ],\n";
}

// 호출 위치 · CEffectDocumentParser::Write_Document
// 출력 문서에 runtimeExtensions, formatVersion, bakedEdgeHistories 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
void CEffectDocumentParser::Write_RuntimeExtensions(
	ostringstream& Output, const EFFECT_DOCUMENT_DESC& Document, unsigned iSerializedVersion)
{
	if (iSerializedVersion == EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION)
	{
		Output << "  \"runtimeExtensions\": {\n"
			   << "    \"formatVersion\": " << Document.RuntimeExtensions.iFormatVersion << ",\n"
			   << "    \"bakedEdgeHistories\": [";

		for (size_t iHistory = 0u; iHistory < Document.RuntimeExtensions.BakedEdgeHistories.size(); ++iHistory)
		{
			const EFFECT_AUTHORED_RUNTIME_EDGE_HISTORY_DESC& History =
				Document.RuntimeExtensions.BakedEdgeHistories[iHistory];

			Output << (0u == iHistory ? "\n" : ",\n") << "      {\n"
				   << "        \"historyId\": \"" << CDataJson::Escape(History.strHistoryId) << "\",\n"
				   << "        \"coordinateBasis\": \""
				   << AUTHORED_RUNTIME_COORDINATE_BASIS_TOKENS[static_cast<size_t>(History.eCoordinateBasis)] << "\",\n"
				   << "        \"sourceEndTimeSeconds\": " << History.fSourceEndTimeSeconds << ",\n"
				   << "        \"playbackClampSeconds\": " << History.fPlaybackClampSeconds << ",\n"
				   << "        \"samples\": [";

			for (size_t iSample = 0u; iSample < History.Samples.size(); ++iSample)
			{
				const EFFECT_AUTHORED_RUNTIME_EDGE_SAMPLE_DESC& Sample = History.Samples[iSample];
				Output << (0u == iSample ? "\n" : ",\n")
					   << "          { \"relativeTimeSeconds\": " << Sample.fRelativeTimeSeconds
					   << ", \"firstEdgeUE3Cm\": ";
				Write_Float3(Output, Sample.vFirstEdgeUE3Cm);
				Output << ", \"controlPointUE3Cm\": ";
				Write_Float3(Output, Sample.vControlPointUE3Cm);
				Output << ", \"secondEdgeUE3Cm\": ";
				Write_Float3(Output, Sample.vSecondEdgeUE3Cm);
				Output << " }";
			}

			if (!History.Samples.empty())
			{
				Output << '\n';
			}

			Output << "        ]\n      }";
		}

		if (!Document.RuntimeExtensions.BakedEdgeHistories.empty())
		{
			Output << '\n';
		}

		Output << "    ]\n  },\n";
	}
}

// 호출 위치 · CEffectDocumentParser::Write_Document
// 출력 문서에 elements, id, displayName 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
void CEffectDocumentParser::Write_Elements(
	ostringstream& Output, const EFFECT_DOCUMENT_DESC& Document, unsigned iSerializedVersion, bool bSourceContract)
{
	Output << "  \"elements\": [";

	// 판단 1. 문서에 저장된 요소 순서를 유지한 채 각 요소의 자원 참조와 부착·저작 값을 같은 JSON 항목에 쓴다. 다시 읽었을 때 다른 요소의 설정으로 결합되는 일을 막는다.
	for (size_t iElement = 0u; iElement < Document.Elements.size(); ++iElement)
	{
		const EFFECT_ELEMENT_DESC& Element = Document.Elements[iElement];
		Output << (0u == iElement ? "\n" : ",\n") << "    {\n      \"id\": \""
			   << CDataJson::Escape(Element.strElementId) << "\",\n"
			   << "      \"displayName\": \"" << CDataJson::Escape(Element.strDisplayName) << "\",\n"
			   << "      \"groupId\": \"" << CDataJson::Escape(Element.strGroupId) << "\",\n"
			   << "      \"sourceNode\": \"" << CDataJson::Escape(Element.strSourceNode) << "\",\n"
			   << "      \"visible\": " << (Element.bVisible ? "true" : "false") << ",\n"
			   << "      \"kind\": \"" << CEffectDocumentCodec::To_Token(Element.eKind) << "\",\n";

		if (iSerializedVersion == EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION &&
			!Element.RuntimeCarrier.Is_Empty())
		{
			const EFFECT_AUTHORED_RUNTIME_CARRIER_DESC& Carrier = Element.RuntimeCarrier;
			Output << "      \"runtimeCarrier\": { \"formatVersion\": " << Carrier.iFormatVersion << ", \"kind\": \""
				   << AUTHORED_RUNTIME_CARRIER_KIND_TOKENS[static_cast<size_t>(Carrier.eKind)]
				   << "\", \"admission\": \""
				   << AUTHORED_RUNTIME_CARRIER_ADMISSION_TOKENS[static_cast<size_t>(Carrier.eAdmission)] << "\"";

			switch (Carrier.eKind)
			{
			case EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1:
			case EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1:
				Output << ", \"typeDataModuleStableId\": \"" << CDataJson::Escape(Carrier.strTypeDataModuleStableId)
					   << "\"";
				break;
			case EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::ANIMATION_TRAIL_BAKED_EDGE_V1:
				Output << ", \"historyId\": \"" << CDataJson::Escape(Carrier.strHistoryId) << "\"";
				break;
			case EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::LIGHT_BAKED_EDGE_ATTACHMENT_V1:
				Output << ", \"historyId\": \"" << CDataJson::Escape(Carrier.strHistoryId) << "\", \"edgeLane\": \""
					   << AUTHORED_RUNTIME_BAKED_EDGE_LANE_TOKENS[static_cast<size_t>(Carrier.eEdgeLane)] << "\"";
				break;
			default:
				break;
			}

			Output << " },\n";
		}

		if (Element.eCompositionLayer != EFFECT_COMPOSITION_LAYER::NORMAL)
		{
			Output << "      \"compositionLayer\": \""
				   << COMPOSITION_LAYER_TOKENS[static_cast<size_t>(Element.eCompositionLayer)] << "\",\n";
		}

		if (bSourceContract)
		{
			Write_Renderer(Output, Element.Renderer);
		}

		Output << "      \"resources\": [";

		for (size_t iResource = 0u; iResource < Element.ResourceBindings.size(); ++iResource)
		{
			const EFFECT_RESOURCE_BINDING_DESC& Binding = Element.ResourceBindings[iResource];
			Output << (0u == iResource ? "\n" : ",\n") << "        { \""
				   << (iSerializedVersion >= 6u ? "slotId" : "slot") << "\": \"" << CDataJson::Escape(Binding.strSlotId)
				   << "\", \"assetId\": \"" << CDataJson::Escape(Binding.strAssetId) << "\" }";
		}

		if (!Element.ResourceBindings.empty())
		{
			Output << '\n';
		}

		Output << "      ],\n";

		if (!Element.UnboundSourceResources.empty())
		{
			Output << "      \"unboundResources\": [";

			for (size_t iUnbound = 0u; iUnbound < Element.UnboundSourceResources.size(); ++iUnbound)
			{
				Output << (0u == iUnbound ? "\n" : ",\n") << "        \""
					   << CDataJson::Escape(Element.UnboundSourceResources[iUnbound]) << "\"";
			}

			Output << "\n      ],\n";
		}

		if (Element.SourceTransformTrack)
		{
			Write_SourceTransformTrack(Output, *Element.SourceTransformTrack);
		}

		Output << "      \"material\": ";
		Write_Material(Output, Element.Material);
		Output << ",\n"
			   << "      \"actionCueAttachment\": { \"enabled\": "
			   << (Element.ActionCueAttachment.bEnabled ? "true" : "false")
			   << ", \"follow\": " << (Element.ActionCueAttachment.bFollow ? "true" : "false");

		if (Element.ActionCueAttachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW)
		{
			Output << ", \"orientation\": \"owner_yaw\"";
		}
		else if (Element.ActionCueAttachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
		{
			Output << ", \"orientation\": \"camera_view\"";
		}

		if (!Element.ActionCueAttachment.strModelCueId.empty())
		{
			Output << ", \"modelCueId\": \"" << CDataJson::Escape(Element.ActionCueAttachment.strModelCueId) << "\"";
		}

		Output << ", \"sourceAnchorSlotId\": \"" << CDataJson::Escape(Element.ActionCueAttachment.strSourceAnchorSlotId)
			   << "\", \"runtimeAnchorSlotId\": \""
			   << CDataJson::Escape(Element.ActionCueAttachment.strRuntimeAnchorSlotId) << "\", \"runtimeBoneName\": \""
			   << CDataJson::Escape(Element.ActionCueAttachment.strRuntimeBoneName)
			   << "\", \"snapshotRootSourceBasisYawDegrees\": "
			   << Element.ActionCueAttachment.fSnapshotRootSourceBasisYawDegrees
			   << ", \"socketLocalTransform\": { \"position\": ";
		Write_Float3(Output, Element.ActionCueAttachment.SocketLocalTransform.vPosition);
		Output << ", \"rotationDegrees\": ";
		Write_Float3(Output, Element.ActionCueAttachment.SocketLocalTransform.vRotationDegrees);
		Output << ", \"scale\": ";
		Write_Float3(Output, Element.ActionCueAttachment.SocketLocalTransform.vScale);
		Output << " } },\n";
		Output << "      \"transformInheritance\": { \"enabled\": "
			   << (Element.TransformInheritance.bEnabled ? "true" : "false") << ", \"masterElementId\": \""
			   << CDataJson::Escape(Element.TransformInheritance.strMasterElementId) << "\" },\n";
		Write_Detail(Output, Element.Detail);
		Output << ",\n";
		Write_SourceRecipe(Output, Element.SourceRecipe, bSourceContract);
		Output << ",\n";
		Write_SourcePresentation(Output, Element.SourcePresentation);

		if (!Element.AuthoringOverrides.Is_Empty())
		{
			// Absent when empty so untouched documents stay byte-identical.
			Output << ",\n      \"authoringOverrides\": { \"resources\": [";

			for (size_t i = 0u; i < Element.AuthoringOverrides.ResourceBindings.size(); ++i)
			{
				const Client::EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC& Binding =
					Element.AuthoringOverrides.ResourceBindings[i];

				Output << (0u == i ? " " : ", ") << "{ \"slotId\": \"" << Client::CDataJson::Escape(Binding.strSlotId)
					   << "\", \"assetId\": \"" << Client::CDataJson::Escape(Binding.strAssetId)
					   << "\", \"compilerAssetId\": \"" << Client::CDataJson::Escape(Binding.strCompilerAssetId)
					   << "\" }";
			}

			Output
				<< (Element.AuthoringOverrides.ResourceBindings.empty() ? "], \"scalars\": [" : " ], \"scalars\": [");

			for (size_t i = 0u; i < Element.AuthoringOverrides.Scalars.size(); ++i)
			{
				const Client::EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC& Scalar = Element.AuthoringOverrides.Scalars[i];
				Output << (0u == i ? " " : ", ") << "{ \"name\": \"" << Client::CDataJson::Escape(Scalar.strName)
					   << "\", \"value\": " << Scalar.fValue << ", \"compilerValue\": " << Scalar.fCompilerValue
					   << " }";
			}

			Output << (Element.AuthoringOverrides.Scalars.empty() ? "], \"colors\": [" : " ], \"colors\": [");

			for (size_t i = 0u; i < Element.AuthoringOverrides.Colors.size(); ++i)
			{
				const Client::EFFECT_AUTHORING_COLOR_OVERRIDE_DESC& Color = Element.AuthoringOverrides.Colors[i];
				Output << (0u == i ? " " : ", ") << "{ \"name\": \"" << Client::CDataJson::Escape(Color.strName)
					   << "\", \"value\": ";
				Write_Float4(Output, Color.vValue);
				Output << ", \"compilerValue\": ";
				Write_Float4(Output, Color.vCompilerValue);
				Output << " }";
			}

			Output << (Element.AuthoringOverrides.Colors.empty() ? "] }" : " ] }");
		}

		Output << "\n    }";
	}

	if (!Document.Elements.empty())
	{
		Output << "\n  ";
	}
}
NS_END
