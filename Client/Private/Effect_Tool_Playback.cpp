#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "Effect_AuthoringDocument.h"
#include "Network/PacketType.h"
#include "Logic_Artist.h"
#include "Logic_GunSlinger.h"
#include "Logic_LanceMaster.h"
#include "Logic_Slayer.h"
#include "Logic_Warlord.h"
#include "Logic_GuardianKnight.h"
#include "Effect_ManualParticleAuthoring.h"
#include "ActionPresentationTimeline.h"
#include "Loading_CharacterSkillBinding.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "Loading_BossValtanEffectBinding.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_DocumentRenderer.h"
#include "ValtanPatternEffectCueDocument.h"
#include "Effect_Object.h"
#include "Effect_Playback.h"
#include "Effect_Presentation.h"
#include "Effect_VisualProgramCorpus.h"
#include "GameInstance.h"
#include "Logic_DimensionMaster.h"
#include "MapEffectPlayer.h"
#include "Model.h"
#include "Transform.h"
#include "CharacterPreviewPanel.h"
#include "EffectAuthoringSequencer.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

// 콤보 미리보기 전의 직업 필터와 화면 효과·방향 표본을 보관한다. 미리보기가 끝나면 같은 편집 문맥으로 돌아가는 데 쓴다.
struct CEffect_Tool::COMBO_PREVIEW_FIELDS final
{
	CHARACTER_CLASS_ID ePreviousAllEffectsClass;
	EFFECT_PREVIEW_FILTER ePreviousPreviewFilter;
	const string& strPreviousAuthoringDomainId;
	bool_t bPreviousScreenPostEnabled;
	const string& strPreviousIsolationElement;
	const string& strPreviousIsolationGroup;
	const float4x4_t& PreviousProductCueSnapshotRoot;
	bool_t bPreviousProductCueSnapshotCaptured;
	f32_t fPreviousProductCueActionFacingYawDegrees;
	bool_t bPreviousProductCueActionFacingCaptured;
};

// 버퍼링한 콤보를 재생하기 전의 재구성 상태·필터·시각을 한 묶음으로 기억한다. 임시 재생 종료 후 서로 다른 시점의 값을 섞어 복원하지 않게 한다.
struct CEffect_Tool::BUFFERED_COMBO_RESTORE final
{
	const string& strPreviousTargetAsset;
	const optional<EFFECT_PRODUCT_PREVIEW>& PreviousProductPreview;
	const optional<VALTAN_PRODUCT_PREVIEW>& PreviousValtanProductPreview;
	const optional<EFFECT_DOCUMENT_DESC>& PreviousSourcePreviewDocument;
	bool_t bPreviousReconstructedSourceRuntimeActive;
	CHARACTER_CLASS_ID ePreviousAllEffectsClass;
	const string& strPreviousAuthoringDomainId;
	EFFECT_PREVIEW_FILTER ePreviousPreviewFilter;
	bool_t bPreviousScreenPostEnabled;
	const string& strPreviousIsolationElement;
	const string& strPreviousIsolationGroup;
	bool_t bPreviousPreviewObjectAvailable;
	const EFFECT_PREVIEW_SUBMISSION_ISOLATION& PreviousPreviewSubmissionIsolation;
	f32_t fPreviousPreviewTimeSeconds;
	f32_t fPreviousPreviewDurationSeconds;
	uint32_t iPreviousValtanWorldOwnerStageDurationMs;
	bool_t bPreviousPreviewPlaying;
	bool_t bPreviousPreviewVisibleRequested;
	const float4x4_t& PreviousProductCueSnapshotRoot;
	bool_t bPreviousProductCueSnapshotCaptured;
	f32_t fPreviousProductCueActionFacingYawDegrees;
	bool_t bPreviousProductCueActionFacingCaptured;
	bool_t bPreviousBufferedComboTestActive;
	CHARACTER_CLASS_ID ePreviousBufferedComboTestClass;
	LostArk::Shared::SKILL_ID iPreviousBufferedComboTestSkillId;
	f32_t fPreviousBufferedComboTestDurationSeconds;
	f32_t fPreviousBufferedComboTestOccurrenceOffsetSeconds;
};

// 직업마다 같은 숫자의 스킬 ID가 존재할 수 있어 두 필드를 함께 비교한다.
static auto Find_PreviewSkill(
	const vector<PLAYER_SKILL_DEFINITION>& Skills, CHARACTER_CLASS_ID eCharacterClass, uint32_t iSkillId)
{
	// 판단 1. 조건을 만족한 시점의 반환값은 Skill이다. 끝까지 순회한 뒤의 반환값은 Skills.end()이다.
	for (auto Skill = Skills.begin(); Skill != Skills.end(); ++Skill)
	{
		if (Skill->eCharacterClass == eCharacterClass && Skill->iSkillId == iSkillId)
		{
			return Skill;
		}
	}

	return Skills.end();
}

// m_pWorldPreviewObject.lock()가 유효한 경우 true를 반환한다.
bool_t CEffect_Tool::Ensure_WorldPreviewObject()
{
	// 판단 1. 이전 미리보기 객체가 살아 있으면 재사용한다. 새로 필요한 경우 정적 레이어에 원형을 추가하고 실제 이펙트 타입을 확인해야 참조를 보관한다.
	if (nullptr != m_pWorldPreviewObject.lock())
	{
		return true;
	}

	const uint32_t iLevel = CGameInstance::Get().Get_CurrentLevelID();

	CEffectObject::EFFECT_OBJECT_DESC Desc{};
	Desc.pDocument = nullptr;
	Desc.RootWorld = m_PreviewWorldRoot;
	Desc.bAutoPlay = false;
	shared_ptr<CGameObject> pGameObject;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(LEVEL::STATIC),
				L"Prototype_GameObject_EffectObject",
				iLevel,
				PREVIEW_LAYER,
				&Desc,
				&pGameObject)))
	{
		m_Preview.strStatus = "EffectObject prototype is not registered for world preview.";
		return false;
	}

	const shared_ptr<CEffectObject> pEffect = dynamic_pointer_cast<CEffectObject>(pGameObject);

	if (nullptr == pEffect)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevel, PREVIEW_LAYER, pGameObject);
		m_Preview.strStatus = "World preview clone returned the wrong type.";
		return false;
	}

	m_pWorldPreviewObject = pEffect;
	m_iWorldPreviewLevel = iLevel;

	return true;
}

// m_ActiveDocument가 설정된 경우 Stage_WorldPreview(*m_ActiveDocument)를 반환한다. 그 밖에는 false를 반환한다.
bool_t CEffect_Tool::Stage_WorldPreview()
{
	if (m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value())
	{
		return Stage_WorldPreview(*m_SourcePreviewDocument, true);
	}

	return m_ActiveDocument.has_value() ? Stage_WorldPreview(*m_ActiveDocument) : false;
}

// Document, false를 Stage_WorldPreview에 전달해 얻은 결과를 반환한다.
bool_t CEffect_Tool::Stage_WorldPreview(const EFFECT_DOCUMENT_DESC& Document)
{
	return Stage_WorldPreview(Document, false);
}

// 직접 호출 위치 · CEffect_Tool::Try_CreateMeshEffect(Effect_Tool_Editing.cpp), CEffect_Tool::Try_SelectProductCue(Effect_Tool_Editing.cpp), CEffect_Tool::Try_CreateArtistFUnifiedDraft(Effect_Tool_OccurrenceAuthoring.cpp).
bool_t CEffect_Tool::Stage_WorldPreview(
	const EFFECT_DOCUMENT_DESC& Document, const bool_t bAllowReadOnlySourceProjection)
{
	if (Has_ClassMovieContext())
	{
		return Stage_ClassMovieEffect(Document);
	}

	// 재생 중인 다른 문서의 Sequencer가 이 문서의 World preview 갱신을 삼키지 않게 한다.
	if (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_Active() &&
		m_Sequencer.pSequencer->Uses_Resource({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Document.strEffectAssetId}))
	{
		// CEffect_Tool::Stage_WorldPreview의 scope에서 slot, previous를 함께 보관한다.
		struct CANDIDATE_SCOPE
		{
			const EFFECT_DOCUMENT_DESC*& slot;
			const EFFECT_DOCUMENT_DESC* previous;
			// 임시 후보를 쓰던 범위가 끝나면 슬롯에 원래 있던 후보를 복구한다.
			~CANDIDATE_SCOPE()
			{
				slot = previous;
			}
		} scope{m_pAuthoringRefreshDocument, m_pAuthoringRefreshDocument};

		m_pAuthoringRefreshDocument = &Document;

		const EFFECT_RESOURCE_KEY key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Document.strEffectAssetId};
		vector<string> availableElementIds;
		availableElementIds.reserve(Document.Elements.size());

		// 판단 1. availableElementIds에 넣을 값은 Document.Elements의 각 항목에서 가져온다.
		for (const auto& element : Document.Elements)
		{
			availableElementIds.push_back(element.strElementId);
		}

		const bool refreshed = m_Sequencer.pSequencer->Refresh_Effects(&key, &availableElementIds);

		m_Preview.strStatus = m_Sequencer.pSequencer->Status();
		return refreshed;
	}

	if (m_ValtanCombatObjectIndependentPreview.has_value())
	{
		m_Preview.strStatus =
			"Direct single-root EffectObject preview is suppressed while the Product combat-object lifecycle owns four world roots.";
		return false;
	}

	string FreshnessStatus;

	if (!Validate_ActiveRegistryBoundTestFreshness(FreshnessStatus))
	{
		/* Every preview entry point converges here, including the direct
		   Particle System and selected-Element test buttons.  Once an
		   authoring-registry row or its pinned Product source changes, no
		   derivative of the previously opened test document may stage. */
		Release_WorldPreview(true);
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.strStatus =
			"Preview staging rejected: registry-bound test source freshness failed. " + FreshnessStatus;
		return false;
	}

	vector<string> drawElementIds;
	const EFFECT_DOCUMENT_DESC PreviewDocument = Build_PreviewDocument(Document, &drawElementIds);
	const bool_t bOwnerYawAttachment = Has_RequiredSourceFollowAttachments(PreviewDocument);

	if (bOwnerYawAttachment)
	{
		unordered_map<string, float4x4_t> PreflightAnchors;
		string PreflightError;

		if (!Resolve_ToolSourceAnchorWorlds(
				PreviewDocument,
				m_ValtanProductPreview.has_value() ? &m_ValtanProductPreview->Cue : nullptr,
				PreflightAnchors,
				PreflightError) ||
			(!m_SynchronizedAnimationClips.empty() && !Seek_WorldPreviewWithSourceAnchorHistory(
														  nullptr,
														  PreviewDocument,
														  Resolve_EffectSampleTime(m_Preview.fTimeSeconds),
														  PreflightError,
														  true)))
		{
			m_Preview.strStatus = "Hand attachment preflight failed; previous preview preserved: " + PreflightError;
			return false;
		}
	}

	if (!Ensure_WorldPreviewObject())
	{
		return false;
	}

	shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();
	string Error;
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pCatalogProjection =
		CEffectCatalog::Find_VisualProjection(PreviewDocument.strEffectAssetId);
	const bool_t bReadOnlySourcePreview =
		bAllowReadOnlySourceProjection && m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value() &&
		Document.strEffectAssetId == m_SourcePreviewDocument->strEffectAssetId &&
		CEffectDocumentCodec::Serialize(Document) == CEffectDocumentCodec::Serialize(*m_SourcePreviewDocument);

	if (bAllowReadOnlySourceProjection && !bReadOnlySourcePreview)
	{
		m_Preview.strStatus = "Read-only source preview identity changed before staging.";
		return false;
	}

	const bool_t bExactVisualProjection = nullptr != pCatalogProjection && bReadOnlySourcePreview &&
										  m_Preview.eFilter == EFFECT_PREVIEW_FILTER::COMPLETE &&
										  CEffectDocumentCodec::Serialize(PreviewDocument) ==
											  CEffectDocumentCodec::Serialize(pCatalogProjection->Get_Document());
	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pVisualPrepared;
	const bool_t bVisualPrepared = !bExactVisualProjection || CEffectDocumentRenderer::Prepare_VisualProgramDocument(
																  m_pDevice,
																  m_pContext,
																  pCatalogProjection,
																  pVisualPrepared,
																  Error);
	bool_t bStaged = nullptr != pObject && bVisualPrepared &&
					 (bExactVisualProjection
						  ? pObject->Stage_PrevalidatedVisualProgramDocument(pCatalogProjection, pVisualPrepared, Error)
						  : pObject->Stage_Document(PreviewDocument, Error));

	if (!bStaged)
	{
		m_Preview.strStatus = "Document is editable but not drawable yet: " + Error;
		return false;
	}

	if (!drawElementIds.empty() && !pObject->Set_SubmissionElementSet(std::move(drawElementIds), Error))
	{
		m_Preview.strStatus = "Selected Element visibility rejected: " + Error;
		return false;
	}

	// Follow/seek must consume exactly the filtered, draft-applied document
	// that was staged, rather than anchors belonging to excluded siblings.
	m_WorldPreviewDocument = PreviewDocument;
	m_Preview.bSkipNextWorldPreviewDelta = true;
	m_pVisualPreviewProjection = bExactVisualProjection ? pCatalogProjection : nullptr;
	m_bReconstructedDiagnosticActive = false;
	m_bReconstructedSourceRuntimeActive = false;
	Reset_ReconstructedSourceRuntimeTimeline();
	pObject->Set_Playing(false);

	const f32_t fEffectSampleSeconds = Resolve_EffectSampleTime(m_Preview.fTimeSeconds);
	string HistoryError;
	const bool_t bHistorySampled =
		m_bValtanBossPatternTransformHistoryRequired
			? Seek_ValtanBossPatternTransformHistory(pObject, fEffectSampleSeconds, HistoryError)
			: Seek_WorldPreviewWithSourceAnchorHistory(pObject, PreviewDocument, fEffectSampleSeconds, HistoryError);

	if (m_bValtanBossPatternTransformHistoryRequired && !bHistorySampled)
	{
		pObject->Set_Visible(false);
		m_Preview.strStatus = "Valtan 420633 exact source-anchor preview failed closed: " + HistoryError;
		return false;
	}

	if (!bHistorySampled)
	{
		pObject->Set_SampleTime(fEffectSampleSeconds);
	}

	switch (m_Preview.eFilter)
	{
	case EFFECT_PREVIEW_FILTER::COMPLETE:
		m_Preview.strStatus = "Complete Effect preview committed from the active Document.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_PARTICLE_SYSTEM:
		m_Preview.strStatus = "All Particle subtypes preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_STANDALONE_MESHES:
		m_Preview.strStatus = "Standalone Mesh-only preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_MESH_EMITTERS:
		m_Preview.strStatus = "Mesh Particle-only preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_STANDALONE_SPRITES:
		m_Preview.strStatus = "Standalone Sprite-only preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_SPRITE_EMITTERS:
		m_Preview.strStatus = "Sprite Particle-only preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_SELECTED:
		m_Preview.strStatus = "Selected Element Solo preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUE:
		m_Preview.strStatus = "Selected Model / Summon Solo preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUES:
		m_Preview.strStatus = "Model / Summon Family preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_AUTHORING_FAMILY:
		m_Preview.strStatus = "Selected authoring Family preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::MUTE_SELECTED:
		m_Preview.strStatus = "Selected Element Mute preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP:
		m_Preview.strStatus = "Selected Element Group Solo preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP:
		m_Preview.strStatus = "Selected Element Group Mute preview committed.";
		break;
	case EFFECT_PREVIEW_FILTER::END:
	default:
		m_Preview.strStatus = "Effect preview committed.";
		break;
	}

	if (!HistoryError.empty())
	{
		m_Preview.strStatus += " Source-anchor history used current-pose fallback: " + HistoryError;
	}

	return true;
}

void CEffect_Tool::Preserve_PreviewDependencies(
	EFFECT_DOCUMENT_DESC& Preview, const EFFECT_DOCUMENT_DESC& Document, vector<string>*& drawElementIds) const
{
	vector<string> selectedIds;

	// 판단 1. selectedIds에 넣을 값은 Preview.Elements의 각 항목에서 가져온다.
	for (const auto& element : Preview.Elements)
	{
		selectedIds.push_back(element.strElementId);
	}

	EFFECT_DOCUMENT_DESC selected;
	string error;

	if (!selectedIds.empty() && Build_ElementsPreviewDocument(Document, selectedIds, selected, error))
	{
		Preview = std::move(selected);
	}

	if (drawElementIds)
	{
		*drawElementIds = std::move(selectedIds);
	}
}

// 원본은 그대로 두고 Solo에서 그릴 요소와 시뮬레이션에 필요한 의존 요소를 구분한다.
Client::EFFECT_DOCUMENT_DESC CEffect_Tool::Build_PreviewDocument(
	const EFFECT_DOCUMENT_DESC& Document, vector<string>* drawElementIds) const
{
	EFFECT_DOCUMENT_DESC Preview = Document;

	if (drawElementIds)
	{
		drawElementIds->clear();
	}

	if (!m_Preview.bPreviewScreenPostEnabled)
	{
		const auto removed =
			ranges::remove(Preview.Elements, EFFECT_ELEMENT_KIND::SCREEN_POST, &EFFECT_ELEMENT_DESC::eKind);

		Preview.Elements.erase(removed.begin(), removed.end());
	}

	using FILTER = EFFECT_PREVIEW_FILTER;
	const FILTER filter = m_Preview.eFilter;

	// 판단 1. FILTER::COMPLETE 상태에서는 호출자에게 Preview를 반환한다.
	if (filter == FILTER::COMPLETE)
	{
		return Preview;
	}

	if (filter == FILTER::SOLO_MODEL_CUE || filter == FILTER::SOLO_MODEL_CUES)
	{
		for (auto& Element : Preview.Elements)
		{
			Element.bVisible = false;
		}

		if (filter == FILTER::SOLO_MODEL_CUE)
		{
			for (auto& Cue : Preview.ModelCues)
			{
				Cue.bVisible = Cue.bVisible && Cue.strCueId == m_Preview.strPreviewIsolationModelCueId;
			}
		}

		return Preview;
	}

	const auto& groupId = m_Preview.strPreviewIsolationGroupId;
	const auto& elementId = m_Preview.strPreviewIsolationElementId;
	const auto& selection = m_Preview.PreviewIsolationElementIds;
	const bool_t groupFilter = filter == FILTER::SOLO_SELECTED_GROUP || filter == FILTER::MUTE_SELECTED_GROUP;
	const bool_t elementFilter =
		filter == FILTER::SOLO_SELECTED || filter == FILTER::MUTE_SELECTED || filter == FILTER::END;
	const bool_t solo = filter == FILTER::SOLO_SELECTED || filter == FILTER::SOLO_SELECTED_GROUP;

	if (groupFilter && groupId.empty() && selection.empty())
	{
		return Preview;
	}

	if (elementFilter && elementId.empty())
	{
		return Preview;
	}

	// 판단 2. 직접 고른 여러 요소는 ID 목록을 그대로 유지한다. 삭제된 대상을 Solo로 요청하면 전체를 노출하지 않는다.
	if (filter == FILTER::SOLO_SELECTED_GROUP && groupId.empty())
	{
		EFFECT_DOCUMENT_DESC Selected;
		string Error;

		if (Build_ElementsPreviewDocument(Preview, selection, Selected, Error))
		{
			if (drawElementIds)
			{
				*drawElementIds = selection;
			}

			return Selected;
		}

		Preview.Elements.clear();
		Preview.ModelCues.clear();
		Preview.OwnerControls.clear();
		return Preview;
	}

	auto output = Preview.Elements.begin();

	for (auto iter = Preview.Elements.begin(); iter != Preview.Elements.end(); ++iter)
	{
		const auto& Element = *iter;
		bool_t kept = false;

		switch (filter)
		{
		case FILTER::SOLO_AUTHORING_FAMILY:
			kept = Resolve_AuthoringFamily(Element) == m_Preview.ePreviewIsolationAuthoringFamily;
			break;
		case FILTER::SOLO_PARTICLE_SYSTEM:
			kept = Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE;
			break;
		case FILTER::SOLO_STANDALONE_MESHES:
			kept = Element.eKind == EFFECT_ELEMENT_KIND::MESH;
			break;
		case FILTER::SOLO_STANDALONE_SPRITES:
			kept = Element.eKind == EFFECT_ELEMENT_KIND::SPRITE;
			break;
		case FILTER::SOLO_MESH_EMITTERS:
		case FILTER::SOLO_SPRITE_EMITTERS:
		{
			const auto required =
				filter == FILTER::SOLO_MESH_EMITTERS ? CASCADE_RENDERER_KIND::MESH : CASCADE_RENDERER_KIND::SPRITE;

			kept = Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && Resolve_CascadeRendererKind(Element) == required;
			break;
		}
		case FILTER::SOLO_SELECTED_GROUP:
		case FILTER::MUTE_SELECTED_GROUP:
		{
			const bool_t selected = groupId.empty() ? ranges::find(selection, Element.strElementId) != selection.end()
													: Element.strGroupId == groupId;

			kept = solo == selected;
			break;
		}
		default:
			kept = solo == (Element.strElementId == elementId);
			break;
		}

		if (!kept)
		{
			continue;
		}

		if (output != iter)
		{
			*output = std::move(*iter);
		}

		++output;
	}

	Preview.Elements.erase(output, Preview.Elements.end());

	if (solo && Preview.Elements.empty())
	{
		Preview.ModelCues.clear();
		Preview.OwnerControls.clear();
		return Preview;
	}

	if (solo || (!elementFilter && !groupFilter))
	{
		Preserve_PreviewDependencies(Preview, Document, drawElementIds);
	}

	return Preview;
}

static bool Is_DisabledModuleFlag(const EFFECT_SOURCE_LITERAL_DESC& literal)
{
	return literal.strPropertyPath == "benabled" && literal.eKind == EFFECT_SOURCE_LITERAL_KIND::BOOLEAN &&
		   !literal.bBoolean;
}

void CEffect_Tool::Include_PreviewDependency(
	set<string, std::less<>>& included, vector<string>& pending, const string& id)
{
	if (!id.empty() && included.insert(id).second)
	{
		pending.push_back(id);
	}
}

