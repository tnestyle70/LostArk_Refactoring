#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "imgui.h"
#include "ActionPresentationTimeline.h"
#include "Loading_CharacterSkillBinding.h"
#include "AnimationTargetService.h"
#include "BalanceTool.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_Presentation.h"
#include "EffectResourceCatalog.h"
#include "Effect_MaterialTemplate.h"
#include "Effect_Object.h"
#include "Effect_Playback.h"
#include "Effect_ThumbnailCache.h"
#include "Effect_VisualProgramCorpus.h"
#include "GameInstance.h"
#include "Logic_DimensionMaster.h"
#include "MapEffectPlayer.h"
#include "Model.h"
#include "Profiler.h"
#include "Transform.h"
#include "CharacterPreviewPanel.h"
#include "EffectAuthoringResourceTree.h"
#include "EffectAuthoringSequencer.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

// 미리보기 앵커 편집 버퍼의 초기값을 준비하고 메시 저작 초안을 초기화한다.
// 생성 위치 · CToolWorkspace::Ensure_Effect(ToolWorkspace.cpp)에서 이 형식의 소유 객체를 생성한다.
CEffect_Tool::CEffect_Tool(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	shared_ptr<CCharacterPreviewPanel> pCharacterPreviewPanel,
	CBalanceTool* const pBalanceTool)
	: m_pDevice(std::move(pDevice)), m_pContext(std::move(pContext)),
	  m_pThumbnailCache(std::make_unique<CEffectThumbnailCache>(m_pDevice, m_pContext)),
	  m_pCharacterPreviewPanel(std::move(pCharacterPreviewPanel)), m_pBalanceTool(pBalanceTool),
	  m_PreviewWorldRoot(Identity_Matrix())
{
	Copy_Buffer(
		m_Preview.PreviewAnchorBuffer.data(),
		m_Preview.PreviewAnchorBuffer.size(),
		m_Preview.strPreviewAnchorSlotId);
	Reset_MeshAuthoringDraft();
}

CEffect_Tool::~CEffect_Tool()
{
	Deactivate_AuthoringWorkspace();
	m_Sequencer.pSequencer.reset();

	if (m_ValtanPatternProductUnlinkOperation.has_value() && nullptr != m_ValtanPatternProductUnlinkOperation->hProcess)
	{
		/* 원본과 게시본을 교체하는 작업은 자식 PowerShell이
		   소유한다. Client 종료로 관찰용 핸들을 닫은 뒤에도 자식이
		   교체를 끝내거나 실패를 복구할 수 있어야 한다. */
		CloseHandle(m_ValtanPatternProductUnlinkOperation->hProcess);
		m_ValtanPatternProductUnlinkOperation->hProcess = nullptr;
	}

	m_pCharacterPreviewPanel->Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER::EFFECT_TOOL, false, {});
	Release_WorldPreview(true);
}

// 직접 호출 · CDevTool_Manager::Update_EffectV1(AuthoringPreviewUpdate.cpp)
// false 값을 m_Preview.bSkipNextWorldPreviewDelta에 기록한다. 입력 fTimeDelta와 bSkipPreviewAdvance, bTimelineRebound를 Update_EffectTool_Playback에 전달한다.
void CEffect_Tool::Update(const f32_t fTimeDelta)
{
	++m_iFrameNumber;

	const bool_t bSkipPreviewAdvance = m_Preview.bSkipNextWorldPreviewDelta;

	m_Preview.bSkipNextWorldPreviewDelta = false;
	Process_PendingValtanGraphRefresh();
	Update_ValtanServerPatternTest();
	Update_ValtanPatternProductEffectUnlink();
	m_pThumbnailCache->Begin_Frame(m_iFrameNumber);

	if (!Update_EffectTool_PreviewOwner())
	{
		return;
	}

	bool_t bTimelineRebound = false;

	if (!Update_EffectTool_PreviewTarget(fTimeDelta, bTimelineRebound))
	{
		return;
	}

	Update_EffectTool_Playback(fTimeDelta, bSkipPreviewAdvance, bTimelineRebound);
}

// 이펙트 카탈로그 메타데이터 표시를 준비한 뒤 현재 활성 이펙트 도구 창들을 그린다.
void CEffect_Tool::Render(const bool showSequenceWindows)
{
	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "EffectTool.Render");
	{
		// Engine::CProfilerScope InitialIndexProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "EffectTool.InitialIndexStep");
		Initialize_CatalogMetadataView();
	}
	{
		// Engine::CProfilerScope WindowProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "EffectTool.AuthoringWindow");
		Render_EffectToolWindow();
	}
	{
		// Engine::CProfilerScope WindowProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "EffectTool.DetailWindow");
		Render_EffectDetailWindow();
	}
	{
		// Engine::CProfilerScope WindowProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "EffectTool.AllEffectsWindow");
		Render_AllEffectsWindow();
	}
	{
		// Engine::CProfilerScope WindowProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "EffectTool.DataFilesWindow");
		Render_DataFilesWindow();

		if (showSequenceWindows)
		{
			if (m_Sequencer.pResources)
			{
				Render_AuthoringResourceTree(false);
			}

			Render_SequencerWindow();
		}
	}
	{
		// Engine::CProfilerScope TrimProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "EffectTool.ThumbnailTrim");
		m_pThumbnailCache->Trim();
	}
	Finish_DocumentHistory();
}

// 일반·시퀀서·독립 전투 오브젝트 등의 미리보기가 돌아가거나 잔여 재생·준비 작업이 있어 도구 갱신이 필요한지 판단한다.
bool CEffect_Tool::Has_ActivePreviewOrJob() const
{
	return m_Preview.bPlaying || (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_Active()) ||
		   m_ValtanCombatObjectIndependentPreview.has_value() || m_bReconstructedSourceRuntimeNaturalTailActive ||
		   m_bReconstructedSourceRuntimeStartPending || m_bBufferedComboTestActive ||
		   m_bValtanEtherFallPreviewPlaying || m_bValtanGraphRefreshRequested ||
		   m_eValtanGraphRefreshState == VALTAN_GRAPH_REFRESH_STATE::PENDING ||
		   m_ValtanPatternProductUnlinkOperation.has_value() || m_PendingTypedEffectResourceOpen ||
		   m_PendingClassMovieEditor || m_Sequencer.bOpenSourceEditor ||
		   (Has_ClassMovieContext() &&
			CGameInstance::Get().Get_CurrentLevelID() !=
				ETOUI(Is_ValtanCinematicEditor() ? LEVEL::VALTAN_ARENA : LEVEL::CHARACTER_SELECT)) ||
		   (m_iWorldPreviewLevel != UINT32_MAX && m_iWorldPreviewLevel != CGameInstance::Get().Get_CurrentLevelID());
}

// m_PendingClassMovieEditor에 보관한 참조를 해제한다.
bool CEffect_Tool::Consume_ClassMovieEditorRequest(string& classId)
{
	if (!m_PendingClassMovieEditor)
	{
		return false;
	}

	classId = std::move(*m_PendingClassMovieEditor);
	m_PendingClassMovieEditor.reset();

	return true;
}

bool_t CEffect_Tool::Open_ValtanAllEffectsWorkspace()
{
	m_AllEffectsView.category = EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS;

	const bool_t bHadPendingExactRefresh = m_bValtanGraphRefreshRequested;
	const string PendingExactRevision = m_strPendingValtanGraphRefreshRevision;

	/* 발탄 작업공간을 선택하면 Data Files도 저장된
	   발탄 행을 가리켜야 한다. 생성자의 차원술사 선택이 남으면
	   발탄 원본 인덱스가 준비돼도 재사용 Element 목록이
	   비어 보인다. 여기서는 카테고리만 고르고
	   Resources/Effect 탐색이나 문서 해석은 하지 않는다. */
	Select_AuthoringDomain("Valtan");
	/* 작업공간을 여는 첫 프레임에는 카탈로그가 가진 stable
	   ID와 원본 경로만 읽는다. 모든 문서를 이때 디코딩하면
	   문서 수만큼 화면 열기가 늦어진다. 선택한 문서의
	   디코딩은 Open이나 Play에서 수행한다. */
	Initialize_CatalogMetadataView();

	// 판단 1. 정확한 소스 갱신이 이미 대기 중인 경우 그 작업의 결과를 사용한다. 리소스 목록과 실제 패턴 그래프가 준비됐는지 따로 확인해 도구 상태에 반영한다.
	if (bHadPendingExactRefresh)
	{
		Process_PendingValtanGraphRefresh();
	}

	const bool_t bResourceCatalogReady = bHadPendingExactRefresh
											 ? Can_DisplayValtanView(m_eValtanEffectResourceAdmission)
											 : Refresh_ValtanEffectResourceSnapshot();
	const bool_t bExactSourcesReady = !m_ValtanExactAuthoredSources.empty();
	const bool_t bCanonicalGraphReady = bHadPendingExactRefresh
											? (m_strCommittedValtanGraphRevision == PendingExactRevision &&
											   Can_DisplayValtanView(m_eValtanPatternTreeAdmission))
											: Refresh_ValtanPatternTree();

	(void)Refresh_ValtanAreaStaticEffects();

	/* 패턴 트리를 구성하지 못하면 제품·서버 재생을
	   막는다. 개별 effect.valtan.* 원본은 계속
	   열고 편집할 수 있도록 원본 인덱스를 남긴다. */
	if ((bResourceCatalogReady || bExactSourcesReady) && !m_ValtanExactAuthoredSources.empty())
	{
		m_strElementStatus =
			bCanonicalGraphReady
				? "Opened Valtan All Effects from the canonical graph and exact authored source index."
				: "Opened Valtan exact authored Effects. Canonical Product play remains unavailable: " +
					  m_strValtanPatternTreeStatus;
		return true;
	}

	m_strElementStatus = "Valtan All Effects could not build its exact authored source index.";

	if (!m_strUnifiedCandidateStatus.empty())
	{
		m_strElementStatus += " " + m_strUnifiedCandidateStatus;
	}

	return false;
}

