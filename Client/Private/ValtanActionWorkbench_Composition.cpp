// 발탄 Pattern 시간축(m_TimelineItems)을 공용 시퀀서의 시간축 사본(COMPOSITION_TIMELINE)으로 옮기고,
// 시퀀서가 낸 선택·드래그·Stage 이동 요청을 기존 발탄 편집 함수(Balance·Sound·Effect 소유 도구)로 적용한다.
// 박스마다 자르기·이동을 허용하는 소유 규칙은 Resolve_TimelineBoxRules 한 곳에서 계산해 표시·미리보기·확정이 같은 값을 쓴다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "ValtanActionWorkbench.h"
#include "ValtanActionWorkbench_EditSupport.h"
#include "CompositionTimeline.h"
#include <cstdio>

using namespace Client::ValtanWorkbenchDetail;

using WORKBENCH = Client::CValtanActionWorkbench;
using LANE = WORKBENCH::TIMELINE_LANE;

// 발탄 행(TIMELINE_LANE) → 공용 트랙이다. 행 순서와 이름은 공용 트랙 표가 정한다.
static constexpr array<Client::COMPOSITION_TRACK, static_cast<size_t>(LANE::COUNT)> LANE_TRACKS = {
	Client::COMPOSITION_TRACK::STAGE,
	Client::COMPOSITION_TRACK::ANIMATION,
	Client::COMPOSITION_TRACK::LOGIC,
	Client::COMPOSITION_TRACK::SUMMON,
	Client::COMPOSITION_TRACK::WORLD,
	Client::COMPOSITION_TRACK::SCENE_PROFILE,
	Client::COMPOSITION_TRACK::EFFECT,
	Client::COMPOSITION_TRACK::COLLIDER,
	Client::COMPOSITION_TRACK::SOUND,
	Client::COMPOSITION_TRACK::CAMERA,
	Client::COMPOSITION_TRACK::LIGHT,
};
static_assert(
	static_cast<size_t>(LANE::STAGE) == 0u && static_cast<size_t>(LANE::LIGHT) == 10u,
	"LANE_TRACKS는 TIMELINE_LANE 선언 순서를 따른다.");

// 64bit FNV-1a. 시간축 행의 내용이 실제로 바뀌었는지만 판단한다(저장 ID나 보안 용도가 아니다).
// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Ensure_CompositionTimeline에서 iValue 값을 읽는다.
struct CONTENT_HASH final
{
	// 대표 호출 위치 · CONTENT_HASH::Mix_String
	// 입력 메모리의 각 바이트를 차례로 섞어 조합 항목의 해시를 갱신한다.
	void Mix(const void* pData, const size_t iSize) noexcept
	{
		const unsigned char* pBytes = static_cast<const unsigned char*>(pData);

		for (size_t i = 0u; i < iSize; ++i)
		{
			iValue = (iValue ^ pBytes[i]) * 1099511628211ull;
		}
	}

	// 호출 위치 · CValtanActionWorkbench::Ensure_CompositionTimeline (strValue에 Pattern.strPatternId 전달)
	// 문자열 데이터를 조합 항목 해시에 반영한다.
	void Mix_String(const string& strValue) noexcept
	{
		Mix(strValue.data(), strValue.size());

		const unsigned char separator = 0xFFu;

		Mix(&separator, 1u);
	}
	uint64_t iValue = 14695981039346656037ull;
};

// 이동한 V2 Effect 박스의 시작 시각을 새 소유 Stage(또는 Animation clip)의 시계로 바꾼다.
// 마우스로 잡은 지점이 아니라 이동한 박스의 시작 시각을 쓴다. 실패하면 원본 binding을 그대로 둔다.
// 호출 위치 · CValtanActionWorkbench::Commit_CompositionMove
// Candidate의 값을 출력 참조 OutBinding로 옮긴다.
static bool_t Project_EffectV2Move(
	const Client::VALTAN_PATTERN_VIEW& Pattern,
	const vector<WORKBENCH::TIMELINE_ITEM>& Items,
	const Client::EFFECT_V2_BINDING& Source,
	const uint32_t StartMs,
	Client::EFFECT_V2_BINDING& OutBinding,
	const Client::VALTAN_STAGE_VIEW*& OutStage,
	string& Status)
{
	const WORKBENCH::TIMELINE_ITEM* StageBox = nullptr;

	for (const auto& Box : Items)
	{
		if (Box.eLane == LANE::STAGE && Box.eOwner == WORKBENCH::DETAIL_OWNER::GAMEPLAY_STAGE &&
			Box.strPatternId == Pattern.strPatternId && StartMs >= Box.iStartMs && StartMs < Box.iEndMs &&
			(!StageBox || Box.iStartMs > StageBox->iStartMs))
		{
			StageBox = &Box;
		}
	}

	// 판단 1. StageBox의 멤버 strStageId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!StageBox || Source.strPatternId != Pattern.strPatternId)
	{
		Status = "V2 drag must begin inside a Stage; the existing binding was preserved.";
		return false;
	}

	const auto Stage = std::find_if(
		Pattern.Stages.begin(),
		Pattern.Stages.end(),
		[&](const auto& Row)
		{
			return Row.strStageId == StageBox->strStageId;
		});

	if (Stage == Pattern.Stages.end() || Stage->strSequenceRole == "WAIT")
	{
		Status = "V2 drag requires an editable non-WAIT Stage; the binding was preserved.";
		return false;
	}

	auto Candidate = Source;
	Candidate.strStageId = Stage->strStageId;
	Candidate.strActionId = Stage->strActionId;

	if (Source.eClockBasis == Client::EFFECT_V2_CLOCK_BASIS::STAGE)
	{
		Candidate.iStartMs = StartMs - StageBox->iStartMs;
		Candidate.strClipOccurrenceId.clear();
	}
	else if (Source.eClockBasis == Client::EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE)
	{
		const WORKBENCH::TIMELINE_ITEM* ClipBox = nullptr;

		for (const auto& Box : Items)
		{
			if (Box.eLane == LANE::ANIMATION && Box.eOwner == WORKBENCH::DETAIL_OWNER::ANIMATION &&
				Box.strPatternId == Pattern.strPatternId && Box.strStageId == Stage->strStageId &&
				StartMs >= Box.iStartMs && StartMs < Box.iEndMs && (!ClipBox || Box.iStartMs > ClipBox->iStartMs))
			{
				ClipBox = &Box;
			}
		}

		// 판단 2. ClipBox의 멤버 strStableId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!ClipBox)
		{
			Status = "V2 Animation-clock drag must begin inside an Animation box; the binding was preserved.";
			return false;
		}

		const auto Clip = std::find_if(
			Stage->ClipOccurrences.begin(),
			Stage->ClipOccurrences.end(),
			[&](const auto& Row)
			{
				return Row.strClipOccurrenceId == ClipBox->strStableId;
			});

		// 판단 3. Clip->fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (Clip == Stage->ClipOccurrences.end() || !std::isfinite(Clip->fPlayRate) || Clip->fPlayRate <= 0.f ||
			(Source.eRepeatPolicy == Client::EFFECT_V2_REPEAT_POLICY::EACH_LOOP && !Clip->bLoop))
		{
			Status = "V2 drag cannot preserve its Animation rate/repeat policy at that target.";
			return false;
		}

		const double SourceMs =
			Clip->iSourceStartMs + static_cast<double>(StartMs - ClipBox->iStartMs) * Clip->fPlayRate;

		if (!std::isfinite(SourceMs) || SourceMs > 600000.0)
		{
			Status = "V2 drag exceeds the source clock bound; the binding was preserved.";
			return false;
		}

		Candidate.iStartMs = static_cast<uint32_t>(std::llround(SourceMs));
		Candidate.strClipOccurrenceId = Clip->strClipOccurrenceId;
	}
	else
	{
		Status = "V2 drag clock basis is invalid.";
		return false;
	}

	OutBinding = std::move(Candidate);
	OutStage = &*Stage;

	return true;
}

// 하한이 상한보다 커도 정의된 결과를 돌려주는 clamp다. 길이 0인 행에서 std::clamp의 전제 위반을 막는다.
// 대표 호출 위치 · CValtanActionWorkbench::Commit_CompositionTrim
static int64_t Clamp_Ordered(const int64_t iValue, const int64_t iLow, const int64_t iHigh) noexcept
{
	return (std::clamp)(iValue, iLow, (std::max)(iLow, iHigh));
}