// 복사한 문서만 줄인다. 선택한 원소와 필요한 공급자가 원본의 실행 순서를 유지하도록 앞으로 모은다.
static void Keep_PreviewElements(EFFECT_DOCUMENT_DESC& staged, const set<string, std::less<>>& included)
{
	{
		auto output = staged.Elements.begin();

		for (auto iter = staged.Elements.begin(); iter != staged.Elements.end(); ++iter)
		{
			const auto& element = *iter;

			if (!included.contains(element.strElementId))
			{
				continue;
			}

			if (output != iter)
			{
				*output = std::move(*iter);
			}

			++output;
		}

		staged.Elements.erase(output, staged.Elements.end());
	}

	// 남은 원소가 참조하지 않는 궤적·모델 이력은 이 미리보기에서만 제외한다.
	unordered_set<string> requiredHistoryIds;
	unordered_set<string> requiredCueIds;

	for (const auto& element : staged.Elements)
	{
		requiredHistoryIds.insert(element.RuntimeCarrier.strHistoryId);
		requiredCueIds.insert(element.ActionCueAttachment.strModelCueId);
	}

	auto& histories = staged.RuntimeExtensions.BakedEdgeHistories;

	// 판단 1. histories에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 history에 이어 받는다.
	for (auto history = histories.begin(); history != histories.end();)
	{
		if (!requiredHistoryIds.contains(history->strHistoryId))
		{
			history = histories.erase(history);
		}
		else
		{
			++history;
		}
	}

	for (auto cue = staged.ModelCues.begin(); cue != staged.ModelCues.end();)
	{
		if (!requiredCueIds.contains(cue->strCueId))
		{
			cue = staged.ModelCues.erase(cue);
		}
		else
		{
			++cue;
		}
	}

	// 모델이 그려지지 않아도 본의 위치는 필요하다. 재생 순서를 그대로 두고 표시만 끈다.
	for (auto& cue : staged.ModelCues)
	{
		cue.bVisible = false;
	}
}

// 도구에서 선택한 ID를 화면에 보일 원소와 계산에 필요한 원소로 나누고, 검증된 재생 사본 하나를 돌려준다.
bool CEffect_Tool::Build_ElementsPreviewDocument(
	const EFFECT_DOCUMENT_DESC& document,
	const vector<string>& elementIds,
	EFFECT_DOCUMENT_DESC& preview,
	string& error) const
{
	// 판단 1. 선택한 원소가 하나도 없으면 이전 미리보기를 교체하지 않는다.
	if (elementIds.empty())
	{
		error = "Select at least one stable Element ID for preview.";
		return false;
	}

	// 판단 2. 원본의 위치 공급 관계부터 검사한다. 선택 범위를 좁힌 뒤에는 누락된 원인을 찾기 어렵다.
	if (!CEffectPlayback::Validate_SourceParticleProviders(document, error))
	{
		return false;
	}

	set<string, std::less<>> included;
	bool hasDrawable = false;

	for (const auto& elementId : elementIds)
	{
		const auto selected = ranges::find(document.Elements, elementId, &EFFECT_ELEMENT_DESC::strElementId);

		// 판단 3. 선택 ID가 사라졌거나 실행할 수 없으면 다른 원소로 대체하지 않는다.
		if (elementId.empty() || selected == document.Elements.end())
		{
			error = "Selected Element preview rejected a missing stable Element ID: " + elementId;
			return false;
		}

		if (!Is_ElementPreviewAdmitted(*selected))
		{
			error = ElementPreviewAdmissionReason(*selected);
			return false;
		}

		hasDrawable = hasDrawable || !Is_EffectSimulationOnlyParticle(*selected);
		included.insert(elementId);
	}

	// 판단 4. 보이는 원소가 빌려 쓰는 부모 변환과 입자 위치도 필요하다.
	// pending에 새 ID를 추가하며 끝까지 순회하고 included로 중복 확장을 막는다.
	vector<string> pending(included.begin(), included.end());

	for (size_t next = 0; next < pending.size(); ++next)
	{
		const auto found = ranges::find(document.Elements, pending[next], &EFFECT_ELEMENT_DESC::strElementId);

		if (found == document.Elements.end())
		{
			error = "Selected Element dependency is missing: " + pending[next];
			return false;
		}

		if (found->TransformInheritance.bEnabled)
		{
			Include_PreviewDependency(included, pending, found->TransformInheritance.strMasterElementId);
		}

		for (const auto& module : found->SourceRecipe.Modules)
		{
			// 위치를 공급받는 모듈만 따라간다. 꺼진 모듈의 참조는 시뮬레이션에 필요하지 않다.
			if (module.strClassName != "particlemodulelocationemitter" &&
				module.strClassName != "efparticlemodulelocationemitter" &&
				module.strClassName != "particlemodulelocationemitterdirect" &&
				module.strClassName != "efparticlemodulelocationemitterdirect")
			{
				continue;
			}

			if (std::any_of(module.Literals.begin(), module.Literals.end(), Is_DisabledModuleFlag))
			{
				continue;
			}

			for (const auto& literal : module.Literals)
			{
				if (literal.strPropertyPath == "runtime.providerelementid")
				{
					Include_PreviewDependency(included, pending, literal.strString);
				}
			}
		}
	}

	// 판단 5. 위치를 계산하는 공급자만 골랐다면 그릴 대상이 없다.
	if (!hasDrawable)
	{
		error = "Source providers only simulate positions. Select a dependent drawable element for preview.";
		return false;
	}

	EFFECT_DOCUMENT_DESC staged = document;

	Keep_PreviewElements(staged, included);

	// 판단 6. 필요한 공급자가 사본에 모두 남았을 때만 호출자의 결과를 교체한다.
	if (!CEffectPlayback::Validate_SourceParticleProviders(staged, error))
	{
		return false;
	}

	preview = std::move(staged);

	return true;
}

// 선택한 원소들의 합집합을 덮는 최소 재생 구간을 ms로 구한다. 위치 공급자 때문에 구간이 늘어나지 않게 한다.
bool CEffect_Tool::Resolve_ElementsPreviewWindow(
	const EFFECT_DOCUMENT_DESC& document,
	const vector<string>& elementIds,
	uint32_t& startMs,
	uint32_t& endMs,
	string& label,
	string& error) const
{
	float startSeconds = 600.f, endSeconds = 0.f;

	for (const auto& element : document.Elements)
	{
		if (std::find(elementIds.begin(), elementIds.end(), element.strElementId) == elementIds.end() ||
			Is_EffectSimulationOnlyParticle(element))
		{
			continue;
		}

		const float start = element.Detail.Timing.fStartDelaySeconds +
							(element.SourceRecipe.bEnabled ? element.SourceRecipe.fEmitterDelaySeconds : 0.f);
		const float end = Element_PreviewEndSeconds(element);

		// 판단 1. start가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(start) || !std::isfinite(end) || start < 0.f || end <= start || end > 600.f)
		{
			error = "Selected elements need finite playback windows within 600 seconds.";
			return false;
		}

		startSeconds = (std::min)(startSeconds, start);
		endSeconds = (std::max)(endSeconds, end);
		label = element.strDisplayName;
	}

	if (endSeconds <= startSeconds)
	{
		error = "The selected group has no visible playback window.";
		return false;
	}

	if (elementIds.size() > 1u)
	{
		label = std::to_string(elementIds.size()) + " selected elements";
	}

	endMs = static_cast<uint32_t>(std::ceil(endSeconds * 1000.f));
	startMs = (std::min)(endMs - 1u, static_cast<uint32_t>(std::ceil(startSeconds * 1000.f)));

	return true;
}

bool CEffect_Tool::Restore_ComboIsolation(
	bool_t bPreviousPreviewObjectAvailable,
	const EFFECT_PREVIEW_SUBMISSION_ISOLATION& PreviousPreviewSubmissionIsolation,
	string& strError)
{
	if (!bPreviousPreviewObjectAvailable)
	{
		return true;
	}

	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	// 판단 1. pObject의 멤버 Set_PreviewSubmissionIsolation에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pObject)
	{
		strError = "the previous preview isolation has no restored EffectObject";
		return false;
	}

	string IsolationError;

	if (!pObject->Set_PreviewSubmissionIsolation(PreviousPreviewSubmissionIsolation, IsolationError))
	{
		strError = "the previous preview isolation could not be restored: " + IsolationError;
		return false;
	}

	return true;
}

void CEffect_Tool::Restore_ComboFields(const COMBO_PREVIEW_FIELDS& State)
{
	auto& [ePreviousAllEffectsClass, ePreviousPreviewFilter, strPreviousAuthoringDomainId, bPreviousScreenPostEnabled, strPreviousIsolationElement, strPreviousIsolationGroup, PreviousProductCueSnapshotRoot, bPreviousProductCueSnapshotCaptured, fPreviousProductCueActionFacingYawDegrees, bPreviousProductCueActionFacingCaptured] =
		State;

	m_AllEffectsView.playerClass = ePreviousAllEffectsClass;
	m_DataFilesWindow.strSelectedDomainId = strPreviousAuthoringDomainId;
	m_Preview.eFilter = ePreviousPreviewFilter;
	m_Preview.bPreviewScreenPostEnabled = bPreviousScreenPostEnabled;
	m_Preview.strPreviewIsolationElementId = strPreviousIsolationElement;
	m_Preview.strPreviewIsolationGroupId = strPreviousIsolationGroup;
	m_ProductCueSnapshotRoot = PreviousProductCueSnapshotRoot;
	m_bProductCueSnapshotCaptured = bPreviousProductCueSnapshotCaptured;
	m_fProductCueActionFacingYawDegrees = fPreviousProductCueActionFacingYawDegrees;
	m_bProductCueActionFacingCaptured = bPreviousProductCueActionFacingCaptured;
}

bool CEffect_Tool::Restore_BufferedComboPreview(
	const BUFFERED_COMBO_RESTORE& State, const bool_t bTestStateMutated, string& strOutError)
{
	auto& [strPreviousTargetAsset, PreviousProductPreview, PreviousValtanProductPreview, PreviousSourcePreviewDocument, bPreviousReconstructedSourceRuntimeActive, ePreviousAllEffectsClass, strPreviousAuthoringDomainId, ePreviousPreviewFilter, bPreviousScreenPostEnabled, strPreviousIsolationElement, strPreviousIsolationGroup, bPreviousPreviewObjectAvailable, PreviousPreviewSubmissionIsolation, fPreviousPreviewTimeSeconds, fPreviousPreviewDurationSeconds, iPreviousValtanWorldOwnerStageDurationMs, bPreviousPreviewPlaying, bPreviousPreviewVisibleRequested, PreviousProductCueSnapshotRoot, bPreviousProductCueSnapshotCaptured, fPreviousProductCueActionFacingYawDegrees, bPreviousProductCueActionFacingCaptured, bPreviousBufferedComboTestActive, ePreviousBufferedComboTestClass, iPreviousBufferedComboTestSkillId, fPreviousBufferedComboTestDurationSeconds, fPreviousBufferedComboTestOccurrenceOffsetSeconds] =
		State;

	strOutError.clear();

	const string strCurrentTargetAsset = CAnimationTargetService::Resolve_AssetName();

	if (!bTestStateMutated && strCurrentTargetAsset == strPreviousTargetAsset)
	{
		return true;
	}

	Reset_SynchronizedAnimationSequence();

	if (strCurrentTargetAsset != strPreviousTargetAsset)
	{
		if (strPreviousTargetAsset.empty())
		{
			m_pCharacterPreviewPanel->Release(true);
		}
		else if (!m_pCharacterPreviewPanel->Select_TargetAsset(strPreviousTargetAsset))
		{
			strOutError = "the previous target model could not be restored";
			return false;
		}
	}

	m_ProductPreview = PreviousProductPreview;
	m_ValtanProductPreview = PreviousValtanProductPreview;
	m_SourcePreviewDocument = PreviousSourcePreviewDocument;
	m_Preview.eFilter = ePreviousPreviewFilter;
	m_Preview.bPreviewScreenPostEnabled = bPreviousScreenPostEnabled;
	m_bBufferedComboTestActive = bPreviousBufferedComboTestActive;
	m_eBufferedComboTestClass = ePreviousBufferedComboTestClass;
	m_iBufferedComboTestSkillId = iPreviousBufferedComboTestSkillId;
	m_fBufferedComboTestDurationSeconds = fPreviousBufferedComboTestDurationSeconds;
	m_fBufferedComboTestOccurrenceOffsetSeconds = fPreviousBufferedComboTestOccurrenceOffsetSeconds;
	m_iValtanWorldOwnerStageDurationMs = iPreviousValtanWorldOwnerStageDurationMs;
	m_Preview.strPreviewIsolationElementId = strPreviousIsolationElement;
	m_Preview.strPreviewIsolationGroupId = strPreviousIsolationGroup;
	m_ProductCueSnapshotRoot = PreviousProductCueSnapshotRoot;
	m_bProductCueSnapshotCaptured = bPreviousProductCueSnapshotCaptured;
	m_fProductCueActionFacingYawDegrees = fPreviousProductCueActionFacingYawDegrees;
	m_bProductCueActionFacingCaptured = bPreviousProductCueActionFacingCaptured;
	m_Preview.fTimeSeconds = fPreviousPreviewTimeSeconds;
	m_Preview.fDurationSeconds = fPreviousPreviewDurationSeconds;
	m_Preview.bPlaying = bPreviousPreviewPlaying;
	m_Preview.bPreviewVisibleRequested = bPreviousPreviewVisibleRequested;

	const COMBO_PREVIEW_FIELDS RestoreCommonPreviewFieldsState{
		ePreviousAllEffectsClass,
		ePreviousPreviewFilter,
		strPreviousAuthoringDomainId,
		bPreviousScreenPostEnabled,
		strPreviousIsolationElement,
		strPreviousIsolationGroup,
		PreviousProductCueSnapshotRoot,
		bPreviousProductCueSnapshotCaptured,
		fPreviousProductCueActionFacingYawDegrees,
		bPreviousProductCueActionFacingCaptured};

	if (bPreviousReconstructedSourceRuntimeActive)
	{
		if (!Try_StartArtist31470FullPreview())
		{
			strOutError = "the previous Artist F reconstructed preview could not restart: " + m_Preview.strStatus;
			return false;
		}

		if (!Seek_ReconstructedSourceRuntimeTimeline(fPreviousPreviewTimeSeconds))
		{
			strOutError =
				"the previous Artist F reconstructed preview time could not be restored: " + m_Preview.strStatus;
			return false;
		}

		m_Preview.fDurationSeconds = fPreviousPreviewDurationSeconds;
		m_Preview.bPlaying = bPreviousPreviewPlaying;
		m_Preview.bPreviewVisibleRequested = bPreviousPreviewVisibleRequested;
		Set_SynchronizedAnimationPaused(!m_Preview.bPlaying);

		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock())
		{
			pObject->Set_Playing(false);
			pObject->Set_Visible(m_Preview.bPreviewVisibleRequested);
		}

		Restore_ComboFields(RestoreCommonPreviewFieldsState);
		return Restore_ComboIsolation(bPreviousPreviewObjectAvailable, PreviousPreviewSubmissionIsolation, strOutError);
	}

	if (m_ValtanProductPreview.has_value())
	{
		const bool_t bRestored = Restore_ValtanProductPreviewPlayback(
			m_ValtanProductPreview,
			fPreviousPreviewTimeSeconds,
			fPreviousPreviewDurationSeconds,
			bPreviousPreviewPlaying,
			bPreviousPreviewVisibleRequested,
			PreviousProductCueSnapshotRoot,
			bPreviousProductCueSnapshotCaptured,
			strOutError);

		if (!bRestored)
		{
			return false;
		}

		Restore_ComboFields(RestoreCommonPreviewFieldsState);
		return Restore_ComboIsolation(bPreviousPreviewObjectAvailable, PreviousPreviewSubmissionIsolation, strOutError);
	}

	Synchronize_LoadedSkillPreview();

	const EFFECT_DOCUMENT_DESC* pRestoreDocument = m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value()
													   ? &*m_SourcePreviewDocument
													   : (m_ActiveDocument.has_value() ? &*m_ActiveDocument : nullptr);

	if (nullptr == pRestoreDocument)
	{
		Release_WorldPreview(true);
		Restore_ComboFields(RestoreCommonPreviewFieldsState);
		return true;
	}

	if (!Stage_WorldPreview(*pRestoreDocument, m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value()))
	{
		strOutError = "the previous Effect preview could not be restored: " + m_Preview.strStatus;
		return false;
	}

	m_Preview.fTimeSeconds = fPreviousPreviewTimeSeconds;
	m_Preview.fDurationSeconds = fPreviousPreviewDurationSeconds;
	m_Preview.bPlaying = bPreviousPreviewPlaying;
	m_Preview.bPreviewVisibleRequested = bPreviousPreviewVisibleRequested;
	Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);
	Set_SynchronizedAnimationPaused(!m_Preview.bPlaying);

	if (const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock())
	{
		pObject->Set_Playing(false);
		pObject->Set_Visible(m_Preview.bPreviewVisibleRequested && Is_ProductCueVisible(m_Preview.fTimeSeconds));
	}

	Restore_ComboFields(RestoreCommonPreviewFieldsState);

	return Restore_ComboIsolation(bPreviousPreviewObjectAvailable, PreviousPreviewSubmissionIsolation, strOutError);
}

bool CEffect_Tool::Compare_ProductCueStages(
	const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Left, const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Right)
{
	return std::tie(Left.iStageIndex, Left.iStageClipIndex, Left.iBoundClipOrdinal, Left.Cue.iStartMs) <
		   std::tie(Right.iStageIndex, Right.iStageClipIndex, Right.iBoundClipOrdinal, Right.Cue.iStartMs);
}

