#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"

// 현재 pattern의 Stage·사건을 시간표의 행과 subrow로 투영한다. 캐시는 소비한 draft와 자원 revision에 맞춰 무효화한다.
#include "imgui.h"
#include "ValtanActionWorkbench.h"
#include "ValtanActionWorkbench_EditSupport.h"
#include "CompositionTimeline.h"
#include "ActionPresentationTimeline.h"
#include "Effect_Playback.h"
#include "Loading_EffectCatalog.h"
#include "SoundCueCatalog.h"
#include "RuntimeAssetRoot.h"
#include "Profiler.h"
#include "GameInstance.h"
#include "ValtanBossTool.h"

using namespace Client::ValtanWorkbenchDetail;

NS_BEGIN(Client::ValtanWorkbenchDetail)
// 직접 호출 위치 · CValtanActionWorkbench::Build_Timeline(ValtanActionWorkbench_TimelineLayout.cpp).
template <class ResolveDuration>
bool ResolveValtanSoundTimelineSpan(
	const Client::VALTAN_PATTERN_SOUND_CUE& cue,
	const vector<Client::ACTION_PRESENTATION_CLIP_TIMING>& timings,
	const size_t clipIndex,
	const uint32_t stageDurationMs,
	const vector<string>& variants,
	ResolveDuration&& resolveDuration,
	uint32_t& startMs,
	uint32_t& endMs)
{
	// 판단 1. clipIndex를 timings의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (variants.empty() || clipIndex >= timings.size() || !stageDurationMs)
	{
		return false;
	}

	const bool repeat = cue.eRepeatPolicy == Client::VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP;

	if (repeat && !timings[clipIndex].bLoop)
	{
		return false;
	}

	double firstStartMs = -1.0, lastEndMs = 0.0;

	for (uint64_t loop = 0u;; ++loop)
	{
		float sourceWallSeconds = 0.f;

		if (!Client::CActionPresentationTimeline::Resolve_CueWallOffset(
				timings,
				clipIndex,
				cue.iStartMs * .001f,
				loop,
				sourceWallSeconds))
		{
			return false;
		}

		const double triggerMs = sourceWallSeconds * 1000.0;

		if (triggerMs >= stageDurationMs)
		{
			break;
		}

		if (loop >= 16384u)
		{
			return false; // 잘못된 반복 입력에는 preview와 같은 반복 횟수 상한을 적용한다.
		}

		const auto occurrenceId = cue.strOccurrenceId + "/loop:" + std::to_string(loop);
		uint64_t selection = 14695981039346656037ull;

		for (const unsigned char c : occurrenceId)
		{
			selection = (selection ^ c) * 1099511628211ull;
		}

		const uint32_t naturalMs = resolveDuration(variants[selection % variants.size()]);
		const uint32_t offsetMs = cue.bHasPlaybackOffset ? cue.iPlaybackOffsetMs : 0u;

		if (naturalMs <= offsetMs)
		{
			return false;
		}

		const uint32_t durationMs =
			cue.bHasPlaybackDuration ? (std::min)(cue.iPlaybackDurationMs, naturalMs - offsetMs) : naturalMs - offsetMs;

		if (!durationMs)
		{
			return false;
		}

		if (firstStartMs < 0.0)
		{
			firstStartMs = triggerMs;
		}

		lastEndMs = (std::max)(lastEndMs, triggerMs + durationMs);

		if (!repeat)
		{
			break;
		}
	}

	if (firstStartMs < 0.0)
	{
		return false;
	}

	startMs = static_cast<uint32_t>(std::llround(firstStartMs));
	endMs = static_cast<uint32_t>(
		(std::min)(std::round(lastEndMs), static_cast<double>((numeric_limits<uint32_t>::max)())));

	return endMs > startMs;
}
// 각 반복에서 preview와 같은 고정 variation을 선택한다. WAV 길이는 실제 경과 시간 기준이며
// 원본 animation 재생률은 cue 시작 시각만 바꾼다.
uint32_t ResolveEffectDocumentSpanMs(const Client::EFFECT_DOCUMENT_DESC& Document)
{
	double endSeconds = 0.0;

	for (const auto& element : Document.Elements)
	{
		if (!element.bVisible)
		{
			continue;
		}

		const auto& shape = element.SourceRecipe.strRendererShape;
		const bool sourceParticle =
			element.SourceRecipe.bEnabled && (shape == "mesh" || shape == "sprite" || shape == "decal");

		endSeconds = (std::max)(endSeconds,
								static_cast<double>(
									Client::CEffectPlayback::Calculate_ElementEndSeconds(element, sourceParticle)));
	}

	for (const auto& cue : Document.ModelCues)
	{
		if (cue.bVisible)
		{
			endSeconds = (std::max)(endSeconds, static_cast<double>(Client::Effect_ModelCueEndSeconds(cue)));
		}
	}

	for (const auto& control : Document.OwnerControls)
	{
		// 판단 1. control.Keys에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!control.Keys.empty())
		{
			endSeconds =
				(std::max)(endSeconds, static_cast<double>(control.fStartSeconds + control.Keys.back().fSeconds));
		}
	}

	return std::isfinite(endSeconds) && endSeconds > 0.0
			   ? static_cast<uint32_t>((std::min)(std::ceil(endSeconds * 1000.0), 600000.0))
			   : 0u;
}

// CEffectV2Object와 같은 방출·Deactivate 정책으로 저작 tail의 상한을 계산한다.
// particle 난수나 이동 trail 표본에 따라 실제 종료는 이 상한보다 빠를 수 있다.
// 호출 위치 · ValtanWorkbenchDetail::ResolveEffectV2ResourceSpanMs (stop에 child.eStop 전달)
// document의 Desc·eType 값을 입력으로 사용한다.
EFFECT_V2_TIMELINE_SPAN ResolveEffectV2LeafSpanMs(
	const Client::EFFECT_V2_DOCUMENT* document,
	const double stopMs = -1.0,
	const Client::EFFECT_V2_CHILD_STOP stop = Client::EFFECT_V2_CHILD_STOP::KILL)
{
	// 판단 1. document의 멤버 Desc에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!document)
	{
		return {0.0, false, false};
	}

	const auto& params = document->Desc.Params;
	const double rate = params.fPlayRate;

	// 판단 2. rate는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
	if (!std::isfinite(rate) || rate <= 0.0 || !std::isfinite(params.fLifetime))
	{
		return {0.0, false, false};
	}

	const double infinity = (numeric_limits<double>::infinity)();
	const double emission =
		!params.bLoop && params.fLifetime > 0.f ? double(params.fLifetime) * 1000.0 / rate : infinity;
	double tail = 0.0;

	if (document->eType == Client::EFFECT_V2_TYPE::PARTICLE)
	{
		tail = (std::max)(.001, double(params.Particle.vLifetime.y)) * 1000.0 / rate;
	}
	else if (document->eType == Client::EFFECT_V2_TYPE::TRAIL)
	{
		tail = (std::max)(.001, double(params.Trail.fPointLifetime)) * 1000.0 / rate;
	}

	if (!std::isfinite(tail))
	{
		return {0.0, false, false};
	}

	double end = emission + tail;

	if (stopMs >= 0.0)
	{
		end =
			stop == Client::EFFECT_V2_CHILD_STOP::KILL ? (std::min)(end, stopMs) : (std::min)(emission, stopMs) + tail;
	}

	return std::isfinite(end) ? EFFECT_V2_TIMELINE_SPAN{end, true, false} : EFFECT_V2_TIMELINE_SPAN{0.0, true, true};
}

