#include "EditorUndoHistory.h"
#include "../Build/Tool_Defines.h"

NS_BEGIN(EditorUndoHistoryContractsDetail)
// 실제 EditorUndoHistory.h를 포함한 작은 실행 파일이다. UI나 저장 파일 없이 값 이력의 계약만 확인한다.
static int checks = 0, failures = 0;
// 조건을 누적 채점하며 실패 label을 stderr로 남긴다. 첫 실패 뒤에도 나머지를 실행하고 main의 종료 코드로 전체 실패를 알린다.
// 호출 위치 · OwnerTransactions, BoundedHistory. 호출자가 준 조건을 검사하고 실패 결과를 하네스의 보고 경로에 남긴다.
static void Check(bool condition, const char* label)
{
	++checks;

	if (!condition)
	{
		++failures;
		cerr << "FAIL: " << label << '\n';
	}
}
// 편집 owner의 문서와 선택을 함께 snapshot으로 보관한다. saved는 별도 복사본이므로 Undo가 파일 저장 기준을 바꾸지 않아야 한다.
// 검사 코드의 OwnerTransactions에서 같은 값으로 묶이는 elements, selection를 이 형식으로 전달한다.
struct State
{
	// draft와 beforeRejected의 동등 비교에서 편집 거절 전후 상태의 모든 필드를 대조한다.
	bool operator==(const State&) const = default;
	vector<string> elements;
	string selection;
};
// 선택 이동만으로 새 Undo 항목을 만들지 않도록 문서 요소만 비교한다. 실제 복원 snapshot에는 선택도 포함된다.
// 호출자에게 돌려주는 결과는 a.elements == b.elements이다.
static bool SameDocument(const State& a, const State& b)
{
	return a.elements == b.elements;
}

template <typename STATE> static bool Apply_State(STATE& current, const STATE& next)
{
	current = next;
	return true;
}

template <class T> static bool Redo_State(Client::CEditorUndoHistory<T>& history, T& current)
{
	const auto* entry = history.Prepare_Redo();

	// 판단 1. 되감았던 값을 다시 적용할 수 있어야 redo 이력을 넘긴다. 문서 반영을 거절하면 이력 위치가 그대로라 같은 복원을 다시 시도할 수 있다.
	if (!entry || !Apply_State(current, entry->after))
	{
		return false;
	}

	history.Finish_Redo();

	return true;
}

template <class T> static bool Undo_State(Client::CEditorUndoHistory<T>& history, T& current)
{
	const auto* entry = history.Prepare_Undo();

	// 판단 1. 직전 문서로 복원하기 전에는 undo 항목을 꺼내지 않는다. 항목이 없거나 적용에 실패하면 현재 위치에서 멈춘다.
	if (!entry || !Apply_State(current, entry->before))
	{
		return false;
	}

	history.Finish_Undo();

	return true;
}

static bool Reject_StaleState(const State&)
{
	return false;
}

// 시퀀서와 이펙트 툴은 문서 복원에 성공했을 때만 이력을 옮긴다.
static void DirectRestore()
{
	Client::CEditorUndoHistory<int> history(2);

	Check(!history.Prepare_Undo() && !history.Prepare_Redo(), "empty history returns no entry");
	history.Begin(10);
	Check(!history.Prepare_Undo() && !history.Prepare_Redo(), "pending edit cannot move");
	Check(history.Commit(20, equal_to<int>{}), "direct edit recorded");

	const auto* entry = history.Prepare_Undo();

	Check(entry && entry->before == 10 && entry->after == 20, "undo has both endpoints");
	Check(history.Count_Undo() == 1 && !history.Can_Redo(), "rejected restore retains history");
	entry = history.Prepare_Undo();

	if (!entry)
	{
		Check(false, "rejected restore can be retried");
		return;
	}

	int draft = entry->before;
	history.Finish_Undo();
	Check(draft == 10 && history.Can_Redo() && !history.Can_Undo(), "finish undo moves one entry");

	entry = history.Prepare_Redo();
	Check(entry && entry->before == draft && entry->after == 20, "redo has both endpoints");

	// 판단 1. redo 항목이 준비된 경우에만 편집 사본에 이후 값을 복사하고 완료 처리한다. 복원 실패 뒤 다시 꺼낸 항목이 남아 있는지도 확인한다.
	if (entry)
	{
		draft = entry->after;
		history.Finish_Redo();
	}

	Check(draft == 20 && !history.Can_Redo() && history.Count_Undo() == 1, "direct redo restores draft");
}

