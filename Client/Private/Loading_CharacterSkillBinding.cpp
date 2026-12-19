#include "Loading_CharacterSkillBinding.h"
#include "Client_StdDefines.h"
#include "Loading_CommonAnimationJson.h"
#include "ProjectDataRoot.h"
#include "Network/PacketType.h"
#include <cstdio>
#include <io.h>

using namespace LostArk::Shared;

NS_BEGIN(Client)
using namespace AnimationBindingJson;
using LostArk::Shared::SKILL_ID;
using LostArk::Shared::INVALID_SKILL_ID;

constexpr string_view DOCUMENT_SCHEMA = "lostark.animation-skill-bindings";
constexpr double DOCUMENT_VERSION = 3.0;
constexpr size_t MAX_BINDINGS = 64u;
constexpr size_t MAX_CLIPS_PER_BINDING = 16u;

// 호출 위치 · CAnimationSkillBindingDocument::Parse_Text
// "LANCE_MASTER" == value 조건이 맞는 경우 CHARACTER_CLASS_ID::LANCE_MASTER를 반환한다.
static CHARACTER_CLASS_ID Parse_CharacterClass(const string_view value)
{
	if ("LANCE_MASTER" == value)
	{
		return CHARACTER_CLASS_ID::LANCE_MASTER;
	}

	if ("GUNSLINGER" == value)
	{
		return CHARACTER_CLASS_ID::GUNSLINGER;
	}

	if ("SLAYER" == value)
	{
		return CHARACTER_CLASS_ID::SLAYER;
	}

	if ("ARTIST" == value)
	{
		return CHARACTER_CLASS_ID::ARTIST;
	}

	if ("DIMENSIONMASTER" == value)
	{
		return CHARACTER_CLASS_ID::DIMENSIONMASTER;
	}

	if ("WARLORD" == value)
	{
		return CHARACTER_CLASS_ID::WARLORD;
	}

	if ("GUARDIANKNIGHT" == value)
	{
		return CHARACTER_CLASS_ID::GUARDIANKNIGHT;
	}

	return CHARACTER_CLASS_ID::END;
}

// 호출 위치 · Serialize (value에 document.eCharacterClass 전달)
// value의 CHARACTER_CLASS_ID::LANCE_MASTER 분기는 "LANCE_MASTER"로 대응한다. 별도 분기가 없는 값은 nullptr를 반환한다.
static const char* CharacterClass_Name(const CHARACTER_CLASS_ID value)
{
	switch (value)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "LANCE_MASTER";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "GUNSLINGER";
	case CHARACTER_CLASS_ID::SLAYER:
		return "SLAYER";
	case CHARACTER_CLASS_ID::ARTIST:
		return "ARTIST";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "DIMENSIONMASTER";
	case CHARACTER_CLASS_ID::WARLORD:
		return "WARLORD";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "GUARDIANKNIGHT";
	default:
		return nullptr;
	}
}

// 호출 위치 · CAnimationSkillBindingDocument::Parse_Text (outSkillId에 binding.iSkillId 전달)
// value가 JSON 숫자가 아닌 경우 false를 반환한다. 입력 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 outSkillId에 기록한다.
static bool Try_ParseSkillId(const DATA_JSON_VALUE& value, SKILL_ID& outSkillId)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number())
	{
		return false;
	}

	const double number = value.Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number <= 0.0 || number > static_cast<double>((numeric_limits<SKILL_ID>::max)()) ||
		std::floor(number) != number)
	{
		return false;
	}

	outSkillId = static_cast<SKILL_ID>(number);

	return INVALID_SKILL_ID != outSkillId;
}

