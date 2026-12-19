#include "Texture.h"
#include "Shader.h"
#include "DirectXTK/DDSTextureLoader.h"
#include "DirectXTK/WICTextureLoader.h"

NS_BEGIN(Engine)

CTexture::CTexture(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext) : CComponent{pDevice, pContext}
{
}

// m_Textures의 ComPtr가 참조를 해제한다. m_SRVs에 복사한 주소에는 별도 Release가 필요 없다.
CTexture::~CTexture()
{
}

// CUI_Sprite가 고른 "g_Texture"는 셰이더 변수 이름이다.
// 컴포넌트는 이미 복제되어 있으므로 여기서는 파일이나 원형 태그를 다시 찾을 필요가 없다.
HRESULT CTexture::Bind_ShaderResource(shared_ptr<CShader> pShader, const char_t* pConstantName, uint32_t iTextureIndex)
{
	// 판단 1. 인덱스는 이 컴포넌트가 소유한 배열 안에서만 유효하다.
	// 변수의 존재와 자료형은 해당 Effect의 정보를 가진 CShader가 검사한다.
	if (iTextureIndex >= m_iNumTextures)
	{
		return E_FAIL;
	}

	return pShader->Bind_Texture(pConstantName, m_Textures[iTextureIndex]);
}

// 하나의 HLSL 배열 변수에 여러 SRV를 넘길 때 쓴다. 호출자는 한 장 이상 준비한 인스턴스를 사용한다.
HRESULT CTexture::Bind_ShaderResources(shared_ptr<CShader> pShader, const char_t* pConstantName)
{
	// ComPtr가 소유하는 참조는 그대로 둔다. SetResourceArray가 요구하는 주소만
	// 이 인스턴스의 m_SRVs에 담으므로 같은 인스턴스의 배열 바인딩은 순서대로 호출한다.
	uint32_t i = 0;

	for (const auto& pTexture : m_Textures)
	{
		m_SRVs[i++] = pTexture.Get();
	}

	return pShader->Bind_Textures(pConstantName, m_SRVs.data(), m_iNumTextures);
}

// Create에서 파일을 읽을 때 순서를 고정한다. 이후 선택할 iTextureIndex는 이 순서를 가리킨다.
HRESULT CTexture::Initialize_Prototype(const tchar_t* pTextureFilePath, uint32_t iNumTextures)
{
	m_iNumTextures = iNumTextures;

	m_Textures.reserve(iNumTextures);

	for (size_t i = 0; i < m_iNumTextures; ++i)
	{
		// 경로 서식에 번호가 있으면 먼저 채운다. _wsplitpath_s가 돌려주는 확장자에는 점이 포함된다.
		tchar_t szTextureFilePath[MAX_PATH] = {};

		wsprintf(szTextureFilePath, pTextureFilePath, i);

		tchar_t szEXT[MAX_PATH] = {};

		_wsplitpath_s(szTextureFilePath, nullptr, 0, nullptr, 0, nullptr, 0, szEXT, MAX_PATH);

		// 판단 1. DDS의 압축과 mip 정보는 DDS 로더가 읽는다. TGA는 지원하지 않는다.
		// 두 로더 모두 UI와 스킬 범위 표시의 기존 색을 유지하도록 sRGB 자동 해석을 끈다.
		ComPtr<ID3D11ShaderResourceView> pSRV;
		HRESULT hr = S_OK;

		if (0 == lstrcmp(szEXT, TEXT(".dds")))
		{
			hr = CreateDDSTextureFromFileEx(
				m_pDevice.Get(),
				szTextureFilePath,
				0,
				D3D11_USAGE_DEFAULT,
				D3D11_BIND_SHADER_RESOURCE,
				0,
				0,
				DDS_LOADER_IGNORE_SRGB,
				nullptr,
				&pSRV);
		}
		else if (0 == lstrcmp(szEXT, TEXT(".tga")))
		{
			hr = E_FAIL;
		}
		else
		{
			hr = CreateWICTextureFromFileEx(
				m_pDevice.Get(),
				szTextureFilePath,
				0,
				D3D11_USAGE_DEFAULT,
				D3D11_BIND_SHADER_RESOURCE,
				0,
				0,
				WIC_LOADER_IGNORE_SRGB,
				nullptr,
				&pSRV);
		}

		// 기존 동작은 hr 실패도 빈 SRV 한 칸으로 남긴다. 실패한 항목만 빼면 다음 인덱스가 당겨진다.
		// 이 함수의 S_OK만으로 모든 파일이 유효하다고 판단할 수 없다.
		m_Textures.push_back(move(pSRV));
	}

	m_SRVs.resize(m_iNumTextures);

	return S_OK;
}

// Clone 초기화 훅이며 현재 추가로 읽거나 변경하는 상태는 없다.
// 호출 위치 · Texture.cpp의 CTexture::Clone
HRESULT CTexture::Initialize(void* pArg)
{
	return S_OK;
}

// 준비한 원형은 CPrototype_Manager가 태그별로 보관한다.
unique_ptr<CTexture> CTexture::Create(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const tchar_t* pTextureFilePath,
	uint32_t iNumTextures)
{
	auto pInstance = unique_ptr<CTexture>(new CTexture(pDevice, pContext));

	// 판단 1. 초기화 자체가 실패하면 소유권을 넘기지 않고 여기서 후보를 해제한다.
	if (FAILED(pInstance->Initialize_Prototype(pTextureFilePath, iNumTextures)))
	{
		MSG_BOX("Failed to Created : CTexture");
		return nullptr;
	}

	return pInstance;
}

// 기본 복사로 SRV 참조를 늘리고 새 컴포넌트를 반환한다. 이미지 파일을 다시 읽는 단계는 없다.
// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype에서 해당 태그의 원형이 이 타입이면 pArg를 이 복제 구현으로 전달한다.
shared_ptr<CPrototype> CTexture::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CTexture>(new CTexture(*this));

	// 판단 1. 인스턴스 초기화가 실패해도 원형과 다른 복제본의 참조는 남는다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		MSG_BOX("Failed to Cloned : CTexture");
		return nullptr;
	}

	return pInstance;
}

NS_END
