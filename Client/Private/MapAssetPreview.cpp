#include "MapAssetPreview.h"
#include "Client_StdDefines.h"
#include "GameInstance.h"
#include "Loading_MapCatalog.h"
#include "Model.h"
#include "Shader.h"

static constexpr uint32_t MIN_TARGET_SIZE = 256;
static constexpr uint32_t MAX_TARGET_SIZE = 2048;
static constexpr uint32_t TARGET_GRANULARITY = 64;

// 호출 위치 · CMapAssetPreview::Ensure_RenderTarget
// 요청한 타깃 크기를 최소·최대 안으로 제한한 뒤 지원되는 단계 크기로 맞춘다.
static uint32_t QuantizeTargetSize(uint32_t value)
{
	value = (std::max)(MIN_TARGET_SIZE, (std::min)(MAX_TARGET_SIZE, value));
	value = (value + TARGET_GRANULARITY - 1) / TARGET_GRANULARITY * TARGET_GRANULARITY;

	return (std::min)(MAX_TARGET_SIZE, value);
}

// 호출 위치 · CMapAssetPreview::Select_Model
// value.x, value.y, value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t IsFinite(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

NS_BEGIN(Client)
// m_AssetId, m_Label, m_ModelPath에 보관한 항목을 비운다. m_pModel, m_pShader의 참조를 해제한다.
void CMapAssetPreview::Reset_LevelResources()
{
	m_pModel.reset();
	m_pShader.reset();
	m_AssetId.clear();
	m_Label.clear();
	m_ModelPath.clear();
	m_vBoundsCenter = {};
	m_vHalfExtent = {};
	m_fBoundsRadius = 1.f;
	m_Status = "Select an asset from the Palette.";
	Reset_Camera();
}

// 직접 호출 · CMapTool::Select_Asset(MapTool.cpp)
// asset.id 값을 m_AssetId에 대응시켜 기록한다.
HRESULT CMapAssetPreview::Select_Asset(const uint32_t prototypeLevelIndex, const MAP_ASSET_ENTRY& asset)
{
	if (prototypeLevelIndex >= ETOUI(LEVEL::END) || asset.id.empty() || asset.prototypeTag.empty())
	{
		return E_FAIL;
	}

	shared_ptr<CModel> model = std::dynamic_pointer_cast<CModel>(
		CGameInstance::Get().Clone_Prototype(prototypeLevelIndex, asset.prototypeTag));

	const HRESULT result =
		Select_Model(prototypeLevelIndex, std::move(model), asset.label, asset.modelRelativePath.generic_string());

	// 판단 1. result의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 m_AssetId에 asset.id 값을 저장한다.
	if (SUCCEEDED(result))
	{
		m_AssetId = asset.id;
	}

	return result;
}

