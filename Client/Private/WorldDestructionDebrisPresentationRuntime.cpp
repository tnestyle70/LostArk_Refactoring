#include "WorldDestructionDebrisPresentationRuntime.h"
#include "Client_StdDefines.h"
#include "DeployPropObject.h"
#include "DeployPropRuntime.h"
#include "DestructionSimulationRuntime.h"
#include "GameInstance.h"
#include "Model.h"
#include "RigidBody.h"
#include "RuntimeAssetRoot.h"
#include "WorldDestructionDebrisPresentationDocument.h"
#include "WorldDestructionProjectionDocument.h"

static constexpr f32_t PI = 3.14159265358979323846f;
static constexpr f32_t MINIMUM_SHAPE_HALF_EXTENT = 0.01f;
static constexpr f32_t UPWARD_SPEED_METERS_PER_SECOND = 3.25f;
static constexpr f32_t MINIMUM_SPEED_SCALE = 0.8f;
static constexpr f32_t MAXIMUM_SPEED_SCALE = 1.2f;
static constexpr f32_t MINIMUM_ANGULAR_SPEED = 5.f;
static constexpr f32_t MAXIMUM_ANGULAR_SPEED = 11.f;
static constexpr uint32_t PRODUCT_DEBRIS_COLLISION_GROUP = 1u << 2u;

// 대표 호출 위치 · CWorldDestructionDebrisPresentationRuntime::Validate_Cue (value에 emitter.spawnOffset 전달)
// value.x, value.y, value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t Is_Finite(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

// 호출 위치 · CWorldDestructionDebrisPresentationRuntime::Validate_Cue (value에 emitter.direction 전달)
// Is_Finite(value) 검사를 통과하지 못한 경우 false를 반환한다.
static bool_t Is_UnitDirection(const float3_t& value)
{
	if (!Is_Finite(value))
	{
		return false;
	}

	const f32_t lengthSquared = value.x * value.x + value.y * value.y + value.z * value.z;

	return std::isfinite(lengthSquared) && lengthSquared > 0.000001f;
}

// 호출 위치 · Build_Seed (value에 cue.groupId 전달)
// 입력 바이트를 현재 해시 값과 XOR한 뒤 FNV 소수를 곱해 다음 바이트에 이어 쓸 해시 상태를 갱신한다.
static uint64_t Hash_Bytes(uint64_t seed, const string_view value)
{
	constexpr uint64_t FNV_PRIME = 1099511628211ull;

	for (const unsigned char byte : value)
	{
		seed ^= static_cast<uint64_t>(byte);
		seed *= FNV_PRIME;
	}

	return seed;
}

// 호출 위치 · CWorldDestructionDebrisPresentationRuntime::Stage_Emitter (sourcePlacementId에 emitterCue.sourceRuntimePlacementId 전달)
// 입력 바이트를 현재 해시 값과 XOR한 뒤 FNV 소수를 곱해 다음 바이트에 이어 쓸 해시 상태를 갱신한다.
static uint64_t Build_Seed(
	const Client::WORLD_DESTRUCTION_DEBRIS_CUE& cue, const uint64_t sourcePlacementId, const uint32_t pieceIndex)
{
	uint64_t seed = 14695981039346656037ull;
	seed = Hash_Bytes(seed, cue.groupId);

	const uint64_t values[] = {cue.eventSequence, cue.randomSeed, sourcePlacementId, pieceIndex};

	for (const uint64_t value : values)
	{
		for (uint32_t shift = 0u; shift < 64u; shift += 8u)
		{
			seed ^= (value >> shift) & 0xffu;
			seed *= 1099511628211ull;
		}
	}

	return 0u == seed ? 0x9e3779b97f4a7c15ull : seed;
}

// 호출 위치 · Random_Unit
// 보관한 난수 상태에 비트 시프트와 XOR을 적용해 다음 상태로 전진하고 그 상태에서 새 난수를 반환한다.
static uint64_t Next_Random(uint64_t& state)
{
	state ^= state >> 12u;
	state ^= state << 25u;
	state ^= state >> 27u;

	return state * 2685821657736338717ull;
}

// 대표 호출 위치 · Random_Signed
// state로 환산값을 계산하며 배율·범위에 40u 값을 사용한다.
static f32_t Random_Unit(uint64_t& state)
{
	return static_cast<f32_t>((Next_Random(state) >> 40u) & 0xffffffu) / static_cast<f32_t>(0xffffffu);
}

// 호출 위치 · Build_AngularVelocity
// state를 Random_Unit에 넘긴다.
static f32_t Random_Signed(uint64_t& state)
{
	return Random_Unit(state) * 2.f - 1.f;
}

// 호출 위치 · Build_AngularVelocity
// 방향 벡터를 단위 길이로 정규화한다. 계산 입력은 XMLoadFloat3(&value)이다.
static float3_t Normalize_Vector(const float3_t& value)
{
	float3_t result{};

	XMStoreFloat3(&result, XMVector3Normalize(XMLoadFloat3(&value)));

	return result;
}

// 호출 위치 · CWorldDestructionDebrisPresentationRuntime::Stage_Emitter (rotation에 entry->placement.rotationQuaternion 전달)
// 입력 벡터에 주어진 회전을 적용해 파편의 로컬 방향을 회전된 방향으로 변환한다.
static float3_t Rotate_Vector(const float3_t& value, const float4_t& rotation)
{
	float3_t result{};

	XMStoreFloat3(&result, XMVector3Rotate(XMLoadFloat3(&value), XMQuaternionNormalize(XMLoadFloat4(&rotation))));

	return result;
}

