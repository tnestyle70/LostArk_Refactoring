#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"
#include "Loading_BossValtanAnimationBinding.h"

// 발탄 패턴·음향·흔들림 문서를 읽고 미리보기 timeline과 pose 재생·seek·정지 상태를 관리한다.

#include "imgui.h"
#include "Animation_Tool_Internal.h"
#include "ActionPresentationTimeline.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterPreviewPanel.h"
#include "GameInstance.h"
#include "Effect_Presentation.h"
#include "Level_ValtanArena.h"
#include "Model.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include "Valtan.h"
#include <charconv>
#include <cerrno>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <io.h>

// 대표 호출 위치 · CAnimation_Tool::Start_ValtanPatternPreview
// 출력 durations의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
static bool Build_ValtanSourcePreviewDurations(
	const shared_ptr<Engine::CModel>& model,
	const vector<Client::VALTAN_PATTERN_PREVIEW_PLAY_ITEM>& playlist,
	vector<f32_t>& durations,
	f32_t& total)
{
	// 판단 1. model의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!model)
	{
		return false;
	}

	durations.clear();
	total = 0.f;

	// 판단 2. durations에 넣을 값은 playlist의 각 항목에서 가져온다.
	for (const auto& item : playlist)
	{
		const auto name = item.bPatternMarker ? "mesh_idle_battle_1" : item.strClipName.c_str();
		uint32_t index = UINT32_MAX;

		for (uint32_t i = 0; i < model->Get_NumAnimations(); ++i)
		{
			if (const auto* clip = model->Get_AnimationName(i); clip && string_view(clip) == name)
			{
				index = i;
				break;
			}
		}

		f32_t position = 0.f, ticks = 0.f, duration = 0.f;
		const auto rate = index == UINT32_MAX ? 0.f : model->Get_AnimationTickPerSecond(index);

		if (rate > 0.f && std::isfinite(rate) && model->Get_AnimationProgress(index, position, ticks) && ticks > 0.f &&
			std::isfinite(ticks))
		{
			duration = item.bPatternMarker
						   ? .45f
						   : (item.fAuthoredDurationSeconds > 0.f ? item.fAuthoredDurationSeconds : ticks / rate);
		}

		// 판단 2-1. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(duration) || duration < 0.f || total + duration > static_cast<f32_t>(UINT32_MAX) * .001f)
		{
			return false;
		}

		durations.push_back(duration);
		total += duration;
	}

	return total > 0.f;
}

NS_BEGIN(Client)

// true 값을 m_bValtanDataWorkspaceRequested에 기록한다.
bool_t CAnimation_Tool::Open_ValtanWorkspace()
{
	if (Is_AnyDocumentDirty() && !m_AssetName.empty() && "Valtan" != m_AssetName)
	{
		m_Status = "Save or discard the current Animation document before opening the Valtan data workspace.";
		return false;
	}

	m_bValtanDataWorkspaceRequested = true;
	m_bValtanWorkspaceTabInitialized = false;
	m_Status =
		"Opened the canonical Valtan Pattern workspace. Product data remains visible even when the local Model View is unavailable.";

	return true;
}

// m_bValtanPatternSoundCuesDirty, m_bValtanCombatObjectSoundCuesDirty, m_bValtanPatternAnimationBindingDirty가 참인 조건이 하나라도 맞으면 true다.
bool_t CAnimation_Tool::Is_ValtanDocumentDirty() const
{
	return m_bValtanPatternSoundCuesDirty || m_bValtanCombatObjectSoundCuesDirty ||
		   m_bValtanPatternAnimationBindingDirty;
}

// 직접 호출 · CAnimation_Tool::Render_ValtanPatternCreatePanel(Animation_Tool_PatternAuthoring.cpp)
// m_eValtanPatternMasterAdmission의 VALTAN_VIEW_ADMISSION::UNLOADED 분기는 "NOT LOADED"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char_t* CAnimation_Tool::ValtanPatternMasterAdmissionLabel() const
{
	// 판단 1. m_eValtanPatternMasterAdmission의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_VIEW_ADMISSION::UNLOADED에는
	// "NOT LOADED"이 대응한다.
	switch (m_eValtanPatternMasterAdmission)
	{
	case VALTAN_VIEW_ADMISSION::UNLOADED:
		return "NOT LOADED";
	case VALTAN_VIEW_ADMISSION::ADMITTED:
		return "READY";
	case VALTAN_VIEW_ADMISSION::STALE_PRESERVED:
		return "PREVIOUS DATA / LOAD FAILED";
	case VALTAN_VIEW_ADMISSION::REJECTED:
		return "LOAD FAILED";
	default:
		return "INVALID";
	}
}

// 불러오지 못해도 기존 패턴과 자세가 있으면 읽기 전용으로 유지한다.
bool_t CAnimation_Tool::Reject_PatternMasterReload(string Diagnostic)
{
	const bool_t bHasPreservedAdmission = !Collect_ValtanPatternMasterPatterns().empty();

	m_eValtanPatternMasterAdmission =
		bHasPreservedAdmission ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
	m_strValtanPatternMasterStatus =
		bHasPreservedAdmission
			? "Pattern data could not be loaded; the previous read-only view and pose were preserved: " + Diagnostic
			: "Pattern data could not be loaded: " + Diagnostic;

	return false;
}

static void Count_EditablePatterns(size_t& iEditablePatternCount, const vector<VALTAN_PATTERN_VIEW>& Patterns)
{
	// 판단 1. 원본 편집기가 관리하며 안정된 패턴 ID와 단계가 모두 있는 행만 센다. 표시 목록에 함께 있는 호환
	// 패턴까지 편집 가능한 개수에 넣지 않는다.
	for (const VALTAN_PATTERN_VIEW& Pattern : Patterns)
	{
		if (Pattern.bAuthoringMasterManaged && !Pattern.strPatternId.empty() && !Pattern.Stages.empty())
		{
			++iEditablePatternCount;
		}
	}
}

// Staged의 내용을 m_ValtanPatternMasterView로 이동해 보관한다. CValtanPatternTree::Load에 Staged, Status를 인자로 전달한다.
bool_t CAnimation_Tool::Reload_ValtanPatternMaster()
{

	VALTAN_PATTERN_TREE_VIEW Staged;
	string Status;

	// 판단 1. Count_EditablePatterns도 Staged를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는
	// Reject_PatternMasterReload(Status)를 반환한다.
	if (!CValtanPatternTree::Load(Staged, Status))
	{
		return Reject_PatternMasterReload(Status);
	}

	size_t iEditablePatternCount = 0u;

	Count_EditablePatterns(iEditablePatternCount, Staged.Rotation);
	Count_EditablePatterns(iEditablePatternCount, Staged.Gimmicks);

	if (0u == iEditablePatternCount)
	{
		return Reject_PatternMasterReload("the loaded files contain no editable Pattern with a stable ID and Stage.");
	}

	m_ValtanPatternMasterView = std::move(Staged);
	m_bValtanCompositionDraftPreviewReady = false;
	m_ValtanCompositionObjectSoundPreview.reset();
	m_ValtanCompositionDraftPreview = {};
	m_eValtanPatternMasterAdmission = VALTAN_VIEW_ADMISSION::ADMITTED;

	/* Sound is a fail-open presentation lane.  Its loader still stages the
	   complete document and only commits on a valid gameplay/animation join;
	   a rejected refresh preserves the last admitted lane while animation and
	   Server gameplay remain usable. */
	if (!m_bValtanPatternSoundCuesDirty)
	{
		(void)Reload_ValtanPatternSoundCues();
	}

	(void)Reload_ValtanPatternShakeCues();
	(void)Reload_ValtanCombatObjectSoundCues();

	const vector<const VALTAN_PATTERN_VIEW*> Patterns = Collect_ValtanPatternMasterPatterns();

	m_iValtanPatternMasterSelected =
		std::clamp(m_iValtanPatternMasterSelected, 0, static_cast<int32_t>(Patterns.size() - 1u));
	m_strValtanPatternMasterStatus = "Loaded " + std::to_string(Patterns.size()) +
									 " editable Valtan Patterns from "
									 "Data/Valtan/Valtan.gameplay.json + Valtan.presentation.json. " +
									 Status;

	return true;
}

// Can_CommitValtanCompositionPatternSoundGeneration(LifecycleStatus) 검사를 통과하지 못한 경우 false를 반환한다. Staged의 내용을 m_ValtanPatternSoundCues로 이동해 보관한다.
bool_t CAnimation_Tool::Reload_ValtanPatternSoundCues()
{
	string LifecycleStatus;

	// 판단 1. 현재 재생 세대가 새 사운드 정의를 받을 수 있어야 읽기를 시작한다. 큐와 기준 원본 바이트를 함께 확보했을
	// 때만 활성 초안을 교체한다.
	if (!Can_CommitValtanCompositionPatternSoundGeneration(LifecycleStatus))
	{
		m_strValtanPatternSoundCueStatus = std::move(LifecycleStatus);
		return false;
	}

	VALTAN_PATTERN_SOUND_CUE_DOCUMENT Staged;
	string StagedBaselineSourceBytes;
	string Status;

	if (!CValtanPatternSoundCueDocument::Load_ForAuthoring(Staged, StagedBaselineSourceBytes, Status))
	{
		m_strValtanPatternSoundCueStatus =
			"Strict Pattern Sound authoring reload rejected; the previous admitted draft was preserved: " + Status;
		return false;
	}

	m_ValtanPatternSoundCues = std::move(Staged);
	++m_iValtanPatternSoundDraftGeneration;
	m_strValtanPatternSoundCueBaselineSourceBytes = std::move(StagedBaselineSourceBytes);
	m_bValtanPatternSoundCuesReady = true;
	m_bValtanPatternSoundCuesDirty = false;
	/* Source admission is data-only.  The Workbench may apply it to active
	   Arena/preview consumers only after the exact immutable Pattern revision is
	   confirmed Server-active. */
	m_bValtanPatternSoundRuntimeApplyReady = false;
	m_ValtanPatternSoundRuntimeAppliedRevision = {};
	m_strValtanPatternSoundCueStatus = "Strict authoring admission (active consumer apply pending): " + Status;

	return true;
}

// Staged의 내용을 m_ValtanPatternShakeCues로 이동해 보관한다. CValtanPatternShakeCueDocument::Load_Source에 Staged, Status를 인자로 전달한다.
bool_t CAnimation_Tool::Reload_ValtanPatternShakeCues()
{
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT Staged;
	string Status;

	if (!CValtanPatternShakeCueDocument::Load_Source(Staged, Status))
	{
		m_strValtanPatternShakeCueStatus =
			"Camera/Shake lane reload rejected; the previous admitted lane was preserved: " + Status;
		return false;
	}

	m_ValtanPatternShakeCues = std::move(Staged);
	m_bValtanPatternShakeCuesReady = true;
	m_strValtanPatternShakeCueStatus =
		"Admitted " + std::to_string(m_ValtanPatternShakeCues.Cues.size()) + " Valtan camera-shake cue occurrences.";

	return true;
}

