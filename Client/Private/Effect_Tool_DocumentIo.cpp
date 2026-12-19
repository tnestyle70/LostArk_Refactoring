#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"
#include "DataJson.h"
#include "Effect_RuntimeAuthority.h"
#include "Loading_CharacterSkillBinding.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectCatalogParser.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_DocumentRenderer.h"
#include "Effect_DirectAuthoredSourceIndex.h"
#include "EffectResourceCatalog.h"
#include "Effect_Object.h"
#include "Effect_Presentation.h"
#include "Effect_VisualProgramCorpus.h"
#include "GameInstance.h"
#include "Logic_DimensionMaster.h"
#include "Logic_LanceMaster.h"
#include "MapEffectPlayer.h"
#include "Profiler.h"
#include "Model.h"
#include "Transform.h"
#include "CharacterPreviewPanel.h"
#include "EffectAuthoringSequencer.h"
#include "EffectAuthoringResourceTree.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

struct CEffect_Tool::CLASS_EFFECT_COLLECTION final
{
	const vector<PLAYER_SKILL_DEFINITION>& Skills;
	vector<EFFECT_SKILL_TREE_ENTRY>& Staged;
	map<LostArk::Shared::SKILL_ID, size_t>& EntryIndices;
	string& ClassError;
	size_t& iProductCueCount;
	size_t& iProductSkillCount;
	size_t& iSourceReferenceCount;
	set<string>& MissingAuthoredTargets;
};

struct CEffect_Tool::EFFECT_DIRECTORY_SCAN final
{
	vector<EFFECT_DATA_FILE_ENTRY>& Staged;
	set<string>& AssetIds;
	set<string>& StagedDomainIds;
	map<string, string>& SkillDomains;
	size_t& iRejectedDocumentCount;
	string& strFirstRejectedDocument;
};

// m_ActiveDocument가 설정되지 않은 경우 false를 반환한다. Apply_ParticleSystemDraft에 Staged를 인자로 전달한다.
bool_t CEffect_Tool::Try_ApplyDraftAndSave()
{
	const bool_t bJoinedValtanPatternDocument =
		!m_strActiveValtanPatternDraftId.empty() ||
		(m_ValtanProductPreview.has_value() && !m_ValtanProductPreview->bEditorSourceClip) ||
		m_ValtanCombatObjectIndependentPreview.has_value() || 0u != m_iValtanWorldOwnerStageDurationMs;

	if (bJoinedValtanPatternDocument && !Can_MutateValtanView(m_eValtanPatternTreeAdmission))
	{
		m_strDocumentStatus =
			"Apply + Save requires a freshly ADMITTED Valtan Pattern view; the open draft was preserved without writing.";
		return false;
	}

	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value())
	{
		m_strDocumentStatus = "There is no active Document to save.";
		return false;
	}

	if (EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource &&
		EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource)
	{
		m_strDocumentStatus = "Promote or Save As this view before applying an Authored save.";
		return false;
	}

	const bool_t bParticleDraft = m_EffectDetail.bParticleSystemDraftDirty;
	const bool_t bDetailDraft = m_EffectDetail.bDetailDraftDirty;
	const bool_t bModelCueDraft = m_EffectDetail.bModelCueDraftDirty;

	if (bParticleDraft || bDetailDraft || bModelCueDraft)
	{
		EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

		if ((bParticleDraft && !Apply_ParticleSystemDraft(Staged)) || (bDetailDraft && !Apply_DetailDraft(Staged)) ||
			(bModelCueDraft && !Apply_ModelCueDraft(Staged)) || !Try_CommitDocument(std::move(Staged)))
		{
			m_strDocumentStatus = "Apply + Save rejected; active file and preview were preserved.";
			return false;
		}

		if (bParticleDraft)
		{
			m_EffectDetail.ParticleSystemDraft = m_ActiveDocument->ParticleSystem;
			m_EffectDetail.bParticleSystemDraftDirty = false;
		}

		if (bDetailDraft)
		{
			if (const EFFECT_ELEMENT_DESC* pCommitted = Find_SelectedElement())
			{
				m_EffectDetail.ElementDraft = *pCommitted;
				Refresh_DetailDraftAdmission(*pCommitted);
			}

			m_EffectDetail.bDetailDraftDirty = false;
			m_EffectDetail.bDetailDraftPreviewPending = false;
			m_EffectDetail.bDetailDraftPreviewRestartRequested = false;
		}

		if (bModelCueDraft)
		{
			if (const EFFECT_MODEL_CUE_DESC* pCommitted = Find_SelectedModelCue())
			{
				m_EffectDetail.ModelCueDraft = *pCommitted;
			}

			m_EffectDetail.bModelCueDraftDirty = false;
		}
	}

	if (!m_bDocumentDirty)
	{
		m_strDocumentStatus = "Already saved.";
		m_EffectDetail.strStatus.clear();
		return true;
	}

	const bool_t bSaved =
		Try_SaveDocument((bParticleDraft || bDetailDraft || bModelCueDraft) && m_bActiveDocumentDrawable);

	if (bSaved)
	{
		m_EffectDetail.strStatus.clear();
	}

	return bSaved;
}

// false를 Try_SaveDocument에 전달해 얻은 결과를 반환한다.
bool_t CEffect_Tool::Try_SaveDocument()
{
	return Try_SaveDocument(false);
}

void CEffect_Tool::Refresh_ObservedValtanProductCache(const std::filesystem::path& Path)
{
	const auto ValtanCache = m_ValtanUnifiedEffectCaches.find(m_ActiveDocument->strEffectAssetId);

	if (ValtanCache == m_ValtanUnifiedEffectCaches.end())
	{
		return;
	}

	ValtanCache->second = {};
	(void)Refresh_UnifiedEffectCache(ValtanCache->second, Path, m_ActiveDocument->strEffectAssetId);
}

// 직접 호출 위치 · CEffect_Tool::Try_ApplyDraftAndSave(Effect_Tool_DocumentIo.cpp).
bool_t CEffect_Tool::Try_SaveDocument(const bool_t bPreviewCommittedByApply)
{
	const bool bSequencerActive = m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_Active();

	if (bSequencerActive)
	{
		m_Sequencer.pSequencer->Preserve_ClockDuringAuthoring();
	}

	const bool_t bJoinedValtanPatternDocument =
		!m_strActiveValtanPatternDraftId.empty() ||
		(m_ValtanProductPreview.has_value() && !m_ValtanProductPreview->bEditorSourceClip) ||
		m_ValtanCombatObjectIndependentPreview.has_value() || 0u != m_iValtanWorldOwnerStageDurationMs;

	if (bJoinedValtanPatternDocument && !Can_MutateValtanView(m_eValtanPatternTreeAdmission))
	{
		m_strDocumentStatus =
			"Save requires a freshly ADMITTED Valtan Pattern view; the open draft was preserved without writing.";
		return false;
	}

	// 판단 1. EFFECT_DETAIL_SELECTION::RUNTIME_OCCURRENCE 상태에 들어온 경우의 동작은 Try_SaveRuntimeOccurrenceTuning
	// 호출로 처리한다.
	if (EFFECT_DETAIL_SELECTION::RUNTIME_OCCURRENCE == m_EffectDetail.eSelection)
	{
		return Try_SaveRuntimeOccurrenceTuning();
	}

	// 판단 2. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value())
	{
		m_strDocumentStatus = "There is no active Document to save.";
		return false;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_strDocumentStatus = "Apply or Revert the open Detail draft before saving the Document.";
		return false;
	}

	const std::filesystem::path Path = CEffectCatalog::Get_DirectAuthoredPath(m_ActiveDocument->strEffectAssetId);

	if (EFFECT_DOCUMENT_SOURCE::IMPORTED == m_eActiveDocumentSource)
	{
		m_strDocumentStatus = "Imported Effect must use Save As to create a unique Authored ID.";
		return false;
	}

	if (EFFECT_DOCUMENT_SOURCE::MIGRATION_REFERENCE == m_eActiveDocumentSource)
	{
		m_strDocumentStatus =
			"Legacy/Rollback migration references are immutable; use Save As for a new Authored Effect.";
		return false;
	}

	if (EFFECT_DOCUMENT_SOURCE::RUNTIME_ASSEMBLY == m_eActiveDocumentSource ||
		EFFECT_DOCUMENT_SOURCE::RUNTIME_COMPONENT == m_eActiveDocumentSource ||
		EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource)
	{
		m_strDocumentStatus =
			"Runtime Assembly/WFX/Visual Program views are immutable copies; use Save As for a new Authored Effect.";
		return false;
	}

	if (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource && std::filesystem::is_regular_file(Path))
	{
		m_strDocumentStatus = "Save refuses to replace an existing Authored file from New; use Save As.";
		return false;
	}

	string FreshnessStatus;

	if (!Validate_ActiveRegistryBoundTestFreshness(FreshnessStatus))
	{
		m_strDocumentStatus = "Save rejected: registry-bound test source freshness failed. " + FreshnessStatus;
		return false;
	}

	const bool_t bRegisteredDirectProduct =
		CEffectCatalog::Is_DirectAuthoredDocument(m_ActiveDocument->strEffectAssetId);

	// Deleting the last authored row is an intentional silent Product source.
	// Partially configured visible rows still require the drawable contract.
	string EmptySourceStatus;
	const bool_t bEmptyProductSource = bRegisteredDirectProduct && !m_ActiveDocument->bSourceContract &&
									   m_ActiveDocument->Elements.empty() && m_ActiveDocument->ModelCues.empty() &&
									   m_ActiveDocument->OwnerControls.empty() &&
									   m_ActiveDocument->RuntimeExtensions.Is_Empty() &&
									   CEffectDocumentCodec::Validate(*m_ActiveDocument, EmptySourceStatus);

	if (bRegisteredDirectProduct && !m_bActiveDocumentDrawable && !bEmptyProductSource)
	{
		m_strDocumentStatus = "Save rejected: this Effect is bound to Product gameplay, so a "
							  "non-drawable partial draft cannot replace its canonical source. "
							  "Use Save As for an unbound draft. " +
							  m_strActiveDocumentDrawableError;
		return false;
	}

	const bool_t bWasAuthored = EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource;
	const string PreviousBaselineCanonical = m_strActiveDocumentBaselineCanonical;

	if (bRegisteredDirectProduct && (!bWasAuthored || PreviousBaselineCanonical.empty()))
	{
		m_strDocumentStatus = "Save rejected: a bound Product Effect has no restorable authored "
							  "baseline.";
		return false;
	}

	optional<EFFECT_DOCUMENT_DESC> PreviousCommittedDocument;

	if (bRegisteredDirectProduct)
	{
		EFFECT_DOCUMENT_DESC Previous;
		string PreviousLoadError;

		if (!CEffectDocumentCodec::Load(Path, Previous, PreviousLoadError) ||
			Previous.strEffectAssetId != m_ActiveDocument->strEffectAssetId ||
			CEffectDocumentCodec::Serialize(Previous) != PreviousBaselineCanonical)
		{
			m_strDocumentStatus =
				"Save rejected: the direct-authored Product Effect no longer matches its restorable disk baseline.";

			if (!PreviousLoadError.empty())
			{
				m_strDocumentStatus += " " + PreviousLoadError;
			}

			return false;
		}

		PreviousCommittedDocument = std::move(Previous);
	}

	string SavedCanonical;
	string Error;

	if (Path.empty() || !CEffectDocumentCodec::Save_AtomicIfUnchanged(
							Path,
							*m_ActiveDocument,
							bWasAuthored ? string_view(PreviousBaselineCanonical) : string_view{},
							Error,
							&SavedCanonical))
	{
		m_strDocumentStatus = Path.empty() ? "Effect authoring path escaped Data/Effects/Authored." : Error;
		return false;
	}

	string ProductReloadStatus;

	if (bRegisteredDirectProduct && !CEffectPresentationService::Reload_SelectedProductEffect(
										m_pDevice,
										m_pContext,
										m_ActiveDocument->strEffectAssetId,
										Path,
										ProductReloadStatus))
	{
		string RollbackStatus;
		const bool_t bDiskRestored =
			PreviousCommittedDocument.has_value() && CEffectDocumentCodec::Save_AtomicIfUnchanged(
														 Path,
														 *PreviousCommittedDocument,
														 SavedCanonical,
														 RollbackStatus);

		m_bDocumentDirty = true;
		m_bActiveDocumentMatchesRuntime = false;

		if (bDiskRestored)
		{
			m_strActiveDocumentBaselineCanonical = PreviousBaselineCanonical;
			m_strDocumentStatus =
				"Product Effect activation failed; the previous disk source was restored and the edited draft remains open. Product runtime rollback status: " +
				ProductReloadStatus;
		}
		else
		{
			EFFECT_DOCUMENT_DESC CurrentDisk;
			string CurrentDiskError;

			if (CEffectDocumentCodec::Load(Path, CurrentDisk, CurrentDiskError) &&
				CEffectDocumentCodec::Serialize(CurrentDisk) == SavedCanonical)
			{
				m_strActiveDocumentBaselineCanonical = SavedCanonical;
			}

			m_strDocumentStatus =
				"CRITICAL: Product Effect activation failed and exact disk rollback did not complete. The previous prepared runtime target remains active: " +
				ProductReloadStatus + " | disk rollback: " + RollbackStatus;
		}

		return false;
	}

	m_bDocumentDirty = false;
	m_ActiveDocumentPath = Path;
	m_eActiveDocumentSource = EFFECT_DOCUMENT_SOURCE::AUTHORED;
	m_strActiveDocumentBaselineCanonical = SavedCanonical;
	m_bActiveDocumentMatchesRuntime = false;
	/* Reload_SelectedProductEffect commits a new immutable catalog document for
	   a bound Product source.  Refresh the cached pointer/canonical comparison
	   only after both disk and Product activation have committed, so editor
	   actions that require runtime equivalence become available immediately. */
	Refresh_RuntimeEquivalence();

	/* Keep the Effect Tool's browser cache on the committed source. The
	   Product prepared target above is independently immutable per occurrence;
	   this browser refresh only updates the editor's observed saved row. */

	Refresh_ObservedValtanProductCache(Path);

	if (m_ProductPreview.has_value() &&
		m_ProductPreview->ProductCue.Cue.strEffectAssetId == m_ActiveDocument->strEffectAssetId)
	{
		m_SourcePreviewDocument = *m_ActiveDocument;

		if (!bSequencerActive)
		{
			Synchronize_LoadedSkillPreview();
		}
	}

	bool_t bLocalPreviewUpdated = false;
	const EFFECT_RESOURCE_KEY SavedKey{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId};
	const bool bSequencerUsesSaved = m_Sequencer.pSequencer && m_Sequencer.pSequencer->Uses_Resource(SavedKey);

	// Apply has already prepared this exact ordinary authored document, through
	// either Stage_WorldPreview or its active Sequencer Refresh_Effects path.
	// Product/registry/Valtan sessions retain their separate reload gates.
	const bool_t bReuseAppliedPreview = bPreviewCommittedByApply && !bRegisteredDirectProduct &&
										!bJoinedValtanPatternDocument && !m_ProductPreview.has_value() &&
										!m_ActiveRegistryBoundTestProvenance.has_value();

	if (m_bActiveDocumentDrawable)
	{
		if (bSequencerUsesSaved)
		{
			bLocalPreviewUpdated =
				bSequencerActive && (bReuseAppliedPreview || m_Sequencer.pSequencer->Refresh_Effects(&SavedKey));
			m_Preview.strStatus = m_Sequencer.pSequencer->Status();
		}
		else if (!bSequencerActive)
		{
			Recalculate_PreviewDuration(*m_ActiveDocument);
			bLocalPreviewUpdated =
				(bReuseAppliedPreview && m_WorldPreviewDocument.has_value() && !m_pWorldPreviewObject.expired()) ||
				Stage_WorldPreview(*m_ActiveDocument);

			if (bLocalPreviewUpdated)
			{
				Start_WorldPreviewFromBeginning();
			}
		}
	}

	m_DataFilesWindow.strSelectedAssetId = m_ActiveDocument->strEffectAssetId;
	m_DataFilesWindow.strSelectedElementId.clear();

	// Invalidate only the saved document's lazy Element tree. Other expanded
	// Data Files keep their parsed snapshots, including a failed source row.
	for (EFFECT_DATA_FILE_ENTRY& Entry : m_DataFilesWindow.Files)
	{
		if (Entry.eSource != EFFECT_DOCUMENT_SOURCE::AUTHORED || Entry.strAssetId != m_ActiveDocument->strEffectAssetId)
		{
			continue;
		}

		Entry.pParsedDocument.reset();
		Entry.bDocumentParseAttempted = false;
		Entry.strDocumentParseStatus.clear();
	}

	const bool_t bPreviewUpdateFailed = !bLocalPreviewUpdated && !(bSequencerUsesSaved && !bSequencerActive) &&
										!(bSequencerActive && !bSequencerUsesSaved) && !bEmptyProductSource &&
										m_bActiveDocumentDrawable;

	// 트리 후처리도 저장 계약에 포함되므로 최종 성공에서만 짧은 안내를 확정한다.
	m_strDocumentStatus.clear();
	Attach_AuthoringSaved();

	if (!m_bDocumentDirty)
	{
		m_strDocumentStatus = bPreviewUpdateFailed ? "Saved. Preview update failed." : "Saved.";
	}

	return !m_bDocumentDirty;
}

