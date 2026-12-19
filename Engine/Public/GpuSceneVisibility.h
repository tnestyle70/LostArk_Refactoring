#pragma once

#include "Engine_StdDefines.h"
#include <d3d11.h>
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#include <DirectXMath.h>
#include <wrl/client.h>
#include "Engine_Macro.h"

NS_BEGIN(Engine)

// Client는 원본 모델/재질과 bin 소유권을 유지한다. 이 계층은 불변 instance 자료의
// 가시성 판정과 기존 IA가 읽는 instance VB/indirect args만 만든다.
class ENGINE_DLL CGpuSceneVisibility final
{
public:
	static constexpr uint32_t InvalidBin = 0xffffffffu;
	// 일반 화면 오차 LOD는 0..4를 유지하고, 마지막 슬롯은 명시적 품질 완화에만 사용한다.
	static constexpr uint32_t OrdinaryLodCount = 5u;
	static constexpr uint32_t CoarseLodLevel = OrdinaryLodCount;
	static constexpr uint32_t LodCount = OrdinaryLodCount + 1u;
	// 주요 사용 위치 · MapGpuScene.cpp의 CMapGpuScene::Build_Resident
	// Stage에서 원본 인스턴스의 월드 구와 LOD별 bin을 GPU 버퍼에 올린다. Dispatch가 시야·거리 판정을 통과시킨 인스턴스만 결과에 쓴다.
	struct SOURCE_INSTANCE final
	{
		DirectX::XMFLOAT4 WorldSphere{};
		uint32_t LodBins[LodCount]{InvalidBin, InvalidBin, InvalidBin, InvalidBin, InvalidBin, InvalidBin};
		float WorldErrors[LodCount]{};
		float DistanceLimit = 0.f, MaximumPixels = 0.f;
		uint32_t ActiveSource = 0u;
		// bit 0: 변형/alpha 경계를 증명하지 못한 occludee는 HiZ만 건너뛴다.
		// bit 1: MeshLodEnabled일 때 화면 오차 대신 준비된 가장 낮은 폴리곤 단계를 선택한다.
		uint32_t Flags = 0u;
		// bit 2: 저장된 모델 거리 정책. 일반 LOD 옵션과 독립이며 slot 5가 후보 geometry다.
		float AuthoredMinDistance = 0.f;
		float AuthoredSphereRadius = 0.f; // culling margin을 더하기 전 원본 world sphere 반경(m)
	};
	// 주요 사용 위치 · MapGpuScene.cpp의 CMapGpuScene::Build_Resident
	// 원본 인덱스 범위와 base vertex, 인스턴스 수용량을 정한다. Stage가 간접 드로우 인자의 기본값과 출력 범위를 이 정의로 만든다.
	struct DRAW_BIN final
	{
		uint32_t IndexCount = 0u, FirstIndex = 0u;
		int32_t BaseVertex = 0;
		uint32_t Capacity = 0u;
	};
	// 주요 사용 위치 · MapGpuScene.cpp의 CMapGpuScene::Prepare_Frame
	// 렌더러가 이번 프레임의 뷰·투영·카메라와 화면 크기를 모아 가시성 판정에 넘긴다. 프레임 ID로 준비와 드로우의 결과가 섞이지 않게 한다.
	struct FRAME final
	{
		DirectX::XMFLOAT4X4 View{}, Projection{};
		DirectX::XMFLOAT3 Camera{};
		uint32_t Width = 0u, Height = 0u;
		uint64_t FrameId = 0u;
		float PixelError = 0.9f, DistanceScale = 1.f;
		bool DistanceEnabled = true, MeshLodEnabled = true, HiZEnabled = true, FrustumEnabled = true;
	};
	// 주요 사용 위치 · MapGpuScene.cpp의 CMapGpuScene::Is_Ready
	// Get_Draw가 해당 bin의 인스턴스 및 간접 인자 버퍼를 빌려준다. 드로우는 전달받은 버퍼의 오프셋과 stride를 함께 사용한다.
	struct DRAW_OUTPUT final
	{
		ID3D11Buffer* InstanceBuffer = nullptr;
		ID3D11Buffer* Arguments = nullptr;
		uint32_t Stride = 0u, InstanceByteOffset = 0u, ArgumentByteOffset = 0u;
	};
	// CGpuSceneVisibility가 준비·실행한 프레임 번호와 원본·활성 인스턴스 수를 기록한다. Get_Statistics는 소유 객체 안의 최신 기록을 참조한다.
	// 사용 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Get_Statistics.
	struct STATISTICS final
	{
		uint64_t FrameId = 0u;
		// ActiveSources는 mesh별 active lane 수, ActiveOwners는 중복을 뺀 배치 instance 수다.
		// HiZ 준비 문턱은 mesh 개수 증가로 바뀌지 않도록 ActiveOwners를 소비한다.
		uint32_t SourceInstances = 0u, Bins = 0u, ActiveSources = 0u, ActiveOwners = 0u;
		uint32_t Dispatches = 0u, UploadBytes = 0u;
		bool UsedHiZ = false, Ready = false;
		double PrepareCpuMs = 0., DispatchCpuMs = 0.;
	};
public:
	CGpuSceneVisibility& operator=(const CGpuSceneVisibility&) = delete;
	CGpuSceneVisibility(ID3D11Device* device, ID3D11DeviceContext* context);
	CGpuSceneVisibility(const CGpuSceneVisibility&) = delete;
	~CGpuSceneVisibility();

