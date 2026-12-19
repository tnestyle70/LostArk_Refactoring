#include "Valtan_Internal.h"

NS_BEGIN(Client)

using namespace ValtanDetail;
using namespace LostArk::Shared;

// 역방향 탐색은 프레임이 지난 뒤에도 배치 당시의 월드 행렬을 참조한다.
class CCombatObjectRoot final : public IEffectTransformSource
{
public:
	bool_t Sample_Transform(f32_t, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& sample, string& error) const override
	{
		sample = {};
		sample.RootWorld = m_Root;
		error.clear();

		return true;
	}

private:
	float4x4_t m_Root{};

public:
	explicit CCombatObjectRoot(const float4x4_t& root) : m_Root{root}
	{
	}
};

bool_t CValtan::Reject_CombatObjectPreview(const string& status)
{
	const string reason = status;

	Stop_LocalPatternCombatObjectPreview();
	m_strLocalPreviewCombatObjectStatus = reason;

	return false;
}

static void Stop_CombatObjectEffect(uint64_t& value)
{
	if (0u != value)
	{
		CEffectPresentationService::Stop_WorldRoot({value});
	}

	value = 0u;
}

static bool_t Sample_CombatObjectEffect(
	const float4x4_t& Root,
	const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER& RootHistory,
	const string& Occurrence,
	uint32_t iGeneration,
	string& strOutStatus,
	const string& AssetId,
	const string& Suffix,
	f32_t fAgeSeconds,
	uint64_t& HandleValue)
{
	if (0u == HandleValue)
	{
		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC Desc;
		Desc.iLevelIndex = CGameInstance::Get().Get_CurrentLevelID();
		Desc.strEffectAssetId = AssetId;
		Desc.strPlacementId = Occurrence + Suffix;
		Desc.RootWorld = Root;
		Desc.iSpawnTick = iGeneration;
		Desc.fInitialSampleTimeSeconds = fAgeSeconds;
		Desc.bExternallySampled = true;
		EFFECT_WORLD_ROOT_HANDLE Handle;

		if (!CEffectPresentationService::Spawn_LevelPlacement(Desc, Handle, strOutStatus))
		{
			return false;
		}

		HandleValue = Handle.iValue;
	}

	// 판단 1. 외부 핸들은 역방향 탐색을 위해 종료한 오브젝트를 보관한다.
	// 일시정지 중 별도의 실제 시간으로 진행시키지 않는다.
	if (!CEffectPresentationService::Seek_WorldRoot({HandleValue}, fAgeSeconds, RootHistory))
	{
		strOutStatus = "Local combat-object external Effect sample lost its handle.";
		return false;
	}

	return true;
}

