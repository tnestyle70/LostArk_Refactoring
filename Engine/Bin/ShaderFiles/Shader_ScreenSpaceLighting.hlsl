// 현재 화면의 깊이·법선·색으로 MapPBR의 간접광과 반사를 계산해 scene/bloom 출력에 더한다.
// 이전 프레임이나 화면 밖 지형을 추적하지 않으므로 현재 화면에 있는 표면만 반영한다.
#include "Engine_Shader_Defines.hlsli"

float4x4 g_WorldMatrix, g_ViewMatrix, g_ProjMatrix;
float4x4 g_CameraViewMatrix, g_CameraProjMatrix, g_CameraProjMatrixInverse;
Texture2D g_DepthTexture, g_NormalTexture, g_MaterialSpecularTexture, g_DiffuseTexture;
Texture2D g_RadianceTexture, g_SceneHDRTexture, g_SceneBloomTexture;
Texture2D g_SSGIHalfTexture;
float2 g_vInverseSceneSize;
uint g_iSSGIRayCount = 8u;
float g_fSSGIRadius = 4.f, g_fSSGIStrength = .25f;
uint g_iSSRStepCount = 32u;
float g_fSSRMaxDistance = 20.f, g_fSSRThickness = .2f, g_fSSRStrength = .5f;
uint g_iSSRRefinementEnabled = 0u, g_iSSRRoughnessFilterEnabled = 0u;
uint g_iBloomEnabled = 0u;
float g_fBloomThreshold = 1.f, g_fBloomSoftKnee = .5f, g_fBloomIntensity = 1.f;

// Shader_ScreenSpaceLighting.hlsl의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN { float3 position : POSITION; float2 uv : TEXCOORD0; };
// Shader_ScreenSpaceLighting.hlsl의 PS_SSR에서 입력으로 받는다.
// Shader_ScreenSpaceLighting.hlsl의 VS_MAIN에서 결과로 반환한다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_IN { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
// Shader_ScreenSpaceLighting.hlsl의 PS_SSR에서 결과로 반환한다.
// Shader_ScreenSpaceLighting.hlsl의 AddContribution에서 입력으로 받는다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET0, SV_TARGET2 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_OUT { float4 scene : SV_TARGET0; float4 bloom : SV_TARGET2; };
// Shader_ScreenSpaceLighting.hlsl의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
// 입력의 input.position, input.uv 필드를 읽어 계산한다.
PS_IN VS_MAIN(VS_IN input)
{
    PS_IN output;
    output.position = mul(float4(input.position, 1.f), mul(mul(g_WorldMatrix, g_ViewMatrix), g_ProjMatrix));
    output.uv = input.uv;
    return output;
}

