// 게시된 발탄 타임라인 세 행을 순번·ID로 결합한다. 실시간 방을 변경하는 단계는 세대 승인 이후다.
#include "GameplayBootstrapFields.h"
#include "Server_Defines.h"
#include "GameplayPatternRules.h"

using namespace LostArk::Server::GameplayBootstrap;

NS_BEGIN(LostArk::Server)

// 정의 행이 먼저 선언한 개수만큼 슬롯을 마련한다. 만난 순서와 무관하게 자식은 1부터 시작하는 순번으로 해당 슬롯에 기록한다.
bool CGameplayCatalog::Parse_ValtanTimelineDefinition(const vector<string_view>& fields)
{
	// 판단 1. VALTANTIMELINE은 인카운터 하나에 속한 시간표의 이름과 전체 발생 수를 선언한다.
	if (fields.size() != 4u || !IsStableId(fields[1]) || !IsStableId(fields[2]))
	{
		m_strStatus = "Valtan timeline row is invalid";
		return false;
	}

	uint32_t rowCount = 0u;

	if (!ParseNumber(fields[3], rowCount) || rowCount == 0u || rowCount > 256u)
	{
		m_strStatus = "Valtan timeline row is invalid";
		return false;
	}

	VALTAN_TIMELINE_DEFINITION definition{};
	definition.strEncounterId = fields[1];
	definition.strTimelineId = fields[2];
	definition.Rows.resize(rowCount);

	if (!m_ValtanTimelines.emplace(definition.strEncounterId, std::move(definition)).second)
	{
		m_strStatus = "Duplicate Valtan timeline row";
		return false;
	}

	return true;
}

// 발생 행은 이미 선언된 타임라인의 한 슬롯을 채운다. 먼저 읽은 패턴 액션은 보관하고 선언한 액션 수와 대조한다.
bool CGameplayCatalog::Parse_ValtanTimelineOccurrence(const vector<string_view>& fields)
{
	VALTAN_TIMELINE_ROW timelineRow{};
	uint32_t actionCount = 0u;

	// 판단 1. 한 행이 어느 시간표의 몇 번째 시험 명령인지 구분한다. rowId로 계산한 명령 번호와
	// 파일의 값이 다르면 버튼이 의도와 다른 기믹을 실행할 수 있으므로 기존 슬롯에 손대지 않는다.
	if (fields.size() != 11u || !IsStableId(fields[1]) || !IsStableId(fields[2]))
	{
		m_strStatus = "Valtan timeline occurrence row is invalid";
		return false;
	}

	if (!ParseNumber(fields[3], timelineRow.iCommandId) || !ParseNumber(fields[4], timelineRow.iOrdinal) ||
		timelineRow.iCommandId == 0u || timelineRow.iOrdinal == 0u)
	{
		m_strStatus = "Valtan timeline occurrence row is invalid";
		return false;
	}

	if (!IsStableId(fields[5]) || timelineRow.iCommandId != Calculate_ValtanTimelineCommandId(fields[5]))
	{
		m_strStatus = "Valtan timeline occurrence row is invalid";
		return false;
	}

	timelineRow.strRowId = fields[5];

	// 판단 2. 이 HP는 GameRoom_ValtanTest가 재현할 시작 줄이다. 일반 전투의 triggerHealthBar와 구분한다.
	// 보스 최대 HP와 행 사이의 내림차순 검사는 모든 정의가 모인 뒤에 가능하다.
	if (!ParseNumber(fields[6], timelineRow.iSectionHealthBar) || timelineRow.iSectionHealthBar == 0u ||
		timelineRow.iSectionHealthBar > 1000u)
	{
		m_strStatus = "Valtan timeline occurrence row is invalid";
		return false;
	}

	if (!ParseValtanTimelineEntryType(fields[7], timelineRow.eEntryType) ||
		!ParseValtanTimelineArenaState(fields[8], timelineRow.eArenaState) ||
		!ParseValtanTimelinePropState(fields[9], timelineRow.ePropState))
	{
		m_strStatus = "Valtan timeline occurrence row is invalid";
		return false;
	}

	if (!ParseNumber(fields[10], actionCount) || actionCount == 0u || actionCount > 8u)
	{
		m_strStatus = "Valtan timeline occurrence row is invalid";
		return false;
	}

	const auto owner = m_ValtanTimelines.find(string(fields[1]));

	if (m_ValtanTimelines.end() == owner || owner->second.strTimelineId != fields[2] ||
		timelineRow.iOrdinal > owner->second.Rows.size())
	{
		m_strStatus = "Valtan timeline occurrence has no owner";
		return false;
	}

	VALTAN_TIMELINE_ROW& slot = owner->second.Rows[timelineRow.iOrdinal - 1u];

	if (0u != slot.iOrdinal)
	{
		m_strStatus = "Duplicate Valtan timeline occurrence ordinal";
		return false;
	}

	// 판단 3. 발생 행이 나중에 와도 먼저 읽은 패턴 액션은 슬롯에 남아 있다. 이미 확보한 액션 수가 이번 행의 선언 수를 넘으면 모순된 타임라인이다.
	if (slot.PatternActions.size() > actionCount)
	{
		m_strStatus = "Valtan timeline occurrence action count is invalid";
		return false;
	}

	timelineRow.PatternActions = std::move(slot.PatternActions);
	timelineRow.PatternActions.resize(actionCount);
	slot = std::move(timelineRow);

	return true;
}