// 호출 위치 · CWorldDestructionDebrisPresentationRuntime::Stage_Emitter (authoredDirection에 emitterCue.direction 전달)
// 방향 벡터를 단위 길이로 정규화한다. 계산 입력은 XMLoadFloat3(&authoredDirection)이다.
static float3_t Build_SpreadDirection(
	const float3_t& authoredDirection, const f32_t spreadDegrees, uint64_t& randomState)
{
	const vector_t forward = XMVector3Normalize(XMLoadFloat3(&authoredDirection));
	const f32_t upDot = std::abs(XMVectorGetX(XMVector3Dot(forward, XMVectorSet(0.f, 1.f, 0.f, 0.f))));
	const vector_t reference = upDot > 0.95f ? XMVectorSet(1.f, 0.f, 0.f, 0.f) : XMVectorSet(0.f, 1.f, 0.f, 0.f);
	const vector_t right = XMVector3Normalize(XMVector3Cross(reference, forward));
	const vector_t secondary = XMVector3Normalize(XMVector3Cross(forward, right));

	/* An authored spread outside the half-sphere would fold the cone back
	   on itself, so it is clamped rather than trusted. */
	const f32_t spreadRadians = (std::clamp)(spreadDegrees, 0.f, 180.f) * PI / 180.f;
	const f32_t angle = spreadRadians * std::sqrt(Random_Unit(randomState));
	const f32_t azimuth = 2.f * PI * Random_Unit(randomState);
	const vector_t radial = right * std::cos(azimuth) + secondary * std::sin(azimuth);
	float3_t result{};

	XMStoreFloat3(&result, XMVector3Normalize(forward * std::cos(angle) + radial * std::sin(angle)));

	return result;
}

// 호출 위치 · CWorldDestructionDebrisPresentationRuntime::Stage_Emitter (반환값을 angularVelocity에 저장)
// 난수 상태에서 회전축과 속력을 뽑아 파편의 각속도 벡터를 만든다.
static float3_t Build_AngularVelocity(uint64_t& randomState)
{
	float3_t axis = {Random_Signed(randomState), Random_Signed(randomState), Random_Signed(randomState)};
	const f32_t lengthSquared = axis.x * axis.x + axis.y * axis.y + axis.z * axis.z;
	axis = lengthSquared <= 0.000001f ? float3_t(0.f, 1.f, 0.f) : Normalize_Vector(axis);

	const f32_t speed =
		MINIMUM_ANGULAR_SPEED + (MAXIMUM_ANGULAR_SPEED - MINIMUM_ANGULAR_SPEED) * Random_Unit(randomState);

	return {axis.x * speed, axis.y * speed, axis.z * speed};
}

// 대표 호출 위치 · CWorldDestructionDebrisPresentationRuntime::Stage_Emitter (placementId에 emitterCue.sourceRuntimePlacementId 전달)
// entries에서 runtimePlacementId 값이 placementId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static const Client::DEPLOY_RUNTIME_ENTRY* Find_Entry(
	const Client::CDeployPropRuntime& runtime, const uint64_t placementId)
{
	const auto& entries = runtime.Get_Entries();
	const auto found = std::find_if(
		entries.begin(),
		entries.end(),
		[placementId](const Client::DEPLOY_RUNTIME_ENTRY& entry)
		{
			return entry.placement.runtimePlacementId == placementId;
		});

	return found == entries.end() ? nullptr : &*found;
}

// 대표 호출 위치 · CWorldDestructionDebrisPresentationRuntime::Stage_Emitter (sourceAssetId에 entry->placement.assetId 전달)
// 요청한 파괴 레시피에 해당하는 파편 모델 정의의 참조들을 찾아 목록으로 반환한다.
static vector<const Client::DESTRUCTION_SIMULATION_DEBRIS_MODEL_SPEC*> Find_Recipe(const string& sourceAssetId)
{
	vector<const Client::DESTRUCTION_SIMULATION_DEBRIS_MODEL_SPEC*> result;
	const auto& specs = Client::CDestructionSimulationRuntime::Get_ProjectAuthoredDebrisModelSpecs();

	// 판단 1. result에 넣을 값은 specs의 각 항목에서 가져온다.
	for (const auto& spec : specs)
	{
		if (spec.sourceDeployAssetId == sourceAssetId)
		{
			result.push_back(&spec);
		}
	}

	return result;
}

NS_BEGIN(Client)

CWorldDestructionDebrisPresentationRuntime::~CWorldDestructionDebrisPresentationRuntime()
{
	Clear();
}

// 직접 호출 · CLevel_ValtanArena::Initialize(Level_ValtanArena.cpp)
// device의 내용을 m_Device로 이동해 보관한다.
bool_t CWorldDestructionDebrisPresentationRuntime::Initialize(
	const uint32_t levelId,
	ComPtr<ID3D11Device> device,
	ComPtr<ID3D11DeviceContext> context,
	CDeployPropRuntime& deployRuntime,
	string& outError)
{
	outError.clear();

	if (levelId >= ETOUI(LEVEL::END) || nullptr == device || nullptr == context || !deployRuntime.Is_Loaded())
	{
		outError = "World destruction debris initialization is invalid";
		return false;
	}

	Clear();
	m_LevelId = levelId;
	m_Device = std::move(device);
	m_Context = std::move(context);
	m_pDeployRuntime = &deployRuntime;

	if (!Admit_ModelPrototypes(outError))
	{
		Clear();
		return false;
	}

	m_Status = "World destruction debris presentation is ready";

	return true;
}

