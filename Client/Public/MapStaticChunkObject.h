#pragma once

#include "Client_Defines.h"
#include "GameObject.h"
#include "Loading_MapCatalog.h"
#include "Loading_MapScope.h"

NS_BEGIN(Engine)
class CModel;
class CShader;
NS_END

NS_BEGIN(Client)
class CMapStaticBatchObject;
class CMapStaticChunkObject;

// 장면의 원본 배치를 그대로 둔 채, 이번 프레임에 한 덩어리로 그릴 수 있는지를 제한한다.
struct MAP_CHUNK_POLICY final
{
	bool enabled = true;
	bool hlodEnabled = true;
	// Experimental atlas coverage has not passed the stored-camera quality gate.
	bool atlasEnabled = false;
};
// 원본 배치와 청크가 공유한다. frameActive와 activeMembers는 최종 카메라를 기준으로 한 프레임 동안만 유효하다.
struct MAP_CHUNK_CLAIM final
{
	// 대표 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Render
	bool Is_Active(uint32_t member = UINT32_MAX) const;
	// main thread의 표시 상태 변경과 Update_Late가 현재 선택만 비운다.
	// 불변 geometry의 valid는 복구하지 않으며 final-camera 제출 전에 호출한다.
	// 대표 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Update_Late
	void Invalidate_FrameSelection() noexcept;
	shared_ptr<MAP_CHUNK_POLICY> policy;
	bool valid = true;
	bool frameActive = false;
	CMapStaticChunkObject* owner = nullptr;
	vector<uint8_t> activeMembers;
};
// MapStaticChunkObject.cpp의 CMapStaticChunkObject::Stage의 매개변수 형식으로 쓰인다.
struct MAP_CHUNK_BUILD_STATS final
{
	uint32_t chunks = 0, sourceDraws = 0, sources = 0, farChunks = 0, rejectedGroups = 0;
	uint64_t gpuBytes = 0, nearIndices = 0, farIndices = 0;
	double buildMilliseconds = 0.;
};
#ifdef _DEBUG
// MapStaticChunkObject.cpp의 CMapStaticChunkObject::Get_DebugRow에서 지역 선언에 쓰는 형식이다.
struct MAP_CHUNK_DEBUG_ROW final
{
	uint32_t chunkId = 0;
	float3_t minimum{}, maximum{};
	string materialName;
	vector<uint64_t> placementIds;
	vector<string> assetIds;
	uint32_t sourceDraws = 0, nearIndices = 0, farIndices = 0;
	bool active = false, valid = false, farSelected = false, submitted = false;
};
#endif

class CMapStaticChunkObject final : public CGameObject
{
public:
	// MapStaticChunkObject.cpp의 CMapStaticChunkObject::Stage에서 지역 선언에 쓰는 형식이다.
	struct SOURCE_MEMBER final
	{
		weak_ptr<CMapStaticBatchObject> batch;
		uint32_t mesh = 0u;
		// 현재 batch instance index에서 불변 HLOD/proxy source range를 찾는다.
		// member별 claim으로 근거리 원본과 원경 선택을 중복 없이 분리한다.
		vector<uint32_t> sourceSlots;
	};
	// MapStaticChunkObject.cpp의 CMapStaticChunkObject::Stage에서 지역 선언에 쓰는 형식이다.
	struct DESC final : GAMEOBJECT_DESC
	{
		uint32_t prototypeLevelIndex = 0;
		shared_ptr<Engine::CModel> model;
		shared_ptr<MAP_CHUNK_CLAIM> claim;
		shared_ptr<CMapStaticBatchObject> timeSource;
		MAP_ASSET_RENDER_PROFILE profile;
		MAP_FRUSTUM_CULLING_POLICY culling;
		bool mirrored = false;
		bool proxy = false;
		uint32_t sourceDraws = 0;
		vector<SOURCE_MEMBER> members;
#ifdef _DEBUG
		vector<string> sourceAssetIds;
#endif
	};
	static constexpr float CellMetres = 32.f;
	static constexpr uint64_t DefaultGpuByteBudget = 384ull * 1024ull * 1024ull;
	static constexpr const wchar_t* LayerTag = L"Layer_MapStaticChunk";
	static constexpr const wchar_t* PrototypeTag = L"Prototype_GameObject_MapStaticChunk";
	static constexpr const wchar_t* ShaderTag = L"Prototype_Component_Shader_VtxMeshMapChunk";
	static void Stage(
		uint32_t levelIndex,
		span<const shared_ptr<CMapStaticBatchObject>> batches,
		const MAP_FRUSTUM_CULLING_POLICY& culling,
		const shared_ptr<MAP_CHUNK_POLICY>& policy,
		vector<shared_ptr<CMapStaticChunkObject>>& output,
		MAP_CHUNK_BUILD_STATS& stats,
		uint64_t gpuByteBudget = DefaultGpuByteBudget);
	static void Stage_Proxy(
		uint32_t levelIndex,
		span<const shared_ptr<CMapStaticBatchObject>> batches,
		const MAP_FRUSTUM_CULLING_POLICY& culling,
		const shared_ptr<MAP_CHUNK_POLICY>& policy,
		vector<shared_ptr<CMapStaticChunkObject>>& output,
		MAP_CHUNK_BUILD_STATS& stats);
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Clear
	static void Remove(uint32_t levelIndex, vector<shared_ptr<CMapStaticChunkObject>>& objects);
	// Layer.cpp의 CLayer::Add_GameObject가 반환 비트를 읽어 이 객체를 호출할 프레임 단계 목록에 등록한다.
	uint8_t Get_UpdatePhaseMask() const override
	{
		return UPDATE_PHASE_LATE;
	}
	void Update_Late(float) override;
	// Layer.cpp의 CLayer::Add_GameObject가 이 값을 읽어 최종 카메라 기준 제출 목록에 객체를 추가할지 정한다.
	bool_t Uses_FinalCameraSubmission() const override
	{
		return true;
	}
	bool_t Try_GetFinalCameraSpatialBounds(FINAL_CAMERA_SPATIAL_BOUNDS& bounds) const override;
	void Submit_FinalCamera() override;
	HRESULT Render() override;
#ifdef _DEBUG
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Get_ChunkDebugRows
	MAP_CHUNK_DEBUG_ROW Get_DebugRow(uint32_t chunkId) const;
#endif

private:
	friend struct MAP_CHUNK_CLAIM;