// strEffectAssetId가 비어 있는 경우 0을 반환한다. m_ValtanAreaMapEffectDocument가 관리하는 상태의 조회를 Get_WorldEffects에 맡긴다.
size_t CEffect_Tool::Count_ProductCueMappings(const string& strEffectAssetId) const
{
	// 판단 1. strEffectAssetId에서 처리할 원소가 하나도 없을 때 반환할 값은 0u이다. 이 경우 순회를 시작할 필요가 없다.
	if (strEffectAssetId.empty())
	{
		return 0u;
	}

	size_t iMappingCount = 0u;

	for (const EFFECT_SKILL_TREE_ENTRY& Entry : m_AllEffectsView.Skills)
	{
		if (Entry.Skill.eCharacterClass == LostArk::Shared::CHARACTER_CLASS_ID::END)
		{
			continue;
		}

		for (const auto& ProductCue : Entry.ProductCues)
		{
			if (ProductCue.Cue.strEffectAssetId == strEffectAssetId)
			{
				++iMappingCount;
			}
		}
	}

	const auto BossMappings = m_BossProductCueMappingCounts.find(strEffectAssetId);

	// 판단 2. BossMappings가 m_BossProductCueMappingCounts의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (BossMappings != m_BossProductCueMappingCounts.end())
	{
		iMappingCount += BossMappings->second;
	}

	if (m_ValtanAreaMapEffectDocument.Is_Ready())
	{
		iMappingCount += static_cast<size_t>(ranges::count(
			m_ValtanAreaMapEffectDocument.Get_WorldEffects(),
			strEffectAssetId,
			&MAP_EFFECT_WORLD_PRESENTATION::effectAssetId));
	}

	return iMappingCount;
}

// Has_ClassMovieContext 검사를 통과한 경우 false를 반환한다. Staged의 내용을 m_ActiveDocument로 이동해 보관한다. m_Sequencer.pResources의 Selected_ParentId 결과를 m_Sequencer.strAuthoringParentId에 기록한다.
bool_t CEffect_Tool::Try_SaveDocumentAs(
	const string& strAssetId, const string& strDisplayName, const string& strParentId)
{
	if (Has_ClassMovieContext())
	{
		m_strDocumentStatus =
			"End Movie Editing before saving under a new Effect ID. Save Changes updates the current Movie Effect.";
		return false;
	}

	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value())
	{
		m_strDocumentStatus = "There is no active Document to save.";
		return false;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_strDocumentStatus = "Apply or Revert the open Detail draft before Save As.";
		return false;
	}

	string FreshnessStatus;

	if (!Validate_ActiveRegistryBoundTestFreshness(FreshnessStatus))
	{
		m_strDocumentStatus = "Save As rejected: registry-bound test source freshness failed. " + FreshnessStatus;
		return false;
	}

	if (m_ActiveRegistryBoundTestProvenance.has_value() &&
		m_ActiveDocument->strEffectAssetId == m_ActiveRegistryBoundTestProvenance->strEffectAssetId)
	{
		m_strDocumentStatus =
			"Registry-bound test candidates cannot be saved under another Effect ID. Use Save Changes so the exact catalog row, document, and source pin remain one contract.";
		return false;
	}

	const bool_t bWasVisualProgramCopy = EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource;
	const bool_t bAdapterPacketVisualCopy = bWasVisualProgramCopy && nullptr != m_pSelectedVisualSourceProjection &&
											m_pSelectedVisualSourceProjection->Get_ProjectionKind() ==
												EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1;

	if (bAdapterPacketVisualCopy)
	{
		m_strDocumentStatus =
			"Adapter-packet Visual Programs cannot be saved through the ordinary Authored Effect codec because that would discard the exact projector/VF/resource packet. Use stable occurrence Transform Save/Reload, or create a separately validated generic authored starting copy.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	Staged.strEffectAssetId = strAssetId;

	if (!strDisplayName.empty())
	{
		Staged.strDisplayName = strDisplayName;
	}

	string Error;

	if (!CEffectDocumentCodec::Validate(Staged, Error))
	{
		m_strDocumentStatus = Error;
		return false;
	}

	const std::filesystem::path Path = CEffectCatalog::Get_DirectAuthoredPath(strAssetId);

	// 판단 2. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (Path.empty())
	{
		m_strDocumentStatus = "Effect Save As path escaped Data/Effects/Authored.";
		return false;
	}

	if (std::filesystem::is_regular_file(Path))
	{
		m_strDocumentStatus = "Save As refuses to overwrite an existing Effect ID.";
		return false;
	}

	if (!CEffectDocumentCodec::Save_AtomicIfUnchanged(Path, Staged, string_view{}, Error))
	{
		m_strDocumentStatus = Error;
		return false;
	}

	// Commit the new editor identity only after its required parent is saved.
	// A failed tree CAS removes only our unchanged new document; the original
	// file, active draft and preview remain intact.
	if (m_Sequencer.pResources && !m_Sequencer.pResources->Attach_Saved(
									  EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT,
									  Staged.strEffectAssetId,
									  Staged.strDisplayName,
									  strParentId,
									  Error))
	{
		string Rollback;
		const bool removed = Remove_EffectDocumentIfCanonical(Path, CEffectDocumentCodec::Serialize(Staged), Rollback);

		m_strDocumentStatus = "Recovery copy parent save failed; the original Effect is preserved. " + Error;
		m_strDocumentStatus +=
			removed ? " The new copy was rolled back."
					: " The new file could not be rolled back and was preserved: " + Path.string() + " | " + Rollback;
		return false;
	}

	const bool_t bWasDrawable = m_bActiveDocumentDrawable;
	string PreviousDrawableError = m_strActiveDocumentDrawableError;

	Clear_ProductCuePreview();
	Clear_DocumentHistory();
	m_ActiveDocument = std::move(Staged);
	m_bMarkedElementIdsNeedPrune = true;
	Set_ActiveDocumentDrawableStatus(bWasDrawable, std::move(PreviousDrawableError));
	m_ActiveDocumentPath = Path;
	m_eActiveDocumentSource = EFFECT_DOCUMENT_SOURCE::AUTHORED;

	if (bWasVisualProgramCopy)
	{
		m_pSelectedVisualSourceProjection.reset();
	}

	m_strActiveDocumentBaselineCanonical = CEffectDocumentCodec::Serialize(*m_ActiveDocument);
	m_bDocumentDirty = false;
	Refresh_RuntimeEquivalence();
	m_DataFilesWindow.strSelectedAssetId = strAssetId;
	m_DataFilesWindow.strSelectedElementId.clear();
	Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), strAssetId);
	Copy_Buffer(m_NewDisplayName.data(), m_NewDisplayName.size(), m_ActiveDocument->strDisplayName);

	if (m_Sequencer.pResources)
	{
		m_Sequencer.strAuthoringParentId = m_Sequencer.pResources->Selected_ParentId();

		const EFFECT_RESOURCE_KEY key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strAssetId};

		m_Sequencer.AuthoringParents[std::to_string(static_cast<int>(key.eOwnerKind)) + ":" + key.strStableId] =
			m_Sequencer.strAuthoringParentId;
	}

	Refresh_DataFiles();
	Refresh_AllEffects();
	m_strDocumentStatus = "Saved.";

	if (bWasVisualProgramCopy)
	{
		m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;

		if (m_bActiveDocumentDrawable && Stage_WorldPreview(*m_ActiveDocument))
		{
			m_strDocumentStatus = "Saved.";
		}
		else if (m_bActiveDocumentDrawable)
		{
			m_strDocumentStatus = "Saved. Preview update failed.";
		}
	}

	return true;
}

// Has_UnappliedDetailDraft 검사를 통과한 경우 false를 반환한다. Staged의 내용을 m_ActiveDocument로 이동해 보관한다. 입력 strAssetId와 m_NewAssetId.data(), m_NewAssetId.size()를 Copy_Buffer에 전달한다.
bool_t CEffect_Tool::Try_SaveSelectedAdapterElementAsGenericAuthoredCopy(const string& strAssetId)
{
	// 판단 1. m_pSelectedVisualSourceProjection의 멤버 Get_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value() || EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM != m_eActiveDocumentSource ||
		nullptr == m_pSelectedVisualSourceProjection ||
		m_pSelectedVisualSourceProjection->Get_ProjectionKind() !=
			EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
		m_EffectDetail.strSelectedElementId.empty())
	{
		m_strDocumentStatus =
			"Select one admitted adapter Decal or Trail Element before creating a generic Authored starting copy.";
		return false;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_strDocumentStatus =
			"Close or revert the open inspection draft before creating a generic Authored starting copy.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged;
	string Error;

	if (!CEffectDocumentCodec::Build_GenericAuthoredElementStartingCopy(
			m_pSelectedVisualSourceProjection->Get_Document(),
			m_EffectDetail.strSelectedElementId,
			strAssetId,
			Staged,
			Error))
	{
		m_strDocumentStatus = "Generic Authored starting copy rejected: " + Error;
		return false;
	}

	const std::filesystem::path Path = CEffectCatalog::Get_DirectAuthoredPath(strAssetId);

	// 판단 2. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (Path.empty())
	{
		m_strDocumentStatus = "Generic Authored starting copy path escaped Data/Effects/Authored.";
		return false;
	}

	if (std::filesystem::is_regular_file(Path))
	{
		m_strDocumentStatus = "Generic Authored starting copy refuses to overwrite an existing Effect ID.";
		return false;
	}

	CEffectDocumentRenderer StagingRenderer(m_pDevice, m_pContext);

	if (FAILED(StagingRenderer.Initialize()) || !StagingRenderer.Stage_Document(Staged, Error))
	{
		m_strDocumentStatus =
			"Generic Authored starting copy preview preflight failed; the active Effect and Data File were preserved: " +
			Error;
		return false;
	}

	if (!CEffectDocumentCodec::Save_AtomicIfUnchanged(Path, Staged, string_view{}, Error))
	{
		m_strDocumentStatus = Error;
		return false;
	}

	Clear_ProductCuePreview();
	Clear_DocumentHistory();
	m_ActiveDocument = std::move(Staged);
	m_bMarkedElementIdsNeedPrune = true;
	Set_ActiveDocumentDrawableStatus(true, {});
	m_ActiveDocumentPath = Path;
	m_eActiveDocumentSource = EFFECT_DOCUMENT_SOURCE::AUTHORED;
	m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT;
	m_pSelectedVisualSourceProjection.reset();
	m_strActiveDocumentBaselineCanonical = CEffectDocumentCodec::Serialize(*m_ActiveDocument);
	m_bDocumentDirty = false;
	m_bActiveDocumentMatchesRuntime = false;
	m_DataFilesWindow.strSelectedAssetId = strAssetId;
	m_DataFilesWindow.strSelectedElementId.clear();
	Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), strAssetId);
	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	Recalculate_PreviewDuration();
	Refresh_RuntimeEquivalence();
	Refresh_DataFiles();
	Refresh_AllEffects();
	m_strDocumentStatus = "Saved.";

	return true;
}

// m_ActiveDocument가 설정되지 않은 경우 또는 EFFECT_DOCUMENT_SOURCE::IMPORTED 값이 m_eActiveDocumentSource와 다른 경우 false를 반환한다. Staged의 내용을 m_ActiveDocument로 이동해 보관한다. CProjectDataRoot가 관리하는 상태의 조회를 Resolve에 맡긴다.
bool_t CEffect_Tool::Try_PromoteImportedDocument()
{
	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value() || EFFECT_DOCUMENT_SOURCE::IMPORTED != m_eActiveDocumentSource)
	{
		m_strDocumentStatus = "Load an executable Imported Effect before promotion.";
		return false;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_strDocumentStatus = "Apply or Revert the open Detail draft before promotion.";
		return false;
	}

	constexpr string_view Suffix = ".imported";
	const string& ImportedId = m_ActiveDocument->strEffectAssetId;

	if (ImportedId.size() <= Suffix.size() ||
		0 != ImportedId.compare(ImportedId.size() - Suffix.size(), Suffix.size(), Suffix))
	{
		m_strDocumentStatus = "Imported Effect ID does not have the canonical .imported suffix.";
		return false;
	}

	const string TargetId = ImportedId.substr(0u, ImportedId.size() - Suffix.size());
	string CatalogStatus;

	if (!Ensure_PlayerSkillCatalog(CatalogStatus))
	{
		m_strDocumentStatus = "PlayerSkills load failed: " + CatalogStatus;
		return false;
	}

	const vector<PLAYER_SKILL_DEFINITION>& Skills = CPlayerSkillCatalog::Get_Skills();
	const auto Skill = ranges::find(Skills, TargetId, &PLAYER_SKILL_DEFINITION::strEffectId);

	// 판단 2. Skills의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Skill == Skills.end())
	{
		m_strDocumentStatus = "Promotion target is not owned by PlayerSkills: " + TargetId;
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;
	Staged.strEffectAssetId = TargetId;
	Staged.strDisplayName = Skill->strDisplayName;

	const std::filesystem::path Path = CEffectCatalog::Get_DirectAuthoredPath(TargetId);
	string Error;
	string ExpectedCanonicalDocument;

	if (!Path.empty() && std::filesystem::is_regular_file(Path))
	{
		EFFECT_DOCUMENT_DESC Existing;

		// 판단 3. CEffectDocumentCodec::Serialize도 Existing를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CEffectDocumentCodec::Load(Path, Existing, Error) || Existing.strEffectAssetId != TargetId)
		{
			m_strDocumentStatus = "Existing Authored Effect could not preserve its Model Cues: " + Error;
			return false;
		}

		ExpectedCanonicalDocument = CEffectDocumentCodec::Serialize(Existing);

		if (Staged.ModelCues.empty())
		{
			Staged.ModelCues = std::move(Existing.ModelCues);
		}

		if (Staged.OwnerControls.empty())
		{
			Staged.OwnerControls = std::move(Existing.OwnerControls);
		}
	}

	if (!CEffectDocumentCodec::Validate_Drawable(Staged, Error))
	{
		m_strDocumentStatus = "Promotion validation failed: " + Error;
		return false;
	}

	if (!Stage_WorldPreview(Staged))
	{
		m_strDocumentStatus =
			"Promotion preview stage failed; existing Authored file preserved: " + m_Preview.strStatus;
		return false;
	}

	if (Path.empty() || !CEffectDocumentCodec::Save_AtomicIfUnchanged(Path, Staged, ExpectedCanonicalDocument, Error))
	{
		Stage_WorldPreview(*m_ActiveDocument);
		m_strDocumentStatus = Path.empty() ? "Promotion path escaped Data/Effects/Authored."
										   : "Promotion failed; existing Authored file restored: " + Error;
		return false;
	}

	Clear_ProductCuePreview();
	Clear_DocumentHistory();
	m_ActiveDocument = std::move(Staged);
	m_bMarkedElementIdsNeedPrune = true;
	Set_ActiveDocumentDrawableStatus(true, {});
	m_ActiveDocumentPath = Path;
	m_eActiveDocumentSource = EFFECT_DOCUMENT_SOURCE::AUTHORED;
	m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT;
	m_strActiveDocumentBaselineCanonical = CEffectDocumentCodec::Serialize(*m_ActiveDocument);
	m_bDocumentDirty = false;
	Refresh_RuntimeEquivalence();
	m_DataFilesWindow.strSelectedAssetId = TargetId;
	m_DataFilesWindow.strSelectedElementId.clear();
	Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), TargetId);
	Copy_Buffer(m_NewDisplayName.data(), m_NewDisplayName.size(), m_ActiveDocument->strDisplayName);
	Refresh_DataFiles();
	Refresh_AllEffects();
	Start_WorldPreviewFromBeginning();
	m_strDocumentStatus = "Promoted Imported Effect to Authored skill atomically: " + Path.string();

	return true;
}

