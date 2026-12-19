// Effect Tool에서 발탄 패턴 이펙트의 목록·원본과 draft 연결·timeline 미리보기·저작 도구 요청을 처리한다.

#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "ValtanPatternTree.h"
#include "imgui.h"
#include "ToolProcessRunner.h"
#include "ActionPresentationTimeline.h"
#include "DataJson.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_Presentation.h"
#include "EffectAuthoringResourceTree.h"
#include "EffectAuthoringSequencer.h"
#include "EffectV2_Catalog.h"
#include "ValtanPatternTestService.h"
#include "GameInstance.h"
#include "Logic_DimensionMaster.h"
#include "Logic_LanceMaster.h"
#include "ClientDeveloperTools.h"
#include "MapEffectPlayer.h"
#include "Model.h"
#include "NetworkManager.h"
#include "Profiler.h"
#include "Valtan.h"
#include "Transform.h"
#include "CharacterPreviewPanel.h"
#include "BalanceTool.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

enum class CEffect_Tool::EDITOR_SOURCE_KIND
{
	PRODUCT,
	SAVED,
	DRAFT,
	TYPED,
	CINEMATIC
};

// 동작 단계를 실제 발생 큐 및 효과 자산과 연결하는 편집 조회 결과다. 단계·큐 포인터는 원본 문서를 빌린다.
struct CEffect_Tool::LINKED_EDITOR_SOURCE final
{
	const VALTAN_STAGE_VIEW* pStage = nullptr;
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pCue = nullptr;
	string strEffectAssetId;
	EDITOR_SOURCE_KIND eKind = EDITOR_SOURCE_KIND::PRODUCT;
	EFFECT_RESOURCE_OWNER_KIND eOwnerKind = EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT;
};

// 같은 제품 효과가 어느 단계·클립·큐에서 시작되는지 추적하는 조회 행이다. 문서의 원본 항목을 참조하므로 이 행이 원형 데이터를 소유하지 않는다.
struct CEffect_Tool::RUNTIME_VALTAN_PRODUCT_SOURCE final
{
	const VALTAN_STAGE_VIEW* pStage = nullptr;
	const VALTAN_CLIP_OCCURRENCE_VIEW* pClip = nullptr;
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pCue = nullptr;
};

// 효과 자산 하나에 대응하는 파일과 이를 쓰는 여러 단계·전투 객체를 묶는다. 역참조 화면에서 같은 자산을 참조 횟수만큼 중복 행으로 만들지 않는다.
struct CEffect_Tool::RUNTIME_VALTAN_EFFECT_ROW final
{
	string strEffectAssetId;
	std::filesystem::path Path;
	vector<RUNTIME_VALTAN_PRODUCT_SOURCE> ProductSources;
	vector<const VALTAN_STAGE_VIEW*> ReferenceStages;
	vector<const VALTAN_STAGE_VIEW*> CombatObjectStages;
	bool_t bV1Alias = false;
};

struct CEffect_Tool::VALTAN_PLAYBACK_METADATA final
{
	const RUNTIME_VALTAN_PRODUCT_SOURCE*& pProductSource;
	const RUNTIME_VALTAN_PRODUCT_SOURCE*& pStageClockSource;
	optional<VALTAN_PRODUCT_PREVIEW>& ProductPlaybackPreview;
	string& ProductPlaybackError;
	const VALTAN_STAGE_VIEW*& pNonProductStage;
	const bool_t& bCombatObjectPlaybackOwner;
	vector<VALTAN_CLIP_OCCURRENCE_VIEW>& ReferenceTimeline;
	uint32_t& iReferenceTimelineDurationMs;
	uint32_t& iReferenceEffectStartMs;
	string& ReferenceTimelineError;
	bool_t& bReferenceTimelineReady;
	bool_t& bHasExactPlaybackOwner;
	bool_t& bPlaybackMetadataReady;
	const RUNTIME_VALTAN_EFFECT_ROW& Row;
	const VALTAN_PATTERN_VIEW& Pattern;
};

// 실제 invocation 변경은 Workbench가 담당하며 UI는 저장된 Effect와 Pattern의 stable ID만 전달한다.
bool CEffect_Tool::Consume_ValtanPatternEffectAppendRequest(string& patternId, string& effectAssetId)
{
	if (!m_AllEffectsView.PendingValtanPatternEffectAppend)
	{
		return false;
	}

	patternId = std::move(m_AllEffectsView.PendingValtanPatternEffectAppend->first);
	effectAssetId = std::move(m_AllEffectsView.PendingValtanPatternEffectAppend->second);
	m_AllEffectsView.PendingValtanPatternEffectAppend.reset();

	return true;
}

// 직접 호출 · CDevTool_Manager::Update_EffectV1(AuthoringPreviewUpdate.cpp)
// 발탄 패턴 이펙트 추가 결과 상태를 저장하고 실패 시 도구의 오류 상태에도 반영한다.
void CEffect_Tool::Set_ValtanPatternEffectAppendStatus(const bool succeeded, string status)
{
	m_strValtanPatternEffectStatus = std::move(status);

	if (!succeeded)
	{
		m_strValtanPatternEffectStatus +=
			" The saved Effect and its catalog registration remain available; no Pattern save was performed.";
	}
}

void CEffect_Tool::Request_ValtanGraphRefresh(const string& strExpectedSourceRevision)
{
	/* Latest committed Save wins if the Effect window stayed closed across
	   multiple Saves. The exact receipt remains mandatory; an unavailable
	   receipt is consumed as a typed stale-revision failure instead of silently
	   reopening whatever happens to be current later. */
	m_strPendingValtanGraphRefreshRevision = strExpectedSourceRevision;
	m_bValtanGraphRefreshRequested = true;
	m_eValtanGraphRefreshState = VALTAN_GRAPH_REFRESH_STATE::PENDING;
}

// Find_ValtanPattern에 m_strSelectedValtanPatternId를 인자로 전달한다.
void CEffect_Tool::Render_ValtanPatternEffectAppendCommands()
{
	if (!m_ActiveDocument || m_AllEffectsView.category != EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS ||
		m_strSelectedValtanPatternId.empty())
	{
		return;
	}

	const VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_strSelectedValtanPatternId);

	if (!pattern || !Is_ValtanAllEffectsPattern(*pattern))
	{
		return;
	}

	ImGui::PushID("ManualEffectPatternLink");

	const bool canAppend = Can_MutateValtanView(m_eValtanPatternTreeAdmission) &&
						   m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED && m_bActiveDocumentDrawable &&
						   !Has_UnsavedWork() && !m_AllEffectsView.PendingValtanPatternEffectAppend &&
						   !Has_ClassMovieContext() && !m_ValtanPatternProductUnlinkOperation.has_value();

	ImGui::BeginDisabled(!canAppend);

	if (ImGui::Button("Add Saved Effect to Pattern") &&
		Try_RegisterSavedEffectForPattern(m_strValtanPatternEffectStatus))
	{
		m_AllEffectsView.PendingValtanPatternEffectAppend =
			std::make_pair(pattern->strPatternId, m_ActiveDocument->strEffectAssetId);
		m_strValtanPatternEffectStatus = "Effect registered. Opening a new invocation in the Pattern Workbench draft.";
	}

	ImGui::EndDisabled();

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Save a drawable Effect first. Registers its saved source and opens a separate Pattern invocation. Workbench Save / Publish commits the Pattern connection.");
	}

	ImGui::PopID();
}

void CEffect_Tool::Append_LinkedValtanSource(
	vector<LINKED_EDITOR_SOURCE>& LinkedSources,
	const string& Id,
	const EDITOR_SOURCE_KIND Kind,
	const EFFECT_RESOURCE_OWNER_KIND Owner)
{
	bool sourceExists = false;

	// 판단 1. LinkedSources에서 Id에 대응하는 항목을 찾기 위해 Row를 하나씩 대조한다.
	for (const auto& Row : LinkedSources)
	{
		if (Row.strEffectAssetId == Id && Row.eOwnerKind == Owner)
		{
			sourceExists = true;
			break;
		}
	}

	if (Id.empty() || sourceExists)
	{
		return;
	}

	LinkedSources.push_back({nullptr, nullptr, Id, Kind, Owner});
}

bool CEffect_Tool::Compare_LinkedValtanSources(const LINKED_EDITOR_SOURCE& A, const LINKED_EDITOR_SOURCE& B)
{
	return A.strEffectAssetId.ends_with(".full.restore") < B.strEffectAssetId.ends_with(".full.restore");
}

void CEffect_Tool::Collect_LinkedValtanSources(
	const VALTAN_PATTERN_AUTHORING_EFFECT_BINDING*& pBinding,
	vector<LINKED_EDITOR_SOURCE>& LinkedSources,
	bool_t& bLinkedSourcesReady,
	const VALTAN_PATTERN_VIEW& Pattern)
{
	if (bLinkedSourcesReady)
	{
		return;
	}

	bLinkedSourcesReady = true;

	// Engine::CProfilerScope LinkedSourcesProfile(
	// CGameInstance::Get().Get_Profiler(), "EffectTool.Valtan.LinkedSources");
	// 판단 1. LinkedSources에 넣을 값은 Pattern.Stages의 각 항목에서 가져온다.
	for (const auto& Stage : Pattern.Stages)
	{
		// 판단 1-1. LinkedSources에 넣을 값은 Stage.ProductCues의 각 항목에서 가져온다.
		for (const auto& Cue : Stage.ProductCues)
		{
			if (m_DirectAuthoredEditableEntries.contains(Cue.strEffectAssetId))
			{
				LinkedSources.push_back({&Stage, &Cue, Cue.strEffectAssetId});
			}

			if (!Cue.strV1EffectAssetId.empty() && Cue.strV1EffectAssetId != Cue.strEffectAssetId &&
				m_DirectAuthoredEditableEntries.contains(Cue.strV1EffectAssetId))
			{
				LinkedSources.push_back({&Stage, &Cue, Cue.strV1EffectAssetId});
			}
		}
	}

	for (const auto& Source : m_ValtanExactAuthoredSources)
	{
		string CreationPattern;
		const bool_t bCreatedHere = Try_GetValtanCreationPattern(Source.strEffectAssetId, CreationPattern) &&
									CreationPattern == Pattern.strPatternId;

		if (bCreatedHere || CValtanPatternTree::Matches_FullRestoreSource(
								Pattern,
								Source.strEffectAssetId,
								m_ValtanFullRestoreSourceClips))
		{
			Append_LinkedValtanSource(LinkedSources, Source.strEffectAssetId, EDITOR_SOURCE_KIND::SAVED);
		}
	}

	for (const auto& Stage : Pattern.Stages)
	{
		for (const auto& Effect : Stage.Effects)
		{
			if (m_DirectAuthoredEditableEntries.contains(Effect.strEffectAssetId))
			{
				Append_LinkedValtanSource(LinkedSources, Effect.strEffectAssetId, EDITOR_SOURCE_KIND::SAVED);
			}
		}

		for (const auto& Object : Stage.CombatObjectEffects)
		{
			if (m_DirectAuthoredEditableEntries.contains(Object.strEffectAssetId))
			{
				Append_LinkedValtanSource(LinkedSources, Object.strEffectAssetId, EDITOR_SOURCE_KIND::SAVED);
			}

			if (!Object.strEffectV2GroupId.empty())
			{
				Append_LinkedValtanSource(
					LinkedSources,
					Object.strEffectV2GroupId,
					EDITOR_SOURCE_KIND::TYPED,
					EFFECT_RESOURCE_OWNER_KIND::V2_GROUP);
			}
		}
	}

	if (const auto Snapshot = CEffectV2Catalog::Get().Get_Snapshot(); Snapshot && Snapshot->Is_Ready())
	{
		for (const auto& Binding : Snapshot->Get_BossValtanBindings())
		{
			// 판단 2. 이번 순회가 찾는 패턴 ID는 Pattern다. Binding.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (Binding.strPatternId != Pattern.strPatternId)
			{
				continue;
			}

			for (const auto& Stage : Pattern.Stages)
			{
				if (Stage.strStageId == Binding.strStageId && Stage.strActionId == Binding.strActionId)
				{
					Append_LinkedValtanSource(
						LinkedSources,
						Binding.strResourceId,
						EDITOR_SOURCE_KIND::TYPED,
						Binding.eResourceKind == EFFECT_V2_RESOURCE_KIND::LEAF ? EFFECT_RESOURCE_OWNER_KIND::V2_LEAF
																			   : EFFECT_RESOURCE_OWNER_KIND::V2_GROUP);
					break;
				}
			}
		}
	}

	if (!m_bValtanCinematicEffectLoadAttempted)
	{
		(void)Refresh_ValtanCinematicEffectLibrary();
	}

	for (const auto& Group : m_ValtanCinematicEffectLibrary.Groups)
	{
		if (Group.strPatternId != Pattern.strPatternId)
		{
			continue;
		}

		if (Group.strPatternId == "VALTAN_ENTRANCE_CINEMATIC")
		{
			Append_LinkedValtanSource(LinkedSources, "valtan.entrance", EDITOR_SOURCE_KIND::CINEMATIC);
		}

		for (const auto& Effect : Group.Effects)
		{
			Append_LinkedValtanSource(
				LinkedSources,
				Effect.Key.strStableId,
				Effect.Key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT ? EDITOR_SOURCE_KIND::SAVED
																				 : EDITOR_SOURCE_KIND::TYPED,
				Effect.Key.eOwnerKind);
		}
	}

	if (pBinding)
	{
		Append_LinkedValtanSource(LinkedSources, pBinding->strEffectAssetId, EDITOR_SOURCE_KIND::DRAFT);
	}

	std::stable_sort(LinkedSources.begin(), LinkedSources.end(), Compare_LinkedValtanSources);
}

void CEffect_Tool::Record_ValtanEditorOpen(const string& Id, const bool_t Succeeded)
{
	m_strEffectEditorOpenErrorId = Succeeded ? string{} : Id;
	m_strEffectEditorOpenError = Succeeded ? string{}
										   : (!m_Preview.strStatus.empty()   ? m_Preview.strStatus
											  : !m_strDocumentStatus.empty() ? m_strDocumentStatus
																			 : "The saved Effect could not be opened.");
}

void CEffect_Tool::Render_ValtanEditorOpenError(const string& Id, const char* Text)
{
	if (m_strEffectEditorOpenErrorId != Id || m_strEffectEditorOpenError.empty())
	{
		return;
	}

	ImGui::TextColored(ImVec4(1.f, .55f, .35f, 1.f), "%s", Text);

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", m_strEffectEditorOpenError.c_str());
	}
}

void CEffect_Tool::Open_ValtanSourceWithoutPreview(
	const std::filesystem::path* Path,
	const LINKED_EDITOR_SOURCE& Source,
	const VALTAN_PATTERN_VIEW& Pattern,
	const string& Reason)
{
	const bool_t Opened = Try_LoadDocumentPath(
		*Path,
		EFFECT_DOCUMENT_SOURCE::AUTHORED,
		Source.strEffectAssetId,
		EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT);

	if (Opened)
	{
		if (m_Sequencer.pSequencer)
		{
			m_Sequencer.pSequencer->Set_EffectTimelineSourceError(
				{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Source.strEffectAssetId},
				Reason);
		}

		m_Preview.strStatus = Reason;
		m_strDocumentStatus += " Preview unavailable: " + Reason;
	}
	// 판단 1. 동기 열기에 실패해도 같은 경로의 요청이 보류 중인지 확인한다. 이 경우를 일반 열기 실패와 구분해 미리보기 없이 문서를 여는 상태를 남긴다.
	else if (
		m_PendingDocumentLoad && m_PendingDocumentLoad->Path == *Path &&
		m_PendingDocumentLoad->strSelectionId == Source.strEffectAssetId)
	{
		m_PendingDocumentLoad->strPreviewSourceError = Reason;
		m_PendingDocumentLoad->strValtanPatternId = Pattern.strPatternId;
	}

	Record_ValtanEditorOpen(Pattern.strPatternId, Opened);
}

void CEffect_Tool::Open_LinkedValtanSource(const VALTAN_PATTERN_VIEW& Pattern, const LINKED_EDITOR_SOURCE& Source)
{
	m_strDocumentStatus.clear();
	m_Preview.strStatus.clear();
	m_strSelectedValtanPatternId = Pattern.strPatternId;
	Select_SharedCompletePlayPattern(Pattern.strPatternId);

	// 판단 1. EDITOR_SOURCE_KIND::CINEMATIC 상태에 들어온 경우의 동작은 Record_ValtanEditorOpen 호출로 처리한다.
	if (Source.eKind == EDITOR_SOURCE_KIND::CINEMATIC)
	{
		Record_ValtanEditorOpen(Pattern.strPatternId, Open_ClassMovie("valtan.entrance"));
		return;
	}

	if (Source.eKind == EDITOR_SOURCE_KIND::TYPED)
	{
		Record_ValtanEditorOpen(
			Pattern.strPatternId,
			Open_AuthoringResource({Source.eOwnerKind, Source.strEffectAssetId}));
		return;
	}

	if (Source.eKind == EDITOR_SOURCE_KIND::DRAFT)
	{
		const auto* Binding = Find_ValtanPatternAuthoringEffect(Pattern.strPatternId);

		if (Binding)
		{
			Record_ValtanEditorOpen(
				Pattern.strPatternId,
				Try_OpenValtanPatternDraftEffect(
					CValtanPatternAuthoringEffectDocument::Resolve_AuthoringPath(*Binding),
					Source.strEffectAssetId,
					Pattern,
					false));
		}

		return;
	}

	string Error;
	const auto* Path = Resolve_DirectAuthoredEditablePath(Source.strEffectAssetId, Error);

	if (!Path)
	{
		m_Preview.strStatus = std::move(Error);
		Record_ValtanEditorOpen(Pattern.strPatternId, false);
		return;
	}

	m_strSelectedValtanPatternId = Pattern.strPatternId;
	Select_SharedCompletePlayPattern(Pattern.strPatternId);

	if (Source.eKind == EDITOR_SOURCE_KIND::SAVED)
	{
		m_SelectedValtanPatternEffect.reset();
		Record_ValtanEditorOpen(Pattern.strPatternId, Try_OpenValtanStandaloneEffect(*Path, Source.strEffectAssetId));
		return;
	}

	VALTAN_PATTERN_EFFECT_SELECTION Selection;
	Selection.eKind = VALTAN_PATTERN_EFFECT_SELECTION_KIND::PRODUCT_CUE_LINK;
	Selection.strPatternId = Pattern.strPatternId;
	Selection.strEffectAssetId = Source.strEffectAssetId;
	Selection.bV1Alias = Source.strEffectAssetId != Source.pCue->strEffectAssetId;
	Selection.CueIds.push_back(Source.pCue->strBindingId);
	m_SelectedValtanPatternEffect = std::move(Selection);

	if (Source.pCue->bUsesStageClock)
	{
		Record_ValtanEditorOpen(Pattern.strPatternId, Try_OpenValtanStandaloneEffect(*Path, Source.strEffectAssetId));
		return;
	}

	const auto Clip = ranges::find(
		Source.pStage->ClipOccurrences,
		Source.pCue->strClipOccurrenceId,
		&VALTAN_CLIP_OCCURRENCE_VIEW::strClipOccurrenceId);

	// 판단 2. Source.pStage->ClipOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는
	// Open_ValtanSourceWithoutPreview을 호출한다.
	if (Clip == Source.pStage->ClipOccurrences.end())
	{
		Open_ValtanSourceWithoutPreview(Path, Source, Pattern, "Linked Effect animation is unavailable.");
		return;
	}

	auto Cue = *Source.pCue;
	Cue.strEffectAssetId = Source.strEffectAssetId;

	if (Pattern.bAuthoringMasterManaged)
	{
		VALTAN_PRODUCT_PREVIEW Preview;
		const auto PathKind = Pattern.strPatternId == "VALTAN_DASH_CHARGE" ? m_eValtanDashAuthoringTimelinePath
																		   : VALTAN_PATTERN_PREVIEW_PATH::NORMAL;

		if (!Build_ValtanProductPreview(Pattern, PathKind, *Clip, Cue, Preview, Error))
		{
			Open_ValtanSourceWithoutPreview(Path, Source, Pattern, Error);
			return;
		}

		Record_ValtanEditorOpen(
			Pattern.strPatternId,
			Try_OpenValtanAuthoredEffect(*Path, Source.strEffectAssetId, Preview));
	}
	else
	{
		Record_ValtanEditorOpen(
			Pattern.strPatternId,
			Try_OpenValtanAuthoredEffect(*Path, Source.strEffectAssetId, *Clip, Cue));
	}
}

auto CEffect_Tool::Resolve_ValtanRuntimeRow(
	vector<RUNTIME_VALTAN_EFFECT_ROW>& RuntimeRows,
	unordered_map<string, size_t>& RuntimeRowIndices,
	const string& strEffectAssetId) -> RUNTIME_VALTAN_EFFECT_ROW&
{
	const auto [Found, bInserted] = RuntimeRowIndices.try_emplace(strEffectAssetId, RuntimeRows.size());

	if (bInserted)
	{
		RUNTIME_VALTAN_EFFECT_ROW Row;
		Row.strEffectAssetId = strEffectAssetId;
		RuntimeRows.push_back(std::move(Row));
	}

	return RuntimeRows[Found->second];
}

void CEffect_Tool::Append_UniqueValtanStage(vector<const VALTAN_STAGE_VIEW*>& Stages, const VALTAN_STAGE_VIEW& Stage)
{
	if (std::find(Stages.begin(), Stages.end(), &Stage) == Stages.end())
	{
		Stages.push_back(&Stage);
	}
}

void CEffect_Tool::Prepare_ValtanPlaybackMetadata(const VALTAN_PLAYBACK_METADATA& State)
{
	auto& [pProductSource, pStageClockSource, ProductPlaybackPreview, ProductPlaybackError, pNonProductStage, bCombatObjectPlaybackOwner, ReferenceTimeline, iReferenceTimelineDurationMs, iReferenceEffectStartMs, ReferenceTimelineError, bReferenceTimelineReady, bHasExactPlaybackOwner, bPlaybackMetadataReady, Row, Pattern] =
		State;

	if (bPlaybackMetadataReady)
	{
		return;
	}

	bPlaybackMetadataReady = true;

	// Engine::CProfilerScope PlaybackMetadataProfile(
	// CGameInstance::Get().Get_Profiler(), "EffectTool.Valtan.PlaybackMetadata");
	if (nullptr != pProductSource && nullptr == pStageClockSource)
	{
		if (nullptr == pProductSource->pClip)
		{
			ProductPlaybackError = "Clip-bound Product cue lost its exact animation occurrence.";
		}
		else
		{
			VALTAN_PRODUCT_EFFECT_CUE_VIEW PlaybackCue = *pProductSource->pCue;
			PlaybackCue.strEffectAssetId = Row.strEffectAssetId;
			VALTAN_PRODUCT_PREVIEW Preview;
			const VALTAN_PATTERN_PREVIEW_PATH eProductPath = "VALTAN_DASH_CHARGE" == Pattern.strPatternId
																 ? m_eValtanDashAuthoringTimelinePath
																 : VALTAN_PATTERN_PREVIEW_PATH::NORMAL;

			if (Pattern.bAuthoringMasterManaged && Build_ValtanProductPreview(
													   Pattern,
													   eProductPath,
													   *pProductSource->pClip,
													   PlaybackCue,
													   Preview,
													   ProductPlaybackError))
			{
				ProductPlaybackPreview = std::move(Preview);
			}
			else if (!Pattern.bAuthoringMasterManaged)
			{
				const VALTAN_STAGE_VIEW& OwnerStage = *pProductSource->pStage;
				const VALTAN_CLIP_OCCURRENCE_VIEW& OwnerClip = *pProductSource->pClip;
				const VALTAN_PRODUCT_EFFECT_CUE_VIEW& SourceCue = *pProductSource->pCue;
				const bool_t bExactEffectIdentity = SourceCue.strEffectAssetId == Row.strEffectAssetId ||
													SourceCue.strV1EffectAssetId == Row.strEffectAssetId;

				if (!bExactEffectIdentity || SourceCue.strPatternId != Pattern.strPatternId ||
					SourceCue.strStageId != OwnerStage.strStageId || SourceCue.strActionId != OwnerStage.strActionId ||
					SourceCue.strClipOccurrenceId != OwnerClip.strClipOccurrenceId ||
					OwnerStage.iDurationMs != SourceCue.iStageDurationMs || OwnerClip.strClipOccurrenceId.empty() ||
					OwnerClip.strClipName.empty() || 0u == SourceCue.iStageDurationMs)
				{
					ProductPlaybackError = "Product cue no longer owns one exact stage-local occurrence.";
				}
				else
				{
					Preview.Clip = OwnerClip;
					Preview.Cue = std::move(PlaybackCue);
					VALTAN_CLIP_OCCURRENCE_VIEW TimelineClip = OwnerClip;
					TimelineClip.iAuthoringWallMs = Preview.Cue.iStageDurationMs;
					Preview.TimelineClips = {std::move(TimelineClip)};
					Preview.iTimelineDurationMs = Preview.Cue.iStageDurationMs;
					ProductPlaybackPreview = std::move(Preview);
				}
			}
		}
	}

	if (bCombatObjectPlaybackOwner)
	{
		const VALTAN_PATTERN_PREVIEW_PATH eReferencePath = "VALTAN_DASH_CHARGE" == Pattern.strPatternId
															   ? m_eValtanDashAuthoringTimelinePath
															   : VALTAN_PATTERN_PREVIEW_PATH::NORMAL;

		bReferenceTimelineReady = Build_ValtanAuthoringTimeline(
			Pattern,
			eReferencePath,
			ReferenceTimeline,
			iReferenceTimelineDurationMs,
			ReferenceTimelineError);

		if (bReferenceTimelineReady)
		{
			// 판단 1. 제품 타임라인을 직접 쓰지 않는 미리보기에서는 해당 단계에 도달할 때까지 앞 단계의 길이를 합친다. 단계 내부 시각을 패턴 전체의 시작 시각으로 오인하지 않게 한다.
			for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
			{
				if (&Stage == pNonProductStage)
				{
					break;
				}

				iReferenceEffectStartMs += Stage.iDurationMs;
			}
		}
	}

	bHasExactPlaybackOwner =
		ProductPlaybackPreview.has_value() || nullptr != pStageClockSource || bReferenceTimelineReady;
}

void CEffect_Tool::Select_ValtanRuntimeRow(const VALTAN_PATTERN_VIEW& Pattern, const RUNTIME_VALTAN_EFFECT_ROW& Row)
{
	VALTAN_PATTERN_EFFECT_SELECTION Selection;
	Selection.eKind = VALTAN_PATTERN_EFFECT_SELECTION_KIND::PRODUCT_CUE_LINK;
	Selection.strPatternId = Pattern.strPatternId;
	Selection.strEffectAssetId = Row.strEffectAssetId;
	Selection.bV1Alias = Row.bV1Alias;

	// 판단 1. Selection.CueIds에 넣을 값은 Row.ProductSources의 각 항목에서 가져온다.
	for (const RUNTIME_VALTAN_PRODUCT_SOURCE& Source : Row.ProductSources)
	{
		Selection.CueIds.push_back(Source.pCue->strBindingId);
	}

	ranges::sort(Selection.CueIds);

	const auto UniqueEnd = ranges::unique(Selection.CueIds).begin();
	Selection.CueIds.erase(UniqueEnd, Selection.CueIds.end());
	m_strSelectedValtanPatternId = Pattern.strPatternId;
	Select_SharedCompletePlayPattern(m_strSelectedValtanPatternId);
	m_SelectedValtanPatternEffect = std::move(Selection);
}

void CEffect_Tool::Select_ValtanSource(const VALTAN_PATTERN_VIEW& Pattern)
{
	m_strSelectedValtanPatternId = Pattern.strPatternId;
	Select_SharedCompletePlayPattern(Pattern.strPatternId);
	m_SelectedValtanPatternEffect.reset();
}

void CEffect_Tool::Open_ValtanRestoreSource(
	const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY* Source, const VALTAN_PATTERN_VIEW& Pattern, bool_t Play)
{
	string ExactStatus;
	const auto* ExactPath = Resolve_DirectAuthoredEditablePath(Source->strEffectAssetId, ExactStatus);

	if (!ExactPath)
	{
		m_Preview.strStatus = std::move(ExactStatus);
		return;
	}

	Select_ValtanSource(Pattern);

	if (Play)
	{
		Try_PlayValtanStandaloneEffect(*ExactPath, Source->strEffectAssetId);
	}
	else
	{
		Try_OpenValtanStandaloneEffect(*ExactPath, Source->strEffectAssetId);
	}
}

