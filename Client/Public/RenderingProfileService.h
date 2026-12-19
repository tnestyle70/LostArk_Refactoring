#pragma once

#include "Client_Defines.h"
#include "Engine_RenderTypes.h"
#include "Engine_Defines.h"
#include "DataJson.h"

NS_BEGIN(Client)

// RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ProfileBrowser에서 Planes·strRegionId 값을 읽는다.
struct SCENE_ENVIRONMENT_REGION final
{
	string strRegionId;
	float3_t vBoundsMinimum{}, vBoundsMaximum{};
	// Convex source brush planes: inside when dot(normal, position) + w <= 0.
	vector<float4_t> Planes;
	HEIGHT_FOG_SETTINGS Fog{};
	float4_t vDirectionalColor{};
	float4_t vAmbientColor{};
	// Omitted regions inherit the scene receiver; explicit ALL preserves a lit area.
	bool_t bHasReceiver = false;
	Engine::LIGHT_RECEIVER eReceiver = Engine::LIGHT_RECEIVER::ALL;
	bool_t bHasSourceCharacterAmbient = false;
	float4_t vSourceCharacterAmbient{};
	bool_t bHasSpecularColor = false;
	float4_t vSpecularColor{};
	f32_t fBlendTimeIn = 1.f, fBlendTimeOut = 1.f;
	f32_t fPriority = 0.f;
	// Optional full regional quality keeps an independently authored area stable.
	bool_t bHasQualityOverride = false;
	RENDER_QUALITY_SETTINGS QualityOverride{};
	bool_t bHasPostProcess = false;
	f32_t fBloomThreshold = 1.f, fBloomIntensity = 0.8f;
	float4_t vBloomTint{1.f, 1.f, 1.f, 1.f};
	f32_t fSceneDesaturation = 0.f;
	bool_t bHasSourcePostProcess = false;
	SOURCE_POST_PROCESS_SETTINGS SourcePostProcess{};
};

// RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail에서 strDisplayName 필드에 값을 기록한다.
// RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ProfileBrowser에서 EnvironmentDiffuseSH·EnvironmentRegions 값을 읽는다.
struct SCENE_RENDERING_PROFILE final
{
	// 직접 호출 · CRenderingWorkbench::RenderLightDetail(RenderingWorkbench_Lighting.cpp)
	// strDisplayName가 비어 있는 경우 strProfileId를 선택하고 그 밖에는 strDisplayName를 반환한다.
	const string& Get_DisplayName() const
	{
		return strDisplayName.empty() ? strProfileId : strDisplayName;
	}
	string strProfileId;
	string strDisplayName;
	bool_t bHasQualityOverride = false;
	RENDER_QUALITY_SETTINGS QualityOverride{};
	LIGHT_DESC Light{};
	f32_t fExposureMultiplier = 1.f;
	f32_t fBloomIntensityMultiplier = 1.f;
	/* Persistent Area lights only; PLAYER/BOSS pattern lights retain their authored intensity. */
	f32_t fMapLightIntensityMultiplier = 1.f;
	float3_t vShadowFocus{};
	f32_t fShadowDistance = 40.f;
	SHADOW_SETTINGS ShadowSettings{};
	/* Fog belongs to the scene profile because it is a per Level mood value
	   that the F1 tool already saves, publishes and reloads. */
	HEIGHT_FOG_SETTINGS Fog{};
	vector<SCENE_ENVIRONMENT_REGION> EnvironmentRegions;
	// Empty cube ID explicitly disables scene reflection. RGBM6 decode remains
	// in the selected source program; this profile owns only scene inputs.
	string strEnvironmentCubeAssetId;
	float4_t vEnvironmentColor{1.f, 1.f, 1.f, 0.f};
	float4_t vEnvironmentRotationIntensity{0.f, 1.f, 1.f, 0.f};
	// Project Lambert SH3 integrated from the cooked RGBM6 cube, not native SH9 packing.
	// Presence preserves an explicitly disabled block through authored Save.
	bool_t bHasEnvironmentDiffuse = false;
	array<float4_t, 7> EnvironmentDiffuseSH{};
	f32_t fEnvironmentDiffuseIntensity = 0.f;
	bool_t bHasSourcePBRIndirect = false;
	bool_t bUseSourcePBRIndirect = false;
};

