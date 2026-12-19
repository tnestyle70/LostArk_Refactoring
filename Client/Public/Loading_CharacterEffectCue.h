#pragma once

#include "Loading_CharacterSkillBinding.h"
#include "Client_Defines.h"
#include "EffectDataFormat.h"
#include "CameraShakeService.h"
#include "HitAreaWire.h"

NS_BEGIN(Client)

enum class EFFECT_FOLLOW_POLICY : uint8_t
{
	FOLLOW,
	SNAPSHOT,
	END
};

/* Position sampling and rotational authority are independent.  Existing cues
   omit this field and retain their sampled anchor basis. */
enum class EFFECT_ORIENTATION_POLICY : uint8_t
{
	ANCHOR,
	ACTION_FACING,
	END
};

enum class EFFECT_STOP_POLICY : uint8_t
{
	NATURAL,
	CUE_END,
	END
};

// Character.cpp의 CCharacter::Update_EffectCues에서 지역 선언에 쓰고, CharacterModelWorkbench.cpp의 IdentityTransform에서 매개변수로 받는다.
struct ANIMATION_EFFECT_CUE final
{
	string strClipName;
	uint32_t iStartMs = 0u;
	uint32_t iEndMs = 0u;
	string strEffectAssetId;
	string strAnchorSlotId = "root";
	EFFECT_TRANSFORM_DESC LocalTransform{};
	EFFECT_FOLLOW_POLICY eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	EFFECT_ORIENTATION_POLICY eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
	EFFECT_STOP_POLICY eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
};

// Loading_CharacterEffectCue.cpp의 CAnimationEffectCueDocument::Load_FromText에서 지역 선언에 쓰고, Character.cpp의 CCharacter::Try_Get_CurrentFallbackHitRange에서 매개변수로 받는다.
struct ANIMATION_HIT_CUE final
{
	string strClipName;
	uint32_t iStartMs = 0u;
	uint32_t iEndMs = 0u;
	uint32_t iRepeatCount = 1u;
	uint32_t iRepeatMs = 0u;
	HIT_AREA_SHAPE Shape{};
};

/* A wav playback trigger, parsed from a "SOUND" .animevents row. strEventName
   is the payload's event name (bank prefix stripped, e.g. "PC_LanceMaster_F_
   Att_Battle1_1") -- the actual wav path(s) are resolved later at Character
   load time via CSoundCueCatalog, not stored here, so this struct stays a
   pure parse result independent of which variant file gets picked at
   playback. */
// Character.cpp의 CCharacter::Update_SoundCues에서 지역 선언에 쓰는 형식이다.
struct ANIMATION_SOUND_CUE final
{
	string strClipName;
	uint32_t iStartMs = 0u;
	string strEventName;
};

/* An object the clip spawns (from <Asset>.projectiles.json): where the Server
   really judges the hits. The client only predicts it for the Debug wire; the
   authoritative judgement, timing and damage stay on the Server. */
// Character.cpp의 CCharacter::Update_SkillProjectileDebug에서 지역 선언에 쓰고, CCharacter::Try_Get_CurrentFallbackHitRange에서 매개변수로 받는다.
struct ANIMATION_PROJECTILE_CUE final
{
	string strClipName;
	uint32_t iStartMs = 0u;
	/* 0 MISSILE, 1 FIXAREA, 2 GRENADE, 3 TRACE */
	uint32_t iKind = 0u;
	/* 0 on the caster (offset forward/right in metres), 1 at the aim point */
	uint32_t iOrigin = 0u;
	f32_t fOffsetForward = 0.f;
	f32_t fOffsetRight = 0.f;
	f32_t fSpeed = 0.f;
	f32_t fMinDistance = 0.f;
	f32_t fMaxDistance = 0.f;
	uint32_t iLifeMs = 0u;
	f32_t fRadius = 0.f;
	/* Shapes the object applies, in the same cm units as HIT rows. */
	vector<HIT_AREA_SHAPE> Shapes;
};

/* A "SHAKE" .animevents row whose payload carries the source view-shake spec.
   Rows with an empty payload (legacy extraction) are skipped at parse time. */
// Character.cpp의 CCharacter::Update_CameraShakeCues에서 지역 선언에 쓰는 형식이다.
struct ANIMATION_CAMERA_SHAKE_CUE final
{
	string strClipName;
	uint32_t iStartMs = 0u;
	CAMERA_SHAKE_SPEC Spec;
};

// Character.cpp의 CCharacter::Load_EffectCues에서 지역 선언에 쓰고, Loading_CharacterEffectCue.cpp의 CAnimationEffectCueDocument::Load에서 매개변수로 받는다.
struct ANIMATION_EFFECT_CUE_DOCUMENT final
{
	uint32_t iFormatVersion = 6u;
	string strAnimationAssetId;
	vector<ANIMATION_EFFECT_CUE> Cues;
	/* Structurally valid Product cues whose exact Effect target is absent from
	   the currently committed runtime catalog. They are isolated per target;
	   valid sibling cues remain available to the character and Effect Tool. */
	vector<string> UnavailableEffectAssetIds;
	vector<ANIMATION_HIT_CUE> Hits;
	vector<ANIMATION_PROJECTILE_CUE> Projectiles;
	vector<ANIMATION_SOUND_CUE> Sounds;
	vector<ANIMATION_CAMERA_SHAKE_CUE> Shakes;
};

/* A Tool preview candidate is an exact join between one Product animevents
   cue and one ordered skillbinding clip. It never represents an inferred full
   skill chain. */
// Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow에서 지역 선언에 쓰고, Effect_Tool_Playback.cpp의 CEffect_Tool::Synchronize_LoadedSkillPreview에서 매개변수로 받는다.
struct ANIMATION_EFFECT_PREVIEW_CANDIDATE final
{
	size_t iBoundClipOrdinal = 0u;
	size_t iStageIndex = 0u;
	size_t iStageClipIndex = 0u;
	ANIMATION_SKILL_CLIP Clip;
	ANIMATION_EFFECT_CUE Cue;
};

class CAnimationEffectCueDocument final
{
public:
	/* A Product occurrence belongs to exactly one half-open playable source
	   window.  playMs==0 means the remainder of the model clip. */
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Prepare_RecoveryPreviewTarget (iCueStartMs에 cue.iStartMs 전달)
	static bool_t Is_CueStartInClipWindow(const ANIMATION_SKILL_CLIP& Clip, uint32_t iCueStartMs);

	/* Local TRS is applied to the sampled root once. ACTION_FACING preserves
	   sampled root translation/scale while replacing only its rotational basis
	   with the action-start yaw captured by the caller. */
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Resolve_PreviewRoot (Local에 Cue.LocalTransform 전달)
	static bool_t Try_ComposeRootTransform(
		const EFFECT_TRANSFORM_DESC& Local,
		const float4x4_t& SampledRootAnchor,
		EFFECT_ORIENTATION_POLICY eOrientationPolicy,
		f32_t fActionFacingYawDegrees,
		float4x4_t& OutRoot);

	/* Joins Product cues to the binding in stage/clip order. A document with no
       exact Product mapping fails without modifying OutCandidates, allowing
       callers to keep the previous preview instead of expanding a skill chain. */
	// 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Synchronize_LoadedSkillPreview (ProductCues에 CueDocument.Cues 전달)
	// Staged의 값을 출력 참조 OutCandidates로 옮긴다.
	static bool_t Resolve_PreviewCandidates(
		const ANIMATION_SKILL_BINDING& Binding,
		const vector<ANIMATION_EFFECT_CUE>& ProductCues,
		string_view strAuthoredEffectAssetId,
		vector<ANIMATION_EFFECT_PREVIEW_CANDIDATE>& OutCandidates,
		string& strOutStatus);

	/* Loading-level path. It discovers referenced clips while parsing the
       authored rows once, so no live CModel or second animevents read is
       required just to register Product prewarm targets. */
	// 호출 위치 · Loading_EffectTargets.cpp의 CLevel_Loading::Advance_TargetEffectPreparation (strAnimationAssetId에 pSpec->pAssetName 전달)
	// Staged의 값을 출력 참조 OutDocument로 옮긴다.
	static bool_t Load_ForProductPrewarm(
		const string& strAnimationAssetId, ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument, string& strOutStatus);
	/* Reads <Asset>.projectiles.json beside the event document. A missing file
       is an empty list; a present but invalid one fails so the caller keeps its
       previous document. */
	// 대표 호출 위치 · Loading_CharacterEffectCue.cpp의 CAnimationEffectCueDocument::Load_Internal (OutProjectiles에 Staged.Projectiles 전달)
	// Staged의 값을 출력 참조 OutProjectiles로 옮긴다.
	static bool_t Load_Projectiles(
		const string& strAnimationAssetId,
		const vector<string>& AvailableClips,
		vector<ANIMATION_PROJECTILE_CUE>& OutProjectiles,
		string& strOutStatus,
		bool_t bFilterToAvailableClips = false);

	// Background class preparation reads membership captured by its main-thread owner.
	// 호출 위치 · Loading_CharacterPrototype.cpp의 CLoading_Character::Prepare_Models (strAnimationAssetId에 pActor->assetId 전달)
	// Load_Internal에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Load_WithCatalogSnapshot(
		const string& strAnimationAssetId,
		const vector<string>& AvailableClips,
		ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
		string& strOutStatus,
		const unordered_set<string>& EffectAssetIds);
	// 대표 호출 위치 · Character.cpp의 CCharacter::Load_EffectCues
	// Load_Internal에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Load(
		const string& strAnimationAssetId,
		const vector<string>& AvailableClips,
		ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
		string& strOutStatus,
		bool_t bFilterToAvailableClips = false);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Open_Composition
	static bool_t Load_FromText(
		const string& strAnimationAssetId,
		const string_view Text,
		const vector<string>& AvailableClips,
		ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
		string& strOutStatus,
		bool_t bFilterToAvailableClips = false);

private:
	// 대표 호출 위치 · Loading_CharacterEffectCue.cpp의 CAnimationEffectCueDocument::Load
	// Staged의 값을 출력 참조 OutDocument로 옮긴다.
	static bool_t Load_Internal(
		const string& strAnimationAssetId,
		const vector<string>& AvailableClips,
		ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
		string& strOutStatus,
		bool_t bFilterToAvailableClips,
		const unordered_set<string>* pEffectAssetIds);
	// 대표 호출 위치 · Loading_CharacterEffectCue.cpp의 CAnimationEffectCueDocument::Load_Internal
	// Staged의 값을 출력 참조 OutDocument로 옮긴다.
	static bool_t Load_FromText(
		const string& strAnimationAssetId,
		const string_view Text,
		const vector<string>& AvailableClips,
		ANIMATION_EFFECT_CUE_DOCUMENT& OutDocument,
		string& strOutStatus,
		bool_t bFilterToAvailableClips,
		vector<string>* pOutReferencedClips,
		const unordered_set<string>* pEffectAssetIds = nullptr);
};

NS_END
