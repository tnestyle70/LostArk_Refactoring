// 서버 판정에 사용할 Collider 후보의 시각·모양을 검증하고 복사한다. 실제 판정과 게시 문서의 수명은 기존 소유자가 관리한다.
#include "ValtanActionWorkbench.h"
#include "Client_StdDefines.h"
#include "ValtanActionWorkbench_EditSupport.h"

using namespace Client::ValtanWorkbenchDetail;

NS_BEGIN(Client::ValtanWorkbenchDetail)
// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim
// 콜라이더의 모양과 지속 시간을 확인한 뒤 편집할 시작·끝 시각을 계산한다.
bool_t ResolveValtanColliderScheduleEndpoints(
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft, uint32_t& iOutFirstMs, uint32_t& iOutLastMs, string& Status)
{
	if ("NONE" == Draft.hitShape || 0u == Draft.durationMs)
	{
		Status = "Collider timing edit requires one admitted Server hit schedule or active window.";
		return false;
	}

	if (Draft.hasHitActivation)
	{
		const uint64_t iActivationEndMs =
			static_cast<uint64_t>(Draft.hitActivationStartMs) + Draft.hitActivationLifetimeMs;

		if (0u == Draft.hitActivationLifetimeMs || Draft.hitActivationStartMs >= Draft.durationMs ||
			iActivationEndMs > Draft.durationMs)
		{
			Status = "Collider active window extends past its Server Stage clock.";
			return false;
		}

		iOutFirstMs = Draft.hitActivationStartMs;
		iOutLastMs = static_cast<uint32_t>(iActivationEndMs);
		return true;
	}

	if (0u == Draft.hitCount)
	{
		Status = "Collider timing edit requires one admitted Server hit schedule.";
		return false;
	}

	// 판단 1. Draft.hitOffsetsMs에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!Draft.hitOffsetsMs.empty())
	{
		if (Draft.hitOffsetsMs.size() != Draft.hitCount ||
			Draft.hitOffsetsMs.end() != std::adjacent_find(
											Draft.hitOffsetsMs.begin(),
											Draft.hitOffsetsMs.end(),
											[](const uint32_t iLeft, const uint32_t iRight)
											{
												return iLeft >= iRight;
											}))
		{
			Status = "Collider timing edit rejected an invalid explicit pulse order.";
			return false;
		}

		iOutFirstMs = Draft.hitOffsetsMs.front();
		iOutLastMs = Draft.hitOffsetsMs.back();
	}
	else
	{
		const uint64_t iLastMs =
			static_cast<uint64_t>(Draft.hitDelayMs) + static_cast<uint64_t>(Draft.hitCount - 1u) * Draft.hitIntervalMs;

		if (iLastMs > (numeric_limits<uint32_t>::max)())
		{
			Status = "Collider interval schedule overflowed its Stage clock.";
			return false;
		}

		iOutFirstMs = Draft.hitDelayMs;
		iOutLastMs = static_cast<uint32_t>(iLastMs);
	}

	if (iOutLastMs >= Draft.durationMs)
	{
		Status = "Collider pulse schedule extends past its Server Stage clock.";
		return false;
	}

	return true;
}

// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionMove
// 콜라이더 판정 구간을 길이는 유지한 채 타임라인에서 이동한다.
bool_t TranslateValtanColliderSchedule(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft, const int64_t iRequestedDeltaMs, string& Status)
{
	uint32_t iFirstMs = 0u;
	uint32_t iLastMs = 0u;

	if (!ResolveValtanColliderScheduleEndpoints(Draft, iFirstMs, iLastMs, Status))
	{
		return false;
	}

	const int64_t iLatestDeltaMs = Draft.hasHitActivation ? static_cast<int64_t>(Draft.durationMs) - iLastMs
														  : static_cast<int64_t>(Draft.durationMs - 1u - iLastMs);
	const int64_t iAppliedDeltaMs = (std::clamp)(iRequestedDeltaMs, -static_cast<int64_t>(iFirstMs), iLatestDeltaMs);

	// 판단 1. 양 끝점을 함께 옮겨 기존 판정 길이를 유지한다. 단계 경계에 막혀 실제 이동량이 0이면 별도 수정 없이
	// 현재 구간을 성공으로 유지한다.
	if (0 == iAppliedDeltaMs)
	{
		Status = Draft.hasHitActivation ? "Collider active-window start is unchanged."
										: "Collider pulse schedule start is unchanged.";
		return true;
	}

	if (Draft.hasHitActivation)
	{
		Draft.hitActivationStartMs =
			static_cast<uint32_t>(static_cast<int64_t>(Draft.hitActivationStartMs) + iAppliedDeltaMs);
		Status = "Moved the Server collider active window by " + std::to_string(iAppliedDeltaMs) +
				 " ms while preserving its lifetime. Use Save when ready.";
		return true;
	}

	if (Draft.hitOffsetsMs.empty())
	{
		Draft.hitDelayMs = static_cast<uint32_t>(static_cast<int64_t>(Draft.hitDelayMs) + iAppliedDeltaMs);
	}
	else
	{
		for (uint32_t& iOffsetMs : Draft.hitOffsetsMs)
		{
			iOffsetMs = static_cast<uint32_t>(static_cast<int64_t>(iOffsetMs) + iAppliedDeltaMs);
		}
	}

	Status = "Moved every Server collider pulse by " + std::to_string(iAppliedDeltaMs) +
			 " ms while preserving the exact spacing. Use Save when ready.";

	return true;
}

// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim
// 선택한 시작 또는 끝점을 옮겨 콜라이더 판정 구간의 길이를 바꾼다.
bool_t ResizeValtanColliderScheduleEndpoint(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft,
	const bool_t bResizeStart,
	const uint32_t iRequestedEndpointMs,
	string& Status)
{
	uint32_t iFirstMs = 0u;
	uint32_t iLastMs = 0u;

	if (!ResolveValtanColliderScheduleEndpoints(Draft, iFirstMs, iLastMs, Status))
	{
		return false;
	}

	// 판단 1. 지속형 판정은 시작·종료 경계가 있고 개별 타격은 시점 목록을 사용한다. 잡은 손잡이만 움직이고 다른 끝을
	// 넘어가거나 시간을 중복 기록하지 않도록 범위를 제한한다.
	if (Draft.hasHitActivation)
	{
		const uint32_t iClampedEndpointMs = bResizeStart
												? (std::clamp)(iRequestedEndpointMs, 0u, iLastMs - 1u)
												: (std::clamp)(iRequestedEndpointMs, iFirstMs + 1u, Draft.durationMs);

		if ((bResizeStart && iFirstMs == iClampedEndpointMs) || (!bResizeStart && iLastMs == iClampedEndpointMs))
		{
			Status = bResizeStart ? "Collider active-window start is unchanged."
								  : "Collider active-window end is unchanged.";
			return true;
		}

		if (bResizeStart)
		{
			Draft.hitActivationStartMs = iClampedEndpointMs;
			Draft.hitActivationLifetimeMs = iLastMs - iClampedEndpointMs;
		}
		else
		{
			Draft.hitActivationLifetimeMs = iClampedEndpointMs - iFirstMs;
		}

		Status = bResizeStart
					 ? "Resized the Server collider active-window start while preserving its end. Use Save when ready."
					 : "Resized the Server collider active-window end while preserving its start. Use Save when ready.";
		return true;
	}

	if (Draft.hitCount < 2u)
	{
		Status =
			"A one-pulse Server collider is instantaneous. Drag its body to move the pulse; add a second pulse before resizing start/end.";
		return false;
	}

	vector<uint32_t> Offsets;
	Offsets.reserve(Draft.hitCount);

	if (!Draft.hitOffsetsMs.empty())
	{
		Offsets = Draft.hitOffsetsMs;
	}
	else
	{
		for (uint32_t iHit = 0u; iHit < Draft.hitCount; ++iHit)
		{
			Offsets.push_back(Draft.hitDelayMs + iHit * Draft.hitIntervalMs);
		}
	}

	const uint32_t iClampedEndpointMs =
		bResizeStart ? (std::clamp)(iRequestedEndpointMs, 0u, Offsets[1u] - 1u)
					 : (std::clamp)(iRequestedEndpointMs, Offsets[Offsets.size() - 2u] + 1u, Draft.durationMs - 1u);
	const size_t iEndpointIndex = bResizeStart ? 0u : Offsets.size() - 1u;

	if (Offsets[iEndpointIndex] == iClampedEndpointMs)
	{
		Status = bResizeStart ? "Collider schedule start is unchanged." : "Collider schedule end is unchanged.";
		return true;
	}

	Offsets[iEndpointIndex] = iClampedEndpointMs;
	Draft.hitOffsetsMs = std::move(Offsets);
	Draft.hitCount = static_cast<uint32_t>(Draft.hitOffsetsMs.size());
	Draft.hitDelayMs = 0u;
	Draft.hitIntervalMs = 0u;
	Status = bResizeStart
				 ? "Resized the Server collider schedule start without moving its later pulses. Use Save when ready."
				 : "Resized the Server collider schedule end without moving its earlier pulses. Use Save when ready.";

	return true;
}

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Clear_EditableCollider
// 콜라이더 모양·판정 설정을 다른 초안에서 사용할 수 있게 복사한다.
void CopyValtanColliderFields(
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& source, Client::CBalanceTool::PATTERN_STAGE_EDIT& target)
{
	target.hitShape = source.hitShape;
	target.hitOuterRadius = source.hitOuterRadius;
	target.hitInnerRadius = source.hitInnerRadius;
	target.hitAngleDegrees = source.hitAngleDegrees;
	target.hitLength = source.hitLength;
	target.hitHalfWidth = source.hitHalfWidth;
	target.hitCount = source.hitCount;
	target.hitIntervalMs = source.hitIntervalMs;
	target.hitDelayMs = source.hitDelayMs;
	target.hitOffsetsMs = source.hitOffsetsMs;
	target.hasHitAnchor = source.hasHitAnchor;
	target.hitAnchorKind = source.hitAnchorKind;
	target.hitAnchorForwardOffsetM = source.hitAnchorForwardOffsetM;
	target.hitAnchorRightOffsetM = source.hitAnchorRightOffsetM;
	target.hitAnchorYawOffsetDegrees = source.hitAnchorYawOffsetDegrees;
	target.hasHitActivation = source.hasHitActivation;
	target.hitActivationStartMs = source.hitActivationStartMs;
	target.hitActivationLifetimeMs = source.hitActivationLifetimeMs;
	target.damageProfileId = source.damageProfileId;
	target.pushRangeM = source.pushRangeM;
	target.pushMs = source.pushMs;
	target.knockdown = source.knockdown;
	target.downMs = source.downMs;
	target.playerResponse = source.playerResponse;
	target.attachmentSlot = source.attachmentSlot;
	target.hasGripLocalOffset = source.hasGripLocalOffset;
	target.gripForwardM = source.gripForwardM;
	target.gripUpM = source.gripUpM;
	target.gripRightM = source.gripRightM;
}

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_TimelineGroupEdit
bool BuildValtanColliderPasteDraft(
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& source,
	const uint32_t atMs,
	Client::CBalanceTool::PATTERN_STAGE_EDIT& target,
	string& status)
{
	// 판단 1. 복사한 콜라이더를 목적 단계에 붙여넣을 수 있도록 시간·소유 정보를 반영한 초안을 만든다.
	uint32_t first = 0u, last = 0u;

	if (!source.attackContacts.empty() || source.playerResponse != "DAMAGE" ||
		!ResolveValtanColliderScheduleEndpoints(source, first, last, status))
	{
		status = "Copy requires an ordinary Damage collider; per-contact and Grab owners keep their typed editors. " +
				 status;
		return false;
	}

	const bool hasTarget = target.hitShape != "NONE";

	if (!target.attackContacts.empty() || target.portalRushMotionEditable ||
		(hasTarget ? !target.colliderTuneAdmitted : !target.colliderAddAdmitted))
	{
		status = "The destination Stage does not admit Collider Add/Tune; its current hit contract was preserved.";
		return false;
	}

	if (atMs >= target.durationMs ||
		uint64_t(atMs) + last - first >= uint64_t(target.durationMs) + (source.hasHitActivation ? 1u : 0u))
	{
		status =
			"The copied Collider schedule must fit inside the destination Stage. Move the playhead or extend the Stage first.";
		return false;
	}

	auto candidate = target;

	if (!hasTarget)
	{
		CopyValtanColliderFields(source, candidate);
	}
	else
	{
		if (source.hasHitActivation || target.hasHitActivation)
		{
			status =
				"A Stage owns one continuous Collider window. Paste it into an empty Stage; existing windows are preserved.";
			return false;
		}

		auto comparable = source;
		comparable.hitCount = target.hitCount;
		comparable.hitIntervalMs = target.hitIntervalMs;
		comparable.hitDelayMs = target.hitDelayMs;
		comparable.hitOffsetsMs = target.hitOffsetsMs;

		if (!SameValtanColliderDraft(comparable, target))
		{
			status =
				"This Stage already owns a different Collider shape, anchor, damage or reaction. Paste into an empty Stage; no existing Collider was replaced.";
			return false;
		}
	}

	if (source.hasHitActivation)
	{
		candidate.hitActivationStartMs = atMs;
	}
	else
	{
		vector<uint32_t> offsets;
		const auto appendOffsets =
			[&offsets](const Client::CBalanceTool::PATTERN_STAGE_EDIT& value, const int64_t shift)
		{
			for (uint32_t i = 0u; i < value.hitCount; ++i)
			{
				const uint32_t time =
					value.hitOffsetsMs.empty() ? value.hitDelayMs + i * value.hitIntervalMs : value.hitOffsetsMs[i];

				offsets.push_back(static_cast<uint32_t>(int64_t(time) + shift));
			}
		};

		if (hasTarget)
		{
			appendOffsets(target, 0);
		}

		appendOffsets(source, int64_t(atMs) - first);
		std::sort(offsets.begin(), offsets.end());

		if (offsets.size() > 64u || std::adjacent_find(offsets.begin(), offsets.end()) != offsets.end())
		{
			status =
				"Collider Paste overlaps an existing pulse or exceeds 64 pulses. Choose another playhead time; every existing pulse was preserved.";
			return false;
		}

		candidate.hitOffsetsMs = std::move(offsets);
		candidate.hitCount = static_cast<uint32_t>(candidate.hitOffsetsMs.size());
		candidate.hitDelayMs = 0u;
		candidate.hitIntervalMs = 0u;
	}

	target = std::move(candidate);

	return true;
}
// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Request_LaneAuthoring
// 새 콜라이더 박스의 모양·시간 등 편집 기본값을 설정한다.
bool_t InitializeDefaultValtanColliderBoxDraft(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft,
	const vector<string>& DamageProfiles,
	const int32_t iRequestedDamageProfile,
	string& Status)
{
	if (!Draft.colliderAddAdmitted || "NONE" != Draft.hitShape)
	{
		Status = "New Server collider BOX creation is not admitted for this Stage.";
		return false;
	}

	// 판단 1. DamageProfiles에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (DamageProfiles.empty())
	{
		Status = "New Server collider BOX creation requires one admitted damage.valtan. profile.";
		return false;
	}

	const int32_t iDamageProfile =
		(std::clamp)(iRequestedDamageProfile, 0, static_cast<int32_t>(DamageProfiles.size() - 1u));

	Draft.hitShape = "BOX";
	Draft.hitOuterRadius = 0.0;
	Draft.hitInnerRadius = 0.0;
	Draft.hitAngleDegrees = 0.0;
	Draft.hitLength = 8.0;
	Draft.hitHalfWidth = 2.5;
	Draft.hitCount = 1u;
	Draft.hitIntervalMs = 0u;
	Draft.hitDelayMs = 0u;
	Draft.hitOffsetsMs.clear();
	Draft.hasHitActivation = false;
	Draft.hitActivationStartMs = 0u;
	Draft.hitActivationLifetimeMs = 0u;
	Draft.hasHitAnchor = false;
	Draft.hitAnchorKind = "BOSS_CURRENT";
	Draft.hitAnchorForwardOffsetM = 0.0;
	Draft.hitAnchorRightOffsetM = 0.0;
	Draft.hitAnchorYawOffsetDegrees = 0.0;
	Draft.damageProfileId = DamageProfiles[static_cast<size_t>(iDamageProfile)];
	Draft.pushRangeM = 0.0;
	Draft.pushMs = 0u;
	Draft.knockdown = false;
	Draft.downMs = 0u;
	Draft.playerResponse = "DAMAGE";
	Draft.attachmentSlot = "NONE";
	Status = "Created a Server collider BOX draft (8.00 m x 2.50 m half-width).";

	return true;
}

// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails
// 두 콜라이더 초안의 편집 필드를 비교해 변경 여부를 확인한다.
bool_t SameValtanColliderDraft(
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& Left, const Client::CBalanceTool::PATTERN_STAGE_EDIT& Right)
{
	return Left.hitShape == Right.hitShape && Left.hitOuterRadius == Right.hitOuterRadius &&
		   Left.hitInnerRadius == Right.hitInnerRadius && Left.hitAngleDegrees == Right.hitAngleDegrees &&
		   Left.hitLength == Right.hitLength && Left.hitHalfWidth == Right.hitHalfWidth &&
		   Left.hitCount == Right.hitCount && Left.hitIntervalMs == Right.hitIntervalMs &&
		   Left.hitDelayMs == Right.hitDelayMs && Left.hitOffsetsMs == Right.hitOffsetsMs &&
		   Left.hasHitAnchor == Right.hasHitAnchor && Left.hitAnchorKind == Right.hitAnchorKind &&
		   Left.hitAnchorForwardOffsetM == Right.hitAnchorForwardOffsetM &&
		   Left.hitAnchorRightOffsetM == Right.hitAnchorRightOffsetM &&
		   Left.hitAnchorYawOffsetDegrees == Right.hitAnchorYawOffsetDegrees &&
		   Left.hasHitActivation == Right.hasHitActivation && Left.hitActivationStartMs == Right.hitActivationStartMs &&
		   Left.hitActivationLifetimeMs == Right.hitActivationLifetimeMs &&
		   Left.damageProfileId == Right.damageProfileId && Left.pushRangeM == Right.pushRangeM &&
		   Left.pushMs == Right.pushMs && Left.knockdown == Right.knockdown && Left.downMs == Right.downMs &&
		   Left.playerResponse == Right.playerResponse && Left.attachmentSlot == Right.attachmentSlot &&
		   Left.hasGripLocalOffset == Right.hasGripLocalOffset && Left.gripForwardM == Right.gripForwardM &&
		   Left.gripUpM == Right.gripUpM && Left.gripRightM == Right.gripRightM;
}
NS_END
