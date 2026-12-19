#include "Effect_Presentation_Internal.h"

// 카메라에 보이는 효과를 제출하고 화면 캡처 결과를 돌려준다.

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// 현재 레벨의 지연 제출 환경 이펙트 중 이번 틱에 준비된 항목을 처리하고, 고정 스텝 수와 버린 시간을 프로파일러에 기록한다.
void CEffectPresentationService::Submit_VisibleLevelPresentations()
{
	auto* profiler = CGameInstance::Get().Get_Profiler();

	// Engine::CProfilerScope profile(profiler, "Effect.LevelPresentation.VisibleUpdate");
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	uint64_t maximumFixedSteps = 0u;
	uint64_t discardedMicroseconds = 0u;

	for (size_t index = m_ActiveEffects.size(); index-- > 0u;)
	{
		ACTIVE_EFFECT& effect = m_ActiveEffects[index];

		if (!effect.bDeferredAmbientPresentation || !effect.bAmbientTickReady)
		{
			continue;
		}

		effect.bAmbientTickReady = false;

		// 판단 1. 이번 순회의 인덱스 기준은 currentLevel이다. effect.iLevelIndex 값이 다르면 이 항목을 건너뛴다.
		if (!effect.pObject || effect.iLevelIndex != currentLevel || effect.bFollowAnchorMissing ||
			effect.pObject->Is_RenderFailureIsolated())
		{
			Remove_At(index);
			continue;
		}

		const float3_t center{effect.WorldRoot._41, effect.WorldRoot._42, effect.WorldRoot._43};
		bool_t visible = true;
		{
			// Engine::CProfilerWorkScope workScope(profiler, Engine::EProfilerWork::AmbientVisibility);
			visible = !effect.bStaticAmbientBoundsValid ||
					  Is_WorldPresentationVisible(center, effect.fAmbientWorldRadius, effect.bAmbientRecentlyVisible);
		}

		if (!visible)
		{
			if (effect.bAmbientRecentlyVisible)
			{
				effect.pObject->Set_Visible(false);
			}

			effect.bAmbientRecentlyVisible = false;

			if (profiler)
			{
				profiler->Add_Counter(EProfilerCounter::EffectAmbientSuspended);
			}

			continue;
		}

		if (!effect.bAmbientRecentlyVisible)
		{
			effect.pObject->Set_Visible(true);
		}

		effect.bAmbientRecentlyVisible = true;

		// A moved root invalidates the admitted static sphere and keeps playback active.
		if (profiler && !effect.bStaticAmbientBoundsValid)
		{
			profiler->Add_Counter(EProfilerCounter::AmbientUnboundedUpdates);
		}

		{
			// Engine::CProfilerWorkScope workScope(profiler, Engine::EProfilerWork::AmbientAdvance);
			if (effect.bPendingInitialSeek)
			{
				effect.pObject->Set_SampleTime(effect.fPendingInitialSampleTimeSeconds);
				effect.bPendingInitialSeek = false;
			}
			else
			{
				// Apply after playback-rate scaling, only when this admitted ambient
				// occurrence actually advances. Hidden time remains paused as before.
				const f32_t visualDelta = Commit_AmbientVisualDeltaSeconds(effect.fAmbientTickDelta);
				const uint64_t previousStep = effect.pObject->Get_PreviewSimulationStep();
				effect.pObject->Advance_Preview(visualDelta);
				effect.fElapsedCueTimeSeconds += visualDelta;

				if (profiler)
				{
					const uint64_t currentStep = effect.pObject->Get_PreviewSimulationStep();
					const uint64_t fixedSteps = currentStep >= previousStep ? currentStep - previousStep : 0u;
					profiler->Add_Counter(EProfilerCounter::EffectAmbientFixedSteps, fixedSteps);
					maximumFixedSteps = (std::max)(maximumFixedSteps, fixedSteps);

					if (std::isfinite(effect.fAmbientTickDelta) && effect.fAmbientTickDelta > visualDelta)
					{
						profiler->Add_Counter(EProfilerCounter::EffectAmbientClampedUpdates);

						const f64_t discarded = std::round(
							(static_cast<f64_t>(effect.fAmbientTickDelta) - static_cast<f64_t>(visualDelta)) *
							1000000.0);
						const uint64_t available = (numeric_limits<uint64_t>::max)() - discardedMicroseconds;

						// Saturate only the integer telemetry capacity, never the raw
						// duration used to calculate how much visual time was discarded.
						if (std::isfinite(discarded) && discarded >= 0.0 && discarded < static_cast<f64_t>(available))
						{
							discardedMicroseconds += static_cast<uint64_t>(discarded);
						}
						else
						{
							discardedMicroseconds = (numeric_limits<uint64_t>::max)();
						}
					}
				}
			}
		}

		if (profiler)
		{
			profiler->Add_Counter(EProfilerCounter::EffectAmbientAdvanced);
		}

		HRESULT submitResult = S_OK;
		{
			// Engine::CProfilerWorkScope workScope(profiler, Engine::EProfilerWork::AmbientSubmit);
			submitResult = effect.pObject->Submit_RenderGroups();
		}

		if (FAILED(submitResult))
		{
			m_Preparation.strStatus = effect.pObject->Get_Status();
			Record_ActiveEffectRuntimeFailure(effect, "V1.ambient.submit", m_Preparation.strStatus);
			Remove_At(index);
		}
	}

	if (profiler)
	{
		profiler->Set_Counter(EProfilerCounter::EffectAmbientDiscardedMicroseconds, discardedMicroseconds);
		profiler->Set_Counter(EProfilerCounter::EffectAmbientMaxFixedSteps, maximumFixedSteps);
	}
}

