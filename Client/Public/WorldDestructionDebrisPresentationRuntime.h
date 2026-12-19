#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Engine)
class CRigidBody;
NS_END

NS_BEGIN(Client)

class CDeployPropObject;
class CDeployPropRuntime;
class CWorldDestructionDebrisPresentationDocument;
class CWorldDestructionProjectionDocument;

/* Half-angle of the cone the twelve pieces are thrown into. A slab coming
   apart keeps its pieces travelling roughly one way, so the wall default is
   narrow. A prop that bursts asks for the whole hemisphere instead. */
inline constexpr f32_t WALL_DEBRIS_SPREAD_DEGREES = 28.f;
inline constexpr f32_t BURST_DEBRIS_SPREAD_DEGREES = 180.f;

// Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation에서 direction·gravityScale 필드에 값을 기록한다.
// WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Stage_Emitter에서 gravityScale·lifetimeSeconds 값을 읽는다.
struct WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE final
{
	uint64_t sourceRuntimePlacementId = 0u;
	vector<uint64_t> suppressionAliasPlacementIds;
	float3_t spawnOffset{};
	float3_t direction{};
	f32_t speedMetersPerSecond = 0.f;
	f32_t gravityScale = 1.f;
	f32_t lifetimeSeconds = 0.f;
	f32_t spreadDegrees = WALL_DEBRIS_SPREAD_DEGREES;
	/* Ground-removal groups keep their exact Deploy source visible through the
	   short BREAKING interval while this same product seam owns the debris.
	   Walls preserve the historical immediate suppression. */
	bool_t suppressSource = true;
};

// WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Evaluate_GroundTransition에서 emissiveMultiplier·normalizedTime 필드에 값을 기록한다.
// WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Update_SourceTransitions에서 emissiveMultiplier·opacity 값을 읽는다.
struct WORLD_DESTRUCTION_SOURCE_TRANSITION_SAMPLE final
{
	f32_t normalizedTime = 0.f;
	float3_t rootOffset{};
	float4_t rootRotationOffset = float4_t(0.f, 0.f, 0.f, 1.f);
	f32_t opacity = 1.f;
	f32_t emissiveMultiplier = 1.f;
};

/* One transient cue accompanies an authoritative INTACT -> BREAKING edge.
   It is deliberately insufficient to mutate gameplay or persistent map state. */
// Level_ValtanArena.cpp의 CLevel_ValtanArena::Apply_EncounterPropPresentation에서 eventSequence·groupId 필드에 값을 기록한다.
// WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Stage_Emitter에서 eventSequence·groupId 값을 읽는다.
struct WORLD_DESTRUCTION_DEBRIS_CUE final
{
	string groupId;
	uint64_t eventSequence = 0u;
	uint64_t randomSeed = 0u;
	vector<WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE> emitters;
};

