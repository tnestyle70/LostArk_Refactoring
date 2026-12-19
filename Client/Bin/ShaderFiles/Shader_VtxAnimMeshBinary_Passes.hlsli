technique11 DefaultTechnique
{
    pass DefaultPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryAnimatedSurfacePS;
#else
        PixelShader = NULL;
#endif
    }

    pass Shadow
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_SHADOW();
#else
        PixelShader = NULL;
#endif
    }

    /* Effect ModelCue assets carry an explicit source-material alpha policy.
       OPAQUE must not reinterpret a packed diffuse alpha channel as cutout. */
    pass EffectModelCueOpaque
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_OPAQUE();
#else
        PixelShader = NULL;
#endif
    }

    /* Exact UE3 monster_dead_msk_high_realpbr contract used only by the
       Dimension Summon ModelCue.  RS_Default preserves its one-sided source
       state while diffuse alpha owns the 0.333 opacity-mask threshold. */
    pass EffectModelCueMaskedExact
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_EFFECT_MODEL_CUE_MASKED();
#else
        PixelShader = NULL;
#endif
    }

    /* Source translucent skeletal projectiles render after scene lighting.
       They write SceneHDR and bloom contribution, keep depth read-only, and preserve the source
       diffuse alpha plus the model-cue opacity/tint contract. */
    pass EffectModelCueTranslucent
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_EFFECT_MODEL_CUE_TRANSLUCENT();
#else
        PixelShader = NULL;
#endif
    }

    pass ScreenCutin
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_SCREEN_CUTIN();
#else
        PixelShader = NULL;
#endif
    }
    // Appended index 6 preserves all existing effect and portrait pass IDs.
    pass SourceCharacterTwoSided
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryAnimatedSurfacePS;
#else
        PixelShader = NULL;
#endif
    }
    // Appended index 7: recovered translucent skeletal material, existing skinning input.
    pass EffectModelCueNative
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "NativeCue"; string ShaderLeafSelector = "g_ArtistModelCueProfile"; string ShaderLeafRanges = "178-178=NativeCue178;460-460=NativeCue460;461-461=NativeCue461;772-772=NativeCue772;773-773=NativeCue773;774-774=NativeCue774;775-775=NativeCue775;1360-1360=NativeCue1360;3828-3828=NativeCue3828;3831-3831=NativeCue3831;3832-3832=NativeCue3832;3833-3833=NativeCue3833"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2)
        PixelShader = EffectSourceModelPS;
#else
        PixelShader = NULL;
#endif
    }
    // Appended index 8 preserves the source hair material's two-sided rasterizer.
    pass EffectModelCueNativeTwoSided
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "NativeCue"; string ShaderLeafSelector = "g_ArtistModelCueProfile"; string ShaderLeafRanges = "178-178=NativeCue178;460-460=NativeCue460;461-461=NativeCue461;772-772=NativeCue772;773-773=NativeCue773;774-774=NativeCue774;775-775=NativeCue775;1360-1360=NativeCue1360;3828-3828=NativeCue3828;3831-3831=NativeCue3831;3832-3832=NativeCue3832;3833-3833=NativeCue3833"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2)
        PixelShader = EffectSourceModelPS;
#else
        PixelShader = NULL;
#endif
    }
    // Appended index 9: source translucent two-sided hair, forward lit after scene lighting.
    pass SourceCharacterTranslucentTwoSided
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryAnimatedTranslucentPS;
#else
        PixelShader = NULL;
#endif
    }
    // Appended index 10: source translucent one-sided surface, forward lit after scene lighting.
    pass SourceCharacterTranslucentOneSided
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryAnimatedTranslucentPS;
#else
        PixelShader = NULL;
#endif
    }
    // Appended index 11: exact T summon, same GBuffer/depth and skinning contract.
    pass EffectModelCueUnlit
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_EFFECT_MODEL_CUE_UNLIT();
#else
        PixelShader = NULL;
