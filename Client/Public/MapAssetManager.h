#pragma once

#include "Client_Defines.h"
#include "Loading_MapCatalog.h"
#include "Loading_MapScope.h"
#include "MapDataFormat.h"
#include "MapStaticBatchObject.h"
#include "MapStaticChunkObject.h"
#include "MapGeometryDiagnostics.h"

NS_BEGIN(Engine)

class CModel;

NS_END

NS_BEGIN(Client)

class CMapAssetObject;
class CMapGpuScene;
struct CLIENT_LEVEL_DESCRIPTOR;

// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play에서 지역 선언에 쓰고, WorldSceneTool.cpp의 MapModel에서 매개변수로 받는다.
struct MAP_RUNTIME_PLACED_ENTRY
{
	MAP_PLACEMENT_RECORD record;
	wstring layerTag;
	shared_ptr<CMapAssetObject> object;
	shared_ptr<CMapStaticBatchObject> batch;
};

/* 원본 스테이지의 EFActorMotion 한
   항목이다. 시작·종료 이벤트가 없어 맵을 로드한 동안
   배치의 축을 따라 계속 움직인다. 트리거나 시퀀스
   없이 배치마다 다른 위상에서 시작하므로 같은
   카드가 줄지어 있어도 물결처럼 차례로 움직인다. */
enum class MAP_SELF_MOTION_KIND : uint8_t
{
	ROTATION_CYCLIC,
	ROTATION_ACYCLIC,
	LOCATION_CYCLIC,
	LOCATION_ACYCLIC,
};

enum class MAP_SELF_MOTION_AXIS : uint8_t
{
	X,
	Y,
	Z,
};

// MAP_RUNTIME_SELF_MOTION_ENTRY가 motion 멤버로 함께 보관하는 상태다. placementId, kind 값은 이 멤버에 속한다.
struct MAP_SELF_MOTION
{
	uint64_t placementId = {};
	MAP_SELF_MOTION_KIND kind = MAP_SELF_MOTION_KIND::ROTATION_CYCLIC;
	MAP_SELF_MOTION_AXIS axis = MAP_SELF_MOTION_AXIS::X;
	/* 왕복 한 주기의 초 단위 시간이다. 비주기 동작에서
	   원본에 주기가 없으면 0을 저장한다. */
	f32_t cycleSeconds = 0.f;
	/* 회전의 범위는 도, 평행이동의 범위는 미터 단위다. */
	f32_t range = 0.f;
	f32_t startPhaseSeconds = 0.f;
};

// CMapAssetManager::Sample_SelfMotions(MapAssetManager.cpp)가 motions로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct MAP_RUNTIME_SELF_MOTION_ENTRY
{
	MAP_SELF_MOTION motion;
	/* 진동을 계산할 기준 배치 자세를 한 번 보관한다. 다시 재생할
	   때 이전 프레임의 변위를 기준 자세에 누적하지 않는다. */
	float3_t basePosition = {};
	float4_t baseRotation = float4_t(0.f, 0.f, 0.f, 1.f);
	size_t placementIndex = 0u;
};

// STAGE_SCENE가 batches의 원소로 보관한다. 한 원소에는 assetId, mirrored 값이 함께 들어간다.
struct MAP_RUNTIME_STATIC_BATCH_ENTRY
{
	string assetId;
	bool_t mirrored = false;
	shared_ptr<CMapStaticBatchObject> object;
};

#ifdef _DEBUG
// 피킹 시점의 식별자와 맞은 위치만 복사한다. 배치가 다시 로드되어도 결과에 런타임 포인터가 남지 않는다.
// WorldSceneTool.cpp의 CWorldSceneTool::Select_Map에서 지역 선언에 쓰고, CWorldSceneTool::Complete_MapPick에서 매개변수로 받는다.
struct MAP_WORLD_MESH_PICK
{
	uint64_t placementId = 0u;
	uint32_t meshIndex = 0u;
	float3_t hitPosition{};
	string areaId, sourcePlacementId, sourceLevel, assetId, modelAssetId, materialName;
};

// Service의 GPU 후보를 world glue가 stable placement ID로 연결한다. 포인터는 저장 ID가 아니다.
// WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails에서 지역 선언에 쓰는 형식이다.
struct MAP_DEBUG_LOW_POLY_PREVIEW_ENTRY
{
	uint64_t placementId = 0u;
	string assetId;
	shared_ptr<Engine::CModel> candidateModel;
	array<uint8_t, 32> sourceGeometryPayloadSha256{};
	array<uint8_t, 32> sourceGeometryMetadataIdentitySha256{};
};

// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ApplyFloorSwap에서 참조하는 자료형이다.
struct MAP_DEBUG_PLACEMENT_PREVIEW
{
	MAP_PLACEMENT_RECORD record;
	vector<Engine::MODEL_MATERIAL_OVERRIDE> materialOverrides;
};
#endif

