#pragma once

#include "Level_KoukuSaydonArena.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "WorldSequencePlayer.h"
#include "KoukuSaydonCompositionDocument.h"
#include "Gameplay/KoukuMarioBombContract.h"

// 이 Level에서 사용하는 쿠크 월드 시퀀스의 충돌 미리보기와 동반 화면 연출을 선언한다.
NS_BEGIN(Client::KoukuArenaWorldObjects)
#ifdef _DEBUG

// 대표 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_DrawBingoHammerColliders
void Draw_WorldObjectColliderSamples(const vector<CWorldSequencePlayer::OBJECT_COLLIDER_SAMPLE>& samples);

#endif

namespace MarioBomb = LostArk::Shared::KoukuMarioBomb;

// Level_KoukuSaydonArena_WorldObjects.cpp의 KoukuArenaWorldObjects::Stage_WorldAliasScreenCompanions에서 durationMs·instanceId 필드에 값을 기록한다.
// Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_BeginWorldObjectPreview에서 durationMs·resource 값을 읽는다.
struct WORLD_ALIAS_SCREEN_COMPANION final
{
	string instanceId;
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE resource;
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> snapshot;
	float startDelayMs = 0.f, playbackSpeed = 1.f, durationMs = 0.f;
};

// 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_BeginWorldObjectPreview
bool Stage_WorldAliasScreenCompanions(
	const CWorldSequenceDocument& document,
	const vector<string>& ids,
	vector<WORLD_ALIAS_SCREEN_COMPANION>& companions,
	string& status);
NS_END