// RenderingBenchmark.cpp의 CRenderingBenchmark::Render_RestorationSection에서 bActive 값을 읽는다.
struct RENDERING_COMPARISON_OPTIONS final
{
	bool_t bActive = false;
	bool_t bDirectionalEnabled = true;
	bool_t bLutEnabled = true;
	bool_t bFXAAEnabled = true;
	bool_t bBloomEnabled = true;
	f32_t fExposureMultiplier = 1.f;
};

// Explicit session field whitelist. Values are effective renderer inputs, never
// authored profile values; IDs are also used by benchmark JSON and fingerprints.
enum class RENDERING_EXPERIMENT_FIELD : uint8_t
{
	SSAO_ENABLED,
	SSAO_RADIUS,
	SSAO_BIAS,
	SSAO_INTENSITY,
	SSAO_POWER,
	SSAO_FADE,
	BLOOM_ENABLED,
	BLOOM_THRESHOLD,
	BLOOM_KNEE,
	BLOOM_INTENSITY,
	BLOOM_SCATTER,
	FXAA_ENABLED,
	FXAA_BLEND,
	FXAA_EDGE,
	FXAA_EDGE_MIN,
	EXPOSURE,
	GAMMA,
	SHADOW_ENABLED,
	SHADOW_STRENGTH,
	FOG_ENABLED,
	FOG_DENSITY,
	LUT_ENABLED,
	DESATURATION,
	SSAO_SAMPLES,
	PCF_RADIUS,
	PBR_DIFFUSE,
	PBR_SPECULAR,
	PBR_BAKED,
	PBR_ENVIRONMENT,
	PBR_CUBE,
	NORMAL_STRENGTH,
	ROUGHNESS_OFFSET,
	SSGI_ENABLED,
	SSGI_STRENGTH,
	SSGI_RADIUS,
	SSGI_SAMPLES,
	SSR_ENABLED,
	SSR_STRENGTH,
	SSR_DISTANCE,
	SSR_THICKNESS,
	SSR_STEPS,
	SOURCE_PBR_INDIRECT,
	SOURCE_POST_PROCESS,
	SOURCE_MATERIALS,
	SSGI_HALF_RESOLUTION,
	TEXTURE_MIN_MIP,
	HORIZON_AO_ENABLED,
	SSR_REFINEMENT_ENABLED,
	SSR_ROUGHNESS_FILTER_ENABLED,
	OPT_FRUSTUM,
	OPT_OCCLUSION,
	OPT_DISTANCE,
	OPT_MESH_LOD,
	OPT_MAP_INSTANCING,
	OPT_IDENTICAL_BATCH,
	OPT_LIGHTING_BANK,
	OPT_SHADOW_CACHE,
	OPT_NPC_POSE_REUSE,
	OPT_PARTICLE_ROOT_CACHE,
	OPT_MAP_WORKERS,
	OPT_PARTICLE_WORKERS,
	DOF_ENABLED,
	DOF_FOCUS_DISTANCE,
	DOF_FOCUS_RANGE,
	DOF_MAX_BLUR,
	CAMERA_MOTION_BLUR_ENABLED,
	CAMERA_MOTION_BLUR_SHUTTER,
	CAMERA_MOTION_BLUR_MAX_PIXELS,
	// 기존 필드 번호를 유지하고 source tone의 실제 입력만 세션 소유권에 추가한다.
	SOURCE_TONE_SCALE,
	SOURCE_TONE_RANGE,
	SOURCE_TONE_TOE,
	// 기존 JSON/비교 필드 번호를 보존하고 새 기여도만 뒤에 추가한다.
	MAP_RNM_STRENGTH,
	PBR_SH_BLEND,
	PBR_BRDF_BLEND,
	PBR_HEMISPHERE_STRENGTH,
	SOURCE_NORMAL_STRENGTH,
	COUNT
};
constexpr size_t RENDERING_EXPERIMENT_FIELD_COUNT = static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::COUNT);
static_assert(RENDERING_EXPERIMENT_FIELD_COUNT <= 128u);
// 기존 61개 필드 번호와 낮은 word를 보존한다. 세션의 선택/복원 소유권만 담고
// 프레임 번호·revision·GPU 시간은 이 타입으로 바꾸지 않는다. 64 이상 shift를 피한다.
// RenderingExperimentRange에서 지역 선언에 쓰고, RenderingBenchmark.cpp의 CRenderingBenchmark::Current_Conditions에서 매개변수로 받는다.
struct RENDERING_EXPERIMENT_MASK final
{
	uint64_t low = 0u, high = 0u;
	constexpr explicit operator bool() const
	{
		return low != 0u || high != 0u;
	}
	friend constexpr bool operator==(const RENDERING_EXPERIMENT_MASK&, const RENDERING_EXPERIMENT_MASK&) = default;
	// 하위·상위 64비트의 교집합을 각각 계산해 양쪽 실험 마스크에서 공통으로 켠 플래그만 남긴다.
	friend constexpr RENDERING_EXPERIMENT_MASK operator&(RENDERING_EXPERIMENT_MASK a, RENDERING_EXPERIMENT_MASK b)
	{
		return {a.low & b.low, a.high & b.high};
	}
	// 두 마스크의 하위·상위 비트를 각각 OR해 어느 쪽이든 켜 둔 실험 플래그를 합친다.
	friend constexpr RENDERING_EXPERIMENT_MASK operator|(RENDERING_EXPERIMENT_MASK a, RENDERING_EXPERIMENT_MASK b)
	{
		return {a.low | b.low, a.high | b.high};
	}
	// 하위·상위 워드 전체의 비트를 각각 반전해 실험 마스크 보수를 반환한다.
	friend constexpr RENDERING_EXPERIMENT_MASK operator~(RENDERING_EXPERIMENT_MASK a)
	{
		return {~a.low, ~a.high};
	}
	// 기존 마스크에 other의 플래그를 합친 뒤 변경된 자신을 참조로 돌려준다.
	constexpr RENDERING_EXPERIMENT_MASK& operator|=(RENDERING_EXPERIMENT_MASK other)
	{
		return *this = *this | other;
	}
	// 현재 마스크에서 other에도 켜진 플래그만 남기고 변경된 자신을 반환한다.
	constexpr RENDERING_EXPERIMENT_MASK& operator&=(RENDERING_EXPERIMENT_MASK other)
	{
		return *this = *this & other;
	}

public:
	// 하위·상위 64비트에 실험 플래그를 따로 담는다. 인자를 생략하면 양쪽 모두 0인 빈 마스크다.
	constexpr RENDERING_EXPERIMENT_MASK(uint64_t lower = 0u, uint64_t upper = 0u) : low(lower), high(upper)
	{
	}
};
// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Apply_DirectSettings (field에 ExperimentField::SHADOW_STRENGTH 전달)
// 렌더링 실험 필드의 번호를 128비트 마스크의 하위·상위 64비트 중 한 비트로 바꾼다. 범위를 벗어난 번호는 빈 마스크를 반환한다.
constexpr RENDERING_EXPERIMENT_MASK RenderingExperimentBit(RENDERING_EXPERIMENT_FIELD field)
{
	const auto index = static_cast<size_t>(field);
	return index < 64u    ? RENDERING_EXPERIMENT_MASK{uint64_t{1} << index, 0u}
		   : index < 128u ? RENDERING_EXPERIMENT_MASK{0u, uint64_t{1} << (index - 64u)}
						  : RENDERING_EXPERIMENT_MASK{};
}
// 대표 호출 위치 · RenderingExperimentAllFields
// first 이상 end 미만의 실험 필드 비트를 합친다.
constexpr RENDERING_EXPERIMENT_MASK RenderingExperimentRange(size_t first, size_t end)
{
	// 판단 1. 상위 한계인 128에 도달하면 추가를 멈춘다.
	RENDERING_EXPERIMENT_MASK result;
	for (size_t index = first; index < end && index < 128u; ++index)
	{
		result |= RenderingExperimentBit(static_cast<RENDERING_EXPERIMENT_FIELD>(index));
	}
	return result;
}
// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update (반환값을 allFields에 저장)
// RenderingExperimentRange에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
constexpr RENDERING_EXPERIMENT_MASK RenderingExperimentAllFields()
{
	return RenderingExperimentRange(0u, RENDERING_EXPERIMENT_FIELD_COUNT);
}
// RenderingBenchmark.cpp의 CRenderingBenchmark::Save_Json에서 id 값을 읽는다.
struct RENDERING_EXPERIMENT_FIELD_INFO final
{
	const char* id;
	double minimum, maximum, step;
	bool boolean;
};
// RenderingBenchmark.cpp의 SameComparisonValues에서 values 값을 읽는다.
struct RENDERING_EXPERIMENT_VALUES final
{
	array<double, RENDERING_EXPERIMENT_FIELD_COUNT> values{};
};

