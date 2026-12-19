#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "imgui.h"
#include "Effect_ThumbnailCache.h"
#include "Effect_ManualParticleAuthoring.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Effect_Artist31470ShaderRegistry.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_DocumentRenderer.h"
#include "Effect_MaterialTemplate.h"
#include "Effect_RuntimeAuthority.h"
#include "Effect_VisualProgramCorpus.h"
#include "Logic_DimensionMaster.h"
#include "MapEffectPlayer.h"
#include "Model.h"
#include "Transform.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

// 스칼라 위젯의 표시 이름·도움말과 허용 범위·스텝을 묶는다. 같은 정의로 값을 표시하고 수정해야 슬라이더와 실제 허용치가 어긋나지 않는다.
struct CEffect_Tool::SCALAR_CONTROL_DESC final
{
	string_view strName;
	string_view strLabel;
	string_view strTooltip;
	f32_t fMinimum = 0.f;
	f32_t fMaximum = 1.f;
	f32_t fStep = 0.01f;
	const char* pFormat = "%.3f";
};

// 벡터 편집기의 RGB 상한과 알파 편집 여부를 이름·표시 문구와 함께 둔다. 다른 벡터에 같은 UI를 사용해도 채널별 제약을 구분할 수 있다.
struct CEffect_Tool::VECTOR_CONTROL_DESC final
{
	string_view strName;
	string_view strLabel;
	string_view strTooltip;
	f32_t fRgbMaximum = 1.f;
	bool_t bEditAlpha = false;
};

// 선택한 재질들의 동일 이름 파라미터가 같은 값인지와 대표 스칼라 값을 함께 둔다. 값이 섞인 다중 선택을 단일 값으로 오해하지 않게 한다.
struct CEffect_Tool::SCALAR_CONTROL final
{
	string strName;
	f32_t fValue = 0.f;
	bool_t bConsistent = true;
};

// 여러 재질에서 읽은 벡터 값과 일치 여부를 함께 보관한다. 혼합 상태와 실제 선택 색을 편집 화면에서 구별한다.
struct CEffect_Tool::VECTOR_CONTROL final
{
	string strName;
	float4_t vValue{};
	bool_t bConsistent = true;
};

bool CEffect_Tool::Matches_OrderedScalars(
	const EFFECT_MATERIAL_EXECUTION_DESC& Execution, const span<const string_view>& Names, const size_t iCount)
{
	if (Execution.iScalarCount != iCount || Execution.Scalars.size() != iCount || iCount > Names.size())
	{
		return false;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0u; i < iCount; ++i)
	{
		if (Execution.Scalars[i].strName != Names[i] || Execution.Scalars[i].iPackedIndex != i)
		{
			return false;
		}
	}

	return true;
}

bool CEffect_Tool::Matches_OrderedVectors(
	const EFFECT_MATERIAL_EXECUTION_DESC& Execution, const span<const string_view>& Names)
{
	if (Execution.iVectorCount != Names.size() || Execution.Vectors.size() != Names.size())
	{
		return false;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0u; i < Names.size(); ++i)
	{
		if (Execution.Vectors[i].strName != Names[i] || Execution.Vectors[i].iPackedIndex != i)
		{
			return false;
		}
	}

	return true;
}

bool CEffect_Tool::Matches_ScalarBounds(
	const EFFECT_MATERIAL_EXECUTION_DESC& Execution, const span<const array<f32_t, 2u>>& Bounds)
{
	if (Execution.Scalars.size() != Bounds.size())
	{
		return false;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0u; i < Bounds.size(); ++i)
	{
		const f32_t fValue = Execution.Scalars[i].fValue;

		// 판단 1-1. fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(fValue) || fValue < Bounds[i][0u] || fValue > Bounds[i][1u])
		{
			return false;
		}
	}

	return true;
}

bool CEffect_Tool::Matches_VectorBounds(
	const EFFECT_MATERIAL_EXECUTION_DESC& Execution, const array<f32_t, 2u>& RgbMaximums)
{
	if (Execution.Vectors.size() != RgbMaximums.size())
	{
		return false;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0u; i < RgbMaximums.size(); ++i)
	{
		const float4_t Value = Execution.Vectors[i].vValue;

		// 판단 1-1. Value.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(Value.x) || !std::isfinite(Value.y) || !std::isfinite(Value.z) || !std::isfinite(Value.w) ||
			Value.x < 0.f || Value.y < 0.f || Value.z < 0.f || Value.x > RgbMaximums[i] || Value.y > RgbMaximums[i] ||
			Value.z > RgbMaximums[i] || Value.w < 0.f || Value.w > 1.f)
		{
			return false;
		}
	}

	return true;
}

auto CEffect_Tool::Find_MaterialScalar(EFFECT_ELEMENT_DESC& Element, const string_view strName)
	-> const EFFECT_MATERIAL_SCALAR_PARAMETER_DESC*
{
	const auto Found =
		ranges::find(Element.Material.Execution.Scalars, strName, &EFFECT_MATERIAL_SCALAR_PARAMETER_DESC::strName);

	return Found == Element.Material.Execution.Scalars.end() ? nullptr : &*Found;
}

auto CEffect_Tool::Find_MaterialVector(EFFECT_ELEMENT_DESC& Element, const string_view strName)
	-> const EFFECT_MATERIAL_VECTOR_PARAMETER_DESC*
{
	const auto Found =
		ranges::find(Element.Material.Execution.Vectors, strName, &EFFECT_MATERIAL_VECTOR_PARAMETER_DESC::strName);

	return Found == Element.Material.Execution.Vectors.end() ? nullptr : &*Found;
}

auto CEffect_Tool::Find_MaterialScalarOverride(EFFECT_ELEMENT_DESC& Element, const string_view strName)
	-> const EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC*
{
	const auto Found =
		ranges::find(Element.AuthoringOverrides.Scalars, strName, &EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC::strName);

	return Found == Element.AuthoringOverrides.Scalars.end() ? nullptr : &*Found;
}

auto CEffect_Tool::Has_MaterialColorOverride(EFFECT_ELEMENT_DESC& Element, const string_view strName)
{
	return (
		ranges::find(Element.AuthoringOverrides.Colors, strName, &EFFECT_AUTHORING_COLOR_OVERRIDE_DESC::strName) !=
		Element.AuthoringOverrides.Colors.end());
}

void CEffect_Tool::Render_TunedScalar(
	EFFECT_ELEMENT_DESC& Element,
	bool_t& bChanged,
	const SCALAR_CONTROL_DESC& Control,
	const f32_t fMinimum,
	const f32_t fMaximum)
{
	const EFFECT_MATERIAL_SCALAR_PARAMETER_DESC* pParameter = Find_MaterialScalar(Element, Control.strName);

	if (nullptr == pParameter || fMaximum < fMinimum)
	{
		return;
	}

	ImGui::PushID(Control.strName.data());
	f32_t fValue = pParameter->fValue;

	if (ImGui::DragFloat(
			Control.strLabel.data(),
			&fValue,
			Control.fStep,
			fMinimum,
			fMaximum,
			Control.pFormat,
			ImGuiSliderFlags_AlwaysClamp))
	{
		fValue = std::clamp(fValue, fMinimum, fMaximum);
		string strError;

		if (CEffectDocumentCodec::Set_AuthoringScalarOverride(Element, Control.strName, fValue, strError))
		{
			bChanged = true;
		}
		else
		{
			m_EffectDetail.strStatus = "Project Tuned scalar rejected: " + strError;
		}
	}

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s\nAllowed: %g .. %g", Control.strTooltip.data(), fMinimum, fMaximum);
	}

	const EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC* pOverride = Find_MaterialScalarOverride(Element, Control.strName);

	// 판단 2. pOverride의 참조를 얻은 경우에만 멤버 fCompilerValue에 접근한다.
	if (nullptr != pOverride)
	{
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.22f, 1.f), "Modified");
		bool_t bResetKeepsFadeInterval = true;

		if (Control.strName == "water.fade-start-seconds")
		{
			const EFFECT_MATERIAL_SCALAR_PARAMETER_DESC* pFadeEnd =
				Find_MaterialScalar(Element, "water.fade-end-seconds");

			bResetKeepsFadeInterval = nullptr != pFadeEnd && pFadeEnd->fValue > pOverride->fCompilerValue;
		}
		else if (Control.strName == "water.fade-end-seconds")
		{
			const EFFECT_MATERIAL_SCALAR_PARAMETER_DESC* pFadeStart =
				Find_MaterialScalar(Element, "water.fade-start-seconds");

			bResetKeepsFadeInterval = nullptr != pFadeStart && pOverride->fCompilerValue > pFadeStart->fValue;
		}

		if (!bResetKeepsFadeInterval)
		{
			// 판단 2-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Reset the other fade boundary first.");
			}
		}
		else
		{
			ImGui::SameLine();

			if (ImGui::SmallButton("Reset to Baseline"))
			{
				string strError;

				if (CEffectDocumentCodec::Reset_AuthoringScalarOverride(Element, Control.strName, strError))
				{
					bChanged = true;
				}
				else
				{
					m_EffectDetail.strStatus = "Project Tuned scalar reset rejected: " + strError;
				}
			}
		}
	}

	ImGui::PopID();
}

void CEffect_Tool::Render_TunedVector(
	EFFECT_ELEMENT_DESC& Element, bool_t& bChanged, const VECTOR_CONTROL_DESC& Control)
{
	const EFFECT_MATERIAL_VECTOR_PARAMETER_DESC* pParameter = Find_MaterialVector(Element, Control.strName);

	// 판단 1. pParameter의 멤버 vValue에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pParameter)
	{
		return;
	}

	ImGui::PushID(Control.strName.data());
	float4_t vValue = pParameter->vValue;
	const bool_t bEdited =
		Control.bEditAlpha
			? ImGui::ColorEdit4(Control.strLabel.data(), &vValue.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR)
			: ImGui::ColorEdit3(
				  Control.strLabel.data(),
				  &vValue.x,
				  ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);

	if (bEdited)
	{
		vValue.x = std::clamp(vValue.x, 0.f, Control.fRgbMaximum);
		vValue.y = std::clamp(vValue.y, 0.f, Control.fRgbMaximum);
		vValue.z = std::clamp(vValue.z, 0.f, Control.fRgbMaximum);

		if (Control.bEditAlpha)
		{
			vValue.w = std::clamp(vValue.w, 0.f, 1.f);
		}

		string strError;

		if (CEffectDocumentCodec::Set_AuthoringColorOverride(Element, Control.strName, vValue, strError))
		{
			bChanged = true;
		}
		else
		{
			m_EffectDetail.strStatus = "Project Tuned color rejected: " + strError;
		}
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"%s\nRGB allowed: 0 .. %g%s",
			Control.strTooltip.data(),
			Control.fRgbMaximum,
			Control.bEditAlpha ? "; alpha: 0 .. 1" : "");
	}

	if (Has_MaterialColorOverride(Element, Control.strName))
	{
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.22f, 1.f), "Modified");
		ImGui::SameLine();

		if (ImGui::SmallButton("Reset to Baseline"))
		{
			string strError;

			if (CEffectDocumentCodec::Reset_AuthoringColorOverride(Element, Control.strName, strError))
			{
				bChanged = true;
			}
			else
			{
				m_EffectDetail.strStatus = "Project Tuned color reset rejected: " + strError;
			}
		}
	}

	ImGui::PopID();
}

