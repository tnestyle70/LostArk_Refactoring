#include "DeferredMaterialRenderUtils.h"
#include "BinaryAsset/ModelAssetData.h"
#include "Model.h"
#include "GameInstance.h"
#include "Engine_RenderTypes.h"
#include "Shader.h"

/* Source hair programs keep the original's masked/translucent switch in one
base constant row (read off each program's discard gate). The masked mode
discards below the native threshold and writes depth through the two-sided
deferred pass, so the hair cards occlude each other; the forward translucent
pass then blends only the soft edge on top. Hair programs whose source has
no masked mode get the same base pass with the shader's own alpha cut. */
static constexpr uint32_t SOURCE_CHARACTER_TWO_SIDED_PASS = 6u;
static constexpr uint32_t HAIR_MASKED_PASS_NONE = 0u;
static constexpr uint32_t HAIR_MASKED_PASS_NATIVE = 1u;
static constexpr uint32_t HAIR_MASKED_PASS_ALPHA_CUT = 2u;

// 호출 위치 · Render_SourceHairMaskedMesh
// UINT32_MAX 값을 인자 maskedRow에 기록한다. program가 169u인 분기에서는 HAIR_MASKED_PASS_ALPHA_CUT를 반환한다.
static uint32_t Resolve_HairMaskedPassMode(uint32_t program, uint32_t& maskedRow)
{
	maskedRow = UINT32_MAX;

	switch (program)
	{
	case 7u:
		maskedRow = 26u;
		return HAIR_MASKED_PASS_NATIVE;
	case 166u:
		maskedRow = 28u;
		return HAIR_MASKED_PASS_NATIVE;
	case 170u:
	case 172u:
		maskedRow = 27u;
		return HAIR_MASKED_PASS_NATIVE;
	case 182u:
		maskedRow = 24u;
		return HAIR_MASKED_PASS_NATIVE;
	case 18u:
	case 99u:
	case 160u:
	case 168u:
	case 169u:
		return HAIR_MASKED_PASS_ALPHA_CUT;
	default:
		return HAIR_MASKED_PASS_NONE;
	}
}

// 대표 호출 위치 · Bind_SourceHitColor
// surface의 family·sourceCharacter 값을 입력으로 사용한다.
static uint32_t SourceHitColorRow(const Engine::MODEL_SURFACE_PARAMETERS* surface)
{
	// 판단 1. surface의 멤버 sourceCharacter에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!surface || surface->family != Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		return UINT32_MAX;
	}

	// Original Hit_Color uniform packing; all these monster permutations
	// consume it in Base only. Keep shared material/light rows immutable.
	switch (surface->sourceCharacter.program)
	{
	case 21u:
	case 28u:
	case 238u:
		return 14u;
	case 22u:
	case 92u:
	case 93u:
		return 3u;
	case 23u:
		return 17u;
	case 24u:
	case 25u:
		return 15u;
	case 26u:
	case 29u:
	case 30u:
	case 32u:
		return 12u;
	case 27u:
		return 16u;
	case 31u:
	case 84u:
		return 13u;
	default:
		return UINT32_MAX;
	}
}

// 대표 호출 위치 · Bind_DeferredMaterialInputs
// surface의 sourceCharacter 값을 입력으로 사용한다.
static HRESULT Bind_SourceHitColor(
	const shared_ptr<Engine::CShader>& shader,
	const Engine::MODEL_SURFACE_PARAMETERS* surface,
	const Client::DEFERRED_EMISSIVE_OVERRIDE* presentation)
{
	const uint32_t row = SourceHitColorRow(surface);

	// 판단 1. presentation->fIntensity가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (row == UINT32_MAX || !presentation || !presentation->isEnabled || !presentation->usesSurfaceDetailMask ||
		!std::isfinite(presentation->fIntensity) || presentation->fIntensity <= 0.f)
	{
		return S_OK;
	}

	auto constants = surface->sourceCharacter.baseConstants;
	constants[row].x = presentation->vColor.x * presentation->fIntensity;
	constants[row].y = presentation->vColor.y * presentation->fIntensity;
	constants[row].z = presentation->vColor.z * presentation->fIntensity;

	return shader->Bind_RawValue("g_SourceCharacterBaseConstants", constants.data(), sizeof(constants));
}