EFFECT_V2_TIMELINE_SPAN ResolveEffectV2ResourceSpanMs(
	const Client::EFFECT_V2_CATALOG_SNAPSHOT& snapshot,
	const Client::EFFECT_V2_BINDING& binding,
	const double clipStopMs)
{
	if (binding.strGroupId.empty())
	{
		return ResolveEffectV2LeafSpanMs(snapshot.Find_Document(binding.strEffectId), clipStopMs);
	}

	const auto* group = snapshot.Find_Group(binding.strGroupId);

	// 판단 1. group의 멤버 Children에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!group)
	{
		return {0.0, false, false};
	}

	EFFECT_V2_TIMELINE_SPAN result;

	// 판단 2. 조건을 만족한 시점의 반환값은 span이다. 끝까지 순회한 뒤의 반환값은 result이다.
	for (const auto& child : group->Children)
	{
		// Catalog 승인은 중첩 group을 거절하므로 여기서 별도의 중첩 실행 규칙을 만들지 않는다.
		if (child.eResourceKind != Client::EFFECT_V2_RESOURCE_KIND::LEAF)
		{
			return {0.0, false, false};
		}

		double stop = child.iDurationMs ? double(child.iStartMs) + child.iDurationMs : -1.0;
		const auto cap = [&stop](const double end)
		{
			if (end >= 0.0)
			{
				stop = stop < 0.0 ? end : (std::min)(stop, end);
			}
		};

		if (group->iDurationMs)
		{
			cap(group->iDurationMs);
		}

		cap(clipStopMs);

		// 이 child의 생성 시각보다 이른 stop은 허용된 occurrence를 만들 수 없다.
		if (stop >= 0.0 && stop <= child.iStartMs)
		{
			continue;
		}

		const auto span = ResolveEffectV2LeafSpanMs(
			snapshot.Find_Document(child.strEffectId),
			stop < 0.0 ? -1.0 : stop - child.iStartMs,
			child.eStop);

		if (!span.bResolved)
		{
			return span;
		}

		result.bUnbounded |= span.bUnbounded;
		result.fMilliseconds = (std::max)(result.fMilliseconds, double(child.iStartMs) + span.fMilliseconds);
	}

	return result;
}

// 호출 위치 · CValtanActionWorkbench::Build_Timeline (startMs에 Binding.iStartMs 전달)
uint32_t ResolveEffectV2TimelineEndMs(
	const EFFECT_V2_TIMELINE_SPAN& span,
	const double startMs,
	const double rate,
	const uint32_t stageEndMs,
	const Client::EFFECT_V2_STOP_POLICY stop)
{
	// 길이를 모르거나 무한한 resource에는 표시 범위만 정한다. 10분짜리 수명을 새로 만든다는 뜻이 아니며
	// 행 label에서 이 대체 표시임을 구분한다.
	double end = span.bResolved && !span.bUnbounded ? startMs + span.fMilliseconds / rate : double(stageEndMs);

	if (stop == Client::EFFECT_V2_STOP_POLICY::STAGE_END || stop == Client::EFFECT_V2_STOP_POLICY::CLIP_OCCURRENCE_END)
	{
		end = (std::min)(end, double(stageEndMs));
	}

	return static_cast<uint32_t>((std::clamp)(std::ceil(end), 0.0, double((numeric_limits<uint32_t>::max)())));
}
NS_END

NS_BEGIN(Client)
// 문서나 선택이 바뀐 뒤 오래된 타임라인 배치 캐시를 무효화한다.
void CValtanActionWorkbench::Invalidate_TimelineCache()
{
	m_strTimelineCachePatternId.clear();
	m_eTimelineCachePreviewPath = VALTAN_PATTERN_PREVIEW_PATH::END;
	m_iTimelineCacheDraftGeneration = ~uint64_t{0u};
	m_iTimelineCacheSoundGeneration = ~uint64_t{0u};
	m_iTimelineCacheEffectV2Revision = ~uint64_t{0u};
	m_iTimelineCacheEffectV1Revision = ~uint64_t{0u};
}

// 직접 호출 · CValtanActionWorkbench::Begin_WorkbenchFrame(ValtanActionWorkbench.cpp)
// 현재 문서 세대와 일치하는 타임라인 배치 캐시를 준비한다.
void CValtanActionWorkbench::Ensure_TimelineCache(const VALTAN_PATTERN_VIEW* const pPattern)
{
	// 판단 1. pPattern의 멤버 strPatternId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPattern)
	{
		m_TimelineItems.clear();
		Invalidate_TimelineCache();
		m_iTimelineDurationMs = 0u;
		m_iPlayheadMs = 0u;
		return;
	}

	const uint64_t iDraftGeneration = nullptr == m_pBalanceTool ? 0u : m_pBalanceTool->Get_ValtanDraftGeneration();
	const uint64_t iSoundGeneration =
		nullptr == m_pAnimationTool ? 0u : m_pAnimationTool->Get_ValtanCompositionPatternSoundDraftGeneration();
	const uint64_t iEffectV2Revision = CEffectV2Catalog::Get().Get_Revision();

	if (m_strTimelineCachePatternId == pPattern->strPatternId && m_eTimelineCachePreviewPath == m_ePreviewPath &&
		m_iTimelineCacheDraftGeneration == iDraftGeneration && m_iTimelineCacheSoundGeneration == iSoundGeneration &&
		m_iTimelineCacheEffectV2Revision == iEffectV2Revision &&
		m_iTimelineCacheEffectV1Revision == CEffectCatalog::Get_RuntimeRevision())
	{
		m_iPlayheadMs = (std::min)(m_iPlayheadMs, m_iTimelineDurationMs);
		return;
	}

	Build_Timeline(*pPattern);
	m_iPlayheadMs = (std::min)(m_iPlayheadMs, m_iTimelineDurationMs);
}