// 현재 도구 창에 “Project Tuned Surface”, “Water Tint”, “Water Coverage” 항목을 구성해 표시한다.
bool_t CEffect_Tool::Render_ProjectTunedSurfaceParameters(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	constexpr uint32_t WATER_DROPLET_BURST_OPCODE = 1003u;
	constexpr uint32_t GLASS_MESH_OPCODE = 1004u;
	const EFFECT_MATERIAL_EXECUTION_DESC& Execution = Element.Material.Execution;
	const bool_t bReservedProjectTunedOpcode =
		Execution.iOpcode == WATER_DROPLET_BURST_OPCODE || Execution.iOpcode == GLASS_MESH_OPCODE;

	if (!bReservedProjectTunedOpcode)
	{
		return false;
	}

	const bool_t bProjectTunedRuntimeV2 =
		Execution.bEnabled && Execution.eFidelity == EFFECT_MATERIAL_EXECUTION_FIDELITY::PROJECT_TUNED_APPROX &&
		Execution.eBackend == EFFECT_MATERIAL_EXECUTION_BACKEND::RUNTIME_MATERIAL_V2;

	/* These two packets are deliberately edited by semantic name. Packed index
	   remains transport ABI and never becomes an artist-facing control. Returning
	   true even for a malformed packet keeps the generic +/-100000 editor hidden. */
	// CEffect_Tool::Render_ProjectTunedSurfaceParameters의 WATER_CONTROLS 표에서 한 행을 구성한다. strName, strLabel를 같은 행에서 읽는다.

	// CEffect_Tool::Render_ProjectTunedSurfaceParameters의 WATER_COLORS 표에서 한 행을 구성한다. strName, strLabel를 같은 행에서 읽는다.

	static constexpr array<string_view, 16u> WATER_SCALAR_NAMES = {
		{"water.noise-tiling",
		 "water.pan-x",
		 "water.pan-y",
		 "water.second-octave-scale",
		 "water.flow-warp",
		 "water.mask-threshold",
		 "water.edge-softness",
		 "water.rim-width",
		 "water.coverage-power",
		 "water.body-strength",
		 "water.rim-strength",
		 "water.distortion-strength",
		 "water.alpha-gain",
		 "water.fade-start-seconds",
		 "water.fade-end-seconds",
		 "water.card-feather"}};
	static constexpr array<string_view, 2u> WATER_VECTOR_NAMES = {{"water.body-color", "water.rim-color"}};
	static constexpr array<array<f32_t, 2u>, 16u> WATER_SCALAR_BOUNDS = {
		{{{0.01f, 16.f}},
		 {{-8.f, 8.f}},
		 {{-8.f, 8.f}},
		 {{0.5f, 8.f}},
		 {{0.f, 0.25f}},
		 {{0.f, 1.f}},
		 {{0.1f, 8.f}},
		 {{0.001f, 0.5f}},
		 {{0.1f, 4.f}},
		 {{0.f, 8.f}},
		 {{0.f, 8.f}},
		 {{-0.025f, 0.025f}},
		 {{0.f, 4.f}},
		 {{0.f, 5.f}},
		 {{0.001f, 5.f}},
		 {{0.001f, 0.49f}}}};
	static constexpr array<SCALAR_CONTROL_DESC, 10u> WATER_CONTROLS = {
		{{"water.mask-threshold",
		  "Coverage Cutoff",
		  "Fluid-mask cutoff. Lower values retain more of the droplet card.",
		  0.f,
		  1.f,
		  0.001f,
		  "%.3f"},
		 {"water.edge-softness",
		  "Edge AA Width",
		  "Multiplies derivative-based mask antialiasing; this is not blur radius.",
		  0.1f,
		  8.f,
		  0.01f,
		  "%.3f"},
		 {"water.rim-width",
		  "Fluid Rim Width",
		  "Distance between the outer fluid threshold and the bright inner rim.",
		  0.001f,
		  0.5f,
		  0.001f,
		  "%.3f"},
		 {"water.coverage-power",
		  "Body Coverage Power",
		  "Shapes body coverage after the texture mask without changing the card silhouette.",
		  0.1f,
		  4.f,
		  0.01f,
		  "%.3f"},
		 {"water.body-strength", "Body Radiance", "Linear-HDR strength of the droplet body.", 0.f, 8.f, 0.01f, "%.3f"},
		 {"water.rim-strength",
		  "Rim Radiance",
		  "Linear-HDR strength of the texture and spherical Fresnel rim.",
		  0.f,
		  8.f,
		  0.01f,
		  "%.3f"},
		 {"water.flow-warp",
		  "Flow Warp (UV)",
		  "Maximum signed-flow displacement applied before sampling the fluid mask.",
		  0.f,
		  0.25f,
		  0.001f,
		  "%.4f"},
		 {"water.distortion-strength",
		  "Refraction / Distortion (UV)",
		  "Signed RT1 distortion strength. Zero disables scene refraction.",
		  -0.025f,
		  0.025f,
		  0.0001f,
		  "%.5f"},
		 {"water.fade-start-seconds",
		  "Surface Fade Start (s)",
		  "Effect-local time at which the project-tuned surface begins fading.",
		  0.f,
		  5.f,
		  0.001f,
		  "%.4f"},
		 {"water.fade-end-seconds",
		  "Surface Fade End (s)",
		  "Effect-local time at which the project-tuned surface reaches zero.",
		  0.f,
		  5.f,
		  0.001f,
		  "%.4f"}}};
	static constexpr array<VECTOR_CONTROL_DESC, 2u> WATER_COLORS = {
		{{"water.body-color",
		  "Body Tint (Linear HDR)",
		  "Linear RGB 0..4; alpha multiplies body radiance (0..1).",
		  4.f,
		  true},
		 {"water.rim-color",
		  "Rim Tint (Linear HDR)",
		  "Linear RGB 0..8; alpha multiplies rim radiance (0..1).",
		  8.f,
		  true}}};

	static constexpr array<string_view, 8u> GLASS_SCALAR_NAMES = {
		{"CoverageGain",
		 "BodyOpacity",
		 "FresnelPower",
		 "EdgeGain",
		 "CrackGain",
		 "RefractionStrength",
		 "DistortionClamp",
		 "EmissionGain"}};
	static constexpr array<string_view, 2u> GLASS_VECTOR_NAMES = {{"BodyTintLinear", "EdgeTintLinear"}};
	static constexpr array<array<f32_t, 2u>, 8u> GLASS_SCALAR_BOUNDS = {
		{{{0.f, 4.f}},
		 {{0.f, 1.f}},
		 {{0.25f, 16.f}},
		 {{0.f, 8.f}},
		 {{0.f, 4.f}},
		 {{-0.025f, 0.025f}},
		 {{0.f, 0.025f}},
		 {{0.f, 8.f}}}};
	static constexpr array<SCALAR_CONTROL_DESC, 8u> GLASS_CONTROLS = {
		{{"CoverageGain",
		  "Coverage Gain",
		  "Amplifies mesh coverage before the final bounded opacity calculation.",
		  0.f,
		  4.f,
		  0.01f,
		  "%.3f"},
		 {"BodyOpacity",
		  "Body Opacity",
		  "Linear opacity of the glass body before Fresnel and crack accents.",
		  0.f,
		  1.f,
		  0.005f,
		  "%.3f"},
		 {"FresnelPower",
		  "Fresnel Power",
		  "Higher values make the view-angle edge band narrower.",
		  0.25f,
		  16.f,
		  0.05f,
		  "%.3f"},
		 {"EdgeGain", "Edge Gain", "Strength of the view-angle glass edge.", 0.f, 8.f, 0.01f, "%.3f"},
		 {"CrackGain",
		  "Crack Gain",
		  "Strength of crack/coverage detail sampled from the glass texture lane.",
		  0.f,
		  4.f,
		  0.01f,
		  "%.3f"},
		 {"RefractionStrength",
		  "Refraction Strength (UV)",
		  "Signed multiplier for the raw RT1 screen-distortion direction.",
		  -0.025f,
		  0.025f,
		  0.0001f,
		  "%.5f"},
		 {"DistortionClamp",
		  "Maximum Distortion (UV)",
		  "Absolute RT1 clamp applied after Refraction Strength.",
		  0.f,
		  0.025f,
		  0.0001f,
		  "%.5f"},
		 {"EmissionGain",
		  "Emission Gain",
		  "Linear-HDR emission multiplier for the glass body and edge.",
		  0.f,
		  8.f,
		  0.01f,
		  "%.3f"}}};
	static constexpr array<VECTOR_CONTROL_DESC, 2u> GLASS_COLORS = {
		{{"BodyTintLinear", "Body Tint (Linear HDR)", "Linear RGB 0..4; alpha is bounded to 0..1.", 4.f, true},
		 {"EdgeTintLinear", "Edge Tint (Linear HDR)", "Linear RGB 0..8; alpha is bounded to 0..1.", 8.f, true}}};

	const bool_t bWater = Execution.iOpcode == WATER_DROPLET_BURST_OPCODE;
	const bool_t bGlass = Execution.iOpcode == GLASS_MESH_OPCODE;
	const size_t iGlassScalarCount = Execution.Scalars.size();
	const bool_t bPacketEnvelopeValid =
		bProjectTunedRuntimeV2 && !Execution.bFailClosed && !Execution.bAuthoringApproximate &&
		Execution.iVersion == 1u && Execution.iPassIndex == 1u && Execution.strRasterizerState == "RS_Cull_None" &&
		Execution.strDepthStencilState == "DSS_ReadOnly" && Execution.strBlendState == "BS_EffectAlpha" &&
		Execution.iStencilReference == 0u && Execution.iDynamicConsumedMask == 0u &&
		Execution.iDynamicSuppressedMask == 0x0fu && Execution.iParticleColorPolicy == 2u &&
		Execution.iParticleColorConsumedMask == 0x08u && Execution.iParticleColorSuppressedMask == 0x07u &&
		Execution.iStaticInputCount == 0u && Execution.iStaticSelectedMask == 0u &&
		Execution.iStaticConsumedMask == 0u && Execution.iStaticSuppressedMask == 0u &&
		Execution.iRenderInputCount == 6u && Execution.iRenderConsumedMask == 0x2fu &&
		Execution.iRenderSuppressedMask == 0x10u && Execution.ArtistParameters.empty() && Execution.Colors.empty();
	const bool_t bWaterPacketShape = bWater && Execution.iTextureLaneCount == 2u && Execution.iTextureMask == 0x03u &&
									 Execution.TextureLanes.size() == 2u && Execution.iInputCount == 16u &&
									 Execution.InputConsumedMask == array<uint32_t, 2u>{0xffffu, 0u};
	const bool_t bGlassPacketShape = bGlass && Execution.iTextureLaneCount == 1u && Execution.iTextureMask == 0x01u &&
									 Execution.TextureLanes.size() == 1u && Execution.iInputCount == 8u &&
									 Execution.InputConsumedMask == array<uint32_t, 2u>{0xffu, 0u};
	const bool_t bCarrierValid =
		Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && !Element.Material.SourceMaterial.bEnabled &&
		Element.Material.eRenderProfile == EFFECT_RENDER_PROFILE::ALPHA_TWO_SIDED_DEPTH_READ &&
		(!bGlass || Resolve_AuthoringFamily(Element) == EFFECT_AUTHORING_FAMILY::MESH_PARTICLE);
	const bool_t bOccurrenceValid = (bWater && Element.strElementId == "project-tuned.water-burst.2050230.01") ||
									(bGlass && Element.strElementId == "project-tuned.glass-mirror-shards.2050230.01");
	const bool_t bSemanticAbiValid =
		bPacketEnvelopeValid && bCarrierValid && bOccurrenceValid &&
		((bWater && Matches_OrderedScalars(Execution, WATER_SCALAR_NAMES, WATER_SCALAR_NAMES.size()) &&
		  Matches_OrderedVectors(Execution, WATER_VECTOR_NAMES) &&
		  Matches_ScalarBounds(Execution, WATER_SCALAR_BOUNDS) && Matches_VectorBounds(Execution, {4.f, 8.f}) &&
		  bWaterPacketShape && Execution.Scalars[14u].fValue > Execution.Scalars[13u].fValue) ||
		 (bGlass && iGlassScalarCount == GLASS_SCALAR_NAMES.size() &&
		  Matches_OrderedScalars(Execution, GLASS_SCALAR_NAMES, iGlassScalarCount) &&
		  Matches_OrderedVectors(Execution, GLASS_VECTOR_NAMES) &&
		  Matches_ScalarBounds(Execution, GLASS_SCALAR_BOUNDS) && Matches_VectorBounds(Execution, {4.f, 8.f}) &&
		  bGlassPacketShape));

	if (!ImGui::CollapsingHeader("Project Tuned Surface###MaterialParameters", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return true;
	}

	if (!bSemanticAbiValid)
	{
		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Surface parameters are unavailable.");
		}

		return true;
	}

	if (bWater)
	{
		ImGui::SeparatorText("Water Tint");

		for (const VECTOR_CONTROL_DESC& Control : WATER_COLORS)
		{
			Render_TunedVector(Element, bChanged, Control);
		}

		ImGui::SeparatorText("Water Coverage");

		for (size_t i = 0u; i < 6u; ++i)
		{
			Render_TunedScalar(
				Element,
				bChanged,
				WATER_CONTROLS[i],
				WATER_CONTROLS[i].fMinimum,
				WATER_CONTROLS[i].fMaximum);
		}

		ImGui::SeparatorText("Water Flow / Refraction");

		for (size_t i = 6u; i < 8u; ++i)
		{
			Render_TunedScalar(
				Element,
				bChanged,
				WATER_CONTROLS[i],
				WATER_CONTROLS[i].fMinimum,
				WATER_CONTROLS[i].fMaximum);
		}

		ImGui::SeparatorText("Water Surface Timing");

		const EFFECT_MATERIAL_SCALAR_PARAMETER_DESC* pFadeEnd = Find_MaterialScalar(Element, "water.fade-end-seconds");
		const f32_t fFadeStartMaximum =
			nullptr == pFadeEnd
				? std::nextafter(5.f, -(numeric_limits<f32_t>::infinity)())
				: std::nextafter((std::min)(5.f, pFadeEnd->fValue), -(numeric_limits<f32_t>::infinity)());

		Render_TunedScalar(Element, bChanged, WATER_CONTROLS[8u], WATER_CONTROLS[8u].fMinimum, fFadeStartMaximum);

		const EFFECT_MATERIAL_SCALAR_PARAMETER_DESC* pFadeStart =
			Find_MaterialScalar(Element, "water.fade-start-seconds");
		const f32_t fFadeEndMinimum =
			nullptr == pFadeStart
				? std::nextafter(0.f, (numeric_limits<f32_t>::infinity)())
				: std::nextafter((std::max)(0.f, pFadeStart->fValue), (numeric_limits<f32_t>::infinity)());

		Render_TunedScalar(Element, bChanged, WATER_CONTROLS[9u], fFadeEndMinimum, WATER_CONTROLS[9u].fMaximum);
	}
	else
	{
		ImGui::SeparatorText("Glass Tint");

		for (const VECTOR_CONTROL_DESC& Control : GLASS_COLORS)
		{
			Render_TunedVector(Element, bChanged, Control);
		}

		ImGui::SeparatorText("Glass Coverage / Edge");

		for (size_t i = 0u; i < 5u; ++i)
		{
			Render_TunedScalar(
				Element,
				bChanged,
				GLASS_CONTROLS[i],
				GLASS_CONTROLS[i].fMinimum,
				GLASS_CONTROLS[i].fMaximum);
		}

		ImGui::SeparatorText("Glass Refraction");

		for (size_t i = 5u; i < 7u; ++i)
		{
			Render_TunedScalar(
				Element,
				bChanged,
				GLASS_CONTROLS[i],
				GLASS_CONTROLS[i].fMinimum,
				GLASS_CONTROLS[i].fMaximum);
		}

		ImGui::SeparatorText("Glass Emission");
		Render_TunedScalar(
			Element,
			bChanged,
			GLASS_CONTROLS[7u],
			GLASS_CONTROLS[7u].fMinimum,
			GLASS_CONTROLS[7u].fMaximum);
	}

	return true;
}

void CEffect_Tool::Add_ScalarControl(
	vector<SCALAR_CONTROL>& ScalarControls,
	unordered_map<string, size_t>& ScalarCounts,
	const string& strName,
	const f32_t fValue)
{
	if (strName.empty())
	{
		return;
	}

	++ScalarCounts[strName];

	const auto Existing = ranges::find(ScalarControls, strName, &SCALAR_CONTROL::strName);

	// 판단 1. ScalarControls의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 ScalarControls에 결과를 추가한다.
	if (Existing == ScalarControls.end())
	{
		ScalarControls.push_back({strName, fValue, true});
	}
	else if (Existing->fValue != fValue)
	{
		Existing->bConsistent = false;
	}
}

void CEffect_Tool::Add_VectorControl(
	vector<VECTOR_CONTROL>& VectorControls,
	unordered_map<string, size_t>& VectorCounts,
	const string& strName,
	const float4_t& vValue)
{
	if (strName.empty())
	{
		return;
	}

	++VectorCounts[strName];

	const auto Existing = ranges::find(VectorControls, strName, &VECTOR_CONTROL::strName);

	// 판단 1. VectorControls의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 VectorControls에 결과를 추가한다.
	if (Existing == VectorControls.end())
	{
		VectorControls.push_back({strName, vValue, true});
	}
	else if (
		Existing->vValue.x != vValue.x || Existing->vValue.y != vValue.y || Existing->vValue.z != vValue.z ||
		Existing->vValue.w != vValue.w)
	{
		Existing->bConsistent = false;
	}
}

void CEffect_Tool::Add_ExecutionVectors(
	vector<VECTOR_CONTROL>& VectorControls,
	unordered_map<string, size_t>& VectorCounts,
	const vector<EFFECT_MATERIAL_VECTOR_PARAMETER_DESC>& Values)
{
	for (const EFFECT_MATERIAL_VECTOR_PARAMETER_DESC& Value : Values)
	{
		Add_VectorControl(VectorControls, VectorCounts, Value.strName, Value.vValue);
	}
}

// “sRGB Base / Emissive” 편집 컨트롤을 Element.Material.bColorTexturesSRGB에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffect_Tool::Render_AuthoringMaterialParameters(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	if (Render_MaterialDomainDetail(Element, bChanged))
	{
		return;
	}

	if (Render_ProjectTunedSurfaceParameters(Element, bChanged))
	{
		return;
	}

	if (Element.Material.strTemplateId == EFFECT_STANDARD_MATERIAL_TEMPLATE_ID &&
		!Element.Material.SourceMaterial.bEnabled && !Element.Material.Execution.bEnabled &&
		!Element.Material.Execution.bFailClosed &&
		(!Element.SourceRecipe.bEnabled || Is_ManualParticleElement(Element)))
	{
		bChanged |= ImGui::Checkbox("sRGB Base / Emissive", &Element.Material.bColorTexturesSRGB);

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Treat Base and Emissive textures as sRGB. Masks stay linear.");
		}
	}

	// CEffect_Tool::Render_AuthoringMaterialParameters의 ScalarControls에서 strName, fValue를 함께 보관한다.

	// CEffect_Tool::Render_AuthoringMaterialParameters의 VectorControls에서 strName, vValue를 함께 보관한다.

	vector<SCALAR_CONTROL> ScalarControls;
	vector<VECTOR_CONTROL> VectorControls;
	unordered_map<string, size_t> ScalarCounts;
	unordered_map<string, size_t> VectorCounts;

	for (const EFFECT_NAMED_FLOAT_DESC& Scalar : Element.Material.SourceMaterial.Scalars)
	{
		Add_ScalarControl(ScalarControls, ScalarCounts, Scalar.strName, Scalar.fValue);
	}

	for (const EFFECT_MATERIAL_SCALAR_PARAMETER_DESC& Scalar : Element.Material.Execution.Scalars)
	{
		Add_ScalarControl(ScalarControls, ScalarCounts, Scalar.strName, Scalar.fValue);
	}

	for (const EFFECT_NAMED_FLOAT4_DESC& Vector : Element.Material.SourceMaterial.Vectors)
	{
		Add_VectorControl(VectorControls, VectorCounts, Vector.strName, Vector.vValue);
	}

	Add_ExecutionVectors(VectorControls, VectorCounts, Element.Material.Execution.Vectors);
	Add_ExecutionVectors(VectorControls, VectorCounts, Element.Material.Execution.ArtistParameters);
	Add_ExecutionVectors(VectorControls, VectorCounts, Element.Material.Execution.Colors);
	{
		auto output = ScalarControls.begin();

		for (auto iter = ScalarControls.begin(); iter != ScalarControls.end(); ++iter)
		{
			const auto& Control = *iter;

			if (!Control.bConsistent || 0u != VectorCounts.count(Control.strName))
			{
				continue;
			}

			if (output != iter)
			{
				*output = std::move(*iter);
			}

			++output;
		}

		ScalarControls.erase(output, ScalarControls.end());
	}
	{
		auto output = VectorControls.begin();

		for (auto iter = VectorControls.begin(); iter != VectorControls.end(); ++iter)
		{
			const auto& Control = *iter;

			if (!Control.bConsistent || 0u != ScalarCounts.count(Control.strName))
			{
				continue;
			}

			if (output != iter)
			{
				*output = std::move(*iter);
			}

			++output;
		}

		VectorControls.erase(output, VectorControls.end());
	}

	if (ScalarControls.empty() && VectorControls.empty())
	{
		return;
	}

	if (!ImGui::CollapsingHeader("Material Parameters", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	for (const SCALAR_CONTROL& Control : ScalarControls)
	{
		ImGui::PushID("scalar");
		ImGui::PushID(Control.strName.c_str());
		f32_t fValue = Control.fValue;

		if (ImGui::DragFloat(Control.strName.c_str(), &fValue, 0.001f, -100000.f, 100000.f, "%.6g"))
		{
			string strError;

			if (CEffectDocumentCodec::Set_AuthoringScalarOverride(Element, Control.strName, fValue, strError))
			{
				bChanged = true;
			}
			else
			{
				m_EffectDetail.strStatus = "Scalar override rejected: " + strError;
			}
		}

		const auto Override = ranges::find(
			Element.AuthoringOverrides.Scalars,
			Control.strName,
			&EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC::strName);

		if (Override != Element.AuthoringOverrides.Scalars.end())
		{
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(1.f, 0.72f, 0.22f, 1.f), "Modified");
			ImGui::SameLine();

			if (ImGui::SmallButton("Reset to Source"))
			{
				string strError;

				if (CEffectDocumentCodec::Reset_AuthoringScalarOverride(Element, Control.strName, strError))
				{
					bChanged = true;
				}
				else
				{
					m_EffectDetail.strStatus = "Scalar reset rejected: " + strError;
				}
			}
		}

		ImGui::PopID();
		ImGui::PopID();
	}

	for (const VECTOR_CONTROL& Control : VectorControls)
	{
		ImGui::PushID("vector");
		ImGui::PushID(Control.strName.c_str());
		float4_t vValue = Control.vValue;

		if (DragFloat4(Control.strName.c_str(), vValue, 0.001f, -100000.f, 100000.f, "%.6g"))
		{
			string strError;

			if (CEffectDocumentCodec::Set_AuthoringColorOverride(Element, Control.strName, vValue, strError))
			{
				bChanged = true;
			}
			else
			{
				m_EffectDetail.strStatus = "Vector override rejected: " + strError;
			}
		}

		const auto Override = ranges::find(
			Element.AuthoringOverrides.Colors,
			Control.strName,
			&EFFECT_AUTHORING_COLOR_OVERRIDE_DESC::strName);

		if (Override != Element.AuthoringOverrides.Colors.end())
		{
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(1.f, 0.72f, 0.22f, 1.f), "Modified");
			ImGui::SameLine();

			if (ImGui::SmallButton("Reset to Source"))
			{
				string strError;

				if (CEffectDocumentCodec::Reset_AuthoringColorOverride(Element, Control.strName, strError))
				{
					bChanged = true;
				}
				else
				{
					m_EffectDetail.strStatus = "Vector reset rejected: " + strError;
				}
			}
		}

		ImGui::PopID();
		ImGui::PopID();
	}
}

