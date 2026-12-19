#include "Effect_Presentation_Internal.h"

// 활성 목록과 대기 목록은 여기서 한 번만 소유한다. 프레임 갱신과 종료는 같은 목록을 정리한다.

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

vector<ACTIVE_EFFECT> CEffectPresentationService::m_ActiveEffects;
vector<PENDING_EFFECT_SPAWN> CEffectPresentationService::m_PendingEffectSpawns;
uint64_t CEffectPresentationService::m_iNextWorldRootHandle = 1u;
uint64_t CEffectPresentationService::m_iSceneBudgetRejectedSpawnCount = 0u;
PRODUCT_PREPARATION_STATE CEffectPresentationService::m_Preparation;
PRODUCT_CAMERA_CACHE CEffectPresentationService::m_ProductCameraCache;
weak_ptr<CCamera_Free> CEffectPresentationService::m_FrameCamera;
weak_ptr<CEffectObject> CEffectPresentationService::m_CameraEffect;
weak_ptr<CCharacter> CEffectPresentationService::m_CameraCharacter;
uint32_t CEffectPresentationService::m_FrameCameraLevel = UINT32_MAX;

// 대표 호출 위치 · CEffectPresentationService::Update
// 활성 이펙트 인덱스를 제거하면서 점유한 카메라를 해제하고, 현재 레벨에 속한 이펙트 객체는 그 레이어에서도 제거한다.
void CEffectPresentationService::Remove_At(const size_t iIndex)
{
	ACTIVE_EFFECT& Effect = m_ActiveEffects[iIndex];

	if (m_CameraEffect.lock() == Effect.pObject)
	{
		Release_ProductCamera();
	}

	if (nullptr != Effect.pObject && Effect.iLevelIndex == CGameInstance::Get().Get_CurrentLevelID())
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(Effect.iLevelIndex, EFFECT_LAYER, Effect.pObject);
	}

	m_ActiveEffects.erase(m_ActiveEffects.begin() + iIndex);
}

template <typename CUE>
static bool_t Is_PreviousRecoveryCue(const EFFECT_SPAWN_DESC& Desc, const EFFECT_OWNER_VIEW& Owner, const CUE& Cue)
{
	return Same_Owner(Resolve_Owner(Cue), Owner) && EFFECT_STOP_POLICY::CUE_END == Cue.eStopPolicy &&
		   Cue.iActionStartTick != Desc.iActionStartTick && Cue.strEffectAssetId == Desc.strEffectAssetId &&
		   Cue.strOccurrenceId == Desc.strOccurrenceId;
}

// 대표 호출 위치 · CEffectPresentationService::Spawn
void CEffectPresentationService::Retire_PreviousRecoveryCueBeforeAdmission(
	const EFFECT_SPAWN_DESC& Desc, const EFFECT_OWNER_VIEW& Owner)
{
	// 판단 1. 현재 캐릭터 동작에 새 복구 카메라 큐를 승인하기 전에 같은 소유자의 이전 CUE_END 복구 큐를 찾아 중복 재생되지 않도록 퇴장시킨다.
	if (EFFECT_STOP_POLICY::CUE_END != Desc.eStopPolicy || nullptr == Owner.pCharacter ||
		!Owner.pCharacter->Is_EffectActionCurrent(Desc.iActionStartTick))
	{
		return;
	}

	const auto Camera = m_ProductCameraCache.find(Desc.strEffectAssetId);

	if (Camera == m_ProductCameraCache.end() || !Camera->second.value || Camera->second.value->rows.empty())
	{
		return;
	}

	// A new action may arrive before the previous cue's final service update.
	// Retire only that action's same camera cue, so a replay does not retain the stale presentation.
	auto next = m_PendingEffectSpawns.begin();

	for (auto current = m_PendingEffectSpawns.begin(); current != m_PendingEffectSpawns.end(); ++current)
	{
		if (Is_PreviousRecoveryCue(Desc, Owner, current->Desc))
		{
			continue;
		}

		if (current != next)
		{
			*next = std::move(*current);
		}

		++next;
	}

	m_PendingEffectSpawns.erase(next, m_PendingEffectSpawns.end());

	for (size_t i = m_ActiveEffects.size(); i-- > 0u;)
	{
		auto& previous = m_ActiveEffects[i];

		if (Is_PreviousRecoveryCue(Desc, Owner, previous))
		{
			// Spawn can run during Character/Layer update. Defer container
			// removal to the service update, while releasing this stale reservation.
			previous.bSupersededRecoveryCue = true;

			if (previous.pObject)
			{
				previous.pObject->Set_Visible(false);
			}
		}
	}
}