static constexpr string_view VALTAN_MATERIAL_PROFILE = "material.valtan.monster-base.v1";
static constexpr float4_t VALTAN_MASKED_TEAL_COLOR = float4_t(0.f, 1.35f, 1.55f, 1.f);

// 호출 위치 · Resolve_DeferredMaterialProfile
static f32_t Resolve_ValtanEmissiveIntensity(string_view strMaterialName)
{
	// 판단 1. strMaterialName == "mn_rpbf_01_2_mi" 조건이 맞는 경우 15.f를 반환한다.
	if (strMaterialName == "mn_rpbf_01_2_mi")
	{
		return 15.f;
	}

	if (strMaterialName == "mn_rpbf_01_1_mi" || strMaterialName == "wp_mn_rpbf_01_1_mi")
	{
		return 10.f;
	}

	if (strMaterialName == "mn_rpbf_01_mi" || strMaterialName == "wp_mn_rpbf_01_mi")
	{
		return 5.f;
	}

	return 0.f;
}

// 대표 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Render
// 반환할 Profile의 vEmissiveColor에 VALTAN_MASKED_TEAL_COLOR를 기록한다.

Client::DEFERRED_MATERIAL_PROFILE Client::Resolve_DeferredMaterialProfile(
	string_view strProfileId, string_view strMaterialName)
{
	DEFERRED_MATERIAL_PROFILE Profile{};

	if (strProfileId == VALTAN_MATERIAL_PROFILE)
	{
		/* The deferred path has no per-material ambient RGB target.  The
		   authored E map is the exact body/axe part mask for unlit ambient
		   energy, so keep the mask and apply the teal weights here. */
		Profile.vEmissiveColor = VALTAN_MASKED_TEAL_COLOR;
		Profile.fEmissiveIntensity = Resolve_ValtanEmissiveIntensity(strMaterialName);
	}

	return Profile;
}

