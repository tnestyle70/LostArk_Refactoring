// CPU가 골라 둔 인스턴스 묶음에 공통 LOD 하나를 선택하고 indirect Draw 인자를 UAV에 기록한다.
// 전체 묶음의 경계를 기준으로 선택하므로 메시별 Draw 수와 원래 인스턴스 순서를 유지한다.
cbuffer MeshLodSelection : register(b0)
{
    uint4 g_Ranges[3]; // 인덱스 수, 시작 인덱스, 미사용, 미사용
    float4 g_ErrorsAndScale;
    float4 g_ViewBounds;
    float4 g_ProjectionNearError;
    uint4 g_InstanceAndRangeCount;
};

RWByteAddressBuffer g_DrawArguments : register(u0);

// SelectMeshLod는 1스레드 컴퓨트 진입점이다. 인스턴스 묶음의 시야 경계와 허용 오차로 LOD를 고른 뒤 g_DrawArguments에 간접 그리기 인자를 쓴다.
[numthreads(1, 1, 1)]
void SelectMeshLod(uint3 threadId : SV_DispatchThreadID)
{
    uint selected = 0u;
    float nearestZ = g_ViewBounds.z - g_ViewBounds.w;
    float2 largestXY = abs(g_ViewBounds.xy) + g_ViewBounds.w;
    if (nearestZ > g_ProjectionNearError.z)
    {
        [unroll]
        for (uint level = 1u; level < 3u; ++level)
        {
            float error = g_ErrorsAndScale[level] * g_ErrorsAndScale.w;
            float safeZ = nearestZ - error;
            if (level < g_InstanceAndRangeCount.y && safeZ > g_ProjectionNearError.z)
            {
                // 원근 투영 중심축을 벗어날 때의 확대를 포함해 dx와 dz의 상한을
                // 각각 구한다. 가까이 있거나 교차하는 배치는 항상 LOD0으로 유지한다.
                float2 pixelError = g_ProjectionNearError.xy * error *
                    (1.f + largestXY / nearestZ) / safeZ;
                if (all(isfinite(pixelError)) &&
                    max(pixelError.x, pixelError.y) <= g_ProjectionNearError.w * .9f)
                    selected = level;
            }
        }
    }
    g_DrawArguments.Store(0u, g_Ranges[selected].x);
    g_DrawArguments.Store(4u, g_InstanceAndRangeCount.x);
    g_DrawArguments.Store(8u, g_Ranges[selected].y);
    g_DrawArguments.Store(12u, 0u);
    g_DrawArguments.Store(16u, 0u);
}
