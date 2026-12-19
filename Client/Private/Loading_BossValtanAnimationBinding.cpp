#include "Loading_BossValtanAnimationBinding.h"
#include "Client_StdDefines.h"
#include "Loading_CommonAnimationJson.h"
#include "ProjectDataRoot.h"
#include "ActionPresentationTimeline.h"
#include "EncounterPatternReference.h"

NS_BEGIN(Client)
using namespace AnimationBindingJson;

// 호출 위치 · CValtanPatternAnimationBindingDocument::Parse_Text (actionId에 stagedBinding.strActionId 전달)
// actionId에 “.legacy.clip.” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
static string Build_LegacyBossClipOccurrenceId(const string_view actionId, const size_t clipIndex)
{
	return string(actionId) + ".legacy.clip." + std::to_string(clipIndex + 1u);
}

// 호출 위치 · CValtanPatternAnimationBindingDocument::Validate (value에 clip.strMappingBasis 전달)
// value가 "ANIMATION_PR_127", "PATTERN_PR_REFERENCE", "CURRENT_PRODUCT_BASELINE" 등의 허용 토큰 중 하나인지 확인한다.
static bool Is_BossMappingBasis(const string_view value)
{
	return "ANIMATION_PR_127" == value || "PATTERN_PR_REFERENCE" == value || "CURRENT_PRODUCT_BASELINE" == value ||
		   "SOURCE_REVIEWED_DELTA" == value || "PROJECT_AUTHORED" == value;
}

static string Serialize_BossPatternBindings(const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& document)
{
	ostringstream output;
	// 판단 1. 보스 패턴의 애니메이션 바인딩을 JSON 문자열로 쓴다. 실수는 float 값을 다시 읽을 수 있는 max_digits10 정밀도를 사용한다.
	output << std::setprecision(numeric_limits<f32_t>::max_digits10);
	output << "{\n"
		   << "  \"schema\": \"lostark.valtan-pattern-bindings\",\n"
		   << "  \"formatVersion\": 5,\n"
		   << "  \"bossArchetypeId\": \"" << CDataJson::Escape(document.strBossArchetypeId) << "\",\n"
		   << "  \"bindings\": [\n";

	for (size_t bindingIndex = 0u; bindingIndex < document.Bindings.size(); ++bindingIndex)
	{
		const BOSS_PATTERN_ANIMATION_BINDING& binding = document.Bindings[bindingIndex];
		output << "    {\n"
			   << "      \"actionId\": \"" << CDataJson::Escape(binding.strActionId) << "\",\n";

		if (binding.bSuppressAnimation)
		{
			output << "      \"playbackMode\": \"NONE\",\n";
		}

		if (binding.bHasBodyHiddenWindow)
		{
			output << "      \"bodyVisibility\": { \"hiddenFromMs\": " << binding.iBodyHiddenFromMs
				   << ", \"hiddenToMs\": " << binding.iBodyHiddenToMs << " },\n";
		}

		if (!binding.SceneProfileOccurrences.empty() || !binding.LightOccurrences.empty())
		{
			const auto environment =
				Serialize_BossStageEnvironment(binding.SceneProfileOccurrences, binding.LightOccurrences);

			output << "      " << environment.substr(1u, environment.size() - 2u) << ",\n";
		}

		if (binding.bHasCameraInvocations)
		{
			output << "      \"cameraInvocations\": [";

			for (size_t i = 0; i < binding.CameraInvocations.size(); ++i)
			{
				const auto& row = binding.CameraInvocations[i];

				if (i)
				{
					output << ',';
				}

				output << "{\"cameraInvocationId\":\"" << CDataJson::Escape(row.strOccurrenceId)
					   << "\",\"cameraCueId\":\"" << CDataJson::Escape(row.strCueId)
					   << "\",\"trigger\":\"ENTER\",\"durationPolicy\":\"EXPLICIT\",\"startOffsetMs\":" << row.iStartMs
					   << ",\"durationMs\":" << row.iDurationMs << '}';
			}

			output << "],\n";
		}

		output << "      \"clips\": [\n";

		for (size_t clipIndex = 0u; clipIndex < binding.Clips.size(); ++clipIndex)
		{
			const BOSS_PATTERN_ANIMATION_CLIP& clip = binding.Clips[clipIndex];
			output << "        {\n"
				   << "          \"clipOccurrenceId\": \"" << CDataJson::Escape(clip.strClipOccurrenceId) << "\",\n"
				   << "          \"clip\": \"" << CDataJson::Escape(clip.strClipName) << "\",\n"
				   << "          \"mappingBasis\": \"" << CDataJson::Escape(clip.strMappingBasis) << "\",\n"
				   << "          \"sourceStartMs\": " << clip.iSourceStartMs << ",\n"
				   << "          \"playMs\": " << clip.iPlayMs << ",\n"
				   << "          \"playRate\": " << clip.fPlayRate << ",\n"
				   << "          \"loop\": " << (clip.bLoop ? "true" : "false") << "\n"
				   << "        }" << (clipIndex + 1u < binding.Clips.size() ? "," : "") << "\n";
		}

		output << "      ]\n"
			   << "    }" << (bindingIndex + 1u < document.Bindings.size() ? "," : "") << "\n";
	}

	output << "  ]\n}\n";

	return output.str();
}

// 대표 호출 위치 · CValtanPatternAnimationBindingDocument::Load
// staged의 값을 출력 참조 outDocument로 옮긴다.
static bool_t Load_BossPatternBindingsFromPath(
	const std::filesystem::path& path,
	const string_view expectedBossArchetypeId,
	const vector<string>& availableClips,
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& outDocument,
	string& outStatus,
	string* const pOutSourceBytes = nullptr)
{
	ifstream input(path, std::ios::binary);

	if (path.empty() || !input)
	{
		outStatus = "Boss pattern binding document is missing: " + path.string();
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

	if (input.bad())
	{
		outStatus = "Boss pattern binding document could not be read completely: " + path.string();
		return false;
	}

	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT staged;

	// 판단 1. 입력 전체를 읽어 임시 바인딩으로 파싱한 뒤에만 원시 사본을 요청한 호출자에게 돌려준다. 실패한 문서를 저장 비교의 기준으로 남기지 않는다.
	if (!CValtanPatternAnimationBindingDocument::Parse_Text(text, staged, outStatus) ||
		!CValtanPatternAnimationBindingDocument::Validate(staged, expectedBossArchetypeId, availableClips, outStatus))
	{
		return false;
	}

	outDocument = std::move(staged);

	if (nullptr != pOutSourceBytes)
	{
		*pOutSourceBytes = text;
	}

	return true;
}

enum class DEPENDENT_CUE_KIND : uint8_t
{
	EFFECT,
	SOUND,
	SHAKE,
};

// 호출 위치 · Validate_DependentCueOwner
// staged의 값을 출력 참조 outTimings로 옮긴다.
static bool_t Build_BossPatternTimings(
	const BOSS_PATTERN_ANIMATION_BINDING& binding,
	const unordered_map<string, f32_t>& clipSourceDurationSecondsByName,
	vector<ACTION_PRESENTATION_CLIP_TIMING>& outTimings,
	string& outStatus)
{
	if (binding.bSuppressAnimation || binding.Clips.empty())
	{
		outStatus = "Boss pattern model timing requires an active clip sequence: " + binding.strActionId;
		return false;
	}

	vector<ACTION_PRESENTATION_CLIP_TIMING> staged;
	staged.reserve(binding.Clips.size());

	// 판단 1. staged에 넣을 값은 binding.Clips의 각 항목에서 가져온다.
	for (const BOSS_PATTERN_ANIMATION_CLIP& clip : binding.Clips)
	{
		const auto duration = clipSourceDurationSecondsByName.find(clip.strClipName);

		// 판단 1-1. duration->second가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (clipSourceDurationSecondsByName.end() == duration || !std::isfinite(duration->second) ||
			duration->second <= 0.f)
		{
			outStatus = "Boss pattern animation Save is missing a current model duration: " + clip.strClipName;
			return false;
		}

		ACTION_PRESENTATION_CLIP_TIMING timing{
			duration->second,
			clip.iPlayMs,
			clip.fPlayRate,
			clip.bLoop,
			static_cast<f32_t>(clip.iSourceStartMs) * 0.001f};
		f32_t sourceDurationSeconds = 0.f;
		f32_t wallDurationSeconds = 0.f;

		// 판단 1-2. staged.push_back도 timing를 사용하므로 먼저 Resolve_ClipDuration의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CActionPresentationTimeline::Resolve_ClipDuration(timing, sourceDurationSeconds, wallDurationSeconds))
		{
			outStatus =
				"Boss pattern animation Save rejected a current model source window: " + clip.strClipOccurrenceId;
			return false;
		}

		staged.push_back(timing);
	}

	outTimings = std::move(staged);

	return true;
}

