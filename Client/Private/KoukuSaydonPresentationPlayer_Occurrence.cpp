// 쿠크의 단일 배치를 필터링하고 같은 프레임의 anchor, source 시각과 제품 핸들을 연결한다.
#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "KoukuPresentationOccurrence.h"
#include "EffectFailureDiagnostic.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Runtime.h"
#include "Effect_Presentation.h"
#include "Loading_EffectCatalog.h"
#include "CombatHUDViewModel.h"
#include "Level_KoukuSaydonArena.h"
#include "RuntimeAssetRoot.h"
#include "RenderingProfileService.h"
#include "GameInstance.h"
#include "Model.h"

using namespace Client::KoukuPresentation;

NS_BEGIN(Client)

// 한 행을 구간·권한·배치 순서로 검사한 뒤 종류별 핸들을 시작하고 현재 프레임을 재생한다. 다른 행은 독립적으로 계속 처리된다.
// 직접 호출 · CKoukuSaydonPresentationPlayer::Sample(KoukuSaydonPresentationPlayer.cpp)
void CKoukuSaydonPresentationPlayer::Sample_Occurrence(
	const OCCURRENCE_SAMPLE_FRAME& frame, const RESOURCE& resource, const OCCURRENCE& box)
{
	bool randomTarget = false;
	(void)frame.logicLookup.Random_Window(frame.clockMs, box.strOccurrenceId, &randomTarget);
	OCCURRENCE_PLAYBACK_CLOCK clock;
	clock.rowExactRoot = frame.exactRoot;

	if (randomTarget)
	{
		const auto history = frame.session.effectAnchorHistories.find(box.strOccurrenceId);

		if (!frame.presentationTarget || history == frame.session.effectAnchorHistories.end() ||
			!history->second.samples)
		{
			return;
		}

		// 이후 이펙트 재생기가 다시 호출할 수 있어 해당 표적의 샘플 이력만 공유 소유한다.
		clock.rowExactRoot = [samples = history->second.samples](float seconds, float4x4_t& output, string& error)
		{
			return samples->Sample(seconds, output, error);
		};
	}

	// 판단 1. 시작 시각은 포함하고 끝 시각은 제외한다.
	// 앞 박스가 끝나는 순간에 다음 박스가 시작돼도 두 구간이 한 프레임에 겹치지 않는다.
	if (frame.clockMs < box.iStartMs || frame.clockMs >= double(box.iStartMs) + box.iDurationMs)
	{
		return;
	}

	const auto& birthSource = box.Anchor.strAnchorPresentationOccurrenceId.empty()
								  ? box.strOccurrenceId
								  : box.Anchor.strAnchorPresentationOccurrenceId;

	if (frame.sharedBirthSources.contains(birthSource) && !frame.session.fixedPresentationAnchors.contains(birthSource))
	{
		return;
	}

	auto [found, inserted] = frame.session.rows.try_emplace(box.strOccurrenceId);
	// timed/Scene 임시 box의 ID를 빌리면 호출 종료 때 소멸한다.
	// 정리 루프까지 살아 있는 session map의 key만 차용한다.
	frame.active.insert(found->first);
	PLAYING_ROW& row = found->second;

	if (row.failed)
	{
		return;
	}

	const auto& listener = CCombatHUDViewModel::Get().Get_Player();

	if (row.suppressedForLocalMario)
	{
		return;
	}

	if (box.bSuppressLocalMario && !frame.previewSession && listener.isValid && !listener.isPreview &&
		listener.iMarioStage >= 1u && listener.iMarioStage <= 4u)
	{
		// This full-screen curtain belongs to the outside phase-two arena.
		// The local Server-admitted Mario entrant must retain an unobscured view.
		if (row.effectHandle)
		{
			CEffectV2Runtime::Stop_Group(row.effectHandle);
		}

		if (row.v1EffectHandle)
		{
			CEffectPresentationService::Stop_WorldRoot({row.v1EffectHandle});
		}

		row.effectHandle = 0u;
		row.v1EffectHandle = 0u;
		row.suppressedForLocalMario = true;
		return;
	}

	if (resource.eKind == KIND::SOUND && !frame.previewSession && listener.isValid && !listener.isPreview &&
		listener.iMarioStage != 0u)
	{
		if (row.soundHandle)
		{
			CGameInstance::Get().Stop_SoundCue(row.soundHandle);
		}

		row.soundHandle = 0u;
		// Remember this occurrence as consumed; leaving Mario never replays it.
		row.kind = KIND::SOUND;
		return;
	}

	ROW_FAILURE_GUARD failureGuard{row, m_strStatus, box.strOccurrenceId, resource.strAssetId};
	clock.age = (frame.clockMs - box.iStartMs) / 1000.f;
	clock.effectRate = Effect_SourceClockRate(resource, box);
	clock.effectSourceStart = box.Effect.iEffectSourceStartMs / 1000.f;
	clock.effectCycleStart = Effect_SourceCycleStartSeconds(clock.age, row.v1FiniteLoopSeconds);
	clock.effectAge =
		box.Effect.EffectSourceTimeKeys.empty()
			? clock.effectSourceStart + (std::max)(0.f, clock.age - clock.effectCycleStart) * clock.effectRate
			: static_cast<float>(box.Effect_SourceTimeMs(clock.age * 1000.) * .001);

	if (row.v1EffectHandle && clock.effectCycleStart != row.v1CycleStartSeconds)
	{
		CEffectPresentationService::Stop_WorldRoot({row.v1EffectHandle});
		row.v1EffectHandle = 0u;
	}

	row.kind = resource.eKind;
	row.debugRender = box.bDebugRender;
	row.startMs = float(box.iStartMs);
	row.cameraDurationMs = box.iDurationMs;
	row.assetId = resource.strAssetId;
	row.subtitleText = resource.strSubtitleText;
	row.subtitleUpper = resource.strSubtitlePosition == "UPPER";
	row.subtitleScreenOffset = {float(box.Transform.PositionOffset[0]), float(box.Transform.PositionOffset[1])};
	row.subtitleTextScale = float(box.Transform.Scale[0]);
	row.cameraOffset = {
		float(box.Transform.PositionOffset[0]),
		float(box.Transform.PositionOffset[1]),
		float(box.Transform.PositionOffset[2])};

	if (resource.eKind == KIND::LIGHT)
	{
		row.lightBox = box;
		row.lightWeight = float(box.Effect.fBrightnessMultiplier);

		if (box.Effect.iFadeInMs)
		{
			row.lightWeight *= (std::min)(1.f, (frame.clockMs - box.iStartMs) / box.Effect.iFadeInMs);
		}

		if (box.Effect.iFadeOutMs)
		{
			row.lightWeight *=
				(std::min)(1.f, (box.iStartMs + box.iDurationMs - frame.clockMs) / box.Effect.iFadeOutMs);
		}
	}

	if (!Update_OccurrenceAnchor(frame, resource, box, row, inserted, randomTarget))
	{
		return;
	}

	if (inserted || (resource.eKind == KIND::EFFECT && !row.effectHandle && !row.v1EffectHandle))
	{
		switch (resource.eKind)
		{
		case KIND::EFFECT:
		{
			if (resource.strResourceKind == "V1_EFFECT" || resource.strResourceKind == "V1_ELEMENT")
			{
				Start_OccurrenceEffectV1(frame, resource, box, row, clock);
			}
			else
			{
				Start_OccurrenceEffectV2(frame, resource, box, row, clock);
			}

			break;
		}
		case KIND::SOUND:
			Start_OccurrenceSound(frame, resource, box, row, clock);
			break;
		case KIND::SUBTITLE:
			break;
		case KIND::LIGHT:
			break;
		case KIND::COLLIDER:
			break;
		case KIND::CAMERA:
			break;
		case KIND::SCENE_PROFILE:
			if (!m_Profiles.Has_Profile(resource.strAssetId))
			{
				row.failed = true;
				m_strStatus = "Scene profile unavailable: " + resource.strAssetId;
			}
			break;
		default:
			row.failed = true;
			m_strStatus = "Unsupported occurrence resource: " + resource.strResourceId;
			break;
		}
	}

	Update_OccurrencePlayback(frame, box, row, clock);
}

