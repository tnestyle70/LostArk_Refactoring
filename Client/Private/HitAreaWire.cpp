// 투영한 화면 좌표의 선을 현재 viewport의 배경 draw list에 제출한다.
#include "imgui.h"
#include "Client_StdDefines.h"

// 전투·저작 도형 값을 선분으로 해석하는 정적 그리기 함수다.
#include "HitAreaWire.h"

// 현재 카메라의 view/projection 행렬을 조회한다.
#include "GameInstance.h"

// 원호의 sin/cos와 축 길이의 유한값 검사를 사용한다.
#include <cmath>

// 정수 cm 거리를 월드 m로 바꾸고 원호 하나를 48개 선분으로 나눈다.
static constexpr f32_t UNITS_TO_METERS = 0.01f;
static constexpr int32_t ARC_SEGMENTS = 48;

// Draw_Segment가 만든 homogeneous clip 좌표를 D3D 시야체의 여섯 면과 w>0에 자른다.
// 끝점 하나가 카메라 뒤에 있어도 앞에 남은 구간은 그린다. 나눗셈은 clipping 뒤에만
// 수행해 near plane 부근의 과도한 화면 좌표를 막고 실패하면 출력 좌표를 보존한다.
// 호출 위치 · CHitAreaWire::Draw 내부 람다 (viewportPosition에 pViewport->Pos 전달)
static bool Project_ClippedSegment(
	const float4_t& from,
	const float4_t& to,
	const ImVec2& viewportPosition,
	const ImVec2& viewportSize,
	ImVec2& outFrom,
	ImVec2& outTo)
{
	const auto finite = [](const float4_t& point)
	{
		return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z) && std::isfinite(point.w);
	};

	// 판단 1. viewportPosition.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!finite(from) || !finite(to) || !std::isfinite(viewportPosition.x) || !std::isfinite(viewportPosition.y) ||
		!std::isfinite(viewportSize.x) || !std::isfinite(viewportSize.y) || viewportSize.x <= 0.f ||
		viewportSize.y <= 0.f)
	{
		return false;
	}

	constexpr double minimumW = 1e-6;
	const double fromPlanes[] = {
		double(from.w) - minimumW,
		double(from.x) + from.w,
		double(from.w) - from.x,
		double(from.y) + from.w,
		double(from.w) - from.y,
		double(from.z),
		double(from.w) - from.z};
	const double toPlanes[] = {
		double(to.w) - minimumW,
		double(to.x) + to.w,
		double(to.w) - to.x,
		double(to.y) + to.w,
		double(to.w) - to.y,
		double(to.z),
		double(to.w) - to.z};
	double begin = 0.0, end = 1.0;

	for (int32_t plane = 0; plane < 7; ++plane)
	{
		const double a = fromPlanes[plane], b = toPlanes[plane];

		if (a < 0.0 && b < 0.0)
		{
			return false;
		}

		if (a < 0.0)
		{
			begin = (std::max)(begin, a / (a - b));
		}
		else if (b < 0.0)
		{
			end = (std::min)(end, a / (a - b));
		}

		if (begin > end)
		{
			return false;
		}
	}

	const auto project = [&](const double t)
	{
		const double w = (1.0 - t) * from.w + t * to.w;
		const double x = ((1.0 - t) * from.x + t * to.x) / w;
		const double y = ((1.0 - t) * from.y + t * to.y) / w;

		return ImVec2(
			float(viewportPosition.x + (std::clamp(x, -1.0, 1.0) * 0.5 + 0.5) * viewportSize.x),
			float(viewportPosition.y + (0.5 - std::clamp(y, -1.0, 1.0) * 0.5) * viewportSize.y));
	};
	const ImVec2 projectedFrom = project(begin), projectedTo = project(end);

	if (!std::isfinite(projectedFrom.x) || !std::isfinite(projectedFrom.y) || !std::isfinite(projectedTo.x) ||
		!std::isfinite(projectedTo.y))
	{
		return false;
	}

	outFrom = projectedFrom;
	outTo = projectedTo;

	return true;
}

