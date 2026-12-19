#include "MapEffectPlayer.h"
#include "Client_StdDefines.h"
#include "ActionPresentationTimeline.h"
#include "ClientReplication.h"
#include "DeployPropObject.h"
#include "DeployPropRuntime.h"
#include "Loading_EffectCatalog.h"
#include "EncounterPatternReference.h"
#include "GameInstance.h"
#include "Loading_MapCatalog.h"
#include "WorldDestructionProjectionDocument.h"

using namespace DirectX;
using namespace Engine;

static constexpr f32_t TIMELINE_EPSILON_SECONDS = 0.001f;
static CMapEffectPlayer* g_pMapEffectAuthoringTarget = nullptr;

// 호출 위치 · CMapEffectPlayer::Validate_AndStageSurfacePackets (반환값을 placement에 저장)
// placements에서 runtimePlacementId 값이 placementId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static const DEPLOY_PROP_PLACEMENT* Find_DeployPlacement(const CDeployPropCatalog& catalog, const uint64_t placementId)
{
	const auto& placements = catalog.Get_Placements();
	const auto found = std::find_if(
		placements.begin(),
		placements.end(),
		[placementId](const DEPLOY_PROP_PLACEMENT& placement)
		{
			return placement.runtimePlacementId == placementId;
		});

	return placements.end() == found ? nullptr : &*found;
}

// 호출 위치 · CMapEffectPlayer::Validate_WorldEffects (반환값을 stage에 저장)
// pattern가 null인 경우 nullptr를 반환한다. 입력 patternId를 encounter.Find_Pattern에 전달한다. encounter가 해당 처리를 맡는다.
static const ENCOUNTER_STAGE_REFERENCE* Find_EncounterStage(
	const CEncounterPatternReference& encounter,
	const string& patternId,
	const string& stageId,
	uint32_t* outStageIndex = nullptr)
{
	const ENCOUNTER_PATTERN_REFERENCE* pattern = encounter.Find_Pattern(patternId);

	// 판단 1. pattern의 멤버 stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pattern)
	{
		return nullptr;
	}

	// 판단 2. 조건을 만족한 시점의 반환값은 &pattern->stages[index]이다. 끝까지 순회한 뒤의 반환값은 nullptr이다.
	for (uint32_t index = 0u; index < pattern->stages.size(); ++index)
	{
		if (pattern->stages[index].stageId == stageId)
		{
			if (nullptr != outStageIndex)
			{
				*outStageIndex = index;
			}

			return &pattern->stages[index];
		}
	}

	return nullptr;
}

NS_BEGIN(Client)
CMapEffectPlayer::~CMapEffectPlayer()
{
	Clear();
}

// 직접 호출 · CMapEffectPlayer::Request_PublishedReload
// areaId 값을 m_AreaId에 기록한다. 입력 levelIndex와 &deployRuntime, &destructionProjection를 Commit_StagedDocument에 전달한다.
bool_t CMapEffectPlayer::Load_Area(
	const uint32_t levelIndex,
	const string& areaId,
	CDeployPropRuntime& deployRuntime,
	const CWorldDestructionProjectionDocument& destructionProjection,
	const CEncounterPatternReference& encounterReference,
	string& outStatus)
{
	outStatus.clear();

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (levelIndex >= ETOUI(LEVEL::END) || areaId.empty() || !deployRuntime.Is_Loaded() ||
		!destructionProjection.Is_Ready() || !encounterReference.Is_Ready() ||
		deployRuntime.Get_Catalog().Get_AreaId() != areaId || destructionProjection.Get_AreaId() != areaId)
	{
		outStatus = "Map Effect runtime dependencies are incomplete or belong to another Area.";
		m_Status = outStatus;
		return false;
	}

	CMapEffectDocument stagedDocument;
	const std::filesystem::path runtimePath = CMapAssetCatalog::Get_MapDataRoot() / (areaId + ".mapeffects.json");

	if (!stagedDocument.Load_Product(runtimePath, areaId, outStatus))
	{
		m_Status = outStatus;
		return false;
	}

	if (!Commit_StagedDocument(
			levelIndex,
			std::move(stagedDocument),
			&deployRuntime,
			&destructionProjection,
			&encounterReference,
			outStatus))
	{
		return false;
	}

	m_AreaId = areaId;
	m_pDeployRuntime = &deployRuntime;
	m_pDestructionProjection = &destructionProjection;
	m_pEncounterReference = &encounterReference;
	g_pMapEffectAuthoringTarget = this;
	m_Status = "Loaded published Area Map Effect presentation: " + areaId;
	outStatus = m_Status;

	return true;
}

// 직접 호출 · CMapEffectPlayer::Request_PublishedReload
// areaId 값을 m_AreaId에 기록한다. 입력 levelIndex와 nullptr, outStatus를 Commit_StagedDocument에 전달한다.
bool_t CMapEffectPlayer::Load_AmbientArea(const uint32_t levelIndex, const string& areaId, string& outStatus)
{
	// 판단 1. m_AreaId 갱신에 필요한 levelIndex의 조건을 먼저 확인한다. levelIndex >= ETOUI(LEVEL::END) || areaId.empty()인
	// 경우에는 false를 반환한다.
	if (levelIndex >= ETOUI(LEVEL::END) || areaId.empty())
	{
		outStatus = "Ambient Map Effect Area/level is invalid.";
		return false;
	}

	CMapEffectDocument stagedDocument;

	// 판단 2. m_AreaId 갱신은 Load_Product 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!stagedDocument
			 .Load_Product(CMapAssetCatalog::Get_MapDataRoot() / (areaId + ".mapeffects.json"), areaId, outStatus) ||
		!Commit_StagedDocument(levelIndex, std::move(stagedDocument), nullptr, nullptr, nullptr, outStatus))
	{
		m_Status = outStatus;
		return false;
	}

	m_AreaId = areaId;
	m_pDeployRuntime = nullptr;
	m_pDestructionProjection = nullptr;
	m_pEncounterReference = nullptr;
	g_pMapEffectAuthoringTarget = this;

	return true;
}