class CMapAssetManager final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CMapAssetManager& operator=(const CMapAssetManager&) = delete;

	enum class AREA_LOAD_RESULT : uint8_t
	{
		READY,
		PLACEMENTS_FAILED,
		SELF_MOTIONS_FAILED
	};

	// 등록된 레벨은 로더와 같은 Area·범위에 배치한다. 무비 배경은 아래 명시적 Area 경로를 쓴다.
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	bool_t Load_Area(const CLIENT_LEVEL_DESCRIPTOR* descriptor);
	// 베른·발탄은 모션 문서가 잘못되면 새 배치를 해제한다. 파일이 없는 Area는 정적 맵으로 성공한다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize (반환값을 mapLoad에 저장)
	AREA_LOAD_RESULT Load_AreaWithSelfMotions(const CLIENT_LEVEL_DESCRIPTOR* descriptor);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Load_ClassCinematicBackgrounds
	bool_t Load_Area(
		uint32_t levelIndex,
		const string& areaId,
		const MAP_LOAD_SCOPE& loadScope = {},
		uint64_t chunkGpuByteBudget = CMapStaticChunkObject::DefaultGpuByteBudget);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
	void Clear();
	// Bern과 CharacterSelect가 소유한 각 runtime에서 프레임당 한 번 호출한다. 임시 숨김 중에도 재질 clock은 유지한다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update
	void Advance_StaticBatchFrame(f32_t fTimeDelta);

