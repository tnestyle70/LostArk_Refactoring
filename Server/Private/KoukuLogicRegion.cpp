// 저작 좌표·경과 tick을 월드 충돌 및 훅 부착 판정으로 바꾼다. 결과의 소유자는 현재 방이다.

#include "KoukuSaydonLogicRuntime.h"
#include "Server_Defines.h"
#include "ServerCombatHitRuntime.h"
#include "PlayerSkillSystem.h"
#include "KoukuSaydonBrain.h"
#include "ServerCollisionSystem.h"
#include "ServerNavigation.h"
#include "Gameplay/CombatCollisionContract.h"
#include "Gameplay/WorldCollisionContract.h"
#include "KoukuLogicRegion.h"

using namespace LostArk::Server;

using namespace LostArk::Shared::WorldCollision;

using namespace LostArk::Shared::CombatCollision;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server::KoukuLogicRegion)

// 호출 · CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
bool Has_LethalResult(const vector<LostArk::Server::BOSS_PATTERN_LOGIC_RESULT>& results)
{
	for (const auto& result : results)
	{
		if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE ||
			result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH ||
			(result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE && result.iPercent >= 100u))
		{
			return true;
		}
	}

	return false;
}

// 호출 · CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
bool Try_CounterLanding(
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::CServerNavigation* navigation,
	const LostArk::Server::CServerCollisionSystem* collision,
	float& landingY)
{
	SERVER_NAV_POINT ground{}, spawnGround{};

	if (!navigation || !collision || !std::isfinite(boss.fPositionY) || !std::isfinite(boss.fSpawnPositionY) ||
		!navigation->Is_PointWalkableExact(boss.fPositionX, boss.fPositionZ) ||
		!navigation->Sample_Position(boss.fPositionX, boss.fPositionZ, ground) ||
		!navigation->Sample_Position(boss.fSpawnPositionX, boss.fSpawnPositionZ, spawnGround))
	{
		return false;
	}

	// Restore the placement's ground-relative height, not an airborne clip's last up.
	// This preserves intentionally raised boss placements in other gates.
	landingY = ground.y + (boss.fSpawnPositionY - spawnGround.y);

	return std::isfinite(landingY) && collision->Is_CirclePositionClear(
										  boss.fPositionX,
										  landingY,
										  boss.fPositionZ,
										  boss.fCollisionRadius,
										  boss.fCollisionRadius,
										  boss.fCollisionRadius,
										  boss.iNetEntityId);
}

/* 서버가 한 번 받아들인 전투에서는 같은 조건으로 같은 카드를 선택하도록 시드를 섞는다. */
// 주요 호출 · CKoukuCardMazeRuntime::Plan(KoukuCardMazeRuntime.cpp), CKoukuCardMazeRuntime::Sample_Corridor(KoukuCardMazeRuntime.cpp)
uint64_t Mix(uint64_t value) noexcept
{
	value += 0x9E3779B97F4A7C15ull;
	value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
	value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;

	return value ^ (value >> 31);
}

// 주요 호출 · KoukuLogicRegion::Drag_HookedPlayer, KoukuLogicRegion::Hang_PlayerOnRegion
float Wrap180(float degrees) noexcept
{
	degrees = std::fmod(degrees, 360.f);

	if (degrees > 180.f)
	{
		degrees -= 360.f;
	}

	if (degrees <= -180.f)
	{
		degrees += 360.f;
	}

	return degrees;
}

// 호출 · CKoukuSaydonLogicRuntime::Judge_Roulette(KoukuSaydonLogicRuntime.cpp)
float Wrap360(float degrees) noexcept
{
	degrees = std::fmod(degrees, 360.f);

	if (degrees < 0.f)
	{
		degrees += 360.f;
	}

	return degrees;
}

// 호출 · CKoukuSaydonLogicRuntime::Apply_Result(KoukuSaydonLogicRuntime.cpp)
uint32_t Percent_Of(const uint32_t value, const uint32_t percent) noexcept
{
	const uint64_t scaled = (static_cast<uint64_t>(value) * percent + 50u) / 100u;

	return static_cast<uint32_t>((std::min<uint64_t>)(scaled, (numeric_limits<uint32_t>::max)()));
}

// 호출 · CKoukuSaydonLogicRuntime::Predict_ContactRisk(KoukuSaydonLogicRuntime.cpp), CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
const LostArk::Server::BOSS_LOGIC_REGION& Window_Region(
	const LostArk::Server::BOSS_LOGIC_REGION& region, const LostArk::Server::KOUKUSAYDON_LOGIC_WINDOW_STATE& state)
{
	const auto found = state.FrozenRegions.find(region.strRegionId);

	return found == state.FrozenRegions.end() ? region : found->second;
}

static bool IsBefore_TimeMs(const double time, const BOSS_LOGIC_WORLD_TRANSFORM_KEY& key)
{
	return time < key.iTimeMs;
}

static float Mix_LogicRegionTransform(float factor, const float a, const float b)
{
	return a + (b - a) * factor;
}

