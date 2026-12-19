#pragma once

#include "Client_Defines.h"
#include "Loading_MapCatalog.h"
#include "Loading_MapScope.h"

NS_BEGIN(Engine)

class CModel;
class CShader;
struct MESH_SCREEN_LOD_DESC;
struct MAP_VISIBILITY_SETTINGS;

NS_END

NS_BEGIN(Client)

// MapStaticBatchObject.cpp의 CMapStaticBatchObject::Build_ScreenLodView에서 lodView·lodViewScale 값을 읽는다.
struct MAP_CAMERA_CULL_SNAPSHOT final
{
	uint64_t revision = {};
	uint64_t optimizationRevision = 0u;
	bool frustumEnabled = true;
	float4x4_t view = {};
	float4x4_t projection = {};
	float4_t worldPlanes[6] = {};
	// Derived once per camera revision, only for CPU geometry LOD. Rendering
	// and culling keep the original view. Zero scale means unsupported.
	float4x4_t lodView = {};
	f32_t lodViewScale = 0.f;
};

// The light clip volume has its own revision and never consumes camera visibility.
// MapAssetObject.cpp의 CMapAssetObject::Render_Shadow에서 지역 선언에 쓰는 형식이다.
struct MAP_SHADOW_CULL_SNAPSHOT final
{
	uint64_t revision = {};
	float4_t worldPlanes[6] = {};
};

// VISIBILITY_ONLY preserves visibility and hysteresis; plane diagnostics are not guaranteed.
// Diagnostic policies always request the complete plane distances and rejecting plane.
enum class MAP_FRUSTUM_CULL_DETAIL : uint8_t
{
	FULL,
	VISIBILITY_ONLY
};

// MapAssetObject.cpp의 CMapAssetObject::Should_CullCamera에서 shouldRender·wouldBeVisible 값을 읽는다.
struct MAP_FRUSTUM_CULL_DECISION final
{
	bool_t wouldBeVisible = true;
	bool_t shouldRender = true;
	bool_t largeGeometry = false;
	f32_t baseRadius = {};
	f32_t margin = {};
	f32_t effectiveRadius = {};
	f32_t planeDistances[6] = {};
	f32_t planeTolerances[6] = {};
	int32_t rejectingPlane = -1;
};

// RenderingBenchmark_MathLab.inl의 CRenderingBenchmark::Render_MathLab에서 assetId·materialName 값을 읽는다.
struct MAP_SURFACE_BINDING_ROW final
{
	string assetId;
	string materialName;
	Engine::MODEL_SURFACE_FAMILY family = Engine::MODEL_SURFACE_FAMILY::LEGACY;
	uint32_t activeProgram = {};
	uint64_t lastSeenTickMs = {};
	Engine::MODEL_SURFACE_PARAMETERS surface;
	Engine::MODEL_BAKED_LIGHTING_INSTANCE lighting{};
};

// Instanced map shaders consume baked transforms from VTXMESHINSTANCE.
enum class MAP_MATERIAL_BINDING_MODE : uint8_t
{
	OBJECT,
	INSTANCED
};

class CMapAssetRenderUtils final
{
public:
	static bool_t Build_CameraCullSnapshot(
		const float4x4_t& view,
		const float4x4_t& projection,
		uint64_t revision,
		MAP_CAMERA_CULL_SNAPSHOT& outSnapshot,
		string* outFailureReason = nullptr);
	// 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Should_CullStaticIntact
	static bool_t Capture_CameraCullSnapshot(MAP_CAMERA_CULL_SNAPSHOT& outSnapshot, string* outFailureReason = nullptr);
	// Render-thread view of the same validated camera cache. Consume immediately;
	// a later camera capture may replace it. Failure returns null, never stale data.
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Try_Render (반환값을 camera에 저장)
	static const MAP_CAMERA_CULL_SNAPSHOT* Capture_CameraCullSnapshotView(string* outFailureReason = nullptr);
	static bool_t Build_ShadowCullSnapshot(
		const float4x4_t& view, const float4x4_t& projection, uint64_t revision, MAP_SHADOW_CULL_SNAPSHOT& outSnapshot);
	// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Render_Shadow
	static bool_t Capture_ShadowCullSnapshot(MAP_SHADOW_CULL_SNAPSHOT& outSnapshot);
	// Invalid inputs retain the caster; only a separated valid sphere is rejected.
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Upload_ShadowInstances (worldCenter에 instance.WorldBoundsCenter 전달)
	static bool_t Intersects_ShadowCullSnapshot(
		const MAP_SHADOW_CULL_SNAPSHOT& snapshot, const float3_t& worldCenter, f32_t worldRadius);
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Try_Render (shader에 batch.m_pShaderCom 전달)
	static HRESULT Bind_CameraCullSnapshot(
		const shared_ptr<Engine::CShader>& shader, const MAP_CAMERA_CULL_SNAPSHOT& snapshot);
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Should_CullStaticIntact
	static bool_t Evaluate_FrustumVisibility(
		const MAP_FRUSTUM_CULLING_POLICY& policy,
		const MAP_CAMERA_CULL_SNAPSHOT& snapshot,
		const string& assetId,
		const string& assetGroupId,
		uint64_t placementId,
		const float3_t& worldCenter,
		f32_t worldRadius,
		MAP_FRUSTUM_RUNTIME_STATE& state,
		MAP_FRUSTUM_CULL_DECISION& outDecision,
		string* outFailureReason = nullptr,
		MAP_FRUSTUM_CULL_DETAIL detail = MAP_FRUSTUM_CULL_DETAIL::FULL);
	static void Begin_FrustumDiagnostics(const string& areaId, const MAP_FRUSTUM_CULLING_POLICY& policy);

