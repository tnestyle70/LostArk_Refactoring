#include "EffectV2_Object.h"
#include "Client_StdDefines.h"
#include "EffectFailureDiagnostic.h"
#include "Engine_VertexTypes.h"
#include "BinaryAsset/ModelDecoderRegistry.h"
#include "GameInstance.h"
#include "Model.h"
#include "ActorObject.h"
#include "Part_Body.h"
#include "RuntimeAssetRoot.h"
#include "Transform.h"
#include "Valtan.h"
#include "Shader.h"
#include "VIBuffer_Rect.h"
#include "DirectXTK/DDSTextureLoader.h"
#include "DirectXTK/WICTextureLoader.h"
#include <cstring>

static constexpr const char* TEXTURE_CONSTANTS[] = {
	"g_BaseTexture", "g_NoiseTexture", "g_MaskTexture", "g_EmissiveTexture", "g_DissolveTexture"};
static constexpr const char* TEXTURE_FLAG_CONSTANTS[] = {
	"g_HasBase", "g_HasNoise", "g_HasMask", "g_HasEmissive", "g_HasDissolve"};
static constexpr uint32_t MAX_PARTICLE_CAPACITY = 2048u;
static constexpr uint32_t MAX_TRAIL_POINTS = 4096u;
static constexpr f32_t PI_F = 3.14159265358979f;

/* VTXMESH per-vertex stream (slot 0) plus the VTXEFFECT_PARTICLE
	   per-instance stream (slot 1) for instanced mesh particles. */
