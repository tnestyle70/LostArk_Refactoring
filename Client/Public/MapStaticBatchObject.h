#pragma once

#include "Client_Defines.h"
#include "Engine_VertexTypes.h"
#include "GameObject.h"
#include "Loading_MapCatalog.h"
#include "Loading_MapScope.h"
#include "MapGeometryDiagnostics.h"
#include "MeshLod.h"
#include "Profiler.h"

NS_BEGIN(Engine)

class CModel;
class CShader;
struct MESH_SCREEN_LOD_DESC;

NS_END

NS_BEGIN(Client)

class CMapStaticChunkObject;
class CMapGpuScene;
class CMapStaticProxyBaker;
struct MAP_CHUNK_CLAIM;

// One level-owned clock replaces per-object Update/Late callbacks for static batches.
// MapGpuScene.cpp의 CMapGpuScene::Create에서 참조하는 자료형이다.
struct MAP_STATIC_BATCH_FRAME_STATE final
{
	f32_t elapsedTime = 0.f;
	uint64_t frameNumber = 0u;
	// 로드 소유자가 확정하는 불변 admission이다. Movie는 공간/LOD 경로만 재사용하고
	// 베른의 거리 기반 소품 숨김을 CPU와 GPU 모두 적용하지 않는다.
	bool distanceCullingAllowed = true;
	// 베른 입장 카메라 소유자가 main thread에서 설정한다. 저작 옵션이 아니다.
	bool colorProxyEnabled = false;
	// Runtime의 대상 lease가 활성인 동안 atlas 선택을 instance의 stable ID 집합으로 제한한다.
	bool cutsceneTargetFilterEnabled = false;
	// 원본 재질을 유지하는 geometry 비교다. atlas 대체 요청과 독립이다.
	Engine::MESH_LOD_PREVIEW_MODE meshLodPreviewMode = Engine::MESH_LOD_PREVIEW_MODE::AUTO;
	// Level의 명시 저폴리 비교에서만 native HLOD를 추가 허용한다. 원본 비교와 atlas는 제외한다.
	bool meshLodPreviewHlodEnabled = false;
	// 최종 카메라의 반복 호출은 같은 batch의 이전 기여를 치환한다. 개별 instance 저장·할당은 없다.
	static constexpr size_t ColorProxySelectionFirst =
		static_cast<size_t>(Engine::EProfilerCounter::MapLowGeometryVisitedBatches);
	static constexpr size_t ColorProxySelectionCount =
		static_cast<size_t>(Engine::EProfilerCounter::MapLowGeometrySelectedInstances) - ColorProxySelectionFirst + 1u;
	using COLOR_PROXY_SELECTION_COUNTERS = array<uint64_t, ColorProxySelectionCount>;
	COLOR_PROXY_SELECTION_COUNTERS colorProxySelectionCounters{};
	uint64_t colorProxyDiagnosticEpoch = 0u;
	// 표본 프레임 외에는 null이다. 기존 visibility/LOD 상태와 분리한 관측 자료다.
	shared_ptr<MAP_GEOMETRY_DIAGNOSTIC_FRAME> geometryDiagnostics;
};

// MapTool.cpp의 CMapTool::Render_Inspector에서 지역 선언에 쓰고, MapGpuScene.cpp의 Payload에서 매개변수로 받는다.
struct FMapStaticInstance final
{
	uint64_t PlacementId = {};
	Engine::MODEL_BAKED_LIGHTING_INSTANCE BakedLighting;
	Engine::MODEL_SOURCE_FOLIAGE_WIND_INSTANCE SourceWind;
	float4x4_t World = {};
	float4x4_t WorldInvTranspose = {};
	float3_t WorldBoundsCenter = {};
	f32_t WorldBoundsRadius = {};
	bool_t Visible = true;
	// Cinematic stage overlay, see CMapAssetObject::Set_StageSuppressed.
	bool_t Suppressed = false;
	// Map Tool camera inspection overlay. It does not alter the stage overlay.
	bool_t CameraPreviewSuppressed = false;
	// 저폴리 대체가 준비된 색상 제출만 숨긴다. 원본 그림자·피킹에는 적용하지 않는다.
	bool ColorProxySuppressed = false;
	// Runtime만 쓰는 독립 overlay다. 거리/stage/MapTool 표시 복귀와 서로 덮어쓰지 않는다.
	bool_t CutsceneTargetMember = false;
	bool_t CutsceneTargetSuppressed = false;
	MAP_FRUSTUM_RUNTIME_STATE FrustumState{};
	// Derived presentation state, never serialized with placements.
	float3_t OcclusionBoundsMin{}, OcclusionBoundsMax{};
	bool OcclusionBoundsValid = false, DistanceHidden = false;
	uint64_t DistanceSettingsRevision = 0u;
};