// Staged의 내용을 m_ValtanCombatObjectSoundCues로 이동해 보관한다. CValtanCombatObjectSoundCueDocument::Load_Source에 Staged, Status를 인자로 전달한다.
bool_t CAnimation_Tool::Reload_ValtanCombatObjectSoundCues()
{
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT Staged;
	string Status;

	if (!CValtanCombatObjectSoundCueDocument::Load_Source(Staged, Status))
	{
		m_strValtanCombatObjectSoundCueStatus =
			"Server-hit Sound lane reload rejected; the previous admitted lane was preserved: " + Status;
		return false;
	}

	m_ValtanCombatObjectSoundCues = std::move(Staged);
	m_bValtanCombatObjectSoundCuesReady = true;
	m_strValtanCombatObjectSoundCueStatus = "Admitted " + std::to_string(m_ValtanCombatObjectSoundCues.Cues.size()) +
											" Server-hit-qualified Valtan Sound cue(s).";

	return true;
}

// Staged의 내용을 m_ValtanPatternAnimationBindingDraft로 이동해 보관한다. 입력 pModel를 Collect_ClipNames에 전달한다.
bool_t CAnimation_Tool::Load_ValtanAnimationBindingDraft(const shared_ptr<Engine::CModel>& pModel)
{
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT Staged;
	string Status;
	const vector<string> AvailableClips = Collect_ClipNames(pModel);

	// 판단 1. 현재 발탄 모델의 실물 클립 목록으로 바인딩 후보를 읽는다. 성공한 후보만 채택하고 기존 편집 선택에 있던
	// 클립이 사라졌으면 목록에 맞춰 다시 고른다.
	if (!CValtanPatternAnimationBindingDocument::Load("Valtan", "BOSS_VALTAN", AvailableClips, Staged, Status))
	{
		m_strValtanPatternAnimationBindingStatus =
			"Animation Product reload rejected; the current read-only projection was preserved: " + Status;
		return false;
	}

	m_ValtanPatternAnimationBindingDraft = std::move(Staged);
	m_strValtanPatternAnimationBindingBaselineSourceBytes.clear();
	m_bValtanPatternAnimationBindingReady = true;
	m_bValtanPatternAnimationBindingDirty = false;
	m_strValtanPatternAnimationBindingStatus = std::move(Status);

	if (AvailableClips.end() ==
		std::find(AvailableClips.begin(), AvailableClips.end(), m_strValtanAnimationBindingNewClip))
	{
		m_strValtanAnimationBindingNewClip = AvailableClips.empty() ? string{} : AvailableClips.front();
	}

	return true;
}

// 직접 호출 · CAnimation_Tool::Render_ValtanPatternSoundInspector(Animation_Tool_ValtanInspector.cpp)
bool_t CAnimation_Tool::Preview_ValtanSoundAsset(const string& strResourceAssetId, const uint32_t iPlaybackOffsetMs)
{
	const std::filesystem::path SoundPath = CRuntimeAssetRoot::Resolve(strResourceAssetId);
	error_code Error;

	// 판단 1. Resources 기준 음향 파일을 확인한 뒤 시작 오프셋이 0이면 처음부터, 양수이면 지정 밀리초에서 발탄
	// 음향을 미리 듣는다. 파일·재생 실패는 상태에 남긴다.
	if (SoundPath.empty() || !std::filesystem::is_regular_file(SoundPath, Error) || Error)
	{
		m_strValtanPatternSoundCueStatus =
			"Sound asset preview rejected: Resources-relative asset is missing or invalid: " + strResourceAssetId + ".";
		return false;
	}

	const bool_t soundPlayed =
		0u == iPlaybackOffsetMs
			? SUCCEEDED(CGameInstance::Get().Play_Sound(SoundPath.wstring(), 1.f))
			: 0u != CGameInstance::Get().Play_SoundCue(SoundPath.wstring(), 1.f, iPlaybackOffsetMs, false, 1.f);

	if (!soundPlayed)
	{
		m_strValtanPatternSoundCueStatus = "Sound asset preview failed: " + strResourceAssetId + ".";
		return false;
	}

	m_strValtanPatternSoundCueStatus =
		"Previewing sound asset: " + strResourceAssetId + " from " + std::to_string(iPlaybackOffsetMs) + " ms.";

	return true;
}

static void Append_EditablePatterns(
	vector<const VALTAN_PATTERN_VIEW*>& Patterns,
	unordered_set<string>& Collected,
	const vector<VALTAN_PATTERN_VIEW>& Source)
{
	// 판단 1. Patterns에 넣을 값은 Source의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_VIEW& Pattern : Source)
	{
		if (Pattern.bAuthoringMasterManaged && !Pattern.strPatternId.empty() && !Pattern.Stages.empty() &&
			Collected.insert(Pattern.strPatternId).second)
		{
			Patterns.push_back(&Pattern);
		}
	}
}

// AppendEditablePatterns에 m_ValtanPatternMasterView.Rotation를 인자로 전달한다.
vector<const Client::VALTAN_PATTERN_VIEW*> CAnimation_Tool::Collect_ValtanPatternMasterPatterns() const
{
	vector<const VALTAN_PATTERN_VIEW*> Patterns;
	Patterns.reserve(m_ValtanPatternMasterView.Get_PatternCount());
	unordered_set<string> Collected;

	Append_EditablePatterns(Patterns, Collected, m_ValtanPatternMasterView.Rotation);
	Append_EditablePatterns(Patterns, Collected, m_ValtanPatternMasterView.Gimmicks);

	return Patterns;
}

// 호출 위치 · CAnimation_Tool::Start_ValtanPatternMasterPreview
bool_t CAnimation_Tool::Build_ValtanPatternMasterTimeline(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_PATTERN_PREVIEW_PATH ePath,
	const shared_ptr<Engine::CModel>& pModel,
	vector<VALTAN_PATTERN_MASTER_PLAY_ITEM>& OutPlaylist,
	uint32_t& iOutDurationMs,
	string& strOutStatus) const
{
	OutPlaylist.clear();
	iOutDurationMs = 0u;
	strOutStatus.clear();

	// 판단 1. pModel의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pModel || CAnimationTargetService::Resolve_Model() != pModel)
	{
		strOutStatus = "Animation target changed before the master timeline was staged.";
		return false;
	}

	if (Pattern.Stages.empty())
	{
		strOutStatus = "Selected pattern has no admitted stages in the split "
					   "Valtan.gameplay.json + Valtan.presentation.json source.";
		return false;
	}

	vector<const VALTAN_STAGE_VIEW*> StagePath;

	if (!CValtanPatternTree::Build_PreviewStagePath(Pattern, ePath, StagePath, strOutStatus))
	{
		return false;
	}

	uint64_t iTimelineMs = 0u;
	uint64_t iOwnerHitChainPreviewEndMs = 0u;

	for (const VALTAN_STAGE_VIEW* pStage : StagePath)
	{
		if (nullptr == pStage || 0u == pStage->iDurationMs || pStage->strActionId.empty())
		{
			strOutStatus = "Master branch graph contains an incomplete animation stage.";
			return false;
		}

		const VALTAN_STAGE_VIEW& Stage = *pStage;
		LostArk::Shared::WORLD_ENTITY_ACTION eStageAction = LostArk::Shared::WORLD_ENTITY_ACTION::END;

		if (!Try_ResolveValtanArenaPatternAction(Stage.strStageKind, eStageAction) ||
			LostArk::Shared::WORLD_ENTITY_ACTION::END == eStageAction)
		{
			strOutStatus = "Master stage kind has no Arena snapshot action: " + Stage.strStageKind + ".";
			return false;
		}

		const uint64_t iStageTimelineStartMs = iTimelineMs;

		for (const auto& Object : Stage.CombatObjectEffects)
		{
			if (!Object.OwnerHitChain)
			{
				continue;
			}

			const uint64_t iLastWave = (std::max)(Object.iSpawnScheduleCount, 1u) - 1u;
			const uint64_t iObjectEndMs = iStageTimelineStartMs + Object.iFirstSpawnOffsetMs +
										  iLastWave * Object.iSpawnIntervalMs + Object.iLifetimeMs;

			iOwnerHitChainPreviewEndMs = (std::max)(iOwnerHitChainPreviewEndMs, iObjectEndMs);
		}

		if (Stage.bSuppressAnimation)
		{
			if (!Stage.ClipOccurrences.empty())
			{
				strOutStatus = "NONE animation stage unexpectedly owns clips: " + Stage.strActionId + ".";
				return false;
			}

			VALTAN_PATTERN_MASTER_PLAY_ITEM Item;
			Item.strPatternId = Pattern.strPatternId;
			Item.strPatternDisplayName = Pattern.strDisplayName;
			Item.strStageId = Stage.strStageId;
			Item.strSequenceRole = Stage.strSequenceRole;
			Item.strStageKind = Stage.strStageKind;
			Item.strActionId = Stage.strActionId;
			Item.iAuthoringWallMs = Stage.iDurationMs;
			Item.iTimelineStartMs = static_cast<uint32_t>(iTimelineMs);
			Item.iStageTimelineStartMs = static_cast<uint32_t>(iStageTimelineStartMs);
			Item.iOccurrenceNumber = 1u;
			Item.iOccurrenceCount = 1u;
			Item.bSuppressAnimation = true;
			OutPlaylist.push_back(std::move(Item));
			iTimelineMs += Stage.iDurationMs;

			if (iTimelineMs > static_cast<uint64_t>((numeric_limits<uint32_t>::max)()))
			{
				strOutStatus = "Master authoring timeline duration overflowed.";
				return false;
			}

			continue;
		}

		// 판단 2. Stage.ClipOccurrences에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
		if (Stage.ClipOccurrences.empty())
		{
			strOutStatus = "Master branch graph contains an unbound animation stage: " + Stage.strActionId + ".";
			return false;
		}

		const size_t iPlayableOccurrenceCount = Stage.iAuthoringRepeatCount > 1u
													? static_cast<size_t>(Stage.iAuthoringRepeatCount)
													: Stage.ClipOccurrences.size();

		if (0u == iPlayableOccurrenceCount || iPlayableOccurrenceCount != Stage.ClipOccurrences.size())
		{
			strOutStatus =
				"Master repeatCount does not own exactly its explicit occurrences for " + Stage.strActionId + ".";
			return false;
		}

		uint64_t iStageAnimationWallMs = 0u;

		for (size_t iClip = 0u; iClip < iPlayableOccurrenceCount; ++iClip)
		{
			const VALTAN_CLIP_OCCURRENCE_VIEW& Clip = Stage.ClipOccurrences[iClip];

			// 판단 3. Clip.fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (Clip.strClipOccurrenceId.empty() || Clip.strClipName.empty() || 0u == Clip.iAuthoringWallMs ||
				!std::isfinite(Clip.fPlayRate) || Clip.fPlayRate <= 0.f)
			{
				strOutStatus = "Master occurrence is incomplete: " + Clip.strClipOccurrenceId + ".";
				return false;
			}

			uint32_t iAnimationIndex = (numeric_limits<uint32_t>::max)();

			for (uint32_t iAnimation = 0u; iAnimation < pModel->Get_NumAnimations(); ++iAnimation)
			{
				const char_t* pName = pModel->Get_AnimationName(iAnimation);

				if (nullptr != pName && Clip.strClipName == pName)
				{
					iAnimationIndex = iAnimation;
					break;
				}
			}

			if ((numeric_limits<uint32_t>::max)() == iAnimationIndex)
			{
				strOutStatus = "Scene Valtan model is missing master clip " + Clip.strClipName + ".";
				return false;
			}

			f32_t fTrackPosition = 0.f;
			f32_t fTrackDuration = 0.f;
			const f32_t fTickRate = pModel->Get_AnimationTickPerSecond(iAnimationIndex);

			if (!std::isfinite(fTickRate) || fTickRate <= 0.f ||
				!pModel->Get_AnimationProgress(iAnimationIndex, fTrackPosition, fTrackDuration) ||
				!std::isfinite(fTrackDuration) || fTrackDuration <= 0.f)
			{
				strOutStatus = "Master clip has no valid model clock: " + Clip.strClipName + ".";
				return false;
			}

			const ACTION_PRESENTATION_CLIP_TIMING Timing{
				fTrackDuration / fTickRate,
				Clip.iPlayMs,
				Clip.fPlayRate,
				Clip.bLoop,
				static_cast<f32_t>(Clip.iSourceStartMs) * 0.001f};
			f32_t fSourceDuration = 0.f;
			f32_t fSourceWallDuration = 0.f;

			if (!CActionPresentationTimeline::Resolve_ClipDuration(Timing, fSourceDuration, fSourceWallDuration))
			{
				strOutStatus = "Master source window is outside the model clip: " + Clip.strClipOccurrenceId + ".";
				return false;
			}

			VALTAN_PATTERN_MASTER_PLAY_ITEM Item;
			Item.strPatternId = Pattern.strPatternId;
			Item.strPatternDisplayName = Pattern.strDisplayName;
			Item.strStageId = Stage.strStageId;
			Item.strSequenceRole = Stage.strSequenceRole;
			Item.strStageKind = Stage.strStageKind;
			Item.strActionId = Stage.strActionId;
			Item.strClipOccurrenceId = Clip.strClipOccurrenceId;
			Item.strClipName = Clip.strClipName;
			Item.iSourceStartMs = Clip.iSourceStartMs;
			Item.iPlayMs = Clip.iPlayMs;
			Item.iAuthoringWallMs = Clip.iAuthoringWallMs;
			Item.iTimelineStartMs = static_cast<uint32_t>(iTimelineMs);
			Item.iStageTimelineStartMs = static_cast<uint32_t>(iStageTimelineStartMs);
			Item.iOccurrenceNumber = static_cast<uint32_t>(iClip + 1u);
			Item.iOccurrenceCount = static_cast<uint32_t>(iPlayableOccurrenceCount);
			Item.fPlayRate = Clip.fPlayRate;
			Item.fModelSourceDurationSeconds = Timing.fModelSourceDurationSeconds;
			Item.bRepeatUntilStageEnd = Clip.bLoop;
			OutPlaylist.push_back(std::move(Item));

			iStageAnimationWallMs += Clip.iAuthoringWallMs;
			iTimelineMs += Clip.iAuthoringWallMs;

			if (iTimelineMs > static_cast<uint64_t>((numeric_limits<uint32_t>::max)()))
			{
				strOutStatus = "Master authoring timeline duration overflowed.";
				return false;
			}
		}

		if (iStageAnimationWallMs > Stage.iDurationMs)
		{
			strOutStatus = "Master occurrences exceed Server stage " + Stage.strStageId + ".";
			return false;
		}

		if (iStageAnimationWallMs < Stage.iDurationMs)
		{
			if ("HOLD_LAST_POSE" != Stage.strAnimationEndPolicy)
			{
				strOutStatus = "Only HOLD_LAST_POSE may leave a trailing Server Stage gap: " + Stage.strStageId + ".";
				return false;
			}

			/* HOLD_LAST_POSE에서는 원본 클립 목록이 서버의
			   Stage 종료 시각보다 먼저 끝날 수 있다. 남은 시간만큼
			   마지막 마스터 항목을 연장해 로컬 패턴 샘플링, 콜라이더 디버그
			   표시, 다음 Stage 진입 시각을 서버에 맞춘다. */
			const uint32_t iTrailingHoldMs = static_cast<uint32_t>(Stage.iDurationMs - iStageAnimationWallMs);
			VALTAN_PATTERN_MASTER_PLAY_ITEM& LastStageItem = OutPlaylist.back();

			if (LastStageItem.strStageId != Stage.strStageId ||
				LastStageItem.iAuthoringWallMs > (numeric_limits<uint32_t>::max)() - iTrailingHoldMs)
			{
				strOutStatus = "Master trailing pose hold lost its exact Stage owner clock.";
				return false;
			}

			LastStageItem.iAuthoringWallMs += iTrailingHoldMs;
			iStageAnimationWallMs = Stage.iDurationMs;
			iTimelineMs += iTrailingHoldMs;

			if (iTimelineMs > static_cast<uint64_t>((numeric_limits<uint32_t>::max)()))
			{
				strOutStatus = "Master authoring timeline duration overflowed.";
				return false;
			}
		}
	}

	// 판단 4. OutPlaylist에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (OutPlaylist.empty() || 0u == iTimelineMs)
	{
		strOutStatus = "Master authoring timeline is empty.";
		return false;
	}

	if (iOwnerHitChainPreviewEndMs > iTimelineMs)
	{
		const uint64_t iTailMs = iOwnerHitChainPreviewEndMs - iTimelineMs;
		auto& LastItem = OutPlaylist.back();

		if (iOwnerHitChainPreviewEndMs > (numeric_limits<uint32_t>::max)() ||
			iTailMs > (numeric_limits<uint32_t>::max)() - LastItem.iAuthoringWallMs)
		{
			strOutStatus = "Master owner-hit presentation tail duration overflowed.";
			return false;
		}

		// Only Preview keeps sampling after the final Server stage. The existing
		// finite clip sampler holds the last pose while the same global clock
		// completes delayed combat-object warnings and terminal effects.
		LastItem.iAuthoringWallMs += static_cast<uint32_t>(iTailMs);
		iTimelineMs = iOwnerHitChainPreviewEndMs;
	}

	iOutDurationMs = static_cast<uint32_t>(iTimelineMs);
	strOutStatus = "Admitted " + Pattern.strPatternId + " / " + ValtanPatternMasterPathName(ePath) + " / " +
				   std::to_string(OutPlaylist.size()) + " presentation items / " + std::to_string(iOutDurationMs) +
				   " ms.";

	return true;
}

