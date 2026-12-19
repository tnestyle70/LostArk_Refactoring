// 발탄 통합 Workbench의 패턴·원본 sequence 미리보기를 준비하고 재생·seek·생성 및 실행 소유권 전환을 처리한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "Animation_Tool_Internal.h"
#include "CharacterPreviewPanel.h"
#include "ActionPresentationTimeline.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "Model.h"
#include "SoundCueCatalog.h"
#include "Valtan.h"
#include <charconv>
#include <cerrno>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <io.h>

NS_BEGIN(Client)

// false 값을 m_bValtanAutoPreviewSuppressedForServerPlayback에 기록한다. m_pPreviewPanel->Set_SessionLock에 CHARACTER_PREVIEW_LOCK_OWNER::ANIMATION_TOOL를 인자로 전달한다.
bool_t CAnimation_Tool::Stage_ValtanCompositionPreview(string& strOutStatus)
{
	if (!Open_ValtanWorkspace())
	{
		strOutStatus = m_Status;
		m_strValtanPatternPreviewStatus = strOutStatus;
		return false;
	}

	// 판단 1. m_pPreviewPanel의 멤버 Set_SessionLock에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pPreviewPanel)
	{
		strOutStatus = "Valtan preview panel is unavailable; canonical data-only authoring remains available.";
		m_strValtanPatternPreviewStatus = strOutStatus;
		return false;
	}

	// Composition may run while Animation Tool is closed; refresh a saved owner
	// lock here instead of waiting for its Render() to observe the clean state.
	m_pPreviewPanel->Set_SessionLock(
		CHARACTER_PREVIEW_LOCK_OWNER::ANIMATION_TOOL,
		Is_AnyDocumentDirty(),
		"Save or discard Animation Events, Skill Bindings, Valtan Pattern Animation Bindings, Valtan Pattern Sound, KoukuSaydon Action Bindings/Patterns, and Workbench Sound bindings before changing target.");

	/* Workbench transport is a programmatic request for the same typed Valtan
	   target, not a user-driven target change.  Animation Tool already applies
	   this same-owner exception during arena auto-stage; apply it here as well
	   so an unsaved Valtan Sound/Binding draft cannot deadlock its own preview.
	   Locks owned by Effect/Equipment or another tool remain set and continue
	   to reject the selection transaction. */
	const bool_t bTemporarilyReleaseOwnLock = Is_AnyDocumentDirty() && Is_ValtanDocumentDirty();

	if (bTemporarilyReleaseOwnLock)
	{
		m_pPreviewPanel->Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER::ANIMATION_TOOL, false, {});
	}

	const bool_t bSelected = m_pPreviewPanel->Select_TargetAsset("Valtan");

	if (bTemporarilyReleaseOwnLock)
	{
		m_pPreviewPanel->Set_SessionLock(
			CHARACTER_PREVIEW_LOCK_OWNER::ANIMATION_TOOL,
			true,
			"Save or discard Animation Events, Skill Bindings, Valtan Pattern Animation Bindings, Valtan Pattern Sound, KoukuSaydon Action Bindings/Patterns, and Workbench Sound bindings before changing target.");
	}

	if (!bSelected)
	{
		strOutStatus = "Valtan Model View could not be staged; canonical data-only authoring remains available: " +
					   m_pPreviewPanel->Get_Status();
		m_strValtanPatternPreviewStatus = strOutStatus;
		return false;
	}

	const string strAssetName = CAnimationTargetService::Resolve_AssetName();
	const shared_ptr<CValtan> pBoss = CAnimationTargetService::Resolve_Boss();
	const shared_ptr<Engine::CModel> pModel = Resolve_Model();

	if ("Valtan" != strAssetName || nullptr == pBoss || nullptr == pModel || pBoss->Get_BodyModel() != pModel)
	{
		strOutStatus =
			"The selected target is not the dedicated Valtan Model View; no unrelated scene model was substituted.";
		m_strValtanPatternPreviewStatus = strOutStatus;
		return false;
	}

	if (!Sync_AssetName())
	{
		strOutStatus = m_Status;
		m_strValtanPatternPreviewStatus = strOutStatus;
		return false;
	}

	m_iValtanAutoPreviewAttemptGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	m_iValtanAutoPreviewSuccessGeneration = m_iValtanAutoPreviewAttemptGeneration;
	m_bValtanAutoPreviewSuppressedForServerPlayback = false;
	strOutStatus = "Dedicated Valtan Model View is ready for Action Composition preview.";
	m_strValtanPatternPreviewStatus = strOutStatus;

	return true;
}