// 호출 위치 · Has_DependentCueRowShape
// 입력 JSON 값을 배열 형식으로 읽는다.
static bool_t Is_FiniteVec3(const DATA_JSON_VALUE* const pValue)
{
	return nullptr != pValue && pValue->Is_Array() && 3u == pValue->Get_Array().size() &&
		   std::all_of(
			   pValue->Get_Array().begin(),
			   pValue->Get_Array().end(),
			   [](const DATA_JSON_VALUE& Element)
			   {
				   return Element.Is_Number() && std::isfinite(Element.Get_Number());
			   });
}

// 호출 위치 · Has_DependentCueRowShape
// row에서 "playbackOffsetMs", "timingBasis", "stageEndMs" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
static bool_t Has_DependentEffectProperties(const DATA_JSON_VALUE& row, const initializer_list<string_view> keys)
{
	const size_t optionalCount = (nullptr != row.Find("playbackOffsetMs") ? 1u : 0u) +
								 (nullptr != row.Find("timingBasis") && nullptr != row.Find("stageEndMs") ? 1u : 0u);

	return row.Is_Object() && row.Get_Object().size() == keys.size() + optionalCount &&
		   std::all_of(
			   keys.begin(),
			   keys.end(),
			   [&row](const string_view key)
			   {
				   return nullptr != row.Find(key);
			   });
}

// 호출 위치 · Validate_DependentCueOwner
// row에서 "soundBank" 필드를 문자열로 요구한다. 같은 문서에 필요한 "soundEvent", "repeatPolicy", "startMs"도 각 필드 형식에 맞춰 읽는다.
static bool_t Has_DependentCueRowShape(const DATA_JSON_VALUE& row, const DEPENDENT_CUE_KIND kind)
{
	if (DEPENDENT_CUE_KIND::EFFECT == kind)
	{
		const bool_t stageClock = nullptr != row.Find("timingBasis");
		const bool_t exact = (stageClock && (Has_DependentEffectProperties(
												 row,
												 {"bindingId",
												  "occurrenceId",
												  "patternId",
												  "stageId",
												  "actionId",
												  "timingBasis",
												  "stageOffsetMs",
												  "effectAssetId",
												  "anchorSlotId",
												  "followPolicy",
												  "stopPolicy",
												  "repeatPolicy",
												  "localTransform"}) ||
											 Has_DependentEffectProperties(
												 row,
												 {"bindingId",
												  "occurrenceId",
												  "patternId",
												  "stageId",
												  "actionId",
												  "timingBasis",
												  "stageOffsetMs",
												  "effectAssetId",
												  "anchorSlotId",
												  "followPolicy",
												  "stopPolicy",
												  "repeatPolicy",
												  "localTransform",
												  "scalePolicy"}))) ||
							 (!stageClock && (Has_DependentEffectProperties(
												  row,
												  {"bindingId",
												   "occurrenceId",
												   "patternId",
												   "stageId",
												   "actionId",
												   "clipOccurrenceId",
												   "effectAssetId",
												   "anchorSlotId",
												   "followPolicy",
												   "stopPolicy",
												   "repeatPolicy",
												   "sourceStartMs",
												   "sourceEndMs",
												   "localTransform"}) ||
											  Has_DependentEffectProperties(
												  row,
												  {"bindingId",
												   "occurrenceId",
												   "patternId",
												   "stageId",
												   "actionId",
												   "clipOccurrenceId",
												   "effectAssetId",
												   "anchorSlotId",
												   "followPolicy",
												   "stopPolicy",
												   "repeatPolicy",
												   "sourceStartMs",
												   "sourceEndMs",
												   "localTransform",
												   "scalePolicy"})));
		const DATA_JSON_VALUE* const transform = row.Find("localTransform");

		if (!exact || nullptr == transform ||
			!Has_ExactProperties(*transform, {"position", "rotationDegrees", "scale"}) ||
			!Is_FiniteVec3(transform->Find("position")) || !Is_FiniteVec3(transform->Find("rotationDegrees")) ||
			!Is_FiniteVec3(transform->Find("scale")))
		{
			return false;
		}

		const DATA_JSON_VALUE* const timingBasis = row.Find("timingBasis");
		const DATA_JSON_VALUE* const start = row.Find(stageClock ? "stageOffsetMs" : "sourceStartMs");
		const DATA_JSON_VALUE* const end = row.Find(stageClock ? "stageEndMs" : "sourceEndMs");

		if (nullptr == start || !start->Is_Number() || !std::isfinite(start->Get_Number()) ||
			(stageClock &&
			 (nullptr == timingBasis || !timingBasis->Is_String() || "STAGE_CLOCK" != timingBasis->Get_String())) ||
			(!stageClock && nullptr == end) ||
			(nullptr != end && !end->Is_Null() && (!end->Is_Number() || !std::isfinite(end->Get_Number()))))
		{
			return false;
		}

		const DATA_JSON_VALUE* const scalePolicy = row.Find("scalePolicy");

		// 판단 1. scalePolicy의 참조를 얻은 경우에만 멤버 Is_Object에 접근한다.
		if (nullptr != scalePolicy)
		{
			if (!scalePolicy->Is_Object() ||
				(!Has_ExactProperties(*scalePolicy, {"kind"}) &&
				 !Has_ExactProperties(*scalePolicy, {"kind", "worldScale"})) ||
				nullptr == Required(*scalePolicy, "kind", DATA_JSON_TYPE::STRING) ||
				(nullptr != scalePolicy->Find("worldScale") && !Is_FiniteVec3(scalePolicy->Find("worldScale"))))
			{
				return false;
			}
		}

		return true;
	}

	if (DEPENDENT_CUE_KIND::SOUND == kind)
	{
		return Has_ExactProperties(
				   row,
				   {"bindingId",
					"occurrenceId",
					"patternId",
					"stageId",
					"actionId",
					"clipOccurrenceId",
					"soundBank",
					"soundEvent",
					"repeatPolicy",
					"startMs"}) &&
			   nullptr != Required(row, "soundBank", DATA_JSON_TYPE::STRING) &&
			   nullptr != Required(row, "soundEvent", DATA_JSON_TYPE::STRING) &&
			   nullptr != Required(row, "repeatPolicy", DATA_JSON_TYPE::STRING) &&
			   nullptr != Required(row, "startMs", DATA_JSON_TYPE::NUMBER);
	}

	return Has_ExactProperties(
			   row,
			   {"bindingId",
				"occurrenceId",
				"patternId",
				"stageId",
				"actionId",
				"clipOccurrenceId",
				"repeatPolicy",
				"startMs",
				"shake"}) &&
		   nullptr != Required(row, "repeatPolicy", DATA_JSON_TYPE::STRING) &&
		   nullptr != Required(row, "startMs", DATA_JSON_TYPE::NUMBER) &&
		   nullptr != Required(row, "shake", DATA_JSON_TYPE::STRING);
}

