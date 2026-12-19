#include "Gameplay/CombatCollisionContract.h"
#include "Shared_Defines.h"

NS_BEGIN(LostArk::Shared::CombatCollision)

constexpr double DIRECTION_EPSILON_SQUARED = 0.000000000001;
constexpr double PI = 3.14159265358979323846;
constexpr double DEGREES_TO_RADIANS = PI / 180.0;

// 주요 사용처 · CombatCollision::Circle_IntersectsCone, CombatCollision::Circle_IntersectsCross
struct VECTOR2 final
{
	double x = 0.0;
	double z = 0.0;
};

// 주요 호출 · CombatCollision::Circle_IntersectsCone, CombatCollision::Circle_IntersectsCross
static bool IsFinite(const float value) noexcept
{
	return isfinite(value);
}

// 주요 호출 · CombatCollision::Circle_IntersectsCone, CombatCollision::Circle_IntersectsCross
static bool Is_PositiveFinite(const float value) noexcept
{
	return IsFinite(value) && value > 0.f;
}

// 호출 · CombatCollision::Is_Valid, CombatCollision::Segment_IntersectsCircle
template <typename TCircle>

// 충돌 판정 전에 넘겨받은 원의 위치와 반지름이 계산에 사용 가능한지 검사한다.
static bool Is_ValidCircle(const TCircle& circle) noexcept
{
	return IsFinite(circle.fCenterX) && IsFinite(circle.fCenterZ) && Is_PositiveFinite(circle.fRadius);
}

// 주요 호출 · BodiesOverlap, CombatCollision::Circle_IntersectsCone
static double LengthSquared(const VECTOR2& value) noexcept
{
	return value.x * value.x + value.z * value.z;
}

// 호출 · DistanceSquaredToSegment, DistanceSquaredToEllipseArc
static double DistanceSquared(const VECTOR2& left, const VECTOR2& right) noexcept
{
	return LengthSquared({left.x - right.x, left.z - right.z});
}

// XZ 방향을 단위 forward와 수직 right로 바꾼다. 유효하지 않은 방향이면 출력 전에 false다.
// 주요 호출 · CombatCollision::Circle_IntersectsCone, CombatCollision::Circle_IntersectsCross
static bool Normalize_Direction(
	const float forwardX, const float forwardZ, VECTOR2& outForward, VECTOR2& outRight) noexcept
{
	if (!IsFinite(forwardX) || !IsFinite(forwardZ))
	{
		return false;
	}

	const VECTOR2 forward{forwardX, forwardZ};
	const double lengthSquared = LengthSquared(forward);

	// 판단 1. 길이가 0에 가깝거나 유한하지 않은 방향은 단위 벡터를 정할 수 없다. 나누기 전에 중단해 잘못된 전방이 충돌 결과에 섞이지 않게 한다.
	if (!isfinite(lengthSquared) || lengthSquared <= DIRECTION_EPSILON_SQUARED)
	{
		return false;
	}

	const double inverseLength = 1.0 / sqrt(lengthSquared);
	outForward = {forward.x * inverseLength, forward.z * inverseLength};
	outRight = {outForward.z, -outForward.x};

	return true;
}

// 경계의 수치 오차를 거리 단위에서 더한 뒤 제곱 비교한다. 제곱 거리 자체에 epsilon을 더하지 않는다.
// 주요 호출 · BodiesOverlap, CombatCollision::Circle_IntersectsCone
static bool WithinInclusiveRadius(const double distanceSquared, const double radius) noexcept
{
	const double inclusiveRadius = radius + CONTACT_EPSILON;

	return distanceSquared <= inclusiveRadius * inclusiveRadius;
}

// 두 지역 좌표를 사각형 범위로 clamp하면 최근접점이 된다. 점이 안쪽이면 거리 제곱은 0이다.
// 주요 호출 · CombatCollision::Circle_IntersectsCross, CombatCollision::Circle_IntersectsForwardBox
static double DistanceSquaredToLocalRectangle(
	const double localForward,
	const double localRight,
	const double minimumForward,
	const double maximumForward,
	const double minimumRight,
	const double maximumRight) noexcept
{
	const double closestForward = clamp(localForward, minimumForward, maximumForward);
	const double closestRight = clamp(localRight, minimumRight, maximumRight);
	const double deltaForward = localForward - closestForward;
	const double deltaRight = localRight - closestRight;

	return deltaForward * deltaForward + deltaRight * deltaRight;
}