// 호출 위치 · CAnimation_Tool::Seek_ValtanCompositionPattern
// strPatternId가 비어 있는 경우 false를 반환한다. ePath 값을 m_eValtanPatternMasterPath에 기록한다. 입력 strOutStatus를 Stage_ValtanCompositionPreview에 전달한다.
bool_t CAnimation_Tool::Play_ValtanCompositionPattern(
	const string& strPatternId, const VALTAN_PATTERN_PREVIEW_PATH ePath, string& strOutStatus)
{
	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strPatternId.empty())
	{
		strOutStatus = "Select one stable Valtan Pattern before preview.";
		return false;
	}

	if (!Stage_ValtanCompositionPreview(strOutStatus))
	{
		return false;
	}

	if (!Can_MutateValtanView(m_eValtanPatternMasterAdmission) && !Reload_ValtanPatternMaster())
	{
		strOutStatus = m_strValtanPatternMasterStatus;
		return false;
	}

	const VALTAN_PATTERN_VIEW* const pPattern = Find_ValtanPatternMaster(m_ValtanPatternMasterView, strPatternId);
	const shared_ptr<Engine::CModel> pModel = Resolve_Model();

	if (nullptr == pPattern || nullptr == pModel)
	{
		strOutStatus = nullptr == pPattern ? "The selected Pattern is absent from the admitted animation preview graph."
										   : "The dedicated Valtan preview model disappeared before playback.";
		return false;
	}

	m_bValtanCompositionDraftPreviewReady = false;
	m_ValtanCompositionObjectSoundPreview.reset();
	m_ValtanCompositionDraftPreview = {};
	m_eValtanPatternMasterPath = ePath;

	const bool_t bStarted = Start_ValtanPatternMasterPreview(pModel, *pPattern, ePath);
	strOutStatus = m_strValtanPatternMasterStatus;

	return bStarted;
}

// 호출 위치 · CAnimation_Tool::Seek_ValtanCompositionPattern
// Pattern.strPatternId가 비어 있는 경우 또는 Pattern.Stages가 비어 있는 경우 false를 반환한다. Pattern 값을 m_ValtanCompositionDraftPreview에 기록한다. 입력 strOutStatus를 Stage_ValtanCompositionPreview에 전달한다.
bool_t CAnimation_Tool::Play_ValtanCompositionDraftPattern(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_PATTERN_PREVIEW_PATH ePath,
	string& strOutStatus,
	const uint32_t iPresentationDurationMs,
	const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT* const objectSounds)
{
	if (Pattern.strPatternId.empty() || Pattern.Stages.empty())
	{
		strOutStatus = "The effective authoring draft has no stable Pattern/stage timeline.";
		return false;
	}

	if (!Stage_ValtanCompositionPreview(strOutStatus))
	{
		return false;
	}

	// The selected authoring draft is validated against the actual model below;
	// stale generated Product data must not reject this local editor preview.
	const shared_ptr<Engine::CModel> pModel = Resolve_Model();

	if (nullptr == pModel)
	{
		strOutStatus = "The dedicated Valtan preview model disappeared before draft playback.";
		return false;
	}

	const auto previousObjectSounds = m_ValtanCompositionObjectSoundPreview;

	m_ValtanCompositionObjectSoundPreview =
		objectSounds ? optional<VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT>(*objectSounds) : nullopt;
	m_ValtanCompositionDraftPreview = Pattern;
	m_bValtanCompositionDraftPreviewReady = true;
	m_eValtanPatternMasterPath = ePath;

	const bool_t bStarted = Start_ValtanPatternMasterPreview(pModel, m_ValtanCompositionDraftPreview, ePath);

	// Preview alone holds the final pose while NATURAL Effect tails finish.
	// Reuse the existing owner-hit tail clock; no Server Stage is extended.
	// 판단 1. 연출이 단계보다 길면 재생에 성공한 목록의 끝을 연출 길이까지 늘린다. 편집 상한인 600000 ms를 넘는
	// 길이로 시계를 확장하지 않는다.
	if (bStarted && !m_ValtanPatternMasterPlaylist.empty() &&
		iPresentationDurationMs > m_iValtanPatternMasterDurationMs && iPresentationDurationMs <= 600000u)
	{
		m_ValtanPatternMasterPlaylist.back().iAuthoringWallMs +=
			iPresentationDurationMs - m_iValtanPatternMasterDurationMs;
		m_iValtanPatternMasterDurationMs = iPresentationDurationMs;
	}

	if (!bStarted)
	{
		m_ValtanCompositionObjectSoundPreview = previousObjectSounds;
		m_bValtanCompositionDraftPreviewReady = false;
		m_ValtanCompositionDraftPreview = {};
	}

	strOutStatus = m_strValtanPatternMasterStatus;

	return bStarted;
}