// Transient fog tuning for the frames a presentation owns. It is applied to whatever
// fog survives the camera regions, so a region transition keeps its own authored values
// and nothing accumulates across frames. Passing suppressFog with no tuning switches the
// fog off outright, which is what the cinematic callers already relied on.
// ScenePresentation.cpp의 CScenePresentation::Update_CameraEnvironment에서 fDensityScale·fMaximumOpacity 필드에 값을 기록한다.
struct PRESENTATION_FOG_TUNING final
{
	// Zero or less switches the fog off; above zero it scales the scene density.
	f32_t fDensityScale = 0.f;
	// Negative keeps the scene value.
	f32_t fStartDistanceMeters = -1.f;
	f32_t fMaximumOpacity = -1.f;
};

class CRenderingProfileService final
{
public:
	static constexpr const char_t* LOADING_PROFILE_ID = "scene.loading.neutral.v1";

public:
	static const array<RENDERING_EXPERIMENT_FIELD_INFO, RENDERING_EXPERIMENT_FIELD_COUNT>& Experiment_Fields();
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	static RENDERING_EXPERIMENT_VALUES Read_ExperimentValues();
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Start_Sweep
	static bool_t Validate_ExperimentValues(const RENDERING_EXPERIMENT_VALUES& values, string& status);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Prepare_Recipe
	bool_t Set_ExperimentPreview(
		const RENDERING_EXPERIMENT_VALUES& values, RENDERING_EXPERIMENT_MASK fields, string& status);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Cancel_Capture
	bool_t Clear_ExperimentPreview(string& status);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	// 현재 m_bExperimentActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Has_ExperimentPreview() const
	{
		return m_bExperimentActive;
	}
	// 이 객체에 저장된 m_iExperimentGeneration 값을 반환한다.
	uint64_t Get_ExperimentGeneration() const
	{
		return m_iExperimentGeneration;
	}
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Start_Experiment
	// 이 객체에 저장된 m_iProfileGeneration 값을 반환한다.
	uint64_t Get_ProfileGeneration() const
	{
		return m_iProfileGeneration;
	}
	// 소유 객체의 m_ExperimentBaseShadow에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRenderingBenchmark::Current_Conditions(RenderingBenchmark.cpp)
	const SHADOW_LIGHT_DESC& Get_ExperimentShadowBasis() const
	{
		return m_ExperimentBaseShadow;
	}
	// 소유 객체의 m_strExperimentStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_ExperimentStatus() const
	{
		return m_strExperimentStatus;
	}
	// 호출 위치 · RenderingProfileService.cpp의 CRenderingProfileService::Set_ExperimentPreview
	// m_fEnvironmentElapsed 값이 m_fEnvironmentDuration 이상인지 확인한다.
	bool_t Is_EnvironmentSettled() const
	{
		return m_fEnvironmentElapsed >= m_fEnvironmentDuration;
	}
	// 소유 객체의 m_ComparisonOptions에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRenderingBenchmark::Render_DirectControls(RenderingBenchmark.cpp)
	const RENDERING_COMPARISON_OPTIONS& Get_ComparisonOptions() const
	{
		return m_ComparisonOptions;
	}
	bool_t Set_ComparisonOptions(const RENDERING_COMPARISON_OPTIONS& options);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_SessionBar
	// m_ComparisonOptions를 {}로 되돌린다.
	void Clear_ComparisonOptions();
	// 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Initialize
	bool_t Load_Runtime(string& strOutStatus);
	// Transient presentation inputs are applied after camera regions and never saved.
	// 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Update_CameraEnvironment
	bool_t Apply_CameraEnvironment(
		f32_t deltaSeconds,
		string& status,
		bool_t suppressFog = false,
		const LIGHT_DESC* directionalOverride = nullptr,
		f32_t directionalBrightnessMultiplier = 1.f,
		const float4_t* directionalColor = nullptr,
		const PRESENTATION_FOG_TUNING* fogTuning = nullptr);
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Reload_Runtime(string& strOutStatus);
	// 대표 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Enter_LoadingLevel (strProfileId에 pTarget->pRenderingProfileId 전달)
	bool_t Has_Profile(string_view strProfileId) const;
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ProfileBrowser (반환값을 ids에 저장)
	// id 항목을 ids 끝에 추가해 수집한 순서를 보존한다.
	vector<string> Collect_ProfileIds() const;
	// 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Apply_LevelRequest (strProfileId에 pTarget->pRenderingProfileId 전달)
	bool_t Activate_LevelProfile(string_view strProfileId, string& strOutStatus);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Refresh_SharedPresentation (strProfileId에 scene->assetId 전달)
	bool_t Activate_Profile(string_view strProfileId, string& strOutStatus);