// 기존 Palette와 저폴리 비교 모두 같은 shader·bounds 검증을 사용한다.
// model은 공유 소유값으로 받아 실패 시 caller의 모델과 이전 preview를 보존한다.
// 호출 위치 · CMapAssetPreview::Select_Asset
HRESULT CMapAssetPreview::Select_Model(
	const uint32_t prototypeLevelIndex, shared_ptr<CModel> stagedModel, const string& label, const string& modelPath)
{
	if (prototypeLevelIndex >= ETOUI(LEVEL::END) || !m_pDevice || !m_pContext)
	{
		return E_INVALIDARG;
	}

	shared_ptr<CShader> stagedShader = m_pShader;

	if (nullptr == stagedShader)
	{
		stagedShader = dynamic_pointer_cast<CShader>(
			CGameInstance::Get().Clone_Prototype(prototypeLevelIndex, SHADER_PROTOTYPE_TAG));

		if (nullptr == stagedShader)
		{
			m_Status = "Preview shader clone failed.";
			return E_FAIL;
		}
	}

	// 판단 1. stagedModel의 멤버 Get_LocalBoundsMin에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == stagedModel || !stagedModel->Has_LocalBounds())
	{
		m_Status = "Selected CModel clone has no valid local bounds.";
		return E_FAIL;
	}

	const float3_t minimum = stagedModel->Get_LocalBoundsMin();
	const float3_t maximum = stagedModel->Get_LocalBoundsMax();
	const float3_t center(
		(minimum.x + maximum.x) * 0.5f,
		(minimum.y + maximum.y) * 0.5f,
		(minimum.z + maximum.z) * 0.5f);
	const float3_t halfExtent(
		(maximum.x - minimum.x) * 0.5f,
		(maximum.y - minimum.y) * 0.5f,
		(maximum.z - minimum.z) * 0.5f);
	const f32_t radius =
		std::sqrt(halfExtent.x * halfExtent.x + halfExtent.y * halfExtent.y + halfExtent.z * halfExtent.z);

	// 판단 2. radius가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!IsFinite(center) || !IsFinite(halfExtent) || !std::isfinite(radius) || radius <= 0.0001f)
	{
		m_Status = "Selected CModel bounds are invalid.";
		return E_FAIL;
	}

	m_pShader = std::move(stagedShader);
	m_pModel = std::move(stagedModel);
	m_AssetId.clear();
	m_Label = label;
	m_ModelPath = modelPath;
	m_vBoundsCenter = center;
	m_vHalfExtent = halfExtent;
	m_fBoundsRadius = radius;
	m_Status = "Preview ready.";
	Reset_Camera();

	return S_OK;
}

void CMapAssetPreview::Copy_CameraFrom(const CMapAssetPreview& source)
{
	// 판단 1. m_vBoundsCenter 갱신에 필요한 source의 조건을 먼저 확인한다. this == &source인 경우에는 이 호출을 끝낸다.
	if (this == &source)
	{
		return;
	}

	const bool changed = m_vBoundsCenter.x != source.m_vBoundsCenter.x ||
						 m_vBoundsCenter.y != source.m_vBoundsCenter.y ||
						 m_vBoundsCenter.z != source.m_vBoundsCenter.z || m_vHalfExtent.x != source.m_vHalfExtent.x ||
						 m_vHalfExtent.y != source.m_vHalfExtent.y || m_vHalfExtent.z != source.m_vHalfExtent.z ||
						 m_fBoundsRadius != source.m_fBoundsRadius || m_fYaw != source.m_fYaw ||
						 m_fPitch != source.m_fPitch || m_fZoom != source.m_fZoom;

	m_vBoundsCenter = source.m_vBoundsCenter;
	m_vHalfExtent = source.m_vHalfExtent;
	m_fBoundsRadius = source.m_fBoundsRadius;
	m_fYaw = source.m_fYaw;
	m_fPitch = source.m_fPitch;
	m_fZoom = source.m_fZoom;
	m_bDirty = m_bDirty || changed;
}