	// 전체 검증과 GPU 할당이 성공한 후에만 교체하므로 실패는 이전 resident scene을 보존한다.
	HRESULT Stage(
		span<const SOURCE_INSTANCE> instances,
		span<const uint8_t> payload,
		span<const DRAW_BIN> bins,
		uint32_t activeSourceCount,
		uint32_t stride);
	void Clear() noexcept;
	// final-camera callback은 owner/coarse/HLOD claim을 합친 active bit만 갱신한다.
	// mesh별 lane을 공유하는 호출자는 실제 활성 instance의 중복 없는 수를 전달한다.
	// 생략하면 활성 lane 수를 사용하며, 잘못된 owner 수는 GPU buffer와 통계를 변경하지 않는다.
	HRESULT Set_ActiveSources(span<const uint32_t> active, uint32_t activeOwnerCount = UINT32_MAX);
	void Set_FramePrepareCallback(function<HRESULT(const FRAME&)> callback);
	HRESULT Prepare_Frame(const FRAME& frame);
	HRESULT Dispatch(const FRAME& frame, ID3D11ShaderResourceView* currentHiZ = nullptr, uint32_t mipCount = 0u);
	void Invalidate_Frame() noexcept;
	bool Get_Draw(uint32_t bin, uint64_t frameId, DRAW_OUTPUT& output) const noexcept;
	const STATISTICS& Get_Statistics() const noexcept;

private:
	struct IMPL;
	unique_ptr<IMPL> m_Impl;

public:
	// CSO는 Engine DLL 옆의 배포 결과를 읽는다. 테스트만 별도 디렉터리를 넘긴다.
	HRESULT Initialize(const wchar_t* shaderDirectory = nullptr);
};

// 현재 프레임의 신뢰 가능한 불투명 정적 geometry만 입력한다. 이전 프레임 깊이나
// bounding box를 가림자로 쓰지 않아 카메라 이동/동적 오브젝트의 잘못된 가림을 막는다.
class ENGINE_DLL CGpuVisibilityHiZ final
{
public:
	CGpuVisibilityHiZ(ID3D11Device* device, ID3D11DeviceContext* context);
	~CGpuVisibilityHiZ();

public:
	HRESULT Begin_Depth(uint32_t width, uint32_t height);
	HRESULT End_Depth(bool validContributors);
	ID3D11ShaderResourceView* Get_SRV() const noexcept;
	uint32_t Get_MipCount() const noexcept;

private:
	struct IMPL;
	unique_ptr<IMPL> m_Impl;

public:
	HRESULT Initialize(const wchar_t* shaderDirectory = nullptr);
};
NS_END
