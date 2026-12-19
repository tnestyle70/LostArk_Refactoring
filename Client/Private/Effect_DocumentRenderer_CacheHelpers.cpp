#include "Effect_DocumentRenderer_Internal.h"
#include "Client_StdDefines.h"
#include "Effect_RuntimeAuthority.h"
#include "RuntimeAssetRoot.h"
#include "Shader.h"
#include "VIBuffer_DynamicTrail.h"
#include "VIBuffer_ParticleRect.h"
#include "VIBuffer_Rect.h"
#include <d3d11sdklayers.h>
#include <bit>
#include <cctype>
#include <cstring>
#include "Model.h"
#include "Engine_RenderTypes.h"

NS_BEGIN(EffectDocumentRendererDetail)

mutex g_EffectRenderCacheMutex;
mutex g_EffectRendererCoreBuildMutex;
unordered_map<ID3D11Device*, shared_ptr<EFFECT_RENDERER_CORE>> g_EffectRendererCores;
unordered_map<ID3D11Device*, string> g_EffectRendererCoreFailures;
map<PREPARED_KEY, shared_ptr<const Client::CEffectDocumentRenderer::PREPARED_DOCUMENT>> g_PreparedEffectDocuments;
unordered_map<const Client::EFFECT_DOCUMENT_DESC*, shared_ptr<const Client::CEffectDocumentRenderer::PREPARED_DOCUMENT>>
	g_PreparedEffectDocumentsByIdentity;
shared_ptr<Client::CEffectDocumentRenderer::PRODUCT_PREWARM_SESSION> g_pProductPrewarmSession;
ID3D11Device* g_pPreparedDevice = nullptr;
uint64_t g_iPreparedCatalogRevision = 0u;
uint64_t g_iPreparedCatalogGeneration = 0u;
uint64_t g_iPreparedCatalogReplacementGeneration = 0u;
uint64_t g_iPreparedCatalogAdoptionGeneration = 0u;
Client::EFFECT_RENDER_PREWARM_PROBE g_EffectRenderPrewarmProbe;

bool_t Read_ReconstructedAssetBytes(
	const string& strAssetId,
	const uint64_t iExpectedByteCount,
	const string& strExpectedSha256,
	std::filesystem::path& OutPath,
	vector<uint8_t>& OutBytes,
	string& strOutError)
{
	const std::filesystem::path Path = Client::CRuntimeAssetRoot::Resolve(std::filesystem::path(strAssetId));

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (Path.empty() || !std::filesystem::is_regular_file(Path))
	{
		strOutError = "Reconstructed diagnostic asset is missing: " + strAssetId;
		return false;
	}

	ifstream Input(Path, std::ios::binary | std::ios::ate);

	if (!Input)
	{
		strOutError = "Reconstructed diagnostic asset could not be opened: " + strAssetId;
		return false;
	}

	const std::streamoff Size = Input.tellg();

	if (Size < 0 || static_cast<uint64_t>(Size) != iExpectedByteCount)
	{
		strOutError = "Reconstructed diagnostic asset byte count changed: " + strAssetId;
		return false;
	}

	vector<uint8_t> Bytes(static_cast<size_t>(Size));
	Input.seekg(0, std::ios::beg);

	if (!Bytes.empty() && !Input.read(reinterpret_cast<char*>(Bytes.data()), Size))
	{
		strOutError = "Reconstructed diagnostic asset read failed: " + strAssetId;
		return false;
	}

	const string_view ByteView(reinterpret_cast<const char*>(Bytes.data()), Bytes.size());

	if (Client::CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(ByteView) != strExpectedSha256)
	{
		strOutError = "Reconstructed diagnostic asset SHA-256 changed: " + strAssetId;
		return false;
	}

	OutPath = Path;
	OutBytes = std::move(Bytes);

	return true;
}

// SHA-256 다이제스트의 각 바이트를 소문자 16진수 두 자리로 바꿔 문자열을 만든다.
string Sha256Hex(const array<uint8_t, 32u>& Bytes)
{
	static constexpr char Hex[] = "0123456789abcdef";
	string Result(Bytes.size() * 2u, '0');

	for (size_t Index = 0u; Index < Bytes.size(); ++Index)
	{
		Result[Index * 2u] = Hex[Bytes[Index] >> 4u];
		Result[Index * 2u + 1u] = Hex[Bytes[Index] & 0x0fu];
	}

	return Result;
}