class CMapStaticBatchObject final : public CGameObject
{
public:
	// MapStaticBatchObject.cpp의 CMapStaticBatchObject::Initialize에서 지역 선언에 쓰는 형식이다.
	struct DESC final : public CGameObject::GAMEOBJECT_DESC
	{
		uint32_t PrototypeLevelIndex = ETOUI(LEVEL::DEVELOPMENT);
		string AssetId;
		string AssetGroupId;
		wstring ModelPrototypeTag;
		MAP_ASSET_RENDER_PROFILE RenderProfile;
		MAP_FRUSTUM_CULLING_POLICY FrustumCulling{};
		bool_t Mirrored = false;
		vector<FMapStaticInstance> Instances;
		shared_ptr<MAP_STATIC_BATCH_FRAME_STATE> FrameState;
	};

public:
	// 재정의하는 가상 함수 · CGameObject::Update
	virtual void Update(f32_t fTimeDelta) override;
	virtual void Update_Late(f32_t fTimeDelta) override;
	// Layer.cpp의 CLayer::Add_GameObject가 반환 비트를 읽어 이 객체를 호출할 프레임 단계 목록에 등록한다.
	virtual uint8_t Get_UpdatePhaseMask() const override
	{
		return m_FrameState ? 0u : UPDATE_PHASE_UPDATE | UPDATE_PHASE_LATE;
	}
	// Layer.cpp의 CLayer::Add_GameObject가 이 값을 읽어 최종 카메라 기준 제출 목록에 객체를 추가할지 정한다.
	virtual bool_t Uses_FinalCameraSubmission() const override
	{
		return true;
	}
	virtual void Submit_FinalCamera() override;
	bool_t Try_PrepareFinalCameraCpuJob(FINAL_CAMERA_CPU_JOB& output) override;
	virtual bool_t Try_GetFinalCameraSpatialBounds(FINAL_CAMERA_SPATIAL_BOUNDS& bounds) const override;
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Rasterize_StaticOccluder
	bool_t Try_GetStaticOcclusionDesc(STATIC_OCCLUSION_DESC& output) const override;
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_VisibilityDepth
	bool_t Try_GetVisibilityDepthDesc(STATIC_OCCLUSION_DESC& output) const override;
	HRESULT Render_VisibilityDepth(uint32_t triangleBudget, uint32_t& drawnTriangles) override;
	// 대표 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Resolve_ProxySelection
	bool Is_GpuVisibilityActive() const;
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Try_GetStaticOcclusionDesc
	bool Is_GpuVisibilityReady() const;
	uint32_t Rasterize_StaticOccluder(Engine::COcclusionCuller& culler, uint32_t triangleBudget) const override;
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_AdjacentNonBlend
	virtual HRESULT Render() override;
	virtual HRESULT Render_AdjacentNonBlend(span<const shared_ptr<CGameObject>> objects, size_t& consumed) override;
	virtual HRESULT Render_Shadow() override;
	virtual bool_t Try_GetStaticShadowRevision(uint64_t& outRevision) const override;

public:
	/* Queries current contiguous instances without a placement hash lookup,
	   prototype clone, vertex copy or GPU readback. Direction is normalized. */
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Try_PickMovementSurface
	bool_t Try_PickMovementSurface(
		const float3_t& rayOrigin, const float3_t& rayDirection, f32_t maxDistance, f32_t& outDistance) const;
#ifdef _DEBUG
	// Read-only LOD0 inspection also includes vegetation and forward surfaces.
	bool_t Try_PickInspectionSurface(
		const float3_t& rayOrigin,
		const float3_t& rayDirection,
		f32_t maxDistance,
		f32_t& outDistance,
		uint64_t& outPlacementId,
		uint32_t& outMeshIndex,
		string& outMaterialName) const;
#endif