class CWorldDestructionDebrisPresentationRuntime final
{
public:
	static constexpr uint32_t ACTORS_PER_EMITTER = 12u;
	/* The 109 phase transition breaks the whole arena on one tick: the
	thirty outer ring slabs and every interior wall still standing. The
	budget holds one complete recipe for every wall in that batch, because
	admitting a partial recipe would visibly delete two thirds of a wall
	instead of fracturing it, and starving later walls would leave whole
	sectors vanishing with no debris at all. */
	static constexpr uint32_t OUTER_RING_EMITTERS = 30u;
	static constexpr uint32_t INTERIOR_WALL_EMITTERS = 67u;
	static constexpr uint32_t ARENA_COLLAPSE_EMITTERS = OUTER_RING_EMITTERS + INTERIOR_WALL_EMITTERS;
	static constexpr uint32_t MAX_ACTIVE_ACTORS = ARENA_COLLAPSE_EMITTERS * ACTORS_PER_EMITTER;

public:
	/* maxEmitters is the caller's fair share for this cue. A frame that drains
	   one group passes the whole remaining budget; a frame that drains the 109
	   batch divides it, so no group can spend what its peers still need. */
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CWorldDestructionDebrisPresentationRuntime& operator=(const CWorldDestructionDebrisPresentationRuntime&) = delete;
	// CWorldDestructionDebrisPresentationRuntime의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CWorldDestructionDebrisPresentationRuntime() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CWorldDestructionDebrisPresentationRuntime(const CWorldDestructionDebrisPresentationRuntime&) = delete;
	~CWorldDestructionDebrisPresentationRuntime();

	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Apply_EncounterPropPresentation
	bool_t Play_Cue(const WORLD_DESTRUCTION_DEBRIS_CUE& cue, uint32_t maxEmitters, string& outError);
	/* Pure admission seam used by contract harnesses. It validates stable IDs,
	   sorts emitters by placement ID, and selects only complete 12-piece
	   recipes within both the global budget and this cue's share. Defined here
	   because it touches no Engine state, so the frontend harness can link it
	   without pulling in the PhysX-backed runtime. */
	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Play_Cue
	// orderedIds 항목을 정렬해 후속 작업에 넘긴다.
	static bool_t Build_DeterministicAdmissionPlan(
		const WORLD_DESTRUCTION_DEBRIS_CUE& cue,
		const uint32_t activeActorCount,
		const uint32_t maxEmitters,
		vector<uint64_t>& outSourcePlacementIds,
		string& outError)
	{
		outSourcePlacementIds.clear();
		outError.clear();
		if (cue.groupId.empty() || 0u == cue.eventSequence || cue.emitters.empty() ||
			activeActorCount > MAX_ACTIVE_ACTORS || 0u != activeActorCount % ACTORS_PER_EMITTER || 0u == maxEmitters)
		{
			outError = "Destruction debris admission input is invalid";
			return false;
		}
		set<uint64_t> projectedIds;
		vector<uint64_t> orderedIds;
		orderedIds.reserve(cue.emitters.size());
		// 판단 1. orderedIds에 넣을 값은 cue.emitters의 각 항목에서 가져온다.
		for (const WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE& emitter : cue.emitters)
		{
			// 판단 1-1. projectedIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (0u == emitter.sourceRuntimePlacementId ||
				!projectedIds.emplace(emitter.sourceRuntimePlacementId).second)
			{
				outError = "Destruction debris admission has a duplicate source";
				return false;
			}
			orderedIds.push_back(emitter.sourceRuntimePlacementId);
			for (const uint64_t aliasId : emitter.suppressionAliasPlacementIds)
			{
				if (0u == aliasId || !projectedIds.emplace(aliasId).second)
				{
					outError = "Destruction debris admission has a duplicate alias";
					return false;
				}
			}
		}
		std::sort(orderedIds.begin(), orderedIds.end());
		const uint32_t emitterBudget =
			(std::min)((MAX_ACTIVE_ACTORS - activeActorCount) / ACTORS_PER_EMITTER, maxEmitters);
		const size_t selectedCount = (std::min)(orderedIds.size(), static_cast<size_t>(emitterBudget));
		outSourcePlacementIds.assign(orderedIds.begin(), orderedIds.begin() + selectedCount);
		return true;
	}
	/* A batch that fits in the remaining budget gets an unclipped share, so the
	   109 collapse fractures all thirty ring slabs even though each wall owns an
	   independent cue. Only an oversubscribed batch
	   falls back to an even split, with at least one slot each so every group
	   still shows debris. The share never depends on camera distance or frame
	   rate; the pending batch alone decides it. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation (반환값을 emitterShare에 저장)
	// 0u 값이 pendingCueCount와 같은 경우 또는 activeActorCount 값이 MAX_ACTIVE_ACTORS 이상인 경우 1u를 반환한다.
	static uint32_t Resolve_CueEmitterShare(
		const uint32_t activeActorCount, const size_t pendingCueCount, const size_t pendingEmitterCount)
	{
		if (0u == pendingCueCount || activeActorCount >= MAX_ACTIVE_ACTORS)
		{
			return 1u;
		}
		const uint32_t freeEmitters = (MAX_ACTIVE_ACTORS - activeActorCount) / ACTORS_PER_EMITTER;
		if (0u != pendingEmitterCount && pendingEmitterCount <= freeEmitters)
		{
			return static_cast<uint32_t>(pendingEmitterCount);
		}
		const uint32_t share = freeEmitters / static_cast<uint32_t>(pendingCueCount);
		return 0u == share ? 1u : share;
	}
	/* Call from the owning Level after Engine PostPhysics. dt advances only
	   presentation lifetime; PhysX itself remains on the normal engine clock. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation
	// deltaSeconds는 이번 갱신에서 경과한 시간(초)이다.
	bool_t Post_Physics_Update(f32_t deltaSeconds, string& outError);
	/* Samples only the presentation packet. Persistent state, collision,
	   navigation and DESPAWNED remain CWorldDestructionProjectionRuntime's
	   authority. The projection Server tick is the anchor; local dt advances a
	   bounded fixed-tick interpolation and can never cross commitTick. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation
	bool_t Update_SourceTransitions(
		const CWorldDestructionProjectionDocument& projection,
		const CWorldDestructionDebrisPresentationDocument& presentation,
		const vector<LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE>& groupStates,
		uint32_t serverTick,
		uint32_t fixedTickHz,
		f32_t deltaSeconds,
		string& outError);
	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Update_SourceTransitions
	static bool_t Evaluate_GroundTransition(
		const LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE& state,
		uint32_t sampleServerTick,
		uint32_t fixedTickHz,
		const WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE& emitter,
		uint64_t runtimePlacementId,
		WORLD_DESTRUCTION_SOURCE_TRANSITION_SAMPLE& outSample,
		string& outError);
	/* FULL_SYNC generation replacement keeps admitted level prototypes and the
	   Deploy runtime binding, while dropping every transient actor/overlay and
	   dedupe key from the previous generation. */
	// 대표 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Clear
	bool_t Reset_Presentation();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	void Clear();

	// 대표 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Validate_Cue
	// m_pDeployRuntime 값이 nullptr와 다른지 확인한다.
	bool_t Is_Initialized() const
	{
		return m_pDeployRuntime != nullptr;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Get_ArenaActiveState
	uint32_t Get_ActiveActorCount() const;
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_ValtanArena::Update_WorldDestructionPresentation(Level_ValtanArena.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}

private:
	// WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Release_Emitter에서 참조하는 자료형이다.
	struct FRAGMENT_RUNTIME final
	{
		uint32_t visualIndex = UINT32_MAX;
		shared_ptr<Engine::CRigidBody> body;
	};

	// WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Stage_Emitter에서 eventSequence·groupId 필드에 값을 기록한다.
	// WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Get_ActiveActorCount에서 fragments 값을 읽는다.
	struct EMITTER_RUNTIME final
	{
		string groupId;
		uint64_t eventSequence = 0u;
		uint64_t sourceRuntimePlacementId = 0u;
		f32_t elapsedSeconds = 0.f;
		f32_t lifetimeSeconds = 0.f;
		shared_ptr<CDeployPropObject> source;
		vector<shared_ptr<CDeployPropObject>> aliases;
		vector<FRAGMENT_RUNTIME> fragments;
	};

	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Initialize
	bool_t Admit_ModelPrototypes(string& outError);
	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Play_Cue
	bool_t Validate_Cue(const WORLD_DESTRUCTION_DEBRIS_CUE& cue, string& outError) const;
	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Play_Cue
	bool_t Validate_RuntimeTargets(const WORLD_DESTRUCTION_DEBRIS_CUE& cue, string& outError) const;
	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Play_Cue
	// staged의 값을 출력 참조 outEmitter로 옮긴다.
	bool_t Stage_Emitter(
		const WORLD_DESTRUCTION_DEBRIS_CUE& cue,
		const WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE& emitterCue,
		EMITTER_RUNTIME& outEmitter,
		string& outError);
	// 대표 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Clear
	void Release_Emitter(EMITTER_RUNTIME& emitter);
	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Reset_Presentation
	bool_t Reset_SourceTransitions(string& outError);

private:
	uint32_t m_LevelId = ETOUI(LEVEL::END);
	ComPtr<ID3D11Device> m_Device;
	ComPtr<ID3D11DeviceContext> m_Context;
	CDeployPropRuntime* m_pDeployRuntime = nullptr;
	vector<EMITTER_RUNTIME> m_Emitters;
	set<pair<string, uint64_t>> m_AcceptedCueKeys;
	set<uint64_t> m_SourceTransitionPlacementIds;
	uint32_t m_iTransitionServerTickAnchor = 0u;
	f32_t m_fTransitionInterpolationSeconds = 0.f;
	string m_Status = "World destruction debris is not initialized";

public:
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	bool_t Initialize(
		uint32_t levelId,
		ComPtr<ID3D11Device> device,
		ComPtr<ID3D11DeviceContext> context,
		CDeployPropRuntime& deployRuntime,
		string& outError);
};

NS_END
