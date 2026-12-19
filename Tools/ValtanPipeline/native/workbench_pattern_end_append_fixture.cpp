#include "../../Build/Tool_Defines.h"

// Actual Workbench routing, deterministic source owners. Native clip cut validation
// and physical persistence are covered separately by sequence/source tests.

using bool_t = bool;
NS_BEGIN(Client)
// 이 하네스가 사용하는 VALTAN_CLIP_OCCURRENCE_VIEW의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct VALTAN_CLIP_OCCURRENCE_VIEW
{
	string strClipOccurrenceId;
	uint32_t playMs = 411;
	bool loop = false;
	bool operator==(const VALTAN_CLIP_OCCURRENCE_VIEW&) const = default;
};
// 이 하네스가 사용하는 VALTAN_STAGE_VIEW의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct VALTAN_STAGE_VIEW
{
	string strStageId, strActionId;
	uint32_t iDurationMs = 1000;
	vector<VALTAN_CLIP_OCCURRENCE_VIEW> ClipOccurrences;
	bool operator==(const VALTAN_STAGE_VIEW&) const = default;
};
// 이 하네스가 사용하는 VALTAN_PATTERN_VIEW의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
struct VALTAN_PATTERN_VIEW
{
	string strPatternId = "fixture";
	bool bManualServerTest = true;
	vector<VALTAN_STAGE_VIEW> Stages;
	bool operator==(const VALTAN_PATTERN_VIEW&) const = default;
};
// 검사 코드의 main에서 같은 값으로 묶이는 strTargetAssetName, iDurationMs를 이 형식으로 전달한다.
struct COMPOSITION_ANIMATION_RESOURCE
{
	string strTargetAssetName = "Valtan", strModelAssetId = "Character/Valtan.model",
		   strSourceAssetId = "Character/Valtan.anim", strRuntimeClip = "clip";
	uint32_t iDurationMs = 500;
};
// 이 하네스가 사용하는 CAnimation_Tool의 테스트 동작을 묶는다. Is_ValtanCompositionPatternTransactionActive에서 접근할 수 있다.
struct CAnimation_Tool
{
	bool blocked = false; /* Is_ValtanCompositionPatternTransactionActive · 호출자에게 blocked 값을 돌려준다. */
	bool Is_ValtanCompositionPatternTransactionActive() const
	{
		return blocked;
	}
};
// 이 하네스가 사용하는 CBalanceTool의 테스트 동작을 묶는다. Is_ValtanSaveJobBlockingAuthoring, Is_ServerRuntimeSetPublishRunning에서 접근할 수 있다.
struct CBalanceTool
{
	VALTAN_PATTERN_VIEW pattern;
	bool blocked = false, publishing = false, dirty = false, failInsert = false;
	unsigned generation = 0, transactions = 0, appends = 0;
	mutable string lastCanStage;
	// 호출자에게 blocked 값을 돌려준다.
	bool Is_ValtanSaveJobBlockingAuthoring() const
	{
		return blocked;
	} /* Is_ServerRuntimeSetPublishRunning · 호출자에게 publishing 값을 돌려준다. */
	bool Is_ServerRuntimeSetPublishRunning() const
	{
		return publishing;
	}
	// 호출자에게 dirty 값을 돌려준다.
	bool Is_ValtanDraftDirty() const
	{
		return dirty;
	} /* Get_ValtanDraftGeneration · 호출자에게 generation 값을 돌려준다. */
	unsigned Get_ValtanDraftGeneration() const
	{
		return generation;
	}
	// 하네스의 저작 리비전과 변경 여부를 출력해 호출자가 편집 상태를 비교할 수 있게 한다.
	bool Get_ValtanAuthoringState(string& revision, bool& changed, string&) const
	{
		revision = "authoring";
		changed = dirty;

		return true;
	}
	// 격리된 테스트가 사용하는 고정 원본 리비전을 출력한다.
	bool Get_ValtanCanonicalSourceRevision(string& revision, string&) const
	{
		revision = "canonical";
		return true;
	}
	// 격리된 작업대가 보관하는 패턴 사본을 출력 매개변수에 채워 후속 편집 단계에 전달한다.
	bool Get_ValtanPatternDraft(const string& id, VALTAN_PATTERN_VIEW& output, string&) const
	{
		if (id != pattern.strPatternId)
		{
			return false;
		}

		output = pattern;

		return true;
	}
	// 호출자에게 돌려주는 결과는 id==pattern.strPatternId&&pattern.bManualServerTest이다.
	bool Can_Edit_ValtanManualStageTopology(const string& id, string&) const
	{
		return id == pattern.strPatternId && pattern.bManualServerTest;
	}
	// 호출 위치 · Append_ValtanAnimationClip. 이 단계에서 pattern.Stages에 원소를 삽입한다.
	bool Insert_ValtanManualStageAfter(
		const string& patternId,
		const string& anchor,
		const string& id,
		const string& action,
		const string&,
		uint32_t duration,
		string& status)
	{
		if (failInsert || pattern.Stages.size() >= 64)
		{
			status = "stage limit/owner failure";
			return false;
		}

		auto at = std::find_if(
			pattern.Stages.begin(),
			pattern.Stages.end(),
			[&](const auto& row)
			{
				return row.strStageId == anchor;
			});

		if (patternId != pattern.strPatternId || at == pattern.Stages.end())
		{
			return false;
		}

		pattern.Stages.insert(at + 1, {id, action, duration, {}});
		dirty = true;
		++generation;

		return true;
	}
	// 호출 위치 · Append_ValtanAnimationClip.
	bool Can_AppendValtanAnimationClip(
		const string& patternId, const string& stageId, const string&, uint32_t duration, bool asNewStage, string&)
		const
	{
		lastCanStage = stageId;
		return !blocked && !publishing && pattern.Stages.size() < 64 && patternId == pattern.strPatternId &&
			   stageId == pattern.Stages.back().strStageId && asNewStage == pattern.bManualServerTest && duration > 0 &&
			   (asNewStage || std::none_of(
								  pattern.Stages.back().ClipOccurrences.begin(),
								  pattern.Stages.back().ClipOccurrences.end(),
								  [](const auto& row)
								  {
									  return row.loop || row.playMs == 0;
								  }));
	}
	// 추가 허용 조건을 먼저 확인한 뒤 테스트 패턴의 스테이지와 클립 목록에 결과를 반영한다.
	bool Append_ValtanAnimationClip(
		const string& patternId,
		const string& stageId,
		const string&,
		uint32_t duration,
		bool asNewStage,
		VALTAN_PATTERN_VIEW& output,
		string& newStage,
		string& occurrence,
		string& status)
	{
		// 판단 1. 현 단계에 붙이거나 새 단계로 추가해도 되는지를 먼저 판정한다. 거절된 애니메이션 추가로 다음 단계 ID나 추가 횟수가 바뀌지 않는다.
		if (!Can_AppendValtanAnimationClip(patternId, stageId, "clip", duration, asNewStage, status))
		{
			return false;
		}

		newStage = asNewStage ? "RAW_" + to_string(++appends) : stageId;
		occurrence = newStage + "-clip-added";

		if (asNewStage && !Insert_ValtanManualStageAfter(
							  patternId,
							  stageId,
							  newStage,
							  newStage + "-action",
							  "ACTIVE",
							  duration,
							  status))
		{
			return false;
		}

		if (!asNewStage)
		{
			pattern.Stages.back().iDurationMs += duration;
			dirty = true;
			++generation;
		}

		pattern.Stages.back().ClipOccurrences.push_back({occurrence, duration, false});
		output = pattern;

		return true;
	}
	// 테스트 사본의 이전 상태를 보관한 뒤 전달받은 편집을 실행한다. 편집이 거절되면 보관했던 값을 복원한다.
	bool Apply_ValtanCompositionDraftTransaction(const function<bool(string&)>& operation, string& status)
	{
		++transactions;

		auto baseline = pattern;
		const auto oldDirty = dirty;
		const auto oldGeneration = generation;

		if (operation(status))
		{
			return true;
		}

		pattern = baseline;
		dirty = oldDirty;
		generation = oldGeneration;

		return false;
	}
};
class CValtanActionWorkbench
{
public:
	enum class DETAIL_OWNER
	{
		NONE,
		GAMEPLAY_STAGE,
		ANIMATION
	};
	// 이 하네스가 사용하는 TIMELINE_SELECTION의 테스트 동작을 묶는다. operator==에서 접근할 수 있다.
	struct TIMELINE_SELECTION
	{
		string strPatternId, strStageId, strStableId;
		DETAIL_OWNER eOwner = DETAIL_OWNER::NONE;
		bool operator==(const TIMELINE_SELECTION&) const = default;
	};
	// 이 테스트가 제품 타입 대신 구성하는 PENDING_RESOURCE_APPEND 값이다. Resource, bAsNewStage, strPatternId 필드가 시나리오의 입력 상태를 보관한다.
	struct PENDING_RESOURCE_APPEND
	{
		COMPOSITION_ANIMATION_RESOURCE Resource;
		bool bAsNewStage = false;
		string strPatternId, strStageId;
	};
	// 이 테스트가 제품 타입 대신 구성하는 Sequence 값이다. strStableId, Clips 필드가 시나리오의 입력 상태를 보관한다.
	struct Sequence
	{
		string strStableId = "sequence";
		vector<unsigned> Clips = {600, 700, 800};
	};
	CBalanceTool* m_pBalanceTool = nullptr;
	CAnimation_Tool* m_pAnimationTool = nullptr;
	int m_eAdmission = 1;
	struct
	{
		vector<Sequence> sequences = {Sequence{}};
		string selectedStableId = "sequence";
	} m_AnimationPanel;
	string m_strSelectedPatternId = "fixture", m_strSelectedStageId = "A", m_strSelectedStableId = "A", m_strStatus,
		   m_strEffectEditIdentity = "prior";
	string m_strPinnedAuthoringSourceRevision = "authoring", m_strPinnedCanonicalSourceRevision = "canonical";
	DETAIL_OWNER m_eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
	vector<TIMELINE_SELECTION> m_TimelineSelection = {{"fixture", "A", "A", DETAIL_OWNER::GAMEPLAY_STAGE}};
	vector<int> m_BossPatternOutcomeOverrides = {1};
	unsigned m_iBossPatternRouteGeneration = 1, refreshes = 0;
	bool m_bAuthoringDraftDirty = false, m_bWorkbenchFrameActive = false, failSequence = false;
	// 실제 HISTORY_SCOPE가 독립 명령을 한 Undo 경계로 닫는지 기록한다.
	struct HISTORY_SCOPE;
	bool m_FrameHistoryBefore = false;
	struct
	{ /* Is_Pending · 이 격리용 대역은 호출 시 false를 고정 반환한다. 테스트가 이 의존성의 결과를 제어할 때 사용한다. */
		bool Is_Pending() const
		{
			return false;
		}
	} m_EditHistory;
	unsigned historyStarts = 0, historyFinishes = 0;
	// 하네스가 편집 기록 시작 호출 횟수를 세어 이후 기대값과 비교할 수 있게 한다.
	void Begin_EditHistory()
	{
		++historyStarts;
	}
	// 하네스가 편집 기록 종료 호출 횟수를 세어 시작·종료가 짝을 이루는지 검사한다.
	void Finish_EditHistory(bool)
	{
		++historyFinishes;
	}
	optional<PENDING_RESOURCE_APPEND> m_PendingResourceAppend;
	VALTAN_PATTERN_VIEW m_EffectivePatternCache;
	string m_strEffectivePatternCachePatternId, m_strEffectivePatternCacheCanonicalRevision;
	unsigned m_iEffectivePatternCacheDraftGeneration = 0;
	bool m_bEffectivePatternCacheReady = false, m_bCompositionResourceDraftReady = false;
	// 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 캐시 생성이나 화면 갱신은 수행하지 않는다.
	void Invalidate_EffectivePatternCache()
	{
	} /* Invalidate_TimelineCache · 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 캐시 생성이나 화면 갱신은 수행하지 않는다. */
	void Invalidate_TimelineCache()
	{
	}
	// 이 테스트에서 제품의 후속 갱신 요청을 받는 자리다. 호출 횟수를 세어 편집 완료 경계를 검증한다.
	void Refresh_PatternLocalPreviewAfterMutation(const VALTAN_PATTERN_VIEW*, string&)
	{
		++refreshes;
	}
	// 이 단계에서 added.ClipOccurrences의 끝에 원소를 추가한다.
	bool Apply_SelectedSequenceToStage(const VALTAN_PATTERN_VIEW&, const VALTAN_STAGE_VIEW& stage, bool append)
	{
		// 판단 1. 클립 시퀀스 검증 실패를 입력으로 제공해 앞선 편집이 성공한 뒤 마지막 단계가 실패할 때 전체 명령의 결과를 확인한다.
		if (failSequence)
		{
			m_strStatus = "native clip validation failure";
			return false;
		}

		if (!append)
		{
			throw runtime_error("Sequence must append");
		}

		if (std::any_of(
				stage.ClipOccurrences.begin(),
				stage.ClipOccurrences.end(),
				[](const auto& row)
				{
					return row.loop || row.playMs == 0;
				}))
		{
			m_strStatus = "Unbounded final clip";
			return false;
		}

		auto& added = m_pBalanceTool->pattern.Stages.back();
		added.iDurationMs = 0;

		for (const auto& clip : added.ClipOccurrences)
		{
			added.iDurationMs += clip.playMs;
		}

		for (const auto duration : m_AnimationPanel.sequences.front().Clips)
		{
			added.ClipOccurrences.push_back(
				{stage.strStageId + "-clip" + to_string(added.ClipOccurrences.size()), duration, false});
			added.iDurationMs += duration;
		}

		m_strSelectedStableId = added.ClipOccurrences.front().strClipOccurrenceId;
		m_eDetailOwner = DETAIL_OWNER::ANIMATION;
		++m_pBalanceTool->generation;

		return true;
	}
	bool_t Append_SelectedSequenceToPattern(const VALTAN_PATTERN_VIEW&);
	bool Can_AppendCompositionAnimationResource(const COMPOSITION_ANIMATION_RESOURCE&, bool, string&) const;
	bool Append_CompositionAnimationResource(const COMPOSITION_ANIMATION_RESOURCE&, bool, string&);
	bool Apply_CompositionResourceAppend(const PENDING_RESOURCE_APPEND&, string&);
};
NS_END
using namespace Client;
// 호출자에게 돌려주는 결과는 admission!=0이다.
bool Can_MutateValtanView(int admission)
{
	return admission != 0;
}
// 미리보기 자산 이름·모델 ID·애니메이션 세트 ID를 묶어 검사 코드가 사용할 리소스를 식별한다.
struct PreviewAsset
{
	const char* pAssetName;
	const char* pModelAssetId;
	const char* pAnimationSetAssetId;
};
constexpr array<PreviewAsset, 1> ANIMATION_PREVIEW_ASSETS = {
	PreviewAsset{"Valtan", "Character/Valtan.model", "Character/Valtan.anim"}};