	// runtime이 공유 FrameState를 먼저 갱신한 뒤 모든 batch에 호출한다.
	// CPU 선택과 GPU resident를 함께 무효화하며 잘못된 mode는 기존 상태를 보존한다.
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Set_CutsceneGeometryPreviewMode
	void Set_CutsceneGeometryPreviewMode(Engine::MESH_LOD_PREVIEW_MODE mode);
	// 대표 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Update_Late
	Engine::MESH_LOD_PREVIEW_MODE Get_CutsceneGeometryPreviewMode() const;
	// CPU claim, native chunk, GPU cohort가 같은 세션 허용 조건을 소비한다.
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Can_ReplaceHlodMesh
	bool_t Allows_CutsceneHlod() const;

	//Instance Update
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
	HRESULT Update_Instance(uint64_t placementId, const FMapStaticInstance& instance);

	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
	HRESULT Set_InstanceVisible(uint64_t placementId, bool_t visible);
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Try_GetRuntimeVisible
	HRESULT Try_GetInstanceVisible(uint64_t placementId, bool_t& outVisible) const;
	/* Hides one instance from the draw and shadow lists without changing its
	   authored Visible flag, so clearing it restores exactly what was there. */
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Set_RuntimeSuppressed
	HRESULT Set_InstanceSuppressed(uint64_t placementId, bool_t suppressed);
	// main thread 전용. placementId가 엄격한 오름차순인 변경 집합을 한 번에 적용한다.
	// 중복/역순/누락 ID는 전체 무변경으로 실패하며 빈 집합과 동일 값은 cache를 유지한다.
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Set_InstanceSuppressed
	HRESULT Set_InstancesSuppressed(span<const pair<uint64_t, bool_t>> values);
	/* Preview-only suppression used while reviewing camera cuts. It is kept
	   separate from the cinematic stage overlay so either can restore alone. */
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Set_RuntimeCameraPreviewSuppressed
	HRESULT Set_InstanceCameraPreviewSuppressed(uint64_t placementId, bool_t suppressed);

	// 대표 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Resolve_ProxySelection
	// m_VisibleInstances.size에서 얻은 값을 uint32_t 형으로 변환해 반환한다.
	uint32_t Get_VisibleInstanceCount() const
	{
		return static_cast<uint32_t>(m_VisibleInstances.size());
	}

	// 대표 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Resolve_ProxySelection (반환값을 visible에 저장)
	// 이 객체에 저장된 m_VisibleInstanceIndices 값을 반환한다.
	span<const uint32_t> Get_VisibleInstanceIndices() const
	{
		return m_VisibleInstanceIndices;
	}

	// 그림자 패스에 준비한 인스턴스 목록의 원소 수를 uint32_t로 반환한다.
	uint32_t Get_ShadowInstanceCount() const
	{
		return static_cast<uint32_t>(m_ShadowInstances.size());
	}

	// 소유 객체의 m_AssetId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapAssetManager::Begin_CutsceneTargetedGeometry(MapAssetManager.cpp)
	const string& Get_AssetId() const
	{
		return m_AssetId;
	}

	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Try_Render
	// m_FrameState 조건을 만족하는 경우 m_FrameState->elapsedTime를 반환한다. 그 밖에는 m_fElapsedTime를 반환한다.
	f32_t Get_RenderElapsedTime() const
	{
		return m_FrameState ? m_FrameState->elapsedTime : m_fElapsedTime;
	}

