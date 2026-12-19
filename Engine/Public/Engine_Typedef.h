#ifndef Engine_Typedef_h__
#define Engine_Typedef_h__

#include "Engine_StdDefines.h"
// 메모리 저장 형식과 SIMD 연산/인자 전달 형식의 DirectXMath 원본 타입을 사용한다.
#include <DirectXMath.h>

NS_BEGIN(Engine)

using bool_t = bool;

// char_t와 tchar_t는 각각 char/wchar_t로 고정된다. 빌드 매크로에 따라 자동 전환하는 TCHAR와 구분한다.
using char_t = char;
using tchar_t = wchar_t;
using wstring_t = wstring;

//4byte float
using f32_t = float;
//8byte double(f64로 쓰는 이유는 double도 소수점을 표현할 수 있기 때문이다.)
using f64_t = double;

/* 저장용 */
// 객체 멤버·파일에서 읽은 값 등 메모리에 보관할 수학 값이다. SIMD 계산 전후에는 XMLoad/XMStore로 변환한다.
using float2_t = DirectX::XMFLOAT2;
using float3_t = DirectX::XMFLOAT3;
using float4_t = DirectX::XMFLOAT4;
using float4x4_t = DirectX::XMFLOAT4X4;

/* 연산용 */
// SIMD 계산 값과 함수 인자 전달용 별칭이다. F/G/H/C 접두 형식은 DirectXMath의 플랫폼별 호출 규약을 그대로 따른다.
//이 F G H C vector의 의미가 정확하게 어떻게 되는 거지? 왜 vector 앞에 그렇게 붙은 걸까?
using vector_t = DirectX::XMVECTOR;
using fvector_t = DirectX::FXMVECTOR;
using gvector_t = DirectX::GXMVECTOR;
using hvector_t = DirectX::HXMVECTOR;
using cvector_t = DirectX::CXMVECTOR;

// 행렬 계산 값과 첫 행렬 인자 형식이다. float4x4_t의 저장 레이아웃과 역할을 구분한다.
using matrix_t = DirectX::XMMATRIX;
using fmatrix_t = DirectX::FXMMATRIX;

NS_END

#endif // Engine_Typedef_h__
