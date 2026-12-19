// RenderingBenchmark.cpp의 기존 세션/JSON helper 뒤에서 포함한다.
// Workbench는 셰이더 입력만 소유한다. 표면의 texture sample이나 GPU 출력색을
// CPU 상수로 추정하지 않으며, 변경은 ProfileService의 다음 완성 프레임에서 반영한다.

// RenderingBenchmark_MathLab.inl의 CRenderingBenchmark::Render_MathLab에서 field 값을 읽는다.
struct MATH_LAB_PARAMETER final
{
	Client::RENDERING_EXPERIMENT_FIELD field;
	const char* domain;
	const char* label;
	const char* symbol;
	const char* formula;
	const char* consumer;
	const char* scope;
};

static constexpr MATH_LAB_PARAMETER MathLabParameters[] = {
	{ExperimentField::PBR_DIFFUSE,
	 "PBR",
	 "PBR / 직접 확산",
	 "g_MapPBRContributionScale.x",
	 "Shade = light.diffuse * attenuation * (diffuseWeight * directShadow * gain + ambient); diffuseWeight = (1-metallic)*(1-F)*NoL",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_MapPBRLight.hlsli; Evaluate_MapSourcePBRDirect.hlsli",
	 "MapPBR 직접 확산만 조절합니다. 같은 식의 ambient와 native 캐릭터 조명은 별도입니다."},
	{ExperimentField::PBR_SPECULAR,
	 "BRDF",
	 "BRDF / 직접 반사",
	 "g_MapPBRContributionScale.y",
	 "Specular = light.diffuse * specularContribution * attenuation * directShadow * gain; specularContribution = F * cappedPeak * NoL * PI",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_MapPBRLight.hlsli; Evaluate_MapSourcePBRDirect.hlsli",
	 "MapPBR 직접 반사 결과의 배율입니다. F0나 GGX 분포식 자체를 변경하지 않습니다."},
	{ExperimentField::PBR_BAKED,
	 "GI",
	 "GI / 간접 확산",
	 "g_MapPBRContributionScale.z",
	 "indirectResult = (indirect + ambient) * gain; native mode: indirect *= MapSourcePBRSHColor(worldNormal)",
	 "Client/Bin/ShaderFiles/Shader_MapMaterialSurface.hlsli::EvaluateMapSourceIndirectLighting",
	 "MapPBR의 RNM·SH·hemisphere·ambient 간접 확산 합계입니다. SH 계수 하나의 실험은 아닙니다."},
	{ExperimentField::PBR_ENVIRONMENT,
	 "IBL",
	 "IBL / 환경 반사",
	 "g_MapPBRContributionScale.w",
	 "environmentSpecular = environment * specularIrradiance * reflectionBRDF * MapSourceAOMultiBounce(specularAO, F0Luminance) * gain",
	 "Client/Bin/ShaderFiles/Shader_MapMaterialSurface.hlsli::EvaluateMapSourceIndirectLighting",
	 "cube와 BRDF lookup이 연결된 MapPBR 환경 반사입니다. SSR와 native 캐릭터는 별도입니다."},
	{ExperimentField::PBR_CUBE,
	 "SH",
	 "SH / 프로젝트 환경 확산",
	 "g_CubeDiffuseIntensity <- profileIntensity * rotationIntensity.z * gain",
	 "cubeDiffuse = albedo*(1-metallic)*(1-F0)*AO*Evaluate_CubeDiffuseIrradiance(N); sourceIndirect ON => intensity=0",
	 "Engine/Private/Renderer.cpp::Render_Combined; Shader_Deferred/Resolve_MapCubeDiffuse.hlsli; Evaluate_CubeDiffuseIrradiance.hlsli",
	 "기존 project SH 확산 배율입니다. source indirect OFF와 유효한 scene cube·강도가 필요합니다."},
	{ExperimentField::NORMAL_STRENGTH,
	 "Surface",
	 "Surface / 법선 강도",
	 "g_MapPBRDiagnosticParameters.x",
	 "tangentNormal = normalize(float3((rawXY*normalIntensity + detailXY*detailIntensity)*vertexAlpha*max(gain,0), rawZ))",
	 "Client/Bin/ShaderFiles/Shader_MapMaterialSurface.hlsli::EvaluateMapPBRSurface",
	 "MapPBR tangent normal의 XY 배율입니다. 실제 normal texture와 TBN은 유지합니다."},
	{ExperimentField::ROUGHNESS_OFFSET,
	 "BRDF",
	 "BRDF / 거칠기 보정",
	 "g_MapPBRDiagnosticParameters.y",
	 "roughness = saturate(max(minimumRoughness, SafePow(ORM.g*clamp(intensity,0,100),power)) + offset); alpha=roughness^2; D uses alpha^2",
	 "Client/Bin/ShaderFiles/Shader_MapMaterialSurface.hlsli::EvaluateMapPBRSurface; Engine/Bin/ShaderFiles/Shader_Deferred/Evaluate_MapSourcePBRDirect.hlsli",
	 "MapPBR roughness 계산 뒤 보정값입니다. 직접 BRDF와 환경 lookup/mip에 함께 전달됩니다."},
	{ExperimentField::SOURCE_PBR_INDIRECT,
	 "SH / IBL",
	 "SH / IBL / 원본 간접광 경로",
	 "g_UseSourcePBRIndirect; g_HasEnvironmentCube",
	 "sourceIndirect = material.hasSourceIndirect && scene.bUseSourcePBRIndirect; hasEnvironment = material.hasEnvironmentCube && (legacyEnabled || sourceIndirect)",
	 "Client/Private/MapAssetRenderUtils.cpp::Bind_Material; Engine/Private/Material.cpp::Bind_SurfaceLighting",
	 "지원 MapPBR의 원본 SH·BRDF·cube 입력 경로를 바꿉니다. OFF는 전체 GI 제거가 아닙니다."}};

// 기록 한 개만 쓴다. 명시적 저장 버튼만 호출하며 기존 캡처와 같은 임시 파일→
// 비덮어쓰기 rename으로 실패 시 기존 파일을 보존한다. 관찰은 사용자 진술로 구분한다.
// 대표 호출 위치 · CRenderingBenchmark::Render_MathLab
static bool SaveMathLabRecord(const std::filesystem::path& path, const std::string& json, std::string& error)
{
	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);
	if (ec)
	{
		error = ec.message();
		return false;
	}
	auto temporary = path;
	temporary += L".tmp";
	std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
	if (!stream)
	{
		error = "기록 파일을 열 수 없습니다.";
		return false;
	}
	stream << json;
	stream.close();
	if (!stream)
	{
		std::filesystem::remove(temporary, ec);
		error = "기록 쓰기에 실패했습니다.";
		return false;
	}
	// 판단 1. 새 기록을 임시 파일에 쓴 뒤 교체 단계까지 성공해야 원래 경로를 새 저장본으로 사용할 수 있다.
	if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH))
	{
		const auto code = GetLastError();
		std::filesystem::remove(temporary, ec);
		error = "기록 확정 실패 (Win32 " + std::to_string(code) + "). 기존 기록을 보존했습니다.";
		return false;
	}
	return true;
}