// Filter, AddressU, AddressV, AddressW 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Same_SamplerDescriptor(const D3D11_SAMPLER_DESC& Left, const D3D11_SAMPLER_DESC& Right)
{
	return Left.Filter == Right.Filter && Left.AddressU == Right.AddressU && Left.AddressV == Right.AddressV &&
		   Left.AddressW == Right.AddressW && Left.MipLODBias == Right.MipLODBias &&
		   Left.MaxAnisotropy == Right.MaxAnisotropy && Left.ComparisonFunc == Right.ComparisonFunc &&
		   std::equal(std::begin(Left.BorderColor), std::end(Left.BorderColor), std::begin(Right.BorderColor)) &&
		   Left.MinLOD == Right.MinLOD && Left.MaxLOD == Right.MaxLOD;
}

// Filter가 D3D11_FILTER_ANISOTROPIC, D3D11_FILTER_COMPARISON_ANISOTROPIC, D3D11_FILTER_MINIMUM_ANISOTROPIC 등의 허용값 중 하나인지 확인한다.
bool_t Is_AnisotropicSamplerFilter(const D3D11_FILTER Filter)
{
	return Filter == D3D11_FILTER_ANISOTROPIC || Filter == D3D11_FILTER_COMPARISON_ANISOTROPIC ||
		   Filter == D3D11_FILTER_MINIMUM_ANISOTROPIC || Filter == D3D11_FILTER_MAXIMUM_ANISOTROPIC;
}

// Actual, CanonicalRequested를 Same_SamplerDescriptor에 넘긴다.
bool_t Same_RuntimeSamplerReadbackDescriptor(
	const D3D11_SAMPLER_DESC& Actual, const D3D11_SAMPLER_DESC& Requested, const D3D11_SAMPLER_DESC& FrozenAuthority)
{
	D3D11_SAMPLER_DESC CanonicalRequested = Requested;

	if (!Is_AnisotropicSamplerFilter(FrozenAuthority.Filter) && 0u == FrozenAuthority.MaxAnisotropy &&
		1u == Requested.MaxAnisotropy)
	{
		// D3D11 requires a legal creation value even though this field is
		// ignored for non-anisotropic filters.  GetDesc canonicalizes that
		// materialized value back to the frozen semantic zero.
		CanonicalRequested.MaxAnisotropy = 0u;
	}

	return Same_SamplerDescriptor(Actual, CanonicalRequested);
}

// Authority 값을 인자 OutRuntime에 기록한다.
bool_t Materialize_RuntimeSamplerDescriptor(const D3D11_SAMPLER_DESC& Authority, D3D11_SAMPLER_DESC& OutRuntime)
{
	OutRuntime = Authority;

	const bool_t bAnisotropic = Is_AnisotropicSamplerFilter(Authority.Filter);

	if (0u == OutRuntime.MaxAnisotropy)
	{
		// The frozen UE3 sampler evidence records zero when anisotropy is
		// disabled.  D3D11 still requires the otherwise ignored field to be
		// in [1, 16], so materialize the unique non-anisotropic identity.
		if (bAnisotropic)
		{
			return false;
		}

		OutRuntime.MaxAnisotropy = 1u;
	}

	return OutRuntime.MaxAnisotropy <= 16u;
}

// 성공 경로에서 Out에 Client::EFFECT_MATERIAL_TEXTURE_FILTER::POINT를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
bool_t Try_ToAuthoredFilter(const D3D11_FILTER Source, Client::EFFECT_MATERIAL_TEXTURE_FILTER& Out)
{
	switch (Source)
	{
	case D3D11_FILTER_MIN_MAG_MIP_POINT:
		Out = Client::EFFECT_MATERIAL_TEXTURE_FILTER::POINT;
		return true;
	case D3D11_FILTER_MIN_MAG_MIP_LINEAR:
		Out = Client::EFFECT_MATERIAL_TEXTURE_FILTER::LINEAR;
		return true;
	case D3D11_FILTER_ANISOTROPIC:
		Out = Client::EFFECT_MATERIAL_TEXTURE_FILTER::ANISOTROPIC;
		return true;
	default:
		return false;
	}
}

