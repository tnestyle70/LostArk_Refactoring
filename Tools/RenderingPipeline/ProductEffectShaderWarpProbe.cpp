// Test-CompiledShaderClosure.ps1가 이 번역 단위만 임시 빌드한다. 설치된 제품 셰이더를 WARP에서 그려 픽셀과 실패 경계를 확인한다.
#include "../Build/Tool_Defines.h"
#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include "ProductEffectProbeFiles.h"
#include "Fx11/d3dx11effect.h"
#include "../../Client/Public/Effect_ShaderFamily.h"

using Microsoft::WRL::ComPtr;
using ProductEffectProbe::Is_Within;
using ProductEffectProbe::Json_Escape;
using ProductEffectProbe::Read_Bytes;
using ProductEffectProbe::Resolve_Resource_Root;
using ProductEffectProbe::To_Utf8;
namespace fs = filesystem;

NS_BEGIN(ProductEffectShaderWarpProbeDetail)
constexpr int EXIT_RESOURCE_ROOT = 2;
constexpr int EXIT_RENDER_CONTRACT = 3;

// WARP 그리기 검사가 입력 레이아웃에 공급할 정점 한 개를 보관한다.
struct VERTEX final
{
	float Position[3];
	float Normal[3];
	float Tangent[3];
	float Binormal[3];
	float Texcoord[2];
	float Texcoord1[2];
	unsigned int Color = 0xffffffffu;
};

// 테스트 draw에서 사용할 렌더 대상과 읽기용 자원을 모아 생성·판독 단계에 전달한다.
struct RENDER_TARGETS final
{
	array<ComPtr<ID3D11Texture2D>, 2> Textures;
	array<ComPtr<ID3D11RenderTargetView>, 2> Views;
	ComPtr<ID3D11Texture2D> Readback;
	ComPtr<ID3D11Texture2D> Depth;
	ComPtr<ID3D11DepthStencilView> DepthView;
	UINT Width = 64u;
	UINT Height = 64u;
};

// 렌더 타깃의 픽셀을 읽은 뒤 비교·보고할 통계를 보관한다.
struct TARGET_STATS final
{
	size_t NonZeroPixels = 0u;
	size_t NonFinitePixels = 0u;
};

enum class DRAW_PREPARATION
{
	STANDARD_V1,
	GLASS_V1_VALID,
	GLASS_V1_INVALID_MASK,
	GLASS_V1_INVALID_SCALAR_NAN,
	GLASS_V1_INVALID_ZERO_NORMAL,
	GLASS_V1_INVALID_CAMERA_NAN,
	V2,
};

// 호출 위치 · Draw_Compiled_Effect.
static bool Is_Glass_Preparation(const DRAW_PREPARATION Preparation)
{
	return Preparation == DRAW_PREPARATION::GLASS_V1_VALID || Preparation == DRAW_PREPARATION::GLASS_V1_INVALID_MASK ||
		   Preparation == DRAW_PREPARATION::GLASS_V1_INVALID_SCALAR_NAN ||
		   Preparation == DRAW_PREPARATION::GLASS_V1_INVALID_ZERO_NORMAL ||
		   Preparation == DRAW_PREPARATION::GLASS_V1_INVALID_CAMERA_NAN;
}

// 호출 위치 · wmain.
static bool Create_Targets(ID3D11Device* pDevice, RENDER_TARGETS& OutTargets, string& OutError)
{
	D3D11_TEXTURE2D_DESC ColorDesc{};
	ColorDesc.Width = OutTargets.Width;
	ColorDesc.Height = OutTargets.Height;
	ColorDesc.MipLevels = 1u;
	ColorDesc.ArraySize = 1u;
	ColorDesc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
	ColorDesc.SampleDesc.Count = 1u;
	ColorDesc.Usage = D3D11_USAGE_DEFAULT;
	ColorDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

	for (size_t Index = 0u; Index < OutTargets.Textures.size(); ++Index)
	{
		// 판단 1. 색상 텍스처와 렌더 타깃 뷰가 한 쌍으로 있어야 그 출력을 검사할 수 있다. 필요한 대상 하나라도 빠지면 그리기 전에 멈춘다.
		if (FAILED(pDevice->CreateTexture2D(&ColorDesc, nullptr, OutTargets.Textures[Index].GetAddressOf())) ||
			FAILED(pDevice->CreateRenderTargetView(
				OutTargets.Textures[Index].Get(),
				nullptr,
				OutTargets.Views[Index].GetAddressOf())))
		{
			OutError = "WARP render target creation failed";
			return false;
		}
	}

	D3D11_TEXTURE2D_DESC ReadbackDesc = ColorDesc;
	ReadbackDesc.Usage = D3D11_USAGE_STAGING;
	ReadbackDesc.BindFlags = 0u;
	ReadbackDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

	if (FAILED(pDevice->CreateTexture2D(&ReadbackDesc, nullptr, OutTargets.Readback.GetAddressOf())))
	{
		OutError = "WARP readback target creation failed";
		return false;
	}

	D3D11_TEXTURE2D_DESC DepthDesc{};
	DepthDesc.Width = OutTargets.Width;
	DepthDesc.Height = OutTargets.Height;
	DepthDesc.MipLevels = 1u;
	DepthDesc.ArraySize = 1u;
	DepthDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
	DepthDesc.SampleDesc.Count = 1u;
	DepthDesc.Usage = D3D11_USAGE_DEFAULT;
	DepthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;

	if (FAILED(pDevice->CreateTexture2D(&DepthDesc, nullptr, OutTargets.Depth.GetAddressOf())) ||
		FAILED(pDevice->CreateDepthStencilView(OutTargets.Depth.Get(), nullptr, OutTargets.DepthView.GetAddressOf())))
	{
		OutError = "WARP depth-stencil creation failed";
		return false;
	}

	return true;
}

// 호출 위치 · wmain.
static bool Create_White_Texture(ID3D11Device* pDevice, ComPtr<ID3D11ShaderResourceView>& OutView, string& OutError)
{
	constexpr UINT White = 0xffffffffu;
	D3D11_TEXTURE2D_DESC Desc{};
	Desc.Width = 1u;
	Desc.Height = 1u;
	Desc.MipLevels = 1u;
	Desc.ArraySize = 1u;
	Desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	Desc.SampleDesc.Count = 1u;
	Desc.Usage = D3D11_USAGE_IMMUTABLE;
	Desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	D3D11_SUBRESOURCE_DATA Initial{};
	Initial.pSysMem = &White;
	Initial.SysMemPitch = sizeof(White);
	ComPtr<ID3D11Texture2D> Texture;

	// 판단 1. 흰색 표본을 픽셀 셰이더에서 읽으려면 텍스처와 리소스 뷰가 모두 필요하다. 불완전한 표본으로 셰이더 출력을 판정하지 않는다.
	if (FAILED(pDevice->CreateTexture2D(&Desc, &Initial, Texture.GetAddressOf())) ||
		FAILED(pDevice->CreateShaderResourceView(Texture.Get(), nullptr, OutView.GetAddressOf())))
	{
		OutError = "WARP white fixture creation failed";
		return false;
	}

	return true;
}

// 호출 위치 · wmain.
static bool Create_Deterministic_Glass_Fixture(
	ID3D11Device* pDevice,
	ComPtr<ID3D11ShaderResourceView>& OutView,
	ComPtr<ID3D11SamplerState>& OutSampler,
	string& OutError)
{
	constexpr array<unsigned char, 16> Pixels =
		{224u, 48u, 192u, 255u, 176u, 224u, 96u, 255u, 240u, 112u, 64u, 255u, 160u, 240u, 208u, 255u};
	D3D11_TEXTURE2D_DESC Desc{};
	Desc.Width = 2u;
	Desc.Height = 2u;
	Desc.MipLevels = 1u;
	Desc.ArraySize = 1u;
	Desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	Desc.SampleDesc.Count = 1u;
	Desc.Usage = D3D11_USAGE_IMMUTABLE;
	Desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	D3D11_SUBRESOURCE_DATA Initial{};
	Initial.pSysMem = Pixels.data();
	Initial.SysMemPitch = 2u * 4u;
	ComPtr<ID3D11Texture2D> Texture;

	if (FAILED(pDevice->CreateTexture2D(&Desc, &Initial, Texture.GetAddressOf())) ||
		FAILED(pDevice->CreateShaderResourceView(Texture.Get(), nullptr, OutView.GetAddressOf())))
	{
		OutError = "WARP deterministic glass SRV creation failed";
		return false;
	}

	D3D11_SAMPLER_DESC SamplerDesc{};
	SamplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	SamplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
	SamplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
	SamplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
	SamplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
	SamplerDesc.MaxLOD = D3D11_FLOAT32_MAX;

	// 판단 1. 유리 재질 표본은 지정한 샘플러로 읽을 때 재현 가능하다. 샘플러 생성 실패는 재질 픽셀 불일치와 구분해 보고한다.
	if (FAILED(pDevice->CreateSamplerState(&SamplerDesc, OutSampler.GetAddressOf())))
	{
		OutError = "WARP deterministic glass sampler creation failed";
		return false;
	}

	return true;
}