bool_t CValtan::Apply_CombatObjectPresentationEvent(
	const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event, string& outStatus, bool_t* pOutVisualCommitted)
{
	outStatus.clear();

	if (pOutVisualCommitted)
	{
		*pOutVisualCommitted = false;
	}

	if (!m_isServerAuthoritative || m_isReplicationDormant || 0u == event.iEventSequence ||
		COMBAT_OBJECT_PRESENTATION_EVENT_KIND::HIT_PULSE != event.eKind)
	{
		outStatus = "Combat-object presentation event is invalid for this boss.";
		return false;
	}

	if (event.iEventSequence <= m_iLastCombatObjectPresentationEventSequence)
	{
		return true;
	}

	m_iLastCombatObjectPresentationEventSequence = event.iEventSequence;

	/* HIT_PULSE에는 독립된 서버 자세가 들어
	   있다. 같은 룸 틱에 전투 오브젝트가 사라져도
	   자연 수명의 타격 Effect는 그 자세로
	   시작한다. 루트 효과와 그 소멸 처리는 기존 전투
	   오브젝트 표현이 소유한다. */
	bool_t hitEffectSucceeded = true;
	bool_t hitEffectConfigured = false;
	string hitEffectStatus;
	const BOSS_ACTOR_ENTRY* actor = CActorCatalog::Find_Boss(m_strArchetypeId);

	// 판단 1. actor의 참조를 얻은 경우에만 멤버 combatObjectVisuals에 접근한다.
	if (nullptr != actor)
	{
		const auto visual = ranges::find(
			actor->combatObjectVisuals,
			event.strCombatObjectArchetypeId,
			&BOSS_COMBAT_OBJECT_VISUAL_ENTRY::combatObjectArchetypeId);

		/* 제품 V2 그룹은 마지막 자식까지 전체 효과 시간축을
		   소유한다. hitEffectAssetId는 V1
		   저작 프리뷰에서 사용하며 소리용 서버 사건이 도착해도
		   실제 V2 그룹 위에 중복 표시하지 않는다. */
		if (actor->combatObjectVisuals.end() != visual &&
			BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1 == visual->activeEffectKind &&
			(!visual->hitEffectAssetId.empty() || !visual->armedEffectAssetId.empty()))
		{

			EFFECT_WORLD_ROOT_SPAWN_DESC desc;
			const bool_t armed =
				!visual->armedPresentationEventId.empty() && event.strHitId == visual->armedPresentationEventId;

			desc.strEffectAssetId = armed ? visual->armedEffectAssetId : visual->hitEffectAssetId;
			desc.pBossBudgetAndLifetimeOwner = static_pointer_cast<CValtan>(shared_from_this());
			desc.RootWorld = visual->Make_WorldRoot(
				float3_t(event.fPositionX, event.fPositionY, event.fPositionZ),
				event.fYawDegrees);
			desc.strOccurrenceId =
				"combatobject.hit." + to_string(event.iCombatObjectId) + "." + to_string(event.iEventSequence);
			desc.iSpawnTick = event.iServerTick;
			EFFECT_WORLD_ROOT_HANDLE handle;

			// 전체 시퀀스 에셋이 Armed와 Hit에 공통이면 실제 Hit까지 시작을 미룰 수
			// 있다. Armed는 상태와 소리의 표식만 전달해 같은 에셋을 다시 재생하지 않는다.
			const bool_t deferArmedVisual = armed && !visual->armedEffectOwnsTerminal && !visual->stopActiveOnArmed &&
											visual->armedEffectAssetId == visual->hitEffectAssetId;

			hitEffectConfigured = !desc.strEffectAssetId.empty() && !deferArmedVisual;

			if (visual->armedEffectOwnsTerminal)
			{
				// 취소된 오브젝트는 종료 사건을 보내지 않을 수 있다. 소유 기록은
				// 지원하는 저작 수명 600초에 서버 틱 1초분을 더한 기간만 둔다.
				constexpr uint32_t MaxOwnerAgeTicks = static_cast<uint32_t>(601.f * VALTAN_SERVER_TICK_HZ);

				// 판단 1-1. m_ArmedCombatObjectTerminalOwners에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 Owner에 이어
				// 받는다.
				for (auto Owner = m_ArmedCombatObjectTerminalOwners.begin();
					 Owner != m_ArmedCombatObjectTerminalOwners.end();)
				{
					if (event.iServerTick >= Owner->second && event.iServerTick - Owner->second > MaxOwnerAgeTicks)
					{
						Owner = m_ArmedCombatObjectTerminalOwners.erase(Owner);
					}
					else
					{
						++Owner;
					}
				}

				const auto Owner = m_ArmedCombatObjectTerminalOwners.find(event.iCombatObjectId);

				if (Owner != m_ArmedCombatObjectTerminalOwners.end())
				{
					// 중복 Armed 표식과 나중의 Hit는 Off 연출을 재시작하지 않는다.
					// 아래 Sound 처리는 같은 사건을 독립적으로 소비한다.
					hitEffectConfigured = false;

					if (!armed)
					{
						m_ArmedCombatObjectTerminalOwners.erase(Owner);
					}
				}
				else if (
					armed &&
					m_ArmedCombatObjectTerminalOwners.size() >= 4u * LostArk::Shared::MAX_COMBAT_OBJECTS_PER_SNAPSHOT)
				{
					// 수명 중인 소유자를 밀어내면 종료 효과가 중복될 수 있으므로 기존 소유자를
					// 보존한다. Armed에서 시작에 실패해도 나중의 직접 Hit는 시도할 수 있다.
					hitEffectConfigured = false;
					hitEffectSucceeded = false;
					hitEffectStatus = "Combat-object armed Effect ownership capacity exceeded.";
				}
			}

			if (hitEffectConfigured)
			{
				hitEffectSucceeded = CEffectPresentationService::Spawn_WorldRoot(desc, handle, hitEffectStatus);

				if (hitEffectSucceeded && armed && visual->armedEffectOwnsTerminal)
				{
					m_ArmedCombatObjectTerminalOwners.emplace(event.iCombatObjectId, event.iServerTick);
				}
			}
		}
	}

	// 판단 2. Sound 재생에 실패해도 이미 성공한 시각 효과 교체는 유지한다.
	if (pOutVisualCommitted)
	{
		*pOutVisualCommitted = hitEffectSucceeded;
	}

	const string key = Make_CombatObjectSoundSourceKey(event.strCombatObjectArchetypeId, event.strHitId);
	const auto found = m_CombatObjectSoundCuesBySource.find(key);

	if (m_CombatObjectSoundCuesBySource.end() == found)
	{
		/* 서버 표현 사건 모두에 소리가 필요한 것은 아니다.
		바인딩 없는 타격은 무음으로 처리하고 필수 제품
		타격음의 누락은 통합 검증에서 워크벤치에 보고한다. */
		if (!hitEffectSucceeded)
		{
			outStatus = move(hitEffectStatus);
			return false;
		}

		if (hitEffectConfigured)
		{
			outStatus = "Played combat-object hit Effect for Server hit " + event.strHitId + ".";
		}

		return true;
	}

	const VALTAN_COMBAT_OBJECT_SOUND_CUE& cue = found->second;
	const vector<string>& variants = cue.ResolvedAssetIds;

	// 판단 3. variants에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (variants.empty())
	{
		outStatus = "Combat-object Sound event has no catalog asset: " + cue.strSoundEvent;
		return false;
	}

	const size_t variantIndex = static_cast<size_t>((event.iEventSequence - 1u) % variants.size());
	const filesystem::path soundPath = CRuntimeAssetRoot::Resolve(variants[variantIndex]);
	const bool_t soundPlayed =
		!soundPath.empty() &&
		(0u == cue.iPlaybackOffsetMs
			 ? SUCCEEDED(CGameInstance::Get().Play_Sound(soundPath.wstring(), 1.f))
			 : 0u != CGameInstance::Get().Play_SoundCue(soundPath.wstring(), 1.f, cue.iPlaybackOffsetMs, false, 1.f));

	if (!soundPlayed)
	{
		outStatus = (!hitEffectSucceeded ? hitEffectStatus + " " : "") +
					"Combat-object Sound asset could not play: " + variants[variantIndex];
		return false;
	}

	if (!hitEffectSucceeded)
	{
		outStatus = move(hitEffectStatus);
		return false;
	}

	outStatus = "Played " + cue.strBindingId + " for Server event " + event.strHitId + ".";

	return true;
}