void Client::CRenderingBenchmark::Render_MathLab(CRenderingProfileService& profiles)
{
	auto& game = Engine::CGameInstance::Get();
	Update_RestorationPreview(profiles, true);
	ImGui::PushID("ShaderMathLab");
	ImGui::SeparatorText("셰이더 계산 실험");

	// 목록 탐색은 입력을 바꾸지 않는다. 하나의 세션에서 변수 하나만 비교하여
	// 영상의 A/B와 기록의 domain·입력·소비 수식을 같은 기준으로 묶는다.
	m_iMathLabParameter = std::clamp(m_iMathLabParameter, 0, static_cast<int>(std::size(MathLabParameters)) - 1);
	ImGui::BeginDisabled(m_bExperimentActive || m_bCapturing || m_bSequence || m_bSweep);
	// 판단 1. ‘입력’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("입력", MathLabParameters[m_iMathLabParameter].label))
	{
		for (int i = 0; i < static_cast<int>(std::size(MathLabParameters)); ++i)
		{
			if (ImGui::Selectable(MathLabParameters[i].label, m_iMathLabParameter == i))
			{
				m_iMathLabParameter = i;
			}
		}
		ImGui::EndCombo();
	}
	ImGui::EndDisabled();
	const auto& parameter = MathLabParameters[m_iMathLabParameter];
	const auto index = static_cast<size_t>(parameter.field);
	const auto bit = RenderingExperimentBit(parameter.field);
	const auto& field = CRenderingProfileService::Experiment_Fields()[index];
	const auto& environment = game.Get_RenderEnvironment();
	const bool cubeUnavailable = parameter.field == ExperimentField::PBR_CUBE &&
								 (environment.bUseSourcePBRIndirect || !environment.pCube ||
								  environment.fDiffuseIntensity <= 0.f || environment.vRotationIntensity.z <= 0.f);
	const bool sourceUnavailable = !game.Get_MaterialRenderSettings().bUseSourceMaterials;
	auto bindings = CMapAssetRenderUtils::Get_RecentSurfaceBindings();
	bindings.erase(
		std::remove_if(
			bindings.begin(),
			bindings.end(),
			[](const auto& row)
			{
				return row.activeProgram != 3u && row.activeProgram != 4u;
			}),
		bindings.end());

	if (!m_bExperimentActive)
	{
		ImGui::BeginDisabled(m_bCapturing || m_bSequence || m_bSweep || sourceUnavailable || cubeUnavailable);
		if (ImGui::Button("현재 입력을 A로 시작"))
		{
			if (Start_SessionExperiment(profiles))
			{
				m_strMathLabExperimentId = m_strExperimentId;
				m_iPresentationStage = -1;
				m_MathLabEntryConditions.clear();
				m_strMathLabEntryFingerprint = Current_Conditions(bit, &m_MathLabEntryConditions);
				m_MathLabObservation.fill(0);
				m_strMathLabSaveStatus.clear();
				m_bKeepMathLabHidden = false;
			}
			else
			{
				m_strMathLabSaveStatus = "시작 실패: " + m_strStatus;
			}
		}
		ImGui::EndDisabled();
	}
	const bool owned = m_bExperimentActive && m_strMathLabExperimentId == m_strExperimentId && m_iPreparedRecipe < 0 &&
					   m_iPresentationStage < 0 && !m_bOptimizationSession && !(Experiment_FieldMask() & ~bit) &&
					   !(Experiment_BaselineMask());
	if (m_bExperimentActive && !owned)
	{
		ImGui::TextDisabled("기존 비교를 종료한 뒤 이 입력으로 시작하세요.");
		if (ImGui::Button("기존 비교 종료"))
		{
			End_Experiment();
		}
	}
	if (sourceUnavailable)
	{
		ImGui::TextDisabled("원본 재질이 꺼져 있어 MapPBR 입력 비교를 시작할 수 없습니다.");
	}
	if (cubeUnavailable)
	{
		ImGui::TextDisabled("현재 장면에서 프로젝트 SH 확산 입력이 비활성입니다.");
	}
	ImGui::TextWrapped("%s", parameter.scope);

	if (owned)
	{
		const bool busy = m_bCapturing || m_bSequence || m_bSweep;
		ImGui::BeginDisabled(busy);
		ImGui::Text("A %.5g", m_ExperimentA.values[index]);
		auto candidate = m_ExperimentA;
		candidate.values[index] = m_ExperimentB.values[index];
		bool changed = false;
		if (field.boolean)
		{
			bool value = candidate.values[index] != 0.;
			if (ImGui::Checkbox("B 원본 경로", &value))
			{
				candidate.values[index] = value ? 1. : 0.;
				changed = true;
			}
		}
		else
		{
			float value = static_cast<float>(candidate.values[index]);
			if (ImGui::SliderFloat(
					"B",
					&value,
					static_cast<float>(field.minimum),
					static_cast<float>(field.maximum),
					"%.4f",
					ImGuiSliderFlags_AlwaysClamp))
			{
				candidate.values[index] = value;
				changed = true;
			}
		}
		if (changed && Apply_ComparisonPair(m_ExperimentA, candidate))
		{
			Reset_ComparisonRows();
		}
		if (ImGui::Button("A 적용"))
		{
			Apply_ExperimentVariant(false);
		}
		ImGui::SameLine();
		if (ImGui::Button("B 적용"))
		{
			Apply_ExperimentVariant(true);
		}
		ImGui::SameLine();
		if (ImGui::Button("종료·복귀"))
		{
			End_Experiment();
		}
		ImGui::Checkbox("촬영 중 창을 숨겨도 현재 입력 유지", &m_bKeepMathLabHidden);
		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"명시적으로 선택한 동안 F1/창 숨김 뒤에도 이 세션 입력을 유지합니다. 종료·복귀 또는 장면 소유권 변경 시 해제합니다.");
		}
		ImGui::EndDisabled();
		if (!m_bExperimentActive)
		{
			ImGui::PopID();
			return;
		}

		const auto applied = CRenderingProfileService::Read_ExperimentValues();
		const double target = m_bVariantB ? m_ExperimentB.values[index] : m_ExperimentA.values[index];
		const bool appliedReady = std::abs(applied.values[index] - target) <= 0.000001 * (1. + std::abs(target));
		ImGui::Text(
			"%s %s  |  실효 입력 %.5g",
			m_bVariantB ? "B" : "A",
			appliedReady ? "적용" : "반영 대기",
			applied.values[index]);
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Live: 다음 완성 프레임의 GPU 상수를 갱신합니다. shader 소스 재컴파일이나 픽셀 readback은 아닙니다.");
		}
		ImGui::InputText("화면 관찰", m_MathLabObservation.data(), m_MathLabObservation.size());
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("사용자가 영상에서 본 변화입니다. 자동으로 측정한 픽셀 결과와 구분해 저장합니다.");
		}
		ImGui::BeginDisabled(busy || !appliedReady);
		if (ImGui::Button("실험 기록 저장"))
		{
			std::map<string, string> currentConditions;
			const auto currentFingerprint = Current_Conditions(bit, &currentConditions);
			const auto conditionChanges = ChangedConditionFields(m_MathLabEntryConditions, currentConditions);
			const auto jsonString = [](const string& value)
			{
				return "\"" + Escape_Json(value) + "\"";
			};
			const auto writeMap = [&](std::ostream& stream, const auto& values)
			{
				stream << '{';
				bool comma = false;
				for (const auto& [key, value] : values)
				{
					if (comma)
					{
						stream << ',';
					}
					comma = true;
					stream << jsonString(key) << ':' << jsonString(value);
				}
				stream << '}';
			};
			std::ostringstream json;
			json.imbue(std::locale::classic());
			json << std::setprecision(17);
			json
				<< "{\n\"schema\":\"LostArkShaderInputExperiment.v1\",\n"
				<< "\"timestamp\":" << jsonString(Now_Timestamp()) << ",\n"
				<< "\"experimentId\":" << jsonString(m_strExperimentId) << ",\n"
				<< "\"domain\":" << jsonString(parameter.domain) << ",\n"
				<< "\"parameter\":" << jsonString(field.id) << ",\n"
				<< "\"shaderSymbol\":" << jsonString(parameter.symbol) << ",\n"
				<< "\"formula\":" << jsonString(parameter.formula) << ",\n"
				<< "\"consumer\":" << jsonString(parameter.consumer) << ",\n"
				<< "\"scope\":" << jsonString(parameter.scope) << ",\n"
				<< "\"inputA\":" << m_ExperimentA.values[index] << ",\"inputB\":" << m_ExperimentB.values[index]
				<< ",\"inputDelta\":" << m_ExperimentB.values[index] - m_ExperimentA.values[index] << ",\n"
				<< "\"selectedVariant\":" << jsonString(m_bVariantB ? "B" : "A")
				<< ",\"effectiveInput\":" << applied.values[index] << ",\n"
				<< "\"variantEvidence\":\"A is the entry effective input; B is the staged candidate. effectiveInput confirms only the selected variant at record time.\",\n"
				<< "\"sceneProfile\":" << jsonString(profiles.Get_ActiveProfileId())
				<< ",\"region\":" << jsonString(profiles.Get_AppliedEnvironmentRegionId()) << ",\n"
				<< "\"classIdentity\":null,\"classIdentityStatus\":\"not_sampled; material bindings are not character identity\",\n"
				<< "\"entryConditionFingerprint\":" << jsonString(m_strMathLabEntryFingerprint) << ",\n"
				<< "\"recordConditionFingerprint\":" << jsonString(currentFingerprint) << ",\n"
				<< "\"commonConditionsUnchanged\":" << (conditionChanges.empty() ? "true" : "false")
				<< ",\n\"entryConditions\":";
			writeMap(json, m_MathLabEntryConditions);
			json << ",\n\"recordConditions\":";
			writeMap(json, currentConditions);
			json << ",\n\"conditionChanges\":";
			writeMap(json, conditionChanges);
			json << ",\n\"recentSuccessfulBindings\":[";
			for (size_t i = 0; i < bindings.size(); ++i)
			{
				const auto& row = bindings[i];
				if (i)
				{
					json << ',';
				}
				json << "{\"assetId\":" << jsonString(row.assetId)
					 << ",\"materialName\":" << jsonString(row.materialName) << ",\"program\":" << row.activeProgram
					 << ",\"lastSeenTickMs\":" << row.lastSeenTickMs
					 << ",\"hasSourceIndirect\":" << (row.surface.hasSourceIndirect ? "true" : "false")
					 << ",\"hasEnvironmentCube\":" << (row.surface.hasEnvironmentCube ? "true" : "false") << '}';
			}
			json
				<< "],\n\"bindingCoverage\":\"up to 32 recent successful map bindings; not visible pixel coverage\",\n"
				<< "\"userObservation\":" << jsonString(m_MathLabObservation.data()) << ",\n"
				<< "\"observationSource\":\"user-authored; not an automated visual verdict\",\n"
				<< "\"gpuMilliseconds\":null,\"pixelOutput\":null,\"measurementStatus\":\"not_measured\",\n"
				<< "\"resultBoundary\":\"Shader inputs and CPU binding records only. No pixel value, contribution percentage, image capture or performance conclusion.\"\n}\n";
			const auto unique = Make_DefaultPath();
			const auto path = unique.parent_path() / (L"mathlab_" + unique.filename().wstring());
			string error;
			m_strMathLabSaveStatus =
				SaveMathLabRecord(path, json.str(), error) ? "기록 저장: " + path.string() : "기록 실패: " + error;
		}
		ImGui::EndDisabled();
	}

	if (!m_strMathLabSaveStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strMathLabSaveStatus.c_str());
	}
	if (ImGui::CollapsingHeader("계산과 적용 근거"))
	{
		ImGui::TextWrapped("입력: %s", parameter.symbol);
		ImGui::TextWrapped("식: %s", parameter.formula);
		ImGui::TextWrapped("소비자: %s", parameter.consumer);
		ImGui::TextWrapped(
			"최근 성공 MapPBR binding %zu개. 실제 픽셀·기여율·GPU 시간은 측정하지 않습니다.",
			bindings.size());
		ImGui::TextWrapped(
			"수치는 shader 입력입니다. texture·N·V·L·AO에 따라 결과가 달라지며 배율 0도 해당 pass의 생략을 뜻하지 않습니다.");
		if (bindings.empty())
		{
			ImGui::TextDisabled("이 창을 연 뒤 수집된 MapPBR 입력이 없습니다. 화면 변화가 있다는 근거가 아닙니다.");
		}
		for (const auto& row : bindings)
		{
			const auto key = row.assetId + "|" + row.materialName;
			ImGui::PushID(key.c_str());
			if (ImGui::TreeNode("surface", "%s", row.materialName.c_str()))
			{
				const auto& surface = row.surface;
				ImGui::TextWrapped("%s | program %u", row.assetId.c_str(), row.activeProgram);
				ImGui::Text(
					"F0 dielectric input: 0.08 * saturate(%.5g) = %.5g",
					surface.specularPBRIntensity,
					.08 * std::clamp(static_cast<double>(surface.specularPBRIntensity), 0., 1.));
				ImGui::TextDisabled("금속 픽셀의 F0는 albedo로 보간됩니다. 위 값은 픽셀 F0가 아닙니다.");
				ImGui::Text(
					"roughness intensity %.5g | power %.5g | min %.5g",
					surface.roughnessIntensity,
					surface.roughnessPower,
					surface.minimumRoughness);
				if (surface.hasSourceIndirect && ImGui::TreeNode("Native SH 입력 (읽기 전용)"))
				{
					for (size_t i = 0; i < surface.sourceIndirectSH.size(); ++i)
					{
						const auto& sh = surface.sourceIndirectSH[i];
						ImGui::Text("SH[%zu] %.5g %.5g %.5g %.5g", i, sh.x, sh.y, sh.z, sh.w);
					}
					ImGui::TreePop();
				}
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
	}
	if (!m_strStatus.empty() && owned)
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}
	ImGui::PopID();
}