// 직접 호출 · CLevel_Bern::Update_MapPresentation(Level_Bern.cpp)
// 입력 timeDelta를 Update_ServerPresentation에 전달한다.
void CMapEffectPlayer::Update_LevelPresentation(const f32_t timeDelta)
{
	Update_ServerPresentation(VALTAN_PRESENTATION_STATE{}, timeDelta);
}

// 직접 호출 · CLevel_ValtanArena::Update_CinematicCamera(Level_ValtanArena.cpp)
// m_iPickupServerTick 값이 serverTick와 같은 경우 이 단계에서 반환한다. serverTick 값을 m_iPickupServerTick에 기록한다.
void CMapEffectPlayer::Set_ServerPickups(
	const vector<LostArk::Shared::WORLD_PICKUP_SNAPSHOT>& pickups, const uint32_t serverTick)
{
	if (m_iPickupServerTick == serverTick)
	{
		return;
	}

	m_ServerPickups = serverTick == 0u ? vector<LostArk::Shared::WORLD_PICKUP_SNAPSHOT>{} : pickups;
	m_iPickupServerTick = serverTick;
}

// 호출 위치 · CMapEffectPlayer::Update_LevelPresentation
// 서버의 현재 보스 패턴·조건·습득물 등에 맞는 월드 이펙트를 찾아 표시 거리 안에서 유지하고 더 이상 해당하지 않는 활성 연출은 회수한다.
void CMapEffectPlayer::Update_ServerPresentation(const VALTAN_PRESENTATION_STATE& boss, const f32_t timeDelta)
{
	if (!m_isLoaded || m_iLevelIndex >= ETOUI(LEVEL::END))
	{
		return;
	}

	const ENCOUNTER_PATTERN_REFERENCE* activePattern = boss.isValid && nullptr != m_pEncounterReference
														   ? m_pEncounterReference->Find_Pattern(boss.strPatternId)
														   : nullptr;
	const ENCOUNTER_STAGE_REFERENCE* activeStage =
		(nullptr != activePattern && boss.iPatternStageIndex < activePattern->stages.size())
			? &activePattern->stages[boss.iPatternStageIndex]
			: nullptr;

	/* Existing occurrences consume their immutable spawn revision first. */
	for (size_t index = m_ActiveWorldEffects.size(); index-- > 0u;)
	{
		ACTIVE_WORLD_EFFECT& active = m_ActiveWorldEffects[index];

		if (MAP_EFFECT_ACTIVATION_POLICY::SERVER_PICKUP == active.Presentation.activationPolicy)
		{
			const auto* pickup = Find_ServerPickup(active.Presentation.placementId);

			if (pickup && pickup->eState == LostArk::Shared::WORLD_PICKUP_STATE::WALL &&
				active.iPatternSequence != pickup->iStateStartTick)
			{
				Stop_WorldEffect(index);
				m_ActiveWorldEffects.erase(m_ActiveWorldEffects.begin() + index);
				continue;
			}
		}

		if (!Is_WithinDrawDistance(active.Presentation))
		{
			m_LevelActiveSpawnAttemptedPlacements.erase(active.Presentation.placementId);
			Stop_WorldEffect(index);
			m_ActiveWorldEffects.erase(m_ActiveWorldEffects.begin() + index);
			continue;
		}

		f32_t sampleSeconds = 0.f;
		uint32_t occurrenceSequence = 0u;
		uint32_t sampleStartTick = 0u;
		const bool_t shouldPresent = Resolve_WorldSample(
			active.Presentation,
			&active,
			boss,
			activeStage,
			timeDelta,
			sampleSeconds,
			occurrenceSequence,
			sampleStartTick);

		// 판단 1. sampleSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!shouldPresent || !std::isfinite(sampleSeconds) || sampleSeconds < 0.f || active.fDurationSeconds <= 0.f)
		{
			Stop_WorldEffect(index);
			m_ActiveWorldEffects.erase(m_ActiveWorldEffects.begin() + index);
			continue;
		}

		if (MAP_EFFECT_ACTIVATION_POLICY::LEVEL_ACTIVE == active.Presentation.activationPolicy)
		{
			if (MAP_EFFECT_PLAYBACK_POLICY::LOCAL_LOOP == active.Presentation.playbackPolicy)
			{
				sampleSeconds = std::fmod(sampleSeconds, active.fDurationSeconds);
			}
		}
		else if (
			MAP_EFFECT_ACTIVATION_POLICY::SERVER_PATTERN_WINDOW == active.Presentation.activationPolicy &&
			(active.iPatternSequence != occurrenceSequence ||
			 sampleSeconds > active.fDurationSeconds + TIMELINE_EPSILON_SECONDS))
		{
			Stop_WorldEffect(index);
			m_ActiveWorldEffects.erase(m_ActiveWorldEffects.begin() + index);
			continue;
		}

		const float4x4_t root = Build_WorldRoot(active.Presentation);

		if (!CEffectPresentationService::Update_WorldRoot(active.Handle, root) ||
			((MAP_EFFECT_PLAYBACK_POLICY::LOCAL_LOOP == active.Presentation.playbackPolicy ||
			  MAP_EFFECT_PLAYBACK_POLICY::SERVER_CLOCK_SAMPLE == active.Presentation.playbackPolicy) &&
			 !CEffectPresentationService::Seek_WorldRoot(active.Handle, sampleSeconds)))
		{
			const bool_t completedSourceOnce =
				MAP_EFFECT_PLAYBACK_POLICY::SOURCE_ONCE == active.Presentation.playbackPolicy &&
				sampleSeconds + TIMELINE_EPSILON_SECONDS >= active.fDurationSeconds;

			Stop_WorldEffect(index);
			m_ActiveWorldEffects.erase(m_ActiveWorldEffects.begin() + index);

			if (!completedSourceOnce)
			{
				m_Status =
					"Map Effect world occurrence lost its admitted level-owned handle; the committed definition was preserved.";
			}

			continue;
		}

		active.iPatternSequence = occurrenceSequence;
		active.iActionStartTick = sampleStartTick;
		active.iLastServerTick = boss.iServerTick;
		active.fLastSampleSeconds = sampleSeconds;
	}

	/* The current document is a next-spawn definition set. */
	const auto& worlds = m_Document.Get_WorldEffects();

	for (size_t index = 0u; index < worlds.size(); ++index)
	{
		const MAP_EFFECT_WORLD_PRESENTATION& world = worlds[index];

		if (!Is_WithinDrawDistance(world))
		{
			m_LevelActiveSpawnAttemptedPlacements.erase(world.placementId);
			continue;
		}

		// 판단 2. m_ActiveWorldEffects의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (std::any_of(
				m_ActiveWorldEffects.begin(),
				m_ActiveWorldEffects.end(),
				[&world](const ACTIVE_WORLD_EFFECT& active)
				{
					return active.Presentation.placementId == world.placementId;
				}))
		{
			continue;
		}

		// 판단 3. index를 m_WorldEffectDurations의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (index >= m_WorldEffectDurations.size() || m_WorldEffectDurations[index] <= 0.f)
		{
			continue;
		}

		f32_t sampleSeconds = 0.f;
		uint32_t occurrenceSequence = 0u;
		uint32_t sampleStartTick = 0u;

		if (!Resolve_WorldSample(
				world,
				nullptr,
				boss,
				activeStage,
				timeDelta,
				sampleSeconds,
				occurrenceSequence,
				sampleStartTick) ||
			!std::isfinite(sampleSeconds) || sampleSeconds < 0.f ||
			sampleSeconds > m_WorldEffectDurations[index] + TIMELINE_EPSILON_SECONDS)
		{
			continue;
		}

		if (MAP_EFFECT_ACTIVATION_POLICY::LEVEL_ACTIVE == world.activationPolicy)
		{
			// 판단 4. m_LevelActiveSpawnAttemptedPlacements의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을
			// 검사한다.
			if (!m_LevelActiveSpawnAttemptedPlacements.insert(world.placementId).second)
			{
				continue;
			}
		}
		else
		{
			const auto previousAttempt = m_LastAttemptedServerSequenceByPlacement.find(world.placementId);

			if (previousAttempt != m_LastAttemptedServerSequenceByPlacement.end() &&
				previousAttempt->second == occurrenceSequence)
			{
				continue;
			}

			m_LastAttemptedServerSequenceByPlacement.insert_or_assign(world.placementId, occurrenceSequence);
		}

		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC spawn;
		spawn.iLevelIndex = m_iLevelIndex;
		spawn.strPlacementId = world.placementId;
		spawn.strEffectAssetId = world.effectAssetId;
		spawn.RootWorld = Build_WorldRoot(world);
		spawn.iSpawnTick = sampleStartTick;
		spawn.fInitialSampleTimeSeconds = sampleSeconds;
		spawn.bOwnerSustainedSourceLoops = MAP_EFFECT_PLAYBACK_POLICY::SOURCE_LOOP == world.playbackPolicy;
		spawn.bAllowOffscreenPause =
			spawn.bOwnerSustainedSourceLoops && MAP_EFFECT_ACTIVATION_POLICY::LEVEL_ACTIVE == world.activationPolicy;
		spawn.bExternallySampled =
			!spawn.bOwnerSustainedSourceLoops && MAP_EFFECT_PLAYBACK_POLICY::SOURCE_ONCE != world.playbackPolicy;
		EFFECT_WORLD_ROOT_HANDLE handle;
		string status;

		if (!CEffectPresentationService::Spawn_LevelPlacement(spawn, handle, status))
		{
			m_Status = "Map Effect world spawn rejected; previous committed document/occurrences remain: " + status;
			continue;
		}

		ACTIVE_WORLD_EFFECT active;
		active.Presentation = world;
		active.Handle = handle;
		active.fDurationSeconds = m_WorldEffectDurations[index];
		active.iPatternSequence = occurrenceSequence;
		active.iActionStartTick = sampleStartTick;
		active.iLastServerTick = boss.iServerTick;
		active.fLastSampleSeconds = sampleSeconds;
		m_ActiveWorldEffects.push_back(std::move(active));
	}
}