public:
	// 컷신 동안만 바뀌는 배치 표시와 거리 컬링
	// 입장 컷신 소유권에만 묶인 가역 선택이다. 끝날 때 준비된 batch만 원본으로 복귀한다.
	void Set_CutsceneGeometryEnabled(bool enabled);
	// F1 비교는 원본 재질을 보존하며 모든 적격 정적 맵의 선택만 전환한다.
	// Level의 mode/결합 허용을 같은 frame에 확정한다. 기본 false는 기존 명시 비교를 보존한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Clear_EntranceGeometryOverrides (mode에 Engine::MESH_LOD_PREVIEW_MODE::AUTO 전달)
	void Set_CutsceneGeometryPreviewMode(Engine::MESH_LOD_PREVIEW_MODE mode, bool allowHlodWithLowPoly = false);
	// Level이 확정한 성 배치만 선택한다. AUTO는 기존 LOD/HLOD, PROXY는 설치된 색상
	// 대체, HIDDEN은 그림자/가림자까지 제외하는 비용 상한 진단이다. 저작 옵션은 바꾸지 않는다.
	enum class CUTSCENE_TARGETED_GEOMETRY_MODE : uint8_t
	{
		AUTO,
		PROXY,
		HIDDEN,
	};
	// Begin_CutsceneTargetedGeometry에 넘길 대상 한 건이다. 배치 인스턴스 ID와 참조한 에셋 ID를 함께 전달한다.
	struct CUTSCENE_TARGETED_GEOMETRY_TARGET final
	{
		uint64_t placementId = 0u;
		string assetId;
	};
	// 컷신 대상 기하 처리의 모드와 대상·해석·프록시 준비 수를 보관한다. Get_CutsceneTargetedGeometryStats가 마지막 집계를 반환한다.
	struct CUTSCENE_TARGETED_GEOMETRY_STATS final
	{
		bool_t active = false;
		CUTSCENE_TARGETED_GEOMETRY_MODE mode = CUTSCENE_TARGETED_GEOMETRY_MODE::AUTO;
		uint32_t targetCount = 0u;
		uint32_t resolvedCount = 0u;
		uint32_t preparedProxyCount = 0u;
		uint32_t unavailableProxyCount = 0u;
		// 선택 수는 마지막 완료 화면의 가시 픽셀이 아닌 현재 frame의 CPU 선택이다.
		uint32_t selectedProxyCount = 0u;
		uint32_t hiddenCount = 0u;
		uint64_t selectionFrame = 0u;
		uint64_t revision = 0u;
	};
	// main thread의 Level Update에서 호출한다. 전체 identity/owner 검증과 할당을 마친 뒤
	// 교체하며 준비 실패는 기존 lease를 보존한다. package 없는 대상도 정상 원본 fallback이다.
	bool_t Begin_CutsceneTargetedGeometry(
		span<const CUTSCENE_TARGETED_GEOMETRY_TARGET> targets, CUTSCENE_TARGETED_GEOMETRY_MODE mode);
	bool_t Set_CutsceneTargetedGeometryMode(CUTSCENE_TARGETED_GEOMETRY_MODE mode);
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Clear_EntranceGeometryOverrides
	void End_CutsceneTargetedGeometry();
	CUTSCENE_TARGETED_GEOMETRY_STATS Get_CutsceneTargetedGeometryStats() const;

	// 컷신 거리 컬링의 활성·숨김 상태, 집계한 대상 수와 가장 가까운 거리를 보관해 호출 측이 적용 결과를 확인하게 한다.
	struct CUTSCENE_DISTANCE_CULL_STATS final
	{
		bool_t active = false;
		bool_t hidden = false;
		uint32_t targetCount = 0u;
		f32_t nearestDistance = 0.f;
		// 전체 맵은 각 배치 경계를 따로 판정한다. hiddenCount는 거리 규칙상 숨긴 대상 수이며
		// 실제 draw 수가 아니다. 같은 개수라도 대상 집합이 바뀌면 visibilityRevision이 증가한다.
		bool_t perPlacement = false;
		uint32_t hiddenCount = 0u;
		uint32_t skippedCount = 0u;
		uint64_t visibilityRevision = 0u;
		f32_t appliedHideDistance = 0.f;
		f32_t appliedRevealDistance = 0.f;
	};
	// Level은 대상 stable ID와 현재 컷신 eye만 전달한다. 일반 LOD·저작 Visible은 바꾸지 않는다.
	// 두 Begin은 같은 lease를 소유한다. 이전 범위를 먼저 복원하며 준비 실패는 false/비활성이다.
	bool_t Begin_CutsceneDistanceCull(span<const uint64_t> placementIds);
	// 고정 placement의 rest/model AABB를 준비한다. sky/이동/골격 animation/morph는 제외한다.
	// 물·투명·지형·shader wind/native 재질도 포함한다. 픽셀 변위의 최대 경계 보증은 아니다.
	// 제외된 행은 skippedCount로 알리며 bounds에 임의 거리 여유를 더하지 않는다.
	bool_t Begin_CutsceneMapDistanceCull();
	void Update_CutsceneDistanceCull(const float3_t& camera, f32_t hideDistance, f32_t revealDistance);
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Clear_EntranceGeometryOverrides
	void End_CutsceneDistanceCull();
	// 이 객체에 저장된 m_CutsceneDistanceCullStats 값을 반환한다.
	CUTSCENE_DISTANCE_CULL_STATS Get_CutsceneDistanceCullStats() const
	{
		return m_CutsceneDistanceCullStats;
	}
	// 기존 Profiler export가 현재 Level의 준비 결과만 복사한다. historical frame 성공을 뜻하지 않는다.
	// 직접 호출 · CProfilerTool::Sample_Context(ProfilerTool.cpp)
	const shared_ptr<const MAP_COLOR_PROXY_PREPARATION_DIAGNOSTICS>& Get_ColorProxyPreparationDiagnostics() const
	{
		return m_ColorProxyPreparation;
	}
	// Profiler controller가 표본 render 직전/직후 호출한다. main thread 전용이며
	// End는 기존 렌더 결과만 복사하고 visibility/claim 준비를 새로 실행하지 않는다.
	void Begin_GeometryDiagnosticFrame() noexcept;
	MAP_GEOMETRY_DIAGNOSTIC_SNAPSHOT End_GeometryDiagnosticFrame(float minDistance, float maxDistance);
	void Cancel_GeometryDiagnosticFrame() noexcept;
	// 소유 객체의 m_ChunkBuildStats에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CWorldSceneTool::Render(WorldSceneTool.cpp)
	const MAP_CHUNK_BUILD_STATS& Get_ChunkBuildStats() const
	{
		return m_ChunkBuildStats;
	}
	// 소유 객체의 m_ChunkPolicy에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_WorldLevelTool(WorldLevelAuthoring.cpp)
	const shared_ptr<MAP_CHUNK_POLICY>& Get_ChunkPolicy() const
	{
		return m_ChunkPolicy;
	}

