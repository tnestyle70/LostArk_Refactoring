#pragma once

#include "Client_Defines.h"
#include "AnimationTargetService.h"
#include "Loading_CharacterSkillBinding.h"
#include "Loading_BossValtanEffectBinding.h"
#include "ClassMovieInspector.h"
#include "CompositionWorkbenchSession.h"
#include "Effect_AuthoringDocument.h"
#include "EditorUndoHistory.h"
#include "Effect_ComponentDocument.h"
#include "Effect_DirectAuthoredSourceIndex.h"
#include "EffectResourceCatalog.h"
#include "EffectAuthoringResourceTree.h"
#include "EffectCompositionWorldResource.h"
#include "Effect_OccurrenceTuning.h"
#include "EffectAuthoringTransfer.h"
#include "Engine_Defines.h"
#include "MapEffectDocument.h"
#include "WorldDestructionDocument.h"
#include "PlayerSkillCatalog.h"
#include "EncounterPatternReference.h"
#include "ValtanPatternAuthoringEffectDocument.h"
#include "ValtanPatternTree.h"
#include "ValtanDataFormat.h"
#include "Loading_BossValtanView.h"
#include "ValtanCinematicEffectLibrary.h"

NS_BEGIN(Engine)

class CModel;
class CCamera;

NS_END

struct ImVec2;

NS_BEGIN(EffectToolDetail)
struct ATTACHMENT_ELEMENT_GROUP;
NS_END

NS_BEGIN(Client)
class EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION;
struct EFFECT_PREVIEW_SUBMISSION_ISOLATION;
struct EFFECT_RUNTIME_PROGRAM_EMITTER;
struct EFFECT_VISUAL_PROGRAM_ROW;
struct EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT;
struct EFFECT_MATERIAL_EXECUTION_DESC;
struct EFFECT_RESOURCE_DESCRIPTOR;
struct ENCOUNTER_PATTERN_REFERENCE;
class CValtanCanonicalProductReadAdmission;

struct KOUKU_SAYDON_COMPOSITION_DOCUMENT;
struct COMPOSITION_ANIMATION_RESOURCE;
enum class EFFECT_PARTICLE_DOMAIN_FIELD : uint8_t;
enum class EFFECT_MATERIAL_AUTHORING_DOMAIN : uint8_t;
struct EFFECT_PARTICLE_DOMAIN_CONTROL;
struct EFFECT_PARTICLE_DOMAIN_VALUE;
// Effect_Tool_Workspace.cpp의 CEffect_Tool::Build_KoukuPatternPreviewContext에서 bLoopEffectToDuration·iDurationMs 필드에 값을 기록한다.
// Effect_Tool_Workspace.cpp의 CEffect_Tool::Resolve_KoukuPatternPreviewContext에서 SourceModelPreview·bLoopEffectToDuration 값을 읽는다.
struct EFFECT_TOOL_KOUKU_PATTERN_PREVIEW final
{
	EFFECT_SOURCE_MODEL_PREVIEW SourceModelPreview;
	uint32_t iEffectStartMs = 0u;
	uint32_t iDurationMs = 0u;
	bool bLoopEffectToDuration = false;
	string strEffectAssetId, strPatternId, strOccurrenceId;
};

struct CLASS_MOVIE_TIMELINE;
class CCharacterPreviewPanel;
class CEffectObject;
class CEffectAuthoringResourceTree;
class CEffectAuthoringSequencer;
class CKoukuSaydonPresentationPlayer;
class CEffectThumbnailCache;
class CBalanceTool;
class CValtan;
class EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION;
struct EFFECT_FIXED_STEP_TRANSFORM_SAMPLE;
struct EFFECT_VISUAL_PROGRAM;
struct EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION;
enum class EFFECT_VISUAL_PROGRAM_FAMILY : uint8_t;
enum class EFFECT_GPU_RENDER_FAMILY : uint8_t;

enum class EFFECT_PREVIEW_PIVOT_KIND : uint8_t
{
	WORLD,
	PLAYER_ROOT,
	WEAPON_SOCKET,
	MODEL_BONE,
	END
};

enum class EFFECT_PREVIEW_FILTER : uint8_t
{
	COMPLETE,
	SOLO_PARTICLE_SYSTEM,
	SOLO_STANDALONE_MESHES,
	SOLO_MESH_EMITTERS,
	SOLO_STANDALONE_SPRITES,
	SOLO_SPRITE_EMITTERS,
	SOLO_SELECTED,
	SOLO_MODEL_CUE,
	SOLO_MODEL_CUES,
	SOLO_AUTHORING_FAMILY,
	MUTE_SELECTED,
	SOLO_SELECTED_GROUP,
	MUTE_SELECTED_GROUP,
	END
};

enum class EFFECT_DETAIL_SELECTION : uint8_t
{
	NONE,
	SKILL,
	PARTICLE_SYSTEM,
	ELEMENT,
	MODEL_CUE,
	COMPONENT,
	EMITTER,
	SOURCE_MODULE,
	RUNTIME_OCCURRENCE,
	END
};

enum class EFFECT_DOCUMENT_SOURCE : uint8_t
{
	NEW_DOCUMENT,
	AUTHORED,
	IMPORTED,
	IMPORTED_REFERENCE,
	MIGRATION_REFERENCE,
	RUNTIME_ASSEMBLY,
	RUNTIME_COMPONENT,
	RUNTIME_VISUAL_PROGRAM,
	END
};

/* 발탄 Boss Tool은 게시본에서 정한 식별자만 넘긴다. Effect Tool은 현재 패턴과
   표현을 다시 연결해 수정 가능한 원본을 찾는다. 도구 사이에 포인터·파일 경로·표시 순번을
   보관하면 편집 뒤 다른 항목을 가리킬 수 있다. */
// Animation_Tool.cpp의 CAnimation_Tool::Consume_EffectToolOpenRequest에서 strCueOccurrenceId·strEffectAssetId 필드에 값을 기록한다.
// Effect_Tool.cpp의 CEffect_Tool::Open_ValtanProductEffect에서 strCueOccurrenceId·strEffectAssetId 값을 읽는다.
struct EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST final
{
	string strPatternId;
	string strStageId;
	string strCueOccurrenceId;
	string strEffectAssetId;
};

enum class EFFECT_AUTHORING_FAMILY : uint8_t
{
	MESH,
	SPRITE,
	MESH_PARTICLE,
	SPRITE_PARTICLE,
	LOCAL_DECAL,
	TRAIL_RIBBON,
	PRESENTATION_LIGHT,
	PRESENTATION_SCREEN_POST,
	END
};

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 EffectToolDetail::Resolve_AuthoringFamily
// Binding.strSlotId가 "meshModel"인 분기에서는 EFFECT_AUTHORING_FAMILY::MESH_PARTICLE 값을 반환한다.
inline EFFECT_AUTHORING_FAMILY Resolve_EffectToolAuthoringFamily(const EFFECT_ELEMENT_DESC& Element)
{
	switch (Element.eKind)
	{
	case EFFECT_ELEMENT_KIND::MESH:
		return EFFECT_AUTHORING_FAMILY::MESH;
	case EFFECT_ELEMENT_KIND::SPRITE:
		return EFFECT_AUTHORING_FAMILY::SPRITE;
	case EFFECT_ELEMENT_KIND::PARTICLE:
		for (const EFFECT_RESOURCE_BINDING_DESC& Binding : Element.ResourceBindings)
		{
			if (Binding.strSlotId == "meshModel")
			{
				return EFFECT_AUTHORING_FAMILY::MESH_PARTICLE;
			}
		}
		return EFFECT_AUTHORING_FAMILY::SPRITE_PARTICLE;
	case EFFECT_ELEMENT_KIND::DECAL:
		return EFFECT_AUTHORING_FAMILY::LOCAL_DECAL;
	case EFFECT_ELEMENT_KIND::TRAIL:
		return EFFECT_AUTHORING_FAMILY::TRAIL_RIBBON;
	case EFFECT_ELEMENT_KIND::LIGHT:
		return EFFECT_AUTHORING_FAMILY::PRESENTATION_LIGHT;
	case EFFECT_ELEMENT_KIND::SCREEN_POST:
		return EFFECT_AUTHORING_FAMILY::PRESENTATION_SCREEN_POST;
	case EFFECT_ELEMENT_KIND::END:
	default:
		return EFFECT_AUTHORING_FAMILY::END;
	}
}

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 EffectToolDetail::AuthoringFamily_Label
// eFamily의 EFFECT_AUTHORING_FAMILY::MESH 분기는 "Mesh"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
inline const char_t* Get_EffectToolAuthoringFamilyLabel(const EFFECT_AUTHORING_FAMILY eFamily)
{
	// 판단 1. eFamily의 각 값에 대응하는 문자열을 여기서 선택한다. EFFECT_AUTHORING_FAMILY::MESH에는 "Mesh"이 대응한다.
	switch (eFamily)
	{
	case EFFECT_AUTHORING_FAMILY::MESH:
		return "Mesh";
	case EFFECT_AUTHORING_FAMILY::SPRITE:
		return "Sprite";
	case EFFECT_AUTHORING_FAMILY::MESH_PARTICLE:
		return "Mesh Particle";
	case EFFECT_AUTHORING_FAMILY::SPRITE_PARTICLE:
		return "Sprite Particle";
	case EFFECT_AUTHORING_FAMILY::LOCAL_DECAL:
		return "Local Decal";
	case EFFECT_AUTHORING_FAMILY::TRAIL_RIBBON:
		return "Trail / Ribbon";
	case EFFECT_AUTHORING_FAMILY::PRESENTATION_LIGHT:
		return "Presentation Light";
	case EFFECT_AUTHORING_FAMILY::PRESENTATION_SCREEN_POST:
		return "Presentation Screen Post";
	case EFFECT_AUTHORING_FAMILY::END:
	default:
		return "Invalid";
	}
}

// 호출 위치 · Effect_Tool_Detail.cpp의 EffectToolDetail::Is_ElementPreviewAdmitted
// Element.bVisible가 유효해야 Is_EffectPresentationExecutionTarget의 결과를 돌려준다. 조건이 맞지 않으면 false를 반환한다.
inline bool_t Is_EffectToolPresentationPreviewAdmitted(const EFFECT_ELEMENT_DESC& Element)
{
	if (!Element.bVisible)
	{
		return false;
	}
	return Is_EffectPresentationExecutionTarget(Element);
}

/* 서버는 기본 공격 콤보와 홀드의 시작·충전·해제에 같은
   단계 인덱스를 쓴다. 제품 문서는 단계마다 보관하고, 도구는
   동작의 의미로 이름을 붙인다. 오래된 baN 접미사만
   보고 홀드 세 단계를 기본 공격 세 번으로 표시하면 안
   된다. */
enum class EFFECT_TOOL_SKILL_PHASE_ROLE : uint8_t
{
	EFFECT,
	BASIC_ATTACK,
	HOLD_START,
	HOLD_CHARGE,
	HOLD_RELEASE,
	STAGE
};

// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Build_AllEffects_PhaseLabel (iStageCount에 Skill.iComboStageCount 전달)
// 1u 값이 iStageCount 미만인 경우 EFFECT_TOOL_SKILL_PHASE_ROLE::STAGE : EFFECT_TOOL_SKILL_PHASE_ROLE:를 반환한다. 그 밖에는 EFFECT를 반환한다.
constexpr EFFECT_TOOL_SKILL_PHASE_ROLE Resolve_EffectToolSkillPhaseRole(
	const LostArk::Shared::PLAYER_SKILL_KIND eSkillKind, const size_t iStageIndex, const size_t iStageCount) noexcept
{
	if (LostArk::Shared::PLAYER_SKILL_KIND::COMBO == eSkillKind)
	{
		return EFFECT_TOOL_SKILL_PHASE_ROLE::BASIC_ATTACK;
	}
	if (LostArk::Shared::PLAYER_SKILL_KIND::HOLD == eSkillKind && 1u < iStageCount && iStageIndex < iStageCount)
	{
		if (0u == iStageIndex)
		{
			return EFFECT_TOOL_SKILL_PHASE_ROLE::HOLD_START;
		}
		if (iStageIndex + 1u == iStageCount)
		{
			return EFFECT_TOOL_SKILL_PHASE_ROLE::HOLD_RELEASE;
		}
		return EFFECT_TOOL_SKILL_PHASE_ROLE::HOLD_CHARGE;
	}
	return 1u < iStageCount ? EFFECT_TOOL_SKILL_PHASE_ROLE::STAGE : EFFECT_TOOL_SKILL_PHASE_ROLE::EFFECT;
}

// 직접 호출 · CEffect_Tool::Build_AllEffects_PhaseLabel(Effect_Tool_AllEffects.cpp)
// eRole의 EFFECT_TOOL_SKILL_PHASE_ROLE::BASIC_ATTACK 분기는 "BA"로 대응한다. 별도 분기가 없는 값은 "Effect"를 반환한다.
constexpr string_view EffectToolSkillPhaseRoleLabel(const EFFECT_TOOL_SKILL_PHASE_ROLE eRole) noexcept
{
	// 판단 1. eRole의 각 값에 대응하는 문자열을 여기서 선택한다. EFFECT_TOOL_SKILL_PHASE_ROLE::STAGE에는 "Stage"이 대응한다.
	switch (eRole)
	{
	case EFFECT_TOOL_SKILL_PHASE_ROLE::BASIC_ATTACK:
		return "BA";
	case EFFECT_TOOL_SKILL_PHASE_ROLE::HOLD_START:
		return "Hold Start";
	case EFFECT_TOOL_SKILL_PHASE_ROLE::HOLD_CHARGE:
		return "Hold Charge";
	case EFFECT_TOOL_SKILL_PHASE_ROLE::HOLD_RELEASE:
		return "Hold Release";
	case EFFECT_TOOL_SKILL_PHASE_ROLE::STAGE:
		return "Stage";
	case EFFECT_TOOL_SKILL_PHASE_ROLE::EFFECT:
	default:
		return "Effect";
	}
}

// 제품 큐의 시각 프로그램 투영이 존재하는지에 따라 실행 시각 프로그램과 저작 문서 중 읽을 소스를 정한다.
constexpr EFFECT_DOCUMENT_SOURCE Resolve_ProductCueDocumentSource(const bool_t bHasVisualProgramProjection) noexcept
{
	return bHasVisualProgramProjection ? EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM
									   : EFFECT_DOCUMENT_SOURCE::AUTHORED;
}

class CEffect_Tool final : public ICompositionWorkbenchSession
{
public:
	// 프레임 진행과 편집 창 출력

public:
	CEffect_Tool(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		shared_ptr<CCharacterPreviewPanel> pCharacterPreviewPanel,
		CBalanceTool* pBalanceTool = nullptr);
	~CEffect_Tool() override;

	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	void Update(f32_t fTimeDelta);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_EffectV1
	void Render(bool showSequenceWindows = true);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	bool Has_ActivePreviewOrJob() const;

private:
	// 생성 draft와 기존 Element 변경 draft는 preview pivot과 독립이다. 선택 당시 모델의
	// 수명/세대를 함께 보관해 모델 교체 뒤 같은 본 이름을 다른 소유자에 잘못 적용하지 않는다.
	// Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ElementAnchorDraft에서 bBoneFollow·iTargetGeneration 필드에 값을 기록한다.
	// Effect_Tool_Editing.cpp의 CEffect_Tool::Try_ApplyElementAnchorDraft에서 strBoneName 값을 읽는다.
	struct ELEMENT_ANCHOR_DRAFT final
	{
		bool_t bBoneFollow = false;
		string strBoneName;
		string strOwnerAssetName;
		weak_ptr<Engine::CModel> pOwnerModel;
		uint64_t iTargetGeneration = 0u;
		array<char_t, 129> BoneFilter{};
	};

	// Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource에서 strAssetId 값을 읽는다.
	struct EFFECT_RESOURCE_CATALOG_ENTRY final
	{
		string strAssetId;
		string strDomainId;
		string strCategory;
		EFFECT_RESOURCE_FILE_KIND eFileKind = EFFECT_RESOURCE_FILE_KIND::END;
	};

	// Effect_Tool_Editing.cpp의 CEffect_Tool::Refresh_ResourceCatalog에서 strDomainId 필드에 값을 기록한다.
	// Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid에서 strDomainId 값을 읽는다.
	struct EFFECT_RESOURCE_DOMAIN_CATALOG final
	{
		string strDomainId;
		array<vector<string>, static_cast<size_t>(EFFECT_RESOURCE_FILE_KIND::END)> Categories;
		array<size_t, static_cast<size_t>(EFFECT_RESOURCE_FILE_KIND::END)> ResourceCounts{};
	};

	// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_AllEffects에서 ProductCues·Skill 필드에 값을 기록한다.
	// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_AllEffects에서 ProductCues·Skill 값을 읽는다.
	struct EFFECT_SKILL_TREE_ENTRY final
	{
		// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_AllEffects에서 Clip·Cue 필드에 값을 기록한다.
		// Effect_Tool_AllEffects.cpp의 CEffect_Tool::Build_AllEffects_PhaseLabel에서 Cue·iStageIndex 값을 읽는다.
		struct PRODUCT_CUE final
		{
			ANIMATION_EFFECT_CUE Cue;
			ANIMATION_SKILL_CLIP Clip;
			size_t iBoundClipOrdinal = 0u;
			size_t iStageIndex = 0u;
			size_t iStageClipIndex = 0u;
		};

		PLAYER_SKILL_DEFINITION Skill;
		vector<PRODUCT_CUE> ProductCues;
		size_t iSourceReferenceCount = 0u;
		size_t iImportedReferenceCount = 0u;
		size_t iEmptySourceReferenceCount = 0u;
	};

	// Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectProductCue에서 ProductCue·eCharacterClass 필드에 값을 기록한다.
	struct EFFECT_PRODUCT_PREVIEW final
	{
		LostArk::Shared::CHARACTER_CLASS_ID eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
		LostArk::Shared::SKILL_ID iSkillId = LostArk::Shared::INVALID_SKILL_ID;
		EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE ProductCue;
	};

	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Build_ValtanProductPreview에서 Clip·Cue 필드에 값을 기록한다.
	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Play_ValtanProductCue에서 Clip·Cue 값을 읽는다.
	struct VALTAN_PRODUCT_PREVIEW final
	{
		VALTAN_CLIP_OCCURRENCE_VIEW Clip;
		VALTAN_PRODUCT_EFFECT_CUE_VIEW Cue;
		/* 큐의 시각은 원본 클립 기준이고 전체 패턴 시간은
		   Valtan.pattern.json이 정한다. 선택한 분기의 재생 순서와
		   단계·클립 시작 오프셋을 함께 보관해야 탐색·일시정지·부착
		   위치 이력·큐 표시가 같은 패턴 시각을 사용한다. */
		vector<VALTAN_CLIP_OCCURRENCE_VIEW> TimelineClips;
		uint32_t iTimelineDurationMs = 0u;
		uint32_t iOwningStageTimelineOffsetMs = 0u;
		uint32_t iOwningClipTimelineOffsetMs = 0u;
		bool_t bEditorSourceClip = false;
	};

	enum class VALTAN_PATTERN_EFFECT_SELECTION_KIND : uint8_t
	{
		DRAFT_ATTACHED,
		PRODUCT_CUE_LINK,
		END
	};

	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode에서 bV1Alias·eKind 필드에 값을 기록한다.
	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_DeleteValtanPatternDraftEffect에서 strPatternId 값을 읽는다.
	struct VALTAN_PATTERN_EFFECT_SELECTION final
	{
		VALTAN_PATTERN_EFFECT_SELECTION_KIND eKind = VALTAN_PATTERN_EFFECT_SELECTION_KIND::END;
		string strPatternId;
		string strEffectAssetId;
		vector<string> CueIds;
		bool_t bV1Alias = false;
	};

	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_UnlinkValtanPatternProductEffect에서 Selection·hProcess 필드에 값을 기록한다.
	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Update_ValtanPatternProductEffectUnlink에서 Selection 값을 읽는다.
	struct VALTAN_PATTERN_PRODUCT_UNLINK_OPERATION final
	{
		HANDLE hProcess = nullptr;
		uint64_t iStartedTickMs = 0u;
		bool_t bSlowNoticeShown = false;
		VALTAN_PATTERN_EFFECT_SELECTION Selection;
	};

	// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Ensure_DataFileDocumentParsed에서 bDocumentParseAttempted·pParsedDocument 필드에 값을 기록한다.
	// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles에서 eSource·strAssetId 값을 읽는다.
	struct EFFECT_DATA_FILE_ENTRY final
	{
		string strAssetId;
		string strDomainId;
		std::filesystem::path Path;
		EFFECT_DOCUMENT_SOURCE eSource = EFFECT_DOCUMENT_SOURCE::END;
		shared_ptr<const EFFECT_DOCUMENT_DESC> pParsedDocument;
		bool_t bDocumentParseAttempted = false;
		string strDocumentParseStatus;
	};

	enum class EFFECT_DOCUMENT_PREVIEW_INTENT : uint8_t
	{
		SYNCHRONIZED_PRODUCT,
		VALTAN_PATTERN_DRAFT,
		STANDALONE_EFFECT,
		STATIC_AREA_PLACEMENT,
		END
	};

	// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_DirectAuthoredEditableIndex에서 LastWriteTime·Path 필드에 값을 기록한다.
	// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Resolve_DirectAuthoredEditablePath에서 bTestSourceFreshnessValid·bIdentityValid 값을 읽는다.
	struct DIRECT_AUTHORED_EDITABLE_ENTRY final
	{
		std::filesystem::path Path;
		bool_t bRegistryBoundTestOnly = false;
		bool_t bTestSourceFreshnessValid = true;
		string strSourceEffectAssetId;
		std::filesystem::path SourceDocumentPath;
		string strSourceDocumentRawSha256;
		std::filesystem::file_time_type LastWriteTime{};
		uint64_t iFileSize = 0u;
		bool_t bIdentityObserved = false;
		bool_t bIdentityValid = false;
		string strStatus;
	};

	// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Validate_ActiveRegistryBoundTestFreshness에서 DocumentPath·SourceDocumentPath 값을 읽는다.
	struct REGISTRY_BOUND_TEST_PROVENANCE final
	{
		string strEffectAssetId;
		std::filesystem::path DocumentPath;
		string strSourceEffectAssetId;
		std::filesystem::path SourceDocumentPath;
		string strSourceDocumentRawSha256;
	};

	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_PlayValtanCombatObjectIndependentEffect에서 iInstanceCount·iLifetimeMs 필드에 값을 기록한다.
	struct VALTAN_COMBAT_OBJECT_INDEPENDENT_PREVIEW final
	{
		string strIndependentEffectId;
		string strEffectAssetId;
		string strOwnerPatternId;
		string strOwnerStageId;
		string strOwnerActionId;
		uint32_t iInstanceCount = 0u;
		uint32_t iLifetimeMs = 0u;
		uint32_t iTimelineDurationMs = 0u;
		uint64_t iTargetGeneration = 0u;
		weak_ptr<CValtan> pBoss;
	};

	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_OpenValtanAuthoredEffect에서 ValtanClip·ValtanCue 필드에 값을 기록한다.
	// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Execute_PendingDocumentLoad에서 ValtanProductPreview·strSelectionId 값을 읽는다.
	struct PENDING_DOCUMENT_LOAD final
	{
		std::filesystem::path Path;
		string strSelectionId;
		EFFECT_DOCUMENT_SOURCE eSource = EFFECT_DOCUMENT_SOURCE::END;
		EFFECT_DOCUMENT_PREVIEW_INTENT ePreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT;
		string strValtanPatternId;
		string strValtanIndependentEffectId;
		VALTAN_PATTERN_PREVIEW_PATH eValtanPatternPreviewPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
		string strElementSelectionId;
		string strModelCueSelectionId;
		bool_t bPreviewAtPlacementAfterLoad = false;
		bool_t bPlayCompleteAfterLoad = false;
		optional<VALTAN_CLIP_OCCURRENCE_VIEW> ValtanClip;
		optional<VALTAN_PRODUCT_EFFECT_CUE_VIEW> ValtanCue;
		optional<VALTAN_PRODUCT_PREVIEW> ValtanProductPreview;
		optional<vector<VALTAN_CLIP_OCCURRENCE_VIEW>> ValtanReferenceClips;
		uint32_t iValtanWorldOwnerStageDurationMs = 0u;
		uint32_t iValtanReferenceEffectStartMs = 0u;
		// 원본 문서는 열 수 있어도 선택 Pattern의 재생 근거가 없을 수 있다. Save/Discard
		// 대기를 지나도 이 실패를 보존해 일반 Root timeline으로 정상 재생을 위장하지 않는다.
		string strPreviewSourceError;
	};

	// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_UnifiedEffectCache에서 Document·LastWriteTime 필드에 값을 기록한다.
	// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_UnifiedEffectCache에서 bPreviewReady·bValid 값을 읽는다.
	struct UNIFIED_EFFECT_CACHE final
	{
		std::filesystem::path Path;
		std::filesystem::file_time_type LastWriteTime{};
		uint64_t iFileSize = 0u;
		bool_t bObserved = false;
		bool_t bExists = false;
		bool_t bValid = false;
		bool_t bDrawable = false;
		bool_t bPreviewReady = false;
		EFFECT_DOCUMENT_DESC Document;
		string strDrawableError;
		string strPreviewReadinessError;
		string strStatus;
	};

	/* 플레이어 클립은 기존 미리보기 반복 설정을 따른다. 발탄 V2
	   클립은 원본에서 지정한 재생 구간과 반복 여부도 보관한다. */
	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Play_ValtanStageSequence에서 bHasExplicitLoopPolicy·bLoop 필드에 값을 기록한다.
	// Effect_Tool_Playback.cpp의 CEffect_Tool::Seek_SynchronizedAnimationSequence에서 bHasExplicitLoopPolicy·bLoop 값을 읽는다.
	struct SYNCHRONIZED_ANIMATION_CLIP final
	{
		string strClipName;
		uint32_t iPlayMs = 0u;
		f32_t fPlayRate = 1.f;
		uint32_t iSourceStartMs = 0u;
		uint32_t iAuthoringWallMs = 0u;
		bool_t bLoop = false;
		bool_t bHasExplicitLoopPolicy = false;
		/* 서버의 콤보 단계가 클립보다 길면 시험 재생에서 다음 단계까지 클립의
		   마지막 자세를 유지한다. 이 대기 시간은 저작 도구가 사용한다. */
		f32_t fHoldAfterSeconds = 0.f;

		// CEffect_Tool::SYNCHRONIZED_ANIMATION_CLIP의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
		SYNCHRONIZED_ANIMATION_CLIP() = default;
		// 선택한 클립 이름·재생 시간(밀리초)·재생 배율로 시퀀스 동기화 항목을 초기화한다.
		SYNCHRONIZED_ANIMATION_CLIP(string ClipName, uint32_t iClipPlayMs, f32_t fClipPlayRate)
			: strClipName(std::move(ClipName)), iPlayMs(iClipPlayMs), fPlayRate(fClipPlayRate)
		{
		}
		// 스킬의 클립 이름·재생 시간·배율과 원본 시작 시각(밀리초)을 동기화용 항목에 복사한다.
		SYNCHRONIZED_ANIMATION_CLIP(const ANIMATION_SKILL_CLIP& Clip)
			: strClipName(Clip.strClipName), iPlayMs(Clip.iPlayMs), fPlayRate(Clip.fPlayRate),
			  iSourceStartMs(Clip.iSourceStartMs)
		{
		}
	};

	// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_DirectAuthoredEditableIndex에서 Path·bProductOwnerJoined 필드에 값을 기록한다.
	// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_DirectAuthoredEditableIndex에서 Path·bProductOwnerJoined 값을 읽는다.
	struct UNIFIED_EFFECT_CANDIDATE_BINDING final
	{
		LostArk::Shared::CHARACTER_CLASS_ID eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
		LostArk::Shared::SKILL_ID iSkillId = LostArk::Shared::INVALID_SKILL_ID;
		size_t iStageIndex = 0u;
		size_t iStageClipIndex = 0u;
		string strClipName;
		string strEffectAssetId;
		string strLegacyProductEffectAssetId;
		std::filesystem::path Path;
		/* 현재 PlayerSkills 게시 데이터를 연결하지 못해도 에셋 ID로 편집 목록을
		   묶을 수 있다. 이 상태는 Product Play에서만 검사한다. 원본을 직접
		   여는 Open Editor는 해당 파일을 그대로 연다. */
		bool_t bProductOwnerJoined = false;
	};

	enum class ARTIST_F_PREPARATION_STATE : uint8_t
	{
		UNATTEMPTED,
		READY,
		FAILED
	};

	// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_OpenVisualProgramElementForAuthoring에서 GenericElement·pProjection 필드에 값을 기록한다.
	// Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateElementDraft에서 SourceRuntimeDocument 값을 읽는다.
	struct SOURCE_ELEMENT_PRESET_SELECTION final
	{
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection;
		EFFECT_ELEMENT_DESC GenericElement;
		// 원본 실행 보존 모드는 현재 문서를 바꾸지 않고 검증된 한 emitter와 모델 입력만 draft에 보관한다.
		bool_t bPreserveSourceRuntime = false;
		optional<EFFECT_DOCUMENT_DESC> SourceRuntimeDocument;
		string strSourceEffectAssetId;
		string strOccurrenceId;
		string strRowSha256;
		string strTargetElementId;
		string strSourceRecordId;
		string strSourceFamily;
	};

public:
	// 등록 시 준비한 기본 이펙트 시퀀서를 독립 창과 공유한다. 셸은 패널 배치만 소유한다.
	ISequencerDocument& Get_EditCommands() noexcept override;
	bool Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status) override;
	void Begin_WorkbenchFrame() override;
	void Render_ContentPane(COMPOSITION_WORKBENCH_PANE pane) override;
	void Render_SelectedBoxDetail(BOX_DETAIL_HOST host) override;
	void End_WorkbenchFrame() override
	{
	}
	void On_WorkbenchDeactivated() override;
	bool Consume_EffectSourceEditorRequest()
	{
		return std::exchange(m_Sequencer.bOpenSourceEditor, false);
	}

	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Connect_EffectWorkspace
	void Configure_AuthoringWorkspace(CKoukuSaydonPresentationPlayer* player);
	using KOUKU_PATTERN_PREVIEW_PROVIDER = function<bool(const string&, EFFECT_TOOL_KOUKU_PATTERN_PREVIEW&, string&)>;
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Connect_EffectWorkspace
	// provider의 내용을 m_Sequencer.KoukuPatternPreviewProvider로 이동해 보관한다.
	void Set_KoukuPatternPreviewProvider(KOUKU_PATTERN_PREVIEW_PROVIDER provider)
	{
		m_Sequencer.KoukuPatternPreviewProvider = std::move(provider);
	}
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::On_KoukuPatternPreviewRequested
	// staged의 값을 출력 참조 context로 옮긴다.
	static bool Build_KoukuPatternPreviewContext(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const string& patternId,
		const string& occurrenceId,
		const string& effectId,
		EFFECT_TOOL_KOUKU_PATTERN_PREVIEW& context,
		string& status);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Configure_AuthoringWorkspace
	shared_ptr<CEffectAuthoringSequencer> Create_CompositionSequencer(const char* sequenceId);

	// 시퀀서는 재생 시점에 원본 문서를 조회하고 생성한 배치만 같은 툴에 돌려준다.
	bool Resolve_AuthoringOccurrenceDocument(
		const EFFECT_RESOURCE_KEY& key, EFFECT_DOCUMENT_DESC& document, string& error) const;
	bool Create_AuthoringOccurrence(
		const EFFECT_RESOURCE_KEY& key,
		const vector<string>& elementIds,
		const float4x4_t& root,
		shared_ptr<CEffectObject>& object,
		uint32_t& previewStartMs,
		uint32_t& previewEndMs,
		string& error);
	void Release_AuthoringOccurrence(const shared_ptr<CEffectObject>& object);
	bool Resolve_AuthoringSourceAnchors(
		const shared_ptr<CEffectObject>& object,
		const float4x4_t& root,
		bool useKouku,
		float seconds,
		unordered_map<string, float4x4_t>& anchors,
		string& error);
	void Render_CompositionResourceTree();
	// 대표 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Deactivate_Authoring
	void Set_AuthoringPlayer(CKoukuSaydonPresentationPlayer* player);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	void Set_AuthoringCamera(const shared_ptr<Engine::CCamera>& camera);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	void Update_AuthoringWorkspace(float dt, bool active);
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameInput
	bool Update_AuthoringPlacementInput(bool active);
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::~CEffect_Tool
	void Deactivate_AuthoringWorkspace();
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie
	bool Open_AuthoringResource(const EFFECT_RESOURCE_KEY& key);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_AuthoringResourceTree
	bool Preview_EffectResource(const EFFECT_RESOURCE_KEY& key, string& status, uint32_t savedDurationMs = 0u);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_EffectV1
	bool Consume_AuthoringInteraction();
	// Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_World에서 classId 값을 읽는다.
	struct CLASS_MOVIE_RESOURCE_ROW final
	{
		string classId, label;
	};
	// 활성 레벨이 허용한 목록을 공급한다. 브라우저는 선택한 무비를 열어 달라는 요청만 보관한다.
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	void Set_ClassMovieResources(vector<CLASS_MOVIE_RESOURCE_ROW> movies)
	{
		m_ClassMovieResources = std::move(movies);
	}
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	bool Consume_ClassMovieEditorRequest(string& classId);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	bool Consume_WorldMotionRequest(COMPOSITION_ANIMATION_RESOURCE& resource);
	// 저장된 Effect의 새 invocation은 MainApp을 거쳐 기존 Pattern Workbench가 소유한다.
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	bool Consume_ValtanPatternEffectAppendRequest(string& patternId, string& effectAssetId);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	void Set_ValtanPatternEffectAppendStatus(bool succeeded, string status);
	// ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor에서 active·available 필드에 값을 기록한다.
	// Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_ClassMovieControls에서 active·clockMs 값을 읽는다.
	struct CLASS_MOVIE_STATE final
	{
		bool available = false, active = false, paused = false, loop = false;
		double clockMs = 0., durationMs = 0., playbackRate = 1.;
		bool selectionActive = false, selectionRepeat = false;
		string status;
	};
	// ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor에서 clearPreviews·inspection 필드에 값을 기록한다.
	// Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie에서 state·timeline 값을 읽는다.
	struct CLASS_MOVIE_CALLBACKS final
	{
		function<CLASS_MOVIE_STATE(const string&)> state;
		function<shared_ptr<const CLASS_MOVIE_TIMELINE>(const string&, bool)> timeline;
		function<bool(const string&, string&)> play;
		function<bool(const string&, bool, double, string&)> seek;
		function<void(bool)> pause;
		function<void()> stop;
		function<bool(const EFFECT_DOCUMENT_DESC&, string&)> preview;
		// 무비를 그릴 때 적용하는 표시 집합이다. 집합이 비면 모든 Element를 숨기며 문서의 요소는 보존한다.
		function<bool(const EFFECT_DOCUMENT_DESC&, const vector<string>&, string&)> previewVisibility;
		// 레벨이 선택한 occurrence와 원본·무비 시간 변환, 반복 시각을 함께 관리한다.
		function<bool(
			const string&,
			bool,
			const EFFECT_DOCUMENT_DESC&,
			const EFFECT_DOCUMENT_DESC&,
			const vector<string>&,
			double,
			double,
			bool,
			string&)>
			playSelection;
		function<bool(
			const EFFECT_DOCUMENT_DESC&, const EFFECT_DOCUMENT_DESC&, const vector<string>&, double, double, string&)>
			previewSelection;
		function<bool(double)> setPlaybackRate;
		function<bool(const string&, string&)> selectEffectOccurrence;
		function<bool(string&)> clearPreviews;
		CLASS_MOVIE_INSPECTION_CALLBACKS inspection;
	};
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor
	// callbacks의 내용을 m_ClassMovieCallbacks로 이동해 보관한다.
	void Set_ClassMovieCallbacks(CLASS_MOVIE_CALLBACKS callbacks)
	{
		m_ClassMovieCallbacks = std::move(callbacks);
	}
	bool Open_ClassMovie(const string& classId, bool loop = false, const string& effectId = {});
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_LoadDocumentPathStaged
	bool Refresh_OpenEffectTimeline(
		bool refreshPreparedTarget = false, const vector<VALTAN_CLIP_OCCURRENCE_VIEW>* valtanClips = nullptr);
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_World
	bool Play_ClassMovie();
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_SequencerMovieCallbacks
	// m_strClassMovieId 값이 classId와 같은 경우 그리고 classId가 비어 있지 않은 경우 true를 반환한다.
	bool Is_EditingClassMovie(const string& classId) const
	{
		return m_strClassMovieId == classId && !classId.empty();
	}
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie
	bool End_ClassMovieEditing();
	/* Composition Save가 확정한 revision의 영수증을 큐에 넣는다.
       Effect 창이 닫혀도 Update에서 저장 결과를 처리해야 한다. */
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Connect_EffectWorkspace
	void Request_ValtanGraphRefresh(const string& strExpectedSourceRevision);
	bool_t Open_ValtanAllEffectsWorkspace();
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests (반환값을 bOpened에 저장)
	bool_t Open_ValtanProductEffect(const EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST& Request);
	/* All Effects는 V1과 V2 리소스를 한 목록에서 찾는다. V1
	   요청은 여기서 열고 V2 요청은 프레임 관리 경로를 통해 V2 소유자에게
	   전달하므로 선택한 버전의 저장 형식을 사용한다. */
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	bool_t Consume_TypedEffectResourceOpenRequest(EFFECT_RESOURCE_KEY& OutKey);

