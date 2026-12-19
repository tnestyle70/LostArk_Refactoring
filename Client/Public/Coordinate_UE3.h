#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// UE3 원본을 읽는 쪽에서만 좌표계를 바꾼다. 이미 Client 단위로 저장한 Detail에는 적용하지 않는다.
class CCoordinate_UE3 final
{
private:
	CCoordinate_UE3() = delete;

public:
	static float3_t Convert_Position(const float3_t& vPositionCm);
	static float3_t Convert_Direction(const float3_t& vDirection);
	static float3_t Convert_AxisScale(const float3_t& vScale);
	static matrix_t Convert_Rotation(const float3_t& vEulerDegrees);

	// 트랙의 부모와 자식은 UE3 공간에서 먼저 합성한다. 최종 행렬만 미터 단위로 바꾼다.
	static matrix_t Build_SourceTransform(
		const float3_t& vPositionCm, const float3_t& vEulerDegrees, const float3_t& vScale);
	static matrix_t Convert_Transform(fmatrix_t Source, const float3_t& vOriginCm);

private:
	static matrix_t Build_SourceRotation(const float3_t& vEulerDegrees);
	static matrix_t Convert_Basis(fmatrix_t Source);

};

NS_END