// specs가 비어 있는 경우 false를 반환한다. CRuntimeAssetRoot::Resolve에 spec.assetId를 인자로 전달한다.
bool_t CWorldDestructionDebrisPresentationRuntime::Admit_ModelPrototypes(string& outError)
{
	const auto& specs = CDestructionSimulationRuntime::Get_ProjectAuthoredDebrisModelSpecs();

	// 판단 1. specs에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (specs.empty())
	{
		outError = "Project-authored destruction debris recipe is empty";
		return false;
	}

	vector<pair<wstring_t, unique_ptr<CPrototype>>> staged;
	unordered_set<wstring_t> uniqueTags;

	// 판단 2. staged에 넣을 값은 specs의 각 항목에서 가져온다.
	for (const DESTRUCTION_SIMULATION_DEBRIS_MODEL_SPEC& spec : specs)
	{
		// 판단 2-1. 빈 자산 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (spec.sourceDeployAssetId.empty())
		{
			continue;
		}

		// 판단 2-2. spec.fUniformScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (spec.prototypeTag.empty() || spec.assetId.empty() || !std::isfinite(spec.fUniformScale) ||
			spec.fUniformScale <= 0.f || !Is_Finite(spec.vSourceLocalPivotMeters) ||
			!uniqueTags.emplace(spec.prototypeTag).second)
		{
			outError = "Project-authored destruction debris recipe is invalid";
			return false;
		}

		const shared_ptr<CModel> existing =
			dynamic_pointer_cast<CModel>(CGameInstance::Get().Clone_Prototype(m_LevelId, spec.prototypeTag));

		// 판단 2-3. existing의 참조를 얻은 경우에만 멤버 Is_Skinned에 접근한다.
		if (nullptr != existing)
		{
			if (existing->Is_Skinned() || !existing->Has_LocalBounds())
			{
				outError = "Destruction debris prototype tag collision";
				return false;
			}

			continue;
		}

		const std::filesystem::path modelPath = CRuntimeAssetRoot::Resolve(spec.assetId).lexically_normal();
		error_code modelError;

		if (modelPath.empty() || !std::filesystem::is_regular_file(modelPath, modelError) || modelError)
		{
			outError = "Destruction debris model is missing: " + spec.assetId;
			return false;
		}

		const f32_t modelScale = 0.01f * spec.fUniformScale;
		auto model = CModel::Create(
			m_Device,
			m_Context,
			MODEL::NONANIM,
			modelPath.string().c_str(),
			XMMatrixScaling(modelScale, modelScale, modelScale));

		if (nullptr == model || model->Is_Skinned() || !model->Has_LocalBounds())
		{
			outError = "Destruction debris model decode failed: " + spec.assetId;
			return false;
		}

		unique_ptr<CPrototype> prototype = std::move(model);
		staged.emplace_back(spec.prototypeTag, std::move(prototype));
	}

	if (uniqueTags.empty())
	{
		outError = "No exact Valtan destruction debris recipe is available";
		return false;
	}

	if (!staged.empty() && FAILED(CGameInstance::Get().Add_Prototypes(m_LevelId, std::move(staged))))
	{
		outError = "Destruction debris prototype batch commit failed";
		return false;
	}

	return true;
}

// 해당 검증에서 처리를 중단할 때 outError에 “World destruction debris cue is invalid”를 기록하고 해당 요청을 종료한다.
bool_t CWorldDestructionDebrisPresentationRuntime::Validate_Cue(
	const WORLD_DESTRUCTION_DEBRIS_CUE& cue, string& outError) const
{
	if (!Is_Initialized() || cue.groupId.empty() || 0u == cue.eventSequence || cue.emitters.empty())
	{
		outError = "World destruction debris cue is invalid";
		return false;
	}

	unordered_set<uint64_t> placementIds;

	for (const WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE& emitter : cue.emitters)
	{
		// 판단 1. emitter.speedMetersPerSecond가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (0u == emitter.sourceRuntimePlacementId || !placementIds.emplace(emitter.sourceRuntimePlacementId).second ||
			!Is_Finite(emitter.spawnOffset) || !Is_UnitDirection(emitter.direction) ||
			!std::isfinite(emitter.speedMetersPerSecond) || emitter.speedMetersPerSecond <= 0.f ||
			!std::isfinite(emitter.gravityScale) || emitter.gravityScale < 0.f ||
			!std::isfinite(emitter.lifetimeSeconds) || emitter.lifetimeSeconds <= 0.f)
		{
			outError = "World destruction debris emitter is invalid";
			return false;
		}

		for (const uint64_t aliasId : emitter.suppressionAliasPlacementIds)
		{
			// 판단 2. placementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (0u == aliasId || !placementIds.emplace(aliasId).second)
			{
				outError = "World destruction debris placement is duplicated";
				return false;
			}
		}
	}

	return true;
}

// Find_Entry에 emitter.sourceRuntimePlacementId를 인자로 전달한다.
bool_t CWorldDestructionDebrisPresentationRuntime::Validate_RuntimeTargets(
	const WORLD_DESTRUCTION_DEBRIS_CUE& cue, string& outError) const
{
	for (const WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE& emitter : cue.emitters)
	{
		const DEPLOY_RUNTIME_ENTRY* entry = Find_Entry(*m_pDeployRuntime, emitter.sourceRuntimePlacementId);

		// 판단 1. CWorldDestructionDebrisPresentationRuntime::Play_Cue에서 이 반환값을 받으면 stagedEmitters.reserve 단계에 들어가기 전에 반환한다.
		if (nullptr == entry || nullptr == entry->object || !entry->object->Is_Destructible() ||
			!entry->object->Is_StaticDeployModel() || entry->object->Is_DestructionDebrisPresentationActive() ||
			entry->object->Is_TransientDestructionSuppressed() ||
			Find_Recipe(entry->placement.assetId).size() != ACTORS_PER_EMITTER)
		{
			outError =
				"Destruction debris source/recipe is unavailable: " + std::to_string(emitter.sourceRuntimePlacementId);
			return false;
		}

		for (const uint64_t aliasId : emitter.suppressionAliasPlacementIds)
		{
			const DEPLOY_RUNTIME_ENTRY* aliasEntry = Find_Entry(*m_pDeployRuntime, aliasId);

			if (nullptr == aliasEntry || nullptr == aliasEntry->object || !aliasEntry->object->Is_Destructible() ||
				!aliasEntry->object->Is_StaticDeployModel() ||
				aliasEntry->object->Is_DestructionDebrisPresentationActive() ||
				aliasEntry->object->Is_TransientDestructionSuppressed())
			{
				outError = "Destruction debris alias is unavailable: " + std::to_string(aliasId);
				return false;
			}
		}
	}

	return true;
}

