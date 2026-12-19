#include "Effect_Playback_Internal.h"

// 생존 중인 입자에 벡터장, 색상, 힘과 원본의 갱신 모듈을 적용한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 호출 위치 · CEffectPlayback::Update_Particles
// 축별 배율로 스케일 행렬을 만든다. 계산 입력은 FieldScale.x, FieldScale.y, FieldScale.z이다. Context 항목을 Updates 끝에 추가해 수집한 순서를 보존한다.
std::vector<CEffectPlayback::SOURCE_VECTOR_FIELD_UPDATE> CEffectPlayback::Prepare_SourceVectorFieldUpdates(
	const EFFECT_ELEMENT_DESC& Element, const f32_t fEmitterTimeSeconds, const span<const size_t> ModuleIndices) const
{
	std::vector<SOURCE_VECTOR_FIELD_UPDATE> Updates;

	if (!Element.SourceRecipe.bEnabled)
	{
		return Updates;
	}

	for (const size_t iModule : ModuleIndices)
	{
		const auto& Module = Element.SourceRecipe.Modules[iModule];
		const string_view AssetId = SourceString(Module, "vectorfield.assetid");
		shared_ptr<const SOURCE_VECTOR_FIELD> Field;

		// 판단 1. m_pPreparedResources의 참조를 얻은 경우에만 멤버 VectorFields에 접근한다.
		if (nullptr != m_pPreparedResources)
		{
			const auto PreparedField = m_pPreparedResources->VectorFields.find(string(AssetId));

			// 판단 1-1. PreparedField가 m_pPreparedResources->VectorFields의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (PreparedField != m_pPreparedResources->VectorFields.end())
			{
				Field = PreparedField->second;
			}
		}

		if (nullptr == Field)
		{
			continue;
		}

		float3_t Rotation(
			SourceNumber(Module, "relativerotation.x", 0.f),
			SourceNumber(Module, "relativerotation.y", 0.f),
			SourceNumber(Module, "relativerotation.z", 0.f));

		for (const EFFECT_SOURCE_MODULE_DESC& RotationModule : Element.SourceRecipe.Modules)
		{
			if (!SourceModule_Enabled(RotationModule) ||
				!SourceClass_Matches(RotationModule, "particlemodulevectorfieldrotationrate"))
			{
				continue;
			}

			Rotation = Add3(
				Rotation,
				Scale3(
					float3_t(
						SourceNumber(RotationModule, "rotationrate.x", 0.f),
						SourceNumber(RotationModule, "rotationrate.y", 0.f),
						SourceNumber(RotationModule, "rotationrate.z", 0.f)),
					fEmitterTimeSeconds));
		}

		const float3_t FieldScale = Scale3(
			float3_t(
				SourceNumber(Module, "relativescale3d.x", 1.f),
				SourceNumber(Module, "relativescale3d.y", 1.f),
				SourceNumber(Module, "relativescale3d.z", 1.f)),
			0.01f);
		const float3_t Translation = CCoordinate_UE3::Convert_Position(float3_t(
			SourceNumber(Module, "relativetranslation.x", 0.f),
			SourceNumber(Module, "relativetranslation.y", 0.f),
			SourceNumber(Module, "relativetranslation.z", 0.f)));

		// WVF1 retains source XYZ sample order. Convert the field domain and
		// sampled vectors together before comparing them with Client particles.
		const matrix_t FieldRotation =
			XMMatrixSet(1.f, 0.f, 0.f, 0.f, 0.f, 0.f, -1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f) *
			CCoordinate_UE3::Convert_Rotation(Rotation);
		const matrix_t FieldToEmitter = XMMatrixScaling(FieldScale.x, FieldScale.y, FieldScale.z) * FieldRotation *
										XMMatrixTranslation(Translation.x, Translation.y, Translation.z);
		SOURCE_VECTOR_FIELD_UPDATE Context;
		Context.pModule = &Module;
		Context.pField = std::move(Field);
		XMStoreFloat4x4(&Context.FieldRotation, FieldRotation);
		XMStoreFloat4x4(&Context.EmitterToField, XMMatrixInverse(nullptr, FieldToEmitter));
		Context.vTiling = float3_t(
			SourceBool(Module, "btilex", false) ? 1.f : 0.f,
			SourceBool(Module, "btiley", false) ? 1.f : 0.f,
			SourceBool(Module, "btilez", false) ? 1.f : 0.f);
		Context.vVolumeSize = float3_t(
			static_cast<f32_t>(Context.pField->iSizeX),
			static_cast<f32_t>(Context.pField->iSizeY),
			static_cast<f32_t>(Context.pField->iSizeZ));
		Context.fIntensity = SourceNumber(Module, "intensity", 1.f);
		Context.fTightness = Clamp01(SourceNumber(Module, "tightness", 0.f));

		// 판단 2. Context.ScaleModules에 넣을 값은 Element.SourceRecipe.Modules의 각 항목에서 가져온다.
		for (const EFFECT_SOURCE_MODULE_DESC& ScaleModule : Element.SourceRecipe.Modules)
		{
			if (SourceModule_Enabled(ScaleModule) &&
				SourceClass_Matches(ScaleModule, "particlemodulevectorfieldscaleoverlife"))
			{
				Context.ScaleModules.push_back(&ScaleModule);
			}
		}

		Updates.push_back(std::move(Context));
	}

	return Updates;
}