// Entry.Skill.eSkillKind 값이 LostArk::Shared::PLAYER_SKILL_KIND::COMBO와 다른 경우 또는 Entry.ProductCues가 비어 있는 경우 false를 반환한다. StagedClips의 내용을 m_SynchronizedAnimationClips로 이동해 보관한다.
bool_t CEffect_Tool::Try_PlayBufferedComboTest(const EFFECT_SKILL_TREE_ENTRY& Entry)
{
	if (Entry.Skill.eSkillKind != LostArk::Shared::PLAYER_SKILL_KIND::COMBO || Entry.ProductCues.empty())
	{
		m_strElementStatus = "Buffered combo test requires a COMBO skill with Product cues.";
		return false;
	}

	string CatalogStatus;

	if (!Ensure_PlayerSkillCatalog(CatalogStatus))
	{
		m_strElementStatus = "Buffered combo test could not refresh PlayerSkills: " + CatalogStatus;
		return false;
	}

	const vector<PLAYER_SKILL_DEFINITION>& Skills = CPlayerSkillCatalog::Get_Skills();
	const auto Skill = Find_PreviewSkill(Skills, Entry.Skill.eCharacterClass, Entry.Skill.iSkillId);

	// 판단 1. Skills의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Skill == Skills.end())
	{
		m_strElementStatus = "Buffered combo test rejected a stale All Effects skill row.";
		return false;
	}

	/* Clip-duration validation may stage the combo class model. Keep the exact
	   Product preview transactional across builder, Product selection and first
	   clip start failures. Authoritative data reconstructs the prior sequence. */
	const string strPreviousTargetAsset = CAnimationTargetService::Resolve_AssetName();
	const optional<EFFECT_PRODUCT_PREVIEW> PreviousProductPreview = m_ProductPreview;
	const optional<VALTAN_PRODUCT_PREVIEW> PreviousValtanProductPreview = m_ValtanProductPreview;
	const optional<EFFECT_DOCUMENT_DESC> PreviousSourcePreviewDocument = m_SourcePreviewDocument;
	const bool_t bPreviousReconstructedSourceRuntimeActive = m_bReconstructedSourceRuntimeActive;
	const CHARACTER_CLASS_ID ePreviousAllEffectsClass = m_AllEffectsView.playerClass;
	const string strPreviousAuthoringDomainId = m_DataFilesWindow.strSelectedDomainId;
	const EFFECT_PREVIEW_FILTER ePreviousPreviewFilter = m_Preview.eFilter;
	const string strPreviousIsolationElement = m_Preview.strPreviewIsolationElementId;
	const string strPreviousIsolationGroup = m_Preview.strPreviewIsolationGroupId;
	const shared_ptr<CEffectObject> pPreviousPreviewObject = m_pWorldPreviewObject.lock();
	const bool_t bPreviousPreviewObjectAvailable = nullptr != pPreviousPreviewObject;
	const EFFECT_PREVIEW_SUBMISSION_ISOLATION PreviousPreviewSubmissionIsolation =
		bPreviousPreviewObjectAvailable ? pPreviousPreviewObject->Get_PreviewSubmissionIsolation()
										: EFFECT_PREVIEW_SUBMISSION_ISOLATION{};
	const bool_t bPreviousScreenPostEnabled = m_Preview.bPreviewScreenPostEnabled;
	const f32_t fPreviousPreviewTimeSeconds = m_Preview.fTimeSeconds;
	const f32_t fPreviousPreviewDurationSeconds = m_Preview.fDurationSeconds;
	const uint32_t iPreviousValtanWorldOwnerStageDurationMs = m_iValtanWorldOwnerStageDurationMs;
	const bool_t bPreviousPreviewPlaying = m_Preview.bPlaying;
	const bool_t bPreviousPreviewVisibleRequested = m_Preview.bPreviewVisibleRequested;
	const float4x4_t PreviousProductCueSnapshotRoot = m_ProductCueSnapshotRoot;
	const bool_t bPreviousProductCueSnapshotCaptured = m_bProductCueSnapshotCaptured;
	const f32_t fPreviousProductCueActionFacingYawDegrees = m_fProductCueActionFacingYawDegrees;
	const bool_t bPreviousProductCueActionFacingCaptured = m_bProductCueActionFacingCaptured;
	const bool_t bPreviousBufferedComboTestActive = m_bBufferedComboTestActive;
	const CHARACTER_CLASS_ID ePreviousBufferedComboTestClass = m_eBufferedComboTestClass;
	const LostArk::Shared::SKILL_ID iPreviousBufferedComboTestSkillId = m_iBufferedComboTestSkillId;
	const f32_t fPreviousBufferedComboTestDurationSeconds = m_fBufferedComboTestDurationSeconds;
	const f32_t fPreviousBufferedComboTestOccurrenceOffsetSeconds = m_fBufferedComboTestOccurrenceOffsetSeconds;

	const BUFFERED_COMBO_RESTORE RestoreBufferedComboRollbackState{
		strPreviousTargetAsset,
		PreviousProductPreview,
		PreviousValtanProductPreview,
		PreviousSourcePreviewDocument,
		bPreviousReconstructedSourceRuntimeActive,
		ePreviousAllEffectsClass,
		strPreviousAuthoringDomainId,
		ePreviousPreviewFilter,
		bPreviousScreenPostEnabled,
		strPreviousIsolationElement,
		strPreviousIsolationGroup,
		bPreviousPreviewObjectAvailable,
		PreviousPreviewSubmissionIsolation,
		fPreviousPreviewTimeSeconds,
		fPreviousPreviewDurationSeconds,
		iPreviousValtanWorldOwnerStageDurationMs,
		bPreviousPreviewPlaying,
		bPreviousPreviewVisibleRequested,
		PreviousProductCueSnapshotRoot,
		bPreviousProductCueSnapshotCaptured,
		fPreviousProductCueActionFacingYawDegrees,
		bPreviousProductCueActionFacingCaptured,
		bPreviousBufferedComboTestActive,
		ePreviousBufferedComboTestClass,
		iPreviousBufferedComboTestSkillId,
		fPreviousBufferedComboTestDurationSeconds,
		fPreviousBufferedComboTestOccurrenceOffsetSeconds};

	vector<SYNCHRONIZED_ANIMATION_CLIP> StagedClips;
	vector<vector<f32_t>> StagedStageClipOffsetsSeconds;
	f32_t fStagedDurationSeconds = 0.f;
	string BuildError;

	if (!Try_BuildBufferedComboAnimationClips(
			*Skill,
			Skills,
			StagedClips,
			StagedStageClipOffsetsSeconds,
			fStagedDurationSeconds,
			BuildError))
	{
		string RollbackError;
		const bool_t bRestored = Restore_BufferedComboPreview(RestoreBufferedComboRollbackState, false, RollbackError);

		m_strElementStatus = "Buffered combo test failed closed: " + BuildError +
							 (bRestored ? string{} : " Rollback failed: " + RollbackError);
		return false;
	}

	const bool_t bCurrentProductMatches = m_ProductPreview.has_value() &&
										  m_ProductPreview->eCharacterClass == Skill->eCharacterClass &&
										  m_ProductPreview->iSkillId == Skill->iSkillId;

	if (!bCurrentProductMatches)
	{

		const auto FirstCue =
			std::min_element(Entry.ProductCues.begin(), Entry.ProductCues.end(), Compare_ProductCueStages);
		const size_t iFirstCueIndex = static_cast<size_t>(std::distance(Entry.ProductCues.begin(), FirstCue));

		if (!Try_SelectProductCue(Entry, iFirstCueIndex))
		{
			const string SelectError = m_strElementStatus;
			string RollbackError;
			const bool_t bRestored =
				Restore_BufferedComboPreview(RestoreBufferedComboRollbackState, true, RollbackError);

			m_strElementStatus = SelectError + (bRestored ? " Previous Product preview was restored."
														  : " Rollback failed: " + RollbackError);
			return false;
		}
	}

	const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& SelectedOccurrence = m_ProductPreview->ProductCue;

	// 판단 2. SelectedOccurrence.iStageIndex를 StagedStageClipOffsetsSeconds의 첨자로 쓰기 전에 유효 범위인지 확인한다.
	// size()는 마지막 원소 다음 위치다.
	if (SelectedOccurrence.iStageIndex >= StagedStageClipOffsetsSeconds.size() ||
		SelectedOccurrence.iStageClipIndex >= StagedStageClipOffsetsSeconds[SelectedOccurrence.iStageIndex].size())
	{
		string RollbackError;
		const bool_t bRestored = Restore_BufferedComboPreview(RestoreBufferedComboRollbackState, true, RollbackError);

		m_strElementStatus =
			"Buffered combo test rejected a Product occurrence outside its Server stage boundary." +
			(bRestored ? " Previous Product preview was restored." : " Rollback failed: " + RollbackError);
		return false;
	}

	const f32_t fOccurrenceOffsetSeconds =
		StagedStageClipOffsetsSeconds[SelectedOccurrence.iStageIndex][SelectedOccurrence.iStageClipIndex];

	// 판단 3. fOccurrenceOffsetSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fOccurrenceOffsetSeconds) || fOccurrenceOffsetSeconds < 0.f ||
		fOccurrenceOffsetSeconds > fStagedDurationSeconds)
	{
		string RollbackError;
		const bool_t bRestored = Restore_BufferedComboPreview(RestoreBufferedComboRollbackState, true, RollbackError);

		m_strElementStatus =
			"Buffered combo test resolved an invalid Product occurrence offset." +
			(bRestored ? " Previous Product preview was restored." : " Rollback failed: " + RollbackError);
		return false;
	}

	m_bBufferedComboTestActive = true;
	m_eBufferedComboTestClass = Skill->eCharacterClass;
	m_iBufferedComboTestSkillId = Skill->iSkillId;
	m_fBufferedComboTestDurationSeconds = fStagedDurationSeconds;
	m_fBufferedComboTestOccurrenceOffsetSeconds = fOccurrenceOffsetSeconds;
	m_SynchronizedAnimationClips = std::move(StagedClips);
	m_iSynchronizedAnimationClipIndex = 0u;
	m_iSynchronizedAnimationLoopEpoch = 0u;
	m_iSynchronizedAnimationTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();

	if (!Start_SynchronizedAnimationClip(0u, false))
	{
		string RollbackError;
		const bool_t bRestored = Restore_BufferedComboPreview(RestoreBufferedComboRollbackState, true, RollbackError);

		m_strElementStatus = bRestored ? "Buffered combo test failed to start; exact Product cue playback was restored."
									   : "Buffered combo test failed to start and rollback failed: " + RollbackError;
		return false;
	}

	Recalculate_PreviewDuration();
	Start_WorldPreviewFromBeginning();
	m_Preview.strPreviewAnimationStatus =
		"Buffered combo test: " + Skill->strInputSlot + " | " + Skill->strDisplayName + " | " +
		std::to_string(Skill->ComboStages.size()) + " Server input stages | " +
		std::to_string(static_cast<uint64_t>(std::llround(static_cast<double>(fStagedDurationSeconds) * 1000.0))) +
		" ms";
	m_strElementStatus = "Playing buffered combo animation test | " + Skill->strDisplayName +
						 " | selected Product Effect remains occurrence-local.";

	return true;
}

bool_t CEffect_Tool::Try_BuildBufferedComboAnimationClips(
	const PLAYER_SKILL_DEFINITION& Skill,
	const vector<PLAYER_SKILL_DEFINITION>& Skills,
	vector<SYNCHRONIZED_ANIMATION_CLIP>& OutClips,
	vector<vector<f32_t>>& OutStageClipOffsetsSeconds,
	f32_t& fOutDurationSeconds,
	string& strOutError)
{
	OutClips.clear();
	OutStageClipOffsetsSeconds.clear();
	fOutDurationSeconds = 0.f;
	strOutError.clear();

	if (Skill.eSkillKind != LostArk::Shared::PLAYER_SKILL_KIND::COMBO || Skill.ComboStages.size() < 2u ||
		Skill.ComboStages.size() != Skill.iComboStageCount)
	{
		strOutError = "the selected skill has no complete Server combo timing contract.";
		return false;
	}

	const char_t* pAnimationAsset = Animation_AssetName(Skill.eCharacterClass);

	if (nullptr == pAnimationAsset)
	{
		strOutError = "the combo class has no admitted animation asset.";
		return false;
	}

	// 판단 1. CAnimationSkillBindingDocument::Load도 pAnimationAsset를 사용하므로 먼저 Select_TargetAsset의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (CAnimationTargetService::Resolve_AssetName() != pAnimationAsset &&
		!m_pCharacterPreviewPanel->Select_TargetAsset(pAnimationAsset))
	{
		strOutError = "the combo class model could not be staged.";
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 2. pModel의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pModel)
	{
		strOutError = "the combo class model is unavailable.";
		return false;
	}

	ANIMATION_SKILL_BINDING_DOCUMENT Bindings;
	string BindingStatus;

	if (!CAnimationSkillBindingDocument::Load(
			pAnimationAsset,
			Skill.eCharacterClass,
			Skills,
			Collect_AnimationClipNames(pModel),
			Bindings,
			BindingStatus))
	{
		strOutError = "the skill binding could not be loaded: " + BindingStatus;
		return false;
	}

	const auto Binding = ranges::find(Bindings.Bindings, Skill.iSkillId, &ANIMATION_SKILL_BINDING::iSkillId);

	if (Binding == Bindings.Bindings.end() || Binding->Stages.size() != Skill.ComboStages.size())
	{
		strOutError = "the skill binding stage count does not match Server comboStages.";
		return false;
	}

	vector<SYNCHRONIZED_ANIMATION_CLIP> StagedClips;
	vector<vector<f32_t>> StagedStageClipOffsetsSeconds;
	double fStagedDurationSeconds = 0.0;

	for (size_t iStage = 0u; iStage < Binding->Stages.size(); ++iStage)
	{
		const ANIMATION_SKILL_STAGE& Stage = Binding->Stages[iStage];
		const PLAYER_COMBO_STAGE_TIMING& ServerTiming = Skill.ComboStages[iStage];
		const bool_t bFinalStage = iStage + 1u == Binding->Stages.size();
		const uint32_t iBoundaryMs = bFinalStage ? ServerTiming.iActionDurationMs : ServerTiming.iComboAdvanceMs;

		if (Stage.Clips.empty() || 0u == iBoundaryMs || iBoundaryMs > ServerTiming.iActionDurationMs)
		{
			strOutError =
				"combo stage " + std::to_string(iStage + 1u) + " has an invalid buffered boundary or no clips.";
			return false;
		}

		f32_t fRemainingWallSeconds = static_cast<f32_t>(iBoundaryMs) * 0.001f;
		bool_t bReachedBoundary = false;
		const size_t iFirstStagedClip = StagedClips.size();
		vector<f32_t> StageClipOffsetsSeconds;
		f32_t fStageElapsedSeconds = 0.f;
		constexpr f32_t BOUNDARY_EPSILON_SECONDS = 0.0005f;

		for (const ANIMATION_SKILL_CLIP& Clip : Stage.Clips)
		{
			uint32_t iAnimation = UINT32_MAX;

			for (uint32_t iCandidate = 0u; iCandidate < pModel->Get_NumAnimations(); ++iCandidate)
			{
				const char_t* pName = pModel->Get_AnimationName(iCandidate);

				// 판단 3. 이번 순회가 찾는 이름은 pName다. Clip.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (nullptr == pName || Clip.strClipName != pName)
				{
					continue;
				}

				if (UINT32_MAX != iAnimation)
				{
					strOutError = "combo stage " + std::to_string(iStage + 1u) +
								  " resolves an ambiguous duplicate model clip: " + Clip.strClipName;
					return false;
				}

				iAnimation = iCandidate;
			}

			if (UINT32_MAX == iAnimation)
			{
				strOutError =
					"combo stage " + std::to_string(iStage + 1u) + " is missing model clip: " + Clip.strClipName;
				return false;
			}

			f32_t fPositionTicks = 0.f;
			f32_t fDurationTicks = 0.f;
			const f32_t fTicksPerSecond = pModel->Get_AnimationTickPerSecond(iAnimation);

			// 판단 4. fDurationTicks가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!pModel->Get_AnimationProgress(iAnimation, fPositionTicks, fDurationTicks) ||
				!std::isfinite(fDurationTicks) || fDurationTicks <= 0.f || !std::isfinite(fTicksPerSecond) ||
				fTicksPerSecond <= 0.f)
			{
				strOutError = "combo stage " + std::to_string(iStage + 1u) +
							  " has no valid duration for model clip: " + Clip.strClipName;
				return false;
			}

			ACTION_PRESENTATION_CLIP_TIMING ClipTiming;
			ClipTiming.fModelSourceDurationSeconds = fDurationTicks / fTicksPerSecond;
			ClipTiming.iPlayMs = Clip.iPlayMs;
			ClipTiming.fPlayRate = Clip.fPlayRate;
			ClipTiming.fSourceStartSeconds = static_cast<f32_t>(Clip.iSourceStartMs) * 0.001f;
			f32_t fSourceDurationSeconds = 0.f;
			f32_t fClipWallDurationSeconds = 0.f;

			if (!CActionPresentationTimeline::Resolve_ClipDuration(
					ClipTiming,
					fSourceDurationSeconds,
					fClipWallDurationSeconds))
			{
				strOutError =
					"combo stage " + std::to_string(iStage + 1u) + " has an invalid source window: " + Clip.strClipName;
				return false;
			}

			if (fRemainingWallSeconds + BOUNDARY_EPSILON_SECONDS >= fClipWallDurationSeconds)
			{
				StageClipOffsetsSeconds.push_back(static_cast<f32_t>(fStagedDurationSeconds) + fStageElapsedSeconds);
				StagedClips.emplace_back(Clip);
				fStageElapsedSeconds += fClipWallDurationSeconds;
				fRemainingWallSeconds = (std::max)(0.f, fRemainingWallSeconds - fClipWallDurationSeconds);

				if (fRemainingWallSeconds <= BOUNDARY_EPSILON_SECONDS)
				{
					bReachedBoundary = true;
					break;
				}

				continue;
			}

			const double fTrimSourceMilliseconds =
				static_cast<double>(fRemainingWallSeconds) * 1000.0 * static_cast<double>(Clip.fPlayRate);

			if (!std::isfinite(fTrimSourceMilliseconds) || fTrimSourceMilliseconds <= 0.0 ||
				fTrimSourceMilliseconds > static_cast<double>((numeric_limits<uint32_t>::max)()))
			{
				strOutError =
					"combo stage " + std::to_string(iStage + 1u) + " cannot represent its buffered source cutoff.";
				return false;
			}

			SYNCHRONIZED_ANIMATION_CLIP Trimmed(Clip);
			Trimmed.iPlayMs = (std::max)(1u, static_cast<uint32_t>(std::llround(fTrimSourceMilliseconds)));

			if (0u != Clip.iPlayMs)
			{
				Trimmed.iPlayMs = (std::min)(Trimmed.iPlayMs, Clip.iPlayMs);
			}

			StageClipOffsetsSeconds.push_back(static_cast<f32_t>(fStagedDurationSeconds) + fStageElapsedSeconds);
			StagedClips.push_back(std::move(Trimmed));
			fRemainingWallSeconds = 0.f;
			bReachedBoundary = true;
			break;
		}

		if (!bReachedBoundary && StagedClips.size() > iFirstStagedClip &&
			fRemainingWallSeconds > BOUNDARY_EPSILON_SECONDS)
		{
			/* The Server can keep a combo stage alive after its authored clip has
			   ended. Preserve that wall time as an end-pose hold before the next
			   input stage begins; do not stretch the clip or alter playRate. */
			StagedClips.back().fHoldAfterSeconds += fRemainingWallSeconds;
			fRemainingWallSeconds = 0.f;
			bReachedBoundary = true;
		}

		if (!bReachedBoundary)
		{
			strOutError =
				"combo stage " + std::to_string(iStage + 1u) + " could not stage its buffered Server boundary.";
			return false;
		}

		StagedStageClipOffsetsSeconds.push_back(std::move(StageClipOffsetsSeconds));
		fStagedDurationSeconds += static_cast<double>(iBoundaryMs) * 0.001;
	}

	if (StagedClips.empty() || !std::isfinite(fStagedDurationSeconds) || fStagedDurationSeconds <= 0.0 ||
		fStagedDurationSeconds > static_cast<double>((numeric_limits<f32_t>::max)()))
	{
		strOutError = "the buffered combo timeline has no valid duration.";
		return false;
	}

	OutClips = std::move(StagedClips);
	OutStageClipOffsetsSeconds = std::move(StagedStageClipOffsetsSeconds);
	fOutDurationSeconds = static_cast<f32_t>(fStagedDurationSeconds);

	return true;
}

// m_fBufferedComboTestOccurrenceOffsetSeconds를 0.f로 되돌린다.
void CEffect_Tool::Reset_BufferedComboTest()
{
	m_bBufferedComboTestActive = false;
	m_eBufferedComboTestClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	m_iBufferedComboTestSkillId = LostArk::Shared::INVALID_SKILL_ID;
	m_fBufferedComboTestDurationSeconds = 0.f;
	m_fBufferedComboTestOccurrenceOffsetSeconds = 0.f;
}

bool_t CEffect_Tool::Stage_ParticleSystemDraftPreview()
{
	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value() || !m_EffectDetail.ParticleSystemDraft.has_value())
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

	if (!Apply_ParticleSystemDraft(Staged) ||
		(Has_ClassMovieContext() && ((m_EffectDetail.bDetailDraftDirty && !Apply_DetailDraft(Staged)) ||
									 (m_EffectDetail.bModelCueDraftDirty && !Apply_ModelCueDraft(Staged)))))
	{
		m_Preview.strStatus = "Live Particle System preview rejected: a pending draft could not be applied.";
		return false;
	}

	const f32_t fPreviousDuration = m_Preview.fDurationSeconds;
	const f32_t fPreviousTime = m_Preview.fTimeSeconds;

	Recalculate_PreviewDuration(Staged);

	// 정지된 timeline의 행만으로 현재 미리보기 소유자를 판단하지 않는다.
	// 같은 문서를 표시 중인 World preview가 있으면 그 시계에 draft를 반영한다.
	// 아직 Play하지 않은 timeline은 새 World preview를 만들지 않고 편집값만 보관한다.
	const bool ownsTimeline =
		!Has_ClassMovieContext() && m_Sequencer.pSequencer &&
		m_Sequencer.pSequencer->Uses_Resource({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Staged.strEffectAssetId});
	const bool ownsWorldPreview = m_Preview.bPreviewVisibleRequested && m_WorldPreviewDocument &&
								  m_WorldPreviewDocument->strEffectAssetId == Staged.strEffectAssetId &&
								  !m_pWorldPreviewObject.expired();

	if (ownsTimeline && !m_Sequencer.pSequencer->Is_Active() && !ownsWorldPreview)
	{
		m_Preview.strStatus =
			"Draft ready for the current timeline. Play or Seek previews it; Apply commits it to the Document.";
		return true;
	}

	if (!Stage_WorldPreview(Staged))
	{
		m_Preview.fDurationSeconds = fPreviousDuration;
		m_Preview.fTimeSeconds = fPreviousTime;
		return false;
	}

	m_Preview.strStatus = "Live Particle System draft staged; Apply commits it to the active Document.";

	return true;
}

bool_t CEffect_Tool::Stage_DetailDraftPreview()
{
	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value() || !m_EffectDetail.ElementDraft.has_value())
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

	if (!Apply_DetailDraft(Staged) ||
		(Has_ClassMovieContext() && ((m_EffectDetail.bParticleSystemDraftDirty && !Apply_ParticleSystemDraft(Staged)) ||
									 (m_EffectDetail.bModelCueDraftDirty && !Apply_ModelCueDraft(Staged)))))
	{
		m_Preview.strStatus = "Live Detail preview rejected: a pending draft could not be applied.";
		return false;
	}

	const f32_t fPreviousDuration = m_Preview.fDurationSeconds;
	const f32_t fPreviousTime = m_Preview.fTimeSeconds;

	Recalculate_PreviewDuration(Staged);

	// 정지된 timeline의 행만으로 현재 미리보기 소유자를 판단하지 않는다.
	// 같은 문서를 표시 중인 World preview가 있으면 그 시계에 draft를 반영한다.
	// 아직 Play하지 않은 timeline은 새 World preview를 만들지 않고 편집값만 보관한다.
	const bool ownsTimeline =
		!Has_ClassMovieContext() && m_Sequencer.pSequencer &&
		m_Sequencer.pSequencer->Uses_Resource({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Staged.strEffectAssetId});
	const bool ownsWorldPreview = m_Preview.bPreviewVisibleRequested && m_WorldPreviewDocument &&
								  m_WorldPreviewDocument->strEffectAssetId == Staged.strEffectAssetId &&
								  !m_pWorldPreviewObject.expired();

	if (ownsTimeline && !m_Sequencer.pSequencer->Is_Active() && !ownsWorldPreview)
	{
		m_EffectDetail.bDetailDraftPreviewRestartRequested = false;
		m_Preview.strStatus =
			"Draft ready for the current timeline. Play or Seek previews it; Apply commits it to the Document.";
		return true;
	}

	if (!Stage_WorldPreview(Staged))
	{
		m_Preview.fDurationSeconds = fPreviousDuration;
		m_Preview.fTimeSeconds = fPreviousTime;
		return false;
	}

	m_Preview.strStatus = "Live Detail draft staged; Apply Detail commits it to the active Document.";

	if (m_EffectDetail.bDetailDraftPreviewRestartRequested)
	{
		m_EffectDetail.bDetailDraftPreviewRestartRequested = false;

		// Refresh_Effects already rebuilt and sampled the selected element at
		// the Sequencer cursor. Keep that clock while editing its curves.
		if (!ownsTimeline && (!m_Sequencer.pSequencer || !m_Sequencer.pSequencer->Is_Active() ||
							  !m_Sequencer.pSequencer->Is_ElementPreview()))
		{
			Start_WorldPreviewFromBeginning();
		}
	}

	return true;
}