	// 소유 객체의 m_Catalog.GlobalQuality에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRenderingBenchmark::Render_ProfileBrowser(RenderingBenchmark.cpp)
	const RENDER_QUALITY_SETTINGS& Get_GlobalQuality() const
	{
		return m_Catalog.GlobalQuality;
	}
	// 대표 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Open
	const SCENE_RENDERING_PROFILE* Get_ActiveProfile() const;
	// 대표 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Render (반환값을 selected에 저장)
	const SCENE_RENDERING_PROFILE* Find_Profile(string_view id) const;
	const RENDER_QUALITY_SETTINGS& Get_ProfileQuality(string_view id) const;
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Update_Profile(const SCENE_RENDERING_PROFILE& profile, string& status);
	bool_t Duplicate_Profile(string_view sourceId, string_view newId, string& status, string_view displayName = {});
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Delete_Profile(string_view id, string& status);
	// 호출 위치 · CompositionResourceInventory.cpp의 CompositionResourceInventory::Refresh_Presentation
	void Protect_ProfileIds(const vector<string>& ids);
	// 소유 객체의 m_strLevelQualityProfileId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRenderingBenchmark::Activate_RestorationProfile(RenderingBenchmark.cpp)
	const string& Get_LevelQualityProfileId() const
	{
		return m_strLevelQualityProfileId;
	}
	// 소유 객체의 m_strAppliedEnvironmentRegion에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRenderingBenchmark::Current_Conditions(RenderingBenchmark.cpp)
	const string& Get_AppliedEnvironmentRegionId() const noexcept
	{
		return m_strAppliedEnvironmentRegion;
	}
	// 소유 객체의 m_strActiveProfileId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CScenePresentation::Submit_World(ClientWorldFrame.cpp)
	const string& Get_ActiveProfileId() const
	{
		return m_strActiveProfileId;
	}

