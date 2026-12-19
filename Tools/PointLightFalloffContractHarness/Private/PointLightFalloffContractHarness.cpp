#include "Effect_LightPresentation.h"
#include "../../Build/Tool_Defines.h"
#include "Engine_RenderTypes.h"
#include "Engine_VertexTypes.h"
#include "Light.h"
#include "Light_Manager.h"
#include "MapLightDocument.h"
#include "Presentation_Manager.h"
#include "Shader.h"
#include "VIBuffer_Rect.h"
#include <Windows.h>

using namespace Client;
using namespace Engine;

static_assert(sizeof(LIGHT_DESC) == 124u);
static_assert(offsetof(LIGHT_DESC, fRange) == 36u);
static_assert(offsetof(LIGHT_DESC, fFalloffExponent) == 40u);
static_assert(offsetof(LIGHT_DESC, vDiffuse) == 44u);
static_assert(offsetof(LIGHT_DESC, fSpotInnerCos) == 92u);
static_assert(offsetof(LIGHT_DESC, fSpotOuterCos) == 96u);
static_assert(16u == ETOUI(DEFERRED::SPOT));
static_assert(17u == ETOUI(DEFERRED::PRESENTATION_DISPLAY_OVERLAY));
static_assert(18u == ETOUI(DEFERRED::SOURCE_LIGHT_MASK));

NS_BEGIN(PointLightFalloffHarnessDetail)
constexpr f32_t ARTIST_POINT_LIGHT_SOURCE_RADIUS_UE = 200.f;
constexpr f32_t ARTIST_POINT_LIGHT_UE_SCALE = 0.01f;
constexpr f32_t ARTIST_POINT_LIGHT_RANGE = ARTIST_POINT_LIGHT_SOURCE_RADIUS_UE * ARTIST_POINT_LIGHT_UE_SCALE;
constexpr f32_t ARTIST_POINT_LIGHT_INTENSITY = 10.f;
constexpr f32_t ARTIST_POINT_LIGHT_POSITION_X = 1.25f;
constexpr f32_t ARTIST_POINT_LIGHT_POSITION_Y = -2.5f;
constexpr f32_t ARTIST_POINT_LIGHT_POSITION_Z = 3.75f;

// 호출 위치 · wmain
// Candidate의 값을 출력 참조 OutRepositoryRoot로 옮긴다.
// 이 단계에서 Error의 기존 원소를 비운다.
static bool_t Resolve_RepositoryRoot(
	const int iArgumentCount, wchar_t* pArguments[], filesystem::path& OutRepositoryRoot)
{
	// 판단 1. 명시한 저장소 루트가 있으면 테스트 위치와 관계없이 그 경로의 조명 문서를 읽는다. 기본 출력 배치는 인자가 없을 때만 해석한다.
	if (2 == iArgumentCount && nullptr != pArguments[1] && L'\0' != pArguments[1][0])
	{
		OutRepositoryRoot = filesystem::path(pArguments[1]);
		return true;
	}
	if (1 != iArgumentCount)
	{
		return false;
	}

	wchar_t ModulePath[32768]{};
	const DWORD iModulePathLength = GetModuleFileNameW(nullptr, ModulePath, static_cast<DWORD>(std::size(ModulePath)));
	if (0u == iModulePathLength || iModulePathLength >= std::size(ModulePath))
	{
		return false;
	}

	filesystem::path Candidate = filesystem::path(ModulePath).parent_path();
	for (uint32_t iDepth = 0u; iDepth < 4u; ++iDepth)
	{
		Candidate = Candidate.parent_path();
	}

	error_code Error;
	Candidate = filesystem::weakly_canonical(Candidate, Error);
	if (Error || Candidate.empty())
	{
		return false;
	}

	const filesystem::path MapLightsPath =
		Candidate / L"Data" / L"Maps" / L"Authoring" / L"LV_LUT_HEARTRB_ED" / L"LV_LUT_HEARTRB_ED.maplights.json";
	const filesystem::path DeferredShaderPath =
		Candidate / L"Engine" / L"Bin" / L"ShaderFiles" / L"Shader_Deferred.hlsl";
	if (!filesystem::is_regular_file(MapLightsPath, Error) || Error)
	{
		return false;
	}
	Error.clear();
	if (!filesystem::is_regular_file(DeferredShaderPath, Error) || Error)
	{
		return false;
	}

	OutRepositoryRoot = std::move(Candidate);
	return true;
}

// 대표 호출 위치 · wmain (반환값을 UnbakedPoint에 저장)
// 호출자에게 돌려주는 결과는 Desc이다.
static LIGHT_DESC Make_ValidPointLight()
{
	LIGHT_DESC Desc{};
	Desc.eType = LIGHT::POINT;
	Desc.vPosition = float4_t(1.f, 2.f, 3.f, 1.f);
	Desc.fRange = 10.f;
	Desc.vDiffuse = float4_t(1.f, 0.5f, 0.25f, 1.f);
	Desc.vAmbient = float4_t(0.1f, 0.1f, 0.1f, 1.f);
	Desc.vSpecular = float4_t(1.f, 1.f, 1.f, 1.f);
	return Desc;
}

// 호출 위치 · wmain (반환값을 EvaluatedTwo에 저장)
// 호출자에게 돌려주는 결과는 Evaluated이다.
static EFFECT_EVALUATED_LIGHT Make_ArtistEvaluatedPointLight(const float fFalloffExponent)
{
	EFFECT_EVALUATED_LIGHT Evaluated{};
	Evaluated.vWorldPosition = {
		ARTIST_POINT_LIGHT_POSITION_X,
		ARTIST_POINT_LIGHT_POSITION_Y,
		ARTIST_POINT_LIGHT_POSITION_Z};
	Evaluated.fRange = ARTIST_POINT_LIGHT_RANGE;
	Evaluated.fIntensity = ARTIST_POINT_LIGHT_INTENSITY;
	Evaluated.vColor = {1.f, 1.f, 1.f, 0.f};
	Evaluated.vAmbient = {0.f, 0.f, 0.f, 0.f};
	Evaluated.fFalloffExponent = fFalloffExponent;
	Evaluated.fNormalizedLife = 0.25f;
	return Evaluated;
}

// 대표 호출 위치 · wmain (반환값을 Spot에 저장)
// 호출자에게 돌려주는 결과는 Desc이다.
static LIGHT_DESC Make_ValidSpotLight()
{
	LIGHT_DESC Desc = Make_ValidPointLight();
	Desc.eType = LIGHT::SPOT;
	Desc.vDirection = float4_t(0.f, -1.f, 0.f, 0.f);
	Desc.fSpotInnerCos = 0.95f;
	Desc.fSpotOuterCos = 0.85f;
	return Desc;
}

// 대표 호출 위치 · wmain (Left에 FirstTowerLight.position.x 전달)
// 호출자에게 돌려주는 결과는 std::bit_cast<std::uint32_t>(Left) == std::bit_cast<std::uint32_t>(Right)이다.
static bool_t SameBits(const float Left, const float Right)
{
	return std::bit_cast<uint32_t>(Left) == std::bit_cast<uint32_t>(Right);
}