// 선분 투영 비율을 [0,1]로 제한한다. 길이가 거의 0이면 시작점과의 거리로 계산한다.
// 주요 호출 · CombatCollision::Circle_IntersectsCone, CombatCollision::Circle_IntersectsEllipticSector
static double DistanceSquaredToSegment(const VECTOR2& point, const VECTOR2& start, const VECTOR2& end) noexcept
{
	const VECTOR2 segment{end.x - start.x, end.z - start.z};
	const double segmentLengthSquared = LengthSquared(segment);

	// 판단 1. 양 끝이 사실상 같은 선분은 투영할 축이 없다. 시작점과의 거리 제곱으로 처리한다.
	if (segmentLengthSquared <= DIRECTION_EPSILON_SQUARED)
	{
		return DistanceSquared(point, start);
	}

	const VECTOR2 fromStart{point.x - start.x, point.z - start.z};
	const double projection =
		clamp((fromStart.x * segment.x + fromStart.z * segment.z) / segmentLengthSquared, 0.0, 1.0);
	const VECTOR2 closest{start.x + segment.x * projection, start.z + segment.z * projection};

	return DistanceSquared(point, closest);
}

using POLYNOMIAL = array<double, 5>;
using POLYNOMIAL_ROOTS = array<double, 4>;

// coefficients[i]는 i차 계수다. Horner 방식으로 최고 차수부터 곱셈과 덧셈을 누적한다.
// 호출 · Find_PolynomialRoots
static double Evaluate_Polynomial(const POLYNOMIAL& coefficients, int degree, const double value) noexcept
{
	double result = coefficients[degree];

	// 판단 1. 최고차 계수부터 한 차수씩 현재 좌표를 곱하고 다음 계수를 더한다. 별도 거듭제곱 없이 같은 점의 다항식 값을 구한다.
	while (degree > 0)
	{
		result = result * value + coefficients[--degree];
	}

	return result;
}

// 인접한 같은 근은 한 번만 보관하고 다항식 차수보다 많은 근을 쓰지 않는다.
static void Append_DistinctRoot(POLYNOMIAL_ROOTS& roots, int& count, int degree, double root)
{
	// 판단 1. 수치 오차 내에서 마지막 근과 같으면 같은 교점을 두 번 넣지 않는다. 근 목록은 원래 차수를 넘겨 쓸 수 없다.
	if (count < degree && (count == 0 || abs(roots[count - 1] - root) > 1.e-12))
	{
		roots[count++] = root;
	}
}