bool_t CEffect_Tool::Open_ValtanProductEffect(const EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST& Request)
{

	if (m_ValtanPatternProductUnlinkOperation.has_value())
	{
		return Reject_ValtanProductOpen(
			"wait for the current Product Effect unlink transaction to finish before opening another occurrence.");
	}

	m_AllEffectsView.category = EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS;

	if (Request.strPatternId.empty() || Request.strStageId.empty() || Request.strCueOccurrenceId.empty() ||
		Request.strEffectAssetId.empty())
	{
		return Reject_ValtanProductOpen("the stable Product identity is incomplete.");
	}

	/* 발탄 Boss Tool과 Effect Tool은 각각 준비한 트리를 보관한다.
	   여기서는 카탈로그의 stable ID와 경로를 준비하고, 제품
	   항목을 다시 찾은 뒤 Try_OpenValtan 계열 함수에서 선택
	   문서를 읽는다. */
	Initialize_CatalogMetadataView();

	if (m_DirectAuthoredEditableEntries.empty())
	{
		return Reject_ValtanProductOpen("the direct-authored Effect metadata index is unavailable.");
	}

	if (!Refresh_ValtanPatternTree())
	{
		return Reject_ValtanProductOpen(
			m_strValtanPatternTreeStatus.empty() ? "the joined Valtan tree could not be refreshed."
												 : m_strValtanPatternTreeStatus);
	}

	const VALTAN_PATTERN_VIEW* pPattern = Find_ValtanPattern(Request.strPatternId);

	if (nullptr == pPattern || !Is_ValtanAllEffectsPattern(*pPattern))
	{
		return Reject_ValtanProductOpen(
			"pattern '" + Request.strPatternId + "' is not in the exact Boss/All Effects inventory.");
	}

	const VALTAN_STAGE_VIEW* pStage = nullptr;
	size_t iStageMatchCount = 0u;

	for (const VALTAN_STAGE_VIEW& Candidate : pPattern->Stages)
	{
		// 판단 1. 이번 순회의 ID 기준은 Request이다. Candidate.strStageId 값이 다르면 이 항목을 건너뛴다.
		if (Candidate.strStageId != Request.strStageId)
		{
			continue;
		}

		pStage = &Candidate;
		++iStageMatchCount;
	}

	if (1u != iStageMatchCount || nullptr == pStage)
	{
		return Reject_ValtanProductOpen("stage '" + Request.strStageId + "' did not resolve exactly once.");
	}

	const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pCue = nullptr;
	size_t iCueMatchCount = 0u;

	for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Candidate : pStage->ProductCues)
	{
		if (Candidate.strOccurrenceId != Request.strCueOccurrenceId)
		{
			continue;
		}

		pCue = &Candidate;
		++iCueMatchCount;
	}

	if (1u != iCueMatchCount || nullptr == pCue)
	{
		return Reject_ValtanProductOpen(
			"cue occurrence '" + Request.strCueOccurrenceId + "' did not resolve exactly once in the selected stage.");
	}

	if (pCue->strPatternId != pPattern->strPatternId || pCue->strStageId != pStage->strStageId ||
		pCue->strActionId != pStage->strActionId || pCue->strEffectAssetId != Request.strEffectAssetId)
	{
		return Reject_ValtanProductOpen("the pattern/stage/action/cue/Effect tuple changed after selection.");
	}

	string PathStatus;
	const std::filesystem::path* pPath = Resolve_DirectAuthoredEditablePath(Request.strEffectAssetId, PathStatus);

	if (nullptr == pPath)
	{
		return Reject_ValtanProductOpen(std::move(PathStatus));
	}

	m_strSelectedValtanPatternId = pPattern->strPatternId;
	Select_SharedCompletePlayPattern(m_strSelectedValtanPatternId);
	m_SelectedValtanPatternEffect.reset();
	Copy_Buffer(m_AllEffectsView.search.data(), m_AllEffectsView.search.size(), string{});

	bool_t bOpened = false;

	if (pCue->bUsesStageClock)
	{
		/* STAGE_CLOCK 큐는 단계 시간에 맞춰 동작하며 몸체 애니메이션
		   배치가 없다. 모델 미리보기에도 임의의 클립을 붙이지 않는다. */
		bOpened = Try_OpenValtanStandaloneEffect(*pPath, Request.strEffectAssetId);
	}
	else
	{
		const VALTAN_CLIP_OCCURRENCE_VIEW* pClip = nullptr;
		size_t iClipMatchCount = 0u;

		for (const VALTAN_CLIP_OCCURRENCE_VIEW& Candidate : pStage->ClipOccurrences)
		{
			if (Candidate.strClipOccurrenceId != pCue->strClipOccurrenceId)
			{
				continue;
			}

			pClip = &Candidate;
			++iClipMatchCount;
		}

		if (1u != iClipMatchCount || nullptr == pClip)
		{
			return Reject_ValtanProductOpen(
				"clip occurrence '" + pCue->strClipOccurrenceId +
				"' did not resolve exactly once in its semantic stage.");
		}

		VALTAN_PRODUCT_EFFECT_CUE_VIEW PlaybackCue = *pCue;
		PlaybackCue.strEffectAssetId = Request.strEffectAssetId;
		VALTAN_PRODUCT_PREVIEW Preview;
		string PreviewError;
		bool_t bPreviewReady = false;

		if (pPattern->bAuthoringMasterManaged)
		{
			constexpr array<VALTAN_PATTERN_PREVIEW_PATH, 5u> PreviewPaths = {
				VALTAN_PATTERN_PREVIEW_PATH::NORMAL,
				VALTAN_PATTERN_PREVIEW_PATH::COUNTER_GROGGY,
				VALTAN_PATTERN_PREVIEW_PATH::WALL_GROGGY,
				VALTAN_PATTERN_PREVIEW_PATH::PART_BREAK,
				VALTAN_PATTERN_PREVIEW_PATH::CAPTURE_SUCCESS};

			for (const VALTAN_PATTERN_PREVIEW_PATH ePath : PreviewPaths)
			{
				if (Build_ValtanProductPreview(*pPattern, ePath, *pClip, PlaybackCue, Preview, PreviewError))
				{
					bPreviewReady = true;
					break;
				}
			}
		}
		else
		{
			/* 이전 형식이나 수동으로 만든 제품 행은 All Effects에서
			   사용하던 것처럼 해당 단계 안의 실제 배치를 유지한다. */
			Preview.Clip = *pClip;
			Preview.Cue = std::move(PlaybackCue);
			VALTAN_CLIP_OCCURRENCE_VIEW TimelineClip = *pClip;
			TimelineClip.iAuthoringWallMs = pStage->iDurationMs;
			Preview.TimelineClips = {std::move(TimelineClip)};
			Preview.iTimelineDurationMs = pStage->iDurationMs;
			bPreviewReady = 0u != pStage->iDurationMs;

			if (!bPreviewReady)
			{
				PreviewError = "the Product stage has no authoring wall.";
			}
		}

		if (!bPreviewReady)
		{
			return Reject_ValtanProductOpen(std::move(PreviewError));
		}

		bOpened = Try_OpenValtanAuthoredEffect(*pPath, Request.strEffectAssetId, Preview, false);
	}

	if (bOpened)
	{
		m_strValtanPatternEffectStatus =
			"Opened exact Boss Product occurrence in Effect Tool: " + Request.strPatternId + " / " +
			Request.strStageId + " / " + Request.strCueOccurrenceId;
	}
	else if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == *pPath)
	{
		m_strValtanPatternEffectStatus =
			"Exact Boss Product occurrence is waiting for the current Effect Save/Discard decision.";
	}
	else
	{
		m_strValtanPatternEffectStatus = "Exact Product Effect could not open: " + m_Preview.strStatus;
	}

	return bOpened;
}

bool CEffect_Tool::Reject_ValtanProductOpen(string Reason)
{
	m_strValtanPatternEffectStatus = "Valtan Boss Tool Product Effect open rejected: " + std::move(Reason);
	m_Preview.strStatus = m_strValtanPatternEffectStatus;

	return false;
}

bool_t CEffect_Tool::Consume_TypedEffectResourceOpenRequest(EFFECT_RESOURCE_KEY& OutKey)
{
	// 판단 1. m_PendingTypedEffectResourceOpen가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_PendingTypedEffectResourceOpen.has_value())
	{
		return false;
	}

	OutKey = std::move(*m_PendingTypedEffectResourceOpen);
	m_PendingTypedEffectResourceOpen.reset();

	return true;
}

bool_t CEffect_Tool::Update_EffectTool_PreviewOwner()
{
	if (Has_ClassMovieContext())
	{
		const auto movieLevel = Is_ValtanCinematicEditor() ? LEVEL::VALTAN_ARENA : LEVEL::CHARACTER_SELECT;

		if (CGameInstance::Get().Get_CurrentLevelID() != ETOUI(movieLevel))
		{
			(void)End_ClassMovieEditing();
		}
		else
		{
			m_pCharacterPreviewPanel->Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER::EFFECT_TOOL, false, {});
			m_Preview.bPlaying = false;
			return false; // 무비가 배우와 부착 관계를 소유하고 한 시계로 재생한다.
		}
	}

	m_pCharacterPreviewPanel->Refresh_Level();

	if (m_Sequencer.pSequencer)
	{
		m_pCharacterPreviewPanel->Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER::EFFECT_TOOL, false, {});

		if (m_Sequencer.pSequencer->Is_Active())
		{
			m_Preview.bPlaying = false;

			// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (auto preview = m_pWorldPreviewObject.lock())
			{
				preview->Set_Visible(false);
			}

			return false;
		}
	}

	return true;
}