// root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "ownerArchetypeId", "cues"도 각 필드 형식에 맞춰 읽는다.
static bool_t Validate_DependentCueOwner(
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& document,
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& baselineDocument,
	const unordered_map<string, f32_t>& clipSourceDurationSecondsByName,
	const unordered_map<string, uint32_t>& stageDurationMsByAction,
	const std::filesystem::path& path,
	const string_view expectedSchema,
	const uint32_t expectedVersion,
	const string_view expectedBossArchetypeId,
	const DEPENDENT_CUE_KIND kind,
	string& outAdmittedSourceBytes,
	string& outStatus)
{
	string text;

	// 판단 1. CDataJson::Parse도 text를 사용하므로 먼저 Read_BinaryText의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_BinaryText(path, text))
	{
		outStatus = "Boss pattern animation dependency source is missing: " + path.string();
		return false;
	}

	DATA_JSON_VALUE root;
	string parseError;

	if (!CDataJson::Parse(text, root, parseError) ||
		!Has_ExactProperties(root, {"schema", "formatVersion", "ownerArchetypeId", "cues"}))
	{
		outStatus = "Boss pattern animation dependency JSON is malformed: " + path.string() + ": " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* const schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* const owner = Required(root, "ownerArchetypeId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const cues = Required(root, "cues", DATA_JSON_TYPE::ARRAY);

	if (nullptr == schema || schema->Get_String() != expectedSchema || nullptr == version ||
		!std::isfinite(version->Get_Number()) || version->Get_Number() != static_cast<double>(expectedVersion) ||
		nullptr == owner || owner->Get_String() != expectedBossArchetypeId || nullptr == cues ||
		cues->Get_Array().empty() || cues->Get_Array().size() > 100000u)
	{
		outStatus = "Boss pattern animation dependency header is invalid: " + path.string();
		return false;
	}

	unordered_set<string> bindingIds;
	unordered_set<string> occurrenceIds;

	// 판단 2. cues->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& row : cues->Get_Array())
	{
		const bool_t stageClock = DEPENDENT_CUE_KIND::EFFECT == kind && nullptr != row.Find("timingBasis");
		const DATA_JSON_VALUE* const bindingId = Required(row, "bindingId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const occurrenceId = Required(row, "occurrenceId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const actionId = Required(row, "actionId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const clipOccurrenceId =
			stageClock ? nullptr : Required(row, "clipOccurrenceId", DATA_JSON_TYPE::STRING);

		// 판단 2-1. bindingIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 판단 2-2. 종속 큐는 바인딩·발생·행동과 스테이지/클립 시계를 함께 식별한다.
		// 요구 필드가 없거나 바인딩/발생 ID가 중복되면 모호한 타임라인을 거절한다.
		if (!Has_DependentCueRowShape(row, kind) || nullptr == bindingId || !Is_StableToken(bindingId->Get_String()) ||
			nullptr == occurrenceId || !Is_StableToken(occurrenceId->Get_String()) || nullptr == actionId ||
			!Is_StableToken(actionId->Get_String()) || (!stageClock && nullptr == clipOccurrenceId) ||
			(nullptr != clipOccurrenceId && !clipOccurrenceId->Get_String().empty() &&
			 !Is_StableToken(clipOccurrenceId->Get_String())) ||
			!bindingIds.insert(bindingId->Get_String()).second ||
			!occurrenceIds.insert(occurrenceId->Get_String()).second)
		{
			outStatus =
				"Boss pattern animation dependency row identity/shape is invalid or duplicated: " + path.string();
			return false;
		}

		const auto binding = std::find_if(
			document.Bindings.begin(),
			document.Bindings.end(),
			[&actionId](const BOSS_PATTERN_ANIMATION_BINDING& candidate)
			{
				return candidate.strActionId == actionId->Get_String();
			});

		if (document.Bindings.end() == binding)
		{
			outStatus = "Boss pattern animation dependency action is missing: " + actionId->Get_String();
			return false;
		}

		const auto baselineBinding = std::find_if(
			baselineDocument.Bindings.begin(),
			baselineDocument.Bindings.end(),
			[&actionId](const BOSS_PATTERN_ANIMATION_BINDING& candidate)
			{
				return candidate.strActionId == actionId->Get_String();
			});

		if (stageClock || clipOccurrenceId->Get_String().empty())
		{
			const DATA_JSON_VALUE* const stopPolicy = row.Find("stopPolicy");
			const DATA_JSON_VALUE* const repeatPolicy = row.Find("repeatPolicy");
			const DATA_JSON_VALUE* const sourceEnd = row.Find(stageClock ? "stageEndMs" : "sourceEndMs");
			const bool_t natural =
				nullptr != stopPolicy && stopPolicy->Is_String() && "natural" == stopPolicy->Get_String();
			const bool_t trimmed =
				stageClock && nullptr != stopPolicy && stopPolicy->Is_String() && "cue_end" == stopPolicy->Get_String();

			// 판단 2-2. repeatPolicy의 멤버 Is_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (DEPENDENT_CUE_KIND::EFFECT != kind || (!natural && !trimmed) || nullptr == repeatPolicy ||
				!repeatPolicy->Is_String() || "once" != repeatPolicy->Get_String() ||
				(natural &&
				 ((nullptr == sourceEnd && !stageClock) || (nullptr != sourceEnd && !sourceEnd->Is_Null()))) ||
				(trimmed && (nullptr == sourceEnd || !sourceEnd->Is_Number())))
			{
				outStatus = "Only a natural or trimmed once Effect stage-clock row may omit clipOccurrenceId: " +
							binding->strActionId;
				return false;
			}

			const auto stageDuration = stageDurationMsByAction.find(binding->strActionId);
			const DATA_JSON_VALUE* const start = row.Find(stageClock ? "stageOffsetMs" : "sourceStartMs");

			// 판단 2-3. 스테이지 시계의 시작값은 유효한 정수 밀리초여야 하고 편집 후 원본 끝까지 해당 행동 구간에 들어가야 한다.
			// 경계를 벗어나면 발생 ID를 알려 편집을 중단한다.
			if (stageDurationMsByAction.end() == stageDuration || nullptr == start || !start->Is_Number() ||
				!std::isfinite(start->Get_Number()) || start->Get_Number() < 0.0 ||
				std::floor(start->Get_Number()) != start->Get_Number() ||
				start->Get_Number() >= static_cast<double>(stageDuration->second) ||
				(trimmed && (!std::isfinite(sourceEnd->Get_Number()) ||
							 std::floor(sourceEnd->Get_Number()) != sourceEnd->Get_Number() ||
							 sourceEnd->Get_Number() <= start->Get_Number() || sourceEnd->Get_Number() > 600000.0)))
			{
				outStatus = "Boss pattern stage-clock Effect is outside its Encounter stage wall: " +
							occurrenceId->Get_String();
				return false;
			}

			continue;
		}

		const bool_t candidateJoinsOccurrence =
			!binding->bSuppressAnimation &&
			binding->Clips.end() != std::find_if(
										binding->Clips.begin(),
										binding->Clips.end(),
										[&clipOccurrenceId](const BOSS_PATTERN_ANIMATION_CLIP& clip)
										{
											return clip.strClipOccurrenceId == clipOccurrenceId->Get_String();
										});
		const bool_t baselineJoinedOccurrence =
			baselineDocument.Bindings.end() != baselineBinding && !baselineBinding->bSuppressAnimation &&
			baselineBinding->Clips.end() != std::find_if(
												baselineBinding->Clips.begin(),
												baselineBinding->Clips.end(),
												[&clipOccurrenceId](const BOSS_PATTERN_ANIMATION_CLIP& clip)
												{
													return clip.strClipOccurrenceId == clipOccurrenceId->Get_String();
												});

		/* A source owner can contain a pre-existing stale identity which this
		   animation transaction does not own. Preserve that exact defect for
		   an unrelated valid edit, but never allow an admitted join to become
		   stale. The owner-specific publisher remains the authority that must
		   repair the original stale row. */
		if (!candidateJoinsOccurrence && baselineJoinedOccurrence)
		{
			outStatus = "Boss pattern animation edit would orphan a dependent cue occurrence: " + binding->strActionId +
						"/" + clipOccurrenceId->Get_String();
			return false;
		}

		// 판단 2-3. baselineDocument.Bindings의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (!candidateJoinsOccurrence ||
			(baselineDocument.Bindings.end() != baselineBinding && *baselineBinding == *binding))
		{
			continue;
		}

		const auto stageDuration = stageDurationMsByAction.find(binding->strActionId);

		if (stageDurationMsByAction.end() == stageDuration)
		{
			outStatus = "Boss pattern animation dependency has no Encounter stage duration: " + binding->strActionId;
			return false;
		}

		vector<ACTION_PRESENTATION_CLIP_TIMING> timings;

		if (!Build_BossPatternTimings(*binding, clipSourceDurationSecondsByName, timings, outStatus))
		{
			return false;
		}

		const auto clip = std::find_if(
			binding->Clips.begin(),
			binding->Clips.end(),
			[&clipOccurrenceId](const BOSS_PATTERN_ANIMATION_CLIP& candidate)
			{
				return candidate.strClipOccurrenceId == clipOccurrenceId->Get_String();
			});
		const size_t clipIndex = static_cast<size_t>(clip - binding->Clips.begin());
		const DATA_JSON_VALUE* const start = row.Find(DEPENDENT_CUE_KIND::EFFECT == kind ? "sourceStartMs" : "startMs");
		const DATA_JSON_VALUE* const repeatPolicy = row.Find("repeatPolicy");

		// 판단 2-4. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 start의 JSON 형식을 먼저 확인한다.
		if (nullptr == start || !start->Is_Number() || !std::isfinite(start->Get_Number()) ||
			start->Get_Number() < 0.0 || start->Get_Number() > static_cast<double>((numeric_limits<uint32_t>::max)()) ||
			nullptr == repeatPolicy || !repeatPolicy->Is_String() || clipIndex >= timings.size())
		{
			outStatus = "Boss pattern animation dependency timing fields are invalid: " + occurrenceId->Get_String();
			return false;
		}

		const f32_t cueSourceSeconds = static_cast<f32_t>(start->Get_Number()) * 0.001f;
		f32_t sourceDurationSeconds = 0.f;
		f32_t wallDurationSeconds = 0.f;
		f32_t cueStartWallSeconds = 0.f;

		// 판단 2-5. 편집한 클립의 원본 끝과 실제 재생 시각을 각각 검증한다.
		// 큐가 원본/스테이지 끝에 걸치거나 반복하지 않는 클립에 매회 큐가 붙으면 편집을 거절한다.
		if (!CActionPresentationTimeline::Resolve_ClipDuration(
				timings[clipIndex],
				sourceDurationSeconds,
				wallDurationSeconds) ||
			cueSourceSeconds >= timings[clipIndex].fSourceStartSeconds + sourceDurationSeconds ||
			!CActionPresentationTimeline::Resolve_CueWallOffset(
				timings,
				clipIndex,
				cueSourceSeconds,
				0u,
				cueStartWallSeconds) ||
			cueStartWallSeconds * 1000.f >= static_cast<f32_t>(stageDuration->second) ||
			("each_loop" == repeatPolicy->Get_String() && !timings[clipIndex].bLoop))
		{
			outStatus =
				"Boss pattern animation edit would move a dependent cue outside its runtime source/stage wall: " +
				occurrenceId->Get_String();
			return false;
		}

		if (DEPENDENT_CUE_KIND::EFFECT == kind)
		{
			const DATA_JSON_VALUE* const end = row.Find("sourceEndMs");

			if (nullptr != end && end->Is_Number())
			{
				const f32_t cueEndSourceSeconds = static_cast<f32_t>(end->Get_Number()) * 0.001f;
				f32_t cueEndWallSeconds = 0.f;

				if (!std::isfinite(end->Get_Number()) || end->Get_Number() <= start->Get_Number() ||
					!CActionPresentationTimeline::Resolve_CueEndWallOffset(
						timings,
						clipIndex,
						cueEndSourceSeconds,
						0u,
						cueEndWallSeconds) ||
					cueEndWallSeconds <= cueStartWallSeconds ||
					(!timings[clipIndex].bLoop &&
					 cueEndWallSeconds * 1000.f > static_cast<f32_t>(stageDuration->second) + 0.01f))
				{
					outStatus =
						"Boss pattern animation edit would move a dependent Effect end outside its runtime source/stage wall: " +
						occurrenceId->Get_String();
					return false;
				}
			}
		}
	}

	outAdmittedSourceBytes = std::move(text);

	return true;
}

// 호출 위치 · CValtanPatternAnimationBindingDocument::Load
// Is_StableToken(animationAssetId) 검사를 통과하지 못한 경우 빈 값을 반환한다. CProjectDataRoot::Resolve의 처리 결과를 호출자가 받는 반환값으로 전달한다.
std::filesystem::path CValtanPatternAnimationBindingDocument::Resolve_Path(const string_view animationAssetId)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableToken(animationAssetId))
	{
		return {};
	}

	const string asset{animationAssetId};

	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation/Authored") / std::filesystem::path(asset) /
		std::filesystem::path(asset + ".patternbindings.json"));
}

