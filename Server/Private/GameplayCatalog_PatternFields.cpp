// 게시된 문자열과 열을 보스 단계·피격·전투 오브젝트의 기존 타입으로 변환한다.
#include "GameplayBootstrapFields.h"
#include "Server_Defines.h"
#include "GameplayPatternRules.h"

NS_BEGIN(LostArk::Server::GameplayBootstrap)

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternSelection(const string_view value, LostArk::Server::BOSS_PATTERN_SELECTION& output)
{
	using LostArk::Server::BOSS_PATTERN_SELECTION;

	// 판단 1. 일반 선택 패턴과 HP 도달 시 시작하는 기믹은 방이 고르는 시점이 다르다. 게시된 선택 종류를 이 경계에서 실행 규칙으로 바꾼다.
	if ("NORMAL" == value)
	{
		output = BOSS_PATTERN_SELECTION::NORMAL;
	}
	else if ("HEALTH_BAR" == value)
	{
		output = BOSS_PATTERN_SELECTION::HEALTH_BAR;
	}
	else if ("AUDITION_ONLY" == value)
	{
		output = BOSS_PATTERN_SELECTION::TEST_ONLY;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternRotationSelectionMode(
	const string_view value, LostArk::Server::BOSS_PATTERN_ROTATION_SELECTION_MODE& output)
{
	using LostArk::Server::BOSS_PATTERN_ROTATION_SELECTION_MODE;

	// 판단 1. 같은 패턴 목록도 가중치 추첨과 순번 반복에서는 실행 순서가 다르다. 저작한 회전 방식을 그대로 종류로 보관한다.
	if ("WEIGHTED_POOL" == value)
	{
		output = BOSS_PATTERN_ROTATION_SELECTION_MODE::WEIGHTED_POOL;
	}
	else if ("ORDERED_LOOP" == value)
	{
		output = BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_LOOP;
	}
	else if ("ORDERED_INTRO_THEN_WEIGHTED" == value)
	{
		output = BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_INTRO_THEN_WEIGHTED;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternArmorRequirement(const string_view value, LostArk::Server::BOSS_PATTERN_ARMOR_REQUIREMENT& output)
{
	using LostArk::Server::BOSS_PATTERN_ARMOR_REQUIREMENT;

	// 판단 1. 파괴 전후에 가능한 패턴이 다를 수 있다. 방어구 상태에 관계없는 조건과 장갑을 갖춘 조건을 구분해 후보 선별에 넘긴다.
	if ("ANY" == value)
	{
		output = BOSS_PATTERN_ARMOR_REQUIREMENT::ANY;
	}
	else if ("ARMORED" == value)
	{
		output = BOSS_PATTERN_ARMOR_REQUIREMENT::ARMORED;
	}
	else if ("STRIPPED" == value)
	{
		output = BOSS_PATTERN_ARMOR_REQUIREMENT::STRIPPED;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternPhaseRequirement(const string_view value, LostArk::Server::BOSS_PATTERN_PHASE_REQUIREMENT& output)
{
	using LostArk::Server::BOSS_PATTERN_PHASE_REQUIREMENT;

	// 판단 1. 모든 페이즈에서 가능한 패턴과 특정 페이즈 전용 패턴을 구분한다. 패턴 후보를 고를 때 현재 전투 단계와 비교할 기준이다.
	if ("ANY" == value)
	{
		output = BOSS_PATTERN_PHASE_REQUIREMENT::ANY;
	}
	else if ("PHASE_ONE" == value)
	{
		output = BOSS_PATTERN_PHASE_REQUIREMENT::PHASE_ONE;
	}
	else if ("PHASE_TWO" == value)
	{
		output = BOSS_PATTERN_PHASE_REQUIREMENT::PHASE_TWO;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · GameplayBootstrap::ParsePatternStageHitShape, CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternHitShape(const string_view value, LostArk::Server::BOSS_PATTERN_HIT_SHAPE& output)
{
	using LostArk::Server::BOSS_PATTERN_HIT_SHAPE;

	// 판단 1. 타격 모양이 없다는 지정도 유효한 선택이다. 실제 모양이 있는 경우에만 서버가 원·부채꼴 등 해당 기하 판정을 쓰게 한다.
	if ("NONE" == value)
	{
		output = BOSS_PATTERN_HIT_SHAPE::NONE;
	}
	else if ("CIRCLE" == value)
	{
		output = BOSS_PATTERN_HIT_SHAPE::CIRCLE;
	}
	else if ("RING" == value)
	{
		output = BOSS_PATTERN_HIT_SHAPE::RING;
	}
	else if ("CONE" == value)
	{
		output = BOSS_PATTERN_HIT_SHAPE::CONE;
	}
	else if ("BOX" == value)
	{
		output = BOSS_PATTERN_HIT_SHAPE::BOX;
	}
	else if ("CROSS" == value)
	{
		output = BOSS_PATTERN_HIT_SHAPE::CROSS;
	}
	else if ("SIX_DIRECTIONS" == value)
	{
		output = BOSS_PATTERN_HIT_SHAPE::SIX_DIRECTIONS;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · GameplayBootstrap::ParsePatternStagePlayerResponse
bool ParseBossPatternPlayerResponse(const string_view value, LostArk::Server::BOSS_PATTERN_PLAYER_RESPONSE& output)
{
	using LostArk::Server::BOSS_PATTERN_PLAYER_RESPONSE;

	// 판단 1. 같은 타격 창에 들어와도 피해와 붙잡힘은 플레이어의 다음 상태가 다르다. 게시된 반응을 별개의 상태 전환으로 보관한다.
	if ("DAMAGE" == value)
	{
		output = BOSS_PATTERN_PLAYER_RESPONSE::DAMAGE;
	}
	else if ("CAPTURE" == value)
	{
		output = BOSS_PATTERN_PLAYER_RESPONSE::CAPTURE;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternBossResponseKind(const string_view value, LostArk::Server::BOSS_PATTERN_BOSS_RESPONSE_KIND& output)
{
	using LostArk::Server::BOSS_PATTERN_BOSS_RESPONSE_KIND;

	// 판단 1. 보스가 받아들이는 누적 HP 피해 반응은 등록된 표기로만 연결한다. 모르는 반응을 일반 피해로 대체하지 않는다.
	if ("ACCUMULATED_HEALTH_DAMAGE" == value)
	{
		output = BOSS_PATTERN_BOSS_RESPONSE_KIND::ACCUMULATED_HEALTH_DAMAGE;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternCounterProxyKind(const string_view value, LostArk::Server::BOSS_PATTERN_COUNTER_PROXY_KIND& output)
{
	using LostArk::Server::BOSS_PATTERN_COUNTER_PROXY_KIND;

	// 판단 1. 보스 중심 원과 전방 호는 카운터 허용 위치가 다르다. 패턴이 지정한 프록시 모양을 보존해 반대 방향의 타격을 구분한다.
	if ("BOSS_LOCAL_CIRCLE" == value)
	{
		output = BOSS_PATTERN_COUNTER_PROXY_KIND::BOSS_LOCAL_CIRCLE;
	}
	else if ("BOSS_FORWARD_ARC" == value)
	{
		output = BOSS_PATTERN_COUNTER_PROXY_KIND::BOSS_FORWARD_ARC;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternHitAnchorKind(const string_view value, LostArk::Server::BOSS_PATTERN_HIT_ANCHOR_KIND& output)
{
	using LostArk::Server::BOSS_PATTERN_HIT_ANCHOR_KIND;

	// 판단 1. 타격을 현재 보스 위치에 붙일지 단계 시작점에 남길지에 따라 보스 이동 뒤 판정 위치가 달라진다. 게시한 기준 위치를 실행에 전달한다.
	if ("BOSS_CURRENT" == value)
	{
		output = BOSS_PATTERN_HIT_ANCHOR_KIND::BOSS_CURRENT;
	}
	else if ("STAGE_ORIGIN" == value)
	{
		output = BOSS_PATTERN_HIT_ANCHOR_KIND::STAGE_ORIGIN;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternHitActivationKind(
	const string_view value, LostArk::Server::BOSS_PATTERN_HIT_ACTIVATION_KIND& output)
{
	using LostArk::Server::BOSS_PATTERN_HIT_ACTIVATION_KIND;

	// 판단 1. 지정 시각마다 한 번 검사할지 열린 구간 동안 검사할지를 구분한다. 동일 타격 정의를 무조건 매 틱 재실행하지 않게 한다.
	if ("PULSE_SCHEDULE" == value)
	{
		output = BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE;
	}
	else if ("ACTIVE_WINDOW" == value)
	{
		output = BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · GameplayBootstrap::ParsePatternStagePlayerResponse
bool ParsePlayerAttachmentSlot(const string_view value, LostArk::Shared::PLAYER_ATTACHMENT_SLOT& output)
{
	using LostArk::Shared::PLAYER_ATTACHMENT_SLOT;

	// 판단 1. 부착 없음과 보스 손에 붙는 경우는 잡힌 플레이어의 기준 위치가 다르다. 명시한 슬롯을 서버의 부착 위치로 대응시킨다.
	if ("NONE" == value)
	{
		output = PLAYER_ATTACHMENT_SLOT::NONE;
	}
	else if ("BOSS_LEFT_HAND" == value)
	{
		output = PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternStageKind(const string_view value, LostArk::Server::BOSS_PATTERN_STAGE_KIND& output)
{
	using LostArk::Server::BOSS_PATTERN_STAGE_KIND;

	// 판단 1. 준비·실제 발동 등 단계 종류에 따라 서버가 처리할 행동 시점이 다르다. 각 단계의 저장 이름을 실행 시점 구분으로 읽는다.
	if ("WINDUP" == value)
	{
		output = BOSS_PATTERN_STAGE_KIND::WINDUP;
	}
	else if ("ACTIVE" == value)
	{
		output = BOSS_PATTERN_STAGE_KIND::ACTIVE;
	}
	else if ("RECOVERY" == value)
	{
		output = BOSS_PATTERN_STAGE_KIND::RECOVERY;
	}
	else if ("GROGGY" == value)
	{
		output = BOSS_PATTERN_STAGE_KIND::GROGGY;
	}
	else if ("PART_BREAK" == value)
	{
		output = BOSS_PATTERN_STAGE_KIND::PART_BREAK;
	}
	else
	{
		return false;
	}

	return true;
}

// PATTERNSTAGE의 판정 모양과 미터 단위 치수(각도는 도)를 읽는다. 각 모양이 허용하는
// 치수 조합은 후속 행까지 읽은 뒤 검사한다. 여기서는 잘못된 숫자가 후보에 남지 않게 한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParsePatternStageHitShape(const vector<string_view>& fields, LostArk::Server::BOSS_PATTERN_STAGE_DEFINITION& stage)
{
	return ParseBossPatternHitShape(fields[8], stage.eHitShape) && ParseNumber(fields[9], stage.fHitOuterRadius) &&
		   std::isfinite(stage.fHitOuterRadius) && ParseNumber(fields[10], stage.fHitInnerRadius) &&
		   std::isfinite(stage.fHitInnerRadius) && ParseNumber(fields[11], stage.fHitAngleDegrees) &&
		   std::isfinite(stage.fHitAngleDegrees) && ParseNumber(fields[12], stage.fHitLength) &&
		   std::isfinite(stage.fHitLength) && ParseNumber(fields[13], stage.fHitHalfWidth) &&
		   std::isfinite(stage.fHitHalfWidth);
}

// 첫 타격 시각은 단계 시작 기준 ms다. 명시적인 타격 시각 목록이 없으면 전투 tick은
// 첫 시각 + 이미 검사한 횟수 × 간격으로 다음 타격의 도달 여부를 판정한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParsePatternStageHitSchedule(
	const vector<string_view>& fields, LostArk::Server::BOSS_PATTERN_STAGE_DEFINITION& stage)
{
	return ParseNumber(fields[14], stage.iHitCount) && ParseNumber(fields[15], stage.iHitIntervalMs) &&
		   ParseNumber(fields[16], stage.iHitDelayMs) && stage.iHitDelayMs < stage.iDurationMs &&
		   (stage.eHitShape != LostArk::Server::BOSS_PATTERN_HIT_SHAPE::NONE || stage.iHitDelayMs == 0u);
}

// 22열 행은 기본 피해 응답을 사용하고 24열 행만 응답 종류와 부착 슬롯을 지정한다.
// 잡기와 밀침·넘어짐을 함께 적용할 수 없으므로 대상 플레이어에게 전달하기 전에 조합을 검증한다.
// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParsePatternStagePlayerResponse(
	const vector<string_view>& fields, LostArk::Server::BOSS_PATTERN_STAGE_DEFINITION& stage)
{
	using LostArk::Server::BOSS_PATTERN_HIT_SHAPE;
	using LostArk::Server::BOSS_PATTERN_PLAYER_RESPONSE;
	using LostArk::Shared::PLAYER_ATTACHMENT_SLOT;

	uint32_t knockdownFlag = 0u;

	if (("-" != fields[17] && !IsStableId(fields[17])) || !ParseNumber(fields[18], stage.fPushRangeM) ||
		!std::isfinite(stage.fPushRangeM) || std::fabs(stage.fPushRangeM) > 20.f ||
		!ParseNumber(fields[19], stage.iPushMs) || !ParseNumber(fields[20], knockdownFlag) || knockdownFlag > 1u ||
		!ParseNumber(fields[21], stage.iDownMs))
	{
		return false;
	}

	stage.bKnockdown = knockdownFlag == 1u;

	// 판단 1. 밀침 거리와 시간, 넘어짐 여부와 지속시간은 짝이 맞아야 한다. 이동만 있고 끝나는 시각이 없는 피격 반응을 거절한다.
	if ((stage.fPushRangeM != 0.f) != (stage.iPushMs != 0u) || stage.bKnockdown != (stage.iDownMs != 0u))
	{
		return false;
	}

	if (fields.size() == 24u && (!ParseBossPatternPlayerResponse(fields[22], stage.ePlayerResponse) ||
								 !ParsePlayerAttachmentSlot(fields[23], stage.eAttachmentSlot)))
	{
		return false;
	}

	if (stage.ePlayerResponse == BOSS_PATTERN_PLAYER_RESPONSE::CAPTURE)
	{
		return stage.eAttachmentSlot == PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND &&
			   stage.eHitShape != BOSS_PATTERN_HIT_SHAPE::NONE && stage.fPushRangeM == 0.f && !stage.bKnockdown;
	}

	return stage.eAttachmentSlot == PLAYER_ATTACHMENT_SLOT::NONE;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossCombatObjectKind(const string_view value, LostArk::Server::BOSS_COMBAT_OBJECT_KIND& output)
{
	using LostArk::Server::BOSS_COMBAT_OBJECT_KIND;

	// 판단 1. 고정 장판과 이동 투사체는 같은 오브젝트라도 위치 갱신 방식이 다르다. 게시된 종류를 실제 런타임 소유 동작으로 나눈다.
	if ("FIXED_AREA" == value)
	{
		output = BOSS_COMBAT_OBJECT_KIND::FIXED_AREA;
	}
	else if ("MISSILE" == value)
	{
		output = BOSS_COMBAT_OBJECT_KIND::MISSILE;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossCombatObjectOriginPolicy(
	const string_view value, LostArk::Server::BOSS_COMBAT_OBJECT_ORIGIN_POLICY& output)
{
	using LostArk::Server::BOSS_COMBAT_OBJECT_ORIGIN_POLICY;

	// 판단 1. 보스 위치를 즉시 쓸지 첫 펄스까지 대상을 고정할지에 따라 오브젝트의 시작점이 달라진다. 생성 원점의 시간 기준을 보존한다.
	if ("BOSS_POSITION" == value)
	{
		output = BOSS_COMBAT_OBJECT_ORIGIN_POLICY::BOSS_POSITION;
	}
	else if ("LOCKED_TARGET_UNTIL_FIRST_PULSE" == value)
	{
		output = BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_UNTIL_FIRST_PULSE;
	}
	else if ("LOCKED_TARGET_PER_ALIVE_PLAYER" == value)
	{
		output = BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossCombatObjectDirectionPolicy(
	const string_view value, LostArk::Server::BOSS_COMBAT_OBJECT_DIRECTION_POLICY& output)
{
	using LostArk::Server::BOSS_COMBAT_OBJECT_DIRECTION_POLICY;

	// 판단 1. 생성 시 패턴 방향을 고정해야 하는 오브젝트와 방향 정책이 없는 오브젝트를 구별해 이동 방향을 정한다.
	if ("NONE" == value)
	{
		output = BOSS_COMBAT_OBJECT_DIRECTION_POLICY::NONE;
	}
	else if ("PATTERN_FACING_AT_SPAWN" == value)
	{
		output = BOSS_COMBAT_OBJECT_DIRECTION_POLICY::PATTERN_FACING_AT_SPAWN;
	}
	else if ("RADIAL_INWARD" == value)
	{
		output = BOSS_COMBAT_OBJECT_DIRECTION_POLICY::RADIAL_INWARD;
	}
	else if ("NEXT_RADIAL_SLOT" == value)
	{
		output = BOSS_COMBAT_OBJECT_DIRECTION_POLICY::NEXT_RADIAL_SLOT;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossCombatObjectHitTrigger(const string_view value, LostArk::Server::BOSS_COMBAT_OBJECT_HIT_TRIGGER& output)
{
	using LostArk::Server::BOSS_COMBAT_OBJECT_HIT_TRIGGER;

	// 판단 1. 접촉해야 발생하는 타격과 시간이 오면 발생하는 타격은 검사 시점이 다르다. 입력 종류를 저장해 오브젝트가 올바른 이벤트로 발동하게 한다.
	if ("CONTACT" == value)
	{
		output = BOSS_COMBAT_OBJECT_HIT_TRIGGER::CONTACT;
	}
	else if ("TIMED" == value)
	{
		output = BOSS_COMBAT_OBJECT_HIT_TRIGGER::TIMED;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternCategory(const string_view value, LostArk::Server::BOSS_PATTERN_CATEGORY& output)
{
	using LostArk::Server::BOSS_PATTERN_CATEGORY;

	// 판단 1. 일반·중요·기믹 패턴은 게시 데이터에 적힌 세 이름으로만 구분한다. 알려지지 않은 이름을 정상 패턴 그룹에 섞지 않는다.
	if ("NORMAL" == value)
	{
		output = BOSS_PATTERN_CATEGORY::NORMAL;
	}
	else if ("IMPORTANT" == value)
	{
		output = BOSS_PATTERN_CATEGORY::IMPORTANT;
	}
	else if ("MECHANIC" == value)
	{
		output = BOSS_PATTERN_CATEGORY::MECHANIC;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternTargetPolicy(const string_view value, LostArk::Server::BOSS_PATTERN_TARGET_POLICY& output)
{
	using LostArk::Server::BOSS_PATTERN_TARGET_POLICY;

	// 판단 1. 고정 대상이 없는 패턴과 매 틱 가까운 대상을 다시 찾는 패턴을 구분한다. 생성 순간의 대상을 모든 패턴에 계속 쓰지 않게 한다.
	if ("NONE" == value)
	{
		output = BOSS_PATTERN_TARGET_POLICY::NONE;
	}
	else if ("NEAREST_EACH_TICK" == value)
	{
		output = BOSS_PATTERN_TARGET_POLICY::NEAREST_EACH_TICK;
	}
	else if ("LOCK_NEAREST_ON_START" == value)
	{
		output = BOSS_PATTERN_TARGET_POLICY::LOCK_NEAREST_ON_START;
	}
	else if ("LOCK_RANDOM_ALIVE_ON_START" == value)
	{
		output = BOSS_PATTERN_TARGET_POLICY::LOCK_RANDOM_ALIVE_ON_START;
	}
	else if ("LOCK_RANDOM_ALIVE_BEHIND_ON_START" == value)
	{
		output = BOSS_PATTERN_TARGET_POLICY::LOCK_RANDOM_ALIVE_BEHIND_ON_START;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternPartDamagePolicy(const string_view value, LostArk::Server::BOSS_PATTERN_PART_DAMAGE_POLICY& output)
{
	using LostArk::Server::BOSS_PATTERN_PART_DAMAGE_POLICY;

	// 판단 1. 일반 부위 피해와 첫 유효 부위의 즉시 파괴는 보스 상태에 미치는 결과가 다르다. 부위 판정에 사용할 정책을 분리한다.
	if ("NORMAL" == value)
	{
		output = BOSS_PATTERN_PART_DAMAGE_POLICY::NORMAL;
	}
	else if ("DESTROY_FIRST_ELIGIBLE" == value)
	{
		output = BOSS_PATTERN_PART_DAMAGE_POLICY::DESTROY_FIRST_ELIGIBLE;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternAimPolicy(const string_view value, LostArk::Server::BOSS_PATTERN_AIM_POLICY& output)
{
	using LostArk::Server::BOSS_PATTERN_AIM_POLICY;

	// 판단 1. 타격의 방향을 유지할지 매 틱 목표를 추적할지에 따라 준비 동작 중 회전이 달라진다. 조준을 지시한 경우만 추적 정책을 선택한다.
	if ("NONE" == value)
	{
		output = BOSS_PATTERN_AIM_POLICY::NONE;
	}
	else if ("TRACK_TARGET_EACH_TICK" == value)
	{
		output = BOSS_PATTERN_AIM_POLICY::TRACK_TARGET_EACH_TICK;
	}
	else if ("LOCK_FACING_ON_START" == value)
	{
		output = BOSS_PATTERN_AIM_POLICY::LOCK_FACING_ON_START;
	}
	else if ("FACE_MOTION_ANCHOR" == value)
	{
		output = BOSS_PATTERN_AIM_POLICY::FACE_MOTION_ANCHOR;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternLogicKind(const string_view value, LostArk::Server::BOSS_PATTERN_LOGIC_KIND& output)
{
	using LostArk::Server::BOSS_PATTERN_LOGIC_KIND;

	// 판단 1. 룰렛 카드 맞추기와 진짜 보스 응시는 필요한 상태와 판정 시점이 다른 기믹이다. 종류 이름을 해당 전용 로직에 대응시킨다.
	if ("ROULETTE_CARD_MATCH" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::ROULETTE_CARD_MATCH;
	}
	else if ("GAZE_REAL_BOSS" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::GAZE_REAL_BOSS;
	}
	else if ("POSE_INPUT" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::POSE_INPUT;
	}
	else if ("CARD_DICE_BIND" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::CARD_DICE_BIND;
	}
	else if ("BOSS_DAMAGE_REDUCTION" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::BOSS_DAMAGE_REDUCTION;
	}
	else if ("STAGGER_WINDOW" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::STAGGER_WINDOW;
	}
	else if ("INVULNERABILITY_ZONE" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::INVULNERABILITY_ZONE;
	}
	else if ("BINGO_COMPLETED_LINES" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::BINGO_COMPLETED_LINES;
	}
	else if ("AREA_OVERLAP" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP;
	}
	else if ("ENTER_AREA" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::ENTER_AREA;
	}
	else if ("OBJECT_OVERLAP" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::OBJECT_OVERLAP;
	}
	else if ("OBJECT_CONTACT" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT;
	}
	else if ("ATTACHMENT_HOLD" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::ATTACHMENT_HOLD;
	}
	else if ("COUNTER_WINDOW" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::COUNTER_WINDOW;
	}
	else if ("PATTERN_COMPLETION_COUNT" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT;
	}
	else if ("EXTERNAL_SIGNAL" == value)
	{
		output = BOSS_PATTERN_LOGIC_KIND::EXTERNAL_SIGNAL;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternLogicResultKind(const string_view value, LostArk::Server::BOSS_PATTERN_LOGIC_RESULT_KIND& output)
{
	using LostArk::Server::BOSS_PATTERN_LOGIC_RESULT_KIND;

	// 판단 1. 기믹이 결과를 내지 않는 경우와 즉사처럼 전투 상태를 바꾸는 경우를 구분해 결과 처리기에 넘긴다.
	if ("NONE" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::NONE;
	}
	else if ("INSTANT_DEATH" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH;
	}
	else if ("RAID_WIPE" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE;
	}
	else if ("FIXED_DAMAGE" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE;
	}
	else if ("PLAYER_INVULNERABILITY" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::PLAYER_INVULNERABILITY;
	}
	else if ("MAX_HP_PERCENT_DAMAGE" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE;
	}
	else if ("MADNESS_GAUGE_ADD_PERCENT" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::MADNESS_GAUGE_ADD_PERCENT;
	}
	else if ("CAPTURE_PLAYER" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::CAPTURE_PLAYER;
	}
	else if ("FEAR" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::FEAR;
	}
	else if ("CLOWN_TRANSFORM" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::CLOWN_TRANSFORM;
	}
	else if ("MARIO_ENTER" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER;
	}
	else if ("FOLLOWUP_PATTERN" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::FOLLOWUP_PATTERN;
	}
	else if ("PLAY_WORLD_OBJECT_MOTION" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_WORLD_OBJECT_MOTION;
	}
	else if ("PLAY_CONTACT_WORLD_OBJECT_MOTION" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_CONTACT_WORLD_OBJECT_MOTION;
	}
	else if ("COMPLETE_LOGIC_WINDOW" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::COMPLETE_LOGIC_WINDOW;
	}
	else if ("GRAB_TO_WORLD_OBJECT" == value)
	{
		output = BOSS_PATTERN_LOGIC_RESULT_KIND::GRAB_TO_WORLD_OBJECT;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · GameplayBootstrap::ParseMechanicCardSymbols
bool ParseMechanicCardSymbol(const string_view value, LostArk::Shared::MECHANIC_CARD_SYMBOL& output)
{
	using LostArk::Shared::MECHANIC_CARD_SYMBOL;

	// 판단 1. 카드의 무늬는 룰렛·카드 기믹의 일치 판정에 쓰인다. 화면에 보일 문자열과 무관하게 게시된 무늬를 같은 열거값으로 읽는다.
	if ("HEART" == value)
	{
		output = MECHANIC_CARD_SYMBOL::HEART;
	}
	else if ("SPADE" == value)
	{
		output = MECHANIC_CARD_SYMBOL::SPADE;
	}
	else if ("CLUB" == value)
	{
		output = MECHANIC_CARD_SYMBOL::CLUB;
	}
	else if ("DIAMOND" == value)
	{
		output = MECHANIC_CARD_SYMBOL::DIAMOND;
	}
	else
	{
		return false;
	}

	return true;
}

/* 쉼표로 구분한 HEART,SPADE 등의 값을 MECHANIC_CARD_SYMBOL 목록으로 읽는다. 단독 "-"는 빈 목록을 뜻한다. */
// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseMechanicCardSymbols(const string_view packed, vector<LostArk::Shared::MECHANIC_CARD_SYMBOL>& output)
{
	output.clear();

	// 판단 1. 대시는 기믹에 지정한 카드 무늬가 없다는 표현이다. 빈 목록으로 받아들이고 실제 문자열만 쉼표별 무늬로 풀어낸다.
	if ("-" == packed)
	{
		return true;
	}

	size_t begin = 0u;

	while (begin <= packed.size())
	{
		const size_t end = packed.find(',', begin);
		const string_view token = packed.substr(begin, string_view::npos == end ? string_view::npos : end - begin);
		LostArk::Shared::MECHANIC_CARD_SYMBOL symbol{};

		if (!ParseMechanicCardSymbol(token, symbol) || output.size() >= 64u)
		{
			return false;
		}

		output.push_back(symbol);

		if (string_view::npos == end)
		{
			break;
		}

		begin = end + 1u;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternStageOutcome(const string_view value, LostArk::Server::BOSS_PATTERN_STAGE_OUTCOME& output)
{
	using LostArk::Server::BOSS_PATTERN_STAGE_OUTCOME;

	// 판단 1. 단계 종료 사유가 시간 만료인지 카운터 성공인지에 따라 후속 분기가 달라진다. 저장한 결과명을 분기 조건으로 복원한다.
	if ("TIMEOUT" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT;
	}
	else if ("COUNTER_HIT" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT;
	}
	else if ("STAGGER_BROKEN" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::STAGGER_BROKEN;
	}
	else if ("HEALTH_DAMAGE_THRESHOLD_REACHED" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::HEALTH_DAMAGE_THRESHOLD_REACHED;
	}
	else if ("WALL_CONTACT" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::WALL_CONTACT;
	}
	else if ("PART_DESTROYED" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::PART_DESTROYED;
	}
	else if ("PROP_DESTROYED" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::PROP_DESTROYED;
	}
	else if ("SUMMON_DEAD" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::SUMMON_DEAD;
	}
	else if ("ALL_PLAYERS_GRABBED" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::ALL_PLAYERS_GRABBED;
	}
	else if ("NAVIGATION_BLOCKED" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::NAVIGATION_BLOCKED;
	}
	else if ("ANY_PLAYER_GRABBED" == value)
	{
		output = BOSS_PATTERN_STAGE_OUTCOME::ANY_PLAYER_GRABBED;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternStageActionTrigger(
	const string_view value, LostArk::Server::BOSS_PATTERN_STAGE_ACTION_TRIGGER& output)
{
	using LostArk::Server::BOSS_PATTERN_STAGE_ACTION_TRIGGER;

	// 판단 1. 같은 단계 행동도 진입에서 한 번 실행할지 이탈할 때 실행할지 정해야 한다. 저작한 트리거의 시점을 보존한다.
	if ("ENTER" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER;
	}
	else if ("EXIT" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPatternStageActionKind(const string_view value, LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND& output)
{
	using LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND;

	// 판단 1. 단계 행동은 보스 플래그와 무력화 게이지 등 서로 다른 상태를 수정한다. 종류를 구분해 각 행동에 맞는 필드를 해석하게 한다.
	if ("SET_BOSS_FLAG" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG;
	}
	else if ("SET_STAGGER_GAUGE" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::SET_STAGGER_GAUGE;
	}
	else if ("SET_SHIELD" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::SET_SHIELD;
	}
	else if ("SET_PLAYER_BIND" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_BIND;
	}
	else if ("SET_PLAYER_SILENCE" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_SILENCE;
	}
	else if ("SET_GAMEPLAY_PHASE" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::SET_GAMEPLAY_PHASE;
	}
	else if ("SPAWN_COMBAT_OBJECT" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT;
	}
	else if ("RETARGET_RANDOM_ALIVE" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::RETARGET_RANDOM_ALIVE;
	}
	else if ("RELEASE_GRABBED_PLAYERS" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS;
	}
	else if ("DAMAGE_GRABBED_PLAYERS" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS;
	}
	else if ("RETURN_TO_ARENA_CENTER" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::RETURN_TO_ARENA_CENTER;
	}
	else if ("EXECUTE_GRABBED_PLAYERS" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS;
	}
	else if ("SUPPRESS_INTER_STEP_PURSUIT" == value)
	{
		output = BOSS_PATTERN_STAGE_ACTION_KIND::SUPPRESS_INTER_STEP_PURSUIT;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossGrabbedReleaseMode(const string_view value, LostArk::Server::BOSS_GRABBED_RELEASE_MODE& output)
{
	using LostArk::Server::BOSS_GRABBED_RELEASE_MODE;

	// 판단 1. 잡힌 플레이어를 그대로 유지할지 별도 해제를 할지는 다음 단계의 이동 가능 여부를 바꾼다. 지정한 해제 정책을 따로 읽는다.
	if ("NONE" == value)
	{
		output = BOSS_GRABBED_RELEASE_MODE::NONE;
	}
	else if ("HOLD" == value)
	{
		output = BOSS_GRABBED_RELEASE_MODE::HOLD;
	}
	else if ("ARENA_EJECTION" == value)
	{
		output = BOSS_GRABBED_RELEASE_MODE::ARENA_EJECTION;
	}
	else if ("OPPOSITE_KNOCKBACK" == value)
	{
		output = BOSS_GRABBED_RELEASE_MODE::OPPOSITE_KNOCKBACK;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPhasePolicyKind(const string_view value, LostArk::Server::BOSS_PHASE_POLICY_KIND& output)
{
	using LostArk::Server::BOSS_PHASE_POLICY_KIND;

	// 판단 1. 체력 임계 통과와 저작된 패턴 이벤트는 페이즈 전환을 결정하는 주체가 다르다. 게시된 정책에 맞는 조건에서만 전환하게 한다.
	if ("HEALTH_PERCENT_THRESHOLD" == value)
	{
		output = BOSS_PHASE_POLICY_KIND::HEALTH_PERCENT_THRESHOLD;
	}
	else if ("AUTHORED_PATTERN_EVENT" == value)
	{
		output = BOSS_PHASE_POLICY_KIND::AUTHORED_PATTERN_EVENT;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseBossPartDamageCondition(const string_view value, LostArk::Server::BOSS_PART_DAMAGE_CONDITION& output)
{
	using LostArk::Server::BOSS_PART_DAMAGE_CONDITION;

	// 판단 1. 항상 피해를 받는 부위와 그로기 중에만 파괴 가능한 부위를 구분해 동일 타격이라도 현재 보스 상태에 맞춰 처리한다.
	if ("ALWAYS" == value)
	{
		output = BOSS_PART_DAMAGE_CONDITION::ALWAYS;
	}
	else if ("GROGGY_ONLY" == value)
	{
		output = BOSS_PART_DAMAGE_CONDITION::GROGGY_ONLY;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseValtanTimelineArenaState(const string_view value, LostArk::Server::VALTAN_TIMELINE_ARENA_STATE& output)
{
	using LostArk::Server::VALTAN_TIMELINE_ARENA_STATE;

	// 판단 1. 타임라인 진입 지점마다 아직 존재하는 벽이 다를 수 있다. 게시된 경기장 상태를 읽어 중간부터 시작하는 전투도 그 시점의 지형에서 시작한다.
	if ("FRESH" == value)
	{
		output = VALTAN_TIMELINE_ARENA_STATE::FRESH;
	}
	else if ("ORDINARY_WALLS_GONE" == value)
	{
		output = VALTAN_TIMELINE_ARENA_STATE::ORDINARY_WALLS_GONE;
	}
	else if ("ALL_WALLS_GONE" == value)
	{
		output = VALTAN_TIMELINE_ARENA_STATE::ALL_WALLS_GONE;
	}
	else if ("FLOOR84_GONE" == value)
	{
		output = VALTAN_TIMELINE_ARENA_STATE::FLOOR84_GONE;
	}
	else if ("FLOOR84_AND_30_GONE" == value)
	{
		output = VALTAN_TIMELINE_ARENA_STATE::FLOOR84_AND_30_GONE;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp), CGameplayCatalog::Validate_BootstrapTimelines(GameplayCatalog.cpp)
uint32_t Calculate_ValtanTimelineCommandId(const string_view rowId)
{
	uint32_t hash = 2166136261u;

	// 판단 1. 행 ID의 원래 바이트 순서대로 해시를 누적해 저장 순서와 무관한 명령 번호를 만든다. 도구와 서버가 같은 행을 지정할 수 있다.
	for (const unsigned char character : rowId)
	{
		hash ^= character;
		hash *= 16777619u;
	}

	return hash;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseValtanTimelinePropState(const string_view value, LostArk::Server::VALTAN_TIMELINE_PROP_STATE& output)
{
	using LostArk::Server::VALTAN_TIMELINE_PROP_STATE;

	// 판단 1. 기둥이 숨겨진 시점과 네 기둥이 온전한 시점은 필요한 배치가 다르다. 선택한 타임라인 상태를 실제 소품 설정으로 넘긴다.
	if ("HIDDEN" == value)
	{
		output = VALTAN_TIMELINE_PROP_STATE::HIDDEN;
	}
	else if ("FOUR_PILLARS_INTACT" == value)
	{
		output = VALTAN_TIMELINE_PROP_STATE::FOUR_PILLARS_INTACT;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp)
bool ParseValtanTimelineEntryType(const string_view value, LostArk::Server::VALTAN_TIMELINE_ENTRY_TYPE& output)
{
	using LostArk::Server::VALTAN_TIMELINE_ENTRY_TYPE;

	// 판단 1. 기믹 진입 행과 일반 패턴 진입 행은 서로 다른 전투 준비를 요구한다. 같은 타임라인 안에서도 행의 종류를 보존한다.
	if ("MECHANIC" == value)
	{
		output = VALTAN_TIMELINE_ENTRY_TYPE::MECHANIC;
	}
	else if ("NORMAL" == value)
	{
		output = VALTAN_TIMELINE_ENTRY_TYPE::NORMAL;
	}
	else
	{
		return false;
	}

	return true;
}

NS_END