// 직접 호출 · CEffect_Tool::Render_DataFiles_DocumentCommands(Effect_Tool_DataFiles.cpp)
// Has_UnsavedWork 검사를 통과한 경우 그리고 bDiscardActiveDocumentDraft 조건이 꺼진 경우 false를 반환한다. m_ValtanProductPreview에 보관한 참조를 해제한다.
bool_t CEffect_Tool::Try_ReloadActiveDocument(const bool_t bDiscardActiveDocumentDraft)
{
	const bool_t bRuntimeView = EFFECT_DOCUMENT_SOURCE::RUNTIME_ASSEMBLY == m_eActiveDocumentSource ||
								EFFECT_DOCUMENT_SOURCE::RUNTIME_COMPONENT == m_eActiveDocumentSource ||
								EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource;

	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value() || (m_ActiveDocumentPath.empty() && !bRuntimeView))
	{
		m_strDocumentStatus = "The active Effect has no saved source to reload.";
		return false;
	}

	if (Has_UnsavedWork() && !bDiscardActiveDocumentDraft)
	{
		m_strDocumentStatus = "Save or Discard changes before Reload.";
		return false;
	}

	if (bDiscardActiveDocumentDraft && (m_bOccurrenceTuningDirty || m_bOccurrenceTransformDraftDirty ||
										m_bValtanAreaMapEffectDirty || m_UnpublishedStaticAreaWorldDraft.has_value()))
	{
		m_strDocumentStatus =
			"Discard Current Effect refused to discard occurrence or Area work; use that typed owner first.";
		return false;
	}

	const optional<VALTAN_PRODUCT_PREVIEW> PreviousValtanPreview = m_ValtanProductPreview;
	const bool_t bPreviousValtanPatternDraft =
		EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT == m_eActiveDocumentPreviewIntent;
	const string strPreviousValtanPatternDraftId = m_strActiveValtanPatternDraftId;
	const VALTAN_PATTERN_PREVIEW_PATH ePreviousValtanPatternDraftPath = m_eActiveValtanPatternDraftPreviewPath;
	const bool_t bPreviousStaticAreaPreview =
		EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT == m_eActiveDocumentPreviewIntent;
	const optional<MAP_EFFECT_WORLD_PRESENTATION> PreviousStaticAreaPresentation = m_StaticAreaPreviewPresentation;
	const f32_t fPreviousPreviewTimeSeconds = m_Preview.fTimeSeconds;
	const f32_t fPreviousPreviewDurationSeconds = m_Preview.fDurationSeconds;
	const bool_t bPreviousPreviewPlaying = m_Preview.bPlaying;
	const bool_t bPreviousPreviewVisibleRequested = m_Preview.bPreviewVisibleRequested;
	const float4x4_t PreviousProductCueSnapshotRoot = m_ProductCueSnapshotRoot;
	const bool_t bPreviousProductCueSnapshotCaptured = m_bProductCueSnapshotCaptured;
	string ValtanRestoreError;

	/* Parse/identity/drawability checks in Try_LoadDocumentPath all precede its
	   Release_WorldPreview commit boundary. A failed load therefore leaves the
	   current exact Valtan object and pose untouched; only a successful document
	   commit needs the full restore transaction below. */
	if (!Try_LoadDocumentPathStaged(
			m_ActiveDocumentPath,
			m_eActiveDocumentSource,
			bRuntimeView ? m_DataFilesWindow.strSelectedAssetId : m_ActiveDocument->strEffectAssetId,
			bDiscardActiveDocumentDraft,
			m_eActiveDocumentPreviewIntent))
	{
		return false;
	}

	if (bDiscardActiveDocumentDraft)
	{
		m_strDocumentStatus +=
			" Discarded only the previous in-memory Current Effect/Detail draft; saved bytes were reloaded.";
	}

	if (bPreviousValtanPatternDraft)
	{
		m_strActiveValtanPatternDraftId = strPreviousValtanPatternDraftId;
		m_eActiveValtanPatternDraftPreviewPath = ePreviousValtanPatternDraftPath;

		if (!Prepare_ActiveValtanPatternDraftTimeline(!bPreviousPreviewPlaying))
		{
			m_strDocumentStatus +=
				" The Pattern Draft document reloaded, but its selected Pattern timeline could not be restored: " +
				m_Preview.strPreviewAnimationStatus;
			return true;
		}

		if (bPreviousPreviewPlaying && !Try_PlayActiveUnifiedEffect())
		{
			Set_SynchronizedAnimationPaused(true);
			m_strDocumentStatus +=
				" The Pattern Draft timeline was restored at t=0, but its Effect preview could not restart: " +
				m_Preview.strStatus;
		}

		return true;
	}

	if (bPreviousStaticAreaPreview)
	{
		m_StaticAreaPreviewPresentation = PreviousStaticAreaPresentation;
		m_Preview.fTimeSeconds = fPreviousPreviewTimeSeconds;
		m_Preview.bPreviewVisibleRequested = bPreviousPreviewVisibleRequested;
		m_Preview.bPlaying = false;

		if (!Update_StaticAreaPreviewRoot())
		{
			m_strDocumentStatus += " The static placement transform could not be restored; no actor fallback was used.";
			return true;
		}

		if (!bPreviousPreviewVisibleRequested)
		{
			return true;
		}

		if (!Stage_WorldPreview())
		{
			m_strDocumentStatus += " The static placement preview could not be restaged: " + m_Preview.strStatus;
			return true;
		}

		const shared_ptr<CEffectObject> pPreview = m_pWorldPreviewObject.lock();

		// 판단 2. pPreview의 멤버 Set_RootWorld에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pPreview)
		{
			m_strDocumentStatus += " The static placement preview object was not committed.";
			return true;
		}

		pPreview->Set_RootWorld(m_PreviewWorldRoot);

		if (bPreviousPreviewPlaying)
		{
			Start_WorldPreviewFromBeginning();
		}
		else
		{
			pPreview->Set_SampleTime(Resolve_EffectSampleTime(fPreviousPreviewTimeSeconds));
			pPreview->Set_Playing(false);
			pPreview->Set_Visible(true);
			m_Preview.bPlaying = false;
		}

		return true;
	}

	if (!PreviousValtanPreview.has_value())
	{
		return true;
	}

	/* The saved document commit succeeded.  Rebuild its exact Valtan cue
	   duration, then restore the previous wall clock and held pose. */
	m_ValtanProductPreview = PreviousValtanPreview;
	Recalculate_PreviewDuration();

	const f32_t fReloadedPreviewDurationSeconds = m_Preview.fDurationSeconds;

	if (Restore_ValtanProductPreviewPlayback(
			PreviousValtanPreview,
			fPreviousPreviewTimeSeconds,
			fReloadedPreviewDurationSeconds,
			bPreviousPreviewPlaying,
			bPreviousPreviewVisibleRequested,
			PreviousProductCueSnapshotRoot,
			bPreviousProductCueSnapshotCaptured,
			ValtanRestoreError))
	{
		return true;
	}

	m_ValtanProductPreview.reset();
	m_strDocumentStatus += " The document reload committed, but its Valtan cue preview could "
						   "not be replayed; the saved document remains loaded. Preview restore "
						   "failed: " +
						   ValtanRestoreError;

	return true;
}

// Path, EFFECT_DOCUMENT_SOURCE::AUTHORED, strAssetId를 Try_LoadDocumentPath에 넘긴다.
bool_t CEffect_Tool::Try_LoadDocument(const string& strAssetId)
{
	const std::filesystem::path Path = CEffectCatalog::Get_DirectAuthoredPath(strAssetId);

	return Try_LoadDocumentPath(Path, EFFECT_DOCUMENT_SOURCE::AUTHORED, strAssetId);
}

// 호출 위치 · CEffect_Tool::Try_LoadDocument
// Path, eSource, strSelectionId, false, ePreviewIntent를 Try_LoadDocumentPathStaged에 넘겨 그 결과를 반환한다.
bool_t CEffect_Tool::Try_LoadDocumentPath(
	const std::filesystem::path& Path,
	const EFFECT_DOCUMENT_SOURCE eSource,
	const string& strSelectionId,
	const EFFECT_DOCUMENT_PREVIEW_INTENT ePreviewIntent)
{
	return Try_LoadDocumentPathStaged(Path, eSource, strSelectionId, false, ePreviewIntent);
}

