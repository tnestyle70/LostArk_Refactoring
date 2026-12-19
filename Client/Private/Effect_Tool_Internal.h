#pragma once

#include "Shared_Macros.h"
#include "Effect_Tool.h"
#include "Effect_Playback.h"
#include "ProjectDataRoot.h"

NS_BEGIN(Client)

using LostArk::Shared::CHARACTER_CLASS_ID;

struct CHARACTER_SPEC;
struct EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW;
enum class EFFECT_RUNTIME_RENDERER_KIND : uint8_t;

// 호출 중 편집기의 현재 대상만 참조한다. 재생기는 이 참조를 저장하지 않는다.
struct CEffect_Tool::SOURCE_HISTORY final : public IEffectTransformSource
{
	explicit SOURCE_HISTORY(const CEffect_Tool& Owner) : Tool{Owner}
	{
	}

	bool_t Sample_Transform(f32_t fSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& Sample, string& strError) const override
	{
		return Tool.Build_ReconstructedSourceRuntimeTransformSample(fSeconds, Sample, strError);
	}

private:
	const CEffect_Tool& Tool;
};

// 호출 중 편집기의 현재 대상만 참조한다. 재생기는 이 참조를 저장하지 않는다.
struct CEffect_Tool::VALTAN_HISTORY final : public IEffectTransformSource
{
	explicit VALTAN_HISTORY(const CEffect_Tool& Owner) : Tool{Owner}
	{
	}

	bool_t Sample_Transform(f32_t fSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& Sample, string& strError) const override
	{
		return Tool.Build_ValtanBossPatternTransformSample(fSeconds, Sample, strError);
	}

private:
	const CEffect_Tool& Tool;
};

NS_END

// 이펙트 편집기 분할 구현에서만 공유하는 선언이다.

NS_BEGIN(EffectToolDetail)

// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_KindDetail (반환값을 bSourceFixedAxis에 저장)
bool Has_SourceLockedAxisSprite(const Client::EFFECT_ELEMENT_DESC& element);
// Effect_Tool_Editing.cpp의 EffectToolDetail::Build_AttachmentElementGroups에서 anchorEditable·anchorPosition 필드에 값을 기록한다.
// Effect_Tool_Detail.cpp의 CEffect_Tool::Render_CurrentEffectAttachmentGroups에서 anchorRotationDegrees·center 값을 읽는다.
struct ATTACHMENT_ELEMENT_GROUP
{
	string key, label, editReason;
	vector<string> elementIds;
	float3_t center{}, rotationDegrees{};
	string rotationEditReason;
	bool rotationEditable = false;
	bool editable = false;
	bool rootLocal = false;
	bool anchorEditable = false;
	bool manual = false;
	float startSeconds = 0.f;
	float3_t anchorPosition{}, anchorRotationDegrees{};
};
// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_TransformDetail (elementId에 Element.strElementId 전달)
vector<ATTACHMENT_ELEMENT_GROUP> Build_AttachmentElementGroups(
	const Client::EFFECT_DOCUMENT_DESC& document, const string& elementId = {});
// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Try_CreateMarkedElementGroup
// staged의 값을 출력 참조 document로 옮긴다.
bool Create_IndependentElementGroup(
	Client::EFFECT_DOCUMENT_DESC& document, const vector<string>& elementIds, string& groupId, string& error);
// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Try_SetAttachmentGroupStart
// staged의 값을 출력 참조 document로 옮긴다.
bool Set_AttachmentGroupStart(
	Client::EFFECT_DOCUMENT_DESC& document, const string& groupKey, float startSeconds, string& error);
// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Try_SetAttachmentGroupAnchor
bool Set_AttachmentGroupAnchor(
	Client::EFFECT_DOCUMENT_DESC& document,
	const string& groupKey,
	const float3_t& position,
	const float3_t& rotationDegrees,
	string& error);
// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Try_TranslateAttachmentGroup
bool Translate_AttachmentElementGroup(
	Client::EFFECT_DOCUMENT_DESC& document, const string& groupKey, const float3_t& delta, string& error);
// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_TransformDetail (groupKey에 current->key 전달)
bool Rotate_AttachmentElementGroup(
	Client::EFFECT_DOCUMENT_DESC& document,
	const string& groupKey,
	const float3_t& rotationDegrees,
	string& error,
	const float3_t* pivot = nullptr,
	const string& elementId = {});

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_ProjectileDestinationControls
bool Resolve_ElectricPreviewDestinations(
	const Client::EFFECT_DOCUMENT_DESC& document, array<float3_t, 3>& destinationsCm, string& error);
// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_ProjectileDestinationControls
// staged의 값을 출력 참조 document로 옮긴다.
bool Change_ElectricPreviewDestination(
	Client::EFFECT_DOCUMENT_DESC& document, size_t branch, const float3_t& destinationCm, string& error);
// Common pre-roll removal is supported only for independent map-source clocks.
// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree (반환값을 canTrimMapDelay에 저장)
bool Resolve_CinematicLeadingDelay(const Client::EFFECT_DOCUMENT_DESC& document, float& seconds, string& error);
// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_RemoveCinematicLeadingDelay
bool Remove_CinematicLeadingDelay(Client::EFFECT_DOCUMENT_DESC& document, float& removedSeconds, string& error);

constexpr const wchar_t* PREVIEW_LAYER = L"Layer_EffectPreview";
constexpr uint32_t ARTIST_F_CORE_SKILL_ID = 31470u;
constexpr const char_t* ARTIST_F_VISUAL_PROGRAM_ASSET_ID = "effect.artist.skill.31470";
constexpr const char_t* ARTIST_F_UNIFIED_EFFECT_ASSET_ID = "effect.artist.skill.31470.unified";
constexpr const char_t* ARTIST_F_SOURCE_AUTHORING_OVERLAY_PATH =
	"Effects/AuthoredCorrections/Artist/"
	"effect.artist.skill.31470.source-authoring-overlay.json";
constexpr uint32_t DIMENSION_MASTER_T_SKILL_ID = 2050500u;
constexpr const char_t* DIMENSION_MASTER_T_UNIFIED_EFFECT_ASSET_ID = "effect.dimensionmaster.skill.2050500.unified";
constexpr const char_t* VALTAN_EXACT_HISTORY_BINDING_ID = "valtan.whirlwind.420633.active";
constexpr const char_t* VALTAN_EXACT_HISTORY_EFFECT_ASSET_ID = "effect.valtan.pattern.420633.active";
constexpr const char_t* VALTAN_EXACT_HISTORY_V1_EFFECT_ASSET_ID = "effect.valtan.pattern.420633.active.v1.unified";
constexpr const char_t* VALTAN_STANDALONE_STATIC_CLIP = "mesh_idle_battle_1";
constexpr double VALTAN_PATTERN_TREE_RELOAD_RETRY_SECONDS = 0.25;
constexpr const char_t* VALTAN_ARENA_BOSS_PLACEMENT_ID = "boss.valtan.center";
constexpr const char_t* VALTAN_AREA_ID = "LV_LUT_HEARTRB_ED";
constexpr const char_t* VALTAN_AREA_MAP_EFFECT_SOURCE = "Maps/Authoring/LV_LUT_HEARTRB_ED/"
														"LV_LUT_HEARTRB_ED.mapeffects.json";
// 호출 위치 · Effect_Tool_Valtan.cpp의 EffectToolDetail::Matches_ValtanExactHistoryBinding
bool Is_ValtanExactHistoryPreviewEffectAssetId(const string_view strEffectAssetId);

// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Synchronize_LoadedSkillPreview (strBindingEffectAssetId에 BossBinding->strEffectAssetId 전달)
bool Matches_ValtanExactHistoryBinding(
	const string_view strBindingId,
	const string_view strBindingEffectAssetId,
	const string_view strPreviewEffectAssetId);

// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Can_PlayValtanServerPattern
const char_t* Resolve_ValtanServerPatternBossPlacement(const uint32_t iLevel);

// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Open_ValtanProductEffect
void Select_SharedCompletePlayPattern(const string& strPatternId);

// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocumentAs (반환값을 removed에 저장)
bool Remove_EffectDocumentIfCanonical(
	const std::filesystem::path& Path, const string_view strExpectedCanonical, string& strOutStatus);

constexpr uint64_t MAX_EFFECT_TOOL_TRANSACTION_BYTES = 16u * 1024u * 1024u;

