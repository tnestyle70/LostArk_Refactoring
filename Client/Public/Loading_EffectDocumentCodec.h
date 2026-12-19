#pragma once

#include "DataJsonFwd.h"
#include "Client_Defines.h"
#include "EffectDataFormat.h"

NS_BEGIN(Client)

struct EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM;

/* Stable acceptance counters for the one-way Artist F Track A -> authored
   document migration.  They deliberately describe authored data, not GPU
   admission or visual acceptance. */
// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Validate_UnifiedEffectPreviewReadiness에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_Artist31470.cpp의 EffectDocumentCodecDetail::InspectArtist31470TrackAUpgrade에서 매개변수로 받는다.
struct EFFECT_ARTIST31470_UNIFIED_UPGRADE_STATS final
{
	size_t iCoreElementCount = 0u;
	size_t iParticleElementCount = 0u;
	size_t iFixedBurstEmitterCount = 0u;
	uint64_t iFixedBurstTotal = 0u;
	size_t iRootBasisBakedCount = 0u;
	size_t iFollowBasisBakedCount = 0u;
	size_t iTypedMaterialCount = 0u;
	size_t iFiniteCommonCount = 0u;
	size_t iFailClosedCount = 0u;
	size_t iMeshPreScaleCount = 0u;
	size_t iPortableParticleRecipeCount = 0u;
	size_t iPortableParticleModuleCount = 0u;
	size_t iPortableParticleDistributionCount = 0u;
};

/* Captured source occurrence inputs for lowering one reconstructed Element to
   an ordinary authored starting state.  The caller owns animation sampling:
   a follow attachment is never approximated by the codec when its exact
   emit-start parent-local transform is unavailable. */
// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft에서 지역 선언에 쓰는 형식이다.
struct EFFECT_GENERIC_AUTHORED_STARTING_BAKE_REQUEST final
{
	/* Cue and emitter-local position/rotation/scale are collapsed in source
	   composition order.  Dynamic velocity and revolution remain the
	   already-lowered ordinary Element's values. */
	EFFECT_TRANSFORM_DESC CueLocalTransform;
	EFFECT_TRANSFORM_DESC EmitterLocalTransform;
	f32_t fScheduleStartDelaySeconds = 0.f;
	f32_t fScheduleLifeTimeSeconds = 1.f;
	f32_t fEmitterDelaySeconds = 0.f;
	f32_t fEmitterDurationSeconds = 0.f;
	uint32_t iEmitterLoopCount = 1u;
	bool_t bAttachmentEnabled = false;
	bool_t bFollowAttachment = false;
	f32_t fSnapshotRootSourceBasisYawDegrees = 0.f;
	bool_t bHasFollowParentLocalTransform = false;
	/* Exact sampled suffix after cue-local space and before the ordinary root.
	   The caller includes any socket/anchor conversion needed by its runtime. */
	float4x4_t FollowParentLocalTransform{};
	float3_t vSourceTypeDataRotationDegrees = {0.f, 0.f, 0.f};
	bool_t bTransformInheritanceEnabled = false;
};

/* One source occurrence imported into one ordinary authored Element.  The
   source identity remains read-only evidence while the target identity and
   display metadata are caller-owned stable authored data.  A material
   execution override, when present, must already have been compiled and
   admitted by a character-independent material compiler. */
// CEffectDocumentCodec::Build_GenericAuthoredElementImportStage(Loading_EffectDocumentCodec_AuthoredElements.cpp)가 Request로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct EFFECT_GENERIC_AUTHORED_ELEMENT_IMPORT_REQUEST final
{
	string strSourceElementId;
	string strTargetElementId;
	string strTargetGroupId;
	string strTargetDisplayName;
	EFFECT_GENERIC_AUTHORED_STARTING_BAKE_REQUEST StartingState;
	bool_t bOverrideMaterialExecution = false;
	EFFECT_MATERIAL_EXECUTION_DESC MaterialExecution;
};

/* Stable one-to-one join for refreshing a previously authored Element from a
   compiler/import stage.  The compiler owns executable recipe and source
   resource data; the authored target keeps only the fields that the Effect
   Tool is expected to tune by eye. */
// CEffectDocumentCodec::Build_GenericAuthoredElementReimportStage(Loading_EffectDocumentCodec_AuthoringOverrides.cpp)가 Request로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct EFFECT_GENERIC_AUTHORED_ELEMENT_REIMPORT_REQUEST final
{
	string strElementId;
};

enum class EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_KIND : uint8_t
{
	RESOURCE,
	SCALAR,
	COLOR,
	END
};