private:
	// Effect Tool | 열린 문서의 요소 트리와 재생·부착 편집.
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	void Render_ClassMovieControls(bool showEffects = true);
	// 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_ClassMovieControls
	void Render_CinematicElementList();
	// 프리뷰 시계는 한 소유자만 진행한다. 타깃 준비 실패 또는 다른 도구의 재생 중에는 여기서 멈춘다.
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update
	bool_t Update_EffectTool_PreviewOwner();
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update
	bool_t Update_EffectTool_PreviewTarget(f32_t fTimeDelta, bool_t& bTimelineRebound);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update
	void Update_EffectTool_Playback(f32_t fTimeDelta, bool_t bSkipPreviewAdvance, bool_t bTimelineRebound);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update_EffectTool_Playback
	void Update_EffectTool_WorldPreview(bool_t bSeekAfterLoop, f32_t fSequentialAdvance);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render
	void Render_EffectToolWindow();
	void Render_ModelViewWindow();
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	void Render_AnchorBoneSelector(const shared_ptr<Engine::CModel>& model);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render_EffectToolWindow
	void Render_SelectedElementFollowControls();
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render_MeshAuthoringWorkbench
	void Render_ElementAnchorDraft(ELEMENT_ANCHOR_DRAFT& Draft, bool_t bCanFollow);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render_EffectToolWindow
	void Render_ActiveAuthoredEffectTree();
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	void Render_ActiveAuthoredElementRow(const EFFECT_ELEMENT_DESC& element, size_t ordinal);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	void Render_CurrentEffectAttachmentGroups();
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	void Render_OwnerControlEditor();
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	void Render_ProjectileDestinationControls();
	void Render_LoadedEffectContents();
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_LoadedEffectContents
	bool_t Render_ManualElementGroups(
		const EFFECT_DOCUMENT_DESC& Document, const string& strEffectAssetId, bool_t bDefaultOpen);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render_EffectToolWindow
	void Render_PendingDocumentLoadModal();
	void Render_EffectTypeSelector();
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render_EffectToolWindow
	void Render_MeshAuthoringWorkbench();
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render_EffectToolWindow
	void Render_ResourceSlots(bool_t bMeshAuthoringDraft);
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render_EffectToolWindow
	void Render_ResourceGrid(bool_t bMeshAuthoringDraft);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	void Render_AnimationControls(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_ClassMovieControls
	void Render_DocumentHistoryControls();

	// Effect Detail | 선택한 요소·모듈의 초안을 표시하고 적용.
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render
	void Render_EffectDetailWindow();
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	void Render_ValtanPatternEffectAppendCommands();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	void Render_AuthoringSessionBar();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	void Render_ParticleSystemDetail();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	void Render_Detail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_CompositionDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_TransformDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_ColorDetail(
		EFFECT_DETAIL_DESC& Detail,
		bool_t& bChanged,
		bool_t bHasEmissiveRadianceInput,
		bool_t bParticleMasterNamedEmission,
		bool_t bLockProjectTunedCarrierColor);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_LinearRevealDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_UVDetail(EFFECT_DETAIL_DESC& Detail, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_UVKeyframes(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_TimingDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_SizeDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_ParticleDomainDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_AuthoringMaterialParameters
	bool_t Render_MaterialDomainDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_AuthoringMaterialParameters
	bool_t Render_ProjectTunedSurfaceParameters(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_AuthoringMaterialParameters(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_KindDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);
	void Render_SelectedVisualProgramEvidence() const;
	void Render_SelectionPath() const;
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	void Render_SkillSelectionDetail();
	void Render_AssemblyHierarchy(const string& strEffectAssetId);
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_ProductCue
	void Render_VisualProgramAuthoring(const EFFECT_SKILL_TREE_ENTRY& Entry, size_t iCueIndex);
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_Character
	void Render_ArtistFCoreAuthoring();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	void Render_ModelCueDetail();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	void Render_ComponentSelectionDetail();
	void Render_EmitterSelectionDetail();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
	void Render_LerpDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged, bool_t bLockProjectTunedCarrierColor);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	void Render_RuntimeOccurrenceDetail();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	void Render_EffectDetail_Footer();

	// All Effects | 분류 선택 → 목록 갱신 → Effect 열기.
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffectsWindow
	void Render_NewEffectCommands();
	// All Effects는 표시할 때 색인을 준비하고 선택한 분류만 펼친다. 문서는 Open/Play에서 읽는다.
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render
	void Render_AllEffectsWindow();
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffectsWindow
	void Update_AllEffects_Catalog();
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffectsWindow
	void Render_AllEffects_ShowCategory();
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_ShowCategory
	void Update_AllEffects_RefreshCategory();
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffectsWindow
	void Render_AllEffects_UnfoldCategory(const string& Search);
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_UnfoldCategory
	void Render_AllEffects_World(const string& Search);
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_UnfoldCategory
	void Render_AllEffects_Character(const string& Search);
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_Character
	static string Build_AllEffects_PhaseLabel(
		const PLAYER_SKILL_DEFINITION& Skill, const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Cue, bool_t bIncludeClip);
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_Character
	void Render_AllEffects_ProductCue(
		const PLAYER_SKILL_DEFINITION& Skill,
		const EFFECT_SKILL_TREE_ENTRY& Entry,
		const vector<const UNIFIED_EFFECT_CANDIDATE_BINDING*>& SavedBindings,
		size_t iCue);
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_UnfoldCategory
	void Render_SavedAuthoredEffectSection(const string& strSearch, bool_t bWorld);
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_UnfoldCategory
	void Render_ValtanPatternTreeSection(const string& strSearch);
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanPatternTreeSection
	void Render_ValtanProductFallbackSection(const string& strSearch);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode
	void Render_ValtanExactAuthoredSourceSection(const string& strSearch, const string& strPatternId = {});
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanPatternTreeSection
	void Render_ValtanEffectResourceSection(const string& strSearch);
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanPatternTreeSection
	void Render_ValtanCinematicEffectSection(const string& strSearch);
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanPatternTreeSection
	void Render_ValtanAreaStaticEffectSection(const string& strSearch);
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_World
	void Render_ValtanEtherPickupSection(const string& strSearch);
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanPatternTreeSection
	void Render_ValtanPatternNode(
		const VALTAN_PATTERN_VIEW& Pattern, const char_t* pGroupLabel, const string& strSearch);
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanPatternTreeSection
	void Render_ValtanIndependentEffectNode(const VALTAN_INDEPENDENT_EFFECT_VIEW& Effect, const string& strSearch);
	void Render_ValtanStageRow(const VALTAN_STAGE_VIEW& Stage);
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanStageRow
	void Render_ValtanClipOccurrence(
		const VALTAN_STAGE_VIEW& Stage, const VALTAN_CLIP_OCCURRENCE_VIEW& Clip, size_t iClipOrdinal);
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanClipOccurrence
	void Render_ValtanProductCue(
		const VALTAN_CLIP_OCCURRENCE_VIEW& Clip, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue, size_t iCueOrdinal);
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_Character
	void Render_UnifiedEffectTree(
		const UNIFIED_EFFECT_CACHE& Cache,
		const string& strFallbackDisplayName,
		const VALTAN_CLIP_OCCURRENCE_VIEW* pValtanClip = nullptr,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pValtanCue = nullptr);
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_ProductCue (strProductEffectId에 Cue.Cue.strEffectAssetId 전달)
	void Render_RecoveryEffectForProduct(const string& strProductEffectId);

	// Data Files | 저작 도메인의 저장 파일 → 선택 요소 → Append.
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render
	void Render_DataFilesWindow();
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFilesWindow
	void Render_AuthoringResourceTree(bool embedded);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	void Render_AuthoringCommands();
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
	bool Render_WorldObjectResourceGrid(bool draft);
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFilesWindow
	void Render_DataFiles_DocumentCommands();
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFilesWindow (반환값을 authoredIds에 저장)
	unordered_set<string> Collect_DataFiles_AuthoredIds() const;
	// 대표 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFiles_Selection
	static bool Is_DataFiles_MigrationReference(
		const EFFECT_DATA_FILE_ENTRY& DataFile, const unordered_set<string>& AuthoredAssetIds);
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFilesWindow
	void Render_DataFiles_SavedEffects(const string& Search, const unordered_set<string>& AuthoredAssetIds);
	// 대표 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFiles_Selection
	void Open_DataFiles_SavedEffect(const EFFECT_DATA_FILE_ENTRY& Entry);
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFiles_SavedEffects
	// pSkill의 ProductCues·Skill 값을 입력으로 사용한다.
	void Render_DataFiles_SavedEffectRow(EFFECT_DATA_FILE_ENTRY& DataFile, const EFFECT_SKILL_TREE_ENTRY* pSkill);
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFilesWindow
	void Render_DataFiles_Selection(const unordered_set<string>& AuthoredAssetIds);
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFilesWindow
	void Render_DataFiles_References(const string& Search);

	// Sequencer | 현재 문서와 도구가 함께 사용하는 저작 시퀀서.
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render
	void Render_SequencerWindow();

	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SoloElement
	// m_strClassMovieId에 원소가 있으면 true를 반환한다.
	bool Has_ClassMovieContext() const
	{
		return !m_strClassMovieId.empty();
	}
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Play_ClassMovie (assetId에 m_ActiveDocument->strEffectAssetId 전달)
	bool Is_ClassMovieEffect(const string& assetId) const;
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie
	// m_strClassMovieId 값이 "valtan.entrance"와 같은지 확인한다.
	bool Is_ValtanCinematicEditor() const
	{
		return m_strClassMovieId == "valtan.entrance";
	}
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie
	void Refresh_CinematicElementList();
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_ClassMovieControls
	bool Restart_ClassMoviePreview();
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Play_ClassMovie
	void Sync_ClassMovieSelection();
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_ClassMovieControls (filter에 EFFECT_PREVIEW_FILTER::MUTE_SELECTED 전달)
	bool Try_SetClassMoviePreviewFilter(EFFECT_PREVIEW_FILTER filter);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie
	bool Stage_ClassMovieEffect(const EFFECT_DOCUMENT_DESC& document);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SetSelectedElementFollowAnchor (Error에 m_Preview.strStatus 전달)
	bool_t Validate_ElementAnchorDraft(const ELEMENT_ANCHOR_DRAFT& Draft, string& Error) const;
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SetSelectedElementFollowAnchor (Error에 m_Preview.strStatus 전달)
	bool_t Try_ApplyElementAnchorDraft(
		const ELEMENT_ANCHOR_DRAFT& Draft, EFFECT_ELEMENT_DESC& Element, bool_t bNewElement, string& Error) const;
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateMeshEffect
	static bool Initialize_NewElementIdentity(
		const EFFECT_DOCUMENT_DESC& Document,
		EFFECT_AUTHORING_FAMILY Family,
		string_view DisplayName,
		EFFECT_ELEMENT_DESC& Element,
		string& Error);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Attach_AuthoringSaved
	static string Parent_Key(const EFFECT_RESOURCE_KEY& key);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Attach_AuthoringSaved (strEffectId에 m_ActiveDocument->strEffectAssetId 전달)
	bool_t Try_GetValtanCreationPattern(const string& strEffectId, string& strOutPatternId) const;
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_NewEffectCommands (반환값을 bCreated에 저장)
	// pattern의 strPatternId 값을 입력으로 사용한다.
	bool_t Try_CreateManualEffect(const VALTAN_PATTERN_VIEW* pattern = nullptr);
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternEffectAppendCommands
	bool_t Try_RegisterSavedEffectForPattern(string& status);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetail_Footer
	bool_t Try_SetDocumentBloomIntensity(f32_t value);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_CurrentEffectAttachmentGroups
	bool_t Try_TranslateAttachmentGroup(const string& groupKey, const float3_t& delta);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	bool_t Try_CreateMarkedElementGroup();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_CurrentEffectAttachmentGroups
	bool_t Try_SetAttachmentGroupStart(const string& groupKey, float startSeconds);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_CurrentEffectAttachmentGroups
	bool_t Try_SetAttachmentGroupAnchor(
		const string& groupKey, const float3_t& position, const float3_t& rotationDegrees);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_CurrentEffectAttachmentGroups
	bool_t Try_RotateAttachmentGroup(
		const string& groupKey, const float3_t& rotationDegrees, const float3_t& pivot, const string& elementId);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid (strDomainId에 m_DataFilesWindow.strSelectedDomainId 전달)
	void Rebuild_ResourceBrowserView(
		EFFECT_RESOURCE_FILE_KIND eFileKind,
		const string& strFilter,
		const string& strDomainId,
		const string& strCategory,
		const string& strKindCategory);
	/* All Effects는 실제 발탄 저작 파일 목록을 제공한다. Play
	   Server는 공용 시험 재생 서비스에 한 번만 요청한다. 반복·부활·진단은
	   발탄 Boss Tool이 맡는다. 제품에 연결된 이펙트는 여기서
	   편집하고 연결된 모델 애니메이션과 함께 로컬 재생할 수 있다. */
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Update_AllEffects_RefreshCategory
	bool_t Refresh_ValtanCinematicEffectLibrary();
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Open_ValtanAllEffectsWorkspace
	bool_t Refresh_ValtanEffectResourceSnapshot();
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanEffectResourceSection
	bool_t Open_ValtanEffectResource(const EFFECT_RESOURCE_DESCRIPTOR& Resource);
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_World
	bool_t Refresh_ValtanAreaStaticEffects();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Execute_PendingDocumentLoad
	bool_t Discard_ValtanAreaStaticEffectDraft();
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanAreaStaticEffectSection
	bool_t Try_ApplyValtanAreaStaticEffectDraft();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Execute_PendingDocumentLoad
	bool_t Try_SavePublishValtanAreaStaticEffects();
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanEtherPickupSection
	// Try_OpenValtanStaticAreaEffect에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Try_PreviewValtanAreaWorldEffect(const MAP_EFFECT_WORLD_PRESENTATION& presentation, bool_t play);
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_PreviewValtanAreaWorldEffect
	bool_t Try_OpenValtanStaticAreaEffect(
		const MAP_EFFECT_WORLD_PRESENTATION& presentation, bool_t previewAtPlacement, bool_t play);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_ReloadActiveDocument
	bool_t Update_StaticAreaPreviewRoot();
	bool_t Try_CreateStaticAreaWorldEffectDraft();
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanAreaStaticEffectSection
	bool_t Try_RegisterStaticAreaWorldEffectDraft();
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode (반환값을 bCanPlayServer에 저장)
	bool_t Can_PlayValtanServerPattern(const VALTAN_PATTERN_VIEW& Pattern, string& strOutReason) const;
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode
	bool_t Try_PlayValtanServerPattern(const VALTAN_PATTERN_VIEW& Pattern);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update
	void Update_ValtanServerPatternTest();
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update
	void Update_ValtanPatternProductEffectUnlink();
	bool_t Try_CreateValtanPatternEffect(const VALTAN_PATTERN_VIEW& Pattern);
	bool_t Try_OpenExistingValtanPatternEffect(const VALTAN_PATTERN_VIEW& Pattern);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_DeleteSelectedValtanPatternEffect
	bool_t Can_DeleteSelectedValtanPatternEffect(string& strOutReason) const;
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanPatternTreeSection
	bool_t Try_DeleteSelectedValtanPatternEffect();
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_DeleteSelectedValtanPatternEffect
	bool_t Try_DeleteValtanPatternDraftEffect(const VALTAN_PATTERN_EFFECT_SELECTION& Selection);
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_DeleteSelectedValtanPatternEffect
	bool_t Try_UnlinkValtanPatternProductEffect(const VALTAN_PATTERN_EFFECT_SELECTION& Selection);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode
	bool_t Try_OpenValtanPatternDraftEffect(
		const std::filesystem::path& Path,
		const string& strEffectAssetId,
		const VALTAN_PATTERN_VIEW& Pattern,
		bool_t bPlayAfterOpen);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_ReloadActiveDocument
	bool_t Prepare_ActiveValtanPatternDraftTimeline(bool_t bPaused);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_AuthoringResource (strEffectAssetId에 key.strStableId 전달)
	bool_t Try_OpenValtanStandaloneEffect(const std::filesystem::path& Path, const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_LoadDocumentPathStaged
	bool_t Prepare_ValtanStandaloneEffectTarget();
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode
	bool_t Try_PlayValtanStandaloneEffect(const std::filesystem::path& Path, const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Execute_PendingDocumentLoad
	bool_t Try_PlayValtanCombatObjectIndependentEffect(
		const std::filesystem::path& Path,
		const VALTAN_INDEPENDENT_EFFECT_VIEW& Effect,
		const VALTAN_PATTERN_VIEW& OwnerPattern);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	bool_t Sync_ValtanCombatObjectIndependentPreview(bool_t bResetTransport);
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Release_WorldPreview
	void Clear_ValtanCombatObjectIndependentPreview();
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Refresh_ValtanPatternTree
	bool_t Refresh_ValtanPatternAuthoringEffects();
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode (반환값을 pBinding에 저장)
	const VALTAN_PATTERN_AUTHORING_EFFECT_BINDING* Find_ValtanPatternAuthoringEffect(const string& strPatternId) const;
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_NewEffectCommands (strPatternId에 m_AllEffectsView.strNewEffectPatternId 전달)
	const VALTAN_PATTERN_VIEW* Find_ValtanPattern(const string& strPatternId) const;
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateManualEffect
	// m_ValtanToolTestInventory.Contains에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_ValtanAllEffectsPattern(const VALTAN_PATTERN_VIEW& Pattern) const;
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_CreateValtanPatternEffect
	string Build_ValtanPatternAggregateEffectAssetId(const VALTAN_PATTERN_VIEW& Pattern) const;
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode
	bool_t Matches_ValtanPatternSearch(const VALTAN_PATTERN_VIEW& Pattern, const string& strSearch) const;
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanIndependentEffectNode
	bool_t Matches_ValtanIndependentEffectSearch(
		const VALTAN_INDEPENDENT_EFFECT_VIEW& Effect, const string& strSearch) const;
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanIndependentEffectNode (ePath에 VALTAN_PATTERN_PREVIEW_PATH::NORMAL 전달)
	// StagedClips의 값을 출력 참조 OutClips로 옮긴다.
	bool_t Build_ValtanAuthoringTimeline(
		const VALTAN_PATTERN_VIEW& Pattern,
		VALTAN_PATTERN_PREVIEW_PATH ePath,
		vector<VALTAN_CLIP_OCCURRENCE_VIEW>& OutClips,
		uint32_t& iOutDurationMs,
		string& strOutError) const;
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanIndependentEffectNode (ePath에 VALTAN_PATTERN_PREVIEW_PATH::NORMAL 전달)
	bool_t Build_ValtanProductPreview(
		const VALTAN_PATTERN_VIEW& Pattern,
		VALTAN_PATTERN_PREVIEW_PATH ePath,
		const VALTAN_CLIP_OCCURRENCE_VIEW& Clip,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue,
		VALTAN_PRODUCT_PREVIEW& OutPreview,
		string& strOutError) const;
	bool_t Play_ValtanAuthoringTimeline(const VALTAN_PATTERN_VIEW& Pattern, VALTAN_PATTERN_PREVIEW_PATH ePath);
	/* 관리되는 제품 행은 선택한 패턴 분기 전체를 재생하고 지정된 큐
	   배치 하나가 이펙트 시각을 정한다. 참조용·월드 기준 행은 자신이
	   속한 타임라인 순서를 따르고 보스 기준 큐를 점유하지 않는다. */
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanClipOccurrence
	// Play_ValtanStageSequence에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Play_ValtanClipOccurrence(const VALTAN_CLIP_OCCURRENCE_VIEW& Clip);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree
	bool_t Play_ValtanProductCue(const VALTAN_CLIP_OCCURRENCE_VIEW& Clip, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Execute_PendingDocumentLoad
	bool_t Play_ValtanProductCue(const VALTAN_PRODUCT_PREVIEW& Preview);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Play_ValtanProductCue (Clips에 SourcePreview.TimelineClips 전달)
	bool_t Play_ValtanStageSequence(const vector<VALTAN_CLIP_OCCURRENCE_VIEW>& Clips);
	bool_t Try_PlayValtanSavedUnifiedEffect(
		const std::filesystem::path& Path,
		const string& strEffectAssetId,
		const VALTAN_CLIP_OCCURRENCE_VIEW& Clip,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode
	bool_t Try_PlayValtanSavedUnifiedEffect(
		const std::filesystem::path& Path, const string& strEffectAssetId, const VALTAN_PRODUCT_PREVIEW& Preview);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Execute_PendingDocumentLoad
	bool_t Try_SnapshotValtanWorldPreviewRoot();
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode
	bool_t Try_OpenValtanSavedReferenceEffect(
		const std::filesystem::path& Path,
		const string& strEffectAssetId,
		const vector<VALTAN_CLIP_OCCURRENCE_VIEW>& Clips,
		uint32_t iWorldOwnerStageDurationMs = 0u,
		bool_t bQueuePlayCompleteAfterLoad = false,
		uint32_t iReferenceEffectStartMs = 0u);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree
	bool_t Try_OpenValtanAuthoredEffect(
		const std::filesystem::path& Path,
		const string& strEffectAssetId,
		const VALTAN_CLIP_OCCURRENCE_VIEW& Clip,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue,
		bool_t bQueuePlayCompleteAfterLoad = false);
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Open_ValtanProductEffect
	bool_t Try_OpenValtanAuthoredEffect(
		const std::filesystem::path& Path,
		const string& strEffectAssetId,
		const VALTAN_PRODUCT_PREVIEW& Preview,
		bool_t bQueuePlayCompleteAfterLoad = false);
	// UI는 의미 값만 편집하고, 변환·검증은 domain adapter가 담당한다.
	// Detail 위젯은 값을 임시 복사해 편집한다. 실제 모듈과 단위 변경은 DomainAuthoring API가 검증한다.
	static array<float, 4u> Components(const float4_t& Value);
	static bool Has_Range(const float4_t& Minimum, const float4_t& Maximum, uint32_t Count);
	static bool Edit_Value(
		const char* pLabel,
		float4_t& Value,
		uint32_t Count,
		float Step,
		float Minimum,
		float Maximum,
		bool Integer = false);
	static bool Edit_Color(const char* pLabel, float4_t& Value, float Minimum, float Maximum);
	static bool Edit_ParticleValue(const char* pLabel, float4_t& Value, const EFFECT_PARTICLE_DOMAIN_CONTROL& Control);
	static void Help_Text(const char* pText);
	static const char* Particle_Group(EFFECT_PARTICLE_DOMAIN_FIELD Field);
	static const char* Curve_TimeLabel(const EFFECT_PARTICLE_DOMAIN_CONTROL& Control);
	static void Draw_Curve(
		const EFFECT_PARTICLE_DOMAIN_CONTROL& Control, const EFFECT_PARTICLE_DOMAIN_VALUE& Value, bool Range);
	static void Insert_CurveKey(EFFECT_PARTICLE_DOMAIN_VALUE& Value);
	static bool Edit_ParticleControl(
		const EFFECT_PARTICLE_DOMAIN_CONTROL& Control, EFFECT_PARTICLE_DOMAIN_VALUE& Value);
	static const char* Surface_Label(EFFECT_MATERIAL_AUTHORING_DOMAIN Domain);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_AnimationControls
	void Refresh_AnimationClipLabels(const shared_ptr<Engine::CModel>& pModel, bool_t bForce);

	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateManualEffect
	bool_t Try_CreateDocument();
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render_MeshAuthoringWorkbench
	bool_t Try_CreateElementDraft();
	static constexpr const wchar_t* AUTHORING_LAYER = L"Layer_EffectAuthoringSequencer";
	// 새 요소를 시험 재생하는 동안 원래 문서와 재생 시각을 한 번만 보관한다.
	struct CREATION_PREVIEW;
	CREATION_PREVIEW Capture_CreationPreview() const;
	bool Restore_CreationPreview(const CREATION_PREVIEW& Previous, string& strError);
	void Restore_CreationIsolation(const CREATION_PREVIEW& Previous);
	void Restore_CreationPlayback(const CREATION_PREVIEW& Previous);
	bool_t Try_CreateMeshEffect(bool_t bAddToCurrentEffect);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	bool_t Try_UseSelectedElementAsAuthoringPreset();
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
	bool_t Try_BindMeshAuthoringResource(const string& strAssetId);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
	bool_t Try_ClearMeshAuthoringSlot();
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	bool_t Try_DuplicateSelectedElement();
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	bool_t Try_MoveSelectedElement(int32_t iDirection);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	bool_t Try_RemoveCinematicLeadingDelay();
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	bool_t Try_DeleteSelectedElement();
	bool_t Try_ClearElements();
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_ClassMovieControls
	bool_t Try_ApplyDraftAndSave();
	// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Execute_PendingDocumentLoad
	bool_t Try_SaveDocument();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_ApplyDraftAndSave (반환값을 bSaved에 저장)
	bool_t Try_SaveDocument(bool_t bPreviewCommittedByApply);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanProductCue
	size_t Count_ProductCueMappings(const string& strEffectAssetId) const;
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_AuthoringSessionBar
	bool_t Try_SaveDocumentAs(
		const string& strAssetId, const string& strDisplayName = {}, const string& strParentId = {});
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_AuthoringSessionBar
	bool_t Try_SaveSelectedAdapterElementAsGenericAuthoredCopy(const string& strAssetId);
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFiles_DocumentCommands
	bool_t Try_PromoteImportedDocument();
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_AuthoringSessionBar
	bool_t Try_ReloadActiveDocument(bool_t bDiscardActiveDocumentDraft = false);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie (strAssetId에 selected->resource 전달)
	bool_t Try_LoadDocument(const string& strAssetId);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_LoadDocument
	// Try_LoadDocumentPathStaged에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Try_LoadDocumentPath(
		const std::filesystem::path& Path,
		EFFECT_DOCUMENT_SOURCE eSource,
		const string& strSelectionId,
		EFFECT_DOCUMENT_PREVIEW_INTENT ePreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft
	bool_t Try_LoadDocumentPathStaged(
		const std::filesystem::path& Path,
		EFFECT_DOCUMENT_SOURCE eSource,
		const string& strSelectionId,
		bool_t bBypassUnsavedGuard,
		EFFECT_DOCUMENT_PREVIEW_INTENT ePreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render_PendingDocumentLoadModal
	bool_t Execute_PendingDocumentLoad(bool_t bSaveFirst);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocumentAs
	bool_t Refresh_AllEffects(bool_t bReloadSkillCatalog = false);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Attach_AuthoringSaved
	bool_t Refresh_ValtanPatternTree();
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Process_PendingValtanGraphRefresh
	bool_t Refresh_ValtanPatternTreeForRevision(const string& strExpectedSourceRevision);
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update
	void Process_PendingValtanGraphRefresh();
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Refresh_ValtanPatternTreeForRevision
	bool_t Observe_ExpectedValtanSourceRevision(const string& strExpectedSourceRevision, const char_t* pPhase);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Refresh_ValtanPatternTree
	void Preserve_ValtanGraphForStaleRevision(
		const string& strExpectedSourceRevision, const char_t* pPhase, const string& strDiagnostic);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Refresh_ValtanPatternTree
	void Schedule_ValtanPatternTreeReloadRetry();
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Refresh_ValtanPatternTree
	bool_t Stage_ValtanProductFallback(
		const CValtanCanonicalProductReadAdmission& Admission, const string& strStrictFailure);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocumentAs
	bool_t Refresh_DataFiles();
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFiles_SavedEffectRow
	bool_t Ensure_DataFileDocumentParsed(EFFECT_DATA_FILE_ENTRY& Entry);
	// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFiles_Selection (strExpectedEffectAssetId에 SelectedDataFile->strAssetId 전달)
	bool_t Try_AppendSavedElementToActiveDocument(
		const std::filesystem::path& Path, const string& strExpectedEffectAssetId, const string& strElementId);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
	bool_t Refresh_ResourceCatalog();
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid (strDomainId에 m_DataFilesWindow.strSelectedDomainId 전달)
	bool_t Refresh_ResourceCatalogDomain(const string& strDomainId, bool_t bForceRefresh);
	// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Refresh_ResourceCatalogDomain
	bool_t Activate_ResourceCatalogDomain(const string& strDomainId);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles
	void Select_AuthoringDomain(const string& strDomainId);
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_ShowCategory (eClass에 Owner.eCharacterClass 전달)
	bool_t Select_AuthoringDomainForClass(LostArk::Shared::CHARACTER_CLASS_ID eClass);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
	bool_t Try_BindResource(const string& strAssetId);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots
	bool_t Try_ResetAuthoringResourceOverride(const string& strSlotId);
	bool_t Try_ClearAuthoringOverrides();
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
	bool_t Try_ClearSelectedSlot();
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_SelectedElementFollowControls
	bool_t Try_SetSelectedElementFollowAnchor(const ELEMENT_ANCHOR_DRAFT& Draft);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_SelectedElementFollowControls
	bool_t Try_ClearSelectedElementFollowAnchor();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
	bool_t Try_CommitDocument(EFFECT_DOCUMENT_DESC&& Staged);
	// Effect_Tool_Editing.cpp의 CEffect_Tool::Restore_DocumentHistory에서 document 값을 읽는다.
	struct DOCUMENT_HISTORY_VALUE final
	{
		EFFECT_DOCUMENT_DESC document;
		string canonical;
	};
	// Effect_Tool_Editing.cpp의 CEffect_Tool::Capture_DocumentHistory에서 component·element 필드에 값을 기록한다.
	// Effect_Tool_Editing.cpp의 CEffect_Tool::Restore_DocumentHistory에서 component·element 값을 읽는다.
	struct DOCUMENT_HISTORY_STATE final
	{
		shared_ptr<const DOCUMENT_HISTORY_VALUE> value;
		EFFECT_DETAIL_SELECTION selection = EFFECT_DETAIL_SELECTION::NONE;
		EFFECT_ELEMENT_KIND kind = EFFECT_ELEMENT_KIND::MESH;
		EFFECT_RESOURCE_FILE_KIND resourceKind = EFFECT_RESOURCE_FILE_KIND::END;
		string element, group, modelCue, ownerControl, component, emitter, sourceModule;
		string resourceSlot, resourceAsset;
		set<string, std::less<>> marked;
	};
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Begin_DocumentHistory
	DOCUMENT_HISTORY_STATE Capture_DocumentHistory(bool reuseValue) const;
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CommitDocument
	void Begin_DocumentHistory();
	static bool Is_SameDocument(const DOCUMENT_HISTORY_STATE& Before, const DOCUMENT_HISTORY_STATE& After);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render
	void Finish_DocumentHistory();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocumentAs
	void Clear_DocumentHistory();
	// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Render_DocumentHistoryControls
	bool Restore_DocumentHistory(const DOCUMENT_HISTORY_STATE& state);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SoloElement (eFilter에 EFFECT_PREVIEW_FILTER::SOLO_SELECTED 전달)
	bool_t Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER eFilter);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview
	bool_t Ensure_WorldPreviewObject();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateMeshEffect
	bool_t Try_StartArtist31470FullPreview();
	bool_t Try_ResetArtist31470PreviewIsolation();
	bool_t Try_SetArtist31470PreviewFamilyIsolation(EFFECT_GPU_RENDER_FAMILY eFamily);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectRuntimeOccurrence
	bool_t Ensure_ArtistFSourceSnapshotForAuthoring();
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft
	bool_t Ensure_ArtistFMaterialExecutionSnapshots();
	// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_AllEffects
	void Reset_ArtistFPreparationFailureLatch();
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectRuntimeOccurrence
	bool_t Ensure_ArtistFSourceAuthoringOverlaySession();
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlaySavedUnifiedEffect (Cache에 Cache->second 전달)
	// Staged의 값을 출력 참조 Cache로 옮긴다.
	bool_t Refresh_UnifiedEffectCache(
		UNIFIED_EFFECT_CACHE& Cache, const std::filesystem::path& Path, const string& strExpectedEffectAssetId);
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render
	void Initialize_CatalogMetadataView();
	// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles
	bool_t Refresh_DirectAuthoredEditableIndex(const vector<EFFECT_DATA_FILE_ENTRY>& DataFiles);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree (반환값을 pEditablePath에 저장)
	const std::filesystem::path* Observe_DirectAuthoredEditablePath(
		const string& strEffectAssetId, string& strOutStatus) const;
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_AuthoringResource (strEffectAssetId에 key.strStableId 전달)
	bool_t Resolve_SavedKoukuEffectSource(
		const string& strEffectAssetId, std::filesystem::path& outPath, string& outStatus);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_AuthoringResource (strEffectAssetId에 key.strStableId 전달)
	const std::filesystem::path* Resolve_DirectAuthoredEditablePath(
		const string& strEffectAssetId, string& strOutStatus);
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PreviewElementsTimeline (strOutStatus에 m_Preview.strStatus 전달)
	bool_t Validate_ActiveRegistryBoundTestFreshness(string& strOutStatus) const;
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlayUnifiedEffect (반환값을 bActive에 저장)
	bool_t Is_UnifiedEffectActive(const UNIFIED_EFFECT_CACHE& Cache) const;
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_UnifiedEffectCache (strOutError에 Staged.strPreviewReadinessError 전달)
	bool_t Validate_UnifiedEffectPreviewReadiness(const EFFECT_DOCUMENT_DESC& Document, string& strOutError) const;
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree
	bool_t Try_LoadUnifiedElement(const UNIFIED_EFFECT_CACHE& Cache, const string& strElementId);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree
	bool_t Try_LoadUnifiedModelCue(const UNIFIED_EFFECT_CACHE& Cache, const string& strCueId);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree
	bool_t Try_PlayUnifiedAuthoringFamily(const string& strEffectAssetId, EFFECT_AUTHORING_FAMILY eFamily);
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlaySavedUnifiedEffect (Cache에 Cache->second 전달)
	bool_t Try_PlayUnifiedEffect(const UNIFIED_EFFECT_CACHE& Cache);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_ReloadActiveDocument
	bool_t Try_PlayActiveUnifiedEffect();
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PreviewElementsTimeline
	void Resolve_KoukuPatternPreviewContext(
		EFFECT_DOCUMENT_DESC& preview,
		optional<uint32_t>& durationMs,
		uint32_t& modelStartMs,
		bool& loopEffectToDuration);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SetPreviewFilter
	bool_t Prepare_RecoveryPreviewTarget();
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlayUnifiedEffect
	bool_t Try_PlayRecoveryEffect();
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Start_WorldPreviewFromBeginning (strElementId에 m_Preview.strPreviewIsolationElementId 전달)
	bool_t Try_PreviewElementTimeline(const string& strElementId);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
	bool_t Try_PlayMarkedElementGroup();
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_CurrentEffectAttachmentGroups (elementIds에 anchor.elements 전달)
	bool_t Try_PreviewElementsTimeline(const vector<string>& elementIds, bool loop);
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_Character
	bool_t Try_PlaySavedUnifiedEffect(const UNIFIED_EFFECT_CANDIDATE_BINDING& Binding);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree
	bool_t Try_PlayUnifiedModelCues(const string& strEffectAssetId);
	bool_t Try_CreateArtistFUnifiedDraft();
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft
	bool_t Try_ApplyArtistFTrackASeedData(
		const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter,
		const EFFECT_ELEMENT_DESC& SourceElement,
		EFFECT_ELEMENT_DESC& InOutElement,
		string& strOutError) const;
	bool_t Try_SelectRuntimeOccurrence(const string& strEffectAssetId, const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_OpenVisualProgramElementForAuthoring (반환값을 pProjection에 저장)
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> Resolve_VisualProgramProjectionForAuthoring(
		const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_VisualProgramAuthoring
	bool_t Try_OpenVisualProgramElementForAuthoring(
		const string& strEffectAssetId,
		const string& strOccurrenceId,
		const string& strRowSha256,
		const string& strTargetElementId,
		const string& strSourceRecordId);
	// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_ArtistFCoreAuthoring
	bool_t Try_OpenArtistFReconstructedElementForAuthoring(const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_OpenArtistFReconstructedElementForAuthoring (strElementId에 Emitter.strSourceElementId 전달)
	bool_t Try_StageElementAsAuthoringPreset(
		const EFFECT_DOCUMENT_DESC& SourceDocument,
		const string& strElementId,
		SOURCE_ELEMENT_PRESET_SELECTION Selection);
	bool_t Try_SelectVisualOccurrence(
		const string& strEffectAssetId,
		const string& strOccurrenceId,
		const string& strRowSha256,
		const string& strTargetElementId,
		const string& strSourceRecordId);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_PlayVisualProgramElement
	bool_t Try_SetVisualPreviewOccurrenceIsolation(const string& strTargetElementId);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_PlayVisualProgramFamily
	bool_t Try_SetVisualPreviewFamilyIsolation(
		const EFFECT_VISUAL_PROGRAM& Program, EFFECT_VISUAL_PROGRAM_FAMILY eFamily);
	bool_t Try_ResetVisualPreviewIsolation();
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
	struct OCCURRENCE_PREVIEW;
	struct VALTAN_HISTORY;
	struct SOURCE_HISTORY;
	struct CAMERA_HISTORY;
	struct POSE_HISTORY;
	bool_t Stage_RuntimeOccurrenceTuningPreview(const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Tuning);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Render_RuntimeOccurrenceDetail
	bool_t Stage_SourceAuthoringOverlayPreview(const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Overlay);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Render_RuntimeOccurrenceDetail
	bool_t Try_ApplyRuntimeOccurrenceDraft();
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Render_RuntimeOccurrenceDetail
	bool_t Try_ResetRuntimeOccurrenceToSource();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	bool_t Try_SaveRuntimeOccurrenceTuning();
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Render_RuntimeOccurrenceDetail
	bool_t Try_ReloadRuntimeOccurrenceTuning();
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Discard_ActiveDocument
	void Reset_RuntimeOccurrenceTuningSession();
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft
	bool_t Synchronize_Artist31470FullPreview(
		const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pPreparation);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update_EffectTool_PreviewTarget
	void Update_ReconstructedDiagnosticRoot();
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft
	// StagedBinding의 값을 출력 참조 OutPoseBinding로 옮긴다.
	bool_t Prepare_Artist31470HistoricalPoseBinding(
		const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pPreparation,
		CAnimationHistoricalPoseBinding& OutPoseBinding,
		f32_t& fOutDurationSeconds,
		string& strOutError) const;
	// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 CEffect_Tool::Build_ReconstructedSourceRuntimeTransformSample (fAnimationDurationSeconds에 m_Preview.fDurationSeconds 전달)
	// Staged의 값을 출력 참조 OutSample로 옮긴다.
	bool_t Build_Artist31470HistoricalTransformSample(
		const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pPreparation,
		const CAnimationHistoricalPoseBinding& PoseBinding,
		f32_t fAnimationDurationSeconds,
		f32_t fEffectSampleTimeSeconds,
		EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample,
		string& strOutError) const;
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	bool_t Prepare_ReconstructedSourceRuntimeTransformHistory();
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	bool_t Build_ReconstructedSourceRuntimeTransformSample(
		f32_t fEffectSampleTimeSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample, string& strOutError) const;
	// 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Synchronize_LoadedSkillPreview
	bool_t Prepare_ValtanBossPatternTransformHistory(
		const BOSS_PATTERN_EFFECT_BINDING& Binding, const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update_EffectTool_WorldPreview
	// Staged의 값을 출력 참조 OutSample로 옮긴다.
	bool_t Build_ValtanBossPatternTransformSample(
		f32_t fEffectSampleTimeSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample, string& strOutError) const;
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview
	bool_t Seek_ValtanBossPatternTransformHistory(
		const shared_ptr<CEffectObject>& pObject, f32_t fEffectSampleTimeSeconds, string& strOutError) const;
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Release_WorldPreview
	void Reset_ValtanBossPatternTransformHistory();
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update_EffectTool_PreviewTarget
	bool_t Update_ReconstructedSourceRuntimeTimeline(f32_t fTimeDelta);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow (fSampleTimeSeconds에 m_Preview.fTimeSeconds 전달)
	bool_t Seek_ReconstructedSourceRuntimeTimeline(f32_t fSampleTimeSeconds);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview
	void Reset_ReconstructedSourceRuntimeTimeline();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_ReloadActiveDocument
	bool_t Stage_WorldPreview();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	bool_t Stage_WorldPreview(const EFFECT_DOCUMENT_DESC& Document);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateMeshEffect
	bool_t Stage_WorldPreview(const EFFECT_DOCUMENT_DESC& Document, bool_t bAllowReadOnlySourceProjection);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview (반환값을 PreviewDocument에 저장)
	EFFECT_DOCUMENT_DESC Build_PreviewDocument(
		const EFFECT_DOCUMENT_DESC& Document, vector<string>* drawElementIds = nullptr) const;
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SetPreviewFilter (elementIds에 m_Preview.PreviewIsolationElementIds 전달)
	// staged의 값을 출력 참조 preview로 옮긴다.
	bool Build_ElementsPreviewDocument(
		const EFFECT_DOCUMENT_DESC& document,
		const vector<string>& elementIds,
		EFFECT_DOCUMENT_DESC& preview,
		string& error) const;
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Stage_ClassMovieEffect (error에 m_Preview.strStatus 전달)
	bool Resolve_ElementsPreviewWindow(
		const EFFECT_DOCUMENT_DESC& document,
		const vector<string>& elementIds,
		uint32_t& startMs,
		uint32_t& endMs,
		string& label,
		string& error) const;
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_PlayVisualProgramFamily
	bool_t Try_SelectProductCue(const EFFECT_SKILL_TREE_ENTRY& Entry, size_t iCueIndex);
	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_Character
	bool_t Try_PlayBufferedComboTest(const EFFECT_SKILL_TREE_ENTRY& Entry);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Try_PlayBufferedComboTest
	// StagedClips의 값을 출력 참조 OutClips로 옮긴다.
	bool_t Try_BuildBufferedComboAnimationClips(
		const PLAYER_SKILL_DEFINITION& Skill,
		const vector<PLAYER_SKILL_DEFINITION>& Skills,
		vector<SYNCHRONIZED_ANIMATION_CLIP>& OutClips,
		vector<vector<f32_t>>& OutStageClipOffsetsSeconds,
		f32_t& fOutDurationSeconds,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectProductCue
	void Reset_BufferedComboTest();
	bool_t Try_PlayVisualProgramFamily(
		const EFFECT_SKILL_TREE_ENTRY& Entry, size_t iCueIndex, EFFECT_VISUAL_PROGRAM_FAMILY eFamily);
	bool_t Try_PlayVisualProgramElement(
		const EFFECT_SKILL_TREE_ENTRY& Entry, size_t iCueIndex, const string& strTargetElementId);
	// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_AssemblyHierarchy
	bool_t Try_SelectParticleSystem(const string& strEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Execute_PendingDocumentLoad (strEffectAssetId에 Pending.strSelectionId 전달)
	bool_t Try_SelectElement(const string& strEffectAssetId, const string& strElementId);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Execute_PendingDocumentLoad (strEffectAssetId에 Pending.strSelectionId 전달)
	bool_t Try_SelectModelCue(const string& strEffectAssetId, const string& strCueId);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree
	bool_t Try_SoloElement(const string& strEffectAssetId, const string& strElementId);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ManualElementGroups
	bool_t Try_SoloElementGroup(const string& strEffectAssetId, const string& strGroupId);
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_ModelCueDetail
	bool_t Try_SoloModelCue(const string& strEffectAssetId, const string& strCueId);
	// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_AssemblyHierarchy
	bool_t Try_SelectComponent(const string& strEffectAssetId, const string& strComponentAssetId);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectSourceModule
	bool_t Try_SelectEmitter(
		const string& strEffectAssetId, const string& strComponentAssetId, const string& strEmitterId);
	bool_t Try_SelectSourceModule(
		const string& strEffectAssetId,
		const string& strComponentAssetId,
		const string& strEmitterId,
		const string& strModuleStableId);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots
	bool_t Try_SelectFirstEmitter(const string& strEffectAssetId, const string& strComponentAssetId);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_ParticleSystemDetail
	bool_t Try_TestParticleSystem();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	bool_t Try_TestSelectedElement();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_ParticleSystemDetail
	bool_t Stage_ParticleSystemDraftPreview();
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EffectDetailWindow
	bool_t Stage_DetailDraftPreview();
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_ModelCueDetail
	bool_t Stage_ModelCueDraftPreview();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateMeshEffect
	bool_t Apply_ParticleSystemDraft(EFFECT_DOCUMENT_DESC& Document) const;
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
	bool_t Apply_DetailDraft(EFFECT_DOCUMENT_DESC& Document) const;
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SetPreviewFilter
	bool_t Apply_ModelCueDraft(EFFECT_DOCUMENT_DESC& Document) const;
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow (반환값을 bRootResolved에 저장)
	bool_t Resolve_PreviewRoot(float4x4_t& OutRoot);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Resolve_PreviewRoot
	bool_t Has_ProductCuePreview() const;
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview (fTimelineSeconds에 m_Preview.fTimeSeconds 전달)
	f32_t Resolve_EffectSampleTime(f32_t fTimelineSeconds) const;
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow (반환값을 fEffectTimelineStart에 저장)
	f32_t Resolve_EffectTimelineTime(f32_t fEffectSampleSeconds) const;
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update_EffectTool_Playback
	f32_t Resolve_WorldPreviewStartTime() const;
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview
	bool_t Seek_WorldPreviewWithSourceAnchorHistory(
		const shared_ptr<CEffectObject>& pObject,
		const EFFECT_DOCUMENT_DESC& Document,
		f32_t fEffectSampleSeconds,
		string& strOutError,
		bool_t bValidateOnly = false);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Resolve_PreviewRoot (fTimelineSeconds에 m_Preview.fTimeSeconds 전달)
	bool_t Is_ProductCueVisible(f32_t fTimelineSeconds) const;
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectProductCue
	// Reason의 값을 출력 참조 strOutError로 옮긴다.
	bool_t Restore_ValtanProductPreviewPlayback(
		const optional<VALTAN_PRODUCT_PREVIEW>& Preview,
		f32_t fTimelineSeconds,
		f32_t fDurationSeconds,
		bool_t bPlaying,
		bool_t bVisibleRequested,
		const float4x4_t& SnapshotRoot,
		bool_t bSnapshotCaptured,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocumentAs
	void Clear_ProductCuePreview();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectProductCue
	void Reset_ProductCueSnapshot();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SoloElement
	void Start_WorldPreviewFromBeginning();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	void Synchronize_LoadedSkillPreview();
	// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_Character
	bool_t Try_PreviewMazeSkill(bool_t jumpSlam);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	void Select_PlayerPreviewCueCandidate(size_t iCandidateIndex);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_TestParticleSystem
	void Restart_SynchronizedAnimationSequence();
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Play_ValtanStageSequence
	bool_t Resolve_SynchronizedAnimationClipStart(
		const shared_ptr<Engine::CModel>& pModel,
		const SYNCHRONIZED_ANIMATION_CLIP& Clip,
		uint32_t& iOutAnimationIndex,
		f32_t& fOutSourceStartTicks) const;
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Try_PreviewMazeSkill
	bool_t Start_SynchronizedAnimationClip(size_t iClipIndex, bool_t bPaused);
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	void Seek_SynchronizedAnimationSequence(f32_t fTimeSeconds);
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_UVKeyframes
	void Set_SynchronizedAnimationPaused(bool_t bPaused);
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update_EffectTool_Playback (반환값을 bAnimationOwnsTime에 저장)
	bool_t Try_ResolveSynchronizedAnimationTime(f32_t& fOutTimeSeconds) const;
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update_EffectTool_Playback
	void Update_SynchronizedAnimationSequence();
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie
	void Reset_SynchronizedAnimationSequence();
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_LoadedEffectContents
	void Hide_WorldPreview();
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::~CEffect_Tool
	void Release_WorldPreview(bool_t bRemoveFromLayer);
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	void Update_Picking();
	// 대표 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFiles_Selection
	void Discard_ActiveDocument();
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::CEffect_Tool
	void Reset_MeshAuthoringDraft();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_ClearElements
	void Reset_ParticleSystemDraft();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_ClearElements
	void Reset_DetailDraft();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
	void Refresh_DetailDraftAdmission(const EFFECT_ELEMENT_DESC& Element);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateDocument
	void Reset_ModelCueDraft();
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateDocument
	void Recalculate_PreviewDuration();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	void Recalculate_PreviewDuration(const EFFECT_DOCUMENT_DESC& Document);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Recalculate_PreviewDuration
	bool_t Try_ResolvePlayerProductClipWallDuration(f32_t& fOutWallDurationSeconds) const;
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie
	bool_t Has_UnsavedWork() const;
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Has_UnsavedWork
	bool_t Has_UnappliedDetailDraft() const;
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocumentAs
	void Set_ActiveDocumentDrawableStatus(bool_t bDrawable, string strError);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Discard_ActiveDocument
	void Clear_ActiveDocumentDrawableStatus();
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	void Refresh_RuntimeEquivalence();
	// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectProductCue (strProductEffectAssetId에 ProductCue.Cue.strEffectAssetId 전달)
	string Describe_ProductPlaybackAuthoredDivergence(const string& strProductEffectAssetId);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
	EFFECT_ELEMENT_DESC* Find_SelectedElement();
	const EFFECT_ELEMENT_DESC* Find_SelectedElement() const;
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_ModelCueDetail (반환값을 pCurrent에 저장)
	EFFECT_MODEL_CUE_DESC* Find_SelectedModelCue();
	const EFFECT_MODEL_CUE_DESC* Find_SelectedModelCue() const;

	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
	bool Is_AuthoringWorldResource(const string& id, EFFECT_RESOURCE_FILE_KIND kind) const;
	void Attach_AuthoringSaved();
	static bool Reject_PatternPreview(string& status, const char* reason);
	static bool Matches_ElementSearch(const EFFECT_DOCUMENT_DESC& document, const string& search);
	void Bind_WorldResource(const string& assetId, bool draft);
	static void Remove_UnusedHistories(EFFECT_DOCUMENT_DESC& document);

private:
	// 선택과 문서를 보존하는 동안 관련 패널의 상태만 교체한다.
	bool Reject_ValtanProductOpen(string Reason);
	bool Reject_ExistingValtanOpen(string Reason);
	bool Preserve_AuthoredIndex(string Status);
	void Render_StoredMaterialParameters(const EFFECT_MATERIAL_DESC& Material);

private:
	// 카탈로그의 정렬과 중복 판정은 도구 전용 행의 키를 따른다.
	static bool Compare_SkillOrder(const EFFECT_SKILL_TREE_ENTRY& Left, const EFFECT_SKILL_TREE_ENTRY& Right);
	static bool Compare_DomainOrder(const EFFECT_DATA_FILE_ENTRY& Left, const EFFECT_DATA_FILE_ENTRY& Right);
	static bool Has_SameDomain(const EFFECT_RESOURCE_DOMAIN_CATALOG& Left, const EFFECT_RESOURCE_DOMAIN_CATALOG& Right);
	static bool Has_SameAsset(const EFFECT_RESOURCE_CATALOG_ENTRY& Left, const EFFECT_RESOURCE_CATALOG_ENTRY& Right);
	static bool Compare_AssetOrder(const EFFECT_DATA_FILE_ENTRY& Left, const EFFECT_DATA_FILE_ENTRY& Right);

private:
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	unique_ptr<CEffectThumbnailCache> m_pThumbnailCache;
	shared_ptr<CCharacterPreviewPanel> m_pCharacterPreviewPanel;
	weak_ptr<CEffectObject> m_pWorldPreviewObject;
	optional<EFFECT_DOCUMENT_DESC> m_WorldPreviewDocument;
	uint32_t m_iWorldPreviewLevel = UINT32_MAX;

	optional<EFFECT_DOCUMENT_DESC> m_ActiveDocument;
	CEditorUndoHistory<DOCUMENT_HISTORY_STATE> m_DocumentHistory{32u};
	shared_ptr<const DOCUMENT_HISTORY_VALUE> m_DocumentHistoryCurrent;
	bool m_DocumentHistoryApplying = false;
	// 시퀀서가 동기적으로 Refresh_Effects를 실행하는 동안만 빌리며 모든 반환 경로에서 원래 값을 복원한다.
	const EFFECT_DOCUMENT_DESC* m_pAuthoringRefreshDocument = nullptr;
	optional<REGISTRY_BOUND_TEST_PROVENANCE> m_ActiveRegistryBoundTestProvenance;
	optional<EFFECT_DOCUMENT_DESC> m_SourcePreviewDocument;
	optional<EFFECT_PRODUCT_PREVIEW> m_ProductPreview;
	optional<VALTAN_PRODUCT_PREVIEW> m_ValtanProductPreview;
	optional<VALTAN_COMBAT_OBJECT_INDEPENDENT_PREVIEW> m_ValtanCombatObjectIndependentPreview;
	EFFECT_ELEMENT_DESC m_MeshAuthoringDraft;
	ELEMENT_ANCHOR_DRAFT m_NewElementAnchorDraft;
	ELEMENT_ANCHOR_DRAFT m_SelectedElementAnchorDraft;
	string m_strAnchorDraftElementKey;
	optional<SOURCE_ELEMENT_PRESET_SELECTION> m_SourceElementPresetSelection;
	optional<EFFECT_OCCURRENCE_TUNING_DOCUMENT> m_OccurrenceTuningDocument;
	optional<EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT> m_SourceAuthoringOverlayDocument;
	optional<EFFECT_OCCURRENCE_LOCAL_TRANSFORM> m_OccurrenceTransformDraft;
	vector<UNIFIED_EFFECT_CANDIDATE_BINDING> m_UnifiedCandidateBindings;
	unordered_map<string, UNIFIED_EFFECT_CACHE> m_UnifiedCandidateCaches;
	unordered_map<string, UNIFIED_EFFECT_CACHE> m_ValtanUnifiedEffectCaches;
	unordered_map<string, DIRECT_AUTHORED_EDITABLE_ENTRY> m_DirectAuthoredEditableEntries;
	/* 전투 패턴과 표현을 연결하지 못해도 발탄의 실제
	   저작 문서는 찾아서 편집할 수 있다. Product
	   Play는 연결에 성공한 트리에서만 허용한다. */
	vector<EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY> m_ValtanExactAuthoredSources;
	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Refresh_ValtanPatternTree에서 strDisplayName·strSearchText 필드에 값을 기록한다.
	// Effect_Tool_Valtan.cpp의 CEffect_Tool::Refresh_ValtanPatternTree에서 strDisplayName 값을 읽는다.
	struct VALTAN_EFFECT_AUTHORING_LABEL final
	{
		string strDisplayName;
		string strSearchText;
		// CEffect_Tool::VALTAN_EFFECT_AUTHORING_LABEL가 RestorePatterns의 원소로 보관한다. 한 원소에는 strPatternId, strPatternName 값이 함께 들어간다.
		struct RESTORE_PATTERN_LABEL final
		{
			string strPatternId;
			string strPatternName;
			string strEffectName;
		};
		vector<RESTORE_PATTERN_LABEL> RestorePatterns;
	};
	// 표시·검색 메타데이터는 목록 탐색용이다. 제품 재생이나 서버 명령의 권한은 실행 단계에서 따로 확인한다.
	unordered_map<string, VALTAN_EFFECT_AUTHORING_LABEL> m_ValtanEffectAuthoringLabels;
	string m_strValtanEffectAuthoringLabelStatus;
	unordered_map<string, vector<VALTAN_CLIP_OCCURRENCE_VIEW>> m_ValtanFullRestoreSourceClips;
	string m_strValtanFullRestoreSourceStatus;
	shared_ptr<const EFFECT_RESOURCE_CATALOG_SNAPSHOT> m_pValtanEffectResourceSnapshot;
	VALTAN_VIEW_ADMISSION m_eValtanEffectResourceAdmission = VALTAN_VIEW_ADMISSION::UNLOADED;
	string m_strValtanEffectResourceStatus;
	bool_t m_bValtanEffectResourceLoadAttempted = false;
	VALTAN_CINEMATIC_EFFECT_LIBRARY m_ValtanCinematicEffectLibrary;
	string m_strValtanCinematicEffectStatus;
	bool_t m_bValtanCinematicEffectLoadAttempted = false;
	optional<EFFECT_RESOURCE_KEY> m_PendingTypedEffectResourceOpen;
	vector<CLASS_MOVIE_RESOURCE_ROW> m_ClassMovieResources;
	optional<string> m_PendingClassMovieEditor;
	CLASS_MOVIE_CALLBACKS m_ClassMovieCallbacks;
	CClassMovieInspector m_ClassMovieInspector;
	string m_strClassMovieId;
	bool m_bClassMovieLoop = false;
	bool m_bClassMovieSelectionRepeat = false;
	vector<string> m_ClassMovieFilterTargetIds;
	bool m_bClassMovieScrubbing = false;
	float m_fClassMovieSeekSeconds = 0.f;
	string m_strClassMovieStatus;
	// 브라우저는 읽기 전용 표본을 사용한다. 선택한 원본 문서의 편집과 저장은 기존 소유자가 맡는다.
	map<string, EFFECT_DOCUMENT_DESC> m_CinematicElementDocuments;
	map<string, string> m_CinematicElementErrors;
	array<char, 192> m_CinematicElementSearch{};
	string m_strCinematicSoloOccurrence;
	unordered_map<string, size_t> m_BossProductCueMappingCounts;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> m_pSelectedVisualSourceProjection;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> m_pVisualPreviewProjection;
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> m_pArtistFSourcePreparation;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> m_pArtistFSourceProjection;
	unordered_map<string, EFFECT_MATERIAL_EXECUTION_DESC> m_ArtistFMaterialExecutionSnapshots;
	ARTIST_F_PREPARATION_STATE m_eArtistFSourcePreparationState = ARTIST_F_PREPARATION_STATE::UNATTEMPTED;
	ARTIST_F_PREPARATION_STATE m_eArtistFMaterialPreparationState = ARTIST_F_PREPARATION_STATE::UNATTEMPTED;
	optional<PENDING_DOCUMENT_LOAD> m_PendingDocumentLoad;
	/* Refresh가 현재 세션의 트리를 다시 만든다. 읽기가 잠시 실패해도
	   기존 트리를 유지해 보던 항목이 사라지지 않게 한다. */
	VALTAN_PATTERN_TREE_VIEW m_ValtanPatternTree;
	enum class VALTAN_GRAPH_REFRESH_STATE : uint8_t
	{
		IDLE,
		PENDING,
		ADMITTED,
		STALE_REVISION,
		FAILED,
	};
	CBalanceTool* m_pBalanceTool = nullptr;
	VALTAN_GRAPH_REFRESH_STATE m_eValtanGraphRefreshState = VALTAN_GRAPH_REFRESH_STATE::IDLE;
	bool_t m_bValtanGraphRefreshRequested = false;
	string m_strPendingValtanGraphRefreshRevision;
	string m_strActiveValtanGraphRefreshRevision;
	string m_strCommittedValtanGraphRevision;
	CEncounterPatternReference m_ValtanProductFallbackEncounter;
	CMapEffectDocument m_ValtanAreaMapEffectDocument;
	std::filesystem::path m_ValtanAreaMapEffectPath;
	string m_strValtanAreaMapEffectBaseline;
	string m_strValtanAreaMapEffectStatus;
	bool_t m_bValtanAreaMapEffectLoadAttempted = false;
	bool_t m_bValtanAreaMapEffectLastRefreshSucceeded = false;
	bool_t m_bValtanAreaMapEffectDirty = false;
	optional<MAP_EFFECT_WORLD_PRESENTATION> m_StaticAreaPreviewPresentation;
	CWorldDestructionDocument m_ValtanEtherWallDocument;
	string m_strSelectedValtanEtherPlacement;
	bool_t m_bValtanEtherWallLoadAttempted = false;
	bool_t m_bValtanEtherFallPreviewPlaying = false;
	f32_t m_fValtanEtherPreviewFraction = 0.f;
	optional<MAP_EFFECT_WORLD_PRESENTATION> m_UnpublishedStaticAreaWorldDraft;
	VALTAN_TOOL_TEST_INVENTORY m_ValtanToolTestInventory;
	string m_strValtanPatternTreeStatus;
	VALTAN_VIEW_ADMISSION m_eValtanPatternTreeAdmission = VALTAN_VIEW_ADMISSION::UNLOADED;
	bool_t m_bValtanPatternTreeLoaded = false;
	bool_t m_bValtanPatternTreeLoadAttempted = false;
	bool_t m_bValtanPatternTreeLastRefreshSucceeded = false;
	bool_t m_bValtanPatternTreeReloadRetryPending = false;
	double m_dNextValtanPatternTreeReloadRetrySeconds = 0.0;
	bool_t m_bValtanProductFallbackReady = false;
	VALTAN_PATTERN_AUTHORING_EFFECT_DOCUMENT
	m_ValtanPatternAuthoringEffects;
	string m_strValtanPatternAuthoringEffectsBaseline;
	string m_strValtanPatternAuthoringEffectsStatus;
	bool_t m_bValtanPatternAuthoringEffectsLoaded = false;
	bool_t m_bValtanPatternAuthoringEffectsLastRefreshSucceeded = false;
	string m_strSelectedValtanPatternId;
	optional<VALTAN_PATTERN_EFFECT_SELECTION> m_SelectedValtanPatternEffect;
	optional<VALTAN_PATTERN_EFFECT_SELECTION> m_PendingValtanPatternEffectDeletion;
	optional<VALTAN_PATTERN_PRODUCT_UNLINK_OPERATION> m_ValtanPatternProductUnlinkOperation;
	string m_strActiveValtanPatternDraftId;
	VALTAN_PATTERN_PREVIEW_PATH m_eActiveValtanPatternDraftPreviewPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
	string m_strValtanPatternEffectStatus;
	string m_strValtanServerPatternStatusPatternId;
	string m_strValtanServerPatternStatus;
	VALTAN_PATTERN_PREVIEW_PATH m_eValtanDashAuthoringTimelinePath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
	vector<SYNCHRONIZED_ANIMATION_CLIP> m_SynchronizedAnimationClips;
	vector<ANIMATION_EFFECT_PREVIEW_CANDIDATE> m_PlayerPreviewCueCandidates;
	vector<string> m_AnimationClipDisplayLabels;
	vector<string> m_AnimationClipSearchTokens;
	EFFECT_ELEMENT_KIND m_eSelectedEffectType = EFFECT_ELEMENT_KIND::MESH;
	EFFECT_AUTHORING_FAMILY m_eSelectedAuthoringFamily = EFFECT_AUTHORING_FAMILY::MESH;
	EFFECT_DOCUMENT_SOURCE m_eActiveDocumentSource = EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT;
	EFFECT_DOCUMENT_PREVIEW_INTENT m_eActiveDocumentPreviewIntent =
		EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT;
	std::filesystem::path m_ActiveDocumentPath;
	string m_strActiveDocumentBaselineCanonical;
	// 그룹 재생·삭제·복제에는 편집 세션의 stable ID를 쓴다. 행을
	// 표시해도 Detail의 선택은 유지하며 표시 여부는 문서에 저장하지 않는다.
	// 피벗 선택은 이번 편집 세션에 보관하고, 문서에는 결과로 계산한 Element의 이동·회전·크기만 저장한다.
	// Effect_Tool_Detail.cpp의 CEffect_Tool::Render_CurrentEffectAttachmentGroups에서 elementId 필드에 값을 기록한다.
	// Effect_Tool_Detail.cpp의 CEffect_Tool::Render_CurrentEffectAttachmentGroups에서 elementId·pivotMode 값을 읽는다.
	struct GROUP_ROTATION_EDIT_STATE
	{
		int pivotMode = 1; // 회전 중심은 그룹 중심·부착 원점·사용자가 정한 로컬 점·Element 원점 중에서 고른다.
		float3_t customPivot{};
		string elementId; // 선택한 요소가 비어 있으면 부착 그룹 전체를 회전한다.
	};
	unordered_map<string, GROUP_ROTATION_EDIT_STATE> m_GroupRotationEdits;
	set<string, std::less<>> m_MarkedElementIds;
	// 문서를 교체할 때 기존 행 표시를 비운다. 현재 문서에 표시를 추가해도 행 ID는 유지한다.
	bool_t m_bMarkedElementIdsNeedPrune = false;
	bool_t m_bCurrentEffectGroupByAnchor = true;
	string m_strArtistFSourceSnapshotStatus;
	string m_strOccurrenceTuningBaselineCanonical;
	std::filesystem::path m_OccurrenceTuningPath;
	string m_strSourceAuthoringOverlayBaselineCanonical;
	std::filesystem::path m_SourceAuthoringOverlayPath;
	EFFECT_OCCURRENCE_LOCAL_TRANSFORM m_SelectedOccurrenceSourceTransform;
	string m_strUnifiedCandidateStatus;

	array<char_t, 129> m_NewAssetId{};
	array<char_t, 257> m_NewDisplayName{};
	array<char_t, 129> m_NewElementId{};
	array<char_t, 129> m_NewStaticAreaEffectAssetId{};
	array<char_t, 129> m_NewStaticAreaIndependentId{};
	array<char_t, 129> m_NewStaticAreaPlacementId{};
	array<char_t, 129> m_NewStaticAreaDisplayName{};
	array<char_t, 129> m_AnimationClipFilter{};

	float4x4_t m_PreviewWorldRoot{};
	float4x4_t m_ProductCueSnapshotRoot{};
	EFFECT_TRANSFORM_DESC m_CueTransferLocalTransform{};
	EFFECT_FOLLOW_POLICY m_eCueTransferFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	EFFECT_ORIENTATION_POLICY m_eCueTransferOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
	EFFECT_STOP_POLICY m_eCueTransferStopPolicy = EFFECT_STOP_POLICY::NATURAL;
	uint32_t m_iValtanWorldOwnerStageDurationMs = 0u;
	uint32_t m_iValtanReferenceEffectStartMs = 0u;
	bool_t m_bReconstructedDiagnosticActive = false;
	bool_t m_bReconstructedSourceRuntimeActive = false;
	bool_t m_bReconstructedSourceRuntimeStartPending = false;
	bool_t m_bReconstructedSourceRuntimeNaturalTailActive = false;
	CAnimationHistoricalPoseBinding m_ReconstructedSourceRuntimePoseBinding;
	CAnimationHistoricalPoseBinding m_ValtanBossPatternPoseBinding;
	EFFECT_TRANSFORM_DESC m_ValtanBossPatternSocketLocalTransform{};
	string m_strValtanBossPatternPreviewEffectAssetId;
	string m_strValtanBossPatternAnchorSlotId;
	string m_strValtanBossPatternBoneName;
	f32_t m_fValtanBossPatternAnimationDurationSeconds = 0.f;
	bool_t m_bValtanBossPatternTransformHistoryRequired = false;
	bool_t m_bValtanBossPatternTransformHistoryActive = false;
	bool_t m_bDocumentDirty = false;
	bool_t m_bActiveDocumentDrawable = false;
	bool_t m_bActiveDocumentMatchesRuntime = false;
	// Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_SavedAuthoredEffectSection에서 Path·strDisplayName 필드에 값을 기록한다.
	// Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_SavedAuthoredEffectSection에서 Path·strStatus 값을 읽는다.
	struct SAVED_KOUKU_EFFECT_SOURCE final
	{
		std::filesystem::path Path;
		string strDisplayName, strStatus, strLoadStatus;
	};
	bool_t m_bCatalogMetadataViewInitialized = false;
	bool_t m_bMeshAuthoringDraftInitialized = false;
	bool_t m_bOccurrenceTuningDirty = false;
	bool_t m_bOccurrenceTransformDraftDirty = false;
	bool_t m_bSourceAuthoringOverlayNeedsInitialSave = false;
	bool_t m_bDiscardConfirmationRequested = false;
	bool_t m_bDiscardActiveDocumentDraftConfirmationRequested = false;
	bool_t m_bPromoteConfirmationRequested = false;
	bool_t m_bPendingDocumentLoadModalRequested = false;
	bool_t m_bProductCueSnapshotCaptured = false;
	/* 스킬 전체의 시험 재생에서만 서버가 받아 둔 콤보 입력의 단계 경계를
	   사용한다. 일반 Product Play는 선택한 큐와 클립 하나를 재생한다. */
	bool_t m_bBufferedComboTestActive = false;
	LostArk::Shared::CHARACTER_CLASS_ID m_eBufferedComboTestClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	LostArk::Shared::SKILL_ID m_iBufferedComboTestSkillId = LostArk::Shared::INVALID_SKILL_ID;
	f32_t m_fBufferedComboTestDurationSeconds = 0.f;
	f32_t m_fBufferedComboTestOccurrenceOffsetSeconds = 0.f;
	f32_t m_fProductCueActionFacingYawDegrees = 0.f;
	bool_t m_bProductCueActionFacingCaptured = false;
	uint64_t m_iFrameNumber = 0u;
	uint64_t m_iSynchronizedAnimationTargetGeneration = 0u;
	uint64_t m_iAnimationClipLabelTargetGeneration = 0u;
	uint64_t m_iArtistFSourceSnapshotRevision = UINT64_MAX;
	uint64_t m_iArtistFMaterialExecutionSnapshotRevision = UINT64_MAX;
	uint64_t m_iArtistFSourcePreparationAttemptRevision = UINT64_MAX;
	uint64_t m_iArtistFMaterialPreparationAttemptRevision = UINT64_MAX;
	uint32_t m_iCueTransferDurationMs = 250u;
	size_t m_iSynchronizedAnimationClipIndex = 0u;
	uint64_t m_iSynchronizedAnimationLoopEpoch = 0u;
	size_t m_iPlayerPreviewCueCandidateIndex = 0u;
	f32_t m_fReconstructedSourceRuntimeClockSeconds = 0.f;
	f32_t m_fReconstructedSourceRuntimeTailSeconds = 0.f;
	string m_strDocumentStatus;
	string m_strEffectEditorOpenErrorId;
	string m_strEffectEditorOpenError;
	string m_strDirectAuthoredEditableStatus;
	string m_strActiveDocumentDrawableError;
	shared_ptr<const EFFECT_DOCUMENT_DESC> m_pRuntimeEquivalenceDocument;
	string m_strRuntimeEquivalenceCanonical;
	string m_strElementStatus;
	string m_strAnimationClipLabelStatus;
	// 카테고리를 바꿔도 이전 직업·검색어와 새 이펙트의 선택 요청을 보관한다.
	// Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_SavedAuthoredEffectSection에서 SavedEffectOrganization·SavedKoukuEffectSources 필드에 값을 기록한다.
	// Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_SavedAuthoredEffectSection에서 SavedEffectOrganization·SavedKoukuEffectSources 값을 읽는다.
	struct ALL_EFFECTS_STATE final
	{
		EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND category = EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS;
		LostArk::Shared::CHARACTER_CLASS_ID playerClass = LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER;
		array<char_t, 129> search{};
		vector<EFFECT_SKILL_TREE_ENTRY> Skills;
		// 새 이름은 현재 열린 자산의 ID 입력과 분리한다. 기존 파일을 새 문서의 저장 대상으로 쓰지 않는다.
		array<char_t, 257> NewManualEffectName{};
		uint32_t iManualEffectSerial = 0u;
		int32_t iNewEffectCategory = 0;
		bool_t bNewEffectValtanOwner = false;
		bool_t bNewEffectKoukuOwner = false;
		int32_t iNewEffectKoukuGate = 0;
		bool_t bOpenNewEffectModal = false;
		bool_t bRevealCreatedEffect = false;
		string strNewEffectPatternId;
		optional<pair<string, string>> PendingValtanPatternEffectAppend;
		bool_t bAllEffectsRefreshAttempted = false;
		bool_t bSavedEffectOrganizationLoaded = false;
		map<string, pair<string, vector<string>>> SavedEffectOrganization;
		map<string, SAVED_KOUKU_EFFECT_SOURCE> SavedKoukuEffectSources;
		EFFECT_TOOL_KOUKU_EFFECT_TREE SavedKoukuEffectTree;
		// 저장 목록에 합친 현재 미저장 행은 문서 전환 때 제거하고 첫 Save에서 정식 행으로 교체한다.
		string strSavedKoukuDraftAssetId;
		string strSavedKoukuInventoryStatus;
	};
	ALL_EFFECTS_STATE m_AllEffectsView;

	// 저장본의 도메인과 stable ID로 현재 행과 복제할 Element를 찾는다.
	// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles에서 Files·bRefreshAttempted 필드에 값을 기록한다.
	// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles에서 strSelectedAssetId 값을 읽는다.
	struct DATA_FILES_STATE final
	{
		vector<EFFECT_DATA_FILE_ENTRY> Files;
		vector<string> Domains;
		string strSelectedAssetId;
		string strSelectedElementId;
		string strSelectedDomainId = "DimensionMaster";
		array<char_t, 129> Search{};
		bool_t bRefreshAttempted = false;
	};
	DATA_FILES_STATE m_DataFilesWindow;

	// 선택 항목과 미적용 편집값을 함께 보관한다. Apply 시에만 열린 문서로 복사한다.
	// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_ApplyDraftAndSave에서 ElementDraft·ModelCueDraft 필드에 값을 기록한다.
	// Effect_Tool_Editing.cpp의 CEffect_Tool::Capture_DocumentHistory에서 eSelection·strSelectedComponentId 값을 읽는다.
	struct EFFECT_DETAIL_STATE final
	{
		optional<EFFECT_PARTICLE_SYSTEM_DESC> ParticleSystemDraft;
		optional<EFFECT_ELEMENT_DESC> ElementDraft;
		optional<EFFECT_MODEL_CUE_DESC> ModelCueDraft;
		EFFECT_DETAIL_SELECTION eSelection = EFFECT_DETAIL_SELECTION::NONE;
		string strSelectedElementId;
		string strSelectedElementGroupId;
		string strSelectedModelCueId;
		string strSelectedOwnerControlId;
		string strSelectedComponentId;
		string strSelectedEmitterId;
		string strSelectedSourceModuleId;
		string strSelectedRuntimeOccurrenceEffectId;
		string strSelectedRuntimeOccurrenceId;
		string strSelectedRuntimeOccurrenceRowSha256;
		string strSelectedRuntimeOccurrenceElementId;
		string strSelectedRuntimeOccurrenceEmitterPath;
		string strDetailDraftElementId;
		string strDetailDraftCapabilityReason;
		array<char_t, 257> ModelCueAssetIdDraft{};
		array<char_t, 129> ModelCueClipNameDraft{};
		double fDetailDraftPreviewDueSeconds = 0.0;
		bool_t bParticleSystemDraftDirty = false;
		bool_t bDetailDraftDirty = false;
		bool_t bDetailDraftPortableRecipeReadOnly = false;
		bool_t bDetailDraftCapabilityDeferred = false;
		bool_t bDetailDraftPreviewPending = false;
		bool_t bDetailDraftPreviewRestartRequested = false;
		bool_t bModelCueDraftDirty = false;
		string strStatus;
	};
	EFFECT_DETAIL_STATE m_EffectDetail;

	// 프리뷰 프레임의 재생 시간과 표시 필터를 보관한다. 시퀀서가 재생을 소유하면 이 시계는 정지한다.
	// Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow에서 bPendingWorldPivotPick·bPlaying 필드에 값을 기록한다.
	// Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectProductCue에서 bPlaying·bPreviewScreenPostEnabled 값을 읽는다.
	struct EFFECT_PREVIEW_STATE final
	{
		EFFECT_PREVIEW_FILTER eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
		EFFECT_PREVIEW_PIVOT_KIND ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT;
		string strPreviewIsolationElementId;
		string strPreviewIsolationGroupId;
		vector<string> PreviewIsolationElementIds;
		string strPreviewIsolationModelCueId;
		EFFECT_AUTHORING_FAMILY ePreviewIsolationAuthoringFamily = EFFECT_AUTHORING_FAMILY::END;
		string strPreviewAnchorSlotId = "root";
		array<char_t, 129> PreviewAnchorBuffer{};
		array<char_t, 129> AnchorBoneFilter{};
		float2_t vMouseViewportPosition{};
		float3_t vPickedWorldPosition{};
		f32_t fTimeSeconds = 0.f;
		f32_t fDurationSeconds = 1.f;
		bool_t bPlaying = false;
		bool_t bSkipNextWorldPreviewDelta = false;
		bool_t bLoop = true;
		bool_t bPreviewVisibleRequested = false;
		bool_t bPreviewScreenPostEnabled = true;
		bool_t bPendingWorldPivotPick = false;
		string strStatus;
		string strPreviewAnimationStatus;
	};
	EFFECT_PREVIEW_STATE m_Preview;

	// 카탈로그 색인과 필터 결과를 함께 갱신해 현재 선택한 리소스만 연결한다.
	// Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Rebuild_ResourceBrowserView에서 VisibleResourceIndices·eResourceViewFileKind 필드에 값을 기록한다.
	// Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid에서 ResourceCategory·ResourceFilter 값을 읽는다.
	struct RESOURCE_BROWSER_STATE final
	{
		vector<EFFECT_RESOURCE_CATALOG_ENTRY> Catalog;
		vector<EFFECT_RESOURCE_DOMAIN_CATALOG> Domains;
		unordered_map<string, vector<EFFECT_RESOURCE_CATALOG_ENTRY>> ResourceCatalogByDomain;
		unordered_map<string, EFFECT_RESOURCE_DOMAIN_CATALOG> ResourceDomainCatalogById;
		vector<size_t> VisibleResourceIndices;
		string strSelectedResourceSlotId = "meshModel";
		string strSelectedResourceAssetId;
		string strResourceViewFilter;
		string strResourceViewDomainId;
		string strResourceViewCategory;
		string strResourceViewKindCategory;
		string strMeshShapeCategory = "All";
		string strTextureKindCategory = "All";
		array<char_t, 129> ResourceFilter{};
		array<char_t, 129> ResourceCategory{};
		bool_t bResourceCatalogRefreshAttempted = false;
		uint64_t iResourceCatalogRevision = 0u;
		uint64_t iResourceViewRevision = UINT64_MAX;
		EFFECT_RESOURCE_FILE_KIND eResourceViewFileKind = EFFECT_RESOURCE_FILE_KIND::END;
		EFFECT_RESOURCE_FILE_KIND eResourceLibraryFileKind = EFFECT_RESOURCE_FILE_KIND::MODEL;
		string strStatus;
	};
	RESOURCE_BROWSER_STATE m_ResourceBrowser;

	// 도구가 시퀀서와 월드 배치를 함께 보관하고 레벨 전환 때 재생 객체를 해제한다.
	// Effect_Tool_Workspace.cpp의 CEffect_Tool::Configure_AuthoringWorkspace에서 pResources·pSequencer 필드에 값을 기록한다.
	// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocumentAs에서 pResources·strAuthoringParentId 값을 읽는다.
	struct AUTHORING_SEQUENCER_STATE final
	{
		unique_ptr<CEffectAuthoringResourceTree> pResources;
		shared_ptr<CEffectAuthoringSequencer> pSequencer;
		KOUKU_PATTERN_PREVIEW_PROVIDER KoukuPatternPreviewProvider;
		optional<EFFECT_TOOL_KOUKU_PATTERN_PREVIEW> KoukuPatternPreviewContext;
		string strKoukuPatternPreviewStatus;
		vector<EFFECT_COMPOSITION_WORLD_RESOURCE> AuthoringWorldObjects;
		unordered_map<CEffectObject*, uint32_t> AuthoringOccurrenceLevels;
		unordered_map<CEffectObject*, shared_ptr<const EFFECT_DOCUMENT_DESC>> AuthoringOccurrenceDocuments;
		unordered_map<string, string> AuthoringParents;
		string strAuthoringParentId, strAuthoringWorldStatus;
		bool bAuthoringWorldLoaded = false;
		bool bOpenSourceEditor = false;
		int iAuthoringResourceSource = 0;
	};
	AUTHORING_SEQUENCER_STATE m_Sequencer;

private:
	// 저장된 이펙트 검색과 표시
	static bool Has_SingleCuePerStage(
		const vector<EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE>& ProductCues, const PLAYER_SKILL_DEFINITION& Skill);
	static auto Matches_EffectOwner(bool_t bWorld, const string_view id);
	auto Get_SavedEffectLabel(
		map<string, EFFECT_TOOL_KOUKU_EFFECT_VIEW>& worldLabels, const bool_t& bWorld, const string& id)
		-> const EFFECT_TOOL_KOUKU_EFFECT_VIEW&;
	bool Matches_SavedEffectSearch(const string& strSearch, const string& id);
	static auto Get_WorldEffectOrder(const string& id);
	static bool Compare_WorldEffectIds(const string& left, const string& right);
	const std::filesystem::path* Resolve_SavedEffectSource(
		map<string, SAVED_KOUKU_EFFECT_SOURCE>::iterator source,
		const string& strEffectAssetId,
		const bool_t& bWorld,
		const bool exact,
		string& status);
	void Render_SavedEffectRow(
		map<string, EFFECT_TOOL_KOUKU_EFFECT_VIEW>& worldLabels, const bool_t& bWorld, const string& strEffectAssetId);

private:
	// DataFiles
	static void Register_SavedEffectAsset(
		unordered_map<string, const EFFECT_SKILL_TREE_ENTRY*>& SavedEffectSkillByAssetId,
		const EFFECT_SKILL_TREE_ENTRY& Entry,
		const string_view AssetId);
	static auto Find_SavedEffectSkill(
		unordered_map<string, const EFFECT_SKILL_TREE_ENTRY*>& SavedEffectSkillByAssetId,
		const EFFECT_DATA_FILE_ENTRY& DataFile) -> const EFFECT_SKILL_TREE_ENTRY*;
	bool Matches_SavedEffectContent(
		const string& strDataFileSearch,
		unordered_map<string, const EFFECT_SKILL_TREE_ENTRY*>& SavedEffectSkillByAssetId,
		const EFFECT_DATA_FILE_ENTRY& DataFile);

private:
	// 부착 요소 편집
	struct ATTACHMENT_GROUP_EDIT;
	void Render_AttachmentGroupControls(
		const ATTACHMENT_GROUP_EDIT& State, const EffectToolDetail::ATTACHMENT_ELEMENT_GROUP& group);
	static void Render_DecalReceiver(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged);

private:
	// 문서 탐색과 불러오기
	void Refresh_ObservedValtanProductCache(const std::filesystem::path& Path);
	bool Complete_PartialValtanPreview(const PENDING_DOCUMENT_LOAD& Pending, string Reason);
	static bool Report_SkillRefreshFailure(string& ClassError, const string& strReason);
	static bool Compare_BoundProductCues(
		const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Left, const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Right);
	struct CLASS_EFFECT_COLLECTION;
	bool_t Collect_ClassEffects(const CLASS_EFFECT_COLLECTION& State, const LostArk::Shared::CHARACTER_CLASS_ID eClass);
	static void Record_RejectedDocument(
		size_t& iRejectedDocumentCount, string& strFirstRejectedDocument, const string& strReason);
	static auto Resolve_SavedDocumentDomain(
		map<string, string>& SkillDomains,
		const string& strAssetId,
		const std::filesystem::path& RelativePath,
		const EFFECT_DOCUMENT_SOURCE eSource);
	struct EFFECT_DIRECTORY_SCAN;
	bool_t Scan_EffectDirectory(
		const EFFECT_DIRECTORY_SCAN& State,
		const std::filesystem::path& RelativeRoot,
		const EFFECT_DOCUMENT_SOURCE eSource);

private:
	// 분포 곡선과 좌표 변환
	static auto Get_CurvePoint(
		float& Minimum,
		float& Maximum,
		const float& EndTime,
		const ImVec2& Size,
		const ImVec2& Start,
		float Time,
		float Amount);
	static auto Interpolate_CurveMidpoint(const float4_t& Left, const float4_t& Right);

private:
	// 재질 변수와 입력 범위
	struct SCALAR_CONTROL_DESC;
	struct VECTOR_CONTROL_DESC;
	struct SCALAR_CONTROL;
	struct VECTOR_CONTROL;
	static bool Matches_OrderedScalars(
		const EFFECT_MATERIAL_EXECUTION_DESC& Execution, const span<const string_view>& Names, const size_t iCount);
	static bool Matches_OrderedVectors(
		const EFFECT_MATERIAL_EXECUTION_DESC& Execution, const span<const string_view>& Names);
	static bool Matches_ScalarBounds(
		const EFFECT_MATERIAL_EXECUTION_DESC& Execution, const span<const array<f32_t, 2u>>& Bounds);
	static bool Matches_VectorBounds(
		const EFFECT_MATERIAL_EXECUTION_DESC& Execution, const array<f32_t, 2u>& RgbMaximums);
	static auto Find_MaterialScalar(EFFECT_ELEMENT_DESC& Element, const string_view strName)
		-> const EFFECT_MATERIAL_SCALAR_PARAMETER_DESC*;
	static auto Find_MaterialVector(EFFECT_ELEMENT_DESC& Element, const string_view strName)
		-> const EFFECT_MATERIAL_VECTOR_PARAMETER_DESC*;
	static auto Find_MaterialScalarOverride(EFFECT_ELEMENT_DESC& Element, const string_view strName)
		-> const EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC*;
	static auto Has_MaterialColorOverride(EFFECT_ELEMENT_DESC& Element, const string_view strName);
	void Render_TunedScalar(
		EFFECT_ELEMENT_DESC& Element,
		bool_t& bChanged,
		const SCALAR_CONTROL_DESC& Control,
		const f32_t fMinimum,
		const f32_t fMaximum);
	void Render_TunedVector(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged, const VECTOR_CONTROL_DESC& Control);
	static void Add_ScalarControl(
		vector<SCALAR_CONTROL>& ScalarControls,
		unordered_map<string, size_t>& ScalarCounts,
		const string& strName,
		const f32_t fValue);
	static void Add_VectorControl(
		vector<VECTOR_CONTROL>& VectorControls,
		unordered_map<string, size_t>& VectorCounts,
		const string& strName,
		const float4_t& vValue);
	static void Add_ExecutionVectors(
		vector<VECTOR_CONTROL>& VectorControls,
		unordered_map<string, size_t>& VectorCounts,
		const vector<EFFECT_MATERIAL_VECTOR_PARAMETER_DESC>& Values);
	static bool Is_AuthorableVisualRow(
		const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& AuthoringProjection,
		const EFFECT_VISUAL_PROGRAM_ROW& Row);
	static bool Is_AuthorableSupplementalRow(
		const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& AuthoringProjection,
		const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Row);
	bool_t Load_ArtistEmitterSeed(const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter);
	void Render_LerpToggle(bool_t& bChanged, const char* pLabel, bool_t& bEnabled);

private:
	// OccurrenceAuthoring
	bool Report_ArtistPreviewFailure(const shared_ptr<CEffectObject>& pObject, string Reason);

private:
	// 미리보기와 상태 복원
	void Preserve_PreviewDependencies(
		EFFECT_DOCUMENT_DESC& Preview, const EFFECT_DOCUMENT_DESC& Document, vector<string>*& drawElementIds) const;
	static void Include_PreviewDependency(
		set<string, std::less<>>& included, vector<string>& pending, const string& id);
	bool Restore_ComboIsolation(
		bool_t bPreviousPreviewObjectAvailable,
		const EFFECT_PREVIEW_SUBMISSION_ISOLATION& PreviousPreviewSubmissionIsolation,
		string& strError);
	struct COMBO_PREVIEW_FIELDS;
	void Restore_ComboFields(const COMBO_PREVIEW_FIELDS& State);
	struct BUFFERED_COMBO_RESTORE;
	bool Restore_BufferedComboPreview(
		const BUFFERED_COMBO_RESTORE& State, const bool_t bTestStateMutated, string& strOutError);
	static bool Compare_ProductCueStages(
		const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Left, const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Right);
	bool Report_ValtanRestoreFailure(string& strOutError, string Reason);
	static auto Owns_PreviewDocument(const string& DocumentAssetId, const string_view ProductAssetId);

private:
	// 리소스 슬롯 선택
	void Render_PreviewFilterChoice(const char* pLabel, const EFFECT_PREVIEW_FILTER eFilter);
	void Render_ResourceSlotCard(
		const EFFECT_ELEMENT_DESC* pElement,
		string& strResetSlot,
		bool_t bMeshAuthoringDraft,
		const EFFECT_RESOURCE_BINDING_DESC* pBinding,
		const string& strSlotId,
		const string& strLabel,
		const EFFECT_RESOURCE_FILE_KIND eFileKind,
		const bool_t bModified);
	static auto Is_ResourceSlotModified(const EFFECT_ELEMENT_DESC* pElement, const string_view strSlotId);
	static auto Is_AuthoringSlotId(vector<string_view>& AuthoringSlots, const string_view strSlotId);

private:
	// 원본 변환 이력
	bool Report_ReconstructionFailure(const shared_ptr<CEffectObject>& pObject, const string& Reason);

private:
	// 발탄 패턴과 소스 연결
	enum class EDITOR_SOURCE_KIND;
	struct LINKED_EDITOR_SOURCE;
	struct RUNTIME_VALTAN_PRODUCT_SOURCE;
	struct RUNTIME_VALTAN_EFFECT_ROW;
	static void Append_LinkedValtanSource(
		vector<LINKED_EDITOR_SOURCE>& LinkedSources,
		const string& Id,
		const EDITOR_SOURCE_KIND Kind,
		const EFFECT_RESOURCE_OWNER_KIND Owner = EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT);
	static bool Compare_LinkedValtanSources(const LINKED_EDITOR_SOURCE& A, const LINKED_EDITOR_SOURCE& B);
	void Collect_LinkedValtanSources(
		const VALTAN_PATTERN_AUTHORING_EFFECT_BINDING*& pBinding,
		vector<LINKED_EDITOR_SOURCE>& LinkedSources,
		bool_t& bLinkedSourcesReady,
		const VALTAN_PATTERN_VIEW& Pattern);
	void Record_ValtanEditorOpen(const string& Id, const bool_t Succeeded);
	void Render_ValtanEditorOpenError(const string& Id, const char* Text = "Open not applied");
	void Open_ValtanSourceWithoutPreview(
		const std::filesystem::path* Path,
		const LINKED_EDITOR_SOURCE& Source,
		const VALTAN_PATTERN_VIEW& Pattern,
		const string& Reason);
	void Open_LinkedValtanSource(const VALTAN_PATTERN_VIEW& Pattern, const LINKED_EDITOR_SOURCE& Source);
	static auto Resolve_ValtanRuntimeRow(
		vector<RUNTIME_VALTAN_EFFECT_ROW>& RuntimeRows,
		unordered_map<string, size_t>& RuntimeRowIndices,
		const string& strEffectAssetId) -> RUNTIME_VALTAN_EFFECT_ROW&;
	static void Append_UniqueValtanStage(vector<const VALTAN_STAGE_VIEW*>& Stages, const VALTAN_STAGE_VIEW& Stage);
	struct VALTAN_PLAYBACK_METADATA;
	void Prepare_ValtanPlaybackMetadata(const VALTAN_PLAYBACK_METADATA& State);
	void Select_ValtanRuntimeRow(const VALTAN_PATTERN_VIEW& Pattern, const RUNTIME_VALTAN_EFFECT_ROW& Row);
	void Select_ValtanSource(const VALTAN_PATTERN_VIEW& Pattern);
	void Open_ValtanRestoreSource(
		const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY* Source, const VALTAN_PATTERN_VIEW& Pattern, bool_t Play);
	static bool Rollback_ValtanCatalogWrite(
		string& previousCatalog,
		string& candidateCatalog,
		std::filesystem::path& catalogPath,
		shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION>& candidate,
		bool& runtimeCommitted,
		string& status,
		const string& failure);
	bool Open_ValtanStandaloneDocument(
		const std::filesystem::path& Path, const string& strEffectAssetId, string Reason);
	auto Keep_OpenedValtanDocument(const string& strEffectAssetId, bool_t bQueuePlayCompleteAfterLoad, string Reason);
	bool Keep_ValtanLabels(const string& Status);
	static void Collect_ValtanV1Names(
		unordered_map<string, string>& SavedNames,
		unordered_map<string, string>& SavedSearch,
		const vector<CEffectAuthoringResourceTree::RESOURCE>& Rows);
	static void Join_ValtanPatternLabels(
		VALTAN_EFFECT_AUTHORING_LABEL& Label,
		VALTAN_FULL_RESTORE_CLIP_INDEX::const_iterator Restore,
		const bool_t& bDashLibrary,
		const string& Id,
		const string& SavedName,
		VALTAN_FULL_RESTORE_CLIP_INDEX& SourceClips,
		unordered_map<string, string>& CreationParents,
		const VALTAN_PATTERN_VIEW& Pattern);
	bool Load_ValtanFriendlyNames(
		CValtanCanonicalProductReadAdmission& CanonicalAdmission, VALTAN_PATTERN_TREE_VIEW& FriendlySourceView);

private:
	// 월드 이펙트 배치와 게시
	struct SOURCE_ROW;
	void Render_ValtanTreeResources(const string& strSearch);
	void Render_ValtanPatternActions(set<string, std::less<>>& VisiblePatternIds);
	static bool Matches_EncounterPattern(const string& strSearch, const ENCOUNTER_PATTERN_REFERENCE& Pattern);
	static void Render_EncounterGroup(
		const string& strSearch,
		const char_t* const pLabel,
		const vector<const ENCOUNTER_PATTERN_REFERENCE*>& Patterns);
	static bool Compare_ValtanSourceRows(const SOURCE_ROW& A, const SOURCE_ROW& B);
	void Render_ValtanSourceRows(vector<SOURCE_ROW>& Rows);
	void Render_ValtanResourceRows(
		const string& strSearch, const char_t* pLabel, const vector<const EFFECT_RESOURCE_DESCRIPTOR*>& Rows);
	static auto Matches_MapSurface(const string& strSearch, const MAP_EFFECT_SURFACE_PRESENTATION& row);
	static bool Matches_MapWorldEffect(const string& strSearch, const MAP_EFFECT_WORLD_PRESENTATION& row);
	static auto Run_AreaEffectPublisher(
		const std::filesystem::path& ProjectRoot, const std::filesystem::path& Publisher, string& OutStatus);
	struct AREA_EFFECT_ROLLBACK;
	bool Rollback_AreaEffectWrite(const AREA_EFFECT_ROLLBACK& State, const string& Failure);

};

NS_END