// 직접 호출 · CDevTool_Manager::Update_SequencerTransport(SequencerPreviewRequests.cpp)
// 입력 bPause와 pModel, true를 Seek_ValtanPatternMasterPreview에 전달한다.
bool_t CAnimation_Tool::Seek_ValtanCompositionPattern(
	const string& strPatternId, const uint32_t iPositionMs, const bool_t bPause, string& strOutStatus)
{
	const bool_t bSamePattern = m_bValtanPatternMasterPlaying && !m_ValtanPatternMasterPlaylist.empty() &&
								m_ValtanPatternMasterPlaylist.front().strPatternId == strPatternId;

	// 판단 1. 다른 패턴으로 이동할 때는 같은 ID의 편집 초안이 있으면 그 사본으로 다시 시작한다. 같은 패턴을 탐색할
	// 때는 현재 모델과 재생 세대를 확인해 기존 시계를 재사용한다.
	if (!bSamePattern)
	{
		const bool_t bDraftMatches =
			m_bValtanCompositionDraftPreviewReady && m_ValtanCompositionDraftPreview.strPatternId == strPatternId;
		const VALTAN_PATTERN_VIEW DraftCopy = bDraftMatches ? m_ValtanCompositionDraftPreview : VALTAN_PATTERN_VIEW{};
		const auto ObjectSoundsCopy = m_ValtanCompositionObjectSoundPreview;
		const bool_t bStarted =
			bDraftMatches
				? Play_ValtanCompositionDraftPattern(
					  DraftCopy,
					  VALTAN_PATTERN_PREVIEW_PATH::NORMAL,
					  strOutStatus,
					  0u,
					  ObjectSoundsCopy ? &*ObjectSoundsCopy : nullptr)
				: Play_ValtanCompositionPattern(strPatternId, VALTAN_PATTERN_PREVIEW_PATH::NORMAL, strOutStatus);

		if (!bStarted)
		{
			return false;
		}
	}

	const shared_ptr<Engine::CModel> pModel = Resolve_Model();

	/* Pause/Resume uses the displayed rounded cursor. Preserve the exact clock
	   and existing NATURAL tails instead of treating that transport toggle as
	   a destructive seek into only the current stage. */
	if (bSamePattern && pModel && m_ValtanPatternMasterModel.lock() == pModel &&
		m_iValtanPatternMasterTargetGeneration == CAnimationTargetService::Resolve_TargetGeneration() &&
		m_ValtanPatternMasterBoss.lock() == CAnimationTargetService::Resolve_Boss() &&
		iPositionMs == Get_ValtanCompositionPreviewState().iPositionMs)
	{
		m_bValtanPatternMasterPaused = bPause;
		Sample_ValtanPatternPreviewSounds();
		strOutStatus = m_strValtanPatternMasterStatus;
		return true;
	}

	if (nullptr == pModel ||
		!Seek_ValtanPatternMasterPreview(pModel, static_cast<f32_t>(iPositionMs) * 0.001f, bPause, true))
	{
		strOutStatus = m_strValtanPatternMasterStatus.empty() ? "Valtan composition preview seek was rejected."
															  : m_strValtanPatternMasterStatus;
		return false;
	}

	strOutStatus = m_strValtanPatternMasterStatus;

	return true;
}