// m_ActiveWorldEffects, m_ServerPickups, m_WorldEffectDurations를 비우고 m_isLoaded 값을 false로 되돌린다.
void CMapEffectPlayer::Clear()
{
	if (g_pMapEffectAuthoringTarget == this)
	{
		g_pMapEffectAuthoringTarget = nullptr;
	}

	Restore_CurrentSurfaceBaselines();

	for (size_t index = 0u; index < m_ActiveWorldEffects.size(); ++index)
	{
		Stop_WorldEffect(index);
	}

	m_ActiveWorldEffects.clear();
	m_ServerPickups.clear();
	m_iPickupServerTick = 0u;
	m_WorldEffectDurations.clear();
	m_SurfaceEmissiveBaselines.clear();
	m_LastAttemptedServerSequenceByPlacement.clear();
	m_LevelActiveSpawnAttemptedPlacements.clear();
	m_Document.Clear();
	m_AreaId.clear();
	m_pDeployRuntime = nullptr;
	m_pDestructionProjection = nullptr;
	m_pEncounterReference = nullptr;
	m_iLevelIndex = ETOUI(LEVEL::END);
	m_isLoaded = false;
	m_Status = "Map Effect presentation not loaded";
}

// 호출 위치 · CEffect_Tool::Try_ApplyValtanAreaStaticEffectDraft(Effect_Tool_ValtanWorld.cpp)
// stagedDocument.Get_AreaId() 값이 target->m_AreaId와 다른 경우 false를 반환한다. 입력 levelIndex와 stagedDocument, outStatus를 target->Commit_StagedDocument에 전달한다.
bool_t CMapEffectPlayer::Request_DebugApply(
	const uint32_t levelIndex, const CMapEffectDocument& stagedDocument, string& outStatus)
{
	outStatus.clear();
	CMapEffectPlayer* target = g_pMapEffectAuthoringTarget;

	// 판단 1. target의 멤버 m_AreaId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == target || !target->m_isLoaded || target->m_iLevelIndex != levelIndex)
	{
		outStatus = "No matching live Area Map Effect runtime is registered; enter its Area first";
		return false;
	}

	if (stagedDocument.Get_AreaId() != target->m_AreaId)
	{
		outStatus = "Map Effect authoring draft belongs to another Area";
		return false;
	}

	if (!target->Commit_StagedDocument(
			levelIndex,
			stagedDocument,
			target->m_pDeployRuntime,
			target->m_pDestructionProjection,
			target->m_pEncounterReference,
			outStatus))
	{
		return false;
	}

	target->m_Status = "Applied Effect Tool Map Effect draft to live Area: " + target->m_AreaId;
	outStatus = target->m_Status;

	return true;
}