// 박스 하나의 소유 규칙이다. 원본 cue 포인터는 이번 프레임의 Pattern view와 Sound draft를 차용하므로 같은 프레임 안에서만 쓴다.
// 확정 함수는 아래 종류를 선언 순서대로 확인하며 기존 발탄 시퀀서와 같은 우선순위를 쓴다.
struct Client::CValtanActionWorkbench::TIMELINE_BOX_RULES final
{
	const VALTAN_STAGE_VIEW* pStage = nullptr;
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pEffectCue = nullptr;
	const VALTAN_PATTERN_SOUND_CUE* pSoundCue = nullptr;
	bool_t bEffectRightTrim = false;
	bool_t bSoundTrim = false;
	bool_t bCounterLogic = false;
	bool_t bColliderSchedule = false;
	bool_t bAuxiliaryTimed = false;
	bool_t bAuxiliaryMove = false;
	bool_t bAnimationSourceTrim = false;
	bool_t bStageMove = false;
	bool_t bAnimationMove = false;
	// 현재 승인 상태에서 실제로 허용하는 시작 손잡이·끝 손잡이·이동이다.
	bool_t bStartTrim = false;
	bool_t bEndTrim = false;
	bool_t bMove = false;
};

NS_BEGIN(Client)
// 드래그 중인 박스가 보일 구간을 확정과 같은 규칙으로 계산한다. Collider 끝점은 Balance draft에서 다시 확인한다.
// 가상 호출 경로 · ICompositionSequencerHost::Preview_CompositionDrag(CompositionSequencer.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool CValtanActionWorkbench::Preview_CompositionDrag(
	const COMPOSITION_DRAG& drag, COMPOSITION_DRAG_PREVIEW& outPreview, string& outStatus)
{
	const COMPOSITION_FRAME_INPUT& Input = m_CompositionInput;

	if (nullptr == Input.pPattern)
	{
		outStatus = "The Pattern changed during the timeline drag; previous timing preserved.";
		return false;
	}

	if (COMPOSITION_DRAG_MODE::MOVE_SELECTION == drag.eMode)
	{
		// 선택 전체는 같은 차이만큼 움직여 보인다. 실제 이동 범위는 놓을 때 Move_SelectedBoxes가 검증한다.
		outPreview.iMoveDeltaMs = drag.iDeltaMs;
		return true;
	}

	const TIMELINE_ITEM* const pItem = Find_CompositionItem(drag.strBoxId, COMPOSITION_TRACK::STAGE == drag.eTrack);

	// 판단 1. pItem의 멤버 iStartMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pItem)
	{
		outStatus = "The timeline box changed during the drag; previous timing preserved.";
		return false;
	}

	const TIMELINE_BOX_RULES Rules = Resolve_TimelineBoxRules(Input, *pItem);
	const CompositionTimeline::BOX_TIME_WINDOW Origin{
		pItem->iStartMs,
		static_cast<int64_t>(pItem->iEndMs) - pItem->iStartMs};
	CompositionTimeline::BOX_TIME_WINDOW Shown = Origin;

	switch (drag.eMode)
	{
	case COMPOSITION_DRAG_MODE::MOVE:
		Shown = CompositionTimeline::Update_BoxWindow(
			CompositionTimeline::BoxGesture::MOVE,
			Origin,
			drag.iDeltaMs,
			CompositionTimeline::BOX_TIME_POLICY::FREE_PREVIEW);
		break;
	case COMPOSITION_DRAG_MODE::TRIM_START:
	case COMPOSITION_DRAG_MODE::TRIM_END:
	{
		// Collider 끝점은 Stage 내부 시각이다. 끝점을 읽을 수 없으면 기존 시각을 지키고 드래그를 취소한다.
		if (Rules.bColliderSchedule && nullptr != m_pBalanceTool)
		{
			CBalanceTool::PATTERN_STAGE_EDIT Draft;
			uint32_t iFirstMs = 0u;
			uint32_t iLastMs = 0u;

			if (!m_pBalanceTool->Get_ValtanStageDraft(pItem->strPatternId, pItem->strStageId, Draft, outStatus) ||
				!ResolveValtanColliderScheduleEndpoints(Draft, iFirstMs, iLastMs, outStatus))
			{
				return false;
			}
		}

		const CompositionTimeline::BoxGesture Gesture = COMPOSITION_DRAG_MODE::TRIM_START == drag.eMode
															? CompositionTimeline::BoxGesture::TRIM_START
															: CompositionTimeline::BoxGesture::TRIM_END;

		Shown = CompositionTimeline::Update_BoxWindow(
			Gesture,
			Origin,
			drag.iDeltaMs,
			Rules.bAnimationSourceTrim ? CompositionTimeline::BOX_TIME_POLICY::TRIM_SOURCE_IN
									   : CompositionTimeline::BOX_TIME_POLICY::FREE_PREVIEW);
		break;
	}
	case COMPOSITION_DRAG_MODE::RESIZE_STAGE:
		// Stage 끝 경계는 확정(ApplyStageClockPolicy)과 같이 1..120000ms로 제한한다.
		Shown.durationMs = (std::clamp)(Origin.durationMs + drag.iDeltaMs, int64_t{1}, int64_t{120000});
		break;
	default:
		outStatus = "This timeline drag is not supported here; previous timing preserved.";
		return false;
	}

	outPreview.iStartMs = (std::max)(int64_t{0}, Shown.startMs);
	outPreview.iDurationMs = Shown.durationMs;

	return true;
}

