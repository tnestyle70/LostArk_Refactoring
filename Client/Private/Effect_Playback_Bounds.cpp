#include "Effect_Playback_Internal.h"

// 반복 이펙트를 화면 밖에서 생략해도 되는지 판단하는 정적 범위를 구한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

static f64_t Get_MatrixNorm(const float4x4_t& Matrix)
{
	f64_t Maximum = 0.0;

	// 판단 1. 행렬의 축이 기울어진 경우까지 포함해 길이가 늘어날 수 있는 최대 배율을 보수적으로 구한다.
	for (size_t i = 0u; i < 3u; ++i)
	{
		f64_t Sum = 0.0;

		for (size_t j = 0u; j < 3u; ++j)
		{
			f64_t Dot = 0.0;

			for (size_t k = 0u; k < 3u; ++k)
			{
				Dot += f64_t(Matrix.m[i][k]) * Matrix.m[j][k];
			}

			Sum += std::abs(Dot);
		}

		Maximum = (std::max)(Maximum, Sum);
	}

	return std::sqrt(Maximum);
}

// 각 좌표축에서 가능한 최소값과 최대값을 함께 누적해 입자 이동과 크기의 상한을 구한다.
struct SOURCE_LOOP_RANGE final
{
	void Include(const f32_t* Values, size_t Components)
	{
		for (size_t Axis = 0u; Axis < Components; ++Axis)
		{
			Low[Axis] = (std::min)(Low[Axis], f64_t(Values[Axis]));
			High[Axis] = (std::max)(High[Axis], f64_t(Values[Axis]));
		}
	}

	// 지정한 축의 하한·상한 절댓값 중 더 큰 값을 반환해 그 축의 최대 크기를 얻는다.
	f64_t Abs(size_t Axis) const
	{
		return (std::max)(std::abs(Low[Axis]), std::abs(High[Axis]));
	}
	// 세 축의 절대값을 제곱해 합산한 뒤 제곱근을 취해 범위 벡터의 길이를 구한다.
	f64_t Norm() const
	{
		return std::sqrt(Abs(0u) * Abs(0u) + Abs(1u) * Abs(1u) + Abs(2u) * Abs(2u));
	}
	array<f64_t, 3u> Low{}, High{};
};

static bool_t Read_DistributionRange(const EFFECT_DISTRIBUTION_DESC& Desc, SOURCE_LOOP_RANGE& Range)
{
	string Error;

	// 판단 1. size_t도 Desc를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Desc.Keys.empty() || Desc.iOperation < 1u || Desc.iOperation > 3u ||
		Desc.eParameterBinding != EFFECT_DISTRIBUTION_PARAMETER_BINDING::NONE || !Desc.strParameterName.empty() ||
		(!Desc.strSourceClass.empty() && Desc.strSourceClass != "distributionvectoruniformrange" &&
		 Desc.strSourceClass != "distributionvectorparticleparameter" &&
		 Desc.strSourceClass != "distributionfloatparticleparameter") ||
		!CEffectDistribution::Validate(Desc, Error))
	{
		return false;
	}

	Range = {};

	const size_t Components = (std::min)(size_t(3u), size_t(Desc.iComponentCount));

	for (size_t Axis = 0u; Axis < Components; ++Axis)
	{
		Range.Low[Axis] = (numeric_limits<f64_t>::max)();
		Range.High[Axis] = -(numeric_limits<f64_t>::max)();
	}

	if (Desc.LookupTable.empty())
	{
		Range.Include(&Desc.vDefaultMinimum.x, Components);

		if (Desc.iOperation >= 2u)
		{
			Range.Include(&Desc.vDefaultMaximum.x, Components);
		}
	}
	else
	{
		const size_t Chunk = Desc.iLookupTableChunkSize != 0u
								 ? Desc.iLookupTableChunkSize
								 : Desc.iComponentCount * (Desc.iOperation >= 2u ? 2u : 1u);

		if (Chunk < Desc.iComponentCount * (Desc.iOperation >= 2u ? 2u : 1u) || Desc.LookupTable.size() < 2u + Chunk)
		{
			return false;
		}

		for (size_t Start = 2u; Start + Chunk <= Desc.LookupTable.size(); Start += Chunk)
		{
			Range.Include(Desc.LookupTable.data() + Start, Components);

			if (Desc.iOperation >= 2u)
			{
				Range.Include(Desc.LookupTable.data() + Start + Desc.iComponentCount, Components);
			}
		}
	}

	for (size_t Axis = 0u; Axis < 3u; ++Axis)
	{
		if (!std::isfinite(Range.Abs(Axis)) || Range.Abs(Axis) > 1.e6)
		{
			return false;
		}
	}

	return true;
}

