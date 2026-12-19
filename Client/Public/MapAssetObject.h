#pragma once

#include "Client_Defines.h"
#include "GameObject.h"
#include "Loading_MapCatalog.h"
#include "Loading_MapScope.h"
#include "MeshLod.h"

NS_BEGIN(Engine)
class CModel;
class CShader;
NS_END

NS_BEGIN(Client)

class CMapAssetObject final : public CGameObject
{
public:
	// 발탄 연출에 쓰는 평면만 마스크를 선택한다. 일반 맵 객체는 NONE을 유지한다.
	enum class PRESENTATION_VORTEX_PROFILE : uint32_t
	{
		NONE = 0u,
		DARK_APERTURE = 1u,
		RED_RING = 2u,
		RED_CLOUD_DISC = 3u,
		END
	};

	// MapAssetObject.cpp의 CMapAssetObject::Initialize에서 applyBottomCenter·assetGroupId 값을 읽는다.
	struct MAP_ASSET_DESC : public CGameObject::GAMEOBJECT_DESC
	{
		uint32_t prototypeLevelIndex = ETOUI(LEVEL::DEVELOPMENT);
		uint64_t placementId = {};
		string assetId;
		string assetGroupId;
		wstring modelPrototypeTag;
		float3_t position = {};
		float4_t rotationQuaternion = float4_t(0.f, 0.f, 0.f, 1.f);
		float3_t signedScale = float3_t(1.f, 1.f, 1.f);
		bool_t applyBottomCenter = false;
		bool_t visible = true;
		MAP_ASSET_RENDER_PROFILE renderProfile;
		Engine::MODEL_BAKED_LIGHTING_INSTANCE bakedLighting;
		Engine::MODEL_SOURCE_FOLIAGE_WIND_INSTANCE sourceWind;
		// 원형과 같은 지오메트리를 쓰는 경우에만 재질 사본을 적용한다.
		optional<Engine::MODEL_ASSET_LOAD_DESC> materialVariant;
		MAP_FRUSTUM_CULLING_POLICY frustumCulling{};
		// 카탈로그에 물 재질 행이 있는 에셋만 다음 값을 사용한다.
		bool_t hasWaterProfile = false;
		MAP_ASSET_WATER_PROFILE waterProfile;
	};

public:
	// 재정의하는 가상 함수 · CGameObject::Update
	virtual void Update(f32_t fTimeDelta) override;
	virtual void Update_Late(f32_t fTimeDelta) override;
	// Layer.cpp의 CLayer::Add_GameObject가 반환 비트를 읽어 이 객체를 호출할 프레임 단계 목록에 등록한다.
	virtual uint8_t Get_UpdatePhaseMask() const override
	{
		return UPDATE_PHASE_UPDATE | UPDATE_PHASE_LATE;
	}
	// Layer.cpp의 CLayer::Add_GameObject가 이 값을 읽어 최종 카메라 기준 제출 목록에 객체를 추가할지 정한다.
	virtual bool_t Uses_FinalCameraSubmission() const override
	{
		return true;
	}
	virtual void Submit_FinalCamera() override;
	bool_t Try_GetFinalCameraSpatialBounds(FINAL_CAMERA_SPATIAL_BOUNDS& bounds) const override;
	virtual HRESULT Render() override;
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Render
	virtual HRESULT Render_Group(RENDERGROUP group) override;
	virtual int32_t Get_BlendSortPriority() const override;
	virtual HRESULT Render_Shadow() override;
	virtual bool_t Try_GetStaticShadowRevision(uint64_t& outRevision) const override;

public:
	// 배치 ID와 월드 변환 조회
	// 이 객체에 저장된 m_iPlacementId 값을 반환한다.
	uint64_t Get_PlacementId() const
	{
		return m_iPlacementId;
	}
	// 소유 객체의 m_AssetId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapAssetManager::Begin_CutsceneTargetedGeometry(MapAssetManager.cpp)
	const string& Get_AssetId() const
	{
		return m_AssetId;
	}
	// 소유 객체의 m_vPlacementPosition에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const float3_t& Get_Position() const
	{
		return m_vPlacementPosition;
	}
	// 소유 객체의 m_vRotationQuaternion에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const float4_t& Get_RotationQuaternion() const
	{
		return m_vRotationQuaternion;
	}
	// 소유 객체의 m_vSignedScale에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const float3_t& Get_SignedScale() const
	{
		return m_vSignedScale;
	}
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Try_GetRuntimeVisible
	// 현재 m_bVisible 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Visible() const
	{
		return m_bVisible;
	}
	// 현재 m_bMirrored 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Mirrored() const
	{
		return m_bMirrored;
	}
	// 정규화된 광선을 받아 이동 표면만 검사한다. 실패 시 호출자가 가진 거리를 보존한다.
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
		uint32_t& outMeshIndex,
		string& outMaterialName) const;
