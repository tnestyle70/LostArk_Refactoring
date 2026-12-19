#include "Effect_Playback_Internal.h"
#include <bit>
#include <cstring>

// 입자와 궤적에서 공통으로 쓰는 벡터 계산과 루트 행렬 캐시를 관리한다.

NS_BEGIN(Client::EffectPlaybackDetail)

// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame
// 역행렬을 구한다. 계산 입력은 nullptr, XMLoadFloat4x4(&Root)이다.
matrix_t Inverse_ParticleRoot(const float4x4_t& Root)
{
	auto* const profile = g_ParticleRootScope && g_ParticleRootScope->Profiler ? g_ParticleRootScope : nullptr;

	if (profile)
	{
		++profile->Requests;
	}

	if (!g_ParticleRootCacheEnabled)
	{
		return XMMatrixInverse(nullptr, XMLoadFloat4x4(&Root));
	}

	// Stationary world-space particles retain the same spawn root. Compare all
	// bits so moving roots, signed zero and non-finite inputs keep the original
	// inverse calculation whenever their input changes. Each update worker owns
	// one value-only entry; no particle or playback lifetime is retained.
	// Inverse_ParticleRoot의 Cache에서 Root, Inverse를 함께 보관한다.
	struct PARTICLE_ROOT_INVERSE_CACHE final
	{
		float4x4_t Root;
		matrix_t Inverse;
		bool_t bValid = false;
	};
	thread_local PARTICLE_ROOT_INVERSE_CACHE Cache;

	// 판단 1. 캐시가 유효하고 루트 행렬의 성분도 같을 때만 이전 역행렬을 재사용한다. 움직이는 부모의 지난 프레임 변환을 현재 입자에 적용하지 않는다.
	if (!Cache.bValid || 0 != std::memcmp(&Cache.Root, &Root, sizeof(Root)))
	{
		Cache.Root = Root;
		Cache.Inverse = XMMatrixInverse(nullptr, XMLoadFloat4x4(&Root));
		Cache.bValid = true;
	}
	else if (profile)
	{
		++profile->ReuseHits;
	}

	return Cache.Inverse;
}

// 호출 위치 · CEffectPlayback::Set_SourceAnchorWorlds
// Left.size() 값이 Right.size()와 다른 경우 false를 반환한다. Left에 size를 전달한다.
bool_t Same_SourceAnchorWorlds(
	const unordered_map<string, float4x4_t>& Left, const unordered_map<string, float4x4_t>& Right)
{
	if (Left.size() != Right.size())
	{
		return false;
	}

	for (const auto& [Name, World] : Left)
	{
		const auto Found = Right.find(Name);

		if (Found == Right.end() || 0 != std::memcmp(&World, &Found->second, sizeof(World)))
		{
			return false;
		}
	}

	return true;
}
// 호출 위치 · CEffectPlayback::Collect_TransformHistorySample (Matrix에 Staged.RootWorld 전달)
// 행렬의 모든 값이 유한하고 마지막 동차 성분을 포함한 아핀 변환 조건이 맞는지 확인한다.
bool_t Is_FiniteAffineMatrix(const float4x4_t& Matrix)
{
	const f32_t* const Values = &Matrix._11;

	for (size_t i = 0u; i < 16u; ++i)
	{
		if (!std::isfinite(Values[i]))
		{
			return false;
		}
	}

	const f32_t Determinant = Matrix._11 * (Matrix._22 * Matrix._33 - Matrix._23 * Matrix._32) -
							  Matrix._12 * (Matrix._21 * Matrix._33 - Matrix._23 * Matrix._31) +
							  Matrix._13 * (Matrix._21 * Matrix._32 - Matrix._22 * Matrix._31);

	return std::isfinite(Determinant) && std::abs(Determinant) > 1.0e-8f && std::abs(Matrix._14) <= 1.0e-5f &&
		   std::abs(Matrix._24) <= 1.0e-5f && std::abs(Matrix._34) <= 1.0e-5f && std::abs(Matrix._44 - 1.f) <= 1.0e-5f;
}
// 호출 위치 · Hash_RuntimeRandomIdentity
// 0u 값이 Hash와 같은 경우 1u를 반환한다. 그 밖에는 Hash를 반환한다.
static uint32_t Hash_StableId(const string_view Value)
{
	uint32_t Hash = 2166136261u;

	for (const unsigned char Character : Value)
	{
		Hash ^= Character;
		Hash *= 16777619u;
	}

	return 0u == Hash ? 1u : Hash;
}

