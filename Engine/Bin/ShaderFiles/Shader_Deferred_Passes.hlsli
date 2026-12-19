technique11 DefaultTechnique
{
    pass Debug
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Compose"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3)
        PixelShader = compile ps_5_0 PS_MAIN_DEBUG();
#else
        PixelShader = NULL;
#endif
    }

    pass Directional
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_DIRECTIONAL();
#else
        PixelShader = NULL;
#endif
    }

    pass Point
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_POINT();
#else
        PixelShader = NULL;
#endif
    }

    pass Combined
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Compose"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3)
        PixelShader = compile ps_5_0 PS_MAIN_COMBINED();
#else
        PixelShader = NULL;
#endif
    }

    /* DEFERRED::FINAL == 4. 반드시 Combined 다음 순서를 유지할 것. */
    pass Final
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "ToneMap"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 4)
        PixelShader = compile ps_5_0 PS_MAIN_FINAL();
#else
        PixelShader = NULL;
#endif
    }

    /* FINAL은 index4를 유지한다. CRenderer가 그 전에 Bloom pass를 호출한다. */
    pass BloomExtract
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Bloom"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 5
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 5)
        PixelShader = compile ps_5_0 PS_MAIN_BLOOM_EXTRACT();
#else
        PixelShader = NULL;
#endif
    }

    pass BloomBlurHorizontal
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Bloom"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 5
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 5)
        PixelShader = compile ps_5_0 PS_MAIN_BLOOM_BLUR_H();
#else
        PixelShader = NULL;
#endif
    }

    pass BloomBlurVertical
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Bloom"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 5
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 5)
        PixelShader = compile ps_5_0 PS_MAIN_BLOOM_BLUR_V();
#else
        PixelShader = NULL;
#endif
    }

    pass SceneResolve
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Compose"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3)
        PixelShader = compile ps_5_0 PS_MAIN_SCENE_RESOLVE();
#else
        PixelShader = NULL;
#endif
    }

    pass PresentationRGBNoise
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Presentation"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 6
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 6)
        PixelShader = compile ps_5_0 PS_MAIN_RGB_NOISE();
#else
        PixelShader = NULL;
#endif
    }

    pass PresentationZoomBlur
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Presentation"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 6
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 6)
        PixelShader = compile ps_5_0 PS_MAIN_ZOOM_BLUR();
#else
        PixelShader = NULL;
#endif
    }

    pass PresentationFilmNoise
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Presentation"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 6
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 6)
        PixelShader = compile ps_5_0 PS_MAIN_FILM_NOISE();
#else
        PixelShader = NULL;
#endif
    }

    pass SSAORaw
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "SSAO"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2)
        PixelShader = compile ps_5_0 PS_MAIN_SSAO_RAW();
#else
        PixelShader = NULL;
#endif
    }

    pass SSAOBilateralBlur
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "SSAO"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2)
        PixelShader = compile ps_5_0 PS_MAIN_SSAO_BLUR();
#else
        PixelShader = NULL;
#endif
    }

    pass PresentationTexturedOverlay
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Presentation"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 6
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 6)
        PixelShader = compile ps_5_0 PS_MAIN_TEXTURED_OVERLAY();
#else
        PixelShader = NULL;
#endif
    }

    pass PresentationChromaticAberration
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Presentation"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 6
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 6)
        PixelShader = compile ps_5_0 PS_MAIN_CHROMATIC_ABERRATION();
#else
        PixelShader = NULL;
#endif
    }

    pass Spot
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_SPOT();
#else
        PixelShader = NULL;
#endif
    }

    pass PresentationDisplayOverlay
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Presentation"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 6
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 6)
        PixelShader = compile ps_5_0 PS_MAIN_DISPLAY_OVERLAY();
#else
        PixelShader = NULL;
#endif
    }

    // 기존 pass index 0~17을 유지한다.
    pass SourceLightMask
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_SourceLightMaskWrite, 1);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1)
        PixelShader = compile ps_5_0 PS_MAIN_SOURCE_LIGHT_MASK();
#else
        PixelShader = NULL;
#endif
    }

    pass SourceDirectional
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_SourceLightMaskRead, 1);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_SOURCE_DIRECTIONAL();
#else
        PixelShader = NULL;
#endif
    }

    pass SourcePoint
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_SourceLightMaskRead, 1);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_SOURCE_POINT();
#else
        PixelShader = NULL;
#endif
    }

    pass SourceSpot
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_SourceLightMaskRead, 1);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_SOURCE_SPOT();
#else
        PixelShader = NULL;
#endif
    }

    // 추가한 22~27은 순서를 유지하는 instanced light 제출이다.
    pass InstancedDirectional
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredLightInstanceVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_LIGHT_INSTANCE_DIRECTIONAL();
#else
        PixelShader = NULL;
#endif
    }

    pass InstancedPoint
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredLightInstanceVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_LIGHT_INSTANCE_POINT();
#else
        PixelShader = NULL;
#endif
    }

    pass InstancedSpot
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredLightInstanceVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_LIGHT_INSTANCE_SPOT();
#else
        PixelShader = NULL;
#endif
    }

    pass SourceInstancedDirectional
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_SourceLightMaskRead, 1);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredLightInstanceVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_SOURCE_LIGHT_INSTANCE_DIRECTIONAL();
#else
        PixelShader = NULL;
#endif
    }

    pass SourceInstancedPoint
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_SourceLightMaskRead, 1);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredLightInstanceVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_SOURCE_LIGHT_INSTANCE_POINT();
#else
        PixelShader = NULL;
#endif
    }

    pass SourceInstancedSpot
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Lighting"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_SourceLightMaskRead, 1);
        SetBlendState(BS_Blend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredLightInstanceVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_SOURCE_LIGHT_INSTANCE_SPOT();
#else
        PixelShader = NULL;
#endif
    }

    // 추가한 28은 원본 grading atlas이며 기존 draw pass index를 유지한다.
    pass SourceLutBake
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Lut"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 7
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredSourceLutBakeVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 7)
        PixelShader = compile ps_5_0 PS_SOURCE_LUT_BAKE();
#else
        PixelShader = NULL;
#endif
    }

    pass SourceLutBakeNeutral
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Lut"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 7
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredSourceLutBakeVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 7)
        PixelShader = compile ps_5_0 PS_SOURCE_LUT_BAKE_NEUTRAL();
#else
        PixelShader = NULL;
#endif
    }

    /* DEFERRED::PORTRAIT_RESOLVE는 30이다. 마지막에 추가해 기존 index를 유지한다. */
    pass PortraitResolve
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Compose"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = DeferredVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3)
        PixelShader = compile ps_5_0 PS_MAIN_PORTRAIT_RESOLVE();
#else
        PixelShader = NULL;
#endif
    }

}