// 호출 위치 · CEffectPresentationService::Submit_VisibleLevelPresentations
// 입력 center와 policy, 0u를 CMapAssetRenderUtils::Evaluate_FrustumVisibility에 전달한다.
bool_t CEffectPresentationService::Is_WorldPresentationVisible(
	const float3_t& center, const f32_t radius, const bool_t recentlyVisible)
{
	auto* profiler = CGameInstance::Get().Get_Profiler();

	if (profiler)
	{
		profiler->Add_Counter(EProfilerCounter::EffectBoundsCandidates);
	}

	const auto* camera = CMapAssetRenderUtils::Capture_CameraCullSnapshotView();

	// 판단 1. camera의 멤버 view에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!camera)
	{
		return true;
	}

	// Sprite billboard axes/camera offset use the unnormalized inverse view.
	// Static visual bounds assume a rigid camera; unusual scaled/sheared views
	// must retain playback instead of clipping a larger billboard.
	const auto& view = camera->view;

	if (std::abs(view._14) > 1.e-6f || std::abs(view._24) > 1.e-6f || std::abs(view._34) > 1.e-6f ||
		std::abs(view._44 - 1.f) > 1.e-6f)
	{
		return true;
	}

	for (size_t row = 0u; row < 3u; ++row)
	{
		for (size_t other = row; other < 3u; ++other)
		{
			double dot = 0.0;

			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				dot += double(view.m[row][axis]) * view.m[other][axis];
			}

			// 판단 2. dot가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(dot) || std::abs(dot - (row == other ? 1.0 : 0.0)) > 1.e-4)
			{
				return true;
			}
		}
	}

	MAP_FRUSTUM_CULLING_POLICY policy;
	// The admitted sphere already encloses the complete visual footprint.
	// Keep only a small reentry band, not tens of metres of hidden playback.
	policy.baseMargin = recentlyVisible ? 0.5f : 0.f;
	policy.largeObjectRadiusThreshold = 0.f;
	policy.largeObjectAbsoluteMargin = 0.f;
	policy.largeObjectRelativeMargin = 0.f;
	MAP_FRUSTUM_RUNTIME_STATE state;
	MAP_FRUSTUM_CULL_DECISION decision;
	const bool_t visible = !CMapAssetRenderUtils::Evaluate_FrustumVisibility(
							   policy,
							   *camera,
							   {},
							   {},
							   0u,
							   center,
							   radius,
							   state,
							   decision) ||
						   decision.shouldRender;

	if (!visible && profiler)
	{
		profiler->Add_Counter(EProfilerCounter::EffectBoundsCulled);
	}

	return visible;
}

