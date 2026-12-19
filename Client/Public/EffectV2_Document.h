#pragma once

#include "Client_Defines.h"
#include "EffectV2_Object.h"

NS_BEGIN(Client)

enum class EFFECT_V2_TYPE : int32_t
{
	MESH,
	TEXTURE,
	PARTICLE,
	DECAL,
	TRAIL,
	SCREEN_POST,
	END
};

// EFFECT_V2_DOCUMENT가 Parts의 원소로 보관한다. 한 원소에는 bVisible, strBaseAssetId 값이 함께 들어간다.
struct EFFECT_V2_PART_OVERRIDE final
{
	bool_t bVisible = true;
	string strBaseAssetId;
};

// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate에서 지역 선언에 쓰고, EffectCompositionWorldResource.cpp의 Apply_WorldMotionToEffect에서 매개변수로 받는다.
struct EFFECT_V2_DOCUMENT final
{
	string strEffectId;
	EFFECT_V2_TYPE eType = EFFECT_V2_TYPE::MESH;
	CEffectV2Object::DESC Desc;
	vector<EFFECT_V2_PART_OVERRIDE> Parts;
	string strAnimationClip;
	/* UTF-8 authoring label; stable effectId remains the resource identity. */
	string strDisplayName;
};

enum class EFFECT_V2_RESOURCE_KIND : int32_t
{
	LEAF,
	GROUP,
	END
};

enum class EFFECT_V2_CLOCK_BASIS : int32_t
{
	STAGE,
	CLIP_OCCURRENCE,
	END
};

enum class EFFECT_V2_REPEAT_POLICY : int32_t
{
	ONCE,
	EACH_LOOP,
	END
};

enum class EFFECT_V2_FOLLOW_POLICY : int32_t
{
	FOLLOW_SLOT,
	SNAPSHOT_AT_START,
	END
};

enum class EFFECT_V2_ROTATION_BASIS : int32_t
{
	SLOT,
	TARGET_YAW,
	WORLD,
	END
};

enum class EFFECT_V2_STOP_POLICY : int32_t
{
	NATURAL,
	STAGE_END,
	CLIP_OCCURRENCE_END,
	EXPLICIT,
	END
};

// EffectV2_Runtime.cpp의 Binding_Local에서 지역 선언에 쓰고, EffectV2_Catalog.cpp의 Is_ValidLocalTransform에서 매개변수로 받는다.
struct EFFECT_V2_LOCAL_TRANSFORM final
{
	float3_t vTranslation = {0.f, 0.f, 0.f};
	/* Pitch, yaw and roll in degrees. */
	float3_t vRotation = {0.f, 0.f, 0.f};
	float3_t vScale = {1.f, 1.f, 1.f};
};

// EffectV2_Runtime.cpp의 CEffectV2Runtime::Play_Group에서 지역 선언에 쓰고, Expand_Group에서 매개변수로 받는다.
struct EFFECT_V2_BINDING final
{
	/* Stable formatVersion 2 identity and typed document fields. */
	string strBindingId;
	EFFECT_V2_RESOURCE_KIND eResourceKind = EFFECT_V2_RESOURCE_KIND::LEAF;
	string strResourceId;
	string strPatternId;
	string strStageId;
	string strActionId;
	EFFECT_V2_CLOCK_BASIS eClockBasis = EFFECT_V2_CLOCK_BASIS::STAGE;
	string strClipOccurrenceId;
	EFFECT_V2_REPEAT_POLICY eRepeatPolicy = EFFECT_V2_REPEAT_POLICY::ONCE;
	string strAnchorSlotId;
	EFFECT_V2_FOLLOW_POLICY eFollowPolicy = EFFECT_V2_FOLLOW_POLICY::FOLLOW_SLOT;
	EFFECT_V2_ROTATION_BASIS eRotationBasis = EFFECT_V2_ROTATION_BASIS::TARGET_YAW;
	EFFECT_V2_LOCAL_TRANSFORM LocalTransform;
	EFFECT_V2_STOP_POLICY eStopPolicy = EFFECT_V2_STOP_POLICY::NATURAL;

	/* Runtime convenience mirrors. Parse_Bindings fills these from the typed
	   v2 fields so existing consumers can migrate without an ABI-breaking
	   replacement of their member access. */
	string strEffectId;
	string strGroupId;
	string strClip;
	string strStage;
	uint32_t iStartMs = 0u;
	string strBone;
	bool_t bFollowBone = true;
	CEffectV2Object::PIVOT_ROTATION eRotation = CEffectV2Object::PIVOT_ROTATION::TARGET_YAW;
	bool_t bStopWithClip = false;
	/* Pivot-local placement of this binding; group child offsets stack on
	   top, so one group re-aims per binding row. */
	float3_t vOffset = {0.f, 0.f, 0.f};
	f32_t fYawDegrees = 0.f;
};

enum class EFFECT_V2_CHILD_STOP : int32_t
{
	KILL,
	DEACTIVATE,
	END
};

/* One emitter slot of a group. Times are group-local milliseconds; the
   binding that plays the group adds its own startMs. iDurationMs 0 leaves
   the child to its document lifetime. vOffset/fYawDegrees place the child
   relative to the group pivot and survive bone following. */