// 대표 호출 위치 · Bind_DeferredMaterialInputs
// 입력 meshIndex를 Model.Get_MaterialSurface에 전달한다. Model가 해당 처리를 맡는다.
bool_t Client::Uses_BasicCharacterMaterialFallback(
	const Engine::CModel& Model, uint32_t meshIndex, bool_t hasDiffuseInput)
{
	if (Engine::CGameInstance::Get().Get_MaterialRenderSettings().bUseSourceMaterials)
	{
		return false;
	}

	const auto* surface = Model.Get_MaterialSurface(meshIndex);

	// 판단 1. surface의 멤버 sourceCharacter에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!surface || surface->family != Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		return false;
	}

	const uint32_t program = surface->sourceCharacter.program;

	// These installed classic/real-PBR and monster programs use deferred base
	// passes with a legacy texture branch. Hair/eyelash have separate coverage.
	const bool texturedDeferred =
		(program >= 1u && program <= 5u) || (program >= 8u && program <= 17u) || (program >= 21u && program <= 32u);

	return texturedDeferred && (hasDiffuseInput || Model.Has_MaterialTexture(meshIndex, aiTextureType_DIFFUSE));
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Render
// pEmissiveOverride의 fIntensity·isEnabled·usesSurfaceDetailMask 값을 입력으로 사용한다.
HRESULT Client::Bind_DeferredMaterialInputs(
	Engine::CModel& Model,
	const shared_ptr<Engine::CShader>& pShader,
	uint32_t iMeshIndex,
	const DEFERRED_MATERIAL_PROFILE& Profile,
	const DEFERRED_EMISSIVE_OVERRIDE* pEmissiveOverride,
	const ComPtr<ID3D11ShaderResourceView>& diffuseOverride,
	bool_t nativeBinaryBasePass)
{
	// 판단 1. pShader의 멤버 Bind_RawValue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pShader || iMeshIndex >= Model.Get_NumMeshes())
	{
		return E_INVALIDARG;
	}

	// A diffuse override can bypass CMaterial's shared-program reset.
	const uint32_t noSurface = 0u;

	pShader->Bind_RawValue("g_SurfaceProgram", &noSurface, sizeof(noSurface));
	pShader->Bind_RawValue("g_SourceCharacterProgram", &noSurface, sizeof(noSurface));
	pShader->Bind_RawValue("g_SourceCharacterRow", &noSurface, sizeof(noSurface));
	pShader->Bind_RawValue("g_HasSurfaceDefinition", &noSurface, sizeof(noSurface));

	const bool_t hasValidOverride = nullptr != pEmissiveOverride && pEmissiveOverride->isEnabled &&
									std::isfinite(pEmissiveOverride->fIntensity) && pEmissiveOverride->fIntensity > 0.f;

	const auto* hitSurface = Model.Get_MaterialSurface(iMeshIndex);

	const bool basicMaterial = Uses_BasicCharacterMaterialFallback(Model, iMeshIndex, diffuseOverride != nullptr);

	const bool_t nativeHit = !basicMaterial && hasValidOverride && pEmissiveOverride->usesSurfaceDetailMask &&
							 SourceHitColorRow(hitSurface) != UINT32_MAX;

	const uint32_t iHasFullSurfaceEmissiveOverride = hasValidOverride && !nativeHit ? 1u : 0u;
	const float4_t vFullSurfaceEmissiveColor =
		hasValidOverride ? pEmissiveOverride->vColor : float4_t(1.f, 1.f, 1.f, 1.f);
	const f32_t fFullSurfaceEmissiveIntensity = hasValidOverride ? pEmissiveOverride->fIntensity : 0.f;
	const uint32_t iFullSurfaceEmissiveMaskMode =
		hasValidOverride && pEmissiveOverride->usesSurfaceDetailMask ? 1u : 0u;
	HRESULT hFirstBindFailure = S_OK;
	const auto BindFailed = [&hFirstBindFailure](const HRESULT hResult)
	{
		// 판단 2. hResult의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 false를 반환한다.
		if (SUCCEEDED(hResult))
		{
			return false;
		}

		if (SUCCEEDED(hFirstBindFailure))
		{
			hFirstBindFailure = hResult;
		}

		return true;
	};

	const auto* surface = nativeBinaryBasePass && !basicMaterial ? Model.Get_MaterialSurface(iMeshIndex) : nullptr;

	if (surface && surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
		surface->sourceCharacter.program != 0u)
	{
		// The binary native base branch reads its own texture registers and returns
		// before legacy lighting/dye. Preserve diffuse admission/reset and the
		// independent hit/skill glow, then publish the same native material row.
		// 실패 조건 1. 재정의 diffuse와 모델 기본 재질 중 지정된 입력을 바인딩해야 한다.
		// 실패 조건 2. 선택한 텍스처와 셰이더 상수가 함께 준비되지 않으면 해당 재질을 제출할 수 없다.
		if (BindFailed(
				diffuseOverride
					? pShader->Bind_Texture("g_DiffuseTexture", diffuseOverride)
					: Model.Bind_Material(pShader, "g_DiffuseTexture", iMeshIndex, aiTextureType_DIFFUSE, 0)) ||
			BindFailed(pShader->Bind_RawValue(
				"g_HasFullSurfaceEmissiveOverride",
				&iHasFullSurfaceEmissiveOverride,
				sizeof(iHasFullSurfaceEmissiveOverride))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_FullSurfaceEmissiveColor",
				&vFullSurfaceEmissiveColor,
				sizeof(vFullSurfaceEmissiveColor))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_FullSurfaceEmissiveIntensity",
				&fFullSurfaceEmissiveIntensity,
				sizeof(fFullSurfaceEmissiveIntensity))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_FullSurfaceEmissiveMaskMode",
				&iFullSurfaceEmissiveMaskMode,
				sizeof(iFullSurfaceEmissiveMaskMode))))
		{
			return hFirstBindFailure;
		}

		const HRESULT native = Model.Bind_SourceCharacter(pShader, iMeshIndex);

		return FAILED(native) ? native : Bind_SourceHitColor(pShader, hitSurface, pEmissiveOverride);
	}

	const uint32_t iHasNormal = Model.Has_MaterialTexture(iMeshIndex, aiTextureType_NORMALS) ? 1u : 0u;
	const uint32_t iHasSpecular = Model.Has_MaterialTexture(iMeshIndex, aiTextureType_SPECULAR) ? 1u : 0u;
	const uint32_t iHasEmissive = Model.Has_MaterialTexture(iMeshIndex, aiTextureType_EMISSIVE) ? 1u : 0u;

	// 실패 조건 1. 표면 재질의 텍스처와 사용 여부 플래그는 서로 맞아야 한다.
	// 실패 조건 2. 선택 자원이 있는 경우에만 해당 바인딩을 요구한다. 앞 단계가 실패하면 뒤쪽 슬롯을 계속 쓰지 않는다.
	if (BindFailed(
			diffuseOverride ? pShader->Bind_Texture("g_DiffuseTexture", diffuseOverride)
							: Model.Bind_Material(pShader, "g_DiffuseTexture", iMeshIndex, aiTextureType_DIFFUSE, 0)) ||
		BindFailed(pShader->Bind_RawValue("g_HasNormalTexture", &iHasNormal, sizeof(iHasNormal))) ||
		(0u != iHasNormal &&
		 BindFailed(Model.Bind_Material(pShader, "g_NormalTexture", iMeshIndex, aiTextureType_NORMALS, 0))) ||
		BindFailed(pShader->Bind_RawValue("g_HasSpecularTexture", &iHasSpecular, sizeof(iHasSpecular))) ||
		BindFailed(pShader->Bind_RawValue(
			"g_SpecularIntensity",
			&Profile.fSpecularIntensity,
			sizeof(Profile.fSpecularIntensity))) ||
		BindFailed(
			pShader->Bind_RawValue("g_SpecularPower", &Profile.fSpecularPower, sizeof(Profile.fSpecularPower))) ||
		(0u != iHasSpecular &&
		 BindFailed(Model.Bind_Material(pShader, "g_SpecularTexture", iMeshIndex, aiTextureType_SPECULAR, 0))) ||
		BindFailed(pShader->Bind_RawValue("g_HasEmissiveTexture", &iHasEmissive, sizeof(iHasEmissive))) ||
		BindFailed(
			pShader->Bind_RawValue("g_EmissiveColor", &Profile.vEmissiveColor, sizeof(Profile.vEmissiveColor))) ||
		BindFailed(pShader->Bind_RawValue(
			"g_EmissiveIntensity",
			&Profile.fEmissiveIntensity,
			sizeof(Profile.fEmissiveIntensity))) ||
		BindFailed(pShader->Bind_RawValue(
			"g_HasFullSurfaceEmissiveOverride",
			&iHasFullSurfaceEmissiveOverride,
			sizeof(iHasFullSurfaceEmissiveOverride))) ||
		BindFailed(pShader->Bind_RawValue(
			"g_FullSurfaceEmissiveColor",
			&vFullSurfaceEmissiveColor,
			sizeof(vFullSurfaceEmissiveColor))) ||
		BindFailed(pShader->Bind_RawValue(
			"g_FullSurfaceEmissiveIntensity",
			&fFullSurfaceEmissiveIntensity,
			sizeof(fFullSurfaceEmissiveIntensity))) ||
		BindFailed(pShader->Bind_RawValue(
			"g_FullSurfaceEmissiveMaskMode",
			&iFullSurfaceEmissiveMaskMode,
			sizeof(iFullSurfaceEmissiveMaskMode))) ||
		(0u != iHasEmissive &&
		 BindFailed(Model.Bind_Material(pShader, "g_EmissiveTexture", iMeshIndex, aiTextureType_EMISSIVE, 0))))
	{
		return hFirstBindFailure;
	}

	const Engine::MODEL_COLOR_TINT* pColorTint = Model.Get_MaterialColorTint(iMeshIndex);
	const uint32_t iHasDyeMask = nullptr != pColorTint && pColorTint->isEnabled &&
										 Model.Has_MaterialTexture(iMeshIndex, aiTextureType_BASE_COLOR)
									 ? 1u
									 : 0u;

	/* Some shaders behind this utility never declare the dye contract; their
	compiled default of 0 is already right, so a rejected name is not an
	error. It still has to be attempted every mesh, or a dyed mesh would leave
	the flag stuck on for the undyed mesh that follows. */
	pShader->Bind_RawValue("g_HasDyeMask", &iHasDyeMask, sizeof(iHasDyeMask));

	const uint32_t iDyeMode = nullptr != pColorTint && pColorTint->isHairMask ? 1u : 0u;
	pShader->Bind_RawValue("g_DyeIsHair", &iDyeMode, sizeof(iDyeMode));

	/* Identity on every material the creation screen has not repainted, so this is a no-op
	everywhere else. Bound every mesh for the same reason the dye flag is. */
	static constexpr float4_t IDENTITY_TINT{1.f, 1.f, 1.f, 1.f};
	const float4_t* pDiffuseTint = Model.Get_MaterialDiffuseTint(iMeshIndex);
	pShader->Bind_RawValue("g_DiffuseTint", nullptr != pDiffuseTint ? pDiffuseTint : &IDENTITY_TINT, sizeof(float4_t));

	// 허용 조건 1. 염색 마스크를 사용하는 재질에서만 이 바인딩들이 필요하다.
	// 허용 조건 2. 필요한 텍스처나 셰이더 상수 중 하나라도 설정할 수 없으면 해당 재질 패스를 중단한다.
	if (0u != iHasDyeMask &&
		(BindFailed(Model.Bind_Material(pShader, "g_DyeMaskTexture", iMeshIndex, aiTextureType_BASE_COLOR, 0)) ||
		 BindFailed(pShader->Bind_RawValue("g_DyeDiffuseColor", &pColorTint->vDiffuse, sizeof(pColorTint->vDiffuse))) ||
		 BindFailed(pShader->Bind_RawValue("g_DyeRegionA", &pColorTint->vRegionA, sizeof(pColorTint->vRegionA))) ||
		 BindFailed(pShader->Bind_RawValue("g_DyeRegionB", &pColorTint->vRegionB, sizeof(pColorTint->vRegionB))) ||
		 BindFailed(pShader->Bind_RawValue("g_DyeRegionC", &pColorTint->vRegionC, sizeof(pColorTint->vRegionC)))))
	{
		return hFirstBindFailure;
	}

	if (basicMaterial)
	{
		return S_OK;
	}

	const HRESULT native = Model.Bind_SourceCharacter(pShader, iMeshIndex);

	return FAILED(native) ? native : Bind_SourceHitColor(pShader, hitSurface, pEmissiveOverride);
}

