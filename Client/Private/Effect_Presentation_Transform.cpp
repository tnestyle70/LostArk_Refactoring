#include "Effect_Presentation_Internal.h"

// 본과 소유자 행렬의 단위와 크기를 검사하고 부착 위치를 계산한다.
NS_BEGIN(EffectPresentationPrivate)

// 호출 위치 · Is_NonDegenerateAffineMatrix
// pValues의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_FiniteMatrix(const float4x4_t& Value)
{
	const f32_t* const pValues = &Value._11;

	return std::all_of(
		pValues,
		pValues + 16u,
		[](const f32_t fValue)
		{
			return std::isfinite(fValue);
		});
}

// 대표 호출 위치 · Is_NonDegenerateAffineMatrix (X에 Value._11 전달)
// X * X + Y * Y + Z * Z의 제곱근을 계산해 반환한다.
f32_t Basis_Length(const f32_t X, const f32_t Y, const f32_t Z)
{
	return std::sqrt(X * X + Y * Y + Z * Z);
}

// 대표 호출 위치 · Try_BuildCueScalePolicyAnchor (AX에 SampledOwnerAnchor._11 전달)
// 두 3차원 벡터의 x·y·z 성분 곱을 더해 내적을 구한다.
f32_t Basis_Dot(const f32_t AX, const f32_t AY, const f32_t AZ, const f32_t BX, const f32_t BY, const f32_t BZ)
{
	return AX * BX + AY * BY + AZ * BZ;
}

// 대표 호출 위치 · Is_NonDegenerateAffineMatrix
// 4×4 행렬의 상단 3×3 축 기저 행렬식을 구해 본 앵커의 축이 퇴화했는지 검사할 때 사용한다.
f32_t Basis_Determinant(const float4x4_t& Value)
{
	return Value._11 * (Value._22 * Value._33 - Value._23 * Value._32) -
		   Value._12 * (Value._21 * Value._33 - Value._23 * Value._31) +
		   Value._13 * (Value._21 * Value._32 - Value._22 * Value._31);
}

// 대표 호출 위치 · CEffectPresentationService::Spawn (Value에 Desc.WorldRoot 전달)
// 행렬이 유한한 아핀 변환이고 정규화한 행렬식이 최소 기준을 넘는지 확인해 퇴화한 축 변환을 거부한다.
bool_t Is_NonDegenerateAffineMatrix(const float4x4_t& Value)
{
	if (!Is_FiniteMatrix(Value) || std::abs(Value._14) > SOURCE_BONE_AFFINE_TOLERANCE ||
		std::abs(Value._24) > SOURCE_BONE_AFFINE_TOLERANCE || std::abs(Value._34) > SOURCE_BONE_AFFINE_TOLERANCE ||
		std::abs(Value._44 - 1.f) > SOURCE_BONE_AFFINE_TOLERANCE)
	{
		return false;
	}

	const f32_t fScaleX = Basis_Length(Value._11, Value._12, Value._13);
	const f32_t fScaleY = Basis_Length(Value._21, Value._22, Value._23);
	const f32_t fScaleZ = Basis_Length(Value._31, Value._32, Value._33);

	// 판단 1. fScaleX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fScaleX) || !std::isfinite(fScaleY) || !std::isfinite(fScaleZ) ||
		fScaleX <= SOURCE_BONE_MINIMUM_BASIS_LENGTH || fScaleY <= SOURCE_BONE_MINIMUM_BASIS_LENGTH ||
		fScaleZ <= SOURCE_BONE_MINIMUM_BASIS_LENGTH)
	{
		return false;
	}

	const f32_t fScaleProduct = fScaleX * fScaleY * fScaleZ;
	const f32_t fNormalizedDeterminant = std::abs(Basis_Determinant(Value)) / fScaleProduct;

	return std::isfinite(fNormalizedDeterminant) &&
		   fNormalizedDeterminant >= SOURCE_BONE_MINIMUM_NORMALIZED_DETERMINANT;
}