// 성공 경로에서 Out에 D3D11_FILTER_MIN_MAG_MIP_POINT를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
bool_t Try_ToD3dFilter(const Client::EFFECT_MATERIAL_TEXTURE_FILTER Source, D3D11_FILTER& Out)
{
	switch (Source)
	{
	case Client::EFFECT_MATERIAL_TEXTURE_FILTER::POINT:
		Out = D3D11_FILTER_MIN_MAG_MIP_POINT;
		return true;
	case Client::EFFECT_MATERIAL_TEXTURE_FILTER::LINEAR:
		Out = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		return true;
	case Client::EFFECT_MATERIAL_TEXTURE_FILTER::ANISOTROPIC:
		Out = D3D11_FILTER_ANISOTROPIC;
		return true;
	case Client::EFFECT_MATERIAL_TEXTURE_FILTER::END:
	default:
		return false;
	}
}

// 성공 경로에서 Out에 Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::WRAP를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
bool_t Try_ToAuthoredAddress(const D3D11_TEXTURE_ADDRESS_MODE Source, Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE& Out)
{
	switch (Source)
	{
	case D3D11_TEXTURE_ADDRESS_WRAP:
		Out = Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::WRAP;
		return true;
	case D3D11_TEXTURE_ADDRESS_MIRROR:
		Out = Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::MIRROR;
		return true;
	case D3D11_TEXTURE_ADDRESS_CLAMP:
		Out = Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::CLAMP;
		return true;
	case D3D11_TEXTURE_ADDRESS_BORDER:
		Out = Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::BORDER;
		return true;
	default:
		return false;
	}
}

// 성공 경로에서 Out에 D3D11_TEXTURE_ADDRESS_WRAP를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
bool_t Try_ToD3dAddress(const Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE Source, D3D11_TEXTURE_ADDRESS_MODE& Out)
{
	switch (Source)
	{
	case Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::WRAP:
		Out = D3D11_TEXTURE_ADDRESS_WRAP;
		return true;
	case Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::MIRROR:
		Out = D3D11_TEXTURE_ADDRESS_MIRROR;
		return true;
	case Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::CLAMP:
		Out = D3D11_TEXTURE_ADDRESS_CLAMP;
		return true;
	case Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::BORDER:
		Out = D3D11_TEXTURE_ADDRESS_BORDER;
		return true;
	case Client::EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::END:
	default:
		return false;
	}
}

// Source 값이 D3D11_COMPARISON_NEVER 미만인 경우 또는 Source 값이 D3D11_COMPARISON_ALWAYS 초과인 경우 false를 반환한다.
bool_t Try_ToAuthoredComparison(const D3D11_COMPARISON_FUNC Source, Client::EFFECT_MATERIAL_COMPARISON_FUNCTION& Out)
{
	if (Source < D3D11_COMPARISON_NEVER || Source > D3D11_COMPARISON_ALWAYS)
	{
		return false;
	}

	Out = static_cast<Client::EFFECT_MATERIAL_COMPARISON_FUNCTION>(static_cast<uint32_t>(Source) - 1u);

	return true;
}

// Source 값이 Client::EFFECT_MATERIAL_COMPARISON_FUNCTION::END 이상인 경우 false를 반환한다.
bool_t Try_ToD3dComparison(const Client::EFFECT_MATERIAL_COMPARISON_FUNCTION Source, D3D11_COMPARISON_FUNC& Out)
{
	if (Source >= Client::EFFECT_MATERIAL_COMPARISON_FUNCTION::END)
	{
		return false;
	}

	Out = static_cast<D3D11_COMPARISON_FUNC>(static_cast<uint32_t>(Source) + 1u);

	return true;
}

// Staged 값을 인자 Out에 기록한다.
bool_t Try_ToAuthoredSampler(const D3D11_SAMPLER_DESC& Source, Client::EFFECT_MATERIAL_SAMPLER_DESC& Out)
{
	Client::EFFECT_MATERIAL_SAMPLER_DESC Staged;

	// 판단 1. Source.MipLODBias가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Try_ToAuthoredFilter(Source.Filter, Staged.eFilter) ||
		!Try_ToAuthoredAddress(Source.AddressU, Staged.eAddressU) ||
		!Try_ToAuthoredAddress(Source.AddressV, Staged.eAddressV) ||
		!Try_ToAuthoredAddress(Source.AddressW, Staged.eAddressW) ||
		!Try_ToAuthoredComparison(Source.ComparisonFunc, Staged.eComparison) || !std::isfinite(Source.MipLODBias) ||
		!std::isfinite(Source.MinLOD) || !std::isfinite(Source.MaxLOD) || Source.MaxAnisotropy > 16u)
	{
		return false;
	}

	Staged.fMipLodBias = Source.MipLODBias;
	/* D3D readback may report zero for a non-anisotropic sampler even
		   though MaxAnisotropy is semantically unused.  The authored contract
		   has no zero state, so store its canonical inert value. */
	Staged.iMaxAnisotropy = (std::max)(1u, Source.MaxAnisotropy);
	Staged.vBorderColor =
		{Source.BorderColor[0u], Source.BorderColor[1u], Source.BorderColor[2u], Source.BorderColor[3u]};
	Staged.fMinLod = Source.MinLOD;
	Staged.fMaxLod = Source.MaxLOD;
	Out = Staged;

	return true;
}