#endif
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
	void Set_PlacementTransform(
		const float3_t& position, const float4_t& rotationQuaternion, const float3_t& signedScale);
	// 대표 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Set_RuntimeVisible
	// visible를 m_bVisible에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Set_Visible(bool_t visible);
	// Level-owned runtime이 main thread에서 다음 색상 제출의 후보를 정한다.
	// 잘못된 mode는 현재 값을 보존하며 원본 shadow/picking에는 적용하지 않는다.
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Set_CutsceneGeometryEnabled
	void Set_CutsceneGeometryPreviewMode(Engine::MESH_LOD_PREVIEW_MODE mode);
	// 이전 bool 호출자는 기존 1/8 후보 요청을 유지한다.
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Apply_PlacementTransform
	void Set_CutsceneGeometryEnabled(bool enabled);
	/* Overlay that hides the object without touching the logical visibility that
	   gameplay and Sequences own. A cinematic stage suppresses the areas around it
	   through this flag and clears it when the cinematic ends. */
	// 대표 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::End_CutsceneDistanceCull
	// 현재 m_bStageSuppressed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_StageSuppressed() const
	{
		return m_bStageSuppressed;
	}
	// 대표 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Set_RuntimeSuppressed
	// suppressed를 m_bStageSuppressed에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Set_StageSuppressed(bool_t suppressed);
	/* Map Tool's camera inspection overlay is independent from a cutscene
	   stage overlay, so restoring the inspection view never revives an object
	   a sequence intentionally keeps hidden. */
	// 현재 m_bCameraPreviewSuppressed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_CameraPreviewSuppressed() const
	{
		return m_bCameraPreviewSuppressed;
	}
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Set_RuntimeCameraPreviewSuppressed
	// suppressed를 m_bCameraPreviewSuppressed에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Set_CameraPreviewSuppressed(bool_t suppressed);
	// 대상 성의 비용 상한 진단 전용이다. 기존 stage/MapTool writer와 상태를 공유하지 않는다.
	// 대표 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::End_CutsceneTargetedGeometry
	void Set_CutsceneTargetSuppressed(bool_t suppressed);
	void Set_PresentationOpacityMultiplier(f32_t multiplier);
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Initialize (profile에 PRESENTATION_VORTEX_PROFILE::NONE 전달)
	void Set_PresentationVortexProfile(PRESENTATION_VORTEX_PROFILE profile, f32_t strength);

private:
	// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Render_Group
	// m_bVisible가 참이고 m_bStageSuppressed, m_bCameraPreviewSuppressed, m_bCutsceneTargetSuppressed가 거짓일 때만 true다.
	bool_t Is_Rendered() const
	{
		return m_bVisible && !m_bStageSuppressed && !m_bCameraPreviewSuppressed && !m_bCutsceneTargetSuppressed;
	}
	uint64_t m_iPlacementId = {};
	string m_AssetId;
	string m_AssetGroupId;
	float3_t m_vPlacementPosition = {};
	float4_t m_vRotationQuaternion = float4_t(0.f, 0.f, 0.f, 1.f);
	float3_t m_vSignedScale = float3_t(1.f, 1.f, 1.f);

	bool_t m_bApplyBottomCenter = false;
	bool_t m_bVisible = true;
	bool_t m_bStageSuppressed = false;
	bool_t m_bCameraPreviewSuppressed = false;
	bool_t m_bCutsceneTargetSuppressed = false;
	bool_t m_bMirrored = false;
	//Frustum Culling을 위한 멤버 변수 추가
	bool_t m_bHasLocalCullBounds = false;
	bool_t m_bHasWorldCullBounds = false;
	float3_t m_vLocalCullCenter = {};
	f32_t m_fLocalCullRadius = {};
	float3_t m_vWorldCullCenter = {};
	f32_t m_fWorldCullRadius = {};
	MAP_FRUSTUM_CULLING_POLICY m_FrustumCulling{};
	MAP_FRUSTUM_RUNTIME_STATE m_FrustumState{};
	MAP_SCENE_VISIBILITY_KIND m_SceneVisibilityKind = MAP_SCENE_VISIBILITY_KIND::STATIC_SURFACE;
	// 공간 후보/기존 LOD는 Movie 정적 배경도 소비하지만 베른 거리 숨김과는 분리한다.
	bool m_bStaticSceneOptimizations = false;
	bool m_bBernVisibility = false, m_bDistanceHidden = false, m_bDistanceWasEnabled = false;
	Engine::MESH_LOD_PREVIEW_MODE m_eCutsceneGeometryPreviewMode = Engine::MESH_LOD_PREVIEW_MODE::AUTO;
	uint64_t m_iDistanceSettingsRevision = 0u;
	float2_t m_CullViewport{};
	// Stable camera decisions persist; transient reject grace is reused only within this frame.
	uint64_t m_iCameraCullRevision = 0u;
	bool_t m_bCameraCullCached = false;
	// Reuse this frame's final decision even while reject grace is still active.
	bool_t m_bFinalCameraCullPrepared = false;
	bool_t m_bCameraCullShouldRender = true;

	MAP_ASSET_RENDER_PROFILE m_RenderProfile;
	Engine::MODEL_BAKED_LIGHTING_INSTANCE m_BakedLighting;
	Engine::MODEL_SOURCE_FOLIAGE_WIND_INSTANCE m_SourceWind;
	bool_t m_bHasWaterProfile = false;
	MAP_ASSET_WATER_PROFILE m_WaterProfile;
	/* Runtime presentation may fade a placement without mutating the authored
	   catalog profile shared by every occurrence of the asset. */
	f32_t m_fPresentationOpacityMultiplier = 1.f;
	PRESENTATION_VORTEX_PROFILE m_ePresentationVortexProfile = PRESENTATION_VORTEX_PROFILE::NONE;
	f32_t m_fPresentationVortexStrength = 0.f;
	f32_t m_fElapsedTime = {};

	/* Cache immutable geometry with the existing opaque/alpha shadow pass
	   only when its inputs are independent of time and camera. Compare the
	   actual Transform, bounds and draw selection rather than a state hash. */
	// MapAssetObject.cpp의 CMapAssetObject::Try_GetStaticShadowRevision에서 hasVertexDisplacement·hasWorldCullBounds 필드에 값을 기록한다.
	struct STATIC_SHADOW_SNAPSHOT
	{
		const CModel* model = nullptr;
		float4x4_t world{};
		float3_t worldCullCenter{};
		f32_t worldCullRadius = 0.f;
		f32_t presentationOpacity = 1.f;
		bool_t visible = false;
		bool_t mirrored = false;
		bool_t hasWorldCullBounds = false;
		bool_t hasVertexDisplacement = false;
	};
	mutable STATIC_SHADOW_SNAPSHOT m_StaticShadowSnapshot{};
	// Material topology/profile is immutable after initialization. Runtime morph
	// and texture overrides still leave the depth cache immediately.
	const CModel* m_pStaticShadowInputModel = nullptr;
	vector<uint8_t> m_StaticShadowCasterMeshes;
	bool_t m_bStaticShadowMaterialInputs = false;
	bool_t m_bStaticShadowVertexDisplacement = false;
	mutable uint64_t m_iStaticShadowRevision = 0u;
	mutable bool_t m_bStaticShadowSnapshotValid = false;

	shared_ptr<CShader> m_pShaderCom = {nullptr};
	shared_ptr<CModel> m_pModelCom = {nullptr};