// 대표 호출 위치 · Part_Equipment.cpp의 CPart_Equipment::Render_Pass
// 셰이더의 "g_SourceCharacterBaseConstants", "g_SourceCharacterHairMaskedPass" 슬롯을 현재 그리기 입력으로 바인딩한다. maskedPass는 "g_SourceCharacterHairMaskedPass"에 전달한다.
HRESULT Client::Render_SourceHairMaskedMesh(
	Engine::CModel& Model,
	const shared_ptr<Engine::CShader>& pShader,
	const uint32_t meshIndex,
	const DEFERRED_MATERIAL_PROFILE& Profile,
	const DEFERRED_EMISSIVE_OVERRIDE* pEmissiveOverride,
	const ComPtr<ID3D11ShaderResourceView>& diffuseOverride)
{
	// 판단 1. pShader의 멤버 Bind_RawValue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!pShader || meshIndex >= Model.Get_NumMeshes())
	{
		return E_INVALIDARG;
	}

	const auto* surface = Model.Get_MaterialSurface(meshIndex);

	if (!Model.Is_Skinned() || !surface || surface->family != Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		return S_FALSE;
	}

	uint32_t maskedRow = UINT32_MAX;
	const uint32_t maskedPass = Resolve_HairMaskedPassMode(surface->sourceCharacter.program, maskedRow);

	if (HAIR_MASKED_PASS_NONE == maskedPass)
	{
		return S_FALSE;
	}

	HRESULT result =
		Bind_DeferredMaterialInputs(Model, pShader, meshIndex, Profile, pEmissiveOverride, diffuseOverride);

	if (FAILED(result))
	{
		return result;
	}

	auto constants = surface->sourceCharacter.baseConstants;

	if (UINT32_MAX != maskedRow)
	{
		constants[maskedRow].x = 1.f;
	}

	result = pShader->Bind_RawValue("g_SourceCharacterBaseConstants", constants.data(), sizeof(constants));

	if (SUCCEEDED(result))
	{
		result = pShader->Bind_RawValue("g_SourceCharacterHairMaskedPass", &maskedPass, sizeof(maskedPass));
	}

	// 판단 2. result의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 result에
	// pShader->Begin(SOURCE_CHARACTER_TWO_SIDED_PASS) 값을 저장한다.
	if (SUCCEEDED(result))
	{
		result = pShader->Begin(SOURCE_CHARACTER_TWO_SIDED_PASS);
	}

	if (SUCCEEDED(result))
	{
		result = Model.Render(meshIndex);
	}

	const uint32_t translucentPass = HAIR_MASKED_PASS_NONE;
	const HRESULT resetMode =
		pShader->Bind_RawValue("g_SourceCharacterHairMaskedPass", &translucentPass, sizeof(translucentPass));
	const HRESULT resetConstants = pShader->Bind_RawValue(
		"g_SourceCharacterBaseConstants",
		surface->sourceCharacter.baseConstants.data(),
		sizeof(constants));

	if (FAILED(result))
	{
		return result;
	}

	return FAILED(resetMode) ? resetMode : resetConstants;
}

