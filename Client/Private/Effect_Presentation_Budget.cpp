#include "Effect_Presentation_Internal.h"

// 새 요청을 받기 전에 활성 효과와 대기 중인 효과의 비용을 함께 확인한다.
NS_BEGIN(EffectPresentationPrivate)

bool_t Add_BudgetValue(uint64_t& Target, const uint64_t Increment)
{
	if (Increment > (numeric_limits<uint64_t>::max)() - Target)
	{
		return false;
	}

	Target += Increment;

	return true;
}

// 대표 호출 위치 · Current_ActiveBudget (Value에 Effect.AdmissionCost 전달)
// InOut.iEstimatedDrawSubmissions, Value.iEstimatedDrawSubmissions를 Add_BudgetValue에 넘긴다.
bool_t Add_BudgetCost(Client::EFFECT_SCENE_BUDGET_COST& InOut, const Client::EFFECT_SCENE_BUDGET_COST& Value)
{
	return Add_BudgetValue(InOut.iEffects, Value.iEffects) && Add_BudgetValue(InOut.iParticles, Value.iParticles) &&
		   Add_BudgetValue(InOut.iMeshParticles, Value.iMeshParticles) &&
		   Add_BudgetValue(InOut.iTrailPoints, Value.iTrailPoints) &&
		   Add_BudgetValue(InOut.iAfterImages, Value.iAfterImages) && Add_BudgetValue(InOut.iLights, Value.iLights) &&
		   Add_BudgetValue(InOut.iScreenPosts, Value.iScreenPosts) &&
		   Add_BudgetValue(InOut.iScreenOverlays, Value.iScreenOverlays) &&
		   Add_BudgetValue(InOut.iEstimatedDrawSubmissions, Value.iEstimatedDrawSubmissions);
}

// 호출 위치 · EFFECT_SPAWN_FAILURE_DIAGNOSTIC::~EFFECT_SPAWN_FAILURE_DIAGNOSTIC (cost에 request->second 전달)
// 효과·렌더 항목·조명 등 예산 항목의 현재 집계를 구분 문자열로 포맷해 생성 거절 사유에 표시한다.
string Budget_Diagnostic(const Client::EFFECT_SCENE_BUDGET_COST& cost)
{
	return std::to_string(cost.iEffects) + "/" + std::to_string(cost.iParticles) + "/" +
		   std::to_string(cost.iMeshParticles) + "/" + std::to_string(cost.iTrailPoints) + "/" +
		   std::to_string(cost.iAfterImages) + "/" + std::to_string(cost.iLights) + "/" +
		   std::to_string(cost.iScreenPosts) + "/" + std::to_string(cost.iScreenOverlays) + "/" +
		   std::to_string(cost.iEstimatedDrawSubmissions);
}

NS_END

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// 대표 호출 위치 · CEffectPresentationService::Get_SceneBudgetProbe
// Add_BudgetCost에 Result, Effect.AdmissionCost를 인자로 전달한다.
EFFECT_SCENE_BUDGET_COST CEffectPresentationService::Current_ActiveBudget()
{
	EFFECT_SCENE_BUDGET_COST Result;

	for (const ACTIVE_EFFECT& Effect : m_ActiveEffects)
	{
		if (!Effect.bSupersededRecoveryCue)
		{
			Add_BudgetCost(Result, Effect.AdmissionCost);
		}
	}

	return Result;
}

// 대표 호출 위치 · CEffectPresentationService::Get_SceneBudgetProbe
// Add_BudgetCost에 Result, Pending.AdmissionCost를 인자로 전달한다.
EFFECT_SCENE_BUDGET_COST CEffectPresentationService::Current_PendingBudget()
{
	EFFECT_SCENE_BUDGET_COST Result;

	for (const PENDING_EFFECT_SPAWN& Pending : m_PendingEffectSpawns)
	{
		Add_BudgetCost(Result, Pending.AdmissionCost);
	}

	return Result;
}

static bool_t Accumulate_OwnerBudget(
	EFFECT_SCENE_BUDGET_COST& Scene,
	EFFECT_SCENE_BUDGET_COST& OwnerTotal,
	const EFFECT_OWNER_VIEW& Owner,
	const EFFECT_SCENE_BUDGET_COST& Cost,
	const EFFECT_OWNER_VIEW& CostOwner)
{
	return Add_BudgetCost(Scene, Cost) && (!Same_Owner(CostOwner, Owner) || Add_BudgetCost(OwnerTotal, Cost));
}

