#pragma once

#include "Client_StdDefines.h"
#include "MapLightPresentationRuntime.h"

NS_BEGIN(Client)

class CAreaLightAuthoringSession final
{
public:
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::SelectMapLight
	bool_t Open(const string& areaId, string& status);
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Reload(string& status);
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::SelectMapLight
	// m_Document.Is_Ready에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_Open() const
	{
		return m_Document.Is_Ready();
	}
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	// m_Document.Get_FormatVersion의 처리 결과를 호출자가 받는 반환값으로 전달한다.
	bool_t Is_ReadOnly() const
	{
		return m_Document.Get_FormatVersion() != 2u;
	}
	// 영역 조명 저작 세션에 연결한 문서의 Area ID를 반환한다.
	// 직접 호출 위치 · CAreaLightAuthoringSession::Create(AreaLightAuthoringSession.cpp), CAreaLightAuthoringSession::Publish_Runtime(AreaLightAuthoringSession.cpp), CAreaLightAuthoringSession::Reload(AreaLightAuthoringSession.cpp).
	const string& Get_AreaId() const
	{
		return m_Document.Get_AreaId();
	}
	// 소유 객체의 m_Document에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRenderingWorkbench::RenderLightCategory(RenderingWorkbench_Lighting.cpp)
	const CMapLightDocument& Get_Document() const
	{
		return m_Document;
	}
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::UpdateLightingPreview
	// m_Preview의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<CMapLightPresentationRuntime> Get_Preview() const
	{
		return m_Preview;
	}
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Update(const MAP_POINT_LIGHT_RECORD& record, string& status);
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Delete(const string& id, string& status);
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Save_Authored(string& status);
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Publish_Runtime(string& status) const;

private:
	bool_t Commit(vector<MAP_POINT_LIGHT_RECORD> records, uint32_t nextOrdinal, string& status);
	CMapLightDocument m_Document;
	shared_ptr<CMapLightPresentationRuntime> m_Preview;
	std::filesystem::path m_Path;
	string m_SourceBytes;

public:
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightingWorkbench
	bool_t Create(const string& name, LIGHT type, const float3_t& worldPosition, string& outId, string& status);
};

NS_END