// 직접 호출 · CDevTool_Manager::Update_SequencerTransport(SequencerPreviewRequests.cpp)
// 입력 bPause와 m_ValtanPatternPreviewModel.lock()를 Seek_ValtanPatternPreview에 전달한다.
bool_t CAnimation_Tool::Seek_ValtanCompositionSourceSequence(
	const uint32_t iPositionMs, const bool_t bPause, string& strOutStatus)
{
	if (!Seek_ValtanPatternPreview(m_ValtanPatternPreviewModel.lock(), iPositionMs * .001f, bPause))
	{
		strOutStatus = "The Valtan source sequence is no longer active; select a source sequence first.";
		return false;
	}

	strOutStatus = m_strValtanPatternPreviewStatus = m_bValtanPatternPreviewPaused
														 ? "Valtan source sequence paused at the cursor."
														 : "Valtan source sequence playing from the cursor.";

	return true;
}

// Stop_ValtanPatternPreview에 m_ValtanPatternPreviewModel.lock()를 인자로 전달한다.
void CAnimation_Tool::Stop_ValtanCompositionPattern(string& strOutStatus)
{
	// Stop the original preview models, even if selection has already moved.
	// Source Sequence preview owns a separate playlist from Pattern Master.
	if (m_bValtanPatternPreviewPlaying)
	{
		Stop_ValtanPatternPreview(
			m_ValtanPatternPreviewModel.lock(),
			"Action Composition source sequence preview stopped.");
	}

	// 판단 1. 전용 모델이 살아 있으면 그 모델의 패턴 미리보기를 멈춘다. 소유 모델이 이미 없어졌으면 남은 재생 상태만
	// 비워 이후 요청이 이전 재생을 이어받지 않게 한다.
	if (const shared_ptr<Engine::CModel> pModel = m_ValtanPatternMasterModel.lock())
	{
		Stop_ValtanPatternMasterPreview(pModel, "Action Composition preview stopped.");
	}
	else
	{
		Reset_ValtanPatternMasterPreviewState("Action Composition preview stopped after its Model View disappeared.");
	}

	strOutStatus = m_strValtanPatternMasterStatus;
}

// m_bValtanAutoPreviewSuppressedForServerPlayback를 true로 되돌린다.
void CAnimation_Tool::Release_ValtanCompositionPreviewForServerPlayback()
{
	m_bValtanAutoPreviewSuppressedForServerPlayback = true;

	// 판단 1. 서버 재생이 로컬 미리보기와 같은 발탄을 동시에 구동하지 않도록 자동 미리보기를 억제한다. 패널이 실제
	// 발탄을 재생 중일 때만 그 모델의 로컬 제어를 내려놓는다.
	if (nullptr == m_pPreviewPanel || !m_pPreviewPanel->Is_PreviewActive() ||
		"Valtan" != CAnimationTargetService::Resolve_AssetName() || nullptr == CAnimationTargetService::Resolve_Boss())
	{
		return;
	}

	string Status;

	Stop_ValtanCompositionPattern(Status);

	if (m_bValtanPatternPreviewPlaying)
	{
		Stop_ValtanPatternPreview(Resolve_Model(), "Local Valtan clip preview released for Server playback.");
	}

	m_pPreviewPanel->Release(true);
	m_strValtanPatternMasterStatus = "Local Valtan preview released for Server playback. Local Play opens it again.";
}