static constexpr D3D11_INPUT_ELEMENT_DESC MESH_PARTICLE_ELEMENTS[] = {
	{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
	{"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
	{"TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
	{"BINORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
	{"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
	{"WORLD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	{"WORLD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	{"WORLD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	{"WORLD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	{"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	{"DYNAMIC", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 80, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	{"UVTRANSFORM", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 96, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	{"UVTRANSFORM", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 112, D3D11_INPUT_PER_INSTANCE_DATA, 1},
	{"PARTICLEDATA", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 128, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
static constexpr uint32_t MESH_PARTICLE_NUM_ELEMENTS = 14u;

// 대표 호출 위치 · CEffectV2Object::Alpha_Envelope (fValue에 m_Params.fAlphaInEnd 전달)
// 입력 실수를 0~1 범위로 제한한다.
static f32_t Saturate(const f32_t fValue)
{
	return (std::min)(1.f, (std::max)(0.f, fValue));
}

// 대표 호출 위치 · CEffectV2Object::Update_Trail
// DirectX 벡터의 앞 세 성분을 float3 저장형으로 복사해 반환한다.
static float3_t To_Float3(const vector_t Value)
{
	float3_t vResult;

	XMStoreFloat3(&vResult, Value);

	return vResult;
}

// 대표 호출 위치 · CEffectV2Object::Spawn_Particle
// 방향 벡터를 단위 길이로 정규화한다. 계산 입력은 Value이다.
static bool_t Normalize_Safe(const vector_t Value, vector_t& OutNormalized)
{
	const f32_t fLengthSq = XMVectorGetX(XMVector3LengthSq(Value));

	// 판단 1. fLengthSq가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (fLengthSq <= 1e-12f || !std::isfinite(fLengthSq))
	{
		return false;
	}

	OutNormalized = XMVector3Normalize(Value);

	return true;
}

// 직접 호출 · CEffectV2Object::Advance_ParticleClock
// bLerp 조건이 꺼진 경우 vStart를 반환한다.

float3_t Client::CEffectV2Object::LERP_FLOAT3::Evaluate(const f32_t fLifeRatio) const
{
	if (!bLerp)
	{
		return vStart;
	}

	float3_t vResult;

	XMStoreFloat3(&vResult, XMVectorLerp(XMLoadFloat3(&vStart), XMLoadFloat3(&vEnd), fLifeRatio));

	return vResult;
}

NS_BEGIN(Client)
// V2 이펙트의 월드 피벗을 처음에 단위 행렬로 설정한다.
CEffectV2Object::CEffectV2Object(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CGameObject(std::move(pDevice), std::move(pContext))
{
	XMStoreFloat4x4(&m_PivotWorld, XMMatrixIdentity());
}

CEffectV2Object::~CEffectV2Object()
{
	Release_ParticleBuffer(m_pParticleBuffer);
}

// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
HRESULT CEffectV2Object::Initialize_Prototype()
{
	return S_OK;
}
NS_END

string Client::CEffectV2Object::s_strLastError;

NS_BEGIN(Client)
// Load_Texture에 strAssetId, true, pView를 인자로 전달한다.
HRESULT CEffectV2Object::Reload_ColorTextures()
{
	HRESULT hResult = S_OK;

	for (size_t iInput = 0u; iInput < m_Textures.size(); ++iInput)
	{
		if (!Is_ColorInput(static_cast<TEXTURE_INPUT>(iInput)))
		{
			continue;
		}

		const string& strAssetId = m_CreationDesc.TextureAssetIds[iInput];

		// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (strAssetId.empty())
		{
			continue;
		}

		ComPtr<ID3D11ShaderResourceView> pView;

		if (FAILED(Load_Texture(strAssetId, true, pView)))
		{
			hResult = E_FAIL;
			continue;
		}

		m_Textures[iInput] = std::move(pView);
	}

	for (PART& Part : m_Parts)
	{
		if (Part.strBaseAssetId.empty())
		{
			continue;
		}

		ComPtr<ID3D11ShaderResourceView> pView;

		if (FAILED(Load_Texture(Part.strBaseAssetId, true, pView)))
		{
			hResult = E_FAIL;
			continue;
		}

		Part.pBaseView = std::move(pView);
	}

	return hResult;
}

// 호출 위치 · CEffectV2Object::Ready_Textures
// m_pDevice, strAssetId, bColorTexture && m_Params.bColorTexturesSRGB를 Acquire_Texture에 넘긴다.
HRESULT CEffectV2Object::Load_Texture(
	const string& strAssetId, const bool_t bColorTexture, ComPtr<ID3D11ShaderResourceView>& OutView)
{
	return Acquire_Texture(m_pDevice, strAssetId, bColorTexture && m_Params.bColorTexturesSRGB, OutView);
}

// Clone이 전달한 설정을 인스턴스에 복사한다. 준비 실패 시 Clone이 이 객체를 폐기하므로 다음 프레임에 등록되지 않는다.
HRESULT CEffectV2Object::Initialize(void* pArg)
{
	s_strLastError.clear();

	if (nullptr == pArg)
	{
		return Fail_Initialize("Preview desc is null.");
	}

	if (FAILED(__super::Initialize(pArg)))
	{
		return Fail_Initialize("Transform component creation failed.");
	}

	const DESC& Desc = *static_cast<const DESC*>(pArg);

	m_CreationDesc = Desc;
	m_eShape = Desc.eShape;
	m_Params = Desc.Params;

	if (!std::isfinite(m_Params.fSceneBloomScale) || m_Params.fSceneBloomScale < 0.f || m_Params.fSceneBloomScale > 1.f)
	{
		return Fail_Initialize("Scene bloom scale must be in [0,1].");
	}

	m_PivotWorld = Desc.PivotWorld;

	if (FAILED(Ready_Components(Desc)))
	{
		return E_FAIL;
	}

	// 최초 포즈와 월드 행렬은 모델과 텍스처를 모두 준비한 뒤 확정한다.
	Sync_Animation(true);
	m_strStatus = "Ready";
	Apply_Transform();

	return S_OK;
}

// 판단 1. 모델을 읽어야 스킨 여부와 입자 정점 형식이 정해진다. 이 순서로 셰이더 입력 배치를 선택한다.
HRESULT CEffectV2Object::Ready_Components(const DESC& Desc)
{
	if (FAILED(Ready_Geometry(Desc)))
	{
		return E_FAIL;
	}

	string strError;

	if (FAILED(
			Acquire_ShapeShader(m_pDevice, m_pContext, m_eShape, m_bSkinned, Is_MeshParticle(), m_pShader, strError)))
	{
		return Fail_Initialize(strError);
	}

	// 판단 2. 화면 후처리는 셰이더를 직접 갖지 않아도 오버레이용 텍스처가 필요할 수 있다.
	return Ready_Textures(Desc);
}

// 같은 사각형을 쓰는 스프라이트와 데칼은 버퍼를 공유한다. 매 프레임 내용이 바뀌는 입자와 궤적은 별도 공간을 쓴다.
HRESULT CEffectV2Object::Ready_Geometry(const DESC& Desc)
{
	string strError;

	switch (m_eShape)
	{
	case SHAPE::MESH:
		if (FAILED(Acquire_Model(m_pDevice, m_pContext, Desc.strMeshAssetId, m_pModel, m_bSkinned, strError)))
		{
			return Fail_Initialize(strError);
		}
		m_Parts.assign(m_pModel->Get_NumMeshes(), PART{});
		if (m_bSkinned && !Desc.bParamsAuthored)
		{
			m_Params.fMeshPreScale = 0.0001f;
		}
		break;
	case SHAPE::SPRITE:
	case SHAPE::DECAL:
		if (FAILED(Acquire_SharedRect(m_pDevice, m_pContext, m_pRect)))
		{
			return Fail_Initialize("Rect buffer creation failed.");
		}
		break;
	case SHAPE::PARTICLE:
	{
		const uint32_t iCapacity = (std::min)(MAX_PARTICLE_CAPACITY, (std::max)(1u, m_Params.Particle.iMaxParticles));

		if (!Desc.strMeshAssetId.empty())
		{
			if (FAILED(Acquire_Model(m_pDevice, m_pContext, Desc.strMeshAssetId, m_pModel, m_bSkinned, strError)))
			{
				return Fail_Initialize(strError);
			}

			if (m_bSkinned)
			{
				return Fail_Initialize("Mesh particles need a static (non-skinned) WModel.");
			}
		}
		else if (FAILED(Acquire_ParticleBuffer(m_pDevice, m_pContext, iCapacity, m_pParticleBuffer)))
		{
			return Fail_Initialize("Particle buffer creation failed.");
		}

		m_Particles.reserve(iCapacity);
		m_ParticleInstances.reserve(iCapacity);
		m_iRandomState = (std::max)(1u, m_Params.Particle.iRandomSeed);
		break;
	}
	case SHAPE::TRAIL:
	{
		const uint32_t iMaxPoints = (std::min)(MAX_TRAIL_POINTS, (std::max)(2u, m_Params.Trail.iMaxPoints));
		unique_ptr<Engine::CVIBuffer_DynamicTrail> Buffer =
			Engine::CVIBuffer_DynamicTrail::Create(m_pDevice, m_pContext, iMaxPoints);

		if (nullptr == Buffer)
		{
			return Fail_Initialize("Trail buffer creation failed.");
		}

		m_pTrailBuffer = std::move(Buffer);
		m_iTrailBufferPoints = iMaxPoints;
		break;
	}
	case SHAPE::SCREEN_POST:
		break;
	default:
		return Fail_Initialize("Unknown effect shape.");
	}

	return S_OK;
}

// 색상 입력만 sRGB 설정을 따른다. 입력이 없는 슬롯은 그리기 직전 존재 플래그로 구별한다.
HRESULT CEffectV2Object::Ready_Textures(const DESC& Desc)
{
	for (size_t iInput = 0u; iInput < m_Textures.size(); ++iInput)
	{
		const string& strAssetId = Desc.TextureAssetIds[iInput];

		// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (strAssetId.empty())
		{
			continue;
		}

		if (FAILED(Load_Texture(strAssetId, Is_ColorInput(static_cast<TEXTURE_INPUT>(iInput)), m_Textures[iInput])))
		{
			return Fail_Initialize("Texture load failed: " + strAssetId);
		}
	}

	if (SHAPE::SCREEN_POST == m_eShape && SCREEN_POST_PROFILE::TEXTURED_OVERLAY == m_Params.ScreenPost.eProfile &&
		!Has_Texture(TEXTURE_INPUT::BASE))
	{
		return Fail_Initialize("Textured screen overlay requires a Base texture.");
	}

	return S_OK;
}

// Clone 실패 후에도 호출자가 이유를 조회할 수 있도록 인스턴스와 마지막 생성 진단에 같은 문구를 남긴다.
HRESULT CEffectV2Object::Fail_Initialize(string strReason)
{
	m_strStatus = std::move(strReason);
	s_strLastError = m_strStatus;

	return E_FAIL;
}
NS_END

NS_BEGIN(EffectV2ObjectPrivate)
// EffectV2_Object.cpp의 CEffectV2Object::Acquire_Model에서 bSkinned·pPrototype 필드에 값을 기록한다.
// EffectV2_Object.cpp의 CEffectV2Object::Acquire_Model에서 bSkinned 값을 읽는다.
struct MODEL_CACHE_ENTRY final
{
	shared_ptr<Engine::CModel> pPrototype;
	bool_t bSkinned = false;
};
unordered_map<string, MODEL_CACHE_ENTRY> g_ModelCache;
map<wstring_t, shared_ptr<Engine::CShader>> g_ShaderCache;
unordered_map<string, ComPtr<ID3D11ShaderResourceView>> g_TextureCache;
shared_ptr<Engine::CVIBuffer_Rect> g_SharedRect;
/* Free list keyed by rounded capacity. Only the main thread spawns and
	   destroys CEffectV2Object, so the pool needs no lock; the loader-thread
	   Prewarm path never touches it. */
constexpr uint32_t PARTICLE_POOL_MIN_CAPACITY = 64u;
constexpr size_t PARTICLE_POOL_MAX_PER_BUCKET = 64u;
map<uint32_t, vector<shared_ptr<Engine::CVIBuffer_ParticleRect>>> g_ParticleBufferPool;

/* Round an authored maxParticles up to a power-of-two bucket so that
	   64/100/128 all reuse the same 128-slot buffers. Capacity only ever
	   grows to MAX_PARTICLE_CAPACITY. */
// 호출 위치 · CEffectV2Object::Acquire_ParticleBuffer (반환값을 iCapacity에 저장)
// 최소 파티클 풀 크기에서 필요한 용량까지 증가시키되 최대 파티클 용량을 넘지 않게 한다.
uint32_t Round_ParticleCapacity(const uint32_t iRequired)
{
	uint32_t iCapacity = PARTICLE_POOL_MIN_CAPACITY;

	// 판단 1. 요청량에 도달할 때까지 용량을 두 배씩 늘린다. 반복 조건에 있는 상한이 풀을 계속 키우는 것을 막는다.
	while (iCapacity < iRequired && iCapacity < MAX_PARTICLE_CAPACITY)
	{
		iCapacity <<= 1u;
	}

	return (std::min)(iCapacity, MAX_PARTICLE_CAPACITY);
}
NS_END

using namespace EffectV2ObjectPrivate;

NS_BEGIN(Client)

void CEffectV2Object::Set_PlaybackPaused(bool_t bPaused)
{
	m_bPlaybackPaused = bPaused;
}

void CEffectV2Object::Set_DissolveOutRange(f32_t fStart, f32_t fEnd)
{
	m_fOccurrenceDissolveStart = fStart;
	m_fOccurrenceDissolveEnd = fEnd;
}

// 메시 파티클·스키닝 등 이펙트 형태를 확인해 실제 재생 전 필요한 렌더 자원을 준비한다.
HRESULT CEffectV2Object::Prewarm(
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const DESC& Desc,
	string& strOutError)
{
	bool_t bSkinned = false;
	const bool_t bMeshParticle = SHAPE::PARTICLE == Desc.eShape && !Desc.strMeshAssetId.empty();

	if (SHAPE::MESH == Desc.eShape || bMeshParticle)
	{
		shared_ptr<Engine::CModel> pModel;

		if (FAILED(Acquire_Model(pDevice, pContext, Desc.strMeshAssetId, pModel, bSkinned, strOutError)))
		{
			return E_FAIL;
		}

		if (bMeshParticle && bSkinned)
		{
			strOutError = "Mesh particles need a static (non-skinned) WModel.";
			return E_FAIL;
		}
	}

	shared_ptr<Engine::CShader> pShader;

	if (FAILED(Acquire_ShapeShader(pDevice, pContext, Desc.eShape, bSkinned, bMeshParticle, pShader, strOutError)))
	{
		return E_FAIL;
	}

	for (size_t iInput = 0u; iInput < Desc.TextureAssetIds.size(); ++iInput)
	{
		const string& strAssetId = Desc.TextureAssetIds[iInput];

		// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (strAssetId.empty())
		{
			continue;
		}

		ComPtr<ID3D11ShaderResourceView> pView;
		const bool_t bSRGB = Desc.Params.bColorTexturesSRGB && Is_ColorInput(static_cast<TEXTURE_INPUT>(iInput));

		if (FAILED(Acquire_Texture(pDevice, strAssetId, bSRGB, pView)))
		{
			strOutError = "Texture load failed: " + strAssetId;
			return E_FAIL;
		}
	}

	return S_OK;
}

// g_ModelCache, g_ShaderCache, g_TextureCache에 보관한 항목을 비운다. g_SharedRect의 참조를 해제한다.
void CEffectV2Object::Clear_ResourceCache()
{
	g_ModelCache.clear();
	g_ShaderCache.clear();
	g_TextureCache.clear();
	g_SharedRect.reset();
	g_ParticleBufferPool.clear();
}

// pClone가 null인 경우 E_FAIL로 실패한다. pClone 값을 인자 OutModel에 기록한다. CRuntimeAssetRoot가 관리하는 상태의 조회를 Resolve에 맡긴다.
HRESULT CEffectV2Object::Acquire_Model(
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const string& strAssetId,
	shared_ptr<Engine::CModel>& OutModel,
	bool_t& bOutSkinned,
	string& strOutError)
{
	auto Found = g_ModelCache.find(strAssetId);

	// 판단 1. g_ModelCache의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 Entry.pPrototype에 std::move(Model) 값을 저장한다.
	if (Found == g_ModelCache.end())
	{
		const std::filesystem::path MeshPath = CRuntimeAssetRoot::Resolve(std::filesystem::path(strAssetId));

		if (MeshPath.empty() || !std::filesystem::is_regular_file(MeshPath))
		{
			strOutError = "Mesh asset is missing: " + strAssetId;
			return E_FAIL;
		}

		MODEL_CACHE_ENTRY Entry;
		unique_ptr<Engine::CModel> Model =
			Engine::CModel::Create(pDevice, pContext, MODEL::NONANIM, MeshPath.string().c_str(), XMMatrixIdentity());

		if (nullptr == Model)
		{
			Model =
				Engine::CModel::Create(pDevice, pContext, MODEL::ANIM, MeshPath.string().c_str(), XMMatrixIdentity());
			Entry.bSkinned = nullptr != Model;
		}

		if (nullptr == Model)
		{
			strOutError =
				"Mesh load failed: " + strAssetId + " | " + CModelDecoderRegistry::Get().Get_LastReport().error;
			return E_FAIL;
		}

		Entry.pPrototype = std::move(Model);
		Found = g_ModelCache.emplace(strAssetId, std::move(Entry)).first;
	}

	const shared_ptr<Engine::CModel> pClone =
		std::static_pointer_cast<Engine::CModel>(Found->second.pPrototype->Clone(nullptr));

	if (nullptr == pClone)
	{
		strOutError = "Mesh clone failed: " + strAssetId;
		return E_FAIL;
	}

	OutModel = pClone;
	bOutSkinned = Found->second.bSkinned;

	return S_OK;
}

// 호출 위치 · CEffectV2Object::Acquire_ShapeShader
// 셰이더 파일 경로별 캐시를 조회해 같은 파일의 셰이더를 재사용하고 필요할 때만 준비한다.
HRESULT CEffectV2Object::Acquire_Shader(
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const wstring_t& strFilePath,
	const D3D11_INPUT_ELEMENT_DESC* pElements,
	const uint32_t iNumElements,
	shared_ptr<Engine::CShader>& OutShader)
{
	auto Found = g_ShaderCache.find(strFilePath);

	if (Found == g_ShaderCache.end())
	{
		unique_ptr<Engine::CShader> Shader =
			Engine::CShader::Create(pDevice, pContext, strFilePath.c_str(), pElements, iNumElements);

		if (nullptr == Shader)
		{
			return E_FAIL;
		}

		Found = g_ShaderCache.emplace(strFilePath, std::move(Shader)).first;
	}

	OutShader = Found->second;

	return S_OK;
}

// 호출 위치 · CEffectV2Object::Ready_Components
// 해당 검증에서 처리를 중단할 때 strOutError에 “Effect v2 shader compile failed: Shader_EffectMeshParticleV2.hlsl”를 기록하고 해당 요청을 종료한다.
HRESULT CEffectV2Object::Acquire_ShapeShader(
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const SHAPE eShape,
	const bool_t bSkinned,
	const bool_t bMeshParticle,
	shared_ptr<Engine::CShader>& OutShader,
	string& strOutError)
{
	const wchar_t* pFile = nullptr;
	const D3D11_INPUT_ELEMENT_DESC* pElements = nullptr;
	uint32_t iNumElements = 0u;

	// 판단 1. 메시 입자는 스프라이트 입자와 셰이더·정점 배열이 다르다. 일반 형상 선택에 앞서 메시 입자용 입력을 준비하고, 스킨 모델은 본 가중치가 있는 정점 형식을 선택한다.
	if (SHAPE::PARTICLE == eShape && bMeshParticle)
	{
		pFile = TEXT("../Bin/ShaderFiles/Shader_EffectMeshParticleV2.hlsl");
		pElements = MESH_PARTICLE_ELEMENTS;
		iNumElements = MESH_PARTICLE_NUM_ELEMENTS;

		if (FAILED(Acquire_Shader(pDevice, pContext, pFile, pElements, iNumElements, OutShader)))
		{
			strOutError = "Effect v2 shader compile failed: Shader_EffectMeshParticleV2.hlsl";
			return E_FAIL;
		}

		return S_OK;
	}

	switch (eShape)
	{
	case SHAPE::MESH:
		pFile = bSkinned ? TEXT("../Bin/ShaderFiles/Shader_EffectAnimMeshV2.hlsl")
						 : TEXT("../Bin/ShaderFiles/Shader_EffectMeshV2.hlsl");
		pElements = bSkinned ? VTXANIMMESH::Elements : VTXMESH::Elements;
		iNumElements = bSkinned ? VTXANIMMESH::iNumElements : VTXMESH::iNumElements;
		break;
	case SHAPE::SPRITE:
		pFile = TEXT("../Bin/ShaderFiles/Shader_EffectRectV2.hlsl");
		pElements = VTXTEX::Elements;
		iNumElements = VTXTEX::iNumElements;
		break;
	case SHAPE::PARTICLE:
		pFile = TEXT("../Bin/ShaderFiles/Shader_EffectParticleV2.hlsl");
		pElements = Engine::VTXEFFECT_PARTICLE::Elements;
		iNumElements = Engine::VTXEFFECT_PARTICLE::iNumElements;
		break;
	case SHAPE::DECAL:
		pFile = TEXT("../Bin/ShaderFiles/Shader_EffectDecalV2.hlsl");
		pElements = VTXTEX::Elements;
		iNumElements = VTXTEX::iNumElements;
		break;
	case SHAPE::TRAIL:
		pFile = TEXT("../Bin/ShaderFiles/Shader_EffectTrailV2.hlsl");
		pElements = Engine::VTXEFFECT_TRAIL::Elements;
		iNumElements = Engine::VTXEFFECT_TRAIL::iNumElements;
		break;
	case SHAPE::SCREEN_POST:
		OutShader.reset();
		return S_OK;
	default:
		strOutError = "Unknown effect shape.";
		return E_FAIL;
	}

	if (FAILED(Acquire_Shader(pDevice, pContext, pFile, pElements, iNumElements, OutShader)))
	{
		strOutError = "Effect v2 shader compile failed: " + std::filesystem::path(pFile).filename().string();
		return E_FAIL;
	}

	return S_OK;
}

// 호출 위치 · CEffectV2Object::Load_Texture
HRESULT CEffectV2Object::Acquire_Texture(
	const ComPtr<ID3D11Device>& pDevice,
	const string& strAssetId,
	const bool_t bSRGB,
	ComPtr<ID3D11ShaderResourceView>& OutView)
{
	// 판단 1. 에셋 ID와 sRGB 여부를 함께 캐시 키로 사용한다. 캐시가 없으면 실제 파일에서 셰이더 리소스 뷰를 준비하고, 성공한 뷰를 OutView로 전달한다.
	const string strCacheKey = strAssetId + (bSRGB ? "|srgb" : "|linear");
	auto Found = g_TextureCache.find(strCacheKey);

	if (Found == g_TextureCache.end())
	{
		const std::filesystem::path Path = CRuntimeAssetRoot::Resolve(std::filesystem::path(strAssetId));

		if (Path.empty() || !std::filesystem::is_regular_file(Path))
		{
			return E_FAIL;
		}

		ComPtr<ID3D11ShaderResourceView> pView;

		// Screen overlays can reference PNGs; keep both decoders on the same color policy.
		const bool_t bDDS = 0 == _wcsicmp(Path.extension().c_str(), L".dds");
		const HRESULT hResult = bDDS ? DirectX::CreateDDSTextureFromFileEx(
										   pDevice.Get(),
										   Path.c_str(),
										   0u,
										   D3D11_USAGE_DEFAULT,
										   D3D11_BIND_SHADER_RESOURCE,
										   0u,
										   0u,
										   bSRGB ? DirectX::DDS_LOADER_FORCE_SRGB : DirectX::DDS_LOADER_IGNORE_SRGB,
										   nullptr,
										   &pView)
									 : DirectX::CreateWICTextureFromFileEx(
										   pDevice.Get(),
										   Path.c_str(),
										   0u,
										   D3D11_USAGE_DEFAULT,
										   D3D11_BIND_SHADER_RESOURCE,
										   0u,
										   0u,
										   bSRGB ? DirectX::WIC_LOADER_FORCE_SRGB : DirectX::WIC_LOADER_IGNORE_SRGB,
										   nullptr,
										   &pView);

		if (FAILED(hResult))
		{
			return hResult;
		}

		Found = g_TextureCache.emplace(strCacheKey, std::move(pView)).first;
	}

	OutView = Found->second;

	return S_OK;
}

// g_SharedRect 값을 인자 OutRect에 기록한다.
HRESULT CEffectV2Object::Acquire_SharedRect(
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	shared_ptr<Engine::CVIBuffer_Rect>& OutRect)
{
	if (nullptr == g_SharedRect)
	{
		unique_ptr<Engine::CVIBuffer_Rect> Rect = Engine::CVIBuffer_Rect::Create(pDevice, pContext);

		if (nullptr == Rect)
		{
			return E_FAIL;
		}

		g_SharedRect = std::move(Rect);
	}

	OutRect = g_SharedRect;

	return S_OK;
}

// 호출 위치 · CEffectV2Object::Ready_Geometry
// 입력 pContext로 임시 결과 Buffer를 구성한다. 검증에 성공했을 때 완성한 값을 OutBuffer로 옮긴다.
HRESULT CEffectV2Object::Acquire_ParticleBuffer(
	const ComPtr<ID3D11Device>& pDevice,
	const ComPtr<ID3D11DeviceContext>& pContext,
	const uint32_t iRequiredCapacity,
	shared_ptr<Engine::CVIBuffer_ParticleRect>& OutBuffer)
{
	const uint32_t iCapacity = Round_ParticleCapacity(iRequiredCapacity);

	if (nullptr != OutBuffer && OutBuffer->Get_Capacity() >= iCapacity)
	{
		return S_OK;
	}

	Release_ParticleBuffer(OutBuffer);
	vector<shared_ptr<Engine::CVIBuffer_ParticleRect>>& Bucket = g_ParticleBufferPool[iCapacity];

	// 판단 1. Bucket에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!Bucket.empty())
	{
		OutBuffer = std::move(Bucket.back());
		Bucket.pop_back();
		return S_OK;
	}

	unique_ptr<Engine::CVIBuffer_ParticleRect> Buffer =
		Engine::CVIBuffer_ParticleRect::Create(pDevice, pContext, iCapacity);

	if (nullptr == Buffer)
	{
		return E_FAIL;
	}

	OutBuffer = std::move(Buffer);

	return S_OK;
}

// Buffer가 null인 경우 이 단계에서 반환한다. Buffer를 초기화해 이 객체가 보유한 값을 해제한다.
void CEffectV2Object::Release_ParticleBuffer(shared_ptr<Engine::CVIBuffer_ParticleRect>& Buffer)
{
	// 판단 1. Buffer의 멤버 Get_Capacity에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Buffer)
	{
		return;
	}

	/* Only the sole owner may hand a buffer back; a buffer that another
	   holder still references would otherwise be drawn by two objects. */
	if (1 == Buffer.use_count())
	{
		vector<shared_ptr<Engine::CVIBuffer_ParticleRect>>& Bucket = g_ParticleBufferPool[Buffer->Get_Capacity()];

		if (Bucket.size() < PARTICLE_POOL_MAX_PER_BUCKET)
		{
			Bucket.push_back(std::move(Buffer));
		}
	}

	Buffer.reset();
}

// 직접 호출 · CEffect_Tool_V2::Render_DraftDetail(Effect_Tool_V2.cpp)
// iIndex를 m_pModel->Get_MaterialName에 넘긴다.
const string& CEffectV2Object::Part_Name(const uint32_t iIndex) const
{
	static const string strEmpty;

	// 판단 1. m_pModel의 멤버 Get_MaterialName에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pModel || iIndex >= m_Parts.size())
	{
		return strEmpty;
	}

	return m_pModel->Get_MaterialName(iIndex);
}

void CEffectV2Object::Set_PivotSampler(PIVOT_SAMPLER Sampler)
{
	m_PivotSampler = std::move(Sampler);
}

// 호출 위치 · CEffectV2Object::Seek_ElapsedSeconds
// fElapsedSeconds가 유한하지 않은 경우 또는 fElapsedSeconds 값이 0.f 미만인 경우 false를 반환한다. false 값을 m_bPlaybackPaused에 기록한다.
bool_t CEffectV2Object::Sample_ElapsedSeconds(const f32_t fElapsedSeconds)
{
	// 판단 1. fElapsedSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fElapsedSeconds) || fElapsedSeconds < 0.f)
	{
		return false;
	}

	if (static_cast<double>(fElapsedSeconds) + 0.000001 < m_dElapsedSeconds)
	{
		Restart();
	}

	const bool_t bWasPaused = m_bPlaybackPaused;

	m_bPlaybackPaused = false;
	Update(0.f); // Consume the clone guard; a zero-time burst belongs at birth 0.
	const double Remaining = static_cast<double>(fElapsedSeconds) - m_dElapsedSeconds;

	if (SHAPE::PARTICLE == m_eShape)
	{
		if (Remaining > 0.0)
		{
			Update(static_cast<f32_t>(Remaining));
		}
	}
	else
	{
		double Rest = Remaining;

		while (Rest > 0.0 && !m_bFinished)
		{
			const f32_t Step = static_cast<f32_t>((std::min)(1.0 / 60.0, Rest));

			Update(Step);
			Rest -= static_cast<double>(Step);
		}
	}

	m_bPlaybackPaused = bWasPaused;

	return !m_bPivotSampleFailed;
}

// m_Params.fLifetime 값이 0.f 이하인 경우 0을 반환한다.
f32_t CEffectV2Object::Life_Ratio() const
{
	// 판단 1. m_Params.fLifetime는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
	if (m_Params.fLifetime <= 0.f)
	{
		return 0.f;
	}

	return Saturate(m_fTime / m_Params.fLifetime);
}

// m_Params.fLifetime 값이 0.f 이하인 경우 0을 반환한다.
f32_t CEffectV2Object::Dissolve_Amount() const
{
	if (m_Params.fLifetime <= 0.f)
	{
		return 0.f;
	}

	const f32_t fRatio = Life_Ratio();
	const f32_t fOccurrenceRatio =
		m_fFadeDurationSeconds > 0.f
			? Saturate((static_cast<f32_t>(m_dElapsedSeconds) - m_fFadeSourceStartSeconds) / m_fFadeDurationSeconds)
			: fRatio;
	const f32_t fInRatio = m_bOccurrenceFadeIn ? fOccurrenceRatio : fRatio;
	const f32_t fOutRatio = m_bOccurrenceFadeOut ? fOccurrenceRatio : fRatio;
	const f32_t fInEnd = Saturate(m_Params.fDissolveInEnd);

	if (0.f < fInEnd && fInRatio < fInEnd)
	{
		return Saturate(1.f - fInRatio / fInEnd);
	}

	const f32_t fStart =
		(std::max)(Saturate(m_fOccurrenceDissolveStart >= 0.f ? m_fOccurrenceDissolveStart : m_Params.fDissolveStart),
				   m_bOccurrenceFadeIn == m_bOccurrenceFadeOut ? fInEnd : 0.f);
	const f32_t fEnd = m_fOccurrenceDissolveEnd >= 0.f ? Saturate(m_fOccurrenceDissolveEnd) : 1.f;

	// 판단 1. 사라지기 시작하는 시각과 끝 시각이 같거나 뒤집히면 보간 구간의 폭이 없다. 이때는 나누지 않고 현재 시각이 경계를 지났는지로 결과를 정한다.
	if (fStart >= fEnd)
	{
		return fOutRatio >= fEnd && fEnd < 1.f ? 1.f : 0.f;
	}

	return Saturate((fOutRatio - fStart) / (fEnd - fStart));
}

// m_Params.fLifetime 값이 0.f 이하인 경우 1.f를 반환한다.
f32_t CEffectV2Object::Alpha_Envelope() const
{
	if (m_Params.fLifetime <= 0.f)
	{
		return 1.f;
	}

	const f32_t fRatio = Life_Ratio();
	const f32_t fOccurrenceRatio =
		m_fFadeDurationSeconds > 0.f
			? Saturate((static_cast<f32_t>(m_dElapsedSeconds) - m_fFadeSourceStartSeconds) / m_fFadeDurationSeconds)
			: fRatio;

	// 판단 1. 투명도 시작과 끝은 개별 발생의 페이드 또는 효과 전체 수명 시각을 따를 수 있다. 각각 자신의 시계 비율로 계산한 뒤 최종 알파를 제한한다.
	const f32_t fInRatio = m_bOccurrenceFadeIn ? fOccurrenceRatio : fRatio;
	const f32_t fOutRatio = m_bOccurrenceFadeOut ? fOccurrenceRatio : fRatio;
	f32_t fEnvelope = 1.f;
	const f32_t fInEnd = Saturate(m_Params.fAlphaInEnd);

	if (0.f < fInEnd && fInRatio < fInEnd)
	{
		fEnvelope = fInRatio / fInEnd;
	}

	const f32_t fOutStart =
		(std::max)(Saturate(m_Params.fAlphaOutStart), m_bOccurrenceFadeIn == m_bOccurrenceFadeOut ? fInEnd : 0.f);

	if (fOutStart < 1.f && fOutRatio > fOutStart)
	{
		fEnvelope = (std::min)(fEnvelope, (1.f - fOutRatio) / (1.f - fOutStart));
	}

	return Saturate(fEnvelope);
}

// m_Params.fLifetime 값이 0.f 이하인 경우 1.f를 반환한다.
f32_t CEffectV2Object::Scale_Envelope() const
{
	if (m_Params.fLifetime <= 0.f)
	{
		return 1.f;
	}

	const f32_t fRatio = Life_Ratio();
	f32_t fEnvelope = 1.f;
	const f32_t fInEnd = Saturate(m_Params.fScaleInEnd);

	// 판단 1. 크기가 커지는 구간과 줄어드는 구간을 수명 비율에서 분리한다. 각 구간 길이가 양수일 때만 보간해 폭이 0인 범위로 나누지 않는다.
	if (0.f < fInEnd && fRatio < fInEnd)
	{
		fEnvelope = fRatio / fInEnd;
	}

	const f32_t fOutStart = (std::max)(Saturate(m_Params.fScaleOutStart), fInEnd);

	if (fOutStart < 1.f && fRatio > fOutStart)
	{
		fEnvelope = (std::min)(fEnvelope, (1.f - fRatio) / (1.f - fOutStart));
	}

	return Saturate(fEnvelope);
}

void CEffectV2Object::Set_OccurrenceFadeClock(
	f32_t fSourceStartSeconds, f32_t fDurationSeconds, bool_t bOverrideIn, bool_t bOverrideOut)
{
	m_fFadeSourceStartSeconds = fSourceStartSeconds;
	m_fFadeDurationSeconds = fDurationSeconds;
	m_bOccurrenceFadeIn = bOverrideIn;
	m_bOccurrenceFadeOut = bOverrideOut;
}

bool_t& CEffectV2Object::Part_Visible(const uint32_t iIndex)
{
	return m_Parts[iIndex].bVisible;
}

// 직접 호출 · Spawn(EffectV2_Runtime.cpp)
// iIndex 값이 m_Parts.size() 이상인 경우 E_INVALIDARG를 반환한다. 입력 strAssetId와 true, pView를 Load_Texture에 전달한다.
HRESULT CEffectV2Object::Set_PartBase(const uint32_t iIndex, const string& strAssetId)
{
	// 판단 1. iIndex를 m_Parts의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iIndex >= m_Parts.size())
	{
		return E_INVALIDARG;
	}

	PART& Part = m_Parts[iIndex];

	if (strAssetId.empty())
	{
		Part.strBaseAssetId.clear();
		Part.pBaseView.Reset();
		return S_OK;
	}

	ComPtr<ID3D11ShaderResourceView> pView;

	// 판단 2. Load_Texture의 성공을 전제로 std::move이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
	if (FAILED(Load_Texture(strAssetId, true, pView)))
	{
		return E_FAIL;
	}

	Part.strBaseAssetId = strAssetId;
	Part.pBaseView = std::move(pView);

	return S_OK;
}

// m_bSkinned 조건이 꺼진 경우 또는 m_pModel가 null인 경우 0을 반환한다. m_pModel->Get_NumAnimations의 처리 결과를 호출자가 받는 반환값으로 전달한다.
uint32_t CEffectV2Object::Animation_Count() const
{
	// 판단 1. m_pModel의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_bSkinned || nullptr == m_pModel)
	{
		return 0u;
	}

	return m_pModel->Get_NumAnimations();
}

// 직접 호출 · Spawn(EffectV2_Runtime.cpp)
// iIndex 값이 Animation_Count() 이상인 경우 nullptr를 반환한다. iIndex를 m_pModel->Get_AnimationName에 전달하고 이 단계의 결과를 호출자에게 반환한다.
const char_t* CEffectV2Object::Animation_Name(const uint32_t iIndex) const
{
	if (iIndex >= Animation_Count())
	{
		return nullptr;
	}

	return m_pModel->Get_AnimationName(iIndex);
}

// 직접 호출 · CEffect_Tool_V2::Render_DraftDetail(Effect_Tool_V2.cpp)
// iIndex 값이 Animation_Count() 이상인 경우 0을 반환한다. 입력 iIndex를 m_pModel->Get_AnimationTickPerSecond에 전달한다.
f32_t CEffectV2Object::Animation_DurationSeconds(const uint32_t iIndex) const
{
	if (iIndex >= Animation_Count())
	{
		return 0.f;
	}

	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;
	const f32_t fTickPerSecond = m_pModel->Get_AnimationTickPerSecond(iIndex);

	// 판단 1. fTickPerSecond는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
	if (fTickPerSecond <= 0.f || !m_pModel->Get_AnimationProgress(iIndex, fPosition, fDuration))
	{
		return 0.f;
	}

	return fDuration / fTickPerSecond;
}

// iIndex 값이 Animation_Count() 이상인 경우 false를 반환한다. m_pModel->Get_AnimationTickPerSecond에 iIndex를 인자로 전달한다.
bool_t CEffectV2Object::Animation_Progress(f32_t& fOutSeconds, f32_t& fOutDurationSeconds) const
{
	const uint32_t iIndex = m_Params.iAnimationIndex;

	if (iIndex >= Animation_Count())
	{
		return false;
	}

	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;
	const f32_t fTickPerSecond = m_pModel->Get_AnimationTickPerSecond(iIndex);

	// 판단 1. fTickPerSecond는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
	if (fTickPerSecond <= 0.f || !m_pModel->Get_AnimationProgress(iIndex, fPosition, fDuration))
	{
		return false;
	}

	fOutSeconds = fPosition / fTickPerSecond;
	fOutDurationSeconds = fDuration / fTickPerSecond;

	return true;
}

void CEffectV2Object::Set_Hidden(const bool_t bHidden)
{
	m_bHidden = bHidden;
}

// false 값을 m_bFinished에 기록한다. 0.f 값을 m_fTime에 대응시켜 기록한다.
void CEffectV2Object::Restart()
{
	m_fTime = 0.f;
	m_vDisplacement = {0.f, 0.f, 0.f};
	m_bFinished = false;
	m_bEmissionStopped = false;
	m_Particles.clear();
	m_dSpawnAccumulator = 0.0;
	m_dElapsedSeconds = 0.0;
	m_dParticleSeconds = 0.0;
	m_dParticleCycleSeconds = 0.0;
	m_dParticleRemainder = 0.0;

	if (m_bPivotSampleFailed)
	{
		m_strStatus.clear();
	}

	m_bPivotSampleFailed = false;
	m_bBurstPending = true;
	m_iRandomState = (std::max)(1u, m_Params.Particle.iRandomSeed);
	m_TrailPoints.clear();
	m_fTrailSampleAccumulator = 0.f;
	m_fTrailCumulativeDistance = 0.f;
	Sync_Animation(true);
}

// 직접 호출 · CEffectV2Runtime::Rebuild_GroupPlacement(EffectV2_Runtime.cpp)
// fElapsedSeconds가 유한하지 않은 경우 또는 fElapsedSeconds 값이 0.f 미만인 경우 이 단계에서 반환한다. 입력 fElapsedSeconds를 Sample_ElapsedSeconds에 전달한다.
void CEffectV2Object::Seek_ElapsedSeconds(const f32_t fElapsedSeconds)
{
	if (!std::isfinite(fElapsedSeconds) || fElapsedSeconds < 0.f)
	{
		return;
	}

	Restart();
	(void)Sample_ElapsedSeconds(fElapsedSeconds);
}

// 호출 위치 · CEffectV2Object::Initialize
// 0u 값이 iCount와 같은 경우 이 단계에서 반환한다. m_pModel->Set_Animation에 iIndex, m_Params.bAnimationLoop를 인자로 전달한다.
void CEffectV2Object::Sync_Animation(const bool_t bRestart)
{
	const uint32_t iCount = Animation_Count();

	if (0u == iCount)
	{
		return;
	}

	if (m_Params.iAnimationIndex >= iCount)
	{
		m_Params.iAnimationIndex = iCount - 1u;
	}

	const uint32_t iIndex = m_Params.iAnimationIndex;

	// 판단 1. 새 애니메이션을 요청했거나 재시작을 명시한 경우에만 모델의 현재 클립을 교체한다. 매 프레임 같은 번호를 다시 설정해 재생 시간이 초기화되지 않게 한다.
	if (bRestart || iIndex != m_iAppliedAnimationIndex)
	{
		m_pModel->Start_Animation(iIndex, m_Params.bAnimationLoop);
		m_iAppliedAnimationIndex = iIndex;
		return;
	}

	m_pModel->Set_Animation(iIndex, m_Params.bAnimationLoop);
}
NS_END

// 반환할 Target의 eKind에 EFFECT_V2_TARGET_KIND::ACTOR를 기록한다. pOwner에는 pActor를 대응시킨다.
Client::EFFECT_V2_TARGET Client::EFFECT_V2_TARGET::From_Actor(const shared_ptr<CActorObject>& pActor)
{
	EFFECT_V2_TARGET Target;

	// 판단 1. pActor의 멤버 Get_EffectV2BindingOwner에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pActor)
	{
		return Target;
	}

	Target.eKind = EFFECT_V2_TARGET_KIND::ACTOR;
	Target.pOwner = pActor;
	Target.pKey = pActor.get();
	Target.strArchetypeId = pActor->Get_EffectV2BindingOwner();

	return Target;
}

// 반환할 Target의 eKind에 EFFECT_V2_TARGET_KIND::VALTAN를 기록한다. pOwner에는 pValtan를 대응시킨다.
Client::EFFECT_V2_TARGET Client::EFFECT_V2_TARGET::From_Valtan(const shared_ptr<CValtan>& pValtan)
{
	EFFECT_V2_TARGET Target;

	if (nullptr == pValtan)
	{
		return Target;
	}

	Target.eKind = EFFECT_V2_TARGET_KIND::VALTAN;
	Target.pOwner = pValtan;
	Target.pKey = pValtan.get();

	return Target;
}

// 반환할 Target의 eKind에 EFFECT_V2_TARGET_KIND::PREVIEW_BODY를 기록한다. pOwner에는 pBody를 대응시킨다.
Client::EFFECT_V2_TARGET Client::EFFECT_V2_TARGET::From_PreviewBody(
	const shared_ptr<CPart_Body>& pBody, string strArchetypeId)
{
	EFFECT_V2_TARGET Target;

	if (nullptr == pBody || strArchetypeId.empty())
	{
		return Target;
	}

	Target.eKind = EFFECT_V2_TARGET_KIND::PREVIEW_BODY;
	Target.pOwner = pBody;
	Target.pKey = pBody.get();
	Target.strArchetypeId = std::move(strArchetypeId);

	return Target;
}

NS_BEGIN(Client)
// Layer.cpp의 CLayer::Update가 일반 갱신에 등록된 객체에 가상 호출한다. fTimeDeltaIn는 이번 프레임의 경과 시간(초)이다.
void CEffectV2Object::Update(const f32_t fTimeDeltaIn)
{
	// 판단 1. 생성 프레임에 걸린 로딩 시간까지 더하면 짧은 이펙트가 첫 제출 전에 끝날 수 있다.
	f32_t fTimeDelta = m_bPlaybackPaused ? 0.f : fTimeDeltaIn;

	if (m_bFirstUpdatePending)
	{
		m_bFirstUpdatePending = false;
		fTimeDelta = 0.f;
	}

	Update_FollowPivot();

	if (!std::isfinite(fTimeDelta) || fTimeDelta < 0.f)
	{
		return;
	}

	// 판단 2. 궤적은 재생 배율을 곱하기 전의 경과 초로 부모의 경로를 샘플링한다. 실패한 위치로 점을 찍지 않는다.
	m_dElapsedSeconds += static_cast<double>(fTimeDelta);

	if (SHAPE::TRAIL == m_eShape && m_PivotSampler && !m_bFinished && !m_bEmissionStopped)
	{
		float4x4_t sampled;

		if (!m_PivotSampler(static_cast<f32_t>(m_dElapsedSeconds), sampled, m_strStatus))
		{
			m_strStatus = "Trail sample pivot unavailable: " + m_strStatus;
			m_bPivotSampleFailed = true;
			m_bFinished = true;
			return;
		}

		m_PivotWorld = sampled;
	}

	// 판단 3. 입자는 고정 간격으로 별도 진행하므로 아래의 연속 시간 갱신을 한 번 더 거치지 않는다.
	if (SHAPE::PARTICLE == m_eShape)
	{
		if (!m_bFinished)
		{
			Advance_ParticleClock(fTimeDelta * m_Params.fPlayRate);
		}

		Apply_Transform();
		return;
	}

	if (!m_bFinished)
	{
		const f32_t fStep = fTimeDelta * m_Params.fPlayRate;

		if (!m_bEmissionStopped)
		{
			Advance_Motion(fStep);
		}

		// 궤적은 이번 표본의 월드 행렬이 필요하다. 수명 갱신 뒤에는 그리기에 사용할 최종 행렬을 다시 계산한다.
		Apply_Transform();

		if (SHAPE::PARTICLE == m_eShape)
		{
			Update_Particles(fStep);
		}
		else if (SHAPE::TRAIL == m_eShape)
		{
			Update_Trail(fStep);
		}

		if (!m_bEmissionStopped)
		{
			Advance_Lifetime(fStep);
		}
		else if (
			(SHAPE::PARTICLE == m_eShape && m_Particles.empty()) || (SHAPE::TRAIL == m_eShape && m_TrailPoints.empty()))
		{
			m_bFinished = true;
		}
	}

	Apply_Transform();
}

// 일시 정지 중에도 캐릭터가 움직일 수 있다. 로컬 오프셋에 본 기준 행렬을 곱해 이번 프레임의 기준점을 구한다.
void CEffectV2Object::Update_FollowPivot()
{
	if (!m_bFollowTarget)
	{
		return;
	}

	EFFECT_V2_TARGET_VIEW View;
	float4x4_t Pivot;

	if (!Resolve_TargetView(m_FollowTarget, View) ||
		!Resolve_TargetPivot(View, m_strFollowBone, m_eFollowRotation, Pivot))
	{
		m_bFinished = true;
		return;
	}

	XMStoreFloat4x4(&m_PivotWorld, XMLoadFloat4x4(&m_FollowLocal) * XMLoadFloat4x4(&Pivot));
}

// 직전 수명 비율에서 정한 초당 속도에 재생 배율을 적용한 초를 곱한다. 애니메이션도 같은 시간만큼 진행한다.
void CEffectV2Object::Advance_Motion(const f32_t fStep)
{
	const float3_t vVelocity = m_Params.Velocity.Evaluate(Life_Ratio());

	m_vDisplacement.x += vVelocity.x * fStep;
	m_vDisplacement.y += vVelocity.y * fStep;
	m_vDisplacement.z += vVelocity.z * fStep;
	m_fTime += fStep;
	Sync_Animation(false);

	if (0u != Animation_Count())
	{
		m_pModel->Play_Animation(fStep);
	}
}

float4x4_t& CEffectV2Object::PivotWorld()
{
	return m_PivotWorld;
}

void CEffectV2Object::Set_PivotWorld(const float4x4_t& Pivot)
{
	m_PivotWorld = Pivot;
	Apply_Transform();
}

// Scale 값을 m_vOccurrenceScale에 기록한다.
void CEffectV2Object::Set_OccurrenceScale(const float3_t& Scale)
{
	if (!std::isfinite(Scale.x) || !std::isfinite(Scale.y) || !std::isfinite(Scale.z) || Scale.x <= 0.f ||
		Scale.y <= 0.f || Scale.z <= 0.f)
	{
		return;
	}

	m_vOccurrenceScale = Scale;
	Apply_Transform();
}

void CEffectV2Object::Finish()
{
	m_bFinished = true;
}

// 방출을 멈춘 뒤에도 기존 입자와 궤적은 각자 수명까지 남긴다.
void CEffectV2Object::Stop_Emission()
{
	// 마지막 고정 간격 안에 들어온 중지 요청은 해당 시각까지의 입자를 낳고 잔여분을 정리한다.
	if (SHAPE::PARTICLE == m_eShape && !m_bEmissionStopped && !m_bFinished)
	{
		Advance_ParticleClock(0.f, true);
	}

	if (SHAPE::PARTICLE == m_eShape || SHAPE::TRAIL == m_eShape)
	{
		m_bEmissionStopped = true;
	}
	else
	{
		m_bFinished = true;
	}
}

// 직접 호출 · Spawn(EffectV2_Runtime.cpp)
// strBone의 내용을 m_strFollowBone로 이동해 보관한다. m_FollowTarget의 Is_Valid 결과를 m_bFollowTarget에 기록한다.
void CEffectV2Object::Set_FollowTarget(const EFFECT_V2_TARGET& Target, string strBone, const PIVOT_ROTATION eRotation)
{
	m_FollowTarget = Target;
	m_strFollowBone = std::move(strBone);
	m_eFollowRotation = eRotation;
	m_bFollowTarget = m_FollowTarget.Is_Valid();
}

// m_strFollowBone를 비우고 m_bFollowTarget 값을 false로 되돌린다.
void CEffectV2Object::Clear_FollowTarget()
{
	m_bFollowTarget = false;
	m_FollowTarget.Reset();
	m_strFollowBone.clear();
	XMStoreFloat4x4(&m_FollowLocal, XMMatrixIdentity());
}

void CEffectV2Object::Set_FollowLocal(const float4x4_t& Local)
{
	m_FollowLocal = Local;
}

// pOwner가 null인 경우 false를 반환한다. pActor의 Get_Model 결과를 OutView.pModel에 기록한다.
bool_t CEffectV2Object::Resolve_TargetView(const EFFECT_V2_TARGET& Target, EFFECT_V2_TARGET_VIEW& OutView)
{
	const shared_ptr<CGameObject> pOwner = Target.pOwner.lock();

	if (nullptr == pOwner)
	{
		return false;
	}

	// 판단 1. 타깃의 종류에 따라 본을 제공하는 모델과 월드 변환의 소유자가 다르다. 둘 다 확보한 경우에만 호출자에게 같은 타깃의 뷰로 내보낸다.
	switch (Target.eKind)
	{
	case EFFECT_V2_TARGET_KIND::ACTOR:
	{
		const shared_ptr<CActorObject> pActor = std::dynamic_pointer_cast<CActorObject>(pOwner);

		if (!pActor || nullptr == pActor->Get_Model() || nullptr == pActor->Get_Transform())
		{
			return false;
		}

		OutView.pModel = pActor->Get_Model();
		OutView.BoneRoot = *pActor->Get_Transform()->Get_WorldMatrixPtr();
		OutView.YawBasis = OutView.BoneRoot;
		return true;
	}
	case EFFECT_V2_TARGET_KIND::VALTAN:
	{
		const shared_ptr<CValtan> pValtan = std::static_pointer_cast<CValtan>(pOwner);

		if (nullptr == pValtan->Get_BodyModel() || nullptr == pValtan->Get_Transform() ||
			!pValtan->Try_Get_PresentationRootMatrix(&OutView.BoneRoot))
		{
			return false;
		}

		OutView.pModel = pValtan->Get_BodyModel();
		OutView.YawBasis = *pValtan->Get_Transform()->Get_WorldMatrixPtr();
		OutView.bHasPortalRushRoute =
			pValtan->Try_Get_PortalRushAnchorMatrices(&OutView.PortalRushStart, &OutView.PortalRushEnd);
		return true;
	}
	case EFFECT_V2_TARGET_KIND::PREVIEW_BODY:
	{
		const shared_ptr<CPart_Body> pBody = std::static_pointer_cast<CPart_Body>(pOwner);

		if (nullptr == pBody->Get_Model() || !pBody->Try_Get_PresentationRootMatrix(&OutView.BoneRoot))
		{
			return false;
		}

		OutView.pModel = pBody->Get_Model();
		OutView.YawBasis = OutView.BoneRoot;
		return true;
	}
	default:
		return false;
	}
}

// 호출 위치 · CEffectV2Object::Update
// View.pModel가 null인 경우 false를 반환한다. strBone가 "portal.rush.start"인 분기에서는 bPortalRushVirtualAnchor에 true를 기록한다.
bool_t CEffectV2Object::Resolve_TargetPivot(
	const EFFECT_V2_TARGET_VIEW& View, const string& strBone, const PIVOT_ROTATION eRotation, float4x4_t& OutPivot)
{
	// 판단 1. View.pModel의 멤버 Has_Bone에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == View.pModel)
	{
		return false;
	}

	const matrix_t BoneRoot = XMLoadFloat4x4(&View.BoneRoot);
	matrix_t Pivot = BoneRoot;
	bool_t bPortalRushVirtualAnchor = false;

	if ("portal.rush.start" == strBone || "portal.rush.end" == strBone)
	{
		if (!View.bHasPortalRushRoute)
		{
			return false;
		}

		Pivot = XMLoadFloat4x4("portal.rush.start" == strBone ? &View.PortalRushStart : &View.PortalRushEnd);
		bPortalRushVirtualAnchor = true;
	}
	else if (!strBone.empty())
	{
		if (!View.pModel->Has_Bone(strBone.c_str()))
		{
			return false;
		}

		Pivot = View.pModel->Get_BoneMatrix(strBone.c_str()) * BoneRoot;
	}

	const matrix_t TargetWorld = bPortalRushVirtualAnchor ? Pivot : XMLoadFloat4x4(&View.YawBasis);
	const vector_t Translation = XMVectorSetW(Pivot.r[3], 1.f);

	if (PIVOT_ROTATION::BONE == eRotation)
	{
		const vector_t Right = XMVector3Normalize(Pivot.r[0]);
		const vector_t Up = XMVector3Normalize(Pivot.r[1]);
		const vector_t Look = XMVector3Normalize(Pivot.r[2]);

		if (XMVectorGetX(XMVector3LengthSq(Right)) > 0.f && XMVectorGetX(XMVector3LengthSq(Up)) > 0.f &&
			XMVectorGetX(XMVector3LengthSq(Look)) > 0.f)
		{
			Pivot.r[0] = Right;
			Pivot.r[1] = Up;
			Pivot.r[2] = Look;
		}
		else
		{
			Pivot = XMMatrixIdentity();
		}
	}
	else if (PIVOT_ROTATION::TARGET_YAW == eRotation)
	{
		const vector_t Right = XMVector3Normalize(TargetWorld.r[0]);
		const vector_t Up = XMVector3Normalize(TargetWorld.r[1]);
		const vector_t Look = XMVector3Normalize(TargetWorld.r[2]);
		Pivot.r[0] = Right;
		Pivot.r[1] = Up;
		Pivot.r[2] = Look;
	}
	else
	{
		Pivot = XMMatrixIdentity();
	}

	Pivot.r[3] = Translation;
	XMStoreFloat4x4(&OutPivot, Pivot);

	return true;
}

// vRotation.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
void CEffectV2Object::Apply_Transform()
{
	const f32_t fRatio = Life_Ratio();
	const float3_t vPosition = m_Params.Position.Evaluate(fRatio);
	const float3_t vRotation = m_Params.Rotation.Evaluate(fRatio);
	float3_t vScale = m_Params.Scale.Evaluate(fRatio);
	const f32_t fScaleEnvelope = Scale_Envelope();
	vScale.x *= fScaleEnvelope;
	vScale.y *= fScaleEnvelope;
	vScale.z *= fScaleEnvelope;
	/* A zero axis makes the world matrix singular and Engine consumers of
	   its inverse crash, so clamp while the tool types values like "0.4". */
	vScale.x = std::fabs(vScale.x) < 0.001f ? 0.001f : vScale.x;
	vScale.y = std::fabs(vScale.y) < 0.001f ? 0.001f : vScale.y;
	vScale.z = std::fabs(vScale.z) < 0.001f ? 0.001f : vScale.z;

	const f32_t fPreScale = SHAPE::MESH == m_eShape ? (std::max)(0.0001f, m_Params.fMeshPreScale) : 1.f;
	const matrix_t Scale = XMMatrixScaling(vScale.x * fPreScale, vScale.y * fPreScale, vScale.z * fPreScale);
	const matrix_t Rotation = XMMatrixRotationRollPitchYaw(
		XMConvertToRadians(vRotation.x),
		XMConvertToRadians(vRotation.y),
		XMConvertToRadians(vRotation.z));
	float3_t vOrbit = {0.f, 0.f, 0.f};

	if (0.f != m_Params.fOrbitRadius)
	{
		const f32_t fAngle =
			XMConvertToRadians(m_Params.fOrbitStartDegrees + m_Params.fOrbitDegreesPerSecond * m_fTime);

		vOrbit.x = m_Params.fOrbitRadius * std::sin(fAngle);
		vOrbit.z = m_Params.fOrbitRadius * std::cos(fAngle);
	}

	const matrix_t LocalTranslation = XMMatrixTranslation(
		vPosition.x + m_vDisplacement.x + vOrbit.x,
		vPosition.y + m_vDisplacement.y,
		vPosition.z + m_vDisplacement.z + vOrbit.z);
	const matrix_t Pivot = XMLoadFloat4x4(&m_PivotWorld);
	matrix_t World = Scale * Rotation * LocalTranslation * Pivot;

	// 판단 1. 메시의 사전 배율과 궤도 위치를 구한 뒤, 카메라를 향하도록 지정된 스프라이트만 빌보드 축으로 맞춘다.
	if (SHAPE::SPRITE == m_eShape && m_Params.bBillboard)
	{
		const float4x4_t* pCameraWorld = CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW);

		if (nullptr != pCameraWorld)
		{
			matrix_t CameraWorld = XMLoadFloat4x4(pCameraWorld);
			CameraWorld.r[0] = XMVector3Normalize(CameraWorld.r[0]);
			CameraWorld.r[1] = XMVector3Normalize(CameraWorld.r[1]);
			CameraWorld.r[2] = XMVector3Normalize(CameraWorld.r[2]);
			CameraWorld.r[3] = XMVectorSet(0.f, 0.f, 0.f, 1.f);
			// Billboarding replaces the pivot basis; keep its parent occurrence size.
			World = Scale * XMMatrixScaling(m_vOccurrenceScale.x, m_vOccurrenceScale.y, m_vOccurrenceScale.z) *
					Rotation * CameraWorld * XMMatrixTranslationFromVector(World.r[3]);
		}
	}

	m_pTransformCom->Set_State(STATE::RIGHT, World.r[0]);
	m_pTransformCom->Set_State(STATE::UP, World.r[1]);
	m_pTransformCom->Set_State(STATE::LOOK, World.r[2]);
	m_pTransformCom->Set_State(STATE::POSITION, World.r[3]);
}

// 호출 위치 · CEffectV2Object::Update
// m_Params.fLifetime 값이 0.f 이하인 경우 또는 m_fTime 값이 m_Params.fLifetime 미만인 경우 이 단계에서 반환한다. Sync_Animation에 true를 인자로 전달한다.
void CEffectV2Object::Advance_Lifetime(const f32_t fStep)
{
	UNREFERENCED_PARAMETER(fStep);

	if (m_Params.fLifetime <= 0.f || m_fTime < m_Params.fLifetime)
	{
		return;
	}

	if (m_Params.bLoop)
	{
		m_fTime = std::fmod(m_fTime, m_Params.fLifetime);
		m_vDisplacement = {0.f, 0.f, 0.f};
		m_bBurstPending = true;
		Sync_Animation(true);
		return;
	}

	// 판단 1. 수명이 끝난 비반복 입자·트레일은 새 방출을 멈추고 잔여 인스턴스가 끝나기를 기다린다. 즉시 종료할 수 있는 형상과 수명을 구분한다.
	if (SHAPE::PARTICLE == m_eShape || SHAPE::TRAIL == m_eShape)
	{
		m_bEmissionStopped = true;
	}
	else
	{
		m_bFinished = true;
	}
}

// 내부 난수 상태를 XOR 시프트로 진행시키고 하위 24비트를 0 이상 1 미만의 실수로 환산한다.
f32_t CEffectV2Object::Random_01()
{
	uint32_t iState = m_iRandomState;
	iState ^= iState << 13;
	iState ^= iState >> 17;
	iState ^= iState << 5;
	m_iRandomState = 0u == iState ? 1u : iState;

	return static_cast<f32_t>(m_iRandomState & 0x00FFFFFFu) / 16777216.f;
}

// 호출 위치 · CEffectV2Object::Spawn_Particle
// 0~1 난수로 최솟값과 최댓값 사이를 선형 보간해 범위 안의 표본을 반환한다.
f32_t CEffectV2Object::Random_Range(const f32_t fMinimum, const f32_t fMaximum)
{
	return fMinimum + (fMaximum - fMinimum) * Random_01();
}

// 호출 위치 · CEffectV2Object::Update_Particles
// Rotation.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다. Particle 항목을 m_Particles 끝에 추가해 수집한 순서를 보존한다.
void CEffectV2Object::Spawn_Particle(const f32_t fBirthElapsedSeconds, const f32_t fBirthLocalSeconds)
{
	const PARTICLE_PARAMS& P = m_Params.Particle;
	const uint32_t iMax = (std::min)(MAX_PARTICLE_CAPACITY, (std::max)(1u, P.iMaxParticles));

	// 판단 1. 자료가 요청한 수와 GPU 인스턴스 버퍼의 용량 중 작은 값이 생성 한도다. 이미 한도에 도달하면 새 입자의 위치나 회전을 정하기 전에 생성을 끝낸다.
	if (m_Particles.size() >= iMax)
	{
		return;
	}

	vector_t Position = XMVectorZero();

	switch (P.eSpawnShape)
	{
	case PARTICLE_SPAWN_SHAPE::SPHERE:
	{
		const f32_t fZ = Random_Range(-1.f, 1.f);
		const f32_t fPhi = Random_Range(0.f, 2.f * PI_F);
		const f32_t fRing = std::sqrt((std::max)(0.f, 1.f - fZ * fZ));
		const f32_t fRadius = P.fSpawnInnerRadius + (P.fSpawnRadius - P.fSpawnInnerRadius) * std::cbrt(Random_01());
		Position = XMVectorSet(fRing * std::cos(fPhi), fZ, fRing * std::sin(fPhi), 0.f) * fRadius;
		break;
	}
	case PARTICLE_SPAWN_SHAPE::RING:
	{
		const f32_t fAngle = XMConvertToRadians(Random_Range(0.f, P.fSpawnArcDegrees));
		const f32_t fRadius = P.fSpawnInnerRadius + (P.fSpawnRadius - P.fSpawnInnerRadius) * std::sqrt(Random_01());
		Position = XMVectorSet(std::cos(fAngle) * fRadius, 0.f, std::sin(fAngle) * fRadius, 0.f);
		break;
	}
	case PARTICLE_SPAWN_SHAPE::BOX:
		Position = XMVectorSet(
			Random_Range(-P.vSpawnExtents.x, P.vSpawnExtents.x),
			Random_Range(-P.vSpawnExtents.y, P.vSpawnExtents.y),
			Random_Range(-P.vSpawnExtents.z, P.vSpawnExtents.z),
			0.f);
		break;
	default:
		break;
	}

	vector_t Velocity = XMVectorZero();

	switch (P.eVelocityMode)
	{
	case PARTICLE_VELOCITY_MODE::FIXED:
		Velocity = XMVectorSet(
			Random_Range(P.vVelocityMin.x, P.vVelocityMax.x),
			Random_Range(P.vVelocityMin.y, P.vVelocityMax.y),
			Random_Range(P.vVelocityMin.z, P.vVelocityMax.z),
			0.f);
		break;
	case PARTICLE_VELOCITY_MODE::OUTWARD:
	{
		vector_t Direction;

		if (!Normalize_Safe(Position, Direction))
		{
			const f32_t fZ = Random_Range(-1.f, 1.f);
			const f32_t fPhi = Random_Range(0.f, 2.f * PI_F);
			const f32_t fRing = std::sqrt((std::max)(0.f, 1.f - fZ * fZ));
			Direction = XMVectorSet(fRing * std::cos(fPhi), fZ, fRing * std::sin(fPhi), 0.f);
		}

		Velocity = Direction * Random_Range(P.vSpeedRange.x, P.vSpeedRange.y);
		break;
	}
	case PARTICLE_VELOCITY_MODE::CONE:
	{
		const f32_t fCosHalf = std::cos(XMConvertToRadians((std::min)(180.f, (std::max)(0.f, P.fConeAngleDegrees))));
		const f32_t fCosTheta = 1.f + (fCosHalf - 1.f) * Random_01();
		const f32_t fSinTheta = std::sqrt((std::max)(0.f, 1.f - fCosTheta * fCosTheta));
		const f32_t fPhi = Random_Range(0.f, 2.f * PI_F);
		Velocity = XMVectorSet(fSinTheta * std::cos(fPhi), fCosTheta, fSinTheta * std::sin(fPhi), 0.f) *
				   Random_Range(P.vSpeedRange.x, P.vSpeedRange.y);
		break;
	}
	default:
		break;
	}

	if (!P.bLocalSpace)
	{
		float4x4_t Pivot = m_PivotWorld;

		if (m_PivotSampler && !m_PivotSampler(fBirthElapsedSeconds, Pivot, m_strStatus))
		{
			m_strStatus =
				"Particle birth pivot unavailable at " + std::to_string(fBirthElapsedSeconds) + "s: " + m_strStatus;
			m_bPivotSampleFailed = true;
			m_bFinished = true;
			return;
		}

		/* The leaf transform is evaluated at birth too. Integrating the authored
		   linear velocity track analytically avoids frame-partition drift. */
		const f32_t Ratio = m_Params.fLifetime > 0.f ? Saturate(fBirthLocalSeconds / m_Params.fLifetime) : 0.f;
		float3_t Translation = m_Params.Position.Evaluate(Ratio);
		const auto& Track = m_Params.Velocity;
		const f32_t Integral = Track.bLerp && m_Params.fLifetime > 0.f ? 0.5f * fBirthLocalSeconds * Ratio : 0.f;
		Translation.x += Track.vStart.x * fBirthLocalSeconds + (Track.vEnd.x - Track.vStart.x) * Integral;
		Translation.y += Track.vStart.y * fBirthLocalSeconds + (Track.vEnd.y - Track.vStart.y) * Integral;
		Translation.z += Track.vStart.z * fBirthLocalSeconds + (Track.vEnd.z - Track.vStart.z) * Integral;

		const float3_t Rotation = m_Params.Rotation.Evaluate(Ratio);
		float3_t Scale = m_Params.Scale.Evaluate(Ratio);
		const f32_t SavedTime = m_fTime;

		m_fTime = fBirthLocalSeconds;

		const f32_t Envelope = Scale_Envelope();

		m_fTime = SavedTime;
		Scale.x *= Envelope;
		Scale.y *= Envelope;
		Scale.z *= Envelope;
		Scale.x = std::fabs(Scale.x) < 0.001f ? 0.001f : Scale.x;
		Scale.y = std::fabs(Scale.y) < 0.001f ? 0.001f : Scale.y;
		Scale.z = std::fabs(Scale.z) < 0.001f ? 0.001f : Scale.z;

		const matrix_t World = XMMatrixScaling(Scale.x, Scale.y, Scale.z) *
							   XMMatrixRotationRollPitchYaw(
								   XMConvertToRadians(Rotation.x),
								   XMConvertToRadians(Rotation.y),
								   XMConvertToRadians(Rotation.z)) *
							   XMMatrixTranslation(Translation.x, Translation.y, Translation.z) *
							   XMLoadFloat4x4(&Pivot);

		Position = XMVector3TransformCoord(Position, World);
		Velocity = XMVector3TransformNormal(Velocity, World);
	}

	PARTICLE Particle;
	Particle.vPosition = To_Float3(Position);
	Particle.vVelocity = To_Float3(Velocity);
	Particle.dAge = 0.0;
	Particle.fLifetime = (std::max)(0.001f, Random_Range(P.vLifetime.x, P.vLifetime.y));
	Particle.fRotationDegrees = Random_Range(P.vRotationRange.x, P.vRotationRange.y);
	Particle.fSpinDegrees = Random_Range(P.vSpinRange.x, P.vSpinRange.y);
	Particle.fHueShiftDegrees = Random_Range(P.vHueShiftRange.x, P.vHueShiftRange.y);
	Particle.vMeshRotationDegrees = {
		Random_Range(P.vMeshRotationMin.x, P.vMeshRotationMax.x),
		Random_Range(P.vMeshRotationMin.y, P.vMeshRotationMax.y),
		Random_Range(P.vMeshRotationMin.z, P.vMeshRotationMax.z)};
	Particle.vMeshSpinDegrees = {
		Random_Range(P.vMeshSpinMin.x, P.vMeshSpinMax.x),
		Random_Range(P.vMeshSpinMin.y, P.vMeshSpinMax.y),
		Random_Range(P.vMeshSpinMin.z, P.vMeshSpinMax.z)};
	m_Particles.push_back(Particle);
}

// 호출 위치 · CEffectV2Object::Update_Particles
// m_Particles에서 제거 조건을 만족한 항목을 골라 컨테이너 끝까지 정리한다.
void CEffectV2Object::Advance_ParticleBodies(const f32_t fStep)
{
	const PARTICLE_PARAMS& P = m_Params.Particle;

	// 판단 1. 경과 시간이 있을 때만 운동을 적분한다. 입자의 제거와 남은 입자의 위치·회전을 같은 경과량 기준으로 처리한다.
	if (fStep > 0.f)
	{
		for (PARTICLE& Particle : m_Particles)
		{
			Particle.dAge += static_cast<double>(fStep);
		}

		m_Particles.erase(
			std::remove_if(
				m_Particles.begin(),
				m_Particles.end(),
				[](const PARTICLE& Particle)
				{
					return Particle.dAge >= static_cast<double>(Particle.fLifetime);
				}),
			m_Particles.end());

		const f32_t fDragFactor = (std::max)(0.f, 1.f - P.fDrag * fStep);

		for (PARTICLE& Particle : m_Particles)
		{
			Particle.vVelocity.x = (Particle.vVelocity.x + P.vAcceleration.x * fStep) * fDragFactor;
			Particle.vVelocity.y = (Particle.vVelocity.y + P.vAcceleration.y * fStep) * fDragFactor;
			Particle.vVelocity.z = (Particle.vVelocity.z + P.vAcceleration.z * fStep) * fDragFactor;
			Particle.vPosition.x += Particle.vVelocity.x * fStep;
			Particle.vPosition.y += Particle.vVelocity.y * fStep;
			Particle.vPosition.z += Particle.vVelocity.z * fStep;
			Particle.fRotationDegrees += Particle.fSpinDegrees * fStep;
			Particle.vMeshRotationDegrees.x += Particle.vMeshSpinDegrees.x * fStep;
			Particle.vMeshRotationDegrees.y += Particle.vMeshSpinDegrees.y * fStep;
			Particle.vMeshRotationDegrees.z += Particle.vMeshSpinDegrees.z * fStep;
		}
	}
}

// 호출 위치 · CEffectV2Object::Stop_Emission
// m_Particles의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
void CEffectV2Object::Advance_ParticleClock(const f32_t fStep, const bool_t bFlushRemainder)
{
	constexpr double FixedStep = 1.0 / 60.0;

	m_dParticleRemainder += static_cast<double>((std::max)(0.f, fStep));

	if (m_bBurstPending && !m_bEmissionStopped)
	{
		Update_Particles(0.f);
	}

	// 판단 1. 표시 프레임의 길이와 무관하게 1/60초씩 입자를 진행하고 남은 시간은 보관한다. 누적 시간이 한 틱을 채우기 전에는 다음 생성이나 난수 추출을 앞당기지 않는다.
	while (!m_bFinished &&
		   (m_dParticleRemainder + 0.0000001 >= FixedStep || (bFlushRemainder && m_dParticleRemainder > 0.0)))
	{
		const double Step = bFlushRemainder ? (std::min)(FixedStep, m_dParticleRemainder) : FixedStep;
		const double FixedStart = m_dParticleSeconds;
		double Remaining = Step;

		while (!m_bFinished && Remaining > 0.0)
		{
			const bool_t FiniteEmitter = !m_bEmissionStopped && m_Params.fLifetime > 0.f;
			const double UntilEnd = static_cast<double>(m_Params.fLifetime) - m_dParticleCycleSeconds;
			const bool_t ReachesEnd = FiniteEmitter && UntilEnd <= Remaining;
			const double Chunk = ReachesEnd ? (std::max)(0.0, UntilEnd) : Remaining;

			Update_Particles(static_cast<f32_t>(Chunk));
			m_dParticleSeconds += Chunk;

			if (!m_bEmissionStopped)
			{
				const float3_t Velocity = m_Params.Velocity.Evaluate(Life_Ratio());

				m_vDisplacement.x += Velocity.x * static_cast<f32_t>(Chunk);
				m_vDisplacement.y += Velocity.y * static_cast<f32_t>(Chunk);
				m_vDisplacement.z += Velocity.z * static_cast<f32_t>(Chunk);
				m_dParticleCycleSeconds += Chunk;
				m_fTime = ReachesEnd ? m_Params.fLifetime : static_cast<f32_t>(m_dParticleCycleSeconds);

				if (ReachesEnd)
				{
					Advance_Lifetime(static_cast<f32_t>(Chunk));
					m_dParticleCycleSeconds = static_cast<double>(m_fTime);
				}
			}
			else if (m_Particles.empty())
			{
				m_bFinished = true;
			}

			Remaining = (std::max)(0.0, Remaining - Chunk);
		}

		m_dParticleSeconds = FixedStart + Step;
		m_dParticleRemainder = (std::max)(0.0, m_dParticleRemainder - Step);
	}

	/* Presentation observes the exact requested age, while simulation keeps
	   fixed-step capacity/RNG decisions. A paused final cursor must not retain
	   an already expired tail until another render frame advances the clock. */
	if (m_bEmissionStopped && std::all_of(
								  m_Particles.begin(),
								  m_Particles.end(),
								  [this](const PARTICLE& Particle)
								  {
									  return Particle.dAge + m_dParticleRemainder >=
											 static_cast<double>(Particle.fLifetime);
								  }))
	{
		m_bFinished = true;
	}
}

// 호출 위치 · CEffectV2Object::Update
// m_bEmissionStopped 조건이 켜진 경우 이 단계에서 반환한다. 입력 fStep를 Advance_ParticleBodies에 전달한다.
void CEffectV2Object::Update_Particles(const f32_t fStep)
{
	const PARTICLE_PARAMS& P = m_Params.Particle;

	// 판단 1. 방출 중지가 들어오면 새 입자를 만들지 않고 이미 살아 있는 입자만 진행한다. 방출 중에는 한 틱 안에서 실제 생성 시각을 나눠 서로 다른 나이를 유지한다.
	if (m_bEmissionStopped)
	{
		Advance_ParticleBodies(fStep);
		return;
	}

	const f32_t RateScale = (std::max)(0.000001f, m_Params.fPlayRate);

	if (m_bBurstPending)
	{
		for (uint32_t i = 0; i < P.iBurstCount && !m_bPivotSampleFailed; ++i)
		{
			Spawn_Particle(static_cast<f32_t>(m_dParticleSeconds) / RateScale, m_fTime);
		}

		m_bBurstPending = false;
	}

	const double Rate = (std::max)(0.0, static_cast<double>(P.fSpawnRate));
	double Advanced = 0.0;

	if (Rate > 0.0 && !m_bPivotSampleFailed)
	{
		for (double Birth = (1.0 - m_dSpawnAccumulator) / Rate; Birth <= static_cast<double>(fStep) + 0.00000001;
			 Birth += 1.0 / Rate)
		{
			Birth = (std::min)(Birth, static_cast<double>(fStep));
			Advance_ParticleBodies(static_cast<f32_t>(Birth - Advanced));
			Spawn_Particle(
				static_cast<f32_t>((m_dParticleSeconds + Birth) / RateScale),
				m_fTime + static_cast<f32_t>(Birth));
			Advanced = Birth;

			if (m_bPivotSampleFailed || Birth >= fStep)
			{
				break;
			}
		}

		const double Total = m_dSpawnAccumulator + Rate * static_cast<double>(fStep);

		m_dSpawnAccumulator = Total - std::floor(Total + 0.00000001);
		m_dSpawnAccumulator = (std::max)(0.0, m_dSpawnAccumulator);
	}

	Advance_ParticleBodies(static_cast<f32_t>((std::max)(0.0, static_cast<double>(fStep) - Advanced)));
}

// Particle.fRotationDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다. Instance 항목을 m_ParticleInstances 끝에 추가해 수집한 순서를 보존한다.
HRESULT CEffectV2Object::Build_ParticleInstances()
{
	const PARTICLE_PARAMS& P = m_Params.Particle;
	const uint32_t iMax = (std::min)(MAX_PARTICLE_CAPACITY, (std::max)(1u, P.iMaxParticles));
	const bool_t bMeshParticle = Is_MeshParticle();

	if (!bMeshParticle && FAILED(Acquire_ParticleBuffer(m_pDevice, m_pContext, iMax, m_pParticleBuffer)))
	{
		return E_FAIL;
	}

	const float4x4_t* pCameraWorld = CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW);

	if (nullptr == pCameraWorld)
	{
		return E_FAIL;
	}

	const matrix_t CameraWorld = XMLoadFloat4x4(pCameraWorld);
	const vector_t CameraRight = XMVector3Normalize(CameraWorld.r[0]);
	const vector_t CameraUp = XMVector3Normalize(CameraWorld.r[1]);
	const vector_t CameraLook = XMVector3Normalize(CameraWorld.r[2]);
	const matrix_t World = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr());
	const uint32_t iColumns = (std::max)(1u, P.iTileColumns);
	const uint32_t iRows = (std::max)(1u, P.iTileRows);
	const uint32_t iFrames = iColumns * iRows;

	m_ParticleInstances.clear();

	for (const PARTICLE& Particle : m_Particles)
	{
		const double PresentationAge = Particle.dAge + m_dParticleRemainder;

		// 판단 1. 렌더링할 시각에는 마지막 고정 틱 뒤의 잔여 시간도 들어간다. 표시 시각이 수명을 넘긴 입자는 다음 시뮬레이션 틱을 기다리지 않고 이번 인스턴스 목록에서 제외한다.
		if (PresentationAge >= static_cast<double>(Particle.fLifetime))
		{
			continue;
		}

		const f32_t fLife = Saturate(static_cast<f32_t>(PresentationAge / Particle.fLifetime));
		vector_t Position = XMLoadFloat3(&Particle.vPosition);
		vector_t Velocity = XMLoadFloat3(&Particle.vVelocity);

		if (P.bLocalSpace)
		{
			Position = XMVector3TransformCoord(Position, World);
			Velocity = XMVector3TransformNormal(Velocity, World);
		}

		vector_t Right = CameraRight;
		vector_t Up = CameraUp;
		vector_t Look = CameraLook;

		if (PARTICLE_ALIGNMENT::VELOCITY == P.eAlignment)
		{
			const vector_t Planar = Velocity - CameraLook * XMVector3Dot(Velocity, CameraLook);
			vector_t Axis;

			if (Normalize_Safe(Planar, Axis))
			{
				Up = Axis;
				Right = XMVector3Normalize(XMVector3Cross(Up, CameraLook));
			}
		}
		else if (PARTICLE_ALIGNMENT::HORIZONTAL == P.eAlignment)
		{
			Right = XMVectorSet(1.f, 0.f, 0.f, 0.f);
			Up = XMVectorSet(0.f, 0.f, 1.f, 0.f);
			Look = XMVectorSet(0.f, -1.f, 0.f, 0.f);
		}

		const f32_t fRoll = XMConvertToRadians(Particle.fRotationDegrees);
		const f32_t fCos = std::cos(fRoll);
		const f32_t fSin = std::sin(fRoll);
		const vector_t RolledRight = Right * fCos + Up * fSin;
		const vector_t RolledUp = Up * fCos - Right * fSin;
		const f32_t fSizeX = P.vSizeStart.x + (P.vSizeEnd.x - P.vSizeStart.x) * fLife;
		const f32_t fSizeY = P.vSizeStart.y + (P.vSizeEnd.y - P.vSizeStart.y) * fLife;

		Engine::VTXEFFECT_PARTICLE Instance;
		matrix_t InstanceWorld;

		if (bMeshParticle)
		{
			const f32_t fScale = (std::max)(0.f, fSizeX) * m_Params.fMeshPreScale;
			InstanceWorld = XMMatrixScaling(
								fScale * m_vOccurrenceScale.x,
								fScale * m_vOccurrenceScale.y,
								fScale * m_vOccurrenceScale.z) *
							XMMatrixRotationRollPitchYaw(
								XMConvertToRadians(Particle.vMeshRotationDegrees.x),
								XMConvertToRadians(Particle.vMeshRotationDegrees.y),
								XMConvertToRadians(Particle.vMeshRotationDegrees.z)) *
							XMMatrixTranslationFromVector(Position);
		}
		else
		{
			InstanceWorld.r[0] = XMVectorSetW(RolledRight * (fSizeX * m_vOccurrenceScale.x), 0.f);
			InstanceWorld.r[1] = XMVectorSetW(RolledUp * (fSizeY * m_vOccurrenceScale.y), 0.f);
			InstanceWorld.r[2] = XMVectorSetW(Look, 0.f);
			InstanceWorld.r[3] = XMVectorSetW(Position, 1.f);
		}

		XMStoreFloat4x4(&Instance.World, InstanceWorld);
		vector_t Color = XMVectorLerp(XMLoadFloat4(&P.vColorStart), XMLoadFloat4(&P.vColorEnd), fLife);

		if (0.f != Particle.fHueShiftDegrees)
		{
			const vector_t HSV = XMColorRGBToHSV(XMVectorSetW(Color, 1.f));
			const f32_t fHue = XMVectorGetX(HSV) + Particle.fHueShiftDegrees / 360.f;
			const vector_t Shifted = XMColorHSVToRGB(XMVectorSetX(HSV, fHue - std::floor(fHue)));
			Color = XMVectorSetW(Shifted, XMVectorGetW(Color));
		}

		XMStoreFloat4(&Instance.Color, Color);

		const uint32_t iFrame =
			P.bSubUVOverLife ? (std::min)(iFrames - 1u, static_cast<uint32_t>(fLife * static_cast<f32_t>(iFrames)))
							 : 0u;

		Instance.UVTransform = float4_t(
			1.f / static_cast<f32_t>(iColumns),
			1.f / static_cast<f32_t>(iRows),
			static_cast<f32_t>(iFrame % iColumns) / static_cast<f32_t>(iColumns),
			static_cast<f32_t>(iFrame / iColumns) / static_cast<f32_t>(iRows));
		Instance.UVTransformNext = Instance.UVTransform;
		Instance.ParticleData = float2_t(fLife, 0.f);
		m_ParticleInstances.push_back(Instance);
	}

	if (bMeshParticle)
	{
		return Upload_MeshParticleInstances();
	}

	return m_pParticleBuffer->Update_Instances(span<const Engine::VTXEFFECT_PARTICLE>(m_ParticleInstances));
}
// Layer의 마지막 갱신에서는 이번 프레임에 필요한 제출만 한다. 셰이더 값은 실제로 그릴 때 바인딩한다.
void CEffectV2Object::Update_Late(const f32_t fTimeDelta)
{
	UNREFERENCED_PARAMETER(fTimeDelta);

	if (m_bHidden || m_bFinished)
	{
		return;
	}

	// 판단 1. 화면 후처리는 BLEND 대신 제공자로 등록한다. Submit_Presentation에서 후처리 값을 전달한다.
	if (SHAPE::SCREEN_POST == m_eShape)
	{
		if (FAILED(
				Engine::CPresentation_Manager::Get().Add_FrameProvider(
					static_pointer_cast<Engine::IPresentationProvider>(
						static_pointer_cast<CEffectV2Object>(shared_from_this())))))
		{
			m_strStatus = "Presentation provider budget exceeded.";
		}

		return;
	}

	if (nullptr == m_pShader)
	{
		return;
	}

	CGameInstance::Get().Add_RenderObject(RENDERGROUP::BLEND, static_pointer_cast<CGameObject>(shared_from_this()));
}

// 제출 이후 시퀀서가 재생을 끝낼 수도 있다. 큐의 공유 참조로 객체는 살아 있어도 그리기는 건너뛴다.
HRESULT CEffectV2Object::Render()
{
	if (m_bFinished || m_bHidden || SHAPE::SCREEN_POST == m_eShape || nullptr == m_pShader)
	{
		return S_OK;
	}

	if (FAILED(Bind_ShaderResources()))
	{
		return Fail_Render("Shader bind failed.");
	}

	const uint32_t iPass = Resolve_RenderPass();

	switch (m_eShape)
	{
	case SHAPE::MESH:
		return Render_Mesh(iPass);
	case SHAPE::SPRITE:
		return Render_Sprite(iPass);
	case SHAPE::PARTICLE:
		return Render_Particles(iPass);
	case SHAPE::TRAIL:
		return Render_Trail(iPass);
	case SHAPE::DECAL:
		if (FAILED(Render_Decal(iPass)))
		{
			return Fail_Render("Decal draw failed.");
		}
		return S_OK;
	case SHAPE::SCREEN_POST:
		return S_OK;
	default:
		return Fail_Render("Unknown Effect V2 render shape.");
	}
}

// 형상별 셰이더가 공유하는 패스 순서다. 외곽선은 메시 본체를 그린 뒤 별도 패스 7에서 처리한다.
uint32_t CEffectV2Object::Resolve_RenderPass() const
{
	if (BLEND_MODE::SOLID == m_Params.eBlend)
	{
		return 4u;
	}

	if (BLEND_MODE::MULTIPLY == m_Params.eBlend)
	{
		return m_Params.bDepthTest ? 5u : 6u;
	}

	return static_cast<uint32_t>(m_Params.eBlend) + (m_Params.bDepthTest ? 0u : 2u);
}

// 판단 1. 각 파츠의 표시 여부와 전용 텍스처를 우선한다. 스킨 모델의 본 행렬도 메시마다 다시 연결한다.
HRESULT CEffectV2Object::Render_Mesh(const uint32_t iPass)
{
	for (uint32_t iMesh = 0u; iMesh < m_pModel->Get_NumMeshes(); ++iMesh)
	{
		if (iMesh < m_Parts.size() && !m_Parts[iMesh].bVisible)
		{
			continue;
		}

		const ComPtr<ID3D11ShaderResourceView>& pBase = (iMesh < m_Parts.size() && nullptr != m_Parts[iMesh].pBaseView)
															? m_Parts[iMesh].pBaseView
															: m_Textures[static_cast<size_t>(TEXTURE_INPUT::BASE)];
		const uint32_t iHasBase = nullptr != pBase ? 1u : 0u;

		if (FAILED(m_pShader->Bind_RawValue("g_HasBase", &iHasBase, sizeof(iHasBase))) ||
			(0u != iHasBase && FAILED(m_pShader->Bind_Texture("g_BaseTexture", pBase))))
		{
			return Fail_Render("Part base bind failed.");
		}

		if (m_bSkinned && FAILED(m_pModel->Bind_BoneMatrices(m_pShader, "g_BoneMatrices", iMesh)))
		{
			return Fail_Render("Bone matrix bind failed.");
		}

		if (FAILED(m_pShader->Begin(iPass)) || FAILED(m_pModel->Render(iMesh)))
		{
			return Fail_Render("Mesh draw failed.");
		}
	}

	// 판단 2. 외곽선은 모든 본체를 그린 뒤 같은 가시성·포즈로 한 번 더 그린다.
	if (m_Params.fOutlineWidth > 0.f && m_Params.vOutlineColor.w > 0.f)
	{
		if (FAILED(m_pShader->Bind_RawValue("g_OutlineWidth", &m_Params.fOutlineWidth, sizeof(f32_t))) ||
			FAILED(m_pShader->Bind_RawValue("g_OutlineColor", &m_Params.vOutlineColor, sizeof(m_Params.vOutlineColor))))
		{
			return Fail_Render("Outline bind failed.");
		}

		for (uint32_t iMesh = 0u; iMesh < m_pModel->Get_NumMeshes(); ++iMesh)
		{
			if (iMesh < m_Parts.size() && !m_Parts[iMesh].bVisible)
			{
				continue;
			}

			if (m_bSkinned && FAILED(m_pModel->Bind_BoneMatrices(m_pShader, "g_BoneMatrices", iMesh)))
			{
				return Fail_Render("Bone matrix bind failed.");
			}

			if (FAILED(m_pShader->Begin(7u)) || FAILED(m_pModel->Render(iMesh)))
			{
				return Fail_Render("Outline draw failed.");
			}
		}
	}

	return S_OK;
}

// 이 경로는 먼저 패스를 적용한 다음 공용 사각형의 정점·인덱스 버퍼를 연결한다.
HRESULT CEffectV2Object::Render_Sprite(const uint32_t iPass)
{
	if (FAILED(m_pShader->Begin(iPass)) || FAILED(m_pRect->Bind_Resources()) || FAILED(m_pRect->Render()))
	{
		return Fail_Render("Sprite draw failed.");
	}

	return S_OK;
}

// 판단 1. 이번 프레임의 입자만 업로드한다. 메시 입자는 모델의 각 메시와 인스턴스 스트림을 함께 제출한다.
HRESULT CEffectV2Object::Render_Particles(const uint32_t iPass)
{
	if (FAILED(Build_ParticleInstances()))
	{
		return Fail_Render("Particle instance upload failed.");
	}

	if (Is_MeshParticle())
	{
		const uint32_t iCount = (std::min)(m_iMeshInstanceCapacity, static_cast<uint32_t>(m_ParticleInstances.size()));

		if (0u == iCount)
		{
			return S_OK;
		}

		for (uint32_t iMesh = 0u; iMesh < m_pModel->Get_NumMeshes(); ++iMesh)
		{
			if (FAILED(m_pShader->Begin(iPass)) || FAILED(m_pModel->Render_Instanced(
													   iMesh,
													   m_pMeshInstanceBuffer.Get(),
													   sizeof(Engine::VTXEFFECT_PARTICLE),
													   iCount)))
			{
				return Fail_Render("Mesh particle draw failed.");
			}
		}

		return S_OK;
	}

	if (0u == m_pParticleBuffer->Get_InstanceCount())
	{
		return S_OK;
	}

	if (FAILED(m_pShader->Begin(iPass)) || FAILED(m_pParticleBuffer->Render()))
	{
		return Fail_Render("Particle draw failed.");
	}

	return S_OK;
}

// 궤적을 그릴 점이 부족하면 S_FALSE다. 업로드 실패와 구별해 이번 그리기만 생략한다.
HRESULT CEffectV2Object::Render_Trail(const uint32_t iPass)
{
	const HRESULT hGeometry = Build_TrailGeometry();

	if (FAILED(hGeometry))
	{
		return Fail_Render("Trail geometry upload failed.");
	}

	if (S_FALSE == hGeometry)
	{
		return S_OK;
	}

	if (FAILED(m_pShader->Begin(iPass)) || FAILED(m_pTrailBuffer->Bind_Resources()) || FAILED(m_pTrailBuffer->Render()))
	{
		return Fail_Render("Trail draw failed.");
	}

	return S_OK;
}

// 어느 그리기에서 실패했는지 기록한다. 진단 파일 작성 실패가 원래 렌더링 실패를 가리지 않도록 한다.
HRESULT CEffectV2Object::Fail_Render(const char* reason)
{
	m_strStatus = reason;

	try
	{
		Write_EffectFailureDiagnostic(
			"V2.render",
			"effect=" + m_CreationDesc.strDiagnosticEffectId + " group=" + m_CreationDesc.strDiagnosticGroupId +
				" mesh=" + m_CreationDesc.strMeshAssetId +
				" base=" + m_CreationDesc.TextureAssetIds[static_cast<size_t>(TEXTURE_INPUT::BASE)] +
				" shape=" + std::to_string(static_cast<unsigned int>(m_eShape)) + " hr=0x80004005 reason=" + reason);
	}
	catch (...)
	{
	}

	return E_FAIL;
}

// 끝났거나 숨겨진 이펙트는 제출 없이 성공 처리한다. 표시 중인 V2 객체는 제출 단계의 실패 범위와 오류를 남긴다.
// 가상 호출 경로 · CEffectV2Object::Submit_Presentation(EffectV2_Object.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
HRESULT CEffectV2Object::Submit_Presentation()
{
	if (m_bFinished || m_bHidden)
	{
		return S_OK;
	}

	m_ePresentationFailureScope = Engine::PRESENTATION_FAILURE_SCOPE::NONE;
	Engine::CPresentation_Manager& Presentation = Engine::CPresentation_Manager::Get();

	const SCREEN_POST_PARAMS& S = m_Params.ScreenPost;

	// 판단 1. SCREEN_POST_PROFILE::TEXTURED_OVERLAY 상태에 들어온 경우의 동작은
	// Register_ProviderScreenOverlayExpectation 호출로 처리한다.
	if (SCREEN_POST_PROFILE::TEXTURED_OVERLAY == S.eProfile)
	{
		Presentation.Register_ProviderScreenOverlayExpectation(1u, 1u);
		Engine::PRESENTATION_SCREEN_OVERLAY_DESC Overlay;
		Overlay.fSampleTimeSeconds = (std::max)(0.f, m_fTime);
		Overlay.vPosition = S.Evaluate_OverlayPosition(Life_Ratio());

		// Screen overlays share the authored scale curve/envelope with world effects.
		// Keep a positive footprint at the first sample instead of submitting a singular scale.
		const float3_t scale = m_Params.Scale.Evaluate(Life_Ratio());
		const float envelope = Scale_Envelope();
		Overlay.vScale = {
			(std::max)(0.001f, std::fabs(S.vOverlayScale.x * scale.x) * envelope),
			(std::max)(0.001f, std::fabs(S.vOverlayScale.y * scale.y) * envelope)};
		Overlay.fRotationDegrees = S.fOverlayRotationDegrees;
		Overlay.bDisplaySpace = S.bDisplaySpace;
		Overlay.vTint = S.vTint;
		Overlay.fAlpha = Saturate(ScreenPost_Intensity()) * Alpha_Envelope();
		Overlay.eColorSpace = m_Params.bColorTexturesSRGB ? Engine::PRESENTATION_SCREEN_OVERLAY_COLOR_SPACE::SRGB
														  : Engine::PRESENTATION_SCREEN_OVERLAY_COLOR_SPACE::LINEAR;
		Overlay.pTexture = m_Textures[static_cast<size_t>(TEXTURE_INPUT::BASE)];

		const HRESULT hResult = Presentation.Add_ScreenOverlay(Overlay);

		if (FAILED(hResult))
		{
			m_ePresentationFailureScope = Presentation.Get_LastFailureScope();
			m_strStatus = "Textured screen overlay submission failed.";
		}

		return hResult;
	}

	Presentation.Register_ProviderSubmissionExpectation(0u, 0u, 1u, 1u);
	Engine::PRESENTATION_SCREEN_POST_DESC Post;

	switch (S.eProfile)
	{
	case SCREEN_POST_PROFILE::RGB_NOISE:
		Post.eProfile = Engine::PRESENTATION_SCREEN_POST_PROFILE::RGB_NOISE_RECONSTRUCTED;
		break;
	case SCREEN_POST_PROFILE::FILM_NOISE:
		Post.eProfile = Engine::PRESENTATION_SCREEN_POST_PROFILE::FILM_NOISE_RECONSTRUCTED;
		break;
	case SCREEN_POST_PROFILE::CHROMATIC_ABERRATION:
		Post.eProfile = Engine::PRESENTATION_SCREEN_POST_PROFILE::CHROMATIC_ABERRATION_RECONSTRUCTED;
		break;
	default:
		Post.eProfile = Engine::PRESENTATION_SCREEN_POST_PROFILE::ZOOM_BLUR_RECONSTRUCTED;
		break;
	}

	Post.iSourceOrder = 0u;
	Post.iRandomSeed = (std::max)(1u, S.iRandomSeed);
	Post.fSampleTimeSeconds = (std::max)(0.f, m_fTime);
	Post.fIntensity = ScreenPost_Intensity();
	Post.fSecondaryIntensity = (std::max)(0.f, S.fSecondaryIntensity);
	Post.fFrequency = (std::max)(0.f, S.fFrequency);
	Post.vTint = S.vTint;

	const HRESULT hResult = Presentation.Add_ScreenPost(Post);

	if (FAILED(hResult))
	{
		m_ePresentationFailureScope = Presentation.Get_LastFailureScope();
		m_strStatus = "Screen post submission failed.";
	}

	return hResult;
}

// m_fTime, Life_Ratio()를 m_Params.ScreenPost.Evaluate_Intensity에 넘긴다.
f32_t CEffectV2Object::ScreenPost_Intensity() const
{
	return m_Params.ScreenPost.Evaluate_Intensity(m_fTime, Life_Ratio());
}

// 행렬과 이번 표본의 재질 값을 공용 셰이더에 다시 기록한다. 슬롯을 준비할 때는 사용 여부와 실제 SRV를 함께 확인한다.
HRESULT CEffectV2Object::Bind_ShaderResources()
{
	const auto& pShader = m_pShader;
	CGameInstance& GameInstance = CGameInstance::Get();

	if (FAILED(m_pTransformCom->Bind_ShaderResource(pShader, "g_WorldMatrix")) ||
		FAILED(GameInstance.Bind_Transform(pShader, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(GameInstance.Bind_Transform(pShader, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	const PARAMS& P = m_Params;
	const uint32_t iColorClipChannel = static_cast<uint32_t>(P.eColorClipChannel);
	const f32_t fDissolveAmount = Dissolve_Amount();
	const uint32_t iDissolveWarp = P.bDissolveWarp ? 1u : 0u;
	const uint32_t iMaskWarp = P.bMaskWarp ? 1u : 0u;
	const f32_t fLifeRatio = Life_Ratio();
	float4_t vColorMul = P.vColorMul;
	float4_t vColorOffset = P.vColorOffset;

	if (P.bColorMulLerp)
	{
		XMStoreFloat4(&vColorMul, XMVectorLerp(XMLoadFloat4(&P.vColorMul), XMLoadFloat4(&P.vColorMulEnd), fLifeRatio));
	}

	if (P.bColorOffsetLerp)
	{
		XMStoreFloat4(
			&vColorOffset,
			XMVectorLerp(XMLoadFloat4(&P.vColorOffset), XMLoadFloat4(&P.vColorOffsetEnd), fLifeRatio));
	}

	vColorMul.w *= Alpha_Envelope();

	const float4_t* pCameraPosition = GameInstance.Get_CamPosition();
	const float4_t vCameraPosition = nullptr != pCameraPosition ? *pCameraPosition : float4_t(0.f, 0.f, 0.f, 1.f);

	// 판단 1-1. 림 색·세기·유령 알파와 시간, 곱할 색·노이즈·용해·경계 페이드 상수를 같은 셰이더에 넣는다.
	// 앞 바인딩이 실패하면 뒤의 깊이 페이드 입력으로 진행하지 않는다.
	if (FAILED(pShader->Bind_RawValue("g_vCamPosition", &vCameraPosition, sizeof(vCameraPosition))) ||
		FAILED(pShader->Bind_RawValue("g_RimColor", &P.vRimColor, sizeof(P.vRimColor))) ||
		FAILED(pShader->Bind_RawValue("g_RimPower", &P.fRimPower, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_RimIntensity", &P.fRimIntensity, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_GhostAlpha", &P.fGhostAlpha, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_Time", &m_fTime, sizeof(m_fTime))) ||
		FAILED(pShader->Bind_RawValue("g_ColorMul", &vColorMul, sizeof(vColorMul))) ||
		FAILED(pShader->Bind_RawValue("g_ColorOffset", &vColorOffset, sizeof(vColorOffset))) ||
		FAILED(pShader->Bind_RawValue("g_ColorClip", &P.fColorClip, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_ColorClipChannel", &iColorClipChannel, sizeof(iColorClipChannel))) ||
		FAILED(pShader->Bind_RawValue("g_SectorStartDegrees", &P.fSectorStartDegrees, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_SectorDegrees", &P.fSectorDegrees, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_SectorSoftness", &P.fSectorSoftness, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_BloomIntensity", &P.fBloomIntensity, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_SceneBloomScale", &P.fSceneBloomScale, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_DistortionIntensity", &P.fDistortionIntensity, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_UVStart", &P.vUVStart, sizeof(P.vUVStart))) ||
		FAILED(pShader->Bind_RawValue("g_UVSpeed", &P.vUVSpeed, sizeof(P.vUVSpeed))) ||
		FAILED(pShader->Bind_RawValue("g_UVTileCount", &P.vUVTileCount, sizeof(P.vUVTileCount))) ||
		FAILED(pShader->Bind_RawValue("g_NoiseStrength", &P.fNoiseStrength, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_NoiseScale", &P.fNoiseScale, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_NoisePan", &P.vNoisePan, sizeof(P.vNoisePan))) ||
		FAILED(pShader->Bind_RawValue("g_DissolveAmount", &fDissolveAmount, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_DissolveSoftness", &P.fDissolveSoftness, sizeof(f32_t))) ||
		FAILED(pShader->Bind_RawValue("g_DissolveWarp", &iDissolveWarp, sizeof(iDissolveWarp))) ||
		FAILED(pShader->Bind_RawValue("g_MaskWarp", &iMaskWarp, sizeof(iMaskWarp))) ||
		FAILED(pShader->Bind_RawValue("g_SoftFadeDistance", &P.fSoftFadeDistance, sizeof(f32_t))))
	{
		return E_FAIL;
	}

	if (0.f < P.fSoftFadeDistance && FAILED(GameInstance.Bind_RT_SRV(TEXT("Target_Depth"), pShader, "g_DepthTexture")))
	{
		return E_FAIL;
	}

	for (size_t iInput = 0u; iInput < m_Textures.size(); ++iInput)
	{
		const uint32_t iHas = nullptr != m_Textures[iInput] ? 1u : 0u;

		if (FAILED(pShader->Bind_RawValue(TEXTURE_FLAG_CONSTANTS[iInput], &iHas, sizeof(iHas))))
		{
			return E_FAIL;
		}

		// 판단 1. 셰이더에는 각 입력 텍스처의 존재 여부를 먼저 전달한다. 실제로 있는 슬롯만 바인딩해 이전 그리기의 자원이 현재 요소의 선택으로 해석되지 않게 한다.
		if (0u != iHas && FAILED(pShader->Bind_Texture(TEXTURE_CONSTANTS[iInput], m_Textures[iInput])))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// D3D 장치에서 GPU 버퍼를 만들고 결과를 pBuffer에 보관한다. 생성 설명에는 BufferDesc를 사용한다.
HRESULT CEffectV2Object::Upload_MeshParticleInstances()
{
	const uint32_t iMax = (std::min)(MAX_PARTICLE_CAPACITY, (std::max)(1u, m_Params.Particle.iMaxParticles));

	if (nullptr == m_pMeshInstanceBuffer || m_iMeshInstanceCapacity < iMax)
	{
		D3D11_BUFFER_DESC BufferDesc{};
		BufferDesc.ByteWidth = iMax * sizeof(Engine::VTXEFFECT_PARTICLE);
		BufferDesc.Usage = D3D11_USAGE_DYNAMIC;
		BufferDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		BufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		ComPtr<ID3D11Buffer> pBuffer;

		// 판단 1. m_pDevice->CreateBuffer의 성공을 전제로 std::move이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
		if (FAILED(m_pDevice->CreateBuffer(&BufferDesc, nullptr, &pBuffer)))
		{
			return E_FAIL;
		}

		m_pMeshInstanceBuffer = std::move(pBuffer);
		m_iMeshInstanceCapacity = iMax;
	}

	// 판단 2. m_ParticleInstances에서 처리할 원소가 하나도 없을 때 반환할 값은 S_OK이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_ParticleInstances.empty())
	{
		return S_OK;
	}

	D3D11_MAPPED_SUBRESOURCE Mapped{};

	if (FAILED(m_pContext->Map(m_pMeshInstanceBuffer.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &Mapped)))
	{
		return E_FAIL;
	}

	const size_t iCount = (std::min)(m_ParticleInstances.size(), static_cast<size_t>(iMax));
	std::memcpy(Mapped.pData, m_ParticleInstances.data(), iCount * sizeof(Engine::VTXEFFECT_PARTICLE));
	m_pContext->Unmap(m_pMeshInstanceBuffer.Get(), 0u);

	return S_OK;
}

// 호출 위치 · CEffectV2Object::Update
// m_bEmissionStopped 조건이 켜진 경우 이 단계에서 반환한다. Point를 m_TrailPoints의 끝에 추가한다.
void CEffectV2Object::Update_Trail(const f32_t fStep)
{
	const TRAIL_PARAMS& T = m_Params.Trail;

	if (fStep > 0.f)
	{
		const f32_t fAgeStep = fStep / (std::max)(0.001f, T.fPointLifetime);

		for (TRAIL_POINT& Point : m_TrailPoints)
		{
			Point.fAge += fAgeStep;
		}

		m_TrailPoints.erase(
			std::remove_if(
				m_TrailPoints.begin(),
				m_TrailPoints.end(),
				[](const TRAIL_POINT& Point)
				{
					return Point.fAge >= 1.f;
				}),
			m_TrailPoints.end());
	}

	if (m_bEmissionStopped)
	{
		return;
	}

	m_fTrailSampleAccumulator += fStep;

	if (m_fTrailSampleAccumulator < T.fSampleInterval && !m_TrailPoints.empty())
	{
		return;
	}

	m_fTrailSampleAccumulator = 0.f;

	const matrix_t World = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr());
	const vector_t Center = XMVectorSetW(World.r[3], 1.f);
	const vector_t Edge = TRAIL_EDGE_MODE::LOCAL_OFFSET == T.eEdgeMode
							  ? XMVector3TransformCoord(XMLoadFloat3(&T.vEdgeOffset), World)
							  : Center;
	f32_t fDistance = 0.f;

	// 판단 1. m_TrailPoints에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!m_TrailPoints.empty())
	{
		fDistance = XMVectorGetX(XMVector3Length(Center - XMLoadFloat3(&m_TrailPoints.back().vCenter)));

		if (fDistance < T.fMinDistance)
		{
			return;
		}
	}

	m_fTrailCumulativeDistance += fDistance;
	TRAIL_POINT Point;
	Point.vCenter = To_Float3(Center);
	Point.vEdge = To_Float3(Edge);
	Point.fAge = 0.f;
	Point.fCumulativeDistance = m_fTrailCumulativeDistance;
	m_TrailPoints.push_back(Point);

	const uint32_t iMaxPoints = (std::min)(MAX_TRAIL_POINTS, (std::max)(2u, T.iMaxPoints));

	while (m_TrailPoints.size() > iMaxPoints)
	{
		m_TrailPoints.erase(m_TrailPoints.begin());
	}
}

// m_TrailPoints.size() 값이 2u 미만인 경우 S_FALSE를 반환한다. m_TrailVertices에 보관한 항목을 비운다. Vertex 항목을 m_TrailVertices 끝에 추가해 수집한 순서를 보존한다.
HRESULT CEffectV2Object::Build_TrailGeometry()
{
	const TRAIL_PARAMS& T = m_Params.Trail;
	const uint32_t iMaxPoints = (std::min)(MAX_TRAIL_POINTS, (std::max)(2u, T.iMaxPoints));

	if (m_TrailPoints.size() < 2u)
	{
		return S_FALSE;
	}

	const float4_t* pCameraPosition = CGameInstance::Get().Get_CamPosition();

	const vector_t CameraPosition = nullptr != pCameraPosition ? XMLoadFloat4(pCameraPosition) : XMVectorZero();
	const size_t iCount = m_TrailPoints.size();

	m_TrailVertices.clear();
	m_TrailIndices.clear();

	for (size_t iPoint = 0u; iPoint < iCount; ++iPoint)
	{
		const TRAIL_POINT& Point = m_TrailPoints[iPoint];
		const vector_t Center = XMLoadFloat3(&Point.vCenter);
		vector_t First = Center;
		vector_t Second = XMLoadFloat3(&Point.vEdge);

		if (TRAIL_EDGE_MODE::LOCAL_OFFSET != T.eEdgeMode)
		{
			const vector_t Previous = XMLoadFloat3(&m_TrailPoints[iPoint > 0u ? iPoint - 1u : iPoint].vCenter);
			const vector_t Next = XMLoadFloat3(&m_TrailPoints[iPoint + 1u < iCount ? iPoint + 1u : iPoint].vCenter);
			vector_t Tangent;

			// 판단 1. XMVector3Cross도 Tangent를 사용하므로 먼저 Normalize_Safe의 결과를 확인한다. 이 항목은 건너뛴다.
			if (!Normalize_Safe(Next - Previous, Tangent))
			{
				continue;
			}

			vector_t Side;

			if (TRAIL_EDGE_MODE::CENTERLINE_CAMERA == T.eEdgeMode)
			{
				if (!Normalize_Safe(XMVector3Cross(CameraPosition - Center, Tangent), Side))
				{
					continue;
				}
			}
			else if (
				!Normalize_Safe(XMVector3Cross(XMVectorSet(0.f, 1.f, 0.f, 0.f), Tangent), Side) &&
				!Normalize_Safe(XMVector3Cross(XMVectorSet(1.f, 0.f, 0.f, 0.f), Tangent), Side))
			{
				continue;
			}

			const f32_t fWidth =
				(T.fStartWidth + (T.fEndWidth - T.fStartWidth) * Saturate(Point.fAge)) * m_vOccurrenceScale.x;

			First = Center - Side * (fWidth * 0.5f);
			Second = Center + Side * (fWidth * 0.5f);
		}

		const f32_t fU =
			T.fTilingDistance > 0.f ? Point.fCumulativeDistance / T.fTilingDistance : static_cast<f32_t>(iPoint);
		const f32_t fAlpha = T.bFadeWithAge ? 1.f - Saturate(Point.fAge) : 1.f;
		Engine::VTXEFFECT_TRAIL Vertex;
		Vertex.vColor = float4_t(1.f, 1.f, 1.f, fAlpha);
		Vertex.vPosition = To_Float3(First);
		Vertex.vTexcoord = float2_t(fU, 0.f);
		m_TrailVertices.push_back(Vertex);
		Vertex.vPosition = To_Float3(Second);
		Vertex.vTexcoord = float2_t(fU, 1.f);
		m_TrailVertices.push_back(Vertex);
	}

	if (m_TrailVertices.size() < 4u)
	{
		return S_FALSE;
	}

	for (uint32_t iBase = 0u; iBase + 3u < m_TrailVertices.size(); iBase += 2u)
	{
		m_TrailIndices.push_back(iBase);
		m_TrailIndices.push_back(iBase + 1u);
		m_TrailIndices.push_back(iBase + 2u);
		m_TrailIndices.push_back(iBase + 1u);
		m_TrailIndices.push_back(iBase + 3u);
		m_TrailIndices.push_back(iBase + 2u);
	}

	if (nullptr == m_pTrailBuffer || m_iTrailBufferPoints < iMaxPoints)
	{
		unique_ptr<Engine::CVIBuffer_DynamicTrail> Buffer =
			Engine::CVIBuffer_DynamicTrail::Create(m_pDevice, m_pContext, iMaxPoints);

		if (nullptr == Buffer)
		{
			return E_FAIL;
		}

		m_pTrailBuffer = std::move(Buffer);
		m_iTrailBufferPoints = iMaxPoints;
	}

	return m_pTrailBuffer->Update_Geometry(
		span<const Engine::VTXEFFECT_TRAIL>(m_TrailVertices),
		span<const uint32_t>(m_TrailIndices));
}

// 호출 위치 · CEffectV2Object::Render
// 셰이더의 "g_DecalWorldInverse", "g_ViewMatrixInverse", "g_ProjMatrixInverse" 슬롯을 현재 그리기 입력으로 바인딩한다. WorldInverse는 "g_DecalWorldInverse"에 전달한다.
HRESULT CEffectV2Object::Render_Decal(const uint32_t iPass)
{
	CGameInstance& GameInstance = CGameInstance::Get();

	const float4x4_t* pViewInverse = GameInstance.Get_InverseTransform(D3DTS::VIEW);
	const float4x4_t* pProjInverse = GameInstance.Get_InverseTransform(D3DTS::PROJ);

	if (nullptr == pViewInverse || nullptr == pProjInverse)
	{
		return E_FAIL;
	}

	const matrix_t World = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr());
	vector_t Determinant = XMMatrixDeterminant(World);

	// 판단 1. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
	if (std::fabs(XMVectorGetX(Determinant)) <= 1e-12f)
	{
		return E_FAIL;
	}

	float4x4_t WorldInverse;

	XMStoreFloat4x4(&WorldInverse, XMMatrixInverse(&Determinant, World));

	const DECAL_PARAMS& D = m_Params.Decal;
	float3_t vDecalUp;

	XMStoreFloat3(&vDecalUp, XMVector3Normalize(World.r[1]));

	// 판단 1-1. 데칼은 역투영·깊이·위쪽 축과 경계 기준뿐 아니라 실제 깊이·법선·수신체 화면 자료를 필요로 한다.
	// 먼저 실패한 입력에서 반환하고 블렌드 패스는 고르지 않는다.
	if (FAILED(m_pShader->Bind_Matrix("g_DecalWorldInverse", &WorldInverse)) ||
		FAILED(m_pShader->Bind_Matrix("g_ViewMatrixInverse", pViewInverse)) ||
		FAILED(m_pShader->Bind_Matrix("g_ProjMatrixInverse", pProjInverse)) ||
		FAILED(m_pShader->Bind_RawValue("g_DecalSize", &D.vSize, sizeof(D.vSize))) ||
		FAILED(m_pShader->Bind_RawValue("g_DecalDepth", &D.fDepth, sizeof(f32_t))) ||
		FAILED(m_pShader->Bind_RawValue("g_DecalEdgeFade", &D.fEdgeFade, sizeof(f32_t))) ||
		FAILED(m_pShader->Bind_RawValue("g_DecalUp", &vDecalUp, sizeof(vDecalUp))) ||
		FAILED(m_pShader->Bind_RawValue("g_DecalNormalCutoff", &D.fNormalCutoff, sizeof(f32_t))) ||
		FAILED(GameInstance.Bind_RT_SRV(TEXT("Target_Depth"), m_pShader, "g_DepthTexture")) ||
		FAILED(GameInstance.Bind_RT_SRV(TEXT("Target_Normal"), m_pShader, "g_NormalTexture")) ||
		FAILED(GameInstance.Bind_RT_SRV(TEXT("Target_PickPos"), m_pShader, "g_DecalReceiverTexture")))
	{
		return E_FAIL;
	}

	const uint32_t iDecalPass = BLEND_MODE::ADDITIVE == m_Params.eBlend   ? 1u
								: BLEND_MODE::MULTIPLY == m_Params.eBlend ? 2u
																		  : 0u;

	UNREFERENCED_PARAMETER(iPass);

	if (FAILED(m_pShader->Begin(iDecalPass)) || FAILED(m_pRect->Bind_Resources()) || FAILED(m_pRect->Render()))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 장치와 컨텍스트를 넘겨 이펙트 V2 원형을 만든다. 원형 초기화가 실패하면 임시 객체를 해제하고 nullptr를 반환한다.
unique_ptr<Client::CEffectV2Object> CEffectV2Object::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	unique_ptr<CEffectV2Object> Instance(new CEffectV2Object(std::move(pDevice), std::move(pContext)));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(Instance->Initialize_Prototype()))
	{
		return nullptr;
	}

	return Instance;
}

// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 원형 태그를 찾은 뒤 가상 호출한다. pArg는 이번 인스턴스의 초기화 입력이다.
shared_ptr<CPrototype> CEffectV2Object::Clone(void* pArg)
{
	shared_ptr<CEffectV2Object> Instance(new CEffectV2Object(m_pDevice, m_pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(Instance->Initialize(pArg)))
	{
		return nullptr;
	}

	return Instance;
}
NS_END