// @HISTORY_SCOPE@
// @SEQUENCE_END@
// @RAW_CAN@
// @RAW_APPEND@
// @RAW_APPLY@
unsigned checks = 0; /* check · 호출 위치 · main. 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다. */
void check(bool ok, const string& message)
{
	++checks;

	if (!ok)
	{
		throw runtime_error(message);
	}
}
// 검사 코드의 main에서 같은 값으로 묶이는 balance, animation, ui를 이 형식으로 전달한다.
struct Fixture
{
	CBalanceTool balance;
	CAnimation_Tool animation;
	CValtanActionWorkbench ui;
	// 호출자에게 돌려주는 결과는 ui.Append_SelectedSequenceToPattern(snapshot)이다.
	bool append()
	{
		const auto snapshot = balance.pattern;

		return ui.Append_SelectedSequenceToPattern(snapshot);
	}

public:
	// 테스트 객체가 생성될 때 이 시나리오에서 편집할 패턴·작업대의 초기 상태를 준비한다.
	Fixture()
	{
		balance.pattern.Stages = {
			{"A", "action.A", 1000, {{"A-clip", 1000, false}}},
			{"LOOP", "action.LOOP", 3000, {{"last-loop", 0, true}}}};
		ui.m_pBalanceTool = &balance;
		ui.m_pAnimationTool = &animation;
	}
};
// CRT가 시작하는 이 하네스의 진입점이다. 검사 결과를 호출한 프로세스에 종료 코드로 돌려준다.
int main()
{
	try
	{
		string status;
		Fixture sequence;
		const auto before = sequence.balance.pattern;

		check(sequence.append(), sequence.ui.m_strStatus);
		check(
			sequence.balance.pattern.Stages.size() == 3 && sequence.balance.pattern.Stages[0] == before.Stages[0] &&
				sequence.balance.pattern.Stages[1] == before.Stages[1],
			"Sequence ignores early selection and leaves final loop intact");
		check(
			sequence.balance.pattern.Stages.back().iDurationMs == 2100 &&
				sequence.balance.pattern.Stages.back().ClipOccurrences.size() == 3,
			"Sequence owns exact end Stage with all clips");
		check(
			sequence.ui.m_strSelectedStageId == sequence.balance.pattern.Stages.back().strStageId &&
				sequence.ui.m_TimelineSelection.size() == 4,
			"Appended Stage and clips selected together");

		const auto firstEnd = sequence.balance.pattern.Stages.back().strStageId;
		sequence.ui.m_strSelectedStageId = "A";
		sequence.ui.m_strSelectedStableId = "A";
		check(
			sequence.append() && sequence.balance.pattern.Stages.size() == 4 &&
				sequence.balance.pattern.Stages[2].strStageId == firstEnd,
			"Repeated append uses latest end regardless focus");
		check(
			sequence.ui.refreshes == 2 && sequence.balance.transactions == 2,
			"One preview and transaction per Sequence append");
		Fixture failure;
		failure.ui.failSequence = true;

		const auto selected = failure.ui.m_TimelineSelection;

		check(
			!failure.append() && failure.balance.pattern == before && !failure.balance.dirty &&
				failure.balance.generation == 0,
			"Native failure rolls back new end Stage");
		check(
			failure.ui.m_strSelectedStageId == "A" && failure.ui.m_strSelectedStableId == "A" &&
				failure.ui.m_TimelineSelection == selected && failure.ui.refreshes == 0,
			"Failed append preserves UI selection");
		Fixture empty;
		empty.ui.m_AnimationPanel.sequences.clear();
		check(!empty.append() && empty.balance.generation == 0, "Absent Sequence does not create empty Stage");
		Fixture canonicalLoop;
		canonicalLoop.balance.pattern.bManualServerTest = false;
		check(
			!canonicalLoop.append() && canonicalLoop.balance.generation == 0,
			"Canonical unbounded final loop preserves source");
		Fixture canonical;
		canonical.balance.pattern.bManualServerTest = false;
		canonical.balance.pattern.Stages.back().ClipOccurrences.front() = {"finite-tail", 3000, false};
		check(
			canonical.append() && canonical.balance.pattern.Stages.size() == 2 &&
				canonical.balance.pattern.Stages.back().iDurationMs == 5100,
			"Canonical finite tail appends Sequence without adding a Stage");
		check(
			canonical.ui.m_TimelineSelection.size() == 3 &&
				canonical.ui.m_TimelineSelection.front().eOwner == CValtanActionWorkbench::DETAIL_OWNER::ANIMATION,
			"Canonical append selects only new Animation boxes");
		COMPOSITION_ANIMATION_RESOURCE canonicalResource;

		check(
			canonical.ui.Append_CompositionAnimationResource(canonicalResource, false, status) &&
				canonical.balance.pattern.Stages.size() == 2 &&
				canonical.balance.pattern.Stages.back().iDurationMs == 5600,
			"Canonical raw append reuses final Stage and preserves topology");
		Fixture maximum;

		while (maximum.balance.pattern.Stages.size() < 64)
		{
			maximum.balance.pattern.Stages.push_back(
				{"x" + to_string(maximum.balance.pattern.Stages.size()), "", 1, {}});
		}

		check(
			!maximum.append() && maximum.balance.pattern.Stages.size() == 64 && maximum.balance.generation == 0,
			"64 Stage limit preserves source");
		Fixture blocked;
		blocked.balance.blocked = true;
		check(!blocked.append() && blocked.balance.generation == 0, "Active Save blocks Sequence append");
		Fixture raw;
		COMPOSITION_ANIMATION_RESOURCE resource;

		check(
			raw.ui.Can_AppendCompositionAnimationResource(resource, false, status) &&
				raw.balance.lastCanStage == "LOOP",
			"Raw preflight resolves final Stage even for default row action");
		check(
			raw.ui.Append_CompositionAnimationResource(resource, false, status) &&
				raw.balance.pattern.Stages.back().strStageId == "RAW_1",
			status);
		check(
			raw.balance.pattern.Stages[0] == before.Stages[0] && raw.balance.pattern.Stages[1] == before.Stages[1],
			"Raw append never extends selected or looping existing Stage");
		check(
			raw.ui.m_TimelineSelection.size() == 2 && raw.ui.refreshes == 1,
			"Raw end Stage and clip selected and preview refreshed");
		Fixture queued;
		queued.ui.m_bWorkbenchFrameActive = true;
		check(
			queued.ui.Append_CompositionAnimationResource(resource, false, status) && queued.balance.generation == 0 &&
				queued.ui.m_PendingResourceAppend.has_value(),
			"Frame-active raw append queues without mutating");

		const auto command = *queued.ui.m_PendingResourceAppend;
		queued.ui.m_PendingResourceAppend.reset();
		queued.balance.pattern.Stages.push_back({"NEW_END", "new.end", 900, {}});
		check(
			queued.ui.Apply_CompositionResourceAppend(command, status) &&
				queued.balance.pattern.Stages[2].strStageId == "NEW_END" &&
				queued.balance.pattern.Stages[3].strStageId == "RAW_1",
			"Deferred command resolves end after another edit");
		Fixture changed;
		changed.ui.m_strSelectedPatternId = "other";
		check(
			!changed.ui.Apply_CompositionResourceAppend(command, status) && changed.balance.generation == 0,
			"Changed Pattern cancels stale queued command");
		Fixture foreign;
		resource.strTargetAssetName = "Kouku";
		check(
			!foreign.ui.Append_CompositionAnimationResource(resource, false, status) && foreign.balance.generation == 0,
			"Foreign resource cannot append");
		check(
			changed.ui.historyStarts == 1 && changed.ui.historyFinishes == 1,
			"Rejected standalone append closes one Undo scope");
		check(
			queued.ui.historyStarts == 0 && queued.ui.historyFinishes == 0,
			"Active frame retains its own Undo scope");
		cout << checks << " pattern end append checks passed\n";
	}
	catch (const exception& error)
	{
		cerr << "After " << checks << " checks: " << error.what() << '\n';
		return 1;
	}
}
