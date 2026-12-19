#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation에서 지역 선언에 쓰는 형식이다.
struct WORLD_DESTRUCTION_PROJECTION_GROUP final
{
	string strGroupId;
	string strMutationId;
	bool_t bRemovesGround = false;
	vector<uint64_t> MemberPlacementIds;
	vector<uint64_t> SuppressionAliasPlacementIds;
};

class CWorldDestructionProjectionDocument final
{
public:
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	bool_t Load(const std::filesystem::path& path, string& outStatus);
	static bool_t Parse_Text(string_view text, CWorldDestructionProjectionDocument& outDocument, string& outStatus);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	void Clear();

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Initialize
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
	// 직접 호출 · CWorldDestructionDebrisPresentationDocument::Validate_Against(WorldDestructionDebrisPresentationDocument.cpp)
	const string& Get_CombatRuntimeRevision() const
	{
		return m_strCombatRuntimeRevision;
	}
	// 소유 객체의 m_Groups에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CWorldDestructionDebrisPresentationDocument::Validate_Against(WorldDestructionDebrisPresentationDocument.cpp)
	const vector<WORLD_DESTRUCTION_PROJECTION_GROUP>& Get_Groups() const
	{
		return m_Groups;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation (groupId에 event.strGroupId 전달)
	const WORLD_DESTRUCTION_PROJECTION_GROUP* Find_Group(string_view groupId) const;

private:
	string m_strAreaId;
	string m_strCombatRuntimeRevision;
	vector<WORLD_DESTRUCTION_PROJECTION_GROUP> m_Groups;
	bool_t m_isReady = false;
};

NS_END
