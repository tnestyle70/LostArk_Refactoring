#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "DataJsonFwd.h"

NS_BEGIN(Client)

// 보스 액션 하나가 재생하는 클립 목록과 화면 연출 구간을 보관한다.
inline constexpr size_t MAX_BOSS_PATTERN_ANIMATION_CLIPS = 256u;

// Valtan.cpp의 CValtan::Replace_PresentationPartGroup에서 지역 선언에 쓰고, ValtanPatternTree.cpp의 ValtanPatternReading::Build_ClipOccurrenceView에서 매개변수로 받는다.
struct BOSS_PATTERN_ANIMATION_CLIP
{
	string strClipOccurrenceId;
	string strClipName;
	string strMappingBasis;
	uint32_t iSourceStartMs = 0u;
	uint32_t iPlayMs = 0u;
	f32_t fPlayRate = 1.f;
	bool_t bLoop = false;

	/* Temporary source compatibility for readers that only display a v1
	clip name.  Persisted identity remains strClipOccurrenceId. */
	operator const string&() const noexcept
	{
		return strClipName;
	}
	// 전달한 클립 이름으로 strClipName을 갱신하고 같은 바인딩 객체의 참조를 반환한다.
	BOSS_PATTERN_ANIMATION_CLIP& operator=(string_view clipName)
	{
		strClipName.assign(clipName);
		return *this;
	}
	// 보스 패턴 클립의 다른 재생 속성이 아닌 저장된 클립 이름과 입력 이름의 일치 여부를 판정한다.
	friend bool operator==(const BOSS_PATTERN_ANIMATION_CLIP& clip, string_view clipName)
	{
		return clip.strClipName == clipName;
	}
	// 문자열을 왼쪽에 둔 비교도 동일한 클립 이름 비교를 사용하도록 피연산자 순서를 바꿔 전달한다.
	friend bool operator==(string_view clipName, const BOSS_PATTERN_ANIMATION_CLIP& clip)
	{
		return clip == clipName;
	}

	// BOSS_PATTERN_ANIMATION_CLIP의 strClipOccurrenceId·strClipName 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const BOSS_PATTERN_ANIMATION_CLIP&) const = default;
};

// Loading_BossValtanAnimationBinding.cpp의 Parse_BossStageEnvironment에서 지역 선언에 쓰는 형식이다.
struct BOSS_STAGE_SCENE_PROFILE_OCCURRENCE final
{
	// BOSS_STAGE_SCENE_PROFILE_OCCURRENCE의 strOccurrenceId·iStartMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const BOSS_STAGE_SCENE_PROFILE_OCCURRENCE&) const = default;
	string strOccurrenceId, strProfileId;
	uint32_t iStartMs = 0u, iDurationMs = 1u;
};
// Loading_BossValtanAnimationBinding.cpp의 Parse_BossStageEnvironment에서 지역 선언에 쓰는 형식이다.
struct BOSS_STAGE_LIGHT_OCCURRENCE final
{
	// BOSS_STAGE_LIGHT_OCCURRENCE의 strOccurrenceId·iStartMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const BOSS_STAGE_LIGHT_OCCURRENCE&) const = default;
	string strOccurrenceId, strLightResourceId, strAnchorKind = "BOSS";
	uint32_t iStartMs = 0u, iDurationMs = 1u, iFadeInMs = 0u, iFadeOutMs = 0u;
	bool_t bFollowBoss = true;
	array<f32_t, 3u> Position{}, RotationDegrees{};
	f32_t fBrightnessMultiplier = 1.f;
};
// CameraTool.cpp의 CCameraTool::Sample_CompositionPreview에서 지역 선언에 쓰는 형식이다.
struct BOSS_STAGE_CAMERA_SAMPLE final
{
	// BOSS_STAGE_CAMERA_SAMPLE의 strOccurrenceId·iStartMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const BOSS_STAGE_CAMERA_SAMPLE&) const = default;
	string strOccurrenceId, strCueId;
	uint32_t iStartMs = 0u, iDurationMs = 0u;
};
// Valtan.cpp의 CValtan::Stage_LocalPatternAuthoringPreview에서 지역 선언에 쓰고, CameraTool.cpp의 CCameraTool::Sample_CompositionPreview에서 매개변수로 받는다.
struct BOSS_STAGE_ENVIRONMENT_SAMPLE final
{
	string strOwnerKey, strActionId;
	vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE> SceneProfileOccurrences;
	vector<BOSS_STAGE_LIGHT_OCCURRENCE> LightOccurrences;
	bool_t bHasCameraInvocations = false;
	vector<BOSS_STAGE_CAMERA_SAMPLE> CameraInvocations;
	float4x4_t Root{};
	f32_t fClockMs = 0.f;
	bool_t bPreview = false;
};

// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Set_ValtanStageLightOccurrences (durationMs에 stage->iDurationMs 전달)
// stagedScenes의 값을 출력 참조 scenes로 옮긴다.
bool Parse_BossStageEnvironment(
	const DATA_JSON_VALUE& value,
	vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE>& scenes,
	vector<BOSS_STAGE_LIGHT_OCCURRENCE>& lights,
	string& status,
	uint32_t durationMs = UINT32_MAX);
// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::BuildValtanDraftPatch (scenes에 stage.SceneProfileOccurrences 전달)
string Serialize_BossStageEnvironment(
	const vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE>& scenes, const vector<BOSS_STAGE_LIGHT_OCCURRENCE>& lights);

// ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Parse_Text에서 지역 선언에 쓰고, Loading_BossValtanAnimationBinding.cpp의 Build_BossPatternTimings에서 매개변수로 받는다.
struct BOSS_PATTERN_ANIMATION_BINDING
{
	// BOSS_PATTERN_ANIMATION_BINDING의 strActionId·Clips 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const BOSS_PATTERN_ANIMATION_BINDING&) const = default;
	string strActionId;
	vector<BOSS_PATTERN_ANIMATION_CLIP> Clips;
	bool_t bHasCameraInvocations = false;
	vector<BOSS_STAGE_CAMERA_SAMPLE> CameraInvocations;
	vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE> SceneProfileOccurrences;
	vector<BOSS_STAGE_LIGHT_OCCURRENCE> LightOccurrences;
	/* Explicit Product admission for a stage that intentionally starts no
	   model animation.  An empty clip list without this tag remains invalid. */
	bool_t bSuppressAnimation = false;
	/* Product v4 can suppress only the boss part render submission for a
	   bounded interval of the authoritative Stage clock. Effect runtimes keep
	   ticking, so a portal/telegraph can outlive the visible body without a
	   second gameplay or network flag. */
	bool_t bHasBodyHiddenWindow = false;
	uint32_t iBodyHiddenFromMs = 0u;
	uint32_t iBodyHiddenToMs = 0u;
};

// Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Refresh_AnimationClipLabels에서 지역 선언에 쓰고, ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Parse_Text에서 매개변수로 받는다.
struct BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT
{
	// BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT의 iFormatVersion·strBossArchetypeId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT&) const = default;
	uint32_t iFormatVersion = 1u;
	string strBossArchetypeId;
	vector<BOSS_PATTERN_ANIMATION_BINDING> Bindings;
};

class CValtanPatternAnimationBindingDocument final
{
public:
	// 대표 호출 위치 · ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Save_Atomic
	static std::filesystem::path Resolve_Path(string_view animationAssetId);

	// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths
	// staged의 값을 출력 참조 outDocument로 옮긴다.
	static bool_t Parse_Text(string_view text, BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& outDocument, string& outStatus);

	// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths
	static bool_t Validate(
		const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& document,
		string_view expectedBossArchetypeId,
		const vector<string>& availableClips,
		string& outStatus);
	// 패턴에서 요구한 액션 ID가 모두 준비됐는지 확인한다.
	static bool_t Validate_RequiredActions(
		const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& document,
		const vector<string>& requiredActionIds,
		string& outStatus);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Refresh_AnimationClipLabels
	static bool_t Load(
		string_view animationAssetId,
		string_view expectedBossArchetypeId,
		const vector<string>& availableClips,
		BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& outDocument,
		string& outStatus);
	// 도구가 읽은 게시본의 원본 바이트를 함께 돌려준다. 저작 데이터는 Valtan.presentation.json이 소유한다.
	static bool_t Load_ForAuthoring(
		string_view animationAssetId,
		string_view expectedBossArchetypeId,
		const vector<string>& availableClips,
		BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& outDocument,
		string& outBaselineSourceBytes,
		string& outStatus);
	// 게시본은 읽기 전용이다. 기존 저장 호출에는 실패 사유와 통합 저작 경로를 전달한다.
	static bool_t Save_Atomic(
		const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& document,
		string_view animationAssetId,
		string_view expectedBossArchetypeId,
		const vector<string>& availableClips,
		const unordered_map<string, f32_t>& clipSourceDurationSecondsByName,
		string_view expectedBaselineSourceBytes,
		string& outCommittedSourceBytes,
		string& outStatus);
};

NS_END