// 호출 위치 · CEffect_Tool::Try_SavePublishValtanAreaStaticEffects(Effect_Tool_ValtanWorld.cpp)
// levelIndex, areaId, outStatus를 target->Load_Area에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CMapEffectPlayer::Request_PublishedReload(const uint32_t levelIndex, string& outStatus)
{
	outStatus.clear();
	CMapEffectPlayer* target = g_pMapEffectAuthoringTarget;

	// 판단 1. target의 멤버 m_AreaId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == target || !target->m_isLoaded || target->m_iLevelIndex != levelIndex || target->m_AreaId.empty())
	{
		outStatus = "No matching live Area Map Effect runtime is registered; enter its Area first";
		return false;
	}

	const string areaId = target->m_AreaId;

	if (nullptr == target->m_pDeployRuntime)
	{
		return target->Load_AmbientArea(levelIndex, areaId, outStatus);
	}

	return target->Load_Area(
		levelIndex,
		areaId,
		*target->m_pDeployRuntime,
		*target->m_pDestructionProjection,
		*target->m_pEncounterReference,
		outStatus);
}

// previousBaselines 값을 인자 outBaselines에 기록한다. owner.placementId 항목을 outPackets 끝에 추가해 수집한 순서를 보존한다.
bool_t CMapEffectPlayer::Validate_AndStageSurfacePackets(
	const CMapEffectDocument& stagedDocument,
	CDeployPropRuntime& deployRuntime,
	const CWorldDestructionProjectionDocument& destructionProjection,
	const unordered_map<uint64_t, SURFACE_EMISSIVE_BASELINE>& previousBaselines,
	vector<pair<uint64_t, DEPLOY_SURFACE_PRESENTATION_PACKET>>& outPackets,
	unordered_map<uint64_t, SURFACE_EMISSIVE_BASELINE>& outBaselines,
	string& outStatus) const
{
	outPackets.clear();
	outBaselines = previousBaselines;
	unordered_set<uint64_t> seenPlacements;
	unordered_set<uint64_t> previousPlacements;

	for (const MAP_EFFECT_SURFACE_PRESENTATION& surface : m_Document.Get_Surfaces())
	{
		for (const MAP_EFFECT_SURFACE_OWNER& owner : surface.owners)
		{
			previousPlacements.insert(owner.placementId);
		}
	}

	for (const MAP_EFFECT_SURFACE_PRESENTATION& surface : stagedDocument.Get_Surfaces())
	{
		for (const MAP_EFFECT_SURFACE_OWNER& owner : surface.owners)
		{
			if (surface.visibleStates.size() != 1u || surface.visibleStates.front() != "INTACT")
			{
				outStatus = "Deploy surface presentation currently supports the exact INTACT visibility gate only.";
				return false;
			}

			// 판단 1. seenPlacements의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!seenPlacements.insert(owner.placementId).second)
			{
				outStatus = "Map Effect surface owner is assigned more than once: " + std::to_string(owner.placementId);
				return false;
			}

			const DEPLOY_PROP_PLACEMENT* placement =
				Find_DeployPlacement(deployRuntime.Get_Catalog(), owner.placementId);
			const WORLD_DESTRUCTION_PROJECTION_GROUP* group = destructionProjection.Find_Group(owner.groupId);

			// 판단 2. placement의 멤버 assetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == placement || nullptr == group ||
				std::find(group->MemberPlacementIds.begin(), group->MemberPlacementIds.end(), owner.placementId) ==
					group->MemberPlacementIds.end())
			{
				outStatus = "Map Effect surface owner does not join the published Deploy/destruction placement: " +
							owner.groupId + "/" + std::to_string(owner.placementId);
				return false;
			}

			const DEPLOY_PROP_ASSET_ENTRY* asset = deployRuntime.Get_Catalog().Find(placement->assetId);

			if (nullptr == asset || DEPLOY_PROP_MODEL_KIND::STATIC != asset->kind || !asset->deferredEmissiveOverlay ||
				!placement->destructible || 1u != surface.materialIndex)
			{
				outStatus =
					"Map Effect surface owner is not a destructible static deferred-emissive material-1 Deploy asset: " +
					std::to_string(owner.placementId);
				return false;
			}

			DEPLOY_SURFACE_PRESENTATION_PACKET packet;

			if (!deployRuntime.Get_SurfacePresentation(owner.placementId, packet))
			{
				outStatus = "Map Effect surface owner has no live Deploy object: " + std::to_string(owner.placementId);
				return false;
			}

			if (!outBaselines.contains(owner.placementId))
			{
				outBaselines.emplace(
					owner.placementId,
					SURFACE_EMISSIVE_BASELINE{
						packet.fEmissiveIntensity,
						packet.vEmissiveColor,
						packet.fEmissiveMaskPower});
			}

			packet.fEmissiveIntensity = surface.emissiveIntensity;
			packet.vEmissiveColor = surface.emissiveColor;
			packet.fEmissiveMaskPower = surface.maskPower;
			outPackets.emplace_back(owner.placementId, packet);
		}
	}

	/* Full replacement is old U new.  Removed owners recover only the Area
	   emissive lane; destruction's transition/root/opacity lane is sampled from
	   the current live packet and survives the replacement. */
	// 판단 3. outPackets에 넣을 값은 previousPlacements의 각 항목에서 가져온다.
	for (const uint64_t placementId : previousPlacements)
	{
		if (seenPlacements.contains(placementId))
		{
			continue;
		}

		const auto baseline = outBaselines.find(placementId);
		DEPLOY_SURFACE_PRESENTATION_PACKET packet;

		// 판단 3-1. outBaselines의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (baseline == outBaselines.end() || !deployRuntime.Get_SurfacePresentation(placementId, packet))
		{
			outStatus =
				"Map Effect removed surface owner has no captured/live baseline: " + std::to_string(placementId);
			return false;
		}

		packet.fEmissiveIntensity = baseline->second.fEmissiveIntensity;
		packet.vEmissiveColor = baseline->second.vEmissiveColor;
		packet.fEmissiveMaskPower = baseline->second.fEmissiveMaskPower;
		outPackets.emplace_back(placementId, packet);
	}

	return true;
}

