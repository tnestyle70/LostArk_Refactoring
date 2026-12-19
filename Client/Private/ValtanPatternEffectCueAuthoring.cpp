// 발탄 이펙트 cue의 편집 권한·원본 리소스·중복 표현을 검증하고 성공한 변경만 편집 트리에 적용한다.

#include "ValtanPatternEffectCueAuthoring.h"
#include "Client_StdDefines.h"
#include <cctype>

NS_BEGIN(ValtanPatternEffectCueAuthoringDetail)
// 대표 호출 위치 · CValtanPatternEffectCueAuthoring::Add
// 이펙트 큐가 속할 발탄 패턴을 식별자로 조회한다.
VALTAN_PATTERN_VIEW* FindPattern(VALTAN_PATTERN_TREE_VIEW& Tree, const string& strPatternId)
{
	// 판단 1. { &Tree.Gimmicks, &Tree.Rotation }의 항목이 조건을 만족하면 Pattern.strPatternId == strPatternId을
	// 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (auto* const pGroup : {&Tree.Gimmicks, &Tree.Rotation})
	{
		const auto Iterator = std::find_if(
			pGroup->begin(),
			pGroup->end(),
			[&strPatternId](const VALTAN_PATTERN_VIEW& Pattern)
			{
				return Pattern.strPatternId == strPatternId;
			});

		if (pGroup->end() != Iterator)
		{
			return &*Iterator;
		}
	}

	return nullptr;
}

// 대표 호출 위치 · CValtanPatternEffectCueAuthoring::Add
// Pattern.Stages에서 strStageId 값이 strStageId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
VALTAN_STAGE_VIEW* FindStage(VALTAN_PATTERN_VIEW& Pattern, const string& strStageId)
{
	const auto Iterator = std::find_if(
		Pattern.Stages.begin(),
		Pattern.Stages.end(),
		[&strStageId](const VALTAN_STAGE_VIEW& Stage)
		{
			return Stage.strStageId == strStageId;
		});

	return Pattern.Stages.end() == Iterator ? nullptr : &*Iterator;
}

// 호출 위치 · ValtanPatternEffectCueAuthoringDetail::ValidateCue
// 편집 중 생성·저장하는 이펙트 큐 식별자가 stable ID 규칙을 따르는지 확인한다.
bool_t IsStableAuthoringId(const string& Value)
{
	return !Value.empty() && Value.size() <= 160u &&
		   std::all_of(
			   Value.begin(),
			   Value.end(),
			   [](const unsigned char Character)
			   {
				   return 0 != std::isalnum(Character) || '_' == Character || '.' == Character || '-' == Character;
			   });
}