// 도함수의 근 사이에서는 다항식이 단조이므로 구간별 부호 변화에서 근을 찾는다.
// 1차까지 재귀해 임계점을 구하고 48회 이분법을 사용한다. 임계점 근처의 0 판정으로 중근도 후보에 넣는다.
// 차수는 최대 4이며 고정 배열을 사용한다. 오차 임계값이 있으므로 모든 입력의 정확한 근을 보장하는 기호 계산은 아니다.
// 호출 · DistanceSquaredToEllipseArc
static int Find_PolynomialRoots(
	const POLYNOMIAL& coefficients, int degree, const double low, const double high, POLYNOMIAL_ROOTS& roots) noexcept
{
	// 판단 1. 최고차항이 0이면 실제 차수가 낮다. 상수·일차식 처리나 도함수의 근 찾기에 들어가기 전에 차수를 바로잡는다.
	while (degree > 0 && coefficients[degree] == 0.0)
	{
		--degree;
	}

	if (degree == 0)
	{
		return 0;
	}

	if (degree == 1)
	{
		const double root = -coefficients[0] / coefficients[1];

		if (root < low || root > high)
		{
			return 0;
		}

		roots[0] = root;
		return 1;
	}

	POLYNOMIAL derivative{};

	for (int i = 1; i <= degree; ++i)
	{
		derivative[i - 1] = coefficients[i] * i;
	}

	POLYNOMIAL_ROOTS criticalPoints{};
	const int criticalCount = Find_PolynomialRoots(derivative, degree - 1, low, high, criticalPoints);
	int count = 0;
	double left = low;
	double leftValue = Evaluate_Polynomial(coefficients, degree, left);

	if (abs(leftValue) <= 1.e-14)
	{
		Append_DistinctRoot(roots, count, degree, left);
	}

	for (int i = 0; i <= criticalCount; ++i)
	{
		const double right = i == criticalCount ? high : criticalPoints[i];
		const double rightValue = Evaluate_Polynomial(coefficients, degree, right);

		// 판단 2. 구간 양 끝의 부호가 다르면 그 사이에 근이 있다. 중점의 부호와 같은 쪽 끝을 옮겨 근을 좁히고, 부호 변화가 없는 이웃 구간과 섞지 않는다.
		if ((leftValue < 0.0 && rightValue > 0.0) || (leftValue > 0.0 && rightValue < 0.0))
		{
			double a = left, b = right, valueA = leftValue;

			for (int iteration = 0; iteration < 48; ++iteration)
			{
				const double midpoint = (a + b) * 0.5;
				const double value = Evaluate_Polynomial(coefficients, degree, midpoint);

				if ((valueA < 0.0) == (value < 0.0))
				{
					a = midpoint;
					valueA = value;
				}
				else
				{
					b = midpoint;
				}
			}

			Append_DistinctRoot(roots, count, degree, (a + b) * 0.5);
		}

		if (abs(rightValue) <= 1.e-14)
		{
			Append_DistinctRoot(roots, count, degree, right);
		}

		left = right;
		leftValue = rightValue;
	}

	return count;
}

// 반각 매개변수 t로 타원 호의 점을 복원해 충돌 후보까지의 제곱 거리를 구한다.
static double EllipseArcDistanceSquaredAt(const VECTOR2& point, double radiusX, double radiusZ, double t)
{
	const double divisor = 1.0 + t * t;

	return DistanceSquared(point, {radiusX * 2.0 * t / divisor, radiusZ * (1.0 - t * t) / divisor});
}

// 호출 · CombatCollision::Circle_IntersectsEllipticSector
static double DistanceSquaredToEllipseArc(
	const VECTOR2& point,
	const double radiusX,
	const double radiusZ,
	const double startAngle,
	const double endAngle) noexcept
{
	// 호출자가 사분면을 [0, pi/2]로 접어 t=tan(theta/2)를 [0,1]에 둔다.
	// 타원 (a*sin(theta), b*cos(theta))에서 점 (x,z)까지 거리의 정지점은 다음 4차식을 만족한다.
	// a*x*t^4 + 2*(b*z-a^2+b^2)*t^3 + 2*(a^2-b^2+b*z)*t-a*x=0.
	// 호 양 끝과 이 정지점 후보들의 거리 제곱 중 최소값을 고른다.
	const double ax = radiusX * point.x;
	const double bz = radiusZ * point.z;
	const double difference = radiusX * radiusX - radiusZ * radiusZ;
	POLYNOMIAL coefficients{-ax, 2.0 * (difference + bz), 0.0, 2.0 * (bz - difference), ax};
	double scale = 0.0;

	for (const double value : coefficients)
	{
		scale = (max)(scale, abs(value));
	}

	// 판단 1. 타원 호까지의 거리에서 근을 찾을 다항식은 가장 큰 계수로 스케일을 맞춘다. 계수가 전부 0인 경우에는 나누지 않는다.
	if (scale > 0.0)
	{
		for (double& value : coefficients)
		{
			value /= scale;
		}
	}

	// 계수를 최대 절댓값으로 나눠 위 근 탐색의 절대 오차 판정에 전달한다.
	const double low = tan(startAngle * 0.5);
	const double high = tan(endAngle * 0.5);
	double minimum = (min)(EllipseArcDistanceSquaredAt(point, radiusX, radiusZ, low),
						   EllipseArcDistanceSquaredAt(point, radiusX, radiusZ, high));
	POLYNOMIAL_ROOTS roots{};
	const int count = Find_PolynomialRoots(coefficients, 4, low, high, roots);

	for (int i = 0; i < count; ++i)
	{
		minimum = (min)(minimum, EllipseArcDistanceSquaredAt(point, radiusX, radiusZ, roots[i]));
	}

	return minimum;
}