// 대표 호출 위치 · CEffectPresentationService::Spawn (ePolicy에 Desc.eScalePolicy 전달)
// WorldScale.x, WorldScale.y, WorldScale.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t Is_ValidCueScaleDescriptor(const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY ePolicy, const float3_t& WorldScale)
{
	if (ePolicy >= Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY::END)
	{
		return false;
	}

	if (Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE == ePolicy)
	{
		return true;
	}

	return std::isfinite(WorldScale.x) && std::isfinite(WorldScale.y) && std::isfinite(WorldScale.z) &&
		   WorldScale.x > 0.f && WorldScale.y > 0.f && WorldScale.z > 0.f &&
		   WorldScale.x <= CUE_MAXIMUM_AUTHORED_WORLD_SCALE && WorldScale.y <= CUE_MAXIMUM_AUTHORED_WORLD_SCALE &&
		   WorldScale.z <= CUE_MAXIMUM_AUTHORED_WORLD_SCALE;
}

// 대표 호출 위치 · Resolve_SourceAnchors
// Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE 값이 ePolicy와 같은 경우 true를 반환한다. SampledOwnerAnchor 값을 인자 OutAnchor에 기록한다.
bool_t Try_BuildCueScalePolicyAnchor(
	const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY ePolicy,
	const float3_t& WorldScale,
	const float4x4_t& SampledOwnerAnchor,
	float4x4_t& OutAnchor)
{
	OutAnchor = {};

	if (!Is_ValidCueScaleDescriptor(ePolicy, WorldScale) || !Is_NonDegenerateAffineMatrix(SampledOwnerAnchor))
	{
		return false;
	}

	if (Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE == ePolicy)
	{
		OutAnchor = SampledOwnerAnchor;
		return true;
	}

	const f32_t fScaleX = Basis_Length(SampledOwnerAnchor._11, SampledOwnerAnchor._12, SampledOwnerAnchor._13);
	const f32_t fScaleY = Basis_Length(SampledOwnerAnchor._21, SampledOwnerAnchor._22, SampledOwnerAnchor._23);
	const f32_t fScaleZ = Basis_Length(SampledOwnerAnchor._31, SampledOwnerAnchor._32, SampledOwnerAnchor._33);

	if (!Is_CueOwnerScaleDriftWithinLimit(fScaleX, fScaleY, fScaleZ))
	{
		return false;
	}

	const f32_t fXY = std::abs(
		Basis_Dot(
			SampledOwnerAnchor._11,
			SampledOwnerAnchor._12,
			SampledOwnerAnchor._13,
			SampledOwnerAnchor._21,
			SampledOwnerAnchor._22,
			SampledOwnerAnchor._23) /
		(fScaleX * fScaleY));
	const f32_t fXZ = std::abs(
		Basis_Dot(
			SampledOwnerAnchor._11,
			SampledOwnerAnchor._12,
			SampledOwnerAnchor._13,
			SampledOwnerAnchor._31,
			SampledOwnerAnchor._32,
			SampledOwnerAnchor._33) /
		(fScaleX * fScaleZ));
	const f32_t fYZ = std::abs(
		Basis_Dot(
			SampledOwnerAnchor._21,
			SampledOwnerAnchor._22,
			SampledOwnerAnchor._23,
			SampledOwnerAnchor._31,
			SampledOwnerAnchor._32,
			SampledOwnerAnchor._33) /
		(fScaleY * fScaleZ));
	const f32_t fSignedNormalizedDeterminant = Basis_Determinant(SampledOwnerAnchor) / (fScaleX * fScaleY * fScaleZ);

	// 판단 1. fSignedNormalizedDeterminant가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (fXY > CUE_OWNER_ORTHOGONAL_TOLERANCE || fXZ > CUE_OWNER_ORTHOGONAL_TOLERANCE ||
		fYZ > CUE_OWNER_ORTHOGONAL_TOLERANCE || !std::isfinite(fSignedNormalizedDeterminant) ||
		fSignedNormalizedDeterminant < CUE_OWNER_MINIMUM_SIGNED_DETERMINANT)
	{
		return false;
	}

	OutAnchor = SampledOwnerAnchor;

	const f32_t fScaleFactors[3]{WorldScale.x / fScaleX, WorldScale.y / fScaleY, WorldScale.z / fScaleZ};
	OutAnchor._11 *= fScaleFactors[0];
	OutAnchor._12 *= fScaleFactors[0];
	OutAnchor._13 *= fScaleFactors[0];
	OutAnchor._21 *= fScaleFactors[1];
	OutAnchor._22 *= fScaleFactors[1];
	OutAnchor._23 *= fScaleFactors[1];
	OutAnchor._31 *= fScaleFactors[2];
	OutAnchor._32 *= fScaleFactors[2];
	OutAnchor._33 *= fScaleFactors[2];

	return Is_NonDegenerateAffineMatrix(OutAnchor);
}