// 호출 위치 · CEffect_Tool::Update
bool_t CEffect_Tool::Update_EffectTool_PreviewTarget(const f32_t fTimeDelta, bool_t& bValtanPatternDraftTimelineRebound)
{
	const bool_t bStandaloneValtanEffectActive =
		m_ActiveDocument.has_value() &&
		EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT == m_eActiveDocumentPreviewIntent;
	const bool_t bValtanPatternDraftActive =
		m_ActiveDocument.has_value() &&
		EFFECT_DOCUMENT_PREVIEW_INTENT::VALTAN_PATTERN_DRAFT == m_eActiveDocumentPreviewIntent;
	const bool_t bStaticAreaEffectActive =
		m_ActiveDocument.has_value() &&
		EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT == m_eActiveDocumentPreviewIntent;
	const bool_t bCombatObjectIndependentPreviewActive = m_ValtanCombatObjectIndependentPreview.has_value();

	/* 공유 발탄 아레나 복제본을 잠그는 경우는 저장하지 않은 비정적
	   작업이나 여러 원점을 쓰는 전투 객체의 재생 중이다.
	   저장을 마친 이펙트는 잠금을 놓아 다른 도구가 대상을 준비할
	   수 있게 한다. 샘플 도중에는 다른 도구가 대기 중인 보스의
	   상태를 덮어쓸 수 없다. */
	const bool_t bEffectDraftNeedsPreviewLock =
		(!m_Sequencer.pSequencer && !bStaticAreaEffectActive && Has_UnsavedWork()) ||
		bCombatObjectIndependentPreviewActive;

	m_pCharacterPreviewPanel->Set_SessionLock(
		CHARACTER_PREVIEW_LOCK_OWNER::EFFECT_TOOL,
		bEffectDraftNeedsPreviewLock,
		bCombatObjectIndependentPreviewActive
			? "Stop the independent combat-object preview before another Tool changes the locked Valtan target."
			: (bStandaloneValtanEffectActive
				   ? "Apply or discard Standalone Valtan Effect changes before another Tool changes the preview target."
				   : (bValtanPatternDraftActive
						  ? "Apply or discard Valtan Pattern Draft changes before another Tool changes the preview target."
						  : "Apply or discard Effect changes before changing target.")));

	const uint32_t iCurrentLevel = CGameInstance::Get().Get_CurrentLevelID();

	// 판단 1. 미리보기가 준비된 레벨과 현재 레벨이 다르면 이전 월드의 대상을 계속 갱신할 수 없다. 레벨 전환을 확인한 후 현재 장면에서 표시할 대상을 다시 정한다.
	if (m_iWorldPreviewLevel != UINT32_MAX && m_iWorldPreviewLevel != iCurrentLevel)
	{
		Release_WorldPreview(false);
	}

	if (!bCombatObjectIndependentPreviewActive && bEffectDraftNeedsPreviewLock && bStandaloneValtanEffectActive &&
		(nullptr == CAnimationTargetService::Resolve_Boss() || nullptr == CAnimationTargetService::Resolve_Model() ||
		 CAnimationTargetService::Resolve_AssetName() != VALTAN_ANIMATION_ASSET_NAME) &&
		!Prepare_ValtanStandaloneEffectTarget())
	{
		/* 대상 선택을 잠근 뒤에도 레벨 전환이나 외부의 대상 교체로
		   전용 보스가 사라질 수 있다. 그때는 여기서 중단해
		   이펙트가 장면의 일반 캐릭터에 잘못 부착되지 않도록 한다. */
		Release_WorldPreview(true);
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.strStatus = m_Preview.strPreviewAnimationStatus;
		return false;
	}

	const bool_t bValtanPatternDraftTargetInvalid =
		bEffectDraftNeedsPreviewLock && bValtanPatternDraftActive &&
		(nullptr == CAnimationTargetService::Resolve_Boss() || nullptr == CAnimationTargetService::Resolve_Model() ||
		 CAnimationTargetService::Resolve_AssetName() != VALTAN_ANIMATION_ASSET_NAME ||
		 m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration());

	if (bValtanPatternDraftTargetInvalid && !Prepare_ActiveValtanPatternDraftTimeline(!m_Preview.bPlaying))
	{
		Release_WorldPreview(true);
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.strStatus = m_Preview.strPreviewAnimationStatus;
		return false;
	}

	if (bValtanPatternDraftTargetInvalid)
	{
		bValtanPatternDraftTimelineRebound = true;
	}

	if (bStaticAreaEffectActive && m_StaticAreaPreviewPresentation.has_value() &&
		m_StaticAreaPreviewPresentation->pickup.has_value() && m_bValtanEtherFallPreviewPlaying)
	{
		const f32_t duration = m_StaticAreaPreviewPresentation->pickup->fallDurationMs * 0.001f;
		const f32_t delta = std::isfinite(fTimeDelta) ? (std::clamp)(fTimeDelta, 0.f, 0.1f) : 0.f;

		m_fValtanEtherPreviewFraction =
			(std::min)(1.f, m_fValtanEtherPreviewFraction + delta / (std::max)(0.001f, duration));

		if (m_fValtanEtherPreviewFraction >= 1.f)
		{
			m_bValtanEtherFallPreviewPlaying = false;
		}
	}

	if (bStaticAreaEffectActive && !Update_StaticAreaPreviewRoot())
	{
		Release_WorldPreview(true);
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.strStatus = "Static Area placement preview lost its typed transform; no actor fallback was used.";
		return false;
	}

	if (m_bReconstructedDiagnosticActive)
	{
		Update_ReconstructedDiagnosticRoot();
		return false;
	}

	if (m_bReconstructedSourceRuntimeActive)
	{
		Update_SynchronizedAnimationSequence();
		Update_ReconstructedSourceRuntimeTimeline(fTimeDelta);
		return false;
	}

	return true;
}

// 호출 위치 · CEffect_Tool::Update
void CEffect_Tool::Update_EffectTool_Playback(
	const f32_t fTimeDelta, const bool_t bSkipPreviewAdvance, const bool_t bTimelineRebound)
{
	Update_SynchronizedAnimationSequence();

	if (!m_ActiveDocument.has_value() && !(m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value()) &&
		!ranges::any_of(m_SynchronizedAnimationClips, &SYNCHRONIZED_ANIMATION_CLIP::iAuthoringWallMs))
	{
		return;
	}

	f32_t fSequentialAdvance = 0.f;
	bool_t bSeekAfterLoop = bTimelineRebound || bSkipPreviewAdvance;

	if (m_Preview.bPlaying && !bSkipPreviewAdvance)
	{
		const f32_t fPreviousTime = m_Preview.fTimeSeconds;
		const f32_t fPreviousEffectTime = Resolve_EffectSampleTime(fPreviousTime);
		f32_t fSynchronizedAnimationTime = 0.f;
		const bool_t bAnimationOwnsTime = Try_ResolveSynchronizedAnimationTime(fSynchronizedAnimationTime);

		// 판단 1. 동기 애니메이션이 시간을 소유하면 이펙트 시계를 같은 프레임에 따로 전진시키지 않는다. 반복 경계에서는 순방향 진행 대신 처음 위치를 다시 찾는다.
		if (bAnimationOwnsTime)
		{
			m_Preview.fTimeSeconds = (std::max)(0.f, fSynchronizedAnimationTime);
			bSeekAfterLoop = bSeekAfterLoop || m_Preview.fTimeSeconds + 0.0001f < fPreviousTime;
		}
		else
		{
			m_Preview.fTimeSeconds += (std::max)(0.f, fTimeDelta);

			if (ranges::any_of(m_SynchronizedAnimationClips, &SYNCHRONIZED_ANIMATION_CLIP::iAuthoringWallMs))
			{
				/* 원본 클립이 짧으면 단계가 끝날 때까지 마지막 자세를
				   유지할 수 있다. 이 동안 모델 시각은 멈추므로
				   다음 배치는 전체 패턴 시각에서 찾아야 같은 위치로
				   탐색했을 때 같은 결과를 얻는다. */
				Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);
			}
		}

		if (m_Preview.fTimeSeconds > m_Preview.fDurationSeconds)
		{
			if (m_Preview.bLoop)
			{
				const f32_t fLoopStart = (std::clamp)(Resolve_WorldPreviewStartTime(),
													  0.f,
													  (std::max)(0.f, m_Preview.fDurationSeconds - 0.001f));

				m_Preview.fTimeSeconds =
					fLoopStart +
					std::fmod(m_Preview.fTimeSeconds - fLoopStart, m_Preview.fDurationSeconds - fLoopStart);
				bSeekAfterLoop = true;
			}
			else
			{
				m_Preview.fTimeSeconds = m_Preview.fDurationSeconds;
				m_Preview.bPlaying = false;
				bSeekAfterLoop = true;
			}
		}

		if (!bSeekAfterLoop)
		{
			fSequentialAdvance =
				(std::max)(0.f, Resolve_EffectSampleTime(m_Preview.fTimeSeconds) - fPreviousEffectTime);
		}
	}

	Update_EffectTool_WorldPreview(bSeekAfterLoop, fSequentialAdvance);
}