// 주요 호출 · KoukuLogicRegion::Contains_LogicRegion, KoukuLogicRegion::Drag_HookedPlayer
bool Resolve_LogicRegionTransform(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const double patternElapsedTicks,
	LOGIC_REGION_TRANSFORM& outTransform,
	const bool requireVisible) noexcept
{
	// BOSS_START is resolved transactionally when its owning window opens.
	if (region.eAnchor == BOSS_LOGIC_REGION_ANCHOR::BOSS_START)
	{
		return false;
	}

	float centerX = region.fCenterX, centerZ = region.fCenterZ, yaw = region.fYawDegrees;
	float halfX = region.fHalfX, halfZ = region.fHalfZ, radius = region.fRadiusM;
	float radiusX = region.fRadiusXM > 0.f ? region.fRadiusXM : radius;
	float radiusZ = region.fRadiusZM > 0.f ? region.fRadiusZM : radius;
	float centerY = region.fCenterY, halfY = region.fHalfY;

	if (region.bLinearMotion)
	{
		// 판단 1. 선형 이동의 지속시간이 0이면 경과 시간의 비율을 낼 수 없다. 정의되지 않은 변환으로 플레이어 접촉을 판정하지 않는다.
		if (region.iMotionDurationMs == 0u)
		{
			return false;
		}

		const double elapsedMs = patternElapsedTicks * (1000.0 / 30.0);
		const float alpha =
			static_cast<float>(std::clamp((elapsedMs - region.iMotionStartMs) / region.iMotionDurationMs, 0.0, 1.0));

		centerX += region.EndPositionOffset[0] * alpha;
		centerY += region.EndPositionOffset[1] * alpha;
		centerZ += region.EndPositionOffset[2] * alpha;

		const float sx = 1.f + (region.EndScale[0] - 1.f) * alpha;
		const float sy = 1.f + (region.EndScale[1] - 1.f) * alpha;
		const float sz = 1.f + (region.EndScale[2] - 1.f) * alpha;
		halfX *= sx;
		halfY *= sy;
		halfZ *= sz;
		radius *= (std::max)(sx, sz);
		radiusX *= sx;
		radiusZ *= sz;

		if (region.bCircle || region.bCylinder)
		{
			radius = (std::max)(radiusX, radiusZ);
		}
	}

	bool hasGrip = false;
	array<float, 3u> grip{};

	if (region.WorldTrack.bEnabled)
	{
		const auto& track = region.WorldTrack;

		if (track.Keys.empty())
		{
			return false;
		}

		const uint32_t startTicks = CKoukuSaydonLogicRuntime::Ticks_FromMs(track.iStartMs);

		// 판단 2. 월드 트랙이 시작되기 전의 틱에는 아직 해당 궤적의 위치가 없다. 뒤에 있는 키의 좌표를 앞선 틱의 충돌로 끌어오지 않는다.
		if (patternElapsedTicks < startTicks)
		{
			return false;
		}

		const double delayed =
			BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT == region.eAnchor
				? static_cast<double>(patternElapsedTicks) * (1000.0 / 30.0) - track.iStartMs - track.iStartDelayMs
				: static_cast<double>(patternElapsedTicks - startTicks) * (1000.0 / 30.0) - track.iStartDelayMs;

		if (delayed < 0.0)
		{
			return false;
		}

		const double timeMs = (std::min)(static_cast<double>(track.iDurationMs), delayed * track.fPlaybackSpeed);

		const auto next = std::upper_bound(track.Keys.begin(), track.Keys.end(), timeMs, IsBefore_TimeMs);
		const auto& left = next == track.Keys.begin() ? track.Keys.front() : *(next - 1);
		const auto& right = next == track.Keys.end() ? left : *next;

		if (requireVisible && !left.bVisible)
		{
			return false;
		}

		float factor = right.iTimeMs > left.iTimeMs
						   ? static_cast<float>((timeMs - left.iTimeMs) / (right.iTimeMs - left.iTimeMs))
						   : 0.f;

		factor = (std::clamp)(factor, 0.f, 1.f);

		if (track.bSmoothStep)
		{
			factor = factor * factor * (3.f - 2.f * factor);
		}

		const float sx = track.fBaselineScaleX * Mix_LogicRegionTransform(factor, left.fScaleX, right.fScaleX);
		const float sy = track.fBaselineScaleY * Mix_LogicRegionTransform(factor, left.fScaleY, right.fScaleY);
		const float sz = track.fBaselineScaleZ * Mix_LogicRegionTransform(factor, left.fScaleZ, right.fScaleZ);

		if (!(sx > 0.f && sz > 0.f))
		{
			return false;
		}

		const float baselineRadians = track.fBaselineYawDegrees * 0.017453292519943295f;
		const float ox = Mix_LogicRegionTransform(factor, left.fOffsetX, right.fOffsetX),
					oz = Mix_LogicRegionTransform(factor, left.fOffsetZ, right.fOffsetZ);
		float qy = right.fRotationY, qw = right.fRotationW;
		float dot = left.fRotationY * qy + left.fRotationW * qw;

		if (dot < 0.f)
		{
			qy = -qy;
			qw = -qw;
			dot = -dot;
		}

		dot = (std::clamp)(dot, -1.f, 1.f);
		float leftWeight = 1.f - factor, rightWeight = factor;

		if (dot < 0.9995f)
		{
			const float omega = std::acos(dot), sine = std::sin(omega);
			leftWeight = std::sin((1.f - factor) * omega) / sine;
			rightWeight = std::sin(factor * omega) / sine;
		}

		qy = left.fRotationY * leftWeight + qy * rightWeight;
		qw = left.fRotationW * leftWeight + qw * rightWeight;

		const float qLength = std::sqrt(qy * qy + qw * qw);

		if (!(qLength > 0.f))
		{
			return false;
		}

		qy /= qLength;
		qw /= qLength;

		const float worldYaw =
			track.fBaselineYawDegrees + std::atan2(2.f * qw * qy, 1.f - 2.f * qy * qy) * 57.29577951308232f;
		const float worldRadians = worldYaw * 0.017453292519943295f;
		const float localCenterX = centerX, localCenterY = centerY, localCenterZ = centerZ;
		centerX = track.fBaselineX + std::cos(baselineRadians) * ox + std::sin(baselineRadians) * oz +
				  std::cos(worldRadians) * localCenterX * sx + std::sin(worldRadians) * localCenterZ * sz;
		centerZ = track.fBaselineZ - std::sin(baselineRadians) * ox + std::cos(baselineRadians) * oz -
				  std::sin(worldRadians) * localCenterX * sx + std::cos(worldRadians) * localCenterZ * sz;
		yaw += worldYaw;
		halfX *= sx;
		halfZ *= sz;
		radius *= sx;
		radiusX *= sx;
		radiusZ *= sz;

		if (region.bCircle || region.bCylinder)
		{
			radius = (std::max)(radiusX, radiusZ);
		}

		centerY =
			track.fBaselineY + Mix_LogicRegionTransform(factor, left.fOffsetY, right.fOffsetY) + localCenterY * sy;
		halfY *= sy;
		hasGrip = left.bHasGripPosition && right.bHasGripPosition;

		if (hasGrip)
		{
			for (size_t axis = 0; axis < 3u; ++axis)
			{
				grip[axis] = Mix_LogicRegionTransform(factor, left.GripPosition[axis], right.GripPosition[axis]);
			}
		}
	}

	// 판단 3. 보스 현재 좌표를 기준으로 한 부착점은 뼈 트랙과 지역 보정을 거친 뒤 실제 보스 변환을 한 번만 적용한다. 월드 위치를 다시 회전·이동하지 않는다.
	if (BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT == region.eAnchor)
	{
		// A baked bone tip is boss-local. Apply the live authoritative root once,
		// after its track and the authored TARGET_YAW offset have been combined.
		const float radians = boss.fYawDegrees * 0.017453292519943295f;
		const float localX = centerX, localZ = centerZ;
		centerX = boss.fPositionX + std::cos(radians) * localX + std::sin(radians) * localZ;
		centerZ = boss.fPositionZ - std::sin(radians) * localX + std::cos(radians) * localZ;
		yaw += boss.fYawDegrees;

		if (region.bCylinder || region.bLinearMotion)
		{
			centerY += boss.fPositionY;
		}
	}

	if (BOSS_LOGIC_REGION_ANCHOR::BOSS_SPAWN == region.eAnchor)
	{
		centerX += boss.fSpawnPositionX;
		centerZ += boss.fSpawnPositionZ;

		if (region.bCylinder || region.bLinearMotion)
		{
			centerY += boss.fSpawnPositionY;
		}
	}

	outTransform = {centerX, centerZ, yaw, halfX, halfZ, radius, radiusX, radiusZ, centerY, halfY, hasGrip, grip};

	return true;
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Judge_Roulette(KoukuSaydonLogicRuntime.cpp), CKoukuSaydonLogicRuntime::Predict_ContactRisk(KoukuSaydonLogicRuntime.cpp)
bool Contains_LogicRegion(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::SERVER_PLAYER& player,
	const uint32_t patternElapsedTicks) noexcept
{
	LOGIC_REGION_TRANSFORM transform;

	// 판단 1. 현재 틱의 영역 변환을 구할 수 없다면 플레이어의 포함 여부도 확정할 수 없다. 기본 원점에서 판정하는 대신 미포함으로 반환한다.
	if (!Resolve_LogicRegionTransform(region, boss, patternElapsedTicks, transform))
	{
		return false;
	}

	const auto [centerX, centerZ, yaw, halfX, halfZ, radius, radiusX, radiusZ, centerY, halfY, hasGrip, grip] =
		transform;

	// 판단 2. 원통이나 선형 이동 충돌체는 XZ가 겹쳐도 높이 범위가 만나야 한다. 플레이어 높이가 유한하고 세로 반범위 안인지 선행 검사한다.
	if (region.bCylinder || region.bLinearMotion)
	{
		if (!std::isfinite(player.fPositionY) || !std::isfinite(centerY) || !(halfY > 0.f) ||
			std::abs(player.fPositionY + PLAYER_CENTER_OFFSET_Y - centerY) >
				halfY + PLAYER_HALF_EXTENT_Y + CONTACT_MARGIN)
		{
			return false;
		}

		const BODY_CIRCLE_XZ body{player.fPositionX, player.fPositionZ, PLAYER_HALF_EXTENT_X + CONTACT_MARGIN};
		const float inner = region.fInnerRadiusM * radius / region.fRadiusM;

		if (inner > 0.f && !Circle_IntersectsRing(body, centerX, centerZ, inner, radius))
		{
			return false;
		}

		if (region.bCircle || region.bCylinder)
		{
			return Circles_Overlap(CIRCLE_XZ{centerX, centerZ, radius}, body);
		}

		const float radians = yaw * 0.017453292519943295f;
		const float fx = std::sin(radians), fz = std::cos(radians);

		if (region.bSector)
		{
			return Circle_IntersectsEllipticSector(
				body,
				centerX,
				centerZ,
				fx,
				fz,
				radiusX,
				radiusZ,
				region.fHalfAngleDegrees * 2.f,
				region.bReverseSector);
		}

		return Circle_IntersectsForwardBox(
			body,
			centerX - fx * halfZ,
			centerZ - fz * halfZ,
			fx,
			fz,
			2.f * halfZ,
			halfX);
	}

	// 판단 3. 손잡이 상자는 잡기 위치의 Y와 플레이어 중심 높이를 비교한 후 평면 겹침을 본다. 같은 XZ에서 다른 층에 있는 플레이어를 잡지 않는다.
	if (hasGrip && !region.bSector && !region.bCircle)
	{
		if (!std::isfinite(player.fPositionY) || std::abs(player.fPositionY + PLAYER_CENTER_OFFSET_Y - centerY) >
													 halfY + PLAYER_HALF_EXTENT_Y + CONTACT_MARGIN)
		{
			return false;
		}

		const float radians = yaw * 0.017453292519943295f;
		const float forwardX = std::sin(radians), forwardZ = std::cos(radians);

		return Circle_IntersectsForwardBox(
			{player.fPositionX, player.fPositionZ, PLAYER_HALF_EXTENT_X + CONTACT_MARGIN},
			centerX - forwardX * halfZ,
			centerZ - forwardZ * halfZ,
			forwardX,
			forwardZ,
			2.f * halfZ,
			halfX);
	}

	if (hasGrip && std::abs(player.fPositionY - centerY) > halfY)
	{
		return false;
	}

	const float dx = player.fPositionX - centerX, dz = player.fPositionZ - centerZ;

	if (!std::isfinite(dx) || !std::isfinite(dz))
	{
		return false;
	}

	const float radians = yaw * 0.017453292519943295f;

	const float localX = std::cos(radians) * dx - std::sin(radians) * dz;
	const float localZ = std::sin(radians) * dx + std::cos(radians) * dz;

	if (!region.bSector && !region.bCircle)
	{
		return std::fabs(localX) <= halfX && std::fabs(localZ) <= halfZ;
	}

	const float distanceSq = dx * dx + dz * dz;
	const float inner = region.fInnerRadiusM * radius / region.fRadiusM;

	if (inner > 0.f && distanceSq < inner * inner)
	{
		return false;
	}

	if (region.bCircle)
	{
		return distanceSq <= radius * radius;
	}

	const float nx = localX / radiusX, nz = localZ / radiusZ;

	if (nx * nx + nz * nz > 1.f)
	{
		return false;
	}

	if (region.bReverseSector && region.fHalfAngleDegrees <= 0.f)
	{
		return true;
	}

	if (region.bReverseSector && region.fHalfAngleDegrees >= 180.f)
	{
		return false;
	}

	if (distanceSq < 0.000001f)
	{
		return false;
	}

	const float angle = std::atan2(nx, nz) * 57.29577951308232f;

	// A shared radial edge belongs to exactly one sector.
	const bool inside = angle >= -region.fHalfAngleDegrees && angle < region.fHalfAngleDegrees;

	return region.bReverseSector ? !inside : inside;
}

static bool Bound_LinearColliderContainsPlayer(double& low, double& high, double first, double last)
{
	if (!std::isfinite(first) || !std::isfinite(last))
	{
		return false;
	}

	const double delta = last - first;

	// 판단 1. 두 끝에서 얻은 경계 값 차이가 거의 없으면 교차 비율로 나누지 않는다. 첫 점이 부등식 안에 있는지로 이 축이 전 시간 구간을 허용하는지 정한다.
	if (std::abs(delta) < 1e-12)
	{
		return first <= 0.0;
	}

	const double crossing = -first / delta;

	if (delta > 0.0)
	{
		high = (std::min)(high, crossing);
	}
	else
	{
		low = (std::max)(low, crossing);
	}

	return low <= high;
}

static bool Slab_LinearColliderContainsPlayer(
	double& low, double& high, double first, double last, double firstHalf, double lastHalf)
{
	return Bound_LinearColliderContainsPlayer(low, high, first - firstHalf, last - lastHalf) &&
		   Bound_LinearColliderContainsPlayer(low, high, -first - firstHalf, -last - lastHalf);
}

static double Q_LinearColliderContainsPlayer(const double q2, const double q1, const double q0, double t)
{
	return (q2 * t + q1) * t + q0;
}

static void Split_LinearColliderContainsPlayer(
	double& low, double& high, std::array<double, 6>& cuts, std::size_t& count, double first, double last)
{
	const double delta = last - first;

	if (std::abs(delta) < 1e-12)
	{
		return;
	}

	const double t = -first / delta;

	if (t > low && t < high)
	{
		cuts[count++] = t;
	}
}

static double Gap_LinearColliderContainsPlayer(double first, double last, double halfFirst, double halfLast, double t)
{
	return (std::max)(0.0, std::abs(first + (last - first) * t) - (halfFirst + (halfLast - halfFirst) * t));
}

// Clip the fixed-tick interval against vertical slabs, then the horizontal
// swept volume. A thin rising pillar must still hit between two sampled poses.
// 호출 · CKoukuSaydonLogicRuntime::Predict_ContactRisk(KoukuSaydonLogicRuntime.cpp), CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
bool Swept_LinearColliderContainsPlayer(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::SERVER_PLAYER& player,
	const uint32_t elapsedTicks,
	const uint32_t windowStartTicks,
	const uint32_t windowEndTicks) noexcept
{
	if (!region.bLinearMotion || region.WorldTrack.bEnabled || region.bSector || elapsedTicks <= windowStartTicks)
	{
		return false;
	}

	const double begin = (std::max)(double(elapsedTicks) - 1.0, double(windowStartTicks));
	const double end = (std::min)(double(elapsedTicks), double(windowEndTicks));
	LOGIC_REGION_TRANSFORM a, b;

	// 판단 1. 검사할 시간 구간이 실제 길이를 가지며 양 끝 변환을 모두 구해야 선형 이동의 통과 영역을 계산할 수 있다.
	if (end <= begin || !Resolve_LogicRegionTransform(region, boss, begin, a) ||
		!Resolve_LogicRegionTransform(region, boss, end, b))
	{
		return false;
	}

	double low = 0.0, high = 1.0;

	const double bodyY = player.fPositionY + PLAYER_CENTER_OFFSET_Y;

	if (!Slab_LinearColliderContainsPlayer(
			low,
			high,
			bodyY - a.centerY,
			bodyY - b.centerY,
			a.halfY + PLAYER_HALF_EXTENT_Y + CONTACT_MARGIN,
			b.halfY + PLAYER_HALF_EXTENT_Y + CONTACT_MARGIN))
	{
		return false;
	}

	const double bodyRadius = PLAYER_HALF_EXTENT_X + CONTACT_MARGIN;
	const double ax = player.fPositionX - a.centerX, az = player.fPositionZ - a.centerZ;
	const double bx = player.fPositionX - b.centerX, bz = player.fPositionZ - b.centerZ;

	// 판단 2. 안쪽이 비어 있는 원형은 바깥 원판 전체를 휩쓴 것으로 볼 수 없다. 고리에는 표본 판정을 유지해 가운데 안전 영역이 접촉으로 메워지지 않게 한다.
	if (region.bCylinder || region.bCircle)
	{
		// Hollow circles keep the sampled test: sweeping only the outer disc would fill the hole.
		if (region.fInnerRadiusM > 0.f)
		{
			return false;
		}

		const double r = a.radius + bodyRadius, dr = b.radius - a.radius, dx = bx - ax, dz = bz - az;
		const double q2 = dx * dx + dz * dz - dr * dr;
		const double q1 = 2.0 * (ax * dx + az * dz - r * dr), q0 = ax * ax + az * az - r * r;

		double nearest = (std::min)(Q_LinearColliderContainsPlayer(q2, q1, q0, low),
									Q_LinearColliderContainsPlayer(q2, q1, q0, high));

		if (q2 > 1e-12)
		{
			nearest = (std::min)(nearest,
								 Q_LinearColliderContainsPlayer(q2, q1, q0, std::clamp(-q1 / (2.0 * q2), low, high)));
		}

		return nearest <= 0.0;
	}

	const double yaw = a.yaw * .017453292519943295;
	const double x0 = std::cos(yaw) * ax - std::sin(yaw) * az, x1 = std::cos(yaw) * bx - std::sin(yaw) * bz;
	const double z0 = std::sin(yaw) * ax + std::cos(yaw) * az, z1 = std::sin(yaw) * bx + std::cos(yaw) * bz;

	// Split where the nearest box edge changes; within each interval distance is quadratic.
	array<double, 6u> cuts{low, high};
	size_t count = 2u;

	Split_LinearColliderContainsPlayer(low, high, cuts, count, x0 - a.halfX, x1 - b.halfX);
	Split_LinearColliderContainsPlayer(low, high, cuts, count, -x0 - a.halfX, -x1 - b.halfX);
	Split_LinearColliderContainsPlayer(low, high, cuts, count, z0 - a.halfZ, z1 - b.halfZ);
	Split_LinearColliderContainsPlayer(low, high, cuts, count, -z0 - a.halfZ, -z1 - b.halfZ);
	std::sort(cuts.begin(), cuts.begin() + count);

	for (size_t piece = 1u; piece < count; ++piece)
	{
		const double begin = cuts[piece - 1u], end = cuts[piece];
		const double x = Gap_LinearColliderContainsPlayer(x0, x1, a.halfX, b.halfX, begin),
					 z = Gap_LinearColliderContainsPlayer(z0, z1, a.halfZ, b.halfZ, begin);
		const double dx = Gap_LinearColliderContainsPlayer(x0, x1, a.halfX, b.halfX, end) - x,
					 dz = Gap_LinearColliderContainsPlayer(z0, z1, a.halfZ, b.halfZ, end) - z;
		const double length = dx * dx + dz * dz;
		const double t = length > 1e-18 ? std::clamp(-(x * dx + z * dz) / length, 0.0, 1.0) : 0.0;

		if ((x + dx * t) * (x + dx * t) + (z + dz * t) * (z + dz * t) <= bodyRadius * bodyRadius)
		{
			return true;
		}
	}

	return false;
}

static bool IsBefore_CircleKey(const double time, const BOSS_LOGIC_WORLD_TRANSFORM_KEY& key)
{
	return time < key.iTimeMs;
}

// 연속 이동 판정은 중심 오프셋이 없는 WORLD 원형 영역에서만
// 사용한다. 보이는 키 구간마다 따로 검사해 숨김 구간, 생성
// 전, 만료 후의 빈 시간을 가로지르는 접촉을 만들지 않는다.
// 호출 · CKoukuSaydonLogicRuntime::Predict_ContactRisk(KoukuSaydonLogicRuntime.cpp), CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
bool Swept_CenteredWorldCircleContainsPlayer(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::SERVER_PLAYER& player,
	const uint32_t elapsedTicks,
	const uint32_t windowStartTicks,
	const uint32_t windowEndTicks) noexcept
{
	// 판단 1. 중심이 움직이는 꽉 찬 원에서만 이 연속 판정을 쓴다. 원기둥·고리·선형 운동처럼 다른 경계를 가진 도형은 해당 전용 경로에 맡긴다.
	if (region.bCylinder || region.bLinearMotion || !region.bCircle || region.fInnerRadiusM > 0.f ||
		!region.WorldTrack.bEnabled || region.fCenterX != 0.f || region.fCenterZ != 0.f ||
		region.eAnchor == BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT || elapsedTicks <= windowStartTicks ||
		!std::isfinite(player.fPositionX) || !std::isfinite(player.fPositionZ))
	{
		return false;
	}

	const auto& track = region.WorldTrack;

	if (track.Keys.size() < 2u || !(track.fPlaybackSpeed > 0.f))
	{
		return false;
	}

	const double beginTick = (std::max)(double(elapsedTicks) - 1.0, double(windowStartTicks));
	const double endTick = (std::min)(double(elapsedTicks), double(windowEndTicks));
	const double originTick = CKoukuSaydonLogicRuntime::Ticks_FromMs(track.iStartMs) + track.iStartDelayMs * .03;
	const double beginMs = (beginTick - originTick) / .03 * track.fPlaybackSpeed;

	const auto next = std::upper_bound(track.Keys.begin(), track.Keys.end(), beginMs, IsBefore_CircleKey);
	const auto firstIndex = next == track.Keys.begin() ? 0u : static_cast<size_t>(next - track.Keys.begin() - 1u);

	for (size_t index = firstIndex; index + 1u < track.Keys.size(); ++index)
	{
		const auto& left = track.Keys[index];
		const auto& right = track.Keys[index + 1u];

		if (originTick + left.iTimeMs * .03 / track.fPlaybackSpeed >= endTick)
		{
			break;
		}

		if (!left.bVisible || left.iTimeMs >= right.iTimeMs)
		{
			continue;
		}

		const double begin = (std::max)(beginTick, originTick + left.iTimeMs * .03 / track.fPlaybackSpeed);
		const double end = (std::min)(endTick, originTick + right.iTimeMs * .03 / track.fPlaybackSpeed);

		if (end <= begin)
		{
			continue;
		}

		LOGIC_REGION_TRANSFORM first, last;

		// At the terminal key the pose is still the preceding visible segment's
		// endpoint. Its visibility applies only to the next segment.
		if (!Resolve_LogicRegionTransform(region, boss, begin, first, false) ||
			!Resolve_LogicRegionTransform(region, boss, end, last, false) ||
			std::abs(first.radius - last.radius) > .00001f)
		{
			continue;
		}

		if (Segment_IntersectsCircle(
				first.centerX,
				first.centerZ,
				last.centerX,
				last.centerZ,
				CIRCLE_XZ{player.fPositionX, player.fPositionZ, first.radius}))
		{
			return true;
		}
	}

	return false;
}

static bool IsBefore_BoxKey(double time, const BOSS_LOGIC_WORLD_TRANSFORM_KEY& key)
{
	return time < key.iTimeMs;
}

static bool Bound_WorldBoxContainsPlayer(double& low, double& high, double first, double last)
{
	if (!std::isfinite(first) || !std::isfinite(last))
	{
		return false;
	}

	const double delta = last - first;

	if (std::abs(delta) < 1e-12)
	{
		return first <= 0.0;
	}

	const double cross = -first / delta;

	// 판단 1. 시간에 따라 경계 값이 커지면 교점 뒤가 상자 밖이므로 허용 구간의 끝을 줄인다. 작아지면 교점 앞이 밖이므로 시작을 늦춘다.
	if (delta > 0.0)
	{
		high = (std::min)(high, cross);
	}
	else
	{
		low = (std::max)(low, cross);
	}

	return low <= high;
}

static bool Axis_WorldBoxContainsPlayer(
	double& low, double& high, double first, double last, double halfFirst, double halfLast)
{
	return Bound_WorldBoxContainsPlayer(low, high, first - halfFirst, last - halfLast) &&
		   Bound_WorldBoxContainsPlayer(low, high, -first - halfFirst, -last - halfLast);
}

static void Split_WorldBoxContainsPlayer(
	double& low, double& high, std::array<double, 6>& cuts, std::size_t& count, double first, double last)
{
	const double delta = last - first;

	if (std::abs(delta) > 1e-12)
	{
		const double t = -first / delta;

		if (t > low && t < high)
		{
			cuts[count++] = t;
		}
	}
}

static double Gap_WorldBoxContainsPlayer(double first, double last, double halfFirst, double halfLast, double t)
{
	return (std::max)(0.0, std::abs(first + (last - first) * t) - (halfFirst + (halfLast - halfFirst) * t));
}

// Same visible key intervals as the circle sweep. New Object Tool floor
// boxes keep a fixed yaw; translation and dimensions interpolate per key.
// 호출 · CKoukuSaydonLogicRuntime::Predict_ContactRisk(KoukuSaydonLogicRuntime.cpp), CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
bool Swept_WorldBoxContainsPlayer(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::SERVER_PLAYER& player,
	const uint32_t elapsedTicks,
	const uint32_t windowStartTicks,
	const uint32_t windowEndTicks) noexcept
{
	if (region.bCylinder || region.bLinearMotion || region.bCircle || region.bSector || !region.WorldTrack.bEnabled ||
		region.eAnchor == BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT || elapsedTicks <= windowStartTicks)
	{
		return false;
	}

	const auto& track = region.WorldTrack;

	// 판단 1. 두 키 이상의 정상 속도 트랙에서 선형 구간을 평가한다. smoothstep 궤적을 두 키 사이 직선으로 가정해 충돌을 판정하지 않는다.
	if (track.Keys.size() < 2u || track.bSmoothStep || !(track.fPlaybackSpeed > 0.f))
	{
		return false;
	}

	const double beginTick = (std::max)(double(elapsedTicks) - 1.0, double(windowStartTicks));
	const double endTick = (std::min)(double(elapsedTicks), double(windowEndTicks));
	const double originTick = CKoukuSaydonLogicRuntime::Ticks_FromMs(track.iStartMs) + track.iStartDelayMs * .03;
	const double beginMs = (beginTick - originTick) / .03 * track.fPlaybackSpeed;

	const auto next = std::upper_bound(track.Keys.begin(), track.Keys.end(), beginMs, IsBefore_BoxKey);
	const size_t firstIndex = next == track.Keys.begin() ? 0u : size_t(next - track.Keys.begin() - 1u);

	for (size_t i = firstIndex; i + 1u < track.Keys.size(); ++i)
	{
		const auto& left = track.Keys[i];
		const auto& right = track.Keys[i + 1u];

		if (originTick + left.iTimeMs * .03 / track.fPlaybackSpeed >= endTick)
		{
			break;
		}

		// 판단 2. 보이지 않는 구간이나 시간이 전진하지 않는 키 쌍은 실제 상자의 이동을 만들지 않는다. 그 구간이 플레이어를 지나간 것으로 처리하지 않는다.
		if (!left.bVisible || left.iTimeMs >= right.iTimeMs)
		{
			continue;
		}

		const double begin = (std::max)(beginTick, originTick + left.iTimeMs * .03 / track.fPlaybackSpeed);
		const double end = (std::min)(endTick, originTick + right.iTimeMs * .03 / track.fPlaybackSpeed);
		LOGIC_REGION_TRANSFORM a, b;

		if (end <= begin || !Resolve_LogicRegionTransform(region, boss, begin, a, false) ||
			!Resolve_LogicRegionTransform(region, boss, end, b, false) || std::abs(Wrap180(a.yaw - b.yaw)) > .0001f)
		{
			continue;
		}

		double low = 0.0, high = 1.0;

		const double radians = a.yaw * .017453292519943295;
		const double cosine = std::cos(radians), sine = std::sin(radians);
		const double ax = player.fPositionX - a.centerX, az = player.fPositionZ - a.centerZ;
		const double bx = player.fPositionX - b.centerX, bz = player.fPositionZ - b.centerZ;

		// 판단 3. 손잡이 트랙은 플레이어 몸의 높이와 겹치는 시간대부터 제한한다. 그 구간에서만 XZ 교차를 평가해 시간차가 있는 통과를 잡기 성공으로 만들지 않는다.
		if (a.hasGrip)
		{
			// Clip to the part of this visible interval where the body's
			// vertical span intersects the hook, then test its round XZ body.
			if (!Axis_WorldBoxContainsPlayer(
					low,
					high,
					player.fPositionY + PLAYER_CENTER_OFFSET_Y - a.centerY,
					player.fPositionY + PLAYER_CENTER_OFFSET_Y - b.centerY,
					a.halfY + PLAYER_HALF_EXTENT_Y + CONTACT_MARGIN,
					b.halfY + PLAYER_HALF_EXTENT_Y + CONTACT_MARGIN))
			{
				continue;
			}

			const double x0 = cosine * ax - sine * az, x1 = cosine * bx - sine * bz;
			const double z0 = sine * ax + cosine * az, z1 = sine * bx + cosine * bz;
			array<double, 6u> cuts{low, high};
			size_t count = 2u;

			Split_WorldBoxContainsPlayer(low, high, cuts, count, x0 - a.halfX, x1 - b.halfX);
			Split_WorldBoxContainsPlayer(low, high, cuts, count, -x0 - a.halfX, -x1 - b.halfX);
			Split_WorldBoxContainsPlayer(low, high, cuts, count, z0 - a.halfZ, z1 - b.halfZ);
			Split_WorldBoxContainsPlayer(low, high, cuts, count, -z0 - a.halfZ, -z1 - b.halfZ);
			std::sort(cuts.begin(), cuts.begin() + count);

			const double radius = PLAYER_HALF_EXTENT_X + CONTACT_MARGIN;

			for (size_t piece = 1u; piece < count; ++piece)
			{
				const double begin = cuts[piece - 1u], end = cuts[piece];
				const double gx = Gap_WorldBoxContainsPlayer(x0, x1, a.halfX, b.halfX, begin);
				const double gz = Gap_WorldBoxContainsPlayer(z0, z1, a.halfZ, b.halfZ, begin);
				const double dx = Gap_WorldBoxContainsPlayer(x0, x1, a.halfX, b.halfX, end) - gx;
				const double dz = Gap_WorldBoxContainsPlayer(z0, z1, a.halfZ, b.halfZ, end) - gz;
				const double lengthSquared = dx * dx + dz * dz;
				const double t =
					lengthSquared > 1e-18 ? std::clamp(-(gx * dx + gz * dz) / lengthSquared, 0.0, 1.0) : 0.0;

				if ((gx + dx * t) * (gx + dx * t) + (gz + dz * t) * (gz + dz * t) <= radius * radius)
				{
					return true;
				}
			}

			continue;
		}

		if (Axis_WorldBoxContainsPlayer(
				low,
				high,
				cosine * ax - sine * az,
				cosine * bx - sine * bz,
				a.halfX,
				b.halfX) &&
			Axis_WorldBoxContainsPlayer(
				low,
				high,
				sine * ax + cosine * az,
				sine * bx + cosine * bz,
				a.halfZ,
				b.halfZ) &&
			(!a.hasGrip || Axis_WorldBoxContainsPlayer(
							   low,
							   high,
							   player.fPositionY - a.centerY,
							   player.fPositionY - b.centerY,
							   a.halfY,
							   b.halfY)))
		{
			return true;
		}
	}

	return false;
}

// 호출 · CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(KoukuSaydonLogicRuntime.cpp), CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
bool Intersects_LogicRegion(
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ& target,
	const uint32_t patternElapsedTicks) noexcept
{
	LOGIC_REGION_TRANSFORM transform;

	if (!Resolve_LogicRegionTransform(region, boss, patternElapsedTicks, transform))
	{
		return false;
	}

	const auto [centerX, centerZ, yaw, halfX, halfZ, radius, radiusX, radiusZ, centerY, halfY, hasGrip, grip] =
		transform;
	const float inner = region.fInnerRadiusM * radius / region.fRadiusM;

	// 판단 1. 안쪽 반경이 있는 영역은 빈 중심부터 제외한다. 그 뒤에 원통이나 부채꼴 검사를 해야 중앙의 안전 지대에 피해가 들어가지 않는다.
	if (inner > 0.f && !Circle_IntersectsRing(target, centerX, centerZ, inner, radius))
	{
		return false;
	}

	if (region.bCircle || region.bCylinder)
	{
		return Circles_Overlap(CIRCLE_XZ{centerX, centerZ, radius}, target);
	}

	const float radians = yaw * 0.017453292519943295f;
	const float forwardX = std::sin(radians), forwardZ = std::cos(radians);

	if (region.bSector && inner > 0.f)
	{
		return region.fHalfAngleDegrees >= 180.f || Circle_IntersectsCone(
														target,
														centerX,
														centerZ,
														forwardX,
														forwardZ,
														radius,
														region.fHalfAngleDegrees * 2.f);
	}

	if (region.bSector)
	{
		return Circle_IntersectsEllipticSector(
			target,
			centerX,
			centerZ,
			forwardX,
			forwardZ,
			radiusX,
			radiusZ,
			region.fHalfAngleDegrees * 2.f,
			region.bReverseSector);
	}

	// The shared box starts at its rear edge and extends along local +Z.
	return Circle_IntersectsForwardBox(
		target,
		centerX - forwardX * halfZ,
		centerZ - forwardZ * halfZ,
		forwardX,
		forwardZ,
		halfZ * 2.f,
		halfX);
}

static std::array<float, 3> Position_HookReleaseKey(const BOSS_LOGIC_WORLD_TRANSFORM_KEY& key)
{
	return key.bHasGripPosition ? key.GripPosition : array<float, 3u>{key.fOffsetX, key.fOffsetY, key.fOffsetZ};
}

// 호출 · KoukuLogicRegion::Drag_HookedPlayer, KoukuLogicRegion::Hang_PlayerOnRegion
const LostArk::Server::BOSS_LOGIC_WORLD_TRANSFORM_KEY* Resolve_HookReleaseKey(
	const LostArk::Server::BOSS_LOGIC_REGION& region) noexcept
{
	const auto& track = region.WorldTrack;

	if (!track.bEnabled || track.Keys.size() < 2u)
	{
		return nullptr;
	}

	auto last = track.Keys.size() - 1u;

	// 판단 1. 갈고리 해제 시점은 마지막으로 보인 키에서 찾는다. 뒤에 남은 숨김용 키를 실제 해제 위치로 사용하지 않는다.
	while (last && !track.Keys[last].bVisible)
	{
		--last;
	}

	if (!track.Keys[last].bVisible)
	{
		return nullptr;
	}

	const auto end = Position_HookReleaseKey(track.Keys[last]);
	auto arrived = last;

	while (arrived)
	{
		const auto previous = Position_HookReleaseKey(track.Keys[arrived - 1u]);

		if (!track.Keys[arrived - 1u].bVisible || std::abs(previous[0] - end[0]) > .001f ||
			std::abs(previous[1] - end[1]) > .001f || std::abs(previous[2] - end[2]) > .001f)
		{
			break;
		}

		--arrived;
	}

	// 운반체가 제자리에 있으면 저작된 마감을 그대로 쓴다. 키로 구운 갈고리가 마지막으로
	// 위로 빠져나갈 때는 갈고리만 올라가야 하므로 상승이 시작되는 순간 플레이어를 놓는다.
	auto ascent = arrived;

	// Strict rise stops at the end of a level approach/hold; allowing equal
	// heights would rewind through that approach and drop the player early.
	while (region.eAnchor == BOSS_LOGIC_REGION_ANCHOR::WORLD && ascent && track.Keys[ascent].bHasGripPosition &&
		   track.Keys[ascent - 1u].bVisible && track.Keys[ascent - 1u].bHasGripPosition &&
		   track.Keys[ascent - 1u].GripPosition[1] < track.Keys[ascent].GripPosition[1])
	{
		--ascent;
	}

	if (ascent < arrived &&
		end[1] - track.Keys[ascent].GripPosition[1] > 2.f * LostArk::Shared::WorldCollision::PLAYER_HALF_EXTENT_Y)
	{
		return &track.Keys[ascent];
	}

	return arrived ? &track.Keys[arrived] : nullptr;
}

// 호출 · KoukuLogicRegion::Drag_HookedPlayer, KoukuLogicRegion::Hang_PlayerOnRegion
double Hook_TrackTimeMs(const LostArk::Server::BOSS_LOGIC_REGION& region, const uint32_t patternElapsedTicks) noexcept
{
	const auto& track = region.WorldTrack;
	const auto startTicks = LostArk::Server::CKoukuSaydonLogicRuntime::Ticks_FromMs(track.iStartMs);
	const double elapsed =
		region.eAnchor == LostArk::Server::BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT
			? double(patternElapsedTicks) * (1000.0 / 30.0) - track.iStartMs
			: double(patternElapsedTicks - (std::min)(patternElapsedTicks, startTicks)) * (1000.0 / 30.0);

	return (elapsed - track.iStartDelayMs) * track.fPlaybackSpeed;
}

/* 플레이어를 방금 잡은 판정 영역에 부착한다. 영역은 월드
	객체의 변환 트랙을 따르며, 서버는 영역을 가리키는
	부착 정보와 방이 집행할 마감을 보관한다. 패턴이 중단되어도
	마감은 유효하다. 구운 손잡이 키가 있으면 XYZ를
	모두 따르고, 옛 영역은 기존 지면 끌기 높이를 쓴다. */
// 호출 · CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
bool Hang_PlayerOnRegion(
	LostArk::Server::SERVER_PLAYER& player,
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const uint32_t patternElapsedTicks,
	const uint32_t windowIndex,
	const uint32_t regionIndex,
	const uint32_t releaseTick,
	const uint32_t serverTick,
	const LostArk::Server::CServerNavigation* navigation) noexcept
{
	const auto* release = Resolve_HookReleaseKey(region);

	if (release && release->bHasGripPosition && !region.WorldTrack.Keys.empty() &&
		region.WorldTrack.Keys.back().bHasGripPosition &&
		region.WorldTrack.Keys.back().GripPosition[1] - release->GripPosition[1] >
			2.f * LostArk::Shared::WorldCollision::PLAYER_HALF_EXTENT_Y &&
		Hook_TrackTimeMs(region, patternElapsedTicks) >= release->iTimeMs)
	{
		return false;
	}

	LOGIC_REGION_TRANSFORM transform;

	if (0u == releaseTick || 0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction ||
		PLAYER_ACTION_STATE::FEAR == player.eAction ||
		!Resolve_LogicRegionTransform(region, boss, patternElapsedTicks, transform) ||
		!std::isfinite(transform.centerX) || !std::isfinite(transform.centerZ) || !std::isfinite(transform.yaw))
	{
		return false;
	}

	/* The hook lanes cross cells this Area never baked as walkable, so a
		navigation refusal must not cancel the catch. Sample the floor when the
		grid can answer and otherwise keep the height the runner already had. */
	LostArk::Server::SERVER_NAV_POINT ground{};
	const bool hasGround = nullptr != navigation && navigation->Resolve_TraversalStep(
														player.fPositionX,
														player.fPositionZ,
														transform.centerX,
														transform.centerZ,
														ground);

	player.iAttachmentOwnerNetEntityId = boss.iNetEntityId;
	player.eAttachmentSlot = PLAYER_ATTACHMENT_SLOT::WORLD_HOOK_TIP;
	player.iAttachmentPatternSequence = boss.iPatternSequence;
	player.fAttachmentLocalOffsetX = 0.f;
	player.fAttachmentLocalOffsetY = 0.f;
	player.fAttachmentLocalOffsetZ = 0.f;
	// Hook travels on local +X; player animations face local +Z.
	player.fAttachmentYawOffsetDegrees = 90.f;
	player.iAttachmentWindowIndex = windowIndex;
	player.iAttachmentRegionIndex = regionIndex;
	player.iAttachmentReleaseTick = releaseTick;
	player.eAction = PLAYER_ACTION_STATE::GRABBED;
	player.iActionStartTick = serverTick;
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.iComboStage = 0u;
	player.hasBufferedComboInput = false;
	player.hasReleasedHold = false;
	player.PendingCommand.Clear();
	player.TriggerMove = {};
	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0u;
	player.isCombatReady = false;
	player.fPositionX = transform.hasGrip ? transform.grip[0] : transform.centerX;

	// 판단 1. 추적 표본에 실제 손잡이 위치가 있으면 플레이어 높이를 그 Y에 맞춘다. 없는 경우에만 지면을 찾았는지에 따라 높이를 정한다.
	if (transform.hasGrip)
	{
		player.fPositionY = transform.grip[1];
	}
	else if (hasGround)
	{
		player.fPositionY = ground.y;
	}

	player.fPositionZ = transform.hasGrip ? transform.grip[2] : transform.centerZ;
	player.fYawDegrees = Wrap180(transform.yaw + 90.f);

	return true;
}

static bool Nearby_Floor(
	const CServerNavigation*& navigation,
	const std::array<float, 3>& grip,
	SERVER_NAV_POINT& ground,
	const float maximumDistance)
{
	return std::isfinite(ground.x) && std::isfinite(ground.y) && std::isfinite(ground.z) &&
		   std::abs(ground.y - grip[1]) <= maximumDistance &&
		   std::hypot(ground.x - grip[0], ground.z - grip[2]) <= maximumDistance &&
		   navigation->Is_InSameNavigationGrid(grip[0], grip[2], ground.x, ground.z) &&
		   navigation->Is_PointWalkableExact(ground.x, ground.z, ground.y);
}

// 호출 · KoukuLogicRegion::Drag_HookedPlayer
bool Resolve_HookReleaseGround(
	const LostArk::Server::CServerNavigation* navigation,
	const array<float, 3u>& grip,
	LostArk::Server::SERVER_NAV_POINT& ground) noexcept
{
	if (!navigation)
	{
		return false;
	}

	// Grip height is above the deck. An unbaked cell under it has no valid
	// same-level reference, so admit the ordinary spawn projection only
	// within one player body of the endpoint, on this exact navigation grid.
	constexpr float maximumDistance = 2.f * LostArk::Shared::WorldCollision::PLAYER_HALF_EXTENT_Y;

	if (navigation->Project_PointOnSameLevel(grip[0], grip[2], ground, grip[1]) &&
		Nearby_Floor(navigation, grip, ground, maximumDistance))
	{
		return true;
	}

	return navigation->Project_Point(grip[0], grip[2], ground, grip[1]) &&
		   Nearby_Floor(navigation, grip, ground, maximumDistance);
}

/* 손잡이는 마지막 상승이 시작될 때까지만 플레이어를 운반한다. 공중의
    마지막 키까지 따라가지 않으며 실제 부착 해제는 방이 처리한다. */
// 호출 · CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
bool Drag_HookedPlayer(
	LostArk::Server::SERVER_PLAYER& player,
	const LostArk::Server::BOSS_LOGIC_REGION& region,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const uint32_t patternElapsedTicks,
	const uint32_t serverTick,
	const LostArk::Server::CServerNavigation* navigation) noexcept
{
	const auto* release = Resolve_HookReleaseKey(region);

	// 판단 1. 월드 기준 손잡이 트랙이 해제 키 시각에 도달하면 이미 월드 좌표인 해제 위치를 사용한다. 보스의 현재 위치로 같은 좌표를 한 번 더 이동시키지 않는다.
	if (region.eAnchor == BOSS_LOGIC_REGION_ANCHOR::WORLD && release && release->bHasGripPosition &&
		Hook_TrackTimeMs(region, patternElapsedTicks) >= release->iTimeMs)
	{
		// Baked grip XYZ is already in world metres, just as in
		// Resolve_LogicRegionTransform; never apply the boss basis again.
		const auto& position = release->GripPosition;
		SERVER_NAV_POINT ground{};

		if (Resolve_HookReleaseGround(navigation, position, ground))
		{
			player.fPositionX = ground.x;
			player.fPositionY = ground.y;
			player.fPositionZ = ground.z;
			player.hasMoveGoal = false;
			return false;
		}

		// 바닥 착지 검증이 실패하면 상승을 재개하거나 공중에서 플레이어를 놓지
		// 않는다. 운반체가 소유권을 지닌 채 같은 경계에서 다시 시도한다.
		player.fPositionX = position[0];
		player.fPositionY = position[1];
		player.fPositionZ = position[2];
		// 다음 방 틱에는 쿠크 Logic보다 플레이어의 부착 마감 검사가
		// 먼저 실행된다. 그 선행 갱신이 끝날 때까지 소유권을 유지한다.
		player.iAttachmentReleaseTick = CKoukuSaydonLogicRuntime::Add_Ticks(serverTick, 2u);
		return true;
	}

	LOGIC_REGION_TRANSFORM transform;
	const bool visible = Resolve_LogicRegionTransform(region, boss, patternElapsedTicks, transform);

	if ((!visible && !Resolve_LogicRegionTransform(region, boss, patternElapsedTicks, transform, false)) ||
		!std::isfinite(transform.centerX) || !std::isfinite(transform.centerZ) || !std::isfinite(transform.yaw))
	{
		return false;
	}

	SERVER_NAV_POINT ground{};
	const bool hasGround = navigation && navigation->Resolve_TraversalStep(
											 player.fPositionX,
											 player.fPositionZ,
											 transform.centerX,
											 transform.centerZ,
											 ground);

	player.fPositionX = transform.hasGrip ? transform.grip[0] : transform.centerX;

	if (transform.hasGrip)
	{
		player.fPositionY = transform.grip[1];
	}
	else if (hasGround)
	{
		player.fPositionY = ground.y;
	}

	player.fPositionZ = transform.hasGrip ? transform.grip[2] : transform.centerZ;
	player.fYawDegrees = Wrap180(transform.yaw + player.fAttachmentYawOffsetDegrees);
	player.hasMoveGoal = false;
	player.isCombatReady = false;

	if (!visible)
	{
		return false;
	}

	return !release || Hook_TrackTimeMs(region, patternElapsedTicks) < release->iTimeMs;
}

NS_END