void CEffect_Tool::Render_ValtanPatternNode(
	const VALTAN_PATTERN_VIEW& Pattern, const char_t* pGroupLabel, const string& strSearch)
{
	if (!Is_ValtanAllEffectsPattern(Pattern) || !Matches_ValtanPatternSearch(Pattern, strSearch))
	{
		return;
	}

	const VALTAN_PATTERN_AUTHORING_EFFECT_BINDING* pBinding = Find_ValtanPatternAuthoringEffect(Pattern.strPatternId);
	const bool_t bSelected = m_strSelectedValtanPatternId == Pattern.strPatternId;
	const bool_t bActiveDraft =
		nullptr != pBinding && m_ActiveDocument.has_value() &&
		m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
		m_ActiveDocument->strEffectAssetId == pBinding->strEffectAssetId &&
		m_eActiveDocumentPreviewIntent == EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT &&
		m_strActiveValtanPatternDraftId == Pattern.strPatternId;
	string Label = Pattern.strDisplayName.empty() ? Pattern.strPatternId : Pattern.strDisplayName;

	if (nullptr != pBinding)
	{
		Label += " *";
	}

	ImGui::PushID(Pattern.strPatternId.c_str());

	if (!strSearch.empty() || (m_AllEffectsView.bRevealCreatedEffect && bSelected))
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	const ImGuiTreeNodeFlags PatternFlags =
		ImGuiTreeNodeFlags_OpenOnArrow | (bSelected ? ImGuiTreeNodeFlags_Selected : 0);
	const bool_t bPatternOpen = ImGui::TreeNodeEx(Label.c_str(), PatternFlags);

	// 판단 1. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 m_strSelectedValtanPatternId에 Pattern.strPatternId 값을
	// 저장한다.
	if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
	{
		if (m_strSelectedValtanPatternId != Pattern.strPatternId)
		{
			m_SelectedValtanPatternEffect.reset();
			m_strEffectEditorOpenErrorId.clear();
			m_strEffectEditorOpenError.clear();
		}

		m_strSelectedValtanPatternId = Pattern.strPatternId;
		Select_SharedCompletePlayPattern(m_strSelectedValtanPatternId);
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s\n%s", Pattern.strPatternId.c_str(), pGroupLabel);
	}

	// 저장된 Product, V2 binding, 원본 clip 및 cinematic 연결을 각각 정확한 owner로 연다.
	// 재생 준비 실패와 문서 열기 실패는 분리하며 없는 원본을 합성해서 대신 열지 않는다.

	// CEffect_Tool::Render_ValtanPatternNode의 LinkedSources에서 pStage, pCue를 함께 보관한다.

	vector<LINKED_EDITOR_SOURCE> LinkedSources;
	bool_t bLinkedSourcesReady = false;

	// 접힌 Pattern은 명령이나 tooltip이 필요할 때만 연결 목록을 만든다.
	// 현재 render의 포인터만 차용하므로 Refresh 이후의 오래된 문서를 캐시하지 않는다.

	if (bPatternOpen)
	{
		Collect_LinkedValtanSources(pBinding, LinkedSources, bLinkedSourcesReady, Pattern);
	}

	ImGui::SameLine();
	bool_t bEditorOpenAttempted = false;

	// 판단 3. ‘Open Editor’에 선택 입력이 들어온 프레임에만 Collect_LinkedValtanSources을 호출한다.
	if (ImGui::SmallButton("Open Editor##LinkedPattern"))
	{
		Collect_LinkedValtanSources(pBinding, LinkedSources, bLinkedSourcesReady, Pattern);

		if (LinkedSources.size() == 1u)
		{
			Open_LinkedValtanSource(Pattern, LinkedSources.front());
			bEditorOpenAttempted = true;
		}
		else if (!LinkedSources.empty())
		{
			ImGui::OpenPopup("Linked Effects");
		}
		else
		{
			m_AllEffectsView.bNewEffectValtanOwner = true;
			m_AllEffectsView.iNewEffectCategory = 1;
			m_AllEffectsView.strNewEffectPatternId = Pattern.strPatternId;
			m_AllEffectsView.NewManualEffectName[0] = '\0';
			m_strEffectEditorOpenError =
				"This Pattern has no saved Effect source. Create an empty Effect in this folder.";
			m_AllEffectsView.bOpenNewEffectModal = true;
		}
	}

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		Collect_LinkedValtanSources(pBinding, LinkedSources, bLinkedSourcesReady, Pattern);
		ImGui::SetTooltip(
			"%s",
			LinkedSources.size() == 1u           ? LinkedSources.front().strEffectAssetId.c_str()
			: LinkedSources.empty() && !pBinding ? "No saved source. Open the Create Effect dialog for this Pattern."
												 : "Choose a linked saved Effect.");
	}

	if (ImGui::BeginPopup("Linked Effects"))
	{
		Collect_LinkedValtanSources(pBinding, LinkedSources, bLinkedSourcesReady, Pattern);

		for (size_t iSource = 0; iSource < LinkedSources.size(); ++iSource)
		{
			const auto& Source = LinkedSources[iSource];
			ImGui::PushID(static_cast<int>(iSource));

			const auto Name = CValtanPatternTree::Describe_EffectResource(
				m_ValtanPatternTree,
				Source.strEffectAssetId,
				{},
				m_ValtanFullRestoreSourceClips);
			const auto SavedLabel = m_ValtanEffectAuthoringLabels.find(Source.strEffectAssetId);
			const string MenuLabel =
				(SavedLabel != m_ValtanEffectAuthoringLabels.end() ? SavedLabel->second.strDisplayName : Name) +
				(Source.pStage ? " / " + Source.pStage->strStageId : string{});

			if (ImGui::MenuItem(MenuLabel.c_str()))
			{
				Open_LinkedValtanSource(Pattern, Source);
				bEditorOpenAttempted = true;
			}

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", Source.strEffectAssetId.c_str());
			}

			ImGui::PopID();

			if (bEditorOpenAttempted)
			{
				break;
			}
		}

		ImGui::EndPopup();
	}

	if (bEditorOpenAttempted)
	{
		// 문서 open이 목록 refresh를 수행할 수 있으므로 이 프레임의 원본 포인터를 다시 사용하지 않는다.
		if (bPatternOpen)
		{
			ImGui::TreePop();
		}

		ImGui::PopID();
		return;
	}

	string ServerPlayReason;
	const bool_t bCanPlayServer = Can_PlayValtanServerPattern(Pattern, ServerPlayReason);
	ImGui::SameLine();
	ImGui::BeginDisabled(!bCanPlayServer);

	if (ImGui::SmallButton("Complete Play"))
	{
		if (m_strSelectedValtanPatternId != Pattern.strPatternId)
		{
			m_SelectedValtanPatternEffect.reset();
		}

		m_strSelectedValtanPatternId = Pattern.strPatternId;
		Select_SharedCompletePlayPattern(m_strSelectedValtanPatternId);
		Try_PlayValtanServerPattern(Pattern);
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"%s",
			bCanPlayServer ? "Run this complete Pattern through the Valtan Arena Server fixed-tick path."
						   : ServerPlayReason.c_str());
	}

	Render_ValtanEditorOpenError(Pattern.strPatternId);

	if (!bPatternOpen)
	{
		ImGui::PopID();
		return;
	}

	const bool_t bSourceCinematic = Pattern.strPatternId == "VALTAN_ENTRANCE_CINEMATIC" ||
									Pattern.strPatternId == "VALTAN_TRASH" ||
									Pattern.strPatternId == "VALTAN_GHOST_DEATH_AUDITION";

	// RUNTIME_VALTAN_EFFECT_ROW가 ProductSources의 원소로 보관한다. 한 원소에는 pStage, pClip 값이 함께 들어간다.

	// CEffect_Tool::Render_ValtanPatternNode의 RuntimeRows에서 strEffectAssetId, Path를 함께 보관한다.

	vector<RUNTIME_VALTAN_EFFECT_ROW> RuntimeRows;
	unordered_map<string, size_t> RuntimeRowIndices;

	// 판단 4. Row.ProductSources에 넣을 값은 Pattern.Stages의 각 항목에서 가져온다.
	for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
	{
		// 판단 4-1. Row.ProductSources에 넣을 값은 Stage.ProductCues의 각 항목에서 가져온다.
		for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Stage.ProductCues)
		{
			const VALTAN_CLIP_OCCURRENCE_VIEW* pOwnerClip = nullptr;

			if (!Cue.bUsesStageClock)
			{
				const auto OwnerClip = ranges::find(
					Stage.ClipOccurrences,
					Cue.strClipOccurrenceId,
					&VALTAN_CLIP_OCCURRENCE_VIEW::strClipOccurrenceId);

				if (OwnerClip != Stage.ClipOccurrences.end())
				{
					pOwnerClip = &*OwnerClip;
				}
			}

			RUNTIME_VALTAN_EFFECT_ROW& Row =
				Resolve_ValtanRuntimeRow(RuntimeRows, RuntimeRowIndices, Cue.strEffectAssetId);

			Row.ProductSources.push_back({&Stage, pOwnerClip, &Cue});

			if (!Cue.strV1EffectAssetId.empty())
			{
				RUNTIME_VALTAN_EFFECT_ROW& V1Row =
					Resolve_ValtanRuntimeRow(RuntimeRows, RuntimeRowIndices, Cue.strV1EffectAssetId);

				V1Row.ProductSources.push_back({&Stage, pOwnerClip, &Cue});
				V1Row.bV1Alias = true;
			}
		}

		for (const VALTAN_STAGE_EFFECT_VIEW& Effect : Stage.Effects)
		{
			RUNTIME_VALTAN_EFFECT_ROW& Row =
				Resolve_ValtanRuntimeRow(RuntimeRows, RuntimeRowIndices, Effect.strEffectAssetId);

			if (Row.Path.empty() && !Effect.DocumentPath.empty())
			{
				Row.Path = Effect.DocumentPath;
			}

			Append_UniqueValtanStage(Row.ReferenceStages, Stage);
		}

		for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Effect : Stage.CombatObjectEffects)
		{
			RUNTIME_VALTAN_EFFECT_ROW& Row =
				Resolve_ValtanRuntimeRow(RuntimeRows, RuntimeRowIndices, Effect.strEffectAssetId);

			Append_UniqueValtanStage(Row.CombatObjectStages, Stage);
		}
	}

	for (RUNTIME_VALTAN_EFFECT_ROW& Row : RuntimeRows)
	{
		const auto Editable = m_DirectAuthoredEditableEntries.find(Row.strEffectAssetId);

		// 판단 5. Editable가 m_DirectAuthoredEditableEntries의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (Editable != m_DirectAuthoredEditableEntries.end())
		{
			Row.Path = Editable->second.Path;
		}
	}

	/* The independent library and the pattern projection answer different
	   questions.  Keep the same canonical document in both places when needed:
	   the root row is the direct editing entry, while this row proves that the
	   selected Server pattern actually consumes it. */
	{
		auto output = RuntimeRows.begin();

		for (auto iter = RuntimeRows.begin(); iter != RuntimeRows.end(); ++iter)
		{
			const auto& Row = *iter;

			// 판단 6. Row.ProductSources에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
			if (Row.ProductSources.empty() && Row.CombatObjectStages.empty())
			{
				continue;
			}

			if (output != iter)
			{
				*output = std::move(*iter);
			}

			++output;
		}

		RuntimeRows.erase(output, RuntimeRows.end());
	}

	if (bPatternOpen)
	{
		Render_ValtanExactAuthoredSourceSection(strSearch, Pattern.strPatternId);

		for (const auto& Source : LinkedSources)
		{
			string CreationPattern;

			// 판단 7. RuntimeRows의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (Source.eKind == EDITOR_SOURCE_KIND::PRODUCT || Source.eKind == EDITOR_SOURCE_KIND::DRAFT ||
				m_ValtanFullRestoreSourceClips.contains(Source.strEffectAssetId) ||
				Try_GetValtanCreationPattern(Source.strEffectAssetId, CreationPattern) ||
				(ranges::find(RuntimeRows, Source.strEffectAssetId, &RUNTIME_VALTAN_EFFECT_ROW::strEffectAssetId) !=
				 RuntimeRows.end()))
			{
				continue;
			}

			const auto SavedLabel = m_ValtanEffectAuthoringLabels.find(Source.strEffectAssetId);
			const string Name = Source.eKind == EDITOR_SOURCE_KIND::CINEMATIC       ? "Complete cinematic"
								: SavedLabel != m_ValtanEffectAuthoringLabels.end() ? SavedLabel->second.strDisplayName
																					: Source.strEffectAssetId;

			ImGui::PushID(Source.strEffectAssetId.c_str());
			ImGui::TextUnformatted(Name.c_str());
			ImGui::SameLine();

			if (ImGui::SmallButton("Open Editor"))
			{
				Open_LinkedValtanSource(Pattern, Source);
				ImGui::PopID();
				ImGui::TreePop();
				ImGui::PopID();
				return;
			}

			ImGui::PopID();
		}

		if (LinkedSources.empty() && !pBinding)
		{
			ImGui::TextDisabled("This pattern currently has no saved Effect cue or combat-object visual.");
		}

		for (const RUNTIME_VALTAN_EFFECT_ROW& Row : RuntimeRows)
		{
			vector<const VALTAN_STAGE_VIEW*> NonProductStages = Row.ReferenceStages;

			for (const VALTAN_STAGE_VIEW* pStage : Row.CombatObjectStages)
			{
				if (std::find(NonProductStages.begin(), NonProductStages.end(), pStage) == NonProductStages.end())
				{
					NonProductStages.push_back(pStage);
				}
			}

			const RUNTIME_VALTAN_PRODUCT_SOURCE* pProductSource =
				1u == Row.ProductSources.size() ? &Row.ProductSources.front() : nullptr;
			const RUNTIME_VALTAN_PRODUCT_SOURCE* pStageClockSource =
				nullptr != pProductSource && pProductSource->pCue->bUsesStageClock ? pProductSource : nullptr;
			optional<VALTAN_PRODUCT_PREVIEW> ProductPlaybackPreview;
			string ProductPlaybackError;
			const VALTAN_STAGE_VIEW* pNonProductStage =
				Row.ProductSources.empty() && 1u == NonProductStages.size() ? NonProductStages.front() : nullptr;
			const bool_t bCombatObjectPlaybackOwner =
				nullptr != pNonProductStage &&
				std::find(Row.CombatObjectStages.begin(), Row.CombatObjectStages.end(), pNonProductStage) !=
					Row.CombatObjectStages.end();
			vector<VALTAN_CLIP_OCCURRENCE_VIEW> ReferenceTimeline;
			uint32_t iReferenceTimelineDurationMs = 0u;
			uint32_t iReferenceEffectStartMs = 0u;
			string ReferenceTimelineError;
			bool_t bReferenceTimelineReady = false;
			const bool_t bAmbiguousOccurrence = 1u < Row.ProductSources.size() ||
												(!Row.ProductSources.empty() && !NonProductStages.empty()) ||
												(Row.ProductSources.empty() && 1u < NonProductStages.size());
			bool_t bHasExactPlaybackOwner = false;
			bool_t bPlaybackMetadataReady = false;

			// 접힌 Effect 행은 이름과 편집 버튼만 필요하다. 재생 가능 여부와 timeline 사본은
			// 행을 펼치거나 Open Editor를 누른 현재 frame에만 검증하고 기존 실패 사유를 보존한다.
			const VALTAN_PLAYBACK_METADATA EnsurePlaybackMetadataState{
				pProductSource,
				pStageClockSource,
				ProductPlaybackPreview,
				ProductPlaybackError,
				pNonProductStage,
				bCombatObjectPlaybackOwner,
				ReferenceTimeline,
				iReferenceTimelineDurationMs,
				iReferenceEffectStartMs,
				ReferenceTimelineError,
				bReferenceTimelineReady,
				bHasExactPlaybackOwner,
				bPlaybackMetadataReady,
				Row,
				Pattern};

			const bool_t bActive = m_ActiveDocument.has_value() &&
								   m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
								   m_ActiveDocument->strEffectAssetId == Row.strEffectAssetId;
			const auto ObservedCache = m_ValtanUnifiedEffectCaches.find(Row.strEffectAssetId);
			const bool_t bKnownInvalid = ObservedCache != m_ValtanUnifiedEffectCaches.end() &&
										 ObservedCache->second.bObserved && !ObservedCache->second.bValid;
			const bool_t bKnownNonDrawable = ObservedCache != m_ValtanUnifiedEffectCaches.end() &&
											 ObservedCache->second.bObserved && ObservedCache->second.bValid &&
											 !ObservedCache->second.bDrawable;
			const string RuntimeLabel = CValtanPatternTree::Describe_EffectResource(
				m_ValtanPatternTree,
				Row.strEffectAssetId,
				{},
				m_ValtanFullRestoreSourceClips);
			const bool_t bRuntimeRowSelected =
				m_SelectedValtanPatternEffect.has_value() &&
				m_SelectedValtanPatternEffect->eKind == VALTAN_PATTERN_EFFECT_SELECTION_KIND::PRODUCT_CUE_LINK &&
				m_SelectedValtanPatternEffect->strPatternId == Pattern.strPatternId &&
				m_SelectedValtanPatternEffect->strEffectAssetId == Row.strEffectAssetId;

			ImGui::PushID(Row.strEffectAssetId.c_str());

			const bool_t bRuntimeOpen = ImGui::TreeNodeEx(
				RuntimeLabel.c_str(),
				ImGuiTreeNodeFlags_OpenOnArrow | (bRuntimeRowSelected || bActive ? ImGuiTreeNodeFlags_Selected : 0));

			if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
			{
				Select_ValtanRuntimeRow(Pattern, Row);
			}

			ImGui::SameLine();
			ImGui::BeginDisabled(bActive || Row.Path.empty());

			if (ImGui::SmallButton("Open Editor"))
			{
				Prepare_ValtanPlaybackMetadata(EnsurePlaybackMetadataState);
				Select_ValtanRuntimeRow(Pattern, Row);
				m_strDocumentStatus.clear();
				m_Preview.strStatus.clear();
				bool_t bOpened = false;

				if (ProductPlaybackPreview.has_value())
				{
					bOpened = Try_OpenValtanAuthoredEffect(Row.Path, Row.strEffectAssetId, *ProductPlaybackPreview);
				}
				else if (nullptr != pStageClockSource)
				{
					bOpened = Try_OpenValtanStandaloneEffect(Row.Path, Row.strEffectAssetId);
				}
				else if (bReferenceTimelineReady)
				{
					bOpened = Try_OpenValtanSavedReferenceEffect(
						Row.Path,
						Row.strEffectAssetId,
						ReferenceTimeline,
						iReferenceTimelineDurationMs,
						false,
						iReferenceEffectStartMs);
				}
				else
				{
					bOpened = Try_OpenValtanStandaloneEffect(Row.Path, Row.strEffectAssetId);

					const string PreviewError =
						!ProductPlaybackError.empty() ? ProductPlaybackError : ReferenceTimelineError;

					if (bOpened && !PreviewError.empty() && m_Sequencer.pSequencer)
					{
						m_Sequencer.pSequencer->Set_EffectTimelineSourceError(
							{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Row.strEffectAssetId},
							PreviewError);
					}
					else if (
						!bOpened && !PreviewError.empty() && m_PendingDocumentLoad &&
						m_PendingDocumentLoad->Path == Row.Path &&
						m_PendingDocumentLoad->strSelectionId == Row.strEffectAssetId)
					{
						m_PendingDocumentLoad->strPreviewSourceError = PreviewError;
						m_PendingDocumentLoad->strValtanPatternId = Pattern.strPatternId;
					}
				}

				Record_ValtanEditorOpen(Pattern.strPatternId + "/" + Row.strEffectAssetId, bOpened);
			}

			ImGui::EndDisabled();
			Render_ValtanEditorOpenError(Pattern.strPatternId + "/" + Row.strEffectAssetId);

			if (bRuntimeOpen)
			{
				Prepare_ValtanPlaybackMetadata(EnsurePlaybackMetadataState);
				ImGui::TextWrapped("Effect: %s", Row.strEffectAssetId.c_str());

				for (const RUNTIME_VALTAN_PRODUCT_SOURCE& Source : Row.ProductSources)
				{
					if (Source.pCue->bUsesStageClock)
					{
						ImGui::TextDisabled(
							"Stage %s | Server stage clock +%u ms | Cue %s | no body-animation owner",
							Source.pStage->strStageId.c_str(),
							Source.pCue->iStageOffsetMs,
							Source.pCue->strOccurrenceId.c_str());
					}
					else
					{
						ImGui::TextDisabled(
							"Stage %s | Clip %s | Cue %s",
							Source.pStage->strStageId.c_str(),
							nullptr == Source.pClip ? "(missing)" : Source.pClip->strClipName.c_str(),
							Source.pCue->strOccurrenceId.c_str());
					}
				}

				if (!Row.CombatObjectStages.empty())
				{
					ImGui::TextDisabled(
						"Server combat-object visual | %zu owner stage(s)",
						Row.CombatObjectStages.size());
				}

				if (bAmbiguousOccurrence)
				{
					ImGui::TextDisabled(
						"Multiple runtime owners exist; Open Editor is available, but local Play requires one exact occurrence.");
				}
				else if (nullptr != pProductSource && !ProductPlaybackPreview.has_value())
				{
					ImGui::TextWrapped("Joined animation unavailable: %s", ProductPlaybackError.c_str());
				}
				else if (bCombatObjectPlaybackOwner && !bReferenceTimelineReady)
				{
					ImGui::TextWrapped("Owner animation unavailable: %s", ReferenceTimelineError.c_str());
				}

				ImGui::TextWrapped("Path: %s", Row.Path.empty() ? "(unavailable)" : Row.Path.generic_string().c_str());

				ImGui::BeginDisabled(
					Row.Path.empty() || !bHasExactPlaybackOwner || bAmbiguousOccurrence || bKnownInvalid ||
					bKnownNonDrawable);

				const char_t* pRuntimePlayLabel =
					nullptr != pStageClockSource ? "Play Effect" : "Play Effect + Animation";

				if (ImGui::SmallButton(pRuntimePlayLabel))
				{
					Select_ValtanRuntimeRow(Pattern, Row);

					if (ProductPlaybackPreview.has_value())
					{
						Try_PlayValtanSavedUnifiedEffect(Row.Path, Row.strEffectAssetId, *ProductPlaybackPreview);
					}
					else if (nullptr != pStageClockSource)
					{
						Try_PlayValtanStandaloneEffect(Row.Path, Row.strEffectAssetId);
					}
					else if (bReferenceTimelineReady)
					{
						Try_OpenValtanSavedReferenceEffect(
							Row.Path,
							Row.strEffectAssetId,
							ReferenceTimeline,
							iReferenceTimelineDurationMs,
							true,
							iReferenceEffectStartMs);
					}
				}

				ImGui::EndDisabled();

				const auto RefreshedCache = m_ValtanUnifiedEffectCaches.find(Row.strEffectAssetId);

				if (RefreshedCache != m_ValtanUnifiedEffectCaches.end() && RefreshedCache->second.bObserved &&
					!RefreshedCache->second.bValid && !RefreshedCache->second.strStatus.empty())
				{
					ImGui::TextWrapped("Last validation: %s", RefreshedCache->second.strStatus.c_str());
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		}

		// 원본 clip 확인은 별도 접힌 정보로 두고 기본 Pattern 목록은 Effect 선택에 집중한다.
		if (ImGui::TreeNode("Source resources"))
		{
			vector<const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY*> FullRestoreSources;

			for (const auto& Source : m_ValtanExactAuthoredSources)
			{
				if (CValtanPatternTree::Matches_FullRestoreSource(
						Pattern,
						Source.strEffectAssetId,
						m_ValtanFullRestoreSourceClips))
				{
					FullRestoreSources.push_back(&Source);
				}
			}

			vector<pair<string, const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY*>> LabeledSources;
			LabeledSources.reserve(FullRestoreSources.size());

			for (const auto* Source : FullRestoreSources)
			{
				LabeledSources.emplace_back(
					CValtanPatternTree::Describe_EffectResource(
						m_ValtanPatternTree,
						Source->strEffectAssetId,
						{},
						m_ValtanFullRestoreSourceClips),
					Source);
			}

			ranges::sort(LabeledSources, {}, &pair<string, const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY*>::first);
			FullRestoreSources.clear();

			for (const auto& Entry : LabeledSources)
			{
				FullRestoreSources.push_back(Entry.second);
			}

			if (FullRestoreSources.empty())
			{
				ImGui::TextDisabled(
					bSourceCinematic
						? "Original cinematic effects are saved in the World Sequence and replayed by Complete Play."
						: "No saved Full Restore matching this pattern's animation clips.");
			}

			for (const auto* Source : FullRestoreSources)
			{
				ImGui::PushID("FullRestore");
				ImGui::PushID(Source->strEffectAssetId.c_str());

				const bool_t Active = m_ActiveDocument.has_value() &&
									  m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
									  m_ActiveDocument->strEffectAssetId == Source->strEffectAssetId;
				const auto& SourceClips = m_ValtanFullRestoreSourceClips.at(Source->strEffectAssetId);
				const string Label = CValtanPatternTree::Describe_EffectResource(
					m_ValtanPatternTree,
					Source->strEffectAssetId,
					{},
					m_ValtanFullRestoreSourceClips);
				const bool_t Open = ImGui::TreeNodeEx(
					Label.c_str(),
					ImGuiTreeNodeFlags_OpenOnArrow | (Active ? ImGuiTreeNodeFlags_Selected : 0));

				if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
				{
					Select_ValtanSource(Pattern);
				}

				if (Open)
				{
					ImGui::TextWrapped("Effect: %s", Source->strEffectAssetId.c_str());
					ImGui::TextWrapped("Path: %s", Source->Path.generic_string().c_str());

					for (const auto& Clip : SourceClips)
					{
						ImGui::PushID(Clip.strClipOccurrenceId.c_str());
						ImGui::TextWrapped(
							"Source animation: %s | clip %u ms | preview %u ms",
							Clip.strClipName.c_str(),
							Clip.iPlayMs,
							Clip.iAuthoringWallMs);
						string EditableStatus;
						const auto* EditablePath =
							Observe_DirectAuthoredEditablePath(Source->strEffectAssetId, EditableStatus);

						ImGui::BeginDisabled(!EditablePath);

						if (ImGui::SmallButton("Open Editor"))
						{
							Open_ValtanRestoreSource(Source, Pattern, false);
						}

						ImGui::SameLine();

						if (ImGui::SmallButton("Play Effect + Animation"))
						{
							Open_ValtanRestoreSource(Source, Pattern, true);
						}

						ImGui::EndDisabled();

						if (!EditablePath)
						{
							ImGui::TextWrapped("%s", EditableStatus.c_str());
						}

						ImGui::PopID();
					}

					ImGui::TreePop();
				}

				ImGui::PopID();
				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		// 판단 8. pBinding의 참조를 얻은 경우에만 멤버 strEffectAssetId에 접근한다.
		if (nullptr != pBinding)
		{
			ImGui::SeparatorText("Saved Effect");

			const std::filesystem::path DraftPath =
				CValtanPatternAuthoringEffectDocument::Resolve_AuthoringPath(*pBinding);
			const bool_t bDraftSelected =
				m_SelectedValtanPatternEffect.has_value() &&
				m_SelectedValtanPatternEffect->eKind == VALTAN_PATTERN_EFFECT_SELECTION_KIND::DRAFT_ATTACHED &&
				m_SelectedValtanPatternEffect->strPatternId == Pattern.strPatternId &&
				m_SelectedValtanPatternEffect->strEffectAssetId == pBinding->strEffectAssetId;

			if (ImGui::Selectable(pBinding->strEffectAssetId.c_str(), bDraftSelected))
			{
				VALTAN_PATTERN_EFFECT_SELECTION Selection;
				Selection.eKind = VALTAN_PATTERN_EFFECT_SELECTION_KIND::DRAFT_ATTACHED;
				Selection.strPatternId = Pattern.strPatternId;
				Selection.strEffectAssetId = pBinding->strEffectAssetId;
				m_strSelectedValtanPatternId = Pattern.strPatternId;
				Select_SharedCompletePlayPattern(m_strSelectedValtanPatternId);
				m_SelectedValtanPatternEffect = std::move(Selection);
			}

			ImGui::BeginDisabled(DraftPath.empty() || bActiveDraft);

			// 판단 8-1. ‘Open Editor’에 선택 입력이 들어온 프레임에만 Selection.strPatternId에 Pattern.strPatternId 값을 저장한다.
			if (ImGui::SmallButton("Open Editor"))
			{
				VALTAN_PATTERN_EFFECT_SELECTION Selection;
				Selection.eKind = VALTAN_PATTERN_EFFECT_SELECTION_KIND::DRAFT_ATTACHED;
				Selection.strPatternId = Pattern.strPatternId;
				Selection.strEffectAssetId = pBinding->strEffectAssetId;
				m_SelectedValtanPatternEffect = std::move(Selection);
				Try_OpenValtanPatternDraftEffect(DraftPath, pBinding->strEffectAssetId, Pattern, false);
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(DraftPath.empty());

			if (ImGui::SmallButton("Local Effect + Pattern Preview"))
			{
				VALTAN_PATTERN_EFFECT_SELECTION Selection;
				Selection.eKind = VALTAN_PATTERN_EFFECT_SELECTION_KIND::DRAFT_ATTACHED;
				Selection.strPatternId = Pattern.strPatternId;
				Selection.strEffectAssetId = pBinding->strEffectAssetId;
				m_SelectedValtanPatternEffect = std::move(Selection);
				Try_OpenValtanPatternDraftEffect(DraftPath, pBinding->strEffectAssetId, Pattern, true);
			}

			ImGui::EndDisabled();
		}

		if (ImGui::TreeNode("Animation details"))
		{

			for (const auto& Stage : Pattern.Stages)
			{
				ImGui::PushID(Stage.strStageId.c_str());

				const string StageLabel = Stage.strStageId + " | " + std::to_string(Stage.iDurationMs) + " ms";

				if (ImGui::TreeNode(StageLabel.c_str()))
				{
					for (const auto& Clip : Stage.ClipOccurrences)
					{
						ImGui::PushID(Clip.strClipOccurrenceId.c_str());
						ImGui::TextWrapped(
							"%s | source %u ms | play %u ms | rate %.3f",
							Clip.strClipName.c_str(),
							Clip.iSourceStartMs,
							Clip.iPlayMs,
							Clip.fPlayRate);

						if (ImGui::SmallButton("Animation Play"))
						{
							Play_ValtanStageSequence({Clip});
						}

						ImGui::PopID();
					}

					ImGui::TreePop();
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

// 화면의 “Complete Play Owner” 항목의 입력 분기에서 Try_PlayValtanServerPattern를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ValtanIndependentEffectNode(
	const VALTAN_INDEPENDENT_EFFECT_VIEW& Effect, const string& strSearch)
{
	if (!Matches_ValtanIndependentEffectSearch(Effect, strSearch))
	{
		return;
	}

	const bool_t bActive = m_ActiveDocument.has_value() &&
						   m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
						   m_ActiveDocument->strEffectAssetId == Effect.strEffectAssetId;
	string Label = CValtanPatternTree::Describe_EffectResource(
		m_ValtanPatternTree,
		Effect.strEffectAssetId,
		Effect.strDisplayName,
		m_ValtanFullRestoreSourceClips);

	ImGui::PushID(Effect.strIndependentEffectId.c_str());

	if (!strSearch.empty())
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	const bool_t bOpen = ImGui::TreeNodeEx(
		Label.c_str(),
		ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
			(bActive ? ImGuiTreeNodeFlags_Selected : 0));

	if (!bOpen)
	{
		ImGui::PopID();
		return;
	}

	const VALTAN_PATTERN_VIEW* pOwnerPattern = Find_ValtanPattern(Effect.strOwnerPatternId);
	vector<VALTAN_CLIP_OCCURRENCE_VIEW> OwnerTimeline;
	uint32_t iOwnerTimelineDurationMs = 0u;
	string TimelineError;
	const bool_t bTimelineReady = nullptr != pOwnerPattern && Build_ValtanAuthoringTimeline(
																  *pOwnerPattern,
																  VALTAN_PATTERN_PREVIEW_PATH::NORMAL,
																  OwnerTimeline,
																  iOwnerTimelineDurationMs,
																  TimelineError);
	uint32_t iEffectStartMs = 0u;
	const VALTAN_STAGE_VIEW* pOwnerStage = nullptr;

	// 판단 1. pOwnerPattern의 참조를 얻은 경우에만 멤버 Stages에 접근한다.
	if (nullptr != pOwnerPattern)
	{
		for (const VALTAN_STAGE_VIEW& Stage : pOwnerPattern->Stages)
		{
			if (Stage.strStageId == Effect.strOwnerStageId)
			{
				pOwnerStage = &Stage;
				break;
			}

			iEffectStartMs += Stage.iDurationMs;
		}
	}

	const bool_t bOwnerStageFound = nullptr != pOwnerStage;

	if (nullptr != pOwnerPattern && !bOwnerStageFound)
	{
		TimelineError = "Independent Effect owner stage left its pattern.";
	}

	const bool_t bPatternStageOwner = "SERVER_PATTERN_STAGE" == Effect.strOwnership;
	const bool_t bCombatObjectOwner = "SERVER_COMBAT_OBJECT" == Effect.strOwnership;
	const VALTAN_COMBAT_OBJECT_EFFECT_VIEW* pCombatObjectLifecycle = nullptr;
	size_t iCombatObjectLifecycleMatches = 0u;

	if (bOwnerStageFound && bCombatObjectOwner)
	{
		for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Candidate : pOwnerStage->CombatObjectEffects)
		{
			if (Candidate.strCombatObjectArchetypeId == Effect.strCombatObjectArchetypeId &&
				Candidate.strClientVisualId == Effect.strClientVisualId &&
				Candidate.strEffectAssetId == Effect.strEffectAssetId)
			{
				pCombatObjectLifecycle = &Candidate;
				++iCombatObjectLifecycleMatches;
			}
		}

		if (1u != iCombatObjectLifecycleMatches)
		{
			TimelineError = "SERVER_COMBAT_OBJECT did not resolve one exact Product lifecycle.";
		}
	}

	const bool_t bLocalCombatObjectLifecycleReady =
		1u == iCombatObjectLifecycleMatches && nullptr != pCombatObjectLifecycle &&
		"ENTER" == pCombatObjectLifecycle->strTrigger &&
		("BOSS_RELATIVE" == pCombatObjectLifecycle->strVolleyPolicy ||
		 "ARENA_CENTER" == pCombatObjectLifecycle->strVolleyPolicy) &&
		"RADIAL" == pCombatObjectLifecycle->strVolleyLayout && 0u != pCombatObjectLifecycle->iSpawnValue &&
		0u != pCombatObjectLifecycle->iLifetimeMs;
	optional<VALTAN_PRODUCT_PREVIEW> PatternStagePreview;
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pStageClockCue = nullptr;

	if (bOwnerStageFound && bPatternStageOwner && Effect.bHasCueProjection && Effect.bUsesCueStageClock)
	{
		auto Cue = pOwnerStage->ProductCues.begin();

		for (; Cue != pOwnerStage->ProductCues.end(); ++Cue)
		{
			const auto& Candidate = *Cue;

			if (Candidate.strEffectAssetId == Effect.strEffectAssetId &&
				Candidate.strBindingId == Effect.strEffectCueBindingId && Candidate.bUsesStageClock &&
				Candidate.iStageOffsetMs == Effect.iCueStageOffsetMs)
			{
				break;
			}
		}

		if (Cue != pOwnerStage->ProductCues.end())
		{
			pStageClockCue = &*Cue;
		}
		else
		{
			TimelineError = "SERVER_PATTERN_STAGE stage-clock projection did not resolve one exact Product cue owner.";
		}
	}
	else if (bTimelineReady && bOwnerStageFound && bPatternStageOwner)
	{
		if (!Effect.bHasCueProjection || Effect.strEffectCueBindingId.empty() || Effect.strCueClipOccurrenceId.empty())
		{
			TimelineError = "SERVER_PATTERN_STAGE requires one validated cueProjection tuple.";
		}
		else
		{
			const VALTAN_CLIP_OCCURRENCE_VIEW* pProjectedClip = nullptr;
			const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pProjectedCue = nullptr;
			size_t iProjectionMatches = 0u;

			for (const VALTAN_STAGE_VIEW& Stage : pOwnerPattern->Stages)
			{
				// 판단 2. 이번 순회의 ID 기준은 Effect이다. Stage.strStageId 값이 다르면 이 항목을 건너뛴다.
				if (Stage.strStageId != Effect.strOwnerStageId)
				{
					continue;
				}

				for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : Stage.ClipOccurrences)
				{
					if (Clip.strClipOccurrenceId != Effect.strCueClipOccurrenceId ||
						Clip.strMappingBasis != Effect.strCueMappingBasis)
					{
						continue;
					}

					for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Clip.ProductCues)
					{
						if (Cue.strBindingId != Effect.strEffectCueBindingId ||
							Cue.strEffectAssetId != Effect.strEffectAssetId ||
							Cue.iSourceStartMs != Effect.iCueSourceStartMs ||
							Cue.bHasSourceEnd != Effect.bHasCueSourceEnd ||
							(Cue.bHasSourceEnd && Cue.iSourceEndMs != Effect.iCueSourceEndMs))
						{
							continue;
						}

						++iProjectionMatches;
						pProjectedClip = &Clip;
						pProjectedCue = &Cue;
					}
				}
			}

			if (1u != iProjectionMatches || nullptr == pProjectedClip || nullptr == pProjectedCue)
			{
				TimelineError = "SERVER_PATTERN_STAGE cueProjection did not resolve one exact Product cue owner.";
			}
			else
			{
				VALTAN_PRODUCT_PREVIEW Preview;

				if (Build_ValtanProductPreview(
						*pOwnerPattern,
						VALTAN_PATTERN_PREVIEW_PATH::NORMAL,
						*pProjectedClip,
						*pProjectedCue,
						Preview,
						TimelineError))
				{
					PatternStagePreview = std::move(Preview);
				}
			}
		}
	}
	else if (!bPatternStageOwner && !bCombatObjectOwner)
	{
		TimelineError = "Independent Effect ownership is unsupported.";
	}

	const bool_t bIndependentTimelineReady = bCombatObjectOwner
												 ? (bTimelineReady && bOwnerStageFound)
												 : (nullptr != pStageClockCue || PatternStagePreview.has_value());

	std::filesystem::path Path;
	const auto Editable = m_DirectAuthoredEditableEntries.find(Effect.strEffectAssetId);

	// 판단 3. Editable가 m_DirectAuthoredEditableEntries의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (Editable != m_DirectAuthoredEditableEntries.end())
	{
		Path = Editable->second.Path;
	}
	else
	{
		const string AuthoringPath =
			CValtanPatternAuthoringEffectDocument::Build_AuthoringPath(Effect.strEffectAssetId);

		if (!AuthoringPath.empty())
		{
			Path = CProjectDataRoot::Resolve(AuthoringPath);
		}
	}

	if (Path.empty())
	{
		Path.clear();
	}

	const auto ObservedCache = m_ValtanUnifiedEffectCaches.find(Effect.strEffectAssetId);
	const bool_t bKnownInvalid = ObservedCache != m_ValtanUnifiedEffectCaches.end() &&
								 ObservedCache->second.bObserved && !ObservedCache->second.bValid;
	const bool_t bKnownNonDrawable = ObservedCache != m_ValtanUnifiedEffectCaches.end() &&
									 ObservedCache->second.bObserved && ObservedCache->second.bValid &&
									 !ObservedCache->second.bDrawable;

	if (bOpen)
	{
		ImGui::TextDisabled(
			bLocalCombatObjectLifecycleReady
				? "Independent authoring view | Valtan IDLE stays paused while the exact combat-object presentation lifecycle is sampled; gameplay remains Server-owned"
				: "Independent authoring view | Product-owned animation is replayed when present; gameplay remains Server-owned");
		ImGui::TextDisabled(
			"Runtime owner: %s / %s | %s",
			Effect.strOwnerPatternId.c_str(),
			Effect.strOwnerStageId.c_str(),
			Effect.strOwnership.c_str());
		ImGui::TextWrapped("Path: %s", Path.empty() ? "(unavailable)" : Path.generic_string().c_str());

		/* The V1 document is the authoring reference. When the catalog overrides
		   the spawned Product presentation with a V2 group, say so here so nobody
		   edits this file expecting Server play to change. */
		if (bCombatObjectOwner && nullptr != pCombatObjectLifecycle &&
			!pCombatObjectLifecycle->strEffectV2GroupId.empty())
		{
			ImGui::TextColored(
				ImVec4(1.f, 0.8f, 0.3f, 1.f),
				"Product lane: EFFECT_V2_GROUP %s | Server play ignores this V1 document",
				pCombatObjectLifecycle->strEffectV2GroupId.c_str());
		}

		if (nullptr != pStageClockCue)
		{
			ImGui::TextDisabled(
				"Server stage clock +%u ms | Product owns no body animation for this cue | local Play starts the Effect immediately",
				pStageClockCue->iStageOffsetMs);
		}
		else if (!bIndependentTimelineReady)
		{
			ImGui::TextWrapped("Owner animation unavailable: %s", TimelineError.c_str());
		}
		else if (PatternStagePreview.has_value())
		{
			ImGui::TextDisabled(
				"Joined pattern timeline: %zu occurrences | %u ms | cue stage+%u ms",
				PatternStagePreview->TimelineClips.size(),
				PatternStagePreview->iTimelineDurationMs,
				PatternStagePreview->iOwningStageTimelineOffsetMs);
		}
		else if (bLocalCombatObjectLifecycleReady)
		{
			ImGui::TextDisabled(
				"Local lifecycle: Valtan IDLE | %u world roots | %s | yaw %.0f + n*%.0f deg | Server lifetime %u ms",
				pCombatObjectLifecycle->iSpawnValue,
				"ARENA_CENTER" == pCombatObjectLifecycle->strVolleyPolicy ? "arena-center origin, world yaw"
																		  : "boss origin, boss-relative yaw",
				pCombatObjectLifecycle->fVolleyStartAngleDegrees,
				pCombatObjectLifecycle->fVolleyAngleStepDegrees,
				pCombatObjectLifecycle->iLifetimeMs);
			ImGui::TextDisabled(
				"At authored presentation time the terminal hit/explode Effect is sampled; active roots keep their authored lifetime past the Server despawn, and boss animation and Product cues stay suppressed.");
		}
		else
		{
			ImGui::TextDisabled(
				"Owner animation timeline: %zu occurrences | %u ms | local Effect starts at owner stage +%u ms",
				OwnerTimeline.size(),
				iOwnerTimelineDurationMs,
				iEffectStartMs);
		}

		ImGui::BeginDisabled(Path.empty() || bActive);

		if (ImGui::SmallButton("Open Editor"))
		{
			if (bLocalCombatObjectLifecycleReady)
			{
				Try_OpenValtanStandaloneEffect(Path, Effect.strEffectAssetId);
			}
			else if (PatternStagePreview.has_value())
			{
				Try_OpenValtanAuthoredEffect(Path, Effect.strEffectAssetId, *PatternStagePreview);
			}
			else if (nullptr != pStageClockCue)
			{
				Try_OpenValtanStandaloneEffect(Path, Effect.strEffectAssetId);
			}
			else if (bTimelineReady && bOwnerStageFound)
			{
				Try_OpenValtanSavedReferenceEffect(
					Path,
					Effect.strEffectAssetId,
					OwnerTimeline,
					iOwnerTimelineDurationMs,
					false,
					iEffectStartMs);
			}
			else
			{
				Try_LoadDocumentPath(Path, EFFECT_DOCUMENT_SOURCE::AUTHORED, Effect.strEffectAssetId);
			}
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(Path.empty() || !bIndependentTimelineReady || bKnownInvalid || bKnownNonDrawable);

		const char_t* pIndependentPlayLabel =
			bLocalCombatObjectLifecycleReady
				? "Play Combat Object Lifecycle"
				: (nullptr != pStageClockCue ? "Play Effect" : "Play Effect + Owner Animation");

		if (ImGui::SmallButton(pIndependentPlayLabel))
		{
			if (bLocalCombatObjectLifecycleReady && nullptr != pOwnerPattern)
			{
				Try_PlayValtanCombatObjectIndependentEffect(Path, Effect, *pOwnerPattern);
			}
			else if (PatternStagePreview.has_value())
			{
				Try_PlayValtanSavedUnifiedEffect(Path, Effect.strEffectAssetId, *PatternStagePreview);
			}
			else if (nullptr != pStageClockCue)
			{
				Try_PlayValtanStandaloneEffect(Path, Effect.strEffectAssetId);
			}
			else
			{
				Try_OpenValtanSavedReferenceEffect(
					Path,
					Effect.strEffectAssetId,
					OwnerTimeline,
					iOwnerTimelineDurationMs,
					true,
					iEffectStartMs);
			}
		}

		ImGui::EndDisabled();
		string OwnerServerPlayReason;
		const bool_t bCanPlayServerOwner =
			nullptr != pOwnerPattern && Can_PlayValtanServerPattern(*pOwnerPattern, OwnerServerPlayReason);

		if (nullptr == pOwnerPattern)
		{
			OwnerServerPlayReason = "The independent Effect lost its stable owner Pattern.";
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(!bCanPlayServerOwner);

		// 판단 4. ‘Complete Play Owner’에 선택 입력이 들어온 프레임에만 Try_PlayValtanServerPattern을 호출한다.
		if (ImGui::SmallButton("Complete Play Owner") && nullptr != pOwnerPattern)
		{
			Try_PlayValtanServerPattern(*pOwnerPattern);
		}

		ImGui::EndDisabled();

		// 판단 5. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"%s",
				bCanPlayServerOwner ? "Run the complete owner Pattern through the Valtan Arena Server."
									: OwnerServerPlayReason.c_str());
		}

		if (!bCanPlayServerOwner)
		{
			ImGui::TextWrapped("Server: %s", OwnerServerPlayReason.c_str());
		}
		else if (
			nullptr != pOwnerPattern && m_strValtanServerPatternStatusPatternId == pOwnerPattern->strPatternId &&
			!m_strValtanServerPatternStatus.empty())
		{
			ImGui::TextWrapped("Server: %s", m_strValtanServerPatternStatus.c_str());
		}

		if (bCombatObjectOwner && bActive)
		{
			ImGui::TextDisabled(
				"World preview root: (%.2f, %.2f, %.2f) | actual target tracking and hit timing require Complete Play Owner",
				m_PreviewWorldRoot._41,
				m_PreviewWorldRoot._42,
				m_PreviewWorldRoot._43);
		}

		const auto Cache = m_ValtanUnifiedEffectCaches.find(Effect.strEffectAssetId);

		if (Cache != m_ValtanUnifiedEffectCaches.end() && Cache->second.bObserved && !Cache->second.strStatus.empty())
		{
			ImGui::TextWrapped("Last validation: %s", Cache->second.strStatus.c_str());
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

// 발탄 단계의 타격 형태와 해당 이펙트 정보를 트리의 한 행으로 표시한다. 타격 형태가 비었으면 NONE을 표시한다.
void CEffect_Tool::Render_ValtanStageRow(const VALTAN_STAGE_VIEW& Stage)
{
	/* One line states what the Server does in this window, because that is the
	   window the Effect has to fill. The numbers are read, never written. */
	string Shape = Stage.strHitShape.empty() ? "NONE" : Stage.strHitShape;

	if (Stage.Has_HitShape())
	{
		char_t Detail[128]{};

		if ("CIRCLE" == Stage.strHitShape)
		{
			sprintf_s(Detail, " r=%.1f", Stage.fHitOuterRadius);
		}
		else if ("RING" == Stage.strHitShape)
		{
			sprintf_s(Detail, " in=%.1f out=%.1f", Stage.fHitInnerRadius, Stage.fHitOuterRadius);
		}
		else if ("CONE" == Stage.strHitShape)
		{
			sprintf_s(Detail, " %.0fdeg L=%.1f", Stage.fHitAngleDegrees, Stage.fHitLength);
		}
		else if ("BOX" == Stage.strHitShape || "CROSS" == Stage.strHitShape || "SIX_DIRECTIONS" == Stage.strHitShape)
		{
			sprintf_s(Detail, " L=%.1f W=%.1f", Stage.fHitLength, Stage.fHitHalfWidth);
		}

		Shape += Detail;

		if (Stage.iHitCount > 1u)
		{
			Shape += " x" + std::to_string(Stage.iHitCount) + " @";

			if (!Stage.HitOffsetsMs.empty())
			{
				Shape += "[";

				for (size_t iOffset = 0u; iOffset < Stage.HitOffsetsMs.size(); ++iOffset)
				{
					if (iOffset > 0u)
					{
						Shape += ",";
					}

					Shape += std::to_string(Stage.HitOffsetsMs[iOffset]);
				}

				Shape += "]ms";
			}
			else
			{
				Shape += std::to_string(Stage.iHitDelayMs) + "+k*" + std::to_string(Stage.iHitIntervalMs) + "ms";
			}
		}
	}

	ImGui::PushID(Stage.strActionId.c_str());

	const string StageLabel =
		Stage.strStageId + (Stage.strSequenceRole.empty() ? string{} : (" / " + Stage.strSequenceRole)) + " | " +
		Stage.strStageKind + " | " + std::to_string(Stage.iDurationMs) + " ms | " + Shape + " | " +
		std::to_string(Stage.ClipOccurrences.size()) + " clips" +
		(1u < Stage.iAuthoringRepeatCount ? (" | repeat " + std::to_string(Stage.iAuthoringRepeatCount)) : string{}) +
		" | " + std::to_string(Stage.ProductCues.size()) + " cues | " +
		std::to_string(Stage.CombatObjectEffects.size()) + " moving fx";
	const bool_t bStageOpen = ImGui::TreeNodeEx(StageLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow);

	if (bStageOpen)
	{
		ImGui::TextDisabled("action %s", Stage.strActionId.c_str());

		if (!Stage.ClipOccurrences.empty())
		{
			ImGui::SameLine();

			// 판단 1. ‘Replay Sequence’에 선택 입력이 들어온 프레임에만 Play_ValtanStageSequence을 호출한다.
			if (ImGui::SmallButton("Replay Sequence"))
			{
				Play_ValtanStageSequence(Stage.ClipOccurrences);
			}
		}

		if (!Stage.strServerDamageProfileId.empty())
		{
			ImGui::TextDisabled("Server damage %s", Stage.strServerDamageProfileId.c_str());
		}

		for (size_t iClip = 0u; iClip < Stage.ClipOccurrences.size(); ++iClip)
		{
			Render_ValtanClipOccurrence(Stage, Stage.ClipOccurrences[iClip], iClip + 1u);
		}

		if (Stage.ClipOccurrences.empty())
		{
			ImGui::TextDisabled("(no ordered animation clip occurrence)");
		}

		if (!Stage.CombatObjectEffects.empty())
		{
			ImGui::SeparatorText("World-root Effect Occurrences");

			for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Effect : Stage.CombatObjectEffects)
			{
				ImGui::PushID(Effect.strCombatObjectArchetypeId.c_str());
				ImGui::TextDisabled(
					"%s | %s | %s x%u | %s",
					Effect.strCombatObjectArchetypeId.c_str(),
					Effect.strClientVisualId.c_str(),
					Effect.strTrigger.c_str(),
					Effect.iSpawnValue,
					Effect.strEffectAssetId.c_str());
				ImGui::PopID();
			}
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

// 호출 위치 · CEffect_Tool::Render_ValtanStageRow
// 화면의 “Replay” 항목의 입력 분기에서 Play_ValtanClipOccurrence를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ValtanClipOccurrence(
	const VALTAN_STAGE_VIEW& Stage, const VALTAN_CLIP_OCCURRENCE_VIEW& Clip, const size_t iClipOrdinal)
{
	ImGui::PushID(Clip.strClipOccurrenceId.c_str());
	string Label = "Clip " + std::to_string(iClipOrdinal) + " | " + Clip.strClipName + " | " +
				   Clip.strClipOccurrenceId + " | " + std::to_string(Clip.ProductCues.size()) + " cues";

	if (Clip.iSourceStartMs > 0u || Clip.iPlayMs > 0u || std::abs(Clip.fPlayRate - 1.f) > 0.0001f || Clip.bLoop)
	{
		Label += " | src+" + std::to_string(Clip.iSourceStartMs) +
				 " play=" + (0u == Clip.iPlayMs ? string("natural") : std::to_string(Clip.iPlayMs) + "ms") +
				 " rate=" + std::to_string(Clip.fPlayRate) + (Clip.bLoop ? " loop" : "");
	}

	const bool_t bOpen = ImGui::TreeNodeEx(Label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow);
	ImGui::SameLine();

	// 판단 1. ‘Replay’에 선택 입력이 들어온 프레임에만 Play_ValtanClipOccurrence을 호출한다.
	if (ImGui::SmallButton("Replay"))
	{
		Play_ValtanClipOccurrence(Clip);
	}

	if (bOpen)
	{
		ImGui::TextDisabled(
			"mapping %s | stage wall %u ms",
			Clip.strMappingBasis.empty() ? "(unspecified)" : Clip.strMappingBasis.c_str(),
			Stage.iDurationMs);

		for (size_t iCue = 0u; iCue < Clip.ProductCues.size(); ++iCue)
		{
			Render_ValtanProductCue(Clip, Clip.ProductCues[iCue], iCue + 1u);
		}

		if (Clip.ProductCues.empty())
		{
			ImGui::TextDisabled("(no Product cue occurrence)");
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

// 호출 위치 · CEffect_Tool::Render_ValtanClipOccurrence
// 발탄 제품 큐의 occurrence ID를 ImGui 항목 ID로 사용해 같은 클립의 서로 다른 큐를 구분해 표시한다.
void CEffect_Tool::Render_ValtanProductCue(
	const VALTAN_CLIP_OCCURRENCE_VIEW& Clip, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue, const size_t iCueOrdinal)
{
	(void)Clip;
	ImGui::PushID(Cue.strOccurrenceId.c_str());

	const string SourceWindow =
		Cue.bHasSourceEnd ? (std::to_string(Cue.iSourceStartMs) + "-" + std::to_string(Cue.iSourceEndMs) + " ms")
						  : (std::to_string(Cue.iSourceStartMs) + "-natural");
	const string Label = "Cue " + std::to_string(iCueOrdinal) + " | " + Cue.strOccurrenceId + " | src " + SourceWindow +
						 " | " + Cue.strEffectAssetId;
	const bool_t bOpen = ImGui::TreeNodeEx(Label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow);

	if (!bOpen)
	{
		ImGui::PopID();
		return;
	}

	ImGui::TextDisabled(
		"binding %s | anchor %s | %s / %s | repeat %s | stage %u ms | mapped %zu times",
		Cue.strBindingId.c_str(),
		Cue.strAnchorSlotId.c_str(),
		Cue.strFollowPolicy.c_str(),
		Cue.strStopPolicy.c_str(),
		Cue.strRepeatPolicy.c_str(),
		Cue.iStageDurationMs,
		Count_ProductCueMappings(Cue.strEffectAssetId));
	ImGui::TextDisabled("Open/Play controls are listed once in Saved Unified Effects above.");
	ImGui::TreePop();
	ImGui::PopID();
}

bool CEffect_Tool::Rollback_ValtanCatalogWrite(
	string& previousCatalog,
	string& candidateCatalog,
	std::filesystem::path& catalogPath,
	shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION>& candidate,
	bool& runtimeCommitted,
	string& status,
	const string& failure)
{
	string runtimeStatus, sourceStatus;
	const bool runtimeRestored =
		!runtimeCommitted || CEffectCatalog::Restore_DebugDirectAuthoredRegistration(candidate, runtimeStatus);
	const bool sourceRestored =
		Write_TransactionRawBytesAtomicIfUnchanged(catalogPath, previousCatalog, candidateCatalog, sourceStatus);

	status = failure + " Saved Effect preserved. Catalog rollback: " + sourceStatus;

	if (!runtimeStatus.empty())
	{
		status += " | " + runtimeStatus;
	}

	if (!runtimeRestored || !sourceRestored)
	{
		status += " | Catalog rollback incomplete; inspect and reload before retrying.";
	}

	return false;
}

// 명시 Add 명령만 새 저장본을 catalog에 등록한다. 실패하면 이 명령이 추가한 catalog row만 원복하며 Effect 파일은 보존한다.
bool_t CEffect_Tool::Try_RegisterSavedEffectForPattern(string& status)
{
	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument || m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::AUTHORED || Has_UnsavedWork() ||
		!m_bActiveDocumentDrawable || m_ActiveDocumentPath.empty() || m_ValtanPatternProductUnlinkOperation.has_value())
	{
		status = "Save a drawable authored Effect before adding it to a Pattern.";
		return false;
	}

	// 이 등록 동안 저장본 교체를 막는다. 새 catalog row와 runtime candidate는 같은 Effect 바이트를 소비해야 한다.
	const HANDLE sourceHandle = CreateFileW(
		m_ActiveDocumentPath.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (sourceHandle == INVALID_HANDLE_VALUE)
	{
		status = "The saved Effect is being written or is unavailable; retry Add after saving completes.";
		return false;
	}

	const unique_ptr<void, BOOL(WINAPI*)(HANDLE)> sourceLock(sourceHandle, &CloseHandle);
	const string assetId = m_ActiveDocument->strEffectAssetId;
	EFFECT_DOCUMENT_DESC saved;

	if (!CEffectDocumentCodec::Load(m_ActiveDocumentPath, saved, status) || saved.strEffectAssetId != assetId ||
		CEffectDocumentCodec::Serialize(saved) != m_strActiveDocumentBaselineCanonical ||
		!CEffectDocumentCodec::Validate_Drawable(saved, status))
	{
		status = "The saved Effect changed or is not drawable. Reload before Add. " + status;
		return false;
	}

	bool registered = false;

	// 판단 2. CEffectCatalog::Find도 assetId를 사용하므로 먼저 Try_ContainsSourceRegistrationFresh의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!CEffectCatalog::Try_ContainsSourceRegistrationFresh(assetId, registered, status))
	{
		return false;
	}

	if (registered)
	{
		// 이미 등록된 원본은 덮어쓰지 않는다. 재요청은 같은 저장본을 재사용하는 경우에만 통과한다.
		const shared_ptr<const EFFECT_DOCUMENT_DESC> current = CEffectCatalog::Find(assetId);

		if (!current || CEffectDocumentCodec::Serialize(*current) != m_strActiveDocumentBaselineCanonical)
		{
			status =
				"The Effect is registered, but the current catalog does not match its saved source. Reload before Add.";
			return false;
		}

		return true;
	}

	if (CEffectCatalog::Contains(assetId))
	{
		status = "The source and loaded Effect catalog disagree; reload before registering the saved Effect.";
		return false;
	}

	string previousCatalog, candidateCatalog;
	std::filesystem::path catalogPath;

	if (!Build_EffectCatalogWithDirectAuthoredRow(assetId, previousCatalog, candidateCatalog, catalogPath, status) ||
		!Write_TransactionRawBytesAtomicIfUnchanged(catalogPath, candidateCatalog, previousCatalog, status))
	{
		return false;
	}

	shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION> candidate;
	bool runtimeCommitted = false;

	if (!CEffectCatalog::Stage_DebugDirectAuthoredRegistration(assetId, m_ActiveDocumentPath, candidate, status))
	{
		return Rollback_ValtanCatalogWrite(
			previousCatalog,
			candidateCatalog,
			catalogPath,
			candidate,
			runtimeCommitted,
			status,
			"Catalog registration staging failed: " + status);
	}

	if (!candidate || !candidate->Get_DocumentShared() ||
		CEffectDocumentCodec::Serialize(*candidate->Get_DocumentShared()) != m_strActiveDocumentBaselineCanonical)
	{
		return Rollback_ValtanCatalogWrite(
			previousCatalog,
			candidateCatalog,
			catalogPath,
			candidate,
			runtimeCommitted,
			status,
			"The registration candidate differs from the saved Effect baseline.");
	}

	if (!CEffectCatalog::Commit_DebugDirectAuthoredRegistration(candidate, status))
	{
		return Rollback_ValtanCatalogWrite(
			previousCatalog,
			candidateCatalog,
			catalogPath,
			candidate,
			runtimeCommitted,
			status,
			"Catalog registration commit failed: " + status);
	}

	runtimeCommitted = true;

	if (!CEffectPresentationService::Replace_ProductPreparedTarget(
			m_pDevice,
			m_pContext,
			candidate->Get_RuntimeRevision(),
			candidate->Get_EffectAssetId(),
			candidate->Get_DocumentShared(),
			candidate->Get_VisualProjection(),
			status))
	{
		return Rollback_ValtanCatalogWrite(
			previousCatalog,
			candidateCatalog,
			catalogPath,
			candidate,
			runtimeCommitted,
			status,
			"Effect resource preparation failed: " + status);
	}

	Refresh_RuntimeEquivalence();
	status = "Registered the saved Effect. The Pattern invocation still requires Workbench Save / Publish.";

	return true;
}

// Pattern.strPatternId가 비어 있는 경우 false를 반환한다.
bool_t CEffect_Tool::Can_PlayValtanServerPattern(const VALTAN_PATTERN_VIEW& Pattern, string& strOutReason) const
{
	strOutReason.clear();

	if (!Can_MutateValtanView(m_eValtanPatternTreeAdmission))
	{
		strOutReason =
			"Complete Play requires a freshly ADMITTED Valtan Pattern view; preserved rows are display-only.";
		return false;
	}

	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (Pattern.strPatternId.empty())
	{
		strOutReason = "Complete Play requires one stable Pattern ID.";
		return false;
	}

	if (nullptr == Resolve_ValtanServerPatternBossPlacement(CGameInstance::Get().Get_CurrentLevelID()))
	{
		strOutReason = "Complete Play is available only in Valtan Arena.";
		return false;
	}

	if (!CNetworkManager::Get().Is_Connected())
	{
		strOutReason = "Start and connect the Debug Server first.";
		return false;
	}

	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	if (!Boss.isValid)
	{
		strOutReason = "Wait for the Server Valtan snapshot before Play Server.";
		return false;
	}

	if (0u == Boss.iCurrentHp)
	{
		strOutReason = "The Server Valtan is dead; respawn or re-enter the Arena first.";
		return false;
	}

	const HUD_PLAYER_STATE& Player = CCombatHUDViewModel::Get().Get_Player();

	if (!Player.isValid)
	{
		strOutReason = "Wait for the replicated player snapshot before Play Server.";
		return false;
	}

	if (0u == Player.iCurrentHp)
	{
		strOutReason = "Player is dead. Open Valtan Boss Tool and use Revive Player first.";
		return false;
	}

	if (!Player.isCombatReady)
	{
		strOutReason = "The Server player must be combat-ready before Play Server.";
		return false;
	}

	const VALTAN_PATTERN_TEST_SNAPSHOT& Test = CValtanPatternTestService::Get().Get_Snapshot();

	if (Test.Is_InFlight())
	{
		strOutReason = "Complete Play is " + string(Describe_ValtanPatternTestState(Test.eState)) + " for " +
					   Test.strPatternId + " (owner " + Test.strConsumerId + ").";
		return false;
	}

	return true;
}

// Can_PlayValtanServerPattern(Pattern, Reason) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CEffect_Tool::Try_PlayValtanServerPattern(const VALTAN_PATTERN_VIEW& Pattern)
{
	string Reason;

	if (!Can_PlayValtanServerPattern(Pattern, Reason))
	{
		m_strValtanServerPatternStatusPatternId = Pattern.strPatternId;
		m_strValtanServerPatternStatus = std::move(Reason);
		return false;
	}

	m_strValtanServerPatternStatusPatternId = Pattern.strPatternId;
#ifdef _DEBUG
	auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands();
	// 판단 1. pApp의 멤버 Debug_SelectCompletePlayPattern에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pApp)
	{
		m_strValtanServerPatternStatus = "Complete Play workspace is unavailable.";
		return false;
	}
	if (!pApp->Debug_SelectCompletePlayPattern(Pattern.strPatternId))
	{
		m_strValtanServerPatternStatus = "The selected Effect pattern is not in the shared Server inventory.";
		return false;
	}
	return pApp->Debug_CompletePlaySelected(m_strValtanServerPatternStatus);
#else
	m_strValtanServerPatternStatus = "Complete Play is available only in a Debug authoring build.";
	return false;
#endif
}

// Test.strPatternId가 비어 있는 경우 또는 Test.strPatternId 값이 m_strValtanServerPatternStatusPatternId와 다른 경우 이 단계에서 반환한다.
void CEffect_Tool::Update_ValtanServerPatternTest()
{
	const VALTAN_PATTERN_TEST_SNAPSHOT& Test = CValtanPatternTestService::Get().Get_Snapshot();

	if (Test.strPatternId.empty() || Test.strPatternId != m_strValtanServerPatternStatusPatternId)
	{
		return;
	}

	m_strValtanServerPatternStatusPatternId = Test.strPatternId;
	m_strValtanServerPatternStatus = string(Describe_ValtanPatternTestState(Test.eState)) + " | " + Test.strStatus;
}

// m_ValtanPatternProductUnlinkOperation가 설정되지 않은 경우 이 단계에서 반환한다. m_ValtanUnifiedEffectCaches에서 Selection.strEffectAssetId에 해당하는 항목을 제거한다. CloseHandle에 Operation.hProcess를 인자로 전달한다.
void CEffect_Tool::Update_ValtanPatternProductEffectUnlink()
{
	if (!m_ValtanPatternProductUnlinkOperation.has_value())
	{
		return;
	}

	VALTAN_PATTERN_PRODUCT_UNLINK_OPERATION& Operation = *m_ValtanPatternProductUnlinkOperation;

	if (nullptr == Operation.hProcess)
	{
		m_strValtanPatternEffectStatus =
			"Product Effect unlink lost its process observation handle. All Effects remains locked; restart the Client only after inspecting source/Product state.";
		return;
	}

	const DWORD iWait = WaitForSingleObject(Operation.hProcess, 0u);

	if (WAIT_TIMEOUT == iWait)
	{
		constexpr uint64_t SLOW_UNLINK_NOTICE_MS = 180000u;
		const uint64_t iNow = GetTickCount64();

		if (!Operation.bSlowNoticeShown && iNow - Operation.iStartedTickMs >= SLOW_UNLINK_NOTICE_MS)
		{
			Operation.bSlowNoticeShown = true;
			m_strValtanPatternEffectStatus =
				"Product Effect unlink is still running after 180 seconds. It was not terminated because the source/Product transaction must finish or roll back.";
		}

		return;
	}

	if (WAIT_OBJECT_0 != iWait)
	{
		m_strValtanPatternEffectStatus =
			"Product Effect unlink process observation failed. It was not terminated and All Effects remains locked while the child may still be committing or rolling back.";
		return;
	}

	const VALTAN_PATTERN_EFFECT_SELECTION Selection = Operation.Selection;
	DWORD iExitCode = 1u;

	if (FALSE == GetExitCodeProcess(Operation.hProcess, &iExitCode))
	{
		CloseHandle(Operation.hProcess);
		Operation.hProcess = nullptr;
		(void)Refresh_ValtanPatternTree();
		(void)Refresh_DataFiles();
		m_strValtanPatternEffectStatus =
			"Product Effect unlink exited but its result code could not be read. Disk state was reloaded, preservation is unknown, and All Effects remains locked until Client restart.";
		return;
	}

	CloseHandle(Operation.hProcess);
	Operation.hProcess = nullptr;
	m_ValtanPatternProductUnlinkOperation.reset();
	m_PendingValtanPatternEffectDeletion.reset();
	m_SelectedValtanPatternEffect.reset();

	const bool_t bTreeReloaded = Refresh_ValtanPatternTree();
	const bool_t bDataFilesReloaded = Refresh_DataFiles();

	if (0u != iExitCode)
	{
		m_strValtanPatternEffectStatus =
			"Product Effect unlink failed with exit code " + std::to_string(iExitCode) +
			". The Tool reloaded disk state and does not assume that source or Product was preserved.";

		if (!bTreeReloaded || !bDataFilesReloaded)
		{
			m_strValtanPatternEffectStatus +=
				" Disk reload also failed; use Refresh and inspect the first save error before retrying.";
		}

		return;
	}

	if (m_ActiveDocument.has_value() && m_ActiveDocument->strEffectAssetId == Selection.strEffectAssetId)
	{
		Discard_ActiveDocument();
	}

	m_ValtanUnifiedEffectCaches.erase(Selection.strEffectAssetId);
	m_strValtanPatternEffectStatus =
		"Unlinked the selected Product Effect from only " + Selection.strPatternId +
		". The shared Effect asset, authored file, and other Pattern links were preserved.";

	// 판단 1. 공유 이펙트와 다른 패턴의 링크를 유지한 채 선택한 패턴의 연결만 끊는다. 파일 변경이 성공한 뒤 화면 갱신만 실패한 경우도 편집기에 별도로 표시한다.
	if (!bTreeReloaded || !bDataFilesReloaded)
	{
		m_strValtanPatternEffectStatus += " Product files committed, but the current view could not fully refresh.";
	}

	m_strValtanPatternEffectStatus += " Restart the Server and re-enter Valtan Arena before judging Play Server.";
}

// 현재 패턴 트리에 변경 권한이 있는지 확인한 뒤 새 발탄 패턴 이펙트를 준비하고 미리보기를 시작 시각에 둔다.
bool_t CEffect_Tool::Try_CreateValtanPatternEffect(const VALTAN_PATTERN_VIEW& Pattern)
{
	if (!Can_MutateValtanView(m_eValtanPatternTreeAdmission))
	{
		m_strValtanPatternEffectStatus =
			"Create Effect requires a freshly ADMITTED Valtan Pattern view; preserved rows are display-only.";
		return false;
	}

	if (!m_bValtanPatternAuthoringEffectsLoaded)
	{
		m_strValtanPatternEffectStatus = "Refresh the Valtan pattern Effect ownership document before creating.";
		return false;
	}

	if (Has_UnsavedWork())
	{
		m_strValtanPatternEffectStatus = "Save or explicitly discard the active Effect changes before New Effect.";
		return false;
	}

	const VALTAN_PATTERN_VIEW* pCurrent = Find_ValtanPattern(Pattern.strPatternId);

	if (nullptr == pCurrent || !Is_ValtanAllEffectsPattern(*pCurrent) ||
		m_strSelectedValtanPatternId != Pattern.strPatternId)
	{
		m_strValtanPatternEffectStatus =
			"New Effect requires one selected pattern from the current split-owned playable inventory.";
		return false;
	}

	if (nullptr != Find_ValtanPatternAuthoringEffect(Pattern.strPatternId))
	{
		m_strValtanPatternEffectStatus = "This pattern already owns its one aggregate authoring Effect.";
		return false;
	}

	string Error;
	CValtanPatternAuthoringEffectTransaction Transaction;

	if (!Transaction.Try_Acquire(Error))
	{
		m_strValtanPatternEffectStatus = Error;
		return false;
	}

	VALTAN_PATTERN_AUTHORING_EFFECT_DOCUMENT CurrentOwnership;
	string CurrentOwnershipBaseline;

	// 판단 1. ranges::find도 CurrentOwnership를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CValtanPatternAuthoringEffectDocument::Load(CurrentOwnership, CurrentOwnershipBaseline, Error) ||
		CurrentOwnershipBaseline != m_strValtanPatternAuthoringEffectsBaseline)
	{
		m_strValtanPatternEffectStatus =
			"Pattern Effect ownership changed after Refresh; refresh before creating. " + Error;
		return false;
	}

	if ((ranges::find(
			 CurrentOwnership.Bindings,
			 Pattern.strPatternId,
			 &VALTAN_PATTERN_AUTHORING_EFFECT_BINDING::strPatternId) != CurrentOwnership.Bindings.end()))
	{
		m_strValtanPatternEffectStatus =
			"This pattern gained an aggregate authoring Effect after Refresh; refresh the view.";
		return false;
	}

	VALTAN_PATTERN_AUTHORING_EFFECT_BINDING Binding;
	Binding.strPatternId = Pattern.strPatternId;
	Binding.strEffectAssetId = Build_ValtanPatternAggregateEffectAssetId(Pattern);
	Binding.strAuthoringPath = CValtanPatternAuthoringEffectDocument::Build_AuthoringPath(Binding.strEffectAssetId);
	Binding.strState = "DRAFT_ATTACHED";

	const std::filesystem::path EffectPath = CValtanPatternAuthoringEffectDocument::Resolve_AuthoringPath(Binding);

	if (Binding.strEffectAssetId.empty() || Binding.strAuthoringPath.empty() || EffectPath.empty())
	{
		m_strValtanPatternEffectStatus = "Pattern action identity cannot produce a safe authored Effect path.";
		return false;
	}

	CAuthoritativeProductSourceReadLocks ProductSourceLocks;
	bool_t bFreshProductOwned = false;

	if (!Try_LockAndInspectAuthoritativeProductOwnership(
			Binding.strEffectAssetId,
			ProductSourceLocks,
			bFreshProductOwned,
			Error))
	{
		m_strValtanPatternEffectStatus = "New Effect could not prove fresh Product non-ownership: " + Error;
		return false;
	}

	if (CEffectCatalog::Contains(Binding.strEffectAssetId) || bFreshProductOwned)
	{
		m_strValtanPatternEffectStatus =
			"New Effect refuses an Effect ID already owned by Product: " + Binding.strEffectAssetId +
			". Use Open Existing Effect to preserve it.";
		return false;
	}

	error_code FileError;
	const bool_t bEffectPathExists = std::filesystem::exists(EffectPath, FileError);

	if (FileError || bEffectPathExists)
	{
		m_strValtanPatternEffectStatus =
			FileError ? "New Effect could not inspect its exact authored destination."
					  : "New Effect refuses an existing unowned Effect path: " + EffectPath.string() +
							". Use Open Existing Effect to preserve it.";
		return false;
	}

	EFFECT_DOCUMENT_DESC EffectDocument;
	EffectDocument.iFormatVersion = EFFECT_AUTHORING_FORMAT_VERSION;
	EffectDocument.iLoadedFormatVersion = EFFECT_AUTHORING_FORMAT_VERSION;
	EffectDocument.strEffectAssetId = Binding.strEffectAssetId;
	EffectDocument.strDisplayName = Pattern.strDisplayName.empty() ? (Pattern.strPatternId + " | Pattern Effect")
																   : (Pattern.strDisplayName + " | Pattern Effect");

	if (!CEffectDocumentCodec::Validate(EffectDocument, Error))
	{
		m_strValtanPatternEffectStatus = "New Effect document validation failed: " + Error;
		return false;
	}

	VALTAN_PATTERN_AUTHORING_EFFECT_DOCUMENT StagedOwnership = CurrentOwnership;
	StagedOwnership.Bindings.push_back(Binding);

	if (!CValtanPatternAuthoringEffectDocument::Validate(StagedOwnership, Error))
	{
		m_strValtanPatternEffectStatus = "Pattern Effect ownership validation failed: " + Error;
		return false;
	}

	const string EffectCanonical = CEffectDocumentCodec::Serialize(EffectDocument);

	if (!CEffectDocumentCodec::Save_AtomicIfUnchanged(EffectPath, EffectDocument, string_view{}, Error))
	{
		m_strValtanPatternEffectStatus = "New Effect file was not created: " + Error;
		return false;
	}

	if (!CValtanPatternAuthoringEffectDocument::Save_AtomicIfUnchanged(
			StagedOwnership,
			CurrentOwnershipBaseline,
			Error))
	{
		string RollbackStatus;
		const bool_t bRolledBack = Remove_EffectDocumentIfCanonical(EffectPath, EffectCanonical, RollbackStatus);

		m_strValtanPatternEffectStatus =
			"Pattern ownership save failed: " + Error +
			(bRolledBack ? (" Rollback: " + RollbackStatus) : (" Rollback was not applied: " + RollbackStatus));
		return false;
	}

	const bool_t bOwnershipReloaded = Refresh_ValtanPatternAuthoringEffects();
	const bool_t bDataFilesReloaded = Refresh_DataFiles();

	m_strSelectedValtanPatternId = Pattern.strPatternId;
	Select_SharedCompletePlayPattern(m_strSelectedValtanPatternId);
	VALTAN_PATTERN_EFFECT_SELECTION CreatedSelection;
	CreatedSelection.eKind = VALTAN_PATTERN_EFFECT_SELECTION_KIND::DRAFT_ATTACHED;
	CreatedSelection.strPatternId = Pattern.strPatternId;
	CreatedSelection.strEffectAssetId = Binding.strEffectAssetId;
	m_SelectedValtanPatternEffect = std::move(CreatedSelection);

	const string CommitStatus = "Created one empty aggregate Effect for " + Pattern.strPatternId +
								" and attached it as DRAFT_ATTACHED authoring ownership.";

	m_strValtanPatternEffectStatus = CommitStatus;

	if (!bOwnershipReloaded || !bDataFilesReloaded)
	{
		m_strValtanPatternEffectStatus += " The files committed, but the current view could not fully refresh.";
	}

	const string RefreshStatus = m_strValtanPatternEffectStatus;

	if (!Try_OpenValtanPatternDraftEffect(EffectPath, Binding.strEffectAssetId, Pattern, false))
	{
		const string OpenFailure = m_strValtanPatternEffectStatus;

		m_strValtanPatternEffectStatus =
			RefreshStatus + " Auto-open failed; files remain committed. Use Open Editor after resolving: " +
			(OpenFailure.empty() ? string("unknown preview staging failure") : OpenFailure);
	}
	else
	{
		m_strValtanPatternEffectStatus =
			RefreshStatus + " Opened the new Effect with its Pattern animation paused at t=0.";
	}

	return true;
}

// 새 발생을 생성하지 않고 선택한 뒤 기존 발탄 패턴 이펙트를 편집 대상으로 연다. 열 수 없으면 패턴 상태에 이유를 전달한다.
bool_t CEffect_Tool::Try_OpenExistingValtanPatternEffect(const VALTAN_PATTERN_VIEW& Pattern)
{

	if (m_ValtanPatternProductUnlinkOperation.has_value())
	{
		return Reject_ExistingValtanOpen("wait for the current Product unlink transaction.");
	}

	const VALTAN_PATTERN_VIEW* pCurrent = Find_ValtanPattern(Pattern.strPatternId);

	if (nullptr == pCurrent || !Is_ValtanAllEffectsPattern(*pCurrent) ||
		m_strSelectedValtanPatternId != Pattern.strPatternId)
	{
		return Reject_ExistingValtanOpen("select one current Pattern from the All Effects inventory.");
	}

	VALTAN_PATTERN_AUTHORING_EFFECT_BINDING Aggregate;
	Aggregate.strPatternId = pCurrent->strPatternId;
	Aggregate.strEffectAssetId = Build_ValtanPatternAggregateEffectAssetId(*pCurrent);
	Aggregate.strAuthoringPath = CValtanPatternAuthoringEffectDocument::Build_AuthoringPath(Aggregate.strEffectAssetId);

	const std::filesystem::path Path = CValtanPatternAuthoringEffectDocument::Resolve_AuthoringPath(Aggregate);

	if (Path.empty())
	{
		return Reject_ExistingValtanOpen("the Pattern has no safe canonical authored Effect path.");
	}

	const auto Indexed = m_DirectAuthoredEditableEntries.find(Aggregate.strEffectAssetId);

	if (Indexed != m_DirectAuthoredEditableEntries.end() &&
		Indexed->second.Path.lexically_normal() != Path.lexically_normal())
	{
		return Reject_ExistingValtanOpen(
			"the registered source path differs from the Pattern aggregate; use its exact Product row.");
	}

	EFFECT_DOCUMENT_DESC ExistingDocument;
	string Error;

	if (!CEffectDocumentCodec::Load(Path, ExistingDocument, Error))
	{
		return Reject_ExistingValtanOpen(std::move(Error));
	}

	if (ExistingDocument.strEffectAssetId != Aggregate.strEffectAssetId)
	{
		return Reject_ExistingValtanOpen("the existing file does not contain the exact Pattern aggregate Effect ID.");
	}

	EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST Request;
	size_t iProductCueCount = 0u;

	for (const VALTAN_STAGE_VIEW& Stage : pCurrent->Stages)
	{
		for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Stage.ProductCues)
		{
			// 판단 1. 이번 순회가 찾는 자산 ID는 Aggregate다. Cue.strEffectAssetId가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (Cue.strEffectAssetId != Aggregate.strEffectAssetId)
			{
				continue;
			}

			++iProductCueCount;
			Request.strPatternId = Aggregate.strPatternId;
			Request.strStageId = Stage.strStageId;
			Request.strCueOccurrenceId = Cue.strOccurrenceId;
			Request.strEffectAssetId = Aggregate.strEffectAssetId;
		}
	}

	if (iProductCueCount > 1u)
	{
		return Reject_ExistingValtanOpen(
			"this Effect has multiple Product occurrences; select its exact occurrence before opening.");
	}

	if (1u == iProductCueCount)
	{
		/* The existing Product opener refreshes and re-resolves the complete stable
		   tuple. Do not retain any Pattern-tree pointer across this call. */
		return Open_ValtanProductEffect(Request);
	}

	/* Unlink removes only the cue. The preserved authored file remains the one
	   aggregate; opening it must not recreate Product or DRAFT_ATTACHED ownership. */
	if (!Try_OpenValtanStandaloneEffect(Path, Aggregate.strEffectAssetId))
	{
		const bool_t bPending = m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == Path &&
								m_PendingDocumentLoad->strSelectionId == Aggregate.strEffectAssetId;

		if (bPending)
		{
			m_PendingDocumentLoad->strValtanPatternId = Aggregate.strPatternId;
		}

		m_strValtanPatternEffectStatus =
			bPending ? "Open Existing Effect is waiting for Save, Discard, or Cancel; the current Effect is unchanged."
					 : ("Open Existing Effect failed: " + m_Preview.strStatus);
		return false;
	}

	m_SelectedValtanPatternEffect.reset();
	m_strValtanPatternEffectStatus =
		"Opened the existing aggregate Effect for authoring only: " + Aggregate.strEffectAssetId +
		". This Pattern remains unlinked; no Product cue, catalog row, or draft ownership was created.";

	return true;
}

bool CEffect_Tool::Reject_ExistingValtanOpen(string Reason)
{
	m_strValtanPatternEffectStatus = "Open Existing Effect preserved the current Effect: " + std::move(Reason);
	return false;
}

// m_ValtanPatternProductUnlinkOperation가 설정된 경우 false를 반환한다. Find_ValtanPattern에 Selection.strPatternId를 인자로 전달한다.
bool_t CEffect_Tool::Can_DeleteSelectedValtanPatternEffect(string& strOutReason) const
{
	strOutReason.clear();

	if (!Can_MutateValtanView(m_eValtanPatternTreeAdmission))
	{
		strOutReason =
			"Delete/Unlink requires a freshly ADMITTED Valtan Pattern view; preserved rows are display-only.";
		return false;
	}

	if (m_ValtanPatternProductUnlinkOperation.has_value())
	{
		strOutReason = "Wait for the current Product Effect unlink transaction to finish.";
		return false;
	}

	// 판단 1. m_SelectedValtanPatternEffect가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_SelectedValtanPatternEffect.has_value())
	{
		strOutReason = "Select one Effect row under the selected Pattern first.";
		return false;
	}

	if (Has_UnsavedWork())
	{
		strOutReason = "Save or discard the active Effect edits before deleting its Pattern link.";
		return false;
	}

	const VALTAN_PATTERN_EFFECT_SELECTION& Selection = *m_SelectedValtanPatternEffect;
	const VALTAN_PATTERN_VIEW* pPattern = Find_ValtanPattern(Selection.strPatternId);

	// 판단 2. pPattern의 멤버 bAuthoringMasterManaged에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pPattern || !Is_ValtanAllEffectsPattern(*pPattern) ||
		m_strSelectedValtanPatternId != Selection.strPatternId)
	{
		strOutReason = "The selected Effect no longer belongs to the selected Pattern; select its row again.";
		return false;
	}

	if (VALTAN_PATTERN_EFFECT_SELECTION_KIND::DRAFT_ATTACHED == Selection.eKind)
	{
		const VALTAN_PATTERN_AUTHORING_EFFECT_BINDING* pBinding =
			Find_ValtanPatternAuthoringEffect(Selection.strPatternId);

		if (nullptr == pBinding || pBinding->strEffectAssetId != Selection.strEffectAssetId ||
			pBinding->strState != "DRAFT_ATTACHED")
		{
			strOutReason = "The selected unsaved Draft changed after selection; Refresh and select it again.";
			return false;
		}

		strOutReason = "Delete this unsaved Draft ownership and its exact authored Effect file.";
		return true;
	}

	if (VALTAN_PATTERN_EFFECT_SELECTION_KIND::PRODUCT_CUE_LINK != Selection.eKind)
	{
		strOutReason = "The selected Effect kind cannot be deleted here.";
		return false;
	}

	if (!pPattern->bAuthoringMasterManaged)
	{
		strOutReason = "This Product row has no canonical split-authoring owner to unlink.";
		return false;
	}

	if (Selection.bV1Alias)
	{
		strOutReason = "Select the source [PRODUCT] row instead of its read-only V1 alias.";
		return false;
	}

	// 판단 3. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (Selection.CueIds.empty())
	{
		strOutReason = "This row is owned by a Server combat visual, not a removable Product cue link.";
		return false;
	}

	const set<string> ExpectedCueIds(Selection.CueIds.begin(), Selection.CueIds.end());

	if (ExpectedCueIds.size() != Selection.CueIds.size())
	{
		strOutReason = "The selected Product cue identity is ambiguous; Refresh and select it again.";
		return false;
	}

	set<string> CurrentCueIds;

	for (const VALTAN_STAGE_VIEW& Stage : pPattern->Stages)
	{
		for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Stage.ProductCues)
		{
			if (Cue.strEffectAssetId == Selection.strEffectAssetId)
			{
				CurrentCueIds.insert(Cue.strBindingId);
			}
		}
	}

	if (CurrentCueIds != ExpectedCueIds)
	{
		strOutReason = "The selected Product cue set changed after selection; Refresh and select it again.";
		return false;
	}

	strOutReason =
		"Unlink this Effect from only the selected Pattern. The shared Effect asset and authored file are preserved.";

	return true;
}

// Can_DeleteSelectedValtanPatternEffect(Reason) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CEffect_Tool::Try_DeleteSelectedValtanPatternEffect()
{
	if (m_PendingValtanPatternEffectDeletion.has_value())
	{
		// 판단 1. m_SelectedValtanPatternEffect가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
		if (!m_SelectedValtanPatternEffect.has_value())
		{
			m_strValtanPatternEffectStatus =
				"The Effect selection changed after the confirmation dialog opened; nothing was deleted.";
			return false;
		}

		const VALTAN_PATTERN_EFFECT_SELECTION& Pending = *m_PendingValtanPatternEffectDeletion;
		const VALTAN_PATTERN_EFFECT_SELECTION& Current = *m_SelectedValtanPatternEffect;

		if (Pending.eKind != Current.eKind || Pending.strPatternId != Current.strPatternId ||
			Pending.strEffectAssetId != Current.strEffectAssetId || Pending.CueIds != Current.CueIds ||
			Pending.bV1Alias != Current.bV1Alias)
		{
			m_strValtanPatternEffectStatus =
				"The Effect selection changed after the confirmation dialog opened; nothing was deleted.";
			return false;
		}
	}

	string Reason;

	if (!Can_DeleteSelectedValtanPatternEffect(Reason))
	{
		m_strValtanPatternEffectStatus = std::move(Reason);
		return false;
	}

	const VALTAN_PATTERN_EFFECT_SELECTION Selection = m_PendingValtanPatternEffectDeletion.has_value()
														  ? *m_PendingValtanPatternEffectDeletion
														  : *m_SelectedValtanPatternEffect;

	if (VALTAN_PATTERN_EFFECT_SELECTION_KIND::DRAFT_ATTACHED == Selection.eKind)
	{
		return Try_DeleteValtanPatternDraftEffect(Selection);
	}

	if (VALTAN_PATTERN_EFFECT_SELECTION_KIND::PRODUCT_CUE_LINK == Selection.eKind)
	{
		return Try_UnlinkValtanPatternProductEffect(Selection);
	}

	m_strValtanPatternEffectStatus = "The selected Effect kind cannot be deleted here.";

	return false;
}

// m_ValtanUnifiedEffectCaches에서 Selection.strEffectAssetId에 해당하는 항목을 제거한다. CValtanPatternAuthoringEffectDocument가 관리하는 상태의 조회를 Resolve_AuthoringPath에 맡긴다.
bool_t CEffect_Tool::Try_DeleteValtanPatternDraftEffect(const VALTAN_PATTERN_EFFECT_SELECTION& Selection)
{
	const VALTAN_PATTERN_VIEW* pPattern = Find_ValtanPattern(Selection.strPatternId);

	if (nullptr == pPattern || Build_ValtanPatternAggregateEffectAssetId(*pPattern) != Selection.strEffectAssetId)
	{
		m_strValtanPatternEffectStatus = "Draft delete refused a non-canonical Pattern aggregate Effect ID.";
		return false;
	}

	string Error;
	CValtanPatternAuthoringEffectTransaction Transaction;

	if (!Transaction.Try_Acquire(Error))
	{
		m_strValtanPatternEffectStatus = Error;
		return false;
	}

	VALTAN_PATTERN_AUTHORING_EFFECT_DOCUMENT CurrentOwnership;
	string CurrentOwnershipBaseline;

	// 판단 1. ranges::find도 CurrentOwnership를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CValtanPatternAuthoringEffectDocument::Load(CurrentOwnership, CurrentOwnershipBaseline, Error) ||
		CurrentOwnershipBaseline != m_strValtanPatternAuthoringEffectsBaseline)
	{
		m_strValtanPatternEffectStatus =
			"Pattern Effect ownership changed after Refresh; the Draft was preserved. " + Error;
		return false;
	}

	const auto Binding = ranges::find(
		CurrentOwnership.Bindings,
		Selection.strPatternId,
		&VALTAN_PATTERN_AUTHORING_EFFECT_BINDING::strPatternId);

	// 판단 2. CurrentOwnership.Bindings의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Binding == CurrentOwnership.Bindings.end() || Binding->strEffectAssetId != Selection.strEffectAssetId ||
		Binding->strState != "DRAFT_ATTACHED" ||
		Binding->strAuthoringPath !=
			CValtanPatternAuthoringEffectDocument::Build_AuthoringPath(Selection.strEffectAssetId))
	{
		m_strValtanPatternEffectStatus =
			"Draft ownership is not the exact deterministic Pattern binding; no file was deleted.";
		return false;
	}

	const std::filesystem::path EffectPath = CValtanPatternAuthoringEffectDocument::Resolve_AuthoringPath(*Binding);
	EFFECT_DOCUMENT_DESC EffectDocument;

	if (EffectPath.empty() || !CEffectDocumentCodec::Load(EffectPath, EffectDocument, Error) ||
		EffectDocument.strEffectAssetId != Selection.strEffectAssetId)
	{
		m_strValtanPatternEffectStatus =
			"Draft authored file no longer matches its exact ownership; it was preserved. " + Error;
		return false;
	}

	CAuthoritativeProductSourceReadLocks ProductSourceLocks;
	bool_t bFreshProductOwned = false;

	if (!Try_LockAndInspectAuthoritativeProductOwnership(
			Selection.strEffectAssetId,
			ProductSourceLocks,
			bFreshProductOwned,
			Error))
	{
		m_strValtanPatternEffectStatus =
			"Draft delete could not prove fresh Product non-ownership; the Effect was preserved. " + Error;
		return false;
	}

	if (CEffectCatalog::Contains(Selection.strEffectAssetId) || bFreshProductOwned ||
		0u != Count_ProductCueMappings(Selection.strEffectAssetId))
	{
		m_strValtanPatternEffectStatus =
			"Draft delete refused an Effect that is registered or currently used by a Pattern. Remove its Pattern link first.";
		return false;
	}

	const string EffectCanonical = CEffectDocumentCodec::Serialize(EffectDocument);
	VALTAN_PATTERN_AUTHORING_EFFECT_DOCUMENT StagedOwnership = CurrentOwnership;
	StagedOwnership.Bindings.erase(
		StagedOwnership.Bindings.begin() + std::distance(CurrentOwnership.Bindings.begin(), Binding));

	if (!CValtanPatternAuthoringEffectDocument::Validate(StagedOwnership, Error))
	{
		m_strValtanPatternEffectStatus = "Draft ownership removal did not validate; no file was deleted. " + Error;
		return false;
	}

	const string StagedOwnershipCanonical = CValtanPatternAuthoringEffectDocument::Serialize(StagedOwnership);

	if (!CValtanPatternAuthoringEffectDocument::Save_AtomicIfUnchanged(
			StagedOwnership,
			CurrentOwnershipBaseline,
			Error))
	{
		m_strValtanPatternEffectStatus =
			"Draft ownership removal failed; the authored Effect file was preserved. " + Error;
		return false;
	}

	string FileDeleteStatus;

	if (!Remove_EffectDocumentIfCanonical(EffectPath, EffectCanonical, FileDeleteStatus))
	{
		string RollbackStatus;
		const bool_t bOwnershipRestored = CValtanPatternAuthoringEffectDocument::Save_AtomicIfUnchanged(
			CurrentOwnership,
			StagedOwnershipCanonical,
			RollbackStatus);

		(void)Refresh_ValtanPatternAuthoringEffects();
		m_strValtanPatternEffectStatus =
			bOwnershipRestored
				? ("Draft file delete failed and ownership was restored; the Effect was preserved. " + FileDeleteStatus)
				: ("CRITICAL: Draft ownership was removed but the authored file was preserved. Refresh before retrying. File: " +
				   FileDeleteStatus + " Ownership rollback: " + RollbackStatus);
		return false;
	}

	if (m_ActiveDocument.has_value() && m_ActiveDocument->strEffectAssetId == Selection.strEffectAssetId)
	{
		Discard_ActiveDocument();
	}

	m_ValtanUnifiedEffectCaches.erase(Selection.strEffectAssetId);
	m_SelectedValtanPatternEffect.reset();

	const bool_t bOwnershipReloaded = Refresh_ValtanPatternAuthoringEffects();
	const bool_t bDataFilesReloaded = Refresh_DataFiles();

	m_strValtanPatternEffectStatus =
		"Deleted the selected unsaved Pattern Draft ownership and its exact authored Effect file.";

	if (!bOwnershipReloaded || !bDataFilesReloaded)
	{
		m_strValtanPatternEffectStatus += " Files committed, but the current view could not fully refresh.";
	}

	return true;
}

// m_ValtanPatternProductUnlinkOperation가 설정된 경우 false를 반환한다. Operation의 내용을 m_ValtanPatternProductUnlinkOperation로 이동해 보관한다.
bool_t CEffect_Tool::Try_UnlinkValtanPatternProductEffect(const VALTAN_PATTERN_EFFECT_SELECTION& Selection)
{
	if (!Can_MutateValtanView(m_eValtanPatternTreeAdmission))
	{
		m_strValtanPatternEffectStatus =
			"Product Effect unlink requires a freshly ADMITTED Valtan Pattern view; no source transaction was started.";
		return false;
	}

	// 판단 1. 기존 연결 해제 프로그램이 아직 동작 중이면 두 번째 작업을 시작하지 않는다. 실행 도구와 대상 큐들을 확인하고 소유한 프로세스에 요청을 맡긴다.
	if (m_ValtanPatternProductUnlinkOperation.has_value())
	{
		m_strValtanPatternEffectStatus = "A Product Effect unlink transaction is already running.";
		return false;
	}

	const std::filesystem::path ProjectRoot = CProjectDataRoot::Get().parent_path();

	const std::filesystem::path ToolPath =
		ProjectRoot / L"Tools" / L"ValtanPipeline" / L"Remove-ValtanPatternEffectLink.ps1";
	error_code FileError;

	if (ProjectRoot.empty() || !std::filesystem::is_regular_file(ToolPath, FileError) || FileError)
	{
		m_strValtanPatternEffectStatus = "Product Effect unlink tool is missing; no Product source was changed.";
		return false;
	}

	ostringstream CueList;

	for (size_t iCue = 0u; iCue < Selection.CueIds.size(); ++iCue)
	{
		if (0u != iCue)
		{
			CueList << ',';
		}

		CueList << Selection.CueIds[iCue];
	}

	const string CueIds = CueList.str();
	const wstring WidePattern(Selection.strPatternId.begin(), Selection.strPatternId.end());
	const wstring WideEffect(Selection.strEffectAssetId.begin(), Selection.strEffectAssetId.end());
	const wstring WideCueIds(CueIds.begin(), CueIds.end());
	wstring Command = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + ToolPath.wstring() +
					  L"\" -Mode Apply -PatternId \"" + WidePattern + L"\" -EffectAssetId \"" + WideEffect +
					  L"\" -CueIds \"" + WideCueIds + L"\" -RepositoryRoot \"" + ProjectRoot.wstring() + L"\"";
	HANDLE hProcess = nullptr;
	string ProcessStatus;

	if (!Start_OwnedToolProcess(
			std::move(Command),
			ProjectRoot,
			"Valtan Pattern Product Effect unlink",
			hProcess,
			ProcessStatus))
	{
		m_strValtanPatternEffectStatus = ProcessStatus + " No unlink process was started.";
		return false;
	}

	VALTAN_PATTERN_PRODUCT_UNLINK_OPERATION Operation;
	Operation.hProcess = hProcess;
	Operation.iStartedTickMs = GetTickCount64();
	Operation.Selection = Selection;
	m_ValtanPatternProductUnlinkOperation = std::move(Operation);
	m_strValtanPatternEffectStatus =
		"Product Effect unlink is running for " + Selection.strPatternId +
		". All Effects editing is paused until the saved Pattern link is reloaded; the process will not be killed on timeout.";

	return true;
}

// 호출 위치 · CEffect_Tool::Try_CreateValtanPatternEffect
// bPlayAfterOpen 조건이 켜진 경우 그리고 Try_PlayActiveUnifiedEffect 검사를 통과하지 못한 경우 false를 반환한다. EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT 값을 m_eActiveDocumentPreviewIntent에 기록한다.
bool_t CEffect_Tool::Try_OpenValtanPatternDraftEffect(
	const std::filesystem::path& Path,
	const string& strEffectAssetId,
	const VALTAN_PATTERN_VIEW& Pattern,
	const bool_t bPlayAfterOpen)
{
	if (Path.empty() || strEffectAssetId.empty() || !Is_ValtanAllEffectsPattern(Pattern))
	{
		m_strValtanPatternEffectStatus = "Pattern Draft requires one exact Pattern and authored Effect path.";
		return false;
	}

	const bool_t bAlreadyActive = m_ActiveDocument.has_value() &&
								  EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource &&
								  m_ActiveDocument->strEffectAssetId == strEffectAssetId;
	const bool_t bPreserveAuthoringPivot =
		bAlreadyActive && EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT == m_eActiveDocumentPreviewIntent &&
		m_strActiveValtanPatternDraftId == Pattern.strPatternId;

	if (!bAlreadyActive)
	{
		UNIFIED_EFFECT_CACHE& Cache = m_ValtanUnifiedEffectCaches[strEffectAssetId];

		if (!Refresh_UnifiedEffectCache(Cache, Path, strEffectAssetId) || !Cache.bValid ||
			(bPlayAfterOpen && !Cache.bDrawable))
		{
			m_strValtanPatternEffectStatus =
				Cache.strStatus.empty() ? "Pattern Draft Effect is not ready for this operation." : Cache.strStatus;
			return false;
		}

		if (!Try_LoadDocumentPath(
				Path,
				EFFECT_DOCUMENT_SOURCE::AUTHORED,
				strEffectAssetId,
				EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT))
		{
			if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == Path &&
				m_PendingDocumentLoad->strSelectionId == strEffectAssetId)
			{
				m_PendingDocumentLoad->strValtanPatternId = Pattern.strPatternId;
				m_PendingDocumentLoad->eValtanPatternPreviewPath = "VALTAN_DASH_CHARGE" == Pattern.strPatternId
																	   ? m_eValtanDashAuthoringTimelinePath
																	   : VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
				m_PendingDocumentLoad->bPlayCompleteAfterLoad = bPlayAfterOpen;
			}

			return false;
		}
	}
	else if (bPlayAfterOpen && !m_bActiveDocumentDrawable)
	{
		m_strValtanPatternEffectStatus = "Create and bind at least one drawable Element before Pattern Draft Play.";
		return false;
	}

	if (bAlreadyActive)
	{
		Release_WorldPreview(true);
	}

	m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT;
	m_strActiveValtanPatternDraftId = Pattern.strPatternId;
	m_eActiveValtanPatternDraftPreviewPath = "VALTAN_DASH_CHARGE" == Pattern.strPatternId
												 ? m_eValtanDashAuthoringTimelinePath
												 : VALTAN_PATTERN_PREVIEW_PATH::NORMAL;

	if (!bPreserveAuthoringPivot)
	{
		m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT;
		m_Preview.strPreviewAnchorSlotId.clear();
		Copy_Buffer(
			m_Preview.PreviewAnchorBuffer.data(),
			m_Preview.PreviewAnchorBuffer.size(),
			m_Preview.strPreviewAnchorSlotId);
	}

	// 판단 1. Set_SynchronizedAnimationPaused도 true를 사용하므로 먼저 Prepare_ActiveValtanPatternDraftTimeline의
	// 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Prepare_ActiveValtanPatternDraftTimeline(true))
	{
		m_strValtanPatternEffectStatus = m_Preview.strPreviewAnimationStatus;
		return false;
	}

	if (bPlayAfterOpen && !Try_PlayActiveUnifiedEffect())
	{
		Set_SynchronizedAnimationPaused(true);
		m_strValtanPatternEffectStatus =
			m_Preview.strStatus.empty() ? "Pattern Draft Effect preview could not start." : m_Preview.strStatus;
		return false;
	}

	m_strValtanPatternEffectStatus =
		bPlayAfterOpen ? ("Playing Pattern Draft Effect + animation from t=0: " + Pattern.strPatternId)
					   : ("Opened Pattern Draft with its animation paused at t=0: " + Pattern.strPatternId);

	return true;
}

// 호출 위치 · CEffect_Tool::Try_OpenValtanPatternDraftEffect
// pPattern가 null인 경우 또는 Is_ValtanAllEffectsPattern(*pPattern) 검사를 통과하지 못한 경우 false를 반환한다. 0.f 값을 m_Preview.fTimeSeconds에 대응시켜 기록한다.
bool_t CEffect_Tool::Prepare_ActiveValtanPatternDraftTimeline(const bool_t bPaused)
{
	if (!m_ActiveDocument.has_value() ||
		EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT != m_eActiveDocumentPreviewIntent ||
		m_strActiveValtanPatternDraftId.empty())
	{
		m_Preview.strPreviewAnimationStatus = "Valtan Pattern Draft has no preserved pattern identity.";
		return false;
	}

	const VALTAN_PATTERN_VIEW* pPattern = Find_ValtanPattern(m_strActiveValtanPatternDraftId);

	// 판단 1. pPattern의 멤버 strPatternId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pPattern || !Is_ValtanAllEffectsPattern(*pPattern))
	{
		m_Preview.strPreviewAnimationStatus =
			"Valtan Pattern Draft owner is no longer in the current split-owned playable inventory: " +
			m_strActiveValtanPatternDraftId;
		return false;
	}

	vector<VALTAN_CLIP_OCCURRENCE_VIEW> Clips;
	uint32_t iTimelineDurationMs = 0u;
	string Error;

	// 판단 2. Play_ValtanStageSequence도 Clips를 사용하므로 먼저 Build_ValtanAuthoringTimeline의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Build_ValtanAuthoringTimeline(
			*pPattern,
			m_eActiveValtanPatternDraftPreviewPath,
			Clips,
			iTimelineDurationMs,
			Error))
	{
		m_Preview.strPreviewAnimationStatus = "Valtan Pattern Draft timeline could not be built: " + Error;
		return false;
	}

	/* An aggregate Pattern Draft is not a published cue occurrence. It owns the
	   complete selected Pattern clock and starts its authored Effect at t=0 while
	   reusing the same ordered occurrence sampler as Product previews. */
	Clear_ProductCuePreview();
	Reset_ValtanBossPatternTransformHistory();
	m_iValtanWorldOwnerStageDurationMs = iTimelineDurationMs;
	m_iValtanReferenceEffectStartMs = 0u;
	m_Preview.fTimeSeconds = 0.f;
	Recalculate_PreviewDuration();

	if (!Play_ValtanStageSequence(Clips))
	{
		if (m_Preview.strPreviewAnimationStatus.empty())
		{
			m_Preview.strPreviewAnimationStatus =
				"Valtan Pattern Draft could not stage its ordered animation sequence.";
		}

		return false;
	}

	Set_SynchronizedAnimationPaused(bPaused);
	m_Preview.strPreviewAnimationStatus = "Valtan Pattern Draft bound at t=0: " + pPattern->strPatternId + " | " +
										  std::to_string(Clips.size()) + " occurrences | " +
										  std::to_string(iTimelineDurationMs) + " ms";

	return true;
}

bool CEffect_Tool::Open_ValtanStandaloneDocument(
	const std::filesystem::path& Path, const string& strEffectAssetId, string Reason)
{
	if (!Try_LoadDocumentPath(Path, EFFECT_DOCUMENT_SOURCE::AUTHORED, strEffectAssetId))
	{
		// 판단 1. 문서를 즉시 여는 경우와 같은 파일이 비동기 로드 대기 중인 경우를 구분한다. 실제로 준비된 문서에서만 시퀀서 선택을 맞춘다.
		if (m_PendingDocumentLoad && m_PendingDocumentLoad->Path == Path &&
			m_PendingDocumentLoad->strSelectionId == strEffectAssetId)
		{
			m_PendingDocumentLoad->strPreviewSourceError = Reason;
		}

		m_Preview.strStatus = m_strDocumentStatus;
		return false;
	}

	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Set_EffectTimelineSourceError(
			{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strEffectAssetId},
			Reason);
	}

	m_Preview.strStatus = Reason;
	m_strDocumentStatus += " Preview source unavailable: " + Reason;

	return true;
}

bool_t CEffect_Tool::Try_OpenValtanStandaloneEffect(const std::filesystem::path& Path, const string& strEffectAssetId)
{
	if (Path.empty() || strEffectAssetId.empty())
	{
		m_Preview.strStatus = "Standalone Valtan Effect has no exact authored source path.";
		return false;
	}

	// 판단 1. 원본 Effect의 편집과 모델/애니메이션의 준비 결과는 별개다.
	// source metadata가 없더라도 동일 ID의 파일만 열고 preview 오류를 보존한다.

	if (!m_bValtanPatternTreeLoadAttempted)
	{
		(void)Refresh_ValtanPatternTree();
	}

	if (strEffectAssetId.starts_with("effect.valtan.action.") && strEffectAssetId.ends_with(".full.restore"))
	{
		/* Library entry uses the restored source clip even without a Product
		   pattern owner. Its effect notifies already use this source clock. */
		VALTAN_FULL_RESTORE_CLIP_INDEX SourceClips;

		if (!CValtanPatternTree::Load_FullRestoreSourceClips(
				CProjectDataRoot::Resolve("Effects/ValtanFullRestoreAnimations.json"),
				SourceClips,
				m_strValtanFullRestoreSourceStatus,
				true))
		{
			return Open_ValtanStandaloneDocument(Path, strEffectAssetId, m_strValtanFullRestoreSourceStatus);
		}

		// Keep this optional editor override out of the source-matching cache.
		const auto Entry = SourceClips.find(strEffectAssetId);

		if (Entry == SourceClips.end() || Entry->second.size() != 1u)
		{
			return Open_ValtanStandaloneDocument(
				Path,
				strEffectAssetId,
				"Full Restore requires one verified source animation clip: " + strEffectAssetId);
		}

		VALTAN_PRODUCT_PREVIEW Preview;
		Preview.bEditorSourceClip = true;
		Preview.Clip = Entry->second.front();
		Preview.TimelineClips = Entry->second;
		Preview.iTimelineDurationMs = Preview.Clip.iAuthoringWallMs;
		Preview.Cue.strEffectAssetId = strEffectAssetId;
		Preview.Cue.strClipOccurrenceId = Preview.Clip.strClipOccurrenceId;
		Preview.Cue.strOccurrenceId = Preview.Clip.strClipOccurrenceId;
		Preview.Cue.strAnchorSlotId = "root";
		Preview.Cue.iStageDurationMs = Preview.iTimelineDurationMs;
		Preview.Cue.eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE;
		Preview.Cue.strScalePolicy = "ARENA_ABSOLUTE";
		Preview.Cue.bHasExplicitScalePolicy = true;
		return Try_OpenValtanAuthoredEffect(Path, strEffectAssetId, Preview, false);
	}

	UNIFIED_EFFECT_CACHE& Cache = m_ValtanUnifiedEffectCaches[strEffectAssetId];

	if (!Refresh_UnifiedEffectCache(Cache, Path, strEffectAssetId) || !Cache.bValid)
	{
		m_Preview.strStatus = Cache.strStatus;
		return false;
	}

	const bool_t bAlreadyActive = m_ActiveDocument.has_value() &&
								  m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
								  m_ActiveDocument->strEffectAssetId == strEffectAssetId;

	if (!bAlreadyActive)
	{
		const bool_t bLoaded = Try_LoadDocumentPath(
			Path,
			EFFECT_DOCUMENT_SOURCE::AUTHORED,
			strEffectAssetId,
			EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT);

		if (!bLoaded)
		{
			m_Preview.strStatus = m_strDocumentStatus;
		}

		return bLoaded;
	}

	/* Active drafts are previewed without reloading the disk document. Stage
	   the dedicated static target before changing active preview ownership. */
	if (!Prepare_ValtanStandaloneEffectTarget())
	{
		// 판단 2. 같은 문서의 미저장 Detail은 다시 읽지 않는다. 모델 실패는 재생만 잠근다.
		m_Preview.strStatus = m_Preview.strPreviewAnimationStatus;

		if (m_Sequencer.pSequencer)
		{
			m_Sequencer.pSequencer->Set_EffectTimelineSourceError(
				{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strEffectAssetId},
				m_Preview.strStatus);
		}

		m_strDocumentStatus = "Effect is open for editing. Preview target unavailable: " + m_Preview.strStatus;
		return true;
	}

	Release_WorldPreview(true);
	m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT;
	m_strActiveValtanPatternDraftId.clear();
	m_eActiveValtanPatternDraftPreviewPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;

	return true;
}

// m_pCharacterPreviewPanel가 null인 경우 false를 반환한다. EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT 값을 m_Preview.ePreviewPivotKind에 기록한다. pModel->Play_Animation에 0.f를 인자로 전달한다.
bool_t CEffect_Tool::Prepare_ValtanStandaloneEffectTarget()
{
	// 판단 1. m_pCharacterPreviewPanel의 멤버 Select_TargetAsset에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCharacterPreviewPanel)
	{
		m_Preview.strPreviewAnimationStatus = "Standalone Valtan Effect requires the Model View panel.";
		return false;
	}

	if ((nullptr == CAnimationTargetService::Resolve_Boss() ||
		 CAnimationTargetService::Resolve_AssetName() != VALTAN_ANIMATION_ASSET_NAME) &&
		!m_pCharacterPreviewPanel->Select_TargetAsset(VALTAN_ANIMATION_ASSET_NAME))
	{
		m_Preview.strPreviewAnimationStatus =
			"Standalone Valtan Effect could not stage its dedicated Model View target.";
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	if (nullptr == CAnimationTargetService::Resolve_Boss() || nullptr == pModel)
	{
		m_Preview.strPreviewAnimationStatus = "Standalone Valtan Effect target did not expose a boss model.";
		return false;
	}

	/* Pause the concrete model before clearing sequence ownership. The generic
	   pause helper intentionally ignores an empty/stale sequence generation. */
	if (!pModel->Set_Animation(VALTAN_STANDALONE_STATIC_CLIP, true))
	{
		pModel->Set_Animation(0u, true);
	}

	pModel->Play_Animation(0.f);
	pModel->Set_AnimationSpeed(1.f);
	pModel->Set_AnimPaused(true);
	Reset_SynchronizedAnimationSequence();
	Reset_ValtanBossPatternTransformHistory();
	Clear_ProductCuePreview();
	m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT;
	m_Preview.strPreviewAnchorSlotId.clear();
	Copy_Buffer(
		m_Preview.PreviewAnchorBuffer.data(),
		m_Preview.PreviewAnchorBuffer.size(),
		m_Preview.strPreviewAnchorSlotId);
	m_Preview.bPreviewVisibleRequested = false;
	m_Preview.bPlaying = false;
	m_Preview.strPreviewAnimationStatus = "Standalone Valtan Effect mode: static model root, no animation timeline.";

	return true;
}

// 지정 경로와 에셋 ID로 발탄 독립 이펙트를 먼저 연 뒤 활성 통합 이펙트의 재생 경로를 실행한다.
bool_t CEffect_Tool::Try_PlayValtanStandaloneEffect(const std::filesystem::path& Path, const string& strEffectAssetId)
{
	if (!Try_OpenValtanStandaloneEffect(Path, strEffectAssetId))
	{
		if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == Path &&
			m_PendingDocumentLoad->strSelectionId == strEffectAssetId &&
			(m_PendingDocumentLoad->ePreviewIntent == EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT ||
			 m_PendingDocumentLoad->ValtanProductPreview.has_value()))
		{
			m_PendingDocumentLoad->bPlayCompleteAfterLoad = true;
		}

		return false;
	}

	return Try_PlayActiveUnifiedEffect();
}

// bAlreadyActive 조건이 켜진 경우 그리고 Has_UnsavedWork 검사를 통과한 경우 false를 반환한다. Preview의 내용을 m_ValtanCombatObjectIndependentPreview로 이동해 보관한다. 0.f 값을 m_Preview.fTimeSeconds에 대응시켜 기록한다.
bool_t CEffect_Tool::Try_PlayValtanCombatObjectIndependentEffect(
	const std::filesystem::path& Path,
	const VALTAN_INDEPENDENT_EFFECT_VIEW& Effect,
	const VALTAN_PATTERN_VIEW& OwnerPattern)
{
	if (Path.empty() || Effect.strEffectAssetId.empty() || "SERVER_COMBAT_OBJECT" != Effect.strOwnership ||
		Effect.strOwnerPatternId != OwnerPattern.strPatternId)
	{
		m_Preview.strStatus = "Independent combat-object preview lost its exact Product owner.";
		return false;
	}

	const VALTAN_STAGE_VIEW* pOwnerStage = nullptr;
	size_t iOwnerStageMatches = 0u;

	for (const VALTAN_STAGE_VIEW& Stage : OwnerPattern.Stages)
	{
		if (Stage.strStageId == Effect.strOwnerStageId)
		{
			pOwnerStage = &Stage;
			++iOwnerStageMatches;
		}
	}

	const VALTAN_COMBAT_OBJECT_EFFECT_VIEW* pCombatObject = nullptr;
	size_t iCombatObjectMatches = 0u;

	// 판단 1. pOwnerStage의 참조를 얻은 경우에만 멤버 CombatObjectEffects에 접근한다.
	if (nullptr != pOwnerStage)
	{
		for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Candidate : pOwnerStage->CombatObjectEffects)
		{
			if (Candidate.strCombatObjectArchetypeId == Effect.strCombatObjectArchetypeId &&
				Candidate.strClientVisualId == Effect.strClientVisualId &&
				Candidate.strEffectAssetId == Effect.strEffectAssetId)
			{
				pCombatObject = &Candidate;
				++iCombatObjectMatches;
			}
		}
	}

	// 판단 2. pOwnerStage의 멤버 strStageId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (1u != iOwnerStageMatches || nullptr == pOwnerStage || 1u != iCombatObjectMatches || nullptr == pCombatObject ||
		"ENTER" != pCombatObject->strTrigger ||
		("BOSS_RELATIVE" != pCombatObject->strVolleyPolicy && "ARENA_CENTER" != pCombatObject->strVolleyPolicy) ||
		"RADIAL" != pCombatObject->strVolleyLayout || 0u == pCombatObject->iSpawnValue ||
		0u == pCombatObject->iLifetimeMs || pCombatObject->iLifetimeMs > pOwnerStage->iDurationMs)
	{
		m_Preview.strStatus =
			"Independent combat-object preview requires one exact boss-relative radial Product lifecycle.";
		return false;
	}

	UNIFIED_EFFECT_CACHE& Cache = m_ValtanUnifiedEffectCaches[Effect.strEffectAssetId];

	if (!Refresh_UnifiedEffectCache(Cache, Path, Effect.strEffectAssetId) || !Cache.bValid || !Cache.bDrawable)
	{
		m_Preview.strStatus = Cache.strStatus;
		return false;
	}

	const bool_t bAlreadyActive = m_ActiveDocument.has_value() &&
								  EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource &&
								  m_ActiveDocument->strEffectAssetId == Effect.strEffectAssetId;

	if (bAlreadyActive && Has_UnsavedWork())
	{
		m_Preview.strStatus =
			"Save or discard Current Effect changes before Product-owned combat-object lifecycle preview.";
		return false;
	}

	if (!bAlreadyActive && !Try_LoadDocumentPath(
							   Path,
							   EFFECT_DOCUMENT_SOURCE::AUTHORED,
							   Effect.strEffectAssetId,
							   EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT))
	{
		if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == Path &&
			m_PendingDocumentLoad->strSelectionId == Effect.strEffectAssetId)
		{
			m_PendingDocumentLoad->strValtanPatternId = OwnerPattern.strPatternId;
			m_PendingDocumentLoad->strValtanIndependentEffectId = Effect.strIndependentEffectId;
			m_PendingDocumentLoad->bPlayCompleteAfterLoad = true;
		}

		return false;
	}

	Release_WorldPreview(true);

	if (!Prepare_ValtanStandaloneEffectTarget())
	{
		m_Preview.strStatus = m_Preview.strPreviewAnimationStatus;
		return false;
	}

	const shared_ptr<CValtan> pBoss = CAnimationTargetService::Resolve_Boss();

	// 판단 3. pBoss의 멤버 Stage_LocalPatternAuthoringPreview에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pBoss)
	{
		m_Preview.strStatus = "Independent combat-object preview target did not expose Valtan.";
		return false;
	}

	string StageStatus;

	if (!pBoss->Stage_LocalPatternAuthoringPreview(OwnerPattern, StageStatus))
	{
		m_Preview.strStatus = "Independent combat-object Product staging failed: " + StageStatus;
		return false;
	}

	VALTAN_COMBAT_OBJECT_INDEPENDENT_PREVIEW Preview;
	Preview.strIndependentEffectId = Effect.strIndependentEffectId;
	Preview.strEffectAssetId = Effect.strEffectAssetId;
	Preview.strOwnerPatternId = OwnerPattern.strPatternId;
	Preview.strOwnerStageId = pOwnerStage->strStageId;
	Preview.strOwnerActionId = pOwnerStage->strActionId;
	Preview.iInstanceCount = pCombatObject->iSpawnValue;
	Preview.iLifetimeMs = pCombatObject->iLifetimeMs;
	Preview.iTimelineDurationMs = (std::max)(pOwnerStage->iDurationMs, pCombatObject->iLifetimeMs);
	Preview.iTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	Preview.pBoss = pBoss;
	m_ValtanCombatObjectIndependentPreview = std::move(Preview);
	m_pCharacterPreviewPanel->Set_SessionLock(
		CHARACTER_PREVIEW_LOCK_OWNER::EFFECT_TOOL,
		true,
		"Stop the independent combat-object preview before another Tool changes the locked Valtan target.");
	m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::WORLD;
	m_Preview.strPreviewAnchorSlotId.clear();
	Copy_Buffer(
		m_Preview.PreviewAnchorBuffer.data(),
		m_Preview.PreviewAnchorBuffer.size(),
		m_Preview.strPreviewAnchorSlotId);
	m_iValtanWorldOwnerStageDurationMs = m_ValtanCombatObjectIndependentPreview->iTimelineDurationMs;
	m_iValtanReferenceEffectStartMs = 0u;
	m_Preview.fTimeSeconds = 0.f;
	Recalculate_PreviewDuration();
	m_Preview.bPreviewVisibleRequested = true;
	m_Preview.bPlaying = true;

	if (!Sync_ValtanCombatObjectIndependentPreview(true))
	{
		const string Failure = m_Preview.strStatus;

		Clear_ValtanCombatObjectIndependentPreview();
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.bPlaying = false;
		m_Preview.strStatus = Failure;
		return false;
	}

	m_Preview.strPreviewAnimationStatus =
		"Valtan IDLE is paused; only the Server-owned combat-object lifecycle is sampled.";

	return true;
}