NS_BEGIN(Client)
void CHitAreaWire::Draw(const float4x4_t& Root, const HIT_AREA_SHAPE& Shape, uint32_t iColorRgba)
{
	if (Shape.iAreaType <= 0)
	{
		return;
	}

	const ImU32 iColor = iColorRgba;

	auto& GameInstance = CGameInstance::Get();

	const matrix_t View = XMLoadFloat4x4(GameInstance.Get_Transform(D3DTS::VIEW));
	const matrix_t Proj = XMLoadFloat4x4(GameInstance.Get_Transform(D3DTS::PROJ));
	ImGuiViewport* pViewport = ImGui::GetMainViewport();
	ImDrawList* pDrawList = ImGui::GetBackgroundDrawList(pViewport);

	const matrix_t WorldRoot = XMLoadFloat4x4(&Root);
	const vector_t vPosition = WorldRoot.r[3];

	// 평면 도형은 루트의 수평 전방·우측을 사용하고 지면 위 Y 0.03에 그린다.
	const vector_t vLook = XMVector3Normalize(XMVectorSetY(WorldRoot.r[2], 0.f));
	const vector_t vRight = XMVector3Normalize(XMVector3Cross(XMVectorSet(0.f, 1.f, 0.f, 0.f), vLook));
	const f32_t fGroundY = XMVectorGetY(vPosition) + 0.03f;

	const matrix_t ViewProjection = View * Proj;

	// 점별 거절 대신 선분의 보이는 구간을 남긴 뒤 기존 ImGui overlay에 제출한다.
	auto Draw_Segment = [&](fvector_t vFrom, fvector_t vTo)
	{
		float4_t clipFrom{}, clipTo{};

		XMStoreFloat4(&clipFrom, XMVector4Transform(XMVectorSetW(vFrom, 1.f), ViewProjection));
		XMStoreFloat4(&clipTo, XMVector4Transform(XMVectorSetW(vTo, 1.f), ViewProjection));
		ImVec2 vA{}, vB{};

		if (Project_ClippedSegment(clipFrom, clipTo, pViewport->Pos, pViewport->Size, vA, vB))
		{
			pDrawList->AddLine(vA, vB, iColor, 2.f);
		}
	};
	auto At = [&](f32_t fCenterForward, f32_t fRadius, f32_t fDegrees)
	{
		const f32_t fRadians = XMConvertToRadians(fDegrees);

		return XMVectorSetY(
			vPosition + vLook * (fCenterForward + fRadius * cosf(fRadians)) + vRight * (fRadius * sinf(fRadians)),
			fGroundY);
	};
	auto Draw_Arc = [&](f32_t fCenterForward, f32_t fRadius, f32_t fFromDeg, f32_t fToDeg)
	{
		for (int32_t s = 0; s < ARC_SEGMENTS; ++s)
		{
			const f32_t fA = fFromDeg + (fToDeg - fFromDeg) * s / ARC_SEGMENTS;
			const f32_t fB = fFromDeg + (fToDeg - fFromDeg) * (s + 1) / ARC_SEGMENTS;

			Draw_Segment(At(fCenterForward, fRadius, fA), At(fCenterForward, fRadius, fB));
		}
	};

	// 타원 부채꼴은 명시 X/Z 반지름과 sweep을 사용한다. 반전은 반대쪽 360-sweep 영역이다.
	if (Shape.iAreaType == 3 && Shape.fSectorRadiusXM > 0.f && Shape.fSectorRadiusZM > 0.f)
	{
		const f32_t safeSweep = Shape.fSectorAngleDegrees;
		const f32_t sweep = Shape.bReverseSector ? 360.f - safeSweep : safeSweep;

		if (!(sweep > 0.f && sweep <= 360.f))
		{
			return;
		}

		const f32_t centerAngle = Shape.bReverseSector ? 180.f : 0.f;
		const auto point = [&](f32_t angle)
		{
			const f32_t radians = XMConvertToRadians(angle);

			return XMVectorSetY(
				vPosition + vLook * (Shape.fSectorRadiusZM * cosf(radians)) +
					vRight * (Shape.fSectorRadiusXM * sinf(radians)),
				fGroundY);
		};

		for (int32_t s = 0; s < ARC_SEGMENTS; ++s)
		{
			Draw_Segment(
				point(centerAngle - sweep * .5f + sweep * s / ARC_SEGMENTS),
				point(centerAngle - sweep * .5f + sweep * (s + 1) / ARC_SEGMENTS));
		}

		if (sweep < 360.f)
		{
			Draw_Segment(XMVectorSetY(vPosition, fGroundY), point(centerAngle - sweep * .5f));
			Draw_Segment(XMVectorSetY(vPosition, fGroundY), point(centerAngle + sweep * .5f));
		}

		return;
	}

	const f32_t fOffset = Shape.iAreaOffsetX * UNITS_TO_METERS;
	const f32_t fRange = Shape.iAreaRange * UNITS_TO_METERS;

	// 종류 1은 원/고리, 2는 전방 BOX, 3은 부채꼴이다. BOX의 AreaAngle은 cm 폭이다.
	switch (Shape.iAreaType)
	{
	case 4:
	{
		if (!(Shape.fCylinderHalfHeightM > 0.f) || !(fRange > 0.f))
		{
			break;
		}

		// 원기둥은 월드 Y축을 따라 위·아래 원과 세로선을 그려 유한 높이를 표시한다.
		const auto point = [&](float degrees, float height)
		{
			return XMVectorSetY(At(fOffset, fRange, degrees), XMVectorGetY(vPosition) + height);
		};

		for (int32_t segment = 0; segment < ARC_SEGMENTS; ++segment)
		{
			const float a = 360.f * segment / ARC_SEGMENTS, b = 360.f * (segment + 1) / ARC_SEGMENTS;

			Draw_Segment(point(a, -Shape.fCylinderHalfHeightM), point(b, -Shape.fCylinderHalfHeightM));
			Draw_Segment(point(a, Shape.fCylinderHalfHeightM), point(b, Shape.fCylinderHalfHeightM));

			if (segment % 6 == 0)
			{
				Draw_Segment(point(a, -Shape.fCylinderHalfHeightM), point(a, Shape.fCylinderHalfHeightM));
			}
		}

		break;
	}
	case 2:
	{
		const f32_t fHalfWidth = Shape.iAreaAngle * UNITS_TO_METERS * 0.5f;

		if (std::isfinite(Shape.fBoxHalfHeightM) && Shape.fBoxHalfHeightM > 0.f)
		{
			// 크기는 Shape에 있으므로 루트 축을 정규화해 회전만 사용한다.
			vector_t axes[3];

			for (int32_t axis = 0; axis < 3; ++axis)
			{
				const f32_t lengthSquared = XMVectorGetX(XMVector3LengthSq(WorldRoot.r[axis]));

				if (!std::isfinite(lengthSquared) || lengthSquared < 1e-12f)
				{
					return;
				}

				axes[axis] = XMVectorSetW(XMVector3Normalize(WorldRoot.r[axis]), 0.f);
			}

			const vector_t center = vPosition + axes[2] * (fOffset + fRange * 0.5f);
			vector_t corners[8];

			for (int32_t corner = 0; corner < 8; ++corner)
			{
				corners[corner] = center + axes[0] * ((corner & 1) ? fHalfWidth : -fHalfWidth) +
								  axes[1] * ((corner & 2) ? Shape.fBoxHalfHeightM : -Shape.fBoxHalfHeightM) +
								  axes[2] * ((corner & 4) ? fRange * 0.5f : -fRange * 0.5f);
			}

			constexpr int32_t edges[12][2] =
				{{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};

			// 판단 1. edges에는 개별 적용 대상이 들어 있다. Draw_Segment 호출은 그 목록에서 꺼낸 항목마다 수행한다.
			for (const auto& edge : edges)
			{
				Draw_Segment(corners[edge[0]], corners[edge[1]]);
			}

			break;
		}

		const vector_t vNearL = XMVectorSetY(vPosition + vLook * fOffset - vRight * fHalfWidth, fGroundY);
		const vector_t vNearR = XMVectorSetY(vPosition + vLook * fOffset + vRight * fHalfWidth, fGroundY);
		const vector_t vFarL = XMVectorSetY(vPosition + vLook * (fOffset + fRange) - vRight * fHalfWidth, fGroundY);
		const vector_t vFarR = XMVectorSetY(vPosition + vLook * (fOffset + fRange) + vRight * fHalfWidth, fGroundY);

		Draw_Segment(vNearL, vNearR);
		Draw_Segment(vNearR, vFarR);
		Draw_Segment(vFarR, vFarL);
		Draw_Segment(vFarL, vNearL);
		break;
	}
	// 원·고리·부채꼴은 바깥 원호와 선택적 안쪽 원호를 그리고 필요한 경우 양 끝을 연결한다.
	case 1:
	case 3:
	{
		const bool_t bFullSweep = 1 == Shape.iAreaType || Shape.iAreaAngle <= 0 || Shape.iAreaAngle >= 360;
		const f32_t fHalfSweep = bFullSweep ? 180.f : Shape.iAreaAngle * 0.5f;
		const f32_t fInner = Shape.iAreaInner * UNITS_TO_METERS;

		Draw_Arc(fOffset, fRange, -fHalfSweep, fHalfSweep);

		if (fInner > 0.f)
		{
			Draw_Arc(fOffset, fInner, -fHalfSweep, fHalfSweep);
		}

		if (!bFullSweep)
		{
			Draw_Segment(At(fOffset, fInner, -fHalfSweep), At(fOffset, fRange, -fHalfSweep));
			Draw_Segment(At(fOffset, fInner, fHalfSweep), At(fOffset, fRange, fHalfSweep));
		}

		break;
	}
	default:
		break;
	}
}
NS_END