	bool_t Apply_GlobalQuality(const RENDER_QUALITY_SETTINGS& Quality, string& strOutStatus);
	bool_t Apply_ActiveProfile(const SCENE_RENDERING_PROFILE& Profile, string& strOutStatus);

#ifdef _DEBUG
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Save_Authored(string& strOutStatus);
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Publish_Runtime(string& strOutStatus) const;
#endif

private:
	// RenderingProfileService.h의 CRenderingProfileService::Get_GlobalQuality에서 GlobalQuality 값을 읽는다.
	struct CATALOG final
	{
		uint32_t iRevision = 1u;
		RENDER_QUALITY_SETTINGS GlobalQuality{};
		map<string, SCENE_RENDERING_PROFILE, less<>> Profiles;
	};

private:
	bool_t Apply_CameraEnvironmentBase(
		f32_t deltaSeconds,
		string& status,
		bool_t suppressFog,
		const LIGHT_DESC* directionalOverride,
		f32_t directionalBrightnessMultiplier,
		const float4_t* directionalColor,
		const PRESENTATION_FOG_TUNING* fogTuning);
	bool_t Restore_ExperimentPreview(string& status);
	bool_t Apply_ExperimentPreview(string& status);
	bool_t Apply_OptimizationPreview(string& status);
	bool_t Restore_OptimizationPreview(string& status);
	void Release_ExperimentForProfileCommit();
	bool_t Apply_CameraRegionEnvironment(f32_t deltaSeconds, string& status);
	bool_t Restore_PresentationEnvironment(string& status);
	static bool_t Parse_Catalog(const filesystem::path& Path, CATALOG& OutCatalog, string& strOutStatus);
	static bool_t Parse_Quality(const DATA_JSON_VALUE& value, RENDER_QUALITY_SETTINGS& quality, string& status);
	static bool_t Validate_GlobalQuality(const RENDER_QUALITY_SETTINGS& Quality, string& strOutStatus);
	static bool_t Validate_Profile(const SCENE_RENDERING_PROFILE& Profile, string& strOutStatus);
	static bool_t Resolve_EffectiveQuality(
		const RENDER_QUALITY_SETTINGS& GlobalQuality,
		const SCENE_RENDERING_PROFILE& Profile,
		RENDER_QUALITY_SETTINGS& OutEffective,
		string& strOutStatus);
	const RENDER_QUALITY_SETTINGS& Get_ActiveLevelQuality() const;
	bool_t Commit_Resolved(
		const SCENE_RENDERING_PROFILE& Profile,
		const RENDER_QUALITY_SETTINGS& Effective,
		string& strOutStatus,
		bool_t forceReloadEnvironment = false);
	// Unlike quality overlays, structural flags persist between frames. Reapplying
	// their base each frame would invalidate the very caches being measured.
	RENDERING_EXPERIMENT_MASK m_iOptimizationOwnedFields;
	RENDERING_EXPERIMENT_VALUES m_OptimizationBase, m_OptimizationLastApplied;
	bool_t m_bExperimentActive = false, m_bExperimentNormalizedShadow = false, m_bExperimentNormalizedPbr = false,
		   m_bExperimentApplied = false;
	RENDERING_EXPERIMENT_MASK m_iExperimentAppliedFields, m_iExperimentFields;
	uint64_t m_iExperimentGeneration = 0u, m_iProfileGeneration = 0u;
	uint64_t m_iExperimentProfileGeneration = 0u;
	uint32_t m_iExperimentLevel = 0u;
	string m_strExperimentRegion, m_strExperimentVideo, m_strExperimentStatus;
	RENDERING_EXPERIMENT_VALUES m_ExperimentValues;
	RENDER_QUALITY_SETTINGS m_ExperimentBaseQuality;
	SHADOW_LIGHT_DESC m_ExperimentAppliedShadow, m_ExperimentBaseShadow;
	HEIGHT_FOG_SETTINGS m_ExperimentBaseFog;
	MATERIAL_RENDER_SETTINGS m_ExperimentAppliedMaterial, m_ExperimentBaseMaterial;
	bool_t m_bExperimentBaseSourcePBRIndirect = false;
	bool_t m_bPresentationFogOverride = false;
	bool_t m_bPresentationLightOverride = false;
	bool_t m_bPresentationQualityOverride = false;
	RENDER_QUALITY_SETTINGS m_PresentationBaseQuality{};
	RENDERING_COMPARISON_OPTIONS m_ComparisonOptions{};
	HEIGHT_FOG_SETTINGS m_PresentationBaseFog{};
	LIGHT_DESC m_PresentationBaseLight{};

#ifdef _DEBUG
	static string Serialize_Catalog(const CATALOG& Catalog);
#endif

private:
	CATALOG m_Catalog;
#ifdef _DEBUG
	CATALOG m_SavedCatalog;
#endif
	vector<string> m_ProtectedProfileIds;
	string m_strActiveProfileId;
	string m_strAppliedEnvironmentRegion;
	HEIGHT_FOG_SETTINGS m_EnvironmentFogFrom{};
	LIGHT_DESC m_EnvironmentLightFrom{};
	RENDER_QUALITY_SETTINGS m_EnvironmentQualityFrom{};
	f32_t m_fEnvironmentElapsed = 0.f, m_fEnvironmentDuration = 0.f;
	f32_t m_fEnvironmentExitDuration = 1.f;
	string m_strLevelQualityProfileId;
	RENDER_QUALITY_SETTINGS m_EffectiveQuality{};
};

NS_END