// 호출 위치 · CEffect_Tool::Try_PlayValtanCombatObjectIndependentEffect
// m_ValtanCombatObjectIndependentPreview가 설정되지 않은 경우 false를 반환한다. 입력 bResetTransport와 m_Preview.fTimeSeconds, Status를 pBoss->Apply_LocalCombatObjectAuthoringPreviewSample에 전달한다.
bool_t CEffect_Tool::Sync_ValtanCombatObjectIndependentPreview(const bool_t bResetTransport)
{
	// 판단 1. m_ValtanCombatObjectIndependentPreview의 멤버 pBoss에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ValtanCombatObjectIndependentPreview.has_value())
	{
		return false;
	}

	const shared_ptr<CValtan> pBoss = m_ValtanCombatObjectIndependentPreview->pBoss.lock();
	const shared_ptr<CValtan> pCurrentBoss = CAnimationTargetService::Resolve_Boss();
	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();
	const char_t* const pCurrentAnimation =
		nullptr == pModel ? nullptr : pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex());

	if (nullptr == pBoss || pCurrentBoss != pBoss ||
		m_ValtanCombatObjectIndependentPreview->iTargetGeneration !=
			CAnimationTargetService::Resolve_TargetGeneration() ||
		nullptr == pCurrentAnimation || string_view(pCurrentAnimation) != VALTAN_STANDALONE_STATIC_CLIP ||
		!m_ActiveDocument.has_value() ||
		m_ActiveDocument->strEffectAssetId != m_ValtanCombatObjectIndependentPreview->strEffectAssetId)
	{
		m_Preview.strStatus = "Independent combat-object preview lost its locked Valtan target generation.";
		return false;
	}

	pModel->Set_AnimPaused(true);

	string Status;

	if (!pBoss->Apply_LocalCombatObjectAuthoringPreviewSample(
			m_ValtanCombatObjectIndependentPreview->strOwnerActionId,
			m_Preview.fTimeSeconds,
			bResetTransport,
			Status))
	{
		m_Preview.strStatus = Status.empty() ? "Independent combat-object lifecycle sample failed." : Status;
		return false;
	}

	m_Preview.strStatus = Status + " IDLE owner | authored lifetime " +
						  std::to_string(m_ValtanCombatObjectIndependentPreview->iLifetimeMs) + " ms.";

	return true;
}