	// 현재 m_bMirrored 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Mirrored() const
	{
		return m_bMirrored;
	}

private:
	// Runtime의 main-thread lease만 교체한다. slot 배열은 batch instance와 같은 길이이며
	// null은 비선택 원본, non-null은 수명이 보장된 정적 비교 후보다. 원본 model은 계속 소유한다.
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Can_Use
	bool Has_DebugLowPolyPreview() const noexcept
	{
#ifdef _DEBUG
		return !m_DebugLowPolyModels.empty();
#else
		return false;
#endif
	}
#ifdef _DEBUG
	vector<shared_ptr<Engine::CModel>> m_DebugLowPolyModels;
	bool m_bDebugLowPolyCandidate = true;
	// 대표 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Reset_DebugLowPolyPreview
	void Apply_DebugLowPolyPreview(vector<shared_ptr<Engine::CModel>> models, bool useCandidate) noexcept;
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_VisibleInstances (반환값을 preview에 저장)
	HRESULT Render_DebugLowPolyMesh(
		uint32_t mesh,
		ID3D11Buffer* buffer,
		uint32_t instanceCount,
		const struct MAP_CAMERA_CULL_SNAPSHOT* camera,
		const Engine::MESH_SCREEN_LOD_DESC* ordinaryLod,
		bool instancing);
#endif
	struct COLOR_PROXY_STATE;
	// Load_Area가 원본과 대체의 전체 mesh 대응을 준비한 뒤에만 소유권을 게시한다.
	HRESULT Prepare_ColorProxy(CMapStaticProxyBaker& baker, const MAP_ASSET_ENTRY& asset, string& error);
	// CPU worker가 instance span을 읽기 전에 main thread에서 선택을 확정한다.
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Submit_FinalCamera
	// camera의 lodView·lodViewScale·projection 값을 입력으로 사용한다.
	void Prepare_ColorProxySelection(const struct MAP_CAMERA_CULL_SNAPSHOT* camera);
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Update_Instance
	void Reset_ColorProxySelection();
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_ColorProxy
	bool Has_ColorProxySelection() const;
	// Runtime이 전체 ID/slot 검증을 끝낸 main thread에서만 호출한다. 빈 span은 자기 overlay 해제다.
	// 대표 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::End_CutsceneTargetedGeometry
	void Apply_CutsceneTargetedGeometry(span<const uint32_t> slots, bool_t hidden);
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Get_CutsceneTargetedGeometryStats
	bool_t Has_PreparedColorProxy() const;
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Get_CutsceneTargetedGeometryStats
	uint32_t Count_CutsceneTargetedProxySelections(uint64_t frame) const;
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render
	HRESULT Render_ColorProxy();
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_ColorProxy
	HRESULT Render_ColorProxyFallback(const struct MAP_CAMERA_CULL_SNAPSHOT* camera);
	unique_ptr<COLOR_PROXY_STATE> m_ColorProxy;
	friend class CMapStaticChunkObject;
	friend class CMapGpuScene;
	weak_ptr<CMapGpuScene> m_GpuScene;
	uint32_t m_iGpuCohort = UINT32_MAX;
	uint64_t m_iGpuSubmittedFrame = UINT64_MAX;
	bool m_bGpuMergedVisibility = false, m_bGpuMutableTransform = false;
	friend class CMapAssetManager;
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Try_GetStaticOcclusionDesc
	// x, y 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
	bool_t Is_FinalCameraPrepared() const;
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Prepare_Frame
	// cameraSnapshot의 revision 값을 입력으로 사용한다.
	HRESULT Prepare_FinalCameraVisibility(const struct MAP_CAMERA_CULL_SNAPSHOT* cameraSnapshot);
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_VisibilityDepth
	bool Is_ChunkMeshClaimed(uint32_t mesh) const;
	// HiZ는 실제 색상 후보가 원본인 mesh만 원본 depth occluder로 사용한다.
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_VisibilityDepth
	bool Uses_DerivedVisibilityGeometry(uint32_t mesh) const;
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Prepare_Frame
	bool Are_AllChunkMeshesClaimed() const;
	// 색상 제출과 HLOD 비용 조회가 동일한 보수적 후보 판정을 사용한다.
	// 그림자 제출 및 CPU frustum grace 상태는 변경하지 않는다.
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Can_ReplaceHlodMesh
	bool Is_FinalCameraColorCandidate(const struct MAP_CAMERA_CULL_SNAPSHOT* camera);
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Update_Instance
	void Rebuild_InstanceOcclusionBounds(FMapStaticInstance& instance) const;
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Upload_VisibleInstances
	void Commit_DistanceSelection(uint64_t revision);
	// TRS/재질 payload가 바뀌면 불변 chunk를 폐기한다.
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Update_Instance
	void Invalidate_ChunkClaims();
	// visible/suppression은 geometry를 보존하고 현재 프레임 선택만 다시 계산한다.
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Set_InstanceVisible
	void Invalidate_ChunkSelection();
	// Initialize가 인스턴스 버퍼를 만들기 전에 모델에서 읽을 공통 입력을 만든다.
	HRESULT Ready_Components(uint32_t prototypeLevelIndex, const wstring& modelPrototypeTag);
	void Ready_VisibilityInputs();
	void Ready_StaticShadowInputs();

	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Initialize
	HRESULT Ensure_InstanceCapacity(uint32_t requiredCount);
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Initialize
	HRESULT Ensure_ShadowInstanceCapacity(uint32_t requiredCount);
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_VisibilityDepth
	HRESULT Upload_LightingBankInstances();
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_AdjacentNonBlend (반환값을 identical에 저장)
	HRESULT Try_RenderIdenticalInstances(span<const shared_ptr<CGameObject>> objects, size_t& consumed);
	vector<shared_ptr<MAP_CHUNK_CLAIM>> m_ChunkClaims;
	vector<uint32_t> m_ChunkClaimMemberIndices;
	// GPU가 처리를 넘긴 경우에만 CPU 가시 목록을 다시 확인한다.
	HRESULT Render_CpuInstances();
	// 일반 배치와 인접 배치가 같은 재질 바인딩과 인스턴스 그리기를 사용한다.
	HRESULT Render_VisibleInstances(
		ID3D11Buffer* buffer,
		uint32_t instanceCount,
		const struct MAP_CAMERA_CULL_SNAPSHOT* cameraSnapshot,
		const char* diagnosticPath = "cpu_static_batch",
		span<const shared_ptr<CGameObject>> diagnosticSources = {});
	// 성공한 CPU draw의 동일 CModel 선택기를 읽는다. 계측 실패는 draw를 재시도하지 않는다.
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_AdjacentNonBlend
	void Record_GeometryDiagnosticDraw(
		const char* path,
		uint32_t mesh,
		uint32_t instances,
		const Engine::MESH_SCREEN_LOD_DESC* lod,
		span<const shared_ptr<CGameObject>> sources = {},
		uint32_t firstVisibleInstance = UINT32_MAX,
		const Engine::CModel* geometryOwner = nullptr) const noexcept;
	// 대표 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Resolve_ProxySelection
	bool_t Uses_MeshScreenLod(uint32_t mesh, bool_t hasScreenLod) const;