// 유효한 셰이더와 메시 인덱스가 있어야 전투 가리키기 실루엣을 그린다. 윤곽선 모드와 나머지 모드의 셰이더 패스를 구분한다.
// 직접 호출 위치 · CActorObject::Render_DeferredOverlay(ActorObject.cpp).
HRESULT Client::Render_CombatHoverSilhouetteMesh(
	Engine::CModel& model,
	const shared_ptr<Engine::CShader>& shader,
	const uint32_t meshIndex,
	const COMBAT_HOVER_PHASE phase)
{
	// 판단 1. shader의 멤버 Bind_RawValue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!shader || meshIndex >= model.Get_NumMeshes())
	{
		return E_INVALIDARG;
	}

	const auto viewport = Engine::CGameInstance::Get().Get_ViewportSize();

	// 판단 2. viewport.x는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
	if (viewport.x <= 0.f || viewport.y <= 0.f)
	{
		return S_FALSE;
	}

	const float2_t width = {8.f / viewport.x, 8.f / viewport.y};
	const uint32_t stencil = phase == COMBAT_HOVER_PHASE::CLEAR ? 0u : 0x80u;

	if (FAILED(shader->Bind_RawValue("g_CombatHoverNdcWidth", &width, sizeof(width))) ||
		FAILED(shader->Bind_RawValue("g_CombatHoverStencilReference", &stencil, sizeof(stencil))) ||
		FAILED(shader->Begin(phase == COMBAT_HOVER_PHASE::OUTLINE ? 21u : 20u)))
	{
		return E_FAIL;
	}

	return model.Render(meshIndex);
}