// 대표 호출 위치 · CEffectPresentationService::Spawn_Immediate (WorldScale에 Desc.vWorldScale 전달)
// eScalePolicy, WorldScale, SampledOwnerAnchor를 Try_BuildCueScalePolicyAnchor에 넘긴다.
bool_t Try_ComposeCueScalePolicyRoot(
	const Client::EFFECT_TRANSFORM_DESC& LocalTransform,
	const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
	const float3_t& WorldScale,
	const float4x4_t& SampledOwnerAnchor,
	const Client::EFFECT_ORIENTATION_POLICY eOrientationPolicy,
	const f32_t fActionFacingYawDegrees,
	float4x4_t& OutRoot)
{
	float4x4_t EffectiveAnchor{};

	return Try_BuildCueScalePolicyAnchor(eScalePolicy, WorldScale, SampledOwnerAnchor, EffectiveAnchor) &&
		   Client::CAnimationEffectCueDocument::Try_ComposeRootTransform(
			   LocalTransform,
			   EffectiveAnchor,
			   eOrientationPolicy,
			   fActionFacingYawDegrees,
			   OutRoot);
}

// 대표 호출 위치 · Resolve_SourceAnchors
// Is_NonDegenerateAffineMatrix(RawBone) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t Has_ExpectedArtistSourceBoneCombinedScale(const float4x4_t& RawBone, const f32_t fExpectedScale)
{
	if (!Is_NonDegenerateAffineMatrix(RawBone))
	{
		return false;
	}

	const f32_t fScaleX = Basis_Length(RawBone._11, RawBone._12, RawBone._13);
	const f32_t fScaleY = Basis_Length(RawBone._21, RawBone._22, RawBone._23);
	const f32_t fScaleZ = Basis_Length(RawBone._31, RawBone._32, RawBone._33);
	const f32_t fToleranceMultiplier = fExpectedScale / ARTIST_SOURCE_BONE_COMBINED_SCALE;
	const f32_t fMinimumScale = (std::min)({fScaleX, fScaleY, fScaleZ});
	const f32_t fMaximumScale = (std::max)({fScaleX, fScaleY, fScaleZ});

	if (std::abs(fScaleX - fExpectedScale) > ARTIST_SOURCE_BONE_COMBINED_SCALE_TOLERANCE * fToleranceMultiplier ||
		std::abs(fScaleY - fExpectedScale) > ARTIST_SOURCE_BONE_COMBINED_SCALE_TOLERANCE * fToleranceMultiplier ||
		std::abs(fScaleZ - fExpectedScale) > ARTIST_SOURCE_BONE_COMBINED_SCALE_TOLERANCE * fToleranceMultiplier ||
		fMaximumScale - fMinimumScale > ARTIST_SOURCE_BONE_UNIFORM_SCALE_TOLERANCE * fToleranceMultiplier)
	{
		return false;
	}

	const f32_t fXY = std::abs(
		Basis_Dot(RawBone._11, RawBone._12, RawBone._13, RawBone._21, RawBone._22, RawBone._23) / (fScaleX * fScaleY));
	const f32_t fXZ = std::abs(
		Basis_Dot(RawBone._11, RawBone._12, RawBone._13, RawBone._31, RawBone._32, RawBone._33) / (fScaleX * fScaleZ));
	const f32_t fYZ = std::abs(
		Basis_Dot(RawBone._21, RawBone._22, RawBone._23, RawBone._31, RawBone._32, RawBone._33) / (fScaleY * fScaleZ));

	return fXY <= SOURCE_BONE_ORTHOGONAL_TOLERANCE && fXZ <= SOURCE_BONE_ORTHOGONAL_TOLERANCE &&
		   fYZ <= SOURCE_BONE_ORTHOGONAL_TOLERANCE;
}