public:
	// 이동 표면과 편집기 선택
	/* 렌더 피킹 타깃 없이 LOD0 삼각형과 배치의 현재 가시성·변환을
	   사용해 CPU에서 이동 표면을 찾는다. 셰이더의 알파·정점
	   변위와 렌더 LOD의 픽셀 피복은 검사하지 않는다. 맞은 곳이
	   없으면 outPosition과 호출자의 현재 이동을 그대로 둔다. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize 내부 람다
	bool_t Try_PickMovementSurface(
		const float3_t& rayOrigin, const float3_t& rayDirection, float3_t& outPosition) const;

#ifdef _DEBUG
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldMeshInspectionInput
	bool_t Try_PickInspectionSurface(
		const float3_t& rayOrigin, const float3_t& rayDirection, MAP_WORLD_MESH_PICK& outSelection) const;
	// live Level과 독립 MapTool이 같은 LOD0 피킹을 사용한다. 컨테이너는 호출 동안만 차용한다.
	// miss/무효 입력은 기존 선택을 보존하고 결과에는 stable ID만 기록한다.
	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PickExistingModel
	static bool_t Try_PickInspectionSurface(
		const CMapAssetCatalog& catalog,
		span<const MAP_RUNTIME_PLACED_ENTRY> placements,
		span<const MAP_RUNTIME_STATIC_BATCH_ENTRY> batches,
		const float3_t& rayOrigin,
		const float3_t& rayDirection,
		MAP_WORLD_MESH_PICK& outSelection);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	vector<MAP_CHUNK_DEBUG_ROW> Get_ChunkDebugRows() const;
#endif

	// 소유 객체의 m_Catalog에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CCharacterSelectShowcase::Show(CharacterSelectShowcase.cpp)
	const CMapAssetCatalog& Get_Catalog() const
	{
		return m_Catalog;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_Bern::Initialize(Level_Bern.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}
	// 소유 객체의 m_Placements에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Read_Config(CharacterSelectShowcase.cpp)
	const vector<MAP_RUNTIME_PLACED_ENTRY>& Get_Placements() const
	{
		return m_Placements;
	}
	/* 월드 시퀀스 같은 표현 시스템은 샘플링한
	   변환과 가시성만 현재 배치에 쓴다. 배치
	   집합의 소유권은 이 런타임에 있다. */
	// 직접 호출 · CEffectAuthoringSequencer::Select_MaharakaWorldEffect(EffectAuthoringSequencer.cpp)
	vector<MAP_RUNTIME_PLACED_ENTRY>& Get_MutablePlacements();
#ifdef _DEBUG
	// 대표 호출 위치 · Level_Bern.h의 CLevel_Bern::Rebase_MapAuthoringSelfMotions
	void Rebase_AuthoringSelfMotions(const vector<MAP_PLACEMENT_RECORD>& records);
	// 직접 호출 · CLevel_Bern::Get_MapAuthoringBatches(Level_Bern.h)
	// true 값을 m_bStaticBatchCountersDirty에 기록한다.
	vector<MAP_RUNTIME_STATIC_BATCH_ENTRY>& Get_AuthoringBatches()
	{
		m_bStaticBatchCountersDirty = true;
		return m_StaticBatches;
	}
#endif
	/* 확정된 카탈로그의 <AreaId>.mapmotions.json을 현재 배치에 연결한다. 자체
	   모션을 저작하지 않은 Area에는 파일이 없어도 로드에 성공한다. */
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	bool_t Load_SelfMotions();
	/* 맵 편집기처럼 배치 목록을 직접 소유하는 호출자도
	   같은 바인딩을 써서 편집 중인 배치의 기본
	   모션을 확인할 수 있다. */
	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	static bool_t Read_SelfMotions(
		const string& areaId,
		const vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		vector<MAP_RUNTIME_SELF_MOTION_ENTRY>& outMotions);
	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	static void Sample_SelfMotions(
		const vector<MAP_RUNTIME_SELF_MOTION_ENTRY>& motions,
		f32_t elapsedSeconds,
		uint32_t levelIndex,
		const CMapAssetCatalog& catalog,
		unordered_map<string, shared_ptr<Engine::CModel>>& modelCache,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements);
	/* 바인딩된 모션을 진행하고 샘플링한 자세를 각 배치에
	   쓴다. 같은 배치를 구동하는 시퀀스는 뒤에서 변환을 쓰므로
	   재생 중에는 시퀀스 자세가 보인다. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_MapPresentation
	void Update_SelfMotions(f32_t fTimeDelta);
	// 대표 호출 위치 · WorldSceneTool_Animation.cpp의 CWorldSceneTool::Begin_SelfMotionPreview
	// m_SelfMotions.size에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	size_t Get_SelfMotionCount() const
	{
		return m_SelfMotions.size();
	}
	/* float 시간의 정밀도를 유지하도록 누적 시간을 되감는다. 두 저작
	   주기의 공배수에서 되감아 경계 양쪽의 자세가 이어진다. */
	static constexpr f32_t SELF_MOTION_WRAP_SECONDS = 840.f;
#ifdef _DEBUG
	// 호출 위치 · WorldSceneTool_Animation.cpp의 CWorldSceneTool::Begin_SelfMotionPreview
	// m_fSelfMotionElapsedSeconds에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	float Debug_GetSelfMotionTime() const
	{
		return m_fSelfMotionElapsedSeconds;
	}
	// 호출 위치 · WorldSceneTool_Animation.cpp의 CWorldSceneTool::Begin_SelfMotionPreview
	// 현재 m_bDebugSelfMotionPaused 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Debug_IsSelfMotionPaused() const
	{
		return m_bDebugSelfMotionPaused;
	}
	// 호출 위치 · WorldSceneTool_Animation.cpp의 CWorldSceneTool::Begin_SelfMotionPreview
	// m_fDebugSelfMotionRate에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	float Debug_GetSelfMotionRate() const
	{
		return m_fDebugSelfMotionRate;
	}
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Host
	// m_iDebugRuntimeGeneration에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	uint64_t Debug_GetRuntimeGeneration() const
	{
		return m_iDebugRuntimeGeneration;
	}
	void Debug_SetSelfMotionPlayback(bool paused, float rate);
	void Debug_SeekSelfMotions(float seconds);