// Particle.SourceColorOperations가 비어 있는 경우 true를 반환한다. color 값을 인자 OutColor에 기록한다. Particle.vColor 값을 OutColor에 대응시켜 기록한다.
bool_t CEffectPlayback::Evaluate_CurrentParticleColor(
	const PARTICLE_STATE& Particle, float4_t& OutColor, string& strOutError) const
{
	// 판단 1. Particle.SourceColorOperations에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Particle.SourceColorOperations.empty())
	{
		OutColor = Particle.vColor;
		return true;
	}

	float4_t color = Particle.vBaseColor;

	for (const auto& operation : Particle.SourceColorOperations)
	{
		float4_t value = operation.value;

		if (operation.pColor &&
			operation.pColor->eParameterBinding == EFFECT_DISTRIBUTION_PARAMETER_BINDING::WORLD_SAMPLE)
		{
			const auto resolved = m_WorldParameterValues.find(operation.pColor);

			// 판단 2. m_WorldParameterValues의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (resolved == m_WorldParameterValues.end())
			{
				strOutError = "Current WORLD color input is missing.";
				return false;
			}

			value.x = resolved->second.x;
			value.y = resolved->second.y;
			value.z = resolved->second.z;
		}

		if (operation.pAlpha &&
			operation.pAlpha->eParameterBinding == EFFECT_DISTRIBUTION_PARAMETER_BINDING::WORLD_SAMPLE)
		{
			const auto resolved = m_WorldParameterValues.find(operation.pAlpha);

			if (resolved == m_WorldParameterValues.end())
			{
				strOutError = "Current WORLD alpha input is missing.";
				return false;
			}

			value.w = resolved->second.x;
		}

		color = operation.multiply
					? float4_t(color.x * value.x, color.y * value.y, color.z * value.z, color.w * value.w)
					: value;
	}

	OutColor = color;

	return true;
}