// durationSeconds 항목을 outDurations 끝에 추가해 수집한 순서를 보존한다.
bool_t CMapEffectPlayer::Validate_WorldEffects(
	const CMapEffectDocument& stagedDocument,
	const CEncounterPatternReference* encounterReference,
	vector<f32_t>& outDurations,
	string& outStatus)
{
	outDurations.clear();
	outDurations.reserve(stagedDocument.Get_WorldEffects().size());

	for (const MAP_EFFECT_WORLD_PRESENTATION& world : stagedDocument.Get_WorldEffects())
	{
		if (nullptr == CEffectCatalog::Find_Loaded(world.effectAssetId))
		{
			outStatus = "Map Effect world target is absent from the loaded Effect catalog: " + world.effectAssetId;
			return false;
		}

		f32_t durationSeconds = 0.f;

		if (!CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(world.effectAssetId, durationSeconds) ||
			durationSeconds <= 0.f)
		{
			outStatus = "Map Effect world target was not prepared during Level loading: " + world.effectAssetId;
			return false;
		}

		uint32_t requiredTimelineMs = 0u;

		if (MAP_EFFECT_ACTIVATION_POLICY::SERVER_PATTERN_WINDOW == world.activationPolicy)
		{
			if (nullptr == encounterReference ||
				MAP_EFFECT_PLAYBACK_POLICY::SERVER_CLOCK_SAMPLE != world.playbackPolicy ||
				world.activationWindows.empty())
			{
				outStatus = "Server-window Map Effect must use SERVER_CLOCK_SAMPLE.";
				return false;
			}

			for (const MAP_EFFECT_ACTIVATION_WINDOW& window : world.activationWindows)
			{
				const ENCOUNTER_STAGE_REFERENCE* stage =
					Find_EncounterStage(*encounterReference, window.patternId, window.stageId);

				// 판단 1. stage의 멤버 iDurationMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (nullptr == stage || window.effectTimelineOffsetMs != stage->iStartOffsetMs)
				{
					outStatus =
						"Map Effect activation window does not match the encounter stage clock: " + window.patternId +
						"/" + window.stageId;
					return false;
				}

				const uint64_t required = static_cast<uint64_t>(window.effectTimelineOffsetMs) + stage->iDurationMs;

				if (required > (numeric_limits<uint32_t>::max)())
				{
					outStatus = "Map Effect activation timeline overflows uint32 milliseconds.";
					return false;
				}

				requiredTimelineMs = (std::max)(requiredTimelineMs, static_cast<uint32_t>(required));
			}
		}

		if (durationSeconds + TIMELINE_EPSILON_SECONDS < static_cast<f32_t>(requiredTimelineMs) / 1000.f)
		{
			outStatus = "Map Effect authored duration does not cover its latest Server activation sample: " +
						world.effectAssetId;
			return false;
		}

		outDurations.push_back(durationSeconds);
	}

	return true;
}