// 선택한 preview Stage 경로의 누적 ms 위에 Animation·Effect·Sound·판정 행을 배치한다.
// 각 행에는 원본을 다시 찾을 ID와 수정 가능 여부를 남긴다. pixel 폭·겹침 subrow는 표시용이며 Server 시각을 바꾸지 않는다.
void CValtanActionWorkbench::Build_Timeline(const VALTAN_PATTERN_VIEW& Pattern)
{
	m_TimelineItems.clear();
	bool_t bPatternSoundDirty = false;
	string PatternSoundStatus;
	const VALTAN_PATTERN_SOUND_CUE_DOCUMENT* const pPatternSounds =
		VALTAN_VIEW_ADMISSION::ADMITTED != m_eAdmission || nullptr == m_pAnimationTool
			? nullptr
			: m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(bPatternSoundDirty, PatternSoundStatus);
	CSoundCueCatalog::EVENT_VARIANTS SoundEvents;
	unordered_map<string, uint32_t> SoundDurations;
	unordered_map<string, f32_t> SoundClipDurations;
	string SoundCatalogStatus;

	if (pPatternSounds)
	{
		(void)CSoundCueCatalog::Load_ClassSnapshot("Valtan", SoundEvents, SoundCatalogStatus);
	}

	const auto ResolveSoundDuration = [&SoundDurations](const string& assetId)
	{
		const auto [entry, inserted] = SoundDurations.try_emplace(assetId, 0u);

		if (inserted)
		{
			const auto path = CRuntimeAssetRoot::Resolve(assetId);

			if (!path.empty())
			{
				(void)CGameInstance::Get().Get_SoundDurationMs(path.wstring(), entry->second);
			}
		}

		return entry->second;
	};

	const shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pEffectV2Snapshot = CEffectV2Catalog::Get().Get_Snapshot();

	vector<const VALTAN_STAGE_VIEW*> PreviewStages;
	string PreviewPathStatus;

	if (!CValtanPatternTree::Build_PreviewStagePath(Pattern, m_ePreviewPath, PreviewStages, PreviewPathStatus))
	{
		if (VALTAN_PATTERN_PREVIEW_PATH::NORMAL == m_ePreviewPath || !CValtanPatternTree::Build_PreviewStagePath(
																		 Pattern,
																		 VALTAN_PATTERN_PREVIEW_PATH::NORMAL,
																		 PreviewStages,
																		 PreviewPathStatus))
		{
			m_iTimelineDurationMs = 0u;
			m_strTimelineCachePatternId = Pattern.strPatternId;
			m_eTimelineCachePreviewPath = m_ePreviewPath;
			m_iTimelineCacheDraftGeneration =
				nullptr == m_pBalanceTool ? 0u : m_pBalanceTool->Get_ValtanDraftGeneration();
			m_iTimelineCacheSoundGeneration =
				nullptr == m_pAnimationTool ? 0u : m_pAnimationTool->Get_ValtanCompositionPatternSoundDraftGeneration();
			m_iTimelineCacheEffectV2Revision = CEffectV2Catalog::Get().Get_Revision();
			++m_iTimelineBuildSerial;
			m_strStatus = "Sequencer branch rejected: " + PreviewPathStatus;
			return;
		}

		m_ePreviewPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
		m_iPreviewDraftGeneration = 0u;
		m_strStatus = "Selected branch is unavailable for this Pattern; Sequencer returned to Normal / Timeout.";
	}

	uint64_t iStageBaseMs = 0u;

	for (const VALTAN_STAGE_VIEW* const pStage : PreviewStages)
	{
		if (nullptr == pStage)
		{
			continue;
		}

		const VALTAN_STAGE_VIEW& Stage = *pStage;
		uint32_t iStageDurationMs = Stage.iDurationMs;
		CBalanceTool::PATTERN_STAGE_EDIT StageDraft;
		bool_t bHasStageDraft = false;

		if (VALTAN_VIEW_ADMISSION::ADMITTED == m_eAdmission && nullptr != m_pBalanceTool)
		{
			string DraftStatus;
			bHasStageDraft =
				m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, StageDraft, DraftStatus);

			if (bHasStageDraft)
			{
				iStageDurationMs = StageDraft.durationMs;
			}
		}

		const auto ResolveSourceToStageMs = [&Stage, &StageDraft, bHasStageDraft, iStageDurationMs, this](
												const string& strClipOccurrenceId,
												const uint32_t iSourceMs)
		{
			if (!bHasStageDraft)
			{
				return Resolve_ClipSourceToStageMs(Stage, strClipOccurrenceId, iSourceMs);
			}

			uint64_t iWallCursorMs = 0u;

			for (const CBalanceTool::ANIMATION_SLOT_EDIT& Slot : StageDraft.animationSlots)
			{
				if (Slot.clipOccurrenceId == strClipOccurrenceId)
				{
					const uint32_t iLocalSourceMs =
						iSourceMs > Slot.sourceStartMs ? iSourceMs - Slot.sourceStartMs : 0u;
					const uint64_t iLocalWallMs =
						static_cast<uint64_t>(std::llround(static_cast<double>(iLocalSourceMs) / Slot.playRate));

					return static_cast<uint32_t>(
						(std::min)(iWallCursorMs + iLocalWallMs, static_cast<uint64_t>(iStageDurationMs)));
				}

				const uint32_t iSlotWallMs =
					0u == Slot.playMs
						? (iStageDurationMs > iWallCursorMs ? static_cast<uint32_t>(iStageDurationMs - iWallCursorMs)
															: 0u)
						: static_cast<uint32_t>(std::llround(static_cast<double>(Slot.playMs) / Slot.playRate));

				iWallCursorMs += iSlotWallMs;
			}

			return 0u;
		};
		const uint32_t iStageStartMs = static_cast<uint32_t>(SaturatingU32(iStageBaseMs));
		const uint32_t iStageEndMs =
			static_cast<uint32_t>(SaturatingU32(iStageBaseMs + static_cast<uint64_t>(iStageDurationMs)));

		m_TimelineItems.push_back(
			{DETAIL_OWNER::GAMEPLAY_STAGE,
			 TIMELINE_LANE::STAGE,
			 Pattern.strPatternId,
			 Stage.strStageId,
			 Stage.strStageId,
			 {},
			 Stage.strStageId + " | " + StageSequenceRoleLabel(Stage),
			 iStageStartMs,
			 iStageEndMs,
			 bHasStageDraft && StageDraft.durationEditable});

		const string strEffectiveHitShape = bHasStageDraft ? StageDraft.hitShape : Stage.strHitShape;

		if (!strEffectiveHitShape.empty() && "NONE" != strEffectiveHitShape)
		{
			const bool_t bHasHitActivation = bHasStageDraft ? StageDraft.hasHitActivation : Stage.bHasHitActivation;
			const uint32_t iHitActivationStartMs =
				bHasStageDraft ? StageDraft.hitActivationStartMs : Stage.iHitActivationStartMs;
			const uint32_t iHitActivationLifetimeMs =
				bHasStageDraft ? StageDraft.hitActivationLifetimeMs : Stage.iHitActivationLifetimeMs;
			const uint32_t iHitDelayMs = bHasStageDraft ? StageDraft.hitDelayMs : Stage.iHitDelayMs;
			const uint32_t iHitIntervalMs = bHasStageDraft ? StageDraft.hitIntervalMs : Stage.iHitIntervalMs;
			const uint32_t iHitCount = bHasStageDraft ? StageDraft.hitCount : Stage.iHitCount;
			const vector<uint32_t>& HitOffsets = bHasStageDraft ? StageDraft.hitOffsetsMs : Stage.HitOffsetsMs;
			uint32_t iFirstHitMs = iHitDelayMs;
			uint32_t iLastHitMs = iHitDelayMs;

			if (bHasHitActivation)
			{
				iFirstHitMs = iHitActivationStartMs;
				iLastHitMs = static_cast<uint32_t>(
					(std::min)(static_cast<uint64_t>(iStageDurationMs),
							   static_cast<uint64_t>(iHitActivationStartMs) + iHitActivationLifetimeMs));
			}
			else if (!HitOffsets.empty())
			{
				iFirstHitMs = *std::min_element(HitOffsets.begin(), HitOffsets.end());
				iLastHitMs = *std::max_element(HitOffsets.begin(), HitOffsets.end());
			}
			else if (iHitCount > 1u)
			{
				iLastHitMs += iHitIntervalMs * (iHitCount - 1u);
			}

			m_TimelineItems.push_back(
				{DETAIL_OWNER::GAMEPLAY_STAGE,
				 TIMELINE_LANE::COLLIDER,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 Stage.strStageId + "/collider",
				 {},
				 string("CAPTURE" == Stage.strPlayerResponse ? "GRAB " : "DAMAGE ") + strEffectiveHitShape + " | " +
					 (bHasHitActivation ? "active " + std::to_string(iHitActivationLifetimeMs) + " ms"
										: std::to_string(iHitCount) + " hit(s)"),
				 iStageStartMs + (std::min)(iFirstHitMs, iStageDurationMs),
				 iStageStartMs + (std::min)(iLastHitMs, iStageDurationMs),
				 bHasStageDraft && StageDraft.colliderTuneAdmitted});
		}

		/* 플레이어와 관계된 나머지 Server 판정도 같은 lane에 읽기 전용으로 표시한다.
		   Stage 내내 열린 counter hurt proxy와 combat object의 donut·도끼·발사체가 대상이다.
		   combat object의 타격 시각은 해당 pipeline이 별도로 소유한다. */
		if (Stage.CounterProxy.has_value())
		{
			const VALTAN_COUNTER_PROXY_VIEW& Proxy = *Stage.CounterProxy;
			char ProxyLabel[160]{};
			std::snprintf(
				ProxyLabel,
				sizeof(ProxyLabel),
				"COUNTER proxy | %s r %.2f m%s",
				Proxy.strKind.c_str(),
				Proxy.fRadiusM,
				Proxy.fArcDegrees > 0.f ? " (arc)" : "");
			m_TimelineItems.push_back(
				{DETAIL_OWNER::GAMEPLAY_STAGE,
				 TIMELINE_LANE::COLLIDER,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 Stage.strStageId + "/counter-proxy",
				 {},
				 ProxyLabel,
				 iStageStartMs,
				 iStageEndMs,
				 false});
		}

		// 판단 1. m_TimelineItems에 넣을 값은 Stage.CombatObjectEffects의 각 항목에서 가져온다.
		for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Object : Stage.CombatObjectEffects)
		{
			if (Object.Hits.empty() && Object.HitOffsetsMs.empty())
			{
				continue;
			}

			/* 생성 wave마다 첫 offset+간격을 나타내는 부모 행 하나를 만들고, object에 시간별 타격이 있으면
			   그 wave 안의 각 hit offset도 행으로 만든다. 각 행은 archetype을 stable ID로 사용해 같은 Combat Object Details 소유자를 찾는다. */
			const uint32_t iWaveCount = (std::max)(Object.iSpawnScheduleCount, 1u);
			constexpr uint32_t MAX_TIMELINE_WAVES = 8u;
			const string strHitCount =
				std::to_string((std::max)(Object.Hits.size(), Object.HitOffsetsMs.size())) + " hit(s)";

			for (uint32_t iWave = 0u; iWave < iWaveCount && iWave < MAX_TIMELINE_WAVES; ++iWave)
			{
				const uint32_t iWaveStartMs = static_cast<uint32_t>(SaturatingU32(
					static_cast<uint64_t>(iStageStartMs) + Object.iFirstSpawnOffsetMs +
					static_cast<uint64_t>(Object.iSpawnIntervalMs) * iWave));
				const uint32_t iWaveEndMs =
					static_cast<uint32_t>(SaturatingU32(static_cast<uint64_t>(iWaveStartMs) + Object.iLifetimeMs));
				const string strWave = iWaveCount > 1u
										   ? " wave " + std::to_string(iWave + 1u) + "/" + std::to_string(iWaveCount)
										   : string();

				m_TimelineItems.push_back(
					{DETAIL_OWNER::COMBAT_OBJECT,
					 TIMELINE_LANE::COLLIDER,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 Object.strCombatObjectArchetypeId,
					 {},
					 "OBJECT " + Object.strCombatObjectArchetypeId + strWave + " | " + strHitCount,
					 iWaveStartMs,
					 iWaveEndMs,
					 false});

				// 판단 1-1. m_TimelineItems에 넣을 값은 Object.HitOffsetsMs의 각 항목에서 가져온다.
				for (const uint32_t iHitOffsetMs : Object.HitOffsetsMs)
				{
					const uint32_t iHitMs =
						static_cast<uint32_t>(SaturatingU32(static_cast<uint64_t>(iWaveStartMs) + iHitOffsetMs));

					m_TimelineItems.push_back(
						{DETAIL_OWNER::COMBAT_OBJECT,
						 TIMELINE_LANE::COLLIDER,
						 Pattern.strPatternId,
						 Stage.strStageId,
						 Object.strCombatObjectArchetypeId,
						 {},
						 "HIT " + Object.strCombatObjectArchetypeId + strWave + " @+" + std::to_string(iHitOffsetMs) +
							 " ms",
						 iHitMs,
						 iHitMs,
						 false});
				}
			}
		}

		for (const VALTAN_STAGE_BRANCH_VIEW& Branch : Stage.Branches)
		{
			const string strTarget = BuildBranchTargetLabel(Branch);
			const bool_t bCounterBranch = "COUNTER_HIT" == Branch.strOutcome;

			m_TimelineItems.push_back(
				{DETAIL_OWNER::GAMEPLAY_STAGE,
				 TIMELINE_LANE::LOGIC,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 BuildBranchStableId(Stage.strStageId, Branch.strOutcome),
				 {},
				 Branch.strOutcome + " -> " + strTarget,
				 iStageStartMs,
				 iStageEndMs,
				 bHasStageDraft && bCounterBranch && "WINDUP" == StageDraft.stageKind});
		}

		const vector<VALTAN_STAGE_ACTION_VIEW>& EffectiveActions = bHasStageDraft ? StageDraft.actions : Stage.Actions;

		for (const VALTAN_STAGE_ACTION_VIEW& Action : EffectiveActions)
		{
			const bool spawn = Action.strKind.find("SPAWN_COMBAT_OBJECT") == 0u;
			const bool world = Action.strKind == "TRIGGER_WORLD_EVENT_SET";
			const auto lane = spawn ? TIMELINE_LANE::SUMMON : (world ? TIMELINE_LANE::WORLD : TIMELINE_LANE::LOGIC);
			const string id =
				Stage.strStageId + "/action/" + Action.strKind + "/" + Action.strTargetId + "/" + Action.strTrigger;
			const uint32_t start = Action.strTrigger == "EXIT" ? iStageEndMs : iStageStartMs;

			m_TimelineItems.push_back(
				{DETAIL_OWNER::GAMEPLAY_STAGE,
				 lane,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 id,
				 Action.strTargetId,
				 Action.strKind + " | " + Action.strTargetId + " [" + Action.strTrigger + "]",
				 start,
				 Action.strTrigger == "EXIT" ? start : iStageEndMs,
				 bHasStageDraft && !spawn &&
					 !(Action.strKind == "SET_BOSS_FLAG" &&
					   (Action.strTargetId == "boss.flag.counterable" || Action.strTargetId == "boss.flag.groggy"))});
		}

		if ((bHasStageDraft && StageDraft.portalRushMotionEditable) || Stage.Motion.has_value())
		{
			const string strMotionKind = bHasStageDraft ? StageDraft.motionKind : Stage.Motion->strKind;

			if ("PORTAL_TARGET_RUSH" == strMotionKind)
			{
				const uint32_t iRetargetDelayMs =
					bHasStageDraft ? StageDraft.portalRetargetDelayMs : Stage.Motion->iRetargetDelayMs;
				const double fSpeedMps = bHasStageDraft ? StageDraft.portalSpeedMps : Stage.Motion->fSpeedMps;
				const double fDistanceM = bHasStageDraft ? StageDraft.portalDistanceM : Stage.Motion->fDistance;
				const uint32_t iTravelMs =
					std::isfinite(fSpeedMps) && std::isfinite(fDistanceM) && fSpeedMps > 0.0 && fDistanceM > 0.0
						? static_cast<uint32_t>(std::ceil(fDistanceM / fSpeedMps * 1000.0))
						: 0u;
				const uint32_t iDelayEndMs = (std::min)(iRetargetDelayMs, iStageDurationMs);
				const uint32_t iTravelEndMs = static_cast<uint32_t>((
					std::min)(static_cast<uint64_t>(iStageDurationMs), static_cast<uint64_t>(iDelayEndMs) + iTravelMs));
				const uint32_t iTrailingGapMs = iStageDurationMs - iTravelEndMs;

				m_TimelineItems.push_back(
					{DETAIL_OWNER::GAMEPLAY_STAGE,
					 TIMELINE_LANE::LOGIC,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 Stage.strStageId + "/motion/delay",
					 {},
					 "Target Delay | " + std::to_string(iDelayEndMs) + " ms",
					 iStageStartMs,
					 iStageStartMs + iDelayEndMs,
					 false});
				ostringstream RushLabel;
				RushLabel << "Rush | " << iTravelMs << " ms / " << std::fixed << std::setprecision(1) << fDistanceM
						  << " m";
				m_TimelineItems.push_back(
					{DETAIL_OWNER::GAMEPLAY_STAGE,
					 TIMELINE_LANE::LOGIC,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 Stage.strStageId + "/motion/travel",
					 {},
					 RushLabel.str(),
					 iStageStartMs + iDelayEndMs,
					 iStageStartMs + iTravelEndMs,
					 false});
				m_TimelineItems.push_back(
					{DETAIL_OWNER::GAMEPLAY_STAGE,
					 TIMELINE_LANE::LOGIC,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 Stage.strStageId + "/motion/gap",
					 {},
					 "Gap | " + std::to_string(iTrailingGapMs) + " ms",
					 iStageStartMs + iTravelEndMs,
					 iStageEndMs,
					 false});
			}
			else
			{
				m_TimelineItems.push_back(
					{DETAIL_OWNER::GAMEPLAY_STAGE,
					 TIMELINE_LANE::LOGIC,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 Stage.strStageId + "/motion/" + strMotionKind,
					 {},
					 "TO_ARENA_CENTER" == strMotionKind
						 ? "Move to arena center | " + std::to_string(iStageDurationMs) + " ms"
						 : "Motion | " + strMotionKind,
					 iStageStartMs,
					 iStageEndMs,
					 bHasStageDraft && StageDraft.portalRushMotionEditable});
			}
		}

		const string& strAimTargetPolicy = bHasStageDraft ? StageDraft.aimTargetPolicy : Stage.strAimTargetPolicy;

		if (!strAimTargetPolicy.empty())
		{
			m_TimelineItems.push_back(
				{DETAIL_OWNER::GAMEPLAY_STAGE,
				 TIMELINE_LANE::LOGIC,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 Stage.strStageId + "/aim",
				 {},
				 "Aim | " + strAimTargetPolicy,
				 iStageStartMs,
				 iStageEndMs,
				 false});
		}

		uint64_t iAnimationCursorMs = iStageBaseMs;

		if (bHasStageDraft)
		{
			for (const CBalanceTool::ANIMATION_SLOT_EDIT& Slot : StageDraft.animationSlots)
			{
				const uint32_t iStartMs = static_cast<uint32_t>(SaturatingU32(iAnimationCursorMs));
				const uint32_t iWallMs =
					0u == Slot.playMs
						? (iStageDurationMs > iAnimationCursorMs - iStageBaseMs
							   ? static_cast<uint32_t>(iStageDurationMs - (iAnimationCursorMs - iStageBaseMs))
							   : 0u)
						: static_cast<uint32_t>(std::llround(static_cast<double>(Slot.playMs) / Slot.playRate));

				iAnimationCursorMs += iWallMs;
				m_TimelineItems.push_back(
					{DETAIL_OWNER::ANIMATION,
					 TIMELINE_LANE::ANIMATION,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 Slot.clipOccurrenceId,
					 Slot.clip,
					 Slot.repeatUntilStageEnd ? Slot.clip + " [loop to Stage end]" : Slot.clip,
					 iStartMs,
					 static_cast<uint32_t>(SaturatingU32(iAnimationCursorMs)),
					 StageDraft.animationEditable});
				m_TimelineItems.back().bLoopsToStageEnd = Slot.repeatUntilStageEnd;
			}
		}
		else
		{
			for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : Stage.ClipOccurrences)
			{
				const uint32_t iStartMs = static_cast<uint32_t>(SaturatingU32(iAnimationCursorMs));
				iAnimationCursorMs += Clip.iAuthoringWallMs;
				m_TimelineItems.push_back(
					{DETAIL_OWNER::ANIMATION,
					 TIMELINE_LANE::ANIMATION,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 Clip.strClipOccurrenceId,
					 Clip.strClipName,
					 Clip.strClipName,
					 iStartMs,
					 static_cast<uint32_t>(SaturatingU32(iAnimationCursorMs)),
					 false});
			}
		}

		for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Stage.ProductCues)
		{
			const uint32_t iLocalStartMs = Cue.bUsesStageClock
											   ? Cue.iStageOffsetMs
											   : ResolveSourceToStageMs(Cue.strClipOccurrenceId, Cue.iSourceStartMs);
			uint32_t iLocalEndMs = iLocalStartMs;

			// 판단 2. 자연 수명 cue는 순간 marker가 아닌 resource 시각을 가진다.
			// revision으로 무효화된 timeline을 다시 만들 때만 문서를 읽는다.
			if (const auto document = CEffectCatalog::Find(Cue.strEffectAssetId))
			{
				double rate = 1.0;

				for (const auto& clip : Stage.ClipOccurrences)
				{
					if (clip.strClipOccurrenceId == Cue.strClipOccurrenceId && clip.fPlayRate > 0.f)
					{
						rate = clip.fPlayRate;
					}
				}

				if (bHasStageDraft)
				{
					for (const auto& slot : StageDraft.animationSlots)
					{
						if (slot.clipOccurrenceId == Cue.strClipOccurrenceId && slot.playRate > 0.0)
						{
							rate = slot.playRate;
						}
					}
				}

				const uint32_t span = ResolveEffectDocumentSpanMs(*document);
				const uint32_t sourceSeek = ResolveEffectPlaybackOffsetMs(Cue);
				const uint64_t remaining = static_cast<uint64_t>(
					std::ceil(static_cast<double>(span > sourceSeek ? span - sourceSeek : 0u) / rate));

				iLocalEndMs = static_cast<uint32_t>(SaturatingU32(uint64_t(iLocalStartMs) + remaining));
			}

			if (Cue.bHasSourceEnd)
			{
				double rate = 1.0;

				for (const auto& clip : Stage.ClipOccurrences)
				{
					if (clip.strClipOccurrenceId == Cue.strClipOccurrenceId && clip.fPlayRate > 0.f)
					{
						rate = clip.fPlayRate;
					}
				}

				if (bHasStageDraft)
				{
					for (const auto& slot : StageDraft.animationSlots)
					{
						if (slot.clipOccurrenceId == Cue.strClipOccurrenceId && slot.playRate > 0.0)
						{
							rate = slot.playRate;
						}
					}
				}

				// 명시적 ONCE의 잔여 수명은 소유 Stage가 끝난 뒤에도 resource 시각을 유지한다.
				const auto span = Cue.iSourceEndMs > Cue.iSourceStartMs
									  ? static_cast<uint64_t>(std::ceil((Cue.iSourceEndMs - Cue.iSourceStartMs) / rate))
									  : 0u;

				iLocalEndMs = static_cast<uint32_t>(SaturatingU32(uint64_t(iLocalStartMs) + span));
			}

			if ("each_loop" == Cue.strRepeatPolicy)
			{
				iLocalEndMs = (std::max)(iLocalEndMs, iStageDurationMs);
			}

			m_TimelineItems.push_back(
				{DETAIL_OWNER::EFFECT,
				 TIMELINE_LANE::EFFECT,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 Cue.strOccurrenceId,
				 Cue.strEffectAssetId,
				 Cue.strEffectAssetId + " [" + Cue.strStopPolicy + "/" + Cue.strRepeatPolicy + "]",
				 iStageStartMs + (std::min)(iLocalStartMs, iStageDurationMs),
				 static_cast<uint32_t>(SaturatingU32(uint64_t(iStageStartMs) + iLocalEndMs)),
				 true});
		}

		for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Object : Stage.CombatObjectEffects)
		{
			const uint32_t iObjectStartMs =
				static_cast<uint32_t>(SaturatingU32(static_cast<uint64_t>(iStageStartMs) + Object.iFirstSpawnOffsetMs));
			const uint32_t iObjectEndMs =
				static_cast<uint32_t>(SaturatingU32(static_cast<uint64_t>(iObjectStartMs) + Object.iLifetimeMs));
			const string& strTimelineResource =
				Object.strEffectV2GroupId.empty() ? Object.strEffectAssetId : Object.strEffectV2GroupId;
			string strSpawnSummary = " x" + std::to_string(Object.iSpawnValue);

			if (!Object.strVolleyPolicy.empty())
			{
				strSpawnSummary += " | waves " + std::to_string(Object.iSpawnScheduleCount) + " every " +
								   std::to_string(Object.iSpawnIntervalMs) + "ms";

				if (0u != Object.iArenaRandomCount)
				{
					strSpawnSummary += " | arena random " + std::to_string(Object.iArenaRandomCount);
				}
			}

			m_TimelineItems.push_back(
				{DETAIL_OWNER::COMBAT_OBJECT,
				 TIMELINE_LANE::SUMMON,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 Object.strCombatObjectArchetypeId,
				 strTimelineResource,
				 "World Object" + strSpawnSummary + " @+" + std::to_string(Object.iFirstSpawnOffsetMs) + "ms | " +
					 (Object.strEffectV2GroupId.empty() ? "V1 " : "V2 Group ") + strTimelineResource,
				 iObjectStartMs,
				 iObjectEndMs,
				 bHasStageDraft});
		}

		if (nullptr != pEffectV2Snapshot && pEffectV2Snapshot->Is_Ready())
		{
			const auto AppendEffectV2TimelineRow = [this, &Pattern, &Stage, iStageStartMs](
													   const EFFECT_V2_BINDING& Binding,
													   const uint32_t iLocalStartMs,
													   const uint32_t iLocalEndMs,
													   const string_view strClipOccurrenceId,
													   const f32_t fClipPlayRate,
													   const bool_t bRepeatUntilStageEnd,
													   const EFFECT_V2_TIMELINE_SPAN& Span)
			{
				const bool_t bGroup = !Binding.strGroupId.empty();
				const string& strResourceId = bGroup ? Binding.strGroupId : Binding.strEffectId;
				const string strStableId = BuildEffectV2BindingStableId(Binding, strClipOccurrenceId);
				string strLabel = string("V2 ") + (bGroup ? "Group | " : "Leaf | ") + strResourceId;

				if (EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE == Binding.eClockBasis)
				{
					strLabel += " | Clip " + string(strClipOccurrenceId);

					if (bRepeatUntilStageEnd)
					{
						strLabel += " [each loop]";
					}
				}

				if (!Span.bResolved)
				{
					strLabel += " [duration unresolved: shown to Stage end]";
				}
				else if (Span.bUnbounded)
				{
					strLabel += " [unbounded: shown to Stage end]";
				}

				m_TimelineItems.push_back(
					{DETAIL_OWNER::EFFECT,
					 TIMELINE_LANE::EFFECT,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 strStableId,
					 strResourceId,
					 std::move(strLabel),
					 static_cast<uint32_t>(SaturatingU32(uint64_t(iStageStartMs) + iLocalStartMs)),
					 static_cast<uint32_t>(SaturatingU32(uint64_t(iStageStartMs) + iLocalEndMs)),
					 false,
					 true,
					 bGroup,
					 Binding.iStartMs,
					 string(strClipOccurrenceId),
					 fClipPlayRate});
			};

			for (const EFFECT_V2_BINDING& Binding : pEffectV2Snapshot->Get_BossValtanBindings())
			{
				// 판단 3. 이번 순회가 찾는 패턴 ID는 Pattern다. Binding.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (Binding.strPatternId != Pattern.strPatternId || Binding.strStageId != Stage.strStageId ||
					Binding.strActionId != Stage.strActionId)
				{
					continue;
				}

				// 판단 4. EFFECT_V2_CLOCK_BASIS::STAGE 상태에 들어온 경우의 동작은 ResolveEffectV2ResourceSpanMs 호출로 처리한다.
				if (EFFECT_V2_CLOCK_BASIS::STAGE == Binding.eClockBasis)
				{
					if (Binding.iStartMs >= iStageDurationMs)
					{
						continue;
					}

					const auto span = ResolveEffectV2ResourceSpanMs(*pEffectV2Snapshot, Binding);
					const uint32_t end = ResolveEffectV2TimelineEndMs(
						span,
						Binding.iStartMs,
						1.0,
						iStageDurationMs,
						Binding.eStopPolicy);

					AppendEffectV2TimelineRow(Binding, Binding.iStartMs, end, {}, 1.f, false, span);
					continue;
				}

				if (EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE != Binding.eClockBasis ||
					Binding.strClipOccurrenceId.empty())
				{
					continue;
				}

				const auto ProjectClipBinding =
					[&Binding, &AppendEffectV2TimelineRow, &pEffectV2Snapshot, iStageDurationMs](
						const string& strClipName,
						const string& strClipOccurrenceId,
						const uint32_t iSourceStartMs,
						const uint32_t iSourcePlayMs,
						const double fPlayRate,
						const bool_t bRepeatUntilStageEnd,
						const uint32_t iClipWallStartMs,
						const uint32_t iClipWallEndMs)
				{
					(void)strClipName;

					if (Binding.strClipOccurrenceId != strClipOccurrenceId || Binding.iStartMs < iSourceStartMs ||
						!std::isfinite(fPlayRate) || fPlayRate <= 0.0)
					{
						return;
					}

					const uint64_t sourceEnd = uint64_t(iSourceStartMs) + iSourcePlayMs;

					if (iSourcePlayMs && Binding.iStartMs >= sourceEnd)
					{
						return;
					}

					const double start =
						double(iClipWallStartMs) + double(Binding.iStartMs - iSourceStartMs) / fPlayRate;

					if (start >= iClipWallEndMs || start >= iStageDurationMs)
					{
						return;
					}

					const bool repeat =
						bRepeatUntilStageEnd && EFFECT_V2_REPEAT_POLICY::EACH_LOOP == Binding.eRepeatPolicy;

					// clip 종료는 child의 Kill/Deactivate 방식을 따른다.
					// Stage 끝에서는 STAGE_END와 CLIP_OCCURRENCE_END 모두 추가로 종료한다.
					const double period = iSourcePlayMs ? double(iSourcePlayMs) / fPlayRate : 0.0;
					const double firstClipEnd =
						repeat && period > 0.0 ? (std::min)(double(iClipWallEndMs), double(iClipWallStartMs) + period)
											   : double(iClipWallEndMs);
					const double clipStop = Binding.eStopPolicy == EFFECT_V2_STOP_POLICY::CLIP_OCCURRENCE_END
												? (std::max)(0.0, (firstClipEnd - start) * fPlayRate)
												: -1.0;
					auto span = ResolveEffectV2ResourceSpanMs(*pEffectV2Snapshot, Binding, clipStop);
					double lastStart = start;

					if (repeat && period > 0.0)
					{
						const double epochs =
							(std::max)(0.0, std::ceil((double(iClipWallEndMs) - start) / period) - 1.0);

						lastStart += epochs * period;

						// 마지막 반복 구간은 Stage 끝에서 잘릴 수 있다.
						if (Binding.eStopPolicy == EFFECT_V2_STOP_POLICY::CLIP_OCCURRENCE_END)
						{
							span = ResolveEffectV2ResourceSpanMs(
								*pEffectV2Snapshot,
								Binding,
								(std::max)(0.0, (double(iClipWallEndMs) - lastStart) * fPlayRate));
						}
					}
					else if (repeat)
					{
						span.bResolved = false; // 이 snapshot에는 native 반복 주기가 없다.
					}

					const uint32_t end =
						ResolveEffectV2TimelineEndMs(span, lastStart, fPlayRate, iStageDurationMs, Binding.eStopPolicy);

					AppendEffectV2TimelineRow(
						Binding,
						static_cast<uint32_t>(std::llround(start)),
						end,
						strClipOccurrenceId,
						static_cast<f32_t>(fPlayRate),
						repeat,
						span);
				};

				uint64_t iClipWallCursorMs = 0u;

				if (bHasStageDraft)
				{
					for (const CBalanceTool::ANIMATION_SLOT_EDIT& Slot : StageDraft.animationSlots)
					{
						// 판단 5. Slot.playRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
						if (!std::isfinite(Slot.playRate) || Slot.playRate <= 0.0)
						{
							continue;
						}

						const uint64_t iRemainingStageMs =
							iStageDurationMs > iClipWallCursorMs ? iStageDurationMs - iClipWallCursorMs : 0u;
						const uint64_t iClipWallMs =
							Slot.repeatUntilStageEnd || 0u == Slot.playMs
								? iRemainingStageMs
								: static_cast<uint64_t>(std::llround(static_cast<double>(Slot.playMs) / Slot.playRate));
						const uint32_t iClipWallStartMs = static_cast<uint32_t>(
							(std::min)(iClipWallCursorMs, static_cast<uint64_t>(iStageDurationMs)));
						const uint32_t iClipWallEndMs = static_cast<uint32_t>(
							(std::min)(iClipWallCursorMs + iClipWallMs, static_cast<uint64_t>(iStageDurationMs)));

						ProjectClipBinding(
							Slot.clip,
							Slot.clipOccurrenceId,
							Slot.sourceStartMs,
							Slot.playMs,
							Slot.playRate,
							Slot.repeatUntilStageEnd,
							iClipWallStartMs,
							iClipWallEndMs);
						iClipWallCursorMs += iClipWallMs;
					}
				}
				else
				{
					for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : Stage.ClipOccurrences)
					{
						const uint32_t iClipWallStartMs = static_cast<uint32_t>(
							(std::min)(iClipWallCursorMs, static_cast<uint64_t>(iStageDurationMs)));
						const uint32_t iClipWallEndMs =
							static_cast<uint32_t>((std::min)(iClipWallCursorMs + Clip.iAuthoringWallMs,
															 static_cast<uint64_t>(iStageDurationMs)));

						ProjectClipBinding(
							Clip.strClipName,
							Clip.strClipOccurrenceId,
							Clip.iSourceStartMs,
							Clip.iPlayMs,
							Clip.fPlayRate,
							Clip.bLoop,
							iClipWallStartMs,
							iClipWallEndMs);
						iClipWallCursorMs += Clip.iAuthoringWallMs;
					}
				}
			}
		}

		if (pPatternSounds && std::any_of(
								  pPatternSounds->Cues.begin(),
								  pPatternSounds->Cues.end(),
								  [&](const auto& cue)
								  {
									  return cue.strPatternId == Pattern.strPatternId &&
											 cue.strStageId == Stage.strStageId;
								  }))
		{
			vector<ACTION_PRESENTATION_CLIP_TIMING> SoundTimings;
			vector<string> SoundClipIds;
			const auto AppendSoundTiming = [&](const string& clipName,
											   const string& occurrenceId,
											   const uint32_t sourceStartMs,
											   const uint32_t playMs,
											   const f32_t playRate,
											   const bool_t loop)
			{
				const auto [entry, inserted] = SoundClipDurations.try_emplace(clipName, 0.f);

				if (inserted)
				{
					uint32_t roundedMs = 0u;
					string status;
					(void)m_pAnimationTool
						->Resolve_ValtanCompositionNativeClipDurationMs(clipName, roundedMs, status, &entry->second);
				}

				SoundTimings.push_back({entry->second, playMs, playRate, loop, sourceStartMs * .001f});
				SoundClipIds.push_back(occurrenceId);
			};

			if (bHasStageDraft)
			{
				for (const auto& clip : StageDraft.animationSlots)
				{
					AppendSoundTiming(
						clip.clip,
						clip.clipOccurrenceId,
						clip.sourceStartMs,
						clip.playMs,
						static_cast<f32_t>(clip.playRate),
						clip.repeatUntilStageEnd);
				}
			}
			else
			{
				for (const auto& clip : Stage.ClipOccurrences)
				{
					AppendSoundTiming(
						clip.strClipName,
						clip.strClipOccurrenceId,
						clip.iSourceStartMs,
						clip.iPlayMs,
						clip.fPlayRate,
						clip.bLoop);
				}
			}

			for (const VALTAN_PATTERN_SOUND_CUE& Cue : pPatternSounds->Cues)
			{
				if (Cue.strPatternId != Pattern.strPatternId || Cue.strStageId != Stage.strStageId)
				{
					continue;
				}

				uint32_t iLocalMs = ResolveSourceToStageMs(Cue.strClipOccurrenceId, Cue.iStartMs);
				uint32_t iLocalEndMs = iLocalMs;
				const auto clip = std::find(SoundClipIds.begin(), SoundClipIds.end(), Cue.strClipOccurrenceId);
				const auto variants = SoundEvents.find(Cue.strSoundEvent);
				const bool resolved = clip != SoundClipIds.end() && variants != SoundEvents.end() &&
									  ResolveValtanSoundTimelineSpan(
										  Cue,
										  SoundTimings,
										  static_cast<size_t>(clip - SoundClipIds.begin()),
										  iStageDurationMs,
										  variants->second,
										  ResolveSoundDuration,
										  iLocalMs,
										  iLocalEndMs);
				const auto endMs =
					static_cast<uint32_t>((std::min)(static_cast<uint64_t>(iStageStartMs) + iLocalEndMs,
													 static_cast<uint64_t>((numeric_limits<uint32_t>::max)())));

				m_TimelineItems.push_back(
					{DETAIL_OWNER::SOUND,
					 TIMELINE_LANE::SOUND,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 Cue.strOccurrenceId,
					 Cue.strSoundEvent,
					 Cue.strSoundEvent +
						 (VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy ? " [each_loop]"
																							 : " [once]") +
						 (resolved ? "" : " [duration unavailable]"),
					 iStageStartMs + iLocalMs,
					 endMs,
					 true});
			}
		}

		for (const auto& cue : Stage.SceneProfileOccurrences)
		{
			m_TimelineItems.push_back(
				{DETAIL_OWNER::SCENE_PROFILE,
				 TIMELINE_LANE::SCENE_PROFILE,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 cue.strOccurrenceId,
				 cue.strProfileId,
				 cue.strProfileId,
				 iStageStartMs + cue.iStartMs,
				 iStageStartMs + cue.iStartMs + cue.iDurationMs,
				 bHasStageDraft});
		}

		for (const auto& cue : Stage.LightOccurrences)
		{
			m_TimelineItems.push_back(
				{DETAIL_OWNER::LIGHT,
				 TIMELINE_LANE::LIGHT,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 cue.strOccurrenceId,
				 cue.strLightResourceId,
				 cue.strLightResourceId,
				 iStageStartMs + cue.iStartMs,
				 iStageStartMs + cue.iStartMs + cue.iDurationMs,
				 bHasStageDraft});
		}

		for (const VALTAN_CAMERA_INVOCATION_VIEW& Camera : Stage.CameraInvocations)
		{
			m_TimelineItems.push_back(
				{DETAIL_OWNER::CAMERA,
				 TIMELINE_LANE::CAMERA,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 Camera.strCameraInvocationId,
				 Camera.strCameraCueId,
				 Camera.strCameraCueId,
				 iStageStartMs + Camera.iStartOffsetMs,
				 iStageStartMs + Camera.iStartOffsetMs + Camera.iDurationMs,
				 bHasStageDraft});
		}

		if (m_bPatternShakesReady)
		{
			for (const VALTAN_PATTERN_SHAKE_CUE& Cue : m_PatternShakes.Cues)
			{
				if (Cue.strPatternId != Pattern.strPatternId || Cue.strStageId != Stage.strStageId)
				{
					continue;
				}

				const uint32_t iLocalMs = ResolveSourceToStageMs(Cue.strClipOccurrenceId, Cue.iStartMs);
				const int64_t iSignedDurationMs = std::llround(static_cast<double>(Cue.Spec.fDurationSeconds) * 1000.0);
				const uint32_t iDurationMs = static_cast<uint32_t>((std::max)(int64_t{0}, iSignedDurationMs));

				m_TimelineItems.push_back(
					{DETAIL_OWNER::CAMERA,
					 TIMELINE_LANE::CAMERA,
					 Pattern.strPatternId,
					 Stage.strStageId,
					 Cue.strOccurrenceId,
					 "camera shake",
					 "Camera Shake",
					 iStageStartMs + iLocalMs,
					 iStageStartMs + (std::min)(iLocalMs + iDurationMs, iStageDurationMs),
					 false});
			}
		}

		for (const VALTAN_WORLD_EVENT_TRIGGER_REF_VIEW& Event : Pattern.WorldEventTriggerRefs)
		{
			if (Event.strStageId != Stage.strStageId)
			{
				continue;
			}

			const bool_t bExit =
				string::npos != Event.strTriggerKind.find("EXIT") || string::npos != Event.strTriggerKind.find("END");
			const uint32_t iEventMs = bExit ? iStageEndMs : iStageStartMs;

			m_TimelineItems.push_back(
				{DETAIL_OWNER::WORLD,
				 TIMELINE_LANE::WORLD,
				 Pattern.strPatternId,
				 Stage.strStageId,
				 Event.strTriggerKind,
				 {},
				 Event.strTriggerKind,
				 iEventMs,
				 iEventMs,
				 false});
		}

		iStageBaseMs += iStageDurationMs;
	}

	uint64_t iTimelineTailMs = iStageBaseMs;

	for (const TIMELINE_ITEM& Item : m_TimelineItems)
	{
		iTimelineTailMs = (std::max)(iTimelineTailMs, static_cast<uint64_t>(Item.iEndMs));
	}

	m_iTimelineDurationMs = static_cast<uint32_t>(SaturatingU32(iTimelineTailMs));
	++m_iTimelineBuildSerial;
	m_strTimelineCachePatternId = Pattern.strPatternId;
	m_eTimelineCachePreviewPath = m_ePreviewPath;
	m_iTimelineCacheDraftGeneration = nullptr == m_pBalanceTool ? 0u : m_pBalanceTool->Get_ValtanDraftGeneration();
	m_iTimelineCacheSoundGeneration =
		nullptr == m_pAnimationTool ? 0u : m_pAnimationTool->Get_ValtanCompositionPatternSoundDraftGeneration();
	m_iTimelineCacheEffectV2Revision = CEffectV2Catalog::Get().Get_Revision();
	m_iTimelineCacheEffectV1Revision = CEffectCatalog::Get_RuntimeRevision();
}

