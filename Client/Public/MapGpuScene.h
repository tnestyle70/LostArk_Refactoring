#pragma once
#include "Client_Defines.h"
#include "GpuSceneVisibility.h"
#include "MeshLod.h"
NS_BEGIN(Engine)
class CModel;
NS_END

NS_BEGIN(Client)
class CMapStaticBatchObject;
struct MAP_STATIC_BATCH_FRAME_STATE;
struct MAP_CHUNK_CLAIM;
struct MAP_CAMERA_CULL_SNAPSHOT;

// 기존 MapAssetManager이 소유하는 제출 조정자다. 모델/재질/placement 정본은
// 기존 batch에 남고, 같은 불변 geometry/재질을 쓰는 떨어진 cell들의 draw만 모은다.
class CMapGpuScene final : public enable_shared_from_this<CMapGpuScene>
{
private:
	// CMapGpuScene의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CMapGpuScene() = default;

public:
	~CMapGpuScene();

public:
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Is_Ready
	bool Can_Use(const CMapStaticBatchObject& batch) const;
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Is_GpuVisibilityReady
	bool Is_Ready(const CMapStaticBatchObject& batch) const;
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Submit_FinalCamera
	void Mark_Submitted(CMapStaticBatchObject& batch);
	// HLOD 후보가 이번 카메라의 cohort/mesh 원본 명령을 없애는지 조회한다.
	// 다른 chunk의 lazy claim을 깨우지 않으며 아직 publish하지 않은 후보만 읽는다.
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Count_ReplacementDraws
	bool Can_ReplaceHlodMesh(
		const CMapStaticBatchObject& batch,
		uint32_t mesh,
		const MAP_CHUNK_CLAIM& claim,
		span<const uint8_t> candidates,
		const MAP_CAMERA_CULL_SNAPSHOT& camera) const;
	// GPU의 인스턴스별 LOD와 CPU fallback 중 더 작은 index 수를 HLOD가 넘지 않게 한다.
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Resolve_RenderSelection
	uint32_t Get_HlodMeshIndexLimit(const CMapStaticBatchObject& batch, uint32_t mesh) const;
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Prepare_Frame
	void Invalidate() noexcept;
	// S_FALSE는 아직 어떤 GPU draw도 제출하지 않은 CPU fallback 계약이다.
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render (반환값을 gpu에 저장)
	HRESULT Try_Render(CMapStaticBatchObject& batch);

private:
	// MapGpuScene.cpp의 CMapGpuScene::Build_Resident에서 ActiveFirst 필드에 값을 기록한다.
	// MapGpuScene.cpp의 CMapGpuScene::Build_Resident에서 ActiveFirst·Batch 값을 읽는다.
	struct MEMBER
	{
		weak_ptr<CMapStaticBatchObject> Batch;
		uint32_t Bank = 0u, ActiveFirst = 0u;
	};
	// Lod는 shader alias가 아닌 Engine의 실제 range ID다. 올바른 index buffer를 bind한다.
	// MapGpuScene.cpp의 CMapGpuScene::Try_Render에서 Bin·IndexCount 값을 읽는다.
	struct DRAW
	{
		uint32_t Mesh = 0u, Lod = 0u, Bin = 0u, IndexCount = 0u;
	};
	// MapGpuScene.cpp의 CMapGpuScene::Try_Render에서 DrawnFrame·FrameResult 필드에 값을 기록한다.
	// MapGpuScene.cpp의 CMapGpuScene::Prepare_Frame에서 ActiveMeshes·Draws 값을 읽는다.
	struct COHORT
	{
		vector<MEMBER> Members;
		vector<shared_ptr<Engine::CModel>> Banks;
		vector<DRAW> Draws;
		// owner thread가 mask 준비 후 확정한다. 원본이 전부 HLOD로 옮겨진 mesh는
		// 빈 indirect 명령도 제출하지 않으며 다른 mesh/cohort의 GPU 제출은 유지한다.
		vector<uint8_t> ActiveMeshes;
		uint64_t DrawnFrame = 0u;
		bool Active = false;
		HRESULT FrameResult = S_OK;
	};
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Create
	HRESULT Build_Resident();
	// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Create 내부 람다
	HRESULT Prepare_Frame(const Engine::CGpuSceneVisibility::FRAME& frame);
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Can_Use
	bool Enabled() const;
	// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Create
	static bool Eligible(const CMapStaticBatchObject& batch);
	vector<COHORT> m_Cohorts;
	shared_ptr<Engine::CGpuSceneVisibility> m_Gpu;
	shared_ptr<MAP_STATIC_BATCH_FRAME_STATE> m_FrameState;
	vector<uint32_t> m_Active;
	uint64_t m_Frame = 0u, m_SettingsRevision = 0u, m_OptimizationRevision = 0u;
	Engine::MESH_LOD_PREVIEW_MODE m_PreviewMode = Engine::MESH_LOD_PREVIEW_MODE::AUTO;
	bool m_ResidentValid = false;

public:
	static shared_ptr<CMapGpuScene> Create(
		span<const shared_ptr<CMapStaticBatchObject>> batches,
		const shared_ptr<MAP_STATIC_BATCH_FRAME_STATE>& frameState);
};
NS_END
