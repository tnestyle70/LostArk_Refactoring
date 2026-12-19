// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_RGB_NOISE.hlsli의 PS_MAIN_RGB_NOISE
float Presentation_Hash(float2 vPosition, uint iSeed)
{
    float fSeed = (float)(iSeed & 0x00ffffffu);
    return frac(sin(dot(vPosition + fSeed,
        float2(12.9898f, 78.233f))) * 43758.5453f);
}
