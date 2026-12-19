#pragma once

#include "Client_Defines.h"
#include "MapLightDocument.h"
#include "PresentationProvider.h"

NS_BEGIN(Client)

class CMapLightPresentationRuntime final : public IPresentationProvider,
										   public enable_shared_from_this<CMapLightPresentationRuntime>
{
public:
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (path에 descriptor.sourceLights 전달)
	bool_t Load(const std::filesystem::path& path, const string& expectedAreaId);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize (areaId에 pEntry->pMapAreaId 전달)
	bool_t Load_Runtime(const string& areaId);
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::StageMapLightPreview
	bool_t Replace_Document(const CMapLightDocument& document);
	// Per-frame presentation translation; the authored light document stays unchanged.
	bool_t Submit_Frame(const float3_t& worldOffset = {});
	virtual HRESULT Submit_Presentation() override;
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	void Clear();

	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail (반환값을 sceneScale에 저장)
	// s_fSceneIntensityMultiplier에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	static f32_t Get_SceneIntensityMultiplier()
	{
		return s_fSceneIntensityMultiplier;
	}
	// m_Document.Is_Ready에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_Ready() const
	{
		return m_Document.Is_Ready();
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAreaLightAuthoringSession::Open(AreaLightAuthoringSession.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}
	// 소유 객체의 m_Document에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_KoukuSaydonArena::Debug_ActivateGate(Level_KoukuSaydonArena.cpp)
	const CMapLightDocument& Get_Document() const
	{
		return m_Document;
	}

private:
	friend class CRenderingProfileService;
	/* The one active scene commits its validated scalar after all fallible render changes.
	   Providers read it at submission, after the current frame has selected its scene. */
	// 호출 위치 · RenderingProfileService.cpp의 CRenderingProfileService::Commit_Resolved
	// multiplier 값을 s_fSceneIntensityMultiplier에 기록한다.
	static void Commit_SceneIntensityMultiplier(const f32_t multiplier)
	{
		s_fSceneIntensityMultiplier = multiplier;
	}
	inline static f32_t s_fSceneIntensityMultiplier = 1.f;
	CMapLightDocument m_Document;
	float3_t m_FrameWorldOffset{};
	string m_Status = "Map light presentation is not loaded";
};

NS_END