// 호출 위치 · CAnimationSkillBindingDocument::Parse_Text
// 입력 JSON 값을 객체 형식으로 읽는다.
static bool Has_OnlyKnownProperties(const DATA_JSON_VALUE& object, const initializer_list<string_view> names)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 object의 JSON 형식을 먼저 확인한다.
	if (!object.Is_Object() || object.Get_Object().empty())
	{
		return false;
	}

	// 판단 2. object.Get_Object()의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& property : object.Get_Object())
	{
		if (names.end() == std::find(names.begin(), names.end(), string_view(property.first)))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CAnimationSkillBindingDocument::Parse_Text (outPlayMs에 stagedClip.iPlayMs 전달)
// value가 JSON 숫자가 아닌 경우 false를 반환한다. 입력 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 outPlayMs에 기록한다.
static bool Try_ParsePlayMs(const DATA_JSON_VALUE& value, uint32_t& outPlayMs)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number())
	{
		return false;
	}

	const double number = value.Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number <= 0.0 || number > static_cast<double>(MAX_CLIP_PLAY_MS) ||
		std::floor(number) != number)
	{
		return false;
	}

	outPlayMs = static_cast<uint32_t>(number);

	return true;
}

// 호출 위치 · Serialize
// 출력 문서에 clip, clipOccurrenceId, sourceStartMs 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
static void Serialize_Clip(ostringstream& output, const ANIMATION_SKILL_CLIP& clip)
{
	if (0u == clip.iPlayMs && 1.f == clip.fPlayRate && 0u == clip.iSourceStartMs && clip.strClipOccurrenceId.empty() &&
		!clip.isHoldPose)
	{
		output << '"' << CDataJson::Escape(clip.strClipName) << '"';
		return;
	}

	output << "{ \"clip\": \"" << CDataJson::Escape(clip.strClipName) << '"';

	if (!clip.strClipOccurrenceId.empty())
	{
		output << ", \"clipOccurrenceId\": \"" << CDataJson::Escape(clip.strClipOccurrenceId) << '"';
	}

	if (0u != clip.iSourceStartMs)
	{
		output << ", \"sourceStartMs\": " << clip.iSourceStartMs;
	}

	if (0u != clip.iPlayMs)
	{
		output << ", \"playMs\": " << clip.iPlayMs;
	}

	if (1.f != clip.fPlayRate)
	{
		output << ", \"playRate\": " << clip.fPlayRate;
	}

	if (clip.isHoldPose)
	{
		output << ", \"holdLastPose\": true";
	}

	output << " }";
}

// 대표 호출 위치 · CAnimationSkillBindingDocument::Save_Atomic (반환값을 serialized에 저장)
// 출력 문서에 schema, formatVersion, animationAssetId 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
static string Serialize(const ANIMATION_SKILL_BINDING_DOCUMENT& document)
{
	ostringstream output;
	// 판단 1. 스킬 클립의 시작·종료와 배속 같은 float 값이 저장 뒤에도 같은 값으로 읽히도록 max_digits10 정밀도로 쓴다. 짧은 단계의 타이밍이 재저장할 때마다 바뀌지 않게 한다.
	output << std::setprecision(numeric_limits<f32_t>::max_digits10);
	output << "{\n"
		   << "  \"schema\": \"" << DOCUMENT_SCHEMA << "\",\n"
		   << "  \"formatVersion\": 3,\n"
		   << "  \"animationAssetId\": \"" << CDataJson::Escape(document.strAnimationAssetId) << "\",\n"
		   << "  \"characterClass\": \"" << CharacterClass_Name(document.eCharacterClass) << "\",\n"
		   << "  \"bindings\": [\n";

	for (size_t bindingIndex = 0; bindingIndex < document.Bindings.size(); ++bindingIndex)
	{
		const ANIMATION_SKILL_BINDING& binding = document.Bindings[bindingIndex];
		const bool_t isNested = 1u != binding.Stages.size();
		output << "    {\n"
			   << "      \"skillId\": " << binding.iSkillId << ",\n"
			   << "      \"clips\": [";

		for (size_t stageIndex = 0; stageIndex < binding.Stages.size(); ++stageIndex)
		{
			if (stageIndex > 0u)
			{
				output << ", ";
			}

			const ANIMATION_SKILL_STAGE& stage = binding.Stages[stageIndex];

			if (isNested)
			{
				output << '[';
			}

			for (size_t clipIndex = 0; clipIndex < stage.Clips.size(); ++clipIndex)
			{
				if (clipIndex > 0u)
				{
					output << ", ";
				}

				Serialize_Clip(output, stage.Clips[clipIndex]);
			}

			if (isNested)
			{
				output << ']';
			}
		}

		output << "]\n    }" << (bindingIndex + 1u < document.Bindings.size() ? "," : "") << "\n";
	}

	output << "  ]\n}\n";

	return output.str();
}