// 이 행이 지목한 World에서만 피벗을 구한다. 미리보기에서 두 월드가 일치하거나 제품 월드가 미준비면 실패한다.
// 호출 위치 · CKoukuSaydonPresentationPlayer::Update_OccurrenceAnchor
bool CKoukuSaydonPresentationPlayer::Resolve_OccurrenceWorldPivot(
	const SESSION& session,
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const OCCURRENCE& box,
	float4x4_t& anchor)
{
	const auto world = std::find_if(
		document.Worlds.begin(),
		document.Worlds.end(),
		[&box](const auto& value)
		{
			return value.strWorldId == box.Anchor.strWorldId;
		});

	// 판단 1. document.Worlds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (world == document.Worlds.end())
	{
		return false;
	}

	if (!session.previewWorlds.empty())
	{
		const CWorldSequencePlayer* selected = nullptr;

		for (const auto& [id, player] : session.previewWorlds)
		{
			if ((box.Anchor.strWorldOccurrenceId.empty() || id == box.Anchor.strWorldOccurrenceId) &&
				player->Is_Playing(world->strSequenceInstanceId))
			{
				if (selected)
				{
					return false;
				}

				selected = player.get();
			}
		}

		return selected && selected->Try_GetSequencePivot(
							   world->strSequenceInstanceId,
							   anchor,
							   box.Anchor.iWorldEmissionIndex,
							   box.Anchor.strBone,
							   box.Anchor.strBoneRotation == "BONE",
							   box.Anchor.strWorldEffectTrackId);
	}

	const auto* level = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 2. level의 멤버 Try_GetOwnedCompositionWorldPivot에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!level)
	{
		return false;
	}

	if (session.runEpoch)
	{
		return level->Try_GetOwnedCompositionWorldPivot(
			session.runEpoch,
			session.memberId,
			world->strSequenceInstanceId,
			box.Anchor.strWorldOccurrenceId,
			anchor,
			box.Anchor.iWorldEmissionIndex,
			session.patternSequence,
			box.Anchor.strBone,
			box.Anchor.strBoneRotation == "BONE",
			box.Anchor.strWorldEffectTrackId);
	}

	return level->Try_GetCompositionWorldPivot(
		world->strSequenceInstanceId,
		anchor,
		box.Anchor.strWorldOccurrenceId,
		box.Anchor.iWorldEmissionIndex,
		box.Anchor.strBone,
		box.Anchor.strBoneRotation == "BONE",
		box.Anchor.strWorldEffectTrackId);
}