// 삭제→Undo→Redo, 저장 기준의 독립성, owner의 복원 거절과 재시도, drag 묶음과 취소를 실제 값으로 확인한다.
// 호출 위치 · main. 검사 조건 중 !history.Can_Undo() && !history.Can_Redo()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void OwnerTransactions()
{
	Client::CEditorUndoHistory<State> history(3);
	State draft{{"plant", "water", "rock"}, "water"};
	State saved = draft;

	Check(!history.Can_Undo() && !history.Can_Redo(), "fresh history is empty");
	Check(!Undo_State(history, draft) && !Redo_State(history, draft), "empty navigation does not apply");

	history.Begin(draft);
	draft.elements.erase(draft.elements.begin() + 1);
	draft.selection = "rock";
	Check(history.Commit(draft, SameDocument), "delete records a transaction");
	Check(Undo_State(history, draft) && draft == saved, "undo restores deleted value and original selection");
	Check(
		Redo_State(history, draft) && draft.elements.size() == 2 && draft.selection == "rock",
		"redo restores deletion and resulting selection");
	saved = draft;
	Check(Undo_State(history, draft) && draft != saved, "save baseline does not suppress undo");
	Check(saved.elements.size() == 2 && saved.selection == "rock", "undo does not change saved baseline");
	Check(Redo_State(history, draft) && draft == saved, "redo to saved state is clean by owner comparison");

	// 이 거절 callback은 문서를 바꾸지 않는다. 외부 상태 보존은 owner 책임이며 history가 임의 부작용을 rollback하는 테스트가 아니다.
	const auto beforeRejected = draft;

	Check(!history.Undo(Reject_StaleState), "owner freshness rejection keeps history");
	Check(
		draft == beforeRejected && history.Count_Undo() == 1 && history.Count_Redo() == 0,
		"rejected undo preserves both stack counts and document");
	Check(Undo_State(history, draft), "rejected undo remains retryable");
	Check(!history.Redo(Reject_StaleState) && history.Count_Redo() == 1, "rejected redo remains retryable");

	// 선택만 바꾼 no-op commit은 기존 redo 분기를 유지해야 한다. 뒤의 실제 요소 추가는 그 분기를 폐기해야 한다.
	history.Begin(draft);
	draft.selection = "plant";
	Check(!history.Commit(draft, SameDocument) && history.Can_Redo(), "selection-only noop does not discard redo");
	history.Begin(draft);
	draft.elements.push_back("flower");
	history.Begin(draft);
	draft.elements.push_back("tree");
	Check(history.Is_Pending() && !history.Can_Undo() && !history.Can_Redo(), "unfinished gesture cannot navigate");
	Check(history.Commit(draft, SameDocument) && history.Count_Redo() == 0, "new edit invalidates redo branch");
	Check(
		Undo_State(history, draft) && draft.elements.size() == 3 && draft.selection == "plant",
		"one gesture restores first before snapshot");
	Check(Redo_State(history, draft) && draft.elements.size() == 5, "one gesture restores final after snapshot");

	history.Begin(draft);
	history.Cancel();
	Check(!history.Is_Pending() && history.Count_Undo() == 1, "cancel does not add history");
	history.Begin(draft);
	history.Clear();
	Check(
		!history.Is_Pending() && !history.Can_Undo() && !history.Can_Redo(),
		"new document clears pending and both stacks");
}