// 호출 위치 · Prepare_V1, Prepare_Glass_V1. pName에 해당하는 FX11 행렬 변수에 값을 쓴다. 변수가 없거나 기록에 실패하면 OutError에 변수명을 남긴다.
static bool Set_Matrix(ID3DX11Effect* pEffect, const char* pName, const array<float, 16>& Matrix, string& OutError)
{
	ID3DX11EffectMatrixVariable* pVariable = pEffect->GetVariableByName(pName)->AsMatrix();

	// 판단 1. 이름에 대응하는 행렬 변수가 실제 효과에 있고 값을 받아야 좌표 변환을 비교할 수 있다. 실패 시 어느 이름을 바인딩하지 못했는지 남긴다.
	if (!pVariable->IsValid() || FAILED(pVariable->SetMatrix(Matrix.data())))
	{
		OutError = string("effect matrix is unavailable: ") + pName;
		return false;
	}

	return true;
}

// 호출 위치 · Prepare_V1, Prepare_Glass_V1. pName에 해당하는 FX11 실수 4성분 벡터 변수에 값을 쓴다. 변수가 없거나 기록에 실패하면 OutError에 변수명을 남긴다.
static bool Set_Float4(ID3DX11Effect* pEffect, const char* pName, const array<float, 4>& Value, string& OutError)
{
	ID3DX11EffectVectorVariable* pVariable = pEffect->GetVariableByName(pName)->AsVector();

	// 판단 1. 네 부동소수 성분을 이펙트 변수에 함께 전달할 수 있어야 같은 입력으로 그릴 수 있다. 타입이나 값 대입 오류는 그리기 전에 반환한다.
	if (!pVariable->IsValid() || FAILED(pVariable->SetFloatVector(Value.data())))
	{
		OutError = string("effect vector is unavailable: ") + pName;
		return false;
	}

	return true;
}

// 호출 위치 · Prepare_V1, Prepare_Glass_V1. pName에 해당하는 FX11 정수 4성분 벡터 변수에 값을 쓴다. 변수가 없거나 기록에 실패하면 OutError에 변수명을 남긴다.
static bool Set_Int4(ID3DX11Effect* pEffect, const char* pName, const array<int, 4>& Value, string& OutError)
{
	ID3DX11EffectVectorVariable* pVariable = pEffect->GetVariableByName(pName)->AsVector();

	// 판단 1. 이펙트의 정수 벡터 변수가 입력 네 성분을 받아야 플래그 조합을 검사할 수 있다. 바인딩 실패에 변수 이름을 남긴다.
	if (!pVariable->IsValid() || FAILED(pVariable->SetIntVector(Value.data())))
	{
		OutError = string("effect uint vector is unavailable: ") + pName;
		return false;
	}

	return true;
}

// 호출 위치 · Prepare_Glass_V1. pName에 해당하는 FX11 정수 스칼라 변수에 값을 쓴다. 변수가 없거나 기록에 실패하면 OutError에 변수명을 남긴다.
static bool Set_Int(ID3DX11Effect* pEffect, const char* pName, int Value, string& OutError)
{
	ID3DX11EffectScalarVariable* pVariable = pEffect->GetVariableByName(pName)->AsScalar();

	// 판단 1. 이펙트의 정수 선택값이 실제로 설정돼야 원하는 셰이더 경로를 시험할 수 있다. 누락된 변수의 기본값으로 검사를 진행하지 않는다.
	if (!pVariable->IsValid() || FAILED(pVariable->SetInt(Value)))
	{
		OutError = string("effect integer is unavailable: ") + pName;
		return false;
	}

	return true;
}

// 호출 위치 · Prepare_Glass_V1. pName에 해당하는 FX11 실수 스칼라 변수에 값을 쓴다. 변수가 없거나 기록에 실패하면 OutError에 변수명을 남긴다.
static bool Set_Float(ID3DX11Effect* pEffect, const char* pName, float Value, string& OutError)
{
	ID3DX11EffectScalarVariable* pVariable = pEffect->GetVariableByName(pName)->AsScalar();

	// 판단 1. 스칼라 실수 입력을 찾고 설정한 뒤에야 지정한 매개변수로 출력값을 비교한다. 실패하면 해당 변수명을 진단에 포함한다.
	if (!pVariable->IsValid() || FAILED(pVariable->SetFloat(Value)))
	{
		OutError = string("effect float is unavailable: ") + pName;
		return false;
	}

	return true;
}

// 호출 위치 · Prepare_Glass_V1. pName에 해당하는 FX11 실수 벡터 배열 변수에 값을 쓴다. 변수가 없거나 기록에 실패하면 OutError에 변수명을 남긴다.
template <size_t Count>
static bool Set_Float4_Array(
	ID3DX11Effect* pEffect, const char* pName, const array<array<float, 4>, Count>& Value, string& OutError)
{
	ID3DX11EffectVectorVariable* pVariable = pEffect->GetVariableByName(pName)->AsVector();

	// 판단 1. 배열 전체를 첫 원소부터 지정한 개수만큼 올릴 수 있어야 셰이더가 같은 상수 행들을 읽는다. 배열 바인딩 실패는 즉시 반환한다.
	if (!pVariable->IsValid() ||
		FAILED(pVariable->SetFloatVectorArray(Value.front().data(), 0u, static_cast<UINT>(Count))))
	{
		OutError = string("effect vector array is unavailable: ") + pName;
		return false;
	}

	return true;
}

// 호출 위치 · Draw_Compiled_Effect.
static bool Prepare_V1(ID3DX11Effect* pEffect, ID3D11ShaderResourceView* pWhite, string& OutError)
{
	const array<float, 16> Identity = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};

	// 판단 1. 월드·법선·뷰·투영은 항등 행렬, 색 곱/더하기는 흰색/0으로 먼저 바인딩한다. 이 표본에서 변환과 색 보정을 고정하기 위해서다.
	//   V1 헤더·coverage·dissolve·정책과 실수 묶음을 순서대로 설정한다. 첫 실패 뒤의 Set은 호출하지 않고 OutError를 전달한다. 앞에서 성공한 이펙트 변수들은 이미 바뀌었다.
	if (!Set_Matrix(pEffect, "g_WorldMatrix", Identity, OutError) ||
		!Set_Matrix(pEffect, "g_NormalMatrix", Identity, OutError) ||
		!Set_Matrix(pEffect, "g_ViewMatrix", Identity, OutError) ||
		!Set_Matrix(pEffect, "g_ProjMatrix", Identity, OutError) ||
		!Set_Float4(pEffect, "g_ColorMultiply", {1.f, 1.f, 1.f, 1.f}, OutError) ||
		!Set_Float4(pEffect, "g_ColorOffset", {0.f, 0.f, 0.f, 0.f}, OutError) ||
		!Set_Int4(pEffect, "g_StandardColorV1Header", {1, 1, 1, 1}, OutError) ||
		!Set_Int4(pEffect, "g_StandardColorV1BaseCoverage", {0, 5, 0, 4}, OutError) ||
		!Set_Int4(pEffect, "g_StandardColorV1Dissolve", {0, -1, 0, 1}, OutError) ||
		!Set_Int4(pEffect, "g_StandardColorV1Policies", {0, 1, 1, 1}, OutError) ||
		!Set_Float4(pEffect, "g_StandardColorV1Scalars", {0.f, 0.f, 0.f, 0.f}, OutError))
	{
		return false;
	}

	ID3DX11EffectScalarVariable* pEnabled = pEffect->GetVariableByName("g_StandardColorV1Enabled")->AsScalar();
	ID3DX11EffectShaderResourceVariable* pTexture = pEffect->GetVariableByName("g_SourceTexture0")->AsShaderResource();

	// 판단 2. V1 패킷 사용 플래그와 흰 텍스처를 함께 묶어야 V1 경로가 실제로 실행된다. 한쪽만 준비된 결과로 픽셀을 검사하지 않는다.
	if (!pEnabled->IsValid() || FAILED(pEnabled->SetInt(1)) || !pTexture->IsValid() ||
		FAILED(pTexture->SetResource(pWhite)))
	{
		OutError = "V1 packet or texture binding is unavailable";
		return false;
	}

	return true;
}