// m_ValtanCombatObjectIndependentPreview의 참조를 해제한다. m_iValtanReferenceEffectStartMs를 0u로 되돌린다.
void CEffect_Tool::Clear_ValtanCombatObjectIndependentPreview()
{
	if (!m_ValtanCombatObjectIndependentPreview.has_value())
	{
		return;
	}

	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const shared_ptr<CValtan> pBoss = m_ValtanCombatObjectIndependentPreview->pBoss.lock())
	{
		pBoss->Reset_LocalPatternPresentationSample();
	}

	m_ValtanCombatObjectIndependentPreview.reset();
	m_iValtanWorldOwnerStageDurationMs = 0u;
	m_iValtanReferenceEffectStartMs = 0u;

	// 판단 2. m_pCharacterPreviewPanel의 참조를 얻은 경우에만 멤버 Set_SessionLock에 접근한다.
	if (nullptr != m_pCharacterPreviewPanel)
	{
		m_pCharacterPreviewPanel->Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER::EFFECT_TOOL, false, {});
	}
}

// CValtanPatternAuthoringEffectDocument::Load( Staged, Baseline, Status) 검사를 통과하지 못한 경우 false를 반환한다. Staged의 내용을 m_ValtanPatternAuthoringEffects로 이동해 보관한다.
bool_t CEffect_Tool::Refresh_ValtanPatternAuthoringEffects()
{
	m_bValtanPatternAuthoringEffectsLastRefreshSucceeded = false;
	VALTAN_PATTERN_AUTHORING_EFFECT_DOCUMENT Staged;
	string Baseline;
	string Status;

	if (!CValtanPatternAuthoringEffectDocument::Load(Staged, Baseline, Status))
	{
		m_strValtanPatternAuthoringEffectsStatus =
			m_bValtanPatternAuthoringEffectsLoaded
				? ("Valtan pattern Effect binding reload preserved the previous view: " + Status)
				: Status;
		return false;
	}

	for (const VALTAN_PATTERN_AUTHORING_EFFECT_BINDING& Binding : Staged.Bindings)
	{
		const VALTAN_PATTERN_VIEW* pPattern = Find_ValtanPattern(Binding.strPatternId);
		const bool_t bIndependentCollision =
			(ranges::find(
				 m_ValtanPatternTree.IndependentEffects,
				 Binding.strEffectAssetId,
				 &VALTAN_INDEPENDENT_EFFECT_VIEW::strEffectAssetId) != m_ValtanPatternTree.IndependentEffects.end());
		const std::filesystem::path AuthoredPath =
			CValtanPatternAuthoringEffectDocument::Resolve_AuthoringPath(Binding);

		if (nullptr == pPattern || !Is_ValtanAllEffectsPattern(*pPattern) || bIndependentCollision ||
			AuthoredPath.empty() || Binding.strState != "DRAFT_ATTACHED" ||
			Binding.strAuthoringPath !=
				CValtanPatternAuthoringEffectDocument::Build_AuthoringPath(Binding.strEffectAssetId) ||
			CEffectCatalog::Contains(Binding.strEffectAssetId))
		{
			m_strValtanPatternAuthoringEffectsStatus =
				"Valtan Draft Effect binding is outside the playable inventory, collides with Product ownership, or has no exact Draft path: " +
				Binding.strPatternId + " / " + Binding.strEffectAssetId;
			return false;
		}

		EFFECT_DOCUMENT_DESC DraftDocument;
		string DraftError;

		// 판단 1. 발탄 패턴과 연결된 항목마다 저작 파일과 연결 자산 ID를 대조한다. 잘못된 문서가 있으면 임시 목록을 성공 결과로 바꾸지 않고 원인을 남긴다.
		if (!CEffectDocumentCodec::Load(AuthoredPath, DraftDocument, DraftError) ||
			DraftDocument.strEffectAssetId != Binding.strEffectAssetId)
		{
			m_strValtanPatternAuthoringEffectsStatus =
				"Valtan Draft Effect file does not match its exact sidecar ID/path: " + Binding.strPatternId + " / " +
				Binding.strEffectAssetId + (DraftError.empty() ? string{} : " | " + DraftError);
			return false;
		}
	}

	m_ValtanPatternAuthoringEffects = std::move(Staged);
	m_strValtanPatternAuthoringEffectsBaseline = std::move(Baseline);
	m_strValtanPatternAuthoringEffectsStatus =
		"Loaded " + std::to_string(Staged.Bindings.size()) +
		" exact Draft Effect binding(s); Product Catalog ownership is not required.";
	m_bValtanPatternAuthoringEffectsLoaded = true;
	m_bValtanPatternAuthoringEffectsLastRefreshSucceeded = true;

	return true;
}

