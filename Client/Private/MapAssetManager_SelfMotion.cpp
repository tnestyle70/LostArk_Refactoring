#include "MapAssetManager.h"
#include "Client_StdDefines.h"
#include "MapAssetObject.h"
#include "GameInstance.h"
#include "Model.h"
#include "DataJson.h"
#include "RuntimeDocument.h"
#include "ProjectDataRoot.h"

// 배치 ID로 자체 모션을 연결하고 최초 위치와 회전을 기준으로 각 프레임의 자세를 계산한다.
NS_BEGIN(Client)

// 모션 파일에 없는 선택 필드는 문서의 기본값을 유지한다.
static void Read_MotionNumber(const DATA_JSON_VALUE::OBJECT& row, const char* key, f32_t& outValue)
{
	const auto iter = row.find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 iter->second의 JSON 형식을 먼저 확인한다.
	if (iter == row.end() || !iter->second.Is_Number())
	{
		return;
	}

	const double raw = iter->second.Get_Number();

	if (std::isfinite(raw))
	{
		outValue = static_cast<f32_t>(raw);
	}
}

// 제품과 편집기가 같은 배치 ID와 기준 자세를 사용하도록 행 해석을 공유한다.
static bool_t Parse_SelfMotionRows(
	const DATA_JSON_VALUE& root,
	const vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
	vector<MAP_RUNTIME_SELF_MOTION_ENTRY>& outMotions)
{
	const auto& rootObject = root.Get_Object();
	const auto schemaIter = rootObject.find("schema");
	const auto motionsIter = rootObject.find("motions");

	// 판단 1. rootObject의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (schemaIter == rootObject.end() || !schemaIter->second.Is_String() ||
		"lostark.map-self-motions" != schemaIter->second.Get_String() || motionsIter == rootObject.end() ||
		!motionsIter->second.Is_Array())
	{
		return false;
	}

	unordered_map<uint64_t, size_t> byPlacement;
	byPlacement.reserve(placements.size());

	for (size_t index = 0u; index < placements.size(); ++index)
	{
		byPlacement[placements[index].record.placementId] = index;
	}

	for (const DATA_JSON_VALUE& value : motionsIter->second.Get_Array())
	{
		// 판단 2. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
		if (!value.Is_Object())
		{
			continue;
		}

		const auto& row = value.Get_Object();
		const auto idIter = row.find("placementId");
		const auto kindIter = row.find("kind");
		const auto axisIter = row.find("axis");

		if (idIter == row.end() || !idIter->second.Is_String() || kindIter == row.end() ||
			!kindIter->second.Is_String() || axisIter == row.end() || !axisIter->second.Is_String())
		{
			continue;
		}

		uint64_t placementId = 0ull;

		try
		{
			placementId = std::stoull(idIter->second.Get_String());
		}
		catch (const exception&)
		{
			continue;
		}

		const auto placedIter = byPlacement.find(placementId);

		// 판단 3. byPlacement의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (placedIter == byPlacement.end())
		{
			continue;
		}

		MAP_SELF_MOTION motion{};
		motion.placementId = placementId;

		const string& kind = kindIter->second.Get_String();

		if ("ROTATION_CYCLIC" == kind)
		{
			motion.kind = MAP_SELF_MOTION_KIND::ROTATION_CYCLIC;
		}
		else if ("ROTATION_ACYCLIC" == kind)
		{
			motion.kind = MAP_SELF_MOTION_KIND::ROTATION_ACYCLIC;
		}
		else if ("LOCATION_CYCLIC" == kind)
		{
			motion.kind = MAP_SELF_MOTION_KIND::LOCATION_CYCLIC;
		}
		else if ("LOCATION_ACYCLIC" == kind)
		{
			motion.kind = MAP_SELF_MOTION_KIND::LOCATION_ACYCLIC;
		}
		else
		{
			continue;
		}

		const string& axis = axisIter->second.Get_String();

		if ("X" == axis)
		{
			motion.axis = MAP_SELF_MOTION_AXIS::X;
		}
		else if ("Y" == axis)
		{
			motion.axis = MAP_SELF_MOTION_AXIS::Y;
		}
		else if ("Z" == axis)
		{
			motion.axis = MAP_SELF_MOTION_AXIS::Z;
		}
		else
		{
			continue;
		}

		Read_MotionNumber(row, "cycleSeconds", motion.cycleSeconds);
		Read_MotionNumber(row, "range", motion.range);
		Read_MotionNumber(row, "startPhaseSeconds", motion.startPhaseSeconds);

		/* 주기가 0인 순환 모션은 매 프레임 주기로 나누는 샘플링 식을 계산할 수 없다. */
		if ((MAP_SELF_MOTION_KIND::ROTATION_CYCLIC == motion.kind ||
			 MAP_SELF_MOTION_KIND::LOCATION_CYCLIC == motion.kind) &&
			motion.cycleSeconds <= 0.f)
		{
			continue;
		}

		MAP_RUNTIME_SELF_MOTION_ENTRY entry{};
		entry.motion = motion;
		entry.placementIndex = placedIter->second;

		const MAP_PLACEMENT_RECORD& record = placements[placedIter->second].record;
		entry.basePosition = record.position;
		entry.baseRotation = record.rotationQuaternion;
		outMotions.push_back(entry);
	}

	return true;
}

// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
bool_t CMapAssetManager::Load_SelfMotions()
{
	m_fSelfMotionElapsedSeconds = 0.f;
#ifdef _DEBUG
	m_bDebugSelfMotionPaused = false;
	m_fDebugSelfMotionRate = 1.f;
	Reset_DebugLowPolyPreview();
	++m_iDebugRuntimeGeneration;
#endif
	m_SelfMotions.clear();

	const auto& areaId = m_Catalog.Get_AreaId();

	if (areaId.empty() || m_Placements.empty())
	{
		return true;
	}

	// 별도 모션을 게시하지 않은 맵은 정적 배치를 그대로 사용한다.
	const auto path = CMapAssetCatalog::Get_MapDataRoot() / (areaId + ".mapmotions.json");
	error_code error;

	if (!std::filesystem::exists(CRuntimeDocument::Get_MapLayerPath(path), error))
	{
		return !error;
	}

	DATA_JSON_VALUE root;

	// 판단 1. Parse_SelfMotionRows도 root를 사용하므로 먼저 Load_MapLayer의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CRuntimeDocument::Load_MapLayer(path, root))
	{
		return false;
	}

	return Parse_SelfMotionRows(root, m_Placements, m_SelfMotions);
}

// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
bool_t CMapAssetManager::Read_SelfMotions(
	const string& areaId,
	const vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
	vector<MAP_RUNTIME_SELF_MOTION_ENTRY>& outMotions)
{
	outMotions.clear();

	if (areaId.empty() || placements.empty())
	{
		return true;
	}

	const std::filesystem::path path =
		CProjectDataRoot::Resolve(std::filesystem::path("Maps") / "Authoring" / areaId / (areaId + ".mapmotions.json"));
	error_code existsError{};

	/* 대부분의 Area는 자체 모션을 저작하지 않으므로 파일이 없어도 정상이다. */
	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (path.empty() || !std::filesystem::is_regular_file(path, existsError) || existsError)
	{
		return true;
	}

	ifstream input(path, std::ios::binary);

	if (!input.is_open())
	{
		return false;
	}

	const string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	input.close();

	DATA_JSON_VALUE root{};
	string parseError;

	// 판단 2. Parse_SelfMotionRows도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) || !root.Is_Object())
	{
		return false;
	}

	return Parse_SelfMotionRows(root, placements, outMotions);
}

// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
void CMapAssetManager::Sample_SelfMotions(
	const vector<MAP_RUNTIME_SELF_MOTION_ENTRY>& motions,
	const f32_t elapsedSeconds,
	const uint32_t levelIndex,
	const CMapAssetCatalog& catalog,
	unordered_map<string, shared_ptr<Engine::CModel>>& modelCache,
	vector<MAP_RUNTIME_PLACED_ENTRY>& placements)
{
	if (motions.empty() || !std::isfinite(elapsedSeconds))
	{
		return;
	}

	// MotionArr에는 이동·회전이나 여러 축이 함께 올 수 있다.
	// 배치마다 저작 기준 자세를 한 번 복원한 뒤 해당 행들의 변환을 합성한다.
	unordered_map<size_t, MAP_PLACEMENT_RECORD> sampledPlacements;
	sampledPlacements.reserve(motions.size());

	for (const MAP_RUNTIME_SELF_MOTION_ENTRY& entry : motions)
	{
		// 판단 1. entry.placementIndex를 placements의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (entry.placementIndex >= placements.size())
		{
			continue;
		}

		MAP_RUNTIME_PLACED_ENTRY& placed = placements[entry.placementIndex];
		const MAP_SELF_MOTION& motion = entry.motion;
		const f32_t time = elapsedSeconds + motion.startPhaseSeconds;

		f32_t amount = 0.f;

		switch (motion.kind)
		{
		case MAP_SELF_MOTION_KIND::ROTATION_CYCLIC:
		case MAP_SELF_MOTION_KIND::LOCATION_CYCLIC:
			amount = motion.range * std::sin(6.283185307f * time / motion.cycleSeconds);
			break;
		case MAP_SELF_MOTION_KIND::ROTATION_ACYCLIC:
		case MAP_SELF_MOTION_KIND::LOCATION_ACYCLIC:
			/* 주기가 없는 회전은 range를 초당 회전량으로 사용한다.
			   왕복하지 않고 계속 도는 원본 동작을 유지한다. */
			amount = motion.range * time;
			break;
		default:
			continue;
		}

		// 판단 2. amount가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(amount))
		{
			continue;
		}

		auto sampledIter = sampledPlacements.find(entry.placementIndex);

		// 판단 3. sampledPlacements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 base.position에 entry.basePosition 값을 저장한다.
		if (sampledIter == sampledPlacements.end())
		{
			MAP_PLACEMENT_RECORD base = placed.record;
			base.position = entry.basePosition;
			base.rotationQuaternion = entry.baseRotation;
			sampledIter = sampledPlacements.emplace(entry.placementIndex, base).first;
		}

		MAP_PLACEMENT_RECORD& sampled = sampledIter->second;
		const bool_t isRotation = MAP_SELF_MOTION_KIND::ROTATION_CYCLIC == motion.kind ||
								  MAP_SELF_MOTION_KIND::ROTATION_ACYCLIC == motion.kind;

		if (isRotation)
		{
			const f32_t radians = XMConvertToRadians(amount);
			const vector_t axis = MAP_SELF_MOTION_AXIS::X == motion.axis
									  ? XMVectorSet(1.f, 0.f, 0.f, 0.f)
									  : (MAP_SELF_MOTION_AXIS::Y == motion.axis ? XMVectorSet(0.f, 1.f, 0.f, 0.f)
																				: XMVectorSet(0.f, 0.f, 1.f, 0.f));
			const vector_t swing = XMQuaternionRotationAxis(axis, radians);
			const vector_t base = XMVectorSet(
				sampled.rotationQuaternion.x,
				sampled.rotationQuaternion.y,
				sampled.rotationQuaternion.z,
				sampled.rotationQuaternion.w);

			XMStoreFloat4(&sampled.rotationQuaternion, XMQuaternionNormalize(XMQuaternionMultiply(base, swing)));
		}
		else
		{
			float3_t offset = sampled.position;

			if (MAP_SELF_MOTION_AXIS::X == motion.axis)
			{
				offset.x += amount;
			}
			else if (MAP_SELF_MOTION_AXIS::Y == motion.axis)
			{
				offset.y += amount;
			}
			else
			{
				offset.z += amount;
			}

			sampled.position = offset;
		}
	}

	for (auto& sampledEntry : sampledPlacements)
	{
		MAP_RUNTIME_PLACED_ENTRY& placed = placements[sampledEntry.first];
		MAP_PLACEMENT_RECORD& sampled = sampledEntry.second;

		// 판단 4. placed.object의 참조를 얻은 경우에만 멤버 Set_PlacementTransform에 접근한다.
		if (nullptr != placed.object)
		{
			placed.object->Set_PlacementTransform(sampled.position, sampled.rotationQuaternion, sampled.signedScale);
			placed.record.position = sampled.position;
			placed.record.rotationQuaternion = sampled.rotationQuaternion;
		}
		// 판단 4-1. placed.batch의 참조를 얻은 경우에만 멤버 Update_Instance에 접근한다.
		else if (nullptr != placed.batch)
		{
			// 판단 4-1-1. 자체 모션은 변환을 소유하고 시퀀스나 아레나가 가시성을 정한다. 저작 레코드로
			// 재구성할 때 숨긴 배치가 다시 드러나지 않도록 현재 가시성을 유지한다.
			if (!Try_GetRuntimeVisible(placed, sampled.visible))
			{
				continue;
			}

			const MAP_ASSET_ENTRY* asset = catalog.Find(sampled.assetId);

			// 판단 4-1-2. asset의 멤버 prototypeTag에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (nullptr == asset)
			{
				continue;
			}

			auto modelIter = modelCache.find(sampled.assetId);

			if (modelIter == modelCache.end())
			{
				modelIter = modelCache
								.emplace(
									sampled.assetId,
									dynamic_pointer_cast<Engine::CModel>(
										CGameInstance::Get().Clone_Prototype(levelIndex, asset->prototypeTag)))
								.first;
			}

			FMapStaticInstance instance{};

			if (nullptr != modelIter->second &&
				SUCCEEDED(Build_StaticInstance(*asset, modelIter->second, sampled, instance)) &&
				SUCCEEDED(placed.batch->Update_Instance(sampled.placementId, instance)))
			{
				placed.record.position = sampled.position;
				placed.record.rotationQuaternion = sampled.rotationQuaternion;
			}
		}
	}
}

// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_MapPresentation
void CMapAssetManager::Update_SelfMotions(const f32_t fTimeDelta)
{
	// 판단 1. m_bDebugSelfMotionPaused 조건이 켜진 경우 이 단계에서 반환한다. Sample_SelfMotions에 m_SelfMotions, m_fSelfMotionElapsedSeconds, m_iLevelIndex를 인자로 전달한다.
	if (m_SelfMotions.empty() || !std::isfinite(fTimeDelta) || fTimeDelta < 0.f)
	{
		return;
	}

	float rate = 1.f;
#ifdef _DEBUG
	if (m_bDebugSelfMotionPaused)
	{
		return;
	}
	rate = m_fDebugSelfMotionRate;
#endif
	m_fSelfMotionElapsedSeconds = std::fmod(m_fSelfMotionElapsedSeconds + fTimeDelta * rate, SELF_MOTION_WRAP_SECONDS);
	Sample_SelfMotions(
		m_SelfMotions,
		m_fSelfMotionElapsedSeconds,
		m_iLevelIndex,
		m_Catalog,
		m_SelfMotionModels,
		m_Placements);
}
#ifdef _DEBUG
// 대표 호출 위치 · WorldSceneTool_Animation.cpp의 CWorldSceneTool::Stop_SelfMotionPreview
// paused 값을 m_bDebugSelfMotionPaused에 기록한다.
void CMapAssetManager::Debug_SetSelfMotionPlayback(bool paused, float rate)
{
	if (!std::isfinite(rate) || rate < 0.f || rate > 8.f)
	{
		return;
	}

	m_bDebugSelfMotionPaused = paused;
	m_fDebugSelfMotionRate = rate;
}

// 대표 호출 위치 · WorldSceneTool_Animation.cpp의 CWorldSceneTool::Stop_SelfMotionPreview
// seconds가 유한하지 않은 경우 또는 seconds 값이 0.f 미만인 경우 이 단계에서 반환한다. Sample_SelfMotions에 m_SelfMotions, m_fSelfMotionElapsedSeconds, m_iLevelIndex를 인자로 전달한다.
void CMapAssetManager::Debug_SeekSelfMotions(float seconds)
{
	if (!std::isfinite(seconds) || seconds < 0.f)
	{
		return;
	}

	m_fSelfMotionElapsedSeconds = std::fmod(seconds, SELF_MOTION_WRAP_SECONDS);
	Sample_SelfMotions(
		m_SelfMotions,
		m_fSelfMotionElapsedSeconds,
		m_iLevelIndex,
		m_Catalog,
		m_SelfMotionModels,
		m_Placements);
}
#endif

#ifdef _DEBUG
// 대표 호출 위치 · Level_Bern.h의 CLevel_Bern::Rebase_MapAuthoringSelfMotions
void CMapAssetManager::Rebase_AuthoringSelfMotions(const vector<MAP_PLACEMENT_RECORD>& records)
{
	unordered_map<uint64_t, const MAP_PLACEMENT_RECORD*> authored;

	for (const auto& record : records)
	{
		authored.emplace(record.placementId, &record);
	}

	unordered_map<uint64_t, size_t> live;

	for (size_t index = 0; index < m_Placements.size(); ++index)
	{
		live.emplace(m_Placements[index].record.placementId, index);
	}

	for (auto& motion : m_SelfMotions)
	{
		const auto source = authored.find(motion.motion.placementId);
		const auto placement = live.find(motion.motion.placementId);

		// 판단 1. authored의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (source == authored.end() || placement == live.end())
		{
			// 삭제한 배치를 Reload에서 복원할 수 있도록 모션 정의를 보관한다.
			// 배치 ID가 돌아올 때까지 샘플러는 유효 범위 밖의 인덱스를 건너뛴다.
			motion.placementIndex = static_cast<size_t>(-1);
			continue;
		}

		motion.placementIndex = placement->second;
		motion.basePosition = source->second->position;
		motion.baseRotation = source->second->rotationQuaternion;
	}
}
#endif

NS_END