// 호출 위치 · Load_BossPatternBindingsFromPath
// root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "bossArchetypeId", "bindings"도 각 필드 형식에 맞춰 읽는다.
bool_t CValtanPatternAnimationBindingDocument::Parse_Text(
	const string_view text, BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& outDocument, string& outStatus)
{
	constexpr string_view BOSS_DOCUMENT_SCHEMA = "lostark.valtan-pattern-bindings";
	constexpr size_t MAX_BOSS_PATTERN_BINDINGS = 512u;

	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) ||
		!Has_ExactProperties(root, {"schema", "formatVersion", "bossArchetypeId", "bindings"}))
	{
		outStatus = "Boss pattern binding JSON is malformed: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* boss = Required(root, "bossArchetypeId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* bindings = Required(root, "bindings", DATA_JSON_TYPE::ARRAY);
	uint32_t formatVersion = 0u;

	// 판단 2. version의 JSON 태그를 검사한 뒤 Get_Number로 값을 읽는다.
	if (nullptr != version && version->Is_Number())
	{
		const double number = version->Get_Number();

		if (std::isfinite(number) && std::floor(number) == number &&
			(number == 1.0 || number == 2.0 || number == 3.0 || number == 4.0 || number == 5.0))
		{
			formatVersion = static_cast<uint32_t>(number);
		}
	}

	if (nullptr == schema || schema->Get_String() != BOSS_DOCUMENT_SCHEMA || 0u == formatVersion || nullptr == boss ||
		!Is_StableToken(boss->Get_String()) || nullptr == bindings || bindings->Get_Array().empty() ||
		bindings->Get_Array().size() > MAX_BOSS_PATTERN_BINDINGS)
	{
		outStatus = "Boss pattern binding header is invalid.";
		return false;
	}

	constexpr size_t MAX_BOSS_PATTERN_CHAIN_CLIPS = MAX_BOSS_PATTERN_ANIMATION_CLIPS;
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT staged;
	staged.iFormatVersion = formatVersion;
	staged.strBossArchetypeId = boss->Get_String();

	// 판단 3. bindings->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : bindings->Get_Array())
	{
		const bool isLegacy = 1u == formatVersion;
		const bool supportsPlaybackMode = formatVersion >= 3u;
		const bool supportsBodyVisibility = formatVersion >= 4u;
		const bool hasPlaybackMode = nullptr != value.Find("playbackMode");
		const bool hasBodyVisibility = nullptr != value.Find("bodyVisibility");
		bool fieldsValid = value.Is_Object();

		if (fieldsValid)
		{
			for (const auto& [name, field] : value.Get_Object())
			{
				const bool allowed =
					name == "actionId" || (isLegacy ? name == "clip" : name == "clips") ||
					(supportsPlaybackMode && name == "playbackMode") ||
					(supportsBodyVisibility && name == "bodyVisibility") ||
					(formatVersion >= 5u &&
					 (name == "sceneProfileOccurrences" || name == "lightOccurrences" || name == "cameraInvocations"));

				if (!allowed)
				{
					fieldsValid = false;
				}
			}
		}

		if (!fieldsValid || !value.Find("actionId") || !value.Find(isLegacy ? "clip" : "clips"))
		{
			outStatus = "Boss pattern binding row has an unexpected field set.";
			return false;
		}

		const DATA_JSON_VALUE* actionId = Required(value, "actionId", DATA_JSON_TYPE::STRING);

		// 판단 3-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (nullptr == actionId || !Is_StableToken(actionId->Get_String()))
		{
			outStatus = "Boss pattern binding row is invalid.";
			return false;
		}

		BOSS_PATTERN_ANIMATION_BINDING stagedBinding;
		stagedBinding.strActionId = actionId->Get_String();

		if (!Parse_BossStageEnvironment(
				value,
				stagedBinding.SceneProfileOccurrences,
				stagedBinding.LightOccurrences,
				outStatus))
		{
			return false;
		}

		if (const auto* cameras = value.Find("cameraInvocations"))
		{
			// 판단 3-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 cameras의 JSON 형식을 먼저 확인한다.
			if (!cameras->Is_Array() || cameras->Get_Array().size() > 128u)
			{
				outStatus = "Camera invocation list is invalid.";
				return false;
			}

			stagedBinding.bHasCameraInvocations = true;
			unordered_set<string> ids;

			// 판단 3-3. stagedBinding.CameraInvocations에 넣을 값은 cameras->Get_Array()의 각 항목에서 가져온다.
			for (const auto& camera : cameras->Get_Array())
			{
				BOSS_STAGE_CAMERA_SAMPLE row;
				const auto* id = Required(camera, "cameraInvocationId", DATA_JSON_TYPE::STRING);
				const auto* cue = Required(camera, "cameraCueId", DATA_JSON_TYPE::STRING);
				const auto* trigger = Required(camera, "trigger", DATA_JSON_TYPE::STRING);
				const auto* policy = Required(camera, "durationPolicy", DATA_JSON_TYPE::STRING);
				const auto* start = Required(camera, "startOffsetMs", DATA_JSON_TYPE::NUMBER);
				const auto* duration = Required(camera, "durationMs", DATA_JSON_TYPE::NUMBER);

				// 판단 3-3-1. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!Has_ExactProperties(
						camera,
						{"cameraInvocationId",
						 "cameraCueId",
						 "trigger",
						 "durationPolicy",
						 "startOffsetMs",
						 "durationMs"}) ||
					!id || !cue || !trigger || !policy || !start || !duration || !Is_StableToken(id->Get_String()) ||
					!Is_StableToken(cue->Get_String()) || !ids.insert(id->Get_String()).second ||
					trigger->Get_String() != "ENTER" || policy->Get_String() != "EXPLICIT" ||
					!Try_ParseSourceMs(*start, row.iStartMs) || !Try_ParseSourceMs(*duration, row.iDurationMs) ||
					!row.iDurationMs)
				{
					outStatus = "Camera invocation is invalid.";
					return false;
				}

				row.strOccurrenceId = id->Get_String();
				row.strCueId = cue->Get_String();
				stagedBinding.CameraInvocations.push_back(std::move(row));
			}
		}

		if (hasBodyVisibility)
		{
			const DATA_JSON_VALUE* bodyVisibility = value.Find("bodyVisibility");

			// 판단 3-4. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (nullptr == bodyVisibility || !bodyVisibility->Is_Object() ||
				!Has_ExactProperties(*bodyVisibility, {"hiddenFromMs", "hiddenToMs"}) ||
				!Try_ParseSourceMs(*bodyVisibility->Find("hiddenFromMs"), stagedBinding.iBodyHiddenFromMs) ||
				!Try_ParseSourceMs(*bodyVisibility->Find("hiddenToMs"), stagedBinding.iBodyHiddenToMs) ||
				stagedBinding.iBodyHiddenFromMs >= stagedBinding.iBodyHiddenToMs)
			{
				outStatus = "Boss pattern body visibility window is invalid.";
				return false;
			}

			stagedBinding.bHasBodyHiddenWindow = true;
		}

		if (isLegacy)
		{
			const DATA_JSON_VALUE* clip = value.Find("clip");
			vector<string> legacyChain;

			if (nullptr != clip && clip->Is_String())
			{
				legacyChain.push_back(clip->Get_String());
			}
			else if (nullptr != clip && clip->Is_Array())
			{
				for (const DATA_JSON_VALUE& element : clip->Get_Array())
				{
					if (!element.Is_String() || !Is_StableToken(element.Get_String()))
					{
						outStatus = "Boss pattern binding chain clip is invalid.";
						return false;
					}

					legacyChain.push_back(element.Get_String());
				}
			}

			if (legacyChain.empty() || legacyChain.size() > MAX_BOSS_PATTERN_CHAIN_CLIPS)
			{
				outStatus = "Boss pattern binding row is invalid.";
				return false;
			}

			stagedBinding.Clips.reserve(legacyChain.size());

			for (size_t clipIndex = 0u; clipIndex < legacyChain.size(); ++clipIndex)
			{
				BOSS_PATTERN_ANIMATION_CLIP stagedClip;
				stagedClip.strClipOccurrenceId = Build_LegacyBossClipOccurrenceId(stagedBinding.strActionId, clipIndex);
				stagedClip.strClipName = std::move(legacyChain[clipIndex]);
				stagedClip.strMappingBasis = "LEGACY_V1_MIGRATION";
				stagedClip.bLoop = clipIndex + 1u == legacyChain.size();

				if (!Is_StableToken(stagedClip.strClipOccurrenceId) || !Is_StableToken(stagedClip.strClipName))
				{
					outStatus = "Boss pattern legacy clip migration is invalid.";
					return false;
				}

				stagedBinding.Clips.push_back(std::move(stagedClip));
			}
		}
		else
		{
			const DATA_JSON_VALUE* playbackMode = value.Find("playbackMode");

			// 판단 3-5. playbackMode의 참조를 얻은 경우에만 멤버 Is_String에 접근한다.
			if (nullptr != playbackMode)
			{
				// 판단 3-5-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 playbackMode의 JSON 형식을 먼저 확인한다.
				if (!playbackMode->Is_String())
				{
					outStatus = "Boss pattern binding playback mode is invalid.";
					return false;
				}

				if ("NONE" == playbackMode->Get_String())
				{
					stagedBinding.bSuppressAnimation = true;
				}
				else if ("CLIP_SEQUENCE" != playbackMode->Get_String())
				{
					outStatus = "Boss pattern binding playback mode is unsupported.";
					return false;
				}
			}

			const DATA_JSON_VALUE* clips = Required(value, "clips", DATA_JSON_TYPE::ARRAY);

			// 판단 3-6. clips의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == clips ||
				(stagedBinding.bSuppressAnimation
					 ? !clips->Get_Array().empty()
					 : (clips->Get_Array().empty() || clips->Get_Array().size() > MAX_BOSS_PATTERN_CHAIN_CLIPS)))
			{
				outStatus = stagedBinding.bSuppressAnimation
								? "Boss pattern NONE binding must have an empty clip chain."
								: "Boss pattern binding v2 clip chain is invalid.";
				return false;
			}

			stagedBinding.Clips.reserve(clips->Get_Array().size());

			for (const DATA_JSON_VALUE& clipValue : clips->Get_Array())
			{
				if (!Has_ExactProperties(
						clipValue,
						{"clipOccurrenceId", "clip", "mappingBasis", "sourceStartMs", "playMs", "playRate", "loop"}))
				{
					outStatus = "Boss pattern binding v2 clip has unexpected properties.";
					return false;
				}

				const DATA_JSON_VALUE* occurrenceId = Required(clipValue, "clipOccurrenceId", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* clipName = Required(clipValue, "clip", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* mappingBasis = Required(clipValue, "mappingBasis", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* playRate = Required(clipValue, "playRate", DATA_JSON_TYPE::NUMBER);
				const DATA_JSON_VALUE* loop = Required(clipValue, "loop", DATA_JSON_TYPE::BOOLEAN);
				BOSS_PATTERN_ANIMATION_CLIP stagedClip;

				// 판단 3-7. 클립 발생 ID·이름·매핑 근거·재생률·루프 여부와 원본 시작/재생 밀리초를 읽는다.
				// 하나라도 해석할 수 없으면 v2 바인딩 후보를 거절한다.
				if (nullptr == occurrenceId || !Is_StableToken(occurrenceId->Get_String()) || nullptr == clipName ||
					!Is_StableToken(clipName->Get_String()) || nullptr == mappingBasis ||
					!Is_StableToken(mappingBasis->Get_String()) || nullptr == playRate ||
					!Try_ParsePlayRate(*playRate, stagedClip.fPlayRate) || nullptr == loop ||
					!Try_ParseSourceMs(*clipValue.Find("sourceStartMs"), stagedClip.iSourceStartMs) ||
					!Try_ParseSourceMs(*clipValue.Find("playMs"), stagedClip.iPlayMs))
				{
					outStatus = "Boss pattern binding v2 clip is invalid.";
					return false;
				}

				stagedClip.strClipOccurrenceId = occurrenceId->Get_String();
				stagedClip.strClipName = clipName->Get_String();
				stagedClip.strMappingBasis = mappingBasis->Get_String();
				stagedClip.bLoop = loop->Get_Boolean();
				stagedBinding.Clips.push_back(std::move(stagedClip));
			}
		}

		staged.Bindings.push_back(std::move(stagedBinding));
	}

	outDocument = std::move(staged);
	outStatus = "Parsed boss pattern animation bindings.";

	return true;
}