// 호출 위치 · CEffect_Tool::Matches_ValtanPatternSearch
// m_ValtanPatternAuthoringEffects.Bindings에서 strPatternId 값이 strPatternId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::VALTAN_PATTERN_AUTHORING_EFFECT_BINDING* CEffect_Tool::Find_ValtanPatternAuthoringEffect(
	const string& strPatternId) const
{
	const auto Found = ranges::find(
		m_ValtanPatternAuthoringEffects.Bindings,
		strPatternId,
		&VALTAN_PATTERN_AUTHORING_EFFECT_BINDING::strPatternId);

	return Found == m_ValtanPatternAuthoringEffects.Bindings.end() ? nullptr : &*Found;
}

// 호출 위치 · CEffect_Tool::Refresh_ValtanPatternTree
// pGroup->begin()에서 strPatternId 값이 strPatternId와 일치하는 항목을 찾는다.
const Client::VALTAN_PATTERN_VIEW* CEffect_Tool::Find_ValtanPattern(const string& strPatternId) const
{
	// 판단 1. 조건을 만족한 시점의 반환값은 &*Found이다. 끝까지 순회한 뒤의 반환값은 nullptr이다.
	for (const vector<VALTAN_PATTERN_VIEW>* pGroup : {&m_ValtanPatternTree.Gimmicks, &m_ValtanPatternTree.Rotation})
	{
		const auto Found = ranges::find(*pGroup, strPatternId, &VALTAN_PATTERN_VIEW::strPatternId);

		if (Found != pGroup->end())
		{
			return &*Found;
		}
	}

	return nullptr;
}

