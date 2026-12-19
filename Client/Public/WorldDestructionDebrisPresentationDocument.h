#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CWorldDestructionProjectionDocument;

// Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_PrepareActionWorkbenchDestruction에서 SuppressionAliasPlacementIds·fGravityScale 값을 읽는다.
struct WORLD_DESTRUCTION_DEBRIS_EMITTER final
{
	uint64_t iSourceRuntimePlacementId = 0u;
	vector<uint64_t> SuppressionAliasPlacementIds;
	float3_t vSpawnOffset{};
	float3_t vDirection = {0.f, 1.f, 0.f};
	f32_t fSpeedMetersPerSecond = 0.f;
	f32_t fGravityScale = 1.f;
	f32_t fLifetimeSeconds = 4.f;
};

// WorldDestructionDebrisPresentationDocument.cpp의 CWorldDestructionDebrisPresentationDocument::Parse_Text에서 Emitters·strGroupId 값을 읽는다.
struct WORLD_DESTRUCTION_DEBRIS_PROFILE final
{
	string strGroupId;
	string strMutationId;
	string strBindingId;
	vector<WORLD_DESTRUCTION_DEBRIS_EMITTER> Emitters;
};

class CWorldDestructionDebrisPresentationDocument final
{
public:
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	bool_t Load(const std::filesystem::path& path, string& outStatus);
	// 호출 위치 · WorldDestructionDebrisPresentationDocument.cpp의 CWorldDestructionDebrisPresentationDocument::Load
	// committed의 값을 출력 참조 outDocument로 옮긴다.
	static bool_t Parse_Text(
		string_view text, CWorldDestructionDebrisPresentationDocument& outDocument, string& outStatus);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	bool_t Validate_Against(const CWorldDestructionProjectionDocument& projection, string& outStatus) const;
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	void Clear();

	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Update_SourceTransitions
	// 현재 m_isReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_isReady;
	}
	// 소유 객체의 m_strAreaId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_ValtanArena::Initialize(Level_ValtanArena.cpp)
	const string& Get_AreaId() const
	{
		return m_strAreaId;
	}
	// 소유 객체의 m_strCombatRuntimeRevision에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CWorldDestructionDebrisPresentationRuntime::Update_SourceTransitions(WorldDestructionDebrisPresentationRuntime.cpp)
	const string& Get_CombatRuntimeRevision() const
	{
		return m_strCombatRuntimeRevision;
	}
	// 소유 객체의 m_Profiles에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<WORLD_DESTRUCTION_DEBRIS_PROFILE>& Get_Profiles() const
	{
		return m_Profiles;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation (groupId에 event.strGroupId 전달)
	const WORLD_DESTRUCTION_DEBRIS_PROFILE* Find_Group(string_view groupId) const;
	// Find_Group에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	const WORLD_DESTRUCTION_DEBRIS_PROFILE* Find_Profile(string_view groupId) const
	{
		return Find_Group(groupId);
	}

private:
	string m_strAreaId;
	string m_strCombatRuntimeRevision;
	vector<WORLD_DESTRUCTION_DEBRIS_PROFILE> m_Profiles;
	bool_t m_isReady = false;
};

NS_END
