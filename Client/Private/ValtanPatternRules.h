#pragma once

#include "ValtanPatternParser.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client::ValtanPatternReading)
inline constexpr uint32_t VALTAN_PATTERN_FOLLOWUP_MAX_DEPTH = 32u;

template <typename TStage>
// 도약의 이륙 시각은 첫 stage 안에, travel 구간은 뒤쪽 지정 stage 안에 있어야 한다.
bool_t Validate_PatternServerMotionStageWindows(
	const optional<Client::VALTAN_PATTERN_SERVER_MOTION_VIEW>& Motion, const vector<TStage>& Stages)
{
	// 판단 1. Motion의 멤버 iTakeoffStartMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Motion.has_value())
	{
		return true;
	}
	if (Stages.empty() || Motion->iTakeoffStartMs >= Motion->iTakeoffEndMs ||
		Motion->iTakeoffEndMs > Stages.front().iDurationMs || Motion->iTravelStartMs >= Motion->iTravelEndMs)
	{
		return false;
	}
	const auto Travel = std::find_if(
		Stages.begin() + 1u,
		Stages.end(),
		[&Motion](const TStage& Stage)
		{
			return Stage.strStageId == Motion->strTravelStageId;
		});
	return Stages.end() != Travel && Motion->iTravelEndMs <= Travel->iDurationMs;
}

// 대표 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::Read_StageActions
string Read_String(const DATA_JSON_VALUE& Object, const string_view Key);
// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths
double Read_Number(const DATA_JSON_VALUE& Object, const string_view Key);
// 대표 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::Read_StageMotion (OutValue에 Motion.iRetargetDelayMs 전달)
bool_t Read_RequiredUInt32(const DATA_JSON_VALUE& Object, const string_view Key, uint32_t& OutValue);
// 대표 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::Read_StageMotion (OutValue에 Motion.fSpeedMps 전달)
bool_t Read_RequiredFiniteFloat(const DATA_JSON_VALUE& Object, const string_view Key, f32_t& OutValue);
// 대표 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::Read_StageAim (eType에 DATA_JSON_TYPE::STRING 전달)
const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& Object, const string_view Key, const DATA_JSON_TYPE eType);
// 대표 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::Read_StageMotion
bool_t Has_ExactProperties(const DATA_JSON_VALUE& Object, const std::initializer_list<string_view> Names);
// 대표 호출 위치 · ValtanPatternTree.cpp의 Parse_ValtanStageAttackContacts
bool_t Has_ExactPropertiesWithOptional(
	const DATA_JSON_VALUE& Object,
	const std::initializer_list<string_view> RequiredNames,
	const std::initializer_list<string_view> OptionalNames);
// 대표 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::Read_StageActions (Value에 Action.strTargetId 전달)
bool_t Is_StableToken(const string_view Value);
// 대표 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::Read_StageMotion
bool_t Is_FiniteNumber(const DATA_JSON_VALUE* pValue);
// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (Out에 Stage.GripLocalOffset 전달)
bool_t Read_PlayerHandGripLocalOffset(
	const DATA_JSON_VALUE* const pValue, optional<Client::PLAYER_HAND_GRIP_LOCAL_OFFSET>& Out);
// 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::CValtanPatternParser::Parse_SplitMasterDocument
bool_t Read_StageBodyVisibility(
	const DATA_JSON_VALUE* const pValue,
	const uint32_t iStageDurationMs,
	bool_t& bOutHasWindow,
	uint32_t& iOutHiddenFromMs,
	uint32_t& iOutHiddenToMs);
// 대표 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::Read_StageActions
bool_t Is_NonNegativeInteger(const DATA_JSON_VALUE* pValue);
// 대표 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::Read_StageBranches
bool_t Read_NullableStableToken(const DATA_JSON_VALUE& Object, const string_view Key, string& OutValue);
// 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (iStageDurationMs에 Stage.iDurationMs 전달)
bool_t Read_StageAim(
	const DATA_JSON_VALUE* pValue,
	const uint32_t iStageDurationMs,
	string& strOutTargetPolicy,
	bool_t& bOutHasEnd,
	uint32_t& iOutEndMs,
	bool_t& bOutHasResponseScale,
	f32_t& fOutResponseScale);
// 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (iStageDurationMs에 Stage.iDurationMs 전달)
// Motion의 값을 출력 참조 Out로 옮긴다.
bool_t Read_StageMotion(
	const DATA_JSON_VALUE* pValue,
	const uint32_t iStageDurationMs,
	optional<Client::VALTAN_STAGE_MOTION_VIEW>& Out);
// 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (iStageDurationMs에 Stage.iDurationMs 전달)
bool_t Read_StageActions(
	const DATA_JSON_VALUE* pValue, const uint32_t iStageDurationMs, vector<Client::VALTAN_STAGE_ACTION_VIEW>& Out);
// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (Out에 Stage.Branches 전달)
// 출력 Out의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool_t Read_StageBranches(const DATA_JSON_VALUE* pValue, vector<Client::VALTAN_STAGE_BRANCH_VIEW>& Out);
// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths
bool_t Has_ValidNavigationBlockedCapture(
	const vector<Client::VALTAN_STAGE_BRANCH_VIEW>& Branches, const string_view strPlayerResponse);
// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (strOutPartDamagePolicy에 Stage.strPartDamagePolicy 전달)
// CounterProxy의 값을 출력 참조 OutCounterProxy로 옮긴다.
bool_t Read_StageGameplayExtensions(
	const DATA_JSON_VALUE& Stage,
	string& strOutPartDamagePolicy,
	optional<Client::VALTAN_COUNTER_PROXY_VIEW>& OutCounterProxy,
	optional<Client::VALTAN_BOSS_RESPONSE_VIEW>& OutBossResponse);
// 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (iStageDurationMs에 Stage.iDurationMs 전달)
bool_t Read_StageHitAuthority(
	const DATA_JSON_VALUE& Stage,
	const uint32_t iStageDurationMs,
	bool_t& bOutHasAnchor,
	string& strOutAnchorKind,
	f32_t& fOutForwardOffsetM,
	f32_t& fOutRightOffsetM,
	f32_t& fOutYawOffsetDegrees,
	bool_t& bOutHasActivation,
	uint32_t& iOutStartMs,
	uint32_t& iOutLifetimeMs);
// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths
bool_t Has_ClosedStaggerStageResponse(const DATA_JSON_VALUE& Stage);
// 호출 위치 · ValtanPatternParser.cpp의 ValtanPatternReading::CValtanPatternParser::Parse_MasterStage
bool_t Read_RequiredHitOffsets(const DATA_JSON_VALUE& Object, vector<uint32_t>& Out);
// 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (Out에 Pattern.ServerMotion 전달)
// Motion의 값을 출력 참조 Out로 옮긴다.
bool_t Read_PatternServerMotion(
	const DATA_JSON_VALUE* pValue, optional<Client::VALTAN_PATTERN_SERVER_MOTION_VIEW>& Out);
// 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (Out에 Pattern.Finale 전달)
// Finale의 값을 출력 참조 Out로 옮긴다.
bool_t Read_PatternFinale(const DATA_JSON_VALUE* pValue, optional<Client::VALTAN_PATTERN_FINALE_VIEW>& Out);
NS_END