// 호출 위치 · Draw_Compiled_Effect.
static bool Prepare_Glass_V1(
	ID3DX11Effect* pEffect, ID3D11ShaderResourceView* pGlass, const DRAW_PREPARATION Preparation, string& OutError)
{
	const array<float, 16> Identity = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
	array<float, 16> NormalMatrix = Identity;

	// 판단 1. 잘못된 법선을 시험하는 경우에만 법선 행렬을 0으로 만든다. 정상 행렬을 쓰는 표본과 구분해 유리 셰이더의 대응을 살핀다.
	if (Preparation == DRAW_PREPARATION::GLASS_V1_INVALID_ZERO_NORMAL)
	{
		NormalMatrix.fill(0.f);
	}

	const float QuietNan = (numeric_limits<float>::quiet_NaN)();
	const array<float, 4> CameraPosition = Preparation == DRAW_PREPARATION::GLASS_V1_INVALID_CAMERA_NAN
											   ? array<float, 4>{QuietNan, 0.f, 2.f, 1.f}
											   : array<float, 4>{0.f, 0.f, 2.f, 1.f};
	array<array<float, 4>, 13> ScalarBlocks{};
	ScalarBlocks[0] = {1.2f, 0.12f, 4.f, 1.8f};
	ScalarBlocks[1] = {1.25f, 0.01f, 0.02f, 1.f};

	if (Preparation == DRAW_PREPARATION::GLASS_V1_INVALID_SCALAR_NAN)
	{
		ScalarBlocks[0][0] = QuietNan;
	}

	array<array<float, 4>, 3> Vectors{};
	Vectors[0] = {0.08f, 0.24f, 0.55f, 1.f};
	Vectors[1] = {0.55f, 0.9f, 1.f, 1.f};

	// 판단 2. 월드·법선·뷰·투영과 카메라, 색과 발광을 먼저 설정한다. 표본별 법선/카메라 차이는 유지하고 일반 색 경로를 끈 뒤 V2 유리 연산과 텍스처 lane을 선택한다.
	//   동적·입자 색상 마스크, 수치/벡터 개수와 소비 마스크를 차례로 바인딩한다. 잘못된 마스크 표본에서만 소비 마스크를 바꿔 픽셀 차이를 이 입력에 귀속한다.
	//   마지막 정적·렌더 입력 표와 수치/벡터 블록까지 설정돼야 그릴 수 있다. 실패 지점 뒤 값은 설정되지 않고 앞서 성공한 바인딩은 장치에 남는다.
	if (!Set_Matrix(pEffect, "g_WorldMatrix", Identity, OutError) ||
		!Set_Matrix(pEffect, "g_NormalMatrix", NormalMatrix, OutError) ||
		!Set_Matrix(pEffect, "g_ViewMatrix", Identity, OutError) ||
		!Set_Matrix(pEffect, "g_ProjMatrix", Identity, OutError) ||
		!Set_Float4(pEffect, "g_CameraPosition", CameraPosition, OutError) ||
		!Set_Float4(pEffect, "g_ColorMultiply", {1.f, 1.f, 1.f, 1.f}, OutError) ||
		!Set_Float4(pEffect, "g_ColorOffset", {0.f, 0.f, 0.f, 0.f}, OutError) ||
		!Set_Float(pEffect, "g_EmissiveIntensity", 1.f, OutError) ||
		!Set_Int(pEffect, "g_StandardColorV1Enabled", 0, OutError) ||
		!Set_Int(pEffect, "g_SourceTextureMask", 0x01, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2Enabled", 1, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2Opcode", 1004, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2TextureLaneCount", 1, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2TextureMask", 0x01, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2DynamicConsumedMask", 0, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2DynamicSuppressedMask", 0x0f, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2ParticleColorPolicy", 2, OutError) ||
		!Set_Int(
			pEffect,
			"g_RuntimeMaterialV2ParticleColorConsumedMask",
			Preparation == DRAW_PREPARATION::GLASS_V1_INVALID_MASK ? 0x0f : 0x08,
			OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2ParticleColorSuppressedMask", 0x07, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2ScalarCount", 8, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2VectorCount", 2, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2InputCount", 8, OutError) ||
		!Set_Int4(pEffect, "g_RuntimeMaterialV2InputConsumedMask", {0xff, 0, 0, 0}, OutError) ||
		!Set_Int4(pEffect, "g_RuntimeMaterialV2InputSuppressedMask", {0, 0, 0, 0}, OutError) ||
		!Set_Int4(pEffect, "g_RuntimeMaterialV2VectorComponentConsumedMask", {0x0f, 0x0f, 0, 0}, OutError) ||
		!Set_Int4(pEffect, "g_RuntimeMaterialV2VectorComponentSuppressedMask", {0, 0, 0, 0}, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2StaticInputCount", 0, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2StaticSelectedMask", 0, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2StaticConsumedMask", 0, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2StaticSuppressedMask", 0, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2RenderInputCount", 6, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2RenderConsumedMask", 0x2f, OutError) ||
		!Set_Int(pEffect, "g_RuntimeMaterialV2RenderSuppressedMask", 0x10, OutError) ||
		!Set_Float4_Array(pEffect, "g_RuntimeMaterialV2ScalarBlocks", ScalarBlocks, OutError) ||
		!Set_Float4_Array(pEffect, "g_RuntimeMaterialV2Vectors", Vectors, OutError))
	{
		return false;
	}

	ID3DX11EffectShaderResourceVariable* pTexture = pEffect->GetVariableByName("g_SourceTexture0")->AsShaderResource();

	if (!pTexture->IsValid() || FAILED(pTexture->SetResource(pGlass)))
	{
		OutError = "glass V1 texture binding is unavailable";
		return false;
	}

	return true;
}

// 호출 위치 · Draw_Compiled_Effect.
static bool Prepare_V2(ID3DX11Effect* pEffect, string& OutError)
{
	const array<float, 16> Identity = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};

	return Set_Matrix(pEffect, "g_WorldMatrix", Identity, OutError) &&
		   Set_Matrix(pEffect, "g_ViewMatrix", Identity, OutError) &&
		   Set_Matrix(pEffect, "g_ProjMatrix", Identity, OutError) &&
		   Set_Float4(pEffect, "g_ColorMul", {1.f, 1.f, 1.f, 1.f}, OutError) &&
		   Set_Float4(pEffect, "g_ColorOffset", {0.f, 0.f, 0.f, 0.f}, OutError);
}