class CAuthoritativeProductSourceReadLocks final
{
public:
	// 호출 위치 · Effect_Tool_Valtan.cpp의 EffectToolDetail::Try_LockAndInspectAuthoritativeProductOwnership
	// hSource 항목을 m_SourceHandles 끝에 추가해 수집한 순서를 보존한다.
	bool_t Try_Acquire(string& strOutStatus)
	{
		// EffectToolDetail::CAuthoritativeProductSourceReadLocks::Try_Acquire의 Sources에서 RelativePath, strLabel를 함께 보관한다.
		struct SOURCE_LOCK_DESC final
		{
			std::filesystem::path RelativePath;
			string_view strLabel;
		};
		const array<SOURCE_LOCK_DESC, 11u> Sources{
			SOURCE_LOCK_DESC{L"Effects/EffectCatalog.json", "EffectCatalog"},
			SOURCE_LOCK_DESC{L"Valtan/Valtan.gameplay.json", "Valtan gameplay"},
			SOURCE_LOCK_DESC{L"Valtan/Valtan.presentation.json", "Valtan presentation"},
			SOURCE_LOCK_DESC{L"Encounters/Valtan/ValtanEncounter.json", "Valtan Encounter"},
			SOURCE_LOCK_DESC{L"Encounters/Valtan/ValtanPatternRotations.json", "Valtan rotations"},
			SOURCE_LOCK_DESC{L"Animation/Authored/Valtan/Valtan.patternbindings.json", "Valtan animation bindings"},
			SOURCE_LOCK_DESC{L"Animation/Authored/Valtan/Valtan.patterneffectcues.json", "Valtan Product Effect cues"},
			SOURCE_LOCK_DESC{
				L"Animation/Authored/Valtan/Valtan.patterneffectv1aliases.json",
				"Valtan Product Effect aliases"},
			SOURCE_LOCK_DESC{L"Animation/Authored/Valtan/Valtan.patterneffects.json", "Valtan stage Effect bindings"},
			SOURCE_LOCK_DESC{L"Actors/BossCatalog.json", "BossCatalog"},
			SOURCE_LOCK_DESC{L"Encounters/Valtan/ValtanCombatObjects.json", "Valtan combat objects"}};
		m_SourceHandles.reserve(Sources.size());
		// 판단 1. m_SourceHandles에 넣을 값은 Sources의 각 항목에서 가져온다.
		for (const SOURCE_LOCK_DESC& Source : Sources)
		{
			HANDLE hSource = INVALID_HANDLE_VALUE;
			if (!Try_AcquireOne(
					Client::CProjectDataRoot::Resolve(Source.RelativePath),
					Source.strLabel,
					hSource,
					strOutStatus))
			{
				return false;
			}
			m_SourceHandles.push_back(hSource);
		}
		strOutStatus = "Locked the complete authoritative Product read set against concurrent write/delete.";
		return true;
	}

private:
	// 호출 위치 · EffectToolDetail::CAuthoritativeProductSourceReadLocks::Try_Acquire
	// Path가 비어 있는 경우 false를 반환한다. INVALID_HANDLE_VALUE 값을 인자 hOutFile에 기록한다. CreateFileW에 Path.c_str(), GENERIC_READ, FILE_SHARE_READ를 인자로 전달한다.
	static bool_t Try_AcquireOne(
		const std::filesystem::path& Path, const string_view strLabel, HANDLE& hOutFile, string& strOutStatus)
	{
		hOutFile = INVALID_HANDLE_VALUE;
		// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (Path.empty())
		{
			strOutStatus = string(strLabel) + " source path escaped project Data.";
			return false;
		}
		hOutFile = CreateFileW(
			Path.c_str(),
			GENERIC_READ,
			FILE_SHARE_READ,
			nullptr,
			OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
			nullptr);
		if (INVALID_HANDLE_VALUE == hOutFile)
		{
			strOutStatus = string(strLabel) + " is being changed or could not be locked; no Draft file was changed.";
			return false;
		}
		return true;
	}

private:
	vector<HANDLE> m_SourceHandles;

public:
	// 객체의 수명이 끝날 때 hSource에 CloseHandle 적용으로 획득한 자원을 정리한다.
	~CAuthoritativeProductSourceReadLocks()
	{
		for (const HANDLE hSource : m_SourceHandles)
		{
			if (INVALID_HANDLE_VALUE != hSource)
			{
				CloseHandle(hSource);
			}
		}
	}
};

// 호출 위치 · Effect_Tool_Valtan.cpp의 EffectToolDetail::Try_LockAndInspectAuthoritativeProductOwnership (반환값을 iReferenceCount에 저장)
size_t Count_ValtanProductReferences(const Client::VALTAN_PATTERN_TREE_VIEW& Tree, const string& strEffectAssetId);

// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_CreateValtanPatternEffect
bool_t Try_LockAndInspectAuthoritativeProductOwnership(
	const string& strEffectAssetId,
	CAuthoritativeProductSourceReadLocks& SourceLocks,
	bool_t& bOutProductOwned,
	string& strOutStatus);

// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 EffectToolDetail::Build_EffectCatalogWithDirectAuthoredRow
bool_t Read_TransactionRawBytes(const std::filesystem::path& Path, string& OutBytes, string& strOutStatus);

// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 EffectToolDetail::Create_TransactionRawBytesDurableIfAbsent (반환값을 Temporary에 저장)
std::filesystem::path Make_TransactionTemporaryPath(const std::filesystem::path& Destination, const wchar_t* pRole);

// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_RegisterSavedEffectForPattern
bool_t Write_TransactionRawBytesAtomicIfUnchanged(
	const std::filesystem::path& Path,
	const string_view Replacement,
	const string_view ExpectedCurrent,
	string& strOutStatus);

// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_RegisterStaticAreaWorldEffectDraft
bool_t Create_TransactionRawBytesDurableIfAbsent(
	const std::filesystem::path& Path, const string_view Contents, string& strOutStatus);

// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_RegisterStaticAreaWorldEffectDraft (반환값을 Restored에 저장)
bool_t Remove_TransactionFileIfExactRaw(
	const std::filesystem::path& Path, const string_view ExpectedRaw, string& strOutStatus);

// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_RegisterStaticAreaWorldEffectDraft (strEffectAssetId에 Presentation.effectAssetId 전달)
bool_t Build_EffectCatalogWithDirectAuthoredRow(
	const string& strEffectAssetId,
	string& OutPreviousRaw,
	string& OutCandidateRaw,
	std::filesystem::path& OutCatalogPath,
	string& strOutStatus);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_SelectionPath (eStance에 pSkill->eRequiredStance 전달)
const char_t* Tool_PlayerStanceLabel(const LostArk::Shared::PLAYER_STANCE_ID eStance);

// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_Character
string Tool_SkillIdentitySuffix(const Client::PLAYER_SKILL_DEFINITION& Skill);

// Effect_Tool_TransformHistory.cpp의 EffectToolDetail::Resolve_ToolSourceAnchorWorlds에서 bNormalizeSourceImportScale·eOrientation 값을 읽는다.
struct TOOL_SOURCE_ANCHOR_REQUEST final
{
	string strRuntimeAnchorSlotId;
	string strRuntimeBoneName;
	Client::EFFECT_TRANSFORM_DESC SocketLocalTransform{};
	Client::EFFECT_ATTACHMENT_ORIENTATION eOrientation = Client::EFFECT_ATTACHMENT_ORIENTATION::BONE;
	bool_t bNormalizeSourceImportScale = false;
};

// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PreviewElementsTimeline (반환값을 requests에 저장)
vector<TOOL_SOURCE_ANCHOR_REQUEST> Collect_ToolSourceAnchorRequests(const Client::EFFECT_DOCUMENT_DESC& Document);

// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview (반환값을 bOwnerYawAttachment에 저장)
bool_t Has_RequiredSourceFollowAttachments(const Client::EFFECT_DOCUMENT_DESC& Document);

// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 EffectToolDetail::Resolve_ToolSourceAnchorWorlds
bool Try_ResolveToolAttachmentOwnerWorld(float4x4_t& OutWorld);

// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 EffectToolDetail::Resolve_ToolSourceAnchorWorlds
bool Build_ToolValtanSourceAnchorWorld(
	const float4x4_t& RawBone,
	const float4x4_t& SampledOwnerRoot,
	const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
	const float3_t& WorldScale,
	const float4x4_t& ActualOwnerWorld,
	const Client::EFFECT_ATTACHMENT_ORIENTATION eOrientation,
	float4x4_t& OutWorld);

// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 EffectToolDetail::Resolve_ToolSourceAnchorWorlds (Local에 Request.SocketLocalTransform 전달)
bool Try_ResolveToolCameraAnchorWorld(const Client::EFFECT_TRANSFORM_DESC& Local, float4x4_t& OutWorld);

// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview
// pValtanCue의 eScalePolicy·vWorldScale 값을 입력으로 사용한다.
bool Resolve_ToolSourceAnchorWorlds(
	const Client::EFFECT_DOCUMENT_DESC& Document,
	const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW* pValtanCue,
	unordered_map<string, float4x4_t>& OutWorlds,
	string& strOutError);

// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Refresh_DetailDraftAdmission
bool Is_CompilerOwnedPortableRecipe(
	const Client::EFFECT_DOCUMENT_DESC& Document, const Client::EFFECT_ELEMENT_DESC& Element);

// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Find_MaterialExecutionLane
// Client::Try_ParseEffectMaterialExecutionLaneStableSlotId에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool Try_ParseMaterialExecutionLaneSlotId(const string_view strSlotId, string_view& strOutLaneId);