// 호출 위치 · CValtan::Apply_LocalPatternPresentationSample
bool_t CValtan::Sync_LocalPatternCombatObjectPreview(
	const string_view actionId, const f32_t fActionAgeSeconds, string& strOutStatus, const bool_t bIndependentOwnerOnly)
{
	strOutStatus.clear();

	const auto StageStart = m_LocalPreviewStageStartMsByActionId.find(string(actionId));

	// 판단 1. fActionAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (m_isServerAuthoritative || !m_bLocalPatternAuthoringPreview || nullptr == m_pTransformCom || actionId.empty() ||
		m_LocalPreviewStageStartMsByActionId.end() == StageStart || !isfinite(fActionAgeSeconds) ||
		fActionAgeSeconds < 0.f)
	{
		strOutStatus = "Local combat-object preview clock is invalid.";
		return false;
	}

	const string Scope = bIndependentOwnerOnly ? "action:" + string(actionId) : "pattern:" + m_strLocalPreviewPatternId;

	if (m_strLocalPreviewCombatObjectScopeId != Scope)
	{
		Stop_LocalPatternCombatObjectPreview();
		vector<LOCAL_PATTERN_COMBAT_OBJECT_INSTANCE> StagedInstances;

		for (const auto& [OwnerActionId, Templates] : m_LocalPreviewCombatObjectsByActionId)
		{
			// 판단 2. OwnerActionId와 actionId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
			if (bIndependentOwnerOnly && OwnerActionId != actionId)
			{
				continue;
			}

			// 판단 3. StagedInstances에 넣을 값은 Templates의 각 항목에서 가져온다.
			for (const LOCAL_PATTERN_COMBAT_OBJECT_TEMPLATE& Template : Templates)
			{
				// 로컬 시험의 보스 루트는 승인 시점에 고정한다. ARENA_CENTER는
				// 저작된 착지 앵커와 월드 절대 각도로 방사 배치를 정한다.
				float3_t Origin = m_vLocalPreviewCombatObjectBossPosition;
				f32_t fYawBasisDegrees = m_fLocalPreviewCombatObjectBossYawDegrees;

				if (Template.bArenaCenterOrigin)
				{
					const auto Anchor = m_LocalPreviewArenaCenterAnchors.find(m_strLocalPreviewPatternId);

					// 판단 3-1. m_LocalPreviewArenaCenterAnchors의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
					if (m_LocalPreviewArenaCenterAnchors.end() == Anchor)
					{
						strOutStatus = "Local combat-object preview has no admitted arena-center anchor.";
						return false;
					}

					Origin = Anchor->second;
					fYawBasisDegrees = 0.f;
				}

				for (uint32_t iOrdinal = 0u; iOrdinal < Template.iCount; ++iOrdinal)
				{
					const f32_t fWorldDegrees = fYawBasisDegrees + Template.fStartAngleDegrees +
												Template.fAngleStepDegrees * static_cast<f32_t>(iOrdinal);
					const f32_t fRadians = XMConvertToRadians(fWorldDegrees);
					LOCAL_PATTERN_COMBAT_OBJECT_INSTANCE Instance;
					Instance.Template = Template;
					Instance.iOrdinal = iOrdinal;
					Instance.vPosition = {
						Origin.x + sin(fRadians) * Template.fRadiusM,
						Origin.y,
						Origin.z + cos(fRadians) * Template.fRadiusM};
					Instance.fYawDegrees = fWorldDegrees;
					Instance.TerminalHandles.resize(Template.PresentationEvents.size(), 0u);
					StagedInstances.push_back(move(Instance));
				}
			}
		}

		m_LocalPreviewCombatObjectInstances = move(StagedInstances);
		m_strLocalPreviewCombatObjectScopeId = Scope;
	}

	// 선택된 프리뷰 경로가 Stage 시작 오프셋을 제공한다. 이전
	// Stage에서 태어난 오브젝트도 같은 패턴 시계로 경계를 넘어 진행한다.
	const double fPatternAgeMs =
		static_cast<double>(StageStart->second) + static_cast<double>(fActionAgeSeconds) * 1000.0;

	Update_LocalPreviewCombatObjectHitChains(fPatternAgeMs);

	for (LOCAL_PATTERN_COMBAT_OBJECT_INSTANCE& Instance : m_LocalPreviewCombatObjectInstances)
	{
		const double fObjectAgeMs = fPatternAgeMs - static_cast<double>(Instance.Template.iOwnerStageStartMs) -
									static_cast<double>(Instance.Template.iFirstSpawnOffsetMs);

		if (fObjectAgeMs + 0.01 < 0.0)
		{
			Stop_CombatObjectEffect(Instance.iActiveHandle);
			Stop_CombatObjectEffect(Instance.iArmedHandle);
			Stop_CombatObjectEffect(Instance.iChainTerminalHandle);

			for (uint64_t& Handle : Instance.TerminalHandles)
			{
				Stop_CombatObjectEffect(Handle);
			}

			continue;
		}

		const f32_t fObjectAgeSeconds = static_cast<f32_t>((max)(0.0, fObjectAgeMs) * 0.001);
		const BOSS_COMBAT_OBJECT_VISUAL_ENTRY* Visual = CActorCatalog::Find_BossCombatObjectVisual(
			m_strArchetypeId,
			Instance.Template.strCombatObjectArchetypeId,
			Instance.Template.strClientVisualId);

		// 판단 4. Visual의 멤버 Make_WorldRoot에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == Visual || Visual->effectAssetId != Instance.Template.strActiveEffectAssetId ||
			Visual->hitEffectAssetId != Instance.Template.strTerminalEffectAssetId ||
			Visual->armedEffectAssetId != Instance.Template.strArmedEffectAssetId ||
			Visual->armedPresentationEventId != Instance.Template.strArmedPresentationEventId ||
			Visual->stopActiveOnHit != Instance.Template.bStopActiveOnHit ||
			Visual->stopActiveOnArmed != Instance.Template.bStopActiveOnArmed ||
			Visual->armedEffectOwnsTerminal != Instance.Template.bArmedEffectOwnsTerminal)
		{
			strOutStatus = "Local combat-object preview catalog visual changed after staging.";
			return Reject_CombatObjectPreview(strOutStatus);
		}

		const float4x4_t Root = Visual->Make_WorldRoot(Instance.vPosition, Instance.fYawDegrees);
		const string Occurrence =
			"valtan:local-preview:combat-object:owner:" + to_string(reinterpret_cast<uintptr_t>(this)) +
			"/generation:" + to_string(m_iLocalPreviewEffectGeneration) +
			"/action:" + Instance.Template.strOwnerActionId +
			"/template:" + to_string(Instance.Template.iTemplateOrdinal) + "/ordinal:" + to_string(Instance.iOrdinal);

		// 이 프리뷰 인스턴스의 배치 루트는 고정이다. 외부 이력 샘플러를 재사용해
		// 앞으로 재생하거나 같은 시각을 유지할 때 효과 전체를 다시 돌리지 않는다.
		const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER RootHistory{make_shared<CCombatObjectRoot>(Root)};

		if (Instance.Template.bOwnerHitChain)
		{
			const bool_t Armed =
				Instance.fChainArmedPatternMs >= 0.0 && fPatternAgeMs + 0.01 >= Instance.fChainArmedPatternMs;
			const bool_t Exploded = Armed && fPatternAgeMs + 0.01 >= Instance.fChainExplosionPatternMs;

			if ((Exploded && Instance.Template.bStopActiveOnHit) || (Armed && Instance.Template.bStopActiveOnArmed))
			{
				Stop_CombatObjectEffect(Instance.iActiveHandle);
			}
			else if (!Sample_CombatObjectEffect(
						 Root,
						 RootHistory,
						 Occurrence,
						 m_iLocalPreviewEffectGeneration,
						 strOutStatus,
						 Visual->effectAssetId,
						 "/active",
						 fObjectAgeSeconds,
						 Instance.iActiveHandle))
			{
				return Reject_CombatObjectPreview(strOutStatus);
			}

			// Armed와 Hit가 같은 에셋을 쓰더라도 Armed 시간축을 소유하지
			// 않으면 Hit에서만 시작한다. 즉시·지연 낙석의 표시 순서를 지킨다.
			const bool_t StartArmedVisual = Instance.Template.bArmedEffectOwnsTerminal ||
											Instance.Template.bStopActiveOnArmed ||
											Instance.Template.strArmedEffectAssetId != Visual->hitEffectAssetId;

			if (Armed && StartArmedVisual && (!Exploded || Instance.Template.bArmedEffectOwnsTerminal) &&
				!Instance.Template.strArmedEffectAssetId.empty())
			{
				if (!Sample_CombatObjectEffect(
						Root,
						RootHistory,
						Occurrence,
						m_iLocalPreviewEffectGeneration,
						strOutStatus,
						Instance.Template.strArmedEffectAssetId,
						"/armed",
						static_cast<f32_t>((fPatternAgeMs - Instance.fChainArmedPatternMs) * 0.001),
						Instance.iArmedHandle))
				{
					return Reject_CombatObjectPreview(strOutStatus);
				}
			}
			else
			{
				Stop_CombatObjectEffect(Instance.iArmedHandle);
			}

			if (Exploded && !Instance.Template.bArmedEffectOwnsTerminal)
			{
				if (!Sample_CombatObjectEffect(
						Root,
						RootHistory,
						Occurrence,
						m_iLocalPreviewEffectGeneration,
						strOutStatus,
						Visual->hitEffectAssetId,
						"/owner-hit-chain",
						static_cast<f32_t>((max)(0.0, fPatternAgeMs - Instance.fChainExplosionPatternMs) * 0.001),
						Instance.iChainTerminalHandle))
				{
					return Reject_CombatObjectPreview(strOutStatus);
				}
			}
			else
			{
				Stop_CombatObjectEffect(Instance.iChainTerminalHandle);
			}

			continue; // 소유자 타격 정책이 있으면 기존 오브젝트별 고정 타격을 대신한다.
		}

		// 제품에서 오브젝트가 사라진 뒤에도 자연 종료 효과는 남을 수 있다. 소유
		// Stage 끝에서 자르지 않고 저작된 Effect 수명을 샘플한다.
		const auto& Events = Instance.Template.PresentationEvents;
		bool armedOccurred = false;
		bool hitOccurred = false;

		for (const auto& event : Events)
		{
			if (fObjectAgeMs + .01 >= event.iAtMs)
			{
				if (event.strPresentationEventId == Visual->armedPresentationEventId)
				{
					armedOccurred = true;
				}
				else
				{
					hitOccurred = true;
				}
			}

			if (armedOccurred && hitOccurred)
			{
				break;
			}
		}

		if ((armedOccurred && Visual->stopActiveOnArmed) || (hitOccurred && Visual->stopActiveOnHit))
		{
			Stop_CombatObjectEffect(Instance.iActiveHandle);
		}
		else if (!Sample_CombatObjectEffect(
					 Root,
					 RootHistory,
					 Occurrence,
					 m_iLocalPreviewEffectGeneration,
					 strOutStatus,
					 Visual->effectAssetId,
					 "/active",
					 fObjectAgeSeconds,
					 Instance.iActiveHandle))
		{
			return Reject_CombatObjectPreview(strOutStatus);
		}

		for (size_t iEvent = 0u; iEvent < Instance.Template.PresentationEvents.size(); ++iEvent)
		{
			const LOCAL_PATTERN_COMBAT_OBJECT_EVENT& Event = Instance.Template.PresentationEvents[iEvent];

			if (fObjectAgeMs + 0.01 < static_cast<double>(Event.iAtMs))
			{
				Stop_CombatObjectEffect(Instance.TerminalHandles[iEvent]);
				continue;
			}

			const bool armed = Event.strPresentationEventId == Visual->armedPresentationEventId;

			if (!armed && armedOccurred && Visual->armedEffectOwnsTerminal)
			{
				Stop_CombatObjectEffect(Instance.TerminalHandles[iEvent]);
				continue;
			}

			if (!Sample_CombatObjectEffect(
					Root,
					RootHistory,
					Occurrence,
					m_iLocalPreviewEffectGeneration,
					strOutStatus,
					armed ? Visual->armedEffectAssetId : Visual->hitEffectAssetId,
					"/event:" + Event.strPresentationEventId,
					static_cast<f32_t>((max)(0.0, fObjectAgeMs - Event.iAtMs) * 0.001),
					Instance.TerminalHandles[iEvent]))
			{
				return Reject_CombatObjectPreview(strOutStatus);
			}
		}
	}

	strOutStatus = "Mirrored " + to_string(m_LocalPreviewCombatObjectInstances.size()) +
				   " local combat-object root(s) on the selected Pattern clock.";
	m_strLocalPreviewCombatObjectStatus = strOutStatus;

	return true;
}

