#pragma once

#include "Server_Defines.h"
#include "KoukuSaydonLogicRuntime.h"
#include "Gameplay/CombatCollisionContract.h"

// 쿠크 패턴의 한 Logic 창이 읽는 서버 시간, 충돌 영역, 훅 부착 위치만 계산한다.
NS_BEGIN(LostArk::Server::KoukuLogicRegion)

inline constexpr uint64_t SERVER_TICK_HZ = 30u;
inline constexpr double DEGREES_PER_RADIAN = 57.295779513082320876;
inline constexpr float DEFAULT_CLOWN_HOLD_MS = 15000.f;

// 주요 사용처 · KoukuLogicRegion::Contains_LogicRegion(KoukuLogicRegion.cpp), KoukuLogicRegion::Drag_HookedPlayer(KoukuLogicRegion.cpp)
struct LOGIC_REGION_TRANSFORM final
{
	float centerX = 0.f, centerZ = 0.f, yaw = 0.f;
	float halfX = 0.f, halfZ = 0.f, radius = 0.f, radiusX = 0.f, radiusZ = 0.f;
	float centerY = 0.f, halfY = 0.f;
	bool hasGrip = false;
	std::array<float, 3u> grip{};
};

bool Has_LethalResult(const std::vector<LostArk::Server::BOSS_PATTERN_LOGIC_RESULT>& results);

bool Try_CounterLanding(
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::CServerNavigation* navigation,
	const LostArk::Server::CServerCollisionSystem* collision,
	float& landingY);

uint64_t Mix(uint64_t value) noexcept;

float Wrap180(float degrees) noexcept;

float Wrap360(float degrees) noexcept;

uint32_t Percent_Of(const uint32_t value, const uint32_t percent) noexcept;

const LostArk::Server::BOSS_LOGIC_REGION& Window_Region(
	const LostArk::Server::BOSS_LOGIC_REGION& region, const LostArk::Server::KOUKUSAYDON_LOGIC_WINDOW_STATE& state);

bool Resolve_LogicRegionTransform(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const double patternElapsedTicks,
	LOGIC_REGION_TRANSFORM& outTransform,
	const bool requireVisible = true) noexcept;

bool Contains_LogicRegion(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::SERVER_PLAYER& player,
	const uint32_t patternElapsedTicks = 0u) noexcept;

bool Swept_LinearColliderContainsPlayer(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::SERVER_PLAYER& player,
	const uint32_t elapsedTicks,
	const uint32_t windowStartTicks,
	const uint32_t windowEndTicks) noexcept;

bool Swept_CenteredWorldCircleContainsPlayer(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::SERVER_PLAYER& player,
	const uint32_t elapsedTicks,
	const uint32_t windowStartTicks,
	const uint32_t windowEndTicks) noexcept;

bool Swept_WorldBoxContainsPlayer(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::SERVER_PLAYER& player,
	const uint32_t elapsedTicks,
	const uint32_t windowStartTicks,
	const uint32_t windowEndTicks) noexcept;

bool Intersects_LogicRegion(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ& target,
	const uint32_t patternElapsedTicks) noexcept;

const LostArk::Server::BOSS_LOGIC_WORLD_TRANSFORM_KEY* Resolve_HookReleaseKey(
	const LostArk::Server::BOSS_LOGIC_REGION& region) noexcept;

double Hook_TrackTimeMs(const LostArk::Server::BOSS_LOGIC_REGION& region, const uint32_t patternElapsedTicks) noexcept;

bool Hang_PlayerOnRegion(
	LostArk::Server::SERVER_PLAYER& player,
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const uint32_t patternElapsedTicks,
	const uint32_t windowIndex,
	const uint32_t regionIndex,
	const uint32_t releaseTick,
	const uint32_t serverTick,
	const LostArk::Server::CServerNavigation* navigation) noexcept;

bool Resolve_HookReleaseGround(
	const LostArk::Server::CServerNavigation* navigation,
	const std::array<float, 3u>& grip,
	LostArk::Server::SERVER_NAV_POINT& ground) noexcept;

bool Drag_HookedPlayer(
	LostArk::Server::SERVER_PLAYER& player,
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const uint32_t patternElapsedTicks,
	const uint32_t serverTick,
	const LostArk::Server::CServerNavigation* navigation) noexcept;
NS_END