// Staged 값을 인자 Out에 기록한다.
bool_t Try_ToD3dSampler(const Client::EFFECT_MATERIAL_SAMPLER_DESC& Source, D3D11_SAMPLER_DESC& Out)
{
	D3D11_SAMPLER_DESC Staged{};

	// 판단 1. Source.fMipLodBias가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Try_ToD3dFilter(Source.eFilter, Staged.Filter) || !Try_ToD3dAddress(Source.eAddressU, Staged.AddressU) ||
		!Try_ToD3dAddress(Source.eAddressV, Staged.AddressV) || !Try_ToD3dAddress(Source.eAddressW, Staged.AddressW) ||
		!Try_ToD3dComparison(Source.eComparison, Staged.ComparisonFunc) || !std::isfinite(Source.fMipLodBias) ||
		!std::isfinite(Source.fMinLod) || !std::isfinite(Source.fMaxLod) || Source.iMaxAnisotropy == 0u ||
		Source.iMaxAnisotropy > 16u || Source.fMinLod > Source.fMaxLod)
	{
		return false;
	}

	Staged.MipLODBias = Source.fMipLodBias;
	Staged.MaxAnisotropy = Source.iMaxAnisotropy;
	Staged.BorderColor[0u] = Source.vBorderColor.x;
	Staged.BorderColor[1u] = Source.vBorderColor.y;
	Staged.BorderColor[2u] = Source.vBorderColor.z;
	Staged.BorderColor[3u] = Source.vBorderColor.w;
	Staged.MinLOD = Source.fMinLod;
	Staged.MaxLOD = Source.fMaxLod;
	Out = Staged;

	return true;
}

bool_t Same_BlendDescriptor(const D3D11_BLEND_DESC& Left, const D3D11_BLEND_DESC& Right)
{
	// 판단 1. 전체 블렌드 옵션과 각 렌더 타깃의 대응 설정을 비교해 같은 D3D 블렌드 상태인지 판정한다.
	if (Left.AlphaToCoverageEnable != Right.AlphaToCoverageEnable ||
		Left.IndependentBlendEnable != Right.IndependentBlendEnable)
	{
		return false;
	}

	for (size_t Index = 0u; Index < 8u; ++Index)
	{
		const D3D11_RENDER_TARGET_BLEND_DESC& A = Left.RenderTarget[Index];
		const D3D11_RENDER_TARGET_BLEND_DESC& B = Right.RenderTarget[Index];

		if (A.BlendEnable != B.BlendEnable || A.SrcBlend != B.SrcBlend || A.DestBlend != B.DestBlend ||
			A.BlendOp != B.BlendOp || A.SrcBlendAlpha != B.SrcBlendAlpha || A.DestBlendAlpha != B.DestBlendAlpha ||
			A.BlendOpAlpha != B.BlendOpAlpha || A.RenderTargetWriteMask != B.RenderTargetWriteMask)
		{
			return false;
		}
	}

	return true;
}

// FillMode, CullMode, FrontCounterClockwise, DepthBias 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Same_RasterizerDescriptor(const D3D11_RASTERIZER_DESC& Left, const D3D11_RASTERIZER_DESC& Right)
{
	return Left.FillMode == Right.FillMode && Left.CullMode == Right.CullMode &&
		   Left.FrontCounterClockwise == Right.FrontCounterClockwise && Left.DepthBias == Right.DepthBias &&
		   Left.DepthBiasClamp == Right.DepthBiasClamp && Left.SlopeScaledDepthBias == Right.SlopeScaledDepthBias &&
		   Left.DepthClipEnable == Right.DepthClipEnable && Left.ScissorEnable == Right.ScissorEnable &&
		   Left.MultisampleEnable == Right.MultisampleEnable &&
		   Left.AntialiasedLineEnable == Right.AntialiasedLineEnable;
}