#endif

	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Ready_Layer_Camera
	bool_t Try_Get_PlacementBounds(float3_t& outMinimum, float3_t& outMaximum) const;

public:
	// 배치 문서와 Loader 준비본
	// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
	static bool_t Read_Placements(
		const CMapAssetCatalog& catalog, vector<MAP_PLACEMENT_RECORD>& outRecords, string& outStatus);
	// 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
	static void Apply_LoadScope(
		const CMapAssetCatalog& catalog, const MAP_LOAD_SCOPE& loadScope, vector<MAP_PLACEMENT_RECORD>& records);
	// 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
	static void Discard_LoadStage(const string& areaId);
	// 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
	static void Cache_LoadStage(
		const string& areaId,
		const MAP_LOAD_SCOPE& loadScope,
		const CMapAssetCatalog& catalog,
		const vector<MAP_PLACEMENT_RECORD>& records);
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Prepare_AreaLoad
	static bool_t Try_GetCachedLoadStage(
		const string& areaId,
		const MAP_LOAD_SCOPE& loadScope,
		CMapAssetCatalog& outCatalog,
		vector<MAP_PLACEMENT_RECORD>& outRecords);

public:
	// 객체 생성, 정적 배치와 레이어 제거
	// 대표 호출 위치 · CharacterSelectShowcase.cpp의 CCharacterSelectShowcase::Show
	static bool_t Create_Placement(
		uint32_t levelIndex,
		const CMapAssetCatalog& catalog,
		const MAP_PLACEMENT_RECORD& record,
		MAP_RUNTIME_PLACED_ENTRY& outEntry,
		const MAP_FRUSTUM_CULLING_POLICY& frustumCulling = {},
		const vector<Engine::MODEL_MATERIAL_OVERRIDE>* materialOverrides = nullptr);

	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Stage_PlacementRuntime
	static bool_t Stage_PlacementRuntime(
		uint32_t levelIndex,
		const CMapAssetCatalog& catalog,
		const vector<MAP_PLACEMENT_RECORD>& records,
		vector<MAP_RUNTIME_PLACED_ENTRY>& outPlacements,
		vector<MAP_RUNTIME_STATIC_BATCH_ENTRY>& outBatches,
		const MAP_FRUSTUM_CULLING_POLICY& frustumCulling = {},
		string* outFailure = nullptr,
		bool spatialChunks = false,
		const shared_ptr<MAP_STATIC_BATCH_FRAME_STATE>& frameState = {});

	// 대표 호출 위치 · CharacterSelectShowcase.cpp의 STAGE_SCENE::~STAGE_SCENE
	static void Remove_PlacementRuntime(
		uint32_t levelIndex,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		vector<MAP_RUNTIME_STATIC_BATCH_ENTRY>& batches);

	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_StopCompositionWorldPreview (visible에 row->second 전달)
	static bool_t Set_RuntimeVisible(MAP_RUNTIME_PLACED_ENTRY& entry, bool_t visible);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play (outVisible에 baseline.restoreRuntimeVisible 전달)
	static bool_t Try_GetRuntimeVisible(const MAP_RUNTIME_PLACED_ENTRY& entry, bool_t& outVisible);
	/* 컷신 무대가 일시적으로 배치를 가리는 상태다. 게임플레이가 정한 가시성은
	   별도로 보존하므로 suppressed가 false가 되면 그 상태로 돌아간다. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Apply_CinematicSurroundings
	static bool_t Set_RuntimeSuppressed(MAP_RUNTIME_PLACED_ENTRY& entry, bool_t suppressed);
	/* 맵 도구에서 카메라로 확인하는 동안만 표시를 조정한다. 저작 가시성과
	   컷신 무대의 숨김 상태를 보존한다. */
	static bool_t Set_RuntimeCameraPreviewSuppressed(MAP_RUNTIME_PLACED_ENTRY& entry, bool_t suppressed);
