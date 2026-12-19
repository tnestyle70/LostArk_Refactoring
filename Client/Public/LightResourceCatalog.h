#pragma once

#include "Client_Defines.h"
#include "Engine_RenderTypes.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// RenderingWorkbench_Lighting.cpp의 Lighting_MapResource에서 eType·fBrightness 필드에 값을 기록한다.
// RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail에서 fBrightness·fFalloffExponent 값을 읽는다.
struct LIGHT_RESOURCE final
{
	//해당 조명을 구분 짓는 Id? 화면에 표시되는 것과 다른 Id?
	string strLightResourceId;
	//사용자가 짓는 조명 이름
	string strDisplayName;

	string strDefaultAnchorKind = "BOSS";

	LIGHT eType = LIGHT::POINT;

	float3_t vLocalOffset = {0.f, 8.f, 0.f};
	float3_t vLocalRotationDegrees = {90.f, 0.f, 0.f};

	f32_t fRangeMeters = 16.f;
	f32_t fFalloffExponent = 2.f;
	//둘 다 cos인 이유는 스포트라이트 시작점, 즉 광원을 기준으로 바닥에 수직선을 내리고, 그 선을 기준으로 벌어지는
	//각도를 기준으로 inner cone,outer cone을 계산을 하기 때문이다.

	//스포트라이트 내부 각도, 광원 기준으로 바닥을 쐈을 때, 수직선 기준으로 벌어지는 각도를 의미한다
	//각도가 커질 수록 점점 더 내부 빛이 밝아진다.
	f32_t fInnerConeDegrees = 12.f;
	//스포트라이트 외부,즉 전체 범위를 의미한다. 스포트라이트의 전체적인 라이트 범위를 의미한다.
	f32_t fOuterConeDegrees = 26.f;
	//조명 색상
	float4_t vColor = {1.f, 1.f, 1.f, 1.f};
	//조명 밝기
	f32_t fBrightness = 4.f;
};

/* Authoring edits never mutate the admitted Product catalog. */
class CLightResourceCatalog final
{
public:
	// 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Initialize
	bool_t Load_Runtime(string& status);
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Reload_Runtime(string& status);
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Load_Authored(string& status);
	// 시작 시 레벨에 게시된 조명을 등록한다. 저작 세션의 원문은 도구가 요청할 때 읽는다.
	bool_t Refresh_RuntimeMapResources(const string& areaId, string& status);
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Refresh_MapResources(const string& areaId, string& status);
	// 소유 객체의 m_ResourceView에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Update_CompositionResources(AuthoringPreviewUpdate.cpp)
	const vector<LIGHT_RESOURCE>& Get_Resources() const
	{
		return m_ResourceView;
	}
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	const LIGHT_RESOURCE* Find_Resource(string_view id) const;
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_FearPresentation (id에 resource.strAssetId 전달)
	const LIGHT_RESOURCE* Find_RuntimeResource(string_view id) const;
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightingWorkbench (id에 resource.strLightResourceId 전달)
	bool_t Is_MapResource(string_view id) const;
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Update(const LIGHT_RESOURCE& resource, string& status);
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Delete(string_view id, string& status);
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Save_Authored(string& status);
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	bool_t Publish_Runtime(string& status) const;
	static bool_t Validate_Resource(const LIGHT_RESOURCE& resource, string& status);
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
	static bool_t Try_BuildLightDesc(
		const LIGHT_RESOURCE& resource,
		const float4x4_t& pivot,
		f32_t brightnessMultiplier,
		LIGHT_DESC& light,
		string& status);
	// MAP definitions store world positions. Actor anchors retarget their focus
	// to the actual actor height before applying the occurrence's local pivot.
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Collect_FrameLights 내부 람다 (anchorKind에 row.lightBox.Anchor.strAnchorKind 전달)
	static bool_t Try_BuildAnchoredLightDesc(
		const LIGHT_RESOURCE& resource,
		string_view anchorKind,
		const float4x4_t& pivot,
		f32_t anchorHeight,
		f32_t brightnessMultiplier,
		LIGHT_DESC& light,
		string& status);
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightCategory (type에 light.kind 전달)
	static const char* Kind_Name(LIGHT type);
	static bool_t Run_Publisher(const std::filesystem::path& relativeScript, const wstring& arguments, string& status);

private:
	void Rebuild_ResourceView();
	vector<LIGHT_RESOURCE> m_Authored;
	vector<LIGHT_RESOURCE> m_Runtime;
	vector<LIGHT_RESOURCE> m_MapAuthored;
	vector<LIGHT_RESOURCE> m_MapAssetManager;
	vector<LIGHT_RESOURCE> m_ResourceView;
	string m_MapAreaId;
	string m_SourceBytes;
	uint32_t m_Revision = 1u;
	uint32_t m_NextOrdinal = 1u;
	bool_t m_AuthoredReady = false;

public:
	// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightingWorkbench
	bool_t Create(const string& name, const string& anchor, LIGHT type, string& outId, string& status);
};

NS_END