// StencilFailOp, StencilDepthFailOp, StencilPassOp, StencilFunc 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Same_DepthStencilOperation(const D3D11_DEPTH_STENCILOP_DESC& Left, const D3D11_DEPTH_STENCILOP_DESC& Right)
{
	return Left.StencilFailOp == Right.StencilFailOp && Left.StencilDepthFailOp == Right.StencilDepthFailOp &&
		   Left.StencilPassOp == Right.StencilPassOp && Left.StencilFunc == Right.StencilFunc;
}

// DepthEnable, DepthWriteMask, DepthFunc, StencilEnable 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Same_DepthStencilDescriptor(const D3D11_DEPTH_STENCIL_DESC& Left, const D3D11_DEPTH_STENCIL_DESC& Right)
{
	return Left.DepthEnable == Right.DepthEnable && Left.DepthWriteMask == Right.DepthWriteMask &&
		   Left.DepthFunc == Right.DepthFunc && Left.StencilEnable == Right.StencilEnable &&
		   Left.StencilReadMask == Right.StencilReadMask && Left.StencilWriteMask == Right.StencilWriteMask &&
		   Same_DepthStencilOperation(Left.FrontFace, Right.FrontFace) &&
		   Same_DepthStencilOperation(Left.BackFace, Right.BackFace);
}

// 입력 바이트를 현재 해시 값과 XOR한 뒤 FNV 소수를 곱해 다음 바이트에 이어 쓸 해시 상태를 갱신한다.
uint64_t Build_ResourceSignature(const Client::EFFECT_DOCUMENT_DESC& Document)
{
	/* Product documents are immutable for one catalog revision.  Their
		   address and stable asset id already form the exact in-process cache
		   identity; serializing multi-megabyte JSON here repeated work performed
		   by the catalog parser on every prewarm target. */
	uint64_t Hash = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&Document));

	for (const unsigned char Byte : Document.strEffectAssetId)
	{
		Hash ^= static_cast<uint64_t>(Byte);
		Hash *= 1099511628211ull;
	}

	return Hash;
}

// Document.Elements의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
bool_t Needs_ParticleInstanceBuffer(const Client::EFFECT_DOCUMENT_DESC& Document)
{
	return std::any_of(
		Document.Elements.begin(),
		Document.Elements.end(),
		[](const Client::EFFECT_ELEMENT_DESC& Element)
		{
			if (Client::Is_EffectSimulationOnlyParticle(Element))
			{
				return false;
			}

			if (Client::EFFECT_ELEMENT_KIND::PARTICLE == Element.eKind)
			{
				return true;
			}

			/* An admitted source recipe preserves its source carrier kind while
				   producing runtime particles. */
			return Element.SourceRecipe.bEnabled && ((Client::EFFECT_ELEMENT_KIND::MESH == Element.eKind &&
													  Element.SourceRecipe.strRendererShape == "mesh") ||
													 (Client::EFFECT_ELEMENT_KIND::SPRITE == Element.eKind &&
													  Element.SourceRecipe.strRendererShape == "sprite"));
		});
}

// 0u 값을 인자 iOutPointCapacity에 기록한다.
bool_t Try_ResolveTrailBufferPointCapacity(
	const Client::EFFECT_DOCUMENT_DESC& Document, uint32_t& iOutPointCapacity, string& strOutError)
{
	iOutPointCapacity = 0u;

	for (const Client::EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (Client::EFFECT_ELEMENT_KIND::TRAIL != Element.eKind)
		{
			continue;
		}

		uint32_t iElementRenderPoints = Element.Detail.Trail.iMaxPoints;

		if (Element.Detail.Trail.fDistanceTessellationStepWorldUnits > 0.f)
		{
			constexpr uint32_t MAX_SEGMENT_SUBDIVISIONS = 25u;

			// 판단 1. 트레일의 원본 최대 점 수와 거리 테셀레이션으로 만들어질 점을 함께 고려한다. 수용량 계산이 넘칠 수 있으면 잘못된 크기의 정점 버퍼를 준비하지 않는다.
			if (Element.Detail.Trail.iMaxPoints >
				((numeric_limits<uint32_t>::max)() - 1u) / MAX_SEGMENT_SUBDIVISIONS + 1u)
			{
				strOutError = "Effect trail tessellation capacity overflowed.";
				return false;
			}

			iElementRenderPoints = 1u + (Element.Detail.Trail.iMaxPoints - 1u) * MAX_SEGMENT_SUBDIVISIONS;
		}

		iOutPointCapacity = (std::max)(iOutPointCapacity, iElementRenderPoints);
	}

	if (0u != iOutPointCapacity)
	{
		iOutPointCapacity = (std::max)(256u, iOutPointCapacity);
	}

	return true;
}