// 행 종류·소유 Stage·원본 cue와 승인 값으로 자르기·이동 가능 여부를 정한다. 문서는 바꾸지 않는다.
Client::CValtanActionWorkbench::TIMELINE_BOX_RULES CValtanActionWorkbench::Resolve_TimelineBoxRules(
	const COMPOSITION_FRAME_INPUT& Input, const TIMELINE_ITEM& Item) const
{
	TIMELINE_BOX_RULES Rules;

	if (nullptr == Input.pPattern)
	{
		return Rules;
	}

	const VALTAN_PATTERN_VIEW& Pattern = *Input.pPattern;
	const auto Stage = std::find_if(
		Pattern.Stages.begin(),
		Pattern.Stages.end(),
		[&Item](const VALTAN_STAGE_VIEW& Candidate)
		{
			return Candidate.strStageId == Item.strStageId;
		});

	if (Stage != Pattern.Stages.end())
	{
		Rules.pStage = &*Stage;
	}

	const bool_t bStageFound = nullptr != Rules.pStage;

	if (DETAIL_OWNER::EFFECT == Item.eOwner && bStageFound)
	{
		const auto Cue = std::find_if(
			Rules.pStage->ProductCues.begin(),
			Rules.pStage->ProductCues.end(),
			[&Item](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Candidate)
			{
				return Candidate.strOccurrenceId == Item.strStableId;
			});

		if (Cue != Rules.pStage->ProductCues.end())
		{
			Rules.pEffectCue = &*Cue;
		}
	}

	if (DETAIL_OWNER::SOUND == Item.eOwner && nullptr != Input.pSounds && bStageFound)
	{
		const auto Cue = std::find_if(
			Input.pSounds->Cues.begin(),
			Input.pSounds->Cues.end(),
			[&](const VALTAN_PATTERN_SOUND_CUE& Candidate)
			{
				return Candidate.strOccurrenceId == Item.strStableId &&
					   Candidate.strPatternId == Pattern.strPatternId &&
					   Candidate.strStageId == Rules.pStage->strStageId &&
					   Candidate.strActionId == Rules.pStage->strActionId;
			});

		if (Cue != Input.pSounds->Cues.end())
		{
			Rules.pSoundCue = &*Cue;
		}
	}

	const bool_t bGameplayStage = DETAIL_OWNER::GAMEPLAY_STAGE == Item.eOwner;
	Rules.bEffectRightTrim = nullptr != Rules.pEffectCue &&
							 ("natural" == Rules.pEffectCue->strStopPolicy ||
							  (Rules.pEffectCue->bHasSourceEnd && "cue_end" == Rules.pEffectCue->strStopPolicy)) &&
							 "once" == Rules.pEffectCue->strRepeatPolicy;
	Rules.bSoundTrim = nullptr != Rules.pSoundCue && Item.iEndMs > Item.iStartMs &&
					   VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE == Rules.pSoundCue->eRepeatPolicy;
	Rules.bCounterLogic = bGameplayStage && TIMELINE_LANE::LOGIC == Item.eLane &&
						  Item.strStableId == BuildBranchStableId(Item.strStageId, "COUNTER_HIT");
	Rules.bColliderSchedule = bGameplayStage && TIMELINE_LANE::COLLIDER == Item.eLane && Item.bEditable && bStageFound;

	// pulse 하나는 길이가 없는 한 시점이다. 활성 수명이나 서로 다른 두 pulse가 있어야 양쪽 경계를 따로 조절할 수 있다.
	const bool_t bColliderCanResize = Rules.bColliderSchedule && Item.iEndMs > Item.iStartMs;
	Rules.bAuxiliaryTimed =
		Item.bEditable && (DETAIL_OWNER::SCENE_PROFILE == Item.eOwner || DETAIL_OWNER::LIGHT == Item.eOwner ||
						   (DETAIL_OWNER::CAMERA == Item.eOwner && bStageFound &&
							std::any_of(
								Rules.pStage->CameraInvocations.begin(),
								Rules.pStage->CameraInvocations.end(),
								[&Item](const auto& Camera)
								{
									return Camera.strCameraInvocationId == Item.strStableId;
								})) ||
						   (DETAIL_OWNER::COMBAT_OBJECT == Item.eOwner && TIMELINE_LANE::SUMMON == Item.eLane));
	Rules.bAuxiliaryMove =
		Item.bEditable &&
		(Rules.bAuxiliaryTimed || (bGameplayStage && ((TIMELINE_LANE::STAGE == Item.eLane && 0u != Item.iStartMs) ||
													  string::npos != Item.strStableId.find("/action/"))));
	Rules.bAnimationSourceTrim =
		DETAIL_OWNER::ANIMATION == Item.eOwner && Item.bEditable && !Item.bLoopsToStageEnd && bStageFound;
	Rules.bStageMove = TIMELINE_LANE::STAGE == Item.eLane && bGameplayStage && Item.bEditable &&
					   Pattern.bManualServerTest && bStageFound;
	Rules.bAnimationMove = DETAIL_OWNER::ANIMATION == Item.eOwner && TIMELINE_LANE::ANIMATION == Item.eLane &&
						   Item.bEditable && !Item.bLoopsToStageEnd && bStageFound;

	// 판단 1. 손잡이 소유자다. Stage와 반복 slot은 끝만, 원본 구간을 가진 행은 양쪽을 자른다.
	const bool_t bStartTrimOwner = bColliderCanResize || Rules.bAuxiliaryTimed || Rules.bAnimationSourceTrim ||
								   Rules.bEffectRightTrim || Rules.bSoundTrim;
	const bool_t bTrimOwner =
		(bGameplayStage && (TIMELINE_LANE::STAGE == Item.eLane || Rules.bCounterLogic || bColliderCanResize)) ||
		DETAIL_OWNER::ANIMATION == Item.eOwner || Rules.bEffectRightTrim || Rules.bAuxiliaryTimed || Rules.bSoundTrim;
	const bool_t bBalance = nullptr != m_pBalanceTool;
	const bool_t bTrimAdmitted = Input.bPatternMutationAdmitted && bBalance;
	Rules.bStartTrim = bStartTrimOwner && bTrimAdmitted;
	Rules.bEndTrim = Item.bEditable && bTrimOwner && bTrimAdmitted;

	// 이동은 종류별 소유 도구의 승인이 필요하다. Sound는 Pattern Sound draft가 있어야 한다.
	const bool_t bSoundMoveAdmitted = Input.bMutationAdmitted && nullptr != Input.pSounds;
	Rules.bMove = (Rules.bStageMove && Input.bPatternMutationAdmitted && bBalance) ||
				  (Rules.bAuxiliaryMove && Input.bPatternMutationAdmitted && bBalance) ||
				  (Rules.bAnimationMove && Input.bPatternMutationAdmitted) ||
				  (Rules.bColliderSchedule && Input.bPatternMutationAdmitted && bBalance) ||
				  (Item.bEffectV2Binding && Input.bMutationAdmitted) ||
				  (nullptr != Rules.pEffectCue && Input.bPatternMutationAdmitted) ||
				  (nullptr != Rules.pSoundCue && bSoundMoveAdmitted);

	return Rules;
}

// 문서 세대가 그대로면 시퀀서는 행 배치를 유지하고 진행 중 드래그도 계속한다. 선택·초점·승인 값이 바뀌면 플래그만 다시 칠한다.
void CValtanActionWorkbench::Ensure_CompositionTimeline(const COMPOSITION_FRAME_INPUT& Input)
{
	// 판단 1. 행 세대·표시 상한·Pattern이 바뀌면 내용 해시를 다시 계산해 실제로 달라졌을 때만 문서 세대를
	// 올린다.
	const VALTAN_PATTERN_VIEW& Pattern = *Input.pPattern;
	const bool_t bRowsChanged = m_iCompositionBuildSerial != m_iTimelineBuildSerial ||
								m_iCompositionRenderDurationMs != Input.iRenderDurationMs ||
								m_strCompositionPatternId != Pattern.strPatternId;

	if (bRowsChanged)
	{
		CONTENT_HASH Hash;
		Hash.Mix_String(Pattern.strPatternId);
		Hash.Mix(&Input.iRenderDurationMs, sizeof(Input.iRenderDurationMs));

		for (const TIMELINE_ITEM& Item : m_TimelineItems)
		{
			const unsigned char Kinds[4] = {
				static_cast<unsigned char>(Item.eOwner),
				static_cast<unsigned char>(Item.eLane),
				static_cast<unsigned char>(Item.bEditable ? 1u : 0u),
				static_cast<unsigned char>(Item.bLoopsToStageEnd ? 1u : 0u)};

			Hash.Mix(Kinds, sizeof(Kinds));
			Hash.Mix(&Item.iStartMs, sizeof(Item.iStartMs));
			Hash.Mix(&Item.iEndMs, sizeof(Item.iEndMs));
			Hash.Mix_String(Item.strStageId);
			Hash.Mix_String(Item.strStableId);
			Hash.Mix_String(Item.strAssetId);
			Hash.Mix_String(Item.strLabel);
		}

		if (Hash.iValue != m_iCompositionContentHash || m_CompositionTimeline.strItemId.empty())
		{
			++m_iCompositionDocumentRevision;
		}

		m_iCompositionContentHash = Hash.iValue;
		m_iCompositionBuildSerial = m_iTimelineBuildSerial;
		m_iCompositionRenderDurationMs = Input.iRenderDurationMs;
		m_strCompositionPatternId = Pattern.strPatternId;
	}

	COMPOSITION_FLAG_KEY& Key = m_CompositionFlagKey;
	const bool_t bFlagsChanged =
		Key.Selection != m_TimelineSelection || Key.strFocusPatternId != m_strSelectedPatternId ||
		Key.strFocusStageId != m_strSelectedStageId || Key.strFocusStableId != m_strSelectedStableId ||
		Key.eFocusOwner != m_eDetailOwner || Key.bMutationAdmitted != Input.bMutationAdmitted ||
		Key.bPatternMutationAdmitted != Input.bPatternMutationAdmitted ||
		Key.bHasSounds != (nullptr != Input.pSounds) || Key.bManualTest != Pattern.bManualServerTest;

	if (!bRowsChanged && !bFlagsChanged)
	{
		return;
	}

	Key.Selection = m_TimelineSelection;
	Key.strFocusPatternId = m_strSelectedPatternId;
	Key.strFocusStageId = m_strSelectedStageId;
	Key.strFocusStableId = m_strSelectedStableId;
	Key.eFocusOwner = m_eDetailOwner;
	Key.bMutationAdmitted = Input.bMutationAdmitted;
	Key.bPatternMutationAdmitted = Input.bPatternMutationAdmitted;
	Key.bHasSounds = nullptr != Input.pSounds;
	Key.bManualTest = Pattern.bManualServerTest;
	Build_CompositionTimeline(Input);
}