// 행별 도메인 입력은 기존 수식 실험의 PBR metadata와 같은 shader 소비 근거를 사용한다.
// 범위/step/boolean은 CRenderingProfileService::Experiment_Fields()가 정본이다.

static constexpr MATH_LAB_PARAMETER QuickShaderParameters[] = {
	{ExperimentField::SOURCE_MATERIALS,
	 "Material",
	 "원본 재질 경로",
	 "MATERIAL_RENDER_SETTINGS::bUseSourceMaterials",
	 "activeProgram = useSourceMaterials ? recoveredSourceProgram : supportedFallbackProgram",
	 "Client/Private/MapAssetRenderUtils.cpp::Bind_Material",
	 "지원 표면의 실제 program을 선택합니다. 아래 PBR 수치는 source MapPBR에만 연결됩니다."},
	{ExperimentField::SSAO_ENABLED,
	 "AO",
	 "SSAO 실행",
	 "g_iSSAOEnabled; CRenderer::Render_SSAO",
	 "enabled ? bilateralBlur(rawAO) : 1; indirectLighting *= AO",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_AmbientOcclusion.hlsli; PS_MAIN_COMBINED.hlsli",
	 "AO 패스와 수신면 차폐를 선택합니다. 재질 ORM AO 및 모든 간접광 제거와 다릅니다."},
	{ExperimentField::SSAO_RADIUS,
	 "AO",
	 "반경 (m)",
	 "g_fSSAORadius",
	 "radiusPx = clamp(radius*projectionY*0.5/(viewZ*texelY),1,64); rangeWeight = saturate(1-distance/radius)",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Evaluate_SSAORaw.hlsli; Evaluate_HorizonAO.hlsli",
	 "SSAO/Horizon 공용 반경입니다. bias < radius <= fade를 만족해야 합니다."},
	{ExperimentField::SSAO_BIAS,
	 "AO",
	 "표면 바이어스 (m)",
	 "g_fSSAOBias",
	 "SSAO: saturate((dot(N,delta)-bias)/distance); Horizon: max(0,dot(delta,view)/distance-tangentSin-bias/radius)",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Evaluate_SSAORaw.hlsli; Evaluate_HorizonAO.hlsli",
	 "동일 평면의 자기 가림을 제한하는 거리 입력입니다. 반경보다 작아야 합니다."},
	{ExperimentField::SSAO_INTENSITY,
	 "AO",
	 "차폐 강도",
	 "g_fSSAOIntensity",
	 "AO = pow(saturate(1-normalizedOcclusion*intensity),power)",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Evaluate_SSAORaw.hlsli; Evaluate_HorizonAO.hlsli",
	 "SSAO/Horizon 공용 차폐 강도입니다. 0은 AO 패스 OFF와 다릅니다."},
	{ExperimentField::SSAO_POWER,
	 "AO",
	 "차폐 지수",
	 "g_fSSAOPower",
	 "AO = pow(saturate(1-normalizedOcclusion*intensity),power)",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Evaluate_SSAORaw.hlsli; Evaluate_HorizonAO.hlsli",
	 "계산된 차폐의 곡선을 조절합니다. 샘플 수를 변경하지 않습니다."},
	{ExperimentField::SSAO_FADE,
	 "AO",
	 "소멸 거리 (m)",
	 "g_fSSAODistanceFade",
	 "start=max(fade*0.65,radius); AO=lerp(AO,1,saturate((viewZ-start)/max(fade-start,0.001)))",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Evaluate_SSAORaw.hlsli; Evaluate_HorizonAO.hlsli",
	 "카메라 view-space 깊이 기준 소멸 거리입니다. 반경 이상이어야 합니다."},
	{ExperimentField::SSAO_SAMPLES,
	 "AO",
	 "표본 / 방향 수",
	 "g_iSSAOSampleCount",
	 "SSAO: samples=N; Horizon: directions=N, distanceSteps=4; N in {4,8,12}",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/PS_MAIN_SSAO_RAW.hlsli; Evaluate_HorizonAO.hlsli",
	 "Horizon에서는 방향마다 4개 거리를 탐색합니다. 같은 숫자가 같은 작업량을 뜻하지 않습니다."},
	{ExperimentField::HORIZON_AO_ENABLED,
	 "AO",
	 "Horizon 경로",
	 "g_iHorizonAOEnabled",
	 "rawAO = horizonEnabled ? Evaluate_HorizonAO(input) : Evaluate_SSAORaw(input,N)",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/PS_MAIN_SSAO_RAW.hlsli",
	 "SSAO 실행이 필요합니다. 두 경로는 반경·bias·강도·지수·fade·blur 입력을 공유합니다."},
	{ExperimentField::SHADOW_ENABLED,
	 "Shadow",
	 "그림자 실행",
	 "SHADOW_SETTINGS::bEnabled; DEFERRED_LIGHT_INPUT::flags.z",
	 "enabled: render caster depth -> receiver depth compare; disabled: shadow=1",
	 "Engine/Private/Renderer.cpp; Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_DirectionalShadow.hlsli",
	 "방향광 shadow 생성/수신을 선택합니다. 원본 재질에 구워진 정적 shadow는 별도입니다."},
	{ExperimentField::SHADOW_STRENGTH,
	 "Shadow",
	 "그림자 강도",
	 "g_fShadowStrength",
	 "shadow = lerp(1,litSamples/(2*radius+1)^2,saturate(strength))",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_DirectionalShadow.hlsli",
	 "그림자 ON에서 조절합니다. 0은 caster pass를 끄지 않습니다."},
	{ExperimentField::PCF_RADIUS,
	 "Shadow",
	 "PCF 반경",
	 "g_iShadowPCFFilterRadius",
	 "samplePositions=(2*radius+1)^2; radius in {0,1,2} -> {1,9,25}",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_DirectionalShadow.hlsli; Resolve_DynamicBakedShadow.hlsli",
	 "수신면 필터입니다. dynamic-baked 경로는 위치마다 complete/static depth 두 개를 읽습니다."},
	{ExperimentField::BLOOM_ENABLED,
	 "Bloom",
	 "Bloom 실행",
	 "g_iBloomEnabled; CRenderer::Render_Bloom",
	 "sceneWithBloom = scene + (enabled ? filteredBloom : 0)*bloomTint",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_FinalLDR.hlsli",
	 "HDR 기여를 필터링한 뒤 tone 전에 합성합니다. 조명이나 GI를 추가하지 않습니다."},
	{ExperimentField::BLOOM_THRESHOLD,
	 "Bloom",
	 "밝기 임계값",
	 "g_fEffectBloomThreshold <- quality.fBloomThreshold",
	 "soft=clamp(brightness-threshold+knee,0,2*knee)^2/(4*knee+1e-5); bloom=HDR*max(brightness-threshold,soft)/max(brightness,1e-5)",
	 "Engine/Bin/ShaderFiles/Engine_Shader_Defines.hlsli::Extract_SceneBloom; Shader_Deferred/PS_MAIN_COMBINED.hlsli",
	 "현재 bright-pass는 SceneBloom 기여를 기록할 때 적용합니다. 후속 BloomExtract는 이미 추출된 입력을 복사합니다."},
	{ExperimentField::BLOOM_KNEE,
	 "Bloom",
	 "Soft knee",
	 "g_fEffectBloomSoftKnee <- quality.fBloomSoftKnee",
	 "soft=clamp(brightness-threshold+knee,0,2*knee)^2/(4*knee+1e-5)",
	 "Engine/Bin/ShaderFiles/Engine_Shader_Defines.hlsli::Extract_SceneBloom",
	 "임계값 주변 전환 폭입니다. threshold의 비율이 아닌 현재 shader의 절대 입력입니다."},
	{ExperimentField::BLOOM_INTENSITY,
	 "Bloom",
	 "Bloom 강도",
	 "g_fSceneBloomIntensity",
	 "sceneBloom = min(Extract_SceneBloom(HDR)*intensity,60000); explicitEffectOverride replaces scene intensity",
	 "Engine/Bin/ShaderFiles/Engine_Shader_Defines.hlsli::Write_SceneBloom; Shader_Deferred/PS_MAIN_COMBINED.hlsli",
	 "장면 기본 Bloom 배율입니다. 명시적인 Effect 문서별 override는 보존합니다."},
	{ExperimentField::BLOOM_SCATTER,
	 "Bloom",
	 "필터 확산",
	 "g_fBloomScatter",
	 "step=texelSize*direction*max(scatter,0.25); blur=sum(sample(uv+step*k)*GaussianWeight[k]), k=-4..4",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Blur_Bloom.hlsli",
	 "가로/세로 고정 9표본의 간격입니다. 표본 수나 GI 반경을 변경하지 않습니다."},
	{ExperimentField::FXAA_ENABLED,
	 "FXAA",
	 "FXAA 실행",
	 "g_iFXAAEnabled",
	 "if (!enabled || subpixel<=0) return center; otherwise edge-filter final LDR",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_FinalFXAA.hlsli",
	 "현재 세션의 명시적인 비교입니다. 저장된 Mario AA 선택을 변경하지 않습니다."},
	{ExperimentField::FXAA_BLEND,
	 "FXAA",
	 "Subpixel blend",
	 "g_fFXAASubpixel",
	 "output=lerp(center,edgeColor,saturate(subpixel))",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_FinalFXAA.hlsli",
	 "검출된 경계의 필터 기여입니다. MSAA 표본 수나 내부 해상도가 아닙니다."},
	{ExperimentField::FXAA_EDGE,
	 "FXAA",
	 "상대 경계 임계값",
	 "g_fFXAAEdgeThreshold",
	 "required=max(edgeMin,lumaMax*edge); if(lumaMax-lumaMin<required) return center",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_FinalFXAA.hlsli",
	 "주변 최대 휘도에 비례한 경계 조건입니다. 더 작으면 더 많은 대비가 필터 후보가 됩니다."},
	{ExperimentField::FXAA_EDGE_MIN,
	 "FXAA",
	 "최소 경계 임계값",
	 "g_fFXAAEdgeThresholdMin",
	 "required=max(edgeMin,lumaMax*edge); if(lumaMax-lumaMin<required) return center",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_FinalFXAA.hlsli",
	 "어두운 영역의 절대 휘도차 하한입니다."},
	{ExperimentField::EXPOSURE,
	 "Tone",
	 "노출 배율",
	 "g_fToneMapExposure",
	 "toneInput=Sanitize_HDR((scene+filteredBloom*bloomTint)*exposure)",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_FinalLDR.hlsli",
	 "source tone과 Hable 양쪽 입력에 적용되는 선형 배율입니다. EV 숫자가 아닙니다."},
	{ExperimentField::GAMMA,
	 "Tone",
	 "Hable gamma",
	 "g_fToneMapGamma",
	 "sourcePostProcess OFF: display=pow(saturate(Hable(HDR*exposure)/whiteScale),1/max(gamma,1))",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_FinalLDR.hlsli",
	 "Source tone ON은 이 식 전에 반환합니다. 그 상태에서는 gamma 변경이 화면에 반영되지 않습니다."},
	{ExperimentField::DESATURATION,
	 "Tone",
	 "Hable 탈색",
	 "g_fSceneDesaturation",
	 "sourcePostProcess OFF: display=lerp(display,dot(display,float3(0.299,0.587,0.114)),saturate(desaturation))",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_FinalLDR.hlsli",
	 "Hable 표시공간 탈색입니다. 원본 LUT grading의 탈색 계수나 LUT 강도가 아닙니다."},
	{ExperimentField::SOURCE_POST_PROCESS,
	 "Tone",
	 "Source tone + grading",
	 "g_iSourcePostProcessEnabled",
	 "ON: Sample_SourceGradingLut(Tonemap_SourceCustomizable(HDR*exposure)); OFF: Hable -> gamma -> desaturation",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Resolve_FinalLDR.hlsli; Tonemap_SourceCustomizable.hlsli",
	 "tone과 grading 묶음 경로 선택입니다. ON은 아래 Source tone 입력, OFF는 Hable gamma·탈색을 소비합니다."},
	{ExperimentField::SOURCE_TONE_SCALE,
	 "Tone",
	 "Source tone scale",
	 "SourcePostProcess.fToneScale -> g_vSourceToneCurve.xyzw",
	 "S=max(scale,1e-6); A=0.22/S; B=1/(range/(range+A)); C=sqrt(B*A/S)-A; rational=color/abs(color+A)*B; linearGamma=pow(color*S,1/2.2)",
	 "Engine/Private/Renderer.cpp::PackSourceToneCurve; Engine/Bin/ShaderFiles/Shader_Deferred/Tonemap_SourceCustomizable.hlsli",
	 "Source tone ON에서 곡선의 scale과 전환점을 함께 조절합니다. 노출 배율과 별도 입력이며 LUT·grading 저장값은 유지합니다."},
	{ExperimentField::SOURCE_TONE_RANGE,
	 "Tone",
	 "Source tone range",
	 "SourcePostProcess.fToneRange -> g_vSourceToneCurve.y/z",
	 "A=0.22/max(scale,1e-6); B=1/(range/(range+A)); C=sqrt(B*A/max(scale,1e-6))-A; rational=color/abs(color+A)*B; shoulder=saturate((color-C)*10000)",
	 "Engine/Private/Renderer.cpp::PackSourceToneCurve; Engine/Bin/ShaderFiles/Shader_Deferred/Tonemap_SourceCustomizable.hlsli",
	 "Source tone ON에서 rational branch의 배율과 shoulder 경계를 함께 조절합니다. 출력 nit나 HDR 디스플레이 범위가 아닙니다."},
	{ExperimentField::SOURCE_TONE_TOE,
	 "Tone",
	 "Source tone toe",
	 "g_fSourceToneToe",
	 "output=saturate(lerp(lerp(linearGamma,rational,shoulder),rational,saturate(toe))); color=max(HDR*exposure,0)",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/Tonemap_SourceCustomizable.hlsli; Resolve_FinalLDR.hlsli",
	 "Source tone ON에서 혼합 결과를 rational branch로 보간합니다. 0은 shoulder 혼합 유지, 1은 rational branch 선택입니다."},
	{ExperimentField::LUT_ENABLED,
	 "LUT",
	 "저작 LUT 입력",
	 "SourcePostProcess.LutLayers; g_SourceLutInputs; g_vSourceLutWeights",
	 "bakedLUT=Grade_SourceLut(neutral*w0+sum(authoredLUT[i]*weight[i])); output=lerp(sliceLow,sliceHigh,color.b*15-slice)",
	 "Engine/Bin/ShaderFiles/Shader_Deferred/PS_SOURCE_LUT_BAKE.hlsli; Sample_SourceGradingLut.hlsli",
	 "Source tone ON과 실제 저작 LUT가 필요합니다. OFF는 authored layer만 제거하며 source grading 자체는 유지합니다. 가중치 수치의 실험 필드는 아직 없습니다."},
	{ExperimentField::SSGI_ENABLED,
	 "SSGI",
	 "SSGI 실행",
	 "RENDER_QUALITY_SETTINGS::bSSGIEnabled",
	 "scene += averageHitRadiance*albedo*(1-metallic)*strength",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::PS_SSGI",
	 "FINAL view의 depth marker3 MapPBR에만 가산합니다. 화면 밖 정보와 시간 누적은 없습니다."},
	{ExperimentField::SSGI_STRENGTH,
	 "SSGI",
	 "간접광 강도",
	 "g_fSSGIStrength",
	 "bounce=gathered/rayCount*saturate(albedo)*(1-saturate(metallic))*strength",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::PS_SSGI; PS_SSGI_ResolveHalf",
	 "기존 RNM/IBL 위에 더합니다. 0이면 trace를 조기 종료하지만 패스와 복사는 남습니다."},
	{ExperimentField::SSGI_RADIUS,
	 "SSGI",
	 "검색 반경 (m)",
	 "g_fSSGIRadius",
	 "TraceScreen(maxDistance=radius,thickness=max(0.02,radius/16),steps=8); hitWeight=saturate(1-hitDistance/radius)",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::PS_SSGI; PS_SSGI_GatherHalf",
	 "ray 최대 거리와 거리 감쇠 입력입니다. bounce 횟수는 아닙니다."},
	{ExperimentField::SSGI_SAMPLES,
	 "SSGI",
	 "반구 ray 수",
	 "g_iSSGIRayCount",
	 "fraction=(ray+0.5)/rayCount; gathered=sum(hitRadiance*distanceWeight); bounce=gathered/rayCount; rayCount in {4,8,16}",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::PS_SSGI; PS_SSGI_GatherHalf",
	 "각 ray는 고정 8단계 검색입니다. 같은 ray 수의 GPU 시간은 장면에 따라 달라집니다."},
	{ExperimentField::SSGI_HALF_RESOLUTION,
	 "SSGI",
	 "절반 해상도",
	 "RENDER_QUALITY_SETTINGS::bSSGIHalfResolution",
	 "half: incident=sum(sampleIncident*depthNormalWeight)/weightSum; bounce=incident*albedo*(1-metallic)*strength",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::PS_SSGI_GatherHalf; PS_SSGI_ResolveHalf",
	 "절반 해상도 입사광을 depth/normal 가중치로 합성합니다. 전체 프레임 비용이 1/4이라는 뜻은 아닙니다."},
	{ExperimentField::SSR_ENABLED,
	 "SSR",
	 "SSR 실행",
	 "RENDER_QUALITY_SETTINGS::bSSREnabled",
	 "scene += hitRadiance*Fresnel*(1-roughness)^2*screenEdgeWeight*strength",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::PS_SSR",
	 "FINAL view의 marker3 MapPBR 반사에 가산합니다. 기존 IBL과 중복될 수 있습니다."},
	{ExperimentField::SSR_STRENGTH,
	 "SSR",
	 "반사 강도",
	 "g_fSSRStrength",
	 "reflection=clamp(radiance,0,60000)*Fresnel*(1-roughness)^2*edge*strength",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::PS_SSR",
	 "0이면 trace를 조기 종료하지만 패스와 복사는 남습니다."},
	{ExperimentField::SSR_DISTANCE,
	 "SSR",
	 "최대 거리 (m)",
	 "g_fSSRMaxDistance",
	 "incident=normalize(viewPosition); direction=reflect(incident,viewNormal); TraceScreen(origin,direction,maxDistance,thickness,stepCount)",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::PS_SSR; TraceScreen; TraceScreenRefined",
	 "step 고정 상태에서 거리 증가로 탐색 간격도 변합니다. 화면 밖 반사는 복원하지 않습니다."},
	{ExperimentField::SSR_THICKNESS,
	 "SSR",
	 "깊이 허용 폭 (m)",
	 "g_fSSRThickness",
	 "hit: 0 <= rayDepth-surfaceDepth <= thickness; originBias=clamp(thickness*0.05,0.005,0.05)",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::TraceScreen; TraceScreenRefined; PS_SSR",
	 "실제 geometry 두께가 아닌 depth hit 허용치입니다. 값 증가가 정확도 개선을 보장하지 않습니다."},
	{ExperimentField::SSR_STEPS,
	 "SSR",
	 "검색 step 수",
	 "g_iSSRStepCount",
	 "TraceScreen(maxSteps=stepCount); stepCount in {16,32,64}; stop on hit/outside; skip invalidDepth",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::TraceScreen; TraceScreenRefined",
	 "최대 검색 횟수입니다. 실제 GPU instruction 수나 ray 수가 아닙니다."},
	{ExperimentField::SSR_REFINEMENT_ENABLED,
	 "SSR",
	 "교차 세부 탐색",
	 "g_iSSRRefinementEnabled",
	 "hit=refinementEnabled ? TraceScreenRefined(...) : TraceScreen(...)",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::PS_SSR; TraceScreenRefined",
	 "거친 step 사이의 단일 depth 교차를 보정합니다. 숨겨진 표면 정보는 복원하지 않습니다."},
	{ExperimentField::SSR_ROUGHNESS_FILTER_ENABLED,
	 "SSR",
	 "거칠기 반사 필터",
	 "g_iSSRRoughnessFilterEnabled",
	 "spread=saturate(roughness)^2; radius=spread>0.35?2:1; radiance=depthNormalWeightedHitNeighborhood",
	 "Engine/Bin/ShaderFiles/Shader_ScreenSpaceLighting.hlsl::FilterSSRHitRadiance",
	 "hit 주변 화면 색을 depth/normal 경계로 제한해 필터링합니다. 다중 반사 ray나 환경 convolution은 아닙니다."},
	{ExperimentField::FOG_ENABLED,
	 "Fog",
	 "높이 안개 실행",
	 "g_iHeightFogEnabled",
	 "enabled ? EvaluateSceneFog(worldPosition,cameraPosition) : float4(0,0,0,1)",
	 "Engine/Bin/ShaderFiles/Shader_SceneHeightFog.hlsli",
	 "저장된 Bern 안개 OFF는 유지하며 명시적인 세션 비교만 수행합니다."},
	{ExperimentField::FOG_DENSITY,
	 "Fog",
	 "안개 밀도",
	 "g_fHeightFogDensity",
	 "project: distanceTerm=1-exp(-distance*max(0,density+drift)*0.02); source: cameraDensity=density*0.001*exp2(-falloff*0.001*cameraHeightCm)",
	 "Engine/Bin/ShaderFiles/Shader_SceneHeightFog.hlsli::EvaluateSceneFog; EvaluateSourceExponentialFog",
	 "실제 source/project 경로를 보존합니다. 밀도는 raymarch step이나 volumetric quality가 아닙니다."},
	{ExperimentField::DOF_ENABLED,
	 "DoF",
	 "DoF 실행",
	 "RENDER_QUALITY_SETTINGS::bDepthOfFieldEnabled",
	 "scene,bloom = depthFilteredDisc(scene,bloom,blurRadius)",
	 "Engine/Bin/ShaderFiles/Shader_CinematicPost.hlsl::PS_DEPTH_OF_FIELD",
	 "HDR 장면과 Bloom을 같은 표본으로 처리합니다. 뒤의 tone 및 HUD는 이 필터 대상이 아닙니다."},
	{ExperimentField::DOF_FOCUS_DISTANCE,
	 "DoF",
	 "초점 거리 (m)",
	 "g_fFocusDistance",
	 "halfRange=max(focusRange*0.5,0.05); radius=saturate((abs(viewZ-focusDistance)-halfRange)/halfRange)*maxBlurPixels",
	 "Engine/Bin/ShaderFiles/Shader_CinematicPost.hlsl::PS_DEPTH_OF_FIELD",
	 "view-space 깊이 기준입니다. 광학 카메라 렌즈의 초점거리(mm)가 아닙니다."},
	{ExperimentField::DOF_FOCUS_RANGE,
	 "DoF",
	 "선명 구간 폭 (m)",
	 "g_fFocusRange",
	 "halfRange=max(focusRange*0.5,0.05); radius=saturate((abs(viewZ-focusDistance)-halfRange)/halfRange)*maxBlurPixels",
	 "Engine/Bin/ShaderFiles/Shader_CinematicPost.hlsl::PS_DEPTH_OF_FIELD",
	 "선명한 구간의 전체 폭입니다. 그 바깥 절반 폭에서 최대 흐림까지 증가합니다."},
	{ExperimentField::DOF_MAX_BLUR,
	 "DoF",
	 "최대 흐림 반경 (px)",
	 "g_fMaxBlurPixels",
	 "radius=saturate((abs(viewZ-focusDistance)-halfRange)/halfRange)*maxBlurPixels; 16 disc samples",
	 "Engine/Bin/ShaderFiles/Shader_CinematicPost.hlsl::PS_DEPTH_OF_FIELD",
	 "출력 픽셀 단위입니다. depth 경계/화면 밖 표본은 제외하며 반경 0.5px 미만은 원본을 유지합니다."},
	{ExperimentField::CAMERA_MOTION_BLUR_ENABLED,
	 "Motion",
	 "카메라 motion blur 실행",
	 "RENDER_QUALITY_SETTINGS::bCameraMotionBlurEnabled",
	 "previousUv=project(currentWorldPosition,previousViewProjection); filter along currentUv-previousUv",
	 "Engine/Bin/ShaderFiles/Shader_CinematicPost.hlsl::PS_CAMERA_MOTION_BLUR",
	 "유효한 이전 카메라 이력이 필요합니다. 오브젝트 자체 속도는 추정하지 않습니다."},
	{ExperimentField::CAMERA_MOTION_BLUR_SHUTTER,
	 "Motion",
	 "셔터 비율",
	 "g_fShutterFraction",
	 "velocityPixels=(currentUv-previousUv)/inverseSceneSize*shutterFraction",
	 "Engine/Bin/ShaderFiles/Shader_CinematicPost.hlsl::PS_CAMERA_MOTION_BLUR",
	 "현재 프레임의 카메라 재투영 이동량에 곱하는 비율입니다. 실제 셔터 초 단위가 아닙니다."},
	{ExperimentField::CAMERA_MOTION_BLUR_MAX_PIXELS,
	 "Motion",
	 "최대 이동 흐림 (px)",
	 "g_fMaxMotionPixels",
	 "velocityPixels*=min(1,maxMotionPixels/max(length(velocityPixels),1e-6)); 12 trailing samples",
	 "Engine/Bin/ShaderFiles/Shader_CinematicPost.hlsl::PS_CAMERA_MOTION_BLUR",
	 "카메라 이동 흐림의 길이 상한입니다. 0 또는 이동 0.5px 미만이면 원본을 유지합니다."},
	{ExperimentField::TEXTURE_MIN_MIP,
	 "Texture",
	 "최소 mip",
	 "D3D11_SAMPLER_DESC::MinLOD",
	 "MinLOD=min(original.MaxLOD,max(original.MinLOD,selectedMip)); selectedMip in {0,1,2,3}",
	 "Engine/Private/Shader.cpp::Stage_TextureQualitySamplers; Apply_TextureQuality",
	 "지원 surface sampler의 샘플링 하한입니다. UI/lookup/native Effect sampler와 VRAM 상주량은 바꾸지 않습니다."}};

