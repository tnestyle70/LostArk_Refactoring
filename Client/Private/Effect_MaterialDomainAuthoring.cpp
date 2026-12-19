#include "Effect_MaterialDomainAuthoring.h"
#include "Shared_Macros.h"
#include "Effect_ArtistMaterial.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_ManualParticleAuthoring.h"
#include "Effect_MaterialTemplate.h"

using namespace Client;

NS_BEGIN(EffectMaterialDomainAuthoringPrivate)

// Copy_Controls가 Bindings로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct CONTROL_BINDING final
{
	EFFECT_MATERIAL_DOMAIN_CONTROL Control;
	string_view strFirstName;
	string_view strSecondName;
	bool_t bVector = false;
	float4_t DefaultValue{};
};

// 동일 parent의 두 compiled variant는 색/왜곡 식과 parameter packing이 같다.
// 검증한 ABI만 내부 adapter로 사용하며 효과 ID, DDS, 곡선, 부착을 가져오지 않는다.
constexpr uint32_t FLOW_PROGRAM = 2836u;
constexpr uint32_t FLOW_EQUIVALENT_PROGRAM = 3007u;
constexpr uint32_t CHANNEL_PROGRAM = 2428u;

const array<CONTROL_BINDING, 23u> FLOW_CONTROLS = {
	{{{"color.uv-scale",
	   "Color Tiling",
	   "Color",
	   "Color texture repeats across the ribbon UV.",
	   2u,
	   0.01f,
	   64.f,
	   0.01f},
	  "diff2_tile_u",
	  "diff2_tile_v",
	  false,
	  {1.f, 1.f, 0.f, 0.f}},
	 {{"color.scroll",
	   "Color Scroll (UV/s)",
	   "Color",
	   "Moves the color texture along U using effect-local seconds.",
	   1u,
	   -16.f,
	   16.f,
	   0.01f},
	  "diff_u_panner",
	  {},
	  false,
	  {}},
	 {{"color.desaturation",
	   "Desaturation",
	   "Color",
	   "Zero keeps texture color; one selects luminance. Negative values increase saturation.",
	   1u,
	   -4.f,
	   4.f,
	   0.01f},
	  "diff_des",
	  {},
	  false,
	  {}},
	 {{"color.power",
	   "Color Contrast",
	   "Color",
	   "Exponent applied to the sampled color before its strength.",
	   1u,
	   0.01f,
	   16.f,
	   0.01f},
	  "diff_pow",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"color.strength",
	   "Color Strength",
	   "Color",
	   "Linear radiance multiplier for the color texture.",
	   1u,
	   0.f,
	   32.f,
	   0.01f},
	  "diff_str",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"color.add",
	   "Add Color",
	   "Color",
	   "Adds RGB after particle tint and the two background tint colors; alpha is preserved.",
	   3u,
	   0.f,
	   16.f,
	   0.01f},
	  "selectioncolor",
	  {},
	  true,
	  {0.f, 0.f, 0.f, 1.f}},
	 {{"color.background-first",
	   "Background Tint A",
	   "Color",
	   "First tint mixed by the opacity texture. This is a material color, not a scene reflection.",
	   3u,
	   0.f,
	   16.f,
	   0.01f},
	  "back_postcolor",
	  {},
	  true,
	  {0.f, 0.f, 0.f, 1.f}},
	 {{"color.background-second",
	   "Background Tint B",
	   "Color",
	   "Second tint mixed by the opacity texture. This is a material color, not a scene reflection.",
	   3u,
	   0.f,
	   16.f,
	   0.01f},
	  "back_precolor",
	  {},
	  true,
	  {0.f, 0.f, 0.f, 1.f}},
	 {{"color.background-power",
	   "Background Tint Contrast",
	   "Color",
	   "Exponent of the opacity texture used to mix the two tint colors.",
	   1u,
	   0.01f,
	   16.f,
	   0.01f},
	  "backcolor_pow",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"color.background-strength",
	   "Background Tint Weight",
	   "Color",
	   "Changes the opacity-texture weight of the tint blend; it does not sample the background.",
	   1u,
	   0.f,
	   16.f,
	   0.01f},
	  "backcolor_str",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"flow.uv-scale",
	   "Flow Tiling",
	   "Flow",
	   "Repeats the flow texture used to displace the other texture coordinates.",
	   2u,
	   0.01f,
	   64.f,
	   0.01f},
	  "flow_tile_u",
	  "flow_tile_v",
	  false,
	  {1.f, 1.f, 0.f, 0.f}},
	 {{"flow.sample-offset",
	   "Flow Sampling Offset (UV)",
	   "Flow",
	   "Distance between flow samples used to derive the local warp direction. Particle Flow Warp controls displacement.",
	   1u,
	   -2.f,
	   2.f,
	   0.001f},
	  "flow_bias",
	  {},
	  false,
	  {0.1f, 0.f, 0.f, 0.f}},
	 {{"opacity.uv-scale",
	   "Opacity Tiling",
	   "Opacity",
	   "Repeats the opacity texture independently from the color texture.",
	   2u,
	   0.01f,
	   64.f,
	   0.01f},
	  "opacity_tile_u",
	  "opacity_tile_v",
	  false,
	  {1.f, 1.f, 0.f, 0.f}},
	 {{"opacity.bias",
	   "Opacity Wave Offset",
	   "Opacity",
	   "Offset before the periodic opacity wave; this is not a direct final-alpha offset.",
	   1u,
	   -8.f,
	   8.f,
	   0.01f},
	  "opacity_bias",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"opacity.scale",
	   "Opacity Wave Scale",
	   "Opacity",
	   "Scales opacity texture plus offset before sine; particle Opacity Wave multiplies this value.",
	   1u,
	   0.f,
	   16.f,
	   0.01f},
	  "opacity_scale",
	  {},
	  false,
	  {0.125f, 0.f, 0.f, 0.f}},
	 {{"opacity.power",
	   "Opacity Contrast",
	   "Opacity",
	   "Exponent applied to the absolute opacity wave before coverage gain.",
	   1u,
	   0.01f,
	   16.f,
	   0.01f},
	  "opacity_pow",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"opacity.strength",
	   "Opacity Gain",
	   "Opacity",
	   "Amplifies coverage before mask, width gradient and particle alpha.",
	   1u,
	   0.f,
	   16.f,
	   0.01f},
	  "opacity_str",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"mask.offset", "Mask V Offset (UV)", "Mask", "Moves the silhouette mask across V.", 1u, -16.f, 16.f, 0.01f},
	  "mask_v_pos",
	  {},
	  false,
	  {}},
	 {{"mask.scroll",
	   "Mask Scroll (UV/s)",
	   "Mask",
	   "Moves the silhouette mask along U using effect-local seconds.",
	   1u,
	   -16.f,
	   16.f,
	   0.01f},
	  "mask_u_panner",
	  {},
	  false,
	  {}},
	 {{"mask.power", "Mask Contrast", "Mask", "Exponent applied to mask coverage.", 1u, 0.01f, 16.f, 0.01f},
	  "mask_pow",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"mask.strength", "Mask Gain", "Mask", "Amplifies mask coverage before final saturation.", 1u, 0.f, 32.f, 0.01f},
	  "mask_str",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"mask.width-fade",
	   "Width Edge Fade",
	   "Mask",
	   "Exponent of the ribbon width gradient. Zero keeps the interior unattenuated.",
	   1u,
	   0.f,
	   16.f,
	   0.01f},
	  "gra_pow",
	  {},
	  false,
	  {}},
	 {{"distortion.strength",
	   "Background Distortion",
	   "Distortion",
	   "Strength of the compiled depth-aware screen distortion; this is not an index of refraction.",
	   1u,
	   -16.f,
	   16.f,
	   0.01f},
	  "distort_str",
	  {},
	  false,
	  {}}}};