// 호출 · CombatCollision::Circles_Overlap
static bool BodiesOverlap(
	const double leftX, const double leftZ, const double leftRadius, const BODY_CIRCLE_XZ& right) noexcept
{
	const VECTOR2 delta{static_cast<double>(right.fCenterX) - leftX, static_cast<double>(right.fCenterZ) - leftZ};

	return WithinInclusiveRadius(LengthSquared(delta), leftRadius + right.fRadius);
}

// 주요 호출 · CombatCollision::Circle_IntersectsCone, CombatCollision::Circle_IntersectsCross
bool Is_Valid(const BODY_CIRCLE_XZ& circle) noexcept
{
	return Is_ValidCircle(circle);
}

// 호출 · CombatCollision::Circles_Overlap
bool Is_Valid(const CIRCLE_XZ& circle) noexcept
{
	return Is_ValidCircle(circle);
}

// 두 원 중심 사이 거리와 반경 합을 비교한다. 입력이 잘못되면 겹침을 보고하지 않는다.
// 주요 호출 · CGameRoom::Update_KoukuWorldBodies(GameRoom_KoukuTest.cpp), CGameRoom::Apply_EstherStrikeHits(GameRoom_PlayerCommands.cpp)
bool Circles_Overlap(const CIRCLE_XZ& circle, const BODY_CIRCLE_XZ& target) noexcept
{
	return Is_Valid(circle) && Is_Valid(target) &&
		   BodiesOverlap(circle.fCenterX, circle.fCenterZ, circle.fRadius, target);
}

// 공유 전투 판정이 두 원의 거리와 반지름으로 겹침을 계산한다. 이 조회는 대상 상태를 변경하지 않는다.
bool Circles_Overlap(const BODY_CIRCLE_XZ& left, const BODY_CIRCLE_XZ& right) noexcept
{
	return Is_Valid(left) && Is_Valid(right) && BodiesOverlap(left.fCenterX, left.fCenterZ, left.fRadius, right);
}

// 바깥 원과 닿고 안쪽 빈 원 안에 완전히 들어가지 않으면 띠에 걸친다.
// 주요 호출 · KoukuLogicRegion::Contains_LogicRegion(KoukuLogicRegion.cpp), KoukuLogicRegion::Intersects_LogicRegion(KoukuLogicRegion.cpp)
bool Circle_IntersectsRing(
	const BODY_CIRCLE_XZ& target,
	const float centerX,
	const float centerZ,
	const float innerRadius,
	const float outerRadius) noexcept
{
	// 판단 1. 대상 원과 고리의 두 반지름을 유효한 수치로 표현할 수 있어야 안쪽 빈 영역과 바깥 경계를 비교할 수 있다.
	if (!Is_Valid(target) || !IsFinite(centerX) || !IsFinite(centerZ) || !IsFinite(innerRadius) ||
		!Is_PositiveFinite(outerRadius) || innerRadius < 0.f || innerRadius > outerRadius)
	{
		return false;
	}

	const VECTOR2 delta{static_cast<double>(target.fCenterX) - centerX, static_cast<double>(target.fCenterZ) - centerZ};
	const double distance = sqrt(LengthSquared(delta));
	const double epsilon = CONTACT_EPSILON;
	const double targetRadius = target.fRadius;
	const double inner = innerRadius;
	const double outer = outerRadius;

	return distance <= outer + targetRadius + epsilon && distance + targetRadius + epsilon >= inner;
}