// 대표 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Render
// pOverride의 isCombatHovered 값을 입력으로 사용한다.
HRESULT Client::Render_CombatHoverMesh(
	Engine::CModel& Model,
	const shared_ptr<Engine::CShader>& pShader,
	const uint32_t iMeshIndex,
	const DEFERRED_EMISSIVE_OVERRIDE* pOverride,
	const bool_t isSkinned,
	const bool_t forward,
	const bool_t reflected)
{
	if (!pOverride || !pOverride->isCombatHovered)
	{
		return S_FALSE;
	}

	// 판단 1. pShader의 멤버 Bind_RawValue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!pShader || iMeshIndex >= Model.Get_NumMeshes())
	{
		return E_INVALIDARG;
	}

	const float2_t viewport = Engine::CGameInstance::Get().Get_ViewportSize();

	// 판단 2. viewport.x는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
	if (viewport.x <= 0.f || viewport.y <= 0.f)
	{
		return S_FALSE;
	}

	// Two physical pixels, independent of boss scale or distance.
	const float2_t ndc = {4.f / viewport.x, 4.f / viewport.y};
	const uint32_t pass = (isSkinned ? 18u : 28u) + (forward ? 1u : 0u);
	const uint32_t reflectedWinding = reflected ? 1u : 0u;

	if (FAILED(pShader->Bind_RawValue("g_CombatHoverReflected", &reflectedWinding, sizeof(reflectedWinding))) ||
		FAILED(pShader->Bind_RawValue("g_CombatHoverNdcWidth", &ndc, sizeof(ndc))) || FAILED(pShader->Begin(pass)))
	{
		return E_FAIL;
	}

	return Model.Render(iMeshIndex);
}