const array<CONTROL_BINDING, 4u> CHANNEL_CONTROLS = {
	{{{"color.uv-scale",
	   "Color Tiling",
	   "Color",
	   "Texture coordinate scale used by the channel samples.",
	   2u,
	   0.01f,
	   64.f,
	   0.01f},
	  "maintex_coordx",
	  "maintex_coordy",
	  false,
	  {1.f, 1.f, 0.f, 0.f}},
	 {{"color.strength",
	   "Color Strength",
	   "Color",
	   "Linear radiance multiplier before saturation adjustment and particle tint.",
	   1u,
	   0.f,
	   32.f,
	   0.01f},
	  "bright",
	  {},
	  false,
	  {1.f, 0.f, 0.f, 0.f}},
	 {{"color.desaturation",
	   "Desaturation",
	   "Color",
	   "Zero keeps color; one selects luminance. Negative values increase saturation.",
	   1u,
	   -4.f,
	   4.f,
	   0.01f},
	  "desaturation",
	  {},
	  false,
	  {}},
	 {{"color.add",
	   "Add Color",
	   "Color",
	   "Adds RGB before the particle alpha multiplies additive radiance; vector alpha is preserved.",
	   3u,
	   0.f,
	   16.f,
	   0.01f},
	  "selectioncolor",
	  {},
	  true,
	  {0.f, 0.f, 0.f, 1.f}}}};

