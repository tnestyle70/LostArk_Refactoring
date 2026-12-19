#pragma once

#include "ActorCatalog.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonPresentationPlayer.h"

// 선택 공중 이동과 파란 원 Logic 미리보기에서 사용할 플레이어·시각 리소스를 현재 문서에서 찾는다.
NS_BEGIN(Client::KoukuLogicPreview)
using LOGIC = KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION;

const LOGIC* Find_BlueCircleLogic(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& occurrence);

const LOGIC* Find_SelectedAirborneLogic(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& occurrence);

bool Supports_PlayerCenteredCircle(const LOGIC& logic);

const BOSS_COMBAT_OBJECT_VISUAL_ENTRY* Find_BlueCircleVisual(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);

bool Is_EligiblePlayer(const KOUKU_CARD_PRESENTATION_VIEW& player);
NS_END