// 직접 호출 · CAnimation_Tool::Play_ValtanCompositionDraftPattern(Animation_Tool_ValtanComposition.cpp)
// bExplicitDraft 조건이 꺼진 경우 그리고 Can_MutateValtanView(m_eValtanPatternMasterAdmission) 검사를 통과하지 못한 경우 false를 반환한다. StagedPlaylist의 내용을 m_ValtanPatternMasterPlaylist로 이동해 보관한다.
bool_t CAnimation_Tool::Start_ValtanPatternMasterPreview(
	const shared_ptr<Engine::CModel>& initialModel,
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_PATTERN_PREVIEW_PATH ePath)
{
	auto pModel = initialModel;
	const bool_t bExplicitDraft = m_bValtanCompositionDraftPreviewReady && &Pattern == &m_ValtanCompositionDraftPreview;

	if (!bExplicitDraft && !Can_MutateValtanView(m_eValtanPatternMasterAdmission))
	{
		m_strValtanPatternMasterStatus =
			"Valtan Pattern Offline play rejected: the preserved graph is display-only until a fresh canonical reload is ADMITTED.";
		return false;
	}

	vector<VALTAN_PATTERN_MASTER_PLAY_ITEM> StagedPlaylist;
	uint32_t iStagedDurationMs = 0u;
	string Status;

	if (!Build_ValtanPatternMasterTimeline(Pattern, ePath, pModel, StagedPlaylist, iStagedDurationMs, Status))
	{
		m_strValtanPatternMasterStatus = "Valtan Pattern Master play rejected; current model pose preserved: " + Status;
		return false;
	}

	const shared_ptr<CValtan> PreviewBoss = CAnimationTargetService::Resolve_Boss();

	// 판단 1. PreviewBoss의 멤버 Stage_LocalPatternAuthoringPreview에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == PreviewBoss || PreviewBoss->Get_BodyModel() != pModel)
	{
		m_strValtanPatternMasterStatus =
			"Valtan Pattern Master play rejected; the staged model is not the current local Valtan boss.";
		return false;
	}

	// A physical Animation resource uses the shared composition sampler even
	// for Valtan. Retire that clock before giving this model to the pattern.
	// Otherwise Animation_Tool::Update returns through the old sampler first.
	string HandoffStatus;
	(void)Stop_KoukuCompositionPreview(HandoffStatus);

	if (m_bKoukuSaydonPatternPreviewPlaying)
	{
		Stop_KoukuSaydonPatternPreview(
			m_KoukuSaydonPatternPreviewModel.lock(),
			"Preview handed to Valtan composition.");
	}

	if (!PreviewBoss->Stage_LocalPatternAuthoringPreview(Pattern, Status, true, ePath))
	{
		m_strValtanPatternMasterStatus =
			"Valtan Pattern Master play rejected; effective draft preview staging failed: " + Status;
		return false;
	}

	if (pModel != PreviewBoss->Get_BodyModel())
	{
		pModel = PreviewBoss->Get_BodyModel();
		CAnimationTargetService::Clear_Preview();
		CAnimationTargetService::Bind_Preview(PreviewBoss, "Valtan");
	}

	const uint32_t iPreviousAnimation = pModel->Get_CurrentAnimIndex();
	f32_t fPreviousPosition = 0.f;
	f32_t fPreviousDuration = 0.f;
	const bool_t bPreviousTrack =
		pModel->Get_AnimationProgress(iPreviousAnimation, fPreviousPosition, fPreviousDuration);
	const bool_t bPreviousPaused = pModel->Is_AnimPaused();
	const bool_t bPreviousLoop = pModel->Is_AnimLoop();
	const f32_t fPreviousSpeed = m_bValtanPatternPreviewPlaying ? m_fValtanPatternPreviewSpeed : 1.f;

	if (m_bValtanPatternPreviewPlaying)
	{
		Reset_ValtanPatternPreviewState("Source reference preview yielded to Valtan Pattern Master.");
	}

	Reset_ValtanPatternPreviewSounds();
	m_ValtanPatternMasterPlaylist = std::move(StagedPlaylist);
	m_iValtanPatternMasterItem = 0u;
	m_fValtanPatternMasterItemElapsedSeconds = 0.f;
	m_iValtanPatternMasterDurationMs = iStagedDurationMs;
	m_eValtanPatternMasterPath = ePath;
	m_bValtanPatternMasterPlaying = true;
	m_bValtanPatternMasterPaused = false;
	m_ValtanPatternMasterModel = pModel;
	m_ValtanPatternMasterBoss = PreviewBoss;
	m_iValtanPatternMasterTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	m_strValtanPatternMasterStatus = Status;

	if (Activate_ValtanPatternMasterItem(pModel, 0u, 0.f))
	{
		if (!m_bValtanPatternSoundCuesReady)
		{
			(void)Reload_ValtanPatternSoundCues();
		}

		Rebuild_ValtanPatternPreviewSounds();
		Sample_ValtanPatternPreviewSounds();
		Update_ValtanPatternMasterHitAreaPreview();
		return true;
	}

	Reset_ValtanPatternMasterPreviewState("Valtan Pattern Master play failed; previous model pose restored.");

	if (bPreviousTrack && pModel->Start_Animation(iPreviousAnimation, bPreviousLoop))
	{
		pModel->Set_AnimationSpeed(fPreviousSpeed);
		pModel->Set_AnimTrackPosition(iPreviousAnimation, fPreviousPosition);
		pModel->Set_AnimPaused(bPreviousPaused);
		pModel->Play_Animation(0.f);
	}

	return false;
}

