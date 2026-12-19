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
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshPS;
#else
        PixelShader = NULL;
#endif
    }
    pass MirroredPass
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
        SetRasterizerState(RS_Cull_CW);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshPS;
#else
        PixelShader = NULL;
#endif
    }
    pass TwoSidedOpaquePass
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
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshPS;
#else
        PixelShader = NULL;
#endif
    }
    pass AlphaBackPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Forward"; string ShaderLeafSelector = "g_SourceCharacterProgram"; string ShaderLeafRanges = "33-33=Forward033;34-34=Forward034;35-35=Forward035;36-36=Forward036;37-37=Forward037;38-38=Forward038;39-39=Forward039;40-40=Forward040;41-41=Forward041;42-42=Forward042;43-43=Forward043;44-44=Forward044;45-45=Forward045;46-46=Forward046;47-47=Forward047;48-48=Forward048;49-49=Forward049;50-50=Forward050;51-51=Forward051;52-52=Forward052;53-53=Forward053;54-54=Forward054;55-55=Forward055;56-56=Forward056;57-57=Forward057;58-58=Forward058;59-59=Forward059;60-60=Forward060;61-61=Forward061;62-62=Forward062;63-63=Forward063;65-65=Forward065;209-209=Forward209"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshAlphaPS;
#else
        PixelShader = NULL;
#endif
    }
    pass AlphaFrontPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Forward"; string ShaderLeafSelector = "g_SourceCharacterProgram"; string ShaderLeafRanges = "33-33=Forward033;34-34=Forward034;35-35=Forward035;36-36=Forward036;37-37=Forward037;38-38=Forward038;39-39=Forward039;40-40=Forward040;41-41=Forward041;42-42=Forward042;43-43=Forward043;44-44=Forward044;45-45=Forward045;46-46=Forward046;47-47=Forward047;48-48=Forward048;49-49=Forward049;50-50=Forward050;51-51=Forward051;52-52=Forward052;53-53=Forward053;54-54=Forward054;55-55=Forward055;56-56=Forward056;57-57=Forward057;58-58=Forward058;59-59=Forward059;60-60=Forward060;61-61=Forward061;62-62=Forward062;63-63=Forward063;65-65=Forward065;209-209=Forward209"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_CW);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshAlphaPS;
#else
        PixelShader = NULL;
#endif
    }
    pass AlphaTwoSidedPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Forward"; string ShaderLeafSelector = "g_SourceCharacterProgram"; string ShaderLeafRanges = "33-33=Forward033;34-34=Forward034;35-35=Forward035;36-36=Forward036;37-37=Forward037;38-38=Forward038;39-39=Forward039;40-40=Forward040;41-41=Forward041;42-42=Forward042;43-43=Forward043;44-44=Forward044;45-45=Forward045;46-46=Forward046;47-47=Forward047;48-48=Forward048;49-49=Forward049;50-50=Forward050;51-51=Forward051;52-52=Forward052;53-53=Forward053;54-54=Forward054;55-55=Forward055;56-56=Forward056;57-57=Forward057;58-58=Forward058;59-59=Forward059;60-60=Forward060;61-61=Forward061;62-62=Forward062;63-63=Forward063;65-65=Forward065;209-209=Forward209"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshAlphaPS;
#else
        PixelShader = NULL;
#endif
    }
    pass SkyBackPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Forward"; string ShaderLeafSelector = "g_SourceCharacterProgram"; string ShaderLeafRanges = "33-33=Forward033;34-34=Forward034;35-35=Forward035;36-36=Forward036;37-37=Forward037;38-38=Forward038;39-39=Forward039;40-40=Forward040;41-41=Forward041;42-42=Forward042;43-43=Forward043;44-44=Forward044;45-45=Forward045;46-46=Forward046;47-47=Forward047;48-48=Forward048;49-49=Forward049;50-50=Forward050;51-51=Forward051;52-52=Forward052;53-53=Forward053;54-54=Forward054;55-55=Forward055;56-56=Forward056;57-57=Forward057;58-58=Forward058;59-59=Forward059;60-60=Forward060;61-61=Forward061;62-62=Forward062;63-63=Forward063;65-65=Forward065;209-209=Forward209"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshSkyVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshSkyPS;
