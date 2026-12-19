#include "Effect_Playback_Internal.h"

// 원본 모듈의 선언 순서로 입자의 생성 시점 속성을 정한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

template <class Particle> static bool Is_LiveProviderParticle(const Particle& Value)
{
	return std::isfinite(Value.fLifeTimeSeconds) && Value.fLifeTimeSeconds > 0.f && Value.fAgeSeconds >= 0.f &&
		   Value.fAgeSeconds < Value.fLifeTimeSeconds;
}

static f32_t Select_DirectionAxis(f32_t fRandom, bool_t bPositive, bool_t bNegative) noexcept
{
	if (bPositive && bNegative)
	{
		return -1.f + 2.f * fRandom;
	}

	if (bPositive)
	{
		return fRandom;
	}

	if (bNegative)
	{
		return -fRandom;
	}

	return 0.f;
}

static f32_t Restrict_Axis(f32_t Value, bool_t bPositive, bool_t bNegative) noexcept
{
	if (bPositive && bNegative)
	{
		return Value;
	}

	if (bPositive)
	{
		return std::abs(Value);
	}

	if (bNegative)
	{
		return -std::abs(Value);
	}

	return 0.f;
}

// 호출 위치 · CEffectPlayback::Spawn_Particles
// 역행렬을 구한다. 계산 입력은 nullptr, XMLoadFloat4x4(&ElementWorld)이다. Locations 항목을 first 값의 오름차순으로 정렬한다.
void CEffectPlayback::Apply_SourceSpawnModules(
	const EFFECT_ELEMENT_DESC& Element,
	ELEMENT_STATE& State,
	PARTICLE_STATE& Particle,
	const f32_t fEmitterTimeSeconds,
	const float4x4_t& ElementWorld,
	const float4x4_t& RootWorld,
	const SOURCE_SPAWN_RECIPE& PreparedRecipe)
{
	if (PreparedRecipe.bNullDynamicParameter)
	{
		Particle.vDynamicParameter = {1.f, 1.f, 1.f, 1.f};
	}

	if (!PreparedRecipe.bHasStartSize)
	{
		const auto& Desc = Element.Detail.Particle;
		Particle.vBaseSize = {Desc.vStartSize.x, Desc.vStartSize.y, 0.5f * (Desc.vStartSize.x + Desc.vStartSize.y)};
		Particle.vSize = Particle.vBaseSize;
	}

	const bool_t bSourceVisualDecalParticle =
		Is_SourceVisualDecalParticle(Element, Is_SourceVisualProgramElementAdmitted(Element));

	for (const SOURCE_SPAWN_RECIPE::MODULE& PreparedModule : PreparedRecipe.Modules)
	{
		const auto& Module = Element.SourceRecipe.Modules[PreparedModule.iModuleIndex];
		const auto Kind = PreparedModule.eKind;

		if (Kind == SOURCE_SPAWN_MODULE_KIND::LIFETIME)
		{
			Particle.fLifeTimeSeconds +=
				(std::max)(0.f, Evaluate_ModuleFloat(State, Module, "lifetime", fEmitterTimeSeconds, 0.f));
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::LOCATION_EMITTER)
		{
			// A source module whose named emitter is absent performs no location update.
			if (SourceBool(Module, "runtime.sourceprovidermissing", false))
			{
				continue;
			}

			Particle.bSourceEmitterLocationResolved = false;

			const string ProviderId(SourceString(Module, "runtime.providerelementid"));
			const auto ProviderIndex = m_pPreparedResources->ParticleProviderElementIndices.find(ProviderId);
			const auto ProviderState = m_States.find(ProviderId);

			// 판단 1. m_pPreparedResources->ParticleProviderElementIndices의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저
			// 처리한다.
			if (ProviderIndex == m_pPreparedResources->ParticleProviderElementIndices.end() ||
				ProviderState == m_States.end())
			{
				continue;
			}

			const auto& Provider = Get_StagedDocument().Elements[ProviderIndex->second];
			const auto& ProviderParticles = ProviderState->second.Particles;

			const uint32_t ActiveCount = static_cast<uint32_t>(
				std::ranges::count_if(ProviderParticles, Is_LiveProviderParticle<PARTICLE_STATE>));

			if (0u == ActiveCount)
			{
				continue;
			}

			uint32_t SelectedIndex = 0u;

			if (Is_SourceEmitterDirect(Module))
			{
				SelectedIndex = static_cast<uint32_t>(State.Particles.size());

				if (SelectedIndex >= ActiveCount)
				{
					continue;
				}
			}
			else if (SourceString(Module, "selectionmethod") == "elesm_random")
			{
				// UE3 truncates appSRand() * ActiveParticles, then clamps the endpoint.
				SelectedIndex =
					(std::min)(ActiveCount - 1u, static_cast<uint32_t>(Next_ModuleRandom(State, Module) * ActiveCount));
			}
			else
			{
				// UE3's per-module sequential payload increments before selecting.
				auto& Cursor = State.LocationEmitterNextIndices[Module.strStableId];
				Cursor = Cursor + 1u >= ActiveCount ? 0u : Cursor + 1u;
				SelectedIndex = Cursor;
			}

			uint32_t LiveIndex = 0u;

			for (const auto& SourceParticle : ProviderParticles)
			{
				if (!Is_LiveProviderParticle(SourceParticle))
				{
					continue;
				}

				if (LiveIndex++ != SelectedIndex)
				{
					continue;
				}

				const float4x4_t ProviderWorld = Provider.Detail.Particle.bLocalSpace
													 ? Evaluate_ElementWorld(Provider, m_fSampleTimeSeconds, RootWorld)
													 : SourceParticle.SpawnRootWorld;
				const float3_t WorldPosition =
					Transform_Coord(SourceParticle.vPosition, XMLoadFloat4x4(&ProviderWorld));
				const matrix_t InverseElementWorld = XMMatrixInverse(nullptr, XMLoadFloat4x4(&ElementWorld));
				Particle.vPosition = Transform_Coord(WorldPosition, InverseElementWorld);

				if (SourceBool(Module, "inheritsourcevelocity", false))
				{
					const float3_t SourceVelocity = Multiply3(SourceParticle.vVelocity, SourceParticle.vVelocityScale);
					const float3_t WorldVelocity = Transform_Normal(SourceVelocity, XMLoadFloat4x4(&ProviderWorld));
					Particle.vVelocity = Add3(
						Particle.vVelocity,
						Scale3(
							Transform_Normal(WorldVelocity, InverseElementWorld),
							SourceNumber(Module, "inheritsourcevelocityscale", 1.f)));
				}

				Particle.bSourceEmitterLocationResolved = true;
				break;
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::LOCATION)
		{
			Particle.vPosition = Add3(
				Particle.vPosition,
				CCoordinate_UE3::Convert_Position(
					Evaluate_ModuleVector(State, Module, "startlocation", fEmitterTimeSeconds, float3_t{})));
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::LOCATION_DIRECT)
		{
			const float3_t Location = Evaluate_ModuleVector(State, Module, "location", fEmitterTimeSeconds, float3_t{});
			const float3_t Offset =
				Evaluate_ModuleVector(State, Module, "locationoffset", fEmitterTimeSeconds, float3_t{});
			const float3_t Scale =
				Is_Warlord17090ChainTypedScaleIdentity(Element, Module)
					? float3_t(1.f, 1.f, 1.f)
					: Evaluate_ModuleVector(State, Module, "scalefactor", fEmitterTimeSeconds, float3_t(1.f, 1.f, 1.f));

			Particle.vSourceDirectLocationContribution =
				CCoordinate_UE3::Convert_Position(Add3(Multiply3(Location, Scale), Offset));
			Particle.vSourceDirectDirectionContribution = CCoordinate_UE3::Convert_Position(
				Evaluate_ModuleVector(State, Module, "direction", fEmitterTimeSeconds, float3_t{}));
			Particle.vPosition = Add3(Particle.vPosition, Particle.vSourceDirectLocationContribution);
			Particle.vVelocity = Add3(Particle.vVelocity, Particle.vSourceDirectDirectionContribution);
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::LOCATION_ON_GROUND)
		{
			if (!Is_SourceVisualProgramElementAdmitted(Element) && !Is_PortableAuthoredEmitterCarrier(Element))
			{
				continue;
			}

			const f32_t fSkipLocation = Evaluate_ModuleFloat(
				State,
				Module,
				"skiplocation",
				fEmitterTimeSeconds,
				SourceNumber(Module, "skiplocation", 0.f));

			if (fSkipLocation >= 0.5f)
			{
				continue;
			}

			const float3_t Adjust = CCoordinate_UE3::Convert_Position(
				Evaluate_ModuleVector(State, Module, "adjustlocation", fEmitterTimeSeconds, float3_t{}));

			Particle.vPosition = Add3(Particle.vPosition, Adjust);
		}
		// 판단 2. SOURCE_SPAWN_MODULE_KIND::LOCATION_BONE_SOCKET 상태에 들어온 경우의 동작은 sort 호출로 처리한다.
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::LOCATION_BONE_SOCKET)
		{
			std::vector<pair<uint32_t, string>> Locations;

			// 판단 2-1. Locations에 넣을 값은 Module.Literals의 각 항목에서 가져온다.
			for (const EFFECT_SOURCE_LITERAL_DESC& Literal : Module.Literals)
			{
				constexpr string_view Prefix = "sourcelocations[";
				constexpr string_view Suffix = "].bonesocketname";

				if (EFFECT_SOURCE_LITERAL_KIND::STRING != Literal.eKind ||
					!Literal.strPropertyPath.starts_with(Prefix) || !Literal.strPropertyPath.ends_with(Suffix))
				{
					continue;
				}

				const size_t iClose = Literal.strPropertyPath.find(']', Prefix.size());

				if (string::npos == iClose)
				{
					continue;
				}

				try
				{
					Locations.emplace_back(
						static_cast<uint32_t>(
							std::stoul(Literal.strPropertyPath.substr(Prefix.size(), iClose - Prefix.size()))),
						Literal.strString);
				}
				catch (...)
				{
					continue;
				}
			}

			ranges::sort(Locations, {}, &pair<uint32_t, string>::first);

			if (!Locations.empty())
			{
				uint32_t& iNext = State.BoneSocketNextIndices[Module.strStableId];
				uint32_t iSelected = iNext++ % static_cast<uint32_t>(Locations.size());

				if (SourceString(Module, "selectionmethod").ends_with("random"))
				{
					iSelected = static_cast<uint32_t>(
						std::floor(Next_ModuleRandom(State, Module) * static_cast<f32_t>(Locations.size())));
					iSelected = (std::min)(iSelected, static_cast<uint32_t>(Locations.size() - 1u));
				}

				const uint32_t iSourceIndex = Locations[iSelected].first;
				const string& AnchorName = Locations[iSelected].second;
				const auto Anchor = m_SourceAnchorWorlds.find(AnchorName);

				// 판단 2-2. Anchor가 m_SourceAnchorWorlds의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
				if (Anchor != m_SourceAnchorWorlds.end())
				{
					const string PrefixPath = "sourcelocations[" + std::to_string(iSourceIndex) + "].offset.";
					const float3_t Offset = CCoordinate_UE3::Convert_Position(Add3(
						float3_t(
							SourceNumber(Module, PrefixPath + "x", 0.f),
							SourceNumber(Module, PrefixPath + "y", 0.f),
							SourceNumber(Module, PrefixPath + "z", 0.f)),
						float3_t(
							SourceNumber(Module, "universaloffset.x", 0.f),
							SourceNumber(Module, "universaloffset.y", 0.f),
							SourceNumber(Module, "universaloffset.z", 0.f))));
					const matrix_t AnchorLocal = XMMatrixTranslation(Offset.x, Offset.y, Offset.z) *
												 XMLoadFloat4x4(&Anchor->second) *
												 XMMatrixInverse(nullptr, XMLoadFloat4x4(&ElementWorld));
					float4x4_t AnchorLocalStored{};

					XMStoreFloat4x4(&AnchorLocalStored, AnchorLocal);
					Particle.vPosition = Get_Translation(AnchorLocalStored);
					Particle.strSourceAnchorName = AnchorName;
					Particle.vSourceAnchorOffset = Offset;
					Particle.bUpdateSourceAnchor = SourceBool(Module, "bupdatepositioneachframe", false);
				}
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::LOCATION_PRIMITIVE_SPHERE)
		{
			const bool_t bPositiveX = SourceBool(Module, "positive_x", true);
			const bool_t bNegativeX = SourceBool(Module, "negative_x", true);
			const bool_t bPositiveY = SourceBool(Module, "positive_y", true);
			const bool_t bNegativeY = SourceBool(Module, "negative_y", true);
			const bool_t bPositiveZ = SourceBool(Module, "positive_z", true);
			const bool_t bNegativeZ = SourceBool(Module, "negative_z", true);

			float3_t Direction(
				Select_DirectionAxis(Next_ModuleRandom(State, Module), bPositiveX, bNegativeX),
				Select_DirectionAxis(Next_ModuleRandom(State, Module), bPositiveY, bNegativeY),
				Select_DirectionAxis(Next_ModuleRandom(State, Module), bPositiveZ, bNegativeZ));

			if (SourceBool(Module, "surfaceonly", false))
			{
				Direction = Normalize3(Direction);
			}

			const f32_t fRadius = Evaluate_ModuleFloat(State, Module, "startradius", fEmitterTimeSeconds, 0.f);
			const float3_t Start =
				Evaluate_ModuleVector(State, Module, "startlocation", fEmitterTimeSeconds, float3_t{});
			const float3_t Offset = Scale3(Direction, fRadius);
			Particle.vPosition = Add3(Particle.vPosition, CCoordinate_UE3::Convert_Position(Add3(Start, Offset)));

			if (SourceBool(Module, "velocity", false))
			{
				const f32_t fVelocityScale =
					Evaluate_ModuleFloat(State, Module, "velocityscale", fEmitterTimeSeconds, 0.f);

				Particle.vVelocity =
					Add3(Particle.vVelocity, Scale3(CCoordinate_UE3::Convert_Position(Offset), fVelocityScale));
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::LOCATION_PRIMITIVE_CYLINDER)
		{
			const f32_t fRadius = Evaluate_ModuleFloat(State, Module, "startradius", fEmitterTimeSeconds, 0.f);
			const f32_t fHalfHeight =
				0.5f * Evaluate_ModuleFloat(State, Module, "startheight", fEmitterTimeSeconds, 0.f);
			const f32_t fAngle = Next_ModuleRandom(State, Module) * XM_2PI;
			const f32_t fRadial = SourceBool(Module, "surfaceonly", false)
									  ? fRadius
									  : std::sqrt(Next_ModuleRandom(State, Module)) * fRadius;
			float3_t Offset(
				std::cos(fAngle) * fRadial,
				std::sin(fAngle) * fRadial,
				-fHalfHeight + 2.f * fHalfHeight * Next_ModuleRandom(State, Module));
			const string_view Axis = SourceString(Module, "heightaxis");

			if (Axis.ends_with("_x"))
			{
				Offset = float3_t(Offset.z, Offset.x, Offset.y);
			}
			else if (Axis.ends_with("_y"))
			{
				Offset = float3_t(Offset.x, Offset.z, Offset.y);
			}

			// The primitive flags constrain source-space axes after choosing the
			// cylinder height axis. Preserve the existing random stream and the
			// unrestricted surface, but do not spawn into disabled half-spaces.

			Offset.x =
				Restrict_Axis(Offset.x, SourceBool(Module, "positive_x", true), SourceBool(Module, "negative_x", true));
			Offset.y =
				Restrict_Axis(Offset.y, SourceBool(Module, "positive_y", true), SourceBool(Module, "negative_y", true));
			Offset.z =
				Restrict_Axis(Offset.z, SourceBool(Module, "positive_z", true), SourceBool(Module, "negative_z", true));

			const float3_t Start =
				Evaluate_ModuleVector(State, Module, "startlocation", fEmitterTimeSeconds, float3_t{});

			Particle.vPosition = Add3(Particle.vPosition, CCoordinate_UE3::Convert_Position(Add3(Start, Offset)));

			if (SourceBool(Module, "velocity", false))
			{
				const f32_t fVelocityScale =
					Evaluate_ModuleFloat(State, Module, "velocityscale", fEmitterTimeSeconds, 0.f);
				float3_t VelocityOffset = Offset;

				if (SourceBool(Module, "radialvelocity", false))
				{
					// The source cylinder's velocity excludes its height axis.
					if (Axis.ends_with("_x"))
					{
						VelocityOffset.x = 0.f;
					}
					else if (Axis.ends_with("_y"))
					{
						VelocityOffset.y = 0.f;
					}
					else
					{
						VelocityOffset.z = 0.f;
					}
				}

				Particle.vVelocity =
					Add3(Particle.vVelocity, Scale3(CCoordinate_UE3::Convert_Position(VelocityOffset), fVelocityScale));
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::LOCATION_PRIMITIVE_CYLINDER_SPIN)
		{
			const f32_t fRadius = Evaluate_ModuleFloat(State, Module, "startradius", fEmitterTimeSeconds, 0.f);
			const f32_t fHalfHeight =
				0.5f * Evaluate_ModuleFloat(State, Module, "startheight", fEmitterTimeSeconds, 0.f);
			f32_t fAngle = Next_ModuleRandom(State, Module) * XM_2PI;

			if (!SourceBool(Module, "negative_x", true) && std::cos(fAngle) < 0.f)
			{
				fAngle = XM_PI - fAngle;
			}

			if (!SourceBool(Module, "positive_x", true) && std::cos(fAngle) > 0.f)
			{
				fAngle = XM_PI - fAngle;
			}

			if (!SourceBool(Module, "negative_y", true) && std::sin(fAngle) < 0.f)
			{
				fAngle = -fAngle;
			}

			if (!SourceBool(Module, "positive_y", true) && std::sin(fAngle) > 0.f)
			{
				fAngle = -fAngle;
			}

			fAngle += XMConvertToRadians(
				Evaluate_ModuleFloat(State, Module, "startcylinderrot", fEmitterTimeSeconds, 0.f) +
				Evaluate_ModuleFloat(State, Module, "spinangle", fEmitterTimeSeconds, 0.f) * fEmitterTimeSeconds);

			const f32_t fRadial = SourceBool(Module, "surfaceonly", false)
									  ? fRadius
									  : std::sqrt(Next_ModuleRandom(State, Module)) * fRadius;
			float3_t Offset(
				std::cos(fAngle) * fRadial,
				std::sin(fAngle) * fRadial,
				-fHalfHeight + 2.f * fHalfHeight * Next_ModuleRandom(State, Module));
			const string_view Axis = SourceString(Module, "heightaxis");

			if (Axis.ends_with("_x"))
			{
				Offset = float3_t(Offset.z, Offset.x, Offset.y);
			}
			else if (Axis.ends_with("_y"))
			{
				Offset = float3_t(Offset.x, Offset.z, Offset.y);
			}

			const float3_t Start =
				Evaluate_ModuleVector(State, Module, "startlocation", fEmitterTimeSeconds, float3_t{});

			Particle.vPosition = Add3(Particle.vPosition, CCoordinate_UE3::Convert_Position(Add3(Start, Offset)));

			if (SourceBool(Module, "velocity", false))
			{
				const f32_t fVelocityScale =
					Evaluate_ModuleFloat(State, Module, "velocityscale", fEmitterTimeSeconds, 0.f);
				float3_t VelocityOffset = Offset;

				if (SourceBool(Module, "radialvelocity", false))
				{
					if (Axis.ends_with("_x"))
					{
						VelocityOffset.x = 0.f;
					}
					else if (Axis.ends_with("_y"))
					{
						VelocityOffset.y = 0.f;
					}
					else
					{
						VelocityOffset.z = 0.f;
					}
				}

				Particle.vVelocity =
					Add3(Particle.vVelocity, Scale3(CCoordinate_UE3::Convert_Position(VelocityOffset), fVelocityScale));
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::LOCATION_CIRCLE_SURFACE)
		{
			const f32_t fRadius = Evaluate_ModuleFloat(State, Module, "startradius", fEmitterTimeSeconds, 0.f);
			const uint32_t iSplit =
				static_cast<uint32_t>((std::max)(0.f, SourceNumber(Module, "splitcirclecount", 0.f)));
			const f32_t fStep = 0u == iSplit
									? Next_ModuleRandom(State, Module)
									: static_cast<f32_t>(std::floor(Next_ModuleRandom(State, Module) * iSplit)) /
										  static_cast<f32_t>(iSplit);
			const f32_t fStartRotation = Evaluate_ModuleFloat(State, Module, "startrot", fEmitterTimeSeconds, 0.f);
			const bool_t bHalfMode = SourceBool(Module, "bhalfmode", false);
			const f32_t fAngle = fStep * (bHalfMode ? XM_PI : XM_2PI) + fStartRotation * XM_2PI +
								 (SourceBool(Module, "bnegativeaxis", false) ? XM_PI : 0.f);
			const f32_t fCosRadius = std::cos(fAngle) * fRadius;
			const f32_t fSinRadius = std::sin(fAngle) * fRadius;
			const string_view SurfaceAxis = SourceString(Module, "surfaceaxis");
			float3_t Offset(fCosRadius, fSinRadius, 0.f);

			if (SurfaceAxis.ends_with("_yz"))
			{
				Offset = float3_t(0.f, fCosRadius, fSinRadius);
			}
			else if (SurfaceAxis.ends_with("_zx"))
			{
				Offset = float3_t(fCosRadius, 0.f, fSinRadius);
			}

			const float3_t Start =
				Evaluate_ModuleVector(State, Module, "startlocation", fEmitterTimeSeconds, float3_t{});

			Particle.vPosition = Add3(Particle.vPosition, CCoordinate_UE3::Convert_Position(Add3(Start, Offset)));

			if (SourceBool(Module, "velocity", false))
			{
				Particle.vVelocity = Add3(
					Particle.vVelocity,
					Scale3(
						CCoordinate_UE3::Convert_Position(Offset),
						Evaluate_ModuleFloat(State, Module, "velocityscale", fEmitterTimeSeconds, 0.f)));
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::VELOCITY)
		{
			const float3_t Velocity =
				Evaluate_ModuleVector(State, Module, "startvelocity", fEmitterTimeSeconds, float3_t{});
			float3_t StartVelocity = CCoordinate_UE3::Convert_Position(Velocity);

			if (Element.Detail.Particle.bLocalSpace && SourceBool(Module, "binworldspace", false))
			{
				const matrix_t InverseRoot = XMMatrixInverse(nullptr, XMLoadFloat4x4(&ElementWorld));
				StartVelocity = Transform_Normal(StartVelocity, InverseRoot);
			}

			Particle.vVelocity = Add3(Particle.vVelocity, StartVelocity);

			const f32_t fRadial = Evaluate_ModuleFloat(State, Module, "startvelocityradial", fEmitterTimeSeconds, 0.f);
			Particle.vVelocity = Add3(Particle.vVelocity, Scale3(Normalize3(Particle.vPosition), fRadial * 0.01f));
		}
		// 판단 2-3. SOURCE_SPAWN_MODULE_KIND::VELOCITY_CONE 상태에 들어온 경우의 동작은 XMConvertToRadians 호출로 처리한다.
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::VELOCITY_CONE)
		{
			const f32_t angle =
				XMConvertToRadians(Evaluate_ModuleFloat(State, Module, "angle", fEmitterTimeSeconds, 0.f));
			const f32_t speed = Evaluate_ModuleFloat(State, Module, "velocity", fEmitterTimeSeconds, 0.f);
			const f32_t azimuth = Next_ModuleRandom(State, Module) * XM_2PI;
			const float3_t sourceDirection = Normalize3(float3_t(
				SourceNumber(Module, "direction.x", 0.f),
				SourceNumber(Module, "direction.y", 0.f),
				SourceNumber(Module, "direction.z", 1.f)));
			const vector_t axis = XMLoadFloat3(&sourceDirection);
			const vector_t reference = std::abs(sourceDirection.z) < 0.999f ? XMVectorSet(0.f, 0.f, 1.f, 0.f)
																			: XMVectorSet(0.f, 1.f, 0.f, 0.f);
			const vector_t tangent = XMVector3Normalize(XMVector3Cross(reference, axis));
			const vector_t bitangent = XMVector3Cross(axis, tangent);
			float3_t coneDirection;

			XMStoreFloat3(
				&coneDirection,
				axis * std::cos(angle) +
					(tangent * std::cos(azimuth) + bitangent * std::sin(azimuth)) * std::sin(angle));

			// Preserve the extracted cm/s and source XYZ until this single conversion.
			// Element/owner rotation remains owned by the existing particle birth basis.
			float3_t ConeVelocity = CCoordinate_UE3::Convert_Position(Scale3(coneDirection, speed));

			if (Element.Detail.Particle.bLocalSpace && SourceBool(Module, "binworldspace", false))
			{
				// A world-space cone on a local-space emitter is authored in world
				// axes; undo the element basis so the birth matrix does not apply
				// it twice. Only this module's own contribution is rotated.
				const matrix_t InverseRoot = XMMatrixInverse(nullptr, XMLoadFloat4x4(&ElementWorld));
				ConeVelocity = Transform_Normal(ConeVelocity, InverseRoot);
			}

			Particle.vVelocity = Add3(Particle.vVelocity, ConeVelocity);
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::VELOCITY_INHERIT_PARENT)
		{
			float3_t ParentVelocity = m_vParentVelocity;

			if (Element.SourceTransformTrack)
			{
				// Source-track particles retain ElementWorld as their simulation basis,
				// even in world space. Undo that basis before the birth matrix applies it.
				ParentVelocity = Transform_Normal(
					State.vSourceTransformVelocity,
					XMMatrixInverse(nullptr, XMLoadFloat4x4(&ElementWorld)));
			}
			else if (Element.Detail.Particle.bLocalSpace)
			{
				ParentVelocity =
					Transform_Normal(ParentVelocity, XMMatrixInverse(nullptr, XMLoadFloat4x4(&ElementWorld)));
			}

			Particle.vInheritedParentVelocity = Add3(
				Particle.vInheritedParentVelocity,
				Multiply3(
					ParentVelocity,
					CCoordinate_UE3::Convert_AxisScale(
						Evaluate_ModuleVector(State, Module, "scale", fEmitterTimeSeconds, float3_t(1.f, 1.f, 1.f)))));
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::VECTOR_FIELD_SCALE)
		{
			Particle.fVectorFieldScale *= Evaluate_ModuleFloat(State, Module, "scale", fEmitterTimeSeconds, 1.f);
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::SIZE)
		{
			const EFFECT_DISTRIBUTION_DESC* pStartSizeDistribution = Find_SourceDistribution(&Module, "startsize");

			/* A null Cascade StartSize CDO carries no executable size.  Keep
			   Detail.Particle as the already-converted runtime fallback instead of
			   treating the empty descriptor as an authored zero-size particle. */
			if (nullptr == pStartSizeDistribution || Is_SourceNullCdoDistribution(*pStartSizeDistribution, 3u))
			{
				continue;
			}

			const float3_t StartSize = UE3_StartSizeToClient(
				Element,
				Evaluate_ModuleVector(State, Module, "startsize", fEmitterTimeSeconds, float3_t{}));

			Particle.vBaseSize = Add3(Particle.vBaseSize, StartSize);
			Particle.vSize = Add3(Particle.vSize, StartSize);
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::SIZE_MULTIPLY_LIFE)
		{
			if (SourceBool(Module, "bspawnmodule", true))
			{
				Particle.vSize = Apply_SourceSizeLife(
					Element,
					Module,
					Particle.vSize,
					Evaluate_ModuleVector(State, Module, "lifemultiplier", 0.f, float3_t(1.f, 1.f, 1.f)));
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::SIZE_MULTIPLY_VELOCITY)
		{
			if (SourceBool(Module, "bspawnmodule", true))
			{
				Particle.vSize = Apply_SourceSizeVelocity(
					Element,
					Module,
					Particle.vSize,
					Multiply3(Particle.vVelocity, Particle.vVelocityScale),
					Evaluate_ModuleVector(State, Module, "velocitymultiplier", 0.f, float3_t{}));
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::COLOR)
		{
			const float3_t Color =
				Evaluate_ModuleVector(State, Module, "startcolor", fEmitterTimeSeconds, float3_t(1.f, 1.f, 1.f));
			const f32_t fAlpha = Evaluate_ModuleFloat(State, Module, "startalpha", fEmitterTimeSeconds, 1.f);
			Particle.vBaseColor = {Color.x, Color.y, Color.z, fAlpha};
			Particle.vColor = Particle.vBaseColor;
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::COLOR_OVER_LIFE)
		{
			const float3_t Color = Evaluate_ModuleVector(State, Module, "coloroverlife", 0.f, float3_t(1.f, 1.f, 1.f));
			const f32_t fAlpha = Evaluate_ModuleFloat(State, Module, "alphaoverlife", 0.f, 1.f);
			Particle.vBaseColor = {Color.x, Color.y, Color.z, fAlpha};
			Particle.vColor = Particle.vBaseColor;
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::COLOR_SCALE_OVER_LIFE)
		{
			const f32_t fTime = SourceBool(Module, "bemittertime", false) ? fEmitterTimeSeconds : 0.f;
			const float3_t Scale =
				Evaluate_ModuleVector(State, Module, "colorscaleoverlife", fTime, float3_t(1.f, 1.f, 1.f));
			const f32_t fAlpha = Evaluate_ModuleFloat(State, Module, "alphascaleoverlife", fTime, 1.f);
			Particle.vColor = {
				Particle.vColor.x * Scale.x,
				Particle.vColor.y * Scale.y,
				Particle.vColor.z * Scale.z,
				Particle.vColor.w * fAlpha};
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::ROTATION)
		{
			f32_t& fYawOrSpriteRoll =
				bSourceVisualDecalParticle ? Particle.vRotationDegrees.y : Particle.vRotationDegrees.z;

			fYawOrSpriteRoll += Evaluate_ModuleFloat(State, Module, "startrotation", fEmitterTimeSeconds, 0.f) * 360.f;
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::MESH_ROTATION)
		{
			Particle.vSourceMeshRotationDegrees = Add3(
				Particle.vSourceMeshRotationDegrees,
				Scale3(Evaluate_ModuleVector(State, Module, "startrotation", fEmitterTimeSeconds, float3_t{}), 360.f));
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::ROTATION_RATE)
		{
			f32_t& fYawOrSpriteRollRate = bSourceVisualDecalParticle ? Particle.vRotationRateDegreesPerSecond.y
																	 : Particle.vRotationRateDegreesPerSecond.z;

			fYawOrSpriteRollRate +=
				Evaluate_ModuleFloat(State, Module, "startrotationrate", fEmitterTimeSeconds, 0.f) * 360.f;
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::MESH_ROTATION_RATE)
		{
			Particle.vSourceMeshRotationRateDegreesPerSecond = Add3(
				Particle.vSourceMeshRotationRateDegreesPerSecond,
				Scale3(
					Evaluate_ModuleVector(State, Module, "startrotationrate", fEmitterTimeSeconds, float3_t{}),
					360.f));
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::CAMERA_OFFSET)
		{
			const f32_t fValue = Evaluate_ModuleFloat(State, Module, "cameraoffset", 0.f, 0.f) * 0.01f;
			const string_view Method = SourceString(Module, "updatemethod");

			if (Method.ends_with("additive"))
			{
				Particle.fCameraOffset += fValue;
			}
			else if (Method.ends_with("scalar"))
			{
				Particle.fCameraOffset *= fValue;
			}
			else
			{
				Particle.fCameraOffset = fValue;
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::SUB_UV || Kind == SOURCE_SPAWN_MODULE_KIND::SUB_UV_MOVIE)
		{
			Apply_SourceSubUV(Element, State, Particle, Module, 0.f, true, fEmitterTimeSeconds, 0.f);
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::PARAMETER_DYNAMIC)
		{
			f32_t* pValues = &Particle.vDynamicParameter.x;

			for (uint32_t iParameter = 0u; iParameter < 4u; ++iParameter)
			{
				const DYNAMIC_PARAMETER_PROPERTY_PATHS& Paths = DYNAMIC_PARAMETER_PATHS[iParameter];
				const f32_t fTime = SourceBool(Module, Paths.strUseEmitterTime, false) ? fEmitterTimeSeconds : 0.f;
				pValues[iParameter] = Evaluate_ModuleFloat(State, Module, Paths.strValue, fTime, 0.f);

				if (SourceBool(Module, Paths.strScaleVelocityByValue, false))
				{
					pValues[iParameter] *= Length3(Particle.vVelocity);
				}
			}
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::COLLISION)
		{
			Particle.vSourceCollisionDamping = CCoordinate_UE3::Convert_AxisScale(
				Evaluate_ModuleVector(State, Module, "dampingfactor", fEmitterTimeSeconds, float3_t{}));
			Particle.vSourceCollisionRotationDamping = CCoordinate_UE3::Convert_AxisScale(
				Evaluate_ModuleVector(State, Module, "dampingfactorrotation", fEmitterTimeSeconds, float3_t{}));
			Particle.iSourceCollisionsRemaining = static_cast<uint32_t>(
				(std::max)(0.f, Evaluate_ModuleFloat(State, Module, "maxcollisions", fEmitterTimeSeconds, 0.f)));
			Particle.fSourceCollisionDelay =
				Evaluate_ModuleFloat(State, Module, "delayamount", fEmitterTimeSeconds, 0.f);
		}
		else if (Kind == SOURCE_SPAWN_MODULE_KIND::ORBIT)
		{
			const float3_t PreviousOffset = Particle.vBaseOrbitOffset;
			const float3_t PreviousRotation = Particle.vSourceOrbitRotationDegrees;
			const float3_t PreviousRate = Particle.vSourceOrbitRotationRateDegreesPerSecond;

			if (SourceBool(Module, "offsetoptions.bprocessduringspawn", true))
			{
				const f32_t Time =
					SourceBool(Module, "offsetoptions.buseemittertime", false) ? fEmitterTimeSeconds : 0.f;
				const float3_t Offset = CCoordinate_UE3::Convert_Position(
					Evaluate_ModuleVector(State, Module, "offsetamount", Time, float3_t{}));

				Particle.vBaseOrbitOffset = Add3(Particle.vBaseOrbitOffset, Offset);
				Particle.vOrbitOffset = Add3(Particle.vOrbitOffset, Offset);
			}

			if (SourceBool(Module, "rotationoptions.bprocessduringspawn", true))
			{
				const f32_t Time =
					SourceBool(Module, "rotationoptions.buseemittertime", false) ? fEmitterTimeSeconds : 0.f;

				Particle.vSourceOrbitRotationDegrees = Add3(
					Particle.vSourceOrbitRotationDegrees,
					Scale3(Evaluate_ModuleVector(State, Module, "rotationamount", Time, float3_t{}), 360.f));
			}

			if (SourceBool(Module, "rotationrateoptions.bprocessduringspawn", true))
			{
				const f32_t Time =
					SourceBool(Module, "rotationrateoptions.buseemittertime", false) ? fEmitterTimeSeconds : 0.f;

				Particle.vSourceOrbitRotationRateDegreesPerSecond = Add3(
					Particle.vSourceOrbitRotationRateDegreesPerSecond,
					Scale3(Evaluate_ModuleVector(State, Module, "rotationrateamount", Time, float3_t{}), 360.f));
			}

			Particle.SourceOrbitPhases.push_back(
				{Subtract3(Particle.vBaseOrbitOffset, PreviousOffset),
				 Subtract3(Particle.vSourceOrbitRotationDegrees, PreviousRotation),
				 Subtract3(Particle.vSourceOrbitRotationRateDegreesPerSecond, PreviousRate),
				 SourceString(Module, "chainmode") == "eochainmode_link"});
		}
	}
}

NS_END
