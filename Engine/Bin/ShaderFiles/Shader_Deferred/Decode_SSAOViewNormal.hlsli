// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Evaluate_SSAORaw.hlsli의 Evaluate_SSAORaw
float3 Decode_SSAOViewNormal(float2 vTexcoord)
{
    float3 vWorldNormal = Decode_SSAONormal(vTexcoord);
    return normalize(mul(
        float4(vWorldNormal, 0.f), g_CameraViewMatrix).xyz);
}