#else
        PixelShader = NULL;
#endif
    }
    pass SkyFrontPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Forward"; string ShaderLeafSelector = "g_SourceCharacterProgram"; string ShaderLeafRanges = "33-33=Forward033;34-34=Forward034;35-35=Forward035;36-36=Forward036;37-37=Forward037;38-38=Forward038;39-39=Forward039;40-40=Forward040;41-41=Forward041;42-42=Forward042;43-43=Forward043;44-44=Forward044;45-45=Forward045;46-46=Forward046;47-47=Forward047;48-48=Forward048;49-49=Forward049;50-50=Forward050;51-51=Forward051;52-52=Forward052;53-53=Forward053;54-54=Forward054;55-55=Forward055;56-56=Forward056;57-57=Forward057;58-58=Forward058;59-59=Forward059;60-60=Forward060;61-61=Forward061;62-62=Forward062;63-63=Forward063;65-65=Forward065;209-209=Forward209"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_CW);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshSkyVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshSkyPS;
#else
        PixelShader = NULL;
#endif
    }
    pass SkyTwoSidedPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Forward"; string ShaderLeafSelector = "g_SourceCharacterProgram"; string ShaderLeafRanges = "33-33=Forward033;34-34=Forward034;35-35=Forward035;36-36=Forward036;37-37=Forward037;38-38=Forward038;39-39=Forward039;40-40=Forward040;41-41=Forward041;42-42=Forward042;43-43=Forward043;44-44=Forward044;45-45=Forward045;46-46=Forward046;47-47=Forward047;48-48=Forward048;49-49=Forward049;50-50=Forward050;51-51=Forward051;52-52=Forward052;53-53=Forward053;54-54=Forward054;55-55=Forward055;56-56=Forward056;57-57=Forward057;58-58=Forward058;59-59=Forward059;60-60=Forward060;61-61=Forward061;62-62=Forward062;63-63=Forward063;65-65=Forward065;209-209=Forward209"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshSkyVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshSkyPS;
#else
        PixelShader = NULL;
#endif
    }
    pass AdditiveBackPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Forward"; string ShaderLeafSelector = "g_SourceCharacterProgram"; string ShaderLeafRanges = "33-33=Forward033;34-34=Forward034;35-35=Forward035;36-36=Forward036;37-37=Forward037;38-38=Forward038;39-39=Forward039;40-40=Forward040;41-41=Forward041;42-42=Forward042;43-43=Forward043;44-44=Forward044;45-45=Forward045;46-46=Forward046;47-47=Forward047;48-48=Forward048;49-49=Forward049;50-50=Forward050;51-51=Forward051;52-52=Forward052;53-53=Forward053;54-54=Forward054;55-55=Forward055;56-56=Forward056;57-57=Forward057;58-58=Forward058;59-59=Forward059;60-60=Forward060;61-61=Forward061;62-62=Forward062;63-63=Forward063;65-65=Forward065;209-209=Forward209"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_Additive, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshAlphaPS;
#else
        PixelShader = NULL;
#endif
    }
    pass AdditiveFrontPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Forward"; string ShaderLeafSelector = "g_SourceCharacterProgram"; string ShaderLeafRanges = "33-33=Forward033;34-34=Forward034;35-35=Forward035;36-36=Forward036;37-37=Forward037;38-38=Forward038;39-39=Forward039;40-40=Forward040;41-41=Forward041;42-42=Forward042;43-43=Forward043;44-44=Forward044;45-45=Forward045;46-46=Forward046;47-47=Forward047;48-48=Forward048;49-49=Forward049;50-50=Forward050;51-51=Forward051;52-52=Forward052;53-53=Forward053;54-54=Forward054;55-55=Forward055;56-56=Forward056;57-57=Forward057;58-58=Forward058;59-59=Forward059;60-60=Forward060;61-61=Forward061;62-62=Forward062;63-63=Forward063;65-65=Forward065;209-209=Forward209"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_CW);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_Additive, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshAlphaPS;
#else
        PixelShader = NULL;