// 호출 위치 · CEffectPlayback::Update_Particles
// Particle.vSize에 Particle.vBaseSize 값을 기록한다.
void CEffectPlayback::Apply_SourceUpdateModules(
	const EFFECT_ELEMENT_DESC& Element,
	ELEMENT_STATE& State,
	PARTICLE_STATE& Particle,
	const f32_t fEmitterTimeSeconds,
	const f32_t fNormalizedAge,
	const f32_t fFixedDelta,
	const float4x4_t& ElementWorld,
	const std::vector<SOURCE_VECTOR_FIELD_UPDATE>& VectorFieldUpdates,
	const std::vector<SOURCE_UPDATE_MODULE>& UpdateModules)
{
	Particle.vSize = Particle.vBaseSize;
	// UE resets live Orbit offset before applying this tick's curve samples.
	Particle.vOrbitOffset = Particle.vBaseOrbitOffset;
	Particle.vColor = Particle.vBaseColor;

	if (State.bWorldParameterColor)
	{
		Particle.SourceColorOperations.clear();
	}

	Particle.vVelocityScale = {1.f, 1.f, 1.f};
	Particle.vRotationRateScale = {1.f, 1.f, 1.f};
	Particle.vSourceMeshRotationRateScale = {1.f, 1.f, 1.f};

	const bool_t bSourceVisualDecalParticle =
		Is_SourceVisualDecalParticle(Element, Is_SourceVisualProgramElementAdmitted(Element));

	for (size_t iModule = 0u; iModule < UpdateModules.size(); ++iModule)
	{
		const SOURCE_UPDATE_MODULE& PreparedModule = UpdateModules[iModule];
		const auto& Module = Element.SourceRecipe.Modules[PreparedModule.iModuleIndex];
		const auto Kind = PreparedModule.eKind;

		if (Kind == SOURCE_UPDATE_MODULE_KIND::LOCATION_DIRECT)
		{
			/* Cascade LocationDirect evaluates its curves over particle relative
			   time.  Replacing only the module's previous contribution preserves
			   every other source module and makes the source 0.9 -> 1.0 return
			   segment execute instead of freezing at its spawn sample. */
			const float3_t Location = Evaluate_ModuleVector(
				State,
				Module,
				PreparedModule.Distribution(Module, 0u),
				fNormalizedAge,
				float3_t{});
			const float3_t Offset = Evaluate_ModuleVector(
				State,
				Module,
				PreparedModule.Distribution(Module, 1u),
				fNormalizedAge,
				float3_t{});
			const float3_t Scale = PreparedModule.bDirectScaleIdentity ? float3_t(1.f, 1.f, 1.f)
																	   : Evaluate_ModuleVector(
																			 State,
																			 Module,
																			 PreparedModule.Distribution(Module, 2u),
																			 fNormalizedAge,
																			 float3_t(1.f, 1.f, 1.f));
			const float3_t DirectLocation = CCoordinate_UE3::Convert_Position(Add3(Multiply3(Location, Scale), Offset));
			const float3_t DirectDirection = CCoordinate_UE3::Convert_Position(Evaluate_ModuleVector(
				State,
				Module,
				PreparedModule.Distribution(Module, 3u),
				fNormalizedAge,
				float3_t{}));

			Particle.vPosition =
				Add3(Particle.vPosition, Subtract3(DirectLocation, Particle.vSourceDirectLocationContribution));
			Particle.vVelocity =
				Add3(Particle.vVelocity, Subtract3(DirectDirection, Particle.vSourceDirectDirectionContribution));
			Particle.vSourceDirectLocationContribution = DirectLocation;
			Particle.vSourceDirectDirectionContribution = DirectDirection;
		}
		// 판단 1. SOURCE_UPDATE_MODULE_KIND::LOCATION_BONE_SOCKET 상태에 들어온 경우의 동작은 find 호출로 처리한다.
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::LOCATION_BONE_SOCKET)
		{
			if (!Particle.bUpdateSourceAnchor || Particle.strSourceAnchorName.empty())
			{
				continue;
			}

			const auto Anchor = m_SourceAnchorWorlds.find(Particle.strSourceAnchorName);

			// 판단 1-1. m_SourceAnchorWorlds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (Anchor == m_SourceAnchorWorlds.end())
			{
				continue;
			}

			const matrix_t AnchorLocal = XMMatrixTranslation(
											 Particle.vSourceAnchorOffset.x,
											 Particle.vSourceAnchorOffset.y,
											 Particle.vSourceAnchorOffset.z) *
										 XMLoadFloat4x4(&Anchor->second) *
										 XMMatrixInverse(nullptr, XMLoadFloat4x4(&ElementWorld));
			float4x4_t Stored{};

			XMStoreFloat4x4(&Stored, AnchorLocal);
			Particle.vPosition = Get_Translation(Stored);
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::LOCAL_VECTOR_FIELD)
		{
			const auto Context = ranges::find(VectorFieldUpdates, &Module, &SOURCE_VECTOR_FIELD_UPDATE::pModule);

			if (Context == VectorFieldUpdates.end())
			{
				continue;
			}

			const auto& Field = Context->pField;
			const matrix_t FieldRotation = XMLoadFloat4x4(&Context->FieldRotation);
			const float3_t FieldPosition =
				Transform_Coord(Particle.vPosition, XMLoadFloat4x4(&Context->EmitterToField));
			float3_t UV(0.5f * (FieldPosition.x + 1.f), 0.5f * (FieldPosition.y + 1.f), 0.5f * (FieldPosition.z + 1.f));
			const float3_t& Tiling = Context->vTiling;

			if (Tiling.x > 0.f)
			{
				UV.x -= std::floor(UV.x);
			}

			if (Tiling.y > 0.f)
			{
				UV.y -= std::floor(UV.y);
			}

			if (Tiling.z > 0.f)
			{
				UV.z -= std::floor(UV.z);
			}

			const float3_t& VolumeSize = Context->vVolumeSize;
			const float3_t AxisWeight(
				Clamp01(UV.x * VolumeSize.x) * Clamp01((1.f - UV.x) * VolumeSize.x),
				Clamp01(UV.y * VolumeSize.y) * Clamp01((1.f - UV.y) * VolumeSize.y),
				Clamp01(UV.z * VolumeSize.z) * Clamp01((1.f - UV.z) * VolumeSize.z));
			const f32_t fDistanceWeight = (std::min)(AxisWeight.x, (std::min)(AxisWeight.y, AxisWeight.z));

			if (fDistanceWeight <= 0.f)
			{
				continue;
			}

			f32_t fPerParticleScale = 1.f;

			for (const EFFECT_SOURCE_MODULE_DESC* pScaleModule : Context->ScaleModules)
			{
				fPerParticleScale *= Evaluate_ModuleFloat(State, *pScaleModule, "scaleoverlife", fNormalizedAge, 1.f);
			}

			const float3_t Sample = Transform_Normal(Sample_VectorField(*Field, UV, Tiling), FieldRotation);
			const f32_t fIntensity = Context->fIntensity * Particle.fVectorFieldScale * fPerParticleScale;
			const f32_t fTightness = Context->fTightness;
			const float3_t FieldVelocity = Scale3(Sample, fIntensity * 0.01f);
			Particle.vVelocity = Lerp3Clamped(Particle.vVelocity, FieldVelocity, fDistanceWeight * fTightness);
			Particle.vVelocity = Add3(Particle.vVelocity, Scale3(FieldVelocity, fDistanceWeight * fFixedDelta));
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::ACCELERATION)
		{
			const bool_t bEffectAcceleration = PreparedModule.bEffectAcceleration;
			const f32_t fTime = bEffectAcceleration ? fNormalizedAge : Particle.fSpawnEmitterTimeSeconds;
			float3_t Acceleration = CCoordinate_UE3::Convert_Position(
				Evaluate_ModuleVector(State, Module, PreparedModule.Distribution(Module, 0u), fTime, float3_t{}));

			if (PreparedModule.bWorldSpace)
			{
				const float4x4_t& ParticleRoot =
					Element.Detail.Particle.bLocalSpace ? ElementWorld : Particle.SpawnRootWorld;
				const matrix_t InverseRoot = Inverse_ParticleRoot(ParticleRoot);
				Acceleration = Transform_Normal(Acceleration, InverseRoot);
			}

			Particle.vVelocity = Add3(Particle.vVelocity, Scale3(Acceleration, fFixedDelta));
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::VELOCITY_OVER_LIFETIME)
		{
			const float3_t Velocity = Evaluate_ModuleVector(
				State,
				Module,
				PreparedModule.Distribution(Module, 0u),
				fNormalizedAge,
				float3_t(1.f, 1.f, 1.f));

			if (PreparedModule.bAbsoluteVelocity)
			{
				Particle.vVelocity = CCoordinate_UE3::Convert_Position(Velocity);
				Particle.vVelocityScale = {1.f, 1.f, 1.f};
			}
			else
			{
				Particle.vVelocityScale =
					Multiply3(Particle.vVelocityScale, CCoordinate_UE3::Convert_AxisScale(Velocity));
			}
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::SIZE_MULTIPLY_LIFE)
		{
			if (PreparedModule.bUpdateEnabled)
			{
				Particle.vSize = Apply_SourceSizeLife(
					Element,
					PreparedModule.MultiplyAxis,
					Particle.vSize,
					Evaluate_ModuleVector(
						State,
						Module,
						PreparedModule.Distribution(Module, 0u),
						fNormalizedAge,
						float3_t(1.f, 1.f, 1.f)));
			}
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::SIZE_MULTIPLY_VELOCITY)
		{
			if (PreparedModule.bUpdateEnabled)
			{
				Particle.vSize = Apply_SourceSizeVelocity(
					Element,
					Particle.vSize,
					Multiply3(Particle.vVelocity, Particle.vVelocityScale),
					Evaluate_ModuleVector(
						State,
						Module,
						PreparedModule.Distribution(Module, 0u),
						fNormalizedAge,
						float3_t{}),
					PreparedModule.SizeVelocityMask,
					PreparedModule.SizeCapMin,
					PreparedModule.SizeCapMax);
			}
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::SIZE_SCALE_BY_TIME)
		{
			Particle.vSize = Multiply3(
				Particle.vSize,
				UE3_SizeToClient(
					Element,
					Evaluate_ModuleVector(
						State,
						Module,
						PreparedModule.Distribution(Module, 0u),
						Particle.fAgeSeconds,
						float3_t(1.f, 1.f, 1.f))));
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::SIZE_SCALE)
		{
			Particle.vSize = Multiply3(
				Particle.vSize,
				UE3_SizeToClient(
					Element,
					Evaluate_ModuleVector(
						State,
						Module,
						PreparedModule.Distribution(Module, 0u),
						fNormalizedAge,
						float3_t(1.f, 1.f, 1.f))));
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::COLOR_OVER_LIFE)
		{
			const float3_t Color = Evaluate_ModuleVector(
				State,
				Module,
				PreparedModule.Distribution(Module, 0u),
				fNormalizedAge,
				float3_t(1.f, 1.f, 1.f));
			const f32_t fAlpha =
				Evaluate_ModuleFloat(State, Module, PreparedModule.Distribution(Module, 1u), fNormalizedAge, 1.f);

			if (State.bWorldParameterColor)
			{
				Particle.SourceColorOperations.push_back(
					{PreparedModule.Distribution(Module, 0u),
					 PreparedModule.Distribution(Module, 1u),
					 {Color.x, Color.y, Color.z, fAlpha},
					 false});
			}

			Particle.vColor = {Color.x, Color.y, Color.z, fAlpha};
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::COLOR_SCALE_OVER_LIFE)
		{
			const f32_t fTime = PreparedModule.UseEmitterTime[0u] ? fEmitterTimeSeconds : fNormalizedAge;
			const float3_t Scale = Evaluate_ModuleVector(
				State,
				Module,
				PreparedModule.Distribution(Module, 0u),
				fTime,
				float3_t(1.f, 1.f, 1.f));
			const f32_t fAlpha =
				Evaluate_ModuleFloat(State, Module, PreparedModule.Distribution(Module, 1u), fTime, 1.f);

			if (State.bWorldParameterColor)
			{
				Particle.SourceColorOperations.push_back(
					{PreparedModule.Distribution(Module, 0u),
					 PreparedModule.Distribution(Module, 1u),
					 {Scale.x, Scale.y, Scale.z, fAlpha},
					 true});
			}

			Particle.vColor = {
				Particle.vColor.x * Scale.x,
				Particle.vColor.y * Scale.y,
				Particle.vColor.z * Scale.z,
				Particle.vColor.w * fAlpha};
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::MESH_ROTATION_RATE_MULTIPLY_LIFE)
		{
			Particle.vSourceMeshRotationRateScale = Multiply3(
				Particle.vSourceMeshRotationRateScale,
				Evaluate_ModuleVector(
					State,
					Module,
					PreparedModule.Distribution(Module, 0u),
					fNormalizedAge,
					float3_t(1.f, 1.f, 1.f)));
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::ROTATION_RATE_MULTIPLY_LIFE)
		{
			f32_t& fYawOrSpriteRollRateScale =
				bSourceVisualDecalParticle ? Particle.vRotationRateScale.y : Particle.vRotationRateScale.z;

			fYawOrSpriteRollRateScale *=
				Evaluate_ModuleFloat(State, Module, PreparedModule.Distribution(Module, 0u), fNormalizedAge, 1.f);
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::MESH_ROTATION_RATE_OVER_LIFE)
		{
			Particle.vSourceMeshRotationDegrees = Add3(
				Particle.vSourceMeshRotationDegrees,
				Scale3(
					Evaluate_ModuleVector(
						State,
						Module,
						PreparedModule.Distribution(Module, 0u),
						fNormalizedAge,
						float3_t{}),
					360.f * fFixedDelta * Element.Detail.Particle.SourceScale.fRotation));
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::CAMERA_OFFSET)
		{
			const f32_t fValue =
				Evaluate_ModuleFloat(State, Module, PreparedModule.Distribution(Module, 0u), fNormalizedAge, 0.f) *
				0.01f;

			if (PreparedModule.iCameraMethod == 1u)
			{
				Particle.fCameraOffset += fValue;
			}
			else if (PreparedModule.iCameraMethod == 2u)
			{
				Particle.fCameraOffset *= fValue;
			}
			else
			{
				Particle.fCameraOffset = fValue;
			}
		}
		// 판단 1-2. SOURCE_UPDATE_MODULE_KIND::SUB_UV 상태에 들어온 경우의 동작은 Apply_SourceSubUV 호출로 처리한다.
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::SUB_UV)
		{
			Apply_SourceSubUV(
				Element,
				State,
				Particle,
				Module,
				fNormalizedAge,
				false,
				fEmitterTimeSeconds,
				fFixedDelta,
				&PreparedModule);
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::PARAMETER_DYNAMIC)
		{
			f32_t* pValues = &Particle.vDynamicParameter.x;

			for (uint32_t iParameter = 0u; iParameter < 4u; ++iParameter)
			{
				if (!PreparedModule.Process[iParameter])
				{
					continue;
				}

				const f32_t fTime = PreparedModule.UseEmitterTime[iParameter] ? fEmitterTimeSeconds : fNormalizedAge;
				pValues[iParameter] =
					Evaluate_ModuleFloat(State, Module, PreparedModule.Distribution(Module, iParameter), fTime, 0.f);

				if (PreparedModule.ScaleVelocityByValue[iParameter])
				{
					pValues[iParameter] *= Length3(Particle.vVelocity);
				}
			}
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::ORBIT)
		{
			if (PreparedModule.Process[0u])
			{
				const f32_t fTime = PreparedModule.UseEmitterTime[0u] ? fEmitterTimeSeconds : fNormalizedAge;
				Particle.vOrbitOffset = Add3(
					Particle.vOrbitOffset,
					CCoordinate_UE3::Convert_Position(Evaluate_ModuleVector(
						State,
						Module,
						PreparedModule.Distribution(Module, 0u),
						fTime,
						float3_t{})));
			}

			if (PreparedModule.Process[1u])
			{
				const f32_t fTime = PreparedModule.UseEmitterTime[1u] ? fEmitterTimeSeconds : fNormalizedAge;
				Particle.vSourceOrbitRotationDegrees = Add3(
					Particle.vSourceOrbitRotationDegrees,
					Scale3(
						Evaluate_ModuleVector(
							State,
							Module,
							PreparedModule.Distribution(Module, 1u),
							fTime,
							float3_t{}),
						360.f));
			}

			if (PreparedModule.Process[2u])
			{
				const f32_t fTime = PreparedModule.UseEmitterTime[2u] ? fEmitterTimeSeconds : fNormalizedAge;

				// Cascade adds the sampled per-second rate to the orbit phase
				// each tick. Multiplying the latest rate by the entire age would
				// jump backwards on changing curves and re-count prior turns.
				// The birth frame owns age zero, just as a spawn-only rate does.
				const f32_t delta = Particle.iSpawnSimulationStep == m_iSimulationStep ? 0.f : fFixedDelta;
				Particle.vSourceOrbitRotationDegrees = Add3(
					Particle.vSourceOrbitRotationDegrees,
					Scale3(
						Evaluate_ModuleVector(
							State,
							Module,
							PreparedModule.Distribution(Module, 2u),
							fTime,
							float3_t{}),
						360.f * delta));
			}
		}
		// 판단 1-2-1. SOURCE_UPDATE_MODULE_KIND::KILL_HEIGHT 상태에 들어온 경우의 동작은 XMLoadFloat4x4 호출로 처리한다.
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::KILL_HEIGHT)
		{
			const matrix_t CurrentRoot = XMLoadFloat4x4(&ElementWorld);
			const matrix_t ParticleRoot =
				Element.Detail.Particle.bLocalSpace ? CurrentRoot : XMLoadFloat4x4(&Particle.SpawnRootWorld);
			float3_t WorldPosition{};

			XMStoreFloat3(&WorldPosition, XMVector3TransformCoord(XMLoadFloat3(&Particle.vPosition), ParticleRoot));
			float Height =
				.01f *
				Evaluate_ModuleFloat(State, Module, PreparedModule.Distribution(Module, 0u), fEmitterTimeSeconds, 0.f);

			if (!SourceBool(Module, "babsolute", false))
			{
				float3_t Plane(0.f, Height, 0.f);

				XMStoreFloat3(&Plane, XMVector3TransformCoord(XMLoadFloat3(&Plane), CurrentRoot));
				Height = Plane.y;
			}

			if (SourceBool(Module, "bfloor", false) ? WorldPosition.y < Height : WorldPosition.y > Height)
			{
				Particle.fAgeSeconds = Particle.fLifeTimeSeconds;
			}
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::KILL_LENGTH)
		{
			// Source Length is the travelled distance from the spawn point in cm.
			const float Length =
				.01f *
				Evaluate_ModuleFloat(State, Module, PreparedModule.Distribution(Module, 0u), fEmitterTimeSeconds, 0.f);

			if (Length > 0.f && Length3(Subtract3(Particle.vPosition, Particle.vSpawnPosition)) > Length)
			{
				Particle.fAgeSeconds = Particle.fLifeTimeSeconds;
			}
		}
		// 판단 1-2-1-1. SOURCE_UPDATE_MODULE_KIND::ATTRACTOR_POINT 상태에 들어온 경우의 동작은 Convert_Position 호출로 처리한다.
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::ATTRACTOR_POINT)
		{
			float3_t Point = CCoordinate_UE3::Convert_Position(Evaluate_ModuleVector(
				State,
				Module,
				PreparedModule.Distribution(Module, 0u),
				fEmitterTimeSeconds,
				float3_t{}));
			const matrix_t CurrentRoot = XMLoadFloat4x4(&ElementWorld);
			const matrix_t ParticleRoot =
				Element.Detail.Particle.bLocalSpace ? CurrentRoot : XMLoadFloat4x4(&Particle.SpawnRootWorld);

			if (!SourceBool(Module, "buseworldspaceposition", false))
			{
				XMStoreFloat3(&Point, XMVector3TransformCoord(XMLoadFloat3(&Point), CurrentRoot));
			}

			XMStoreFloat3(
				&Point,
				XMVector3TransformCoord(XMLoadFloat3(&Point), XMMatrixInverse(nullptr, ParticleRoot)));

			const float3_t Delta = Subtract3(Point, Particle.vPosition);
			const float Distance = Length3(Delta);
			const float Range =
				.01f *
				Evaluate_ModuleFloat(State, Module, PreparedModule.Distribution(Module, 1u), fEmitterTimeSeconds, 0.f);

			if (Range > 0.f && Distance > 1.e-6f && Distance < Range)
			{
				float Strength = .01f * Evaluate_ModuleFloat(
											State,
											Module,
											PreparedModule.Distribution(Module, 2u),
											fEmitterTimeSeconds,
											0.f);

				if (SourceBool(Module, "strengthbydistance", false))
				{
					Strength *= 1.f - Distance / Range;
				}

				const float3_t Pull = Scale3(Delta, Strength * fFixedDelta / Distance);
				Particle.vVelocity = Add3(Particle.vVelocity, Pull);

				if (SourceBool(Module, "baffectbasevelocity", false))
				{
					Particle.vBaseVelocity = Add3(Particle.vBaseVelocity, Pull);
				}
			}
		}
		else if (Kind == SOURCE_UPDATE_MODULE_KIND::VORTEX)
		{
			const f32_t fPower =
				PreparedModule.fPower *
				Evaluate_ModuleFloat(State, Module, PreparedModule.Distribution(Module, 0u), fNormalizedAge, 1.f);
			const float3_t Radial = Normalize3(Particle.vPosition);
			const float3_t Tangent(-Radial.z, 0.f, Radial.x);
			Particle.vVelocity = Add3(Particle.vVelocity, Scale3(Tangent, fPower * 0.01f * fFixedDelta));
		}
	}

	const f32_t fSourceRotationScale = Element.Detail.Particle.SourceScale.fRotation;
	Particle.vRotationDegrees = Add3(
		Particle.vRotationDegrees,
		Scale3(
			Multiply3(Particle.vRotationRateDegreesPerSecond, Particle.vRotationRateScale),
			fFixedDelta * fSourceRotationScale));
	Particle.vSourceMeshRotationDegrees = Add3(
		Particle.vSourceMeshRotationDegrees,
		Scale3(
			Multiply3(Particle.vSourceMeshRotationRateDegreesPerSecond, Particle.vSourceMeshRotationRateScale),
			fFixedDelta * fSourceRotationScale));
}