// 호출 위치 · CAnimation_Tool::Start_ValtanPatternMasterPreview
// pModel가 null인 경우 또는 iItem 값이 m_ValtanPatternMasterPlaylist.size() 이상인 경우 false를 반환한다. iItem 값을 m_iValtanPatternMasterItem에 기록한다.
bool_t CAnimation_Tool::Activate_ValtanPatternMasterItem(
	const shared_ptr<Engine::CModel>& pModel,
	const size_t iItem,
	const f32_t fLocalWallSeconds,
	const bool_t bRebuildEffectHistory)
{
	// 판단 1. iItem를 m_ValtanPatternMasterPlaylist의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (nullptr == pModel || iItem >= m_ValtanPatternMasterPlaylist.size())
	{
		return false;
	}

	const VALTAN_PATTERN_MASTER_PLAY_ITEM& Item = m_ValtanPatternMasterPlaylist[iItem];
	const f32_t fDurationSeconds = static_cast<f32_t>(Item.iAuthoringWallMs) * 0.001f;

	/* The master timeline drives the pose itself: it holds the model paused and
	writes the authored source time every frame.  A blend cannot finish on that
	path -- CModel::Play_Animation feeds Update_AnimBlend a zero delta while the
	model is paused, so m_fBlendElapsed never advances and every bone is pulled
	back to the captured blend-from pose at ratio zero.  Start the occurrence
	without a blend; the very next Apply_ValtanPatternMasterPose owns the pose. */
	// 판단 2. fLocalWallSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fLocalWallSeconds) || fLocalWallSeconds < 0.f ||
		fLocalWallSeconds > fDurationSeconds + 0.000001f)
	{
		return false;
	}

	m_iValtanPatternMasterItem = iItem;
	m_fValtanPatternMasterItemElapsedSeconds = std::clamp(fLocalWallSeconds, 0.f, fDurationSeconds);

	if (!Apply_ValtanPatternMasterPose(
			pModel,
			Item,
			m_fValtanPatternMasterItemElapsedSeconds,
			true,
			bRebuildEffectHistory))
	{
		return false;
	}

	m_strValtanPatternMasterStatus =
		Item.bSuppressAnimation
			? "Playing admitted NONE stage (boss pose hold) | " + Item.strStageId + " / " + Item.strSequenceRole + "."
			: "Playing admitted occurrence " + Item.strClipOccurrenceId + " | " + Item.strStageId + " / " +
				  Item.strSequenceRole + ".";

	return true;
}

// 호출 위치 · CAnimation_Tool::Activate_ValtanPatternMasterItem
// Boss가 null인 경우 또는 Boss->Get_BodyModel() 값이 pModel와 다른 경우 false를 반환한다. 입력 bForceAnimationEdge와 ePatternAction, Item.strActionId를 Boss->Apply_LocalPatternPresentationSample에 전달한다.
bool_t CAnimation_Tool::Apply_ValtanPatternMasterPose(
	const shared_ptr<Engine::CModel>& pModel,
	const VALTAN_PATTERN_MASTER_PLAY_ITEM& Item,
	const f32_t fLocalWallSeconds,
	const bool_t bForceAnimationEdge,
	const bool_t bRebuildEffectHistory) const
{
	// 판단 1. fLocalWallSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == pModel || !std::isfinite(fLocalWallSeconds) || fLocalWallSeconds < 0.f)
	{
		return false;
	}

	const shared_ptr<CValtan> Boss = m_ValtanPatternMasterBoss.lock();

	// 판단 2. Boss의 멤버 Apply_LocalPatternPresentationSample에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == Boss || Boss->Get_BodyModel() != pModel)
	{
		return false;
	}

	LostArk::Shared::WORLD_ENTITY_ACTION ePatternAction = LostArk::Shared::WORLD_ENTITY_ACTION::END;

	// 판단 3. Boss->Apply_LocalPatternPresentationSample도 ePatternAction를 사용하므로 먼저
	// Try_ResolveValtanArenaPatternAction의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Try_ResolveValtanArenaPatternAction(Item.strStageKind, ePatternAction))
	{
		return false;
	}

	const f32_t fStageWallSeconds =
		(static_cast<f32_t>(Item.iTimelineStartMs - Item.iStageTimelineStartMs) * 0.001f) + fLocalWallSeconds;

	if (!Boss->Apply_LocalPatternPresentationSample(
			ePatternAction,
			Item.strActionId,
			fStageWallSeconds,
			bForceAnimationEdge,
			bRebuildEffectHistory))
	{
		return false;
	}

	/* Animation Tool owns the wall clock and samples the Product presentation
	   pose explicitly. Pausing the model prevents a second local frame clock
	   from drifting between those samples. */
	pModel->Set_AnimPaused(true);
	// Tool sampling runs after ObjectManager iteration. A UI scrub must commit
	// its replacement now so the next Update_Late can submit it before rendering.
	CEffectPresentationService::Commit_LocalBossPreviewSpawns(Boss);

	return true;
}

// 호출 위치 · CAnimation_Tool::Advance_ValtanPatternMasterPreview
// 입력 pModel와 Previous, fPreviousEndSeconds를 Apply_ValtanPatternMasterPose에 전달한다.
bool_t CAnimation_Tool::Seek_ValtanPatternMasterPreview(
	const shared_ptr<Engine::CModel>& pModel,
	const f32_t fTimelineSeconds,
	const bool_t bPause,
	const bool_t bResetPresentationTransport)
{
	// 판단 1. fTimelineSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bValtanPatternMasterPlaying || nullptr == pModel || m_ValtanPatternMasterPlaylist.empty() ||
		!std::isfinite(fTimelineSeconds) || fTimelineSeconds < 0.f)
	{
		return false;
	}

	const f32_t fTimelineMs =
		std::clamp(fTimelineSeconds * 1000.f, 0.f, static_cast<f32_t>(m_iValtanPatternMasterDurationMs));

	for (size_t iItem = 0u; iItem < m_ValtanPatternMasterPlaylist.size(); ++iItem)
	{
		const VALTAN_PATTERN_MASTER_PLAY_ITEM& Item = m_ValtanPatternMasterPlaylist[iItem];
		const f32_t fEndMs = static_cast<f32_t>(Item.iTimelineStartMs + Item.iAuthoringWallMs);
		const bool_t bLast = iItem + 1u == m_ValtanPatternMasterPlaylist.size();

		if (fTimelineMs < fEndMs || bLast)
		{
			f32_t fLocalSeconds = std::clamp(
				(fTimelineMs - static_cast<f32_t>(Item.iTimelineStartMs)) * 0.001f,
				0.f,
				static_cast<f32_t>(Item.iAuthoringWallMs) * 0.001f);

			/* Sampling an exact looping endpoint wraps to source time zero.
			   The timeline endpoint means the final visible pose, so only that
			   endpoint is moved to the previous representable wall time. */
			if (bLast && fTimelineMs >= fEndMs && fLocalSeconds > 0.f)
			{
				fLocalSeconds = std::nextafter(fLocalSeconds, 0.f);
			}

			if (bResetPresentationTransport)
			{
				const shared_ptr<CValtan> PreviewBoss = m_ValtanPatternMasterBoss.lock();

				// 판단 2. PreviewBoss의 멤버 Reset_LocalPatternPreviewTransport에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (nullptr == PreviewBoss || PreviewBoss->Get_BodyModel() != pModel)
				{
					return false;
				}

				// Restore the cinematic's captured boss world before sampling an
				// earlier Stage. The regular MainApp cinematic sampler will claim
				// the destination interval again if it owns that requested clock.
				if (auto* Arena = CLevel_ValtanArena::Get_Active())
				{
					Arena->Debug_StopActionWorkbenchCinematic();
				}

				PreviewBoss->Reset_LocalPatternPreviewTransport();

				// Reconstruct the path up to the selected Stage. Sampling only the
				// destination loses every NATURAL/timed tail born in an earlier Stage.
				// One sample at each Stage end admits every still-live occurrence;
				// the existing stage transition retires the other stop policies.
				for (size_t iPrevious = 0u; iPrevious < iItem; ++iPrevious)
				{
					const auto& Previous = m_ValtanPatternMasterPlaylist[iPrevious];
					const auto& Next = m_ValtanPatternMasterPlaylist[iPrevious + 1u];

					if (Previous.strActionId == Next.strActionId)
					{
						continue;
					}

					const f32_t fPreviousEndSeconds =
						(std::max)(0.f, static_cast<f32_t>(Previous.iAuthoringWallMs) * 0.001f - 0.0001f);

					if (!Apply_ValtanPatternMasterPose(pModel, Previous, fPreviousEndSeconds, true, true))
					{
						return false;
					}
				}
			}

			if (!Activate_ValtanPatternMasterItem(pModel, iItem, fLocalSeconds, bResetPresentationTransport))
			{
				return false;
			}

			m_bValtanPatternMasterPaused = bPause;
			Sample_ValtanPatternPreviewSounds(bResetPresentationTransport);
			Update_ValtanPatternMasterHitAreaPreview();
			return true;
		}
	}

	return false;
}

// m_bValtanPatternMasterPlaying 조건이 꺼진 경우 또는 m_iValtanPatternMasterItem 값이 m_ValtanPatternMasterPlaylist.size() 이상인 경우 이 단계에서 반환한다. 입력 pModel를 Stop_ValtanPatternMasterPreview에 전달한다.
void CAnimation_Tool::Advance_ValtanPatternMasterPreview(const shared_ptr<Engine::CModel>& pModel)
{
	// 판단 1. m_iValtanPatternMasterItem를 m_ValtanPatternMasterPlaylist의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는
	// 마지막 원소 다음 위치다.
	if (!m_bValtanPatternMasterPlaying || m_iValtanPatternMasterItem >= m_ValtanPatternMasterPlaylist.size())
	{
		return;
	}

	const VALTAN_PATTERN_MASTER_PLAY_ITEM& Item = m_ValtanPatternMasterPlaylist[m_iValtanPatternMasterItem];
	const f32_t fAbsoluteSeconds =
		static_cast<f32_t>(Item.iTimelineStartMs) * 0.001f + m_fValtanPatternMasterItemElapsedSeconds;

	if (fAbsoluteSeconds * 1000.f + 0.001f >= static_cast<f32_t>(m_iValtanPatternMasterDurationMs))
	{
		if (m_bValtanCompositionLoop && Seek_ValtanPatternMasterPreview(pModel, 0.f, false, true))
		{
			m_strValtanPatternMasterStatus =
				"Valtan Pattern preview loop restarted from the admitted first occurrence.";
			return;
		}

		Stop_ValtanPatternMasterPreview(pModel, "Valtan Pattern Master timeline completed; idle restored.");
		return;
	}

	if (!Seek_ValtanPatternMasterPreview(pModel, fAbsoluteSeconds, false, false))
	{
		Stop_ValtanPatternMasterPreview(pModel, "Valtan Pattern Master timeline failed to advance; idle restored.");
	}
}

// m_bLoop를 true로 되돌린다.
void CAnimation_Tool::Stop_ValtanPatternMasterPreview(const shared_ptr<Engine::CModel>& pModel, const string& status)
{
	// 판단 1. pModel의 참조를 얻은 경우에만 멤버 Set_AnimationSpeed에 접근한다.
	if (nullptr != pModel)
	{
		m_bLoop = true;
		pModel->Set_AnimationSpeed(1.f);

		if (!pModel->Start_Animation("mesh_idle_battle_1", true))
		{
			pModel->Set_AnimPaused(true);
		}
	}

	Reset_ValtanPatternMasterPreviewState(status);
}