// 패턴 액션은 발생 행보다 먼저 와도 슬롯에 보관한다. 발생 행을 이미 읽었다면 그 행에서 선언한 액션 개수를 넘길 수 없다.
bool CGameplayCatalog::Parse_ValtanTimelinePatternAction(const vector<string_view>& fields)
{
	uint32_t ordinal = 0u;
	uint32_t actionIndex = 0u;
	VALTAN_TIMELINE_PATTERN_ACTION action{};

	// 판단 1. ordinal은 시간표 안의 발생 순번, actionIndex는 해당 발생 안의 동작 순번이다.
	// 둘 다 파일은 1부터 센다. 0을 먼저 거르지 않으면 아래 첨자 변환에서 unsigned가 최댓값으로 바뀐다.
	if (fields.size() != 7u || !IsStableId(fields[1]) || !IsStableId(fields[2]))
	{
		m_strStatus = "Valtan timeline pattern action row is invalid";
		return false;
	}

	if (!ParseNumber(fields[3], ordinal) || ordinal == 0u || !ParseNumber(fields[4], actionIndex) ||
		actionIndex == 0u || actionIndex > 8u)
	{
		m_strStatus = "Valtan timeline pattern action row is invalid";
		return false;
	}

	if (!IsStableId(fields[5]) || !ParseNumber(fields[6], action.iRepeat) || action.iRepeat == 0u ||
		action.iRepeat > 4u)
	{
		m_strStatus = "Valtan timeline pattern action row is invalid";
		return false;
	}

	const auto owner = m_ValtanTimelines.find(string(fields[1]));

	if (m_ValtanTimelines.end() == owner || owner->second.strTimelineId != fields[2] ||
		ordinal > owner->second.Rows.size())
	{
		m_strStatus = "Valtan timeline pattern action has no owner";
		return false;
	}

	VALTAN_TIMELINE_ROW& timelineRow = owner->second.Rows[ordinal - 1u];

	if ((0u != timelineRow.iOrdinal && timelineRow.iOrdinal != ordinal) ||
		(0u != timelineRow.iOrdinal && actionIndex > timelineRow.PatternActions.size()))
	{
		m_strStatus = "Valtan timeline pattern action has no occurrence owner";
		return false;
	}

	// 판단 2. 발생 행보다 액션이 먼저 도착하면 해당 인덱스까지 빈 슬롯을 마련한다. 그 자리에 패턴이나 반복 수가 이미 있으면 같은 인덱스의 중복 선언이다.
	if (timelineRow.PatternActions.size() < actionIndex)
	{
		timelineRow.PatternActions.resize(actionIndex);
	}

	VALTAN_TIMELINE_PATTERN_ACTION& slot = timelineRow.PatternActions[actionIndex - 1u];

	if (!slot.strPatternId.empty() || 0u != slot.iRepeat)
	{
		m_strStatus = "Duplicate Valtan timeline pattern action index";
		return false;
	}

	action.strPatternId = fields[5];
	slot = std::move(action);

	return true;
}

NS_END