// m_TimelineItems를 순서대로 공용 Stage·박스로 옮긴다. 같은 문서 세대에서는 항상 같은 순서로 만든다
// (시퀀서의 행 배치가 박스 순번을 차용한다). 표시 상한 밖에서 시작하는 행은 싣지 않는다.
void CValtanActionWorkbench::Build_CompositionTimeline(const COMPOSITION_FRAME_INPUT& Input)
{
	const VALTAN_PATTERN_VIEW& Pattern = *Input.pPattern;
	COMPOSITION_TIMELINE& Timeline = m_CompositionTimeline;
	Timeline.Clear();
	m_CompositionBoxItems.clear();
	m_CompositionStageItems.clear();
	Timeline.eCategory = COMPOSITION_CATEGORY::BOSS_VALTAN;
	Timeline.strItemId = Pattern.strPatternId;
	Timeline.strItemLabel = Pattern.strPatternId;
	Timeline.iDurationMs = Input.iRenderDurationMs;
	Timeline.iDocumentRevision = m_iCompositionDocumentRevision;

	// 선택 표시는 기존 발탄 규칙을 따른다. 여러 박스 선택이 있으면 선택 집합을, 없으면 상세 대상(focus)을 칠한다.
	// 상세 대상이 Stage이면 그 Stage의 Animation 박스를 함께 강조한다.
	const SEQUENCER_BOX_VIEW<DETAIL_OWNER> Focus = Read_SelectedBox();
	const size_t iSelectedCount = m_TimelineSelection.size();
	const auto SelectionFlags = [&](const TIMELINE_ITEM& Item, const TIMELINE_BOX_RULES& Rules)
	{
		uint32_t iFlags = 0u;
		const SEQUENCER_BOX_VIEW<DETAIL_OWNER> Row{Item.eOwner, Item.strStableId, Item.strPatternId, Item.strStageId};
		bool_t bSelected = false;

		if (0u != iSelectedCount)
		{
			bSelected = Is_TimelineBoxSelected(Item);
		}
		else if (Row == Focus)
		{
			bSelected = true;
		}
		else if (
			TIMELINE_LANE::ANIMATION == Item.eLane && Row.documentId == Focus.documentId &&
			Row.stageId == Focus.stageId && Focus.Matches(DETAIL_OWNER::GAMEPLAY_STAGE, Row.stageId))
		{
			iFlags |= COMPOSITION_BOX_HIGHLIGHTED;
		}

		if (bSelected)
		{
			iFlags |= COMPOSITION_BOX_SELECTED;
		}

		// 이미 고른 여러 박스 중 옮길 수 있는 하나를 잡으면 선택 전체를 옮긴다. 손잡이는 그 박스 하나를 자른다.
		if (CompositionTimeline::Keep_BoxSelection(
				false,
				Rules.bMove,
				iSelectedCount,
				0u != iSelectedCount && bSelected))
		{
			iFlags |= COMPOSITION_BOX_MOVES_SELECTION;
		}

		return iFlags;
	};

	unordered_set<string> UsedIds;
	char Range[64]{};

	for (size_t iItem = 0u; iItem < m_TimelineItems.size(); ++iItem)
	{
		const TIMELINE_ITEM& Item = m_TimelineItems[iItem];
		const size_t iLane = static_cast<size_t>(Item.eLane);

		if (iLane >= LANE_TRACKS.size() || Item.iStartMs > Input.iRenderDurationMs)
		{
			continue;
		}

		const uint32_t iEndMs = (std::max)(Item.iStartMs, (std::min)(Item.iEndMs, Input.iRenderDurationMs));
		const TIMELINE_BOX_RULES Rules = Resolve_TimelineBoxRules(Input, Item);
		uint32_t iFlags = SelectionFlags(Item, Rules);
		std::snprintf(Range, sizeof(Range), "\n%u - %u ms", Item.iStartMs, Item.iEndMs);

		if (TIMELINE_LANE::STAGE == Item.eLane)
		{
			COMPOSITION_STAGE& Stage = Timeline.Stages.emplace_back();
			Stage.strStageId = Item.strStageId;
			Stage.strLabel = Item.strStageId;
			Stage.strTooltip = Item.strLabel + Range;
			Stage.iStartMs = Item.iStartMs;
			Stage.iDurationMs = iEndMs - Item.iStartMs;

			if (Rules.bEndTrim)
			{
				iFlags |= COMPOSITION_STAGE_RESIZABLE;
			}

			if (Rules.bMove)
			{
				iFlags |= COMPOSITION_STAGE_MOVABLE;
			}

			Stage.iFlags = iFlags & ~COMPOSITION_BOX_HIGHLIGHTED;
			m_CompositionStageItems.push_back(iItem);
			continue;
		}

		COMPOSITION_BOX& Box = Timeline.Boxes.emplace_back();

		// 상세 대상 키(소유자·Stage·stable ID)로 박스 ID를 만든다. 같은 키가 또 나오면 행 번호를 붙여 구분한다.
		string strId = std::to_string(static_cast<int>(Item.eOwner)) + "|" + Item.strStageId + "|" + Item.strStableId;

		// 판단 1. UsedIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 UsedIds.insert을 호출한다.
		if (!UsedIds.insert(strId).second)
		{
			strId += "#" + std::to_string(iItem);
			UsedIds.insert(strId);
		}

		Box.strBoxId = std::move(strId);
		Box.eTrack = LANE_TRACKS[iLane];
		Box.strResourceId = Item.strAssetId;
		Box.strStageId = Item.strStageId;
		Box.strLabel =
			TIMELINE_LANE::ANIMATION == Item.eLane && !Item.strAssetId.empty() ? Item.strAssetId : Item.strLabel;
		Box.strTooltip = Item.strLabel + Range;
		Box.iStartMs = Item.iStartMs;
		Box.iDurationMs = iEndMs - Item.iStartMs;

		if (!Rules.bStartTrim)
		{
			iFlags |= COMPOSITION_BOX_NO_TRIM_START;
		}

		if (!Rules.bEndTrim)
		{
			iFlags |= COMPOSITION_BOX_NO_TRIM_END;
		}

		if (!Rules.bMove)
		{
			iFlags |= COMPOSITION_BOX_NO_MOVE;
		}

		if (!Rules.bStartTrim && !Rules.bEndTrim && !Rules.bMove)
		{
			iFlags |= COMPOSITION_BOX_READ_ONLY;
		}

		Box.iFlags = iFlags;
		m_CompositionBoxItems.push_back(iItem);
	}
}

// 호출 위치 · CValtanActionWorkbench::Preview_CompositionDrag
// 식별 키에 해당하는 조합 항목을 현재 문서에서 찾는다.
const Client::CValtanActionWorkbench::TIMELINE_ITEM* CValtanActionWorkbench::Find_CompositionItem(
	const string& strId, const bool_t bStage) const
{
	// 판단 1. 단계와 개별 박스는 다른 행 목록에 저장된다. 안정 ID로 찾은 뒤 매핑된 인덱스가 현재 타임라인 범위 안에
	// 있을 때만 행을 반환한다.
	if (bStage)
	{
		for (size_t i = 0u; i < m_CompositionTimeline.Stages.size() && i < m_CompositionStageItems.size(); ++i)
		{
			if (m_CompositionTimeline.Stages[i].strStageId == strId &&
				m_CompositionStageItems[i] < m_TimelineItems.size())
			{
				return &m_TimelineItems[m_CompositionStageItems[i]];
			}
		}

		return nullptr;
	}

	for (size_t i = 0u; i < m_CompositionTimeline.Boxes.size() && i < m_CompositionBoxItems.size(); ++i)
	{
		if (m_CompositionTimeline.Boxes[i].strBoxId == strId && m_CompositionBoxItems[i] < m_TimelineItems.size())
		{
			return &m_TimelineItems[m_CompositionBoxItems[i]];
		}
	}

	return nullptr;
}