// 호출 위치 · CEffect_Tool::Try_ReloadActiveDocument
bool_t CEffect_Tool::Try_LoadDocumentPathStaged(
	const std::filesystem::path& Path,
	const EFFECT_DOCUMENT_SOURCE eSource,
	const string& strSelectionId,
	const bool_t bBypassUnsavedGuard,
	EFFECT_DOCUMENT_PREVIEW_INTENT ePreviewIntent)
{
	// Scene-anchored documents use the existing sequencer only on Play/Solo.
	// STANDALONE_EFFECT is the legacy static Valtan target contract.
	if (Is_SceneAnchoredEffectAssetId(strSelectionId) &&
		ePreviewIntent == EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT)
	{
		ePreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT;
	}

	// Engine::CProfilerScope LoadProfile(
	// CGameInstance::Get().Get_Profiler(), "EffectTool.DocumentLoad");
	if (EFFECT_DOCUMENT_SOURCE::IMPORTED_REFERENCE == eSource)
	{
		m_strDocumentStatus = "Extraction drafts are reference-only and cannot be played until "
							  "they are converted to a validated Effect Document.";
		return false;
	}

	// 다른 Effect의 sequence 편집은 문서와 target을 바꾸기 전에 보호한다.
	if (m_Sequencer.pSequencer && eSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
		!m_Sequencer.pSequencer->Can_OpenEffectTimeline({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strSelectionId}))
	{
		m_strDocumentStatus = m_Sequencer.pSequencer->Status();
		return false;
	}

	if (!bBypassUnsavedGuard && Has_UnsavedWork())
	{
		m_PendingDocumentLoad = PENDING_DOCUMENT_LOAD{Path, strSelectionId, eSource, ePreviewIntent};
		m_bPendingDocumentLoadModalRequested = true;
		m_strDocumentStatus = "Pending Effect load requires Save, Discard, or Cancel.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pStagedVisualProjection;
	string Error;

	if (EFFECT_DOCUMENT_SOURCE::RUNTIME_ASSEMBLY == eSource)
	{
		constexpr string_view Suffix = "::assembly";

		if (!strSelectionId.ends_with(Suffix))
		{
			m_strDocumentStatus = "Runtime Assembly selection ID is invalid.";
			return false;
		}

		const string EffectId = strSelectionId.substr(0u, strSelectionId.size() - Suffix.size());
		const shared_ptr<const EFFECT_DOCUMENT_DESC> Runtime = CEffectCatalog::Find(EffectId);

		if (nullptr == Runtime)
		{
			m_strDocumentStatus = "Runtime Assembly is no longer admitted by EffectCatalog: " + EffectId;
			return false;
		}

		Staged = *Runtime;
	}
	else if (EFFECT_DOCUMENT_SOURCE::RUNTIME_COMPONENT == eSource)
	{
		const shared_ptr<const EFFECT_COMPONENT_DESC> Component = CEffectCatalog::Find_Component(strSelectionId);

		// 판단 1. Component의 멤버 Document에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == Component)
		{
			m_strDocumentStatus = "WFX Component is no longer admitted by EffectCatalog: " + strSelectionId;
			return false;
		}

		Staged = Component->Document;
	}
	else if (EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == eSource)
	{
		pStagedVisualProjection = CEffectCatalog::Find_VisualProjection(strSelectionId);

		if (nullptr == pStagedVisualProjection)
		{
			m_strDocumentStatus = "Visual Program is no longer admitted by EffectCatalog: " + strSelectionId;
			return false;
		}

		Staged = pStagedVisualProjection->Get_Document();
	}
	else
	{
		// 판단 2. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (Path.empty())
		{
			m_strDocumentStatus = "Effect load path escaped Data/Effects/Authored.";
			return false;
		}

		// Engine::CProfilerScope ParseProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "EffectTool.DocumentLoad.Parse");
		if (!CEffectDocumentCodec::Load(Path, Staged, Error))
		{
			m_strDocumentStatus = Error;
			return false;
		}

		if (EFFECT_DOCUMENT_SOURCE::AUTHORED == eSource && Staged.strEffectAssetId != strSelectionId)
		{
			m_strDocumentStatus = "Authored Effect identity mismatch; selected '" + strSelectionId +
								  "', file contains '" + Staged.strEffectAssetId +
								  "'. The previous Current Effect was preserved.";
			return false;
		}
	}

	string PreviewStatus;
	bool_t bDrawable = false;
	{
		// Engine::CProfilerScope ValidationProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "EffectTool.DocumentLoad.ValidateDrawable");
		bDrawable = CEffectDocumentCodec::Validate_Drawable(Staged, PreviewStatus);
	}
	// 독립 문서 열기는 모델 준비와 분리한다. 저장본을 편집할 수 있게 먼저 commit하고,
	// 모델이 없으면 그 원인을 timeline에 유지해 Play가 이전 모델을 사용하지 못하게 한다.
	string StandaloneTargetError;

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT == ePreviewIntent && !Prepare_ValtanStandaloneEffectTarget())
	{
		StandaloneTargetError = m_Preview.strPreviewAnimationStatus;
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT == ePreviewIntent &&
		(!m_StaticAreaPreviewPresentation.has_value() ||
		 m_StaticAreaPreviewPresentation->effectAssetId != Staged.strEffectAssetId))
	{
		m_strDocumentStatus = "Static Area Effect load requires one exact typed placement transform.";
		return false;
	}

	optional<REGISTRY_BOUND_TEST_PROVENANCE> StagedTestProvenance;

	if (EFFECT_DOCUMENT_SOURCE::AUTHORED == eSource)
	{
		const auto Current = m_DirectAuthoredEditableEntries.find(Staged.strEffectAssetId);
		const bool_t bReloadingKnownTest =
			m_ActiveRegistryBoundTestProvenance.has_value() &&
			m_ActiveRegistryBoundTestProvenance->strEffectAssetId == Staged.strEffectAssetId;

		if (Current != m_DirectAuthoredEditableEntries.end() && Current->second.bRegistryBoundTestOnly)
		{
			const DIRECT_AUTHORED_EDITABLE_ENTRY& Entry = Current->second;
			string FreshnessStatus;
			EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY Expected;
			Expected.strEffectAssetId = Staged.strEffectAssetId;
			Expected.Path = Entry.Path;
			Expected.bRegistryBoundTestOnly = true;
			Expected.strSourceEffectAssetId = Entry.strSourceEffectAssetId;
			Expected.SourceDocumentPath = Entry.SourceDocumentPath;
			Expected.strSourceDocumentRawSha256 = Entry.strSourceDocumentRawSha256;

			if (!CEffectDirectAuthoredSourceIndex::Validate_RegistryBoundTestCatalogProvenanceFresh(
					CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"EffectCatalog.json"),
					CEffectDirectAuthoredSourceIndex::Resolve_TestCatalogPath(),
					CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"Authored"),
					Expected,
					FreshnessStatus) ||
				!Entry.bTestSourceFreshnessValid ||
				!Validate_RegistryBoundTestSourceFreshness(
					Entry.SourceDocumentPath,
					Entry.strSourceDocumentRawSha256,
					FreshnessStatus))
			{
				m_strDocumentStatus =
					"Open rejected: registry-bound test source freshness failed. " +
					(!FreshnessStatus.empty()
						 ? FreshnessStatus
						 : (Entry.bTestSourceFreshnessValid ? "Live test provenance validation failed."
															: "Correct the source/hash pair and Refresh Index first."));
				return false;
			}

			StagedTestProvenance = REGISTRY_BOUND_TEST_PROVENANCE{
				Staged.strEffectAssetId,
				Entry.Path,
				Entry.strSourceEffectAssetId,
				Entry.SourceDocumentPath,
				Entry.strSourceDocumentRawSha256};
		}
		else if (bReloadingKnownTest)
		{
			m_strDocumentStatus =
				"Open rejected: the active registry-bound test row disappeared or was reclassified. Refresh Index and reopen only after restoring its test metadata.";
			return false;
		}
	}

	if (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_ElementPreview())
	{
		m_Sequencer.pSequencer->Stop();
	}

	if (!m_ActiveDocument || m_ActiveDocument->strEffectAssetId != Staged.strEffectAssetId)
	{
		m_MarkedElementIds.clear();
	}

	Reset_RuntimeOccurrenceTuningSession();

	if (Has_ClassMovieContext() && !Is_ClassMovieEffect(Staged.strEffectAssetId) && !End_ClassMovieEditing())
	{
		m_strDocumentStatus = m_strClassMovieStatus;
		return false;
	}

	if (Has_ClassMovieContext() && m_ActiveDocument && m_ActiveDocument->strEffectAssetId != Staged.strEffectAssetId &&
		!m_Preview.PreviewIsolationElementIds.empty())
	{
		EFFECT_DOCUMENT_DESC complete;

		// 판단 3. Stage_ClassMovieEffect도 complete를 사용하므로 먼저 Resolve_AuthoringOccurrenceDocument의 결과를 확인한다. 이
		// 경우에는 false를 반환한다.
		if (!Resolve_AuthoringOccurrenceDocument(
				{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId},
				complete,
				m_strDocumentStatus))
		{
			return false;
		}

		const auto previousIsolation = std::exchange(m_Preview.PreviewIsolationElementIds, {});

		if (!Stage_ClassMovieEffect(complete))
		{
			m_Preview.PreviewIsolationElementIds = previousIsolation;
			m_strDocumentStatus = m_Preview.strStatus;
			return false;
		}
	}

	if (Has_ClassMovieContext() && m_ActiveDocument && m_ActiveDocument->strEffectAssetId == Staged.strEffectAssetId)
	{
		const auto previousIsolation = std::exchange(m_Preview.PreviewIsolationElementIds, {});

		if (!Stage_ClassMovieEffect(Staged))
		{
			m_Preview.PreviewIsolationElementIds = previousIsolation;
			m_strDocumentStatus = m_Preview.strStatus;
			return false;
		}
	}

	m_pSelectedVisualSourceProjection = std::move(pStagedVisualProjection);
	Release_WorldPreview(true);
	string CanonicalBaseline;

	if (EFFECT_DOCUMENT_SOURCE::AUTHORED == eSource)
	{
		// Engine::CProfilerScope CanonicalProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "EffectTool.DocumentLoad.CanonicalBaseline");
		CanonicalBaseline = CEffectDocumentCodec::Serialize(Staged);
	}

	// 판단 4. 같은 문서 Reload로 내용이 바뀌면 이전 GPU instance만 해제한다. 행/시각은 보존하며 재생은 명시 Play가 준비한다.
	if (m_Sequencer.pSequencer && m_ActiveDocument && m_ActiveDocument->strEffectAssetId == Staged.strEffectAssetId &&
		m_Sequencer.pSequencer->Has_RecoveryTimeline(
			{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Staged.strEffectAssetId}) &&
		!m_Sequencer.pSequencer->Has_EffectTimelineEdits() &&
		(CanonicalBaseline != m_strActiveDocumentBaselineCanonical || bBypassUnsavedGuard))
	{
		m_Sequencer.pSequencer->Stop();
	}

	optional<EFFECT_PRODUCT_PREVIEW> RetainedProductPreview;

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT == ePreviewIntent && m_ProductPreview.has_value() &&
		m_ProductPreview->ProductCue.Cue.strEffectAssetId == Staged.strEffectAssetId)
	{
		RetainedProductPreview = m_ProductPreview;
	}

	Clear_ProductCuePreview();

	if (RetainedProductPreview.has_value())
	{
		m_ProductPreview = std::move(RetainedProductPreview);
	}

	Clear_DocumentHistory();
	m_ActiveDocument = std::move(Staged);
	m_Sequencer.KoukuPatternPreviewContext.reset();
	m_Sequencer.strKoukuPatternPreviewStatus.clear();
	m_bMarkedElementIdsNeedPrune = true;
	m_ActiveRegistryBoundTestProvenance = std::move(StagedTestProvenance);
	Set_ActiveDocumentDrawableStatus(bDrawable, PreviewStatus);
	m_ActiveDocumentPath = Path;
	m_strActiveDocumentBaselineCanonical = CanonicalBaseline;
	m_eActiveDocumentSource = eSource;
	m_eActiveDocumentPreviewIntent = ePreviewIntent;

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT != ePreviewIntent)
	{
		m_strActiveValtanPatternDraftId.clear();
		m_eActiveValtanPatternDraftPreviewPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT != ePreviewIntent)
	{
		m_StaticAreaPreviewPresentation.reset();
		m_UnpublishedStaticAreaWorldDraft.reset();
	}

	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	Reset_ModelCueDraft();

	if (EFFECT_DOCUMENT_SOURCE::RUNTIME_ASSEMBLY == eSource)
	{
		m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::SKILL;
	}
	else if (EFFECT_DOCUMENT_SOURCE::RUNTIME_COMPONENT == eSource)
	{
		m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::COMPONENT;
	}
	else if (EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == eSource)
	{
		m_EffectDetail.eSelection =
			m_ActiveDocument->Elements.empty() ? EFFECT_DETAIL_SELECTION::NONE : EFFECT_DETAIL_SELECTION::ELEMENT;
	}
	else
	{
		m_EffectDetail.eSelection = !m_ActiveDocument->Elements.empty()
										? EFFECT_DETAIL_SELECTION::ELEMENT
										: (!m_ActiveDocument->ModelCues.empty() ? EFFECT_DETAIL_SELECTION::MODEL_CUE
																				: EFFECT_DETAIL_SELECTION::NONE);
	}

	m_EffectDetail.strSelectedElementId = EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection
											  ? m_ActiveDocument->Elements.front().strElementId
											  : string{};
	m_EffectDetail.strSelectedElementGroupId = EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection
												   ? m_ActiveDocument->Elements.front().strGroupId
												   : string{};
	m_EffectDetail.strSelectedModelCueId = EFFECT_DETAIL_SELECTION::MODEL_CUE == m_EffectDetail.eSelection
											   ? m_ActiveDocument->ModelCues.front().strCueId
											   : string{};
	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();
	m_Preview.strPreviewIsolationModelCueId.clear();
	m_Preview.ePreviewIsolationAuthoringFamily = EFFECT_AUTHORING_FAMILY::END;
	m_EffectDetail.strSelectedComponentId =
		EFFECT_DOCUMENT_SOURCE::RUNTIME_COMPONENT == eSource ? strSelectionId : string{};
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();

	if (const EFFECT_ELEMENT_DESC* pSelected = Find_SelectedElement())
	{
		m_eSelectedEffectType = pSelected->eKind;
		m_ResourceBrowser.strSelectedResourceSlotId = Default_SlotId(pSelected->eKind);
		m_ResourceBrowser.eResourceLibraryFileKind =
			Slot_FileKind(*pSelected, m_ResourceBrowser.strSelectedResourceSlotId);
	}

	m_DataFilesWindow.strSelectedAssetId = strSelectionId;
	m_DataFilesWindow.strSelectedElementId.clear();
	string SuggestedAssetId = m_ActiveDocument->strEffectAssetId;

	if (EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == eSource &&
		SuggestedAssetId.size() + string_view(".authored-copy").size() < m_NewAssetId.size())
	{
		SuggestedAssetId += ".authored-copy";
	}

	Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), SuggestedAssetId);
	Copy_Buffer(m_NewDisplayName.data(), m_NewDisplayName.size(), m_ActiveDocument->strDisplayName);
	m_bDocumentDirty = false;
	Refresh_RuntimeEquivalence();
	m_PendingDocumentLoad.reset();
	m_Preview.fTimeSeconds = 0.f;
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	Recalculate_PreviewDuration();

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT == ePreviewIntent)
	{
		/* The caller owns the exact Pattern identity. It is committed only after
		   the unsaved-load guard succeeds, then stages the ordered timeline. */
		Reset_SynchronizedAnimationSequence();
		Reset_ValtanBossPatternTransformHistory();
	}
	else if (EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT == ePreviewIntent)
	{
		/* Prepare_ValtanStandaloneEffectTarget already staged and paused the
		   dedicated boss target before this document commit. */
	}
	else if (EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT == ePreviewIntent)
	{
		if (!Update_StaticAreaPreviewRoot())
		{
			m_Preview.strStatus = "Static Area placement transform was invalid after document commit.";
		}
	}
	else if (!m_Sequencer.pSequencer)
	{
		Synchronize_LoadedSkillPreview();
	}

	m_Preview.bPreviewVisibleRequested = false;
	m_Preview.bPlaying = false;

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT != ePreviewIntent &&
		(bDrawable || EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT == ePreviewIntent ||
		 EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT == ePreviewIntent))
	{
		Set_SynchronizedAnimationPaused(true);
	}

	m_Preview.strStatus = bDrawable
							  ? "Document loaded; GPU resources are deferred until an explicit preview scope is played."
							  : "Preview is unavailable until required resources bind: " + PreviewStatus;

	if (EFFECT_DOCUMENT_SOURCE::AUTHORED == eSource)
	{
		m_strDocumentStatus = "Loaded saved Effect '" + m_ActiveDocument->strEffectAssetId +
							  "' with its existing name; " +
							  (EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection
								   ? string("selected its first Element for Effect Details.")
								   : (EFFECT_DETAIL_SELECTION::MODEL_CUE == m_EffectDetail.eSelection
										  ? string("selected its first Model / Summon cue for Effect Details.")
										  : string("it has no Element or Model Cue to select.")));
	}
	else
	{
		m_strDocumentStatus =
			bDrawable
				? "Loaded advanced document for inspection without GPU staging; choose Complete, Group, or Solo Play: " +
					  (Path.empty() ? strSelectionId : Path.string())
				: "Loaded advanced draft; preview is hidden until required resources bind: " + PreviewStatus;
	}

	if (m_Sequencer.pSequencer && EFFECT_DOCUMENT_SOURCE::AUTHORED == eSource && !Has_ClassMovieContext())
	{
		(void)Refresh_OpenEffectTimeline();
	}

	if (!StandaloneTargetError.empty())
	{
		if (m_Sequencer.pSequencer)
		{
			m_Sequencer.pSequencer->Set_EffectTimelineSourceError(
				{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId},
				StandaloneTargetError);
		}

		m_Preview.strStatus = StandaloneTargetError;
		m_strDocumentStatus += " Preview target unavailable: " + StandaloneTargetError;
	}

	return true;
}

bool CEffect_Tool::Complete_PartialValtanPreview(const PENDING_DOCUMENT_LOAD& Pending, string Reason)
{
	// 판단 1. 문서 교체는 성공했다. nonpending Open과 같은 preview 정리/일시정지 경계를
	// 적용하고 실패 원인을 timeline에 남겨 이전 actor나 일반 Root로 재생하지 않는다.
	if (Reason.empty())
	{
		Reason = "The exact preview source is unavailable.";
	}

	Release_WorldPreview(true);
	Set_SynchronizedAnimationPaused(true);
	m_Preview.bPlaying = false;
	m_Preview.bPreviewVisibleRequested = false;

	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Set_EffectTimelineSourceError(
			{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Pending.strSelectionId},
			Reason);
	}

	m_Preview.strStatus = Reason;
	m_PendingDocumentLoad.reset();
	m_bPendingDocumentLoadModalRequested = false;
	m_strDocumentStatus = "Loaded saved Effect '" + Pending.strSelectionId +
						  "', but its Valtan animation/effect preview could not be staged. "
						  "The document remains loaded: " +
						  std::move(Reason);

	return true;
}