// 호출 위치 · Draw_Compiled_Effect.
static bool Count_Lit_Pixels(
	ID3D11DeviceContext* pContext, RENDER_TARGETS& Targets, size_t& OutLitPixels, string& OutError)
{
	pContext->CopyResource(Targets.Readback.Get(), Targets.Textures[0].Get());
	D3D11_MAPPED_SUBRESOURCE Mapped{};

	if (FAILED(pContext->Map(Targets.Readback.Get(), 0u, D3D11_MAP_READ, 0u, &Mapped)))
	{
		OutError = "WARP readback map failed";
		return false;
	}

	OutLitPixels = 0u;

	// 판단 1. GPU가 돌려준 행 간격은 픽셀 너비와 다를 수 있다. 매 행을 RowPitch 기준으로 찾아 실제 출력을 읽는다.
	for (UINT Y = 0u; Y < Targets.Height; ++Y)
	{
		const float* pRow = reinterpret_cast<const float*>(
			static_cast<const unsigned char*>(Mapped.pData) + static_cast<size_t>(Y) * Mapped.RowPitch);

		for (UINT X = 0u; X < Targets.Width; ++X)
		{
			const float* pPixel = pRow + static_cast<size_t>(X) * 4u;

			if (std::isfinite(pPixel[0]) && std::isfinite(pPixel[1]) && std::isfinite(pPixel[2]) &&
				std::isfinite(pPixel[3]) &&
				(pPixel[0] > 0.01f || pPixel[1] > 0.01f || pPixel[2] > 0.01f || pPixel[3] > 0.01f))
			{
				++OutLitPixels;
			}
		}
	}

	pContext->Unmap(Targets.Readback.Get(), 0u);

	if (0u == OutLitPixels)
	{
		OutError = "compiled effect produced zero visible WARP pixels";
		return false;
	}

	return true;
}

// 호출 위치 · Draw_Compiled_Effect.
static bool Inspect_Target(
	ID3D11DeviceContext* pContext,
	RENDER_TARGETS& Targets,
	size_t TargetIndex,
	bool ExpectNonZero,
	TARGET_STATS& OutStats,
	string& OutError)
{
	// 판단 1. 검사 대상 번호가 만든 텍스처 배열에 들어가는지 먼저 확인한다. 잘못된 출력 번호를 유리 재질의 읽기 실패로 혼동하지 않는다.
	if (TargetIndex >= Targets.Textures.size())
	{
		OutError = "WARP target inspection index is invalid";
		return false;
	}

	pContext->CopyResource(Targets.Readback.Get(), Targets.Textures[TargetIndex].Get());
	D3D11_MAPPED_SUBRESOURCE Mapped{};

	if (FAILED(pContext->Map(Targets.Readback.Get(), 0u, D3D11_MAP_READ, 0u, &Mapped)))
	{
		OutError = "WARP glass target readback map failed";
		return false;
	}

	OutStats = {};

	for (UINT Y = 0u; Y < Targets.Height; ++Y)
	{
		const float* pRow = reinterpret_cast<const float*>(
			static_cast<const unsigned char*>(Mapped.pData) + static_cast<size_t>(Y) * Mapped.RowPitch);

		for (UINT X = 0u; X < Targets.Width; ++X)
		{
			const float* pPixel = pRow + static_cast<size_t>(X) * 4u;
			const bool Finite = std::isfinite(pPixel[0]) && std::isfinite(pPixel[1]) && std::isfinite(pPixel[2]) &&
								std::isfinite(pPixel[3]);

			if (!Finite)
			{
				++OutStats.NonFinitePixels;
				continue;
			}

			if (std::abs(pPixel[0]) > 1.0e-6f || abs(pPixel[1]) > 1.0e-6f || abs(pPixel[2]) > 1.0e-6f ||
				abs(pPixel[3]) > 1.0e-6f)
			{
				++OutStats.NonZeroPixels;
			}
		}
	}

	pContext->Unmap(Targets.Readback.Get(), 0u);

	if (0u != OutStats.NonFinitePixels)
	{
		OutError = "glass opcode 1004 produced non-finite WARP pixels";
		return false;
	}

	if (ExpectNonZero && 0u == OutStats.NonZeroPixels)
	{
		OutError = "glass opcode 1004 produced zero WARP pixels";
		return false;
	}

	if (!ExpectNonZero && 0u != OutStats.NonZeroPixels)
	{
		OutError = "glass opcode 1004 invalid fixture did not fail closed on RT" + to_string(TargetIndex) +
				   " (nonzeroPixels=" + to_string(OutStats.NonZeroPixels) + ")";
		return false;
	}

	return true;
}