// m_pModel가 null인 경우 또는 m_pShader가 null인 경우 S_FALSE를 반환한다. false 값을 m_bDirty에 기록한다. 입력 width와 height를 Ensure_RenderTarget에 전달한다.
HRESULT CMapAssetPreview::Render(uint32_t width, uint32_t height)
{
	if (nullptr == m_pModel || nullptr == m_pShader)
	{
		return S_FALSE;
	}

	if (FAILED(Ensure_RenderTarget(width, height)))
	{
		m_Status = "Preview render target creation failed.";
		return E_FAIL;
	}

	// 판단 1. 썸네일 입력이 그대로라면 이전 렌더 타깃을 재사용할 수 있다. 필요한 크기의 타깃이 준비된 뒤에만 이전 결과를 반환한다.
	if (!m_bDirty)
	{
		return S_OK;
	}

	ComPtr<ID3D11RenderTargetView> previousRTV;
	ComPtr<ID3D11DepthStencilView> previousDSV;

	m_pContext->OMGetRenderTargets(1, &previousRTV, &previousDSV);

	array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> previousViewports{};
	uint32_t previousViewportCount = static_cast<uint32_t>(previousViewports.size());

	m_pContext->RSGetViewports(&previousViewportCount, previousViewports.data());

	ID3D11ShaderResourceView* nullSRV = nullptr;

	m_pContext->PSSetShaderResources(0, 1, &nullSRV);

	ID3D11RenderTargetView* previewRTV = m_pColorRTV.Get();

	m_pContext->OMSetRenderTargets(1, &previewRTV, m_pDepthDSV.Get());

	const float clearColor[4] = {0.025f, 0.035f, 0.045f, 1.f};

	m_pContext->ClearRenderTargetView(m_pColorRTV.Get(), clearColor);
	m_pContext->ClearDepthStencilView(m_pDepthDSV.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.f, 0);

	D3D11_VIEWPORT previewViewport{};
	previewViewport.Width = static_cast<f32_t>(m_iTargetWidth);
	previewViewport.Height = static_cast<f32_t>(m_iTargetHeight);
	previewViewport.MinDepth = 0.f;
	previewViewport.MaxDepth = 1.f;
	m_pContext->RSSetViewports(1, &previewViewport);

	const HRESULT result = Render_Model();

	ID3D11RenderTargetView* restoredRTV = previousRTV.Get();

	m_pContext->OMSetRenderTargets(1, &restoredRTV, previousDSV.Get());

	if (0 != previousViewportCount)
	{
		m_pContext->RSSetViewports(previousViewportCount, previousViewports.data());
	}

	if (FAILED(result))
	{
		m_Status = "Preview model rendering failed.";
		return E_FAIL;
	}

	m_bDirty = false;
	m_Status = "Preview ready.";

	return S_OK;
}

// 80.f를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
void CMapAssetPreview::Orbit(f32_t deltaX, f32_t deltaY)
{
	m_fYaw += deltaX * 0.01f;
	m_fPitch += deltaY * 0.01f;
	m_fPitch = (std::max)(XMConvertToRadians(-80.f), (std::min)(XMConvertToRadians(80.f), m_fPitch));
	m_bDirty = true;
}

// true 값을 m_bDirty에 기록한다.
void CMapAssetPreview::Zoom(f32_t wheelDelta)
{
	m_fZoom *= std::pow(0.9f, wheelDelta);
	m_fZoom = (std::max)(0.55f, (std::min)(4.f, m_fZoom));
	m_bDirty = true;
}

// m_bDirty를 true로 되돌린다.
void CMapAssetPreview::Reset_Camera()
{
	m_fYaw = XMConvertToRadians(-35.f);
	m_fPitch = XMConvertToRadians(20.f);
	m_fZoom = 1.f;
	m_bDirty = true;
}

// m_pModel가 null인 경우 0u를 반환한다. 그 밖에는 m_pModel->Get_NumMeshes()를 반환한다.
uint32_t CMapAssetPreview::Get_MeshCount() const
{
	return nullptr == m_pModel ? 0u : m_pModel->Get_NumMeshes();
}

// 저장한 각 축의 반길이를 두 배로 만들어 전체 폭·높이·깊이를 반환한다.
float3_t CMapAssetPreview::Get_Dimensions() const
{
	return float3_t(m_vHalfExtent.x * 2.f, m_vHalfExtent.y * 2.f, m_vHalfExtent.z * 2.f);
}