// EffectV2_Runtime.cpp의 CEffectV2Runtime::Play_Leaf에서 지역 선언에 쓰고, EffectCompositionWorldResource.cpp의 Apply_WorldMotionToEffect에서 매개변수로 받는다.
struct EFFECT_V2_GROUP_CHILD final
{
	string strChildId;
	EFFECT_V2_RESOURCE_KIND eResourceKind = EFFECT_V2_RESOURCE_KIND::LEAF;
	string strResourceId;
	EFFECT_V2_LOCAL_TRANSFORM LocalTransform;

	/* Runtime convenience mirrors for the leaf-only consumer during its
	   migration to typed nested resources. */
	string strEffectId;
	string strGroupId;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 0u;
	EFFECT_V2_CHILD_STOP eStop = EFFECT_V2_CHILD_STOP::DEACTIVATE;
	float3_t vOffset = {0.f, 0.f, 0.f};
	f32_t fPitchDegrees = 0.f;
	f32_t fYawDegrees = 0.f;
	f32_t fRollDegrees = 0.f;
	/* Multiplies the child document's scale track; particle sprite sizes
	   take the X component uniformly. */
	float3_t vScale = {1.f, 1.f, 1.f};
};

/* A group owns clock and placement only; every look comes from a typed leaf
   or nested group resource. iDurationMs 0 ends with the last child, otherwise
   it caps every child stop. Authored array order is deterministic spawn order;
   strChildId is the stable mutation identity. */
/* Optional Workbench context; not an animation binding or runtime anchor. */
// EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Capture_Context에서 지역 선언에 쓰는 형식이다.
struct EFFECT_V2_AUTHORING_PREVIEW final
{
	string strPatternId;
	bool_t bBundle = false;
	string strAnchorKind = "WORLD";
	string strMemberId;
	float3_t vWorldPosition = {0.f, 0.f, 0.f};
};

// EffectV2_Runtime.cpp의 CEffectV2Runtime::Play_Leaf에서 지역 선언에 쓰고, CEffectV2Runtime::Play_Group에서 매개변수로 받는다.
struct EFFECT_V2_GROUP final
{
	string strGroupId;
	uint32_t iDurationMs = 0u;
	vector<EFFECT_V2_GROUP_CHILD> Children;
	string strDisplayName;
	optional<EFFECT_V2_AUTHORING_PREVIEW> AuthoringPreview;
};

class CEffectV2Document final
{
public:
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Scan_Documents (반환값을 Directory에 저장)
	static std::filesystem::path Document_Directory();
	static std::filesystem::path Binding_Directory();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Save_Group
	static std::filesystem::path Group_Directory();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Save_Document (반환값을 Path에 저장)
	static std::filesystem::path Document_Path(const string& strEffectId);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Load_Bindings (반환값을 Target에 저장)
	static std::filesystem::path Binding_Path(const string& strArchetypeId);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Save_Group
	static std::filesystem::path Group_Path(const string& strGroupId);
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 Name
	static bool_t Is_ValidDisplayName(const string& strName);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Save_Sequence (strEffectId에 row.id 전달)
	static bool_t Is_ValidEffectId(const string& strEffectId);

	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Save_Document
	static bool_t Parse_Document(const string& strText, EFFECT_V2_DOCUMENT& OutDocument, string& strOutError);
	// 대표 호출 위치 · EffectV2_Catalog.cpp의 CEffectV2Catalog::Reload_BossValtanRuntime
	static bool_t Parse_Bindings(
		const string& strText,
		const string& strExpectedArchetypeId,
		vector<EFFECT_V2_BINDING>& OutBindings,
		string& strOutError);
	// 대표 호출 위치 · EffectV2_Catalog.cpp의 Stage_Groups
	static bool_t Parse_Group(const string& strText, EFFECT_V2_GROUP& OutGroup, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Save_Document (반환값을 strBytes에 저장)
	static string Serialize_Document(const EFFECT_V2_DOCUMENT& Document);
	// 대표 호출 위치 · EffectV2_Catalog.cpp의 CEffectV2Catalog::Commit_BossValtanBindingsLocked (Bindings에 pCandidate->m_BossValtanBindings 전달)
	static string Serialize_Bindings(const string& strArchetypeId, const vector<EFFECT_V2_BINDING>& Bindings);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Save_Group
	static string Serialize_Group(const EFFECT_V2_GROUP& Group);

	// 호출 위치 · EffectV2_Catalog.cpp의 CEffectV2Catalog::Load_ResourceSnapshot
	static bool_t Load_DocumentFile(const string& strEffectId, EFFECT_V2_DOCUMENT& OutDocument, string& strOutError);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Load_Bindings
	static bool_t Load_BindingsFile(
		const string& strArchetypeId, vector<EFFECT_V2_BINDING>& OutBindings, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Load_Group
	static bool_t Load_GroupFile(const string& strGroupId, EFFECT_V2_GROUP& OutGroup, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Save_Group
	static bool_t Write_AtomicFile(const std::filesystem::path& Target, const string& strText, string& strOutError);

	static const char* Type_Key(EFFECT_V2_TYPE eType);
	static const char* Rotation_Key(CEffectV2Object::PIVOT_ROTATION eRotation);
	static const char* Child_Stop_Key(EFFECT_V2_CHILD_STOP eStop);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Try_CreatePreview
	static CEffectV2Object::SHAPE Shape_ForType(EFFECT_V2_TYPE eType);
};

NS_END