// 호출 위치 · CAnimationSkillBindingDocument::Save_Atomic
// strAnimationAssetId, eCharacterClass, iSkillId, Stages 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool Documents_AreEqual(
	const ANIMATION_SKILL_BINDING_DOCUMENT& left, const ANIMATION_SKILL_BINDING_DOCUMENT& right)
{
	if (left.strAnimationAssetId != right.strAnimationAssetId || left.eCharacterClass != right.eCharacterClass ||
		left.Bindings.size() != right.Bindings.size())
	{
		return false;
	}

	for (size_t index = 0; index < left.Bindings.size(); ++index)
	{
		const ANIMATION_SKILL_BINDING& a = left.Bindings[index];
		const ANIMATION_SKILL_BINDING& b = right.Bindings[index];

		if (a.iSkillId != b.iSkillId || a.Stages != b.Stages)
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CAnimationSkillBindingDocument::Load
// Is_StableToken(animationAssetId) 검사를 통과하지 못한 경우 빈 값을 반환한다. CProjectDataRoot::Resolve의 처리 결과를 호출자가 받는 반환값으로 전달한다.
std::filesystem::path CAnimationSkillBindingDocument::Resolve_Path(const string_view animationAssetId)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableToken(animationAssetId))
	{
		return {};
	}

	const string asset{animationAssetId};

	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation/Authored") / std::filesystem::path(asset) /
		std::filesystem::path(asset + ".skillbindings.json"));
}