// 호출 위치 · wmain
// Desc의 조명 종류와 위치 등 수치가 아티스트 입력 표본과 비트 단위로 일치하는지 검사한다.
static bool_t MatchesArtistPointLightDesc(const LIGHT_DESC& Desc, const f32_t fExpectedFalloffExponent)
{
	return LIGHT::POINT == Desc.eType && SameBits(Desc.vPosition.x, ARTIST_POINT_LIGHT_POSITION_X) &&
		   SameBits(Desc.vPosition.y, ARTIST_POINT_LIGHT_POSITION_Y) &&
		   SameBits(Desc.vPosition.z, ARTIST_POINT_LIGHT_POSITION_Z) && SameBits(Desc.vPosition.w, 1.f) &&
		   SameBits(Desc.fRange, 2.f) && SameBits(Desc.fFalloffExponent, fExpectedFalloffExponent) &&
		   SameBits(Desc.vDiffuse.x, 10.f) && SameBits(Desc.vDiffuse.y, 10.f) && SameBits(Desc.vDiffuse.z, 10.f) &&
		   SameBits(Desc.vDiffuse.w, 0.f) && SameBits(Desc.vAmbient.x, 0.f) && SameBits(Desc.vAmbient.y, 0.f) &&
		   SameBits(Desc.vAmbient.z, 0.f) && SameBits(Desc.vAmbient.w, 0.f) && SameBits(Desc.vSpecular.x, 0.f) &&
		   SameBits(Desc.vSpecular.y, 0.f) && SameBits(Desc.vSpecular.z, 0.f) && SameBits(Desc.vSpecular.w, 0.f);
}

// 호출 위치 · wmain
// 출력에 식별 가능한 값을 미리 넣고 실패 경로가 이를 덮어쓰는지 확인한다.
static bool_t PreservesOutputOnFailure(const EFFECT_EVALUATED_LIGHT& Invalid)
{
	LIGHT_DESC Output = Make_ValidPointLight();
	Output.fRange = 123.f;
	Output.fFalloffExponent = 3.f;
	const LIGHT_DESC Before = Output;
	return !Try_BuildEffectPointLightDesc(Invalid, Output) && 0 == std::memcmp(&Before, &Output, sizeof Output);
}

