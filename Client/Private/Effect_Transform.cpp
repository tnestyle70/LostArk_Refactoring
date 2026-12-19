#include "Effect_Transform.h"
#include "Coordinate_UE3.h"
#include "EffectAttachmentData.h"
#include "Effect_Distribution.h"

NS_BEGIN(Client)

matrix_t CEffect_Transform::Evaluate_Track(const EFFECT_SOURCE_TRANSFORM_TRACK& Track, f32_t fSampleTimeSeconds)
{
	const f32_t fTimeSeconds = fSampleTimeSeconds + Track.fSourceTimeOriginSeconds;
	matrix_t World = XMMatrixIdentity();

	// 판단 1. 부모 기준 노드만 앞의 자세를 이어받는다. 월드와 초기 자세 기준 노드는 새 기준을 세운다.
	for (const auto& Node : Track.Nodes)
	{
		const matrix_t Current = Evaluate_Node(Node, fTimeSeconds);
		World = Node.eFrame == EFFECT_SOURCE_TRANSFORM_FRAME::PARENT ? Current * World : Current;
	}

	return CCoordinate_UE3::Convert_Transform(World, Track.vPreviewOriginUE3Cm);
}

matrix_t CEffect_Transform::Evaluate_Node(const EFFECT_SOURCE_TRANSFORM_NODE& Node, f32_t fTimeSeconds)
{
	const bool_t bRelative = Node.eFrame == EFFECT_SOURCE_TRANSFORM_FRAME::RELATIVE_TO_INITIAL;
	float3_t vPosition = bRelative ? float3_t{} : Node.vInitialPositionUE3Cm;

	if (!Node.Position.Keys.empty())
	{
		const auto Value = CEffectDistribution::Evaluate(Node.Position, fTimeSeconds, 0.f);
		vPosition = {Value.x, Value.y, Value.z};
	}

	// 판단 1. 쿼터니언 모드에서는 양 끝 키를 직접 보간하므로 Euler 곡선을 추가로 계산하지 않는다.
	matrix_t Current;

	if (Node.bUseQuaternionInterpolation && !Node.Euler.Keys.empty())
	{
		const float3_t& vScale = Node.vScaleUE3;
		Current = XMMatrixScaling(vScale.x, vScale.y, vScale.z) * Evaluate_Quaternion(Node.Euler, fTimeSeconds);
		Current.r[3] = XMVectorSet(vPosition.x, vPosition.y, vPosition.z, 1.f);
	}
	else
	{
		float3_t vEuler = bRelative ? float3_t{} : Node.vInitialEulerDegrees;

		if (!Node.Euler.Keys.empty())
		{
			const auto Value = CEffectDistribution::Evaluate(Node.Euler, fTimeSeconds, 0.f);
			vEuler = {Value.x, Value.y, Value.z};
		}

		Current = CCoordinate_UE3::Build_SourceTransform(vPosition, vEuler, Node.vScaleUE3);
	}

	// 판단 2. 상대 트랙의 키는 초기 자세에 대한 변화량이다. 초기 변환에는 배율을 두 번 적용하지 않는다.
	if (bRelative)
	{
		Current = Current * CCoordinate_UE3::Build_SourceTransform(
								Node.vInitialPositionUE3Cm,
								Node.vInitialEulerDegrees,
								{1.f, 1.f, 1.f});
	}

	return Current;
}

matrix_t CEffect_Transform::Evaluate_Quaternion(const EFFECT_DISTRIBUTION_DESC& Euler, f32_t fTimeSeconds)
{
	const auto& Keys = Euler.Keys;

	if (fTimeSeconds <= Keys.front().fTime)
	{
		return XMMatrixRotationQuaternion(Get_Quaternion(Keys.front()));
	}

	if (fTimeSeconds >= Keys.back().fTime)
	{
		return XMMatrixRotationQuaternion(Get_Quaternion(Keys.back()));
	}

	// 원본 Matinee의 쿼터니언 보간은 키 사이의 시간 비율로 최단 회전 경로를 따라간다.
	const auto Next = ranges::upper_bound(Keys, fTimeSeconds, {}, &EFFECT_DISTRIBUTION_KEY_DESC::fTime);
	const auto& Previous = *(Next - 1);
	const f32_t fRatio = (fTimeSeconds - Previous.fTime) / (Next->fTime - Previous.fTime);

	return XMMatrixRotationQuaternion(XMQuaternionSlerp(Get_Quaternion(Previous), Get_Quaternion(*Next), fRatio));
}

vector_t CEffect_Transform::Get_Quaternion(const EFFECT_DISTRIBUTION_KEY_DESC& Key)
{
	const float3_t vEuler = {Key.vMinimum.x, Key.vMinimum.y, Key.vMinimum.z};

	return XMQuaternionRotationMatrix(CCoordinate_UE3::Build_SourceTransform({}, vEuler, {1.f, 1.f, 1.f}));
}

NS_END