NS_END

Client::CKoukuSaydonPresentationPlayer::ROW_FAILURE_GUARD::~ROW_FAILURE_GUARD()
{
	// 판단 1. 발생별 실패 진단이 이미 있으면 보존한다. 실패가 표시됐는데 사유가 비어 있는 행에만 상위 상태를 복사해
	// 어느 연출이 실패했는지 남긴다.
	if (row.failed && row.failureStatus.empty())
	{
		row.failureStatus = status;

		try
		{
			Write_EffectFailureDiagnostic(
				"Kouku.occurrence",
				"occurrence=" + occurrence + " asset=" + asset + " reason=" + status);
		}
		catch (...)
		{
		}
	}
}

NS_BEGIN(Client)

// Effect·Light·Collider를 배치할 피벗과 wire를 갱신한다. 기준 시점이나 World·본이 준비되지 않으면 이 행의 재생을 멈춘다.
// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_Occurrence
bool CKoukuSaydonPresentationPlayer::Update_OccurrenceAnchor(
	const OCCURRENCE_SAMPLE_FRAME& frame,
	const RESOURCE& resource,
	const OCCURRENCE& box,
	PLAYING_ROW& row,
	bool inserted,
	bool randomTarget)
{
	if ((resource.eKind == KIND::EFFECT || resource.eKind == KIND::LIGHT || resource.eKind == KIND::COLLIDER) &&
		(inserted || box.Anchor.bFollowBoss || row.waitingForAnchor ||
		 (resource.eKind == KIND::COLLIDER && box.ColliderMotion.strColliderMotion == "LINEAR")) &&
		!(resource.eKind == KIND::LIGHT && box.Anchor.strAnchorKind == "PLAYER"))
	{
		const auto sampledBox = resource.eKind == KIND::COLLIDER ? Sample_ColliderGeometry(box, frame.clockMs) : box;
		OCCURRENCE placedBox = sampledBox;
		const bool frozenAnchor = resource.eKind == KIND::COLLIDER && !box.Anchor.bFollowBoss && row.hasPlacementAnchor;
		float4x4_t anchor = frozenAnchor ? row.placementAnchor : frame.pivot;

		if (randomTarget &&
			!Random_TargetPivot(frame.pivot, *frame.presentationTarget, frame.targetForwardYawOffset, anchor))
		{
			return false;
		}

		const auto sharedBirth = frame.session.fixedPresentationAnchors.find(
			box.Anchor.strAnchorPresentationOccurrenceId.empty() ? box.strOccurrenceId
																 : box.Anchor.strAnchorPresentationOccurrenceId);

		if (!frozenAnchor && sharedBirth != frame.session.fixedPresentationAnchors.end())
		{
			anchor = sharedBirth->second;
		}
		else if (
			!frozenAnchor && !box.Anchor.bFollowBoss && box.Anchor.strAnchorKind == "BOSS" &&
			box.Anchor.strBone.empty() &&
			!(frame.exactRoot ? frame.exactRoot(box.iStartMs / 1000.f, anchor, m_strStatus)
							  : frame.session.rootHistory->Sample(box.iStartMs / 1000.f, anchor, m_strStatus)))
		{
			row.failed = true;
			return false;
		}

		auto anchorModel = frame.model;

		if (frozenAnchor)
		{
			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				placedBox.Transform.Scale[axis] *= row.placementAnchorScale[axis];
				placedBox.Transform.PositionOffset[axis] *= row.placementAnchorScale[axis];
			}

			placedBox.Anchor.strBone.clear();
			anchorModel.reset();
		}

		if (!frozenAnchor &&
			(resource.eKind == KIND::LIGHT || resource.eKind == KIND::EFFECT || resource.eKind == KIND::COLLIDER) &&
			box.Anchor.strAnchorKind == "MAP")
		{
			XMStoreFloat4x4(&anchor, XMMatrixIdentity());
			anchorModel.reset();
		}

		if (!frozenAnchor && box.Anchor.strAnchorKind == "WORLD")
		{
			// 판단 1. XMLoadFloat4x4도 anchor를 사용하므로 먼저 Resolve_OccurrenceWorldPivot의 결과를 확인한다. 이 경우에는 false를
			// 반환한다.
			if (!Resolve_OccurrenceWorldPivot(frame.session, frame.document, box, anchor))
			{
				// A WORLD may not have its first sampled pose yet. Retry
				// presentation anchors next frame instead of hiding this box forever.
				row.waitingForAnchor =
					resource.eKind == KIND::COLLIDER || resource.eKind == KIND::EFFECT || resource.eKind == KIND::LIGHT;
				row.failed = !row.waitingForAnchor;
				m_strStatus = "WORLD presentation anchor unavailable: " + box.Anchor.strWorldId;
				return false;
			}

			const matrix_t worldMatrix = XMLoadFloat4x4(&anchor);

			// Lights use metre offsets and retain their source shape, independent of model scale.
			for (size_t axis = 0; resource.eKind != KIND::LIGHT && axis < 3u; ++axis)
			{
				const float scale = XMVectorGetX(XMVector3Length(worldMatrix.r[axis]));
				placedBox.Transform.Scale[axis] *= scale;
				placedBox.Transform.PositionOffset[axis] *= scale;
			}

			Flatten_CenteredWorldCircle(resource, box, anchor);
			placedBox.Anchor.strBone.clear();
			anchorModel.reset();
		}

		if (!Make_Pivot(
				placedBox,
				anchor,
				anchorModel,
				row.pivot,
				frame.weaponView,
				(resource.eKind == KIND::COLLIDER || resource.eKind == KIND::EFFECT || resource.eKind == KIND::LIGHT)
					? &row.placementAnchor
					: nullptr,
				resource.eKind == KIND::COLLIDER))
		{
			row.waitingForAnchor = resource.eKind == KIND::LIGHT;
			row.failed = !row.waitingForAnchor;
			m_strStatus = "Presentation bone/pivot is unavailable: " + box.strOccurrenceId;
			return false;
		}

		if (row.waitingForAnchor)
		{
			m_strStatus = "Presentation WORLD anchor ready: " + box.Anchor.strWorldId;
		}

		row.waitingForAnchor = false;

		if (resource.eKind == KIND::COLLIDER)
		{
			row.wire = Collider_Wire(resource, placedBox);
		}

		if (resource.eKind == KIND::COLLIDER || resource.eKind == KIND::EFFECT)
		{
			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				row.placementAnchorScale[axis] = placedBox.Transform.Scale[axis] / sampledBox.Transform.Scale[axis];
			}

			row.hasPlacementAnchor = true;
		}
	}

	if (resource.eKind == KIND::EFFECT && box.Anchor.bFollowBoss &&
		(box.Anchor.strAnchorKind == "WORLD" || !box.Anchor.strBone.empty()))
	{
		const auto history = frame.session.effectAnchorHistories.find(box.strOccurrenceId);

		// 판단 2. history가 frame.session.effectAnchorHistories의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (history != frame.session.effectAnchorHistories.end())
		{
			row.effectPivotHistory = history->second.samples;
		}
	}

	return true;
}