bool_t CEffect_Tool::Stage_ModelCueDraftPreview()
{
	// 판단 1. m_ActiveDocument가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_ActiveDocument.has_value() || !m_EffectDetail.ModelCueDraft.has_value())
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

	if (!Apply_ModelCueDraft(Staged) ||
		(Has_ClassMovieContext() && ((m_EffectDetail.bParticleSystemDraftDirty && !Apply_ParticleSystemDraft(Staged)) ||
									 (m_EffectDetail.bDetailDraftDirty && !Apply_DetailDraft(Staged)))))
	{
		m_Preview.strStatus = "Live Model Cue preview rejected: a pending draft could not be applied.";
		return false;
	}

	const f32_t fPreviousDuration = m_Preview.fDurationSeconds;
	const f32_t fPreviousTime = m_Preview.fTimeSeconds;

	Recalculate_PreviewDuration(Staged);

	// 정지된 timeline의 행만으로 현재 미리보기 소유자를 판단하지 않는다.
	// 같은 문서를 표시 중인 World preview가 있으면 그 시계에 draft를 반영한다.
	// 아직 Play하지 않은 timeline은 새 World preview를 만들지 않고 편집값만 보관한다.
	const bool ownsTimeline =
		!Has_ClassMovieContext() && m_Sequencer.pSequencer &&
		m_Sequencer.pSequencer->Uses_Resource({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Staged.strEffectAssetId});
	const bool ownsWorldPreview = m_Preview.bPreviewVisibleRequested && m_WorldPreviewDocument &&
								  m_WorldPreviewDocument->strEffectAssetId == Staged.strEffectAssetId &&
								  !m_pWorldPreviewObject.expired();

	if (ownsTimeline && !m_Sequencer.pSequencer->Is_Active() && !ownsWorldPreview)
	{
		m_Preview.strStatus =
			"Draft ready for the current timeline. Play or Seek previews it; Apply commits it to the Document.";
		return true;
	}

	if (!Stage_WorldPreview(Staged))
	{
		m_Preview.fDurationSeconds = fPreviousDuration;
		m_Preview.fTimeSeconds = fPreviousTime;
		return false;
	}

	m_Preview.strStatus = "Live Model Cue draft staged; Apply commits it to the active Document.";

	return true;
}

// m_EffectDetail.ParticleSystemDraft가 설정되지 않은 경우 false를 반환한다. m_EffectDetail.ParticleSystemDraft에 has_value를 전달한다.
bool_t CEffect_Tool::Apply_ParticleSystemDraft(EFFECT_DOCUMENT_DESC& Document) const
{
	// 판단 1. m_EffectDetail.ParticleSystemDraft가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_EffectDetail.ParticleSystemDraft.has_value())
	{
		return false;
	}

	Document.ParticleSystem = *m_EffectDetail.ParticleSystemDraft;

	return true;
}

bool_t CEffect_Tool::Apply_DetailDraft(EFFECT_DOCUMENT_DESC& Document) const
{
	// 판단 1. m_EffectDetail.ElementDraft가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_EffectDetail.ElementDraft.has_value())
	{
		return false;
	}

	for (EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		// 판단 2. 이번 순회의 ID 기준은 m_EffectDetail이다. Element.strElementId 값이 다르면 이 항목을 건너뛴다.
		if (Element.strElementId != m_EffectDetail.strDetailDraftElementId)
		{
			continue;
		}

		if (Is_ManualParticleElement(*m_EffectDetail.ElementDraft))
		{
			// Basic에서 구성한 재질은 Renderer와 Ribbon carrier도 함께 바뀐다.
			// 전체 draft는 동일 stable ID의 이 Element만 교체하며 codec 검증은 호출자가 수행한다.
			Element = *m_EffectDetail.ElementDraft;
			Document.iLoadedFormatVersion = EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION;
		}
		else
		{
			Apply_EffectElementDetailDraft(Element, *m_EffectDetail.ElementDraft);
			// Socket 편집은 Detail 값이 아니라 Attachment에 저장된다.
			Element.ActionCueAttachment = m_EffectDetail.ElementDraft->ActionCueAttachment;
		}

		if (m_EffectDetail.bDetailDraftCapabilityDeferred || !Is_EffectElementAuthoringExecutionTarget(Element))
		{
			Element.bVisible = false;
		}

		return true;
	}

	return false;
}

// m_EffectDetail.ModelCueDraft가 설정되지 않은 경우 false를 반환한다. m_EffectDetail.ModelCueDraft에 has_value를 전달한다.
bool_t CEffect_Tool::Apply_ModelCueDraft(EFFECT_DOCUMENT_DESC& Document) const
{
	// 판단 1. m_EffectDetail.ModelCueDraft가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_EffectDetail.ModelCueDraft.has_value())
	{
		return false;
	}

	for (EFFECT_MODEL_CUE_DESC& Cue : Document.ModelCues)
	{
		// 판단 2. 이번 순회의 ID 기준은 m_EffectDetail이다. Cue.strCueId 값이 다르면 이 항목을 건너뛴다.
		if (Cue.strCueId != m_EffectDetail.ModelCueDraft->strCueId)
		{
			continue;
		}

		Cue = *m_EffectDetail.ModelCueDraft;
		return true;
	}

	return false;
}

// bResolved 조건이 꺼진 경우 false를 반환한다. 입력 OutRoot와 Cue.LocalTransform, Cue.eScalePolicy를 CEffectPresentationService::Build_CueScalePolicyRoot에 전달한다.
bool_t CEffect_Tool::Resolve_PreviewRoot(float4x4_t& OutRoot)
{
	const bool_t bPlayerSnapshot = m_ProductPreview.has_value() &&
								   EFFECT_FOLLOW_POLICY::SNAPSHOT == m_ProductPreview->ProductCue.Cue.eFollowPolicy;
	const bool_t bValtanSnapshot = m_ValtanProductPreview.has_value() &&
								   EFFECT_FOLLOW_POLICY::SNAPSHOT == m_ValtanProductPreview->Cue.eFollowPolicy;
	const bool_t bPlayerActionFacing =
		m_ProductPreview.has_value() &&
		EFFECT_ORIENTATION_POLICY::ACTION_FACING == m_ProductPreview->ProductCue.Cue.eOrientationPolicy;

	// 판단 1. 스냅샷 부착은 원본 큐가 표시되는 시점의 루트를 한 번만 잡는다. 이후 대상 본이 움직여도 같은 루트를 돌려주어 추적형 부착처럼 보이지 않게 한다.
	if ((bPlayerSnapshot || bValtanSnapshot) && m_bProductCueSnapshotCaptured)
	{
		OutRoot = m_ProductCueSnapshotRoot;
		return true;
	}

	float4x4_t Anchor{};
	bool_t bResolved = false;

	if (m_ProductPreview.has_value())
	{
		const string& strCueAnchor = m_ProductPreview->ProductCue.Cue.strAnchorSlotId;
		bResolved = "root" == strCueAnchor
						? CAnimationTargetService::Resolve_RootTransform(&Anchor)
						: CAnimationTargetService::Resolve_AnchorTransform(strCueAnchor.c_str(), &Anchor);
	}
	else if (m_ValtanProductPreview.has_value())
	{
		const string& strCueAnchor = m_ValtanProductPreview->Cue.strAnchorSlotId;
		bResolved = "root" == strCueAnchor
						? CAnimationTargetService::Resolve_RootTransform(&Anchor)
						: CAnimationTargetService::Resolve_AnchorTransform(strCueAnchor.c_str(), &Anchor);
	}
	else
	{
		switch (m_Preview.ePreviewPivotKind)
		{
		case EFFECT_PREVIEW_PIVOT_KIND::WORLD:
			Anchor = m_PreviewWorldRoot;
			bResolved = true;
			break;
		case EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT:
			bResolved = CAnimationTargetService::Resolve_RootTransform(&Anchor);
			break;
		case EFFECT_PREVIEW_PIVOT_KIND::WEAPON_SOCKET:
		case EFFECT_PREVIEW_PIVOT_KIND::MODEL_BONE:
			bResolved =
				CAnimationTargetService::Resolve_AnchorTransform(m_Preview.strPreviewAnchorSlotId.c_str(), &Anchor);
			break;
		case EFFECT_PREVIEW_PIVOT_KIND::END:
		default:
			return false;
		}
	}

	if (!bResolved)
	{
		return false;
	}

	if (!Has_ProductCuePreview())
	{
		OutRoot = Anchor;
		return true;
	}

	if (m_ProductPreview.has_value())
	{
		const ANIMATION_EFFECT_CUE& Cue = m_ProductPreview->ProductCue.Cue;
		const bool_t bCueVisible = Is_ProductCueVisible(m_Preview.fTimeSeconds);

		if (bPlayerActionFacing && "root" != Cue.strAnchorSlotId)
		{
			return false;
		}

		f32_t fActionFacingYawDegrees = m_fProductCueActionFacingYawDegrees;

		if (bPlayerActionFacing && !m_bProductCueActionFacingCaptured)
		{
			if (!Try_ExtractPlanarYawDegrees(Anchor, fActionFacingYawDegrees))
			{
				return false;
			}

			/* A later combo occurrence must lock its action-facing yaw from the
			   pose at that occurrence, not from the hidden stage-one frame. */
			if (bCueVisible)
			{
				m_fProductCueActionFacingYawDegrees = fActionFacingYawDegrees;
				m_bProductCueActionFacingCaptured = true;
			}
		}

		if (!CAnimationEffectCueDocument::Try_ComposeRootTransform(
				Cue.LocalTransform,
				Anchor,
				Cue.eOrientationPolicy,
				fActionFacingYawDegrees,
				OutRoot))
		{
			return false;
		}
	}
	else
	{
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue = m_ValtanProductPreview->Cue;

		if (!CEffectPresentationService::Build_CueScalePolicyRoot(
				Cue.LocalTransform,
				Cue.eScalePolicy,
				Cue.vWorldScale,
				Anchor,
				OutRoot))
		{
			return false;
		}
	}

	if ((bPlayerSnapshot || bValtanSnapshot) && Is_ProductCueVisible(m_Preview.fTimeSeconds))
	{
		m_ProductCueSnapshotRoot = OutRoot;
		m_bProductCueSnapshotCaptured = true;
	}

	return true;
}

// m_ProductPreview가 설정된 경우 또는 m_ValtanProductPreview가 설정된 경우 true를 반환한다.
bool_t CEffect_Tool::Has_ProductCuePreview() const
{
	return m_ProductPreview.has_value() || m_ValtanProductPreview.has_value();
}

// 호출 위치 · CEffect_Tool::Stage_WorldPreview
// fTimelineSeconds 값이 fClipTimelineOffsetSeconds 미만인 경우 0을 반환한다. Timing, Sample를 CActionPresentationTimeline::Resolve_CuePreviewSample에 전달하고 이 단계의 결과를 호출자에게 반환한다.
f32_t CEffect_Tool::Resolve_EffectSampleTime(const f32_t fTimelineSeconds) const
{
	if (m_ProductPreview.has_value())
	{
		const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& ProductCue = m_ProductPreview->ProductCue;
		f32_t fProductTimelineSeconds = (std::max)(0.f, fTimelineSeconds);

		if (m_bBufferedComboTestActive && m_eBufferedComboTestClass == m_ProductPreview->eCharacterClass &&
			m_iBufferedComboTestSkillId == m_ProductPreview->iSkillId)
		{
			fProductTimelineSeconds =
				(std::max)(0.f, fProductTimelineSeconds - m_fBufferedComboTestOccurrenceOffsetSeconds);
		}

		ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
		Timing.fClipSourceStartSeconds = static_cast<f32_t>(ProductCue.Clip.iSourceStartMs) * 0.001f;
		Timing.fPlayRate = ProductCue.Clip.fPlayRate;
		Timing.fCueSourceStartSeconds = static_cast<f32_t>(ProductCue.Cue.iStartMs) * 0.001f;
		Timing.fCueSourceEndSeconds = static_cast<f32_t>(ProductCue.Cue.iEndMs) * 0.001f;
		Timing.bHasCueSourceEnd = EFFECT_STOP_POLICY::CUE_END == ProductCue.Cue.eStopPolicy;
		ACTION_PRESENTATION_CUE_PREVIEW_SAMPLE Sample;

		return CActionPresentationTimeline::Resolve_CuePreviewSample(Timing, fProductTimelineSeconds, Sample)
				   ? Sample.fEffectSampleSeconds
				   : 0.f;
	}

	if (!m_ValtanProductPreview.has_value())
	{
		return (std::max)(0.f, fTimelineSeconds - static_cast<f32_t>(m_iValtanReferenceEffectStartMs) * 0.001f);
	}

	const f32_t fClipTimelineOffsetSeconds =
		static_cast<f32_t>(m_ValtanProductPreview->iOwningClipTimelineOffsetMs) * 0.001f;

	// 판단 1. 제품/연속 콤보와 발탄 단계는 각각 자기 클립의 시작 오프셋을 기준으로 표본을 구한다. 클립 시작 전 시각을 음수의 이펙트 시간으로 보내지 않는다.
	if (fTimelineSeconds < fClipTimelineOffsetSeconds)
	{
		return 0.f;
	}

	ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
	Timing.fClipSourceStartSeconds = static_cast<f32_t>(m_ValtanProductPreview->Clip.iSourceStartMs) * 0.001f;
	Timing.fPlayRate = m_ValtanProductPreview->Clip.fPlayRate;
	Timing.fCueSourceStartSeconds = static_cast<f32_t>(m_ValtanProductPreview->Cue.iSourceStartMs) * 0.001f;
	Timing.fCueSourceEndSeconds = static_cast<f32_t>(m_ValtanProductPreview->Cue.iSourceEndMs) * 0.001f;
	Timing.bHasCueSourceEnd = m_ValtanProductPreview->Cue.bHasSourceEnd;
	ACTION_PRESENTATION_CUE_PREVIEW_SAMPLE Sample;

	return CActionPresentationTimeline::Resolve_CuePreviewSample(
			   Timing,
			   (std::max)(0.f, fTimelineSeconds - fClipTimelineOffsetSeconds),
			   Sample)
			   ? Sample.fEffectSampleSeconds
			   : 0.f;
}

// 호출 위치 · CEffect_Tool::Seek_WorldPreviewWithSourceAnchorHistory
// Timing, fClipTimelineOffsetSeconds, fClampedEffectSample를 CActionPresentationTimeline::Resolve_CuePreviewTimelineTime에 전달하고 이 단계의 결과를 호출자에게 반환한다.
f32_t CEffect_Tool::Resolve_EffectTimelineTime(const f32_t fEffectSampleSeconds) const
{
	const f32_t fClampedEffectSample = (std::max)(0.f, fEffectSampleSeconds);

	// 판단 1. 이펙트 표본을 타임라인에 다시 배치할 때 제품/연속 콤보의 발생 오프셋과 발탄 전투의 기준점을 구분한다. 화면 커서가 원래 발생 위치로 돌아가게 한다.
	if (m_ProductPreview.has_value())
	{
		const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& ProductCue = m_ProductPreview->ProductCue;
		const bool_t bBufferedOccurrence = m_bBufferedComboTestActive &&
										   m_eBufferedComboTestClass == m_ProductPreview->eCharacterClass &&
										   m_iBufferedComboTestSkillId == m_ProductPreview->iSkillId;
		const f32_t fOccurrenceOffsetSeconds = bBufferedOccurrence ? m_fBufferedComboTestOccurrenceOffsetSeconds : 0.f;
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
		Timing.fClipSourceStartSeconds = static_cast<f32_t>(ProductCue.Clip.iSourceStartMs) * 0.001f;
		Timing.fPlayRate = ProductCue.Clip.fPlayRate;
		Timing.fCueSourceStartSeconds = static_cast<f32_t>(ProductCue.Cue.iStartMs) * 0.001f;
		Timing.fCueSourceEndSeconds = static_cast<f32_t>(ProductCue.Cue.iEndMs) * 0.001f;
		Timing.bHasCueSourceEnd = EFFECT_STOP_POLICY::CUE_END == ProductCue.Cue.eStopPolicy;
		f32_t fTimelineSeconds = 0.f;

		return CActionPresentationTimeline::Resolve_CuePreviewTimelineTime(
				   Timing,
				   fOccurrenceOffsetSeconds,
				   fClampedEffectSample,
				   fTimelineSeconds)
				   ? fTimelineSeconds
				   : fClampedEffectSample;
	}

	if (!m_ValtanProductPreview.has_value())
	{
		return static_cast<f32_t>(m_iValtanReferenceEffectStartMs) * 0.001f + fClampedEffectSample;
	}

	const f32_t fClipTimelineOffsetSeconds =
		static_cast<f32_t>(m_ValtanProductPreview->iOwningClipTimelineOffsetMs) * 0.001f;

	ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
	Timing.fClipSourceStartSeconds = static_cast<f32_t>(m_ValtanProductPreview->Clip.iSourceStartMs) * 0.001f;
	Timing.fPlayRate = m_ValtanProductPreview->Clip.fPlayRate;
	Timing.fCueSourceStartSeconds = static_cast<f32_t>(m_ValtanProductPreview->Cue.iSourceStartMs) * 0.001f;
	Timing.fCueSourceEndSeconds = static_cast<f32_t>(m_ValtanProductPreview->Cue.iSourceEndMs) * 0.001f;
	Timing.bHasCueSourceEnd = m_ValtanProductPreview->Cue.bHasSourceEnd;
	f32_t fTimelineSeconds = 0.f;

	return CActionPresentationTimeline::Resolve_CuePreviewTimelineTime(
			   Timing,
			   fClipTimelineOffsetSeconds,
			   fClampedEffectSample,
			   fTimelineSeconds)
			   ? fTimelineSeconds
			   : fClampedEffectSample;
}

// m_WorldPreviewDocument->Elements를 순회해 조건에 맞는 항목의 0.f를 반환한다.
f32_t CEffect_Tool::Resolve_WorldPreviewStartTime() const
{
	// 판단 1. m_WorldPreviewDocument의 멤버 Elements에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_WorldPreviewDocument || (m_Preview.eFilter != EFFECT_PREVIEW_FILTER::SOLO_SELECTED &&
									m_Preview.eFilter != EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP))
	{
		return 0.f;
	}

	vector<string> ElementIds;

	// 판단 2. ElementIds에 넣을 값은 m_WorldPreviewDocument->Elements의 각 항목에서 가져온다.
	for (const auto& Element : m_WorldPreviewDocument->Elements)
	{
		const bool bSelected = m_Preview.eFilter == EFFECT_PREVIEW_FILTER::SOLO_SELECTED
								   ? Element.strElementId == m_Preview.strPreviewIsolationElementId
								   : (!m_Preview.strPreviewIsolationGroupId.empty()
										  ? Element.strGroupId == m_Preview.strPreviewIsolationGroupId
										  : std::find(
												m_Preview.PreviewIsolationElementIds.begin(),
												m_Preview.PreviewIsolationElementIds.end(),
												Element.strElementId) != m_Preview.PreviewIsolationElementIds.end());

		if (bSelected && Is_ElementPreviewAdmitted(Element) && !Is_EffectSimulationOnlyParticle(Element))
		{
			ElementIds.push_back(Element.strElementId);
		}
	}

	uint32_t StartMs = 0u, EndMs = 0u;
	string Label, Error;

	if (!Resolve_ElementsPreviewWindow(*m_WorldPreviewDocument, ElementIds, StartMs, EndMs, Label, Error))
	{
		return 0.f;
	}

	// The selected emitter owns effect-local time. A combat-object reference
	// starts later in its boss pattern; seek both clocks to that same instant.
	return (std::clamp)(Resolve_EffectTimelineTime(static_cast<f32_t>(StartMs) * 0.001f),
						0.f,
						(std::max)(0.f, m_Preview.fDurationSeconds - 0.001f));
}

// 시각 검증과 실제 재생은 같은 카메라·본 이력을 조회한다. 두 이력은 동기 평가 동안만 유효하다.
struct CEffect_Tool::CAMERA_HISTORY final : public IEffectTransformSource
{
	CAMERA_HISTORY(const vector<TOOL_SOURCE_ANCHOR_REQUEST>& inRequests, const float4x4_t& inEffectRoot)
		: Requests{inRequests}, EffectRoot{inEffectRoot}
	{
	}

	bool_t Sample_Transform(const f32_t, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& Sample, string& Error) const override
	{
		Sample.RootWorld = EffectRoot;
		Sample.SourceAnchorWorlds.clear();

		for (const auto& Request : Requests)
		{
			float4x4_t World{};

			// 판단 1. Sample.SourceAnchorWorlds.emplace도 World를 사용하므로 먼저 Try_ResolveToolCameraAnchorWorld의 결과를
			// 확인한다. 이 경우에는 false를 반환한다.
			if (!Try_ResolveToolCameraAnchorWorld(Request.SocketLocalTransform, World))
			{
				Error = "camera_view history requires the actual scene view.";
				return false;
			}

			Sample.SourceAnchorWorlds.emplace(Request.strRuntimeAnchorSlotId, World);
		}

		Error.clear();

		return true;
	}

	const vector<TOOL_SOURCE_ANCHOR_REQUEST>& Requests;
	float4x4_t EffectRoot;
};

// 포즈를 재구성할 때 필요한 도구 참조와 이펙트 기준 행렬·소유자 방향·배율 정책을 함께 전달한다. 행렬만으로 결정할 수 없는 원본별 보정을 구별한다.
struct CEffect_Tool::POSE_HISTORY final : public IEffectTransformSource
{
	POSE_HISTORY(
		CEffect_Tool* inPTool,
		vector<CAnimationHistoricalPoseBinding>& inPoseBindings,
		vector<ACTION_PRESENTATION_CLIP_TIMING>& inClipTimings,
		vector<float>& inWallBudgets,
		const vector<TOOL_SOURCE_ANCHOR_REQUEST>& inRequests,
		vector<string>& inBoneNames,
		const float4x4_t& inEffectRoot,
		bool_t inBSingleClip,
		bool_t inBNeedsOwnerYaw,
		bool_t inBValtanScalePolicy,
		bool_t inBValtanSourceRestore,
		VALTAN_PATTERN_EFFECT_SCALE_POLICY inEValtanScalePolicy,
		const float3_t& inVValtanWorldScale,
		const float4x4_t& inActualOwnerWorld)
		: pTool{inPTool}, PoseBindings{inPoseBindings}, ClipTimings{inClipTimings}, WallBudgets{inWallBudgets},
		  Requests{inRequests}, BoneNames{inBoneNames}, EffectRoot{inEffectRoot}, bSingleClip{inBSingleClip},
		  bNeedsOwnerYaw{inBNeedsOwnerYaw}, bValtanScalePolicy{inBValtanScalePolicy},
		  bValtanSourceRestore{inBValtanSourceRestore}, eValtanScalePolicy{inEValtanScalePolicy},
		  vValtanWorldScale{inVValtanWorldScale}, ActualOwnerWorld{inActualOwnerWorld}
	{
	}