// 직접 호출 · CEffect_Tool::Render_PendingDocumentLoadModal(Effect_Tool.cpp)
bool_t CEffect_Tool::Execute_PendingDocumentLoad(const bool_t bSaveFirst)
{
	if (!m_PendingDocumentLoad.has_value())
	{
		m_strDocumentStatus = "No pending Effect document load exists.";
		return false;
	}

	if (bSaveFirst)
	{
		if (m_UnpublishedStaticAreaWorldDraft.has_value())
		{
			m_strDocumentStatus =
				"Register the unsaved static world Effect in Area or discard it before loading another document.";
			return false;
		}

		if (Has_UnappliedDetailDraft())
		{
			m_strDocumentStatus = "Apply or Revert the open Detail draft before Save & Load.";
			return false;
		}

		if ((m_bDocumentDirty || m_bOccurrenceTuningDirty) && !Try_SaveDocument())
		{
			return false;
		}

		if (m_bValtanAreaMapEffectDirty && !Try_SavePublishValtanAreaStaticEffects())
		{
			m_strDocumentStatus = m_strValtanAreaMapEffectStatus;
			return false;
		}
	}

	const PENDING_DOCUMENT_LOAD Pending = *m_PendingDocumentLoad;
	optional<CMapEffectDocument> DiscardedAreaDraft;

	if (!bSaveFirst && m_bValtanAreaMapEffectDirty)
	{
		DiscardedAreaDraft = m_ValtanAreaMapEffectDocument;

		if (!Discard_ValtanAreaStaticEffectDraft())
		{
			m_strDocumentStatus = m_strValtanAreaMapEffectStatus;
			return false;
		}
	}

	if (!Try_LoadDocumentPathStaged(
			Pending.Path,
			Pending.eSource,
			Pending.strSelectionId,
			true,
			Pending.ePreviewIntent))
	{
		if (EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT == Pending.ePreviewIntent &&
			!Pending.strValtanPatternId.empty())
		{
			m_strValtanPatternEffectStatus =
				"Open Existing Effect failed; the current Effect is unchanged: " + m_strDocumentStatus;
		}

		if (DiscardedAreaDraft.has_value())
		{
			m_ValtanAreaMapEffectDocument = std::move(*DiscardedAreaDraft);
			m_bValtanAreaMapEffectDirty = true;
			m_strValtanAreaMapEffectStatus = "Pending load failed; the discarded Area draft was restored in memory.";
		}

		return false;
	}

	if (!Pending.strPreviewSourceError.empty())
	{
		if (!Pending.strValtanPatternId.empty())
		{
			m_strSelectedValtanPatternId = Pending.strValtanPatternId;
			Select_SharedCompletePlayPattern(m_strSelectedValtanPatternId);
		}

		return Complete_PartialValtanPreview(Pending, Pending.strPreviewSourceError);
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT == Pending.ePreviewIntent)
	{
		if (Pending.strValtanPatternId.empty())
		{
			return Complete_PartialValtanPreview(Pending, "pending Pattern Draft lost its exact Pattern identity");
		}

		m_strActiveValtanPatternDraftId = Pending.strValtanPatternId;
		m_eActiveValtanPatternDraftPreviewPath = Pending.eValtanPatternPreviewPath;
		m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT;
		m_Preview.strPreviewAnchorSlotId.clear();
		Copy_Buffer(
			m_Preview.PreviewAnchorBuffer.data(),
			m_Preview.PreviewAnchorBuffer.size(),
			m_Preview.strPreviewAnchorSlotId);

		if (!Prepare_ActiveValtanPatternDraftTimeline(true))
		{
			return Complete_PartialValtanPreview(
				Pending,
				m_Preview.strPreviewAnimationStatus.empty() ? string("Pattern Draft timeline unavailable")
															: m_Preview.strPreviewAnimationStatus);
		}

		if (Pending.bPlayCompleteAfterLoad && !Try_PlayActiveUnifiedEffect())
		{
			Set_SynchronizedAnimationPaused(true);
			return Complete_PartialValtanPreview(
				Pending,
				m_Preview.strStatus.empty() ? string("Pattern Draft Effect preview unavailable") : m_Preview.strStatus);
		}

		return true;
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT == Pending.ePreviewIntent)
	{
		if (!Pending.strValtanIndependentEffectId.empty())
		{
			const auto Independent = ranges::find(
				m_ValtanPatternTree.IndependentEffects,
				Pending.strValtanIndependentEffectId,
				&VALTAN_INDEPENDENT_EFFECT_VIEW::strIndependentEffectId);
			const VALTAN_PATTERN_VIEW* pOwnerPattern = Find_ValtanPattern(Pending.strValtanPatternId);

			if (Independent == m_ValtanPatternTree.IndependentEffects.end() || nullptr == pOwnerPattern ||
				!Pending.bPlayCompleteAfterLoad ||
				!Try_PlayValtanCombatObjectIndependentEffect(Pending.Path, *Independent, *pOwnerPattern))
			{
				return Complete_PartialValtanPreview(
					Pending,
					m_Preview.strStatus.empty() ? string("independent combat-object lifecycle unavailable")
												: m_Preview.strStatus);
			}

			return true;
		}

		if (!Pending.strValtanPatternId.empty())
		{
			m_strSelectedValtanPatternId = Pending.strValtanPatternId;
			Select_SharedCompletePlayPattern(m_strSelectedValtanPatternId);
			m_SelectedValtanPatternEffect.reset();
			m_strValtanPatternEffectStatus =
				"Opened the existing aggregate Effect for authoring only: " + Pending.strSelectionId +
				". Product connections were not changed.";
		}

		if (Pending.bPlayCompleteAfterLoad && !Try_PlayActiveUnifiedEffect())
		{
			return Complete_PartialValtanPreview(
				Pending,
				m_Preview.strStatus.empty() ? string("standalone Effect preview unavailable") : m_Preview.strStatus);
		}

		return true;
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT == Pending.ePreviewIntent)
	{
		if (!Update_StaticAreaPreviewRoot())
		{
			return Complete_PartialValtanPreview(Pending, "static Area placement transform is unavailable");
		}

		if (!Pending.bPreviewAtPlacementAfterLoad)
		{
			return true;
		}

		if (!Stage_WorldPreview())
		{
			return Complete_PartialValtanPreview(
				Pending,
				m_Preview.strStatus.empty() ? string("static Area Effect preview unavailable") : m_Preview.strStatus);
		}

		const shared_ptr<CEffectObject> pPreview = m_pWorldPreviewObject.lock();

		// 판단 1. pPreview의 멤버 Set_RootWorld에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pPreview)
		{
			return Complete_PartialValtanPreview(Pending, "static Area Effect preview object was not committed");
		}

		pPreview->Set_RootWorld(m_PreviewWorldRoot);
		pPreview->Set_SampleTime(0.f);
		pPreview->Set_Playing(false);
		pPreview->Set_Visible(true);
		m_Preview.bPreviewVisibleRequested = true;
		m_Preview.bPlaying = false;

		if (Pending.bPlayCompleteAfterLoad)
		{
			Start_WorldPreviewFromBeginning();
		}

		return true;
	}

	if (Pending.ValtanProductPreview.has_value() || (Pending.ValtanClip.has_value() && Pending.ValtanCue.has_value()))
	{
		const bool_t bPreviewReady = Pending.ValtanProductPreview.has_value()
										 ? Play_ValtanProductCue(*Pending.ValtanProductPreview)
										 : Play_ValtanProductCue(*Pending.ValtanClip, *Pending.ValtanCue);

		if (!bPreviewReady)
		{
			return Complete_PartialValtanPreview(
				Pending,
				m_Preview.strPreviewAnimationStatus.empty() ? string("animation target unavailable")
															: m_Preview.strPreviewAnimationStatus);
		}

		// 판단 2. Play_ValtanProductCue의 성공 결과가 가진 정확한 전체 clip/offset을 다시 연결한다.
		// 일반 문서 Load에서 만든 Root 행을 pending 경로에만 남겨두지 않는다.
		if (!m_ValtanProductPreview || !Refresh_OpenEffectTimeline(true, &m_ValtanProductPreview->TimelineClips))
		{
			return Complete_PartialValtanPreview(
				Pending,
				m_strDocumentStatus.empty() ? "Valtan Product timeline unavailable" : m_strDocumentStatus);
		}

		if (Pending.bPlayCompleteAfterLoad)
		{
			if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::COMPLETE))
			{
				return Complete_PartialValtanPreview(
					Pending,
					m_Preview.strStatus.empty() ? string("Effect world preview unavailable") : m_Preview.strStatus);
			}

			Start_WorldPreviewFromBeginning();
		}
		else
		{
			Set_SynchronizedAnimationPaused(true);
		}

		return true;
	}

	if (Pending.ValtanReferenceClips.has_value())
	{
		m_iValtanWorldOwnerStageDurationMs = Pending.iValtanWorldOwnerStageDurationMs;
		m_iValtanReferenceEffectStartMs = Pending.iValtanReferenceEffectStartMs;

		if (0u != Pending.iValtanWorldOwnerStageDurationMs)
		{
			m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::WORLD;
			m_Preview.strPreviewAnchorSlotId.clear();
			Copy_Buffer(
				m_Preview.PreviewAnchorBuffer.data(),
				m_Preview.PreviewAnchorBuffer.size(),
				m_Preview.strPreviewAnchorSlotId);
		}

		Recalculate_PreviewDuration();

		const vector<VALTAN_CLIP_OCCURRENCE_VIEW>& Clips = *Pending.ValtanReferenceClips;
		const bool_t bTargetReady =
			Clips.empty() ? (nullptr != m_pCharacterPreviewPanel &&
							 (CAnimationTargetService::Resolve_AssetName() == VALTAN_ANIMATION_ASSET_NAME ||
							  m_pCharacterPreviewPanel->Select_TargetAsset(VALTAN_ANIMATION_ASSET_NAME)))
						  : Play_ValtanStageSequence(Clips);

		if (!bTargetReady)
		{
			return Complete_PartialValtanPreview(
				Pending,
				m_Preview.strPreviewAnimationStatus.empty() ? string("Valtan model or ordered animation unavailable")
															: m_Preview.strPreviewAnimationStatus);
		}

		if (0u != Pending.iValtanWorldOwnerStageDurationMs && !Try_SnapshotValtanWorldPreviewRoot())
		{
			return Complete_PartialValtanPreview(
				Pending,
				m_Preview.strStatus.empty() ? string("Valtan world preview root unavailable") : m_Preview.strStatus);
		}

		if (!Refresh_OpenEffectTimeline(true, &Clips))
		{
			return Complete_PartialValtanPreview(
				Pending,
				m_strDocumentStatus.empty() ? "Valtan reference timeline unavailable" : m_strDocumentStatus);
		}

		if (Pending.bPlayCompleteAfterLoad)
		{
			if (!Try_PlayActiveUnifiedEffect())
			{
				return Complete_PartialValtanPreview(
					Pending,
					m_Preview.strStatus.empty() ? string("Effect world preview unavailable") : m_Preview.strStatus);
			}
		}
		else
		{
			Set_SynchronizedAnimationPaused(true);
		}

		return true;
	}

	if (Pending.bPlayCompleteAfterLoad)
	{
		if (Is_SceneAnchoredEffectAssetId(Pending.strSelectionId))
		{
			if (!Try_PlayActiveUnifiedEffect())
			{
				const string Reason =
					m_Preview.strStatus.empty() ? "Scene-anchored Effect preview is unavailable." : m_Preview.strStatus;

				m_strDocumentStatus =
					"Loaded saved Effect '" + Pending.strSelectionId +
					"', but its scene-anchored preview could not be started. The document remains loaded: " + Reason;
				m_strElementStatus = m_strDocumentStatus;
			}

			return true;
		}

		if (!Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::COMPLETE))
		{
			return false;
		}

		Start_WorldPreviewFromBeginning();
		return true;
	}

	if (!Pending.strElementSelectionId.empty())
	{
		return Try_SelectElement(Pending.strSelectionId, Pending.strElementSelectionId);
	}

	if (!Pending.strModelCueSelectionId.empty())
	{
		return Try_SelectModelCue(Pending.strSelectionId, Pending.strModelCueSelectionId);
	}

	return true;
}

bool CEffect_Tool::Compare_SkillOrder(const EFFECT_SKILL_TREE_ENTRY& Left, const EFFECT_SKILL_TREE_ENTRY& Right)
{
	if (Left.Skill.eCharacterClass != Right.Skill.eCharacterClass)
	{
		return Left.Skill.eCharacterClass < Right.Skill.eCharacterClass;
	}

	if (Left.Skill.strInputSlot != Right.Skill.strInputSlot)
	{
		return Left.Skill.strInputSlot < Right.Skill.strInputSlot;
	}

	return Left.Skill.iSkillId < Right.Skill.iSkillId;
}

bool CEffect_Tool::Report_SkillRefreshFailure(string& ClassError, const string& strReason)
{
	ClassError = strReason;
	return false;
}

bool CEffect_Tool::Compare_BoundProductCues(
	const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Left, const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Right)
{
	return std::tie(Left.iBoundClipOrdinal, Left.Cue.iStartMs, Left.Cue.strEffectAssetId, Left.Cue.strAnchorSlotId) <
		   std::tie(Right.iBoundClipOrdinal, Right.Cue.iStartMs, Right.Cue.strEffectAssetId, Right.Cue.strAnchorSlotId);
}

bool_t CEffect_Tool::Collect_ClassEffects(
	const CLASS_EFFECT_COLLECTION& State, const LostArk::Shared::CHARACTER_CLASS_ID eClass)
{
	auto& [Skills, Staged, EntryIndices, ClassError, iProductCueCount, iProductSkillCount, iSourceReferenceCount, MissingAuthoredTargets] =
		State;

	const char* pAnimationAsset = Animation_AssetName(eClass);

	if (nullptr == pAnimationAsset)
	{
		return Report_SkillRefreshFailure(ClassError, "a playable class has no animation asset ID.");
	}

	string BindingText;
	string PresentationStatus;
	const std::filesystem::path BindingPath = CAnimationSkillBindingDocument::Resolve_Path(pAnimationAsset);

	if (!Read_TextFile(BindingPath, BindingText, PresentationStatus))
	{
		return Report_SkillRefreshFailure(ClassError, PresentationStatus);
	}

	ANIMATION_SKILL_BINDING_DOCUMENT Bindings;

	if (!CAnimationSkillBindingDocument::Parse_Text(BindingText, Bindings, PresentationStatus))
	{
		return Report_SkillRefreshFailure(ClassError, PresentationStatus);
	}

	vector<string> BoundClipNames;
	// CEffect_Tool::Refresh_AllEffects의 ClipOwners에서 iSkillId, Clip를 함께 보관한다.
	struct BOUND_CLIP_OWNER final
	{
		LostArk::Shared::SKILL_ID iSkillId = LostArk::Shared::INVALID_SKILL_ID;
		ANIMATION_SKILL_CLIP Clip;
		size_t iBoundClipOrdinal = 0u;
		size_t iStageIndex = 0u;
		size_t iStageClipIndex = 0u;
	};
	map<string, vector<BOUND_CLIP_OWNER>> ClipOwners;

	// 판단 1. BoundClipNames에 넣을 값은 Bindings.Bindings의 각 항목에서 가져온다.
	for (const ANIMATION_SKILL_BINDING& Binding : Bindings.Bindings)
	{
		const auto EntryIndex = EntryIndices.find(Binding.iSkillId);

		if (EntryIndex == EntryIndices.end() || Staged[EntryIndex->second].Skill.eCharacterClass != eClass)
		{
			return Report_SkillRefreshFailure(ClassError, "a skill binding is not owned by its PlayerSkills class.");
		}

		const vector<ANIMATION_SKILL_CLIP> BindingClips = Flatten_BindingClips(Binding);

		if (BindingClips.empty())
		{
			return Report_SkillRefreshFailure(ClassError, "a skill binding has no animation clips.");
		}

		size_t iBoundClipOrdinal = 0u;

		for (size_t iStage = 0u; iStage < Binding.Stages.size(); ++iStage)
		{
			const ANIMATION_SKILL_STAGE& Stage = Binding.Stages[iStage];

			for (size_t iStageClip = 0u; iStageClip < Stage.Clips.size(); ++iStageClip, ++iBoundClipOrdinal)
			{
				const string& strClipName = Stage.Clips[iStageClip].strClipName;
				BoundClipNames.push_back(strClipName);
				auto& Owners = ClipOwners[strClipName];
				bool hasDifferentOwner = false;

				for (const auto& Owner : Owners)
				{
					if (Owner.iSkillId != Binding.iSkillId)
					{
						hasDifferentOwner = true;
						break;
					}
				}

				if (hasDifferentOwner)
				{
					return Report_SkillRefreshFailure(
						ClassError,
						"one animation clip is claimed by multiple skills: " + strClipName);
				}

				Owners.push_back(
					BOUND_CLIP_OWNER{Binding.iSkillId, Stage.Clips[iStageClip], iBoundClipOrdinal, iStage, iStageClip});
			}
		}
	}

	std::sort(BoundClipNames.begin(), BoundClipNames.end());
	BoundClipNames.erase(std::unique(BoundClipNames.begin(), BoundClipNames.end()), BoundClipNames.end());

	if (!CAnimationSkillBindingDocument::Validate(
			Bindings,
			pAnimationAsset,
			eClass,
			Skills,
			BoundClipNames,
			PresentationStatus))
	{
		return Report_SkillRefreshFailure(ClassError, PresentationStatus);
	}

	const std::filesystem::path EventPath = CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation") / L"Authored" / std::filesystem::path(pAnimationAsset) /
		(std::filesystem::path(pAnimationAsset).wstring() + L".animevents"));
	string EventText;

	if (!Read_TextFile(EventPath, EventText, PresentationStatus))
	{
		return Report_SkillRefreshFailure(ClassError, PresentationStatus);
	}

	ANIMATION_EFFECT_CUE_DOCUMENT CueDocument;

	if (!CAnimationEffectCueDocument::Load_FromText(
			pAnimationAsset,
			EventText,
			BoundClipNames,
			CueDocument,
			PresentationStatus,
			true))
	{
		return Report_SkillRefreshFailure(ClassError, PresentationStatus);
	}

	for (const ANIMATION_EFFECT_CUE& Cue : CueDocument.Cues)
	{
		const auto Owner = ClipOwners.find(Cue.strClipName);

		// 판단 2. ClipOwners의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (Owner == ClipOwners.end())
		{
			continue;
		}

		for (const BOUND_CLIP_OWNER& ClipOwner : Owner->second)
		{
			if (!CAnimationEffectCueDocument::Is_CueStartInClipWindow(ClipOwner.Clip, Cue.iStartMs))
			{
				continue;
			}

			const auto EntryIndex = EntryIndices.find(ClipOwner.iSkillId);

			if (EntryIndex == EntryIndices.end())
			{
				return Report_SkillRefreshFailure(ClassError, "an admitted Effect cue has no skill row.");
			}

			EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE ProductCue;
			ProductCue.Cue = Cue;
			ProductCue.Clip = ClipOwner.Clip;
			ProductCue.iBoundClipOrdinal = ClipOwner.iBoundClipOrdinal;
			ProductCue.iStageIndex = ClipOwner.iStageIndex;
			ProductCue.iStageClipIndex = ClipOwner.iStageClipIndex;
			Staged[EntryIndex->second].ProductCues.push_back(std::move(ProductCue));
		}
	}

	for (const PLAYER_SKILL_DEFINITION& Skill : Skills)
	{
		if (Skill.eCharacterClass != eClass)
		{
			continue;
		}

		const auto EntryIndex = EntryIndices.find(Skill.iSkillId);

		if (EntryIndex == EntryIndices.end())
		{
			return Report_SkillRefreshFailure(ClassError, "a PlayerSkills row has no complete animation binding.");
		}

		EFFECT_SKILL_TREE_ENTRY& Entry = Staged[EntryIndex->second];

		std::sort(Entry.ProductCues.begin(), Entry.ProductCues.end(), Compare_BoundProductCues);

		if (!Entry.ProductCues.empty())
		{
			++iProductSkillCount;
		}

		iProductCueCount += Entry.ProductCues.size();

		for (const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& ProductCue : Entry.ProductCues)
		{
			const std::filesystem::path AuthoredPath =
				CEffectCatalog::Get_DirectAuthoredPath(ProductCue.Cue.strEffectAssetId);

			if (AuthoredPath.empty() || !std::filesystem::is_regular_file(AuthoredPath))
			{
				MissingAuthoredTargets.insert(ProductCue.Cue.strEffectAssetId);
			}
		}
	}

	istringstream EventRows(EventText);
	string EventLine;
	std::getline(EventRows, EventLine);

	while (std::getline(EventRows, EventLine))
	{
		string strClipName;
		bool_t bImported = false;
		bool_t bEmptyPayload = false;

		// 판단 3. ClipOwners.find도 strClipName를 사용하므로 먼저 Try_ParseEffectDiagnosticRow의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Try_ParseEffectDiagnosticRow(EventLine, strClipName, bImported, bEmptyPayload))
		{
			continue;
		}

		const auto Owner = ClipOwners.find(strClipName);

		if (Owner == ClipOwners.end())
		{
			continue;
		}

		const auto EntryIndex = EntryIndices.find(Owner->second.front().iSkillId);

		if (EntryIndex == EntryIndices.end())
		{
			continue;
		}

		EFFECT_SKILL_TREE_ENTRY& Entry = Staged[EntryIndex->second];
		++Entry.iSourceReferenceCount;
		++iSourceReferenceCount;

		if (bImported)
		{
			++Entry.iImportedReferenceCount;
		}

		if (bEmptyPayload)
		{
			++Entry.iEmptySourceReferenceCount;
		}
	}

	return true;
}