// 대표 호출 위치 · CValtanPatternEffectCueAuthoring::Update
// 이펙트 큐의 저작 필드를 대조해 두 표현이 같은 큐인지 검사한다.
bool_t EqualCue(const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Left, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Right)
{
	return Left.strBindingId == Right.strBindingId && Left.strOccurrenceId == Right.strOccurrenceId &&
		   Left.strPatternId == Right.strPatternId && Left.strStageId == Right.strStageId &&
		   Left.strActionId == Right.strActionId && Left.strClipOccurrenceId == Right.strClipOccurrenceId &&
		   Left.strEffectAssetId == Right.strEffectAssetId && Left.strV1EffectAssetId == Right.strV1EffectAssetId &&
		   Left.strAnchorSlotId == Right.strAnchorSlotId && Left.eFollowPolicy == Right.eFollowPolicy &&
		   Left.eStopPolicy == Right.eStopPolicy && Left.strFollowPolicy == Right.strFollowPolicy &&
		   Left.strStopPolicy == Right.strStopPolicy && Left.strRepeatPolicy == Right.strRepeatPolicy &&
		   Left.eScalePolicy == Right.eScalePolicy && Left.strScalePolicy == Right.strScalePolicy &&
		   Left.vWorldScale.x == Right.vWorldScale.x && Left.vWorldScale.y == Right.vWorldScale.y &&
		   Left.vWorldScale.z == Right.vWorldScale.z && Left.bHasExplicitScalePolicy == Right.bHasExplicitScalePolicy &&
		   Left.bUsesStageClock == Right.bUsesStageClock && Left.iStageOffsetMs == Right.iStageOffsetMs &&
		   Left.iSourceStartMs == Right.iSourceStartMs && Left.bHasPlaybackOffset == Right.bHasPlaybackOffset &&
		   (!Left.bHasPlaybackOffset || Left.iPlaybackOffsetMs == Right.iPlaybackOffsetMs) &&
		   Left.iSourceEndMs == Right.iSourceEndMs && Left.iStageDurationMs == Right.iStageDurationMs &&
		   Left.bHasSourceEnd == Right.bHasSourceEnd &&
		   Left.LocalTransform.vPosition.x == Right.LocalTransform.vPosition.x &&
		   Left.LocalTransform.vPosition.y == Right.LocalTransform.vPosition.y &&
		   Left.LocalTransform.vPosition.z == Right.LocalTransform.vPosition.z &&
		   Left.LocalTransform.vRotationDegrees.x == Right.LocalTransform.vRotationDegrees.x &&
		   Left.LocalTransform.vRotationDegrees.y == Right.LocalTransform.vRotationDegrees.y &&
		   Left.LocalTransform.vRotationDegrees.z == Right.LocalTransform.vRotationDegrees.z &&
		   Left.LocalTransform.vScale.x == Right.LocalTransform.vScale.x &&
		   Left.LocalTransform.vScale.y == Right.LocalTransform.vScale.y &&
		   Left.LocalTransform.vScale.z == Right.LocalTransform.vScale.z;
}

// 대표 호출 위치 · CValtanPatternEffectCueAuthoring::Add
bool_t RequireAdmission(
	const VALTAN_EFFECT_CUE_AUTHORING_CONTEXT& Context, const char* const pOperation, string& strOutStatus)
{
	// 판단 1. 현재 저작 세대가 승인됐는지 확인하고 승인되지 않은 변경은 작업명과 이유를 기록해 차단한다.
	if (VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::ADMITTED != Context.eAdmission)
	{
		strOutStatus = string(pOperation) + " blocked: the split gameplay/presentation source is not ADMITTED. "
											"A stale-preserved graph is display-only.";
		return false;
	}

	if (!Context.QuerySourceMembership)
	{
		strOutStatus = string(pOperation) + " blocked: the admitted Effect source catalog query is absent.";
		return false;
	}

	return true;
}

