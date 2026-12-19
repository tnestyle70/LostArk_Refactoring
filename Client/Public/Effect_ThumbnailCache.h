#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "EffectDataFormat.h"

NS_BEGIN(Engine)
class CShader;
NS_END

NS_BEGIN(Client)

class CEffectThumbnailCache final
{
public:
	// Effect_Tool_Detail.cpp의 CEffect_Tool::Render_UVKeyframes에서 지역 선언에 쓰는 형식이다.
	struct RESULT final
	{
		ID3D11ShaderResourceView* pTextureView = nullptr;
		const string* pError = nullptr;
	};

private:
	// Effect_ThumbnailCache.cpp의 CEffectThumbnailCache::Request에서 iLastUsedFrame·strError 필드에 값을 기록한다.
	struct ENTRY final
	{
		ComPtr<ID3D11ShaderResourceView> pTextureView;
		string strError;
		uint64_t iLastUsedFrame = 0u;
	};

public:
	CEffectThumbnailCache(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CEffectThumbnailCache();

public:
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update
	void Begin_Frame(uint64_t iFrameNumber);
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_UVKeyframes (eFileKind에 EFFECT_RESOURCE_FILE_KIND::TEXTURE 전달)
	RESULT Request(const string& strAssetId, EFFECT_RESOURCE_FILE_KIND eFileKind = EFFECT_RESOURCE_FILE_KIND::TEXTURE);
	// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Activate_ResourceCatalogDomain
	void Invalidate(uint64_t iCatalogRevision);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Render
	void Trim();
	// 호출 위치 · Effect_ThumbnailCache.cpp의 CEffectThumbnailCache::Invalidate
	void Clear();
	// 호출 위치 · Effect_ThumbnailCache.cpp의 CEffectThumbnailCache::Request (OutTextureView에 Staged.pTextureView 전달)
	// ColorSRV의 값을 출력 참조 OutTextureView로 옮긴다.
	bool_t Create_ModelThumbnail(
		const std::filesystem::path& Path, ComPtr<ID3D11ShaderResourceView>& OutTextureView, string& strOutError);

private:
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	shared_ptr<Engine::CShader> m_pModelShader;
	unordered_map<string, ENTRY> m_Entries;
	uint64_t m_iFrameNumber = 0u;
	uint64_t m_iCatalogRevision = 0u;
	uint32_t m_iLoadsThisFrame = 0u;

};

NS_END