// 호출 위치 · CAnimationSkillBindingDocument::Load_FromPath
// root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "animationAssetId", "characterClass"도 각 필드 형식에 맞춰 읽는다.
bool_t CAnimationSkillBindingDocument::Parse_Text(
	const string_view text, ANIMATION_SKILL_BINDING_DOCUMENT& outDocument, string& outStatus)
{
	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) ||
		!Has_ExactProperties(root, {"schema", "formatVersion", "animationAssetId", "characterClass", "bindings"}))
	{
		outStatus = "Skill binding JSON is malformed: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* asset = Required(root, "animationAssetId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* characterClass = Required(root, "characterClass", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* bindings = Required(root, "bindings", DATA_JSON_TYPE::ARRAY);

	if (nullptr == schema || schema->Get_String() != DOCUMENT_SCHEMA || nullptr == version ||
		version->Get_Number() != DOCUMENT_VERSION || nullptr == asset || !Is_StableToken(asset->Get_String()) ||
		nullptr == characterClass || nullptr == bindings || bindings->Get_Array().empty() ||
		bindings->Get_Array().size() > MAX_BINDINGS)
	{
		outStatus = "Skill binding header is invalid.";
		return false;
	}

	ANIMATION_SKILL_BINDING_DOCUMENT staged;
	staged.strAnimationAssetId = asset->Get_String();
	staged.eCharacterClass = Parse_CharacterClass(characterClass->Get_String());

	if (CHARACTER_CLASS_ID::END == staged.eCharacterClass)
	{
		outStatus = "Skill binding characterClass is unknown.";
		return false;
	}

	// 판단 2. bindings->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : bindings->Get_Array())
	{
		if (!Has_ExactProperties(value, {"skillId", "clips"}))
		{
			outStatus = "Skill binding row has an unexpected field set.";
			return false;
		}

		const DATA_JSON_VALUE* skillId = Required(value, "skillId", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* clips = Required(value, "clips", DATA_JSON_TYPE::ARRAY);
		ANIMATION_SKILL_BINDING binding;

		if (nullptr == skillId || !Try_ParseSkillId(*skillId, binding.iSkillId) || nullptr == clips ||
			clips->Get_Array().empty() || clips->Get_Array().size() > MAX_CLIPS_PER_BINDING)
		{
			outStatus = "Skill binding row is invalid.";
			return false;
		}

		/* A flat array is one stage, a nested one is a stage per element. Mixing
		the two shapes in a single binding leaves the stage count ambiguous. */
		const bool_t isNested = clips->Get_Array().front().Is_Array();
		size_t totalClips = 0u;

		// 판단 2-1. clips->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& element : clips->Get_Array())
		{
			// 판단 2-1-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 element의 JSON 형식을 먼저 확인한다.
			if (element.Is_Array() != isNested)
			{
				outStatus = "Skill binding mixes staged and flat clip rows.";
				return false;
			}

			ANIMATION_SKILL_STAGE stagedStage;
			const DATA_JSON_VALUE::ARRAY single{};
			const DATA_JSON_VALUE::ARRAY& stageClips = isNested ? element.Get_Array() : single;

			if (isNested && (stageClips.empty() || stageClips.size() > MAX_CLIPS_PER_BINDING))
			{
				outStatus = "Skill binding stage is empty or too long.";
				return false;
			}

			const size_t stageClipCount = isNested ? stageClips.size() : 1u;

			for (size_t index = 0; index < stageClipCount; ++index)
			{
				const DATA_JSON_VALUE& clip = isNested ? stageClips[index] : element;
				ANIMATION_SKILL_CLIP stagedClip;

				if (clip.Is_String())
				{
					stagedClip.strClipName = clip.Get_String();
				}
				else if (
					Has_OnlyKnownProperties(
						clip,
						{"clip", "sourceStartMs", "playMs", "playRate", "clipOccurrenceId", "holdLastPose"}))
				{
					const DATA_JSON_VALUE* occurrence = clip.Find("clipOccurrenceId");

					if (occurrence && (!occurrence->Is_String() || !Is_StableToken(occurrence->Get_String())))
					{
						outStatus = "Invalid clip occurrence ID.";
						return false;
					}

					if (occurrence)
					{
						stagedClip.strClipOccurrenceId = occurrence->Get_String();
					}

					const DATA_JSON_VALUE* clipName = Required(clip, "clip", DATA_JSON_TYPE::STRING);
					const DATA_JSON_VALUE* sourceStartMs = clip.Find("sourceStartMs");
					const DATA_JSON_VALUE* playMs = clip.Find("playMs");
					const DATA_JSON_VALUE* playRate = clip.Find("playRate");
					const DATA_JSON_VALUE* holdLastPose = clip.Find("holdLastPose");

					if (nullptr != holdLastPose && !holdLastPose->Is_Boolean())
					{
						outStatus = "Skill binding clip holdLastPose must be a boolean.";
						return false;
					}

					// 판단 2-1-2. holdLastPose의 참조를 얻은 경우에만 멤버 Get_Boolean에 접근한다.
					if (nullptr != holdLastPose)
					{
						stagedClip.isHoldPose = holdLastPose->Get_Boolean();
					}

					// 판단 2-1-3. clipName의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
					// 판단 2-2. 스킬 클립은 원본 시작·길이와 재생률로 재생 창을 정의하고 발생 ID·끝 포즈 선택을 가진다.
					// 필드가 빠지거나 시간값 해석이 실패하면 그 창을 사용하지 않는다.
					if (nullptr == clipName ||
						(nullptr == sourceStartMs && nullptr == playMs && nullptr == playRate &&
						 nullptr == occurrence && nullptr == holdLastPose) ||
						(nullptr != sourceStartMs && !Try_ParseSourceMs(*sourceStartMs, stagedClip.iSourceStartMs)) ||
						(nullptr != playMs && !Try_ParsePlayMs(*playMs, stagedClip.iPlayMs)) ||
						(nullptr != playRate && !Try_ParsePlayRate(*playRate, stagedClip.fPlayRate)))
					{
						outStatus = "Skill binding clip source window is invalid.";
						return false;
					}

					stagedClip.strClipName = clipName->Get_String();
				}
				else
				{
					outStatus = "Skill binding clip row has an unexpected field set.";
					return false;
				}

				if (!Is_StableToken(stagedClip.strClipName))
				{
					outStatus = "Skill binding clip name is invalid.";
					return false;
				}

				stagedStage.Clips.push_back(std::move(stagedClip));
			}

			totalClips += stagedStage.Clips.size();

			if (totalClips > MAX_CLIPS_PER_BINDING)
			{
				outStatus = "Skill binding row is invalid.";
				return false;
			}

			if (isNested)
			{
				binding.Stages.push_back(std::move(stagedStage));
				continue;
			}

			// 판단 2-1-4. binding.Stages에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (binding.Stages.empty())
			{
				binding.Stages.emplace_back();
			}

			binding.Stages.front().Clips.push_back(std::move(stagedStage.Clips.front()));
		}

		staged.Bindings.push_back(std::move(binding));
	}

	outDocument = std::move(staged);
	outStatus = "Parsed skill animation bindings.";

	return true;
}

// 호출 위치 · CAnimationSkillBindingDocument::Load_FromPath
// 0u 값이 expectedBindingCount와 같은 경우 또는 document.Bindings.size() 값이 expectedBindingCount와 다른 경우 false를 반환한다. iSkillId 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
bool_t CAnimationSkillBindingDocument::Validate(
	const ANIMATION_SKILL_BINDING_DOCUMENT& document,
	const string_view expectedAnimationAssetId,
	const CHARACTER_CLASS_ID expectedCharacterClass,
	const vector<PLAYER_SKILL_DEFINITION>& skills,
	const vector<string>& availableClips,
	string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableToken(document.strAnimationAssetId) || document.strAnimationAssetId != expectedAnimationAssetId ||
		document.eCharacterClass != expectedCharacterClass || document.Bindings.empty() ||
		document.Bindings.size() > MAX_BINDINGS)
	{
		outStatus = "Skill binding owner does not match the target Character.";
		return false;
	}

	unordered_set<SKILL_ID> claimedSkills;
	unordered_set<string> occurrenceIds;
	size_t expectedBindingCount = 0u;

	for (const PLAYER_SKILL_DEFINITION& skill : skills)
	{
		if (skill.eCharacterClass == expectedCharacterClass)
		{
			++expectedBindingCount;
		}
	}

	if (0u == expectedBindingCount || document.Bindings.size() != expectedBindingCount)
	{
		outStatus = "Skill binding document is incomplete for this class.";
		return false;
	}

	for (const ANIMATION_SKILL_BINDING& binding : document.Bindings)
	{
		const PLAYER_SKILL_DEFINITION* definition = nullptr;

		for (const PLAYER_SKILL_DEFINITION& skill : skills)
		{
			if (skill.iSkillId == binding.iSkillId)
			{
				definition = &skill;
				break;
			}
		}

		// 판단 2. claimedSkills의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (nullptr == definition || definition->eCharacterClass != expectedCharacterClass ||
			!claimedSkills.insert(binding.iSkillId).second)
		{
			outStatus = "Skill binding does not match the PlayerSkills class.";
			return false;
		}

		/* A staged skill owns one stage per Server combo stage; everything else
		owns exactly one stage holding its whole chain. */
		const bool_t isStaged = PLAYER_SKILL_KIND::COMBO == definition->eSkillKind ||
								PLAYER_SKILL_KIND::HOLD == definition->eSkillKind ||
								PLAYER_SKILL_KIND::COUNTER == definition->eSkillKind;
		size_t totalClips = 0u;

		for (const ANIMATION_SKILL_STAGE& stage : binding.Stages)
		{
			totalClips += stage.Clips.size();
		}

		if (binding.Stages.empty() || 0u == totalClips || totalClips > MAX_CLIPS_PER_BINDING ||
			(isStaged && binding.Stages.size() != definition->iComboStageCount) ||
			(!isStaged && 1u != binding.Stages.size()))
		{
			outStatus = "COMBO clip count must match the Server-owned combo stage count.";
			return false;
		}

		for (const ANIMATION_SKILL_STAGE& stage : binding.Stages)
		{
			// 판단 3. stage.Clips에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
			if (stage.Clips.empty())
			{
				outStatus = "Skill binding stage binds no clip.";
				return false;
			}

			for (const ANIMATION_SKILL_CLIP& clip : stage.Clips)
			{
				if (!clip.strClipOccurrenceId.empty() && (!Is_StableToken(clip.strClipOccurrenceId) ||
														  !occurrenceIds.insert(clip.strClipOccurrenceId).second))
				{
					outStatus = "Skill clip occurrence identity is invalid or duplicated.";
					return false;
				}

				// 판단 4. clip.fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				if (!Is_StableToken(clip.strClipName) || clip.iSourceStartMs > MAX_CLIP_PLAY_MS ||
					clip.iPlayMs > MAX_CLIP_PLAY_MS || !std::isfinite(clip.fPlayRate) || clip.fPlayRate < 0.05f ||
					clip.fPlayRate > 16.f ||
					availableClips.end() == std::find(availableClips.begin(), availableClips.end(), clip.strClipName))
				{
					outStatus = "Skill binding references a clip missing from the target model.";
					return false;
				}
			}
		}
	}

	outStatus = "Validated " + std::to_string(document.Bindings.size()) + " skill animation binding(s).";

	return true;
}