bool_t CEffect_Tool::Is_ValtanAllEffectsPattern(const VALTAN_PATTERN_VIEW& Pattern) const
{
	return m_ValtanToolTestInventory.Contains(Pattern.strPatternId);
}

// Pattern에 “effect.” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
string CEffect_Tool::Build_ValtanPatternAggregateEffectAssetId(const VALTAN_PATTERN_VIEW& Pattern) const
{
	return Pattern.strActionId.empty() ? string{} : "effect." + Pattern.strActionId;
}

// strSearch가 비어 있는 경우 true를 반환한다. Find_ValtanPatternAuthoringEffect에 Pattern.strPatternId를 인자로 전달한다.
bool_t CEffect_Tool::Matches_ValtanPatternSearch(const VALTAN_PATTERN_VIEW& Pattern, const string& strSearch) const
{
	// 판단 1. strSearch에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (strSearch.empty())
	{
		return true;
	}

	if (Contains_NoCase(Pattern.strPatternId, strSearch) || Contains_NoCase(Pattern.strDisplayName, strSearch) ||
		Contains_NoCase(Pattern.strActionId, strSearch))
	{
		return true;
	}

	for (const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Source : m_ValtanExactAuthoredSources)
	{
		string CreationPattern;
		const auto Label = m_ValtanEffectAuthoringLabels.find(Source.strEffectAssetId);

		if (Try_GetValtanCreationPattern(Source.strEffectAssetId, CreationPattern) &&
			CreationPattern == Pattern.strPatternId &&
			(Contains_NoCase(Source.strEffectAssetId, strSearch) ||
			 (Label != m_ValtanEffectAuthoringLabels.end() && Contains_NoCase(Label->second.strSearchText, strSearch))))
		{
			return true;
		}

		if (CValtanPatternTree::Matches_FullRestoreSource(
				Pattern,
				Source.strEffectAssetId,
				m_ValtanFullRestoreSourceClips) &&
			(Contains_NoCase(Source.strEffectAssetId, strSearch) || Contains_NoCase("FULL RESTORE", strSearch) ||
			 Contains_NoCase(
				 CValtanPatternTree::Describe_EffectResource(
					 m_ValtanPatternTree,
					 Source.strEffectAssetId,
					 {},
					 m_ValtanFullRestoreSourceClips),
				 strSearch)))
		{
			return true;
		}
	}

	const VALTAN_PATTERN_AUTHORING_EFFECT_BINDING* pBinding = Find_ValtanPatternAuthoringEffect(Pattern.strPatternId);

	// 판단 2. pBinding의 참조를 얻은 경우에만 멤버 strEffectAssetId에 접근한다.
	if (nullptr != pBinding)
	{
		if (Contains_NoCase(pBinding->strEffectAssetId, strSearch) ||
			Contains_NoCase(pBinding->strAuthoringPath, strSearch))
		{
			return true;
		}
	}

	// 판단 3. Pattern.Stages의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
	{
		if (Contains_NoCase(Stage.strStageId, strSearch) || Contains_NoCase(Stage.strActionId, strSearch) ||
			Contains_NoCase(Stage.strHitShape, strSearch))
		{
			return true;
		}

		for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : Stage.ClipOccurrences)
		{
			if (Contains_NoCase(Clip.strClipOccurrenceId, strSearch) || Contains_NoCase(Clip.strClipName, strSearch) ||
				Contains_NoCase(Clip.strMappingBasis, strSearch))
			{
				return true;
			}

			for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Clip.ProductCues)
			{
				if (Contains_NoCase(Cue.strBindingId, strSearch) || Contains_NoCase(Cue.strOccurrenceId, strSearch) ||
					Contains_NoCase(Cue.strEffectAssetId, strSearch) ||
					Contains_NoCase(Cue.strV1EffectAssetId, strSearch) ||
					Contains_NoCase(
						CValtanPatternTree::Describe_EffectResource(
							m_ValtanPatternTree,
							Cue.strEffectAssetId,
							{},
							m_ValtanFullRestoreSourceClips),
						strSearch))
				{
					return true;
				}
			}
		}

		for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Stage.ProductCues)
		{
			if (Contains_NoCase(Cue.strBindingId, strSearch) || Contains_NoCase(Cue.strOccurrenceId, strSearch) ||
				Contains_NoCase(Cue.strEffectAssetId, strSearch) ||
				Contains_NoCase(Cue.strV1EffectAssetId, strSearch) ||
				Contains_NoCase(
					CValtanPatternTree::Describe_EffectResource(
						m_ValtanPatternTree,
						Cue.strEffectAssetId,
						{},
						m_ValtanFullRestoreSourceClips),
					strSearch))
			{
				return true;
			}
		}

		for (const VALTAN_STAGE_EFFECT_VIEW& Effect : Stage.Effects)
		{
			if (Contains_NoCase(Effect.strEffectAssetId, strSearch))
			{
				return true;
			}
		}

		for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Effect : Stage.CombatObjectEffects)
		{
			if (Contains_NoCase(Effect.strCombatObjectArchetypeId, strSearch) ||
				Contains_NoCase(Effect.strClientVisualId, strSearch) ||
				Contains_NoCase(Effect.strEffectAssetId, strSearch))
			{
				return true;
			}
		}
	}

	return false;
}

// 검색어가 비면 전체 독립 이펙트를 허용한다. 나머지는 이름·에셋 ID·소유 패턴/단계·트리거 등 표시 필드의 대소문자 무관 부분 일치로 거른다.
bool_t CEffect_Tool::Matches_ValtanIndependentEffectSearch(
	const VALTAN_INDEPENDENT_EFFECT_VIEW& Effect, const string& strSearch) const
{
	return strSearch.empty() || Contains_NoCase(Effect.strIndependentEffectId, strSearch) ||
		   Contains_NoCase(Effect.strDisplayName, strSearch) || Contains_NoCase(Effect.strEffectAssetId, strSearch) ||
		   Contains_NoCase(Effect.strOwnership, strSearch) || Contains_NoCase(Effect.strOwnerPatternId, strSearch) ||
		   Contains_NoCase(Effect.strOwnerStageId, strSearch) || Contains_NoCase(Effect.strTriggerPolicy, strSearch) ||
		   Contains_NoCase(Effect.strCombatObjectArchetypeId, strSearch) ||
		   Contains_NoCase(Effect.strClientVisualId, strSearch) ||
		   Contains_NoCase(Effect.strEffectCueBindingId, strSearch);
}

// 호출 위치 · CEffect_Tool::Build_ValtanProductPreview
// 입력 ePath로 임시 결과 StagedClips를 구성한다. 검증에 성공했을 때 완성한 값을 OutClips로 옮긴다.
bool_t CEffect_Tool::Build_ValtanAuthoringTimeline(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_PATTERN_PREVIEW_PATH ePath,
	vector<VALTAN_CLIP_OCCURRENCE_VIEW>& OutClips,
	uint32_t& iOutDurationMs,
	string& strOutError) const
{
	OutClips.clear();
	iOutDurationMs = 0u;
	strOutError.clear();

	if (!Pattern.bAuthoringMasterManaged || Pattern.Stages.empty())
	{
		strOutError = "This pattern is not managed by the joined Valtan gameplay/presentation sources.";
		return false;
	}

	vector<const VALTAN_STAGE_VIEW*> StagePath;

	if (!CValtanPatternTree::Build_PreviewStagePath(Pattern, ePath, StagePath, strOutError))
	{
		return false;
	}

	uint64_t iTimelineDurationMs = 0u;
	vector<VALTAN_CLIP_OCCURRENCE_VIEW> StagedClips;

	// 판단 1. StagedClips에 넣을 값은 StagePath의 각 항목에서 가져온다.
	for (const VALTAN_STAGE_VIEW* pStage : StagePath)
	{
		// 판단 1-1. pStage의 멤버 iAuthoringRepeatCount에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pStage || pStage->ClipOccurrences.empty())
		{
			strOutError = "Authoring path has no ordered animation occurrence.";
			return false;
		}

		const size_t iPlayableOccurrenceCount = pStage->iAuthoringRepeatCount > 1u
													? static_cast<size_t>(pStage->iAuthoringRepeatCount)
													: pStage->ClipOccurrences.size();

		if (0u == iPlayableOccurrenceCount || iPlayableOccurrenceCount != pStage->ClipOccurrences.size())
		{
			strOutError =
				"Authoring repeatCount does not own exactly its explicit occurrences for " + pStage->strActionId + ".";
			return false;
		}

		uint64_t iStageAnimationWallMs = 0u;

		for (size_t iClip = 0u; iClip < iPlayableOccurrenceCount; ++iClip)
		{
			const VALTAN_CLIP_OCCURRENCE_VIEW& Clip = pStage->ClipOccurrences[iClip];

			if (0u == Clip.iAuthoringWallMs)
			{
				strOutError =
					"Joined presentation source did not derive a wall budget for " + Clip.strClipOccurrenceId + ".";
				return false;
			}

			iStageAnimationWallMs += Clip.iAuthoringWallMs;
			StagedClips.push_back(Clip);
		}

		if (iStageAnimationWallMs != pStage->iDurationMs)
		{
			strOutError = "Authoring animation does not fill Server stage " + pStage->strStageId + ".";
			return false;
		}

		iTimelineDurationMs += pStage->iDurationMs;

		if (iTimelineDurationMs > static_cast<uint64_t>((numeric_limits<uint32_t>::max)()))
		{
			strOutError = "Authoring timeline duration overflowed.";
			return false;
		}
	}

	if (StagedClips.empty() || 0u == iTimelineDurationMs)
	{
		strOutError = "Authoring timeline is empty.";
		return false;
	}

	OutClips = std::move(StagedClips);
	iOutDurationMs = static_cast<uint32_t>(iTimelineDurationMs);

	return true;
}

// 호출 위치 · CEffect_Tool::Play_ValtanAuthoringTimeline
// 1u 값이 iTimelineOwnerCount와 다른 경우 또는 iClipTimelineOffsetMs 값이 iTimelineDurationMs와 다른 경우 false를 반환한다. OutPreview.Clip에 Clip 값을 기록한다. 입력 Pattern와 ePath, TimelineClips를 Build_ValtanAuthoringTimeline에 전달한다.
bool_t CEffect_Tool::Build_ValtanProductPreview(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_PATTERN_PREVIEW_PATH ePath,
	const VALTAN_CLIP_OCCURRENCE_VIEW& Clip,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue,
	VALTAN_PRODUCT_PREVIEW& OutPreview,
	string& strOutError) const
{
	OutPreview = {};
	strOutError.clear();

	if (!Pattern.bAuthoringMasterManaged || Cue.strPatternId != Pattern.strPatternId ||
		Cue.strClipOccurrenceId != Clip.strClipOccurrenceId || Cue.strStageId.empty() || Cue.strActionId.empty() ||
		Cue.strEffectAssetId.empty() || 0u == Cue.iStageDurationMs)
	{
		strOutError = "Product cue no longer owns this managed pattern occurrence.";
		return false;
	}

	vector<VALTAN_CLIP_OCCURRENCE_VIEW> TimelineClips;
	uint32_t iTimelineDurationMs = 0u;

	if (!Build_ValtanAuthoringTimeline(Pattern, ePath, TimelineClips, iTimelineDurationMs, strOutError))
	{
		return false;
	}

	uint64_t iClipTimelineOffsetMs = 0u;
	size_t iTimelineOwnerCount = 0u;

	for (const VALTAN_CLIP_OCCURRENCE_VIEW& TimelineClip : TimelineClips)
	{
		if (TimelineClip.strClipOccurrenceId == Clip.strClipOccurrenceId)
		{
			++iTimelineOwnerCount;

			if (1u == iTimelineOwnerCount)
			{
				/* Preserve the offset before this occurrence; every master
				   occurrence carries its exact wall budget. */
				OutPreview.iOwningClipTimelineOffsetMs = static_cast<uint32_t>(iClipTimelineOffsetMs);
			}
		}

		iClipTimelineOffsetMs += TimelineClip.iAuthoringWallMs;
	}

	if (1u != iTimelineOwnerCount || iClipTimelineOffsetMs != iTimelineDurationMs)
	{
		strOutError = "Chosen pattern branch does not contain one exact cue owner occurrence.";
		return false;
	}

	auto OwnerStage = Pattern.Stages.begin();

	for (; OwnerStage != Pattern.Stages.end(); ++OwnerStage)
	{
		const auto& Stage = *OwnerStage;

		if (Stage.strStageId == Cue.strStageId && Stage.strActionId == Cue.strActionId)
		{
			break;
		}
	}

	// 판단 1. 큐가 지정한 단계의 실제 길이가 저장 당시와 같은지 검사한다. 변경된 패턴 시간표에 이전 오프셋을 적용해 다른 공격에서 효과가 재생되지 않게 한다.
	if (OwnerStage == Pattern.Stages.end() || OwnerStage->iDurationMs != Cue.iStageDurationMs)
	{
		strOutError = "Product cue stage identity or wall window drifted from the master.";
		return false;
	}

	uint64_t iClipOffsetWithinStageMs = 0u;
	size_t iStageOwnerCount = 0u;

	for (const VALTAN_CLIP_OCCURRENCE_VIEW& StageClip : OwnerStage->ClipOccurrences)
	{
		if (StageClip.strClipOccurrenceId == Clip.strClipOccurrenceId)
		{
			++iStageOwnerCount;
			continue;
		}

		if (0u == iStageOwnerCount)
		{
			iClipOffsetWithinStageMs += StageClip.iAuthoringWallMs;
		}
	}

	if (1u != iStageOwnerCount || iClipOffsetWithinStageMs > OutPreview.iOwningClipTimelineOffsetMs)
	{
		strOutError = "Product cue clip occurrence left its declared semantic stage.";
		return false;
	}

	OutPreview.iOwningStageTimelineOffsetMs =
		OutPreview.iOwningClipTimelineOffsetMs - static_cast<uint32_t>(iClipOffsetWithinStageMs);

	if (static_cast<uint64_t>(OutPreview.iOwningStageTimelineOffsetMs) + OwnerStage->iDurationMs > iTimelineDurationMs)
	{
		strOutError = "Product cue semantic stage exceeds the chosen pattern branch.";
		return false;
	}

	OutPreview.Clip = Clip;
	OutPreview.Cue = Cue;
	OutPreview.TimelineClips = std::move(TimelineClips);
	OutPreview.iTimelineDurationMs = iTimelineDurationMs;

	return true;
}

// 저장한 클립 발생 목록과 지속 시간을 기준으로 발탄 저작 타임라인의 재생을 준비한다.
bool_t CEffect_Tool::Play_ValtanAuthoringTimeline(
	const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_PATTERN_PREVIEW_PATH ePath)
{
	vector<VALTAN_CLIP_OCCURRENCE_VIEW> Clips;
	uint32_t iDurationMs = 0u;
	string Error;

	if (!Build_ValtanAuthoringTimeline(Pattern, ePath, Clips, iDurationMs, Error))
	{
		m_Preview.strPreviewAnimationStatus = std::move(Error);
		return false;
	}

	/* One EffectObject can represent one exact cue occurrence.  When the
	   Current Effect owns that occurrence, bind it to the same complete branch
	   that the animation author is scrubbing.  Multiple candidates are not
	   silently collapsed into a fake "play all effects" preview. */
	// CEffect_Tool::Play_ValtanAuthoringTimeline의 ActiveCueOwners에서 pClip, pCue를 함께 보관한다.
	struct ACTIVE_CUE_OWNER final
	{
		const VALTAN_CLIP_OCCURRENCE_VIEW* pClip = nullptr;
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pCue = nullptr;
	};
	vector<ACTIVE_CUE_OWNER> ActiveCueOwners;
	const bool_t bHasActiveAuthoredEffect =
		m_ActiveDocument.has_value() && EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource;

	if (bHasActiveAuthoredEffect)
	{
		const string& strActiveEffectAssetId = m_ActiveDocument->strEffectAssetId;

		// 판단 1. ActiveCueOwners에 넣을 값은 Clips의 각 항목에서 가져온다.
		for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : Clips)
		{
			// 판단 1-1. ActiveCueOwners에 넣을 값은 Clip.ProductCues의 각 항목에서 가져온다.
			for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Clip.ProductCues)
			{
				if (Cue.strEffectAssetId == strActiveEffectAssetId || Cue.strV1EffectAssetId == strActiveEffectAssetId)
				{
					ActiveCueOwners.push_back({&Clip, &Cue});
				}
			}
		}
	}

	if (1u == ActiveCueOwners.size())
	{
		VALTAN_PRODUCT_EFFECT_CUE_VIEW PlaybackCue = *ActiveCueOwners.front().pCue;
		PlaybackCue.strEffectAssetId = m_ActiveDocument->strEffectAssetId;
		VALTAN_PRODUCT_PREVIEW Preview;

		if (!Build_ValtanProductPreview(Pattern, ePath, *ActiveCueOwners.front().pClip, PlaybackCue, Preview, Error))
		{
			m_Preview.strPreviewAnimationStatus =
				"Active authored Effect cue could not join the full timeline: " + Error;
			return false;
		}

		if (!Play_ValtanProductCue(Preview))
		{
			return false;
		}

		m_Preview.bPlaying = true;
		Set_SynchronizedAnimationPaused(false);

		const bool_t bEffectStarted = Try_PlayActiveUnifiedEffect();

		m_Preview.strPreviewAnimationStatus =
			"Valtan joined authoring timeline + active exact cue: " + Pattern.strPatternId + " | " +
			std::to_string(Clips.size()) + " occurrences | " + std::to_string(iDurationMs) + " ms" +
			(bEffectStarted ? string{} : " | Effect preview unavailable; animation timeline remains bound");
		return true;
	}

	/* No exact active cue means animation-only by design.  Clear an old cue
	   only in this explicit branch, hide its EffectObject, and report why. */
	Clear_ProductCuePreview();
	Hide_WorldPreview();

	if (!Play_ValtanStageSequence(Clips))
	{
		return false;
	}

	m_iValtanWorldOwnerStageDurationMs = iDurationMs;
	m_Preview.fTimeSeconds = 0.f;
	m_Preview.fDurationSeconds = static_cast<f32_t>(iDurationMs) * 0.001f;
	m_Preview.bPlaying = true;
	Set_SynchronizedAnimationPaused(false);
	m_Preview.strPreviewAnimationStatus =
		"Valtan joined authoring animation-only timeline: " + Pattern.strPatternId + " | " +
		std::to_string(Clips.size()) + " occurrences | " + std::to_string(iDurationMs) + " ms | " +
		(ActiveCueOwners.empty() ? "no exact cue for the current authored Effect"
								 : "current authored Effect maps to multiple cues; select one saved occurrence");

	return true;
}

bool_t CEffect_Tool::Play_ValtanClipOccurrence(const VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
{
	return Play_ValtanStageSequence({Clip});
}

// Preview를 Play_ValtanProductCue에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffect_Tool::Play_ValtanProductCue(
	const VALTAN_CLIP_OCCURRENCE_VIEW& Clip, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue)
{
	VALTAN_PRODUCT_PREVIEW Preview;
	Preview.Clip = Clip;
	Preview.Cue = Cue;
	VALTAN_CLIP_OCCURRENCE_VIEW TimelineClip = Clip;
	/* The compatibility overload historically owned exactly one semantic
	   stage, even when its caller did not carry the derived authoring budget. */
	TimelineClip.iAuthoringWallMs = Cue.iStageDurationMs;
	Preview.TimelineClips = {std::move(TimelineClip)};
	Preview.iTimelineDurationMs = Cue.iStageDurationMs;

	return Play_ValtanProductCue(Preview);
}