// 호출 위치 · CLevel_Development::Submit_TriggerMarkers(Level_Development.cpp)
// Handle가 유효하지 않은 경우 E_INVALIDARG를 반환한다. Commit_ExternalTransformHistorySample에 historyError를 인자로 전달한다.
HRESULT CEffectPresentationService::Submit_LevelPlacementSample(
	const EFFECT_WORLD_ROOT_HANDLE Handle, const bool_t visible)
{
	if (!Handle.Is_Valid())
	{
		m_Preparation.strStatus = "Level placement sample needs a valid Effect handle.";
		return E_INVALIDARG;
	}

	const auto effect = std::find_if(
		m_ActiveEffects.begin(),
		m_ActiveEffects.end(),
		[Handle](const ACTIVE_EFFECT& value)
		{
			return value.iWorldRootHandle == Handle.iValue;
		});

	if (effect == m_ActiveEffects.end())
	{
		const bool_t pending = std::any_of(
			m_PendingEffectSpawns.begin(),
			m_PendingEffectSpawns.end(),
			[Handle](const PENDING_EFFECT_SPAWN& value)
			{
				return value.Desc.iWorldRootHandle == Handle.iValue;
			});

		m_Preparation.strStatus = pending ? "Level placement Effect is waiting for spawn commit."
										  : "Level placement Effect handle is no longer active.";
		return pending ? S_FALSE : E_FAIL;
	}

	// Reject other Effect owners without changing their visibility or submission.
	// 판단 1. effect->pObject의 멤버 Use_ExplicitRenderSubmission에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!effect->pObject || !effect->bLevelOwned || !effect->bExternallySampled ||
		effect->iLevelIndex != CGameInstance::Get().Get_CurrentLevelID())
	{
		m_Preparation.strStatus = "Level placement sample needs a current Level-owned externally sampled Effect.";
		return E_INVALIDARG;
	}

	effect->pObject->Use_ExplicitRenderSubmission();

	if (!visible)
	{
		effect->pObject->Set_Visible(false);
		effect->bPendingInitialSeek = false;
		return S_OK;
	}

	const auto fail = [&](const HRESULT result, string reason)
	{
		effect->pObject->Set_Visible(false);
		effect->bPendingInitialSeek = false;
		m_Preparation.strStatus = std::move(reason);
		return result;
	};

	if (effect->bFollowAnchorMissing)
	{
		return fail(E_FAIL, "Level placement Effect lost its world root.");
	}

	if (effect->pObject->Is_RenderFailureIsolated())
	{
		return fail(effect->pObject->Get_IsolatedRenderFailure(), effect->pObject->Get_Status());
	}

	if (effect->bPendingInitialSeek)
	{
		if (!effect->ExternalTransformProvider)
		{
			return fail(E_INVALIDARG, "Level placement sample needs its transform-history provider.");
		}

		string historyError;

		if (!Commit_ExternalTransformHistorySample(*effect, historyError))
		{
			effect->bExternalHistorySampled = false;
			return fail(E_FAIL, "Level placement transform-history sample failed: " + historyError);
		}
	}

	effect->pObject->Set_Visible(true);

	const HRESULT result = effect->pObject->Submit_RenderGroups();

	if (FAILED(result))
	{
		return fail(result, effect->pObject->Get_Status());
	}

	return result;
}