	bool_t Sample_Transform(
		const f32_t fHistoryEffectSeconds,
		EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample,
		string& strProviderError) const override
	{
		const f32_t fTimelineSeconds = pTool->Resolve_EffectTimelineTime(fHistoryEffectSeconds);
		ACTION_PRESENTATION_SAMPLE AnimationSample;
		const bool_t bMapped =
			bSingleClip && !bNeedsOwnerYaw && !bValtanSourceRestore
				? CActionPresentationTimeline::Resolve_Sample(ClipTimings, fTimelineSeconds, AnimationSample)
				: CActionPresentationTimeline::Resolve_PreviewSequenceSample(
					  ClipTimings,
					  WallBudgets,
					  fTimelineSeconds,
					  AnimationSample);

		// 판단 1. AnimationSample.iClipIndex를 PoseBindings의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (!bMapped || AnimationSample.iClipIndex >= PoseBindings.size())
		{
			strProviderError = "Source-anchor history could not resolve the authored clip timeline.";
			return false;
		}

		ANIMATION_HISTORICAL_POSE_SAMPLE PoseSample;

		// 판단 2. iClipIndex가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
		if (!CAnimationTargetService::Sample_HistoricalPose(
				PoseBindings[AnimationSample.iClipIndex],
				AnimationSample.fClipSourceTimeSeconds,
				PoseSample) ||
			PoseSample.BoneCombinedMatrices.size() != BoneNames.size())
		{
			strProviderError = "Source-anchor historical bone sampling failed.";
			return false;
		}

		EFFECT_FIXED_STEP_TRANSFORM_SAMPLE Staged;
		Staged.RootWorld = EffectRoot;
		Staged.SourceAnchorWorlds.reserve(Requests.size());
		size_t iBone = 0u;

		for (size_t iRequest = 0u; iRequest < Requests.size(); ++iRequest)
		{
			const TOOL_SOURCE_ANCHOR_REQUEST& Request = Requests[iRequest];

			// 판단 3. EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW 상태에 들어온 경우의 동작은 emplace 호출로 처리한다.
			if (Request.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
			{
				float4x4_t World{};

				// 판단 3-1. Staged.SourceAnchorWorlds.emplace도 World를 사용하므로 먼저 Try_ResolveToolCameraAnchorWorld의 결과를
				// 확인한다. 이 경우에는 false를 반환한다.
				if (!Try_ResolveToolCameraAnchorWorld(Request.SocketLocalTransform, World))
				{
					strProviderError = "camera_view history requires the actual scene view.";
					return false;
				}

				Staged.SourceAnchorWorlds.emplace(Request.strRuntimeAnchorSlotId, World);
				continue;
			}

			const size_t iBoneSample = iBone++;
			float4x4_t BoneWorld{};

			if ((bValtanScalePolicy && !bValtanSourceRestore) ||
				Request.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW)
			{
				if (!Build_ToolValtanSourceAnchorWorld(
						PoseSample.BoneCombinedMatrices[iBoneSample],
						PoseSample.RootWorld,
						eValtanScalePolicy,
						vValtanWorldScale,
						ActualOwnerWorld,
						Request.eOrientation,
						BoneWorld))
				{
					strProviderError =
						"Source-anchor history could not normalize the Valtan source bone with its cue scale policy.";
					return false;
				}
			}
			else if (Request.bNormalizeSourceImportScale)
			{
				EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC AnchorBuild;
				AnchorBuild.RawBone = PoseSample.BoneCombinedMatrices[iBoneSample];
				AnchorBuild.OwnerWorld = PoseSample.RootWorld;

				// 판단 4. XMStoreFloat4x4도 BoneWorld를 사용하므로 먼저 Build_SourceBoneAnchorWorld의 결과를 확인한다. 이 경우에는 false를
				// 반환한다.
				if (!CEffectPresentationService::Build_SourceBoneAnchorWorld(AnchorBuild, BoneWorld))
				{
					strProviderError = "Source-anchor history does not match its admitted import scale.";
					return false;
				}
			}
			else
			{
				XMStoreFloat4x4(
					&BoneWorld,
					XMLoadFloat4x4(&PoseSample.BoneCombinedMatrices[iBoneSample]) *
						XMLoadFloat4x4(&PoseSample.RootWorld));
			}

			const EFFECT_TRANSFORM_DESC& Local = Request.SocketLocalTransform;
			const matrix_t SocketLocal = XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
										 XMMatrixRotationRollPitchYaw(
											 XMConvertToRadians(Local.vRotationDegrees.x),
											 XMConvertToRadians(Local.vRotationDegrees.y),
											 XMConvertToRadians(Local.vRotationDegrees.z)) *
										 XMMatrixTranslation(Local.vPosition.x, Local.vPosition.y, Local.vPosition.z);
			float4x4_t AnchorWorld{};

			XMStoreFloat4x4(&AnchorWorld, SocketLocal * XMLoadFloat4x4(&BoneWorld));
			Staged.SourceAnchorWorlds.emplace(Request.strRuntimeAnchorSlotId, AnchorWorld);
		}

		if (Staged.SourceAnchorWorlds.size() != Requests.size())
		{
			strProviderError = "Source-anchor history produced duplicate runtime slots.";
			return false;
		}

		OutSample = std::move(Staged);
		strProviderError.clear();

		return true;
	}

	CEffect_Tool* pTool;
	vector<CAnimationHistoricalPoseBinding>& PoseBindings;
	vector<ACTION_PRESENTATION_CLIP_TIMING>& ClipTimings;
	vector<float>& WallBudgets;
	const vector<TOOL_SOURCE_ANCHOR_REQUEST>& Requests;
	vector<string>& BoneNames;
	float4x4_t EffectRoot;
	bool_t bSingleClip;
	bool_t bNeedsOwnerYaw;
	bool_t bValtanScalePolicy;
	bool_t bValtanSourceRestore;
	VALTAN_PATTERN_EFFECT_SCALE_POLICY eValtanScalePolicy;
	float3_t vValtanWorldScale;
	float4x4_t ActualOwnerWorld;
};

static bool Is_CameraOrientation(const TOOL_SOURCE_ANCHOR_REQUEST& Request)
{
	return Request.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW;
}

// 호출 위치 · CEffect_Tool::Stage_WorldPreview
// bStableRootPreview 조건이 꺼진 경우 false를 반환한다. fEffectSampleSeconds, TransformProvider, strOutError를 pObject->Set_SampleTimeWithTransformHistory에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffect_Tool::Seek_WorldPreviewWithSourceAnchorHistory(
	const shared_ptr<CEffectObject>& pObject,
	const EFFECT_DOCUMENT_DESC& Document,
	const f32_t fEffectSampleSeconds,
	string& strOutError,
	const bool_t bValidateOnly)
{
	strOutError.clear();

	// 판단 1. fEffectSampleSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if ((!bValidateOnly && nullptr == pObject) || !std::isfinite(fEffectSampleSeconds) || fEffectSampleSeconds < 0.f)
	{
		strOutError = "Effect history seek received an invalid sample request.";
		return false;
	}

	const bool_t bStableRootPreview =
		m_ProductPreview.has_value()         ? "root" == m_ProductPreview->ProductCue.Cue.strAnchorSlotId
		: m_ValtanProductPreview.has_value() ? "root" == m_ValtanProductPreview->Cue.strAnchorSlotId
											 : (EFFECT_PREVIEW_PIVOT_KIND::WORLD == m_Preview.ePreviewPivotKind ||
												EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT == m_Preview.ePreviewPivotKind);

	if (!bStableRootPreview)
	{
		strOutError = "Source-anchor history currently requires a stable root Effect pivot.";
		return false;
	}

	float4x4_t EffectRoot{};

	// 판단 2. pObject->Set_RootWorld도 EffectRoot를 사용하므로 먼저 Resolve_PreviewRoot의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Resolve_PreviewRoot(EffectRoot))
	{
		strOutError = "Effect history seek could not resolve its preview root.";
		return false;
	}

	const vector<TOOL_SOURCE_ANCHOR_REQUEST> Requests = Collect_ToolSourceAnchorRequests(Document);

	if (Requests.empty())
	{
		if (bValidateOnly)
		{
			return true;
		}

		pObject->Set_SourceAnchorWorlds({});
		pObject->Set_RootWorld(EffectRoot);
		pObject->Set_SampleTime(fEffectSampleSeconds);
		return true;
	}

	const bool_t bCameraOnly = std::all_of(Requests.begin(), Requests.end(), Is_CameraOrientation);

	if (bCameraOnly)
	{
		const CAMERA_HISTORY CameraProvider{Requests, EffectRoot};

		if (bValidateOnly)
		{
			EFFECT_FIXED_STEP_TRANSFORM_SAMPLE Sample;

			return CameraProvider.Sample_Transform(fEffectSampleSeconds, Sample, strOutError);
		}

		return pObject->Set_SampleTimeWithTransformHistory(fEffectSampleSeconds, CameraProvider, strOutError);
	}

	float4x4_t ActualOwnerWorld{};
	const bool_t bNeedsOwnerYaw =
		(ranges::find(Requests, EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW, &TOOL_SOURCE_ANCHOR_REQUEST::eOrientation) !=
		 Requests.end());

	if (bNeedsOwnerYaw && !Try_ResolveToolAttachmentOwnerWorld(ActualOwnerWorld))
	{
		strOutError = "owner_yaw history requires the actual preview owner transform.";
		return false;
	}

	if (m_SynchronizedAnimationClips.empty() || 0u == m_iSynchronizedAnimationTargetGeneration ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		strOutError = "Source-anchor history requires a synchronized animation timeline.";
		return false;
	}

	const auto pModel = CAnimationTargetService::Resolve_Model();

	// 판단 3. pModel의 멤버 Get_CurrentAnimIndex에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		strOutError = "Source-anchor history has no animation model.";
		return false;
	}

	vector<string> BoneNames;

	// 판단 4. BoneNames에 넣을 값은 Requests의 각 항목에서 가져온다.
	for (const TOOL_SOURCE_ANCHOR_REQUEST& Request : Requests)
	{
		if (Request.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
		{
			BoneNames.push_back(Request.strRuntimeBoneName);
		}
	}

	vector<CAnimationHistoricalPoseBinding> PoseBindings;
	vector<ACTION_PRESENTATION_CLIP_TIMING> ClipTimings;
	vector<float> WallBudgets;
	const bool_t bSingleClip = m_SynchronizedAnimationClips.size() == 1u;

	for (const SYNCHRONIZED_ANIMATION_CLIP& Clip : m_SynchronizedAnimationClips)
	{
		CAnimationHistoricalPoseBinding Binding;
		bool_t bPrepared = false;

		if (bSingleClip)
		{
			const uint32_t iAnimationIndex = pModel->Get_CurrentAnimIndex();
			const char* pCurrentClip = pModel->Get_AnimationName(iAnimationIndex);
			bPrepared = nullptr != pCurrentClip && Clip.strClipName == pCurrentClip &&
						CAnimationTargetService::Prepare_HistoricalPoseBinding(
							m_iSynchronizedAnimationTargetGeneration,
							iAnimationIndex,
							BoneNames,
							Binding);
		}
		else
		{
			bPrepared = CAnimationTargetService::Prepare_HistoricalClipPoseBinding(
				m_iSynchronizedAnimationTargetGeneration,
				Clip.strClipName,
				BoneNames,
				Binding);
		}

		if (!bPrepared || Binding.Get_BoneCount() != BoneNames.size())
		{
			strOutError = "Source-anchor historical clip binding failed: " + Clip.strClipName;
			return false;
		}

		ACTION_PRESENTATION_CLIP_TIMING Timing;
		Timing.fModelSourceDurationSeconds = Binding.Get_DurationSeconds();
		Timing.iPlayMs = Clip.iPlayMs;
		Timing.fPlayRate = Clip.fPlayRate;
		Timing.bLoop = Clip.bHasExplicitLoopPolicy && Clip.bLoop;
		Timing.fSourceStartSeconds = static_cast<f32_t>(Clip.iSourceStartMs) * 0.001f;
		float SourceDuration = 0.f, WallDuration = 0.f;

		if (!std::isfinite(Clip.fHoldAfterSeconds) || Clip.fHoldAfterSeconds < 0.f ||
			!CActionPresentationTimeline::Resolve_ClipDuration(Timing, SourceDuration, WallDuration))
		{
			strOutError = "Source-anchor history has an invalid clip source/wall segment: " + Clip.strClipName;
			return false;
		}

		PoseBindings.push_back(std::move(Binding));
		ClipTimings.push_back(Timing);
		WallBudgets.push_back(
			0u == Clip.iAuthoringWallMs ? WallDuration + Clip.fHoldAfterSeconds
										: static_cast<f32_t>(Clip.iAuthoringWallMs) * 0.001f);
	}

	const bool_t bValtanScalePolicy = m_ValtanProductPreview.has_value();
	const bool_t bValtanSourceRestore = bValtanScalePolicy && m_ValtanProductPreview->bEditorSourceClip;
	const VALTAN_PATTERN_EFFECT_SCALE_POLICY eValtanScalePolicy =
		bValtanScalePolicy ? m_ValtanProductPreview->Cue.eScalePolicy
						   : VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
	const float3_t vValtanWorldScale =
		bValtanScalePolicy ? m_ValtanProductPreview->Cue.vWorldScale : float3_t{1.f, 1.f, 1.f};

	const POSE_HISTORY TransformProvider{
		this,
		PoseBindings,
		ClipTimings,
		WallBudgets,
		Requests,
		BoneNames,
		EffectRoot,
		bSingleClip,
		bNeedsOwnerYaw,
		bValtanScalePolicy,
		bValtanSourceRestore,
		eValtanScalePolicy,
		vValtanWorldScale,
		ActualOwnerWorld};

	if (bValidateOnly)
	{
		// Preflight every sample before Stage_Document replaces the existing preview.
		// Use the same exact fixed-step clock as CEffectPlayback history evaluation.
		const uint64_t iSteps =
			static_cast<uint64_t>(std::floor(static_cast<f64_t>(fEffectSampleSeconds) * 60.0 + 1.0e-9));

		for (uint64_t iStep = 0u; iStep <= iSteps; ++iStep)
		{
			EFFECT_FIXED_STEP_TRANSFORM_SAMPLE Sample;

			if (!TransformProvider
					 .Sample_Transform(static_cast<f32_t>(static_cast<f64_t>(iStep) / 60.0), Sample, strOutError))
			{
				return false;
			}
		}

		EFFECT_FIXED_STEP_TRANSFORM_SAMPLE FinalSample;

		return TransformProvider.Sample_Transform(fEffectSampleSeconds, FinalSample, strOutError);
	}

	return pObject->Set_SampleTimeWithTransformHistory(fEffectSampleSeconds, TransformProvider, strOutError);
}

// 호출 위치 · CEffect_Tool::Try_PlayBufferedComboTest
// Timing, Sample를 CActionPresentationTimeline::Resolve_CuePreviewSample에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffect_Tool::Is_ProductCueVisible(const f32_t fTimelineSeconds) const
{
	if (m_ProductPreview.has_value())
	{
		const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& ProductCue = m_ProductPreview->ProductCue;
		f32_t fProductTimelineSeconds = (std::max)(0.f, fTimelineSeconds);

		if (m_bBufferedComboTestActive && m_eBufferedComboTestClass == m_ProductPreview->eCharacterClass &&
			m_iBufferedComboTestSkillId == m_ProductPreview->iSkillId)
		{
			// 판단 1. 연속 콤보의 발생 전 시각에는 큐를 숨긴다. 발탄 전투에서는 실제 스테이지 길이와 해당 큐 표본의 가시성도 만족해야 표시한다.
			if (fProductTimelineSeconds + 0.0001f < m_fBufferedComboTestOccurrenceOffsetSeconds)
			{
				return false;
			}

			fProductTimelineSeconds =
				(std::max)(0.f, fProductTimelineSeconds - m_fBufferedComboTestOccurrenceOffsetSeconds);
		}

		ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
		Timing.fClipSourceStartSeconds = static_cast<f32_t>(ProductCue.Clip.iSourceStartMs) * 0.001f;
		Timing.fPlayRate = ProductCue.Clip.fPlayRate;
		Timing.fCueSourceStartSeconds = static_cast<f32_t>(ProductCue.Cue.iStartMs) * 0.001f;
		Timing.fCueSourceEndSeconds = static_cast<f32_t>(ProductCue.Cue.iEndMs) * 0.001f;
		Timing.bHasCueSourceEnd = EFFECT_STOP_POLICY::CUE_END == ProductCue.Cue.eStopPolicy;
		ACTION_PRESENTATION_CUE_PREVIEW_SAMPLE Sample;

		return CActionPresentationTimeline::Resolve_CuePreviewSample(Timing, fProductTimelineSeconds, Sample) &&
			   Sample.bVisible;
	}

	if (!m_ValtanProductPreview.has_value())
	{
		return fTimelineSeconds * 1000.f + 0.5f >= static_cast<f32_t>(m_iValtanReferenceEffectStartMs);
	}

	const f32_t fTimelineMs = fTimelineSeconds * 1000.f;
	const f32_t fStageStartMs = static_cast<f32_t>(m_ValtanProductPreview->iOwningStageTimelineOffsetMs);
	const f32_t fClipStartMs = static_cast<f32_t>(m_ValtanProductPreview->iOwningClipTimelineOffsetMs);

	if (0u == m_ValtanProductPreview->Cue.iStageDurationMs || fTimelineMs + 0.5f < fStageStartMs ||
		fTimelineMs + 0.5f < fClipStartMs)
	{
		return false;
	}

	/* Product runtime retains NATURAL boss-action Effects when the Server
	   advances to the next stage.  Do not clamp those previews to their owner
	   stage: the Effect document's own lifetime may intentionally cover a
	   following semantic stage (the unified INNER -> OUTER donut does).  A
	   CUE_END source window remains bounded by Resolve_CuePreviewSample below. */

	ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
	Timing.fClipSourceStartSeconds = static_cast<f32_t>(m_ValtanProductPreview->Clip.iSourceStartMs) * 0.001f;
	Timing.fPlayRate = m_ValtanProductPreview->Clip.fPlayRate;
	Timing.fCueSourceStartSeconds = static_cast<f32_t>(m_ValtanProductPreview->Cue.iSourceStartMs) * 0.001f;
	Timing.fCueSourceEndSeconds = static_cast<f32_t>(m_ValtanProductPreview->Cue.iSourceEndMs) * 0.001f;
	Timing.bHasCueSourceEnd = m_ValtanProductPreview->Cue.bHasSourceEnd;
	ACTION_PRESENTATION_CUE_PREVIEW_SAMPLE Sample;

	return CActionPresentationTimeline::Resolve_CuePreviewSample(
			   Timing,
			   (std::max)(0.f, fTimelineSeconds - fClipStartMs * 0.001f),
			   Sample) &&
		   Sample.bVisible;
}

bool CEffect_Tool::Report_ValtanRestoreFailure(string& strOutError, string Reason)
{
	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	// 판단 1. pObject의 참조를 얻은 경우에만 멤버 Set_Playing에 접근한다.
	if (nullptr != pObject)
	{
		pObject->Set_Playing(false);
		pObject->Set_Visible(false);
	}

	Set_SynchronizedAnimationPaused(true);
	m_Preview.bPlaying = false;
	m_Preview.bPreviewVisibleRequested = false;
	strOutError = std::move(Reason);
	m_Preview.strStatus = "Exact Valtan Product preview restore failed: " + strOutError;

	return false;
}

// 호출 위치 · CEffect_Tool::Try_PlayBufferedComboTest
// Preview가 설정되지 않은 경우 true를 반환한다. Preview 값을 m_ValtanProductPreview에 기록한다. 0.f 값을 m_fProductCueActionFacingYawDegrees에 대응시켜 기록한다.
bool_t CEffect_Tool::Restore_ValtanProductPreviewPlayback(
	const optional<VALTAN_PRODUCT_PREVIEW>& Preview,
	const f32_t fTimelineSeconds,
	const f32_t fDurationSeconds,
	const bool_t bPlaying,
	const bool_t bVisibleRequested,
	const float4x4_t& SnapshotRoot,
	const bool_t bSnapshotCaptured,
	string& strOutError)
{
	strOutError.clear();

	// 판단 1. Preview의 멤버 Cue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Preview.has_value())
	{
		return true;
	}

	const EFFECT_DOCUMENT_DESC* pRestoreDocument = nullptr;

	if (m_ActiveDocument.has_value() && m_ActiveDocument->strEffectAssetId == Preview->Cue.strEffectAssetId)
	{
		pRestoreDocument = &*m_ActiveDocument;
	}
	else if (
		m_SourcePreviewDocument.has_value() &&
		m_SourcePreviewDocument->strEffectAssetId == Preview->Cue.strEffectAssetId)
	{
		pRestoreDocument = &*m_SourcePreviewDocument;
	}

	if (nullptr == pRestoreDocument)
	{
		strOutError = "the exact Valtan Effect document is no longer active";
		return false;
	}

	m_ProductPreview.reset();
	m_ValtanProductPreview = Preview;
	m_Preview.fDurationSeconds = (std::max)(0.f, fDurationSeconds);
	m_Preview.fTimeSeconds = (std::clamp)(fTimelineSeconds, 0.f, m_Preview.fDurationSeconds);
	m_Preview.bPlaying = bPlaying;
	m_Preview.bPreviewVisibleRequested = bVisibleRequested;
	m_ProductCueSnapshotRoot = SnapshotRoot;
	m_bProductCueSnapshotCaptured = bSnapshotCaptured;
	m_fProductCueActionFacingYawDegrees = 0.f;
	m_bProductCueActionFacingCaptured = false;
	/* Rebuild document-owned boss state first. This restores the exact 420633
	   transform-history preparation when the selected document owns it. The v2
	   occurrence then replaces the legacy clip with its exact source segment. */
	Synchronize_LoadedSkillPreview();

	if (!Play_ValtanStageSequence(Preview->TimelineClips))
	{
		return Report_ValtanRestoreFailure(strOutError, "the exact full animation timeline could not be staged");
	}

	Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);

	if (m_Preview.bPlaying)
	{
		Update_SynchronizedAnimationSequence();
	}

	Set_SynchronizedAnimationPaused(!m_Preview.bPlaying);

	if (!Stage_WorldPreview(*pRestoreDocument))
	{
		return Report_ValtanRestoreFailure(
			strOutError,
			"the exact Effect document could not be staged: " + m_Preview.strStatus);
	}

	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	if (nullptr == pObject)
	{
		return Report_ValtanRestoreFailure(strOutError, "the restored EffectObject is unavailable");
	}

	const f32_t fEffectSampleSeconds = Resolve_EffectSampleTime(m_Preview.fTimeSeconds);

	if (m_bValtanBossPatternTransformHistoryRequired)
	{
		if (!m_bValtanBossPatternTransformHistoryActive)
		{
			return Report_ValtanRestoreFailure(strOutError, "the exact Valtan transform history is unavailable");
		}

		string TransformError;

		if (!Seek_ValtanBossPatternTransformHistory(pObject, fEffectSampleSeconds, TransformError))
		{
			return Report_ValtanRestoreFailure(
				strOutError,
				"the exact Valtan transform-history sample failed: " + TransformError);
		}
	}
	else
	{
		string HistoryError;

		if (!Seek_WorldPreviewWithSourceAnchorHistory(pObject, *pRestoreDocument, fEffectSampleSeconds, HistoryError))
		{
			return Report_ValtanRestoreFailure(
				strOutError,
				"the source-anchor history could not be restored: " + HistoryError);
		}
	}

	/* Effect Tool owns this wall clock, so the EffectObject remains autonomous
	   playback-off while Tool and animation play/pause state are restored. */
	pObject->Set_Playing(false);
	pObject->Set_Visible(m_Preview.bPreviewVisibleRequested && Is_ProductCueVisible(m_Preview.fTimeSeconds));
	Set_SynchronizedAnimationPaused(!m_Preview.bPlaying);

	return true;
}