// PBR 8개 설명을 복제하지 않는다. 모든 quick field를 같은 식 설명으로 조회한다.
// 호출 위치 · CRenderingBenchmark::Render_QuickTechniqueInputs (반환값을 parameter에 저장)
static const MATH_LAB_PARAMETER* FindQuickShaderParameter(ExperimentField field)
{
	for (const auto& parameter : MathLabParameters)
	{
		if (parameter.field == field)
		{
			return &parameter;
		}
	}
	// 판단 1. QuickShaderParameters의 항목이 조건을 만족하면 &parameter을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& parameter : QuickShaderParameters)
	{
		if (parameter.field == field)
		{
			return &parameter;
		}
	}
	return nullptr;
}

// RenderingBenchmark_MathLab.inl의 CRenderingBenchmark::Render_QuickTechniqueInputs에서 count 값을 읽는다.
struct QUICK_SHADER_DOMAIN final
{
	const char* recipe;
	std::array<ExperimentField, 8> fields;
	size_t count;
};
static constexpr QUICK_SHADER_DOMAIN QuickShaderDomains[] = {
	{"material.source",
	 {ExperimentField::SOURCE_MATERIALS,
	  ExperimentField::PBR_DIFFUSE,
	  ExperimentField::PBR_SPECULAR,
	  ExperimentField::PBR_BAKED,
	  ExperimentField::PBR_ENVIRONMENT,
	  ExperimentField::PBR_CUBE,
	  ExperimentField::NORMAL_STRENGTH,
	  ExperimentField::ROUGHNESS_OFFSET},
	 8},
	{"pbr.normal", {ExperimentField::NORMAL_STRENGTH}, 1},
	{"pbr.baked", {ExperimentField::PBR_BAKED, ExperimentField::PBR_CUBE}, 2},
	{"pbr.sourceIndirect",
	 {ExperimentField::SOURCE_PBR_INDIRECT,
	  ExperimentField::PBR_BAKED,
	  ExperimentField::PBR_ENVIRONMENT,
	  ExperimentField::PBR_CUBE},
	 4},
	{"ssgi.pass",
	 {ExperimentField::SSGI_ENABLED,
	  ExperimentField::SSGI_STRENGTH,
	  ExperimentField::SSGI_RADIUS,
	  ExperimentField::SSGI_SAMPLES,
	  ExperimentField::SSGI_HALF_RESOLUTION},
	 5},
	{"pbr.environment", {ExperimentField::PBR_ENVIRONMENT, ExperimentField::ROUGHNESS_OFFSET}, 2},
	{"ssr.pass",
	 {ExperimentField::SSR_ENABLED,
	  ExperimentField::SSR_STRENGTH,
	  ExperimentField::SSR_DISTANCE,
	  ExperimentField::SSR_THICKNESS,
	  ExperimentField::SSR_STEPS,
	  ExperimentField::SSR_REFINEMENT_ENABLED,
	  ExperimentField::SSR_ROUGHNESS_FILTER_ENABLED,
	  ExperimentField::ROUGHNESS_OFFSET},
	 8},
	{"shadow.pass",
	 {ExperimentField::SHADOW_ENABLED, ExperimentField::SHADOW_STRENGTH, ExperimentField::PCF_RADIUS},
	 3},
	{"ssao.pass",
	 {ExperimentField::SSAO_ENABLED,
	  ExperimentField::SSAO_RADIUS,
	  ExperimentField::SSAO_BIAS,
	  ExperimentField::SSAO_INTENSITY,
	  ExperimentField::SSAO_POWER,
	  ExperimentField::SSAO_FADE,
	  ExperimentField::SSAO_SAMPLES},
	 7},
	{"ao.horizon",
	 {ExperimentField::HORIZON_AO_ENABLED,
	  ExperimentField::SSAO_RADIUS,
	  ExperimentField::SSAO_BIAS,
	  ExperimentField::SSAO_INTENSITY,
	  ExperimentField::SSAO_POWER,
	  ExperimentField::SSAO_FADE,
	  ExperimentField::SSAO_SAMPLES},
	 7},
	{"display.sourcePostProcess",
	 {ExperimentField::SOURCE_POST_PROCESS,
	  ExperimentField::EXPOSURE,
	  ExperimentField::SOURCE_TONE_SCALE,
	  ExperimentField::SOURCE_TONE_RANGE,
	  ExperimentField::SOURCE_TONE_TOE,
	  ExperimentField::GAMMA,
	  ExperimentField::DESATURATION},
	 7},
	{"display.lut", {ExperimentField::LUT_ENABLED}, 1},
	{"bloom.pass",
	 {ExperimentField::BLOOM_ENABLED,
	  ExperimentField::BLOOM_THRESHOLD,
	  ExperimentField::BLOOM_KNEE,
	  ExperimentField::BLOOM_INTENSITY,
	  ExperimentField::BLOOM_SCATTER},
	 5},
	{"fxaa.pass",
	 {ExperimentField::FXAA_ENABLED,
	  ExperimentField::FXAA_BLEND,
	  ExperimentField::FXAA_EDGE,
	  ExperimentField::FXAA_EDGE_MIN},
	 4},
	{"dof.pass",
	 {ExperimentField::DOF_ENABLED,
	  ExperimentField::DOF_FOCUS_DISTANCE,
	  ExperimentField::DOF_FOCUS_RANGE,
	  ExperimentField::DOF_MAX_BLUR},
	 4},
	{"motion.camera",
	 {ExperimentField::CAMERA_MOTION_BLUR_ENABLED,
	  ExperimentField::CAMERA_MOTION_BLUR_SHUTTER,
	  ExperimentField::CAMERA_MOTION_BLUR_MAX_PIXELS},
	 3},
	{"fog.pass", {ExperimentField::FOG_ENABLED, ExperimentField::FOG_DENSITY}, 2},
	{"texture.mip", {ExperimentField::TEXTURE_MIN_MIP}, 1}};