// 발탄 몸체 모델이 현재 대상인지 확인하고 마스터·원본 시퀀스의 재생/일시정지, 시간 위치 등을 합성 편집기가 읽을 상태로 묶는다.
CAnimation_Tool::COMPOSITION_PREVIEW_STATE CAnimation_Tool::Get_ValtanCompositionPreviewState() const
{
	COMPOSITION_PREVIEW_STATE State;
	const shared_ptr<Engine::CModel> pModel = Resolve_Model();
	const shared_ptr<CValtan> pBoss = CAnimationTargetService::Resolve_Boss();
	State.bModelReady = nullptr != pModel && nullptr != pBoss && pBoss->Get_BodyModel() == pModel &&
						"Valtan" == CAnimationTargetService::Resolve_AssetName();
	State.bPlaying = m_bValtanPatternMasterPlaying;
	State.bPaused = m_bValtanPatternMasterPaused;
	State.bSourceSequencePlaying = m_bValtanPatternPreviewPlaying;
	State.bSourceSequencePaused = m_bValtanPatternPreviewPaused;
	State.iSourceSequencePositionMs =
		static_cast<uint32_t>(std::llround(m_fValtanPatternPreviewTimelineSeconds * 1000.0));
	State.iSourceSequenceDurationMs = static_cast<uint32_t>(std::ceil(m_fValtanPatternPreviewDurationSeconds * 1000.0));
	State.iDurationMs = m_iValtanPatternMasterDurationMs;

	// 판단 1. m_ValtanPatternMasterPlaylist에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!m_ValtanPatternMasterPlaylist.empty())
	{
		State.strPatternId = m_ValtanPatternMasterPlaylist.front().strPatternId;
	}

	// 판단 2. m_iValtanPatternMasterItem를 m_ValtanPatternMasterPlaylist의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는
	// 마지막 원소 다음 위치다.
	if (m_bValtanPatternMasterPlaying && m_iValtanPatternMasterItem < m_ValtanPatternMasterPlaylist.size())
	{
		const VALTAN_PATTERN_MASTER_PLAY_ITEM& Item = m_ValtanPatternMasterPlaylist[m_iValtanPatternMasterItem];
		const uint64_t iPositionMs =
			static_cast<uint64_t>(Item.iTimelineStartMs) +
			static_cast<uint64_t>(std::llround(static_cast<double>(m_fValtanPatternMasterItemElapsedSeconds) * 1000.0));

		State.iPositionMs = static_cast<uint32_t>((std::min)(iPositionMs, static_cast<uint64_t>(State.iDurationMs)));
	}

	State.strStatus = m_strValtanPatternMasterStatus;

	if (State.bPlaying && !m_strValtanPreviewSoundStatus.empty())
	{
		State.strStatus += " | " + m_strValtanPreviewSoundStatus;
	}

	State.strSourceSequenceStatus = m_strValtanPatternPreviewStatus;

	if (m_bValtanPatternPreviewPlaying && m_iValtanPatternPreviewItem < m_ValtanPatternPreviewPlaylist.size())
	{
		const VALTAN_PATTERN_PREVIEW_PLAY_ITEM& Item = m_ValtanPatternPreviewPlaylist[m_iValtanPatternPreviewItem];
		const char_t* const pCurrentClip =
			nullptr == pModel ? nullptr : pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex());

		State.strSourceSequenceStatus =
			"Target=ARENA CLONE | Action=" + std::to_string(Item.iSourceActionId) +
			" | Sequence=" + std::to_string(Item.iSequenceIndex) +
			" | Clip=" + (nullptr == pCurrentClip ? Item.strClipName : string{pCurrentClip}) +
			" | Step=" + std::to_string(Item.iStepNumber) + "/" + std::to_string(Item.iStepCount) +
			" | Server Valtan=UNCHANGED.";
	}

	if (State.bSourceSequencePlaying && !State.bPlaying)
	{
		State.bPlaying = true;
		State.bPaused = State.bSourceSequencePaused;
		State.iPositionMs = State.iSourceSequencePositionMs;
		State.iDurationMs = State.iSourceSequenceDurationMs;
		State.strPatternId.clear();
		State.strStatus = State.strSourceSequenceStatus;
	}

	return State;
}

// OutSequences, strOutStatus를 Load_ValtanCompositionSequenceLibrary에 넘긴다.
bool_t CAnimation_Tool::Get_ValtanCompositionSequences(
	vector<COMPOSITION_SEQUENCE_VIEW>& OutSequences, string& strOutStatus)
{
	OutSequences.clear();
	return Load_ValtanCompositionSequenceLibrary(OutSequences, strOutStatus);
}

// strClipName를 키로 Inventory에서 대응 항목을 찾는다.
bool_t CAnimation_Tool::Resolve_ValtanCompositionNativeClipDurationMs(
	const string& strClipName,
	uint32_t& iOutRoundedDurationMs,
	string& strOutStatus,
	f32_t* pOutNativeDurationSeconds) const
{
	iOutRoundedDurationMs = 0u;

	if (pOutNativeDurationSeconds)
	{
		*pOutNativeDurationSeconds = 0.f;
	}

	if (!Ensure_ValtanCompositionNativeResources(strOutStatus))
	{
		return false;
	}

	VALTAN_NATIVE_CLIP_INVENTORY Inventory;

	if (!BuildStrictValtanNativeClipInventory(m_CompositionAnimationResources, Inventory, strOutStatus))
	{
		return false;
	}

	const auto Found = Inventory.find(strClipName);

	// 판단 1. Inventory의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Found == Inventory.end())
	{
		strOutStatus =
			"The selected Sequence clip is absent from the physical Valtan Animation catalog: " + strClipName + ".";
		return false;
	}

	if (!CActionPresentationTimeline::Validate_AuthoredSourceWindow(
			Found->second.fDurationTicks,
			Found->second.fTicksPerSecond,
			0u,
			0u,
			1.f,
			iOutRoundedDurationMs) ||
		0u == iOutRoundedDurationMs)
	{
		strOutStatus = "The selected Sequence clip has no usable native duration: " + strClipName + ".";
		iOutRoundedDurationMs = 0u;
		return false;
	}

	if (pOutNativeDurationSeconds)
	{
		*pOutNativeDurationSeconds = Found->second.fDurationTicks / Found->second.fTicksPerSecond;
	}

	strOutStatus = "Resolved native Valtan clip duration.";

	return true;
}

