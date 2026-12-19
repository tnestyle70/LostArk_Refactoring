#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Engine)
class CModel;
class CShader;
NS_END

NS_BEGIN(Client)

struct MAP_ASSET_ENTRY;

class CMapAssetPreview final
{
public:
	static constexpr const wchar_t* SHADER_PROTOTYPE_TAG = L"Prototype_Component_Shader_MapAssetPreview";

public:
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Handle_LevelTransition
	void Reset_LevelResources();

	// 호출 위치 · MapTool.cpp의 CMapTool::Select_Asset
	HRESULT Select_Asset(uint32_t prototypeLevelIndex, const MAP_ASSET_ENTRY& asset);
	// 저작 서비스가 main thread에서 준비한 CModel을 차용 소유한다. 준비 실패는 기존 preview를 보존한다.
	// 대표 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Poll (prototypeLevelIndex에 completed.selection.levelIndex 전달)
	HRESULT Select_Model(
		uint32_t prototypeLevelIndex, shared_ptr<CModel> model, const string& label, const string& modelPath);
	// 두 RT의 모델 중심·거리·회전을 원본 기준으로 맞춰 형상 차이를 비교한다.
	// 대표 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Poll
	void Copy_CameraFrom(const CMapAssetPreview& source);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_AssetPreview
	HRESULT Render(uint32_t width, uint32_t height);

	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_AssetPreview (deltaX에 io.MouseDelta.x 전달)
	void Orbit(f32_t deltaX, f32_t deltaY);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_AssetPreview (wheelDelta에 io.MouseWheel 전달)
	void Zoom(f32_t wheelDelta);
	// 대표 호출 위치 · MapAssetPreview.cpp의 CMapAssetPreview::Initialize
	void Reset_Camera();

	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_AssetPreview
	// nullptr 값이 m_pModel와 다른지 확인한다.
	bool_t Has_Asset() const
	{
		return nullptr != m_pModel;
	}
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_AssetPreview (반환값을 pTexture에 저장)
	// m_pColorSRV의 Get를 호출해 그 결과를 반환한다.
	ID3D11ShaderResourceView* Get_TextureView() const
	{
		return m_pColorSRV.Get();
	}

	// 소유 객체의 m_AssetId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Render_AssetPreview(MapTool.cpp)
	const string& Get_AssetId() const
	{
		return m_AssetId;
	}
	// 소유 객체의 m_Label에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Render_AssetPreview(MapTool.cpp)
	const string& Get_Label() const
	{
		return m_Label;
	}
	// 소유 객체의 m_ModelPath에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Render_AssetPreview(MapTool.cpp)
	const string& Get_ModelPath() const
	{
		return m_ModelPath;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapModelLowPolyService::Render_Preview(MapModelLowPolyService.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_AssetPreview
	uint32_t Get_MeshCount() const;
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_AssetPreview (반환값을 dimensions에 저장)
	float3_t Get_Dimensions() const;

private:
	// 호출 위치 · MapAssetPreview.cpp의 CMapAssetPreview::Render
	HRESULT Ensure_RenderTarget(uint32_t width, uint32_t height);
	// 호출 위치 · MapAssetPreview.cpp의 CMapAssetPreview::Render
	HRESULT Render_Model();

private:
	ComPtr<ID3D11Device> m_pDevice = {nullptr};
	ComPtr<ID3D11DeviceContext> m_pContext = {nullptr};

	ComPtr<ID3D11Texture2D> m_pColorTexture = {nullptr};
	ComPtr<ID3D11RenderTargetView> m_pColorRTV = {nullptr};
	ComPtr<ID3D11ShaderResourceView> m_pColorSRV = {nullptr};
	ComPtr<ID3D11Texture2D> m_pDepthTexture = {nullptr};
	ComPtr<ID3D11DepthStencilView> m_pDepthDSV = {nullptr};
	uint32_t m_iTargetWidth = {};
	uint32_t m_iTargetHeight = {};

	shared_ptr<CShader> m_pShader = {nullptr};
	shared_ptr<CModel> m_pModel = {nullptr};

	string m_AssetId;
	string m_Label;
	string m_ModelPath;
	string m_Status = "Select an asset from the Palette.";

	float3_t m_vBoundsCenter = {};
	float3_t m_vHalfExtent = {};
	f32_t m_fBoundsRadius = 1.f;
	f32_t m_fYaw = {};
	f32_t m_fPitch = {};
	f32_t m_fZoom = 1.f;
	bool_t m_bDirty = true;

public:
	// 대표 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Poll (pDevice에 state.device 전달)
	HRESULT Initialize(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
};

NS_END