// 호출 위치 · CEffect_Tool::Update_EffectTool_Playback
void CEffect_Tool::Update_EffectTool_WorldPreview(const bool_t bSeekAfterLoop, const f32_t fSequentialAdvance)
{
	if (m_ValtanCombatObjectIndependentPreview.has_value())
	{
		if (!Sync_ValtanCombatObjectIndependentPreview(bSeekAfterLoop))
		{
			const string Failure = m_Preview.strStatus;

			Release_WorldPreview(true);
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = false;
			m_Preview.strStatus = Failure;
		}

		return;
	}

	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	// 판단 1. pObject의 멤버 Is_RenderFailureIsolated에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pObject)
	{
		return;
	}

	if (pObject->Is_RenderFailureIsolated())
	{
		pObject->Set_Playing(false);
		pObject->Set_Visible(false);
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		Set_SynchronizedAnimationPaused(true);
		m_Preview.strStatus = pObject->Get_Status();
		return;
	}

	if (m_bValtanBossPatternTransformHistoryRequired)
	{
		if (!m_bValtanBossPatternTransformHistoryActive || !m_ActiveDocument.has_value() ||
			m_ActiveDocument->strEffectAssetId != m_strValtanBossPatternPreviewEffectAssetId)
		{
			pObject->Set_Playing(false);
			pObject->Set_Visible(false);
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = false;
			Set_SynchronizedAnimationPaused(true);
			m_Preview.strStatus = "World preview hidden: Valtan 420633 exact b_effectroot history is unavailable.";
			return;
		}

		if (bSeekAfterLoop)
		{
			Reset_ProductCueSnapshot();
			Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);
		}

		const VALTAN_HISTORY TransformProvider{*this};
		const f32_t fEffectSampleTime = Resolve_EffectSampleTime(m_Preview.fTimeSeconds);
		string TransformError;
		bool_t bHistoryAdvanced = true;

		if (bSeekAfterLoop ||
			std::abs(pObject->Get_PreviewFixedStepClockSeconds() - static_cast<f64_t>(fEffectSampleTime)) > 1.0e-5 &&
				fSequentialAdvance <= 0.f)
		{
			bHistoryAdvanced = Seek_ValtanBossPatternTransformHistory(pObject, fEffectSampleTime, TransformError);
		}
		else if (fSequentialAdvance > 0.f)
		{
			bHistoryAdvanced =
				pObject->Advance_PreviewWithTransformHistory(fSequentialAdvance, TransformProvider, TransformError);
		}

		if (!bHistoryAdvanced)
		{
			pObject->Set_Playing(false);
			pObject->Set_Visible(false);
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = false;
			Set_SynchronizedAnimationPaused(true);
			m_bValtanBossPatternTransformHistoryActive = false;
			m_Preview.strStatus = "World preview hidden: Valtan 420633 anchor history failed: " + TransformError;
			return;
		}

		pObject->Set_Visible(m_Preview.bPreviewVisibleRequested);

		if (m_Preview.bPreviewVisibleRequested)
		{
			m_Preview.strStatus = "Valtan 420633 preview follows exact B_EffectRoot / b_effectroot history.";
		}

		return;
	}

	if (bSeekAfterLoop)
	{
		Reset_ProductCueSnapshot();
		Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);
	}

	/* 반복 재생으로 시각을 옮긴 뒤 부착 위치를 다시 구한다.
	   이번 틱에 제출하는 이펙트가 새로 고른 애니메이션
	   자세를 따라야 한다. */
	const EFFECT_DOCUMENT_DESC& SourceAnchorDocument =
		m_WorldPreviewDocument.has_value()
			? *m_WorldPreviewDocument
			: (m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value() ? *m_SourcePreviewDocument
																				   : *m_ActiveDocument);
	unordered_map<string, float4x4_t> SourceAnchorWorlds;
	string SourceAnchorError;
	const bool_t bSourceAnchorsResolved = Resolve_ToolSourceAnchorWorlds(
		SourceAnchorDocument,
		m_ValtanProductPreview.has_value() ? &m_ValtanProductPreview->Cue : nullptr,
		SourceAnchorWorlds,
		SourceAnchorError);

	if (!bSourceAnchorsResolved && Has_RequiredSourceFollowAttachments(SourceAnchorDocument))
	{
		m_Preview.bPlaying = false;
		pObject->Set_Playing(false);
		Set_SynchronizedAnimationPaused(true);
		m_Preview.strStatus = "Source anchor unavailable; previous preview preserved: " + SourceAnchorError;
		return;
	}

	pObject->Set_SourceAnchorWorlds(std::move(SourceAnchorWorlds));

	if (!bSourceAnchorsResolved)
	{
		m_Preview.strStatus = "World preview source anchor unavailable: " + SourceAnchorError;
	}
	else if (0u == m_Preview.strStatus.find("World preview source anchor unavailable:"))
	{
		m_Preview.strStatus = "World preview source anchors resolved.";
	}

	float4x4_t Root{};
	const bool_t bRootResolved = Resolve_PreviewRoot(Root);
	const bool_t bCueVisible = Is_ProductCueVisible(m_Preview.fTimeSeconds);
	pObject->Set_Visible(m_Preview.bPreviewVisibleRequested && bRootResolved && bCueVisible);

	if (m_Preview.bPreviewVisibleRequested && bRootResolved && bCueVisible)
	{
		if (0u == m_Preview.strStatus.find("World preview hidden:"))
		{
			m_Preview.strStatus = "World preview anchor resolved.";
		}
	}
	else if (m_Preview.bPreviewVisibleRequested && bRootResolved && !bCueVisible && Has_ProductCuePreview())
	{
		m_Preview.strStatus = "Product cue is outside its admitted start/end window.";
	}
	else if (m_Preview.bPreviewVisibleRequested)
	{
		if (Has_ProductCuePreview())
		{
			const string& strCueAnchor = m_ProductPreview.has_value() ? m_ProductPreview->ProductCue.Cue.strAnchorSlotId
																	  : m_ValtanProductPreview->Cue.strAnchorSlotId;

			m_Preview.strStatus =
				"World preview hidden: Product cue cannot resolve " +
				("root" == strCueAnchor ? string("its root anchor.") : string("anchor '") + strCueAnchor + "'.");
		}
		else
		{
			m_Preview.strStatus = "World preview hidden: current target cannot resolve " +
								  (EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT == m_Preview.ePreviewPivotKind
									   ? string("its root pivot.")
									   : string("anchor '") + m_Preview.strPreviewAnchorSlotId + "'.");
		}
	}

	if (!m_Preview.bPreviewVisibleRequested)
	{
		return;
	}

	if (bSeekAfterLoop)
	{
		const f32_t fEffectSampleSeconds = Resolve_EffectSampleTime(m_Preview.fTimeSeconds);
		string HistoryError;

		if (!Seek_WorldPreviewWithSourceAnchorHistory(
				pObject,
				SourceAnchorDocument,
				fEffectSampleSeconds,
				HistoryError))
		{
			if (Has_RequiredSourceFollowAttachments(SourceAnchorDocument) && !m_SynchronizedAnimationClips.empty())
			{
				m_Preview.bPlaying = false;
				pObject->Set_Playing(false);
				Set_SynchronizedAnimationPaused(true);
				m_Preview.strStatus = "Hand history seek failed; previous preview preserved: " + HistoryError;
				return;
			}

			if (bRootResolved)
			{
				pObject->Set_RootWorld(Root);
			}

			pObject->Set_SampleTime(fEffectSampleSeconds);
			m_Preview.strStatus = "Loop seek used current-pose fallback: " + HistoryError;
		}
	}

	else if (bRootResolved && fSequentialAdvance > 0.f)
	{
		pObject->Advance_Preview(fSequentialAdvance, Root);
	}
	else if (bRootResolved)
	{
		pObject->Set_RootWorld(Root);
	}
}