// 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 LoadBase
float4 FiniteBase(float4 value)
{
    // 알파를 포함한 유한한 입력 성분은 비트 그대로 보존한다. 유효하지
    // 않은 성분만 교체해 이후 FP16 후처리로 퍼지지 않게 한다.
    return float4(isfinite(value.x) ? value.x : 0.f, isfinite(value.y) ? value.y : 0.f,
        isfinite(value.z) ? value.z : 0.f, isfinite(value.w) ? value.w : 1.f);
}
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 PS_SSR
// 이 단계는 g_SceneHDRTexture, g_SceneBloomTexture 텍스처에서 값을 읽는다.
PS_OUT LoadBase(PS_IN input)
{
    PS_OUT output;
    int3 pixel = int3(int2(input.position.xy), 0);
    output.scene = FiniteBase(g_SceneHDRTexture.Load(pixel));
    output.bloom = FiniteBase(g_SceneBloomTexture.Load(pixel));
    return output;
}
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 Receiver
bool ValidUv(float2 uv)
{
    return all(isfinite(uv)) && all(isfinite(g_vInverseSceneSize)) &&
        all(g_vInverseSceneSize > 0.f) && all(g_vInverseSceneSize <= 1.f) &&
        all(uv >= .5f * g_vInverseSceneSize) && all(uv <= 1.f - .5f * g_vInverseSceneSize);
}
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 PS_SSR
int3 PixelAt(float2 uv) { return int3(int2(uv / g_vInverseSceneSize), 0); }
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 Receiver
// 호출자에게 position 출력 매개변수로 계산값을 전달한다.
bool ViewPosition(float2 uv, float4 depth, out float3 position)
{
    position = 0.f;
    // 깊이 버퍼의 채널 계약은 x에 NDC 깊이, y에 뷰 공간 Z / 1000, w에 수신 표면 종류를 저장한다.
    if (!all(isfinite(depth)) || depth.x < 0.f || depth.x >= .99999f || depth.y <= .000001f || depth.y >= .99999f) return false;
    float4 view = mul(float4(uv * float2(2.f, -2.f) + float2(-1.f, 1.f), depth.x, 1.f), g_CameraProjMatrixInverse);
    if (!all(isfinite(view)) || abs(view.w) < .000001f) return false;
    position = view.xyz / view.w;
    if (!all(isfinite(position)) || position.z <= .001f) return false;
    // 행렬 역변환의 반올림 오차가 광선 추적 거리까지 바꾸지 않도록
    // 복원한 위치를 저장된 뷰 깊이 채널에 다시 맞춘다.
    position *= depth.y * 1000.f / position.z;
    return all(isfinite(position));
}
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 Receiver
// 호출자에게 normal 출력 매개변수로 계산값을 전달한다.
bool ViewNormal(float4 encoded, out float3 normal)
{
    normal = 0.f;
    if (!all(isfinite(encoded))) return false;
    float3 world = encoded.xyz * 2.f - 1.f;
    normal = mul(float4(world, 0.f), g_CameraViewMatrix).xyz;
    float lengthSquared = dot(normal, normal);
    if (!isfinite(lengthSquared) || lengthSquared < .000001f) return false;
    normal *= rsqrt(lengthSquared);
    return all(isfinite(normal));
}
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 PS_SSR
// 이 단계는 g_DepthTexture, g_NormalTexture, g_MaterialSpecularTexture 텍스처에서 값을 읽는다. 호출자에게 position, normal, material 출력 매개변수로 계산값을 전달한다.
bool Receiver(PS_IN input, out float3 position, out float3 normal, out float4 material, out float4 encoded)
{
    position = normal = 0.f; material = encoded = 0.f;
    if (!ValidUv(input.uv)) return false;
    int3 pixel = int3(int2(input.position.xy), 0);
    float4 depth = g_DepthTexture.Load(pixel);
    if (depth.w != 3.f || !ViewPosition(input.uv, depth, position)) return false;
    encoded = g_NormalTexture.Load(pixel); material = g_MaterialSpecularTexture.Load(pixel);
    return all(isfinite(material)) && ViewNormal(encoded, normal);
}
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 TraceScreen
// 호출자에게 uv 출력 매개변수로 계산값을 전달한다.
bool ProjectView(float3 position, out float2 uv)
{
    uv = 0.f;
    if (!all(isfinite(position)) || position.z <= .001f) return false;
    float4 clip = mul(float4(position, 1.f), g_CameraProjMatrix);
    if (!all(isfinite(clip)) || clip.w <= .000001f) return false;
    float3 ndc = clip.xyz / clip.w;
    if (!all(isfinite(ndc)) || ndc.z < 0.f || ndc.z > 1.f) return false;
    uv = ndc.xy * float2(.5f, -.5f) + .5f;
    return ValidUv(uv);
}
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 PS_SSR
// 이 단계는 g_DepthTexture 텍스처에서 값을 읽는다. 호출자에게 hitUv, hitDistance 출력 매개변수로 계산값을 전달한다.
bool TraceScreen(float3 origin, float3 direction, float2 receiverUv, float maxDistance,
    float thickness, uint steps, out float2 hitUv, out float hitDistance)
{
    hitUv = 0.f; hitDistance = 0.f;
    [loop] for (uint step = 1u; step <= steps; ++step)
    {
        float distance = maxDistance * ((float)step / (float)steps);
        float3 ray = origin + direction * distance;
        float2 uv;
        if (!ProjectView(ray, uv)) break;
        // 반사나 간접광을 모을 때 출발 깊이 픽셀과 서브픽셀 수준의 노이즈는 건너뛴다.
        float2 pixelOffset = (uv - receiverUv) / g_vInverseSceneSize;
        if (dot(pixelOffset, pixelOffset) < 2.25f) continue;
        float4 depth = g_DepthTexture.Load(PixelAt(uv));
        float3 surface;
        if (!ViewPosition(uv, depth, surface)) continue;
        float separation = ray.z - surface.z;
        if (separation >= 0.f && separation <= thickness)
        {
            hitUv = uv; hitDistance = distance;
            return true;
        }
    }
    return false;
}
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 TraceScreenRefined
bool ContinuousTraceSurface(float3 position, float3 normal, float family,
    float3 referencePosition, float3 referenceNormal, float referenceFamily, float thickness)
{
    // 깊이가 불연속인 경계도 광선이 표면을 지난 것처럼 보일 수 있다. 두
    // 끝점의 평면 판정이 일치할 때만 성긴 표본 사이의 교차점을 복원한다.
    float tolerance = max(thickness * 2.f, .01f);
    return family == referenceFamily && dot(normal, referenceNormal) >= .9f &&
        abs(dot(position - referencePosition, referenceNormal)) <= tolerance &&
        abs(dot(position - referencePosition, normal)) <= tolerance;
}
// 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 PS_SSR
// 이 단계는 g_DepthTexture, g_NormalTexture 텍스처에서 값을 읽는다. 호출자에게 hitUv, hitDistance 출력 매개변수로 계산값을 전달한다.
bool TraceScreenRefined(float3 origin, float3 direction, float2 receiverUv, float maxDistance,
    float thickness, uint steps, out float2 hitUv, out float hitDistance)
{
    hitUv = 0.f; hitDistance = 0.f;
    bool previousValid = false;
    float previousDistance = 0.f, previousSeparation = 0.f, previousFamily = 0.f;
    float3 previousSurface = 0.f, previousNormal = 0.f;
    [loop] for (uint step = 1u; step <= steps; ++step)
    {
        float distance = maxDistance * ((float)step / (float)steps);
        float3 ray = origin + direction * distance;
        float2 uv;
        if (!ProjectView(ray, uv)) break;
        float2 pixelOffset = (uv - receiverUv) / g_vInverseSceneSize;
        if (dot(pixelOffset, pixelOffset) < 2.25f) { previousValid = false; continue; }
        float4 depth = g_DepthTexture.Load(PixelAt(uv));
        float3 surface;
        if (!ViewPosition(uv, depth, surface)) { previousValid = false; continue; }
        float separation = ray.z - surface.z;
        // 기존 판정이 이미 채택한 교차점은 보존한다. 세분 탐색은 큰
        // 거리 간격으로 표본을 취하면서 완전히 건너뛴 교차점만 추가한다.
        if (separation >= 0.f && separation <= thickness)
        {
            hitUv = uv; hitDistance = distance;
            return true;
        }
        float3 normal;
        bool normalValid = ViewNormal(g_NormalTexture.Load(PixelAt(uv)), normal);
        if (previousValid && normalValid && previousSeparation < 0.f && separation > thickness &&
            ContinuousTraceSurface(surface, normal, depth.w, previousSurface, previousNormal, previousFamily, thickness))
        {
            float lower = previousDistance, upper = distance;
            bool refinedHit = false;
            [loop] for (uint refine = 0u; refine < 6u; ++refine)
            {
                float middle = (lower + upper) * .5f;
                float3 middleRay = origin + direction * middle;
                float2 middleUv;
                if (!ProjectView(middleRay, middleUv)) break;
                float4 middleDepth = g_DepthTexture.Load(PixelAt(middleUv));
                float3 middleSurface, middleNormal;
                if (!ViewPosition(middleUv, middleDepth, middleSurface) ||
                    !ViewNormal(g_NormalTexture.Load(PixelAt(middleUv)), middleNormal) ||
                    !ContinuousTraceSurface(middleSurface, middleNormal, middleDepth.w,
                        surface, normal, depth.w, thickness) ||
                    !ContinuousTraceSurface(middleSurface, middleNormal, middleDepth.w,
                        previousSurface, previousNormal, previousFamily, thickness))
                    break;
                float middleSeparation = middleRay.z - middleSurface.z;
                if (middleSeparation >= 0.f && middleSeparation <= thickness)
                {
                    hitUv = middleUv; hitDistance = middle;
                    refinedHit = true;
                    break;
                }
                if (middleSeparation < 0.f) lower = middle; else upper = middle;
            }
            if (refinedHit) return true;
            // 거절한 탐색 구간을 교차점으로 처리하지 않는다. 기존
            // 표본 수 상한 안에서 남은 가시 광선을 계속 탐색한다.
        }
        previousDistance = distance; previousSeparation = separation;
        previousSurface = surface; previousNormal = normal;
        previousFamily = depth.w; previousValid = normalValid;
    }
    return false;
}
// 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 PS_SSR
// 이 단계는 g_DepthTexture, g_NormalTexture, g_RadianceTexture 텍스처에서 값을 읽는다.
float3 FilterSSRHitRadiance(float2 hitUv, float roughness, float thickness, float3 centerRadiance)
{
    if (roughness <= .0001f || !all(isfinite(centerRadiance))) return centerRadiance;
    int2 centerPixel = PixelAt(hitUv).xy;
    float2 centerUv = (float2(centerPixel) + .5f) * g_vInverseSceneSize;
    float4 centerDepth = g_DepthTexture.Load(int3(centerPixel, 0));
    float3 centerPosition, centerNormal;
    if (!ViewPosition(centerUv, centerDepth, centerPosition) ||
        !ViewNormal(g_NormalTexture.Load(int3(centerPixel, 0)), centerNormal)) return centerRadiance;
    // 제한된 공간 표본으로 거칠기에 따라 반사 디테일을 부드럽게
    // 한다. BRDF 컨볼루션과 저작한 IBL은 별도로 적용한다.
    float spread = saturate(roughness) * saturate(roughness);
    int radius = spread > .35f ? 2 : 1;
    float sigma = .35f + spread * 1.2f;
    float3 sum = clamp(centerRadiance, 0.f, 60000.f);
    float weightSum = 1.f;
    [loop] for (int y = -radius; y <= radius; ++y)
    [loop] for (int x = -radius; x <= radius; ++x)
    {
        if (x == 0 && y == 0) continue;
        int2 pixel = centerPixel + int2(x, y);
        float2 uv = (float2(pixel) + .5f) * g_vInverseSceneSize;
        if (!ValidUv(uv)) continue;
        float4 depth = g_DepthTexture.Load(int3(pixel, 0));
        float3 position, normal;
        if (!ViewPosition(uv, depth, position) || !ViewNormal(g_NormalTexture.Load(int3(pixel, 0)), normal) ||
            !ContinuousTraceSurface(position, normal, depth.w, centerPosition, centerNormal, centerDepth.w, thickness)) continue;
        float3 radiance = g_RadianceTexture.Load(int3(pixel, 0)).rgb;
        if (!all(isfinite(radiance))) continue;
        float weight = exp2(-float(x*x + y*y) / (2.f * sigma * sigma)) * pow(saturate(dot(normal, centerNormal)), 16.f);
        sum += clamp(radiance, 0.f, 60000.f) * weight;
        weightSum += weight;
    }
    return sum / weightSum;
}
// 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 AddContribution
float3 BrightPass(float3 color)
{
    color = clamp(color, 0.f, 60000.f);
    float brightness = max(color.x, max(color.y, color.z));
    float soft = clamp(brightness - g_fBloomThreshold + g_fBloomSoftKnee, 0.f, 2.f * g_fBloomSoftKnee);
    soft = soft * soft / (4.f * g_fBloomSoftKnee + .00001f);
    return color * (max(brightness - g_fBloomThreshold, soft) / max(brightness, .00001f));
}
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 PS_SSR
// 입력의 output.scene, output.bloom 필드를 읽어 계산한다.
PS_OUT AddContribution(PS_OUT output, float3 contribution)
{
    if (!all(isfinite(contribution)) || all(contribution <= 0.f)) return output;
    contribution = clamp(contribution, 0.f, 60000.f);
    float3 before = output.scene.rgb;
    output.scene.rgb = clamp(before + contribution, 0.f, 60000.f);
    if (g_iBloomEnabled != 0u && isfinite(g_fBloomThreshold) && isfinite(g_fBloomSoftKnee) &&
        isfinite(g_fBloomIntensity) && g_fBloomThreshold >= 0.f && g_fBloomThreshold <= 64.f &&
        g_fBloomSoftKnee >= 0.f && g_fBloomSoftKnee <= 64.f && g_fBloomIntensity > 0.f)
    {
        // 기존 블룸을 보존하고 이번 패스로 증가한 밝은 성분만 더한다. A/B
        // 비교와 연속 GI+SSR 실행에서 원래 밝기를 중복 추출하지 않도록 한다.
        float3 added = max(BrightPass(output.scene.rgb) - BrightPass(before), 0.f) * min(g_fBloomIntensity, 16.f);
        output.bloom.rgb = clamp(output.bloom.rgb + added, 0.f, 60000.f);
    }
    return output;
}
// Shader_ScreenSpaceLighting.hlsl의 SSGI 패스에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
// 이 단계는 g_DiffuseTexture, g_RadianceTexture 텍스처에서 값을 읽는다.
PS_OUT PS_SSGI(PS_IN input)
{
    PS_OUT output = LoadBase(input);
    if (!isfinite(g_fSSGIStrength) || g_fSSGIStrength <= 0.f || g_fSSGIStrength > 2.f ||
        !isfinite(g_fSSGIRadius) || g_fSSGIRadius < .1f || g_fSSGIRadius > 20.f ||
        (g_iSSGIRayCount != 4u && g_iSSGIRayCount != 8u && g_iSSGIRayCount != 16u)) return output;
    float3 position, normal; float4 material, encoded;
    if (!Receiver(input, position, normal, material, encoded)) return output;
    float3 albedo = g_DiffuseTexture.Load(int3(int2(input.position.xy), 0)).rgb;
    if (!all(isfinite(albedo))) return output;
    float3 helper = abs(normal.z) < .999f ? float3(0.f, 0.f, 1.f) : float3(0.f, 1.f, 0.f);
    float3 tangent = normalize(cross(helper, normal));
    float3 bitangent = cross(normal, tangent);
    float rotation = frac(sin(dot(floor(input.position.xy), float2(12.9898f, 78.233f))) * 43758.5453f) * 6.28318530718f;
    float bias = clamp(g_fSSGIRadius * .01f, .01f, .1f);
    float3 origin = position + normal * bias;
    float3 gathered = 0.f;
    [loop] for (uint ray = 0u; ray < g_iSSGIRayCount; ++ray)
    {
        // 코사인 가중 반구에서 구한 평균 입사 복사휘도로 E/pi를 근사한다.
        float fraction = ((float)ray + .5f) / (float)g_iSSGIRayCount;
        float angle = rotation + (float)ray * 2.39996322973f;
        float radius = sqrt(fraction);
        float3 direction = tangent * (cos(angle) * radius) + bitangent * (sin(angle) * radius) + normal * sqrt(1.f - fraction);
        float2 hitUv; float distance;
        if (TraceScreen(origin, direction, input.uv, g_fSSGIRadius, max(.02f, g_fSSGIRadius / 16.f), 8u, hitUv, distance))
        {
            float3 radiance = g_RadianceTexture.Load(PixelAt(hitUv)).rgb;
            if (all(isfinite(radiance))) gathered += clamp(radiance, 0.f, 60000.f) * saturate(1.f - distance / g_fSSGIRadius);
        }
    }
    float3 bounce = gathered / (float)g_iSSGIRayCount * saturate(albedo) * (1.f - saturate(material.a)) * g_fSSGIStrength;
    return AddContribution(output, bounce);
}
// 절반 해상도 텍셀 하나는 원본 2x2 블록의 오른쪽 아래 픽셀을 대표한다. 크기가 홀수인
// 끝 블록은 범위 안으로 제한하고, 복원 때에도 같은 원본 해상도 픽셀을 기준으로 삼는다.
// 대표 호출 위치 · Shader_ScreenSpaceLighting.hlsl의 PS_SSGI_GatherHalf
int2 SSGIRepresentativePixel(int2 halfPixel)
{
    uint width, height; g_DepthTexture.GetDimensions(width, height);
    return min(halfPixel * 2 + 1, int2(width, height) - 1);
}
// Shader_ScreenSpaceLighting.hlsl의 SSGIGatherHalf 패스에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
// 이 단계는 g_RadianceTexture 텍스처에서 값을 읽는다.
float4 PS_SSGI_GatherHalf(PS_IN halfInput) : SV_TARGET0
{
    if (!isfinite(g_fSSGIStrength) || g_fSSGIStrength <= 0.f || g_fSSGIStrength > 2.f ||
        !isfinite(g_fSSGIRadius) || g_fSSGIRadius < .1f || g_fSSGIRadius > 20.f ||
        (g_iSSGIRayCount != 4u && g_iSSGIRayCount != 8u && g_iSSGIRayCount != 16u)) return 0.f;
    PS_IN input;
    int2 pixel = SSGIRepresentativePixel(int2(halfInput.position.xy));
    input.position = float4(float2(pixel) + .5f, 0.f, 1.f);
    input.uv = clamp(input.position.xy * g_vInverseSceneSize,
        .5f * g_vInverseSceneSize, 1.f - .5f * g_vInverseSceneSize);
    float3 position, normal; float4 material, encoded;
    if (!Receiver(input, position, normal, material, encoded)) return 0.f;
    float3 helper = abs(normal.z) < .999f ? float3(0.f, 0.f, 1.f) : float3(0.f, 1.f, 0.f);
    float3 tangent = normalize(cross(helper, normal));
    float3 bitangent = cross(normal, tangent);
    float rotation = frac(sin(dot(floor(input.position.xy), float2(12.9898f, 78.233f))) * 43758.5453f) * 6.28318530718f;
    float bias = clamp(g_fSSGIRadius * .01f, .01f, .1f);
    float3 origin = position + normal * bias;
    float3 gathered = 0.f;
    [loop] for (uint ray = 0u; ray < g_iSSGIRayCount; ++ray)
    {
        // 코사인 가중 반구에서 구한 평균 입사 복사휘도로 E/pi를 근사한다.
        float fraction = ((float)ray + .5f) / (float)g_iSSGIRayCount;
        float angle = rotation + (float)ray * 2.39996322973f;
        float radius = sqrt(fraction);
        float3 direction = tangent * (cos(angle) * radius) + bitangent * (sin(angle) * radius) + normal * sqrt(1.f - fraction);
        float2 hitUv; float distance;
        if (TraceScreen(origin, direction, input.uv, g_fSSGIRadius, max(.02f, g_fSSGIRadius / 16.f), 8u, hitUv, distance))
        {
            float3 radiance = g_RadianceTexture.Load(PixelAt(hitUv)).rgb;
            if (all(isfinite(radiance))) gathered += clamp(radiance, 0.f, 60000.f) * saturate(1.f - distance / g_fSSGIRadius);
        }
    }
    // 입사 복사휘도를 그대로 저장하고 알베도는 아래에서 원본 해상도로
    // 평가한다. 어둡거나 금속성인 표면 경계에서 이웃 색이 번지지 않게 한다.
    float3 incident = gathered / (float)g_iSSGIRayCount;
    if (!all(isfinite(incident))) return 0.f;
    return float4(clamp(incident, 0.f, 60000.f), position.z);
}
// Shader_ScreenSpaceLighting.hlsl의 SSGIResolveHalf 패스에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
// 이 단계는 g_DiffuseTexture, g_SSGIHalfTexture, g_DepthTexture, g_NormalTexture 텍스처에서 값을 읽는다.
PS_OUT PS_SSGI_ResolveHalf(PS_IN input)
{
    // 뷰포트 크기가 홀수이면 래스터 보간 결과가 마지막 픽셀 중심을 1 ULP
    // 넘을 수 있다. 이 경로의 수신 UV만 다시 계산해 범위 안으로 제한한다.
    input.uv = clamp((floor(input.position.xy) + .5f) * g_vInverseSceneSize,
        .5f * g_vInverseSceneSize, 1.f - .5f * g_vInverseSceneSize);
    PS_OUT output = LoadBase(input);
    if (!isfinite(g_fSSGIStrength) || g_fSSGIStrength <= 0.f || g_fSSGIStrength > 2.f) return output;
    float3 position, normal; float4 material, encoded;
    if (!Receiver(input, position, normal, material, encoded)) return output;
    float3 albedo = g_DiffuseTexture.Load(int3(int2(input.position.xy), 0)).rgb;
    if (!all(isfinite(albedo))) return output;
    uint halfWidth, halfHeight; g_SSGIHalfTexture.GetDimensions(halfWidth, halfHeight);
    float2 halfPosition = (floor(input.position.xy) - 1.f) * .5f;
    int2 basePixel = int2(floor(halfPosition));
    float2 fraction = frac(halfPosition);
    float3 incident = 0.f;
    float weightSum = 0.f;
    [unroll] for (int y = 0; y < 2; ++y)
    [unroll] for (int x = 0; x < 2; ++x)
    {
        int2 samplePixel = basePixel + int2(x, y);
        if (any(samplePixel < 0) || any(samplePixel >= int2(halfWidth, halfHeight))) continue;
        float4 sampleValue = g_SSGIHalfTexture.Load(int3(samplePixel, 0));
        if (!all(isfinite(sampleValue)) || sampleValue.a <= .001f) continue;
        int2 guidePixel = SSGIRepresentativePixel(samplePixel);
        float4 guideDepth = g_DepthTexture.Load(int3(guidePixel, 0));
        float3 guideNormal;
        if (guideDepth.w != 3.f || !ViewNormal(g_NormalTexture.Load(int3(guidePixel, 0)), guideNormal)) continue;
        float depthDelta = abs(sampleValue.a - position.z);
        float depthScale = max(.02f, position.z * .01f);
        float normalDot = saturate(dot(normal, guideNormal));
        if (depthDelta > 2.f * depthScale || normalDot < .85f) continue;
        float2 spatial = float2(x == 0 ? 1.f - fraction.x : fraction.x,
            y == 0 ? 1.f - fraction.y : fraction.y);
        float weight = spatial.x * spatial.y * exp2(-depthDelta / depthScale) * pow(normalDot, 16.f);
        incident += max(sampleValue.rgb, 0.f) * weight;
        weightSum += weight;
    }
    if (weightSum <= .000001f) return output;
    float3 bounce = incident / weightSum * saturate(albedo) * (1.f - saturate(material.a)) * g_fSSGIStrength;
    return AddContribution(output, bounce);
}