// 대상 중심을 단위 전방/오른쪽 기저로 투영한 뒤 지역 사각형의 최근접점 거리를 구한다.
// 주요 호출 · CGameRoom::Predict_GuideContactRisk(GameRoom_GuideThreat.cpp), CGameRoom::Update_Hammer(GameRoom_KoukuPlayerCommands.cpp)
bool Circle_IntersectsForwardBox(
	const BODY_CIRCLE_XZ& target,
	const float originX,
	const float originZ,
	const float forwardX,
	const float forwardZ,
	const float length,
	const float halfWidth) noexcept
{
	VECTOR2 forward{};
	VECTOR2 right{};

	// 판단 1. 전방 박스의 원점·크기와 대상 원이 유효해야 대상을 박스 좌표에 투영해 접촉을 계산할 수 있다.
	if (!Is_Valid(target) || !IsFinite(originX) || !IsFinite(originZ) || !Is_PositiveFinite(length) ||
		!Is_PositiveFinite(halfWidth) || !Normalize_Direction(forwardX, forwardZ, forward, right))
	{
		return false;
	}

	const VECTOR2 delta{static_cast<double>(target.fCenterX) - originX, static_cast<double>(target.fCenterZ) - originZ};
	const double localForward = delta.x * forward.x + delta.z * forward.z;
	const double localRight = delta.x * right.x + delta.z * right.z;

	return WithinInclusiveRadius(
		DistanceSquaredToLocalRectangle(localForward, localRight, 0.0, length, -halfWidth, halfWidth),
		target.fRadius);
}

// 두 중심 직사각형 중 가까운 경계까지의 거리를 대상 반경과 비교한다.
// 호출 · ValtanPattern::ContainsPatternHit(ValtanPatternHits.cpp)
bool Circle_IntersectsCross(
	const BODY_CIRCLE_XZ& target,
	const float centerX,
	const float centerZ,
	const float forwardX,
	const float forwardZ,
	const float halfLength,
	const float halfWidth) noexcept
{
	VECTOR2 forward{};
	VECTOR2 right{};

	// 판단 1. 십자 중심과 두 띠의 치수가 유효해야 대상 원과 가로·세로 띠 중 어느 쪽이 접하는지 계산할 수 있다.
	if (!Is_Valid(target) || !IsFinite(centerX) || !IsFinite(centerZ) || !Is_PositiveFinite(halfLength) ||
		!Is_PositiveFinite(halfWidth) || !Normalize_Direction(forwardX, forwardZ, forward, right))
	{
		return false;
	}

	const VECTOR2 delta{static_cast<double>(target.fCenterX) - centerX, static_cast<double>(target.fCenterZ) - centerZ};
	const double localForward = delta.x * forward.x + delta.z * forward.z;
	const double localRight = delta.x * right.x + delta.z * right.z;
	const double longitudinalDistanceSquared =
		DistanceSquaredToLocalRectangle(localForward, localRight, -halfLength, halfLength, -halfWidth, halfWidth);
	const double lateralDistanceSquared =
		DistanceSquaredToLocalRectangle(localForward, localRight, -halfWidth, halfWidth, -halfLength, halfLength);

	return WithinInclusiveRadius((min)(longitudinalDistanceSquared, lateralDistanceSquared), target.fRadius);
}

// 회전한 세 띠 중 하나라도 대상 원과 닿으면 교차한다. 새 도형 객체를 동적으로 할당하지 않는다.
// 호출 · ValtanPattern::ContainsPatternHit(ValtanPatternHits.cpp)
bool Circle_IntersectsSixDirections(
	const BODY_CIRCLE_XZ& target,
	const float centerX,
	const float centerZ,
	const float forwardX,
	const float forwardZ,
	const float halfLength,
	const float halfWidth) noexcept
{
	VECTOR2 forward{};
	VECTOR2 right{};

	if (!Is_Valid(target) || !IsFinite(centerX) || !IsFinite(centerZ) || !Is_PositiveFinite(halfLength) ||
		!Is_PositiveFinite(halfWidth) || !Normalize_Direction(forwardX, forwardZ, forward, right))
	{
		return false;
	}

	const VECTOR2 delta{static_cast<double>(target.fCenterX) - centerX, static_cast<double>(target.fCenterZ) - centerZ};
	const double localForward = delta.x * forward.x + delta.z * forward.z;
	const double localRight = delta.x * right.x + delta.z * right.z;
	constexpr double COSINE_60 = 0.5;
	constexpr double SINE_60 = 0.86602540378443864676;
	constexpr array<double, 3u> STRIP_COSINES{1.0, COSINE_60, COSINE_60};
	constexpr array<double, 3u> STRIP_SINES{0.0, SINE_60, -SINE_60};
	double minimumDistanceSquared = (numeric_limits<double>::max)();

	// 판단 1. 반대 방향 두 갈래가 같은 띠를 이루므로 저장된 축마다 대상 원이 닿는지 검사한다. 한 축에만 닿아도 여섯 갈래 공격에 맞는다.
	for (size_t strip = 0u; strip < STRIP_COSINES.size(); ++strip)
	{
		const double along = localForward * STRIP_COSINES[strip] + localRight * STRIP_SINES[strip];
		const double across = -localForward * STRIP_SINES[strip] + localRight * STRIP_COSINES[strip];
		minimumDistanceSquared =
			(min)(minimumDistanceSquared,
				  DistanceSquaredToLocalRectangle(along, across, -halfLength, halfLength, -halfWidth, halfWidth));
	}

	return WithinInclusiveRadius(minimumDistanceSquared, target.fRadius);
}