// 직접 호출 · CLevel_ValtanArena::Apply_EncounterPropPresentation(Level_ValtanArena.cpp)
// Validate_Cue(cue, outError) 검사를 통과하지 못한 경우 false를 반환한다. staged 항목을 m_Emitters 끝에 추가해 수집한 순서를 보존한다.
bool_t CWorldDestructionDebrisPresentationRuntime::Play_Cue(
	const WORLD_DESTRUCTION_DEBRIS_CUE& cue, const uint32_t maxEmitters, string& outError)
{
	outError.clear();

	// 판단 1. std::make_pair도 cue를 사용하므로 먼저 Validate_Cue의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_Cue(cue, outError))
	{
		return false;
	}

	const auto cueKey = std::make_pair(cue.groupId, cue.eventSequence);

	if (m_AcceptedCueKeys.contains(cueKey))
	{
		m_Status = "Duplicate destruction debris cue ignored: " + cue.groupId;
		return true;
	}

	/* Validate every referenced placement before budget selection. Even walls
	   whose cosmetic actors would be omitted must not conceal a corrupt cue. */
	if (!Validate_RuntimeTargets(cue, outError))
	{
		return false;
	}

	vector<uint64_t> admittedPlacementIds;

	if (!Build_DeterministicAdmissionPlan(cue, Get_ActiveActorCount(), maxEmitters, admittedPlacementIds, outError))
	{
		return false;
	}

	vector<EMITTER_RUNTIME> stagedEmitters;
	stagedEmitters.reserve(admittedPlacementIds.size());

	// 판단 2. stagedEmitters에 넣을 값은 admittedPlacementIds의 각 항목에서 가져온다.
	for (const uint64_t placementId : admittedPlacementIds)
	{
		const auto found = std::find_if(
			cue.emitters.begin(),
			cue.emitters.end(),
			[placementId](const WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE& emitter)
			{
				return emitter.sourceRuntimePlacementId == placementId;
			});

		// 판단 2-1. cue.emitters의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (found == cue.emitters.end())
		{
			outError = "Deterministic debris admission lost an emitter";

			for (EMITTER_RUNTIME& staged : stagedEmitters)
			{
				Release_Emitter(staged);
			}

			return false;
		}

		EMITTER_RUNTIME staged;

		if (!Stage_Emitter(cue, *found, staged, outError))
		{
			for (EMITTER_RUNTIME& previous : stagedEmitters)
			{
				Release_Emitter(previous);
			}

			m_Status = "Cosmetic destruction debris cue failed: " + outError;
			return false;
		}

		stagedEmitters.push_back(std::move(staged));
	}

	for (EMITTER_RUNTIME& staged : stagedEmitters)
	{
		m_Emitters.push_back(std::move(staged));
	}

	m_AcceptedCueKeys.emplace(cueKey);
	m_Status = "World destruction debris cue started: " + cue.groupId + " (" +
			   std::to_string(admittedPlacementIds.size()) + "/" + std::to_string(cue.emitters.size()) +
			   " complete emitters)";

	return true;
}

bool_t CWorldDestructionDebrisPresentationRuntime::Stage_Emitter(
	const WORLD_DESTRUCTION_DEBRIS_CUE& cue,
	const WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE& emitterCue,
	EMITTER_RUNTIME& outEmitter,
	string& outError)
{
	const DEPLOY_RUNTIME_ENTRY* entry = Find_Entry(*m_pDeployRuntime, emitterCue.sourceRuntimePlacementId);

	// 판단 1. entry의 멤버 placement에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == entry || nullptr == entry->object || !entry->object->Is_Destructible() ||
		!entry->object->Is_StaticDeployModel())
	{
		outError = "Destruction debris source placement is unavailable";
		return false;
	}

	const auto recipe = Find_Recipe(entry->placement.assetId);

	if (recipe.size() != ACTORS_PER_EMITTER)
	{
		outError = "Exact 12-piece debris recipe is unavailable for " + entry->placement.assetId;
		return false;
	}

	EMITTER_RUNTIME staged;
	staged.groupId = cue.groupId;
	staged.eventSequence = cue.eventSequence;
	staged.sourceRuntimePlacementId = emitterCue.sourceRuntimePlacementId;
	staged.lifetimeSeconds = emitterCue.lifetimeSeconds;
	staged.source = entry->object;

	// 판단 2. staged.aliases에 넣을 값은 emitterCue.suppressionAliasPlacementIds의 각 항목에서 가져온다.
	for (const uint64_t aliasId : emitterCue.suppressionAliasPlacementIds)
	{
		const DEPLOY_RUNTIME_ENTRY* aliasEntry = Find_Entry(*m_pDeployRuntime, aliasId);

		// 판단 2-1. aliasEntry의 멤버 object에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == aliasEntry || nullptr == aliasEntry->object || !aliasEntry->object->Is_Destructible() ||
			!aliasEntry->object->Is_StaticDeployModel())
		{
			outError = "Destruction debris suppression alias is unavailable";
			return false;
		}

		staged.aliases.push_back(aliasEntry->object);
	}

	CDeployPropObject::DESTRUCTION_DEBRIS_PRESENTATION_DESC presentation;
	presentation.suppressSource = emitterCue.suppressSource;
	presentation.instances.reserve(recipe.size());

	for (const auto* spec : recipe)
	{
		presentation.instances.push_back({spec->prototypeTag, entry->placement.uniformScale});
	}

	if (!staged.source->Begin_DestructionDebrisPresentation(presentation, outError))
	{
		return false;
	}

	auto rollback = [&staged]()
	{
		for (auto& fragment : staged.fragments)
		{
			// 판단 3. fragment.body의 참조를 얻은 경우에만 멤버 Destroy_Actor에 접근한다.
			if (nullptr != fragment.body)
			{
				fragment.body->Destroy_Actor();
			}
		}

		for (const auto& alias : staged.aliases)
		{
			if (nullptr != alias)
			{
				alias->End_TransientDestructionSuppression();
			}
		}

		if (nullptr != staged.source)
		{
			staged.source->End_DestructionDebrisPresentation();
		}
	};

	for (const auto& alias : staged.aliases)
	{
		if (emitterCue.suppressSource && !alias->Begin_TransientDestructionSuppression(outError))
		{
			rollback();
			return false;
		}
	}

	for (uint32_t pieceIndex = 0u; pieceIndex < recipe.size(); ++pieceIndex)
	{
		float3_t shapeLocalCentre{};
		float3_t halfExtents{};

		if (!staged.source->Get_DestructionDebrisPresentationLocalBounds(pieceIndex, shapeLocalCentre, halfExtents))
		{
			outError = "Destruction debris model has no usable bounds";
			rollback();
			return false;
		}

		const auto& spec = *recipe[pieceIndex];
		const float3_t localPivot = {
			spec.vSourceLocalPivotMeters.x * entry->placement.uniformScale,
			spec.vSourceLocalPivotMeters.y * entry->placement.uniformScale,
			spec.vSourceLocalPivotMeters.z * entry->placement.uniformScale};
		const float3_t rotatedPivot = Rotate_Vector(localPivot, entry->placement.rotationQuaternion);
		const float3_t rootPosition = {
			entry->placement.position.x + emitterCue.spawnOffset.x + rotatedPivot.x,
			entry->placement.position.y + emitterCue.spawnOffset.y + rotatedPivot.y,
			entry->placement.position.z + emitterCue.spawnOffset.z + rotatedPivot.z};
		const float4_t rootRotation = entry->placement.rotationQuaternion;

		uint64_t randomState = Build_Seed(cue, emitterCue.sourceRuntimePlacementId, pieceIndex);
		const float3_t spreadDirection =
			Build_SpreadDirection(emitterCue.direction, emitterCue.spreadDegrees, randomState);
		const f32_t speedScale =
			MINIMUM_SPEED_SCALE + (MAXIMUM_SPEED_SCALE - MINIMUM_SPEED_SCALE) * Random_Unit(randomState);
		const f32_t upwardSpeed = UPWARD_SPEED_METERS_PER_SECOND * (0.8f + Random_Unit(randomState) * 0.4f);
		const float3_t linearVelocity = {
			spreadDirection.x * emitterCue.speedMetersPerSecond * speedScale,
			spreadDirection.y * emitterCue.speedMetersPerSecond * speedScale + upwardSpeed,
			spreadDirection.z * emitterCue.speedMetersPerSecond * speedScale};
		const float3_t angularVelocity = Build_AngularVelocity(randomState);

		Engine::PHYSICS_RIGID_BODY_DESC desc{};
		desc.iLevelID = m_LevelId;
		desc.eActorType = Engine::PHYSICS_ACTOR_TYPE::DYNAMIC;
		desc.eMotionMode = Engine::PHYSICS_MOTION_MODE::SIMULATED;
		desc.eShapeType = Engine::PHYSICS_SHAPE_TYPE::BOX;
		desc.Pose.vPosition = rootPosition;
		desc.Pose.vRotationQuaternion = rootRotation;
		desc.ShapeLocalPose.vPosition = shapeLocalCentre;
		desc.vBoxHalfExtents = {
			(std::max)(MINIMUM_SHAPE_HALF_EXTENT, halfExtents.x),
			(std::max)(MINIMUM_SHAPE_HALF_EXTENT, halfExtents.y),
			(std::max)(MINIMUM_SHAPE_HALF_EXTENT, halfExtents.z)};
		desc.fDensity = 10.f;
		desc.fStaticFriction = 0.6f;
		desc.fDynamicFriction = 0.5f;
		desc.fRestitution = 0.15f;
		desc.fLinearDamping = 0.05f;
		desc.fAngularDamping = 0.1f;
		desc.isGravityEnabled = emitterCue.gravityScale > 0.f;
		desc.fGravityScale = emitterCue.gravityScale;
		desc.isActive = true;
		/* Product debris is cosmetic in this slice. A non-zero group keeps the
		   descriptor valid, while a zero mask prevents gameplay/world contact. */
		desc.iCollisionGroup = PRODUCT_DEBRIS_COLLISION_GROUP;
		desc.iCollisionMask = 0u;
		shared_ptr<Engine::CRigidBody> body = Engine::CRigidBody::Create_Runtime(desc);

		if (nullptr == body || FAILED(body->Set_LinearVelocity(linearVelocity)) ||
			FAILED(body->Set_AngularVelocity(angularVelocity)) ||
			!staged.source->Apply_DestructionDebrisPresentationPose(pieceIndex, rootPosition, rootRotation, true))
		{
			if (nullptr != body)
			{
				body->Destroy_Actor();
			}

			outError = "PhysX rejected cosmetic destruction debris";
			rollback();
			return false;
		}

		staged.fragments.push_back({pieceIndex, std::move(body)});
	}

	outEmitter = std::move(staged);

	return true;
}