// 재질 도메인 바인딩 배열에서 Control만 같은 순서로 복사해 고정 크기 컨트롤 목록을 만든다.
// 직접 호출 위치 · <CHANNEL_CONTROL_VIEWS 초기값>(Effect_MaterialDomainAuthoring.cpp), <FLOW_CONTROL_VIEWS 초기값>(Effect_MaterialDomainAuthoring.cpp).
template <size_t Size>
array<EFFECT_MATERIAL_DOMAIN_CONTROL, Size> Copy_Controls(const array<CONTROL_BINDING, Size>& Bindings)
{
	array<EFFECT_MATERIAL_DOMAIN_CONTROL, Size> Controls{};

	for (size_t i = 0u; i < Size; ++i)
	{
		Controls[i] = Bindings[i].Control;
	}

	return Controls;
}

const array<EFFECT_MATERIAL_DOMAIN_CONTROL, 23u> FLOW_CONTROL_VIEWS = Copy_Controls(FLOW_CONTROLS);
const array<EFFECT_MATERIAL_DOMAIN_CONTROL, 4u> CHANNEL_CONTROL_VIEWS = Copy_Controls(CHANNEL_CONTROLS);

// 대표 호출 위치 · Find_Binding
// eDomain 값이 EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED와 같은 경우 FLOW_CONTROLS를 반환한다.
span<const CONTROL_BINDING> Get_Bindings(const EFFECT_MATERIAL_AUTHORING_DOMAIN eDomain)
{
	// 판단 1. EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED 상태에서는 호출자에게 FLOW_CONTROLS를 반환한다.
	if (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED)
	{
		return FLOW_CONTROLS;
	}

	if (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::CHANNEL_SPLIT)
	{
		return CHANNEL_CONTROLS;
	}

	return {};
}

// 대표 호출 위치 · Try_SetEffectMaterialDomainValue
// Bindings에서 strId 값이 strControlId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const CONTROL_BINDING* Find_Binding(const EFFECT_ELEMENT_DESC& Element, const string_view strControlId)
{
	const span<const CONTROL_BINDING> Bindings = Get_Bindings(Get_EffectMaterialAuthoringDomain(Element));
	const auto Found = std::find_if(
		Bindings.begin(),
		Bindings.end(),
		[strControlId](const CONTROL_BINDING& Binding)
		{
			return Binding.Control.strId == strControlId;
		});

	return Found == Bindings.end() ? nullptr : &*Found;
}

// 호출 위치 · Try_ReadEffectMaterialDomainValue
// Source.Scalars에서 strName 값이 strName와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const EFFECT_NAMED_FLOAT_DESC* Find_Scalar(const EFFECT_SOURCE_MATERIAL_DESC& Source, const string_view strName)
{
	const auto Found = std::find_if(
		Source.Scalars.begin(),
		Source.Scalars.end(),
		[strName](const EFFECT_NAMED_FLOAT_DESC& Value)
		{
			return Value.strName == strName;
		});

	return Found == Source.Scalars.end() ? nullptr : &*Found;
}

