#pragma once

#include "Engine_StdDefines.h"
// 화면 오차에 따른 LOD 선택 입력을 사용한다.
#include "MeshLod.h"
// 원본 VTXMESH의 위치/법선/UV/색상 채널을 단순화 입력으로 읽는다.
#include "Engine_VertexTypes.h"

NS_BEGIN(Engine)

struct MODEL_MESH_DATA;

// 추가 불변 인덱스 범위가 원본 vertex buffer를 공유한다.
// 기본 경로와 shadow는 원본 mesh의 index buffer를 계속 사용한다.
class CStaticMeshLod final
{
public:
	// 설치본 적중·누락·거절, 로컬 적중과 새 생성 수를 따로 누적한다. Get_PackageStatistics가 어떤 경로에서 LOD를 준비했는지 돌려준다.
	// 사용 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Get_PackageStatistics.
	struct PACKAGE_STATS final
	{
		uint64_t installedHits = 0u, installedMisses = 0u, installedRejected = 0u;
		uint64_t localHits = 0u, generated = 0u;
	};
	// 주요 사용 위치 · Model.cpp의 CModel::Bake_StaticMeshLodPackage
	// Bake가 만든 패키지의 상대 경로와 메시별 인덱스 수·오차·품질 측정치를 모아 게시 측에서 실제 생성한 범위를 기록할 수 있게 한다.
	struct BAKE_RESULT final
	{
		std::filesystem::path relativeFile;
		uint32_t vertexCount = 0u, sourceIndices = 0u, ordinaryRanges = 0u;
		array<uint32_t, MESH_LOD_RANGE_COUNT> indexCounts{};
		array<float, MESH_LOD_RANGE_COUNT> localErrors{};
		MESH_LOD_PREVIEW_METRICS sourceMetrics{};
		array<MESH_LOD_PREVIEW_METRICS, MESH_LOD_PROTECTED_COUNT> previewMetrics{};
		uint32_t recommendedLevel = 0u;
	};
	// Client가 loader 시작 전에 설치 root를 한 번 지정한다. 첫 runtime 준비 이후 다른 root로 바꾸지 않는다.
	static HRESULT Set_InstalledPackageRoot(const std::filesystem::path& root);
	static PACKAGE_STATS Get_PackageStatistics();
	// CMesh와 offline baker가 같은 순서/수식으로 변환한다. texture와 D3D 자원은 생성하지 않는다.
	static HRESULT Prepare_Vertices(const MODEL_MESH_DATA& mesh, fmatrix_t preTransform, vector<VTXMESH>& result);
	// 원본과 동일한 v6 codec/simplifier 결과만 outputRoot에 원자 저장하고 다시 읽어 검증한다.
	static HRESULT Bake(
		span<const VTXMESH> vertices,
		span<const uint32_t> indices,
		bool_t preserveAttributes,
		const std::filesystem::path& outputRoot,
		BAKE_RESULT& report);
	// 중간 크기 건물도 원경 LOD를 준비하되 원본 정점/재질과 보더는 유지한다.
	static constexpr size_t MINIMUM_INDICES = 512u * 3u;
	static constexpr size_t ORDINARY_RANGES = 5u;
	// 일반 단계가 일부 생성되지 않아도 실험용 범위가 일반 단계로 승격되지 않는 고정 slot이다.
	static constexpr uint32_t COARSE_LEVEL = 5u;
	static constexpr size_t MAXIMUM_RANGES = MESH_LOD_RANGE_COUNT;
	static constexpr size_t ATTRIBUTE_MINIMUM_INDICES = 128u * 3u;
	// 결합 인덱스 버퍼의 범위다. firstIndex/indexCount는 바이트가 아니라 uint32 인덱스 원소 단위다.
	// 주요 사용 위치 · Mesh.cpp의 CMesh::Get_StaticLodRange
	struct SELECTION final
	{
		uint32_t indexCount = 0u;
		uint32_t firstIndex = 0u;
		uint32_t level = 0u;
	};

	// 뷰 공간 bounds와 화면 오차로 범위를 선택한다. 입력 오류는 출력 보존, 정상 입력에서 축소가 불가능하면 level 0을 반환한다.
	HRESULT Select_Range(const MESH_SCREEN_LOD_DESC& view, SELECTION& result) const;
	// 소유 COM 참조를 늘리지 않는 조회다. 반환 포인터 사용 동안 이 LOD 객체를 유지해야 한다.
	// 대표 호출 위치 · Mesh.cpp의 CMesh::Render
	ID3D11Buffer* Get_IndexBuffer() const
	{
		return m_IndexBuffer.Get();
	}
	// GPU bin은 이 불변 범위를 args에 넣고 instanceCount만 갱신한다. 실패 시 출력 보존.
	bool_t Get_Range(uint32_t level, SELECTION& result, f32_t& localError) const;
	// 옵션 상태와 무관한 불변 생성 결과다. 실험 slot만 있는 mesh를 일반 가림자 제외로 오인하지 않는다.
	// 대표 호출 위치 · Mesh.cpp의 CMesh::Get_StaticLod
	bool_t Has_OrdinaryRanges() const
	{
		return m_RangeCount > 1u;
	}
	// GPU resident 준비와 CPU draw가 동일한 명시 후보를 조회한다. 없는 후보는 원본 범위다.
	bool_t Get_PreviewRange(MESH_LOD_PREVIEW_MODE mode, SELECTION& result, f32_t& localError) const;

private:
	static HRESULT Create_Internal(
		ID3D11Device* device,
		span<const VTXMESH> vertices,
		span<const uint32_t> indices,
		shared_ptr<CStaticMeshLod>& result,
		bool_t preserveAttributes,
		const std::filesystem::path* outputRoot,
		BAKE_RESULT* report);
	// count/first는 인덱스 원소 단위, error는 원본 로컬 공간 길이다. Select_Range가 배율과 투영으로 픽셀 오차를 계산한다.
	// 사용 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Select_Range 및 Get_Range가 m_Ranges에서 거리별 드로우 범위를 조회한다.
	struct RANGE final
	{
		uint32_t count = 0u, first = 0u;
		f32_t error = 0.f;
	};
	array<RANGE, MAXIMUM_RANGES> m_Ranges{};
	// 0~4의 연속 일반 범위 수다. slot5의 존재는 그 count로 별도 판정한다.
	uint32_t m_RangeCount = 0u;
	uint32_t m_iRecommendedLevel = 0u;
	ComPtr<ID3D11Buffer> m_IndexBuffer;

public:
	// 원본 vertex/index는 호출 중에만 차용하고 파생 GPU 인덱스 버퍼를 소유한다.
	// 진입 시 result를 비운다. 생성 생략은 S_FALSE이며 실패 시 이전 result를 보존하는 함수는 아니다.
	static HRESULT Create(
		ID3D11Device* device,
		span<const VTXMESH> vertices,
		span<const uint32_t> indices,
		shared_ptr<CStaticMeshLod>& result,
		bool_t preserveAttributes = false);
};

NS_END