// 호출 위치 · CEffectPresentationService::Commit_PendingSpawns
// Handle가 유효하지 않은 경우 false를 반환한다. 입력 visible를 effect.pObject->Set_InspectionVisible에 전달한다.
bool_t CEffectPresentationService::Set_WorldRootInspectionVisible(
	const EFFECT_WORLD_ROOT_HANDLE Handle, const bool_t visible)
{
	if (!Handle.Is_Valid())
	{
		return false;
	}

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	for (auto& effect : m_ActiveEffects)
	{
		if (effect.iWorldRootHandle != Handle.iValue)
		{
			continue;
		}

		// 판단 1. effect.pObject의 멤버 Set_InspectionVisible에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!effect.pObject || !effect.bLevelOwned || !effect.bExternallySampled || effect.iLevelIndex != currentLevel)
		{
			return false;
		}

		effect.bInspectionVisible = visible;
		effect.pObject->Set_InspectionVisible(visible);
		return true;
	}

	for (auto& pending : m_PendingEffectSpawns)
	{
		if (pending.Desc.iWorldRootHandle != Handle.iValue)
		{
			continue;
		}

		if (!pending.Desc.bLevelOwned || !pending.Desc.bExternallySampled || pending.iLevelIndex != currentLevel)
		{
			return false;
		}

		pending.bInspectionVisible = visible;
		return true;
	}

	return false;
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Update_OccurrencePlayback(KoukuSaydonPresentationPlayer_Occurrence.cpp)
// Handle가 유효하지 않은 경우 E_INVALIDARG를 반환한다. Commit_ExternalTransformHistorySample에 historyError를 인자로 전달한다.
HRESULT CEffectPresentationService::Commit_WorldRootCaptureSample(const EFFECT_WORLD_ROOT_HANDLE Handle)
{
	if (!Handle.Is_Valid())
	{
		return E_INVALIDARG;
	}

	const auto effect = std::find_if(
		m_ActiveEffects.begin(),
		m_ActiveEffects.end(),
		[Handle](const ACTIVE_EFFECT& value)
		{
			return value.iWorldRootHandle == Handle.iValue;
		});

	if (effect == m_ActiveEffects.end())
	{
		return std::any_of(
				   m_PendingEffectSpawns.begin(),
				   m_PendingEffectSpawns.end(),
				   [Handle](const PENDING_EFFECT_SPAWN& value)
				   {
					   return value.Desc.iWorldRootHandle == Handle.iValue;
				   })
				   ? S_FALSE
				   : E_FAIL;
	}

	if (!effect->pObject || !effect->bExternallySampled || effect->bFollowAnchorMissing ||
		effect->pObject->Is_RenderFailureIsolated())
	{
		m_Preparation.strStatus = "Scene capture sample needs a live externally sampled Effect handle.";
		return E_FAIL;
	}

	// 판단 1. 최초 외부 시각을 맞춰야 하는 발생만 루트 변환의 이력을 확정한다. 이미 초기 seek가 끝난 효과를 같은 시각에 다시 평가하지 않는다.
	if (!effect->bPendingInitialSeek)
	{
		return S_OK;
	}

	if (!effect->ExternalTransformProvider)
	{
		m_Preparation.strStatus = "Scene capture sample needs its admitted transform-history provider.";
		return E_INVALIDARG;
	}

	string historyError;

	// MainApp's final preview sample follows the service's normal update.
	// Commit that exact sample before FrameProviders build this render frame.
	if (!Commit_ExternalTransformHistorySample(*effect, historyError))
	{
		m_Preparation.strStatus = "Scene capture transform-history sample failed: " + historyError;
		return E_FAIL;
	}

	return S_OK;
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Seek_Preview(KoukuSaydonPresentationPlayer.cpp)
// Handle가 유효하지 않은 경우 이 단계에서 반환한다. Handle에 Is_Valid를 전달한다.
void CEffectPresentationService::Set_ScreenPostCaptureAllowed(
	const EFFECT_WORLD_ROOT_HANDLE Handle, const bool_t allowed)
{
	if (!Handle.Is_Valid())
	{
		return;
	}

	const auto effect = std::find_if(
		m_ActiveEffects.begin(),
		m_ActiveEffects.end(),
		[Handle](const ACTIVE_EFFECT& value)
		{
			return value.iWorldRootHandle == Handle.iValue;
		});

	if (effect != m_ActiveEffects.end() && effect->pObject)
	{
		effect->pObject->Set_ScreenPostCaptureAllowed(allowed);
	}
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Resolve_PreviewCaptureClock(KoukuSaydonPresentationPlayer.cpp)
// Handle가 유효하지 않은 경우 또는 elementId가 비어 있는 경우 false를 반환한다. Handle에 Is_Valid를 전달한다.
bool_t CEffectPresentationService::Has_CapturedScreenPost(
	const EFFECT_WORLD_ROOT_HANDLE Handle, const string& elementId)
{
	if (!Handle.Is_Valid() || elementId.empty())
	{
		return false;
	}

	const auto effect = std::find_if(
		m_ActiveEffects.begin(),
		m_ActiveEffects.end(),
		[Handle](const ACTIVE_EFFECT& value)
		{
			return value.iWorldRootHandle == Handle.iValue;
		});

	return effect != m_ActiveEffects.end() && effect->pObject && effect->pObject->Has_CapturedScreenPost(elementId);
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Resolve_PreviewCaptureClock(KoukuSaydonPresentationPlayer.cpp)
// Handle가 유효하지 않은 경우 S_FALSE를 반환한다. m_PendingEffectSpawns의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
HRESULT CEffectPresentationService::Get_ScreenPostCaptureResult(
	const EFFECT_WORLD_ROOT_HANDLE Handle, const string& elementId)
{
	if (!Handle.Is_Valid())
	{
		return S_FALSE;
	}

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 E_INVALIDARG를 반환한다.
	if (elementId.empty())
	{
		return E_INVALIDARG;
	}

	const auto effect = std::find_if(
		m_ActiveEffects.begin(),
		m_ActiveEffects.end(),
		[Handle](const ACTIVE_EFFECT& value)
		{
			return value.iWorldRootHandle == Handle.iValue;
		});

	// 판단 2. effect가 m_ActiveEffects의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (effect != m_ActiveEffects.end())
	{
		return effect->pObject ? effect->pObject->Get_ScreenPostCaptureResult(elementId) : E_FAIL;
	}

	return std::any_of(
			   m_PendingEffectSpawns.begin(),
			   m_PendingEffectSpawns.end(),
			   [Handle](const PENDING_EFFECT_SPAWN& value)
			   {
				   return value.Desc.iWorldRootHandle == Handle.iValue;
			   })
			   ? S_FALSE
			   : E_FAIL;
}

// 호출 위치 · CClassSelectionPresentation::Sample_Effects(ClassSelectionPresentation.cpp)
// Handle가 유효하지 않은 경우 이 단계에서 반환한다. Remove_At에 index를 전달해 지정한 항목을 제거한다.
void CEffectPresentationService::Stop_WorldRoot(const EFFECT_WORLD_ROOT_HANDLE Handle)
{
	if (!Handle.Is_Valid())
	{
		return;
	}

	m_PendingEffectSpawns.erase(
		std::remove_if(
			m_PendingEffectSpawns.begin(),
			m_PendingEffectSpawns.end(),
			[Handle](const PENDING_EFFECT_SPAWN& Pending)
			{
				return Pending.Desc.iWorldRootHandle == Handle.iValue;
			}),
		m_PendingEffectSpawns.end());

	// 판단 1. 활성 목록을 뒤에서 앞으로 훑어 같은 월드 핸들의 발생을 모두 지운다. 삭제로 당겨진 항목을 건너뛰지 않도록 순서를 택한다.
	for (size_t index = m_ActiveEffects.size(); index-- > 0u;)
	{
		if (m_ActiveEffects[index].iWorldRootHandle == Handle.iValue)
		{
			Remove_At(index);
		}
	}
}

NS_END
