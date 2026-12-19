#pragma once

// 뷰 공간 구·투영 픽셀 계수·설정값에 사용할 공통 수학 타입을 가져온다.
#include "Engine_Defines.h"

NS_BEGIN(Engine)

// 기존 일반 단계는 화면 오차 선택용이다. 명시 후보 ID는 생성 성공 여부와 무관하게 고정한다.
enum class MESH_LOD_PREVIEW_MODE : uint32_t
{
	AUTO = 0u,
	ORIGINAL,
	HALF,
	THIRD,
	QUARTER,
	SIXTH,
	EIGHTH,
	LEGACY_EIGHTH,
	RECOMMENDED,
	END
};
inline constexpr uint32_t MESH_LOD_RANGE_COUNT = 11u;
inline constexpr uint32_t MESH_LOD_PROTECTED_FIRST = 6u;
inline constexpr uint32_t MESH_LOD_PROTECTED_COUNT = 5u;
inline constexpr uint32_t MESH_LOD_PREVIEW_GENERATED = 1u;
inline constexpr uint32_t MESH_LOD_PREVIEW_TARGET_REACHED = 2u;
inline constexpr uint32_t MESH_LOD_PREVIEW_QUALITY_ACCEPTED = 4u;
inline constexpr uint32_t MESH_LOD_PREVIEW_UV_INVERTED_SHIFT = 8u;
inline constexpr uint32_t MESH_LOD_PREVIEW_UV_UNKNOWN_SHIFT = 12u;
inline constexpr uint32_t MESH_LOD_PREVIEW_KNOWN_FLAGS = 0x7707u;

// CPU bake에서 실제 인덱스를 조사한 수치다. GPU 실행 정점 수나 시각 품질 보증이 아니다.
// 원본에서 비퇴화 UV 면을 가진 채널만 activeUvMask에 기록한다. 밀도는 UV 길이/모델 길이이며
// 원본의 인접 면 밀도 범위를 벗어난 배율을 기록한다. 추천 정책 한계는 2배다.
// flags의 8~10bit는 UV별 방향 반전, 12~14bit는 원본 부호 혼합/퇴화로 방향 미확정이다.
// 원본부터 mirrored인 island는 허용하지만 활성 UV의 반전/미확정 후보는 추천하지 않는다.
// 주요 사용 위치 · StaticMeshLod.cpp의 MeasurePreviewQuality
struct MESH_LOD_PREVIEW_METRICS final
{
	uint32_t targetIndexCount = 0u;
	uint32_t actualIndexCount = 0u;
	uint32_t referencedVertexCount = 0u;
	uint32_t triangleCount = 0u;
	uint32_t geometricDegenerateTriangles = 0u;
	uint32_t normalFlipTriangles = 0u;
	array<uint32_t, 3> uvDegenerateTriangles{};
	array<f32_t, 3> maximumUvDensityRatio{};
	f32_t localError = 0.f;
	uint32_t flags = 0u;
	uint32_t activeUvMask = 0u;
	f32_t totalSurfaceArea = 0.f;
	f32_t normalFlippedAreaFraction = 0.f;
	array<f32_t, 3> uvDegenerateAreaFractions{};
};

// 제출할 모든 인스턴스를 포함하는 보수적인 뷰 공간 범위다. geometry 상세 단계만 선택하며
// 표시 여부와 light-volume shadow pass 선택은 호출자가 계속 담당한다.
// 주요 사용 위치 · DeployPropObject.cpp의 CDeployPropObject::Render_Static
struct MESH_SCREEN_LOD_DESC final
{
	float4_t viewBounds = {};       // 뷰 공간 중심 XYZ와 반지름
	float2_t projectionPixels = {}; // 투영 대각 성분의 절댓값 × viewport 픽셀 크기 / 2
	// 로컬 단순화 오차를 월드 길이로 환산할 인스턴스 최대 배율이다.
	f32_t maximumScale = 0.f;
	// 뷰 공간 깊이의 근평면과 허용 화면 오차(픽셀)다. 실제 선택은 Select_Range가 입력 유효성과 여유 폭을 함께 확인한다.
	f32_t nearPlane = 0.f;
	f32_t maximumPixelError = 0.25f;
	// 보이는 각 인스턴스의 뷰 공간 구를 합쳐 만든 선택적 경계다.
	// 전체를 감싸는 단일 구와 달리 가로 방향의 배치 간격이 최소 깊이를 부풀리지 않는다.
	float2_t maximumAbsViewXY = {};
	f32_t minimumViewDepth = 0.f;
	bool_t hasTightViewBounds = false;
	// 호출자가 입증한 두 표현 사이의 추가 변형 오차(월드 m)다. 원본 변형의 가시
	// bounds도 호출자가 포함해야 한다. 근거 없는 wind 진폭을 여기에 추정하지 않는다.
	f32_t additionalWorldError = 0.f;
	// CModel이 알파/vertex paint/terrain 재질에 강한 속성 가중치 cache를 선택한다.
	bool_t attributeSensitive = false;
	// 소유 장면의 명시적인 저품질 preview에서만 가장 작은 파생 범위를 요청한다.
	// false이면 기존 화면 오차 선택을 유지하며 카메라·재질·표시 여부는 바꾸지 않는다.
	bool_t forceCoarsest = false;
	// 명시 모드는 기존 forceCoarsest보다 우선한다. AUTO만 종전 화면 오차/호환 선택을 사용한다.
	MESH_LOD_PREVIEW_MODE previewMode = MESH_LOD_PREVIEW_MODE::AUTO;
};

NS_END