// 호출 위치 · Load_BossPatternBindingsFromPath
// 해당 검증에서 처리를 중단할 때 outStatus에 “Boss pattern binding owner does not match the target boss.”를 기록하고 해당 요청을 종료한다.
bool_t CValtanPatternAnimationBindingDocument::Validate(
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& document,
	const string_view expectedBossArchetypeId,
	const vector<string>& availableClips,
	string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableToken(expectedBossArchetypeId) || document.strBossArchetypeId != expectedBossArchetypeId ||
		(document.iFormatVersion != 1u && document.iFormatVersion != 2u && document.iFormatVersion != 3u &&
		 document.iFormatVersion != 4u && document.iFormatVersion != 5u) ||
		document.Bindings.empty() || document.Bindings.size() > 512u)
	{
		outStatus = "Boss pattern binding owner does not match the target boss.";
		return false;
	}

	unordered_set<string> claimedActions;
	unordered_set<string> claimedOccurrences;

	for (const BOSS_PATTERN_ANIMATION_BINDING& binding : document.Bindings)
	{
		const bool_t bValidPlaybackContract =
			binding.bSuppressAnimation
				? (document.iFormatVersion >= 3u && binding.Clips.empty())
				: (!binding.Clips.empty() && binding.Clips.size() <= MAX_BOSS_PATTERN_ANIMATION_CLIPS);
		const bool_t bValidBodyVisibilityContract =
			binding.bHasBodyHiddenWindow
				? (document.iFormatVersion >= 4u && binding.iBodyHiddenFromMs < binding.iBodyHiddenToMs)
				: (0u == binding.iBodyHiddenFromMs && 0u == binding.iBodyHiddenToMs);

		// 판단 2. claimedActions의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_StableToken(binding.strActionId) || !bValidPlaybackContract || !bValidBodyVisibilityContract ||
			!claimedActions.insert(binding.strActionId).second)
		{
			outStatus = "Boss pattern binding has a duplicate action or invalid playback contract.";
			return false;
		}

		for (size_t clipIndex = 0u; clipIndex < binding.Clips.size(); ++clipIndex)
		{
			const BOSS_PATTERN_ANIMATION_CLIP& clip = binding.Clips[clipIndex];
			const bool isLegacy = 1u == document.iFormatVersion;

			// 판단 3. clip.fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			// 판단 3-1. 한 클립 발생은 중복 없이 실제 모델의 클립 하나를 가리켜야 한다.
			// 이전 버전의 매핑 표식, 시간/속도·루프 위치·재생 상한을 함께 확인해 지원되는 구간만 허용한다.
			if (!Is_StableToken(clip.strClipOccurrenceId) ||
				!claimedOccurrences.insert(clip.strClipOccurrenceId).second || !Is_StableToken(clip.strClipName) ||
				(isLegacy ? clip.strMappingBasis != "LEGACY_V1_MIGRATION"
						  : !Is_BossMappingBasis(clip.strMappingBasis)) ||
				(isLegacy && (0u != clip.iSourceStartMs || 0u != clip.iPlayMs || 1.f != clip.fPlayRate ||
							  clip.bLoop != (clipIndex + 1u == binding.Clips.size()))) ||
				clip.iSourceStartMs > MAX_CLIP_PLAY_MS || clip.iPlayMs > MAX_CLIP_PLAY_MS ||
				!std::isfinite(clip.fPlayRate) || clip.fPlayRate < 0.05f || clip.fPlayRate > 16.f ||
				(clip.bLoop && clipIndex + 1u != binding.Clips.size()) ||
				availableClips.end() == std::find(availableClips.begin(), availableClips.end(), clip.strClipName))
			{
				outStatus = "Boss pattern binding has an invalid occurrence, timing, loop, or model clip.";
				return false;
			}
		}
	}

	outStatus = "Validated " + std::to_string(document.Bindings.size()) + " boss pattern animation binding(s).";

	return true;
}