// D3D 장치에서 2D 텍스처를 만들고 결과를 stagedColorTexture에 보관한다. 생성 설명에는 colorDesc를 사용한다.
HRESULT CMapAssetPreview::Ensure_RenderTarget(uint32_t width, uint32_t height)
{
	width = QuantizeTargetSize(width);
	height = QuantizeTargetSize(height);

	if (width == m_iTargetWidth && height == m_iTargetHeight && nullptr != m_pColorSRV && nullptr != m_pDepthDSV)
	{
		return S_OK;
	}

	D3D11_TEXTURE2D_DESC colorDesc{};
	colorDesc.Width = width;
	colorDesc.Height = height;
	colorDesc.MipLevels = 1;
	colorDesc.ArraySize = 1;
	colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	colorDesc.SampleDesc.Count = 1;
	colorDesc.Usage = D3D11_USAGE_DEFAULT;
	colorDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	ComPtr<ID3D11Texture2D> stagedColorTexture;
	ComPtr<ID3D11RenderTargetView> stagedColorRTV;
	ComPtr<ID3D11ShaderResourceView> stagedColorSRV;

	// 판단 1. depthDesc.Width 갱신은 CreateTexture2D 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	// 실패 조건 1. 같은 색 텍스처를 렌더 타깃과 셰이더 입력으로 사용하려면 두 종류의 뷰가 필요하다.
	// 실패 조건 2. 각 자원을 임시 소유한 상태에서 모두 만들고 성공한 묶음만 미리보기로 넘긴다.
	if (FAILED(m_pDevice->CreateTexture2D(&colorDesc, nullptr, &stagedColorTexture)) ||
		FAILED(m_pDevice->CreateRenderTargetView(stagedColorTexture.Get(), nullptr, &stagedColorRTV)) ||
		FAILED(m_pDevice->CreateShaderResourceView(stagedColorTexture.Get(), nullptr, &stagedColorSRV)))
	{
		return E_FAIL;
	}

	D3D11_TEXTURE2D_DESC depthDesc{};
	depthDesc.Width = width;
	depthDesc.Height = height;
	depthDesc.MipLevels = 1;
	depthDesc.ArraySize = 1;
	depthDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
	depthDesc.SampleDesc.Count = 1;
	depthDesc.Usage = D3D11_USAGE_DEFAULT;
	depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;

	ComPtr<ID3D11Texture2D> stagedDepthTexture;
	ComPtr<ID3D11DepthStencilView> stagedDepthDSV;

	if (FAILED(m_pDevice->CreateTexture2D(&depthDesc, nullptr, &stagedDepthTexture)) ||
		FAILED(m_pDevice->CreateDepthStencilView(stagedDepthTexture.Get(), nullptr, &stagedDepthDSV)))
	{
		return E_FAIL;
	}

	m_pColorTexture = std::move(stagedColorTexture);
	m_pColorRTV = std::move(stagedColorRTV);
	m_pColorSRV = std::move(stagedColorSRV);
	m_pDepthTexture = std::move(stagedDepthTexture);
	m_pDepthDSV = std::move(stagedDepthDSV);
	m_iTargetWidth = width;
	m_iTargetHeight = height;
	m_bDirty = true;

	return S_OK;
}