// 호출 위치 · CMapEffectPlayer::Commit_StagedDocument
// worlds.size() 값이 durations.size()와 다른 경우 false를 반환한다. CEffectPresentationService::Commit_PendingWorldRootSpawns에 probeHandles를 인자로 전달한다.
bool_t CMapEffectPlayer::Probe_WorldEffectAdmissions(
	const uint32_t levelIndex,
	const CMapEffectDocument& stagedDocument,
	const vector<f32_t>& durations,
	string& outStatus) const
{
	// CMapEffectPlayer::Probe_WorldEffectAdmissions의 probes에서 Handle, Root를 함께 보관한다.
	struct STAGED_ADMISSION_PROBE final
	{
		EFFECT_WORLD_ROOT_HANDLE Handle;
		float4x4_t Root{};
		f32_t fSampleSeconds = 0.f;
		string effectAssetId;
	};

	const auto& worlds = stagedDocument.Get_WorldEffects();

	if (worlds.size() != durations.size())
	{
		outStatus = "Map Effect world admission duration set is inconsistent.";
		return false;
	}

	// 판단 1. worlds에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (worlds.empty())
	{
		outStatus.clear();
		return true;
	}

	const uint32_t probeLevelIndex = CGameInstance::Get().Get_CurrentLevelID();

	if (levelIndex >= ETOUI(LEVEL::END) || probeLevelIndex >= ETOUI(LEVEL::END) ||
		(probeLevelIndex != levelIndex && probeLevelIndex != ETOUI(LEVEL::LOADING)))
	{
		outStatus = "Map Effect admission probe requires its active Level or the loading Level.";
		return false;
	}

	// Initialize runs before Change_Level. These temporary probes belong to the
	// current loading layer and are stopped before returning; real spawns retain
	// the target levelIndex committed by Commit_StagedDocument.
	vector<STAGED_ADMISSION_PROBE> probes;
	probes.reserve(worlds.size());

	const auto stopProbes = [&probes]()
	{
		for (const STAGED_ADMISSION_PROBE& probe : probes)
		{
			CEffectPresentationService::Stop_WorldRoot(probe.Handle);
		}
	};

	for (size_t index = 0u; index < worlds.size(); ++index)
	{
		const MAP_EFFECT_WORLD_PRESENTATION& world = worlds[index];
		f32_t sampleSeconds = 0.f;

		// 판단 2. world.activationWindows에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!world.activationWindows.empty())
		{
			sampleSeconds = static_cast<f32_t>(world.activationWindows.front().effectTimelineOffsetMs) / 1000.f;
		}

		// 판단 3. sampleSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(sampleSeconds) || sampleSeconds < 0.f ||
			sampleSeconds > durations[index] + TIMELINE_EPSILON_SECONDS)
		{
			stopProbes();
			outStatus = "Map Effect world admission sample is outside the prepared duration: " + world.effectAssetId;
			return false;
		}

		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC probe;
		probe.iLevelIndex = probeLevelIndex;
		probe.strPlacementId = world.placementId + ".__map_effect_admission_probe__" + std::to_string(index);
		probe.strEffectAssetId = world.effectAssetId;
		probe.RootWorld = Build_WorldRoot(world);
		probe.iSpawnTick = 1u;
		probe.fInitialSampleTimeSeconds = sampleSeconds;
		probe.bOwnerSustainedSourceLoops = MAP_EFFECT_PLAYBACK_POLICY::SOURCE_LOOP == world.playbackPolicy;
		probe.bExternallySampled =
			!probe.bOwnerSustainedSourceLoops && MAP_EFFECT_PLAYBACK_POLICY::SOURCE_ONCE != world.playbackPolicy;
		STAGED_ADMISSION_PROBE stagedProbe;
		stagedProbe.Root = probe.RootWorld;
		stagedProbe.fSampleSeconds = sampleSeconds;
		stagedProbe.effectAssetId = world.effectAssetId;
		string spawnStatus;

		if (!CEffectPresentationService::Spawn_LevelPlacement(probe, stagedProbe.Handle, spawnStatus))
		{
			stopProbes();
			outStatus = "Map Effect world admission probe was rejected before clone: " + world.effectAssetId + ": " +
						spawnStatus;
			return false;
		}

		if (!probe.bExternallySampled)
		{
			// Distance-cullable native emitters need individual attach validation;
			// their actual active set still obeys the unchanged scene admission budget.
			CEffectPresentationService::Commit_PendingWorldRootSpawns({stagedProbe.Handle});

			const bool_t admitted = CEffectPresentationService::Update_WorldRoot(stagedProbe.Handle, stagedProbe.Root);
			const string admissionStatus = admitted ? string{} : CEffectPresentationService::Get_Status();
			CEffectPresentationService::Stop_WorldRoot(stagedProbe.Handle);

			if (!admitted)
			{
				stopProbes();
				outStatus = "Map Effect source-loop clone/attach rejected: " + world.effectAssetId +
							" [placement=" + world.placementId + "]: " + admissionStatus;
				return false;
			}

			continue;
		}

		probes.push_back(std::move(stagedProbe));
	}

	/* Commit only this complete candidate set so admission observes its aggregate
	   scene budget without pulling unrelated gameplay requests across the normal
	   post-update commit seam. */
	vector<EFFECT_WORLD_ROOT_HANDLE> probeHandles;
	probeHandles.reserve(probes.size());

	// 판단 4. probeHandles에 넣을 값은 probes의 각 항목에서 가져온다.
	for (const STAGED_ADMISSION_PROBE& probe : probes)
	{
		probeHandles.push_back(probe.Handle);
	}

	CEffectPresentationService::Commit_PendingWorldRootSpawns(probeHandles);
	bool_t allAdmitted = true;
	string rejectedAssetId;

	for (const STAGED_ADMISSION_PROBE& probe : probes)
	{
		const bool_t probeAdmitted = CEffectPresentationService::Update_WorldRoot(probe.Handle, probe.Root) &&
									 CEffectPresentationService::Seek_WorldRoot(probe.Handle, probe.fSampleSeconds);

		if (!probeAdmitted && rejectedAssetId.empty())
		{
			rejectedAssetId = probe.effectAssetId;
			allAdmitted = false;
		}
	}

	stopProbes();

	if (!allAdmitted)
	{
		outStatus =
			"Map Effect world admission probe failed during EffectObject clone/prepared attach: " + rejectedAssetId;
		return false;
	}

	outStatus.clear();

	return true;
}

// 호출 위치 · CMapEffectPlayer::Load_Area
// stagedDocument의 내용을 m_Document로 이동해 보관한다. 입력 stagedDocument와 m_SurfaceEmissiveBaselines, packets를 Validate_AndStageSurfacePackets에 전달한다.
bool_t CMapEffectPlayer::Commit_StagedDocument(
	const uint32_t levelIndex,
	CMapEffectDocument stagedDocument,
	CDeployPropRuntime* deployRuntime,
	const CWorldDestructionProjectionDocument* destructionProjection,
	const CEncounterPatternReference* encounterReference,
	string& outStatus)
{
	// 판단 1. deployRuntime의 멤버 Set_SurfacePresentations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!stagedDocument.Is_Ready() ||
		(nullptr != deployRuntime && stagedDocument.Get_AreaId() != deployRuntime->Get_Catalog().Get_AreaId()) ||
		(nullptr != destructionProjection && stagedDocument.Get_AreaId() != destructionProjection->Get_AreaId()) ||
		((nullptr == deployRuntime || nullptr == destructionProjection) &&
		 (!stagedDocument.Get_Surfaces().empty() || !m_Document.Get_Surfaces().empty())))
	{
		outStatus = "Map Effect staged document does not match the live Area";
		m_Status = outStatus;
		return false;
	}

	vector<pair<uint64_t, DEPLOY_SURFACE_PRESENTATION_PACKET>> packets;
	unordered_map<uint64_t, SURFACE_EMISSIVE_BASELINE> stagedBaselines;
	vector<f32_t> stagedDurations;

	if ((nullptr != deployRuntime && nullptr != destructionProjection &&
		 !Validate_AndStageSurfacePackets(
			 stagedDocument,
			 *deployRuntime,
			 *destructionProjection,
			 m_SurfaceEmissiveBaselines,
			 packets,
			 stagedBaselines,
			 outStatus)) ||
		!Validate_WorldEffects(stagedDocument, encounterReference, stagedDurations, outStatus) ||
		!Probe_WorldEffectAdmissions(levelIndex, stagedDocument, stagedDurations, outStatus))
	{
		m_Status = outStatus;
		return false;
	}

	/* CDeployPropRuntime validates every target and packet before mutating the
	   first live object.  The transaction is the union of previous and staged
	   owners, so removing a row restores its captured catalog/live baseline.
	   A world-only document deliberately skips this mutation seam. */
	if (!packets.empty() && !deployRuntime->Set_SurfacePresentations(packets))
	{
		outStatus = "Map Effect surface packet transaction was rejected: " + deployRuntime->Get_Status();
		m_Status = outStatus;
		return false;
	}

	/* Active handles intentionally keep the immutable presentation/prepared
	   revision that spawned them.  The new document is consulted only after
	   that occurrence ends and a later occurrence is admitted. */
	m_Document = std::move(stagedDocument);
	m_WorldEffectDurations = std::move(stagedDurations);
	m_SurfaceEmissiveBaselines = std::move(stagedBaselines);
	m_LastAttemptedServerSequenceByPlacement.clear();
	m_LevelActiveSpawnAttemptedPlacements.clear();
	m_iLevelIndex = levelIndex;
	m_isLoaded = true;
	m_Status = "Committed staged Area Map Effect presentation: " + m_Document.Get_AreaId();
	outStatus = m_Status;

	return true;
}