// 호출 위치 · CAnimationSkillBindingDocument::Load
// 입력 path로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 outDocument로 옮긴다.
bool_t CAnimationSkillBindingDocument::Load_FromPath(
	const std::filesystem::path& path,
	const string_view expectedAnimationAssetId,
	const CHARACTER_CLASS_ID expectedCharacterClass,
	const vector<PLAYER_SKILL_DEFINITION>& skills,
	const vector<string>& availableClips,
	ANIMATION_SKILL_BINDING_DOCUMENT& outDocument,
	string& outStatus)
{
	ifstream input(path, std::ios::binary);

	if (path.empty() || !input)
	{
		outStatus = "Skill binding document is missing: " + path.string();
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	ANIMATION_SKILL_BINDING_DOCUMENT staged;

	if (!Parse_Text(text, staged, outStatus) ||
		!Validate(staged, expectedAnimationAssetId, expectedCharacterClass, skills, availableClips, outStatus))
	{
		return false;
	}

	outDocument = std::move(staged);

	return true;
}

// 호출 위치 · CCharacter::Load_ClipChains(Character.cpp)
// Resolve_Path(animationAssetId), animationAssetId, characterClass를 Load_FromPath에 넘긴다.
bool_t CAnimationSkillBindingDocument::Load(
	const string_view animationAssetId,
	const CHARACTER_CLASS_ID characterClass,
	const vector<PLAYER_SKILL_DEFINITION>& skills,
	const vector<string>& availableClips,
	ANIMATION_SKILL_BINDING_DOCUMENT& outDocument,
	string& outStatus)
{
	return Load_FromPath(
		Resolve_Path(animationAssetId),
		animationAssetId,
		characterClass,
		skills,
		availableClips,
		outDocument,
		outStatus);
}

// 호출 위치 · CAnimationSkillBindingDocument::Save_AtomicWithBaseline
// Validate에서 document, expectedAnimationAssetId, expectedCharacterClass를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CAnimationSkillBindingDocument::Save_Atomic(
	const ANIMATION_SKILL_BINDING_DOCUMENT& document,
	const string_view expectedAnimationAssetId,
	const CHARACTER_CLASS_ID expectedCharacterClass,
	const vector<PLAYER_SKILL_DEFINITION>& skills,
	const vector<string>& availableClips,
	string& outStatus,
	const string* expectedSourceBytes)
{
	// 판단 1. Resolve_Path도 expectedAnimationAssetId를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate(document, expectedAnimationAssetId, expectedCharacterClass, skills, availableClips, outStatus))
	{
		return false;
	}

	const std::filesystem::path destination = Resolve_Path(expectedAnimationAssetId);

	// 판단 2. destination에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (destination.empty())
	{
		outStatus = "Skill binding destination is invalid.";
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(destination.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create the skill binding authoring directory.";
		return false;
	}

	std::filesystem::path temporary = destination;
	temporary += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());

	const string serialized = Serialize(document);
	FILE* file = nullptr;

	if (0 != _wfopen_s(&file, temporary.c_str(), L"wb") || nullptr == file)
	{
		outStatus = "Could not open the temporary skill binding document.";
		return false;
	}

	const bool_t wrote = serialized.size() == fwrite(serialized.data(), 1u, serialized.size(), file);
	const bool_t flushed = 0 == fflush(file) && 0 == _commit(_fileno(file));
	const bool_t closed = 0 == fclose(file);

	if (!wrote || !flushed || !closed)
	{
		error_code cleanupError;
		std::filesystem::remove(temporary, cleanupError);
		outStatus = "Could not durably write the temporary skill binding document.";
		return false;
	}

	ANIMATION_SKILL_BINDING_DOCUMENT reparsed;
	string verifyStatus;

	if (!Load_FromPath(
			temporary,
			expectedAnimationAssetId,
			expectedCharacterClass,
			skills,
			availableClips,
			reparsed,
			verifyStatus) ||
		!Documents_AreEqual(document, reparsed))
	{
		error_code cleanupError;
		std::filesystem::remove(temporary, cleanupError);
		outStatus = "Skill binding temp verification failed: " + verifyStatus;
		return false;
	}

	if (expectedSourceBytes)
	{
		string current;

		if (!Read_BinaryText(destination, current) || current != *expectedSourceBytes)
		{
			error_code cleanupError;
			std::filesystem::remove(temporary, cleanupError);
			outStatus = "Skill bindings changed externally; the existing file and draft were preserved.";
			return false;
		}
	}

	if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		error_code cleanupError;
		std::filesystem::remove(temporary, cleanupError);
		outStatus = "Could not atomically replace the skill binding document.";
		return false;
	}

	outStatus =
		"Saved " + std::to_string(document.Bindings.size()) + " skill animation binding(s) to " + destination.string();

	return true;
}

// 호출 위치 · CAnimation_Tool::Save_SkillBindings(Animation_Tool_SkillBindings.cpp)
// 입력 document와 asset, characterClass를 Save_Atomic에 전달한다.
bool_t CAnimationSkillBindingDocument::Save_AtomicWithBaseline(
	const ANIMATION_SKILL_BINDING_DOCUMENT& document,
	const string_view asset,
	const CHARACTER_CLASS_ID characterClass,
	const vector<PLAYER_SKILL_DEFINITION>& skills,
	const vector<string>& clips,
	const string_view expectedBytes,
	string& committedBytes,
	string& status)
{
	const string baseline(expectedBytes);

	if (!Save_Atomic(document, asset, characterClass, skills, clips, status, &baseline))
	{
		return false;
	}

	committedBytes = Serialize(document);

	return true;
}
NS_END