// 1u 값이 iOwnerMatchCount와 다른 경우 또는 iDerivedClipOffsetMs 값이 SourcePreview.iTimelineDurationMs와 다른 경우 false를 반환한다. SourcePreview 값을 m_ValtanProductPreview에 기록한다. 0.f 값을 m_Preview.fTimeSeconds에 대응시켜 기록한다.
bool_t CEffect_Tool::Play_ValtanProductCue(const VALTAN_PRODUCT_PREVIEW& SourcePreview)
{
	const VALTAN_CLIP_OCCURRENCE_VIEW& Clip = SourcePreview.Clip;
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue = SourcePreview.Cue;

	if (Clip.strClipOccurrenceId.empty() || Cue.strClipOccurrenceId != Clip.strClipOccurrenceId ||
		Cue.strEffectAssetId.empty() || 0u == Cue.iStageDurationMs || SourcePreview.TimelineClips.empty() ||
		0u == SourcePreview.iTimelineDurationMs ||
		SourcePreview.iOwningClipTimelineOffsetMs >= SourcePreview.iTimelineDurationMs ||
		SourcePreview.iOwningStageTimelineOffsetMs > SourcePreview.iOwningClipTimelineOffsetMs ||
		static_cast<uint64_t>(SourcePreview.iOwningStageTimelineOffsetMs) + Cue.iStageDurationMs >
			SourcePreview.iTimelineDurationMs)
	{
		m_Preview.strPreviewAnimationStatus = "Valtan Product cue rejected a stale full-timeline occurrence join.";
		return false;
	}

	uint64_t iDerivedClipOffsetMs = 0u;
	size_t iOwnerMatchCount = 0u;

	for (const VALTAN_CLIP_OCCURRENCE_VIEW& TimelineClip : SourcePreview.TimelineClips)
	{
		if (TimelineClip.strClipOccurrenceId == Clip.strClipOccurrenceId)
		{
			++iOwnerMatchCount;

			// 판단 1. 타임라인에서 이 큐를 소유한 클립 발생이 정확히 하나이고 계산한 오프셋도 같은지 확인한다. 같은 이름의 다른 클립에 큐를 재생하지 않는다.
			if (1u == iOwnerMatchCount && iDerivedClipOffsetMs != SourcePreview.iOwningClipTimelineOffsetMs)
			{
				m_Preview.strPreviewAnimationStatus = "Valtan Product cue rejected a stale global clip offset.";
				return false;
			}
		}

		iDerivedClipOffsetMs += TimelineClip.iAuthoringWallMs;
	}

	if (1u != iOwnerMatchCount || iDerivedClipOffsetMs != SourcePreview.iTimelineDurationMs)
	{
		m_Preview.strPreviewAnimationStatus = "Valtan Product cue rejected a non-unique or incomplete owner timeline.";
		return false;
	}

	ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
	Timing.fClipSourceStartSeconds = static_cast<f32_t>(Clip.iSourceStartMs) * 0.001f;
	Timing.fPlayRate = Clip.fPlayRate;
	Timing.fCueSourceStartSeconds = static_cast<f32_t>(Cue.iSourceStartMs) * 0.001f;
	Timing.fCueSourceEndSeconds = static_cast<f32_t>(Cue.iSourceEndMs) * 0.001f;
	Timing.bHasCueSourceEnd = Cue.bHasSourceEnd;
	ACTION_PRESENTATION_CUE_PREVIEW_SAMPLE InitialSample;

	if (!CActionPresentationTimeline::Resolve_CuePreviewSample(Timing, 0.f, InitialSample))
	{
		m_Preview.strPreviewAnimationStatus = "Valtan Product cue rejected an invalid source-local preview window.";
		return false;
	}

	if (!Play_ValtanStageSequence(SourcePreview.TimelineClips))
	{
		return false;
	}

	Clear_ProductCuePreview();
	m_ValtanProductPreview = SourcePreview;
	m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT;
	Reset_ProductCueSnapshot();
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_Preview.fTimeSeconds = 0.f;
	Recalculate_PreviewDuration();
	m_Preview.strPreviewAnimationStatus =
		"Valtan Product cue bound to the full authoring timeline: " + Clip.strClipName + " | cue " +
		Cue.strOccurrenceId + " @ source " + std::to_string(Cue.iSourceStartMs) + " ms | stage+" +
		std::to_string(SourcePreview.iOwningStageTimelineOffsetMs) + " ms | clip+" +
		std::to_string(SourcePreview.iOwningClipTimelineOffsetMs) + " ms | timeline " +
		std::to_string(SourcePreview.iTimelineDurationMs) + " ms";

	return true;
}

static bool Is_InvalidClipOccurrence(const VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
{
	return Clip.strClipOccurrenceId.empty() || Clip.strClipName.empty() || !std::isfinite(Clip.fPlayRate) ||
		   Clip.fPlayRate <= 0.f;
}

// Staged의 내용을 m_SynchronizedAnimationClips로 이동해 보관한다. m_pCharacterPreviewPanel->Select_TargetAsset에 VALTAN_ANIMATION_ASSET_NAME를 인자로 전달한다.
bool_t CEffect_Tool::Play_ValtanStageSequence(const vector<VALTAN_CLIP_OCCURRENCE_VIEW>& Clips)
{
	// 판단 1. Clips에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (Clips.empty() || std::any_of(Clips.begin(), Clips.end(), Is_InvalidClipOccurrence))
	{
		return false;
	}

	if (nullptr == m_pCharacterPreviewPanel ||
		(CAnimationTargetService::Resolve_AssetName() != VALTAN_ANIMATION_ASSET_NAME &&
		 !m_pCharacterPreviewPanel->Select_TargetAsset(VALTAN_ANIMATION_ASSET_NAME)))
	{
		m_Preview.strPreviewAnimationStatus = "Valtan model could not be staged for the ordered clip sequence.";
		return false;
	}

	// Action 15's Respawn_1 notify explicitly owns the MN_RPBF_02 ghost body.
	// Full Restore and Product cue playback share this exact source animation.
	if (const auto previewBoss = CAnimationTargetService::Resolve_Boss())
	{
		const auto previousModel = previewBoss->Get_BodyModel();
		const bool_t ghost = Clips.size() == 1u && (Clips.front().strClipName == "mesh_respawn_1" ||
													Clips.front().strClipName == "valtan.cinematic.finale");

		if (!previewBoss->Set_LocalPreviewGhostPresentation(ghost, m_Preview.strPreviewAnimationStatus))
		{
			return false;
		}

		if (previousModel != previewBoss->Get_BodyModel())
		{
			CAnimationTargetService::Clear_Preview();
			CAnimationTargetService::Bind_Preview(previewBoss, VALTAN_ANIMATION_ASSET_NAME);
		}
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	if (nullptr == pModel)
	{
		m_Preview.strPreviewAnimationStatus = "Valtan model is not staged; the ordered clip sequence was not started.";
		return false;
	}

	vector<SYNCHRONIZED_ANIMATION_CLIP> Staged;
	Staged.reserve(Clips.size());

	// 판단 2. Staged에 넣을 값은 Clips의 각 항목에서 가져온다.
	for (const VALTAN_CLIP_OCCURRENCE_VIEW& Source : Clips)
	{
		SYNCHRONIZED_ANIMATION_CLIP Clip;
		Clip.strClipName = Source.strClipName;
		Clip.iPlayMs = Source.iPlayMs;
		Clip.fPlayRate = Source.fPlayRate;
		Clip.iSourceStartMs = Source.iSourceStartMs;
		Clip.iAuthoringWallMs = Source.iAuthoringWallMs;
		Clip.bLoop = Source.bLoop;
		Clip.bHasExplicitLoopPolicy = true;
		Staged.push_back(std::move(Clip));
	}

	for (const SYNCHRONIZED_ANIMATION_CLIP& Clip : Staged)
	{
		uint32_t iAnimationIndex = UINT32_MAX;
		f32_t fSourceStartTicks = 0.f;

		if (!Resolve_SynchronizedAnimationClipStart(pModel, Clip, iAnimationIndex, fSourceStartTicks))
		{
			m_Preview.strPreviewAnimationStatus =
				"Valtan clip occurrence has an invalid model/source segment: " + Clip.strClipName;
			return false;
		}
	}

	vector<SYNCHRONIZED_ANIMATION_CLIP> PreviousClips = m_SynchronizedAnimationClips;
	const size_t iPreviousClipIndex = m_iSynchronizedAnimationClipIndex;
	const uint64_t iPreviousLoopEpoch = m_iSynchronizedAnimationLoopEpoch;
	const uint64_t iPreviousTargetGeneration = m_iSynchronizedAnimationTargetGeneration;

	m_SynchronizedAnimationClips = std::move(Staged);
	m_iSynchronizedAnimationClipIndex = 0u;
	m_iSynchronizedAnimationLoopEpoch = 0u;
	m_iSynchronizedAnimationTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();

	if (!Start_SynchronizedAnimationClip(0u, false))
	{
		const string FailedClip = Clips.front().strClipName;

		m_SynchronizedAnimationClips = std::move(PreviousClips);
		m_iSynchronizedAnimationClipIndex = iPreviousClipIndex;
		m_iSynchronizedAnimationLoopEpoch = iPreviousLoopEpoch;
		m_iSynchronizedAnimationTargetGeneration = iPreviousTargetGeneration;
		m_Preview.strPreviewAnimationStatus = "Valtan clip occurrence could not be started: " + FailedClip;
		return false;
	}

	m_Preview.strPreviewAnimationStatus =
		"Valtan ordered clip sequence synced to the Effect clock: " + Clips.front().strClipName + " (1/" +
		std::to_string(Clips.size()) + ")";

	return true;
}

// 저장한 발탄 통합 이펙트의 클립과 큐로 미리보기 요청을 구성하고 에셋 ID와 경로를 재생 경로에 넘긴다.
bool_t CEffect_Tool::Try_PlayValtanSavedUnifiedEffect(
	const std::filesystem::path& Path,
	const string& strEffectAssetId,
	const VALTAN_CLIP_OCCURRENCE_VIEW& Clip,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue)
{
	VALTAN_PRODUCT_PREVIEW Preview;
	Preview.Clip = Clip;
	Preview.Cue = Cue;
	VALTAN_CLIP_OCCURRENCE_VIEW TimelineClip = Clip;
	TimelineClip.iAuthoringWallMs = Cue.iStageDurationMs;
	Preview.TimelineClips = {std::move(TimelineClip)};
	Preview.iTimelineDurationMs = Cue.iStageDurationMs;

	return Try_PlayValtanSavedUnifiedEffect(Path, strEffectAssetId, Preview);
}

// 입력 Path와 Cache, strEffectAssetId를 Refresh_UnifiedEffectCache에 전달한다.
bool_t CEffect_Tool::Try_PlayValtanSavedUnifiedEffect(
	const std::filesystem::path& Path, const string& strEffectAssetId, const VALTAN_PRODUCT_PREVIEW& Preview)
{
	UNIFIED_EFFECT_CACHE& Cache = m_ValtanUnifiedEffectCaches[strEffectAssetId];

	if (!Refresh_UnifiedEffectCache(Cache, Path, strEffectAssetId) || !Cache.bValid || !Cache.bDrawable)
	{
		m_Preview.strStatus = Cache.strStatus;
		return false;
	}

	const bool_t bTargetReady = Is_UnifiedEffectActive(Cache)
									? Play_ValtanProductCue(Preview)
									: Try_OpenValtanAuthoredEffect(Path, strEffectAssetId, Preview, true);

	return bTargetReady && Try_PlayUnifiedEffect(Cache);
}

// 회전 쿼터니언을 행렬로 변환한다. 계산 입력은 Rotation이다.
bool_t CEffect_Tool::Try_SnapshotValtanWorldPreviewRoot()
{
	float4x4_t TargetRoot{};

	if (!CAnimationTargetService::Resolve_RootTransform(&TargetRoot))
	{
		m_Preview.strStatus = "Valtan world-owned preview could not resolve the current target root.";
		return false;
	}

	vector_t Scale{};
	vector_t Rotation{};
	vector_t Translation{};

	if (!XMMatrixDecompose(&Scale, &Rotation, &Translation, XMLoadFloat4x4(&TargetRoot)) ||
		!std::isfinite(XMVectorGetX(Rotation)) || !std::isfinite(XMVectorGetY(Rotation)) ||
		!std::isfinite(XMVectorGetZ(Rotation)) || !std::isfinite(XMVectorGetW(Rotation)) ||
		!std::isfinite(XMVectorGetX(Translation)) || !std::isfinite(XMVectorGetY(Translation)) ||
		!std::isfinite(XMVectorGetZ(Translation)))
	{
		m_Preview.strStatus = "Valtan world-owned preview rejected an invalid target root.";
		return false;
	}

	/* A Server combat object owns a fixed world transform. Snapshot the staged
	   Valtan pose so the local preview stays in the visible arena, but remove
	   actor presentation scale: the authored combat-object Effect owns its own
	   geometry and gameplay-footprint sizes. */
	Rotation = XMQuaternionNormalize(Rotation);
	XMStoreFloat4x4(
		&m_PreviewWorldRoot,
		XMMatrixRotationQuaternion(Rotation) * XMMatrixTranslationFromVector(Translation));
	m_Preview.vPickedWorldPosition = {XMVectorGetX(Translation), XMVectorGetY(Translation), XMVectorGetZ(Translation)};

	return true;
}

auto CEffect_Tool::Keep_OpenedValtanDocument(
	const string& strEffectAssetId, bool_t bQueuePlayCompleteAfterLoad, string Reason)
{
	Release_WorldPreview(true);
	Set_SynchronizedAnimationPaused(true);

	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Set_EffectTimelineSourceError(
			{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strEffectAssetId},
			Reason);
	}

	m_Preview.strStatus = Reason;
	m_strDocumentStatus = "Effect opened for editing. Animation preview unavailable: " + Reason;

	return !bQueuePlayCompleteAfterLoad;
}

// 호출 위치 · CEffect_Tool::Render_ValtanPatternNode
bool_t CEffect_Tool::Try_OpenValtanSavedReferenceEffect(
	const std::filesystem::path& Path,
	const string& strEffectAssetId,
	const vector<VALTAN_CLIP_OCCURRENCE_VIEW>& Clips,
	const uint32_t iWorldOwnerStageDurationMs,
	const bool_t bQueuePlayCompleteAfterLoad,
	const uint32_t iReferenceEffectStartMs)
{
	// 판단 1. 같은 문서의 미적용 timeline/Box 편집은 모델 준비보다 먼저 보존한다.
	// 다른 owner의 편집도 이 단계에서 거절해야 기존 pose와 cursor가 함께 남는다.
	if (m_Sequencer.pSequencer)
	{
		const EFFECT_RESOURCE_KEY Key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strEffectAssetId};

		if (!m_Sequencer.pSequencer->Can_OpenEffectTimeline(Key))
		{
			m_Preview.strStatus = m_Sequencer.pSequencer->Status();
			return false;
		}

		if (m_Sequencer.pSequencer->Has_RecoveryTimeline(Key) && m_Sequencer.pSequencer->Has_EffectTimelineEdits())
		{
			if (!bQueuePlayCompleteAfterLoad && m_ActiveDocument.has_value() &&
				m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
				m_ActiveDocument->strEffectAssetId == strEffectAssetId)
			{
				return true;
			}

			m_Preview.strStatus =
				"Apply or Revert the current timeline and Box Detail before preparing this Effect again.";
			return false;
		}
	}

	UNIFIED_EFFECT_CACHE& Cache = m_ValtanUnifiedEffectCaches[strEffectAssetId];

	if (!Refresh_UnifiedEffectCache(Cache, Path, strEffectAssetId) || !Cache.bValid ||
		(bQueuePlayCompleteAfterLoad && !Cache.bDrawable))
	{
		/* Open admits a structurally valid partial authoring document so missing
		   resources can be repaired. Play alone requires drawable readiness. A
		   malformed or identity-mismatched shell never replaces Current Effect. */
		m_Preview.strStatus = Cache.strStatus;
		return false;
	}

	const bool_t bAlreadyActive = m_ActiveDocument.has_value() &&
								  m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
								  m_ActiveDocument->strEffectAssetId == strEffectAssetId;

	if (!bAlreadyActive && !Try_LoadDocumentPath(Path, EFFECT_DOCUMENT_SOURCE::AUTHORED, strEffectAssetId))
	{
		if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == Path)
		{
			m_PendingDocumentLoad->ValtanReferenceClips = Clips;
			m_PendingDocumentLoad->iValtanWorldOwnerStageDurationMs = iWorldOwnerStageDurationMs;
			m_PendingDocumentLoad->iValtanReferenceEffectStartMs = iReferenceEffectStartMs;
			m_PendingDocumentLoad->ValtanClip.reset();
			m_PendingDocumentLoad->ValtanCue.reset();
			m_PendingDocumentLoad->ValtanProductPreview.reset();
			m_PendingDocumentLoad->bPlayCompleteAfterLoad = bQueuePlayCompleteAfterLoad;
		}

		return false;
	}

	// 파일 검증과 문서 교체는 끝났다. 모델/clip 준비 실패는 편집 성공을 취소하지 않으며
	// 명시 Play만 거절하고 해당 timeline에 원인을 남겨 다른 배우 기준의 재생을 막는다.

	Clear_ProductCuePreview();
	m_iValtanWorldOwnerStageDurationMs = iWorldOwnerStageDurationMs;
	m_iValtanReferenceEffectStartMs = iReferenceEffectStartMs;

	if (0u != iWorldOwnerStageDurationMs)
	{
		/* Server combat objects own a replicated world transform.  Never let
		   an old Player Root selection silently re-parent that visual. */
		m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::WORLD;
		m_Preview.strPreviewAnchorSlotId.clear();
		Copy_Buffer(
			m_Preview.PreviewAnchorBuffer.data(),
			m_Preview.PreviewAnchorBuffer.size(),
			m_Preview.strPreviewAnchorSlotId);
	}

	Recalculate_PreviewDuration();

	if (!Clips.empty())
	{
		if (!Play_ValtanStageSequence(Clips))
		{
			return Keep_OpenedValtanDocument(
				strEffectAssetId,
				bQueuePlayCompleteAfterLoad,
				m_Preview.strPreviewAnimationStatus);
		}
	}
	else if (
		nullptr == m_pCharacterPreviewPanel ||
		(CAnimationTargetService::Resolve_AssetName() != VALTAN_ANIMATION_ASSET_NAME &&
		 !m_pCharacterPreviewPanel->Select_TargetAsset(VALTAN_ANIMATION_ASSET_NAME)))
	{
		m_Preview.strPreviewAnimationStatus = "Valtan model could not be staged for this saved Effect.";
		return Keep_OpenedValtanDocument(
			strEffectAssetId,
			bQueuePlayCompleteAfterLoad,
			m_Preview.strPreviewAnimationStatus);
	}

	if (0u != iWorldOwnerStageDurationMs && !Try_SnapshotValtanWorldPreviewRoot())
	{
		return Keep_OpenedValtanDocument(strEffectAssetId, bQueuePlayCompleteAfterLoad, m_Preview.strStatus);
	}

	if (!bQueuePlayCompleteAfterLoad)
	{
		/* Open Editor stages the exact owner pose and timeline at zero without
		   consuming it. Only the explicit Play action advances animation. */
		Set_SynchronizedAnimationPaused(true);
	}

	if (!Refresh_OpenEffectTimeline(true, &Clips))
	{
		return Keep_OpenedValtanDocument(strEffectAssetId, bQueuePlayCompleteAfterLoad, m_strDocumentStatus);
	}

	if (bQueuePlayCompleteAfterLoad && !Try_PlayActiveUnifiedEffect())
	{
		return false;
	}

	return true;
}

// 발탄 저작 이펙트를 열 때 미리보기할 클립·큐와 로드 완료 후 재생 요청 여부를 함께 전달한다.
// 직접 호출 위치 · CEffect_Tool::Render_UnifiedEffectTree(Effect_Tool_ResourceBrowser.cpp).
bool_t CEffect_Tool::Try_OpenValtanAuthoredEffect(
	const std::filesystem::path& Path,
	const string& strEffectAssetId,
	const VALTAN_CLIP_OCCURRENCE_VIEW& Clip,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue,
	const bool_t bQueuePlayCompleteAfterLoad)
{
	VALTAN_PRODUCT_PREVIEW Preview;
	Preview.Clip = Clip;
	Preview.Cue = Cue;
	VALTAN_CLIP_OCCURRENCE_VIEW TimelineClip = Clip;
	TimelineClip.iAuthoringWallMs = Cue.iStageDurationMs;
	Preview.TimelineClips = {std::move(TimelineClip)};
	Preview.iTimelineDurationMs = Cue.iStageDurationMs;

	return Try_OpenValtanAuthoredEffect(Path, strEffectAssetId, Preview, bQueuePlayCompleteAfterLoad);
}

// 직접 호출 위치 · CEffect_Tool::Open_ValtanProductEffect(Effect_Tool.cpp), CEffect_Tool::Render_ValtanPatternNode(Effect_Tool_Valtan.cpp), CEffect_Tool::Try_OpenValtanStandaloneEffect(Effect_Tool_Valtan.cpp).
bool_t CEffect_Tool::Try_OpenValtanAuthoredEffect(
	const std::filesystem::path& Path,
	const string& strEffectAssetId,
	const VALTAN_PRODUCT_PREVIEW& Preview,
	const bool_t bQueuePlayCompleteAfterLoad)
{
	// 판단 1. 같은 문서의 미적용 timeline/Box 편집은 모델 준비보다 먼저 보존한다.
	// 다른 owner의 편집도 이 단계에서 거절해야 기존 pose와 cursor가 함께 남는다.
	if (m_Sequencer.pSequencer)
	{
		const EFFECT_RESOURCE_KEY Key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strEffectAssetId};

		if (!m_Sequencer.pSequencer->Can_OpenEffectTimeline(Key))
		{
			m_Preview.strStatus = m_Sequencer.pSequencer->Status();
			return false;
		}

		if (m_Sequencer.pSequencer->Has_RecoveryTimeline(Key) && m_Sequencer.pSequencer->Has_EffectTimelineEdits())
		{
			if (!bQueuePlayCompleteAfterLoad && m_ActiveDocument.has_value() &&
				m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
				m_ActiveDocument->strEffectAssetId == strEffectAssetId)
			{
				return true;
			}

			m_Preview.strStatus =
				"Apply or Revert the current timeline and Box Detail before preparing this Effect again.";
			return false;
		}
	}

	UNIFIED_EFFECT_CACHE& Cache = m_ValtanUnifiedEffectCaches[strEffectAssetId];

	if (!Refresh_UnifiedEffectCache(Cache, Path, strEffectAssetId) || !Cache.bValid)
	{
		m_Preview.strStatus = Cache.strStatus;
		return false;
	}

	const bool_t bAlreadyActive = Is_UnifiedEffectActive(Cache);

	if (!bAlreadyActive && !Try_LoadDocumentPath(Path, EFFECT_DOCUMENT_SOURCE::AUTHORED, strEffectAssetId))
	{
		m_Preview.strStatus = m_strDocumentStatus;

		if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == Path)
		{
			m_PendingDocumentLoad->ValtanClip = Preview.Clip;
			m_PendingDocumentLoad->ValtanCue = Preview.Cue;
			m_PendingDocumentLoad->ValtanProductPreview = Preview;
			m_PendingDocumentLoad->bPlayCompleteAfterLoad = bQueuePlayCompleteAfterLoad;
		}

		return false;
	}

	if (bAlreadyActive)
	{
		Release_WorldPreview(true);
	}

	/* Do not switch the Model View target before the unsaved-document guard
	   decides whether this load will commit.  Play_ValtanProductCue owns the
	   target pattern timeline after a successful load, so Cancel preserves the
	   previous Character Product preview exactly. */
	const bool_t bAnimationReady = Play_ValtanProductCue(Preview);
	const bool_t bTimelineReady = bAnimationReady && Refresh_OpenEffectTimeline(true, &Preview.TimelineClips);

	if (!bTimelineReady)
	{
		// 편집 가능한 파일은 이미 열렸다. Product 애니메이션 불일치는 Play의 실패이며
		// 열린 Detail을 실패로 보고하거나 이전 모델로 재생하는 근거로 사용하지 않는다.
		const string Reason = bAnimationReady ? m_strDocumentStatus : m_Preview.strPreviewAnimationStatus;

		Release_WorldPreview(true);
		Set_SynchronizedAnimationPaused(true);

		if (m_Sequencer.pSequencer)
		{
			m_Sequencer.pSequencer->Set_EffectTimelineSourceError(
				{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strEffectAssetId},
				Reason);
		}

		m_Preview.strStatus = Reason;
		m_strDocumentStatus = "Effect opened for editing. Animation preview unavailable: " + Reason;
		return !bQueuePlayCompleteAfterLoad;
	}

	if (bAnimationReady && !bQueuePlayCompleteAfterLoad)
	{
		/* Keep Open Editor distinct from Play Effect + Animation. */
		Set_SynchronizedAnimationPaused(true);
	}

	if (bAnimationReady && !Cache.bDrawable)
	{
		m_Preview.strStatus = "Opened an empty Product Effect for authoring; create its first Element before Play.";
	}

	return bAnimationReady;
}

bool CEffect_Tool::Keep_ValtanLabels(const string& Status)
{
	m_strValtanEffectAuthoringLabelStatus = "Authored Effect names preserved after refresh failed: " + Status;
	return false;
}

void CEffect_Tool::Collect_ValtanV1Names(
	unordered_map<string, string>& SavedNames,
	unordered_map<string, string>& SavedSearch,
	const vector<CEffectAuthoringResourceTree::RESOURCE>& Rows)
{
	for (const auto& Row : Rows)
	{
		auto& Name = SavedNames[Row.strAssetId];

		if (!Row.strDisplayName.empty())
		{
			Name = Row.strDisplayName;
		}

		auto& Search = SavedSearch[Row.strAssetId];
		Search += " " + Row.strDisplayName;

		for (const auto& Category : Row.CategoryPath)
		{
			Search += " " + Category;
		}
	}
}

void CEffect_Tool::Join_ValtanPatternLabels(
	VALTAN_EFFECT_AUTHORING_LABEL& Label,
	VALTAN_FULL_RESTORE_CLIP_INDEX::const_iterator Restore,
	const bool_t& bDashLibrary,
	const string& Id,
	const string& SavedName,
	VALTAN_FULL_RESTORE_CLIP_INDEX& SourceClips,
	unordered_map<string, string>& CreationParents,
	const VALTAN_PATTERN_VIEW& Pattern)
{
	const bool_t bRestoreMatch = CValtanPatternTree::Matches_FullRestoreSource(Pattern, Id, SourceClips);
	string CreationPattern;
	const bool_t bCreationMatch =
		CreationParents.contains(Id) &&
		CEffectAuthoringResourceTree::Try_ParseValtanCreationParent(CreationParents.at(Id), CreationPattern) &&
		CreationPattern == Pattern.strPatternId;
	bool_t bPatternMatches =
		bCreationMatch || bRestoreMatch || (bDashLibrary && Pattern.strPatternId == "VALTAN_DASH_CHARGE");

	// 판단 1. Pattern.Stages에서 Id에 대응하는 항목을 찾기 위해 Stage를 하나씩 대조한다.
	for (const auto& Stage : Pattern.Stages)
	{
		bool bCueMatch = false;

		// 판단 1-1. Stage.ProductCues에서 Id에 대응하는 항목을 찾기 위해 Cue를 하나씩 대조한다.
		for (const auto& Cue : Stage.ProductCues)
		{
			if (Cue.strEffectAssetId == Id || Cue.strV1EffectAssetId == Id)
			{
				bCueMatch = true;
				break;
			}
		}

		bool bObjectMatch = false;

		for (const auto& Object : Stage.CombatObjectEffects)
		{
			if (Object.strEffectAssetId == Id || Object.strEffectV2GroupId == Id)
			{
				bObjectMatch = true;
				break;
			}
		}

		bool_t bClipMatch = false;

		if (bRestoreMatch && Restore != SourceClips.end())
		{
			for (const auto& Clip : Stage.ClipOccurrences)
			{
				for (const auto& Source : Restore->second)
				{
					if (Source.strClipName == Clip.strClipName)
					{
						bClipMatch = true;
						break;
					}
				}

				if (bClipMatch)
				{
					break;
				}
			}
		}

		if (!bCueMatch && !bObjectMatch && !bClipMatch)
		{
			continue;
		}

		bPatternMatches = true;
		Label.strSearchText += " " + Stage.strStageId + " " + Stage.strActionId;
	}

	if (bPatternMatches)
	{
		Label.strSearchText += " " + Pattern.strPatternId + " " + Pattern.strDisplayName;

		if (Restore != SourceClips.end())
		{
			// Cache each source-clip owner label during refresh, never per UI row.
			VALTAN_PATTERN_TREE_VIEW PatternView;
			PatternView.Rotation.push_back(Pattern);
			Label.RestorePatterns.push_back(
				{Pattern.strPatternId,
				 Pattern.strDisplayName,
				 CValtanPatternTree::Describe_EffectResource(PatternView, Id, SavedName, SourceClips) +
					 " [Full Restore]"});
		}
	}
}