void CEffect_Tool::Render_KindDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	if (!ImGui::CollapsingHeader(
			"Type Detail",
			Element.SourceRecipe.bEnabled ? ImGuiTreeNodeFlags_None : ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	EFFECT_DETAIL_DESC& Detail = Element.Detail;

	switch (Element.eKind)
	{
	case EFFECT_ELEMENT_KIND::MESH:
		bChanged |= ImGui::Checkbox("Use Model Material", &Detail.Mesh.bUseModelMaterial);
		break;
	case EFFECT_ELEMENT_KIND::SPRITE:
		bChanged |= ImGui::Checkbox("Billboard", &Detail.Sprite.bBillboard);
		bChanged |= ImGui::DragFloat(
			"Billboard Roll Degrees",
			&Detail.Sprite.fBillboardRollDegrees,
			1.f,
			-3600.f,
			3600.f,
			"%.1f",
			ImGuiSliderFlags_AlwaysClamp);
		bChanged |= ImGui::DragFloat(
			"Billboard Roll Degrees Per Second",
			&Detail.Sprite.fBillboardRollDegreesPerSecond,
			1.f,
			-3600.f,
			3600.f,
			"%.1f",
			ImGuiSliderFlags_AlwaysClamp);
		break;
	case EFFECT_ELEMENT_KIND::DECAL:
		break;
	case EFFECT_ELEMENT_KIND::PARTICLE:
	{
		const bool_t bSourcePlayback = Element.SourceRecipe.bEnabled;

		// SourceRecipe 실행 여부가 실제 소비자를 결정한다. 문서의 편집 허용 여부와는 독립이다.
		const bool_t bCompilerOwnedSourceParticle = bSourcePlayback;
		const bool_t bMeshParticle = Resolve_AuthoringFamily(Element) == EFFECT_AUTHORING_FAMILY::MESH_PARTICLE;
		bool_t bFixedCenterSpacing = Detail.Particle.fFixedCenterSpacingWorldUnits > 0.f;
		const bool_t bNativeSpriteDynamicsEditable =
			!bMeshParticle && Is_DirectHandAuthoredElement(Element) && Detail.Particle.bBillboard &&
			Element.Renderer.eType == EFFECT_RENDERER_TYPE::END &&
			Element.Material.strTemplateId == EFFECT_STANDARD_MATERIAL_TEMPLATE_ID &&
			!Element.Material.Execution.bFailClosed && !Element.Material.Execution.bAuthoringApproximate;
		const bool_t bGenericMeshRingFillCarrier =
			bMeshParticle && Is_DirectHandAuthoredElement(Element) &&
			Element.Renderer.eType == EFFECT_RENDERER_TYPE::END &&
			Element.Material.strTemplateId == EFFECT_STANDARD_MATERIAL_TEMPLATE_ID &&
			!Element.Material.Execution.bFailClosed && !Element.Material.Execution.bAuthoringApproximate &&
			Element.Material.eRenderProfile != EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE;

		if (bMeshParticle)
		{
			ImGui::SeparatorText("Mesh Carrier");
			bChanged |= ImGui::Checkbox("Use Model Material", &Detail.Mesh.bUseModelMaterial);

			if (bGenericMeshRingFillCarrier)
			{
				ImGui::SeparatorText("Mesh Ring Fill (Raw Radial V)");
				EFFECT_MESH_RING_FILL_DESC& RingFill = Detail.Mesh.RingFill;
				bool_t bRingFillEnabled = RingFill.bEnabled;

				// 판단 1. ‘Enable Mesh Ring Fill’의 값이 실제로 바뀐 경우에만 bChanged에 true 값을 저장한다.
				if (ImGui::Checkbox("Enable Mesh Ring Fill", &bRingFillEnabled))
				{
					if (bRingFillEnabled)
					{
						RingFill = EFFECT_MESH_RING_FILL_DESC{};
						RingFill.bEnabled = true;
						RingFill.fProgress = 0.f;
					}
					else
					{
						RingFill = EFFECT_MESH_RING_FILL_DESC{};
						Detail.LinearLerp.bRingFillProgress = false;
						Detail.LinearLerp.fEndRingFillProgress = 1.f;
					}

					bChanged = true;
				}

				if (RingFill.bEnabled)
				{
					bChanged |= ImGui::SliderFloat(
						"Ring Fill Progress",
						&RingFill.fProgress,
						0.f,
						1.f,
						"%.3f",
						ImGuiSliderFlags_AlwaysClamp);
					static const char* const s_RingFillDirectionLabels[] = {
						"Inner To Outer (V low to high)",
						"Outer To Inner (V high to low)"};
					int32_t iDirection = static_cast<int32_t>(RingFill.eDirection);

					if (ImGui::Combo(
							"Ring Fill Direction",
							&iDirection,
							s_RingFillDirectionLabels,
							IM_ARRAYSIZE(s_RingFillDirectionLabels)))
					{
						RingFill.eDirection = static_cast<EFFECT_RING_FILL_DIRECTION>(iDirection);
						bChanged = true;
					}

					bChanged |= ImGui::SliderFloat(
						"Ring Fill Feather",
						&RingFill.fFeather,
						0.f,
						0.5f,
						"%.3f",
						ImGuiSliderFlags_AlwaysClamp);
					bChanged |= ImGui::Checkbox("Invert Carrier Radial V", &RingFill.bInvert);
				}
			}
		}

		ImGui::SeparatorText("Particle Runtime Overlays");

		if (ImGui::InputScalar("Max Particles", ImGuiDataType_U32, &Detail.Particle.iMaxParticles))
		{
			const uint32_t iMinimum = (std::min)(2048u, (std::max)(1u, Detail.Particle.iBurstCount));
			Detail.Particle.iMaxParticles = std::clamp(Detail.Particle.iMaxParticles, iMinimum, 2048u);
			bChanged = true;
		}

		if (ImGui::InputScalar("Random Seed", ImGuiDataType_U32, &Detail.Particle.iRandomSeed))
		{
			Detail.Particle.iRandomSeed = (std::max)(1u, Detail.Particle.iRandomSeed);
			bChanged = true;
		}

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Changes the random particle pattern.");
		}

		if (!bCompilerOwnedSourceParticle)
		{
			ImGui::SeparatorText("Particle Spawn");

			const f32_t fPreviousFixedCenterSpacing = Detail.Particle.fFixedCenterSpacingWorldUnits;

			if (ImGui::DragFloat(
					"Fixed Center Spacing (world m)",
					&Detail.Particle.fFixedCenterSpacingWorldUnits,
					0.05f,
					0.f,
					1000.f,
					"%.3f",
					ImGuiSliderFlags_AlwaysClamp))
			{
				Detail.Particle.fFixedCenterSpacingWorldUnits =
					std::clamp(Detail.Particle.fFixedCenterSpacingWorldUnits, 0.f, 1000.f);

				if (Detail.Particle.fFixedCenterSpacingWorldUnits > 0.f &&
					Detail.Particle.fFixedCenterSpacingWorldUnits < 0.001f)
				{
					Detail.Particle.fFixedCenterSpacingWorldUnits = 0.001f;
				}

				if (Detail.Particle.fFixedCenterSpacingWorldUnits > 0.f)
				{
					Detail.Particle.fSpawnRatePerSecond = 0.f;
					Detail.Particle.iBurstCount = 0u;
					Detail.Particle.vInitialPositionMin = {};
					Detail.Particle.vInitialPositionMax = {};
					Detail.Particle.vInitialVelocityMin = {};
					Detail.Particle.vInitialVelocityMax = {};
					Detail.Particle.vAcceleration = {};
					Detail.Particle.bLocalSpace = false;
					Detail.Particle.SpawnShape = {};
					Detail.Particle.InitialOrientation = {};
					Detail.Particle.InitialVelocity = {};
					Detail.Particle.TargetAttractor = {};
				}
				else if (
					fPreviousFixedCenterSpacing > 0.f && Detail.Particle.fSpawnRatePerSecond <= 0.f &&
					0u == Detail.Particle.iBurstCount)
				{
					Detail.Particle.fSpawnRatePerSecond = 20.f;
				}

				bFixedCenterSpacing = Detail.Particle.fFixedCenterSpacingWorldUnits > 0.f;
				bChanged = true;
			}

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("0: time-based spawning. Positive: world distance between particle centres.");
			}

			const bool_t bEvenRingDistribution =
				Detail.Particle.SpawnShape.eKind == EFFECT_PARTICLE_SPAWN_SHAPE::RING &&
				Detail.Particle.SpawnShape.eDistribution == EFFECT_PARTICLE_SPAWN_DISTRIBUTION::EVEN;

			ImGui::BeginDisabled(bFixedCenterSpacing || bEvenRingDistribution);
			bChanged |= ImGui::DragFloat(
				"Spawn Rate / Second",
				&Detail.Particle.fSpawnRatePerSecond,
				1.f,
				0.f,
				2048.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			ImGui::EndDisabled();
			ImGui::BeginDisabled(bFixedCenterSpacing);

			if (ImGui::InputScalar("Fixed Burst at Element Start", ImGuiDataType_U32, &Detail.Particle.iBurstCount))
			{
				const uint32_t iMinimum = bEvenRingDistribution ? 2u : 0u;
				Detail.Particle.iBurstCount =
					std::clamp(Detail.Particle.iBurstCount, iMinimum, Detail.Particle.iMaxParticles);
				bChanged = true;
			}

			ImGui::EndDisabled();

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Emits this many particles once at the Element-local start.");
			}

			ImGui::SeparatorText("Particle Lifetime and Shape");

			if (DragFloat2(
					"Particle Life Min/Max",
					Detail.Particle.vLifeTimeSeconds,
					0.01f,
					0.001f,
					Element.SourceRecipe.bEnabled ? 120.f : 30.f))
			{
				Detail.Particle.vLifeTimeSeconds.y =
					(std::max)(Detail.Particle.vLifeTimeSeconds.x, Detail.Particle.vLifeTimeSeconds.y);
				bChanged = true;
			}

			ImGui::BeginDisabled(bFixedCenterSpacing);

			const bool_t bPositionMinChanged =
				DragFloat3("Initial Position Min", Detail.Particle.vInitialPositionMin, 0.01f, -1000.f, 1000.f);
			const bool_t bPositionMaxChanged =
				DragFloat3("Initial Position Max", Detail.Particle.vInitialPositionMax, 0.01f, -1000.f, 1000.f);

			if (bPositionMinChanged || bPositionMaxChanged)
			{
				Detail.Particle.vInitialPositionMax.x =
					(std::max)(Detail.Particle.vInitialPositionMin.x, Detail.Particle.vInitialPositionMax.x);
				Detail.Particle.vInitialPositionMax.y =
					(std::max)(Detail.Particle.vInitialPositionMin.y, Detail.Particle.vInitialPositionMax.y);
				Detail.Particle.vInitialPositionMax.z =
					(std::max)(Detail.Particle.vInitialPositionMin.z, Detail.Particle.vInitialPositionMax.z);
				bChanged = true;
			}

			ImGui::EndDisabled();
			ImGui::BeginDisabled(bFixedCenterSpacing);

			const bool_t bVelocityMinChanged =
				DragFloat3("Initial Velocity Min", Detail.Particle.vInitialVelocityMin, 0.01f, -1000.f, 1000.f);
			const bool_t bVelocityMaxChanged =
				DragFloat3("Initial Velocity Max", Detail.Particle.vInitialVelocityMax, 0.01f, -1000.f, 1000.f);

			if (bVelocityMinChanged || bVelocityMaxChanged)
			{
				Detail.Particle.vInitialVelocityMax.x =
					(std::max)(Detail.Particle.vInitialVelocityMin.x, Detail.Particle.vInitialVelocityMax.x);
				Detail.Particle.vInitialVelocityMax.y =
					(std::max)(Detail.Particle.vInitialVelocityMin.y, Detail.Particle.vInitialVelocityMax.y);
				Detail.Particle.vInitialVelocityMax.z =
					(std::max)(Detail.Particle.vInitialVelocityMin.z, Detail.Particle.vInitialVelocityMax.z);
				bChanged = true;
			}

			bChanged |= DragFloat3("Acceleration", Detail.Particle.vAcceleration, 0.01f, -1000.f, 1000.f);
			ImGui::EndDisabled();

			if (bNativeSpriteDynamicsEditable)
			{
				bChanged |= ImGui::DragFloat(
					"Particle Drag",
					&Detail.Particle.fDrag,
					0.01f,
					0.f,
					1000.f,
					"%.3f",
					ImGuiSliderFlags_AlwaysClamp);

				if (DragFloat2(
						"Particle Rotation Min/Max Degrees",
						Detail.Particle.vRotationRangeDegrees,
						1.f,
						-3600.f,
						3600.f))
				{
					Detail.Particle.vRotationRangeDegrees.y =
						(std::max)(Detail.Particle.vRotationRangeDegrees.x, Detail.Particle.vRotationRangeDegrees.y);
					bChanged = true;
				}

				if (DragFloat2(
						"Particle Spin Min/Max Degrees Per Second",
						Detail.Particle.vSpinRangeDegreesPerSecond,
						1.f,
						-3600.f,
						3600.f))
				{
					Detail.Particle.vSpinRangeDegreesPerSecond.y =
						(std::max)(Detail.Particle.vSpinRangeDegreesPerSecond.x,
								   Detail.Particle.vSpinRangeDegreesPerSecond.y);
					bChanged = true;
				}

				const bool_t bHasAtlas = static_cast<int64_t>(Detail.UV.iTileColumns) * Detail.UV.iTileRows > 1;
				const bool_t bDisableLifeSubUV = !bHasAtlas && !Detail.Particle.bSubUVOverLife;

				if (bDisableLifeSubUV)
				{
					ImGui::BeginDisabled();
				}

				if (ImGui::Checkbox("SubUV over particle life", &Detail.Particle.bSubUVOverLife))
				{
					if (Detail.Particle.bSubUVOverLife)
					{
						Detail.UV.bSequence = false;
						Detail.UV.bLoop = false;
						Detail.UV.iTileIndex = 0;
					}

					bChanged = true;
				}

				if (bDisableLifeSubUV)
				{
					ImGui::EndDisabled();
				}
			}

			/* Spawn volume and emission direction: the two axes the authored Detail
		   could not express at all, so a ring that collapses inward or a mesh
		   that flies along an arc had to stay owned by the source modules. */
			ImGui::SeparatorText("Particle Spawn Volume");
			EFFECT_PARTICLE_SPAWN_SHAPE_DESC& Shape = Detail.Particle.SpawnShape;
			ImGui::BeginDisabled(bFixedCenterSpacing);
			static const char* const s_SpawnShapeLabels[] =
				{"Point (Initial Position box)", "Sphere", "Ring (XZ)", "Box"};
			int32_t iSpawnShape = static_cast<int32_t>(Shape.eKind);

			if (ImGui::Combo("Spawn Shape", &iSpawnShape, s_SpawnShapeLabels, IM_ARRAYSIZE(s_SpawnShapeLabels)))
			{
				Shape.eKind = static_cast<EFFECT_PARTICLE_SPAWN_SHAPE>(iSpawnShape);

				if (EFFECT_PARTICLE_SPAWN_SHAPE::SPHERE == Shape.eKind ||
					EFFECT_PARTICLE_SPAWN_SHAPE::RING == Shape.eKind)
				{
					Shape.fRadius = (std::max)(0.001f, Shape.fRadius);
				}

				if (EFFECT_PARTICLE_SPAWN_SHAPE::BOX == Shape.eKind && Shape.vExtents.x <= 0.f &&
					Shape.vExtents.y <= 0.f && Shape.vExtents.z <= 0.f)
				{
					Shape.vExtents = {0.5f, 0.5f, 0.5f};
				}

				if (EFFECT_PARTICLE_SPAWN_SHAPE::RING != Shape.eKind)
				{
					Shape.eDistribution = EFFECT_PARTICLE_SPAWN_DISTRIBUTION::RANDOM;
					Detail.Particle.InitialOrientation = EFFECT_PARTICLE_INITIAL_ORIENTATION_DESC{};
				}

				bChanged = true;
			}

			if (EFFECT_PARTICLE_SPAWN_SHAPE::POINT != Shape.eKind)
			{
				if (EFFECT_PARTICLE_SPAWN_SHAPE::BOX == Shape.eKind)
				{
					bChanged |= DragFloat3("Spawn Box Half Extents", Shape.vExtents, 0.01f, 0.f, 1000.f);
				}
				else
				{
					const bool_t bRadiusChanged = ImGui::DragFloat(
						"Spawn Radius",
						&Shape.fRadius,
						0.01f,
						0.001f,
						1000.f,
						"%.3f",
						ImGuiSliderFlags_AlwaysClamp);
					const bool_t bInnerChanged = ImGui::DragFloat(
						"Spawn Inner Radius",
						&Shape.fInnerRadius,
						0.01f,
						0.f,
						1000.f,
						"%.3f",
						ImGuiSliderFlags_AlwaysClamp);

					if (bRadiusChanged || bInnerChanged)
					{
						Shape.fInnerRadius = (std::min)(Shape.fInnerRadius, Shape.fRadius);
						bChanged = true;
					}

					bChanged |= ImGui::DragFloat(
						"Spawn Arc Degrees",
						&Shape.fArcDegrees,
						1.f,
						0.001f,
						360.f,
						"%.1f",
						ImGuiSliderFlags_AlwaysClamp);
				}
			}

			if (EFFECT_PARTICLE_SPAWN_SHAPE::RING == Shape.eKind && Is_DirectHandAuthoredElement(Element))
			{
				static const char* const s_DistributionLabels[] = {"Random", "Even (Fixed Burst)"};
				int32_t iDistribution = static_cast<int32_t>(Shape.eDistribution);

				if (ImGui::Combo(
						"Ring Distribution",
						&iDistribution,
						s_DistributionLabels,
						IM_ARRAYSIZE(s_DistributionLabels)))
				{
					Shape.eDistribution = static_cast<EFFECT_PARTICLE_SPAWN_DISTRIBUTION>(iDistribution);

					if (EFFECT_PARTICLE_SPAWN_DISTRIBUTION::EVEN == Shape.eDistribution)
					{
						Detail.Particle.fSpawnRatePerSecond = 0.f;
						Detail.Particle.iBurstCount = (std::max)(2u, Detail.Particle.iBurstCount);
						Detail.Particle.iMaxParticles =
							(std::max)(Detail.Particle.iMaxParticles, Detail.Particle.iBurstCount);
					}

					bChanged = true;
				}

				if (!bMeshParticle)
				{
					EFFECT_PARTICLE_INITIAL_ORIENTATION_DESC& Orientation = Detail.Particle.InitialOrientation;
					static const char* const s_OrientationModeLabels[] = {
						"Fixed",
						"Ground Radial Outward",
						"Ground Radial Inward",
						"Ground Tangent Clockwise",
						"Ground Tangent Counter Clockwise"};
					int32_t iOrientationMode = static_cast<int32_t>(Orientation.eMode);

					if (ImGui::Combo(
							"Initial Sprite Orientation",
							&iOrientationMode,
							s_OrientationModeLabels,
							IM_ARRAYSIZE(s_OrientationModeLabels)))
					{
						Orientation.eMode = static_cast<EFFECT_PARTICLE_ORIENTATION_MODE>(iOrientationMode);

						if (EFFECT_PARTICLE_ORIENTATION_MODE::FIXED == Orientation.eMode)
						{
							Orientation.fOffsetDegrees = 0.f;
						}
						else
						{
							Detail.Particle.bBillboard = false;
						}

						bChanged = true;
					}

					if (EFFECT_PARTICLE_ORIENTATION_MODE::FIXED != Orientation.eMode)
					{
						bChanged |= ImGui::DragFloat(
							"Orientation Offset Degrees",
							&Orientation.fOffsetDegrees,
							1.f,
							-3600.f,
							3600.f,
							"%.1f",
							ImGuiSliderFlags_AlwaysClamp);
					}
				}
			}

			ImGui::SeparatorText("Particle Emission Direction");
			EFFECT_PARTICLE_INITIAL_VELOCITY_DESC& Emission = Detail.Particle.InitialVelocity;
			static const char* const s_VelocityModeLabels[] =
				{"Fixed (Initial Velocity box)", "Outward", "Inward", "Cone (+Y)"};
			int32_t iVelocityMode = static_cast<int32_t>(Emission.eMode);

			if (ImGui::Combo("Emission Mode", &iVelocityMode, s_VelocityModeLabels, IM_ARRAYSIZE(s_VelocityModeLabels)))
			{
				Emission.eMode = static_cast<EFFECT_PARTICLE_VELOCITY_MODE>(iVelocityMode);

				if (Emission.eMode != EFFECT_PARTICLE_VELOCITY_MODE::CONE)
				{
					Emission.bUniformSolidAngle = false;
				}

				bChanged = true;
			}

			if (EFFECT_PARTICLE_VELOCITY_MODE::FIXED != Emission.eMode)
			{
				if (DragFloat2("Emission Speed Min/Max", Emission.vSpeedRange, 0.01f, -1000.f, 1000.f))
				{
					Emission.vSpeedRange.y = (std::max)(Emission.vSpeedRange.x, Emission.vSpeedRange.y);
					bChanged = true;
				}

				if (EFFECT_PARTICLE_VELOCITY_MODE::CONE == Emission.eMode)
				{
					bChanged |= ImGui::DragFloat(
						"Cone Half Angle Degrees",
						&Emission.fConeAngleDegrees,
						1.f,
						0.f,
						180.f,
						"%.1f",
						ImGuiSliderFlags_AlwaysClamp);

					if (bNativeSpriteDynamicsEditable)
					{
						bChanged |= ImGui::Checkbox("Uniform Cone Solid Angle", &Emission.bUniformSolidAngle);
					}
				}
			}

			ImGui::EndDisabled();
		}

		ImGui::SeparatorText("Particle Target Attractor");
		EFFECT_PARTICLE_TARGET_ATTRACTOR_DESC& Attractor = Detail.Particle.TargetAttractor;
		ImGui::BeginDisabled(bFixedCenterSpacing);
		bool_t bAttractorEnabled = Attractor.bEnabled;

		if (ImGui::Checkbox("Enable Target Attractor", &bAttractorEnabled))
		{
			if (bAttractorEnabled)
			{
				Attractor.bEnabled = true;

				if (Attractor.fRadialAcceleration == 0.f)
				{
					Attractor.fRadialAcceleration = 8.f;
				}
			}
			else
			{
				Attractor = EFFECT_PARTICLE_TARGET_ATTRACTOR_DESC{};
			}

			bChanged = true;
		}

		if (Attractor.bEnabled)
		{
			static const char* const s_AttractorTargetSpaceLabels[] = {"Effect Root Local", "Element Local"};
			int32_t iTargetSpace = static_cast<int32_t>(Attractor.eTargetSpace);

			if (ImGui::Combo(
					"Target Space",
					&iTargetSpace,
					s_AttractorTargetSpaceLabels,
					IM_ARRAYSIZE(s_AttractorTargetSpaceLabels)))
			{
				Attractor.eTargetSpace = static_cast<EFFECT_PARTICLE_ATTRACTOR_TARGET_SPACE>(iTargetSpace);
				bChanged = true;
			}

			bChanged |= DragFloat3("Target Offset", Attractor.vTargetOffset, 0.01f, -1000.f, 1000.f);

			if (DragFloat2("Active Normalized Min/Max", Attractor.vActiveNormalized, 0.01f, 0.f, 1.f))
			{
				Attractor.vActiveNormalized.x = std::clamp(Attractor.vActiveNormalized.x, 0.f, 0.999f);
				Attractor.vActiveNormalized.y =
					std::clamp(Attractor.vActiveNormalized.y, Attractor.vActiveNormalized.x + 0.001f, 1.f);
				bChanged = true;
			}

			bChanged |= ImGui::DragFloat(
				"Radial Acceleration",
				&Attractor.fRadialAcceleration,
				0.1f,
				0.f,
				10000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bChanged |= ImGui::DragFloat(
				"Tangential Acceleration",
				&Attractor.fTangentialAcceleration,
				0.1f,
				-10000.f,
				10000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bChanged |= ImGui::DragFloat(
				"Maximum Speed",
				&Attractor.fMaximumSpeed,
				0.1f,
				0.001f,
				1000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bChanged |= ImGui::DragFloat(
				"Convergence Radius",
				&Attractor.fConvergenceRadius,
				0.01f,
				0.001f,
				1000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bChanged |= ImGui::DragFloat(
				"Arrival Damping",
				&Attractor.fArrivalDamping,
				0.1f,
				0.f,
				1000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
		}

		ImGui::EndDisabled();

		const bool_t bOrientationLocksParticleBasis =
			EFFECT_PARTICLE_ORIENTATION_MODE::FIXED != Detail.Particle.InitialOrientation.eMode;

		ImGui::BeginDisabled(bFixedCenterSpacing);
		bChanged |= ImGui::Checkbox("Particle Local Space", &Detail.Particle.bLocalSpace);
		ImGui::EndDisabled();

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"On: particles follow the Element. Off: particles keep their birth position and orientation.");
		}

		if (!bMeshParticle)
		{
			if (Is_EffectOwnerRadialMaskCarrier(Element))
			{
				auto& Mask = Detail.Sprite.OwnerRadialMask;

				if (ImGui::Checkbox("Effect origin radial mask", &Mask.bEnabled))
				{
					if (!Mask.bEnabled)
					{
						Mask = {};
					}

					bChanged = true;
				}

				if (Mask.bEnabled)
				{
					bChanged |= ImGui::DragFloat2("Mask Center XZ", &Mask.vCenterXZ.x, 0.05f);
					bChanged |= ImGui::DragFloat(
						"Mask Radius",
						&Mask.fRadius,
						0.05f,
						0.001f,
						10000.f,
						"%.3f",
						ImGuiSliderFlags_AlwaysClamp);
					Mask.fFeather = (std::min)(Mask.fFeather, Mask.fRadius);
					bChanged |= ImGui::DragFloat(
						"Mask Feather",
						&Mask.fFeather,
						0.01f,
						0.f,
						Mask.fRadius,
						"%.3f",
						ImGuiSliderFlags_AlwaysClamp);
				}
			}

			const bool bSourceFixedAxis = Has_SourceLockedAxisSprite(Element);

			if (bSourceFixedAxis)
			{
				if (ImGui::Checkbox("Axis lock follows emitter rotation", &Detail.Sprite.bFollowEmitterAxisRotation))
				{
					if (Detail.Sprite.bFollowEmitterAxisRotation)
					{
						Detail.Particle.bBillboard = true;
					}

					bChanged = true;
				}
			}

			if (bOrientationLocksParticleBasis)
			{
				ImGui::BeginDisabled();
			}

			bChanged |= ImGui::Checkbox("Particle Billboard", &Detail.Particle.bBillboard);

			if (bOrientationLocksParticleBasis)
			{
				ImGui::EndDisabled();
			}

			if (Element.SourceRecipe.bEnabled && ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Camera or locked-axis facing. Turn off for a fixed quad.");
			}

			if (Detail.Particle.bBillboard)
			{
				// Roll spins within the resolved camera-facing or source-axis plane.
				bChanged |= ImGui::DragFloat(
					"Billboard Roll Degrees##particle",
					&Detail.Sprite.fBillboardRollDegrees,
					1.f,
					-3600.f,
					3600.f,
					"%.1f",
					ImGuiSliderFlags_AlwaysClamp);
				bChanged |= ImGui::DragFloat(
					"Billboard Roll Degrees Per Second##particle",
					&Detail.Sprite.fBillboardRollDegreesPerSecond,
					1.f,
					-3600.f,
					3600.f,
					"%.1f",
					ImGuiSliderFlags_AlwaysClamp);
			}
		}

		if (!bCompilerOwnedSourceParticle)
		{
			ImGui::SeparatorText("Particle Dynamic Material Parameters");
			bChanged |=
				ImGui::CheckboxFlags("X##particle.dynamic", &Detail.Particle.iDynamicParameterComponentMask, 1u << 0u);
			ImGui::SameLine();
			bChanged |=
				ImGui::CheckboxFlags("Y##particle.dynamic", &Detail.Particle.iDynamicParameterComponentMask, 1u << 1u);
			ImGui::SameLine();
			bChanged |=
				ImGui::CheckboxFlags("Z##particle.dynamic", &Detail.Particle.iDynamicParameterComponentMask, 1u << 2u);
			ImGui::SameLine();
			bChanged |=
				ImGui::CheckboxFlags("W##particle.dynamic", &Detail.Particle.iDynamicParameterComponentMask, 1u << 3u);
			bChanged |= DragFloat4("Dynamic Start", Detail.Particle.vDynamicParameterStart, 0.01f, -1000.f, 1000.f);
			bChanged |= DragFloat4("Dynamic End", Detail.Particle.vDynamicParameterEnd, 0.01f, -1000.f, 1000.f);
		}

		break;
	}
	case EFFECT_ELEMENT_KIND::TRAIL:
	{
		bChanged |= ImGui::InputScalar("Trail Max Points", ImGuiDataType_U32, &Detail.Trail.iMaxPoints);

		if (Element.SourceRecipe.bEnabled && Element.SourceRecipe.bAuthoredModuleOverrides &&
			Element.SourceRecipe.strRendererShape == "ribbon")
		{
			// 판단 3. 폭/수명/발생 간격은 particle 모듈, UV 반복/곡면 분할은 renderer의 Trail detail이 소유한다.
			// 수동 제작본은 실제 GPU 입력을 직접 조절하고, 복원본의 geometry 계약은 계속 보존한다.
			if (Is_ManualParticleElement(Element))
			{
				bChanged |= ImGui::DragFloat(
					"Trail UV Repeat Distance",
					&Detail.Trail.fTilingDistanceWorldUnits,
					0.01f,
					0.f,
					100.f,
					"%.3f",
					ImGuiSliderFlags_AlwaysClamp);
				bChanged |= ImGui::DragFloat(
					"Trail Curve Step",
					&Detail.Trail.fDistanceTessellationStepWorldUnits,
					0.001f,
					0.f,
					10.f,
					"%.3f",
					ImGuiSliderFlags_AlwaysClamp);
			}

			bChanged |= ImGui::Checkbox("Trail Faces Camera", &Detail.Trail.bFaceCamera);
			break;
		}

		bChanged |= ImGui::DragFloat(
			"Trail Point Life",
			&Detail.Trail.fPointLifeTimeSeconds,
			0.01f,
			0.001f,
			30.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		bChanged |= ImGui::DragFloat(
			"Trail Sample Interval",
			&Detail.Trail.fSampleIntervalSeconds,
			0.001f,
			0.001f,
			1.f,
			"%.4f",
			ImGuiSliderFlags_AlwaysClamp);
		bChanged |= ImGui::DragFloat(
			"Trail Minimum Distance",
			&Detail.Trail.fMinimumDistance,
			0.001f,
			0.f,
			100.f,
			"%.4f",
			ImGuiSliderFlags_AlwaysClamp);

		const bool_t bSourceOwnedTrailGeometry = Element.SourceRecipe.bEnabled || Element.Material.Execution.bEnabled;
		ImGui::BeginDisabled(bSourceOwnedTrailGeometry);
		bChanged |= ImGui::DragFloat(
			"Trail UV Repeat Distance",
			&Detail.Trail.fTilingDistanceWorldUnits,
			0.01f,
			0.f,
			100.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		bChanged |= ImGui::DragFloat(
			"Trail Curve Step",
			&Detail.Trail.fDistanceTessellationStepWorldUnits,
			0.001f,
			0.f,
			10.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::EndDisabled();
		bChanged |= ImGui::Checkbox("Trail Faces Camera", &Detail.Trail.bFaceCamera);
		break;
	}
	case EFFECT_ELEMENT_KIND::LIGHT:
	{
		EFFECT_LIGHT_DETAIL_DESC& Light = Detail.Light;
		ImGui::SeparatorText("Presentation Light");

		const char_t* LightType = Light.eProfile == EFFECT_LIGHT_PROFILE::POINT_RECONSTRUCTED_V1         ? "Point"
								  : Light.eProfile == EFFECT_LIGHT_PROFILE::SPOT_RECONSTRUCTED_V1        ? "Spot"
								  : Light.eProfile == EFFECT_LIGHT_PROFILE::DIRECTIONAL_RECONSTRUCTED_V1 ? "Directional"
																										 : "Unresolved";

		ImGui::Text("Light Type: %s", LightType);
		bool_t bPresentationChanged = false;
		ImGui::BeginDisabled(!Light.bEnabled);
		bPresentationChanged |= ImGui::DragFloat(
			"Light Range",
			&Light.fRange,
			0.01f,
			0.001f,
			100000.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		bPresentationChanged |= ImGui::DragFloat(
			"Light Intensity",
			&Light.fIntensity,
			0.01f,
			0.f,
			100000.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		bPresentationChanged |= ImGui::DragFloat(
			"Specular Intensity",
			&Light.fSpecularIntensity,
			0.01f,
			0.f,
			100000.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		bPresentationChanged |=
			ImGui::ColorEdit4("Light Color", &Light.vColor.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
		bPresentationChanged |=
			ImGui::ColorEdit4("Ambient Color", &Light.vAmbient.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
		bPresentationChanged |= ImGui::DragFloat(
			"Falloff Exponent",
			&Light.fFalloffExponent,
			0.01f,
			0.001f,
			128.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::EndDisabled();

		if (bPresentationChanged)
		{
			Light.eStatus = EFFECT_PRESENTATION_RUNTIME_STATUS::RECONSTRUCTED_PROFILE;
			bChanged = true;
		}

		break;
	}
	case EFFECT_ELEMENT_KIND::SCREEN_POST:
	{
		EFFECT_SCREEN_POST_DETAIL_DESC& Post = Detail.ScreenPost;
		ImGui::SeparatorText("Presentation Screen Post");
		bool_t bPresentationChanged = false;
		ImGui::BeginDisabled(!Post.bEnabled);

		if (ImGui::BeginCombo("Screen Post Profile", ScreenPostProfile_Label(Post.eProfile)))
		{
			for (uint8_t iProfile = 0u; iProfile < static_cast<uint8_t>(EFFECT_SCREEN_POST_PROFILE::END); ++iProfile)
			{
				const EFFECT_SCREEN_POST_PROFILE eCandidate = static_cast<EFFECT_SCREEN_POST_PROFILE>(iProfile);
				const bool_t bSelected = eCandidate == Post.eProfile;

				if (ImGui::Selectable(ScreenPostProfile_Label(eCandidate), bSelected) && !bSelected)
				{
					Post.eProfile = eCandidate;

					if (eCandidate != EFFECT_SCREEN_POST_PROFILE::SCENE_CAPTURE_CUBE_V1)
					{
						Post.strCaptureTargetModelCueId.clear();
					}

					Post.fCaptureShrinkSeconds = 0.f;
					Post.vCaptureEdgeSpeed = {1.f, 1.f, 1.f, 1.f};
					Post.vCaptureDestinationOffsetUV = {0.f, 0.f};
					Post.fCaptureRotationDegrees = 0.f;
					Post.bCaptureSquare = false;
					Post.fCaptureBackgroundDim = 0.f;
					Post.bCaptureUseModelCenter = false;
					bPresentationChanged = true;
				}

				if (bSelected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}

			ImGui::EndCombo();
		}

		const bool_t bCaptureProfile = Post.eProfile == EFFECT_SCREEN_POST_PROFILE::SCENE_COLLAPSE_CAPTURE_V1 ||
									   Post.eProfile == EFFECT_SCREEN_POST_PROFILE::SCENE_CAPTURE_CUBE_V1;

		if (bCaptureProfile)
		{
			const bool_t bCubeCapture = Post.eProfile == EFFECT_SCREEN_POST_PROFILE::SCENE_CAPTURE_CUBE_V1;

			if (bCubeCapture)
			{
				if (ImGui::BeginCombo("Capture Target Model Cue", Post.strCaptureTargetModelCueId.c_str()))
				{
					if (m_ActiveDocument)
					{
						for (const auto& cue : m_ActiveDocument->ModelCues)
						{
							if (cue.bVisible && ImGui::Selectable(
													cue.strCueId.c_str(),
													cue.strCueId == Post.strCaptureTargetModelCueId))
							{
								Post.strCaptureTargetModelCueId = cue.strCueId;
								bPresentationChanged = true;
							}
						}
					}

					ImGui::EndCombo();
				}

				bPresentationChanged |= ImGui::Checkbox("Use Model Center", &Post.bCaptureUseModelCenter);

				if (Post.strCaptureTargetModelCueId == "altv.source.notify036.cube")
				{
					bPresentationChanged |=
						ImGui::DragFloat3("Capture / Cube Position", &Detail.Transform.vPosition.x, .01f);
					bPresentationChanged |= ImGui::DragFloat3(
						"Capture / Cube Rotation (Degrees)",
						&Detail.Transform.vRotationDegrees.x,
						.25f);
					bPresentationChanged |= ImGui::DragFloat3("Capture / Cube Scale", &Detail.Transform.vScale.x, .01f);
				}

				bPresentationChanged |= ImGui::SliderFloat(
					"Outside Dimming",
					&Post.fCaptureBackgroundDim,
					0.f,
					1.f,
					"%.3f",
					ImGuiSliderFlags_AlwaysClamp);
			}

			bPresentationChanged |= ImGui::DragFloat(
				"Shrink Duration (s)",
				&Post.fCaptureShrinkSeconds,
				.01f,
				0.f,
				Detail.Timing.fLifeTimeSeconds,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |= ImGui::DragFloat(
				"Left Edge Speed",
				&Post.vCaptureEdgeSpeed.x,
				.01f,
				.05f,
				20.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |= ImGui::DragFloat(
				"Right Edge Speed",
				&Post.vCaptureEdgeSpeed.y,
				.01f,
				.05f,
				20.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |= ImGui::DragFloat(
				"Top Edge Speed",
				&Post.vCaptureEdgeSpeed.z,
				.01f,
				.05f,
				20.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |= ImGui::DragFloat(
				"Bottom Edge Speed",
				&Post.vCaptureEdgeSpeed.w,
				.01f,
				.05f,
				20.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |= ImGui::DragFloat2(
				"Destination Offset (UV)",
				&Post.vCaptureDestinationOffsetUV.x,
				.005f,
				-1.f,
				1.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |= ImGui::DragFloat(
				"Capture Rotation (deg)",
				&Post.fCaptureRotationDegrees,
				.25f,
				-180.f,
				180.f,
				"%.2f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |= ImGui::Checkbox("Square Capture", &Post.bCaptureSquare);

			if (ImGui::Button("45 degree capture into cube"))
			{
				Post.fCaptureRotationDegrees = 45.f;
				Post.bCaptureSquare = true;
				Post.bCaptureUseModelCenter = false;
				bPresentationChanged = true;
			}
		}
		else
		{
			bPresentationChanged |= ImGui::DragFloat(
				"Post Intensity",
				&Post.fIntensity,
				0.001f,
				0.f,
				100.f,
				"%.4f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |= ImGui::Checkbox("Post Intensity Lerp", &Post.bIntensityLerp);

			if (Post.bIntensityLerp)
			{
				bPresentationChanged |= ImGui::DragFloat(
					"Post End Intensity",
					&Post.fIntensityEnd,
					0.001f,
					0.f,
					100.f,
					"%.4f",
					ImGuiSliderFlags_AlwaysClamp);
			}

			bPresentationChanged |= ImGui::DragFloat(
				"Post Secondary Intensity",
				&Post.fSecondaryIntensity,
				0.001f,
				0.f,
				100.f,
				"%.4f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |= ImGui::DragFloat(
				"Post Frequency",
				&Post.fFrequency,
				0.01f,
				0.f,
				1000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
			bPresentationChanged |=
				ImGui::ColorEdit4("Post Tint", &Post.vTint.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);

			if (ImGui::InputScalar("Post Random Seed", ImGuiDataType_U32, &Post.iRandomSeed))
			{
				Post.iRandomSeed = (std::max)(1u, Post.iRandomSeed);
				bPresentationChanged = true;
			}
		}

		ImGui::EndDisabled();

		if (bPresentationChanged)
		{
			Post.eStatus = EFFECT_PRESENTATION_RUNTIME_STATUS::RECONSTRUCTED_PROFILE;
			bChanged = true;
		}

		break;
	}
	case EFFECT_ELEMENT_KIND::END:
	default:
		break;
	}

	if (Element.eKind == EFFECT_ELEMENT_KIND::MESH || Element.eKind == EFFECT_ELEMENT_KIND::SPRITE)
	{
		ImGui::SeparatorText("After Image");
		bChanged |= ImGui::DragFloat(
			"AfterImage Sample Interval",
			&Detail.AfterImage.fSampleIntervalSeconds,
			0.001f,
			0.001f,
			30.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		bChanged |= ImGui::InputScalar("AfterImage Max Copies", ImGuiDataType_U32, &Detail.AfterImage.iMaxCopies);
		bChanged |= ImGui::DragFloat(
			"AfterImage Alpha Exponent",
			&Detail.AfterImage.fAlphaExponent,
			0.01f,
			0.001f,
			100.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
	}
}

// 현재 합성 에셋의 구조를 조회하고 구성요소·요소 관계를 계층 트리로 표시한다.
void CEffect_Tool::Render_AssemblyHierarchy(const string& strEffectAssetId)
{
	const shared_ptr<const EFFECT_ASSEMBLY_DESC> Assembly = CEffectCatalog::Find_Assembly(strEffectAssetId);

	if (nullptr == Assembly)
	{
		ImGui::TextDisabled("Runtime Assembly is not admitted.");
		return;
	}

	const shared_ptr<const EFFECT_DOCUMENT_DESC> RuntimeDocument = CEffectCatalog::Find(strEffectAssetId);
	const PARTICLE_LAYER_SUMMARY ParticleSummary =
		nullptr != RuntimeDocument ? Summarize_ParticleLayers(*RuntimeDocument) : PARTICLE_LAYER_SUMMARY{};
	const bool_t bParticleSystemSelected = m_ActiveDocument.has_value() &&
										   m_ActiveDocument->strEffectAssetId == strEffectAssetId &&
										   EFFECT_DETAIL_SELECTION::PARTICLE_SYSTEM == m_EffectDetail.eSelection;
	const string ParticleSystemLabel = "Cascade System | Emitters " +
									   std::to_string(ParticleSummary.iSourceEmitterCount) + " | Mesh Particles " +
									   std::to_string(ParticleSummary.iMeshRendererCount) + " | Sprite Particles " +
									   std::to_string(ParticleSummary.iSpriteRendererCount) + " | Unresolved " +
									   std::to_string(ParticleSummary.iUnresolvedRendererCount);
	const bool_t bParticleSystemOpen = ImGui::TreeNodeEx(
		(ParticleSystemLabel + "##particle-system." + strEffectAssetId).c_str(),
		ImGuiTreeNodeFlags_OpenOnArrow | (bParticleSystemSelected ? ImGuiTreeNodeFlags_Selected : 0));

	// 판단 1. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Try_SelectParticleSystem을 호출한다.
	if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
	{
		Try_SelectParticleSystem(strEffectAssetId);
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Aggregate controls preserve all source Emitters. Open a Component or "
			"Emitter below for source-level editing.");
	}

	if (bParticleSystemOpen)
	{
		ImGui::TextDisabled(
			"Source Systems %zu | Budget %llu",
			ParticleSummary.iSourceSystemCount,
			static_cast<unsigned long long>(ParticleSummary.iParticleBudget));

		// 판단 3. ‘Open First Emitter’에 선택 입력이 들어온 프레임에만 Try_SelectFirstEmitter을 호출한다.
		if (ParticleSummary.iSourceEmitterCount > 0u && ImGui::SmallButton("Open First Emitter"))
		{
			Try_SelectFirstEmitter(strEffectAssetId, {});
		}

		ImGui::TreePop();
	}

	if (ImGui::TreeNode(
			("Timeline (" + std::to_string(Assembly->ComponentCues.size()) + " Component Cues)##" + strEffectAssetId)
				.c_str()))
	{
		for (const EFFECT_COMPONENT_CUE_DESC& Cue : Assembly->ComponentCues)
		{
			ImGui::BulletText("%.3f s | %s", Cue.fStartDelaySeconds, Cue.strComponentAssetId.c_str());
		}

		if (!Assembly->ModelCues.empty() &&
			ImGui::TreeNode(("Animated Model Cues (" + std::to_string(Assembly->ModelCues.size()) + ")").c_str()))
		{
			for (const EFFECT_MODEL_CUE_DESC& Cue : Assembly->ModelCues)
			{
				ImGui::BulletText(
					"%.3f s | %s | %s",
					Cue.fStartDelaySeconds,
					Cue.strClipName.c_str(),
					Cue.strModelAssetId.c_str());
			}

			ImGui::TreePop();
		}

		ImGui::TreePop();
	}

	if (!ImGui::TreeNode(
			("Components (" + std::to_string(Assembly->ComponentCues.size()) + ")##components." + strEffectAssetId)
				.c_str()))
	{
		return;
	}

	for (const EFFECT_COMPONENT_CUE_DESC& Cue : Assembly->ComponentCues)
	{
		const shared_ptr<const EFFECT_COMPONENT_DESC> Component =
			CEffectCatalog::Find_Component(Cue.strComponentAssetId);

		// 판단 4. Component의 멤버 strComponentAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == Component)
		{
			ImGui::BulletText("MISSING %s", Cue.strComponentAssetId.c_str());
			continue;
		}

		ImGui::PushID(Component->strComponentAssetId.c_str());

		const bool_t bSelected = m_EffectDetail.strSelectedComponentId == Component->strComponentAssetId &&
								 m_EffectDetail.eSelection >= EFFECT_DETAIL_SELECTION::COMPONENT;
		const string Label = Component->strDisplayName + " | " + Component->strComponentType + " | " +
							 std::to_string(Component->Emitters.size()) + " Emitters";
		const bool_t bOpen = ImGui::TreeNodeEx(
			Label.c_str(),
			ImGuiTreeNodeFlags_OpenOnArrow | (bSelected ? ImGuiTreeNodeFlags_Selected : 0));

		if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
		{
			Try_SelectComponent(strEffectAssetId, Component->strComponentAssetId);
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Stable ID: %s\nSource Group: %s\nCue: %.3f s",
				Component->strComponentAssetId.c_str(),
				Component->strSourceGroupId.c_str(),
				Cue.fStartDelaySeconds);
		}

		if (bOpen)
		{
			for (const EFFECT_COMPONENT_EMITTER_DESC& Emitter : Component->Emitters)
			{
				const auto ElementIterator = ranges::find(
					Component->Document.Elements,
					Emitter.strElementId,
					&EFFECT_ELEMENT_DESC::strElementId);

				// 판단 5. Component->Document.Elements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (Component->Document.Elements.end() == ElementIterator)
				{
					continue;
				}

				const EFFECT_ELEMENT_DESC& Element = *ElementIterator;
				ImGui::PushID(Emitter.strEmitterId.c_str());

				const bool_t bEmitterSelected = bSelected &&
												m_EffectDetail.strSelectedEmitterId == Emitter.strEmitterId &&
												m_EffectDetail.eSelection >= EFFECT_DETAIL_SELECTION::EMITTER;
				const string EmitterLabel = Element.strDisplayName + " | " + Element_RendererLabel(Element) +
											" | Runtime " + Emitter.strRendererType;
				const bool_t bEmitterOpen = ImGui::TreeNodeEx(
					EmitterLabel.c_str(),
					ImGuiTreeNodeFlags_OpenOnArrow | (bEmitterSelected ? ImGuiTreeNodeFlags_Selected : 0));

				if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
				{
					Try_SelectEmitter(strEffectAssetId, Component->strComponentAssetId, Emitter.strEmitterId);
				}

				if (bEmitterOpen)
				{
					ImGui::BulletText("Renderer: %s", Emitter.strRendererType.c_str());

					if (ImGui::TreeNode(
							("Resources (" + std::to_string(Element.ResourceBindings.size()) + ")").c_str()))
					{
						for (const EFFECT_RESOURCE_BINDING_DESC& Binding : Element.ResourceBindings)
						{
							ImGui::BulletText("%s: %s", Binding.strSlotId.c_str(), Binding.strAssetId.c_str());
						}

						ImGui::TreePop();
					}

					ImGui::TreePop();
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

bool CEffect_Tool::Is_AuthorableVisualRow(
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& AuthoringProjection,
	const EFFECT_VISUAL_PROGRAM_ROW& Row)
{
	// 판단 1. AuthoringProjection의 멤버 Find_RowByOccurrenceId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == AuthoringProjection || Row.eDisposition != EFFECT_VISUAL_PROGRAM_DISPOSITION::ADMITTED_BOUNDED ||
		!Row.TargetIdentity.has_value())
	{
		return false;
	}

	const EFFECT_VISUAL_PROGRAM_ROW* pProjectedRow =
		AuthoringProjection->Find_RowByOccurrenceId(Row.Selector.strOccurrenceId);

	return nullptr != pProjectedRow &&
		   pProjectedRow->eDisposition == EFFECT_VISUAL_PROGRAM_DISPOSITION::ADMITTED_BOUNDED &&
		   pProjectedRow->strRowSha256 == Row.strRowSha256 && pProjectedRow->TargetIdentity.has_value() &&
		   pProjectedRow->TargetIdentity->strTargetElementId == Row.TargetIdentity->strTargetElementId &&
		   pProjectedRow->SourceIdentity.strSourceRecordId == Row.SourceIdentity.strSourceRecordId;
}

bool CEffect_Tool::Is_AuthorableSupplementalRow(
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& AuthoringProjection,
	const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Row)
{
	// 판단 1. AuthoringProjection의 멤버 Find_SupplementalElementByOccurrenceId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == AuthoringProjection || Row.eDisposition != EFFECT_VISUAL_PROGRAM_DISPOSITION::ADMITTED_BOUNDED ||
		Row.TargetIdentity.strTargetElementId.empty())
	{
		return false;
	}

	const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* pProjectedRow =
		AuthoringProjection->Find_SupplementalElementByOccurrenceId(Row.Selector.strOccurrenceId);

	return nullptr != pProjectedRow &&
		   pProjectedRow->eDisposition == EFFECT_VISUAL_PROGRAM_DISPOSITION::ADMITTED_BOUNDED &&
		   pProjectedRow->strRowSha256 == Row.strRowSha256 &&
		   pProjectedRow->TargetIdentity.strTargetElementId == Row.TargetIdentity.strTargetElementId &&
		   pProjectedRow->strSourceRecordId == Row.strSourceRecordId;
}

// 직접 호출 · CEffect_Tool::Render_AllEffects_ProductCue(Effect_Tool_AllEffects.cpp)
// 화면의 “Load Seed” 항목의 입력 분기에서 Try_OpenVisualProgramElementForAuthoring를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_VisualProgramAuthoring(const EFFECT_SKILL_TREE_ENTRY& Entry, const size_t iCueIndex)
{
	// 판단 1. iCueIndex를 Entry.ProductCues의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iCueIndex >= Entry.ProductCues.size())
	{
		return;
	}

	const string& strEffectAssetId = Entry.ProductCues[iCueIndex].Cue.strEffectAssetId;
	const shared_ptr<const EFFECT_VISUAL_PROGRAM> Program = CEffectCatalog::Find_VisualProgram(strEffectAssetId);

	// 판단 2. Program의 멤버 eProjectionKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Program)
	{
		return;
	}

	const bool_t bArtistFAdapter = strEffectAssetId == ARTIST_F_VISUAL_PROGRAM_ASSET_ID &&
								   Program->eProjectionKind == EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1;
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> AuthoringProjection =
		bArtistFAdapter ? (ARTIST_F_PREPARATION_STATE::READY == m_eArtistFSourcePreparationState &&
								   m_iArtistFSourceSnapshotRevision == CEffectCatalog::Get_RuntimeRevision()
							   ? m_pArtistFSourceProjection
							   : nullptr)
						: CEffectCatalog::Find_VisualProjection_Loaded(strEffectAssetId);
	const bool_t bAdapterPacketProgram =
		Program->eProjectionKind == EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1;

	if (bAdapterPacketProgram && nullptr == AuthoringProjection)
	{
		ImGui::TextDisabled("This source recipe is unavailable for migration.");
	}

	static constexpr array<EFFECT_VISUAL_PROGRAM_FAMILY, 7u> FAMILIES{
		EFFECT_VISUAL_PROGRAM_FAMILY::MESH_PARTICLE,
		EFFECT_VISUAL_PROGRAM_FAMILY::SPRITE_PARTICLE,
		EFFECT_VISUAL_PROGRAM_FAMILY::DECAL_PARTICLE,
		EFFECT_VISUAL_PROGRAM_FAMILY::CASCADE_RIBBON,
		EFFECT_VISUAL_PROGRAM_FAMILY::ANIMATION_TRAIL,
		EFFECT_VISUAL_PROGRAM_FAMILY::LIGHT_PARTICLE,
		EFFECT_VISUAL_PROGRAM_FAMILY::SCREEN_POST};

	if (!ImGui::TreeNodeEx("Track A Element Seeds", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow))
	{
		return;
	}

	ImGui::TextDisabled(
		"Read-only source data. Load Seed copies WModel/DDS and safe starter values into Element Authoring; it never changes Current Effect by itself.");

	for (const EFFECT_VISUAL_PROGRAM_FAMILY eFamily : FAMILIES)
	{
		size_t iRowCount = 0u;

		for (const auto& Row : Program->VisualRows)
		{
			if (Row.eFamily == eFamily && Is_AuthorableVisualRow(AuthoringProjection, Row))
			{
				++iRowCount;
			}
		}

		for (const auto& Row : Program->SupplementalElements)
		{
			if (Row.eFamily == eFamily && Is_AuthorableSupplementalRow(AuthoringProjection, Row))
			{
				++iRowCount;
			}
		}

		if (0u == iRowCount)
		{
			continue;
		}

		ImGui::PushID(static_cast<int>(eFamily));

		const string FamilyLabel = string(VisualProgramFamilyLabel(eFamily)) + " (" + std::to_string(iRowCount) + ")";

		if (ImGui::TreeNode(FamilyLabel.c_str()))
		{
			size_t iElementOrdinal = 0u;

			for (const EFFECT_VISUAL_PROGRAM_ROW& Row : Program->VisualRows)
			{
				if (Row.eFamily != eFamily)
				{
					continue;
				}

				ImGui::PushID(Row.Selector.strOccurrenceId.c_str());

				if (!Is_AuthorableVisualRow(AuthoringProjection, Row))
				{
					ImGui::PopID();
					continue;
				}

				++iElementOrdinal;

				const bool_t bSelected =
					m_SourceElementPresetSelection.has_value() &&
					m_SourceElementPresetSelection->strSourceEffectAssetId == strEffectAssetId &&
					m_SourceElementPresetSelection->strOccurrenceId == Row.Selector.strOccurrenceId &&
					m_SourceElementPresetSelection->strRowSha256 == Row.strRowSha256;
				const string Label = VisualProgramElementRowLabel(
					eFamily,
					iElementOrdinal,
					Row.SourceIdentity.strSourceRecordId,
					Row.Resources);

				if (bSelected)
				{
					ImGui::TextColored(ImVec4(0.36f, 0.72f, 1.f, 1.f), "%s", Label.c_str());
				}
				else
				{
					ImGui::TextWrapped("%s", Label.c_str());
				}

				const bool_t bOccurrenceHovered = ImGui::IsItemHovered();
				ImGui::SameLine();

				// 판단 3. ‘Load Seed’에 선택 입력이 들어온 프레임에만 Try_OpenVisualProgramElementForAuthoring을 호출한다.
				if (ImGui::SmallButton("Load Seed"))
				{
					Try_OpenVisualProgramElementForAuthoring(
						strEffectAssetId,
						Row.Selector.strOccurrenceId,
						Row.strRowSha256,
						Row.TargetIdentity->strTargetElementId,
						Row.SourceIdentity.strSourceRecordId);
				}

				if (bOccurrenceHovered)
				{
					ImGui::SetTooltip(
						"Source: %s\nSlots: %s\nLoad Seed copies this immutable source into Element Authoring. Use Create Element, then Save Changes.",
						Row.SourceIdentity.strSourceRecordId.c_str(),
						VisualProgramResourceSlotSummary(Row.Resources).c_str());
				}

				ImGui::PopID();
			}

			for (const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Row : Program->SupplementalElements)
			{
				if (Row.eFamily != eFamily)
				{
					continue;
				}

				ImGui::PushID(Row.Selector.strOccurrenceId.c_str());

				if (!Is_AuthorableSupplementalRow(AuthoringProjection, Row))
				{
					ImGui::PopID();
					continue;
				}

				++iElementOrdinal;

				const bool_t bSelected =
					m_SourceElementPresetSelection.has_value() &&
					m_SourceElementPresetSelection->strSourceEffectAssetId == strEffectAssetId &&
					m_SourceElementPresetSelection->strOccurrenceId == Row.Selector.strOccurrenceId &&
					m_SourceElementPresetSelection->strRowSha256 == Row.strRowSha256;
				string Label =
					VisualProgramElementRowLabel(eFamily, iElementOrdinal, Row.strSourceRecordId, Row.Resources);

				if (bSelected)
				{
					ImGui::TextColored(ImVec4(0.36f, 0.72f, 1.f, 1.f), "%s", Label.c_str());
				}
				else
				{
					ImGui::TextWrapped("%s", Label.c_str());
				}

				const bool_t bOccurrenceHovered = ImGui::IsItemHovered();
				ImGui::SameLine();

				if (ImGui::SmallButton("Load Seed"))
				{
					Try_OpenVisualProgramElementForAuthoring(
						strEffectAssetId,
						Row.Selector.strOccurrenceId,
						Row.strRowSha256,
						Row.TargetIdentity.strTargetElementId,
						Row.strSourceRecordId);
				}

				if (bOccurrenceHovered)
				{
					ImGui::SetTooltip(
						"Source: %s\nSlots: %s\nLoad Seed copies this immutable source into Element Authoring. Use Create Element, then Save Changes.",
						Row.strSourceRecordId.c_str(),
						VisualProgramResourceSlotSummary(Row.Resources).c_str());
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

bool_t CEffect_Tool::Load_ArtistEmitterSeed(const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter)
{
	if (!Ensure_ArtistFMaterialExecutionSnapshots())
	{
		m_strElementStatus = m_strArtistFSourceSnapshotStatus.empty()
								 ? "Artist F Track A material snapshots are unavailable."
								 : m_strArtistFSourceSnapshotStatus;
		return false;
	}

	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection = m_pArtistFSourceProjection;

	// 판단 1. pProjection의 멤버 Find_RowByOccurrenceId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pProjection || !pProjection->Is_Valid())
	{
		m_strElementStatus = "Artist F Track A source projection is unavailable after preparation.";
		return false;
	}

	const string strVisualOccurrenceId = Emitter.strMaterialOccurrenceId.value_or(Emitter.Row.strId);
	const EFFECT_VISUAL_PROGRAM_ROW* pVisualRow = pProjection->Find_RowByOccurrenceId(strVisualOccurrenceId);
	const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* pSupplemental =
		pProjection->Find_SupplementalElementByOccurrenceId(strVisualOccurrenceId);

	if (nullptr != pVisualRow && nullptr != pSupplemental)
	{
		m_strElementStatus = "The Track A seed matched both a visual row and a supplemental Element.";
		return false;
	}

	const bool_t bRequiresStrictPreset = strVisualOccurrenceId == "source-active-003" ||
										 strVisualOccurrenceId == "source-active-020" ||
										 strVisualOccurrenceId == "source-active-021";

	if (bRequiresStrictPreset && nullptr == pVisualRow && nullptr == pSupplemental)
	{
		m_strElementStatus = "The typed Artist F Decal/Ribbon seed lost its admitted Track A identity.";
		return false;
	}

	bool_t bLoaded = false;

	// 판단 2. pVisualRow의 참조를 얻은 경우에만 멤버 TargetIdentity에 접근한다.
	if (nullptr != pVisualRow)
	{
		// 판단 2-1. pVisualRow->TargetIdentity의 멤버 strTargetElementId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!pVisualRow->TargetIdentity.has_value() ||
			pVisualRow->TargetIdentity->strTargetElementId != Emitter.strSourceElementId)
		{
			m_strElementStatus = "The admitted Track A seed target no longer matches the selected source Element.";
			return false;
		}

		bLoaded = Try_OpenVisualProgramElementForAuthoring(
			ARTIST_F_VISUAL_PROGRAM_ASSET_ID,
			pVisualRow->Selector.strOccurrenceId,
			pVisualRow->strRowSha256,
			pVisualRow->TargetIdentity->strTargetElementId,
			pVisualRow->SourceIdentity.strSourceRecordId);
	}
	// 판단 2-2. pSupplemental의 참조를 얻은 경우에만 멤버 TargetIdentity에 접근한다.
	else if (nullptr != pSupplemental)
	{
		if (pSupplemental->TargetIdentity.strTargetElementId != Emitter.strSourceElementId)
		{
			m_strElementStatus =
				"The admitted Track A supplemental target no longer matches the selected source Element.";
			return false;
		}

		bLoaded = Try_OpenVisualProgramElementForAuthoring(
			ARTIST_F_VISUAL_PROGRAM_ASSET_ID,
			pSupplemental->Selector.strOccurrenceId,
			pSupplemental->strRowSha256,
			pSupplemental->TargetIdentity.strTargetElementId,
			pSupplemental->strSourceRecordId);
	}
	else
	{
		bLoaded = Try_OpenArtistFReconstructedElementForAuthoring(Emitter);
	}

	if (!bLoaded)
	{
		return false;
	}

	const auto Source = ranges::find(
		pProjection->Get_Document().Elements,
		Emitter.strSourceElementId,
		&EFFECT_ELEMENT_DESC::strElementId);
	string Error;

	// 판단 3. Find_Artist31470ShaderRegistry도 Emitter를 사용하므로 먼저 Try_ApplyArtistFTrackASeedData의 결과를 확인한다.
	// 이 경우에는 false를 반환한다.
	if (Source == pProjection->Get_Document().Elements.end() ||
		!Try_ApplyArtistFTrackASeedData(Emitter, *Source, m_MeshAuthoringDraft, Error))
	{
		m_strElementStatus =
			Error.empty() ? "Artist F Track A seed data could not be normalized for authoring." : Error;
		return false;
	}

	const auto Registry = Emitter.strMaterialOccurrenceId.has_value()
							  ? Find_Artist31470ShaderRegistry(Emitter.Row.iOrder, *Emitter.strMaterialOccurrenceId)
							  : nullopt;

	if (!Registry.has_value())
	{
		m_strElementStatus = "Artist F Track A seed lost its shader-registry identity.";
		return false;
	}

	if (m_MeshAuthoringDraft.Material.Execution.bEnabled)
	{
		m_strElementStatus =
			"Loaded Artist F Track A seed with its typed Material slots, fixed burst, local-space, WModel import scale, and constant-one DynamicParameter fallback where consumed. Attachment basis remains emit-start baked. Ribbon history restoration is outside this pass. Use Create Element, then Save Changes.";
	}
	else if (Registry->eBackend == EFFECT_ARTIST31470_SHADER_BACKEND::FINITE_COMMON)
	{
		m_strElementStatus =
			"Loaded Artist F #17 FiniteCommon seed with its bounded standard authored Material. Use Create Element, tune, then Save Changes.";
	}
	else
	{
		m_strElementStatus =
			"Loaded an Artist F fail-closed seed (#1/#16/#26/#33). It is invisible by default because its missing SceneColor/depth/fog/MRT contract must not be replaced by a generic white/distortion fallback.";
	}

	return true;
}

// 화면의 “Load Seed” 항목의 입력 분기에서 LoadSeed를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ArtistFCoreAuthoring()
{
	/* Rendering the tree must stay metadata-only.  Source projection and typed
	   material preparation synchronously prewarm WModels/DDS resources, so they
	   are initiated only by Load Seed/Upgrade below. */
	const shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> pEntry =
		CEffectCatalog::Find_RuntimeProgramEntry(ARTIST_F_VISUAL_PROGRAM_ASSET_ID);
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> pProgram =
		nullptr == pEntry ? nullptr : pEntry->Get_Program();
	const uint64_t iRuntimeRevision = CEffectCatalog::Get_RuntimeRevision();
	const bool_t bSourcePreparedForRevision = ARTIST_F_PREPARATION_STATE::READY == m_eArtistFSourcePreparationState &&
											  m_iArtistFSourceSnapshotRevision == iRuntimeRevision;
	const bool_t bMaterialPreparedForRevision =
		ARTIST_F_PREPARATION_STATE::READY == m_eArtistFMaterialPreparationState &&
		m_iArtistFMaterialExecutionSnapshotRevision == iRuntimeRevision;
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection =
		bSourcePreparedForRevision ? m_pArtistFSourceProjection : nullptr;
	const bool_t bEditableSkillEffectActive = m_ActiveDocument.has_value() &&
											  (EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource ||
											   EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource) &&
											  m_ActiveDocument->strEffectAssetId == ARTIST_F_UNIFIED_EFFECT_ASSET_ID;

	if (nullptr == pProgram || pProgram->strRuntimeCatalogAssetId != ARTIST_F_VISUAL_PROGRAM_ASSET_ID)
	{
		ImGui::TextDisabled("Artist F source recipe is unavailable.");

		if (!m_strArtistFSourceSnapshotStatus.empty())
		{
			ImGui::TextWrapped("%s", m_strArtistFSourceSnapshotStatus.c_str());
		}

		return;
	}

	if ((ARTIST_F_PREPARATION_STATE::FAILED == m_eArtistFSourcePreparationState &&
		 m_iArtistFSourcePreparationAttemptRevision == iRuntimeRevision) ||
		(ARTIST_F_PREPARATION_STATE::FAILED == m_eArtistFMaterialPreparationState &&
		 m_iArtistFMaterialPreparationAttemptRevision == iRuntimeRevision))
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.55f, 0.25f, 1.f),
			"Track A preparation failed. Refresh after source/catalog changes before retrying.");

		if (!m_strArtistFSourceSnapshotStatus.empty())
		{
			ImGui::TextWrapped("%s", m_strArtistFSourceSnapshotStatus.c_str());
		}
	}
	else if (!bMaterialPreparedForRevision)
	{
		ImGui::TextDisabled("Track A seed resources are prepared only when Load Seed is pressed.");
	}

	const bool_t bRootOpen =
		ImGui::TreeNodeEx("Track A Element Seeds (33)##artist-f-seeds", ImGuiTreeNodeFlags_OpenOnArrow);

	if (!bRootOpen)
	{
		return;
	}

	ImGui::TextDisabled(
		"Read-only source library. Open Editable Skill Effect above, then Load Seed -> Create Element -> tune -> Save Changes.");

	if (!bEditableSkillEffectActive)
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.72f, 0.22f, 1.f),
			"Open the Artist F Editable Skill Effect first. Seeds are ingredients, not a playable Effect.");
	}

	static constexpr array<EFFECT_GPU_RENDER_FAMILY, 4u> FAMILIES{
		EFFECT_GPU_RENDER_FAMILY::MESH,
		EFFECT_GPU_RENDER_FAMILY::SPRITE,
		EFFECT_GPU_RENDER_FAMILY::DECAL,
		EFFECT_GPU_RENDER_FAMILY::RIBBON};
	static constexpr array<size_t, 4u> EXPECTED_COUNTS{13u, 16u, 3u, 1u};

	for (size_t iFamilyIndex = 0u; iFamilyIndex < FAMILIES.size(); ++iFamilyIndex)
	{
		const EFFECT_GPU_RENDER_FAMILY eFamily = FAMILIES[iFamilyIndex];
		vector<const EFFECT_RUNTIME_PROGRAM_EMITTER*> Emitters;

		// 판단 1. Emitters에 넣을 값은 pProgram->Emitters의 각 항목에서 가져온다.
		for (const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : pProgram->Emitters)
		{
			EFFECT_GPU_RENDER_FAMILY eEmitterFamily = EFFECT_GPU_RENDER_FAMILY::END;

			if (!Emitter.bVisible || !Try_ResolveArtistCoreFamily(Emitter.eRenderer, eEmitterFamily) ||
				eEmitterFamily != eFamily)
			{
				continue;
			}

			// 판단 1-1. pProjection의 멤버 Get_Document에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (nullptr == pProjection)
			{
				Emitters.push_back(&Emitter);
				continue;
			}

			const auto Element = ranges::find(
				pProjection->Get_Document().Elements,
				Emitter.strSourceElementId,
				&EFFECT_ELEMENT_DESC::strElementId);

			if (Element != pProjection->Get_Document().Elements.end() && Element->bVisible)
			{
				Emitters.push_back(&Emitter);
			}
		}

		ImGui::PushID(static_cast<int>(eFamily));

		const string FamilyLabel =
			string(ArtistCoreFamilyLabel(eFamily)) + " (" + std::to_string(Emitters.size()) + ")";

		if (ImGui::TreeNodeEx(FamilyLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			if (Emitters.size() != EXPECTED_COUNTS[iFamilyIndex])
			{
				ImGui::TextColored(
					ImVec4(1.f, 0.55f, 0.25f, 1.f),
					"Fail closed: expected %zu visible Elements, found %zu.",
					EXPECTED_COUNTS[iFamilyIndex],
					Emitters.size());
			}

			for (size_t iElement = 0u; iElement < Emitters.size(); ++iElement)
			{
				const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter = *Emitters[iElement];
				ImGui::PushID(Emitter.Row.strId.c_str());

				const EFFECT_ELEMENT_DESC* pElement = nullptr;

				// 판단 2. pProjection의 참조를 얻은 경우에만 멤버 Get_Document에 접근한다.
				if (nullptr != pProjection)
				{
					const auto ProjectedElement = ranges::find(
						pProjection->Get_Document().Elements,
						Emitter.strSourceElementId,
						&EFFECT_ELEMENT_DESC::strElementId);

					if (ProjectedElement != pProjection->Get_Document().Elements.end())
					{
						pElement = &*ProjectedElement;
					}
				}

				const string strVisualOccurrenceId = Emitter.strMaterialOccurrenceId.value_or(Emitter.Row.strId);
				const bool_t bUsesAdmittedVisualSeed =
					nullptr != pProjection &&
					(nullptr != pProjection->Find_RowByOccurrenceId(strVisualOccurrenceId) ||
					 nullptr != pProjection->Find_SupplementalElementByOccurrenceId(strVisualOccurrenceId));
				const string& strSelectionOccurrenceId =
					bUsesAdmittedVisualSeed ? strVisualOccurrenceId : Emitter.Row.strId;
				const bool_t bSelected =
					m_SourceElementPresetSelection.has_value() &&
					m_SourceElementPresetSelection->strSourceEffectAssetId == ARTIST_F_VISUAL_PROGRAM_ASSET_ID &&
					m_SourceElementPresetSelection->strOccurrenceId == strSelectionOccurrenceId;
				const string Label = string(ArtistCoreFamilyLabel(eFamily)) + " " + (iElement + 1u < 10u ? "0" : "") +
									 std::to_string(iElement + 1u) + " | " +
									 (nullptr == pElement ? StableIdentityLeaf(Emitter.strSourceEmitterPath)
														  : PrimaryAuthoringResourceLeaf(*pElement));

				if (bSelected)
				{
					ImGui::TextColored(ImVec4(0.36f, 0.72f, 1.f, 1.f), "%s", Label.c_str());
				}
				else
				{
					ImGui::TextWrapped("%s", Label.c_str());
				}

				const bool_t bLabelHovered = ImGui::IsItemHovered();
				ImGui::SameLine();
				ImGui::BeginDisabled(!bEditableSkillEffectActive);

				// 판단 3. ‘Load Seed’에 선택 입력이 들어온 프레임에만 Load_ArtistEmitterSeed을 호출한다.
				if (ImGui::SmallButton("Load Seed"))
				{
					Load_ArtistEmitterSeed(Emitter);
				}

				ImGui::EndDisabled();

				if (bLabelHovered)
				{
					ImGui::SetTooltip(
						"Track A source Element\nSource: %s\nSlots: %s\nLoad Seed -> Create Element -> Save Changes",
						Emitter.strSourceEmitterPath.c_str(),
						nullptr == pElement ? "deferred until Load Seed"
											: AuthoringElementResourceSlotSummary(*pElement).c_str());
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

void CEffect_Tool::Render_LerpToggle(bool_t& bChanged, const char* pLabel, bool_t& bEnabled)
{
	const bool_t bWasEnabled = bEnabled;
	const bool_t bToggleChanged = ImGui::Checkbox(pLabel, &bEnabled);
	bChanged |= bToggleChanged;

	if (bToggleChanged && !bWasEnabled && bEnabled)
	{
		/* The draft must stage before both clocks restart. A rejected
			   resource/material edit must not consume the current animation. */
		m_EffectDetail.bDetailDraftPreviewRestartRequested = true;
	}
}

// 직접 호출 · CEffect_Tool::Render_Detail(Effect_Tool_Detail.cpp)
// “Emissive Intensity End” 편집 컨트롤을 Lerp.fEndEmissiveIntensity에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffect_Tool::Render_LerpDetail(
	EFFECT_ELEMENT_DESC& Element, bool_t& bChanged, const bool_t bLockProjectTunedCarrierColor)
{
	if (!ImGui::CollapsingHeader("Linear Lerp", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	auto& Detail = Element.Detail;
	const bool_t bLight = Element.eKind == EFFECT_ELEMENT_KIND::LIGHT;
	const bool_t bScreenPost = Element.eKind == EFFECT_ELEMENT_KIND::SCREEN_POST;
	EFFECT_LINEAR_LERP_DESC& Lerp = Detail.LinearLerp;

	Render_LerpToggle(bChanged, "Lerp Position", Lerp.bPosition);

	if (Lerp.bPosition)
	{
		bChanged |= DragFloat3("Position End", Lerp.vEndPosition, 0.01f, -1000.f, 1000.f);
	}

	Render_LerpToggle(bChanged, "Lerp Rotation", Lerp.bRotation);

	if (Lerp.bRotation)
	{
		bChanged |= DragFloat3("Rotation End", Lerp.vEndRotationDegrees, 0.25f, -360.f, 360.f);
	}

	Render_LerpToggle(bChanged, "Lerp Revolution", Lerp.bRevolution);

	if (Lerp.bRevolution)
	{
		bChanged |= DragFloat3("Revolution End", Lerp.vEndRevolutionDegreesPerSecond, 0.5f, -3600.f, 3600.f);
	}

	Render_LerpToggle(bChanged, "Lerp Scaling", Lerp.bScale);

	if (Lerp.bScale)
	{
		bChanged |= DragFloat3("Scaling End", Lerp.vEndScale, 0.01f, 0.001f, 100.f);
	}

	Render_LerpToggle(bChanged, "Lerp Velocity", Lerp.bVelocity);

	if (Lerp.bVelocity)
	{
		bChanged |= DragFloat3("Velocity End", Lerp.vEndVelocityPerSecond, 0.01f, -1000.f, 1000.f);
	}

	ImGui::BeginDisabled(bLockProjectTunedCarrierColor);
	ImGui::BeginDisabled(bLight || bScreenPost);
	Render_LerpToggle(bChanged, "Lerp ColorOffset", Lerp.bColorOffset);

	if (Lerp.bColorOffset)
	{
		bChanged |= DragFloat4("ColorOffset End", Lerp.vEndColorOffset, 0.01f, -10.f, 10.f);
	}

	ImGui::EndDisabled();
	ImGui::BeginDisabled(bScreenPost);
	Render_LerpToggle(bChanged, "Lerp Color Multiply", Lerp.bColorMultiply);

	if (Lerp.bColorMultiply)
	{
		bChanged |= DragFloat4("Color Multiply End", Lerp.vEndColorMultiply, 0.01f, 0.f, 10.f);
	}

	ImGui::EndDisabled();
	ImGui::BeginDisabled(bLight || bScreenPost || !Has_EffectiveEmissiveRadianceInput(Element));
	Render_LerpToggle(bChanged, "Lerp Emissive Intensity (HDR)", Lerp.bEmissiveIntensity);

	if (Lerp.bEmissiveIntensity)
	{
		bChanged |= ImGui::DragFloat(
			"Emissive Intensity End##lerp",
			&Lerp.fEndEmissiveIntensity,
			0.05f,
			0.f,
			100.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();

	if (Detail.Mesh.RingFill.bEnabled)
	{
		ImGui::SeparatorText("Mesh Ring Fill");

		const bool_t bWasRingFillLerpEnabled = Lerp.bRingFillProgress;

		Render_LerpToggle(bChanged, "Lerp Ring Fill Progress", Lerp.bRingFillProgress);

		// 판단 1. 링 채움 보간을 끄면 직전 편집값이 종료 진행률에 그대로 남을 수 있다. 보간 해제 시 종료값을 완전히 채워진 상태로 복원한다.
		if (bWasRingFillLerpEnabled && !Lerp.bRingFillProgress)
		{
			Lerp.fEndRingFillProgress = 1.f;
		}

		if (Lerp.bRingFillProgress)
		{
			bChanged |= ImGui::SliderFloat(
				"Ring Fill Progress End##lerp",
				&Lerp.fEndRingFillProgress,
				0.f,
				1.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);
		}
	}
}

NS_END

NS_BEGIN(EffectToolDetail)

// 원본 레시피 활성값과 출처 해시 등을 대조해 컴파일러가 관리하는 이식 가능 요소인지 판정한다.
bool Is_CompilerOwnedPortableRecipe(
	const Client::EFFECT_DOCUMENT_DESC& Document, const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Element.SourceRecipe.bEnabled && !Element.SourceRecipe.bAuthoredModuleOverrides &&
		   !Document.bSourceContract && Element.SourceRecipe.strSourceContractProfileId.empty() &&
		   Element.SourceRecipe.strSourceContractSha256.empty() && Element.SourceRecipe.strSourceGraphSha256.empty();
}

bool Try_ParseMaterialExecutionLaneSlotId(const string_view strSlotId, string_view& strOutLaneId)
{
	return Client::Try_ParseEffectMaterialExecutionLaneStableSlotId(strSlotId, strOutLaneId);
}

string MaterialExecutionLaneSlotId(const string& strLaneId)
{
	return Client::Build_EffectMaterialExecutionLaneStableSlotId(strLaneId);
}

// Element.Material.Execution.TextureLanes에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
Client::EFFECT_MATERIAL_TEXTURE_LANE_DESC* Find_MaterialExecutionLane(
	Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId)
{
	string_view strLaneId;

	// 판단 1. ranges::find도 strLaneId를 사용하므로 먼저 Try_ParseMaterialExecutionLaneSlotId의 결과를 확인한다. 찾지 못한
	// 경우에는 nullptr를 돌려준다.
	if (!Try_ParseMaterialExecutionLaneSlotId(strSlotId, strLaneId))
	{
		return nullptr;
	}

	const auto Iterator = ranges::find(
		Element.Material.Execution.TextureLanes,
		strLaneId,
		&Client::EFFECT_MATERIAL_TEXTURE_LANE_DESC::strLaneId);

	return Iterator == Element.Material.Execution.TextureLanes.end() ? nullptr : &*Iterator;
}

// Element.Material.SourceMaterial.Textures에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
Client::EFFECT_NAMED_TEXTURE_DESC* Find_SourceMaterialTexture(
	Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId)
{
	string_view strName;

	// 판단 1. ranges::find도 strName를 사용하므로 먼저 Try_ParseEffectSourceMaterialTextureStableSlotId의 결과를 확인한다.
	// 찾지 못한 경우에는 nullptr를 돌려준다.
	if (!Client::Try_ParseEffectSourceMaterialTextureStableSlotId(strSlotId, strName))
	{
		return nullptr;
	}

	const auto Iterator =
		ranges::find(Element.Material.SourceMaterial.Textures, strName, &Client::EFFECT_NAMED_TEXTURE_DESC::strName);

	return Iterator == Element.Material.SourceMaterial.Textures.end() ? nullptr : &*Iterator;
}

// Element.Material.SourceMaterial.Textures에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const Client::EFFECT_NAMED_TEXTURE_DESC* Find_SourceMaterialTexture(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId)
{
	string_view strName;

	// 판단 1. ranges::find도 strName를 사용하므로 먼저 Try_ParseEffectSourceMaterialTextureStableSlotId의 결과를 확인한다.
	// 찾지 못한 경우에는 nullptr를 돌려준다.
	if (!Client::Try_ParseEffectSourceMaterialTextureStableSlotId(strSlotId, strName))
	{
		return nullptr;
	}

	const auto Iterator =
		ranges::find(Element.Material.SourceMaterial.Textures, strName, &Client::EFFECT_NAMED_TEXTURE_DESC::strName);

	return Iterator == Element.Material.SourceMaterial.Textures.end() ? nullptr : &*Iterator;
}

bool Reset_AllAuthoringOverrides(Client::EFFECT_ELEMENT_DESC& Element, string& strOutError)
{
	Client::EFFECT_ELEMENT_DESC Staged = Element;
	vector<string> ResourceSlots;
	vector<string> Scalars;
	vector<string> Colors;
	ResourceSlots.reserve(Staged.AuthoringOverrides.ResourceBindings.size());
	Scalars.reserve(Staged.AuthoringOverrides.Scalars.size());
	Colors.reserve(Staged.AuthoringOverrides.Colors.size());

	for (const Client::EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC& Override : Staged.AuthoringOverrides.ResourceBindings)
	{
		ResourceSlots.push_back(Override.strSlotId);
	}

	// 판단 1. Scalars에 넣을 값은 Staged.AuthoringOverrides.Scalars의 각 항목에서 가져온다.
	for (const Client::EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC& Override : Staged.AuthoringOverrides.Scalars)
	{
		Scalars.push_back(Override.strName);
	}

	for (const Client::EFFECT_AUTHORING_COLOR_OVERRIDE_DESC& Override : Staged.AuthoringOverrides.Colors)
	{
		Colors.push_back(Override.strName);
	}

	for (const string& strSlotId : ResourceSlots)
	{
		if (!Client::CEffectDocumentCodec::Reset_AuthoringResourceOverride(Staged, strSlotId, strOutError))
		{
			return false;
		}
	}

	for (const string& strName : Scalars)
	{
		if (!Client::CEffectDocumentCodec::Reset_AuthoringScalarOverride(Staged, strName, strOutError))
		{
			return false;
		}
	}

	for (const string& strName : Colors)
	{
		if (!Client::CEffectDocumentCodec::Reset_AuthoringColorOverride(Staged, strName, strOutError))
		{
			return false;
		}
	}

	Element = std::move(Staged);
	strOutError.clear();

	return true;
}

// Element.Material.Execution.TextureLanes에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const Client::EFFECT_MATERIAL_TEXTURE_LANE_DESC* Find_MaterialExecutionLane(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId)
{
	string_view strLaneId;

	// 판단 1. ranges::find도 strLaneId를 사용하므로 먼저 Try_ParseMaterialExecutionLaneSlotId의 결과를 확인한다. 찾지 못한
	// 경우에는 nullptr를 돌려준다.
	if (!Try_ParseMaterialExecutionLaneSlotId(strSlotId, strLaneId))
	{
		return nullptr;
	}

	const auto Iterator = ranges::find(
		Element.Material.Execution.TextureLanes,
		strLaneId,
		&Client::EFFECT_MATERIAL_TEXTURE_LANE_DESC::strLaneId);

	return Iterator == Element.Material.Execution.TextureLanes.end() ? nullptr : &*Iterator;
}

// eBackend의 Client::EFFECT_MATERIAL_EXECUTION_BACKEND::GENERIC 분기는 "Generic"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* MaterialExecutionBackendLabel(const Client::EFFECT_MATERIAL_EXECUTION_BACKEND eBackend)
{
	switch (eBackend)
	{
	case Client::EFFECT_MATERIAL_EXECUTION_BACKEND::GENERIC:
		return "Generic";
	case Client::EFFECT_MATERIAL_EXECUTION_BACKEND::RUNTIME_MATERIAL_V2:
		return "RuntimeMaterialV2";
	case Client::EFFECT_MATERIAL_EXECUTION_BACKEND::ARTIST_VISUAL_V4:
		return "ArtistVisualV4";
	case Client::EFFECT_MATERIAL_EXECUTION_BACKEND::LOCAL_DECAL:
		return "LocalDecal";
	case Client::EFFECT_MATERIAL_EXECUTION_BACKEND::STANDARD_COLOR_V1:
		return "StandardColorV1";
	case Client::EFFECT_MATERIAL_EXECUTION_BACKEND::END:
	default:
		return "Invalid";
	}
}

// eColorSpace의 Client::EFFECT_TEXTURE_COLOR_SPACE::LINEAR 분기는 "Linear"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* MaterialTextureColorSpaceLabel(const Client::EFFECT_TEXTURE_COLOR_SPACE eColorSpace)
{
	switch (eColorSpace)
	{
	case Client::EFFECT_TEXTURE_COLOR_SPACE::LINEAR:
		return "Linear";
	case Client::EFFECT_TEXTURE_COLOR_SPACE::SRGB:
		return "sRGB";
	case Client::EFFECT_TEXTURE_COLOR_SPACE::END:
	default:
		return "Invalid";
	}
}

// eFilter의 Client::EFFECT_MATERIAL_TEXTURE_FILTER::POINT 분기는 "Point"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* MaterialTextureFilterLabel(const Client::EFFECT_MATERIAL_TEXTURE_FILTER eFilter)
{
	switch (eFilter)
	{
	case Client::EFFECT_MATERIAL_TEXTURE_FILTER::POINT:
		return "Point";
	case Client::EFFECT_MATERIAL_TEXTURE_FILTER::LINEAR:
		return "Linear";
	case Client::EFFECT_MATERIAL_TEXTURE_FILTER::ANISOTROPIC:
		return "Anisotropic";
	case Client::EFFECT_MATERIAL_TEXTURE_FILTER::END:
	default:
		return "Invalid";
	}
}

// 성공 경로에서 eOutFamily에 Client::EFFECT_GPU_RENDER_FAMILY::MESH를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
bool Try_ResolveArtistCoreFamily(
	const Client::EFFECT_RUNTIME_RENDERER_KIND eRenderer, Client::EFFECT_GPU_RENDER_FAMILY& eOutFamily)
{
	switch (eRenderer)
	{
	case Client::EFFECT_RUNTIME_RENDERER_KIND::MESH_PARTICLE:
		eOutFamily = Client::EFFECT_GPU_RENDER_FAMILY::MESH;
		return true;
	case Client::EFFECT_RUNTIME_RENDERER_KIND::SPRITE_PARTICLE:
		eOutFamily = Client::EFFECT_GPU_RENDER_FAMILY::SPRITE;
		return true;
	case Client::EFFECT_RUNTIME_RENDERER_KIND::DECAL_PARTICLE:
		eOutFamily = Client::EFFECT_GPU_RENDER_FAMILY::DECAL;
		return true;
	case Client::EFFECT_RUNTIME_RENDERER_KIND::CASCADE_RIBBON:
		eOutFamily = Client::EFFECT_GPU_RENDER_FAMILY::RIBBON;
		return true;
	case Client::EFFECT_RUNTIME_RENDERER_KIND::SCREEN_POST:
	case Client::EFFECT_RUNTIME_RENDERER_KIND::LIGHT_PARTICLE:
	default:
		eOutFamily = Client::EFFECT_GPU_RENDER_FAMILY::END;
		return false;
	}
}

// double 원본의 세 성분이 유한하고 float 범위 안일 때만 런타임 float3로 변환한다.
bool Try_NarrowRuntimeFloat3(const array<double, 3u>& Source, float3_t& OutValue)
{
	constexpr double MAX_FLOAT = static_cast<double>((numeric_limits<f32_t>::max)());

	for (const double Value : Source)
	{
		// 판단 1. Value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(Value) || std::abs(Value) > MAX_FLOAT)
		{
			return false;
		}
	}

	OutValue = {static_cast<f32_t>(Source[0]), static_cast<f32_t>(Source[1]), static_cast<f32_t>(Source[2])};

	return true;
}

// 직접 호출 · CEffect_Tool::Render_ArtistFCoreAuthoring
// eFamily의 Client::EFFECT_GPU_RENDER_FAMILY::MESH 분기는 "MeshParticle"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* ArtistCoreFamilyLabel(const Client::EFFECT_GPU_RENDER_FAMILY eFamily)
{
	// 판단 1. eFamily의 각 값에 대응하는 문자열을 여기서 선택한다. Client::EFFECT_GPU_RENDER_FAMILY::MESH에는 "MeshParticle"이
	// 대응한다.
	switch (eFamily)
	{
	case Client::EFFECT_GPU_RENDER_FAMILY::MESH:
		return "MeshParticle";
	case Client::EFFECT_GPU_RENDER_FAMILY::SPRITE:
		return "SpriteParticle";
	case Client::EFFECT_GPU_RENDER_FAMILY::DECAL:
		return "LocalDecal";
	case Client::EFFECT_GPU_RENDER_FAMILY::RIBBON:
		return "CascadeRibbon";
	case Client::EFFECT_GPU_RENDER_FAMILY::END:
	default:
		return "Invalid";
	}
}

// 직접 호출 · CEffect_Tool::Render_VisualProgramAuthoring
// eFamily의 Client::EFFECT_VISUAL_PROGRAM_FAMILY::MESH_PARTICLE 분기는 "MeshParticle"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* VisualProgramFamilyLabel(const Client::EFFECT_VISUAL_PROGRAM_FAMILY eFamily)
{
	switch (eFamily)
	{
	case Client::EFFECT_VISUAL_PROGRAM_FAMILY::MESH_PARTICLE:
		return "MeshParticle";
	case Client::EFFECT_VISUAL_PROGRAM_FAMILY::SPRITE_PARTICLE:
		return "SpriteParticle";
	case Client::EFFECT_VISUAL_PROGRAM_FAMILY::DECAL_PARTICLE:
		return "LocalDecal";
	case Client::EFFECT_VISUAL_PROGRAM_FAMILY::CASCADE_RIBBON:
		return "CascadeRibbon";
	case Client::EFFECT_VISUAL_PROGRAM_FAMILY::ANIMATION_TRAIL:
		return "AnimationTrail";
	case Client::EFFECT_VISUAL_PROGRAM_FAMILY::LIGHT_PARTICLE:
		return "LightParticle";
	case Client::EFFECT_VISUAL_PROGRAM_FAMILY::SCREEN_POST:
		return "ScreenPost";
	case Client::EFFECT_VISUAL_PROGRAM_FAMILY::END:
	default:
		return "Invalid";
	}
}

// 원본 모듈의 클래스 이름을 대소문자 차이 없이 분류해 역할과 설명을 돌려준다. 미등록 종류에는 기본 설명을 적용한다.
SOURCE_MODULE_UI_DESC Describe_SourceModule(const string_view strClassName)
{
	const string ClassName = Lower_Ascii(strClassName);

	if (ClassName.find("velocityoverlife") != string::npos)
	{
		return {"Velocity Over Life", "Scales or replaces particle velocity over normalized lifetime."};
	}

	// 판단 1. 원본 클래스 이름에서 회전 속도를 회전보다 먼저 구분한다. 이름의 일부만 겹친다고 단위 시간당 회전을 초기 각도로 설명하지 않기 위해서다.
	if (ClassName.find("meshrotationrate") != string::npos || ClassName.find("rotationrate") != string::npos)
	{
		return {"Rotation Speed", "Controls sprite or mesh angular velocity over particle life."};
	}

	if (ClassName.find("meshrotation") != string::npos || ClassName.find("rotation") != string::npos)
	{
		return {"Initial Rotation", "Defines the initial sprite or mesh orientation distribution."};
	}

	if (ClassName.find("initiallocation") != string::npos || ClassName.find("locationdirect") != string::npos)
	{
		return {"Initial Location", "Defines the emitter-relative starting position or direct source location."};
	}

	if (ClassName.find("bone") != string::npos || ClassName.find("socket") != string::npos)
	{
		return {"Bone / Socket Location", "Spawns from the named source bones or sockets and their selection policy."};
	}

	if (ClassName.find("locationsphere") != string::npos || ClassName.find("locationprimitivesphere") != string::npos)
	{
		return {"Sphere Surface", "Spawns particles from the source sphere volume or surface contract."};
	}

	if (ClassName.find("locationcylinder") != string::npos ||
		ClassName.find("locationprimitivecylinder") != string::npos)
	{
		return {"Cylinder Surface", "Spawns particles from the source cylinder volume or surface contract."};
	}

	if (ClassName.find("locationcircle") != string::npos || ClassName.find("locationprimitivecircle") != string::npos)
	{
		return {"Circle Surface", "Spawns particles from the source circle radius or surface contract."};
	}

	if (ClassName.find("vectorfield") != string::npos)
	{
		return {"Vector Field", "Applies the referenced local vector-field force and its source parameters."};
	}

	if (ClassName.find("cameraoffset") != string::npos)
	{
		return {"Camera Offset", "Offsets particles along the active camera direction."};
	}

	if (ClassName.find("subuv") != string::npos)
	{
		return {"SubUV Animation", "Selects and blends source texture-atlas frames over particle life."};
	}

	if (ClassName.find("dynamicparameter") != string::npos || ClassName.find("parameterdynamic") != string::npos)
	{
		return {"Dynamic Material Parameters", "Evaluates the four source particle-to-material parameter channels."};
	}

	if (ClassName.find("meshmaterial") != string::npos)
	{
		return {"Mesh Material Override", "Binds the source material overrides for mesh renderer sections."};
	}

	if (ClassName.find("typedatamesh") != string::npos)
	{
		return {"Mesh Renderer", "Defines the source mesh renderer asset, alignment, and material policy."};
	}

	if (ClassName.find("axislock") != string::npos)
	{
		return {"Renderer Axis Lock", "Constrains the renderer-facing or rotation axis using the source policy."};
	}

	if (ClassName.find("orbit") != string::npos)
	{
		return {"Orbit", "Applies source orbit offset, rotation, and rotation-rate distributions."};
	}

	if (ClassName.find("vortex") != string::npos)
	{
		return {"Vortex", "Applies the source vortex axis, strength, and radial motion."};
	}

	if (ClassName.find("event") != string::npos)
	{
		return {"Particle Event", "Defines source event generation or receiver behavior."};
	}

	if (ClassName.find("acceleration") != string::npos)
	{
		return {"Acceleration", "Adds the source acceleration distribution during particle life."};
	}

	if (ClassName.find("velocity") != string::npos)
	{
		return {"Initial Velocity", "Defines particle launch direction and speed distributions."};
	}

	if (ClassName.find("lifetime") != string::npos)
	{
		return {"Lifetime", "Defines the minimum, maximum, or curved particle lifetime."};
	}

	if (ClassName.find("spawn") != string::npos)
	{
		return {"Spawn", "Defines continuous spawn rate, rate scaling, or per-unit spawning."};
	}

	if (ClassName.find("size") != string::npos)
	{
		return {"Size", "Defines initial size or size scaling over particle life."};
	}

	if (ClassName.find("color") != string::npos || ClassName.find("alpha") != string::npos)
	{
		return {"Color / Alpha", "Defines source color, alpha, and their lifetime curves."};
	}

	if (ClassName.find("location") != string::npos)
	{
		return {"Location", "Defines emitter-relative position offsets or source-emitter locations."};
	}

	if (ClassName.find("required") != string::npos)
	{
		return {"Emitter Contract", "Defines renderer alignment, local space, duration, delay, and loop policy."};
	}

	return {};
}

string Friendly_SourcePropertyLabel(const string_view strPropertyPath)
{
	string Label(strPropertyPath);
	constexpr string_view DistributionSuffix = ".distribution";

	if (Label.ends_with(DistributionSuffix))
	{
		Label.erase(Label.size() - DistributionSuffix.size());
	}

	const size_t iLastDot = Label.rfind('.');

	if (iLastDot != string::npos)
	{
		Label.erase(0u, iLastDot + 1u);
	}

	string Friendly;
	Friendly.reserve(Label.size() + 8u);

	for (size_t iCharacter = 0u; iCharacter < Label.size(); ++iCharacter)
	{
		const char Character = Label[iCharacter];

		if (Character == '_' || Character == '-')
		{
			if (!Friendly.empty() && Friendly.back() != ' ')
			{
				Friendly.push_back(' ');
			}

			continue;
		}

		if (!Friendly.empty() && iCharacter > 0u && std::isupper(static_cast<unsigned char>(Character)) &&
			!std::isupper(static_cast<unsigned char>(Label[iCharacter - 1u])) && Friendly.back() != ' ')
		{
			Friendly.push_back(' ');
		}

		Friendly.push_back(Character);
	}

	// 판단 1. 원본 속성 경로를 도구에서 읽기 쉬운 이름으로 바꾼다. 표시 이름을 만들 수 없으면 원래 경로를 반환한다.
	return Friendly.empty() ? string(strPropertyPath) : Friendly;
}

static void Add_MaterialGroup(set<string>& Groups, const string& strGroup)
{
	Groups.insert(strGroup.empty() ? "(Ungrouped)" : strGroup);
}

static auto Matches_MaterialGroup(const string& Group, const string& strGroup)
{
	return (strGroup.empty() ? "(Ungrouped)" : strGroup) == Group;
}

static auto Get_TextureAddressLabel(const Client::EFFECT_TEXTURE_ADDRESS_MODE eMode)
{
	return eMode == Client::EFFECT_TEXTURE_ADDRESS_MODE::CLAMP ? "Clamp" : "Wrap";
}

// AddGroup에 Texture.strGroup를 인자로 전달한다.
void Render_SourceMaterialParameterGroups(
	const Client::EFFECT_SOURCE_MATERIAL_DESC& SourceMaterial, Client::CEffectThumbnailCache* pThumbnailCache)
{
	const size_t iParameterCount = SourceMaterial.Textures.size() + SourceMaterial.Scalars.size() +
								   SourceMaterial.Vectors.size() + SourceMaterial.StaticSwitches.size();

	if (!ImGui::CollapsingHeader(
			("Material Instance Parameters (" + std::to_string(iParameterCount) + ")").c_str(),
			ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	ImGui::TextDisabled("Read-only source names, groups, and resolved MI values.");
	ImGui::TextWrapped(
		"Parent: %s",
		SourceMaterial.strParentMaterialPath.empty() ? "(none)" : SourceMaterial.strParentMaterialPath.c_str());
	ImGui::TextWrapped(
		"Profile: %s | Runtime: %s",
		SourceMaterial.strProfileId.empty() ? "(none)" : SourceMaterial.strProfileId.c_str(),
		SourceMaterial.strRuntimeShaderProfileId.empty() ? "(none)" : SourceMaterial.strRuntimeShaderProfileId.c_str());

	set<string> Groups;

	for (const Client::EFFECT_NAMED_TEXTURE_DESC& Texture : SourceMaterial.Textures)
	{
		Add_MaterialGroup(Groups, Texture.strGroup);
	}

	for (const Client::EFFECT_NAMED_FLOAT_DESC& Scalar : SourceMaterial.Scalars)
	{
		Add_MaterialGroup(Groups, Scalar.strGroup);
	}

	for (const Client::EFFECT_NAMED_FLOAT4_DESC& Vector : SourceMaterial.Vectors)
	{
		Add_MaterialGroup(Groups, Vector.strGroup);
	}

	for (const Client::EFFECT_NAMED_BOOL_DESC& StaticSwitch : SourceMaterial.StaticSwitches)
	{
		Add_MaterialGroup(Groups, StaticSwitch.strGroup);
	}

	for (const string& Group : Groups)
	{

		size_t iGroupCount = 0u;

		for (const auto& Value : SourceMaterial.Textures)
		{
			if (Matches_MaterialGroup(Group, Value.strGroup))
			{
				++iGroupCount;
			}
		}

		for (const auto& Value : SourceMaterial.Scalars)
		{
			if (Matches_MaterialGroup(Group, Value.strGroup))
			{
				++iGroupCount;
			}
		}

		for (const auto& Value : SourceMaterial.Vectors)
		{
			if (Matches_MaterialGroup(Group, Value.strGroup))
			{
				++iGroupCount;
			}
		}

		for (const auto& Value : SourceMaterial.StaticSwitches)
		{
			if (Matches_MaterialGroup(Group, Value.strGroup))
			{
				++iGroupCount;
			}
		}

		const string GroupLabel = Group + " (" + std::to_string(iGroupCount) + ")";

		if (!ImGui::TreeNodeEx(GroupLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
		{
			continue;
		}

		for (size_t iTexture = 0u; iTexture < SourceMaterial.Textures.size(); ++iTexture)
		{
			const Client::EFFECT_NAMED_TEXTURE_DESC& Texture = SourceMaterial.Textures[iTexture];

			if (!Matches_MaterialGroup(Group, Texture.strGroup))
			{
				continue;
			}

			const char* pColorSpace =
				Texture.eColorSpace == Client::EFFECT_TEXTURE_COLOR_SPACE::SRGB ? "sRGB" : "Linear";

			ImGui::PushID(static_cast<int>(iTexture));
			ImGui::BeginGroup();

			if (nullptr != pThumbnailCache && !Texture.strAssetId.empty())
			{
				const Client::CEffectThumbnailCache::RESULT Thumbnail =
					pThumbnailCache->Request(Texture.strAssetId, Client::EFFECT_RESOURCE_FILE_KIND::TEXTURE);

				if (nullptr != Thumbnail.pTextureView)
				{
					ImGui::Image(Thumbnail.pTextureView, ImVec2(48.f, 48.f));
				}
				else
				{
					ImGui::Button("DDS", ImVec2(48.f, 48.f));

					// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
					if (ImGui::IsItemHovered() && nullptr != Thumbnail.pError)
					{
						ImGui::SetTooltip("%s", Thumbnail.pError->c_str());
					}
				}
			}
			else
			{
				ImGui::Button("DDS", ImVec2(48.f, 48.f));
			}

			ImGui::SameLine();
			ImGui::BeginGroup();
			ImGui::Text("Texture | %s", Texture.strName.c_str());
			ImGui::TextWrapped("DDS: %s", Texture.strAssetId.empty() ? "(unresolved)" : Texture.strAssetId.c_str());

			if (ImGui::IsItemHovered() && !Texture.strSourceObjectPath.empty())
			{
				ImGui::SetTooltip("Source: %s", Texture.strSourceObjectPath.c_str());
			}

			ImGui::TextDisabled(
				"Address U/V: %s / %s | %s",
				Get_TextureAddressLabel(Texture.eAddressU),
				Get_TextureAddressLabel(Texture.eAddressV),
				pColorSpace);
			ImGui::TextDisabled("Sampling: %s", Texture.strSamplingEvidence.c_str());
			ImGui::EndGroup();
			ImGui::EndGroup();
			ImGui::PopID();
		}

		for (const Client::EFFECT_NAMED_FLOAT_DESC& Scalar : SourceMaterial.Scalars)
		{
			if (Matches_MaterialGroup(Group, Scalar.strGroup))
			{
				ImGui::BulletText("Scalar | %s = %.9g", Scalar.strName.c_str(), Scalar.fValue);
			}
		}

		for (const Client::EFFECT_NAMED_FLOAT4_DESC& Vector : SourceMaterial.Vectors)
		{
			if (Matches_MaterialGroup(Group, Vector.strGroup))
			{
				ImGui::BulletText(
					"Vector | %s = [%.6g, %.6g, %.6g, %.6g]",
					Vector.strName.c_str(),
					Vector.vValue.x,
					Vector.vValue.y,
					Vector.vValue.z,
					Vector.vValue.w);
			}
		}

		for (const Client::EFFECT_NAMED_BOOL_DESC& StaticSwitch : SourceMaterial.StaticSwitches)
		{
			if (Matches_MaterialGroup(Group, StaticSwitch.strGroup))
			{
				ImGui::BulletText(
					"Static Switch | %s = %s",
					StaticSwitch.strName.c_str(),
					StaticSwitch.bValue ? "true" : "false");
			}
		}

		ImGui::TreePop();
	}

	if (0u == iParameterCount)
	{
		ImGui::TextDisabled("(no named MI parameters or texture lanes captured)");
	}

	ImGui::TextDisabled(
		"Dynamic semantics: X=%s | Y=%s | Z=%s | W=%s",
		SourceMaterial.DynamicParameterSemantics[0].c_str(),
		SourceMaterial.DynamicParameterSemantics[1].c_str(),
		SourceMaterial.DynamicParameterSemantics[2].c_str(),
		SourceMaterial.DynamicParameterSemantics[3].c_str());
	ImGui::TextDisabled("SubUV mode: %s", SourceMaterial.strSubUVMode.c_str());
}

NS_END
