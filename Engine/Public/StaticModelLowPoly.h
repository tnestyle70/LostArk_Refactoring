#pragma once

#include "Engine_StdDefines.h"
// 저작 도구가 원본 WModel을 CPU에서 읽고 일반 CModel이 읽는 순차 저폴리 binary를 만든다.
// GPU 객체, 선택 placement, 저장 catalog의 소유권은 이 Engine 경계에 들어오지 않는다.
#include "BinaryAsset/ModelAssetData.h"

NS_BEGIN(Engine)

// 주요 사용 위치 · MapModelLowPolyService.cpp의 Generate
// 저폴리 빌드 호출자가 원하는 삼각형 비율과 허용 상대 오차를 지정한다. Build가 원본 표면과 후보를 비교하는 기준이다.
struct STATIC_MODEL_LOW_POLY_OPTIONS final
{
	// 삼각형 index 수의 목표 잔존 비율이다. 경계/속성/오차 제약 때문에 달성하지 못할 수 있다.
	f32_t targetRatio = .125f;
	// meshoptimizer의 mesh extents 기준 상대 오차 한계다. 픽셀 오차나 시각 품질 보증이 아니다.
	f32_t maxRelativeError = .02f;
};

// 주요 사용 위치 · StaticModelLowPoly.cpp의 Simplify
// 메시 하나에서 원본과 결과의 정점·인덱스 수 및 품질 검사 결과를 보관한다. 전체 보고서에 메시별 근거가 남는다.
struct STATIC_MODEL_LOW_POLY_MESH_REPORT final
{
	uint32_t meshIndex = 0u, materialIndex = 0u;
	uint32_t sourceVertexCount = 0u, sourceIndexCount = 0u;
	uint32_t vertexCount = 0u, indexCount = 0u, targetIndexCount = 0u;
	f32_t relativeError = 0.f;
	bool_t targetReached = false, reduced = false;
	string status;
};

// 빌드에 쓴 옵션과 모든 메시의 결과 및 총량을 소유한다. 원본과 파생 모델을 비교하거나 저장 결과를 진단할 때 이 보고서를 사용한다.
// 사용 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build가 생성 결과의 report에 변환·검증 통계를 기록한다.
struct STATIC_MODEL_LOW_POLY_REPORT final
{
	STATIC_MODEL_LOW_POLY_OPTIONS options;
	uint64_t sourceVertexCount = 0u, sourceIndexCount = 0u;
	uint64_t vertexCount = 0u, indexCount = 0u, targetIndexCount = 0u;
	bool_t targetReached = false, reduced = false;
	// 유지한 decoded 정점·채널과 재질 값을 보존한다. materialSectionPreserved는 기존 보고서 필드명이며
	// 새 binary의 재질 값 보존을 뜻한다. 새 면의 보간 결과까지 같다는 뜻은 아니다.
	bool_t vertexChannelsPreserved = false, materialSectionPreserved = false;
	string sourceSha256, outputSha256;
	vector<STATIC_MODEL_LOW_POLY_MESH_REPORT> meshes;
};

class CStaticModelLowPolyArtifact;
// 주요 사용 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
// Build가 보고서와 저장 가능한 불변 artifact를 함께 넘긴다. 호출자가 결과를 보유한 뒤 Save 단계에서 파일로 기록한다.
struct STATIC_MODEL_LOW_POLY_RESULT final
{
	STATIC_MODEL_LOW_POLY_REPORT report;
	// 작업 결과는 불변 소유 객체다. UI가 원본 모델/배치 포인터를 worker에 넘길 필요가 없다.
	shared_ptr<const CStaticModelLowPolyArtifact> artifact;
};

class ENGINE_DLL CStaticModelLowPoly final
{
public:
	// Client의 단일 background 작업이 호출한다. 원본 decode, 속성 고려 단순화, compact
	// vertex/index와 순차 .lowpolybin bytes를 stage한다. GPU·원본 파일·출력 파일은 변경하지 않는다.
	// 입력/출력 파일128MiB, mesh별1M vertex/3M index 및512MiB 작업 추정 상한을 적용한다.
	// 추정값은 allocator/OS의 실제 RSS 제한이 아니다. Client는 동시 Build를 하나로 제한한다.
	// cancel은 호출 동안 살아 있어야 한다. meshopt 한 번의 호출은 중단할 수 없으므로
	// mesh 전후에 협력 취소를 확인하며 실패/취소 때 기존 result를 그대로 보존한다.
	static HRESULT Build(
		const MODEL_ASSET_LOAD_DESC& source,
		const STATIC_MODEL_LOW_POLY_OPTIONS& options,
		const atomic_bool* cancel,
		STATIC_MODEL_LOW_POLY_RESULT& result,
		string& error);

	// background 저장 작업이 호출한다. 같은 디렉터리의 임시 파일을 제품 decoder로 읽어
	// 정점/UV/재질 경로·수치를 다시 대조하고 원본 freshness를 확인한 뒤 새 파일로 이동한다.
	// 이미 다른 파일이 있으면 덮어쓰지 않는다. catalog의 CAS 저장/현재 화면 반영은 Client 책임이다.
	// output은 원본과 다른 절대 .lowpolybin 경로다. decode 뒤 재Encode bytes까지 비교해
	// geometry·재질 값과 texture 경로가 바뀌면 거절한다. 기존 WModel 저작본 읽기는 Client가 유지한다.
	static HRESULT Save(const STATIC_MODEL_LOW_POLY_RESULT& result, const std::filesystem::path& output, string& error);
};

NS_END