void CEffect_Tool::Render_EffectToolWindow()
{
	ImGui::SetNextWindowPos(ImVec2(10.f, 35.f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(620.f, 760.f), ImGuiCond_FirstUseEver);

	const bool_t bWindowVisible = ImGui::Begin("Effect Tool V1###EffectToolV1");

	Render_PendingDocumentLoadModal();

	if (!bWindowVisible)
	{
		ImGui::End();
		return;
	}

	ImGui::TextUnformatted(
		"Build individual Elements, combine them into one Effect, then tune each Element in Effect Detail.");

	const ImGuiIO& IO = ImGui::GetIO();
	ImGui::TextDisabled("FPS %.1f | Frame %.2f ms", IO.Framerate, IO.DeltaTime > 0.f ? IO.DeltaTime * 1000.f : 0.f);
	Render_ActiveAuthoredEffectTree();

	// 선택 목록과 리소스 연결을 같은 창에 두고 Detail은 수치 편집을 담당한다.
	// 카드의 Bind/Reset은 문서를 교체할 수 있으므로 선택 포인터는 표시 전에만 읽는다.
	const EFFECT_ELEMENT_DESC* pSelectedElement = Find_SelectedElement();
	const bool_t bElementSelection = EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection ||
									 EFFECT_DETAIL_SELECTION::EMITTER == m_EffectDetail.eSelection;

	// 판단 1. ‘Selected Element Resources’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (bElementSelection && pSelectedElement && pSelectedElement->eKind != EFFECT_ELEMENT_KIND::LIGHT &&
		pSelectedElement->eKind != EFFECT_ELEMENT_KIND::SCREEN_POST &&
		ImGui::CollapsingHeader("Selected Element Resources", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::PushID("SelectedElementResources");
		ImGui::TextWrapped(
			"Element: %s",
			pSelectedElement->strDisplayName.empty() ? pSelectedElement->strElementId.c_str()
													 : pSelectedElement->strDisplayName.c_str());

		const bool_t bAdapterPacketInspection =
			EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource &&
			nullptr != m_pSelectedVisualSourceProjection &&
			m_pSelectedVisualSourceProjection->Get_ProjectionKind() ==
				EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1;

		ImGui::BeginDisabled(bAdapterPacketInspection);
		Render_ResourceSlots(false);

		// 판단 1-1. ‘Resource Library’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::CollapsingHeader("Resource Library##SelectedElementBinding"))
		{
			ImGui::InputText(
				"Resource Filter##SelectedElementBinding",
				m_ResourceBrowser.ResourceFilter.data(),
				m_ResourceBrowser.ResourceFilter.size());
			Render_ResourceGrid(false);
		}

		if (!m_ResourceBrowser.strStatus.empty())
		{
			ImGui::TextWrapped("%s", m_ResourceBrowser.strStatus.c_str());
		}

		ImGui::EndDisabled();
		ImGui::PopID();
	}

	Render_MeshAuthoringWorkbench();

	if (ImGui::CollapsingHeader("Change Anchor"))
	{
		Render_SelectedElementFollowControls();
	}

	ImGui::End();
}

// 다른 이펙트를 열기 전에 미저장 변경이 있으면 현재·대상 에셋을 보여 주는 대화상자에서 저장·폐기·취소 선택을 처리한다.
void CEffect_Tool::Render_PendingDocumentLoadModal()
{
	if (m_bPendingDocumentLoadModalRequested && m_PendingDocumentLoad.has_value())
	{
		ImGui::OpenPopup("Unsaved Effect Changes");
		m_bPendingDocumentLoadModalRequested = false;
	}

	if (!ImGui::BeginPopupModal("Unsaved Effect Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	const char* pCurrentAsset = m_ActiveDocument.has_value() ? m_ActiveDocument->strEffectAssetId.c_str() : "(none)";
	const char* pTargetAsset =
		m_PendingDocumentLoad.has_value() ? m_PendingDocumentLoad->strSelectionId.c_str() : "(none)";

	ImGui::Text("Current: %s", pCurrentAsset);
	ImGui::Text("Load: %s", pTargetAsset);
	ImGui::Separator();
	ImGui::TextWrapped("The following in-memory drafts block this load:");

	if (m_bDocumentDirty || m_bOccurrenceTuningDirty || Has_UnappliedDetailDraft())
	{
		ImGui::BulletText("Active Effect / occurrence tuning");
	}

	if (m_bValtanAreaMapEffectDirty)
	{
		ImGui::BulletText("Valtan Area Map Effect placement/surface draft");
	}

	if (m_UnpublishedStaticAreaWorldDraft.has_value())
	{
		ImGui::BulletText("Unsaved static world Effect registration draft");
		ImGui::TextDisabled(
			"Register in Area or use Discard & Load; an unregistered Area draft must be registered before it can be loaded by the world.");
	}

	if (Has_UnappliedDetailDraft())
	{
		ImGui::TextDisabled("Save & Load requires Apply or Revert for the open Detail draft first.");
	}

	ImGui::BeginDisabled(Has_UnappliedDetailDraft() || m_UnpublishedStaticAreaWorldDraft.has_value());

	if (ImGui::Button("Save All & Load"))
	{
		if (Execute_PendingDocumentLoad(true))
		{
			ImGui::CloseCurrentPopup();
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Discard Listed Drafts & Load"))
	{
		if (Execute_PendingDocumentLoad(false))
		{
			ImGui::CloseCurrentPopup();
		}
	}

	ImGui::SameLine();

	// 판단 1. ‘Cancel’에 선택 입력이 들어온 프레임에만 m_PendingDocumentLoad의 소유 참조를 해제한다.
	if (ImGui::Button("Cancel"))
	{
		if (m_PendingDocumentLoad.has_value() &&
			m_PendingDocumentLoad->ePreviewIntent == EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT &&
			!m_PendingDocumentLoad->strValtanPatternId.empty())
		{
			m_strValtanPatternEffectStatus =
				"Cancelled Open Existing Effect; the current Effect and Product connections are unchanged.";
		}

		m_PendingDocumentLoad.reset();
		m_strDocumentStatus = "Cancelled the pending Effect document load.";
		ImGui::CloseCurrentPopup();
	}

	if (!m_strDocumentStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strDocumentStatus.c_str());
	}

	ImGui::EndPopup();
}

void CEffect_Tool::Render_EffectTypeSelector()
{
	ImGui::TextUnformatted("Effect Type");

	for (int32_t iKind = 0; iKind < static_cast<int32_t>(EFFECT_ELEMENT_KIND::END); ++iKind)
	{
		if (0 != iKind)
		{
			ImGui::SameLine();
		}

		const EFFECT_ELEMENT_KIND eKind = static_cast<EFFECT_ELEMENT_KIND>(iKind);

		// 판단 1. 이펙트 요소 종류를 선택하면 그 종류에서 사용할 리소스 파일 종류도 함께 바꾼다.
		if (ImGui::RadioButton(Kind_Label(eKind), m_eSelectedEffectType == eKind))
		{
			m_eSelectedEffectType = eKind;
			m_ResourceBrowser.strSelectedResourceSlotId = Default_SlotId(eKind);
			m_ResourceBrowser.eResourceLibraryFileKind = EFFECT_ELEMENT_KIND::MESH == eKind
															 ? EFFECT_RESOURCE_FILE_KIND::MODEL
															 : EFFECT_RESOURCE_FILE_KIND::TEXTURE;
		}
	}
}

void CEffect_Tool::Render_MeshAuthoringWorkbench()
{
	if (!m_bMeshAuthoringDraftInitialized)
	{
		Reset_MeshAuthoringDraft();
	}

	ImGui::SeparatorText("Element Authoring");
	static constexpr array<EFFECT_AUTHORING_FAMILY, 6u> FAMILIES{
		EFFECT_AUTHORING_FAMILY::MESH,
		EFFECT_AUTHORING_FAMILY::SPRITE,
		EFFECT_AUTHORING_FAMILY::MESH_PARTICLE,
		EFFECT_AUTHORING_FAMILY::SPRITE_PARTICLE,
		EFFECT_AUTHORING_FAMILY::LOCAL_DECAL,
		EFFECT_AUTHORING_FAMILY::TRAIL_RIBBON};

	ImGui::TextUnformatted("Element Type");

	for (size_t iFamily = 0u; iFamily < FAMILIES.size(); ++iFamily)
	{
		if (0u != iFamily % 3u)
		{
			ImGui::SameLine();
		}

		const EFFECT_AUTHORING_FAMILY eFamily = FAMILIES[iFamily];

		if (ImGui::RadioButton(AuthoringFamily_Label(eFamily), m_eSelectedAuthoringFamily == eFamily))
		{
			const string strLayerId = m_NewElementId.data();

			m_eSelectedAuthoringFamily = eFamily;
			m_eSelectedEffectType = AuthoringFamily_Kind(eFamily);
			Reset_MeshAuthoringDraft();
			Copy_Buffer(m_NewElementId.data(), m_NewElementId.size(), strLayerId);
		}
	}

	const bool_t bSourceRuntimeDraft =
		m_SourceElementPresetSelection.has_value() && m_SourceElementPresetSelection->bPreserveSourceRuntime;

	// 판단 1. ‘Layer Resources’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (m_SourceElementPresetSelection.has_value() &&
		(!bSourceRuntimeDraft || ImGui::CollapsingHeader("Layer Resources")))
	{
		const SOURCE_ELEMENT_PRESET_SELECTION& Loaded = *m_SourceElementPresetSelection;

		if (!bSourceRuntimeDraft)
		{
			ImGui::SeparatorText("Imported Element Draft");
			ImGui::TextDisabled(
				"Editable seed copy. Current Effect changes only after Create Element; Save Changes is the only Data File write.");
		}

		ImGui::Text(
			"Editable Type: %s | Source Family: %s",
			AuthoringFamily_Label(m_eSelectedAuthoringFamily),
			Loaded.strSourceFamily.c_str());
		static constexpr array<string_view, 9u> SUMMARY_SLOTS{
			EFFECT_MESH_SHAPE_SLOT_ID,
			"base",
			"noise",
			"mask",
			"emissive",
			"dissolve",
			"base2",
			"mask2",
			"noise2"};
		static constexpr array<const char*, 9u>
			SUMMARY_LABELS{"WModel", "Base", "Noise", "Mask", "Emissive", "Dissolve", "Base 2", "Mask 2", "Noise 2"};

		for (size_t iSlot = 0u; iSlot < SUMMARY_SLOTS.size(); ++iSlot)
		{
			const EFFECT_RESOURCE_BINDING_DESC* pBinding = Find_Binding(m_MeshAuthoringDraft, SUMMARY_SLOTS[iSlot]);
			ImGui::TextWrapped(
				"%s: %s",
				SUMMARY_LABELS[iSlot],
				nullptr == pBinding ? "(not bound)" : pBinding->strAssetId.c_str());
		}

		// 판단 1-1. ‘Source Identity’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::TreeNodeEx("Source Identity", ImGuiTreeNodeFlags_OpenOnArrow))
		{
			ImGui::TextWrapped("%s", Loaded.strSourceRecordId.c_str());
			ImGui::TreePop();
		}
	}

	ImGui::SeparatorText("Create Element Draft");
	ImGui::InputText("Layer Name (optional)", m_NewElementId.data(), m_NewElementId.size());
	ImGui::InputText(
		"Resource Filter",
		m_ResourceBrowser.ResourceFilter.data(),
		m_ResourceBrowser.ResourceFilter.size());

	// 판단 2. 가져온 원본의 본/socket은 유지하고 빈 생성본만 공통 부착 입력을 받는다.
	if (!bSourceRuntimeDraft)
	{
		ImGui::SeparatorText("Element Bone Attachment");
		ImGui::PushID("NewElementAnchor");
		Render_ElementAnchorDraft(m_NewElementAnchorDraft, Can_EditElementFollowAttachment(m_MeshAuthoringDraft));
		ImGui::PopID();

		if (m_NewElementAnchorDraft.bBoneFollow && EFFECT_ELEMENT_KIND::PARTICLE == m_MeshAuthoringDraft.eKind)
		{
			ImGui::TextDisabled("New Bone Follow particles use Local Space so existing particles follow the bone.");
		}
	}

	string AnchorError;
	const bool_t bAnchorReady =
		bSourceRuntimeDraft ||
		(Validate_ElementAnchorDraft(m_NewElementAnchorDraft, AnchorError) &&
		 (!m_NewElementAnchorDraft.bBoneFollow || Can_EditElementFollowAttachment(m_MeshAuthoringDraft)));

	const EFFECT_RESOURCE_BINDING_DESC* pMesh = Find_Binding(m_MeshAuthoringDraft, EFFECT_MESH_SHAPE_SLOT_ID);
	const bool_t bArtistFSeedTargetsDifferentParent =
		m_SourceElementPresetSelection.has_value() &&
		m_SourceElementPresetSelection->strSourceEffectAssetId == ARTIST_F_VISUAL_PROGRAM_ASSET_ID &&
		(!m_ActiveDocument.has_value() || m_ActiveDocument->strEffectAssetId != ARTIST_F_UNIFIED_EFFECT_ASSET_ID);
	const bool_t bMeshParticleNeedsCarrier =
		EFFECT_AUTHORING_FAMILY::MESH_PARTICLE == m_eSelectedAuthoringFamily && nullptr == pMesh;
	const bool_t bCanCreateElement = m_ActiveDocument.has_value() && !Has_UnappliedDetailDraft() &&
									 !m_bOccurrenceTuningDirty &&
									 (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource ||
									  EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource) &&
									 !bMeshParticleNeedsCarrier && !bArtistFSeedTargetsDifferentParent && bAnchorReady;

	if (ImGui::Button("Reset Element Draft"))
	{
		Reset_MeshAuthoringDraft();
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!bCanCreateElement);

	if (ImGui::Button("Create Element"))
	{
		Try_CreateElementDraft();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Refresh Resources"))
	{
		Refresh_ResourceCatalog();
	}

	if (!m_ActiveDocument.has_value() || (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource &&
										  EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource))
	{
		ImGui::TextDisabled("Create or open one editable Current Effect before adding an Element.");
	}
	else if (!bAnchorReady)
	{
		ImGui::TextWrapped(
			"%s",
			AnchorError.empty() ? "This source Element keeps its original attachment." : AnchorError.c_str());
	}
	else if (bMeshParticleNeedsCarrier)
	{
		ImGui::TextDisabled("Choose a WModel seed below. Edit the created Element in Effect Detail.");
	}
	else if (bArtistFSeedTargetsDifferentParent)
	{
		ImGui::TextDisabled("Open Artist F > Editable Skill Effect before creating this Track A Seed.");
	}
	else
	{
		ImGui::TextDisabled("Select an Element to tune it in Effect Detail.");
	}

	if (!m_strElementStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strElementStatus.c_str());
	}

	if (!bSourceRuntimeDraft && (m_SourceElementPresetSelection.has_value() ||
								 EFFECT_AUTHORING_FAMILY::MESH_PARTICLE == m_eSelectedAuthoringFamily))
	{
		if (ImGui::CollapsingHeader("Optional Element Seed Resources"))
		{
			Render_ResourceSlots(true);
			Render_ResourceGrid(true);

			if (!m_ResourceBrowser.strStatus.empty())
			{
				ImGui::TextWrapped("%s", m_ResourceBrowser.strStatus.c_str());
			}
		}
	}
}

// m_Preview.bPreviewVisibleRequested를 false로 되돌린다.
void CEffect_Tool::Hide_WorldPreview()
{
	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Stop();
	}

	m_bValtanEtherFallPreviewPlaying = false;

	if (Has_ClassMovieContext() && m_ClassMovieCallbacks.stop)
	{
		m_ClassMovieCallbacks.stop();
	}

	m_Preview.bPlaying = false;
	m_Preview.bPreviewVisibleRequested = false;
	Release_WorldPreview(true);
	m_Preview.strStatus = "World preview hidden; the loaded Document and Effect Detail values were preserved.";
}

// 호출 위치 · CEffect_Tool::Update_EffectTool_PreviewTarget
// m_pWorldPreviewObject, m_WorldPreviewDocument, m_pVisualPreviewProjection의 참조를 해제한다. m_bReconstructedSourceRuntimeActive를 false로 되돌린다.
void CEffect_Tool::Release_WorldPreview(const bool_t bRemoveFromLayer)
{
	Clear_ValtanCombatObjectIndependentPreview();

	const bool_t bWasReconstructedSourceRuntimeActive = m_bReconstructedSourceRuntimeActive;
	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	if (bRemoveFromLayer && nullptr != pObject && m_iWorldPreviewLevel == CGameInstance::Get().Get_CurrentLevelID())
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(m_iWorldPreviewLevel, PREVIEW_LAYER, pObject);
	}

	m_pWorldPreviewObject.reset();
	m_WorldPreviewDocument.reset();
	m_Preview.bSkipNextWorldPreviewDelta = false;
	m_pVisualPreviewProjection.reset();
	m_iWorldPreviewLevel = UINT32_MAX;
	m_bReconstructedDiagnosticActive = false;
	m_bReconstructedSourceRuntimeActive = false;
	Reset_ReconstructedSourceRuntimeTimeline();
	Reset_ValtanBossPatternTransformHistory();

	if (bWasReconstructedSourceRuntimeActive)
	{
		Set_SynchronizedAnimationPaused(true);
		Reset_SynchronizedAnimationSequence();
	}
}

// EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT 값을 m_eActiveDocumentSource에 기록한다. 0.f 값을 m_Preview.fTimeSeconds에 대응시켜 기록한다.
void CEffect_Tool::Discard_ActiveDocument()
{
	if (!End_ClassMovieEditing())
	{
		m_strDocumentStatus = m_strClassMovieStatus;
		return;
	}

	if (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_ElementPreview())
	{
		m_Sequencer.pSequencer->Stop();
	}

	m_MarkedElementIds.clear();
	Release_WorldPreview(true);
	Clear_ProductCuePreview();
	Reset_RuntimeOccurrenceTuningSession();
	Clear_DocumentHistory();
	m_ActiveDocument.reset();
	m_ActiveRegistryBoundTestProvenance.reset();
	Clear_ActiveDocumentDrawableStatus();
	m_ActiveDocumentPath.clear();
	m_strActiveDocumentBaselineCanonical.clear();
	m_eActiveDocumentSource = EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT;
	m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT;
	m_strActiveValtanPatternDraftId.clear();
	m_eActiveValtanPatternDraftPreviewPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
	m_StaticAreaPreviewPresentation.reset();
	m_UnpublishedStaticAreaWorldDraft.reset();
	Reset_ParticleSystemDraft();
	Reset_DetailDraft();
	m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::NONE;
	m_EffectDetail.strSelectedElementId.clear();
	m_EffectDetail.strSelectedElementGroupId.clear();
	m_EffectDetail.strSelectedModelCueId.clear();
	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();
	m_Preview.strPreviewIsolationModelCueId.clear();
	m_Preview.ePreviewIsolationAuthoringFamily = EFFECT_AUTHORING_FAMILY::END;
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_EffectDetail.strSelectedComponentId.clear();
	m_EffectDetail.strSelectedEmitterId.clear();
	m_EffectDetail.strSelectedSourceModuleId.clear();
	m_ResourceBrowser.strSelectedResourceAssetId.clear();
	m_bDocumentDirty = false;
	m_bActiveDocumentMatchesRuntime = false;
	m_Preview.bPlaying = false;
	m_Preview.fTimeSeconds = 0.f;
	Reset_SynchronizedAnimationSequence();
	Release_WorldPreview(true);
	m_strDocumentStatus =
		"Unloaded the in-memory Effect Document and hid its preview; the saved Data File was preserved.";
}

void CEffect_Tool::Reset_MeshAuthoringDraft()
{
	m_SourceElementPresetSelection.reset();
	m_NewElementAnchorDraft = {};
	m_MeshAuthoringDraft = {};
	m_MeshAuthoringDraft.eKind = AuthoringFamily_Kind(m_eSelectedAuthoringFamily);
	m_MeshAuthoringDraft.Renderer = {};
	m_MeshAuthoringDraft.strGroupId = "manual.hit1";
	m_MeshAuthoringDraft.Material.strTemplateId = string(EFFECT_STANDARD_MATERIAL_TEMPLATE_ID);
	m_MeshAuthoringDraft.Material.eRenderProfile = EFFECT_RENDER_PROFILE::ALPHA_TWO_SIDED_DEPTH_READ;
	m_MeshAuthoringDraft.Detail.Mesh.bUseModelMaterial = false;
	m_MeshAuthoringDraft.Detail.Timing.fLifeTimeSeconds = 5.f;

	// 판단 1. 작성 계열에 따라 모델 슬롯과 텍스처 슬롯의 의미가 달라진다. Mesh·Decal·Ribbon의 시작 크기와 선택 가능한 자원 종류를 해당 계열에 맞춘다.
	if (AuthoringFamily_RequiresMesh(m_eSelectedAuthoringFamily))
	{
		/* WModel의 원본 단위는 가져올 때 변환한다. Element
		   변환을 항등값으로 시작해 아티스트가 지정한 크기가
		   그대로 적용되고 0.01 배율이 두 번 곱해지지 않게 한다. */
		m_MeshAuthoringDraft.Detail.Mesh.fModelPreScale = EFFECT_MANUAL_MESH_DEFAULT_SCALE;
	}

	if (EFFECT_AUTHORING_FAMILY::MESH_PARTICLE == m_eSelectedAuthoringFamily ||
		EFFECT_AUTHORING_FAMILY::SPRITE_PARTICLE == m_eSelectedAuthoringFamily)
	{
		EFFECT_PARTICLE_DESC& Particle = m_MeshAuthoringDraft.Detail.Particle;
		Particle.iMaxParticles = 1u;
		Particle.fSpawnRatePerSecond = 0.f;
		Particle.iBurstCount = 1u;
		Particle.iRandomSeed = 1u;
		Particle.vLifeTimeSeconds = {2.f, 2.f};
		Particle.vInitialPositionMin = {};
		Particle.vInitialPositionMax = {};
		Particle.vInitialVelocityMin = {};
		Particle.vInitialVelocityMax = {};
		Particle.vAcceleration = {};

		const f32_t fSize = EFFECT_AUTHORING_FAMILY::MESH_PARTICLE == m_eSelectedAuthoringFamily ? 1.f : 0.75f;
		Particle.vStartSize = {fSize, fSize};
		Particle.vEndSize = {fSize, fSize};
		Particle.bLocalSpace = true;
		Particle.bBillboard = EFFECT_AUTHORING_FAMILY::SPRITE_PARTICLE == m_eSelectedAuthoringFamily;
	}

	if (EFFECT_AUTHORING_FAMILY::LOCAL_DECAL == m_eSelectedAuthoringFamily)
	{
		m_MeshAuthoringDraft.Detail.Decal.vSize = {3.5f, 3.5f};
		m_MeshAuthoringDraft.Detail.Decal.fDepth = 1.f;
	}

	if (EFFECT_AUTHORING_FAMILY::TRAIL_RIBBON == m_eSelectedAuthoringFamily)
	{
		m_MeshAuthoringDraft.Detail.Transform.vVelocityPerSecond = {1.f, 0.f, 0.f};
		m_MeshAuthoringDraft.Detail.Trail.fPointLifeTimeSeconds = 0.75f;
		m_MeshAuthoringDraft.Detail.Trail.fStartWidth = 0.25f;
		m_MeshAuthoringDraft.Detail.Trail.fEndWidth = 0.1f;
	}

	m_MeshAuthoringDraft.SourceRecipe = {};
	m_MeshAuthoringDraft.SourcePresentation = {};
	m_MeshAuthoringDraft.ActionCueAttachment = {};
	m_MeshAuthoringDraft.TransformInheritance = {};
	m_bMeshAuthoringDraftInitialized = true;
	m_NewElementId[0u] = '\0';

	const bool_t bRequiresMesh = AuthoringFamily_RequiresMesh(m_eSelectedAuthoringFamily);

	m_ResourceBrowser.strSelectedResourceSlotId =
		bRequiresMesh ? string(EFFECT_MESH_SHAPE_SLOT_ID) : string(EFFECT_STANDARD_MATERIAL_INPUTS.front().strSlotId);
	m_ResourceBrowser.strSelectedResourceAssetId.clear();
	m_ResourceBrowser.eResourceLibraryFileKind =
		bRequiresMesh ? EFFECT_RESOURCE_FILE_KIND::MODEL : EFFECT_RESOURCE_FILE_KIND::TEXTURE;
	m_ResourceBrowser.iResourceViewRevision = UINT64_MAX;
}

// m_EffectDetail.strStatus에 보관한 항목을 비운다. m_EffectDetail.ParticleSystemDraft의 참조를 해제한다.
void CEffect_Tool::Reset_ParticleSystemDraft()
{
	m_EffectDetail.ParticleSystemDraft.reset();
	m_EffectDetail.bParticleSystemDraftDirty = false;
	m_EffectDetail.strStatus.clear();
}

// m_EffectDetail.strDetailDraftElementId, m_EffectDetail.strDetailDraftCapabilityReason, m_EffectDetail.strStatus에 보관한 항목을 비운다. m_EffectDetail.ElementDraft의 참조를 해제한다.
void CEffect_Tool::Reset_DetailDraft()
{
	m_EffectDetail.ElementDraft.reset();
	m_EffectDetail.strDetailDraftElementId.clear();
	m_EffectDetail.strDetailDraftCapabilityReason.clear();
	m_EffectDetail.bDetailDraftDirty = false;
	m_EffectDetail.bDetailDraftPortableRecipeReadOnly = false;
	m_EffectDetail.bDetailDraftCapabilityDeferred = false;
	m_EffectDetail.bDetailDraftPreviewPending = false;
	m_EffectDetail.bDetailDraftPreviewRestartRequested = false;
	m_EffectDetail.fDetailDraftPreviewDueSeconds = 0.0;
	m_EffectDetail.strStatus.clear();
}

// m_ActiveDocument가 설정되지 않은 경우 또는 Is_CompilerOwnedPortableRecipe(*m_ActiveDocument, Element) 검사를 통과하지 못한 경우 이 단계에서 반환한다. false 값을 m_EffectDetail.bDetailDraftPortableRecipeReadOnly에 기록한다.
void CEffect_Tool::Refresh_DetailDraftAdmission(const EFFECT_ELEMENT_DESC& Element)
{
	m_EffectDetail.bDetailDraftPortableRecipeReadOnly = false;
	m_EffectDetail.bDetailDraftCapabilityDeferred = false;
	m_EffectDetail.strDetailDraftCapabilityReason.clear();

	if (!m_ActiveDocument.has_value() || !Is_CompilerOwnedPortableRecipe(*m_ActiveDocument, Element))
	{
		return;
	}

	m_EffectDetail.bDetailDraftPortableRecipeReadOnly = true;

	if (EFFECT_ELEMENT_KIND::PARTICLE != Element.eKind)
	{
		return;
	}

	EFFECT_ELEMENT_DESC PortableProbe = Element;
	string Error;

	// 판단 1. 컴파일러가 소유한 입자 레시피를 일반 재생 carrier로 실제 변환해 편집 가능 여부를 결정한다. 실패하면 해당 근거를 세부 편집 상태에 보관한다.
	if (CEffectDocumentCodec::Apply_PortableAuthoredParticleRuntimeCarrier(Element, PortableProbe, Error))
	{
		return;
	}

	m_EffectDetail.bDetailDraftCapabilityDeferred = true;
	m_EffectDetail.strDetailDraftCapabilityReason =
		Error.empty() ? "The current SourceRecipe is outside the ordinary portable Particle capability."
					  : std::move(Error);
}

// m_EffectDetail.strStatus에 보관한 항목을 비운다. m_EffectDetail.ModelCueDraft의 참조를 해제한다.
void CEffect_Tool::Reset_ModelCueDraft()
{
	m_EffectDetail.ModelCueDraft.reset();
	m_EffectDetail.bModelCueDraftDirty = false;
	m_EffectDetail.ModelCueAssetIdDraft[0u] = '\0';
	m_EffectDetail.ModelCueClipNameDraft[0u] = '\0';
	m_EffectDetail.strStatus.clear();
}

// m_ProductPreview가 설정된 경우 그리고 m_SourcePreviewDocument가 설정된 경우 이 단계에서 반환한다. m_ProductPreview에 has_value를 전달한다.
void CEffect_Tool::Recalculate_PreviewDuration()
{
	// 판단 1. 제품 미리보기는 원본 문서나 발탄 소유 단계의 시간 범위를 따른다. 일반 저작 문서의 수명 합계를 적용하기 전에 어떤 시계가 주인인지 가른다.
	if (m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value())
	{
		Recalculate_PreviewDuration(*m_SourcePreviewDocument);
		return;
	}

	if (!m_ActiveDocument.has_value())
	{
		m_Preview.fDurationSeconds = 0u == m_iValtanWorldOwnerStageDurationMs
										 ? 1.f
										 : static_cast<f32_t>(m_iValtanWorldOwnerStageDurationMs) * 0.001f;
		m_Preview.fTimeSeconds = std::clamp(m_Preview.fTimeSeconds, 0.f, m_Preview.fDurationSeconds);
		return;
	}

	Recalculate_PreviewDuration(*m_ActiveDocument);
}

void CEffect_Tool::Recalculate_PreviewDuration(const EFFECT_DOCUMENT_DESC& Document)
{
	if (m_ValtanCombatObjectIndependentPreview.has_value())
	{
		m_Preview.fDurationSeconds =
			static_cast<f32_t>(m_ValtanCombatObjectIndependentPreview->iTimelineDurationMs) * 0.001f;
		m_Preview.fTimeSeconds = std::clamp(m_Preview.fTimeSeconds, 0.f, m_Preview.fDurationSeconds);
		return;
	}

	f32_t fEffectDurationSeconds = 1.f;

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (!Element.bVisible)
		{
			continue;
		}

		fEffectDurationSeconds = (std::max)(fEffectDurationSeconds, Element_PreviewEndSeconds(Element));
	}

	for (const EFFECT_MODEL_CUE_DESC& Cue : Document.ModelCues)
	{
		if (Cue.bVisible)
		{
			fEffectDurationSeconds = (std::max)(fEffectDurationSeconds, Effect_ModelCueEndSeconds(Cue));
		}
	}

	for (const auto& control : Document.OwnerControls)
	{
		// 판단 1. control.Keys에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!control.Keys.empty())
		{
			fEffectDurationSeconds =
				(std::max)(fEffectDurationSeconds, control.fStartSeconds + control.Keys.back().fSeconds);
		}
	}

	m_Preview.fDurationSeconds = fEffectDurationSeconds;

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
		ACTION_PRESENTATION_CUE_PREVIEW_SAMPLE Sample;

		if (CActionPresentationTimeline::Resolve_CuePreviewSample(Timing, 0.f, Sample))
		{
			m_Preview.fDurationSeconds =
				fOccurrenceOffsetSeconds + Sample.fCueWallStartSeconds + fEffectDurationSeconds / Timing.fPlayRate;

			if (Timing.bHasCueSourceEnd)
			{
				m_Preview.fDurationSeconds =
					(std::max)(m_Preview.fDurationSeconds, fOccurrenceOffsetSeconds + Sample.fCueWallEndSeconds);
			}
		}
		else if (bBufferedOccurrence)
		{
			m_Preview.fDurationSeconds =
				(std::max)(m_Preview.fDurationSeconds, fOccurrenceOffsetSeconds + fEffectDurationSeconds);
		}

		f32_t fClipWallDurationSeconds = 0.f;

		if (Try_ResolvePlayerProductClipWallDuration(fClipWallDurationSeconds))
		{
			m_Preview.fDurationSeconds = (std::max)(m_Preview.fDurationSeconds, fClipWallDurationSeconds);
		}

		if (bBufferedOccurrence)
		{
			m_Preview.fDurationSeconds = (std::max)(m_Preview.fDurationSeconds, m_fBufferedComboTestDurationSeconds);
		}
	}
	else if (m_ValtanProductPreview.has_value())
	{
		/* 발탄 Product Play는 선택한 패턴 분기 전체를 재생한다.
		   CUE_END는 원본 큐 구간까지만 보이고, NATURAL은
		   다음 단계에 걸쳐서도 이펙트 문서의 수명을 따른다. 서버가 정한
		   패턴을 화면에 표시할 때와 같은 종료 규칙이다. */
		const uint32_t iProductTimelineDurationMs = 0u != m_ValtanProductPreview->iTimelineDurationMs
														? m_ValtanProductPreview->iTimelineDurationMs
														: m_ValtanProductPreview->Cue.iStageDurationMs;

		m_Preview.fDurationSeconds = static_cast<f32_t>(iProductTimelineDurationMs) * 0.001f;
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
		Timing.fClipSourceStartSeconds = static_cast<f32_t>(m_ValtanProductPreview->Clip.iSourceStartMs) * 0.001f;
		Timing.fPlayRate = m_ValtanProductPreview->Clip.fPlayRate;
		Timing.fCueSourceStartSeconds = static_cast<f32_t>(m_ValtanProductPreview->Cue.iSourceStartMs) * 0.001f;
		Timing.fCueSourceEndSeconds = static_cast<f32_t>(m_ValtanProductPreview->Cue.iSourceEndMs) * 0.001f;
		Timing.bHasCueSourceEnd = m_ValtanProductPreview->Cue.bHasSourceEnd;
		f32_t fCuePreviewDuration = 0.f;

		if (CActionPresentationTimeline::Resolve_CuePreviewDuration(
				Timing,
				static_cast<f32_t>(m_ValtanProductPreview->iOwningClipTimelineOffsetMs) * 0.001f,
				m_Preview.fDurationSeconds,
				fEffectDurationSeconds,
				fCuePreviewDuration))
		{
			m_Preview.fDurationSeconds = fCuePreviewDuration;
		}
		else
		{
			m_Preview.strStatus =
				"Valtan Effect preview duration rejected invalid cue timing; the pattern duration was preserved.";
		}
	}
	else if (0u != m_iValtanWorldOwnerStageDurationMs)
	{
		/* 참조 연출은 서버 단계 한 개 또는 전체 패턴을 기준으로
		   배치할 수 있다. 이펙트 문서의 로컬 시각을 유지하고, 발화
		   오프셋과 소유 구간만 이 배치에서 편집한다. */
		m_Preview.fDurationSeconds =
			(std::max)(static_cast<f32_t>(m_iValtanReferenceEffectStartMs) * 0.001f + m_Preview.fDurationSeconds,
					   static_cast<f32_t>(m_iValtanWorldOwnerStageDurationMs) * 0.001f);
	}

	m_Preview.fTimeSeconds = std::clamp(m_Preview.fTimeSeconds, 0.f, m_Preview.fDurationSeconds);
}