	// 생성 시점에 Stage가 만든 결합 모델을 받아 그 모델에 맞는 셰이더를 복제한다.
	HRESULT Ready_Components(const DESC& desc);
	HRESULT Ready_CullBounds();

	// 프록시는 아틀라스를 사용하고 원본 재질은 배치의 재생 시간을 공유한다.
	HRESULT Bind_ShaderResources();
	HRESULT Bind_ProxyResources();
	HRESULT Bind_ClusterResources(const CMapStaticBatchObject& timeSource);
	void Record_ClusterDraw(const CMapStaticBatchObject& timeSource) const noexcept;

	// 호출 위치 · MapStaticChunkObject.cpp의 MAP_CHUNK_CLAIM::Is_Active
	void Resolve_RenderSelection();
	// 아직 publish하지 않은 후보 mask의 원본 draw 감소 하한을 계산한다.
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Resolve_RenderSelection
	uint32_t Count_ReplacementDraws(const struct MAP_CAMERA_CULL_SNAPSHOT& camera);
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Resolve_RenderSelection
	void Resolve_ProxySelection(const struct MAP_CAMERA_CULL_SNAPSHOT& camera);
	shared_ptr<Engine::CModel> m_Model;
	shared_ptr<Engine::CShader> m_Shader;
	shared_ptr<MAP_CHUNK_CLAIM> m_Claim;
	weak_ptr<CMapStaticBatchObject> m_TimeSource;
	MAP_ASSET_RENDER_PROFILE m_Profile;
	MAP_FRUSTUM_CULLING_POLICY m_Culling;
	MAP_FRUSTUM_RUNTIME_STATE m_FrustumState{};
	float3_t m_Center{};
	float m_Radius = 0.f;
	bool m_Mirrored = false, m_Far = false, m_Proxy = false;
	uint32_t m_SourceDraws = 0;
	uint64_t m_GpuBytes = 0;
	vector<SOURCE_MEMBER> m_Members;
	vector<uint32_t> m_VisibleSourceSlots, m_DrawRepresentatives, m_DrawRepresentativeLods;
	vector<uint8_t> m_CandidateActiveMembers;
	uint64_t m_SelectedIndices = 0u, m_OriginalVisibleIndices = 0u;
	uint32_t m_SelectedSourceDraws = 0u;
	bool m_ModeAllowed = false, m_SelectionResolved = false;
#ifdef _DEBUG
	vector<string> m_SourceAssetIds;
	bool m_Submitted = false;
#endif

private:
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Create
	CMapStaticChunkObject(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Clone
	CMapStaticChunkObject(const CMapStaticChunkObject& prototype);

public:
	~CMapStaticChunkObject() override;
	// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
	// 가상 호출 경로 · CMapStaticChunkObject::Initialize_Prototype(MapStaticChunkObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	HRESULT Initialize_Prototype() override
	{
		return S_OK;
	}
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Clone
	HRESULT Initialize(void* arg) override;
	// 호출 위치 · Loader.cpp의 CLoader::Ready_MapAuthoringCore
	static unique_ptr<CMapStaticChunkObject> Create(ComPtr<ID3D11Device>, ComPtr<ID3D11DeviceContext>);
	shared_ptr<CPrototype> Clone(void* arg) override;
};
NS_END
