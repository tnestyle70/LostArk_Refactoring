#pragma once

#include "Client_Defines.h"
#include "DataJson.h"
#include "EffectDataFormat.h"
#include "Effect_RuntimeAuthority.h"

NS_BEGIN(Client)

inline constexpr uint32_t EFFECT_OCCURRENCE_TUNING_FORMAT_VERSION = 1u;
inline constexpr uint32_t EFFECT_SOURCE_AUTHORING_OVERLAY_FORMAT_VERSION = 2u;

// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence에서 지역 선언에 쓰고, EffectToolDetail::Upsert_OccurrenceTuningEntry에서 매개변수로 받는다.
struct EFFECT_OCCURRENCE_LOCAL_TRANSFORM final
{
	float3_t vPosition = {0.f, 0.f, 0.f};
	float3_t vRotationDegrees = {0.f, 0.f, 0.f};
	float3_t vScale = {1.f, 1.f, 1.f};
};

// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence에서 지역 선언에 쓰고, EffectToolDetail::Upsert_OccurrenceTuningEntry에서 매개변수로 받는다.
struct EFFECT_OCCURRENCE_TUNING_ENTRY final
{
	string strOccurrenceId;
	string strSourceOccurrenceRowSha256;
	string strProvenance = "PROJECT_TUNED";
	EFFECT_OCCURRENCE_LOCAL_TRANSFORM EffectiveLocalTransform;
};

// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence에서 지역 선언에 쓰고, EffectToolDetail::Upsert_OccurrenceTuningEntry에서 매개변수로 받는다.
struct EFFECT_OCCURRENCE_TUNING_DOCUMENT final
{
	uint32_t iFormatVersion = EFFECT_OCCURRENCE_TUNING_FORMAT_VERSION;
	string strEffectAssetId;
	vector<EFFECT_OCCURRENCE_TUNING_ENTRY> Entries;
};

/* A source-backed authoring overlay identifies one immutable reconstructed
   source occurrence by all three stable joins.  Existing source rows may only
   replace effective local P/R/S and visibility.  Separately authored local
   Decals live in the nested ordinary supplemental document; Renderer,
   SourceRecipe, attachment, module/distribution and prepared-resource
   authority of the immutable source rows remain owned by the admitted Program. */
// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectRuntimeOccurrence에서 지역 선언에 쓰고, EffectToolDetail::Upsert_SourceAuthoringOverlayEntry에서 매개변수로 받는다.
struct EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY final
{
	string strOccurrenceId;
	string strSourceOccurrenceRowSha256;
	string strSourceElementId;
	string strProvenance = "PROJECT_TUNED";
	bool_t bVisible = true;
	EFFECT_OCCURRENCE_LOCAL_TRANSFORM EffectiveLocalTransform;
};

// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Render_RuntimeOccurrenceDetail에서 지역 선언에 쓰고, CEffect_Tool::Stage_SourceAuthoringOverlayPreview에서 매개변수로 받는다.
struct EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT final
{
	uint32_t iFormatVersion = EFFECT_SOURCE_AUTHORING_OVERLAY_FORMAT_VERSION;
	string strEffectAssetId;
	string strSourceProgramSha256;
	vector<EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY> Entries;
	EFFECT_DOCUMENT_DESC SupplementalDocument;
};

struct EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION;

class CEffectOccurrenceTuningCodec final
{
public:
	static bool_t Parse(string_view Utf8Json, EFFECT_OCCURRENCE_TUNING_DOCUMENT& OutDocument, string& strOutError);
	static bool_t Parse_RuntimePayload(
		const DATA_JSON_VALUE& Value,
		string_view strExpectedCanonicalSha256,
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		shared_ptr<const EFFECT_OCCURRENCE_TUNING_DOCUMENT>& OutDocument,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
	static bool_t Load(
		const std::filesystem::path& Path, EFFECT_OCCURRENCE_TUNING_DOCUMENT& OutDocument, string& strOutError);
	static bool_t Validate(const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document, string& strOutError);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ReloadRuntimeOccurrenceTuning
	static bool_t Validate_AgainstProgram(
		const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
	static bool_t Validate_AgainstProjection(
		const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
		const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION& Projection,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
	static string Serialize(const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SaveRuntimeOccurrenceTuning
	static bool_t Save_AtomicIfUnchanged(
		const std::filesystem::path& Path,
		const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		string_view strExpectedCanonicalDocument,
		string& strOutError);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SaveRuntimeOccurrenceTuning
	static bool_t Save_AtomicIfUnchanged(
		const std::filesystem::path& Path,
		const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
		const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION& Projection,
		string_view strExpectedCanonicalDocument,
		string& strOutError);
	/* Rebuilds position/rotation/scale from the immutable Program first, then
	   applies the PROJECT_TUNED absolute values. This makes an empty Document a
	   real reset-to-source operation even when the input projection was already
	   tuned by a published catalog snapshot. */
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Ensure_ArtistFSourceSnapshotForAuthoring
	static bool_t Apply_ToProjectedDocument(
		EFFECT_DOCUMENT_DESC& InOutDocument,
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Tuning,
		string& strOutError);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Stage_RuntimeOccurrenceTuningPreview
	static bool_t Apply_ToProjectedDocument(
		EFFECT_DOCUMENT_DESC& InOutDocument,
		const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION& SourceProjection,
		const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Tuning,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence (반환값을 pTuned에 저장)
	static const EFFECT_OCCURRENCE_TUNING_ENTRY* Find_Entry(
		const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document, string_view strOccurrenceId);
};

class CEffectSourceAuthoringOverlayCodec final
{
public:
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ReloadRuntimeOccurrenceTuning
	static EFFECT_DOCUMENT_DESC Create_EmptySupplementalDocument(string_view strEffectAssetId);
	static bool_t Parse(
		string_view Utf8Json, EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& OutDocument, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ReloadRuntimeOccurrenceTuning
	static bool_t Load(
		const std::filesystem::path& Path, EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& OutDocument, string& strOutError);
	static bool_t Validate(const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ReloadRuntimeOccurrenceTuning
	static bool_t Validate_AgainstProgram(
		const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document,
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		string& strOutError);
	static bool_t Validate_SupplementalDocument(
		const EFFECT_DOCUMENT_DESC& Document, string_view strExpectedEffectAssetId, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectRuntimeOccurrence
	static string Serialize(const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SaveRuntimeOccurrenceTuning
	static bool_t Save_AtomicIfUnchanged(
		const std::filesystem::path& Path,
		const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document,
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		string_view strExpectedCanonicalDocument,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	static bool_t Apply_ToProjectedDocument(
		EFFECT_DOCUMENT_DESC& InOutDocument,
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Overlay,
		string& strOutError);
	/* Legacy occurrence tuning is accepted only as a one-time migration input.
	   The resulting source overlay becomes the sole editable authority. */
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Ensure_ArtistFSourceAuthoringOverlaySession
	static bool_t Migrate_FromOccurrenceTuning(
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM& Program,
		const EFFECT_OCCURRENCE_TUNING_DOCUMENT& LegacyTuning,
		EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& OutOverlay,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectRuntimeOccurrence (strOccurrenceId에 Emitter.Row.strId 전달)
	static const EFFECT_SOURCE_AUTHORING_OVERLAY_ENTRY* Find_Entry(
		const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document, string_view strOccurrenceId);
	static const EFFECT_ELEMENT_DESC* Find_SupplementalDecal(
		const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document, string_view strElementId);
};

NS_END