// 이번 프레임의 시퀀서 요청을 순서대로 적용한다. 문서를 바꾸는 요청(드래그 확정·Stage 순서·재생 위치) 뒤에는
// 나머지 요청을 버린다. 그 요청들은 바뀌기 전 행 번호와 Pattern view를 기준으로 만들어졌기 때문이다.
// 직접 호출 · CValtanActionWorkbench::Render_Timeline(ValtanActionWorkbench_TimelinePanel.cpp)
void CValtanActionWorkbench::Apply_CompositionSequencerEdits(
	const COMPOSITION_FRAME_INPUT& Input,
	const bool_t bLocalPreviewAdmitted,
	const bool_t bSourcePreview,
	const bool_t bCanReorderStages)
{
	const VALTAN_PATTERN_VIEW& Pattern = *Input.pPattern;

	// 판단 1. m_TimelineSelection에 넣을 값은 m_CompositionEdits의 각 항목에서 가져온다.
	for (const COMPOSITION_SEQUENCER_EDIT& Edit : m_CompositionEdits)
	{
		if (Edit.Dispatch_DocumentCommand(*this, m_strStatus))
		{
			return;
		}

		switch (std::get<COMPOSITION_SEQUENCER_EDIT_KIND>(Edit.operation))
		{
		case COMPOSITION_SEQUENCER_EDIT_KIND::SELECT:
			Apply_CompositionSelection(Pattern, Edit);
			break;
		case COMPOSITION_SEQUENCER_EDIT_KIND::COMMIT_DRAG:
		{
			// 판단 1-1. COMPOSITION_DRAG_MODE::MOVE_SELECTION 상태에 들어온 경우의 동작은 Move_SelectedBoxes 호출로 처리한다.
			if (COMPOSITION_DRAG_MODE::MOVE_SELECTION == Edit.Drag.eMode)
			{
				(void)Move_SelectedBoxes(Pattern.strPatternId, Edit.Drag.iDeltaMs, m_strStatus);
				return;
			}

			const TIMELINE_ITEM* const pItem =
				Find_CompositionItem(Edit.Drag.strBoxId, COMPOSITION_TRACK::STAGE == Edit.Drag.eTrack);

			if (nullptr == pItem)
			{
				m_strStatus = "The timeline box changed before the edit; previous timing preserved.";
				return;
			}

			// 편집 함수가 시간축 행을 다시 만들 수 있으므로 행을 값으로 복사해 둔다.
			const TIMELINE_ITEM Item = *pItem;
			const TIMELINE_BOX_RULES Rules = Resolve_TimelineBoxRules(Input, Item);

			if (COMPOSITION_DRAG_MODE::MOVE == Edit.Drag.eMode)
			{
				(void)Commit_CompositionMove(Input, Item, Rules, Edit.Drag);
			}
			else
			{
				(void)Commit_CompositionTrim(Input, Item, Rules, Edit.Drag);
			}

			return;
		}
		case COMPOSITION_SEQUENCER_EDIT_KIND::SELECT_ALL:
		{
			// 화면 행이 아니라 현재 Pattern의 Stage 밖 박스 전체를 고른다. 접힌 행의 박스도 포함한다.
			m_TimelineSelection.clear();

			// 판단 1-2. m_TimelineSelection에 넣을 값은 m_TimelineItems의 각 항목에서 가져온다.
			for (const TIMELINE_ITEM& Item : m_TimelineItems)
			{
				// 판단 1-2-1. 이번 순회가 찾는 패턴 ID는 Pattern다. Item.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (Item.strPatternId != Pattern.strPatternId || TIMELINE_LANE::STAGE == Item.eLane)
				{
					continue;
				}

				const TIMELINE_SELECTION Key = Timeline_SelectionKey(Item);

				if (std::find(m_TimelineSelection.begin(), m_TimelineSelection.end(), Key) == m_TimelineSelection.end())
				{
					m_TimelineSelection.push_back(Key);
				}
			}

			// 판단 1-3. m_TimelineSelection에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (!m_TimelineSelection.empty())
			{
				const TIMELINE_SELECTION& Last = m_TimelineSelection.back();

				m_strSelectedStageId = Last.strStageId;
				m_strSelectedStableId = Last.strStableId;
				m_eDetailOwner = Last.eOwner;
			}

			break;
		}
		case COMPOSITION_SEQUENCER_EDIT_KIND::MOVE_STAGE:
			if (bCanReorderStages)
			{
				(void)Reorder_SelectedStages(Pattern, Edit.iDirection, m_strStatus);
				return;
			}
			break;
		case COMPOSITION_SEQUENCER_EDIT_KIND::SET_CURSOR:
		{
			m_iPlayheadMs = Edit.iCursorMs;

			if (nullptr != m_pAnimationTool && bLocalPreviewAdmitted)
			{
				string Status;

				if (bSourcePreview)
				{
					(void)m_pAnimationTool->Seek_ValtanCompositionSourceSequence(m_iPlayheadMs, true, Status);
				}
				else
				{
					(void)Seek_EffectivePreview(Pattern, m_iPlayheadMs, true, Status);
				}

				m_strStatus = std::move(Status);
			}

			return;
		}
		case COMPOSITION_SEQUENCER_EDIT_KIND::DELETE_SELECTION:
			// Delete는 시간축 위 선택 버튼 줄이, Ctrl+D는 공용 Composition 단축키가 처리한다. 같은 키를 두 번 적용하지 않는다.
			break;
		}
	}
}

// 선택 요청을 기존 발탄 선택 규칙으로 반영한다. 상세 대상(focus)은 Select_Stage가, 선택 집합은 Select_TimelineBox가 정한다.
void CValtanActionWorkbench::Apply_CompositionSelection(
	const VALTAN_PATTERN_VIEW& Pattern, const COMPOSITION_SEQUENCER_EDIT& Edit)
{
	// 빈 곳을 눌렀다. 추가 선택이 아니면 선택과 상세 박스를 비우고 Stage 상세로 돌아간다.
	if (Edit.BoxIds.empty() && Edit.StageIds.empty())
	{
		if (!Edit.bAdditive)
		{
			m_TimelineSelection.clear();
			m_strSelectedStableId.clear();
			m_eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
		}

		return;
	}

	// 추가 선택을 시작할 때 아직 선택 집합이 없으면 지금 상세 대상인 박스를 먼저 넣는다.
	const auto Seed_FromFocus = [this]()
	{
		if (!m_TimelineSelection.empty())
		{
			return;
		}

		const auto Previous = std::find_if(
			m_TimelineItems.begin(),
			m_TimelineItems.end(),
			[this](const TIMELINE_ITEM& Row)
			{
				return Row.strPatternId == m_strSelectedPatternId && Row.strStageId == m_strSelectedStageId &&
					   Row.strStableId == m_strSelectedStableId && Row.eOwner == m_eDetailOwner;
			});

		if (Previous != m_TimelineItems.end())
		{
			m_TimelineSelection.push_back(Timeline_SelectionKey(*Previous));
		}
	};

	// 판단 1. 사각 선택. 빈 곳을 누를 때 이미 비웠거나 Shift로 유지한 선택에 더하고, 마지막 박스로 상세 대상을 맞춘다.
	if (Edit.bMarquee)
	{
		Seed_FromFocus();

		const auto Add = [this](const TIMELINE_ITEM* const pItem)
		{
			if (nullptr == pItem)
			{
				return;
			}

			const TIMELINE_SELECTION Key = Timeline_SelectionKey(*pItem);

			if (std::find(m_TimelineSelection.begin(), m_TimelineSelection.end(), Key) == m_TimelineSelection.end())
			{
				m_TimelineSelection.push_back(Key);
			}
		};

		for (const string& strStageId : Edit.StageIds)
		{
			Add(Find_CompositionItem(strStageId, true));
		}

		for (const string& strBoxId : Edit.BoxIds)
		{
			Add(Find_CompositionItem(strBoxId, false));
		}

		// 판단 1-1. m_TimelineSelection에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!m_TimelineSelection.empty())
		{
			const TIMELINE_SELECTION& Last = m_TimelineSelection.back();

			m_strSelectedStageId = Last.strStageId;
			m_strSelectedStableId = Last.strStableId;
			m_eDetailOwner = Last.eOwner;
		}

		return;
	}

	// 박스·Stage 클릭. 선택 전체 이동을 시작한 누름이면 선택 집합을 그대로 두고 상세 대상만 바꾼다.
	const bool_t bStage = Edit.bFocusIsStage && !Edit.StageIds.empty();
	const string& strId =
		bStage ? Edit.StageIds.front() : (Edit.BoxIds.empty() ? Edit.StageIds.front() : Edit.BoxIds.front());
	const TIMELINE_ITEM* const pItem = Find_CompositionItem(strId, bStage || Edit.BoxIds.empty());

	if (nullptr == pItem)
	{
		return;
	}

	const TIMELINE_ITEM Item = *pItem;
	const bool_t bToggle = Edit.bAdditive;
	const bool_t bKeepGroup = COMPOSITION_DRAG_MODE::MOVE_SELECTION == Edit.Drag.eMode;

	if (bToggle)
	{
		Seed_FromFocus();
	}

	m_bDetailsWindowVisible = true;

	const auto Stage = std::find_if(
		Pattern.Stages.begin(),
		Pattern.Stages.end(),
		[&Item](const VALTAN_STAGE_VIEW& Candidate)
		{
			return Candidate.strStageId == Item.strStageId;
		});

	if (Stage != Pattern.Stages.end())
	{
		Select_Stage(Pattern, *Stage, Item.eOwner, Item.strStableId, true);
	}

	if (!bKeepGroup)
	{
		Select_TimelineBox(Item, bToggle);
	}
}

