#include "Effect_DocumentRenderer_Internal.h"
#include "Client_StdDefines.h"
#include <d3d11sdklayers.h>
#include <bit>
#include <cctype>
#include <cstring>
#include "Model.h"
#include "Shader.h"
#include "Engine_RenderTypes.h"
#include "VIBuffer_DynamicTrail.h"
#include "VIBuffer_ParticleRect.h"
#include "VIBuffer_Rect.h"

NS_BEGIN(Client)

// 이펙트 문서 렌더러가 자원을 준비·바인딩할 D3D 장치와 컨텍스트의 COM 참조를 인계받는다.
// 생성 위치 · CEffectObject::CEffectObject(Effect_Object.cpp)에서 이 형식의 소유 객체를 생성한다.
CEffectDocumentRenderer::CEffectDocumentRenderer(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pDevice(std::move(pDevice)), m_pContext(std::move(pContext))
{
}

CEffectDocumentRenderer::~CEffectDocumentRenderer() = default;

// 직접 호출 · CEffectDocumentRenderer::Render_Decal(Effect_DocumentRenderer_Geometry.cpp)
// 준비한 읽기 전용 문서가 있으면 해당 문서를, 없으면 기존 문서를 반환한다.
const EFFECT_DOCUMENT_DESC& CEffectDocumentRenderer::Get_StagedDocument() const
{
	return nullptr != m_pPreparedDocument && nullptr != m_pPreparedDocument->pImmutableDocument
			   ? *m_pPreparedDocument->pImmutableDocument
			   : m_Document;
}

// m_pDevice가 null인 경우 또는 m_pContext가 null인 경우 E_INVALIDARG를 반환한다.
HRESULT CEffectDocumentRenderer::Initialize()
{
	if (nullptr == m_pDevice || nullptr == m_pContext)
	{
		return E_INVALIDARG;
	}

	const shared_ptr<EFFECT_RENDERER_CORE> Core = Acquire_RendererCore(m_pDevice, m_pContext);

	// 판단 1. Core의 멤버 ShaderPrograms에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Core)
	{
		m_strStatus = "Effect renderer core resource creation failed.";
		return E_FAIL;
	}

	m_ShaderPrograms = Core->ShaderPrograms;
	m_pMeshShader = Core->pMeshShader;
	m_pAnimatedModelShader = Core->pAnimatedModelShader;
	m_pNativeScreenPostShader = Core->pNativeScreenPostShader;
	m_pRectShader = Core->pRectShader;
	m_pParticleShader = Core->pParticleShader;
	m_pTrailShader = Core->pTrailShader;
	m_pDecalShader = Core->pDecalShader;
	m_pRect = Core->pRect;
	m_pParticleBuffer = Core->pParticleBuffer;
	m_pWhiteTexture = Core->pWhiteTexture;
	m_pBlackTexture = Core->pBlackTexture;
	m_strStatus = "Effect renderer ready.";

	return S_OK;
}
NS_END