// 호출 위치 · CEffectPlayback::Update_Particles
// fDistance 값이 Attractor.fConvergenceRadius 이하인 경우 빈 값을 반환한다. Add3에 SourceWorldVelocity, Particle.vTargetAttractorWorldVelocity를 인자로 전달한다.
float3_t CEffectPlayback::Apply_TargetAttractor(
	const EFFECT_ELEMENT_DESC& Element,
	PARTICLE_STATE& Particle,
	const f32_t fNormalizedAge,
	const f32_t fFixedDelta,
	const float4x4_t& ElementWorld,
	const float4x4_t& RootWorld)
{
	const EFFECT_PARTICLE_TARGET_ATTRACTOR_DESC& Attractor = Element.Detail.Particle.TargetAttractor;
	const float3_t SourceLocalVelocity = Multiply3(Particle.vVelocity, Particle.vVelocityScale);

	if (!Attractor.bEnabled || fNormalizedAge < Attractor.vActiveNormalized.x ||
		fNormalizedAge > Attractor.vActiveNormalized.y)
	{
		Particle.vTargetAttractorWorldVelocity = {};
		return SourceLocalVelocity;
	}

	const float4x4_t& ParticleRoot = Element.Detail.Particle.bLocalSpace ? ElementWorld : Particle.SpawnRootWorld;
	const matrix_t ParticleRootMatrix = XMLoadFloat4x4(&ParticleRoot);
	const matrix_t InverseParticleRoot = Inverse_ParticleRoot(ParticleRoot);
	const float3_t SourceWorldVelocity = Transform_Normal(SourceLocalVelocity, ParticleRootMatrix);
	float3_t TargetWorld{};

	// 판단 1. 목표점이 루트 기준이면 월드로 옮겨 입자와 같은 공간에서 거리를 구한다. 수렴 반경과 최대 속도도 같은 공간에서 적용한 뒤 입자 기준 속도로 돌려준다.
	if (EFFECT_PARTICLE_ATTRACTOR_TARGET_SPACE::ROOT_LOCAL == Attractor.eTargetSpace)
	{
		TargetWorld = Transform_Coord(Attractor.vTargetOffset, XMLoadFloat4x4(&RootWorld));
	}
	else
	{
		TargetWorld = Transform_Coord(Attractor.vTargetOffset, XMLoadFloat4x4(&ElementWorld));
	}

	const float3_t PositionWorld = Transform_Coord(Particle.vPosition, ParticleRootMatrix);
	const float3_t Delta = Subtract3(TargetWorld, PositionWorld);
	const f32_t fDistance = Length3(Delta);
	float3_t EffectiveWorldVelocity = Add3(SourceWorldVelocity, Particle.vTargetAttractorWorldVelocity);

	if (fDistance <= Attractor.fConvergenceRadius)
	{
		Particle.vPosition = Transform_Coord(TargetWorld, InverseParticleRoot);
		Particle.vTargetAttractorWorldVelocity = Scale3(SourceWorldVelocity, -1.f);
		return {};
	}

	const float3_t Direction = Scale3(Delta, 1.f / fDistance);
	const float3_t Tangent = Normalize3(float3_t(-Direction.z, 0.f, Direction.x));
	const float3_t Acceleration =
		Add3(Scale3(Direction, Attractor.fRadialAcceleration), Scale3(Tangent, Attractor.fTangentialAcceleration));

	EffectiveWorldVelocity = Add3(EffectiveWorldVelocity, Scale3(Acceleration, fFixedDelta));

	/* Use the stopping distance implied by the authored speed/acceleration as
	   the arrival zone. Damping is therefore independent of frame rate and does
	   not introduce another guessed distance field. */
	const f32_t fStoppingDistance =
		Attractor.fRadialAcceleration > 1.e-6f
			? Attractor.fMaximumSpeed * Attractor.fMaximumSpeed / (2.f * Attractor.fRadialAcceleration)
			: Attractor.fConvergenceRadius;
	const f32_t fBrakingRadius = (std::max)(Attractor.fConvergenceRadius, fStoppingDistance);
	const f32_t fArrivalWeight =
		Clamp01((fBrakingRadius - (fDistance - Attractor.fConvergenceRadius)) / fBrakingRadius);
	const f32_t fDamping = (std::max)(0.f, 1.f - Attractor.fArrivalDamping * fArrivalWeight * fFixedDelta);
	EffectiveWorldVelocity = Scale3(EffectiveWorldVelocity, fDamping);

	const f32_t fSpeed = Length3(EffectiveWorldVelocity);

	if (fSpeed > Attractor.fMaximumSpeed)
	{
		EffectiveWorldVelocity = Scale3(EffectiveWorldVelocity, Attractor.fMaximumSpeed / fSpeed);
	}

	/* Preserve the authored tangent until the final radial step.  At that
	   boundary, remove the tangent as well so a particle cannot orbit forever
	   just outside the capture radius without ever entering it. */
	const f32_t fRadialSpeed = EffectiveWorldVelocity.x * Direction.x + EffectiveWorldVelocity.y * Direction.y +
							   EffectiveWorldVelocity.z * Direction.z;
	const f32_t fMaximumRadialSpeed = (fDistance - Attractor.fConvergenceRadius) / fFixedDelta;

	if (fRadialSpeed > fMaximumRadialSpeed)
	{
		EffectiveWorldVelocity = Scale3(Direction, fMaximumRadialSpeed);
	}

	Particle.vTargetAttractorWorldVelocity = Subtract3(EffectiveWorldVelocity, SourceWorldVelocity);

	return Transform_Normal(EffectiveWorldVelocity, InverseParticleRoot);
}

NS_END