// m_PendingEffectSpawns가 비어 있는 경우 이 단계에서 반환한다. m_PendingEffectSpawns에 보관한 항목을 비운다. Spawn_Immediate에 Request.Desc, Status를 인자로 전달한다.
void CEffectPresentationService::Commit_PendingSpawns()
{
	// Engine::CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Spawn.Commit");
	if (m_PendingEffectSpawns.empty())
	{
		return;
	}

	vector<PENDING_EFFECT_SPAWN> Pending = std::move(m_PendingEffectSpawns);

	m_PendingEffectSpawns.clear();

	const uint32_t iCurrentLevel = CGameInstance::Get().Get_CurrentLevelID();

	for (PENDING_EFFECT_SPAWN& Request : Pending)
	{
		// 판단 1. 이번 순회의 인덱스 기준은 iCurrentLevel이다. Request.iLevelIndex 값이 다르면 이 항목을 건너뛴다.
		if (Request.iLevelIndex != iCurrentLevel)
		{
			m_Preparation.strStatus = "Discarded queued Effect because its source level changed.";
			continue;
		}

		if (Request.Desc.PendingAdmission && Request.Desc.PendingAdmission->expired())
		{
			m_Preparation.strStatus = "Discarded queued Effect because its action admission expired.";
			continue;
		}

		string Status;

		if (!Spawn_Immediate(Request.Desc, Status))
		{
			OutputDebugStringA(("Deferred Effect spawn failed after Object Manager update: " + Status + "\n").c_str());
		}
		else if (!Request.bInspectionVisible)
		{
			Set_WorldRootInspectionVisible({Request.Desc.iWorldRootHandle}, false);
		}
	}
}

// Handles가 비어 있는 경우 또는 m_PendingEffectSpawns가 비어 있는 경우 이 단계에서 반환한다. retained의 내용을 m_PendingEffectSpawns로 이동해 보관한다.
void CEffectPresentationService::Commit_PendingWorldRootSpawns(const vector<EFFECT_WORLD_ROOT_HANDLE>& Handles)
{
	// Engine::CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Spawn.CommitWorldRoots");
	if (Handles.empty() || m_PendingEffectSpawns.empty())
	{
		return;
	}

	unordered_set<uint64_t> requestedHandles;
	requestedHandles.reserve(Handles.size());

	for (const EFFECT_WORLD_ROOT_HANDLE Handle : Handles)
	{
		if (Handle.Is_Valid())
		{
			requestedHandles.insert(Handle.iValue);
		}
	}

	if (requestedHandles.empty())
	{
		return;
	}

	vector<PENDING_EFFECT_SPAWN> selected;
	vector<PENDING_EFFECT_SPAWN> retained;
	selected.reserve(requestedHandles.size());
	retained.reserve(m_PendingEffectSpawns.size());

	// 판단 1. selected에 넣을 값은 m_PendingEffectSpawns의 각 항목에서 가져온다.
	for (PENDING_EFFECT_SPAWN& Request : m_PendingEffectSpawns)
	{
		if (requestedHandles.end() != requestedHandles.find(Request.Desc.iWorldRootHandle))
		{
			selected.push_back(std::move(Request));
		}
		else
		{
			retained.push_back(std::move(Request));
		}
	}

	m_PendingEffectSpawns = std::move(retained);

	const uint32_t iCurrentLevel = CGameInstance::Get().Get_CurrentLevelID();

	for (PENDING_EFFECT_SPAWN& Request : selected)
	{
		// 판단 2. 이번 순회의 인덱스 기준은 iCurrentLevel이다. Request.iLevelIndex 값이 다르면 이 항목을 건너뛴다.
		if (Request.iLevelIndex != iCurrentLevel)
		{
			m_Preparation.strStatus = "Discarded queued world-root Effect because its source level changed.";
			continue;
		}

		if (Request.Desc.PendingAdmission && Request.Desc.PendingAdmission->expired())
		{
			m_Preparation.strStatus = "Discarded queued Effect because its action admission expired.";
			continue;
		}

		string Status;

		if (!Spawn_Immediate(Request.Desc, Status))
		{
			OutputDebugStringA(("Scoped world-root Effect spawn failed after admission: " + Status + "\n").c_str());
		}
		else if (!Request.bInspectionVisible)
		{
			Set_WorldRootInspectionVisible({Request.Desc.iWorldRootHandle}, false);
		}
	}
}

