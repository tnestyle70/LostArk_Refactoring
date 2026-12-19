#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "imgui.h"
#include "Engine_RenderTypes.h"
#include "RenderingBenchmark.h"
#include "RenderingProfileService.h"
#include "GameInstance.h"
#include "Level_KoukuSaydonArena.h"
#include "Presentation_Manager.h"
#include "MapAssetRenderUtils.h"
#include "UserSettingsDocument.h"
#include <numeric>
#include <locale>
#include <cstdio>
#include <dxgi.h>

using ExperimentField = Client::RENDERING_EXPERIMENT_FIELD;
enum class RecipeKind
{
	Workload,
	Filter,
	Contribution,
	Display
};
// RenderingBenchmark.cpp의 CRenderingBenchmark::Finalize에서 Goal·Id 값을 읽는다.
struct FExperimentRecipe final
{
	const char* Id;
	const char* Name;
	ExperimentField Field;
	ExperimentField RequiredEnabled;
	bool SourceRequired;
	RecipeKind Kind;
	double Low, High;
	int Steps;
	const char* Goal;
	const char* Metrics;
	const char* Boundary;
};
static constexpr auto NoGate = ExperimentField::COUNT;
static constexpr const char* QualitySuiteRowId = "suite.dx11-quality-expansion";
static constexpr FExperimentRecipe ExperimentRecipes[] = {
	{"texture.mip",
	 "표면 텍스처 mip 0/1/2/3",
	 ExperimentField::TEXTURE_MIN_MIP,
	 NoGate,
	 false,
	 RecipeKind::Filter,
	 0,
	 3,
	 4,
	 "최상 해상도부터 허용할 표면 mip을 비교합니다.",
	 "표면 디테일·Render.World GPU ms, 같은 카메라·거리",
	 "실제 보유 mip만 사용합니다. UI·lookup·native Effect sampler는 보존하며 VRAM 상주량을 줄이지 않습니다."},
	{"ao.horizon",
	 "기존 SSAO / Horizon AO",
	 ExperimentField::HORIZON_AO_ENABLED,
	 ExperimentField::SSAO_ENABLED,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "동일한 depth/normal 수신면에서 가림 horizon 탐색과 기존 SSAO를 비교합니다.",
	 "Render.SSAO GPU ms, 접촉 음영·평면·얇은 형상의 halo",
	 "현재 SSAO 수신면과 blur를 공유하는 자체 horizon 근사입니다. GTAO나 HBAO+ SDK가 아닙니다."},
	{"ssr.refinement",
	 "SSR 교차 구간 세부 탐색",
	 ExperimentField::SSR_REFINEMENT_ENABLED,
	 ExperimentField::SSR_ENABLED,
	 true,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "거친 step 사이의 반사 hit를 추가 탐색하는 효과를 비교합니다.",
	 "Render.SSR GPU ms, 같은 반사면의 누락·잘못된 교차",
	 "화면의 단일 depth 교차 보정입니다. 가려진 면·화면 밖 정보는 복원하지 않습니다."},
	{"ssr.roughnessFilter",
	 "SSR roughness 반사 필터",
	 ExperimentField::SSR_ROUGHNESS_FILTER_ENABLED,
	 ExperimentField::SSR_ENABLED,
	 true,
	 RecipeKind::Filter,
	 0,
	 1,
	 2,
	 "거칠기에 따른 hit 주변 radiance 필터와 반사 디테일을 비교합니다.",
	 "Render.SSR GPU ms, 거친 표면·depth/normal 경계의 반사 번짐",
	 "depth/normal 경계로 제한한 화면 필터이며 다중 반사 ray·시간 누적·환경 convolution은 아닙니다."},
	{"ssao.pass",
	 "SSAO 패스 ON/OFF",
	 ExperimentField::SSAO_ENABLED,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "화면 공간 AO 패스와 최종 차폐 기여가 필요한지 비교합니다.",
	 "Render.SSAO GPU/self, Render.Combined, GPU frame P99, PSInvocations",
	 "간접광 전체 OFF가 아닙니다. depth/normal·카메라·해상도·노출을 고정합니다."},
	{"ssao.samples",
	 "SSAO 샘플 수 4/8/12",
	 ExperimentField::SSAO_SAMPLES,
	 ExperimentField::SSAO_ENABLED,
	 false,
	 RecipeKind::Workload,
	 4,
	 12,
	 3,
	 "실제 sample loop 수와 AO 품질/시간의 관계를 조사합니다.",
	 "Render.SSAO GPU ms/P99, GPU frame, PSInvocations, halo/noise",
	 "샘플 수를 줄여도 PS 호출 수는 같을 수 있습니다. ms 개선률을 sample 비율로 단정하지 않습니다."},
	{"ssao.radius",
	 "SSAO 반경",
	 ExperimentField::SSAO_RADIUS,
	 ExperimentField::SSAO_ENABLED,
	 false,
	 RecipeKind::Filter,
	 .25,
	 2,
	 5,
	 "차폐 범위와 얇은 표면 halo를 비교합니다. bias보다 크고 fade 이하인 값만 준비합니다.",
	 "Render.SSAO GPU ms, 동일 화면의 접촉 차폐·halo",
	 "반경은 거리 입력이며 sample count가 아닙니다. 실행 loop 수가 같아도 결과가 달라집니다."},
	{"shadow.pass",
	 "방향광 그림자 ON/OFF",
	 ExperimentField::SHADOW_ENABLED,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "caster 생성과 receiver shadow 비교를 합친 기능의 총 기여를 조사합니다.",
	 "Render.Shadow StaticBuild/Dynamic/CacheCopy, Render.Lights/Combined, draw/index, cache hit/miss",
	 "그림자 해상도는 고정입니다. cache warm/cold·caster·light pose를 동일하게 유지합니다."},
	{"shadow.pcf",
	 "PCF kernel 1/9/25",
	 ExperimentField::PCF_RADIUS,
	 ExperimentField::SHADOW_ENABLED,
	 false,
	 RecipeKind::Workload,
	 0,
	 2,
	 3,
	 "receiver 깊이 필터 sample 수와 경계 품질을 비교합니다.",
	 "Render.Lights/Render.Combined GPU, PSInvocations, Render.Shadow draw/index",
	 "radius0/1/2는1/9/25위치이며 dynamic baked는위치당2depth입니다. caster draw 감소 실험이 아닙니다."},
	{"shadow.strength",
	 "그림자 합성 강도",
	 ExperimentField::SHADOW_STRENGTH,
	 ExperimentField::SHADOW_ENABLED,
	 false,
	 RecipeKind::Contribution,
	 0,
	 1,
	 5,
	 "그림자의 영상 기여를 분리합니다.",
	 "같은 caster 조건의 화면·GPU ms·draw/index",
	 "강도0은 shadow pass OFF가 아니며 연산 제거를 보장하지 않습니다."},
	{"bloom.pass",
	 "Bloom 패스 ON/OFF",
	 ExperimentField::BLOOM_ENABLED,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "half-resolution Bloom 필터 전체의 시간과 영상 효과를 비교합니다.",
	 "Render.Bloom GPU/self, Render.Final, GPU P99, PSInvocations",
	 "Bloom은 GI가 아닙니다. 노출·threshold·HDR 장면을 고정합니다."},
	{"bloom.intensity",
	 "Bloom 강도 (패스 유지)",
	 ExperimentField::BLOOM_INTENSITY,
	 ExperimentField::BLOOM_ENABLED,
	 false,
	 RecipeKind::Contribution,
	 0,
	 2,
	 5,
	 "Bloom을 계속 실행하면서 번짐의 기여만 확인합니다.",
	 "Render.Bloom/Final GPU, 밝은 경계·클리핑",
	 "강도0과 패스 OFF의 비용 차이는 다른 실험으로 구분합니다."},
	{"bloom.threshold",
	 "Bloom 임계값",
	 ExperimentField::BLOOM_THRESHOLD,
	 ExperimentField::BLOOM_ENABLED,
	 false,
	 RecipeKind::Filter,
	 .5,
	 2,
	 5,
	 "어떤 HDR 밝기가 번짐으로 들어가는지 비교합니다.",
	 "Render.Bloom GPU, HDR/highlight 화면",
	 "threshold는 밝기 입력입니다. 노출 변경을 함께 적용하면 단일 원인 비교가 아닙니다."},
	{"fxaa.pass",
	 "FXAA ON/OFF",
	 ExperimentField::FXAA_ENABLED,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "현재 공간 AA의 화면 효과와 최종 패스 비용을 비교합니다.",
	 "Render.Final GPU/PS, 가는 선·원거리 가장자리",
	 "Mario의 저장된 OFF를 바꾸지 않습니다. 이 버튼은 명시적 세션 실험이며 TAA/TSR이 아닙니다."},
	{"fxaa.blend",
	 "FXAA subpixel blend",
	 ExperimentField::FXAA_BLEND,
	 ExperimentField::FXAA_ENABLED,
	 false,
	 RecipeKind::Filter,
	 0,
	 1,
	 5,
	 "subpixel 필터 기여와 선명도의 균형을 비교합니다.",
	 "Render.Final GPU ms, 가장자리·텍스트 선명도",
	 "MSAA sample 수나 내부 render resolution을 조절하지 않습니다."},
	{"pbr.directDiffuse",
	 "PBR 직접 diffuse 기여",
	 ExperimentField::PBR_DIFFUSE,
	 NoGate,
	 true,
	 RecipeKind::Contribution,
	 0,
	 1,
	 2,
	 "지원 map PBR 표면의 직접 확산광 성분을 분리합니다.",
	 "Render.Lights/Combined GPU, light records/draw, PSInvocations와 화면",
	 "광원 제거가 아닙니다. scale0이어도 광원 제출·BRDF 연산이 유지될 수 있습니다."},
	{"pbr.directSpecular",
	 "PBR 직접 specular 기여",
	 ExperimentField::PBR_SPECULAR,
	 NoGate,
	 true,
	 RecipeKind::Contribution,
	 0,
	 1,
	 2,
	 "지원 map PBR의 직접 반사 성분을 분리합니다.",
	 "Render.Lights/Combined GPU, roughness 고정 화면",
	 "환경 반사 기여는 그대로이며 source character의 별도 경로까지 바뀌지 않습니다."},
	{"pbr.baked",
	 "MapPBR 간접 diffuse 기여",
	 ExperimentField::PBR_BAKED,
	 NoGate,
	 true,
	 RecipeKind::Contribution,
	 0,
	 1,
	 2,
	 "지원 MapPBR의 RNM 및 native SH·hemisphere·ambient 간접 diffuse 기여를 확인합니다.",
	 "Render.Combined GPU/PS, 직접광·노출 고정 화면",
	 "BG RNM은 별도입니다. 지원 PBR의 간접 diffuse 합계를 바꾸며 RNM만의 비용이나 dynamic GI 실험이 아닙니다."},
	{"pbr.environment",
	 "IBL 환경 specular 기여",
	 ExperimentField::PBR_ENVIRONMENT,
	 NoGate,
	 true,
	 RecipeKind::Contribution,
	 0,
	 1,
	 2,
	 "환경 cubemap 반사가 실제 표면에 기여하는지 분리합니다.",
	 "Render.Combined GPU/PS, environment asset·roughness 고정",
	 "SSR/planar/ray reflection이 아닙니다. 필요한 환경 입력이 없으면 화면 차이가 없을 수 있습니다."},
	{"pbr.cubeDiffuse",
	 "Cube diffuse 기여",
	 ExperimentField::PBR_CUBE,
	 NoGate,
	 true,
	 RecipeKind::Contribution,
	 0,
	 1,
	 2,
	 "환경에서 근사한 확산 간접광의 기여를 분리합니다.",
	 "Render.Combined GPU/PS, SH/환경 입력·RNM 고정",
	 "일부 family/환경 입력에 한정되며 모든 object의 GI를 끄지 않습니다."},
	{"pbr.normal",
	 "PBR normal 강도",
	 ExperimentField::NORMAL_STRENGTH,
	 NoGate,
	 true,
	 RecipeKind::Filter,
	 0,
	 1,
	 5,
	 "노멀 입력이 직접광·환경 반사에서 만드는 형태 차이를 비교합니다.",
	 "Render.Combined GPU, 하이라이트·표면 디테일",
	 "normal texture를 제거하거나 sampling을 건너뛰는 설정은 아닙니다."},
	{"pbr.roughness",
	 "PBR roughness offset",
	 ExperimentField::ROUGHNESS_OFFSET,
	 NoGate,
	 true,
	 RecipeKind::Filter,
	 -.25,
	 .25,
	 5,
	 "표면 거칠기와 직접/환경 반사 분포를 비교합니다.",
	 "Render.Lights/Combined GPU, specular 폭·환경 mip 결과",
	 "입력에 offset을 적용합니다. 재질별 최종 roughness clamp와 family 차이를 확인합니다."},
	{"fog.pass",
	 "높이 안개 ON/OFF",
	 ExperimentField::FOG_ENABLED,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "현재 height/exponential fog의 영상 기여와 해당 합성 비용을 비교합니다.",
	 "Render.Combined/SceneHDR GPU, PSInvocations, 원거리 대비",
	 "volumetric froxel/raymarch 실험이 아닙니다. 시간에 따른 안개 변화는 고정 replay되지 않습니다."},
	{"fog.density",
	 "높이 안개 밀도",
	 ExperimentField::FOG_DENSITY,
	 ExperimentField::FOG_ENABLED,
	 false,
	 RecipeKind::Contribution,
	 0,
	 .1,
	 5,
	 "같은 높이·거리에서 안개 감쇠 입력을 비교합니다.",
	 "Render.Combined GPU, 원거리 대비·색",
	 "density는 매질 입력이며 raymarch step이나 volumetric quality가 아닙니다."},
	{"ssgi.pass",
	 "실험 SSGI ON/OFF",
	 ExperimentField::SSGI_ENABLED,
	 NoGate,
	 true,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "화면에 보이는 diffuse bounce 근사 기여와 추가 GPU 비용을 비교합니다.",
	 "Render.SSGI GPU/self + Render.ScreenSpaceLighting.Copy, GPU frame P99, PSInvocations",
	 "marker3 MapPBR 수신만 지원합니다. 기존 RNM/IBL을 유지하는 추가 기여이며 Lumen·광선추적·에너지 보존 GI가 아닙니다."},
	{"ssgi.resolution",
	 "SSGI 전체 / 절반 해상도",
	 ExperimentField::SSGI_HALF_RESOLUTION,
	 ExperimentField::SSGI_ENABLED,
	 true,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "동일한 ray 수에서 GI 계산 해상도와 경계 보존 합성의 품질·비용을 비교합니다.",
	 "Render.SSGI.GatherHalf / ResolveHalf GPU + Copy, GPU frame P99",
	 "절반 해상도는 depth·normal을 이용해 합성합니다. 화면 밖·temporal 복원은 없으며 전체 프레임 비용이 1/4이 되는 것은 아닙니다."},
	{"ssgi.samples",
	 "SSGI 샘플 4/8/16",
	 ExperimentField::SSGI_SAMPLES,
	 ExperimentField::SSGI_ENABLED,
	 true,
	 RecipeKind::Workload,
	 4,
	 16,
	 3,
	 "같은 화면·반경에서 sample 수와 공간 노이즈/시간의 관계를 비교합니다.",
	 "Render.SSGI/SSR GPU ms/P99 + Copy, 얇은 표면·접촉 누락",
	 "temporal history는 없습니다. sample 비율과 ms 개선률은 같지 않습니다."},
	{"ssgi.radius",
	 "SSGI 검색 반경",
	 ExperimentField::SSGI_RADIUS,
	 ExperimentField::SSGI_ENABLED,
	 true,
	 RecipeKind::Filter,
	 .5,
	 8,
	 5,
	 "화면에서 간접광을 찾는 공간 범위와 빛 번짐을 비교합니다.",
	 "Render.SSGI/SSR GPU ms + Copy, 화면 경계·접촉 light leak",
	 "화면 밖·가려진 radiance를 복원하지 않습니다. radius는 bounce 횟수가 아닙니다."},
	{"ssgi.strength",
	 "SSGI 기여 강도",
	 ExperimentField::SSGI_STRENGTH,
	 ExperimentField::SSGI_ENABLED,
	 true,
	 RecipeKind::Contribution,
	 0,
	 1,
	 5,
	 "기존 baked/IBL 위에 더하는 screen-space 간접 성분을 분리합니다.",
	 "Render.SSGI/SSR GPU ms + Copy, 같은 노출·RNM·환경광의 화면",
	 "강도 0은 ray 탐색을 조기 종료하지만 full-screen 패스·복사는 남습니다. 기존 간접광과 중복되어 과밝아질 수 있습니다."},
	{"ssr.pass",
	 "실험 SSR ON/OFF",
	 ExperimentField::SSR_ENABLED,
	 NoGate,
	 true,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "현재 화면의 specular reflection 근사와 비용을 비교합니다.",
	 "Render.SSR GPU/self + Render.ScreenSpaceLighting.Copy, GPU P99, PSInvocations",
	 "marker3 MapPBR 수신의 추가 반사입니다. 화면 밖·가려진 반사는 없고 기존 IBL을 대체하지 않습니다."},
	{"ssr.steps",
	 "SSR step 16/32/64",
	 ExperimentField::SSR_STEPS,
	 ExperimentField::SSR_ENABLED,
	 true,
	 RecipeKind::Workload,
	 16,
	 64,
	 3,
	 "동일 ray 거리의 탐색 횟수와 hit/누락 품질을 비교합니다.",
	 "Render.SSGI/SSR GPU ms/P99 + Copy, PSInvocations, 반사 끊김",
	 "최대 step은 실제 GPU instruction 수가 아닙니다. 조기 종료·화면 이탈·hit에 따라 달라집니다."},
	{"ssr.distance",
	 "SSR 최대 거리",
	 ExperimentField::SSR_DISTANCE,
	 ExperimentField::SSR_ENABLED,
	 true,
	 RecipeKind::Filter,
	 2,
	 40,
	 5,
	 "반사 ray 탐색 거리와 원거리 hit를 비교합니다.",
	 "Render.SSGI/SSR GPU ms + Copy, 거리별 반사 hit/누락",
	 "step을 고정하면 거리 증가로 탐색 간격도 변할 수 있습니다. 화면 밖 정보는 없습니다."},
	{"ssr.thickness",
	 "SSR hit 두께",
	 ExperimentField::SSR_THICKNESS,
	 ExperimentField::SSR_ENABLED,
	 true,
	 RecipeKind::Filter,
	 .05,
	 .8,
	 5,
	 "depth 근사 hit 허용 폭과 누락/잘못된 반사를 비교합니다.",
	 "Render.SSGI/SSR GPU ms + Copy, 얇은 형상·교차 표면 화면",
	 "실제 형상 두께가 아니라 depth hit 허용치입니다. 값 증가가 정확도 개선을 보장하지 않습니다."},
	{"ssr.strength",
	 "SSR 기여 강도",
	 ExperimentField::SSR_STRENGTH,
	 ExperimentField::SSR_ENABLED,
	 true,
	 RecipeKind::Contribution,
	 0,
	 1,
	 5,
	 "기존 환경 반사 위에 더하는 SSR 성분을 분리합니다.",
	 "Render.SSGI/SSR GPU ms + Copy, IBL·roughness·노출 고정 화면",
	 "additive 반사라 기존 IBL과 중복될 수 있습니다. 강도 0은 ray 탐색을 조기 종료하지만 패스·복사는 남습니다."},
	{"display.exposure",
	 "노출 배율",
	 ExperimentField::EXPOSURE,
	 NoGate,
	 false,
	 RecipeKind::Display,
	 .5,
	 2,
	 5,
	 "빛의 영상 배율과 tone 결과를 확인합니다.",
	 "Render.Final GPU, 밝기·클리핑·Bloom threshold 영향",
	 "밝기 조절 실험입니다. GI/재질 기여 비교 때는 노출을 고정해야 합니다."},
	{"display.gamma",
	 "표시 gamma",
	 ExperimentField::GAMMA,
	 NoGate,
	 false,
	 RecipeKind::Display,
	 1.8,
	 2.4,
	 5,
	 "표시 변환이 중간 밝기와 색에 미치는 영향을 확인합니다.",
	 "Render.Final GPU, source grading cache 준비 CPU, 동일 장면 화면",
	 "새 gamma의 첫 준비 비용과 steady-state를 나누고 warm-up을 사용합니다."},
	{"pbr.sourceIndirect",
	 "원본 PBR 간접광 경로 ON/OFF",
	 ExperimentField::SOURCE_PBR_INDIRECT,
	 NoGate,
	 true,
	 RecipeKind::Contribution,
	 0,
	 1,
	 2,
	 "원본 SH·hemisphere·환경 입력을 소비하는 지원 PBR 경로와 이전 경로를 비교합니다.",
	 "Render.Combined와 지원 source material GPU, 동일 노출·광원·재질 화면",
	 "간접광 전체 제거가 아닙니다. OFF는 보존된 이전 환경 경로로 돌아갑니다. 캐릭터 전체나 모든 재질의 GI 토글이 아닙니다."},
	{"display.sourcePostProcess",
	 "Source tone + grading 묶음 ON/OFF",
	 ExperimentField::SOURCE_POST_PROCESS,
	 NoGate,
	 false,
	 RecipeKind::Display,
	 0,
	 1,
	 2,
	 "원본 tone curve와 grading 묶음이 밝기·색에 미치는 영향을 분리합니다.",
	 "Render.Final GPU, source grading cache 준비 CPU, 같은 HDR 입력의 화면",
	 "SourcePostProcess.enabled 하나를 비교합니다. OFF는 기본 Hable 표시 경로이며 순수 tone-only 또는 LUT-only 실험이 아닙니다. 저장된 curve·색·LUT 입력은 보존합니다."},
	{"display.lut",
	 "Source LUT grading ON/OFF",
	 ExperimentField::LUT_ENABLED,
	 ExperimentField::SOURCE_POST_PROCESS,
	 false,
	 RecipeKind::Display,
	 0,
	 1,
	 2,
	 "Source tone + grading 묶음을 켠 상태에서 저작 LUT의 색 기여만 비교합니다.",
	 "Render.Final GPU, 같은 노출·tone·색 입력의 화면",
	 "저작 LUT 입력이 있어야 ON을 적용할 수 있습니다. LUT OFF는 source tone curve OFF가 아닙니다."},
	{"material.source",
	 "기본 / 원본 재질",
	 ExperimentField::SOURCE_MATERIALS,
	 NoGate,
	 false,
	 RecipeKind::Contribution,
	 0,
	 1,
	 2,
	 "지원 표면의 기본 textured shader와 복원 재질 연산을 비교합니다.",
	 "동일 카메라의 재질·음영과 GPU frame",
	 "현재 WModel·텍스처를 사용합니다. 미지원 native/forward 재질은 유지하며 최초 EXE의 재현은 아닙니다."},
	{"dof.pass",
	 "DoF",
	 ExperimentField::DOF_ENABLED,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "깊이 기반 피사계 심도.",
	 "Render.DepthOfField GPU ms, 초점·경계",
	 "불투명 깊이 기반 HDR 후처리입니다."},
	{"dof.focus",
	 "DoF 초점 거리",
	 ExperimentField::DOF_FOCUS_DISTANCE,
	 ExperimentField::DOF_ENABLED,
	 false,
	 RecipeKind::Filter,
	 3,
	 24,
	 5,
	 "초점 거리 비교.",
	 "Render.DepthOfField GPU ms, 초점 위치",
	 "카메라에서 잰 view depth(m)입니다."},
	{"dof.range",
	 "DoF 초점 범위",
	 ExperimentField::DOF_FOCUS_RANGE,
	 ExperimentField::DOF_ENABLED,
	 false,
	 RecipeKind::Filter,
	 2,
	 12,
	 5,
	 "선명한 깊이 범위 비교.",
	 "Render.DepthOfField GPU ms, 초점 범위",
	 "가려진 배경은 복원하지 않습니다."},
	{"dof.blur",
	 "DoF 최대 흐림",
	 ExperimentField::DOF_MAX_BLUR,
	 ExperimentField::DOF_ENABLED,
	 false,
	 RecipeKind::Filter,
	 4,
	 16,
	 4,
	 "흐림 반경 비교.",
	 "Render.DepthOfField GPU ms, 경계 번짐",
	 "화면 픽셀 단위입니다."},
	{"motion.camera",
	 "카메라 모션 블러",
	 ExperimentField::CAMERA_MOTION_BLUR_ENABLED,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "카메라 이동에 따른 HDR 흐림.",
	 "Render.CameraMotionBlur GPU ms, 이동 시 화면",
	 "카메라 재투영만 사용하며 오브젝트 속도는 포함하지 않습니다."},
	{"motion.shutter",
	 "카메라 셔터 비율",
	 ExperimentField::CAMERA_MOTION_BLUR_SHUTTER,
	 ExperimentField::CAMERA_MOTION_BLUR_ENABLED,
	 false,
	 RecipeKind::Filter,
	 .25,
	 .75,
	 3,
	 "프레임 이동에 대한 셔터 비율 비교.",
	 "Render.CameraMotionBlur GPU ms, 이동 시 번짐",
	 "정지 카메라에서는 화면 차이가 없습니다."},
	{"motion.limit",
	 "카메라 최대 흐림",
	 ExperimentField::CAMERA_MOTION_BLUR_MAX_PIXELS,
	 ExperimentField::CAMERA_MOTION_BLUR_ENABLED,
	 false,
	 RecipeKind::Filter,
	 8,
	 32,
	 4,
	 "카메라 이동 흐림의 최대 길이 비교.",
	 "Render.CameraMotionBlur GPU ms, 이동 시 번짐",
	 "화면 픽셀 단위입니다."},
	{"optimization.frustum",
	 "프러스텀 컬링",
	 ExperimentField::OPT_FRUSTUM,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "Layer 후보와 맵 상세 가시성",
	 "Map.CullingCandidates/Visible, CPU visibility, draw/index",
	 "화면 밖 맵 제출을 제외합니다. 거리·occlusion은 별도 설정입니다."},
	{"optimization.occlusion",
	 "가림 컬링",
	 ExperimentField::OPT_OCCLUSION,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "현재 가림 허용값의 CPU·HiZ 경로",
	 "Render.MapOcclusion, GPU HiZ, rejected batches/indices, cache hit",
	 "CPU 가림과 GPU HiZ 허용을 함께 바꿉니다. GPU visibility/HiZ 설정은 유지하며 대상이 없으면 효과를 입증할 수 없습니다."},
	{"optimization.distance",
	 "거리 컬링",
	 ExperimentField::OPT_DISTANCE,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "작은 장식물의 거리·픽셀 제한",
	 "distance tested/rejected instances/indices, draw/index",
	 "거리 scale·최대 pixel은 고정합니다. 큰 지형을 지우는 실험이 아닙니다."},
	{"optimization.mesh-lod",
	 "화면 오차 LOD",
	 ExperimentField::OPT_MESH_LOD,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "준비된 정적 index LOD 선택",
	 "LOD available/0/1/2, source/submitted indices, IA/VS",
	 "생성된 LOD만 사용합니다. 생성 하한·캐시·UV·오차를 바꾸지 않습니다."},
	{"optimization.map-instancing",
	 "맵 인스턴싱",
	 ExperimentField::OPT_MAP_INSTANCING,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "같은 payload의 instance별 draw / instanced draw",
	 "draw/instanced draw, mesh instances, Map.Batch.Draw",
	 "A도 기존 배치 객체와 buffer를 사용합니다. 과거 객체 생성 비용 재현이 아닙니다."},
	{"optimization.identical-batch",
	 "동일 모델·재질 추가 병합",
	 ExperimentField::OPT_IDENTICAL_BATCH,
	 ExperimentField::OPT_MAP_INSTANCING,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "인접 batch의 같은 geometry·재질 draw 결합",
	 "identical source draws / actual draws, Map.Batch.Draw",
	 "기존 asset별 instancing은 유지합니다. 상위 맵 instancing이 ON이어야 합니다."},
	{"optimization.lighting-bank",
	 "동일 geometry 조명 bank 병합",
	 ExperimentField::OPT_LIGHTING_BANK,
	 ExperimentField::OPT_MAP_INSTANCING,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "원본 RNM·재질 호환 batch의 draw 결합",
	 "lighting bank source draws / actual draws, Map.Batch.Draw",
	 "geometry·재질 호환 조건과 원본 조명은 유지합니다. 모든 재질을 하나로 바꾸지 않습니다."},
	{"optimization.shadow-cache",
	 "정적 그림자 캐시",
	 ExperimentField::OPT_SHADOW_CACHE,
	 ExperimentField::SHADOW_ENABLED,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "같은 정적 caster 결과 재사용",
	 "shadow hit/miss, StaticBuild/CacheCopy CPU·GPU",
	 "그림자 ON이 전제입니다. 현재 OFF인 그림자를 자동으로 켜지 않습니다."},
	{"optimization.npc-pose-reuse",
	 "NPC pose 표본 재사용",
	 ExperimentField::OPT_NPC_POSE_REUSE,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "허용된 NPC animation sample 재사용",
	 "animation evaluation/reuse, CPU animation·NPC work",
	 "offscreen pose 지연과 다른 항목입니다. clip·clock·event·Server 상태를 유지합니다."},
	{"optimization.particle-root-cache",
	 "파티클 root 변환 재사용",
	 ExperimentField::OPT_PARTICLE_ROOT_CACHE,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "같은 emitter의 root inverse·회전 계산 재사용",
	 "particle root builds/reuse, particle CPU scope",
	 "동일 계산의 반복만 줄입니다. 이펙트 개수·재생 시간·형태를 바꾸지 않습니다."},
	{"optimization.map-workers",
	 "맵 CPU 준비 worker",
	 ExperimentField::OPT_MAP_WORKERS,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "가시성 준비의 직렬 / coarse worker 분산",
	 "prepared batches, caller/worker jobs, Prepare/Dispatch/Join",
	 "기본 OFF입니다. 정지 cache hit는 작업0이며 worker 시간을 main에 합산하지 않습니다."},
	{"optimization.particle-workers",
	 "파티클 CPU worker",
	 ExperimentField::OPT_PARTICLE_WORKERS,
	 NoGate,
	 false,
	 RecipeKind::Workload,
	 0,
	 1,
	 2,
	 "허용된 particle update의 직렬 / worker 분산",
	 "particle worker participation, Update/Join CPU",
	 "작은 작업·의존성 있는 emitter는 계속 직렬입니다. gameplay/renderer 작업은 옮기지 않습니다."}};

// 대표 호출 위치 · CRenderingBenchmark::Prepare_Recipe
// Client::CRenderingProfileService::Validate_ExperimentValues(staged,status) 검사를 통과하지 못한 경우 false를 반환한다. staged 값을 인자 candidate에 기록한다. 입력 status와 staged를 Client::CRenderingProfileService::Validate_ExperimentValues에 전달한다.
static bool Build_RecipeCandidate(
	const FExperimentRecipe& recipe,
	const Client::RENDERING_EXPERIMENT_VALUES& base,
	bool sourceMaterials,
	Client::RENDERING_EXPERIMENT_VALUES& candidate,
	float& low,
	float& high,
	string& status)
{
	const auto& fields = Client::CRenderingProfileService::Experiment_Fields();
	const size_t index = static_cast<size_t>(recipe.Field);

	// 판단 1. CRenderingBenchmark::Prepare_Recipe에서 이 반환값을 받으면 m_iPresentationStage 단계에 들어가기 전에 반환한다.
	if (recipe.RequiredEnabled != NoGate && base.values[static_cast<size_t>(recipe.RequiredEnabled)] == 0)
	{
		status =
			"A 기준의 해당 패스가 OFF입니다. 먼저 ON/OFF 실험을 사용하세요. ON인 B를 적용하고 위의 B를 새 A 기준으로 채택한 뒤 이 recipe를 준비하세요. 다른 변수를 자동으로 켜지 않습니다.";
		return false;
	}

	if (recipe.SourceRequired && !sourceMaterials)
	{
		status = "이 recipe는 지원 source map PBR 재질이 필요합니다. 현재 source material 경로가 OFF입니다.";
		return false;
	}

	if (recipe.Field == ExperimentField::PBR_CUBE &&
		base.values[static_cast<size_t>(ExperimentField::SOURCE_PBR_INDIRECT)] != 0)
	{
		status =
			"현재 A는 원본 PBR 간접광 경로입니다. 이 경로에서는 project cube diffuse가 비활성이라 해당 기여 비교를 준비할 수 없습니다. 원본 간접광 ON/OFF를 명시적으로 비교하거나, OFF인 B를 새 A로 채택하세요.";
		return false;
	}

	low = static_cast<float>((std::max)(recipe.Low, fields[index].minimum));
	high = static_cast<float>((std::min)(recipe.High, fields[index].maximum));

	if (recipe.Field == ExperimentField::SSAO_RADIUS)
	{
		low = (std::max)(low, static_cast<float>(base.values[static_cast<size_t>(ExperimentField::SSAO_BIAS)]) + .001f);
		high = (std::min)(high, static_cast<float>(base.values[static_cast<size_t>(ExperimentField::SSAO_FADE)]));
	}

	if (!(low < high))
	{
		status = "현재 A의 연결 제약에서 서로 다른 두 유효 값을 만들 수 없습니다. 이전 B는 유지합니다.";
		return false;
	}

	auto staged = base;
	staged.values[index] = base.values[index] == low ? high : low;

	if (!Client::CRenderingProfileService::Validate_ExperimentValues(staged, status))
	{
		return false;
	}

	auto endpoint = base;
	endpoint.values[index] = high;

	if (!Client::CRenderingProfileService::Validate_ExperimentValues(endpoint, status))
	{
		return false;
	}

	candidate = staged;

	return true;
}

// 기법 상세 A/B의 명시 클릭은 필요한 패스를 양쪽에 공통으로 준비한다.
// 호출자는 로컬 후보만 검증한 뒤 기존 Apply_ComparisonPair로 commit하므로
// 단순 탐색과 실패는 화면을 바꾸지 않고 종료 시 세션 진입값으로 돌아간다.
// 대표 호출 위치 · CRenderingBenchmark::Prepare_QuickComparison
static bool BuildTechniquePair(
	const FExperimentRecipe& recipe,
	const Client::RENDERING_EXPERIMENT_VALUES& original,
	Client::RENDERING_EXPERIMENT_VALUES& base,
	Client::RENDERING_EXPERIMENT_VALUES& candidate,
	float& low,
	float& high,
	string& status)
{
	auto staged = original;

	if (recipe.RequiredEnabled != NoGate)
	{
		staged.values[static_cast<size_t>(recipe.RequiredEnabled)] = 1;
	}

	Client::RENDERING_EXPERIMENT_VALUES stagedCandidate;

	if (!Client::CRenderingProfileService::Validate_ExperimentValues(staged, status) ||
		!Build_RecipeCandidate(
			recipe,
			staged,
			staged.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] != 0,
			stagedCandidate,
			low,
			high,
			status))
	{
		return false;
	}

	base = staged;
	candidate = stagedCandidate;

	return true;
}

// 대표 호출 위치 · CRenderingBenchmark::Render_QuickComparison (반환값을 suiteReady에 저장)
// Client::CRenderingProfileService::Validate_ExperimentValues(staged,status) 검사를 통과하지 못한 경우 false를 반환한다. staged 값을 인자 candidate에 기록한다. 입력 status와 staged를 Client::CRenderingProfileService::Validate_ExperimentValues에 전달한다.
static bool BuildQualitySuiteCandidate(
	const Client::RENDERING_EXPERIMENT_VALUES& base, Client::RENDERING_EXPERIMENT_VALUES& candidate, string& status)
{
	if (base.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] == 0)
	{
		status = "품질 확장 후보는 현재 source material 경로가 필요합니다. 재질 선택을 자동으로 바꾸지 않습니다.";
		return false;
	}

	auto staged = base;
	const auto set = [&](ExperimentField field, double value)
	{
		staged.values[static_cast<size_t>(field)] = value;
	};
	const auto positive = [&](ExperimentField field, double fallback)
	{
		if (staged.values[static_cast<size_t>(field)] == 0)
		{
			set(field, fallback);
		}
	};

	set(ExperimentField::TEXTURE_MIN_MIP, 0);
	set(ExperimentField::SSAO_ENABLED, 1);
	set(ExperimentField::SSAO_SAMPLES, 12);
	set(ExperimentField::HORIZON_AO_ENABLED, 1);
	positive(ExperimentField::SSAO_INTENSITY, 1);
	set(ExperimentField::PCF_RADIUS, 2);
	set(ExperimentField::SSGI_ENABLED, 1);
	set(ExperimentField::SSGI_SAMPLES, 16);
	set(ExperimentField::SSGI_HALF_RESOLUTION, 0);
	positive(ExperimentField::SSGI_STRENGTH, .25);
	set(ExperimentField::SSR_ENABLED, 1);
	set(ExperimentField::SSR_STEPS, 64);
	set(ExperimentField::SSR_REFINEMENT_ENABLED, 1);
	set(ExperimentField::SSR_ROUGHNESS_FILTER_ENABLED, 1);
	positive(ExperimentField::SSR_STRENGTH, .5);

	// This is an explicit multi-field candidate. Tone, AA, bloom, lighting and
	// authored data remain the original values; it is not a measured optimum.
	// 판단 1. 실험 후보의 일부 값이 정상이어도 조합 전체가 유효해야 적용할 수 있다. 후보를 임시 상태에서 검증한 뒤 사용한다.
	if (!Client::CRenderingProfileService::Validate_ExperimentValues(staged, status))
	{
		return false;
	}

	candidate = staged;

	return true;
}

// RenderingBenchmark.cpp의 CRenderingBenchmark::Prepare_PresentationPair에서 Description 값을 읽는다.
struct FPresentationStage
{
	const char* Name;
	const char* Description;
	const char* Detail;
};
static constexpr FPresentationStage PresentationStages[] = {
	{"01  기본 재질",
	 "현재 모델의 기본 재질.",
	 "현재 형상·UV·텍스처를 유지한 기본 재질입니다. 직접광·노출·감마는 유지합니다. A/B는 같은 기준을 반복해 측정 편차를 봅니다."},
	{"02  PBR 재질",
	 "원본 표면 재질과 정적 음영.",
	 "지원 표면의 원본 재질식을 복원합니다. BG의 RNM·정적 shadow 입력도 이 단계에 포함됩니다. hair·forward 등 기본 경로가 없는 재질은 유지합니다."},
	{"03  환경광 · RNM",
	 "표면에 구워진 환경광.",
	 "지원 MapPBR의 간접 diffuse 배율과 RNM 기여를 복원합니다. 원본 SH·hemisphere 경로는 05에서 돌아옵니다. BG RNM은 02에 포함됩니다."},
	{"04  환경 반사 · IBL",
	 "큐브맵을 이용한 환경 반사.",
	 "지원 MapPBR의 환경 specular·project cube diffuse 기여를 복원합니다. 환경 입력이 없는 표면에서는 차이가 없을 수 있습니다."},
	{"05  반사색 · SH / BRDF",
	 "원본 SH·BRDF를 연결한 환경광과 반사색.",
	 "지원 표면의 원본 간접광 경로로 복귀합니다. OFF는 기존 환경식이며 GI 전체 제거가 아닙니다. native SH·128x32 BRDF 연결은 실제 재질별로 다릅니다."},
	{"06  그림자",
	 "방향광 그림자.",
	 "현재 방향광 shadow 설정을 복원합니다. 재질에 구워진 정적 ShadowMap2D는 별도입니다."},
	{"07  SSAO",
	 "표면 틈과 접촉부의 음영.",
	 "depth/normal을 사용하는 현재 SSAO를 복원합니다. GTAO나 전체 GI가 아닙니다."},
	{"08  안개", "저장된 높이 안개.", "현재 height/exponential fog 설정을 복원합니다. 원래 OFF라면 OFF를 유지합니다."},
	{"09  Tone",
	 "원본 톤과 색감.",
	 "원본 tone curve와 grading 묶음을 복원합니다. OFF는 Hable 경로이며 노출·감마는 유지합니다. 저작 LUT는 다음 단계입니다."},
	{"10  LUT",
	 "저장된 색보정.",
	 "저작 LUT와 Hable 경로의 장면 탈색 값을 복원합니다. Source tone OFF 또는 LUT 입력이 없으면 LUT 차이는 없습니다. 원본 grading의 탈색은 09에 포함됩니다."},
	{"11  Bloom",
	 "밝은 부분의 빛 번짐.",
	 "현재 HDR Bloom 설정을 복원합니다. 광원이나 간접광을 추가하는 단계가 아닙니다."},
	{"12  FXAA",
	 "저장된 가장자리 보정.",
	 "현재 FXAA 설정을 복원합니다. 저장된 OFF는 그대로이며 켜기 실험은 Technique A/B에서 명시적으로 선택합니다."},
	{"13  SSGI",
	 "화면 공간 간접광 실험.",
	 "원래 켜져 있던 SSGI만 복원합니다. 원작 복구 이력과 별개인 marker3 MapPBR의 화면 공간 가산 기여입니다."},
	{"14  SSR · 현재 설정",
	 "시작할 때의 전체 설정.",
	 "원래 켜져 있던 SSR까지 복원해 시작 때의 전체 설정에 도달합니다. 화면 밖 반사·Lumen·광선추적은 아닙니다."}};

// 대표 호출 위치 · CRenderingBenchmark::Prepare_PresentationPair
static Client::RENDERING_EXPERIMENT_VALUES BuildPresentationStage(
	const Client::RENDERING_EXPERIMENT_VALUES& original, int stage)
{
	// 판단 1. 원본 실험 조건을 복사한 뒤 선택된 연출 단계에서 비교할 옵션만 바꾼 후보 설정을 만든다.
	auto candidate = original;
	const auto off = [&](ExperimentField field)
	{
		candidate.values[static_cast<size_t>(field)] = 0;
	};

	if (stage < 1)
	{
		off(ExperimentField::SOURCE_MATERIALS);
	}

	if (original.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] != 0)
	{
		if (stage < 2)
		{
			off(ExperimentField::PBR_BAKED);
		}

		if (stage < 3)
		{
			for (auto field : {ExperimentField::PBR_ENVIRONMENT, ExperimentField::PBR_CUBE})
			{
				off(field);
			}
		}

		if (stage < 4)
		{
			off(ExperimentField::SOURCE_PBR_INDIRECT);
		}
	}

	if (stage < 5)
	{
		off(ExperimentField::SHADOW_ENABLED);
	}

	if (stage < 6)
	{
		off(ExperimentField::SSAO_ENABLED);
	}

	if (stage < 7)
	{
		off(ExperimentField::FOG_ENABLED);
	}

	if (stage < 8)
	{
		off(ExperimentField::SOURCE_POST_PROCESS);
	}

	// A disabled source post-process may still retain authored LUT inputs.
	// Keep those dormant inputs unowned; the service rejects LUT ON with PP OFF.
	if (stage < 9 && original.values[static_cast<size_t>(ExperimentField::SOURCE_POST_PROCESS)] != 0)
	{
		off(ExperimentField::LUT_ENABLED);
	}

	if (stage < 9)
	{
		off(ExperimentField::DESATURATION);
	}

	if (stage < 10)
	{
		off(ExperimentField::BLOOM_ENABLED);
	}

	if (stage < 11)
	{
		off(ExperimentField::FXAA_ENABLED);
	}

	if (stage < 12)
	{
		off(ExperimentField::SSGI_ENABLED);
	}

	if (stage < 13)
	{
		off(ExperimentField::SSR_ENABLED);
	}

	return candidate;
}

// 표시 분류는 recipe ID와 독립이다. 수치 항목은 접힌 상세 안에 두고
// 모든 A/B는 같은 세션 원복·측정 경로를 사용한다.
// RenderingBenchmark.cpp의 CRenderingBenchmark::Render_QuickComparison에서 Recipe 값을 읽는다.
struct FQuickTechnique
{
	const char* Name;
	const char* Recipe;
	int Group;
	bool Detail = false;
};
static constexpr const char* TechniqueGroups[] = {
	"재질 · PBR", "GI · 간접광", "반사", "AO · 그림자", "후처리", "텍스처"};
static constexpr FQuickTechnique QuickTechniques[] = {
	{"원본 재질", "material.source", 0},
	{"노멀", "pbr.normal", 0},
	{"직접 확산광", "pbr.directDiffuse", 0, true},
	{"직접 반사", "pbr.directSpecular", 0, true},
	{"거칠기", "pbr.roughness", 0, true},
	{"RNM · SH", "pbr.baked", 1},
	{"SH · BRDF 경로", "pbr.sourceIndirect", 1},
	{"SSGI", "ssgi.pass", 1},
	{"Cube 확산광", "pbr.cubeDiffuse", 1, true},
	{"SSGI 해상도", "ssgi.resolution", 1, true},
	{"SSGI 샘플", "ssgi.samples", 1, true},
	{"SSGI 반경", "ssgi.radius", 1, true},
	{"SSGI 강도", "ssgi.strength", 1, true},
	{"IBL", "pbr.environment", 2},
	{"SSR", "ssr.pass", 2},
	{"SSR 교차 보정", "ssr.refinement", 2, true},
	{"SSR 반사 필터", "ssr.roughnessFilter", 2, true},
	{"SSR 스텝", "ssr.steps", 2, true},
	{"SSR 거리", "ssr.distance", 2, true},
	{"SSR 두께", "ssr.thickness", 2, true},
	{"SSR 강도", "ssr.strength", 2, true},
	{"그림자", "shadow.pass", 3},
	{"SSAO", "ssao.pass", 3},
	{"Horizon AO", "ao.horizon", 3},
	{"PCF", "shadow.pcf", 3, true},
	{"그림자 강도", "shadow.strength", 3, true},
	{"SSAO 샘플", "ssao.samples", 3, true},
	{"SSAO 반경", "ssao.radius", 3, true},
	{"Tone · grading", "display.sourcePostProcess", 4},
	{"LUT", "display.lut", 4},
	{"Bloom", "bloom.pass", 4},
	{"FXAA", "fxaa.pass", 4},
	{"DoF", "dof.pass", 4},
	{"카메라 모션 블러", "motion.camera", 4},
	{"높이 안개", "fog.pass", 4},
	{"노출", "display.exposure", 4, true},
	{"Gamma", "display.gamma", 4, true},
	{"Bloom 강도", "bloom.intensity", 4, true},
	{"Bloom 임계값", "bloom.threshold", 4, true},
	{"FXAA blend", "fxaa.blend", 4, true},
	{"DoF 초점 (m)", "dof.focus", 4, true},
	{"DoF 범위 (m)", "dof.range", 4, true},
	{"DoF 흐림 (px)", "dof.blur", 4, true},
	{"카메라 셔터", "motion.shutter", 4, true},
	{"카메라 흐림 (px)", "motion.limit", 4, true},
	{"안개 밀도", "fog.density", 4, true},
	{"mip 품질", "texture.mip", 5}};

// 호출 위치 · CRenderingBenchmark::Finalize
// 열거값을 RecipeKind::Workload → "실제 기능/샘플 수의 단일 변수 실험. 반복 편차·화질을 확인해야 하며 탐색 결과는 인과 보증이 아닙니다.", RecipeKind::Filter → "필터·표면 품질 입력 실험.
static string RecipeConfidence(RecipeKind kind)
{
	// 판단 1. 실행 횟수는 유지될 수 있어 화면과 측정 ms를 따로 판단합니다." 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
	switch (kind)
	{
	case RecipeKind::Workload:
		return "실제 기능/샘플 수의 단일 변수 실험. 반복 편차·화질을 확인해야 하며 탐색 결과는 인과 보증이 아닙니다.";
	case RecipeKind::Contribution:
		return "화면 성분 분리용. 기여값0의 연산 생략 범위는 기법마다 다릅니다. PBR scale은 연산 유지 가능, SSGI/SSR은 trace 조기 종료 뒤 패스·복사는 남습니다.";
	case RecipeKind::Filter:
		return "필터·표면 품질 입력 실험. 실행 횟수는 유지될 수 있어 화면과 측정 ms를 따로 판단합니다.";
	case RecipeKind::Display:
		return "표시 변환 진단. 조명 알고리즘의 속도·정확도 비교로 해석하지 않습니다.";
	}

	return {};
}

// 대표 호출 위치 · CRenderingBenchmark::Render_Results (before에 a.commonConditionFields 전달)
static map<string, string> ChangedConditionFields(const map<string, string>& before, const map<string, string>& after)
{
	// 판단 1. 두 벤치마크 조건에서 서로 다른 필드와 값을 찾아 비교 보고서에 표시할 목록을 만든다.
	map<string, string> result;
	const auto clipped = [](const string& value)
	{
		if (value.size() <= 180)
		{
			return value;
		}

		size_t end = 180;

		while (end && (static_cast<unsigned char>(value[end]) & 0xc0u) == 0x80u)
		{
			--end;
		}

		return value.substr(0, end) + "...";
	};

	for (const auto& [name, value] : before)
	{
		const auto found = after.find(name);

		if (found == after.end())
		{
			result[name] = clipped(value) + " -> (없음)";
		}
		else if (value != found->second)
		{
			result[name] = clipped(value) + " -> " + clipped(found->second);
		}
	}

	for (const auto& [name, value] : after)
	{
		if (!before.contains(name))
		{
			result[name] = "(없음) -> " + clipped(value);
		}
	}

	return result;
}

// Normalize only explicitly selected experiment fields. All other renderer
// input fields below remain in the comparison; source mode is handled by caller.
// 호출 위치 · CRenderingBenchmark::Current_Conditions
// 입력 바이트를 현재 해시 값과 XOR한 뒤 FNV 소수를 곱해 다음 바이트에 이어 쓸 해시 상태를 갱신한다.
static string ComparisonConditions(
	Client::RENDERING_EXPERIMENT_MASK excluded = {},
	const Engine::SHADOW_LIGHT_DESC* shadowBasis = nullptr,
	map<string, string>* named = nullptr,
	bool rowContext = false)
{
	const auto& game = Engine::CGameInstance::Get();

	auto& mutableGame = Engine::CGameInstance::Get();

	ostringstream stream;
	stream.imbue(locale::classic());
	stream << setprecision(9) << scientific;

	const auto scalar = [&](const auto value, string_view key = {})
	{
		stream << value << ' ';

		if (named && !key.empty())
		{
			ostringstream text;
			text.imbue(locale::classic());
			text << setprecision(9) << scientific << value;
			(*named)[string(key)] = text.str();
		}
	};
	const auto vector = [&](const auto& value, string_view key = {})
	{
		scalar(value.x);
		scalar(value.y);
		scalar(value.z);
		scalar(value.w);

		if (named && !key.empty())
		{
			ostringstream text;
			text.imbue(locale::classic());
			text << setprecision(9) << scientific << value.x << ' ' << value.y << ' ' << value.z << ' ' << value.w;
			(*named)[string(key)] = text.str();
		}
	};

	scalar(game.Get_CurrentLevelID(), "scene.level");
	scalar(IsDebuggerPresent() != FALSE, "capture.debuggerAttached");

	const auto* profiler = mutableGame.Get_Profiler();

	scalar(!rowContext && profiler && profiler->Is_CollectingDetailedScopes(), "capture.detailActive");
	scalar(profiler && profiler->Is_DetailedScopesEnabled(), "capture.detailRequested");
	scalar(Engine::CPresentation_Manager::Get().Are_TransientLightsEnabled(), "presentation.transientLights");
	scalar(Engine::CPresentation_Manager::Get().Are_ScreenPostsEnabled(), "presentation.screenPosts");

	const auto& user = Client::CUserSettings::Get().Get_Settings();

	scalar(user.Display.width, "video.width");
	scalar(user.Display.height, "video.height");
	scalar(static_cast<int>(user.Display.mode), "video.mode");

	for (const auto& [key, value] : user.Values)
	{
		stream << quoted(key);
		scalar(value, named ? "video." + key : string{});
	}

	DWORD foregroundProcess = 0;

	GetWindowThreadProcessId(GetForegroundWindow(), &foregroundProcess);
	scalar(foregroundProcess == GetCurrentProcessId(), "window.processForeground");
	scalar(
		Client::CUserSettings::Get().Get_FrameLimit(foregroundProcess == GetCurrentProcessId()),
		"video.activeFpsCap");
	scalar(Client::CMapLightPresentationRuntime::Get_SceneIntensityMultiplier(), "scene.mapLightIntensity");

	if (const auto* arena = Client::CLevel_KoukuSaydonArena::Get_Active())
	{
		scalar(arena->Get_MapLightComparisonFingerprint(), "scene.mapLightComparison");
	}

	const auto viewport = mutableGame.Get_ViewportSize();

	scalar(viewport.x, "viewport.width");
	scalar(viewport.y, "viewport.height");

	for (const auto type : {Engine::D3DTS::VIEW, Engine::D3DTS::PROJ})
	{
		const auto* matrix = mutableGame.Get_Transform(type);
		const char* key = type == Engine::D3DTS::VIEW ? "camera.view" : "camera.projection";

		// 판단 1. matrix의 멤버 m에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!matrix)
		{
			stream << "missing-matrix ";

			if (named)
			{
				(*named)[key] = "missing";
			}

			continue;
		}

		const auto offset = stream.tellp();

		for (const auto& row : matrix->m)
		{
			for (const auto value : row)
			{
				scalar(value);
			}
		}

		if (named)
		{
			(*named)[key] = stream.str().substr(static_cast<size_t>(offset));
		}
	}

	auto material = game.Get_MaterialRenderSettings();
	using F = Client::RENDERING_EXPERIMENT_FIELD;
	const auto omit = [&](F f)
	{
		return (excluded & Client::RenderingExperimentBit(f)) != 0u;
	};
	const auto zero = [&](F f, auto& target)
	{
		if (omit(f))
		{
			target = {};
		}
	};
	const auto pbrMask = Client::RenderingExperimentRange(
							 static_cast<size_t>(F::PBR_DIFFUSE),
							 static_cast<size_t>(F::ROUGHNESS_OFFSET) + 1u) |
						 Client::RenderingExperimentRange(
							 static_cast<size_t>(F::MAP_RNM_STRENGTH),
							 static_cast<size_t>(F::SOURCE_NORMAL_STRENGTH) + 1u);

	if (excluded & pbrMask)
	{
		if (!material.MapPBR.Is_Active(game.Get_CurrentLevelID()))
		{
			material.MapPBR = {};
		}

		material.MapPBR.bEnabled = false;
		material.MapPBR.iLevel = 0;
		zero(F::PBR_DIFFUSE, material.MapPBR.vContributionScale.x);
		zero(F::PBR_SPECULAR, material.MapPBR.vContributionScale.y);
		zero(F::PBR_BAKED, material.MapPBR.vContributionScale.z);
		zero(F::PBR_ENVIRONMENT, material.MapPBR.vContributionScale.w);
		zero(F::PBR_CUBE, material.MapPBR.fCubeDiffuseScale);
		zero(F::NORMAL_STRENGTH, material.MapPBR.vSurfaceParameters.x);
		zero(F::ROUGHNESS_OFFSET, material.MapPBR.vSurfaceParameters.y);
		zero(F::SOURCE_NORMAL_STRENGTH, material.MapPBR.fSourceNormalScale);
		zero(F::MAP_RNM_STRENGTH, material.MapPBR.vLightingComparison.x);
		zero(F::PBR_SH_BLEND, material.MapPBR.vLightingComparison.y);
		zero(F::PBR_BRDF_BLEND, material.MapPBR.vLightingComparison.z);
		zero(F::PBR_HEMISPHERE_STRENGTH, material.MapPBR.vLightingComparison.w);
	}

	scalar(static_cast<uint32_t>(material.eDebugView), "material.debugView");
	scalar(material.MapPBR.bEnabled, "material.pbr.bEnabled");
	scalar(material.MapPBR.iLevel, "material.pbr.iLevel");
	vector(material.MapPBR.vContributionScale, "material.pbr.vContributionScale");
	vector(material.MapPBR.vSurfaceParameters, "material.pbr.vSurfaceParameters");
	scalar(material.MapPBR.fCubeDiffuseScale, "material.pbr.fCubeDiffuseScale");
	scalar(material.MapPBR.fSourceNormalScale, "material.source.normalStrength");
	vector(material.MapPBR.vLightingComparison, "material.pbr.vLightingComparison");

	auto q = game.Get_RenderQualitySettings();

	zero(F::SSAO_ENABLED, q.bSSAOEnabled);
	zero(F::SSAO_RADIUS, q.fSSAORadius);
	zero(F::SSAO_BIAS, q.fSSAOBias);
	zero(F::SSAO_INTENSITY, q.fSSAOIntensity);
	zero(F::SSAO_POWER, q.fSSAOPower);
	zero(F::SSAO_FADE, q.fSSAODistanceFade);
	zero(F::BLOOM_ENABLED, q.bBloomEnabled);
	zero(F::BLOOM_THRESHOLD, q.fBloomThreshold);
	zero(F::BLOOM_KNEE, q.fBloomSoftKnee);
	zero(F::BLOOM_INTENSITY, q.fBloomIntensity);
	zero(F::BLOOM_SCATTER, q.fBloomScatter);
	zero(F::FXAA_ENABLED, q.bFXAAEnabled);
	zero(F::FXAA_BLEND, q.fFXAASubpixel);
	zero(F::FXAA_EDGE, q.fFXAAEdgeThreshold);
	zero(F::FXAA_EDGE_MIN, q.fFXAAEdgeThresholdMin);
	zero(F::EXPOSURE, q.fExposure);
	zero(F::GAMMA, q.fGamma);
	zero(F::DESATURATION, q.fSceneDesaturation);
	zero(F::SSAO_SAMPLES, q.iSSAOSampleCount);
	scalar(q.iSSAOSampleCount, "quality.iSSAOSampleCount");
	zero(F::SSGI_ENABLED, q.bSSGIEnabled);
	scalar(q.bSSGIEnabled, "quality.bSSGIEnabled");
	zero(F::SSGI_HALF_RESOLUTION, q.bSSGIHalfResolution);
	scalar(q.bSSGIHalfResolution, "quality.bSSGIHalfResolution");
	zero(F::SSGI_STRENGTH, q.fSSGIStrength);
	scalar(q.fSSGIStrength, "quality.fSSGIStrength");
	zero(F::SSGI_RADIUS, q.fSSGIRadius);
	scalar(q.fSSGIRadius, "quality.fSSGIRadius");
	zero(F::SSGI_SAMPLES, q.iSSGISampleCount);
	scalar(q.iSSGISampleCount, "quality.iSSGISampleCount");
	zero(F::SSR_ENABLED, q.bSSREnabled);
	scalar(q.bSSREnabled, "quality.bSSREnabled");
	zero(F::SSR_STRENGTH, q.fSSRStrength);
	scalar(q.fSSRStrength, "quality.fSSRStrength");
	zero(F::SSR_DISTANCE, q.fSSRMaxDistance);
	scalar(q.fSSRMaxDistance, "quality.fSSRMaxDistance");
	zero(F::SSR_THICKNESS, q.fSSRThickness);
	scalar(q.fSSRThickness, "quality.fSSRThickness");
	zero(F::SSR_STEPS, q.iSSRStepCount);
	scalar(q.iSSRStepCount, "quality.iSSRStepCount");
	zero(F::TEXTURE_MIN_MIP, q.iTextureMinMip);
	scalar(q.iTextureMinMip, "quality.iTextureMinMip");
	zero(F::HORIZON_AO_ENABLED, q.bHorizonAOEnabled);
	scalar(q.bHorizonAOEnabled, "quality.bHorizonAOEnabled");
	zero(F::SSR_REFINEMENT_ENABLED, q.bSSRRefinementEnabled);
	scalar(q.bSSRRefinementEnabled, "quality.bSSRRefinementEnabled");
	zero(F::SSR_ROUGHNESS_FILTER_ENABLED, q.bSSRRoughnessFilterEnabled);
	scalar(q.bSSRRoughnessFilterEnabled, "quality.bSSRRoughnessFilterEnabled");
	zero(F::DOF_ENABLED, q.bDepthOfFieldEnabled);
	scalar(q.bDepthOfFieldEnabled, "quality.bDepthOfFieldEnabled");
	zero(F::DOF_FOCUS_DISTANCE, q.fDepthOfFieldFocusDistance);
	scalar(q.fDepthOfFieldFocusDistance, "quality.fDepthOfFieldFocusDistance");
	zero(F::DOF_FOCUS_RANGE, q.fDepthOfFieldFocusRange);
	scalar(q.fDepthOfFieldFocusRange, "quality.fDepthOfFieldFocusRange");
	zero(F::DOF_MAX_BLUR, q.fDepthOfFieldMaxBlurPixels);
	scalar(q.fDepthOfFieldMaxBlurPixels, "quality.fDepthOfFieldMaxBlurPixels");
	zero(F::CAMERA_MOTION_BLUR_ENABLED, q.bCameraMotionBlurEnabled);
	scalar(q.bCameraMotionBlurEnabled, "quality.bCameraMotionBlurEnabled");
	zero(F::CAMERA_MOTION_BLUR_SHUTTER, q.fCameraMotionBlurShutterFraction);
	scalar(q.fCameraMotionBlurShutterFraction, "quality.fCameraMotionBlurShutterFraction");
	zero(F::CAMERA_MOTION_BLUR_MAX_PIXELS, q.fCameraMotionBlurMaxPixels);
	scalar(q.fCameraMotionBlurMaxPixels, "quality.fCameraMotionBlurMaxPixels");
	zero(F::SOURCE_POST_PROCESS, q.SourcePostProcess.bEnabled);
	zero(F::SOURCE_TONE_SCALE, q.SourcePostProcess.fToneScale);
	zero(F::SOURCE_TONE_RANGE, q.SourcePostProcess.fToneRange);
	zero(F::SOURCE_TONE_TOE, q.SourcePostProcess.fToneToe);

	if (omit(F::LUT_ENABLED))
	{
		q.SourcePostProcess.LutLayers.clear();
	}

	scalar(q.bSSAOEnabled, "quality.bSSAOEnabled");
	scalar(q.fSSAORadius, "quality.fSSAORadius");
	scalar(q.fSSAOBias, "quality.fSSAOBias");
	scalar(q.fSSAOIntensity, "quality.fSSAOIntensity");
	scalar(q.fSSAOPower, "quality.fSSAOPower");
	scalar(q.fSSAODistanceFade, "quality.fSSAODistanceFade");
	scalar(q.bBloomEnabled, "quality.bBloomEnabled");
	scalar(q.fBloomThreshold, "quality.fBloomThreshold");
	scalar(q.fBloomSoftKnee, "quality.fBloomSoftKnee");
	scalar(q.fBloomIntensity, "quality.fBloomIntensity");
	scalar(q.fBloomScatter, "quality.fBloomScatter");
	scalar(q.fExposure, "quality.fExposure");
	scalar(q.fWhitePoint, "quality.fWhitePoint");
	scalar(q.fGamma, "quality.fGamma");
	scalar(q.bFXAAEnabled, "quality.bFXAAEnabled");
	vector(q.vBloomTint, "quality.vBloomTint");
	scalar(q.fSceneDesaturation, "quality.fSceneDesaturation");
	scalar(q.iColorFilterType, "quality.iColorFilterType");
	scalar(q.fColorFilterStrength, "quality.fColorFilterStrength");

	const auto& source = q.SourcePostProcess;

	scalar(source.bEnabled, "quality.source.bEnabled");
	scalar(source.fToneScale, "quality.source.fToneScale");
	scalar(source.fToneRange, "quality.source.fToneRange");
	scalar(source.fToneToe, "quality.source.fToneToe");
	scalar(source.fDesaturation, "quality.source.fDesaturation");
	size_t sourceColor = 0;

	for (const auto& value : {source.vHighlights, source.vMidtones, source.vShadows, source.vColorize})
	{
		const string key = named ? "quality.source.color[" + std::to_string(sourceColor++) + "]" : string{};

		scalar(value.x, named ? key + ".x" : string{});
		scalar(value.y, named ? key + ".y" : string{});
		scalar(value.z, named ? key + ".z" : string{});
	}

	scalar(source.LutLayers.size(), "quality.lut.count");
	size_t lutIndex = 0;
	const auto lutOffset = stream.tellp();

	for (const auto& layer : source.LutLayers)
	{
		const bool detail = named && lutIndex < 8;
		const string key = detail ? "quality.lut[" + std::to_string(lutIndex) + "]" : string{};
		++lutIndex;
		scalar(layer.fWeight, detail ? key + ".weight" : string{});

		if (layer.pLut)
		{
			stream << quoted(layer.pLut->strAssetId);
		}
		else
		{
			stream << "neutral-lut ";
		}

		if (detail)
		{
			(*named)[key + ".asset"] = layer.pLut ? layer.pLut->strAssetId : "neutral";
		}
	}

	if (named && source.LutLayers.size() > 8)
	{
		uint64_t hash = 14695981039346656037ull;

		for (unsigned char ch : stream.str().substr(static_cast<size_t>(lutOffset)))
		{
			hash ^= ch;
			hash *= 1099511628211ull;
		}

		(*named)["quality.lut.allRecordsHash"] = std::to_string(hash);
	}

	scalar(q.fFXAASubpixel, "quality.fFXAASubpixel");
	scalar(q.fFXAAEdgeThreshold, "quality.fFXAAEdgeThreshold");
	scalar(q.fFXAAEdgeThresholdMin, "quality.fFXAAEdgeThresholdMin");

	auto fog = game.Get_HeightFogSettings();

	zero(F::FOG_ENABLED, fog.bEnabled);
	zero(F::FOG_DENSITY, fog.fDensity);
	scalar(fog.bEnabled, "fog.bEnabled");
	vector(fog.vColor, "fog.vColor");
	scalar(fog.fDensity, "fog.fDensity");
	scalar(fog.fHeightFalloff, "fog.fHeightFalloff");
	scalar(fog.fTopHeight, "fog.fTopHeight");
	scalar(fog.fStartDistance, "fog.fStartDistance");
	scalar(fog.fMaximumOpacity, "fog.fMaximumOpacity");
	scalar(fog.fDriftSpeed, "fog.fDriftSpeed");
	scalar(fog.fDriftHeightAmplitude, "fog.fDriftHeightAmplitude");
	scalar(fog.fDriftDensityAmplitude, "fog.fDriftDensityAmplitude");
	scalar(fog.fCoveragePercent, "fog.fCoveragePercent");
	scalar(fog.fWindDirectionX, "fog.fWindDirectionX");
	scalar(fog.fWindDirectionZ, "fog.fWindDirectionZ");
	scalar(fog.fWindSpeed, "fog.fWindSpeed");
	scalar(fog.fPatchScale, "fog.fPatchScale");
	scalar(fog.fPatchSoftness, "fog.fPatchSoftness");
	scalar(fog.bSourceExponential, "fog.bSourceExponential");
	vector(fog.vInscatteringColor, "fog.vInscatteringColor");
	vector(fog.vFogLightDirection, "fog.vFogLightDirection");

	auto environment = game.Get_RenderEnvironment();

	zero(F::SOURCE_PBR_INDIRECT, environment.bUseSourcePBRIndirect);
	scalar(environment.strCubePath.size(), "environment.cubePathLength");

	const auto cubeOffset = stream.tellp();

	for (const auto character : environment.strCubePath)
	{
		scalar(static_cast<uint32_t>(character));
	}

	if (named)
	{
		(*named)["environment.cubePathCodepoints"] = stream.str().substr(static_cast<size_t>(cubeOffset));
	}

	vector(environment.vColor, "environment.vColor");
	vector(environment.vRotationIntensity, "environment.vRotationIntensity");
	scalar(environment.fDiffuseIntensity, "environment.fDiffuseIntensity");
	scalar(environment.bUseSourcePBRIndirect, "environment.bUseSourcePBRIndirect");
	size_t shIndex = 0;

	for (const auto& row : environment.vDiffuseSH)
	{
		vector(row, named ? "environment.diffuseSH[" + std::to_string(shIndex++) + "]" : string{});
	}

	auto shadow = game.Get_ShadowLightDesc();

	if (omit(F::SHADOW_ENABLED) && shadowBasis)
	{
		shadow = *shadowBasis;
	}

	zero(F::SHADOW_ENABLED, shadow.Settings.bEnabled);
	zero(F::SHADOW_STRENGTH, shadow.Settings.fStrength);
	vector(shadow.vEye, "shadow.vEye");
	vector(shadow.vAt, "shadow.vAt");
	zero(F::PCF_RADIUS, shadow.Settings.iPCFFilterRadius);
	scalar(shadow.Settings.iPCFFilterRadius, "shadow.settings.iPCFFilterRadius");

	const auto& s = shadow.Settings;

	scalar(s.bEnabled, "shadow.settings.bEnabled");
	scalar(s.fOrthographicWidth, "shadow.settings.fOrthographicWidth");
	scalar(s.fOrthographicHeight, "shadow.settings.fOrthographicHeight");
	scalar(s.fNear, "shadow.settings.fNear");
	scalar(s.fFar, "shadow.settings.fFar");
	scalar(s.fDepthBias, "shadow.settings.fDepthBias");
	scalar(s.fNormalBias, "shadow.settings.fNormalBias");
	scalar(s.fStrength, "shadow.settings.fStrength");
	scalar(s.fDynamicBakedStrength, "shadow.settings.fDynamicBakedStrength");

	const auto& lights = game.Get_SceneLights();

	scalar(lights.size(), "scene.lights.count");
	size_t lightIndex = 0;
	const auto lightsOffset = stream.tellp();

	for (const auto& light : lights)
	{
		const string lightKey = named && lightIndex < 8 ? "scene.light[" + std::to_string(lightIndex) + "]" : string{};
		++lightIndex;

		// Named detail is bounded. The complete raw fingerprint still covers every record.
		auto* namedAll = named;

		if (lightIndex > 8)
		{
			named = nullptr;
		}

		scalar(static_cast<uint32_t>(light.eType), named ? lightKey + ".type" : string{});
		vector(light.vDirection, named ? lightKey + ".vDirection" : string{});
		vector(light.vPosition, named ? lightKey + ".vPosition" : string{});
		scalar(light.fRange, named ? lightKey + ".fRange" : string{});
		scalar(light.fFalloffExponent, named ? lightKey + ".fFalloffExponent" : string{});
		vector(light.vDiffuse, named ? lightKey + ".vDiffuse" : string{});
		vector(light.vAmbient, named ? lightKey + ".vAmbient" : string{});
		vector(light.vSpecular, named ? lightKey + ".vSpecular" : string{});
		scalar(light.fSpotInnerCos, named ? lightKey + ".fSpotInnerCos" : string{});
		scalar(light.fSpotOuterCos, named ? lightKey + ".fSpotOuterCos" : string{});
		vector(light.vSourceCharacterAmbient, named ? lightKey + ".vSourceCharacterAmbient" : string{});
		scalar(static_cast<uint32_t>(light.eReceiver), named ? lightKey + ".receiver" : string{});
		scalar(light.staticShadowChannel, named ? lightKey + ".staticShadowChannel" : string{});
		named = namedAll;
	}

	if (named && lights.size() > 8)
	{
		uint64_t hash = 14695981039346656037ull;

		for (unsigned char ch : stream.str().substr(static_cast<size_t>(lightsOffset)))
		{
			hash ^= ch;
			hash *= 1099511628211ull;
		}

		(*named)["scene.lights.allRecordsHash"] = std::to_string(hash);
	}

	const auto optimization = Client::CRenderingProfileService::Read_ExperimentValues();
	const auto& experimentFields = Client::CRenderingProfileService::Experiment_Fields();

	for (size_t i = static_cast<size_t>(F::OPT_FRUSTUM); i <= static_cast<size_t>(F::OPT_PARTICLE_WORKERS); ++i)
	{
		scalar(omit(static_cast<F>(i)) ? 0.0 : optimization.values[i], experimentFields[i].id);
	}

	const auto visibility = game.Get_MapVisibilitySettings();

	scalar(visibility.GpuVisibilityEnabled, "optimization.gpuVisibility");
	scalar(visibility.GpuHiZEnabled, "optimization.gpuHiZ");
	scalar(visibility.DistanceScale, "optimization.distanceScale");
	scalar(visibility.DistanceMaxPixels, "optimization.distanceMaxPixels");
#ifdef _DEBUG
	scalar(1, "build.debug");
#else
	scalar(0, "build.debug");
#endif
	scalar(_ITERATOR_DEBUG_LEVEL, "build.iteratorDebugLevel");
	scalar(_MSC_VER, "build.msvc");
	scalar(sizeof(void*) * 8u, "build.pointerBits");

	return stream.str();
}
// 호출 위치 · CRenderingBenchmark::Finalize
// Values 항목을 정렬해 후속 작업에 넘긴다.
static double Percentile(vector<double> Values, const double fPercentile)
{
	// 판단 1. Values에서 처리할 원소가 하나도 없을 때 반환할 값은 0.0이다. 이 경우 순회를 시작할 필요가 없다.
	if (Values.empty())
	{
		return 0.0;
	}

	std::sort(Values.begin(), Values.end());

	const double fRank = fPercentile * static_cast<double>(Values.size() - 1u);
	const size_t iLower = static_cast<size_t>(fRank);
	const size_t iUpper = (std::min)(iLower + 1u, Values.size() - 1u);
	const double fFraction = fRank - static_cast<double>(iLower);

	return Values[iLower] + (Values[iUpper] - Values[iLower]) * fFraction;
}

// 대표 호출 위치 · CRenderingBenchmark::Finalize
// 벤치마크 기록을 구별할 수 있도록 현재 달력 시각을 문자열로 포맷한다.
static string Now_Timestamp()
{
	const auto Now = chrono::system_clock::now();
	const time_t CalendarTime = chrono::system_clock::to_time_t(Now);
	tm LocalTime{};

	localtime_s(&LocalTime, &CalendarTime);
	ostringstream Stream;
	Stream << put_time(&LocalTime, "%Y-%m-%d %H:%M:%S");

	return Stream.str();
}

// 대표 호출 위치 · CRenderingBenchmark::Save_Json (Value에 r.strLabel 전달)
// JSON 문자열을 깨뜨릴 수 있는 따옴표·역슬래시 등의 문자를 이스케이프한 표기로 바꾼다.
static string Escape_Json(const string& Value)
{
	string Escaped;
	Escaped.reserve(Value.size() + 8u);

	for (const char Character : Value)
	{
		switch (Character)
		{
		case '"':
			Escaped += "\\\"";
			break;
		case '\\':
			Escaped += "\\\\";
			break;
		case '\n':
			Escaped += "\\n";
			break;
		case '\r':
			Escaped += "\\r";
			break;
		case '\t':
			Escaped += "\\t";
			break;
		default:
			// 판단 1. JSON의 제어 문자 판정은 부호 없는 바이트를 기준으로 한다. 음수인 char 값을 모두 제어 문자로 오인하지 않게 한다.
			if (static_cast<unsigned char>(Character) < 0x20u)
			{
				static constexpr char hex[] = "0123456789abcdef";
				Escaped += "\\u00";
				Escaped += hex[(Character >> 4) & 15];
				Escaped += hex[Character & 15];
			}
			else
			{
				Escaped += Character;
			}
			break;
		}
	}

	return Escaped;
}

// 호출 위치 · CRenderingBenchmark::Queue_RawEvidence
// run.strRecipeId의 접두사를 "optimization."와 비교해 문자열을 분류한다.
static string OptimizationApplicability(const Client::RENDERING_BENCHMARK_RUN& run)
{
	using C = Engine::EProfilerCounter;
	const auto n = [&](C c)
	{
		return run.counterTotals[static_cast<size_t>(c)];
	};

	// 판단 1. 최적화 실험 레시피만 해당 최적화 기능의 적용 여부를 검사한다. 다른 측정 종류를 같은 비교 조건으로 분류하지 않는다.
	if (!run.strRecipeId.starts_with("optimization."))
	{
		return {};
	}

	double observed = 0;

	if (run.strRecipeId == "optimization.frustum")
	{
		observed = n(C::MapCullingCandidates);
	}
	else if (run.strRecipeId == "optimization.occlusion")
	{
		observed = n(C::MapOcclusionCandidates);
	}
	else if (run.strRecipeId == "optimization.distance")
	{
		observed = n(C::MapDistanceTestedInstances) + n(C::MapDistanceRejectedInstances);
	}
	else if (run.strRecipeId == "optimization.mesh-lod")
	{
		observed = n(C::MapLodAvailableDraws);
	}
	else if (run.strRecipeId == "optimization.map-instancing")
	{
		observed = n(C::MapVisibleInstances);
	}
	else if (run.strRecipeId == "optimization.identical-batch")
	{
		observed = n(C::MapIdenticalInstanceSourceDraws);
	}
	else if (run.strRecipeId == "optimization.lighting-bank")
	{
		observed = n(C::MapLightingBankSourceDraws);
	}
	else if (run.strRecipeId == "optimization.shadow-cache")
	{
		observed = n(C::ShadowStaticCasters);
	}
	else if (run.strRecipeId == "optimization.npc-pose-reuse")
	{
		observed = n(C::AnimationSampleRequests);
	}
	else if (run.strRecipeId == "optimization.particle-root-cache")
	{
		observed = n(C::EffectParticleRootInverseRequests);
	}
	else if (run.strRecipeId == "optimization.map-workers")
	{
		observed = n(C::MapVisibilityPreparedBatches);
	}
	else if (run.strRecipeId == "optimization.particle-workers")
	{
		observed = n(C::EffectParticleCallerJobs) + n(C::EffectParticleWorkerJobs);
	}

	// Several producers count only the enabled path. OFF zero is not proof
	// that the scene has no candidates; use the ON phase to establish that.
	if (observed <= 0)
	{
		return run.strVariant == "A" ? "A: OFF 경로; 적용 대상은 B 표본으로 확인"
									 : "B: 적용 대상 관측 0 · 최적화 효과 미입증";
	}

	return run.strVariant + ": 적용 대상 관측됨 · 비용과 실제 감소량을 함께 확인";
}

// 호출 위치 · CRenderingBenchmark::Queue_RawEvidence
// 스냅샷과 프레임·문자열 등 내부 저장 공간의 용량을 더해 원시 근거 자료가 차지하는 바이트 수를 추정한다.
static size_t RawEvidenceBytes(const Engine::FProfilerCaptureSnapshot& snapshot)
{
	size_t bytes = sizeof(snapshot) + snapshot.Frames.capacity() * sizeof(Engine::FProfilerFrame);
	bytes += snapshot.ScopeNames.capacity() * sizeof(string);

	for (const auto& name : snapshot.ScopeNames)
	{
		bytes += name.capacity();
	}

	for (const auto& frame : snapshot.Frames)
	{
		bytes += frame.CpuScopes.capacity() * sizeof(Engine::FProfilerScopeSample);
		bytes += frame.GpuScopes.capacity() * sizeof(Engine::FProfilerGpuScopeSample);
		bytes += frame.MeshDraws.capacity() * sizeof(Engine::FProfilerMeshDrawSample);
		bytes += frame.ViewportPresents.capacity() * sizeof(Engine::FProfilerViewportPresent);
	}

	return bytes;
}

NS_BEGIN(Client)
void CRenderingBenchmark::Render_OptimizationSection(CRenderingProfileService& profiles)
{
	auto& game = Engine::CGameInstance::Get();

	const bool busy = m_bCapturing || m_bSequence || m_RawExporter.IsSaving();
	const auto original =
		m_bExperimentActive ? m_ExperimentOriginal : CRenderingProfileService::Read_ExperimentValues();

	// 같은 장면에서 한 최적화만 OFF/ON 비교합니다. 고정 카메라 ABBA: A1 → B1 → B2 → A2. 준비·저장 시간은 표본에서 제외하고 마지막에는 이전 A/B 화면으로 돌아갑니다.
	// 카메라·viewport·다른 옵션이 바뀌면 비교를 제외합니다. 움직이는 컷신과 NPC·이펙트 재생은 결정적 replay가 아니므로 고정 시점의 비용과 원본 증거를 함께 확인하세요.
	ImGui::BeginDisabled(busy);
	ImGui::SliderInt("측정 프레임##optimization", &m_iFrameInput, 10, 900);
	int warm = static_cast<int>(m_iWarmupInput);

	// 판단 1. ‘준비 프레임’의 값이 실제로 바뀐 경우에만 m_iWarmupInput에 static_cast<uint32_t>(warm) 값을 저장한다.
	if (ImGui::SliderInt("준비 프레임##optimization", &warm, 2, 120))
	{
		m_iWarmupInput = static_cast<uint32_t>(warm);
	}

	ImGui::EndDisabled();

	if (m_bOptimizationSession)
	{
		ImGui::Checkbox("F1 숨김 중 유지", &m_bKeepOptimizationHidden);
		// 다시 F1을 열고 원래 화면으로 복귀할 수 있습니다. 종료·취소·장면 변경·실패는 계속 복원합니다. 숨김 상태는 warmup이 끝나기 전에 고정하세요.
	}

	if (busy && ImGui::Button("측정 취소 · 원래값 복원"))
	{
		Cancel_Capture("최적화 측정을 취소했습니다.");
	}

	ImGui::TextWrapped("%s", m_strStatus.c_str());
	ImGui::TextWrapped("%s", m_strSaveStatus.c_str());

	// 선택은 목록 강조만 바꾼다. A/B와 ABBA 명령이 기존 세션 소유권을 획득한다.
	static int selected = -1;

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("OptimizationComparison", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
	{
		ImGui::TableSetupColumn("항목", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("A / B", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() * 3.2f);

		for (size_t i = 0; i < std::size(ExperimentRecipes); ++i)
		{
			const auto& recipe = ExperimentRecipes[i];

			if (!string_view(recipe.Id).starts_with("optimization."))
			{
				continue;
			}

			string unavailable;

			if (recipe.RequiredEnabled != NoGate && original.values[static_cast<size_t>(recipe.RequiredEnabled)] == 0)
			{
				unavailable =
					recipe.RequiredEnabled == ExperimentField::SHADOW_ENABLED ? "그림자 OFF" : "맵 instancing OFF";
			}

			if (recipe.Field == ExperimentField::OPT_LIGHTING_BANK &&
				original.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] == 0)
			{
				unavailable = "Source material OFF";
			}

			ImGui::PushID(static_cast<int>(i));
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);

			if (ImGui::Selectable(recipe.Name, selected == static_cast<int>(i)))
			{
				selected = static_cast<int>(i);
			}

			// 판단 2-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (!unavailable.empty() && ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", unavailable.c_str());
			}

			ImGui::TableSetColumnIndex(1);
			ImGui::BeginDisabled(busy || !unavailable.empty());

			const bool active = m_bExperimentActive && m_strPreparedComparisonRowId == recipe.Id;

			if (ImGui::Button(active && !m_bVariantB ? "A*###A" : "A###A"))
			{
				selected = static_cast<int>(i);

				if (Prepare_OptimizationPair(i, profiles))
				{
					Apply_ExperimentVariant(false);
				}
			}

			ImGui::SameLine();

			if (ImGui::Button(active && m_bVariantB ? "B*###B" : "B###B"))
			{
				selected = static_cast<int>(i);
				Prepare_OptimizationPair(i, profiles);
			}

			ImGui::EndDisabled();
			ImGui::PopID();
		}

		ImGui::EndTable();
	}

	if (selected >= 0 && selected < static_cast<int>(std::size(ExperimentRecipes)))
	{
		const auto& recipe = ExperimentRecipes[selected];
		ImGui::SeparatorText(recipe.Name);
		ImGui::BeginDisabled(busy);

		if (ImGui::Button("ABBA 측정"))
		{
			if (Prepare_OptimizationPair(static_cast<size_t>(selected), profiles))
			{
				Start_ComparisonMeasurement(game.Get_Profiler());
			}
		}

		ImGui::EndDisabled();
		Render_ComparisonCost(recipe.Id);
	}

	Render_Results();
}

// 직접 호출 · CRenderingWorkbench::AcquireBenchmark(RenderingWorkbench.cpp)
// CP_UTF8 코드 페이지 기준으로 입력을 바이트 문자열로 변환한다.
void CRenderingBenchmark::Set_DeviceInfo(ID3D11Device* device)
{
	m_bDeviceInfoValid = false;
	m_DeviceCreationFlags = 0;
	m_AdapterName = "unavailable";

	// 판단 1. device의 멤버 GetCreationFlags에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!device)
	{
		return;
	}

	m_DeviceCreationFlags = device->GetCreationFlags();
	Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
	Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
	DXGI_ADAPTER_DESC description{};

	if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(dxgi.GetAddressOf()))) &&
		SUCCEEDED(dxgi->GetAdapter(adapter.GetAddressOf())) && SUCCEEDED(adapter->GetDesc(&description)))
	{
		char name[512]{};

		if (WideCharToMultiByte(CP_UTF8, 0, description.Description, -1, name, sizeof(name), nullptr, nullptr) > 0)
		{
			m_AdapterName = name;
			m_bDeviceInfoValid = true;
		}
	}
}

// Apply_ComparisonPair에 a, b를 인자로 전달한다.
bool_t CRenderingBenchmark::Prepare_OptimizationPair(size_t recipeIndex, CRenderingProfileService& profiles)
{
	if (recipeIndex >= std::size(ExperimentRecipes) ||
		!string_view(ExperimentRecipes[recipeIndex].Id).starts_with("optimization."))
	{
		return false;
	}

	const bool wasActive = m_bExperimentActive;

	if (!Start_SessionExperiment(profiles))
	{
		return false;
	}

	const auto& recipe = ExperimentRecipes[recipeIndex];
	auto a = m_ExperimentOriginal, b = a;

	if (recipe.RequiredEnabled != NoGate && a.values[static_cast<size_t>(recipe.RequiredEnabled)] == 0)
	{
		if (!wasActive)
		{
			End_Experiment();
		}

		m_strStatus = "전제 설정이 OFF입니다. 다른 옵션을 자동 변경하지 않습니다.";
		return false;
	}

	if (recipe.Field == ExperimentField::OPT_LIGHTING_BANK &&
		a.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] == 0)
	{
		if (!wasActive)
		{
			End_Experiment();
		}

		m_strStatus = "조명 bank는 원본 source material 경로가 필요합니다.";
		return false;
	}

	a.values[static_cast<size_t>(recipe.Field)] = 0;
	b.values[static_cast<size_t>(recipe.Field)] = 1;

	// 판단 1. m_iWarmupInput 갱신은 Apply_ComparisonPair 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (!Apply_ComparisonPair(a, b))
	{
		if (!wasActive)
		{
			const auto status = m_strStatus;

			End_Experiment();
			m_strStatus = status;
		}

		return false;
	}

	m_iWarmupInput = (std::max)(2u, m_iWarmupInput);
	m_iPresentationStage = -1;
	m_iSelectedRecipe = m_iPreparedRecipe = static_cast<int>(recipeIndex);
	m_iSweepField = static_cast<int>(recipe.Field);
	m_fSweepMinimum = 0;
	m_fSweepMaximum = 1;
	m_iSweepSteps = 2;
	Mark_PreparedComparison(recipe.Id);
	std::snprintf(m_LabelBuffer.data(), m_LabelBuffer.size(), "%s", recipe.Id);
	m_strStatus = "A는 해당 최적화 OFF, B는 ON입니다. 종료 시 시작할 때의 전체 설정으로 복원합니다.";

	return true;
}

// m_DirectTargetViews에 보관한 항목을 비운다. m_bKeepOptimizationHidden를 false로 되돌린다.
void CRenderingBenchmark::Shutdown(CRenderingProfileService& profiles)
{
	m_bKeepDirectHidden = false;
	m_DirectTargetViews.clear();
	m_pDirectTargetBlend.Reset();
	m_bKeepMathLabHidden = false;
	m_bKeepOptimizationHidden = false;
	Update_RestorationPreview(profiles, false);

	if (m_bCapturing || m_bSequence)
	{
		Cancel_Capture("Benchmark shutdown; completed evidence retained.");
	}

	Poll_RawEvidence();

	// The existing summary future owns no Engine data. Join the older summary
	// before queueing the final owned run list; otherwise queued runs are lost.
	// 판단 1. 비동기 저장이 시작된 경우에만 그 결과를 수거할 수 있다. 종료 시에는 측정 중단과 미완료 저장 정리를 각각 확인한다.
	if (m_SaveFuture.valid())
	{
		try
		{
			m_strSaveStatus = m_SaveFuture.get().message;
		}
		catch (const exception& error)
		{
			m_strSaveStatus = error.what();
		}
	}

	for (auto& run : m_Runs)
	{
		if (!run.rawEvidencePath.empty() && !run.rawEvidenceReady && run.rawEvidencePath == m_RawSavePath)
		{
			run.rawEvidenceStatus = "종료 시 원본 저장 완료 미확인 · 유효 증거로 사용하지 마세요";
		}
	}

	if (!m_Runs.empty())
	{
		Queue_Save(true);
	}
	// The raw exporter uses its existing cancellation/bounded join on destruction.
	// Final summary records pending raw evidence as incomplete, never successful.
}

// snapshot.Frames.size() 값이 run.iFrames와 다른 경우 false를 반환한다. path의 string 결과를 run.rawEvidencePath에 기록한다.
bool CRenderingBenchmark::Queue_RawEvidence(Engine::FProfilerCaptureSnapshot&& snapshot, RENDERING_BENCHMARK_RUN& run)
{
	run.applicability = OptimizationApplicability(run);

	if (m_RawExporter.IsSaving())
	{
		run.rawEvidenceStatus = "원본 증거 저장기가 사용 중입니다.";
		return false;
	}

	// Preserve only this phase before a later phase can evict its history.
	double excludedMaximum = 0;

	for (const auto& frame : snapshot.Frames)
	{
		if (frame.FrameNumber < run.firstFrame || frame.FrameNumber > run.lastFrame)
		{
			excludedMaximum = (std::max)(excludedMaximum, frame.FrameIntervalMs);
		}
	}

	std::erase_if(
		snapshot.Frames,
		[&](const auto& frame)
		{
			return frame.FrameNumber < run.firstFrame || frame.FrameNumber > run.lastFrame;
		});

	if (snapshot.Frames.size() != run.iFrames)
	{
		run.rawEvidenceStatus = "원본 증거의 프레임 범위가 측정 결과와 다릅니다.";
		return false;
	}

	auto& window = snapshot.CaptureWindow;
	window.RequestedFrames = run.iFrames;
	window.SavedFrames = snapshot.Frames.size();
	window.ExcludedRetainedFrames = window.RetainedFrames - window.SavedFrames;
	window.FirstSavedFrameNumber = run.firstFrame;
	window.LastSavedFrameNumber = run.lastFrame;
	window.ExcludedMaxFrameIntervalMs = excludedMaximum;
	constexpr size_t maximumBytes = 64u * 1024u * 1024u;

	if (RawEvidenceBytes(snapshot) > maximumBytes)
	{
		run.rawEvidenceStatus =
			"단계 원본 증거가 64 MiB 한도를 넘었습니다. 측정 프레임/상세 scope를 줄여 다시 측정하세요.";
		return false;
	}

	auto path = Make_DefaultPath();
	path.replace_filename("evidence_" + path.filename().string());

	auto context = m_OptimizationCaptureContext;
	context.RenderingAssets["benchmark.repetition"] = std::to_string(run.repetition);
	context.RenderingAssets["benchmark.conditionsStable"] = run.bConditionsStable ? "true" : "false";
	context.RenderingAssets["benchmark.failureReason"] = run.strFailureReason;
	context.RenderingAssets["benchmark.frameRange"] =
		std::to_string(run.firstFrame) + ".." + std::to_string(run.lastFrame);
	string error;
	run.rawEvidencePath = path.string();

	// 판단 1. m_RawSavePath 갱신은 BeginSave 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_RawExporter.BeginSave(std::move(snapshot), path, &error, std::move(context)))
	{
		run.rawEvidenceStatus = "원본 증거 저장 시작 실패: " + error;
		return false;
	}

	m_RawSavePath = run.rawEvidencePath;
	run.rawEvidenceStatus = "저장 중";

	return true;
}

// true 값을 m_bSaveQueued에 기록한다.
void CRenderingBenchmark::Poll_RawEvidence()
{
	FProfilerCaptureSaveResult result;

	if (!m_RawExporter.Poll(result))
	{
		return;
	}

	for (auto& run : m_Runs)
	{
		// 판단 1. 원시 캡처 저장은 비동기다. 완료 통지가 가리키는 경로와 같은 실행 기록에만 성공·실패 결과를 붙인다.
		if (run.rawEvidencePath == m_RawSavePath)
		{
			run.rawEvidenceReady = result.Succeeded;
			run.rawEvidenceStatus = result.Succeeded ? "저장 완료" : "저장 실패: " + result.Error;
		}
	}

	m_RawSavePath.clear();
	m_bSaveQueued = true;

	if (!result.Succeeded && m_bOptimizationSession)
	{
		Cancel_Capture("원본 증거 저장 실패: " + result.Error);
	}
}

// 반환할 context의 Valid에 true를 기록한다. Adapter에는 m_AdapterName를 대응시킨다.
Client::FProfilerCaptureContext CRenderingBenchmark::Sample_OptimizationContext() const
{
	auto& game = Engine::CGameInstance::Get();

	FProfilerCaptureContext context;
	context.Valid = true;
	context.LevelId = game.Get_CurrentLevelID();
	context.Adapter = m_AdapterName;
	context.DeviceCreationFlags = m_DeviceCreationFlags;

	const auto viewport = game.Get_ViewportSize();
	context.Viewport = {viewport.x, viewport.y};

	if (const auto* p = game.Get_CamPosition())
	{
		context.CameraPosition = {p->x, p->y, p->z, p->w};
	}

	if (const auto* p = game.Get_Transform(Engine::D3DTS::VIEW))
	{
		std::memcpy(context.ViewMatrix.data(), p, sizeof(*p));
	}

	// 판단 1. 투영 행렬은 현재 카메라에서 얻을 수 있을 때만 측정 문맥에 복사한다. 유효하지 않은 행렬을 실제 측정 조건으로 남기지 않는다.
	if (const auto* p = game.Get_Transform(Engine::D3DTS::PROJ))
	{
		std::memcpy(context.ProjectionMatrix.data(), p, sizeof(*p));
	}

	const auto& shadow = game.Get_ShadowLightDesc().Settings;
	context.ShadowEnabled = shadow.bEnabled;
	context.ShadowWidth = shadow.fOrthographicWidth;
	context.ShadowHeight = shadow.fOrthographicHeight;
	context.ShadowStrength = shadow.fStrength;

	const auto quality = game.Get_RenderQualitySettings();
	context.SSAOEnabled = quality.bSSAOEnabled;
	context.BloomEnabled = quality.bBloomEnabled;
	context.FXAAEnabled = quality.bFXAAEnabled;
	DWORD foreground = 0;
	const auto window = GetForegroundWindow();

	GetWindowThreadProcessId(window, &foreground);
	context.ProcessForeground = foreground == GetCurrentProcessId();
	context.ClientWindowForeground = window == g_hWnd;
	context.WindowMinimized = IsIconic(g_hWnd) != FALSE;
	context.ForegroundFpsLimit = CUserSettings::Get().Get_FrameLimit(true);
	context.BackgroundFpsLimit = CUserSettings::Get().Get_FrameLimit(false);
	context.EffectiveFpsLimit = context.ProcessForeground ? context.ForegroundFpsLimit : context.BackgroundFpsLimit;

	const auto& fields = CRenderingProfileService::Experiment_Fields();

	for (size_t i = 0; i < fields.size(); ++i)
	{
		context.RenderingOptions[fields[i].id] = m_CaptureValues.values[i];
	}

	const auto visibility = game.Get_MapVisibilitySettings();
	context.RenderingOptions["optimization.distanceScale"] = visibility.DistanceScale;
	context.RenderingOptions["optimization.distanceMaxPixels"] = visibility.DistanceMaxPixels;
	context.RenderingOptions["benchmark.workbenchVisible"] = m_bToolVisible ? 1 : 0;
	context.RenderingAssets["benchmark.contextSampling"] =
		"start of sampled phase after warmup; per-frame condition fingerprint checked";
	context.RenderingAssets["benchmark.measurementId"] = m_strMeasurementId;
	context.RenderingAssets["benchmark.experimentId"] = m_strCaptureExperimentId;
	context.RenderingAssets["benchmark.variant"] = m_strCaptureVariant;
	context.RenderingAssets["benchmark.row"] = m_strMeasurementRowId;

	return context;
}

// RenderingExperimentBit에 RENDERING_EXPERIMENT_FIELD::SOURCE_MATERIALS를 인자로 전달한다.
string CRenderingBenchmark::Current_Conditions(
	RENDERING_EXPERIMENT_MASK excludedFields, map<string, string>* named, bool rowContext) const
{
	const auto* shadowBasis = m_pExperimentProfiles ? &m_pExperimentProfiles->Get_ExperimentShadowBasis() : nullptr;
	string result = ComparisonConditions(excludedFields, shadowBasis, named, rowContext);
	result += " deviceKnown=" + std::to_string(m_bDeviceInfoValid) +
			  " deviceFlags=" + std::to_string(m_DeviceCreationFlags) + " adapter=" + m_AdapterName;

	// 판단 1. 선택한 측정 행에서 문맥을 얻을 수 있는지 먼저 확인한다. 저장된 조건과 현재 관측 조건을 구분하는 기준이다.
	if (!rowContext)
	{
		result += " toolVisible=" + std::to_string(m_bToolVisible);
	}

	if (named)
	{
		(*named)["device.known"] = m_bDeviceInfoValid ? "1" : "0";
		(*named)["device.creationFlags"] = std::to_string(m_DeviceCreationFlags);
		(*named)["device.adapter"] = m_AdapterName;

		if (!rowContext)
		{
			(*named)["ui.workbenchVisible"] = m_bToolVisible ? "1" : "0";
		}
	}

	if (shadowBasis)
	{
		// Keep the underlying shadow owner in every fingerprint even while OFF
		// normalizes the visible Engine descriptor to defaults.
		ostringstream input;
		input.imbue(locale::classic());
		input << setprecision(9) << scientific;

		const auto& s = shadowBasis->Settings;

		for (auto v :
			 {shadowBasis->vEye.x,
			  shadowBasis->vEye.y,
			  shadowBasis->vEye.z,
			  shadowBasis->vEye.w,
			  shadowBasis->vAt.x,
			  shadowBasis->vAt.y,
			  shadowBasis->vAt.z,
			  shadowBasis->vAt.w,
			  s.fOrthographicWidth,
			  s.fOrthographicHeight,
			  s.fNear,
			  s.fFar,
			  s.fDepthBias,
			  s.fNormalBias,
			  s.fStrength,
			  s.fDynamicBakedStrength})
		{
			input << v << ' ';
		}

		input << s.bEnabled << ' ' << s.iPCFFilterRadius;
		result += " shadowBasis=" + input.str();

		if (named)
		{
			(*named)["shadow.underlyingBasis"] = input.str();
		}
	}

	if (m_bCaptureExperiment || m_bExperimentActive)
	{
		const bool source =
			(excludedFields & RenderingExperimentBit(RENDERING_EXPERIMENT_FIELD::SOURCE_MATERIALS)) == 0 &&
			Engine::CGameInstance::Get().Get_MaterialRenderSettings().bUseSourceMaterials;

		result += source ? " source=1" : " source=0";

		if (named)
		{
			(*named)["material.sourceEnabled"] = source ? "1" : "0";
		}

		if (m_pExperimentProfiles)
		{
			if (named)
			{
				(*named)["owner.profile"] = m_pExperimentProfiles->Get_ActiveProfileId();
				(*named)["owner.levelQuality"] = m_pExperimentProfiles->Get_LevelQualityProfileId();
				(*named)["owner.region"] = m_pExperimentProfiles->Get_AppliedEnvironmentRegionId();
				(*named)["owner.generation"] = std::to_string(m_pExperimentProfiles->Get_ProfileGeneration());
			}

			result += " owner=" + m_pExperimentProfiles->Get_ActiveProfileId() + "/" +
					  m_pExperimentProfiles->Get_LevelQualityProfileId() + "/" +
					  m_pExperimentProfiles->Get_AppliedEnvironmentRegionId() + "/" +
					  std::to_string(m_pExperimentProfiles->Get_ProfileGeneration());
		}
	}

	return result;
}
NS_END

// 대표 호출 위치 · CRenderingBenchmark::Build_ComparisonCost (left에 run.expectedA 전달)
static bool SameComparisonValues(
	const Client::RENDERING_EXPERIMENT_VALUES& left, const Client::RENDERING_EXPERIMENT_VALUES& right)
{
	// Renderer setters consume floats. A decimal recipe endpoint and the
	// value read back from that setter must use the same precision.
	// 판단 1. 두 렌더링 실험 조건의 항목별 값을 대조해 같은 비교 설정인지 검사한다.
	for (size_t i = 0; i < left.values.size(); ++i)
	{
		if (!std::isfinite(left.values[i]) || !std::isfinite(right.values[i]) ||
			static_cast<float>(left.values[i]) != static_cast<float>(right.values[i]))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · ComparisonRunValuesValid (actual에 run.appliedValues 전달)
// actual, normalized를 SameComparisonValues에 넘긴다.
static bool ComparisonAppliedValuesMatch(
	const Client::RENDERING_EXPERIMENT_VALUES& actual, const Client::RENDERING_EXPERIMENT_VALUES& expected)
{
	auto normalized = expected;
	using F = Client::RENDERING_EXPERIMENT_FIELD;

	// CShadow::Apply_Shadow_Light resets an OFF descriptor's strength,
	// but explicitly preserves PCF radius. Do not relax other inputs.
	if (normalized.values[static_cast<size_t>(F::SHADOW_ENABLED)] == 0)
	{
		normalized.values[static_cast<size_t>(F::SHADOW_STRENGTH)] = Engine::SHADOW_SETTINGS{}.fStrength;
	}

	return SameComparisonValues(actual, normalized);
}

// 대표 호출 위치 · CRenderingBenchmark::Build_ComparisonCost
// run.strMeasurementId가 비어 있는 경우 true를 반환한다.
static bool ComparisonRunValuesValid(const Client::RENDERING_BENCHMARK_RUN& run)
{
	if (run.strMeasurementId.empty())
	{
		return true;
	}

	return (run.strVariant == "A" || run.strVariant == "B") &&
		   ComparisonAppliedValuesMatch(run.appliedValues, run.strVariant == "B" ? run.expectedB : run.expectedA);
}

// 대표 호출 위치 · CRenderingBenchmark::Save_Json
// a.strMeasurementId가 비어 있는 경우 그리고 b.strMeasurementId가 비어 있는 경우 true를 반환한다.
static bool ComparisonRunsMatch(const Client::RENDERING_BENCHMARK_RUN& a, const Client::RENDERING_BENCHMARK_RUN& b)
{
	if (!a.bConditionsStable || !b.bConditionsStable || a.fieldMask != b.fieldMask ||
		a.strComparisonConditions != b.strComparisonConditions || a.strExperimentId != b.strExperimentId)
	{
		return false;
	}

	if (a.strMeasurementId.empty() && b.strMeasurementId.empty())
	{
		return true;
	}

	return !a.strMeasurementId.empty() && a.strMeasurementId == b.strMeasurementId &&
		   a.strComparisonRowId == b.strComparisonRowId && a.strComparisonSessionId == b.strComparisonSessionId &&
		   a.repetition == b.repetition && a.iFrames == b.iFrames && a.iFrames > 0 &&
		   a.warmupFrames == b.warmupFrames && SameComparisonValues(a.expectedA, b.expectedA) &&
		   SameComparisonValues(a.expectedB, b.expectedB) && ComparisonRunValuesValid(a) && ComparisonRunValuesValid(b);
}
// 호출 위치 · CRenderingBenchmark::Save_Json (반환값을 completeEvidence에 저장)
// current.strMeasurementId가 비어 있는 경우 false를 반환한다. found의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool OptimizationEvidenceComplete(
	const Client::RENDERING_BENCHMARK_RUN& current, const vector<Client::RENDERING_BENCHMARK_RUN>& runs)
{
	if (!current.strRecipeId.starts_with("optimization."))
	{
		return true;
	}

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (current.strMeasurementId.empty())
	{
		return false;
	}

	array<bool, 4> found{};
	auto sameRepeat = current;

	for (const auto& run : runs)
	{
		if (run.strMeasurementId == current.strMeasurementId)
		{
			sameRepeat.repetition = run.repetition;

			if (!run.rawEvidenceReady || !ComparisonRunsMatch(sameRepeat, run) || run.repetition < 1 ||
				run.repetition > 2 || (run.strVariant != "A" && run.strVariant != "B"))
			{
				return false;
			}

			const size_t index = (run.repetition - 1u) * 2u + (run.strVariant == "B" ? 1u : 0u);

			if (found[index])
			{
				return false;
			}

			found[index] = true;
		}
	}

	return std::all_of(
		found.begin(),
		found.end(),
		[](bool value)
		{
			return value;
		});
}

NS_BEGIN(Client)
// m_bExperimentActive 조건이 켜진 경우 true를 반환한다. 입력 profiles와 true를 Update_RestorationPreview에 전달한다.
bool_t CRenderingBenchmark::Start_SessionExperiment(CRenderingProfileService& profiles)
{
	if (m_bCapturing || m_bSequence || m_bSweep)
	{
		m_strStatus = "측정·반복·sweep를 종료한 뒤 세션 실험을 시작하세요. 현재 설정을 유지합니다.";
		return false;
	}

	Update_RestorationPreview(profiles, true);

	if (m_bExperimentActive)
	{
		return true;
	}

	if (!m_strRestorationLastProfileId.empty())
	{
		m_strStatus = "Rendering restoration에서 Return to entry를 누른 뒤 시작하세요. 현재 비교 profile은 유지합니다.";
		return false;
	}

	if (m_bPixelDiagnosticsActive)
	{
		m_strStatus = "픽셀 진단을 원래 화면으로 복귀한 뒤 비교를 시작하세요.";
		return false;
	}

	// 판단 1. Start_Experiment 호출에 필요한 profiles의 조건을 먼저 확인한다. profiles.Get_ComparisonOptions().bActive ||
	// profiles.Has_ExperimentPreview()인 경우에는 false를 반환한다.
	if (profiles.Get_ComparisonOptions().bActive || profiles.Has_ExperimentPreview())
	{
		m_strStatus =
			"기존 Live rendering comparison을 Reset한 뒤 시작하세요. 다른 비교의 설정을 자동 해제하지 않습니다.";
		return false;
	}

	return Start_Experiment(profiles);
}

// 실험·픽셀 진단 등의 활성 상태에 맞는 세션 제어와 비교 조작을 벤치마크 패널에 표시한다.
void CRenderingBenchmark::Render_SessionBar(CRenderingProfileService& profiles)
{
	const bool active = m_bExperimentActive || m_bPixelDiagnosticsActive || !m_strRestorationLastProfileId.empty() ||
						profiles.Get_ComparisonOptions().bActive;

	ImGui::TextUnformatted(active ? "임시 비교" : "현재 화면");

	if (active)
	{
		ImGui::SameLine();

		// 판단 1. 실행 중인 비교를 끝내는 동작은 버튼을 선택한 프레임에만 수행한다. 세션을 표시하는 것만으로 비교를 종료하지 않는다.
		if (ImGui::SmallButton("비교 종료"))
		{
			if (m_bExperimentActive)
			{
				End_Experiment();
			}
			else
			{
				Cancel_Capture("Preview ended; completed measurements retained.");
				profiles.Clear_ComparisonOptions();

				if (!m_strRestorationLastProfileId.empty())
				{
					Return_ToEntryProfile(profiles);
				}

				if (m_bPixelDiagnosticsActive &&
					SUCCEEDED(Engine::CGameInstance::Get().Apply_MaterialRenderSettings(m_PixelEntrySettings)))
				{
					m_bPixelDiagnosticsActive = false;
					m_strPixelMaterialKey.clear();
				}

				if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
				{
					arena->Reset_MapLightComparison();
				}
			}
		}
	}

	ImGui::Separator();
}

//MainApp의 Debug/Release 작업창은 같은 입력을 사용한다. 창 열기는 현재값 조회만 하며,
//사용자가 바꾼 필드만 기존 profile overlay에 제출하여 파일 저장 없이 다음 프레임에 적용한다.
void CRenderingBenchmark::Render_DirectControls(CRenderingProfileService& profiles)
{
	Update_RestorationPreview(profiles, true);

	if (!m_bExperimentActive)
	{
		m_bDirectPreview = false;
		m_bKeepDirectHidden = false;
		m_iDirectFields = {};
	}

	ImGui::Checkbox("Render Targets", &m_bDirectTargetsVisible);

	ImGui::SeparatorText("현재 렌더링 수치 조절");
	ImGui::TextDisabled("현재 장면에 즉시 적용");
	ImGui::BeginDisabled(!m_bDirectPreview);

	// 판단 1. ‘현재 조절값 복원’에 선택 입력이 들어온 프레임에만 End_Experiment을 호출한다.
	if (ImGui::Button("현재 조절값 복원"))
	{
		End_Experiment();
		m_strDirectStatus =
			m_bExperimentActive ? "복원 실패: " + m_strStatus : "조절을 종료하고 장면 설정으로 복원했습니다.";
	}

	ImGui::SameLine();
	ImGui::Checkbox("촬영 중 창을 숨겨도 적용 유지", &m_bKeepDirectHidden);
	ImGui::EndDisabled();
	ImGui::TextDisabled("별도 유지 선택이 없으면 창을 닫을 때 복원됩니다. 성능 수집과 저장: F7 Profiler");
	ImGui::TextDisabled("기여도 체크 해제는 0, 다시 켜기는 마지막 ON 배율입니다. 처음 값이 0이면 1로 시작합니다.");

	const bool anotherPreview = (m_bExperimentActive && !m_bDirectPreview) || m_bPixelDiagnosticsActive ||
								profiles.Get_ComparisonOptions().bActive;

	if (anotherPreview)
	{
		ImGui::TextWrapped("다른 미리보기가 활성 상태입니다. 해당 미리보기를 복원한 뒤 조절할 수 있습니다.");

		if (ImGui::Button("기존 미리보기 복원"))
		{
			if (m_bExperimentActive)
			{
				End_Experiment();
			}

			if (m_bPixelDiagnosticsActive)
			{
				if (SUCCEEDED(Engine::CGameInstance::Get().Apply_MaterialRenderSettings(m_PixelEntrySettings)))
				{
					m_bPixelDiagnosticsActive = false;
					m_strPixelMaterialKey.clear();
				}
			}

			profiles.Clear_ComparisonOptions();
		}
	}

	//이전 후보의 미변경 필드는 복사하지 않는다. 타 owner의 최신 값을 읽고 우리 필드만 겹친다.
	RENDERING_EXPERIMENT_VALUES candidate = CRenderingProfileService::Read_ExperimentValues();

	if (m_bDirectPreview)
	{
		for (size_t index = 0; index < RENDERING_EXPERIMENT_FIELD_COUNT; ++index)
		{
			if (m_iDirectFields & RenderingExperimentBit(static_cast<ExperimentField>(index)))
			{
				candidate.values[index] = m_ExperimentB.values[index];
			}
		}
	}

	if (!m_bDirectPreview)
	{
		m_DirectContributionLastOn.fill(0.0);
	}

	RENDERING_EXPERIMENT_MASK editedFields{};
	const auto& fields = CRenderingProfileService::Experiment_Fields();
	const auto editToggle = [&](const char* label, ExperimentField field)
	{
		const size_t index = static_cast<size_t>(field);
		bool enabled = candidate.values[index] != 0.0;

		if (ImGui::Checkbox(label, &enabled))
		{
			candidate.values[index] = enabled ? 1.0 : 0.0;
			editedFields |= RenderingExperimentBit(field);
		}
	};
	const auto editNumber = [&](const char* label, ExperimentField field)
	{
		const size_t index = static_cast<size_t>(field);
		ImGui::PushID(static_cast<int>(index));
		ImGui::SetNextItemWidth(180.f);
		bool changed = false;

		if (field == ExperimentField::SSAO_SAMPLES)
		{
			int selection = candidate.values[index] == 4.0 ? 0 : candidate.values[index] == 8.0 ? 1 : 2;

			if (ImGui::Combo(
					label,
					&selection,
					"4\0"
					"8\0"
					"12\0"))
			{
				candidate.values[index] = (selection + 1) * 4;
				changed = true;
			}
		}
		else if (field == ExperimentField::SSGI_SAMPLES || field == ExperimentField::SSR_STEPS)
		{
			const int first = field == ExperimentField::SSGI_SAMPLES ? 4 : 16;
			int selection = candidate.values[index] == first ? 0 : candidate.values[index] == first * 2 ? 1 : 2;

			if (ImGui::Combo(
					label,
					&selection,
					field == ExperimentField::SSGI_SAMPLES ? "4\0"
															 "8\0"
															 "16\0"
														   : "16\0"
															 "32\0"
															 "64\0"))
			{
				candidate.values[index] = first * (1 << selection);
				changed = true;
			}
		}
		else if (field == ExperimentField::PCF_RADIUS || field == ExperimentField::TEXTURE_MIN_MIP)
		{
			int value = static_cast<int>(candidate.values[index]);

			if (ImGui::SliderInt(
					label,
					&value,
					static_cast<int>(fields[index].minimum),
					static_cast<int>(fields[index].maximum)))
			{
				candidate.values[index] = value;
				changed = true;
			}
		}
		else
		{
			float value = static_cast<float>(candidate.values[index]);

			if (ImGui::DragFloat(
					label,
					&value,
					static_cast<float>(fields[index].step),
					static_cast<float>(fields[index].minimum),
					static_cast<float>(fields[index].maximum),
					"%.5g",
					ImGuiSliderFlags_AlwaysClamp))
			{
				candidate.values[index] = value;
				changed = true;
			}
		}

		if (changed)
		{
			editedFields |= RenderingExperimentBit(field);
		}

		ImGui::PopID();
	};

	// OFF의 0과 마지막 ON 배율을 따로 기억한다. 성공한 입력만 commit하며 장면 종료 때 지운다.
	auto contributionLastOn = m_DirectContributionLastOn;
	const auto editContribution = [&](const char* label, ExperimentField field)
	{
		const size_t index = static_cast<size_t>(field);
		bool enabled = candidate.values[index] > 0.0;

		if (enabled)
		{
			contributionLastOn[index] = candidate.values[index];
		}

		ImGui::PushID(static_cast<int>(field));

		if (ImGui::Checkbox(label, &enabled))
		{
			candidate.values[index] =
				enabled ? (contributionLastOn[index] > 0.0 ? contributionLastOn[index] : 1.0) : 0.0;
			editedFields |= RenderingExperimentBit(field);
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(!enabled);
		editNumber("배율##Contribution", field);
		ImGui::EndDisabled();

		if (candidate.values[index] > 0.0)
		{
			contributionLastOn[index] = candidate.values[index];
		}

		ImGui::PopID();
	};

	ImGui::BeginDisabled(anotherPreview || m_bCapturing);
	// CRenderingBenchmark::Render_DirectControls의 features 표에서 한 행을 구성한다. label, field를 같은 행에서 읽는다.
	struct FEATURE_ENTRY final
	{
		const char* label;
		ExperimentField field;
	};
	static constexpr array<FEATURE_ENTRY, 12> features{
		{{"FXAA", ExperimentField::FXAA_ENABLED},
		 {"SSAO", ExperimentField::SSAO_ENABLED},
		 {"Bloom", ExperimentField::BLOOM_ENABLED},
		 {"그림자", ExperimentField::SHADOW_ENABLED},
		 {"안개", ExperimentField::FOG_ENABLED},
		 {"LUT 색 보정", ExperimentField::LUT_ENABLED},
		 {"SSGI", ExperimentField::SSGI_ENABLED},
		 {"SSR", ExperimentField::SSR_ENABLED},
		 {"피사계 심도", ExperimentField::DOF_ENABLED},
		 {"카메라 모션 블러", ExperimentField::CAMERA_MOTION_BLUR_ENABLED},
		 {"원본 재질", ExperimentField::SOURCE_MATERIALS},
		 {"원본 톤 매핑", ExperimentField::SOURCE_POST_PROCESS}}};

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("DirectRenderingFeatures", 3, ImGuiTableFlags_SizingStretchSame))
	{
		for (const auto& feature : features)
		{
			ImGui::TableNextColumn();
			editToggle(feature.label, feature.field);
		}

		ImGui::EndTable();
	}

	ImGui::EndDisabled();

	ImGui::BeginDisabled(anotherPreview || m_bCapturing);

	if (ImGui::CollapsingHeader("조명 · PBR · IBL 비교", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::BeginDisabled(candidate.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] == 0.0);
		editContribution("MapPBR 직접 확산광", ExperimentField::PBR_DIFFUSE);
		editContribution("MapPBR 직접 반사광", ExperimentField::PBR_SPECULAR);
		editContribution("지원 Map pre-baked RNM", ExperimentField::MAP_RNM_STRENGTH);
		editContribution("MapPBR 간접 확산광 합계", ExperimentField::PBR_BAKED);
		editContribution("MapPBR IBL 환경 반사", ExperimentField::PBR_ENVIRONMENT);
		editToggle("MapPBR 원본 간접광 경로", ExperimentField::SOURCE_PBR_INDIRECT);

		const bool nativeIndirect = candidate.values[static_cast<size_t>(ExperimentField::SOURCE_PBR_INDIRECT)] != 0.0;
		ImGui::BeginDisabled(!nativeIndirect);
		editContribution("MapPBR SH 보정 혼합", ExperimentField::PBR_SH_BLEND);
		editContribution("MapPBR hemisphere · ambient", ExperimentField::PBR_HEMISPHERE_STRENGTH);
		ImGui::EndDisabled();
		editContribution("MapPBR BRDF 보정 혼합", ExperimentField::PBR_BRDF_BLEND);
		ImGui::BeginDisabled(nativeIndirect);
		editContribution("Project cube diffuse (SH)", ExperimentField::PBR_CUBE);
		ImGui::EndDisabled();
		ImGui::TextWrapped(
			"RNM은 지원 Map BG/PBR/foliage의 구운 광량입니다. SH 0은 중립 색, BRDF 0은 F0 응답입니다. 원본 간접광 OFF는 이전 식으로 돌아가며 조명을 모두 끄지 않습니다.");
		ImGui::TextWrapped(
			"PBR/IBL 배율은 지원 MapPBR 표면에 적용됩니다. 캐릭터 native 재질과 모든 조명을 한 번에 끄는 전역 PBR 스위치는 아닙니다. RNM과 환경 반사가 곱으로 연결된 재질에서는 RNM 0이 반사에도 영향을 줍니다.");
		ImGui::EndDisabled();
	}

	if (ImGui::CollapsingHeader("노멀 · mip · 가장자리"))
	{
		ImGui::BeginDisabled(candidate.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] == 0.0);
		editContribution("MapPBR normal map 강도", ExperimentField::NORMAL_STRENGTH);
		editContribution("캐릭터 native normal 강도", ExperimentField::SOURCE_NORMAL_STRENGTH);
		editNumber("MapPBR 거칠기 보정", ExperimentField::ROUGHNESS_OFFSET);
		ImGui::EndDisabled();
		editNumber("표면 텍스처 최소 mip", ExperimentField::TEXTURE_MIN_MIP);
		ImGui::TextWrapped(
			"MapPBR normal 0은 평평한 법선입니다. 캐릭터 normal은 지원 native 재질의 normal/skin/detail/overlay 강도를 조절하며 같은 ABI를 쓰는 일부 맵에도 적용됩니다. 요철 조명과 방향광 그림자·SSAO는 별개입니다. 최소 mip은 맵·캐릭터 표면 텍스처를 조절하며 BRDF lookup·lightmap은 유지합니다. 캐릭터 가장자리는 FXAA에서 비교하며 별도 외곽선 생성 효과는 제공하지 않습니다.");
	}

	if (ImGui::CollapsingHeader("FXAA##DirectDetail"))
	{
		editNumber("서브픽셀 혼합", ExperimentField::FXAA_BLEND);
		ImGui::TextDisabled("혼합 0은 FXAA 출력을 우회합니다. 가장자리 비교는 같은 카메라에서 확인하세요.");
		editNumber("에지 임계값", ExperimentField::FXAA_EDGE);
		editNumber("최소 에지 임계값", ExperimentField::FXAA_EDGE_MIN);
	}

	if (ImGui::CollapsingHeader("SSAO##DirectDetail"))
	{
		editNumber("반경 (m)", ExperimentField::SSAO_RADIUS);
		editNumber("Bias (m)", ExperimentField::SSAO_BIAS);
		editNumber("강도", ExperimentField::SSAO_INTENSITY);
		editNumber("Power", ExperimentField::SSAO_POWER);
		editNumber("거리 감쇠 (m)", ExperimentField::SSAO_FADE);
		editNumber("샘플 수", ExperimentField::SSAO_SAMPLES);
		editToggle("Horizon AO", ExperimentField::HORIZON_AO_ENABLED);
	}

	if (ImGui::CollapsingHeader("Bloom##DirectDetail"))
	{
		editNumber("Threshold", ExperimentField::BLOOM_THRESHOLD);
		editNumber("Soft knee", ExperimentField::BLOOM_KNEE);
		editNumber("밝기", ExperimentField::BLOOM_INTENSITY);
		editNumber("퍼짐", ExperimentField::BLOOM_SCATTER);
	}

	if (ImGui::CollapsingHeader("색 · 노출 · 톤"))
	{
		editNumber("노출", ExperimentField::EXPOSURE);
		editNumber("감마", ExperimentField::GAMMA);

		const bool sourceTone = candidate.values[static_cast<size_t>(ExperimentField::SOURCE_POST_PROCESS)] != 0.0;
		ImGui::BeginDisabled(sourceTone);
		editNumber("채도 감소", ExperimentField::DESATURATION);
		ImGui::EndDisabled();
		ImGui::BeginDisabled(!sourceTone);
		editNumber("Tone scale", ExperimentField::SOURCE_TONE_SCALE);
		editNumber("Tone range", ExperimentField::SOURCE_TONE_RANGE);
		editNumber("Tone toe", ExperimentField::SOURCE_TONE_TOE);
		ImGui::EndDisabled();
		ImGui::TextDisabled(
			sourceTone ? "원본 톤 적용 중: 채도 감소 입력은 기본 톤 전용입니다."
					   : "기본 Hable 톤 적용 중: Tone scale/range/toe는 원본 톤 전용입니다.");
	}

	if (ImGui::CollapsingHeader("그림자 · 안개"))
	{
		//Shadow OFF는 renderer가 strength를 정규화하므로 OFF 중 수치만 변경하지 않는다.
		ImGui::BeginDisabled(candidate.values[static_cast<size_t>(ExperimentField::SHADOW_ENABLED)] == 0.0);
		editNumber("그림자 강도", ExperimentField::SHADOW_STRENGTH);
		ImGui::EndDisabled();
		editNumber("PCF 반경", ExperimentField::PCF_RADIUS);
		editNumber("안개 밀도", ExperimentField::FOG_DENSITY);
	}

	if (ImGui::CollapsingHeader("SSGI · SSR"))
	{
		ImGui::TextDisabled("화면 안에 있는 PBR 표면 정보를 사용합니다.");
		editNumber("SSGI 강도", ExperimentField::SSGI_STRENGTH);
		editNumber("SSGI 반경 (m)", ExperimentField::SSGI_RADIUS);
		editNumber("SSGI 샘플 수", ExperimentField::SSGI_SAMPLES);
		editToggle("SSGI 절반 해상도", ExperimentField::SSGI_HALF_RESOLUTION);
		editNumber("SSR 강도", ExperimentField::SSR_STRENGTH);
		editNumber("SSR 거리 (m)", ExperimentField::SSR_DISTANCE);
		editNumber("SSR hit 허용 두께 (m)", ExperimentField::SSR_THICKNESS);
		editNumber("SSR 탐색 수", ExperimentField::SSR_STEPS);
		editToggle("SSR 교차 세부 탐색", ExperimentField::SSR_REFINEMENT_ENABLED);
		editToggle("SSR 거칠기 필터", ExperimentField::SSR_ROUGHNESS_FILTER_ENABLED);
	}

	if (ImGui::CollapsingHeader("피사계 심도 · 카메라 모션 블러"))
	{
		editNumber("초점 거리 (m)", ExperimentField::DOF_FOCUS_DISTANCE);
		editNumber("초점 범위 (m)", ExperimentField::DOF_FOCUS_RANGE);
		editNumber("피사계 최대 흐림 (px)", ExperimentField::DOF_MAX_BLUR);
		editNumber("셔터 비율", ExperimentField::CAMERA_MOTION_BLUR_SHUTTER);
		editNumber("모션 최대 흐림 (px)", ExperimentField::CAMERA_MOTION_BLUR_MAX_PIXELS);
	}

	if (ImGui::CollapsingHeader("컬링 · 작업 재사용"))
	{
		editToggle("프러스텀 컬링", ExperimentField::OPT_FRUSTUM);
		editToggle("가림 컬링", ExperimentField::OPT_OCCLUSION);
		editToggle("거리 컬링", ExperimentField::OPT_DISTANCE);
		editToggle("메시 LOD", ExperimentField::OPT_MESH_LOD);
		editToggle("맵 인스턴싱", ExperimentField::OPT_MAP_INSTANCING);
		editToggle("동일 모델·재질 병합", ExperimentField::OPT_IDENTICAL_BATCH);
		editToggle("조명 bank 병합", ExperimentField::OPT_LIGHTING_BANK);
		editToggle("정적 그림자 캐시", ExperimentField::OPT_SHADOW_CACHE);
		editToggle("NPC pose 재사용", ExperimentField::OPT_NPC_POSE_REUSE);
		editToggle("파티클 root 재사용", ExperimentField::OPT_PARTICLE_ROOT_CACHE);
		editToggle("맵 worker", ExperimentField::OPT_MAP_WORKERS);
		editToggle("파티클 worker", ExperimentField::OPT_PARTICLE_WORKERS);
	}

	ImGui::EndDisabled();

	if (editedFields)
	{
		if (Apply_DirectSettings(profiles, candidate, editedFields))
		{
			m_DirectContributionLastOn = contributionLastOn;
		}
	}

	if (!m_strDirectStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strDirectStatus.c_str());
	}
}

//선택은 안정 tag만 보관한다. snapshot의 COM 참조는 ImGui draw가 끝날 때까지 유지하며,
//다음 UI 프레임에 재조회하여 resize나 renderer 자원 교체를 반영한다. GPU readback은 없다.
void CRenderingBenchmark::Render_RenderTargetWindow()
{
	if (!m_bDirectTargetsVisible)
	{
		m_DirectTargetViews.clear();
		return;
	}

	// 별도 OS 창은 게임 캡처에 포함되지 않고 비차단 Present가 밀릴 수 있다.
	// 촬영용 뷰어는 게임 viewport 우측에 고정하며, 이전 외부 창의 크기도 현재 게임 영역으로 제한한다.
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	const ImVec2 available((std::max)(1.f, viewport->WorkSize.x - 32.f), (std::max)(1.f, viewport->WorkSize.y - 32.f));
	ImGui::SetNextWindowViewport(viewport->ID);
	ImGui::SetNextWindowPos(
		ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 16.f, viewport->WorkPos.y + 16.f),
		ImGuiCond_Always,
		ImVec2(1.f, 0.f));
	ImGui::SetNextWindowSizeConstraints(
		ImVec2((std::min)(320.f, available.x), (std::min)(240.f, available.y)),
		available);
	ImGui::SetNextWindowSize(
		ImVec2((std::min)(900.f, available.x * .55f), (std::min)(680.f, available.y)),
		ImGuiCond_FirstUseEver);

	// 열람 중 navigation focus만으로 스킬 키를 점유하지 않는다. 실제 slider/text 편집의 ActiveId 보호는 유지된다.
	constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav |
									   ImGuiWindowFlags_NoFocusOnAppearing;

	if (!ImGui::Begin("Render Targets", &m_bDirectTargetsVisible, flags))
	{
		m_DirectTargetViews.clear();
		ImGui::End();
		return;
	}

	Engine::CGameInstance::Get().Snapshot_RenderTargetViews(m_DirectTargetViews);

	const auto sceneViewport = Engine::CGameInstance::Get().Get_ViewportSize();
	ImGui::TextDisabled(
		"현재 viewport %.0f × %.0f · %zu개",
		sceneViewport.x,
		sceneViewport.y,
		m_DirectTargetViews.size());
	ImGui::TextDisabled("RGB 원본 채널 · HDR 표시 범위 0~1");
	ImGui::TextWrapped("SSAO·Bloom 필터는 가로·세로 1/2, 그림자는 고정 크기. 표시 크기는 GPU 할당 크기입니다.");
	ImGui::TextWrapped("사용하지 않는 타겟은 이전 할당 크기를 유지할 수 있습니다. 미갱신 이미지는 표시하지 않습니다.");

	if (m_DirectTargetViews.empty())
	{
		ImGui::TextWrapped("현재 장면에서 조회할 렌더 타겟이 없습니다.");
		ImGui::End();
		return;
	}

	// 판단 1. 중간 target의 alpha는 색상 불투명도와 다를 수 있다. 이 이미지 명령에만 opaque blend를
	//설정하고 바로 backend 상태를 복원하여 alpha=0인 HDR/normal의 RGB도 보여 준다.
	if (!m_pDirectTargetBlend)
	{
		const auto available = std::find_if(
			m_DirectTargetViews.begin(),
			m_DirectTargetViews.end(),
			[](const Engine::RENDER_TARGET_VIEW& target)
			{
				return target.pSRV != nullptr;
			});

		// 판단 1-1. available가 m_DirectTargetViews의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (available != m_DirectTargetViews.end())
		{
			Microsoft::WRL::ComPtr<ID3D11Device> device;
			available->pSRV->GetDevice(device.GetAddressOf());
			D3D11_BLEND_DESC desc{};
			desc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

			if (FAILED(device->CreateBlendState(&desc, m_pDirectTargetBlend.GetAddressOf())))
			{
				ImGui::TextWrapped("렌더 타겟 RGB 표시 상태를 준비하지 못했습니다.");
			}
		}
	}

	const auto labelFor = [](const wstring& tag)
	{
		const int bytes =
			WideCharToMultiByte(CP_UTF8, 0, tag.data(), static_cast<int>(tag.size()), nullptr, 0, nullptr, nullptr);
		string label(static_cast<size_t>(std::max(0, bytes)), '\0');

		if (bytes > 0)
		{
			WideCharToMultiByte(
				CP_UTF8,
				0,
				tag.data(),
				static_cast<int>(tag.size()),
				label.data(),
				bytes,
				nullptr,
				nullptr);
		}

		return label;
	};

	// 완료된 렌더 기록만 표시하며 옵션의 ON/OFF로 texture 갱신을 추정하지 않는다.
	const auto contentStateLabel = [](const Engine::RENDER_TARGET_VIEW& target)
	{
		if (!target.pSRV)
		{
			return "미리보기 미지원";
		}

		switch (target.ContentState)
		{
		case Engine::RENDER_TARGET_CONTENT_STATE::CURRENT_FRAME:
			return "이번 프레임 갱신";
		case Engine::RENDER_TARGET_CONTENT_STATE::VALID_CACHE:
			return "유효한 캐시";
		default:
			return "이번 프레임 미갱신";
		}
	};
	const auto imageFor = [this](const Engine::RENDER_TARGET_VIEW& target, float maximumWidth, float maximumHeight)
	{
		if (!target.pSRV || !m_pDirectTargetBlend || target.Width == 0u || target.Height == 0u)
		{
			ImGui::TextDisabled("읽을 수 있는 texture view 없음");
			return;
		}

		if (target.ContentState == Engine::RENDER_TARGET_CONTENT_STATE::NOT_UPDATED)
		{
			ImGui::TextWrapped("이번 프레임 미갱신 · 이전 이미지는 표시하지 않음");
			return;
		}

		const float aspect = static_cast<float>(target.Height) / static_cast<float>(target.Width);
		const float width = std::min(maximumWidth, maximumHeight / aspect);
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddCallback(
			[](const ImDrawList*, const ImDrawCmd* command)
			{
				auto* blend = static_cast<ID3D11BlendState*>(command->UserCallbackData);
				Microsoft::WRL::ComPtr<ID3D11Device> device;
				Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
				blend->GetDevice(device.GetAddressOf());
				device->GetImmediateContext(context.GetAddressOf());
				context->OMSetBlendState(blend, nullptr, 0xffffffffu);
			},
			m_pDirectTargetBlend.Get());
		ImGui::Image(ImTextureRef(reinterpret_cast<ImTextureID>(target.pSRV.Get())), ImVec2(width, width * aspect));

		const bool clicked = ImGui::IsItemClicked();
		drawList->AddCallback(ImDrawCallback_ResetRenderState, nullptr);

		if (clicked)
		{
			m_strDirectTargetTag = target.Tag;
		}
	};

	ImGui::SetNextItemWidth(140.f);
	ImGui::SliderInt("그리드 열", &m_iDirectTargetColumns, 1, 5);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(160.f);
	ImGui::SliderFloat("썸네일 높이", &m_fDirectTargetHeight, 80.f, 360.f, "%.0f px");

	// 자식 창은 NoNav를 상속하지 않으므로 이미지 클릭 뒤에도 같은 입력 계약을 명시한다.
	if (ImGui::BeginChild(
			"DirectRenderTargetImages",
			ImVec2(0.f, 0.f),
			ImGuiChildFlags_Borders,
			ImGuiWindowFlags_NoNav))
	{
		const auto selected = std::find_if(
			m_DirectTargetViews.begin(),
			m_DirectTargetViews.end(),
			[this](const Engine::RENDER_TARGET_VIEW& target)
			{
				return target.Tag == m_strDirectTargetTag;
			});

		// 판단 2. selected가 m_DirectTargetViews의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (selected != m_DirectTargetViews.end())
		{
			const string label = labelFor(selected->Tag);
			ImGui::Text(
				"%s · %u × %u · DXGI %u",
				label.c_str(),
				selected->Width,
				selected->Height,
				static_cast<unsigned>(selected->Format));
			ImGui::SameLine();

			// 판단 2-1. ‘그리드로’에 선택 입력이 들어온 프레임에만 m_strDirectTargetTag의 내용을 비운다.
			if (ImGui::SmallButton("그리드로"))
			{
				m_strDirectTargetTag.clear();
			}

			ImGui::TextDisabled("%s", contentStateLabel(*selected));
			ImGui::TextWrapped("%s", selected->Description.c_str());
			imageFor(
				*selected,
				std::max(1.f, ImGui::GetContentRegionAvail().x),
				std::max(1.f, ImGui::GetContentRegionAvail().y));
		}

		// 판단 3. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (selected == m_DirectTargetViews.end() &&
			ImGui::BeginTable("DirectRenderTargetGrid", m_iDirectTargetColumns, ImGuiTableFlags_SizingStretchSame))
		{
			for (size_t index = 0; index < m_DirectTargetViews.size(); ++index)
			{
				const auto& target = m_DirectTargetViews[index];
				const string label = labelFor(target.Tag);
				ImGui::TableNextColumn();
				ImGui::PushID(static_cast<int>(index));

				if (ImGui::Selectable(label.c_str(), target.Tag == m_strDirectTargetTag))
				{
					m_strDirectTargetTag = target.Tag;
				}

				// 판단 3-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s\n%s", target.Category.c_str(), target.Description.c_str());
				}

				ImGui::TextDisabled(
					"%u × %u · DXGI %u",
					target.Width,
					target.Height,
					static_cast<unsigned>(target.Format));
				ImGui::TextDisabled("%s", contentStateLabel(target));
				imageFor(target, std::max(1.f, ImGui::GetContentRegionAvail().x), m_fDirectTargetHeight);
				ImGui::PopID();
			}

			ImGui::EndTable();
		}
	}

	ImGui::EndChild();
	ImGui::End();
}

void CRenderingBenchmark::Render_PresentationSection(CRenderingProfileService& profiles)
{
	// 판단 1. 장면 전체의 before 비교와 성분별 비교는 같은 진입 설정을 보존한다.
	// 프로필 전환 프레임에는 단계 후보를 만들지 않고 환경 갱신 뒤 다시 그린다.
	if (Render_RestorationSection(profiles, true))
	{
		return;
	}

	if (!m_strRestorationLastProfileId.empty())
	{
		ImGui::TextDisabled("현재 화면으로 돌아오면 단계 비교를 시작합니다.");
		ImGui::TextWrapped("%s", m_strStatus.c_str());
		return;
	}

	if (m_bCapturing)
	{
		ImGui::TextUnformatted("측정 중");

		// 판단 2. ‘측정 중지’에 선택 입력이 들어온 프레임에만 Cancel_Capture을 호출한다.
		if (ImGui::Button("측정 중지"))
		{
			Cancel_Capture("Capture cancelled; completed runs preserved.");
		}
	}

	const int stage = m_bExperimentActive ? m_iPresentationStage : -1;
	ImGui::BeginDisabled(m_bCapturing);
	ImGui::BeginDisabled(stage <= 0);

	if (ImGui::Button("이전"))
	{
		Prepare_PresentationPair(stage - 1, profiles);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(stage >= static_cast<int>(std::size(PresentationStages)) - 1);

	if (ImGui::Button(stage < 0 ? "단계 비교 시작" : "다음"))
	{
		Prepare_PresentationPair(stage + 1, profiles);
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();

	const auto original =
		m_bExperimentActive ? m_ExperimentOriginal : CRenderingProfileService::Read_ExperimentValues();

	// 행에는 이름과 두 버튼만 배치해 좁은 도킹 창에서도 본문이 세로로 늘어나지 않게 한다.
	const auto renderStages = [&](int first, int last, const char* id)
	{
		if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
		{
			return;
		}

		ImGui::TableSetupColumn("단계", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("비교", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() * 3.2f);

		for (int i = first; i < last; ++i)
		{
			ImGui::PushID(i);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);

			const bool active = m_bExperimentActive && m_iPresentationStage == i;
			ImGui::BeginDisabled(m_bCapturing);

			if (ImGui::Selectable(PresentationStages[i].Name, active))
			{
				Prepare_PresentationPair(i, profiles);
			}

			ImGui::EndDisabled();

			if (ImGui::BeginItemTooltip())
			{
				ImGui::PushTextWrapPos(ImGui::GetFontSize() * 25.f);
				ImGui::TextUnformatted(PresentationStages[i].Description);

				if (i && BuildPresentationStage(original, i - 1).values == BuildPresentationStage(original, i).values)
				{
					ImGui::TextUnformatted("설정 차이 없음: 시작 때 OFF 또는 동일 값.");
				}

				ImGui::PopTextWrapPos();
				ImGui::EndTooltip();
			}

			ImGui::TableSetColumnIndex(1);
			ImGui::BeginDisabled(m_bCapturing);

			if (ImGui::Button(active && !m_bVariantB ? "A*###Before" : "A###Before"))
			{
				if (Prepare_PresentationPair(i, profiles))
				{
					Apply_ExperimentVariant(false);
				}
			}

			ImGui::SameLine();

			if (ImGui::Button(active && m_bVariantB ? "B*###After" : "B###After"))
			{
				Prepare_PresentationPair(i, profiles);
			}

			ImGui::EndDisabled();
			ImGui::PopID();
		}

		ImGui::EndTable();
	};

	ImGui::SeparatorText("재질 · 빛");
	renderStages(0, 6, "RestorationCore");

	if (ImGui::CollapsingHeader("후처리"))
	{
		renderStages(6, 12, "RestorationPost");
	}

	if (ImGui::CollapsingHeader("추가 실험"))
	{
		renderStages(12, 14, "RestorationExtras");
	}

	if (m_strStatus != "Select a stage or technique to begin a temporary comparison.")
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}

	if (ImGui::CollapsingHeader("측정"))
	{
		ImGui::BeginDisabled(m_bCapturing);
		ImGui::SliderInt("표본 프레임", &m_iFrameInput, 10, 900);
		int warm = static_cast<int>(m_iWarmupInput);

		if (ImGui::SliderInt("준비 프레임", &warm, 0, 120))
		{
			m_iWarmupInput = static_cast<uint32_t>(warm);
		}

		ImGui::BeginDisabled(!m_bExperimentActive || m_iPresentationStage < 0);

		if (ImGui::Button("선택 단계 측정"))
		{
			Start_ComparisonMeasurement(Engine::CGameInstance::Get().Get_Profiler());
		}

		ImGui::EndDisabled();
		ImGui::EndDisabled();

		if (m_bExperimentActive && m_iPresentationStage >= 0)
		{
			Render_ComparisonCost(("restoration.stage." + std::to_string(m_iPresentationStage + 1)).c_str());
		}
	}
}

void CRenderingBenchmark::Render_QuickComparison(CRenderingProfileService& profiles)
{
	const auto original =
		m_bExperimentActive ? m_ExperimentOriginal : CRenderingProfileService::Read_ExperimentValues();
	auto& game = Engine::CGameInstance::Get();

	if (m_bCapturing)
	{
		ImGui::TextUnformatted(m_bWarmup ? "측정 준비 중" : "측정 중");

		// 판단 1. ‘측정 중지’에 선택 입력이 들어온 프레임에만 Cancel_Capture을 호출한다.
		if (ImGui::Button("측정 중지"))
		{
			Cancel_Capture("Capture cancelled; completed runs preserved.");
		}
	}

	const auto renderRows = [&](int group, bool detail, bool qualitySuiteBase)
	{
		auto base = original;
		string baseStatus;
		const bool baseReady = !qualitySuiteBase || BuildQualitySuiteCandidate(original, base, baseStatus);

		if (!ImGui::BeginTable(
				detail ? "TechniqueDetails" : "TechniqueRows",
				2,
				ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
		{
			return;
		}

		ImGui::TableSetupColumn("기법", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("A / B", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() * 4.2f);

		for (int i = 0; i < static_cast<int>(std::size(QuickTechniques)); ++i)
		{
			const auto& technique = QuickTechniques[i];

			if (technique.Group != group || technique.Detail != detail)
			{
				continue;
			}

			const auto recipe = std::find_if(
				std::begin(ExperimentRecipes),
				std::end(ExperimentRecipes),
				[&](const auto& item)
				{
					return string_view(item.Id) == technique.Recipe;
				});

			if (recipe == std::end(ExperimentRecipes))
			{
				continue;
			}

			RENDERING_EXPERIMENT_VALUES rowBase, candidate;
			float low = 0, high = 0;
			string reason;
			const bool ready = baseReady && BuildTechniquePair(*recipe, base, rowBase, candidate, low, high, reason);

			if (!baseReady)
			{
				reason = baseStatus;
			}

			const string rowId = string(qualitySuiteBase ? "quality-base." : "original-base.") + technique.Recipe;
			const bool selectedRow = m_bExperimentActive && m_strPreparedComparisonRowId == rowId;

			// 같은 행의 A/B 재선택은 조절한 입력을 유지한다. 다른 행은 진입값으로 준비한다.
			const auto prepare = [&]()
			{
				if (m_bExperimentActive && m_strPreparedComparisonRowId == rowId &&
					SameComparisonValues(m_PreparedComparisonA, m_ExperimentA) &&
					SameComparisonValues(m_PreparedComparisonB, m_ExperimentB))
				{
					return true;
				}

				const int previous = m_iQuickTechnique;

				m_iQuickTechnique = i;

				if (Prepare_QuickComparison(profiles, qualitySuiteBase))
				{
					return true;
				}

				m_iQuickTechnique = previous;
				return false;
			};

			ImGui::PushID(i);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);

			const bool inputsOpen = ImGui::TreeNodeEx(
				"inputs",
				ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth |
					ImGuiTreeNodeFlags_FramePadding,
				"%s",
				technique.Name);

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::BeginTooltip();
				ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.f);
				ImGui::TextUnformatted(recipe->Name);

				if (ready || selectedRow)
				{
					const size_t field = static_cast<size_t>(recipe->Field);
					ImGui::Text(
						"A %.4g / B %.4g",
						selectedRow ? m_ExperimentA.values[field] : rowBase.values[field],
						selectedRow ? m_ExperimentB.values[field] : candidate.values[field]);

					if (recipe->RequiredEnabled != NoGate &&
						base.values[static_cast<size_t>(recipe->RequiredEnabled)] == 0)
					{
						ImGui::TextUnformatted("필요 패스: A / B 모두 ON");
					}

					if (recipe->Field == ExperimentField::CAMERA_MOTION_BLUR_ENABLED ||
						recipe->RequiredEnabled == ExperimentField::CAMERA_MOTION_BLUR_ENABLED)
					{
						ImGui::TextUnformatted("카메라 이동 시 · 오브젝트 속도 제외");
					}
				}
				else
				{
					ImGui::TextWrapped("%s", reason.c_str());
				}

				ImGui::PopTextWrapPos();
				ImGui::EndTooltip();
			}

			ImGui::TableSetColumnIndex(1);
			ImGui::BeginDisabled(m_bCapturing || m_bSequence || m_bSweep || (!ready && !selectedRow));

			if (ImGui::Button("A"))
			{
				if (prepare())
				{
					Apply_ExperimentVariant(false);
				}
			}

			ImGui::SameLine();

			if (ImGui::Button("B"))
			{
				if (prepare())
				{
					Apply_ExperimentVariant(true);
				}
			}

			ImGui::EndDisabled();

			if (m_bExperimentActive && m_strPreparedComparisonRowId == rowId)
			{
				ImGui::SameLine();
				ImGui::TextDisabled("%s", m_bVariantB ? "B" : "A");
			}

			if (inputsOpen)
			{
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::Indent();
				Render_QuickTechniqueInputs(i, qualitySuiteBase, profiles);
				ImGui::Unindent();
			}

			ImGui::PopID();
		}

		ImGui::EndTable();
	};

	for (int group = 0; group < static_cast<int>(std::size(TechniqueGroups)); ++group)
	{
		ImGui::PushID(group);

		if (ImGui::CollapsingHeader(TechniqueGroups[group], group == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0))
		{
			renderRows(group, false, false);

			const bool hasDetails = std::any_of(
				std::begin(QuickTechniques),
				std::end(QuickTechniques),
				[&](const auto& row)
				{
					return row.Group == group && row.Detail;
				});

			if (hasDetails && ImGui::TreeNode("세부 비교"))
			{
				renderRows(group, true, false);
				ImGui::TreePop();
			}
		}

		ImGui::PopID();
	}

	if (ImGui::CollapsingHeader("품질 묶음"))
	{
		RENDERING_EXPERIMENT_VALUES suite;
		string suiteStatus;
		const bool suiteReady = BuildQualitySuiteCandidate(original, suite, suiteStatus);
		ImGui::TextUnformatted("mip0 · Horizon AO · PCF25 · SSGI · SSR");

		if (!suiteReady)
		{
			ImGui::TextWrapped("%s", suiteStatus.c_str());
		}

		ImGui::BeginDisabled(m_bCapturing || !suiteReady);

		if (ImGui::Button("시작 A##qualitySuite"))
		{
			if (Prepare_QualitySuiteComparison(profiles))
			{
				Apply_ExperimentVariant(false);
			}
		}

		ImGui::SameLine();

		if (ImGui::Button("품질 확장 B##qualitySuite"))
		{
			Prepare_QualitySuiteComparison(profiles);
		}

		ImGui::EndDisabled();
		ImGui::BeginDisabled(m_bCapturing);
		ImGui::Checkbox("아래 A에 품질 확장 적용", &m_bQuickQualitySuiteBase);
		ImGui::EndDisabled();
		{
			// 판단 3. 자체 품질 실험입니다. mip0, Horizon AO 12방향, PCF25, SSGI16 전체 해상도, SSR64 교차 보정과 roughness 필터를 함께 비교합니다. 노출·감마·FXAA·Bloom은 유지합니다.
			// SSGI/SSR은 MapPBR·FINAL의 RNM/IBL 위에 가산합니다. Horizon AO는 기존 SSAO 수신면, PCF는 켜진 그림자에 적용됩니다. 시간 누적·Lumen·GTAO·경로 추적은 포함하지 않습니다.
			if (suiteReady)
			{
				ImGui::Text(
					"AO %.3g / SSGI %.3g / SSR %.3g",
					suite.values[static_cast<size_t>(ExperimentField::SSAO_INTENSITY)],
					suite.values[static_cast<size_t>(ExperimentField::SSGI_STRENGTH)],
					suite.values[static_cast<size_t>(ExperimentField::SSR_STRENGTH)]);
			}
			// 체크는 다음 비교의 기준만 고르며 렌더러를 즉시 변경하지 않는다.
		}

		if (m_bQuickQualitySuiteBase)
		{
			for (int group = 1; group <= 3; ++group)
			{
				ImGui::PushID(group + 100);

				if (ImGui::TreeNode(TechniqueGroups[group]))
				{
					renderRows(group, false, true);
					renderRows(group, true, true);
					ImGui::TreePop();
				}

				ImGui::PopID();
			}
		}
	}

	// 판단 4. 이미 준비된 행만 측정해 A/B 기준과 실패 보존을 기존 계측 경로에 맡긴다.
	if (ImGui::CollapsingHeader("측정"))
	{
		const string_view row = m_strPreparedComparisonRowId;
		const bool suiteSelected = row == QualitySuiteRowId;
		const bool selected = m_bExperimentActive &&
							  (suiteSelected || row.starts_with("original-base.") || row.starts_with("quality-base."));

		ImGui::TextUnformatted(
			selected ? (suiteSelected ? "품질 확장" : QuickTechniques[m_iQuickTechnique].Name)
					 : "먼저 A/B를 선택하세요.");
		ImGui::BeginDisabled(!selected || m_bCapturing);

		// 판단 4-1. ‘선택 항목 측정’에 선택 입력이 들어온 프레임에만 Start_ComparisonMeasurement을 호출한다.
		if (ImGui::Button("선택 항목 측정"))
		{
			Start_ComparisonMeasurement(game.Get_Profiler());
		}

		ImGui::EndDisabled();

		if (selected)
		{
			Render_ComparisonCost(m_strPreparedComparisonRowId.c_str());
		}
	}

	if (ImGui::CollapsingHeader("지원 범위"))
	{
		ImGui::TextUnformatted("SSGI · SSR: MapPBR / 화면 공간");
		ImGui::TextUnformatted("모션 블러: 카메라 이동");
		ImGui::TextDisabled("미지원: DXR · RTGI · TAA · 오브젝트 모션 블러");
	}

	if (ImGui::CollapsingHeader("연결 입력"))
	{
		const auto quality = game.Get_RenderQualitySettings();
		const auto environment = game.Get_RenderEnvironment();
		const auto* profile = profiles.Get_ActiveProfile();
		ImGui::TextWrapped(
			"Profile: %s | region: %s",
			profiles.Get_ActiveProfileId().c_str(),
			profiles.Get_AppliedEnvironmentRegionId().empty() ? "scene"
															  : profiles.Get_AppliedEnvironmentRegionId().c_str());
		ImGui::Text(
			"재질 %s / SH·BRDF %s / Tone %s",
			game.Get_MaterialRenderSettings().bUseSourceMaterials ? "ON" : "OFF",
			environment.bUseSourcePBRIndirect ? "ON" : "OFF",
			quality.SourcePostProcess.bEnabled ? "ON" : "OFF");
		ImGui::TextWrapped(
			"Cube: %s | SRV %s",
			profile && !profile->strEnvironmentCubeAssetId.empty() ? profile->strEnvironmentCubeAssetId.c_str()
																   : "없음",
			environment.pCube ? "있음" : "없음");
		ImGui::Text(
			"Tone %.4g / %.4g / %.4g",
			quality.SourcePostProcess.fToneScale,
			quality.SourcePostProcess.fToneRange,
			quality.SourcePostProcess.fToneToe);

		for (const auto& layer : quality.SourcePostProcess.LutLayers)
		{
			ImGui::TextWrapped(
				"LUT %.4g: %s",
				layer.fWeight,
				layer.pLut ? layer.pLut->strAssetId.c_str() : "neutral lattice");
		}

		const auto bindings = CMapAssetRenderUtils::Get_RecentSurfaceBindings();
		ImGui::Text("최근 표면 %zu / 최대 32", bindings.size());

		for (const auto& bound : bindings)
		{
			ImGui::TextWrapped(
				"%s | %s | program %u / RNM %s / cube %s / SH %s",
				bound.assetId.c_str(),
				bound.materialName.c_str(),
				bound.activeProgram,
				bound.surface.hasBakedLighting ? "ON" : "OFF",
				bound.surface.hasEnvironmentCube ? "ON" : "OFF",
				bound.surface.hasSourceIndirect ? "ON" : "OFF");
		}

		ImGui::TextDisabled("입력 연결 정보이며 화면 일치 판정은 아닙니다.");
	}

	// 초기 안내와 정상 적용 설명만 생략하고 실제 거절·측정 실패 상태는 그대로 보여준다.
	const bool routine =
		m_strStatus == "Select a stage or technique to begin a temporary comparison." ||
		m_strStatus == "기법 A/B 준비 완료." ||
		m_strStatus ==
			"A는 품질 확장 후보, B는 그 안의 한 기법만 바꾼 설정입니다. 종료하면 시작 화면으로 복원합니다." ||
		m_strStatus ==
			"A는 시작 화면, B는 DX11 품질 확장 후보입니다. 여러 기법의 합성 비교이며 측정된 우수성이나 UE5 전체 구현을 뜻하지 않습니다.";

	if (!m_strStatus.empty() && !routine)
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}
}

// Workbench가 호출하는 읽기 전용 목록이다. 선택 ID만 보관하고 profile 적용·저장 함수는 호출하지 않는다.
void CRenderingBenchmark::Render_ProfileBrowser(CRenderingProfileService& profiles)
{
	// CRenderingBenchmark::Render_ProfileBrowser의 groups 표에서 한 행을 구성한다. prefix, name를 같은 행에서 읽는다.
	struct GROUP
	{
		const char* prefix;
		const char* name;
	};
	static constexpr GROUP groups[] = {
		{"scene.lobby.", "로비"},
		{"scene.character-select.", "캐릭터 선택"},
		{"scene.bern.", "베른"},
		{"scene.valtan.", "발탄"},
		{"scene.koukusaydon.", "쿠크세이튼"},
		{"scene.development.", "수련장"},
		{"scene.maharaka.", "마하라카"},
		{"scene.colosseum.", "콜로세움"},
		{"scene.loading.", "로딩"},
		{"", "기타"}};
	const auto groupIndex = [](const string& id)
	{
		for (size_t i = 0; i + 1 < std::size(groups); ++i)
		{
			if (string_view(id).starts_with(groups[i].prefix))
			{
				return i;
			}
		}

		return std::size(groups) - 1;
	};
	const auto sceneName = [&](const string& id)
	{
		const size_t group = groupIndex(id);
		string name = id.substr(std::char_traits<char>::length(groups[group].prefix));

		if (name.ends_with(".v1"))
		{
			name.resize(name.size() - 3);
		}

		if (name == "before-restoration")
		{
			return string("복원 전");
		}

		if (name == "source-rendering")
		{
			return string(group == 4 ? "원본 · Mario 1~4" : "원본 복원");
		}

		if (name == "warm-high-key" || name == "neutral-day" || name == "cool-low-key" || name == "neutral" ||
			name == "source-day")
		{
			return string("기본");
		}

		if (name == "customizing-dark")
		{
			return string("생성 · showcase");
		}

		if (name == "g1.base")
		{
			return string("기본 · 진입");
		}

		if (name == "g1.book-open")
		{
			return string("1관문");
		}

		if (name == "g1.popup")
		{
			return string("팝업북");
		}

		if (name == "g1.spotlight-stage")
		{
			return string("스포트라이트");
		}

		if (name == "g3.dark")
		{
			return string("3관문");
		}

		if (name == "find-true-dark")
		{
			return string("찾기 암전");
		}

		if (name == "spider-blackout")
		{
			return string("연출 암전");
		}

		if (name == "compare.start")
		{
			return string("비교 · 입장");
		}

		if (name == "compare.gate1")
		{
			return string("비교 · 1관문");
		}

		if (name == "compare.gate2")
		{
			return string("비교 · 2관문");
		}

		if (name == "compare.gate3")
		{
			return string("비교 · 3관문");
		}

		if (name == "compare.card-maze")
		{
			return string("비교 · 카드미로");
		}

		return name;
	};
	const auto ids = profiles.Collect_ProfileIds();

	if (!profiles.Find_Profile(m_strBrowserProfileId))
	{
		m_strBrowserProfileId = profiles.Get_ActiveProfileId();

		if (!profiles.Find_Profile(m_strBrowserProfileId))
		{
			m_strBrowserProfileId = ids.empty() ? string{} : ids.front();
		}

		m_strBrowserRegionId.clear();
	}

	const ImVec2 available = ImGui::GetContentRegionAvail();
	const bool wide = available.x >= 650.f;

	if (!ImGui::BeginTable("RenderingProfileBrowser", wide ? 2 : 1, ImGuiTableFlags_Resizable))
	{
		return;
	}

	if (wide)
	{
		ImGui::TableSetupColumn("목록", ImGuiTableColumnFlags_WidthFixed, 240.f);
		ImGui::TableSetupColumn("수치", ImGuiTableColumnFlags_WidthStretch);
	}

	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);

	const float listHeight =
		wide ? (std::max)(180.f, available.y - 8.f) : (std::min)(200.f, (std::max)(120.f, available.y * .4f));

	if (ImGui::BeginChild("ProfileTree", ImVec2(0.f, listHeight), true))
	{
		for (size_t group = 0; group < std::size(groups); ++group)
		{
			if (std::none_of(
					ids.begin(),
					ids.end(),
					[&](const string& id)
					{
						return groupIndex(id) == group;
					}))
			{
				continue;
			}

			ImGui::SetNextItemOpen(groupIndex(m_strBrowserProfileId) == group, ImGuiCond_Once);

			if (!ImGui::TreeNode(groups[group].name))
			{
				continue;
			}

			for (const auto& id : ids)
			{
				if (groupIndex(id) != group)
				{
					continue;
				}

				const auto* profile = profiles.Find_Profile(id);

				// 판단 1. profile의 멤버 EnvironmentRegions에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (!profile)
				{
					continue;
				}

				const bool hasRegions = !profile->EnvironmentRegions.empty();
				ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;

				if (!hasRegions)
				{
					flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
				}

				if (m_strBrowserProfileId == id && m_strBrowserRegionId.empty())
				{
					flags |= ImGuiTreeNodeFlags_Selected;
				}

				if (hasRegions)
				{
					ImGui::SetNextItemOpen(m_strBrowserProfileId == id, ImGuiCond_Once);
				}

				const string label = sceneName(id) + (profiles.Get_ActiveProfileId() == id ? "  [적용]" : "");
				const bool open = ImGui::TreeNodeEx(id.c_str(), flags, "%s", label.c_str());

				if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
				{
					m_strBrowserProfileId = id;
					m_strBrowserRegionId.clear();
					m_iBrowserCategory = 0;
				}

				// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", id.c_str());
				}

				if (open && hasRegions)
				{
					for (const auto& region : profile->EnvironmentRegions)
					{
						const bool active = profiles.Get_AppliedEnvironmentRegionId() == id + ":" + region.strRegionId;
						const string regionLabel = region.strRegionId + (active ? "  [적용]" : "");
						ImGui::PushID(region.strRegionId.c_str());

						if (ImGui::Selectable(
								(regionLabel + "###Region").c_str(),
								m_strBrowserProfileId == id && m_strBrowserRegionId == region.strRegionId))
						{
							m_strBrowserProfileId = id;
							m_strBrowserRegionId = region.strRegionId;
							m_iBrowserCategory = 6;
						}

						ImGui::PopID();
					}

					ImGui::TreePop();
				}
			}

			ImGui::TreePop();
		}
	}

	ImGui::EndChild();

	if (wide)
	{
		ImGui::TableSetColumnIndex(1);
	}
	else
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
	}

	const float detailHeight = wide ? listHeight : (std::max)(160.f, available.y - listHeight - 12.f);

	if (ImGui::BeginChild("ProfileNumbers", ImVec2(0.f, detailHeight), true))
	{
		// Reload가 catalog를 바꿀 수 있으므로 선택 포인터는 매 프레임 stable ID에서 다시 찾는다.
		const auto* profile = profiles.Find_Profile(m_strBrowserProfileId);
		const SCENE_ENVIRONMENT_REGION* region = nullptr;

		if (profile && !m_strBrowserRegionId.empty())
		{
			const auto found = std::find_if(
				profile->EnvironmentRegions.begin(),
				profile->EnvironmentRegions.end(),
				[&](const auto& item)
				{
					return item.strRegionId == m_strBrowserRegionId;
				});

			if (found != profile->EnvironmentRegions.end())
			{
				region = &*found;
			}
			else
			{
				m_strBrowserRegionId.clear();
			}
		}

		if (profile)
		{
			ImGui::TextWrapped(
				"확인: %s",
				region ? region->strRegionId.c_str() : sceneName(profile->strProfileId).c_str());
			ImGui::SetNextItemWidth(-1.f);
			ImGui::Combo(
				"##ProfileNumericCategory",
				&m_iBrowserCategory,
				"품질\0조명\0그림자\0안개\0환경\0후처리\0영역\0현재 적용 품질\0전역 품질\0");

			// 판단 3. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
			if (ImGui::BeginTable("ProfileNumericValues", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
			{
				ImGui::TableSetupColumn("항목", ImGuiTableColumnFlags_WidthStretch, 1.f);
				ImGui::TableSetupColumn("값", ImGuiTableColumnFlags_WidthStretch, 1.25f);

				const auto key = [](const char* name)
				{
					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0);
					ImGui::TextUnformatted(name);
					ImGui::TableSetColumnIndex(1);
				};
				const auto number = [&](const char* name, double value)
				{
					key(name);
					ImGui::Text("%.6g", value);
				};
				const auto boolean = [&](const char* name, bool value)
				{
					key(name);
					ImGui::TextUnformatted(value ? "ON" : "OFF");
				};
				const auto text = [&](const char* name, const char* value)
				{
					key(name);
					ImGui::TextWrapped("%s", value);
				};
				const auto vector3 = [&](const char* name, const auto& value)
				{
					key(name);
					ImGui::TextWrapped("%.6g / %.6g / %.6g", double(value.x), double(value.y), double(value.z));
				};
				const auto vector4 = [&](const char* name, const auto& value)
				{
					key(name);
					ImGui::TextWrapped(
						"%.6g / %.6g / %.6g / %.6g",
						double(value.x),
						double(value.y),
						double(value.z),
						double(value.w));
				};
				const auto sourceTone = [&](const SOURCE_POST_PROCESS_SETTINGS& tone)
				{
					boolean("Source tone", tone.bEnabled);
					number("Tone scale", tone.fToneScale);
					number("Tone range", tone.fToneRange);
					number("Tone toe", tone.fToneToe);
					vector3("Highlights", tone.vHighlights);
					vector3("Midtones", tone.vMidtones);
					vector3("Shadows", tone.vShadows);
					vector3("Colorize", tone.vColorize);
					number("탈색", tone.fDesaturation);

					if (tone.LutLayers.empty())
					{
						text("LUT", "중립");
					}

					for (const auto& layer : tone.LutLayers)
					{
						text("LUT", layer.pLut ? layer.pLut->strAssetId.c_str() : "중립");
						number("LUT 비중", layer.fWeight);
					}
				};
				const auto qualityRows = [&](const RENDER_QUALITY_SETTINGS& q, bool runtime)
				{
					number("노출", q.fExposure);
					number("Gamma", q.fGamma);
					number("White point (Hable)", q.fWhitePoint);
					boolean("SSAO", q.bSSAOEnabled);
					number("SSAO 반경", q.fSSAORadius);
					number("SSAO bias", q.fSSAOBias);
					number("SSAO 강도", q.fSSAOIntensity);
					number("SSAO power", q.fSSAOPower);
					number("SSAO 거리", q.fSSAODistanceFade);
					boolean("Bloom", q.bBloomEnabled);
					number("Bloom threshold", q.fBloomThreshold);
					number("Bloom knee", q.fBloomSoftKnee);
					number("Bloom 강도", q.fBloomIntensity);
					number("Bloom scatter", q.fBloomScatter);
					vector4("Bloom tint", q.vBloomTint);
					boolean("FXAA", q.bFXAAEnabled);
					number("FXAA subpixel", q.fFXAASubpixel);
					number("FXAA edge", q.fFXAAEdgeThreshold);
					number("FXAA edge min", q.fFXAAEdgeThresholdMin);
					number("장면 탈색", q.fSceneDesaturation);

					if (runtime)
					{
						number("최소 mip", q.iTextureMinMip);
						number("SSAO 표본", q.iSSAOSampleCount);
						boolean("Horizon AO", q.bHorizonAOEnabled);
						boolean("SSGI", q.bSSGIEnabled);
						number("SSGI 강도", q.fSSGIStrength);
						number("SSGI 반경", q.fSSGIRadius);
						number("SSGI 표본", q.iSSGISampleCount);
						boolean("SSGI 절반 해상도", q.bSSGIHalfResolution);
						boolean("SSR", q.bSSREnabled);
						number("SSR 강도", q.fSSRStrength);
						number("SSR 거리", q.fSSRMaxDistance);
						number("SSR 두께", q.fSSRThickness);
						number("SSR steps", q.iSSRStepCount);
						boolean("SSR 교차 보정", q.bSSRRefinementEnabled);
						boolean("SSR 반사 필터", q.bSSRRoughnessFilterEnabled);
						number("색각 유형", q.iColorFilterType);
						number("색각 강도", q.fColorFilterStrength);
						sourceTone(q.SourcePostProcess);
					}
				};
				const RENDER_QUALITY_SETTINGS* ownQuality =
					region ? (region->bHasQualityOverride ? &region->QualityOverride : nullptr)
						   : (profile->bHasQualityOverride ? &profile->QualityOverride : nullptr);

				switch (m_iBrowserCategory)
				{
				case 0:
					text("값", region ? "지역 자체 품질" : "장면 자체 품질");
					if (ownQuality)
					{
						qualityRows(*ownQuality, false);
					}
					else
					{
						text("품질", "상속");
					}
					if (!region)
					{
						number("노출 배율", profile->fExposureMultiplier);
						number("Bloom 배율", profile->fBloomIntensityMultiplier);
						number("맵 광원 배율", profile->fMapLightIntensityMultiplier);
					}
					break;
				case 1:
					if (region)
					{
						vector4("방향광", region->vDirectionalColor);
						vector4("Ambient", region->vAmbientColor);

						if (region->bHasSpecularColor)
						{
							vector4("Specular", region->vSpecularColor);
						}
						else
						{
							text("Specular", "상속");
						}

						if (region->bHasSourceCharacterAmbient)
						{
							vector4("캐릭터 간접광", region->vSourceCharacterAmbient);
						}
						else
						{
							text("캐릭터 간접광", "상속");
						}

						if (region->bHasReceiver)
						{
							number("Receiver", static_cast<uint32_t>(region->eReceiver));
						}
						else
						{
							text("Receiver", "상속");
						}
					}
					else
					{
						number("광원 유형", static_cast<uint32_t>(profile->Light.eType));
						vector4("방향", profile->Light.vDirection);

						if (profile->Light.eType != Engine::LIGHT::DIRECTIONAL)
						{
							vector4("위치", profile->Light.vPosition);
							number("범위", profile->Light.fRange);
							number("감쇠 지수", profile->Light.fFalloffExponent);
						}

						// 판단 3-1. Engine::LIGHT::SPOT 상태에 들어온 경우의 동작은 number 호출로 처리한다.
						if (profile->Light.eType == Engine::LIGHT::SPOT)
						{
							number("Inner cos", profile->Light.fSpotInnerCos);
							number("Outer cos", profile->Light.fSpotOuterCos);
						}

						vector4("Diffuse", profile->Light.vDiffuse);
						vector4("Ambient", profile->Light.vAmbient);
						vector4("Specular", profile->Light.vSpecular);
						vector4("캐릭터 간접광", profile->Light.vSourceCharacterAmbient);
						number("Receiver", static_cast<uint32_t>(profile->Light.eReceiver));
					}
					break;
				case 2:
					if (region)
					{
						text("그림자", "장면 상속");
					}
					else
					{
						const auto& s = profile->ShadowSettings;

						boolean("그림자", s.bEnabled);
						vector3("중심", profile->vShadowFocus);
						number("거리", profile->fShadowDistance);
						number("폭", s.fOrthographicWidth);
						number("높이", s.fOrthographicHeight);
						number("Near", s.fNear);
						number("Far", s.fFar);
						number("Depth bias", s.fDepthBias);
						number("Normal bias", s.fNormalBias);
						number("강도", s.fStrength);
						number("Baked 동적 그림자", s.fDynamicBakedStrength);
					}
					break;
				case 3:
				{
					const auto& f = region ? region->Fog : profile->Fog;

					boolean("안개", f.bEnabled);

					if (region)
					{
						boolean("장면 안개", profile->Fog.bEnabled);
					}

					vector4("색", f.vColor);
					number("밀도", f.fDensity);
					number("높이 감쇠", f.fHeightFalloff);
					number("상단 높이", f.fTopHeight);
					number("시작 거리", f.fStartDistance);
					number("최대 불투명도", f.fMaximumOpacity);
					boolean("Source exponential", f.bSourceExponential);
					vector4("Inscattering", f.vInscatteringColor);
					vector4("안개 광원", f.vFogLightDirection);
					number("Drift 속도", f.fDriftSpeed);
					number("Drift 높이", f.fDriftHeightAmplitude);
					number("Drift 밀도", f.fDriftDensityAmplitude);
					number("Coverage", f.fCoveragePercent);
					number("바람 X", f.fWindDirectionX);
					number("바람 Z", f.fWindDirectionZ);
					number("바람 속도", f.fWindSpeed);
					number("Patch scale", f.fPatchScale);
					number("Patch softness", f.fPatchSoftness);
					break;
				}
				case 4:
					if (region)
					{
						text("환경", "장면 상속");
					}
					else
					{
						text(
							"Cube",
							profile->strEnvironmentCubeAssetId.empty() ? "없음"
																	   : profile->strEnvironmentCubeAssetId.c_str());
						vector4("환경 색", profile->vEnvironmentColor);
						vector4("환경 회전·강도", profile->vEnvironmentRotationIntensity);

						if (profile->bHasSourcePBRIndirect)
						{
							boolean("원본 SH·BRDF", profile->bUseSourcePBRIndirect);
						}
						else
						{
							text("원본 SH·BRDF", "미지정");
						}

						if (profile->bHasEnvironmentDiffuse)
						{
							number("Cube diffuse", profile->fEnvironmentDiffuseIntensity);

							for (size_t i = 0; i < profile->EnvironmentDiffuseSH.size(); ++i)
							{
								const string label = "SH " + std::to_string(i);

								vector4(label.c_str(), profile->EnvironmentDiffuseSH[i]);
							}
						}
						else
						{
							text("Cube diffuse", "미지정");
						}
					}
					break;
				case 5:
					if (region && region->bHasPostProcess)
					{
						number("Bloom threshold", region->fBloomThreshold);
						number("Bloom 강도", region->fBloomIntensity);
						vector4("Bloom tint", region->vBloomTint);
						number("장면 탈색", region->fSceneDesaturation);

						if (region->bHasSourcePostProcess)
						{
							sourceTone(region->SourcePostProcess);
						}
						else if (ownQuality)
						{
							sourceTone(ownQuality->SourcePostProcess);
						}
						else
						{
							text("Tone", "상속");
						}
					}
					else if (ownQuality)
					{
						sourceTone(ownQuality->SourcePostProcess);
					}
					else
					{
						text("후처리", "상속");
					}
					break;
				case 6:
					if (region)
					{
						vector3("최소 경계", region->vBoundsMinimum);
						vector3("최대 경계", region->vBoundsMaximum);
						number("우선순위", region->fPriority);
						number("진입 blend", region->fBlendTimeIn);
						number("이탈 blend", region->fBlendTimeOut);

						for (size_t i = 0; i < region->Planes.size(); ++i)
						{
							const string label = "Plane " + std::to_string(i);

							vector4(label.c_str(), region->Planes[i]);
						}
					}
					else
					{
						number("지역 수", static_cast<double>(profile->EnvironmentRegions.size()));
					}
					break;
				case 7:
					text("적용 장면", profiles.Get_ActiveProfileId().c_str());
					text(
						"적용 지역",
						profiles.Get_AppliedEnvironmentRegionId().empty()
							? "기본"
							: profiles.Get_AppliedEnvironmentRegionId().c_str());
					qualityRows(Engine::CGameInstance::Get().Get_RenderQualitySettings(), true);
					break;
				case 8:
					text("값", "전역 품질");
					qualityRows(profiles.Get_GlobalQuality(), false);
					sourceTone(profiles.Get_GlobalQuality().SourcePostProcess);
					break;
				default:
					m_iBrowserCategory = 0;
					break;
				}

				ImGui::EndTable();
			}
		}
		else
		{
			ImGui::TextDisabled("프로필 없음");
		}
	}

	ImGui::EndChild();
	ImGui::EndTable();
}

// m_bOptimizationSession 조건이 켜진 경우 그리고 m_iWarmupInput 값이 2u 미만인 경우 false를 반환한다. frames 값을 m_iTargetFrames에 기록한다. live.FrameNumber 값을 m_iLastObservedFrame에 대응시켜 기록한다.
bool_t CRenderingBenchmark::Begin(
	Engine::CProfiler* profiler, const string& label, uint32_t frames, const string& qualitySummary, string& status)
{
	// 판단 1. profiler의 멤버 Is_Enabled에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!profiler || m_bCapturing || m_RawExporter.IsSaving())
	{
		status = "Profiler unavailable or a capture is already running.";
		return false;
	}

	if (m_bOptimizationSession && m_iWarmupInput < 2u)
	{
		status = "최적화 적용 경계의 이전 frame을 제외하려면 준비 프레임이 2 이상이어야 합니다.";
		return false;
	}

	// Preserve other Profiler history. A run occupies a bounded window plus a
	// drain tail, and each repeat is finalized before starting the next.
	if (frames < 10u || frames > 900u || m_iWarmupInput > 120u)
	{
		status = "Use 10..900 sample frames and 0..120 warm-up frames.";
		return false;
	}

	if (m_bExperimentActive && !Apply_ExperimentVariant(m_bVariantB))
	{
		status = m_strStatus;
		return false;
	}

	m_bProfilerWasEnabled = m_bSequence ? m_bSequenceProfilerWasEnabled : profiler->Is_Enabled();
	Engine::FProfilerLiveStats live{};
	profiler->Get_LiveStats(live);
	m_iCaptureWarmup = m_iWarmupInput;
	m_iStartFrame = live.FrameNumber + 1u + m_iCaptureWarmup;
	m_iLastObservedFrame = live.FrameNumber;
	profiler->Set_Enabled(true);
	m_iTargetFrames = frames;
	m_strLabel = label.empty() ? "run" : label;
	m_strQualitySummary = qualitySummary;
	m_bCaptureExperiment = m_bExperimentActive;
	m_iCaptureFields = m_bCaptureExperiment ? Experiment_FieldMask() : 0u;
	m_strCaptureExperimentId = m_bCaptureExperiment ? m_strExperimentId : "material.source";
	m_strCaptureVariant =
		m_bCaptureExperiment
			? (m_bVariantB ? "B" : "A")
			: (Engine::CGameInstance::Get().Get_MaterialRenderSettings().bUseSourceMaterials ? "B" : "A");

	if (m_bSweep && m_iSequenceStep)
	{
		m_strCaptureVariant = "sweep=" + std::to_string(m_SweepPoints[m_iSequenceStep - 1u]);
	}

	m_strComparisonConditions.clear();
	m_strFullConditions.clear();
	m_strFailureReason.clear();
	m_CaptureCommonFields.clear();
	m_CaptureActualFields.clear();
	m_ChangedConditionFields.clear();
	m_bSourceMaterials = Engine::CGameInstance::Get().Get_MaterialRenderSettings().bUseSourceMaterials;
	m_bConditionsStable = true;
	m_bWarmup = true;
	m_bCapturing = true;
	m_pCaptureProfiler = profiler;
	status = "Warm-up, then sampling complete frames. Camera and scene must remain unchanged.";

	return true;
}

// live.FrameNumber 값을 m_iLastObservedFrame에 대응시켜 기록한다.
void CRenderingBenchmark::Update(Engine::CProfiler* profiler)
{
	Poll_RawEvidence();
	Poll_Save();
	Poll_ProfilerMeasurement();

	if (m_bEvidenceDrain)
	{
		if (m_RawExporter.IsSaving())
		{
			return;
		}

		m_bEvidenceDrain = false;

		if (m_bSequence && m_bExperimentActive && profiler)
		{
			if (!Apply_ExperimentVariant(m_bEvidenceNextVariantB) || !Begin(
																		 profiler,
																		 m_LabelBuffer.data(),
																		 static_cast<uint32_t>(m_iFrameInput),
																		 "session experiment",
																		 m_strStatus))
			{
				Cancel_Capture("다음 단계 준비 실패: " + m_strStatus);
			}
		}

		return;
	}

	// 판단 1. m_iLastObservedFrame 갱신에 필요한 profiler의 조건을 먼저 확인한다. !m_bCapturing || !profiler인 경우에는 이 호출을
	// 끝낸다.
	if (!m_bCapturing || !profiler)
	{
		return;
	}

	if (!profiler->Is_Enabled())
	{
		Cancel_Capture("Capture stopped by the Profiler; completed runs are preserved.");
		return;
	}

	Engine::FProfilerLiveStats live{};

	if (!profiler->Get_LiveStats(live))
	{
		return;
	}

	if (live.FrameNumber < m_iLastObservedFrame)
	{
		Cancel_Capture("Profiler history was reset; restart this run.");
		return;
	}

	m_iLastObservedFrame = live.FrameNumber;

	if (m_bCaptureExperiment &&
		(!m_bExperimentActive || !m_pExperimentProfiles || !m_pExperimentProfiles->Has_ExperimentPreview()))
	{
		Cancel_Capture("Experiment owner changed; this run was cancelled.");
		return;
	}

	if (m_bWarmup)
	{
		if (live.FrameNumber < m_iStartFrame)
		{
			return;
		}

		m_bWarmup = false;
		m_strComparisonConditions = Current_Conditions(m_iCaptureFields, &m_CaptureCommonFields);
		m_strFullConditions = Current_Conditions(0u, &m_CaptureActualFields);
		m_CaptureValues = CRenderingProfileService::Read_ExperimentValues();

		if (m_bOptimizationSession)
		{
			m_OptimizationCaptureContext = Sample_OptimizationContext();
		}

		m_bSourceMaterials = m_CaptureValues.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] != 0;
		m_strStatus = "Sampling (no GPU waits).";

		if (m_bComparisonMeasurement)
		{
			auto found = m_ComparisonRows.find(m_strMeasurementRowId);

			if (found == m_ComparisonRows.end() || found->second.measurementId != m_strMeasurementId)
			{
				Cancel_Capture("Row measurement ownership changed.");
				return;
			}

			auto& row = found->second;
			constexpr auto allFields = RenderingExperimentAllFields();
			const string scene = Current_Conditions(allFields, nullptr, true);

			if (row.sceneConditions.empty())
			{
				row.sceneConditions = scene;
				row.commonConditions = m_strComparisonConditions;
			}

			if (row.sceneConditions != scene || row.commonConditions != m_strComparisonConditions ||
				!ComparisonAppliedValuesMatch(m_CaptureValues, m_bVariantB ? row.b : row.a))
			{
				m_bConditionsStable = false;
				m_strFailureReason = "반복 사이 장면 조건 또는 실제 적용값 변경";
			}
		}
	}

	if (m_bConditionsStable && live.FrameNumber <= m_iStartFrame + m_iTargetFrames &&
		m_strFullConditions != Current_Conditions(0u))
	{
		m_bConditionsStable = false;
		map<string, string> changed;

		Current_Conditions(0u, &changed);
		m_ChangedConditionFields = ChangedConditionFields(m_CaptureActualFields, changed);
		m_strFailureReason = "수집 중 조건 변경: ";
		size_t shown = 0;

		// 판단 2. m_ChangedConditionFields에는 개별 적용 대상이 들어 있다. m_strFailureReason 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
		for (const auto& [name, value] : m_ChangedConditionFields)
		{
			if (shown++)
			{
				m_strFailureReason += ", ";
			}

			m_strFailureReason += name;

			if (shown == 6)
			{
				break;
			}
		}

		if (m_ChangedConditionFields.empty())
		{
			m_strFailureReason += "추가 raw 입력 (이름 진단 범위 밖)";
		}
		else if (m_ChangedConditionFields.size() > shown)
		{
			m_strFailureReason += " 외 " + std::to_string(m_ChangedConditionFields.size() - shown) + "개";
		}
	}

	const uint64_t lastSample = m_iStartFrame + m_iTargetFrames;

	if (live.FrameNumber < lastSample + Engine::CProfiler::GPU_READ_LATENCY)
	{
		return;
	}

	const auto snapshot = profiler->Snapshot();

	if (snapshot.Frames.empty() || snapshot.Frames.front().FrameNumber > m_iStartFrame + 1u)
	{
		Cancel_Capture("Sample history was reset or evicted; completed runs are preserved.");
		return;
	}

	bool pending = false;

	for (const auto& frame : snapshot.Frames)
	{
		if (frame.FrameNumber > m_iStartFrame && frame.FrameNumber <= lastSample &&
			frame.GpuStatus == Engine::EProfilerGpuFrameStatus::Pending)
		{
			pending = true;
		}
	}

	// Polling is done by Engine. A bounded tail prevents a lost query from
	// keeping the session running forever; unresolved samples remain pending.
	if (pending && live.FrameNumber < lastSample + 64u)
	{
		m_strStatus = "Resolving pending GPU samples.";
		return;
	}

	const bool sequence = m_bSequence;

	if (!Finalize(*profiler))
	{
		if (m_bOptimizationSession)
		{
			const auto found = m_ComparisonRows.find(m_strMeasurementRowId);

			if (found != m_ComparisonRows.end())
			{
				found->second.failure = m_strStatus;
			}

			Cancel_Capture(m_strStatus);
		}
		else
		{
			Finish_Sequence();
		}

		return;
	}

	if (sequence && m_bConditionsStable && m_bExperimentActive && ++m_iSequenceStep < m_iSequenceTotal)
	{
		// AB, BA alternation balances cache/order effects across repeats.
		const bool nextB = (m_iSequenceStep % 4u == 1u || m_iSequenceStep % 4u == 2u);

		if (m_bSweep)
		{
			m_ExperimentB = m_ExperimentA;
			m_ExperimentB.values[m_iSweepField] = m_SweepPoints[m_iSequenceStep - 1u];
		}

		if (m_bOptimizationSession && m_RawExporter.IsSaving())
		{
			m_bEvidenceDrain = true;
			m_bEvidenceNextVariantB = m_bSweep || nextB;
			m_strStatus = "단계 원본 증거 저장 중 · 다음 warmup은 저장 후 시작합니다.";
			return;
		}

		if (!Apply_ExperimentVariant(m_bSweep || nextB) || !Begin(
															   profiler,
															   m_LabelBuffer.data(),
															   static_cast<uint32_t>(m_iFrameInput),
															   "session experiment",
															   m_strStatus))
		{
			Finish_Sequence();
		}
	}
	else
	{
		Finish_Sequence();

		if (m_bOptimizationSession && !m_bConditionsStable)
		{
			Cancel_Capture(m_strFailureReason);
		}
	}
}

// 호출 위치 · CRenderingBenchmark::Shutdown
void CRenderingBenchmark::Update_RestorationPreview(CRenderingProfileService& Profiles, const bool_t bToolVisible)
{
	const bool wasToolVisible = m_bToolVisible;

	m_bToolVisible = bToolVisible;

	// 판단 1. 숨겨진 작업창은 ImGui 이미지를 제출하지 않으므로 이전 RT snapshot의 추가 참조를 해제한다.
	if (!bToolVisible)
	{
		m_DirectTargetViews.clear();
	}

	const bool keepHidden =
		(m_bDirectPreview && m_bKeepDirectHidden) || (m_bOptimizationSession && m_bKeepOptimizationHidden) ||
		(m_bExperimentActive && m_bKeepMathLabHidden && m_strMathLabExperimentId == m_strExperimentId);

	if (m_bExperimentActive && ((!bToolVisible && !keepHidden) || !Profiles.Has_ExperimentPreview() ||
								Profiles.Get_ProfileGeneration() != m_iExperimentProfileGeneration ||
								Engine::CGameInstance::Get().Get_CurrentLevelID() != m_iExperimentLevel))
	{
		End_Experiment();
	}

	if (!bToolVisible && !keepHidden && (m_bCapturing || m_bSequence))
	{
		Cancel_Capture("Workbench closed; capture cancelled, completed runs preserved.");
	}

	auto& game = Engine::CGameInstance::Get();

	if (m_bPixelDiagnosticsActive && (!bToolVisible || game.Get_CurrentLevelID() != m_iPixelDiagnosticsLevel))
	{
		(void)game.Apply_MaterialRenderSettings(m_PixelEntrySettings);
		m_bPixelDiagnosticsActive = false;
		m_strPixelMaterialKey.clear();
	}

	if (!bToolVisible)
	{
		Profiles.Clear_ComparisonOptions();

		if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
		{
			arena->Reset_MapLightComparison();
		}
	}

	if (m_strRestorationLastProfileId.empty())
	{
		return;
	}

	if (Engine::CGameInstance::Get().Get_CurrentLevelID() != m_iRestorationLevel ||
		Profiles.Get_ActiveProfileId() != m_strRestorationLastProfileId ||
		Profiles.Get_LevelQualityProfileId() != m_strRestorationLevelQualityId)
	{
		Release_RestorationOwnership();
		m_strRestorationStatus = "Level or scene owner changed. Comparison released without changing the new scene.";
		return;
	}

	if (!bToolVisible && wasToolVisible && !Return_ToEntryProfile(Profiles))
	{
		// 실패한 진입 복원 정보는 보존한다. 다시 연 뒤 현재 화면 버튼으로 재시도한다.
		m_strStatus = m_strRestorationStatus + " Workbench를 다시 열어 현재 화면으로 복귀하세요.";
	}
}

void CRenderingBenchmark::Notify_ProfileReload()
{
	// 판단 1. 렌더 프로필 재로드가 발생하면 진행 중인 실험을 끝내고 측정 중이던 조건의 안정 여부를 갱신한다.
	if (m_bExperimentActive)
	{
		End_Experiment();
	}

	if (!m_strRestorationLastProfileId.empty())
	{
		Release_RestorationOwnership();
		m_strRestorationStatus = "Runtime reloaded. Comparison ownership released; the reloaded scene stays active.";
	}

	if (m_bCapturing)
	{
		m_bConditionsStable = false;
	}
}

// 실험 설정과 측정 결과를 그리고 현재 실행 상태에 따라 편집할 수 있는 조작을 제한한다.
void CRenderingBenchmark::Render_Section(
	Engine::CProfiler* profiler, const string& qualitySummary, CRenderingProfileService& profiles)
{
	Render_ExperimentSection(profiler, profiles);
	Render_Results();

	if (!ImGui::CollapsingHeader("픽셀 · 프로필 비교"))
	{
		return;
	}

	ImGui::TextWrapped("%s", m_strStatus.c_str());
	ImGui::BeginDisabled(m_bExperimentActive);

	const bool changedProfile = Render_RestorationSection(profiles);
	const bool changedPixels = Render_PixelInputs();
	ImGui::SeparatorText("기존 재질 A/B / 현재 화면 측정");
	ImGui::BeginDisabled(m_bCapturing || changedProfile || changedPixels);

	// 판단 1. ‘현재 화면 측정’에 선택 입력이 들어온 프레임에만 m_iSequenceStep에 0 값을 저장한다.
	if (ImGui::Button("현재 화면 측정"))
	{
		m_iSequenceStep = 0;
		Begin(profiler, m_LabelBuffer.data(), static_cast<uint32_t>(m_iFrameInput), qualitySummary, m_strStatus);
	}

	for (const bool recovered : {false, true})
	{
		ImGui::SameLine();

		if (ImGui::Button(recovered ? "원본 복원 재질 B 측정" : "Legacy 재질 A 측정"))
		{
			auto& game = Engine::CGameInstance::Get();

			const auto previous = game.Get_MaterialRenderSettings();
			auto selected = previous;
			selected.bUseSourceMaterials = recovered;

			if (SUCCEEDED(game.Apply_MaterialRenderSettings(selected)))
			{
				if (!Begin(
						profiler,
						m_LabelBuffer.data(),
						static_cast<uint32_t>(m_iFrameInput),
						qualitySummary,
						m_strStatus))
				{
					game.Apply_MaterialRenderSettings(previous);
				}
				else
				{
					if (!m_bPixelDiagnosticsActive)
					{
						m_PixelEntrySettings = previous;
					}

					m_bPixelDiagnosticsActive = true;
					m_iPixelDiagnosticsLevel = game.Get_CurrentLevelID();
				}
			}
		}
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();
}

//실제 입력이 바뀐 프레임에만 호출한다. 검증 실패는 직전 preview와 UI값을 유지하며,
//처음 시작한 빈 세션도 해제하여 실패한 입력이 장면 소유권을 점유하지 않게 한다.
bool_t CRenderingBenchmark::Apply_DirectSettings(
	CRenderingProfileService& profiles,
	const RENDERING_EXPERIMENT_VALUES& candidate,
	RENDERING_EXPERIMENT_MASK editedFields)
{
	const bool wasActive = m_bExperimentActive;

	if (!Start_SessionExperiment(profiles))
	{
		m_strDirectStatus = m_strStatus;
		return false;
	}

	RENDERING_EXPERIMENT_MASK ownedFields = m_iDirectFields | editedFields;

	// 판단 1. 그림자 OFF의 정상화에 필요한 strength는 원래 renderer가 소유하게 돌려준다.
	if (candidate.values[static_cast<size_t>(ExperimentField::SHADOW_ENABLED)] == 0.0)
	{
		ownedFields &= ~RenderingExperimentBit(ExperimentField::SHADOW_STRENGTH);
	}

	if (!profiles.Set_ExperimentPreview(candidate, ownedFields, m_strStatus))
	{
		m_strDirectStatus = m_strStatus;

		if (!wasActive)
		{
			End_Experiment();
		}

		return false;
	}

	m_ExperimentB = candidate;
	m_bVariantB = true;
	m_bDirectPreview = true;
	m_bOptimizationSession = false;
	m_bKeepOptimizationHidden = false;
	m_bKeepMathLabHidden = false;
	m_iDirectFields = ownedFields;
	m_strDirectStatus = "변경한 설정을 현재 장면에 적용했습니다.";

	return true;
}

// stage 값을 m_iPresentationStage에 기록한다. 입력 stage와 m_ExperimentOriginal를 BuildPresentationStage에 전달한다.
bool_t CRenderingBenchmark::Prepare_PresentationPair(int stage, CRenderingProfileService& profiles)
{
	// 판단 1. BuildPresentationStage 호출에 필요한 stage의 조건을 먼저 확인한다. stage<0 ||
	// stage>=static_cast<int>(std::size(PresentationStages))인 경우에는 false를 반환한다.
	if (stage < 0 || stage >= static_cast<int>(std::size(PresentationStages)))
	{
		return false;
	}

	const bool wasActive = m_bExperimentActive;

	// 판단 2. BuildPresentationStage 호출은 Start_SessionExperiment 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!Start_SessionExperiment(profiles))
	{
		return false;
	}

	const auto a = BuildPresentationStage(m_ExperimentOriginal, stage > 0 ? stage - 1 : 0);
	const auto b = BuildPresentationStage(m_ExperimentOriginal, stage);

	if (!Apply_ComparisonPair(a, b))
	{
		if (!wasActive)
		{
			const string reason = m_strStatus;

			End_Experiment();
			m_strStatus = reason;
		}

		return false;
	}

	m_iPresentationStage = stage;
	m_iPreparedRecipe = -1;

	const string rowId = "restoration.stage." + std::to_string(stage + 1);

	Mark_PreparedComparison(rowId);
	std::snprintf(m_LabelBuffer.data(), m_LabelBuffer.size(), "%s", rowId.c_str());
	m_strStatus = PresentationStages[stage].Description;

	return true;
}

// profiler 값을 m_pCaptureProfiler에 기록한다.
bool_t CRenderingBenchmark::Start_ComparisonMeasurement(Engine::CProfiler* profiler)
{
	// 판단 1. profiler의 멤버 Is_Enabled에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!profiler || !m_bExperimentActive || !m_pExperimentProfiles ||
		!m_pExperimentProfiles->Has_ExperimentPreview() || m_bCapturing || m_bSequence || m_bSweep ||
		m_strPreparedComparisonRowId.empty() || !SameComparisonValues(m_PreparedComparisonA, m_ExperimentA) ||
		!SameComparisonValues(m_PreparedComparisonB, m_ExperimentB))
	{
		m_strStatus = "행의 A/B를 다시 준비한 뒤 측정하세요. 완료된 결과는 보존합니다.";
		return false;
	}

	if (m_iFrameInput < 10 || m_iFrameInput > 900 || m_iWarmupInput > 120)
	{
		m_strStatus = "측정은 10~900프레임, 준비는 0~120프레임입니다.";
		return false;
	}

	const bool previousVariant = m_bVariantB;

	if (!Apply_ExperimentVariant(false))
	{
		return false;
	}

	static uint64_t sequence = 0;
	const string measurementId = "measurement." + std::to_string(GetCurrentProcessId()) + "." +
								 std::to_string(GetTickCount64()) + "." + std::to_string(++sequence);

	m_bComparisonMeasurement = true;
	m_bComparisonRestoreVariantB = previousVariant;
	m_strMeasurementId = measurementId;
	m_strMeasurementRowId = m_strPreparedComparisonRowId;
	m_bSequence = true;
	m_iSequenceStep = 0;
	m_iSequenceTotal = 4; // A1, B1, B2, A2.
	m_bSequenceProfilerWasEnabled = profiler->Is_Enabled();
	m_bProfilerWasEnabled = m_bSequenceProfilerWasEnabled;
	m_pCaptureProfiler = profiler;

	if (!Begin(
			profiler,
			m_LabelBuffer.data(),
			static_cast<uint32_t>(m_iFrameInput),
			"row comparison ABBA",
			m_strStatus))
	{
		Finish_Sequence();
		return false;
	}

	COMPARISON_ROW row;
	row.sessionId = m_strComparisonSessionId;
	row.measurementId = measurementId;
	row.experimentId = m_strExperimentId;
	row.a = m_ExperimentA;
	row.b = m_ExperimentB;
	row.fields = Experiment_FieldMask();
	row.frames = static_cast<uint32_t>(m_iFrameInput);
	row.warmup = m_iWarmupInput;
	m_ComparisonRows.insert_or_assign(m_strMeasurementRowId, std::move(row));
	m_iComparisonContextUiFrame = -1;

	return true;
}

// 입력 rowId와 m_strComparisonContext를 Build_ComparisonCost에 전달한다.
void CRenderingBenchmark::Render_ComparisonCost(const char* rowId)
{
	// 판단 1. Build_ComparisonCost 호출에 필요한 rowId의 조건을 먼저 확인한다. !rowId인 경우에는 이 호출을 끝낸다.
	if (!rowId)
	{
		return;
	}

	const int uiFrame = ImGui::GetFrameCount();

	if (m_iComparisonContextUiFrame != uiFrame && !m_ComparisonRows.empty())
	{
		constexpr auto allFields = RenderingExperimentAllFields();

		m_strComparisonContext = Current_Conditions(allFields, nullptr, true);
		m_iComparisonContextUiFrame = uiFrame;
	}

	const auto cost = Build_ComparisonCost(rowId, m_strComparisonContext);

	if (!cost.cpuValid)
	{
		ImGui::TextWrapped("%s", cost.status.c_str());
		return;
	}

	ImGui::TextWrapped("CPU A %.3f / B %.3f\nB-A %+.3f ms", cost.cpuA, cost.cpuB, cost.cpuB - cost.cpuA);

	if (cost.gpuValid)
	{
		ImGui::TextWrapped("GPU A %.3f / B %.3f\nB-A %+.3f ms", cost.gpuA, cost.gpuB, cost.gpuB - cost.gpuA);
	}
	else
	{
		ImGui::TextWrapped("GPU N/A · pending %u / invalid %u", cost.pendingGpu, cost.invalidGpu);
	}

	ImGui::TextWrapped("A/B 각 %u frames · 반복 CPU 차 %.3f / %.3f ms", cost.frames, cost.cpuSpreadA, cost.cpuSpreadB);

	if (cost.partialScopes)
	{
		ImGui::TextWrapped("scope 일부 누락 · 위 수치는 전체 프레임 시간");
	}

	if (string_view(rowId).starts_with("optimization."))
	{
		const auto c = [&](Engine::EProfilerCounter id, bool b)
		{
			return (b ? cost.countersB : cost.countersA)[static_cast<size_t>(id)];
		};

		ImGui::Text(
			"draw A %.0f / B %.0f",
			c(Engine::EProfilerCounter::DrawCalls, false),
			c(Engine::EProfilerCounter::DrawCalls, true));
		ImGui::Text(
			"index A %.0f / B %.0f",
			c(Engine::EProfilerCounter::Indices, false),
			c(Engine::EProfilerCounter::Indices, true));
		ImGui::Text(
			"Map render A %.3f / B %.3f ms",
			cost.workA[static_cast<size_t>(Engine::EProfilerWork::MapBatchRender)],
			cost.workB[static_cast<size_t>(Engine::EProfilerWork::MapBatchRender)]);

		if (string_view(rowId) == "optimization.map-workers")
		{
			const double prepared = c(Engine::EProfilerCounter::MapVisibilityPreparedBatches, true);
			const double workers = c(Engine::EProfilerCounter::MapVisibilityWorkerJobs, true);
			ImGui::Text("준비 batch / worker job B %.1f / %.1f", prepared, workers);

			if (prepared == 0 || workers == 0)
			{
				ImGui::TextWrapped("병렬 대상 없음 · 이 시간 차이로 worker 효과를 입증할 수 없습니다.");
			}
		}

		if (string_view(rowId) == "optimization.occlusion")
		{
			ImGui::Text(
				"warm cache hit A %.1f / B %.1f",
				c(Engine::EProfilerCounter::MapOcclusionCacheHits, false),
				c(Engine::EProfilerCounter::MapOcclusionCacheHits, true));
		}

		ImGui::TextWrapped("%s", cost.applicability.c_str());
		ImGui::Text("원본 증거 %u / 4 단계 저장", cost.evidenceReady);
	}
}

// m_strPreparedComparisonRowId, m_ComparisonRows, m_strComparisonContext를 비우고 m_bKeepOptimizationHidden 값을 false로 되돌린다.
void CRenderingBenchmark::Reset_ComparisonRows()
{
	static uint64_t revision = 0;

	m_strComparisonSessionId = m_strExperimentId + ".rows." + std::to_string(++revision);
	m_strPreparedComparisonRowId.clear();
	m_ComparisonRows.clear();
	m_bOptimizationSession = false;
	m_bKeepOptimizationHidden = false;
	m_iComparisonContextUiFrame = -1;
	m_strComparisonContext.clear();
}

// rowId 값을 m_strPreparedComparisonRowId에 기록한다. rowId의 starts_with("optimization.") 결과를 m_bOptimizationSession에 기록한다.
void CRenderingBenchmark::Mark_PreparedComparison(const string& rowId)
{
	const auto found = m_ComparisonRows.find(rowId);

	if (found != m_ComparisonRows.end() && (!SameComparisonValues(found->second.a, m_ExperimentA) ||
											!SameComparisonValues(found->second.b, m_ExperimentB)))
	{
		m_ComparisonRows.erase(found);
	}

	m_strPreparedComparisonRowId = rowId;
	m_bOptimizationSession = rowId.starts_with("optimization.");

	if (!m_bOptimizationSession)
	{
		m_bKeepOptimizationHidden = false;
	}

	m_PreparedComparisonA = m_ExperimentA;
	m_PreparedComparisonB = m_ExperimentB;
}

// 반환할 cost의 cpuValid에 true를 기록한다. gpuValid에는 true를 대응시킨다.
Client::CRenderingBenchmark::COMPARISON_COST CRenderingBenchmark::Build_ComparisonCost(
	const string& rowId, const string& sceneConditions) const
{
	COMPARISON_COST cost;
	const auto found = m_ComparisonRows.find(rowId);

	// 판단 1. m_ComparisonRows의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (!m_bExperimentActive || found == m_ComparisonRows.end())
	{
		cost.status = "미계측";
		return cost;
	}

	const auto& row = found->second;

	if (row.sessionId != m_strComparisonSessionId ||
		(!m_strPreparedComparisonRowId.empty() && (!SameComparisonValues(m_PreparedComparisonA, m_ExperimentA) ||
												   !SameComparisonValues(m_PreparedComparisonB, m_ExperimentB))))
	{
		cost.status = "이전 기준 결과 · A/B를 다시 준비하세요";
		return cost;
	}

	if (m_bComparisonMeasurement && m_strMeasurementId == row.measurementId)
	{
		cost.status = "ABBA 측정 중 " + std::to_string((std::min)(m_iSequenceStep + 1u, 4u)) + " / 4";
		return cost;
	}

	// The row context excludes staged fields so other rows can remain visible.
	// Still reject a later external change to the currently selected variant.
	if (!ComparisonAppliedValuesMatch(
			CRenderingProfileService::Read_ExperimentValues(),
			m_bVariantB ? m_ExperimentB : m_ExperimentA))
	{
		cost.status = "비교 제외: 현재 실효 설정이 준비한 A/B와 다릅니다";
		return cost;
	}

	if (!row.failure.empty())
	{
		cost.status = "비교 제외: " + row.failure;
		return cost;
	}

	if (row.sceneConditions.empty() || row.sceneConditions != sceneConditions)
	{
		cost.status = "비교 제외: 측정 때의 카메라·장면 조건과 다릅니다";
		return cost;
	}

	array<const RENDERING_BENCHMARK_RUN*, 4> pair{};

	for (const auto& run : m_Runs)
	{
		// 판단 2. 이번 순회의 ID 기준은 row이다. run.strMeasurementId 값이 다르면 이 항목을 건너뛴다.
		if (run.strMeasurementId != row.measurementId)
		{
			continue;
		}

		// 판단 3. run.fCpuAvgMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (run.strComparisonRowId != rowId || run.strComparisonSessionId != row.sessionId ||
			run.strExperimentId != row.experimentId || run.fieldMask != row.fields || run.repetition < 1 ||
			run.repetition > 2 || (run.strVariant != "A" && run.strVariant != "B") || run.iFrames != row.frames ||
			run.warmupFrames != row.warmup || !SameComparisonValues(run.expectedA, row.a) ||
			!SameComparisonValues(run.expectedB, row.b) || !ComparisonRunValuesValid(run) || !run.bConditionsStable ||
			run.strComparisonConditions != row.commonConditions || !std::isfinite(run.fCpuAvgMs) || run.fCpuAvgMs < 0)
		{
			cost.status = "비교 제외: 측정 조건·적용값·반복 짝 불일치";
			return cost;
		}

		const size_t index = (run.repetition - 1u) * 2u + (run.strVariant == "B" ? 1u : 0u);

		if (pair[index])
		{
			cost.status = "비교 제외: 중복 반복 표본";
			return cost;
		}

		pair[index] = &run;
	}

	if (std::any_of(
			pair.begin(),
			pair.end(),
			[](const auto* value)
			{
				return !value;
			}))
	{
		cost.status = "N/A · ABBA 미완료 또는 128개 결과 이력에서 만료";
		return cost;
	}

	if (!ComparisonRunsMatch(*pair[0], *pair[1]) || !ComparisonRunsMatch(*pair[2], *pair[3]))
	{
		cost.status = "비교 제외: A/B 공통 조건이 다릅니다";
		return cost;
	}

	cost.cpuValid = true;
	cost.gpuValid = true;
	cost.frames = row.frames * 2u;
	cost.cpuA = (pair[0]->fCpuAvgMs + pair[2]->fCpuAvgMs) * .5;
	cost.cpuB = (pair[1]->fCpuAvgMs + pair[3]->fCpuAvgMs) * .5;
	cost.cpuSpreadA = std::abs(pair[0]->fCpuAvgMs - pair[2]->fCpuAvgMs);
	cost.cpuSpreadB = std::abs(pair[1]->fCpuAvgMs - pair[3]->fCpuAvgMs);

	for (const auto* run : pair)
	{
		cost.pendingGpu += run->pendingGpuFrames;
		cost.invalidGpu += run->invalidGpuFrames;
		cost.partialScopes = cost.partialScopes || run->droppedCpuScopes || run->droppedGpuScopes;
		cost.gpuValid = cost.gpuValid && run->iGpuFrames == run->iFrames && !run->pendingGpuFrames &&
						!run->invalidGpuFrames && std::isfinite(run->fGpuAvgMs) && run->fGpuAvgMs >= 0;
	}

	if (cost.gpuValid)
	{
		cost.gpuA = (pair[0]->fGpuAvgMs + pair[2]->fGpuAvgMs) * .5;
		cost.gpuB = (pair[1]->fGpuAvgMs + pair[3]->fGpuAvgMs) * .5;
	}

	for (const auto* run : pair)
	{
		auto& counters = run->strVariant == "B" ? cost.countersB : cost.countersA;
		auto& work = run->strVariant == "B" ? cost.workB : cost.workA;

		for (size_t i = 0; i < counters.size(); ++i)
		{
			counters[i] += run->counterTotals[i] / (2.0 * run->iFrames);
		}

		for (size_t i = 0; i < work.size(); ++i)
		{
			work[i] += run->workTotals[i].CpuMs / (2.0 * run->iFrames);
		}

		if (run->rawEvidenceReady)
		{
			++cost.evidenceReady;
		}

		if (!run->applicability.empty() && cost.applicability.find(run->applicability) == string::npos)
		{
			if (!cost.applicability.empty())
			{
				cost.applicability += " / ";
			}

			cost.applicability += run->applicability;
		}
	}

	cost.intervalValid = true;

	for (const auto* run : pair)
	{
		cost.intervalValid = cost.intervalValid && run->iFrames > 1u && run->iIntervalFrames == run->iFrames - 1u &&
							 std::isfinite(run->fIntervalAvgMs) && run->fIntervalAvgMs > 0.0;
	}

	if (cost.intervalValid)
	{
		cost.intervalFrames = (row.frames - 1u) * 2u;
		cost.intervalA = (pair[0]->fIntervalAvgMs + pair[2]->fIntervalAvgMs) * .5;
		cost.intervalB = (pair[1]->fIntervalAvgMs + pair[3]->fIntervalAvgMs) * .5;
		cost.intervalSpreadA = std::abs(pair[0]->fIntervalAvgMs - pair[2]->fIntervalAvgMs);
		cost.intervalSpreadB = std::abs(pair[1]->fIntervalAvgMs - pair[3]->fIntervalAvgMs);
	}

	cost.vertexValid = cost.gpuValid;

	for (const auto* run : pair)
	{
		cost.vertexValid = cost.vertexValid && std::isfinite(run->vsInvocationsTotal) && run->vsInvocationsTotal >= 0.0;
	}

	if (cost.vertexValid)
	{
		cost.vsA = (pair[0]->vsInvocationsTotal + pair[2]->vsInvocationsTotal) / static_cast<double>(cost.frames);
		cost.vsB = (pair[1]->vsInvocationsTotal + pair[3]->vsInvocationsTotal) / static_cast<double>(cost.frames);
	}

	if (cost.gpuValid)
	{
		cost.gpuSpreadA = std::abs(pair[0]->fGpuAvgMs - pair[2]->fGpuAvgMs);
		cost.gpuSpreadB = std::abs(pair[1]->fGpuAvgMs - pair[3]->fGpuAvgMs);
	}

	if (string_view(rowId).starts_with("optimization.") && cost.evidenceReady != 4u)
	{
		cost.cpuValid = false;
		cost.gpuValid = false;
		cost.status = "원본 증거 저장 대기 · " + std::to_string(cost.evidenceReady) + " / 4";
		return cost;
	}

	cost.status = "ABBA 완료 · 프레임 차이 (탐색 측정)";

	return cost;
}

void CRenderingBenchmark::Render_ExperimentSection(Engine::CProfiler* profiler, CRenderingProfileService& profiles)
{
	ImGui::SeparatorText("렌더링 실험 / 세션 A-B");

	// 판단 1. A는 현재 화면의 실효 설정입니다. B만 임시 변경하며 저장 프로필·지역·사용자 Video 파일은 보존합니다. 창 닫기·레벨/지역/프로필 변경은 실험을 종료합니다.
	if (!m_bExperimentActive)
	{
		ImGui::BeginDisabled(m_bCapturing);

		// 판단 1-1. ‘현재 화면으로 시작’에 선택 입력이 들어온 프레임에만 Start_SessionExperiment을 호출한다.
		if (ImGui::Button("현재 화면으로 시작"))
		{
			Start_SessionExperiment(profiles);
		}

		ImGui::EndDisabled();
	}
	else
	{
		ImGui::Text("%s | %s 적용", m_strExperimentId.c_str(), m_bVariantB ? "B" : "A");
		ImGui::TextWrapped("장면: %s", m_strExperimentOwner.c_str());

		if (ImGui::Button("실험 종료"))
		{
			End_Experiment();
		}

		if (!m_bExperimentActive)
		{
			return;
		}

		ImGui::BeginDisabled(m_bCapturing);

		if (ImGui::Button("A 적용"))
		{
			Apply_ExperimentVariant(false);
		}

		ImGui::SameLine();

		if (ImGui::Button("B 적용"))
		{
			Apply_ExperimentVariant(true);
		}

		if (ImGui::Button("B를 A에서 다시 복사"))
		{
			m_ExperimentB = m_ExperimentA;
			m_iPresentationStage = -1;
			Apply_ExperimentVariant(true);
		}

		if (ImGui::Button("B를 새 기준 A로"))
		{
			Adopt_BaselineFromB();
		}

		// 판단 1-2. 기본 OFF 패스의 품질 수치를 비교하려면 B에서 패스를 ON → 새 A로 채택 → samples/radius recipe 순서입니다. 두 variant의 공통 기준 변경은 실험 변수에 포함하지 않으며 종료하면 원래 장면으로 복원합니다.
		if (ImGui::Button("B: 본질 기준 (다변수 진단)"))
		{
			m_ExperimentB = m_ExperimentA;
			m_iPresentationStage = -1;

			for (const auto field :
				 {RENDERING_EXPERIMENT_FIELD::SSAO_ENABLED,
				  RENDERING_EXPERIMENT_FIELD::BLOOM_ENABLED,
				  RENDERING_EXPERIMENT_FIELD::FXAA_ENABLED,
				  RENDERING_EXPERIMENT_FIELD::FOG_ENABLED,
				  RENDERING_EXPERIMENT_FIELD::LUT_ENABLED,
				  RENDERING_EXPERIMENT_FIELD::DESATURATION,
				  RENDERING_EXPERIMENT_FIELD::SSGI_ENABLED,
				  RENDERING_EXPERIMENT_FIELD::SSR_ENABLED})
			{
				m_ExperimentB.values[static_cast<size_t>(field)] = 0;
			}

			Apply_ExperimentVariant(true);
		}

		// 본질 기준은 SSAO·SSGI·SSR·Bloom·FXAA·안개·LUT·탈색을 끕니다. 재질·직접광·RNM·환경광·그림자·노출·감마는 A와 같습니다. GI 없는 화면이 아닙니다. 기여량 0도 계산 생략을 뜻하지 않습니다.
		static const char* labels[] = {
			"SSAO 켜기",
			"SSAO 반경 (m)",
			"SSAO bias",
			"SSAO 강도",
			"SSAO power",
			"SSAO 거리 감쇠 (m)",
			"Bloom 켜기",
			"Bloom 임계값",
			"Bloom soft knee",
			"Bloom 강도",
			"Bloom scatter",
			"FXAA 켜기",
			"FXAA blend",
			"FXAA edge threshold",
			"FXAA 최소 threshold",
			"노출",
			"표시 gamma",
			"방향광 그림자 켜기",
			"그림자 강도",
			"안개 켜기",
			"안개 밀도",
			"LUT 켜기",
			"장면 탈색",
			"SSAO 샘플 수",
			"PCF 반경 (0/1/2 = 1/9/25 tap)",
			"PBR 직접 diffuse",
			"PBR 직접 specular",
			"PBR baked RNM",
			"PBR 환경 specular",
			"PBR cube diffuse",
			"PBR normal 강도",
			"PBR roughness offset",
			"실험 SSGI 켜기",
			"SSGI 기여 강도",
			"SSGI 반경 (m)",
			"SSGI 샘플 수 (4/8/16)",
			"실험 SSR 켜기",
			"SSR 기여 강도",
			"SSR 최대 거리 (m)",
			"SSR hit 두께 (m)",
			"SSR step 수 (16/32/64)",
			"원본 PBR 간접광 경로",
			"Source tone + grading 묶음",
			"기본 / 원본 재질",
			"SSGI 절반 해상도 + 경계 보존 합성",
			"표면 텍스처 최소 mip (0/1/2/3)",
			"Horizon AO 사용 (SSAO 대신)",
			"SSR 교차 구간 세부 탐색",
			"SSR roughness 반사 필터",
			"맵 프러스텀 컬링",
			"맵 가림 컬링",
			"맵 거리 컬링",
			"메시 LOD 선택",
			"맵 인스턴싱",
			"동일 모델·재질 추가 병합",
			"조명 bank 병합",
			"정적 그림자 캐시",
			"NPC pose 표본 재사용",
			"파티클 root 변환 재사용",
			"맵 CPU worker",
			"파티클 CPU worker",
			"DoF 켜기",
			"DoF 초점 거리 (m)",
			"DoF 초점 범위 (m)",
			"DoF 최대 흐림 (px)",
			"카메라 모션 블러 켜기",
			"카메라 셔터 비율",
			"카메라 최대 흐림 (px)",
			"Source tone scale",
			"Source tone range",
			"Source tone toe",
			"지원 Map RNM 배율",
			"MapPBR SH 보정 혼합",
			"MapPBR BRDF 보정 혼합",
			"MapPBR hemisphere/ambient 배율",
			"SourceCharacter normal 강도"};
		static_assert(std::size(labels) == RENDERING_EXPERIMENT_FIELD_COUNT);
		size_t changedCount = 0;
		const auto mask = Experiment_FieldMask();

		for (size_t i = 0; i < RENDERING_EXPERIMENT_FIELD_COUNT; ++i)
		{
			if (mask & (RenderingExperimentBit(static_cast<ExperimentField>(i))))
			{
				++changedCount;
			}
		}

		ImGui::Text(
			"변경 필드 %zu개: %s",
			changedCount,
			changedCount == 1 ? "단일 변수 비교" : (changedCount ? "다변수 진단 (개별 원인 비용 아님)" : "동일 기준"));
		Render_RecipeSection();

		if (ImGui::CollapsingHeader("B 수치"))
		{
			const auto& fields = CRenderingProfileService::Experiment_Fields();

			// 판단 1-3. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
			if (ImGui::BeginTable(
					"ExperimentFields",
					3,
					ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable))
			{
				ImGui::TableSetupColumn("항목");
				ImGui::TableSetupColumn("A (보관)");
				ImGui::TableSetupColumn("B (임시 조절)");
				ImGui::TableHeadersRow();
				bool changed = false;

				for (size_t i = 0; i < fields.size(); ++i)
				{
					ImGui::PushID(static_cast<int>(i));
					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0);
					ImGui::TextUnformatted(labels[i]);

					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("%s", fields[i].id);
					}

					ImGui::TableSetColumnIndex(1);
					ImGui::Text("%.5g", m_ExperimentA.values[i]);
					ImGui::TableSetColumnIndex(2);
					ImGui::SetNextItemWidth(-1.f);

					const bool inactiveCube =
						i == static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::PBR_CUBE) &&
						m_ExperimentB.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_PBR_INDIRECT)] != 0;
					const bool inactiveLut =
						i == static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::LUT_ENABLED) &&
						m_ExperimentB.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_POST_PROCESS)] == 0;

					ImGui::BeginDisabled(inactiveCube || inactiveLut);

					if (i == static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SSAO_SAMPLES))
					{
						int value = static_cast<int>(m_ExperimentB.values[i] / 4.0) - 1;

						if (ImGui::Combo(
								"##value",
								&value,
								"4\0"
								"8\0"
								"12\0"))
						{
							m_ExperimentB.values[i] = (value + 1) * 4;
							changed = true;
						}
					}
					else if (
						i == static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::PCF_RADIUS) ||
						i == static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::TEXTURE_MIN_MIP))
					{
						const int maximum =
							i == static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::TEXTURE_MIN_MIP) ? 3 : 2;
						int value = static_cast<int>(m_ExperimentB.values[i]);

						if (ImGui::SliderInt("##value", &value, 0, maximum))
						{
							m_ExperimentB.values[i] = value;
							changed = true;
						}
					}
					else if (
						i == static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SSGI_SAMPLES) ||
						i == static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SSR_STEPS))
					{
						const bool gi = i == static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SSGI_SAMPLES);
						const int first = gi ? 4 : 16;
						int value =
							m_ExperimentB.values[i] == first ? 0 : (m_ExperimentB.values[i] == first * 2 ? 1 : 2);

						if (ImGui::Combo(
								"##value",
								&value,
								gi ? "4\0"
									 "8\0"
									 "16\0"
								   : "16\0"
									 "32\0"
									 "64\0"))
						{
							m_ExperimentB.values[i] = first * (1 << value);
							changed = true;
						}
					}
					else if (fields[i].boolean)
					{
						bool value = m_ExperimentB.values[i] != 0;

						if (ImGui::Checkbox("##value", &value))
						{
							m_ExperimentB.values[i] = value ? 1 : 0;
							changed = true;
						}
					}
					else
					{
						float value = static_cast<float>(m_ExperimentB.values[i]);

						if (ImGui::DragFloat(
								"##value",
								&value,
								static_cast<float>(fields[i].step),
								static_cast<float>(fields[i].minimum),
								static_cast<float>(fields[i].maximum),
								"%.5g",
								ImGuiSliderFlags_AlwaysClamp))
						{
							m_ExperimentB.values[i] = value;
							changed = true;
						}
					}

					ImGui::EndDisabled();

					if (inactiveCube)
					{
						ImGui::TextWrapped("원본 간접광 ON: project cube diffuse 미사용");
					}

					if (inactiveLut)
					{
						ImGui::TextWrapped("Source tone + grading OFF: LUT 미사용");
					}

					ImGui::PopID();
				}

				ImGui::EndTable();

				if (changed)
				{
					m_iPresentationStage = -1;
					Apply_ExperimentVariant(true);
				}
			}
		}

		// SSGI/SSR은 source 재질의 marker3 MapPBR 수신면과 정상 FINAL view가 필요합니다. 해당 면이 없으면 영상 기여 없이 full-screen 패스·복사 비용이 발생할 수 있습니다. PSInvocations는 ray hit 수가 아닙니다. 두 기법은 같은 원본 radiance를 읽으며 SSGI 결과를 SSR 입력으로 재사용하지 않습니다.
		// PBR 기여값은 지원되는 map PBR 재질에만 적용됩니다. Source character의 별도 계산은 그대로입니다. Video OFF를 ON으로 조절하는 경우도 현재 실험에만 적용되며 사용자 파일을 변경하지 않습니다.
		// 원본 PBR 간접광 OFF는 보존된 이전 환경 경로이며 모든 GI 제거가 아닙니다. Source tone + grading OFF는 Hable fallback으로 전환합니다. LUT-only 비교와 달리 tone·색보정 묶음 전체를 바꾸며 노출·감마·저장된 curve/색/LUT 입력은 보존합니다.
		ImGui::EndDisabled();
	}

	ImGui::BeginDisabled(m_bCapturing);
	ImGui::InputText("실험 이름", m_LabelBuffer.data(), m_LabelBuffer.size());
	ImGui::SliderInt("측정 프레임", &m_iFrameInput, 10, 900);
	int warm = static_cast<int>(m_iWarmupInput), repeat = static_cast<int>(m_iRepeatInput);

	// 판단 2. ‘준비 프레임’의 값이 실제로 바뀐 경우에만 m_iWarmupInput에 static_cast<uint32_t>(warm) 값을 저장한다.
	if (ImGui::SliderInt("준비 프레임", &warm, 0, 120))
	{
		m_iWarmupInput = static_cast<uint32_t>(warm);
	}

	if (ImGui::SliderInt("A/B 반복", &repeat, 1, 8))
	{
		m_iRepeatInput = static_cast<uint32_t>(repeat);
	}

	ImGui::SliderFloat("목표 FPS 예산", &m_fTargetFps, 15, 240, "%.0f");
	ImGui::Text("목표 %.0f FPS = %.3f ms / 프레임", m_fTargetFps, 1000.0 / m_fTargetFps);

	if (m_bExperimentActive)
	{
		if (ImGui::Button("현재 A/B 측정"))
		{
			m_iSequenceStep = 0;
			Begin(
				profiler,
				m_LabelBuffer.data(),
				static_cast<uint32_t>(m_iFrameInput),
				"session experiment",
				m_strStatus);
		}

		ImGui::SameLine();

		if (ImGui::Button("A/B 반복 측정 (AB / BA)") && profiler)
		{
			m_bSequenceProfilerWasEnabled = profiler->Is_Enabled();
			m_iSequenceStep = 0;
			m_iSequenceTotal = 2u * m_iRepeatInput;

			if (Apply_ExperimentVariant(false))
			{
				m_bSequence = true;

				if (!Begin(
						profiler,
						m_LabelBuffer.data(),
						static_cast<uint32_t>(m_iFrameInput),
						"session experiment",
						m_strStatus))
				{
					m_bSequence = false;
				}
			}
		}
	}

	if (m_bExperimentActive && ImGui::CollapsingHeader("Sweep"))
	{
		const auto& fields = CRenderingProfileService::Experiment_Fields();

		if (ImGui::BeginCombo("변수", fields[m_iSweepField].id))
		{
			for (size_t i = 0; i < fields.size(); ++i)
			{
				if (ImGui::Selectable(fields[i].id, m_iSweepField == static_cast<int>(i)))
				{
					m_iSweepField = static_cast<int>(i);
					m_fSweepMinimum = static_cast<float>(fields[i].minimum);
					m_fSweepMaximum = static_cast<float>(fields[i].maximum);
				}
			}

			ImGui::EndCombo();
		}

		const auto& f = fields[m_iSweepField];

		if (!f.boolean && m_iSweepField != static_cast<int>(RENDERING_EXPERIMENT_FIELD::SSAO_SAMPLES) &&
			m_iSweepField != static_cast<int>(RENDERING_EXPERIMENT_FIELD::PCF_RADIUS) &&
			m_iSweepField != static_cast<int>(RENDERING_EXPERIMENT_FIELD::SSGI_SAMPLES) &&
			m_iSweepField != static_cast<int>(RENDERING_EXPERIMENT_FIELD::SSR_STEPS))
		{
			ImGui::DragFloat(
				"최솟값",
				&m_fSweepMinimum,
				static_cast<float>(f.step),
				static_cast<float>(f.minimum),
				static_cast<float>(f.maximum),
				"%.5g",
				ImGuiSliderFlags_AlwaysClamp);
			ImGui::DragFloat(
				"최댓값",
				&m_fSweepMaximum,
				static_cast<float>(f.step),
				static_cast<float>(f.minimum),
				static_cast<float>(f.maximum),
				"%.5g",
				ImGuiSliderFlags_AlwaysClamp);
			ImGui::SliderInt("단계 수", &m_iSweepSteps, 2, 9);
		}

		// 판단 3. 선택 필드 외에는 A를 유지합니다. bool은 0/1, SSAO는 4/8/12, PCF는 0/1/2, SSGI는 4/8/16, SSR은 16/32/64만 측정합니다. 각 값 준비→수집→GPU 회수 후 다음 값으로 이동하며 종료·취소 시 시작 전 A/B로 복원합니다.
		if (ImGui::Button("A 기준 + sweep 시작"))
		{
			Start_Sweep(profiler);
		}
	}

	ImGui::EndDisabled();

	if (m_bCapturing)
	{
		ImGui::Text(
			"%s | %s | 반복 %u / %u",
			m_bWarmup ? "준비 중" : "수집 / GPU 회수",
			m_strCaptureVariant.c_str(),
			m_iSequenceStep / 2u + 1u,
			m_bSequence ? m_iRepeatInput : 1u);

		if (ImGui::Button("측정 취소 (설정은 유지)"))
		{
			Cancel_Capture("Capture cancelled; completed runs preserved.");
		}
	}

	ImGui::TextWrapped("%s", m_strStatus.c_str());

	if (!m_strSaveStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strSaveStatus.c_str());
	}
	// 카메라·해상도·장면·Video·도구 창 표시·Profiler 상세 계측을 고정하세요. 동적 animation/Server gameplay를 고정 재생하지 않으므로 해당 장면 결과는 탐색 측정입니다. SSGI/SSR은 현재 화면의 marker3 MapPBR 수신용 공간 기법이며 temporal history·화면 밖 정보는 없습니다. 준비 프레임은 cache 안정화를 위한 사용자 정책입니다.
}

void CRenderingBenchmark::Render_RecipeSection()
{
	if (!ImGui::CollapsingHeader("단일 변수"))
	{
		return;
	}

	// 판단 1. recipe 선택만으로 설정을 바꾸지 않습니다. B 대체 버튼은 기존 B 조정을 A 기준의 한 변수로 명시적으로 교체합니다. sweep 준비는 범위만 설정합니다. 숫자는 비교 후보이며 측정 결과·추천 최적값이 아닙니다.
	if (ImGui::BeginCombo("실험 목표", ExperimentRecipes[m_iSelectedRecipe].Name))
	{
		for (int i = 0; i < static_cast<int>(std::size(ExperimentRecipes)); ++i)
		{
			if (ImGui::Selectable(ExperimentRecipes[i].Name, m_iSelectedRecipe == i))
			{
				m_iSelectedRecipe = i;
			}
		}

		ImGui::EndCombo();
	}

	const auto& recipe = ExperimentRecipes[m_iSelectedRecipe];
	const auto& field = CRenderingProfileService::Experiment_Fields()[static_cast<size_t>(recipe.Field)];
	ImGui::Text("변수: %s", field.id);
	RENDERING_EXPERIMENT_VALUES candidate;
	float low = 0, high = 0;
	string reason;
	const bool ready = Build_RecipeCandidate(
		recipe,
		m_ExperimentA,
		m_ExperimentA.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] != 0,
		candidate,
		low,
		high,
		reason);

	if (ready)
	{
		ImGui::Text(
			"A %.6g → B 후보 %.6g | sweep %.6g..%.6g (%d단계 / discrete는 허용값만)",
			m_ExperimentA.values[static_cast<size_t>(recipe.Field)],
			candidate.values[static_cast<size_t>(recipe.Field)],
			low,
			high,
			recipe.Steps);
	}
	else
	{
		ImGui::TextWrapped("준비 불가: %s", reason.c_str());
	}

	ImGui::BeginDisabled(!ready);

	// 판단 2. ‘B 적용’에 선택 입력이 들어온 프레임에만 Prepare_Recipe을 호출한다.
	if (ImGui::Button("B 적용##Recipe"))
	{
		Prepare_Recipe(true);
	}

	ImGui::SameLine();

	if (ImGui::Button("Sweep 준비"))
	{
		Prepare_Recipe(false);
	}

	ImGui::EndDisabled();
	// 준비 후 아래 현재 A/B 측정·AB/BA 반복 또는 단일 변수 sweep 시작을 사용합니다. 화질은 같은 카메라에서 직접 확인하고 반복 편차보다 작은 시간 차이는 결론을 유보하세요.
}

bool_t CRenderingBenchmark::Apply_PresentationStage(int stage, CRenderingProfileService& profiles)
{
	return Prepare_PresentationPair(stage, profiles);
}

// false 값을 m_bKeepMathLabHidden에 기록한다. Apply_ComparisonPair에 base, candidate를 인자로 전달한다.
bool_t CRenderingBenchmark::Prepare_QuickComparison(CRenderingProfileService& profiles, bool_t qualitySuiteBase)
{
	const bool wasActive = m_bExperimentActive;

	// 판단 1. BuildQualitySuiteCandidate 호출은 Start_SessionExperiment 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을
	// 모두 끝낸 것으로 처리할 수 없다.
	if (!Start_SessionExperiment(profiles))
	{
		return false;
	}

	auto base = m_ExperimentOriginal;
	const auto& selected = QuickTechniques[m_iQuickTechnique];
	const auto found = std::find_if(
		std::begin(ExperimentRecipes),
		std::end(ExperimentRecipes),
		[&](const auto& recipe)
		{
			return string_view(recipe.Id) == selected.Recipe;
		});
	RENDERING_EXPERIMENT_VALUES candidate;
	float low = 0, high = 0;
	const bool ready = (!qualitySuiteBase || BuildQualitySuiteCandidate(m_ExperimentOriginal, base, m_strStatus)) &&
					   found != std::end(ExperimentRecipes) &&
					   BuildTechniquePair(*found, base, base, candidate, low, high, m_strStatus);

	if (!ready || !Apply_ComparisonPair(base, candidate))
	{
		if (!wasActive)
		{
			const string reason = m_strStatus;

			End_Experiment();
			m_strStatus = reason;
		}

		return false;
	}

	m_iPresentationStage = -1;
	m_iSelectedRecipe = m_iPreparedRecipe = static_cast<int>(found - std::begin(ExperimentRecipes));
	m_iSweepField = static_cast<int>(found->Field);
	m_fSweepMinimum = low;
	m_fSweepMaximum = high;
	m_iSweepSteps = found->Steps;

	const string rowId = string(qualitySuiteBase ? "quality-base." : "original-base.") + found->Id;
	std::snprintf(m_LabelBuffer.data(), m_LabelBuffer.size(), "%s", rowId.c_str());
	Mark_PreparedComparison(rowId);
	m_bKeepMathLabHidden = false;
	m_strMathLabExperimentId.clear();
	m_strQuickInputSaveStatus.clear();
	m_strStatus = qualitySuiteBase
					  ? "A는 품질 확장 후보, B는 그 안의 한 기법만 바꾼 설정입니다. 종료하면 시작 화면으로 복원합니다."
					  : "기법 A/B 준비 완료.";

	return true;
}

// Apply_ComparisonPair에 m_ExperimentOriginal, candidate를 인자로 전달한다.
bool_t CRenderingBenchmark::Prepare_QualitySuiteComparison(CRenderingProfileService& profiles)
{
	const bool wasActive = m_bExperimentActive;

	// 판단 1. m_iPresentationStage 갱신은 Start_SessionExperiment 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!Start_SessionExperiment(profiles))
	{
		return false;
	}

	RENDERING_EXPERIMENT_VALUES candidate;

	if (!BuildQualitySuiteCandidate(m_ExperimentOriginal, candidate, m_strStatus) ||
		!Apply_ComparisonPair(m_ExperimentOriginal, candidate))
	{
		if (!wasActive)
		{
			const string reason = m_strStatus;

			End_Experiment();
			m_strStatus = reason;
		}

		return false;
	}

	m_iPresentationStage = -1;
	m_iPreparedRecipe = -1;
	Mark_PreparedComparison(QualitySuiteRowId);
	std::snprintf(m_LabelBuffer.data(), m_LabelBuffer.size(), "%s", QualitySuiteRowId);
	m_strStatus =
		"A는 시작 화면, B는 DX11 품질 확장 후보입니다. 여러 기법의 합성 비교이며 측정된 우수성이나 UE5 전체 구현을 뜻하지 않습니다.";

	return true;
}

// base 값을 m_ExperimentA에 기록한다. ownership에 RenderingExperimentBit(static_cast<ExperimentField>(i)) 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
bool_t CRenderingBenchmark::Apply_ComparisonPair(
	const RENDERING_EXPERIMENT_VALUES& base, const RENDERING_EXPERIMENT_VALUES& candidate)
{
	if (!m_bExperimentActive || !m_pExperimentProfiles || m_bCapturing)
	{
		return false;
	}

	RENDERING_EXPERIMENT_MASK ownership{};

	for (size_t i = 0; i < RENDERING_EXPERIMENT_FIELD_COUNT; ++i)
	{
		if (base.values[i] != m_ExperimentOriginal.values[i] || candidate.values[i] != m_ExperimentOriginal.values[i])
		{
			ownership |= RenderingExperimentBit(static_cast<ExperimentField>(i));
		}
	}

	// Both variants own their differences from the immutable entry values. The
	// comparison mask itself still contains only A/B differences for measurement.
	// 판단 1. m_ExperimentA 갱신에 필요한 candidate의 조건을 먼저 확인한다.
	// !m_pExperimentProfiles->Set_ExperimentPreview(candidate,ownership,m_strStatus)인 경우에는 false를 반환한다.
	if (!m_pExperimentProfiles->Set_ExperimentPreview(candidate, ownership, m_strStatus))
	{
		return false;
	}

	if (base.values != m_ExperimentA.values)
	{
		// Generic captures also use the experiment identity to prevent comparing
		// different A baselines. Row-owned ABBA records retain their own IDs.
		static uint64_t revision = 0;

		m_strExperimentId = "experiment.pair." + std::to_string(GetCurrentProcessId()) + "." +
							std::to_string(GetTickCount64()) + "." + std::to_string(++revision);
	}

	m_ExperimentA = base;
	m_ExperimentB = candidate;
	m_bVariantB = true;
	m_iPreparedRecipe = -1;

	return true;
}

// recipe.Steps 값을 m_iSweepSteps에 대응시켜 기록한다.
bool_t CRenderingBenchmark::Prepare_Recipe(bool_t replaceB)
{
	if (!m_bExperimentActive || m_bCapturing || !m_pExperimentProfiles)
	{
		m_strStatus = "먼저 현재 품질을 A로 보관하고 세션 실험을 시작하세요.";
		return false;
	}

	const auto& recipe = ExperimentRecipes[m_iSelectedRecipe];
	RENDERING_EXPERIMENT_VALUES candidate;
	float low = 0, high = 0;

	// 판단 1. m_iPresentationStage 갱신은 Build_RecipeCandidate 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!Build_RecipeCandidate(
			recipe,
			m_ExperimentA,
			m_ExperimentA.values[static_cast<size_t>(ExperimentField::SOURCE_MATERIALS)] != 0,
			candidate,
			low,
			high,
			m_strStatus))
	{
		return false;
	}

	if (replaceB)
	{
		// Stage through the existing owner before changing any UI draft. Rejection
		// preserves the previous B and its active renderer preview.
		if (!m_pExperimentProfiles->Set_ExperimentPreview(
				candidate,
				RenderingExperimentBit(recipe.Field) | Experiment_BaselineMask(),
				m_strStatus))
		{
			return false;
		}

		m_ExperimentB = candidate;
		m_bVariantB = true;
	}

	m_iPresentationStage = -1;
	m_iPreparedRecipe = m_iSelectedRecipe;
	m_iSweepField = static_cast<int>(recipe.Field);
	m_fSweepMinimum = low;
	m_fSweepMaximum = high;
	m_iSweepSteps = recipe.Steps;
	std::snprintf(m_LabelBuffer.data(), m_LabelBuffer.size(), "%s", recipe.Id);

	if (replaceB)
	{
		Mark_PreparedComparison(recipe.Id);
	}

	m_strStatus =
		replaceB
			? "A는 보존하고 기존 B를 한 변수 후보로 대체했습니다. 다음 완전한 프레임에 적용합니다."
			: "선택 recipe의 단일 변수 sweep 범위를 준비했습니다. B와 현재 화면은 유지합니다. 아래 sweep 시작으로 측정하세요.";

	return true;
}

// 입력 profiles를 Prepare_OptimizationPair에 전달한다.
bool_t CRenderingBenchmark::Prepare_RecipeById(const char* recipeId, CRenderingProfileService& profiles)
{
	if (!recipeId)
	{
		return false;
	}

	const auto found = std::find_if(
		std::begin(ExperimentRecipes),
		std::end(ExperimentRecipes),
		[recipeId](const auto& recipe)
		{
			return string_view(recipe.Id) == recipeId;
		});

	if (found == std::end(ExperimentRecipes))
	{
		m_strStatus = "이 기법에는 연결된 실험 recipe가 없습니다. 현재 A/B를 유지합니다.";
		return false;
	}

	if (string_view(found->Id).starts_with("optimization."))
	{
		return Prepare_OptimizationPair(static_cast<size_t>(found - std::begin(ExperimentRecipes)), profiles);
	}

	const bool wasActive = m_bExperimentActive;

	// 판단 1. m_iSelectedRecipe 갱신은 Start_SessionExperiment 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!Start_SessionExperiment(profiles))
	{
		return false;
	}

	const int previous = m_iSelectedRecipe;

	m_iSelectedRecipe = static_cast<int>(found - std::begin(ExperimentRecipes));

	if (Prepare_Recipe(true))
	{
		return true;
	}

	m_iSelectedRecipe = previous;

	if (!wasActive)
	{
		const string reason = m_strStatus;

		End_Experiment();
		m_strStatus = reason;
	}

	return false;
}

// m_bCapturing 조건이 켜진 경우 또는 m_bExperimentActive 조건이 켜진 경우 false를 반환한다. true 값을 m_bExperimentActive에 기록한다.
bool_t CRenderingBenchmark::Start_Experiment(CRenderingProfileService& profiles)
{
	if (m_bCapturing || m_bExperimentActive)
	{
		return false;
	}

	m_ExperimentOriginal = m_ExperimentA = m_ExperimentB = CRenderingProfileService::Read_ExperimentValues();
	m_iPreparedRecipe = -1;

	// 판단 1. m_pExperimentProfiles 갱신에 필요한 profiles의 조건을 먼저 확인한다.
	// !profiles.Set_ExperimentPreview(m_ExperimentA,0u,m_strStatus)인 경우에는 false를 반환한다.
	if (!profiles.Set_ExperimentPreview(m_ExperimentA, 0u, m_strStatus))
	{
		return false;
	}

	m_pExperimentProfiles = &profiles;
	m_bExperimentActive = true;
	m_bVariantB = false;
	m_iExperimentProfileGeneration = profiles.Get_ProfileGeneration();
	m_iExperimentLevel = Engine::CGameInstance::Get().Get_CurrentLevelID();
	m_strExperimentOwner = profiles.Get_ActiveProfileId() + " / " + profiles.Get_AppliedEnvironmentRegionId();
	static uint64_t sequence = 0;

	m_strExperimentId = "experiment." + std::to_string(GetCurrentProcessId()) + "." + std::to_string(GetTickCount64()) +
						"." + std::to_string(++sequence);
	Reset_ComparisonRows();

	return true;
}

// variantB 값을 m_bVariantB에 기록한다. m_pExperimentProfiles->Set_ExperimentPreview에 m_strStatus를 인자로 전달한다.
bool_t CRenderingBenchmark::Apply_ExperimentVariant(bool_t variantB)
{
	// 판단 1. m_bVariantB 갱신에 필요한 m_pExperimentProfiles의 조건을 먼저 확인한다. !m_bExperimentActive ||
	// !m_pExperimentProfiles인 경우에는 false를 반환한다.
	if (!m_bExperimentActive || !m_pExperimentProfiles)
	{
		return false;
	}

	if (!m_pExperimentProfiles->Set_ExperimentPreview(
			variantB ? m_ExperimentB : m_ExperimentA,
			Experiment_FieldMask() | Experiment_BaselineMask(),
			m_strStatus))
	{
		return false;
	}

	m_bVariantB = variantB;

	if (!m_strPreparedComparisonRowId.empty() && !m_bSweep &&
		(!SameComparisonValues(m_PreparedComparisonA, m_ExperimentA) ||
		 !SameComparisonValues(m_PreparedComparisonB, m_ExperimentB)))
	{
		Reset_ComparisonRows();
	}

	return true;
}

// false 값을 m_bKeepMathLabHidden에 기록한다. Cancel_Capture에 false를 인자로 전달한다.
void CRenderingBenchmark::End_Experiment()
{
	m_bKeepMathLabHidden = false;
	Cancel_Capture("Session experiment ended. Completed runs remain available.", false);

	// 판단 1. m_bExperimentActive 갱신에 필요한 m_pExperimentProfiles의 조건을 먼저 확인한다. m_pExperimentProfiles &&
	// !m_pExperimentProfiles->Clear_ExperimentPreview(m_strStatus)인 경우에는 이 호출을 끝낸다.
	if (m_pExperimentProfiles && !m_pExperimentProfiles->Clear_ExperimentPreview(m_strStatus))
	{
		return;
	}

	m_bExperimentActive = false;
	m_pExperimentProfiles = nullptr;
	m_iPresentationStage = -1;
	m_bDirectPreview = false;
	m_bKeepDirectHidden = false;
	m_iDirectFields = {};
	Reset_ComparisonRows();
}

// false 값을 m_bSequence에 기록한다. Apply_ExperimentVariant에 m_bComparisonRestoreVariantB를 인자로 전달한다.
void CRenderingBenchmark::Finish_Sequence()
{
	// 판단 1. 측정을 위해 잠시 활성화한 프로파일러만 종료 시 복원한다. 사용자가 측정 전부터 켜 둔 상태를 존중한다.
	if (m_pCaptureProfiler && !m_bProfilerWasEnabled && m_pCaptureProfiler->Is_Enabled())
	{
		m_pCaptureProfiler->Set_Enabled(false);
	}

	m_pCaptureProfiler = nullptr; // A completed run no longer owns a later F7 capture.
	m_bSequence = false;
	m_bEvidenceDrain = false;

	if (m_bComparisonMeasurement)
	{
		const auto found = m_ComparisonRows.find(m_strMeasurementRowId);

		if (found != m_ComparisonRows.end() && found->second.measurementId == m_strMeasurementId)
		{
			size_t completed = 0;

			for (const auto& run : m_Runs)
			{
				if (run.strMeasurementId == m_strMeasurementId)
				{
					++completed;
				}
			}

			if (completed != 4 || !m_bConditionsStable)
			{
				found->second.failure = m_strFailureReason.empty() ? m_strStatus : m_strFailureReason;
			}
		}

		m_bComparisonMeasurement = false;

		const string previousStatus = m_strStatus;

		if (m_bExperimentActive && m_pExperimentProfiles && m_pExperimentProfiles->Has_ExperimentPreview() &&
			Apply_ExperimentVariant(m_bComparisonRestoreVariantB))
		{
			m_strStatus = previousStatus;
		}

		m_strMeasurementId.clear();
		m_strMeasurementRowId.clear();
	}

	if (m_bSweep)
	{
		m_bSweep = false;
		m_ExperimentB = m_PreSweepB;

		const string previousStatus = m_strStatus;

		if (m_bExperimentActive && m_pExperimentProfiles && m_pExperimentProfiles->Has_ExperimentPreview() &&
			Apply_ExperimentVariant(m_bSweepRestoreVariantB))
		{
			m_strStatus = previousStatus;
		}
	}
}

// points의 내용을 m_SweepPoints로 이동해 보관한다. profiler의 Is_Enabled 결과를 m_bSequenceProfilerWasEnabled에 기록한다.
bool_t CRenderingBenchmark::Start_Sweep(Engine::CProfiler* profiler)
{
	// 판단 1. profiler의 멤버 Is_Enabled에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!profiler || !m_bExperimentActive || m_bCapturing)
	{
		return false;
	}

	const auto& info = CRenderingProfileService::Experiment_Fields()[m_iSweepField];
	vector<double> points;

	if (info.boolean)
	{
		points = {0, 1};
	}
	else if (m_iSweepField == static_cast<int>(RENDERING_EXPERIMENT_FIELD::SSAO_SAMPLES))
	{
		points = {4, 8, 12};
	}
	else if (m_iSweepField == static_cast<int>(RENDERING_EXPERIMENT_FIELD::PCF_RADIUS))
	{
		points = {0, 1, 2};
	}
	else if (m_iSweepField == static_cast<int>(RENDERING_EXPERIMENT_FIELD::TEXTURE_MIN_MIP))
	{
		points = {0, 1, 2, 3};
	}
	else if (m_iSweepField == static_cast<int>(RENDERING_EXPERIMENT_FIELD::SSGI_SAMPLES))
	{
		points = {4, 8, 16};
	}
	else if (m_iSweepField == static_cast<int>(RENDERING_EXPERIMENT_FIELD::SSR_STEPS))
	{
		points = {16, 32, 64};
	}
	else
	{
		// 판단 2. m_fSweepMinimum가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(m_fSweepMinimum) || !std::isfinite(m_fSweepMaximum) || m_fSweepMinimum >= m_fSweepMaximum ||
			m_iSweepSteps < 2 || m_iSweepSteps > 9)
		{
			m_strStatus = "Sweep requires finite minimum < maximum and 2..9 steps.";
			return false;
		}

		for (int i = 0; i < m_iSweepSteps; ++i)
		{
			points.push_back(
				static_cast<float>(m_fSweepMinimum + (m_fSweepMaximum - m_fSweepMinimum) * i / (m_iSweepSteps - 1)));
		}
	}

	for (double point : points)
	{
		auto candidate = m_ExperimentA;
		candidate.values[m_iSweepField] = point;

		if (!CRenderingProfileService::Validate_ExperimentValues(candidate, m_strStatus))
		{
			return false;
		}
	}

	m_SweepPoints = std::move(points);
	m_PreSweepB = m_ExperimentB;
	m_bSweepRestoreVariantB = m_bVariantB;
	m_bSweep = true;
	m_bSequence = true;
	m_iSequenceStep = 0;
	m_iSequenceTotal = 1u + static_cast<uint32_t>(m_SweepPoints.size());
	m_bSequenceProfilerWasEnabled = profiler->Is_Enabled();
	m_bProfilerWasEnabled = m_bSequenceProfilerWasEnabled;
	m_pCaptureProfiler = profiler;

	if (!Apply_ExperimentVariant(false) ||
		!Begin(profiler, m_LabelBuffer.data(), static_cast<uint32_t>(m_iFrameInput), "single-field sweep", m_strStatus))
	{
		Finish_Sequence();
		return false;
	}

	return true;
}

// 호출 위치 · CRenderingBenchmark::Shutdown
// m_pExperimentProfiles를 nullptr로 되돌린다.
void CRenderingBenchmark::Cancel_Capture(const string& reason, const bool restoreOptimization)
{
	if (m_bCapturing && m_pCaptureProfiler && m_pCaptureProfiler->Is_Enabled() && !m_bProfilerWasEnabled)
	{
		m_pCaptureProfiler->Set_Enabled(false);
	}

	m_bCapturing = false;
	m_bWarmup = false;
	m_strFailureReason = reason;
	m_strStatus = reason;
	Finish_Sequence();

	if (restoreOptimization && m_bOptimizationSession && m_bExperimentActive && m_pExperimentProfiles)
	{
		string restored;

		// 판단 1. m_pExperimentProfiles->Clear_ExperimentPreview(restored)에 따라 실행 대상이 갈린다. 이 조건이면
		// m_bExperimentActive 갱신을 수행하고 반대쪽은 m_strStatus 갱신을 수행한다.
		if (m_pExperimentProfiles->Clear_ExperimentPreview(restored))
		{
			m_bExperimentActive = false;
			m_pExperimentProfiles = nullptr;
			Reset_ComparisonRows();
			m_strStatus = reason + " 원래 설정으로 복원했습니다.";
		}
		else
		{
			m_strStatus = reason + " 복원 실패: " + restored;
		}
	}
}

// 호출 위치 · CRenderingBenchmark::Shutdown
// false 값을 m_bSaveQueued에 기록한다.
void CRenderingBenchmark::Queue_Save(const bool shutdown)
{
	if (m_SaveFuture.valid() || (!shutdown && m_RawExporter.IsSaving()))
	{
		m_bSaveQueued = true;
		return;
	}

	auto runs = m_Runs;
	const auto path = Make_DefaultPath();

	m_bSaveQueued = false;

	try
	{
		m_SaveFuture = std::async(
			std::launch::async,
			[runs = std::move(runs), path]()
			{
				SAVE_RESULT result;
				string error;
				result.ok = Save_Json(runs, path, error);
				result.message = result.ok ? "JSON 저장: " + path.string() : "JSON 저장 실패: " + error;
				return result;
			});
		m_strSaveStatus = "JSON 저장 중 (측정 thread와 분리)";
	}
	catch (const exception& error)
	{
		m_strSaveStatus = string("JSON 저장 시작 실패: ") + error.what();
	}
}

// 비동기 벤치마크 저장의 완료 여부를 확인해 결과나 오류를 도구의 저장 상태에 반영한다.
void CRenderingBenchmark::Poll_Save()
{
	if (!m_SaveFuture.valid())
	{
		if (m_bSaveQueued && !m_bCapturing && !m_bSequence)
		{
			Queue_Save();
		}

		return;
	}

	// 판단 1. 저장이 끝났는지를 0초 대기로 확인한다. 결과를 아직 받을 수 없는 프레임에는 디스크 작업을 기다리며 화면 처리를 멈추지 않는다.
	if (m_SaveFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
	{
		return;
	}

	try
	{
		m_strSaveStatus = m_SaveFuture.get().message;
	}
	catch (const exception& error)
	{
		m_strSaveStatus = string("JSON 저장 실패: ") + error.what();
	}

	if (m_bSaveQueued && !m_bCapturing && !m_bSequence)
	{
		Queue_Save();
	}
}

// m_bDirectPreview 조건이 켜진 경우 m_iDirectFields를 반환한다.
Client::RENDERING_EXPERIMENT_MASK CRenderingBenchmark::Experiment_FieldMask() const
{
	// 판단 1. mask에 RenderingExperimentBit(static_cast<ExperimentField>(i)) 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
	if (m_bDirectPreview)
	{
		return m_iDirectFields;
	}

	if (m_bSweep)
	{
		return RenderingExperimentBit(static_cast<ExperimentField>(m_iSweepField));
	}

	RENDERING_EXPERIMENT_MASK mask{};

	for (size_t i = 0; i < RENDERING_EXPERIMENT_FIELD_COUNT; ++i)
	{
		if (m_ExperimentA.values[i] != m_ExperimentB.values[i])
		{
			mask |= RenderingExperimentBit(static_cast<ExperimentField>(i));
		}
	}

	return mask;
}

Client::RENDERING_EXPERIMENT_MASK CRenderingBenchmark::Experiment_BaselineMask() const
{
	// 판단 1. mask에 RenderingExperimentBit(static_cast<ExperimentField>(i)) 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
	RENDERING_EXPERIMENT_MASK mask{};

	for (size_t i = 0; i < RENDERING_EXPERIMENT_FIELD_COUNT; ++i)
	{
		if (m_ExperimentA.values[i] != m_ExperimentOriginal.values[i])
		{
			mask |= RenderingExperimentBit(static_cast<ExperimentField>(i));
		}
	}

	return mask;
}

// false 값을 m_bVariantB에 기록한다. ownership에 RenderingExperimentBit(static_cast<ExperimentField>(i)) 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
bool_t CRenderingBenchmark::Adopt_BaselineFromB()
{
	// 판단 1. m_ExperimentA 갱신에 필요한 m_pExperimentProfiles의 조건을 먼저 확인한다. !m_bExperimentActive ||
	// m_bCapturing || !m_pExperimentProfiles인 경우에는 false를 반환한다.
	if (!m_bExperimentActive || m_bCapturing || !m_pExperimentProfiles)
	{
		return false;
	}

	RENDERING_EXPERIMENT_MASK ownership{};

	for (size_t i = 0; i < RENDERING_EXPERIMENT_FIELD_COUNT; ++i)
	{
		if (m_ExperimentB.values[i] != m_ExperimentOriginal.values[i])
		{
			ownership |= RenderingExperimentBit(static_cast<ExperimentField>(i));
		}
	}

	if (!m_pExperimentProfiles->Set_ExperimentPreview(m_ExperimentB, ownership, m_strStatus))
	{
		return false;
	}

	m_ExperimentA = m_ExperimentB;
	m_bVariantB = false;
	m_iPreparedRecipe = -1;
	m_iPresentationStage = -1;
	static uint64_t revision = 0;

	m_strExperimentId = "experiment.rebase." + std::to_string(GetCurrentProcessId()) + "." +
						std::to_string(GetTickCount64()) + "." + std::to_string(++revision);
	Reset_ComparisonRows();
	m_strStatus =
		"현재 B를 새 A로 채택했습니다. 새 실험 ID로 이전 기준 결과와 분리하며 종료 시 원래 장면으로 복원합니다.";

	return true;
}

// 화면의 “결과 JSON 저장” 항목의 입력 분기에서 Queue_Save를 호출해 편집 명령을 적용한다.
void CRenderingBenchmark::Render_Results()
{
	if (m_Runs.empty())
	{
		return;
	}

	ImGui::SeparatorText("이전 결과 비교 / 프레임 비용");
	ImGui::BeginDisabled(m_bCapturing || m_bSequence || m_RawExporter.IsSaving());

	// 판단 1. ‘결과 JSON 저장’에 선택 입력이 들어온 프레임에만 Queue_Save을 호출한다.
	if (ImGui::Button("결과 JSON 저장"))
	{
		Queue_Save();
	}

	ImGui::SameLine();

	if (ImGui::Button("목록 비우기"))
	{
		m_Runs.clear();
		m_iCompareFirst = m_iCompareSecond = -1;
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();

	const auto select = [&](const char* label, int& index)
	{
		const char* preview =
			index >= 0 && static_cast<size_t>(index) < m_Runs.size() ? m_Runs[index].strLabel.c_str() : "선택";

		if (ImGui::BeginCombo(label, preview))
		{
			for (size_t i = 0; i < m_Runs.size(); ++i)
			{
				const auto& r = m_Runs[i];
				const string name = std::to_string(i + 1) + ". " + r.strLabel + " [" + r.strVariant + "] #" +
									std::to_string(r.repetition);

				if (ImGui::Selectable(name.c_str(), index == static_cast<int>(i)))
				{
					index = static_cast<int>(i);
				}
			}

			ImGui::EndCombo();
		}
	};

	if (m_iCompareFirst < 0 && m_Runs.size() > 1)
	{
		m_iCompareFirst = static_cast<int>(m_Runs.size() - 2);
	}

	select("기준 결과", m_iCompareFirst);
	select("비교 결과", m_iCompareSecond);

	if (m_iCompareFirst >= 0 && m_iCompareSecond >= 0 && static_cast<size_t>(m_iCompareFirst) < m_Runs.size() &&
		static_cast<size_t>(m_iCompareSecond) < m_Runs.size())
	{
		const auto& a = m_Runs[m_iCompareFirst];
		const auto& b = m_Runs[m_iCompareSecond];
		const bool same = ComparisonRunsMatch(a, b);

		if (!same)
		{
			ImGui::TextWrapped("비교 제외: 공통 조건·독립 변수·실험 ID가 다르거나 수집 중 조건이 바뀌었습니다.");

			if (a.strExperimentId != b.strExperimentId)
			{
				ImGui::TextWrapped("experimentId: %s → %s", a.strExperimentId.c_str(), b.strExperimentId.c_str());
			}

			if (a.fieldMask != b.fieldMask)
			{
				ImGui::TextWrapped("선택 실험 변수 집합이 다릅니다. 두 run의 selectedFields를 확인하세요.");
			}

			const auto changes = ChangedConditionFields(a.commonConditionFields, b.commonConditionFields);
			size_t shown = 0;

			for (const auto& [name, value] : changes)
			{
				ImGui::TextWrapped("%s: %s", name.c_str(), value.c_str());

				if (++shown == 12)
				{
					break;
				}
			}

			if (changes.size() > shown)
			{
				ImGui::Text("추가 %zu개 조건 차이는 JSON named fields에 보관했습니다.", changes.size() - shown);
			}

			if (changes.empty() && a.strComparisonConditions != b.strComparisonConditions)
			{
				ImGui::TextWrapped("추가 raw 입력 차이: 이름 진단 범위 밖이며 같은 조건으로 간주하지 않습니다.");
			}
		}
		else
		{
			ImGui::Text(
				"비교 - 기준: CPU %+.3f ms | interval %+.3f ms | draw %+.0f | index %+.0f | mesh draw %+.0f",
				b.fCpuAvgMs - a.fCpuAvgMs,
				b.fIntervalAvgMs - a.fIntervalAvgMs,
				b.fDrawCallsAvg - a.fDrawCallsAvg,
				b.fIndicesAvg - a.fIndicesAvg,
				b.fMeshDrawsAvg - a.fMeshDrawsAvg);

			if (a.iGpuFrames == a.iFrames && b.iGpuFrames == b.iFrames)
			{
				ImGui::Text(
					"GPU %+.3f ms | GPU p99 %+.3f ms | PS 호출 %+.0f",
					b.fGpuAvgMs - a.fGpuAvgMs,
					b.fGpuP99Ms - a.fGpuP99Ms,
					b.fPsInvocationsAvg - a.fPsInvocationsAvg);
			}
			else
			{
				ImGui::TextDisabled("GPU 비교 불가: 유효 GPU 표본이 전체 프레임보다 적습니다.");
			}

			if ((a.iGpuScopeFrames != a.iFrames || b.iGpuScopeFrames != b.iFrames))
			{
				ImGui::TextDisabled("GPU 패스 비교 N/A: 상세 scope 표본이 불완전합니다.");
			}
			else if (ImGui::CollapsingHeader("GPU 패스별 비교 (부모/자식 중복 합산 금지)"))
			{
				map<string, pair<RENDERING_BENCHMARK_PASS, RENDERING_BENCHMARK_PASS>> rows;

				for (const auto& p : a.passes)
				{
					rows[p.name].first = p;
				}

				for (const auto& p : b.passes)
				{
					rows[p.name].second = p;
				}

				for (const auto& [name, p] : rows)
				{
					ImGui::Text(
						"%s | self %+.3f ms | 전체 %+.3f ms | draw %+.1f | index %+.0f",
						name.c_str(),
						p.second.selfMs - p.first.selfMs,
						p.second.inclusiveMs - p.first.inclusiveMs,
						p.second.drawCalls - p.first.drawCalls,
						p.second.indices - p.first.indices);
				}
			}

			if (a.iCpuScopeFrames == a.iFrames && b.iCpuScopeFrames == b.iFrames &&
				ImGui::CollapsingHeader("CPU scope 비교 (thread별 inclusive, 합산 금지)"))
			{
				map<string, pair<double, double>> rows;

				for (const auto& p : a.cpuPasses)
				{
					rows[p.name].first = p.inclusiveMs;
				}

				for (const auto& p : b.cpuPasses)
				{
					rows[p.name].second = p.inclusiveMs;
				}

				for (const auto& [name, p] : rows)
				{
					ImGui::Text("%s | %+.3f ms", name.c_str(), p.second - p.first);
				}
			}
		}
	}

	for (size_t i = 0; i < m_Runs.size(); ++i)
	{
		const auto& r = m_Runs[i];
		ImGui::PushID(static_cast<int>(i));

		const string title = std::to_string(i + 1) + ". " + r.strLabel + " [" + r.strVariant + "] " +
							 (r.bConditionsStable ? "입력 안정 (탐색)" : "조건 변경");

		if (ImGui::TreeNode(title.c_str()))
		{
			ImGui::Text(
				"CPU %u | GPU 유효 %u | pending %u | GPU 무효 %u | 준비 %u 프레임",
				r.iFrames,
				r.iGpuFrames,
				r.pendingGpuFrames,
				r.invalidGpuFrames,
				r.warmupFrames);
			ImGui::Text(
				"CPU 평균/중앙/p95/p99/max: %.3f / %.3f / %.3f / %.3f / %.3f ms",
				r.fCpuAvgMs,
				r.fCpuP50Ms,
				r.fCpuP95Ms,
				r.fCpuP99Ms,
				r.fCpuMaxMs);

			if (r.iGpuFrames)
			{
				ImGui::Text(
					"GPU 평균/중앙/p95/p99/max: %.3f / %.3f / %.3f / %.3f / %.3f ms",
					r.fGpuAvgMs,
					r.fGpuP50Ms,
					r.fGpuP95Ms,
					r.fGpuP99Ms,
					r.fGpuMaxMs);
			}
			else
			{
				ImGui::TextDisabled("GPU N/A (미지원·무효·대기)");
			}

			ImGui::Text(
				"interval 평균/중앙/p95/p99/max: %.3f / %.3f / %.3f / %.3f / %.3f ms (%u 표본)",
				r.fIntervalAvgMs,
				r.fIntervalP50Ms,
				r.fIntervalP95Ms,
				r.fIntervalP99Ms,
				r.fIntervalMaxMs,
				r.iIntervalFrames);

			if (r.fIntervalAvgMs > 0)
			{
				ImGui::Text(
					"관측 FPS %.2f | 목표 %.0f FPS / %.3f ms",
					1000.0 / r.fIntervalAvgMs,
					m_fTargetFps,
					1000.0 / m_fTargetFps);
			}

			ImGui::Text(
				"draw %.0f | mesh draw %.0f | 고유 mesh %.0f | instance %.0f | index %.0f",
				r.fDrawCallsAvg,
				r.fMeshDrawsAvg,
				r.fUniqueMeshesAvg,
				r.fInstancesAvg,
				r.fIndicesAvg);

			if (r.iGpuFrames)
			{
				ImGui::Text(
					"IA vertex / primitive / VS: %.0f / %.0f / %.0f (GPU 유효 %u 표본)",
					r.iaVerticesTotal / r.iGpuFrames,
					r.iaPrimitivesTotal / r.iGpuFrames,
					r.vsInvocationsTotal / r.iGpuFrames,
					r.iGpuFrames);
			}

			if (!r.applicability.empty())
			{
				ImGui::TextWrapped("%s", r.applicability.c_str());
			}

			if (!r.rawEvidenceStatus.empty())
			{
				ImGui::TextWrapped("원본 증거: %s", r.rawEvidenceStatus.c_str());
				ImGui::TextWrapped("%s", r.rawEvidencePath.c_str());
			}

			if (ImGui::TreeNode("이름 있는 counters · 프레임 평균 / 전체 합"))
			{
				for (size_t n = 0; n < r.counterTotals.size(); ++n)
				{
					if (r.counterTotals[n] != 0)
					{
						ImGui::Text(
							"%s: %.3f / %.0f",
							CProfilerCaptureIO::Counter_Name(n),
							r.counterTotals[n] / (std::max)(1u, r.iFrames),
							r.counterTotals[n]);
					}
				}

				ImGui::TreePop();
			}

			if (ImGui::TreeNode("CPU 작업 장부 · 프레임 평균 / 전체 ms / 호출 · 합산 금지"))
			{
				for (size_t n = 0; n < r.workTotals.size(); ++n)
				{
					if (r.workTotals[n].Calls)
					{
						ImGui::Text(
							"%s: %.3f / %.3f / %llu",
							Engine::CProfiler::Get_WorkName(static_cast<Engine::EProfilerWork>(n)),
							r.workTotals[n].CpuMs / (std::max)(1u, r.iFrames),
							r.workTotals[n].CpuMs,
							static_cast<unsigned long long>(r.workTotals[n].Calls));
					}
				}

				ImGui::TreePop();
			}

			ImGui::Text(
				"scope 누락 CPU %llu / GPU %llu",
				static_cast<unsigned long long>(r.droppedCpuScopes),
				static_cast<unsigned long long>(r.droppedGpuScopes));

			if (!r.strRecipeId.empty())
			{
				ImGui::TextWrapped("recipe %s: %s", r.strRecipeId.c_str(), r.strExperimentGoal.c_str());
				ImGui::TextWrapped("관찰: %s", r.strMetricGuide.c_str());
				ImGui::TextWrapped("해석: %s", r.strConfidence.c_str());
			}

			if (!r.strFailureReason.empty())
			{
				ImGui::TextWrapped("%s", r.strFailureReason.c_str());
			}

			size_t changesShown = 0;

			for (const auto& [name, value] : r.changedConditionFields)
			{
				ImGui::TextWrapped("%s: %s", name.c_str(), value.c_str());

				if (++changesShown == 12)
				{
					break;
				}
			}

			if (r.changedConditionFields.size() > changesShown)
			{
				ImGui::Text(
					"추가 %zu개 조건 변경은 JSON에서 확인합니다.",
					r.changedConditionFields.size() - changesShown);
			}

			const auto& fields = CRenderingProfileService::Experiment_Fields();

			for (size_t n = 0; n < fields.size(); ++n)
			{
				if (r.fieldMask & (RenderingExperimentBit(static_cast<ExperimentField>(n))))
				{
					ImGui::Text("%s = %.6g", fields[n].id, r.appliedValues.values[n]);
				}
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}
}

// 호출 위치 · CRenderingBenchmark::Render_PresentationSection
bool_t CRenderingBenchmark::Render_RestorationSection(CRenderingProfileService& Profiles, const bool_t compact)
{
	Update_RestorationPreview(Profiles, true);

	if (!ImGui::CollapsingHeader("이전 저장 장면 설정 (고급)"))
	{
		return false;
	}

	if (!compact)
	{
		ImGui::SeparatorText("Rendering restoration");
	}

	const auto& game = Engine::CGameInstance::Get();

	const char* beforeId = nullptr;
	const char* restoredId = nullptr;

	switch (static_cast<LEVEL>(game.Get_CurrentLevelID()))
	{
	case LEVEL::BERN:
		beforeId = "scene.bern.before-restoration.v1";
		restoredId = "scene.bern.source-rendering.v1";
		break;
	case LEVEL::CHARACTER_SELECT:
		beforeId = "scene.character-select.before-restoration.v1";
		restoredId = "scene.character-select.source-rendering.v1";
		break;
	case LEVEL::VALTAN_ARENA:
		beforeId = "scene.valtan.before-restoration.v1";
		restoredId = "scene.valtan.source-rendering.v1";
		break;
	case LEVEL::KOUKUSAYDON_ARENA:
		beforeId = "scene.koukusaydon.before-restoration.v1";
		restoredId = "scene.koukusaydon.source-rendering.v1";
		break;
	default:
		break;
	}

	bool_t changed = false;

	// 판단 1. 복원 탭은 실제 저장된 before 프로필을 노출한다. 기법 A/B를 먼저 복원해야
	// 비교 중인 값이 진입 설정으로 잘못 보관되지 않는다. 실패하면 기존 owner를 유지한다.
	if (compact)
	{
		const bool beforeActive = beforeId && Profiles.Get_ActiveProfileId() == beforeId;
		const bool otherPreview = m_bPixelDiagnosticsActive || Profiles.Get_ComparisonOptions().bActive;
		ImGui::BeginDisabled(
			m_bCapturing || otherPreview || !beforeId || !Profiles.Has_Profile(beforeId ? beforeId : "") ||
			beforeActive);

		if (ImGui::Button("9월 저장 장면 설정"))
		{
			if (m_bExperimentActive)
			{
				End_Experiment();
			}

			if (!m_bExperimentActive)
			{
				changed = Activate_RestorationProfile(Profiles, beforeId);
				m_strStatus = changed ? "복원 전 장면 설정." : m_strRestorationStatus;
			}
		}

		ImGui::EndDisabled();

		// 판단 1-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"%s",
				otherPreview ? "기존 픽셀/설정 비교를 종료하세요."
							 : (beforeId ? beforeId : "이 장면에는 복원 전 프로필이 없습니다."));
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(m_bCapturing || (!m_bExperimentActive && m_strRestorationLastProfileId.empty()));

		if (ImGui::Button("현재 화면"))
		{
			if (m_bExperimentActive)
			{
				End_Experiment();
				changed = !m_bExperimentActive;
			}
			else
			{
				changed = Return_ToEntryProfile(Profiles);

				if (!changed)
				{
					m_strStatus = m_strRestorationStatus;
				}
			}

			if (changed)
			{
				m_strStatus = "시작할 때의 설정으로 복귀했습니다.";
			}
		}

		ImGui::EndDisabled();

		if (beforeActive)
		{
			ImGui::TextDisabled("9월 저장 장면 설정 적용 중");
		}

		return changed;
	}

	if (auto* arena = CLevel_KoukuSaydonArena::Get_Active();
		arena && game.Get_CurrentLevelID() == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		// CRenderingBenchmark::Render_RestorationSection의 areaProfiles 표에서 한 행을 구성한다. label, id를 같은 행에서 읽는다.
		struct AREA_PROFILE final
		{
			const char* label;
			const char* id;
		};
		static constexpr AREA_PROFILE areaProfiles[] = {
			{"Start area - source", "scene.koukusaydon.compare.start.v1"},
			{"Gate 1 - source LUT02", "scene.koukusaydon.compare.gate1.v1"},
			{"Gate 2 - source", "scene.koukusaydon.compare.gate2.v1"},
			{"Gate 3 - source LUT01", "scene.koukusaydon.compare.gate3.v1"},
			{"Card maze - current baseline", "scene.koukusaydon.compare.card-maze.v1"}};
		const char* areaLabel = "Current scene";

		for (const auto& item : areaProfiles)
		{
			if (Profiles.Get_ActiveProfileId() == item.id)
			{
				areaLabel = item.label;
			}
		}

		ImGui::BeginDisabled(m_bCapturing);

		// 판단 2. ‘Kouku area profile’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Kouku area profile", areaLabel))
		{
			for (const auto& item : areaProfiles)
			{
				const bool available = Profiles.Has_Profile(item.id);
				ImGui::BeginDisabled(!available);

				if (ImGui::Selectable(item.label, Profiles.Get_ActiveProfileId() == item.id))
				{
					changed = Activate_RestorationProfile(Profiles, item.id) || changed;
				}

				ImGui::EndDisabled();

				// 판단 2-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (!available && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("This comparison profile has not been published.");
				}
			}

			ImGui::EndCombo();
		}

		ImGui::EndDisabled();

		// Applies a fixed area look to this view. Player position and raid state stay where they are. Card maze keeps its current baseline.
		int selection = static_cast<int>(arena->Get_MapLightComparison());
		ImGui::BeginDisabled(m_bCapturing);

		if (ImGui::Combo(
				"Map light comparison",
				&selection,
				"Current authored lights\0Imported source lights (2026-09-11)\0Map lights off\0"))
		{
			changed = arena->Set_MapLightComparison(
				static_cast<CLevel_KoukuSaydonArena::MAP_LIGHT_COMPARISON>(selection),
				m_strRestorationStatus);
		}

		ImGui::EndDisabled();
		// Source comparison uses 115 imported local lights with current receiver routing and gate placement. Scene and Effect lights remain active.
		// This session choice preserves authored lights. Closing this workbench restores them. Compare tone and grading with the profiles below.
	}

	if (beforeId)
	{
		const bool beforeAvailable = Profiles.Has_Profile(beforeId);
		const bool restoredAvailable = Profiles.Has_Profile(restoredId);
		const bool beforeActive = Profiles.Get_ActiveProfileId() == beforeId;
		const bool restoredActive = Profiles.Get_ActiveProfileId() == restoredId;
		const bool canReturnFromBefore = beforeActive && !m_strRestorationEntryProfileId.empty();
		ImGui::BeginDisabled(m_bCapturing || (canReturnFromBefore ? false : !beforeAvailable || beforeActive));

		if (ImGui::Button(canReturnFromBefore ? "Return from before-restoration.v1" : "before-restoration.v1"))
		{
			changed = (canReturnFromBefore ? Return_ToEntryProfile(Profiles)
										   : Activate_RestorationProfile(Profiles, beforeId)) ||
					  changed;
		}

		ImGui::EndDisabled();

		// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("%s", canReturnFromBefore ? m_strRestorationEntryProfileId.c_str() : beforeId);
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(m_bCapturing || !restoredAvailable || restoredActive);

		if (ImGui::Button(restoredActive ? "Restored source profile (active)" : "Restored source profile"))
		{
			changed = Activate_RestorationProfile(Profiles, restoredId) || changed;
		}

		ImGui::EndDisabled();

		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("%s", restoredId);
		}

		ImGui::TextWrapped("Baseline%s: %s", beforeActive ? " (active)" : "", beforeId);
		ImGui::TextWrapped("Restored profile: %s", restoredId);

		// Switches saved scene lighting, environment, shadow, fog and post-process settings. Material equations and render passes keep the current code; map-light placements and Effect data keep their current assets.
		if (Profiles.Get_ComparisonOptions().bActive)
		{
			ImGui::TextDisabled("Live comparison active");
		}

		if (!beforeAvailable || !restoredAvailable)
		{
			ImGui::TextDisabled("Profile unavailable");
		}
	}
	else
	{
		ImGui::TextDisabled("Before profile unavailable");
	}

	const auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const bool lightsCompared =
		arena && arena->Get_MapLightComparison() != CLevel_KoukuSaydonArena::MAP_LIGHT_COMPARISON::CURRENT;

	ImGui::BeginDisabled(m_bCapturing || (m_strRestorationLastProfileId.empty() && !lightsCompared));

	if (ImGui::Button("Return to entry"))
	{
		changed = Return_ToEntryProfile(Profiles) || changed;
	}

	ImGui::EndDisabled();

	if (!m_strRestorationEntryProfileId.empty())
	{
		ImGui::TextWrapped("Entry profile: %s", m_strRestorationEntryProfileId.c_str());
	}

	ImGui::TextWrapped("Active profile: %s", Profiles.Get_ActiveProfileId().c_str());

	const auto& regionId = Profiles.Get_AppliedEnvironmentRegionId();
	ImGui::TextWrapped(
		"Camera environment: %s",
		regionId.empty() ? "fixed profile (no region override)" : regionId.c_str());

	if (const auto* camera = Engine::CGameInstance::Get().Get_CamPosition())
	{
		ImGui::Text("Camera XYZ %.3f / %.3f / %.3f", camera->x, camera->y, camera->z);
	}

	const auto quality = game.Get_RenderQualitySettings();
	const auto fog = game.Get_HeightFogSettings();
	ImGui::Text(
		"Exposure %.4f | Bloom %s: %.4f",
		quality.fExposure,
		quality.bBloomEnabled ? "on" : "off",
		quality.fBloomIntensity);
	ImGui::Text("Bloom threshold %.4f | Desaturation %.4f", quality.fBloomThreshold, quality.fSceneDesaturation);

	const auto& source = quality.SourcePostProcess;
	ImGui::Text("Tone mapping: %s", source.bEnabled ? "Source UE3 customizable" : "Hable");

	if (source.bEnabled)
	{
		ImGui::Text(
			"Source tone scale %.4f | range %.4f | toe %.4f | desaturation %.4f",
			source.fToneScale,
			source.fToneRange,
			source.fToneToe,
			source.fDesaturation);

		for (const auto& layer : source.LutLayers)
		{
			ImGui::TextWrapped("LUT %.3f: %s", layer.fWeight, layer.pLut ? layer.pLut->strAssetId.c_str() : "neutral");
		}
	}

	ImGui::Text("Bloom tint RGB %.3f / %.3f / %.3f", quality.vBloomTint.x, quality.vBloomTint.y, quality.vBloomTint.z);
	ImGui::Text(
		"Fog %s (%s) | density %.5f",
		fog.bEnabled ? "on" : "off",
		fog.bSourceExponential ? "source exponential" : "project height",
		fog.fDensity);

	for (const auto& light : game.Get_SceneLights())
	{
		if (light.eType != Engine::LIGHT::DIRECTIONAL)
		{
			continue;
		}

		ImGui::Text("Directional RGB %.3f / %.3f / %.3f", light.vDiffuse.x, light.vDiffuse.y, light.vDiffuse.z);
		ImGui::Text("Ambient RGB %.3f / %.3f / %.3f", light.vAmbient.x, light.vAmbient.y, light.vAmbient.z);
		ImGui::Text(
			"Directional specular RGB %.3f / %.3f / %.3f",
			light.vSpecular.x,
			light.vSpecular.y,
			light.vSpecular.z);
		break;
	}

	ImGui::TextWrapped("%s", m_strRestorationStatus.c_str());
	// Native inputs: recovered scene lights, baked RNM and source fog where verified. Receiver separation remains part of the map.
	// Source profiles use the recovered tone curve and LUT grading when enabled. Other profiles retain their saved tone mapping.
	// Bloom kernel, DOF, light shafts and map effects have separate restoration scopes; this comparison does not certify the whole scene.
	ImGui::TextDisabled("Session only. No automatic Save or Publish. Profile switching is locked during capture.");

	return changed;
}

// “Pipeline view” 편집 컨트롤을 view에 연결해 입력값이 바뀐 프레임에 반영한다.
bool_t CRenderingBenchmark::Render_PixelInputs()
{
	auto& game = Engine::CGameInstance::Get();

	auto settings = game.Get_MaterialRenderSettings();
	ImGui::SeparatorText("Pixel rendering inputs");

	// Compare the whole scene first, then inspect a material contribution. Values below are the active shader inputs; textures still vary per pixel.
	static constexpr const char* views[] = {
		"Final image",
		"Material base color",
		"Material normal",
		"Direct specular",
		"Reflection texture delta",
		"PBR roughness",
		"PBR metallic",
		"PBR material AO",
		"PBR baked diffuse (RNM)",
		"PBR environment specular",
		"PBR diffuse light (direct + unbaked ambient)",
		"Whole scene: HDR before final tone",
		"Whole scene: tone before grading",
		"Whole scene: grading before FXAA",
		"PBR cube diffuse sky (project approximation)"};
	static_assert(std::size(views) == static_cast<size_t>(Engine::MATERIAL_DEBUG_VIEW::END));
	ImGui::BeginDisabled(m_bCapturing);
	int view = static_cast<int>(settings.eDebugView);
	bool changed = ImGui::Combo("Pipeline view", &view, views, static_cast<int>(std::size(views)));
	settings.eDebugView = static_cast<Engine::MATERIAL_DEBUG_VIEW>(view);
	changed |= ImGui::Checkbox("Recovered material equations", &settings.bUseSourceMaterials);

	// Whole-scene views include characters and background. HDR uses one RGB scale for display; tone and grading views use the current scene settings. These are stage comparisons, not color-corrected presets.
	// PBR contribution only. Other material families appear black. RNM and environment views precede screen AO and moving-caster shadow modulation.

	// 판단 1. ‘PBR contribution comparison’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::CollapsingHeader("PBR contribution comparison", ImGuiTreeNodeFlags_DefaultOpen))
	{
		changed |= ImGui::Checkbox("Enable comparison in this Level", &settings.MapPBR.bEnabled);
		settings.MapPBR.iLevel = game.Get_CurrentLevelID();
		ImGui::BeginDisabled(!settings.MapPBR.bEnabled || !settings.bUseSourceMaterials);
		auto& gains = settings.MapPBR.vContributionScale;
		auto& surface = settings.MapPBR.vSurfaceParameters;
		changed |= ImGui::SliderFloat(
			"Diffuse lighting contribution",
			&gains.x,
			0.f,
			4.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		changed |= ImGui::SliderFloat(
			"Direct specular contribution",
			&gains.y,
			0.f,
			4.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		changed |= ImGui::SliderFloat(
			"Baked diffuse contribution (RNM)",
			&gains.z,
			0.f,
			4.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		changed |= ImGui::SliderFloat(
			"Environment specular contribution",
			&gains.w,
			0.f,
			4.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);

		const bool nativeIndirect = game.Get_RenderEnvironment().bUseSourcePBRIndirect;
		ImGui::BeginDisabled(nativeIndirect);
		changed |= ImGui::SliderFloat(
			"Cube diffuse sky contribution",
			&settings.MapPBR.fCubeDiffuseScale,
			0.f,
			4.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::EndDisabled();

		if (nativeIndirect)
		{
			ImGui::TextDisabled("Cube diffuse: 미사용");
		}

		changed |= ImGui::SliderFloat(
			"Normal strength multiplier",
			&surface.x,
			0.f,
			4.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		changed |= ImGui::SliderFloat("Roughness offset", &surface.y, -1.f, 1.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
		bool legacy = surface.z != 0.f;

		// 판단 1-1. ‘Compare previous RNM without energy split’의 값이 실제로 바뀐 경우에만 surface.z에 legacy ? 1.f : 0.f
		// 값을 저장한다.
		if (ImGui::Checkbox("Compare previous RNM without energy split", &legacy))
		{
			surface.z = legacy ? 1.f : 0.f;
			changed = true;
		}

		ImGui::EndDisabled();

		if (ImGui::Button("Reset pixel comparison"))
		{
			settings = m_bPixelDiagnosticsActive ? m_PixelEntrySettings : Engine::MATERIAL_RENDER_SETTINGS{};
			changed = true;
		}

		// These controls affect supported PBR map receivers; source character shaders keep their own equations. Native SH and hemisphere inputs use the existing source-indirect path where authored. Missing inputs are not synthesized by these sliders.
		const auto sky = game.Get_RenderEnvironment();
		ImGui::Text("Cube diffuse sky profile intensity: %.3f", sky.fDiffuseIntensity);
		// Project cube diffuse uses the scene RGBM cube projection before fog with material/screen AO. It is a separate approximation and is inactive while native source PBR indirect is ON. Its contribution slider does not control native SH or hemisphere lighting.
	}

	ImGui::EndDisabled();

	if (changed)
	{
		const auto previous = game.Get_MaterialRenderSettings();

		if (FAILED(game.Apply_MaterialRenderSettings(settings)))
		{
			m_strRestorationStatus = "Invalid pixel comparison input; previous renderer state preserved.";
		}
		else
		{
			if (!m_bPixelDiagnosticsActive)
			{
				m_PixelEntrySettings = previous;
			}

			m_bPixelDiagnosticsActive = true;
			m_iPixelDiagnosticsLevel = game.Get_CurrentLevelID();
		}
	}

	const auto number = [](const char* name, double value, const char* use = "active")
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::TextUnformatted(name);
		ImGui::TableSetColumnIndex(1);
		ImGui::Text("%.6g", value);
		ImGui::TableSetColumnIndex(2);
		ImGui::TextUnformatted(use);
	};
	const auto vec = [](const char* name, const auto& v, const char* use = "active")
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::TextUnformatted(name);
		ImGui::TableSetColumnIndex(1);
		ImGui::Text("%.6g / %.6g / %.6g", v.x, v.y, v.z);
		ImGui::TableSetColumnIndex(2);
		ImGui::TextUnformatted(use);
	};
	const auto table = [](const char* id)
	{
		if (!ImGui::BeginTable(
				id,
				3,
				ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable))
		{
			return false;
		}

		ImGui::TableSetupColumn("Input");
		ImGui::TableSetupColumn("Applied value");
		ImGui::TableSetupColumn("Use");
		ImGui::TableHeadersRow();
		return true;
	};

	if (ImGui::CollapsingHeader("Whole-scene composition inputs", ImGuiTreeNodeFlags_DefaultOpen) &&
		table("ActiveScenePixelInputs"))
	{
		const auto q = game.Get_RenderQualitySettings();
		const auto& tone = q.SourcePostProcess;

		number("Exposure", q.fExposure);
		number(
			"Gamma",
			q.fGamma,
			tone.bEnabled ? "source LUT bake exponent = 2.2 / gamma" : "display exponent = 1 / gamma");
		number("Hable white point", q.fWhitePoint, tone.bEnabled ? "inactive: source tone" : "active");

		const char* source = tone.bEnabled ? "active" : "inactive: Hable tone";

		number("Source tone scale", tone.fToneScale, source);
		number("Source tone range", tone.fToneRange, source);
		number("Source tone toe", tone.fToneToe, source);
		number("Source desaturation", tone.fDesaturation, source);
		vec("Source shadows", tone.vShadows, source);
		vec("Source highlights", tone.vHighlights, source);
		vec("Source midtones", tone.vMidtones, source);
		vec("Source colorize", tone.vColorize, source);
		number("Grading LUT layers", static_cast<double>(tone.LutLayers.size()), source);

		for (size_t i = 0; i < tone.LutLayers.size(); ++i)
		{
			const auto& layer = tone.LutLayers[i];

			number(
				("LUT weight " + std::to_string(i)).c_str(),
				layer.fWeight,
				layer.pLut ? layer.pLut->strAssetId.c_str() : "neutral lattice");
		}

		number("Display desaturation", q.fSceneDesaturation, tone.bEnabled ? "inactive: source grading" : "active");

		const char* bloom = q.bBloomEnabled ? "active" : "disabled";

		number("Bloom enabled", q.bBloomEnabled);
		number("Bloom intensity", q.fBloomIntensity, bloom);
		number("Bloom threshold", q.fBloomThreshold, bloom);
		number("Bloom soft knee", q.fBloomSoftKnee, bloom);
		number("Bloom scatter", q.fBloomScatter, bloom);
		vec("Bloom RGB tint", q.vBloomTint, bloom);

		const char* ao = q.bSSAOEnabled ? "active" : "disabled";

		number("SSAO enabled", q.bSSAOEnabled);
		number("SSAO radius (m)", q.fSSAORadius, ao);
		number("SSAO bias (m)", q.fSSAOBias, ao);
		number("SSAO intensity", q.fSSAOIntensity, ao);
		number("SSAO power", q.fSSAOPower, ao);
		number("SSAO distance fade", q.fSSAODistanceFade, ao);

		const char* aa = q.bFXAAEnabled ? "active" : "disabled";

		number("FXAA enabled", q.bFXAAEnabled);
		number("FXAA subpixel", q.fFXAASubpixel, aa);
		number("FXAA edge threshold", q.fFXAAEdgeThreshold, aa);
		number("FXAA minimum threshold", q.fFXAAEdgeThresholdMin, aa);
		number("Color filter type", q.iColorFilterType, tone.bEnabled ? "inactive: source return path" : "active");
		number(
			"Color filter strength",
			q.fColorFilterStrength,
			tone.bEnabled ? "inactive: source return path" : "active");

		const auto env = game.Get_RenderEnvironment();

		vec("Scene environment RGB",
			env.vColor,
			env.pCube ? "bound scene cube; map MICs may use per-material cube" : "no scene cube");
		number("Scene environment floor", env.vColor.w);
		vec("Scene environment rotation/intensity", env.vRotationIntensity);

		const auto shadow = game.Get_ShadowLightDesc().Settings;
		const char* sh = shadow.bEnabled ? "active" : "disabled";

		number("Shadow enabled", shadow.bEnabled);
		number("Shadow depth bias", shadow.fDepthBias, sh);
		number("Shadow normal bias (m)", shadow.fNormalBias, sh);
		number("Shadow strength", shadow.fStrength, sh);
		number("Moving shadow on baked PBR", shadow.fDynamicBakedStrength, sh);
		number("Shadow coverage width (m)", shadow.fOrthographicWidth, sh);
		number("Shadow coverage height (m)", shadow.fOrthographicHeight, sh);
		number("Shadow near depth (m)", shadow.fNear, sh);
		number("Shadow far depth (m)", shadow.fFar, sh);

		const auto fog = game.Get_HeightFogSettings();
		const char* f = fog.bEnabled ? "active" : "disabled";

		number("Fog enabled", fog.bEnabled);
		number("Source exponential fog", fog.bSourceExponential, f);
		number("Fog density", fog.fDensity, f);
		number("Fog height falloff", fog.fHeightFalloff, f);
		number("Fog top height (m)", fog.fTopHeight, f);
		number("Fog start distance (m)", fog.fStartDistance, f);
		number("Fog maximum opacity", fog.fMaximumOpacity, f);
		vec("Fog color", fog.vColor, f);
		vec("Source fog inscattering", fog.vInscatteringColor, f);
		vec("Source fog light direction", fog.vFogLightDirection, f);
		number("Fog light terminator cosine", fog.vFogLightDirection.w, f);

		const char* drift = !fog.bEnabled
								? "disabled"
								: (fog.bSourceExponential ? "inactive: source exponential" : "project height fog");

		number("Fog drift speed", fog.fDriftSpeed, drift);
		number("Fog drift height", fog.fDriftHeightAmplitude, drift);
		number("Fog drift density", fog.fDriftDensityAmplitude, drift);
		number("Fog coverage", fog.fCoveragePercent, drift);
		number("Fog wind X", fog.fWindDirectionX, drift);
		number("Fog wind Z", fog.fWindDirectionZ, drift);
		number("Fog wind speed", fog.fWindSpeed, drift);
		number("Fog patch scale", fog.fPatchScale, drift);
		number("Fog patch softness", fog.fPatchSoftness, drift);
		ImGui::EndTable();
	}

	if (ImGui::CollapsingHeader("Active scene light inputs") && table("SceneLightPixelInputs"))
	{
		size_t index = 0;

		for (const auto& light : game.Get_SceneLights())
		{
			const string prefix = "Light " + std::to_string(index++) + " ";

			number((prefix + "type").c_str(), static_cast<uint32_t>(light.eType));
			vec((prefix + "diffuse RGB").c_str(), light.vDiffuse);
			vec((prefix + "ambient RGB").c_str(), light.vAmbient, "baked PBR excludes duplicate ambient");
			vec((prefix + "character ambient RGB").c_str(),
				light.vSourceCharacterAmbient,
				"explicit character receiver input; not source SH");
			number((prefix + "character ambient override").c_str(), light.vSourceCharacterAmbient.w);
			vec((prefix + "specular RGB").c_str(), light.vSpecular, "native PBR uses incoming diffuse RGB instead");
			vec((prefix + "direction").c_str(), light.vDirection);
			vec((prefix + "position (m)").c_str(), light.vPosition);
			number((prefix + "range (m)").c_str(), light.fRange);
			number((prefix + "falloff exponent").c_str(), light.fFalloffExponent);
			number((prefix + "spot inner cosine").c_str(), light.fSpotInnerCos);
			number((prefix + "spot outer cosine").c_str(), light.fSpotOuterCos);
			number((prefix + "receiver").c_str(), static_cast<uint32_t>(light.eReceiver));
			number((prefix + "static shadow channel").c_str(), light.staticShadowChannel);
		}

		ImGui::EndTable();
	}

	if (ImGui::CollapsingHeader("Bound PBR material inputs"))
	{
		auto bindings = CMapAssetRenderUtils::Get_RecentSurfaceBindings();
		bindings.erase(
			std::remove_if(
				bindings.begin(),
				bindings.end(),
				[](const auto& row)
				{
					return row.activeProgram != 3u && row.activeProgram != 4u;
				}),
			bindings.end());

		const auto key = [](const auto& row)
		{
			return row.assetId + "|" + row.materialName;
		};
		auto selected = std::find_if(
			bindings.begin(),
			bindings.end(),
			[&](const auto& row)
			{
				return key(row) == m_strPixelMaterialKey;
			});

		if (selected == bindings.end() && !bindings.empty())
		{
			selected = bindings.begin();
			m_strPixelMaterialKey = key(*selected);
		}

		if (selected == bindings.end())
		{
			ImGui::TextDisabled(
				"No PBR surface bound in the last second. This panel samples successful draw bindings while open.");
		}
		else
		{
			if (ImGui::BeginCombo("Inspect one bound surface", selected->materialName.c_str()))
			{
				for (const auto& row : bindings)
				{
					const auto id = key(row);
					ImGui::PushID(id.c_str());

					if (ImGui::Selectable(row.materialName.c_str(), id == m_strPixelMaterialKey))
					{
						m_strPixelMaterialKey = id;
					}

					ImGui::PopID();
				}

				ImGui::EndCombo();
				selected = std::find_if(
					bindings.begin(),
					bindings.end(),
					[&](const auto& row)
					{
						return key(row) == m_strPixelMaterialKey;
					});
			}

			if (selected != bindings.end() && table("BoundMaterialPixelInputs"))
			{
				const auto& s = selected->surface;
				const auto& l = selected->lighting;
				const char* bound = "bound source constant";

				number("Source program", selected->activeProgram);
				vec("Base RGB multiplier", s.diffuseColor, bound);
				number("Base brightness", s.diffuseBrightness, bound);
				number("Base saturation", s.diffuseSaturation, bound);
				number("Base texture sRGB decode", s.diffuseSRGB);
				number("UV tile U", s.uvTiling.x);
				number("UV tile V", s.uvTiling.y);
				number("Normal intensity", s.normalIntensity);
				number("Detail normal intensity", s.detailNormalIntensity);
				number("Detail normal tiling", s.detailNormalTiling);
				number("Fixed normal UV", s.uvFixedNormal);
				number("Vertex normal weight", s.vertexAlpha);
				number("Masked alpha", s.pbrAlphaMasked);
				number("Alpha cutoff", .3333, s.pbrAlphaMasked ? "active source constant" : "inactive opaque material");
				number("Roughness intensity", s.roughnessIntensity);
				number("Roughness power", s.roughnessPower);
				number("Minimum roughness", s.minimumRoughness);
				number("Metallic intensity", s.metallicIntensity);
				number("Metallic power", s.metallicPower);
				number("AO intensity", s.aoIntensity);
				number("AO power", s.aoPower);
				number("ORM texture sRGB decode", s.ormSRGB);
				number("Dielectric specular intensity", s.specularPBRIntensity);
				number(
					"Dielectric F0",
					.08 * std::clamp(s.specularPBRIntensity, 0.f, 1.f),
					"metallic pixels interpolate toward albedo");
				number("Nonmetallic brightness", s.nonmetallicBrightness);
				number("Metallic brightness", s.metallicBrightness);
				number("Reflection texture intensity", s.reflectionIntensity);
				number("Reflection contrast", s.reflectionContrast);
				number("Reflection tiling", s.reflectionTiling);
				vec("Reflection RGB", s.reflectionColor);
				number("World reflection UV", s.useWorldReflection);
				number("Reflection offset U", s.reflectionOriginOffset.x);
				number("Reflection offset V", s.reflectionOriginOffset.y);
				number("Reflection texture sRGB decode", s.reflectionSRGB);
				number("RNM texture binding enabled", s.hasBakedLighting);

				const char* placement = l.averageScale.w != 0.f ? "last bound placement"
																: "per-instance stream or absent; not sampled here";

				vec("RNM average scale", l.averageScale, placement);
				vec("RNM directional scale", l.directionalScale, placement);
				number("RNM UV scale U", l.scaleBias.x, placement);
				number("RNM UV scale V", l.scaleBias.y, placement);
				number("RNM UV offset U", l.scaleBias.z, placement);
				number("RNM UV offset V", l.scaleBias.w, placement);
				number("RNM sRGB decode", s.bakedLightingSRGB);
				number("Environment cube / BRDF lookup bound", s.hasEnvironmentCube);
				number("Native PBR indirect inputs available", s.hasSourceIndirect);
				number(
					"Native PBR indirect profile enabled",
					CGameInstance::Get().Get_RenderEnvironment().bUseSourcePBRIndirect);

				if (s.hasSourceIndirect)
				{
					vec("Native environment color", s.sourceIndirectColor);
					number("Native rotation sine", s.sourceIndirectRotation.x);
					number("Native rotation cosine", s.sourceIndirectRotation.y);
					vec("Native ambient / sky factor", s.sourceAmbientAndSkyFactor);
					number("Native upper sky R", s.sourceUpperSkyColor.x);
					number("Native upper sky G", s.sourceUpperSkyColor.y);
					number("Native upper sky B", s.sourceUpperSkyColor.z);
					number("Native lower sky R", s.sourceLowerSkyColor.x);
					number("Native lower sky G", s.sourceLowerSkyColor.y);
					number("Native lower sky B", s.sourceLowerSkyColor.z);
				}

				vec("Material environment RGB", s.environmentColor);
				number("Material environment floor", s.environmentColor.w);
				number("Environment rotation A", s.environmentRotation.x);
				number("Environment rotation B", s.environmentRotation.y);
				number("RGBM decode range", 6., "source shader constant");
				number("Reflection mip scale", 5., "roughness AA * scale");
				number("Roughness derivative AA", .3, "source shader constant");
				number("Static shadow bound", s.hasStaticShadow);
				number("Static shadow channel", s.staticShadowChannel);
				vec("Static shadow bias / scale / power", s.staticShadowTransfer);

				const char* emissive = s.hasEmissive ? "active" : "disabled";

				number("Emission enabled", s.hasEmissive);
				vec("Emission RGB", s.emissiveColor, emissive);
				number("Emission intensity", s.emissiveIntensity, emissive);
				number("Emission tile U", s.emissiveUVTiling.x, emissive);
				number("Emission tile V", s.emissiveUVTiling.y, emissive);
				number("Emission flicker minimum", s.emissiveFlickerMinimum, emissive);
				number("Emission flicker speed", s.emissiveFlickerSpeed, emissive);
				number("Emission phase", s.emissivePhaseOffset, emissive);
				number("Emission sRGB decode", s.emissiveSRGB, emissive);
				ImGui::EndTable();
				// Native source PBR uses restored SH/hemisphere and native 128x32 BRDF inputs where bound; the legacy path retains project approximations. Bound inputs are not GPU pixel readbacks.
			}
		}
	}

	return changed;
}

// m_bCapturing 조건이 켜진 경우 false를 반환한다. strProfileId 값을 m_strRestorationLastProfileId에 기록한다. Profiles의 Get_LevelQualityProfileId 결과를 m_strRestorationLevelQualityId에 기록한다.
bool_t CRenderingBenchmark::Activate_RestorationProfile(CRenderingProfileService& Profiles, const string& strProfileId)
{
	if (m_bCapturing)
	{
		return false;
	}

	Update_RestorationPreview(Profiles, true);

	const string previous = Profiles.Get_ActiveProfileId();

	if (previous.empty() || !Profiles.Has_Profile(previous))
	{
		m_strRestorationStatus = "Cannot compare without an available entry profile.";
		return false;
	}

	// 판단 1. m_strRestorationLastProfileId 갱신에 필요한 strProfileId의 조건을 먼저 확인한다.
	// !Profiles.Activate_Profile(strProfileId, m_strRestorationStatus)인 경우에는 false를 반환한다.
	if (!Profiles.Activate_Profile(strProfileId, m_strRestorationStatus))
	{
		return false;
	}

	if (m_strRestorationLastProfileId.empty())
	{
		m_strRestorationEntryProfileId = previous;
		m_iRestorationLevel = Engine::CGameInstance::Get().Get_CurrentLevelID();
		m_strRestorationLevelQualityId = Profiles.Get_LevelQualityProfileId();
	}

	m_strRestorationLastProfileId = strProfileId;
	m_strRestorationStatus =
		"Session profile applied. Return to entry or close this workbench to restore the entry profile.";

	return true;
}

// 실험을 시작하기 전 기록한 렌더링 프로필로 복귀한다.
bool_t CRenderingBenchmark::Return_ToEntryProfile(CRenderingProfileService& Profiles)
{
	auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const bool_t lightsChanged =
		arena && arena->Get_MapLightComparison() != CLevel_KoukuSaydonArena::MAP_LIGHT_COMPARISON::CURRENT;

	// 판단 1. Release_RestorationOwnership 호출에 필요한 m_strRestorationLastProfileId의 조건을 먼저 확인한다.
	// m_strRestorationLastProfileId.empty()인 경우에는 lightsChanged를 반환한다.
	if (m_strRestorationLastProfileId.empty())
	{
		if (arena)
		{
			arena->Reset_MapLightComparison();
		}

		if (lightsChanged)
		{
			m_strRestorationStatus = "Current map lights restored.";
		}

		return lightsChanged;
	}

	if (Engine::CGameInstance::Get().Get_CurrentLevelID() != m_iRestorationLevel ||
		Profiles.Get_ActiveProfileId() != m_strRestorationLastProfileId ||
		Profiles.Get_LevelQualityProfileId() != m_strRestorationLevelQualityId)
	{
		Release_RestorationOwnership();
		m_strRestorationStatus = "The scene is now owned elsewhere. Entry restoration was skipped.";
		return false;
	}

	if (!Profiles.Activate_Profile(m_strRestorationEntryProfileId, m_strRestorationStatus))
	{
		return false;
	}

	if (arena)
	{
		arena->Reset_MapLightComparison();
	}

	Release_RestorationOwnership();

	if (m_bCapturing)
	{
		m_bConditionsStable = false;
	}

	m_strRestorationStatus = "Entry profile restored.";

	return true;
}

// m_strRestorationEntryProfileId, m_strRestorationLastProfileId, m_strRestorationLevelQualityId에 보관한 항목을 비운다. m_iRestorationLevel를 0u로 되돌린다.
void CRenderingBenchmark::Release_RestorationOwnership()
{
	m_strRestorationEntryProfileId.clear();
	m_strRestorationLastProfileId.clear();
	m_strRestorationLevelQualityId.clear();
	m_iRestorationLevel = 0u;
}

// run를 m_Runs의 끝에 추가한다. run 항목을 m_Runs 끝에 추가해 수집한 순서를 보존한다.
bool_t CRenderingBenchmark::Finalize(Engine::CProfiler& profiler)
{
	m_bCapturing = false;

	auto snapshot = profiler.Snapshot();

	if (!m_bProfilerWasEnabled && !m_bSequence)
	{
		profiler.Set_Enabled(false);
	}

	RENDERING_BENCHMARK_RUN run;
	run.strLabel = m_strLabel;
	run.strTimestamp = Now_Timestamp();
	run.strQualitySummary = m_strQualitySummary;
	run.strComparisonConditions = m_strComparisonConditions;
	run.strFullConditions = m_strFullConditions;
	run.commonConditionFields = m_CaptureCommonFields;
	run.actualConditionFields = m_CaptureActualFields;
	run.changedConditionFields = m_ChangedConditionFields;

	if (m_iPreparedRecipe >= 0)
	{
		const auto& recipe = ExperimentRecipes[m_iPreparedRecipe];

		if (m_iCaptureFields == Client::RenderingExperimentBit(recipe.Field))
		{
			run.strRecipeId = recipe.Id;
			run.strExperimentGoal = recipe.Goal;
			run.strMetricGuide = recipe.Metrics;
			run.strConfidence = RecipeConfidence(recipe.Kind);
		}
	}

	if (m_strPreparedComparisonRowId == QualitySuiteRowId)
	{
		run.strRecipeId = QualitySuiteRowId;
		run.strExperimentGoal = "시작 화면과 DX11 품질 확장 후보의 합성 차이";
		run.strMetricGuide = "CPU/GPU frame ms와 Render.SSAO/SSGI/SSR/Copy, 동일 카메라의 표면·반사·가림";
		run.strConfidence = "다변수 후보의 총 비용이며 개별 기법의 비용이나 화질 상승률이 아닙니다.";
	}

	run.strExperimentId = m_strCaptureExperimentId;
	run.strVariant = m_strCaptureVariant;
	run.fieldMask = m_iCaptureFields;
	run.warmupFrames = m_iCaptureWarmup;
	run.repetition = m_bSweep ? m_iSequenceStep + 1u : m_iSequenceStep / 2u + 1u;
	run.appliedValues = m_CaptureValues;
	run.bSourceMaterials = m_bSourceMaterials;

	if (m_bComparisonMeasurement)
	{
		run.strComparisonRowId = m_strMeasurementRowId;
		run.strMeasurementId = m_strMeasurementId;
		run.strComparisonSessionId = m_strComparisonSessionId;

		const auto found = m_ComparisonRows.find(m_strMeasurementRowId);

		// 판단 1. found가 m_ComparisonRows의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (found != m_ComparisonRows.end())
		{
			run.expectedA = found->second.a;
			run.expectedB = found->second.b;
		}
	}

	run.bConditionsStable = m_bConditionsStable;
	run.strFailureReason = m_strFailureReason;
	vector<double> cpu, gpu, interval;
	map<string, RENDERING_BENCHMARK_PASS> passes, cpuPasses;
	uint32_t completeGpuScopes = 0;
	const auto count = [](const auto& frame, Engine::EProfilerCounter c)
	{
		return static_cast<double>(frame.Counters[static_cast<size_t>(c)]);
	};

	// 판단 2. cpu에 넣을 값은 snapshot.Frames의 각 항목에서 가져온다.
	for (const auto& frame : snapshot.Frames)
	{
		if (frame.FrameNumber <= m_iStartFrame || frame.FrameNumber > m_iStartFrame + m_iTargetFrames)
		{
			continue;
		}

		if (!run.firstFrame)
		{
			run.firstFrame = frame.FrameNumber;
		}

		run.lastFrame = frame.FrameNumber;
		++run.iFrames;
		cpu.push_back(frame.CpuFrameMs);

		// Interval belongs to the preceding frame; exclude the transition edge.
		if (frame.FrameNumber > m_iStartFrame + 1u && frame.FrameIntervalMs > 0)
		{
			interval.push_back(frame.FrameIntervalMs);
		}

		run.fDrawCallsAvg += count(frame, Engine::EProfilerCounter::DrawCalls);
		run.fInstancesAvg += count(frame, Engine::EProfilerCounter::Instances);
		run.fIndicesAvg += count(frame, Engine::EProfilerCounter::Indices);
		run.fMeshDrawsAvg += count(frame, Engine::EProfilerCounter::MeshDrawCalls);
		run.fUniqueMeshesAvg += count(frame, Engine::EProfilerCounter::UniqueMeshes);

		for (size_t i = 0; i < run.counterTotals.size(); ++i)
		{
			run.counterTotals[i] += static_cast<double>(frame.Counters[i]);
		}

		for (size_t i = 0; i < run.workTotals.size(); ++i)
		{
			run.workTotals[i].CpuMs += frame.CpuWork[i].CpuMs;
			run.workTotals[i].Calls += frame.CpuWork[i].Calls;
		}

		run.droppedCpuScopes += frame.DroppedCpuScopes;
		run.droppedGpuScopes += frame.DroppedGpuScopes;

		if (frame.DetailedCpuScopes && !frame.DroppedCpuScopes && snapshot.TicksPerSecond)
		{
			++run.iCpuScopeFrames;

			for (const auto& sample : frame.CpuScopes)
			{
				// 판단 2-1. sample.NameId를 snapshot.ScopeNames의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				if (sample.NameId >= snapshot.ScopeNames.size() || sample.EndTick < sample.BeginTick)
				{
					continue;
				}

				const string key =
					snapshot.ScopeNames[sample.NameId] + " [thread " + std::to_string(sample.ThreadId) + "]";
				auto& pass = cpuPasses[key];
				pass.name = key;
				pass.inclusiveMs +=
					static_cast<double>(sample.EndTick - sample.BeginTick) * 1000.0 / snapshot.TicksPerSecond;
			}
		}

		if (frame.GpuStatus == Engine::EProfilerGpuFrameStatus::Pending)
		{
			++run.pendingGpuFrames;
		}
		else if (!frame.GpuValid)
		{
			++run.invalidGpuFrames;
		}

		if (!frame.GpuValid)
		{
			continue;
		}

		gpu.push_back(frame.GpuFrameMs);
		run.fPsInvocationsAvg += static_cast<double>(frame.Pipeline.PSInvocations);
		run.iaVerticesTotal += static_cast<double>(frame.Pipeline.IAVertices);
		run.iaPrimitivesTotal += static_cast<double>(frame.Pipeline.IAPrimitives);
		run.vsInvocationsTotal += static_cast<double>(frame.Pipeline.VSInvocations);

		if (!frame.GpuScopesSupported || frame.DroppedGpuScopes)
		{
			continue;
		}

		++completeGpuScopes;

		for (const auto& sample : frame.GpuScopes)
		{
			if (sample.NameId >= snapshot.ScopeNames.size())
			{
				continue;
			}

			auto& pass = passes[snapshot.ScopeNames[sample.NameId]];
			pass.name = snapshot.ScopeNames[sample.NameId];
			pass.inclusiveMs += sample.DurationMs;
			pass.selfMs += sample.SelfMs;
			pass.drawCalls += static_cast<double>(sample.Draw.DrawCalls);
			pass.indices += static_cast<double>(sample.Draw.Indices);
		}
	}

	if (run.iFrames != m_iTargetFrames || cpu.empty())
	{
		m_strStatus = "Incomplete CPU sample window; run was not saved.";
		return false;
	}

	const auto average = [](const vector<double>& v)
	{
		return v.empty() ? 0.0 : std::accumulate(v.begin(), v.end(), 0.0) / v.size();
	};

	run.fCpuAvgMs = average(cpu);
	run.fCpuP50Ms = Percentile(cpu, .5);
	run.fCpuP95Ms = Percentile(cpu, .95);
	run.fCpuP99Ms = Percentile(cpu, .99);
	run.fCpuMaxMs = *std::max_element(cpu.begin(), cpu.end());
	run.iGpuFrames = static_cast<uint32_t>(gpu.size());
	run.fGpuAvgMs = average(gpu);
	run.fGpuP50Ms = Percentile(gpu, .5);
	run.fGpuP95Ms = Percentile(gpu, .95);
	run.fGpuP99Ms = Percentile(gpu, .99);

	if (!gpu.empty())
	{
		run.fGpuMaxMs = *std::max_element(gpu.begin(), gpu.end());
		run.fPsInvocationsAvg /= gpu.size();
	}

	run.iIntervalFrames = static_cast<uint32_t>(interval.size());
	run.fIntervalAvgMs = average(interval);
	run.fIntervalP50Ms = Percentile(interval, .5);
	run.fIntervalP95Ms = Percentile(interval, .95);
	run.fIntervalP99Ms = Percentile(interval, .99);

	if (!interval.empty())
	{
		run.fIntervalMaxMs = *std::max_element(interval.begin(), interval.end());
	}

	const double n = run.iFrames;
	run.fDrawCallsAvg /= n;
	run.fInstancesAvg /= n;
	run.fIndicesAvg /= n;
	run.fMeshDrawsAvg /= n;
	run.fUniqueMeshesAvg /= n;
	run.iGpuScopeFrames = completeGpuScopes;

	for (auto& [name, pass] : cpuPasses)
	{
		pass.validFrames = run.iCpuScopeFrames;
		pass.inclusiveMs /= run.iCpuScopeFrames;
		run.cpuPasses.push_back(pass);
	}

	for (auto& [name, pass] : passes)
	{
		pass.validFrames = completeGpuScopes;
		pass.inclusiveMs /= completeGpuScopes;
		pass.selfMs /= completeGpuScopes;
		pass.drawCalls /= completeGpuScopes;
		pass.indices /= completeGpuScopes;
		run.passes.push_back(pass);
	}

	if (m_Runs.size() == 128u)
	{
		m_Runs.erase(m_Runs.begin());
		m_iCompareFirst = m_iCompareSecond = -1;
	}

	const bool evidenceOk = !m_bOptimizationSession || Queue_RawEvidence(std::move(snapshot), run);

	m_Runs.push_back(std::move(run));
	m_iCompareSecond = static_cast<int>(m_Runs.size() - 1u);

	if (!evidenceOk)
	{
		m_strStatus = m_Runs.back().rawEvidenceStatus;
		m_bSaveQueued = true;
		return false;
	}

	if (m_bSweep)
	{
		for (size_t i = 0; i + 1 < m_Runs.size(); ++i)
		{
			if (m_Runs[i].strVariant == "A" && m_Runs[i].strExperimentId == m_strCaptureExperimentId &&
				m_Runs[i].fieldMask == m_iCaptureFields &&
				m_Runs[i].strComparisonConditions == m_strComparisonConditions)
			{
				m_iCompareFirst = static_cast<int>(i);
				break;
			}
		}
	}

	m_strStatus =
		m_bConditionsStable ? "Run recorded. JSON save queued." : "Run recorded as INVALID: " + m_strFailureReason;

	if (m_bSequence)
	{
		m_bSaveQueued = true;
	}
	else
	{
		Queue_Save();
	}

	return true;
}

// 변경 내용을 TemporaryPath 임시 파일에 쓴 뒤 OutputPath 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t CRenderingBenchmark::Save_Json(
	const vector<RENDERING_BENCHMARK_RUN>& Runs, const filesystem::path& OutputPath, string& strOutError)
{
	error_code Error;

	// 판단 1. 상위 경로가 있는 출력 파일에서만 디렉터리를 준비한다. 현재 폴더에 직접 쓰는 파일명에는 생성할 상위 폴더가 없다.
	if (!OutputPath.parent_path().empty())
	{
		filesystem::create_directories(OutputPath.parent_path(), Error);
	}

	if (Error)
	{
		strOutError = Error.message();
		return false;
	}

	filesystem::path TemporaryPath = OutputPath;
	TemporaryPath += L".tmp";
	ofstream Stream(TemporaryPath, ios::binary | ios::trunc);

	if (!Stream)
	{
		strOutError = "Cannot open benchmark JSON output.";
		return false;
	}

	Stream.imbue(locale::classic());
	Stream << setprecision(17);
	Stream
		<< "{\n  \"schema\": \"LostArkRenderingBenchmark.v2\",\n"
		   "  \"timingContract\": \"CPU/GPU overlap; pass intervals inclusive; pending is not zero; dynamic gameplay is exploratory.\",\n"
		   "  \"runs\": [\n";

	const auto& fields = CRenderingProfileService::Experiment_Fields();

	for (size_t iRun = 0; iRun < Runs.size(); ++iRun)
	{
		const auto& r = Runs[iRun];
		Stream << "    {\n"
			   << "      \"label\": \"" << Escape_Json(r.strLabel) << "\",\n"
			   << "      \"timestamp\": \"" << Escape_Json(r.strTimestamp) << "\",\n"
			   << "      \"qualitySummary\": \"" << Escape_Json(r.strQualitySummary) << "\",\n"
			   << "      \"experimentId\": \"" << Escape_Json(r.strExperimentId) << "\",\n"
			   << "      \"variant\": \"" << Escape_Json(r.strVariant) << "\",\n"
			   << "      \"sourceMaterials\": " << (r.bSourceMaterials ? "true" : "false") << ",\n"
			   << "      \"conditionsStable\": " << (r.bConditionsStable ? "true" : "false") << ",\n"
			   << "      \"failureReason\": \"" << Escape_Json(r.strFailureReason) << "\",\n"
			   << "      \"commonConditionFingerprint\": \"" << Escape_Json(r.strComparisonConditions) << "\",\n"
			   << "      \"actualConditionFingerprint\": \"" << Escape_Json(r.strFullConditions) << "\",\n"
			   << "      \"fieldMask\": " << r.fieldMask.low << ",\n      \"fieldMaskHigh\": " << r.fieldMask.high
			   << ",\n      \"selectedFields\": [";
		bool comma = false;

		for (size_t i = 0; i < fields.size(); ++i)
		{
			if (r.fieldMask & (RenderingExperimentBit(static_cast<ExperimentField>(i))))
			{
				if (comma)
				{
					Stream << ',';
				}

				comma = true;
				Stream << '"' << fields[i].id << '"';
			}
		}

		Stream << "],\n      \"effectiveValues\": {";

		for (size_t i = 0; i < fields.size(); ++i)
		{
			if (i)
			{
				Stream << ',';
			}

			Stream << '"' << fields[i].id << "\":" << r.appliedValues.values[i];
		}

		Stream << "},\n"
			   << "      \"firstFrame\": " << r.firstFrame << ", \"lastFrame\": " << r.lastFrame << ",\n"
			   << "      \"frames\": " << r.iFrames << ", \"warmupFrames\": " << r.warmupFrames
			   << ", \"repetition\": " << r.repetition << ",\n"
			   << "      \"gpuFrames\": " << r.iGpuFrames << ", \"pendingGpuFrames\": " << r.pendingGpuFrames
			   << ", \"invalidGpuFrames\": " << r.invalidGpuFrames << ",\n"
			   << "      \"cpuScopeFrames\": " << r.iCpuScopeFrames << ", \"gpuScopeFrames\": " << r.iGpuScopeFrames
			   << ",\n"
			   << "      \"droppedCpuScopes\": " << r.droppedCpuScopes
			   << ", \"droppedGpuScopes\": " << r.droppedGpuScopes << ",\n"
			   << "      \"cpuAvgMs\": " << r.fCpuAvgMs << ", \"cpuP50Ms\": " << r.fCpuP50Ms
			   << ", \"cpuP95Ms\": " << r.fCpuP95Ms << ", \"cpuP99Ms\": " << r.fCpuP99Ms
			   << ", \"cpuMaxMs\": " << r.fCpuMaxMs << ",\n"
			   << "      \"gpuAvgMs\": " << (r.iGpuFrames ? std::to_string(r.fGpuAvgMs) : "null")
			   << ", \"gpuP50Ms\": " << (r.iGpuFrames ? std::to_string(r.fGpuP50Ms) : "null")
			   << ", \"gpuP95Ms\": " << (r.iGpuFrames ? std::to_string(r.fGpuP95Ms) : "null")
			   << ", \"gpuP99Ms\": " << (r.iGpuFrames ? std::to_string(r.fGpuP99Ms) : "null")
			   << ", \"gpuMaxMs\": " << (r.iGpuFrames ? std::to_string(r.fGpuMaxMs) : "null") << ",\n"
			   << "      \"intervalFrames\": " << r.iIntervalFrames << ", \"intervalAvgMs\": " << r.fIntervalAvgMs
			   << ", \"intervalP50Ms\": " << r.fIntervalP50Ms << ", \"intervalP95Ms\": " << r.fIntervalP95Ms
			   << ", \"intervalP99Ms\": " << r.fIntervalP99Ms << ", \"intervalMaxMs\": " << r.fIntervalMaxMs << ",\n"
			   << "      \"drawCallsAvg\": " << r.fDrawCallsAvg << ", \"instancesAvg\": " << r.fInstancesAvg
			   << ", \"indicesAvg\": " << r.fIndicesAvg << ",\n"
			   << "      \"meshDrawsAvg\": " << r.fMeshDrawsAvg << ", \"uniqueMeshesAvg\": " << r.fUniqueMeshesAvg
			   << ",\n"
			   << "      \"psInvocationsAvg\": " << (r.iGpuFrames ? std::to_string(r.fPsInvocationsAvg) : "null")
			   << ",\n";
		Stream << "      \"applicability\": \"" << Escape_Json(r.applicability) << "\",\n"
			   << "      \"rawEvidence\": {\"path\":\"" << Escape_Json(r.rawEvidencePath) << "\",\"status\":\""
			   << Escape_Json(r.rawEvidenceStatus) << "\",\"ready\":" << (r.rawEvidenceReady ? "true" : "false")
			   << ",\"schema\":\"LostArkProfilerCapture.v3\",\"firstFrame\":" << r.firstFrame
			   << ",\"lastFrame\":" << r.lastFrame << "},\n";
		Stream << "      \"namedCounters\": {";

		for (size_t n = 0; n < r.counterTotals.size(); ++n)
		{
			if (n)
			{
				Stream << ',';
			}

			Stream << '"' << CProfilerCaptureIO::Counter_Name(n) << "\":{\"total\":" << r.counterTotals[n]
				   << ",\"validFrames\":" << r.iFrames
				   << ",\"average\":" << (r.iFrames ? std::to_string(r.counterTotals[n] / r.iFrames) : "null") << '}';
		}

		Stream << "},\n      \"cpuWorkLedger\": {";

		for (size_t n = 0; n < r.workTotals.size(); ++n)
		{
			if (n)
			{
				Stream << ',';
			}

			const auto& w = r.workTotals[n];
			Stream << '"' << Engine::CProfiler::Get_WorkName(static_cast<Engine::EProfilerWork>(n))
				   << "\":{\"totalMs\":" << w.CpuMs << ",\"calls\":" << w.Calls << ",\"validFrames\":" << r.iFrames
				   << ",\"averageMs\":" << (r.iFrames ? std::to_string(w.CpuMs / r.iFrames) : "null") << '}';
		}

		Stream << "},\n      \"pipelineTotals\": {\"validFrames\":" << r.iGpuFrames
			   << ",\"iaVertices\":" << (r.iGpuFrames ? std::to_string(r.iaVerticesTotal) : "null")
			   << ",\"iaPrimitives\":" << (r.iGpuFrames ? std::to_string(r.iaPrimitivesTotal) : "null")
			   << ",\"vsInvocations\":" << (r.iGpuFrames ? std::to_string(r.vsInvocationsTotal) : "null") << "},\n"
			   << "      \"pipelineAverages\": {\"validFrames\":" << r.iGpuFrames
			   << ",\"iaVertices\":" << (r.iGpuFrames ? std::to_string(r.iaVerticesTotal / r.iGpuFrames) : "null")
			   << ",\"iaPrimitives\":" << (r.iGpuFrames ? std::to_string(r.iaPrimitivesTotal / r.iGpuFrames) : "null")
			   << ",\"vsInvocations\":" << (r.iGpuFrames ? std::to_string(r.vsInvocationsTotal / r.iGpuFrames) : "null")
			   << "},\n";

		const auto writePasses = [&](const char* key, const auto& passes, bool cpu)
		{
			Stream << "      \"" << key << "\": [";

			for (size_t i = 0; i < passes.size(); ++i)
			{
				const auto& p = passes[i];

				if (i)
				{
					Stream << ',';
				}

				Stream << "{\"name\":\"" << Escape_Json(p.name) << "\",\"validFrames\":" << p.validFrames
					   << ",\"inclusiveMs\":" << p.inclusiveMs;

				if (!cpu)
				{
					Stream << ",\"selfMs\":" << p.selfMs << ",\"drawCalls\":" << p.drawCalls
						   << ",\"indices\":" << p.indices;
				}

				Stream << '}';
			}

			Stream << ']';
		};
		const auto writeFields = [&](const char* key, const map<string, string>& values)
		{
			Stream << "      \"" << key << "\": {";
			bool comma = false;

			for (const auto& [name, value] : values)
			{
				if (comma)
				{
					Stream << ',';
				}

				comma = true;
				Stream << '"' << Escape_Json(name) << "\":\"" << Escape_Json(value) << '"';
			}

			Stream << "},\n";
		};

		Stream << "      \"recipeId\": \"" << Escape_Json(r.strRecipeId) << "\",\n"
			   << "      \"experimentGoal\": \"" << Escape_Json(r.strExperimentGoal) << "\",\n"
			   << "      \"metricGuide\": \"" << Escape_Json(r.strMetricGuide) << "\",\n"
			   << "      \"confidenceBoundary\": \"" << Escape_Json(r.strConfidence) << "\",\n";
		Stream << "      \"comparisonRowId\": \"" << Escape_Json(r.strComparisonRowId) << "\",\n"
			   << "      \"measurementId\": \"" << Escape_Json(r.strMeasurementId) << "\",\n"
			   << "      \"comparisonSessionId\": \"" << Escape_Json(r.strComparisonSessionId) << "\",\n";

		const auto writeExpected = [&](const char* key, const RENDERING_EXPERIMENT_VALUES& values)
		{
			Stream << "      \"" << key << "\": ";

			if (r.strMeasurementId.empty())
			{
				Stream << "null,\n";
				return;
			}

			Stream << '{';

			for (size_t index = 0; index < fields.size(); ++index)
			{
				if (index)
				{
					Stream << ',';
				}

				Stream << '"' << fields[index].id << "\":" << values.values[index];
			}

			Stream << "},\n";
		};

		writeExpected("expectedA", r.expectedA);
		writeExpected("expectedB", r.expectedB);
		writeFields("commonConditionFields", r.commonConditionFields);
		writeFields("actualConditionFields", r.actualConditionFields);
		writeFields("changedConditionFields", r.changedConditionFields);
		writePasses("cpuScopes", r.cpuPasses, true);
		Stream << ",\n";
		writePasses("gpuScopes", r.passes, false);

		const bool completeEvidence = OptimizationEvidenceComplete(r, Runs);
		Stream << ",\n      \"comparisonEvidenceComplete\": " << (completeEvidence ? "true" : "false");
		int baseline = -1;
		const size_t candidateEnd = r.strMeasurementId.empty() ? iRun : Runs.size();

		for (size_t previous = 0; previous < candidateEnd; ++previous)
		{
			const auto& a = Runs[previous];

			if (completeEvidence && a.strVariant == "A" && ComparisonRunsMatch(a, r) &&
				(r.strMeasurementId.empty() || r.strVariant == "B"))
			{
				baseline = static_cast<int>(previous);
				break;
			}
		}

		Stream << ",\n      \"deltaFromA\": ";

		if (baseline < 0)
		{
			Stream << "null";
		}
		else
		{
			const auto& a = Runs[baseline];
			const bool validGpu = a.iGpuFrames == a.iFrames && r.iGpuFrames == r.iFrames;
			Stream << "{\"runIndex\":" << baseline << ",\"cpuAvgMs\":" << r.fCpuAvgMs - a.fCpuAvgMs
				   << ",\"cpuP99Ms\":" << r.fCpuP99Ms - a.fCpuP99Ms
				   << ",\"intervalAvgMs\":" << r.fIntervalAvgMs - a.fIntervalAvgMs
				   << ",\"gpuAvgMs\":" << (validGpu ? std::to_string(r.fGpuAvgMs - a.fGpuAvgMs) : "null")
				   << ",\"gpuP99Ms\":" << (validGpu ? std::to_string(r.fGpuP99Ms - a.fGpuP99Ms) : "null")
				   << ",\"drawCalls\":" << r.fDrawCallsAvg - a.fDrawCallsAvg
				   << ",\"indices\":" << r.fIndicesAvg - a.fIndicesAvg
				   << ",\"meshDraws\":" << r.fMeshDrawsAvg - a.fMeshDrawsAvg << '}';
		}

		Stream << "\n    }" << (iRun + 1 < Runs.size() ? "," : "") << "\n";
	}

	Stream << "  ]\n}\n";
	Stream.close();

	if (!Stream)
	{
		filesystem::remove(TemporaryPath, Error);
		strOutError = "Failed while writing benchmark JSON.";
		return false;
	}

	// Win32 explicitly omits REPLACE_EXISTING: a name collision preserves the
	// old capture instead of allowing filesystem::rename to replace it.
	if (!MoveFileExW(TemporaryPath.c_str(), OutputPath.c_str(), MOVEFILE_WRITE_THROUGH))
	{
		const auto failure = GetLastError();
		filesystem::remove(TemporaryPath, Error);
		strOutError =
			"Cannot finalize benchmark JSON (Win32 " + std::to_string(failure) + "). Existing output preserved.";
		return false;
	}

	return true;
}

// (BaseDirectory / L".." / L"BenchmarkCaptures" / FileName.str()) .lexically_normal() 경로를 조합해 호출 측이 사용할 파일 위치를 반환한다.
filesystem::path CRenderingBenchmark::Make_DefaultPath()
{
	wchar_t ModulePath[32768]{};
	const DWORD iLength = GetModuleFileNameW(nullptr, ModulePath, static_cast<DWORD>(size(ModulePath)));
	const filesystem::path BaseDirectory = 0 != iLength && iLength < size(ModulePath)
											   ? filesystem::path(ModulePath).parent_path()
											   : filesystem::current_path();
	const auto Now = chrono::system_clock::now();
	const time_t CalendarTime = chrono::system_clock::to_time_t(Now);
	tm LocalTime{};

	localtime_s(&LocalTime, &CalendarTime);
	wostringstream FileName;
	static uint64_t fileSequence = 0;
	FileName << L"benchmark_" << put_time(&LocalTime, L"%Y%m%d_%H%M%S") << L'_' << GetCurrentProcessId() << L'_'
			 << GetTickCount64() << L'_' << ++fileSequence << L".json";

	return (BaseDirectory / L".." / L"BenchmarkCaptures" / FileName.str()).lexically_normal();
}
NS_END

#include "RenderingBenchmark_MathLab.inl"

// RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ProfilerCullingMeasurement에서 Id 값을 읽는다.
struct FProfilerCullingRecipe final
{
	const char* Id;
	const char* Name;
};

static constexpr array<FProfilerCullingRecipe, 3> ProfilerCullingRecipes = {
	{{"optimization.frustum", "프러스텀 컬링"},
	 {"optimization.occlusion", "가림 컬링 허용 (CPU·HiZ)"},
	 {"optimization.distance", "거리·화면 크기 컬링"}}};

NS_BEGIN(Client)
// ProfilerTool의 컬링 패널만 호출한다. 행의 표시와 완료 결과 조회는 설정을 바꾸지 않고,
// 측정 버튼이 기존 Benchmark 세션을 독점한 경우에만 OFF/ON 네 구간을 실행한다.
void CRenderingBenchmark::Render_ProfilerCullingMeasurement(
	Engine::CProfiler* profiler, CRenderingProfileService& profiles)
{
	ImGui::Separator();
	ImGui::TextUnformatted("컬링의 프레임 이득 측정");

	const bool busy = m_bProfilerMeasurementOwned || m_bCapturing || m_bSequence || m_bSweep || m_bExperimentActive ||
					  m_RawExporter.IsSaving() || profiles.Has_ExperimentPreview() ||
					  profiles.Get_ComparisonOptions().bActive;

	ImGui::BeginDisabled(busy);
	ImGui::SetNextItemWidth(230.f);
	ImGui::Combo(
		"컬링 기술",
		&m_iProfilerCullingRecipe,
		"프러스텀 컬링\0가림 컬링 허용 (CPU·HiZ)\0거리·화면 크기 컬링\0");
	m_iProfilerCullingRecipe =
		(std::clamp)(m_iProfilerCullingRecipe, 0, static_cast<int32_t>(ProfilerCullingRecipes.size()) - 1);

	if (ImGui::Button("이득 측정 (OFF/ON 4구간)"))
	{
		const auto& recipe = ProfilerCullingRecipes[static_cast<size_t>(m_iProfilerCullingRecipe)];

		// 판단 1. 이미 활성인 다른 preview에 편승하지 않는다. 같은 단일 실험 소유권을
		// 새로 얻어야 시작 체크박스 상태로 안전하게 원복할 수 있다.
		if (!profiler || busy)
		{
			m_strProfilerMeasurementStatus = "기존 측정·렌더링 preview를 끝낸 뒤 시작하세요.";
		}
		else if (!Prepare_RecipeById(recipe.Id, profiles))
		{
			m_strProfilerMeasurementStatus = m_strStatus;

			if (m_bExperimentActive)
			{
				m_bProfilerMeasurementOwned = true;
				m_bProfilerMeasurementCancelRequested = true;
				m_strProfilerMeasurementExperimentId = m_strExperimentId;
				m_strProfilerMeasurementSessionId = m_strComparisonSessionId;
				m_strProfilerMeasurementCancelReason = m_strStatus;
				Poll_ProfilerMeasurement();
			}
		}
		else if (!Start_ComparisonMeasurement(profiler))
		{
			const string reason = m_strStatus;

			End_Experiment();
			m_strProfilerMeasurementStatus = reason;

			if (m_bExperimentActive)
			{
				m_bProfilerMeasurementOwned = true;
				m_bProfilerMeasurementCancelRequested = true;
				m_strProfilerMeasurementExperimentId = m_strExperimentId;
				m_strProfilerMeasurementSessionId = m_strComparisonSessionId;
				m_strProfilerMeasurementCancelReason = reason;
				Poll_ProfilerMeasurement();
			}
		}
		else
		{
			m_bProfilerMeasurementOwned = true;
			m_bProfilerMeasurementCancelRequested = false;
			m_strProfilerMeasurementRowId = recipe.Id;
			m_strProfilerMeasurementId = m_strMeasurementId;
			m_strProfilerMeasurementExperimentId = m_strExperimentId;
			m_strProfilerMeasurementSessionId = m_strComparisonSessionId;
			m_strProfilerMeasurementStatus = "고정 카메라에서 OFF → ON → ON → OFF를 측정합니다.";
		}
	}

	ImGui::EndDisabled();
	ImGui::TextDisabled(
		"구간당 %d프레임 + 준비 %u프레임. 카메라·장면·다른 옵션을 유지하세요.",
		m_iFrameInput,
		m_iWarmupInput);

	if (m_bProfilerMeasurementOwned)
	{
		// 판단 2. ‘측정 취소 · 시작 설정 복원’에 선택 입력이 들어온 프레임에만 m_bProfilerMeasurementCancelRequested에 true 값을 저장한다.
		if (ImGui::Button("측정 취소 · 시작 설정 복원"))
		{
			m_bProfilerMeasurementCancelRequested = true;
			m_strProfilerMeasurementCancelReason = "사용자가 측정을 취소했습니다.";
			Poll_ProfilerMeasurement();
		}

		if (m_bComparisonMeasurement)
		{
			ImGui::Text("측정 %u / 4 · %s", (std::min)(m_iSequenceStep + 1u, 4u), m_strStatus.c_str());
		}
		else if (m_RawExporter.IsSaving())
		{
			ImGui::TextUnformatted("마지막 구간 원본 증거 저장 중");
		}
	}
	else if (busy)
	{
		ImGui::TextDisabled("다른 측정 또는 Rendering Workbench preview가 사용 중입니다.");
	}

	if (!m_strProfilerMeasurementStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strProfilerMeasurementStatus.c_str());
	}

	// 완료 결과 표시의 fingerprint는 최대 0.5초마다 한 번 계산한다. 실제 측정 중
	// 조건 검사는 기존 Update가 매 frame 수행하며, 각 결과 행은 불변 값만 읽는다.
	const bool hasReceipt = std::any_of(
		m_ProfilerMeasurementReceipts.begin(),
		m_ProfilerMeasurementReceipts.end(),
		[](const FProfilerMeasurementReceipt& receipt)
		{
			return receipt.Valid;
		});
	const double now = ImGui::GetTime();

	if (hasReceipt && !m_bProfilerMeasurementOwned &&
		(m_fProfilerConditionsRefreshTime < 0.0 || now - m_fProfilerConditionsRefreshTime >= .5))
	{
		m_strProfilerDisplayConditions = Current_Conditions(0u, nullptr, true);
		m_fProfilerConditionsRefreshTime = now;
	}

	const auto flags =
		ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollX;

	// 판단 3. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##ProfilerCullingBenefit", 7, flags, ImVec2(0.f, 0.f), 1020.f))
	{
		for (const char* label :
			 {"기술 / 마지막 측정",
			  "Frame 절감 ms",
			  "CPU 절감 ms",
			  "GPU 절감 ms",
			  "VS 실행 감소 / frame",
			  "직접 index 감소 / frame",
			  "상태"})
		{
			ImGui::TableSetupColumn(label);
		}

		ImGui::TableHeadersRow();

		for (size_t index = 0; index < ProfilerCullingRecipes.size(); ++index)
		{
			const auto& receipt = m_ProfilerMeasurementReceipts[index];
			const auto& cost = receipt.Cost;
			ImGui::PushID(static_cast<int>(index));
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(ProfilerCullingRecipes[index].Name);

			// 판단 3-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (receipt.Valid && ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"%s\n%s\nOFF/ON 각 %u CPU 프레임 / %u interval 표본\nCPU 반복 차 %.3f / %.3f ms\nGPU 반복 차 %.3f / %.3f ms\nFrame 반복 차 %.3f / %.3f ms",
					receipt.Timestamp.c_str(),
					receipt.MeasurementId.c_str(),
					cost.frames,
					cost.intervalFrames,
					cost.cpuSpreadA,
					cost.cpuSpreadB,
					cost.gpuSpreadA,
					cost.gpuSpreadB,
					cost.intervalSpreadA,
					cost.intervalSpreadB);
			}

			const auto value = [](bool valid, double difference, bool time)
			{
				ImGui::TableNextColumn();

				if (valid)
				{
					ImGui::Text(time ? "%+.3f" : "%+.0f", difference);
				}
				else
				{
					ImGui::TextDisabled("--");
				}
			};

			value(receipt.Valid && cost.intervalValid, cost.intervalA - cost.intervalB, true);
			value(receipt.Valid && cost.cpuValid, cost.cpuA - cost.cpuB, true);
			value(receipt.Valid && cost.gpuValid, cost.gpuA - cost.gpuB, true);
			value(receipt.Valid && cost.vertexValid, cost.vsA - cost.vsB, false);

			const size_t indices = static_cast<size_t>(Engine::EProfilerCounter::Indices);

			value(receipt.Valid && cost.cpuValid, cost.countersA[indices] - cost.countersB[indices], false);
			ImGui::TableNextColumn();

			if (!receipt.Valid)
			{
				ImGui::TextDisabled("미계측");
			}
			else
			{
				const bool stale =
					m_bProfilerMeasurementOwned || receipt.RestoredConditions != m_strProfilerDisplayConditions;

				ImGui::TextUnformatted(stale ? "과거 조건의 결과" : "측정 조건 유지");
				ImGui::TextWrapped("%s", cost.applicability.c_str());

				if (!cost.gpuValid)
				{
					ImGui::TextDisabled("GPU pending %u / invalid %u", cost.pendingGpu, cost.invalidGpu);
				}

				const size_t indirect = static_cast<size_t>(Engine::EProfilerCounter::IndirectDrawCalls);

				if (cost.countersA[indirect] > 0.0 || cost.countersB[indirect] > 0.0)
				{
					ImGui::TextDisabled("indirect 포함 전체 index 미계측");
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip(
						"%s\n원본 증거 %u/4 저장\n%s",
						cost.applicability.c_str(),
						cost.evidenceReady,
						cost.partialScopes ? "일부 scope 누락: 전체 frame 시간 비교만 유효" : "완료된 frame 표본");
				}
			}

			ImGui::PopID();
		}

		ImGui::EndTable();
	}

	ImGui::TextDisabled(
		"절감 = OFF - ON. 음수는 비용 증가입니다. VS는 GPU 정점 셰이더 실행 수이며 고유 정점 수가 아닙니다.");
	ImGui::TextDisabled(
		"현재 frame의 추정치가 아닌 마지막 고정 조건 측정입니다. 움직이는 장면의 프레임 이득은 이 결과로 보장하지 않습니다.");
}

// MainApp가 매 Update의 기존 preview 수명 검사보다 먼저 호출한다. F7에서 시작한 측정만
// 이 표시 상태를 소유하며, 일반 F1 preview와 그 완료 결과는 자동으로 종료하지 않는다.
void CRenderingBenchmark::Update_ProfilerMeasurementVisibility(bool_t visible)
{
	if (!m_bProfilerMeasurementOwned || visible)
	{
		return;
	}

	m_bProfilerMeasurementCancelRequested = true;
	m_strProfilerMeasurementCancelReason = "Profiler 창을 닫아 측정을 취소했습니다.";
	Poll_ProfilerMeasurement();
}

// 기존 Update가 raw exporter를 Poll한 뒤 한 번 호출한다. 네 구간의 마지막 저장까지
// 끝나야 완료값을 복사한다. 설정 복원은 기존 End_Experiment 한 경로만 사용하며,
// End_Experiment가 지우는 활성 비교 행 대신 아래 값 복사만 마지막 측정 결과로 남긴다.
void CRenderingBenchmark::Poll_ProfilerMeasurement()
{
	if (!m_bProfilerMeasurementOwned)
	{
		return;
	}

	// 판단 1. F1이 이전 실험을 끝내고 새 preview를 시작했을 수 있다. 단순 active 여부로
	// 소유권을 판단하면 오래된 F7 취소가 새 preview를 지우므로 두 세션 식별자를 먼저 확인한다.
	if (!m_bExperimentActive || m_strExperimentId != m_strProfilerMeasurementExperimentId ||
		m_strComparisonSessionId != m_strProfilerMeasurementSessionId)
	{
		m_bProfilerMeasurementOwned = false;
		m_bProfilerMeasurementCancelRequested = false;
		m_strProfilerMeasurementStatus =
			"측정 소유권이 종료·변경됐습니다. 이전 완료 결과와 현재 설정을 보존합니다. " + m_strStatus;
		return;
	}

	if (m_bProfilerMeasurementCancelRequested)
	{
		const string reason = m_strProfilerMeasurementCancelReason;

		End_Experiment();

		if (m_bExperimentActive)
		{
			m_strProfilerMeasurementStatus = reason + " 설정 복원 재시도 중: " + m_strStatus;
			return;
		}

		m_bProfilerMeasurementOwned = false;
		m_bProfilerMeasurementCancelRequested = false;
		m_strProfilerMeasurementStatus = reason + " 시작 설정으로 복원했습니다. 이전 완료 결과는 보존합니다.";
		return;
	}

	if (m_bCapturing || m_bSequence || m_RawExporter.IsSaving())
	{
		return;
	}

	const auto found = m_ComparisonRows.find(m_strProfilerMeasurementRowId);
	const auto cost = Build_ComparisonCost(
		m_strProfilerMeasurementRowId,
		Current_Conditions(RenderingExperimentAllFields(), nullptr, true));

	if (!cost.cpuValid || found == m_ComparisonRows.end() || found->second.measurementId != m_strProfilerMeasurementId)
	{
		m_bProfilerMeasurementCancelRequested = true;
		m_strProfilerMeasurementCancelReason = "측정 미완료: " + cost.status;
		Poll_ProfilerMeasurement();
		return;
	}

	FProfilerMeasurementReceipt receipt;
	receipt.Cost = cost;
	receipt.MeasurementId = found->second.measurementId;
	receipt.SceneConditions = found->second.sceneConditions;
	receipt.Timestamp = Now_Timestamp();
	receipt.Valid = true;

	const string rowId = m_strProfilerMeasurementRowId;

	End_Experiment();

	if (m_bExperimentActive)
	{
		m_strProfilerMeasurementStatus = "측정은 끝났으나 시작 설정 복원 실패: " + m_strStatus;
		return;
	}

	// 성공적으로 복원한 장면의 fingerprint로 이후 표시의 stale 여부만 판정한다.
	// 원래 측정 조건과 measurement ID는 별도로 보존해 현재 frame의 실시간 이득으로 오인하지 않는다.
	receipt.RestoredConditions = Current_Conditions(0u, nullptr, true);

	for (size_t index = 0; index < ProfilerCullingRecipes.size(); ++index)
	{
		if (rowId == ProfilerCullingRecipes[index].Id)
		{
			m_ProfilerMeasurementReceipts[index] = std::move(receipt);
			break;
		}
	}

	m_bProfilerMeasurementOwned = false;
	m_strProfilerMeasurementStatus = "네 구간의 측정·원본 저장 완료. 시작 설정으로 복원했습니다.";
	m_fProfilerConditionsRefreshTime = -1.0;
}
NS_END