// 세부 비교 행은 해당 recipe.Field 하나를 사용하면 47개 QuickTechniques 모두 커버한다.
// 호출 위치 · CRenderingBenchmark::Render_QuickTechniqueInputs
static const QUICK_SHADER_DOMAIN* FindQuickShaderDomain(std::string_view recipe)
{
	// 판단 1. QuickShaderDomains의 항목이 조건을 만족하면 &domain을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& domain : QuickShaderDomains)
	{
		if (domain.recipe == recipe)
		{
			return &domain;
		}
	}
	return nullptr;
}

// B가 실제로 소비하는 분기에서만 수치를 편집한다. 분기를 바꾸기 위해
// 다른 옵션을 몰래 켜지 않으며, 비활성 사유는 해당 입력에 붙인다.
// 호출 위치 · CRenderingBenchmark::Render_QuickTechniqueInputs (반환값을 unavailable에 저장)
static const char* QuickShaderInputGate(ExperimentField field, const Client::RENDERING_EXPERIMENT_VALUES& values)
{
	const auto enabled = [&](ExperimentField input)
	{
		return values.values[static_cast<size_t>(input)] != 0.;
	};
	ExperimentField gate = NoGate;
	if ((field >= ExperimentField::SSAO_RADIUS && field <= ExperimentField::SSAO_FADE) ||
		field == ExperimentField::SSAO_SAMPLES || field == ExperimentField::HORIZON_AO_ENABLED)
	{
		gate = ExperimentField::SSAO_ENABLED;
	}
	// 판단 1. 블룸 같은 셰이더 항목은 기능이 꺼져 있으면 입력값을 바꿔도 효과가 보이지 않는다. 값이 어느 기능에 속하는지 확인하고 적용 조건을 판단한다.
	else if (field >= ExperimentField::BLOOM_THRESHOLD && field <= ExperimentField::BLOOM_SCATTER)
	{
		gate = ExperimentField::BLOOM_ENABLED;
	}
	else if (field >= ExperimentField::FXAA_BLEND && field <= ExperimentField::FXAA_EDGE_MIN)
	{
		gate = ExperimentField::FXAA_ENABLED;
	}
	else if (field == ExperimentField::SHADOW_STRENGTH || field == ExperimentField::PCF_RADIUS)
	{
		gate = ExperimentField::SHADOW_ENABLED;
	}
	else if (
		(field >= ExperimentField::SSGI_STRENGTH && field <= ExperimentField::SSGI_SAMPLES) ||
		field == ExperimentField::SSGI_HALF_RESOLUTION)
	{
		gate = ExperimentField::SSGI_ENABLED;
	}
	else if (
		(field >= ExperimentField::SSR_STRENGTH && field <= ExperimentField::SSR_STEPS) ||
		field == ExperimentField::SSR_REFINEMENT_ENABLED || field == ExperimentField::SSR_ROUGHNESS_FILTER_ENABLED)
	{
		gate = ExperimentField::SSR_ENABLED;
	}
	else if (field == ExperimentField::FOG_DENSITY)
	{
		gate = ExperimentField::FOG_ENABLED;
	}
	else if (field >= ExperimentField::DOF_FOCUS_DISTANCE && field <= ExperimentField::DOF_MAX_BLUR)
	{
		gate = ExperimentField::DOF_ENABLED;
	}
	else if (
		field == ExperimentField::CAMERA_MOTION_BLUR_SHUTTER || field == ExperimentField::CAMERA_MOTION_BLUR_MAX_PIXELS)
	{
		gate = ExperimentField::CAMERA_MOTION_BLUR_ENABLED;
	}
	else if (
		field == ExperimentField::LUT_ENABLED ||
		(field >= ExperimentField::SOURCE_TONE_SCALE && field <= ExperimentField::SOURCE_TONE_TOE))
	{
		gate = ExperimentField::SOURCE_POST_PROCESS;
	}
	if (gate != NoGate && !enabled(gate))
	{
		return "B의 해당 패스/경로가 OFF입니다.";
	}
	const bool pbr = (field >= ExperimentField::PBR_DIFFUSE && field <= ExperimentField::ROUGHNESS_OFFSET) ||
					 field == ExperimentField::SOURCE_PBR_INDIRECT ||
					 (field >= ExperimentField::SSGI_ENABLED && field <= ExperimentField::SSR_STEPS) ||
					 field == ExperimentField::SSGI_HALF_RESOLUTION ||
					 field == ExperimentField::SSR_REFINEMENT_ENABLED ||
					 field == ExperimentField::SSR_ROUGHNESS_FILTER_ENABLED;
	if (pbr && !enabled(ExperimentField::SOURCE_MATERIALS))
	{
		return "B의 원본 재질 경로가 필요합니다.";
	}
	if ((field == ExperimentField::GAMMA || field == ExperimentField::DESATURATION) &&
		enabled(ExperimentField::SOURCE_POST_PROCESS))
	{
		return "Source tone에서는 사용하지 않습니다. 기본 Hable 경로의 입력입니다.";
	}
	if (field == ExperimentField::PBR_CUBE)
	{
		const auto& environment = Engine::CGameInstance::Get().Get_RenderEnvironment();
		if (enabled(ExperimentField::SOURCE_PBR_INDIRECT))
		{
			return "원본 간접광 ON에서는 project cube diffuse를 사용하지 않습니다.";
		}
		if (!environment.pCube || environment.fDiffuseIntensity <= 0.f || environment.vRotationIntensity.z <= 0.f)
		{
			return "유효한 scene cube와 양수 diffuse intensity가 필요합니다.";
		}
	}
	return nullptr;
}