// 원본 V1 준비 여부와 반복 길이를 확인하고, 원래 source 시각에서 배치 핸들을 연다. 준비 중인 행은 다음 프레임에서 재시도한다.
// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_Occurrence
void CKoukuSaydonPresentationPlayer::Start_OccurrenceEffectV1(
	const OCCURRENCE_SAMPLE_FRAME& frame,
	const RESOURCE& resource,
	const OCCURRENCE& box,
	PLAYING_ROW& row,
	OCCURRENCE_PLAYBACK_CLOCK& clock)
{
	const auto catalogRevision = CEffectCatalog::Get_RuntimeRevision();

	if (catalogRevision != m_iV1CatalogRevision)
	{
		m_QueuedV1Effects.clear();
		m_iV1CatalogRevision = catalogRevision;
	}

	vector<string> targets{resource.strAssetId};

	if (m_QueuedV1Effects.insert(resource.strAssetId).second)
	{
		vector<string> admitted;

		if (!CEffectPresentationService::Queue_ProductTargets_Priority(targets, admitted, m_strStatus))
		{
			m_QueuedV1Effects.erase(resource.strAssetId);
			row.failed = true;
			return;
		}
	}

	const auto preparation = CEffectPresentationService::Get_ProductCuePreparationProbe(targets);

	if (preparation.iFailedCount || preparation.iUnavailableCount)
	{
		row.failed = true;
		m_strStatus = "V1 Effect preparation failed: " + resource.strAssetId + "; " +
					  CEffectPresentationService::Get_ProductCuePreparationFailure(resource.strAssetId);
		return;
	}

	if (!preparation.bCatalogRevisionCurrent || !preparation.bSettled)
	{
		return;
	}

	bool nativeInfiniteLoop = false;

	if (box.Effect.bLoopEffectToDuration)
	{
		const auto sourceDocument = CEffectCatalog::Find_Loaded(resource.strAssetId);

		// 판단 1. sourceDocument의 멤버 Elements에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!sourceDocument)
		{
			row.failed = true;
			m_strStatus = "Prepared looping V1 source is unavailable: " + resource.strAssetId;
			return;
		}

		nativeInfiniteLoop = std::any_of(
			sourceDocument->Elements.begin(),
			sourceDocument->Elements.end(),
			[&](const auto& element)
			{
				return (resource.strElementId.empty() || element.strElementId == resource.strElementId) &&
					   element.SourceRecipe.bEnabled && element.SourceRecipe.iEmitterLoopCount == 0u;
			});

		// 판단 2. row.v1FiniteLoopSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!nativeInfiniteLoop && (!CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(
										resource.strAssetId,
										row.v1FiniteLoopSeconds) ||
									!std::isfinite(row.v1FiniteLoopSeconds) || row.v1FiniteLoopSeconds <= 0.f))
		{
			row.failed = true;
			m_strStatus = "Finite V1 loop needs a prepared source duration: " + resource.strAssetId;
			return;
		}

		if (!nativeInfiniteLoop)
		{
			row.v1FiniteLoopSeconds -= clock.effectSourceStart;

			if (row.v1FiniteLoopSeconds <= 0.f)
			{
				row.failed = true;
				m_strStatus = "Effect Source In exceeds the prepared loop lifetime: " + resource.strAssetId;
				return;
			}
		}
	}

	if (!box.Effect.bLoopEffectToDuration || nativeInfiniteLoop)
	{
		row.v1FiniteLoopSeconds = 0.f;
	}

	clock.effectCycleStart = Effect_SourceCycleStartSeconds(clock.age, row.v1FiniteLoopSeconds);
	clock.effectAge =
		box.Effect.EffectSourceTimeKeys.empty()
			? clock.effectSourceStart + (std::max)(0.f, clock.age - clock.effectCycleStart) * clock.effectRate
			: static_cast<float>(box.Effect_SourceTimeMs(clock.age * 1000.) * .001);
	row.sourceAnchorSampler = Make_SourceAnchorSampler(
		resource,
		frame.pattern,
		frame.model,
		frame.pivot,
		box.iStartMs,
		clock.rowExactRoot,
		clock.effectRate,
		clock.effectCycleStart,
		clock.effectSourceStart);
	EFFECT_LEVEL_PLACEMENT_SPAWN_DESC spawn;
	spawn.iLevelIndex = CGameInstance::Get().Get_CurrentLevelID();
	spawn.strPlacementId = "kouku:" + frame.session.key + ":" + box.strOccurrenceId;
	spawn.strEffectAssetId = resource.strAssetId;
	spawn.strElementId = resource.strElementId;
	spawn.RootWorld = row.pivot;
	spawn.fInitialSampleTimeSeconds = clock.effectAge;
	spawn.bExternallySampled = true;
	// EmitterLoops=0 uses bounded source emission. Finite sources
	// repeat their prepared lifetime without mutating the shared asset.
	spawn.fSourceLoopEndSeconds = nativeInfiniteLoop ? clock.effectSourceStart + box.iDurationMs / 1000.f : 0.f;
	EFFECT_WORLD_ROOT_HANDLE handle;

	if (!CEffectPresentationService::Spawn_LevelPlacement(spawn, handle, m_strStatus))
	{
		m_strStatus =
			"V1 Effect spawn rejected: " + resource.strAssetId + " | " + box.strOccurrenceId + "; " + m_strStatus;
		row.failed = true;
	}
	else
	{
		row.v1EffectHandle = handle.iValue;
		row.v1CycleStartSeconds = clock.effectCycleStart;
	}
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_Occurrence
void CKoukuSaydonPresentationPlayer::Start_OccurrenceEffectV2(
	const OCCURRENCE_SAMPLE_FRAME& frame,
	const RESOURCE& resource,
	const OCCURRENCE& box,
	PLAYING_ROW& row,
	const OCCURRENCE_PLAYBACK_CLOCK& clock)
{
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> effects;

	if (!Ensure_EffectResource(resource.strResourceKind, resource.strAssetId, effects))
	{
		row.failed = true;
		return;
	}

	EFFECT_V2_GROUP_PLAYBACK_DESC playback;
	playback.PivotWorld = row.pivot;
	playback.fInitialAgeSeconds = clock.effectAge;

	if (box.Effect.iEffectSourceStartMs)
	{
		playback.fEnvelopeSourceStartSeconds = clock.effectSourceStart;
		playback.fEnvelopeDurationSeconds = box.iDurationMs / 1000.f;
	}

	// A trimmed original clock changes the sampled interval, not the leaf's normalized lifetime.
	playback.fDurationSeconds =
		box.Effect.EffectSourceTimeKeys.empty() ? clock.effectSourceStart + box.iDurationMs / 1000.f : -1.f;
	// Workbench Fade 0 retains the leaf envelope via the runtime's -1 sentinel.
	playback.fFadeInSeconds = box.Effect.iFadeInMs > 0u ? box.Effect.iFadeInMs / 1000.f : -1.f;
	playback.fFadeOutSeconds = box.Effect.iFadeOutMs > 0u ? box.Effect.iFadeOutMs / 1000.f : -1.f;
	playback.fDissolveOutStart = box.Effect.iFadeOutMs > 0u ? float(box.Effect.fDissolveStart) : -1.f;
	playback.fDissolveOutEnd = box.Effect.iFadeOutMs > 0u ? float(box.Effect.fDissolveEnd) : -1.f;
	// Server/preview occurrence age owns this lane. Layer Update and
	// MainApp's general Effect clock cannot advance it a second time.
	playback.bProductOwned = true;
	playback.bExternalClock = true;
	playback.PivotSampler =
		Effect_V2PivotSampler(box, frame.session.rootHistory, row.effectPivotHistory, clock.rowExactRoot);

	// 판단 1. 게시된 Group·Leaf와 외부 시계로 V2 핸들을 연다. 시작 실패 상태는 이 행에 남긴다.
	if (resource.strResourceKind == "GROUP")
	{
		const auto* group = effects->Find_Group(resource.strAssetId);

		if (group)
		{
			// A particle composition owns emission intervals and tail;
			// stretching it to the box would manufacture extra births.
			if (std::any_of(
					effects->Get_Documents().begin(),
					effects->Get_Documents().end(),
					[](const auto& leaf)
					{
						return leaf.eType == EFFECT_V2_TYPE::PARTICLE;
					}))
			{
				playback.fDurationSeconds = -1.f;
			}

			row.effectHandle = CEffectV2Runtime::Play_Group(*group, effects, playback, m_Device, m_Context);
		}
	}
	else if (resource.strResourceKind == "LEAF")
	{
		const auto* leaf = effects->Find_Document(resource.strAssetId);

		// Particle boxes include the living particles after emission ends.
		// Keep the source emitter lifetime/loop; the box still owns final cleanup.
		if (leaf && leaf->Desc.eShape == CEffectV2Object::SHAPE::PARTICLE)
		{
			playback.fDurationSeconds = -1.f;
		}

		row.effectHandle = CEffectV2Runtime::Play_Leaf(resource.strAssetId, effects, playback, m_Device, m_Context);
	}

	if (!row.effectHandle)
	{
		row.failed = true;
		m_strStatus = "Effect occurrence unavailable: " + resource.strAssetId + "; " + CEffectV2Runtime::Last_Error();
	}
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_Occurrence
void CKoukuSaydonPresentationPlayer::Start_OccurrenceSound(
	const OCCURRENCE_SAMPLE_FRAME& frame,
	const RESOURCE& resource,
	const OCCURRENCE& box,
	PLAYING_ROW& row,
	const OCCURRENCE_PLAYBACK_CLOCK& clock)
{
	string asset = resource.strAssetId;

	if (!resource.strSoundEvent.empty())
	{
		const auto found = m_SoundEventVariants.find(resource.strSoundEvent);

		if (found == m_SoundEventVariants.end() || found->second.empty())
		{
			row.failed = true;
			m_strStatus = "Sound event has no admitted assets: " + resource.strSoundEvent;
			return;
		}

		const auto& variants = found->second;

		// One choice per occurrence remains stable when scrubbing the same cue.
		// Source Layer/Sequence trees are already rendered into each event variant.
		uint64_t selection = 14695981039346656037ull;

		// Each authoritative volley keeps a stable choice across snapshots
		// while distinct CombatObject births may choose different variants.
		if (frame.session.key.starts_with("targeted:"))
		{
			for (const unsigned char c : frame.session.key)
			{
				selection = (selection ^ c) * 1099511628211ull;
			}
		}

		// 판단 1. 서버 실행과 occurrence ID로 사운드 변형을 선택한다. 음원이 이미 끝난 시점이면 재생을 건너뛴다.
		for (const unsigned char c : box.strOccurrenceId)
		{
			selection = (selection ^ c) * 1099511628211ull;
		}

		asset = variants[selection % variants.size()];
	}

	const auto path = CRuntimeAssetRoot::Resolve(asset);
	const auto ageMs = box.Sound.iSoundSourceStartMs + static_cast<uint32_t>((std::max)(0.f, clock.age) * 1000.f);
	uint32_t mediaDurationMs = 0u;

	// A shorter variant may already have completed inside the common cue window.
	// It is a completed one-shot, not a failed cue and never restarts at zero.
	if (!path.empty() && CGameInstance::Get().Get_SoundDurationMs(path.wstring(), mediaDurationMs) &&
		ageMs >= mediaDurationMs)
	{
		return;
	}

	if (!path.empty())
	{
		row.soundHandle =
			CGameInstance::Get().Play_SoundCue(path.wstring(), float(box.Sound.fVolume), ageMs, frame.paused);
	}

	if (!row.soundHandle)
	{
		row.failed = true;
		m_strStatus = "Sound occurrence unavailable: " + resource.strAssetId;
	}
}

// 이 행의 핸들을 외부 시계에 맞춰 샘플링하고 정지 여부를 전달한다. 실패 핸들은 정리한 뒤 상태를 남긴다.
// 호출 위치 · CKoukuSaydonPresentationPlayer::Sample_Occurrence
void CKoukuSaydonPresentationPlayer::Update_OccurrencePlayback(
	const OCCURRENCE_SAMPLE_FRAME& frame,
	const OCCURRENCE& box,
	PLAYING_ROW& row,
	const OCCURRENCE_PLAYBACK_CLOCK& clock)
{
	if (row.v1EffectHandle)
	{
		const bool captureSample = frame.previewSession && m_bPreviewCaptureClockHeld;
		CEffectPresentationService::Set_ScreenPostCaptureAllowed(
			{row.v1EffectHandle},
			!captureSample || m_bPreviewCaptureAllowed);

		// A capture boundary continues the same fixed-step history. Commit
		// it before render without replaying every active particle from birth.
		if (!CEffectPresentationService::Update_WorldRoot({row.v1EffectHandle}, row.pivot) ||
			!CEffectPresentationService::Seek_WorldRoot(
				{row.v1EffectHandle},
				clock.effectAge,
				Effect_V1TransformProvider(
					box,
					row.pivot,
					frame.session.rootHistory,
					row.effectPivotHistory,
					row.sourceAnchorSampler,
					clock.effectRate,
					clock.rowExactRoot,
					clock.effectCycleStart),
				false,
				box.Effect.EffectSourceTimeKeys.empty()
					? clock.effectSourceStart + ((std::min)(box.iDurationMs / 1000.f - clock.effectCycleStart,
															row.v1FiniteLoopSeconds > 0.f ? row.v1FiniteLoopSeconds
																						  : box.iDurationMs / 1000.f)) *
													clock.effectRate
					: static_cast<float>(box.Effect.EffectSourceTimeKeys.back()[1] * .001)) ||
			((captureSample || frame.exactEffectSample) &&
			 FAILED(CEffectPresentationService::Commit_WorldRootCaptureSample({row.v1EffectHandle}))))
		{
			CEffectPresentationService::Stop_WorldRoot({row.v1EffectHandle});
			row.v1EffectHandle = 0u;
			row.failed = true;
			m_strStatus = "V1 Effect occurrence lost its admitted handle after spawn/attach or rendering failure: " +
						  box.strOccurrenceId + ". " + CEffectPresentationService::Get_Status() +
						  " Correct the resource and restart or seek Preview to retry.";
			return;
		}
	}

	if (row.effectHandle)
	{
		CEffectV2Runtime::Set_GroupPivot(row.effectHandle, row.pivot);
		(void)CEffectV2Runtime::Sample_Group(row.effectHandle, clock.effectAge, frame.paused, m_Device, m_Context);
		string failure;

		// 판단 1. 그룹이 실패를 보고하면 이 배치의 핸들만 끝내고 원인을 남긴다.
		// 같은 세션의 다른 배치는 이미 만든 핸들로 계속 재생할 수 있다.
		if (CEffectV2Runtime::Consume_GroupFailure(row.effectHandle, failure))
		{
			CEffectV2Runtime::Stop_Group(row.effectHandle);
			row.effectHandle = 0;
			row.failed = true;
			m_strStatus = std::move(failure);
		}
	}

	if (row.soundHandle)
	{
		CGameInstance::Get().Pause_SoundCue(row.soundHandle, frame.paused);
	}

	row.lastAge = clock.age;
}

NS_END