// 호출 위치 · Try_ReadEffectMaterialDomainValue
// Source.Vectors에서 strName 값이 strName와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const EFFECT_NAMED_FLOAT4_DESC* Find_Vector(const EFFECT_SOURCE_MATERIAL_DESC& Source, const string_view strName)
{
	const auto Found = std::find_if(
		Source.Vectors.begin(),
		Source.Vectors.end(),
		[strName](const EFFECT_NAMED_FLOAT4_DESC& Value)
		{
			return Value.strName == strName;
		});

	return Found == Source.Vectors.end() ? nullptr : &*Found;
}

// 호출 위치 · Is_EffectMaterialDomainValueModified
// Element.AuthoringOverrides.Scalars의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
bool_t Has_Override(const EFFECT_ELEMENT_DESC& Element, const string_view strName, const bool_t bVector)
{
	if (bVector)
	{
		return std::any_of(
			Element.AuthoringOverrides.Colors.begin(),
			Element.AuthoringOverrides.Colors.end(),
			[strName](const EFFECT_AUTHORING_COLOR_OVERRIDE_DESC& Value)
			{
				return Value.strName == strName;
			});
	}

	return std::any_of(
		Element.AuthoringOverrides.Scalars.begin(),
		Element.AuthoringOverrides.Scalars.end(),
		[strName](const EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC& Value)
		{
			return Value.strName == strName;
		});
}

// 호출 위치 · Get_EffectMaterialAuthoringDomain
// Source, Parameters를 Build_ArtistParameters에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t Matches_Program(const EFFECT_ELEMENT_DESC& Element, const ARTIST_PROGRAM_DESC& Program)
{
	const EFFECT_SOURCE_MATERIAL_DESC& Source = Element.Material.SourceMaterial;

	if (Element.Material.strTemplateId != EFFECT_SOURCE_MATERIAL_TEMPLATE_ID || !Source.bEnabled ||
		Source.strProfileId != Program.strProfileId || Source.strParentMaterialPath != Program.strParentMaterialPath ||
		Element.Material.strSourceMaterialPath != Program.strSourceMaterialPath ||
		Element.Material.eRenderProfile != Program.eRenderProfile || Element.Material.Execution.bEnabled ||
		Element.Material.Execution.bFailClosed || Source.StaticSwitches.size() != Program.StaticSwitches.size())
	{
		return false;
	}

	for (const ARTIST_SWITCH_DESC& Switch : Program.StaticSwitches)
	{
		const auto Count = std::count_if(
			Source.StaticSwitches.begin(),
			Source.StaticSwitches.end(),
			[&Switch](const EFFECT_NAMED_BOOL_DESC& Value)
			{
				return Value.strName == Switch.strName && Value.bValue == Switch.bValue;
			});

		// 판단 1. 프로그램이 필요로 하는 정적 스위치는 각 이름이 정확히 한 번 있어야 한다. 빠뜨렸거나 같은 스위치를 중복한 재질의 매개변수를 이 프로그램으로 읽지 않는다.
		if (Count != 1)
		{
			return false;
		}
	}

	array<float4_t, 32u> Parameters{};

	return Build_ArtistParameters(Source, Parameters);
}

// 대표 호출 위치 · Try_AssignEffectMaterialDomain
// Element.eKind, SourceRecipe.strRendererShape 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool_t Is_CompatibleCarrier(const EFFECT_ELEMENT_DESC& Element, const EFFECT_MATERIAL_AUTHORING_DOMAIN eDomain)
{
	return (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED && Element.eKind == EFFECT_ELEMENT_KIND::TRAIL &&
			Element.SourceRecipe.strRendererShape == "ribbon") ||
		   (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::CHANNEL_SPLIT &&
			Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && Element.SourceRecipe.strRendererShape == "sprite");
}
NS_END

using namespace EffectMaterialDomainAuthoringPrivate;