// 로컬 미리보기로 생성한 전투 오브젝트들을 중지하고 인스턴스 목록을 정리한다.
void CValtan::Stop_LocalPatternCombatObjectPreview()
{
	// 판단 1. 전투 객체가 만든 활성·종료 이펙트 핸들은 실제 발급된 것만 정지한다. 다음 로컬 미리보기가 이전 객체의
	// 이펙트를 계속 제어하지 않도록 소유 값을 정리한다.
	for (LOCAL_PATTERN_COMBAT_OBJECT_INSTANCE& Instance : m_LocalPreviewCombatObjectInstances)
	{
		if (0u != Instance.iActiveHandle)
		{
			EFFECT_WORLD_ROOT_HANDLE Handle;
			Handle.iValue = Instance.iActiveHandle;
			CEffectPresentationService::Stop_WorldRoot(Handle);
			Instance.iActiveHandle = 0u;
		}

		for (uint64_t* Handle : {&Instance.iArmedHandle, &Instance.iChainTerminalHandle})
		{
			if (*Handle != 0u)
			{
				CEffectPresentationService::Stop_WorldRoot({*Handle});
			}

			*Handle = 0u;
		}

		for (uint64_t& iTerminalHandle : Instance.TerminalHandles)
		{
			if (0u == iTerminalHandle)
			{
				continue;
			}

			EFFECT_WORLD_ROOT_HANDLE Handle;
			Handle.iValue = iTerminalHandle;
			CEffectPresentationService::Stop_WorldRoot(Handle);
			iTerminalHandle = 0u;
		}
	}

	m_LocalPreviewCombatObjectInstances.clear();
	m_strLocalPreviewCombatObjectScopeId.clear();
	m_fLocalPreviewCombatObjectSampleMs = -1.0;
}