// 대표 호출 위치 · CValtanPatternEffectCueAuthoring::Add
// 후보 이펙트 큐의 식별·시간·에셋 참조가 편집 대상 단계와 호환되는지 확인한다.
bool_t ValidateCue(
	const VALTAN_PATTERN_TREE_VIEW& Tree,
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue,
	const bool_t bRequireCompositionNamespace,
	const string& strIgnoredCueId,
	const string& strIgnoredOccurrenceId,
	const VALTAN_EFFECT_CUE_AUTHORING_CONTEXT& Context,
	string& strOutStatus)
{
	// 판단 1. 큐는 편집 가능한 패턴과 단계가 소유해야 하며 바인딩·발생 ID가 안정적이어야 한다. 일반 큐와 조합 큐의
	// 이름공간도 구별해 다른 소유자의 행을 수정하지 않게 한다.
	if (!Pattern.bAuthoringMasterManaged ||
		(!Cue.bUsesStageClock &&
		 ("WAIT" == Stage.strSequenceRole || Stage.bSuppressAnimation || Stage.ClipOccurrences.empty())))
	{
		strOutStatus = "Valtan Effect invocation requires one admitted non-WAIT animation Stage.";
		return false;
	}

	if (!IsStableAuthoringId(Cue.strBindingId) || !IsStableAuthoringId(Cue.strOccurrenceId) ||
		!IsStableAuthoringId(Cue.strEffectAssetId) ||
		(Cue.bUsesStageClock ? !Cue.strClipOccurrenceId.empty() : !IsStableAuthoringId(Cue.strClipOccurrenceId)) ||
		Cue.strPatternId != Pattern.strPatternId || Cue.strStageId != Stage.strStageId ||
		Cue.strActionId != Stage.strActionId || (!Cue.bUsesStageClock && 0u != Cue.iStageOffsetMs))
	{
		strOutStatus = "Valtan Effect invocation stable Pattern/Stage/Action/clip identity is invalid.";
		return false;
	}

	if (bRequireCompositionNamespace && (0u != Cue.strBindingId.rfind("cue.valtan.composition.", 0u) ||
										 0u != Cue.strOccurrenceId.rfind(Cue.strBindingId + ".occurrence.", 0u)))
	{
		strOutStatus =
			"A new Workbench Effect invocation requires cue.valtan.composition.* and its matching occurrence namespace.";
		return false;
	}

	if (!bRequireCompositionNamespace &&
		((!strIgnoredCueId.empty() && Cue.strBindingId != strIgnoredCueId) ||
		 (!strIgnoredOccurrenceId.empty() && Cue.strOccurrenceId != strIgnoredOccurrenceId)))
	{
		strOutStatus = "Valtan Effect invocation update cannot replace cueId or occurrenceId.";
		return false;
	}

	const auto Clip = std::find_if(
		Stage.ClipOccurrences.begin(),
		Stage.ClipOccurrences.end(),
		[&Cue](const VALTAN_CLIP_OCCURRENCE_VIEW& Candidate)
		{
			return Candidate.strClipOccurrenceId == Cue.strClipOccurrenceId;
		});

	if (Cue.bUsesStageClock &&
		(Cue.iStageOffsetMs >= Stage.iDurationMs || Cue.iSourceStartMs != Cue.iStageOffsetMs ||
		 (Cue.bHasSourceEnd && (Cue.iSourceEndMs <= Cue.iStageOffsetMs || Cue.iSourceEndMs > 600000u)) ||
		 (!Cue.bHasSourceEnd && Cue.iSourceEndMs != 0u) || (Cue.bHasPlaybackOffset && Cue.iPlaybackOffsetMs > 600000u)))
	{
		strOutStatus =
			"Independent Effect must start inside its Stage; its optional end must follow the start and remain within 600000 ms.";
		return false;
	}

	// 예외 1. 원본 클립 시계를 쓰는 경우에만 해당 발생을 찾는다. 시작이 원본보다 빠르거나 시작·끝·재생 오프셋이 600000
	// ms를 넘으면 거절한다.
	// 예외 2. 끝을 명시하면 시작보다 늦어야 하고 생략하면 끝 값은 0이다. 길이가 있는 클립은 시작이 끝 미만이어야 하며 반복
	// 큐의 끝도 클립을 벗어날 수 없다.
	if (!Cue.bUsesStageClock && (Stage.ClipOccurrences.end() == Clip || Cue.iSourceStartMs < Clip->iSourceStartMs ||
								 Cue.iSourceStartMs > 600000u || Cue.iSourceEndMs > 600000u ||
								 (Cue.bHasPlaybackOffset && Cue.iPlaybackOffsetMs > 600000u) ||
								 (Cue.bHasSourceEnd && Cue.iSourceEndMs <= Cue.iSourceStartMs) ||
								 (!Cue.bHasSourceEnd && 0u != Cue.iSourceEndMs) ||
								 (0u != Clip->iPlayMs && (Cue.iSourceStartMs >= Clip->iSourceStartMs + Clip->iPlayMs ||
														  (Cue.bHasSourceEnd && Cue.strRepeatPolicy != "once" &&
														   Cue.iSourceEndMs > Clip->iSourceStartMs + Clip->iPlayMs)))))
	{
		strOutStatus = "Valtan Effect invocation source window escapes its exact animation occurrence.";
		return false;
	}

	const bool_t bFollowPolicyValid =
		("follow" == Cue.strFollowPolicy && Cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::FOLLOW) ||
		("snapshot" == Cue.strFollowPolicy && Cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::SNAPSHOT);
	const bool_t bStopPolicyValid =
		("natural" == Cue.strStopPolicy && Cue.eStopPolicy == EFFECT_STOP_POLICY::NATURAL && !Cue.bHasSourceEnd) ||
		("cue_end" == Cue.strStopPolicy && Cue.eStopPolicy == EFFECT_STOP_POLICY::CUE_END && Cue.bHasSourceEnd);
	const bool_t bRepeatPolicyValid =
		"once" == Cue.strRepeatPolicy || (!Cue.bUsesStageClock && "each_loop" == Cue.strRepeatPolicy && Clip->bLoop);

	if (!bFollowPolicyValid || !bStopPolicyValid || !bRepeatPolicyValid)
	{
		strOutStatus =
			"Valtan Effect invocation follow/stop/repeat policy is invalid for its selected animation occurrence.";
		return false;
	}

	const bool_t bTargetSnapshotAnchor = "pattern.target.snapshot" == Cue.strAnchorSlotId &&
										 "snapshot" == Cue.strFollowPolicy &&
										 ("LOCK_NEAREST_ON_START" == Pattern.strTargetPolicy ||
										  "LOCK_RANDOM_ALIVE_ON_START" == Pattern.strTargetPolicy ||
										  "LOCK_RANDOM_ALIVE_BEHIND_ON_START" == Pattern.strTargetPolicy);
	const bool_t bArenaTargetFollow = "arena.center.target-follow" == Cue.strAnchorSlotId;
	const bool_t bFixedArenaCenter = "arena.center" == Cue.strAnchorSlotId;
	const bool_t bHasFixedCenterMotion =
		Pattern.ServerMotion.has_value() &&
		("LEAP_TO_ANCHOR" == Pattern.ServerMotion->strKind || "LEAP_TO_TARGET" == Pattern.ServerMotion->strKind);
	const bool_t bHasCenterApproach = Pattern.ServerMotion.has_value() &&
									  "LEAP_TO_ANCHOR" == Pattern.ServerMotion->strKind &&
									  Pattern.ServerMotion->bMoveToAnchorBeforeTakeoff;
	const auto StageOwner = std::find_if(
		Pattern.Stages.begin(),
		Pattern.Stages.end(),
		[&Stage](const VALTAN_STAGE_VIEW& Candidate)
		{
			return Candidate.strActionId == Stage.strActionId;
		});
	const bool_t bStageCenterFollow =
		StageOwner != Pattern.Stages.end() && "NEAREST_EACH_TICK" == Stage.strAimTargetPolicy &&
		std::any_of(
			Pattern.Stages.begin(),
			StageOwner + 1u,
			[](const VALTAN_STAGE_VIEW& Candidate)
			{
				return Candidate.Motion.has_value() && "TO_ARENA_CENTER" == Candidate.Motion->strKind;
			});
	const bool_t bArenaCenterAnchor =
		(bFixedArenaCenter || "arena.center.facing" == Cue.strAnchorSlotId || bArenaTargetFollow) &&
		(bArenaTargetFollow ? "follow" : "snapshot") == Cue.strFollowPolicy &&
		(bFixedArenaCenter ? bHasFixedCenterMotion
						   : (bHasCenterApproach || (bArenaTargetFollow && bStageCenterFollow))) &&
		("arena.center.facing" != Cue.strAnchorSlotId ||
		 ("LOCK_FACING_ON_START" == Pattern.strAimPolicy && "LOCK_RANDOM_ALIVE_ON_START" == Pattern.strTargetPolicy)) &&
		(!bArenaTargetFollow || bStageCenterFollow ||
		 ("TRACK_TARGET_EACH_TICK" == Pattern.strAimPolicy && "LOCK_RANDOM_ALIVE_ON_START" == Pattern.strTargetPolicy));
	const bool_t bLandingSnapshotAnchor =
		"pattern.landing.snapshot" == Cue.strAnchorSlotId && "snapshot" == Cue.strFollowPolicy && bHasFixedCenterMotion;
	const bool_t bMapAnchor = "map" == Cue.strAnchorSlotId && "snapshot" == Cue.strFollowPolicy;

	if ("root" != Cue.strAnchorSlotId && !bMapAnchor && !bTargetSnapshotAnchor && !bArenaCenterAnchor &&
		!bLandingSnapshotAnchor)
	{
		strOutStatus =
			"Valtan Effect invocation anchor must be root or an admitted target, landing, map, or arena-center anchor.";
		return false;
	}

	const auto FiniteMagnitude = [](const float3_t& Value, const float fMaximum, const bool_t bPositive)
	{
		return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z) &&
			   std::abs(Value.x) <= fMaximum && std::abs(Value.y) <= fMaximum && std::abs(Value.z) <= fMaximum &&
			   (!bPositive || (Value.x > 0.f && Value.y > 0.f && Value.z > 0.f));
	};

	if (!FiniteMagnitude(Cue.LocalTransform.vPosition, 100000.f, false) ||
		!FiniteMagnitude(Cue.LocalTransform.vRotationDegrees, 360000.f, false) ||
		!FiniteMagnitude(Cue.LocalTransform.vScale, 1000.f, true))
	{
		strOutStatus = "Valtan Effect invocation position, rotation, or positive scale is outside its authored bounds.";
		return false;
	}

	const bool_t bOwnerScale = "OWNER_RELATIVE" == Cue.strScalePolicy &&
							   Cue.eScalePolicy == VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
	const bool_t bFootprintScale = ("GAMEPLAY_FOOTPRINT" == Cue.strScalePolicy &&
									Cue.eScalePolicy == VALTAN_PATTERN_EFFECT_SCALE_POLICY::GAMEPLAY_FOOTPRINT) ||
								   ("ARENA_ABSOLUTE" == Cue.strScalePolicy &&
									Cue.eScalePolicy == VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE);

	if (!Cue.bHasExplicitScalePolicy || (!bOwnerScale && !bFootprintScale) ||
		(bOwnerScale && (1.f != Cue.vWorldScale.x || 1.f != Cue.vWorldScale.y || 1.f != Cue.vWorldScale.z)) ||
		(bFootprintScale && (1.5f != Cue.vWorldScale.x || 1.5f != Cue.vWorldScale.y || 1.5f != Cue.vWorldScale.z)))
	{
		strOutStatus =
			"Valtan Effect invocation scalePolicy is invalid; world policies preserve the exact 1.5 footprint.";
		return false;
	}

	bool_t bSourceContains = false;
	string strCatalogStatus;

	if (0u != Cue.strEffectAssetId.rfind("effect.valtan.", 0u) ||
		!Context.QuerySourceMembership(Cue.strEffectAssetId, bSourceContains, strCatalogStatus) || !bSourceContains)
	{
		strOutStatus = "Valtan Effect invocation requires one fresh direct-authored effect.valtan.* catalog row: " +
					   strCatalogStatus;
		return false;
	}

	for (const auto* const pGroup : {&Tree.Gimmicks, &Tree.Rotation})
	{
		for (const VALTAN_PATTERN_VIEW& OtherPattern : *pGroup)
		{
			for (const VALTAN_STAGE_VIEW& OtherStage : OtherPattern.Stages)
			{
				for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Existing : OtherStage.ProductCues)
				{
					if (Existing.strBindingId == strIgnoredCueId && Existing.strOccurrenceId == strIgnoredOccurrenceId)
					{
						continue;
					}

					if (Existing.strBindingId == Cue.strBindingId || Existing.strOccurrenceId == Cue.strOccurrenceId)
					{
						strOutStatus =
							"Valtan Effect invocation cueId or occurrenceId already exists in the joined graph.";
						return false;
					}
				}
			}
		}
	}

	return true;
}
NS_END