#ifdef _DEBUG
	/* 일반 CMapAssetObject를 먼저 준비해 두고 재질과
	가시성 적용이 모두 성공하면 원래 배치 순서로 확정한다. */
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ApplyFloorSwap
	bool_t Replace_DebugPlacementPreview(
		const vector<MAP_DEBUG_PLACEMENT_PREVIEW>& previews,
		const vector<string>& hiddenSourcePlacementIds,
		string& outStatus);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ResetFloorSwap
	bool_t Clear_DebugPlacementPreview(string& outStatus);
	// main-thread 명령. 전체 generation/ID/geometry 검증 및 배열 준비 후에만 기존 lease를 교체한다.
	// generation은 load 소유권, lease는 같은 map 안의 비교 선택 소유권을 구분한다.
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
	bool_t Replace_DebugLowPolyPreview(
		uint64_t runtimeGeneration,
		const vector<MAP_DEBUG_LOW_POLY_PREVIEW_ENTRY>& entries,
		bool useCandidate,
		uint64_t& outLease,
		string& outStatus);
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
	bool_t Set_DebugLowPolyPreviewMode(
		uint64_t runtimeGeneration, uint64_t lease, bool useCandidate, string& outStatus);
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Stop_ModelLowPolyPreview
	bool_t Clear_DebugLowPolyPreview(uint64_t runtimeGeneration, uint64_t lease, string& outStatus);
	/* 디버그 표현은 원본에서 함께 저작한 배치를 안정적인 sourceLevel로
	찾는다. 벡터 순번과 프로토타입은 조회 식별자로 노출하지 않는다. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Set_ReferencePhaseProxyVisible
	bool_t Set_DebugSourceLevelVisible(const string& sourceLevel, bool_t visible, size_t expectedPlacementCount);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Set_ReferencePhaseProxyVisible
	bool_t Restore_DebugSourceLevelVisibility(const string& sourceLevel, size_t expectedPlacementCount);
#endif

public:
	// 프로토타입 모델과 월드 변환
	// 호출 위치 · MapTool_Helpers.cpp의 MapToolDetail::IsBatchEligible
	static bool_t Is_BatchEligible(const MAP_ASSET_ENTRY& asset);

	// 대표 호출 위치 · MapTool_Helpers.cpp의 MapToolDetail::BuildStaticInstance
	static HRESULT Build_StaticInstance(
		const MAP_ASSET_ENTRY& asset,
		const shared_ptr<Engine::CModel>& model,
		const MAP_PLACEMENT_RECORD& record,
		FMapStaticInstance& outInstance);

	/* 모델의 로컬 경계와 BOTTOM_CENTER 앵커 오프셋으로
	   배치의 S*R*T 월드 행렬을 만든다. 배치
	   인스턴스, 뷰포트 피킹, 선택 윤곽선이 같은 행렬을 써서
	   그려진 위치와 일치한다. */
	static bool_t Compute_PlacementWorld(
		const MAP_ASSET_ENTRY& asset,
		const shared_ptr<Engine::CModel>& model,
		const MAP_PLACEMENT_RECORD& record,
		float4x4_t& outWorld);
	/* 회전된 로컬 경계를 감싸는 월드 공간 AABB다. */
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Request_SelectedFocus
	static bool_t Try_Get_PlacementWorldBounds(
		const MAP_ASSET_ENTRY& asset,
		const shared_ptr<Engine::CModel>& model,
		const MAP_PLACEMENT_RECORD& record,
		float3_t& outMinimum,
		float3_t& outMaximum);
	/* 호출자가 레벨 수명 동안 에셋별 모델 복제본 하나를 보관해 경계를
	   조회한다. 복제 실패도 null로 기록해 같은 실패를 반복하지 않는다. */
	// 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Refresh_Outline
	static shared_ptr<Engine::CModel> Find_PlacementModel(
		uint32_t levelIndex,
		const CMapAssetCatalog& catalog,
		const string& assetId,
		unordered_map<string, shared_ptr<Engine::CModel>>& modelCache);
	/* 월드 피킹 위치를 포함하는 배치 중 보이는 전경 배치를 찾는다.
	   회전된 로컬 경계가 겹치면 부피가 가장 작은 배치를 고르고
	   outContainingCount에 포함한 상자 수를 돌려준다. 포함한
	   상자가 없으면 가장 가까운 경계 구를 고르고 개수는 0이다. */
	// 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Complete_Pick
	static bool_t Try_Resolve_PickedPlacement(
		uint32_t levelIndex,
		const CMapAssetCatalog& catalog,
		const vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		unordered_map<string, shared_ptr<Engine::CModel>>& modelCache,
		const float3_t& worldPoint,
		uint64_t& outPlacementId,
		size_t& outContainingCount);

	enum class PLACEMENT_TRANSFORM_RESULT
	{
		APPLIED,
		/* 준비한 배치 레코드가 검증에 실패해 기존 상태를 유지했다. */
		REJECTED,
		/* 런타임이 준비한 자세를 적용하지 못해 기존 배치 상태를 유지했다. */
		FAILED,
	};
	/* 독립 객체에는 준비한 자세를 직접 적용하고 배치 인스턴스는
	   원래 자리에서 재구성한다. 반전 여부가 바뀌면 사용하는
	   패스가 달라져 독립 객체로 옮긴다. APPLIED일 때
	   entry.record에 준비한 레코드를 확정한다. */
	// 대표 호출 위치 · ColosseumMatchStart.h의 CColosseumMatchStart::Apply_Gate
	static PLACEMENT_TRANSFORM_RESULT Apply_PlacementTransform(
		uint32_t levelIndex,
		const CMapAssetCatalog& catalog,
		MAP_RUNTIME_PLACED_ENTRY& entry,
		const MAP_PLACEMENT_RECORD& staged,
		string& outStatus);
