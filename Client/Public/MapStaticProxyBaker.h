#pragma once
#include "Client_Defines.h"
#include "Loading_MapCatalog.h"
#include "Model.h"

NS_BEGIN(Engine)
class CShader;
NS_END
NS_BEGIN(Client)
// A preparation-session owner. No scene files or global rendering options change.
class CMapStaticProxyBaker final
{
public:
	CMapStaticProxyBaker(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	~CMapStaticProxyBaker();

public:
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Stage_Proxy (proxy에 d.model 전달)
	HRESULT Prepare(
		span<const Engine::CModel::STATIC_CLUSTER_SOURCE> sources,
		span<const MAP_ASSET_RENDER_PROFILE> profiles,
		const shared_ptr<Engine::CModel>& proxy,
		string& error);
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Render
	static HRESULT Bind(const shared_ptr<Engine::CShader>& shader, const shared_ptr<Engine::CModel>& proxy);
	// 대표 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Initialize
	static uint64_t Estimate_AtlasBytes(const Engine::CModel::STATIC_PROXY_STATS& stats);
	// 호출 위치 · MapStaticChunkObject.cpp의 CMapStaticChunkObject::Stage_Proxy
	uint32_t Get_CacheHits() const;
	uint32_t Get_BakeCount() const;
	static constexpr const wchar_t* ShaderTag = L"Prototype_Component_Shader_VtxMeshMapProxy";
	// package 품질 측정에 사용한 공간/투영 척도다. 같은 숫자라도 metric 변경은
	// 허용 구도를 넓힐 수 있으므로 기존 manifest는 반드시 구면 척도로 해석한다.
	enum class REPLACEMENT_BOUNDS_METRIC : uint8_t
	{
		SPHERE_DIAMETER_V1,
		WORLD_AABB_RECT_DIAGONAL_V1
	};
	// AABB 척도는 별도 품질 검증한 package가 명시하고 targeted cutscene만 소비한다.
	// MapStaticProxyBaker.cpp의 CMapStaticProxyBaker::Prepare_Replacement에서 boundsMetric·maximumProjectedDiameterPixels 필드에 값을 기록한다.
	// MapStaticBatchObject.cpp의 CMapStaticBatchObject::Prepare_ColorProxySelection에서 boundsMetric 값을 읽는다.
	struct REPLACEMENT_LIMITS final
	{
		float maximumProjectedDiameterPixels = 0.f;
		float minimumSurfaceDistanceMetres = 0.f;
		REPLACEMENT_BOUNDS_METRIC boundsMetric = REPLACEMENT_BOUNDS_METRIC::SPHERE_DIAMETER_V1;
		// AABB package를 비대상/일반 화면에서 소비할 때 기존 구면 계약을 보존한다.
		// 새 metric의 manifest에서만 필수이며 parse/validate 전 0은 사용할 수 없다.
		float maximumSphereFallbackDiameterPixels = 0.f;
		float minimumSphereFallbackSurfaceDistanceMetres = 0.f;
	};
	// optional package index만 조회한다. 미지원 18,550 batch의 placement payload 할당을 피한다.
	// 선택적인 error 출력은 index 부재/손상을 미지원 asset과 구분하기 위한 로딩 시 진단이다.
	// 대표 호출 위치 · MapStaticProxyBaker.cpp의 CMapStaticProxyBaker::Prepare_Replacement (assetId에 asset.id 전달)
	bool Has_Replacement(const string& assetId, string* error = nullptr);
	// 모든 원본 mesh/placement를 표현할 자원과 native 재질 출처를 검증한 뒤 한 번에 commit한다.
	// S_FALSE는 미지원 모델/재질, 실패 HRESULT는 손상/변경된 package·의존 파일/자원 실패이며 출력은 보존한다.
	// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Prepare_ColorProxy (outputProxy에 staged->Model 전달)
	// staged의 값을 출력 참조 outputProxy로 옮긴다.
	HRESULT Prepare_Replacement(
		const shared_ptr<Engine::CModel>& originalModel,
		const MAP_ASSET_ENTRY& asset,
		span<const Engine::CModel::STATIC_PROXY_PLACEMENT_SOURCE> sources,
		shared_ptr<Engine::CModel>& outputProxy,
		shared_ptr<Engine::CShader>& outputShader,
		REPLACEMENT_LIMITS& outputLimits,
		string& error);
	// main thread의 최종 선택 preflight와 실제 draw가 같은 SRV/instance/live RNM 입력을 쓴다.
	// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_ColorProxy (proxy에 proxy.Model 전달)
	static HRESULT Bind_Replacement(
		const shared_ptr<Engine::CShader>& shader,
		const shared_ptr<Engine::CModel>& proxy,
		const shared_ptr<Engine::CModel>& originalModel);

private:
	struct STATE;
	unique_ptr<STATE> m_State;

};
NS_END