// Client::Build_EffectMaterialExecutionLaneStableSlotId에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
string MaterialExecutionLaneSlotId(const string& strLaneId);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource (반환값을 MaterialLane에 저장)
Client::EFFECT_MATERIAL_TEXTURE_LANE_DESC* Find_MaterialExecutionLane(
	Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource (반환값을 Texture에 저장)
Client::EFFECT_NAMED_TEXTURE_DESC* Find_SourceMaterialTexture(
	Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId);

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
const Client::EFFECT_NAMED_TEXTURE_DESC* Find_SourceMaterialTexture(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
// Staged의 값을 출력 참조 Element로 옮긴다.
bool Reset_AllAuthoringOverrides(Client::EFFECT_ELEMENT_DESC& Element, string& strOutError);

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
const Client::EFFECT_MATERIAL_TEXTURE_LANE_DESC* Find_MaterialExecutionLane(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId);

const char* MaterialExecutionBackendLabel(const Client::EFFECT_MATERIAL_EXECUTION_BACKEND eBackend);

const char* MaterialTextureColorSpaceLabel(const Client::EFFECT_TEXTURE_COLOR_SPACE eColorSpace);

const char* MaterialTextureFilterLabel(const Client::EFFECT_MATERIAL_TEXTURE_FILTER eFilter);

// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_ArtistFCoreAuthoring
bool Try_ResolveArtistCoreFamily(
	const Client::EFFECT_RUNTIME_RENDERER_KIND eRenderer, Client::EFFECT_GPU_RENDER_FAMILY& eOutFamily);

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectRuntimeOccurrence (OutValue에 CueLocalSourceTransform.vPosition 전달)
bool Try_NarrowRuntimeFloat3(const array<double, 3u>& Source, float3_t& OutValue);

// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 EffectToolDetail::StableUnifiedElementId
const char* ArtistCoreFamilyLabel(const Client::EFFECT_GPU_RENDER_FAMILY eFamily);

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_OpenVisualProgramElementForAuthoring (eFamily에 Stage.eSourceFamily 전달)
const char* VisualProgramFamilyLabel(const Client::EFFECT_VISUAL_PROGRAM_FAMILY eFamily);

// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_ArtistFCoreAuthoring (strIdentity에 Emitter.strSourceEmitterPath 전달)
string StableIdentityLeaf(const string_view strIdentity);

// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 EffectToolDetail::FriendlyModelCueLabel (strAssetId에 Cue.strModelAssetId 전달)
string ResourceAssetLeaf(const string_view strAssetId);

// 호출 위치 · Effect_Tool_CatalogPreview.cpp의 EffectToolDetail::VisualProgramElementRowLabel
string PrimaryVisualResourceLeaf(const vector<Client::EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW>& Resources);

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft (Element에 Pending.LoweredElement 전달)
string PrimaryAuthoringResourceLeaf(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree (반환값을 RowLabel에 저장)
string FriendlyModelCueLabel(const size_t iOrdinal, const Client::EFFECT_MODEL_CUE_DESC& Cue);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_SkillSelectionDetail (strFallback에 m_ActiveDocument->strEffectAssetId 전달)
string FriendlyDocumentLabel(
	const Client::EFFECT_DOCUMENT_DESC& Document,
	const string_view strFallback,
	const Client::VALTAN_PATTERN_TREE_VIEW* pValtanView = nullptr,
	const Client::VALTAN_FULL_RESTORE_CLIP_INDEX* pValtanClips = nullptr);

// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft (strSourceIdentity에 Emitter.Row.strId 전달)
string StableUnifiedElementId(const Client::EFFECT_GPU_RENDER_FAMILY eFamily, const string_view strSourceIdentity);

// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_VisualProgramAuthoring
string VisualProgramResourceSlotSummary(const vector<Client::EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW>& Resources);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree
string AuthoringElementResourceSlotSummary(const Client::EFFECT_ELEMENT_DESC& Element);

// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_VisualProgramAuthoring (반환값을 Label에 저장)
string VisualProgramElementRowLabel(
	const Client::EFFECT_VISUAL_PROGRAM_FAMILY eFamily,
	const size_t iElementOrdinal,
	const string& strSourceRecordId,
	const vector<Client::EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW>& Resources);

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Render_RuntimeOccurrenceDetail
void Upsert_OccurrenceTuningEntry(
	Client::EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document,
	const string& strOccurrenceId,
	const string& strSourceRowSha256,
	const Client::EFFECT_OCCURRENCE_LOCAL_TRANSFORM& Transform);

// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ResetRuntimeOccurrenceToSource
void Remove_OccurrenceTuningEntry(Client::EFFECT_OCCURRENCE_TUNING_DOCUMENT& Document, const string& strOccurrenceId);

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Render_RuntimeOccurrenceDetail
void Upsert_SourceAuthoringOverlayEntry(
	Client::EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document,
	const string& strOccurrenceId,
	const string& strSourceRowSha256,
	const string& strSourceElementId,
	const Client::EFFECT_OCCURRENCE_LOCAL_TRANSFORM& Transform);

// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ResetRuntimeOccurrenceToSource
void Remove_SourceAuthoringOverlayEntry(
	Client::EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Document, const string& strOccurrenceId);

// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_UnlinkValtanPatternProductEffect
bool Start_OwnedToolProcess(
	wstring Command,
	const std::filesystem::path& WorkingDirectory,
	const string_view strLabel,
	HANDLE& hOutProcess,
	string& strOutStatus);

// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_SavePublishValtanAreaStaticEffects
bool Run_OwnedToolProcess(
	wstring Command,
	const std::filesystem::path& WorkingDirectory,
	const DWORD iTimeoutMilliseconds,
	const string_view strLabel,
	string& strOutStatus);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots
const char* Kind_Label(const Client::EFFECT_ELEMENT_KIND eKind);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateMeshEffect
// Client::Get_EffectToolAuthoringFamilyLabel에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
const char* AuthoringFamily_Label(const Client::EFFECT_AUTHORING_FAMILY eFamily);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateMeshEffect (반환값을 eElementKind에 저장)
Client::EFFECT_ELEMENT_KIND AuthoringFamily_Kind(const Client::EFFECT_AUTHORING_FAMILY eFamily);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateMeshEffect
bool_t AuthoringFamily_CanCreate(const Client::EFFECT_AUTHORING_FAMILY eFamily);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateMeshEffect (반환값을 bRequiresMesh에 저장)
bool_t AuthoringFamily_RequiresMesh(const Client::EFFECT_AUTHORING_FAMILY eFamily);

// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Initialize_NewElementIdentity
const char* AuthoringFamily_ElementPrefix(const Client::EFFECT_AUTHORING_FAMILY eFamily);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail (반환값을 eSurface에 저장)
// Client::Resolve_EffectToolAuthoringFamily에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
Client::EFFECT_AUTHORING_FAMILY Resolve_AuthoringFamily(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
bool_t Can_EditElementFollowAttachment(const Client::EFFECT_ELEMENT_DESC& Element);

// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_KindDetail
const char_t* ScreenPostProfile_Label(const Client::EFFECT_SCREEN_POST_PROFILE eProfile);

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
bool_t HasAuthoringApproximate(const Client::EFFECT_DOCUMENT_DESC& Document);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_UnifiedEffectTree (반환값을 RowLabel에 저장)
string FriendlyAuthoringElementLabel(
	const Client::EFFECT_AUTHORING_FAMILY eFamily, const size_t iOrdinal, const Client::EFFECT_ELEMENT_DESC& Element);

// CAnimationTargetService reports the preview target by the pAssetName of
// its ANIMATION_PREVIEW_ASSETS descriptor, which is "Valtan" for the boss
// entry. Keeping the comparison in one place stops the boss authoring
// paths from silently falling through to the playable-class branch when
// that descriptor name changes.
constexpr const char* VALTAN_ANIMATION_ASSET_NAME = "Valtan";

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
bool_t AuthoringFamily_AllowsSlot(const Client::EFFECT_AUTHORING_FAMILY eFamily, const string_view strSlotId);

const char* Slot_Label(const Client::EFFECT_RESOURCE_SLOT eSlot);

const char* SourceMaterialStatus_Label(const Client::EFFECT_SOURCE_MATERIAL_STATUS eStatus);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow (eClass에 m_AllEffectsView.playerClass 전달)
const char* Class_Label(const CHARACTER_CLASS_ID eClass);

// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles (eClass에 Skill.eCharacterClass 전달)
const char* Resource_DomainId(const CHARACTER_CLASS_ID eClass);

// Valtan recovery documents keep their boss clip clock in World Preview.
// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_OpenEffectTimeline (strEffectAssetId에 key.strStableId 전달)
bool Is_SequencerRecoveryEffectAssetId(const string_view strEffectAssetId);

// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PreviewElementsTimeline (strEffectAssetId에 key.strStableId 전달)
bool Is_KoukuEffectAssetId(const string_view strEffectAssetId);

// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PreviewElementsTimeline (strEffectAssetId에 key.strStableId 전달)
bool Is_WorldEffectAssetId(const string_view strEffectAssetId);

// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_OpenEffectTimeline (strEffectAssetId에 key.strStableId 전달)
bool Is_SceneAnchoredEffectAssetId(const string_view strEffectAssetId);

// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles (strEffectAssetId에 Component->strSourceEffectAssetId 전달)
string EffectAsset_DomainId(const string& strEffectAssetId);

// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles (반환값을 DomainId에 저장)
string First_PathComponent(const std::filesystem::path& Relative);

// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles
// AssetId의 값을 출력 참조 OutAssetId로 옮긴다.
bool Try_DeriveEffectAssetIdFromFilename(
	const std::filesystem::path& Path, const Client::EFFECT_DOCUMENT_SOURCE eSource, string& OutAssetId);

// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_DataFiles
bool_t Ensure_PlayerSkillCatalog(string& OutStatus);

// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Try_PreviewMazeSkill (eClass에 m_AllEffectsView.playerClass 전달)
const char* Animation_AssetName(const CHARACTER_CLASS_ID eClass);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Refresh_AnimationClipLabels
vector<string> Collect_AnimationClipNames(const shared_ptr<Engine::CModel>& pModel);

// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Synchronize_LoadedSkillPreview
bool Read_TextFile(const std::filesystem::path& Path, string& OutText, string& OutStatus);

// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_LoadDocumentPathStaged (strExpectedRawSha256에 Entry.strSourceDocumentRawSha256 전달)
bool Validate_RegistryBoundTestSourceFreshness(
	const std::filesystem::path& SourceDocumentPath, const string_view strExpectedRawSha256, string& strOutStatus);

// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_AllEffects (반환값을 BindingClips에 저장)
vector<Client::ANIMATION_SKILL_CLIP> Flatten_BindingClips(const Client::ANIMATION_SKILL_BINDING& Binding);

// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Refresh_AllEffects
bool Try_ParseEffectDiagnosticRow(
	const string_view Line, string& OutClip, bool_t& OutImported, bool_t& OutEmptyPayload);

// 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Resolve_PreviewRoot
bool_t Try_ExtractPlanarYawDegrees(const float4x4_t& Root, f32_t& fOutYawDegrees);

// 호출 위치 · Effect_Tool_DataFiles.cpp의 CEffect_Tool::Render_DataFiles_References
const char* Source_Label(const Client::EFFECT_DOCUMENT_SOURCE eSource);

// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_ProductCue (AssetId에 Cue.Cue.strEffectAssetId 전달)
string Unified_CandidateAssetId(const string_view AssetId);

// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_EmitterSelectionDetail (eProfile에 pElement->Material.eRenderProfile 전달)
const char* Profile_Label(const Client::EFFECT_RENDER_PROFILE eProfile);

// 대표 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_World (Value에 movie.label 전달)
bool Contains_NoCase(const string& Value, const string_view Filter);

string Build_ValtanV0EffectAssetId(const string_view ClipName);

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Rebuild_ResourceBrowserView
bool Matches_MeshShapeCategory(const string& strAssetId, const string_view strCategory);

// Effect DDS filenames follow fx_<bucket>_<kind>_<index>[_variant]. The
// bucket letter only mirrors the source package folder, so the kind token
// is the only part that says what the texture is for. Tokens that also
// appear inside unrelated words are anchored with the separator.
// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Rebuild_ResourceBrowserView
bool Matches_TextureKindCategory(const string& strAssetId, const string_view strCategory);

enum class CASCADE_RENDERER_KIND : uint8_t
{
	MESH,
	SPRITE,
	UNRESOLVED
};

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 EffectToolDetail::Element_RendererLabel
CASCADE_RENDERER_KIND Resolve_CascadeRendererKind(const Client::EFFECT_ELEMENT_DESC& Element);

// 호출 위치 · Effect_Tool_Detail.cpp의 EffectToolDetail::Element_RendererLabel
const char* CascadeRenderer_Label(const CASCADE_RENDERER_KIND eKind);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots
const char* Element_RendererLabel(const Client::EFFECT_ELEMENT_DESC& Element);

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow (eKind에 m_Preview.ePreviewPivotKind 전달)
const char* PreviewPivot_Label(const Client::EFFECT_PREVIEW_PIVOT_KIND eKind);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 EffectToolDetail::Resource_FileKind (반환값을 Extension에 저장)
string Lower_Ascii(const string_view Value);

// Describe_SourceModule이 원본 모듈의 역할과 속성 설명을 한 쌍으로 반환해 편집 패널에 표시한다.
struct SOURCE_MODULE_UI_DESC final
{
	const char* pRole = "Source Module";
	const char* pDescription = "Lossless source values are shown with their original property paths.";
};

SOURCE_MODULE_UI_DESC Describe_SourceModule(const string_view strClassName);

string Friendly_SourcePropertyLabel(const string_view strPropertyPath);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectEmitter
Client::EFFECT_RESOURCE_FILE_KIND Resource_FileKind(const Client::EFFECT_RESOURCE_BINDING_DESC& Binding);

// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
void Render_SourceMaterialParameterGroups(
	const Client::EFFECT_SOURCE_MATERIAL_DESC& SourceMaterial, Client::CEffectThumbnailCache* pThumbnailCache);

bool Slot_Allowed(const Client::EFFECT_ELEMENT_KIND eKind, const Client::EFFECT_RESOURCE_SLOT eSlot);

Client::EFFECT_RESOURCE_FILE_KIND Slot_FileKind(const Client::EFFECT_RESOURCE_SLOT eSlot);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectElement
string Default_SlotId(const Client::EFFECT_ELEMENT_KIND eKind);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots (strSlotId에 Slot.pSlotId 전달)
const Client::EFFECT_RESOURCE_BINDING_DESC* Find_Binding(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail (반환값을 bParticleMasterNamedEmission에 저장)
bool Is_ParticleMasterEmissionProgram(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
bool Has_EffectiveEmissiveRadianceInput(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
bool Is_SourceDecalBaseAdmissionCarrier(const Client::EFFECT_ELEMENT_DESC& Element);

// 호출 위치 · Effect_Tool_Detail.cpp의 EffectToolDetail::Is_MissingBaseSourceDecal
bool Has_BaseTextureBinding(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
bool Is_MissingBaseSourceDecal(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
bool Is_BaseTextureSlot(const string_view strSlotId);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SoloElement
bool Is_ElementPreviewAdmitted(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Build_ElementsPreviewDocument
const char* ElementPreviewAdmissionReason(const Client::EFFECT_ELEMENT_DESC& Element);

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ActiveAuthoredEffectTree
void Prune_MissingElementMarks(const Client::EFFECT_DOCUMENT_DESC& Document, set<string, std::less<>>& Marks);

// Effect_Tool_Detail.cpp의 EffectToolDetail::Summarize_ParticleLayers에서 iSourceEmitterCount·iSourceSystemCount 필드에 값을 기록한다.
struct PARTICLE_LAYER_SUMMARY final
{
	size_t iStandaloneMeshCount = 0u;
	size_t iStandaloneSpriteCount = 0u;
	size_t iSourceSystemCount = 0u;
	size_t iSourceEmitterCount = 0u;
	size_t iLayerCount = 0u;
	size_t iMeshRendererCount = 0u;
	size_t iSpriteRendererCount = 0u;
	size_t iUnresolvedRendererCount = 0u;
	uint64_t iParticleBudget = 0u;
};

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots (반환값을 Summary에 저장)
PARTICLE_LAYER_SUMMARY Summarize_ParticleLayers(const Client::EFFECT_DOCUMENT_DESC& Document);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_SizeDetail
bool_t Is_SourceParticleCarrier(const Client::EFFECT_ELEMENT_DESC& Element);

bool_t Is_PreviewParticleSimulationElement(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlayRecoveryEffect
// Client::CEffectPlayback::Calculate_ElementEndSeconds에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
f32_t Element_PreviewEndSeconds(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots (strSlotId에 Slot.pSlotId 전달)
bool Slot_Allowed(const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
bool Is_DirectHandAuthoredElement(const Client::EFFECT_ELEMENT_DESC& Element);

// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_LinearRevealDetail
bool Is_GenericLinearRevealCarrier(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceGrid
bool Is_OptionalHandAuthoredResourceSlot(const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
Client::EFFECT_RESOURCE_FILE_KIND Slot_FileKind(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId);

// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
string Slot_Label(const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId);

bool InputFloat2(const char* Label, float2_t& Value);

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow (Value에 m_CueTransferLocalTransform.vPosition 전달)
bool InputFloat3(const char* Label, float3_t& Value);

bool InputFloat4(const char* Label, float4_t& Value);

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_UVDetail
bool DragFloat2(
	const char* Label,
	float2_t& Value,
	const float Speed,
	const float Minimum,
	const float Maximum,
	const char* Format = "%.3f");

// 대표 호출 위치 · Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_KindDetail (반환값을 bPositionMinChanged에 저장)
bool DragFloat3(
	const char* Label,
	float3_t& Value,
	const float Speed,
	const float Minimum,
	const float Maximum,
	const char* Format = "%.3f");

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
bool DragFloat4(
	const char* Label,
	float4_t& Value,
	const float Speed,
	const float Minimum,
	const float Maximum,
	const char* Format = "%.3f");

// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::CEffect_Tool (Source에 m_Preview.strPreviewAnchorSlotId 전달)
void Copy_Buffer(char* pDestination, const size_t iCapacity, const string& Source);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ManualElementGroups
bool_t Is_ManualElementGroupMember(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ManualElementGroups
string ManualGroup_Label(const string& strGroupId);

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ManualElementGroups (반환값을 ElementLabel에 저장)
string ManualElement_Label(const Client::EFFECT_ELEMENT_DESC& Element);

// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::CEffect_Tool
float4x4_t Identity_Matrix();

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_AnchorBoneSelector (반환값을 spec에 저장)
const Client::CHARACTER_SPEC* Resolve_CurrentTargetSpec();

NS_END
using namespace EffectToolDetail;