// 손잡이를 놓았다. 기존 발탄 시퀀서와 같은 우선순위(Sound → 보조 시각 → Collider → Stage 시계 → Animation → Effect)로 확정한다.
bool_t CValtanActionWorkbench::Commit_CompositionTrim(
	const COMPOSITION_FRAME_INPUT& Input,
	const TIMELINE_ITEM& Item,
	const TIMELINE_BOX_RULES& Rules,
	const COMPOSITION_DRAG& Drag)
{
	const VALTAN_PATTERN_VIEW& Pattern = *Input.pPattern;
	const bool_t bStartEdge = COMPOSITION_DRAG_MODE::TRIM_START == Drag.eMode;

	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanStageDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!(bStartEdge ? Rules.bStartTrim : Rules.bEndTrim) || nullptr == m_pBalanceTool)
	{
		m_strStatus = "This box edge cannot be trimmed in the current edit state; previous timing preserved.";
		return false;
	}

	const int64_t iTrimDeltaMs = Drag.iDeltaMs;
	const uint32_t iNewWallMs = static_cast<uint32_t>(
		(std::clamp)(static_cast<int64_t>(Item.iEndMs - Item.iStartMs) + iTrimDeltaMs, int64_t{1}, int64_t{120000}));
	const VALTAN_STAGE_VIEW* const pStage = Rules.pStage;
	const VALTAN_PATTERN_SHAKE_CUE_DOCUMENT* const pShakes = m_bPatternShakesReady ? &m_PatternShakes : nullptr;
	string Status;
	bool_t bApplied = false;

	if (Rules.bSoundTrim && nullptr != pStage && nullptr != Rules.pSoundCue)
	{
		const VALTAN_PATTERN_SOUND_CUE& Cue = *Rules.pSoundCue;
		const uint32_t iOffsetMs = Cue.bHasPlaybackOffset ? Cue.iPlaybackOffsetMs : 0u;
		const int64_t iFirstMs = bStartEdge ? Clamp_Ordered(
												  int64_t(Item.iStartMs) + iTrimDeltaMs,
												  (std::max)(int64_t{0}, int64_t(Item.iStartMs) - iOffsetMs),
												  int64_t(Item.iEndMs) - 1)
											: Item.iStartMs;
		const int64_t iEndMs = bStartEdge
								   ? Item.iEndMs
								   : Clamp_Ordered(int64_t(Item.iEndMs) + iTrimDeltaMs, iFirstMs + 1, int64_t{600000});
		const int64_t iNextOffsetMs = int64_t(iOffsetMs) + iFirstMs - Item.iStartMs;

		if (iNextOffsetMs >= 0 && iNextOffsetMs <= 600000)
		{
			bApplied = Apply_SoundTimelinePlacement(
				Pattern,
				*pStage,
				Cue,
				static_cast<uint32_t>(iFirstMs),
				static_cast<uint32_t>(iNextOffsetMs),
				static_cast<uint32_t>(iEndMs - iFirstMs),
				Status);
		}
	}
	else if (Rules.bAuxiliaryTimed)
	{
		const uint32_t iBeginMs =
			bStartEdge ? static_cast<uint32_t>(
							 Clamp_Ordered(int64_t(Item.iStartMs) + iTrimDeltaMs, int64_t{0}, int64_t(Item.iEndMs) - 1))
					   : Item.iStartMs;
		const uint32_t iEndMs =
			bStartEdge
				? Item.iEndMs
				: static_cast<uint32_t>(
					  Clamp_Ordered(int64_t(Item.iEndMs) + iTrimDeltaMs, int64_t(iBeginMs) + 1, int64_t{600000}));

		bApplied = Apply_AuxiliaryTimelineTiming(Pattern, Item, iBeginMs, iEndMs, true, Status);
	}
	else if (Rules.bColliderSchedule && nullptr != pStage)
	{
		/* 마우스 시각은 Pattern 전체 기준이고 잡은 끝점은 Stage 내부 기준이다.
		   마우스의 이동 차이는 원점과 무관하므로 그 차이만 local 끝점에 더한다. */
		const int64_t iMouseStartMs = (std::min)(Drag.iPointerStartMs, int64_t(Input.iRenderDurationMs));
		const int64_t iMouseEndMs =
			Clamp_Ordered(Drag.iPointerStartMs + iTrimDeltaMs, int64_t{0}, int64_t(Input.iRenderDurationMs));
		CBalanceTool::PATTERN_STAGE_EDIT Draft;
		uint32_t iFirstMs = 0u;
		uint32_t iLastMs = 0u;

		if (m_pBalanceTool->Get_ValtanStageDraft(Item.strPatternId, Item.strStageId, Draft, Status) &&
			ResolveValtanColliderScheduleEndpoints(Draft, iFirstMs, iLastMs, Status))
		{
			const int64_t iRequestedEndpointMs = int64_t(bStartEdge ? iFirstMs : iLastMs) + iMouseEndMs - iMouseStartMs;
			const int64_t iMaximumMs = Draft.hasHitActivation ? int64_t(Draft.durationMs)
															  : (std::max)(int64_t{0}, int64_t(Draft.durationMs) - 1);

			bApplied = ResizeValtanColliderScheduleEndpoint(
						   Draft,
						   bStartEdge,
						   static_cast<uint32_t>(Clamp_Ordered(iRequestedEndpointMs, int64_t{0}, iMaximumMs)),
						   Status) &&
					   SetValtanStageDraftWithSoundDependencyAdmission(
						   m_pAnimationTool,
						   m_pBalanceTool,
						   pShakes,
						   Pattern,
						   *pStage,
						   Draft,
						   Status);
		}
	}
	else if (
		nullptr != pStage && DETAIL_OWNER::GAMEPLAY_STAGE == Item.eOwner &&
		(TIMELINE_LANE::STAGE == Item.eLane || Rules.bCounterLogic))
	{
		CBalanceTool::PATTERN_STAGE_EDIT Draft;
		bApplied = m_pBalanceTool->Get_ValtanStageDraft(Item.strPatternId, Item.strStageId, Draft, Status) &&
				   ApplyStageClockPolicy(Draft, iNewWallMs, Status) &&
				   SetValtanStageDraftWithSoundDependencyAdmission(
					   m_pAnimationTool,
					   m_pBalanceTool,
					   pShakes,
					   Pattern,
					   *pStage,
					   Draft,
					   Status);
	}
	else if (nullptr != pStage && DETAIL_OWNER::ANIMATION == Item.eOwner)
	{
		CBalanceTool::PATTERN_STAGE_EDIT Draft;

		if (m_pBalanceTool->Get_ValtanStageDraft(Item.strPatternId, Item.strStageId, Draft, Status))
		{
			const auto Slot = std::find_if(
				Draft.animationSlots.begin(),
				Draft.animationSlots.end(),
				[&Item](const CBalanceTool::ANIMATION_SLOT_EDIT& Candidate)
				{
					return Candidate.clipOccurrenceId == Item.strStableId;
				});

			if (Draft.animationSlots.end() != Slot && !Slot->repeatUntilStageEnd && std::isfinite(Slot->playRate) &&
				Slot->playRate > 0.0)
			{
				bApplied =
					Trim_AnimationOccurrence(Pattern, *pStage, Item.strStableId, bStartEdge, iTrimDeltaMs, Status);
			}
			else if (Draft.animationSlots.end() != Slot && Slot->repeatUntilStageEnd)
			{
				/* 반복 slot의 끝은 Server Stage 시각이다.
				   따라서 오른쪽 경계 드래그는 Stage box와 같은 시각 정책을 통해 Stage 길이를 수정한다. */
				const auto StageItem = std::find_if(
					m_TimelineItems.begin(),
					m_TimelineItems.end(),
					[&Item](const TIMELINE_ITEM& Candidate)
					{
						return TIMELINE_LANE::STAGE == Candidate.eLane &&
							   DETAIL_OWNER::GAMEPLAY_STAGE == Candidate.eOwner &&
							   Candidate.strPatternId == Item.strPatternId && Candidate.strStageId == Item.strStageId;
					});
				const uint32_t iSlotStageLocalStartMs =
					m_TimelineItems.end() == StageItem || Item.iStartMs < StageItem->iStartMs
						? 0u
						: Item.iStartMs - StageItem->iStartMs;
				const uint64_t iRequestedStageMs = static_cast<uint64_t>(iSlotStageLocalStartMs) + iNewWallMs;
				bApplied = Draft.durationEditable && iRequestedStageMs >= 1u && iRequestedStageMs <= 600000u &&
						   ApplyStageClockPolicy(Draft, static_cast<uint32_t>(iRequestedStageMs), Status) &&
						   SetValtanStageDraftWithSoundDependencyAdmission(
							   m_pAnimationTool,
							   m_pBalanceTool,
							   pShakes,
							   Pattern,
							   *pStage,
							   Draft,
							   Status);

				if (!bApplied && Status.empty())
				{
					Status = "Loop slot right-edge trim requires an editable Stage clock.";
				}
			}
			else
			{
				Status = "Animation right-edge trim requires one finite non-loop occurrence.";
			}
		}
	}
	else if (nullptr != pStage && nullptr != Rules.pEffectCue && Rules.bEffectRightTrim)
	{
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue = *Rules.pEffectCue;
		const auto Clip = std::find_if(
			pStage->ClipOccurrences.begin(),
			pStage->ClipOccurrences.end(),
			[&Cue](const VALTAN_CLIP_OCCURRENCE_VIEW& Candidate)
			{
				return Candidate.strClipOccurrenceId == Cue.strClipOccurrenceId;
			});

		if (0 == iTrimDeltaMs)
		{
			Status = "Effect timing draft is unchanged.";
		}
		else if (
			Cue.bUsesStageClock ||
			(pStage->ClipOccurrences.end() != Clip && std::isfinite(Clip->fPlayRate) && Clip->fPlayRate > 0.f))
		{
			const double dRate = Cue.bUsesStageClock ? 1.0 : static_cast<double>(Clip->fPlayRate);

			if (bStartEdge)
			{
				const uint32_t iOffsetMs = ResolveEffectPlaybackOffsetMs(Cue);
				const int64_t iMinimumStartMs =
					(std::max)(int64_t{0},
							   int64_t(Item.iStartMs) - static_cast<int64_t>(std::floor(iOffsetMs / dRate)));
				const uint32_t iStartMs = static_cast<uint32_t>(
					Clamp_Ordered(int64_t(Item.iStartMs) + iTrimDeltaMs, iMinimumStartMs, int64_t(Item.iEndMs) - 1));
				const int64_t iNextOffsetMs =
					int64_t(iOffsetMs) +
					std::llround(static_cast<double>(int64_t(iStartMs) - int64_t(Item.iStartMs)) * dRate);

				if (iNextOffsetMs < 0 || iNextOffsetMs > 600000)
				{
					Status = "Effect In must remain within 0..600000 ms; the cue was preserved.";
				}
				else if (iStartMs != Item.iStartMs)
				{
					VALTAN_PRODUCT_EFFECT_CUE_VIEW Candidate = Cue;
					Candidate.bHasPlaybackOffset = true;
					Candidate.iPlaybackOffsetMs = static_cast<uint32_t>(iNextOffsetMs);
					string strTargetStageId;
					string strTargetOccurrenceId;
					bApplied = MoveValtanEffectInvocation(
						m_pAnimationTool,
						m_pBalanceTool,
						Pattern,
						*pStage,
						Candidate,
						m_TimelineItems,
						iStartMs,
						strTargetStageId,
						strTargetOccurrenceId,
						Status,
						Item.iEndMs);

					if (bApplied)
					{
						m_strSelectedStageId = strTargetStageId;
						m_strSelectedStableId = strTargetOccurrenceId;
						m_strEffectEditIdentity.clear();
						Status = "Trimmed Effect In to " + std::to_string(iNextOffsetMs) +
								 " ms; Effect Out is unchanged. Save commits this playback window.";
					}
				}
			}
			else
			{
				const uint64_t iRequestedSourceEndMs =
					static_cast<uint64_t>(Cue.iSourceStartMs) +
					static_cast<uint64_t>(std::llround(static_cast<double>(iNewWallMs) * dRate));
				const uint64_t iMinimumSourceEndMs = static_cast<uint64_t>(Cue.iSourceStartMs) + 1u;
				const uint32_t iCandidateSourceEndMs =
					static_cast<uint32_t>((std::clamp)(iRequestedSourceEndMs,
													   iMinimumSourceEndMs,
													   (std::max)(iMinimumSourceEndMs, uint64_t{600000u})));

				bApplied = Apply_EffectOccurrenceTiming(
					Pattern,
					*pStage,
					Cue,
					Cue.iSourceStartMs,
					iCandidateSourceEndMs,
					Status);
			}
		}
		else
		{
			Status = "Effect right-edge trim lost its exact finite source-rate window.";
		}
	}

	if (bApplied)
	{
		if (Rules.bColliderSchedule || Rules.bAuxiliaryTimed || Rules.bEffectRightTrim)
		{
			Refresh_PatternLocalPreviewAfterMutation(&Pattern, Status);
		}

		Invalidate_TimelineCache();
	}

	m_strStatus = std::move(Status);

	return bApplied;
}