// 호출 위치 · CScenePresentation::Update_World(ClientWorldFrame.cpp)
// 활성 이펙트를 역순으로 갱신하며 교체된 큐·소유자·레벨·종료 상태를 확인한다. 수명이 끝난 객체를 정리하고 남은 연출의 재생과 가시성을 맞춘다.
void CEffectPresentationService::Update(const f32_t fTimeDelta)
{
	// Engine::CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Service.Update");
	const uint32_t iCurrentLevel = CGameInstance::Get().Get_CurrentLevelID();

	for (size_t iEffect = m_ActiveEffects.size(); iEffect-- > 0u;)
	{
		ACTIVE_EFFECT& Effect = m_ActiveEffects[iEffect];

		if (Effect.bSupersededRecoveryCue)
		{
			Remove_At(iEffect);
			continue;
		}

		const EFFECT_OWNER_VIEW Owner = Resolve_Owner(Effect);
		const shared_ptr<CCharacter>& pCharacterOwner = Owner.pCharacter;

		if (nullptr != Effect.pObject && Effect.pObject->Is_RenderFailureIsolated())
		{
			m_Preparation.strStatus = Effect.pObject->Get_Status();
			OutputDebugStringA(("[Client][EffectPresentation] " + m_Preparation.strStatus + "\n").c_str());
			Remove_At(iEffect);
			continue;
		}

		if (nullptr != pCharacterOwner && nullptr != Effect.pObject && !Effect.bFollowAnchorMissing &&
			Effect.Artist31470TransformHistory.bEnabled)
		{
			const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER TransformProvider =
				[&Effect](
					const f32_t fSampleTimeSeconds,
					EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample,
					string& strOutError)
			{
				return Build_Artist31470TransformSample(Effect, fSampleTimeSeconds, OutSample, strOutError);
			};
			string strHistoryError;
			bool_t bHistoryCommitted = false;

			if (Effect.bPendingInitialSeek)
			{
				bHistoryCommitted = Effect.pObject->Set_SampleTimeWithTransformHistory(
					Effect.fPendingInitialSampleTimeSeconds,
					TransformProvider,
					strHistoryError);
			}
			else
			{
				const f32_t fCueDelta = (std::max)(0.f, fTimeDelta) * Effect.fPlaybackRate;
				bHistoryCommitted =
					Effect.pObject->Advance_PreviewWithTransformHistory(fCueDelta, TransformProvider, strHistoryError);
			}

			if (!bHistoryCommitted)
			{
				Effect.pObject->Set_Visible(false);
				m_Preparation.strStatus = "Artist 31470 transform-history playback failed closed: " + strHistoryError;
				OutputDebugStringA(("[Client][EffectPresentation] " + m_Preparation.strStatus + "\n").c_str());
				Record_ActiveEffectRuntimeFailure(Effect, "V1.update.artist-history", m_Preparation.strStatus);
				Remove_At(iEffect);
				continue;
			}

			const f64_t fCommittedClock = Effect.pObject->Get_PreviewFixedStepClockSeconds();

			// 판단 1. fCommittedClock가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(fCommittedClock) || fCommittedClock < 0.0)
			{
				Effect.pObject->Set_Visible(false);
				m_Preparation.strStatus = "Artist 31470 transform-history clock failed closed.";
				Record_ActiveEffectRuntimeFailure(Effect, "V1.update.artist-clock", m_Preparation.strStatus);
				Remove_At(iEffect);
				continue;
			}

			Effect.fElapsedCueTimeSeconds = static_cast<f32_t>(fCommittedClock);
			Effect.bPendingInitialSeek = false;
		}
		else if (
			Effect.bExternallySampled && Effect.ExternalTransformProvider && Effect.bPendingInitialSeek &&
			nullptr != Effect.pObject && !Effect.bFollowAnchorMissing)
		{
			string strHistoryError;
			const bool_t bCommitted = Commit_ExternalTransformHistorySample(Effect, strHistoryError, true);

			if (!bCommitted)
			{
				m_Preparation.strStatus = "External Effect transform-history playback failed: " + strHistoryError;
				OutputDebugStringA(("[Client][EffectPresentation] " + m_Preparation.strStatus + "\n").c_str());
				Record_ActiveEffectRuntimeFailure(Effect, "V1.update.external-history", m_Preparation.strStatus);
				Remove_At(iEffect);
				continue;
			}
		}
		else if (Effect.bDeferredAmbientPresentation && nullptr != Effect.pObject && !Effect.bFollowAnchorMissing)
		{
			// Overwrite rather than accumulate: hidden visual time is intentionally paused.
			Effect.fAmbientTickDelta = (std::max)(0.f, fTimeDelta) * Effect.fPlaybackRate;
			Effect.bAmbientTickReady = true;
		}
		else if (Effect.bLocalBossPreviewSamplePending && nullptr != Effect.pObject && !Effect.bFollowAnchorMissing)
		{
			const f32_t sample = Effect.fPendingInitialSampleTimeSeconds;

			if (Effect.bPendingInitialSeek || sample < Effect.fElapsedCueTimeSeconds)
			{
				Effect.pObject->Set_SampleTime(sample);
			}
			else
			{
				Effect.pObject->Advance_Preview(sample - Effect.fElapsedCueTimeSeconds);
			}

			Effect.fElapsedCueTimeSeconds = sample;
			Effect.bPendingInitialSeek = false;
			Effect.bLocalBossPreviewSamplePending = false;
		}
		else if (Effect.bPendingInitialSeek && nullptr != Effect.pObject && !Effect.bFollowAnchorMissing)
		{
			Effect.pObject->Set_SampleTime(Effect.fPendingInitialSampleTimeSeconds);
			Effect.bPendingInitialSeek = false;
		}
		else if (nullptr != Effect.pObject && !Effect.bFollowAnchorMissing && !Effect.bExternallySampled)
		{
			const f32_t fCueDelta = (std::max)(0.f, fTimeDelta) * Effect.fPlaybackRate;
			Effect.pObject->Advance_Preview(fCueDelta);
			Effect.fElapsedCueTimeSeconds += fCueDelta;
		}

		const bool bCueEnded =
			EFFECT_STOP_POLICY::CUE_END == Effect.eStopPolicy &&
			(Effect.bExternallySampled && Effect.bPendingInitialSeek ? Effect.fPendingInitialSampleTimeSeconds
																	 : Effect.fElapsedCueTimeSeconds) *
					1000.f >=
				Effect.iCueDurationMs;

		// An external timeline owns this handle until Stop_WorldRoot. Keeping
		// the finished object permits backward seeks within the same box.
		// 판단 2. 이번 순회의 인덱스 기준은 iCurrentLevel이다. Effect.iLevelIndex 값이 다르면 이 항목을 건너뛴다.
		if (!Owner.Is_Valid() || nullptr == Effect.pObject || Effect.iLevelIndex != iCurrentLevel || bCueEnded ||
			(!Effect.bExternallySampled && Effect.pObject->Is_Finished()) || Effect.bFollowAnchorMissing)
		{
			Remove_At(iEffect);
			continue;
		}
	}
}

