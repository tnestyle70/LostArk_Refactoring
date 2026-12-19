#include "Coordinate_UE3.h"

NS_BEGIN(Client)

float3_t CCoordinate_UE3::Convert_Position(const float3_t& vPositionCm)
{
	const float3_t vPosition = Convert_Direction(vPositionCm);

	return {vPosition.x * 0.01f, vPosition.y * 0.01f, vPosition.z * 0.01f};
}

// UE3의 위쪽 Z를 Client의 Y로 옮긴다. 방향 벡터의 길이는 유지한다.
float3_t CCoordinate_UE3::Convert_Direction(const float3_t& vDirection)
{
	return {vDirection.x, vDirection.z, -vDirection.y};
}

// 배율은 각 축의 길이에 곱하므로 방향 변환의 부호를 붙이면 모델이 뒤집힌다.
float3_t CCoordinate_UE3::Convert_AxisScale(const float3_t& vScale)
{
	return {vScale.x, vScale.z, vScale.y};
}

// 원본 메시의 초기 자세를 저작 데이터에 굽거나 매 프레임 평가할 때 같은 회전을 사용한다.
matrix_t CCoordinate_UE3::Convert_Rotation(const float3_t& vEulerDegrees)
{
	return Convert_Basis(Build_SourceRotation(vEulerDegrees));
}

matrix_t CCoordinate_UE3::Build_SourceTransform(
	const float3_t& vPositionCm, const float3_t& vEulerDegrees, const float3_t& vScale)
{
	matrix_t Source = Build_SourceRotation(vEulerDegrees);
	Source.r[3] = XMVectorSet(vPositionCm.x, vPositionCm.y, vPositionCm.z, 1.f);

	return XMMatrixScaling(vScale.x, vScale.y, vScale.z) * Source;
}

matrix_t CCoordinate_UE3::Convert_Transform(fmatrix_t Source, const float3_t& vOriginCm)
{
	// 원점도 UE3 센티미터다. 이동 행에서만 원점을 빼고 단위를 바꿔 축 배율을 보존한다.
	float4x4_t World{};

	XMStoreFloat4x4(&World, Source);
	World._41 = (World._41 - vOriginCm.x) * 0.01f;
	World._42 = (World._42 - vOriginCm.y) * 0.01f;
	World._43 = (World._43 - vOriginCm.z) * 0.01f;

	return Convert_Basis(XMLoadFloat4x4(&World));
}

// UE3의 Roll(X), Pitch(Y), Yaw(Z)는 원본 축에서 합성해야 회전 순서가 유지된다.
matrix_t CCoordinate_UE3::Build_SourceRotation(const float3_t& vEulerDegrees)
{
	const f32_t fRoll = XMConvertToRadians(vEulerDegrees.x);
	const f32_t fPitch = XMConvertToRadians(vEulerDegrees.y);
	const f32_t fYaw = XMConvertToRadians(vEulerDegrees.z);
	const f32_t SP = sin(fPitch);
	const f32_t CP = cos(fPitch);
	const f32_t SY = sin(fYaw);
	const f32_t CY = cos(fYaw);
	const f32_t SR = sin(fRoll);
	const f32_t CR = cos(fRoll);

	return XMMatrixSet(
		CP * CY,
		CP * SY,
		SP,
		0.f,
		SR * SP * CY - CR * SY,
		SR * SP * SY + CR * CY,
		-SR * CP,
		0.f,
		-CR * SP * CY - SR * SY,
		-CR * SP * SY + SR * CY,
		CR * CP,
		0.f,
		0.f,
		0.f,
		0.f,
		1.f);
}

matrix_t CCoordinate_UE3::Convert_Basis(fmatrix_t Source)
{
	// 행 벡터의 입력을 UE3 축으로 되돌리고, 원본 변환을 거친 출력을 Client 축으로 옮긴다.
	const matrix_t Basis = XMMatrixSet(1.f, 0.f, 0.f, 0.f, 0.f, 0.f, -1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f);

	return XMMatrixTranspose(Basis) * Source * Basis;
}

NS_END