// 대표 호출 위치 · Find_Binding
// Find_ArtistProgram에 Material.SourceMaterial.strRuntimeShaderProfileId를 인자로 전달한다.
Client::EFFECT_MATERIAL_AUTHORING_DOMAIN Client::Get_EffectMaterialAuthoringDomain(const EFFECT_ELEMENT_DESC& Element)
{
	const EFFECT_MATERIAL_DESC& Material = Element.Material;

	if (Material.strTemplateId == EFFECT_STANDARD_MATERIAL_TEMPLATE_ID && !Material.SourceMaterial.bEnabled &&
		!Material.Execution.bEnabled && !Material.Execution.bFailClosed)
	{
		return EFFECT_MATERIAL_AUTHORING_DOMAIN::STANDARD;
	}

	const ARTIST_PROGRAM_DESC* pProgram = Find_ArtistProgram(Material.SourceMaterial.strRuntimeShaderProfileId);

	// 판단 1. pProgram의 멤버 iProfileIndex에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (pProgram == nullptr || !Matches_Program(Element, *pProgram))
	{
		return EFFECT_MATERIAL_AUTHORING_DOMAIN::END;
	}

	const EFFECT_MATERIAL_AUTHORING_DOMAIN eDomain =
		pProgram->iProfileIndex == FLOW_PROGRAM || pProgram->iProfileIndex == FLOW_EQUIVALENT_PROGRAM
			? EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED
		: pProgram->iProfileIndex == CHANNEL_PROGRAM ? EFFECT_MATERIAL_AUTHORING_DOMAIN::CHANNEL_SPLIT
													 : EFFECT_MATERIAL_AUTHORING_DOMAIN::END;

	return Is_CompatibleCarrier(Element, eDomain) ? eDomain : EFFECT_MATERIAL_AUTHORING_DOMAIN::END;
}

// 호출 위치 · Effect_Tool_DomainDetail.cpp의 CEffect_Tool::Render_MaterialDomainDetail
// eDomain 값이 EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED와 같은 경우 FLOW_CONTROL_VIEWS를 반환한다.
span<const Client::EFFECT_MATERIAL_DOMAIN_CONTROL> Client::Get_EffectMaterialDomainControls(
	const EFFECT_MATERIAL_AUTHORING_DOMAIN eDomain)
{
	// 판단 1. EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED 상태에서는 호출자에게 FLOW_CONTROL_VIEWS를 반환한다.
	if (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED)
	{
		return FLOW_CONTROL_VIEWS;
	}

	if (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::CHANNEL_SPLIT)
	{
		return CHANNEL_CONTROL_VIEWS;
	}

	return {};
}