// m_PlayerPreviewCueCandidates를 비우고 m_iPlayerPreviewCueCandidateIndex 값을 0u로 되돌린다.
void CEffect_Tool::Clear_ProductCuePreview()
{
	Reset_BufferedComboTest();
	m_ProductPreview.reset();
	m_ValtanProductPreview.reset();
	m_iValtanWorldOwnerStageDurationMs = 0u;
	m_iValtanReferenceEffectStartMs = 0u;
	m_SourcePreviewDocument.reset();
	m_PlayerPreviewCueCandidates.clear();
	m_iPlayerPreviewCueCandidateIndex = 0u;
	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();
	m_Preview.PreviewIsolationElementIds.clear();
	Reset_ProductCueSnapshot();
}

// m_bProductCueActionFacingCaptured를 false로 되돌린다.
void CEffect_Tool::Reset_ProductCueSnapshot()
{
	m_ProductCueSnapshotRoot = Identity_Matrix();
	m_bProductCueSnapshotCaptured = false;
	m_fProductCueActionFacingYawDegrees = 0.f;
	m_bProductCueActionFacingCaptured = false;
}

void CEffect_Tool::Start_WorldPreviewFromBeginning()
{
	// Detail Apply/Save also uses this helper. Movie edits must keep its cursor.
	if (Has_ClassMovieContext())
	{
		return;
	}

	// Resource preparation in the UI frame must not consume a short Solo
	// effect's lifetime before its first playback update.
	m_Preview.bSkipNextWorldPreviewDelta = true;

	if (m_Sequencer.pSequencer && m_ActiveDocument && !m_ProductPreview &&
		((m_ActiveDocument->strEffectAssetId.starts_with("effect.valtan.action.") &&
		  m_ActiveDocument->strEffectAssetId.ends_with(".full.restore")) ||
		 Is_SequencerRecoveryEffectAssetId(m_ActiveDocument->strEffectAssetId) ||
		 Is_SceneAnchoredEffectAssetId(m_ActiveDocument->strEffectAssetId)) &&
		m_Preview.eFilter == EFFECT_PREVIEW_FILTER::SOLO_SELECTED)
	{
		if (Try_PreviewElementTimeline(m_Preview.strPreviewIsolationElementId))
		{
			m_Sequencer.pSequencer->Pause(false);
		}

		return;
	}

	if (m_ActiveDocument && !m_ProductPreview &&
		((m_ActiveDocument->strEffectAssetId.starts_with("effect.valtan.action.") &&
		  m_ActiveDocument->strEffectAssetId.ends_with(".full.restore")) ||
		 Is_SequencerRecoveryEffectAssetId(m_ActiveDocument->strEffectAssetId) ||
		 Is_SceneAnchoredEffectAssetId(m_ActiveDocument->strEffectAssetId)) &&
		m_Preview.eFilter == EFFECT_PREVIEW_FILTER::COMPLETE)
	{
		(void)Try_PlayRecoveryEffect();
		return;
	}

	string FreshnessStatus;

	if (!Validate_ActiveRegistryBoundTestFreshness(FreshnessStatus))
	{
		Release_WorldPreview(true);
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.strStatus = "Play rejected: registry-bound test source freshness failed. " + FreshnessStatus;
		return;
	}

	if (m_ValtanCombatObjectIndependentPreview.has_value())
	{
		m_Preview.fTimeSeconds = 0.f;

		if (!Prepare_ValtanStandaloneEffectTarget() || !Sync_ValtanCombatObjectIndependentPreview(true))
		{
			const string Failure =
				m_Preview.strStatus.empty() ? m_Preview.strPreviewAnimationStatus : m_Preview.strStatus;

			Release_WorldPreview(true);
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = false;
			m_Preview.strStatus =
				Failure.empty() ? "Independent combat-object restart lost its locked IDLE target." : Failure;
		}
		else
		{
			m_Preview.bPreviewVisibleRequested = true;
			m_Preview.bPlaying = true;
		}

		return;
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT == m_eActiveDocumentPreviewIntent &&
		!Prepare_ActiveValtanPatternDraftTimeline(false))
	{
		Release_WorldPreview(true);
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.strStatus = m_Preview.strPreviewAnimationStatus;
		return;
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT == m_eActiveDocumentPreviewIntent &&
		!Prepare_ValtanStandaloneEffectTarget())
	{
		/* 재시작할 때 미리보기 대상을 다시 확정한다. 발탄 전용 고정 대상을 복원할 수
		   없으면 기존 장면 플레이어의 루트를 재사용하지 않고 미리보기를 종료한다. */
		Release_WorldPreview(true);
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.strStatus = m_Preview.strPreviewAnimationStatus;
		return;
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT == m_eActiveDocumentPreviewIntent &&
		!Update_StaticAreaPreviewRoot())
	{
		Release_WorldPreview(true);
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.strStatus = "Static Area placement restart refused a missing typed transform.";
		return;
	}

	m_Preview.fTimeSeconds = Resolve_WorldPreviewStartTime();
	Reset_ProductCueSnapshot();

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT != m_eActiveDocumentPreviewIntent)
	{
		Restart_SynchronizedAnimationSequence();
	}

	shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	if (nullptr == pObject && (m_SourcePreviewDocument.has_value() || m_ActiveDocument.has_value()) &&
		Stage_WorldPreview())
	{
		pObject = m_pWorldPreviewObject.lock();
	}

	// 판단 1. pObject의 멤버 Set_Playing에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pObject)
	{
		if (m_bReconstructedSourceRuntimeActive)
		{
			Set_SynchronizedAnimationPaused(true);
			Reset_SynchronizedAnimationSequence();
			m_bReconstructedSourceRuntimeActive = false;
			Reset_ReconstructedSourceRuntimeTimeline();
		}

		m_Preview.bPlaying = false;
		return;
	}

	if (m_bReconstructedSourceRuntimeActive)
	{
		Set_SynchronizedAnimationPaused(true);
		Reset_ReconstructedSourceRuntimeTimeline();

		if (!Prepare_ReconstructedSourceRuntimeTransformHistory())
		{
			pObject->Set_Playing(false);
			pObject->Set_Visible(false);
			Reset_SynchronizedAnimationSequence();
			m_bReconstructedSourceRuntimeActive = false;
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = false;
			m_Preview.strStatus =
				"Artist F restart historical anchor preparation failed: " + m_Preview.strPreviewAnimationStatus;
			return;
		}

		const SOURCE_HISTORY TransformProvider{*this};
		string Error;

		if (!pObject->Set_SampleTimeWithTransformHistory(0.f, TransformProvider, Error))
		{
			pObject->Set_Playing(false);
			pObject->Set_Visible(false);
			Set_SynchronizedAnimationPaused(true);
			Reset_SynchronizedAnimationSequence();
			m_bReconstructedSourceRuntimeActive = false;
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = false;
			m_Preview.strStatus = "Artist F restart historical zero-frame failed: " + Error;
			return;
		}

		m_bReconstructedSourceRuntimeStartPending = true;
		m_Preview.bPreviewVisibleRequested = true;
		m_Preview.bPlaying = true;
		pObject->Set_Playing(false);
		pObject->Set_Visible(false);
		m_Preview.strStatus =
			"Artist Core F (33) restart prepared at synchronized time zero; playback starts on the next update.";
		return;
	}

	if (m_bValtanBossPatternTransformHistoryRequired)
	{
		if (!m_bValtanBossPatternTransformHistoryActive)
		{
			pObject->Set_Playing(false);
			pObject->Set_Visible(false);
			Set_SynchronizedAnimationPaused(true);
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = false;
			m_Preview.strStatus = "Valtan 420633 preview refused a missing exact b_effectroot history binding.";
			return;
		}

		string TransformError;
		pObject->Reset();

		if (!Seek_ValtanBossPatternTransformHistory(pObject, 0.f, TransformError))
		{
			pObject->Set_Playing(false);
			pObject->Set_Visible(false);
			Set_SynchronizedAnimationPaused(true);
			m_bValtanBossPatternTransformHistoryActive = false;
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = false;
			m_Preview.strStatus = "Valtan 420633 zero-frame anchor history failed: " + TransformError;
			return;
		}

		m_Preview.bPreviewVisibleRequested = true;
		m_Preview.bPlaying = true;
		pObject->Set_Visible(true);
		m_Preview.strStatus = "Valtan 420633 restart prepared with exact B_EffectRoot / b_effectroot history.";
		return;
	}

	float4x4_t TargetRoot{};
	const bool_t bRootResolved = Resolve_PreviewRoot(TargetRoot);

	if (bRootResolved)
	{
		pObject->Set_RootWorld(TargetRoot);
	}

	pObject->Set_Visible(bRootResolved && Is_ProductCueVisible(m_Preview.fTimeSeconds));
	pObject->Reset();
	pObject->Set_SampleTime(Resolve_EffectSampleTime(m_Preview.fTimeSeconds));
	m_Preview.bPreviewVisibleRequested = true;
	m_Preview.bPlaying = true;

	if (m_Preview.fTimeSeconds > 0.f)
	{
		Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);
	}
}

auto CEffect_Tool::Owns_PreviewDocument(const string& DocumentAssetId, const string_view ProductAssetId)
{
	return !ProductAssetId.empty() &&
		   (ProductAssetId == DocumentAssetId || Unified_CandidateAssetId(ProductAssetId) == DocumentAssetId);
}

// pPreviewDocument가 null인 경우 이 단계에서 반환한다. m_PlayerPreviewCueCandidates에 보관한 항목을 비운다. Clip 항목을 m_SynchronizedAnimationClips 끝에 추가해 수집한 순서를 보존한다.
void CEffect_Tool::Synchronize_LoadedSkillPreview()
{
	const EFFECT_DOCUMENT_DESC* requestedDocument = m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value()
														? &*m_SourcePreviewDocument
														: (m_ActiveDocument.has_value() ? &*m_ActiveDocument : nullptr);

	if (!requestedDocument || (requestedDocument->strEffectAssetId != "effect.kouku.cardmaze.q" &&
							   requestedDocument->strEffectAssetId != "effect.kouku.cardmaze.lmb"))
	{
		// A tool-local preview has no Server snapshot to restore its normal weapon.
		const auto target = CAnimationTargetService::Resolve_Character();

		if (m_pCharacterPreviewPanel && m_pCharacterPreviewPanel->Is_PreviewActive() && target &&
			target != CAnimationTargetService::Resolve_SceneCharacter())
		{
			(void)target->Apply_MazePresentation(false);
		}
	}

	if (m_ValtanCombatObjectIndependentPreview.has_value())
	{
		m_Preview.strPreviewAnimationStatus =
			"Valtan IDLE remains paused; combat-object lifecycle playback owns the local preview clock.";
		return;
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT == m_eActiveDocumentPreviewIntent)
	{
		if (!Prepare_ActiveValtanPatternDraftTimeline(true))
		{
			Release_WorldPreview(true);
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = false;
			m_Preview.strStatus = m_Preview.strPreviewAnimationStatus;
		}

		return;
	}

	// 판단 1. EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT 상태에 들어온 경우의 동작은
	// Prepare_ValtanStandaloneEffectTarget 호출로 처리한다.
	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT == m_eActiveDocumentPreviewIntent)
	{
		/* Editing, Save, Reload, and preview-filter paths may all request a
		   resynchronization. A standalone Valtan Effect remains animation-free
		   for the complete lifetime of the active document. */
		(void)Prepare_ValtanStandaloneEffectTarget();
		return;
	}

	if (EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT == m_eActiveDocumentPreviewIntent)
	{
		Reset_SynchronizedAnimationSequence();
		Reset_ValtanBossPatternTransformHistory();
		m_PlayerPreviewCueCandidates.clear();
		m_iPlayerPreviewCueCandidateIndex = 0u;
		m_Preview.strPreviewAnimationStatus =
			"Static Area placement preview is world-root owned and has no actor animation.";
		(void)Update_StaticAreaPreviewRoot();
		return;
	}

	Reset_SynchronizedAnimationSequence();
	Reset_ValtanBossPatternTransformHistory();
	m_PlayerPreviewCueCandidates.clear();
	m_iPlayerPreviewCueCandidateIndex = 0u;
	m_Preview.strPreviewAnimationStatus.clear();

	const EFFECT_DOCUMENT_DESC* pPreviewDocument = m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value()
													   ? &*m_SourcePreviewDocument
													   : (m_ActiveDocument.has_value() ? &*m_ActiveDocument : nullptr);

	// 판단 2. pPreviewDocument의 멤버 strEffectAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPreviewDocument)
	{
		return;
	}

	if (pPreviewDocument->strEffectAssetId == "effect.kouku.cardmaze.q" ||
		pPreviewDocument->strEffectAssetId == "effect.kouku.cardmaze.lmb")
	{
		(void)Try_PreviewMazeSkill(pPreviewDocument->strEffectAssetId == "effect.kouku.cardmaze.q");
		return;
	}

	/* Boss pattern Effects are action-owned rather than PlayerSkills-owned.
	   Resolve them before the playable catalog join so Model View can stage the
	   real Valtan model and exact authored action clip without a hard-coded
	   effect-to-clip switch. */
	BOSS_PATTERN_EFFECT_BINDING_DOCUMENT BossEffectBindings;
	string BossEffectStatus;
	const std::filesystem::path BossEffectPath = CValtanPatternEffectBindingDocument::Resolve_Path("Valtan");
	ifstream BossEffectInput(BossEffectPath, std::ios::binary);

	if (BossEffectInput)
	{
		const string BossEffectText{std::istreambuf_iterator<char>(BossEffectInput), std::istreambuf_iterator<char>()};

		if (CValtanPatternEffectBindingDocument::Parse_Text(BossEffectText, BossEffectBindings, BossEffectStatus))
		{
			auto BossBinding = BossEffectBindings.Bindings.begin();

			for (; BossBinding != BossEffectBindings.Bindings.end(); ++BossBinding)
			{
				const auto& Candidate = *BossBinding;

				if (Candidate.strEffectAssetId == pPreviewDocument->strEffectAssetId ||
					Matches_ValtanExactHistoryBinding(
						Candidate.strBindingId,
						Candidate.strEffectAssetId,
						pPreviewDocument->strEffectAssetId))
				{
					break;
				}
			}

			// 판단 3. BossBinding가 BossEffectBindings.Bindings의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (BossBinding != BossEffectBindings.Bindings.end())
			{
				const bool_t bRequiresExactTransformHistory = Matches_ValtanExactHistoryBinding(
					BossBinding->strBindingId,
					BossBinding->strEffectAssetId,
					pPreviewDocument->strEffectAssetId);

				if (bRequiresExactTransformHistory)
				{
					m_bValtanBossPatternTransformHistoryRequired = true;
					m_strValtanBossPatternPreviewEffectAssetId = pPreviewDocument->strEffectAssetId;
				}

				constexpr const char_t* BOSS_PREVIEW_ASSET = VALTAN_ANIMATION_ASSET_NAME;

				if (CAnimationTargetService::Resolve_AssetName() != BOSS_PREVIEW_ASSET &&
					!m_pCharacterPreviewPanel->Select_TargetAsset(BOSS_PREVIEW_ASSET))
				{
					m_Preview.strPreviewAnimationStatus =
						"Valtan Effect is loaded, but the boss model could not be staged.";
					return;
				}

				const shared_ptr<Engine::CModel> pBossModel = CAnimationTargetService::Resolve_Model();

				if (nullptr == pBossModel || !CValtanPatternEffectBindingDocument::Validate(
												 BossEffectBindings,
												 "BOSS_VALTAN",
												 Collect_AnimationClipNames(pBossModel),
												 BossEffectStatus))
				{
					m_Preview.strPreviewAnimationStatus = "Valtan Effect binding was not applied: " + BossEffectStatus;
					return;
				}

				BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT AnimationBindings;
				string AnimationStatus;

				if (!CValtanPatternAnimationBindingDocument::Load(
						"Valtan",
						"BOSS_VALTAN",
						Collect_AnimationClipNames(pBossModel),
						AnimationBindings,
						AnimationStatus))
				{
					m_Preview.strPreviewAnimationStatus = "Valtan Effect animation was not applied: " + AnimationStatus;
					return;
				}

				const auto AnimationBinding = ranges::find(
					AnimationBindings.Bindings,
					BossBinding->strActionId,
					&BOSS_PATTERN_ANIMATION_BINDING::strActionId);

				if (AnimationBinding == AnimationBindings.Bindings.end() ||
					AnimationBinding->Clips.end() == std::find(
														 AnimationBinding->Clips.begin(),
														 AnimationBinding->Clips.end(),
														 BossBinding->strRuntimeClipName))
				{
					m_Preview.strPreviewAnimationStatus =
						"Valtan Effect action/clip binding drifted; preview failed closed.";
					return;
				}

				m_SynchronizedAnimationClips = {{BossBinding->strRuntimeClipName, 0u, 1.f}};
				m_iSynchronizedAnimationClipIndex = 0u;
				m_iSynchronizedAnimationLoopEpoch = 0u;
				m_iSynchronizedAnimationTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();

				if (!pBossModel->Start_Animation(BossBinding->strRuntimeClipName.c_str(), m_Preview.bLoop))
				{
					Reset_SynchronizedAnimationSequence();
					m_Preview.strPreviewAnimationStatus =
						"Valtan Effect clip could not be started: " + BossBinding->strRuntimeClipName;
					return;
				}

				pBossModel->Set_AnimationSpeed(1.f);
				pBossModel->Set_AnimPaused(false);

				if (bRequiresExactTransformHistory)
				{
					string TransformHistoryError;

					if (!Prepare_ValtanBossPatternTransformHistory(
							*BossBinding,
							*pPreviewDocument,
							TransformHistoryError))
					{
						pBossModel->Set_AnimPaused(true);
						m_Preview.strPreviewAnimationStatus =
							"Valtan Effect exact follow anchor was not staged: " + TransformHistoryError;
						return;
					}
				}

				m_Preview.strPreviewAnimationStatus =
					"Boss pattern animation synced: " + BossBinding->strPatternId + " / " + BossBinding->strActionId +
					" -> " + BossBinding->strRuntimeClipName + " | " + BossBinding->strProductAdmissionStatus;
				return;
			}
		}
	}

	string CatalogStatus;
	const bool_t bCatalogAvailable = Ensure_PlayerSkillCatalog(CatalogStatus);
	const vector<PLAYER_SKILL_DEFINITION>& Skills = CPlayerSkillCatalog::Get_Skills();
	auto Skill = m_ProductPreview.has_value()
					 ? Find_PreviewSkill(Skills, m_ProductPreview->eCharacterClass, m_ProductPreview->iSkillId)
					 : ranges::find(Skills, pPreviewDocument->strEffectAssetId, &PLAYER_SKILL_DEFINITION::strEffectId);

	if (!m_ProductPreview.has_value() && Skill == Skills.end() &&
		(pPreviewDocument->strEffectAssetId == ARTIST_F_UNIFIED_EFFECT_ASSET_ID ||
		 pPreviewDocument->strEffectAssetId == DIMENSION_MASTER_T_UNIFIED_EFFECT_ASSET_ID))
	{
		const bool_t bArtistFUnified = pPreviewDocument->strEffectAssetId == ARTIST_F_UNIFIED_EFFECT_ASSET_ID;
		const CHARACTER_CLASS_ID eUnifiedClass = bArtistFUnified ? LostArk::Shared::CHARACTER_CLASS_ID::ARTIST
																 : LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER;
		const uint32_t iUnifiedSkillId = bArtistFUnified ? ARTIST_F_CORE_SKILL_ID : DIMENSION_MASTER_T_SKILL_ID;
		Skill = Find_PreviewSkill(Skills, eUnifiedClass, iUnifiedSkillId);
	}

	if (!m_ProductPreview.has_value() && Skill == Skills.end())
	{
		const string& DocumentAssetId = pPreviewDocument->strEffectAssetId;

		auto Owner = m_AllEffectsView.Skills.begin();

		for (; Owner != m_AllEffectsView.Skills.end(); ++Owner)
		{
			if (Owns_PreviewDocument(DocumentAssetId, Owner->Skill.strEffectId))
			{
				break;
			}

			bool hasCue = false;

			for (const auto& Cue : Owner->ProductCues)
			{
				if (Owns_PreviewDocument(DocumentAssetId, Cue.Cue.strEffectAssetId))
				{
					hasCue = true;
					break;
				}
			}

			if (hasCue)
			{
				break;
			}
		}

		if (Owner != m_AllEffectsView.Skills.end())
		{
			Skill = Find_PreviewSkill(Skills, Owner->Skill.eCharacterClass, Owner->Skill.iSkillId);
		}
	}

	if (!m_ProductPreview.has_value() && Skill == Skills.end())
	{
		const string& DocumentAssetId = pPreviewDocument->strEffectAssetId;
		const auto CandidateOwner = ranges::find(
			m_UnifiedCandidateBindings,
			DocumentAssetId,
			&UNIFIED_EFFECT_CANDIDATE_BINDING::strEffectAssetId);

		if (CandidateOwner != m_UnifiedCandidateBindings.end())
		{
			Skill = Find_PreviewSkill(Skills, CandidateOwner->eCharacterClass, CandidateOwner->iSkillId);
		}
	}

	if (!m_ProductPreview.has_value() && Skill == Skills.end() &&
		string::npos != pPreviewDocument->strEffectAssetId.find("restoration-candidate"))
	{
		Skill = Skills.begin();

		for (; Skill != Skills.end(); ++Skill)
		{
			const auto& Candidate = *Skill;

			if (!Candidate.strEffectId.empty() &&
				pPreviewDocument->strEffectAssetId.starts_with(Candidate.strEffectId + "."))
			{
				break;
			}
		}
	}

	if (Skill == Skills.end())
	{
		m_Preview.strPreviewAnimationStatus =
			bCatalogAvailable ? "No PlayerSkills row owns this Effect; animation was left unchanged."
							  : "PlayerSkills refresh failed; animation was left unchanged: " + CatalogStatus;
		return;
	}

	if (m_ProductPreview.has_value() &&
		pPreviewDocument->strEffectAssetId != m_ProductPreview->ProductCue.Cue.strEffectAssetId)
	{
		m_Preview.strPreviewAnimationStatus = "Product animation sync rejected a stale cue/document pairing.";
		return;
	}

	m_AllEffectsView.playerClass = Skill->eCharacterClass;
	Select_AuthoringDomainForClass(Skill->eCharacterClass);

	const char* pAnimationAsset = Animation_AssetName(Skill->eCharacterClass);

	if (nullptr == pAnimationAsset)
	{
		m_Preview.strPreviewAnimationStatus = "The loaded Effect has no admitted playable class target.";
		return;
	}

	const string CurrentAsset = CAnimationTargetService::Resolve_AssetName();

	if (CurrentAsset != pAnimationAsset && !m_pCharacterPreviewPanel->Select_TargetAsset(pAnimationAsset))
	{
		m_Preview.strPreviewAnimationStatus = "Effect is playing on the current target; the matching class model "
											  "could not be staged.";
		return;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	if (nullptr == pModel)
	{
		m_Preview.strPreviewAnimationStatus = "Effect is loaded, but no animation model target is available.";
		return;
	}

	ANIMATION_SKILL_BINDING_DOCUMENT Bindings;
	string BindingStatus;
	const vector<string> AvailableClips = Collect_AnimationClipNames(pModel);

	if (!CAnimationSkillBindingDocument::Load(
			pAnimationAsset,
			Skill->eCharacterClass,
			Skills,
			AvailableClips,
			Bindings,
			BindingStatus))
	{
		m_Preview.strPreviewAnimationStatus =
			"Effect is playing; skill animation binding was not applied: " + BindingStatus;
		return;
	}

	const auto Binding = ranges::find(Bindings.Bindings, Skill->iSkillId, &ANIMATION_SKILL_BINDING::iSkillId);

	if (Binding == Bindings.Bindings.end() || Binding->Stages.empty())
	{
		m_Preview.strPreviewAnimationStatus = "Effect is playing; its first bound animation clip is unavailable.";
		return;
	}

	const bool_t bSavedPlayerDirectAuthored = EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource &&
											  m_ActiveDocument.has_value() && pPreviewDocument == &*m_ActiveDocument;

	if (bSavedPlayerDirectAuthored)
	{
		const std::filesystem::path EventPath = CProjectDataRoot::Resolve(
			std::filesystem::path(L"Animation") / L"Authored" / std::filesystem::path(pAnimationAsset) /
			(std::filesystem::path(pAnimationAsset).wstring() + L".animevents"));
		string EventText;
		string CandidateStatus;
		ANIMATION_EFFECT_CUE_DOCUMENT CueDocument;

		if (!Read_TextFile(EventPath, EventText, CandidateStatus) ||
			!CAnimationEffectCueDocument::Load_FromText(
				pAnimationAsset,
				EventText,
				AvailableClips,
				CueDocument,
				CandidateStatus,
				true) ||
			!CAnimationEffectCueDocument::Resolve_PreviewCandidates(
				*Binding,
				CueDocument.Cues,
				pPreviewDocument->strEffectAssetId,
				m_PlayerPreviewCueCandidates,
				CandidateStatus))
		{
			m_ProductPreview.reset();
			m_SourcePreviewDocument.reset();
			Recalculate_PreviewDuration(*m_ActiveDocument);
			m_Preview.strPreviewAnimationStatus = "Saved Player Effect has no exact Product cue mapping; "
												  "full skill-chain preview was refused: " +
												  CandidateStatus;
			return;
		}

		size_t iSelectedCandidate = 0u;

		if (m_ProductPreview.has_value())
		{
			const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Selected = m_ProductPreview->ProductCue;
			auto Match = m_PlayerPreviewCueCandidates.begin();

			for (; Match != m_PlayerPreviewCueCandidates.end(); ++Match)
			{
				const auto& Candidate = *Match;

				if (Candidate.iStageIndex == Selected.iStageIndex &&
					Candidate.iStageClipIndex == Selected.iStageClipIndex &&
					Candidate.Cue.strClipName == Selected.Cue.strClipName &&
					Candidate.Cue.iStartMs == Selected.Cue.iStartMs &&
					Candidate.Cue.strEffectAssetId == Selected.Cue.strEffectAssetId)
				{
					break;
				}
			}

			if (Match != m_PlayerPreviewCueCandidates.end())
			{
				iSelectedCandidate = static_cast<size_t>(std::distance(m_PlayerPreviewCueCandidates.begin(), Match));
			}
		}

		m_iPlayerPreviewCueCandidateIndex = iSelectedCandidate;

		const ANIMATION_EFFECT_PREVIEW_CANDIDATE& Candidate = m_PlayerPreviewCueCandidates[iSelectedCandidate];
		EFFECT_PRODUCT_PREVIEW Preview;
		Preview.eCharacterClass = Skill->eCharacterClass;
		Preview.iSkillId = Skill->iSkillId;
		Preview.ProductCue.Cue = Candidate.Cue;
		Preview.ProductCue.Clip = Candidate.Clip;
		Preview.ProductCue.iBoundClipOrdinal = Candidate.iBoundClipOrdinal;
		Preview.ProductCue.iStageIndex = Candidate.iStageIndex;
		Preview.ProductCue.iStageClipIndex = Candidate.iStageClipIndex;
		m_ProductPreview = std::move(Preview);
		m_SourcePreviewDocument.reset();
		Recalculate_PreviewDuration(*m_ActiveDocument);
	}

	m_SynchronizedAnimationClips.clear();

	if (m_bBufferedComboTestActive)
	{
		if (!m_ProductPreview.has_value() || m_eBufferedComboTestClass != Skill->eCharacterClass ||
			m_iBufferedComboTestSkillId != Skill->iSkillId)
		{
			Reset_BufferedComboTest();
			m_Preview.strPreviewAnimationStatus = "Buffered combo test rejected stale Product preview ownership.";
			return;
		}

		f32_t fBufferedDurationSeconds = 0.f;
		vector<vector<f32_t>> BufferedStageClipOffsetsSeconds;
		string BufferedError;

		if (!Try_BuildBufferedComboAnimationClips(
				*Skill,
				Skills,
				m_SynchronizedAnimationClips,
				BufferedStageClipOffsetsSeconds,
				fBufferedDurationSeconds,
				BufferedError))
		{
			Reset_BufferedComboTest();
			m_SynchronizedAnimationClips.clear();
			m_Preview.strPreviewAnimationStatus = "Buffered combo test failed closed: " + BufferedError;
			return;
		}

		const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& SelectedOccurrence = m_ProductPreview->ProductCue;

		// 판단 4. SelectedOccurrence.iStageIndex를 BufferedStageClipOffsetsSeconds의 첨자로 쓰기 전에 유효 범위인지 확인한다.
		// size()는 마지막 원소 다음 위치다.
		if (SelectedOccurrence.iStageIndex >= BufferedStageClipOffsetsSeconds.size() ||
			SelectedOccurrence.iStageClipIndex >=
				BufferedStageClipOffsetsSeconds[SelectedOccurrence.iStageIndex].size())
		{
			Reset_BufferedComboTest();
			m_SynchronizedAnimationClips.clear();
			m_Preview.strPreviewAnimationStatus =
				"Buffered combo test rejected a Product occurrence outside its Server stage boundary.";
			return;
		}

		m_fBufferedComboTestDurationSeconds = fBufferedDurationSeconds;
		m_fBufferedComboTestOccurrenceOffsetSeconds =
			BufferedStageClipOffsetsSeconds[SelectedOccurrence.iStageIndex][SelectedOccurrence.iStageClipIndex];
	}
	else if (m_ProductPreview.has_value())
	{
		const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Selected = m_ProductPreview->ProductCue;

		if (Selected.iStageIndex < Binding->Stages.size())
		{
			const ANIMATION_SKILL_STAGE& Stage = Binding->Stages[Selected.iStageIndex];

			if (Selected.iStageClipIndex < Stage.Clips.size())
			{
				const ANIMATION_SKILL_CLIP& Clip = Stage.Clips[Selected.iStageClipIndex];

				if (Clip == Selected.Clip && Clip.strClipName == Selected.Cue.strClipName &&
					CAnimationEffectCueDocument::Is_CueStartInClipWindow(Clip, Selected.Cue.iStartMs))
				{
					m_SynchronizedAnimationClips.push_back(Clip);
				}
			}
		}
	}
	else
	{
		/* Generic Data File preview retains the full authored chain. Product
        Play above intentionally owns only the exact clip named by its cue. */
		for (const ANIMATION_SKILL_STAGE& Stage : Binding->Stages)
		{
			m_SynchronizedAnimationClips.insert(
				m_SynchronizedAnimationClips.end(),
				Stage.Clips.begin(),
				Stage.Clips.end());
		}
	}

	// 판단 5. m_SynchronizedAnimationClips에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_SynchronizedAnimationClips.empty())
	{
		m_Preview.strPreviewAnimationStatus = "Effect is playing; its first bound animation clip is unavailable.";
		return;
	}

	m_iSynchronizedAnimationClipIndex = 0u;
	m_iSynchronizedAnimationLoopEpoch = 0u;
	m_iSynchronizedAnimationTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();

	const SYNCHRONIZED_ANIMATION_CLIP& FirstClip = m_SynchronizedAnimationClips.front();

	if (!Start_SynchronizedAnimationClip(0u, false))
	{
		if (m_bBufferedComboTestActive)
		{
			Reset_BufferedComboTest();
		}

		Reset_SynchronizedAnimationSequence();
		m_Preview.strPreviewAnimationStatus = "Effect is playing; its first bound animation clip is unavailable.";
		return;
	}

	m_Preview.strPreviewAnimationStatus =
		m_bBufferedComboTestActive
			? "Buffered combo test synced: "
			: (m_ProductPreview.has_value() ? "Product cue animation synced: " : "Skill animation synced: ");
	m_Preview.strPreviewAnimationStatus +=
		Skill->strInputSlot + " | " + Skill->strDisplayName + " -> " + FirstClip.strClipName;

	if (m_bBufferedComboTestActive)
	{
		m_Preview.strPreviewAnimationStatus +=
			" | " + std::to_string(Skill->ComboStages.size()) + " Server input stages";
	}
	else if (m_ProductPreview.has_value())
	{
		m_Preview.strPreviewAnimationStatus += " @ " + std::to_string(m_ProductPreview->ProductCue.Cue.iStartMs) +
											   " ms | anchor=" + m_ProductPreview->ProductCue.Cue.strAnchorSlotId;
	}

	if (1u != m_SynchronizedAnimationClips.size())
	{
		m_Preview.strPreviewAnimationStatus +=
			" (sequence 1/" + std::to_string(m_SynchronizedAnimationClips.size()) + ")";
	}

	/* Product authoring must retain the complete selected animation window even
	   when this occurrence's Effect tail is shorter.  Recalculate only after
	   the exact class model and clip window have been staged. */
	if (m_ProductPreview.has_value())
	{
		Recalculate_PreviewDuration(*pPreviewDocument);
	}
}