#endif
    }
    pass AdditiveTwoSidedPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Forward"; string ShaderLeafSelector = "g_SourceCharacterProgram"; string ShaderLeafRanges = "33-33=Forward033;34-34=Forward034;35-35=Forward035;36-36=Forward036;37-37=Forward037;38-38=Forward038;39-39=Forward039;40-40=Forward040;41-41=Forward041;42-42=Forward042;43-43=Forward043;44-44=Forward044;45-45=Forward045;46-46=Forward046;47-47=Forward047;48-48=Forward048;49-49=Forward049;50-50=Forward050;51-51=Forward051;52-52=Forward052;53-53=Forward053;54-54=Forward054;55-55=Forward055;56-56=Forward056;57-57=Forward057;58-58=Forward058;59-59=Forward059;60-60=Forward060;61-61=Forward061;62-62=Forward062;63-63=Forward063;65-65=Forward065;209-209=Forward209"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 2
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_Additive, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 2) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshAlphaPS;
#else
        PixelShader = NULL;
#endif
    }
    pass ShadowBackPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 4) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshShadowPS;
#else
        PixelShader = NULL;
#endif
    }
    pass ShadowFrontPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_CW);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 4) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshShadowPS;
#else
        PixelShader = NULL;
#endif
    }
    pass ShadowTwoSidedPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 4) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshShadowPS;
#else
        PixelShader = NULL;
#endif
    }
    pass WaterBackPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Water"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshWaterPS;
#else
        PixelShader = NULL;
#endif
    }
    pass WaterFrontPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Water"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_CW);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshWaterPS;
#else
        PixelShader = NULL;
#endif
    }
    pass WaterTwoSidedPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Water"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 3
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 3) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshWaterPS;
#else
        PixelShader = NULL;
#endif
    }
    pass DeferredEmissiveOverlayPass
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
        SetRasterizerState(RS_DeferredEmissiveOverlay);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_DeferredEmissiveOverlay,
            float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_DEFERRED_EMISSIVE_OVERLAY();
#else
        PixelShader = NULL;
#endif
    }

    /* Index 19: character info window portrait (see CCharacterInfoWindowView). Appended last so
       every existing pass index above stays where its consumers expect it. */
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
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = compile ps_5_0 PS_MAIN_SCREEN_CUTIN();
#else
        PixelShader = NULL;
#endif
    }

    // Appended 20-22: no opacity discard, texture input or source vertex displacement.
    pass OpaqueShadowBackPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshShadowOpaqueVS;
        GeometryShader = NULL;
        PixelShader = NULL;
    }
    pass OpaqueShadowFrontPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_CW);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshShadowOpaqueVS;
        GeometryShader = NULL;
        PixelShader = NULL;
    }
    pass OpaqueShadowTwoSidedPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 0; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 0; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshShadowOpaqueVS;
        GeometryShader = NULL;
        PixelShader = NULL;
    }
    // Index 23: same bounded pose history for socketed live equipment.
    pass ChargeAfterimage
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 4)
        PixelShader = ChargeAfterimagePS;
#else
        PixelShader = NULL;
#endif
    }
    // Index 24: native alpha materials on socketed equipment.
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
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 1) || SOURCE_CHARACTER_PROGRAM_GROUP != 0
        PixelShader = BinaryMeshSourceTranslucentPS;
#else
        PixelShader = NULL;
#endif
    }
    // Appended 25..27: opt-in transparent gameplay surfaces, color MRT = PickPos only.
    pass PickingBackPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 4)
        PixelShader = BinaryMeshPickingPS;
#else
        PixelShader = NULL;
#endif
    }
    pass PickingFrontPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_CW);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 4)
        PixelShader = BinaryMeshPickingPS;
#else
        PixelShader = NULL;
#endif
    }
    pass PickingTwoSidedPass
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 0
    < int ProgramVariantPass = 1; string ShaderLeaf = "Utility"; >
#elif SOURCE_CHARACTER_PROGRAM_GROUP != 0
    < int ProgramVariantPass = 2; >
#elif RENDER_PASS_LEAF == 4
    < int ProgramVariantPass = 1; >
#else
    < int ProgramVariantPass = 2; >
#endif
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = BinaryMeshVS;
        GeometryShader = NULL;

#if (SOURCE_CHARACTER_PROGRAM_GROUP == 0 && RENDER_PASS_LEAF == 4)
        PixelShader = BinaryMeshPickingPS;
#else
        PixelShader = NULL;
#endif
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
}