// 호출 위치 · Effect_Tool_DomainDetail.cpp의 CEffect_Tool::Render_MaterialDomainDetail
bool_t Client::Try_AssignEffectMaterialDomain(
	const EFFECT_MATERIAL_AUTHORING_DOMAIN eDomain, EFFECT_ELEMENT_DESC& Element, string& strOutError)
{
	strOutError.clear();

	const EFFECT_MATERIAL_AUTHORING_DOMAIN eCurrent = Get_EffectMaterialAuthoringDomain(Element);

	if (eDomain != EFFECT_MATERIAL_AUTHORING_DOMAIN::END && eDomain == eCurrent)
	{
		return true;
	}

	// 판단 1. 수동 simulation을 먼저 준비한 빈 재질만 변환한다. 재질 교체로 texture나 원본을 버리지 않는다.
	if (!Is_ManualParticleElement(Element) || eCurrent != EFFECT_MATERIAL_AUTHORING_DOMAIN::STANDARD ||
		!Is_CompatibleCarrier(Element, eDomain) || !Element.AuthoringOverrides.Is_Empty() ||
		!Element.ResourceBindings.empty())
	{
		strOutError =
			"Choose this surface on a blank manual Ribbon or Sprite before binding textures. Existing material and resources were preserved.";
		return false;
	}

	const ARTIST_PROGRAM_DESC* pProgram = Find_ArtistNativeCarrierProgram(
		eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED ? FLOW_PROGRAM : CHANNEL_PROGRAM);

	// 판단 2. pProgram의 멤버 strSourceMaterialPath에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (pProgram == nullptr || pProgram->bMesh || pProgram->bModelCue ||
		pProgram->strRendererShape != Element.SourceRecipe.strRendererShape)
	{
		strOutError = "The compiled surface contract is unavailable for this carrier.";
		return false;
	}

	EFFECT_ELEMENT_DESC Staged = Element;
	EFFECT_MATERIAL_DESC Material;
	Material.strTemplateId = "effect.source_material";
	Material.strSourceMaterialPath = pProgram->strSourceMaterialPath;
	Material.eRenderProfile = pProgram->eRenderProfile;
	EFFECT_SOURCE_MATERIAL_DESC& Source = Material.SourceMaterial;
	Source.bEnabled = true;
	Source.eStatus = EFFECT_SOURCE_MATERIAL_STATUS::RECONSTRUCTED_PROFILE;
	Source.strProfileId = pProgram->strProfileId;
	Source.strRuntimeShaderProfileId = pProgram->strRuntimeProfileId;
	Source.strParentMaterialPath = pProgram->strParentMaterialPath;

	// 판단 3. Source.Textures에 넣을 값은 pProgram->TextureNames의 각 항목에서 가져온다.
	for (const string_view strName : pProgram->TextureNames)
	{
		EFFECT_NAMED_TEXTURE_DESC Texture;
		Texture.strName = strName;
		Texture.strSamplingEvidence = "manual.texture-binding.v1";
		Source.Textures.push_back(std::move(Texture));
	}

	for (const CONTROL_BINDING& Binding : Get_Bindings(eDomain))
	{
		if (Binding.bVector)
		{
			Source.Vectors.push_back({string(Binding.strFirstName), {}, Binding.DefaultValue});
		}
		else
		{
			Source.Scalars.push_back({string(Binding.strFirstName), {}, Binding.DefaultValue.x});

			if (!Binding.strSecondName.empty())
			{
				Source.Scalars.push_back({string(Binding.strSecondName), {}, Binding.DefaultValue.y});
			}
		}
	}

	for (const ARTIST_SWITCH_DESC& Switch : pProgram->StaticSwitches)
	{
		Source.StaticSwitches.push_back({string(Switch.strName), {}, Switch.bValue});
	}

	array<float4_t, 32u> Parameters{};

	if (!Build_ArtistParameters(Source, Parameters))
	{
		strOutError = "Surface controls no longer match the compiled material layout.";
		return false;
	}

	// shader가 소비하는 입자별 입력을 기존 수동 simulation에만 추가한다. 기존 곡선은 보존한다.
	const bool_t bHasDynamic = std::any_of(
		Staged.SourceRecipe.Modules.begin(),
		Staged.SourceRecipe.Modules.end(),
		[](const EFFECT_SOURCE_MODULE_DESC& Module)
		{
			return Module.strClassName == "particlemoduleparameterdynamic";
		});

	if (!bHasDynamic &&
		!Try_AddManualParticleModule(Staged, EFFECT_MANUAL_PARTICLE_MODULE_KIND::DYNAMIC_PARAMETER, strOutError))
	{
		return false;
	}

	if (!bHasDynamic)
	{
		// 새 입력은 warp/separation을 0으로 시작한다. opacity의 Z=1은 유지해야
		// sin((texture + bias) * scale * Z * 2pi)가 항상 0이 되는 것을 막는다.
		EFFECT_SOURCE_MODULE_DESC& Dynamic = Staged.SourceRecipe.Modules.back();
		const auto FirstInput = std::find_if(
			Dynamic.Distributions.begin(),
			Dynamic.Distributions.end(),
			[](const EFFECT_DISTRIBUTION_DESC& Distribution)
			{
				return Distribution.strPropertyPath == "dynamicparams[0].paramvalue";
			});

		// 판단 4. Dynamic.Distributions의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (FirstInput == Dynamic.Distributions.end())
		{
			strOutError = "The manual particle input layout no longer matches this surface.";
			return false;
		}

		FirstInput->vDefaultMinimum.x = 0.f;
		FirstInput->vDefaultMaximum.x = 0.f;
	}

	Staged.Material = std::move(Material);
	Element = std::move(Staged);

	return true;
}

