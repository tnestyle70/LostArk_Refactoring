// 게시된 gameplay 데이터를 검증해 서버 정의로 로드하고, 정의 조회·실행 후보·수치 변경 후보를 구성한다.

#include "GameplayCatalog.h"
#include "Server_Defines.h"
#include "KoukuSaydonBrain.h"
#include "GameplayBootstrapFields.h"
#include "GameplayPatternRules.h"
#include "GameplayNumericColumns.h"
#include <Windows.h>
#include <charconv>
#include <locale>

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

namespace filesystem = std::filesystem;

namespace ranges = std::ranges;
using namespace GameplayBootstrap;

// 빈 목록일 때는 원래 reader처럼 입력 열을 읽지 않는다. 나머지는 원소의 stable ID와 해당 열을 대조한다.
static auto Find_BootstrapField(auto& rows, const auto& fields, size_t column, auto member)
{
	if (rows.empty())
	{
		return rows.end();
	}

	return ranges::find(rows, fields[column], member);
}

static bool Has_ConflictingBossPart(const vector<BOSS_PART_DEFINITION>& rows, const BOSS_PART_DEFINITION& part)
{
	for (const auto& existing : rows)
	{
		// 판단 1. 보스 부위는 이름으로 찾고 상태 비트로도 구분한다. 어느 하나라도 기존 부위와 겹치면 서로 다른 부위의 파괴 상태를 구별할 수 없다.
		if (existing.strPartId == part.strPartId || existing.iStateMask == part.iStateMask)
		{
			return true;
		}
	}

	return false;
}

// Publish-GameplayBalance.ps1이 쓰는 PATTERN 한 줄이다. fields[0]은 행 종류다.
// Parse_BootstrapRows의 지역 사본만 채운다. 실패하면 이 사본을 버리고 m_BossPatterns에는 넣지 않는다.
static bool Read_PatternDefinition(const vector<string_view>& fields, BOSS_PATTERN_DEFINITION& pattern)
{
	// 판단 1. 인카운터는 패턴 목록을 소유한다. patternId는 후속 행이 참조하고 actionId는 실행할 동작을 가리킨다.
	if (fields.size() != 17u)
	{
		return false;
	}

	if (!IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]))
	{
		return false;
	}

	pattern.strEncounterId = fields[1];
	pattern.strPatternId = fields[2];
	pattern.strActionId = fields[3];

	// 판단 2. selectionMode에 따라 방에서 쓰는 값이 다르다. 후보의 HP 범위와 한 번 통과하는 발동 HP를 구분한다.
	if (!ParseBossPatternSelection(fields[4], pattern.eSelection))
	{
		return false;
	}

	if (!ParseNumber(fields[5], pattern.iMinimumHealthBar) || !ParseNumber(fields[6], pattern.iMaximumHealthBar))
	{
		return false;
	}

	// 판단 2-1. 발탄은 이 줄을 지났을 때 기믹 후보를 만든다. 패턴 이름의 숫자에서 HP를 추정하지 않는다.
	// 한 번의 피해로 여러 기준을 넘으면 ValtanPatternSelection에서 HP와 triggerOrder로 순서를 정한다.
	if (!ParseNumber(fields[7], pattern.iTriggerHealthBar) || !ParseNumber(fields[8], pattern.iTriggerOrder))
	{
		return false;
	}

	// 판단 2-2. 일반 패턴의 가중치와 연속 사용 제한은 별도다. 테스트 전용 행에는 0도 올 수 있다.
	if (!ParseNumber(fields[9], pattern.iSelectionWeight) || !ParseNumber(fields[10], pattern.iMaximumConsecutiveUses))
	{
		return false;
	}

	// 판단 3. 후보 거리의 단위는 m다. NaN은 비교만으로 걸러지지 않으므로 유한성도 확인한다.
	if (!ParseNumber(fields[11], pattern.fMinimumRange) || !ParseNumber(fields[12], pattern.fMaximumRange))
	{
		return false;
	}

	if (!isfinite(pattern.fMinimumRange) || !isfinite(pattern.fMaximumRange) || pattern.fMinimumRange < 0.f ||
		pattern.fMaximumRange <= pattern.fMinimumRange)
	{
		return false;
	}

	// 판단 4. 뒤에서 PATTERNSTAGE가 채울 개수다. 여기서는 선언 범위만 보고 누락은 전체 행을 읽은 뒤 검사한다.
	if (!ParseNumber(fields[13], pattern.iExpectedStageCount) || pattern.iExpectedStageCount == 0u ||
		pattern.iExpectedStageCount > 64u)
	{
		return false;
	}

	if (!ParseBossPatternArmorRequirement(fields[14], pattern.eArmorRequirement) ||
		!ParseBossPatternPhaseRequirement(fields[15], pattern.ePhaseRequirement))
	{
		return false;
	}

	// 판단 5. 임의의 정수를 bool로 바꾸면 깨진 값도 무적으로 실행된다. 게시자가 약속한 0과 1만 받는다.
	uint32_t invulnerableFlag = 0u;

	if (!ParseNumber(fields[16], invulnerableFlag) || invulnerableFlag > 1u)
	{
		return false;
	}

	pattern.bInvulnerableWhileRunning = invulnerableFlag == 1u;

	return true;
}

// 쿠크의 판정 창은 같은 패턴 안에서도 여러 번 열린다. 입력 순번은 뒤따르는 결과 행이 참조하는 위치다.
// 구버전의 공통 20열을 먼저 읽고, 추가 열은 Parse_BootstrapRows에서 종류별로 확인한다.
static bool Read_LogicWindow(
	const vector<string_view>& fields, uint32_t& windowIndex, BOSS_PATTERN_LOGIC_WINDOW& window)
{
	if (fields.size() != 20u && fields.size() != 21u && fields.size() != 22u && fields.size() != 26u)
	{
		return false;
	}

	if (!IsStableId(fields[1]) || !IsStableId(fields[2]) || !ParseNumber(fields[3], windowIndex))
	{
		return false;
	}

	if (!IsStableId(fields[4]) || !ParseBossPatternLogicKind(fields[5], window.eKind))
	{
		return false;
	}

	window.strWindowId = fields[4];

	// 판단 1. startMs는 패턴 안의 시각이고 durationMs는 판정이 유지되는 길이다. 길이가 0이면 판정할 시각이 없다.
	if (!ParseNumber(fields[6], window.iStartMs) || !ParseNumber(fields[7], window.iDurationMs) ||
		window.iDurationMs == 0u)
	{
		return false;
	}

	// 판단 2. 부채꼴은 XZ 평면의 m 단위 중심과 반경, 도 단위 방향과 반각으로 검사한다.
	if (!ParseNumber(fields[8], window.iSectorCount) || window.iSectorCount > 64u)
	{
		return false;
	}

	if (!ParseNumber(fields[9], window.fCenterX) || !isfinite(window.fCenterX) ||
		!ParseNumber(fields[10], window.fCenterZ) || !isfinite(window.fCenterZ))
	{
		return false;
	}

	if (!ParseNumber(fields[11], window.fOuterRadiusM) || !isfinite(window.fOuterRadiusM) || window.fOuterRadiusM < 0.f)
	{
		return false;
	}

	if (!ParseNumber(fields[12], window.fStopYawDegrees) || !isfinite(window.fStopYawDegrees))
	{
		return false;
	}

	if (!ParseNumber(fields[13], window.fHalfAngleDegrees) || !isfinite(window.fHalfAngleDegrees) ||
		window.fHalfAngleDegrees < 0.f || window.fHalfAngleDegrees > 180.f)
	{
		return false;
	}

	if (!ParseNumber(fields[14], window.fMaxDistanceM) || !isfinite(window.fMaxDistanceM) || window.fMaxDistanceM < 0.f)
	{
		return false;
	}

	// 판단 3. 무적 구역에서만 문턱을 4로 제한한다. 다른 종류의 기믹은 threshold의 뜻이 다르다.
	if (!ParseNumber(fields[15], window.iPoseIndex) || window.iPoseIndex > 7u ||
		!ParseNumber(fields[16], window.iThreshold))
	{
		return false;
	}

	if (window.eKind == BOSS_PATTERN_LOGIC_KIND::INVULNERABILITY_ZONE && window.iThreshold > 4u)
	{
		return false;
	}

	if (!ParseNumber(fields[17], window.fShieldArcDegrees) || !isfinite(window.fShieldArcDegrees) ||
		window.fShieldArcDegrees < 0.f || window.fShieldArcDegrees > 360.f)
	{
		return false;
	}

	// 판단 4. 성공 시 패턴을 종료하는 규칙과 구역별 카드 무늬를 같은 창에 귀속한다.
	uint32_t endsPattern = 0u;

	if (!ParseNumber(fields[18], endsPattern) || endsPattern > 1u)
	{
		return false;
	}

	window.bEndsPatternOnSuccess = endsPattern == 1u;

	return ParseMechanicCardSymbols(fields[19], window.SectorSymbols);
}

static bool Has_ConflictingPattern(const vector<BOSS_PATTERN_DEFINITION>& rows, const BOSS_PATTERN_DEFINITION& pattern)
{
	for (const auto& existing : rows)
	{
		// 판단 1. 패턴 ID와 실행 actionId는 각각 정의 하나를 가리켜야 한다. 둘 중 하나라도 겹치면 새 패턴을 독립 항목으로 등록할 수 없다.
		if (existing.strPatternId == pattern.strPatternId || existing.strActionId == pattern.strActionId)
		{
			return true;
		}
	}

	return false;
}

static bool Is_InvalidGripOffset(float value)
{
	return !isfinite(value) || abs(value) > 10.f;
}

static bool Exceeds_SoldierCountLimit(uint32_t count)
{
	return count > 32u;
}

static auto Find_NormalPattern(auto& patterns, string_view id)
{
	for (auto it = patterns.begin(); it != patterns.end(); ++it)
	{
		// 판단 1. 이름이 같아도 체력 기믹 패턴을 일반 회전 풀에서 실행하면 안 된다. ID와 일반 선택 종류를 함께 확인한다.
		if (it->strPatternId == id && it->eSelection == BOSS_PATTERN_SELECTION::NORMAL)
		{
			return it;
		}
	}

	return patterns.end();
}

static bool Has_StageActionTarget(
	const vector<BOSS_PATTERN_STAGE_ACTION>& rows, const BOSS_PATTERN_STAGE_ACTION& action, string_view targetId)
{
	for (const auto& existing : rows)
	{
		// 판단 1. 같은 발동 시점·동작·대상을 한 번 더 기록하면 같은 단계에서 행동이 중복 실행된다. 세 값의 조합으로 기존 기록을 찾는다.
		if (existing.eTrigger == action.eTrigger && existing.eKind == action.eKind && existing.strTargetId == targetId)
		{
			return true;
		}
	}

	return false;
}

static bool Has_TriggeredTarget(const vector<BOSS_PATTERN_STAGE_ACTION>& rows, const BOSS_PATTERN_STAGE_ACTION& action)
{
	for (const auto& existing : rows)
	{
		// 판단 1. 단계의 목표가 어느 시점에 이미 지정됐는지 본다. 같은 대상이더라도 진입과 종료는 서로 다른 트리거로 취급한다.
		if (existing.eTrigger == action.eTrigger && existing.strTargetId == action.strTargetId)
		{
			return true;
		}
	}

	return false;
}

static bool Has_IndependentBoss(
	const unordered_map<string, BOSS_RUNTIME_PROFILE>& rows,
	const BOSS_RUNTIME_PROFILE& boss,
	const unordered_set<string>& dependentBossArchetypeIds)
{
	for (const auto& entry : rows)
	{
		// 판단 1. 같은 조우 안에서도 종속 소환체는 독립 보스 역할을 맡지 않는다. 독립 소유자가 존재하는지 종속 아키타입을 제외하고 검사한다.
		if (entry.second.strEncounterId == boss.strEncounterId && !dependentBossArchetypeIds.contains(entry.first))
		{
			return true;
		}
	}

	return false;
}

static bool Is_AirborneTrigger(const BOSS_PATTERN_MECHANIC_TRIGGER& trigger)
{
	return trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_AIRBORNE ||
		   trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::PURSUIT_PROJECTILES;
}

static bool Has_TrackedGrip(const BOSS_PATTERN_LOGIC_WINDOW& window)
{
	for (const auto& region : window.CardRegions)
	{
		// 판단 1. 카드 영역의 월드 트랙 중 집기 위치를 실제로 기록한 키가 하나라도 있어야 추적되는 손잡이를 사용할 수 있다.
		for (const auto& key : region.WorldTrack.Keys)
		{
			if (key.bHasGripPosition)
			{
				return true;
			}
		}
	}

	return false;
}

static bool Is_TeleportTrigger(const BOSS_PATTERN_MECHANIC_TRIGGER& trigger)
{
	return trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::REAL_GAZE_TELEPORT ||
		   (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_XZ ||
			trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_GROUNDED);
}

static bool Has_ConflictingStageAfter(
	const vector<BOSS_PATTERN_STAGE_DEFINITION>& stages, size_t stageIndex, const BOSS_PATTERN_STAGE_DEFINITION& stage)
{
	for (size_t i = stageIndex + 1; i < stages.size(); ++i)
	{
		// 판단 1. 앞에서 확인한 단계와 이후 단계의 ID나 actionId가 겹치면 실행 결과를 특정 단계로 되돌릴 수 없다. 남은 구간에서 충돌을 찾는다.
		if (stages[i].strStageId == stage.strStageId || stages[i].strActionId == stage.strActionId)
		{
			return true;
		}
	}

	return false;
}

static bool Is_StrugglingUnderfootVolley(
	const BOSS_PATTERN_DEFINITION& pattern,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const BOSS_PATTERN_STAGE_ACTION& action)
{
	// 판단 1. 발밑 연속 공격의 전용 단계 이름은 발탄 최후 패턴에서만 해석한다. 다른 패턴의 비슷한 단계 이름이 같은 특수 처리를 타지 않게 한다.
	if ("VALTAN_STRUGGLING" != pattern.strPatternId)
	{
		return false;
	}

	for (uint32_t ordinal = 1u; ordinal <= 6u; ++ordinal)
	{
		const string suffix = "0" + to_string(ordinal);

		if ("STEP_06_TARGET_" + suffix == stage.strStageId &&
			"valtan.sequence.warp-jump-four-hand-twohand-roar-roar-dead.step-06.target-" + suffix ==
				stage.strActionId &&
			"combatobject.valtan.struggling.underfoot-" + suffix == action.strTargetId)
		{
			return true;
		}
	}

	return false;
}

static bool Has_StageAction(
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
	BOSS_PATTERN_STAGE_ACTION_KIND kind,
	string_view targetId)
{
	for (const auto& action : stage.Actions)
	{
		// 판단 1. 단계에 특정 행동이 있는지 알려면 행동 종류뿐 아니라 발동 시점과 대상도 같아야 한다. 다른 대상에 건 행동으로 요구 사항을 충족시키지 않는다.
		if (trigger == action.eTrigger && kind == action.eKind && targetId == action.strTargetId)
		{
			return true;
		}
	}

	return false;
}

static bool Has_BossFlagValue(
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
	string_view targetId,
	uint32_t value)
{
	for (const auto& action : stage.Actions)
	{
		// 판단 1. 플래그 설정은 이름만 같아도 시점이나 설정값이 다를 수 있다. 원하는 시점에 의도한 값을 설정하는 행동을 찾는다.
		if (trigger == action.eTrigger && BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG == action.eKind &&
			targetId == action.strTargetId && value == action.iValue)
		{
			return true;
		}
	}

	return false;
}

static bool Has_BossFlag(const BOSS_PATTERN_STAGE_DEFINITION& stage, string_view targetId)
{
	for (const auto& action : stage.Actions)
	{
		// 판단 1. 같은 대상 ID를 참조해도 보스 플래그를 바꾸는 행동이어야 플래그 사용 근거가 된다. 다른 종류의 단계 행동을 제외한다.
		if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG == action.eKind && targetId == action.strTargetId)
		{
			return true;
		}
	}

	return false;
}

static bool Has_GroggyAction(
	const BOSS_PATTERN_STAGE_DEFINITION* target, BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger, uint32_t value)
{
	return target && Has_BossFlagValue(*target, trigger, "boss.flag.groggy", value);
}

static bool Uses_NonTimedHit(const BOSS_COMBAT_OBJECT_HIT& hit)
{
	return BOSS_COMBAT_OBJECT_HIT_TRIGGER::TIMED != hit.eTrigger;
}

static bool Has_GameplayStageBody(const BOSS_PATTERN_STAGE_DEFINITION& stage)
{
	return stage.eHitShape != BOSS_PATTERN_HIT_SHAPE::NONE || !stage.Actions.empty() || !stage.AttackContacts.empty() ||
		   stage.Motion.eKind != BOSS_PATTERN_STAGE_MOTION_KIND::NONE || !stage.Motion.RootMotion.empty();
}

static size_t Count_WorldCombatBodies(
	const vector<BOSS_PATTERN_WORLD_SEQUENCE>& rows, const BOSS_PATTERN_LOGIC_WINDOW& window)
{
	size_t count = 0;

	for (const auto& cue : rows)
	{
		// 판단 1. 한 타격 창이 소유한 월드 발생 ID와 실제 전투 몸체가 있는 큐만 센다. 화면 전용 연출을 서버 타격의 몸체로 계산하지 않는다.
		if (cue.strOccurrenceId == window.strOwnerWorldOccurrenceId && cue.CombatBody.has_value())
		{
			++count;
		}
	}

	return count;
}

static auto Find_GatePattern(const vector<BOSS_PATTERN_DEFINITION>& patterns, string_view id, string_view gateId)
{
	for (auto it = patterns.begin(); it != patterns.end(); ++it)
	{
		// 판단 1. 관문 안에서 찾는 패턴은 ID와 관문 소속이 함께 일치해야 한다. 다른 관문에 속한 패턴을 같은 흐름에 끼우지 않는다.
		if (it->strPatternId == id && it->strGateId == gateId)
		{
			return it;
		}
	}

	return patterns.end();
}

static bool Reject_Preview(string& outReason, const char* reason)
{
	outReason = reason;
	return false;
}

static const BOSS_PATTERN_DEFINITION* Find_PreviewPattern(
	const vector<BOSS_PATTERN_DEFINITION>& patterns, const string& id)
{
	const auto found = ranges::find(patterns, id, &BOSS_PATTERN_DEFINITION::strPatternId);

	return found == patterns.end() ? nullptr : &*found;
}

static bool Is_PermittedPreviewPattern(
	const unordered_set<string>& inventory,
	const string& entranceId,
	const unordered_set<string>& followupTargets,
	const vector<BOSS_PATTERN_DEFINITION>& patterns,
	const string& id)
{
	return inventory.contains(id) && id != entranceId && !followupTargets.contains(id) &&
		   Find_PreviewPattern(patterns, id);
}

static bool Compare_PreviewWindowHealth(
	const LostArk::Shared::VALTAN_BATTLE_PREVIEW_WINDOW_WIRE* left,
	const LostArk::Shared::VALTAN_BATTLE_PREVIEW_WINDOW_WIRE* right)
{
	return left->iMaximumHealthBarInclusive > right->iMaximumHealthBarInclusive;
}

static auto Find_RotationWindow(const vector<BOSS_PATTERN_ROTATION_DEFINITION>& rows, string_view id)
{
	for (auto it = rows.begin(); it != rows.end(); ++it)
	{
		// 판단 1. 회전 순번은 편집으로 바뀔 수 있다. 창의 stable ID가 일치하는 행을 찾아 미리보기에서 지정한 회전과 연결한다.
		if (it->Window.strWindowId == id)
		{
			return it;
		}
	}

	return rows.end();
}

static bool Has_CompatiblePreviewPhase(
	const vector<LostArk::Shared::VALTAN_BATTLE_PREVIEW_WINDOW_WIRE>& rows,
	const BOSS_PATTERN_DEFINITION& pattern,
	const LostArk::Shared::VALTAN_BATTLE_PREVIEW_MECHANIC_WIRE& mechanic)
{
	for (const auto& window : rows)
	{
		// 판단 1. 단계·HP 구간이 함께 맞는 패턴이 하나라도 있어야 실제 해당 창에서 선택할 수 있다. 이름만 등록된 패턴으로 빈 회전 창을 허용하지 않는다.
		if (pattern.iMinimumPhase <= window.iGameplayPhase && window.iGameplayPhase <= pattern.iMaximumPhase &&
			window.iMinimumHealthBarExclusive <= mechanic.iHealthBar &&
			mechanic.iHealthBar <= window.iMaximumHealthBarInclusive)
		{
			return true;
		}
	}

	return false;
}

static bool Compare_NumericEntries(
	const LostArk::Shared::BALANCE_NUMERIC_ENTRY& a, const LostArk::Shared::BALANCE_NUMERIC_ENTRY& b)
{
	return Numeric_Key(a.eDomain, a.strId, a.strField) < Numeric_Key(b.eDomain, b.strId, b.strField);
}

// 한 번의 bootstrap 로드가 소유하는 중복·참조 검증 기록이다. Catalog의 영속 상태가 아니다.
// 원래 owner set의 선언 순서와 로드 종료까지의 수명을 유지하며 단계 함수는 참조만 빌린다.
// 주요 사용처 · CGameplayCatalog::Load_BootstrapBytes, CGameplayCatalog::Parse_BootstrapRows
struct CGameplayCatalog::BOOTSTRAP_ROW_CONTEXT final
{
	unordered_set<LostArk::Shared::SKILL_ID> skillCombatTraitOwners;
	/* 실제로 재조정한 skill만 갖는 선택적 행이므로 모든 skill의 포함을 요구하지 않는다. */
	unordered_set<LostArk::Shared::SKILL_ID> skillRootMotionScaleOwners;
	unordered_set<LostArk::Shared::SKILL_ID> skillTargetOwners;
	unordered_set<LostArk::Shared::SKILL_ID> emberSkillOwners;
	unordered_set<string> patternPolicyOwners;
	unordered_set<string> patternSourceOwners;
	unordered_set<string> patternFinaleIntervalOwners;
	unordered_set<string> patternVerticalOffsetOwners;
	unordered_set<string> patternStageVerticalOffsetOwners;
	unordered_set<string> patternStagePartDamageOwners;
	unordered_set<string> patternStageCounterProxyOwners;
	unordered_set<string> patternStageBossResponseOwners;
};

// 호출 · CGameRoom::Activate_ValtanGhostPhaseLoop(GameRoom_ValtanGhost.cpp), CValtanBrain::Update(ValtanBrain.cpp)
const BOSS_PATTERN_ROTATION_DEFINITION* BOSS_BATTLE_PREVIEW_DEFINITION::Find_Rotation(
	const uint32_t phase, const uint32_t healthBar) const noexcept
{
	for (const auto& rotation : Rotations)
	{
		// 판단 1. 같은 전투 단계에서도 HP 상단은 포함하고 하단은 다음 구간에 넘긴다. 경계 체력에서 두 회전이 동시에 선택되지 않게 한다.
		if (rotation.Window.iGameplayPhase == phase && healthBar <= rotation.iFromHealthBar &&
			healthBar > rotation.iToHealthBar)
		{
			return &rotation;
		}
	}

	return nullptr;
}

// GameRoom 초기화와 게시 데이터 재로드에서 사용하는 Catalog 로드 진입점이다.
// 모든 검증은 임시 Catalog에서 수행하고, 성공한 경우에만 현재 데이터를 교체한다.
// 실패하면 기존 게임 데이터는 유지하며 m_strStatus에 실패 사유를 남긴다.
// 주요 호출 · CGameplayCatalog::Load_PublishedKoukuProduct, CGameplayCatalogGenerations::Load(GameRoom_CatalogGenerations.cpp)
bool CGameplayCatalog::Load()
{
	// 데이터 경로를 먼저 확정한다.
	// 경로를 찾지 못하면 현재 Catalog를 건드리지 않고 로드를 중단한다.
	const filesystem::path dataRoot = Resolve_DataRoot();

	if (dataRoot.empty())
	{
		m_strStatus = "Gameplay data root could not be resolved";
		return false;
	}

	// 게시된 게임 데이터는 임시 Catalog에 읽는다.
	// 이후 게시 확인서 검증이 실패해도 현재 사용 중인 정의가 바뀌지 않도록 한다.
	CGameplayCatalog staged;

	if (!staged.Load_BootstrapPath(dataRoot / L"Gameplay" / L"Gameplay.bootstrap", nullptr, nullptr))
	{
		m_strStatus = staged.Get_Status();
		return false;
	}

	// 수치 밸런스 게시 확인서는 선택 입력이다.
	// 파일이 없으면 bootstrap 로드 결과를 사용하지만,
	// 존재 여부를 확인하는 과정 자체가 실패했다면 로드를 중단한다.
	const auto receiptPath = dataRoot / L"Gameplay" / L"NumericBalance.active.json";

	error_code error;
	const bool hasReceipt = filesystem::exists(receiptPath, error);

	if (error)
	{
		m_strStatus = "Numeric balance receipt cannot be inspected";
		return false;
	}

	if (hasReceipt)
	{
		// 확인서는 게시된 데이터의 식별 정보를 담는다.
		// Gameplay.bootstrap을 대신하는 게임 데이터로 읽지 않으며,
		// 파싱 전에 크기가 1~2048바이트인지 확인한다.
		ifstream stream(receiptPath, ios::binary | ios::ate);

		if (!stream || stream.tellg() <= 0 || stream.tellg() > 2048)
		{
			m_strStatus = "Numeric balance receipt size is invalid";
			return false;
		}

		stream.seekg(0);

		// 문자열 키와 문자열 값으로 이루어진 필드를 읽는다.
		// 중복 키와 다섯 개를 초과하는 필드는 읽는 단계에서 거부한다.
		map<string, string> fields;
		char token = 0;
		bool valid = bool(stream >> token) && token == '{';

		while (valid)
		{
			string key;
			string value;

			// 키 뒤에 ':'가 있어야 해당 필드의 값을 읽을 수 있다.
			stream >> ws;

			if (stream.peek() != '"' || !(stream >> quoted(key) >> token) || token != ':')
			{
				valid = false;
				break;
			}

			stream >> ws;

			if (stream.peek() != '"' || !(stream >> quoted(value)) || !fields.emplace(key, value).second ||
				fields.size() > 5u)
			{
				valid = false;
				break;
			}

			// 판단 1. '}'이면 객체 읽기를 마치고, ','이면 다음 필드를 읽는다.
			if (!(stream >> token))
			{
				valid = false;
				break;
			}

			if (token == '}')
			{
				break;
			}

			if (token != ',')
			{
				valid = false;
				break;
			}
		}

		stream >> ws;

		const char* receiptMismatchStatus = "Numeric balance receipt does not match the validated published bootstrap";

		// 확인서 전체를 읽었는지와 지원하는 schema인지 확인한다.
		// 형식 검증이 끝나기 전에는 필드 값을 revision으로 해석하지 않는다.
		if (!valid || stream.peek() != char_traits<char>::eof() || fields.size() != 5u ||
			fields["schema"] != "lostark.numeric-balance-active")
		{
			m_strStatus = receiptMismatchStatus;
			return false;
		}

		// parent는 검증 성공 후 Catalog가 사용할 기준 revision이다.
		// expected 값들은 확인서에 기록된 게시 데이터의 기대 해시다.
		LostArk::Shared::GameplayDataRevision parent;

		LostArk::Shared::GameplayDataRevision expectedBootstrap;
		LostArk::Shared::GameplayDataRevision expectedNumeric;
		LostArk::Shared::GameplayDataRevision expectedNonNumeric;

		if (!LostArk::Shared::Try_Parse_GameplayDataRevision(fields["parentGameplayRevision"], parent) ||
			!LostArk::Shared::Try_Parse_GameplayDataRevision(fields["bootstrapContentSha256"], expectedBootstrap) ||
			!LostArk::Shared::Try_Parse_GameplayDataRevision(fields["numericRevision"], expectedNumeric) ||
			!LostArk::Shared::Try_Parse_GameplayDataRevision(fields["nonNumericRowsSha256"], expectedNonNumeric))
		{
			m_strStatus = receiptMismatchStatus;
			return false;
		}

		// 방금 로드한 bootstrap이 확인서에서 지정한 파일인지 먼저 확인한다.
		if (staged.Get_ActiveRevision() != expectedBootstrap)
		{
			m_strStatus = receiptMismatchStatus;
			return false;
		}

		// 임시 Catalog에서 실제 해시를 계산한다.
		// 전체 bootstrap, 수치 항목, 비수치 구조를 각각 대조하여
		// 서로 다른 게시 결과가 섞인 상태를 거부한다.
		LostArk::Shared::GameplayDataRevision actualBootstrap;
		LostArk::Shared::GameplayDataRevision actualNumeric;
		LostArk::Shared::GameplayDataRevision actualNonNumeric;

		vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY> entries;

		if (!staged.Build_NumericBalanceReceiptHashes(actualBootstrap, actualNonNumeric, m_strStatus) ||
			!staged.Build_NumericBalanceSnapshot(entries, actualNumeric, m_strStatus))
		{
			m_strStatus = receiptMismatchStatus;
			return false;
		}

		if (actualBootstrap != expectedBootstrap || actualNumeric != expectedNumeric ||
			actualNonNumeric != expectedNonNumeric)
		{
			m_strStatus = receiptMismatchStatus;
			return false;
		}

		// 게시 데이터의 일치가 확인된 뒤 기준 revision을 채택한다.
		staged.m_ActiveRevision = parent;
	}

	// 현재 Catalog를 교체하는 지점은 여기 한 곳이다.
	// 앞선 어느 단계에서 실패하더라도 기존 게임 데이터는 유지된다.
	*this = move(staged);

	return true;
}

// 호출 · CServerBalanceNumericStore::PersistPrepared(ServerBalanceNumericStore.cpp), ServerGameplayFile::Admit_ValtanCandidateGeneration(ServerGameplayFile.cpp)
bool CGameplayCatalog::Load_FromBootstrap(
	const filesystem::path& bootstrapPath,
	const LostArk::Shared::GameplayDataRevision& expectedBootstrapRevision,
	const LostArk::Shared::GameplayDataRevision& parentRevision)
{
	if (!expectedBootstrapRevision.Is_Valid() || !parentRevision.Is_Valid() || bootstrapPath.empty() ||
		!bootstrapPath.is_absolute())
	{
		m_strStatus = "Staged gameplay bootstrap admission input is invalid";
		return false;
	}

	error_code error;
	const filesystem::path normalized = bootstrapPath.lexically_normal();

	// 판단 1. 준비 거래가 지정한 파일은 정규화한 절대 경로와 원래 경로가 일치해야 한다. 동일 파일을 가리키는 다른 표기를 후보 신원으로 받아들이지 않는다.
	if (normalized != bootstrapPath)
	{
		m_strStatus = "Staged gameplay bootstrap path is not canonical";
		return false;
	}

	const filesystem::file_status linkStatus = filesystem::symlink_status(normalized, error);

	if (error || !filesystem::is_regular_file(linkStatus) || normalized.filename() != L"Gameplay.bootstrap")
	{
		m_strStatus = "Staged gameplay bootstrap is not a regular canonical artifact";
		return false;
	}

	const filesystem::path canonical = filesystem::canonical(normalized, error);

	if (error || canonical != normalized)
	{
		m_strStatus = "Staged gameplay bootstrap path is not canonical";
		return false;
	}

	return Load_BootstrapPath(canonical, &expectedBootstrapRevision, &parentRevision);
}

// 호출 · CGameRoom::Evaluate_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp), CGameRoom::Begin_KoukuRaidPreparation(GameRoom_KoukuRaidFlow.cpp)
bool CGameplayCatalog::Load_PublishedKoukuProduct(const CGameplayCatalog& activeGameplay)
{
	const auto dataRoot = Resolve_DataRoot();
	const auto repositoryRoot = dataRoot.parent_path().parent_path().parent_path();
	const auto ownerScript = repositoryRoot / L"Tools" / L"Build" / L"Invoke-BuildDomainOwner.ps1";
	error_code error;

	// CGameplayCatalog::Load_PublishedKoukuProduct에서 catalog를 읽는 동안 연 파일 핸들을 이 블록에 보관한다. 도중에 반환하더라도 소멸자가 핸들을 닫는다.
	struct PUBLISH_READ_LOCK final
	{
		HANDLE handle = INVALID_HANDLE_VALUE;

		// 게시 데이터를 읽는 범위가 끝나면 CloseHandle로 유효한 읽기 핸들을 닫는다. 중간 반환에도 적용한다.
		~PUBLISH_READ_LOCK()
		{
			if (handle != INVALID_HANDLE_VALUE)
			{
				CloseHandle(handle);
			}
		}
	} publishLock;

	// 판단 1. 저장소에 게시 소유 스크립트가 있는 실행에서만 해당 게시 잠금을 사용한다. 배포 환경의 데이터와 저작 중인 게시 영역을 구분한다.
	if (filesystem::is_regular_file(ownerScript, error))
	{
		const auto lockPath =
			repositoryRoot / L"out" / L"BuildPipeline" / L"receipts" / L"locks" / L"runtime-owner.lock";

		// 첫 게시 이전이나 빌드 캐시를 정리한 뒤에도 읽기 잠금을 같은 정본 경로에 만든다.
		// 쓰는 쪽이 잠금을 잡았을 때는 아래 CreateFileW의 공유 검사가 계속 읽기를 거부한다.
		filesystem::create_directories(lockPath.parent_path(), error);

		if (error)
		{
			m_strStatus = "KoukuSaydon publish lock directory is unavailable: " + error.message();
			return false;
		}

		publishLock.handle = CreateFileW(
			lockPath.c_str(),
			GENERIC_READ,
			FILE_SHARE_READ,
			nullptr,
			OPEN_ALWAYS,
			FILE_ATTRIBUTE_NORMAL,
			nullptr);

		if (publishLock.handle == INVALID_HANDLE_VALUE)
		{
			m_strStatus =
				"KoukuSaydon publish is in progress or its transaction lock is unavailable; retry after Publish completes";
			return false;
		}
	}

	CGameplayCatalog published;

	if (!published.Load())
	{
		m_strStatus = published.Get_Status();
		return false;
	}

	if (activeGameplay.m_NonKoukuBootstrapRows.empty() || published.m_KoukuBootstrapRows.empty())
	{
		m_strStatus = "KoukuSaydon reload requires an admitted active baseline and published encounter";
		return false;
	}

	// 현재 process의 balance 행을 보존하고 게시 encounter 행만 결합해 참조를 다시 검증한다.
	const string rows = activeGameplay.m_NonKoukuBootstrapRows + published.m_KoukuBootstrapRows;
	const string joined = "LOSTARK_GAMEPLAY_BOOTSTRAP\t" + to_string(GAMEPLAY_BOOTSTRAP_VERSION) + "\t" +
						  to_string(count(rows.begin(), rows.end(), '\n')) + "\n" + rows;

	return Load_BootstrapBytes(joined, nullptr, nullptr);
}

// 호출 · CGameRoom::Evaluate_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp)
bool CGameplayCatalog::Load_DraftKoukuProduct(
	const CGameplayCatalog& activeGameplay,
	const string& rows,
	const LostArk::Shared::GameplayDataRevision& expectedRowsRevision)
{
	LostArk::Shared::GameplayDataRevision actualRevision;

	if (rows.empty() || rows.size() > LostArk::Shared::MAX_KOUKUSAYDON_DRAFT_BYTES || rows.back() != '\n' ||
		rows.find('\0') != string::npos || !expectedRowsRevision.Is_Valid() ||
		!Calculate_GameplayDataRevision(rows, actualRevision) || actualRevision != expectedRowsRevision ||
		activeGameplay.m_NonKoukuBootstrapRows.empty())
	{
		m_strStatus = "Kouku draft size, checksum, rows or active baseline is invalid";
		return false;
	}

	// Client draft는 해당 encounter domain만 교체한다. 유효한 형식이어도 player·balance·다른 encounter 행은 거부한다.
	istringstream input(rows);
	string line;

	while (getline(input, line))
	{
		StripCarriageReturn(line);

		const auto fields = SplitTabs(line);

		if (fields.size() < 2u)
		{
			m_strStatus = "Kouku draft contains an empty or malformed row";
			return false;
		}

		const auto kind = fields[0];
		const bool encounterRow = fields[1] == "ENCOUNTER_KOUKUSAYDON_G1" &&
								  (kind.starts_with("PATTERN") || kind == "KOUKUMADNESS" ||
								   kind == "KOUKUSAYDONPRODUCTREVISION" || kind == "ENCOUNTERINTRO");
		const bool joinedRow = kind == "PATTERNTARGET" || kind == "PATTERNBUNDLE" || kind == "PATTERNBUNDLEMEMBER" ||
							   kind == "RAIDGATE" || kind == "RAIDFLOWSTEP" || kind == "RAIDFLOWGROUP" ||
							   kind == "RAIDARRIVAL" || kind == "RAIDBINGOSPECIAL";

		if (!encounterRow && !joinedRow)
		{
			m_strStatus = "Kouku draft contains a row outside its encounter";
			return false;
		}
	}

	const string joinedRows = activeGameplay.m_NonKoukuBootstrapRows + rows;
	const string bootstrap = "LOSTARK_GAMEPLAY_BOOTSTRAP\t" + to_string(GAMEPLAY_BOOTSTRAP_VERSION) + "\t" +
							 to_string(count(joinedRows.begin(), joinedRows.end(), '\n')) + "\n" + joinedRows;
	CGameplayCatalog staged;

	if (!staged.Load_BootstrapBytes(bootstrap, nullptr, &activeGameplay.m_ActiveRevision))
	{
		m_strStatus = staged.Get_Status();
		return false;
	}

	if (!staged.Has_SameNonKoukuGameplay(activeGameplay))
	{
		m_strStatus = "Kouku draft cannot replace player/boss balance or another encounter";
		return false;
	}

	// 판단 1. Sequence draft의 maximum·hold만 가져오고 현재 승인된 Balance Test 튜닝을 유지한다.
	for (auto& [id, policy] : staged.m_KoukuMadnessPolicies)
	{
		if (const auto active = activeGameplay.m_KoukuMadnessPolicies.find(id);
			active != activeGameplay.m_KoukuMadnessPolicies.end())
		{
			const auto maximum = policy.iMaximum, hold = policy.iClownHoldMs;
			policy = active->second;
			policy.iMaximum = maximum;
			policy.iClownHoldMs = hold;
		}
	}

	*this = move(staged);
	m_strStatus = "Kouku memory draft admitted for one test";

	return true;
}

// 주요 호출 · CGameplayCatalog::Build_NumericBalanceReceiptHashes, CServerBalanceNumericStore::PersistPrepared(ServerBalanceNumericStore.cpp)
string CGameplayCatalog::Export_BootstrapBytes() const
{
	const string rows = m_NonKoukuBootstrapRows + m_KoukuBootstrapRows;

	return "LOSTARK_GAMEPLAY_BOOTSTRAP\t" + to_string(GAMEPLAY_BOOTSTRAP_VERSION) + "\t" +
		   to_string(count(rows.begin(), rows.end(), '\n')) + "\n" + rows;
}

// 주요 호출 · CGameplayCatalog::Load_DraftKoukuProduct, CGameRoom::Advance_Gate(GameRoom_GateProgress.cpp)
bool CGameplayCatalog::Has_SameNonKoukuGameplay(const CGameplayCatalog& other) const noexcept
{
	return m_NonKoukuGameplayRevision.Is_Valid() && m_NonKoukuGameplayRevision == other.m_NonKoukuGameplayRevision;
}

// 주요 호출 · CGameplayCatalog::Load, CGameplayCatalog::Load_NumericBalanceValues
bool CGameplayCatalog::Build_NumericBalanceSnapshot(
	vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>& entries,
	LostArk::Shared::GameplayDataRevision& numericRevision,
	string& status) const
{
	vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY> staged;
	istringstream input(m_NonKoukuBootstrapRows + m_KoukuBootstrapRows);
	string line;

	while (getline(input, line))
	{
		StripCarriageReturn(line);

		const auto fields = SplitTabs(line);

		// 판단 1. 행마다 편집 가능한 숫자 열만 순회해 형식과 유한성을 확인한다. 스킬 ID나 연출 참조를 밸런스 조정 수치로 취급하지 않는다.
		for (const auto& column : Numeric_Columns(fields))
		{
			double value = 0.;

			if (!ParseNumber(fields[column.column], value) || !isfinite(value) || column.id.size() > 128u)
			{
				status = "Published numeric field cannot be represented";
				return false;
			}

			staged.push_back({column.domain, column.id, column.field, value, column.integral});
		}
	}

	sort(staged.begin(), staged.end(), Compare_NumericEntries);
	string canonical;

	for (size_t i = 0; i < staged.size(); ++i)
	{
		const auto& entry = staged[i];

		if (i && Numeric_Key(entry.eDomain, entry.strId, entry.strField) ==
					 Numeric_Key(staged[i - 1].eDomain, staged[i - 1].strId, staged[i - 1].strField))
		{
			status = "Published numeric field identity is duplicated";
			return false;
		}

		canonical += to_string(static_cast<unsigned>(entry.eDomain)) + "\t" + entry.strId + "\t" + entry.strField +
					 "\t" + Numeric_Text(entry.fValue) + "\t" + (entry.isIntegral ? "1\n" : "0\n");
	}

	if (staged.empty() || !Calculate_GameplayDataRevision(canonical, numericRevision))
	{
		status = "Numeric revision could not be calculated";
		return false;
	}

	entries = move(staged);
	status.clear();

	return true;
}

// 호출 · CGameplayCatalog::Load_NumericBalanceValues, CServerBalanceNumericStore::PreparePatch(ServerBalanceNumericStore.cpp)
bool CGameplayCatalog::Load_NumericBalancePatch(
	const CGameplayCatalog& active,
	const vector<LostArk::Shared::BALANCE_NUMERIC_CHANGE>& changes,
	string& bootstrapBytes)
{
	using KEY = tuple<NUMERIC_DOMAIN, string, string>;
	map<KEY, const LostArk::Shared::BALANCE_NUMERIC_CHANGE*> pending;

	if (changes.empty() || changes.size() > 4096u)
	{
		m_strStatus = "Numeric patch is empty or exceeds the bounded catalogue field set";
		return false;
	}

	// 판단 1. 모든 변경의 이전 값과 새 값이 유효해야 한다. 같은 필드에 대한 중복 요청이나 잘못된 값을 확인하기 전에는 카탈로그에 반영하지 않는다.
	for (const auto& change : changes)
	{
		if (!isfinite(change.fBefore) || !isfinite(change.fValue) || change.fValue < 0. ||
			!pending.emplace(Numeric_Key(change.eDomain, change.strId, change.strField), &change).second)
		{
			m_strStatus = "Numeric patch contains a duplicate or invalid value";
			return false;
		}
	}

	istringstream input(active.m_NonKoukuBootstrapRows + active.m_KoukuBootstrapRows);
	string rows, line;

	while (getline(input, line))
	{
		StripCarriageReturn(line);

		const auto fields = SplitTabs(line);
		map<size_t, string> replacements;

		for (const auto& column : Numeric_Columns(fields))
		{
			const auto found = pending.find(Numeric_Key(column.domain, column.id, column.field));

			if (found == pending.end())
			{
				continue;
			}

			const auto& change = *found->second;
			double before = 0.;

			if (!ParseNumber(fields[column.column], before) || before != change.fBefore ||
				(column.domain == NUMERIC_DOMAIN::STAGGER && change.fValue <= 0.) ||
				(column.integral && (floor(change.fValue) != change.fValue ||
									 change.fValue > (column.domain == NUMERIC_DOMAIN::BOSS &&
															  (string_view(column.field) == "maximumHp" ||
															   string_view(column.field) == "damageReferenceHp")
														  ? static_cast<double>(LostArk::Shared::MAX_BOSS_HP)
														  : static_cast<double>((numeric_limits<uint32_t>::max)())))))
			{
				m_strStatus =
					"Numeric field changed since it was loaded, or requires a bounded whole number: " + change.strId +
					"." + change.strField;
				return false;
			}

			replacements.emplace(column.column, Numeric_Text(change.fValue));
			pending.erase(found);
		}

		if (replacements.empty())
		{
			rows += line;
		}
		else
		{
			for (size_t column = 0; column < fields.size(); ++column)
			{
				if (column)
				{
					rows += '\t';
				}

				const auto replacement = replacements.find(column);
				rows += replacement == replacements.end() ? string(fields[column]) : replacement->second;
			}
		}

		rows += '\n';
	}

	if (!pending.empty())
	{
		m_strStatus = "Numeric patch names an unknown or noneditable field";
		return false;
	}

	const string stagedBytes = "LOSTARK_GAMEPLAY_BOOTSTRAP\t" + to_string(GAMEPLAY_BOOTSTRAP_VERSION) + "\t" +
							   to_string(count(rows.begin(), rows.end(), '\n')) + "\n" + rows;
	CGameplayCatalog staged;

	if (!staged.Load_BootstrapBytes(stagedBytes, nullptr, &active.m_ActiveRevision))
	{
		m_strStatus = staged.Get_Status();
		return false;
	}

	if (staged.m_ValtanPresentationGenerationId != active.m_ValtanPresentationGenerationId)
	{
		m_strStatus = "Numeric patch changed presentation identity";
		return false;
	}

	*this = move(staged);
	bootstrapBytes = stagedBytes;
	m_strStatus = "Validated numeric balance against the existing gameplay catalogue";

	return true;
}

// 호출 · CGameRoom::Stage_NumericBalance(GameRoom.cpp), CGameplayCatalogGenerations::Stage_NumericBalance(GameRoom_CatalogGenerations.cpp)
bool CGameplayCatalog::Load_NumericBalanceValues(const CGameplayCatalog& choreography, const CGameplayCatalog& numeric)
{
	vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY> oldEntries, newEntries;
	LostArk::Shared::GameplayDataRevision ignored;

	if (!choreography.Build_NumericBalanceSnapshot(oldEntries, ignored, m_strStatus) ||
		!numeric.Build_NumericBalanceSnapshot(newEntries, ignored, m_strStatus))
	{
		return false;
	}

	map<tuple<NUMERIC_DOMAIN, string, string>, double> values;

	// 판단 1. 새 카탈로그의 값을 도메인·ID·필드로 색인해 연출 카탈로그의 대응 수치에만 덮어쓸 수 있게 한다. 행 순번끼리 짝짓지 않는다.
	for (const auto& entry : newEntries)
	{
		values.emplace(Numeric_Key(entry.eDomain, entry.strId, entry.strField), entry.fValue);
	}

	vector<LostArk::Shared::BALANCE_NUMERIC_CHANGE> changes;

	for (const auto& entry : oldEntries)
	{
		const auto value = values.find(Numeric_Key(entry.eDomain, entry.strId, entry.strField));

		if (value != values.end() && value->second != entry.fValue)
		{
			changes.push_back({entry.eDomain, entry.strId, entry.strField, entry.fValue, value->second});
		}
	}

	if (changes.empty())
	{
		*this = choreography;
		return true;
	}

	string ignoredBytes;

	return Load_NumericBalancePatch(choreography, changes, ignoredBytes);
}

// 호출 · CGameplayCatalog::Load, CServerBalanceNumericStore::PreparePatch(ServerBalanceNumericStore.cpp)
bool CGameplayCatalog::Build_NumericBalanceReceiptHashes(
	LostArk::Shared::GameplayDataRevision& bootstrapHash,
	LostArk::Shared::GameplayDataRevision& nonNumericRowsHash,
	string& status) const
{
	const auto bootstrap = Export_BootstrapBytes();
	istringstream input(bootstrap);
	string line, masked;

	while (getline(input, line))
	{
		StripCarriageReturn(line);

		const auto fields = SplitTabs(line);
		unordered_set<size_t> numeric;

		for (const auto& column : Numeric_Columns(fields))
		{
			numeric.insert(column.column);
		}

		// 판단 1. coefficient·addend 수식 때문에 UI에서 숨겨져도 rate는 수치로 유지한다.
		if (!fields.empty() && fields[0] == "DAMAGE")
		{
			numeric.insert(2u);
		}

		for (size_t i = 0; i < fields.size(); ++i)
		{
			if (i)
			{
				masked += '\t';
			}

			masked += numeric.contains(i) ? "#numeric" : string(fields[i]);
		}

		masked += '\n';
	}

	if (!Calculate_GameplayDataRevision(bootstrap, bootstrapHash) ||
		!Calculate_GameplayDataRevision(masked, nonNumericRowsHash))
	{
		status = "Numeric receipt hashes could not be calculated";
		return false;
	}

	status.clear();

	return true;
}

// 주요 호출 · CGameplayCatalog::Validate_BootstrapSkills, CCombatObjectRuntime::Refresh_NumericBalance(CombatObjectRuntime.cpp)
const PLAYER_RUNTIME_PROFILE* CGameplayCatalog::Find_Player(const CHARACTER_CLASS_ID characterClass) const
{
	const auto iter = m_Players.find(characterClass);

	return m_Players.end() == iter ? nullptr : &iter->second;
}

// 주요 호출 · CColosseumThreatAssessment::Observe(ColosseumThreatAssessment.cpp), CCombatObjectRuntime::Refresh_NumericBalance(CombatObjectRuntime.cpp)
const PLAYER_SKILL_DEFINITION* CGameplayCatalog::Find_Skill(const LostArk::Shared::SKILL_ID skillId) const
{
	const auto iter = m_Skills.find(skillId);

	return m_Skills.end() == iter ? nullptr : &iter->second;
}

// 주요 호출 · CGameplayCatalog::Validate_BootstrapSkills, CGameRoom::Broadcast_WorldSnapshot(GameRoom_Replication.cpp)
const GUARDIAN_EMBER_PROFILE* CGameplayCatalog::Find_EmberProfile(const CHARACTER_CLASS_ID characterClass) const
{
	const auto iter = m_EmberProfiles.find(characterClass);

	return m_EmberProfiles.end() == iter ? nullptr : &iter->second;
}

// 주요 호출 · CGameRoom::Update_Colosseum(GameRoom_Colosseum.cpp), CGameRoom::Apply_SkillBuffs(GameRoom_PlayerCommands.cpp)
const vector<CGameplayCatalog::SKILL_BUFF_DEFINITION>* CGameplayCatalog::Find_SkillBuffs(const uint32_t skillId) const
{
	const auto iter = m_SkillBuffsBySkillId.find(skillId);

	return m_SkillBuffsBySkillId.end() == iter ? nullptr : &iter->second;
}

// 주요 호출 · CServerBuffRuntime::Damage_DealtPercent(ServerCombatHitRuntime.cpp), CServerBuffRuntime::Damage_TakenPercent(ServerCombatHitRuntime.cpp)
const CGameplayCatalog::SKILL_BUFF_DEFINITION* CGameplayCatalog::Find_SkillBuff(const uint32_t buffId) const
{
	const auto iter = m_SkillBuffById.find(buffId);

	return m_SkillBuffById.end() == iter ? nullptr : &iter->second;
}

// 주요 호출 · CGameplayCatalog::Parse_BootstrapRows, CGameplayCatalog::Validate_BootstrapBossPatterns
uint32_t CGameplayCatalog::Find_DamageRatePercent(const string& damageProfileId) const
{
	const auto iter = m_DamageRatePercentByProfileId.find(damageProfileId);

	return m_DamageRatePercentByProfileId.end() == iter ? 0u : iter->second;
}

// 주요 호출 · CGameplayCatalog::Validate_BootstrapSkills, CCombatObjectRuntime::Refresh_NumericBalance(CombatObjectRuntime.cpp)
const CGameplayCatalog::DAMAGE_PROFILE* CGameplayCatalog::Find_DamageProfile(const string& damageProfileId) const
{
	const auto iter = m_DamageProfileById.find(damageProfileId);

	return m_DamageProfileById.end() == iter ? nullptr : &iter->second;
}

// 주요 호출 · CCombatObjectRuntime::Refresh_NumericBalance(CombatObjectRuntime.cpp), CGameRoom::Commit_NumericBalance(GameRoom.cpp)
uint32_t CGameplayCatalog::Resolve_Damage(const uint32_t attackPower, const DAMAGE_PROFILE& profile)
{
	// 판단 1. 공격 계수와 추가 피해를 쓰지 않는 기존 프로필은 퍼센트 배율 계산을 유지한다. 두 방식의 보정을 한꺼번에 적용하지 않는다.
	if (0u == profile.iAttackCoefficientBp && 0u == profile.iDamageAddend)
	{
		return Resolve_Damage(attackPower, profile.iRatePercent);
	}

	const uint64_t scaled =
		static_cast<uint64_t>(attackPower) * static_cast<uint64_t>(profile.iAttackCoefficientBp) / 10000ull +
		static_cast<uint64_t>(profile.iDamageAddend);

	return scaled < 1ull ? 1u : static_cast<uint32_t>((min<uint64_t>)(scaled, (numeric_limits<uint32_t>::max)()));
}

// 주요 호출 · CGameplayCatalog::Resolve_Damage, CCombatObjectRuntime::Refresh_NumericBalance(CombatObjectRuntime.cpp)
uint32_t CGameplayCatalog::Resolve_Damage(const uint32_t attackPower, const uint32_t damageRatePercent)
{
	// 판단 1. 공격력이나 배율이 0이면 피해를 의도적으로 주지 않는 경우다. 양수 결과를 보정하는 최소 피해 계산 앞에서 0을 확정한다.
	if (0u == attackPower || 0u == damageRatePercent)
	{
		return 0u;
	}

	const uint64_t scaled = (static_cast<uint64_t>(attackPower) * static_cast<uint64_t>(damageRatePercent)) / 100ull;

	return scaled < 1ull ? 1u : static_cast<uint32_t>((min<uint64_t>)(scaled, (numeric_limits<uint32_t>::max)()));
}

// U64 보스 피해의 곱도 정확히 나누며, 양수 피해의 최소1HP 정책은 기존 overload와 같다.
// U64 원본 피해량과 방어력을 받아 방어 적용 후의 피해량을 반환한다. U32 호출은 같은 연산의 해당 오버로드를 사용한다.
uint64_t CGameplayCatalog::Apply_Defense(const uint64_t rawDamage, const uint32_t defense)
{
	// 판단 1. 원래 피해가 0이면 방어 계산 뒤에도 0이어야 한다. 타격 반응만 있는 명령에 최소 피해가 새로 생기지 않게 한다.
	if (!rawDamage)
	{
		return 0u;
	}

	const auto mitigated = LostArk::Shared::Scale_HealthValue(rawDamage, 100u, 100ull + defense);

	return mitigated ? mitigated : 1u;
}

// 호출 · CGameRoom::Prepare_GrabbedPlayerImpact(GameRoom_BossStageActions.cpp), ApplyColosseumPlayerHitDamage(PlayerSkillSystem.cpp)
uint32_t CGameplayCatalog::Apply_Defense(const uint32_t rawDamage, const uint32_t defense)
{
	if (0u == rawDamage)
	{
		return 0u;
	}

	const uint64_t mitigated = (static_cast<uint64_t>(rawDamage) * 100ull) / (100ull + static_cast<uint64_t>(defense));

	// 판단 1. 양의 원피해가 방어력 때문에 1보다 작게 잘리면 최소 1을 유지한다. 처음부터 피해가 없었던 경우는 앞에서 이미 제외했다.
	return mitigated < 1ull ? 1u : static_cast<uint32_t>((min<uint64_t>)(mitigated, (numeric_limits<uint32_t>::max)()));
}

// 주요 호출 · CGameplayCatalog::Build_ValtanBattlePreview, CCombatObjectRuntime::Refresh_NumericBalance(CombatObjectRuntime.cpp)
const BOSS_RUNTIME_PROFILE* CGameplayCatalog::Find_Boss(const string& archetypeId) const
{
	const auto iter = m_Bosses.find(archetypeId);

	return m_Bosses.end() == iter ? nullptr : &iter->second;
}

// 호출 · CGameplayCatalogGenerations::Find_BossParts(GameRoom_CatalogGenerations.cpp), CGameRoom::Build_WorldEntity(GameRoom_WorldEntities.cpp)
const vector<BOSS_PART_DEFINITION>* CGameplayCatalog::Find_BossParts(const string& archetypeId) const
{
	const auto iter = m_BossParts.find(archetypeId);

	return m_BossParts.end() == iter ? nullptr : &iter->second;
}

// 주요 호출 · CGameplayCatalog::Build_KoukuRaidFlowPreview, CGameplayCatalog::Build_ValtanBattlePreview
const vector<BOSS_PATTERN_DEFINITION>* CGameplayCatalog::Find_BossPatterns(const string& encounterId) const
{
	const auto iter = m_BossPatterns.find(encounterId);

	return m_BossPatterns.end() == iter ? nullptr : &iter->second;
}

// 호출 · CGameRoom::Stage_BossPatternStageActions(GameRoom_BossStageActions.cpp), CGameplayCatalogGenerations::Find_BossCombatObject(GameRoom_CatalogGenerations.cpp)
const BOSS_COMBAT_OBJECT_DEFINITION* CGameplayCatalog::Find_BossCombatObject(
	const string& combatObjectArchetypeId) const
{
	const auto iter = m_BossCombatObjects.find(combatObjectArchetypeId);

	return m_BossCombatObjects.end() == iter ? nullptr : &iter->second;
}

// 주요 호출 · CGameplayCatalogGenerations::Find_BossPatternRotation(GameRoom_CatalogGenerations.cpp), CGameRoom::Activate_ValtanGhostPhaseLoop(GameRoom_ValtanGhost.cpp)
const BOSS_PATTERN_ROTATION_DEFINITION* CGameplayCatalog::Find_BossPatternRotation(
	const string& encounterId, const uint32_t gameplayPhase, const uint32_t healthBar) const
{
	const auto iter = m_BossPatternRotations.find(encounterId);

	if (m_BossPatternRotations.end() == iter)
	{
		return nullptr;
	}

	// 판단 1. 회전 후보에 전투 단계 창이 정의됐으면 그 단계에 맞는 항목만 고른다. 같은 보스라도 다른 단계의 회전 풀을 쓰지 않게 한다.
	for (const BOSS_PATTERN_ROTATION_DEFINITION& rotation : iter->second)
	{
		/* 정의된 managed window는 phase를 맞춘다. window가 없는 이전 ORDERED 행에는 이 phase 필터를 적용하지 않는다. */
		if (rotation.Window.Is_Defined() && rotation.Window.iGameplayPhase != gameplayPhase)
		{
			continue;
		}

		/* 감소하는 체력 bar의 구간은 to < healthBar <= from이다. 다음 기믹의 bar에서는 현재 구간이 끝난다. */
		if (healthBar <= rotation.iFromHealthBar && healthBar > rotation.iToHealthBar)
		{
			return &rotation;
		}
	}

	return nullptr;
}

// 주요 호출 · CGameplayCatalog::Build_ValtanBattlePreview, CGameRoom::Evaluate_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp)
const BOSS_PATTERN_SEQUENCE_DEFINITION* CGameplayCatalog::Find_BossPatternSequence(const string& encounterId) const
{
	const auto iter = m_BossPatternSequences.find(encounterId);

	return m_BossPatternSequences.end() == iter ? nullptr : &iter->second;
}

// 주요 호출 · CGameplayCatalog::Build_KoukuRaidFlowPreview, CGameplayCatalog::Prepare_BootstrapDomainRevision
const BOSS_PATTERN_BUNDLE_DEFINITION* CGameplayCatalog::Find_BossPatternBundle(const string& bundleId) const
{
	const auto found = m_BossPatternBundles.find(bundleId);

	return found == m_BossPatternBundles.end() ? nullptr : &found->second;
}

// 주요 호출 · CGameplayCatalog::Validate_BootstrapSequences, CGameplayCatalogGenerations::Find_IntroPatternId(GameRoom_CatalogGenerations.cpp)
const string& CGameplayCatalog::Find_IntroPatternId(const string& encounterId) const
{
	static const string EMPTY;
	const auto iter = m_IntroPatternIdByEncounter.find(encounterId);

	return m_IntroPatternIdByEncounter.end() == iter ? EMPTY : iter->second;
}

// 주요 호출 · CGameplayCatalog::Find_ValtanTimelineRow, CGameplayCatalogGenerations::Find_ValtanTimeline(GameRoom_CatalogGenerations.cpp)
const VALTAN_TIMELINE_DEFINITION* CGameplayCatalog::Find_ValtanTimeline(const string& encounterId) const
{
	const auto iter = m_ValtanTimelines.find(encounterId);

	return m_ValtanTimelines.end() == iter ? nullptr : &iter->second;
}

// 호출 · CGameplayCatalogGenerations::Find_ValtanTimelineRow(GameRoom_CatalogGenerations.cpp)
const VALTAN_TIMELINE_ROW* CGameplayCatalog::Find_ValtanTimelineRow(
	const string& encounterId, const uint32_t commandId) const
{
	// 판단 1. 명령 번호 0은 타임라인 행을 지정하지 않는다. 미리보기에서 빈 선택을 특정 행의 실행으로 연결하지 않는다.
	if (0u == commandId)
	{
		return nullptr;
	}

	const VALTAN_TIMELINE_DEFINITION* timeline = Find_ValtanTimeline(encounterId);

	if (nullptr == timeline)
	{
		return nullptr;
	}

	const auto row = ranges::find(timeline->Rows, commandId, &VALTAN_TIMELINE_ROW::iCommandId);

	return timeline->Rows.end() == row ? nullptr : &*row;
}

// GameRoom의 Start admission이 호출한다. 게시 정의를 먼저 고정한 뒤 선택 메타데이터만 값 복사한다.
// 실체 stage/충돌/phase 전환 명령은 바꾸지 않으며 모든 검증을 통과해야 outPreview를 교체한다.
// 호출 · CGameRoom::Evaluate_ValtanPatternFlowStart(GameRoom_ValtanTest.cpp)
bool CGameplayCatalog::Build_ValtanBattlePreview(
	const LostArk::Shared::VALTAN_BATTLE_PREVIEW_WIRE& request,
	BOSS_BATTLE_PREVIEW_DEFINITION& outPreview,
	string& outReason) const
{
	outReason.clear();

	const auto* sequence = Find_BossPatternSequence("ENCOUNTER_VALTAN");
	const auto* patterns = Find_BossPatterns("ENCOUNTER_VALTAN");
	const auto rotations = m_BossPatternRotations.find("ENCOUNTER_VALTAN");
	const auto* boss = Find_Boss("BOSS_VALTAN");
	const auto* ghost = Find_Boss("BOSS_VALTAN_GHOST");

	if (!sequence || sequence->eMode != BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS || !patterns ||
		rotations == m_BossPatternRotations.end() || !boss || !ghost || request.Windows.empty() ||
		request.Windows.size() > MAX_VALTAN_BATTLE_PREVIEW_WINDOWS ||
		request.Windows.size() != rotations->second.size() || request.Mechanics.empty() ||
		request.Mechanics.size() > MAX_VALTAN_BATTLE_PREVIEW_MECHANICS)
	{
		return Reject_Preview(outReason, "Battle Preview requires the complete published health-rotation topology");
	}

	const unordered_set<string> inventory(sequence->PatternIds.begin(), sequence->PatternIds.end());
	unordered_set<string> followupTargets;

	for (const auto& pattern : *patterns)
	{
		for (const auto& stage : pattern.Stages)
		{
			for (const auto& branch : stage.Branches)
			{
				if (!branch.strNextPatternId.empty())
				{
					followupTargets.insert(branch.strNextPatternId);
				}
			}
		}
	}

	BOSS_BATTLE_PREVIEW_DEFINITION candidate;
	unordered_set<string> windows, sets, rotationIds, repeatIds;
	array<vector<const VALTAN_BATTLE_PREVIEW_WINDOW_WIRE*>, 4u> phases;

	for (const auto& window : request.Windows)
	{
		const auto saved = Find_RotationWindow(rotations->second, window.strWindowId);

		// 판단 1. 미리보기 창·선택 집합·회전 ID의 형식부터 확인한 뒤 지역 집합에 순서대로 넣어 중복을 거른다. 뒤 검사에서 실패해도 이미 넣은 값은 그 호출의 지역 집합에 남는다.
		//   게시된 순차 반복 회전을 찾고 선택 집합·회전·전투 단계가 일치해야 한다. 단계는 1~3이며 HP 구간은 보스 최대치 안에서 위 경계가 아래보다 높아야 한다.
		//   빈 패턴 목록이나 회전당 한도 초과도 거절한다. 이 창을 실행할 미리보기는 완성되지 않는다.
		if (!IsStableId(window.strWindowId) || !IsStableId(window.strSelectionSetId) ||
			!IsStableId(window.strCompatibilityRotationId) || !windows.insert(window.strWindowId).second ||
			!sets.insert(window.strSelectionSetId).second ||
			!rotationIds.insert(window.strCompatibilityRotationId).second || saved == rotations->second.end() ||
			saved->eSelectionMode != BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_LOOP ||
			saved->Window.strSelectionSetId != window.strSelectionSetId ||
			saved->strRotationId != window.strCompatibilityRotationId ||
			saved->Window.iGameplayPhase != window.iGameplayPhase || window.iGameplayPhase < 1u ||
			window.iGameplayPhase > 3u || window.iMaximumHealthBarInclusive > boss->iMaximumHealthBars ||
			window.iMaximumHealthBarInclusive <= window.iMinimumHealthBarExclusive || window.PatternIds.empty() ||
			window.PatternIds.size() > MAX_VALTAN_BATTLE_PREVIEW_STEPS_PER_WINDOW)
		{
			return Reject_Preview(
				outReason,
				"Battle Preview window identity, phase, bounds or repeat count is invalid");
		}

		for (const auto& id : window.PatternIds)
		{
			const auto* pattern = Find_PreviewPattern(*patterns, id);

			if (!Is_PermittedPreviewPattern(
					inventory,
					sequence->strEntranceCinematicPatternId,
					followupTargets,
					*patterns,
					id) ||
				window.iGameplayPhase < pattern->iMinimumPhase || window.iGameplayPhase > pattern->iMaximumPhase)
			{
				return Reject_Preview(
					outReason,
					"Battle Preview repeat Pattern is unavailable or incompatible with its phase");
			}

			repeatIds.insert(id);
		}

		phases[window.iGameplayPhase].push_back(&window);

		auto rotation = *saved;
		rotation.iFromHealthBar = rotation.Window.iFromHealthBar = window.iMaximumHealthBarInclusive;
		rotation.iToHealthBar = rotation.Window.iToHealthBar = window.iMinimumHealthBarExclusive;
		rotation.PatternIds = window.PatternIds;
		rotation.iExpectedStepCount = rotation.Window.iExpectedCandidateCount =
			static_cast<uint32_t>(window.PatternIds.size());
		candidate.Rotations.push_back(move(rotation));
	}

	for (size_t phase = 1u; phase < phases.size(); ++phase)
	{
		auto& rows = phases[phase];

		if (rows.empty())
		{
			return Reject_Preview(outReason, "Battle Preview must preserve all gameplay phases");
		}

		sort(rows.begin(), rows.end(), Compare_PreviewWindowHealth);

		for (size_t index = 1u; index < rows.size(); ++index)
		{
			if (rows[index - 1u]->iMinimumHealthBarExclusive != rows[index]->iMaximumHealthBarInclusive)
			{
				return Reject_Preview(outReason, "Battle Preview windows contain a gap or overlap");
			}
		}
	}

	const auto* arenaBreak = Find_PreviewPattern(*patterns, "VALTAN_ARENA_BREAK_109");
	const auto* struggling = Find_PreviewPattern(*patterns, "VALTAN_STRUGGLING");

	if (!arenaBreak || !struggling)
	{
		return Reject_Preview(outReason, "Battle Preview requires the published phase-transition pattern bodies");
	}

	unordered_set<string> mechanicIds, mechanicPatterns, triggers;
	uint32_t previousBar = (numeric_limits<uint32_t>::max)();
	uint32_t previousOrder = 0u;
	uint32_t arenaBreakHealthBar = 0u;
	bool hasStruggling = false;

	for (const auto& mechanic : request.Mechanics)
	{
		const auto* pattern = Find_PreviewPattern(*patterns, mechanic.strPatternId);

		// 판단 2. 기믹과 패턴이 허용된 ID인지 보고 각각 지역 집합에 등록해 중복을 검출한다. 일반 반복 슬롯과 같은 패턴도 허용하지 않는다.
		//   HP는 보스 범위 안의 양수이고 순서는 1~100000이어야 한다. 같은 HP·순서 쌍은 한 번만 등록한다.
		//   앞선 기믹보다 HP가 올라가거나 같은 HP에서 순서가 전진하지 않으면 거절한다. 앞에서 누적한 집합은 이 미리보기 준비 호출에만 속한다.
		if (!IsStableId(mechanic.strMechanicId) ||
			!Is_PermittedPreviewPattern(
				inventory,
				sequence->strEntranceCinematicPatternId,
				followupTargets,
				*patterns,
				mechanic.strPatternId) ||
			!mechanicIds.insert(mechanic.strMechanicId).second ||
			!mechanicPatterns.insert(mechanic.strPatternId).second || repeatIds.contains(mechanic.strPatternId) ||
			mechanic.iHealthBar == 0u || mechanic.iHealthBar > boss->iMaximumHealthBars ||
			mechanic.iTriggerOrder == 0u || mechanic.iTriggerOrder > 100000u ||
			!triggers.insert(to_string(mechanic.iHealthBar) + ":" + to_string(mechanic.iTriggerOrder)).second ||
			mechanic.iHealthBar > previousBar ||
			(mechanic.iHealthBar == previousBar && mechanic.iTriggerOrder <= previousOrder))
		{
			return Reject_Preview(outReason, "Battle Preview mechanic identity, role, HP or same-HP order is invalid");
		}

		previousBar = mechanic.iHealthBar;
		previousOrder = mechanic.iTriggerOrder;

		const bool phaseCompatible = Has_CompatiblePreviewPhase(request.Windows, *pattern, mechanic);

		if (!phaseCompatible)
		{
			return Reject_Preview(outReason, "Battle Preview mechanic has no compatible gameplay phase at its HP");
		}

		if (mechanic.strPatternId == arenaBreak->strPatternId)
		{
			arenaBreakHealthBar = mechanic.iHealthBar;
		}

		if (mechanic.strPatternId == struggling->strPatternId)
		{
			hasStruggling = mechanic.iHealthBar == struggling->iTriggerHealthBar;
		}
	}

	if (arenaBreakHealthBar == 0u || !hasStruggling)
	{
		return Reject_Preview(
			outReason,
			"Battle Preview must preserve both phase-transition mechanics and the final transition HP");
	}

	// 판단 3. phase 1의 끝, 필수 지형 전환 기믹, phase 2의 시작을 한 후보로 검증한다.
	// HP만 바꾼 요청은 거절하며 실제 phase 전환 stage와 유령 HP reset은 게시본을 유지한다.
	if (phases[3].size() != 1u || phases[1].front()->iMaximumHealthBarInclusive != boss->iMaximumHealthBars ||
		phases[1].back()->iMinimumHealthBarExclusive != arenaBreakHealthBar ||
		phases[2].front()->iMaximumHealthBarInclusive != arenaBreakHealthBar ||
		phases[2].back()->iMinimumHealthBarExclusive != struggling->iTriggerHealthBar ||
		phases[3].front()->iMaximumHealthBarInclusive != ghost->iMaximumHealthBars ||
		phases[3].front()->iMinimumHealthBarExclusive != 0u)
	{
		return Reject_Preview(
			outReason,
			"Battle Preview phase windows must meet at the requested arena transition HP and preserve final and ghost boundaries");
	}

	// 삭제된 자동 역할은 이번 실행에서만 비활성화한다. 원본과 follow-up 본문은 같은 revision의 값이다.
	candidate.Patterns = *patterns;

	for (auto& pattern : candidate.Patterns)
	{
		if (pattern.strPatternId == sequence->strEntranceCinematicPatternId)
		{
			continue;
		}

		pattern.eSelection = repeatIds.contains(pattern.strPatternId) ? BOSS_PATTERN_SELECTION::NORMAL
																	  : BOSS_PATTERN_SELECTION::TEST_ONLY;
		pattern.iTriggerHealthBar = pattern.iTriggerOrder = 0u;

		const auto mechanic = ranges::find(
			request.Mechanics,
			pattern.strPatternId,
			&LostArk::Shared::VALTAN_BATTLE_PREVIEW_MECHANIC_WIRE::strPatternId);

		if (mechanic != request.Mechanics.end())
		{
			pattern.eSelection = BOSS_PATTERN_SELECTION::HEALTH_BAR;
			pattern.iTriggerHealthBar = mechanic->iHealthBar;
			pattern.iTriggerOrder = mechanic->iTriggerOrder;
		}
	}

	outPreview = move(candidate);

	return true;
}

// 주요 호출 · CGameplayCatalog::Build_KoukuRaidFlowPreview, CGameRoom::Advance_Gate(GameRoom_GateProgress.cpp)
const KOUKU_RAID_GATE_DEFINITION* CGameplayCatalog::Find_KoukuRaidGate(const string& gateId) const
{
	const auto found = m_KoukuRaidGates.find(gateId);

	return found == m_KoukuRaidGates.end() ? nullptr : &found->second;
}

// START admission이 선택 관문의 일정 후보를 요청한다. 게시된 연출/actor scope를 복사하고
// 일정의 모든 참조를 검증한 뒤에만 outGate를 교체한다. catalog 자체나 실행 중인 room은 변경하지 않는다.
// 호출 · CGameRoom::Begin_KoukuRaidPreparation(GameRoom_KoukuRaidFlow.cpp)
bool CGameplayCatalog::Build_KoukuRaidFlowPreview(
	const string& gateId,
	const LostArk::Shared::KOUKU_RAID_FLOW_PREVIEW_WIRE& request,
	KOUKU_RAID_GATE_DEFINITION& outGate,
	string& outReason) const
{
	outReason.clear();

	const auto* saved = Find_KoukuRaidGate(gateId);

	// 판단 1. 쿠크 흐름 미리보기는 게시 관문과 빙고 계약을 유지하는 실행별 변경이다. 저장된 관문과 유효한 흐름 ID·항목 목록을 먼저 요구한다.
	if (!saved || !IsStableId(request.strFlowId) || request.Entries.empty() ||
		request.Entries.size() > MAX_KOUKU_RAID_FLOW_PREVIEW_ENTRIES ||
		request.EntryGroups.size() > MAX_KOUKU_RAID_FLOW_PREVIEW_GROUPS ||
		request.strBingoSpecialPatternId != saved->strBingoSpecialPatternId ||
		(!request.strLoopStartEntryId.empty() && !IsStableId(request.strLoopStartEntryId)))
	{
		return Reject_Preview(outReason, "Flow Preview must preserve the published gate and Bingo special definition");
	}

	const auto* patterns = Find_BossPatterns(saved->strEncounterId);

	if (!patterns)
	{
		return Reject_Preview(outReason, "Flow Preview pattern catalog is unavailable");
	}

	KOUKU_RAID_GATE_DEFINITION candidate = *saved;
	candidate.strFlowId = request.strFlowId;
	candidate.strLoopStartEntryId = request.strLoopStartEntryId;
	candidate.Entries.clear();
	candidate.EntryGroups.clear();
	unordered_set<string> entryIds;

	for (const auto& entry : request.Entries)
	{
		if (!IsStableId(entry.strEntryId) || !IsStableId(entry.strTargetId) ||
			!entryIds.insert(entry.strEntryId).second || entry.iWaitAfterMs > 600000u)
		{
			return Reject_Preview(outReason, "Flow Preview entry identity or wait is invalid");
		}

		// 판단 2. 묶음 항목이면 개별 패턴을 찾는 대신 묶음의 인카운터와 관문이 실행 흐름과 일치하는지 확인한다. 다른 관문의 멤버가 이번 프리뷰에 들어오지 않게 한다.
		if (entry.bBundle)
		{
			const auto* bundle = Find_BossPatternBundle(entry.strTargetId);

			if (!bundle || bundle->strEncounterId != saved->strEncounterId || bundle->strGateId != gateId ||
				bundle->Members.empty() ||
				(ranges::find(
					 bundle->Members,
					 saved->strBingoSpecialPatternId,
					 &BOSS_PATTERN_BUNDLE_MEMBER::strPatternId) != bundle->Members.end()))
			{
				return Reject_Preview(
					outReason,
					"Flow Preview bundle is unavailable, in another gate or contains the Bingo special");
			}
		}
		else
		{
			const auto pattern = Find_GatePattern(*patterns, entry.strTargetId, gateId);

			if (pattern == patterns->end() || entry.strTargetId == saved->strBingoSpecialPatternId)
			{
				return Reject_Preview(
					outReason,
					"Flow Preview Pattern is unavailable, in another gate or is the Bingo special");
			}
		}

		candidate.Entries.push_back({entry.strEntryId, entry.strTargetId, entry.bBundle, entry.iWaitAfterMs});
	}

	if (!request.strLoopStartEntryId.empty() && !entryIds.contains(request.strLoopStartEntryId))
	{
		return Reject_Preview(outReason, "Flow Preview loop start must reference an entry in this run");
	}

	unordered_set<string> groupIds;

	for (const auto& group : request.EntryGroups)
	{
		const auto first = ranges::find(candidate.Entries, group.strStartEntryId, &KOUKU_RAID_FLOW_ENTRY::strEntryId);
		const auto last = ranges::find(candidate.Entries, group.strEndEntryId, &KOUKU_RAID_FLOW_ENTRY::strEntryId);

		if (!IsStableId(group.strGroupId) || !groupIds.insert(group.strGroupId).second ||
			first == candidate.Entries.end() || last == candidate.Entries.end() || first > last ||
			(!candidate.EntryGroups.empty() &&
			 static_cast<uint32_t>(first - candidate.Entries.begin()) <= candidate.EntryGroups.back().iLastEntry) ||
			(group.RepeatUntilHealthBars &&
			 (*group.RepeatUntilHealthBars > 1000u || !request.strLoopStartEntryId.empty())) ||
			(!group.RepeatUntilHealthBars && group.bTransitionAtGroupEnd))
		{
			return Reject_Preview(
				outReason,
				"Flow Preview groups must be ordered disjoint entries with one HP or whole-flow loop policy");
		}

		candidate.EntryGroups.push_back(
			{group.strGroupId,
			 static_cast<uint32_t>(first - candidate.Entries.begin()),
			 static_cast<uint32_t>(last - candidate.Entries.begin()),
			 group.RepeatUntilHealthBars,
			 group.bTransitionAtGroupEnd});
	}

	candidate.iExpectedEntryCount = static_cast<uint32_t>(candidate.Entries.size());
	outGate = move(candidate);

	return true;
}

// 호출 · CKoukuSaydonBrain::Resolve_ProductSourceRevision(KoukuSaydonBrain.cpp)
uint32_t CGameplayCatalog::Find_KoukuSaydonProductSourceRevision(const string& encounterId) const noexcept
{
	// 판단 1. 쿠크 제품 원본 리비전은 그 원본이 소유한 조우에만 대응한다. 다른 조우에서 같은 리비전을 쓰는 것으로 표시하지 않는다.
	return "ENCOUNTER_KOUKUSAYDON_G1" == encounterId ? m_iKoukuSaydonProductSourceRevision : 0u;
}

// 주요 호출 · CGameRoom::Stage_KoukuWorldBody(GameRoom_KoukuTest.cpp), CGameRoom::Update_KoukuPatternTails(GameRoom_KoukuTest.cpp)
const BOSS_ENCOUNTER_MADNESS_POLICY* CGameplayCatalog::Find_KoukuMadnessPolicy(const string& encounterId) const noexcept
{
	const auto found = m_KoukuMadnessPolicies.find(encounterId);

	return m_KoukuMadnessPolicies.end() == found ? nullptr : &found->second;
}

bool CGameplayCatalog::Reject_ParentPattern(const BOSS_PATTERN_DEFINITION& parent, const char* reason)
{
	m_strStatus = "Parent " + parent.strPatternId + ": " + reason;
	return false;
}

bool CGameplayCatalog::Reject_LogicWindow(
	const BOSS_PATTERN_DEFINITION& pattern, const BOSS_PATTERN_LOGIC_WINDOW& window, const char* reason)
{
	m_strStatus = "Pattern " + pattern.strPatternId + " / " + window.strWindowId + ": " + reason;
	return false;
}

// 호출 · CGameplayCatalog::Load, CGameplayCatalog::Load_FromBootstrap
bool CGameplayCatalog::Load_BootstrapPath(
	const filesystem::path& path,
	const LostArk::Shared::GameplayDataRevision* expectedBootstrapRevision,
	const LostArk::Shared::GameplayDataRevision* parentRevision)
{
	ifstream bootstrapFile(path, ios::binary | ios::ate);

	if (!bootstrapFile)
	{
		m_strStatus = "Missing gameplay bootstrap: " + path.string();
		return false;
	}

	const auto byteCount = static_cast<streamoff>(bootstrapFile.tellg());

	// 판단 1. 바이트 수가 0이거나 부트스트랩 상한을 넘으면 유효한 게시 파일로 받아들일 수 없다. 내용을 할당하고 파싱하기 전에 중단한다.
	if (byteCount <= 0 || byteCount > LostArk::Shared::GAMEPLAY_BOOTSTRAP_MAX_BYTES)
	{
		m_strStatus = "Gameplay bootstrap byte size is outside the supported bound";
		return false;
	}

	string bootstrapBytes(static_cast<size_t>(byteCount), '\0');
	bootstrapFile.seekg(0, ios::beg);
	bootstrapFile.read(bootstrapBytes.data(), static_cast<streamsize>(bootstrapBytes.size()));

	if (!bootstrapFile || bootstrapFile.gcount() != static_cast<streamsize>(bootstrapBytes.size()) ||
		bootstrapFile.peek() != char_traits<char>::eof())
	{
		m_strStatus = "Gameplay bootstrap could not be read";
		return false;
	}

	return Load_BootstrapBytes(bootstrapBytes, expectedBootstrapRevision, parentRevision);
}

// 주요 호출 · CGameplayCatalog::Load_BootstrapPath, CGameplayCatalog::Load_DraftKoukuProduct
bool CGameplayCatalog::Load_BootstrapBytes(
	const string& bootstrapBytes,
	const LostArk::Shared::GameplayDataRevision* expectedBootstrapRevision,
	const LostArk::Shared::GameplayDataRevision* parentRevision)
{
	if (bootstrapBytes.empty() || bootstrapBytes.size() > LostArk::Shared::GAMEPLAY_BOOTSTRAP_MAX_BYTES)
	{
		m_strStatus = "Gameplay bootstrap byte size is outside the supported bound";
		return false;
	}

	using SKILL_MAP = decltype(m_Skills);
	using BOSS_MAP = decltype(m_Bosses);
	using BOSS_PART_MAP = decltype(m_BossParts);
	using PATTERN_MAP = decltype(m_BossPatterns);
	using BOSS_COMBAT_OBJECT_MAP = decltype(m_BossCombatObjects);
	using INTRO_MAP = decltype(m_IntroPatternIdByEncounter);
	using ROTATION_MAP = decltype(m_BossPatternRotations);
	using SEQUENCE_MAP = decltype(m_BossPatternSequences);
	using BUNDLE_MAP = decltype(m_BossPatternBundles);
	using TIMELINE_MAP = decltype(m_ValtanTimelines);
	using PLAYER_MAP = decltype(m_Players);
	using DAMAGE_MAP = decltype(m_DamageRatePercentByProfileId);
	using KOUKU_MADNESS_MAP = decltype(m_KoukuMadnessPolicies);

	// 행 해석 전에 비우는 정의 map과 구성 scalar를 함께 보관한다. 검증 실패 시 같은 세대로 복원한다.
	// CGameplayCatalog::Load_BootstrapBytes에서 게시 행을 읽기 전의 catalog 자료를 보관하고, 모든 행의 검증이 끝나기 전에 반환하면 기존 자료를 복원한다.
	struct LOAD_ROLLBACK final
	{
		SKILL_MAP& skills;
		BOSS_MAP& bosses;
		BOSS_PART_MAP& bossParts;
		PATTERN_MAP& patterns;
		BOSS_COMBAT_OBJECT_MAP& bossCombatObjects;
		INTRO_MAP& intros;
		ROTATION_MAP& rotations;
		SEQUENCE_MAP& sequences;
		BUNDLE_MAP& bundles;
		TIMELINE_MAP& timelines;
		PLAYER_MAP& players;
		DAMAGE_MAP& damages;
		LostArk::Shared::GameplayDataRevision& presentationGenerationId;
		uint32_t& koukuSaydonProductSourceRevision;
		uint32_t& raidStaggerMaximum;
		KOUKU_MADNESS_MAP& koukuMadnessPolicies;
		SKILL_MAP previousSkills;
		BOSS_MAP previousBosses;
		BOSS_PART_MAP previousBossParts;
		PATTERN_MAP previousPatterns;
		BOSS_COMBAT_OBJECT_MAP previousBossCombatObjects;
		INTRO_MAP previousIntros;
		ROTATION_MAP previousRotations;
		SEQUENCE_MAP previousSequences;
		BUNDLE_MAP previousBundles;
		TIMELINE_MAP previousTimelines;
		PLAYER_MAP previousPlayers;
		DAMAGE_MAP previousDamages;
		LostArk::Shared::GameplayDataRevision previousPresentationGenerationId{};
		uint32_t previousKoukuSaydonProductSourceRevision = 0u;
		uint32_t previousRaidStaggerMaximum = 0u;
		KOUKU_MADNESS_MAP previousKoukuMadnessPolicies;
		bool committed = false;

		// 여러 catalog 표를 다시 읽기 전에 이전 값을 모아 보관한다. 범위를 나갈 때 성공 여부에 따라 기존 정의를 복원할 수 있다.
		LOAD_ROLLBACK(
			SKILL_MAP& skillTarget,
			BOSS_MAP& bossTarget,
			BOSS_PART_MAP& bossPartTarget,
			PATTERN_MAP& patternTarget,
			BOSS_COMBAT_OBJECT_MAP& bossCombatObjectTarget,
			INTRO_MAP& introTarget,
			ROTATION_MAP& rotationTarget,
			SEQUENCE_MAP& sequenceTarget,
			BUNDLE_MAP& bundleTarget,
			TIMELINE_MAP& timelineTarget,
			PLAYER_MAP& playerTarget,
			DAMAGE_MAP& damageTarget,
			LostArk::Shared::GameplayDataRevision& presentationGenerationTarget,
			uint32_t& koukuSaydonProductSourceRevisionTarget,
			uint32_t& raidStaggerMaximumTarget,
			KOUKU_MADNESS_MAP& koukuMadnessPolicyTarget)
			: skills(skillTarget), bosses(bossTarget), bossParts(bossPartTarget), patterns(patternTarget),
			  bossCombatObjects(bossCombatObjectTarget), intros(introTarget), rotations(rotationTarget),
			  sequences(sequenceTarget), bundles(bundleTarget), timelines(timelineTarget), players(playerTarget),
			  damages(damageTarget), presentationGenerationId(presentationGenerationTarget),
			  koukuSaydonProductSourceRevision(koukuSaydonProductSourceRevisionTarget),
			  raidStaggerMaximum(raidStaggerMaximumTarget), koukuMadnessPolicies(koukuMadnessPolicyTarget),
			  previousSkills(move(skillTarget)), previousBosses(move(bossTarget)),
			  previousBossParts(move(bossPartTarget)), previousPatterns(move(patternTarget)),
			  previousBossCombatObjects(move(bossCombatObjectTarget)), previousIntros(move(introTarget)),
			  previousRotations(move(rotationTarget)), previousSequences(move(sequenceTarget)),
			  previousBundles(move(bundleTarget)), previousTimelines(move(timelineTarget)),
			  previousPlayers(move(playerTarget)), previousDamages(move(damageTarget)),
			  previousPresentationGenerationId(presentationGenerationTarget),
			  previousKoukuSaydonProductSourceRevision(koukuSaydonProductSourceRevisionTarget),
			  previousRaidStaggerMaximum(raidStaggerMaximumTarget),
			  previousKoukuMadnessPolicies(move(koukuMadnessPolicyTarget))
		{
		}

		// 행 검증 중간에 빠져나오면 저장한 표들을 복원한다. 확정한 로드에서는 새 정의를 유지한다.
		~LOAD_ROLLBACK()
		{
			if (committed)
			{
				return;
			}

			skills = move(previousSkills);
			bosses = move(previousBosses);
			bossParts = move(previousBossParts);
			patterns = move(previousPatterns);
			bossCombatObjects = move(previousBossCombatObjects);
			intros = move(previousIntros);
			rotations = move(previousRotations);
			sequences = move(previousSequences);
			bundles = move(previousBundles);
			timelines = move(previousTimelines);
			players = move(previousPlayers);
			damages = move(previousDamages);
			presentationGenerationId = previousPresentationGenerationId;
			koukuSaydonProductSourceRevision = previousKoukuSaydonProductSourceRevision;
			raidStaggerMaximum = previousRaidStaggerMaximum;
			koukuMadnessPolicies = move(previousKoukuMadnessPolicies);
		}
	};

	LOAD_ROLLBACK rollback{
		m_Skills,
		m_Bosses,
		m_BossParts,
		m_BossPatterns,
		m_BossCombatObjects,
		m_IntroPatternIdByEncounter,
		m_BossPatternRotations,
		m_BossPatternSequences,
		m_BossPatternBundles,
		m_ValtanTimelines,
		m_Players,
		m_DamageRatePercentByProfileId,
		m_ValtanPresentationGenerationId,
		m_iKoukuSaydonProductSourceRevision,
		m_iRaidStaggerMaximum,
		m_KoukuMadnessPolicies};

	// 선택적 raid metadata도 같은 load 성공·실패에 함께 반영한다.
	// CGameplayCatalog::Load_BootstrapBytes에서 쿠크 관문 정의의 이전 사본을 보관한다. 행 로드를 확정하지 못하고 범위를 벗어나면 원래 관문 표를 복구한다.
	struct RAID_ROLLBACK final
	{
		decltype(m_KoukuRaidGates)& target;
		decltype(m_KoukuRaidGates) previous;
		bool& committed;

		// 관문 정의를 읽는 블록의 종료 시 committed를 확인한다. 확정 전이면 이전 관문 표를 target으로 옮긴다.
		~RAID_ROLLBACK()
		{
			if (!committed)
			{
				target = move(previous);
			}
		}
	} raidRollback{m_KoukuRaidGates, move(m_KoukuRaidGates), rollback.committed};

	// 보조 profile과 skill을 같은 세대로 교체한다. reload 실패 시 모든 조회 view를 복원한다.
	// CGameplayCatalog::Load_BootstrapBytes에서 피해·프로필 정의를 읽기 전의 표를 따로 보유한다. 로드 실패로 범위를 벗어나면 해당 표를 이전 값으로 복원한다.
	struct PROFILE_ROLLBACK final
	{
		decltype(m_EmberProfiles)& embers;
		decltype(m_EmberProfiles) previousEmbers;
		decltype(m_DamageProfileById)& damages;
		decltype(m_DamageProfileById) previousDamages;
		decltype(m_SkillBuffsBySkillId)& buffsBySkill;
		decltype(m_SkillBuffsBySkillId) previousBuffsBySkill;
		decltype(m_SkillBuffById)& buffsById;
		decltype(m_SkillBuffById) previousBuffsById;
		bool& committed;

		// 프로필 읽기 범위에서 실패하면 보존한 프로필별 표를 되돌린다. 확정한 경우에는 새 값을 유지한다.
		~PROFILE_ROLLBACK()
		{
			if (committed)
			{
				return;
			}

			embers = move(previousEmbers);
			damages = move(previousDamages);
			buffsBySkill = move(previousBuffsBySkill);
			buffsById = move(previousBuffsById);
		}
	} profileRollback{
		m_EmberProfiles,
		move(m_EmberProfiles),
		m_DamageProfileById,
		move(m_DamageProfileById),
		m_SkillBuffsBySkillId,
		move(m_SkillBuffsBySkillId),
		m_SkillBuffById,
		move(m_SkillBuffById),
		rollback.committed};

	m_DamageProfileById.clear();
	m_SkillBuffsBySkillId.clear();
	m_SkillBuffById.clear();
	m_KoukuRaidGates.clear();
	m_Skills.clear();
	m_Bosses.clear();
	m_BossParts.clear();
	m_BossPatterns.clear();
	m_BossCombatObjects.clear();
	m_IntroPatternIdByEncounter.clear();
	m_BossPatternRotations.clear();
	m_BossPatternSequences.clear();
	m_BossPatternBundles.clear();
	m_ValtanTimelines.clear();
	m_Players.clear();
	m_EmberProfiles.clear();
	m_KoukuMadnessPolicies.clear();
	m_DamageRatePercentByProfileId.clear();
	m_ValtanPresentationGenerationId = {};
	m_iKoukuSaydonProductSourceRevision = 0u;
	m_iRaidStaggerMaximum = 0u;

	LostArk::Shared::GameplayDataRevision admittedRevision{};

	// 판단 1. 행을 해석하기 전에 원본 바이트에서 계산한 리비전과 요청의 기준을 맞춘다. 다른 카탈로그를 같은 거래의 후보로 적용하지 않게 한다.
	if (!Validate_BootstrapRevision(bootstrapBytes, expectedBootstrapRevision, admittedRevision))
	{
		return false;
	}

	istringstream input{bootstrapBytes};

	string line;
	uint32_t rowCount = 0;

	if (!Read_BootstrapHeader(input, line, rowCount))
	{
		return false;
	}

	BOOTSTRAP_ROW_CONTEXT rowContext;

	if (!Parse_BootstrapRows(input, line, rowCount, rowContext))
	{
		return false;
	}

	if (!Validate_BootstrapDefinitions(input, line))
	{
		return false;
	}

	if (!Validate_BootstrapSkills(rowContext))
	{
		return false;
	}

	unordered_set<string> dependentBossArchetypeIds;

	if (!Collect_BootstrapDependentBosses(dependentBossArchetypeIds))
	{
		return false;
	}

	unordered_set<string> spawnedBossCombatObjectIds;

	if (!Validate_BootstrapBossPatterns(rowContext, dependentBossArchetypeIds, spawnedBossCombatObjectIds))
	{
		return false;
	}

	if (!Validate_BootstrapCombatObjects(spawnedBossCombatObjectIds))
	{
		return false;
	}

	if (!Validate_BootstrapPatternLogic(rowContext))
	{
		return false;
	}

	if (!Validate_BootstrapTimelines(dependentBossArchetypeIds))
	{
		return false;
	}

	if (!Validate_BootstrapIntroPatterns())
	{
		return false;
	}

	if (!Validate_BootstrapSequences())
	{
		return false;
	}

	if (!Validate_BootstrapRotations())
	{
		return false;
	}

	if (!Validate_BootstrapBundlesAndPhaseTopology())
	{
		return false;
	}

	string koukuBootstrapRows, nonKoukuBootstrapRows;
	LostArk::Shared::GameplayDataRevision nonKoukuRevision{};

	if (!Prepare_BootstrapDomainRevision(
			bootstrapBytes,
			line,
			koukuBootstrapRows,
			nonKoukuBootstrapRows,
			nonKoukuRevision))
	{
		return false;
	}

	if (!Validate_BootstrapRaidGates())
	{
		return false;
	}

	rollback.committed = true;
	m_KoukuBootstrapRows = move(koukuBootstrapRows);
	m_NonKoukuBootstrapRows = move(nonKoukuBootstrapRows);
	m_NonKoukuGameplayRevision = nonKoukuRevision;
	m_ActiveRevision = nullptr == parentRevision ? admittedRevision : *parentRevision;
	m_strStatus = nullptr == parentRevision ? "Loaded gameplay bootstrap" : "Loaded staged gameplay parent revision";

	return true;
}

// 로드가 차용한 byte의 실제 revision을 계산하고 선택적인 기대값과 비교한다. 실패 문구를 남기면 호출자의 rollback으로 돌아간다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapRevision(
	const string& bootstrapBytes,
	const LostArk::Shared::GameplayDataRevision* expectedBootstrapRevision,
	LostArk::Shared::GameplayDataRevision& admittedRevision)
{
	if (!Calculate_GameplayDataRevision(bootstrapBytes, admittedRevision))
	{
		m_strStatus = "Gameplay bootstrap revision could not be calculated";
		return false;
	}

	// 판단 1. 기대 리비전을 제공한 읽기는 실제 SHA 기반 값이 같아야 한다. 정상적으로 해석할 수 있는 파일이어도 내용이 다르면 준비 후보로 채택하지 않는다.
	if (nullptr != expectedBootstrapRevision && admittedRevision != *expectedBootstrapRevision)
	{
		m_strStatus = "Staged gameplay bootstrap content revision mismatch";
		return false;
	}

	return true;
}

// 입력 stream의 첫 행을 소비해 형식 버전과 행 수를 검증한다. line은 호출자가 소유하며 header의 string_view는 이 호출 안에서만 읽는다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Read_BootstrapHeader(istream& input, string& line, uint32_t& rowCount)
{
	if (!getline(input, line))
	{
		m_strStatus = "Gameplay bootstrap is empty";
		return false;
	}

	StripCarriageReturn(line);

	const vector<string_view> header = SplitTabs(line);
	uint32_t version = 0;

	// 판단 1. magic·버전·행 수가 맞아야 뒤따르는 탭 행을 이 판독기로 해석할 수 있다. 헤더 불일치는 행 처리 전에 진단한다.
	if (3u != header.size() || "LOSTARK_GAMEPLAY_BOOTSTRAP" != header[0] || !ParseNumber(header[1], version) ||
		GAMEPLAY_BOOTSTRAP_VERSION != version || !ParseNumber(header[2], rowCount) || 0u == rowCount ||
		rowCount > MAXIMUM_GAMEPLAY_BOOTSTRAP_ROWS)
	{
		m_strStatus = "Gameplay bootstrap header is invalid";
		return false;
	}

	return true;
}

// header가 선언한 수의 행을 기존 순서로 해석해 후보 map과 owner set에 작성한다. 실패 시 부분 작성은 호출자의 기존 rollback이 정리한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Parse_BootstrapRows(
	istream& input, string& line, const uint32_t rowCount, BOOTSTRAP_ROW_CONTEXT& rowContext)
{
	auto& skillCombatTraitOwners = rowContext.skillCombatTraitOwners;
	auto& skillRootMotionScaleOwners = rowContext.skillRootMotionScaleOwners;
	auto& skillTargetOwners = rowContext.skillTargetOwners;
	auto& emberSkillOwners = rowContext.emberSkillOwners;
	auto& patternPolicyOwners = rowContext.patternPolicyOwners;
	auto& patternSourceOwners = rowContext.patternSourceOwners;
	auto& patternFinaleIntervalOwners = rowContext.patternFinaleIntervalOwners;
	auto& patternVerticalOffsetOwners = rowContext.patternVerticalOffsetOwners;
	auto& patternStageVerticalOffsetOwners = rowContext.patternStageVerticalOffsetOwners;
	auto& patternStagePartDamageOwners = rowContext.patternStagePartDamageOwners;
	auto& patternStageCounterProxyOwners = rowContext.patternStageCounterProxyOwners;
	auto& patternStageBossResponseOwners = rowContext.patternStageBossResponseOwners;

	for (uint32_t row = 0; row < rowCount; ++row)
	{
		if (!getline(input, line))
		{
			m_strStatus = "Gameplay bootstrap row is truncated";
			return false;
		}

		StripCarriageReturn(line);

		const vector<string_view> fields = SplitTabs(line);

		// 판단 1. 쿠크 제품 원본 revision은 정해진 인카운터와 보스를 가리키는 단일 행이어야 한다. 누락된 필드나 재선언을 다른 세대의 출처로 승인하지 않는다.
		if (!fields.empty() && "KOUKUSAYDONPRODUCTREVISION" == fields[0])
		{
			uint32_t sourceRevision = 0u;

			if (4u != fields.size() || "ENCOUNTER_KOUKUSAYDON_G1" != fields[1] ||
				"BOSS_KOUKUSAYDON_G1_KOUKU" != fields[2] || 0u != m_iKoukuSaydonProductSourceRevision ||
				!ParseNumber(fields[3], sourceRevision) || 0u == sourceRevision)
			{
				m_strStatus = "KoukuSaydon Product source revision row is invalid or duplicated";
				return false;
			}

			m_iKoukuSaydonProductSourceRevision = sourceRevision;
		}
		else if (!fields.empty() && "PATTERNPRESENTATIONGENERATION" == fields[0])
		{
			if (3u != fields.size() || "ENCOUNTER_VALTAN" != fields[1] || m_ValtanPresentationGenerationId.Is_Valid() ||
				!LostArk::Shared::Try_Parse_GameplayDataRevision(fields[2], m_ValtanPresentationGenerationId))
			{
				m_strStatus = "Valtan presentation generation row is invalid or duplicated";
				return false;
			}
		}
		else if (!fields.empty() && "RAIDSTAGGER" == fields[0])
		{
			if (fields.size() != 2u || m_iRaidStaggerMaximum || !ParseNumber(fields[1], m_iRaidStaggerMaximum) ||
				!m_iRaidStaggerMaximum || m_iRaidStaggerMaximum > 1000000000u)
			{
				m_strStatus = "Invalid or duplicate raid stagger policy";
				return false;
			}
		}
		else if (!fields.empty() && "DAMAGE" == fields[0])
		{
			uint32_t ratePercent = 0;
			DAMAGE_PROFILE profile{};

			/* 이전 행은 고정 percent만 갖는다. coefficient·addend는 그 뒤에 추가된 선택 필드다. */
			const bool hasFormula = 5u == fields.size() || 6u == fields.size() || 7u == fields.size();
			const bool hasSpread = 6u == fields.size() || 7u == fields.size();
			const bool hasBossHealthBars = 7u == fields.size();

			// 판단 2. 3열 비율형과 확장 공식형 중 하나여야 하며 프로필 ID와 양의 피해율을 먼저 읽는다.
			//   계수·가산 피해·변동폭·보스 줄 피해는 해당 열이 있는 형식에서만 순서대로 읽는다. 변동폭은 100% 미만, 줄 피해는 1000 이하로 제한한다.
			//   모든 필드가 맞은 후에만 ID별 비율 표에 넣는다. 이미 있는 ID도 실패이므로 기존 행을 덮지 않고 로드를 중단한다.
			if ((3u != fields.size() && !hasFormula) || !IsStableId(fields[1]) ||
				!ParseNumber(fields[2], ratePercent) || 0u == ratePercent ||
				ratePercent > MAXIMUM_DAMAGE_RATE_PERCENT ||
				(hasFormula && (!ParseNumber(fields[3], profile.iAttackCoefficientBp) ||
								!ParseNumber(fields[4], profile.iDamageAddend))) ||
				(hasSpread &&
				 (!ParseNumber(fields[5], profile.iDamageSpreadPercent) || profile.iDamageSpreadPercent >= 100u)) ||
				(hasBossHealthBars &&
				 (!ParseNumber(fields[6], profile.iBossHealthBarDamage) || profile.iBossHealthBarDamage > 1000u)) ||
				!m_DamageRatePercentByProfileId.emplace(string(fields[1]), ratePercent).second)
			{
				m_strStatus = "Damage profile row is invalid";
				return false;
			}

			profile.iRatePercent = ratePercent;
			m_DamageProfileById.emplace(string(fields[1]), profile);
		}
		else if (!fields.empty() && "SKILLBUFF" == fields[0])
		{
			if (!Parse_BootstrapSkillBuffRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILL" == fields[0])
		{
			if (!Parse_BootstrapSkillRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLCOMBATTRAITS" == fields[0])
		{
			if (!Parse_BootstrapSkillCombatTraitsRow(fields, skillCombatTraitOwners))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLROOTMOTIONSCALE" == fields[0])
		{
			if (!Parse_BootstrapSkillRootMotionScaleRow(fields, skillRootMotionScaleOwners))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLTARGET" == fields[0])
		{
			if (!Parse_BootstrapSkillTargetRow(fields, skillTargetOwners))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLEMBER" == fields[0])
		{
			if (!Parse_BootstrapSkillEmberRow(fields, emberSkillOwners))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLSTAGE" == fields[0])
		{
			if (!Parse_BootstrapSkillStageRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLROOTMOTION" == fields[0])
		{
			if (!Parse_BootstrapSkillRootMotionRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "PATTERNSTAGEROOTMOTION" == fields[0])
		{
			/* 같은 encounter의 PATTERNSTAGE 뒤에 오는 curve다. 없는 stage나 한 stage의 중복 curve는 거부한다. */
			uint32_t stageIndex = 0;
			uint32_t sampleCount = 0;

			if (6u != fields.size() || !ParseNumber(fields[3], stageIndex) || !ParseNumber(fields[4], sampleCount) ||
				sampleCount < 2u || sampleCount > 512u)
			{
				m_strStatus = "Pattern stage root motion row is invalid";
				return false;
			}

			const auto encounter = m_BossPatterns.find(string(fields[1]));

			if (encounter == m_BossPatterns.end())
			{
				m_strStatus = "Pattern stage root motion names an unknown encounter";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(encounter->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (encounter->second.end() == pattern || stageIndex >= pattern->Stages.size() ||
				BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH == pattern->Stages[stageIndex].Motion.eKind ||
				!pattern->Stages[stageIndex].Motion.RootMotion.empty())
			{
				m_strStatus = "Pattern stage root motion does not follow its stage";
				return false;
			}

			vector<ROOT_MOTION_SAMPLE> samples;

			if (!Parse_RootMotionSamples(fields[5], sampleCount, pattern->Stages[stageIndex].iDurationMs, samples))
			{
				return false;
			}

			pattern->Stages[stageIndex].Motion.RootMotion = move(samples);
		}
		else if (!fields.empty() && "SKILLSTAGEROOTMOTION" == fields[0])
		{
			if (!Parse_BootstrapSkillStageRootMotionRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLCANCEL" == fields[0])
		{
			if (!Parse_BootstrapSkillCancelRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLSTAGECANCEL" == fields[0])
		{
			if (!Parse_BootstrapSkillStageCancelRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLHIT" == fields[0])
		{
			if (!Parse_BootstrapSkillHitRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLSTAGEHIT" == fields[0])
		{
			if (!Parse_BootstrapSkillStageHitRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLPROJ" == fields[0])
		{
			if (!Parse_BootstrapSkillProjectileRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "SKILLSTAGEPROJ" == fields[0])
		{
			if (!Parse_BootstrapSkillStageProjectileRow(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "BOSS" == fields[0])
		{
			BOSS_RUNTIME_PROFILE boss{};

			// 판단 3. 11·12열 중 하나에서 보스·조우 ID와 체력·공격·거리·속도·페이즈 정책을 순서대로 읽는다. 12열이면 양의 기준 HP도 읽는다.
			//   HP와 기준 HP는 통신 상한 안, HP 줄은 1~1000, 공격력과 충돌·교전·이동 수치는 양수여야 하고 거리는 유한해야 한다.
			//   체력 비율 전환은 1~99%, 저작 이벤트 전환은 임계값 0만 받는다. 한 조건이라도 어기면 이 보스 프로필을 등록하지 않는다.
			if ((11u != fields.size() && 12u != fields.size()) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], boss.iMaximumHp) || !ParseNumber(fields[4], boss.iMaximumHealthBars) ||
				!ParseNumber(fields[5], boss.iAttackPower) || !ParseNumber(fields[6], boss.fCollisionRadius) ||
				!ParseNumber(fields[7], boss.fEngageDistance) || !ParseNumber(fields[8], boss.fMoveSpeed) ||
				!ParseBossPhasePolicyKind(fields[9], boss.PhasePolicy.eKind) ||
				!ParseNumber(fields[10], boss.PhasePolicy.iThresholdPercent) ||
				(12u == fields.size() &&
				 (!ParseNumber(fields[11], boss.iDamageReferenceHp) || 0u == boss.iDamageReferenceHp)) ||
				0u == boss.iMaximumHp || boss.iMaximumHp > LostArk::Shared::MAX_BOSS_HP ||
				boss.iDamageReferenceHp > LostArk::Shared::MAX_BOSS_HP || 0u == boss.iMaximumHealthBars ||
				boss.iMaximumHealthBars > 1000u || 0u == boss.iAttackPower || !isfinite(boss.fCollisionRadius) ||
				boss.fCollisionRadius <= 0.f || !isfinite(boss.fEngageDistance) || !isfinite(boss.fMoveSpeed) ||
				boss.fEngageDistance <= 0.f || boss.fMoveSpeed <= 0.f ||
				(BOSS_PHASE_POLICY_KIND::HEALTH_PERCENT_THRESHOLD == boss.PhasePolicy.eKind &&
				 (0u == boss.PhasePolicy.iThresholdPercent || boss.PhasePolicy.iThresholdPercent >= 100u)) ||
				(BOSS_PHASE_POLICY_KIND::AUTHORED_PATTERN_EVENT == boss.PhasePolicy.eKind &&
				 0u != boss.PhasePolicy.iThresholdPercent))
			{
				m_strStatus = "Boss profile row is invalid";
				return false;
			}

			boss.strArchetypeId = fields[1];
			boss.strEncounterId = fields[2];

			if (!m_Bosses.emplace(boss.strArchetypeId, move(boss)).second)
			{
				m_strStatus = "Duplicate boss archetype ID";
				return false;
			}
		}
		else if (!fields.empty() && "BOSSARMOR" == fields[0])
		{
			BOSS_ARMOR_PLATE plate{};

			if (5u != fields.size() || !IsStableId(fields[1]) || !ParseNumber(fields[2], plate.iPlateIndex) ||
				!ParseNumber(fields[3], plate.iDurability) || !ParseNumber(fields[4], plate.iDefense) ||
				0u == plate.iDurability || 0u == plate.iDefense || plate.iDefense > 10000u)
			{
				m_strStatus = "Boss armour plate row is invalid";
				return false;
			}

			const auto owner = m_Bosses.find(string(fields[1]));

			if (m_Bosses.end() == owner)
			{
				m_strStatus = "Boss armour plate has no boss profile";
				return false;
			}

			/* Client의 부위 순서와 대응하도록 빈 번호 없는 오름차순 index를 사용한다. */
			if (plate.iPlateIndex != owner->second.ArmorPlates.size() ||
				owner->second.ArmorPlates.size() >= MAXIMUM_BOSS_ARMOR_PLATES)
			{
				m_strStatus = "Boss armour plate index is out of order";
				return false;
			}

			owner->second.ArmorPlates.push_back(plate);
		}
		// 판단 4. 보스 한 마리의 부위 ID와 상태 마스크는 각각 유일해야 한다. 어느 한쪽이 겹치면 피해 판정과 스냅샷 비트가 다른 부위를 가리키므로 등록을 거절한다.
		else if (!fields.empty() && "BOSSPART" == fields[0])
		{
			BOSS_PART_DEFINITION part{};

			if (7u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], part.iStateMask) || !ParseNumber(fields[4], part.iMaximumDurability) ||
				!ParseNumber(fields[5], part.iDamageReductionPercent) ||
				!ParseBossPartDamageCondition(fields[6], part.eDamageCondition) || 0u == part.iStateMask ||
				0u != (part.iStateMask & (part.iStateMask - 1u)) || 0u == part.iMaximumDurability ||
				part.iMaximumDurability > 1000000u || 0u == part.iDamageReductionPercent ||
				part.iDamageReductionPercent > 90u || m_Bosses.end() == m_Bosses.find(string(fields[1])))
			{
				m_strStatus = "Boss part row is invalid";
				return false;
			}

			part.strBossArchetypeId = fields[1];
			part.strPartId = fields[2];
			auto& parts = m_BossParts[part.strBossArchetypeId];

			if (Has_ConflictingBossPart(parts, part))
			{
				m_strStatus = "Duplicate boss part ID or state mask";
				return false;
			}

			parts.push_back(move(part));
		}
		else if (!fields.empty() && "BOSSCOMBATOBJECT" == fields[0])
		{
			BOSS_COMBAT_OBJECT_DEFINITION definition{};
			const bool hasMovementLifetimePolicy = 17u == fields.size() || 18u == fields.size();
			const bool hasCoverRadius = 16u == fields.size() || 18u == fields.size();
			uint32_t expireOnDistanceEnd = 1u;
			const size_t coverRadiusIndex = hasMovementLifetimePolicy ? 15u : 13u;
			const size_t lifeIndex = coverRadiusIndex + (hasCoverRadius ? 1u : 0u);
			const size_t eventCountIndex = lifeIndex + 1u;

			// 판단 5. 15~18열 형식에서 소유 ID들, 오브젝트 종류·원점·방향, 앞·옆 오프셋과 이동 수치를 읽는다. 옵션이 있는 형식만 이동 지연·거리 종료 플래그와 엄폐 반경을 소비한다.
			//   수명과 이벤트 수까지 읽은 뒤 각 좌표·속도의 유한성을 본다. 오프셋은 ±100m, 속도·거리는 0~1000, 엄폐는 0~100m, 이동 지연은 최대 600000ms다.
			//   양의 수명과 이벤트 수도 각각 600000ms·16개 이내여야 한다. 부분적으로 채운 지역 정의는 등록하지 않고 행 오류로 끝낸다.
			if ((15u != fields.size() && 16u != fields.size() && 17u != fields.size() && 18u != fields.size()) ||
				!IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) || !IsStableId(fields[4]) ||
				!IsStableId(fields[5]) || !ParseBossCombatObjectKind(fields[6], definition.eKind) ||
				!ParseBossCombatObjectOriginPolicy(fields[7], definition.eOriginPolicy) ||
				!ParseBossCombatObjectDirectionPolicy(fields[8], definition.eDirectionPolicy) ||
				!ParseNumber(fields[9], definition.fOffsetForwardM) ||
				!ParseNumber(fields[10], definition.fOffsetRightM) || !ParseNumber(fields[11], definition.fSpeedMps) ||
				!ParseNumber(fields[12], definition.fMaximumDistanceM) ||
				(hasMovementLifetimePolicy &&
				 (!ParseNumber(fields[13], definition.iMovementStartDelayMs) ||
				  !ParseNumber(fields[14], expireOnDistanceEnd) || expireOnDistanceEnd > 1u)) ||
				(hasCoverRadius && !ParseNumber(fields[coverRadiusIndex], definition.fCoverRadiusM)) ||
				!ParseNumber(fields[lifeIndex], definition.iLifeMs) ||
				!ParseNumber(fields[eventCountIndex], definition.iExpectedEventCount) ||
				!isfinite(definition.fOffsetForwardM) || !isfinite(definition.fOffsetRightM) ||
				!isfinite(definition.fSpeedMps) || !isfinite(definition.fMaximumDistanceM) ||
				!isfinite(definition.fCoverRadiusM) || abs(definition.fOffsetForwardM) > 100.f ||
				abs(definition.fOffsetRightM) > 100.f || definition.fSpeedMps < 0.f || definition.fSpeedMps > 1000.f ||
				definition.fMaximumDistanceM < 0.f || definition.fMaximumDistanceM > 1000.f ||
				definition.iMovementStartDelayMs > 600000u || definition.fCoverRadiusM < 0.f ||
				definition.fCoverRadiusM > 100.f || 0u == definition.iLifeMs || definition.iLifeMs > 600000u ||
				0u == definition.iExpectedEventCount || definition.iExpectedEventCount > 16u)
			{
				m_strStatus = "Boss combat object row is invalid";
				return false;
			}

			definition.bExpireOnDistanceEnd = 0u != expireOnDistanceEnd;

			const bool fixedArea = BOSS_COMBAT_OBJECT_KIND::FIXED_AREA == definition.eKind;

			/* 고정 범위를 pattern의 단일 대상 또는 volley의 생존 player별 위치에 배치한다. */
			const bool lockedOrigin =
				BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_UNTIL_FIRST_PULSE == definition.eOriginPolicy ||
				BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER == definition.eOriginPolicy;
			const bool birthPoseOrigin = BOSS_COMBAT_OBJECT_ORIGIN_POLICY::BOSS_POSITION == definition.eOriginPolicy;
			const bool validFixedArea =
				fixedArea && (lockedOrigin || birthPoseOrigin) &&
				BOSS_COMBAT_OBJECT_DIRECTION_POLICY::NONE == definition.eDirectionPolicy &&
				(birthPoseOrigin || (0.f == definition.fOffsetForwardM && 0.f == definition.fOffsetRightM)) &&
				0.f == definition.fSpeedMps && 0.f == definition.fMaximumDistanceM &&
				0u == definition.iMovementStartDelayMs && definition.bExpireOnDistanceEnd;
			const double maximumTravelM =
				static_cast<double>(definition.fSpeedMps) *
				(static_cast<double>(definition.iLifeMs - definition.iMovementStartDelayMs) / 1000.0);
			const bool validMissileDirection =
				BOSS_COMBAT_OBJECT_DIRECTION_POLICY::PATTERN_FACING_AT_SPAWN == definition.eDirectionPolicy ||
				BOSS_COMBAT_OBJECT_DIRECTION_POLICY::RADIAL_INWARD == definition.eDirectionPolicy ||
				BOSS_COMBAT_OBJECT_DIRECTION_POLICY::NEXT_RADIAL_SLOT == definition.eDirectionPolicy;
			const bool validMissile = !fixedArea &&
									  BOSS_COMBAT_OBJECT_ORIGIN_POLICY::BOSS_POSITION == definition.eOriginPolicy &&
									  validMissileDirection && definition.iMovementStartDelayMs < definition.iLifeMs &&
									  definition.fSpeedMps > 0.f && definition.fMaximumDistanceM > 0.f &&
									  maximumTravelM + 0.00001 >= definition.fMaximumDistanceM;

			if (!validFixedArea && !validMissile)
			{
				m_strStatus = "Boss combat object motion contract is invalid";
				return false;
			}

			definition.strEncounterId = fields[1];
			definition.strCombatObjectArchetypeId = fields[2];
			definition.strClientVisualId = fields[3];
			definition.strOwnerPatternId = fields[4];
			definition.strOwnerStageActionId = fields[5];

			if (!m_BossCombatObjects.emplace(definition.strCombatObjectArchetypeId, move(definition)).second)
			{
				m_strStatus = "Duplicate boss combat object archetype ID";
				return false;
			}
		}
		// 판단 6. 소유자 피격 연쇄는 이미 선언된 전투 객체 하나에 한 번만 붙인다. 발동 액션·지연을 읽어도 객체가 없거나 연쇄가 이미 있으면 새 정책을 덮어쓰지 않는다.
		else if (!fields.empty() && "BOSSCOMBATOBJECTOWNERHITCHAIN" == fields[0])
		{
			uint32_t delayMs = 0u;

			if (6u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], delayMs) || delayMs == 0u || delayMs > 600000u || !IsStableId(fields[5]))
			{
				m_strStatus = "Boss combat object owner hit chain row is invalid";
				return false;
			}

			const auto owner = m_BossCombatObjects.find(string(fields[2]));

			if (owner == m_BossCombatObjects.end() || owner->second.strEncounterId != fields[1] ||
				!owner->second.OwnerHitChain.strTriggerActionId.empty())
			{
				m_strStatus = "Boss combat object owner hit chain has no unique owner";
				return false;
			}

			owner->second.OwnerHitChain = {string(fields[3]), string(fields[5]), delayMs};
		}
		else if (!fields.empty() && "BOSSCOMBATOBJECTHIT" == fields[0])
		{
			BOSS_COMBAT_OBJECT_HIT hit{};
			uint32_t hitIndex = 0;
			uint32_t knockdown = 0;

			// 판단 7. 20열에서 소유자·타격 ID와 트리거를 읽고 발동 시점·반복·도형 치수·피해 참조를 따라간다. 마지막에 밀침·다운 여부·시간을 읽는다.
			//   반복은 1~64회이며 단발일 때만 간격 0이다. 도형과 밀침 수치는 유한해야 하고 밀침 거리는 ±20m 안에 둔다.
			//   거리와 밀침 시간, 다운 플래그와 다운 시간이 각각 함께 켜지거나 꺼져야 한다. 실패한 타격 행을 오브젝트에 추가하지 않는다.
			if (20u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], hitIndex) || !IsStableId(fields[4]) ||
				!ParseBossCombatObjectHitTrigger(fields[5], hit.eTrigger) || !ParseNumber(fields[6], hit.iAtMs) ||
				!ParseNumber(fields[7], hit.iRepeatCount) || !ParseNumber(fields[8], hit.iRepeatIntervalMs) ||
				!ParseBossPatternHitShape(fields[9], hit.eHitShape) || !ParseNumber(fields[10], hit.fHitOuterRadius) ||
				!ParseNumber(fields[11], hit.fHitInnerRadius) || !ParseNumber(fields[12], hit.fHitAngleDegrees) ||
				!ParseNumber(fields[13], hit.fHitLength) || !ParseNumber(fields[14], hit.fHitHalfWidth) ||
				!IsStableId(fields[15]) || !ParseNumber(fields[16], hit.fPushRangeM) ||
				!ParseNumber(fields[17], hit.iPushMs) || !ParseNumber(fields[18], knockdown) || knockdown > 1u ||
				!ParseNumber(fields[19], hit.iDownMs) || 0u == hit.iRepeatCount || hit.iRepeatCount > 64u ||
				(1u == hit.iRepeatCount ? 0u != hit.iRepeatIntervalMs : 0u == hit.iRepeatIntervalMs) ||
				!isfinite(hit.fHitOuterRadius) || !isfinite(hit.fHitInnerRadius) || !isfinite(hit.fHitAngleDegrees) ||
				!isfinite(hit.fHitLength) || !isfinite(hit.fHitHalfWidth) || !isfinite(hit.fPushRangeM) ||
				abs(hit.fPushRangeM) > 20.f || ((0.f == hit.fPushRangeM) != (0u == hit.iPushMs)) ||
				((0u != knockdown) != (0u != hit.iDownMs)))
			{
				m_strStatus = "Boss combat object hit row is invalid";
				return false;
			}

			const auto owner = m_BossCombatObjects.find(string(fields[2]));

			if (m_BossCombatObjects.end() == owner || owner->second.strEncounterId != string(fields[1]) ||
				hitIndex != owner->second.Hits.size() || hitIndex >= owner->second.iExpectedEventCount ||
				(Find_BootstrapField(owner->second.Hits, fields, 4u, &BOSS_COMBAT_OBJECT_HIT::strHitId) !=
				 owner->second.Hits.end()))
			{
				m_strStatus = "Boss combat object hit does not follow its owner";
				return false;
			}

			const uint64_t lastPulseMs =
				hit.iAtMs + static_cast<uint64_t>(hit.iRepeatCount - 1u) * hit.iRepeatIntervalMs;
			const bool fixedArea = BOSS_COMBAT_OBJECT_KIND::FIXED_AREA == owner->second.eKind;

			if (lastPulseMs >= owner->second.iLifeMs ||
				(fixedArea && BOSS_COMBAT_OBJECT_HIT_TRIGGER::TIMED != hit.eTrigger) ||
				(!fixedArea && (BOSS_COMBAT_OBJECT_HIT_TRIGGER::CONTACT != hit.eTrigger || 0u != hit.iAtMs)))
			{
				m_strStatus = "Boss combat object hit timing is invalid";
				return false;
			}

			const bool zeroAngleBox = 0.f == hit.fHitAngleDegrees && 0.f == hit.fHitLength && 0.f == hit.fHitHalfWidth;
			bool validShape = false;

			switch (hit.eHitShape)
			{
			case BOSS_PATTERN_HIT_SHAPE::CIRCLE:
				validShape = hit.fHitOuterRadius > 0.f && 0.f == hit.fHitInnerRadius && zeroAngleBox;
				break;
			case BOSS_PATTERN_HIT_SHAPE::RING:
				validShape = hit.fHitOuterRadius > hit.fHitInnerRadius && hit.fHitInnerRadius > 0.f && zeroAngleBox;
				break;
			case BOSS_PATTERN_HIT_SHAPE::CONE:
				validShape = hit.fHitAngleDegrees > 0.f && hit.fHitAngleDegrees <= 180.f && hit.fHitLength > 0.f &&
							 0.f == hit.fHitOuterRadius && 0.f == hit.fHitInnerRadius && 0.f == hit.fHitHalfWidth;
				break;
			case BOSS_PATTERN_HIT_SHAPE::BOX:
			case BOSS_PATTERN_HIT_SHAPE::CROSS:
			case BOSS_PATTERN_HIT_SHAPE::SIX_DIRECTIONS:
				validShape = hit.fHitLength > 0.f && hit.fHitHalfWidth > 0.f && 0.f == hit.fHitOuterRadius &&
							 0.f == hit.fHitInnerRadius && 0.f == hit.fHitAngleDegrees;
				break;
			case BOSS_PATTERN_HIT_SHAPE::NONE:
				break;
			}

			if (!validShape)
			{
				m_strStatus = "Boss combat object hit shape is invalid";
				return false;
			}

			hit.strHitId = fields[4];
			hit.strDamageProfileId = fields[15];
			hit.bKnockdown = 0u != knockdown;
			owner->second.Hits.push_back(move(hit));
		}
		// 판단 8. 표시 펄스는 전투 객체에 기록된 순서대로 추가한다. 소유 객체가 먼저 선언되지 않았거나 펄스 순번이 이어지지 않으면 해당 행을 받아들일 수 없다.
		else if (!fields.empty() && "BOSSCOMBATOBJECTPRESENTATION" == fields[0])
		{
			BOSS_COMBAT_OBJECT_PRESENTATION_PULSE pulse{};
			uint32_t pulseIndex = 0u;

			if (6u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], pulseIndex) || !IsStableId(fields[4]) || !ParseNumber(fields[5], pulse.iAtMs))
			{
				m_strStatus = "Boss combat object presentation row is invalid";
				return false;
			}

			const auto owner = m_BossCombatObjects.find(string(fields[2]));

			if (m_BossCombatObjects.end() == owner || owner->second.strEncounterId != string(fields[1]) ||
				pulseIndex != owner->second.PresentationPulses.size() ||
				owner->second.Hits.size() + pulseIndex >= owner->second.iExpectedEventCount ||
				pulse.iAtMs > owner->second.iLifeMs ||
				(Find_BootstrapField(owner->second.Hits, fields, 4u, &BOSS_COMBAT_OBJECT_HIT::strHitId) !=
				 owner->second.Hits.end()) ||
				(Find_BootstrapField(
					 owner->second.PresentationPulses,
					 fields,
					 4u,
					 &BOSS_COMBAT_OBJECT_PRESENTATION_PULSE::strPresentationEventId) !=
				 owner->second.PresentationPulses.end()))
			{
				m_strStatus = "Boss combat object presentation does not follow its owner";
				return false;
			}

			pulse.strPresentationEventId = fields[4];
			owner->second.PresentationPulses.push_back(move(pulse));
		}
		else if (!fields.empty() && "PATTERN" == fields[0])
		{
			BOSS_PATTERN_DEFINITION pattern{};

			// 판단 9. 게시본의 한 줄을 모두 읽은 뒤에만 소유 목록을 찾는다. 중복 ID는 앞서 읽은 패턴을 덮어쓰지 않는다.
			if (!Read_PatternDefinition(fields, pattern))
			{
				m_strStatus = "Boss pattern row is invalid";
				return false;
			}

			auto& patterns = m_BossPatterns[pattern.strEncounterId];

			if (Has_ConflictingPattern(patterns, pattern))
			{
				m_strStatus = "Duplicate boss pattern or action ID";
				return false;
			}

			patterns.push_back(move(pattern));
		}
		// 판단 10. 저작 도구 관리 표시는 선행 패턴 정의를 찾아 한 번만 설정한다. 누락된 인카운터·패턴을 새로 만들거나 같은 관리 표시를 재승인하지 않는다.
		else if (!fields.empty() && "PATTERNAUTHORINGMANAGED" == fields[0])
		{
			if (3u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]))
			{
				m_strStatus = "Boss managed pattern row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == owners)
			{
				m_strStatus = "Boss managed pattern encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owners->second.end() == owner || owner->bAuthoringMasterManaged)
			{
				m_strStatus = "Boss managed pattern is missing or duplicated";
				return false;
			}

			owner->bAuthoringMasterManaged = true;
		}
		else if (!fields.empty() && "PATTERNBOSS" == fields[0])
		{
			/* 앞서 읽은 쿠크 pattern을 실행할 boss archetype이다. 모든 BOSS 행을 읽은 뒤 boss 자체도 검증한다. */
			if (4u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]))
			{
				m_strStatus = "Boss pattern test boss row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == owners)
			{
				m_strStatus = "Boss pattern test boss encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owners->second.end() == owner ||
				owner->TestBossArchetypeIds.end() !=
					find(owner->TestBossArchetypeIds.begin(), owner->TestBossArchetypeIds.end(), fields[3]) ||
				owner->TestBossArchetypeIds.size() >= 8u)
			{
				m_strStatus = "Boss pattern test boss is missing, duplicated, or over capacity";
				return false;
			}

			owner->TestBossArchetypeIds.emplace_back(fields[3]);
		}
		else if (!fields.empty() && "PATTERNLOGIC" == fields[0])
		{
			/* 쿠크 판정 window의 행 순서가 저작 상자 순서다. 뒤따르는 outcome은 windowId로 연결한다. */
			BOSS_PATTERN_LOGIC_WINDOW window{};
			uint32_t windowIndex = 0u;

			// 판단 11. 공통 열을 후보에 모은다. 선택 열과 소유자까지 확인한 뒤에만 LogicWindows에 넣는다.
			if (!Read_LogicWindow(fields, windowIndex, window))
			{
				m_strStatus = "Boss pattern logic window row is invalid";
				return false;
			}

			if (fields.size() >= 21u &&
				(!ParseNumber(fields[20], window.fNormalYawOffsetDegrees) || !isfinite(window.fNormalYawOffsetDegrees)))
			{
				m_strStatus = "Boss shield normal offset is invalid";
				return false;
			}

			if (fields.size() >= 22u)
			{
				if (fields[21] != "0" && fields[21] != "1")
				{
					m_strStatus = "Boss Logic inside outcome is invalid";
					return false;
				}

				window.bInsideIsFail = fields[21] == "1";
			}

			// 판단 12. 오브젝트 겹침 창은 월드에서 어느 발생 개체와 어느 위치를 판정할지 추가로 지정한다. 다른 창의 필드 수를 그대로 허용하면 접촉 대상이 사라진다.
			if (BOSS_PATTERN_LOGIC_KIND::OBJECT_OVERLAP == window.eKind)
			{
				if (fields.size() != 26u || !IsStableId(fields[22]) || !ParseNumber(fields[23], window.fTargetWorldX) ||
					!isfinite(window.fTargetWorldX) || !ParseNumber(fields[24], window.fTargetWorldZ) ||
					!isfinite(window.fTargetWorldZ) || !ParseNumber(fields[25], window.fTargetRadiusM) ||
					!isfinite(window.fTargetRadiusM) || window.fTargetRadiusM < .01f ||
					window.fTargetRadiusM > 1000.f || abs(window.fTargetWorldX) > 100000.f ||
					abs(window.fTargetWorldZ) > 100000.f)
				{
					m_strStatus = "World Object overlap target is invalid";
					return false;
				}

				window.strTargetWorldInstanceId = string(fields[22]);
			}
			else if (fields.size() == 26u)
			{
				m_strStatus = "Only OBJECT_OVERLAP takes a target circle";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == owners)
			{
				m_strStatus = "Boss pattern logic window encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owners->second.end() == owner || owner->LogicWindows.size() != windowIndex ||
				// Publisher의 256개 판정 상한을 재검사한다. 행 번호와 런타임 index는 uint32_t로 유지한다.
				owner->LogicWindows.size() >= 256u ||
				(ranges::find(owner->LogicWindows, window.strWindowId, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId) !=
				 owner->LogicWindows.end()))
			{
				m_strStatus = "Boss pattern logic window owner is missing, out of order, or duplicated";
				return false;
			}

			owner->LogicWindows.push_back(move(window));
		}
		// 판단 13. 시선 정책은 지정된 인카운터·패턴 아래 이미 선언된 논리 창에 적용한다. 일치하는 창이 없거나 정책을 중복 지정하면 활성화하지 않는다.
		else if (!fields.empty() && "PATTERNLOGICGAZE" == fields[0])
		{
			if (fields.size() != 4u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]))
			{
				m_strStatus = "Gaze window policy row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Gaze window encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Gaze window pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end() || window->eKind != BOSS_PATTERN_LOGIC_KIND::GAZE_REAL_BOSS ||
				!window->bInsideIsFail || window->bGazeDuringWindow)
			{
				m_strStatus = "Gaze window policy requires one facing-is-fail gaze";
				return false;
			}

			window->bGazeDuringWindow = true;
		}
		// 판단 14. 취소 행은 특정 논리 창의 종료 동작을 바꾼다. 부모 패턴과 대상 창을 확인한 뒤에만 종료 시 취소하도록 표시한다.
		else if (!fields.empty() && "PATTERNLOGICCANCEL" == fields[0])
		{
			if (fields.size() != 4u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]))
			{
				m_strStatus = "Boss logic cancellation row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Boss logic cancellation encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end())
			{
				m_strStatus = "Boss logic cancellation pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(owner->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == owner->LogicWindows.end() || window->bCancelAtEnd)
			{
				m_strStatus = "Boss logic cancellation window is missing or duplicated";
				return false;
			}

			window->bCancelAtEnd = true;
		}
		// 판단 15. 접촉 창이 사용할 WORLD 소유자를 배치 occurrence ID로 연결한다. 부모가 없거나 이미 연결된 창이면 이번 행으로 소유자를 바꾸지 않는다.
		else if (!fields.empty() && "PATTERNLOGICWORLDOWNER" == fields[0])
		{
			if (fields.size() != 5u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!IsStableId(fields[4]))
			{
				m_strStatus = "Contact WORLD owner row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Contact WORLD owner encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Contact WORLD owner pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end() || !window->strOwnerWorldOccurrenceId.empty() ||
				(window->eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA &&
				 window->eKind != BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP))
			{
				m_strStatus = "Contact WORLD owner requires one contact window";
				return false;
			}

			window->strOwnerWorldOccurrenceId = fields[4];
		}
		// 판단 16. 반복 접촉 주기는 실시간 충돌 검사를 몇 ms마다 다시 할지 정한다. 지정된 패턴·창의 종류와 주기를 확인한 뒤 해당 창에만 기록한다.
		else if (!fields.empty() && "PATTERNLOGICTICK" == fields[0])
		{
			uint32_t interval = 0u;

			if (fields.size() != 5u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], interval) || !interval || interval > 600000u)
			{
				m_strStatus = "Collider tick interval is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Collider tick encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Collider tick pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end() ||
				(window->eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA &&
				 window->eKind != BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP) ||
				window->iRepeatIntervalMs || window->bRearmOnExit || window->bRepeatAfterKnockback)
			{
				m_strStatus = "Collider tick requires one ENTER_AREA or AREA_OVERLAP repeat policy";
				return false;
			}

			window->iRepeatIntervalMs = interval;
		}
		// 판단 17. 다시 진입했을 때와 넉백 이후에는 재발동 시점이 다르다. 승인된 정책 문자열을 두 상태로 구분해 같은 접촉을 매 틱 중복 처리하지 않도록 한다.
		else if (!fields.empty() && "PATTERNLOGICREARM" == fields[0])
		{
			if (fields.size() != 5u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				(fields[4] != "ON_REENTER" && fields[4] != "AFTER_KNOCKBACK"))
			{
				m_strStatus = "Boss logic rearm row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Boss logic rearm encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Boss logic rearm pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end() || window->eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA ||
				window->bRearmOnExit || window->bRepeatAfterKnockback || window->iRepeatIntervalMs)
			{
				m_strStatus = "Boss logic rearm needs one ENTER_AREA owner";
				return false;
			}

			window->bRearmOnExit = fields[4] == "ON_REENTER";
			window->bRepeatAfterKnockback = fields[4] == "AFTER_KNOCKBACK";
		}
		// 판단 18. 돌진 거리와 회전 보정은 이미 절대 이동이 있는 패턴과 함께 쓸 수 없다. 대상 창을 확인한 후 이 이동 방식의 변위만 저장한다.
		else if (!fields.empty() && "PATTERNLOGICCHARGE" == fields[0])
		{
			float distance = 0.f, yawOffset = 0.f;

			if ((fields.size() != 5u && fields.size() != 6u) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]) || !ParseNumber(fields[4], distance) || !isfinite(distance) || distance <= 0.f ||
				distance > 1000.f ||
				(fields.size() == 6u &&
				 (!ParseNumber(fields[5], yawOffset) || !isfinite(yawOffset) || abs(yawOffset) > 360.f)))
			{
				m_strStatus = "Boss charge row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Boss charge encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end() || pattern->BossMotion)
			{
				m_strStatus = "Boss charge pattern is missing or owns absolute motion";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end() || window->eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA ||
				window->fBossChargeDistanceM != 0.f)
			{
				m_strStatus = "Boss charge needs a unique ENTER_AREA window";
				return false;
			}

			for (const auto& other : pattern->LogicWindows)
			{
				if (other.fBossChargeDistanceM > 0.f && other.iStartMs < window->iStartMs + window->iDurationMs &&
					window->iStartMs < other.iStartMs + other.iDurationMs)
				{
					m_strStatus = "Boss charge windows overlap";
					return false;
				}
			}

			window->fBossChargeDistanceM = distance;
			window->fChargeYawOffsetDegrees = yawOffset;
		}
		// 판단 19. 플레이어를 붙잡아 두는 기믹은 어느 논리 발생 구간이 그 상태를 유지하는지 필요하다. 트리거를 찾은 뒤 hold occurrence ID를 연결한다.
		else if (!fields.empty() && "PATTERNLOGICHOLD" == fields[0])
		{
			if (fields.size() != 5u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!IsStableId(fields[4]))
			{
				m_strStatus = "Attachment hold reference row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Attachment hold encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Attachment hold pattern is missing";
				return false;
			}

			const auto trigger =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);
			const auto hold =
				Find_BootstrapField(pattern->LogicWindows, fields, 4u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (trigger == pattern->LogicWindows.end() || hold == pattern->LogicWindows.end() ||
				trigger->eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA ||
				hold->eKind != BOSS_PATTERN_LOGIC_KIND::ATTACHMENT_HOLD || !trigger->strHoldLogicOccurrenceId.empty() ||
				hold->iStartMs > trigger->iStartMs ||
				uint64_t(hold->iStartMs) + hold->iDurationMs < uint64_t(trigger->iStartMs) + trigger->iDurationMs)
			{
				m_strStatus = "Attachment hold must uniquely reference a containing Hold window in the same pattern";
				return false;
			}

			trigger->strHoldLogicOccurrenceId = fields[4];
		}
		// 판단 20. 판정 영역은 기준 좌표·형태와 순번으로 창에 속한다. 필드 조합과 대상 창의 종류를 확인한 뒤 해당 창의 영역 목록 끝에 추가한다.
		else if (!fields.empty() && "PATTERNLOGICREGION" == fields[0])
		{
			BOSS_LOGIC_REGION region{};
			uint32_t ordinal = 0u;

			if ((19u != fields.size() && 20u != fields.size() && 21u != fields.size() && 22u != fields.size()) ||
				!IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], ordinal) || ordinal >= 64u || !IsStableId(fields[5]))
			{
				m_strStatus = "Boss Logic region identity is invalid";
				return false;
			}

			region.strRegionId = string(fields[5]);

			if ("BOSS_CURRENT" == fields[6])
			{
				region.eAnchor = BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT;
			}
			else if ("BOSS_START" == fields[6])
			{
				region.eAnchor = BOSS_LOGIC_REGION_ANCHOR::BOSS_START;
			}
			else if ("BOSS_SPAWN" == fields[6])
			{
				region.eAnchor = BOSS_LOGIC_REGION_ANCHOR::BOSS_SPAWN;
			}
			else if ("WORLD" != fields[6])
			{
				m_strStatus = "Boss Logic region anchor is invalid";
				return false;
			}

			region.bReverseSector = "REVERSE_SECTOR" == fields[7];
			region.bSector = "SECTOR" == fields[7] || region.bReverseSector;
			region.bCylinder = "CYLINDER" == fields[7];
			region.bCircle = "CIRCLE" == fields[7] || region.bCylinder;

			if (!region.bSector && !region.bCircle && "BOX" != fields[7])
			{
				m_strStatus = "Boss Logic region shape is invalid";
				return false;
			}

			float* numbers[] = {
				&region.fCenterX,
				&region.fCenterY,
				&region.fCenterZ,
				&region.fYawDegrees,
				&region.fHalfX,
				&region.fHalfY,
				&region.fHalfZ,
				&region.fRadiusM,
				&region.fHalfAngleDegrees};

			for (size_t index = 0u; index < 9u; ++index)
			{
				if (!ParseNumber(fields[index + 8u], *numbers[index]) || !isfinite(*numbers[index]))
				{
					m_strStatus = "Boss Logic region geometry is invalid";
					return false;
				}
			}

			if (region.fHalfX <= 0.f || region.fHalfY <= 0.f || region.fHalfZ <= 0.f || region.fRadiusM <= 0.f ||
				(region.bReverseSector ? region.fHalfAngleDegrees < 0.f : region.fHalfAngleDegrees <= 0.f) ||
				region.fHalfAngleDegrees > 180.f)
			{
				m_strStatus = "Boss Logic region dimensions are invalid";
				return false;
			}

			if (fields.size() >= 21u &&
				(!region.bSector || !ParseNumber(fields[19], region.fRadiusXM) ||
				 !ParseNumber(fields[20], region.fRadiusZM) || !isfinite(region.fRadiusXM) ||
				 !isfinite(region.fRadiusZM) || region.fRadiusXM <= 0.f || region.fRadiusZM <= 0.f))
			{
				m_strStatus = "Boss Logic sector axes are invalid";
				return false;
			}

			if ((fields.size() == 20u || fields.size() == 22u) &&
				(!ParseNumber(fields.back(), region.fInnerRadiusM) || !isfinite(region.fInnerRadiusM) ||
				 region.fInnerRadiusM < 0.f || region.fInnerRadiusM >= region.fRadiusM ||
				 (region.fInnerRadiusM > 0.f &&
				  (region.bCylinder || (!region.bCircle && !region.bSector) || region.bReverseSector ||
				   (region.fRadiusXM > 0.f && (abs(region.fRadiusXM - region.fRadiusM) > .0001f ||
											   abs(region.fRadiusZM - region.fRadiusM) > .0001f))))))
			{
				m_strStatus = "Boss Logic inner radius requires an exact circular ring or annular sector";
				return false;
			}

			if ("NONE" != fields[17])
			{
				vector<LostArk::Shared::MECHANIC_CARD_SYMBOL> symbols;

				if (!ParseMechanicCardSymbols(fields[17], symbols) || symbols.size() != 1u)
				{
					m_strStatus = "Boss Logic region card suit is invalid";
					return false;
				}

				region.eCardSymbol = symbols.front();
			}

			if ("RED" == fields[18])
			{
				region.eCardColor = LostArk::Shared::MECHANIC_CARD_COLOR::RED;
			}
			else if ("BLACK" == fields[18])
			{
				region.eCardColor = LostArk::Shared::MECHANIC_CARD_COLOR::BLACK;
			}
			else if ("NONE" != fields[18])
			{
				m_strStatus = "Boss Logic region card color is invalid";
				return false;
			}

			if (("NONE" == fields[17]) != ("NONE" == fields[18]))
			{
				m_strStatus = "Boss Logic region card pair is incomplete";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Boss Logic region encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end())
			{
				m_strStatus = "Boss Logic region pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(owner->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == owner->LogicWindows.end() || window->CardRegions.size() != ordinal ||
				(ranges::find(window->CardRegions, region.strRegionId, &BOSS_LOGIC_REGION::strRegionId) !=
				 window->CardRegions.end()))
			{
				m_strStatus = "Boss Logic region window/order is invalid";
				return false;
			}

			if (window->eKind == BOSS_PATTERN_LOGIC_KIND::STAGGER_WINDOW &&
				(!region.bSector || region.bReverseSector || region.eAnchor != BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT ||
				 region.eCardSymbol != LostArk::Shared::MECHANIC_CARD_SYMBOL::NONE))
			{
				m_strStatus = "Shield reflection requires boss-pivot sector regions without card mapping";
				return false;
			}

			region.iMotionStartMs = window->iStartMs;
			region.iMotionDurationMs = window->iDurationMs;
			window->CardRegions.push_back(move(region));
		}
		// 판단 21. 보스 시작점을 따르는 판정 영역은 지정 시각의 위치를 고정할 수 있다. 영역 순번과 캡처 시점을 확인해 다른 영역의 기준점을 바꾸지 않는다.
		else if (!fields.empty() && "PATTERNLOGICREGIONCAPTURE" == fields[0])
		{
			uint32_t ordinal = 0u, captureStartMs = 0u;

			if (fields.size() != 6u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], ordinal) || !ParseNumber(fields[5], captureStartMs))
			{
				m_strStatus = "Collider anchor capture identity or time is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Collider capture encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Collider capture pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end() || ordinal >= window->CardRegions.size() ||
				captureStartMs > window->iStartMs)
			{
				m_strStatus = "Collider capture must precede its owning window";
				return false;
			}

			auto& region = window->CardRegions[ordinal];

			if (region.eAnchor != BOSS_LOGIC_REGION_ANCHOR::BOSS_START || region.iAnchorCaptureStartMs != 0xffffffffu)
			{
				m_strStatus = "Collider capture requires one fixed boss anchor";
				return false;
			}

			region.iAnchorCaptureStartMs = captureStartMs;
		}
		// 판단 22. 영역 이동 행은 앞선 창·영역 순번이 지정한 도형 하나에 적용된다. 맞는 대상과 이동 수치가 없으면 새 영역으로 간주하지 않는다.
		else if (!fields.empty() && "PATTERNLOGICREGIONMOTION" == fields[0])
		{
			uint32_t ordinal = 0u;

			if (fields.size() != 11u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], ordinal))
			{
				m_strStatus = "Collider motion identity is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Collider motion encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Collider motion pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end() || ordinal >= window->CardRegions.size() ||
				(window->eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA &&
				 window->eKind != BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP &&
				 window->eKind != BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT &&
				 window->eKind != BOSS_PATTERN_LOGIC_KIND::OBJECT_OVERLAP))
			{
				m_strStatus = "Collider motion requires an overlap region";
				return false;
			}

			auto& region = window->CardRegions[ordinal];

			if (region.bLinearMotion)
			{
				m_strStatus = "Collider motion is duplicated";
				return false;
			}

			for (size_t axis = 0; axis < 3u; ++axis)
			{
				if (!ParseNumber(fields[5u + axis], region.EndPositionOffset[axis]) ||
					!isfinite(region.EndPositionOffset[axis]) || abs(region.EndPositionOffset[axis]) > 200000.f ||
					!ParseNumber(fields[8u + axis], region.EndScale[axis]) || !isfinite(region.EndScale[axis]) ||
					region.EndScale[axis] <= 0.f || region.EndScale[axis] > 10000000.f)
				{
					m_strStatus = "Collider end position or size is invalid";
					return false;
				}
			}

			if ((region.bCircle || region.fInnerRadiusM > 0.f) && abs(region.EndScale[0] - region.EndScale[2]) > .0001f)
			{
				m_strStatus = "Hollow Collider motion needs equal X/Z scale";
				return false;
			}

			region.bLinearMotion = true;
			region.iMotionStartMs = window->iStartMs;
			region.iMotionDurationMs = window->iDurationMs;
		}
		// 판단 23. WORLD 행은 트랙의 기본 시간과 변환을 만들고 WORLDKEY 행은 그 트랙의 시각별 표본을 추가한다. 같은 구간이어도 두 형식을 필드 수부터 나누어 해석한다.
		else if (
			!fields.empty() && ("PATTERNLOGICREGIONWORLD" == fields[0] || "PATTERNLOGICREGIONWORLDKEY" == fields[0]))
		{
			const bool isKey = "PATTERNLOGICREGIONWORLDKEY" == fields[0];

			if (isKey ? (fields.size() != 16u && fields.size() != 19u) : fields.size() != 17u)
			{
				m_strStatus = "Boss Logic WORLD row width is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Boss Logic WORLD encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end())
			{
				m_strStatus = "Boss Logic WORLD pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(owner->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == owner->LogicWindows.end() || (BOSS_PATTERN_LOGIC_KIND::ENTER_AREA != window->eKind &&
														BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP != window->eKind &&
														BOSS_PATTERN_LOGIC_KIND::OBJECT_OVERLAP != window->eKind &&
														BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT != window->eKind))
			{
				m_strStatus = "Boss Logic WORLD Trigger window is missing";
				return false;
			}

			const auto region = Find_BootstrapField(window->CardRegions, fields, 4u, &BOSS_LOGIC_REGION::strRegionId);

			if (region == window->CardRegions.end() || (BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT == region->eAnchor &&
														window->eKind != BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT &&
														window->eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA &&
														window->eKind != BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP))
			{
				m_strStatus =
					"Boss Logic WORLD region is missing or uses a bone track outside Object Contact / Enter Area";
				return false;
			}

			auto& track = region->WorldTrack;

			// 판단 23-1. 기본 트랙 행은 한 번만 받아 시간 구간·보간 방식·기준 변환을 정한다. 이미 설정된 기준을 나중 키처럼 덮어쓰지 않는다.
			if (!isKey)
			{
				uint32_t smooth = 0u;

				if (track.bEnabled || !ParseNumber(fields[5], track.iStartMs) ||
					!ParseNumber(fields[6], track.iStartDelayMs) || !ParseNumber(fields[7], track.iDurationMs) ||
					track.iDurationMs == 0u || !ParseNumber(fields[8], track.fPlaybackSpeed) ||
					!isfinite(track.fPlaybackSpeed) || track.fPlaybackSpeed <= 0.f || !ParseNumber(fields[9], smooth) ||
					smooth > 1u)
				{
					m_strStatus = "Boss Logic WORLD clock is invalid";
					return false;
				}

				float* numbers[] = {
					&track.fBaselineX,
					&track.fBaselineY,
					&track.fBaselineZ,
					&track.fBaselineYawDegrees,
					&track.fBaselineScaleX,
					&track.fBaselineScaleY,
					&track.fBaselineScaleZ};

				for (size_t index = 0u; index < 7u; ++index)
				{
					if (!ParseNumber(fields[index + 10u], *numbers[index]) || !isfinite(*numbers[index]))
					{
						m_strStatus = "Boss Logic WORLD baseline is invalid";
						return false;
					}
				}

				if (track.fBaselineScaleX <= 0.f || track.fBaselineScaleY <= 0.f || track.fBaselineScaleZ <= 0.f ||
					((region->bCircle || region->bSector) &&
					 fabs(track.fBaselineScaleX - track.fBaselineScaleZ) > 0.0001f))
				{
					m_strStatus = "Boss Logic WORLD baseline scale is invalid";
					return false;
				}

				track.bEnabled = true;
				track.bSmoothStep = 1u == smooth;
			}
			else
			{
				BOSS_LOGIC_WORLD_TRANSFORM_KEY key{};
				uint32_t ordinal = 0u, visible = 0u;

				if (!track.bEnabled || !ParseNumber(fields[5], ordinal) || ordinal != track.Keys.size() ||
					ordinal >= 4096u || !ParseNumber(fields[6], key.iTimeMs) || key.iTimeMs > track.iDurationMs ||
					(!track.Keys.empty() && track.Keys.back().iTimeMs >= key.iTimeMs) ||
					!ParseNumber(fields[15], visible) || visible > 1u)
				{
					m_strStatus = "Boss Logic WORLD key clock/order is invalid";
					return false;
				}

				float* numbers[] = {
					&key.fOffsetX,
					&key.fOffsetY,
					&key.fOffsetZ,
					&key.fRotationY,
					&key.fRotationW,
					&key.fScaleX,
					&key.fScaleY,
					&key.fScaleZ};

				for (size_t index = 0u; index < 8u; ++index)
				{
					if (!ParseNumber(fields[index + 7u], *numbers[index]) || !isfinite(*numbers[index]))
					{
						m_strStatus = "Boss Logic WORLD key transform is invalid";
						return false;
					}
				}

				if (key.fScaleX < 0.f || key.fScaleY < 0.f || key.fScaleZ < 0.f ||
					((region->bCircle || region->bSector) && fabs(key.fScaleX - key.fScaleZ) > 0.0001f) ||
					fabs(key.fRotationY * key.fRotationY + key.fRotationW * key.fRotationW - 1.f) > 0.001f)
				{
					m_strStatus = "Boss Logic WORLD key scale/quaternion is invalid";
					return false;
				}

				key.bHasGripPosition = fields.size() == 19u;

				// 판단 23-2. 손잡이 위치가 있는 키만 뒤의 XYZ를 추가로 읽는다. 각 성분은 유한한 월드 미터여야 하므로 한 축이라도 잘못되면 부착 위치를 승인하지 않는다.
				if (key.bHasGripPosition)
				{
					for (size_t axis = 0; axis < 3u; ++axis)
					{
						if (!ParseNumber(fields[16u + axis], key.GripPosition[axis]) ||
							!isfinite(key.GripPosition[axis]) || abs(key.GripPosition[axis]) > 100000.f)
						{
							m_strStatus = "Hook grip position must be finite world metres.";
							return false;
						}
					}
				}

				if (!track.Keys.empty() && track.Keys.front().bHasGripPosition != key.bHasGripPosition)
				{
					m_strStatus = "Hook grip positions must be present on every WORLD key.";
					return false;
				}

				key.bVisible = 1u == visible;
				track.Keys.push_back(key);
			}
		}
		// 판단 24. 완료 수 창은 다른 패턴들의 완료를 모아 연쇄를 끝낸다. 자기 자신과 중복 대상을 제외하고 요구 개수가 실제 목록 범위에 들 때만 연결한다.
		else if (!fields.empty() && "PATTERNLOGICCHAIN" == fields[0])
		{
			uint32_t count = 0u;

			if (fields.size() < 6u || fields.size() > 21u || !ParseNumber(fields[4], count) || count < 1u ||
				count > fields.size() - 5u)
			{
				m_strStatus = "Pattern completion chain count is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Pattern chain encounter missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Pattern chain owner missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end() ||
				window->eKind != BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT || !window->PatternIds.empty())
			{
				m_strStatus = "Pattern chain window missing or duplicated";
				return false;
			}

			for (size_t i = 5u; i < fields.size(); ++i)
			{
				if (!IsStableId(fields[i]) || fields[i] == pattern->strPatternId ||
					find(window->PatternIds.begin(), window->PatternIds.end(), fields[i]) != window->PatternIds.end())
				{
					m_strStatus = "Pattern chain candidate is invalid or duplicated";
					return false;
				}

				window->PatternIds.emplace_back(fields[i]);
			}

			window->iCompletionCount = count;
		}
		else if (!fields.empty() && "PATTERNLOGICOUTCOME" == fields[0])
		{
			BOSS_PATTERN_LOGIC_RESULT result{};
			uint32_t ordinal = 0u;

			if ((10u != fields.size() && 11u != fields.size() && 12u != fields.size() && 14u != fields.size()) ||
				!IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				("SUCCESS" != fields[4] && "FAIL" != fields[4] && "TIMEOUT" != fields[4]) ||
				!ParseNumber(fields[5], ordinal) || ordinal > 3u ||
				!ParseBossPatternLogicResultKind(fields[6], result.eKind) ||
				BOSS_PATTERN_LOGIC_RESULT_KIND::NONE == result.eKind || !ParseNumber(fields[7], result.iPercent) ||
				result.iPercent > 100u ||
				(result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE && result.iPercent == 0u) ||
				!ParseNumber(fields[8], result.iDurationMs) || ("-" != fields[9] && !IsStableId(fields[9])))
			{
				m_strStatus = "Boss pattern logic outcome row is invalid";
				return false;
			}

			// 판단 25. 전멸 결과는 별도 수치나 대상 ID 없이 방 전체를 뜻한다. 잘못된 행은 catalog commit 전에 거절한다.
			if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE &&
				(fields.size() != 10u || result.iPercent || result.iDurationMs || fields[9] != "-"))
			{
				m_strStatus = "Raid wipe accepts no percent, duration or target";
				return false;
			}

			// 판단 26. 플레이어 포획은 왼손에 대한 전방·위·오른쪽 거리를 요구한다. 피해율·지속시간 같은 다른 결과 필드가 함께 들어오거나 부착 범위를 벗어나면 거절한다.
			if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::CAPTURE_PLAYER)
			{
				if (fields.size() != 14u || fields[10] != "BOSS_LEFT_HAND" || result.iPercent || result.iDurationMs ||
					!ParseNumber(fields[11], result.GripLocalOffset[0]) ||
					!ParseNumber(fields[12], result.GripLocalOffset[1]) ||
					!ParseNumber(fields[13], result.GripLocalOffset[2]) ||
					any_of(result.GripLocalOffset.begin(), result.GripLocalOffset.end(), Is_InvalidGripOffset))
				{
					m_strStatus = "Capture result requires BOSS_LEFT_HAND and bounded forward/up/right grip";
					return false;
				}

				result.eAttachmentSlot = LostArk::Shared::PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND;
			}
			else if (fields.size() == 14u)
			{
				m_strStatus = "Only capture results carry an attachment slot and grip";
				return false;
			}

			if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE)
			{
				if (fields.size() != 11u || result.iPercent || result.iDurationMs || fields[9] != "-" ||
					!ParseNumber(fields[10], result.iDamageAmount) || !result.iDamageAmount ||
					result.iDamageAmount > 1000000000u)
				{
					m_strStatus = "Fixed damage requires 1..1000000000 HP and no percent/duration/target";
					return false;
				}
			}
			else if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::PLAYER_INVULNERABILITY)
			{
				if (fields.size() != 10u || result.iPercent || !result.iDurationMs || result.iDurationMs > 600000u ||
					fields[9] != "-")
				{
					m_strStatus = "Player invulnerability requires only a bounded duration";
					return false;
				}
			}
			else if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FEAR)
			{
				if (fields.size() != 11u || !IsStableId(fields[10]) || result.iDurationMs == 0u ||
					result.iDurationMs > 600000u || result.iPercent != 0u)
				{
					m_strStatus = "Fear outcome needs a bounded duration and stable presentation ID";
					return false;
				}

				result.strFearPresentationId = fields[10];
			}
			else if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER && fields.size() == 11u)
			{
				// 선택적 11번째 필드는 저작 Mario stage다. 10필드 행은 현재 room의 stage counter를 사용한다.
				uint32_t stage = 0u;

				if (!ParseNumber(fields[10], stage) || stage < 1u || stage > 4u || result.iPercent ||
					result.iDurationMs)
				{
					m_strStatus = "Mario entry stage must be 1..4 without percent or duration";
					return false;
				}

				result.iMarioEntryStage = static_cast<uint8_t>(stage);
			}
			else if (fields.size() == 11u)
			{
				m_strStatus = "Only fear carries a presentation ID and only Mario entry carries a stage";
				return false;
			}

			result.strPatternId = "-" == fields[9] ? "" : string(fields[9]);

			if (12u == fields.size())
			{
				result.strTargetWorldInstanceId = "-" == fields[10] ? "" : string(fields[10]);
				result.strMotionInstanceId = "-" == fields[11] ? "" : string(fields[11]);
			}

			const bool worldMotion = BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_WORLD_OBJECT_MOTION == result.eKind;

			if ((worldMotion &&
				 (!IsStableId(result.strTargetWorldInstanceId) || !IsStableId(result.strMotionInstanceId) ||
				  result.iPercent != 0u || result.iDurationMs != 0u || !result.strPatternId.empty())) ||
				(!worldMotion && (!result.strTargetWorldInstanceId.empty() || !result.strMotionInstanceId.empty())))
			{
				m_strStatus = "Boss pattern world-object motion outcome IDs are invalid";
				return false;
			}

			if (result.eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER &&
				(BOSS_PATTERN_LOGIC_RESULT_KIND::FOLLOWUP_PATTERN == result.eKind) != !result.strPatternId.empty())
			{
				m_strStatus = "Boss pattern logic outcome follow-up target is inconsistent";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == owners)
			{
				m_strStatus = "Boss pattern logic outcome encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owners->second.end() == owner)
			{
				m_strStatus = "Boss pattern logic outcome has no pattern owner";
				return false;
			}

			const auto window =
				Find_BootstrapField(owner->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (owner->LogicWindows.end() == window)
			{
				m_strStatus = "Boss pattern logic outcome has no window owner";
				return false;
			}

			if (window->eKind == BOSS_PATTERN_LOGIC_KIND::ATTACHMENT_HOLD ||
				(result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::CAPTURE_PLAYER &&
				 (window->eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA || fields[4] != "SUCCESS")))
			{
				m_strStatus = "Capture belongs to ENTER_AREA Success; Hold has no outcomes";
				return false;
			}

			if (window->eKind == BOSS_PATTERN_LOGIC_KIND::OBJECT_OVERLAP &&
				(!worldMotion || result.strTargetWorldInstanceId != window->strTargetWorldInstanceId))
			{
				m_strStatus = "OBJECT_OVERLAP Result must apply a motion to the same target World Object";
				return false;
			}

			if ((BOSS_PATTERN_LOGIC_RESULT_KIND::GRAB_TO_WORLD_OBJECT == result.eKind) &&
				(window->eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA || fields[4] != "SUCCESS" || result.iPercent ||
				 result.iDurationMs))
			{
				m_strStatus = "A world-object grab only answers an ENTER_AREA success and carries no value";
				return false;
			}

			const bool contactResult =
				result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_CONTACT_WORLD_OBJECT_MOTION ||
				result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::COMPLETE_LOGIC_WINDOW;

			if ((contactResult && (window->eKind != BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT || fields[4] != "SUCCESS" ||
								   result.iPercent || result.iDurationMs)) ||
				(window->eKind == BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT && !contactResult))
			{
				m_strStatus = "Object contact only accepts contact motions and completion signals in Success";
				return false;
			}

			vector<BOSS_PATTERN_LOGIC_RESULT>& slot =
				"SUCCESS" == fields[4] ? window->OnSuccess : ("FAIL" == fields[4] ? window->OnFail : window->OnTimeout);

			if (slot.size() != ordinal || slot.size() >= 4u)
			{
				m_strStatus = "Boss pattern logic outcome ordinal is out of order or over capacity";
				return false;
			}

			slot.push_back(move(result));
		}
		else if (!fields.empty() && "PATTERNLOGICPUSH" == fields[0])
		{
			uint32_t ordinal = 0u, pushMs = 0u;
			float rangeM = 0.f, heightM = 0.f;

			if (fields.size() == 14u &&
				(!ParseNumber(fields[13], heightM) || !isfinite(heightM) || heightM < 0.f || heightM > 100.f))
			{
				m_strStatus = "Ballistic height is invalid";
				return false;
			}

			const bool ballistic = fields.size() >= 13u && fields[12] == "1";

			// 판단 27. 허용된 열 개수와 세 ID를 먼저 보고 확장 열이 있을 때만 밀침 방향과 두 플래그를 확인한다. 결과는 성공·실패·시간초과, 순번은 0~3만 허용한다.
			//   거리와 높이가 함께 0일 수 없다. 일반 밀침과 포물선은 거리·시간 상한이 다르고 높이 이동은 포물선만 사용한다.
			//   포물선은 최소 100ms와 올바른 옵션 플래그도 필요하다. 조합이 틀리면 밀침을 예약할 단계 행동으로 만들지 않는다.
			if ((fields.size() != 8u && fields.size() != 9u && fields.size() != 11u && fields.size() != 12u &&
				 fields.size() != 13u && fields.size() != 14u) ||
				!IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				(fields.size() >= 9u && fields[8] != "AWAY_FROM_BOSS" && fields[8] != "BOSS_FORWARD" &&
				 fields[8] != "AWAY_FROM_CONTACT") ||
				(fields.size() >= 11u &&
				 ((fields[9] != "0" && fields[9] != "1") || (fields[10] != "0" && fields[10] != "1"))) ||
				(fields[4] != "SUCCESS" && fields[4] != "FAIL" && fields[4] != "TIMEOUT") ||
				!ParseNumber(fields[5], ordinal) || ordinal > 3u || !ParseNumber(fields[6], rangeM) ||
				!isfinite(rangeM) || rangeM < 0.f || (rangeM == 0.f && heightM == 0.f) ||
				rangeM > (ballistic ? 100.f : 20.f) || !ParseNumber(fields[7], pushMs) || pushMs == 0u ||
				pushMs > (ballistic ? 5000u : 600000u) ||
				(fields.size() >= 13u && fields[12] != "0" && fields[12] != "1") || (heightM > 0.f && !ballistic) ||
				(ballistic && pushMs < 100u))
			{
				m_strStatus = "Boss logic push requires paired bounded range and duration";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Boss logic push encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Boss logic push pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end())
			{
				m_strStatus = "Boss logic push window is missing";
				return false;
			}

			auto& outcomes =
				fields[4] == "SUCCESS" ? window->OnSuccess : (fields[4] == "FAIL" ? window->OnFail : window->OnTimeout);

			if (ordinal >= outcomes.size() ||
				(outcomes[ordinal].eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE &&
				 outcomes[ordinal].eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE) ||
				outcomes[ordinal].fPushRangeM != 0.f || outcomes[ordinal].iPushMs != 0u)
			{
				m_strStatus = "Boss logic push needs one max-HP damage outcome";
				return false;
			}

			outcomes[ordinal].fPushRangeM = rangeM;
			outcomes[ordinal].iPushMs = pushMs;
			outcomes[ordinal].bPushBallistic = ballistic;
			outcomes[ordinal].fPushHeightM = heightM;

			if (fields.size() >= 9u && fields[8] == "AWAY_FROM_CONTACT")
			{
				outcomes[ordinal].ePushDirection = BOSS_LOGIC_PUSH_DIRECTION::AWAY_FROM_CONTACT;
			}

			if (fields.size() >= 9u && fields[8] == "BOSS_FORWARD")
			{
				outcomes[ordinal].ePushDirection = BOSS_LOGIC_PUSH_DIRECTION::BOSS_FORWARD;
			}

			if (fields.size() >= 11u)
			{
				outcomes[ordinal].bForcePush = fields[9] == "1";
				outcomes[ordinal].bPushCanLeaveArena = fields[10] == "1";
			}

			if (fields.size() >= 12u && (!ParseNumber(fields[11], outcomes[ordinal].fPushYawOffsetDegrees) ||
										 !isfinite(outcomes[ordinal].fPushYawOffsetDegrees) ||
										 abs(outcomes[ordinal].fPushYawOffsetDegrees) > 360.f ||
										 (outcomes[ordinal].fPushYawOffsetDegrees != 0.f &&
										  outcomes[ordinal].ePushDirection != BOSS_LOGIC_PUSH_DIRECTION::BOSS_FORWARD)))
			{
				m_strStatus = "Boss logic push yaw offset requires bounded BOSS_FORWARD push";
				return false;
			}
		}
		// 판단 28. 접촉 창의 대상·그룹 정의와 결과별 월드 동작 매핑은 같은 발생 ID를 참조한다. 행 종류를 먼저 가려 대상 목록과 실행 결과를 서로 다른 위치에 보관한다.
		else if (
			!fields.empty() && (fields[0] == "PATTERNLOGICCONTACTTARGET" || fields[0] == "PATTERNLOGICCONTACTGROUP" ||
								fields[0] == "PATTERNLOGICCONTACTMOTION" || fields[0] == "PATTERNLOGICSIGNAL"))
		{
			const bool targetRow = fields[0] == "PATTERNLOGICCONTACTTARGET";
			const bool groupRow = fields[0] == "PATTERNLOGICCONTACTGROUP";
			const bool motionRow = fields[0] == "PATTERNLOGICCONTACTMOTION";

			if (fields.size() != (targetRow  ? 9u
								  : groupRow ? 6u
											 : 8u) ||
				!IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]))
			{
				m_strStatus = "Object contact row width or owner identity is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Object contact encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Object contact pattern is missing";
				return false;
			}

			const auto window =
				Find_BootstrapField(pattern->LogicWindows, fields, 3u, &BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

			if (window == pattern->LogicWindows.end() || window->eKind != BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT)
			{
				m_strStatus = "Object contact window is missing or has the wrong kind";
				return false;
			}

			// 판단 28-1. 접촉 대상 행은 원형 판정과 월드 발생 ID를 함께 추가한다. 잘못된 ID나 허용 수를 넘긴 대상은 근처에 있어도 창의 판정에 포함할 수 없다.
			if (targetRow)
			{
				BOSS_LOGIC_CONTACT_TARGET target;

				if (!IsStableId(fields[4]) || !IsStableId(fields[5]) || window->ContactTargets.size() >= 64u ||
					!ParseNumber(fields[6], target.fWorldX) || !isfinite(target.fWorldX) ||
					fabs(target.fWorldX) > 100000.f || !ParseNumber(fields[7], target.fWorldZ) ||
					!isfinite(target.fWorldZ) || fabs(target.fWorldZ) > 100000.f ||
					!ParseNumber(fields[8], target.fRadiusM) || !isfinite(target.fRadiusM) || target.fRadiusM < .01f ||
					target.fRadiusM > 1000.f ||
					(Find_BootstrapField(
						 window->ContactTargets,
						 fields,
						 4u,
						 &BOSS_LOGIC_CONTACT_TARGET::strWorldOccurrenceId) != window->ContactTargets.end()))
				{
					m_strStatus = "Object contact target identity or circle is invalid";
					return false;
				}

				target.strWorldOccurrenceId = fields[4];
				target.strWorldInstanceId = fields[5];
				window->ContactTargets.push_back(move(target));
			}
			// 판단 28-2. 접촉 그룹의 우선순위는 창 전체에 한 번만 지정한다. 그룹 생략 표기는 빈 ID로 옮기고 이미 설정한 그룹을 뒤 행으로 덮어쓰지 않는다.
			else if (groupRow)
			{
				if (window->bHasContactGroup || (fields[4] != "-" && !IsStableId(fields[4])) ||
					!ParseNumber(fields[5], window->iContactPriority) || window->iContactPriority > 1000u)
				{
					m_strStatus = "Object contact group or priority is invalid";
					return false;
				}

				window->strContactGroupId = fields[4] == "-" ? "" : string(fields[4]);
				window->bHasContactGroup = true;
			}
			else
			{
				uint32_t ordinal = 0u;

				if (fields[4] != "SUCCESS" || !ParseNumber(fields[5], ordinal) || ordinal >= window->OnSuccess.size())
				{
					m_strStatus = "Object contact result slot or ordinal is invalid";
					return false;
				}

				auto& result = window->OnSuccess[ordinal];

				// 판단 28-3. 월드 오브젝트 동작 매핑은 그 동작을 재생하는 종류의 결과에만 붙는다. 같은 대상·동작을 다시 등록하지 않도록 기존 목록도 검사한다.
				if (motionRow)
				{
					if (result.eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_CONTACT_WORLD_OBJECT_MOTION ||
						!IsStableId(fields[6]) || !IsStableId(fields[7]) || result.ContactMotions.size() >= 64u ||
						(Find_BootstrapField(
							 result.ContactMotions,
							 fields,
							 6u,
							 &BOSS_LOGIC_CONTACT_MOTION::strTargetWorldOccurrenceId) != result.ContactMotions.end()))
					{
						m_strStatus = "Object contact motion mapping is invalid or duplicated";
						return false;
					}

					result.ContactMotions.push_back({string(fields[6]), string(fields[7])});
				}
				else
				{
					if (result.eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::COMPLETE_LOGIC_WINDOW ||
						!result.strTargetLogicOccurrenceId.empty() || !IsStableId(fields[6]) ||
						(fields[7] != "-" && !IsStableId(fields[7])))
					{
						m_strStatus = "Object contact completion signal is invalid or duplicated";
						return false;
					}

					result.strTargetLogicOccurrenceId = fields[6];
					result.strContactTargetWorldOccurrenceId = fields[7] == "-" ? "" : string(fields[7]);
				}
			}
		}
		// 판단 29. 교차 방향 패턴은 네 방향을 서로 다른 자식 패턴으로 구별한다. 방향별 ID와 지속시간을 검증한 뒤 부모 기믹에 연결한다.
		else if (!fields.empty() && "PATTERNCROSSDIRECTION" == fields[0])
		{
			BOSS_PATTERN_MECHANIC_TRIGGER trigger{};
			trigger.eKind = BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CROSS_DIRECTION_CLONES;

			if ((fields.size() != 11u && fields.size() != 12u) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]) || !ParseNumber(fields[4], trigger.iStartMs) ||
				!ParseNumber(fields[5], trigger.iDurationMs) || trigger.iDurationMs == 0u ||
				trigger.iDurationMs > 600000u || !IsStableId(fields[10]))
			{
				m_strStatus = "Cross direction row has invalid identity or duration";
				return false;
			}

			trigger.strTriggerId = fields[3];
			trigger.strCloneEndStageId = fields[10];

			for (size_t index = 6u; index < 10u; ++index)
			{
				if (!IsStableId(fields[index]) || fields[index] == fields[2] ||
					find(trigger.DirectionPatternIds.begin(), trigger.DirectionPatternIds.end(), fields[index]) !=
						trigger.DirectionPatternIds.end())
				{
					m_strStatus = "Cross direction references must be four distinct child Patterns";
					return false;
				}

				trigger.DirectionPatternIds.emplace_back(fields[index]);
			}

			// 판단 29-1. 실제 패턴을 따로 지정한 형식이면 그 ID가 이미 열거한 네 방향 중 하나여야 한다. 후보 목록에 없는 다섯 번째 패턴은 선택할 수 없다.
			if (fields.size() == 12u)
			{
				if (!IsStableId(fields[11]) ||
					find(trigger.DirectionPatternIds.begin(), trigger.DirectionPatternIds.end(), fields[11]) ==
						trigger.DirectionPatternIds.end())
				{
					m_strStatus = "Cross direction real Pattern must be one of its four candidates";
					return false;
				}

				trigger.strRealPatternId = fields[11];
			}

			const auto encounter = m_BossPatterns.find(string(fields[1]));

			if (encounter == m_BossPatterns.end())
			{
				m_strStatus = "Cross direction encounter is missing";
				return false;
			}

			const auto parent =
				Find_BootstrapField(encounter->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (parent == encounter->second.end() || parent->MechanicTriggers.size() >= 64u ||
				(ranges::find(
					 parent->MechanicTriggers,
					 trigger.strTriggerId,
					 &BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId) != parent->MechanicTriggers.end()))
			{
				m_strStatus = "Cross direction parent or occurrence is missing or duplicated";
				return false;
			}

			parent->MechanicTriggers.push_back(move(trigger));
		}
		else if (!fields.empty() && "PATTERNMECHANICTRIGGER" == fields[0])
		{
			BOSS_PATTERN_MECHANIC_TRIGGER trigger{};
			uint32_t mode = 0u;

			if ((16u != fields.size() && 17u != fields.size() && 20u != fields.size() && 25u != fields.size()) ||
				!IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[5], trigger.iStartMs) || !ParseNumber(fields[6], trigger.iDurationMs) ||
				0u == trigger.iDurationMs || !ParseNumber(fields[7], mode) ||
				mode >= static_cast<uint32_t>(LostArk::Shared::KOUKU_HUD_MODE::END) ||
				!ParseNumber(fields[8], trigger.fTeleportX) || !isfinite(trigger.fTeleportX) ||
				!ParseNumber(fields[9], trigger.fTeleportY) || !isfinite(trigger.fTeleportY) ||
				!ParseNumber(fields[10], trigger.fTeleportZ) || !isfinite(trigger.fTeleportZ) || fields[15] != "1")
			{
				m_strStatus = "KoukuSaydon mechanic trigger row is invalid";
				return false;
			}

			if (fields.size() >= 17u && (!ParseNumber(fields[16], trigger.fFaceCenterYawOffsetDegrees) ||
										 !isfinite(trigger.fFaceCenterYawOffsetDegrees)))
			{
				m_strStatus = "KoukuSaydon face-center offset is invalid";
				return false;
			}

			if (fields.size() >= 20u &&
				(!ParseNumber(fields[17], trigger.iCountPerPlayer) ||
				 !ParseNumber(fields[18], trigger.fPlayerEffectRadiusM) || !isfinite(trigger.fPlayerEffectRadiusM) ||
				 !ParseNumber(fields[19], trigger.iEffectLifetimeMs)))
			{
				m_strStatus = "KoukuSaydon player effect values are invalid";
				return false;
			}

			if (25u == fields.size())
			{
				// 판단 30. 경기장에 추가할 난수 위치 수를 읽어 32개로 제한한 뒤 반경·높이 허용값·최소 간격이 유한한지, 마지막 플래그가 0 또는 1인지 본다.
				//   세 길이의 상한은 각각 100·10·20m다. 위치가 있으면 셋 다 양수, 없으면 모두 0이어야 한다. 수치 파싱이나 조합 검사에 실패하면 이 배치를 거절한다.
				if (!ParseNumber(fields[20], trigger.iArenaRandomCount) || trigger.iArenaRandomCount > 32u ||
					!ParseNumber(fields[21], trigger.fArenaRandomRadiusM) || !isfinite(trigger.fArenaRandomRadiusM) ||
					!ParseNumber(fields[22], trigger.fArenaHeightToleranceM) ||
					!isfinite(trigger.fArenaHeightToleranceM) ||
					!ParseNumber(fields[23], trigger.fArenaMinimumSpacingM) ||
					!isfinite(trigger.fArenaMinimumSpacingM) || (fields[24] != "0" && fields[24] != "1") ||
					trigger.fArenaRandomRadiusM < 0.f || trigger.fArenaRandomRadiusM > 100.f ||
					trigger.fArenaHeightToleranceM < 0.f || trigger.fArenaHeightToleranceM > 10.f ||
					trigger.fArenaMinimumSpacingM < 0.f || trigger.fArenaMinimumSpacingM > 20.f ||
					(trigger.iArenaRandomCount > 0u &&
					 (trigger.fArenaRandomRadiusM <= 0.f || trigger.fArenaHeightToleranceM <= 0.f ||
					  trigger.fArenaMinimumSpacingM <= 0.f)) ||
					(trigger.iArenaRandomCount == 0u &&
					 (trigger.fArenaRandomRadiusM != 0.f || trigger.fArenaHeightToleranceM != 0.f ||
					  trigger.fArenaMinimumSpacingM != 0.f)))
				{
					m_strStatus = "KoukuSaydon arena random layout is invalid";
					return false;
				}

				trigger.bRandomPlayerOnly = fields[24] == "1";

				if (trigger.bRandomPlayerOnly && (trigger.iCountPerPlayer != 1u || trigger.fPlayerEffectRadiusM != 0.f))
				{
					m_strStatus = "KoukuSaydon random player layout is invalid";
					return false;
				}
			}

			if (fields[4] != "ALBION_BLUE_CIRCLE" &&
				(trigger.iCountPerPlayer != 0u || trigger.fPlayerEffectRadiusM != 0.f ||
				 trigger.iEffectLifetimeMs != 0u || trigger.iArenaRandomCount != 0u || trigger.bRandomPlayerOnly))
			{
				m_strStatus = "Non-Albion trigger carries player effect values";
				return false;
			}

			trigger.strTriggerId = string(fields[3]);
			trigger.eHudMode = static_cast<LostArk::Shared::KOUKU_HUD_MODE>(mode);

			// 판단 31. 시선 순간이동은 시계 방향 후보를 개별 숫자로 읽는다. 실제 대상 ID와 시각 목록이 갖춰져야 어느 방향으로 이동할지를 실행 중에 고를 수 있다.
			if (fields[4] == "REAL_GAZE_TELEPORT")
			{
				trigger.eKind = BOSS_PATTERN_MECHANIC_TRIGGER_KIND::REAL_GAZE_TELEPORT;

				if (!IsStableId(fields[11]))
				{
					return false;
				}

				trigger.strClonePatternId = string(fields[11]);

				for (size_t index = 12u; index < 15u; ++index)
				{
					uint32_t hour = 0u;

					if (!ParseNumber(fields[index], hour) || hour < 2u || hour > 12u ||
						trigger.ClockHours.end() != find(trigger.ClockHours.begin(), trigger.ClockHours.end(), hour))
					{
						return false;
					}

					trigger.ClockHours.push_back(hour);
				}
			}
			// 판단 32. 패턴 소환 행의 실제 개체 배치는 뒤따르는 소환 행이 맡는다. 이 종류와 관련 없는 모드나 필드가 채워졌으면 다른 기믹의 수치를 받아들이지 않는다.
			else if (fields[4] == "SUMMON_PATTERNS")
			{
				trigger.eKind = BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SUMMON_PATTERNS;

				if (mode != 0u || fields[11] != "-" || fields[12] != "0" || fields[13] != "0" || fields[14] != "0" ||
					trigger.fTeleportX != 0.f || trigger.fTeleportY != 0.f || trigger.fTeleportZ != 0.f ||
					trigger.fFaceCenterYawOffsetDegrees != 0.f)
				{
					m_strStatus = "Summon Pattern trigger carries unrelated values";
					return false;
				}
			}
			// 판단 33. 알비온 파란 원은 참가자당 개수와 배치 정보에 전용 범위가 있다. 다른 기믹과 열을 공유해도 이 배치가 허용하는 조합으로 검사한다.
			else if (fields[4] == "ALBION_BLUE_CIRCLE")
			{
				trigger.eKind = BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_BLUE_CIRCLE;

				if (trigger.iCountPerPlayer < 1u || trigger.iCountPerPlayer > 8u ||
					trigger.fPlayerEffectRadiusM < 0.f || trigger.fPlayerEffectRadiusM > 20.f ||
					((trigger.iCountPerPlayer == 1u) != (trigger.fPlayerEffectRadiusM == 0.f)) ||
					trigger.iEffectLifetimeMs < 1u || trigger.iEffectLifetimeMs > 600000u || mode != 0u ||
					fields[11] != "-" || fields[12] != "0" || fields[13] != "0" || fields[14] != "0" ||
					trigger.fTeleportX != 0.f || trigger.fTeleportY != 0.f || trigger.fTeleportZ != 0.f ||
					trigger.fFaceCenterYawOffsetDegrees != 0.f)
				{
					m_strStatus = "KoukuSaydon Albion layout is invalid";
					return false;
				}
			}
			else if (fields[4] == "ALBION_AIRBORNE")
			{
				trigger.eKind = BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_AIRBORNE;

				if (fields.size() != 25u || mode != 0u || fields[11] != "-" || fields[12] != "0" || fields[13] != "0" ||
					fields[14] != "0" || trigger.fFaceCenterYawOffsetDegrees != 0.f)
				{
					m_strStatus = "Albion airborne base row carries unrelated values";
					return false;
				}
			}
			// 판단 34. 빙고 보드와 폭발은 서로 다른 트리거 종류로 기록하되 이 시간 행에서 사용하지 않는 필드는 비어야 한다. 보드 설정은 전용 행에서 이어진다.
			else if (fields[4] == "BINGO_BOARD" || fields[4] == "BINGO_DETONATION")
			{
				trigger.eKind = fields[4] == "BINGO_BOARD" ? BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_BOARD
														   : BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_DETONATION;

				if (mode != 0u || trigger.iDurationMs > 600000u || fields[11] != "-" || fields[12] != "0" ||
					fields[13] != "0" || fields[14] != "0" || trigger.fTeleportX != 0.f || trigger.fTeleportY != 0.f ||
					trigger.fTeleportZ != 0.f || trigger.fFaceCenterYawOffsetDegrees != 0.f)
				{
					m_strStatus = "Bingo duration carries unrelated values";
					return false;
				}
			}
			// 판단 35. 보스의 실제 표적 추적과 무작위 표적의 표시 재생은 별도 동작이다. 같은 지속시간 열을 쓰더라도 종류를 구분하고 무관한 값은 거절한다.
			else if (
				fields[4] == "BOSS_TRACK_TARGET" || fields[4] == "BOSS_RANDOM_TARGET" ||
				fields[4] == "BOSS_RANDOM_TARGET_PRESENTATION")
			{
				trigger.eKind = fields[4] == "BOSS_RANDOM_TARGET_PRESENTATION"
									? BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_RANDOM_TARGET_PRESENTATION
								: fields[4] == "BOSS_RANDOM_TARGET"
									? BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_RANDOM_TARGET
									: BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TRACK_TARGET;

				if (mode != 0u || trigger.iDurationMs > 600000u || fields[11] != "-" || fields[12] != "0" ||
					fields[13] != "0" || fields[14] != "0" || trigger.fTeleportX != 0.f || trigger.fTeleportY != 0.f ||
					trigger.fTeleportZ != 0.f || trigger.fFaceCenterYawOffsetDegrees != 0.f)
				{
					m_strStatus = "Boss tracking duration carries unrelated values";
					return false;
				}
			}
			// 판단 36. XZ 재배치와 지면 투영·중앙 조준은 같은 위치 열을 쓰지만 이동 정책이 다르다. 유효한 좌표인지 확인한 뒤 해당 트리거 종류를 보존한다.
			else if (
				fields[4] == "BOSS_TELEPORT_XZ" || fields[4] == "BOSS_TELEPORT_GROUNDED" ||
				fields[4] == "BOSS_TELEPORT_FACE_CENTER" || fields[4] == "MARIO_PHASE2_PLAYERS")
			{
				trigger.eKind =
					fields[4] == "MARIO_PHASE2_PLAYERS" ? BOSS_PATTERN_MECHANIC_TRIGGER_KIND::MARIO_PHASE2_PLAYERS
					: fields[4] == "BOSS_TELEPORT_FACE_CENTER"
						? BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_FACE_CENTER
					: fields[4] == "BOSS_TELEPORT_GROUNDED" ? BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_GROUNDED
															: BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_XZ;

				if (mode != 0u || fields[11] != "-" || fields[12] != "0" || fields[13] != "0" || fields[14] != "0" ||
					trigger.fFaceCenterYawOffsetDegrees != 0.f || abs(trigger.fTeleportX) > 100000.f ||
					abs(trigger.fTeleportY) > 100000.f || abs(trigger.fTeleportZ) > 100000.f)
				{
					m_strStatus = "Boss XZ teleport carries invalid coordinates or unrelated values";
					return false;
				}
			}
			// 판단 37. 카드비 소환과 미로 숨기기·입장·배치는 서로 다른 단계에서 실행된다. 종류를 분명히 저장하고 이 동작이 읽지 않는 수치를 실은 행은 거절한다.
			else if (
				fields[4] == "CARD_RAIN_SOLDIERS" || fields[4] == "CARD_MAZE_HIDE_NEXT" ||
				fields[4] == "CARD_MAZE_ENTER" || fields[4] == "CARD_MAZE_STAGE_PLAYERS")
			{
				trigger.eKind =
					fields[4] == "CARD_RAIN_SOLDIERS" ? BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_RAIN_SOLDIERS
					: fields[4] == "CARD_MAZE_STAGE_PLAYERS"
						? BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_STAGE_PLAYERS
					: fields[4] == "CARD_MAZE_HIDE_NEXT" ? BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_HIDE_NEXT
														 : BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_ENTER;

				if (mode != 0u || fields[11] != "-" || fields[12] != "0" || fields[13] != "0" || fields[14] != "0" ||
					trigger.fFaceCenterYawOffsetDegrees != 0.f ||
					(trigger.eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_ENTER &&
					 (trigger.fTeleportX != 0.f || trigger.fTeleportY != 0.f || trigger.fTeleportZ != 0.f)))
				{
					m_strStatus = "Card maze trigger carries unrelated values";
					return false;
				}
			}
			else if (
				fields[4] != "HUD_ENTER" || fields[11] != "-" || fields[12] != "0" || fields[13] != "0" ||
				fields[14] != "0")
			{
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == owners)
			{
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owners->second.end() == owner || owner->MechanicTriggers.size() >= 64u)
			{
				return false;
			}

			owner->MechanicTriggers.push_back(move(trigger));
		}
		else if (!fields.empty() && "PATTERNCARDRAINSOLDIERS" == fields[0])
		{
			array<uint32_t, 3u> counts{};
			float radiusMin = 0.f, radiusMax = 0.f;
			uint32_t maxHp = 0u, damage = 0u;

			// 판단 38. 9·11열의 카드비 설정에서 ID와 세 병종 수, 출현 반경의 양 끝을 읽는다. 11열일 때만 최대 HP·피해 수치를 읽고 상한을 확인한다.
			//   병종별 상한과 전체 1~64명, 유한하고 순서가 맞는 0~100m의 반경 구간을 모두 요구한다. 실패한 병사 설정은 적용하지 않는다.
			if ((fields.size() != 9u && fields.size() != 11u) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]) || !ParseNumber(fields[4], counts[0]) || !ParseNumber(fields[5], counts[1]) ||
				!ParseNumber(fields[6], counts[2]) || !ParseNumber(fields[7], radiusMin) ||
				!ParseNumber(fields[8], radiusMax) ||
				(fields.size() == 11u && (!ParseNumber(fields[9], maxHp) || !ParseNumber(fields[10], damage) ||
										  maxHp > 2000000000u || damage > 2000000000u)) ||
				any_of(counts.begin(), counts.end(), Exceeds_SoldierCountLimit) ||
				counts[0] + counts[1] + counts[2] == 0u || counts[0] + counts[1] + counts[2] > 64u ||
				!isfinite(radiusMin) || !isfinite(radiusMax) || radiusMin < 0.f || radiusMax > 100.f ||
				radiusMin > radiusMax)
			{
				m_strStatus = "Card rain soldier tuning is invalid";
				return false;
			}

			const auto encounter = m_BossPatterns.find(string(fields[1]));

			if (encounter == m_BossPatterns.end())
			{
				return false;
			}

			const auto pattern =
				Find_BootstrapField(encounter->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == encounter->second.end())
			{
				return false;
			}

			const auto trigger = Find_BootstrapField(
				pattern->MechanicTriggers,
				fields,
				3u,
				&BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == pattern->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_RAIN_SOLDIERS || trigger->bHasSoldierTuning)
			{
				m_strStatus = "Card rain tuning owner is missing or duplicated";
				return false;
			}

			trigger->SoldierCounts = counts;
			trigger->fSoldierSpawnRadiusMinM = radiusMin;
			trigger->fSoldierSpawnRadiusMaxM = radiusMax;
			trigger->bHasSoldierTuning = true;
			trigger->iSoldierMaxHp = maxHp;
			trigger->iSoldierDamage = damage;
		}
		// 판단 39. 빙고 제어 전용 행은 창을 제어하는 표시만 세운다. 보드 정의 행일 때에만 시각·범위 정책을 읽어 해당 트리거의 보드 설정으로 보관한다.
		else if (!fields.empty() && ("PATTERNBINGOBOARD" == fields[0] || "PATTERNBINGOCONTROL" == fields[0]))
		{
			const bool control = fields[0] == "PATTERNBINGOCONTROL";

			if (fields.size() != (control ? 4u : 11u) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]))
			{
				m_strStatus = "Bingo settings row identity is invalid";
				return false;
			}

			const auto encounter = m_BossPatterns.find(string(fields[1]));

			if (encounter == m_BossPatterns.end())
			{
				return false;
			}

			const auto pattern =
				Find_BootstrapField(encounter->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == encounter->second.end())
			{
				return false;
			}

			const auto trigger = Find_BootstrapField(
				pattern->MechanicTriggers,
				fields,
				3u,
				&BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == pattern->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_BOARD ||
				(control ? trigger->bBingoControlOnly : trigger->BingoBoardSettings.has_value()))
			{
				m_strStatus = "Bingo settings owner is missing, incompatible or duplicated";
				return false;
			}

			if (control)
			{
				trigger->bBingoControlOnly = true;
			}
			else
			{
				BOSS_BINGO_BOARD_SETTINGS settings;

				if ((fields[4] != "ENCOUNTER" && fields[4] != "WINDOW") ||
					!ParseNumber(fields[5], settings.iFirstBombDelayMs) ||
					!ParseNumber(fields[6], settings.iBombIntervalMs) ||
					!ParseNumber(fields[7], settings.iBombMarkMs) ||
					!ParseNumber(fields[8], settings.iBombDropDelayMs) ||
					!ParseNumber(fields[9], settings.iBombFuseMs) ||
					!ParseNumber(fields[10], settings.iInitialMarkedCells) || !settings.Is_Valid())
				{
					m_strStatus = "Bingo board timing or initial cells are invalid";
					return false;
				}

				settings.bWindowOnly = fields[4] == "WINDOW";
				trigger->BingoBoardSettings = settings;
			}
		}
		// 판단 40. 망치 피격 범위는 두 반범위로 정한다. 수치가 유효하고 대응하는 빙고 소유자에 아직 등록되지 않았을 때만 그 크기를 저장한다.
		else if (!fields.empty() && "PATTERNBINGOHAMMER" == fields[0])
		{
			array<float, 2u> half{};

			if (fields.size() != 6u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]))
			{
				m_strStatus = "Bingo hammer row identity is invalid";
				return false;
			}

			for (size_t axis = 0; axis < half.size(); ++axis)
			{
				if (!ParseNumber(fields[4u + axis], half[axis]) || !isfinite(half[axis]) || half[axis] <= 0.f ||
					half[axis] > 100.f)
				{
					m_strStatus = "Bingo hammer half extent is invalid";
					return false;
				}
			}

			const auto encounter = m_BossPatterns.find(string(fields[1]));

			if (encounter == m_BossPatterns.end())
			{
				return false;
			}

			const auto pattern =
				Find_BootstrapField(encounter->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == encounter->second.end())
			{
				return false;
			}

			const auto trigger = Find_BootstrapField(
				pattern->MechanicTriggers,
				fields,
				3u,
				&BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == pattern->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_BOARD || trigger->BingoHammerHalfExtentsM)
			{
				m_strStatus = "Bingo hammer owner or duplicate is invalid";
				return false;
			}

			trigger->BingoHammerHalfExtentsM = half;
		}
		// 판단 41. 카드 미로의 입장 위치는 참가자 슬롯에 대응한다. 슬롯이 이어지는지와 XYZ 범위를 검사해 누락된 슬롯 다음 좌표가 다른 참가자에게 배정되지 않게 한다.
		else if (!fields.empty() && "PATTERNCARDMAZESTAGING" == fields[0])
		{
			uint32_t slot = 0u;
			array<float, 3u> position{};

			if (fields.size() != 8u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], slot) || slot >= 4u)
			{
				m_strStatus = "Card maze staging row identity or slot is invalid";
				return false;
			}

			for (size_t axis = 0u; axis < position.size(); ++axis)
			{
				if (!ParseNumber(fields[5u + axis], position[axis]) || !isfinite(position[axis]) ||
					abs(position[axis]) > 100000.f)
				{
					m_strStatus = "Card maze staging position is invalid";
					return false;
				}
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end())
			{
				return false;
			}

			const auto trigger =
				Find_BootstrapField(owner->MechanicTriggers, fields, 3u, &BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == owner->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_STAGE_PLAYERS ||
				trigger->PlayerEntryPositions.size() != slot)
			{
				m_strStatus = "Card maze staging slots must follow their owner in contiguous order";
				return false;
			}

			trigger->PlayerEntryPositions.push_back(position);
		}
		// 판단 42. 공중 기믹의 부가 행은 이미 정의한 트리거의 비행 단계를 채운다. 표적 위치를 캡처하는 확장 형식에는 이펙트와 수명의 조합도 맞아야 한다.
		else if (!fields.empty() && "PATTERNALBIONAIRBORNE" == fields[0])
		{
			if ((fields.size() != 7u && fields.size() != 10u) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]))
			{
				m_strStatus = "Albion airborne supplemental identity is invalid";
				return false;
			}

			const auto encounter = m_BossPatterns.find(string(fields[1]));

			if (encounter == m_BossPatterns.end())
			{
				m_strStatus = "Albion airborne encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(encounter->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == encounter->second.end())
			{
				m_strStatus = "Albion airborne pattern is missing";
				return false;
			}

			const auto trigger = Find_BootstrapField(
				pattern->MechanicTriggers,
				fields,
				3u,
				&BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == pattern->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_AIRBORNE ||
				trigger->eAirbornePhase != ALBION_AIRBORNE_PHASE::NONE ||
				!ParseNumber(fields[5], trigger->fAirborneHeightM) || !isfinite(trigger->fAirborneHeightM) ||
				!ParseNumber(fields[6], trigger->iAirborneDurationMs))
			{
				m_strStatus = "Albion airborne owner, duplicate or values are invalid";
				return false;
			}

			if (fields[4] == "JUMP")
			{
				trigger->eAirbornePhase = ALBION_AIRBORNE_PHASE::JUMP;
			}
			else if (fields[4] == "SELECT_PLAYER")
			{
				trigger->eAirbornePhase = ALBION_AIRBORNE_PHASE::SELECT_PLAYER;
			}
			else if (fields[4] == "APPEAR_PLAYER")
			{
				trigger->eAirbornePhase = ALBION_AIRBORNE_PHASE::APPEAR_PLAYER;
			}
			else if (fields[4] == "DISAPPEAR")
			{
				trigger->eAirbornePhase = ALBION_AIRBORNE_PHASE::DISAPPEAR;
			}
			else if (fields[4] == "CENTER")
			{
				trigger->eAirbornePhase = ALBION_AIRBORNE_PHASE::CENTER;
			}
			else if (fields[4] == "SLAM")
			{
				trigger->eAirbornePhase = ALBION_AIRBORNE_PHASE::SLAM;
			}
			else
			{
				m_strStatus = "Albion airborne phase is unknown";
				return false;
			}

			// 판단 42-1. 표적 선택용 확장 필드는 SELECT_PLAYER 단계에서만 승인한다. 이펙트 ID를 주면 수명도 이에 맞아야 선택 위치에 잘못된 표시가 남지 않는다.
			if (fields.size() == 10u)
			{
				if (trigger->eAirbornePhase != ALBION_AIRBORNE_PHASE::SELECT_PLAYER || fields[7] != "SELECT" ||
					(!fields[8].empty() && !IsStableId(fields[8])) ||
					!ParseNumber(fields[9], trigger->iSelectedEffectLifetimeMs) ||
					fields[8].empty() != (trigger->iSelectedEffectLifetimeMs == 0u))
				{
					m_strStatus = "Selected airborne position or Effect fields are invalid";
					return false;
				}

				trigger->bCaptureAirborneTargetPosition = true;
				trigger->strSelectedEffectVisualId = fields[8];
			}
		}
		// 판단 43. 추적 폭탄의 위치·부착·부채꼴 조건은 같은 트리거가 함께 사용할 설정이다. 공간과 수명 조건을 통과한 폭탄만 소유자에 연결한다.
		else if (!fields.empty() && "PATTERNTRACKBOMB" == fields[0])
		{
			BOSS_SHOWTIME_BOMB_RESOLUTION bomb;

			if (fields.size() != 18u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], bomb.iBodyStartMs) || !IsStableId(fields[5]) || !IsStableId(fields[6]) ||
				fields[5] == fields[6] || !ParseNumber(fields[7], bomb.iExplosionLifetimeMs) ||
				!bomb.iExplosionLifetimeMs || bomb.iExplosionLifetimeMs > 600000u)
			{
				m_strStatus = "Showtime bomb attachment identity or lifetime is invalid";
				return false;
			}

			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				if (!ParseNumber(fields[8u + axis], bomb.BodyPosition[axis]) || !isfinite(bomb.BodyPosition[axis]) ||
					abs(bomb.BodyPosition[axis]) > 100000.f)
				{
					m_strStatus = "Showtime bomb MAP position is invalid";
					return false;
				}
			}

			auto& fan = bomb.FanRegion;
			float* values[] = {
				&fan.fCenterX,
				&fan.fCenterY,
				&fan.fCenterZ,
				&fan.fYawDegrees,
				&fan.fRadiusXM,
				&fan.fRadiusZM,
				&fan.fHalfAngleDegrees};

			for (size_t index = 0u; index < 7u; ++index)
			{
				if (!ParseNumber(fields[11u + index], *values[index]) || !isfinite(*values[index]))
				{
					m_strStatus = "Showtime bomb fan contains a non-finite value";
					return false;
				}
			}

			if (abs(fan.fCenterX) > 1000.f || abs(fan.fCenterY) > 1000.f || abs(fan.fCenterZ) > 1000.f ||
				abs(fan.fYawDegrees) > 360.f || fan.fRadiusXM <= 0.f || fan.fRadiusXM > 1000.f ||
				fan.fRadiusZM <= 0.f || fan.fRadiusZM > 1000.f || fan.fHalfAngleDegrees <= 0.f ||
				fan.fHalfAngleDegrees >= 180.f)
			{
				m_strStatus = "Showtime bomb fan is outside its sector bounds";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Showtime bomb encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Showtime bomb pattern is missing";
				return false;
			}

			const auto trigger = Find_BootstrapField(
				pattern->MechanicTriggers,
				fields,
				3u,
				&BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == pattern->MechanicTriggers.end() || trigger->ShowtimeBomb ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TRACK_TARGET ||
				trigger->fFollowSpeedScale != 0.f || trigger->iDurationMs <= 34u ||
				bomb.iBodyStartMs >= uint64_t(trigger->iStartMs) + trigger->iDurationMs)
			{
				m_strStatus = "Showtime bomb needs one rotate-only tracking duration and an earlier body birth";
				return false;
			}

			bomb.strBodyVisualId = fields[5];
			bomb.strExplosionVisualId = fields[6];
			fan.strRegionId = fields[3];
			fan.eAnchor = BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT;
			fan.bSector = true;
			fan.fRadiusM = (max)(fan.fRadiusXM, fan.fRadiusZM);
			trigger->ShowtimeBomb = move(bomb);
		}
		else if (!fields.empty() && "PATTERNREALGAZELAYOUT" == fields[0])
		{
			// 기본 trigger 뒤의 선택 행이다. true만 기록하므로 기존 고정 배치의 bytes와 기본값은 유지한다.
			if (fields.size() != 5u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				fields[4] != "1")
			{
				m_strStatus = "Real gaze random layout row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Real gaze layout encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Real gaze layout pattern is missing";
				return false;
			}

			const auto trigger = Find_BootstrapField(
				pattern->MechanicTriggers,
				fields,
				3u,
				&BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == pattern->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::REAL_GAZE_TELEPORT || trigger->bRandomRealSlot)
			{
				m_strStatus = "Real gaze layout requires one unresolved REAL_GAZE_TELEPORT trigger";
				return false;
			}

			trigger->bRandomRealSlot = true;
		}
		else if (!fields.empty() && "PATTERNTRACKMOVE" == fields[0])
		{
			/* 모든 PATTERNMECHANICTRIGGER 뒤에서 기존 BOSS_TRACK_TARGET occurrence를 stable ID로 찾아 보완한다. */
			float scale = 0.f;

			if (fields.size() != 5u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], scale) || !isfinite(scale) || scale < .01f || scale > 10.f)
			{
				m_strStatus = "Boss tracking follow row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Boss tracking follow encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end() || pattern->BossMotion)
			{
				m_strStatus = "Boss tracking follow pattern is missing or owns absolute motion";
				return false;
			}

			const auto trigger = Find_BootstrapField(
				pattern->MechanicTriggers,
				fields,
				3u,
				&BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == pattern->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TRACK_TARGET ||
				trigger->fFollowSpeedScale != 0.f)
			{
				m_strStatus = "Boss tracking follow needs one unauthored BOSS_TRACK_TARGET trigger";
				return false;
			}

			// window 하나는 이동 owner 하나만 갖는다. charge가 이미 소유한 body에 다른 이동 owner를 겹치지 않는다.
			for (const auto& window : pattern->LogicWindows)
			{
				if (window.fBossChargeDistanceM > 0.f && window.iStartMs < trigger->iStartMs + trigger->iDurationMs &&
					trigger->iStartMs < window.iStartMs + window.iDurationMs)
				{
					m_strStatus = "Boss tracking follow overlaps a charge window";
					return false;
				}
			}

			trigger->fFollowSpeedScale = scale;
		}
		else if (!fields.empty() && "PATTERNPURSUITPROJECTILES" == fields[0])
		{
			BOSS_PATTERN_MECHANIC_TRIGGER trigger{};
			trigger.eKind = BOSS_PATTERN_MECHANIC_TRIGGER_KIND::PURSUIT_PROJECTILES;
			uint32_t homing = 0u;

			// 판단 44. 18·19열의 추적 투사체에서 소유 ID와 1~600000ms 지속시간을 확인한 뒤 투사체 ID를 읽는다.
			//   속도·접촉/생성 반경·수명·간격·유도 플래그·회차당 수를 순서대로 받는다. 최대 거리는 19열일 때만 읽으며 어느 변환이든 실패하면 해당 행을 거절한다.
			if ((fields.size() != 18u && fields.size() != 19u) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]) || !ParseNumber(fields[4], trigger.iStartMs) ||
				!ParseNumber(fields[5], trigger.iDurationMs) || trigger.iDurationMs == 0u ||
				trigger.iDurationMs > 600000u || !IsStableId(fields[10]) ||
				!ParseNumber(fields[11], trigger.fProjectileSpeedMps) ||
				!ParseNumber(fields[12], trigger.fProjectileContactRadiusM) ||
				!ParseNumber(fields[13], trigger.fProjectileSpawnRadiusM) ||
				!ParseNumber(fields[14], trigger.iProjectileLifetimeMs) ||
				!ParseNumber(fields[15], trigger.iSpawnIntervalMs) || !ParseNumber(fields[16], homing) || homing > 1u ||
				!ParseNumber(fields[17], trigger.iProjectileCountPerWave) ||
				(fields.size() == 19u && !ParseNumber(fields[18], trigger.fProjectileMaxDistanceM)))
			{
				m_strStatus = "Pursuit projectile row is invalid";
				return false;
			}

			bool ended = false;

			for (size_t index = 6u; index < 10u; ++index)
			{
				if (fields[index] == "-")
				{
					ended = true;
					continue;
				}

				if (ended || !IsStableId(fields[index]))
				{
					m_strStatus = "Pursuit visual pool is invalid";
					return false;
				}

				trigger.ProjectileVisualIds.emplace_back(fields[index]);
			}

			trigger.strTriggerId = fields[3];
			trigger.strContactVisualId = fields[10];
			trigger.bProjectileHoming = homing != 0u;

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Pursuit encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end() || owner->MechanicTriggers.size() >= 64u ||
				(Find_BootstrapField(
					 owner->MechanicTriggers,
					 fields,
					 3u,
					 &BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId) != owner->MechanicTriggers.end()))
			{
				m_strStatus = "Pursuit occurrence owner is invalid";
				return false;
			}

			owner->MechanicTriggers.push_back(move(trigger));
		}
		// 판단 45. 추적 발사체가 표시할 카드 문양은 순서가 있는 목록으로 읽는다. 해당 인카운터의 패턴과 트리거를 찾은 뒤에만 이 문양 목록을 넘긴다.
		else if (!fields.empty() && "PATTERNPURSUITCARDS" == fields[0])
		{
			vector<LostArk::Shared::MECHANIC_CARD_SYMBOL> symbols;

			if (fields.size() != 5u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseMechanicCardSymbols(fields[4], symbols) || symbols.empty() || symbols.size() > 4u)
			{
				m_strStatus = "Pursuit card symbols are invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Pursuit card encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end())
			{
				m_strStatus = "Pursuit card pattern is missing";
				return false;
			}

			const auto trigger =
				Find_BootstrapField(owner->MechanicTriggers, fields, 3u, &BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == owner->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::PURSUIT_PROJECTILES ||
				!trigger->ProjectileCardSymbols.empty() || symbols.size() != trigger->ProjectileVisualIds.size())
			{
				m_strStatus = "Pursuit card symbols must match the visual pool exactly once";
				return false;
			}

			trigger->ProjectileCardSymbols = move(symbols);
		}
		else if (!fields.empty() && "PATTERNSHOWTIMETARGETS" == fields[0])
		{
			BOSS_PATTERN_MECHANIC_TRIGGER trigger{};
			trigger.eKind = BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SHOWTIME_PLAYER_TARGETS;

			// 판단 46. 11열의 표적 창에서 소유 ID와 유효 지속시간을 읽는다. 두 시각 효과는 각각 대시나 stable ID여야 하며 값을 둘 다 쓰면 같은 ID일 수 없다.
			//   고정 효과가 없을 때만 수명은 0이고, 발사 간격은 양의 시간, 추적 속도 배율은 유한한 0.01~10이어야 한다. 틀린 조합의 창은 등록하지 않는다.
			if (fields.size() != 11u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], trigger.iStartMs) || !ParseNumber(fields[5], trigger.iDurationMs) ||
				trigger.iDurationMs == 0u || trigger.iDurationMs > 600000u ||
				(fields[6] != "-" && !IsStableId(fields[6])) || (fields[7] != "-" && !IsStableId(fields[7])) ||
				(fields[6] != "-" && fields[6] == fields[7]) || !ParseNumber(fields[8], trigger.iFixedLifetimeMs) ||
				(fields[6] == "-") != (trigger.iFixedLifetimeMs == 0u) || trigger.iFixedLifetimeMs > 600000u ||
				!ParseNumber(fields[9], trigger.iSpawnIntervalMs) || trigger.iSpawnIntervalMs == 0u ||
				trigger.iSpawnIntervalMs > 600000u || !ParseNumber(fields[10], trigger.fFollowSpeedScale) ||
				!isfinite(trigger.fFollowSpeedScale) || trigger.fFollowSpeedScale < .01f ||
				trigger.fFollowSpeedScale > 10.f)
			{
				m_strStatus = "Showtime player-target window is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Showtime player-target encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end() || owner->MechanicTriggers.size() >= 64u ||
				(Find_BootstrapField(
					 owner->MechanicTriggers,
					 fields,
					 3u,
					 &BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId) != owner->MechanicTriggers.end()))
			{
				m_strStatus = "Showtime player-target owner or occurrence is invalid";
				return false;
			}

			trigger.strTriggerId = fields[3];

			if (fields[6] != "-")
			{
				trigger.strFixedVisualId = fields[6];
			}

			if (fields[7] != "-")
			{
				trigger.strTrackingVisualId = fields[7];
			}

			owner->MechanicTriggers.push_back(move(trigger));
		}
		// 판단 47. 쇼타임의 무작위 발사는 순번마다 주기·반경·높이가 달라질 수 있다. 선택적 기준점과 배율까지 검사한 후 해당 트리거의 발사 목록에 붙인다.
		else if (!fields.empty() && "PATTERNSHOWTIMERANDOM" == fields[0])
		{
			BOSS_SHOWTIME_RANDOM_VOLLEY volley;
			uint32_t ordinal = 0u, interval = 0u;
			float radius = 0.f, height = 0.f, minScale = 1.f, maxScale = 1.f;
			string anchor = "BOSS_SPAWN";

			if ((fields.size() != 10u && fields.size() != 13u) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]) || !ParseNumber(fields[4], ordinal) || ordinal >= 32u ||
				!IsStableId(fields[5]) || !ParseNumber(fields[6], volley.iLifetimeMs) || volley.iLifetimeMs == 0u ||
				volley.iLifetimeMs > 600000u || !ParseNumber(fields[7], interval) || interval == 0u ||
				interval > 600000u || !ParseNumber(fields[8], radius) || !isfinite(radius) || radius <= 0.f ||
				radius > 1000.f || !ParseNumber(fields[9], height) || !isfinite(height) || height <= 0.f ||
				height > 10.f)
			{
				m_strStatus = "Showtime random volley row is invalid";
				return false;
			}

			// 판단 47-1. 확장 형식은 보스 현재 위치와 시작 위치 중 한 기준만 받는다. 발사 배율의 양 끝을 함께 읽어 무작위 범위가 성립하는지 검사한다.
			if (fields.size() == 13u)
			{
				anchor = fields[10];

				if ((anchor != "BOSS_SPAWN" && anchor != "BOSS") || !ParseNumber(fields[11], minScale) ||
					!ParseNumber(fields[12], maxScale) || !isfinite(minScale) || !isfinite(maxScale) ||
					minScale < .01f || maxScale > 10.f || maxScale < minScale)
				{
					m_strStatus = "Showtime random anchor or scale is invalid";
					return false;
				}
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Showtime random volley encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Showtime random volley pattern is missing";
				return false;
			}

			const auto trigger = Find_BootstrapField(
				pattern->MechanicTriggers,
				fields,
				3u,
				&BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == pattern->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SHOWTIME_PLAYER_TARGETS ||
				trigger->RandomVolleys.size() != ordinal ||
				(!trigger->RandomVolleys.empty() &&
				 (trigger->iRandomSpawnIntervalMs != interval || trigger->fRandomArenaRadiusM != radius ||
				  trigger->fRandomArenaHeightToleranceM != height || trigger->strRandomAnchorKind != anchor ||
				  trigger->fRandomScaleMin != minScale || trigger->fRandomScaleMax != maxScale)))
			{
				m_strStatus = "Showtime random volley owner, order or repeated settings do not match";
				return false;
			}

			volley.strClientVisualId = fields[5];
			trigger->iRandomSpawnIntervalMs = interval;
			trigger->fRandomArenaRadiusM = radius;
			trigger->fRandomArenaHeightToleranceM = height;
			trigger->strRandomAnchorKind = anchor;
			trigger->fRandomScaleMin = minScale;
			trigger->fRandomScaleMax = maxScale;
			trigger->RandomVolleys.push_back(move(volley));
		}
		else if (!fields.empty() && "PATTERNATTACKHIT" == fields[0])
		{
			// 게시된 한 행을 임시 공격 정의로 읽는다. 앞의 ID와 role/set/ordinal은
			// 이 판정을 보관할 stage 또는 동적 trigger, 그 안의 배열 위치를 가리킨다.
			// 허용된 필드 수를 먼저 검사하므로 뒤의 필드 접근은 이 범위 안에서만 한다.
			LostArk::Shared::ATTACK_HIT_TEMPLATE hit;
			uint32_t set = 0u, ordinal = 0u;

			if ((fields.size() != 25u && fields.size() != 27u && fields.size() != 28u && fields.size() != 30u) ||
				!IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[5], set) || !ParseNumber(fields[6], ordinal) || set >= 32u || ordinal >= 32u)
			{
				m_strStatus = "Attack template header is invalid";
				return false;
			}

			hit.strHitId = fields[7];
			hit.strTrigger = fields[8];
			hit.strShape = fields[13];
			// 숫자 밸런스 조회용 키는 게시 행의 소유자와 순서로 만든다.
			// 저작 ID를 새로 발급하거나 네트워크 ID로 사용하는 값은 아니다.
			hit.strNumericBalanceId = "H|" + string(fields[1]) + "|" + string(fields[2]) + "|" + string(fields[3]) +
									  "|" + string(fields[4]) + "|" + string(fields[5]) + "|" + string(fields[6]);

			hit.strDamageKind = fields[22];

			if (fields[24] != "-")
			{
				hit.strDamageProfileId = fields[24];
			}

			// 여기서는 문자열을 수치로 변환한다. 시간(ms), 거리(m), 각도(degree)의
			// 허용 범위와 shape/damage 조합은 소유자의 수명을 정한 뒤 공용 검증기로 검사한다.
			if (!ParseNumber(fields[9], hit.iAtMs) || !ParseNumber(fields[10], hit.iEndMs) ||
				!ParseNumber(fields[11], hit.iRepeatCount) || !ParseNumber(fields[12], hit.iRepeatIntervalMs) ||
				!ParseNumber(fields[14], hit.fRadiusM) || !ParseNumber(fields[15], hit.fInnerRadiusM) ||
				!ParseNumber(fields[16], hit.fLengthM) || !ParseNumber(fields[17], hit.fHalfWidthM) ||
				!ParseNumber(fields[18], hit.fAngleDegrees) || !ParseNumber(fields[19], hit.fOffsetForwardM) ||
				!ParseNumber(fields[20], hit.fOffsetRightM) || !ParseNumber(fields[21], hit.fYawOffsetDegrees) ||
				!ParseNumber(fields[23], hit.iDamagePercent))
			{
				m_strStatus = "Attack template number is invalid";
				return false;
			}

			if (fields.size() >= 27u &&
				(!ParseNumber(fields[25], hit.fRiseHeightM) || !ParseNumber(fields[26], hit.iPushMs)))
			{
				m_strStatus = "Attack template rise height or duration is invalid";
				return false;
			}

			if (fields.size() >= 28u && !ParseNumber(fields[27], hit.fPushRangeM))
			{
				m_strStatus = "Attack template push range is invalid";
				return false;
			}

			if (fields.size() == 30u)
			{
				if (fields[28] != "0" && fields[28] != "1")
				{
					m_strStatus = "Attack forcePush is invalid";
					return false;
				}

				hit.ForcePush = fields[28] == "1";
				hit.strPushDirection = fields[29];
			}

			// ID 형식이 올바른 것과 실제 소유자가 존재하는 것은 다른 조건이다.
			// 먼저 게시 catalog 안의 encounter와 pattern을 찾아 해당 배열에만 연결한다.
			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Attack encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "Attack pattern is missing";
				return false;
			}

			if (fields[4] == "STAGE")
			{
				const auto stage =
					Find_BootstrapField(pattern->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

				// Stage 판정은 한 배열에 게시된 순서대로 들어온다. PROFILE의 문법뿐
				// 아니라 실제 피해 profile 조회도 이 catalog 계층에서 확인한다.
				if (set != 0u || stage == pattern->Stages.end() || stage->AttackContacts.size() != ordinal ||
					(hit.strDamageKind == "PROFILE" && !Find_DamageRatePercent(hit.strDamageProfileId)))
				{
					m_strStatus = "Stage contact owner, order or profile is invalid";
					return false;
				}

				stage->AttackContacts.push_back(move(hit));

				// 판정은 stage 종료 전에 있어야 한다. duration 0을 먼저 거부해
				// duration - 1의 unsigned underflow를 막는다. 실패하면 호출자 Load_BootstrapBytes의
				// LOAD_ROLLBACK이 로드 전 패턴 저장소를 복원하므로 부분 행을 남기지 않는다.
				if (!stage->iDurationMs ||
					!LostArk::Shared::Validate_AttackHitTemplates(stage->AttackContacts, stage->iDurationMs - 1u))
				{
					m_strStatus = "Stage contact shape, time or damage is invalid";
					return false;
				}

				continue;
			}

			const auto trigger = Find_BootstrapField(
				pattern->MechanicTriggers,
				fields,
				3u,
				&BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == pattern->MechanicTriggers.end())
			{
				m_strStatus = "Attack dynamic owner is missing";
				return false;
			}

			// destination은 trigger가 소유한 vector를 이번 행 처리 동안만 빌린다.
			// role/set에 맞는 배열과 그 수명(ms)을 함께 골라 다른 owner의 판정을 섞지 않는다.
			vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>* destination = nullptr;
			uint32_t lifetime = 0u;

			// 판단 48. 플레이어 표적형에서는 고정·추적·무작위 묶음이 서로 다른 표시 자료를 소유한다. 실제로 존재하는 묶음과 설정 번호에만 추가 표시를 연결한다.
			if (trigger->eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SHOWTIME_PLAYER_TARGETS)
			{
				if (fields[4] == "FIXED" && set == 0u && !trigger->strFixedVisualId.empty())
				{
					destination = &trigger->FixedHits;
					lifetime = trigger->iFixedLifetimeMs;
				}
				else if (fields[4] == "TRACKING" && set == 0u && !trigger->strTrackingVisualId.empty())
				{
					destination = &trigger->TrackingHits;
					lifetime = trigger->iDurationMs;
				}
				else if (fields[4] == "RANDOM" && set < trigger->RandomVolleys.size())
				{
					destination = &trigger->RandomVolleys[set].Hits;
					lifetime = trigger->RandomVolleys[set].iLifetimeMs;
				}
			}
			else if (
				trigger->eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_BLUE_CIRCLE && fields[4] == "ALBION" &&
				set == 0u)
			{
				destination = &trigger->FixedHits;
				lifetime = trigger->iEffectLifetimeMs;
			}
			else if (
				trigger->eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_AIRBORNE && fields[4] == "SELECTED" &&
				set == 0u && trigger->eAirbornePhase == ALBION_AIRBORNE_PHASE::SELECT_PLAYER &&
				trigger->bCaptureAirborneTargetPosition && !trigger->strSelectedEffectVisualId.empty())
			{
				destination = &trigger->FixedHits;
				lifetime = trigger->iSelectedEffectLifetimeMs;
			}
			else if (
				trigger->eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::PURSUIT_PROJECTILES &&
				fields[4] == "PROJECTILE" && set == 0u)
			{
				destination = &trigger->ProjectileHits;
				lifetime = trigger->iProjectileLifetimeMs ? trigger->iProjectileLifetimeMs : 600000u;
			}

			if (!destination || destination->size() != ordinal ||
				(hit.strDamageKind == "PROFILE" && !Find_DamageRatePercent(hit.strDamageProfileId)))
			{
				m_strStatus = "Attack template owner, order or profile is invalid";
				return false;
			}

			destination->push_back(move(hit));

			// 앞선 행까지 포함해 ID 중복과 값의 조합을 검증한다. 이 단계도 최종
			// catalog commit 전이므로 실패하면 LOAD_ROLLBACK이 이전 패턴 저장소를 복원한다.
			if (!LostArk::Shared::Validate_AttackHitTemplates(*destination, lifetime))
			{
				m_strStatus = "Attack template shape, window or damage is invalid";
				return false;
			}
		}
		// 판단 49. 패턴 소환 항목은 어느 기준에서 얼마만큼 떨어진 곳에 생성할지 지정한다. 장소·오프셋을 검증한 뒤 이미 선언된 트리거의 소환 목록에 넣는다.
		else if (!fields.empty() && "PATTERNSUMMONSPAWN" == fields[0])
		{
			BOSS_PATTERN_SUMMON_PATTERN_SPAWN spawn{};

			if ((fields.size() != 10u && fields.size() != 11u) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]) || !IsStableId(fields[4]) || !IsStableId(fields[5]) || fields[2] == fields[5])
			{
				m_strStatus = "Summon Pattern spawn identity is invalid";
				return false;
			}

			// 판단 49-1. 기준점이 명시된 소환 형식은 맵과 보스만 허용한다. 같은 세 좌표라도 맵 위치인지 보스 기준 오프셋인지 구별해 해석한다.
			if (fields.size() == 11u)
			{
				if (fields[10] != "MAP" && fields[10] != "BOSS")
				{
					m_strStatus = "Summon Pattern anchor kind is invalid";
					return false;
				}

				if (fields[10] == "MAP")
				{
					spawn.eAnchorKind = BOSS_PATTERN_SUMMON_ANCHOR_KIND::MAP;
				}
			}

			const float positionLimit = spawn.eAnchorKind == BOSS_PATTERN_SUMMON_ANCHOR_KIND::MAP ? 100000.f : 1000.f;

			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				if (!ParseNumber(fields[6u + axis], spawn.PositionOffset[axis]) ||
					!isfinite(spawn.PositionOffset[axis]) || abs(spawn.PositionOffset[axis]) > positionLimit)
				{
					m_strStatus = "Summon Pattern local offset is invalid";
					return false;
				}
			}

			if (!ParseNumber(fields[9], spawn.fYawOffsetDegrees) || !isfinite(spawn.fYawOffsetDegrees) ||
				abs(spawn.fYawOffsetDegrees) > 360.f)
			{
				m_strStatus = "Summon Pattern yaw offset is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Summon Pattern encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end())
			{
				m_strStatus = "Summon Pattern owner is missing";
				return false;
			}

			const auto trigger =
				Find_BootstrapField(owner->MechanicTriggers, fields, 3u, &BOSS_PATTERN_MECHANIC_TRIGGER::strTriggerId);

			if (trigger == owner->MechanicTriggers.end() ||
				trigger->eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SUMMON_PATTERNS ||
				trigger->PatternSpawns.size() >= KOUKU_SUMMON_MAX_PATTERN_SPAWNS ||
				(Find_BootstrapField(
					 trigger->PatternSpawns,
					 fields,
					 4u,
					 &BOSS_PATTERN_SUMMON_PATTERN_SPAWN::strSpawnId) != trigger->PatternSpawns.end()))
			{
				m_strStatus = "Summon Pattern trigger or spawn cardinality is invalid";
				return false;
			}

			spawn.strSpawnId = string(fields[4]);
			spawn.strPatternId = string(fields[5]);
			trigger->PatternSpawns.push_back(move(spawn));
		}
		// 판단 50. 자식 occurrence는 부모에 기록된 실행 순서로 붙는다. 반복 시작점을 지정한 경우 그 자식의 ID를 따로 보관해 반복 시 돌아갈 위치를 구별한다.
		else if (!fields.empty() && "PATTERNPARENTCHILD" == fields[0])
		{
			BOSS_PATTERN_PARENT_CHILD child;
			uint32_t loop = 0u;

			if (fields.size() != 8u || fields[1] != "ENCOUNTER_KOUKUSAYDON_G1" || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]) || !IsStableId(fields[4]) || fields[2] == fields[4] ||
				!ParseNumber(fields[5], child.iStartMs) || !ParseNumber(fields[6], child.iDurationMs) ||
				!child.iDurationMs || uint64_t(child.iStartMs) + child.iDurationMs > 600000u ||
				!ParseNumber(fields[7], loop) || loop > 1u)
			{
				m_strStatus = "Retained Parent child row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Parent encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end() || owner->ParentChildren.size() >= 128u ||
				(loop && !owner->strParentLoopStartOccurrenceId.empty()) ||
				(Find_BootstrapField(owner->ParentChildren, fields, 3u, &BOSS_PATTERN_PARENT_CHILD::strOccurrenceId) !=
				 owner->ParentChildren.end()) ||
				(!owner->ParentChildren.empty() &&
				 uint64_t(owner->ParentChildren.back().iStartMs) + owner->ParentChildren.back().iDurationMs >
					 child.iStartMs))
			{
				m_strStatus = "Parent child owner, order or loop is invalid";
				return false;
			}

			child.strOccurrenceId = fields[3];
			child.strPatternId = fields[4];

			if (loop)
			{
				owner->strParentLoopStartOccurrenceId = child.strOccurrenceId;
			}

			owner->ParentChildren.push_back(move(child));
		}
		// 판단 51. 쿠크 타임라인 수명은 소유 패턴에 한 번만 지정한다. 행의 지속시간이 유효해도 패턴이 존재하지 않거나 수명이 이미 설정됐으면 승인하지 않는다.
		else if (!fields.empty() && "PATTERNTIMELINE" == fields[0])
		{
			uint32_t lifetime = 0u;

			if (fields.size() != 4u || fields[1] != "ENCOUNTER_KOUKUSAYDON_G1" || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], lifetime) || lifetime == 0u || lifetime > 600000u)
			{
				m_strStatus = "Kouku row timeline lifetime is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Kouku row timeline encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end() || owner->iTimelineDurationMs)
			{
				m_strStatus = "Kouku row timeline owner is missing or duplicated";
				return false;
			}

			owner->iTimelineDurationMs = lifetime;
		}
		// 판단 52. 고정 시계는 대상 패턴을 찾은 다음 설정한다. 대상이 없거나 같은 고정 정책을 두 번 선언한 경우 별도의 타임라인을 만들지 않는다.
		else if (!fields.empty() && "PATTERNFIXEDTIMELINE" == fields[0])
		{
			if (fields.size() != 3u || !IsStableId(fields[1]) || !IsStableId(fields[2]))
			{
				m_strStatus = "Boss fixed timeline row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "Boss fixed timeline encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end() || owner->bFixedTimelineClock)
			{
				m_strStatus = "Boss fixed timeline pattern is missing or duplicated";
				return false;
			}

			owner->bFixedTimelineClock = true;
		}
		// 판단 53. 보스의 시작·종료 위치와 이동 시간대를 하나의 동작으로 읽는다. 소유 패턴이 맞아야 그 패턴의 보스 이동으로 붙일 수 있다.
		else if (!fields.empty() && "PATTERNBOSSMOTION" == fields[0])
		{
			BOSS_PATTERN_BOSS_MOTION motion;

			if (fields.size() != 12u || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], motion.iStartMs) || !ParseNumber(fields[4], motion.iEndMs) ||
				motion.iStartMs >= motion.iEndMs || motion.iEndMs > 600000u ||
				!ParseNumber(fields[11], motion.fYawDegrees) || !isfinite(motion.fYawDegrees) ||
				abs(motion.fYawDegrees) > 360.f)
			{
				m_strStatus = "Boss Motion row has invalid timing or yaw";
				return false;
			}

			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				if (!ParseNumber(fields[5u + axis], motion.StartPosition[axis]) ||
					!ParseNumber(fields[8u + axis], motion.EndPosition[axis]) ||
					!isfinite(motion.StartPosition[axis]) || !isfinite(motion.EndPosition[axis]) ||
					abs(motion.StartPosition[axis]) > 100000.f || abs(motion.EndPosition[axis]) > 100000.f)
				{
					m_strStatus = "Boss Motion position is invalid";
					return false;
				}
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end() || owner->BossMotion || owner->bResetBossToSpawn ||
				owner->strEncounterId != "ENCOUNTER_KOUKUSAYDON_G1")
			{
				return false;
			}

			owner->BossMotion = motion;
		}
		// 판단 54. 이동 키는 반드시 해당 패턴이 선언한 보스 이동에 이어져야 한다. 키 인덱스와 시각을 확인해 보간할 위치의 순서를 보존한다.
		else if (!fields.empty() && "PATTERNBOSSMOTIONKEY" == fields[0])
		{
			uint32_t index = 0u;
			BOSS_PATTERN_BOSS_MOTION_KEY key;

			if (fields.size() != 8u || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], index) || index >= 512u || !ParseNumber(fields[4], key.iTimeMs))
			{
				return false;
			}

			for (size_t axis = 0u; axis < key.Position.size(); ++axis)
			{
				if (!ParseNumber(fields[5u + axis], key.Position[axis]) || !isfinite(key.Position[axis]) ||
					abs(key.Position[axis]) > 100000.f)
				{
					m_strStatus = "Boss Motion key position is invalid";
					return false;
				}
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end() || !owner->BossMotion)
			{
				return false;
			}

			auto& motion = *owner->BossMotion;

			if (motion.Keys.size() != index || key.iTimeMs < motion.iStartMs || key.iTimeMs > motion.iEndMs ||
				(!motion.Keys.empty() && key.iTimeMs <= motion.Keys.back().iTimeMs))
			{
				m_strStatus = "Boss Motion keys must follow their owner in strictly increasing order";
				return false;
			}

			motion.Keys.push_back(key);
		}
		// 판단 55. 시작 위치로 되돌릴 때 방향까지 지정할 수 있다. 선택한 회전값이 유효하고 패턴이 확인됐을 때만 위치 복구를 활성화한다.
		else if (!fields.empty() && "PATTERNSPAWNRESET" == fields[0])
		{
			if ((4u != fields.size() && 5u != fields.size()) || fields[3] != "1")
			{
				m_strStatus = "Boss pattern spawn-reset row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == owners->second.end() || owner->bResetBossToSpawn || owner->BossMotion)
			{
				return false;
			}

			if (5u == fields.size())
			{
				float yaw = 0.f;

				if (!ParseNumber(fields[4], yaw) || !isfinite(yaw) || abs(yaw) > 360.f)
				{
					m_strStatus = "Boss pattern spawn-reset yaw is invalid";
					return false;
				}

				owner->ResetBossYawDegrees = yaw;
			}

			owner->bResetBossToSpawn = true;
		}
		// 판단 56. 월드 시퀀스는 인스턴스 ID와 발생별 위치·기준점을 갖는다. 동일한 자산의 여러 재생을 구분하도록 해당 패턴의 발생 목록에 따로 저장한다.
		else if (!fields.empty() && "PATTERNWORLDSEQUENCE" == fields[0])
		{
			BOSS_PATTERN_WORLD_SEQUENCE sequence{};

			if ((6u != fields.size() && 9u != fields.size() && 13u != fields.size() && 14u != fields.size() &&
				 15u != fields.size()) ||
				!IsStableId(fields[1]) || !IsStableId(fields[2]) || !ParseNumber(fields[3], sequence.iStartMs) ||
				!IsStableId(fields[4]) || !ParseNumber(fields[5], sequence.fPlaybackSpeed) ||
				!isfinite(sequence.fPlaybackSpeed) || sequence.fPlaybackSpeed < 0.05f || sequence.fPlaybackSpeed > 16.f)
			{
				m_strStatus = "Boss pattern world sequence row is invalid";
				return false;
			}

			if (9u <= fields.size() &&
				(!ParseNumber(fields[6], sequence.fPositionOffsetX) || !isfinite(sequence.fPositionOffsetX) ||
				 !ParseNumber(fields[7], sequence.fPositionOffsetY) || !isfinite(sequence.fPositionOffsetY) ||
				 !ParseNumber(fields[8], sequence.fPositionOffsetZ) || !isfinite(sequence.fPositionOffsetZ)))
			{
				m_strStatus = "Boss pattern world sequence position offset is invalid";
				return false;
			}

			// 판단 56-1. 확장 위치 형식은 맵 기준과 보스 시작 위치 기준을 가른다. 이 기준을 저장해야 같은 오프셋으로 보스를 두 번 이동시키지 않는다.
			if (13u <= fields.size())
			{
				if ((fields[9] != "NONE" && fields[9] != "BOSS_SPAWN") ||
					!ParseNumber(fields[10], sequence.fAnchorPositionX) || !isfinite(sequence.fAnchorPositionX) ||
					!ParseNumber(fields[11], sequence.fAnchorPositionY) || !isfinite(sequence.fAnchorPositionY) ||
					!ParseNumber(fields[12], sequence.fAnchorPositionZ) || !isfinite(sequence.fAnchorPositionZ))
				{
					m_strStatus = "Boss pattern world sequence anchor is invalid";
					return false;
				}

				sequence.bAnchorBossSpawn = fields[9] == "BOSS_SPAWN";
			}

			if (14u <= fields.size() && (!ParseNumber(fields[13], sequence.iDurationMs) || sequence.iDurationMs == 0u ||
										 sequence.iDurationMs > 600000u))
			{
				m_strStatus = "Boss pattern world sequence lifetime is invalid";
				return false;
			}

			if (15u == fields.size())
			{
				if (!IsStableId(fields[14]))
				{
					m_strStatus = "World source occurrence ID is invalid";
					return false;
				}

				sequence.strOccurrenceId = fields[14];
			}

			sequence.strInstanceId = string(fields[4]);

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == owners)
			{
				m_strStatus = "Boss pattern lane owner encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (m_BossPatterns.end() == owners || owners->second.end() == owner ||
				owner->WorldSequences.size() >= 128u ||
				(!sequence.strOccurrenceId.empty() &&
				 (ranges::find(
					  owner->WorldSequences,
					  sequence.strOccurrenceId,
					  &BOSS_PATTERN_WORLD_SEQUENCE::strOccurrenceId) != owner->WorldSequences.end())))
			{
				m_strStatus =
					"Boss pattern world sequence owner is missing, over capacity, or repeats an occurrence ID";
				return false;
			}

			owner->WorldSequences.push_back(move(sequence));
		}
		// 판단 57. 광기 표시를 저작한 월드 행은 먼저 선언된 큐 하나에 적용한다. 패턴이나 큐 식별자가 다르면 다른 시퀀스의 표시 정책을 바꾸지 않는다.
		else if (!fields.empty() && "PATTERNWORLDAUTHOREDMADNESS" == fields[0])
		{
			if (fields.size() != 4u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]))
			{
				return false;
			}

			const auto encounter = m_BossPatterns.find(string(fields[1]));

			if (encounter == m_BossPatterns.end())
			{
				return false;
			}

			const auto pattern =
				Find_BootstrapField(encounter->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == encounter->second.end())
			{
				return false;
			}

			const auto cue =
				Find_BootstrapField(pattern->WorldSequences, fields, 3u, &BOSS_PATTERN_WORLD_SEQUENCE::strOccurrenceId);

			if (cue == pattern->WorldSequences.end() || cue->bAuthoredMadness || !cue->iDurationMs)
			{
				return false;
			}

			cue->bAuthoredMadness = true;
		}
		// 판단 58. 월드 배치 행은 occurrence에 연결될 변환을 소유한다. 좌표 범위와 기준 큐를 확인하고 그 큐에만 배치 값을 적용한다.
		else if (!fields.empty() && "PATTERNWORLDPLACEMENT" == fields[0])
		{
			BOSS_PATTERN_WORLD_PLACEMENT placement;

			if (fields.size() != 13u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]))
			{
				m_strStatus = "World placement row width or occurrence identity is invalid";
				return false;
			}

			float* values[] = {
				&placement.fPositionX,
				&placement.fPositionY,
				&placement.fPositionZ,
				&placement.fRotationXDegrees,
				&placement.fRotationYDegrees,
				&placement.fRotationZDegrees,
				&placement.fScaleX,
				&placement.fScaleY,
				&placement.fScaleZ};

			for (size_t index = 0u; index < 9u; ++index)
			{
				if (!ParseNumber(fields[index + 4u], *values[index]) || !isfinite(*values[index]) ||
					(index < 3u   ? abs(*values[index]) > 100000.f
					 : index < 6u ? abs(*values[index]) > 36000.f
								  : *values[index] < .001f || *values[index] > 1000.f))
				{
					m_strStatus = "World placement transform is invalid or out of range";
					return false;
				}
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "World placement encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "World placement pattern is missing";
				return false;
			}

			const auto cue =
				Find_BootstrapField(pattern->WorldSequences, fields, 3u, &BOSS_PATTERN_WORLD_SEQUENCE::strOccurrenceId);

			if (cue == pattern->WorldSequences.end() || cue->Placement || !cue->SupportWindows.empty() ||
				cue->bAnchorBossSpawn || cue->fPositionOffsetX != 0.f || cue->fPositionOffsetY != 0.f ||
				cue->fPositionOffsetZ != 0.f || cue->fAnchorPositionX != 0.f || cue->fAnchorPositionY != 0.f ||
				cue->fAnchorPositionZ != 0.f)
			{
				m_strStatus =
					"World placement needs one unplaced occurrence with neutral legacy offsets and no support surface";
				return false;
			}

			cue->Placement = placement;
		}
		// 판단 59. 월드 시퀀스에 붙는 전투 몸체는 맞는 인카운터·패턴·큐를 찾아 따로 연결한다. 시각적 배치만 존재한다고 서버 판정 몸체가 생기지는 않는다.
		else if (!fields.empty() && "PATTERNWORLDCOMBAT" == fields[0])
		{
			BOSS_PATTERN_WORLD_COMBAT_BODY body;

			if (fields.size() != 9u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], body.iMaximumHp) || !body.iMaximumHp || body.iMaximumHp > 1000000000u ||
				!ParseNumber(fields[5], body.fCenterX) || !ParseNumber(fields[6], body.fCenterY) ||
				!ParseNumber(fields[7], body.fCenterZ) || !ParseNumber(fields[8], body.fRadiusM) ||
				!isfinite(body.fCenterX) || !isfinite(body.fCenterY) || !isfinite(body.fCenterZ) ||
				!isfinite(body.fRadiusM) || abs(body.fCenterX) > 100000.f || abs(body.fCenterY) > 100000.f ||
				abs(body.fCenterZ) > 100000.f || body.fRadiusM <= .001f || body.fRadiusM > 1000.f)
			{
				m_strStatus = "World combat body row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "World combat encounter is missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "World combat pattern is missing";
				return false;
			}

			const auto cue =
				Find_BootstrapField(pattern->WorldSequences, fields, 3u, &BOSS_PATTERN_WORLD_SEQUENCE::strOccurrenceId);

			if (cue == pattern->WorldSequences.end() || cue->CombatBody || cue->bAnchorBossSpawn ||
				!cue->SupportWindows.empty())
			{
				m_strStatus = "World combat body requires one stationary occurrence without a support surface";
				return false;
			}

			cue->CombatBody = body;
		}
		else if (!fields.empty() && "PATTERNWORLDSUPPORT" == fields[0])
		{
			BOSS_PATTERN_WORLD_SUPPORT_WINDOW support;

			// 판단 60. 지지면 ID와 시작·종료 틱을 먼저 읽는다. 시작보다 종료가 뒤에 있고 최대 18000틱 안에 들어야 발판의 수명이 성립한다.
			//   중심 XZ와 높이는 유한한 ±100000m 안, 반경은 양의 1000m 이하여야 한다. 실패하면 이 발판을 실행 데이터에 연결하지 않는다.
			if (fields.size() != 10u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], support.iStartOffsetTicks) ||
				!ParseNumber(fields[5], support.iEndOffsetTicks) ||
				support.iStartOffsetTicks >= support.iEndOffsetTicks || support.iEndOffsetTicks > 18000u ||
				!ParseNumber(fields[6], support.fCenterX) || !ParseNumber(fields[7], support.fCenterZ) ||
				!ParseNumber(fields[8], support.fHeightY) || !ParseNumber(fields[9], support.fRadiusM) ||
				!isfinite(support.fCenterX) || !isfinite(support.fCenterZ) || !isfinite(support.fHeightY) ||
				abs(support.fCenterX) > 100000.f || abs(support.fCenterZ) > 100000.f ||
				abs(support.fHeightY) > 100000.f || !isfinite(support.fRadiusM) || support.fRadiusM <= 0.f ||
				support.fRadiusM > 1000.f)
			{
				m_strStatus = "World support surface row is invalid";
				return false;
			}

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (owners == m_BossPatterns.end())
			{
				m_strStatus = "World support encounter missing";
				return false;
			}

			const auto pattern =
				Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == owners->second.end())
			{
				m_strStatus = "World support pattern missing";
				return false;
			}

			const auto cue =
				Find_BootstrapField(pattern->WorldSequences, fields, 3u, &BOSS_PATTERN_WORLD_SEQUENCE::strOccurrenceId);

			if (cue == pattern->WorldSequences.end() || cue->Placement || cue->CombatBody ||
				cue->SupportWindows.size() >= 32u ||
				support.iEndOffsetTicks > (static_cast<uint64_t>(cue->iDurationMs) * 30u + 999u) / 1000u ||
				(!cue->SupportWindows.empty() &&
				 support.iStartOffsetTicks < cue->SupportWindows.back().iEndOffsetTicks))
			{
				m_strStatus = "World support cue missing, windows overlap or exceed cue lifetime";
				return false;
			}

			cue->SupportWindows.push_back(support);
		}
		// 판단 61. 장면 프로필은 같은 패턴 안에서도 적용 구간별로 여러 개일 수 있어 목록에 붙인다. 소유 인카운터와 패턴을 확인한 뒤 해당 프로필을 추가한다.
		else if (!fields.empty() && "PATTERNSCENEPROFILE" == fields[0])
		{
			BOSS_PATTERN_SCENE_PROFILE profile{};

			if (7u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], profile.iStartMs) || !ParseNumber(fields[4], profile.iDurationMs) ||
				!ParseNumber(fields[5], profile.iBlendMs) || profile.iBlendMs > 600000u || !IsStableId(fields[6]))
			{
				m_strStatus = "Boss pattern scene profile row is invalid";
				return false;
			}

			profile.strProfileId = string(fields[6]);

			const auto owners = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == owners)
			{
				m_strStatus = "Boss pattern lane owner encounter is missing";
				return false;
			}

			const auto owner = Find_BootstrapField(owners->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (m_BossPatterns.end() == owners || owners->second.end() == owner || owner->SceneProfiles.size() >= 16u)
			{
				m_strStatus = "Boss pattern scene profile owner is missing or over capacity";
				return false;
			}

			owner->SceneProfiles.push_back(move(profile));
		}
		else if (!fields.empty() && "KOUKUMADNESS" == fields[0])
		{
			BOSS_ENCOUNTER_MADNESS_POLICY policy{};

			// 판단 62. 4열은 광기 최댓값과 광대 유지 시간까지, 12열은 여기에 피해·공·인형의 획득률과 배율·반경 및 특수 주기도 읽는다.
			//   각 백분율 상한과 유한한 양의 반경, 100~60000ms 주기를 먼저 만족해야 마지막 ID 삽입까지 도달한다. 같은 ID가 있으면 덮지 않고 이 정책 행을 거절한다.
			if ((4u != fields.size() && 12u != fields.size()) || !IsStableId(fields[1]) ||
				!ParseNumber(fields[2], policy.iMaximum) || 0u == policy.iMaximum || policy.iMaximum > 1000000u ||
				!ParseNumber(fields[3], policy.iClownHoldMs) || policy.iClownHoldMs > 600000u ||
				(12u == fields.size() &&
				 (!ParseNumber(fields[4], policy.iDamageGainPercent) || policy.iDamageGainPercent > 10000u ||
				  !ParseNumber(fields[5], policy.iBallGainPercent) || policy.iBallGainPercent > 100u ||
				  !ParseNumber(fields[6], policy.iBallMultiplierPercent) || policy.iBallMultiplierPercent > 10000u ||
				  !ParseNumber(fields[7], policy.fBallRadiusM) || !isfinite(policy.fBallRadiusM) ||
				  policy.fBallRadiusM <= 0.f || policy.fBallRadiusM > 20.f ||
				  !ParseNumber(fields[8], policy.iDollGainPercent) || policy.iDollGainPercent > 100u ||
				  !ParseNumber(fields[9], policy.iDollMultiplierPercent) || policy.iDollMultiplierPercent > 10000u ||
				  !ParseNumber(fields[10], policy.fDollRadiusM) || !isfinite(policy.fDollRadiusM) ||
				  policy.fDollRadiusM <= 0.f || policy.fDollRadiusM > 20.f ||
				  !ParseNumber(fields[11], policy.iSpecialIntervalMs) || policy.iSpecialIntervalMs < 100u ||
				  policy.iSpecialIntervalMs > 60000u)) ||
				!m_KoukuMadnessPolicies.emplace(string(fields[1]), policy).second)
			{
				m_strStatus = "KoukuSaydon madness policy row is invalid or duplicated";
				return false;
			}
		}
		// 판단 63. 패턴 전반의 높이 보정은 소유자별 한 번만 받는다. 중복 키를 먼저 걸러 같은 패턴에 서로 다른 보정값이 겹치지 않게 한다.
		else if (!fields.empty() && "PATTERNVERTICALOFFSET" == fields[0])
		{
			float verticalOffsetM = 0.f;

			if (4u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], verticalOffsetM) || !isfinite(verticalOffsetM) || 0.f == verticalOffsetM ||
				fabs(verticalOffsetM) > 100.f)
			{
				m_strStatus = "Boss pattern vertical-offset row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));
			const string ownerKey = string(fields[1]) + "\n" + string(fields[2]);

			if (m_BossPatterns.end() == ownerMap || !patternVerticalOffsetOwners.insert(ownerKey).second)
			{
				m_strStatus = "Boss pattern vertical-offset owner is missing or duplicated";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner || 0.f != owner->fVerticalOffsetM)
			{
				m_strStatus = "Boss pattern vertical-offset has no pattern owner or is duplicated";
				return false;
			}

			owner->fVerticalOffsetM = verticalOffsetM;
		}
		// 판단 64. 단계 높이는 패턴 전체의 높이와 보관 위치가 다르다. 지정한 단계까지 찾고 그 단계에 이미 값을 준 행이 없을 때만 반영한다.
		else if (!fields.empty() && "PATTERNSTAGEVERTICALOFFSET" == fields[0])
		{
			float verticalOffsetM = 0.f;

			if (5u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], verticalOffsetM) || !isfinite(verticalOffsetM) || 0.f == verticalOffsetM ||
				fabs(verticalOffsetM) > 100.f)
			{
				m_strStatus = "Boss pattern stage vertical-offset row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));
			const string ownerKey = string(fields[1]) + "\n" + string(fields[2]) + "\n" + string(fields[3]);

			if (m_BossPatterns.end() == ownerMap || !patternStageVerticalOffsetOwners.insert(ownerKey).second)
			{
				m_strStatus = "Boss pattern stage vertical-offset owner is missing or duplicated";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage vertical-offset has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage || 0.f != stage->fVerticalOffsetM)
			{
				m_strStatus = "Boss pattern stage vertical-offset has no stage owner or is duplicated";
				return false;
			}

			stage->fVerticalOffsetM = verticalOffsetM;
		}
		// 판단 65. 패턴 선택에는 분류·대상 정책·조준 정책과 허용 phase가 함께 필요하다. 지정 패턴에 정책이 한 번만 연결되도록 검사한다.
		else if (!fields.empty() && "PATTERNPOLICY" == fields[0])
		{
			BOSS_PATTERN_CATEGORY category = BOSS_PATTERN_CATEGORY::NORMAL;
			BOSS_PATTERN_TARGET_POLICY targetPolicy = BOSS_PATTERN_TARGET_POLICY::NONE;
			BOSS_PATTERN_AIM_POLICY aimPolicy = BOSS_PATTERN_AIM_POLICY::NONE;
			uint32_t minimumPhase = 0;
			uint32_t maximumPhase = 0;

			if (8u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseBossPatternCategory(fields[3], category) || !ParseNumber(fields[4], minimumPhase) ||
				!ParseNumber(fields[5], maximumPhase) || !ParseBossPatternTargetPolicy(fields[6], targetPolicy) ||
				!ParseBossPatternAimPolicy(fields[7], aimPolicy) || 0u == minimumPhase || maximumPhase < minimumPhase ||
				maximumPhase > 3u)
			{
				m_strStatus = "Boss pattern policy row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern policy has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);
			const string ownerKey = string(fields[1]) + "\n" + string(fields[2]);
			const bool targetNone = BOSS_PATTERN_TARGET_POLICY::NONE == targetPolicy;
			const bool aimNeedsNoTarget =
				BOSS_PATTERN_AIM_POLICY::NONE == aimPolicy || BOSS_PATTERN_AIM_POLICY::FACE_MOTION_ANCHOR == aimPolicy;
			const bool targetTracks = BOSS_PATTERN_TARGET_POLICY::NEAREST_EACH_TICK == targetPolicy;
			const bool aimTracks = BOSS_PATTERN_AIM_POLICY::TRACK_TARGET_EACH_TICK == aimPolicy;
			const bool targetLocks = BOSS_PATTERN_TARGET_POLICY::LOCK_NEAREST_ON_START == targetPolicy ||
									 BOSS_PATTERN_TARGET_POLICY::LOCK_RANDOM_ALIVE_ON_START == targetPolicy ||
									 BOSS_PATTERN_TARGET_POLICY::LOCK_RANDOM_ALIVE_BEHIND_ON_START == targetPolicy;
			const bool aimLocks = BOSS_PATTERN_AIM_POLICY::LOCK_FACING_ON_START == aimPolicy;
			const bool policyIsCoherent = (targetNone && aimNeedsNoTarget) || (targetTracks && aimTracks) ||
										  (targetLocks && (aimLocks || aimTracks));

			if (ownerMap->second.end() == owner || !patternPolicyOwners.insert(ownerKey).second || !policyIsCoherent)
			{
				m_strStatus = "Boss pattern policy has no owner, is duplicated, or is incoherent";
				return false;
			}

			owner->eCategory = category;
			owner->eTargetPolicy = targetPolicy;
			owner->eAimPolicy = aimPolicy;
			owner->iMinimumPhase = minimumPhase;
			owner->iMaximumPhase = maximumPhase;
		}
		// 판단 66. 원본 액션 ID·피격 형태 수·재사용 시간은 패턴 선택의 같은 원본 기록에 속한다. 소유 패턴을 확인한 뒤 ms·틱 값과 거리·회전 입력을 함께 기록한다.
		else if (!fields.empty() && "PATTERNSOURCE" == fields[0])
		{
			uint32_t primaryActionId = 0u;
			uint32_t shapeCount = 0u;
			uint32_t cooldownMs = 0u;
			uint32_t cooldownTicks = 0u;
			uint32_t rangeUnits = 0u;
			uint32_t approachUnits = 0u;
			uint32_t turnDegrees = 0u;

			if (10u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], primaryActionId) || !ParseNumber(fields[4], shapeCount) ||
				!ParseNumber(fields[5], cooldownMs) || !ParseNumber(fields[6], cooldownTicks) ||
				!ParseNumber(fields[7], rangeUnits) || !ParseNumber(fields[8], approachUnits) ||
				!ParseNumber(fields[9], turnDegrees) ||
				(0u == primaryActionId && "ENCOUNTER_KOUKUSAYDON_G1" != fields[1]) || shapeCount > 256u ||
				cooldownMs > 600000u || rangeUnits > 100000u || approachUnits > 100000u || turnDegrees > 360u ||
				cooldownTicks != static_cast<uint32_t>((static_cast<uint64_t>(cooldownMs) * 30u + 999u) / 1000u))
			{
				m_strStatus = "Boss pattern source timing row is invalid";
				return false;
			}

			auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern source timing has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);
			const string sourceOwnerKey = string(fields[1]) + "\n" + string(fields[2]);

			if (ownerMap->second.end() == owner || !patternSourceOwners.insert(sourceOwnerKey).second)
			{
				m_strStatus = "Boss pattern source timing has no owner or is duplicated";
				return false;
			}

			owner->iSourcePrimaryActionId = primaryActionId;
			owner->iSourceShapeCount = shapeCount;
			owner->iSourceCooldownMs = cooldownMs;
			owner->iSourceCooldownTicks = cooldownTicks;
			owner->iSourceRangeUnits = rangeUnits;
			owner->iSourceApproachUnits = approachUnits;
			owner->iSourceTurnDegrees = turnDegrees;
		}
		// 판단 67. 인카운터마다 시작 패턴 하나만 지정할 수 있다. 이미 입장 연출이 등록된 인카운터라면 뒤 행으로 교체하지 않고 중복 오류를 반환한다.
		else if (!fields.empty() && "ENCOUNTERINTRO" == fields[0])
		{
			if (3u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]))
			{
				m_strStatus = "Encounter intro row is invalid";
				return false;
			}

			const string introEncounterId(fields[1]);

			if (!m_IntroPatternIdByEncounter.emplace(introEncounterId, string(fields[2])).second)
			{
				m_strStatus = "Duplicate encounter intro row";
				return false;
			}
		}
		// 판단 68. 피날레는 부모 패턴과 보조 유령 패턴들의 ID를 함께 보관한다. 중복된 자식을 거절하고 대상 패턴이 실제로 존재한 후 피날레를 연결한다.
		else if (!fields.empty() && "PATTERNFINALE" == fields[0])
		{
			BOSS_PATTERN_FINALE finale{};

			if (fields.size() < 9u || fields.size() > 72u || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				"GHOST_PORTAL_LOOP" != fields[3] || !IsStableId(fields[4]) ||
				!ParseNumber(fields[5], finale.fSpawnHalfExtentsX) ||
				!ParseNumber(fields[6], finale.fSpawnHalfExtentsZ) ||
				!ParseNumber(fields[7], finale.iMaximumActiveGhosts) || !isfinite(finale.fSpawnHalfExtentsX) ||
				!isfinite(finale.fSpawnHalfExtentsZ) || finale.fSpawnHalfExtentsX < 1.f ||
				finale.fSpawnHalfExtentsX > 100.f || finale.fSpawnHalfExtentsZ < 1.f ||
				finale.fSpawnHalfExtentsZ > 100.f || finale.iMaximumActiveGhosts < 1u ||
				finale.iMaximumActiveGhosts > 64u)
			{
				m_strStatus = "Boss finale row is invalid";
				return false;
			}

			unordered_set<string> childPatternIds;

			for (size_t index = 8u; index < fields.size(); ++index)
			{
				if (!IsStableId(fields[index]) || !childPatternIds.emplace(fields[index]).second)
				{
					m_strStatus = "Boss finale child pattern identity is invalid or duplicated";
					return false;
				}

				finale.GhostPatternIds.emplace_back(fields[index]);
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss finale has no encounter owner";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner || BOSS_PATTERN_FINALE_KIND::NONE != owner->Finale.eKind)
			{
				m_strStatus = "Boss finale owner is missing or duplicated";
				return false;
			}

			finale.eKind = BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP;
			finale.strGhostArchetypeId = string(fields[4]);
			owner->Finale = move(finale);
		}
		// 판단 69. 피날레의 보조 실행과 포탈 재생은 각자 간격을 갖는다. 같은 인카운터·패턴 조합이 중복되지 않고 피날레 소유자가 맞을 때만 이 시간을 적용한다.
		else if (!fields.empty() && "PATTERNFINALEINTERVAL" == fields[0])
		{
			uint32_t auxiliaryMs = 0u, portalMs = 0u;

			if (5u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], auxiliaryMs) || auxiliaryMs > 600000u || !ParseNumber(fields[4], portalMs) ||
				portalMs > 600000u ||
				!patternFinaleIntervalOwners.emplace(string(fields[1]) + ":" + string(fields[2])).second)
			{
				m_strStatus = "Boss finale interval row is invalid or duplicated";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss finale interval has no encounter owner";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner || BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP != owner->Finale.eKind)
			{
				m_strStatus = "Boss finale interval has no declared finale owner";
				return false;
			}

			owner->Finale.iAuxiliarySpawnIntervalMs = auxiliaryMs;
			owner->Finale.iPortalSpawnIntervalMs = portalMs;
		}
		else if (!fields.empty() && "PATTERNMOTION" == fields[0])
		{
			BOSS_PATTERN_MOTION motion{};

			if (14u != fields.size() && 15u != fields.size())
			{
				m_strStatus = "Boss pattern motion row is invalid";
				return false;
			}

			const bool leapsToTarget = "LEAP_TO_TARGET" == fields[3];

			// 판단 70. 소유 ID와 도약 방식은 앵커 또는 표적 도약이어야 한다. 착지 좌표·정점 높이·이동 단계 및 이륙/이동 구간을 차례로 읽는다.
			//   좌표가 유한하고 높이가 0~200m의 양수이며 이동 단계가 0이 아니어야 한다. 두 시간 구간 각각 시작이 종료보다 앞서야 하고, 실패한 모션은 채택하지 않는다.
			if (!IsStableId(fields[1]) || !IsStableId(fields[2]) || ("LEAP_TO_ANCHOR" != fields[3] && !leapsToTarget) ||
				!IsStableId(fields[4]) || !ParseNumber(fields[5], motion.fLandingX) ||
				!ParseNumber(fields[6], motion.fLandingY) || !ParseNumber(fields[7], motion.fLandingZ) ||
				!ParseNumber(fields[8], motion.fApexHeight) || !ParseNumber(fields[9], motion.iTravelStageIndex) ||
				!ParseNumber(fields[10], motion.iTakeoffStartMs) || !ParseNumber(fields[11], motion.iTakeoffEndMs) ||
				!ParseNumber(fields[12], motion.iTravelStartMs) || !ParseNumber(fields[13], motion.iTravelEndMs) ||
				!isfinite(motion.fLandingX) || !isfinite(motion.fLandingY) || !isfinite(motion.fLandingZ) ||
				!isfinite(motion.fApexHeight) || motion.fApexHeight <= 0.f || motion.fApexHeight > 200.f ||
				0u == motion.iTravelStageIndex || motion.iTakeoffStartMs >= motion.iTakeoffEndMs ||
				motion.iTravelStartMs >= motion.iTravelEndMs)
			{
				m_strStatus = "Boss pattern motion row is invalid";
				return false;
			}

			// 판단 71. 이륙 전 앵커 이동은 앵커로 도약하며 별도 이륙 전 시간이 있는 동작에서만 성립한다. 대상 추적 도약이나 이륙 준비 시간이 없는 경우에는 허용하지 않는다.
			if (15u == fields.size())
			{
				uint32_t moveToAnchor = 0u;

				if (!ParseNumber(fields[14], moveToAnchor) || moveToAnchor > 1u ||
					(1u == moveToAnchor && (leapsToTarget || 0u == motion.iTakeoffStartMs)))
				{
					m_strStatus = "Boss pre-takeoff movement is invalid";
					return false;
				}

				motion.bMoveToAnchorBeforeTakeoff = 1u == moveToAnchor;
			}

			motion.eKind =
				leapsToTarget ? BOSS_PATTERN_MOTION_KIND::LEAP_TO_TARGET : BOSS_PATTERN_MOTION_KIND::LEAP_TO_ANCHOR;
			motion.strAnchorId = string(fields[4]);

			const string motionEncounterId(fields[1]);
			auto& motionPatterns = m_BossPatterns[motionEncounterId];
			const auto owner = Find_BootstrapField(motionPatterns, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (owner == motionPatterns.end() || BOSS_PATTERN_MOTION_KIND::NONE != owner->Motion.eKind)
			{
				m_strStatus = "Boss pattern motion has no owner or is duplicated";
				return false;
			}

			owner->Motion = move(motion);
		}
		else if (!fields.empty() && "PATTERNSTAGE" == fields[0])
		{
			BOSS_PATTERN_STAGE_DEFINITION stage{};
			uint32_t stageIndex = 0u;

			// Read-JsonDocument로 읽은 저작 값은 publisher가 PATTERNSTAGE의 고정 열로 쓴다.
			// 크기를 먼저 확인해야 각 파서가 행 안에서 읽으며, 실패한 지역 stage는 owner에 추가되지 않는다.
			if ((fields.size() != 22u && fields.size() != 24u) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], stageIndex) || !IsStableId(fields[4]) || !IsStableId(fields[5]) ||
				!ParseBossPatternStageKind(fields[6], stage.eStageKind) || !ParseNumber(fields[7], stage.iDurationMs) ||
				stage.iDurationMs == 0u || !ParsePatternStageHitShape(fields, stage) ||
				!ParsePatternStageHitSchedule(fields, stage) || !ParsePatternStagePlayerResponse(fields, stage))
			{
				m_strStatus = "Boss pattern stage row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern stage has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner || stageIndex != owner->Stages.size() ||
				stageIndex >= owner->iExpectedStageCount)
			{
				m_strStatus = "Boss pattern stage does not follow its pattern";
				return false;
			}

			stage.strStageId = fields[4];
			stage.strActionId = fields[5];
			stage.strDamageProfileId = "-" == fields[17] ? "" : string(fields[17]);
			owner->Stages.push_back(move(stage));
		}
		// 판단 72. 단계별 명중 시각은 타격 순번대로 보관해야 한다. 소유 단계와 기대 순번을 확인한 시각만 벡터의 다음 명중 오프셋으로 추가한다.
		else if (!fields.empty() && "PATTERNSTAGEHITOFFSET" == fields[0])
		{
			uint32_t hitIndex = 0u;
			uint32_t hitOffsetMs = 0u;

			if (6u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], hitIndex) || !ParseNumber(fields[5], hitOffsetMs))
			{
				m_strStatus = "Boss pattern stage hit offset row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern stage hit offset has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage hit offset has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage || hitIndex != stage->HitOffsetsMs.size() ||
				hitIndex >= stage->iHitCount || hitOffsetMs >= stage->iDurationMs ||
				(!stage->HitOffsetsMs.empty() && hitOffsetMs <= stage->HitOffsetsMs.back()))
			{
				m_strStatus = "Boss pattern stage hit offsets are not ordered or owned";
				return false;
			}

			stage->HitOffsetsMs.push_back(hitOffsetMs);
		}
		// 판단 73. 피격 기준과 활성 시간은 서버가 어느 위치·시각의 도형을 쓸지 정한다. 이를 소유할 공격 단계를 찾아 기준 회전과 활성 구간을 그 단계에만 저장한다.
		else if (!fields.empty() && "PATTERNSTAGEHITAUTHORITY" == fields[0])
		{
			BOSS_PATTERN_HIT_ANCHOR_KIND anchorKind = BOSS_PATTERN_HIT_ANCHOR_KIND::BOSS_CURRENT;
			BOSS_PATTERN_HIT_ACTIVATION_KIND activationKind = BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE;
			float forwardOffsetM = 0.f;
			float rightOffsetM = 0.f;
			float yawOffsetDegrees = 0.f;
			uint32_t startMs = 0u;
			uint32_t lifetimeMs = 0u;

			if (12u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseBossPatternHitAnchorKind(fields[4], anchorKind) || !ParseNumber(fields[5], forwardOffsetM) ||
				!ParseNumber(fields[6], rightOffsetM) || !ParseNumber(fields[7], yawOffsetDegrees) ||
				!ParseBossPatternHitActivationKind(fields[8], activationKind) || !ParseNumber(fields[9], startMs) ||
				!ParseNumber(fields[10], lifetimeMs) ||
				((BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW == activationKind && "ONCE" != fields[11]) ||
				 (BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE == activationKind && "NONE" != fields[11])) ||
				!isfinite(forwardOffsetM) || !isfinite(rightOffsetM) || !isfinite(yawOffsetDegrees) ||
				fabs(forwardOffsetM) > 1000.f || fabs(rightOffsetM) > 1000.f || fabs(yawOffsetDegrees) > 360.f)
			{
				m_strStatus = "Boss pattern stage hit authority row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern stage hit authority has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage hit authority has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage || BOSS_PATTERN_HIT_SHAPE::NONE == stage->eHitShape ||
				BOSS_PATTERN_HIT_ANCHOR_KIND::BOSS_CURRENT != stage->eHitAnchorKind ||
				0.f != stage->fHitAnchorForwardOffsetM || 0.f != stage->fHitAnchorRightOffsetM ||
				0.f != stage->fHitAnchorYawOffsetDegrees ||
				BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE != stage->eHitActivationKind ||
				0u != stage->iHitActivationStartMs || 0u != stage->iHitActivationLifetimeMs ||
				(BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW == activationKind &&
				 (0u == lifetimeMs || static_cast<uint64_t>(startMs) + lifetimeMs > stage->iDurationMs)))
			{
				m_strStatus = "Boss pattern stage hit authority is duplicated or not owned";
				return false;
			}

			stage->eHitAnchorKind = anchorKind;
			stage->fHitAnchorForwardOffsetM = forwardOffsetM;
			stage->fHitAnchorRightOffsetM = rightOffsetM;
			stage->fHitAnchorYawOffsetDegrees = yawOffsetDegrees;
			stage->eHitActivationKind = activationKind;
			stage->iHitActivationStartMs = startMs;
			stage->iHitActivationLifetimeMs = lifetimeMs;
		}
		// 판단 74. 부위 피해 정책은 경로상의 임의 패턴이 아닌 지정한 액션 단계에 속한다. 단계 소유 키 중복과 정책 값을 확인한 뒤 기존 단계에 연결한다.
		else if (!fields.empty() && "PATTERNSTAGEPARTDAMAGE" == fields[0])
		{
			BOSS_PATTERN_PART_DAMAGE_POLICY policy = BOSS_PATTERN_PART_DAMAGE_POLICY::NORMAL;

			if (5u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseBossPatternPartDamagePolicy(fields[4], policy))
			{
				m_strStatus = "Boss pattern stage part-damage row is invalid";
				return false;
			}

			const string ownerKey = string(fields[1]) + "\n" + string(fields[2]) + "\n" + string(fields[3]);
			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap || !patternStagePartDamageOwners.insert(ownerKey).second)
			{
				m_strStatus = "Boss pattern stage part-damage owner is missing or duplicated";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage part-damage has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage)
			{
				m_strStatus = "Boss pattern stage part-damage has no stage owner";
				return false;
			}

			stage->ePartDamagePolicy = policy;
		}
		// 판단 75. 카운터 대리 판정은 보스 몸체에서의 앞·오른쪽 오프셋과 범위가 있어야 한다. 지름·각도 조건을 통과한 도형만 해당 단계에 저장한다.
		else if (!fields.empty() && "PATTERNSTAGECOUNTERPROXY" == fields[0])
		{
			BOSS_PATTERN_COUNTER_PROXY_KIND kind = BOSS_PATTERN_COUNTER_PROXY_KIND::NONE;
			float forwardOffsetM = 0.f;
			float rightOffsetM = 0.f;
			float radiusM = 0.f;
			float arcDegrees = 0.f;

			if (9u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseBossPatternCounterProxyKind(fields[4], kind) || !ParseNumber(fields[5], forwardOffsetM) ||
				!ParseNumber(fields[6], rightOffsetM) || !ParseNumber(fields[7], radiusM) ||
				!ParseNumber(fields[8], arcDegrees) || !isfinite(forwardOffsetM) || !isfinite(rightOffsetM) ||
				!isfinite(radiusM) || !isfinite(arcDegrees))
			{
				m_strStatus = "Boss pattern stage counter-proxy row is invalid";
				return false;
			}

			const bool validCircle = BOSS_PATTERN_COUNTER_PROXY_KIND::BOSS_LOCAL_CIRCLE == kind &&
									 fabs(forwardOffsetM) <= 20.f && fabs(rightOffsetM) <= 20.f && radiusM > 0.f &&
									 radiusM <= 20.f && 0.f == arcDegrees;
			const bool validForwardArc = BOSS_PATTERN_COUNTER_PROXY_KIND::BOSS_FORWARD_ARC == kind &&
										 0.f == forwardOffsetM && 0.f == rightOffsetM && 0.f == radiusM &&
										 180.f == arcDegrees;

			if (!validCircle && !validForwardArc)
			{
				m_strStatus = "Boss pattern stage counter-proxy geometry is invalid";
				return false;
			}

			const string ownerKey = string(fields[1]) + "\n" + string(fields[2]) + "\n" + string(fields[3]);
			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap || !patternStageCounterProxyOwners.insert(ownerKey).second)
			{
				m_strStatus = "Boss pattern stage counter-proxy owner is missing or duplicated";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage counter-proxy has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage || stage->bHasCounterProxy)
			{
				m_strStatus = "Boss pattern stage counter-proxy has no stage owner or is duplicated";
				return false;
			}

			stage->bHasCounterProxy = true;
			stage->eCounterProxyKind = kind;
			stage->fCounterProxyForwardOffsetM = forwardOffsetM;
			stage->fCounterProxyRightOffsetM = rightOffsetM;
			stage->fCounterProxyRadiusM = radiusM;
			stage->fCounterProxyArcDegrees = arcDegrees;
		}
		// 판단 76. 임계치에 따른 보스 반응은 소유 단계별로 한 번 선언한다. 단계 ID와 반응 조합이 맞는지 확인해 그 단계의 판정 결과로 연결한다.
		else if (!fields.empty() && "PATTERNSTAGERESPONSE" == fields[0])
		{
			BOSS_PATTERN_BOSS_RESPONSE_KIND kind = BOSS_PATTERN_BOSS_RESPONSE_KIND::NONE;
			uint32_t threshold = 0u;

			if (6u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseBossPatternBossResponseKind(fields[4], kind) || !ParseNumber(fields[5], threshold) ||
				0u == threshold)
			{
				m_strStatus = "Boss pattern stage response row is invalid";
				return false;
			}

			const string ownerKey = string(fields[1]) + "\n" + string(fields[2]) + "\n" + string(fields[3]);
			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap || !patternStageBossResponseOwners.insert(ownerKey).second)
			{
				m_strStatus = "Boss pattern stage response owner is missing or duplicated";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage response has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage || BOSS_PATTERN_BOSS_RESPONSE_KIND::NONE != stage->eBossResponseKind ||
				0u != stage->iBossResponseThreshold)
			{
				m_strStatus = "Boss pattern stage response has no stage owner or is duplicated";
				return false;
			}

			stage->eBossResponseKind = kind;
			stage->iBossResponseThreshold = threshold;
		}
		/* PATTERN 뒤, step 앞에서 빈 span 목록을 만들고 후속 행이 순서대로 채운다. */
		// 판단 77. 회전 목록의 머리 행은 체력 구간과 선택 방식을 정의한다. 같은 ID가 있으면 중복 목록을 만들지 않고 거절한다.
		else if (!fields.empty() && "PATTERNROTATION" == fields[0])
		{
			uint32_t fromBar = 0u;
			uint32_t toBar = 0u;
			uint32_t stepCount = 0u;
			BOSS_PATTERN_ROTATION_SELECTION_MODE selectionMode =
				BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_INTRO_THEN_WEIGHTED;

			if (7u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], fromBar) || !ParseNumber(fields[4], toBar) ||
				!ParseBossPatternRotationSelectionMode(fields[5], selectionMode) ||
				!ParseNumber(fields[6], stepCount) || 0u == stepCount || stepCount > 32u || fromBar <= toBar)
			{
				m_strStatus = "Boss pattern rotation row is invalid";
				return false;
			}

			vector<BOSS_PATTERN_ROTATION_DEFINITION>& rotations = m_BossPatternRotations[string(fields[1])];

			for (const BOSS_PATTERN_ROTATION_DEFINITION& existing : rotations)
			{
				if (existing.strRotationId == fields[2])
				{
					m_strStatus = "Boss pattern rotation ID is duplicated";
					return false;
				}
			}

			BOSS_PATTERN_ROTATION_DEFINITION staged{};
			staged.strEncounterId = fields[1];
			staged.strRotationId = fields[2];
			staged.eSelectionMode = selectionMode;
			staged.iFromHealthBar = fromBar;
			staged.iToHealthBar = toBar;
			staged.iExpectedStepCount = stepCount;
			rotations.push_back(move(staged));
		}
		/* v20 weighted 행은 weight·enabled를 소유하며 고유한 순번으로 WEIGHTED_POOL에만 연결한다. */
		// 판단 78. 가중 후보는 해당 인카운터의 일반 패턴으로 연결돼야 한다. 후보 번호·가중치·활성값을 검증한 뒤 지정 회전 목록에만 추가한다.
		else if (!fields.empty() && "PATTERNROTATIONCANDIDATE" == fields[0])
		{
			uint32_t candidateIndex = 0u;
			uint32_t selectionWeight = 0u;
			uint32_t enabled = 0u;

			if (7u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], candidateIndex) || !IsStableId(fields[4]) ||
				!ParseNumber(fields[5], selectionWeight) || 0u == selectionWeight || selectionWeight > 100000u ||
				!ParseNumber(fields[6], enabled) || enabled > 1u)
			{
				m_strStatus = "Boss pattern rotation candidate row is invalid";
				return false;
			}

			const auto patternMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == patternMap ||
				patternMap->second.end() == Find_NormalPattern(patternMap->second, fields[4]))
			{
				m_strStatus = "Boss pattern rotation candidate names no normal pattern";
				return false;
			}

			const auto rotationMap = m_BossPatternRotations.find(string(fields[1]));

			if (m_BossPatternRotations.end() == rotationMap)
			{
				m_strStatus = "Boss pattern rotation candidate has no span";
				return false;
			}

			const auto rotation =
				Find_BootstrapField(rotationMap->second, fields, 2u, &BOSS_PATTERN_ROTATION_DEFINITION::strRotationId);

			if (rotationMap->second.end() == rotation ||
				BOSS_PATTERN_ROTATION_SELECTION_MODE::WEIGHTED_POOL != rotation->eSelectionMode ||
				candidateIndex != rotation->Candidates.size() || candidateIndex >= rotation->iExpectedStepCount ||
				rotation->Candidates.end() != Find_BootstrapField(
												  rotation->Candidates,
												  fields,
												  4u,
												  &BOSS_PATTERN_ROTATION_CANDIDATE::strPatternId))
			{
				m_strStatus = "Boss pattern rotation candidates violate the managed tagged union";
				return false;
			}

			BOSS_PATTERN_ROTATION_CANDIDATE candidate{};
			candidate.strPatternId = fields[4];
			candidate.iSelectionWeight = selectionWeight;
			candidate.bEnabled = 0u != enabled;
			rotation->Candidates.push_back(move(candidate));
		}
		/* 자신의 span과 pattern이 이미 읽힌 뒤 step을 순서대로 추가한다. */
		// 판단 79. 순서형 회전은 명시한 단계 순번을 지켜 일반 패턴 ID를 추가한다. 없는 패턴이나 순서가 끊긴 행으로 실행 커서를 만들지 않는다.
		else if (!fields.empty() && "PATTERNROTATIONSTEP" == fields[0])
		{
			uint32_t stepIndex = 0u;

			if (5u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], stepIndex) || !IsStableId(fields[4]))
			{
				m_strStatus = "Boss pattern rotation step row is invalid";
				return false;
			}

			const auto patternMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == patternMap ||
				patternMap->second.end() == Find_NormalPattern(patternMap->second, fields[4]))
			{
				m_strStatus = "Boss pattern rotation step names no normal pattern";
				return false;
			}

			const auto rotationMap = m_BossPatternRotations.find(string(fields[1]));

			if (m_BossPatternRotations.end() == rotationMap)
			{
				m_strStatus = "Boss pattern rotation step has no span";
				return false;
			}

			const auto rotation =
				Find_BootstrapField(rotationMap->second, fields, 2u, &BOSS_PATTERN_ROTATION_DEFINITION::strRotationId);

			if (rotationMap->second.end() == rotation ||
				(BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_INTRO_THEN_WEIGHTED != rotation->eSelectionMode &&
				 BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_LOOP != rotation->eSelectionMode) ||
				stepIndex != rotation->PatternIds.size() || stepIndex >= rotation->iExpectedStepCount)
			{
				m_strStatus = "Boss pattern rotation steps violate the legacy tagged union";
				return false;
			}

			rotation->PatternIds.emplace_back(fields[4]);
		}
		// 판단 80. 체력·게임 phase 창은 이 구간에서 사용할 후보 수와 범위를 정한다. 이미 정의한 회전과 경계가 맞는지 대조해 다른 구간과 혼동하지 않게 한다.
		else if (!fields.empty() && "PATTERNROTATIONWINDOW" == fields[0])
		{
			uint32_t gameplayPhase = 0u;
			uint32_t fromBar = 0u;
			uint32_t toBar = 0u;
			uint32_t candidateCount = 0u;

			if (9u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], gameplayPhase) || 0u == gameplayPhase || gameplayPhase > 3u ||
				!IsStableId(fields[5]) || !ParseNumber(fields[6], fromBar) || !ParseNumber(fields[7], toBar) ||
				fromBar <= toBar || !ParseNumber(fields[8], candidateCount) || 0u == candidateCount ||
				candidateCount > 32u)
			{
				m_strStatus = "Boss pattern rotation window row is invalid";
				return false;
			}

			const auto rotationMap = m_BossPatternRotations.find(string(fields[1]));

			if (m_BossPatternRotations.end() == rotationMap)
			{
				m_strStatus = "Boss pattern rotation window has no span";
				return false;
			}

			const auto rotation =
				Find_BootstrapField(rotationMap->second, fields, 2u, &BOSS_PATTERN_ROTATION_DEFINITION::strRotationId);

			if (rotationMap->second.end() == rotation ||
				(BOSS_PATTERN_ROTATION_SELECTION_MODE::WEIGHTED_POOL != rotation->eSelectionMode &&
				 BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_LOOP != rotation->eSelectionMode) ||
				rotation->Window.Is_Defined() || fromBar != rotation->iFromHealthBar ||
				toBar != rotation->iToHealthBar || candidateCount != rotation->iExpectedStepCount)
			{
				m_strStatus = "Boss pattern rotation window mismatches its managed span";
				return false;
			}

			for (const BOSS_PATTERN_ROTATION_DEFINITION& existing : rotationMap->second)
			{
				if (!existing.Window.Is_Defined())
				{
					continue;
				}

				if (existing.Window.strWindowId == fields[3] || existing.Window.strSelectionSetId == fields[5])
				{
					m_strStatus = "Boss pattern rotation managed window identity is duplicated";
					return false;
				}
			}

			rotation->Window.strWindowId = fields[3];
			rotation->Window.iGameplayPhase = gameplayPhase;
			rotation->Window.strSelectionSetId = fields[5];
			rotation->Window.iFromHealthBar = fromBar;
			rotation->Window.iToHealthBar = toBar;
			rotation->Window.iExpectedCandidateCount = candidateCount;
		}
		// 판단 81. 쿠크의 패턴 표적은 관문과 보스 배치 ID를 함께 보관한다. 같은 패턴에 다른 표적을 재선언하거나 유효하지 않은 관문을 지정하면 거절한다.
		else if (!fields.empty() && "PATTERNTARGET" == fields[0])
		{
			if (fields.size() != 4u || !IsStableId(fields[1]) || !IsStableId(fields[3]) ||
				(fields[2] != "GATE1" && fields[2] != "GATE2" && fields[2] != "GATE3" && fields[2] != "BINGO"))
			{
				m_strStatus = "KoukuSaydon pattern target is invalid";
				return false;
			}

			BOSS_PATTERN_DEFINITION* owner = nullptr;

			for (auto& [encounter, patterns] : m_BossPatterns)
			{
				for (auto& pattern : patterns)
				{
					if (pattern.strPatternId == fields[1])
					{
						owner = &pattern;
					}
				}
			}

			if (!owner || !owner->strGateId.empty())
			{
				m_strStatus = "KoukuSaydon pattern target owner is missing or duplicated";
				return false;
			}

			owner->strGateId = fields[2];
			owner->strTargetBossPlacementId = fields[3];
		}
		else if (!fields.empty() && "RAIDGATE" == fields[0])
		{
			if (!Parse_KoukuRaidGate(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "RAIDBINGOSPECIAL" == fields[0])
		{
			if (!Parse_KoukuBingoSpecial(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "RAIDFLOWSTEP" == fields[0])
		{
			if (!Parse_KoukuRaidFlowStep(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "RAIDFLOWGROUP" == fields[0])
		{
			if (!Parse_KoukuRaidFlowGroup(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "RAIDARRIVAL" == fields[0])
		{
			if (!Parse_KoukuRaidArrival(fields))
			{
				return false;
			}
		}
		// 판단 82. 묶음 ID 하나가 인카운터와 관문을 소유한다. 이미 등록한 ID를 다시 받지 않아 뒤따르는 멤버가 둘 중 어느 묶음에 속하는지 모호해지지 않게 한다.
		else if (!fields.empty() && "PATTERNBUNDLE" == fields[0])
		{
			if (fields.size() != 4u || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				(fields[3] != "GATE1" && fields[3] != "GATE2" && fields[3] != "GATE3" && fields[3] != "BINGO") ||
				m_BossPatternBundles.contains(string(fields[1])))
			{
				m_strStatus = "KoukuSaydon bundle is invalid or duplicated";
				return false;
			}

			BOSS_PATTERN_BUNDLE_DEFINITION bundle;
			bundle.strBundleId = fields[1];
			bundle.strEncounterId = fields[2];
			bundle.strGateId = fields[3];
			m_BossPatternBundles.emplace(bundle.strBundleId, move(bundle));
		}
		// 판단 83. 묶음 멤버는 패턴·배치 참조와 시작 오프셋을 같은 행에서 연결한다. 소유 묶음과 등록 가능한 수를 확인한 뒤 그 순서대로 추가한다.
		else if (!fields.empty() && "PATTERNBUNDLEMEMBER" == fields[0])
		{
			uint32_t offset = 0u;

			if (fields.size() != 6u || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!IsStableId(fields[4]) || !ParseNumber(fields[5], offset) || offset > 600000u)
			{
				m_strStatus = "KoukuSaydon bundle member is invalid";
				return false;
			}

			auto bundle = m_BossPatternBundles.find(string(fields[1]));

			if (bundle == m_BossPatternBundles.end() ||
				bundle->second.Members.size() >= LostArk::Shared::MAX_KOUKUSAYDON_BUNDLE_MEMBERS)
			{
				m_strStatus = "KoukuSaydon bundle member owner or count is invalid";
				return false;
			}

			for (const auto& member : bundle->second.Members)
			{
				if (member.strMemberId == fields[2] || member.strPatternId == fields[3] ||
					member.strTargetBossPlacementId == fields[4])
				{
					m_strStatus = "KoukuSaydon bundle member or actor is duplicated";
					return false;
				}
			}

			bundle->second.Members.push_back({string(fields[2]), string(fields[3]), string(fields[4]), offset});
		}
		// 판단 84. 인카운터의 연속 패턴은 단계 수와 단계 간 추적 시간을 선행 선언한다. 같은 인카운터에 두 번째 시퀀스를 등록하지 않는다.
		else if (!fields.empty() && "PATTERNSEQUENCE" == fields[0])
		{
			uint32_t interStepPursuitMs = 0u;
			uint32_t stepCount = 0u;

			if ((6u != fields.size() && 7u != fields.size()) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				(7u == fields.size() && "NONE" != fields[6] && !IsStableId(fields[6])) ||
				("ORDERED_ONCE_THEN_IDLE" != fields[3] && "HEALTH_BAR_ROTATIONS" != fields[3]) ||
				!ParseNumber(fields[4], interStepPursuitMs) || interStepPursuitMs < 100u ||
				interStepPursuitMs > 10000u || !ParseNumber(fields[5], stepCount) || 0u == stepCount ||
				stepCount > LostArk::Shared::MAX_VALTAN_PATTERN_FLOW_SLOTS ||
				m_BossPatternSequences.contains(string(fields[1])))
			{
				m_strStatus = "Boss pattern sequence row is invalid or duplicated";
				return false;
			}

			BOSS_PATTERN_SEQUENCE_DEFINITION sequence{};
			sequence.strEncounterId = fields[1];
			sequence.strSequenceId = fields[2];

			if (7u == fields.size() && "NONE" != fields[6])
			{
				sequence.strEntranceCinematicPatternId = fields[6];
			}

			sequence.eMode = "HEALTH_BAR_ROTATIONS" == fields[3] ? BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS
																 : BOSS_PATTERN_SEQUENCE_MODE::ORDERED_ONCE_THEN_IDLE;
			sequence.iInterStepPursuitMs = interStepPursuitMs;
			sequence.iInterStepPursuitTicks =
				static_cast<uint32_t>((static_cast<uint64_t>(interStepPursuitMs) * 30u + 999u) / 1000u);
			sequence.iExpectedStepCount = stepCount;
			m_BossPatternSequences.emplace(sequence.strEncounterId, move(sequence));
		}
		// 판단 85. 패턴 ID와 그 뒤의 추적 시간을 같은 순번에 넣는다. 단계가 빠지거나 중복되지 않아야 ms와 고정 틱으로 변환한 시간이 같은 전이를 가리킨다.
		else if (!fields.empty() && "PATTERNSEQUENCESTEP" == fields[0])
		{
			uint32_t stepIndex = 0u;
			uint32_t pursuitAfterMs = 0u;

			if ((5u != fields.size() && 6u != fields.size()) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], stepIndex) || !IsStableId(fields[4]))
			{
				m_strStatus = "Boss pattern sequence step row is invalid";
				return false;
			}

			const auto sequence = m_BossPatternSequences.find(string(fields[1]));
			const auto patternMap = m_BossPatterns.find(string(fields[1]));
			const bool hasPattern =
				patternMap != m_BossPatterns.end() &&
				patternMap->second.end() !=
					Find_BootstrapField(patternMap->second, fields, 4u, &BOSS_PATTERN_DEFINITION::strPatternId);
			const bool hasNextStep =
				m_BossPatternSequences.end() != sequence && stepIndex + 1u < sequence->second.iExpectedStepCount;

			if (6u == fields.size() &&
				(!ParseNumber(fields[5], pursuitAfterMs) || (hasNextStep && pursuitAfterMs > 10000u) ||
				 (!hasNextStep && 0u != pursuitAfterMs)))
			{
				m_strStatus = "Boss pattern sequence transition pursuit is invalid";
				return false;
			}

			if (m_BossPatternSequences.end() == sequence || sequence->second.strSequenceId != fields[2] ||
				stepIndex != sequence->second.PatternIds.size() || stepIndex >= sequence->second.iExpectedStepCount ||
				!hasPattern)
			{
				m_strStatus = "Boss pattern sequence steps violate their ordered contract";
				return false;
			}

			sequence->second.PatternIds.emplace_back(fields[4]);

			if (hasNextStep)
			{
				if (5u == fields.size())
				{
					pursuitAfterMs = sequence->second.iInterStepPursuitMs;
				}

				sequence->second.TransitionPursuitMs.push_back(pursuitAfterMs);
				sequence->second.TransitionPursuitTicks.push_back(
					static_cast<uint32_t>((static_cast<uint64_t>(pursuitAfterMs) * 30u + 999u) / 1000u));
			}
		}
		else if (!fields.empty() && "PATTERNSTAGEACTION" == fields[0])
		{
			uint32_t actionOrder = 0;
			BOSS_PATTERN_STAGE_ACTION action{};
			const bool hasReleaseFields = 12u == fields.size() || 13u == fields.size();

			// 판단 86. 기본 또는 방출 확장 형식에서 소유 ID·행동 순번·트리거·종류·대상·값·지속시간을 읽는다.
			//   확장형만 잡기 해제 방식과 속도, 추가 열이 있으면 방출 yaw도 읽는다. 마지막에 이 모든 값의 조합을 행동 종류와 대조하고 실패하면 행동 등록을 중단한다.
			if ((10u != fields.size() && !hasReleaseFields) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]) || !ParseNumber(fields[4], actionOrder) ||
				!ParseBossPatternStageActionTrigger(fields[5], action.eTrigger) ||
				!ParseBossPatternStageActionKind(fields[6], action.eKind) || !IsStableId(fields[7]) ||
				!ParseNumber(fields[8], action.iValue) || !ParseNumber(fields[9], action.iDurationMs) ||
				(hasReleaseFields &&
				 (!ParseBossGrabbedReleaseMode(fields[10], action.eReleaseMode) ||
				  !ParseNumber(fields[11], action.fReleaseSpeedMps) ||
				  (13u == fields.size() && !ParseNumber(fields[12], action.fReleaseYawOffsetDegrees)))) ||
				!IsValidBossPatternStageAction(
					action.eTrigger,
					action.eKind,
					fields[7],
					action.iValue,
					action.iDurationMs,
					action.eReleaseMode,
					action.fReleaseSpeedMps,
					action.fReleaseYawOffsetDegrees))
			{
				m_strStatus = "Boss pattern stage action row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern stage action has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage action has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage ||
				(BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_SILENCE == action.eKind &&
				 action.iDurationMs < stage->iDurationMs) ||
				actionOrder != stage->Actions.size() || actionOrder >= 8u ||
				Has_StageActionTarget(stage->Actions, action, fields[7]))
			{
				m_strStatus = "Boss pattern stage action has no stage owner or is duplicated";
				return false;
			}

			action.strTargetId = fields[7];
			stage->Actions.push_back(move(action));
		}
		else if (!fields.empty() && "PATTERNSTAGEVOLLEY" == fields[0])
		{
			uint32_t actionOrder = 0u;
			uint32_t allowOverlap = 0u;
			BOSS_PATTERN_STAGE_ACTION action{};
			action.eKind = BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY;

			// 판단 87. 22열에서 소유 ID·순번과 단계 진입 트리거를 먼저 확인한다. 원점은 생존자별·보스 상대·경기장 중앙 중 하나여야 하며 이후 배치 수·각도·간격·난수 범위를 읽는다.
			//   대상당 1~8개, 전체 최대 64개 안에 대상분과 난수분이 함께 들어야 한다. 1~8회 생성 중 단발만 간격 0이고 난수 위치는 최대 32개다.
			//   반경·각도·높이 허용량이 유한하고 요구한 길이가 음수가 아니어야 한다. 여기서 실패하면 아래 별도 배치 조합 검증으로 진행하지 않는다.
			if (22u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseNumber(fields[4], actionOrder) ||
				!ParseBossPatternStageActionTrigger(fields[5], action.eTrigger) ||
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != action.eTrigger || !IsStableId(fields[6]) ||
				("PER_ALIVE_PLAYER" != fields[7] && "BOSS_RELATIVE" != fields[7] && "ARENA_CENTER" != fields[7]) ||
				!ParseNumber(fields[8], action.Volley.iCountPerResolvedTarget) ||
				!ParseNumber(fields[10], action.Volley.fRadiusM) ||
				!ParseNumber(fields[11], action.Volley.fStartAngleDegrees) ||
				!ParseNumber(fields[12], action.Volley.fAngleStepDegrees) || !ParseNumber(fields[13], allowOverlap) ||
				allowOverlap > 1u || !ParseNumber(fields[14], action.Volley.iMaximumTotalObjects) ||
				!ParseNumber(fields[15], action.Volley.iSpawnCount) ||
				!ParseNumber(fields[16], action.Volley.iFirstSpawnOffsetMs) ||
				!ParseNumber(fields[17], action.Volley.iSpawnIntervalMs) ||
				!ParseNumber(fields[18], action.Volley.iArenaRandomCount) ||
				!ParseNumber(fields[19], action.Volley.fArenaRandomRadiusM) ||
				!ParseNumber(fields[20], action.Volley.fArenaHeightToleranceM) ||
				action.Volley.iCountPerResolvedTarget < 1u || action.Volley.iCountPerResolvedTarget > 8u ||
				static_cast<uint64_t>(action.Volley.iMaximumTotalObjects) <
					static_cast<uint64_t>(action.Volley.iCountPerResolvedTarget) +
						static_cast<uint64_t>(action.Volley.iArenaRandomCount) ||
				action.Volley.iMaximumTotalObjects > 64u || action.Volley.iSpawnCount < 1u ||
				action.Volley.iSpawnCount > 8u ||
				(1u == action.Volley.iSpawnCount ? 0u != action.Volley.iSpawnIntervalMs
												 : 0u == action.Volley.iSpawnIntervalMs) ||
				action.Volley.iArenaRandomCount > 32u || !isfinite(action.Volley.fRadiusM) ||
				action.Volley.fRadiusM < 0.f || !isfinite(action.Volley.fStartAngleDegrees) ||
				!isfinite(action.Volley.fAngleStepDegrees) || !isfinite(action.Volley.fArenaRandomRadiusM) ||
				!isfinite(action.Volley.fArenaHeightToleranceM) || action.Volley.fArenaRandomRadiusM < 0.f ||
				action.Volley.fArenaHeightToleranceM < 0.f)
			{
				m_strStatus = "Boss pattern stage volley row is invalid";
				return false;
			}

			action.Volley.ePolicy =
				"PER_ALIVE_PLAYER" == fields[7]
					? BOSS_COMBAT_OBJECT_VOLLEY_POLICY::PER_ALIVE_PLAYER
					: ("ARENA_CENTER" == fields[7] ? BOSS_COMBAT_OBJECT_VOLLEY_POLICY::ARENA_CENTER
												   : BOSS_COMBAT_OBJECT_VOLLEY_POLICY::BOSS_RELATIVE);
			action.Volley.bAllowOverlap = 0u != allowOverlap;

			if ("SINGLE" == fields[9])
			{
				action.Volley.eLayout = BOSS_COMBAT_OBJECT_LAYOUT_KIND::SINGLE;
			}
			else if ("RADIAL" == fields[9])
			{
				action.Volley.eLayout = BOSS_COMBAT_OBJECT_LAYOUT_KIND::RADIAL;
			}
			else
			{
				m_strStatus = "Boss pattern stage volley layout kind is invalid";
				return false;
			}

			if ("NONE" == fields[21])
			{
				action.Volley.eArenaAnchorPolicy = BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::NONE;
			}
			else if ("BOSS_SPAWN_POSITION" == fields[21])
			{
				action.Volley.eArenaAnchorPolicy = BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::BOSS_SPAWN_POSITION;
			}
			else
			{
				m_strStatus = "Boss pattern stage volley arena anchor is invalid";
				return false;
			}

			const bool isMulti = action.Volley.iCountPerResolvedTarget > 1u;
			const bool perAlivePlayer = BOSS_COMBAT_OBJECT_VOLLEY_POLICY::PER_ALIVE_PLAYER == action.Volley.ePolicy;

			/* ARENA_CENTER도 BOSS_RELATIVE처럼 결정적인 다중 root 방사 파동을 사용하며 arena 무작위 추가분은 없다. */
			const bool bossRelative = BOSS_COMBAT_OBJECT_VOLLEY_POLICY::BOSS_RELATIVE == action.Volley.ePolicy ||
									  BOSS_COMBAT_OBJECT_VOLLEY_POLICY::ARENA_CENTER == action.Volley.ePolicy;

			// 판단 88. 여러 발이면 겹치지 않는 방사형에 양의 반경·0이 아닌 각 간격을 쓰고 총 회전 범위를 제한한다. 한 발이면 단일형에 반경·각도·중첩을 모두 끈다.
			//   난수 위치가 없으면 앵커와 관련 길이를 비워야 하고, 있으면 보스 스폰 기준에 양의 반경·높이 허용값이 필요하다.
			//   보스 상대 방식은 여러 발을 한 회차에 내며 경기장 난수 발사를 겸하지 않는다. 어느 조합이든 틀리면 그 연사 배치를 등록하지 않는다.
			if ((isMulti &&
				 (BOSS_COMBAT_OBJECT_LAYOUT_KIND::RADIAL != action.Volley.eLayout || action.Volley.fRadiusM <= 0.f ||
				  action.Volley.fAngleStepDegrees == 0.f || action.Volley.bAllowOverlap ||
				  action.Volley.fAngleStepDegrees * static_cast<float>(action.Volley.iCountPerResolvedTarget) >
					  360.000001f)) ||
				(!isMulti && (BOSS_COMBAT_OBJECT_LAYOUT_KIND::SINGLE != action.Volley.eLayout ||
							  action.Volley.fRadiusM != 0.f || action.Volley.fStartAngleDegrees != 0.f ||
							  action.Volley.fAngleStepDegrees != 0.f || action.Volley.bAllowOverlap)) ||
				(0u == action.Volley.iArenaRandomCount
					 ? (BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::NONE != action.Volley.eArenaAnchorPolicy ||
						action.Volley.fArenaRandomRadiusM != 0.f || action.Volley.fArenaHeightToleranceM != 0.f)
					 : (BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::BOSS_SPAWN_POSITION !=
							action.Volley.eArenaAnchorPolicy ||
						action.Volley.fArenaRandomRadiusM <= 0.f || action.Volley.fArenaHeightToleranceM <= 0.f)) ||
				(bossRelative &&
				 (!isMulti || 1u != action.Volley.iSpawnCount || 0u != action.Volley.iArenaRandomCount)))
			{
				m_strStatus = "Boss pattern stage volley layout is invalid";
				return false;
			}

			action.strTargetId = fields[6];
			action.iValue = action.Volley.iCountPerResolvedTarget;

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern stage volley has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage volley has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);
			const uint64_t lastSpawnOffsetMs =
				static_cast<uint64_t>(action.Volley.iFirstSpawnOffsetMs) +
				static_cast<uint64_t>(action.Volley.iSpawnCount - 1u) * action.Volley.iSpawnIntervalMs;

			if (owner->Stages.end() == stage || lastSpawnOffsetMs >= stage->iDurationMs ||
				actionOrder != stage->Actions.size() || actionOrder >= 8u ||
				Has_TriggeredTarget(stage->Actions, action))
			{
				m_strStatus = "Boss pattern stage volley owner is missing or duplicated";
				return false;
			}

			stage->Actions.push_back(move(action));
		}
		// 판단 89. 현재 단계의 판정 결과에서 다음 액션으로 이어질 분기는 지정 패턴의 단계 목록에서 소유 액션을 찾은 후 추가한다.
		else if (!fields.empty() && "PATTERNSTAGEBRANCH" == fields[0])
		{
			BOSS_PATTERN_STAGE_BRANCH branch{};

			if (6u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseBossPatternStageOutcome(fields[4], branch.eOutcome) ||
				("-" != fields[5] && !IsStableId(fields[5])))
			{
				m_strStatus = "Boss pattern stage branch row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern stage branch has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage branch has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage || stage->Branches.size() >= 8u ||
				(ranges::find(stage->Branches, branch.eOutcome, &BOSS_PATTERN_STAGE_BRANCH::eOutcome) !=
				 stage->Branches.end()))
			{
				m_strStatus = "Boss pattern stage branch has no stage owner or is duplicated";
				return false;
			}

			branch.strNextActionId = "-" == fields[5] ? "" : string(fields[5]);
			stage->Branches.push_back(move(branch));
		}
		// 판단 90. 후속 패턴은 같은 액션 안에서 이동하는 단계 분기와 목적지 종류가 다르다. 선행 단계를 확인한 뒤 다음 패턴 ID를 가진 분기를 등록한다.
		else if (!fields.empty() && "PATTERNSTAGEFOLLOWUP" == fields[0])
		{
			BOSS_PATTERN_STAGE_BRANCH branch{};

			if (6u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) || !IsStableId(fields[3]) ||
				!ParseBossPatternStageOutcome(fields[4], branch.eOutcome) || !IsStableId(fields[5]))
			{
				m_strStatus = "Boss pattern stage follow-up row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern stage follow-up has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage follow-up has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage || stage->Branches.size() >= 8u ||
				(ranges::find(stage->Branches, branch.eOutcome, &BOSS_PATTERN_STAGE_BRANCH::eOutcome) !=
				 stage->Branches.end()))
			{
				m_strStatus = "Boss pattern stage follow-up has no stage owner or is duplicated";
				return false;
			}

			branch.strNextPatternId = string(fields[5]);
			stage->Branches.push_back(move(branch));
		}
		// 판단 91. 조준 행은 어느 표적을 추적하고 언제 멈출지 단계를 찾아 연결한다. 구형 행에는 없는 종료 시각과 반응 배율은 확장 형식에서만 읽는다.
		else if (!fields.empty() && "PATTERNSTAGEAIM" == fields[0])
		{
			if ((5u != fields.size() && 7u != fields.size()) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]) || ("NEAREST_EACH_TICK" != fields[4] && "PATTERN_TARGET" != fields[4]))
			{
				m_strStatus = "Boss pattern stage aim row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern stage aim has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage aim has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage || stage->bTrackNearestTarget || stage->bTrackPatternTarget)
			{
				m_strStatus = "Boss pattern stage aim has no stage owner or is duplicated";
				return false;
			}

			stage->bTrackNearestTarget = "NEAREST_EACH_TICK" == fields[4];
			stage->bTrackPatternTarget = "PATTERN_TARGET" == fields[4];

			// 판단 91-1. 확장 조준 행에서도 종료 시각·반응 배율은 개별 생략할 수 있다. 실제로 주어졌을 때만 단계 길이와 허용 배율 범위를 검사한다.
			if (7u == fields.size())
			{
				stage->bHasAimEnd = fields[5] != "-";
				stage->bHasAimResponseScale = fields[6] != "-";

				if ((stage->bHasAimEnd &&
					 (!ParseNumber(fields[5], stage->iAimEndMs) || stage->iAimEndMs > stage->iDurationMs)) ||
					(stage->bHasAimResponseScale &&
					 (!ParseNumber(fields[6], stage->fAimResponseScale) || !isfinite(stage->fAimResponseScale) ||
					  stage->fAimResponseScale < .01f || stage->fAimResponseScale > 10.f)))
				{
					m_strStatus = "Boss pattern stage aim window or response is invalid";
					return false;
				}
			}
		}
		// 판단 92. 이동 방식마다 필요한 거리·각도·시간 열이 다르다. 지정된 단계와 해당 방식의 제한을 확인한 이동만 단계의 Motion에 확정한다.
		else if (!fields.empty() && "PATTERNSTAGEMOTION" == fields[0])
		{
			BOSS_PATTERN_STAGE_MOTION motion{};

			if ((6u != fields.size() && 8u != fields.size()) || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!IsStableId(fields[3]))
			{
				m_strStatus = "Boss pattern stage motion row is invalid";
				return false;
			}

			if (6u == fields.size() && "FORWARD" == fields[4] && ParseNumber(fields[5], motion.fDistance) &&
				isfinite(motion.fDistance) && motion.fDistance > 0.f && motion.fDistance <= 1000.f)
			{
				motion.eKind = BOSS_PATTERN_STAGE_MOTION_KIND::FORWARD;
			}
			else if (6u == fields.size() && "TO_ARENA_CENTER" == fields[4] && "0" == fields[5])
			{
				motion.eKind = BOSS_PATTERN_STAGE_MOTION_KIND::TO_ARENA_CENTER;
			}
			else if (
				8u == fields.size() && "PORTAL_TARGET_RUSH" == fields[4] &&
				ParseNumber(fields[5], motion.iRetargetDelayMs) && ParseNumber(fields[6], motion.fSpeedMps) &&
				ParseNumber(fields[7], motion.fDistance) && isfinite(motion.fSpeedMps) && isfinite(motion.fDistance) &&
				motion.fSpeedMps > 0.f && motion.fSpeedMps <= 1000.f && motion.fDistance > 0.f &&
				motion.fDistance <= 1000.f)
			{
				motion.eKind = BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH;
			}
			else if (
				8u == fields.size() && "PORTAL_CROSS_ARENA" == fields[4] &&
				ParseNumber(fields[5], motion.iCornerIndex) && ParseNumber(fields[6], motion.fHalfExtentsX) &&
				ParseNumber(fields[7], motion.fHalfExtentsZ) && motion.iCornerIndex < 4u &&
				isfinite(motion.fHalfExtentsX) && isfinite(motion.fHalfExtentsZ) && motion.fHalfExtentsX >= 1.f &&
				motion.fHalfExtentsX <= 100.f && motion.fHalfExtentsZ >= 1.f && motion.fHalfExtentsZ <= 100.f)
			{
				motion.eKind = BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_CROSS_ARENA;
			}
			else
			{
				m_strStatus = "Boss pattern stage motion policy is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern stage motion has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner)
			{
				m_strStatus = "Boss pattern stage motion has no pattern owner";
				return false;
			}

			const auto stage =
				Find_BootstrapField(owner->Stages, fields, 3u, &BOSS_PATTERN_STAGE_DEFINITION::strActionId);

			if (owner->Stages.end() == stage || BOSS_PATTERN_STAGE_MOTION_KIND::NONE != stage->Motion.eKind)
			{
				m_strStatus = "Boss pattern stage motion has no stage owner or is duplicated";
				return false;
			}

			// 판단 92-1. 포탈 대상 돌진은 대상 재지정 대기 뒤 실제 이동이 일어나는 동작이다. 대기와 이동을 합친 시각 및 경로 타격 오프셋이 단계 길이를 넘지 않아야 한다.
			if (BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH == motion.eKind)
			{
				const double travelEndMs =
					static_cast<double>(motion.iRetargetDelayMs) +
					static_cast<double>(motion.fDistance) / static_cast<double>(motion.fSpeedMps) * 1000.0;
				uint32_t expectedOffsetMs = motion.iRetargetDelayMs;
				bool validOffsets = !stage->HitOffsetsMs.empty();

				for (const uint32_t offsetMs : stage->HitOffsetsMs)
				{
					validOffsets =
						validOffsets && offsetMs == expectedOffsetMs && static_cast<double>(offsetMs) < travelEndMs;
					expectedOffsetMs += 50u;
				}

				validOffsets = validOffsets && static_cast<double>(expectedOffsetMs) + 0.000001 >= travelEndMs;

				if (travelEndMs > static_cast<double>(stage->iDurationMs) + 0.000001 || !validOffsets)
				{
					m_strStatus = "Boss portal target-rush motion exceeds its stage or has unsafe swept-hit offsets";
					return false;
				}
			}

			stage->Motion = motion;
		}
		// 판단 93. 벽 접촉 정책은 어느 인카운터·패턴·단계에서 벽 충돌을 처리할지 가리킨다. 해당 단계가 없는 행을 다른 단계의 벽 판정으로 대체하지 않는다.
		else if (!fields.empty() && "PATTERNWALLCONTACT" == fields[0])
		{
			uint32_t stageIndex = 0u;

			if (6u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], stageIndex) || !IsStableId(fields[4]) || !IsStableId(fields[5]))
			{
				m_strStatus = "Boss pattern wall-contact row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern wall-contact has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner || stageIndex >= owner->Stages.size())
			{
				m_strStatus = "Boss pattern wall-contact has no stage owner";
				return false;
			}

			BOSS_PATTERN_STAGE_DEFINITION& stage = owner->Stages[stageIndex];

			if (stage.strStageId != fields[4] || stage.strActionId != fields[5] || stage.bWallContact ||
				BOSS_PATTERN_STAGE_KIND::ACTIVE != stage.eStageKind ||
				BOSS_PATTERN_HIT_SHAPE::NONE == stage.eHitShape || 0u == stage.iHitCount)
			{
				m_strStatus = "Boss pattern wall-contact join is invalid";
				return false;
			}

			stage.bWallContact = true;
		}
		/* publisher가 PATTERNSTAGE 뒤로 정렬하므로 보완할 stage가 이미 존재해야 한다. */
		// 판단 94. 엄폐 관통 행은 지정한 공격 단계의 엄폐 처리만 바꾼다. 소유 인카운터와 패턴·단계를 순서대로 해석한 뒤에만 적용한다.
		else if (!fields.empty() && "PATTERNSTAGECOVERPIERCE" == fields[0])
		{
			uint32_t stageIndex = 0u;

			if (6u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], stageIndex) || !IsStableId(fields[4]) || !IsStableId(fields[5]))
			{
				m_strStatus = "Boss pattern cover-pierce row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern cover-pierce has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner || stageIndex >= owner->Stages.size())
			{
				m_strStatus = "Boss pattern cover-pierce has no stage owner";
				return false;
			}

			BOSS_PATTERN_STAGE_DEFINITION& stage = owner->Stages[stageIndex];

			if (stage.strStageId != fields[4] || stage.strActionId != fields[5] || stage.bPiercesCover ||
				BOSS_PATTERN_HIT_SHAPE::NONE == stage.eHitShape || 0u == stage.iHitCount)
			{
				m_strStatus = "Boss pattern cover-pierce join is invalid";
				return false;
			}

			stage.bPiercesCover = true;
		}
		/* slot마다 고정 폭 행을 읽어 stage에 모은다. 같은 slot을 다른 edge에 중복 배정하지 않는 것은 publisher가 문서 전체에서 검증한다. */
		// 판단 95. 소품 파괴는 단계가 가리키는 슬롯을 목록으로 모은다. 실제 단계와 유효한 슬롯 ID를 확인한 뒤 추가해 실행 시 파괴할 소품을 구별한다.
		else if (!fields.empty() && "PATTERNSTAGEPROPBREAK" == fields[0])
		{
			uint32_t stageIndex = 0u;

			if (8u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], stageIndex) || !IsStableId(fields[4]) || !IsStableId(fields[5]) ||
				!IsStableId(fields[6]) || !IsStableId(fields[7]))
			{
				m_strStatus = "Boss pattern prop-break row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern prop-break has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner || stageIndex >= owner->Stages.size())
			{
				m_strStatus = "Boss pattern prop-break has no stage owner";
				return false;
			}

			BOSS_PATTERN_STAGE_DEFINITION& stage = owner->Stages[stageIndex];
			const string slotId(fields[7]);

			if (stage.strStageId != fields[4] || stage.strActionId != fields[5] ||
				(!stage.strPropBreakSetId.empty() && stage.strPropBreakSetId != fields[6]) ||
				stage.PropBreakSlotIds.end() !=
					find(stage.PropBreakSlotIds.begin(), stage.PropBreakSlotIds.end(), slotId))
			{
				m_strStatus = "Boss pattern prop-break join is invalid";
				return false;
			}

			stage.strPropBreakSetId = string(fields[6]);
			stage.PropBreakSlotIds.push_back(slotId);
		}
		/* publisher가 PATTERNSTAGE 뒤로 정렬하므로 보완할 stage가 이미 존재해야 한다. */
		else if (!fields.empty() && "PATTERNSTAGECHARGE" == fields[0])
		{
			uint32_t stageIndex = 0u;

			if (6u != fields.size() || !IsStableId(fields[1]) || !IsStableId(fields[2]) ||
				!ParseNumber(fields[3], stageIndex) || !IsStableId(fields[4]) || !IsStableId(fields[5]))
			{
				m_strStatus = "Boss pattern charge-impact row is invalid";
				return false;
			}

			const auto ownerMap = m_BossPatterns.find(string(fields[1]));

			if (m_BossPatterns.end() == ownerMap)
			{
				m_strStatus = "Boss pattern charge-impact has no encounter";
				return false;
			}

			const auto owner =
				Find_BootstrapField(ownerMap->second, fields, 2u, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (ownerMap->second.end() == owner || stageIndex >= owner->Stages.size())
			{
				m_strStatus = "Boss pattern charge-impact has no stage owner";
				return false;
			}

			BOSS_PATTERN_STAGE_DEFINITION& stage = owner->Stages[stageIndex];

			/* WALL_CONTACT는 charge를 즉시 저작 반응으로 끝낸다. 갑옷 개방 charge는 GROGGY, 일반 charge는 접촉·시간 만료 모두 RECOVERY를 사용할 수 있다. */
			const auto wallBranch = ranges::find(
				stage.Branches,
				BOSS_PATTERN_STAGE_OUTCOME::WALL_CONTACT,
				&BOSS_PATTERN_STAGE_BRANCH::eOutcome);
			const auto timeoutBranch =
				ranges::find(stage.Branches, BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT, &BOSS_PATTERN_STAGE_BRANCH::eOutcome);
			const BOSS_PATTERN_STAGE_DEFINITION* impactStage =
				stageIndex + 1u < owner->Stages.size() ? &owner->Stages[stageIndex + 1u] : nullptr;
			const bool hasLocalImpact = stage.Branches.end() != wallBranch;
			const bool isGroggyImpact =
				nullptr != impactStage && BOSS_PATTERN_STAGE_KIND::GROGGY == impactStage->eStageKind;
			const bool isConvergedRecovery =
				nullptr != impactStage && BOSS_PATTERN_STAGE_KIND::RECOVERY == impactStage->eStageKind &&
				stage.Branches.end() != timeoutBranch && timeoutBranch->strNextActionId == impactStage->strActionId;

			if (stage.strStageId != fields[4] || stage.strActionId != fields[5] || stage.bChargeImpact ||
				(hasLocalImpact && (nullptr == impactStage || wallBranch->strNextActionId != impactStage->strActionId ||
									(!isGroggyImpact && !isConvergedRecovery))) ||
				owner->fMaximumRange <= 0.f)
			{
				m_strStatus = "Boss pattern charge-impact join is invalid";
				return false;
			}

			stage.bChargeImpact = true;
		}
		else if (!fields.empty() && "VALTANTIMELINE" == fields[0])
		{
			if (!Parse_ValtanTimelineDefinition(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "VALTANTIMELINEROW" == fields[0])
		{
			if (!Parse_ValtanTimelineOccurrence(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "VALTANTIMELINEPATTERN" == fields[0])
		{
			if (!Parse_ValtanTimelinePatternAction(fields))
			{
				return false;
			}
		}
		else if (!fields.empty() && "PLAYER" == fields[0])
		{
			PLAYER_RUNTIME_PROFILE player{};

			/* 기존 15필드 뒤에 치명 확률·배율이 붙는다. 두 필드가 없으면 이전처럼 치명타가 없다. */
			const bool hasCritical = 17u == fields.size();

			// 판단 96. 직업·체력·기본 자원·공방·이동·아이덴티티·기본 자세를 순서대로 읽고 확장형만 치명 확률과 배율을 읽는다.
			//   HP·자원·재생·공방·이동값과 방어 자세 배율이 유효해야 한다. 아이덴티티가 없으면 재생·소모·전환 비용·순환도 0이어야 한다.
			//   순환형에는 재생이 필요하고 감쇠나 전환 비용을 겸하지 않는다. 비용이 게이지 상한 안인지 확인한 후 직업 키로 삽입해 중복도 거절한다.
			if ((15u != fields.size() && !hasCritical) || !ParseCharacterClass(fields[1], player.eCharacterClass) ||
				!ParseNumber(fields[2], player.iMaximumHp) || !ParseNumber(fields[3], player.iMaximumResource) ||
				!ParseNumber(fields[4], player.iResourceRegenPerSecond) ||
				!ParseNumber(fields[5], player.iAttackPower) || !ParseNumber(fields[6], player.iDefense) ||
				!ParseNumber(fields[7], player.fMoveSpeed) ||
				!ParseNumber(fields[8], player.fDefenseStanceMoveSpeedScale) ||
				!ParseNumber(fields[9], player.iMaximumIdentity) ||
				!ParseNumber(fields[10], player.iIdentityRegenPerSecond) ||
				!ParseNumber(fields[11], player.iIdentityDrainPerSecond) ||
				!ParseNumber(fields[12], player.iIdentityStanceSwitchCost) ||
				!ParseNumber(fields[13], player.iIdentityCyclic) || !ParseStance(fields[14], player.eDefaultStance) ||
				(hasCritical && (!ParseNumber(fields[15], player.iCriticalChancePercent) ||
								 !ParseNumber(fields[16], player.iCriticalDamagePercent) ||
								 player.iCriticalChancePercent > 100u || player.iCriticalDamagePercent < 100u)) ||
				0u == player.iMaximumHp || 0u == player.iMaximumResource || 0u == player.iResourceRegenPerSecond ||
				player.iResourceRegenPerSecond > player.iMaximumResource || 0u == player.iAttackPower ||
				0u == player.iDefense || !isfinite(player.fMoveSpeed) || player.fMoveSpeed <= 0.f ||
				!isfinite(player.fDefenseStanceMoveSpeedScale) || player.fDefenseStanceMoveSpeedScale <= 0.f ||
				player.fDefenseStanceMoveSpeedScale > 1.f || player.iIdentityCyclic > 1u ||
				(0u == player.iMaximumIdentity &&
				 (0u != player.iIdentityRegenPerSecond || 0u != player.iIdentityDrainPerSecond ||
				  0u != player.iIdentityStanceSwitchCost || 0u != player.iIdentityCyclic)) ||
				/* 순환 gauge는 감쇠·자세 전환 비용과 함께 쓰지 않는다. skill별 identity cost와 pool 상한은 모든 SKILL 행을 읽은 뒤 검증한다. */
				(0u != player.iIdentityCyclic &&
				 (0u != player.iIdentityDrainPerSecond || 0u != player.iIdentityStanceSwitchCost ||
				  0u == player.iIdentityRegenPerSecond)) ||
				player.iIdentityStanceSwitchCost > player.iMaximumIdentity ||
				!m_Players.emplace(player.eCharacterClass, player).second)
			{
				m_strStatus = "Player profile row is invalid";
				return false;
			}
		}
		// 판단 97. 직업별 수호의 불씨를 한 정의로 보관한다. 직업 변환과 수치 해석에 성공해도 이미 같은 직업 프로필이 있으면 중복 행으로 거절한다.
		else if (!fields.empty() && "PLAYEREMBER" == fields[0])
		{
			CHARACTER_CLASS_ID characterClass = CHARACTER_CLASS_ID::END;
			GUARDIAN_EMBER_PROFILE ember{};

			if (6u != fields.size() || !ParseCharacterClass(fields[1], characterClass) ||
				!ParseNumber(fields[2], ember.iGaugeGainPerHit) || !ParseNumber(fields[3], ember.iDragonDurationMs) ||
				!ParseNumber(fields[4], ember.iMaximumSockets) ||
				!ParseNumber(fields[5], ember.iDamageBonusPercentPerOrb) || 0u == ember.iGaugeGainPerHit ||
				ember.iDragonDurationMs < 1000u || ember.iDragonDurationMs > 600000u || 0u == ember.iMaximumSockets ||
				ember.iMaximumSockets > 64u || ember.iDamageBonusPercentPerOrb > 1000u ||
				!m_EmberProfiles.emplace(characterClass, ember).second)
			{
				m_strStatus = "Player ember profile row is invalid";
				return false;
			}
		}
		else
		{
			m_strStatus = "Unknown gameplay bootstrap row kind";
			return false;
		}
	}

	return true;
}

// SKILL 행 전용 reader는 fields의 string_view를 호출 동안만 빌린다. 다음 getline 뒤에는 사용할 수 없다.
// true는 해당 행의 작성 완료, false는 m_strStatus가 설명하는 전체 로드 실패다. tag 미처리 반환은 없다.
// 후보 map·vector·중복 set은 실패 전에 일부 변경될 수 있으며 원복은 Load_BootstrapBytes의 공통 경계가 맡는다.
// Parse_BootstrapRows의 SKILLBUFF 분기만 호출한다. 스킬 buff의 대상·기간·수치를 읽고 skill별 목록과 buff ID 조회 표에 같은 정의를 등록한다.
// 지역 buff는 값으로 복사한다. 이 행만의 중복 검사와 두 저장소 작성 순서는 원래대로 유지한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillBuffRow(const vector<string_view>& fields)
{
	SKILL_BUFF_DEFINITION buff{};
	string target;

	if (11u != fields.size() || !ParseNumber(fields[1], buff.iSkillId) || !ParseNumber(fields[2], buff.iBuffId) ||
		!ParseNumber(fields[4], buff.iDurationMs) || 0u == buff.iDurationMs || buff.iDurationMs > 600000u ||
		!ParseNumber(fields[5], buff.iDamageDealtPercent) || !ParseNumber(fields[6], buff.iDamageTakenPercent) ||
		!ParseNumber(fields[7], buff.iAttackSpeedPercent) || !ParseNumber(fields[8], buff.iShieldPercentOfMaxHp) ||
		buff.iShieldPercentOfMaxHp > 1000u || !ParseNumber(fields[9], buff.iStunMs) || buff.iStunMs > 60000u ||
		!ParseNumber(fields[10], buff.iDeathDenyInvulnerableMs) || buff.iDeathDenyInvulnerableMs > 60000u)
	{
		m_strStatus = "Skill buff row is invalid";
		return false;
	}

	target = fields[3];

	// 판단 1. SELF로 게시한 버프는 시전자 자신을 대상으로 한다. 대상 종류를 정한 후 같은 행의 수치와 식별자를 스킬 버프에 연결한다.
	if ("SELF" == target)
	{
		buff.eTarget = SKILL_BUFF_TARGET::SELF;
	}
	else if ("ALLY" == target)
	{
		buff.eTarget = SKILL_BUFF_TARGET::ALLY;
	}
	else if ("ENEMY" == target)
	{
		buff.eTarget = SKILL_BUFF_TARGET::ENEMY;
	}
	else
	{
		m_strStatus = "Skill buff target is invalid";
		return false;
	}

	vector<SKILL_BUFF_DEFINITION>& list = m_SkillBuffsBySkillId[buff.iSkillId];

	for (const SKILL_BUFF_DEFINITION& existing : list)
	{
		if (existing.iBuffId == buff.iBuffId)
		{
			m_strStatus = "Skill buff row is duplicated";
			return false;
		}
	}

	list.push_back(buff);
	m_SkillBuffById.emplace(buff.iBuffId, buff);

	return true;
}

// Parse_BootstrapRows의 SKILL 분기만 호출한다. 16개 필드로 스킬 기본 정의를 만들고 skill ID 중복이 없을 때 m_Skills에 이동한다.
// 지역 skill의 문자열은 line에서 복사하며, class 자원 pool과 damage 참조의 최종 검증은 뒤 단계가 맡는다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillRow(const vector<string_view>& fields)
{
	PLAYER_SKILL_DEFINITION skill{};

	// 판단 1. 16개 열을 확인한 뒤 스킬·직업·저작 ID, 시전·명중·쿨다운, 자원 비용·이동·거리, 선택 피해 프로필과 종류·자세를 순서대로 읽는다.
	//   액티브는 쿨다운, 모든 스킬은 양의 시전 길이가 필요하다. 즉시 명중은 가능하지만 명중 시점이 시전 끝을 넘을 수 없고 이동·거리는 유한해야 한다.
	//   피해 프로필이 없으면 거리와 명중 시점이 0이어야 하고, 있으면 사거리가 양수여야 한다. 첫 위반에서 행을 거절한다.
	if (16u != fields.size() || !ParseNumber(fields[1], skill.iSkillId) ||
		LostArk::Shared::INVALID_SKILL_ID == skill.iSkillId || !ParseCharacterClass(fields[2], skill.eCharacterClass) ||
		!IsStableId(fields[3]) || !IsStableId(fields[4]) || !ParseNumber(fields[5], skill.iCooldownMs) ||
		!ParseNumber(fields[6], skill.iActionDurationMs) || !ParseNumber(fields[7], skill.iHitTimeMs) ||
		!ParseNumber(fields[8], skill.iResourceCost) || !ParseNumber(fields[9], skill.iIdentityCost) ||
		!ParseNumber(fields[10], skill.fMovementDistance) || !ParseNumber(fields[11], skill.fMaximumRange) ||
		(!fields[12].empty() && !IsStableId(fields[12])) || !ParseSkillKind(fields[13], skill.eSkillKind) ||
		!ParseStance(fields[14], skill.eRequiredStance) || !ParseStance(fields[15], skill.eSetsStance) ||
		(LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE == skill.eSkillKind && 0u == skill.iCooldownMs) ||
		0u == skill.iActionDurationMs ||
		/* 시전 시작과 동시에 맞을 수 있어 iHitTimeMs의 0은 허용하고 상한만 검사한다. */
		skill.iHitTimeMs > skill.iActionDurationMs ||
		/* 각 행에서는 적용할 class pool을 확정할 수 없어 전체 로드 뒤 최대 pool과 cost를 비교한다. */
		!isfinite(skill.fMovementDistance) || !isfinite(skill.fMaximumRange) || skill.fMovementDistance < 0.f ||
		// 판단 1-1. 피해 프로필 칸이 비었을 때는 최대 거리와 명중 시각 같은 공격 필드와의 조합을 검사한다. 타격 근거가 없는 공격 정의가 남지 않게 한다.
		(fields[12].empty() ? (skill.fMaximumRange != 0.f || 0u != skill.iHitTimeMs) : skill.fMaximumRange <= 0.f))
	{
		m_strStatus = "Player skill row is invalid";
		return false;
	}

	skill.strInputSlot = fields[3];
	skill.strActionId = fields[4];
	skill.strDamageProfileId = fields[12];

	if (!m_Skills.emplace(skill.iSkillId, move(skill)).second)
	{
		m_strStatus = "Duplicate player skill ID";
		return false;
	}

	return true;
}

// Parse_BootstrapRows의 SKILLCOMBATTRAITS 분기만 호출한다. 이미 읽은 skill에 무력화·부위 파괴·카운터 능력을 붙이고 한 행만 허용한다.
// 호출자가 소유한 중복 검사 set을 수정 참조로 빌린다. 카운터 slot 조건과 set 삽입의 평가 순서를 유지한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillCombatTraitsRow(
	const vector<string_view>& fields, unordered_set<LostArk::Shared::SKILL_ID>& skillCombatTraitOwners)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t staggerDamage = 0;
	uint32_t partDamage = 0;
	uint32_t counterPower = 0;

	if (5u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], staggerDamage) ||
		!ParseNumber(fields[3], partDamage) || !ParseNumber(fields[4], counterPower) || staggerDamage > 1000000u ||
		partDamage > 1000000u || counterPower > 1000000u)
	{
		m_strStatus = "Player skill combat traits row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);
	const bool isQuickCounterSlot =
		m_Skills.end() != owner && ("Q" == owner->second.strInputSlot || "W" == owner->second.strInputSlot ||
									"E" == owner->second.strInputSlot || "R" == owner->second.strInputSlot);

	// 판단 1. 전투 특성은 이미 등록된 스킬에 한 번만 붙어야 한다. 카운터 강도도 해당 스킬 종류와 맞을 때만 소유자에 반영한다.
	if (m_Skills.end() == owner || !skillCombatTraitOwners.insert(ownerSkillId).second ||
		(0u != counterPower && LostArk::Shared::PLAYER_SKILL_KIND::COUNTER != owner->second.eSkillKind &&
		 !isQuickCounterSlot))
	{
		m_strStatus = "Player skill combat traits have no owner or are duplicated";
		return false;
	}

	owner->second.iStaggerDamage = staggerDamage;
	owner->second.iPartDamage = partDamage;
	owner->second.iCounterPower = counterPower;

	return true;
}

// Parse_BootstrapRows의 SKILLROOTMOTIONSCALE 분기만 호출한다. 이미 읽은 skill의 RootMotion 수평 배율을 유한한 허용 범위에서 한 번 설정한다.
// 중복 기록은 호출자의 로드 context에 남으며, 실행 중 누적 이동량을 이 함수에서 계산하지 않는다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillRootMotionScaleRow(
	const vector<string_view>& fields, unordered_set<LostArk::Shared::SKILL_ID>& skillRootMotionScaleOwners)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	float scale = 1.f;

	if (3u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], scale) ||
		!isfinite(scale) || scale <= 0.f || scale > 8.f)
	{
		m_strStatus = "Player skill root motion scale row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 이미 읽은 스킬당 루트 모션 배율은 하나다. 소유자가 없거나 두 번째 배율이 나오면 실행 시 적용할 값을 임의로 고르지 않는다.
	if (m_Skills.end() == owner || !skillRootMotionScaleOwners.insert(ownerSkillId).second)
	{
		m_strStatus = "Player skill root motion scale has no owner or is duplicated";
		return false;
	}

	owner->second.fRootMotionScale = scale;

	return true;
}

// Parse_BootstrapRows의 SKILLTARGET 분기만 호출한다. 기존 ACTIVE skill의 거리와 일치하는 GROUND_POINT·walkable 목표 정책을 붙인다.
// 호출자 set의 중복 검사와 owner 조건을 보존하고 승인된 값만 해당 정의 필드에 기록한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillTargetRow(
	const vector<string_view>& fields, unordered_set<LostArk::Shared::SKILL_ID>& skillTargetOwners)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	float maximumRange = 0.f;
	uint32_t requiresWalkable = 0u;

	if (5u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || "GROUND_POINT" != fields[2] ||
		!ParseNumber(fields[3], maximumRange) || !ParseNumber(fields[4], requiresWalkable) || !isfinite(maximumRange) ||
		maximumRange <= 0.f || 1u != requiresWalkable)
	{
		m_strStatus = "Player skill target row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 지면 지정은 허용하는 스킬에 한 번만 붙인다. 소유자나 스킬 종류가 맞지 않으면 지면 입력을 다른 공격에 결합하지 않는다.
	if (m_Skills.end() == owner || !skillTargetOwners.insert(ownerSkillId).second ||
		LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE != owner->second.eSkillKind ||
		maximumRange != owner->second.fMaximumRange)
	{
		m_strStatus = "Player skill target has no owner, is duplicated, or conflicts";
		return false;
	}

	owner->second.eTargetIntent = LostArk::Shared::SKILL_TARGET_INTENT_KIND::GROUND_POINT;
	owner->second.fTargetMaximumRange = maximumRange;
	owner->second.requiresWalkableTarget = true;

	return true;
}

// Parse_BootstrapRows의 SKILLEMBER 분기만 호출한다. 불씨 획득·소모 중 하나와 human form의 socket 잠금 조건을 기존 skill에 연결한다.
// 호출자의 중복 set을 빌리며 socket pool·class 범위는 PLAYEREMBER까지 읽은 뒤 별도로 검증한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillEmberRow(
	const vector<string_view>& fields, unordered_set<LostArk::Shared::SKILL_ID>& emberSkillOwners)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t gain = 0u;
	uint32_t cost = 0u;
	uint32_t locks = 0u;

	if (5u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], gain) ||
		!ParseNumber(fields[3], cost) || !ParseNumber(fields[4], locks) || locks > 1u || (0u == gain) == (0u == cost) ||
		(1u == locks && 0u == cost))
	{
		m_strStatus = "Player ember skill row is invalid";
		return false;
	}

	/* 모든 skill 뒤의 PLAYEREMBER를 읽은 다음 socket pool·소유 class의 범위를 검증한다. */
	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 불씨 소비·획득과 소켓 잠금은 스킬의 자세 계약을 따른다. 중복 설정이나 잠글 수 없는 자세의 행은 반영하지 않는다.
	if (m_Skills.end() == owner || !emberSkillOwners.insert(ownerSkillId).second ||
		(1u == locks && LostArk::Shared::PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN != owner->second.eRequiredStance))
	{
		m_strStatus = "Player ember skill has no owner, is duplicated, or locks outside the human form";
		return false;
	}

	owner->second.iEmberGain = gain;
	owner->second.iEmberCost = cost;
	owner->second.locksEmberSocket = 1u == locks;

	return true;
}

// Parse_BootstrapRows의 SKILLSTAGE 분기만 호출한다. combo·hold·counter skill의 시간 구간을 검증한 뒤 다음 index의 stage를 추가한다.
// 지역 stage를 owner vector에 값으로 복사하며 기존 stage 순서와 입력창 조건을 바꾸지 않는다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillStageRow(const vector<string_view>& fields)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t stageIndex = 0;
	PLAYER_COMBO_STAGE stage{};

	if (8u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], stageIndex) ||
		!ParseNumber(fields[3], stage.iActionDurationMs) || !ParseNumber(fields[4], stage.iHitTimeMs) ||
		!ParseNumber(fields[5], stage.iComboAdvanceMs) || !ParseNumber(fields[6], stage.iInputOpenMs) ||
		!ParseNumber(fields[7], stage.iInputCloseMs) || 0u == stage.iActionDurationMs ||
		stage.iHitTimeMs > stage.iComboAdvanceMs || stage.iComboAdvanceMs > stage.iActionDurationMs ||
		stage.iInputCloseMs > stage.iActionDurationMs ||
		(0u == stage.iInputCloseMs ? 0u != stage.iInputOpenMs : stage.iInputOpenMs >= stage.iInputCloseMs))
	{
		m_strStatus = "Combo stage row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. stage는 소유 skill 뒤에 순서대로 와야 한다. 알 수 없는 skill·건너뛴 index는 잘못된 bootstrap이다.
	if (owner == m_Skills.end() ||
		(LostArk::Shared::PLAYER_SKILL_KIND::COMBO != owner->second.eSkillKind &&
		 LostArk::Shared::PLAYER_SKILL_KIND::HOLD != owner->second.eSkillKind &&
		 LostArk::Shared::PLAYER_SKILL_KIND::COUNTER != owner->second.eSkillKind) ||
		stageIndex != owner->second.ComboStages.size())
	{
		m_strStatus = "Combo stage does not follow its skill";
		return false;
	}

	owner->second.ComboStages.push_back(stage);

	return true;
}

// Parse_BootstrapRows의 SKILLROOTMOTION 분기만 호출한다. skill의 packed RootMotion을 지역 samples에 해석하고 성공한 목록만 owner로 이동한다.
// 표본 시각은 해당 skill의 action 길이로 제한한다. 하위 parser 실패 문구는 덮어쓰지 않는다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillRootMotionRow(const vector<string_view>& fields)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t sampleCount = 0;

	if (4u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], sampleCount) ||
		sampleCount < 2u || sampleCount > 512u)
	{
		m_strStatus = "Root motion row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 루트 모션은 앞에서 등록된 스킬에 하나만 연결한다. 주인 스킬이 없거나 표본이 이미 있으면 서로 다른 움직임을 합치지 않는다.
	if (owner == m_Skills.end() || !owner->second.RootMotion.empty())
	{
		m_strStatus = "Root motion does not follow its skill";
		return false;
	}

	vector<ROOT_MOTION_SAMPLE> samples;

	if (!Parse_RootMotionSamples(fields[3], sampleCount, owner->second.iActionDurationMs, samples))
	{
		return false;
	}

	owner->second.RootMotion = move(samples);

	return true;
}

// Parse_BootstrapRows의 SKILLSTAGEROOTMOTION 분기만 호출한다. 이미 존재하는 combo stage의 packed RootMotion을 지역 samples에 준비한 뒤 이동한다.
// stage 참조는 이 호출 동안만 빌리며 표본 시간 상한은 그 stage의 action 길이를 사용한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillStageRootMotionRow(const vector<string_view>& fields)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t stageIndex = 0;
	uint32_t sampleCount = 0;

	if (5u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], stageIndex) ||
		!ParseNumber(fields[3], sampleCount) || sampleCount < 2u || sampleCount > 512u)
	{
		m_strStatus = "Root motion row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 소유 SKILLCOMBOSTAGE가 먼저 읽혔으므로 범위 밖 stage index는 거부한다.
	if (owner == m_Skills.end() || stageIndex >= owner->second.ComboStages.size() ||
		!owner->second.ComboStages[stageIndex].RootMotion.empty())
	{
		m_strStatus = "Root motion does not follow its skill";
		return false;
	}

	PLAYER_COMBO_STAGE& stage = owner->second.ComboStages[stageIndex];
	vector<ROOT_MOTION_SAMPLE> samples;

	if (!Parse_RootMotionSamples(fields[4], sampleCount, stage.iActionDurationMs, samples))
	{
		return false;
	}

	stage.RootMotion = move(samples);

	return true;
}

// Parse_BootstrapRows의 SKILLCANCEL 분기만 호출한다. skill의 SKILL·MOVE·DODGE 중 해당 취소창 목록을 선택하고 packed 구간을 해석한다.
// 선택한 owner vector에 직접 쓰는 기존 경로다. 하위 parser가 실패하면 부분 작성의 정리는 전체 로드가 맡는다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillCancelRow(const vector<string_view>& fields)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t windowCount = 0;

	if (5u != fields.size() || !ParseNumber(fields[1], ownerSkillId) ||
		("SKILL" != fields[2] && "MOVE" != fields[2] && "DODGE" != fields[2]) || !ParseNumber(fields[3], windowCount) ||
		windowCount < 1u || windowCount > 8u)
	{
		m_strStatus = "Skill cancel row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 취소 창은 명령을 끊을 스킬의 수명에 속한다. 해당 스킬 행을 읽기 전에 등장한 취소 정의는 소유자를 특정할 수 없어 거절한다.
	if (owner == m_Skills.end())
	{
		m_strStatus = "Skill cancel row does not follow its skill";
		return false;
	}

	vector<PLAYER_CANCEL_WINDOW>& windows = "SKILL" == fields[2]  ? owner->second.SkillCancelWindows
											: "MOVE" == fields[2] ? owner->second.MoveCancelWindows
																  : owner->second.DodgeCancelWindows;

	if (!windows.empty())
	{
		m_strStatus = "Skill cancel row is duplicated";
		return false;
	}

	if (!Parse_CancelWindows(fields[4], windowCount, owner->second.iActionDurationMs, windows))
	{
		return false;
	}

	return true;
}

// Parse_BootstrapRows의 SKILLSTAGECANCEL 분기만 호출한다. 지정 combo stage에서 입력 종류에 맞는 취소창 vector를 선택해 구간을 해석한다.
// owner·stage·windows는 호출 중 차용하며 기존 중복 거부와 부분 작성 실패 정책을 유지한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillStageCancelRow(const vector<string_view>& fields)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t stageIndex = 0;
	uint32_t windowCount = 0;

	if (6u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], stageIndex) ||
		("SKILL" != fields[3] && "MOVE" != fields[3] && "DODGE" != fields[3]) || !ParseNumber(fields[4], windowCount) ||
		windowCount < 1u || windowCount > 8u)
	{
		m_strStatus = "Skill stage cancel row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 단계 취소는 스킬이 존재해도 지정 단계가 구성돼 있어야 한다. 범위 밖 번호를 다른 콤보 단계의 취소 시점으로 해석하지 않는다.
	if (owner == m_Skills.end() || stageIndex >= owner->second.ComboStages.size())
	{
		m_strStatus = "Skill stage cancel row does not follow its skill";
		return false;
	}

	PLAYER_COMBO_STAGE& stage = owner->second.ComboStages[stageIndex];
	vector<PLAYER_CANCEL_WINDOW>& windows = "SKILL" == fields[3]  ? stage.SkillCancelWindows
											: "MOVE" == fields[3] ? stage.MoveCancelWindows
																  : stage.DodgeCancelWindows;

	if (!windows.empty())
	{
		m_strStatus = "Skill stage cancel row is duplicated";
		return false;
	}

	if (!Parse_CancelWindows(fields[5], windowCount, stage.iActionDurationMs, windows))
	{
		return false;
	}

	return true;
}

// Parse_BootstrapRows의 SKILLHIT 분기만 호출한다. 피해 profile을 가진 ACTIVE skill의 packed 타격 목록을 지역 hits에 준비한다.
// 기존 빈 목록 조건과 hit 수 상한을 통과한 뒤에만 owner의 Hits를 성공한 목록으로 교체한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillHitRow(const vector<string_view>& fields)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t hitCount = 0;

	if (4u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], hitCount) ||
		hitCount < 1u || hitCount > 192u)
	{
		m_strStatus = "Skill hit row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 일반 타격 목록은 피해 프로필이 있고 해당 종류를 지원하는 소유자에게 한 번만 붙인다. 기존 타격을 뒤의 행으로 바꾸지 않는다.
	if (owner == m_Skills.end() || !owner->second.Hits.empty() || owner->second.strDamageProfileId.empty() ||
		LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE != owner->second.eSkillKind)
	{
		m_strStatus = "Skill hit row does not follow its skill";
		return false;
	}

	vector<PLAYER_SKILL_HIT> hits;

	if (!Parse_SkillHits(fields[3], hitCount, owner->second.iActionDurationMs, hits))
	{
		return false;
	}

	owner->second.Hits = move(hits);

	return true;
}

// Parse_BootstrapRows의 SKILLSTAGEHIT 분기만 호출한다. 기존 combo stage의 타격 목록을 그 stage 길이로 검증한 뒤 Hits에 이동한다.
// 지역 hits가 파싱 중 값을 소유하며 실패 시 owner 목록 교체 없이 하위 진단을 반환한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillStageHitRow(const vector<string_view>& fields)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t stageIndex = 0;
	uint32_t hitCount = 0;

	if (5u != fields.size() || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], stageIndex) ||
		!ParseNumber(fields[3], hitCount) || hitCount < 1u || hitCount > 192u)
	{
		m_strStatus = "Skill stage hit row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 단계별 타격은 피해 프로필을 가진 스킬의 구성된 콤보 단계에만 붙일 수 있다. 유효한 소유를 확인한 뒤 타격 시각을 읽는다.
	if (owner == m_Skills.end() || owner->second.strDamageProfileId.empty() ||
		stageIndex >= owner->second.ComboStages.size() || !owner->second.ComboStages[stageIndex].Hits.empty())
	{
		m_strStatus = "Skill stage hit row does not follow its skill";
		return false;
	}

	PLAYER_COMBO_STAGE& stage = owner->second.ComboStages[stageIndex];
	vector<PLAYER_SKILL_HIT> hits;

	if (!Parse_SkillHits(fields[4], hitCount, stage.iActionDurationMs, hits))
	{
		return false;
	}

	stage.Hits = move(hits);

	return true;
}

// Parse_BootstrapRows의 SKILLPROJ 분기만 호출한다. 피해 profile을 가진 ACTIVE skill에 projectile 행을 생성 시각·index 순서로 추가한다.
// 공통 projectile parser가 owner vector를 수정한다. 이 helper의 false는 미처리가 아니라 로드 실패다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillProjectileRow(const vector<string_view>& fields)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;

	if (fields.size() < 2u || !ParseNumber(fields[1], ownerSkillId))
	{
		m_strStatus = "Skill projectile row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 독립 투사체 행은 피해 정의가 있는 액티브 스킬을 참조해야 한다. 다른 스킬의 근접 타격이나 단계별 투사체와 섞지 않는다.
	if (owner == m_Skills.end() || owner->second.strDamageProfileId.empty() ||
		LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE != owner->second.eSkillKind)
	{
		m_strStatus = "Skill projectile row does not follow its skill";
		return false;
	}

	if (!Parse_SkillProjectile(fields, 2u, owner->second.iActionDurationMs, owner->second.Projectiles))
	{
		return false;
	}

	return true;
}

// Parse_BootstrapRows의 SKILLSTAGEPROJ 분기만 호출한다. 지정 combo stage에 projectile 행을 그 stage의 action 길이로 제한해 추가한다.
// stage와 Projectiles를 호출 중 빌리고 하위 parser의 오류와 기존 append 순서를 그대로 전달한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows
bool CGameplayCatalog::Parse_BootstrapSkillStageProjectileRow(const vector<string_view>& fields)
{
	LostArk::Shared::SKILL_ID ownerSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint32_t stageIndex = 0;

	if (fields.size() < 3u || !ParseNumber(fields[1], ownerSkillId) || !ParseNumber(fields[2], stageIndex))
	{
		m_strStatus = "Skill stage projectile row is invalid";
		return false;
	}

	const auto owner = m_Skills.find(ownerSkillId);

	// 판단 1. 단계 투사체는 부모 스킬의 피해 프로필과 실제 콤보 단계 번호가 모두 필요하다. 두 연결 중 하나라도 없으면 발사 정의를 만들지 않는다.
	if (owner == m_Skills.end() || owner->second.strDamageProfileId.empty() ||
		stageIndex >= owner->second.ComboStages.size())
	{
		m_strStatus = "Skill stage projectile row does not follow its skill";
		return false;
	}

	PLAYER_COMBO_STAGE& stage = owner->second.ComboStages[stageIndex];

	if (!Parse_SkillProjectile(fields, 3u, stage.iActionDurationMs, stage.Projectiles))
	{
		return false;
	}

	return true;
}

// 남는 입력 행과 필수 정의 누락을 확인한 뒤 쿠크 제품의 보스·패턴·시퀀스·revision이 함께 있는지 검사한다. 실패 순서를 유지한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapDefinitions(istream& input, string& line)
{
	if (getline(input, line) || m_Skills.empty() || m_Players.empty() || m_Bosses.empty() || m_BossPatterns.empty() ||
		m_BossCombatObjects.empty() || m_ValtanTimelines.empty() || m_DamageRatePercentByProfileId.empty() ||
		!m_ValtanPresentationGenerationId.Is_Valid())
	{
		m_strStatus = "Gameplay bootstrap has trailing rows or missing definitions";
		return false;
	}

	const bool hasKoukuSaydonBoss = m_Bosses.contains("BOSS_KOUKUSAYDON_G1_KOUKU");
	const bool hasKoukuSaydonPatterns = m_BossPatterns.contains("ENCOUNTER_KOUKUSAYDON_G1");
	const bool hasKoukuSaydonSequence = m_BossPatternSequences.contains("ENCOUNTER_KOUKUSAYDON_G1");
	const bool hasAnyKoukuSaydonProductComponent = hasKoukuSaydonBoss || hasKoukuSaydonPatterns ||
												   hasKoukuSaydonSequence || 0u != m_iKoukuSaydonProductSourceRevision;

	// 판단 1. 쿠크 제품 데이터가 일부라도 있으면 보스·패턴·시퀀스·원본 리비전이 한 묶음이어야 한다. 서로 다른 게시 상태의 행을 합친 카탈로그를 막는다.
	if (hasAnyKoukuSaydonProductComponent && (!hasKoukuSaydonBoss || !hasKoukuSaydonPatterns ||
											  !hasKoukuSaydonSequence || 0u == m_iKoukuSaydonProductSourceRevision))
	{
		m_strStatus = "KoukuSaydon Product source revision and catalog rows are incomplete";
		return false;
	}

	return true;
}

// 완성된 플레이어·스킬·damage·ember 정의를 대조한다. 비용 상한과 stage 시계는 행 해석 뒤에만 판단하며 첫 실패를 그대로 반환한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapSkills(const BOOTSTRAP_ROW_CONTEXT& rowContext)
{
	const auto& skillCombatTraitOwners = rowContext.skillCombatTraitOwners;

	// 판단 1. 스킬마다 전투 특성 행이 하나씩 있어야 명중·무력화·카운터를 해석할 수 있다. 전체 수가 맞지 않으면 불완전한 게시로 거절한다.
	if (skillCombatTraitOwners.size() != m_Skills.size())
	{
		m_strStatus = "Player skill combat traits are incomplete";
		return false;
	}

	/* 행 정렬 때문에 skill cost의 pool 검사는 로드 뒤에 한다. 전체 class 중 최대 pool을 공통 상한으로 사용한다. */
	uint32_t largestResourcePool = 0;
	uint32_t largestIdentityPool = 0;

	for (const auto& [characterClass, player] : m_Players)
	{
		(void)characterClass;
		largestResourcePool = (max)(largestResourcePool, player.iMaximumResource);
		largestIdentityPool = (max)(largestIdentityPool, player.iMaximumIdentity);
	}

	for (const auto& [skillId, skill] : m_Skills)
	{
		(void)skillId;

		const auto* damageProfile = Find_DamageProfile(skill.strDamageProfileId);

		if (nullptr != damageProfile && 0u != damageProfile->iBossHealthBarDamage &&
			LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE != skill.eSkillKind)
		{
			m_strStatus = "Boss health-bar damage requires a single-stage ACTIVE skill";
			return false;
		}

		const bool isCombo = LostArk::Shared::PLAYER_SKILL_KIND::COMBO == skill.eSkillKind;
		const bool validStageCount = isCombo ? (skill.ComboStages.size() >= 2u && skill.ComboStages.size() <= 8u)
											 : (LostArk::Shared::PLAYER_SKILL_KIND::HOLD == skill.eSkillKind
													? skill.ComboStages.size() == 3u
													: (LostArk::Shared::PLAYER_SKILL_KIND::COUNTER == skill.eSkillKind
														   ? skill.ComboStages.size() == 2u
														   : skill.ComboStages.empty()));

		if (!validStageCount ||
			(isCombo && (skill.ComboStages.back().iComboAdvanceMs != skill.ComboStages.back().iActionDurationMs ||
						 0u != skill.ComboStages.back().iInputOpenMs || 0u != skill.ComboStages.back().iInputCloseMs)))
		{
			m_strStatus = "Player skill stage contract is invalid";
			return false;
		}

		// 판단 2. 콤보는 각 단계가 다음 입력을 받을 수 있는 시점을 따로 갖는다. 명중과 발사체 생성 시각이 이 단계 경계에 앞서는지 단계별로 검사한다.
		if (isCombo)
		{
			for (size_t stageIndex = 0u; stageIndex < skill.ComboStages.size(); ++stageIndex)
			{
				const PLAYER_COMBO_STAGE& stage = skill.ComboStages[stageIndex];
				const bool isFinalStage = stageIndex + 1u == skill.ComboStages.size();
				const bool isAutomaticStage = !isFinalStage && 0u == stage.iInputOpenMs && 0u == stage.iInputCloseMs;

				if ((isAutomaticStage && stage.iComboAdvanceMs != stage.iActionDurationMs) ||
					(!isFinalStage && !isAutomaticStage &&
					 (stage.iInputOpenMs >= stage.iInputCloseMs || stage.iInputCloseMs > stage.iActionDurationMs)))
				{
					m_strStatus = "Player combo stage input contract is invalid";
					return false;
				}

				uint64_t latestRequiredFireMs = 0u;

				for (const PLAYER_SKILL_HIT& hit : stage.Hits)
				{
					latestRequiredFireMs = (max)(latestRequiredFireMs,
												 static_cast<uint64_t>(hit.iTimeMs) +
													 static_cast<uint64_t>(hit.iRepeatCount - 1u) * hit.iRepeatMs);
				}

				for (const PLAYER_SKILL_PROJECTILE& projectile : stage.Projectiles)
				{
					latestRequiredFireMs = (max)(latestRequiredFireMs, static_cast<uint64_t>(projectile.iTimeMs));
				}

				if (stage.iComboAdvanceMs < latestRequiredFireMs)
				{
					m_strStatus = "Player combo boundary precedes a hit or projectile spawn";
					return false;
				}
			}
		}

		if (!skill.strDamageProfileId.empty() && 0u == Find_DamageRatePercent(skill.strDamageProfileId))
		{
			m_strStatus = "Player skill references missing damage profile";
			return false;
		}

		if (skill.iResourceCost > largestResourcePool || skill.iIdentityCost > largestIdentityPool)
		{
			m_strStatus = "Player skill costs more than any class can hold";
			return false;
		}
	}

	unordered_set<CHARACTER_CLASS_ID> classesWithIdentitySkillCost;

	for (const auto& [skillId, skill] : m_Skills)
	{
		(void)skillId;

		if (0u != skill.iIdentityCost)
		{
			classesWithIdentitySkillCost.insert(skill.eCharacterClass);
		}
	}

	for (const auto& [characterClass, player] : m_Players)
	{
		/* ember class는 용 형상의 유지 gauge를 소비한다. */
		if (0u != player.iMaximumIdentity && 0u == player.iIdentityDrainPerSecond &&
			0u == player.iIdentityStanceSwitchCost && 0u == player.iIdentityCyclic &&
			!m_EmberProfiles.contains(characterClass) && !classesWithIdentitySkillCost.contains(characterClass))
		{
			m_strStatus = "Player identity gauge never spends";
			return false;
		}
	}

	for (const auto& [characterClass, ember] : m_EmberProfiles)
	{
		const PLAYER_RUNTIME_PROFILE* owner = Find_Player(characterClass);

		if (nullptr == owner || 0u == owner->iMaximumIdentity || ember.iGaugeGainPerHit > owner->iMaximumIdentity)
		{
			m_strStatus = "Player ember profile has no identity gauge to fill";
			return false;
		}
	}

	for (const auto& [skillId, skill] : m_Skills)
	{
		(void)skillId;

		if (0u == skill.iEmberGain && 0u == skill.iEmberCost)
		{
			continue;
		}

		const GUARDIAN_EMBER_PROFILE* ember = Find_EmberProfile(skill.eCharacterClass);

		if (nullptr == ember || skill.iEmberGain > ember->iMaximumSockets || skill.iEmberCost > ember->iMaximumSockets)
		{
			m_strStatus = "Player ember skill belongs to a class without an ember profile";
			return false;
		}
	}

	return true;
}

// finale가 가리키는 종속 보스와 유한한 자식 공격을 검증하고 그 ID를 호출자 소유 set에 기록한다. 뒤의 보스·timeline 검증이 같은 set을 읽는다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Collect_BootstrapDependentBosses(unordered_set<string>& dependentBossArchetypeIds)
{
	for (const auto& [encounterId, patterns] : m_BossPatterns)
	{
		// 판단 1. 각 패턴 종료 기믹이 참조한 종속 보스부터 찾아야 이후 독립 보스와 소환체의 필수 구성 조건을 나눌 수 있다.
		for (const BOSS_PATTERN_DEFINITION& pattern : patterns)
		{
			if (BOSS_PATTERN_FINALE_KIND::NONE == pattern.Finale.eKind)
			{
				continue;
			}

			const auto ghost = m_Bosses.find(pattern.Finale.strGhostArchetypeId);
			const auto ghostParts = m_BossParts.find(pattern.Finale.strGhostArchetypeId);

			if (m_Bosses.end() == ghost || ghost->second.strEncounterId != encounterId ||
				(m_BossParts.end() != ghostParts && !ghostParts->second.empty()) || pattern.bInvulnerableWhileRunning ||
				pattern.Finale.iMaximumActiveGhosts < 1u || pattern.Finale.iMaximumActiveGhosts > 64u ||
				pattern.Finale.iAuxiliarySpawnIntervalMs > 600000u || pattern.Finale.iPortalSpawnIntervalMs > 600000u ||
				pattern.Finale.GhostPatternIds.empty() || pattern.Finale.GhostPatternIds.size() > 64u)
			{
				m_strStatus = "Boss finale dependent archetype is invalid";
				return false;
			}

			dependentBossArchetypeIds.insert(ghost->first);

			// 판단 1-1. 발탄 유령 피날레는 지정된 보조 기술 목록을 실행한다. 같은 이름을 다른 전투에서 검사하거나 필수 기술이 빠진 목록을 그대로 승인하지 않는다.
			if ("ENCOUNTER_VALTAN" == encounterId && "VALTAN_GHOST_FINALE" == pattern.strPatternId)
			{
				const vector<string> expectedGhostPatterns = {
					"VALTAN_WHIRLWIND",
					"VALTAN_FOUR_SLASH",
					"VALTAN_SEQUENCE_FOUR",
					"VALTAN_CROSS",
					"VALTAN_CHARGE",
					"VALTAN_CHARGE_2"};
				const vector<string> currentGhostPatterns(
					expectedGhostPatterns.begin(),
					expectedGhostPatterns.begin() + 4u);

				if (pattern.Finale.GhostPatternIds != expectedGhostPatterns &&
					pattern.Finale.GhostPatternIds != currentGhostPatterns)
				{
					m_strStatus = "Valtan ghost finale auxiliary skill pool is invalid";
					return false;
				}
			}

			unordered_set<string> childPatternIds;

			for (const string& patternId : pattern.Finale.GhostPatternIds)
			{
				const auto attack = ranges::find(patterns, patternId, &BOSS_PATTERN_DEFINITION::strPatternId);

				if (!childPatternIds.insert(patternId).second || patterns.end() == attack ||
					BOSS_PATTERN_FINALE_KIND::NONE != attack->Finale.eKind)
				{
					m_strStatus = "Boss finale dependent attack is missing or recursive";
					return false;
				}

				if (!HasFiniteBossStageGraph(*attack))
				{
					m_strStatus = "Boss finale dependent attack is not finite";
					return false;
				}
			}
		}
	}

	return true;
}

// 보스별 부위·패턴·stage·후속 그래프와 phase 계약을 기존 순서로 검사한다. spawn ID는 뒤 combat object 검증에 넘기며 실패는 원래 진단을 보존한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapBossPatterns(
	const BOOTSTRAP_ROW_CONTEXT& rowContext,
	const unordered_set<string>& dependentBossArchetypeIds,
	unordered_set<string>& spawnedBossCombatObjectIds)
{
	const auto& patternPolicyOwners = rowContext.patternPolicyOwners;
	const auto& patternSourceOwners = rowContext.patternSourceOwners;
	const auto& patternVerticalOffsetOwners = rowContext.patternVerticalOffsetOwners;
	const auto& patternStageVerticalOffsetOwners = rowContext.patternStageVerticalOffsetOwners;

	for (const auto& [archetypeId, boss] : m_Bosses)
	{
		const auto foundParts = m_BossParts.find(archetypeId);
		const bool isValtanPrimary = "BOSS_VALTAN" == archetypeId && "ENCOUNTER_VALTAN" == boss.strEncounterId;

		/* G1 encounter의 BOSS_KOUKUSAYDON_ archetype은 별도 부위 정의가 없어도 허용한다. */
		const bool isKoukuSaydonGateOne =
			"ENCOUNTER_KOUKUSAYDON_G1" == boss.strEncounterId && archetypeId.starts_with("BOSS_KOUKUSAYDON_");

		if ((m_BossParts.end() == foundParts || foundParts->second.empty()) &&
			!dependentBossArchetypeIds.contains(archetypeId) && !isKoukuSaydonGateOne)
		{
			m_strStatus = "Boss has no part definitions";
			return false;
		}

		uint32_t totalDamageReductionPercent = 0u;
		const vector<BOSS_PART_DEFINITION> emptyParts;
		const auto& bossParts = m_BossParts.end() == foundParts ? emptyParts : foundParts->second;

		for (const BOSS_PART_DEFINITION& part : bossParts)
		{
			if (part.strBossArchetypeId != archetypeId)
			{
				m_strStatus = "Boss part owner is invalid";
				return false;
			}

			totalDamageReductionPercent += part.iDamageReductionPercent;
		}

		if (totalDamageReductionPercent >= 100u)
		{
			m_strStatus = "Boss part damage reduction total is invalid";
			return false;
		}

		if (dependentBossArchetypeIds.contains(archetypeId))
		{
			const bool hasPrimary = Has_IndependentBoss(m_Bosses, boss, dependentBossArchetypeIds);

			if (!hasPrimary)
			{
				m_strStatus = "Dependent boss encounter has no independent owner";
				return false;
			}

			/* 종속 보스의 독립 소유자를 확인한 뒤 건너뛴다. 공유하는 전투 그래프는 주 보스 프로필에서 한 번만 검증한다. */
			continue;
		}

		const auto foundPatterns = m_BossPatterns.find(boss.strEncounterId);

		if (m_BossPatterns.end() == foundPatterns || foundPatterns->second.empty())
		{
			m_strStatus = "Boss encounter has no runtime patterns";
			return false;
		}

		size_t gameplayPhaseActionCount = 0u;
		bool hasExactValtanArenaBreakPhaseAction = false;
		bool hasExactValtanGhostRespawnPhaseAction = false;
		bool hasExactValtanHighJumpTypedVolley = false;
		size_t valtanHighJumpTypedVolleyCount = 0u;
		bool hasExactValtanGhostPortalTypedVolley = false;
		size_t valtanGhostPortalTypedVolleyCount = 0u;
		unordered_set<uint64_t> healthMechanicOrderKeys;

		for (const BOSS_PATTERN_DEFINITION& pattern : foundPatterns->second)
		{
			if (pattern.iTimelineDurationMs &&
				(!isKoukuSaydonGateOne || !CKoukuSaydonBrain::Validate_AnimationOnlyPattern(pattern, m_strStatus)))
			{
				if (m_strStatus.empty())
				{
					m_strStatus = "Independent row lifetime requires a valid Kouku pattern";
				}

				return false;
			}

			const bool hasAirborne =
				any_of(pattern.MechanicTriggers.begin(), pattern.MechanicTriggers.end(), Is_AirborneTrigger);
			const bool hasShowtimeTargets =
				(ranges::find(
					 pattern.MechanicTriggers,
					 BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SHOWTIME_PLAYER_TARGETS,
					 &BOSS_PATTERN_MECHANIC_TRIGGER::eKind) != pattern.MechanicTriggers.end());
			const bool hasPhysicalHook =
				any_of(pattern.LogicWindows.begin(), pattern.LogicWindows.end(), Has_TrackedGrip);

			if ((hasAirborne || hasShowtimeTargets || hasPhysicalHook) &&
				(!isKoukuSaydonGateOne || !CKoukuSaydonBrain::Validate_AnimationOnlyPattern(pattern, m_strStatus)))
			{
				if (m_strStatus.empty())
				{
					m_strStatus = "Albion airborne requires a Kouku Product pattern";
				}

				return false;
			}

			for (const auto& trigger : pattern.MechanicTriggers)
			{
				if ((trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_STAGE_PLAYERS) !=
						!trigger.PlayerEntryPositions.empty() ||
					trigger.PlayerEntryPositions.size() > 4u)
				{
					m_strStatus = "Card maze staging requires one to four destinations on its own trigger";
					return false;
				}

				// 판단 1. 십자 분신은 네 방향의 자식 패턴 실행 길이를 비교해야 한다. 쿠크 제품 부모가 맞고 실제 자식을 준비할 수 있는지 확인한 후 이 기믹을 허용한다.
				if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CROSS_DIRECTION_CLONES)
				{
					SERVER_WORLD_ENTITY candidate{};
					size_t selected = 0u;
					array<uint32_t, 4u> durations{};

					if (!isKoukuSaydonGateOne ||
						!CKoukuSaydonBrain::Validate_AnimationOnlyPattern(pattern, m_strStatus) ||
						!CKoukuSaydonBrain::Select_CrossDirection(
							candidate,
							pattern,
							trigger,
							*this,
							selected,
							durations,
							m_strStatus))
					{
						if (m_strStatus.empty())
						{
							m_strStatus = "Cross direction requires a Kouku Product parent";
						}

						return false;
					}
				}

				if (trigger.eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SUMMON_PATTERNS)
				{
					continue;
				}

				if (!isKoukuSaydonGateOne || trigger.PatternSpawns.empty() ||
					trigger.PatternSpawns.size() > KOUKU_SUMMON_MAX_PATTERN_SPAWNS)
				{
					m_strStatus = "Summon Pattern trigger requires one to sixteen spawns";
					return false;
				}

				for (const auto& spawn : trigger.PatternSpawns)
				{
					const auto child =
						ranges::find(foundPatterns->second, spawn.strPatternId, &BOSS_PATTERN_DEFINITION::strPatternId);

					if (child == foundPatterns->second.end())
					{
						m_strStatus = "Summoned Pattern is unavailable: " + spawn.strPatternId;
						return false;
					}

					if (!CKoukuSaydonBrain::Validate_SummonedPattern(pattern, *child, m_strStatus, true))
					{
						return false;
					}

					uint64_t childDurationMs = 0u;

					for (const auto& stage : child->Stages)
					{
						childDurationMs += stage.iDurationMs;
					}

					if (childDurationMs > trigger.iDurationMs)
					{
						m_strStatus = "Summoned Pattern exceeds its occurrence lifetime: " + spawn.strPatternId;
						return false;
					}
				}
			}

			for (const string& testArchetypeId : pattern.TestBossArchetypeIds)
			{
				const auto testBoss = m_Bosses.find(testArchetypeId);

				if (!isKoukuSaydonGateOne || m_Bosses.end() == testBoss ||
					testBoss->second.strEncounterId != pattern.strEncounterId ||
					dependentBossArchetypeIds.contains(testArchetypeId))
				{
					m_strStatus = "Boss pattern test boss is not an arena boss of its encounter";
					return false;
				}
			}

			const bool requiresFiniteGraph = BOSS_PATTERN_FINALE_KIND::NONE != pattern.Finale.eKind ||
											 "VALTAN_TRASH" == pattern.strPatternId ||
											 "VALTAN_TRASH_CATCH_IF" == pattern.strPatternId ||
											 "VALTAN_TRASH_CATCH_SUCCESS" == pattern.strPatternId ||
											 "VALTAN_TRASH_CATCH_FAIL" == pattern.strPatternId;

			if (requiresFiniteGraph && !HasFiniteBossStageGraph(pattern))
			{
				m_strStatus = "Boss bounded pattern stage graph is cyclic or dangling";
				return false;
			}

			const string patternPolicyKey = pattern.strEncounterId + "\n" + pattern.strPatternId;
			const bool hasVerticalOffset = 0.f != pattern.fVerticalOffsetM;
			const bool validVerticalOffset =
				isfinite(pattern.fVerticalOffsetM) && fabs(pattern.fVerticalOffsetM) <= 100.f &&
				(!hasVerticalOffset || (patternVerticalOffsetOwners.contains(patternPolicyKey) &&
										BOSS_PATTERN_MOTION_KIND::NONE == pattern.Motion.eKind));
			const bool isNormal = BOSS_PATTERN_SELECTION::NORMAL == pattern.eSelection;
			const bool isHealthMechanic = BOSS_PATTERN_SELECTION::HEALTH_BAR == pattern.eSelection;
			const bool isTestOnly = BOSS_PATTERN_SELECTION::TEST_ONLY == pattern.eSelection;
			const bool validNormalSelection =
				isNormal && pattern.iMinimumHealthBar >= 1u && pattern.iMaximumHealthBar >= pattern.iMinimumHealthBar &&
				pattern.iMaximumHealthBar <= boss.iMaximumHealthBars && 0u == pattern.iTriggerHealthBar &&
				0u == pattern.iTriggerOrder && pattern.iSelectionWeight > 0u && pattern.iMaximumConsecutiveUses > 0u;
			const bool hasNoHealthWindow = 0u == pattern.iMinimumHealthBar && 0u == pattern.iMaximumHealthBar;
			const bool hasValidHealthWindow = pattern.iMinimumHealthBar >= 1u &&
											  pattern.iMaximumHealthBar >= pattern.iMinimumHealthBar &&
											  pattern.iMaximumHealthBar <= boss.iMaximumHealthBars;
			const bool validHealthSelection = isHealthMechanic && (hasNoHealthWindow || hasValidHealthWindow) &&
											  pattern.iTriggerHealthBar >= 1u &&
											  pattern.iTriggerHealthBar <= boss.iMaximumHealthBars &&
											  pattern.iTriggerOrder > 0u && 0u == pattern.iSelectionWeight;
			const bool validTestSelection =
				isTestOnly && 0u == pattern.iMinimumHealthBar && 0u == pattern.iMaximumHealthBar &&
				0u == pattern.iTriggerHealthBar && 0u == pattern.iTriggerOrder && 0u == pattern.iSelectionWeight &&
				0u == pattern.iMaximumConsecutiveUses &&
				(BOSS_PATTERN_CATEGORY::MECHANIC != pattern.eCategory || isKoukuSaydonGateOne);
			const bool validSelection = validNormalSelection || validHealthSelection || validTestSelection;

			// 수동 저작 test clip에는 추출 skill 출처가 없다. publisher가 PATTERNSOURCE를 생략하는 경우만 허용하고 일반 pattern·잘못된 명시 행은 계속 거부한다.
			const bool isAuthoredValtanTest = "ENCOUNTER_VALTAN" == pattern.strEncounterId && isTestOnly &&
											  !patternSourceOwners.contains(patternPolicyKey) &&
											  0u == pattern.iSourcePrimaryActionId && 0u == pattern.iSourceShapeCount &&
											  0u == pattern.iSourceCooldownMs && 0u == pattern.iSourceCooldownTicks &&
											  0u == pattern.iSourceRangeUnits && 0u == pattern.iSourceApproachUnits &&
											  0u == pattern.iSourceTurnDegrees;

			// 판단 2. 선택 조건·높이 보정·정책 소유자가 유효한지 먼저 본다. 앵커를 바라보는 조준은 앵커로 도약하는 모션과 짝이어야 한다.
			//   도약이 있으면 단계·이륙/이동 구간이 실제 해당 단계의 길이 안에 들어야 한다. 이후 원본 액션 ID의 쿠크/저작 발탄 예외와 예상 단계 개수까지 대조한다.
			//   하나라도 맞지 않으면 수집된 후보 패턴을 실행 카탈로그로 채택하지 않는다.
			if (!validSelection || !validVerticalOffset || !patternPolicyOwners.contains(patternPolicyKey) ||
				(BOSS_PATTERN_AIM_POLICY::FACE_MOTION_ANCHOR == pattern.eAimPolicy &&
				 BOSS_PATTERN_MOTION_KIND::LEAP_TO_ANCHOR != pattern.Motion.eKind) ||
				(BOSS_PATTERN_MOTION_KIND::NONE != pattern.Motion.eKind &&
				 (pattern.Stages.empty() || 0u == pattern.Motion.iTravelStageIndex ||
				  pattern.Motion.iTravelStageIndex >= pattern.Stages.size() ||
				  pattern.Motion.iTakeoffStartMs >= pattern.Motion.iTakeoffEndMs ||
				  pattern.Motion.iTakeoffEndMs > pattern.Stages.front().iDurationMs ||
				  pattern.Motion.iTravelStartMs >= pattern.Motion.iTravelEndMs ||
				  pattern.Motion.iTravelEndMs > pattern.Stages[pattern.Motion.iTravelStageIndex].iDurationMs)) ||
				(0u == pattern.iSourcePrimaryActionId && !isKoukuSaydonGateOne && !isAuthoredValtanTest) ||
				pattern.Stages.size() != pattern.iExpectedStageCount)
			{
				m_strStatus = "Boss pattern selection or stage count is invalid";
				return false;
			}

			if (BOSS_PATTERN_SELECTION::HEALTH_BAR == pattern.eSelection)
			{
				const uint64_t mechanicOrderKey = (static_cast<uint64_t>(pattern.iTriggerHealthBar) << 32u) |
												  static_cast<uint64_t>(pattern.iTriggerOrder);

				if (!healthMechanicOrderKeys.insert(mechanicOrderKey).second)
				{
					m_strStatus = "Boss health mechanic trigger bar/order pair is duplicated";
					return false;
				}
			}

			// 판단 3. 위치 키를 제공했으면 실제 시작점과 끝점에 도달해야 한다. 키가 없는 기본 보간은 높이를 고정하므로 시작·끝 높이가 달라서는 안 된다.
			if (pattern.BossMotion)
			{
				const auto& motion = *pattern.BossMotion;

				if (motion.Keys.empty() ? motion.StartPosition[1] != motion.EndPosition[1]
										: (motion.Keys.size() < 2u || motion.Keys.size() > 512u ||
										   motion.Keys.front().iTimeMs != motion.iStartMs ||
										   motion.Keys.back().iTimeMs != motion.iEndMs ||
										   motion.Keys.front().Position != motion.StartPosition ||
										   motion.Keys.back().Position != motion.EndPosition))
				{
					m_strStatus =
						"Boss Motion keys must include both exact endpoints, or retain the linear base height";
					return false;
				}

				uint64_t durationMs = 0u;

				for (const auto& stage : pattern.Stages)
				{
					durationMs += stage.iDurationMs;
				}

				if (!isKoukuSaydonGateOne || pattern.bResetBossToSpawn || pattern.ResetBossYawDegrees ||
					pattern.BossMotion->iEndMs > durationMs ||
					any_of(pattern.MechanicTriggers.begin(), pattern.MechanicTriggers.end(), Is_TeleportTrigger))
				{
					m_strStatus = "Boss Motion exceeds its Pattern or conflicts with another position policy";
					return false;
				}
			}

			unordered_set<string> activeStageActions;
			bool patternOwnsBossResponse = false;

			for (size_t stageIndex = 0u; stageIndex < pattern.Stages.size(); ++stageIndex)
			{
				const BOSS_PATTERN_STAGE_DEFINITION& stage = pattern.Stages[stageIndex];

				// 판단 4. 행 단위 검증 뒤, 완성된 stage의 판정 시각과 기존 pulse schedule을 대조한다.
				// contacts가 없으면 기존 stage 판정을 그대로 사용한다. contacts가 있는 경우는
				// 피해 pulse와 허용된 이동만 사용할 수 있어 별도의 판정 시계를 만들지 않는다.
				if (!LostArk::Shared::Validate_StageAttackContacts(
						stage.AttackContacts,
						stage.iDurationMs,
						stage.HitOffsetsMs,
						stage.iHitCount,
						stage.iHitDelayMs,
						stage.iHitIntervalMs) ||
					(!stage.AttackContacts.empty() &&
					 (stage.eHitActivationKind != BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE ||
					  stage.ePlayerResponse != BOSS_PATTERN_PLAYER_RESPONSE::DAMAGE ||
					  (stage.Motion.eKind != BOSS_PATTERN_STAGE_MOTION_KIND::NONE &&
					   stage.Motion.eKind != BOSS_PATTERN_STAGE_MOTION_KIND::TO_ARENA_CENTER))))
				{
					m_strStatus = "Stage contacts do not match ordinary pulse authority";
					return false;
				}

				const bool zeroShapeValues = 0.f == stage.fHitOuterRadius && 0.f == stage.fHitInnerRadius &&
											 0.f == stage.fHitAngleDegrees && 0.f == stage.fHitLength &&
											 0.f == stage.fHitHalfWidth;
				bool validShape = false;

				switch (stage.eHitShape)
				{
				case BOSS_PATTERN_HIT_SHAPE::NONE:
					validShape = zeroShapeValues && 0u == stage.iHitCount && 0u == stage.iHitIntervalMs &&
								 stage.HitOffsetsMs.empty() && stage.strDamageProfileId.empty();
					break;
				case BOSS_PATTERN_HIT_SHAPE::CIRCLE:
					validShape = stage.fHitOuterRadius > 0.f && 0.f == stage.fHitInnerRadius &&
								 0.f == stage.fHitAngleDegrees && 0.f == stage.fHitLength && 0.f == stage.fHitHalfWidth;
					break;
				case BOSS_PATTERN_HIT_SHAPE::RING:
					validShape = stage.fHitOuterRadius > stage.fHitInnerRadius && stage.fHitInnerRadius > 0.f &&
								 0.f == stage.fHitAngleDegrees && 0.f == stage.fHitLength && 0.f == stage.fHitHalfWidth;
					break;
				case BOSS_PATTERN_HIT_SHAPE::CONE:
					validShape = stage.fHitAngleDegrees > 0.f && stage.fHitAngleDegrees <= 180.f &&
								 stage.fHitLength > 0.f && 0.f == stage.fHitOuterRadius &&
								 0.f == stage.fHitInnerRadius && 0.f == stage.fHitHalfWidth;
					break;
				case BOSS_PATTERN_HIT_SHAPE::BOX:
				case BOSS_PATTERN_HIT_SHAPE::CROSS:
				case BOSS_PATTERN_HIT_SHAPE::SIX_DIRECTIONS:
					validShape = stage.fHitLength > 0.f && stage.fHitHalfWidth > 0.f && 0.f == stage.fHitOuterRadius &&
								 0.f == stage.fHitInnerRadius && 0.f == stage.fHitAngleDegrees;
					break;
				}

				// 판단 5. 피격 형태가 있는 단계만 명중 수와 시각의 관계를 검사한다. 명시적인 타격 오프셋을 준 경우와 기본 간격으로 나누는 경우를 구분한다.
				if (BOSS_PATTERN_HIT_SHAPE::NONE != stage.eHitShape)
				{
					const bool hasExplicitHitOffsets = !stage.HitOffsetsMs.empty();
					const bool validExplicitHitOffsets = hasExplicitHitOffsets &&
														 stage.HitOffsetsMs.size() == stage.iHitCount &&
														 0u == stage.iHitIntervalMs && 0u == stage.iHitDelayMs &&
														 stage.HitOffsetsMs.back() < stage.iDurationMs &&
														 adjacent_find(
															 stage.HitOffsetsMs.begin(),
															 stage.HitOffsetsMs.end(),
															 greater_equal<uint32_t>()) == stage.HitOffsetsMs.end();
					const bool validLegacyHitSchedule =
						!hasExplicitHitOffsets &&
						BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE == stage.eHitActivationKind &&
						(1u == stage.iHitCount ? 0u == stage.iHitIntervalMs : stage.iHitIntervalMs > 0u) &&
						static_cast<uint64_t>(stage.iHitDelayMs) +
								static_cast<uint64_t>(stage.iHitCount - 1u) * stage.iHitIntervalMs <
							stage.iDurationMs;
					const bool validActiveWindow =
						BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW == stage.eHitActivationKind &&
						0u == stage.iHitCount && 0u == stage.iHitIntervalMs && 0u == stage.iHitDelayMs &&
						stage.HitOffsetsMs.empty() && stage.iHitActivationLifetimeMs > 0u &&
						static_cast<uint64_t>(stage.iHitActivationStartMs) + stage.iHitActivationLifetimeMs <=
							stage.iDurationMs;

					validShape = validShape &&
								 ((stage.iHitCount > 0u &&
								   BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE == stage.eHitActivationKind &&
								   (validExplicitHitOffsets || validLegacyHitSchedule) &&
								   0u == stage.iHitActivationStartMs && 0u == stage.iHitActivationLifetimeMs) ||
								  validActiveWindow) &&
								 0u != Find_DamageRatePercent(stage.strDamageProfileId);
				}

				const bool validHitAnchor =
					isfinite(stage.fHitAnchorForwardOffsetM) && isfinite(stage.fHitAnchorRightOffsetM) &&
					isfinite(stage.fHitAnchorYawOffsetDegrees) && fabs(stage.fHitAnchorForwardOffsetM) <= 1000.f &&
					fabs(stage.fHitAnchorRightOffsetM) <= 1000.f && fabs(stage.fHitAnchorYawOffsetDegrees) <= 360.f &&
					(BOSS_PATTERN_HIT_SHAPE::NONE != stage.eHitShape ||
					 (BOSS_PATTERN_HIT_ANCHOR_KIND::BOSS_CURRENT == stage.eHitAnchorKind &&
					  0.f == stage.fHitAnchorForwardOffsetM && 0.f == stage.fHitAnchorRightOffsetM &&
					  0.f == stage.fHitAnchorYawOffsetDegrees &&
					  BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE == stage.eHitActivationKind &&
					  0u == stage.iHitActivationStartMs && 0u == stage.iHitActivationLifetimeMs));
				const bool validPortalHitAuthority =
					(BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH != stage.Motion.eKind &&
					 BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_CROSS_ARENA != stage.Motion.eKind) ||
					(BOSS_PATTERN_HIT_ANCHOR_KIND::BOSS_CURRENT == stage.eHitAnchorKind &&
					 0.f == stage.fHitAnchorForwardOffsetM && 0.f == stage.fHitAnchorRightOffsetM &&
					 0.f == stage.fHitAnchorYawOffsetDegrees &&
					 BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE == stage.eHitActivationKind);
				const bool validPlayerResponse =
					(BOSS_PATTERN_PLAYER_RESPONSE::DAMAGE == stage.ePlayerResponse &&
					 LostArk::Shared::PLAYER_ATTACHMENT_SLOT::NONE == stage.eAttachmentSlot) ||
					(BOSS_PATTERN_PLAYER_RESPONSE::CAPTURE == stage.ePlayerResponse &&
					 LostArk::Shared::PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND == stage.eAttachmentSlot &&
					 BOSS_PATTERN_HIT_SHAPE::NONE != stage.eHitShape && 0.f == stage.fPushRangeM &&
					 0u == stage.iPushMs && !stage.bKnockdown && 0u == stage.iDownMs);
				const bool validCounterProxy =
					(!stage.bHasCounterProxy && BOSS_PATTERN_COUNTER_PROXY_KIND::NONE == stage.eCounterProxyKind &&
					 0.f == stage.fCounterProxyForwardOffsetM && 0.f == stage.fCounterProxyRightOffsetM &&
					 0.f == stage.fCounterProxyRadiusM && 0.f == stage.fCounterProxyArcDegrees) ||
					(stage.bHasCounterProxy && BOSS_PATTERN_HIT_SHAPE::NONE == stage.eHitShape &&
					 isfinite(stage.fCounterProxyForwardOffsetM) && isfinite(stage.fCounterProxyRightOffsetM) &&
					 isfinite(stage.fCounterProxyRadiusM) && isfinite(stage.fCounterProxyArcDegrees) &&
					 ((BOSS_PATTERN_COUNTER_PROXY_KIND::BOSS_LOCAL_CIRCLE == stage.eCounterProxyKind &&
					   fabs(stage.fCounterProxyForwardOffsetM) <= 20.f &&
					   fabs(stage.fCounterProxyRightOffsetM) <= 20.f && stage.fCounterProxyRadiusM > 0.f &&
					   stage.fCounterProxyRadiusM <= 20.f && 0.f == stage.fCounterProxyArcDegrees) ||
					  (BOSS_PATTERN_COUNTER_PROXY_KIND::BOSS_FORWARD_ARC == stage.eCounterProxyKind &&
					   0.f == stage.fCounterProxyForwardOffsetM && 0.f == stage.fCounterProxyRightOffsetM &&
					   0.f == stage.fCounterProxyRadiusM && 180.f == stage.fCounterProxyArcDegrees)));
				const bool hasBossResponse = BOSS_PATTERN_BOSS_RESPONSE_KIND::NONE != stage.eBossResponseKind;
				const bool validBossResponse =
					(!hasBossResponse && 0u == stage.iBossResponseThreshold) ||
					(BOSS_PATTERN_BOSS_RESPONSE_KIND::ACCUMULATED_HEALTH_DAMAGE == stage.eBossResponseKind &&
					 stage.iBossResponseThreshold > 0u && !pattern.bInvulnerableWhileRunning &&
					 !patternOwnsBossResponse);

				if (hasBossResponse)
				{
					patternOwnsBossResponse = true;
				}

				const string stageVerticalOffsetKey =
					pattern.strEncounterId + "\n" + pattern.strPatternId + "\n" + stage.strActionId;
				const bool hasStaggerResponse =
					(ranges::find(
						 stage.Branches,
						 BOSS_PATTERN_STAGE_OUTCOME::STAGGER_BROKEN,
						 &BOSS_PATTERN_STAGE_BRANCH::eOutcome) != stage.Branches.end());
				const bool hasStageVerticalOffset = 0.f != stage.fVerticalOffsetM;
				const bool validStageVerticalOffset =
					isfinite(stage.fVerticalOffsetM) && fabs(stage.fVerticalOffsetM) <= 100.f &&
					(!hasStageVerticalOffset || ((hasBossResponse || hasStaggerResponse) &&
												 BOSS_PATTERN_MOTION_KIND::NONE == pattern.Motion.eKind &&
												 BOSS_PATTERN_STAGE_MOTION_KIND::NONE == stage.Motion.eKind &&
												 patternStageVerticalOffsetOwners.contains(stageVerticalOffsetKey)));

				if (!validShape || !validHitAnchor || !validPortalHitAuthority || !validPlayerResponse ||
					!validCounterProxy || !validBossResponse || !validStageVerticalOffset ||
					(stage.bWallContact &&
					 (BOSS_PATTERN_STAGE_KIND::ACTIVE != stage.eStageKind ||
					  BOSS_PATTERN_HIT_SHAPE::NONE == stage.eHitShape || 0u == stage.iHitCount)) ||
					Has_ConflictingStageAfter(pattern.Stages, stageIndex, stage))
				{
					m_strStatus = "Boss pattern stage hit contract is invalid";
					return false;
				}

				const size_t timeoutCount = static_cast<size_t>(ranges::count(
					stage.Branches,
					BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
					&BOSS_PATTERN_STAGE_BRANCH::eOutcome));
				bool validBranches = 1u == timeoutCount && !stage.Branches.empty();
				bool hasWallContactOutcome = false;
				bool hasHealthDamageThresholdOutcome = false;

				for (const BOSS_PATTERN_STAGE_BRANCH& branch : stage.Branches)
				{
					validBranches =
						validBranches && (branch.strNextActionId.empty() || branch.strNextPatternId.empty());

					if (!branch.strNextActionId.empty())
					{
						const auto target = ranges::find(
							pattern.Stages,
							branch.strNextActionId,
							&BOSS_PATTERN_STAGE_DEFINITION::strActionId);

						validBranches = validBranches && target != pattern.Stages.end() &&
										branch.strNextActionId != stage.strActionId;
					}

					// 판단 6. 후속 패턴 ID가 있는 분기는 현재 단계의 액션 이름으로 해결할 수 없다. 같은 인카운터에서 후속 패턴을 찾아 허용되는 연결인지 확인한다.
					if (!branch.strNextPatternId.empty())
					{
						const auto target = ranges::find(
							foundPatterns->second,
							branch.strNextPatternId,
							&BOSS_PATTERN_DEFINITION::strPatternId);

						validBranches = validBranches && target != foundPatterns->second.end() &&
										branch.strNextPatternId != pattern.strPatternId &&
										BOSS_PATTERN_SELECTION::TEST_ONLY == target->eSelection &&
										BOSS_PATTERN_TARGET_POLICY::NONE == target->eTargetPolicy &&
										BOSS_PATTERN_AIM_POLICY::NONE == target->eAimPolicy;

						if (BOSS_PATTERN_STAGE_OUTCOME::HEALTH_DAMAGE_THRESHOLD_REACHED == branch.eOutcome)
						{
							validBranches = validBranches && target != foundPatterns->second.end() &&
											!target->Stages.empty() &&
											BOSS_PATTERN_STAGE_KIND::GROGGY == target->Stages.front().eStageKind;
						}
					}

					if (BOSS_PATTERN_STAGE_OUTCOME::HEALTH_DAMAGE_THRESHOLD_REACHED == branch.eOutcome)
					{
						hasHealthDamageThresholdOutcome = true;
						validBranches = validBranches && hasBossResponse && !branch.strNextPatternId.empty();
					}

					if (BOSS_PATTERN_STAGE_OUTCOME::WALL_CONTACT == branch.eOutcome)
					{
						hasWallContactOutcome = true;
						validBranches = validBranches && BOSS_PATTERN_STAGE_MOTION_KIND::FORWARD == stage.Motion.eKind;
					}

					if (BOSS_PATTERN_STAGE_OUTCOME::NAVIGATION_BLOCKED == branch.eOutcome)
					{
						validBranches = validBranches &&
										BOSS_PATTERN_PLAYER_RESPONSE::CAPTURE == stage.ePlayerResponse &&
										(BOSS_PATTERN_STAGE_MOTION_KIND::FORWARD == stage.Motion.eKind ||
										 !stage.Motion.RootMotion.empty());
					}
				}

				validBranches = validBranches && (hasBossResponse == hasHealthDamageThresholdOutcome);

				if (stage.bChargeImpact && !hasWallContactOutcome)
				{
					validBranches = false;
				}

				bool validActions = true;
				bool hasScheduledVolleyClock = false;
				uint32_t scheduledVolleyFirstOffsetMs = 0u;
				uint32_t scheduledVolleyCount = 0u;
				uint32_t scheduledVolleyIntervalMs = 0u;

				for (const BOSS_PATTERN_STAGE_ACTION& action : stage.Actions)
				{
					if (BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY != action.eKind &&
						!IsValidBossPatternStageAction(
							action.eTrigger,
							action.eKind,
							action.strTargetId,
							action.iValue,
							action.iDurationMs,
							action.eReleaseMode,
							action.fReleaseSpeedMps,
							action.fReleaseYawOffsetDegrees))
					{
						validActions = false;
						continue;
					}

					if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_SILENCE == action.eKind &&
						action.iDurationMs < stage.iDurationMs)
					{
						validActions = false;
						continue;
					}

					// 판단 7. gameplay phase를 바꾸는 단계는 지형 파괴와 연동되는 발탄 전환 계약에 영향을 준다. 지정된 기믹·단계 조합과 횟수를 확인해 일반 공격에 같은 권한이 생기지 않게 한다.
					if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_GAMEPLAY_PHASE == action.eKind)
					{
						++gameplayPhaseActionCount;

						const bool exactArenaBreak = BOSS_PATTERN_SELECTION::HEALTH_BAR == pattern.eSelection &&
													 BOSS_PATTERN_CATEGORY::MECHANIC == pattern.eCategory &&
													 "VALTAN_ARENA_BREAK_109" == pattern.strPatternId &&
													 "IMPACT" == stage.strStageId &&
													 "valtan.mechanic.arena-break-109.impact" == stage.strActionId &&
													 BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == action.eTrigger &&
													 "boss.phase.gameplay" == action.strTargetId &&
													 2u == action.iValue && 0u == action.iDurationMs;
						const bool exactGhostRespawn = BOSS_PATTERN_SELECTION::TEST_ONLY == pattern.eSelection &&
													   BOSS_PATTERN_CATEGORY::NORMAL == pattern.eCategory &&
													   "VALTAN_GHOST_RESPAWN_AUDITION" == pattern.strPatternId &&
													   "STEP_01" == stage.strStageId &&
													   "valtan.sequence.respawn.step-01" == stage.strActionId &&
													   BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == action.eTrigger &&
													   "boss.phase.gameplay" == action.strTargetId &&
													   3u == action.iValue && 0u == action.iDurationMs;

						validActions = validActions && (exactArenaBreak || exactGhostRespawn);

						if ("BOSS_VALTAN" == archetypeId && "ENCOUNTER_VALTAN" == boss.strEncounterId &&
							exactArenaBreak)
						{
							hasExactValtanArenaBreakPhaseAction = true;
						}

						if ("BOSS_VALTAN" == archetypeId && "ENCOUNTER_VALTAN" == boss.strEncounterId &&
							exactGhostRespawn)
						{
							hasExactValtanGhostRespawnPhaseAction = true;
						}

						continue;
					}

					if (BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT == action.eKind ||
						BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY == action.eKind)
					{
						const auto combatObject = m_BossCombatObjects.find(action.strTargetId);
						const bool targetLocksOnStart =
							BOSS_PATTERN_TARGET_POLICY::LOCK_NEAREST_ON_START == pattern.eTargetPolicy ||
							BOSS_PATTERN_TARGET_POLICY::LOCK_RANDOM_ALIVE_ON_START == pattern.eTargetPolicy ||
							BOSS_PATTERN_TARGET_POLICY::LOCK_RANDOM_ALIVE_BEHIND_ON_START == pattern.eTargetPolicy;
						const bool fixedArea = combatObject != m_BossCombatObjects.end() &&
											   BOSS_COMBAT_OBJECT_KIND::FIXED_AREA == combatObject->second.eKind;
						const bool isVolley =
							BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY == action.eKind;

						// player별 volley는 stage 진입의 새 pose를 읽으며 pattern이 고정한 단일 target을 사용하지 않는다.
						const bool perPlayerFixedAreaVolley =
							fixedArea && isVolley &&
							BOSS_COMBAT_OBJECT_VOLLEY_POLICY::PER_ALIVE_PLAYER == action.Volley.ePolicy &&
							BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER ==
								combatObject->second.eOriginPolicy;
						const bool isStrugglingUnderfootVolley = Is_StrugglingUnderfootVolley(pattern, stage, action);
						const bool allowsIndependentInlineHitRockVolley =
							isVolley && 1u == stage.Actions.size() &&
							(isStrugglingUnderfootVolley ||
							 ("VALTAN_GROUND_ROAR" == pattern.strPatternId && "STEP_01" == stage.strStageId &&
							  "valtan.sequence.sequence.400440.0.step-01" == stage.strActionId &&
							  "combatobject.valtan.ground-roar.rock" == action.strTargetId) ||
							 ("VALTAN_STRUGGLING" == pattern.strPatternId && "STEP_04" == stage.strStageId &&
							  "valtan.sequence.warp-jump-four-hand-twohand-roar-roar-dead.step-04" ==
								  stage.strActionId &&
							  "combatobject.valtan.struggling.rock-pillar" == action.strTargetId) ||
							 ("VALTAN_STRUGGLING" == pattern.strPatternId && "STEP_08" == stage.strStageId &&
							  "valtan.sequence.warp-jump-four-hand-twohand-roar-roar-dead.step-08" ==
								  stage.strActionId &&
							  "combatobject.valtan.struggling.rock-pillar" == action.strTargetId) ||
							 ("VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK" == pattern.strPatternId &&
							  "COMBO_STEP_18" == stage.strStageId &&
							  "valtan.mechanic.terrain-destruction-3.combo.step-18" == stage.strActionId &&
							  "combatobject.valtan.terrain-3.combo-rock" == action.strTargetId) ||
							 ("VALTAN_TERRAIN_DESTRUCTION_9_OCLOCK" == pattern.strPatternId &&
							  "COMBO_STEP_18" == stage.strStageId &&
							  "valtan.mechanic.terrain-destruction-9.combo.step-18" == stage.strActionId &&
							  "combatobject.valtan.terrain-9.combo-rock" == action.strTargetId));
						const bool isScheduledVolley =
							isVolley && (0u != action.Volley.iFirstSpawnOffsetMs || action.Volley.iSpawnCount > 1u);

						// 판단 8. 같은 단계에서 예약한 연속 발사는 첫 회차의 시각표를 기준으로 비교한다. 서로 다른 발사 시간표가 하나의 동작에서 동시에 진행되는 구성을 걸러낸다.
						if (isScheduledVolley)
						{
							if (!hasScheduledVolleyClock)
							{
								hasScheduledVolleyClock = true;
								scheduledVolleyFirstOffsetMs = action.Volley.iFirstSpawnOffsetMs;
								scheduledVolleyCount = action.Volley.iSpawnCount;
								scheduledVolleyIntervalMs = action.Volley.iSpawnIntervalMs;
							}
							else if (
								scheduledVolleyFirstOffsetMs != action.Volley.iFirstSpawnOffsetMs ||
								scheduledVolleyCount != action.Volley.iSpawnCount ||
								scheduledVolleyIntervalMs != action.Volley.iSpawnIntervalMs)
							{
								validActions = false;
							}
						}

						const bool isValtanGhostPortal = isVolley && "BOSS_VALTAN" == archetypeId &&
														 "ENCOUNTER_VALTAN" == boss.strEncounterId &&
														 "VALTAN_GHOST_PORTAL_ONCE" == pattern.strPatternId;

						if (isValtanGhostPortal)
						{
							++valtanGhostPortalTypedVolleyCount;
						}

						if (isVolley && "BOSS_VALTAN" == archetypeId && "ENCOUNTER_VALTAN" == boss.strEncounterId &&
							"VALTAN_HIGH_JUMP" == pattern.strPatternId)
						{
							++valtanHighJumpTypedVolleyCount;
						}

						// 판단 9. 발탄 높이뛰기의 공중 단계 첫 행동인지 확인하고, 지속 4초 이상인 그 행동이 지정 도끼를 생존자당 하나씩 중첩 없이 내는지 본다.
						//   총 36개, 0ms부터 1333ms 간격의 3회, 스폰 주변 난수 4개·반경 14m·높이 허용 1m가 모두 맞을 때만 정확한 연사 정의를 찾았다고 표시한다. 다른 행동은 이 표시를 바꾸지 않는다.
						if (isVolley && "BOSS_VALTAN" == archetypeId && "ENCOUNTER_VALTAN" == boss.strEncounterId &&
							"VALTAN_HIGH_JUMP" == pattern.strPatternId && "AIRBORNE" == stage.strStageId &&
							"valtan.attack.high-jump.airborne" == stage.strActionId && stage.iDurationMs >= 4000u &&
							!stage.Actions.empty() && &action == &stage.Actions.front() &&
							"combatobject.valtan.high-jump.target-axe" == action.strTargetId &&
							BOSS_COMBAT_OBJECT_VOLLEY_POLICY::PER_ALIVE_PLAYER == action.Volley.ePolicy &&
							1u == action.Volley.iCountPerResolvedTarget &&
							BOSS_COMBAT_OBJECT_LAYOUT_KIND::SINGLE == action.Volley.eLayout &&
							!action.Volley.bAllowOverlap &&
							/* 1333ms 간격의 3파동이다. 생존 player별 추적 도끼와 spawn 주변 무작위 4개를 포함해 총 36개로 제한한다. */
							36u == action.Volley.iMaximumTotalObjects && 3u == action.Volley.iSpawnCount &&
							0u == action.Volley.iFirstSpawnOffsetMs && 1333u == action.Volley.iSpawnIntervalMs &&
							4u == action.Volley.iArenaRandomCount && 14.f == action.Volley.fArenaRandomRadiusM &&
							1.f == action.Volley.fArenaHeightToleranceM &&
							BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::BOSS_SPAWN_POSITION ==
								action.Volley.eArenaAnchorPolicy)
						{
							hasExactValtanHighJumpTypedVolley = true;
						}

						const bool validBossRelativeMissile =
							m_BossCombatObjects.end() != combatObject &&
							(BOSS_COMBAT_OBJECT_DIRECTION_POLICY::RADIAL_INWARD ==
								 combatObject->second.eDirectionPolicy ||
							 BOSS_COMBAT_OBJECT_DIRECTION_POLICY::NEXT_RADIAL_SLOT ==
								 combatObject->second.eDirectionPolicy) &&
							BOSS_COMBAT_OBJECT_VOLLEY_POLICY::BOSS_RELATIVE == action.Volley.ePolicy;
						const bool validNextRadialSlotLayout =
							m_BossCombatObjects.end() == combatObject ||
							BOSS_COMBAT_OBJECT_DIRECTION_POLICY::NEXT_RADIAL_SLOT !=
								combatObject->second.eDirectionPolicy ||
							(isVolley && BOSS_COMBAT_OBJECT_VOLLEY_POLICY::BOSS_RELATIVE == action.Volley.ePolicy &&
							 BOSS_COMBAT_OBJECT_LAYOUT_KIND::RADIAL == action.Volley.eLayout &&
							 action.Volley.iCountPerResolvedTarget >= 2u &&
							 action.Volley.iMaximumTotalObjects == action.Volley.iCountPerResolvedTarget);

						// 판단 10. 유령 포털의 1900ms 활성 단계 첫 행동이 지정 돌진 오브젝트를 보스 상대 원점에서 내야 한다.
						//   3개를 반경 13.5m·시작 30도·간격 120도의 방사형으로 한 번 내며, 중첩·시간 오프셋·난수 배치가 없어야 한다.
						//   마지막으로 실제 오브젝트의 속도·거리·300ms 지연·거리 끝 소멸 여부·1900ms 수명을 확인한다. 전부 같아야 전용 포털 연사가 확인된다.
						if (isValtanGhostPortal && "ACTIVE" == stage.strStageId &&
							"valtan.ghost.portal-once.active" == stage.strActionId && 1900u == stage.iDurationMs &&
							!stage.Actions.empty() && &action == &stage.Actions.front() &&
							"combatobject.valtan.ghost.portal-charge" == action.strTargetId &&
							BOSS_COMBAT_OBJECT_VOLLEY_POLICY::BOSS_RELATIVE == action.Volley.ePolicy &&
							3u == action.Volley.iCountPerResolvedTarget &&
							BOSS_COMBAT_OBJECT_LAYOUT_KIND::RADIAL == action.Volley.eLayout &&
							fabs(action.Volley.fRadiusM - 13.5f) < 0.0001f &&
							30.f == action.Volley.fStartAngleDegrees && 120.f == action.Volley.fAngleStepDegrees &&
							!action.Volley.bAllowOverlap && 3u == action.Volley.iMaximumTotalObjects &&
							1u == action.Volley.iSpawnCount && 0u == action.Volley.iFirstSpawnOffsetMs &&
							0u == action.Volley.iSpawnIntervalMs && 0u == action.Volley.iArenaRandomCount &&
							fabs(combatObject->second.fSpeedMps - 17.9866814632f) < 0.0001f &&
							fabs(combatObject->second.fMaximumDistanceM - 23.3826859022f) < 0.0001f &&
							300u == combatObject->second.iMovementStartDelayMs &&
							!combatObject->second.bExpireOnDistanceEnd && 1900u == combatObject->second.iLifeMs)
						{
							hasExactValtanGhostPortalTypedVolley = true;
						}

						// 판단 11. 오브젝트가 실제로 존재하고 같은 조우·패턴·단계 행동이 소유해야 한다. 허용된 낙석 예외 외에는 단계 자체 타격과 중복될 수 없다.
						//   이어서 현재 생성 대상 ID를 집합에 넣어 중복을 거르고 방사형 슬롯·고정 장판의 원점 조건을 본다. 이 뒤에 실패해도 이번 검증의 지역 집합에는 ID가 들어갔을 수 있다.
						//   생존자별·보스 상대·중앙 연사의 원점이 실제 정의와 맞고, 일부 보스 상대 미사일을 제외한 이동형은 시작 방향을 고정해야 한다. 실패 상태에 패턴·단계·대상 ID를 남긴다.
						if (m_BossCombatObjects.end() == combatObject ||
							combatObject->second.strEncounterId != pattern.strEncounterId ||
							combatObject->second.strOwnerPatternId != pattern.strPatternId ||
							combatObject->second.strOwnerStageActionId != stage.strActionId ||
							(!allowsIndependentInlineHitRockVolley &&
							 BOSS_PATTERN_HIT_SHAPE::NONE != stage.eHitShape) ||
							!spawnedBossCombatObjectIds.insert(action.strTargetId).second ||
							!validNextRadialSlotLayout ||
							(fixedArea && !targetLocksOnStart && !perPlayerFixedAreaVolley &&
							 BOSS_COMBAT_OBJECT_ORIGIN_POLICY::BOSS_POSITION != combatObject->second.eOriginPolicy) ||
							(isVolley &&
							 ((BOSS_COMBAT_OBJECT_VOLLEY_POLICY::PER_ALIVE_PLAYER == action.Volley.ePolicy &&
							   BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER !=
								   combatObject->second.eOriginPolicy) ||
							  ((BOSS_COMBAT_OBJECT_VOLLEY_POLICY::BOSS_RELATIVE == action.Volley.ePolicy ||
								BOSS_COMBAT_OBJECT_VOLLEY_POLICY::ARENA_CENTER == action.Volley.ePolicy) &&
							   BOSS_COMBAT_OBJECT_ORIGIN_POLICY::BOSS_POSITION != combatObject->second.eOriginPolicy) ||
							  BOSS_COMBAT_OBJECT_VOLLEY_POLICY::NONE == action.Volley.ePolicy)) ||
							(!fixedArea && !validBossRelativeMissile &&
							 BOSS_PATTERN_AIM_POLICY::LOCK_FACING_ON_START != pattern.eAimPolicy))
						{
							m_strStatus = "Boss combat object spawn action join is invalid: " + pattern.strPatternId +
										  "/" + stage.strStageId + "/" + action.strTargetId;
							return false;
						}

						continue;
					}

					if (BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS == action.eKind &&
						0u == Find_DamageRatePercent(action.strTargetId))
					{
						m_strStatus = "Boss grabbed-player damage profile is missing";
						return false;
					}

					if ((BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS == action.eKind ||
						 BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS == action.eKind) &&
						(stage.Actions.size() != 1u || stage.eHitShape != BOSS_PATTERN_HIT_SHAPE::NONE))
					{
						m_strStatus = "Boss grabbed-player impact must own its stage transaction";
						return false;
					}

					if (!IsStatefulBossPatternStageAction(action.eKind))
					{
						continue;
					}

					const string stateKey = BuildBossPatternStageActionStateKey(action.eKind, action.strTargetId);

					if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == action.eTrigger)
					{
						validActions = activeStageActions.insert(stateKey).second && validActions;
					}
					else
					{
						validActions = 1u == activeStageActions.erase(stateKey) && validActions;
					}
				}

				const bool hasCounterHit =
					(ranges::find(
						 stage.Branches,
						 BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT,
						 &BOSS_PATTERN_STAGE_BRANCH::eOutcome) != stage.Branches.end());
				const bool hasPartDestroyed =
					(ranges::find(
						 stage.Branches,
						 BOSS_PATTERN_STAGE_OUTCOME::PART_DESTROYED,
						 &BOSS_PATTERN_STAGE_BRANCH::eOutcome) != stage.Branches.end());
				const bool hasStaggerBroken =
					(ranges::find(
						 stage.Branches,
						 BOSS_PATTERN_STAGE_OUTCOME::STAGGER_BROKEN,
						 &BOSS_PATTERN_STAGE_BRANCH::eOutcome) != stage.Branches.end());

				const bool hasCounterableFlag = Has_BossFlag(stage, "boss.flag.counterable");
				const bool hasGroggyFlag = Has_BossFlag(stage, "boss.flag.groggy");

				if (pattern.bAuthoringMasterManaged && hasCounterHit)
				{
					const auto counterBranch = ranges::find(
						stage.Branches,
						BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT,
						&BOSS_PATTERN_STAGE_BRANCH::eOutcome);
					const size_t sourceIndex = static_cast<size_t>(&stage - pattern.Stages.data());
					const BOSS_PATTERN_STAGE_DEFINITION* counterTarget = nullptr;
					bool counterTargetIsForward = false;

					// 판단 12. 카운터에 성공해 다른 액션으로 보내는 분기는 동일 패턴 안에서 그 액션을 찾을 수 있어야 한다. 존재하지 않는 경직 단계로 성공을 확정하지 않는다.
					if (counterBranch != stage.Branches.end() && !counterBranch->strNextActionId.empty())
					{
						const auto localTarget = ranges::find(
							pattern.Stages,
							counterBranch->strNextActionId,
							&BOSS_PATTERN_STAGE_DEFINITION::strActionId);

						if (localTarget != pattern.Stages.end())
						{
							counterTarget = &*localTarget;
							counterTargetIsForward =
								static_cast<size_t>(localTarget - pattern.Stages.begin()) > sourceIndex;
						}
					}
					else if (counterBranch != stage.Branches.end() && !counterBranch->strNextPatternId.empty())
					{
						const auto followupPattern = ranges::find(
							foundPatterns->second,
							counterBranch->strNextPatternId,
							&BOSS_PATTERN_DEFINITION::strPatternId);

						if (followupPattern != foundPatterns->second.end() && !followupPattern->Stages.empty())
						{
							counterTarget = &followupPattern->Stages.front();
							/* pattern 간 순서는 각자의 stage index가 아닌 유한 follow-up graph가 결정한다. */
							counterTargetIsForward = true;
						}
					}

					const auto timeoutBranch = ranges::find(
						stage.Branches,
						BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
						&BOSS_PATTERN_STAGE_BRANCH::eOutcome);
					const auto timeoutTarget = timeoutBranch == stage.Branches.end()
												   ? pattern.Stages.end()
												   : ranges::find(
														 pattern.Stages,
														 timeoutBranch->strNextActionId,
														 &BOSS_PATTERN_STAGE_DEFINITION::strActionId);
					const bool timeoutTargetIsForward =
						timeoutTarget != pattern.Stages.end() &&
						static_cast<size_t>(timeoutTarget - pattern.Stages.begin()) > sourceIndex;
					const bool counterTargetKindIsSupported =
						nullptr != counterTarget && (BOSS_PATTERN_STAGE_KIND::WINDUP == counterTarget->eStageKind ||
													 BOSS_PATTERN_STAGE_KIND::GROGGY == counterTarget->eStageKind ||
													 BOSS_PATTERN_STAGE_KIND::RECOVERY == counterTarget->eStageKind);
					const bool counterTargetIsGroggy =
						nullptr != counterTarget && BOSS_PATTERN_STAGE_KIND::GROGGY == counterTarget->eStageKind;

					const bool counterSourceKindIsSupported =
						BOSS_PATTERN_STAGE_KIND::WINDUP == stage.eStageKind ||
						(BOSS_PATTERN_STAGE_KIND::ACTIVE == stage.eStageKind &&
						 BOSS_PATTERN_COUNTER_PROXY_KIND::BOSS_FORWARD_ARC == stage.eCounterProxyKind);

					validBranches = validBranches && counterSourceKindIsSupported && counterTargetIsForward &&
									timeoutTargetIsForward && counterTargetKindIsSupported;
					validActions = validActions &&
								   Has_BossFlagValue(
									   stage,
									   BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
									   "boss.flag.counterable",
									   1u) &&
								   Has_BossFlagValue(
									   stage,
									   BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT,
									   "boss.flag.counterable",
									   0u) &&
								   (!counterTargetIsGroggy ||
									(Has_GroggyAction(counterTarget, BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER, 1u) &&
									 Has_GroggyAction(counterTarget, BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT, 0u)));
				}

				// 판단 13. 저작 도구 관리 패턴에서는 카운터 가능 표시와 실제 피격 설정을 함께 검증한다. 그로기 등 단계 성격과 맞지 않는 동작의 조합도 이 경계에서 걸러낸다.
				if (pattern.bAuthoringMasterManaged)
				{
					if (!hasCounterHit && hasCounterableFlag)
					{
						validActions = false;
					}

					if (BOSS_PATTERN_STAGE_KIND::GROGGY == stage.eStageKind)
					{
						validActions =
							validActions &&
							Has_BossFlagValue(
								stage,
								BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
								"boss.flag.groggy",
								1u) &&
							Has_BossFlagValue(stage, BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT, "boss.flag.groggy", 0u);
					}
					else if (hasGroggyFlag)
					{
						validActions = false;
					}
				}

				if ((stage.bHasCounterProxy && !hasCounterHit) ||
					(BOSS_PATTERN_PART_DAMAGE_POLICY::DESTROY_FIRST_ELIGIBLE == stage.ePartDamagePolicy &&
					 !hasPartDestroyed))
				{
					validBranches = false;
				}

				if (hasStaggerBroken)
				{
					validActions = validActions &&
								   Has_StageAction(
									   stage,
									   BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
									   BOSS_PATTERN_STAGE_ACTION_KIND::SET_STAGGER_GAUGE,
									   "boss.gauge.stagger") &&
								   Has_StageAction(
									   stage,
									   BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT,
									   BOSS_PATTERN_STAGE_ACTION_KIND::SET_STAGGER_GAUGE,
									   "boss.gauge.stagger");
				}

				if (!validBranches || !validActions)
				{
					m_strStatus = "Boss pattern stage branch or action contract is invalid: " + pattern.strPatternId +
								  "/" + stage.strStageId;
					return false;
				}
			}

			if (!activeStageActions.empty())
			{
				m_strStatus = "Boss pattern stage action lifetime is not closed";
				return false;
			}
		}

		if (!HasFiniteBossPatternFollowupGraph(foundPatterns->second))
		{
			m_strStatus = "Boss cross-pattern follow-up graph is cyclic or dangling";
			return false;
		}

		const bool expectsAuthoredPhaseAction =
			BOSS_PHASE_POLICY_KIND::AUTHORED_PATTERN_EVENT == boss.PhasePolicy.eKind;
		const size_t expectedGameplayPhaseActionCount = isValtanPrimary ? 2u : (isKoukuSaydonGateOne ? 0u : 1u);

		if ((expectsAuthoredPhaseAction && expectedGameplayPhaseActionCount != gameplayPhaseActionCount) ||
			(!expectsAuthoredPhaseAction && 0u != gameplayPhaseActionCount))
		{
			m_strStatus = "Boss phase policy and gameplay phase actions differ";
			return false;
		}

		if (expectsAuthoredPhaseAction && isValtanPrimary &&
			(!hasExactValtanArenaBreakPhaseAction || !hasExactValtanGhostRespawnPhaseAction))
		{
			m_strStatus = "Valtan authored phase actions are not the exact phase-two/three edges";
			return false;
		}

		if (expectsAuthoredPhaseAction && isValtanPrimary &&
			(1u != valtanHighJumpTypedVolleyCount || !hasExactValtanHighJumpTypedVolley))
		{
			m_strStatus = "Valtan high jump does not own the typed AIRBORNE volley";
			return false;
		}

		if (expectsAuthoredPhaseAction && isValtanPrimary &&
			(1u != valtanGhostPortalTypedVolleyCount || !hasExactValtanGhostPortalTypedVolley))
		{
			m_strStatus = "Valtan ghost portal does not own the exact simultaneous triangle volley";
			return false;
		}
	}

	return true;
}

// combat object의 event·visual·owner hit chain·damage 참조를 검사하고 실제 spawn 정의 수와 맞춘다. 전달받은 spawn set은 읽기만 한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapCombatObjects(const unordered_set<string>& spawnedBossCombatObjectIds)
{
	unordered_set<string> bossCombatObjectVisualIds;

	for (const auto& [combatObjectArchetypeId, combatObject] : m_BossCombatObjects)
	{
		(void)combatObjectArchetypeId;

		// 판단 1. 전투 오브젝트의 타격과 표현 펄스를 합한 수가 게시된 이벤트 수와 맞아야 한다. 누락된 타격을 단순 연출 누락으로 넘기지 않는다.
		if (combatObject.Hits.size() + combatObject.PresentationPulses.size() != combatObject.iExpectedEventCount ||
			(combatObject.fCoverRadiusM > 0.f &&
			 (BOSS_COMBAT_OBJECT_KIND::FIXED_AREA != combatObject.eKind || combatObject.Hits.empty() ||
			  any_of(combatObject.Hits.begin(), combatObject.Hits.end(), Uses_NonTimedHit))) ||
			!bossCombatObjectVisualIds.insert(combatObject.strClientVisualId).second)
		{
			m_strStatus = "Boss combat object event count or visual ID is invalid";
			return false;
		}

		// 판단 2. 전투 객체의 소유자 피격 연쇄는 소유 패턴의 부채꼴 공격과 시간을 가진 객체 명중으로 이어져야 한다. 단순히 같은 문자열의 액션이 있다는 이유만으로 승인하지 않는다.
		if (!combatObject.OwnerHitChain.strTriggerActionId.empty())
		{
			const auto* patterns = Find_BossPatterns(combatObject.strEncounterId);
			const BOSS_PATTERN_STAGE_DEFINITION* triggerStage = nullptr;

			// 판단 2-1. 인카운터의 패턴 목록이 있을 때 소유 패턴 안의 발동 단계만 찾는다. 다른 보스가 쓰는 같은 액션 ID를 이 객체의 발동 근거로 쓰지 않는다.
			if (patterns != nullptr)
			{
				for (const auto& pattern : *patterns)
				{
					if (pattern.strPatternId == combatObject.strOwnerPatternId)
					{
						for (const auto& stage : pattern.Stages)
						{
							if (stage.strActionId == combatObject.OwnerHitChain.strTriggerActionId)
							{
								triggerStage = &stage;
							}
						}
					}
				}
			}

			if (combatObject.eKind != BOSS_COMBAT_OBJECT_KIND::FIXED_AREA || combatObject.fCoverRadiusM <= 0.f ||
				combatObject.Hits.size() != 1u || combatObject.Hits[0].iRepeatCount != 1u ||
				combatObject.Hits[0].eTrigger != BOSS_COMBAT_OBJECT_HIT_TRIGGER::TIMED ||
				!combatObject.PresentationPulses.empty() || triggerStage == nullptr ||
				triggerStage->eHitShape != BOSS_PATTERN_HIT_SHAPE::CONE || triggerStage->iHitCount == 0u ||
				static_cast<uint64_t>(combatObject.OwnerHitChain.iDelayMs) + combatObject.Hits[0].iAtMs >=
					combatObject.iLifeMs ||
				combatObject.OwnerHitChain.strArmedPresentationEventId == combatObject.Hits[0].strHitId)
			{
				m_strStatus = "Boss combat object owner hit chain requires one timed hit and an owner cone action";
				return false;
			}
		}

		for (const BOSS_COMBAT_OBJECT_HIT& hit : combatObject.Hits)
		{
			if (0u == Find_DamageRatePercent(hit.strDamageProfileId))
			{
				m_strStatus = "Boss combat object references missing damage profile";
				return false;
			}
		}
	}

	if (spawnedBossCombatObjectIds.size() != m_BossCombatObjects.size())
	{
		m_strStatus = "Boss combat object definitions and spawn actions differ";
		return false;
	}

	return true;
}

// Parent·completion chain·접촉 window의 owner와 시각·결과 관계를 검증한다. 패턴 수와 policy 행의 완전성도 같은 마지막 순서로 확인한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapPatternLogic(const BOOTSTRAP_ROW_CONTEXT& rowContext)
{
	const auto& patternPolicyOwners = rowContext.patternPolicyOwners;
	size_t patternCount = 0u;

	for (const auto& [encounterId, patterns] : m_BossPatterns)
	{
		(void)encounterId;
		patternCount += patterns.size();

		// 판단 1. 각 패턴 안의 실제 기믹 트리거를 따라가며 유형별로 필요한 정의가 있는지 검사한다. 다른 패턴의 같은 이름이 검증을 대신하지 못한다.
		for (const auto& pattern : patterns)
		{
			for (const auto& trigger : pattern.MechanicTriggers)
			{
				if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_BOARD &&
					!trigger.BingoHammerHalfExtentsM)
				{
					m_strStatus = "Bingo board is missing its published WORLD head geometry";
					return false;
				}

				if (trigger.bBingoControlOnly &&
					(pattern.strGateId != "BINGO" || pattern.MechanicTriggers.size() != 1u ||
					 !pattern.LogicWindows.empty() || !pattern.WorldSequences.empty() ||
					 !pattern.SceneProfiles.empty() || !pattern.ParentChildren.empty() || pattern.BossMotion ||
					 pattern.bResetBossToSpawn || pattern.ResetBossYawDegrees ||
					 pattern.Motion.eKind != BOSS_PATTERN_MOTION_KIND::NONE || pattern.fVerticalOffsetM != 0.f ||
					 any_of(pattern.Stages.begin(), pattern.Stages.end(), Has_GameplayStageBody)))
				{
					m_strStatus = "Bingo control-only marker cannot own another active lane";
					return false;
				}
			}
		}

		for (const auto& parent : patterns)
		{
			// 판단 2. 자식 목록이 있는 부모는 자식 참조, 관문, 반복 시작점을 함께 검사한다. 자기 자신이나 다른 관문으로 이어지면 이 부모의 실행 순서를 만들 수 없다.
			if (!parent.ParentChildren.empty())
			{
				const bool repeating = !parent.strParentLoopStartOccurrenceId.empty();

				if (repeating &&
					(parent.strGateId != "BINGO" ||
					 parent.strTargetBossPlacementId != "boss.koukusaydon.bingo.saydon" || parent.BossMotion ||
					 parent.bResetBossToSpawn || !parent.LogicWindows.empty() || !parent.WorldSequences.empty() ||
					 !parent.SceneProfiles.empty() || parent.MechanicTriggers.size() != 1u ||
					 parent.MechanicTriggers.front().eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_BOARD ||
					 parent.MechanicTriggers.front().iStartMs != 0u ||
					 parent.MechanicTriggers.front().iDurationMs != parent.iTimelineDurationMs))
				{
					return Reject_ParentPattern(parent, "Retained owner must contain only one continuous Bingo board");
				}

				bool loop = !repeating;
				uint64_t end = 0u;

				if (!repeating)
				{
					end = CKoukuSaydonBrain::Parent_SequenceIntroMs(parent);
				}

				for (const auto& entry : parent.ParentChildren)
				{
					loop = loop || entry.strOccurrenceId == parent.strParentLoopStartOccurrenceId;

					const auto child =
						ranges::find(patterns, entry.strPatternId, &BOSS_PATTERN_DEFINITION::strPatternId);

					if (child == patterns.end() || child->Stages.empty() || !child->ParentChildren.empty() ||
						child->strPatternId == parent.strPatternId || child->strGateId != parent.strGateId ||
						child->strTargetBossPlacementId != parent.strTargetBossPlacementId ||
						child->TestBossArchetypeIds != parent.TestBossArchetypeIds)
					{
						return Reject_ParentPattern(
							parent,
							"Child must be a complete independent Pattern on the same boss");
					}

					uint32_t stageMs = 0u;

					for (const auto& stage : child->Stages)
					{
						stageMs += stage.iDurationMs;
					}

					if (entry.iDurationMs != (max)(stageMs, child->iTimelineDurationMs) || entry.iStartMs < end)
					{
						return Reject_ParentPattern(parent, "Child window must preserve its complete source duration");
					}

					for (const auto& window : child->LogicWindows)
					{
						if (window.eKind == BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT)
						{
							return Reject_ParentPattern(parent, "Nested completion chains are unsupported");
						}

						for (const auto* outcomes : {&window.OnSuccess, &window.OnFail, &window.OnTimeout})
						{
							for (const auto& outcome : *outcomes)
							{
								if ((repeating && outcome.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FOLLOWUP_PATTERN) ||
									outcome.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER)
								{
									return Reject_ParentPattern(parent, "Child cannot insert another chain");
								}
							}
						}
					}

					end = uint64_t(entry.iStartMs) + entry.iDurationMs;
				}

				if (!loop || end != parent.iTimelineDurationMs)
				{
					return Reject_ParentPattern(parent, "Missing loop start or invalid Parent duration");
				}
			}
		}

		for (const auto& pattern : patterns)
		{
			for (const auto& window : pattern.LogicWindows)
			{
				if (!window.strOwnerWorldOccurrenceId.empty() &&
					Count_WorldCombatBodies(pattern.WorldSequences, window) != 1)
				{
					return Reject_LogicWindow(
						pattern,
						window,
						"Contact owner must resolve one damageable WORLD occurrence");
				}

				const auto chainCount = ranges::count(
					pattern.LogicWindows,
					BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT,
					&BOSS_PATTERN_LOGIC_WINDOW::eKind);

				if (chainCount > 1)
				{
					return Reject_LogicWindow(pattern, window, "One pattern may own only one completion chain");
				}

				// 판단 3. 패턴 완료 수 창은 유효하고 서로 다른 후보 목록을 전제한다. 현재 패턴 자신을 세거나 실제로 완료할 수 없는 개수를 요구하는 구성을 막는다.
				if (window.eKind == BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT)
				{
					if (window.PatternIds.empty() || window.PatternIds.size() > 16u || window.iCompletionCount < 1u ||
						window.iCompletionCount > window.PatternIds.size() || !window.CardRegions.empty() ||
						window.OnSuccess.size() > 1u ||
						(!window.OnSuccess.empty() &&
						 window.OnSuccess.front().eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::FOLLOWUP_PATTERN) ||
						!window.OnFail.empty() || !window.OnTimeout.empty())
					{
						return Reject_LogicWindow(
							pattern,
							window,
							"Completion chain requires a bounded pool, count and at most one Success followup");
					}

					unordered_set<string> candidateIds;

					for (const auto& id : window.PatternIds)
					{
						const auto child = ranges::find(patterns, id, &BOSS_PATTERN_DEFINITION::strPatternId);

						if (id == pattern.strPatternId || !candidateIds.insert(id).second || child == patterns.end() ||
							child->Stages.empty() || child->strGateId != pattern.strGateId ||
							child->TestBossArchetypeIds != pattern.TestBossArchetypeIds ||
							child->strTargetBossPlacementId != pattern.strTargetBossPlacementId)
						{
							return Reject_LogicWindow(
								pattern,
								window,
								"Completion candidates must be distinct playable patterns for the same Gate and boss");
						}

						for (const auto& childWindow : child->LogicWindows)
						{
							if (childWindow.eKind == BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT)
							{
								return Reject_LogicWindow(
									pattern,
									window,
									"Completion candidates cannot contain another chain");
							}

							for (const auto* outcomes :
								 {&childWindow.OnSuccess, &childWindow.OnFail, &childWindow.OnTimeout})
							{
								for (const auto& outcome : *outcomes)
								{
									if (outcome.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FOLLOWUP_PATTERN ||
										outcome.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER)
									{
										return Reject_LogicWindow(
											pattern,
											window,
											"Completion candidates cannot insert another pattern or Mario entry");
									}
								}
							}
						}
					}
				}
				else if (!window.PatternIds.empty() || window.iCompletionCount)
				{
					return Reject_LogicWindow(pattern, window, "Only a completion chain owns candidates");
				}

				for (const auto* outcomes : {&window.OnSuccess, &window.OnFail, &window.OnTimeout})
				{
					for (const auto& outcome : *outcomes)
					// 이 window는 chain root와 일반 Gate 3 pattern 모두가 사용하므로 chain은 선택적이다.
					{
						if (outcome.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER &&
							(pattern.strGateId != "GATE3" || window.eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA ||
							 outcomes != &window.OnSuccess || outcomes->size() != 1u || window.CardRegions.empty() ||
							 outcome.iMarioEntryStage > 4u))
						{
							return Reject_LogicWindow(
								pattern,
								window,
								"Mario entry is the sole ENTER_AREA Success with regions on a Gate 3 pattern");
						}
					}
				}

				for (const auto* results : {&window.OnSuccess, &window.OnFail, &window.OnTimeout})
				{
					for (const auto& result : *results)
					{
						if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_WORLD_OBJECT_MOTION &&
							ranges::count(
								pattern.WorldSequences,
								result.strTargetWorldInstanceId,
								&BOSS_PATTERN_WORLD_SEQUENCE::strInstanceId) > 1)
						{
							return Reject_LogicWindow(
								pattern,
								window,
								"Legacy World motion target is ambiguous; use occurrence-bound contact motion");
						}
					}
				}

				const auto captureCount = ranges::count(
					window.OnSuccess,
					BOSS_PATTERN_LOGIC_RESULT_KIND::CAPTURE_PLAYER,
					&BOSS_PATTERN_LOGIC_RESULT::eKind);

				if (captureCount > 1 || (captureCount == 1 && window.OnSuccess.size() != 1u) ||
					(captureCount == 1) != !window.strHoldLogicOccurrenceId.empty())
				{
					return Reject_LogicWindow(
						pattern,
						window,
						"One capture Success requires one explicit Hold reference");
				}

				if (!window.strHoldLogicOccurrenceId.empty() && window.eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA)
				{
					return Reject_LogicWindow(pattern, window, "Only ENTER_AREA owns a Hold reference");
				}

				if (window.eKind == BOSS_PATTERN_LOGIC_KIND::ATTACHMENT_HOLD &&
					(!window.CardRegions.empty() || !window.OnSuccess.empty() || !window.OnFail.empty() ||
					 !window.OnTimeout.empty() || window.bInsideIsFail || window.bEndsPatternOnSuccess ||
					 window.fBossChargeDistanceM != 0.f))
				{
					return Reject_LogicWindow(pattern, window, "Attachment Hold owns only its lifetime");
				}

				if (window.eKind == BOSS_PATTERN_LOGIC_KIND::EXTERNAL_SIGNAL)
				{
					if (window.bInsideIsFail || !window.OnFail.empty() || !window.CardRegions.empty())
					{
						return Reject_LogicWindow(
							pattern,
							window,
							"External signal accepts Success/Timeout and no Collider regions or inside Fail");
					}

					continue;
				}

				for (const auto& region : window.CardRegions)
				{
					const auto& track = region.WorldTrack;

					if (!track.bEnabled)
					{
						continue;
					}

					if (track.Keys.empty())
					{
						return Reject_LogicWindow(pattern, window, "Contact WORLD track has no keys");
					}

					if (region.eAnchor != BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT)
					{
						continue;
					}

					if (track.iStartMs != window.iStartMs || track.iDurationMs != window.iDurationMs ||
						track.iStartDelayMs || track.fPlaybackSpeed != 1.f || track.bSmoothStep ||
						track.fBaselineX != 0.f || track.fBaselineY != 0.f || track.fBaselineZ != 0.f ||
						track.fBaselineYawDegrees != 0.f || track.fBaselineScaleX != 1.f ||
						track.fBaselineScaleY != 1.f || track.fBaselineScaleZ != 1.f ||
						track.Keys.front().iTimeMs != 0u || track.Keys.back().iTimeMs != window.iDurationMs)
					{
						return Reject_LogicWindow(
							pattern,
							window,
							"Contact bone track requires the exact trigger clock, endpoints and identity baseline");
					}

					for (const auto& key : track.Keys)
					{
						if (!key.bVisible || key.fScaleX != 1.f || key.fScaleY != 1.f || key.fScaleZ != 1.f)
						{
							return Reject_LogicWindow(
								pattern,
								window,
								"Contact bone track must preserve visibility and authored scale");
						}
					}
				}

				if (window.eKind != BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT)
				{
					continue;
				}

				if (!window.bHasContactGroup || window.ContactTargets.empty() || window.CardRegions.empty() ||
					window.OnSuccess.empty() || !window.OnFail.empty() || !window.OnTimeout.empty() ||
					window.bEndsPatternOnSuccess || window.bInsideIsFail)
				{
					return Reject_LogicWindow(
						pattern,
						window,
						"Object contact requires targets, regions and Success only");
				}

				const uint64_t endMs = uint64_t(window.iStartMs) + window.iDurationMs;

				for (const auto& target : window.ContactTargets)
				{
					const auto world = ranges::find(
						pattern.WorldSequences,
						target.strWorldOccurrenceId,
						&BOSS_PATTERN_WORLD_SEQUENCE::strOccurrenceId);

					if (world == pattern.WorldSequences.end() || world->strInstanceId != target.strWorldInstanceId ||
						world->iStartMs > window.iStartMs || uint64_t(world->iStartMs) + world->iDurationMs < endMs)
					{
						return Reject_LogicWindow(
							pattern,
							window,
							"Contact target WORLD occurrence identity or lifetime differs");
					}
				}

				size_t motionCount = 0u;

				for (const auto& result : window.OnSuccess)
				{
					// 판단 4. 접촉 결과로 월드 객체를 이동시키는 설정은 대상 수와 동작 매핑 수가 맞아야 한다. 한 대상의 움직임이 빠지거나 중복 정의되면 대응 관계를 확정할 수 없다.
					if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_CONTACT_WORLD_OBJECT_MOTION)
					{
						if (++motionCount > 1u || result.ContactMotions.size() != window.ContactTargets.size())
						{
							return Reject_LogicWindow(
								pattern,
								window,
								"One contact motion result must map every target exactly once");
						}

						for (const auto& mapping : result.ContactMotions)
						{
							if ((ranges::find(
									 window.ContactTargets,
									 mapping.strTargetWorldOccurrenceId,
									 &BOSS_LOGIC_CONTACT_TARGET::strWorldOccurrenceId) == window.ContactTargets.end()))
							{
								return Reject_LogicWindow(
									pattern,
									window,
									"Contact motion references a target outside this strike");
							}
						}
					}
					// 판단 4-1. 다른 논리 창을 완료시키는 결과는 같은 패턴의 대상 발생 ID를 찾아야 한다. 맞는 창이 존재하고 결과가 그 창의 조건에 맞을 때만 연결한다.
					else if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::COMPLETE_LOGIC_WINDOW)
					{
						const auto parent = ranges::find(
							pattern.LogicWindows,
							result.strTargetLogicOccurrenceId,
							&BOSS_PATTERN_LOGIC_WINDOW::strWindowId);

						if (parent == pattern.LogicWindows.end() ||
							parent->eKind != BOSS_PATTERN_LOGIC_KIND::EXTERNAL_SIGNAL ||
							parent->iStartMs > window.iStartMs ||
							uint64_t(parent->iStartMs) + parent->iDurationMs < endMs)
						{
							return Reject_LogicWindow(
								pattern,
								window,
								"Completion signal needs an enclosing External Signal window");
						}

						if (!result.strContactTargetWorldOccurrenceId.empty() &&
							(ranges::find(
								 window.ContactTargets,
								 result.strContactTargetWorldOccurrenceId,
								 &BOSS_LOGIC_CONTACT_TARGET::strWorldOccurrenceId) == window.ContactTargets.end()))
						{
							return Reject_LogicWindow(
								pattern,
								window,
								"Completion signal target is not part of this strike");
						}
					}
					else
					{
						return Reject_LogicWindow(pattern, window, "Object contact has an unsupported result");
					}
				}

				// 판단 5. 여러 창이 같은 접촉 그룹을 쓰면 그룹 안에서 다른 발생의 우선순위와 조건을 대조한다. 각각 따로는 유효해도 함께 판정할 때 모호한 조합을 걸러낸다.
				if (!window.strContactGroupId.empty())
				{
					for (const auto& other : pattern.LogicWindows)
					{
						if (&other == &window || other.eKind != BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT ||
							other.strContactGroupId != window.strContactGroupId ||
							(uint64_t(other.iStartMs) * 30u + 999u) / 1000u !=
								(uint64_t(window.iStartMs) * 30u + 999u) / 1000u)
						{
							continue;
						}

						if (other.iStartMs != window.iStartMs || other.iDurationMs != window.iDurationMs ||
							other.iContactPriority == window.iContactPriority)
						{
							return Reject_LogicWindow(
								pattern,
								window,
								"One contact group strike requires the same window and distinct priorities");
						}
					}
				}
			}
		}
	}

	if (patternPolicyOwners.size() != patternCount)
	{
		m_strStatus = "Boss pattern policies are incomplete";
		return false;
	}

	return true;
}

// timeline의 독립 보스 한 명과 HP·arena 순서·command ID·pattern 참조를 확인한다. 종속 보스 제외 기준은 앞 단계의 같은 set이다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapTimelines(const unordered_set<string>& dependentBossArchetypeIds)
{
	for (const auto& [encounterId, timeline] : m_ValtanTimelines)
	{
		const BOSS_RUNTIME_PROFILE* ownerBoss = nullptr;
		size_t ownerBossCount = 0u;

		// 판단 1. 타임라인마다 해당 조우의 독립 보스를 찾는다. 종속 소환체의 프로필을 전투 타임라인의 주 보스로 선택하지 않는다.
		for (const auto& [archetypeId, boss] : m_Bosses)
		{
			if (boss.strEncounterId != encounterId || dependentBossArchetypeIds.contains(archetypeId))
			{
				continue;
			}

			ownerBoss = &boss;
			++ownerBossCount;
		}

		const auto patterns = m_BossPatterns.find(encounterId);

		if (1u != ownerBossCount || nullptr == ownerBoss || m_BossPatterns.end() == patterns ||
			timeline.strEncounterId != encounterId || timeline.strTimelineId.empty() || timeline.Rows.empty())
		{
			m_strStatus = "Valtan timeline owner contract is invalid";
			return false;
		}

		unordered_set<string> rowIds;
		unordered_set<uint32_t> commandIds;
		VALTAN_TIMELINE_ARENA_STATE previousArenaState = VALTAN_TIMELINE_ARENA_STATE::FRESH;
		uint32_t previousSectionHealthBar = ownerBoss->iMaximumHealthBars;

		for (size_t index = 0u; index < timeline.Rows.size(); ++index)
		{
			const VALTAN_TIMELINE_ROW& row = timeline.Rows[index];
			const uint8_t arenaRank = static_cast<uint8_t>(row.eArenaState);
			const uint8_t previousArenaRank = static_cast<uint8_t>(previousArenaState);

			if (row.iOrdinal != index + 1u || !IsStableId(row.strRowId) || !rowIds.insert(row.strRowId).second ||
				0u == row.iCommandId || row.iCommandId != Calculate_ValtanTimelineCommandId(row.strRowId) ||
				!commandIds.insert(row.iCommandId).second || 0u == row.iSectionHealthBar ||
				row.iSectionHealthBar > ownerBoss->iMaximumHealthBars ||
				row.iSectionHealthBar > previousSectionHealthBar || row.PatternActions.empty() ||
				row.PatternActions.size() > 8u || arenaRank < previousArenaRank || arenaRank > previousArenaRank + 1u ||
				(0u == index && (row.iSectionHealthBar != ownerBoss->iMaximumHealthBars ||
								 VALTAN_TIMELINE_ARENA_STATE::FRESH != row.eArenaState)))
			{
				m_strStatus = "Valtan timeline occurrence contract is invalid";
				return false;
			}

			previousArenaState = row.eArenaState;
			previousSectionHealthBar = row.iSectionHealthBar;

			for (const VALTAN_TIMELINE_PATTERN_ACTION& action : row.PatternActions)
			{
				if (!IsStableId(action.strPatternId) || 0u == action.iRepeat || action.iRepeat > 4u ||
					patterns->second.end() ==
						ranges::find(patterns->second, action.strPatternId, &BOSS_PATTERN_DEFINITION::strPatternId))
				{
					m_strStatus = "Valtan timeline pattern join is invalid";
					return false;
				}
			}
		}
	}

	return true;
}

// 자동 진입점이 NORMAL 패턴을 가리키는지 검증해 test 전용 패턴이 자동 선택되지 않게 한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapIntroPatterns()
{
	/* intro는 rotation 행에 없는 자동 선택 진입점이다. normal만 허용해 AUDITION_ONLY pattern이 전투에 자동 진입하지 않게 한다. */
	for (const auto& [encounterId, introPatternId] : m_IntroPatternIdByEncounter)
	{
		const auto patterns = m_BossPatterns.find(encounterId);

		// 판단 1. 입장 연출이 지정한 패턴은 같은 조우의 일반 패턴으로 존재해야 한다. HP 기믹이나 다른 조우의 패턴을 입장 동작으로 대신하지 않는다.
		if (m_BossPatterns.end() == patterns ||
			patterns->second.end() == Find_NormalPattern(patterns->second, introPatternId))
		{
			m_strStatus = "Encounter intro names no normal pattern";
			return false;
		}
	}

	return true;
}

// sequence의 태그별 모양과 입장 연출·순서별 pattern 참조를 확인한다. 반복 occurrence를 중복 ID로 제거하지 않는다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapSequences()
{
	for (const auto& [sequenceEncounterId, sequence] : m_BossPatternSequences)
	{
		const auto patterns = m_BossPatterns.find(sequenceEncounterId);

		if (m_BossPatterns.end() == patterns || sequence.strEncounterId != sequenceEncounterId ||
			sequence.strSequenceId.empty() ||
			(BOSS_PATTERN_SEQUENCE_MODE::ORDERED_ONCE_THEN_IDLE != sequence.eMode &&
			 BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS != sequence.eMode) ||
			sequence.PatternIds.size() != sequence.iExpectedStepCount ||
			sequence.TransitionPursuitMs.size() + 1u != sequence.PatternIds.size() ||
			sequence.TransitionPursuitTicks.size() != sequence.TransitionPursuitMs.size())
		{
			m_strStatus = "Boss pattern sequence tagged shape is incomplete";
			return false;
		}

		// 판단 1. 입장 연출은 공격 대상을 필요로 하는 일반 전투 항목과 별개다. 지정된 패턴이 실제로 존재하고 대상 없는 무적 연출로 재생할 수 있는지 확인한다.
		if (!sequence.strEntranceCinematicPatternId.empty())
		{
			const auto cinematic = ranges::find(
				patterns->second,
				sequence.strEntranceCinematicPatternId,
				&BOSS_PATTERN_DEFINITION::strPatternId);

			if (patterns->second.end() == cinematic ||
				sequence.strEntranceCinematicPatternId == Find_IntroPatternId(sequenceEncounterId) ||
				BOSS_PATTERN_SELECTION::NORMAL != cinematic->eSelection ||
				BOSS_PATTERN_TARGET_POLICY::NONE != cinematic->eTargetPolicy ||
				BOSS_PATTERN_AIM_POLICY::NONE != cinematic->eAimPolicy || !cinematic->bInvulnerableWhileRunning)
			{
				m_strStatus = "Boss entrance cinematic must be a separate invulnerable targetless normal pattern";
				return false;
			}
		}

		// 판단 2. 순번이 occurrence를 구분하므로 같은 저작 pattern도 다시 실행할 수 있다.
		for (const string& patternId : sequence.PatternIds)
		{
			const auto pattern = ranges::find(patterns->second, patternId, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (patterns->second.end() == pattern)
			{
				m_strStatus = "Boss pattern sequence contains an unknown step";
				return false;
			}
		}
	}

	return true;
}

// rotation 종류별 후보·개수·HP 구간과 같은 lookup 영역의 겹침을 검증한다. 기존 ordered 행의 중복 step 허용을 유지한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapRotations()
{
	for (const auto& [rotationEncounterId, rotations] : m_BossPatternRotations)
	{
		(void)rotationEncounterId;

		// 판단 1. 같은 조우에 등록된 모든 회전을 확인한다. 앞 회전 하나만 유효해도 뒤에서 실행할 HP 구간의 잘못된 후보가 가려질 수 있다.
		for (size_t rotationIndex = 0u; rotationIndex < rotations.size(); ++rotationIndex)
		{
			const BOSS_PATTERN_ROTATION_DEFINITION& rotation = rotations[rotationIndex];

			// 판단 1-1. 가중 후보 모드에는 순서형 항목이 섞일 수 없다. 선언한 후보 수와 몸체가 일치해야 하며 같은 패턴을 두 번 넣어 선택 확률이 달라지지 않게 한다.
			if (BOSS_PATTERN_ROTATION_SELECTION_MODE::WEIGHTED_POOL == rotation.eSelectionMode)
			{
				if (!rotation.Window.Is_Defined() || !rotation.PatternIds.empty() ||
					rotation.Candidates.size() != rotation.iExpectedStepCount ||
					rotation.Window.iExpectedCandidateCount != rotation.iExpectedStepCount ||
					rotation.Window.iFromHealthBar != rotation.iFromHealthBar ||
					rotation.Window.iToHealthBar != rotation.iToHealthBar)
				{
					m_strStatus = "Boss managed weighted rotation tagged shape is incomplete";
					return false;
				}

				unordered_set<string> uniquePoolIds;
				bool hasEnabledCandidate = false;

				for (const BOSS_PATTERN_ROTATION_CANDIDATE& candidate : rotation.Candidates)
				{
					if (!uniquePoolIds.insert(candidate.strPatternId).second)
					{
						m_strStatus = "Boss weighted pattern pool contains a duplicate";
						return false;
					}

					hasEnabledCandidate = hasEnabledCandidate || candidate.bEnabled;
				}

				if (!hasEnabledCandidate)
				{
					m_strStatus = "Boss managed weighted rotation has no enabled candidate";
					return false;
				}
			}
			// 판단 1-1-1. 순서형 반복은 가중 후보 목록을 사용하지 않는다. 실행 창과 실제 단계 수·순서 목록이 같은 형식을 가리켜야 다음 순번을 정할 수 있다.
			else if (BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_LOOP == rotation.eSelectionMode)
			{
				if (!rotation.Window.Is_Defined() || !rotation.Candidates.empty() ||
					rotation.PatternIds.size() != rotation.iExpectedStepCount ||
					rotation.Window.iExpectedCandidateCount != rotation.iExpectedStepCount ||
					rotation.Window.iFromHealthBar != rotation.iFromHealthBar ||
					rotation.Window.iToHealthBar != rotation.iToHealthBar)
				{
					m_strStatus = "Boss ordered loop rotation tagged shape is incomplete";
					return false;
				}
			}
			else if (
				rotation.Window.Is_Defined() || !rotation.Candidates.empty() ||
				rotation.PatternIds.size() != rotation.iExpectedStepCount)
			{
				/* 이전 ORDERED 형식은 중복 step을 유지하며 tag 형식·정확한 순번 개수만 제한한다. */
				m_strStatus = "Boss legacy ordered rotation tagged shape is incomplete";
				return false;
			}

			for (size_t priorIndex = 0u; priorIndex < rotationIndex; ++priorIndex)
			{
				const BOSS_PATTERN_ROTATION_DEFINITION& prior = rotations[priorIndex];
				const bool rangesOverlap =
					rotation.iFromHealthBar > prior.iToHealthBar && prior.iFromHealthBar > rotation.iToHealthBar;

				if (!rangesOverlap)
				{
					continue;
				}

				const bool bothManaged = rotation.Window.Is_Defined() && prior.Window.Is_Defined();

				if (!bothManaged || rotation.Window.iGameplayPhase == prior.Window.iGameplayPhase)
				{
					m_strStatus = "Boss pattern rotation spans overlap in one lookup domain";
					return false;
				}
			}
		}
	}

	return true;
}

// bundle member의 관문·배치 참조 뒤 발탄 phase 전환과 인접 rotation 경계를 대조한다. 기존 조회·첫 실패 순서를 유지한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapBundlesAndPhaseTopology()
{
	/* 직접 bootstrap을 승인할 때 Valtan의 phase 경계와 인접 rotation 구간이 함께 일관적인지 확인한다. */
	const auto valtanRotations = m_BossPatternRotations.find("ENCOUNTER_VALTAN");

	for (const auto& [bundleId, bundle] : m_BossPatternBundles)
	{
		const auto* patterns = Find_BossPatterns(bundle.strEncounterId);

		// 판단 1. 쿠크 번들이 가리키는 조우에 실제 패턴이 있고 번들 멤버도 존재해야 한다. 비어 있는 묶음을 재생 가능한 패턴으로 만들지 않는다.
		if (!patterns || bundle.Members.empty())
		{
			m_strStatus = "KoukuSaydon bundle has no admitted members";
			return false;
		}

		for (const auto& member : bundle.Members)
		{
			const auto pattern = ranges::find(*patterns, member.strPatternId, &BOSS_PATTERN_DEFINITION::strPatternId);

			if (pattern == patterns->end() || pattern->strGateId != bundle.strGateId ||
				pattern->strTargetBossPlacementId != member.strTargetBossPlacementId)
			{
				m_strStatus = "KoukuSaydon bundle member Gate/placement differs from its pattern";
				return false;
			}
		}
	}

	const auto valtanSequence = m_BossPatternSequences.find("ENCOUNTER_VALTAN");
	const auto valtanPatterns = m_BossPatterns.find("ENCOUNTER_VALTAN");
	const auto valtanBoss = m_Bosses.find("BOSS_VALTAN");
	const bool expectsAuthoredValtanTopology =
		m_Bosses.end() != valtanBoss && "ENCOUNTER_VALTAN" == valtanBoss->second.strEncounterId &&
		BOSS_PHASE_POLICY_KIND::AUTHORED_PATTERN_EVENT == valtanBoss->second.PhasePolicy.eKind;

	if (expectsAuthoredValtanTopology &&
		(m_BossPatternRotations.end() == valtanRotations || m_BossPatternSequences.end() == valtanSequence ||
		 m_BossPatterns.end() == valtanPatterns))
	{
		/* 전용 sequence가 없으면 거부한다. 이전 자동 selector로 돌아가 비활성 pattern을 다시 실행하지 않는다. */
		m_strStatus = "Valtan authored phase topology has no exclusive pattern sequence";
		return false;
	}

	// 판단 2. 발탄 회전과 패턴 정의가 모두 있을 때 1·2단계 사이 체력 경계를 대조한다. 전환 기믹과 반복 구간이 서로 다른 HP에서 바뀌는 게시물을 승인하지 않는다.
	if (m_BossPatternRotations.end() != valtanRotations && m_BossPatterns.end() != valtanPatterns)
	{
		uint32_t finalPhaseOneBoundary = (numeric_limits<uint32_t>::max)();
		uint32_t firstLegacyFromBar = 0u;

		for (const BOSS_PATTERN_ROTATION_DEFINITION& rotation : valtanRotations->second)
		{
			if (rotation.Window.Is_Defined() && 1u == rotation.Window.iGameplayPhase)
			{
				finalPhaseOneBoundary = (min)(finalPhaseOneBoundary, rotation.Window.iToHealthBar);
			}
			else if (
				BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_LOOP == rotation.eSelectionMode &&
				2u == rotation.Window.iGameplayPhase)
			{
				firstLegacyFromBar = (max)(firstLegacyFromBar, rotation.iFromHealthBar - 1u);
			}
			else if (BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_INTRO_THEN_WEIGHTED == rotation.eSelectionMode)
			{
				firstLegacyFromBar = (max)(firstLegacyFromBar, rotation.iFromHealthBar);
			}
		}

		uint32_t phaseTransitionBar = 0u;
		uint32_t phaseTransitionCount = 0u;

		for (const BOSS_PATTERN_DEFINITION& pattern : valtanPatterns->second)
		{
			if (BOSS_PATTERN_SELECTION::HEALTH_BAR != pattern.eSelection)
			{
				continue;
			}

			for (const BOSS_PATTERN_STAGE_DEFINITION& stage : pattern.Stages)
			{
				for (const BOSS_PATTERN_STAGE_ACTION& action : stage.Actions)
				{
					if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_GAMEPLAY_PHASE != action.eKind || 2u != action.iValue)
					{
						continue;
					}

					phaseTransitionBar = pattern.iTriggerHealthBar;
					++phaseTransitionCount;
				}
			}
		}

		if (1u != phaseTransitionCount || (numeric_limits<uint32_t>::max)() == finalPhaseOneBoundary ||
			0u == firstLegacyFromBar || phaseTransitionBar != finalPhaseOneBoundary ||
			phaseTransitionBar != firstLegacyFromBar + 1u)
		{
			m_strStatus = "Valtan phase-transition mechanic and rotation topology diverge";
			return false;
		}
	}

	return true;
}

// 검증한 같은 byte를 domain별 행과 revision으로 분리해 호출자 지역 출력에 준비한다. 멤버 commit은 raid 검증이 끝난 뒤 호출자만 수행한다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Prepare_BootstrapDomainRevision(
	const string& bootstrapBytes,
	string& line,
	string& koukuBootstrapRows,
	string& nonKoukuBootstrapRows,
	LostArk::Shared::GameplayDataRevision& nonKoukuRevision)
{
	/* 디스크를 다시 읽지 않고 이미 parse한 byte를 hash한다. target·bundle 행은 검증된 owner를 통해 scope를 구한다. */
	string nonKoukuRows = "LOSTARK_NON_KOUKU_GAMEPLAY\t" + to_string(GAMEPLAY_BOOTSTRAP_VERSION) + "\n";
	istringstream domainInput{bootstrapBytes};

	getline(domainInput, line);

	const auto* koukuPatterns = Find_BossPatterns("ENCOUNTER_KOUKUSAYDON_G1");

	while (getline(domainInput, line))
	{
		StripCarriageReturn(line);

		const auto fields = SplitTabs(line);
		bool koukuOwned = false;

		// 판단 1. 리비전은 어느 도메인의 행인지에 따라 분리해 계산한다. 행 종류와 조우 ID 둘을 확인해 쿠크 제품 변경을 다른 도메인과 구별한다.
		if (fields.size() >= 2u)
		{
			const auto kind = fields[0];
			koukuOwned = fields[1] == "ENCOUNTER_KOUKUSAYDON_G1" &&
						 (kind.starts_with("PATTERN") || kind == "KOUKUMADNESS" ||
						  kind == "KOUKUSAYDONPRODUCTREVISION" || kind == "ENCOUNTERINTRO");

			if (kind == "RAIDGATE" || kind == "RAIDFLOWSTEP" || kind == "RAIDFLOWGROUP" || kind == "RAIDARRIVAL" ||
				kind == "RAIDBINGOSPECIAL")
			{
				koukuOwned = true;
			}

			if (kind == "PATTERNTARGET" && nullptr != koukuPatterns)
			{
				koukuOwned =
					(Find_BootstrapField(*koukuPatterns, fields, 1u, &BOSS_PATTERN_DEFINITION::strPatternId) !=
					 koukuPatterns->end());
			}

			if (kind == "PATTERNBUNDLE" || kind == "PATTERNBUNDLEMEMBER")
			{
				const auto* bundle = Find_BossPatternBundle(string(fields[1]));
				koukuOwned = nullptr != bundle && bundle->strEncounterId == "ENCOUNTER_KOUKUSAYDON_G1";
			}
		}

		auto& domainRows = koukuOwned ? koukuBootstrapRows : nonKoukuBootstrapRows;
		domainRows.append(line);
		domainRows.push_back('\n');

		if (!koukuOwned)
		{
			nonKoukuRows.append(line);
			nonKoukuRows.push_back('\n');
		}
	}

	if (!Calculate_GameplayDataRevision(nonKoukuRows, nonKoukuRevision))
	{
		m_strStatus = "Gameplay non-Kouku domain revision could not be calculated";
		return false;
	}

	return true;
}

// raid entry·Bingo special Parent·bundle·pattern scope를 마지막으로 검증한다. 실패하면 준비된 domain 출력과 후보 map을 commit하지 않는다.
// 호출 · CGameplayCatalog::Load_BootstrapBytes
bool CGameplayCatalog::Validate_BootstrapRaidGates()
{
	for (const auto& [gateId, gate] : m_KoukuRaidGates)
	{
		// 판단 1. 관문의 흐름은 게시한 수만큼 실제 항목이 있고 쿠크 조우에 속해야 한다. 잘리거나 다른 조우에서 온 흐름을 활성화하지 않는다.
		if (gate.Entries.size() != gate.iExpectedEntryCount || gate.strEncounterId != "ENCOUNTER_KOUKUSAYDON_G1")
		{
			m_strStatus = "Kouku raid flow is incomplete or outside its encounter";
			return false;
		}

		// 판단 2. 빙고 관문에서는 특수 부모의 인카운터와 지속시간이 맞아야 한다. 일반 흐름 밖에서 한정된 시간만 실행할 수 있도록 부모를 따로 검증한다.
		if (gateId == "BINGO")
		{
			const auto* patterns = Find_BossPatterns(gate.strEncounterId);
			const auto special =
				patterns
					? ranges::find(*patterns, gate.strBingoSpecialPatternId, &BOSS_PATTERN_DEFINITION::strPatternId)
					: vector<BOSS_PATTERN_DEFINITION>::const_iterator{};

			if (!patterns || special == patterns->end() || special->strGateId != gateId ||
				special->strTargetBossPlacementId != gate.strPrimaryBossPlacementId || !special->bFixedTimelineClock ||
				special->Stages.empty() || !special->strParentLoopStartOccurrenceId.empty())
			{
				m_strStatus = "Bingo flow needs its exact finite special Parent in the same boss scope";
				return false;
			}

			uint64_t specialDurationMs = 0u;

			for (const auto& stage : special->Stages)
			{
				specialDurationMs += stage.iDurationMs;
			}

			specialDurationMs = (max)(specialDurationMs, uint64_t(special->iTimelineDurationMs));

			if (!specialDurationMs || specialDurationMs > 600000u)
			{
				m_strStatus = "Bingo special Parent duration must be finite and bounded";
				return false;
			}

			unsigned detonations = static_cast<unsigned>(ranges::count(
				special->MechanicTriggers,
				BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_DETONATION,
				&BOSS_PATTERN_MECHANIC_TRIGGER::eKind));

			for (const auto& child : special->ParentChildren)
			{
				const auto found = ranges::find(*patterns, child.strPatternId, &BOSS_PATTERN_DEFINITION::strPatternId);

				if (found == patterns->end() || found->strGateId != gateId ||
					found->strTargetBossPlacementId != gate.strPrimaryBossPlacementId)
				{
					m_strStatus = "Bingo special Parent child scope is invalid";
					return false;
				}

				detonations += static_cast<unsigned>(ranges::count(
					found->MechanicTriggers,
					BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_DETONATION,
					&BOSS_PATTERN_MECHANIC_TRIGGER::eKind));
			}

			if (detonations != 1u)
			{
				m_strStatus = "Bingo special Parent must own exactly one detonation";
				return false;
			}
		}

		if (!gate.strLoopStartEntryId.empty() &&
			(ranges::find(gate.Entries, gate.strLoopStartEntryId, &KOUKU_RAID_FLOW_ENTRY::strEntryId) ==
			 gate.Entries.end()))
		{
			m_strStatus = "Kouku raid loop start is not an entry of its flow";
			return false;
		}

		for (const auto& entry : gate.Entries)
		{
			if (gateId == "BINGO" && !entry.bBundle && entry.strTargetId == gate.strBingoSpecialPatternId)
			{
				m_strStatus = "Bingo special Parent cannot also be a normal flow entry";
				return false;
			}

			// 판단 3. 묶음형 항목은 묶음의 인카운터·관문을 먼저 확인한다. 빙고 특수 부모까지 일반 묶음에 다시 넣어 같은 패턴을 두 경로에서 실행하지 못하게 한다.
			if (entry.bBundle)
			{
				const auto* bundle = Find_BossPatternBundle(entry.strTargetId);

				if (!bundle || bundle->strEncounterId != gate.strEncounterId || bundle->strGateId != gateId)
				{
					m_strStatus = "Kouku raid flow bundle scope mismatch";
					return false;
				}

				if (gateId == "BINGO" && (ranges::find(
											  bundle->Members,
											  gate.strBingoSpecialPatternId,
											  &BOSS_PATTERN_BUNDLE_MEMBER::strPatternId) != bundle->Members.end()))
				{
					m_strStatus = "Bingo special Parent cannot also be a normal flow bundle member";
					return false;
				}
			}
			else
			{
				const auto* patterns = Find_BossPatterns(gate.strEncounterId);

				if (!patterns || Find_GatePattern(*patterns, entry.strTargetId, gateId) == patterns->end())
				{
					m_strStatus = "Kouku raid flow pattern scope mismatch";
					return false;
				}
			}
		}
	}

	return true;
}

// 주요 호출 · CGameplayCatalog::Parse_BootstrapRows, CGameplayCatalog::Parse_BootstrapSkillRootMotionRow
bool CGameplayCatalog::Parse_RootMotionSamples(
	const string_view packed,
	const uint32_t sampleCount,
	const uint32_t limitMs,
	vector<ROOT_MOTION_SAMPLE>& outSamples)
{
	outSamples.clear();
	outSamples.reserve(sampleCount);
	size_t cursor = 0;

	// 판단 1. 쉼표 단위의 표본에서 시각과 이동량을 차례로 복원한다. 마지막 구분자가 없는 끝 표본도 포함해 서버가 이동 구간 끝을 평가할 수 있게 한다.
	while (cursor <= packed.size())
	{
		const size_t comma = packed.find(',', cursor);
		const string_view token{packed.data() + cursor, (string::npos == comma ? packed.size() : comma) - cursor};
		const size_t first = token.find(':');
		const size_t second = string_view::npos == first ? string_view::npos : token.find(':', first + 1);
		const size_t third = string_view::npos == second ? string_view::npos : token.find(':', second + 1);
		ROOT_MOTION_SAMPLE sample{};

		if (string_view::npos == second || !ParseNumber(token.substr(0, first), sample.iTimeMs) ||
			!ParseNumber(token.substr(first + 1, second - first - 1), sample.fForward) ||
			!ParseNumber(
				token.substr(second + 1, third == string_view::npos ? string_view::npos : third - second - 1),
				sample.fLateral) ||
			(third != string_view::npos &&
			 (token.find(':', third + 1) != string_view::npos || !ParseNumber(token.substr(third + 1), sample.fUp))) ||
			!isfinite(sample.fForward) || !isfinite(sample.fLateral) || !isfinite(sample.fUp) ||
			sample.iTimeMs > limitMs || (!outSamples.empty() && sample.iTimeMs <= outSamples.back().iTimeMs))
		{
			m_strStatus = "Root motion sample is invalid";
			return false;
		}

		outSamples.push_back(sample);

		if (string::npos == comma)
		{
			break;
		}

		cursor = comma + 1;
	}

	if (outSamples.size() != sampleCount)
	{
		m_strStatus = "Root motion sample count does not match";
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapSkillHitRow, CGameplayCatalog::Parse_BootstrapSkillStageHitRow
bool CGameplayCatalog::Parse_SkillHits(
	const string_view packed, const uint32_t hitCount, const uint32_t limitMs, vector<PLAYER_SKILL_HIT>& outHits)
{
	outHits.clear();
	outHits.reserve(hitCount);
	uint32_t subHits = 0;
	size_t cursor = 0;

	// 판단 1. 한 행에는 여러 타격 정의가 들어간다. 쉼표로 나눈 각 타격을 개별 판독해 한 스킬의 여러 명중 시점이 한 항목으로 합쳐지지 않게 한다.
	while (cursor <= packed.size())
	{
		const size_t comma = packed.find(',', cursor);
		const string_view token{packed.data() + cursor, (string::npos == comma ? packed.size() : comma) - cursor};
		string_view fields[16];
		size_t fieldCount = 0;
		size_t start = 0;

		while (fieldCount < 16)
		{
			const size_t colon = token.find(':', start);
			fields[fieldCount++] = token.substr(start, string_view::npos == colon ? string_view::npos : colon - start);

			if (string_view::npos == colon)
			{
				break;
			}

			start = colon + 1;
		}

		PLAYER_SKILL_HIT hit{};

		// 판단 1-1. 13~15개 필드 중 선택 결과 종류·지속시간부터 읽은 뒤 기본 시각·반복·도형 치수를 읽는다. 중간 실패 시 뒤 필드는 읽지 않는다.
		//   시작이 창 안에 있고 반복 수가 1~64이며 여러 타격이면 간격이 있어야 한다. 마지막 발동과 지속시간까지 창 안이고 기존 마지막 타격보다 앞서지 않아야 추가한다. 앞서 읽은 타격들은 이 반환만으로 지워지지 않는다.
		if ((13u != fieldCount && 14u != fieldCount && 15u != fieldCount) ||
			(fieldCount >= 14u && (!ParseNumber(fields[13], hit.iResultKind) || hit.iResultKind > 3u)) ||
			(15u == fieldCount && (!ParseNumber(fields[14], hit.iDurationMs) || hit.iDurationMs > 10000u)) ||
			!ParseNumber(fields[0], hit.iTimeMs) || !ParseNumber(fields[1], hit.iRepeatCount) ||
			!ParseNumber(fields[2], hit.iRepeatMs) || !Parse_HitShapeExtent(fields + 3, hit) || hit.iTimeMs > limitMs ||
			0u == hit.iRepeatCount || hit.iRepeatCount > 64u || (hit.iRepeatCount > 1u && 0u == hit.iRepeatMs) ||
			static_cast<uint64_t>(hit.iTimeMs) + static_cast<uint64_t>(hit.iRepeatCount - 1u) * hit.iRepeatMs +
					hit.iDurationMs >
				limitMs ||
			(!outHits.empty() && hit.iTimeMs < outHits.back().iTimeMs))
		{
			m_strStatus = "Skill hit shape is invalid";
			return false;
		}

		subHits += hit.iRepeatCount;
		outHits.push_back(hit);

		if (string::npos == comma)
		{
			break;
		}

		cursor = comma + 1;
	}

	if (outHits.size() != hitCount || subHits > 192u)
	{
		m_strStatus = "Skill hit shape count does not match";
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapSkillCancelRow, CGameplayCatalog::Parse_BootstrapSkillStageCancelRow
bool CGameplayCatalog::Parse_CancelWindows(
	const string_view packed,
	const uint32_t windowCount,
	const uint32_t limitMs,
	vector<PLAYER_CANCEL_WINDOW>& outWindows)
{
	outWindows.clear();
	outWindows.reserve(windowCount);
	size_t cursor = 0;

	// 판단 1. 취소 가능 구간을 쉼표 단위로 나눠 읽는다. 같은 스킬에 여러 구간이 있어도 각 구간의 열고 닫는 경계를 따로 보존한다.
	while (cursor <= packed.size())
	{
		const size_t comma = packed.find(',', cursor);
		const string_view token{packed.data() + cursor, (string::npos == comma ? packed.size() : comma) - cursor};
		const size_t colon = token.find(':');
		PLAYER_CANCEL_WINDOW window{};

		if (string_view::npos == colon || !ParseNumber(token.substr(0, colon), window.iStartMs) ||
			!ParseNumber(token.substr(colon + 1), window.iEndMs) || window.iEndMs <= window.iStartMs ||
			window.iEndMs > limitMs ||
			/* publisher가 겹친 구간을 합치므로 이전 종료 뒤에 시작하지 않는 구간은 거부한다. */
			(!outWindows.empty() && window.iStartMs <= outWindows.back().iEndMs))
		{
			m_strStatus = "Skill cancel window is invalid";
			return false;
		}

		outWindows.push_back(window);

		if (string::npos == comma)
		{
			break;
		}

		cursor = comma + 1;
	}

	if (outWindows.size() != windowCount)
	{
		m_strStatus = "Skill cancel window count does not match";
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_SkillHits, CGameplayCatalog::Parse_SkillProjectile
bool CGameplayCatalog::Parse_HitShapeExtent(const string_view* fields, PLAYER_SKILL_HIT& hit)
{
	return ParseNumber(fields[0], hit.iAreaType) && ParseNumber(fields[1], hit.fRange) &&
		   ParseNumber(fields[2], hit.fAngleDegrees) && ParseNumber(fields[3], hit.fWidth) &&
		   ParseNumber(fields[4], hit.fHeight) && ParseNumber(fields[5], hit.fOffset) &&
		   ParseNumber(fields[6], hit.fInner) && ParseNumber(fields[7], hit.iMaxTargets) &&
		   ParseNumber(fields[8], hit.iPushMs) && ParseNumber(fields[9], hit.fPushRange) && hit.iPushMs <= 10000u &&
		   isfinite(hit.fPushRange) && hit.fPushRange >= -50.f && hit.fPushRange <= 50.f &&
		   (0u != hit.iPushMs || 0.f == hit.fPushRange) && hit.iAreaType >= 1u && hit.iAreaType <= 3u &&
		   isfinite(hit.fRange) && hit.fRange > 0.f && isfinite(hit.fAngleDegrees) && hit.fAngleDegrees >= 0.f &&
		   hit.fAngleDegrees <= 360.f && (3u == hit.iAreaType || 0.f == hit.fAngleDegrees) && isfinite(hit.fWidth) &&
		   hit.fWidth >= 0.f && (2u == hit.iAreaType) == (hit.fWidth > 0.f) && isfinite(hit.fHeight) &&
		   hit.fHeight >= 0.f && isfinite(hit.fOffset) && isfinite(hit.fInner) && hit.fInner >= 0.f &&
		   hit.fInner < hit.fRange && (2u != hit.iAreaType || 0.f == hit.fInner) && hit.iMaxTargets <= 64u;
}

// 호출 · CGameplayCatalog::Parse_BootstrapSkillProjectileRow, CGameplayCatalog::Parse_BootstrapSkillStageProjectileRow
bool CGameplayCatalog::Parse_SkillProjectile(
	const vector<string_view>& fields,
	const size_t firstField,
	const uint32_t limitMs,
	vector<PLAYER_SKILL_PROJECTILE>& outProjectiles)
{
	/* index timeMs kind origin offsetForward offsetRight speed minDistance
	maxDistance lifeMs radius hitCount hits */
	uint32_t index = 0;
	uint32_t origin = 0;
	uint32_t hitCount = 0;
	PLAYER_SKILL_PROJECTILE projectile{};

	// 판단 1. 13개 추가 열에서 번호·발사 시각·원점, 앞·옆 오프셋·속도·거리·수명·반경·타격 수를 순서대로 읽는다.
	//   오프셋은 ±50, 번호는 다음 위치이면서 8 미만, 시각은 스킬 끝 이내이고 앞선 투사체보다 이르지 않아야 한다.
	//   수명 1~600000ms·유한한 속도와 음이 아닌 거리·반경·1~48개 타격을 요구한다. 실패하면 이 투사체는 추가하지 않고 오류를 반환한다.
	if (fields.size() != firstField + 13u || !ParseNumber(fields[firstField], index) ||
		!ParseNumber(fields[firstField + 1u], projectile.iTimeMs) || !ParseNumber(fields[firstField + 3u], origin) ||
		origin > 1u || !ParseNumber(fields[firstField + 4u], projectile.fOffsetForward) ||
		!ParseNumber(fields[firstField + 5u], projectile.fOffsetRight) ||
		!ParseNumber(fields[firstField + 6u], projectile.fSpeed) ||
		!ParseNumber(fields[firstField + 7u], projectile.fMinDistance) ||
		!ParseNumber(fields[firstField + 8u], projectile.fMaxDistance) ||
		!ParseNumber(fields[firstField + 9u], projectile.iLifeMs) ||
		!ParseNumber(fields[firstField + 10u], projectile.fRadius) ||
		!ParseNumber(fields[firstField + 11u], hitCount) || !isfinite(projectile.fOffsetForward) ||
		projectile.fOffsetForward < -50.f || projectile.fOffsetForward > 50.f || !isfinite(projectile.fOffsetRight) ||
		projectile.fOffsetRight < -50.f || projectile.fOffsetRight > 50.f || index != outProjectiles.size() ||
		index >= 8u || projectile.iTimeMs > limitMs ||
		(!outProjectiles.empty() && projectile.iTimeMs < outProjectiles.back().iTimeMs) || 0u == projectile.iLifeMs ||
		projectile.iLifeMs > 600000u || !isfinite(projectile.fSpeed) || projectile.fSpeed < 0.f ||
		projectile.fSpeed > 1000.f || !isfinite(projectile.fMinDistance) || projectile.fMinDistance < 0.f ||
		!isfinite(projectile.fMaxDistance) || projectile.fMaxDistance < 0.f || !isfinite(projectile.fRadius) ||
		projectile.fRadius < 0.f || hitCount < 1u || hitCount > 48u)
	{
		m_strStatus = "Skill projectile row is invalid";
		return false;
	}

	// 판단 2. 게시된 발사 원점 값을 실행 시 사용할 시전자 또는 다른 원점 종류로 대응시킨다. 좌표값 자체와 원점 정책을 혼동하지 않는다.
	projectile.eOrigin = 0u == origin ? PLAYER_PROJECTILE_ORIGIN::CASTER : PLAYER_PROJECTILE_ORIGIN::AIM;

	const string_view kind = fields[firstField + 2u];

	if ("MISSILE" == kind)
	{
		projectile.eKind = PLAYER_PROJECTILE_KIND::MISSILE;
	}
	else if ("FIXAREA" == kind)
	{
		projectile.eKind = PLAYER_PROJECTILE_KIND::FIXAREA;
	}
	else if ("GRENADE" == kind)
	{
		projectile.eKind = PLAYER_PROJECTILE_KIND::GRENADE;
	}
	else if ("TRACE" == kind)
	{
		projectile.eKind = PLAYER_PROJECTILE_KIND::TRACE;
	}
	else
	{
		m_strStatus = "Skill projectile kind is invalid";
		return false;
	}

	/* FIXAREA만 속도가 0이어야 한다. 다른 발사체의 속도가 0이거나 고정 영역에 속도가 있으면 정의를 거부한다. */
	if ((PLAYER_PROJECTILE_KIND::FIXAREA == projectile.eKind) != (0.f == projectile.fSpeed))
	{
		m_strStatus = "Skill projectile motion is invalid";
		return false;
	}

	const string_view packed = fields[firstField + 12u];
	size_t cursor = 0;
	bool sawTimed = false;
	uint32_t timedCount = 0u;

	while (cursor <= packed.size())
	{
		const size_t comma = packed.find(',', cursor);
		const string_view token{packed.data() + cursor, (string::npos == comma ? packed.size() : comma) - cursor};
		string_view hitFields[16];
		size_t fieldCount = 0;
		size_t start = 0;

		while (fieldCount < 16)
		{
			const size_t colon = token.find(':', start);
			hitFields[fieldCount++] =
				token.substr(start, string_view::npos == colon ? string_view::npos : colon - start);

			if (string_view::npos == colon)
			{
				break;
			}

			start = colon + 1;
		}

		PLAYER_PROJECTILE_HIT hit{};
		uint32_t trigger = 0;

		if ((14u != fieldCount && 15u != fieldCount) ||
			(15u == fieldCount && (!ParseNumber(hitFields[14], hit.Hit.iResultKind) || hit.Hit.iResultKind > 3u)) ||
			!ParseNumber(hitFields[0], trigger) || trigger > 1u || !ParseNumber(hitFields[1], hit.Hit.iTimeMs) ||
			!ParseNumber(hitFields[2], hit.Hit.iRepeatCount) || !ParseNumber(hitFields[3], hit.Hit.iRepeatMs) ||
			!Parse_HitShapeExtent(hitFields + 4, hit.Hit) || hit.Hit.iTimeMs > 600000u || 0u == hit.Hit.iRepeatCount ||
			hit.Hit.iRepeatCount > 64u || (hit.Hit.iRepeatCount > 1u && 0u == hit.Hit.iRepeatMs))
		{
			m_strStatus = "Skill projectile hit is invalid";
			return false;
		}

		hit.isContact = 0u == trigger;

		/* 접촉 판정은 목록 맨 앞에 시각 0으로 둔다. 뒤이어 오는 시간 지정 판정은 앞선 시각보다 이르면 거부한다. */
		if ((hit.isContact && (0u != hit.Hit.iTimeMs || sawTimed)) ||
			(!hit.isContact && !projectile.Hits.empty() && !projectile.Hits.back().isContact &&
			 hit.Hit.iTimeMs < projectile.Hits.back().Hit.iTimeMs))
		{
			m_strStatus = "Skill projectile hit order is invalid";
			return false;
		}

		sawTimed = sawTimed || !hit.isContact;

		if (!hit.isContact)
		{
			timedCount += hit.Hit.iRepeatCount;
		}

		if (timedCount > 192u)
		{
			m_strStatus = "Skill projectile timed hits exceed the bounded mask";
			return false;
		}

		projectile.Hits.push_back(hit);

		if (string::npos == comma)
		{
			break;
		}

		cursor = comma + 1;
	}

	if (projectile.Hits.size() != hitCount)
	{
		m_strStatus = "Skill projectile hit count is invalid";
		return false;
	}

	outProjectiles.push_back(move(projectile));

	return true;
}

NS_END
