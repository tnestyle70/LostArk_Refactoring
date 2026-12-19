// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Evaluate_Material.hlsli의 Evaluate_Material
float Encode_SkinnedGroundWarningReceiver(float payload)
{
    return asfloat(asuint(payload) | 256u);
}