NS_END

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// strEffectAssetId의 접두사를 "effect.vehicle."와 비교해 문자열을 분류한다.
bool_t CEffectPresentationService::Requires_SourceBoneImportScaleNormalization(
	const string& strEffectAssetId, const string& strRuntimeAnchorSlotId)
{
	// The butterfly and its two companion emitters share this measured pelvis
	// anchor. Leave the other Artist foot and camera attachments unchanged.
	if (strEffectAssetId == "effect.artist.skill.31930.full.restore" && strRuntimeAnchorSlotId == "GRABBED_SOCKET_BODY")
	{
		return true;
	}

	// V particles already use meters; its measured effectroot retains the import basis.
	if (strRuntimeAnchorSlotId == "b_effectroot" &&
		(strEffectAssetId == "effect.warlord.skill.17170.full.restore" ||
		 strEffectAssetId == "effect.warlord.skill.17170.clip1.full.restore" ||
		 strEffectAssetId == "effect.warlord.skill.17170.clip2.full.restore" ||
		 strEffectAssetId == "effect.warlord.skill.17170.clip3.full.restore"))
	{
		return true;
	}

	// The product four-slash documents reuse the measured source weapon socket.
	if ((strEffectAssetId == "effect.valtan.carrier-v1.attack.four-slash.active.clip-01" ||
		 strEffectAssetId == "effect.valtan.carrier-v1.attack.four-slash.active.clip-02") &&
		strRuntimeAnchorSlotId == "StartControl")
	{
		return true;
	}

	// The independent 400424 dash keeps the same measured Valtan socket.
	if (strEffectAssetId == "effect.valtan.dash-charge.source.shield" && strRuntimeAnchorSlotId == "FX_Att_01")
	{
		return true;
	}

	// Source particles are already meters. These measured Warlord/Lance
	// combined bones retain a 0.01 import basis while translations are meters.
	// Normalize that basis once; preserve source StartSize and model geometry.
	// Vehicle models (admission 0.0001, rig root 100) measure the same 0.01 basis.
	// The Esther Silian NPC body is cooked through the same NPC pipeline.
	// The Waterpang water gun rides bip001-prop3 on every class body (0.01 basis).
	return strEffectAssetId.starts_with("effect.vehicle.") ||
		   strEffectAssetId.starts_with("effect.maharaka.watergun.") ||
		   strEffectAssetId.starts_with("effect.guardianknight.") ||
		   strEffectAssetId.starts_with("effect.esther.silian.") ||
		   strEffectAssetId.starts_with("effect.esther.inanna.") ||
		   strEffectAssetId.starts_with("effect.esther.ninave.") ||
		   strEffectAssetId.starts_with("effect.esther.bahuntur.") ||
		   strEffectAssetId.starts_with("effect.esther.wei.") ||
		   (strEffectAssetId.starts_with("effect.valtan.action.") && strEffectAssetId.ends_with(".full.restore")) ||
		   strEffectAssetId == WARLORD_Q_SOURCE_BONE_SCALE.strEffectAssetId ||
		   strEffectAssetId == "effect.warlord.skill.17250.clip1.full.restore" ||
		   strEffectAssetId == "effect.warlord.skill.17250.clip2.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34610.clip1.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34610.clip2.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34610.clip3.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34650.clip1.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34650.clip2.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34630.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34630.clip1.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34630.clip2.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34630.clip3.full.restore" ||
		   strEffectAssetId == "effect.lancemaster.skill.34630.clip4.full.restore";
}