// 필수 행동 ID 목록의 크기는 1~512개여야 한다. 각 필수 ID를 보스 패턴 바인딩에서 확인하고 누락 시 상태와 실패를 돌려준다.
bool_t CValtanPatternAnimationBindingDocument::Validate_RequiredActions(
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& document, const vector<string>& requiredActionIds, string& outStatus)
{
	if (requiredActionIds.empty() || requiredActionIds.size() > 512u)
	{
		outStatus = "Boss pattern required-action contract is empty or oversized.";
		return false;
	}

	unordered_set<string> boundActions;

	for (const BOSS_PATTERN_ANIMATION_BINDING& binding : document.Bindings)
	{
		// 판단 1. boundActions의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_StableToken(binding.strActionId) || !boundActions.insert(binding.strActionId).second)
		{
			outStatus = "Boss pattern required-action contract found a duplicate binding.";
			return false;
		}
	}

	unordered_set<string> requiredActions;

	for (const string& actionId : requiredActionIds)
	{
		if (!Is_StableToken(actionId) || !requiredActions.insert(actionId).second || !boundActions.contains(actionId))
		{
			outStatus = "Boss pattern binding is missing or repeats a required action.";
			return false;
		}
	}

	outStatus = "Validated " + std::to_string(requiredActions.size()) + " required boss pattern action binding(s).";

	return true;
}