// 한도 2에 편집 다섯 번을 넣어 가장 최근 두 전이만 남는지 검사한다. 한도 0은 최소 1로 처리되는 계약이다.
// 호출 위치 · main. 검사 조건 중 history.Count_Undo() == 2가 참인지 확인해 이 경로의 회귀를 검출한다.
static void BoundedHistory()
{
	Client::CEditorUndoHistory<int> history(2);
	int value = 0;
	const equal_to<int> equal;

	// 판단 1. 이력 한도보다 많은 편집을 차례로 쌓아 가장 오래된 항목이 밀려난 뒤에도 최근 편집의 순서를 되돌릴 수 있는지 검사한다.
	for (int next = 1; next <= 5; ++next)
	{
		history.Begin(value);
		value = next;
		Check(history.Commit(value, equal), "bounded edit committed");
	}

	Check(history.Count_Undo() == 2, "capacity bounds retained transactions");
	Check(
		Undo_State(history, value) && value == 4 && Undo_State(history, value) && value == 3,
		"capacity retains latest contiguous undo range");
	Check(!Undo_State(history, value) && value == 3, "discarded oldest state is unreachable");
	Check(
		Redo_State(history, value) && value == 4 && Redo_State(history, value) && value == 5,
		"bounded range redo is ordered");
	Client::CEditorUndoHistory<int> minimum(0);
	minimum.Begin(1);
	Check(minimum.Commit(2, equal) && minimum.Count_Undo() == 1, "zero capacity clamps to one useful transaction");
}

static int restoreCalls = 0;

static bool Check_RestoreArguments(
	int expectedTarget, int expectedCurrent, const char* label, const int& target, const int& current)
{
	++restoreCalls;
	Check(target == expectedTarget && current == expectedCurrent, label);

	return true;
}

static bool Check_UndoArguments(const int& target, const int& current)
{
	return Check_RestoreArguments(10, 20, "undo passes before target and after expectation", target, current);
}

static bool Check_RedoArguments(const int& target, const int& current)
{
	return Check_RestoreArguments(20, 10, "redo passes after target and before expectation", target, current);
}

// 두 인자 callback의 순서를 확인한다. Undo는 before가 목적지, after가 기대 현재 값이고 Redo는 반대다.
// 호출 위치 · main. 검사 조건 중 restoreCalls == 2가 참인지 확인해 이 경로의 회귀를 검출한다.
static void ExpectedStateArguments()
{
	Client::CEditorUndoHistory<int> history;
	history.Begin(10);
	Check(history.Commit(20, equal_to<int>{}), "two-owner edit recorded");
	restoreCalls = 0;
	Check(history.Undo(Check_UndoArguments), "two-argument undo callback accepted");
	Check(history.Redo(Check_RedoArguments), "two-argument redo callback accepted");
	Check(restoreCalls == 2, "two-argument callback invoked once per restore");
}

// 지역 문서와 World를 함께 참조할 때, 다른 owner의 후속 편집을 옛 snapshot으로 덮지 않는지 검사한다.
// 검사 코드의 CrossOwnerConflict에서 같은 값으로 묶이는 document를 이 형식으로 전달한다.
struct Snapshot
{
	// equal 콜백과 충돌 전후 capture 비교에서 문서와 선택이 같은 스냅샷인지 검사한다.
	bool operator==(const Snapshot&) const = default;
	string document, world, selection;
};

static bool Apply_WorkbenchSnapshot(Snapshot& current, const Snapshot& target, const Snapshot& expected)
{
	// 판단 1. document는 항상, world는 이번 전이가 바꿀 때만 기대 현재 값과 비교한다. selection은 비교 없이 복원한다.
	// 두 검사를 모두 통과하기 전에 문서에 대입하지 않으므로 충돌 거절은 부분 복원을 남기지 않는다.
	if (current.document != expected.document)
	{
		return false;
	}

	const bool changesWorld = target.world != expected.world;

	if (changesWorld && current.world != expected.world)
	{
		return false;
	}

	current.document = target.document;

	if (changesWorld)
	{
		current.world = target.world;
	}

	current.selection = target.selection;

	return true;
}