// Valtan 엄폐와 Mario 이동 구간 판정 등이 사용한다. 경계 접촉과 길이 0인 유효 선분도 포함한다.
// 호출 · CGameRoom::Update_MarioBombContacts(GameRoom_KoukuMiniGames.cpp), KoukuLogicRegion::Swept_CenteredWorldCircleContainsPlayer(KoukuLogicRegion.cpp)
bool Segment_IntersectsCircle(
	const float startX, const float startZ, const float endX, const float endZ, const CIRCLE_XZ& circle) noexcept
{
	// 판단 1. 선분의 끝점이나 대상 원이 유효하지 않으면 가장 가까운 점을 계산할 수 없어 접촉으로 처리하지 않는다.
	if (!Is_ValidCircle(circle) || !IsFinite(startX) || !IsFinite(startZ) || !IsFinite(endX) || !IsFinite(endZ))
	{
		return false;
	}

	return WithinInclusiveRadius(
		DistanceSquaredToSegment(
			VECTOR2{circle.fCenterX, circle.fCenterZ},
			VECTOR2{startX, startZ},
			VECTOR2{endX, endZ}),
		circle.fRadius);
}

// 중심이 내부인지 먼저 확인하고, 두 방사 선분과 원호까지의 최소 거리로 몸체 반경 접촉을 판정한다.
// 주요 호출 · CGameRoom::Update_KoukuWorldBodies(GameRoom_KoukuTest.cpp), KoukuLogicRegion::Intersects_LogicRegion(KoukuLogicRegion.cpp)
bool Circle_IntersectsCone(
	const BODY_CIRCLE_XZ& target,
	const float originX,
	const float originZ,
	const float forwardX,
	const float forwardZ,
	const float length,
	const float angleDegrees) noexcept
{
	VECTOR2 forward{};
	VECTOR2 right{};

	if (!Is_Valid(target) || !IsFinite(originX) || !IsFinite(originZ) || !Is_PositiveFinite(length) ||
		!Is_PositiveFinite(angleDegrees) || angleDegrees > 360.f ||
		!Normalize_Direction(forwardX, forwardZ, forward, right))
	{
		return false;
	}

	const VECTOR2 origin{originX, originZ};
	const VECTOR2 center{target.fCenterX, target.fCenterZ};
	const VECTOR2 delta{center.x - origin.x, center.z - origin.z};
	const double distanceSquared = LengthSquared(delta);
	const double distance = sqrt(distanceSquared);

	// 판단 1. 각도가 360도면 방향으로 잘라낼 영역이 없다. 양쪽 경계선을 평가하기 전에 원 전체의 반경으로 판정한다.
	if (angleDegrees == 360.f)
	{
		return WithinInclusiveRadius(distanceSquared, length + target.fRadius);
	}

	const double halfAngle = angleDegrees * 0.5 * DEGREES_TO_RADIANS;
	const double cosine = cos(halfAngle);
	const double sine = sin(halfAngle);
	const double localForward = delta.x * forward.x + delta.z * forward.z;
	const bool directionInside = distance <= CONTACT_EPSILON || localForward / distance >= cosine;

	if (directionInside && distance <= length + CONTACT_EPSILON)
	{
		return true;
	}

	const VECTOR2 positiveBoundary{forward.x * cosine + right.x * sine, forward.z * cosine + right.z * sine};
	const VECTOR2 negativeBoundary{forward.x * cosine - right.x * sine, forward.z * cosine - right.z * sine};
	const VECTOR2 positiveEnd{origin.x + positiveBoundary.x * length, origin.z + positiveBoundary.z * length};
	const VECTOR2 negativeEnd{origin.x + negativeBoundary.x * length, origin.z + negativeBoundary.z * length};
	double minimumDistanceSquared = (min)(DistanceSquaredToSegment(center, origin, positiveEnd),
										  DistanceSquaredToSegment(center, origin, negativeEnd));

	if (directionInside)
	{
		const double radialDistance = abs(distance - length);
		minimumDistanceSquared = (min)(minimumDistanceSquared, radialDistance * radialDistance);
	}

	return WithinInclusiveRadius(minimumDistanceSquared, target.fRadius);
}