// 가운데를 잡아 놓았다. 기존 발탄 시퀀서와 같은 우선순위(Stage → 보조 시각 → Collider → Animation → V2 Effect → Effect → Sound)로 확정한다.
bool_t CValtanActionWorkbench::Commit_CompositionMove(
	const COMPOSITION_FRAME_INPUT& Input,
	const TIMELINE_ITEM& Item,
	const TIMELINE_BOX_RULES& Rules,
	const COMPOSITION_DRAG& Drag)
{
	const VALTAN_PATTERN_VIEW& Pattern = *Input.pPattern;

	if (!Rules.bMove || nullptr == Rules.pStage)
	{
		m_strStatus = "This box cannot be moved in the current edit state; previous timing preserved.";
		return false;
	}

	const VALTAN_STAGE_VIEW& ItemStage = *Rules.pStage;
	const int64_t iWallDeltaMs = Drag.iDeltaMs;
	const int64_t iRenderEndMs = static_cast<int64_t>(Input.iRenderDurationMs);

	/* Pattern 전체 시각의 이동 차이는 Stage 내부 시각의 이동 차이와 같다.
	   타입별 helper가 전체 timing 구간을 해당 Stage 범위에 맞춘다. */
	if (Rules.bStageMove)
	{
		return Move_SelectedStages(Pattern, iWallDeltaMs, m_strStatus);
	}

	if (Rules.bAuxiliaryMove)
	{
		const uint32_t iBeginMs =
			static_cast<uint32_t>((std::clamp)(int64_t(Item.iStartMs) + iWallDeltaMs, int64_t{0}, int64_t{600000}));
		const uint32_t iEndMs = iBeginMs + (Item.iEndMs - Item.iStartMs);
		string Status;
		const bool_t bApplied = Apply_AuxiliaryTimelineTiming(Pattern, Item, iBeginMs, iEndMs, false, Status);

		if (bApplied)
		{
			Invalidate_TimelineCache();
			Refresh_PatternLocalPreviewAfterMutation(&Pattern, Status);
		}

		m_strStatus = std::move(Status);
		return bApplied;
	}

	if (Rules.bColliderSchedule)
	{
		CBalanceTool::PATTERN_STAGE_EDIT Draft;
		string Status;
		const bool_t bApplied =
			m_pBalanceTool->Get_ValtanStageDraft(Item.strPatternId, Item.strStageId, Draft, Status) &&
			TranslateValtanColliderSchedule(Draft, iWallDeltaMs, Status) &&
			SetValtanStageDraftWithSoundDependencyAdmission(
				m_pAnimationTool,
				m_pBalanceTool,
				m_bPatternShakesReady ? &m_PatternShakes : nullptr,
				Pattern,
				ItemStage,
				Draft,
				Status);

		if (bApplied)
		{
			Refresh_PatternLocalPreviewAfterMutation(&Pattern, Status);
		}

		m_strStatus = std::move(Status);
		return bApplied;
	}

	if (Rules.bAnimationMove)
	{
		// 놓은 마우스 위치의 Stage로 옮기고, 그 Stage 안 Animation 중간점들과 비교해 순서를 정한다.
		const uint32_t iDropMs =
			static_cast<uint32_t>(Clamp_Ordered(Drag.iPointerStartMs + iWallDeltaMs, int64_t{0}, iRenderEndMs));
		const TIMELINE_ITEM* pTargetStageItem = nullptr;

		for (const TIMELINE_ITEM& Candidate : m_TimelineItems)
		{
			// 판단 1. 이번 순회가 찾는 패턴 ID는 Item다. Candidate.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (TIMELINE_LANE::STAGE != Candidate.eLane || DETAIL_OWNER::GAMEPLAY_STAGE != Candidate.eOwner ||
				Candidate.strPatternId != Item.strPatternId || iDropMs < Candidate.iStartMs ||
				iDropMs > Candidate.iEndMs)
			{
				continue;
			}

			// 판단 2. 공유 경계에 놓았을 때는 drop 시각에서 시작하는 Stage를 우선한다. 오른쪽으로 옮기면 다음 Stage에 들어간다.
			if (nullptr == pTargetStageItem || Candidate.iStartMs >= pTargetStageItem->iStartMs)
			{
				pTargetStageItem = &Candidate;
			}
		}

		const VALTAN_STAGE_VIEW* pTargetStage = nullptr;

		// 판단 3. pTargetStageItem의 참조를 얻은 경우에만 멤버 strStageId에 접근한다.
		if (nullptr != pTargetStageItem)
		{
			const auto TargetStage = std::find_if(
				Pattern.Stages.begin(),
				Pattern.Stages.end(),
				[pTargetStageItem](const VALTAN_STAGE_VIEW& Stage)
				{
					return Stage.strStageId == pTargetStageItem->strStageId;
				});

			if (Pattern.Stages.end() != TargetStage)
			{
				pTargetStage = &*TargetStage;
			}
		}

		size_t iTargetIndex = 0u;

		for (const TIMELINE_ITEM& Candidate : m_TimelineItems)
		{
			if (nullptr == pTargetStage || TIMELINE_LANE::ANIMATION != Candidate.eLane ||
				DETAIL_OWNER::ANIMATION != Candidate.eOwner || Candidate.strStageId != pTargetStage->strStageId ||
				Candidate.strStableId == Item.strStableId)
			{
				continue;
			}

			const uint32_t iMidpointMs = Candidate.iStartMs + (Candidate.iEndMs - Candidate.iStartMs) / 2u;

			if (iDropMs >= iMidpointMs)
			{
				++iTargetIndex;
			}
		}

		string Status;
		bool_t bApplied = false;

		if (nullptr == pTargetStage)
		{
			Status = "Animation drag must end over one visible Stage clock.";
		}
		else
		{
			bApplied =
				Transfer_AnimationOccurrence(Pattern, ItemStage, *pTargetStage, Item.strStableId, iTargetIndex, Status);
		}

		m_strStatus = std::move(Status);
		return bApplied;
	}

	if (Item.bEffectV2Binding)
	{
		string Status;
		bool_t bApplied = false;
		const auto Snapshot = CEffectV2Catalog::Get().Get_Snapshot();

		const EFFECT_V2_BINDING* const pBinding =
			Snapshot ? ResolveEffectV2Binding(*Snapshot, Item.strStableId, Item.strEffectV2ClipOccurrenceId) : nullptr;

		if (nullptr == pBinding)
		{
			Status = "V2 move lost its exact saved binding row. Load Effect Resources and select the box again.";
		}
		else
		{
			const uint32_t iRequestedStartMs =
				static_cast<uint32_t>(Clamp_Ordered(int64_t(Item.iStartMs) + iWallDeltaMs, int64_t{0}, iRenderEndMs));
			EFFECT_V2_BINDING Candidate;
			const VALTAN_STAGE_VIEW* pTargetStage = nullptr;

			if (Project_EffectV2Move(
					Pattern,
					m_TimelineItems,
					*pBinding,
					iRequestedStartMs,
					Candidate,
					pTargetStage,
					Status) &&
				Validate_EffectV2BindingClock(*pTargetStage, Candidate, Status))
			{
				if (Candidate.strStageId == pBinding->strStageId && Candidate.strActionId == pBinding->strActionId &&
					Candidate.strClipOccurrenceId == pBinding->strClipOccurrenceId &&
					Candidate.iStartMs == pBinding->iStartMs)
				{
					Status = "V2 Effect box start is unchanged.";
				}
				else if (
					CEffectV2Catalog::Get().Stage_MoveBossValtanBinding(
						EFFECT_V2_STAGE_BINDING_KEY::From_Binding(*pBinding),
						Candidate.strStageId,
						Candidate.strActionId,
						Candidate.strClipOccurrenceId,
						Candidate.iStartMs,
						Status))
				{
					bApplied = true;
					m_iEffectV2CatalogRevision = CEffectV2Catalog::Get().Get_Revision();
					m_strSelectedStageId = Candidate.strStageId;
					m_strSelectedStableId = BuildEffectV2BindingStableId(Candidate, Candidate.strClipOccurrenceId);
					m_strEffectV2BindingEditId.clear();
					Refresh_EffectV2LocalPreviewAfterMutation(&Pattern, Status);
				}
			}
		}

		m_strStatus = std::move(Status);
		return bApplied;
	}

	if (nullptr != Rules.pEffectCue)
	{
		const uint32_t iRequestedMs =
			static_cast<uint32_t>(Clamp_Ordered(int64_t(Item.iStartMs) + iWallDeltaMs, int64_t{0}, iRenderEndMs));
		string strTargetStageId;
		string strTargetOccurrenceId;
		string Status;
		const bool_t bApplied = MoveValtanEffectInvocation(
			m_pAnimationTool,
			m_pBalanceTool,
			Pattern,
			ItemStage,
			*Rules.pEffectCue,
			m_TimelineItems,
			iRequestedMs,
			strTargetStageId,
			strTargetOccurrenceId,
			Status);

		if (bApplied)
		{
			m_strSelectedStageId = strTargetStageId;
			m_strSelectedStableId = strTargetOccurrenceId;
			m_strEffectEditIdentity.clear();
			Invalidate_TimelineCache();
		}

		m_strStatus = std::move(Status);
		return bApplied;
	}

	if (nullptr != Rules.pSoundCue)
	{
		const VALTAN_PATTERN_SOUND_CUE& Cue = *Rules.pSoundCue;
		const uint32_t iStartMs =
			static_cast<uint32_t>((std::clamp)(int64_t(Item.iStartMs) + iWallDeltaMs, int64_t{0}, int64_t{600000}));
		string Status;
		const bool_t bApplied = Apply_SoundTimelinePlacement(
			Pattern,
			ItemStage,
			Cue,
			iStartMs,
			Cue.bHasPlaybackOffset ? Cue.iPlaybackOffsetMs : 0u,
			Cue.bHasPlaybackDuration ? optional<uint32_t>{Cue.iPlaybackDurationMs} : nullopt,
			Status);

		m_strSoundStatus = Status;
		m_strStatus = std::move(Status);
		return bApplied;
	}

	return false;
}
NS_END
