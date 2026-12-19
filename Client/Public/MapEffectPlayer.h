#pragma once

#include "Client_Defines.h"
#include "DeployPropObject.h"
#include "Effect_Presentation.h"
#include "MapEffectDocument.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CDeployPropRuntime;
class CEncounterPatternReference;
class CWorldDestructionProjectionDocument;
struct ENCOUNTER_STAGE_REFERENCE;
struct VALTAN_PRESENTATION_STATE;

/* Product consumer for <AreaId>.mapeffects.json.  Surface packets are staged
   against stable Deploy/destruction owners and committed in one transaction.
   World Effects remain level-owned and are sampled from the authoritative
   boss stage clock; this class never creates a fake Character/Boss owner. */
class CMapEffectPlayer final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CMapEffectPlayer& operator=(const CMapEffectPlayer&) = delete;
	// CMapEffectPlayer의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CLevel_Bern::Initialize(Level_Bern.cpp), CLevel_CharacterSelect::Ready_Lights(Level_CharacterSelect.cpp)에서 이 형식의 소유 객체를 생성한다.
	CMapEffectPlayer() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CMapEffectPlayer(const CMapEffectPlayer&) = delete;
	~CMapEffectPlayer();

	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Ready_CinematicCamera
	bool_t Load_Area(
		uint32_t levelIndex,
		const string& areaId,
		CDeployPropRuntime& deployRuntime,
		const CWorldDestructionProjectionDocument& destructionProjection,
		const CEncounterPatternReference& encounterReference,
		string& outStatus);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize (areaId에 pEntry->pMapAreaId 전달)
	bool_t Load_AmbientArea(uint32_t levelIndex, const string& areaId, string& outStatus);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_MapPresentation
	void Update_LevelPresentation(f32_t timeDelta);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera
	void Set_ServerPickups(const vector<LostArk::Shared::WORLD_PICKUP_SNAPSHOT>& pickups, uint32_t serverTick);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera
	void Update_ServerPresentation(const VALTAN_PRESENTATION_STATE& boss, f32_t timeDelta);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::~CLevel_Bern
	void Clear();

	/* Explicit authoring boundary used by Effect Tool.  Product activation still
	   calls Load_Area and reads only the published Map data root.  These requests
	   target the one live Area runtime and preserve its current presentation if
	   candidate validation/staging fails. */
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Try_ApplyValtanAreaStaticEffectDraft
	static bool_t Request_DebugApply(uint32_t levelIndex, const CMapEffectDocument& stagedDocument, string& outStatus);
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanAreaStaticEffectSection
	static bool_t Request_PublishedReload(uint32_t levelIndex, string& outStatus);

	// 현재 m_isLoaded 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Loaded() const
	{
		return m_isLoaded;
	}
	// 소유 객체의 m_Document에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const CMapEffectDocument& Get_Document() const
	{
		return m_Document;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_Status() const
	{
		return m_Status;
	}

private:
	// MapEffectPlayer.cpp의 CMapEffectPlayer::Update_ServerPresentation에서 Handle·Presentation 필드에 값을 기록한다.
	// MapEffectPlayer.cpp의 CMapEffectPlayer::Resolve_WorldSample에서 fLastSampleSeconds 값을 읽는다.
	struct ACTIVE_WORLD_EFFECT final
	{
		/* Immutable occurrence snapshot.  A successful hot reload replaces the
		   definition used by future spawns only; an already-active handle keeps
		   sampling the presentation/revision that created it. */
		MAP_EFFECT_WORLD_PRESENTATION Presentation;
		EFFECT_WORLD_ROOT_HANDLE Handle;
		f32_t fDurationSeconds = 0.f;
		uint32_t iPatternSequence = 0u;
		uint32_t iActionStartTick = 0u;
		uint32_t iLastServerTick = 0u;
		f32_t fLastSampleSeconds = 0.f;
	};
	// MapEffectPlayer.cpp의 CMapEffectPlayer::Restore_CurrentSurfaceBaselines에서 fEmissiveIntensity·fEmissiveMaskPower 값을 읽는다.
	struct SURFACE_EMISSIVE_BASELINE final
	{
		f32_t fEmissiveIntensity = 1.f;
		float4_t vEmissiveColor = float4_t(1.f, 1.f, 1.f, 1.f);
		f32_t fEmissiveMaskPower = 1.f;
	};

	// 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Commit_StagedDocument
	bool_t Validate_AndStageSurfacePackets(
		const CMapEffectDocument& stagedDocument,
		CDeployPropRuntime& deployRuntime,
		const CWorldDestructionProjectionDocument& destructionProjection,
		const unordered_map<uint64_t, SURFACE_EMISSIVE_BASELINE>& previousBaselines,
		vector<pair<uint64_t, DEPLOY_SURFACE_PRESENTATION_PACKET>>& outPackets,
		unordered_map<uint64_t, SURFACE_EMISSIVE_BASELINE>& outBaselines,
		string& outStatus) const;
	// 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Commit_StagedDocument
	bool_t Validate_WorldEffects(
		const CMapEffectDocument& stagedDocument,
		const CEncounterPatternReference* encounterReference,
		vector<f32_t>& outDurations,
		string& outStatus);
	// 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Commit_StagedDocument
	bool_t Probe_WorldEffectAdmissions(
		uint32_t levelIndex,
		const CMapEffectDocument& stagedDocument,
		const vector<f32_t>& durations,
		string& outStatus) const;
	// 대표 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Request_DebugApply (deployRuntime에 target->m_pDeployRuntime 전달)
	bool_t Commit_StagedDocument(
		uint32_t levelIndex,
		CMapEffectDocument stagedDocument,
		CDeployPropRuntime* deployRuntime,
		const CWorldDestructionProjectionDocument* destructionProjection,
		const CEncounterPatternReference* encounterReference,
		string& outStatus);
	// 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Update_ServerPresentation
	bool_t Is_WithinDrawDistance(const MAP_EFFECT_WORLD_PRESENTATION& presentation) const;
	// 대표 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Update_ServerPresentation (반환값을 root에 저장)
	float4x4_t Build_WorldRoot(const MAP_EFFECT_WORLD_PRESENTATION& presentation) const;
	// 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Update_ServerPresentation (반환값을 shouldPresent에 저장)
	// active의 fLastSampleSeconds·iActionStartTick·iLastServerTick 값을 입력으로 사용한다.
	bool_t Resolve_WorldSample(
		const MAP_EFFECT_WORLD_PRESENTATION& presentation,
		const ACTIVE_WORLD_EFFECT* active,
		const VALTAN_PRESENTATION_STATE& boss,
		const ENCOUNTER_STAGE_REFERENCE* activeStage,
		f32_t timeDelta,
		f32_t& outSampleSeconds,
		uint32_t& outOccurrenceSequence,
		uint32_t& outSampleStartTick) const;
	// 대표 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Build_WorldRoot
	const LostArk::Shared::WORLD_PICKUP_SNAPSHOT* Find_ServerPickup(const string& placementId) const;
	// 대표 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Clear
	void Stop_WorldEffect(size_t index);
	// 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Clear
	void Restore_CurrentSurfaceBaselines();

private:
	uint32_t m_iLevelIndex = ETOUI(LEVEL::END);
	CMapEffectDocument m_Document;
	string m_AreaId;
	CDeployPropRuntime* m_pDeployRuntime = nullptr;
	const CWorldDestructionProjectionDocument* m_pDestructionProjection = nullptr;
	const CEncounterPatternReference* m_pEncounterReference = nullptr;
	vector<f32_t> m_WorldEffectDurations;
	vector<ACTIVE_WORLD_EFFECT> m_ActiveWorldEffects;
	vector<LostArk::Shared::WORLD_PICKUP_SNAPSHOT> m_ServerPickups;
	uint32_t m_iPickupServerTick = 0u;
	unordered_map<uint64_t, SURFACE_EMISSIVE_BASELINE> m_SurfaceEmissiveBaselines;
	unordered_map<string, uint32_t> m_LastAttemptedServerSequenceByPlacement;
	unordered_set<string> m_LevelActiveSpawnAttemptedPlacements;
	string m_Status = "Map Effect presentation not loaded";
	bool_t m_isLoaded = false;

};

NS_END