// m_ValtanPatternMasterPlaylist를 비우고 m_iValtanPatternMasterTargetGeneration 값을 0u로 되돌린다.
void CAnimation_Tool::Reset_ValtanPatternMasterPreviewState(const string& status)
{
	Reset_ValtanPatternPreviewSounds();

	const shared_ptr<Engine::CModel> PreviewModel = m_ValtanPatternMasterModel.lock();
	const shared_ptr<CValtan> PreviewBoss = m_ValtanPatternMasterBoss.lock();

	m_bValtanPatternMasterPlaying = false;
	m_bValtanPatternMasterPaused = false;
	m_iValtanPatternMasterItem = 0u;
	m_fValtanPatternMasterItemElapsedSeconds = 0.f;
	m_iValtanPatternMasterDurationMs = 0u;
	m_ValtanPatternMasterPlaylist.clear();
	m_strValtanPatternMasterStatus = status;
	m_ValtanPatternMasterModel.reset();
	m_ValtanPatternMasterBoss.reset();
	m_iValtanPatternMasterTargetGeneration = 0u;

	// 판단 1. PreviewBoss의 참조를 얻은 경우에만 멤버 Reset_LocalPatternPresentationSample에 접근한다.
	if (nullptr != PreviewBoss)
	{
		PreviewBoss->Reset_LocalPatternPresentationSample();
	}
	// 판단 1-1. PreviewModel의 참조를 얻은 경우에만 멤버 Set_AnimationSpeed에 접근한다.
	else if (nullptr != PreviewModel)
	{
		PreviewModel->Set_AnimationSpeed(1.f);
		PreviewModel->Set_AnimPaused(false);
	}

	if (nullptr != PreviewBoss)
	{
		PreviewBoss->Clear_PatternHitAreaPreview();
	}
}

// Boss가 null인 경우 이 단계에서 반환한다. Boss->Set_PatternHitAreaPreview에 Item.strActionId, fStageSeconds를 인자로 전달한다.
void CAnimation_Tool::Update_ValtanPatternMasterHitAreaPreview()
{
	const shared_ptr<CValtan> Boss = CAnimationTargetService::Resolve_Boss();

	// 판단 1. Boss의 멤버 Clear_PatternHitAreaPreview에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Boss)
	{
		return;
	}

	// 판단 2. m_iValtanPatternMasterItem를 m_ValtanPatternMasterPlaylist의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는
	// 마지막 원소 다음 위치다.
	if (!m_bValtanPatternMasterPlaying || m_iValtanPatternMasterItem >= m_ValtanPatternMasterPlaylist.size())
	{
		Boss->Clear_PatternHitAreaPreview();
		return;
	}

	const VALTAN_PATTERN_MASTER_PLAY_ITEM& Item = m_ValtanPatternMasterPlaylist[m_iValtanPatternMasterItem];
	const f32_t fStageSeconds = (static_cast<f32_t>(Item.iTimelineStartMs - Item.iStageTimelineStartMs) * 0.001f) +
								m_fValtanPatternMasterItemElapsedSeconds;

	Boss->Set_PatternHitAreaPreview(Item.strActionId, fStageSeconds);
}

void CAnimation_Tool::Report_SoundPreviewFailure(const string& Reason)
{
	if (m_strValtanPreviewSoundStatus.empty())
	{
		m_strValtanPreviewSoundStatus = "Sound preview isolated: " + Reason;
	}
}

// m_ValtanPatternMasterPlaylist가 비어 있는 경우 이 단계에서 반환한다.
void CAnimation_Tool::Rebuild_ValtanPatternPreviewSounds()
{
	Reset_ValtanPatternPreviewSounds();
	m_iValtanPreviewSoundGeneration = m_iValtanPatternSoundDraftGeneration;
	bool_t bDirty = false;
	string Status;
	const auto* Document = Get_ValtanCompositionPatternSoundDraft(bDirty, Status);

	// 판단 1. Document의 멤버 Cues에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!Document)
	{
		m_strValtanPreviewSoundStatus = "Sound preview unavailable: " + Status;
		return;
	}

	// 판단 2. m_ValtanPatternMasterPlaylist에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_ValtanPatternMasterPlaylist.empty())
	{
		return;
	}

	CSoundCueCatalog::EVENT_VARIANTS Events;

	if (!CSoundCueCatalog::Load_ClassSnapshot("Valtan", Events, Status))
	{
		m_strValtanPreviewSoundStatus = "Sound preview catalog rejected: " + Status;
		return;
	}

	const auto& PatternId = m_ValtanPatternMasterPlaylist.front().strPatternId;
	unordered_map<wstring, uint32_t> Durations;

	// 판단 3. Timings에 넣을 값은 Document->Cues의 각 항목에서 가져온다.
	for (const auto& Cue : Document->Cues)
	{
		// 판단 3-1. 이번 순회가 찾는 패턴 ID는 PatternId다. Cue.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Cue.strPatternId != PatternId)
		{
			continue;
		}

		auto Clip = m_ValtanPatternMasterPlaylist.begin();

		for (; Clip != m_ValtanPatternMasterPlaylist.end(); ++Clip)
		{
			const auto& Item = *Clip;

			if (Item.strStageId == Cue.strStageId && Item.strActionId == Cue.strActionId &&
				Item.strClipOccurrenceId == Cue.strClipOccurrenceId && !Item.bSuppressAnimation)
			{
				break;
			}
		}

		// Cues on an unselected counter/wall branch are deliberately absent.
		// 판단 3-2. m_ValtanPatternMasterPlaylist의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (Clip == m_ValtanPatternMasterPlaylist.end())
		{
			continue;
		}

		vector<ACTION_PRESENTATION_CLIP_TIMING> Timings;
		size_t iClip = 0u;
		uint32_t iStageEndMs = Clip->iStageTimelineStartMs;

		// 판단 3-3. Timings에 넣을 값은 m_ValtanPatternMasterPlaylist의 각 항목에서 가져온다.
		for (const auto& Item : m_ValtanPatternMasterPlaylist)
		{
			// 판단 3-3-1. 이번 순회의 ID 기준은 Clip이다. Item.strStageId 값이 다르면 이 항목을 건너뛴다.
			if (Item.strStageId != Clip->strStageId || Item.strActionId != Clip->strActionId)
			{
				continue;
			}

			if (&Item == &*Clip)
			{
				iClip = Timings.size();
			}

			Timings.push_back(
				{Item.fModelSourceDurationSeconds,
				 Item.iPlayMs,
				 Item.fPlayRate,
				 Item.bRepeatUntilStageEnd,
				 Item.iSourceStartMs * .001f});
			iStageEndMs = (std::max)(iStageEndMs, Item.iTimelineStartMs + Item.iAuthoringWallMs);
		}

		f32_t fFirstStartSeconds = 0.f;

		if (!CActionPresentationTimeline::Resolve_CueWallOffset(
				Timings,
				iClip,
				Cue.iStartMs * .001f,
				0u,
				fFirstStartSeconds) ||
			(Cue.eRepeatPolicy == VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP && !Timings[iClip].bLoop))
		{
			Report_SoundPreviewFailure(Cue.strOccurrenceId + " has no valid source/Stage clock.");
			continue;
		}

		const auto Variants = Events.find(Cue.strSoundEvent);

		if (Variants == Events.end() || Variants->second.empty())
		{
			Report_SoundPreviewFailure(Cue.strOccurrenceId + " has no asset for " + Cue.strSoundEvent + ".");
			continue;
		}

		for (uint64_t iLoop = 0u;; ++iLoop)
		{
			f32_t fStageStartSeconds = fFirstStartSeconds;

			if (iLoop && !CActionPresentationTimeline::Resolve_CueWallOffset(
							 Timings,
							 iClip,
							 Cue.iStartMs * .001f,
							 iLoop,
							 fStageStartSeconds))
			{
				break;
			}

			const f64_t fStartMs = Clip->iStageTimelineStartMs + fStageStartSeconds * 1000.0;

			if (fStartMs >= iStageEndMs)
			{
				break;
			}

			// Bound malformed authoring loops before allocating or loading audio.
			if (iLoop >= 16384u || m_ValtanPreviewSounds.size() >= 16384u)
			{
				Report_SoundPreviewFailure("the selected Stage exceeds the 16384 sound occurrence preview limit.");
				break;
			}

			VALTAN_PREVIEW_SOUND_OCCURRENCE Sound;
			Sound.strOccurrenceId = Cue.strOccurrenceId + "/loop:" + std::to_string(iLoop);
			uint64_t iSelection = 14695981039346656037ull;

			for (const unsigned char c : Sound.strOccurrenceId)
			{
				iSelection = (iSelection ^ c) * 1099511628211ull;
			}

			const auto& Asset = Variants->second[iSelection % Variants->second.size()];
			Sound.Path = CRuntimeAssetRoot::Resolve(Asset).wstring();

			const auto Duration = Durations.find(Sound.Path);

			if (Duration != Durations.end())
			{
				Sound.iDurationMs = Duration->second;
			}
			else if (!Sound.Path.empty() && CGameInstance::Get().Get_SoundDurationMs(Sound.Path, Sound.iDurationMs))
			{
				Durations.emplace(Sound.Path, Sound.iDurationMs);
			}

			if (Sound.Path.empty() || !Sound.iDurationMs)
			{
				Report_SoundPreviewFailure(Cue.strOccurrenceId + " could not load WAV duration: " + Asset + ".");
			}
			else
			{
				Sound.iPlaybackOffsetMs = Cue.bHasPlaybackOffset ? Cue.iPlaybackOffsetMs : 0u;
				Sound.iDurationMs =
					Sound.iDurationMs > Sound.iPlaybackOffsetMs ? Sound.iDurationMs - Sound.iPlaybackOffsetMs : 0u;

				if (Cue.bHasPlaybackDuration)
				{
					Sound.iDurationMs = (std::min)(Sound.iDurationMs, Cue.iPlaybackDurationMs);
				}

				Sound.fTimelineStartMs = fStartMs;

				if (Sound.iDurationMs)
				{
					m_ValtanPreviewSounds.push_back(std::move(Sound));
				}
			}

			if (Cue.eRepeatPolicy != VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP)
			{
				break;
			}
		}
	}

	if (m_strValtanPreviewSoundStatus.empty())
	{
		m_strValtanPreviewSoundStatus = string(bDirty ? "Draft Sound: " : "Sound: ") +
										std::to_string(m_ValtanPreviewSounds.size()) +
										" occurrences on the Stage clock.";
	}
}