// 호출 위치 · CValtanActionWorkbench::Build_Timeline
// 원본 클립의 시각을 현재 단계 기준의 밀리초 위치로 환산한다.
uint32_t CValtanActionWorkbench::Resolve_ClipSourceToStageMs(
	const VALTAN_STAGE_VIEW& Stage, const string& strClipOccurrenceId, const uint32_t iSourceMs) const
{
	uint64_t iWallCursorMs = 0u;

	// 판단 1. 같은 원본 클립을 반복 배치할 수 있어 클립 이름 대신 발생 ID로 찾는다. 앞선 항목의 경과 시간과 현재
	// 클립의 재생률을 반영해 단계 기준 ms로 바꾼다.
	for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : Stage.ClipOccurrences)
	{
		if (Clip.strClipOccurrenceId == strClipOccurrenceId)
		{
			const uint32_t iLocalSourceMs = iSourceMs > Clip.iSourceStartMs ? iSourceMs - Clip.iSourceStartMs : 0u;
			const double fRate = Clip.fPlayRate > 0.f ? Clip.fPlayRate : 1.0;
			const uint64_t iLocalWallMs =
				static_cast<uint64_t>(std::llround(static_cast<double>(iLocalSourceMs) / fRate));

			return static_cast<uint32_t>(
				(std::min)(iWallCursorMs + iLocalWallMs, static_cast<uint64_t>(Stage.iDurationMs)));
		}

		iWallCursorMs += Clip.iAuthoringWallMs;
	}

	return 0u;
}
NS_END