// 호출 위치 · CEffect_Tool::Try_SaveDocumentAs
// Staged의 내용을 m_AllEffectsView.Skills로 이동해 보관한다. Staged 항목을 정렬해 후속 작업에 넘긴다.
bool_t CEffect_Tool::Refresh_AllEffects(const bool_t bReloadSkillCatalog)
{
	m_AllEffectsView.bAllEffectsRefreshAttempted = true;

	if (bReloadSkillCatalog)
	{
		Reset_ArtistFPreparationFailureLatch();
	}

	string CatalogStatus;

	if ((bReloadSkillCatalog || CPlayerSkillCatalog::Get_Skills().empty()) && !CPlayerSkillCatalog::Load(CatalogStatus))
	{
		m_strElementStatus = "All Effects refresh preserved the previous tree: " + CatalogStatus;
		return false;
	}

	const vector<PLAYER_SKILL_DEFINITION>& Skills = CPlayerSkillCatalog::Get_Skills();
	vector<EFFECT_SKILL_TREE_ENTRY> Staged;
	Staged.reserve(Skills.size());
	map<LostArk::Shared::SKILL_ID, size_t> EntryIndices;

	// 판단 1. Staged에 넣을 값은 Skills의 각 항목에서 가져온다.
	for (const PLAYER_SKILL_DEFINITION& Skill : Skills)
	{
		EntryIndices.emplace(Skill.iSkillId, Staged.size());
		EFFECT_SKILL_TREE_ENTRY Entry;
		Entry.Skill = Skill;
		Staged.push_back(std::move(Entry));
	}

	const bool_t bHadPreviousAllEffectsTree = !m_AllEffectsView.Skills.empty();

	if (!bHadPreviousAllEffectsTree)
	{
		/* PlayerSkills owns the navigation tree. Product presentation is optional
		   child data and must never hide Q/W/E/R/T/A/S/D/F on a cold entry. */
		m_AllEffectsView.Skills = Staged;
	}

	string ClassError;
	vector<string> IsolatedClasses;

	constexpr CHARACTER_CLASS_ID Classes[] = {
		LostArk::Shared::CHARACTER_CLASS_ID::LANCE_MASTER,
		LostArk::Shared::CHARACTER_CLASS_ID::GUNSLINGER,
		LostArk::Shared::CHARACTER_CLASS_ID::SLAYER,
		LostArk::Shared::CHARACTER_CLASS_ID::ARTIST,
		LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER,
		LostArk::Shared::CHARACTER_CLASS_ID::WARLORD,
		LostArk::Shared::CHARACTER_CLASS_ID::GUARDIANKNIGHT};
	size_t iProductCueCount = 0u;
	size_t iProductSkillCount = 0u;
	size_t iSourceReferenceCount = 0u;
	set<string> MissingAuthoredTargets;
	const CLASS_EFFECT_COLLECTION EnrichClassState{
		Skills,
		Staged,
		EntryIndices,
		ClassError,
		iProductCueCount,
		iProductSkillCount,
		iSourceReferenceCount,
		MissingAuthoredTargets};

	for (const CHARACTER_CLASS_ID eClass : Classes)
	{
		// A broken optional presentation document only rolls back its own class.
		// Saved authoring and the other classes remain usable on cold entry.
		const auto BeforeClass = Staged;
		const auto BeforeMissingTargets = MissingAuthoredTargets;
		ClassError.clear();

		if (!Collect_ClassEffects(EnrichClassState, eClass))
		{
			Staged = BeforeClass;
			MissingAuthoredTargets = BeforeMissingTargets;

			for (auto& Entry : Staged)
			{
				if (Entry.Skill.eCharacterClass != eClass)
				{
					continue;
				}

				auto Previous = m_AllEffectsView.Skills.begin();

				for (; Previous != m_AllEffectsView.Skills.end(); ++Previous)
				{
					const auto& Row = *Previous;

					if (Row.Skill.iSkillId == Entry.Skill.iSkillId &&
						Row.Skill.eCharacterClass == Entry.Skill.eCharacterClass)
					{
						break;
					}
				}

				// 판단 2. m_AllEffectsView.Skills의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
				if (Previous == m_AllEffectsView.Skills.end())
				{
					continue;
				}

				Entry.ProductCues = Previous->ProductCues;
				Entry.iSourceReferenceCount = Previous->iSourceReferenceCount;
				Entry.iImportedReferenceCount = Previous->iImportedReferenceCount;
				Entry.iEmptySourceReferenceCount = Previous->iEmptySourceReferenceCount;
			}

			const char* asset = Animation_AssetName(eClass);
			IsolatedClasses.push_back(string(asset ? asset : "Unknown class") + ": " + ClassError);
		}
	}

	iProductCueCount = iProductSkillCount = iSourceReferenceCount = 0u;

	for (const auto& Entry : Staged)
	{
		iProductCueCount += Entry.ProductCues.size();
		iProductSkillCount += Entry.ProductCues.empty() ? 0u : 1u;
		iSourceReferenceCount += Entry.iSourceReferenceCount;
	}

	std::sort(Staged.begin(), Staged.end(), Compare_SkillOrder);
	m_AllEffectsView.Skills = std::move(Staged);
	m_strElementStatus = "All Effects indexed Product presentation from PlayerSkills + "
						 "skillbindings + animevents: " +
						 std::to_string(m_AllEffectsView.Skills.size()) + " skills, " +
						 std::to_string(iProductSkillCount) + " Product skills, " + std::to_string(iProductCueCount) +
						 " executable cues, " + std::to_string(iSourceReferenceCount) +
						 " Source/Imported read-only rows";

	if (!MissingAuthoredTargets.empty())
	{
		m_strElementStatus +=
			", " + std::to_string(MissingAuthoredTargets.size()) + " Product targets have no Authored document";
	}

	m_strElementStatus += ".";

	for (const auto& Error : IsolatedClasses)
	{
		m_strElementStatus += " Product refresh isolated (previous class rows preserved): " + Error + ".";
	}

	return IsolatedClasses.empty();
}

bool CEffect_Tool::Compare_DomainOrder(const EFFECT_DATA_FILE_ENTRY& Left, const EFFECT_DATA_FILE_ENTRY& Right)
{
	if (Left.strDomainId != Right.strDomainId)
	{
		return Left.strDomainId < Right.strDomainId;
	}

	if (Left.eSource != Right.eSource)
	{
		return Left.eSource < Right.eSource;
	}

	return Left.strAssetId < Right.strAssetId;
}

void CEffect_Tool::Record_RejectedDocument(
	size_t& iRejectedDocumentCount, string& strFirstRejectedDocument, const string& strReason)
{
	++iRejectedDocumentCount;

	if (strFirstRejectedDocument.empty())
	{
		strFirstRejectedDocument = strReason;
	}
}

auto CEffect_Tool::Resolve_SavedDocumentDomain(
	map<string, string>& SkillDomains,
	const string& strAssetId,
	const std::filesystem::path& RelativePath,
	const EFFECT_DOCUMENT_SOURCE eSource)
{
	if (EFFECT_DOCUMENT_SOURCE::IMPORTED == eSource)
	{
		const string PathDomain = First_PathComponent(RelativePath);

		if (!PathDomain.empty())
		{
			return PathDomain;
		}
	}

	const auto SkillDomain = SkillDomains.find(strAssetId);

	// 판단 1. SkillDomain가 SkillDomains의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (SkillDomain != SkillDomains.end())
	{
		return SkillDomain->second;
	}

	return EffectAsset_DomainId(strAssetId);
}

bool_t CEffect_Tool::Scan_EffectDirectory(
	const EFFECT_DIRECTORY_SCAN& State, const std::filesystem::path& RelativeRoot, const EFFECT_DOCUMENT_SOURCE eSource)
{
	auto& [Staged, AssetIds, StagedDomainIds, SkillDomains, iRejectedDocumentCount, strFirstRejectedDocument] = State;

	const std::filesystem::path Root = CProjectDataRoot::Resolve(RelativeRoot);
	error_code Error;

	if (Root.empty() || !std::filesystem::exists(Root, Error))
	{
		Record_RejectedDocument(
			iRejectedDocumentCount,
			strFirstRejectedDocument,
			"missing Data Files root: " + Root.string());
		return true;
	}

	if (Error || !std::filesystem::is_directory(Root, Error))
	{
		m_strDocumentStatus = "Data Files root is invalid: " + Root.string();
		return false;
	}

	for (std::filesystem::recursive_directory_iterator
			 Iterator(Root, std::filesystem::directory_options::skip_permission_denied, Error),
		 End;
		 Iterator != End;
		 Iterator.increment(Error))
	{
		if (Error)
		{
			Record_RejectedDocument(
				iRejectedDocumentCount,
				strFirstRejectedDocument,
				"Data Files directory iteration failed: " + Root.string() + ": " + Error.message());
			Error.clear();
			break;
		}

		if (!Iterator->is_regular_file())
		{
			continue;
		}

		const string Name = Iterator->path().filename().string();

		if (!Name.ends_with(".effect.json"))
		{
			continue;
		}

		string EffectAssetId;

		if (!Try_DeriveEffectAssetIdFromFilename(Iterator->path(), eSource, EffectAssetId))
		{
			Record_RejectedDocument(
				iRejectedDocumentCount,
				strFirstRejectedDocument,
				"noncanonical Effect filename: " + Iterator->path().string());
			continue;
		}

		// 판단 1. AssetIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 Record_RejectedDocument을 호출한다.
		if (!AssetIds.insert(EffectAssetId).second)
		{
			Record_RejectedDocument(
				iRejectedDocumentCount,
				strFirstRejectedDocument,
				"duplicate Effect ID: " + EffectAssetId);
			continue;
		}

		const std::filesystem::path RelativePath = Iterator->path().lexically_relative(Root);
		const string DomainId = Resolve_SavedDocumentDomain(SkillDomains, EffectAssetId, RelativePath, eSource);
		StagedDomainIds.insert(DomainId);
		EFFECT_DATA_FILE_ENTRY Entry{EffectAssetId, DomainId, Iterator->path(), eSource};

		if (EFFECT_DOCUMENT_SOURCE::AUTHORED == eSource)
		{
			Entry.strDocumentParseStatus = "Metadata indexed; Open or Play decodes this exact document on demand.";
		}

		Staged.push_back(std::move(Entry));
	}

	return true;
}

// Staged의 내용을 m_DataFilesWindow.Files로 이동해 보관한다. Staged 항목을 strDomainId 값의 오름차순으로 정렬한다.
bool_t CEffect_Tool::Refresh_DataFiles()
{
	m_DataFilesWindow.bRefreshAttempted = true;
	vector<EFFECT_DATA_FILE_ENTRY> Staged;
	set<string> AssetIds;
	set<string> StagedDomainIds;
	size_t iRejectedDocumentCount = 0u;
	string strFirstRejectedDocument;

	for (const EFFECT_RESOURCE_DOMAIN_CATALOG& Domain : m_ResourceBrowser.Domains)
	{
		StagedDomainIds.insert(Domain.strDomainId);
	}

	map<string, string> SkillDomains;
	string SkillCatalogStatus;

	if (Ensure_PlayerSkillCatalog(SkillCatalogStatus))
	{
		for (const PLAYER_SKILL_DEFINITION& Skill : CPlayerSkillCatalog::Get_Skills())
		{
			const char* pDomainId = Resource_DomainId(Skill.eCharacterClass);

			if (!Skill.strEffectId.empty() && nullptr != pDomainId)
			{
				SkillDomains.emplace(Skill.strEffectId, pDomainId);
			}
		}
	}

	const EFFECT_DIRECTORY_SCAN
		ScanState{Staged, AssetIds, StagedDomainIds, SkillDomains, iRejectedDocumentCount, strFirstRejectedDocument};

	if (!Scan_EffectDirectory(ScanState, L"Effects/Authored", EFFECT_DOCUMENT_SOURCE::AUTHORED) ||
		!Scan_EffectDirectory(ScanState, L"Effects/Imported", EFFECT_DOCUMENT_SOURCE::IMPORTED))
	{
		return false;
	}

	size_t iRuntimeAssemblyCount = 0u;
	size_t iRuntimeComponentCount = 0u;

	// 판단 1. Staged에 넣을 값은 CEffectCatalog::Get_EffectAssetIds()의 각 항목에서 가져온다.
	for (const string& EffectId : CEffectCatalog::Get_EffectAssetIds())
	{
		if (nullptr == CEffectCatalog::Find_Assembly(EffectId))
		{
			continue;
		}

		const string SelectionId = EffectId + "::assembly";

		// 판단 1-1. AssetIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!AssetIds.insert(SelectionId).second)
		{
			m_strDocumentStatus = "Data Files refresh rejected duplicate Assembly ID: " + EffectId;
			return false;
		}

		const string DomainId = EffectAsset_DomainId(EffectId);
		StagedDomainIds.insert(DomainId);
		Staged.push_back({SelectionId, DomainId, {}, EFFECT_DOCUMENT_SOURCE::RUNTIME_ASSEMBLY});
		++iRuntimeAssemblyCount;
	}

	for (const string& ComponentId : CEffectCatalog::Get_ComponentAssetIds())
	{
		const shared_ptr<const EFFECT_COMPONENT_DESC> Component = CEffectCatalog::Find_Component(ComponentId);

		// 판단 2. Component의 멤버 strSourceEffectAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == Component)
		{
			continue;
		}

		// 판단 3. AssetIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!AssetIds.insert(ComponentId).second)
		{
			m_strDocumentStatus = "Data Files refresh rejected duplicate WFX Component ID: " + ComponentId;
			return false;
		}

		const string DomainId = EffectAsset_DomainId(Component->strSourceEffectAssetId);
		StagedDomainIds.insert(DomainId);
		Staged.push_back({ComponentId, DomainId, {}, EFFECT_DOCUMENT_SOURCE::RUNTIME_COMPONENT});
		++iRuntimeComponentCount;
	}

	size_t iImportedReferenceCount = 0u;
	const std::filesystem::path ImportedRoot = CProjectDataRoot::Resolve(L"Effects/Imported");
	error_code ReferenceError;

	if (!ImportedRoot.empty() && std::filesystem::is_directory(ImportedRoot, ReferenceError))
	{
		for (std::filesystem::recursive_directory_iterator
				 Iterator(ImportedRoot, std::filesystem::directory_options::skip_permission_denied, ReferenceError),
			 End;
			 Iterator != End;
			 Iterator.increment(ReferenceError))
		{
			if (ReferenceError)
			{
				m_strDocumentStatus = "Imported draft scan failed; previous list preserved.";
				return false;
			}

			if (!Iterator->is_regular_file())
			{
				continue;
			}

			const string Name = Iterator->path().filename().string();

			if (!Name.ends_with(".imported-effect-draft.json") && !Name.ends_with(".unbound-effect-draft-index.json"))
			{
				continue;
			}

			const std::filesystem::path Relative = Iterator->path().lexically_relative(ImportedRoot);

			if (Relative.empty())
			{
				continue;
			}

			string DomainId = First_PathComponent(Relative);

			if (DomainId.empty())
			{
				DomainId = "Uncategorized";
			}

			StagedDomainIds.insert(DomainId);
			Staged.push_back(
				{Relative.generic_string(), DomainId, Iterator->path(), EFFECT_DOCUMENT_SOURCE::IMPORTED_REFERENCE});
			++iImportedReferenceCount;
		}
	}

	std::sort(Staged.begin(), Staged.end(), Compare_DomainOrder);

	const bool_t bDirectAuthoredEditableIndexReady = Refresh_DirectAuthoredEditableIndex(Staged);

	m_DataFilesWindow.Files = std::move(Staged);

	const auto SelectedDataFile = ranges::find(
		m_DataFilesWindow.Files,
		m_DataFilesWindow.strSelectedAssetId,
		&EFFECT_DATA_FILE_ENTRY::strAssetId);

	// 판단 4. m_DataFilesWindow.Files의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 m_DataFilesWindow.strSelectedAssetId의
	// 내용을 비운다.
	if (SelectedDataFile == m_DataFilesWindow.Files.end())
	{
		m_DataFilesWindow.strSelectedAssetId.clear();
		m_DataFilesWindow.strSelectedElementId.clear();
	}
	else if (
		!m_DataFilesWindow.strSelectedElementId.empty() &&
		(nullptr == SelectedDataFile->pParsedDocument || 1u != static_cast<size_t>(ranges::count(
																   SelectedDataFile->pParsedDocument->Elements,
																   m_DataFilesWindow.strSelectedElementId,
																   &EFFECT_ELEMENT_DESC::strElementId))))
	{
		m_DataFilesWindow.strSelectedElementId.clear();
	}

	m_DataFilesWindow.Domains.assign(StagedDomainIds.begin(), StagedDomainIds.end());

	if (m_DataFilesWindow.Domains.end() == std::find(
											   m_DataFilesWindow.Domains.begin(),
											   m_DataFilesWindow.Domains.end(),
											   m_DataFilesWindow.strSelectedDomainId) &&
		!m_DataFilesWindow.Domains.empty())
	{
		Select_AuthoringDomain(m_DataFilesWindow.Domains.front());
	}

	m_strDocumentStatus =
		"Data Files refreshed: " +
		std::to_string(
			m_DataFilesWindow.Files.size() - iImportedReferenceCount - iRuntimeAssemblyCount - iRuntimeComponentCount) +
		" authored/imported documents, " + std::to_string(iRuntimeAssemblyCount) + " runtime Assemblies, " +
		std::to_string(iRuntimeComponentCount) + " WFX Components, " + std::to_string(iImportedReferenceCount) +
		" reference-only extraction drafts.";

	if (0u != iRejectedDocumentCount)
	{
		m_strDocumentStatus += " Isolated " + std::to_string(iRejectedDocumentCount) +
							   " invalid/duplicate entries; first: " + strFirstRejectedDocument;
	}

	m_strDocumentStatus += " " + m_strDirectAuthoredEditableStatus;

	if (!bDirectAuthoredEditableIndexReady)
	{
		m_strDocumentStatus +=
			" The previous direct-authored and saved unified index was preserved; Open remains unavailable only when no valid index was admitted yet.";
	}

	m_strDocumentStatus += " " + m_strUnifiedCandidateStatus;

	return true;
}