// D3D 장치에서 2D 텍스처를 만들고 결과를 Texture에 보관한다. 생성 설명에는 Desc를 사용한다.
HRESULT Create_SolidTexture(ID3D11Device* pDevice, const uint32_t iRGBA, ComPtr<ID3D11ShaderResourceView>& OutSRV)
{
	// 판단 1. pDevice의 멤버 CreateTexture2D에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pDevice)
	{
		return E_INVALIDARG;
	}

	D3D11_TEXTURE2D_DESC Desc{};
	Desc.Width = 1u;
	Desc.Height = 1u;
	Desc.MipLevels = 1u;
	Desc.ArraySize = 1u;
	Desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	Desc.SampleDesc.Count = 1u;
	Desc.Usage = D3D11_USAGE_IMMUTABLE;
	Desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	D3D11_SUBRESOURCE_DATA Data{};
	Data.pSysMem = &iRGBA;
	Data.SysMemPitch = sizeof(iRGBA);
	ComPtr<ID3D11Texture2D> Texture;

	// 판단 2. pDevice->CreateTexture2D의 성공을 전제로 pDevice->CreateShaderResourceView이 이어진다. 실패 경로에서는 E_FAIL를
	// 반환해 후속 단계를 중단한다.
	if (FAILED(pDevice->CreateTexture2D(&Desc, &Data, &Texture)))
	{
		return E_FAIL;
	}

	return pDevice->CreateShaderResourceView(Texture.Get(), nullptr, &OutSRV);
}