// 호출 위치 · CAnimation_Tool::Load_ValtanAnimationBindingDraft(Animation_Tool_ValtanPlayback.cpp)
// path, expectedBossArchetypeId, availableClips를 Load_BossPatternBindingsFromPath에 넘긴다.
bool_t CValtanPatternAnimationBindingDocument::Load(
	const string_view animationAssetId,
	const string_view expectedBossArchetypeId,
	const vector<string>& availableClips,
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& outDocument,
	string& outStatus)
{
	const std::filesystem::path path = Resolve_Path(animationAssetId);

	return Load_BossPatternBindingsFromPath(path, expectedBossArchetypeId, availableClips, outDocument, outStatus);
}

// 에셋 ID로 저작 원본 경로를 찾고 보스 원형·클립을 검증해 읽는다. 성공 시 문서와 외부 수정 대조용 원본 바이트를 함께 반환한다.
bool_t CValtanPatternAnimationBindingDocument::Load_ForAuthoring(
	const string_view animationAssetId,
	const string_view expectedBossArchetypeId,
	const vector<string>& availableClips,
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& outDocument,
	string& outBaselineSourceBytes,
	string& outStatus)
{
	const std::filesystem::path path = Resolve_Path(animationAssetId);

	return Load_BossPatternBindingsFromPath(
		path,
		expectedBossArchetypeId,
		availableClips,
		outDocument,
		outStatus,
		&outBaselineSourceBytes);
}

// 개별 바인딩 파일 저장을 거부하고 통합 저작 리비전 경로를 상태에 안내한다. 이 진입점은 항상 false다.
// 검증 코드 호출 위치 · VerifyContract(ValtanPatternAnimationBindingDocumentContractTests.cpp).
bool_t CValtanPatternAnimationBindingDocument::Save_Atomic(
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& document,
	const string_view animationAssetId,
	const string_view expectedBossArchetypeId,
	const vector<string>& availableClips,
	const unordered_map<string, f32_t>& clipSourceDurationSecondsByName,
	const string_view expectedBaselineSourceBytes,
	string& outCommittedSourceBytes,
	string& outStatus)
{
	/* This file is a generated Product. Keeping the legacy function as a hard
	   rejection lets old binary/test callers fail safely while all writable
	   rows move through Valtan.presentation.json -> immutable authoring revision
	   -> projector. No validation or temporary write may precede this guard. */
	(void)document;
	(void)animationAssetId;
	(void)expectedBossArchetypeId;
	(void)availableClips;
	(void)clipSourceDurationSecondsByName;
	(void)expectedBaselineSourceBytes;
	outCommittedSourceBytes.clear();
	outStatus =
		"Valtan.patternbindings.json is a read-only generated Product; edit Data/Valtan/Valtan.presentation.json through the joined authoring revision pipeline.";

	return false;
}