// 대표 호출 위치 · Try_SetEffectMaterialDomainValue
// pBinding가 null인 경우 false를 반환한다. Value 값을 인자 OutValue에 기록한다. 입력 Element와 strControlId를 Find_Binding에 전달한다.
bool_t Client::Try_ReadEffectMaterialDomainValue(
	const EFFECT_ELEMENT_DESC& Element, const string_view strControlId, float4_t& OutValue, string& strOutError)
{
	strOutError.clear();

	const CONTROL_BINDING* pBinding = Find_Binding(Element, strControlId);

	// 판단 1. pBinding의 멤버 bVector에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (pBinding == nullptr)
	{
		strOutError = "This material does not consume the requested surface control.";
		return false;
	}

	const EFFECT_SOURCE_MATERIAL_DESC& Source = Element.Material.SourceMaterial;
	float4_t Value{};

	if (pBinding->bVector)
	{
		const EFFECT_NAMED_FLOAT4_DESC* pValue = Find_Vector(Source, pBinding->strFirstName);

		if (pValue == nullptr)
		{
			strOutError = "Surface color input is missing.";
			return false;
		}

		Value = pValue->vValue;
	}
	else
	{
		const EFFECT_NAMED_FLOAT_DESC* pFirst = Find_Scalar(Source, pBinding->strFirstName);
		const EFFECT_NAMED_FLOAT_DESC* pSecond =
			pBinding->strSecondName.empty() ? nullptr : Find_Scalar(Source, pBinding->strSecondName);

		// 판단 2. pFirst의 멤버 fValue에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (pFirst == nullptr || (!pBinding->strSecondName.empty() && pSecond == nullptr))
		{
			strOutError = "Surface scalar input is missing.";
			return false;
		}

		Value.x = pFirst->fValue;
		Value.y = pSecond == nullptr ? 0.f : pSecond->fValue;
	}

	OutValue = Value;

	return true;
}

// 호출 위치 · Effect_Tool_DomainDetail.cpp의 CEffect_Tool::Render_MaterialDomainDetail
// pBinding가 null인 경우 false를 반환한다. Staged의 내용을 Element로 이동해 보관한다. 입력 strOutError와 Staged, Color를 CEffectDocumentCodec::Set_AuthoringColorOverride에 전달한다.
bool_t Client::Try_SetEffectMaterialDomainValue(
	EFFECT_ELEMENT_DESC& Element, const string_view strControlId, const float4_t& Value, string& strOutError)
{
	strOutError.clear();

	const CONTROL_BINDING* pBinding = Find_Binding(Element, strControlId);

	// 판단 1. pBinding의 멤버 Control에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (pBinding == nullptr)
	{
		strOutError = "This material does not consume the requested surface control.";
		return false;
	}

	const array<f32_t, 4u> Components = {Value.x, Value.y, Value.z, Value.w};

	for (uint32_t i = 0u; i < pBinding->Control.iComponentCount; ++i)
	{
		if (!std::isfinite(Components[i]) || Components[i] < pBinding->Control.fMinimum ||
			Components[i] > pBinding->Control.fMaximum)
		{
			strOutError = "Surface value is outside its finite editing range.";
			return false;
		}
	}

	EFFECT_ELEMENT_DESC Staged = Element;

	if (pBinding->bVector)
	{
		float4_t Existing{};

		if (!Try_ReadEffectMaterialDomainValue(Element, strControlId, Existing, strOutError))
		{
			return false;
		}

		const float4_t Color = {Value.x, Value.y, Value.z, Existing.w};

		if (!CEffectDocumentCodec::Set_AuthoringColorOverride(Staged, pBinding->strFirstName, Color, strOutError))
		{
			return false;
		}
	}
	else if (
		!CEffectDocumentCodec::Set_AuthoringScalarOverride(Staged, pBinding->strFirstName, Value.x, strOutError) ||
		(!pBinding->strSecondName.empty() &&
		 !CEffectDocumentCodec::Set_AuthoringScalarOverride(Staged, pBinding->strSecondName, Value.y, strOutError)))
	{
		return false;
	}

	Element = std::move(Staged);

	return true;
}