shared_ptr<EFFECT_RENDERER_CORE> Build_RendererCore(
	const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext, string& strOutError)
{
	// 공통 core의 실패 자원명을 호출자에게 전달한다. Effect ID는 이 자원의 소유자가 아니다.
	strOutError.clear();

	if (nullptr == pDevice || nullptr == pContext)
	{
		strOutError = "Effect renderer core requires a device and context.";
		return nullptr;
	}

	auto Core = std::make_shared<EFFECT_RENDERER_CORE>();

	for (size_t i = 0u; i < Client::EFFECT_SHADER_PROGRAMS.size(); ++i)
	{
		const auto& Program = Client::EFFECT_SHADER_PROGRAMS[i];
		const bool Mesh = Program.eCarrier == Client::EFFECT_SHADER_CARRIER::MESH;
		const bool NativeMesh = Mesh && Program.eFamily != Client::EFFECT_SHADER_FAMILY::GENERIC;
		Core->ShaderPrograms[i] = Engine::CShader::Create(
			pDevice,
			pContext,
			Program.pLogicalShaderPath,
			NativeMesh ? NativeMeshInstanceElements.data()
					   : (Mesh ? VTXMESH::Elements : Engine::VTXEFFECT_PARTICLE::Elements),
			NativeMesh ? static_cast<uint32_t>(NativeMeshInstanceElements.size())
					   : (Mesh ? VTXMESH::iNumElements : Engine::VTXEFFECT_PARTICLE::iNumElements));

		if (nullptr == Core->ShaderPrograms[i])
		{
			// 같은 생성 경로를 쓰는 모든 family를 실제 표의 파일명으로 구별한다.
			strOutError = "Effect renderer core shader creation failed: " + string(Program.strShaderAssetId);
			return nullptr;
		}
	}

	Core->pMeshShader = Core->ShaderPrograms[Client::Find_EffectShaderProgramIndex(
		Client::EFFECT_SHADER_CARRIER::MESH,
		Client::EFFECT_SHADER_FAMILY::GENERIC,
		0u)];
	Core->pParticleShader = Core->ShaderPrograms[Client::Find_EffectShaderProgramIndex(
		Client::EFFECT_SHADER_CARRIER::PARTICLE,
		Client::EFFECT_SHADER_FAMILY::GENERIC,
		0u)];
	Core->pAnimatedModelShader = Engine::CShader::Create(
		pDevice,
		pContext,
		TEXT("../Bin/ShaderFiles/Shader_VtxAnimMeshBinary.hlsl"),
		VTXANIMMESH::Elements,
		VTXANIMMESH::iNumElements);
	Core->pNativeScreenPostShader = Engine::CShader::Create(
		pDevice,
		pContext,
		TEXT("../Bin/ShaderFiles/Shader_VtxEffectNativeScreenPost.hlsl"),
		VTXTEX::Elements,
		VTXTEX::iNumElements);
	Core->pRectShader = Engine::CShader::Create(
		pDevice,
		pContext,
		TEXT("../Bin/ShaderFiles/Shader_VtxEffectRectPreview.hlsl"),
		VTXTEX::Elements,
		VTXTEX::iNumElements);
	Core->pTrailShader = Engine::CShader::Create(
		pDevice,
		pContext,
		TEXT("../Bin/ShaderFiles/Shader_VtxEffectTrail.hlsl"),
		Engine::VTXEFFECT_TRAIL::Elements,
		Engine::VTXEFFECT_TRAIL::iNumElements);
	Core->pDecalShader = Engine::CShader::Create(
		pDevice,
		pContext,
		TEXT("../Bin/ShaderFiles/Shader_VtxEffectDecal.hlsl"),
		VTXTEX::Elements,
		VTXTEX::iNumElements);
	Core->pRect = Engine::CVIBuffer_Rect::Create(pDevice, pContext);
	/* The immediate context consumes particle instances and draws them before
           the next Effect is visited, so one device-local dynamic buffer is shared
           safely by every renderer instance. This keeps action-edge attach free of
           GPU buffer creation. */
	Core->pParticleBuffer = Engine::CVIBuffer_ParticleRect::Create(pDevice, pContext, 2048u);

	// 판단 1. 생성 순서는 유지하고, 기존 null 검사 순서대로 실패한 공통 자원을 구별한다.
	if (nullptr == Core->pMeshShader)
	{
		strOutError = "Effect renderer core shader lookup failed: Shader_VtxEffectMeshPreview.hlsl";
		return nullptr;
	}

	if (nullptr == Core->pAnimatedModelShader)
	{
		strOutError = "Effect renderer core shader creation failed: Shader_VtxAnimMeshBinary.hlsl";
		return nullptr;
	}

	if (nullptr == Core->pNativeScreenPostShader)
	{
		strOutError = "Effect renderer core shader creation failed: Shader_VtxEffectNativeScreenPost.hlsl";
		return nullptr;
	}

	if (nullptr == Core->pRectShader)
	{
		strOutError = "Effect renderer core shader creation failed: Shader_VtxEffectRectPreview.hlsl";
		return nullptr;
	}

	if (nullptr == Core->pParticleShader)
	{
		strOutError = "Effect renderer core shader lookup failed: Shader_VtxEffectParticle.hlsl";
		return nullptr;
	}

	if (nullptr == Core->pTrailShader)
	{
		strOutError = "Effect renderer core shader creation failed: Shader_VtxEffectTrail.hlsl";
		return nullptr;
	}

	if (nullptr == Core->pDecalShader)
	{
		strOutError = "Effect renderer core shader creation failed: Shader_VtxEffectDecal.hlsl";
		return nullptr;
	}

	if (nullptr == Core->pRect)
	{
		strOutError = "Effect renderer core buffer creation failed: CVIBuffer_Rect";
		return nullptr;
	}

	if (nullptr == Core->pParticleBuffer)
	{
		strOutError = "Effect renderer core buffer creation failed: CVIBuffer_ParticleRect (2048 instances)";
		return nullptr;
	}

	const HRESULT WhiteTextureResult = Create_SolidTexture(pDevice.Get(), 0xffffffffu, Core->pWhiteTexture);

	if (FAILED(WhiteTextureResult))
	{
		strOutError = "Effect renderer core texture creation failed: white solid texture, HRESULT=" +
					  std::to_string(WhiteTextureResult);
		return nullptr;
	}

	const HRESULT BlackTextureResult = Create_SolidTexture(pDevice.Get(), 0xff000000u, Core->pBlackTexture);

	if (FAILED(BlackTextureResult))
	{
		strOutError = "Effect renderer core texture creation failed: black solid texture, HRESULT=" +
					  std::to_string(BlackTextureResult);
		return nullptr;
	}

	return Core;
}