// 호출 위치 · Render_WithDeferredShader
// 렌더 대상에 기록된 픽셀을 읽어 베이크되지 않은 수광면의 조명 결과를 검증한다.
static bool_t CheckUnbakedReceiverPixels(
	const ComPtr<ID3D11Device>& device,
	const ComPtr<ID3D11DeviceContext>& context,
	const shared_ptr<CShader>& shader,
	const shared_ptr<CVIBuffer_Rect>& buffer)
{
	D3D11_TEXTURE2D_DESC desc{};
	desc.Width = desc.Height = desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1u;
	desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_RENDER_TARGET;
	ComPtr<ID3D11Texture2D> result[2], staging;
	ComPtr<ID3D11RenderTargetView> targets[2];
	// 판단 1. 두 렌더 대상을 함께 마련해 베이크하지 않은 표면의 조명 결과를 읽는다. 각각의 뷰는 해당 텍스처 생성에 성공한 경우에만 만든다.
	for (unsigned i = 0; i < 2; ++i)
	{
		const HRESULT th = device->CreateTexture2D(&desc, nullptr, result[i].GetAddressOf());
		const HRESULT rh =
			SUCCEEDED(th) ? device->CreateRenderTargetView(result[i].Get(), nullptr, targets[i].GetAddressOf()) : th;
		if (FAILED(rh))
		{
			cerr << "light texture/RT failure=" << hex << th << "/" << rh
				 << " removed=" << device->GetDeviceRemovedReason() << "\n";
			return false;
		}
	}
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	if (FAILED(device->CreateTexture2D(&desc, nullptr, staging.GetAddressOf())))
	{
		cerr << "light GPU check failed line " << __LINE__ << "\n";
		return false;
	}
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	desc.CPUAccessFlags = 0;
	const auto texture = [&](const char* name, const float4_t& value) -> bool
	{
		ComPtr<ID3D11Texture2D> tex;
		ComPtr<ID3D11ShaderResourceView> srv;
		D3D11_SUBRESOURCE_DATA input{&value, sizeof(value), 0u};
		return SUCCEEDED(device->CreateTexture2D(&desc, &input, tex.GetAddressOf())) &&
			   SUCCEEDED(device->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf())) &&
			   SUCCEEDED(shader->Bind_Texture(name, srv));
	};
	float4x4_t identity, fullScreen;
	XMStoreFloat4x4(&identity, XMMatrixIdentity());
	XMStoreFloat4x4(&fullScreen, XMMatrixScaling(2.f, 2.f, 1.f));
	if (FAILED(shader->Bind_Matrix("g_WorldMatrix", &fullScreen)))
	{
		cerr << "light GPU check failed line " << __LINE__ << "\n";
		return false;
	}
	for (const char* name : {"g_ViewMatrix", "g_ProjMatrix", "g_ViewMatrixInverse", "g_ProjMatrixInverse"})
	{
		if (FAILED(shader->Bind_Matrix(name, &identity)))
		{
			cerr << "light GPU check failed line " << __LINE__ << "\n";
			return false;
		}
	}
	const float4_t camera(0.f, 0.f, -10.f, 1.f);
	const uint32_t zero = 0u;
	if (FAILED(shader->Bind_RawValue("g_vCamPosition", &camera, sizeof(camera))) ||
		FAILED(shader->Bind_RawValue("g_SourceCharacterRow", &zero, sizeof(zero))) ||
		!texture("g_NormalTexture", {.5f, .5f, 0.f, 0.f}) ||
		!texture("g_MaterialSpecularTexture", {0.f, 0.f, 0.f, 1.f}) ||
		!texture("g_EmissiveTexture", {0.f, 0.f, 0.f, 0.f}) ||
		!texture("g_CharacterSurfaceTexture", {0.f, 0.f, 0.f, 0.f}))
	{
		cerr << "light GPU check failed line " << __LINE__ << "\n";
		return false;
	}
	ID3D11RenderTargetView* views[] = {targets[0].Get(), targets[1].Get()};
	context->OMSetRenderTargets(2u, views, nullptr);
	const D3D11_VIEWPORT viewport{0.f, 0.f, 1.f, 1.f, 0.f, 1.f};
	context->RSSetViewports(1u, &viewport);
	if (FAILED(buffer->Bind_Resources()))
	{
		return false;
	}
	LIGHT_DESC light = Make_ValidPointLight();
	light.vPosition = {0.f, 0.f, -1.f, 1.f};
	light.vDiffuse = {1.f, 1.f, 1.f, 1.f};
	light.vAmbient = {0.f, 0.f, 0.f, 0.f};
	const float clear[4]{};
	unsigned cases = 0;
	for (const auto receiver : {LIGHT_RECEIVER::ALL, LIGHT_RECEIVER::SOURCE_CHARACTER, LIGHT_RECEIVER::UNBAKED})
	{
		for (const bool baked : {false, true})
		{
			light.eReceiver = receiver;
			if (!texture("g_DepthTexture", {.5f, .001f, 50.f, 8.f}) ||
				!texture("g_GeometricNormalTexture", {0.f, 0.f, 0.f, std::bit_cast<float>(baked ? 0x00400000u : 0u)}))
			{
				cerr << "light GPU check failed line " << __LINE__ << "\n";
				return false;
			}
			context->ClearRenderTargetView(views[0], clear);
			context->ClearRenderTargetView(views[1], clear);
			if (FAILED(CLight::Render_Desc(light, shader, buffer)))
			{
				cerr << "light GPU check failed line " << __LINE__ << "\n";
				return false;
			}
			context->CopyResource(staging.Get(), result[0].Get());
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (FAILED(context->Map(staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)))
			{
				ComPtr<ID3D11InfoQueue> queue;
				device.As(&queue);
				if (queue)
				{
					for (UINT64 m = 0; m < queue->GetNumStoredMessages(); ++m)
					{
						SIZE_T bytes = 0;
						queue->GetMessage(m, nullptr, &bytes);
						vector<unsigned char> storage(bytes);
						auto* message = reinterpret_cast<D3D11_MESSAGE*>(storage.data());
						queue->GetMessage(m, message, &bytes);
						cerr << message->pDescription << "\n";
					}
				}
				cerr << "readback failed removed=" << hex << device->GetDeviceRemovedReason() << "\n";
				return false;
			}
			const float actual = static_cast<const float*>(mapped.pData)[0];
			context->Unmap(staging.Get(), 0u);
			const bool expected = receiver == LIGHT_RECEIVER::ALL || (receiver == LIGHT_RECEIVER::UNBAKED && !baked);
			if (!std::isfinite(actual) || (expected ? actual <= .1f : abs(actual) > .000001f))
			{
				cerr << "receiver pixel mismatch: " << unsigned(receiver) << "/" << baked << "=" << actual << "\n";
				{
					cerr << "light GPU check failed line " << __LINE__ << "\n";
					return false;
				}
			}
			++cases;
		}
	}
	cout << "Deferred receiver WARP pixels: " << cases << " passed\n";

	// Real deferred passes must recover RGB floor highlights even though map
	// lights intentionally leave the legacy specular channel at zero.
	// Markers 0/2 retain the scalar normal-alpha mask, including when RT5
	// contains stale RGB left by a previously drawn recovered floor.
	if (!texture("g_NormalTexture", {.5f, .5f, 0.f, .25f}) ||
		!texture("g_MaterialSpecularTexture", {.2f, .3f, .5f, 0.f}) ||
		!texture("g_GeometricNormalTexture", {0.f, 0.f, 0.f, 0.f}))
	{
		return false;
	}
	auto manager = CLight_Manager::Create();
	auto& presentation = CPresentation_Manager::Get();
	const auto savedTransientLights = presentation.Get_TransientLights();
	presentation.Clear_TransientLights();
	unsigned specularCases = 0u, specularFailures = 0u;
	for (const float power : {30.f, 100.f})
	{
		for (const float viewDegrees : {0.f, 20.f, 40.f})
		{
			for (const bool batched : {false, true})
			{
				for (const LIGHT type : {LIGHT::DIRECTIONAL, LIGHT::POINT, LIGHT::SPOT})
				{
					for (const float marker : {0.f, 1.f, 2.f})
					{
						for (const bool legacySpecular : {false, true})
						{
							light.eType = type;
							light.eReceiver = LIGHT_RECEIVER::ALL;
							light.vDirection = {0.f, 0.f, 1.f, 0.f};
							light.vDiffuse = {.8f, .4f, .2f, 1.f};
							light.vSpecular =
								legacySpecular ? float4_t(.6f, .2f, .8f, 0.f) : float4_t(0.f, 0.f, 0.f, 0.f);
							light.fSpotInnerCos = .95f;
							light.fSpotOuterCos = .85f;
							const float angle = XMConvertToRadians(viewDegrees);
							const float4_t floorCamera(10.f * std::sin(angle), 0.f, .5f - 10.f * std::cos(angle), 1.f);
							if (FAILED(shader->Bind_RawValue("g_vCamPosition", &floorCamera, sizeof(floorCamera))) ||
								!texture("g_DepthTexture", {.5f, .001f, power, marker}))
							{
								return false;
							}
							context->ClearRenderTargetView(views[0], clear);
							context->ClearRenderTargetView(views[1], clear);
							const HRESULT rendered = batched ? (FAILED(manager->Replace_SceneLights({light}))
																	? E_FAIL
																	: manager->Render_Lights(shader, buffer, false))
															 : CLight::Render_Desc(light, shader, buffer);
							if (FAILED(rendered))
							{
								return false;
							}
							// Native floor DXBC uses abs(N.H)^power: with N/L on -Z,
							// H moves by half the camera angle. Legacy pixels retain
							// their reflection-vector Phong lobe at the full angle.
							// Point distance 1.5 / range 10 gives attenuation .85.
							const float lobe = std::pow(std::cos(angle * (marker == 1.f ? .5f : 1.f)), power);
							const float attenuation = type == LIGHT::DIRECTIONAL ? 1.f : .85f;
							const float expectedSpecular[3] = {
								(marker == 1.f ? .16f : (legacySpecular ? .15f : 0.f)) * attenuation * lobe,
								(marker == 1.f ? .12f : (legacySpecular ? .05f : 0.f)) * attenuation * lobe,
								(marker == 1.f ? .10f : (legacySpecular ? .20f : 0.f)) * attenuation * lobe};
							const float expectedShade[3] = {.8f * attenuation, .4f * attenuation, .2f * attenuation};
							for (unsigned target = 0u; target < 2u; ++target)
							{
								context->CopyResource(staging.Get(), result[target].Get());
								D3D11_MAPPED_SUBRESOURCE mapped{};
								if (FAILED(context->Map(staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)))
								{
									return false;
								}
								float actual[3]{};
								std::memcpy(actual, mapped.pData, sizeof(actual));
								context->Unmap(staging.Get(), 0u);
								const float* expected = target == 0u ? expectedShade : expectedSpecular;
								for (unsigned channel = 0u; channel < 3u; ++channel)
								{
									if (!std::isfinite(actual[channel]) ||
										std::abs(actual[channel] - expected[channel]) > .00002f)
									{
										cerr << "floor light RGB mismatch: batch=" << batched
											 << " type=" << unsigned(type) << " marker=" << marker
											 << " legacySpecular=" << legacySpecular << " power=" << power
											 << " viewDegrees=" << viewDegrees << " target=" << target
											 << " channel=" << channel << " actual=" << actual[channel]
											 << " expected=" << expected[channel] << "\n";
										++specularFailures;
									}
								}
							}
							++specularCases;
						}
					}
				}
			}
		}
	}
	for (const auto& saved : savedTransientLights)
	{
		if (FAILED(presentation.Add_TransientLight(saved)))
		{
			return false;
		}
	}
	cout << "Deferred floor RGB WARP pixels: " << specularCases << " cases, " << specularFailures
		 << " channel failures\n";
	// Exercise the product combine pass: true emission is independent of
	// AO, static RNM is not shadowed twice, and a nearer moving caster can
	// modulate baked light without changing legacy/character pixels.
	const auto scalar = [&](const char* name, const auto value)
	{
		return SUCCEEDED(shader->Bind_RawValue(name, &value, sizeof(value)));
	};
	const float2_t texel(0.f, 0.f);
	// 판단 2. 조명의 뷰·투영 행렬을 먼저 바인딩한 뒤 안개·깊이/노멀 바이어스·텍셀·동적 그림자 세기를 고정한다.
	//   이어서 diffuse·shade·specular·emissive·SSAO·기하 법선·깊이 표본을 모두 연결해야 같은 입력으로 픽셀을 비교할 수 있다. 실패하면 뒤 바인딩은 생략하며 장치에는 앞서 설정한 값이 남을 수 있다.
	if (FAILED(shader->Bind_Matrix("g_LightViewMatrix", &identity)) ||
		FAILED(shader->Bind_Matrix("g_LightProjMatrix", &identity)) || !scalar("g_iHeightFogEnabled", 0u) ||
		!scalar("g_fShadowDepthBias", 0.f) || !scalar("g_fShadowNormalBias", 0.f) ||
		!scalar("g_vShadowTexelSize", texel) || !scalar("g_fDynamicBakedShadowStrength", .75f) ||
		!texture("g_DiffuseTexture", {.2f, .2f, .2f, 1.f}) || !texture("g_ShadeTexture", {.3f, .3f, .3f, 0.f}) ||
		!texture("g_SpecularTexture", {.1f, .1f, .1f, 0.f}) || !texture("g_EmissiveTexture", {.5f, .5f, .5f, 0.f}) ||
		!texture("g_SSAOTexture", {.4f, .4f, .4f, 1.f}) || !texture("g_GeometricNormalTexture", {0.f, 0.f, .5f, 0.f}) ||
		!texture("g_LightDepthTexture", {.25f, 0.f, 0.f, 0.f}))
	{
		return false;
	}
	unsigned combineCases = 0u;
	for (float marker : {0.f, 3.f, 5.f})
	{
		for (bool ao : {false, true})
		{
			for (bool cache : {false, true})
			{
				for (bool moving : {false, true})
				{
					for (float indirect : {0.f, 2.f})
					{
						if (!texture("g_DepthTexture", {.5f, .001f, 0.f, marker}) ||
							!texture("g_CharacterGeometryTexture", {indirect, indirect, indirect, 0.f}) ||
							!texture("g_StaticLightDepthTexture", {moving ? .75f : .25f, 0.f, 0.f, 0.f}) ||
							!scalar("g_iSSAOEnabled", ao ? 1u : 0u) ||
							!scalar("g_iDynamicBakedShadowEnabled", cache ? 1u : 0u))
						{
							return false;
						}
						context->ClearRenderTargetView(views[0], clear);
						if (FAILED(shader->Begin(ETOUI(DEFERRED::COMBINED))) || FAILED(buffer->Render()))
						{
							return false;
						}
						context->CopyResource(staging.Get(), result[0].Get());
						D3D11_MAPPED_SUBRESOURCE mapped{};
						if (FAILED(context->Map(staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)))
						{
							return false;
						}
						const float actual = static_cast<const float*>(mapped.pData)[0];
						context->Unmap(staging.Get(), 0u);
						const float expected =
							.66f + (marker == 3.f ? indirect * (ao ? .4f : 1.f) * (cache && moving ? .25f : 1.f) : 0.f);
						if (!std::isfinite(actual) || std::abs(actual - expected) > .00002f)
						{
							cerr << "PBR combine mismatch " << marker << '/' << ao << '/' << cache << '/' << moving
								 << '/' << indirect << ": " << actual << " expected " << expected << '\n';
							return false;
						}
						++combineCases;
					}
				}
			}
		}
	}
	cout << "PBR baked AO/dynamic shadow/emission WARP: " << combineCases << " cases passed\n";
	return specularFailures == 0u;
}