// 이산 shader loop/kernel은 실제 허용 집합만 선택한다. 연속 입력의 연결
// 제약은 현재 B에서 좁혀 주고, 최종 검증은 ProfileService가 다시 수행한다.
// 호출 위치 · CRenderingBenchmark::Render_QuickTechniqueInputs
static bool DrawQuickShaderInput(ExperimentField field, Client::RENDERING_EXPERIMENT_VALUES& candidate)
{
	const auto index = static_cast<size_t>(field);
	const auto& info = Client::CRenderingProfileService::Experiment_Fields()[index];
	auto& value = candidate.values[index];
	if (info.boolean)
	{
		bool on = value != 0.;
		// 판단 1. ‘B’의 값이 실제로 바뀐 경우에만 false를 반환한다.
		if (!ImGui::Checkbox("B", &on))
		{
			return false;
		}
		value = on ? 1. : 0.;
		return true;
	}
	const double* choices = nullptr;
	size_t count = 0;
	constexpr double ssao[] = {4, 8, 12}, ssgi[] = {4, 8, 16}, ssr[] = {16, 32, 64};
	constexpr double pcf[] = {0, 1, 2}, mip[] = {0, 1, 2, 3};
	switch (field)
	{
	case ExperimentField::SSAO_SAMPLES:
		choices = ssao;
		count = std::size(ssao);
		break;
	case ExperimentField::SSGI_SAMPLES:
		choices = ssgi;
		count = std::size(ssgi);
		break;
	case ExperimentField::SSR_STEPS:
		choices = ssr;
		count = std::size(ssr);
		break;
	case ExperimentField::PCF_RADIUS:
		choices = pcf;
		count = std::size(pcf);
		break;
	case ExperimentField::TEXTURE_MIN_MIP:
		choices = mip;
		count = std::size(mip);
		break;
	default:
		break;
	}
	ImGui::SetNextItemWidth(-1.f);
	if (choices)
	{
		char preview[32];
		std::snprintf(preview, sizeof(preview), "B %.0f", value);
		bool changed = false;
		if (ImGui::BeginCombo("##B", preview))
		{
			for (size_t i = 0; i < count; ++i)
			{
				char label[32];
				std::snprintf(label, sizeof(label), "%.0f", choices[i]);
				if (ImGui::Selectable(label, value == choices[i]))
				{
					value = choices[i];
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
		return changed;
	}
	float minimum = static_cast<float>(info.minimum), maximum = static_cast<float>(info.maximum);
	const auto number = [&](ExperimentField input)
	{
		return static_cast<float>(candidate.values[static_cast<size_t>(input)]);
	};
	if (field == ExperimentField::SSAO_RADIUS)
	{
		minimum = (std::max)(minimum, number(ExperimentField::SSAO_BIAS) + .0001f);
		maximum = (std::min)(maximum, number(ExperimentField::SSAO_FADE));
	}
	if (field == ExperimentField::SSAO_BIAS)
	{
		maximum = (std::min)(maximum, number(ExperimentField::SSAO_RADIUS) - .0001f);
	}
	if (field == ExperimentField::SSAO_FADE)
	{
		minimum = (std::max)(minimum, number(ExperimentField::SSAO_RADIUS));
	}
	float input = static_cast<float>(value);
	ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp;
	if (field == ExperimentField::SOURCE_TONE_SCALE || field == ExperimentField::SOURCE_TONE_RANGE)
	{
		flags |= ImGuiSliderFlags_Logarithmic;
	}
	if (!ImGui::SliderFloat("##B", &input, minimum, maximum, "B %.5g", flags))
	{
		return false;
	}
	value = input;
	return true;
}

// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_QuickComparison 내부 람다
void Client::CRenderingBenchmark::Render_QuickTechniqueInputs(
	int techniqueIndex, bool_t qualitySuiteBase, CRenderingProfileService& profiles)
{
	const auto& technique = QuickTechniques[techniqueIndex];
	const auto recipe = std::find_if(
		std::begin(ExperimentRecipes),
		std::end(ExperimentRecipes),
		[&](const auto& item)
		{
			return std::string_view(item.Id) == technique.Recipe;
		});
	if (recipe == std::end(ExperimentRecipes))
	{
		return;
	}
	const string rowId = string(qualitySuiteBase ? "quality-base." : "original-base.") + technique.Recipe;
	const bool owned = m_bExperimentActive && m_strPreparedComparisonRowId == rowId;
	const bool busy = m_bCapturing || m_bSequence || m_bSweep;
	auto base = owned
					? m_ExperimentA
					: (m_bExperimentActive ? m_ExperimentOriginal : CRenderingProfileService::Read_ExperimentValues());
	auto candidate = owned ? m_ExperimentB : base;
	if (!owned)
	{
		string reason;
		float low = 0.f, high = 0.f;
		if ((qualitySuiteBase && !BuildQualitySuiteCandidate(base, base, reason)) ||
			!BuildTechniquePair(*recipe, base, base, candidate, low, high, reason))
		{
			ImGui::TextWrapped("%s", reason.c_str());
			return;
		}
		// 첫 수치 편집은 현재 A에서 시작한다. 위 행의 A/B 버튼은 기존 recipe
		// 프리셋을 쓰며, 펼치는 것만으로 그 프리셋을 적용하지 않는다.
		candidate = base;
	}
	vector<ExperimentField> inputs;
	const auto add = [&](ExperimentField field)
	{
		if (field != NoGate && std::find(inputs.begin(), inputs.end(), field) == inputs.end())
		{
			inputs.push_back(field);
		}
	};
	add(recipe->RequiredEnabled);
	if (const auto* domain = FindQuickShaderDomain(technique.Recipe))
	{
		for (size_t i = 0; i < domain->count; ++i)
		{
			add(domain->fields[i]);
		}
	}
	else
	{
		add(recipe->Field);
	}

	const auto effective = CRenderingProfileService::Read_ExperimentValues();
	ImGui::TextDisabled("B 수치 변경 시 바로 적용 · A는 보관");
	bool changed = false;
	ImGui::BeginDisabled(busy);
	for (const auto field : inputs)
	{
		const auto* parameter = FindQuickShaderParameter(field);
		// 판단 1. parameter의 멤버 label에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!parameter)
		{
			continue;
		}
		const auto index = static_cast<size_t>(field);
		const char* unavailable = QuickShaderInputGate(field, candidate);
		ImGui::PushID(static_cast<int>(index));
		ImGui::TextWrapped("%s", parameter->label);
		const double expected = m_bVariantB ? candidate.values[index] : base.values[index];
		const bool applied =
			owned && std::abs(effective.values[index] - expected) <= .000001 * (1. + std::abs(expected));
		ImGui::TextDisabled(
			"A %.5g  |  실효 %.5g%s",
			base.values[index],
			effective.values[index],
			unavailable ? " (B 경로 비활성)" : (owned ? (applied ? "" : " (반영 대기)") : " (현재 화면)"));
		ImGui::BeginDisabled(unavailable != nullptr);
		changed |= DrawQuickShaderInput(field, candidate);
		ImGui::EndDisabled();
		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::BeginTooltip();
			ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.f);
			if (unavailable)
			{
				ImGui::TextUnformatted(unavailable);
			}
			ImGui::TextWrapped("%s", parameter->symbol);
			ImGui::TextWrapped("%s", parameter->formula);
			ImGui::TextWrapped("%s", parameter->scope);
			ImGui::PopTextWrapPos();
			ImGui::EndTooltip();
		}
		if (unavailable)
		{
			ImGui::TextWrapped("%s", unavailable);
		}
		ImGui::PopID();
	}
	if (changed)
	{
		const bool wasActive = m_bExperimentActive;
		if (Start_SessionExperiment(profiles))
		{
			if (Apply_ComparisonPair(base, candidate))
			{
				m_iQuickTechnique = techniqueIndex;
				m_iPresentationStage = -1;
				// 도메인 안의 복수 입력을 바꿀 수 있으므로 단일 변수 recipe로 기록하지 않는다.
				m_iPreparedRecipe = -1;
				m_bKeepMathLabHidden = false;
				m_strMathLabExperimentId.clear();
				Mark_PreparedComparison(rowId);
				std::snprintf(m_LabelBuffer.data(), m_LabelBuffer.size(), "%s", rowId.c_str());
				m_strQuickInputSaveStatus.clear();
			}
			else if (!wasActive)
			{
				const string reason = m_strStatus;
				End_Experiment();
				m_strStatus = reason;
			}
		}
	}
	// 판단 3. ‘이 행 A/B 초기화’에 선택 입력이 들어온 프레임에만 m_iQuickTechnique에 techniqueIndex 값을 저장한다.
	if (owned && ImGui::SmallButton("이 행 A/B 초기화"))
	{
		const int previous = m_iQuickTechnique;
		m_iQuickTechnique = techniqueIndex;
		if (!Prepare_QuickComparison(profiles, qualitySuiteBase))
		{
			m_iQuickTechnique = previous;
		}
	}
	ImGui::EndDisabled();

	if (ImGui::TreeNode("수식 · 입력 근거"))
	{
		ImGui::TextWrapped("%s", recipe->Boundary);
		for (const auto field : inputs)
		{
			const auto* parameter = FindQuickShaderParameter(field);
			if (!parameter)
			{
				continue;
			}
			ImGui::PushID(static_cast<int>(field));
			if (ImGui::TreeNode("formula", "%s", parameter->label))
			{
				ImGui::TextWrapped("입력: %s", parameter->symbol);
				ImGui::TextWrapped("식: %s", parameter->formula);
				ImGui::TextWrapped("소비자: %s", parameter->consumer);
				ImGui::TextWrapped("%s", parameter->scope);
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
		if (recipe->Field == ExperimentField::LUT_ENABLED)
		{
			const auto& layers = Engine::CGameInstance::Get().Get_RenderQualitySettings().SourcePostProcess.LutLayers;
			ImGui::TextDisabled("실효 LUT 가중치 (읽기 전용)");
			for (const auto& layer : layers)
			{
				ImGui::TextWrapped(
					"%.5g · %s",
					layer.fWeight,
					layer.pLut ? layer.pLut->strAssetId.c_str() : "중립 격자");
			}
			if (layers.empty())
			{
				ImGui::TextDisabled("현재 실효 LUT layer 없음");
			}
		}
		ImGui::TextWrapped(
			"실효값은 렌더러의 CPU 입력입니다. GPU 픽셀 결과·기여율·시간은 별도 측정이며 shader 소스를 재컴파일하지 않습니다.");
		ImGui::TreePop();
	}
	// 기록은 선택된 행의 실제 pair와 기록 시점 조건을 담는다. 과거 A 화면이나
	// 픽셀을 측정한 것으로 표시하지 않고 기존 비덮어쓰기 저장 경로를 재사용한다.
	const bool selected = m_bExperimentActive && m_strPreparedComparisonRowId == rowId;
	ImGui::BeginDisabled(busy || !selected || changed);
	if (ImGui::SmallButton("입력·수식 기록 저장"))
	{
		const auto live = CRenderingProfileService::Read_ExperimentValues();
		const auto quote = [](const string& value)
		{
			return "\"" + Escape_Json(value) + "\"";
		};
		std::map<string, string> conditions;
		const auto fingerprint = Current_Conditions(0u, &conditions);
		std::ostringstream json;
		json.imbue(std::locale::classic());
		json << std::setprecision(17);
		json << "{\n\"schema\":\"LostArkShaderDomainInputs.v1\",\n\"timestamp\":" << quote(Now_Timestamp())
			 << ",\n\"rowId\":" << quote(rowId) << ",\n\"domain\":" << quote(technique.Name)
			 << ",\n\"experimentId\":" << quote(m_strExperimentId)
			 << ",\n\"selectedVariant\":" << quote(m_bVariantB ? "B" : "A")
			 << ",\n\"sceneProfile\":" << quote(profiles.Get_ActiveProfileId())
			 << ",\n\"region\":" << quote(profiles.Get_AppliedEnvironmentRegionId()) << ",\n\"inputs\":[";
		const auto& fields = CRenderingProfileService::Experiment_Fields();
		for (size_t i = 0; i < fields.size(); ++i)
		{
			if (i)
			{
				json << ',';
			}
			json << "{\"id\":" << quote(fields[i].id) << ",\"A\":" << m_ExperimentA.values[i]
				 << ",\"B\":" << m_ExperimentB.values[i] << ",\"effective\":" << live.values[i] << '}';
		}
		json << "],\n\"shaderInputs\":[";
		bool comma = false;
		for (const auto field : inputs)
		{
			const auto* parameter = FindQuickShaderParameter(field);
			if (!parameter)
			{
				continue;
			}
			if (comma)
			{
				json << ',';
			}
			comma = true;
			json << "{\"id\":" << quote(fields[static_cast<size_t>(field)].id)
				 << ",\"symbol\":" << quote(parameter->symbol) << ",\"formula\":" << quote(parameter->formula)
				 << ",\"consumer\":" << quote(parameter->consumer) << ",\"scope\":" << quote(parameter->scope) << '}';
		}
		json << "],\n\"recordConditionFingerprint\":" << quote(fingerprint) << ",\n\"recordConditions\":{";
		comma = false;
		for (const auto& [key, value] : conditions)
		{
			if (comma)
			{
				json << ',';
			}
			comma = true;
			json << quote(key) << ':' << quote(value);
		}
		json
			<< "},\n\"pixelOutput\":null,\"gpuMilliseconds\":null,\n"
			<< "\"evidence\":\"A/B are staged CPU inputs; effective values and conditions are sampled only at record time. No pixel readback or visual verdict.\"\n}\n";
		const auto unique = Make_DefaultPath();
		const auto path = unique.parent_path() / (L"domain_" + unique.filename().wstring());
		string error;
		m_strQuickInputSaveStatus =
			SaveMathLabRecord(path, json.str(), error) ? "기록 저장: " + path.string() : "기록 실패: " + error;
	}
	ImGui::EndDisabled();
	if (selected && !m_strQuickInputSaveStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strQuickInputSaveStatus.c_str());
	}
}