// 호출 위치 · CEffect_Tool::Synchronize_LoadedSkillPreview
// character->Apply_MazePresentation에 true를 인자로 전달한다.
bool_t CEffect_Tool::Try_PreviewMazeSkill(const bool_t jumpSlam)
{
	const char* asset = Animation_AssetName(m_AllEffectsView.playerClass);

	if (!asset || !m_pCharacterPreviewPanel || !m_pCharacterPreviewPanel->Select_TargetAsset(asset))
	{
		m_Preview.strPreviewAnimationStatus = "Card maze preview class is unavailable.";
		return false;
	}

	const auto character = CAnimationTargetService::Resolve_Character();

	if (!character || !character->Apply_MazePresentation(true))
	{
		m_Preview.strPreviewAnimationStatus = "Card maze hammer attachment is unavailable.";
		return false;
	}

	Reset_SynchronizedAnimationSequence();
	m_SynchronizedAnimationClips.emplace_back(
		jumpSlam ? "maze_hammer_q" : "maze_hammer_lmb",
		jumpSlam ? 2500u : 1000u,
		1.f);
	m_iSynchronizedAnimationClipIndex = 0u;
	m_iSynchronizedAnimationLoopEpoch = 0u;
	m_iSynchronizedAnimationTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();

	// 판단 1. 미로 캐릭터 표현을 적용한 뒤 지정한 공격 클립을 동기 재생할 수 있어야 미리보기를 시작한다. 캐릭터만 바뀐 상태를 동작 재생 성공으로 보지 않는다.
	if (!Start_SynchronizedAnimationClip(0u, false))
	{
		Reset_SynchronizedAnimationSequence();
		m_Preview.strPreviewAnimationStatus = "Card maze native clip is unavailable.";
		return false;
	}

	m_Preview.strPreviewAnimationStatus =
		jumpSlam ? "Card maze Q | native jump slam" : "Card maze LMB | native horizontal swing";

	return true;
}

// 직접 호출 · CEffect_Tool::Render_ModelViewWindow(Effect_Tool_ResourceBrowser.cpp)
// Preview의 내용을 m_ProductPreview로 이동해 보관한다. 0.f 값을 m_Preview.fTimeSeconds에 대응시켜 기록한다.
void CEffect_Tool::Select_PlayerPreviewCueCandidate(const size_t iCandidateIndex)
{
	// 판단 1. iCandidateIndex를 m_PlayerPreviewCueCandidates의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음
	// 위치다.
	if (!m_ProductPreview.has_value() || !m_ActiveDocument.has_value() ||
		iCandidateIndex >= m_PlayerPreviewCueCandidates.size())
	{
		return;
	}

	const ANIMATION_EFFECT_PREVIEW_CANDIDATE Candidate = m_PlayerPreviewCueCandidates[iCandidateIndex];

	Reset_BufferedComboTest();
	EFFECT_PRODUCT_PREVIEW Preview = *m_ProductPreview;
	Preview.ProductCue.Cue = Candidate.Cue;
	Preview.ProductCue.Clip = Candidate.Clip;
	Preview.ProductCue.iBoundClipOrdinal = Candidate.iBoundClipOrdinal;
	Preview.ProductCue.iStageIndex = Candidate.iStageIndex;
	Preview.ProductCue.iStageClipIndex = Candidate.iStageClipIndex;
	m_ProductPreview = std::move(Preview);
	m_SourcePreviewDocument.reset();
	m_iPlayerPreviewCueCandidateIndex = iCandidateIndex;
	m_Preview.fTimeSeconds = 0.f;
	Reset_ProductCueSnapshot();
	Recalculate_PreviewDuration(*m_ActiveDocument);
	Synchronize_LoadedSkillPreview();
}

// 현재 애니메이션 대상의 세대로 동기화 재생을 초기화하고 첫 클립부터 다시 시작한다. 시작하지 못하면 해당 클립 이름을 상태에 표시한다.
void CEffect_Tool::Restart_SynchronizedAnimationSequence()
{
	if (m_SynchronizedAnimationClips.empty() ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		return;
	}

	m_iSynchronizedAnimationClipIndex = 0u;
	m_iSynchronizedAnimationLoopEpoch = 0u;

	if (!Start_SynchronizedAnimationClip(0u, false))
	{
		m_Preview.strPreviewAnimationStatus =
			"Skill animation restart failed: " + m_SynchronizedAnimationClips.front().strClipName;
		return;
	}
}

// UINT32_MAX 값이 iAnimationIndex와 같은 경우 false를 반환한다. iAnimationIndex 값을 인자 iOutAnimationIndex에 기록한다. CActionPresentationTimeline::Resolve_ClipDuration에 Timing, fSourceDurationSeconds, fWallDurationSeconds를 인자로 전달한다.
bool_t CEffect_Tool::Resolve_SynchronizedAnimationClipStart(
	const shared_ptr<Engine::CModel>& pModel,
	const SYNCHRONIZED_ANIMATION_CLIP& Clip,
	uint32_t& iOutAnimationIndex,
	f32_t& fOutSourceStartTicks) const
{
	// 판단 1. Clip.fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == pModel || Clip.strClipName.empty() || Clip.strClipName.find('\0') != string::npos ||
		!std::isfinite(Clip.fPlayRate) || Clip.fPlayRate <= 0.f || !std::isfinite(Clip.fHoldAfterSeconds) ||
		Clip.fHoldAfterSeconds < 0.f)
	{
		return false;
	}

	uint32_t iAnimationIndex = UINT32_MAX;

	for (uint32_t iCandidate = 0u; iCandidate < pModel->Get_NumAnimations(); ++iCandidate)
	{
		const char_t* pName = pModel->Get_AnimationName(iCandidate);

		// 판단 2. 이번 순회가 찾는 이름은 pName다. Clip.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (nullptr == pName || Clip.strClipName != pName)
		{
			continue;
		}

		if (UINT32_MAX != iAnimationIndex)
		{
			return false;
		}

		iAnimationIndex = iCandidate;
	}

	if (UINT32_MAX == iAnimationIndex)
	{
		return false;
	}

	f32_t fPositionTicks = 0.f;
	f32_t fDurationTicks = 0.f;
	const f32_t fTicksPerSecond = pModel->Get_AnimationTickPerSecond(iAnimationIndex);

	if (!pModel->Get_AnimationProgress(iAnimationIndex, fPositionTicks, fDurationTicks) ||
		!std::isfinite(fDurationTicks) || fDurationTicks <= 0.f || !std::isfinite(fTicksPerSecond) ||
		fTicksPerSecond <= 0.f)
	{
		return false;
	}

	ACTION_PRESENTATION_CLIP_TIMING Timing;
	Timing.fModelSourceDurationSeconds = fDurationTicks / fTicksPerSecond;
	Timing.iPlayMs = Clip.iPlayMs;
	Timing.fPlayRate = Clip.fPlayRate;
	Timing.bLoop = Clip.bHasExplicitLoopPolicy && Clip.bLoop;
	Timing.fSourceStartSeconds = static_cast<f32_t>(Clip.iSourceStartMs) * 0.001f;
	f32_t fSourceDurationSeconds = 0.f;
	f32_t fWallDurationSeconds = 0.f;

	if (!std::isfinite(Timing.fModelSourceDurationSeconds) || Timing.fModelSourceDurationSeconds <= 0.f ||
		!CActionPresentationTimeline::Resolve_ClipDuration(Timing, fSourceDurationSeconds, fWallDurationSeconds))
	{
		return false;
	}

	const f32_t fSourceStartTicks = Timing.fSourceStartSeconds * fTicksPerSecond;

	if (!std::isfinite(fSourceStartTicks) || fSourceStartTicks < 0.f || fSourceStartTicks >= fDurationTicks)
	{
		return false;
	}

	iOutAnimationIndex = iAnimationIndex;
	fOutSourceStartTicks = fSourceStartTicks;

	return true;
}

// 호출 위치 · CEffect_Tool::Try_PlayBufferedComboTest
// iClipIndex 값이 m_SynchronizedAnimationClips.size() 이상인 경우 false를 반환한다. 입력 bPaused를 pModel->Set_AnimPaused에 전달한다.
bool_t CEffect_Tool::Start_SynchronizedAnimationClip(const size_t iClipIndex, const bool_t bPaused)
{
	// 판단 1. iClipIndex를 m_SynchronizedAnimationClips의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iClipIndex >= m_SynchronizedAnimationClips.size())
	{
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 2. pModel의 멤버 Start_Animation에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		return false;
	}

	const SYNCHRONIZED_ANIMATION_CLIP& Clip = m_SynchronizedAnimationClips[iClipIndex];
	uint32_t iAnimationIndex = UINT32_MAX;
	f32_t fSourceStartTicks = 0.f;

	// 판단 3. pModel->Set_AnimTrackPosition도 fSourceStartTicks를 사용하므로 먼저
	// Resolve_SynchronizedAnimationClipStart의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve_SynchronizedAnimationClipStart(pModel, Clip, iAnimationIndex, fSourceStartTicks))
	{
		return false;
	}

	const bool_t bHasSourceWindow = 0u != Clip.iSourceStartMs || 0u != Clip.iPlayMs;
	const bool_t bEngineLoop = !Clip.bHasExplicitLoopPolicy && !bHasSourceWindow &&
							   1u == m_SynchronizedAnimationClips.size() && m_Preview.bLoop;

	if (!pModel->Start_Animation(iAnimationIndex, bEngineLoop))
	{
		return false;
	}

	pModel->Set_AnimationSpeed(Clip.fPlayRate);

	if (0u != Clip.iSourceStartMs)
	{
		pModel->Set_AnimTrackPosition(iAnimationIndex, fSourceStartTicks);
		pModel->Play_Animation(0.f);
	}

	pModel->Set_AnimPaused(bPaused);

	return true;
}