// 호출 위치 · wmain
// 격리된 D3D11 장치에서 지연 조명 셰이더를 그려 실제 픽셀 값으로 감쇠 경로를 검사한다.
static bool_t Render_WithDeferredShader(
	const filesystem::path& RepoRoot, const LIGHT_DESC& Reconstructed, const LIGHT_DESC& Legacy)
{
	ComPtr<ID3D11Device> Device;
	ComPtr<ID3D11DeviceContext> Context;
	D3D_FEATURE_LEVEL FeatureLevel{};
	constexpr D3D_FEATURE_LEVEL Requested[] = {D3D_FEATURE_LEVEL_11_0};
	// 판단 1. 제품 조명 셰이더가 실제 픽셀을 쓸 수 있는 WARP 장치가 필요하다. 장치 초기화에 실패한 경우 감쇠 수치 비교를 통과로 취급하지 않는다.
	if (FAILED(D3D11CreateDevice(
			nullptr,
			D3D_DRIVER_TYPE_WARP,
			nullptr,
			0u,
			Requested,
			1u,
			D3D11_SDK_VERSION,
			Device.GetAddressOf(),
			&FeatureLevel,
			Context.GetAddressOf())) ||
		D3D_FEATURE_LEVEL_11_0 != FeatureLevel)
	{
		{
			cerr << "light GPU check failed line " << __LINE__ << "\n";
			return false;
		}
	}

	const filesystem::path ShaderPath = RepoRoot / L"Engine" / L"Bin" / L"ShaderFiles" / L"Shader_Deferred.hlsl";
	auto ShaderPrototype = CShader::Create(Device, Context, ShaderPath.c_str(), VTXTEX::Elements, VTXTEX::iNumElements);
	auto BufferPrototype = CVIBuffer_Rect::Create(Device, Context);
	if (nullptr == ShaderPrototype || nullptr == BufferPrototype)
	{
		cerr << "light GPU check failed line " << __LINE__ << "\n";
		return false;
	}

	shared_ptr<CShader> Shader(std::move(ShaderPrototype));
	shared_ptr<CVIBuffer_Rect> Buffer(std::move(BufferPrototype));
	const bool_t bRendered = CheckUnbakedReceiverPixels(Device, Context, Shader, Buffer) &&
							 SUCCEEDED(CLight::Render_Desc(Reconstructed, Shader, Buffer, true)) &&
							 SUCCEEDED(CLight::Render_Desc(Legacy, Shader, Buffer)) &&
							 SUCCEEDED(CLight::Render_Desc(Make_ValidSpotLight(), Shader, Buffer, true));
	Context->ClearState();
	return bRendered;
}

// 호출 위치 · wmain
// Message를 표준 오류에 출력하고 프로세스 실패 코드 1을 반환한다.
static int Fail(const char* Message)
{
	cerr << "PointLightFalloffContractHarness FAIL: " << Message << '\n';
	return 1;
}

// 호출 위치 · wmain
// 테스트 파일을 바이너리 모드로 열어 내용을 그대로 읽는다. 호출자가 저장 전후의 텍스트를 비교할 때 사용한다.
static bool_t ReadText(const filesystem::path& Path, string& OutText)
{
	ifstream Input(Path, ios::binary);
	if (!Input.is_open())
	{
		return false;
	}
	OutText.assign(istreambuf_iterator<char>(Input), istreambuf_iterator<char>());
	return Input.good() || Input.eof();
}