// 호출 위치 · CAnimation_Tool::Sample_ValtanPatternPreviewSounds
// document->Cues에서 strCombatObjectArchetypeId 값이 event.strArchetypeId와 일치하는 항목을 찾는다.
void CAnimation_Tool::Append_ValtanCombatObjectPreviewSounds(const bool_t resetTransport)
{
	if (resetTransport)
	{
		for (const auto& sound : m_ValtanPreviewSounds)
		{
			if (sound.bCombatObject && sound.iHandle)
			{
				CGameInstance::Get().Stop_SoundCue(sound.iHandle);
			}
		}

		std::erase_if(m_ValtanPreviewSounds, std::mem_fn(&VALTAN_PREVIEW_SOUND_OCCURRENCE::bCombatObject));
	}

	const auto boss = m_ValtanPatternMasterBoss.lock();

	// 판단 1. boss의 멤버 Collect_LocalCombatObjectSoundEvents에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!boss)
	{
		return;
	}

	const auto* document = m_ValtanCompositionObjectSoundPreview
							   ? &*m_ValtanCompositionObjectSoundPreview
							   : (m_bValtanCombatObjectSoundCuesReady ? &m_ValtanCombatObjectSoundCues : nullptr);

	if (!document)
	{
		return;
	}

	vector<CValtan::LOCAL_COMBAT_OBJECT_SOUND_EVENT> events;
	boss->Collect_LocalCombatObjectSoundEvents(events);

	// 판단 2. m_ValtanPreviewSounds에 넣을 값은 events의 각 항목에서 가져온다.
	for (const auto& event : events)
	{
		if (std::ranges::find(
				m_ValtanPreviewSounds,
				event.strOccurrenceId,
				&VALTAN_PREVIEW_SOUND_OCCURRENCE::strOccurrenceId) != m_ValtanPreviewSounds.end())
		{
			continue;
		}

		auto cue = document->Cues.begin();

		for (; cue != document->Cues.end(); ++cue)
		{
			const auto& row = *cue;

			if (row.strCombatObjectArchetypeId == event.strArchetypeId &&
				(row.strHitId.empty() ? row.strPresentationEventId : row.strHitId) == event.strSourceId)
			{
				break;
			}
		}

		if (cue == document->Cues.end() || cue->ResolvedAssetIds.empty())
		{
			continue;
		}

		if (m_ValtanPreviewSounds.size() >= 16384u)
		{
			m_strValtanPreviewSoundStatus = "Object Sound preview exceeds the 16384 occurrence limit.";
			break;
		}

		VALTAN_PREVIEW_SOUND_OCCURRENCE sound;
		sound.strOccurrenceId = event.strOccurrenceId;
		sound.bCombatObject = true;
		sound.fTimelineStartMs = event.fTimelineStartMs;
		sound.iPlaybackOffsetMs = cue->iPlaybackOffsetMs;
		uint64_t selection = 14695981039346656037ull;

		for (const unsigned char c : sound.strOccurrenceId)
		{
			selection = (selection ^ c) * 1099511628211ull;
		}

		sound.Path =
			CRuntimeAssetRoot::Resolve(cue->ResolvedAssetIds[selection % cue->ResolvedAssetIds.size()]).wstring();
		uint32_t duration = 0u;

		if (!sound.Path.empty() && CGameInstance::Get().Get_SoundDurationMs(sound.Path, duration) &&
			duration > sound.iPlaybackOffsetMs)
		{
			sound.iDurationMs = duration - sound.iPlaybackOffsetMs;
		}
		else
		{
			m_strValtanPreviewSoundStatus =
				"Object Sound source offset is outside the available WAV: " + cue->strSoundEvent;
		}

		// Retain failed/empty occurrences too: a frame must not repeatedly load a bad WAV.
		m_ValtanPreviewSounds.push_back(std::move(sound));
	}
}

// 호출 위치 · CAnimation_Tool::Start_ValtanPatternMasterPreview
// m_bValtanPatternMasterPlaying 조건이 꺼진 경우 또는 m_iValtanPatternMasterItem 값이 m_ValtanPatternMasterPlaylist.size() 이상인 경우 이 단계에서 반환한다. CGameInstance::Get().Stop_SoundCue에 Sound.iHandle를 전달해 해당 음향 재생을 중지한다.
void CAnimation_Tool::Sample_ValtanPatternPreviewSounds(const bool_t bResetTransport)
{
	// 판단 1. m_iValtanPatternMasterItem를 m_ValtanPatternMasterPlaylist의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는
	// 마지막 원소 다음 위치다.
	if (!m_bValtanPatternMasterPlaying || m_iValtanPatternMasterItem >= m_ValtanPatternMasterPlaylist.size())
	{
		return;
	}

	if (m_iValtanPreviewSoundGeneration != m_iValtanPatternSoundDraftGeneration)
	{
		Rebuild_ValtanPatternPreviewSounds();
	}

	const auto& Item = m_ValtanPatternMasterPlaylist[m_iValtanPatternMasterItem];
	const f64_t fClockMs =
		Item.iTimelineStartMs + static_cast<f64_t>(m_fValtanPatternMasterItemElapsedSeconds) * 1000.0;
	const bool_t bReset = bResetTransport || fClockMs < m_fValtanPreviewSoundClockMs;

	Append_ValtanCombatObjectPreviewSounds(bReset);

	for (auto& Sound : m_ValtanPreviewSounds)
	{
		if (bReset)
		{
			if (Sound.iHandle)
			{
				CGameInstance::Get().Stop_SoundCue(Sound.iHandle);
			}

			Sound.iHandle = 0u;
			Sound.bAttempted = false;
		}

		const f64_t fAgeMs = fClockMs - Sound.fTimelineStartMs;

		if (fAgeMs < -0.001 || fAgeMs >= Sound.iDurationMs)
		{
			if (Sound.iHandle)
			{
				CGameInstance::Get().Stop_SoundCue(Sound.iHandle);
			}

			Sound.iHandle = 0u;
			continue;
		}

		const uint32_t iAgeMs = Sound.iPlaybackOffsetMs + static_cast<uint32_t>((std::max)(0.0, fAgeMs));

		if (!Sound.bAttempted)
		{
			Sound.bAttempted = true;
			Sound.iHandle = CGameInstance::Get().Play_SoundCue(
				Sound.Path,
				1.f,
				iAgeMs,
				m_bValtanPatternMasterPaused,
				m_fValtanPatternPreviewSpeed,
				Sound.iPlaybackOffsetMs + Sound.iDurationMs);

			if (!Sound.iHandle)
			{
				m_strValtanPreviewSoundStatus = "Sound preview playback failed: " + Sound.strOccurrenceId + ".";
			}
		}

		if (Sound.iHandle)
		{
			if (m_bValtanPatternMasterPaused &&
				(!m_bValtanPreviewSoundPaused || fClockMs != m_fValtanPreviewSoundClockMs))
			{
				CGameInstance::Get().Seek_SoundCue(Sound.iHandle, iAgeMs);
			}

			CGameInstance::Get().Set_SoundCuePlaybackRate(Sound.iHandle, m_fValtanPatternPreviewSpeed);
			CGameInstance::Get().Pause_SoundCue(Sound.iHandle, m_bValtanPatternMasterPaused);
		}
	}

	m_fValtanPreviewSoundClockMs = fClockMs;
	m_bValtanPreviewSoundPaused = m_bValtanPatternMasterPaused;
}

// m_ValtanPreviewSounds, m_strValtanPreviewSoundStatus를 비우고 m_bValtanPreviewSoundPaused 값을 false로 되돌린다.
void CAnimation_Tool::Reset_ValtanPatternPreviewSounds()
{
	// 판단 1. 미리듣기로 시작한 음원 핸들은 목록을 비우기 전에 정지한다. 세대와 시계도 초기화하므로 다음 재생이 지난
	// 회차의 소리를 이어받지 않는다.
	for (const auto& Sound : m_ValtanPreviewSounds)
	{
		if (Sound.iHandle)
		{
			CGameInstance::Get().Stop_SoundCue(Sound.iHandle);
		}
	}

	m_ValtanPreviewSounds.clear();
	m_iValtanPreviewSoundGeneration = 0u;
	m_fValtanPreviewSoundClockMs = -1.0;
	m_bValtanPreviewSoundPaused = false;
	m_strValtanPreviewSoundStatus.clear();
}

// 호출 위치 · CAnimation_Tool::Build_ValtanPatternMasterTimeline
// ePath의 VALTAN_PATTERN_PREVIEW_PATH::NORMAL 분기는 "Normal"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char_t* CAnimation_Tool::ValtanPatternMasterPathName(const VALTAN_PATTERN_PREVIEW_PATH ePath)
{
	// 판단 1. ePath의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_PATTERN_PREVIEW_PATH::NORMAL에는 "Normal"이 대응한다.
	switch (ePath)
	{
	case VALTAN_PATTERN_PREVIEW_PATH::NORMAL:
		return "Normal";
	case VALTAN_PATTERN_PREVIEW_PATH::COUNTER_GROGGY:
		return "Counter Hit -> Groggy";
	case VALTAN_PATTERN_PREVIEW_PATH::WALL_GROGGY:
		return "Wall -> Groggy -> Recovery";
	case VALTAN_PATTERN_PREVIEW_PATH::PART_BREAK:
		return "Wall -> Groggy -> Part Break";
	case VALTAN_PATTERN_PREVIEW_PATH::CAPTURE_SUCCESS:
		return "Capture Success -> Throw";
	default:
		return "Invalid";
	}
}

// 직접 호출 · CAnimation_Tool::Render_ClipChain(Animation_Tool.cpp)
// pModel가 null인 경우 또는 CAnimationTargetService::Resolve_Model() 값이 pModel와 다른 경우 false를 반환한다. staged의 내용을 m_ValtanPatternPreviewPlaylist로 이동해 보관한다. 0.f 값을 m_fValtanPatternPreviewTimelineSeconds에 대응시켜 기록한다.
bool_t CAnimation_Tool::Start_ValtanSequencePreview(
	const shared_ptr<Engine::CModel>& pModel, const size_t iSequenceIndex)
{
	if (nullptr == pModel || CAnimationTargetService::Resolve_Model() != pModel)
	{
		m_strValtanPatternPreviewStatus = "Sequence preview start rejected because the animation target changed.";
		return false;
	}

	// 판단 1. iSequenceIndex를 m_ClipSeqs의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iSequenceIndex >= m_ClipSeqs.size())
	{
		return false;
	}

	const CLIP_SEQ& Seq = m_ClipSeqs[iSequenceIndex];

	// 판단 2. Seq.clips에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (Seq.clips.empty())
	{
		m_strValtanPatternPreviewStatus = "Sequence preview start rejected because the sequence has no clips.";
		return false;
	}

	vector<VALTAN_PATTERN_PREVIEW_PLAY_ITEM> staged;
	staged.reserve(Seq.clips.size());

	const uint32_t iStepCount = static_cast<uint32_t>(Seq.clips.size());
	string label = Seq.name.empty() ? std::to_string(Seq.iSkillId) : Seq.name;
	label += " seq" + std::to_string(Seq.iSeqIndex) + " [" + Seq.sMode + "]";

	const bool_t bHasCuts = Seq.cuts.size() == Seq.clips.size();

	for (uint32_t iStep = 0u; iStep < iStepCount; ++iStep)
	{
		VALTAN_PATTERN_PREVIEW_PLAY_ITEM item;
		item.strPatternLabel = label;
		item.iSourceActionId = static_cast<uint32_t>(Seq.iSkillId);
		item.iSequenceIndex = Seq.iSeqIndex;
		item.iSequenceRepeatNumber = 1u;
		item.iSequenceRepeatCount = 1u;
		item.iSourceStepNumber = iStep + 1u;
		item.iSourceStepCount = iStepCount;
		item.strSequenceName = Seq.name;
		item.strSequenceMode = Seq.sMode;
		item.strClipName = Seq.clips[iStep];
		item.iStepNumber = iStep + 1u;
		item.iStepCount = iStepCount;

		if (bHasCuts && std::isfinite(Seq.cuts[iStep]))
		{
			/* The source stage hands over here; a near-zero cut is a stage
			the original skips through instantly. */
			if (Seq.cuts[iStep] < 0.02f)
			{
				continue;
			}

			item.fAuthoredDurationSeconds = Seq.cuts[iStep];
		}
		else
		{
			const auto length = m_ClipLength.find(item.strClipName);

			if (m_ClipLength.end() != length && length->second > 0.f && std::isfinite(length->second))
			{
				item.fAuthoredDurationSeconds = length->second;
			}
		}

		staged.push_back(std::move(item));
	}

	if (staged.empty())
	{
		m_strValtanPatternPreviewStatus = "Sequence preview start rejected because every step is skipped.";
		return false;
	}

	vector<f32_t> durations;
	f32_t total = 0.f;

	if (!Build_ValtanSourcePreviewDurations(pModel, staged, durations, total))
	{
		m_strValtanPatternPreviewStatus = "Source preview has no valid bounded model timeline.";
		return false;
	}

	string handoff;
	(void)Stop_KoukuCompositionPreview(handoff);

	if (m_bKoukuSaydonPatternPreviewPlaying)
	{
		Stop_KoukuSaydonPatternPreview(
			m_KoukuSaydonPatternPreviewModel.lock(),
			"Preview handed to Valtan source sequence.");
	}

	if (m_bValtanPatternMasterPlaying)
	{
		Reset_ValtanPatternMasterPreviewState("Valtan Pattern Master yielded to the read-only source reference.");
	}

	m_ValtanPatternPreviewPlaylist = std::move(staged);
	m_ValtanPatternPreviewDurations = std::move(durations);
	m_fValtanPatternPreviewDurationSeconds = total;
	m_fValtanPatternPreviewTimelineSeconds = 0.f;
	m_iValtanPatternPreviewItem = 0u;
	m_bValtanPatternPreviewPlaying = true;
	m_bValtanPatternPreviewPaused = false;
	m_fValtanPatternPreviewElapsedSeconds = 0.f;
	m_ValtanPatternPreviewModel = pModel;
	m_iValtanPatternPreviewTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	m_iValtanSequenceSelected = static_cast<int32_t>(iSequenceIndex);
	m_fValtanPatternHitTimelineBaseSeconds = 0.f;
	m_strValtanPatternPreviewStatus = "Playing source sequence " + label + ".";

	return Activate_ValtanPatternPreviewItem(pModel);
}