// 특정 소유자 필터를 지정하지 않는 호출은 빈 필터로 공통 부착 앵커 갱신 경로를 실행한다.
void CEffectPresentationService::Synchronize_FollowAnchors()
{
	Synchronize_FollowAnchors({});
}

// 현재 레벨에서 소유자를 따르는 이펙트의 앵커를 다시 계산해 월드 변환을 맞춘다. pOnlyBossOwner가 있으면 해당 보스의 이펙트만 처리한다.
void CEffectPresentationService::Synchronize_FollowAnchors(const shared_ptr<CValtan>& pOnlyBossOwner)
{
	// Engine::CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.FollowAnchors.Update");
	const uint32_t iCurrentLevel = CGameInstance::Get().Get_CurrentLevelID();

	for (ACTIVE_EFFECT& Effect : m_ActiveEffects)
	{
		if (pOnlyBossOwner && Effect.pBossOwner.lock() != pOnlyBossOwner)
		{
			continue;
		}

		const EFFECT_OWNER_VIEW Owner = Resolve_Owner(Effect);

		// 판단 1. 이번 순회의 인덱스 기준은 iCurrentLevel이다. Effect.iLevelIndex 값이 다르면 이 항목을 건너뛴다.
		if (!Owner.Is_Valid() || nullptr == Effect.pObject || Effect.iLevelIndex != iCurrentLevel)
		{
			Record_ActiveEffectRuntimeFailure(
				Effect,
				"V1.follow.owner",
				!Owner.Is_Valid() ? "owner expired or ownership is ambiguous" : "effect object is unavailable");
			Effect.bFollowAnchorMissing = true;

			// 판단 1-1. Effect.pObject의 참조를 얻은 경우에만 멤버 Set_Visible에 접근한다.
			if (nullptr != Effect.pObject)
			{
				Effect.pObject->Set_Visible(false);
			}

			continue;
		}

		if (Effect.Artist31470TransformHistory.bEnabled)
		{
			const shared_ptr<Engine::CModel> pHistoryModel = Effect.Artist31470TransformHistory.pModel.lock();

			if (nullptr == Owner.pCharacter || nullptr == pHistoryModel ||
				Owner.pCharacter->Get_BodyModel() != pHistoryModel ||
				!Is_NonDegenerateAffineMatrix(Effect.Artist31470TransformHistory.ActionStartRootWorld))
			{
				Record_ActiveEffectRuntimeFailure(
					Effect,
					"V1.follow.artist-history",
					nullptr == Owner.pCharacter ? "Artist history character is unavailable"
					: nullptr == pHistoryModel  ? "Artist history model expired"
					: Owner.pCharacter->Get_BodyModel() != pHistoryModel
						? "Artist history model identity changed"
						: "Artist action-start root is degenerate or non-finite");
				Effect.bFollowAnchorMissing = true;
				Effect.pObject->Set_Visible(false);
			}

			/* Artist 31470 has no gameplay movement.  Its typed history provider
			   owns both the captured root and WP_SDM_R_Battle anchor, so the live
			   current-pose synchronization below must not overwrite either one. */
			continue;
		}

		if (0u != Effect.iWorldRootHandle)
		{
			Effect.pObject->Set_RootWorldForNextUpdate(Effect.WorldRoot);

			/* An NPC action spawn keeps its snapshot root but follows the
			   NPC's live bones for socket-attached emitters. */
			if (nullptr != Owner.pActorAnchors && !Effect.SourceAnchorRequests.empty())
			{
				Resolve_SourceAnchors(
					Owner,
					Effect.eScalePolicy,
					Effect.vWorldScale,
					Effect.SourceAnchorRequests,
					Effect.SourceAnchorWorldsScratch);
				Effect.pObject->Set_SourceAnchorWorlds(std::move(Effect.SourceAnchorWorldsScratch));
			}

			continue;
		}

		Resolve_SourceAnchors(
			Owner,
			Effect.eScalePolicy,
			Effect.vWorldScale,
			Effect.SourceAnchorRequests,
			Effect.SourceAnchorWorldsScratch);
		Effect.pObject->Set_SourceAnchorWorlds(std::move(Effect.SourceAnchorWorldsScratch));

		if (EFFECT_FOLLOW_POLICY::FOLLOW != Effect.eFollowPolicy && !Effect.bPendingInitialSeek)
		{
			continue;
		}

		float4x4_t Anchor{};
		const char* anchorFailure = "follow anchor resolution failed";

		// 판단 2. Try_ComposeCueScalePolicyRoot도 Anchor를 사용하므로 먼저 Resolve_Anchor의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Resolve_Anchor(Owner, Effect.strAnchorSlotId, Anchor, &anchorFailure))
		{
			Record_ActiveEffectRuntimeFailure(Effect, "V1.follow.anchor", anchorFailure);
			Effect.bFollowAnchorMissing = true;
			Effect.pObject->Set_Visible(false);
			continue;
		}

		float4x4_t Root{};

		if (!Try_ComposeCueScalePolicyRoot(
				Effect.LocalTransform,
				Effect.eScalePolicy,
				Effect.vWorldScale,
				Anchor,
				Effect.eOrientationPolicy,
				Effect.fActionFacingYawDegrees,
				Root))
		{
			Record_ActiveEffectRuntimeFailure(
				Effect,
				"V1.follow.root",
				"cue root composition rejected local transform, anchor basis, scale or orientation");
			Effect.bFollowAnchorMissing = true;
			Effect.pObject->Set_Visible(false);
			continue;
		}

		Effect.pObject->Set_RootWorldForNextUpdate(Root);
	}
}

