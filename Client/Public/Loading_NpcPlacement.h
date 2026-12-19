#pragma once

#include "Loading.h"
#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// Loading_NpcPlacement.cpp의 CLoading_NpcPlacement::Load에서 지역 선언에 쓰는 형식이다.
struct NPC_PLACEMENT_ACTION_BINDING final
{
	string strActionId;
	string strClipName;
	bool_t isLoop = false;
	f32_t fPlaybackRate = 1.f;
	f32_t fBlendSeconds = 0.f;
};

// Loading_NpcPlacement.cpp의 CLoading_NpcPlacement::Load에서 지역 선언에 쓰고, ClientReplication.h의 CNpcActionPresentationRuntime::Resolve_Playback에서 매개변수로 받는다.
struct NPC_PLACEMENT_PRESENTATION_ENTRY final
{
	string strPlacementId;
	/* Empty means the publisher wrote JSON null and the actor catalog owns the
	default. Empty clip names are rejected while loading, so the two meanings do
	not overlap. */
	string strIdleClip;
	string strWalkClip;
	map<string, NPC_PLACEMENT_ACTION_BINDING, std::less<>> ActionBindings;
};

class CLoading_NpcPlacement final : public CLoading
{
public:
	// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_For_Bern
	static void Begin_LevelLoad(uint32_t iLevelIndex);
	// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_For_Bern
	static HRESULT Load(uint32_t iLevelIndex, const char_t* pWorldId);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn (iLevelIndex에 m_Desc.iPrototypeLevelIndex 전달)
	static bool_t Try_Get_Presentation(
		uint32_t iLevelIndex, string_view placementId, NPC_PLACEMENT_PRESENTATION_ENTRY& outEntry);
	static const string& Get_Status();
};

NS_END