// m_CompositionAnimationResources의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
bool_t CAnimation_Tool::Ensure_ValtanCompositionNativeResources(string& strOutStatus) const
{
	if (!m_bCompositionResourcesReadAttempted)
	{
		vector<COMPOSITION_ANIMATION_RESOURCE> resources;
		(void)Read_CompositionAnimationResources(resources, strOutStatus);
	}

	// 판단 1. 자원 목록 읽기를 이미 시도했어도 발탄 모델에 해당하는 물리 애니메이션 행이 있어야 조합에 쓸 수 있다.
	// 해당 행이 없으면 이번 목록의 진단을 반환한다.
	if (std::ranges::find(
			m_CompositionAnimationResources,
			"Valtan",
			&COMPOSITION_ANIMATION_RESOURCE::strTargetAssetName) == m_CompositionAnimationResources.end())
	{
		strOutStatus = "Valtan physical Animation metadata is unavailable. " + m_strCompositionAnimationResourceStatus;
		return false;
	}

	return true;
}

// ValidateValtanStageNativeAnimationWindows( CandidateStage, Inventory, strOutStatus) 검사를 통과하지 못한 경우 false를 반환한다. 입력 strOutStatus와 m_CompositionAnimationResources, Inventory를 BuildStrictValtanNativeClipInventory에 전달한다.
bool_t CAnimation_Tool::Validate_ValtanCompositionAnimationStageMutation(
	const VALTAN_STAGE_VIEW& BaselineStage, const VALTAN_STAGE_VIEW& CandidateStage, string& strOutStatus) const
{
	if (SameValtanAnimationAuthoringSignature(BaselineStage, CandidateStage))
	{
		strOutStatus = "Native Animation source windows are unchanged.";
		return true;
	}

	VALTAN_NATIVE_CLIP_INVENTORY Inventory;

	if (!CandidateStage.bSuppressAnimation && "WAIT" != CandidateStage.strSequenceRole)
	{
		// 판단 1. ValidateValtanStageNativeAnimationWindows도 Inventory를 사용하므로 먼저
		// BuildStrictValtanNativeClipInventory의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Ensure_ValtanCompositionNativeResources(strOutStatus) ||
			!BuildStrictValtanNativeClipInventory(m_CompositionAnimationResources, Inventory, strOutStatus))
		{
			return false;
		}
	}

	if (!ValidateValtanStageNativeAnimationWindows(CandidateStage, Inventory, strOutStatus))
	{
		return false;
	}

	strOutStatus = "Native Animation Stage mutation admitted.";

	return true;
}