bool_t CEffect_Tool::Try_ResolvePlayerProductClipWallDuration(f32_t& fOutWallDurationSeconds) const
{
	fOutWallDurationSeconds = 0.f;

	// 판단 1. m_ProductPreview의 멤버 ProductCue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ProductPreview.has_value() || 1u != m_SynchronizedAnimationClips.size() ||
		0u == m_iSynchronizedAnimationTargetGeneration ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		return false;
	}

	const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& ProductCue = m_ProductPreview->ProductCue;
	const ANIMATION_SKILL_CLIP& Clip = ProductCue.Clip;
	const SYNCHRONIZED_ANIMATION_CLIP& Synchronized = m_SynchronizedAnimationClips.front();

	if (Synchronized.strClipName != Clip.strClipName || Synchronized.iSourceStartMs != Clip.iSourceStartMs ||
		Synchronized.iPlayMs != Clip.iPlayMs || Synchronized.fPlayRate != Clip.fPlayRate)
	{
		return false;
	}

	const char_t* pExpectedAsset = Animation_AssetName(m_ProductPreview->eCharacterClass);
	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	if (nullptr == pExpectedAsset || nullptr == pModel ||
		CAnimationTargetService::Resolve_AssetName() != pExpectedAsset)
	{
		return false;
	}

	uint32_t iAnimation = UINT32_MAX;

	for (uint32_t iCandidate = 0u; iCandidate < pModel->Get_NumAnimations(); ++iCandidate)
	{
		const char_t* pName = pModel->Get_AnimationName(iCandidate);

		// 판단 2. 이번 순회가 찾는 이름은 pName다. Clip.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (nullptr == pName || Clip.strClipName != pName)
		{
			continue;
		}

		/* 같은 모델에 이름이 같은 클립이 여러 개면 어느 클립의 길이를 쓸지 결정할 수 없다. */
		if (UINT32_MAX != iAnimation)
		{
			return false;
		}

		iAnimation = iCandidate;
	}

	if (UINT32_MAX == iAnimation)
	{
		return false;
	}

	f32_t fPositionTicks = 0.f;
	f32_t fDurationTicks = 0.f;
	const f32_t fTicksPerSecond = pModel->Get_AnimationTickPerSecond(iAnimation);

	// 판단 3. fDurationTicks가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!pModel->Get_AnimationProgress(iAnimation, fPositionTicks, fDurationTicks) || !std::isfinite(fDurationTicks) ||
		fDurationTicks <= 0.f || !std::isfinite(fTicksPerSecond) || fTicksPerSecond <= 0.f)
	{
		return false;
	}

	ACTION_PRESENTATION_CLIP_TIMING Timing;
	Timing.fModelSourceDurationSeconds = fDurationTicks / fTicksPerSecond;
	Timing.iPlayMs = Clip.iPlayMs;
	Timing.fPlayRate = Clip.fPlayRate;
	Timing.fSourceStartSeconds = static_cast<f32_t>(Clip.iSourceStartMs) * 0.001f;
	f32_t fSourceDurationSeconds = 0.f;

	return CActionPresentationTimeline::Resolve_ClipDuration(Timing, fSourceDurationSeconds, fOutWallDurationSeconds);
}

