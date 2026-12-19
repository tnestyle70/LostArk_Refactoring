#include "../../Build/Tool_Defines.h"

// Storage doubles test the extracted production selection operation and rollback.
// The Balance source topology validator and physical Save have separate checks.

using bool_t = bool;
NS_BEGIN(Client)
// 이 하네스가 사용하는 VALTAN_CLIP_OCCURRENCE_VIEW의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct VALTAN_CLIP_OCCURRENCE_VIEW
{
	// 단계의 클립 목록을 비교할 때 occurrence 하나에 보관한 값을 대조한다.
	bool operator==(const VALTAN_CLIP_OCCURRENCE_VIEW&) const = default;
	string strClipOccurrenceId;
	uint32_t iSourceStartMs = 0, iPlayMs = 500;
};
// 검사 코드의 fixture에서 같은 값으로 묶이는 strStageId, iDurationMs, ClipOccurrences를 이 형식으로 전달한다.
struct VALTAN_STAGE_VIEW
{
	// 단계 목록을 가진 패턴을 비교할 때 해당 단계의 클립을 포함해 저장 필드가 같은지 검사한다.
	bool operator==(const VALTAN_STAGE_VIEW&) const = default;
	string strStageId, strActionId;
	uint32_t iDurationMs = 1000;
	vector<VALTAN_CLIP_OCCURRENCE_VIEW> ClipOccurrences;
	vector<string> ProductCues, SoundCues, ColliderCues, ShakeCues;
};
// 검사 코드의 fixture에서 같은 값으로 묶이는 strPatternId, bManualServerTest, Stages를 이 형식으로 전달한다.
struct VALTAN_PATTERN_VIEW
{
	// 순서 편집 실패 전후 패턴 사본을 기준으로 단계 배열까지 같은지 확인할 수 있게 한다.
	bool operator==(const VALTAN_PATTERN_VIEW&) const = default;
	string strPatternId = "fixture";
	bool bManualServerTest = true;
	vector<VALTAN_STAGE_VIEW> Stages;
};
// 이 하네스가 사용하는 CAnimation_Tool의 테스트 동작을 묶는다. Is_ValtanCompositionPatternTransactionActive에서 접근할 수 있다.
struct CAnimation_Tool
{
	// 호출자에게 blocked 값을 돌려준다.
	bool Is_ValtanCompositionPatternTransactionActive() const
	{
		return blocked;
	}
	bool blocked = false;
};
// 이 하네스가 사용하는 CBalanceTool의 테스트 동작을 묶는다. Is_ValtanSaveJobBlockingAuthoring, Is_ServerRuntimeSetPublishRunning에서 접근할 수 있다.
struct CBalanceTool
{
	// 호출자에게 blocked 값을 돌려준다.
	bool Is_ValtanSaveJobBlockingAuthoring() const
	{
		return blocked;
	}
	// 호출자에게 publishRunning 값을 돌려준다.
	bool Is_ServerRuntimeSetPublishRunning() const
	{
		return publishRunning;
	}
	// 호출자에게 dirty 값을 돌려준다.
	bool Is_ValtanDraftDirty() const
	{
		return dirty;
	}
	// 격리된 작업대가 보관하는 패턴 사본을 출력 매개변수에 채워 후속 편집 단계에 전달한다.
	bool Get_ValtanPatternDraft(const string& id, VALTAN_PATTERN_VIEW& output, string& status) const
	{
		if (id != pattern.strPatternId)
		{
			status = "Pattern absent";
			return false;
		}

		output = pattern;

		return true;
	}
	// 이 단계에서 pattern.Stages에서 대상 원소를 제거한다.
	bool Move_ValtanManualStage(
		const string& patternId, const string& id, const string& anchor, const bool beforeAnchor, string& status)
	{
		++moveCalls;

		// 판단 1. 지정한 이동 호출에서만 실패시켜 두 번째 소유자의 거절을 재현한다. 첫 번째 소유자만 이동한 상태가 남는지 확인할 근거다.
		if (moveCalls == failMoveCall)
		{
			status = "Injected second-owner failure";
			return false;
		}

		if (patternId != pattern.strPatternId || id == anchor)
		{
			return false;
		}

		auto source = std::find_if(
			pattern.Stages.begin(),
			pattern.Stages.end(),
			[&](const auto& row)
			{
				return row.strStageId == id;
			});

		if (source == pattern.Stages.end())
		{
			return false;
		}

		auto moved = *source;
		pattern.Stages.erase(source);

		auto target = std::find_if(
			pattern.Stages.begin(),
			pattern.Stages.end(),
			[&](const auto& row)
			{
				return row.strStageId == anchor;
			});

		if (target == pattern.Stages.end())
		{
			return false;
		}

		if (!beforeAnchor)
		{
			++target;
		}

		pattern.Stages.insert(target, moved);
		dirty = true;
		++generation;

		return true;
	}
	// 테스트 사본의 이전 상태를 보관한 뒤 전달받은 편집을 실행한다. 편집이 거절되면 보관했던 값을 복원한다.
	bool Apply_ValtanCompositionDraftTransaction(const function<bool(string&)>& operation, string& status)
	{
		++transactions;

		auto baseline = pattern;
		auto oldDirty = dirty;
		auto oldGeneration = generation;

		if (operation(status))
		{
			return true;
		}

		pattern = baseline;
		dirty = oldDirty;
		generation = oldGeneration;

		return false;
	}
	VALTAN_PATTERN_VIEW pattern;
	bool blocked = false, publishRunning = false, dirty = false;
	unsigned generation = 0, moveCalls = 0, failMoveCall = 0, transactions = 0;
};
class CValtanActionWorkbench
{
public:
	enum class DETAIL_OWNER
	{
		NONE,
		GAMEPLAY_STAGE,
		ANIMATION,
		EFFECT,
		SOUND
	};
	// 이 하네스가 사용하는 TIMELINE_SELECTION의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
	struct TIMELINE_SELECTION
	{
		// 순서 편집에서 선택 상태의 사본을 비교할 때 타임라인의 선택 필드를 함께 대조한다.
		bool operator==(const TIMELINE_SELECTION&) const = default;
		string strPatternId, strStageId, strStableId;
		DETAIL_OWNER eOwner = DETAIL_OWNER::NONE;
	};
	// 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 호출 횟수를 세어 편집 완료 경계를 검증한다.
	void Invalidate_EffectivePatternCache()
	{
		++effectiveInvalidations;
	}
	// 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 호출 횟수를 세어 편집 완료 경계를 검증한다.
	void Invalidate_TimelineCache()
	{
		++timelineInvalidations;
	}
	// 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 호출 횟수를 세어 편집 완료 경계를 검증한다.
	void Refresh_PatternLocalPreviewAfterMutation(const VALTAN_PATTERN_VIEW*, string&)
	{
		++previewRefreshes;
	}
	bool Stage_ReorderedTimelineStages(
		const VALTAN_PATTERN_VIEW&, const set<string>&, int32_t, VALTAN_PATTERN_VIEW&, string&);
	bool_t Reorder_SelectedStages(const VALTAN_PATTERN_VIEW&, const int32_t, string&);
	CBalanceTool* m_pBalanceTool = nullptr;
	CAnimation_Tool* m_pAnimationTool = nullptr;
	int m_eAdmission = 1;
	vector<TIMELINE_SELECTION> m_TimelineSelection;
	string m_strSelectedPatternId = "fixture", m_strSelectedStageId, m_strSelectedStableId,
		   m_strEffectEditIdentity = "old-effect";
	DETAIL_OWNER m_eDetailOwner = DETAIL_OWNER::NONE;
	vector<int> m_BossPatternOutcomeOverrides = {1};
	unsigned m_iBossPatternRouteGeneration = 3, effectiveInvalidations = 0, timelineInvalidations = 0,
			 previewRefreshes = 0;
	bool m_bAuthoringDraftDirty = false;
};
NS_END
using namespace Client;
// 호출자에게 돌려주는 결과는 admission != 0이다.
bool Can_MutateValtanView(int admission)
{
	return admission != 0;
}
// @PRODUCTION_STAGE_REORDER@