// 호출 위치 · CEffect_Tool::Try_PlayBufferedComboTest
// pModel가 null인 경우 이 단계에서 반환한다. Sample.iLoopEpoch 값을 m_iSynchronizedAnimationLoopEpoch에 대응시켜 기록한다.
void CEffect_Tool::Seek_SynchronizedAnimationSequence(const f32_t fTimeSeconds)
{
	if (m_SynchronizedAnimationClips.empty() || !std::isfinite(fTimeSeconds) ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		return;
	}

	const auto pModel = CAnimationTargetService::Resolve_Model();

	// 판단 1. pModel의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		return;
	}

	vector<ACTION_PRESENTATION_CLIP_TIMING> Timings;
	vector<float> WallBudgets;
	vector<uint32_t> AnimationIndices;
	vector<float> TickRates;

	// 판단 2. Timings에 넣을 값은 m_SynchronizedAnimationClips의 각 항목에서 가져온다.
	for (const SYNCHRONIZED_ANIMATION_CLIP& Clip : m_SynchronizedAnimationClips)
	{
		uint32_t iAnimation = UINT32_MAX;

		for (uint32_t iCandidate = 0u; iCandidate < pModel->Get_NumAnimations(); ++iCandidate)
		{
			const char_t* pName = pModel->Get_AnimationName(iCandidate);

			if (nullptr != pName && Clip.strClipName == pName)
			{
				iAnimation = iCandidate;
				break;
			}
		}

		float Position = 0.f, Duration = 0.f;
		const float TickRate = iAnimation == UINT32_MAX ? 0.f : pModel->Get_AnimationTickPerSecond(iAnimation);

		if (iAnimation == UINT32_MAX || !std::isfinite(TickRate) || TickRate <= 0.f ||
			!pModel->Get_AnimationProgress(iAnimation, Position, Duration) || !std::isfinite(Clip.fHoldAfterSeconds) ||
			Clip.fHoldAfterSeconds < 0.f)
		{
			m_Preview.strPreviewAnimationStatus =
				"Skill animation seek has an invalid source clip: " + Clip.strClipName;
			return;
		}

		ACTION_PRESENTATION_CLIP_TIMING Timing;
		Timing.fModelSourceDurationSeconds = Duration / TickRate;
		Timing.iPlayMs = Clip.iPlayMs;
		Timing.fPlayRate = Clip.fPlayRate;
		Timing.bLoop = Clip.bHasExplicitLoopPolicy && Clip.bLoop;
		Timing.fSourceStartSeconds = static_cast<f32_t>(Clip.iSourceStartMs) * 0.001f;
		float SourceDuration = 0.f, WallDuration = 0.f;

		if (!CActionPresentationTimeline::Resolve_ClipDuration(Timing, SourceDuration, WallDuration))
		{
			m_Preview.strPreviewAnimationStatus =
				"Skill animation seek has an invalid source segment: " + Clip.strClipName;
			return;
		}

		Timings.push_back(Timing);
		WallBudgets.push_back(
			0u == Clip.iAuthoringWallMs ? WallDuration + Clip.fHoldAfterSeconds
										: static_cast<f32_t>(Clip.iAuthoringWallMs) * 0.001f);
		AnimationIndices.push_back(iAnimation);
		TickRates.push_back(TickRate);
	}

	ACTION_PRESENTATION_SAMPLE Sample;

	if (!CActionPresentationTimeline::Resolve_PreviewSequenceSample(
			Timings,
			WallBudgets,
			(std::max)(0.f, fTimeSeconds),
			Sample))
	{
		m_Preview.strPreviewAnimationStatus = "Skill animation seek could not resolve the finite authoring timeline.";
		return;
	}

	const auto& Clip = m_SynchronizedAnimationClips[Sample.iClipIndex];
	float SourceDuration = 0.f, WallDuration = 0.f;

	if (!CActionPresentationTimeline::Resolve_ClipDuration(Timings[Sample.iClipIndex], SourceDuration, WallDuration))
	{
		return;
	}

	const bool_t bHoldingEndPose =
		!(Clip.bHasExplicitLoopPolicy && Clip.bLoop) &&
		Sample.fClipSourceTimeSeconds >= Timings[Sample.iClipIndex].fSourceStartSeconds + SourceDuration;

	m_iSynchronizedAnimationLoopEpoch = Sample.iLoopEpoch;
	m_iSynchronizedAnimationClipIndex = Sample.iClipIndex;

	if (!Start_SynchronizedAnimationClip(Sample.iClipIndex, bHoldingEndPose || !m_Preview.bPlaying))
	{
		m_Preview.strPreviewAnimationStatus = "Skill animation seek failed: " + Clip.strClipName;
		return;
	}

	pModel->Set_AnimTrackPosition(
		AnimationIndices[Sample.iClipIndex],
		Sample.fClipSourceTimeSeconds * TickRates[Sample.iClipIndex]);
	pModel->Play_Animation(0.f);
	pModel->Set_AnimPaused(bHoldingEndPose || !m_Preview.bPlaying);
}

// 호출 위치 · CEffect_Tool::Try_PlayBufferedComboTest
// 입력 bPaused를 pModel->Set_AnimPaused에 전달한다.
void CEffect_Tool::Set_SynchronizedAnimationPaused(const bool_t bPaused)
{
	if (m_SynchronizedAnimationClips.empty() ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		return;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 1. pModel의 참조를 얻은 경우에만 멤버 Set_AnimPaused에 접근한다.
	if (nullptr != pModel)
	{
		pModel->Set_AnimPaused(bPaused);
	}
}

// pModel가 null인 경우 또는 m_iSynchronizedAnimationClipIndex 값이 m_SynchronizedAnimationClips.size() 이상인 경우 false를 반환한다. 0.f 값을 인자 fOutTimeSeconds에 기록한다.
bool_t CEffect_Tool::Try_ResolveSynchronizedAnimationTime(f32_t& fOutTimeSeconds) const
{
	fOutTimeSeconds = 0.f;

	if (m_SynchronizedAnimationClips.empty() ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 1. m_iSynchronizedAnimationClipIndex를 m_SynchronizedAnimationClips의 첨자로 쓰기 전에 유효 범위인지 확인한다.
	// size()는 마지막 원소 다음 위치다.
	if (nullptr == pModel || m_iSynchronizedAnimationClipIndex >= m_SynchronizedAnimationClips.size())
	{
		return false;
	}

	// 판단 2. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 std::isfinite(fOutTimeSeconds)이다.
	for (size_t iClip = 0u; iClip <= m_iSynchronizedAnimationClipIndex; ++iClip)
	{
		const SYNCHRONIZED_ANIMATION_CLIP& Clip = m_SynchronizedAnimationClips[iClip];
		uint32_t iAnimation = UINT32_MAX;

		for (uint32_t iCandidate = 0u; iCandidate < pModel->Get_NumAnimations(); ++iCandidate)
		{
			const char_t* pName = pModel->Get_AnimationName(iCandidate);

			if (nullptr != pName && Clip.strClipName == pName)
			{
				iAnimation = iCandidate;
				break;
			}
		}

		f32_t fPosition = 0.f;
		f32_t fDuration = 0.f;
		const f32_t fTicksPerSecond = UINT32_MAX == iAnimation ? 0.f : pModel->Get_AnimationTickPerSecond(iAnimation);

		// 판단 2-1. fTicksPerSecond가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (UINT32_MAX == iAnimation || !pModel->Get_AnimationProgress(iAnimation, fPosition, fDuration) ||
			!std::isfinite(fTicksPerSecond) || fTicksPerSecond <= 0.f || !std::isfinite(fDuration) || fDuration <= 0.f)
		{
			return false;
		}

		const f32_t fSourceStartSeconds = static_cast<f32_t>(Clip.iSourceStartMs) * 0.001f;
		f32_t fSourceDurationSeconds = fDuration / fTicksPerSecond - fSourceStartSeconds;

		if (!std::isfinite(fSourceDurationSeconds) || fSourceDurationSeconds <= 0.f || !std::isfinite(Clip.fPlayRate) ||
			Clip.fPlayRate <= 0.f)
		{
			return false;
		}

		if (0u != Clip.iPlayMs)
		{
			fSourceDurationSeconds = (std::min)(fSourceDurationSeconds, static_cast<f32_t>(Clip.iPlayMs) * 0.001f);
		}

		if (iClip < m_iSynchronizedAnimationClipIndex)
		{
			if (!std::isfinite(Clip.fHoldAfterSeconds) || Clip.fHoldAfterSeconds < 0.f)
			{
				return false;
			}

			const f32_t fDefaultSegmentWallSeconds = fSourceDurationSeconds / Clip.fPlayRate + Clip.fHoldAfterSeconds;
			fOutTimeSeconds += 0u == Clip.iAuthoringWallMs ? fDefaultSegmentWallSeconds
														   : static_cast<f32_t>(Clip.iAuthoringWallMs) * 0.001f;
			continue;
		}

		const char_t* pCurrentName = pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex());

		if (nullptr == pCurrentName || Clip.strClipName != pCurrentName)
		{
			return false;
		}

		const f32_t fWallDurationSeconds = fSourceDurationSeconds / Clip.fPlayRate;
		const f32_t fTimelineClipWallDurationSeconds =
			0u == Clip.iAuthoringWallMs ? fWallDurationSeconds : static_cast<f32_t>(Clip.iAuthoringWallMs) * 0.001f;
		const f32_t fCurrentSourceSeconds =
			(std::min)((std::max)(0.f, fPosition / fTicksPerSecond - fSourceStartSeconds), fSourceDurationSeconds);
		const bool_t bBufferedFinalClip =
			m_bBufferedComboTestActive && iClip + 1u == m_SynchronizedAnimationClips.size();

		if (m_bBufferedComboTestActive && pModel->Is_AnimPaused() &&
			(Clip.fHoldAfterSeconds > 0.f || bBufferedFinalClip) &&
			fCurrentSourceSeconds + 0.0001f >= fSourceDurationSeconds)
		{
			/* A Server-owned stage hold has no advancing animation clock. The
			   Effect Tool wall clock advances it until Seek selects the next row. */
			return false;
		}

		const bool_t bHasSourceWindow = 0u != Clip.iSourceStartMs || 0u != Clip.iPlayMs;
		const bool_t bAuthoredEndPoseHold =
			0u != Clip.iAuthoringWallMs && fTimelineClipWallDurationSeconds > fWallDurationSeconds + 0.0001f;

		/* Use the model clock plus completed epochs, not the Tool's previous
		   frame time, to recognize a finite loop's held final boundary. */
		const f32_t fCurrentWallSeconds = static_cast<f32_t>(m_iSynchronizedAnimationLoopEpoch) * fWallDurationSeconds +
										  fCurrentSourceSeconds / Clip.fPlayRate;

		if (CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				Clip.bHasExplicitLoopPolicy || bHasSourceWindow,
				Clip.bHasExplicitLoopPolicy ? Clip.bLoop : m_Preview.bLoop,
				iClip + 1u == m_SynchronizedAnimationClips.size(),
				bAuthoredEndPoseHold,
				pModel->Is_AnimPaused(),
				fCurrentSourceSeconds,
				fSourceDurationSeconds,
				fCurrentWallSeconds,
				0u == Clip.iAuthoringWallMs ? 0.f : fTimelineClipWallDurationSeconds))
		{
			/* Keep the model paused on its final pose, but let the Effect Tool
			   wall clock finish an authored hold or final natural Effect tail. */
			return false;
		}

		fOutTimeSeconds += (std::min)(fCurrentWallSeconds, fTimelineClipWallDurationSeconds);
	}

	return std::isfinite(fOutTimeSeconds);
}

// m_SynchronizedAnimationClips가 비어 있는 경우 이 단계에서 반환한다. pModel->Set_AnimPaused에 true를 인자로 전달한다.
void CEffect_Tool::Update_SynchronizedAnimationSequence()
{
	// 판단 1. m_SynchronizedAnimationClips에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_SynchronizedAnimationClips.empty())
	{
		return;
	}

	if (m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		Reset_SynchronizedAnimationSequence();
		return;
	}

	if (m_SynchronizedAnimationClips.size() <= 1u && !m_SynchronizedAnimationClips.front().bHasExplicitLoopPolicy &&
		0u == m_SynchronizedAnimationClips.front().iSourceStartMs &&
		0u == m_SynchronizedAnimationClips.front().iPlayMs &&
		0u == m_SynchronizedAnimationClips.front().iAuthoringWallMs)
	{
		return;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 2. m_iSynchronizedAnimationClipIndex를 m_SynchronizedAnimationClips의 첨자로 쓰기 전에 유효 범위인지 확인한다.
	// size()는 마지막 원소 다음 위치다.
	if (nullptr == pModel || m_iSynchronizedAnimationClipIndex >= m_SynchronizedAnimationClips.size())
	{
		Reset_SynchronizedAnimationSequence();
		return;
	}

	const uint32_t iAnimation = pModel->Get_CurrentAnimIndex();
	const char_t* pCurrentName = pModel->Get_AnimationName(iAnimation);
	const SYNCHRONIZED_ANIMATION_CLIP& CurrentClip = m_SynchronizedAnimationClips[m_iSynchronizedAnimationClipIndex];

	if (nullptr == pCurrentName || CurrentClip.strClipName != pCurrentName)
	{
		Reset_SynchronizedAnimationSequence();
		return;
	}

	if (pModel->Is_AnimPaused())
	{
		if (m_bBufferedComboTestActive && m_Preview.bPlaying)
		{
			/* During an authored end-pose hold the animation clock is paused, so
			   the Effect Tool wall clock owns the transition to the next input
			   stage. Seek only while paused; active clips keep natural playback. */
			Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);
		}

		return;
	}

	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;

	if (!pModel->Get_AnimationProgress(iAnimation, fPosition, fDuration) || fDuration <= 0.f)
	{
		return;
	}

	const f32_t fTicksPerSecond = pModel->Get_AnimationTickPerSecond(iAnimation);

	if (!std::isfinite(fTicksPerSecond) || fTicksPerSecond <= 0.f)
	{
		return;
	}

	const f32_t fSourceStart = static_cast<f32_t>(CurrentClip.iSourceStartMs) * 0.001f * fTicksPerSecond;

	// 판단 3. fSourceStart가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fSourceStart) || fSourceStart < 0.f || fSourceStart >= fDuration)
	{
		Reset_SynchronizedAnimationSequence();
		return;
	}

	f32_t fLimit = fDuration;

	if (0u != CurrentClip.iPlayMs && std::isfinite(fTicksPerSecond) && fTicksPerSecond > 0.f)
	{
		fLimit =
			(std::min)(fDuration, fSourceStart + static_cast<f32_t>(CurrentClip.iPlayMs) * 0.001f * fTicksPerSecond);
	}

	const f32_t fSourceSegmentSeconds = (fLimit - fSourceStart) / fTicksPerSecond;
	const f32_t fSourceSegmentWallSeconds = fSourceSegmentSeconds / CurrentClip.fPlayRate;
	const f32_t fTimelineClipWallSeconds = 0u == CurrentClip.iAuthoringWallMs
											   ? fSourceSegmentWallSeconds
											   : static_cast<f32_t>(CurrentClip.iAuthoringWallMs) * 0.001f;
	const f32_t fEpochWallStart = static_cast<f32_t>(m_iSynchronizedAnimationLoopEpoch) * fSourceSegmentWallSeconds;

	if (CurrentClip.bHasExplicitLoopPolicy && CurrentClip.bLoop && 0u != CurrentClip.iAuthoringWallMs)
	{
		const f32_t fRemainingTimelineWall = (std::max)(0.f, fTimelineClipWallSeconds - fEpochWallStart);
		const f32_t fAllowedWall = (std::min)(fSourceSegmentWallSeconds, fRemainingTimelineWall);
		fLimit = fSourceStart + fAllowedWall * CurrentClip.fPlayRate * fTicksPerSecond;
	}
	else if (0u != CurrentClip.iAuthoringWallMs)
	{
		fLimit = (std::min)(fLimit, fSourceStart + fTimelineClipWallSeconds * CurrentClip.fPlayRate * fTicksPerSecond);
	}

	if (fPosition + 0.0001f < fLimit)
	{
		return;
	}

	if (!(CurrentClip.bHasExplicitLoopPolicy && CurrentClip.bLoop) && 0u != CurrentClip.iAuthoringWallMs &&
		fTimelineClipWallSeconds > fSourceSegmentWallSeconds + 0.0001f)
	{
		f32_t fOccurrenceStartSeconds = 0.f;

		for (size_t i = 0u; i < m_iSynchronizedAnimationClipIndex; ++i)
		{
			const SYNCHRONIZED_ANIMATION_CLIP& Previous = m_SynchronizedAnimationClips[i];
			fOccurrenceStartSeconds += static_cast<f32_t>(Previous.iAuthoringWallMs) * 0.001f;
		}

		const f32_t fTimelineLocalSeconds = (std::max)(0.f, m_Preview.fTimeSeconds - fOccurrenceStartSeconds);

		if (fTimelineLocalSeconds + 0.0001f < fTimelineClipWallSeconds)
		{
			/* Preserve the final source pose until the master-owned semantic
			   stage wall expires. The Effect Tool wall clock will seek into the
			   next occurrence at the exact boundary. */
			pModel->Set_AnimPaused(true);
			return;
		}
	}

	const bool_t bLastClip = m_iSynchronizedAnimationClipIndex + 1u == m_SynchronizedAnimationClips.size();

	if (m_bBufferedComboTestActive && CurrentClip.fHoldAfterSeconds > 0.f)
	{
		pModel->Set_AnimPaused(true);
		return;
	}

	if (m_bBufferedComboTestActive && bLastClip)
	{
		/* A buffered test runs one finite Server input chain. The global
		   Tool Loop applies to the complete Effect timeline, never to its final
		   animation clip while an occurrence-local Effect tail is still alive. */
		pModel->Set_AnimPaused(true);
		return;
	}

	const bool_t bRepeatLoop = CurrentClip.bHasExplicitLoopPolicy && CurrentClip.bLoop &&
							   (0u == CurrentClip.iAuthoringWallMs ||
								fEpochWallStart + fSourceSegmentWallSeconds + 0.0001f < fTimelineClipWallSeconds);

	if (bRepeatLoop)
	{
		++m_iSynchronizedAnimationLoopEpoch;

		if (!Start_SynchronizedAnimationClip(m_iSynchronizedAnimationClipIndex, false))
		{
			Reset_SynchronizedAnimationSequence();
		}

		return;
	}

	if (bLastClip && (CurrentClip.bHasExplicitLoopPolicy || !m_Preview.bLoop))
	{
		pModel->Set_AnimPaused(true);
		return;
	}

	m_iSynchronizedAnimationClipIndex = bLastClip ? 0u : m_iSynchronizedAnimationClipIndex + 1u;
	m_iSynchronizedAnimationLoopEpoch = 0u;

	const SYNCHRONIZED_ANIMATION_CLIP& NextClip = m_SynchronizedAnimationClips[m_iSynchronizedAnimationClipIndex];

	if (!Start_SynchronizedAnimationClip(m_iSynchronizedAnimationClipIndex, false))
	{
		m_Preview.strPreviewAnimationStatus =
			"Skill animation sequence stopped; next clip is unavailable: " + NextClip.strClipName;
		Reset_SynchronizedAnimationSequence();
		return;
	}

	m_Preview.strPreviewAnimationStatus = "Skill animation sequence: " + NextClip.strClipName + " (" +
										  std::to_string(m_iSynchronizedAnimationClipIndex + 1u) + "/" +
										  std::to_string(m_SynchronizedAnimationClips.size()) + ")";
}

// m_SynchronizedAnimationClips를 비우고 m_iSynchronizedAnimationTargetGeneration 값을 0u로 되돌린다.
void CEffect_Tool::Reset_SynchronizedAnimationSequence()
{
	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 1. pModel의 참조를 얻은 경우에만 멤버 Set_AnimationSpeed에 접근한다.
	if (nullptr != pModel)
	{
		pModel->Set_AnimationSpeed(1.f);
	}

	m_SynchronizedAnimationClips.clear();
	m_iSynchronizedAnimationClipIndex = 0u;
	m_iSynchronizedAnimationLoopEpoch = 0u;
	m_iSynchronizedAnimationTargetGeneration = 0u;
	m_ReconstructedSourceRuntimePoseBinding = {};
}

NS_END

NS_BEGIN(EffectToolDetail)

// 직접 호출 · CEffect_Tool::Render_ModelViewWindow(Effect_Tool_ResourceBrowser.cpp)
// eKind의 Client::EFFECT_PREVIEW_PIVOT_KIND::WORLD 분기는 "World"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* PreviewPivot_Label(const Client::EFFECT_PREVIEW_PIVOT_KIND eKind)
{
	switch (eKind)
	{
	case Client::EFFECT_PREVIEW_PIVOT_KIND::WORLD:
		return "World";
	case Client::EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT:
		return "Player Root";
	case Client::EFFECT_PREVIEW_PIVOT_KIND::WEAPON_SOCKET:
		return "Weapon Socket";
	case Client::EFFECT_PREVIEW_PIVOT_KIND::MODEL_BONE:
		return "Model Bone";
	case Client::EFFECT_PREVIEW_PIVOT_KIND::END:
	default:
		return "Invalid";
	}
}

// Shape가 "mesh", "sprite", "decal" 허용 토큰 중 하나인지 확인한다.
bool_t Is_SourceParticleCarrier(const Client::EFFECT_ELEMENT_DESC& Element)
{
	if (!Element.SourceRecipe.bEnabled)
	{
		return false;
	}

	const string_view Shape = Element.SourceRecipe.strRendererShape;

	return Shape == "mesh" || Shape == "sprite" || Shape == "decal";
}

// 요소 종류와 원본 파티클 carrier 여부를 함께 확인해 미리보기 파티클 시뮬레이션 대상으로 분류한다.
bool_t Is_PreviewParticleSimulationElement(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Client::EFFECT_ELEMENT_KIND::PARTICLE == Element.eKind || Is_SourceParticleCarrier(Element);
}

f32_t Element_PreviewEndSeconds(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Client::CEffectPlayback::Calculate_ElementEndSeconds(Element, Is_SourceParticleCarrier(Element));
}

// 직접 호출 · CEffect_Tool::Refresh_AnimationClipLabels(Effect_Tool_ResourceBrowser.cpp)
// specs를 순회해 조건에 맞는 항목의 pSpec를 반환한다. 찾지 못하면 nullptr다.
const Client::CHARACTER_SPEC* Resolve_CurrentTargetSpec()
{
	const string assetName = Client::CAnimationTargetService::Resolve_AssetName();
	const Client::CHARACTER_SPEC* specs[] = {
		&Client::Spec_LanceMaster,
		&Client::Spec_GunSlinger,
		&Client::Spec_Slayer,
		&Client::Spec_Artist,
		&Client::Spec_DimensionMaster,
		&Client::Spec_Warlord,
		&Client::Spec_GuardianKnight};

	// 판단 1. specs의 항목이 조건을 만족하면 pSpec을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const Client::CHARACTER_SPEC* pSpec : specs)
	{
		if (nullptr != pSpec && nullptr != pSpec->pAssetName && assetName == pSpec->pAssetName)
		{
			return pSpec;
		}
	}

	return nullptr;
}

NS_END