// 호출 위치 · wmain
// 호출자가 만든 시험용 텍스트를 지정한 경로에 쓰고 파일 기록 성공 여부를 반환한다.
static bool_t WriteText(const filesystem::path& Path, const string& Text)
{
	ofstream Output(Path, ios::binary | ios::trunc);
	if (!Output.is_open())
	{
		return false;
	}
	Output.write(Text.data(), static_cast<streamsize>(Text.size()));
	return Output.good();
}
NS_END
using namespace PointLightFalloffHarnessDetail;

// CRT가 시작하는 이 하네스의 진입점이다. 검사 결과를 호출한 프로세스에 종료 코드로 돌려준다.
int wmain(const int iArgumentCount, wchar_t* pArguments[])
{
	filesystem::path RepoRoot;
	if (!Resolve_RepositoryRoot(iArgumentCount, pArguments, RepoRoot))
	{
		return Fail("expected one repository root argument or the canonical harness output layout");
	}
	const filesystem::path MapLightsPath =
		RepoRoot / L"Data" / L"Maps" / L"Authoring" / L"LV_LUT_HEARTRB_ED" / L"LV_LUT_HEARTRB_ED.maplights.json";
	CMapLightDocument MapLights;
	string MapLightStatus;
	// 판단 1. 저작한 발탄 맵 조명과 출처를 먼저 확인한다. 다른 맵이나 기본 조명을 셰이더에 넣어 감쇠 검증을 통과시키지 않는다.
	if (!MapLights.Load(MapLightsPath, "LV_LUT_HEARTRB_ED", MapLightStatus) ||
		MapLights.Get_Provenance() != "SOURCE_INSTANCE_EXACT_FALLOFF_INFERRED" || 22u != MapLights.Get_Lights().size())
	{
		return Fail("Valtan project-authored map light document did not load");
	}
	const MAP_POINT_LIGHT_RECORD& FirstTowerLight = MapLights.Get_Lights().front();
	if (FirstTowerLight.lightId != "light.valtan.tower.pointlight_102_lc" ||
		!SameBits(FirstTowerLight.position.x, 203.460606f) || !SameBits(FirstTowerLight.position.y, 24.734033f) ||
		!SameBits(FirstTowerLight.position.z, -127.571465f) || !SameBits(FirstTowerLight.radiusMeters, 9.f) ||
		!SameBits(FirstTowerLight.falloffExponent, 2.f) || !SameBits(FirstTowerLight.brightness, 6.f))
	{
		return Fail("Valtan tower light tuple changed during strict load");
	}
	const MAP_POINT_LIGHT_RECORD* pLowerTowerLight = nullptr;
	for (const MAP_POINT_LIGHT_RECORD& Light : MapLights.Get_Lights())
	{
		if (Light.sourceObjectId == "SL04:export:780:pointlight_98_lc")
		{
			pLowerTowerLight = &Light;
			break;
		}
	}
	// 판단 2. 하층 탑 조명을 실제로 찾아야 ID와 원본 레벨을 읽을 수 있다. 그다음 XYZ 위치를 부동소수 비트 단위로 대조한다.
	//   반경 20.48m·감쇠 지수 2·밝기 3까지 같은 비트여야 strict load를 통과한다. 첫 불일치에서 원본 조명 묶음이 달라졌다는 진단을 반환한다.
	if (nullptr == pLowerTowerLight || pLowerTowerLight->lightId != "light.valtan.tower.pointlight_98_lc" ||
		pLowerTowerLight->sourceLevel != "LV_LUT_HEARTRB_ED_SL04" ||
		!SameBits(pLowerTowerLight->position.x, 187.936191f) || !SameBits(pLowerTowerLight->position.y, -35.772830f) ||
		!SameBits(pLowerTowerLight->position.z, -122.317480f) || !SameBits(pLowerTowerLight->radiusMeters, 20.48f) ||
		!SameBits(pLowerTowerLight->falloffExponent, 2.f) || !SameBits(pLowerTowerLight->brightness, 3.f))
	{
		return Fail("Valtan lower tower light tuple changed during strict load");
	}

	string MapLightText;
	if (!ReadText(MapLightsPath, MapLightText))
	{
		return Fail("could not read Valtan map light fixture");
	}
	const filesystem::path InvalidMapLightsPath =
		filesystem::temp_directory_path() /
		(L"lostark-point-light-invalid-" + to_wstring(GetCurrentProcessId()) + L".maplights.json");
	string InvalidMapLightText = MapLightText;
	const string VersionNeedle = "\"formatVersion\": 1";
	const size_t VersionOffset = InvalidMapLightText.find(VersionNeedle);
	if (string::npos == VersionOffset)
	{
		return Fail("map light version fixture anchor is missing");
	}
	InvalidMapLightText.replace(VersionOffset, VersionNeedle.size(), "\"formatVersion\": 2");
	if (!WriteText(InvalidMapLightsPath, InvalidMapLightText) ||
		MapLights.Load(InvalidMapLightsPath, "LV_LUT_HEARTRB_ED", MapLightStatus) ||
		22u != MapLights.Get_Lights().size() || MapLights.Get_AreaId() != "LV_LUT_HEARTRB_ED")
	{
		filesystem::remove(InvalidMapLightsPath);
		return Fail("invalid map light version changed committed document");
	}
	InvalidMapLightText = MapLightText;
	const string DuplicateNeedle = "light.valtan.tower.pointlight_104_lc";
	const size_t DuplicateOffset = InvalidMapLightText.find(DuplicateNeedle);
	if (string::npos == DuplicateOffset)
	{
		return Fail("map light duplicate fixture anchor is missing");
	}
	InvalidMapLightText.replace(DuplicateOffset, DuplicateNeedle.size(), "light.valtan.tower.pointlight_102_lc");
	if (!WriteText(InvalidMapLightsPath, InvalidMapLightText) ||
		MapLights.Load(InvalidMapLightsPath, "LV_LUT_HEARTRB_ED", MapLightStatus) ||
		22u != MapLights.Get_Lights().size())
	{
		filesystem::remove(InvalidMapLightsPath);
		return Fail("duplicate map light changed committed document");
	}
	filesystem::remove(InvalidMapLightsPath);

	if (!MapLights.Serialize().empty())
	{
		return Fail("imported v1 map lights were serialized as authored v2");
	}
	const string AuthoredMapText = R"json({
  "schema": "lostark.map-light-presentation", "formatVersion": 2,
  "areaId": "LV_LUT_MIDNIGHTC_ED", "provenance": "PROJECT_AUTHORED",
  "nextLightOrdinal": 7, "lights": [{
    "lightId": "light.kouku.gate2.6", "displayName": "Gate 2 spot",
    "kind": "SPOT", "groupId": "gate2", "enabled": false,
    "position": [2.04, 18.56, 316.95], "rotationDegrees": [90, 15, 5],
    "rangeMeters": 12, "falloffExponent": 2, "innerConeDegrees": 8,
    "outerConeDegrees": 24, "color": [1, 0.5, 0.25, 1], "brightness": 6
  }]
})json";
	CMapLightDocument AuthoredMap;
	if (!AuthoredMap.Parse(AuthoredMapText, "LV_LUT_MIDNIGHTC_ED", MapLightStatus) ||
		2u != AuthoredMap.Get_FormatVersion() || 7u != AuthoredMap.Get_NextLightOrdinal() ||
		1u != AuthoredMap.Get_Lights().size())
	{
		return Fail("authored v2 map spot did not parse");
	}
	const auto& AuthoredSpot = AuthoredMap.Get_Lights().front();
	// 판단 3. 쿠크 2관문 스폿의 stable ID·표시 이름·그룹과 꺼진 상태, SPOT 종류를 먼저 확인한다. 위치와 세 축 회전은 저작값의 비트 표현과 대조한다.
	//   반경·안/바깥 원뿔각·녹색 성분·밝기까지 맞아야 v2 파싱이 값을 보존한 것이다. 처음 어긋난 필드에서 뒤 비교를 생략한다.
	if (AuthoredSpot.lightId != "light.kouku.gate2.6" || AuthoredSpot.displayName != "Gate 2 spot" ||
		AuthoredSpot.groupId != "gate2" || AuthoredSpot.enabled || AuthoredSpot.kind != LIGHT::SPOT ||
		!SameBits(AuthoredSpot.position.x, 2.04f) || !SameBits(AuthoredSpot.position.y, 18.56f) ||
		!SameBits(AuthoredSpot.position.z, 316.95f) || !SameBits(AuthoredSpot.rotationDegrees.x, 90.f) ||
		!SameBits(AuthoredSpot.rotationDegrees.y, 15.f) || !SameBits(AuthoredSpot.rotationDegrees.z, 5.f) ||
		!SameBits(AuthoredSpot.radiusMeters, 12.f) || !SameBits(AuthoredSpot.innerConeDegrees, 8.f) ||
		!SameBits(AuthoredSpot.outerConeDegrees, 24.f) || !SameBits(AuthoredSpot.color.y, 0.5f) ||
		!SameBits(AuthoredSpot.brightness, 6.f))
	{
		return Fail("authored v2 map spot values changed during parse");
	}
	const string AuthoredSaved = AuthoredMap.Serialize();
	CMapLightDocument AuthoredReopened;
	if (AuthoredSaved.empty() || !AuthoredReopened.Parse(AuthoredSaved, "LV_LUT_MIDNIGHTC_ED", MapLightStatus) ||
		AuthoredSaved != AuthoredReopened.Serialize())
	{
		return Fail("authored v2 map light Parse/Serialize/Parse changed values");
	}
	auto InvalidAuthoredSpots = AuthoredMap.Get_Lights();
	InvalidAuthoredSpots.front().innerConeDegrees = 30.f;
	if (AuthoredMap.Replace_Authored(InvalidAuthoredSpots, 8u, MapLightStatus) ||
		AuthoredSaved != AuthoredMap.Serialize() || 7u != AuthoredMap.Get_NextLightOrdinal())
	{
		return Fail("invalid authored map cone changed the last good document");
	}
	const string EmptyAuthoredMapText = R"json({
  "schema": "lostark.map-light-presentation", "formatVersion": 2,
  "areaId": "LV_LUT_MIDNIGHTC_ED", "provenance": "PROJECT_AUTHORED",
  "nextLightOrdinal": 8, "lights": []
})json";
	if (!AuthoredMap.Parse(EmptyAuthoredMapText, "LV_LUT_MIDNIGHTC_ED", MapLightStatus) ||
		!AuthoredMap.Get_Lights().empty() || 8u != AuthoredMap.Get_NextLightOrdinal() ||
		!AuthoredReopened.Parse(AuthoredMap.Serialize(), "LV_LUT_MIDNIGHTC_ED", MapLightStatus) ||
		!AuthoredReopened.Get_Lights().empty())
	{
		return Fail("empty authored v2 map lights did not round trip");
	}

	CMapLightDocument KoukuLights;
	const auto KoukuPath = RepoRoot / L"Data/Maps/Authoring/LV_LUT_MIDNIGHTC_ED/LV_LUT_MIDNIGHTC_ED.maplights.json";
	if (!KoukuLights.Load(KoukuPath, "LV_LUT_MIDNIGHTC_ED", MapLightStatus))
	{
		return Fail("Kouku UNBAKED source lights failed admission");
	}
	size_t UnbakedLights = 0;
	for (const auto& Light : KoukuLights.Get_Lights())
	{
		if (Light.receiver == LIGHT_RECEIVER::UNBAKED)
		{
			++UnbakedLights;
		}
	}
	const auto KoukuSaved = KoukuLights.Serialize();
	CMapLightDocument ReopenedKouku;
	if (UnbakedLights != 84u || !ReopenedKouku.Parse(KoukuSaved, "LV_LUT_MIDNIGHTC_ED", MapLightStatus) ||
		ReopenedKouku.Serialize() != KoukuSaved)
	{
		return Fail("Kouku UNBAKED receiver roundtrip changed lights");
	}
	auto InvalidReceiver = KoukuLights.Get_Lights();
	InvalidReceiver.front().receiver = static_cast<LIGHT_RECEIVER>(99u);
	if (KoukuLights.Replace_Authored(InvalidReceiver, KoukuLights.Get_NextLightOrdinal(), MapLightStatus) ||
		KoukuLights.Serialize() != KoukuSaved)
	{
		return Fail("invalid receiver replaced admitted lights");
	}
	auto UnbakedPoint = Make_ValidPointLight();
	UnbakedPoint.eReceiver = LIGHT_RECEIVER::UNBAKED;
	if (!CLight::Create(UnbakedPoint))
	{
		return Fail("UNBAKED light rejected at renderer boundary");
	}

	const LIGHT_DESC DefaultDesc{};
	if (!SameBits(DefaultDesc.fFalloffExponent, 1.f))
	{
		return Fail("LIGHT_DESC default exponent is not bit-exact 1.0f");
	}
	if (!SameBits(DefaultDesc.fSpotInnerCos, 1.f) || !SameBits(DefaultDesc.fSpotOuterCos, 1.f))
	{
		return Fail("LIGHT_DESC cone defaults changed legacy initialization");
	}

	const auto& defaultIndirect = DefaultDesc.vSourceCharacterAmbient;
	if (defaultIndirect.x != 0.f || defaultIndirect.y != 0.f || defaultIndirect.z != 0.f || defaultIndirect.w != 0.f)
	{
		return Fail("legacy lights gained native character indirect energy");
	}
	LIGHT_DESC independentIndirect = Make_ValidPointLight();
	independentIndirect.eType = LIGHT::DIRECTIONAL;
	independentIndirect.vDirection = {0.f, -1.f, 0.f, 0.f};
	independentIndirect.vDiffuse = {0.f, 0.f, 0.f, 1.f};
	independentIndirect.vSourceCharacterAmbient = {.51f, .56f, .59f, 0.f};
	if (!CLight::Is_ValidDesc(independentIndirect))
	{
		return Fail("independent native ambient rejected with zero direct RGB");
	}
	for (float value : {-1.f, 65.f, numeric_limits<float>::quiet_NaN(), numeric_limits<float>::infinity()})
	{
		auto invalid = independentIndirect;
		invalid.vSourceCharacterAmbient.x = value;
		if (CLight::Is_ValidDesc(invalid))
		{
			return Fail("invalid native ambient RGB admitted");
		}
	}
	auto invalidIndirect = independentIndirect;
	invalidIndirect.vSourceCharacterAmbient.w = 1.f;
	if (CLight::Is_ValidDesc(invalidIndirect))
	{
		return Fail("native ambient reserved component admitted");
	}
	invalidIndirect = independentIndirect;
	invalidIndirect.eType = LIGHT::POINT;
	if (CLight::Is_ValidDesc(invalidIndirect))
	{
		return Fail("local light supplied scene-only native ambient");
	}

	const LIGHT_DESC Valid = Make_ValidPointLight();
	auto Light = CLight::Create(Valid);
	if (nullptr == Light)
	{
		return Fail("valid point light did not initialize");
	}

	for (const float InvalidRange :
		 {0.f,
		  -1.f,
		  numeric_limits<float>::quiet_NaN(),
		  numeric_limits<float>::infinity(),
		  -numeric_limits<float>::infinity()})
	{
		LIGHT_DESC Invalid = Valid;
		Invalid.fRange = InvalidRange;
		if (nullptr != CLight::Create(Invalid))
		{
			return Fail("CLight::Create accepted invalid point range");
		}
		if (E_INVALIDARG != Light->Initialize(Invalid))
		{
			return Fail("CLight::Initialize accepted invalid point range");
		}
		if (E_INVALIDARG != CLight::Render_Desc(Invalid, nullptr, nullptr))
		{
			return Fail("CLight::Render_Desc did not reject before shader bind");
		}
	}

	for (const float InvalidValue :
		 {0.f,
		  -1.f,
		  numeric_limits<float>::quiet_NaN(),
		  numeric_limits<float>::infinity(),
		  -numeric_limits<float>::infinity()})
	{
		LIGHT_DESC InvalidExponent = Valid;
		InvalidExponent.fFalloffExponent = InvalidValue;
		if (nullptr != CLight::Create(InvalidExponent) || E_INVALIDARG != Light->Initialize(InvalidExponent) ||
			E_INVALIDARG != CLight::Render_Desc(InvalidExponent, nullptr, nullptr))
		{
			return Fail("final CLight boundary accepted invalid exponent");
		}
	}

	const EFFECT_EVALUATED_LIGHT EvaluatedTwo = Make_ArtistEvaluatedPointLight(2.f);
	// This fixture starts at the consumer boundary. The CPU executor must already
	// have applied EMITTER_TRANSFORM_PLUS_PARTICLE_LOCATION and resolved
	// castCompositeShadow/affectCompositeShadowDirection before producing it.
	LIGHT_DESC MappedTwo{};
	if (!Try_BuildEffectPointLightDesc(EvaluatedTwo, MappedTwo) || !MatchesArtistPointLightDesc(MappedTwo, 2.f))
	{
		return Fail("Artist exact evaluated tuple did not map bit-exact");
	}

	CPresentation_Manager& Presentation = CPresentation_Manager::Get();
	Presentation.Set_TransientLightsEnabled(true);
	Presentation.Clear_TransientLights();
	for (const MAP_POINT_LIGHT_RECORD& Record : MapLights.Get_Lights())
	{
		EFFECT_EVALUATED_LIGHT Evaluated{};
		Evaluated.vWorldPosition = Record.position;
		Evaluated.fRange = Record.radiusMeters;
		Evaluated.fIntensity = Record.brightness;
		Evaluated.vColor = Record.color;
		Evaluated.vAmbient = {0.f, 0.f, 0.f, 0.f};
		Evaluated.fFalloffExponent = Record.falloffExponent;
		LIGHT_DESC Desc{};
		if (!Try_BuildEffectPointLightDesc(Evaluated, Desc) || FAILED(Presentation.Add_TransientLight(Desc)))
		{
			return Fail("Valtan map light did not reach transient presentation");
		}
	}
	if (22u != Presentation.Get_TransientLights().size())
	{
		return Fail("Valtan map light transient count changed");
	}
	Presentation.Clear_TransientLights();
	if (FAILED(Presentation.Add_TransientLight(MappedTwo)) || 1u != Presentation.Get_TransientLights().size() ||
		!MatchesArtistPointLightDesc(Presentation.Get_TransientLights().front(), 2.f))
	{
		return Fail("Presentation Manager changed the Artist exact tuple");
	}
	const LIGHT_DESC StoredTwo = Presentation.Get_TransientLights().front();
	if (nullptr == CLight::Create(StoredTwo))
	{
		return Fail("CLight rejected mapped exponent 2.0");
	}

	const EFFECT_EVALUATED_LIGHT EvaluatedLegacy = Make_ArtistEvaluatedPointLight(1.f);
	LIGHT_DESC MappedLegacy{};
	Presentation.Clear_TransientLights();
	if (!Try_BuildEffectPointLightDesc(EvaluatedLegacy, MappedLegacy) ||
		!MatchesArtistPointLightDesc(MappedLegacy, 1.f) || FAILED(Presentation.Add_TransientLight(MappedLegacy)) ||
		1u != Presentation.Get_TransientLights().size() ||
		!MatchesArtistPointLightDesc(Presentation.Get_TransientLights().front(), 1.f))
	{
		return Fail("legacy exponent 1.0 was not preserved bit-exact");
	}
	const LIGHT_DESC StoredLegacy = Presentation.Get_TransientLights().front();
	if (nullptr == CLight::Create(StoredLegacy))
	{
		return Fail("CLight rejected mapped legacy exponent 1.0");
	}

	if (!Render_WithDeferredShader(RepoRoot, StoredTwo, StoredLegacy))
	{
		return Fail("mapped 2.0/1.0 and spot descriptors did not bind and render");
	}

	for (const float InvalidValue :
		 {0.f,
		  -1.f,
		  numeric_limits<float>::quiet_NaN(),
		  numeric_limits<float>::infinity(),
		  -numeric_limits<float>::infinity()})
	{
		EFFECT_EVALUATED_LIGHT Invalid = EvaluatedTwo;
		Invalid.fFalloffExponent = InvalidValue;
		if (!PreservesOutputOnFailure(Invalid))
		{
			return Fail("invalid evaluated exponent changed staged output");
		}

		Invalid = EvaluatedTwo;
		Invalid.fRange = InvalidValue;
		if (!PreservesOutputOnFailure(Invalid))
		{
			return Fail("invalid evaluated range changed staged output");
		}
	}

	EFFECT_EVALUATED_LIGHT InvalidEvaluated = EvaluatedTwo;
	InvalidEvaluated.vWorldPosition.x = numeric_limits<float>::quiet_NaN();
	if (!PreservesOutputOnFailure(InvalidEvaluated))
	{
		return Fail("nonfinite evaluated position changed staged output");
	}
	InvalidEvaluated = EvaluatedTwo;
	InvalidEvaluated.fIntensity = -1.f;
	if (!PreservesOutputOnFailure(InvalidEvaluated))
	{
		return Fail("negative evaluated intensity changed staged output");
	}
	InvalidEvaluated = EvaluatedTwo;
	InvalidEvaluated.fIntensity = numeric_limits<float>::infinity();
	if (!PreservesOutputOnFailure(InvalidEvaluated))
	{
		return Fail("nonfinite evaluated intensity changed staged output");
	}
	InvalidEvaluated = EvaluatedTwo;
	InvalidEvaluated.vColor.x = numeric_limits<float>::quiet_NaN();
	if (!PreservesOutputOnFailure(InvalidEvaluated))
	{
		return Fail("nonfinite evaluated color changed staged output");
	}
	InvalidEvaluated = EvaluatedTwo;
	InvalidEvaluated.vAmbient.x = numeric_limits<float>::infinity();
	if (!PreservesOutputOnFailure(InvalidEvaluated))
	{
		return Fail("nonfinite evaluated ambient changed staged output");
	}
	InvalidEvaluated = EvaluatedTwo;
	InvalidEvaluated.fIntensity = (numeric_limits<float>::max)();
	InvalidEvaluated.vColor.x = (numeric_limits<float>::max)();
	if (!PreservesOutputOnFailure(InvalidEvaluated))
	{
		return Fail("overflowed evaluated color changed staged output");
	}

	auto LightManager = CLight_Manager::Create();
	if (nullptr == LightManager || FAILED(LightManager->Replace_SceneLights(vector<LIGHT_DESC>{Valid, Valid})) ||
		2u != LightManager->Get_SceneLightCount())
	{
		return Fail("valid scene-light baseline was not staged");
	}

	for (const float InvalidRange : {0.f, -1.f})
	{
		LIGHT_DESC Invalid = Valid;
		Invalid.fRange = InvalidRange;
		if (E_INVALIDARG != LightManager->Replace_SceneLights(vector<LIGHT_DESC>{Invalid}) ||
			2u != LightManager->Get_SceneLightCount())
		{
			return Fail("scene invalid range changed prior state");
		}
	}

	Presentation.Clear_TransientLights();
	if (FAILED(Presentation.Add_TransientLight(Valid)) || 1u != Presentation.Get_TransientLights().size())
	{
		return Fail("valid transient-light baseline was not pushed");
	}

	for (const float InvalidRange : {0.f, -1.f})
	{
		LIGHT_DESC Invalid = Valid;
		Invalid.fRange = InvalidRange;
		if (E_FAIL != Presentation.Add_TransientLight(Invalid) || 1u != Presentation.Get_TransientLights().size() ||
			!SameBits(Presentation.Get_TransientLights().front().fRange, Valid.fRange))
		{
			return Fail("transient invalid range pushed or changed prior state");
		}
	}

	LIGHT_DESC InvalidExponent = Valid;
	InvalidExponent.fFalloffExponent = 0.f;
	if (E_FAIL != Presentation.Add_TransientLight(InvalidExponent) || 1u != Presentation.Get_TransientLights().size())
	{
		return Fail("transient invalid exponent pushed or changed prior state");
	}

	Presentation.Clear_TransientLights();
	const LIGHT_DESC Spot = Make_ValidSpotLight();
	LIGHT_DESC Directional = Spot;
	Directional.eType = LIGHT::DIRECTIONAL;
	Directional.fRange = 0.f;
	const vector<LIGHT_DESC> MixedLights{Valid, Spot, Directional};
	if (FAILED(LightManager->Replace_SceneLights(MixedLights)))
	{
		return Fail("scene light manager rejected mixed point/spot/directional lights");
	}
	for (const LIGHT_DESC& Desc : MixedLights)
	{
		if (nullptr == CLight::Create(Desc) || FAILED(Presentation.Add_TransientLight(Desc)))
		{
			return Fail("valid spot/directional light did not reach render boundary");
		}
	}
	if (3u != Presentation.Get_TransientLights().size() ||
		!SameBits(Presentation.Get_TransientLights()[1u].fSpotInnerCos, Spot.fSpotInnerCos) ||
		!SameBits(Presentation.Get_TransientLights()[1u].fSpotOuterCos, Spot.fSpotOuterCos))
	{
		return Fail("transient spot cone values were changed");
	}

	vector<LIGHT_DESC> InvalidSpots;
	for (const float InvalidValue : {0.f, -1.f, numeric_limits<float>::quiet_NaN(), numeric_limits<float>::infinity()})
	{
		LIGHT_DESC Invalid = Spot;
		Invalid.fRange = InvalidValue;
		InvalidSpots.push_back(Invalid);
		Invalid = Spot;
		Invalid.fSpotOuterCos = InvalidValue;
		InvalidSpots.push_back(Invalid);
		Invalid = Spot;
		Invalid.fSpotInnerCos = InvalidValue;
		InvalidSpots.push_back(Invalid);
	}
	LIGHT_DESC InvalidSpot = Spot;
	InvalidSpot.fSpotInnerCos = 1.0001f;
	InvalidSpots.push_back(InvalidSpot);
	InvalidSpot = Spot;
	InvalidSpot.fSpotOuterCos = 0.98f;
	InvalidSpots.push_back(InvalidSpot);
	for (const LIGHT Type : {LIGHT::SPOT, LIGHT::DIRECTIONAL})
	{
		InvalidSpot = Spot;
		InvalidSpot.eType = Type;
		InvalidSpot.vDirection = float4_t(0.f, 0.f, 0.f, 0.f);
		InvalidSpots.push_back(InvalidSpot);
		InvalidSpot.vDirection.x = numeric_limits<float>::quiet_NaN();
		InvalidSpots.push_back(InvalidSpot);
	}
	InvalidSpot = Spot;
	InvalidSpot.eType = static_cast<LIGHT>(-1);
	InvalidSpots.push_back(InvalidSpot);
	InvalidSpot.eType = LIGHT::END;
	InvalidSpots.push_back(InvalidSpot);
	for (const LIGHT_DESC& Invalid : InvalidSpots)
	{
		if (nullptr != CLight::Create(Invalid) || E_INVALIDARG != CLight::Render_Desc(Invalid, nullptr, nullptr) ||
			E_INVALIDARG != LightManager->Replace_SceneLights({Invalid}) || 3u != LightManager->Get_SceneLightCount() ||
			E_FAIL != Presentation.Add_TransientLight(Invalid) || 3u != Presentation.Get_TransientLights().size())
		{
			return Fail("invalid spot/directional descriptor changed committed lights");
		}
	}
	LIGHT_DESC HardCone = Spot;
	HardCone.fSpotOuterCos = HardCone.fSpotInnerCos;
	if (nullptr == CLight::Create(HardCone) || FAILED(Presentation.Add_TransientLight(HardCone)))
	{
		return Fail("equal inner/outer spot cone was rejected");
	}
	Presentation.Clear_TransientLights();
	cout << "PointLightFalloffContractHarness PASS: artist-exact-tuple-"
			"desc-transient-shader-point-shadow0; legacy1; "
			"invalid-evaluated-rollback; abi/default; "
			"final-boundary; scene-rollback; transient-no-push; "
			"valtan-map-light-strict-load-rollback-twenty-two-submit; "
			"spot-pass16-cone-binding; mixed-scene-transient; invalid-cone-direction-rollback; "
			"map-v2-roundtrip-cone-rollback-empty; map-v1-read-only\n";
	return 0;
}