// 호출 위치 · CWorldDestructionDebrisPresentationRuntime::Update_SourceTransitions
// LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_STATE::BREAKING 값이 state.eState와 다른 경우 true를 반환한다. outSample.normalizedTime에 normalized 값을 기록한다.
bool_t CWorldDestructionDebrisPresentationRuntime::Evaluate_GroundTransition(
	const LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE& state,
	const uint32_t sampleServerTick,
	const uint32_t fixedTickHz,
	const WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE& emitter,
	const uint64_t runtimePlacementId,
	WORLD_DESTRUCTION_SOURCE_TRANSITION_SAMPLE& outSample,
	string& outError)
{
	outSample = {};
	outError.clear();

	// 판단 1. emitter.speedMetersPerSecond가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (0u == runtimePlacementId || 0u == fixedTickHz || fixedTickHz > 240u || 0u == state.iStateVersion ||
		0u == state.iStateStartTick || !Is_Finite(emitter.direction) || emitter.direction.y > -0.5f ||
		!std::isfinite(emitter.speedMetersPerSecond) || emitter.speedMetersPerSecond <= 0.f ||
		!std::isfinite(emitter.gravityScale) || emitter.gravityScale < 0.f)
	{
		outError = "Ground destruction transition input is invalid";
		return false;
	}

	if (LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_STATE::BREAKING != state.eState)
	{
		return true;
	}

	const uint32_t durationTicks = static_cast<uint32_t>(state.iCommitTick - state.iStateStartTick);

	if (0u == state.iCommitTick || 0u == durationTicks || durationTicks >= 0x80000000u)
	{
		outError = "Ground destruction transition tick window is invalid";
		return false;
	}

	uint32_t elapsedTicks = static_cast<uint32_t>(sampleServerTick - state.iStateStartTick);

	if (elapsedTicks >= 0x80000000u)
	{
		elapsedTicks = 0u;
	}

	elapsedTicks = (std::min)(elapsedTicks, durationTicks);

	const f32_t normalized = static_cast<f32_t>(elapsedTicks) / static_cast<f32_t>(durationTicks);
	const f32_t seconds = static_cast<f32_t>(elapsedTicks) / static_cast<f32_t>(fixedTickHz);
	const f32_t smooth = normalized * normalized * (3.f - 2.f * normalized);

	outSample.normalizedTime = normalized;
	outSample.rootOffset = {
		emitter.direction.x * emitter.speedMetersPerSecond * seconds,
		emitter.direction.y * emitter.speedMetersPerSecond * seconds -
			0.5f * 9.81f * emitter.gravityScale * seconds * seconds,
		emitter.direction.z * emitter.speedMetersPerSecond * seconds};

	const f32_t pitchSign = 0u != (runtimePlacementId & 1u) ? -1.f : 1.f;
	const f32_t rollSign = 0u != (runtimePlacementId & 2u) ? -1.f : 1.f;
	const f32_t pitchRadians = pitchSign * 10.f * PI / 180.f * smooth;
	const f32_t rollRadians = rollSign * 5.f * PI / 180.f * smooth;

	XMStoreFloat4(&outSample.rootRotationOffset, XMQuaternionRotationRollPitchYaw(pitchRadians, 0.f, rollRadians));

	const f32_t fadeTime = (std::clamp)((normalized - 0.35f) / 0.65f, 0.f, 1.f);
	const f32_t fade = fadeTime * fadeTime * (3.f - 2.f * fadeTime);
	outSample.opacity = 1.f - fade;

	const f32_t flashTime = (std::min)(normalized / 0.5f, 1.f);
	const f32_t flash = 1.f + 1.25f * std::sin(PI * flashTime);
	outSample.emissiveMultiplier = flash * (1.f - fade);

	const f32_t rotationLengthSquared = outSample.rootRotationOffset.x * outSample.rootRotationOffset.x +
										outSample.rootRotationOffset.y * outSample.rootRotationOffset.y +
										outSample.rootRotationOffset.z * outSample.rootRotationOffset.z +
										outSample.rootRotationOffset.w * outSample.rootRotationOffset.w;
	const bool_t isValid = Is_Finite(outSample.rootOffset) && std::isfinite(outSample.rootRotationOffset.x) &&
						   std::isfinite(outSample.rootRotationOffset.y) &&
						   std::isfinite(outSample.rootRotationOffset.z) &&
						   std::isfinite(outSample.rootRotationOffset.w) && std::isfinite(rotationLengthSquared) &&
						   std::abs(rotationLengthSquared - 1.f) <= 0.001f && std::isfinite(outSample.opacity) &&
						   std::isfinite(outSample.emissiveMultiplier);

	if (!isValid)
	{
		outError = "Ground destruction transition produced a non-finite pose";
	}

	return isValid;
}