static bool Redo_Snapshot(Client::CEditorUndoHistory<Snapshot>& history, Snapshot& current)
{
	const auto* entry = history.Prepare_Redo();

	// 판단 1. 현재 작업대가 이전 스냅숏과 맞아 이후 스냅숏을 적용한 경우에만 redo를 완료한다. 다른 편집 상태에 잘못 덮어쓴 진행을 성공으로 세지 않는다.
	if (!entry || !Apply_WorkbenchSnapshot(current, entry->after, entry->before))
	{
		return false;
	}

	history.Finish_Redo();

	return true;
}

static bool Undo_Snapshot(Client::CEditorUndoHistory<Snapshot>& history, Snapshot& current)
{
	const auto* entry = history.Prepare_Undo();

	// 판단 1. 작업대의 현재 상태에서 이전 스냅숏으로 돌아가는 데 성공해야 undo 항목을 이동한다. 복원 오류는 재시도할 위치에 남긴다.
	if (!entry || !Apply_WorkbenchSnapshot(current, entry->before, entry->after))
	{
		return false;
	}

	history.Finish_Undo();

	return true;
}

// 호출 위치 · main. 검사 조건 중 !Undo_Snapshot(history, draft)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void CrossOwnerConflict()
{
	Client::CEditorUndoHistory<Snapshot> history;
	Snapshot draft{"pattern.0", "A", "world.box"};
	auto& [document, world, selection] = draft;
	const equal_to<Snapshot> equal;

	history.Begin(draft);
	world = "B";
	Check(history.Commit(draft, equal), "workbench A to B world edit recorded");
	world = "C"; // history 밖의 독립 World 편집이 일어난 상황이다.
	history.Begin(draft);
	document = "pattern.1";
	selection = "effect.row";
	Check(history.Commit(draft, equal), "local edit after external world edit recorded");
	Check(
		Undo_Snapshot(history, draft) && document == "pattern.0" && world == "C" && selection == "world.box",
		"local-only undo preserves independently edited World C");

	// 옛 World 편집은 B를 기대하지만 현재 C이므로 실패해야 한다. 실패 뒤 전체 문서와 두 stack 위치를 모두 비교한다.
	const auto beforeConflict = draft;

	Check(!Undo_Snapshot(history, draft), "old world undo rejects expected B versus current C");
	Check(draft == beforeConflict, "cross-owner conflict preserves all documents and selection");
	Check(
		history.Count_Undo() == 1 && history.Count_Redo() == 1,
		"cross-owner conflict preserves both stack positions");
	Check(
		Redo_Snapshot(history, draft) && document == "pattern.1" && world == "C",
		"local-only redo remains usable after rejected world undo");
	Check(
		Undo_Snapshot(history, draft) && document == "pattern.0" && world == "C",
		"local-only undo remains retryable after cross-owner conflict");

	world = "B"; // 독립 owner가 기대 상태로 되돌린 뒤 같은 Undo를 재시도한다.
	Check(
		Undo_Snapshot(history, draft) && document == "pattern.0" && world == "A",
		"world undo retries once its actual expected state is restored");
	world = "C";

	const auto beforeRedoConflict = draft;

	Check(
		!Redo_Snapshot(history, draft) && draft == beforeRedoConflict,
		"world redo rejects expected A versus current C without partial restore");
	Check(history.Count_Undo() == 0 && history.Count_Redo() == 2, "rejected world redo preserves the whole redo chain");
	world = "A";
	Check(Redo_Snapshot(history, draft) && world == "B", "world redo retries after expected state is restored");
	Check(
		Redo_Snapshot(history, draft) && document == "pattern.1" && world == "B" && selection == "effect.row",
		"local-only redo never reapplies its historical unchanged World C snapshot");
}

static bool Apply_ModelState(int& current, bool reject, int next)
{
	return !reject && Apply_State(current, next);
}