// presentation.maxDrawDistanceMeters 값이 0.f 이하인 경우 true를 반환한다.
bool_t CMapEffectPlayer::Is_WithinDrawDistance(const MAP_EFFECT_WORLD_PRESENTATION& presentation) const
{
	if (presentation.maxDrawDistanceMeters <= 0.f)
	{
		return true;
	}

	const float4_t* camera = CGameInstance::Get().Get_CamPosition();

	// 판단 1. camera의 멤버 x에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == camera)
	{
		return false;
	}

	const f32_t x = camera->x - presentation.position.x;
	const f32_t y = camera->y - presentation.position.y;
	const f32_t z = camera->z - presentation.position.z;

	return x * x + y * y + z * z <= presentation.maxDrawDistanceMeters * presentation.maxDrawDistanceMeters;
}

// 회전 쿼터니언을 행렬로 변환한다. 계산 입력은 rotation이다.
float4x4_t CMapEffectPlayer::Build_WorldRoot(const MAP_EFFECT_WORLD_PRESENTATION& sourcePresentation) const
{
	MAP_EFFECT_WORLD_PRESENTATION presentation = sourcePresentation;

	if (MAP_EFFECT_ACTIVATION_POLICY::SERVER_PICKUP == presentation.activationPolicy)
	{
		if (const auto* pickup = Find_ServerPickup(presentation.placementId))
		{
			presentation.position = {pickup->fPositionX, pickup->fPositionY, pickup->fPositionZ};
		}
	}

	float4x4_t result{};
	const vector_t rotation = XMVectorSet(
		presentation.rotationQuaternion.x,
		presentation.rotationQuaternion.y,
		presentation.rotationQuaternion.z,
		presentation.rotationQuaternion.w);
	matrix_t orientation = XMMatrixRotationQuaternion(rotation);

	// 판단 1. 카메라를 향해야 하는 이펙트는 고정 배치와 다른 회전 기준을 사용한다. 방향 벡터가 유효한 경우에만 카메라 기준으로 회전한다.
	if (MAP_EFFECT_ORIENTATION_POLICY::CAMERA_FACING_WORLD == presentation.orientationPolicy)
	{
		const float4_t* camera = CGameInstance::Get().Get_CamPosition();

		if (nullptr != camera)
		{
			const vector_t position =
				XMVectorSet(presentation.position.x, presentation.position.y, presentation.position.z, 1.f);
			vector_t forward = XMVectorSubtract(XMLoadFloat4(camera), position);

			if (XMVectorGetX(XMVector3LengthSq(forward)) > 0.000001f)
			{
				forward = XMVector3Normalize(forward);
				vector_t upReference = XMVectorSet(0.f, 1.f, 0.f, 0.f);

				if (std::abs(XMVectorGetX(XMVector3Dot(forward, upReference))) > 0.98f)
				{
					upReference = XMVectorSet(0.f, 0.f, 1.f, 0.f);
				}

				const vector_t right = XMVector3Normalize(XMVector3Cross(upReference, forward));
				const vector_t up = XMVector3Cross(forward, right);
				const matrix_t facing(right, up, forward, XMVectorSet(0.f, 0.f, 0.f, 1.f));
				orientation *= facing;
			}
		}
	}

	XMStoreFloat4x4(
		&result,
		XMMatrixScaling(presentation.scale.x, presentation.scale.y, presentation.scale.z) * orientation *
			XMMatrixTranslation(presentation.position.x, presentation.position.y, presentation.position.z));

	return result;
}