// 변경된 발탄 단계의 네이티브 애니메이션 소스 구간을 클립 인벤토리와 대조해 허용 여부를 판정한다.
bool_t CAnimation_Tool::Validate_ValtanCompositionAnimationGraphMutations(
	const vector<VALTAN_PATTERN_VIEW>& BaselinePatterns,
	const vector<VALTAN_PATTERN_VIEW>& CandidatePatterns,
	string& strOutStatus) const
{
	VALTAN_NATIVE_CLIP_INVENTORY Inventory;
	bool_t bInventoryReady = false;

	for (const VALTAN_PATTERN_VIEW& CandidatePattern : CandidatePatterns)
	{
		const auto BaselinePattern =
			std::ranges::find(BaselinePatterns, CandidatePattern.strPatternId, &VALTAN_PATTERN_VIEW::strPatternId);

		for (const VALTAN_STAGE_VIEW& CandidateStage : CandidatePattern.Stages)
		{
			const VALTAN_STAGE_VIEW* pBaselineStage = nullptr;

			// 판단 1. BaselinePattern가 BaselinePatterns의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (BaselinePattern != BaselinePatterns.end())
			{
				const auto FoundStage = std::ranges::find(
					BaselinePattern->Stages,
					CandidateStage.strStageId,
					&VALTAN_STAGE_VIEW::strStageId);

				if (FoundStage != BaselinePattern->Stages.end())
				{
					pBaselineStage = &*FoundStage;
				}
			}

			if (nullptr != pBaselineStage && SameValtanAnimationAuthoringSignature(*pBaselineStage, CandidateStage))
			{
				continue;
			}

			if (!CandidateStage.bSuppressAnimation && "WAIT" != CandidateStage.strSequenceRole && !bInventoryReady)
			{
				// 판단 2. ValidateValtanStageNativeAnimationWindows도 Inventory를 사용하므로 먼저
				// BuildStrictValtanNativeClipInventory의 결과를 확인한다. 이 경우에는 false를 반환한다.
				if (!Ensure_ValtanCompositionNativeResources(strOutStatus) ||
					!BuildStrictValtanNativeClipInventory(m_CompositionAnimationResources, Inventory, strOutStatus))
				{
					return false;
				}

				bInventoryReady = true;
			}

			if (!ValidateValtanStageNativeAnimationWindows(CandidateStage, Inventory, strOutStatus))
			{
				strOutStatus = CandidatePattern.strPatternId + "/" + CandidateStage.strStageId + ": " + strOutStatus;
				return false;
			}
		}
	}

	strOutStatus = "All changed native Animation source windows are admitted.";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Render_SequenceBrowser(ValtanActionWorkbench_Animation.cpp)
// Found 값이 m_ClipSeqs.end()와 같은 경우 false를 반환한다. 입력 strOutStatus를 Stage_ValtanCompositionPreview에 전달한다.
bool_t CAnimation_Tool::Preview_ValtanCompositionSequence(
	const int32_t iSkillId, const int32_t iSequenceIndex, string& strOutStatus)
{
	if (!Stage_ValtanCompositionPreview(strOutStatus))
	{
		return false;
	}

	if (!m_bClipSeqLoadAttempted)
	{
		m_bClipSeqLoadAttempted = true;
		(void)Load_ClipSeq();
	}

	auto Found = m_ClipSeqs.begin();

	for (; Found != m_ClipSeqs.end(); ++Found)
	{
		const auto& Sequence = *Found;

		if (Sequence.iSkillId == iSkillId && Sequence.iSeqIndex == iSequenceIndex)
		{
			break;
		}
	}

	// 판단 1. m_ClipSeqs의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Found == m_ClipSeqs.end())
	{
		strOutStatus = "The selected extracted Animation Sequence no longer exists.";
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = Resolve_Model();

	// 판단 2. pModel의 멤버 Get_AnimationName에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pModel || !Start_ValtanSequencePreview(pModel, static_cast<size_t>(Found - m_ClipSeqs.begin())))
	{
		strOutStatus = "Could not preview the selected extracted Animation Sequence.";
		return false;
	}

	const char_t* const pCurrentClip = pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex());
	strOutStatus = "Target=ARENA CLONE | Action=" + std::to_string(iSkillId) +
				   " | Sequence=" + std::to_string(iSequenceIndex) +
				   " | Clip=" + (nullptr == pCurrentClip ? string{"UNKNOWN"} : string{pCurrentClip}) +
				   " | Server Valtan=UNCHANGED.";
	m_strValtanPatternPreviewStatus = strOutStatus;

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Render_SequenceBrowser(ValtanActionWorkbench_Animation.cpp)
// Found 값이 Sequences.end()와 같은 경우 또는 Found->Clips가 비어 있는 경우 false를 반환한다. iSkillId 값을 m_iValtanPatternCreateSourceActionId에 기록한다. Step 항목을 m_CustomChainSteps 끝에 추가해 수집한 순서를 보존한다.
bool_t CAnimation_Tool::Stage_ValtanCompositionIntakeSequence(
	const int32_t iSkillId,
	const int32_t iSequenceIndex,
	const string& strTargetPatternId,
	const string& strTargetStageId,
	string& strOutStatus)
{
	vector<COMPOSITION_SEQUENCE_VIEW> Sequences;

	if (!Get_ValtanCompositionSequences(Sequences, strOutStatus))
	{
		return false;
	}

	auto Found = Sequences.begin();

	for (; Found != Sequences.end(); ++Found)
	{
		const auto& Sequence = *Found;

		if (Sequence.iSkillId == iSkillId && Sequence.iSequenceIndex == iSequenceIndex)
		{
			break;
		}
	}

	if (Found == Sequences.end() || Found->Clips.empty())
	{
		strOutStatus = "The selected Animation Sequence cannot stage an empty Intake.";
		return false;
	}

	m_CustomChainSteps.clear();
	m_CustomChainSteps.reserve(Found->Clips.size());

	// 판단 1. m_CustomChainSteps에 넣을 값은 Found->Clips의 각 항목에서 가져온다.
	for (const COMPOSITION_SEQUENCE_CLIP_VIEW& Clip : Found->Clips)
	{
		CUSTOM_CHAIN_STEP Step;
		Step.clipName = Clip.strClipName;
		Step.fDurationSeconds = static_cast<f32_t>(Clip.iDurationMs) * 0.001f;
		m_CustomChainSteps.push_back(std::move(Step));
	}

	const string strChainId = "sequence." + std::to_string(iSkillId) + "." + std::to_string(iSequenceIndex);

	snprintf(m_CustomChainId, sizeof(m_CustomChainId), "%s", strChainId.c_str());
	snprintf(m_CustomChainTargetPatternId, sizeof(m_CustomChainTargetPatternId), "%s", strTargetPatternId.c_str());
	snprintf(m_CustomChainTargetStageId, sizeof(m_CustomChainTargetStageId), "%s", strTargetStageId.c_str());
	m_iValtanPatternCreateSourceKind = 0;
	m_bValtanPatternCreateExactSourceSelection = true;
	m_iValtanPatternCreateSourceActionId = iSkillId;
	m_iValtanPatternCreateSourceSequenceIndex = iSequenceIndex;
	m_strValtanPatternCreateValidatedRequestSha256.clear();
	strOutStatus = "Staged " + std::to_string(m_CustomChainSteps.size()) +
				   " Sequence clips in Create New Pattern Intake. Review the Pattern ID and Apply transaction below.";

	return true;
}

// bLoop를 m_bValtanCompositionLoop에 저장해 이 객체의 다음 처리에서도 사용한다.
// 직접 호출 · CValtanActionWorkbench::Render_Preview(ValtanActionWorkbench_Preview.cpp)
void CAnimation_Tool::Set_ValtanCompositionLoop(const bool_t bLoop)
{
	m_bValtanCompositionLoop = bLoop;
}

// 발탄 패턴 생성 패널을 표시하기 전에 사용자 체인 라이브러리를 최초 한 번 읽도록 시도한다.
void CAnimation_Tool::Render_ValtanCompositionPatternCreator()
{
	// 판단 1. 패턴 생성 패널은 매 프레임 렌더된다. 사용자 체인과 패턴 원본의 첫 읽기 시도를 각각 기억해 실패한 파일도
	// 프레임마다 다시 열지 않는다.
	if (!m_bCustomChainLibraryLoadAttempted)
	{
		m_bCustomChainLibraryLoadAttempted = true;
		(void)Load_ValtanCustomChainLibrary();
	}

	if (!m_bValtanPatternMasterLoadAttempted)
	{
		/* This tab is rendered every frame.  Latch the command edge before the
		   file-backed canonical reload so a rejected load is not retried at the
		   render rate. */
		m_bValtanPatternMasterLoadAttempted = true;
		(void)Reload_ValtanPatternMaster();
	}

	Render_ValtanPatternCreatePanel();
}

bool_t CAnimation_Tool::Consume_ValtanCompositionPatternCreated(string& strOutPatternId)
{
	if (!m_bValtanCompositionPatternCreatedPending)
	{
		return false;
	}

	strOutPatternId = std::move(m_strValtanCompositionPatternCreatedId);
	m_strValtanCompositionPatternCreatedId.clear();
	m_bValtanCompositionPatternCreatedPending = false;

	return !strOutPatternId.empty();
}

// nullptr 값이 m_hValtanPatternCreateProcess와 다른지 확인한다.
bool_t CAnimation_Tool::Is_ValtanCompositionPatternTransactionActive() const
{
	return nullptr != m_hValtanPatternCreateProcess;
}

NS_END