	struct CPU_VISIBILITY_PREPARATION;
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Upload_VisibleInstances (반환값을 staged에 저장)
	// cameraSnapshot의 revision 값을 입력으로 사용한다.
	HRESULT Stage_VisibilityCpu(const struct MAP_CAMERA_CULL_SNAPSHOT* cameraSnapshot);
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Execute_VisibilityCpu
	void Compute_VisibilityCpu();
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Upload_VisibleInstances
	static void Execute_VisibilityCpu(void* context) noexcept;
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Update_Late
	void Invalidate_VisibilityCpu();

	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Prepare_FinalCameraVisibility (반환값을 visibility에 저장)
	HRESULT Upload_VisibleInstances(const struct MAP_CAMERA_CULL_SNAPSHOT* cameraSnapshot);
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_Shadow
	HRESULT Upload_ShadowInstances();
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Initialize
	HRESULT Rebuild_PlacementLookup();
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Stage_VisibilityCpu
	void Rebuild_BatchCullBounds() const;
	// 대표 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Resolve_ProxySelection (반환값을 hasLod에 저장)
	bool_t Build_ScreenLodView(
		const struct MAP_CAMERA_CULL_SNAPSHOT& camera, Engine::MESH_SCREEN_LOD_DESC& result) const;
	unique_ptr<CPU_VISIBILITY_PREPARATION> m_CpuVisibility;
	bool m_bVisibleDistanceEnabled = false;

private:
	//배치하는 에셋의 ID
	string m_AssetId;
	string m_AssetGroupId;
	//BatckObject의 Render Profile 정보
	MAP_ASSET_RENDER_PROFILE m_RenderProfile;
	MAP_FRUSTUM_CULLING_POLICY m_FrustumCulling{};
	MAP_SCENE_VISIBILITY_KIND m_SceneVisibilityKind = MAP_SCENE_VISIBILITY_KIND::STATIC_SURFACE;