// 대표 호출 위치 · CEffectPlayback::Reset
// Hash_StableId에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
uint32_t Hash_RuntimeRandomIdentity(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Hash_StableId(Client::Resolve_EffectPortableOriginElementId(Element));
}

// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame
// std::clamp에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
f32_t Clamp01(const f32_t Value)
{
	return std::clamp(Value, 0.f, 1.f);
}

// 대표 호출 위치 · CEffectPlayback::Evaluate_ElementWorld (A에 Detail.Transform.vPosition 전달)
// 3차원 벡터의 각 성분을 같은 보간 계수 T로 선형 보간한다.
float3_t Lerp3(const float3_t& A, const float3_t& B, const f32_t T)
{
	return float3_t(A.x + (B.x - A.x) * T, A.y + (B.y - A.y) * T, A.z + (B.z - A.z) * T);
}

// 호출 위치 · CEffectPlayback::Rebuild_Frame (fSpawnSampleTimeSeconds에 Particle.fSpawnEmitterTimeSeconds 전달)
// Staged 값을 인자 OutRootWorld에 기록한다.
bool_t Compose_ManualParticleScaleLerpRoot(
	const Client::EFFECT_DETAIL_DESC& Detail,
	const f32_t fSpawnSampleTimeSeconds,
	const f32_t fSampleTimeSeconds,
	const float4x4_t& SpawnRootWorld,
	float4x4_t& OutRootWorld)
{
	const f32_t fDuration = Detail.Timing.fTransformMotionDurationSeconds > 0.f
								? Detail.Timing.fTransformMotionDurationSeconds
								: Detail.Timing.fLifeTimeSeconds;

	// 판단 1. fDuration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fDuration) || fDuration <= 0.f || !std::isfinite(fSpawnSampleTimeSeconds) ||
		!std::isfinite(fSampleTimeSeconds))
	{
		return false;
	}

	const f32_t fSpawnT =
		Clamp01((std::max)(0.f, fSpawnSampleTimeSeconds - Detail.Timing.fStartDelaySeconds) / fDuration);
	const f32_t fCurrentT = Clamp01((std::max)(0.f, fSampleTimeSeconds - Detail.Timing.fStartDelaySeconds) / fDuration);
	const float3_t SpawnScale = Lerp3(Detail.Transform.vScale, Detail.LinearLerp.vEndScale, fSpawnT);
	const float3_t CurrentScale = Lerp3(Detail.Transform.vScale, Detail.LinearLerp.vEndScale, fCurrentT);
	const f32_t SpawnValues[] = {SpawnScale.x, SpawnScale.y, SpawnScale.z};
	const f32_t CurrentValues[] = {CurrentScale.x, CurrentScale.y, CurrentScale.z};
	float4x4_t Staged = SpawnRootWorld;

	for (size_t iAxis = 0u; iAxis < 3u; ++iAxis)
	{
		if (!std::isfinite(SpawnValues[iAxis]) || SpawnValues[iAxis] <= 0.f || !std::isfinite(CurrentValues[iAxis]) ||
			CurrentValues[iAxis] <= 0.f)
		{
			return false;
		}

		const f32_t fRatio = CurrentValues[iAxis] / SpawnValues[iAxis];

		if (!std::isfinite(fRatio) || fRatio <= 0.f)
		{
			return false;
		}

		for (size_t iColumn = 0u; iColumn < 3u; ++iColumn)
		{
			Staged.m[iAxis][iColumn] *= fRatio;
		}
	}

	for (size_t iRow = 0u; iRow < 4u; ++iRow)
	{
		for (size_t iColumn = 0u; iColumn < 4u; ++iColumn)
		{
			if (!std::isfinite(Staged.m[iRow][iColumn]))
			{
				return false;
			}
		}
	}

	OutRootWorld = Staged;

	return true;
}

