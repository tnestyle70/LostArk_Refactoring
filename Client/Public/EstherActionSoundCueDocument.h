#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

enum class ESTHER_ACTION_SOUND_OWNER_KIND : uint8_t
{
	PLAYER_ACTION,
	NPC_ACTION,
	END
};

// 에스더 연출 음향 큐 하나를 소유자 종류·ID 및 행동 ID와 연결한다. Get_Cues를 통해 문서에 등록된 큐를 읽는다.
struct ESTHER_ACTION_SOUND_CUE final
{
	string strCueId;
	ESTHER_ACTION_SOUND_OWNER_KIND eOwnerKind = ESTHER_ACTION_SOUND_OWNER_KIND::END;
	string strOwnerId;
	string strActionId;
	string strCatalogOwnerId;
	string strSoundEvent;
	uint32_t iStartMs = 0u;
	uint32_t iLateToleranceMs = 0u;
	f32_t fVolume = 1.f;
	bool_t bOnce = true;
	string strTimingBasis;
};

/* Per replicated entity occurrence cursor. The Server actionStartTick is the
   identity: repeated snapshots advance due cues without replaying them, while
   a later authoritative action edge starts a fresh occurrence. */
// CClientReplication::WORLD_ENTITY_PRESENTATION가 EstherActionSoundState 멤버로 함께 보관하는 상태다. eOwnerKind, strOwnerId 값은 이 멤버에 속한다.
struct ESTHER_ACTION_SOUND_PLAYBACK_STATE final
{
	void Reset();
	ESTHER_ACTION_SOUND_OWNER_KIND eOwnerKind = ESTHER_ACTION_SOUND_OWNER_KIND::END;
	string strOwnerId;
	string strActionId;
	uint32_t iActionStartTick = 0u;
	unordered_set<string> AttemptedCueIds;
};

/* Data/Sound/EstherActionSoundCues.json is intentionally separate from the NPC
   model/clip catalog. It can bind both a replicated player ESTHER_CAST edge
   and a replicated Esther NPC action without inventing an ActorCatalog sound
   lifecycle. Missing presentation remains non-authoritative and is isolated. */
class CEstherActionSoundCueDocument final
{
public:
	// 호출 위치 · MainApp.cpp의 CMainApp::Ready_Catalogs
	static bool_t Load(string& strOutStatus);
	// 에스더 행동 음향 큐 문서를 읽어 사용할 준비가 되었는지 확인한다.
	static bool_t Is_Ready()
	{
		return s_bLoaded;
	}
	// 문서가 보유한 에스더 행동 음향 큐 목록을 제공해 행동에 맞는 재생 항목을 찾게 한다.
	static const vector<ESTHER_ACTION_SOUND_CUE>& Get_Cues()
	{
		return s_Cues;
	}

	/* Scans one Server action occurrence, plays every newly due cue, and drops
	   cues whose explicit late tolerance has elapsed. Playback failure never
	   changes gameplay; false only reports a malformed runtime input. */
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (strOwnerId에 iter->second.strArchetypeId 전달)
	static bool_t Play_Due(
		ESTHER_ACTION_SOUND_OWNER_KIND eOwnerKind,
		const string& strOwnerId,
		const string& strActionId,
		uint32_t iServerTick,
		uint32_t iActionStartTick,
		ESTHER_ACTION_SOUND_PLAYBACK_STATE& State,
		string& strOutStatus);

	/* Called after the local replicated listener state changes. Only this
	   service's Esther cues are stopped when Mario owns the listener. */
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_Replication
	static void Update_SoundAudience();

	// 호출 위치 · Loading_Boss.cpp의 CLoader::Ready_EstherSummonPresentation
	static size_t Preload_Sounds();

private:
	static vector<ESTHER_ACTION_SOUND_CUE> s_Cues;
	static vector<uint64_t> s_PlayingSoundHandles;
	static uint32_t s_iFixedTickHz;
	static bool_t s_bLoaded;
};

NS_END
