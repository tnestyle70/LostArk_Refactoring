// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Interface.hlsli의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
LIGHT_PS_IN VS_LIGHT_INSTANCE(LIGHT_VS_IN input)
{
    VS_IN vertex;
    vertex.vPosition = input.vPosition;
    vertex.vTexcoord = input.vTexcoord;
    const VS_OUT transformed = VS_MAIN(vertex);
    LIGHT_PS_IN output;
    output.vPosition = transformed.vPosition;
    output.vTexcoord = transformed.vTexcoord;
    output.lightIndex = g_LightInstanceOffset + input.instanceId;
    output.clipDistance = 1.f;
    float4 bounds;
    if (SourceLocalLightClipBounds(g_LightInstances[output.lightIndex], bounds))
    {
        output.clipDistance = float4(output.vPosition.x - bounds.x * output.vPosition.w,
            bounds.z * output.vPosition.w - output.vPosition.x,
            output.vPosition.y - bounds.y * output.vPosition.w,
            bounds.w * output.vPosition.w - output.vPosition.y);
    }
    return output;
}