// 직접 호출 · CLevel_ValtanArena::Update_WorldDestructionPresentation(Level_ValtanArena.cpp)
// stagedPlacementIds의 내용을 m_SourceTransitionPlacementIds로 이동해 보관한다. 입력 fixedTickHz와 state, sampleTick를 Evaluate_GroundTransition에 전달한다.
bool_t CWorldDestructionDebrisPresentationRuntime::Update_SourceTransitions(
	const CWorldDestructionProjectionDocument& projection,
	const CWorldDestructionDebrisPresentationDocument& presentation,
	const vector<LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE>& groupStates,
	const uint32_t serverTick,
	const uint32_t fixedTickHz,
	const f32_t deltaSeconds,
	string& outError)
{
	outError.clear();

	// 판단 1. deltaSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Is_Initialized() || !projection.Is_Ready() || !presentation.Is_Ready() ||
		projection.Get_CombatRuntimeRevision() != presentation.Get_CombatRuntimeRevision() ||
		groupStates.size() != projection.Get_Groups().size() || 0u == serverTick || 0u == fixedTickHz ||
		fixedTickHz > 240u || !std::isfinite(deltaSeconds) || deltaSeconds < 0.f)
	{
		outError = "World destruction source transition update is invalid";
		return false;
	}

	uint32_t maximumActiveBreakingTicks = 0u;

	for (size_t groupIndex = 0u; groupIndex < projection.Get_Groups().size(); ++groupIndex)
	{
		const WORLD_DESTRUCTION_PROJECTION_GROUP& group = projection.Get_Groups()[groupIndex];

		if (!group.bRemovesGround)
		{
			continue;
		}

		const LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE& state = groupStates[groupIndex];

		if (state.strGroupId != group.strGroupId)
		{
			outError = "Ground transition state order diverged from the projection";
			return false;
		}

		if (LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_STATE::BREAKING == state.eState)
		{
			const uint32_t durationTicks = static_cast<uint32_t>(state.iCommitTick - state.iStateStartTick);

			if (0u == state.iCommitTick || 0u == durationTicks || durationTicks >= 0x80000000u)
			{
				outError = "Ground transition has an invalid BREAKING window";
				return false;
			}

			maximumActiveBreakingTicks = (std::max)(maximumActiveBreakingTicks, durationTicks);
		}
	}

	uint32_t stagedAnchor = m_iTransitionServerTickAnchor;
	f32_t stagedInterpolation = m_fTransitionInterpolationSeconds;

	if (serverTick != stagedAnchor)
	{
		stagedAnchor = serverTick;
		stagedInterpolation = 0.f;
	}
	else
	{
		/* The longest active published BREAKING window bounds the presentation
		   clock. Every individual group is clamped to commitTick again below. */
		const f32_t maximumInterpolationSeconds =
			static_cast<f32_t>(maximumActiveBreakingTicks) / static_cast<f32_t>(fixedTickHz);

		stagedInterpolation =
			(std::min)(stagedInterpolation + (std::min)(deltaSeconds, 0.25f), maximumInterpolationSeconds);
	}

	const uint64_t interpolatedTickCount =
		static_cast<uint64_t>(std::floor(static_cast<double>(stagedInterpolation) * static_cast<double>(fixedTickHz)));
	const uint32_t interpolatedTicks =
		static_cast<uint32_t>((std::min)(interpolatedTickCount, static_cast<uint64_t>(maximumActiveBreakingTicks)));

	vector<CDeployPropRuntime::DEPLOY_SURFACE_PRESENTATION_UPDATE> updates;
	set<uint64_t> stagedPlacementIds;

	for (size_t groupIndex = 0u; groupIndex < projection.Get_Groups().size(); ++groupIndex)
	{
		const WORLD_DESTRUCTION_PROJECTION_GROUP& group = projection.Get_Groups()[groupIndex];

		if (!group.bRemovesGround)
		{
			continue;
		}

		const LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE& state = groupStates[groupIndex];

		if (state.strGroupId != group.strGroupId)
		{
			outError = "Ground transition state order diverged from the projection";
			return false;
		}

		const WORLD_DESTRUCTION_DEBRIS_PROFILE* profile = presentation.Find_Group(group.strGroupId);

		// 판단 2. profile의 멤버 Emitters에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == profile || profile->strMutationId != group.strMutationId)
		{
			outError = "Ground transition has no joined presentation profile: " + group.strGroupId;
			return false;
		}

		uint32_t sampleTick = serverTick;

		if (LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_STATE::BREAKING == state.eState)
		{
			const uint32_t durationTicks = static_cast<uint32_t>(state.iCommitTick - state.iStateStartTick);
			uint32_t anchorAge = static_cast<uint32_t>(serverTick - state.iStateStartTick);

			if (anchorAge >= 0x80000000u)
			{
				anchorAge = 0u;
			}

			const uint32_t maximumBreakingAge = 0u == durationTicks ? 0u : durationTicks - 1u;
			const uint64_t interpolatedAge = static_cast<uint64_t>(anchorAge) + interpolatedTicks;
			const uint32_t sampleAge =
				static_cast<uint32_t>((std::min)(interpolatedAge, static_cast<uint64_t>(maximumBreakingAge)));

			sampleTick = state.iStateStartTick + sampleAge;
		}

		// 판단 3. updates에 넣을 값은 profile->Emitters의 각 항목에서 가져온다.
		for (const WORLD_DESTRUCTION_DEBRIS_EMITTER& emitter : profile->Emitters)
		{
			WORLD_DESTRUCTION_DEBRIS_EMITTER_CUE transitionEmitter{};
			transitionEmitter.sourceRuntimePlacementId = emitter.iSourceRuntimePlacementId;
			transitionEmitter.suppressionAliasPlacementIds = emitter.SuppressionAliasPlacementIds;
			transitionEmitter.direction = emitter.vDirection;
			transitionEmitter.speedMetersPerSecond = emitter.fSpeedMetersPerSecond;
			transitionEmitter.gravityScale = emitter.fGravityScale;
			transitionEmitter.suppressSource = false;
			vector<uint64_t> emitterPlacements = {emitter.iSourceRuntimePlacementId};
			emitterPlacements.insert(
				emitterPlacements.end(),
				emitter.SuppressionAliasPlacementIds.begin(),
				emitter.SuppressionAliasPlacementIds.end());

			// 판단 3-1. updates에 넣을 값은 emitterPlacements의 각 항목에서 가져온다.
			for (const uint64_t placementId : emitterPlacements)
			{
				// 판단 3-1-1. stagedPlacementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!stagedPlacementIds.emplace(placementId).second)
				{
					outError = "Ground transition placement is duplicated";
					return false;
				}

				DEPLOY_SURFACE_PRESENTATION_PACKET packet{};

				if (!m_pDeployRuntime->Get_SurfacePresentation(placementId, packet))
				{
					outError = "Ground transition placement is unavailable: " + std::to_string(placementId);
					return false;
				}

				WORLD_DESTRUCTION_SOURCE_TRANSITION_SAMPLE sample{};

				if (!Evaluate_GroundTransition(
						state,
						sampleTick,
						fixedTickHz,
						transitionEmitter,
						placementId,
						sample,
						outError))
				{
					return false;
				}

				packet.fTransitionMultiplier = sample.emissiveMultiplier;
				packet.vRootOffset = sample.rootOffset;
				packet.vRootRotationOffset = sample.rootRotationOffset;
				packet.fOpacity = sample.opacity;
				updates.emplace_back(placementId, packet);
			}
		}
	}

	for (const uint64_t previousPlacementId : m_SourceTransitionPlacementIds)
	{
		if (stagedPlacementIds.contains(previousPlacementId))
		{
			continue;
		}

		DEPLOY_SURFACE_PRESENTATION_PACKET packet{};

		if (!m_pDeployRuntime->Get_SurfacePresentation(previousPlacementId, packet))
		{
			outError = "Ground transition lost a previously sampled placement: " + std::to_string(previousPlacementId);
			return false;
		}

		packet.fTransitionMultiplier = 1.f;
		packet.vRootOffset = {};
		packet.vRootRotationOffset = float4_t(0.f, 0.f, 0.f, 1.f);
		packet.fOpacity = 1.f;
		updates.emplace_back(previousPlacementId, packet);
	}

	if (updates.empty() || !m_pDeployRuntime->Set_SurfacePresentations(updates))
	{
		outError =
			updates.empty() ? "Ground transition projection produced no placement" : m_pDeployRuntime->Get_Status();
		return false;
	}

	m_SourceTransitionPlacementIds = std::move(stagedPlacementIds);
	m_iTransitionServerTickAnchor = stagedAnchor;
	m_fTransitionInterpolationSeconds = stagedInterpolation;
	m_Status = "World destruction source transition sampled at Server tick " + std::to_string(serverTick);

	return true;
}