// Shader_ScreenSpaceLighting.hlsl의 SSR 패스에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
// 이 단계는 g_RadianceTexture 텍스처에서 값을 읽는다.
PS_OUT PS_SSR(PS_IN input)
{
    PS_OUT output = LoadBase(input);
    if (!isfinite(g_fSSRStrength) || g_fSSRStrength <= 0.f || g_fSSRStrength > 2.f ||
        !isfinite(g_fSSRMaxDistance) || g_fSSRMaxDistance < .1f || g_fSSRMaxDistance > 100.f ||
        !isfinite(g_fSSRThickness) || g_fSSRThickness < .01f || g_fSSRThickness > 2.f ||
        (g_iSSRStepCount != 16u && g_iSSRStepCount != 32u && g_iSSRStepCount != 64u)) return output;
    float3 position, normal; float4 material, encoded;
    if (!Receiver(input, position, normal, material, encoded)) return output;
    float lengthSquared = dot(position, position);
    if (!isfinite(lengthSquared) || lengthSquared < .000001f) return output;
    float3 incident = position * rsqrt(lengthSquared);
    float3 direction = reflect(incident, normal);
    float3 origin = position + normal * clamp(g_fSSRThickness * .05f, .005f, .05f);
    float2 hitUv; float distance;
    bool hit;
    [branch] if (g_iSSRRefinementEnabled != 0u)
        hit = TraceScreenRefined(origin, direction, input.uv, g_fSSRMaxDistance, g_fSSRThickness, g_iSSRStepCount, hitUv, distance);
    else hit = TraceScreen(origin, direction, input.uv, g_fSSRMaxDistance, g_fSSRThickness, g_iSSRStepCount, hitUv, distance);
    if (!hit) return output;
    float3 radiance = g_RadianceTexture.Load(PixelAt(hitUv)).rgb;
    if (!all(isfinite(radiance))) return output;
    float roughness = saturate(encoded.a);
    [branch] if (g_iSSRRoughnessFilterEnabled != 0u)
        radiance = FilterSSRHitRadiance(hitUv, roughness, g_fSSRThickness, radiance);
    float3 f0 = saturate(material.rgb);
    float grazing = 1.f - saturate(dot(normal, -incident));
    float3 fresnel = f0 + (1.f - f0) * grazing * grazing * grazing * grazing * grazing;
    float edge = saturate(min(min(hitUv.x, 1.f - hitUv.x), min(hitUv.y, 1.f - hitUv.y)) * 20.f);
    float3 reflection = clamp(radiance, 0.f, 60000.f) * fresnel * ((1.f - roughness) * (1.f - roughness)) * edge * g_fSSRStrength;
    return AddContribution(output, reflection);
}

VertexShader ScreenSpaceVS = compile vs_5_0 VS_MAIN();
technique11 ScreenSpaceLighting
{
    pass SSGI
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = ScreenSpaceVS;
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_SSGI();
    }
    pass SSR
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = ScreenSpaceVS;
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_SSR();
    }
    pass SSGIGatherHalf
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = ScreenSpaceVS;
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_SSGI_GatherHalf();
    }
    pass SSGIResolveHalf
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = ScreenSpaceVS;
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_SSGI_ResolveHalf();
    }
}