// 호출 위치 · CValtan::Sync_LocalPatternCombatObjectPreview
void CValtan::Update_LocalPreviewCombatObjectHitChains(const double fPatternAgeMs)
{
	if (m_isServerAuthoritative || !m_bLocalPatternAuthoringPreview || !isfinite(fPatternAgeMs) || fPatternAgeMs < 0.0)
	{
		return;
	}

	if (abs(fPatternAgeMs - m_fLocalPreviewCombatObjectSampleMs) <= 0.01)
	{
		return;
	}

	if (fPatternAgeMs < m_fLocalPreviewCombatObjectSampleMs)
	{
		for (auto& Instance : m_LocalPreviewCombatObjectInstances)
		{
			Instance.fChainArmedPatternMs = Instance.fChainExplosionPatternMs = -1.0;
		}

		m_fLocalPreviewCombatObjectSampleMs = -1.0;
	}

	// 판단 1. Wave에 넣을 값은 m_LocalPreviewCombatObjectInstances의 각 항목에서 가져온다.
	for (auto& Leader : m_LocalPreviewCombatObjectInstances)
	{
		const auto& Template = Leader.Template;

		if (!Template.bOwnerHitChain || Leader.iOrdinal != 0u || Leader.fChainArmedPatternMs >= 0.0)
		{
			continue;
		}

		// 판단 1-1. Wave에 넣을 값은 Template.ChainHitPatternClocks의 각 항목에서 가져온다.
		for (const uint32_t HitClockMs : Template.ChainHitPatternClocks)
		{
			if (HitClockMs <= m_fLocalPreviewCombatObjectSampleMs + 0.01 || HitClockMs > fPatternAgeMs + 0.01)
			{
				continue;
			}

			vector<LOCAL_PATTERN_COMBAT_OBJECT_INSTANCE*> Wave;
			vector<LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ> Bodies;

			// 판단 1-1-1. Wave에 넣을 값은 m_LocalPreviewCombatObjectInstances의 각 항목에서 가져온다.
			for (auto& Instance : m_LocalPreviewCombatObjectInstances)
			{
				const auto& Other = Instance.Template;
				const uint64_t SpawnMs = static_cast<uint64_t>(Other.iOwnerStageStartMs) + Other.iFirstSpawnOffsetMs;

				if (Other.strOwnerActionId == Template.strOwnerActionId &&
					Other.iTemplateOrdinal == Template.iTemplateOrdinal && HitClockMs >= SpawnMs &&
					HitClockMs < SpawnMs + Other.iLifetimeMs)
				{
					Wave.push_back(&Instance);
					Bodies.push_back({Instance.vPosition.x, Instance.vPosition.z, Other.fCoverRadiusM});
				}
			}

			float3_t Origin = m_vLocalPreviewCombatObjectBossPosition;

			if (const auto Center = m_LocalPreviewArenaCenterAnchors.find(m_strLocalPreviewPatternId);
				Center != m_LocalPreviewArenaCenterAnchors.end())
			{
				Origin = Center->second;
			}

			// 표시된 부채꼴과 동일하게 보간하거나 고정해 둔 방향으로 분류한다. 여기서
			// 현재 타깃으로 다시 조준하면 저작된 회전 정지 구간을 무시하게 된다.
			f32_t yaw = m_fLocalPreviewAimYawDegrees;

			if (m_LocalPreviewAimByActionId.empty())
			{
				yaw = m_fLocalPreviewCombatObjectBossYawDegrees;

				const auto Target = m_LocalPreviewFollowTarget.lock();

				if (m_bLocalPreviewUsesSceneTarget && !Target)
				{
					continue;
				}

				(void)Try_ReadLocalPreviewTargetYaw(Target, Origin, yaw);
			}

			const f32_t radians = XMConvertToRadians(yaw);
			LostArk::Shared::CombatObjectHitChain::CONE_HIT Cone;
			Cone.fOriginX =
				Origin.x + sin(radians) * Template.fChainForwardOffsetM + cos(radians) * Template.fChainRightOffsetM;
			Cone.fOriginZ =
				Origin.z + cos(radians) * Template.fChainForwardOffsetM - sin(radians) * Template.fChainRightOffsetM;
			Cone.fForwardX = sin(XMConvertToRadians(yaw + Template.fChainYawOffsetDegrees));
			Cone.fForwardZ = cos(XMConvertToRadians(yaw + Template.fChainYawOffsetDegrees));
			Cone.fLength = Template.fChainConeLength;
			Cone.fAngleDegrees = Template.fChainConeAngleDegrees;
			vector<uint32_t> Delays;

			if (!LostArk::Shared::CombatObjectHitChain::Resolve_ConeDelays(
					Cone,
					Bodies,
					Template.iChainDelayMs,
					Delays))
			{
				continue;
			}

			for (size_t i = 0u; i < Wave.size(); ++i)
			{
				Wave[i]->fChainArmedPatternMs = static_cast<double>(HitClockMs) + Delays[i];
				Wave[i]->fChainExplosionPatternMs =
					Wave[i]->fChainArmedPatternMs + Wave[i]->Template.Hits.front().iAtMs;
			}

			break;
		}
	}

	m_fLocalPreviewCombatObjectSampleMs = fPatternAgeMs;
}

NS_END