// 직접 호출 · CLevel_ValtanArena::Update_WorldDestructionPresentation(Level_ValtanArena.cpp)
// emitter.source->Apply_DestructionDebrisPresentationPose에 fragment.visualIndex, pose.vPosition, pose.vRotationQuaternion를 인자로 전달한다.
bool_t CWorldDestructionDebrisPresentationRuntime::Post_Physics_Update(
	const f32_t deltaSeconds, string& outError)
{
	outError.clear();

	// 판단 1. deltaSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Is_Initialized() || !std::isfinite(deltaSeconds) || deltaSeconds < 0.f)
	{
		outError = "World destruction debris update input is invalid";
		return false;
	}

	for (size_t emitterIndex = 0u; emitterIndex < m_Emitters.size();)
	{
		EMITTER_RUNTIME& emitter = m_Emitters[emitterIndex];
		emitter.elapsedSeconds += deltaSeconds;

		if (emitter.elapsedSeconds >= emitter.lifetimeSeconds)
		{
			Release_Emitter(emitter);
			m_Emitters.erase(m_Emitters.begin() + emitterIndex);
			continue;
		}

		bool_t emitterFailed = false;

		for (const FRAGMENT_RUNTIME& fragment : emitter.fragments)
		{
			Engine::PHYSICS_POSE pose{};

			if (nullptr == fragment.body || FAILED(fragment.body->Get_Pose(pose)) || nullptr == emitter.source ||
				!emitter.source->Apply_DestructionDebrisPresentationPose(
					fragment.visualIndex,
					pose.vPosition,
					pose.vRotationQuaternion,
					true))
			{
				emitterFailed = true;
				break;
			}
		}

		if (emitterFailed)
		{
			const uint64_t failedPlacement = emitter.sourceRuntimePlacementId;

			Release_Emitter(emitter);
			m_Emitters.erase(m_Emitters.begin() + emitterIndex);
			outError = "Cosmetic debris update failed for placement " + std::to_string(failedPlacement);
			m_Status = outError;
			return false;
		}

		++emitterIndex;
	}

	return true;
}

