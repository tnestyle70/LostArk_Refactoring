#include "Effect_Playback_Internal.h"

// 재생 중인 입자의 상태를 도구에서 읽을 수 있게 복사한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 현재 프레임의 표본 시각과 파티클 상태를 OutProbe에 기록한다. 진단에서 확인할 첫 SubUV 등의 실제 표본도 수집한다.
// 직접 호출 위치 · CEffectObject::Query_ParticleRuntimeProbe(Effect_Object.h).
bool_t CEffectPlayback::Query_ParticleRuntimeProbe(
	const string_view strElementId, EFFECT_PARTICLE_RUNTIME_PROBE& OutProbe) const
{
	OutProbe = {};
	OutProbe.fSampleTimeSeconds = m_Frame.fSampleTimeSeconds;

	const EFFECT_ELEMENT_DESC* pElement = nullptr;

	for (const EFFECT_ELEMENT_DESC& Element : Get_StagedDocument().Elements)
	{
		if (Element.strElementId == strElementId)
		{
			pElement = &Element;
			break;
		}
	}

	// 판단 1. pElement의 멤버 strElementId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pElement)
	{
		return false;
	}

	OutProbe.bMeshRenderer = Is_MeshParticle(*pElement);

	for (const EFFECT_EVALUATED_PARTICLE& Particle : m_Frame.Particles)
	{
		// 판단 2. 이번 순회의 ID 기준은 strElementId이다. Particle.pElement->strElementId 값이 다르면 이 항목을 건너뛴다.
		if (nullptr == Particle.pElement || Particle.pElement->strElementId != strElementId)
		{
			continue;
		}

		if (0u == OutProbe.iActiveParticleCount)
		{
			OutProbe.fFirstAlpha = Particle.Color.w;
			OutProbe.fMinAlpha = Particle.Color.w;
			OutProbe.fMaxAlpha = Particle.Color.w;
			OutProbe.vFirstDynamicParameter = Particle.vDynamicParameter;
			OutProbe.vMinDynamicParameter = Particle.vDynamicParameter;
			OutProbe.vMaxDynamicParameter = Particle.vDynamicParameter;
			OutProbe.fFirstNormalizedLife = Particle.fNormalizedLife;
			OutProbe.fFirstSubImageIndex = Particle.fSubImageIndex;
			OutProbe.vFirstWorldPosition = Get_Translation(Particle.World);
		}
		else
		{
			OutProbe.fMinAlpha = (std::min)(OutProbe.fMinAlpha, Particle.Color.w);
			OutProbe.fMaxAlpha = (std::max)(OutProbe.fMaxAlpha, Particle.Color.w);
			OutProbe.vMinDynamicParameter = {
				(std::min)(OutProbe.vMinDynamicParameter.x, Particle.vDynamicParameter.x),
				(std::min)(OutProbe.vMinDynamicParameter.y, Particle.vDynamicParameter.y),
				(std::min)(OutProbe.vMinDynamicParameter.z, Particle.vDynamicParameter.z),
				(std::min)(OutProbe.vMinDynamicParameter.w, Particle.vDynamicParameter.w)};
			OutProbe.vMaxDynamicParameter = {
				(std::max)(OutProbe.vMaxDynamicParameter.x, Particle.vDynamicParameter.x),
				(std::max)(OutProbe.vMaxDynamicParameter.y, Particle.vDynamicParameter.y),
				(std::max)(OutProbe.vMaxDynamicParameter.z, Particle.vDynamicParameter.z),
				(std::max)(OutProbe.vMaxDynamicParameter.w, Particle.vDynamicParameter.w)};
		}

		++OutProbe.iActiveParticleCount;
	}

	if (0u == OutProbe.iActiveParticleCount || !pElement->SourceRecipe.bEnabled)
	{
		return true;
	}

	const EFFECT_SOURCE_MODULE_DESC* pRequired = Find_SourceModule(*pElement, "particlemodulerequired");
	const string_view strSubUVMode =
		nullptr == pRequired ? string_view{} : SourceString(*pRequired, "interpolationmethod");
	const uint32_t iColumns = static_cast<uint32_t>(
		(std::max)(1.f, nullptr == pRequired ? 1.f : SourceNumber(*pRequired, "subimages_horizontal", 1.f)));
	const uint32_t iRows = static_cast<uint32_t>(
		(std::max)(1.f, nullptr == pRequired ? 1.f : SourceNumber(*pRequired, "subimages_vertical", 1.f)));
	const uint64_t iFrameCount = static_cast<uint64_t>(iColumns) * static_cast<uint64_t>(iRows);

	if (iFrameCount > UINT32_MAX)
	{
		return false;
	}

	const EFFECT_EVALUATED_PARTICLE* pFirst = nullptr;

	for (const EFFECT_EVALUATED_PARTICLE& Particle : m_Frame.Particles)
	{
		if (nullptr != Particle.pElement && Particle.pElement->strElementId == strElementId)
		{
			pFirst = &Particle;
			break;
		}
	}

	// 판단 3. pFirst의 참조를 얻은 경우에만 멤버 fSubImageIndex에 접근한다.
	if (nullptr != pFirst)
	{
		const bool_t bHasSubUV =
			iFrameCount > 1u && !strSubUVMode.empty() && strSubUVMode != "none" && strSubUVMode != "psuvim_none";
		const EFFECT_SUBUV_FRAME_DESC SourceSubUV = Resolve_SourceSubUVFrame(
			bHasSubUV ? iColumns : 1u,
			bHasSubUV ? iRows : 1u,
			bHasSubUV ? pFirst->fSubImageIndex : 0.f,
			false,
			false,
			pFirst->fDistributionRandom,
			bHasSubUV && Is_EffectSourceLinearBlendSubUVMode(strSubUVMode));
		EFFECT_SUBUV_FRAME_DESC ResolvedSubUV;

		if (!Resolve_ParticleSpriteSubUV(*pFirst, SourceSubUV, ResolvedSubUV))
		{
			return false;
		}

		OutProbe.FirstSubUV = ResolvedSubUV;
	}

	return true;
}

NS_END