// Entry.pParsedDocument가 유효한 경우 true를 반환한다. Entry.bDocumentParseAttempted에 true 값을 기록한다. CEffectDocumentCodec::Load에 Entry.Path, Staged, Error를 인자로 전달한다.
bool_t CEffect_Tool::Ensure_DataFileDocumentParsed(EFFECT_DATA_FILE_ENTRY& Entry)
{
	if (nullptr != Entry.pParsedDocument)
	{
		return true;
	}

	// 판단 1. 이전에 파싱을 시도한 파일은 실패하더라도 프레임마다 다시 읽지 않는다. 새로 읽은 저작 문서도 등록된 자산 ID와 같아야 캐시에 둔다.
	if (Entry.bDocumentParseAttempted)
	{
		return false;
	}

	Entry.bDocumentParseAttempted = true;

	if (EFFECT_DOCUMENT_SOURCE::AUTHORED != Entry.eSource || Entry.Path.empty())
	{
		Entry.strDocumentParseStatus = "Only a physical Authored Effect Data File exposes reusable Element rows.";
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged;
	string Error;

	if (!CEffectDocumentCodec::Load(Entry.Path, Staged, Error))
	{
		Entry.strDocumentParseStatus = "Data File parse failed; the cached row was preserved: " + Error;
		return false;
	}

	if (Staged.strEffectAssetId != Entry.strAssetId)
	{
		Entry.strDocumentParseStatus = "Data File identity mismatch; selected '" + Entry.strAssetId +
									   "', file contains '" + Staged.strEffectAssetId + "'.";
		return false;
	}

	const size_t iElementCount = Staged.Elements.size();
	Entry.pParsedDocument = std::make_shared<const EFFECT_DOCUMENT_DESC>(std::move(Staged));
	Entry.strDocumentParseStatus = "Physical Data File loaded: " + std::to_string(iElementCount) + " reusable Element" +
								   (1u == iElementCount ? "." : "s.");

	return true;
}

static bool Is_ParticlePreviewCandidate(const EFFECT_ELEMENT_DESC& Element)
{
	return Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE ||
		   (Element.eKind == EFFECT_ELEMENT_KIND::DECAL && Element.SourceRecipe.bEnabled &&
			Element.SourceRecipe.strRendererShape == "decal");
}

bool_t CEffect_Tool::Try_AppendSavedElementToActiveDocument(
	const std::filesystem::path& Path, const string& strExpectedEffectAssetId, const string& strElementId)
{
	// 판단 1. m_ActiveDocument의 멤버 ParticleSystem에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value() || (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource &&
										  EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource))
	{
		m_strDocumentStatus = "Create or open a New/Authored Current Effect before loading one saved Element.";
		return false;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_strDocumentStatus = "Apply or Revert the open Detail draft before loading one saved Element.";
		return false;
	}

	if (Path.empty() || strExpectedEffectAssetId.empty() || strElementId.empty())
	{
		m_strDocumentStatus = "Select one saved Effect Element before loading it for editing.";
		return false;
	}

	EFFECT_DOCUMENT_DESC SourceDocument;
	string Error;

	if (!CEffectDocumentCodec::Load(Path, SourceDocument, Error))
	{
		m_strDocumentStatus = "Saved Element source changed or became invalid: " + Error;
		return false;
	}

	if (SourceDocument.strEffectAssetId != strExpectedEffectAssetId)
	{
		m_strDocumentStatus = "Saved Element source identity changed; refresh Data Files before retrying.";
		return false;
	}

	const size_t iExactSourceCount =
		static_cast<size_t>(ranges::count(SourceDocument.Elements, strElementId, &EFFECT_ELEMENT_DESC::strElementId));

	if (1u != iExactSourceCount)
	{
		m_strDocumentStatus = "Saved Element source no longer contains exactly one selected stable Element ID.";
		return false;
	}

	const EFFECT_ELEMENT_DESC& SourceElement =
		*ranges::find(SourceDocument.Elements, strElementId, &EFFECT_ELEMENT_DESC::strElementId);

	const EFFECT_PARTICLE_SYSTEM_DESC& SourceSystem = SourceDocument.ParticleSystem;
	const EFFECT_PARTICLE_SYSTEM_DESC& TargetSystem = m_ActiveDocument->ParticleSystem;
	const bool_t bUsesParticleSystem =
		SourceElement.eKind == EFFECT_ELEMENT_KIND::PARTICLE ||
		(SourceElement.eKind == EFFECT_ELEMENT_KIND::DECAL && SourceElement.SourceRecipe.bEnabled &&
		 SourceElement.SourceRecipe.strRendererShape == "decal");
	const bool_t bTargetUsesParticleSystem =
		std::any_of(m_ActiveDocument->Elements.begin(), m_ActiveDocument->Elements.end(), Is_ParticlePreviewCandidate);

	if (bUsesParticleSystem && bTargetUsesParticleSystem &&
		(SourceSystem.fUniformScaleMultiplier != TargetSystem.fUniformScaleMultiplier ||
		 SourceSystem.fYawOffsetDegrees != TargetSystem.fYawOffsetDegrees ||
		 SourceSystem.fDirectionYawDegrees != TargetSystem.fDirectionYawDegrees ||
		 SourceSystem.fInitialSpeedMultiplier != TargetSystem.fInitialSpeedMultiplier))
	{
		m_strDocumentStatus =
			"Saved Element copy rejected different Effect-level Particle System controls; align the source and Current Effect system values first.";
		return false;
	}

	EFFECT_DOCUMENT_DESC PortableCopy;

	if (!CEffectDocumentCodec::Build_PortableAuthoredElementStartingCopy(
			SourceDocument,
			strElementId,
			m_ActiveDocument->strEffectAssetId,
			PortableCopy,
			Error) ||
		1u != PortableCopy.Elements.size())
	{
		m_strDocumentStatus = Error.empty() ? "The selected saved Element cannot become a portable authored copy."
											: "Saved Element copy rejected: " + Error;
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

	if (bUsesParticleSystem && !bTargetUsesParticleSystem)
	{
		/* Particle System controls are Effect-level rather than Element-level.
		   The first simulation Element therefore establishes that shared state;
		   later Saved Element loads must match it and are rejected above instead
		   of silently changing already-authored occurrences. */
		Staged.ParticleSystem = SourceSystem;
	}

	const string Prefix = "authored.copy.";
	string CopyElementId;

	for (size_t iCopy = 1u; iCopy <= Staged.Elements.size() + 1u; ++iCopy)
	{
		const string Suffix = "." + std::to_string(iCopy);
		const size_t iMaximumSourceLength = 128u - Prefix.size() - Suffix.size();
		CopyElementId = Prefix + strElementId.substr(0u, iMaximumSourceLength) + Suffix;

		if ((ranges::find(Staged.Elements, CopyElementId, &EFFECT_ELEMENT_DESC::strElementId) == Staged.Elements.end()))
		{
			break;
		}

		CopyElementId.clear();
	}

	// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (CopyElementId.empty())
	{
		m_strDocumentStatus = "Saved Element copy could not allocate a unique authored Element ID.";
		return false;
	}

	EFFECT_ELEMENT_DESC AppendedElement = std::move(PortableCopy.Elements.front());
	AppendedElement.strElementId = CopyElementId;
	Staged.Elements.push_back(std::move(AppendedElement));

	const EFFECT_PREVIEW_FILTER ePreviousPreviewFilter = m_Preview.eFilter;
	const string strPreviousIsolationElement = m_Preview.strPreviewIsolationElementId;
	const string strPreviousIsolationGroup = m_Preview.strPreviewIsolationGroupId;
	const string strPreviousIsolationModelCue = m_Preview.strPreviewIsolationModelCueId;
	const EFFECT_AUTHORING_FAMILY ePreviousIsolationAuthoringFamily = m_Preview.ePreviewIsolationAuthoringFamily;

	/* A saved Element may belong to a different family/group than the current
	   Solo scope.  Stage the append transaction as the Complete Effect so the
	   newly selected generic copy cannot be pruned before it is committed. */
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();
	m_Preview.strPreviewIsolationModelCueId.clear();
	m_Preview.ePreviewIsolationAuthoringFamily = EFFECT_AUTHORING_FAMILY::END;

	if (!Try_CommitDocument(std::move(Staged)))
	{
		m_Preview.eFilter = ePreviousPreviewFilter;
		m_Preview.strPreviewIsolationElementId = strPreviousIsolationElement;
		m_Preview.strPreviewIsolationGroupId = strPreviousIsolationGroup;
		m_Preview.strPreviewIsolationModelCueId = strPreviousIsolationModelCue;
		m_Preview.ePreviewIsolationAuthoringFamily = ePreviousIsolationAuthoringFamily;
		return false;
	}

	const string& strActiveEffectAssetId = m_ActiveDocument->strEffectAssetId;
	const bool_t bForeignPlayerProduct =
		m_ProductPreview.has_value() && m_ProductPreview->ProductCue.Cue.strEffectAssetId != strActiveEffectAssetId;
	const bool_t bForeignValtanProduct =
		m_ValtanProductPreview.has_value() && m_ValtanProductPreview->Cue.strEffectAssetId != strActiveEffectAssetId;

	if (bForeignPlayerProduct || bForeignValtanProduct)
	{
		Clear_ProductCuePreview();
	}
	else
	{
		m_SourcePreviewDocument.reset();
	}

	const EFFECT_ELEMENT_DESC& Committed = m_ActiveDocument->Elements.back();

	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	Reset_ModelCueDraft();
	m_MarkedElementIds.clear();
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::ELEMENT;
	m_EffectDetail.strSelectedElementId = CopyElementId;
	m_EffectDetail.strSelectedElementGroupId = Committed.strGroupId;
	m_EffectDetail.strSelectedModelCueId.clear();
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_eSelectedAuthoringFamily = Resolve_AuthoringFamily(Committed);
	m_eSelectedEffectType = Committed.eKind;
	m_ResourceBrowser.strSelectedResourceSlotId = Default_SlotId(Committed.eKind);
	m_ResourceBrowser.eResourceLibraryFileKind = Slot_FileKind(Committed, m_ResourceBrowser.strSelectedResourceSlotId);
	m_ResourceBrowser.strSelectedResourceAssetId.clear();
	Recalculate_PreviewDuration(*m_ActiveDocument);

	// 현재 Timeline이 문서를 소유하면 Try_CommitDocument가 같은 재생 위치에서 갱신한다.
	// 저장 Element 복사 때문에 별도 World preview를 시작해 기존 시계를 덮어쓰지 않는다.
	const bool_t bTimelineOwnsDocument =
		!Has_ClassMovieContext() && m_Sequencer.pSequencer &&
		m_Sequencer.pSequencer->Uses_Resource({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strActiveEffectAssetId});

	if (!bTimelineOwnsDocument)
	{
		Synchronize_LoadedSkillPreview();

		if (m_bActiveDocumentDrawable)
		{
			Start_WorldPreviewFromBeginning();
		}
	}

	m_strElementStatus =
		"Loaded saved Element '" + strElementId + "' as unsaved '" + CopyElementId + "' in Current Effect.";
	m_strDocumentStatus =
		"Current Effect gained one portable authored Element copy with its executable Detail/material carrier; the source Effect was not opened or changed and no file was saved.";

	if (SourceElement.ActionCueAttachment.bFollow && !Committed.ActionCueAttachment.bEnabled)
	{
		m_strDocumentStatus += " Bone attachment was reset; select the target bone and use Attach Selected Element.";
	}

	return true;
}

NS_END

NS_BEGIN(EffectToolDetail)