#endif
    }
    // Appended index 12: recovered BLEND_Masked skeletal material. Its coverage is the
    // native clip, so the surface writes depth instead of blending a self-overlapping
    // skin against itself in submission order.
    pass EffectModelCueNativeMasked
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "NativeCue"; string ShaderLeafSelector = "g_ArtistModelCueProfile"; string ShaderLeafRanges = "178-178=NativeCue178;460-460=NativeCue460;461-461=NativeCue461;772-772=NativeCue772;773-773=NativeCue773;774-774=NativeCue774;775-775=NativeCue775;1360-1360=NativeCue1360;3828-3828=NativeCue3828;3831-3831=NativeCue3831;3832-3832=NativeCue3832;3833-3833=NativeCue3833"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2)
        PixelShader = EffectSourceModelPS;
#else
        PixelShader = NULL;
#endif
    }
    // Appended index 13 preserves a masked source material's two-sided rasterizer.
    pass EffectModelCueNativeMaskedTwoSided
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "NativeCue"; string ShaderLeafSelector = "g_ArtistModelCueProfile"; string ShaderLeafRanges = "178-178=NativeCue178;460-460=NativeCue460;461-461=NativeCue461;772-772=NativeCue772;773-773=NativeCue773;774-774=NativeCue774;775-775=NativeCue775;1360-1360=NativeCue1360;3828-3828=NativeCue3828;3831-3831=NativeCue3831;3832-3832=NativeCue3832;3833-3833=NativeCue3833"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2)
        PixelShader = EffectSourceModelPS;
#else
        PixelShader = NULL;
#endif
    }
    // Appended index14 preserves all source/ModelCue pass indices.
    pass ChargeAfterimage
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3)
        PixelShader = ChargeAfterimagePS;
#else
        PixelShader = NULL;
#endif
    }

    // Appended index15: same skeletal pose and native mask as the visible cue.
    pass EffectModelCueShadow
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = compile vs_5_0 VS_MAIN_EFFECT_MODEL_CUE_SHADOW();
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_EFFECT_MODEL_CUE_SHADOW();
#else
        PixelShader = NULL;
#endif
    }

    // Appended index16: project opaque ghost, forward RGB after deferred lighting.
    pass SourceCharacterGhostOpaque
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryAnimatedGhostOpaquePS;
#else
        PixelShader = NULL;
#endif
    }
    // Appended index17: same solid silhouette; packed diffuse alpha is not a mask.
    pass SourceCharacterGhostOpaqueShadow
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectSourceModelVS;
        GeometryShader = NULL;
        PixelShader = NULL;
    }


    // Appended combat hover passes preserve every existing pass index.
    pass CombatHoverOutline
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = CombatHoverVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_COMBAT_HOVER();
#else
        PixelShader = NULL;
#endif
    }
    pass CombatHoverOutlineForward
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = CombatHoverVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_COMBAT_HOVER_FORWARD();
#else
        PixelShader = NULL;
#endif
    }
    // Appended 20/21 keep every existing material/cue/ghost pass index stable.
    pass CombatHoverMask
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_CombatHoverMask, g_CombatHoverStencilReference);
        SetBlendState(BS_CombatHoverMask, float4(0,0,0,0), 0xffffffff);
        VertexShader = compile vs_5_0 VS_MAIN();
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_COMBAT_HOVER_MASK();
#else
        PixelShader = NULL;
#endif
    }
    pass CombatHoverSilhouette
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Surface"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 1
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_CombatHoverOutside, 128);
        SetBlendState(BS_Default, float4(0,0,0,0), 0xffffffff);
        VertexShader = compile vs_5_0 VS_MAIN();

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        GeometryShader = compile gs_5_0 GS_COMBAT_HOVER_SILHOUETTE();
#else
        GeometryShader = NULL;
#endif

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_COMBAT_HOVER_SILHOUETTE();
#else
        PixelShader = NULL;
#endif
    }
}