	bool_t m_bMirrored = false;
	mutable bool_t m_bBatchBoundsDirty = true;
	mutable bool_t m_bHasBatchBounds = false;
	// Map batch geometry is immutable after its model component is cloned.
	bool_t m_bHasStaticMeshLod = false;
	mutable float4_t m_BatchBounds = {};
	mutable MAP_FRUSTUM_RUNTIME_STATE m_BatchFrustumState{};
	float4_t m_VisibleLodBounds = {};
	// Maximum |view X|, |view Y|, minimum view Z, valid flag; same camera
	// revision and transactional lifetime as the uploaded visible payload.
	float4_t m_VisibleTightLodBounds = {};
	f32_t m_fVisibleLodScale = 0.f;
	bool_t m_bShadowInstancesDirty = true;
	bool_t m_bShadowInstancesUsedLight = false;
	uint64_t m_iShadowLightRevision = {};
	// Zero permanently opts out if the monotonic revision ever overflows.
	uint64_t m_iStaticShadowRevision = 1u;
	// Immutable surface admission, with mutable morph/override checks at use.
	vector<uint32_t> m_StaticShadowCasterMeshes;
	bool_t m_bStaticShadowMaterialInputs = false;
	bool_t m_bVisibleInstancesDirty = true;
	// Prepared after all frame providers; do not advance reject grace twice.
	bool_t m_bFinalCameraPrepared = false;
	uint64_t m_iPreparedFrame = 0u;
	shared_ptr<MAP_STATIC_BATCH_FRAME_STATE> m_FrameState;
	Engine::MESH_LOD_PREVIEW_MODE m_eCutsceneGeometryPreviewMode = Engine::MESH_LOD_PREVIEW_MODE::AUTO;
	bool_t m_bVisibleInstancesUsedCamera = false;
	uint64_t m_iVisibleCameraRevision = {};
	uint64_t m_iVisibilitySettingsRevision = 0u;
	float2_t m_VisibleViewportSize{};
	uint64_t m_DistanceRejectedInstances = 0u;
	bool m_bDistanceEligible = false, m_bOcclusionGeometryEligible = false;
	bool m_bVisibleOcclusionBounds = false;
	float3_t m_VisibleOcclusionMin{}, m_VisibleOcclusionMax{};
	vector<pair<uint32_t, bool>> m_CandidateDistanceChanges;
	uint64_t m_DistanceSourceIndices = 0u;
	f32_t m_fElapsedTime = {};
	//해당 batch에 소속된 전체 placement
	//vector - 메모리 연속, 순회가 빠름, index O(1), 프레임마다 전체 순회 좋음
	vector<FMapStaticInstance> m_Instances;
	// Derived from each instance World; refreshed only when that transform changes.
	vector<f32_t> m_InstanceLinearScaleBounds;
	//이번 프레임에 실제 보이는 GPU용 인스턴스 배열
	vector<VTXMESHINSTANCE> m_VisibleInstances;
	// Reused staging storage; m_VisibleInstances remains the committed payload.
	vector<VTXMESHINSTANCE> m_CandidateVisibleInstances;
	vector<uint32_t> m_VisibleInstanceIndices, m_CandidateVisibleInstanceIndices;
	// 원본 모델의 거리 정책으로 분할한 committed payload의 [0, nearCount)만 원본이다.
	uint32_t m_iAuthoredLodNearCount = 0u;
	bool m_bTrackProxySources = false;
	uint32_t m_iAuthoredVisibleInstanceCount = {};
	/* Committed light-volume casters are independent from camera visibility. */
	vector<VTXMESHINSTANCE> m_ShadowInstances;
	vector<VTXMESHINSTANCE> m_CandidateShadowInstances;
	//placementId로 m_Instances의 index를 O(1)로 찾을 수 있게 한다.
	unordered_map<uint64_t, uint32_t> m_PlacementLookup;

	uint32_t m_iInstanceCapacity = {};
	uint32_t m_iShadowInstanceCapacity = {};
	// Adjacent draw coalescing never replaces an object's committed visible payload.
	uint32_t m_iLightingBankInstanceCapacity = {};
	vector<VTXMESHINSTANCE> m_LightingBankInstances;
	vector<VTXMESHINSTANCE> m_CandidateLightingBankInstances;
	// Prefix batch index -> representative RNM slot; independent of the eight SRVs.
	vector<uint8_t> m_CandidateLightingBankSlots;

	ComPtr<ID3D11Buffer> m_pInstanceBuffer = {nullptr};
	ComPtr<ID3D11Buffer> m_pShadowInstanceBuffer = {nullptr};
	ComPtr<ID3D11Buffer> m_pLightingBankInstanceBuffer = {nullptr};

	shared_ptr<Engine::CModel> m_pModelCom = {nullptr};
	shared_ptr<Engine::CShader> m_pShaderCom = {nullptr};

private:
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Create
	CMapStaticBatchObject(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Clone
	CMapStaticBatchObject(const CMapStaticBatchObject& prototype);

public:
	virtual ~CMapStaticBatchObject();
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Create
	virtual HRESULT Initialize_Prototype() override;
	//Clone을 할 때 사용하는 Initialize
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · Loader.cpp의 CLoader::Ready_MapAuthoringCore
	static unique_ptr<CMapStaticBatchObject> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