// 호출 위치 · CMapEffectPlayer::Update_ServerPresentation
// presentation.activationWindows.end() 값이 found와 같은 경우 false를 반환한다. 0.f 값을 인자 outSampleSeconds에 기록한다.
bool_t CMapEffectPlayer::Resolve_WorldSample(
	const MAP_EFFECT_WORLD_PRESENTATION& presentation,
	const ACTIVE_WORLD_EFFECT* active,
	const VALTAN_PRESENTATION_STATE& boss,
	const ENCOUNTER_STAGE_REFERENCE* activeStage,
	const f32_t timeDelta,
	f32_t& outSampleSeconds,
	uint32_t& outOccurrenceSequence,
	uint32_t& outSampleStartTick) const
{
	outSampleSeconds = 0.f;
	outOccurrenceSequence = 0u;
	outSampleStartTick = 0u;

	if (MAP_EFFECT_ACTIVATION_POLICY::SERVER_PICKUP == presentation.activationPolicy)
	{
		const auto* pickup = Find_ServerPickup(presentation.placementId);

		// 판단 1. pickup->fPositionX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (nullptr == pickup || !std::isfinite(pickup->fPositionX) || !std::isfinite(pickup->fPositionY) ||
			!std::isfinite(pickup->fPositionZ) || pickup->eState >= LostArk::Shared::WORLD_PICKUP_STATE::COLLECTED)
		{
			return false;
		}

		outSampleSeconds =
			nullptr == active
				? 0.f
				: active->fLastSampleSeconds + (std::isfinite(timeDelta) ? (std::clamp)(timeDelta, 0.f, 0.1f) : 0.f);
		outOccurrenceSequence = pickup->iStateStartTick;
		outSampleStartTick = pickup->iStateStartTick;
		return true;
	}

	if (MAP_EFFECT_ACTIVATION_POLICY::LEVEL_ACTIVE == presentation.activationPolicy)
	{
		const f32_t delta = std::isfinite(timeDelta) ? (std::clamp)(timeDelta, 0.f, 0.1f) : 0.f;
		outSampleSeconds = nullptr == active ? 0.f : active->fLastSampleSeconds + delta;
		return true;
	}

	// 판단 2. activeStage의 멤버 stageId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!boss.isValid || nullptr == activeStage || 0u == boss.iActionStartTick || 0u == boss.iServerTick)
	{
		return false;
	}

	const auto found = std::find_if(
		presentation.activationWindows.begin(),
		presentation.activationWindows.end(),
		[&boss, activeStage](const MAP_EFFECT_ACTIVATION_WINDOW& window)
		{
			return window.patternId == boss.strPatternId && window.stageId == activeStage->stageId;
		});

	if (presentation.activationWindows.end() == found)
	{
		return false;
	}

	const f32_t fixedTickHz = static_cast<f32_t>(m_pEncounterReference->Get_FixedTickHz());
	f32_t actionAgeSeconds = 0.f;

	if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
			boss.iServerTick,
			boss.iActionStartTick,
			fixedTickHz,
			actionAgeSeconds) ||
		actionAgeSeconds > static_cast<f32_t>(activeStage->iDurationMs) / 1000.f + TIMELINE_EPSILON_SECONDS)
	{
		return false;
	}

	const f32_t authoritativeSample = static_cast<f32_t>(found->effectTimelineOffsetMs) / 1000.f + actionAgeSeconds;
	outSampleSeconds = authoritativeSample;
	outOccurrenceSequence = boss.iPatternSequence;
	outSampleStartTick = boss.iActionStartTick;

	/* A render frame can repeat the latest Server snapshot.  Advance locally by
	   at most one fixed tick, then correct to the next authoritative sample.
	   actionStartTick may change at every stage without replacing the handle. */
	if (nullptr != active && active->iPatternSequence == boss.iPatternSequence &&
		active->iActionStartTick == boss.iActionStartTick && active->iLastServerTick == boss.iServerTick &&
		fixedTickHz > 0.f)
	{
		const f32_t tickSeconds = 1.f / fixedTickHz;
		const f32_t delta = std::isfinite(timeDelta) ? (std::clamp)(timeDelta, 0.f, tickSeconds) : 0.f;
		outSampleSeconds = (std::min)(authoritativeSample + tickSeconds,
									  (std::max)(authoritativeSample, active->fLastSampleSeconds + delta));
	}

	return true;
}

// 호출 위치 · CMapEffectPlayer::Build_WorldRoot
// m_ServerPickups에서 strPlacementId 값이 placementId와 일치하는 항목을 찾는다.
const LostArk::Shared::WORLD_PICKUP_SNAPSHOT* CMapEffectPlayer::Find_ServerPickup(const string& placementId) const
{
	// 판단 1. 검색 결과가 없으면 nullptr를 반환한다.
	if (0u == m_iPickupServerTick)
	{
		return nullptr;
	}

	const auto found = std::find_if(
		m_ServerPickups.begin(),
		m_ServerPickups.end(),
		[&placementId](const auto& pickup)
		{
			return pickup.strPlacementId == placementId;
		});

	return found == m_ServerPickups.end() ? nullptr : &*found;
}

// 호출 위치 · CMapEffectPlayer::Update_ServerPresentation
// m_ActiveWorldEffects[index]를 {}로 되돌린다.
void CMapEffectPlayer::Stop_WorldEffect(const size_t index)
{
	// 판단 1. index를 m_ActiveWorldEffects의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (index >= m_ActiveWorldEffects.size())
	{
		return;
	}

	if (m_ActiveWorldEffects[index].Handle.Is_Valid())
	{
		CEffectPresentationService::Stop_WorldRoot(m_ActiveWorldEffects[index].Handle);
	}

	m_ActiveWorldEffects[index] = {};
}

// m_pDeployRuntime가 null인 경우 또는 m_pDeployRuntime가 로드되지 않은 경우 이 단계에서 반환한다. m_pDeployRuntime->Set_SurfacePresentations에 updates를 인자로 전달한다.
void CMapEffectPlayer::Restore_CurrentSurfaceBaselines()
{
	if (nullptr == m_pDeployRuntime || !m_pDeployRuntime->Is_Loaded())
	{
		return;
	}

	vector<CDeployPropRuntime::DEPLOY_SURFACE_PRESENTATION_UPDATE> updates;
	unordered_set<uint64_t> seen;

	// 판단 1. updates에 넣을 값은 m_Document.Get_Surfaces()의 각 항목에서 가져온다.
	for (const MAP_EFFECT_SURFACE_PRESENTATION& surface : m_Document.Get_Surfaces())
	{
		// 판단 1-1. updates에 넣을 값은 surface.owners의 각 항목에서 가져온다.
		for (const MAP_EFFECT_SURFACE_OWNER& owner : surface.owners)
		{
			// 판단 1-1-1. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (!seen.insert(owner.placementId).second)
			{
				continue;
			}

			const auto baseline = m_SurfaceEmissiveBaselines.find(owner.placementId);
			DEPLOY_SURFACE_PRESENTATION_PACKET packet;

			// 판단 1-1-2. m_SurfaceEmissiveBaselines의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (baseline == m_SurfaceEmissiveBaselines.end() ||
				!m_pDeployRuntime->Get_SurfacePresentation(owner.placementId, packet))
			{
				continue;
			}

			packet.fEmissiveIntensity = baseline->second.fEmissiveIntensity;
			packet.vEmissiveColor = baseline->second.vEmissiveColor;
			packet.fEmissiveMaskPower = baseline->second.fEmissiveMaskPower;
			updates.emplace_back(owner.placementId, packet);
		}
	}

	if (!updates.empty() && !m_pDeployRuntime->Set_SurfacePresentations(updates))
	{
		OutputDebugStringA(("[Client][MapEffect] surface baseline restore failed during clear: " +
							m_pDeployRuntime->Get_Status() + "\n")
							   .c_str());
	}
}

NS_END
