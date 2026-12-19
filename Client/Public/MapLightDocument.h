#pragma once

#include "Client_Defines.h"
#include "Engine_RenderTypes.h"
#include "Engine_Defines.h"

NS_BEGIN(Engine)
class DATA_JSON_VALUE;
NS_END

NS_BEGIN(Client)

// RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail에서 지역 선언에 쓰고, Lighting_MapResource에서 매개변수로 받는다.
struct MAP_POINT_LIGHT_RECORD final
{
	string lightId;
	string sourceLevel;
	string sourceObjectId;
	string displayName;
	string groupId = "default";
	LIGHT kind = LIGHT::POINT;
	LIGHT_RECEIVER receiver = LIGHT_RECEIVER::ALL;
	uint32_t staticShadowChannel = 0u;
	bool_t enabled = true;
	float3_t rotationDegrees = {};
	f32_t innerConeDegrees = 0.f;
	f32_t outerConeDegrees = 0.f;
	float3_t position = {};
	f32_t radiusMeters = 0.f;
	f32_t falloffExponent = 1.f;
	float4_t color = {1.f, 1.f, 1.f, 1.f};
	f32_t brightness = 1.f;
};

/* Strict, read-only projection of an Area's imported point-light layer.
   Static map placements remain the geometry authority; this document restores
   source light actors that the static-placement extractor cannot represent. */
class CMapLightDocument final
{
public:
	static constexpr size_t MAX_LIGHT_COUNT = 512u;

public:
	// 호출 위치 · PointLightFalloffContractHarness.cpp의 wmain
	bool_t Load(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus);
	// 제품은 게시본으로만 읽고 도구는 Load와 Parse로 편집 중인 원문을 읽는다.
	bool_t Load_Product(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus);
	void Clear();
	// 호출 위치 · PointLightFalloffContractHarness.cpp의 wmain
	bool_t Parse(const string& text, const string& expectedAreaId, string& outStatus);
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::StageMapLightPreview
	bool_t Replace_Authored(const vector<MAP_POINT_LIGHT_RECORD>& lights, uint32_t nextOrdinal, string& outStatus);
	// 호출 위치 · PointLightFalloffContractHarness.cpp의 wmain
	string Serialize() const;
	// 대표 호출 위치 · AreaLightAuthoringSession.h의 CAreaLightAuthoringSession::Is_ReadOnly
	// 이 객체에 저장된 m_FormatVersion 값을 반환한다.
	uint32_t Get_FormatVersion() const
	{
		return m_FormatVersion;
	}
	// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::StageMapLightPreview
	// 이 객체에 저장된 m_NextLightOrdinal 값을 반환한다.
	uint32_t Get_NextLightOrdinal() const
	{
		return m_NextLightOrdinal;
	}

	// 대표 호출 위치 · AreaLightAuthoringSession.h의 CAreaLightAuthoringSession::Is_Open
	// 현재 m_isReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_isReady;
	}
	// 소유 객체의 m_AreaId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAreaLightAuthoringSession::Get_AreaId(AreaLightAuthoringSession.h)
	const string& Get_AreaId() const
	{
		return m_AreaId;
	}
	// 소유 객체의 m_Provenance에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · KoukuArenaPresentation::Same_MapLightSource(Level_KoukuSaydonArena.cpp)
	const string& Get_Provenance() const
	{
		return m_Provenance;
	}
	// 소유 객체의 m_Lights에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAreaLightAuthoringSession::Create(AreaLightAuthoringSession.cpp)
	const vector<MAP_POINT_LIGHT_RECORD>& Get_Lights() const
	{
		return m_Lights;
	}

private:
	bool_t Read_Document(const Engine::DATA_JSON_VALUE& root, const string& expectedAreaId, string& outStatus);

private:
	string m_AreaId;
	string m_Provenance;
	vector<MAP_POINT_LIGHT_RECORD> m_Lights;
	bool_t m_isReady = false;
	uint32_t m_FormatVersion = 1u;
	uint32_t m_NextLightOrdinal = 1u;
};

NS_END