shared_ptr<EFFECT_RENDERER_CORE> Acquire_RendererCore(
	const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext, string* pOutError)
{
	// 판단 1. 출력은 빌린 포인터이며 보관하지 않는다. 성공이면 이전 호출의 오류가 남지 않게 비운다.
	if (nullptr != pOutError)
	{
		pOutError->clear();
	}

	if (nullptr == pDevice || nullptr == pContext)
	{
		if (nullptr != pOutError)
		{
			*pOutError = "Effect renderer core requires a device and context.";
		}

		return nullptr;
	}

	{
		const scoped_lock Lock(g_EffectRenderCacheMutex);
		const auto Existing = g_EffectRendererCores.find(pDevice.Get());

		// 판단 2. Existing가 g_EffectRendererCores의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (Existing != g_EffectRendererCores.end())
		{
			return Existing->second;
		}

		const auto Failure = g_EffectRendererCoreFailures.find(pDevice.Get());

		if (Failure != g_EffectRendererCoreFailures.end())
		{
			// 판단 3. 다음 Effect도 같은 device의 최초 실패 원인을 전달하며 재생성을 반복하지 않는다.
			if (nullptr != pOutError)
			{
				*pOutError = Failure->second;
			}

			return nullptr;
		}
	}

	/* Shader and buffer construction can perform file I/O and device work.
           Keep that work outside the cache lock so probes and an already-built
           core never wait behind a cold first-use candidate.  The dedicated cold
           build lock prevents duplicate candidates and makes a failed CSO closure
           a single root failure for this device instead of retrying six shaders for
           every Product target. */
	const scoped_lock BuildLock(g_EffectRendererCoreBuildMutex);
	{
		const scoped_lock Lock(g_EffectRenderCacheMutex);
		const auto Existing = g_EffectRendererCores.find(pDevice.Get());

		if (Existing != g_EffectRendererCores.end())
		{
			return Existing->second;
		}

		const auto Failure = g_EffectRendererCoreFailures.find(pDevice.Get());

		if (Failure != g_EffectRendererCoreFailures.end())
		{
			// 판단 4. 다음 Effect도 같은 device의 최초 실패 원인을 전달하며 재생성을 반복하지 않는다.
			if (nullptr != pOutError)
			{
				*pOutError = Failure->second;
			}

			return nullptr;
		}
	}
	const auto CoreBuildStarted = std::chrono::steady_clock::now();
	string strBuildError;
	shared_ptr<EFFECT_RENDERER_CORE> Staged = Build_RendererCore(pDevice, pContext, strBuildError);
	const uint64_t iCoreBuildMicroseconds = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - CoreBuildStarted)
			.count());

	const scoped_lock Lock(g_EffectRenderCacheMutex);
	g_EffectRenderPrewarmProbe.iCoreBuildMaximumMicroseconds =
		(std::max)(g_EffectRenderPrewarmProbe.iCoreBuildMaximumMicroseconds, iCoreBuildMicroseconds);

	const auto Existing = g_EffectRendererCores.find(pDevice.Get());

	if (Existing != g_EffectRendererCores.end())
	{
		return Existing->second;
	}

	if (nullptr == Staged)
	{
		if (strBuildError.empty())
		{
			strBuildError = "Effect renderer compiled-shader core build failed.";
		}

		const auto Failure = g_EffectRendererCoreFailures.emplace(pDevice.Get(), std::move(strBuildError)).first;

		if (nullptr != pOutError)
		{
			*pOutError = Failure->second;
		}

		++g_EffectRenderPrewarmProbe.iCoreBuildFailureCount;
		return nullptr;
	}

	const auto [Inserted, bInserted] = g_EffectRendererCores.emplace(pDevice.Get(), std::move(Staged));

	if (!bInserted)
	{
		if (nullptr != pOutError)
		{
			*pOutError = "Effect renderer core cache insertion failed.";
		}

		return nullptr;
	}

	++g_EffectRenderPrewarmProbe.iCoreBuildCount;
	++g_EffectRenderPrewarmProbe.iMutableInstanceBufferBuildCount;

	return Inserted->second;
}
NS_END