// 대표 호출 위치 · CEffectPresentationService::Spawn
// Resolve_Owner에 Effect를 인자로 전달한다.
bool_t CEffectPresentationService::Validate_BudgetAccounting(
	const EFFECT_OWNER_VIEW& Owner,
	const EFFECT_SCENE_BUDGET_COST& Candidate,
	const bool_t bIncludePending,
	string& strOutStatus)
{
	// Costs are diagnostic reservations, not a reason to hide an entire
	// effect. All levels and local/remote owners use the same prepared
	// resource and renderer validation. Reject only corrupt accounting.
	EFFECT_SCENE_BUDGET_COST Scene;
	EFFECT_SCENE_BUDGET_COST OwnerTotal;

	for (const ACTIVE_EFFECT& Effect : m_ActiveEffects)
	{
		if (!Effect.bSupersededRecoveryCue &&
			!Accumulate_OwnerBudget(Scene, OwnerTotal, Owner, Effect.AdmissionCost, Resolve_Owner(Effect)))
		{
			strOutStatus = "Effect cost accounting overflowed.";
			return false;
		}
	}

	// 판단 1. 새 발생을 허용할 수 있는지 계산할 때 아직 화면에 없는 대기 요청도 선택적으로 합산한다. 활성 수만 세어 같은 프레임의 여러 요청이 소유자 예산을 동시에 넘지 않게 한다.
	if (bIncludePending)
	{
		for (const PENDING_EFFECT_SPAWN& Pending : m_PendingEffectSpawns)
		{
			if (!Accumulate_OwnerBudget(Scene, OwnerTotal, Owner, Pending.AdmissionCost, Resolve_Owner(Pending.Desc)))
			{
				strOutStatus = "Effect cost accounting overflowed.";
				return false;
			}
		}
	}

	if (!Accumulate_OwnerBudget(Scene, OwnerTotal, Owner, Candidate, Owner))
	{
		strOutStatus = "Effect cost accounting overflowed.";
		return false;
	}

	strOutStatus.clear();

	return true;
}

// Staged 값을 인자 OutCost에 기록한다.
bool_t CEffectPresentationService::Estimate_DocumentBudget(
	const EFFECT_DOCUMENT_DESC& Document, EFFECT_SCENE_BUDGET_COST& OutCost, string& strOutStatus)
{
	EFFECT_SCENE_BUDGET_COST Staged;
	Staged.iEffects = 1u;

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		// 판단 1. 장면 예산은 현재 화면에 제출할 표시 요소에서 집계한다. 보이지 않는 요소를 제외한 뒤 입자·메시·트레일·조명 등의 비용을 해당 항목에 더한다.
		if (!Element.bVisible)
		{
			continue;
		}

		const EFFECT_DETAIL_DESC& Detail = Element.Detail;
		const bool_t bSourceParticle =
			Element.SourceRecipe.bEnabled &&
			(Element.SourceRecipe.strRendererShape == "mesh" || Element.SourceRecipe.strRendererShape == "sprite" ||
			 Element.SourceRecipe.strRendererShape == "decal");
		const bool_t bParticle = Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE || bSourceParticle;
		const bool_t bMeshParticle = bParticle && (Element.Renderer.eType == EFFECT_RENDERER_TYPE::MESH_PARTICLE ||
												   Element.SourceRecipe.strRendererShape == "mesh");

		if (bParticle)
		{
			Staged.iParticles += Detail.Particle.iMaxParticles;

			if (bMeshParticle)
			{
				Staged.iMeshParticles += Detail.Particle.iMaxParticles;
				Staged.iEstimatedDrawSubmissions += Detail.Particle.iMaxParticles;
			}
			else
			{
				++Staged.iEstimatedDrawSubmissions;
			}
		}
		else if (
			Element.eKind == EFFECT_ELEMENT_KIND::MESH || Element.eKind == EFFECT_ELEMENT_KIND::SPRITE ||
			Element.eKind == EFFECT_ELEMENT_KIND::DECAL)
		{
			++Staged.iEstimatedDrawSubmissions;
		}

		if (Element.eKind == EFFECT_ELEMENT_KIND::TRAIL)
		{
			Staged.iTrailPoints += Detail.Trail.iMaxPoints;
			++Staged.iEstimatedDrawSubmissions;
		}

		if (Detail.Timing.fAfterImageSeconds > 0.f && Detail.AfterImage.iMaxCopies > 0u)
		{
			Staged.iAfterImages += Detail.AfterImage.iMaxCopies;
			Staged.iEstimatedDrawSubmissions += Detail.AfterImage.iMaxCopies;
		}

		if (Element.eKind == EFFECT_ELEMENT_KIND::LIGHT && Detail.Light.bEnabled)
		{
			++Staged.iLights;
			++Staged.iEstimatedDrawSubmissions;
		}

		if (Element.eKind == EFFECT_ELEMENT_KIND::SCREEN_POST && Detail.ScreenPost.bEnabled)
		{
			++Staged.iScreenPosts;
			++Staged.iEstimatedDrawSubmissions;
		}
	}

	OutCost = Staged;
	strOutStatus.clear();

	return true;
}

// 현재 장면의 활성 이펙트 비용과 예산 제한으로 거절된 생성 횟수를 진단 값으로 반환한다.
EFFECT_SCENE_BUDGET_PROBE CEffectPresentationService::Get_SceneBudgetProbe()
{
	EFFECT_SCENE_BUDGET_PROBE Probe;
	Probe.Active = Current_ActiveBudget();
	Probe.Pending = Current_PendingBudget();
	Probe.iRejectedSpawnCount = m_iSceneBudgetRejectedSpawnCount;

	return Probe;
}

NS_END