// 호출 위치 · wmain. 검사 조건 중 ("g_SourceTexture" + std::to_string(i)).c_str()가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool Validate_Family_Programs(
	ID3D11Device* pDevice, const fs::path& ShaderRoot, size_t& OutCount, string& OutError)
{
	using namespace Client;
	static constexpr const char* PassNames[] = {
		"OpaqueBackDepthWrite",
		"AlphaTwoSidedDepthRead",
		"AdditiveTwoSidedDepthRead",
		"AlphaOneSidedDepthRead",
		"AdditiveOneSidedDepthRead",
		"AlphaOneSidedMirroredDepthRead",
		"AdditiveOneSidedMirroredDepthRead",
		"InstancedOpaqueBackDepthWrite",
		"InstancedAlphaTwoSidedDepthRead",
		"InstancedAdditiveTwoSidedDepthRead",
		"InstancedAlphaOneSidedDepthRead",
		"InstancedAdditiveOneSidedDepthRead",
		"InstancedAlphaOneSidedMirroredDepthRead",
		"InstancedAdditiveOneSidedMirroredDepthRead"};
	static constexpr D3D11_INPUT_ELEMENT_DESC MeshElements[] = {
		{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"BINORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 56, D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 64, D3D11_INPUT_PER_VERTEX_DATA, 0}};
	// 메시 인스턴스 입력 슬롯에 전달할 행별 데이터를 구성한다.
	struct NATIVE_MESH_INSTANCE final
	{
		float World[16], NormalMatrix[16], Color[4], Dynamic[4];
		float SubUVCurrent[4], SubUVNext[4], LifeBlend[2];
	};
	static_assert(sizeof(NATIVE_MESH_INSTANCE) == 200u);
	static_assert(offsetof(NATIVE_MESH_INSTANCE, NormalMatrix) == 64u);
	static_assert(offsetof(NATIVE_MESH_INSTANCE, Color) == 128u);
	static_assert(offsetof(NATIVE_MESH_INSTANCE, Dynamic) == 144u);
	static_assert(offsetof(NATIVE_MESH_INSTANCE, SubUVCurrent) == 160u);
	static_assert(offsetof(NATIVE_MESH_INSTANCE, SubUVNext) == 176u);
	static_assert(offsetof(NATIVE_MESH_INSTANCE, LifeBlend) == 192u);
	const auto NativeMeshElements = [&]
	{
		array<D3D11_INPUT_ELEMENT_DESC, std::size(MeshElements) + 13u> Rows{};
		size_t i = 0u;

		for (const auto& Element : MeshElements)
		{
			Rows[i++] = Element;
		}

		for (UINT Row = 0u; Row < 4u; ++Row)
		{
			Rows[i++] =
				{"WORLD", Row, DXGI_FORMAT_R32G32B32A32_FLOAT, 1u, Row * 16u, D3D11_INPUT_PER_INSTANCE_DATA, 1u};
		}

		for (UINT Row = 0u; Row < 4u; ++Row)
		{
			Rows[i++] = {
				"WORLDINVTRANSPOSE",
				Row,
				DXGI_FORMAT_R32G32B32A32_FLOAT,
				1u,
				64u + Row * 16u,
				D3D11_INPUT_PER_INSTANCE_DATA,
				1u};
		}

		Rows[i++] = {"INSTANCE_COLOR", 0u, DXGI_FORMAT_R32G32B32A32_FLOAT, 1u, 128u, D3D11_INPUT_PER_INSTANCE_DATA, 1u};
		Rows[i++] = {"DYNAMIC", 0u, DXGI_FORMAT_R32G32B32A32_FLOAT, 1u, 144u, D3D11_INPUT_PER_INSTANCE_DATA, 1u};
		Rows[i++] = {"UVTRANSFORM", 0u, DXGI_FORMAT_R32G32B32A32_FLOAT, 1u, 160u, D3D11_INPUT_PER_INSTANCE_DATA, 1u};
		Rows[i++] = {"UVTRANSFORM", 1u, DXGI_FORMAT_R32G32B32A32_FLOAT, 1u, 176u, D3D11_INPUT_PER_INSTANCE_DATA, 1u};
		Rows[i++] = {"PARTICLEDATA", 0u, DXGI_FORMAT_R32G32_FLOAT, 1u, 192u, D3D11_INPUT_PER_INSTANCE_DATA, 1u};
		return Rows;
	}();
	static constexpr D3D11_INPUT_ELEMENT_DESC ParticleElements[] = {
		{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"WORLD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"WORLD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"WORLD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"WORLD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"DYNAMIC", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 80, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"UVTRANSFORM", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 96, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"UVTRANSFORM", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 112, D3D11_INPUT_PER_INSTANCE_DATA, 1},
		{"PARTICLEDATA", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 128, D3D11_INPUT_PER_INSTANCE_DATA, 1}};

	OutCount = 0u;

	// 판단 1. 등록된 이펙트 프로그램을 하나씩 열어 해당 계열에 요구되는 변수와 패스를 확인한다. 한 프로그램의 성공으로 나머지 계열을 대표하지 않는다.
	for (const auto& Program : EFFECT_SHADER_PROGRAMS)
	{
		const auto Fail = [&](const string& Reason)
		{
			OutError = string(Program.strShaderAssetId) + ": " + Reason;
			return false;
		};
		const fs::path File = ShaderRoot / fs::path(Program.strShaderAssetId).replace_extension(".cso");
		const auto Bytes = Read_Bytes(File, OutError);

		if (Bytes.empty())
		{
			return false;
		}

		ComPtr<ID3DX11Effect> Effect;

		if (FAILED(D3DX11CreateEffectFromMemory(Bytes.data(), Bytes.size(), 0u, pDevice, &Effect)))
		{
			return Fail("family effect creation failed");
		}

		auto* Technique = Effect->GetTechniqueByName("DefaultTechnique");
		D3DX11_TECHNIQUE_DESC Desc{};
		const bool Mesh = Program.eCarrier == EFFECT_SHADER_CARRIER::MESH;
		const bool NativeMesh = Mesh && Program.eFamily != EFFECT_SHADER_FAMILY::GENERIC;

		// Artist-family source sprites admit native Modulate at index 5.
		// Keep the exact ordered ABI; other particles still have five passes.
		const bool NativeModulate = !Mesh && Program.eFamily == EFFECT_SHADER_FAMILY::ARTIST;
		const UINT ExpectedPasses = NativeMesh ? 14u : (Mesh ? 7u : (NativeModulate ? 6u : 5u));

		if (!Technique || !Technique->IsValid() || FAILED(Technique->GetDesc(&Desc)) || Desc.Passes != ExpectedPasses)
		{
			return Fail(
				"family technique/pass count mismatch: expected=" + to_string(ExpectedPasses) +
				" actual=" + to_string(Desc.Passes));
		}

		for (UINT i = 0u; i < ExpectedPasses; ++i)
		{
			auto* Pass = Technique->GetPassByIndex(i);
			D3DX11_PASS_DESC PD{};
			const char* ExpectedName = NativeModulate && i == 5u ? "MultiplyOneSidedDepthRead" : PassNames[i];

			if (!Pass || FAILED(Pass->GetDesc(&PD)) || !PD.Name || string_view(PD.Name) != ExpectedName)
			{
				return Fail("family ordered pass contract mismatch");
			}

			ComPtr<ID3D11InputLayout> Layout;

			if (FAILED(pDevice->CreateInputLayout(
					NativeMesh ? NativeMeshElements.data() : (Mesh ? MeshElements : ParticleElements),
					NativeMesh ? static_cast<UINT>(NativeMeshElements.size())
							   : (Mesh ? static_cast<UINT>(std::size(MeshElements))
									   : static_cast<UINT>(std::size(ParticleElements))),
					PD.pIAInputSignature,
					PD.IAInputSignatureSize,
					&Layout)))
			{
				return Fail("family carrier input signature mismatch");
			}

			// 판단 1-1. NativeModulate가 쓰는 여섯 번째 패스의 실제 픽셀 셰이더를 조회한다. 패스 개수만 맞고 다른 프로그램이 연결된 경우를 구별한다.
			if (NativeModulate && i == 5u)
			{
				D3DX11_PASS_SHADER_DESC Pixel{};
				D3DX11_EFFECT_VARIABLE_DESC Variable{};

				if (FAILED(Pass->GetPixelShaderDesc(&Pixel)) || !Pixel.pShaderVariable ||
					!Pixel.pShaderVariable->IsValid() || FAILED(Pixel.pShaderVariable->GetDesc(&Variable)) ||
					!Variable.Name || string_view(Variable.Name) != "SourceModulatePS")
				{
					return Fail("native Modulate must use its source-factor pixel shader");
				}

				ComPtr<ID3D11DeviceContext> Context;
				pDevice->GetImmediateContext(&Context);

				if (!Context || FAILED(Pass->Apply(0u, Context.Get())))
				{
					return Fail("native Modulate pass could not apply");
				}

				ComPtr<ID3D11BlendState> Blend;
				Context->OMGetBlendState(&Blend, nullptr, nullptr);
				Context->ClearState();

				if (!Blend)
				{
					return Fail("native Modulate blend state is absent");
				}

				D3D11_BLEND_DESC BlendDesc{};
				Blend->GetDesc(&BlendDesc);

				const auto& Target = BlendDesc.RenderTarget[0];

				if (!Target.BlendEnable || Target.SrcBlend != D3D11_BLEND_DEST_COLOR ||
					Target.DestBlend != D3D11_BLEND_ZERO || Target.BlendOp != D3D11_BLEND_OP_ADD ||
					Target.SrcBlendAlpha != D3D11_BLEND_ZERO || Target.DestBlendAlpha != D3D11_BLEND_ONE ||
					Target.BlendOpAlpha != D3D11_BLEND_OP_ADD || Target.RenderTargetWriteMask != 0x07u ||
					!BlendDesc.IndependentBlendEnable || BlendDesc.RenderTarget[1].RenderTargetWriteMask != 0u ||
					BlendDesc.RenderTarget[2].RenderTargetWriteMask != 0u)
				{
					return Fail("native Modulate must multiply RT0 RGB, preserve alpha and leave RT1/RT2 untouched");
				}
			}

			// 판단 1-2. 네이티브 메시 패스는 인덱스 구간에 따라 필요한 정점 셰이더가 다르다. 효과 파일의 이름이 아니라 그 패스에 연결된 셰이더를 확인한다.
			if (NativeMesh)
			{
				D3DX11_PASS_SHADER_DESC Vertex{};
				D3DX11_EFFECT_VARIABLE_DESC Variable{};
				const char* ExpectedVertex = i < 7u ? "EffectPreviewVS" : "EffectInstanceVS";

				if (FAILED(Pass->GetVertexShaderDesc(&Vertex)) || !Vertex.pShaderVariable ||
					!Vertex.pShaderVariable->IsValid() || FAILED(Vertex.pShaderVariable->GetDesc(&Variable)) ||
					!Variable.Name || string_view(Variable.Name) != ExpectedVertex)
				{
					return Fail("native mesh regular/instance vertex program mismatch");
				}
			}
		}

		const auto Require = [&](const char* Name)
		{
			auto* V = Effect->GetVariableByName(Name);

			return V && V->IsValid();
		};

		for (const char* Name :
			 {"g_ViewMatrix",
			  "g_ProjMatrix",
			  "g_CameraPosition",
			  "g_SourceMaterialProfile",
			  "g_ColorMultiply",
			  "g_ColorOffset",
			  "g_EffectSceneColorTexture",
			  "g_EffectSceneDepthTexture"})
		{
			if (!Require(Name))
			{
				return Fail(string("family required variable missing: ") + Name);
			}
		}

		for (const char* Name :
			 {"g_StandardColorV1Enabled",
			  "g_RuntimeMaterialV2Enabled",
			  "g_ReconstructedMaterialEvaluatorEnabled",
			  "g_ArtistVisualV4Opcode"})
		{
			if (Require(Name) != (Program.eFamily == EFFECT_SHADER_FAMILY::GENERIC))
			{
				return Fail(string("family backend isolation mismatch: ") + Name);
			}
		}

		for (unsigned i = 0u; i < 9u; ++i)
		{
			if (!Require(("g_SourceTexture" + to_string(i)).c_str()))
			{
				return Fail("family source SRV lane missing");
			}
		}

		const char* Packet = nullptr;
		const char* Time = nullptr;

		switch (Program.eFamily)
		{
		case EFFECT_SHADER_FAMILY::GENERIC:
			break;
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_Q:
			Packet = "g_QSourceMaterialParameters";
			Time = "g_QSourceMaterialTime";
			break;
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_V:
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_WR:
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_SD:
			Packet = "g_VSourceMaterialParameters";
			Time = "g_VSourceMaterialTime";
			break;
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_ALTV:
			Packet = "g_ALTVSourceMaterialParameters";
			Time = "g_ALTVSourceMaterialTime";
			break;
		case EFFECT_SHADER_FAMILY::WARLORD:
			Packet = "g_WarlordSourceMaterialParameters";
			Time = "g_WarlordSourceMaterialTime";
			break;
		case EFFECT_SHADER_FAMILY::ARTIST:
			Packet = "g_ArtistSourceMaterialParameters";
			Time = "g_ArtistSourceMaterialTime";
			break;
		case EFFECT_SHADER_FAMILY::LANCE_MASTER:
			Packet = "g_LanceVASourceMaterialParameters";
			Time = "g_LanceVASourceMaterialTime";
			break;
		default:
			return Fail("unknown family");
		}

		if (Packet && (!Require(Packet) || !Require(Time)))
		{
			return Fail("family native packet missing");
		}

		if (Packet)
		{
			D3DX11_EFFECT_TYPE_DESC Type{};

			if (FAILED(Effect->GetVariableByName(Packet)->GetType()->GetDesc(&Type)) || Type.Type != D3D_SVT_FLOAT ||
				Type.Elements != 32u || Type.Rows != 1u || Type.Columns != 4u || Type.UnpackedSize != 512u)
			{
				return Fail("family native packet layout mismatch");
			}
		}

		for (const char* Other :
			 {"g_QSourceMaterialParameters",
			  "g_VSourceMaterialParameters",
			  "g_ALTVSourceMaterialParameters",
			  "g_WarlordSourceMaterialParameters",
			  "g_ArtistSourceMaterialParameters",
			  "g_LanceVASourceMaterialParameters"})
		{
			if ((!Packet || string_view(Other) != Packet) && Require(Other))
			{
				return Fail("unselected native family packet remains in compiled effect");
			}
		}

		if (Program.eFamily == EFFECT_SHADER_FAMILY::WARLORD)
		{
			for (const char* Name : {"g_WarlordSkyUpper", "g_WarlordSkyLower", "g_WarlordAmbient"})
			{
				if (!Require(Name))
				{
					return Fail("Warlord scene adapter variable missing");
				}
			}
		}

		++OutCount;
	}

	return OutCount == EFFECT_SHADER_PROGRAMS.size();
}

// 호출 위치 · wmain.
static bool Draw_Compiled_Effect(
	ID3D11Device* pDevice,
	ID3D11DeviceContext* pContext,
	RENDER_TARGETS& Targets,
	ID3D11Buffer* pVertexBuffer,
	ID3D11ShaderResourceView* pWhite,
	ID3D11ShaderResourceView* pGlass,
	ID3D11SamplerState* pGlassSampler,
	const fs::path& CompiledEffect,
	const char* pPassName,
	DRAW_PREPARATION Preparation,
	size_t& OutLitPixels,
	size_t& OutDistortionPixels,
	string& OutError)
{
	const vector<unsigned char> Bytes = Read_Bytes(CompiledEffect, OutError);

	if (Bytes.empty())
	{
		return false;
	}

	ComPtr<ID3DX11Effect> Effect;

	// 판단 1. 설치 바이트코드로 D3D 이펙트를 만들 수 있어야 제품 프로그램의 출력을 측정할 수 있다. 실패한 파일 경로를 반환한다.
	if (FAILED(D3DX11CreateEffectFromMemory(Bytes.data(), Bytes.size(), 0u, pDevice, Effect.GetAddressOf())))
	{
		OutError = "compiled effect could not be created: " + To_Utf8(CompiledEffect.wstring());
		return false;
	}

	ID3DX11EffectTechnique* pTechnique = Effect->GetTechniqueByName("DefaultTechnique");
	ID3DX11EffectPass* pPass = pTechnique->GetPassByName(pPassName);

	if (!pTechnique->IsValid() || !pPass->IsValid())
	{
		OutError = string("compiled effect pass is missing: ") + pPassName;
		return false;
	}

	D3DX11_PASS_DESC PassDesc{};

	if (FAILED(pPass->GetDesc(&PassDesc)))
	{
		OutError = "compiled effect pass signature is unavailable";
		return false;
	}

	const array<D3D11_INPUT_ELEMENT_DESC, 7> Elements = {{
		{"POSITION",
		 0u,
		 DXGI_FORMAT_R32G32B32_FLOAT,
		 0u,
		 static_cast<UINT>(offsetof(VERTEX, Position)),
		 D3D11_INPUT_PER_VERTEX_DATA,
		 0u},
		{"NORMAL",
		 0u,
		 DXGI_FORMAT_R32G32B32_FLOAT,
		 0u,
		 static_cast<UINT>(offsetof(VERTEX, Normal)),
		 D3D11_INPUT_PER_VERTEX_DATA,
		 0u},
		{"TANGENT",
		 0u,
		 DXGI_FORMAT_R32G32B32_FLOAT,
		 0u,
		 static_cast<UINT>(offsetof(VERTEX, Tangent)),
		 D3D11_INPUT_PER_VERTEX_DATA,
		 0u},
		{"BINORMAL",
		 0u,
		 DXGI_FORMAT_R32G32B32_FLOAT,
		 0u,
		 static_cast<UINT>(offsetof(VERTEX, Binormal)),
		 D3D11_INPUT_PER_VERTEX_DATA,
		 0u},
		{"TEXCOORD",
		 0u,
		 DXGI_FORMAT_R32G32_FLOAT,
		 0u,
		 static_cast<UINT>(offsetof(VERTEX, Texcoord)),
		 D3D11_INPUT_PER_VERTEX_DATA,
		 0u},
		{"TEXCOORD",
		 1u,
		 DXGI_FORMAT_R32G32_FLOAT,
		 0u,
		 static_cast<UINT>(offsetof(VERTEX, Texcoord1)),
		 D3D11_INPUT_PER_VERTEX_DATA,
		 0u},
		{"COLOR",
		 0u,
		 DXGI_FORMAT_R8G8B8A8_UNORM,
		 0u,
		 static_cast<UINT>(offsetof(VERTEX, Color)),
		 D3D11_INPUT_PER_VERTEX_DATA,
		 0u},
	}};
	ComPtr<ID3D11InputLayout> InputLayout;

	if (FAILED(pDevice->CreateInputLayout(
			Elements.data(),
			static_cast<UINT>(Elements.size()),
			PassDesc.pIAInputSignature,
			PassDesc.IAInputSignatureSize,
			InputLayout.GetAddressOf())))
	{
		OutError = "compiled effect input signature rejected the fixture";
		return false;
	}

	switch (Preparation)
	{
	case DRAW_PREPARATION::STANDARD_V1:
		if (!Prepare_V1(Effect.Get(), pWhite, OutError))
		{
			return false;
		}
		break;
	case DRAW_PREPARATION::GLASS_V1_VALID:
	case DRAW_PREPARATION::GLASS_V1_INVALID_MASK:
	case DRAW_PREPARATION::GLASS_V1_INVALID_SCALAR_NAN:
	case DRAW_PREPARATION::GLASS_V1_INVALID_ZERO_NORMAL:
	case DRAW_PREPARATION::GLASS_V1_INVALID_CAMERA_NAN:
		if (!Prepare_Glass_V1(Effect.Get(), pGlass, Preparation, OutError))
		{
			return false;
		}
		break;
	case DRAW_PREPARATION::V2:
		if (!Prepare_V2(Effect.Get(), OutError))
		{
			return false;
		}
		break;
	}

	const array<float, 4> Clear = {0.f, 0.f, 0.f, 0.f};
	pContext->ClearRenderTargetView(Targets.Views[0].Get(), Clear.data());
	pContext->ClearRenderTargetView(Targets.Views[1].Get(), Clear.data());
	pContext->ClearDepthStencilView(Targets.DepthView.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.f, 0u);
	ID3D11RenderTargetView* Views[] = {Targets.Views[0].Get(), Targets.Views[1].Get()};
	pContext->OMSetRenderTargets(2u, Views, Targets.DepthView.Get());
	D3D11_VIEWPORT Viewport{};
	Viewport.Width = static_cast<float>(Targets.Width);
	Viewport.Height = static_cast<float>(Targets.Height);
	Viewport.MaxDepth = 1.f;
	pContext->RSSetViewports(1u, &Viewport);

	const UINT Stride = sizeof(VERTEX);
	const UINT Offset = 0u;
	pContext->IASetInputLayout(InputLayout.Get());
	pContext->IASetVertexBuffers(0u, 1u, &pVertexBuffer, &Stride, &Offset);
	pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

	if (FAILED(pPass->Apply(0u, pContext)))
	{
		OutError = "compiled effect pass application failed";
		return false;
	}

	if (Is_Glass_Preparation(Preparation))
	{
		pContext->PSSetSamplers(5u, 1u, &pGlassSampler);
	}

	pContext->Draw(3u, 0u);
	pContext->OMSetRenderTargets(0u, nullptr, nullptr);
	OutDistortionPixels = 0u;

	if (!Is_Glass_Preparation(Preparation))
	{
		return Count_Lit_Pixels(pContext, Targets, OutLitPixels, OutError);
	}

	const bool ExpectNonZero = Preparation == DRAW_PREPARATION::GLASS_V1_VALID;
	TARGET_STATS Rt0Stats{};
	TARGET_STATS Rt1Stats{};

	if (!Inspect_Target(pContext, Targets, 0u, ExpectNonZero, Rt0Stats, OutError) ||
		!Inspect_Target(pContext, Targets, 1u, ExpectNonZero, Rt1Stats, OutError))
	{
		OutError += " (preparation=" + to_string(static_cast<int>(Preparation)) + ")";
		return false;
	}

	OutLitPixels = Rt0Stats.NonZeroPixels;
	OutDistortionPixels = Rt1Stats.NonZeroPixels;

	return true;
}
NS_END
using namespace ProductEffectShaderWarpProbeDetail;

// 명령줄에서 프로그램을 시작할 때 CRT가 호출하며 실행 결과를 종료 코드로 돌려준다.
int wmain(int ArgumentCount, wchar_t** ppArguments)
{
	// 판단 1. 어느 저장소의 제품 리소스와 셰이더를 검사할지 경로가 없으면 장치를 만들기 전에 사용법과 종료 코드를 반환한다.
	if (ArgumentCount < 2)
	{
		cerr << "usage: ProductEffectShaderWarpProbe <repository-root> "
				"[Debug|Release] [--validate-resource-root]\n";
		return 64;
	}

	const fs::path RepositoryRoot = fs::absolute(ppArguments[1]);
	wstring Configuration = L"Debug";
	bool ValidateResourceRootOnly = false;

	for (int Index = 2; Index < ArgumentCount; ++Index)
	{
		// 판단 2. 경로만 검증하라는 옵션은 별도로 보관하고 나머지 인자를 셰이더 구성 이름으로 읽는다.
		if (0 == _wcsicmp(ppArguments[Index], L"--validate-resource-root"))
		{
			ValidateResourceRootOnly = true;
		}
		else
		{
			Configuration = ppArguments[Index];
		}
	}

	// 판단 3. Debug나 Release가 아닌 이름은 어느 빌드의 셰이더를 읽을지 정할 수 없으므로 구성 오류로 거절한다.
	if (0 != _wcsicmp(Configuration.c_str(), L"Debug") && 0 != _wcsicmp(Configuration.c_str(), L"Release"))
	{
		cerr << "configuration must be Debug or Release\n";
		return 64;
	}

	string Error;
	const optional<fs::path> ResourceRoot = Resolve_Resource_Root(RepositoryRoot, Error);

	// 판단 4. 제품 리소스 루트를 찾지 못하면 셰이더와 에셋을 다른 경로에서 임의로 가져오지 않고 도구의 경로 오류를 반환한다.
	if (!ResourceRoot.has_value())
	{
		cerr << Error << '\n';
		return EXIT_RESOURCE_ROOT;
	}

	const bool BoundaryValidated =
		Is_Within(*ResourceRoot, *ResourceRoot / L"Effect") && !Is_Within(*ResourceRoot, ResourceRoot->parent_path());

	// 판단 5. Effect 하위 경로가 루트 안이고 루트의 부모는 바깥이어야 경계 검사가 유효하다. 이 두 조건이 맞지 않으면 경로 진단으로 중단한다.
	if (!BoundaryValidated)
	{
		cerr << "Product Effect resource asset path boundary validation failed\n";
		return EXIT_RESOURCE_ROOT;
	}

	// 판단 6. 경로 검증 전용 실행은 확인한 루트를 출력하고 성공으로 끝낸다. GPU 결과가 필요한 실행만 WARP 장치를 만든다.
	if (ValidateResourceRootOnly)
	{
		cout << "{\"resourceRoot\":\"" << Json_Escape(To_Utf8(ResourceRoot->wstring()))
			 << "\",\"assetPathBoundaryValidated\":true}\n";
		return 0;
	}

	D3D_FEATURE_LEVEL FeatureLevel{};
	ComPtr<ID3D11Device> Device;
	ComPtr<ID3D11DeviceContext> Context;

	// 판단 7. 기능 수준 11.0 이상의 WARP 장치를 얻었을 때만 뒤의 셰이더 계약을 검사한다. 장치 준비 실패와 픽셀 검사 실패를 구별한다.
	if (FAILED(D3D11CreateDevice(
			nullptr,
			D3D_DRIVER_TYPE_WARP,
			nullptr,
			0u,
			nullptr,
			0u,
			D3D11_SDK_VERSION,
			Device.GetAddressOf(),
			&FeatureLevel,
			Context.GetAddressOf())) ||
		FeatureLevel < D3D_FEATURE_LEVEL_11_0)
	{
		cerr << "Microsoft WARP D3D11 device creation failed\n";
		return EXIT_RENDER_CONTRACT;
	}

	RENDER_TARGETS Targets;
	ComPtr<ID3D11ShaderResourceView> White;
	ComPtr<ID3D11ShaderResourceView> DeterministicGlassSrv;
	ComPtr<ID3D11SamplerState> DeterministicGlassSampler;

	if (!Create_Targets(Device.Get(), Targets, Error) || !Create_White_Texture(Device.Get(), White, Error) ||
		!Create_Deterministic_Glass_Fixture(Device.Get(), DeterministicGlassSrv, DeterministicGlassSampler, Error))
	{
		cerr << Error << '\n';
		return EXIT_RENDER_CONTRACT;
	}

	const array<VERTEX, 3> Vertices = {{
		{{-0.8f, -0.8f, 0.5f}, {0.f, 0.f, -1.f}, {1.f, 0.f, 0.f}, {0.f, -1.f, 0.f}, {0.f, 1.f}, {0.f, 1.f}},
		{{0.f, 0.8f, 0.5f}, {0.f, 0.f, -1.f}, {1.f, 0.f, 0.f}, {0.f, -1.f, 0.f}, {0.5f, 0.f}, {0.5f, 0.f}},
		{{0.8f, -0.8f, 0.5f}, {0.f, 0.f, -1.f}, {1.f, 0.f, 0.f}, {0.f, -1.f, 0.f}, {1.f, 1.f}, {1.f, 1.f}},
	}};
	D3D11_BUFFER_DESC BufferDesc{};
	BufferDesc.ByteWidth = sizeof(Vertices);
	BufferDesc.Usage = D3D11_USAGE_IMMUTABLE;
	BufferDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	D3D11_SUBRESOURCE_DATA VertexData{};
	VertexData.pSysMem = Vertices.data();
	ComPtr<ID3D11Buffer> VertexBuffer;

	if (FAILED(Device->CreateBuffer(&BufferDesc, &VertexData, VertexBuffer.GetAddressOf())))
	{
		cerr << "WARP vertex fixture creation failed\n";
		return EXIT_RENDER_CONTRACT;
	}

	const fs::path ShaderRoot = RepositoryRoot / L"Client/Bin" / Configuration;
	const auto FamilyValidationBegin = chrono::steady_clock::now();
	size_t FamilyProgramsValidated = 0u;

	// 판단 8. 패밀리별 셰이더 프로그램이 준비된 장치에서 검증돼야 그 조합을 사용하는 실제 그리기 검사로 넘어간다.
	if (!Validate_Family_Programs(Device.Get(), ShaderRoot, FamilyProgramsValidated, Error))
	{
		cerr << Error << '\n';
		return EXIT_RENDER_CONTRACT;
	}

	const double FamilyProgramsValidationMs =
		chrono::duration<double, milli>(chrono::steady_clock::now() - FamilyValidationBegin).count();

	size_t V1LitPixels = 0u;
	size_t V2LitPixels = 0u;
	size_t UnusedDistortionPixels = 0u;
	size_t GlassRt0Pixels = 0u;
	size_t GlassRt1Pixels = 0u;
	size_t InvalidGlassRt0Pixels = 0u;
	size_t InvalidGlassRt1Pixels = 0u;
	size_t InvalidNanScalarGlassRt0Pixels = 0u;
	size_t InvalidNanScalarGlassRt1Pixels = 0u;
	size_t InvalidZeroNormalGlassRt0Pixels = 0u;
	size_t InvalidZeroNormalGlassRt1Pixels = 0u;
	size_t InvalidNanCameraGlassRt0Pixels = 0u;
	size_t InvalidNanCameraGlassRt1Pixels = 0u;

	// 판단 9. 표준 V1 출력 뒤 같은 메시의 정상 유리를 그리고, 잘못된 마스크·NaN 스칼라·0 법선·NaN 카메라를 각각 독립된 출력 카운터로 그린다.
	//   마지막에 V2 프로그램까지 실제로 그려야 수치 판정에 들어간다. 처음 실패한 draw의 오류와 전용 종료 코드를 반환하며 뒤 draw는 실행하지 않는다. 앞선 draw의 GPU 작업과 측정값은 이미 생겼다.
	if (!Draw_Compiled_Effect(
			Device.Get(),
			Context.Get(),
			Targets,
			VertexBuffer.Get(),
			White.Get(),
			DeterministicGlassSrv.Get(),
			DeterministicGlassSampler.Get(),
			ShaderRoot / L"Shader_VtxEffectMeshPreview.cso",
			"OpaqueBackDepthWrite",
			DRAW_PREPARATION::STANDARD_V1,
			V1LitPixels,
			UnusedDistortionPixels,
			Error) ||
		!Draw_Compiled_Effect(
			Device.Get(),
			Context.Get(),
			Targets,
			VertexBuffer.Get(),
			White.Get(),
			DeterministicGlassSrv.Get(),
			DeterministicGlassSampler.Get(),
			ShaderRoot / L"Shader_VtxEffectMeshPreview.cso",
			"AlphaTwoSidedDepthRead",
			DRAW_PREPARATION::GLASS_V1_VALID,
			GlassRt0Pixels,
			GlassRt1Pixels,
			Error) ||
		!Draw_Compiled_Effect(
			Device.Get(),
			Context.Get(),
			Targets,
			VertexBuffer.Get(),
			White.Get(),
			DeterministicGlassSrv.Get(),
			DeterministicGlassSampler.Get(),
			ShaderRoot / L"Shader_VtxEffectMeshPreview.cso",
			"AlphaTwoSidedDepthRead",
			DRAW_PREPARATION::GLASS_V1_INVALID_MASK,
			InvalidGlassRt0Pixels,
			InvalidGlassRt1Pixels,
			Error) ||
		!Draw_Compiled_Effect(
			Device.Get(),
			Context.Get(),
			Targets,
			VertexBuffer.Get(),
			White.Get(),
			DeterministicGlassSrv.Get(),
			DeterministicGlassSampler.Get(),
			ShaderRoot / L"Shader_VtxEffectMeshPreview.cso",
			"AlphaTwoSidedDepthRead",
			DRAW_PREPARATION::GLASS_V1_INVALID_SCALAR_NAN,
			InvalidNanScalarGlassRt0Pixels,
			InvalidNanScalarGlassRt1Pixels,
			Error) ||
		!Draw_Compiled_Effect(
			Device.Get(),
			Context.Get(),
			Targets,
			VertexBuffer.Get(),
			White.Get(),
			DeterministicGlassSrv.Get(),
			DeterministicGlassSampler.Get(),
			ShaderRoot / L"Shader_VtxEffectMeshPreview.cso",
			"AlphaTwoSidedDepthRead",
			DRAW_PREPARATION::GLASS_V1_INVALID_ZERO_NORMAL,
			InvalidZeroNormalGlassRt0Pixels,
			InvalidZeroNormalGlassRt1Pixels,
			Error) ||
		!Draw_Compiled_Effect(
			Device.Get(),
			Context.Get(),
			Targets,
			VertexBuffer.Get(),
			White.Get(),
			DeterministicGlassSrv.Get(),
			DeterministicGlassSampler.Get(),
			ShaderRoot / L"Shader_VtxEffectMeshPreview.cso",
			"AlphaTwoSidedDepthRead",
			DRAW_PREPARATION::GLASS_V1_INVALID_CAMERA_NAN,
			InvalidNanCameraGlassRt0Pixels,
			InvalidNanCameraGlassRt1Pixels,
			Error) ||
		!Draw_Compiled_Effect(
			Device.Get(),
			Context.Get(),
			Targets,
			VertexBuffer.Get(),
			White.Get(),
			DeterministicGlassSrv.Get(),
			DeterministicGlassSampler.Get(),
			ShaderRoot / L"Shader_EffectMeshV2.cso",
			"AlphaNoDepth",
			DRAW_PREPARATION::V2,
			V2LitPixels,
			UnusedDistortionPixels,
			Error))
	{
		cerr << Error << '\n';
		return EXIT_RENDER_CONTRACT;
	}

	ComPtr<IDXGIDevice> DxgiDevice;
	ComPtr<IDXGIAdapter> Adapter;
	DXGI_ADAPTER_DESC AdapterDesc{};
	Device.As(&DxgiDevice);

	if (DxgiDevice && SUCCEEDED(DxgiDevice->GetAdapter(Adapter.GetAddressOf())) && Adapter)
	{
		Adapter->GetDesc(&AdapterDesc);
	}

	cout << "{\"familyProgramsValidated\":" << FamilyProgramsValidated
		 << ",\"familyProgramsValidationMs\":" << FamilyProgramsValidationMs << ",\"driver\":\"WARP\",\"adapter\":\""
		 << Json_Escape(To_Utf8(AdapterDesc.Description)) << "\",\"v1LitPixels\":" << V1LitPixels
		 << ",\"v2LitPixels\":" << V2LitPixels << ",\"glassRt0Pixels\":" << GlassRt0Pixels
		 << ",\"glassRt1Pixels\":" << GlassRt1Pixels << ",\"invalidGlassRt0Pixels\":" << InvalidGlassRt0Pixels
		 << ",\"invalidGlassRt1Pixels\":" << InvalidGlassRt1Pixels
		 << ",\"invalidNanScalarGlassRt0Pixels\":" << InvalidNanScalarGlassRt0Pixels
		 << ",\"invalidNanScalarGlassRt1Pixels\":" << InvalidNanScalarGlassRt1Pixels
		 << ",\"invalidZeroNormalGlassRt0Pixels\":" << InvalidZeroNormalGlassRt0Pixels
		 << ",\"invalidZeroNormalGlassRt1Pixels\":" << InvalidZeroNormalGlassRt1Pixels
		 << ",\"invalidNanCameraGlassRt0Pixels\":" << InvalidNanCameraGlassRt0Pixels
		 << ",\"invalidNanCameraGlassRt1Pixels\":" << InvalidNanCameraGlassRt1Pixels
		 << ",\"assetPathBoundaryValidated\":true"
		 << ",\"resourceRoot\":\"" << Json_Escape(To_Utf8(ResourceRoot->wstring())) << "\"}\n";

	return 0;
}
