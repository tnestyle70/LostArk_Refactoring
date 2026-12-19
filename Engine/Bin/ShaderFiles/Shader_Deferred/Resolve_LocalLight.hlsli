// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_SPOT.hlsli의 PS_MAIN_SPOT
PS_OUT_LIGHT Resolve_LocalLight(PS_IN In, bool bSpot, DEFERRED_LIGHT_INPUT light)
{
    if (Reject_LightReceiver(In, light))
        return (PS_OUT_LIGHT)0;
    // 각 source row는 자기 marker5 pixel만 소유한다. 다른 row는 world 위치 복원이나
    // 방향광 shadow map sampling 전에 제외한다.
    const float4 sourceDepth = g_DepthTexture.Load(int3(int2(In.vPosition.xy), 0));
    if (g_SourceCharacterRow != 0u)
    {
        if (sourceDepth.w != 5.f || sourceDepth.z != float(g_SourceCharacterRow))
            discard;
    }
    else if (sourceDepth.w == 5.f)
        return (PS_OUT_LIGHT)0;
    PS_OUT_LIGHT Out;

    vector vNormalDesc = g_NormalTexture.Sample(LinearSampler, In.vTexcoord);

    /* 0 ~ 1 => -1 ~ 1 */
    vector vNormal = vector(vNormalDesc.xyz * 2.f - 1.f, 0.f);


    vector vDepthDesc = g_DepthTexture.Sample(LinearSampler, In.vTexcoord);
    float fViewZ = vDepthDesc.y * 1000.f;

    vector vWorldPos;

    /* 로컬위치 * 월드행렬 * 뷰행렬 * 투영행렬 / w -> 투영공간상의 위치부터 구한다. */

    // Depth.x는 NDC z, Depth.y×1000은 저장한 clip w다. UV의 Y를 뒤집어 NDC를 만들고 w를 복원한 뒤 역투영→역뷰 순서로 world를 얻는다.
    // 이 복원은 현재 writer의 perspective/depth packing 계약을 전제로 하며 임의 depth texture에 쓸 수 있는 공식은 아니다.
    vWorldPos.x = In.vTexcoord.x * 2.f - 1.f;
    vWorldPos.y = In.vTexcoord.y * -2.f + 1.f;
    vWorldPos.z = vDepthDesc.x;
    vWorldPos.w = 1.f;

    /* 로컬위치 * 월드행렬 * 뷰행렬 * 투영행렬 */
    vWorldPos = vWorldPos * fViewZ;

    /* 로컬위치 * 월드행렬 * 뷰행렬 */
    vWorldPos = mul(vWorldPos, g_ProjMatrixInverse);

    /* 로컬위치 * 월드행렬  */
    vWorldPos = mul(vWorldPos, g_ViewMatrixInverse);


    vector vLightDir = vWorldPos - light.position;

    float fAtt = Resolve_PointLightAttenuation(length(vLightDir), light);
    if (bSpot)
    {
        // direction은 광원에서 조명하는 원뿔 안쪽으로 향한다.
        if (dot(vLightDir.xyz, vLightDir.xyz) <= 0.000000000001f)
        {
            Out.vShade = 0.f;
            Out.vSpecular = 0.f;
            return Out;
        }
        float fCosAngle = dot(normalize(vLightDir.xyz), normalize(light.direction.xyz));
        float fCone = saturate((fCosAngle - light.attenuation.w) /
            max(light.attenuation.z - light.attenuation.w, 0.0001f));
        fAtt *= fCone * fCone;
    }

    // 모든 local-light 출력에는 attenuation이 곱해진다. quad와 blend 순서는 유지하고
    // 기여가 정확히 0일 때만 material/texture 계산을 생략한다.
    if (fAtt == 0.f)
        return (PS_OUT_LIGHT)0;

    const uint shadowChannel = ((asuint(g_GeometricNormalTexture.Load(int3(int2(In.vPosition.xy), 0)).w) >> 23u) & 255u) - 127u;
    const float staticShadow = light.flags.y != 0u && shadowChannel == light.flags.y ?
        1.f - saturate(g_EmissiveTexture.Load(int3(int2(In.vPosition.xy), 0)).a) : 1.f;

    if (g_SourceCharacterRow != 0u)
        return Resolve_SourceCharacterLight(In, -vLightDir.xyz, fAtt, staticShadow, light);
    if (sourceDepth.w == 7.f)
        return Resolve_MapSourceStoneLight(In, vWorldPos.xyz, -vLightDir.xyz, fAtt, staticShadow, light, false);
    if (sourceDepth.w == 9.f || sourceDepth.w == 10.f)
        return Resolve_MapSourceFoliageLight(In, vWorldPos.xyz, -vLightDir.xyz, fAtt, staticShadow, light);
    if (sourceDepth.w == 4.f || sourceDepth.w == 8.f || (sourceDepth.w >= 11.f && sourceDepth.w <= 14.f))
        return Resolve_MapSourceSpecularLight(In, vWorldPos.xyz, -vLightDir.xyz, fAtt, staticShadow, light);
    if (g_DepthTexture.Load(int3(int2(In.vPosition.xy), 0)).w == 3.f)
        return Resolve_MapPBRLight(In, vWorldPos.xyz, -vLightDir.xyz, fAtt, staticShadow, light);
    float fAmbientOcclusion = Resolve_AmbientOcclusion(In.vTexcoord);
    Out.vShade = (light.diffuse * (saturate(dot(normalize(vLightDir) * -1.f, normalize(vNormal)))
    + (light.ambient * g_vMtrlAmbient) * fAmbientOcclusion)) * fAtt;


    vector vReflect = reflect(vLightDir, vNormal);


    vector vLook = vWorldPos - g_vCamPosition;

    const float specularPower = vDepthDesc.z > 0.f ? vDepthDesc.z : 50.f;
    float specularLobe = pow(saturate(dot(normalize(vReflect) * -1.f, normalize(vLook))),
        specularPower);
    if (sourceDepth.w == 1.f)
        specularLobe = Evaluate_RecoveredFloorSpecularLobe(vNormal.xyz,
            -vLook.xyz, -vLightDir.xyz, specularPower);
    Out.vSpecular = Resolve_MaterialSpecularLight(In, light) * specularLobe *
        float4(Load_MaterialSpecular(In, vNormalDesc.a), 1.f) * fAtt;

    return Out;
}