unsigned checks = 0;
// 호출 위치 · main. 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
void check(bool value, const string& text)
{
	++checks;

	if (!value)
	{
		throw runtime_error(text);
	}
}
using Owner = CValtanActionWorkbench::DETAIL_OWNER;
using Key = CValtanActionWorkbench::TIMELINE_SELECTION;
// 호출 위치 · TestCase, main. 이 단계에서 pattern.Stages의 끝에 원소를 추가한다.
VALTAN_PATTERN_VIEW fixture()
{
	VALTAN_PATTERN_VIEW pattern;

	for (const auto id : {"A", "B", "C", "D", "E", "F"})
	{
		VALTAN_STAGE_VIEW row;
		row.strStageId = id;
		row.strActionId = string("action-") + id;
		row.iDurationMs = 500 + static_cast<uint32_t>(pattern.Stages.size()) * 733;
		row.ClipOccurrences = {{string(id) + "-clip", 43, 411}, {string(id) + "-clip2", 77, 100}};
		row.ProductCues = {string(id) + "-effect"};
		row.SoundCues = {string(id) + "-sound"};
		row.ColliderCues = {string(id) + "-collider"};
		row.ShakeCues = {string(id) + "-shake"};
		pattern.Stages.push_back(row);
	}

	return pattern;
}
// 호출 위치 · main. 호출자에게 돌려주는 결과는 text이다.
string order(const VALTAN_PATTERN_VIEW& pattern)
{
	string text;

	for (const auto& row : pattern.Stages)
	{
		text += row.strStageId;
	}

	return text;
}
// 호출 위치 · main.
Key stage(const string& id)
{
	return {"fixture", id, id, Owner::GAMEPLAY_STAGE};
}
// 호출 위치 · main.
Key animation(const string& id)
{
	return {"fixture", id, id + "-clip", Owner::ANIMATION};
}
// 검사 코드의 main에서 같은 값으로 묶이는 balance, animationTool, ui를 이 형식으로 전달한다.
struct TestCase
{
	// 호출자에게 돌려주는 결과는 ui.Reorder_SelectedStages(snapshot, direction, status)이다.
	bool move(int direction, string& status)
	{
		const auto snapshot = balance.pattern;

		return ui.Reorder_SelectedStages(snapshot, direction, status);
	}
	CBalanceTool balance;
	CAnimation_Tool animationTool;
	CValtanActionWorkbench ui;

public:
	// 검사에 쓸 패턴 사본을 만들고 작업대에 테스트용 균형·애니메이션 도구를 연결한다.
	TestCase()
	{
		balance.pattern = fixture();
		ui.m_pBalanceTool = &balance;
		ui.m_pAnimationTool = &animationTool;
	}
};
// CRT가 시작하는 이 하네스의 진입점이다. 검사 결과를 호출한 프로세스에 종료 코드로 돌려준다.
int main()
{
	try
	{
		string status;
		TestCase mixed;
		const auto baseline = mixed.balance.pattern;
		mixed.ui
			.m_TimelineSelection = {stage("A"), animation("A"), stage("B"), animation("B"), stage("C"), animation("C")};

		const auto mixedSelection = mixed.ui.m_TimelineSelection;

		check(mixed.move(1, status), status);
		check(
			order(mixed.balance.pattern) == "DABCEF",
			"Three selected Stage/Animation pairs move right by one neighbour");
		check(mixed.balance.moveCalls == 3, "Child selection does not move its owning Stage twice");
		check(mixed.balance.transactions == 1, "One transaction owns the three-Stage move");
		check(mixed.ui.m_TimelineSelection == mixedSelection, "Stable mixed selection survives move");

		// 판단 1. 원본의 모든 단계 ID를 결과 문서에서 다시 찾아 비교한다. 재정렬이 의도한 단계 외의 내용을 잃거나 다른 행에 붙이는 경우를 검출한다.
		for (const auto& row : baseline.Stages)
		{
			const auto found = std::find_if(
				mixed.balance.pattern.Stages.begin(),
				mixed.balance.pattern.Stages.end(),
				[&](const auto& item)
				{
					return item.strStageId == row.strStageId;
				});

			check(
				found != mixed.balance.pattern.Stages.end() && *found == row,
				"Every moved and neighbouring Stage retains clips, cues, durations and IDs");
		}

		check(
			mixed.move(-1, status) && mixed.balance.pattern == baseline,
			"Earlier reverses the adjacent move exactly");
		check(mixed.ui.previewRefreshes == 2, "Preview refreshes once for each committed move");
		check(mixed.ui.m_bAuthoringDraftDirty, "Success marks authoring dirty");

		TestCase clips;
		clips.ui.m_TimelineSelection = {animation("B"), animation("C"), {"fixture", "B", "B-clip2", Owner::ANIMATION}};
		check(
			clips.move(1, status) && order(clips.balance.pattern) == "ADBCEF",
			"Animation-only selection moves deduplicated owning Stages");
		check(clips.balance.moveCalls == 2, "Multiple clips in one Stage count once");

		TestCase sparse;
		sparse.ui.m_TimelineSelection = {stage("B"), animation("D")};
		check(
			sparse.move(1, status) && order(sparse.balance.pattern) == "ACBEDF",
			"Noncontiguous runs each cross one neighbour");
		check(
			sparse.move(-1, status) && order(sparse.balance.pattern) == "ABCDEF",
			"Noncontiguous runs retain their separation after reverse");

		for (const auto& edge : vector<pair<Key, int>>{{stage("A"), -1}, {animation("F"), 1}})
		{
			TestCase value;
			value.ui.m_TimelineSelection = {edge.first};
			check(
				!value.move(edge.second, status) && value.balance.pattern == fixture(),
				"Edge operation preserves all Stage contents");
			check(
				!value.balance.dirty && value.balance.generation == 0 && value.ui.previewRefreshes == 0,
				"Edge does not dirty or refresh");
		}

		TestCase all;

		for (const auto& row : all.balance.pattern.Stages)
		{
			all.ui.m_TimelineSelection.push_back(stage(row.strStageId));
		}

		check(
			!all.move(1, status) && order(all.balance.pattern) == "ABCDEF",
			"All-Stage selection has no later neighbour");
		TestCase zero;
		zero.ui.m_TimelineSelection = {stage("B")};
		check(!zero.move(0, status) && zero.balance.generation == 0, "Zero direction leaves draft unchanged");

		for (const auto& bad : vector<Key>{
				 {"fixture", "B", "absent-clip", Owner::ANIMATION},
				 {"other-pattern", "B", "B", Owner::GAMEPLAY_STAGE},
				 {"fixture", "missing-stage", "missing-stage", Owner::GAMEPLAY_STAGE},
				 {"fixture", "B", "B-effect", Owner::EFFECT}})
		{
			TestCase value;
			value.ui.m_TimelineSelection = {stage("C"), bad};

			const auto selected = value.ui.m_TimelineSelection;

			check(
				!value.move(1, status) && value.balance.pattern == fixture(),
				"Stale, foreign or unsupported box rejects before partial move");
			check(
				value.ui.m_TimelineSelection == selected && value.balance.generation == 0,
				"Rejected selection is preserved");
		}

		TestCase failure;
		failure.ui.m_TimelineSelection = {stage("B"), animation("C"), stage("D")};
		failure.balance.failMoveCall = 2;

		const auto beforeSelection = failure.ui.m_TimelineSelection;

		check(
			!failure.move(1, status) && failure.balance.moveCalls == 2,
			"Late owner failure occurs after first accepted move");
		check(
			failure.balance.pattern == fixture() && failure.balance.generation == 0 && !failure.balance.dirty,
			"Late failure rolls back complete draft and generation");
		check(
			failure.ui.m_TimelineSelection == beforeSelection && failure.ui.previewRefreshes == 0 &&
				failure.ui.m_iBossPatternRouteGeneration == 3 && failure.ui.m_strEffectEditIdentity == "old-effect",
			"Late failure preserves selection and preview/cache metadata");

		TestCase focus;
		focus.ui.m_strSelectedStageId = "C";
		focus.ui.m_strSelectedStableId = "C-clip";
		focus.ui.m_eDetailOwner = Owner::ANIMATION;
		check(
			focus.move(-1, status) && order(focus.balance.pattern) == "ACBDEF",
			"Single focused Animation without vector selection moves owner Stage");
		TestCase focusedStage;
		focusedStage.ui.m_strSelectedStageId = "C";
		focusedStage.ui.m_strSelectedStableId = "C";
		focusedStage.ui.m_eDetailOwner = Owner::GAMEPLAY_STAGE;
		check(
			focusedStage.move(1, status) && order(focusedStage.balance.pattern) == "ABDCEF",
			"Single focused Stage without vector selection moves one neighbour");
		TestCase none;

		check(!none.move(1, status) && none.balance.generation == 0, "No selection leaves draft unchanged");
		TestCase save;
		save.ui.m_TimelineSelection = {stage("B")};
		save.balance.blocked = true;
		check(!save.move(1, status) && save.balance.generation == 0, "Active save blocks mutation");
		TestCase published;
		published.ui.m_TimelineSelection = {stage("B")};
		published.balance.publishRunning = true;
		check(!published.move(1, status) && published.balance.generation == 0, "Active publish blocks mutation");
		TestCase readonly;
		readonly.ui.m_TimelineSelection = {stage("B")};
		readonly.ui.m_eAdmission = 0;
		check(!readonly.move(1, status) && readonly.balance.generation == 0, "Read-only admission preserves source");
		TestCase canonical;
		canonical.ui.m_TimelineSelection = {stage("B")};
		canonical.balance.pattern.bManualServerTest = false;
		check(
			!canonical.move(1, status) && canonical.balance.generation == 0,
			"Canonical gameplay topology remains protected");
		cout << checks << " stage reorder checks passed\n";
	}
	catch (const exception& error)
	{
		cerr << "After " << checks << " checks: " << error.what() << '\n';
		return 1;
	}
}