// 직접 호출 · CAnimation_Tool::Render_ValtanPatternPreview(Animation_Tool_ValtanPanels.cpp)
// pModel가 null인 경우 또는 CAnimationTargetService::Resolve_Model() 값이 pModel와 다른 경우 false를 반환한다. staged의 내용을 m_ValtanPatternPreviewPlaylist로 이동해 보관한다. 0.f 값을 m_fValtanPatternPreviewTimelineSeconds에 대응시켜 기록한다.
bool_t CAnimation_Tool::Start_ValtanPatternPreview(
	const shared_ptr<Engine::CModel>& pModel, const uint32_t iFirstPattern, const uint32_t iLastPattern)
{
	if (nullptr == pModel || CAnimationTargetService::Resolve_Model() != pModel)
	{
		m_strValtanPatternPreviewStatus = "Pattern preview start rejected because the animation target changed.";
		return false;
	}

	vector<VALTAN_PATTERN_PREVIEW_PLAY_ITEM> staged;
	string status;

	// 판단 1. Build_ValtanSourcePreviewDurations도 staged를 사용하므로 먼저 Build_Playlist의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!CValtanPatternPreviewDocument::Build_Playlist(
			m_ValtanPatternPreviewDocument,
			iFirstPattern,
			iLastPattern,
			staged,
			status))
	{
		m_strValtanPatternPreviewStatus = "Pattern preview start rejected; current pose preserved: " + status;
		return false;
	}

	vector<f32_t> durations;
	f32_t total = 0.f;

	if (!Build_ValtanSourcePreviewDurations(pModel, staged, durations, total))
	{
		m_strValtanPatternPreviewStatus = "Source preview has no valid bounded model timeline.";
		return false;
	}

	string handoff;
	(void)Stop_KoukuCompositionPreview(handoff);

	if (m_bKoukuSaydonPatternPreviewPlaying)
	{
		Stop_KoukuSaydonPatternPreview(
			m_KoukuSaydonPatternPreviewModel.lock(),
			"Preview handed to Valtan source sequence.");
	}

	if (m_bValtanPatternMasterPlaying)
	{
		Reset_ValtanPatternMasterPreviewState("Valtan Pattern Master yielded to the read-only source reference.");
	}

	m_ValtanPatternPreviewPlaylist = std::move(staged);
	m_ValtanPatternPreviewDurations = std::move(durations);
	m_fValtanPatternPreviewDurationSeconds = total;
	m_fValtanPatternPreviewTimelineSeconds = 0.f;
	m_iValtanPatternPreviewItem = 0u;
	m_bValtanPatternPreviewPlaying = true;
	m_bValtanPatternPreviewPaused = false;
	m_fValtanPatternPreviewElapsedSeconds = 0.f;
	m_ValtanPatternPreviewModel = pModel;
	m_iValtanPatternPreviewTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	m_iValtanSequenceSelected = -1;
	m_fValtanPatternHitTimelineBaseSeconds = 0.f;
	m_strValtanPatternPreviewStatus = status;

	return Activate_ValtanPatternPreviewItem(pModel);
}

static void Append_SkippedClipStatus(string& skippedStatus, const string& reason)
{
	if (!skippedStatus.empty())
	{
		skippedStatus += " ";
	}

	skippedStatus += reason;
}

// durations의 내용을 m_ValtanPatternPreviewDurations로 이동해 보관한다. 0.f 값을 m_fValtanPatternPreviewTimelineSeconds에 대응시켜 기록한다.
bool_t CAnimation_Tool::Activate_ValtanPatternPreviewItem(const shared_ptr<Engine::CModel>& pModel)
{
	vector<f32_t> durations;
	f32_t total = 0.f;

	if (!Build_ValtanSourcePreviewDurations(pModel, m_ValtanPatternPreviewPlaylist, durations, total))
	{
		return false;
	}

	m_ValtanPatternPreviewDurations = std::move(durations);
	m_fValtanPatternPreviewDurationSeconds = total;
	m_fValtanPatternPreviewTimelineSeconds = 0.f;

	for (size_t i = 0; i < m_iValtanPatternPreviewItem && i < m_ValtanPatternPreviewDurations.size(); ++i)
	{
		m_fValtanPatternPreviewTimelineSeconds += m_ValtanPatternPreviewDurations[i];
	}

	constexpr f32_t PATTERN_MARKER_DURATION_SECONDS = 0.45f;
	string skippedStatus;

	while (m_bValtanPatternPreviewPlaying && m_iValtanPatternPreviewItem < m_ValtanPatternPreviewPlaylist.size())
	{
		const VALTAN_PATTERN_PREVIEW_PLAY_ITEM& Item = m_ValtanPatternPreviewPlaylist[m_iValtanPatternPreviewItem];

		m_fValtanPatternPreviewElapsedSeconds = 0.f;
		m_fValtanPatternPreviewItemDurationSeconds = 0.f;
		m_bValtanPatternPreviewPaused = false;

		if (Item.bPatternMarker)
		{
			if (!pModel->Start_Animation("mesh_idle_battle_1", true))
			{
				Append_SkippedClipStatus(skippedStatus, "Skipped pattern marker because the idle clip is unavailable.");
				++m_iValtanPatternPreviewItem;
				continue;
			}

			m_bLoop = true;
			m_fValtanPatternPreviewItemDurationSeconds = PATTERN_MARKER_DURATION_SECONDS;
			pModel->Set_AnimationSpeed(m_fValtanPatternPreviewSpeed);
			m_strValtanPatternPreviewStatus = skippedStatus;

			if (!m_strValtanPatternPreviewStatus.empty())
			{
				m_strValtanPatternPreviewStatus += " ";
			}

			m_strValtanPatternPreviewStatus += "Pattern " + std::to_string(Item.iPatternNumber) + " step " +
											   std::to_string(Item.iStepNumber) + "/" +
											   std::to_string(Item.iStepCount) + " marker started for 450 ms.";
			return Sample_ValtanPatternPreviewPose(pModel);
		}

		if (!Start_PreviewClip(pModel, Item.strClipName.c_str(), false, m_fPreviewBlendSeconds))
		{
			Append_SkippedClipStatus(
				skippedStatus,
				"Skipped unavailable clip without stopping Play All: " + Item.strClipName + ".");
			++m_iValtanPatternPreviewItem;
			continue;
		}

		const uint32_t AnimationIndex = pModel->Get_CurrentAnimIndex();
		f32_t Position = 0.f;
		f32_t DurationTicks = 0.f;
		const f32_t TickRate = pModel->Get_AnimationTickPerSecond(AnimationIndex);

		// 판단 1. TickRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(TickRate) || TickRate <= 0.f ||
			!pModel->Get_AnimationProgress(AnimationIndex, Position, DurationTicks) || !std::isfinite(DurationTicks) ||
			DurationTicks <= 0.f)
		{
			Append_SkippedClipStatus(
				skippedStatus,
				"Skipped clip with invalid native duration without stopping Play All: " + Item.strClipName + ".");
			++m_iValtanPatternPreviewItem;
			continue;
		}

		const f32_t NativeDurationSeconds = DurationTicks / TickRate;

		if (!std::isfinite(NativeDurationSeconds) || NativeDurationSeconds <= 0.f)
		{
			Append_SkippedClipStatus(
				skippedStatus,
				"Skipped clip with invalid native duration without stopping Play All: " + Item.strClipName + ".");
			++m_iValtanPatternPreviewItem;
			continue;
		}

		f32_t fItemDurationSeconds = NativeDurationSeconds;
		bool_t bLoopClip = false;
		string durationNote = " started for its full native duration (";

		if (Item.fAuthoredDurationSeconds > 0.f)
		{
			fItemDurationSeconds = Item.fAuthoredDurationSeconds;
			bLoopClip = Item.fAuthoredDurationSeconds > NativeDurationSeconds + 0.001f;
			durationNote =
				bLoopClip ? " started looping for its source stage length (" : " started for its source stage length (";

			if (bLoopClip && !Start_PreviewClip(pModel, Item.strClipName.c_str(), true, m_fPreviewBlendSeconds))
			{
				Append_SkippedClipStatus(
					skippedStatus,
					"Skipped unavailable clip without stopping Play All: " + Item.strClipName + ".");
				++m_iValtanPatternPreviewItem;
				continue;
			}
		}

		m_bLoop = bLoopClip;
		m_fValtanPatternPreviewItemDurationSeconds = fItemDurationSeconds;
		pModel->Set_AnimationSpeed(m_fValtanPatternPreviewSpeed);
		m_strValtanPatternPreviewStatus = skippedStatus;

		if (!m_strValtanPatternPreviewStatus.empty())
		{
			m_strValtanPatternPreviewStatus += " ";
		}

		m_strValtanPatternPreviewStatus += "Pattern " + std::to_string(Item.iPatternNumber) + " step " +
										   std::to_string(Item.iStepNumber) + "/" + std::to_string(Item.iStepCount) +
										   durationNote + std::to_string(fItemDurationSeconds) + " s).";
		return Sample_ValtanPatternPreviewPose(pModel);
	}

	if (!skippedStatus.empty())
	{
		skippedStatus += " ";
	}

	Stop_ValtanPatternPreview(pModel, skippedStatus + "Pattern preview completed; idle restored.");

	return false;
}

