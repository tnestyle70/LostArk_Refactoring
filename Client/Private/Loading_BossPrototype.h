#pragma once

#include "Client_Defines.h"

NS_BEGIN(Client::BossPrototype)

// 발탄 본체와 유령은 몸체·게임 오브젝트 원형을 공유하고 모델 태그로 외형을 구분한다.
inline constexpr auto VALTAN_BODY_OBJECT = L"Prototype_GameObject_Body_Valtan";
inline constexpr auto VALTAN_OBJECT = L"Prototype_GameObject_Valtan";

// 1관문 쿠크는 카탈로그 ID에서 태그를 조합하는 다른 보스와 달리 기존 모델 태그를 유지한다.
inline constexpr string_view KOUKU_ARCHETYPE = "BOSS_KOUKUSAYDON_G1_KOUKU";

NS_END