// 문서·개별 발생 조정·발탄 맵 이펙트가 수정됐거나 상세 편집 초안을 아직 적용하지 않았으면 미저장 작업이 있다고 본다.
bool_t CEffect_Tool::Has_UnsavedWork() const
{
	return m_bDocumentDirty || m_bOccurrenceTuningDirty || m_bValtanAreaMapEffectDirty || Has_UnappliedDetailDraft();
}

// m_EffectDetail.bParticleSystemDraftDirty, m_EffectDetail.bDetailDraftDirty, m_EffectDetail.bModelCueDraftDirty, m_bOccurrenceTransformDraftDirty가 참인 조건이 하나라도 맞으면 true다.
bool_t CEffect_Tool::Has_UnappliedDetailDraft() const
{
	return m_EffectDetail.bParticleSystemDraftDirty || m_EffectDetail.bDetailDraftDirty ||
		   m_EffectDetail.bModelCueDraftDirty || m_bOccurrenceTransformDraftDirty;
}

// 직접 호출 · CEffect_Tool::Try_LoadDocumentPathStaged(Effect_Tool_DocumentIo.cpp)
// bDrawable 값을 m_bActiveDocumentDrawable에 기록한다.
void CEffect_Tool::Set_ActiveDocumentDrawableStatus(const bool_t bDrawable, string strError)
{
	m_bActiveDocumentDrawable = bDrawable;
	m_strActiveDocumentDrawableError = bDrawable ? string{} : std::move(strError);
}