// 호출 위치 · CAnimation_Tool::Advance_ValtanPatternPreview
// selected 값이 m_ValtanPatternPreviewPlaylist.size() 이상인 경우 false를 반환한다. 0.f 값을 m_fValtanPatternHitTimelineBaseSeconds에 대응시켜 기록한다.
bool_t CAnimation_Tool::Seek_ValtanPatternPreview(
	const shared_ptr<Engine::CModel>& pModel, const f32_t fTimelineSeconds, const bool_t bPause)
{
	// 판단 1. fTimelineSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bValtanPatternPreviewPlaying || !pModel || pModel != m_ValtanPatternPreviewModel.lock() ||
		pModel != CAnimationTargetService::Resolve_Model() ||
		m_iValtanPatternPreviewTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
		m_ValtanPatternPreviewDurations.size() != m_ValtanPatternPreviewPlaylist.size() ||
		!std::isfinite(fTimelineSeconds) || fTimelineSeconds < 0.f)
	{
		return false;
	}

	const auto clock = (std::min)(fTimelineSeconds, m_fValtanPatternPreviewDurationSeconds);
	f32_t start = 0.f;
	size_t selected = m_ValtanPatternPreviewPlaylist.size();

	for (size_t i = 0; i < m_ValtanPatternPreviewDurations.size(); ++i)
	{
		const auto duration = m_ValtanPatternPreviewDurations[i];

		if (duration > 0.f &&
			(clock < start + duration || start + duration >= m_fValtanPatternPreviewDurationSeconds - .000001f))
		{
			selected = i;
			break;
		}

		start += duration;
	}

	// 판단 2. selected를 m_ValtanPatternPreviewPlaylist의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (selected >= m_ValtanPatternPreviewPlaylist.size())
	{
		return false;
	}

	if (selected != m_iValtanPatternPreviewItem)
	{
		m_iValtanPatternPreviewItem = selected;

		if (!Activate_ValtanPatternPreviewItem(pModel))
		{
			return false;
		}
	}

	m_fValtanPatternPreviewTimelineSeconds = clock;
	m_fValtanPatternPreviewElapsedSeconds = (std::max)(0.f, clock - start);
	m_fValtanPatternPreviewItemDurationSeconds = m_ValtanPatternPreviewDurations[selected];
	m_bValtanPatternPreviewPaused = bPause || clock >= m_fValtanPatternPreviewDurationSeconds;
	// Rebuild the source-sequence hit clock on arbitrary backward/forward seeks.
	m_fValtanPatternHitTimelineBaseSeconds = 0.f;

	const auto& current = m_ValtanPatternPreviewPlaylist[selected];

	for (auto i = selected; i > 0u; --i)
	{
		const auto& previous = m_ValtanPatternPreviewPlaylist[i - 1u];

		if (previous.bPatternMarker || current.bPatternMarker || previous.iPatternNumber != current.iPatternNumber ||
			previous.iSourceActionId != current.iSourceActionId || previous.iSequenceIndex != current.iSequenceIndex ||
			previous.iSequenceRepeatNumber != current.iSequenceRepeatNumber)
		{
			break;
		}

		m_fValtanPatternHitTimelineBaseSeconds += m_ValtanPatternPreviewDurations[i - 1u];
	}

	if (!Sample_ValtanPatternPreviewPose(pModel))
	{
		return false;
	}

	Update_ValtanPatternHitAreaPreview();

	return true;
}

// 모델과 현재 재생목록 항목을 확인하고 기록한 경과 초를 클립 틱으로 바꿔 발탄의 현재 자세를 샘플링한다. 반복 항목은 원본 길이로 시간을 감는다.
bool_t CAnimation_Tool::Sample_ValtanPatternPreviewPose(const shared_ptr<Engine::CModel>& pModel)
{
	// 판단 1. m_iValtanPatternPreviewItem를 m_ValtanPatternPreviewPlaylist의 첨자로 쓰기 전에 유효 범위인지 확인한다.
	// size()는 마지막 원소 다음 위치다.
	if (!pModel || m_iValtanPatternPreviewItem >= m_ValtanPatternPreviewPlaylist.size())
	{
		return false;
	}

	const auto index = pModel->Get_CurrentAnimIndex();
	f32_t position = 0.f, ticks = 0.f;
	const auto rate = pModel->Get_AnimationTickPerSecond(index);

	// 판단 2. rate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(rate) || rate <= 0.f || !pModel->Get_AnimationProgress(index, position, ticks) ||
		!std::isfinite(ticks) || ticks <= 0.f)
	{
		return false;
	}

	const auto native = ticks / rate;
	const auto& item = m_ValtanPatternPreviewPlaylist[m_iValtanPatternPreviewItem];
	const bool loop = item.bPatternMarker || item.fAuthoredDurationSeconds > native + .001f;
	const auto seconds = loop ? std::fmod(m_fValtanPatternPreviewElapsedSeconds, native)
							  : (std::min)(m_fValtanPatternPreviewElapsedSeconds, native);

	pModel->Skip_Blend();
	pModel->Set_AnimPaused(true);

	if (!pModel->Set_AnimTrackPosition(index, seconds * rate))
	{
		return false;
	}

	pModel->Play_Animation(0.f);

	if (m_pPreviewPanel)
	{
		m_pPreviewPanel->Synchronize_PreviewWeapon();
	}

	return true;
}

// m_bValtanPatternPreviewPlaying 조건이 꺼진 경우 이 단계에서 반환한다. 입력 pModel와 next, m_bValtanPatternPreviewPaused를 Seek_ValtanPatternPreview에 전달한다.
void CAnimation_Tool::Advance_ValtanPatternPreview(const shared_ptr<Engine::CModel>& pModel)
{
	if (!m_bValtanPatternPreviewPlaying)
	{
		return;
	}

	f32_t next = 0.f;

	// 판단 1. 현재 항목 끝까지의 구간 길이를 누적하면 다음 항목이 시작되는 재생 시각이 된다. 일시정지 여부는 그대로
	// 넘겨 수동으로 넘긴 뒤 자동으로 재생되지 않게 한다.
	for (size_t i = 0; i <= m_iValtanPatternPreviewItem && i < m_ValtanPatternPreviewDurations.size(); ++i)
	{
		next += m_ValtanPatternPreviewDurations[i];
	}

	(void)Seek_ValtanPatternPreview(pModel, next, m_bValtanPatternPreviewPaused);
}

// m_bLoop를 true로 되돌린다.
void CAnimation_Tool::Stop_ValtanPatternPreview(const shared_ptr<Engine::CModel>& pModel, const string& status)
{
	// 판단 1. pModel의 참조를 얻은 경우에만 멤버 Set_AnimationSpeed에 접근한다.
	if (nullptr != pModel)
	{
		m_bLoop = true;
		pModel->Set_AnimationSpeed(1.f);

		/* Each authoring body names its own idle; an unknown target keeps the
		   product clip so the existing Valtan paths are unchanged. */
		const CUSTOM_CHAIN_PROFILE* pProfile = Find_CustomChainProfile(m_AssetName);
		const char_t* pIdleClip = nullptr != pProfile ? pProfile->pIdleClip : "mesh_idle_battle_1";

		if (!pModel->Start_Animation(pIdleClip, true))
		{
			pModel->Set_AnimPaused(true);
		}
	}

	Reset_ValtanPatternPreviewState(status);
}

// m_ValtanPatternPreviewPlaylist, m_ValtanPatternPreviewDurations를 비우고 m_iValtanPatternPreviewTargetGeneration 값을 0u로 되돌린다.
void CAnimation_Tool::Reset_ValtanPatternPreviewState(const string& status)
{
	m_bValtanPatternPreviewPlaying = false;
	m_bValtanPatternPreviewPaused = false;
	m_iValtanPatternPreviewItem = 0u;
	m_fValtanPatternPreviewElapsedSeconds = 0.f;
	m_fValtanPatternPreviewItemDurationSeconds = 0.f;
	m_ValtanPatternPreviewPlaylist.clear();
	m_ValtanPatternPreviewDurations.clear();
	m_fValtanPatternPreviewTimelineSeconds = 0.f;
	m_fValtanPatternPreviewDurationSeconds = 0.f;
	m_strValtanPatternPreviewStatus = status;
	m_bLoop = true;
	m_ValtanPatternPreviewModel.reset();
	m_iValtanPatternPreviewTargetGeneration = 0u;
	m_fValtanPatternHitTimelineBaseSeconds = 0.f;

	if (const shared_ptr<CValtan> Boss = CAnimationTargetService::Resolve_Boss())
	{
		Boss->Clear_PatternHitAreaPreview();
	}
}

// Boss가 null인 경우 이 단계에서 반환한다.
void CAnimation_Tool::Update_ValtanPatternHitAreaPreview()
{
	const shared_ptr<CValtan> Boss = CAnimationTargetService::Resolve_Boss();

	// 판단 1. Boss의 멤버 Clear_PatternHitAreaPreview에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Boss)
	{
		return;
	}

	// 판단 2. m_iValtanPatternPreviewItem를 m_ValtanPatternPreviewPlaylist의 첨자로 쓰기 전에 유효 범위인지 확인한다.
	// size()는 마지막 원소 다음 위치다.
	if (!m_bValtanPatternPreviewPlaying || m_iValtanPatternPreviewItem >= m_ValtanPatternPreviewPlaylist.size())
	{
		Boss->Clear_PatternHitAreaPreview();
		return;
	}

	const VALTAN_PATTERN_PREVIEW_PLAY_ITEM& Item = m_ValtanPatternPreviewPlaylist[m_iValtanPatternPreviewItem];

	if (Item.bPatternMarker || 0u == Item.iSourceActionId)
	{
		Boss->Clear_PatternHitAreaPreview();
		return;
	}

	if (!m_bValtanEncounterReferenceLoadAttempted)
	{
		m_bValtanEncounterReferenceLoadAttempted = true;
		string status;

		if (!m_ValtanEncounterReference.Load(
				CProjectDataRoot::Resolve(std::filesystem::path(L"Encounters") / L"Valtan" / L"ValtanEncounter.json"),
				status))
		{
			m_ValtanEncounterReference.Clear();
		}
	}

	if (!m_ValtanEncounterReference.Is_Ready())
	{
		return;
	}

	const ENCOUNTER_PATTERN_REFERENCE* pPattern = nullptr;

	for (const ENCOUNTER_PATTERN_REFERENCE& pattern : m_ValtanEncounterReference.Get_Patterns())
	{
		if (std::find(pattern.sourceActionIds.begin(), pattern.sourceActionIds.end(), Item.iSourceActionId) !=
			pattern.sourceActionIds.end())
		{
			pPattern = &pattern;
			break;
		}
	}

	if (nullptr == pPattern)
	{
		Boss->Clear_PatternHitAreaPreview();
		return;
	}

	/* The stage lookup runs on the whole-pattern clock: seconds of finished
	   same-sequence items plus the current item's local elapsed. */
	const f32_t fTimelineMs = (m_fValtanPatternHitTimelineBaseSeconds + m_fValtanPatternPreviewElapsedSeconds) * 1000.f;
	const ENCOUNTER_STAGE_REFERENCE* pStage = nullptr;

	for (const ENCOUNTER_STAGE_REFERENCE& stage : pPattern->stages)
	{
		const f32_t fStartMs = static_cast<f32_t>(stage.iStartOffsetMs);

		if (fTimelineMs >= fStartMs && fTimelineMs < fStartMs + static_cast<f32_t>(stage.iDurationMs))
		{
			pStage = &stage;
			break;
		}
	}

	if (nullptr == pStage)
	{
		Boss->Clear_PatternHitAreaPreview();
		return;
	}

	Boss->Set_PatternHitAreaPreview(
		pStage->actionId,
		(fTimelineMs - static_cast<f32_t>(pStage->iStartOffsetMs)) / 1000.f);
}

NS_END