static bool Redo_Model(Client::CEditorUndoHistory<int>& history, int& current, bool reject)
{
	const auto* entry = history.Prepare_Redo();

	// 판단 1. 모델이 이후 값 적용을 거절하면 redo를 끝내지 않는다. 참조 모델의 커서와 실제 이력의 위치를 같은 기준으로 비교할 수 있다.
	if (!entry || !Apply_ModelState(current, reject, entry->after))
	{
		return false;
	}

	history.Finish_Redo();

	return true;
}

static bool Undo_Model(Client::CEditorUndoHistory<int>& history, int& current, bool reject)
{
	const auto* entry = history.Prepare_Undo();

	// 판단 1. 모델이 이전 값을 받아들인 경우에만 undo를 완료한다. 실패한 변경이 이력 한 칸을 소비하지 않는지 검증한다.
	if (!entry || !Apply_ModelState(current, reject, entry->before))
	{
		return false;
	}

	history.Finish_Undo();

	return true;
}

// 호출 위치 · main. 검사 조건 중 actual == expected가 참인지 확인해 이 경로의 회귀를 검출한다.
static void ModelSequence()
{
	// 제품의 두 stack 대신 상태 배열과 cursor를 정답 모델로 쓴다. 혼합 조작마다 반환값·현재 값·이력 위치를 비교한다.
	constexpr size_t limit = 8;
	Client::CEditorUndoHistory<int> history(limit);
	vector<int> states{0};
	size_t cursor = 0;
	int current = 0;

	// 고정 seed라 실패 순서를 재현할 수 있다. 이 5,000회 표본을 모든 State 타입·예외·동시성에 대한 증명으로 해석하지 않는다.
	mt19937 random(20261005);

	// 판단 1. 편집·되돌리기·다시 실행을 섞어 매 단계 문서값과 두 스택의 크기를 참조 모델과 비교한다. 반환값만 같은 구현이 지나가지 않게 한다.
	for (int step = 0; step < 5000; ++step)
	{
		const auto operation = random() % 7;
		const bool reject = random() % 5 == 0;

		if (operation < 3)
		{
			const int next = operation == 0 ? current : static_cast<int>(random() % 10000);
			const bool changed = next != current;
			history.Begin(current);
			current = next;
			Check(history.Commit(current, equal_to<int>{}) == changed, "model commit result");

			if (changed)
			{
				// 새 편집은 정답 모델에서도 cursor 뒤의 미래 상태를 버리고 다음 값을 붙인다. 유지할 상태 수는 전이 한도+1이다.
				states.resize(cursor + 1);
				states.push_back(next);
				++cursor;

				if (states.size() > limit + 1)
				{
					states.erase(states.begin());
					--cursor;
				}
			}
		}
		else if (operation < 5)
		{
			const bool expected = cursor > 0 && !reject;
			const bool actual = Undo_Model(history, current, reject);

			if (expected)
			{
				--cursor;
			}

			Check(actual == expected, "model undo result");
		}
		else
		{
			const bool expected = cursor + 1 < states.size() && !reject;
			const bool actual = Redo_Model(history, current, reject);

			if (expected)
			{
				++cursor;
			}

			Check(actual == expected, "model redo result");
		}

		// 결과 bool만 맞는 구현도 문서 값이나 stack 위치가 틀릴 수 있으므로 세 결과를 따로 대조한다.
		Check(current == states[cursor], "model restored value");
		Check(
			history.Count_Undo() == cursor && history.Count_Redo() == states.size() - cursor - 1,
			"model history position");
	}
}
NS_END
using namespace EditorUndoHistoryContractsDetail; // namespace

// 직접 복원 경로와 기존 이력 검사를 실행한다. 출력은 개별 Check 호출 수이며 실패가 하나라도 있으면 runner가 감지할 종료 코드 1을 반환한다.
// 명령줄에서 프로그램을 시작할 때 CRT가 호출하며 실행 결과를 종료 코드로 돌려준다.
int main()
{
	DirectRestore();
	OwnerTransactions();
	BoundedHistory();
	ExpectedStateArguments();
	CrossOwnerConflict();
	ModelSequence();
	cout << "EditorUndoHistory: " << checks << " checks, " << failures << " failures\n";

	return failures ? 1 : 0;
}