// 호출 위치 · Effect_Tool_DomainDetail.cpp의 CEffect_Tool::Render_MaterialDomainDetail
// pBinding가 null인 경우 false를 반환한다. Staged의 내용을 Element로 이동해 보관한다. 입력 Element와 strControlId를 Find_Binding에 전달한다.
bool_t Client::Try_ResetEffectMaterialDomainValue(
	EFFECT_ELEMENT_DESC& Element, const string_view strControlId, string& strOutError)
{
	strOutError.clear();

	const CONTROL_BINDING* pBinding = Find_Binding(Element, strControlId);

	// 판단 1. pBinding의 멤버 strFirstName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (pBinding == nullptr)
	{
		strOutError = "This material does not consume the requested surface control.";
		return false;
	}

	EFFECT_ELEMENT_DESC Staged = Element;
	const auto Reset = [&Staged, &strOutError](const string_view strName, const bool_t bVector)
	{
		if (strName.empty() || !Has_Override(Staged, strName, bVector))
		{
			return true;
		}

		return bVector ? CEffectDocumentCodec::Reset_AuthoringColorOverride(Staged, strName, strOutError)
					   : CEffectDocumentCodec::Reset_AuthoringScalarOverride(Staged, strName, strOutError);
	};

	if (!Reset(pBinding->strFirstName, pBinding->bVector) || !Reset(pBinding->strSecondName, false))
	{
		return false;
	}

	Element = std::move(Staged);

	return true;
}

// 호출 위치 · Effect_Tool_DomainDetail.cpp의 CEffect_Tool::Render_MaterialDomainDetail
// 입력 Element와 strControlId를 Find_Binding에 전달한다.
bool_t Client::Is_EffectMaterialDomainValueModified(const EFFECT_ELEMENT_DESC& Element, const string_view strControlId)
{
	const CONTROL_BINDING* pBinding = Find_Binding(Element, strControlId);

	return pBinding != nullptr &&
		   (Has_Override(Element, pBinding->strFirstName, pBinding->bVector) ||
			(!pBinding->strSecondName.empty() && Has_Override(Element, pBinding->strSecondName, false)));
}

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots
// strTextureName가 "flowtex"이면 "Flow"로 대응한다. 매핑이 없으면 {}를 반환한다.
string_view Client::Get_EffectMaterialDomainTextureLabel(
	const EFFECT_ELEMENT_DESC& Element, const string_view strTextureName)
{
	const EFFECT_MATERIAL_AUTHORING_DOMAIN eDomain = Get_EffectMaterialAuthoringDomain(Element);

	if (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED)
	{
		if (strTextureName == "flowtex")
		{
			return "Flow";
		}

		if (strTextureName == "diff_tex")
		{
			return "Color";
		}

		if (strTextureName == "opacity_tex")
		{
			return "Opacity";
		}

		if (strTextureName == "mask_tex")
		{
			return "Mask";
		}
	}

	if (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::CHANNEL_SPLIT && strTextureName == "main_tex")
	{
		return "Color";
	}

	return {};
}

// 호출 위치 · Effect_ParticleDomainAuthoring.cpp의 Get_ParticleDomainControls
// 입력 Element를 Get_EffectMaterialAuthoringDomain에 전달한다.
string_view Client::Get_EffectMaterialDomainDynamicLabel(const EFFECT_ELEMENT_DESC& Element, const uint32_t iComponent)
{
	const EFFECT_MATERIAL_AUTHORING_DOMAIN eDomain = Get_EffectMaterialAuthoringDomain(Element);

	if (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::FLOW_MASKED)
	{
		if (iComponent == 0u)
		{
			return "Flow Warp";
		}

		if (iComponent == 2u)
		{
			return "Opacity Wave";
		}
	}

	if (eDomain == EFFECT_MATERIAL_AUTHORING_DOMAIN::CHANNEL_SPLIT && iComponent == 0u)
	{
		return "Channel Separation";
	}

	return {};
}