using namespace ValtanPatternEffectCueAuthoringDetail;

NS_BEGIN(Client)
// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Add_ValtanStageEffectCue
// 새 이펙트 큐를 후보 문서의 소유 단계와 필요한 대응 항목에 추가한다.
bool_t CValtanPatternEffectCueAuthoring::Add(
	VALTAN_PATTERN_TREE_VIEW& InOutTree,
	const string& strPatternId,
	const string& strStageId,
	const string& strActionId,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue,
	const VALTAN_EFFECT_CUE_AUTHORING_CONTEXT& Context,
	bool_t& bOutChanged,
	string& strOutStatus)
{
	bOutChanged = false;

	if (!RequireAdmission(Context, "Valtan Effect invocation add", strOutStatus))
	{
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW Staged = InOutTree;
	VALTAN_PATTERN_VIEW* const pPattern = FindPattern(Staged, strPatternId);
	VALTAN_STAGE_VIEW* const pStage = nullptr == pPattern ? nullptr : FindStage(*pPattern, strStageId);

	if (nullptr == pPattern || nullptr == pStage || pStage->strActionId != strActionId ||
		pStage->ProductCues.size() >= 128u)
	{
		strOutStatus =
			"Valtan Effect invocation add rejected: Pattern/Stage/Action is stale or the Stage cue bound was reached.";
		return false;
	}

	if (!ValidateCue(Staged, *pPattern, *pStage, Cue, true, {}, {}, Context, strOutStatus))
	{
		return false;
	}

	const auto Clip = std::find_if(
		pStage->ClipOccurrences.begin(),
		pStage->ClipOccurrences.end(),
		[&Cue](const VALTAN_CLIP_OCCURRENCE_VIEW& Candidate)
		{
			return Candidate.strClipOccurrenceId == Cue.strClipOccurrenceId;
		});

	// 판단 1. pStage->ClipOccurrences의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (!Cue.bUsesStageClock && pStage->ClipOccurrences.end() == Clip)
	{
		strOutStatus = "Valtan Effect invocation add lost its exact clip occurrence while staging.";
		return false;
	}

	pStage->ProductCues.push_back(Cue);

	if (!Cue.bUsesStageClock)
	{
		Clip->ProductCues.push_back(Cue);
	}

	pStage->ProductCue = pStage->ProductCues.front();

	if (!Validate_Mirrors(*pStage, strOutStatus))
	{
		return false;
	}

	InOutTree = std::move(Staged);
	bOutChanged = true;
	strOutStatus = "Staged ADD_EFFECT_CUE for " + Cue.strOccurrenceId +
				   ". Save + Validate + Publish commits Valtan.presentation.json.";

	return true;
}

// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Update_ValtanStageEffectCue
// 기존 큐를 식별자로 찾아 편집 값과 대응 항목을 함께 갱신한다.
bool_t CValtanPatternEffectCueAuthoring::Update(
	VALTAN_PATTERN_TREE_VIEW& InOutTree,
	const string& strPatternId,
	const string& strStageId,
	const string& strActionId,
	const string& strCueId,
	const string& strOccurrenceId,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue,
	const VALTAN_EFFECT_CUE_AUTHORING_CONTEXT& Context,
	bool_t& bOutChanged,
	string& strOutStatus)
{
	bOutChanged = false;

	if (!RequireAdmission(Context, "Valtan Effect invocation update", strOutStatus))
	{
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW Staged = InOutTree;
	VALTAN_PATTERN_VIEW* const pPattern = FindPattern(Staged, strPatternId);
	VALTAN_STAGE_VIEW* const pStage = nullptr == pPattern ? nullptr : FindStage(*pPattern, strStageId);

	if (nullptr == pPattern || nullptr == pStage || pStage->strActionId != strActionId)
	{
		strOutStatus = "Valtan Effect invocation update rejected: Pattern/Stage/Action is stale.";
		return false;
	}

	const auto Current = std::find_if(
		pStage->ProductCues.begin(),
		pStage->ProductCues.end(),
		[&](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Candidate)
		{
			return Candidate.strBindingId == strCueId && Candidate.strOccurrenceId == strOccurrenceId;
		});

	// 판단 1. pStage->ProductCues의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (pStage->ProductCues.end() == Current)
	{
		strOutStatus = "Valtan Effect invocation update rejected: exact cue predecessor is stale.";
		return false;
	}

	if (0u != Current->strBindingId.rfind("cue.valtan.composition.", 0u) &&
		(Current->strScalePolicy != Cue.strScalePolicy || Current->eScalePolicy != Cue.eScalePolicy))
	{
		strOutStatus =
			"Valtan Effect invocation update cannot change the canonical scalePolicy kind of an admitted legacy cue.";
		return false;
	}

	if (EqualCue(*Current, Cue))
	{
		strOutStatus = "Valtan Effect invocation is unchanged.";
		return true;
	}

	if (!ValidateCue(Staged, *pPattern, *pStage, Cue, false, strCueId, strOccurrenceId, Context, strOutStatus))
	{
		return false;
	}

	size_t iNestedMatches = 0u;

	for (VALTAN_CLIP_OCCURRENCE_VIEW& Occurrence : pStage->ClipOccurrences)
	{
		// 판단 2. Occurrence.ProductCues에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 Iterator에 이어 받는다.
		for (auto Iterator = Occurrence.ProductCues.begin(); Iterator != Occurrence.ProductCues.end();)
		{
			if (Iterator->strBindingId == strCueId && Iterator->strOccurrenceId == strOccurrenceId)
			{
				Iterator = Occurrence.ProductCues.erase(Iterator);
				++iNestedMatches;
			}
			else
			{
				++Iterator;
			}
		}
	}

	if ((Current->bUsesStageClock ? 0u : 1u) != iNestedMatches)
	{
		strOutStatus =
			"Valtan Effect invocation update rejected: exact nested predecessor mirror is missing or duplicated.";
		return false;
	}

	const auto TargetClip = std::find_if(
		pStage->ClipOccurrences.begin(),
		pStage->ClipOccurrences.end(),
		[&Cue](const VALTAN_CLIP_OCCURRENCE_VIEW& Candidate)
		{
			return Candidate.strClipOccurrenceId == Cue.strClipOccurrenceId;
		});

	if (!Cue.bUsesStageClock && pStage->ClipOccurrences.end() == TargetClip)
	{
		strOutStatus = "Valtan Effect invocation update lost its selected clip while staging.";
		return false;
	}

	*Current = Cue;

	if (!Cue.bUsesStageClock)
	{
		TargetClip->ProductCues.push_back(Cue);
	}

	pStage->ProductCue = pStage->ProductCues.front();

	if (!Validate_Mirrors(*pStage, strOutStatus))
	{
		return false;
	}

	InOutTree = std::move(Staged);
	bOutChanged = true;
	strOutStatus = "Staged UPDATE_EFFECT_CUE for " + strOccurrenceId +
				   ". Save + Validate + Publish commits Valtan.presentation.json.";

	return true;
}

// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Remove_ValtanStageEffectCue
// 선택한 이펙트 큐와 문서 내 대응 항목을 제거한다.
bool_t CValtanPatternEffectCueAuthoring::Remove(
	VALTAN_PATTERN_TREE_VIEW& InOutTree,
	const string& strPatternId,
	const string& strStageId,
	const string& strActionId,
	const string& strCueId,
	const string& strOccurrenceId,
	const string& strEffectAssetId,
	const string& strClipOccurrenceId,
	const VALTAN_EFFECT_CUE_AUTHORING_CONTEXT& Context,
	bool_t& bOutChanged,
	string& strOutStatus)
{
	bOutChanged = false;

	if (!RequireAdmission(Context, "Valtan Effect invocation remove", strOutStatus))
	{
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW Staged = InOutTree;
	VALTAN_PATTERN_VIEW* const pPattern = FindPattern(Staged, strPatternId);
	VALTAN_STAGE_VIEW* const pStage = nullptr == pPattern ? nullptr : FindStage(*pPattern, strStageId);

	if (nullptr == pPattern || nullptr == pStage || pStage->strActionId != strActionId)
	{
		strOutStatus = "Valtan Effect invocation remove rejected: Pattern/Stage/Action is stale or the Stage is WAIT.";
		return false;
	}

	const auto Current = std::find_if(
		pStage->ProductCues.begin(),
		pStage->ProductCues.end(),
		[&](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Candidate)
		{
			return Candidate.strBindingId == strCueId && Candidate.strOccurrenceId == strOccurrenceId &&
				   Candidate.strEffectAssetId == strEffectAssetId &&
				   Candidate.strClipOccurrenceId == strClipOccurrenceId;
		});

	// 판단 1. pStage->ProductCues의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (pStage->ProductCues.end() == Current)
	{
		strOutStatus = "Valtan Effect invocation remove rejected: exact cue predecessor CAS did not match.";
		return false;
	}

	const bool_t stageClock = Current->bUsesStageClock;
	pStage->ProductCues.erase(Current);

	size_t iNestedMatches = 0u;

	for (VALTAN_CLIP_OCCURRENCE_VIEW& Occurrence : pStage->ClipOccurrences)
	{
		const size_t iBefore = Occurrence.ProductCues.size();
		std::erase_if(
			Occurrence.ProductCues,
			[&](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Candidate)
			{
				return Candidate.strBindingId == strCueId && Candidate.strOccurrenceId == strOccurrenceId &&
					   Candidate.strEffectAssetId == strEffectAssetId &&
					   Candidate.strClipOccurrenceId == strClipOccurrenceId;
			});
		iNestedMatches += iBefore - Occurrence.ProductCues.size();
	}

	if ((stageClock ? 0u : 1u) != iNestedMatches)
	{
		strOutStatus =
			"Valtan Effect invocation remove rejected: exact nested predecessor mirror is missing or duplicated.";
		return false;
	}

	pStage->ProductCue =
		pStage->ProductCues.empty() ? nullopt : optional<VALTAN_PRODUCT_EFFECT_CUE_VIEW>{pStage->ProductCues.front()};

	if (!Validate_Mirrors(*pStage, strOutStatus))
	{
		return false;
	}

	InOutTree = std::move(Staged);
	bOutChanged = true;
	strOutStatus = "Staged REMOVE_EFFECT_CUE for " + strOccurrenceId + " with exact predecessor CAS.";

	return true;
}

// 대표 호출 위치 · CValtanPatternEffectCueAuthoring::Add
// 단계 목록과 클립 occurrence 안에 저장한 이펙트 큐의 대응 관계를 검사한다.
bool_t CValtanPatternEffectCueAuthoring::Validate_Mirrors(const VALTAN_STAGE_VIEW& Stage, string& strOutStatus)
{
	size_t iNestedCount = 0u;

	// 판단 1. 같은 큐가 단계의 평탄화된 목록과 원본 거울 목록에 같은 ID와 값으로 나타나야 한다. 한쪽에만 있는 편집을
	// 정상 결합 상태로 처리하지 않는다.
	for (const VALTAN_CLIP_OCCURRENCE_VIEW& Occurrence : Stage.ClipOccurrences)
	{
		for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Occurrence.ProductCues)
		{
			++iNestedCount;

			const auto Flat = std::find_if(
				Stage.ProductCues.begin(),
				Stage.ProductCues.end(),
				[&Cue](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Candidate)
				{
					return Candidate.strBindingId == Cue.strBindingId &&
						   Candidate.strOccurrenceId == Cue.strOccurrenceId;
				});

			if (Stage.ProductCues.end() == Flat || !EqualCue(*Flat, Cue) ||
				Cue.strClipOccurrenceId != Occurrence.strClipOccurrenceId)
			{
				strOutStatus = "Valtan Effect invocation flat/clip occurrence mirror is inconsistent.";
				return false;
			}
		}
	}

	const auto clipCueCount = std::count_if(
		Stage.ProductCues.begin(),
		Stage.ProductCues.end(),
		[](const auto& cue)
		{
			return !cue.bUsesStageClock;
		});

	if (iNestedCount != static_cast<size_t>(clipCueCount))
	{
		strOutStatus = "Valtan Effect invocation mirror count is inconsistent.";
		return false;
	}

	return true;
}
NS_END