// 셰이더의 "g_WorldMatrix", "g_ViewMatrix", "g_ProjMatrix" 슬롯을 현재 그리기 입력으로 바인딩한다. world는 "g_WorldMatrix"에 전달한다.
HRESULT CMapAssetPreview::Render_Model()
{
	const f32_t aspect = static_cast<f32_t>(m_iTargetWidth) / static_cast<f32_t>(m_iTargetHeight);
	const f32_t verticalFov = XMConvertToRadians(45.f);
	const f32_t horizontalFov = 2.f * std::atan(std::tan(verticalFov * 0.5f) * aspect);
	const f32_t limitingHalfFov = (std::min)(verticalFov, horizontalFov) * 0.5f;
	const f32_t distance = m_fBoundsRadius / (std::max)(0.1f, std::sin(limitingHalfFov)) * m_fZoom;

	const matrix_t worldMatrix = XMMatrixTranslation(-m_vBoundsCenter.x, -m_vBoundsCenter.y, -m_vBoundsCenter.z) *
								 XMMatrixRotationRollPitchYaw(m_fPitch, m_fYaw, 0.f);
	const vector_t eye = XMVectorSet(0.f, 0.f, -distance, 1.f);
	const matrix_t viewMatrix = XMMatrixLookAtLH(eye, XMVectorZero(), XMVectorSet(0.f, 1.f, 0.f, 0.f));
	const f32_t nearPlane = (std::max)(0.001f, distance - m_fBoundsRadius * 1.25f);
	const f32_t farPlane = distance + m_fBoundsRadius * 3.f;
	const matrix_t projectionMatrix = XMMatrixPerspectiveFovLH(verticalFov, aspect, nearPlane, farPlane);

	float4x4_t world{};
	float4x4_t view{};
	float4x4_t projection{};

	XMStoreFloat4x4(&world, worldMatrix);
	XMStoreFloat4x4(&view, viewMatrix);
	XMStoreFloat4x4(&projection, projectionMatrix);

	float3_t cameraPosition{};

	XMStoreFloat3(&cameraPosition, eye);

	const float3_t lightDirection(-0.45f, -0.75f, 0.35f);

	// 실패 조건 1. 월드·뷰·투영 행렬과 조명이 셰이더에 함께 설정되어야 모델을 같은 장면 기준으로 그릴 수 있다.
	// 실패 조건 2. 어느 바인딩이 실패하든 이후 제출을 중단한다.
	if (FAILED(m_pShader->Bind_Matrix("g_WorldMatrix", &world)) ||
		FAILED(m_pShader->Bind_Matrix("g_ViewMatrix", &view)) ||
		FAILED(m_pShader->Bind_Matrix("g_ProjMatrix", &projection)) ||
		FAILED(m_pShader->Bind_RawValue("g_CameraPosition", &cameraPosition, sizeof(cameraPosition))) ||
		FAILED(m_pShader->Bind_RawValue("g_LightDirection", &lightDirection, sizeof(lightDirection))))
	{
		return E_FAIL;
	}

	for (uint32_t meshIndex = 0; meshIndex < m_pModel->Get_NumMeshes(); ++meshIndex)
	{
		const uint32_t hasNormalTexture = m_pModel->Has_MaterialTexture(meshIndex, aiTextureType_NORMALS) ? 1u : 0u;

		// 판단 1. 미리보기 메시마다 자기 재질을 바인딩해야 한다. 재질을 읽지 못한 상태에서 앞 메시의 셰이더 입력을 재사용하지 않는다.
		// 실패 조건 1. 이번 메시의 실제 재질을 바인딩하고 셰이더 패스를 연 뒤에만 그린다.
		// 실패 조건 2. 지정한 메시 제출 자체가 실패해도 미리보기 프레임에 실패를 돌려준다.
		if (FAILED(m_pModel->Bind_Material(m_pShader, "g_DiffuseTexture", meshIndex, aiTextureType_DIFFUSE)) ||
			FAILED(m_pShader->Bind_RawValue("g_HasNormalTexture", &hasNormalTexture, sizeof(hasNormalTexture))) ||
			(0 != hasNormalTexture &&
			 FAILED(m_pModel->Bind_Material(m_pShader, "g_NormalTexture", meshIndex, aiTextureType_NORMALS))) ||
			FAILED(m_pShader->Begin(0)) || FAILED(m_pModel->Render(meshIndex)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// pDevice가 null인 경우 또는 pContext가 null인 경우 E_FAIL로 실패한다. pDevice 값을 m_pDevice에 기록한다.
HRESULT CMapAssetPreview::Initialize(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	// 판단 1. m_pDevice 갱신에 필요한 pDevice의 조건을 먼저 확인한다. nullptr == pDevice || nullptr == pContext인 경우에는
	// E_FAIL를 반환한다.
	if (nullptr == pDevice || nullptr == pContext)
	{
		return E_FAIL;
	}

	m_pDevice = pDevice;
	m_pContext = pContext;
	Reset_Camera();

	return S_OK;
}
NS_END