#ifdef _DEBUG
	/* 디버그 미리보기로 캐릭터 선택 화면의 바닥 배치를 추가하거나 숨긴 동안
	   true다. 미리보기를 닫을 때까지 편집 도구는 읽기 전용이다. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Can_DebugEntranceReplay
	// m_DebugPreviewIds에 원소가 있으면 true를 반환한다.
	bool_t Has_DebugPlacementPreview() const
	{
		return !m_DebugPreviewIds.empty();
	}
#endif

	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Make_LayerTag
	static wstring Make_LayerTag(const string& sourceLevel);

private:
	// Loader와 레벨이 같은 Area를 참조하므로 준비본을 인스턴스보다 오래 유지한다.
	// 조회가 끝나면 호출자가 독립 사본을 소유한다. 레벨별 Clear에서는 다른 로딩 작업의 준비본을 지우지 않는다.
	struct MAP_LOAD_STAGE final
	{
		MAP_LOAD_SCOPE loadScope;
		CMapAssetCatalog catalog;
		vector<MAP_PLACEMENT_RECORD> records;
	};
	static bool_t Is_SameLoadScope(const MAP_LOAD_SCOPE& left, const MAP_LOAD_SCOPE& right);
	static bool_t Is_FiniteVector(const float3_t& value);

	static mutex m_LoadStageMutex;
	static unordered_map<string, MAP_LOAD_STAGE> m_LoadStages;

private:
	void Set_CutsceneColorProxyEnabled(bool enabled);
	// stable ID가 저장 계약이며 index/slot은 이 lease의 검증된 owner를 찾는 캐시뿐이다.
	// 원래 stage/distance/MapTool 상태를 복사하지 않고 이 기능 전용 overlay만 해제한다.
	struct CUTSCENE_TARGETED_TARGET_STATE final
	{
		uint64_t placementId = 0u;
		size_t placementIndex = 0u;
		uint32_t instanceSlot = UINT32_MAX;
		string assetId;
		weak_ptr<CMapAssetObject> object;
		weak_ptr<CMapStaticBatchObject> batch;
		float3_t position{};
		float3_t signedScale{};
		float4_t rotationQuaternion{};
		float4x4_t instanceWorld{};
	};
	// 컷신에서 바꾼 정적 배치의 소유자와 대상 슬롯 번호를 기록한다. 소유자는 weak_ptr로만 연결한다.
	struct CUTSCENE_TARGETED_BATCH_STATE final
	{
		weak_ptr<CMapStaticBatchObject> owner;
		vector<uint32_t> slots;
	};
	bool_t Validate_CutsceneTargetedGeometry() const;
	vector<CUTSCENE_TARGETED_TARGET_STATE> m_CutsceneTargetedTargets;
	vector<CUTSCENE_TARGETED_BATCH_STATE> m_CutsceneTargetedBatches;
	CUTSCENE_TARGETED_GEOMETRY_STATS m_CutsceneTargetedStats{};

	// main thread의 Level Update에서만 접근한다. weak owner는 교체된 새 객체에 복원값을 쓰지 않게 한다.
	// 성 묶음과 전체 맵은 이 lease 하나를 공유한다. owner/TRS 변경은 캐시 bounds를 버리고 전체 복원한다.
	struct CUTSCENE_DISTANCE_CULL_TARGET final
	{
		uint64_t placementId = 0u;
		size_t placementIndex = 0u;
		weak_ptr<CMapAssetObject> object;
		weak_ptr<CMapStaticBatchObject> batch;
		string assetId;
		float3_t position{};
		float3_t signedScale{};
		float4_t rotationQuaternion{};
		bool_t originallySuppressed = false;
		bool_t applied = false;
		float3_t minimum{};
		float3_t maximum{};
		bool_t hidden = false;
		bool_t pendingHidden = false;
	};
	// Begin에서 ID 순서와 용량을 고정한다. 매 Update/End에는 변경된 값만 채워
	// batch의 HLOD/CPU visibility/그림자 무효화를 한 번씩 수행한다.
	struct CUTSCENE_DISTANCE_CULL_BATCH final
	{
		weak_ptr<CMapStaticBatchObject> owner;
		vector<size_t> targetIndices;
		vector<pair<uint64_t, bool_t>> changes;
	};
	bool_t Prepare_CutsceneDistanceCull(span<const uint64_t> placementIds, bool_t perPlacement);
	bool_t Resolve_CutsceneDistanceCullTarget(
		const CUTSCENE_DISTANCE_CULL_TARGET& target, MAP_RUNTIME_PLACED_ENTRY*& entry);
	vector<CUTSCENE_DISTANCE_CULL_TARGET> m_CutsceneDistanceCullTargets;
	vector<CUTSCENE_DISTANCE_CULL_BATCH> m_CutsceneDistanceCullBatches;
	CUTSCENE_DISTANCE_CULL_STATS m_CutsceneDistanceCullStats{};
	float3_t m_CutsceneDistanceCullMinimum{};
	float3_t m_CutsceneDistanceCullMaximum{};

private:
	uint32_t m_iLevelIndex = ETOUI(LEVEL::END);
	// 로드 성공 때만 교체한다. 연출의 대체·숨김 요청은 현재 배치에 허용된 경우에만 받는다.
	bool m_bCutsceneProxiesAllowed = false;
	CMapAssetCatalog m_Catalog;
	vector<MAP_RUNTIME_PLACED_ENTRY> m_Placements;
	vector<MAP_RUNTIME_SELF_MOTION_ENTRY> m_SelfMotions;
	f32_t m_fSelfMotionElapsedSeconds = 0.f;
#ifdef _DEBUG
	bool m_bDebugSelfMotionPaused = false;
	float m_fDebugSelfMotionRate = 1.f;
	uint64_t m_iDebugRuntimeGeneration = 0u;
	uint64_t m_iDebugLowPolyLease = 0u;
	uint64_t m_iDebugLowPolyNextLease = 0u;
	vector<weak_ptr<CMapStaticBatchObject>> m_DebugLowPolyBatches;
	void Reset_DebugLowPolyPreview() noexcept;
	bool_t Is_DebugPreviewPlacement(uint64_t placementId) const;
	void Rollback_DebugPlacementPreview(
		const vector<size_t>& hiddenIndices,
		const vector<bool_t>& priorVisibility,
		vector<MAP_RUNTIME_PLACED_ENTRY>& staged,
		vector<MAP_RUNTIME_STATIC_BATCH_ENTRY>& batches);
#endif
	/* 배치 인스턴스 재구성에 쓸 모델 복제본을 에셋별로 보관한다.
	   진동하는 배치도 프레임마다 모델을 다시 복제할 필요가
	   없다. */
	unordered_map<string, shared_ptr<Engine::CModel>> m_SelfMotionModels;
	vector<MAP_RUNTIME_STATIC_BATCH_ENTRY> m_StaticBatches;
	vector<weak_ptr<CMapStaticBatchObject>> m_ColorProxyBatches;
	shared_ptr<const MAP_COLOR_PROXY_PREPARATION_DIAGNOSTICS> m_ColorProxyPreparation;
	shared_ptr<MAP_STATIC_BATCH_FRAME_STATE> m_StaticBatchFrame;
	shared_ptr<CMapGpuScene> m_GpuScene;
	uint64_t m_iSharedStaticBatchCount = 0u;
	uint64_t m_iSharedStaticPlacementCount = 0u;
	bool_t m_bStaticBatchCountersDirty = true;
	shared_ptr<MAP_CHUNK_POLICY> m_ChunkPolicy;
	vector<shared_ptr<CMapStaticChunkObject>> m_StaticChunks;
	MAP_CHUNK_BUILD_STATS m_ChunkBuildStats{};
	string m_Status = "Map runtime not loaded";
	MAP_FRUSTUM_CULLING_POLICY m_FrustumCulling{};
// 디버그 배치 미리보기를 교체할 때 배치 ID와 원본 ID, 기록상의 가시성과 런타임 가시성을 따로 보관한다.
#ifdef _DEBUG
	// 저작 배치와 런타임 가시성을 별도로 기억한다. 디버그 숨김을 풀 때 원래부터 숨겨져 있던 배치까지 표시하지 않게 한다.
	struct DEBUG_HIDDEN_PLACEMENT
	{
		uint64_t placementId = 0u;
		string sourcePlacementId;
		bool_t recordVisible = false;
		bool_t runtimeVisible = false;
	};
	vector<uint64_t> m_DebugPreviewIds;
	vector<DEBUG_HIDDEN_PLACEMENT> m_DebugHiddenPlacements;
#endif

public:
	// CMapAssetManager의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CLevel_CharacterSelect::Load_ClassCinematicBackgrounds(Level_CharacterSelect.cpp)에서 이 형식의 소유 객체를 생성한다.
	CMapAssetManager() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CMapAssetManager(const CMapAssetManager&) = delete;
	~CMapAssetManager();
};

NS_END