// INVALID_HANDLE_VALUE 값이 hFile와 같은 경우 false를 반환한다. CreateFileW에 Path.c_str(), FILE_SHARE_READ, nullptr를 인자로 전달한다.
bool Remove_EffectDocumentIfCanonical(
	const std::filesystem::path& Path, const string_view strExpectedCanonical, string& strOutStatus)
{
	/* Deny write/delete sharing while the exact file is parsed and marked for
		   deletion. This closes the compare-then-remove race in New Effect
		   rollback; an editor that already owns an incompatible handle wins and
		   the file is preserved. */
	const HANDLE hFile = CreateFileW(
		Path.c_str(),
		GENERIC_READ | DELETE,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (INVALID_HANDLE_VALUE == hFile)
	{
		strOutStatus = "The Effect document could not be locked for exact deletion.";
		return false;
	}

	constexpr LONGLONG MAX_ROLLBACK_DOCUMENT_BYTES = 64ll * 1024ll * 1024ll;
	LARGE_INTEGER FileSize{};
	string Text;
	bool_t bRead = FALSE != GetFileSizeEx(hFile, &FileSize) && FileSize.QuadPart >= 0ll &&
				   FileSize.QuadPart <= MAX_ROLLBACK_DOCUMENT_BYTES;

	if (bRead)
	{
		Text.resize(static_cast<size_t>(FileSize.QuadPart));
		size_t iOffset = 0u;

		while (iOffset < Text.size())
		{
			const DWORD iChunk = static_cast<DWORD>(
				(std::min)(Text.size() - iOffset, static_cast<size_t>((numeric_limits<DWORD>::max)())));
			DWORD iRead = 0u;

			if (FALSE == ReadFile(hFile, Text.data() + iOffset, iChunk, &iRead, nullptr) || 0u == iRead)
			{
				bRead = false;
				break;
			}

			iOffset += iRead;
		}
	}

	Client::EFFECT_DOCUMENT_DESC Current;
	string Error;
	const bool_t bExact = bRead && Client::CEffectDocumentCodec::Parse(Text, Current, Error) &&
						  Client::CEffectDocumentCodec::Serialize(Current) == strExpectedCanonical;

	// 판단 1. 열어 둔 동일 파일에서 바이트를 끝까지 읽어 현재 정규 내용과 비교한다. 비교 실패 시 삭제 표시를 하지 않아 다른 편집자가 바꾼 파일을 보존한다.
	if (!bExact)
	{
		CloseHandle(hFile);
		strOutStatus = Error.empty() ? "The Effect document changed before exact deletion and was preserved."
									 : ("The Effect document could not be verified for exact deletion: " + Error);
		return false;
	}

	FILE_DISPOSITION_INFO Disposition{};
	Disposition.DeleteFile = TRUE;

	const bool_t bMarked =
		FALSE != SetFileInformationByHandle(hFile, FileDispositionInfo, &Disposition, sizeof(Disposition));

	CloseHandle(hFile);
	strOutStatus = bMarked ? "The Effect document was deleted after exact canonical verification."
						   : "The Effect document could not be marked for exact deletion and was preserved.";

	return bMarked;
}

// INVALID_HANDLE_VALUE 값이 hFile와 같은 경우 false를 반환한다. CreateFileW에 Path.c_str(), GENERIC_READ, FILE_SHARE_READ를 인자로 전달한다.
bool_t Read_TransactionRawBytes(const std::filesystem::path& Path, string& OutBytes, string& strOutStatus)
{
	OutBytes.clear();

	const HANDLE hFile = CreateFileW(
		Path.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (INVALID_HANDLE_VALUE == hFile)
	{
		strOutStatus = "Transaction source could not be opened.";
		return false;
	}

	LARGE_INTEGER FileSize{};

	// 판단 1. 파일 크기의 유효성과 상한을 확인한 뒤 남은 길이만큼 나누어 읽는다. 짧게 읽힌 건을 정상적인 트랜잭션 사본으로 취급하지 않는다.
	if (FALSE == GetFileSizeEx(hFile, &FileSize) || FileSize.QuadPart <= 0ll ||
		static_cast<uint64_t>(FileSize.QuadPart) > MAX_EFFECT_TOOL_TRANSACTION_BYTES)
	{
		CloseHandle(hFile);
		strOutStatus = "Transaction source is empty or exceeds 16 MiB.";
		return false;
	}

	OutBytes.resize(static_cast<size_t>(FileSize.QuadPart));
	size_t iOffset = 0u;

	while (iOffset < OutBytes.size())
	{
		const DWORD iRequest = static_cast<DWORD>(
			(std::min)(OutBytes.size() - iOffset, static_cast<size_t>((numeric_limits<DWORD>::max)())));
		DWORD iRead = 0u;

		if (FALSE == ReadFile(hFile, OutBytes.data() + iOffset, iRequest, &iRead, nullptr) || 0u == iRead)
		{
			CloseHandle(hFile);
			OutBytes.clear();
			strOutStatus = "Transaction source read was incomplete.";
			return false;
		}

		iOffset += iRead;
	}

	CloseHandle(hFile);
	strOutStatus.clear();

	return true;
}

// 목적지 파일명에 작업 역할·단조 시계 시각·원자 증가 번호를 붙여 동시에 진행되는 저장 트랜잭션의 임시 경로를 구분한다.
std::filesystem::path Make_TransactionTemporaryPath(const std::filesystem::path& Destination, const wchar_t* pRole)
{
	static std::atomic_uint64_t Counter = 0u;

	return Destination.wstring() + L"." + pRole + L"." +
		   std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()) + L"." +
		   std::to_wstring(Counter.fetch_add(1u, std::memory_order_relaxed));
}

// 변경 내용을 Temporary 임시 파일에 쓴 뒤 Path 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t Write_TransactionRawBytesAtomicIfUnchanged(
	const std::filesystem::path& Path,
	const string_view Replacement,
	const string_view ExpectedCurrent,
	string& strOutStatus)
{
	string Observed;

	// 판단 1. Make_TransactionTemporaryPath도 Path를 사용하므로 먼저 Read_TransactionRawBytes의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Read_TransactionRawBytes(Path, Observed, strOutStatus) || Observed != ExpectedCurrent)
	{
		strOutStatus = "Transaction source changed before save; Reload Source first.";
		return false;
	}

	const std::filesystem::path Temporary = Make_TransactionTemporaryPath(Path, L"tmp");
	const HANDLE hFile =
		CreateFileW(Temporary.c_str(), GENERIC_WRITE, 0u, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (INVALID_HANDLE_VALUE == hFile)
	{
		strOutStatus = "Transaction temporary file could not be created.";
		return false;
	}

	size_t iOffset = 0u;
	bool_t bWrote = true;

	while (iOffset < Replacement.size())
	{
		const DWORD iRequest = static_cast<DWORD>(
			(std::min)(Replacement.size() - iOffset, static_cast<size_t>((numeric_limits<DWORD>::max)())));
		DWORD iWritten = 0u;

		if (FALSE == WriteFile(hFile, Replacement.data() + iOffset, iRequest, &iWritten, nullptr) || 0u == iWritten)
		{
			bWrote = false;
			break;
		}

		iOffset += iWritten;
	}

	const bool_t bFlushed = bWrote && FALSE != FlushFileBuffers(hFile);

	CloseHandle(hFile);

	if (!bFlushed)
	{
		DeleteFileW(Temporary.c_str());
		strOutStatus = "Transaction temporary write/flush failed.";
		return false;
	}

	Observed.clear();

	if (!Read_TransactionRawBytes(Path, Observed, strOutStatus) || Observed != ExpectedCurrent)
	{
		DeleteFileW(Temporary.c_str());
		strOutStatus = "Transaction source changed during save; temporary data was discarded.";
		return false;
	}

	if (FALSE == MoveFileExW(Temporary.c_str(), Path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		DeleteFileW(Temporary.c_str());
		strOutStatus = "Transaction write-through replace failed.";
		return false;
	}

	strOutStatus = "Transaction source replaced by exact-byte two-pass CAS.";

	return true;
}

bool_t Create_TransactionRawBytesDurableIfAbsent(
	const std::filesystem::path& Path, const string_view Contents, string& strOutStatus)
{
	if (Path.empty() || Contents.empty())
	{
		strOutStatus = "Transaction create requires a path and non-empty contents.";
		return false;
	}

	const std::filesystem::path Temporary = Make_TransactionTemporaryPath(Path, L"create");
	const HANDLE hFile =
		CreateFileW(Temporary.c_str(), GENERIC_WRITE, 0u, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (INVALID_HANDLE_VALUE == hFile)
	{
		strOutStatus = "Transaction create temporary file could not be created.";
		return false;
	}

	size_t iOffset = 0u;
	bool_t bWrote = true;

	while (iOffset < Contents.size())
	{
		const DWORD iRequest = static_cast<DWORD>(
			(std::min)(Contents.size() - iOffset, static_cast<size_t>((numeric_limits<DWORD>::max)())));
		DWORD iWritten = 0u;

		if (FALSE == WriteFile(hFile, Contents.data() + iOffset, iRequest, &iWritten, nullptr) || 0u == iWritten)
		{
			bWrote = false;
			break;
		}

		iOffset += iWritten;
	}

	const bool_t bFlushed = bWrote && FALSE != FlushFileBuffers(hFile);

	CloseHandle(hFile);

	if (!bFlushed)
	{
		DeleteFileW(Temporary.c_str());
		strOutStatus = "Transaction create temporary write/flush failed.";
		return false;
	}

	/* No REPLACE flag: a concurrent creator wins and its bytes are preserved.
		   WRITE_THROUGH makes the new source as durable as the two replacement
		   documents before the transaction advances to their promotion. */
	// 판단 1. Temporary에 준비한 파일을 Path 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
	if (FALSE == MoveFileExW(Temporary.c_str(), Path.c_str(), MOVEFILE_WRITE_THROUGH))
	{
		const DWORD iError = GetLastError();

		DeleteFileW(Temporary.c_str());
		strOutStatus = ERROR_ALREADY_EXISTS == iError || ERROR_FILE_EXISTS == iError
						   ? "Transaction create collided with an existing destination."
						   : "Transaction create write-through promotion failed.";
		return false;
	}

	strOutStatus = "Transaction source created by flushed write-through promotion.";

	return true;
}

// INVALID_HANDLE_VALUE 값이 hFile와 같은 경우 false를 반환한다. CreateFileW에 Path.c_str(), FILE_SHARE_READ, nullptr를 인자로 전달한다.
bool_t Remove_TransactionFileIfExactRaw(
	const std::filesystem::path& Path, const string_view ExpectedRaw, string& strOutStatus)
{
	const HANDLE hFile = CreateFileW(
		Path.c_str(),
		GENERIC_READ | DELETE,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (INVALID_HANDLE_VALUE == hFile)
	{
		strOutStatus = "Transaction-created file could not be locked for rollback.";
		return false;
	}

	LARGE_INTEGER FileSize{};
	string Observed;
	bool_t bExact = FALSE != GetFileSizeEx(hFile, &FileSize) && FileSize.QuadPart >= 0ll &&
					static_cast<uint64_t>(FileSize.QuadPart) <= MAX_EFFECT_TOOL_TRANSACTION_BYTES &&
					static_cast<uint64_t>(FileSize.QuadPart) == ExpectedRaw.size();

	if (bExact)
	{
		Observed.resize(static_cast<size_t>(FileSize.QuadPart));
		size_t iOffset = 0u;

		while (iOffset < Observed.size())
		{
			const DWORD iRequest = static_cast<DWORD>(
				(std::min)(Observed.size() - iOffset, static_cast<size_t>((numeric_limits<DWORD>::max)())));
			DWORD iRead = 0u;

			if (FALSE == ReadFile(hFile, Observed.data() + iOffset, iRequest, &iRead, nullptr) || 0u == iRead)
			{
				bExact = false;
				break;
			}

			iOffset += iRead;
		}

		bExact = bExact && Observed == ExpectedRaw;
	}

	// 판단 1. 삭제 대상으로 열었던 파일의 현재 원시 바이트가 복구용 사본과 동일해야 삭제 표시를 한다. 생성 뒤 사용자나 다른 저장 작업이 바꾼 파일을 남긴다.
	if (!bExact)
	{
		CloseHandle(hFile);
		strOutStatus = "Transaction-created file changed before rollback and was preserved.";
		return false;
	}

	FILE_DISPOSITION_INFO Disposition{};
	Disposition.DeleteFile = TRUE;

	const bool_t bMarked =
		FALSE != SetFileInformationByHandle(hFile, FileDispositionInfo, &Disposition, sizeof(Disposition));

	CloseHandle(hFile);
	strOutStatus = bMarked ? "Transaction-created file was removed by exact-byte CAS."
						   : "Transaction-created file could not be marked for rollback.";

	return bMarked;
}

// OutPreviousRaw를 JSON 값 Root으로 해석한다. 해석 오류는 Error에 전달한다.
bool_t Build_EffectCatalogWithDirectAuthoredRow(
	const string& strEffectAssetId,
	string& OutPreviousRaw,
	string& OutCandidateRaw,
	std::filesystem::path& OutCatalogPath,
	string& strOutStatus)
{
	OutCatalogPath = Client::CProjectDataRoot::Resolve(std::filesystem::path(L"Effects") / L"EffectCatalog.json");

	// 판단 1. Client::CDataJson::Parse도 OutPreviousRaw를 사용하므로 먼저 Read_TransactionRawBytes의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (OutCatalogPath.empty() || !Read_TransactionRawBytes(OutCatalogPath, OutPreviousRaw, strOutStatus))
	{
		return false;
	}

	Client::DATA_JSON_VALUE Root;
	Client::DATA_JSON_PARSE_LIMITS Limits;
	Limits.iMaximumBytes = MAX_EFFECT_TOOL_TRANSACTION_BYTES;
	Limits.iMaximumDepth = 16u;
	Limits.iMaximumValues = 100'000u;
	string Error;

	if (!Client::CDataJson::Parse(OutPreviousRaw, Root, Error, Limits))
	{
		strOutStatus = "EffectCatalog root is not canonical: " + Error;
		return false;
	}

	const auto* pEffects = Client::EffectCatalogSource::CEffectCatalogParser::Read_Entries(Root, true);

	// 판단 2. pEffects의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!pEffects || pEffects->Get_Array().empty())
	{
		strOutStatus = "EffectCatalog version/effects array is invalid.";
		return false;
	}

	vector<string> EffectIds;
	EffectIds.reserve(pEffects->Get_Array().size());

	// 판단 3. EffectIds에 넣을 값은 pEffects->Get_Array()의 각 항목에서 가져온다.
	for (const Client::DATA_JSON_VALUE& Row : pEffects->Get_Array())
	{
		const Client::DATA_JSON_VALUE* pId = Row.Find("effectAssetId");

		// 판단 3-1. pId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!Row.Is_Object() || nullptr == pId || !pId->Is_String() || pId->Get_String().empty())
		{
			strOutStatus = "EffectCatalog contains a row without a stable Effect identity.";
			return false;
		}

		EffectIds.push_back(pId->Get_String());
	}

	set<string, std::less<>> UniqueEffectIds(EffectIds.begin(), EffectIds.end());

	if (UniqueEffectIds.size() != EffectIds.size())
	{
		strOutStatus = "EffectCatalog contains duplicate Effect identities.";
		return false;
	}

	if (UniqueEffectIds.contains(strEffectAssetId))
	{
		strOutStatus = "EffectCatalog already contains the requested Effect ID.";
		return false;
	}

	const string NewLine = string::npos != OutPreviousRaw.find("\r\n") ? "\r\n" : "\n";
	const string EscapedId = Client::CDataJson::Escape(strEffectAssetId);
	const string RowBody = "    {" + NewLine + "      \"effectAssetId\": \"" + EscapedId + "\"," + NewLine +
						   "      \"payloadKind\": \"DIRECT_AUTHORED_DOCUMENT\"," + NewLine +
						   "      \"authoringPath\": \"Effects/Authored/" + EscapedId + ".effect.json\"" + NewLine +
						   "    }";

	OutCandidateRaw = OutPreviousRaw;

	const size_t iArrayClose = OutCandidateRaw.rfind(NewLine + "  ]");

	if (string::npos == iArrayClose)
	{
		strOutStatus = "EffectCatalog effects array close was not found.";
		return false;
	}

	const size_t iLastToken = OutCandidateRaw.find_last_not_of(" \t\r\n", iArrayClose);

	if (string::npos == iLastToken || OutCandidateRaw[iLastToken] != '}')
	{
		strOutStatus = "EffectCatalog last row is not safe for exact insertion.";
		return false;
	}

	OutCandidateRaw.insert(iLastToken + 1u, "," + NewLine + RowBody);
	Client::DATA_JSON_VALUE CandidateRoot;

	if (!Client::CDataJson::Parse(OutCandidateRaw, CandidateRoot, Error, Limits))
	{
		strOutStatus = "EffectCatalog candidate serialization is invalid: " + Error;
		return false;
	}

	strOutStatus.clear();

	return true;
}

// Path 경로를 바이너리 스트림 Input으로 열어 읽는다. 읽은 데이터를 OutText에 기록한다. Buffer의 str 결과를 OutText에 기록한다.
bool Read_TextFile(const std::filesystem::path& Path, string& OutText, string& OutStatus)
{
	OutText.clear();
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		OutStatus = "Could not open presentation document: " + Path.string();
		return false;
	}

	ostringstream Buffer;
	Buffer << Input.rdbuf();

	if (!Input.good() && !Input.eof())
	{
		OutStatus = "Could not read presentation document: " + Path.string();
		return false;
	}

	OutText = Buffer.str();

	return true;
}

// Read_TextFile(SourceDocumentPath, SourceBytes, strOutStatus) 검사를 통과하지 못한 경우 false를 반환한다. 입력 SourceDocumentPath와 SourceBytes, strOutStatus를 Read_TextFile에 전달한다.
bool Validate_RegistryBoundTestSourceFreshness(
	const std::filesystem::path& SourceDocumentPath, const string_view strExpectedRawSha256, string& strOutStatus)
{
	error_code FileError;
	const std::uintmax_t iFileSize = std::filesystem::file_size(SourceDocumentPath, FileError);

	if (SourceDocumentPath.empty() || strExpectedRawSha256.size() != 64u || FileError || 0u == iFileSize ||
		iFileSize > 64u * 1024u * 1024u)
	{
		strOutStatus = "Registry-bound test source is missing, empty, or exceeds 64 MiB.";
		return false;
	}

	string SourceBytes;

	if (!Read_TextFile(SourceDocumentPath, SourceBytes, strOutStatus))
	{
		return false;
	}

	const string ActualSha256 = Client::CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(SourceBytes);

	// 판단 1. 실제 원본 바이트의 SHA-256을 요청 당시 해시와 대조한다. 소스가 바뀌었으면 예전 바인딩 근거로 시험 결과를 만들지 않는다.
	if (ActualSha256 != strExpectedRawSha256)
	{
		strOutStatus =
			"Registry-bound test source changed after its catalog pin. Refresh the index only after sourceDocumentRawSha256 is deliberately updated.";
		return false;
	}

	strOutStatus.clear();

	return true;
}

NS_END
