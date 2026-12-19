#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "PlayerSkillCatalog.h"

NS_BEGIN(Client)

// 서버가 승인한 스킬 단계와 캐릭터가 재생할 클립을 연결한다.
// Character.cpp의 CCharacter::Load_ClipChains에서 지역 선언에 쓰고, Loading_CharacterSkillBinding.cpp의 Serialize_Clip에서 매개변수로 받는다.
struct ANIMATION_SKILL_CLIP
{
	// ANIMATION_SKILL_CLIP의 strClipName·iPlayMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const ANIMATION_SKILL_CLIP&) const = default;
	string strClipName;
	uint32_t iPlayMs = 0u;
	f32_t fPlayRate = 1.f;
	/* Absolute source-track offset.  It is last so existing aggregate
	initializers keep their source-compatible zero offset. */
	uint32_t iSourceStartMs = 0u;
	/* Optional on legacy v3 input; once authored, identity survives reordering. */
	string strClipOccurrenceId;
	/* A HOLD loop-stage clip that is a raise-and-stay motion rather than a
	cycle: it plays once and the last pose is held until the release, instead
	of looping back to its first frame. */
	bool_t isHoldPose = false;
};

/* One Server combo stage's clips. A flat "clips" array parses into exactly one
stage, a nested one into a stage per element, so the JSON shape alone decides
the stage count and no reader has to infer it from the skill kind. */
// Loading_CharacterSkillBinding.cpp의 Serialize에서 지역 선언에 쓰는 형식이다.
struct ANIMATION_SKILL_STAGE
{
	// ANIMATION_SKILL_STAGE의 Clips 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const ANIMATION_SKILL_STAGE&) const = default;
	vector<ANIMATION_SKILL_CLIP> Clips;
};

// Loading_CharacterSkillBinding.cpp의 Serialize에서 지역 선언에 쓰고, Effect_Tool_CatalogPreview.cpp의 EffectToolDetail::Flatten_BindingClips에서 매개변수로 받는다.
struct ANIMATION_SKILL_BINDING
{
	LostArk::Shared::SKILL_ID iSkillId = LostArk::Shared::INVALID_SKILL_ID;
	vector<ANIMATION_SKILL_STAGE> Stages;
};

// Character.cpp의 CCharacter::Load_ClipChains에서 지역 선언에 쓰고, Loading_CharacterSkillBinding.cpp의 Serialize에서 매개변수로 받는다.
struct ANIMATION_SKILL_BINDING_DOCUMENT
{
	string strAnimationAssetId;
	CHARACTER_CLASS_ID eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	vector<ANIMATION_SKILL_BINDING> Bindings;
};

class CAnimationSkillBindingDocument final
{
public:
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Load_Class (animationAssetId에 entry.asset 전달)
	static std::filesystem::path Resolve_Path(string_view animationAssetId);

	/* Parse does syntax/schema work only. Validate then joins the document to
	PlayerSkills and the current cooked model's stable clip names. Keeping the
	two phases separate lets harnesses prove malformed input and rollback. */
	// 대표 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Load_SkillBindings
	// staged의 값을 출력 참조 outDocument로 옮긴다.
	static bool_t Parse_Text(string_view text, ANIMATION_SKILL_BINDING_DOCUMENT& outDocument, string& outStatus);
	// 대표 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Save_SkillBindings (skills에 CPlayerSkillCatalog::Get_Skills() 전달)
	static bool_t Save_AtomicWithBaseline(
		const ANIMATION_SKILL_BINDING_DOCUMENT& document,
		string_view expectedAnimationAssetId,
		CHARACTER_CLASS_ID expectedCharacterClass,
		const vector<PLAYER_SKILL_DEFINITION>& skills,
		const vector<string>& availableClips,
		string_view expectedSourceBytes,
		string& outCommittedSourceBytes,
		string& outStatus);
	// 대표 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Load_SkillBindings (skills에 CPlayerSkillCatalog::Get_Skills() 전달)
	static bool_t Validate(
		const ANIMATION_SKILL_BINDING_DOCUMENT& document,
		string_view expectedAnimationAssetId,
		CHARACTER_CLASS_ID expectedCharacterClass,
		const vector<PLAYER_SKILL_DEFINITION>& skills,
		const vector<string>& availableClips,
		string& outStatus);
	// 대표 호출 위치 · Loading_CharacterSkillBinding.cpp의 CAnimationSkillBindingDocument::Load
	// staged의 값을 출력 참조 outDocument로 옮긴다.
	static bool_t Load_FromPath(
		const std::filesystem::path& path,
		string_view expectedAnimationAssetId,
		CHARACTER_CLASS_ID expectedCharacterClass,
		const vector<PLAYER_SKILL_DEFINITION>& skills,
		const vector<string>& availableClips,
		ANIMATION_SKILL_BINDING_DOCUMENT& outDocument,
		string& outStatus);
	// 대표 호출 위치 · Character.cpp의 CCharacter::Load_ClipChains (animationAssetId에 m_pSpec->pAssetName 전달)
	// Load_FromPath에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Load(
		string_view animationAssetId,
		CHARACTER_CLASS_ID characterClass,
		const vector<PLAYER_SKILL_DEFINITION>& skills,
		const vector<string>& availableClips,
		ANIMATION_SKILL_BINDING_DOCUMENT& outDocument,
		string& outStatus);

	/* sibling temp -> durable flush -> strict reparse/validate -> atomic replace.
	The destination and in-memory caller document survive every failure. */
	// 대표 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Save_SkillBindings
	static bool_t Save_Atomic(
		const ANIMATION_SKILL_BINDING_DOCUMENT& document,
		string_view expectedAnimationAssetId,
		CHARACTER_CLASS_ID expectedCharacterClass,
		const vector<PLAYER_SKILL_DEFINITION>& skills,
		const vector<string>& availableClips,
		string& outStatus,
		const string* expectedSourceBytes = nullptr);
};

NS_END