// 호출 위치 · CEffectPlayback::Evaluate_Color (A에 Color.vColorOffset 전달)
// 4차원 값의 네 성분을 같은 보간 계수 T로 선형 보간한다.
float4_t Lerp4(const float4_t& A, const float4_t& B, const f32_t T)
{
	return float4_t(A.x + (B.x - A.x) * T, A.y + (B.y - A.y) * T, A.z + (B.z - A.z) * T, A.w + (B.w - A.w) * T);
}

// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame (A에 Particle.vPosition 전달)
// 두 3차원 값의 대응하는 축을 더해 결과 벡터를 만든다.
float3_t Add3(const float3_t& A, const float3_t& B)
{
	return float3_t(A.x + B.x, A.y + B.y, A.z + B.z);
}

// 대표 호출 위치 · CEffectPlayback::Spawn_Particles (Value에 Particle.vBaseSize 전달)
// 3차원 값의 각 축에 동일 배율 Scale을 곱한다.
float3_t Scale3(const float3_t& Value, const f32_t Scale)
{
	return float3_t(Value.x * Scale, Value.y * Scale, Value.z * Scale);
}
// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame
// 요소의 리소스 바인딩 목록을 검사해 메시를 사용하는 파티클인지 판정한다.
bool_t Is_MeshParticle(const Client::EFFECT_ELEMENT_DESC& Element)
{
	// This immutable lookup is also used from independent particle workers.
	// Indexed reads avoid registering checked iterators for every size sample.
	for (size_t iBinding = 0u; iBinding < Element.ResourceBindings.size(); ++iBinding)
	{
		if (Element.ResourceBindings[iBinding].strSlotId == "meshModel")
		{
			return true;
		}
	}

	return false;
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceUpdateModules
// Is_MeshParticle(Element) 검사를 통과한 경우 CCoordinate_UE3::Convert_AxisScale(Value)를 반환한다. 그 밖에는 Value를 반환한다.
float3_t UE3_SizeToClient(const Client::EFFECT_ELEMENT_DESC& Element, const float3_t& Value)
{
	// Billboard StartSize X/Y are renderer-plane axes, not UE world axes.
	// Mesh particles use a converted WModel and therefore need the same
	// component-axis reorder as the mesh transform, without a handedness sign.
	return Is_MeshParticle(Element) ? CCoordinate_UE3::Convert_AxisScale(Value) : Value;
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceSpawnModules (반환값을 StartSize에 저장)
// Is_MeshParticle(Element) 검사를 통과한 경우 CCoordinate_UE3::Convert_AxisScale(Value)를 반환한다. 그 밖에는 Scale3(Value, 0.01f)를 반환한다.
float3_t UE3_StartSizeToClient(const Client::EFFECT_ELEMENT_DESC& Element, const float3_t& Value)
{
	// Mesh StartSize is a dimensionless instance scale.  Its WModel carrier
	// already applies geometryPreScale exactly once during model creation.
	// Sprite StartSize remains a centimetre-sized billboard extent.
	return Is_MeshParticle(Element) ? CCoordinate_UE3::Convert_AxisScale(Value) : Scale3(Value, 0.01f);
}

// 대표 호출 위치 · CEffectPlayback::Sample_Trail (A에 first.vWorldPosition 전달)
// 두 월드 위치의 축별 차이 제곱을 합산해 제곱근 없이 거리를 비교할 값을 만든다.
f32_t DistanceSquared(const float3_t& A, const float3_t& B)
{
	const f32_t X = A.x - B.x;
	const f32_t Y = A.y - B.y;
	const f32_t Z = A.z - B.z;

	return X * X + Y * Y + Z * Z;
}

// 대표 호출 위치 · CEffectPlayback::Build_BakedAnimationTrail
// Staged의 값을 출력 참조 Out로 옮긴다.
bool_t Interpolate_BakedEdgeHistorySample(
	const Client::EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_HISTORY& History,
	const double fTimeSeconds,
	Client::EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_SAMPLE& Out)
{
	// 판단 1. fTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (History.Samples.empty() || !std::isfinite(fTimeSeconds) ||
		fTimeSeconds < History.Samples.front().fRelativeTimeSeconds - 1e-9 ||
		fTimeSeconds > History.Samples.back().fRelativeTimeSeconds + 1e-9)
	{
		return false;
	}

	const auto Upper = ranges::lower_bound(
		History.Samples,
		fTimeSeconds,
		{},
		&EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_SAMPLE::fRelativeTimeSeconds);

	if (Upper == History.Samples.begin())
	{
		Out = *Upper;
		return true;
	}

	// 판단 2. History.Samples의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 Out에 History.Samples.back() 값을 저장한다.
	if (Upper == History.Samples.end())
	{
		Out = History.Samples.back();
		return true;
	}

	// 판단 3. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
	if (std::abs(Upper->fRelativeTimeSeconds - fTimeSeconds) <= 1e-9)
	{
		Out = *Upper;
		return true;
	}

	const auto& Lower = *(Upper - 1);
	const double fSpan = Upper->fRelativeTimeSeconds - Lower.fRelativeTimeSeconds;

	if (!(fSpan > 0.0))
	{
		return false;
	}

	const double fRatio = std::clamp((fTimeSeconds - Lower.fRelativeTimeSeconds) / fSpan, 0.0, 1.0);
	Client::EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_SAMPLE Staged;
	Staged.fRelativeTimeSeconds = fTimeSeconds;

	for (size_t iAxis = 0u; iAxis < 3u; ++iAxis)
	{
		Staged.vFirstEdgeUE3Cm[iAxis] =
			Lower.vFirstEdgeUE3Cm[iAxis] + (Upper->vFirstEdgeUE3Cm[iAxis] - Lower.vFirstEdgeUE3Cm[iAxis]) * fRatio;
		Staged.vControlPointUE3Cm[iAxis] =
			Lower.vControlPointUE3Cm[iAxis] +
			(Upper->vControlPointUE3Cm[iAxis] - Lower.vControlPointUE3Cm[iAxis]) * fRatio;
		Staged.vSecondEdgeUE3Cm[iAxis] =
			Lower.vSecondEdgeUE3Cm[iAxis] + (Upper->vSecondEdgeUE3Cm[iAxis] - Lower.vSecondEdgeUE3Cm[iAxis]) * fRatio;
	}

	Out = std::move(Staged);

	return true;
}

// 대표 호출 위치 · CEffectPlayback::Evaluate_BakedEdgeLightWorldPosition (Source에 Sample.vFirstEdgeUE3Cm 전달)
// 위치 벡터를 입력 행렬 기준으로 변환한다. 계산 입력은 XMLoadFloat3(&Local), WorldMatrix이다.
float3_t Transform_BakedEdgeUE3Cm(const array<double, 3u>& Source, const matrix_t& WorldMatrix)
{
	const float3_t SourceUE3Cm(
		static_cast<f32_t>(Source[0]),
		static_cast<f32_t>(Source[1]),
		static_cast<f32_t>(Source[2]));
	const float3_t Local = CCoordinate_UE3::Convert_Position(SourceUE3Cm);
	float3_t World{};

	XMStoreFloat3(&World, XMVector3TransformCoord(XMLoadFloat3(&Local), WorldMatrix));

	return World;
}

// 대표 호출 위치 · CEffectPlayback::Query_ParticleRuntimeProbe (Matrix에 Particle.World 전달)
// Matrix._41, Matrix._42, Matrix._43를 float3_t에 전달해 얻은 결과를 반환한다.
float3_t Get_Translation(const float4x4_t& Matrix)
{
	return float3_t(Matrix._41, Matrix._42, Matrix._43);
}

// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame (A에 Particle.vVelocity 전달)
// 3차원 벡터의 대응 성분끼리 곱해서 축마다 다른 배율을 적용한다.
float3_t Multiply3(const float3_t& A, const float3_t& B)
{
	return float3_t(A.x * B.x, A.y * B.y, A.z * B.z);
}

// 대표 호출 위치 · CEffectPlayback::Step (B에 State.vPreviousSourceTransformOrigin 전달)
// 3차원 벡터의 각 축에서 B의 값을 빼 A와 B 사이의 차이를 구한다.
float3_t Subtract3(const float3_t& A, const float3_t& B)
{
	return float3_t(A.x - B.x, A.y - B.y, A.z - B.z);
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceUpdateModules (A에 Particle.vVelocity 전달)
// A, B, std::clamp(fRatio, 0.f, 1.f)를 Lerp3에 넘긴다.
float3_t Lerp3Clamped(const float3_t& A, const float3_t& B, const f32_t fRatio)
{
	return Lerp3(A, B, std::clamp(fRatio, 0.f, 1.f));
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceSpawnModules (Value에 Particle.vVelocity 전달)
// Value.x * Value.x + Value.y * Value.y + Value.z * Value.z의 제곱근을 계산해 반환한다.
f32_t Length3(const float3_t& Value)
{
	return std::sqrt(Value.x * Value.x + Value.y * Value.y + Value.z * Value.z);
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceSpawnModules (Value에 Particle.vPosition 전달)
// 길이가 1e-6보다 큰 벡터만 단위화한다. 너무 짧으면 0 벡터를 반환한다.
float3_t Normalize3(const float3_t& Value)
{
	const f32_t fLength = Length3(Value);

	return fLength > 1.e-6f ? Scale3(Value, 1.f / fLength) : float3_t{};
}
// 대표 호출 위치 · CEffectPlayback::Next_ModuleRandom (iSeed에 State.iRandomState 전달)
// UE 난수 시드를 같은 선형 갱신식으로 진행하고 비트 패턴에서 0 이상 1 미만의 분수를 만든다.
f32_t UE_RandomFraction(uint32_t& iSeed)
{
	iSeed = iSeed * 196314165u + 907633515u;

	const uint32_t iBits = 0x3f800000u | (iSeed >> 9u);

	return std::bit_cast<f32_t>(iBits) - 1.f;
}

// 대표 호출 위치 · CEffectPlayback::Sample_Trail (Value에 particle.vPosition 전달)
// 위치 벡터를 입력 행렬 기준으로 변환한다. 계산 입력은 XMLoadFloat3(&Value), Matrix이다.
float3_t Transform_Coord(const float3_t& Value, const matrix_t& Matrix)
{
	float3_t Result{};

	XMStoreFloat3(&Result, XMVector3TransformCoord(XMLoadFloat3(&Value), Matrix));

	return Result;
}

// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame (Value에 Particle.vTargetAttractorWorldVelocity 전달)
// 방향 벡터를 입력 행렬 기준으로 변환한다. 계산 입력은 XMLoadFloat3(&Value), Matrix이다.
float3_t Transform_Normal(const float3_t& Value, const matrix_t& Matrix)
{
	float3_t Result{};

	XMStoreFloat3(&Result, XMVector3TransformNormal(XMLoadFloat3(&Value), Matrix));

	return Result;
}

NS_END