bool Parse_BossStageEnvironment(
	const DATA_JSON_VALUE& value,
	vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE>& scenes,
	vector<BOSS_STAGE_LIGHT_OCCURRENCE>& lights,
	string& status,
	uint32_t durationMs)
{
	vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE> stagedScenes;
	vector<BOSS_STAGE_LIGHT_OCCURRENCE> stagedLights;
	unordered_set<string> identities;
	const auto stringField = [](const DATA_JSON_VALUE& row, const char* key, string& out)
	{
		const auto* field = Required(row, key, DATA_JSON_TYPE::STRING);

		// 판단 1. field의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!field || !Is_StableToken(field->Get_String()))
		{
			return false;
		}

		out = field->Get_String();
		return true;
	};
	const auto integerField = [](const DATA_JSON_VALUE& row, const char* key, uint32_t& out)
	{
		const auto* field = Required(row, key, DATA_JSON_TYPE::NUMBER);

		if (!field || !std::isfinite(field->Get_Number()) || field->Get_Number() < 0.0 ||
			field->Get_Number() > 3600000.0 || std::floor(field->Get_Number()) != field->Get_Number())
		{
			return false;
		}

		out = static_cast<uint32_t>(field->Get_Number());
		return true;
	};
	const auto clock = [&](const DATA_JSON_VALUE& row, auto& out)
	{
		return stringField(row, "occurrenceId", out.strOccurrenceId) && identities.insert(out.strOccurrenceId).second &&
			   integerField(row, "startMs", out.iStartMs) && integerField(row, "durationMs", out.iDurationMs) &&
			   out.iDurationMs > 0u && uint64_t(out.iStartMs) + out.iDurationMs <= durationMs;
	};
	const auto vectorField = [](const DATA_JSON_VALUE& row, const char* key, auto& out)
	{
		const auto* field = Required(row, key, DATA_JSON_TYPE::ARRAY);

		if (!field || field->Get_Array().size() != 3u)
		{
			return false;
		}

		for (size_t axis = 0; axis < 3u; ++axis)
		{
			const auto& component = field->Get_Array()[axis];

			// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 component의 JSON 형식을 먼저 확인한다.
			if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
				std::abs(component.Get_Number()) > 100000.0)
			{
				return false;
			}

			out[axis] = static_cast<float>(component.Get_Number());
		}

		return true;
	};

	for (const char* key : {"sceneProfileOccurrences", "lightOccurrences"})
	{
		const auto* rows = value.Find(key);

		// 판단 3. rows의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!rows)
		{
			continue;
		}

		if (!rows->Is_Array() || rows->Get_Array().size() > 128u)
		{
			status = "Stage environment occurrence list is invalid.";
			return false;
		}

		// 판단 4. stagedScenes에 넣을 값은 rows->Get_Array()의 각 항목에서 가져온다.
		for (const auto& row : rows->Get_Array())
		{
			if (string_view(key) == "sceneProfileOccurrences")
			{
				BOSS_STAGE_SCENE_PROFILE_OCCURRENCE scene;

				if (!Has_ExactProperties(row, {"occurrenceId", "profileId", "startMs", "durationMs"}) ||
					!clock(row, scene) || !stringField(row, "profileId", scene.strProfileId))
				{
					status = "Stage Scene Profile occurrence is invalid.";
					return false;
				}

				for (const auto& previous : stagedScenes)
				{
					if (scene.iStartMs < previous.iStartMs + previous.iDurationMs &&
						previous.iStartMs < scene.iStartMs + scene.iDurationMs)
					{
						status = "Stage Scene Profile occurrences overlap.";
						return false;
					}
				}

				stagedScenes.push_back(std::move(scene));
			}
			else
			{
				BOSS_STAGE_LIGHT_OCCURRENCE light;
				const auto* brightness = Required(row, "brightnessMultiplier", DATA_JSON_TYPE::NUMBER);
				const auto* follow = Required(row, "followBoss", DATA_JSON_TYPE::BOOLEAN);

				// 판단 4-1. follow의 멤버 Get_Boolean에 접근하기 전에 참조할 대상이 있는지 확인한다.
				// 판단 4-2. 스테이지 조명은 지정된 속성만 가지며 MAP 부착과 follow 선택이 양립해야 한다.
				// 페이드·위치·회전·밝기값을 읽은 후에만 해당 발생의 표시 상태를 만든다.
				if (!Has_ExactProperties(
						row,
						{"occurrenceId",
						 "lightResourceId",
						 "startMs",
						 "durationMs",
						 "anchorKind",
						 "followBoss",
						 "position",
						 "rotationDegrees",
						 "brightnessMultiplier",
						 "fadeInMs",
						 "fadeOutMs"}) ||
					!clock(row, light) || !stringField(row, "lightResourceId", light.strLightResourceId) ||
					!stringField(row, "anchorKind", light.strAnchorKind) || !follow ||
					(light.strAnchorKind != "BOSS" && light.strAnchorKind != "MAP") ||
					(light.strAnchorKind == "MAP" && follow->Get_Boolean()) ||
					!integerField(row, "fadeInMs", light.iFadeInMs) ||
					!integerField(row, "fadeOutMs", light.iFadeOutMs) ||
					uint64_t(light.iFadeInMs) + light.iFadeOutMs > light.iDurationMs ||
					!vectorField(row, "position", light.Position) ||
					!vectorField(row, "rotationDegrees", light.RotationDegrees) || !brightness ||
					!std::isfinite(brightness->Get_Number()) || brightness->Get_Number() < 0.0 ||
					brightness->Get_Number() > 1000.0)
				{
					status = "Stage Light occurrence is invalid.";
					return false;
				}

				light.bFollowBoss = follow->Get_Boolean();
				light.fBrightnessMultiplier = static_cast<float>(brightness->Get_Number());
				stagedLights.push_back(std::move(light));
			}
		}
	}

	scenes = std::move(stagedScenes);
	lights = std::move(stagedLights);

	return true;
}

// 출력 문서에 sceneProfileOccurrences, occurrenceId, profileId 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
string Serialize_BossStageEnvironment(
	const vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE>& scenes, const vector<BOSS_STAGE_LIGHT_OCCURRENCE>& lights)
{
	ostringstream out;
	out << std::setprecision(numeric_limits<f32_t>::max_digits10);

	const auto quote = [](const string& text)
	{
		return "\"" + CDataJson::Escape(text) + "\"";
	};

	out << "{\"sceneProfileOccurrences\":[";

	for (size_t i = 0; i < scenes.size(); ++i)
	{
		const auto& row = scenes[i];

		if (i)
		{
			out << ',';
		}

		out << "{\"occurrenceId\":" << quote(row.strOccurrenceId) << ",\"profileId\":" << quote(row.strProfileId)
			<< ",\"startMs\":" << row.iStartMs << ",\"durationMs\":" << row.iDurationMs << '}';
	}

	out << "],\"lightOccurrences\":[";

	for (size_t i = 0; i < lights.size(); ++i)
	{
		const auto& row = lights[i];

		if (i)
		{
			out << ',';
		}

		out << "{\"occurrenceId\":" << quote(row.strOccurrenceId)
			<< ",\"lightResourceId\":" << quote(row.strLightResourceId) << ",\"startMs\":" << row.iStartMs
			<< ",\"durationMs\":" << row.iDurationMs << ",\"anchorKind\":" << quote(row.strAnchorKind)
			<< ",\"followBoss\":" << (row.bFollowBoss ? "true" : "false") << ",\"position\":[" << row.Position[0] << ','
			<< row.Position[1] << ',' << row.Position[2] << "],\"rotationDegrees\":[" << row.RotationDegrees[0] << ','
			<< row.RotationDegrees[1] << ',' << row.RotationDegrees[2]
			<< "],\"brightnessMultiplier\":" << row.fBrightnessMultiplier << ",\"fadeInMs\":" << row.iFadeInMs
			<< ",\"fadeOutMs\":" << row.iFadeOutMs << '}';
	}

	out << "]}";

	return out.str();
}
NS_END