// 원본 본의 예상 결합 배율을 검증한 뒤 앵커의 월드 변환을 OutWorld에 전달한다.
bool_t CEffectPresentationService::Build_SourceBoneAnchorWorld(
	const EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC& Desc, float4x4_t& OutWorld)
{
	OutWorld = {};

	if (!Has_ExpectedArtistSourceBoneCombinedScale(Desc.RawBone) || !Is_NonDegenerateAffineMatrix(Desc.OwnerWorld))
	{
		return false;
	}

	float4x4_t BoneWithoutImportScale = Desc.RawBone;
	constexpr f32_t COMBINED_SCALE_RECIPROCAL = 1.f / ARTIST_SOURCE_BONE_COMBINED_SCALE;
	BoneWithoutImportScale._11 *= COMBINED_SCALE_RECIPROCAL;
	BoneWithoutImportScale._12 *= COMBINED_SCALE_RECIPROCAL;
	BoneWithoutImportScale._13 *= COMBINED_SCALE_RECIPROCAL;
	BoneWithoutImportScale._21 *= COMBINED_SCALE_RECIPROCAL;
	BoneWithoutImportScale._22 *= COMBINED_SCALE_RECIPROCAL;
	BoneWithoutImportScale._23 *= COMBINED_SCALE_RECIPROCAL;
	BoneWithoutImportScale._31 *= COMBINED_SCALE_RECIPROCAL;
	BoneWithoutImportScale._32 *= COMBINED_SCALE_RECIPROCAL;
	BoneWithoutImportScale._33 *= COMBINED_SCALE_RECIPROCAL;
	XMStoreFloat4x4(&OutWorld, XMLoadFloat4x4(&BoneWithoutImportScale) * XMLoadFloat4x4(&Desc.OwnerWorld));

	if (!Is_NonDegenerateAffineMatrix(OutWorld))
	{
		OutWorld = {};
		return false;
	}

	return true;
}

// 호출 위치 · CEffect_Tool::Resolve_AuthoringSourceAnchors(Effect_Tool.cpp)
// eScalePolicy, WorldScale, SampledOwnerAnchor, OutAnchor를 Try_BuildCueScalePolicyAnchor에 넘겨 그 결과를 반환한다.
bool_t CEffectPresentationService::Build_CueScalePolicyAnchor(
	const VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
	const float3_t& WorldScale,
	const float4x4_t& SampledOwnerAnchor,
	float4x4_t& OutAnchor)
{
	return Try_BuildCueScalePolicyAnchor(eScalePolicy, WorldScale, SampledOwnerAnchor, OutAnchor);
}

// 호출 위치 · CEffect_Tool::Resolve_PreviewRoot(Effect_Tool_Playback.cpp)
// LocalTransform, eScalePolicy, WorldScale를 Try_ComposeCueScalePolicyRoot에 넘긴다.
bool_t CEffectPresentationService::Build_CueScalePolicyRoot(
	const EFFECT_TRANSFORM_DESC& LocalTransform,
	const VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
	const float3_t& WorldScale,
	const float4x4_t& SampledOwnerAnchor,
	float4x4_t& OutRoot)
{
	return Try_ComposeCueScalePolicyRoot(
		LocalTransform,
		eScalePolicy,
		WorldScale,
		SampledOwnerAnchor,
		EFFECT_ORIENTATION_POLICY::ANCHOR,
		0.f,
		OutRoot);
}

NS_END