// 대표 호출 위치 · WorldSequenceObject.cpp의 CWorldSequenceObject::Render
// 셰이더의 "g_HasFullSurfaceEmissiveOverride", "g_FullSurfaceEmissiveColor", "g_FullSurfaceEmissiveIntensity" 슬롯을 현재 그리기 입력으로 바인딩한다. enabled는 "g_HasFullSurfaceEmissiveOverride"에 전달한다.
HRESULT Client::Bind_CombatPresentationInputs(
	Engine::CModel& Model,
	const shared_ptr<Engine::CShader>& pShader,
	const uint32_t meshIndex,
	const DEFERRED_EMISSIVE_OVERRIDE& presentation)
{
	// 판단 1. pShader의 멤버 Bind_RawValue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!pShader || meshIndex >= Model.Get_NumMeshes())
	{
		return E_INVALIDARG;
	}

	const auto* surface = Model.Get_MaterialSurface(meshIndex);

	// The caller has just completed material binding, including a possible
	// explicit diffuse override on a model without its own diffuse slot.
	const bool basicMaterial = Uses_BasicCharacterMaterialFallback(Model, meshIndex, true);
	const bool nativeHit =
		!basicMaterial && presentation.usesSurfaceDetailMask && SourceHitColorRow(surface) != UINT32_MAX;
	const uint32_t enabled =
		!nativeHit && presentation.isEnabled && std::isfinite(presentation.fIntensity) && presentation.fIntensity > 0.f
			? 1u
			: 0u;
	const uint32_t maskMode = presentation.usesSurfaceDetailMask ? 1u : 0u;
	const float intensity = enabled ? presentation.fIntensity : 0.f;

	if (FAILED(pShader->Bind_RawValue("g_HasFullSurfaceEmissiveOverride", &enabled, sizeof(enabled))) ||
		FAILED(
			pShader->Bind_RawValue("g_FullSurfaceEmissiveColor", &presentation.vColor, sizeof(presentation.vColor))) ||
		FAILED(pShader->Bind_RawValue("g_FullSurfaceEmissiveIntensity", &intensity, sizeof(intensity))) ||
		FAILED(pShader->Bind_RawValue("g_FullSurfaceEmissiveMaskMode", &maskMode, sizeof(maskMode))))
	{
		return E_FAIL;
	}

	return basicMaterial ? S_OK : Bind_SourceHitColor(pShader, surface, &presentation);
}