// m_PendingEffectSpawns에서 strOccurrenceId 값이 occurrenceId에 맞는 항목들을 찾아 제거한다.
void CEffectPresentationService::Stop_CharacterOccurrence(
	const shared_ptr<CCharacter>& owner, const string& occurrenceId)
{
	if (!owner || occurrenceId.empty())
	{
		return;
	}

	m_PendingEffectSpawns.erase(
		std::remove_if(
			m_PendingEffectSpawns.begin(),
			m_PendingEffectSpawns.end(),
			[&](const PENDING_EFFECT_SPAWN& pending)
			{
				return pending.Desc.pOwner.lock() == owner && pending.Desc.strOccurrenceId == occurrenceId;
			}),
		m_PendingEffectSpawns.end());

	for (size_t index = m_ActiveEffects.size(); index-- > 0u;)
	{
		if (m_ActiveEffects[index].pOwner.lock() == owner && m_ActiveEffects[index].strOccurrenceId == occurrenceId)
		{
			Remove_At(index);
		}
	}
}

void CEffectPresentationService::Stop_Owner(const shared_ptr<CCharacter>& pOwner)
{
	// 판단 1. 지정 소유자의 제품 카메라와 활성 이펙트를 정리한다. 다른 소유자에게 연결된 표현은 유지한다.
	if (m_CameraCharacter.lock() == pOwner)
	{
		Release_ProductCamera();
	}

	if (nullptr == pOwner)
	{
		return;
	}

	m_PendingEffectSpawns.erase(
		std::remove_if(
			m_PendingEffectSpawns.begin(),
			m_PendingEffectSpawns.end(),
			[&pOwner](const PENDING_EFFECT_SPAWN& Pending)
			{
				return Pending.Desc.pOwner.lock() == pOwner;
			}),
		m_PendingEffectSpawns.end());

	for (size_t iEffect = m_ActiveEffects.size(); iEffect-- > 0u;)
	{
		if (m_ActiveEffects[iEffect].pOwner.lock() == pOwner)
		{
			Remove_At(iEffect);
		}
	}
}

