// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// native model cue PS가 호출하는 입력 어댑터다. 스키닝 후 표면값을 각 원본 family의 입력 ABI로 바꾼다.
// world m 좌표를 xzy 재배치와 ×100으로 원본 cm 계약에 옮기며 UV·tangent basis·clip W의 단위는 따로 유지한다.
// uniform profile은 CShader의 selector와 일치하는 leaf에서 상수 특화되지만 실제 uniform 저장 계약은 유지된다.
// family 수학이 만든 RGBA에 cue별 색·불투명도만 적용한다. depth/alpha/additive 상태는 호출 pass의 책임이다.
// 반환값 수치, 입력 전달, pass 상태, 최종 장면의 시각 품질은 서로 다른 검증 항목으로 기록한다.
// 호출 위치 · PS_MAIN_EFFECT_MODEL_CUE_NATIVE.hlsli의 PS_MAIN_EFFECT_MODEL_CUE_NATIVE
float4 Evaluate_EffectModelCueNative(VS_OUT input, bool frontFace : SV_IsFrontFace)
{
    ARTIST_NATIVE_INPUT nativeInput = (ARTIST_NATIVE_INPUT)0;
    float3 camera = -mul((float3x3)g_ViewMatrix, g_ViewMatrix[3].xyz);
    SOURCE_CHARACTER_NATIVE_INPUT basis = MakeSourceCharacterInput(input.vTexcoord,
        input.vSourceExtraUV, input.vWorldPos.xyz, input.vTangent.xyz,
        input.vBinormal.xyz, input.vNormal.xyz, camera, input.vProjPos,
        mul(g_ViewMatrix,g_ProjMatrix), float3(0.f,1.f,0.f), 0.f, 1.f, frontFace);
    nativeInput.uv = input.vTexcoord;
    nativeInput.uv1 = input.vTexcoord;
    nativeInput.uvNext = input.vTexcoord;
    nativeInput.sourceBasisX = basis.values[0].xyz;
    nativeInput.sourceBasisZ = basis.values[1].xyz;
    nativeInput.handedness = basis.values[1].w;
    float3 t = SourceCharacterSafeUnit(input.vTangent.xyz);
    float3 n = SourceCharacterSafeUnit(input.vNormal.xyz);
    t = SourceCharacterSafeUnit(t - n * dot(t,n));
    float3 b = SourceCharacterSafeUnit(-input.vBinormal.xyz);
    float3 view = SourceCharacterSafeUnit(camera-input.vWorldPos.xyz);
    nativeInput.tangentView = float3(dot(t,view),dot(b,view),dot(n,view));
    nativeInput.tangentUp = float3(t.y,b.y,n.y);
    nativeInput.sourceWorldPosition = input.vWorldPos.xzy * 100.f;
    nativeInput.sourceActorPosition = g_WorldMatrix[3].xzy * 100.f;
    nativeInput.sourceCameraPosition = camera.xzy * 100.f;
    [unroll] for(uint i=0u;i<4u;++i) nativeInput.sourceProjection[i] = basis.projection[i];
    nativeInput.projectionW = input.vProjPos.w;
    nativeInput.projectionZ = input.vProjPos.z;
    nativeInput.screenUV = input.vPosition.xy;
    nativeInput.color = 1.f;
    nativeInput.vertexColor = 1.f;
    nativeInput.frontFace = frontFace;
    nativeInput.ambientColor = g_ArtistModelAmbient.rgb;
    // Zero sky inputs reflect the current scene contract; native material math is unchanged.
    float4 color;
    if (g_ArtistModelCueProfile == 178u)
    {
        ALTV_NATIVE_INPUT captureInput = (ALTV_NATIVE_INPUT)0;
        captureInput.uv = nativeInput.uv;
        captureInput.uv1 = input.vSourceExtraUV.xy;
        captureInput.uvNext = nativeInput.uvNext;
        captureInput.sourceWorldPosition = nativeInput.sourceWorldPosition;
        captureInput.sourceBasisX = nativeInput.sourceBasisX;
        captureInput.sourceBasisZ = nativeInput.sourceBasisZ;
        captureInput.handedness = nativeInput.handedness;
        captureInput.vertexColor = nativeInput.vertexColor;
        captureInput.screenUV = input.vProjPos.xy / input.vProjPos.w * float2(.5f,-.5f) + .5f;
        captureInput.projectionW = nativeInput.projectionW;
        captureInput.tangentView = nativeInput.tangentView;
        captureInput.color = nativeInput.color;
        captureInput.dynamicParameter = g_ALTVSourceMaterialParameters[8u];
        captureInput.frontFace = frontFace;
        color = ALTVNative178(captureInput, input.fALTVCaptureWeight);
    }
    else if ((g_ArtistModelCueProfile >= 560u && g_ArtistModelCueProfile <= 659u) ||
        (g_ArtistModelCueProfile >= 720u && g_ArtistModelCueProfile <= 819u) ||
        g_ArtistModelCueProfile == 1360u)
    {
        LANCE_VA_NATIVE_INPUT lanceInput = (LANCE_VA_NATIVE_INPUT)0;
        lanceInput.uv = nativeInput.uv;
        lanceInput.uv1 = input.vSourceExtraUV.xy;
        lanceInput.uvNext = nativeInput.uvNext;
        lanceInput.subUVBlend = nativeInput.subUVBlend;
        lanceInput.sourceWorldPosition = nativeInput.sourceWorldPosition;
        lanceInput.sourceBasisX = nativeInput.sourceBasisX;
        lanceInput.sourceBasisZ = nativeInput.sourceBasisZ;
        lanceInput.handedness = nativeInput.handedness;
        lanceInput.vertexColor = nativeInput.vertexColor;
        lanceInput.screenUV = nativeInput.screenUV;
        lanceInput.projectionW = nativeInput.projectionW;
        lanceInput.projectionZ = nativeInput.projectionZ;
        lanceInput.tangentView = nativeInput.tangentView;
        lanceInput.color = nativeInput.color;
        lanceInput.dynamicParameter = nativeInput.dynamicParameter;
        lanceInput.frontFace = nativeInput.frontFace;
        lanceInput.tangentUp = nativeInput.tangentUp;
        lanceInput.sourceCameraPosition = nativeInput.sourceCameraPosition;
        lanceInput.sourceActorPosition = nativeInput.sourceActorPosition;
        lanceInput.skyUpperColor = nativeInput.skyUpperColor;
        lanceInput.skyLowerColor = nativeInput.skyLowerColor;
        lanceInput.ambientColor = nativeInput.ambientColor;
        lanceInput.skyIntensity = nativeInput.skyIntensity;
        [unroll] for(uint i=0u;i<4u;++i) lanceInput.sourceProjection[i] = nativeInput.sourceProjection[i];
        if (g_ArtistModelCueProfile == 1360u)
        {
            // Skeletal cues consume the authored material value, not particle state.
            lanceInput.dynamicParameter = g_LanceVASourceMaterialParameters[8u];
            // Source clip-space W and the reconstructed scene depth are centimetres.
            // Derive UV from clip coordinates; SV_POSITION is in viewport pixels.
            lanceInput.screenUV = input.vProjPos.xy / input.vProjPos.w * float2(.5f,-.5f) + .5f;
            lanceInput.projectionW *= 100.f;
            lanceInput.projectionZ *= 100.f;
        }
        color = Shade_LanceVAModelNative(g_ArtistModelCueProfile,lanceInput);
    }
#if !defined(EFFECT_NATIVE_PROFILE_GROUP)
    else if (g_ArtistModelCueProfile == 3828u ||
        (g_ArtistModelCueProfile >= 3831u && g_ArtistModelCueProfile <= 3833u))
    {
        // Vehicle PlaySkeletalMesh lit skins: sky-light base pass with the forward
        // ambient, then the native directional light PS per forward light.
        nativeInput.ambientColor = SourceCharacterForwardAmbient(input.vWorldPos.xyz, input.vNormal.xyz);
        color = Shade_ArtistModelNative(g_ArtistModelCueProfile,nativeInput);
        // BLEND_Masked skins write zero alpha; coverage is their own native discard.
        if (g_ArtistModelCueProfile >= 3831u) color.a = 1.f;
        [loop] for (uint lightIndex = 0u; lightIndex < g_SourceMapForwardLightCount; ++lightIndex)
        {
            float3 direction;
            const float attenuation = SourceCharacterForwardLightAttenuation(lightIndex,
                input.vWorldPos.xyz, input.vNormal.xyz, direction);
            if (attenuation <= 0.f) continue;
            direction = SourceCharacterSafeUnit(direction);
            const float3 tangentLight = float3(dot(t,direction), dot(b,direction), dot(n,direction));
            color.rgb += Shade_VehicleModelNativeLight(g_ArtistModelCueProfile, nativeInput, tangentLight,
                g_SourceMapForwardLightColorExponent[lightIndex].rgb).rgb * attenuation;
        }
    }
#endif
    else color = Shade_ArtistModelNative(g_ArtistModelCueProfile,nativeInput);
    color.rgb *= g_EffectModelCueColorMultiply.rgb;
    color.a = saturate(color.a*g_EffectModelCueColorMultiply.a*g_EffectModelCueOpacity);
    clip(color.a - 1e-6f);
    return color;
}