// 전체 분포의 유효성은 모듈 순회 때 먼저 확인한다. 경로가 없으면 해당 물리량의 기본값을 사용한다.
static SOURCE_LOOP_RANGE Get_ModuleRange(
	const EFFECT_SOURCE_MODULE_DESC& Module, const string_view Path, const f64_t Fallback = 0.0)
{
	SOURCE_LOOP_RANGE Result;
	Result.Low.fill(Fallback);
	Result.High.fill(Fallback);

	if (const auto* Desc = Find_SourceDistribution(&Module, Path))
	{
		Read_DistributionRange(*Desc, Result);
	}

	return Result;
}

static bool_t Is_ZeroTransformVector(const float3_t& Value)
{
	return Value.x == 0.f && Value.y == 0.f && Value.z == 0.f;
}

// 루트가 고정된 반복 스프라이트에만 적용한다. 외부 입력이나 지원하지 않는 모듈이 있으면
// 반경 추정을 중지하고 호출자가 기존 시뮬레이션을 계속하도록 false를 돌려준다.
bool_t CEffectPlayback::Try_GetStaticSourceLoopBounds(
	const EFFECT_DOCUMENT_DESC& Document, const float4x4_t& RootWorld, f32_t& outWorldRadius)
{
	outWorldRadius = 0.f;

	if (Document.Elements.empty() || !Document.ModelCues.empty() || Document.SourceModelPreview ||
		!Document.OwnerControls.empty() || !Document.RuntimeExtensions.Is_Empty() ||
		Document.ParticleSystem.fUniformScaleMultiplier != 1.f || Document.ParticleSystem.fYawOffsetDegrees != 0.f ||
		Document.ParticleSystem.fDirectionYawDegrees != 0.f || Document.ParticleSystem.fInitialSpeedMultiplier != 1.f)
	{
		return false;
	}

	for (const auto& Row : RootWorld.m)
	{
		for (const f32_t Value : Row)
		{
			// 판단 1. Value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(Value) || std::abs(Value) > 1.e6f)
			{
				return false;
			}
		}
	}

	if (RootWorld._14 != 0.f || RootWorld._24 != 0.f || RootWorld._34 != 0.f || RootWorld._44 != 1.f)
	{
		return false;
	}

	float4x4_t Inverse;

	XMStoreFloat4x4(&Inverse, XMMatrixInverse(nullptr, XMLoadFloat4x4(&RootWorld)));

	for (const auto& Row : Inverse.m)
	{
		for (const f32_t Value : Row)
		{
			if (!std::isfinite(Value))
			{
				return false;
			}
		}
	}

	const f64_t RootNorm = Get_MatrixNorm(RootWorld);
	const f64_t InverseNorm = Get_MatrixNorm(Inverse) * 1.001;

	if (RootNorm < 1.e-4 || RootNorm > 1.e4 || InverseNorm > 1.e4 || RootNorm * InverseNorm > 1.e4)
	{
		return false;
	}

	f64_t Radius = 0.0;

	for (const auto& Element : Document.Elements)
	{
		const auto& Recipe = Element.SourceRecipe;
		const auto& Detail = Element.Detail;
		const auto& Transform = Detail.Transform;
		const auto& Lerp = Detail.LinearLerp;

		// 판단 1-1. 고정 간격 위치를 역산하는 경로는 지정된 Sprite 형태·루프·좌표계·회전·배율 조건을 전제로 한다.
		// 기본 상태가 아니거나 다른 attractor가 개입하면 역산을 시도하지 않는다.
		if (Element.eKind != EFFECT_ELEMENT_KIND::PARTICLE || !Recipe.bEnabled || Recipe.strRendererShape != "sprite" ||
			Recipe.iEmitterLoopCount != 0u || Element.Renderer.eType != EFFECT_RENDERER_TYPE::END ||
			Element.Renderer.eSourceSpace != EFFECT_SOURCE_SPACE::END || Recipe.Modules.size() > 128u ||
			!Recipe.LocalReferenceBindings.empty() || Is_MeshParticle(Element) || !Element.RuntimeCarrier.Is_Empty() ||
			Element.SourcePresentation.bEnabled || Element.ActionCueAttachment.bEnabled ||
			Element.TransformInheritance.bEnabled || Element.SourceTransformTrack ||
			!Element.AuthoringOverrides.Is_Empty() || Element.Material.Execution.bEnabled ||
			Element.eCompositionLayer != EFFECT_COMPOSITION_LAYER::NORMAL ||
			!Is_ZeroTransformVector(Transform.vPosition) || !Is_ZeroTransformVector(Transform.vRotationDegrees) ||
			!Is_ZeroTransformVector(Transform.vRevolutionDegreesPerSecond) ||
			!Is_ZeroTransformVector(Transform.vVelocityPerSecond) || Transform.vScale.x != 1.f ||
			Transform.vScale.y != 1.f || Transform.vScale.z != 1.f || Lerp.bPosition || Lerp.bRotation ||
			Lerp.bRevolution || Lerp.bScale || Lerp.bVelocity || Detail.Sprite.bFollowEmitterAxisRotation ||
			!Detail.Particle.SourceScale.Is_Default() || Detail.Particle.TargetAttractor.bEnabled ||
			Detail.Particle.fFixedCenterSpacingWorldUnits != 0.f)
		{
			return false;
		}

		f64_t Position = 0.0, Velocity = 0.0, Acceleration = 0.0;
		f64_t MinimumLife = 0.0, MaximumLife = 0.0, VelocityScale = 1.0, CameraOffset = 0.0;
		array<f64_t, 3u> BaseSize{};
		bool_t HasStartSize = false;

		for (const auto& Module : Recipe.Modules)
		{
			// Exact class whitelist: newly supported simulation modules must add
			// their envelope here before they may benefit from offscreen suspension.
			const auto& Name = Module.strClassName;
			static constexpr string_view Allowed[] = {
				"particlemodulerequired",
				"particlemodulespawn",
				"particlemodulelifetime",
				"particlemodulelocation",
				"particlemodulelocationprimitivecylinder",
				"particlemodulevelocity",
				"particlemodulevelocitycone",
				"particlemoduleacceleration",
				"particlemodulevelocityoverlifetime",
				"particlemodulesize",
				"particlemodulesizemultiplylife",
				"particlemodulesizemultiplyvelocity",
				"particlemodulecameraoffset",
				"particlemodulerotation",
				"particlemodulerotationrate",
				"particlemoduleorientationaxislock",
				"particlemodulecolor",
				"particlemodulecoloroverlife",
				"particlemodulecolorscaleoverlife",
				"particlemodulesubuv",
				"particlemoduleparameterdynamic"};

			if (std::find(std::begin(Allowed), std::end(Allowed), Name) == std::end(Allowed))
			{
				return false;
			}

			for (const auto& Distribution : Module.Distributions)
			{
				SOURCE_LOOP_RANGE Unused;

				if (!Read_DistributionRange(Distribution, Unused))
				{
					return false;
				}
			}

			for (const auto& Literal : Module.Literals)
			{
				if (Literal.eKind == EFFECT_SOURCE_LITERAL_KIND::NUMBER &&
					(!std::isfinite(Literal.fNumber) || std::abs(Literal.fNumber) > 1.e6))
				{
					return false;
				}
			}

			if (!SourceModule_Enabled(Module))
			{
				continue;
			}

			if (Name == "particlemodulelifetime")
			{
				const auto Life = Get_ModuleRange(Module, "lifetime");
				MinimumLife += (std::max)(0.0, Life.Low[0]);
				MaximumLife += (std::max)(0.0, Life.High[0]);
			}
			else if (Name == "particlemodulelocation")
			{
				Position += 0.01 * Get_ModuleRange(Module, "startlocation").Norm();
			}
			else if (Name == "particlemodulelocationprimitivecylinder")
			{
				const f64_t R = Get_ModuleRange(Module, "startradius").Abs(0u),
							H = 0.5 * Get_ModuleRange(Module, "startheight").Abs(0u);
				const f64_t Offset = 0.01 * std::sqrt(R * R + H * H);
				Position += 0.01 * Get_ModuleRange(Module, "startlocation").Norm() + Offset;

				if (SourceBool(Module, "velocity", false))
				{
					Velocity += Offset * Get_ModuleRange(Module, "velocityscale").Abs(0u);
				}
			}
			else if (Name == "particlemodulevelocity" || Name == "particlemodulevelocitycone")
			{
				const f64_t Space =
					Detail.Particle.bLocalSpace && SourceBool(Module, "binworldspace", false) ? InverseNorm : 1.0;

				Velocity += 0.01 * Space *
							(Name == "particlemodulevelocity" ? Get_ModuleRange(Module, "startvelocity").Norm()
															  : Get_ModuleRange(Module, "velocity").Abs(0u));

				if (Name == "particlemodulevelocity")
				{
					Velocity += 0.01 * Get_ModuleRange(Module, "startvelocityradial").Abs(0u);
				}
			}
			else if (Name == "particlemoduleacceleration")
			{
				Acceleration += 0.01 * Get_ModuleRange(Module, "acceleration").Norm() *
								(SourceBool(Module, "balwaysinworldspace", false) ? InverseNorm : 1.0);
			}
			else if (Name == "particlemodulevelocityoverlifetime")
			{
				const auto Value = Get_ModuleRange(Module, "veloverlife", 1.0);

				if (SourceBool(Module, "absolute", false) || SourceBool(Module, "babsolute", false))
				{
					Velocity += 0.01 * Value.Norm();
				}
				else
				{
					VelocityScale *= (std::max)({1.0, Value.Abs(0u), Value.Abs(1u), Value.Abs(2u)});
				}
			}
			else if (Name == "particlemodulesize")
			{
				const auto* Desc = Find_SourceDistribution(&Module, "startsize");

				if (Desc && !Is_SourceNullCdoDistribution(*Desc, 3u))
				{
					HasStartSize = true;

					const auto Value = Get_ModuleRange(Module, "startsize");

					for (size_t Axis = 0u; Axis < 3u; ++Axis)
					{
						BaseSize[Axis] += 0.01 * Value.Abs(Axis);
					}
				}
			}
			else if (Name == "particlemodulecameraoffset")
			{
				const auto Method = SourceString(Module, "updatemethod");

				if (Method.ends_with("additive") || Method.ends_with("scalar"))
				{
					return false;
				}

				CameraOffset = (std::max)(CameraOffset, 0.01 * Get_ModuleRange(Module, "cameraoffset").Abs(0u));
			}
		}

		// Zero source lifetime is immortal. At most 60 seconds bounds the number
		// of float age/position additions; one percent plus two birth steps covers
		// their roundoff and the birth step that integrates before age advances.
		if (!HasStartSize || MinimumLife <= 0.0 || MaximumLife > 60.0)
		{
			return false;
		}

		const f64_t Horizon = (std::max)(0.001, MaximumLife) * 1.01 + 2.0 * FIXED_STEP_SECONDS;
		const f64_t MaximumSpeed = (Velocity + Horizon * Acceleration) * VelocityScale;

		// Spawn mutates the live size in source order; update starts from the
		// sum of StartSize modules. Evaluate both paths instead of applying a
		// later cap to size that a later spawn module has not added yet.
		array<f64_t, 3u> MaximumSize{};

		for (const bool_t Spawn : {true, false})
		{
			array<f64_t, 3u> Size = Spawn ? array<f64_t, 3u>{} : BaseSize;

			for (const auto& Module : Recipe.Modules)
			{
				if (!SourceModule_Enabled(Module))
				{
					continue;
				}

				const bool_t Start = Module.strClassName == "particlemodulesize";
				const bool_t ByVelocity = Module.strClassName == "particlemodulesizemultiplyvelocity";

				if (Start && !Spawn)
				{
					continue;
				}

				// 판단 2. 이번 순회가 찾는 이름은 "particlemodulesizemultiplylife"다. Module.strClassName가 다른 항목에는 같은 처리를 적용하지
				// 않는다.
				if (!Start && !ByVelocity && Module.strClassName != "particlemodulesizemultiplylife")
				{
					continue;
				}

				if (!Start && !SourceBool(Module, Spawn ? "bspawnmodule" : "bupdatemodule", true))
				{
					continue;
				}

				SOURCE_LOOP_RANGE Value;
				Value.Low.fill(Start || ByVelocity ? 0.0 : 1.0);
				Value.High = Value.Low;

				const auto* Desc = Find_SourceDistribution(
					&Module,
					Start ? "startsize" : (ByVelocity ? "velocitymultiplier" : "lifemultiplier"));

				if (Start && (!Desc || Is_SourceNullCdoDistribution(*Desc, 3u)))
				{
					continue;
				}

				if (Desc)
				{
					Read_DistributionRange(*Desc, Value);
				}

				static constexpr string_view Masks[] = {"multiplyx", "multiplyy", "multiplyz"};
				static constexpr string_view MinCaps[] = {"capminsize.x", "capminsize.y", "capminsize.z"};
				static constexpr string_view MaxCaps[] = {"capmaxsize.x", "capmaxsize.y", "capmaxsize.z"};

				for (size_t Axis = 0u; Axis < 3u; ++Axis)
				{
					if (Start)
					{
						Size[Axis] += 0.01 * Value.Abs(Axis);
						continue;
					}

					if (!SourceBool(Module, Masks[Axis], true))
					{
						continue;
					}

					Size[Axis] *= Value.Abs(Axis) * (ByVelocity ? MaximumSpeed * 100.0 : 1.0);

					if (ByVelocity)
					{
						const f64_t Minimum = 0.01 * SourceNumber(Module, MinCaps[Axis], 0.f);
						const f64_t Maximum = 0.01 * SourceNumber(Module, MaxCaps[Axis], 0.f);

						if (Minimum > 0.0)
						{
							Size[Axis] = (std::max)(Size[Axis], Minimum);
						}

						// A positive lower cap removes negative values, so the upper
						// cap can now reduce the absolute envelope safely.
						if (Maximum > 0.0 && Minimum > 0.0)
						{
							Size[Axis] = (std::min)(Size[Axis], Maximum);
						}
					}
				}
			}

			for (size_t Axis = 0u; Axis < 3u; ++Axis)
			{
				MaximumSize[Axis] = (std::max)(MaximumSize[Axis], Size[Axis]);
			}
		}

		EFFECT_PARTICLE_SPRITE_ALIGNMENT Alignment;
		float2_t Pivot;
		bool_t ImageFlipping;

		Resolve_SourceSpritePresentation(Element, Alignment, Pivot, ImageFlipping);

		if (!std::isfinite(Pivot.x) || !std::isfinite(Pivot.y))
		{
			return false;
		}

		// Renderer square/fixed-axis fallback can copy X into Y. Each billboard
		// basis is unit length; the triangle inequality also covers pivot shifts.
		const f64_t Extent = (std::max)({MaximumSize[0], MaximumSize[1], MaximumSize[2]}) *
							 (1.0 + std::abs(0.5 - Pivot.x) + std::abs(0.5 - Pivot.y));

		Radius = (std::max)(Radius, RootNorm * (Position + Horizon * MaximumSpeed + Extent) + CameraOffset);
	}

	// Reserve arithmetic/camera-basis error and world translation cancellation.
	Radius =
		Radius * 1.02 + 1.e-4 * (1.0 + std::abs(RootWorld._41) + std::abs(RootWorld._42) + std::abs(RootWorld._43));

	if (!std::isfinite(Radius) || Radius <= 0.0 || Radius > 1.e6)
	{
		return false;
	}

	outWorldRadius = std::nextafter(static_cast<f32_t>(Radius), (numeric_limits<f32_t>::infinity)());

	return true;
}

NS_END