// m_PendingEffectSpawns에서 제거 조건을 만족한 항목을 골라 컨테이너 끝까지 정리한다.
void CEffectPresentationService::Stop_VehicleOwner(const shared_ptr<CCharacter>& owner)
{
	if (!owner)
	{
		return;
	}

	m_PendingEffectSpawns.erase(
		std::remove_if(
			m_PendingEffectSpawns.begin(),
			m_PendingEffectSpawns.end(),
			[&owner](const PENDING_EFFECT_SPAWN& pending)
			{
				return pending.Desc.bVehicleModelAnchors && pending.Desc.pOwner.lock() == owner;
			}),
		m_PendingEffectSpawns.end());

	for (size_t index = m_ActiveEffects.size(); index-- > 0u;)
	{
		if (m_ActiveEffects[index].bVehicleModelAnchors && m_ActiveEffects[index].pOwner.lock() == owner)
		{
			Remove_At(index);
		}
	}
}

// 직접 호출 위치 · CClientLevel_Manager::Apply_LevelRequest(ClientLevel_Manager.cpp).
void CEffectPresentationService::Clear_Level(const uint32_t iLevelIndex)
{
	// 판단 1. 지정한 레벨의 카메라와 활성 이펙트를 정리한다. 레벨 종료 시 다른 레벨의 표현까지 해제하지 않는다.
	if (m_FrameCameraLevel == iLevelIndex)
	{
		Release_ProductCamera();
		m_FrameCamera.reset();
		m_FrameCameraLevel = UINT32_MAX;
	}

	m_PendingEffectSpawns.erase(
		std::remove_if(
			m_PendingEffectSpawns.begin(),
			m_PendingEffectSpawns.end(),
			[iLevelIndex](const PENDING_EFFECT_SPAWN& Pending)
			{
				return Pending.iLevelIndex == iLevelIndex;
			}),
		m_PendingEffectSpawns.end());

	for (size_t iEffect = m_ActiveEffects.size(); iEffect-- > 0u;)
	{
		if (m_ActiveEffects[iEffect].iLevelIndex == iLevelIndex)
		{
			Remove_At(iEffect);
		}
	}
}