enum class EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_REASON : uint8_t
{
	RESOURCE_SLOT_VANISHED,
	SCALAR_PARAMETER_VANISHED,
	COLOR_PARAMETER_VANISHED,
	END
};

// EFFECT_GENERIC_AUTHORED_REIMPORT_REPORT가 DroppedOverrides의 원소로 보관한다. 한 원소에는 eKind, eReason 값이 함께 들어간다.
struct EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_DESC final
{
	EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_KIND eKind = EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_KIND::END;
	EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_REASON eReason = EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_REASON::END;
	string strTargetId;
};

// Build_GenericAuthoredElementReimportStage가 재반입 시 유지하지 못한 저작 오버라이드를 선택적 출력으로 돌려준다.
struct EFFECT_GENERIC_AUTHORED_REIMPORT_REPORT final
{
	vector<EFFECT_GENERIC_AUTHORED_REIMPORT_DROP_DESC> DroppedOverrides;
};

class CEffectDocumentCodec final
{
public:
	/* Selects staging for a validated document. Ordinary elements and Beam2
	   use direct playback; Ribbon and baked histories require a projection. */
	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 CEffectCatalog::Stage_ProductLoadTarget
	static bool_t Requires_DocumentOwnedRuntimeProjection(const EFFECT_DOCUMENT_DESC& Document);

	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	static bool_t Validate(const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 대표 호출 위치 · Loading_EffectDocumentCodec.cpp의 EffectDocumentCodecDetail::Save_EffectDocumentAtomic
	static bool_t Validate_SourceContract(const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
	static bool_t Validate_Drawable(const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 대표 호출 위치 · Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Create_DocumentProjection
	static bool_t Validate_ReconstructedRuntimeDrawable(const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 대표 호출 위치 · Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument
	static bool_t Validate_Artist31470ReconstructedRuntimeDrawable(
		const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	/* Duplicates one authored selection as a single validated stage. Copies
	   keep timing and payload; inheritance within the selection follows the
	   new masters. Both outputs remain unchanged on failure. */
	// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_DuplicateSelectedElement
	static bool_t Build_DuplicatedAuthoredElements(
		const EFFECT_DOCUMENT_DESC& SourceDocument,
		const vector<string>& SourceElementIds,
		EFFECT_DOCUMENT_DESC& InOutDocument,
		unordered_map<string, string>& OutDuplicatedElementIds,
		string& strOutError);
	// Source Element 생성은 모델/본 재생 문맥과 native module/material을 함께 보존한다.
	// 실패하면 출력은 유지하며 ordinary codec 검증을 통과한 한 Element만 반환한다.
	// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_StageElementAsAuthoringPreset
	static bool_t Build_SourceRuntimeAuthoredElementStartingCopy(
		const EFFECT_DOCUMENT_DESC& SourceDocument,
		string_view strElementId,
		string_view strTargetEffectAssetId,
		EFFECT_DOCUMENT_DESC& InOutDocument,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft (strElementId에 Emitter.strSourceElementId 전달)
	static bool_t Build_GenericAuthoredElementStartingCopy(
		const EFFECT_DOCUMENT_DESC& SourceDocument,
		string_view strElementId,
		string_view strTargetEffectAssetId,
		EFFECT_DOCUMENT_DESC& InOutDocument,
		string& strOutError);
	/* Builds the self-contained Saved Element reuse form.  Source compiler and
	   occurrence ownership stay outside the target document, while authored
	   Detail, attachment, resources/material execution, and the admitted
	   portable emitter carrier survive an ordinary v13 round trip exactly. */
	// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_AppendSavedElementToActiveDocument (strTargetEffectAssetId에 m_ActiveDocument->strEffectAssetId 전달)
	static bool_t Build_PortableAuthoredElementStartingCopy(
		const EFFECT_DOCUMENT_DESC& SourceDocument,
		string_view strElementId,
		string_view strTargetEffectAssetId,
		EFFECT_DOCUMENT_DESC& InOutDocument,
		string& strOutError);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft (Request에 Pending.BakeRequest 전달)
	static bool_t Bake_GenericAuthoredElementStartingState(
		const EFFECT_ELEMENT_DESC& LoweredElement,
		const EFFECT_GENERIC_AUTHORED_STARTING_BAKE_REQUEST& Request,
		EFFECT_ELEMENT_DESC& OutBakedElement,
		string& strOutError);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft
	static bool_t Merge_GenericAuthoredElements(
		const EFFECT_DOCUMENT_DESC& TargetDocument,
		const vector<EFFECT_ELEMENT_DESC>& Elements,
		EFFECT_DOCUMENT_DESC& InOutDocument,
		string& strOutError);
	/* Materializes the executable particle-module subset of a native source
	   Element into the ordinary v13 sourceRecipe carrier. Native-v14 evidence,
	   admission, receipt, and geometry-authority fields never cross this seam;
	   authored Transform/Visible/resources/material execution remain owned by
	   the target Element. */
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Refresh_DetailDraftAdmission
	static bool_t Apply_PortableAuthoredParticleRuntimeCarrier(
		const EFFECT_ELEMENT_DESC& SourceElement, EFFECT_ELEMENT_DESC& InOutElement, string& strOutError);
	static bool_t Apply_PortableAuthoredDecalRuntimeCarrier(
		const EFFECT_ELEMENT_DESC& SourceElement, EFFECT_ELEMENT_DESC& InOutElement, string& strOutError);
	/* Transactional one-way Track A/source occurrence import.  Native
	   provenance never crosses the authored boundary, portable Particle
	   execution is attached only after ordinary lowering/merge, and no input
	   or prior output is changed on failure. */
	static bool_t Build_GenericAuthoredElementImportStage(
		const EFFECT_DOCUMENT_DESC& SourceDocument,
		const EFFECT_DOCUMENT_DESC& TargetDocument,
		const EFFECT_GENERIC_AUTHORED_ELEMENT_IMPORT_REQUEST& Request,
		EFFECT_DOCUMENT_DESC& InOutDocument,
		string& strOutError);
	/* Field-aware Track A refresh. CompilerDocument owns SourceRecipe, source
	   Material/profile, default resources, execution and admission. The existing
	   Element keeps stable identity and artist fields; valid resource/scalar/color
	   overrides are rebased on the new compiler values and applied last. */
	/* Record an artist rebind of a compiler-owned resource slot together with
	   the compiler value it replaced.  Without this the next re-materialize
	   silently reverts the artist's choice, because the compiler rewrites
	   every resource binding.  Re-binding back to the compiler value retires
	   the override instead of leaving a no-op entry behind. */
	static void Record_AuthoringResourceOverride(
		EFFECT_ELEMENT_DESC& Element,
		const string& strSlotId,
		const string& strAssetId,
		const string& strCompilerAssetId);
	// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
	static bool_t Set_AuthoringResourceOverride(
		EFFECT_ELEMENT_DESC& Element, string_view strSlotId, string_view strAssetId, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_ClearSelectedSlot
	static bool_t Reset_AuthoringResourceOverride(
		EFFECT_ELEMENT_DESC& Element, string_view strSlotId, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_AuthoringMaterialParameters
	static bool_t Set_AuthoringScalarOverride(
		EFFECT_ELEMENT_DESC& Element, string_view strName, f32_t fValue, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Reset_AllAuthoringOverrides
	static bool_t Reset_AuthoringScalarOverride(EFFECT_ELEMENT_DESC& Element, string_view strName, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_AuthoringMaterialParameters
	static bool_t Set_AuthoringColorOverride(
		EFFECT_ELEMENT_DESC& Element, string_view strName, const float4_t& vValue, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Reset_AllAuthoringOverrides
	static bool_t Reset_AuthoringColorOverride(EFFECT_ELEMENT_DESC& Element, string_view strName, string& strOutError);

	static bool_t Build_GenericAuthoredElementReimportStage(
		const EFFECT_DOCUMENT_DESC& CompilerDocument,
		const EFFECT_DOCUMENT_DESC& ExistingDocument,
		const EFFECT_GENERIC_AUTHORED_ELEMENT_REIMPORT_REQUEST& Request,
		EFFECT_DOCUMENT_DESC& InOutDocument,
		string& strOutError,
		EFFECT_GENERIC_AUTHORED_REIMPORT_REPORT* pOutReport = nullptr);
	/* Data-only migration used by both the Effect Tool and the offline
	   materializer.  Existing authored transforms, generic resource bindings,
	   and same-lane DDS overrides remain authoritative; Track A supplies the
	   particle carrier and executable material recipe. */
	static bool_t Build_Artist31470UnifiedTrackAUpgrade(
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		const EFFECT_DOCUMENT_DESC& SourceDocument,
		const unordered_map<string, EFFECT_MATERIAL_EXECUTION_DESC>& MaterialSnapshots,
		const EFFECT_DOCUMENT_DESC& ExistingDocument,
		EFFECT_DOCUMENT_DESC& OutDocument,
		EFFECT_ARTIST31470_UNIFIED_UPGRADE_STATS& OutStats,
		string& strOutError);
	// InspectArtist31470TrackAUpgrade에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Validate_Artist31470UnifiedTrackAUpgrade(
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		const EFFECT_DOCUMENT_DESC& SourceDocument,
		const EFFECT_DOCUMENT_DESC& Document,
		EFFECT_ARTIST31470_UNIFIED_UPGRADE_STATS& OutStats,
		string& strOutError);
	/* Metadata-only readiness gate for the saved/editing authored parent.  It
	   proves the stable Core33 joins and persisted Track A execution values
	   without rebuilding the source projection or touching GPU resources. */
	// 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Validate_UnifiedEffectPreviewReadiness
	// InspectArtist31470TrackAUpgrade에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Validate_Artist31470UnifiedAuthoredReadiness(
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		const EFFECT_DOCUMENT_DESC& Document,
		EFFECT_ARTIST31470_UNIFIED_UPGRADE_STATS& OutStats,
		string& strOutError);

	// 대표 호출 위치 · Loading_EffectDocumentCodec.cpp의 CEffectDocumentCodec::Load
	// CEffectDocumentParser::Parse_Document에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Parse(string_view Json, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError);

	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 EffectCatalogSource::Parse_Component (OutDocument에 Staged.Document 전달)
	// CEffectDocumentParser::Parse_Value에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Parse_Value(const DATA_JSON_VALUE& Value, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError);

	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	// CEffectDocumentParser::Write_Document에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static string Serialize(const EFFECT_DOCUMENT_DESC& Document);

	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_UnifiedEffectCache (OutDocument에 Staged.Document 전달)
	static bool_t Load(const std::filesystem::path& Path, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError);

	// 제품은 논리 경로에 대응하는 게시본만 읽는다. 등록한 원문 지문과 다르면 이전 출력값을 유지한다.
	static bool_t Load_Product(
		const std::filesystem::path& Path,
		EFFECT_DOCUMENT_DESC& OutDocument,
		string& strOutError,
		const array<unsigned char, 32>* pExpectedSourceHash = nullptr);

	// Save_EffectDocumentAtomic에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Save_Atomic(
		const std::filesystem::path& Path, const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	// Save_EffectDocumentAtomic에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Save_AtomicIfUnchanged(
		const std::filesystem::path& Path,
		const EFFECT_DOCUMENT_DESC& Document,
		string_view strExpectedCanonicalDocument,
		string& strOutError);

	// Returns the exact canonical bytes written, only after a successful commit.
	// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	// Save_EffectDocumentAtomic에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Save_AtomicIfUnchanged(
		const std::filesystem::path& Path,
		const EFFECT_DOCUMENT_DESC& Document,
		string_view strExpectedCanonicalDocument,
		string& strOutError,
		string* pOutSavedCanonical);

	static void Collect_ResourceAssetIds(const EFFECT_DOCUMENT_DESC& Document, vector<string>& OutAssetIds);

	static const char_t* To_Token(EFFECT_ELEMENT_KIND eKind);
	static const char_t* To_Token(EFFECT_RESOURCE_SLOT eSlot);
	// 호출 위치 · Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Write_Material (eProfile에 Material.eRenderProfile 전달)
	static const char_t* To_Token(EFFECT_RENDER_PROFILE eProfile);
	static const char_t* To_Token(EFFECT_MATERIAL_EXECUTION_BACKEND eBackend);
	// 호출 위치 · Loading_EffectDocumentCodec.cpp의 CEffectDocumentCodec::Is_SafeElementResourceAssetId (eSlot에 EFFECT_RESOURCE_SLOT::MESH_MODEL 전달)
	static bool_t Is_ResourceSlotAllowed(EFFECT_ELEMENT_KIND eKind, EFFECT_RESOURCE_SLOT eSlot);
	// 대표 호출 위치 · Loading_EffectDocumentCodec.cpp의 CEffectDocumentCodec::Is_SafeElementResourceAssetId
	static bool_t Is_SafeResourceAssetId(const string& strAssetId, EFFECT_RESOURCE_FILE_KIND* pOutKind = nullptr);
	// 호출 위치 · Loading_EffectDocumentCodec_Artist31470.cpp의 EffectDocumentCodecDetail::ApplyArtist31470TrackAElementData (eElementKind에 InOutElement.eKind 전달)
	static bool_t Is_SafeElementResourceAssetId(
		EFFECT_ELEMENT_KIND eElementKind,
		string_view strSlotId,
		const string& strAssetId,
		EFFECT_RESOURCE_FILE_KIND* pOutKind = nullptr);
	// 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate (strAssetId에 Cue.strModelAssetId 전달)
	// Is_SafeModelCueAssetIdInternal에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Is_SafeModelCueAssetId(const string& strAssetId);
	/* Authoring and Product load the same document format and byte ceiling. */
	static constexpr size_t MAXIMUM_DOCUMENT_BYTES = 64u * 1024u * 1024u;
};

NS_END