// 큰 외접 원으로 후보를 거른 뒤 타원 지역 공간의 각도/내부를 확인한다.
// 외부 중심은 두 방사 선분과 타원 호까지의 실제 거리로 몸체 원과의 접촉을 판정한다.
// 호출 · KoukuLogicRegion::Contains_LogicRegion(KoukuLogicRegion.cpp), KoukuLogicRegion::Intersects_LogicRegion(KoukuLogicRegion.cpp)
bool Circle_IntersectsEllipticSector(
	const BODY_CIRCLE_XZ& target,
	const float originX,
	const float originZ,
	const float forwardX,
	const float forwardZ,
	const float radiusX,
	const float radiusZ,
	const float angleDegrees,
	const bool reverse) noexcept
{
	VECTOR2 forward{}, right{};

	if (!Is_Valid(target) || !IsFinite(originX) || !IsFinite(originZ) || !Is_PositiveFinite(radiusX) ||
		!Is_PositiveFinite(radiusZ) || !IsFinite(angleDegrees) || angleDegrees < 0.f || angleDegrees > 360.f ||
		!Normalize_Direction(forwardX, forwardZ, forward, right))
	{
		return false;
	}

	const double angle = reverse ? 360.0 - angleDegrees : angleDegrees;

	if (angle == 0.0)
	{
		return false;
	}

	const VECTOR2 delta{static_cast<double>(target.fCenterX) - originX, static_cast<double>(target.fCenterZ) - originZ};

	// 판단 1. 큰 반지름에 대상 원의 반경을 더한 바깥 원에도 닿지 않으면 타원 부채꼴의 호와 양 끝선을 따로 비교할 필요가 없다.
	if (!WithinInclusiveRadius(LengthSquared(delta), (max)(radiusX, radiusZ) + static_cast<double>(target.fRadius)))
	{
		return false;
	}

	const double directionSign = reverse ? -1.0 : 1.0;
	const VECTOR2 point{
		(delta.x * right.x + delta.z * right.z) * directionSign,
		(delta.x * forward.x + delta.z * forward.z) * directionSign};
	const double halfAngle = angle * 0.5 * DEGREES_TO_RADIANS;
	const VECTOR2 normalized{point.x / radiusX, point.z / radiusZ};

	if (LengthSquared(normalized) <= 1.0 && abs(atan2(normalized.x, normalized.z)) <= halfAngle)
	{
		return true;
	}

	double minimum = numeric_limits<double>::infinity();

	if (angle < 360.0)
	{
		const double x = radiusX * sin(halfAngle);
		const double z = radiusZ * cos(halfAngle);
		minimum = (min)(DistanceSquaredToSegment(point, {}, {x, z}), DistanceSquaredToSegment(point, {}, {-x, z}));
	}

	// 몸체는 m 단위의 원으로 유지한다. 정규화 타원 공간에서 몸체 반경까지 같은 비율로 바꾸면
	// 좁은 축에서 실제로 닿지 않는 몸체를 명중으로 판정할 수 있다.
	for (const double xSign : {-1.0, 1.0})
	{
		minimum = (min)(minimum,
						DistanceSquaredToEllipseArc(
							{point.x * xSign, point.z},
							radiusX,
							radiusZ,
							0.0,
							(min)(halfAngle, PI * 0.5)));

		if (halfAngle > PI * 0.5)
		{
			minimum = (min)(minimum,
							DistanceSquaredToEllipseArc(
								{point.x * xSign, -point.z},
								radiusX,
								radiusZ,
								PI - halfAngle,
								PI * 0.5));
		}
	}

	return WithinInclusiveRadius(minimum, target.fRadius);
}

NS_END