// m_PendingEffectSpawns에 보관한 항목을 비운다.
void CEffectPresentationService::Clear_All()
{
	Release_ProductCamera();
	m_PendingEffectSpawns.clear();

	while (!m_ActiveEffects.empty())
	{
		Remove_At(m_ActiveEffects.size() - 1u);
	}

	m_Preparation.strStatus = "All runtime Effect instances cleared.";
}

// m_Preparation.RuntimePreparationEffectIds, m_Preparation.RuntimePreparationFailureStatus, m_Preparation.RuntimePreparationBlockingStatus에 보관한 항목을 비운다. m_Preparation.RuntimePreparationJob의 참조를 해제한다.
void CEffectPresentationService::Release_PreparedResources()
{
	Cancel_LoadingProductCuePreparation(m_Preparation.RuntimePreparationJob, m_Preparation.RuntimePreparationEpoch);
	m_Preparation.RuntimePreparationWorker.Stop();
	m_Preparation.RuntimePreparationJob.reset();
	m_Preparation.RuntimePreparationEpoch = 0u;
	m_Preparation.RuntimePreparationEffectIds.clear();
	m_Preparation.RuntimePreparationFailureStatus.clear();
	m_Preparation.RuntimePreparationAbandoned = false;
	m_Preparation.RuntimePreparationFailureRevision = 0u;
	m_Preparation.RuntimePreparationBlockingStatus.clear();
	Release_ProductCamera();
	m_ProductCameraCache.clear();
	m_Preparation.ProductPrewarmQueue.Clear();
	m_Preparation.ProductEffectBudgetCosts.clear();
	m_Preparation.ProductEffectPlaybackDurations.clear();
	m_Preparation.ProductScreenOverlayTemplates.clear();
	m_iSceneBudgetRejectedSpawnCount = 0u;
	m_Preparation.ReconstructedArtist31470 = {};
	m_Preparation.LastArtist31470ToolPreviewConsumption = {};
	m_Preparation.LastArtist31470GameplayConsumption = {};
	m_Preparation.iArtist31470ToolPreviewConsumeCount = 0u;
	m_Preparation.iArtist31470GameplayConsumeCount = 0u;
	CEffectDocumentRenderer::Clear_Prepared_Catalog();
	m_Preparation.strStatus = "Effect product prewarm resources released.";
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Preview_PresentationGeometry(KoukuSaydonPresentationPlayer.cpp)
// m_Preparation.strStatus에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
const string& CEffectPresentationService::Get_Status()
{
	return m_Preparation.strStatus;
}

NS_END