// fragment.body를 초기화해 이 객체가 보유한 값을 해제한다.
void CWorldDestructionDebrisPresentationRuntime::Release_Emitter(EMITTER_RUNTIME& emitter)
{
	for (FRAGMENT_RUNTIME& fragment : emitter.fragments)
	{
		// 판단 1. fragment.body의 참조를 얻은 경우에만 멤버 Destroy_Actor에 접근한다.
		if (nullptr != fragment.body)
		{
			fragment.body->Destroy_Actor();
		}

		fragment.body.reset();
	}

	for (const shared_ptr<CDeployPropObject>& alias : emitter.aliases)
	{
		if (nullptr != alias)
		{
			alias->End_TransientDestructionSuppression();
		}
	}

	if (nullptr != emitter.source)
	{
		emitter.source->End_DestructionDebrisPresentation();
	}

	emitter.fragments.clear();
	emitter.aliases.clear();
	emitter.source.reset();
}

// m_SourceTransitionPlacementIds를 비우고 m_iTransitionServerTickAnchor 값을 0u로 되돌린다.
bool_t CWorldDestructionDebrisPresentationRuntime::Reset_SourceTransitions(string& outError)
{
	outError.clear();

	// 판단 1. m_SourceTransitionPlacementIds에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_SourceTransitionPlacementIds.empty())
	{
		m_iTransitionServerTickAnchor = 0u;
		m_fTransitionInterpolationSeconds = 0.f;
		return true;
	}

	// 판단 2. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!Is_Initialized())
	{
		outError = "Ground transition reset has no Deploy runtime";
		return false;
	}

	vector<CDeployPropRuntime::DEPLOY_SURFACE_PRESENTATION_UPDATE> updates;
	updates.reserve(m_SourceTransitionPlacementIds.size());

	// 판단 3. updates에 넣을 값은 m_SourceTransitionPlacementIds의 각 항목에서 가져온다.
	for (const uint64_t placementId : m_SourceTransitionPlacementIds)
	{
		DEPLOY_SURFACE_PRESENTATION_PACKET packet{};

		if (!m_pDeployRuntime->Get_SurfacePresentation(placementId, packet))
		{
			outError = "Ground transition reset lost placement " + std::to_string(placementId);
			return false;
		}

		packet.fTransitionMultiplier = 1.f;
		packet.vRootOffset = {};
		packet.vRootRotationOffset = float4_t(0.f, 0.f, 0.f, 1.f);
		packet.fOpacity = 1.f;
		updates.emplace_back(placementId, packet);
	}

	if (!m_pDeployRuntime->Set_SurfacePresentations(updates))
	{
		outError = m_pDeployRuntime->Get_Status();
		return false;
	}

	m_SourceTransitionPlacementIds.clear();
	m_iTransitionServerTickAnchor = 0u;
	m_fTransitionInterpolationSeconds = 0.f;

	return true;
}

// m_Emitters, m_AcceptedCueKeys에 보관한 항목을 비운다.
bool_t CWorldDestructionDebrisPresentationRuntime::Reset_Presentation()
{
	string transitionError;

	if (!Reset_SourceTransitions(transitionError))
	{
		m_Status = "World destruction source transition reset failed: " + transitionError;
		return false;
	}

	// 판단 1. m_Emitters에는 개별 적용 대상이 들어 있다. Release_Emitter 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (EMITTER_RUNTIME& emitter : m_Emitters)
	{
		Release_Emitter(emitter);
	}

	m_Emitters.clear();
	m_AcceptedCueKeys.clear();
	m_Status = Is_Initialized() ? "World destruction debris presentation was reset"
								: "World destruction debris is not initialized";

	return true;
}

// m_Emitters, m_AcceptedCueKeys, m_SourceTransitionPlacementIds를 비우고 m_iTransitionServerTickAnchor 값을 0u로 되돌린다.
void CWorldDestructionDebrisPresentationRuntime::Clear()
{
	Reset_Presentation();

	/* Level teardown cannot retain PhysX actors even if the cosmetic packet
	   reset above failed because the Deploy layer itself is about to go away. */
	// 판단 1. m_Emitters에는 개별 적용 대상이 들어 있다. Release_Emitter 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (EMITTER_RUNTIME& emitter : m_Emitters)
	{
		Release_Emitter(emitter);
	}

	m_Emitters.clear();
	m_AcceptedCueKeys.clear();
	m_SourceTransitionPlacementIds.clear();
	m_iTransitionServerTickAnchor = 0u;
	m_fTransitionInterpolationSeconds = 0.f;
	m_pDeployRuntime = nullptr;
	m_LevelId = ETOUI(LEVEL::END);
	m_Device.Reset();
	m_Context.Reset();
	m_Status = "World destruction debris is not initialized";
}

uint32_t CWorldDestructionDebrisPresentationRuntime::Get_ActiveActorCount() const
{
	// 판단 1. 모든 파편 방출기의 활성 액터 수를 합산해 32비트 범위를 넘지 않도록 반환한다.
	size_t count = 0u;

	for (const EMITTER_RUNTIME& emitter : m_Emitters)
	{
		count += emitter.fragments.size();
	}

	return static_cast<uint32_t>((std::min)(count, static_cast<size_t>(UINT32_MAX)));
}

NS_END