bool CEffect_Tool::Load_ValtanFriendlyNames(
	CValtanCanonicalProductReadAdmission& CanonicalAdmission, VALTAN_PATTERN_TREE_VIEW& FriendlySourceView)
{

	string FriendlyStatus;

	if (!CValtanPatternTree::Load_Authoring_WhileAdmitted(CanonicalAdmission, FriendlySourceView, FriendlyStatus))
	{
		return Keep_ValtanLabels(FriendlyStatus);
	}

	VALTAN_FULL_RESTORE_CLIP_INDEX SourceClips;
	string SourceClipStatus;

	if (!CValtanPatternTree::Load_FullRestoreSourceClips(
			CProjectDataRoot::Resolve("Effects/ValtanFullRestoreAnimations.json"),
			SourceClips,
			SourceClipStatus))
	{
		return Keep_ValtanLabels(SourceClipStatus);
	}

	vector<CEffectAuthoringResourceTree::RESOURCE> FriendlyV1, Organization;
	vector<EFFECT_V2_RESOURCE_SUMMARY> FriendlyV2;

	// 판단 1. Collect_ValtanV1Names도 FriendlyV1를 사용하므로 먼저 Read_V1Inventory의 결과를 확인한다. 이 경우에는
	// Keep_ValtanLabels(FriendlyStatus)를 반환한다.
	if (!CEffectAuthoringResourceTree::Read_V1Inventory(FriendlyV1, FriendlyStatus) ||
		!CEffectAuthoringResourceTree::Read_V1Organization(Organization, FriendlyStatus) ||
		!CEffectV2Catalog::Get().Read_Inventory(FriendlyV2, FriendlyStatus))
	{
		return Keep_ValtanLabels(FriendlyStatus);
	}

	unordered_map<string, string> SavedNames, SavedSearch;

	for (const auto& Source : m_ValtanExactAuthoredSources)
	{
		SavedNames.try_emplace(Source.strEffectAssetId);
	}

	Collect_ValtanV1Names(SavedNames, SavedSearch, FriendlyV1);
	Collect_ValtanV1Names(SavedNames, SavedSearch, Organization);
	unordered_map<string, string> CreationParents;

	for (const auto& Row : Organization)
	{
		string PatternId;

		if (CEffectAuthoringResourceTree::Try_ParseValtanCreationParent(Row.strParentId, PatternId))
		{
			CreationParents[Row.strAssetId] = Row.strParentId;
		}
	}

	for (const auto& Row : FriendlyV2)
	{
		SavedNames[Row.strResourceId] = Row.strDisplayName;
		SavedSearch[Row.strResourceId] += " " + Row.strDisplayName + " " + Row.strCategory;
	}

	CValtanPatternTree::Build_EffectResourceDisplayLabels(FriendlySourceView, SavedNames, SourceClips);
	unordered_map<string, VALTAN_EFFECT_AUTHORING_LABEL> Labels;

	for (const auto& [Id, SavedName] : SavedNames)
	{
		if (!Id.starts_with("effect.valtan.") && !Id.starts_with("boss.valtan."))
		{
			continue;
		}

		VALTAN_EFFECT_AUTHORING_LABEL Label;
		Label.strDisplayName =
			CValtanPatternTree::Describe_EffectResource(FriendlySourceView, Id, SavedName, SourceClips);

		if (CreationParents.contains(Id) && !SavedName.empty())
		{
			Label.strDisplayName = SavedName;
		}

		Label.strSearchText = Id + " " + SavedName + " " + Label.strDisplayName + SavedSearch[Id];

		const auto Restore = SourceClips.find(Id);

		// 판단 2. Restore가 SourceClips의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (Restore != SourceClips.end())
		{
			Label.strDisplayName += " [Full Restore]";
			Label.strSearchText += " Full Restore";

			for (const auto& Clip : Restore->second)
			{
				Label.strSearchText += " " + Clip.strClipName;
			}
		}

		const bool_t bDashLibrary = Id == "effect.valtan.source.fx_mn_rpbf_00_n.par_n_rpbf_dash_01_1" ||
									Id == "effect.valtan.source.fx_mn_rpbf_00_s.par_s_rpbf_dash_01_1";

		if (bDashLibrary)
		{
			Label.strSearchText += " VALTAN_DASH_CHARGE dash-charge";
		}

		for (const auto& Pattern : FriendlySourceView.Gimmicks)
		{
			Join_ValtanPatternLabels(
				Label,
				Restore,
				bDashLibrary,
				Id,
				SavedName,
				SourceClips,
				CreationParents,
				Pattern);
		}

		for (const auto& Pattern : FriendlySourceView.Rotation)
		{
			Join_ValtanPatternLabels(
				Label,
				Restore,
				bDashLibrary,
				Id,
				SavedName,
				SourceClips,
				CreationParents,
				Pattern);
		}

		for (const auto& Independent : FriendlySourceView.IndependentEffects)
		{
			if (Independent.strEffectAssetId == Id)
			{
				Label.strSearchText += " " + Independent.strDisplayName + " " + Independent.strOwnerPatternId + " " +
									   Independent.strOwnerStageId;
			}
		}

		Labels.emplace(Id, std::move(Label));
	}

	// Display metadata observes the same lock and optional exact Save pin,
	// but grants no authority to the Product tree or its playback commands.
	if (!m_strActiveValtanGraphRefreshRevision.empty() &&
		(nullptr == m_pBalanceTool || !m_pBalanceTool->Verify_ValtanCanonicalSourceRevision_WhileAdmitted(
										  CanonicalAdmission,
										  m_strActiveValtanGraphRefreshRevision,
										  FriendlyStatus)))
	{
		return Keep_ValtanLabels(nullptr == m_pBalanceTool ? "Balance revision owner is unavailable." : FriendlyStatus);
	}

	if (!CanonicalAdmission.Validate_StillCurrent(FriendlyStatus))
	{
		return Keep_ValtanLabels(FriendlyStatus);
	}

	// 판단 3. 저장된 제작 소속은 refresh 후에도 같은 stable parent를 사용한다. 미저장 신규 문서의 parent는 보존한다.
	for (const auto& Row : Organization)
	{
		if (m_ActiveDocument && (m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT || m_bDocumentDirty) &&
			m_ActiveDocument->strEffectAssetId == Row.strAssetId)
		{
			continue;
		}

		m_Sequencer.AuthoringParents
			[std::to_string(static_cast<int>(EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)) + ":" + Row.strAssetId] =
			Row.strParentId;
	}

	m_ValtanEffectAuthoringLabels = std::move(Labels);
	m_ValtanFullRestoreSourceClips = std::move(SourceClips);
	m_strValtanFullRestoreSourceStatus = std::move(SourceClipStatus);
	m_strValtanEffectAuthoringLabelStatus =
		"Authored Effect names ready: " + std::to_string(m_ValtanEffectAuthoringLabels.size()) + " source resources.";

	return true;
}

bool_t CEffect_Tool::Refresh_ValtanPatternTree()
{
	/* parse -> validate -> stage -> commit. A failed reload keeps whatever the
	   window is already showing so a transient read error never empties it. */
	m_bValtanPatternTreeLoadAttempted = true;
	m_bValtanPatternTreeLastRefreshSucceeded = false;
	m_bValtanPatternTreeReloadRetryPending = false;
	/* Revoke command authority before staging. A previously committed strict
	   tree or Product fallback remains one immutable display snapshot. */
	m_eValtanPatternTreeAdmission = Can_DisplayValtanView(m_eValtanPatternTreeAdmission)
										? VALTAN_VIEW_ADMISSION::STALE_PRESERVED
										: VALTAN_VIEW_ADMISSION::UNLOADED;
	VALTAN_PATTERN_TREE_VIEW Staged;
	VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;
	CValtanCanonicalProductReadAdmission CanonicalAdmission;

	// 판단 1. CValtanPatternTree::Load_WhileAdmitted도 Diagnostic를 사용하므로 먼저 Acquire의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!CanonicalAdmission.Acquire(Diagnostic))
	{
		if (Diagnostic.Is_AutomaticRetryable())
		{
			Schedule_ValtanPatternTreeReloadRetry();
		}

		const string RetryStatus = m_bValtanPatternTreeReloadRetryPending ? " Automatic retry is scheduled." : string{};

		m_eValtanPatternTreeAdmission = (m_bValtanPatternTreeLoaded || m_bValtanProductFallbackReady)
											? VALTAN_VIEW_ADMISSION::STALE_PRESERVED
											: VALTAN_VIEW_ADMISSION::REJECTED;
		m_strValtanPatternTreeStatus =
			m_bValtanPatternTreeLoaded
				? ("Valtan tree reload preserved the previous tree; canonical Product read admission failed: " +
				   Diagnostic.strStatus + RetryStatus)
				: (m_bValtanProductFallbackReady
					   ? "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED; admission failed, so no unpinned Product files were reopened: " +
							 Diagnostic.strStatus + RetryStatus
					   : "Valtan canonical Product read admission failed; no unpinned fallback read was attempted: " +
							 Diagnostic.strStatus + RetryStatus);

		if (VALTAN_CANONICAL_READ_FAILURE_KIND::WRITER_BUSY == Diagnostic.eFailure)
		{
			m_strValtanPatternTreeStatus =
				"Waiting for Valtan data publication. " +
				(m_strActiveValtanGraphRefreshRevision.empty()
					 ? string(
						   "The Pattern tree will retry automatically; authored Effect browsing remains independent. ")
					 : string("The requested Save revision remains pinned; retry that revision after publication. ")) +
				Diagnostic.strStatus;
		}

		return false;
	}

	/* A busy publisher is retried without rebuilding the catalog or parsing
	   the source animation index on every retry. Keep the prior indexes intact. */
	Initialize_CatalogMetadataView();

	// Source names remain available after Source Save, before Product Publish.
	// Stage them separately so a failed strict join cannot hide editable sources.
	VALTAN_PATTERN_TREE_VIEW FriendlySourceView;

	const bool_t bFriendlySourceReady = Load_ValtanFriendlyNames(CanonicalAdmission, FriendlySourceView);

	if (!CValtanPatternTree::Load_WhileAdmitted(CanonicalAdmission, Staged, Diagnostic))
	{
		string Status = Diagnostic.strStatus;

		if (Diagnostic.Requires_ProductProjection())
		{
			Status = "REPROJECTION_REQUIRED: the generated Product is older than "
					 "the joined Valtan source; pattern browsing falls back to the pinned "
					 "Product until Save/Project succeeds. Recovery command: " +
					 string{VALTAN_CANONICAL_READ_DIAGNOSTIC::PRODUCT_PROJECTION_COMMAND} + " | " + Status;

			if (!Diagnostic.strRejectedPatternId.empty())
			{
				Status += " | quarantined source owner=" + Diagnostic.strRejectedPatternId;

				if (!Diagnostic.strRejectedStageId.empty())
				{
					Status += "/" + Diagnostic.strRejectedStageId;
				}
			}
		}

		if (m_bValtanPatternTreeLoaded)
		{
			m_eValtanPatternTreeAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
			m_strValtanPatternTreeStatus = "Valtan tree reload preserved the previous tree: " + Status;
		}
		else
		{
			(void)Stage_ValtanProductFallback(CanonicalAdmission, Status);
		}

		return false;
	}

	VALTAN_TOOL_TEST_INVENTORY StagedTestInventory;
	string InventoryError;

	if (!CValtanPatternTree::Build_PlayablePatternInventory(Staged, StagedTestInventory, InventoryError))
	{
		if (m_bValtanPatternTreeLoaded)
		{
			m_eValtanPatternTreeAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
			m_strValtanPatternTreeStatus = "Valtan tree reload preserved the previous tree: " + InventoryError;
		}
		else
		{
			(void)Stage_ValtanProductFallback(CanonicalAdmission, InventoryError);
		}

		return false;
	}

	VALTAN_CANONICAL_READ_DIAGNOSTIC CurrentDiagnostic;

	if (!CanonicalAdmission.Validate_StillCurrent(CurrentDiagnostic))
	{
		if (CurrentDiagnostic.Is_AutomaticRetryable())
		{
			Schedule_ValtanPatternTreeReloadRetry();
		}

		m_eValtanPatternTreeAdmission = (m_bValtanPatternTreeLoaded || m_bValtanProductFallbackReady)
											? VALTAN_VIEW_ADMISSION::STALE_PRESERVED
											: VALTAN_VIEW_ADMISSION::REJECTED;
		m_strValtanPatternTreeStatus =
			m_bValtanPatternTreeLoaded
				? "Valtan tree generation changed before commit; previous tree was preserved: " +
					  CurrentDiagnostic.strStatus
				: (m_bValtanProductFallbackReady
					   ? "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED; strict tree generation changed before commit: " +
							 CurrentDiagnostic.strStatus
					   : "Valtan tree generation changed before commit: " + CurrentDiagnostic.strStatus);
		return false;
	}

	string ExactRevisionStatus;

	if (!m_strActiveValtanGraphRefreshRevision.empty() &&
		(nullptr == m_pBalanceTool || !m_pBalanceTool->Verify_ValtanCanonicalSourceRevision_WhileAdmitted(
										  CanonicalAdmission,
										  m_strActiveValtanGraphRefreshRevision,
										  ExactRevisionStatus)))
	{
		/* Staged and validated locals fall out of scope. The previously committed
		   tree, inventory, selection and caches remain byte-for-byte untouched. */
		Preserve_ValtanGraphForStaleRevision(
			m_strActiveValtanGraphRefreshRevision,
			"before commit",
			nullptr == m_pBalanceTool ? "Balance revision owner is unavailable." : ExactRevisionStatus);
		return false;
	}

	// Reuse the source projection staged above; names do not gate Product admission.
	Staged.EffectResourceDisplayLabels = bFriendlySourceReady
											 ? std::move(FriendlySourceView.EffectResourceDisplayLabels)
											 : m_ValtanPatternTree.EffectResourceDisplayLabels;

	const string Status = Diagnostic.strStatus;

	m_ValtanPatternTree = std::move(Staged);
	m_ValtanToolTestInventory = std::move(StagedTestInventory);
	m_bValtanPatternTreeLoaded = true;
	m_eValtanPatternTreeAdmission = VALTAN_VIEW_ADMISSION::ADMITTED;
	m_ValtanProductFallbackEncounter.Clear();
	m_bValtanProductFallbackReady = false;
	m_strValtanPatternTreeStatus = Status;

	if (!Refresh_ValtanPatternAuthoringEffects())
	{
		/* Draft attachment ownership is a Tool-only sidecar, not a Product
		   admission dependency.  Keep the valid Server Pattern inventory visible
		   and disable only the unavailable Draft authoring surface. */
		m_strValtanPatternTreeStatus =
			Status + " | Draft Effect index unavailable: " + m_strValtanPatternAuthoringEffectsStatus;
	}

	/* Explicit Refresh is also the retry boundary for a repaired authored
	   document that was previously observed as invalid or non-drawable. */
	m_ValtanUnifiedEffectCaches.clear();

	if (!m_strSelectedValtanPatternId.empty())
	{
		const VALTAN_PATTERN_VIEW* pSelected = Find_ValtanPattern(m_strSelectedValtanPatternId);

		if (nullptr == pSelected || !Is_ValtanAllEffectsPattern(*pSelected))
		{
			m_strSelectedValtanPatternId.clear();
		}
	}

	m_bValtanPatternTreeLastRefreshSucceeded = true;

	return true;
}

// strExpectedSourceRevision 값을 m_strActiveValtanGraphRefreshRevision에 기록한다.
bool_t CEffect_Tool::Refresh_ValtanPatternTreeForRevision(const string& strExpectedSourceRevision)
{
	// 판단 1. 패턴 트리를 다시 읽기 전후의 소스 리비전을 기대값과 비교한다. 불러오는 도중 바뀐 트리를 특정 리비전에서 승인한 자료로 쓰지 않는다.
	if (!Observe_ExpectedValtanSourceRevision(strExpectedSourceRevision, "before parse"))
	{
		return false;
	}

	m_strActiveValtanGraphRefreshRevision = strExpectedSourceRevision;

	const bool_t bRefreshed = Refresh_ValtanPatternTree();

	m_strActiveValtanGraphRefreshRevision.clear();

	if (!bRefreshed)
	{
		/* A guarded Save receipt must never degrade into the ordinary unpinned
		   automatic retry, which could later commit a different generation. */
		m_bValtanPatternTreeReloadRetryPending = false;

		if (VALTAN_GRAPH_REFRESH_STATE::STALE_REVISION != m_eValtanGraphRefreshState)
		{
			m_eValtanGraphRefreshState = VALTAN_GRAPH_REFRESH_STATE::FAILED;
		}

		return false;
	}

	m_strCommittedValtanGraphRevision = strExpectedSourceRevision;
	m_eValtanGraphRefreshState = VALTAN_GRAPH_REFRESH_STATE::ADMITTED;
	m_strValtanPatternTreeStatus += " | EXACT_SAVE_REVISION " + strExpectedSourceRevision + " admitted.";

	return true;
}

// m_bValtanGraphRefreshRequested 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_bValtanGraphRefreshRequested에 기록한다. Refresh_AllEffects에 true를 인자로 전달한다.
void CEffect_Tool::Process_PendingValtanGraphRefresh()
{
	if (!m_bValtanGraphRefreshRequested)
	{
		return;
	}

	const string ExpectedRevision = std::move(m_strPendingValtanGraphRefreshRevision);

	m_strPendingValtanGraphRefreshRevision.clear();
	m_bValtanGraphRefreshRequested = false;

	/* The canonical tree is the revision gate. Do not mutate any of the related
	   All Effects indexes until its staged read has committed the requested
	   Save receipt. */
	if (!Refresh_ValtanPatternTreeForRevision(ExpectedRevision))
	{
		return;
	}

	const bool_t bAllEffectsReady = Refresh_AllEffects(true);
	const bool_t bDataFilesReady = Refresh_DataFiles();
	const bool_t bResourceSnapshotReady = Refresh_ValtanEffectResourceSnapshot();

	// 판단 1. 정확한 패턴 트리 갱신과 관련 자료 뷰의 갱신 결과를 따로 기록한다. 보조 뷰 실패 때문에 성공적으로 확인한 트리 자체까지 무효화하지 않는다.
	if (!bAllEffectsReady || !bDataFilesReady || !bResourceSnapshotReady)
	{
		m_eValtanGraphRefreshState = VALTAN_GRAPH_REFRESH_STATE::FAILED;
		m_strValtanPatternTreeStatus +=
			" | RELATED_REFRESH_FAILED: the exact Pattern tree remains admitted, but one or more Effect indexes preserved their previous snapshot.";
	}
}

// 호출 위치 · CEffect_Tool::Refresh_ValtanPatternTreeForRevision
// bMatches 조건이 켜진 경우 true를 반환한다. m_pBalanceTool->Get_ValtanPublishSourceRevision에 CurrentRevision, RevisionStatus를 인자로 전달한다.
bool_t CEffect_Tool::Observe_ExpectedValtanSourceRevision(
	const string& strExpectedSourceRevision, const char_t* const pPhase)
{
	string CurrentRevision;
	string RevisionStatus;
	const bool_t bMatches = nullptr != m_pBalanceTool &&
							m_pBalanceTool->Get_ValtanPublishSourceRevision(CurrentRevision, RevisionStatus) &&
							CurrentRevision == strExpectedSourceRevision;

	if (bMatches)
	{
		return true;
	}

	const string Diagnostic =
		"Observed " + (CurrentRevision.empty() ? string("UNAVAILABLE") : CurrentRevision) + ". " +
		(nullptr == m_pBalanceTool ? string("Balance revision owner is unavailable.") : RevisionStatus);

	Preserve_ValtanGraphForStaleRevision(strExpectedSourceRevision, pPhase, Diagnostic);

	return false;
}

// 호출 위치 · CEffect_Tool::Observe_ExpectedValtanSourceRevision
// true 값을 m_bValtanPatternTreeLoadAttempted에 기록한다.
void CEffect_Tool::Preserve_ValtanGraphForStaleRevision(
	const string& strExpectedSourceRevision, const char_t* const pPhase, const string& strDiagnostic)
{
	m_bValtanPatternTreeLoadAttempted = true;
	m_bValtanPatternTreeLastRefreshSucceeded = false;
	m_bValtanPatternTreeReloadRetryPending = false;
	m_eValtanGraphRefreshState = VALTAN_GRAPH_REFRESH_STATE::STALE_REVISION;
	m_eValtanPatternTreeAdmission = (m_bValtanPatternTreeLoaded || m_bValtanProductFallbackReady)
										? VALTAN_VIEW_ADMISSION::STALE_PRESERVED
										: VALTAN_VIEW_ADMISSION::REJECTED;
	m_strValtanPatternTreeStatus = "STALE_REVISION: All Effects refresh preserved the previous Pattern tree at " +
								   string(nullptr == pPhase ? "revision check" : pPhase) + "; expected Save receipt " +
								   (strExpectedSourceRevision.empty() ? string("NONE") : strExpectedSourceRevision) +
								   ". " + strDiagnostic;
}

// true 값을 m_bValtanPatternTreeReloadRetryPending에 기록한다.
void CEffect_Tool::Schedule_ValtanPatternTreeReloadRetry()
{
	m_bValtanPatternTreeReloadRetryPending = true;
	m_dNextValtanPatternTreeReloadRetrySeconds = ImGui::GetTime() + VALTAN_PATTERN_TREE_RELOAD_RETRY_SECONDS;
}

// Staged의 내용을 m_ValtanProductFallbackEncounter로 이동해 보관한다. Staged.Load에 ProductStatus를 인자로 전달한다.
bool_t CEffect_Tool::Stage_ValtanProductFallback(
	const CValtanCanonicalProductReadAdmission& Admission, const string& strStrictFailure)
{
	CEncounterPatternReference Staged;
	string ProductStatus;

	if (!Staged.Load(CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanEncounter.json"), ProductStatus))
	{
		m_eValtanPatternTreeAdmission =
			m_bValtanProductFallbackReady ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
		m_strValtanPatternTreeStatus =
			m_bValtanProductFallbackReady
				? "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED; strict join and fallback refresh failed. Strict failure: " +
					  strStrictFailure + " | Product failure: " + ProductStatus
				: "Valtan strict join failed and generated Product fallback could not load: " + strStrictFailure +
					  " | " + ProductStatus;
		return false;
	}

	string CurrentStatus;

	// 판단 1. 대체 카탈로그를 디스크에서 읽은 뒤에도 승인 근거가 최신인지 다시 확인한다. 갱신 중 리비전이 바뀌면 사용 중인 이전 자료를 보존해 오래된 결과로 교체하지 않는다.
	if (!Admission.Validate_StillCurrent(CurrentStatus))
	{
		Schedule_ValtanPatternTreeReloadRetry();
		m_eValtanPatternTreeAdmission =
			m_bValtanProductFallbackReady ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
		m_strValtanPatternTreeStatus =
			m_bValtanProductFallbackReady
				? "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED; Product generation changed before fallback commit: " +
					  CurrentStatus
				: "Generated Product fallback generation changed before commit: " + CurrentStatus;
		return false;
	}

	m_ValtanProductFallbackEncounter = std::move(Staged);
	m_bValtanProductFallbackReady = true;
	m_eValtanPatternTreeAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
	m_strValtanPatternTreeStatus =
		"READ-ONLY PRODUCT FALLBACK: " + std::to_string(m_ValtanProductFallbackEncounter.Get_Patterns().size()) +
		" generated Product patterns remain visible. Product-linked Pattern editing and Server playback stay blocked. Strict failure: " +
		strStrictFailure;

	return true;
}

NS_END

NS_BEGIN(EffectToolDetail)

// strEffectAssetId가 VALTAN_EXACT_HISTORY_EFFECT_ASSET_ID, VALTAN_EXACT_HISTORY_V1_EFFECT_ASSET_ID 허용값 중 하나인지 확인한다.
bool Is_ValtanExactHistoryPreviewEffectAssetId(const string_view strEffectAssetId)
{
	return strEffectAssetId == VALTAN_EXACT_HISTORY_EFFECT_ASSET_ID ||
		   strEffectAssetId == VALTAN_EXACT_HISTORY_V1_EFFECT_ASSET_ID;
}

// 발탄 이력 바인딩 ID와 이펙트 에셋·미리보기 에셋 대응을 대조해 정확한 이력 항목인지 판단한다.
bool Matches_ValtanExactHistoryBinding(
	const string_view strBindingId,
	const string_view strBindingEffectAssetId,
	const string_view strPreviewEffectAssetId)
{
	return strBindingId == VALTAN_EXACT_HISTORY_BINDING_ID &&
		   strBindingEffectAssetId == VALTAN_EXACT_HISTORY_EFFECT_ASSET_ID &&
		   Is_ValtanExactHistoryPreviewEffectAssetId(strPreviewEffectAssetId);
}

// 직접 호출 · CEffect_Tool::Can_PlayValtanServerPattern
// ETOUI(Client::LEVEL::VALTAN_ARENA) == iLevel 조건을 만족하는 경우 VALTAN_ARENA_BOSS_PLACEMENT_ID를 반환한다. 그 밖에는 nullptr를 반환한다.
const char_t* Resolve_ValtanServerPatternBossPlacement(const uint32_t iLevel)
{
	return ETOUI(Client::LEVEL::VALTAN_ARENA) == iLevel ? VALTAN_ARENA_BOSS_PLACEMENT_ID : nullptr;
}

// 디버그 작업공간의 공통 Complete Play 대상에서 선택한 패턴을 동기화한다.
void Select_SharedCompletePlayPattern(const string& strPatternId)
{
#ifdef _DEBUG
	if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands())
	{
		(void)pApp->Debug_SelectCompletePlayPattern(strPatternId);
	}
#else
	UNREFERENCED_PARAMETER(strPatternId);
#endif
}

static void Count_PatternReferences(
	const string& strEffectAssetId, size_t& iCount, const Client::VALTAN_PATTERN_VIEW& Pattern)
{
	for (const Client::VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
	{
		for (const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Stage.ProductCues)
		{
			if (Cue.strEffectAssetId == strEffectAssetId || Cue.strV1EffectAssetId == strEffectAssetId)
			{
				++iCount;
			}
		}

		for (const Client::VALTAN_STAGE_EFFECT_VIEW& Effect : Stage.Effects)
		{
			if (Effect.strEffectAssetId == strEffectAssetId)
			{
				++iCount;
			}
		}

		for (const Client::VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Effect : Stage.CombatObjectEffects)
		{
			if (Effect.strEffectAssetId == strEffectAssetId)
			{
				++iCount;
			}
		}
	}
}

// 발탄 제품 패턴들의 큐를 순회해 지정 이펙트 에셋 ID가 참조되는 수를 센다.
size_t Count_ValtanProductReferences(const Client::VALTAN_PATTERN_TREE_VIEW& Tree, const string& strEffectAssetId)
{
	size_t iCount = 0u;

	for (const Client::VALTAN_PATTERN_VIEW& Pattern : Tree.Gimmicks)
	{
		Count_PatternReferences(strEffectAssetId, iCount, Pattern);
	}

	for (const Client::VALTAN_PATTERN_VIEW& Pattern : Tree.Rotation)
	{
		Count_PatternReferences(strEffectAssetId, iCount, Pattern);
	}

	for (const Client::VALTAN_INDEPENDENT_EFFECT_VIEW& Effect : Tree.IndependentEffects)
	{
		if (Effect.strEffectAssetId == strEffectAssetId)
		{
			++iCount;
		}
	}

	return iCount;
}

// false 값을 인자 bOutProductOwned에 기록한다. Client::CValtanPatternTree::Load에 FreshTree, TreeStatus를 인자로 전달한다.
bool_t Try_LockAndInspectAuthoritativeProductOwnership(
	const string& strEffectAssetId,
	CAuthoritativeProductSourceReadLocks& SourceLocks,
	bool_t& bOutProductOwned,
	string& strOutStatus)
{
	bOutProductOwned = false;

	if (!SourceLocks.Try_Acquire(strOutStatus))
	{
		return false;
	}

	bool_t bCatalogContains = false;

	// 판단 1. Count_ValtanProductReferences도 strEffectAssetId를 사용하므로 먼저
	// Try_ContainsSourceRegistrationFresh의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Client::CEffectCatalog::Try_ContainsSourceRegistrationFresh(strEffectAssetId, bCatalogContains, strOutStatus))
	{
		return false;
	}

	Client::VALTAN_PATTERN_TREE_VIEW FreshTree;
	string TreeStatus;

	if (!Client::CValtanPatternTree::Load(FreshTree, TreeStatus))
	{
		strOutStatus = "Fresh Valtan Product graph preflight failed; the Draft was preserved. " + TreeStatus;
		return false;
	}

	const size_t iReferenceCount = Count_ValtanProductReferences(FreshTree, strEffectAssetId);
	bOutProductOwned = bCatalogContains || 0u != iReferenceCount;
	strOutStatus =
		bOutProductOwned
			? ("Authoritative Product owns the Effect (Valtan references=" + std::to_string(iReferenceCount) + ").")
			: "Authoritative Product does not own the Draft Effect.";

	return true;
}

// Command가 비어 있는 경우 또는 WorkingDirectory가 비어 있는 경우 false를 반환한다. nullptr 값을 인자 hOutProcess에 기록한다. Process.hProcess 값을 hOutProcess에 대응시켜 기록한다.
bool Start_OwnedToolProcess(
	wstring Command,
	const std::filesystem::path& WorkingDirectory,
	const string_view strLabel,
	HANDLE& hOutProcess,
	string& strOutStatus)
{
	hOutProcess = nullptr;

	if (Command.empty() || WorkingDirectory.empty())
	{
		strOutStatus = string(strLabel) + " command is invalid.";
		return false;
	}

	const auto Process = Client::CToolProcessRunner{}.Start(Command, WorkingDirectory.c_str());

	if (!Process.hProcess)
	{
		strOutStatus = "Could not start " + string(strLabel) + ".";
		return false;
	}

	hOutProcess = Process.hProcess;
	strOutStatus = string(strLabel) + " started.";

	return true;
}

// Command가 비어 있는 경우 또는 WorkingDirectory가 비어 있는 경우 false를 반환한다. CloseHandle에 Process.hProcess를 인자로 전달한다.
bool Run_OwnedToolProcess(
	wstring Command,
	const std::filesystem::path& WorkingDirectory,
	const DWORD iTimeoutMilliseconds,
	const string_view strLabel,
	string& strOutStatus)
{
	if (Command.empty() || WorkingDirectory.empty())
	{
		strOutStatus = string(strLabel) + " command is invalid.";
		return false;
	}

	const auto Process = Client::CToolProcessRunner{}.Start(Command, WorkingDirectory.c_str());

	if (!Process.hProcess)
	{
		strOutStatus = "Could not start " + string(strLabel) + ".";
		return false;
	}

	const DWORD iWait = WaitForSingleObject(Process.hProcess, iTimeoutMilliseconds);

	// 판단 1. 관리하는 도구 프로세스가 제한 시간 안에 끝나는지 확인한다. 타임아웃과 실제 종료 코드를 나눠 호출자가 저장·게시 성공 여부를 판단하게 한다.
	if (WAIT_TIMEOUT == iWait)
	{
		TerminateProcess(Process.hProcess, 124u);
		WaitForSingleObject(Process.hProcess, 5000u);
		CloseHandle(Process.hProcess);
		strOutStatus = string(strLabel) + " timed out; its owned process was terminated.";
		return false;
	}

	DWORD iExitCode = 1u;
	const bool bSucceeded =
		WAIT_OBJECT_0 == iWait && GetExitCodeProcess(Process.hProcess, &iExitCode) && 0u == iExitCode;

	CloseHandle(Process.hProcess);
	strOutStatus = bSucceeded ? string(strLabel) + " succeeded."
							  : string(strLabel) + " failed with exit code " + std::to_string(iExitCode) + ".";

	return bSucceeded;
}

// 클립 이름을 에셋 ID에 쓸 수 있는 접미사로 정리해 effect.valtan.user. 아래의 버전 v001 ID를 만든다.
string Build_ValtanV0EffectAssetId(const string_view ClipName)
{
	string Suffix;
	Suffix.reserve((std::min)(ClipName.size(), size_t{80u}));
	bool_t bPreviousSeparator = false;

	// 판단 1. Suffix에 넣을 값은 ClipName의 각 항목에서 가져온다.
	for (const char_t Character : ClipName)
	{
		const unsigned char Value = static_cast<unsigned char>(Character);

		if (0 != std::isalnum(Value))
		{
			if (Suffix.size() >= 80u)
			{
				break;
			}

			Suffix.push_back(static_cast<char_t>(std::tolower(Value)));
			bPreviousSeparator = false;
		}
		else if (!Suffix.empty() && !bPreviousSeparator)
		{
			Suffix.push_back('-');
			bPreviousSeparator = true;
		}
	}

	// 판단 2. Suffix에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
	while (!Suffix.empty() && '-' == Suffix.back())
	{
		Suffix.pop_back();
	}

	if (Suffix.empty())
	{
		Suffix = "cue";
	}

	return "effect.valtan.user." + Suffix + ".v001";
}

NS_END