// m_strActiveDocumentDrawableError를 비우고 m_bActiveDocumentDrawable 값을 false로 되돌린다.
void CEffect_Tool::Clear_ActiveDocumentDrawableStatus()
{
	m_bActiveDocumentDrawable = false;
	m_strActiveDocumentDrawableError.clear();
}

// m_ActiveDocument가 설정되지 않은 경우 또는 Has_UnsavedWork 검사를 통과한 경우 이 단계에서 반환한다. false 값을 m_bActiveDocumentMatchesRuntime에 기록한다.
void CEffect_Tool::Refresh_RuntimeEquivalence()
{
	m_bActiveDocumentMatchesRuntime = false;

	if (!m_ActiveDocument.has_value() || Has_UnsavedWork())
	{
		return;
	}

	const shared_ptr<const EFFECT_DOCUMENT_DESC> pRuntimeDocument =
		CEffectCatalog::Find(m_ActiveDocument->strEffectAssetId);

	if (nullptr == pRuntimeDocument)
	{
		return;
	}

	// 판단 1. 카탈로그가 다른 런타임 문서로 교체되면 정규 직렬화 캐시도 다시 만든다. 저장하지 않은 작업과 예전 문서 비교 결과가 같은 상태처럼 보이지 않게 한다.
	if (m_pRuntimeEquivalenceDocument != pRuntimeDocument)
	{
		m_pRuntimeEquivalenceDocument = pRuntimeDocument;
		m_strRuntimeEquivalenceCanonical = CEffectDocumentCodec::Serialize(*pRuntimeDocument);
	}

	string ActiveCanonicalStorage;
	string_view ActiveCanonical = m_strActiveDocumentBaselineCanonical;

	if (ActiveCanonical.empty())
	{
		ActiveCanonicalStorage = CEffectDocumentCodec::Serialize(*m_ActiveDocument);
		ActiveCanonical = ActiveCanonicalStorage;
	}

	m_bActiveDocumentMatchesRuntime = m_strRuntimeEquivalenceCanonical == ActiveCanonical;
}

// 연결된 원본을 직접 저장할 때는 선택한 준비 대상만
// 교체한다. 이미 재생 중인 배치는 기존 리소스를 끝까지
// 사용하고 이후 생성분이 교체본을 쓴다. 이 값이 다르면
// 저장 경로 밖의 원본 변경이나 교체 실패를 확인한다.
string CEffect_Tool::Describe_ProductPlaybackAuthoredDivergence(const string& strProductEffectAssetId)
{
	if (!m_ActiveDocument.has_value() || EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource ||
		m_ActiveDocument->strEffectAssetId != strProductEffectAssetId)
	{
		return {};
	}

	if (Has_UnsavedWork())
	{
		return " | UNSAVED SOURCE: Product keeps the last committed Authored "
			   "file while this document has unsaved edits.";
	}

	Refresh_RuntimeEquivalence();

	if (m_bActiveDocumentMatchesRuntime)
	{
		return {};
	}

	return " | SAVED SOURCE NOT ACTIVE: the prepared Product target still "
		   "uses an earlier document. Save this Effect to retry atomic activation "
		   "for subsequent spawns.";
}

// 활성 문서에서 선택 ID에 해당하는 요소를 찾는다. 문서나 해당 요소가 없으면 nullptr다.
Client::EFFECT_ELEMENT_DESC* CEffect_Tool::Find_SelectedElement()
{
	// 판단 1. m_ActiveDocument의 멤버 Elements에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value())
	{
		return nullptr;
	}

	const auto Iterator = ranges::find(
		m_ActiveDocument->Elements,
		m_EffectDetail.strSelectedElementId,
		&EFFECT_ELEMENT_DESC::strElementId);

	return Iterator == m_ActiveDocument->Elements.end() ? nullptr : &*Iterator;
}

// 현재 선택 ID로 활성 이펙트 문서의 요소를 조회한다. 유효한 선택이 없으면 nullptr다.
const Client::EFFECT_ELEMENT_DESC* CEffect_Tool::Find_SelectedElement() const
{
	// 판단 1. m_ActiveDocument의 멤버 Elements에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value())
	{
		return nullptr;
	}

	const auto Iterator = ranges::find(
		m_ActiveDocument->Elements,
		m_EffectDetail.strSelectedElementId,
		&EFFECT_ELEMENT_DESC::strElementId);

	return Iterator == m_ActiveDocument->Elements.end() ? nullptr : &*Iterator;
}

// 활성 문서에서 선택된 모델 큐를 찾는다. 선택 ID가 사라진 경우에는 nullptr를 반환한다.
Client::EFFECT_MODEL_CUE_DESC* CEffect_Tool::Find_SelectedModelCue()
{
	// 판단 1. m_ActiveDocument의 멤버 ModelCues에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value())
	{
		return nullptr;
	}

	const auto Iterator = ranges::find(
		m_ActiveDocument->ModelCues,
		m_EffectDetail.strSelectedModelCueId,
		&EFFECT_MODEL_CUE_DESC::strCueId);

	return Iterator == m_ActiveDocument->ModelCues.end() ? nullptr : &*Iterator;
}

// 현재 선택한 모델 큐 ID로 활성 문서의 큐를 조회한다. 찾지 못하면 nullptr다.
const Client::EFFECT_MODEL_CUE_DESC* CEffect_Tool::Find_SelectedModelCue() const
{
	// 판단 1. m_ActiveDocument의 멤버 ModelCues에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument.has_value())
	{
		return nullptr;
	}

	const auto Iterator = ranges::find(
		m_ActiveDocument->ModelCues,
		m_EffectDetail.strSelectedModelCueId,
		&EFFECT_MODEL_CUE_DESC::strCueId);

	return Iterator == m_ActiveDocument->ModelCues.end() ? nullptr : &*Iterator;
}

static bool Requires_AnchorPose(const TOOL_SOURCE_ANCHOR_REQUEST& request)
{
	return request.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW;
}

// 직접 호출 위치 · CEffect_Tool::Create_CompositionSequencer(Effect_Tool_Workspace.cpp).
bool CEffect_Tool::Resolve_AuthoringSourceAnchors(
	const shared_ptr<CEffectObject>& object,
	const float4x4_t& root,
	const bool useKouku,
	const float seconds,
	unordered_map<string, float4x4_t>& anchors,
	string& error)
{
	anchors.clear();

	const auto found = m_Sequencer.AuthoringOccurrenceDocuments.find(object.get());

	// 판단 1. m_Sequencer.AuthoringOccurrenceDocuments의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_Sequencer.AuthoringOccurrenceDocuments.end())
	{
		error = "Effect occurrence has no immutable source document.";
		return false;
	}

	const auto requests = Collect_ToolSourceAnchorRequests(*found->second);

	if (requests.empty())
	{
		error.clear();
		return true;
	}

	const bool needsBones = std::any_of(requests.begin(), requests.end(), Requires_AnchorPose);

	if (useKouku)
	{
		// 판단 2. m_Sequencer.pSequencer의 멤버 Resolve_KoukuSourceAnchors에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!m_Sequencer.pSequencer)
		{
			error = "The Kouku model-reference owner is unavailable.";
			return false;
		}

		return m_Sequencer.pSequencer->Resolve_KoukuSourceAnchors(*found->second, root, seconds, anchors, error);
	}

	if (!Resolve_ToolSourceAnchorWorlds(*found->second, nullptr, anchors, error))
	{
		return false;
	}

	if (!needsBones)
	{
		return true;
	}

	float4x4_t modelRoot;

	if (!CAnimationTargetService::Resolve_RootTransform(&modelRoot))
	{
		error = "The selected model root is unavailable for source attachments.";
		return false;
	}

	if (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_ValtanSourcePreview(found->second->strEffectAssetId))
	{
		// 본에 붙일 때는 실제 소유자의 스케일을 유지한다. 월드·스냅샷 이펙트의
		// 루트에만 기존 ARENA_ABSOLUTE 단위 기준을 적용한다.
		float4x4_t arenaRoot;

		// 판단 3. XMLoadFloat4x4도 modelRoot를 사용하므로 먼저 Build_CueScalePolicyAnchor의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!CEffectPresentationService::Build_CueScalePolicyAnchor(
				VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE,
				{1.f, 1.f, 1.f},
				modelRoot,
				arenaRoot))
		{
			error = "Valtan source preview root is singular.";
			return false;
		}

		modelRoot = arenaRoot;
	}

	vector_t determinant;
	const matrix_t inverse = XMMatrixInverse(&determinant, XMLoadFloat4x4(&modelRoot));

	// 판단 4. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
	if (!std::isfinite(XMVectorGetX(determinant)) || std::fabs(XMVectorGetX(determinant)) < 1e-12f)
	{
		error = "The selected model root is singular.";
		return false;
	}

	const matrix_t delta = inverse * XMLoadFloat4x4(&root);

	for (auto& [slot, world] : anchors)
	{
		const auto request = ranges::find(requests, slot, &TOOL_SOURCE_ANCHOR_REQUEST::strRuntimeAnchorSlotId);

		if (request != requests.end() && request->eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
		{
			continue;
		}

		XMStoreFloat4x4(&world, XMLoadFloat4x4(&world) * delta);
	}

	return true;
}

NS_END