private:
	// 배치별 그림자 입력이 바뀌면 정적 캐시를 폐기한다.
	bool_t Invalidate_StaticShadowSnapshot() const;

private:
	// Clone에 들어온 배치 정보는 컴포넌트가 준비된 뒤 이 객체의 상태로 복사한다.
	HRESULT Ready_Components(const MAP_ASSET_DESC& desc);
	void Ready_Placement(const MAP_ASSET_DESC& desc);
	MAP_ASSET_RENDER_PROFILE Get_MaterialRenderProfile(uint32_t meshIndex) const;

	// Render_Group은 공유 Effect 복구까지 책임진다. 메시를 그리다가 실패해도 물 입력을 지울 수 있게
	// 최초 바인딩을 시도할 때 waterBindingsAttempted를 표시한다.
	HRESULT Render_Meshes(
		RENDERGROUP group,
		const Engine::MESH_SCREEN_LOD_DESC* screenLod,
		const float4_t* worldCullSphere,
		bool_t& waterBindingsAttempted);
	HRESULT Bind_ShaderResources(const struct MAP_CAMERA_CULL_SNAPSHOT* cameraSnapshot);
	HRESULT Bind_ShadowShaderResources();
	HRESULT Bind_PresentationVortexShaderResources(PRESENTATION_VORTEX_PROFILE profile, f32_t strength);
	HRESULT Reset_PresentationVortexShaderResources();
	HRESULT Bind_WaterShaderResources(bool_t bEnabled);
	//Frustum Culling
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Initialize
	void Ready_StaticShadowInputs();
	// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Render_Group
	bool_t Should_CullCamera(const struct MAP_CAMERA_CULL_SNAPSHOT& snapshot);
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Initialize
	void Ready_CullBounds();
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Set_PlacementTransform
	void Update_WorldCullBounds();

	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Set_PlacementTransform (반환값을 worldOrigin에 저장)
	float3_t Compute_WorldOrigin(
		const float3_t& placementPosition, const float4_t& rotationQuaternion, const float3_t& signedScale) const;
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Get_MaterialRenderProfile (반환값을 profile에 저장)
	MAP_ASSET_RENDER_PROFILE Get_EffectiveRenderProfile() const;

private:
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Create
	CMapAssetObject(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CMapAssetObject();
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · Loader.cpp의 CLoader::Ready_MapAuthoringCore
	static unique_ptr<CMapAssetObject> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
