// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_LIGHT_INSTANCE_SPOT.hlsli의 PS_LIGHT_INSTANCE_SPOT
PS_IN LightPixelInput(LIGHT_PS_IN input)
{
    PS_IN result;
    result.vPosition = input.vPosition;
    result.vTexcoord = input.vTexcoord;
    return result;
}
