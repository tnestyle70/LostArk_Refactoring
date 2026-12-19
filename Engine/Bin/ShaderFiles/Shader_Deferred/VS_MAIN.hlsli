// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Interface.hlsli의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
VS_OUT VS_MAIN(VS_IN In)
{
    VS_OUT Out;


    matrix      matWV, matWVP;

    matWV = mul(g_WorldMatrix, g_ViewMatrix);
    matWVP = mul(matWV, g_ProjMatrix);

    Out.vPosition = mul(vector(In.vPosition, 1.f), matWVP);
    Out.vTexcoord = In.vTexcoord;

    return Out;
}