	// Stage/Initialize가 실제 재질 전체를 분류한다. fallback/Deploy도 같은 정책을 소비한다.
	// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Initialize (groupId에 desc.assetGroupId 전달)
	static MAP_SCENE_VISIBILITY_KIND Classify_SceneVisibility(
		const Engine::CModel& model, const MAP_ASSET_RENDER_PROFILE& profile, const string& groupId = {});
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Build_Resident (kind에 batch->m_SceneVisibilityKind 전달)
	static bool Get_SceneDistancePolicy(
		MAP_SCENE_VISIBILITY_KIND kind,
		float radius,
		const Engine::MAP_VISIBILITY_SETTINGS& settings,
		float& distance,
		float& maximumPixels);
	// 최종 카메라의 구 투영과 거리 조건을 모두 만족해야 숨긴다. 잘못된 입력은 표시를 보존한다.
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 StaticPropDistanceHidden (center에 instance.WorldBoundsCenter 전달)
	static bool Is_SceneDistanceHidden(
		const float3_t& center,
		float radius,
		const float4_t& cameraPosition,
		const MAP_CAMERA_CULL_SNAPSHOT& camera,
		const float2_t& viewport,
		float distance,
		float maximumPixels,
		float margin,
		bool wasHidden);
	// 일반 CModel::Render 소비자도 instanced 경로와 같은 1px 베른 오차 한계를 사용한다.
	// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Render_Group
	static bool Build_ObjectScreenLod(
		const MAP_CAMERA_CULL_SNAPSHOT& camera,
		const float3_t& center,
		float radius,
		const float4x4_t& world,
		const float2_t& viewport,
		float maximumPixelError,
		Engine::MESH_SCREEN_LOD_DESC& result);

	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Try_Render (profile에 batch.m_RenderProfile 전달)
	static uint32_t Select_Pass(const MAP_ASSET_RENDER_PROFILE& profile, bool_t mirrored);

	// Existing alpha-tested shadow passes may also be invariant under time/camera.
	// The caller must reject mutable texture overrides and morph geometry.
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Ready_Components
	static bool_t Uses_StaticShadowInputs(
		const Engine::MODEL_SURFACE_PARAMETERS* surface,
		const MAP_ASSET_RENDER_PROFILE& profile,
		bool_t useSourceMaterials);

	// Only families whose source shadow cannot discard or displace vertices.
	// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Render_Shadow (반환값을 opaqueShadow에 저장)
	static bool_t Uses_OpaqueShadowPass(
		const Engine::MODEL_SURFACE_PARAMETERS* surface,
		const MAP_ASSET_RENDER_PROFILE& profile,
		bool_t useSourceMaterials);

	// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Render_Shadow
	static HRESULT Bind_ShadowMaterial(
		const shared_ptr<Engine::CModel>& model,
		const shared_ptr<Engine::CShader>& shader,
		uint32_t meshIndex,
		const MAP_ASSET_RENDER_PROFILE& profile,
		f32_t elapsedTime,
		const Engine::MODEL_SOURCE_FOLIAGE_WIND_INSTANCE* sourceWind = nullptr);

	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Try_Render
	static HRESULT Bind_Material(
		const shared_ptr<Engine::CModel>& model,
		const shared_ptr<Engine::CShader>& shader,
		uint32_t meshIndex,
		const MAP_ASSET_RENDER_PROFILE& profile,
		f32_t elapsedTime,
		const ComPtr<ID3D11ShaderResourceView>& diffuseOverride = nullptr,
		const string& diagnosticAssetId = {},
		const Engine::MODEL_BAKED_LIGHTING_INSTANCE* bakedLighting = nullptr,
		const float4_t* worldCullSphere = nullptr,
		MAP_MATERIAL_BINDING_MODE bindingMode = MAP_MATERIAL_BINDING_MODE::OBJECT,
		const Engine::MODEL_SOURCE_FOLIAGE_WIND_INSTANCE* sourceWind = nullptr);

	/* Scene and transient lights, their ambient and the scene fog for a
	source-character material drawn forward after scene lighting. */
	// 대표 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Render_OpaqueGhost
	static HRESULT Bind_SourceCharacterForwardLights(const shared_ptr<Engine::CShader>& shader);

	// Preserve asset-by-asset diagnostics while the workbench holds its lease.
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Enabled
	static bool_t Is_SurfaceBindingCollectionActive();
	// 대표 호출 위치 · RenderingBenchmark_MathLab.inl의 CRenderingBenchmark::Render_MathLab (반환값을 bindings에 저장)
	static vector<MAP_SURFACE_BINDING_ROW> Get_RecentSurfaceBindings();
};

NS_END
