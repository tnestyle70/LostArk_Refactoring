#include "ActionCompositionGraphModel.h"
#include "../../Build/Tool_Defines.h"
#include "ValtanPatternTree.h"

NS_BEGIN(ActionCompositionGraphModelTestsDetail)
using namespace Client;

constexpr uint64_t SOURCE_GENERATION = 0x47524150484D4F44ull;

// 대표 호출 위치 · StageIds
// 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(const bool bCondition, const char* const pMessage)
{
	if (!bCondition)
	{
		throw runtime_error(pMessage);
	}
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests. 검사 조건 중 nullptr != pResult가 참인지 확인해 이 경로의 회귀를 검출한다.
static const VALTAN_PATTERN_VIEW& FindPattern(const VALTAN_PATTERN_TREE_VIEW& View, const string& PatternId)
{
	const VALTAN_PATTERN_VIEW* pResult = nullptr;
	const auto Inspect = [&](const vector<VALTAN_PATTERN_VIEW>& Patterns)
	{
		for (const VALTAN_PATTERN_VIEW& Pattern : Patterns)
		{
			if (Pattern.strPatternId != PatternId)
			{
				continue;
			}

			Require(nullptr == pResult, "production graph contains a duplicate Pattern identity");
			pResult = &Pattern;
		}
	};

	Inspect(View.Gimmicks);
	Inspect(View.Rotation);
	Require(nullptr != pResult, "production graph does not contain VALTAN_DASH_CHARGE");

	return *pResult;
}

// 호출 위치 · VerifyProductionDurations, VerifyPreviewOutcomeOverride. 검사 조건 중 Found != Pattern.Stages.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static const VALTAN_STAGE_VIEW& FindStage(const VALTAN_PATTERN_VIEW& Pattern, const string& StageId)
{
	const auto Found = ranges::find(Pattern.Stages, StageId, &Client::VALTAN_STAGE_VIEW::strStageId);

	Require(Found != Pattern.Stages.end(), "production graph is missing an expected Stage identity");

	return *Found;
}

// 호출 위치 · VerifyProductionDurations, VerifyPreviewOutcomeOverride. 검사 조건 중 Found != Pattern.Stages.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static VALTAN_STAGE_VIEW& FindStage(VALTAN_PATTERN_VIEW& Pattern, const string& StageId)
{
	const auto Found = ranges::find(Pattern.Stages, StageId, &Client::VALTAN_STAGE_VIEW::strStageId);

	Require(Found != Pattern.Stages.end(), "production graph is missing an expected Stage identity");

	return *Found;
}

// 호출 위치 · VerifyMalformedInputsPreserveSnapshot, VerifyTrashCounterRetry. 검사 조건 중 Found != Stage.Branches.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static VALTAN_STAGE_BRANCH_VIEW& Find_Branch(VALTAN_STAGE_VIEW& Stage, const string& Outcome)
{
	const auto Found = ranges::find(Stage.Branches, Outcome, &Client::VALTAN_STAGE_BRANCH_VIEW::strOutcome);

	Require(Found != Stage.Branches.end(), "production graph is missing an expected branch outcome");

	return *Found;
}

// 대표 호출 위치 · VerifyNodeHitTesting (반환값을 Snapshot에 저장)
// 호출자에게 돌려주는 결과는 Snapshot이다.
static ACTION_COMPOSITION_GRAPH_SNAPSHOT ProjectOrThrow(
	const VALTAN_PATTERN_VIEW& Pattern, const vector<ACTION_COMPOSITION_GRAPH_OUTCOME_OVERRIDE>& Overrides = {})
{
	ACTION_COMPOSITION_GRAPH_SNAPSHOT Snapshot;
	ACTION_COMPOSITION_GRAPH_ERROR Error;

	if (!CActionCompositionGraphModel::Project(Pattern, SOURCE_GENERATION, Overrides, Snapshot, Error))
	{
		throw runtime_error(Error.strMessage);
	}

	return Snapshot;
}

static void RequireRejectedWithoutSnapshotMutation(
	const VALTAN_PATTERN_VIEW& InvalidPattern,
	ACTION_COMPOSITION_GRAPH_ERROR_CODE ExpectedCode,
	ACTION_COMPOSITION_GRAPH_SNAPSHOT& InOutSnapshot,
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT& ExpectedSnapshot);

// 호출 위치 · SameEdge
// 호출자에게 돌려주는 결과는 Left.fX == Right.fX && Left.fY == Right.fY이다.
static bool SamePoint(const ACTION_COMPOSITION_GRAPH_POINT& Left, const ACTION_COMPOSITION_GRAPH_POINT& Right)
{
	return Left.fX == Right.fX && Left.fY == Right.fY;
}

// 대표 호출 위치 · SameNode (Left에 Left.Bounds 전달)
// 스냅샷 비교에서 두 사각형의 좌·상·우·하 좌표가 같은지 검사한다.
static bool SameRect(const ACTION_COMPOSITION_GRAPH_RECT& Left, const ACTION_COMPOSITION_GRAPH_RECT& Right)
{
	return Left.fLeft == Right.fLeft && Left.fTop == Right.fTop && Left.fRight == Right.fRight &&
		   Left.fBottom == Right.fBottom;
}

// 호출 위치 · SameSnapshot (Left에 Left.DefaultPath 전달)
// 두 경로의 노드·간선 인덱스 목록을 비교해 순서와 연결이 보존됐는지 검사한다.
static bool SamePath(const ACTION_COMPOSITION_GRAPH_PATH& Left, const ACTION_COMPOSITION_GRAPH_PATH& Right)
{
	return Left.NodeIndices == Right.NodeIndices && Left.EdgeIndices == Right.EdgeIndices &&
		   Left.iDurationMs == Right.iDurationMs && Left.bTerminal == Right.bTerminal &&
		   Left.bRepeats == Right.bRepeats;
}

// 호출 위치 · SameSnapshot
// 투영 전후 두 노드의 식별자와 연출·배치 속성을 대조한다.
static bool SameNode(const ACTION_COMPOSITION_GRAPH_NODE& Left, const ACTION_COMPOSITION_GRAPH_NODE& Right)
{
	return Left.Key == Right.Key && Left.strSequenceRole == Right.strSequenceRole &&
		   Left.strStageKind == Right.strStageKind && Left.iDurationMs == Right.iDurationMs &&
		   Left.iCanonicalStageIndex == Right.iCanonicalStageIndex && Left.iGraphDepth == Right.iGraphDepth &&
		   Left.iGameplayActionCount == Right.iGameplayActionCount && Left.iBranchCount == Right.iBranchCount &&
		   Left.iAnimationOccurrenceCount == Right.iAnimationOccurrenceCount &&
		   Left.iEffectReferenceCount == Right.iEffectReferenceCount &&
		   Left.iCameraInvocationCount == Right.iCameraInvocationCount && Left.bEventEntered == Right.bEventEntered &&
		   Left.bReachable == Right.bReachable && SameRect(Left.Bounds, Right.Bounds);
}

// 호출 위치 · SameSnapshot
// 두 간선의 패턴·출발·도착 식별자와 경로 구성이 같은지 비교한다.
static bool SameEdge(const ACTION_COMPOSITION_GRAPH_EDGE& Left, const ACTION_COMPOSITION_GRAPH_EDGE& Right)
{
	// 판단 1. 먼저 패턴·출발 동작·분기 결과·도착 동작/패턴이 같은지 보고 노드/분기 인덱스와 출처·종료·기본 분기 여부를 비교한다.
	//   마지막으로 꺾은선의 점 수도 같아야 아래 좌표 대조가 가능하다. 하나라도 다르면 그 자리에서 서로 다른 간선으로 판정한다.
	if (Left.strPatternId != Right.strPatternId || Left.strSourceActionId != Right.strSourceActionId ||
		Left.strOutcome != Right.strOutcome || Left.strTargetActionId != Right.strTargetActionId ||
		Left.strTargetPatternId != Right.strTargetPatternId || Left.iSourceNodeIndex != Right.iSourceNodeIndex ||
		Left.iTargetNodeIndex != Right.iTargetNodeIndex || Left.iSourceBranchIndex != Right.iSourceBranchIndex ||
		Left.eOrigin != Right.eOrigin || Left.bTerminal != Right.bTerminal || Left.bDefault != Right.bDefault ||
		Left.Polyline.size() != Right.Polyline.size())
	{
		return false;
	}

	// 판단 2. 같은 두 노드를 잇는 간선도 꺾이는 위치가 다르면 편집 결과가 달라진다. 식별자와 꼭짓점 수를 맞춘 뒤 모든 점을 순서대로 비교한다.
	for (size_t iPoint = 0u; iPoint < Left.Polyline.size(); ++iPoint)
	{
		if (!SamePoint(Left.Polyline[iPoint], Right.Polyline[iPoint]))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · VerifyDeterministicProjection
// 거절된 투영 전후에 원래 그래프의 세대·패턴·노드·간선이 보존됐는지 대조하는 비교 함수다.
static bool SameSnapshot(const ACTION_COMPOSITION_GRAPH_SNAPSHOT& Left, const ACTION_COMPOSITION_GRAPH_SNAPSHOT& Right)
{
	// 판단 1. 세대·패턴·노드 수 등 그래프의 기준이 다르면 내부 항목을 같은 순번끼리 비교할 수 없다. 같은 스냅숏일 가능성이 있을 때만 세부 비교를 진행한다.
	if (Left.iSourceGeneration != Right.iSourceGeneration || Left.strPatternId != Right.strPatternId ||
		Left.iEntryNodeIndex != Right.iEntryNodeIndex || Left.Nodes.size() != Right.Nodes.size() ||
		Left.Edges.size() != Right.Edges.size() || !SamePath(Left.DefaultPath, Right.DefaultPath) ||
		!SamePath(Left.SelectedPath, Right.SelectedPath) || !SamePath(Left.MaximumPath, Right.MaximumPath) ||
		!SameRect(Left.GraphBounds, Right.GraphBounds))
	{
		return false;
	}

	for (size_t iNode = 0u; iNode < Left.Nodes.size(); ++iNode)
	{
		if (!SameNode(Left.Nodes[iNode], Right.Nodes[iNode]))
		{
			return false;
		}
	}

	for (size_t iEdge = 0u; iEdge < Left.Edges.size(); ++iEdge)
	{
		if (!SameEdge(Left.Edges[iEdge], Right.Edges[iEdge]))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · VerifyTrashCounterRetry (Path에 Counter.SelectedPath 전달)
// 검사 조건 중 iNode < Snapshot.Nodes.size()가 참인지 확인해 이 경로의 회귀를 검출한다.
static vector<string> StageIds(
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT& Snapshot, const ACTION_COMPOSITION_GRAPH_PATH& Path)
{
	vector<string> Result;
	Result.reserve(Path.NodeIndices.size());

	for (const size_t iNode : Path.NodeIndices)
	{
		Require(iNode < Snapshot.Nodes.size(), "projected path references an invalid node index");
		Result.push_back(Snapshot.Nodes[iNode].Key.strStageId);
	}

	return Result;
}

// 대표 호출 위치 · VerifyCrossPatternBoundary (반환값을 CrossPattern에 저장)
// 호출자에게 돌려주는 결과는 Pattern이다.
static VALTAN_PATTERN_VIEW Build_ManualLinearPattern()
{
	VALTAN_PATTERN_VIEW Pattern;
	Pattern.strPatternId = "VALTAN_GRAPH_MANUAL_TEST";
	Pattern.strActionId = "valtan.graph.manual-test";
	Pattern.strEntryActionId = "valtan.graph.manual-test.windup";
	Pattern.bManualServerTest = true;

	const auto AddStage = [&Pattern](
							  const char* const pStageId,
							  const char* const pRole,
							  const char* const pActionId,
							  const char* const pStageKind,
							  const uint32_t iDurationMs)
	{
		VALTAN_STAGE_VIEW Stage;
		Stage.strStageId = pStageId;
		Stage.strSequenceRole = pRole;
		Stage.strActionId = pActionId;
		Stage.strStageKind = pStageKind;
		Stage.iDurationMs = iDurationMs;
		Pattern.Stages.push_back(std::move(Stage));
	};

	AddStage("WINDUP", "WINDUP", "valtan.graph.manual-test.windup", "WINDUP", 1000u);
	AddStage("GROGGY", "GROGGY", "valtan.graph.manual-test.groggy", "GROGGY", 2000u);
	AddStage("ACTIVE", "ACTIVE", "valtan.graph.manual-test.active", "ACTIVE", 3000u);

	return Pattern;
}

static bool Is_ManualWindupTimeout(const Client::ACTION_COMPOSITION_GRAPH_EDGE& Edge)
{
	return "valtan.graph.manual-test.windup" == Edge.strSourceActionId && "TIMEOUT" == Edge.strOutcome;
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 검사 조건 중 4000u == ExplicitSnapshot.DefaultPath.iDurationMs가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyManualImmediateTimeoutPath()
{
	const VALTAN_PATTERN_VIEW Manual = Build_ManualLinearPattern();
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT Snapshot = ProjectOrThrow(Manual);

	Require(
		StageIds(Snapshot, Snapshot.DefaultPath) == vector<string>{"WINDUP", "GROGGY", "ACTIVE"},
		"manual derived TIMEOUT skipped its immediate GROGGY vector-next Stage");
	Require(
		6000u == Snapshot.DefaultPath.iDurationMs && Snapshot.DefaultPath.bTerminal,
		"manual WINDUP -> GROGGY -> ACTIVE default clock is not 6000 ms terminal");

	const auto FirstTimeout = std::find_if(Snapshot.Edges.begin(), Snapshot.Edges.end(), Is_ManualWindupTimeout);

	Require(
		FirstTimeout != Snapshot.Edges.end() &&
			ACTION_COMPOSITION_GRAPH_EDGE_ORIGIN::DERIVED_TIMEOUT == FirstTimeout->eOrigin &&
			"valtan.graph.manual-test.groggy" == FirstTimeout->strTargetActionId,
		"manual derived TIMEOUT did not target the immediate GROGGY action");

	VALTAN_PATTERN_VIEW Explicit = Manual;
	VALTAN_STAGE_BRANCH_VIEW Timeout;
	Timeout.strOutcome = "TIMEOUT";
	Timeout.strNextActionId = Explicit.Stages[2].strActionId;
	Explicit.Stages[0].Branches.push_back(std::move(Timeout));

	const ACTION_COMPOSITION_GRAPH_SNAPSHOT ExplicitSnapshot = ProjectOrThrow(Explicit);

	Require(
		StageIds(ExplicitSnapshot, ExplicitSnapshot.DefaultPath) == vector<string>{"WINDUP", "ACTIVE"},
		"authored TIMEOUT did not retain its explicit manual target");
	Require(4000u == ExplicitSnapshot.DefaultPath.iDurationMs, "authored manual TIMEOUT path has the wrong duration");
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 검사 조건 중 SameSnapshot(BeforeFailure, Preserved)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyDeletedRouteRecoversAfterOverrideReset()
{
	VALTAN_PATTERN_VIEW Manual = Build_ManualLinearPattern();
	const vector<ACTION_COMPOSITION_GRAPH_OUTCOME_OVERRIDE> SelectedRoute{
		{Manual.Stages[1].strActionId, "TIMEOUT"},
	};

	(void)ProjectOrThrow(Manual, SelectedRoute);

	Manual.Stages.erase(Manual.Stages.begin() + 1);
	ACTION_COMPOSITION_GRAPH_SNAPSHOT Preserved = ProjectOrThrow(Build_ManualLinearPattern());
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT BeforeFailure = Preserved;
	ACTION_COMPOSITION_GRAPH_ERROR Error;

	Require(
		!CActionCompositionGraphModel::Project(Manual, SOURCE_GENERATION + 1u, SelectedRoute, Preserved, Error) &&
			ACTION_COMPOSITION_GRAPH_ERROR_CODE::UNKNOWN_OVERRIDE_ACTION == Error.eCode,
		"deleted Stage left a stale route override that was not rejected");
	Require(
		SameSnapshot(BeforeFailure, Preserved),
		"stale deleted-route rejection replaced the admitted graph snapshot");

	ACTION_COMPOSITION_GRAPH_ERROR ResetError;
	const vector<ACTION_COMPOSITION_GRAPH_OUTCOME_OVERRIDE> ResetRoute;

	Require(
		CActionCompositionGraphModel::Project(Manual, SOURCE_GENERATION + 2u, ResetRoute, Preserved, ResetError),
		"clearing the route did not recover projection after Stage deletion");
	Require(
		StageIds(Preserved, Preserved.DefaultPath) == vector<string>{"WINDUP", "ACTIVE"},
		"recovered deleted-route default path is not the new Stage order");
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 서로 다른 패턴을 참조하는 연결을 넣어 그래프가 패턴 경계를 어떻게 표시하는지 검사한다.
static void VerifyCrossPatternBoundary()
{
	VALTAN_PATTERN_VIEW CrossPattern = Build_ManualLinearPattern();
	VALTAN_STAGE_BRANCH_VIEW Cross;
	Cross.strOutcome = "TIMEOUT";
	Cross.strNextPatternId = "VALTAN_GRAPH_FOLLOW_UP";
	CrossPattern.Stages.front().Branches.push_back(Cross);

	const ACTION_COMPOSITION_GRAPH_SNAPSHOT Snapshot = ProjectOrThrow(CrossPattern);
	const auto Boundary = std::find_if(Snapshot.Edges.begin(), Snapshot.Edges.end(), Is_ManualWindupTimeout);

	Require(
		Boundary != Snapshot.Edges.end() && Boundary->bTerminal && Boundary->strTargetActionId.empty() &&
			"VALTAN_GRAPH_FOLLOW_UP" == Boundary->strTargetPatternId,
		"cross-Pattern edge was not preserved as a local graph boundary");
	Require(
		StageIds(Snapshot, Snapshot.DefaultPath) == vector<string>{"WINDUP"} &&
			1000u == Snapshot.DefaultPath.iDurationMs && Snapshot.DefaultPath.bTerminal,
		"cross-Pattern edge leaked into the local action path");

	ACTION_COMPOSITION_GRAPH_SNAPSHOT Preserved = Snapshot;
	VALTAN_PATTERN_VIEW Ambiguous = CrossPattern;
	Ambiguous.Stages.front().Branches.front().strNextActionId = Ambiguous.Stages[1].strActionId;
	RequireRejectedWithoutSnapshotMutation(
		Ambiguous,
		ACTION_COMPOSITION_GRAPH_ERROR_CODE::AMBIGUOUS_BRANCH_TARGET,
		Preserved,
		Snapshot);
	VALTAN_PATTERN_VIEW InvalidTarget = CrossPattern;
	InvalidTarget.Stages.front().Branches.front().strNextPatternId = "not/a/stable/pattern";
	RequireRejectedWithoutSnapshotMutation(
		InvalidTarget,
		ACTION_COMPOSITION_GRAPH_ERROR_CODE::INVALID_TARGET_PATTERN_ID,
		Preserved,
		Snapshot);
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 검사 조건 중 ACTION_COMPOSITION_GRAPH_INVALID_INDEX == Edge.iSourceBranchIndex가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyAuthoredEdgeSourceIdentity(const VALTAN_PATTERN_VIEW& Dash)
{
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT Snapshot = ProjectOrThrow(Dash);

	for (const ACTION_COMPOSITION_GRAPH_EDGE& Edge : Snapshot.Edges)
	{
		Require(Edge.iSourceNodeIndex < Snapshot.Nodes.size(), "projected edge has no source node");

		const ACTION_COMPOSITION_GRAPH_NODE& Source = Snapshot.Nodes[Edge.iSourceNodeIndex];

		Require(Source.iCanonicalStageIndex < Dash.Stages.size(), "projected edge source has no canonical Stage");

		const VALTAN_STAGE_VIEW& Stage = Dash.Stages[Source.iCanonicalStageIndex];

		Require(
			Edge.strPatternId == Dash.strPatternId && Edge.strSourceActionId == Stage.strActionId &&
				Source.Key.strStageId == Stage.strStageId && Source.Key.strActionId == Stage.strActionId,
			"projected edge lost its stable Pattern/Stage/action source identity");

		if (ACTION_COMPOSITION_GRAPH_EDGE_ORIGIN::DERIVED_TIMEOUT == Edge.eOrigin)
		{
			Require(
				ACTION_COMPOSITION_GRAPH_INVALID_INDEX == Edge.iSourceBranchIndex,
				"derived TIMEOUT falsely owns an authored branch ordinal");
			continue;
		}

		Require(Edge.iSourceBranchIndex < Stage.Branches.size(), "authored edge source branch ordinal is out of range");

		const VALTAN_STAGE_BRANCH_VIEW& Branch = Stage.Branches[Edge.iSourceBranchIndex];

		Require(
			Branch.strOutcome == Edge.strOutcome &&
				Branch.strNextPatternId.value_or(string{}) == Edge.strTargetPatternId &&
				Branch.strNextActionId.has_value() != Edge.bTerminal &&
				(Edge.bTerminal || *Branch.strNextActionId == Edge.strTargetActionId),
			"authored edge does not resolve to its exact source branch");
	}
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 검사 조건 중 SOURCE_GENERATION == Snapshot.iSourceGeneration && "VALTAN_DASH_CHARGE" == Snapshot.strPatternId가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyProductionDurations(const VALTAN_PATTERN_VIEW& Dash)
{
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT Snapshot = ProjectOrThrow(Dash);

	Require(
		SOURCE_GENERATION == Snapshot.iSourceGeneration && "VALTAN_DASH_CHARGE" == Snapshot.strPatternId,
		"projection lost its source generation or stable Pattern identity");
	Require(
		(FindStage(Dash, "WINDUP").iDurationMs + FindStage(Dash, "CHARGE").iDurationMs) ==
				Snapshot.DefaultPath.iDurationMs &&
			Snapshot.DefaultPath.bTerminal,
		"VALTAN_DASH_CHARGE no-wall default path must end on its authored charge timeout");
	Require(
		(FindStage(Dash, "WINDUP").iDurationMs + FindStage(Dash, "CHARGE").iDurationMs +
		 FindStage(Dash, "GROGGY").iDurationMs) == Snapshot.MaximumPath.iDurationMs &&
			Snapshot.MaximumPath.bTerminal,
		"VALTAN_DASH_CHARGE maximum path no longer includes its authored groggy continuation");
	Require(
		StageIds(Snapshot, Snapshot.DefaultPath) == vector<string>{"WINDUP", "CHARGE"},
		"no-wall default path must not invent a groggy continuation");
	Require(
		StageIds(Snapshot, Snapshot.MaximumPath) == vector<string>{"WINDUP", "CHARGE", "GROGGY"},
		"maximum path omitted the same-Pattern groggy continuation");
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 검사 조건 중 WallEdge != Snapshot.SelectedPath.EdgeIndices.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyPreviewOutcomeOverride(const VALTAN_PATTERN_VIEW& Dash)
{
	const vector<ACTION_COMPOSITION_GRAPH_OUTCOME_OVERRIDE> Overrides{
		{"valtan.attack.dash-charge.active", "WALL_CONTACT"},
	};
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT Snapshot = ProjectOrThrow(Dash, Overrides);

	Require(
		(FindStage(Dash, "WINDUP").iDurationMs + FindStage(Dash, "CHARGE").iDurationMs) ==
			Snapshot.DefaultPath.iDurationMs,
		"preview outcome override mutated the default path");
	Require(
		(FindStage(Dash, "WINDUP").iDurationMs + FindStage(Dash, "CHARGE").iDurationMs +
		 FindStage(Dash, "GROGGY").iDurationMs) == Snapshot.SelectedPath.iDurationMs &&
			Snapshot.SelectedPath.bTerminal,
		"WALL_CONTACT preview path no longer includes the authored groggy continuation");
	Require(
		StageIds(Snapshot, Snapshot.SelectedPath) == vector<string>{"WINDUP", "CHARGE", "GROGGY"},
		"selected WALL_CONTACT outcome omitted the local groggy Stage");
	Require(
		!Snapshot.SelectedPath.EdgeIndices.empty() && Snapshot.SelectedPath.EdgeIndices.back() < Snapshot.Edges.size(),
		"selected WALL_CONTACT path lost its terminal edge");

	const auto WallEdge = std::find_if(
		Snapshot.SelectedPath.EdgeIndices.begin(),
		Snapshot.SelectedPath.EdgeIndices.end(),
		[&Snapshot](const size_t iEdge)
		{
			return iEdge < Snapshot.Edges.size() && "WALL_CONTACT" == Snapshot.Edges[iEdge].strOutcome;
		});

	Require(WallEdge != Snapshot.SelectedPath.EdgeIndices.end(), "selected path lost its WALL_CONTACT edge");

	const ACTION_COMPOSITION_GRAPH_EDGE& Continuation = Snapshot.Edges[*WallEdge];

	Require(
		!Continuation.bTerminal && "valtan.attack.dash-charge.recovery" == Continuation.strTargetActionId &&
			Continuation.strTargetPatternId.empty(),
		"selected WALL_CONTACT path lost its same-Pattern groggy target");
	Require(
		(FindStage(Dash, "WINDUP").iDurationMs + FindStage(Dash, "CHARGE").iDurationMs +
		 FindStage(Dash, "GROGGY").iDurationMs) == Snapshot.MaximumPath.iDurationMs,
		"preview outcome override mutated the maximum path");
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 검사 조건 중 CActionCompositionGraphModel::Project( Dash, SOURCE_GENERATION, Second, Error)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyDeterministicProjection(const VALTAN_PATTERN_VIEW& Dash)
{
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT First = ProjectOrThrow(Dash);
	ACTION_COMPOSITION_GRAPH_SNAPSHOT Second;
	Second.iSourceGeneration = 999u;
	Second.strPatternId = "PRESERVED_SENTINEL";
	ACTION_COMPOSITION_GRAPH_ERROR Error;

	Require(
		CActionCompositionGraphModel::Project(Dash, SOURCE_GENERATION, Second, Error),
		"second projection of the same admitted Pattern failed");
	Require(SameSnapshot(First, Second), "same Pattern and generation produced a non-deterministic graph snapshot");
}

// 대표 호출 위치 · VerifyTrashCounterRetry
// 검사 조건 중 ExpectedCode == Error.eCode가 참인지 확인해 이 경로의 회귀를 검출한다.
static void RequireRejectedWithoutSnapshotMutation(
	const VALTAN_PATTERN_VIEW& InvalidPattern,
	const ACTION_COMPOSITION_GRAPH_ERROR_CODE ExpectedCode,
	ACTION_COMPOSITION_GRAPH_SNAPSHOT& InOutSnapshot,
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT& ExpectedSnapshot)
{
	ACTION_COMPOSITION_GRAPH_ERROR Error;

	Require(
		!CActionCompositionGraphModel::Project(InvalidPattern, SOURCE_GENERATION + 1u, InOutSnapshot, Error),
		"malformed graph projection unexpectedly succeeded");
	Require(ExpectedCode == Error.eCode, "malformed graph projection returned the wrong typed error");
	Require(
		SameSnapshot(ExpectedSnapshot, InOutSnapshot),
		"failed graph projection replaced the previously admitted snapshot");
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 검사 조건 중 DuplicateStage.Stages.size() >= 2u가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyMalformedInputsPreserveSnapshot(const VALTAN_PATTERN_VIEW& Dash)
{
	ACTION_COMPOSITION_GRAPH_SNAPSHOT Snapshot = ProjectOrThrow(Dash);
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT Admitted = Snapshot;

	VALTAN_PATTERN_VIEW DuplicateStage = Dash;

	Require(DuplicateStage.Stages.size() >= 2u, "production dash Pattern has fewer than two Stages");
	DuplicateStage.Stages[1].strStageId = DuplicateStage.Stages[0].strStageId;
	RequireRejectedWithoutSnapshotMutation(
		DuplicateStage,
		ACTION_COMPOSITION_GRAPH_ERROR_CODE::DUPLICATE_STAGE_ID,
		Snapshot,
		Admitted);

	VALTAN_PATTERN_VIEW DuplicateAction = Dash;
	DuplicateAction.Stages[1].strActionId = DuplicateAction.Stages[0].strActionId;
	RequireRejectedWithoutSnapshotMutation(
		DuplicateAction,
		ACTION_COMPOSITION_GRAPH_ERROR_CODE::DUPLICATE_ACTION_ID,
		Snapshot,
		Admitted);

	VALTAN_PATTERN_VIEW Dangling = Dash;
	VALTAN_STAGE_BRANCH_VIEW& DanglingBranch = Find_Branch(FindStage(Dangling, "CHARGE"), "WALL_CONTACT");
	DanglingBranch.strNextPatternId.reset();
	DanglingBranch.strNextActionId = "valtan.attack.dash-charge.missing";
	RequireRejectedWithoutSnapshotMutation(
		Dangling,
		ACTION_COMPOSITION_GRAPH_ERROR_CODE::DANGLING_TARGET_ACTION,
		Snapshot,
		Admitted);

	VALTAN_PATTERN_VIEW Cyclic = Dash;
	VALTAN_STAGE_BRANCH_VIEW& CyclicBranch = Find_Branch(FindStage(Cyclic, "CHARGE"), "TIMEOUT");
	CyclicBranch.strNextPatternId.reset();
	CyclicBranch.strNextActionId = Cyclic.strEntryActionId;
	RequireRejectedWithoutSnapshotMutation(Cyclic, ACTION_COMPOSITION_GRAPH_ERROR_CODE::CYCLE, Snapshot, Admitted);
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 발탄 트래시 패턴을 투영한 뒤 카운터 분기와 재시도 경로의 연결을 검사한다.
static void VerifyTrashCounterRetry(const VALTAN_PATTERN_VIEW& Trash)
{
	auto Snapshot = ProjectOrThrow(Trash);

	for (const auto Path : {VALTAN_PATTERN_PREVIEW_PATH::NORMAL, VALTAN_PATTERN_PREVIEW_PATH::CAPTURE_SUCCESS})
	{
		vector<const VALTAN_STAGE_VIEW*> Stages;
		string Status;

		Require(
			CValtanPatternTree::Build_PreviewStagePath(Trash, Path, Stages, Status) && !Stages.empty() &&
				Stages.size() <= Trash.Stages.size() && Status.find("repeats") != string::npos,
			"Trash timeline preview resolves one pass at the retry boundary");
	}

	Require(
		Snapshot.DefaultPath.bRepeats && !Snapshot.DefaultPath.bTerminal &&
			Snapshot.DefaultPath.NodeIndices.size() <= Trash.Stages.size(),
		"Trash default preview must stop at its retry edge without claiming completion");

	const auto& Retry = FindStage(Trash, "RECHARGE_WAIT_02");

	for (const char* StageId : {"RETRY_EXHAUSTED", "CATCH_SLAM", "EXECUTE_TAIL"})
	{
		const auto& Source = FindStage(Trash, StageId);

		Require(
			std::any_of(
				Snapshot.Edges.begin(),
				Snapshot.Edges.end(),
				[&](const auto& Edge)
				{
					return Edge.strSourceActionId == Source.strActionId && !Edge.bTerminal &&
						   Edge.strTargetActionId == Retry.strActionId && Edge.Polyline.size() >= 2u;
				}),
			"Trash retry remains a visible local edge with its exact destination");
	}

	const auto Counter = ProjectOrThrow(Trash, {{FindStage(Trash, "STEP_07").strActionId, "COUNTER_HIT"}});

	Require(
		Counter.SelectedPath.bTerminal && !Counter.SelectedPath.bRepeats &&
			StageIds(Counter, Counter.SelectedPath).back() == "GROGGY",
		"Trash counter preview still terminates through GROGGY");
	VALTAN_PATTERN_VIEW Invalid = Trash;

	Find_Branch(FindStage(Invalid, "RETRY_EXHAUSTED"), "TIMEOUT").strNextActionId = Invalid.strEntryActionId;

	const auto Preserved = Snapshot;

	RequireRejectedWithoutSnapshotMutation(Invalid, ACTION_COMPOSITION_GRAPH_ERROR_CODE::CYCLE, Snapshot, Preserved);
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 검사 조건 중 iNode == CActionCompositionGraphModel::Hit_TestNode( Snapshot, Center)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyNodeHitTesting(const VALTAN_PATTERN_VIEW& Dash)
{
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT Snapshot = ProjectOrThrow(Dash);

	for (size_t iNode = 0u; iNode < Snapshot.Nodes.size(); ++iNode)
	{
		const ACTION_COMPOSITION_GRAPH_RECT& Bounds = Snapshot.Nodes[iNode].Bounds;
		const ACTION_COMPOSITION_GRAPH_POINT Center{
			(Bounds.fLeft + Bounds.fRight) * 0.5f,
			(Bounds.fTop + Bounds.fBottom) * 0.5f,
		};

		Require(
			iNode == CActionCompositionGraphModel::Hit_TestNode(Snapshot, Center),
			"node hit-test did not return the stable projected node");
	}

	const ACTION_COMPOSITION_GRAPH_POINT Outside{
		Snapshot.GraphBounds.fRight + 512.f,
		Snapshot.GraphBounds.fBottom + 512.f,
	};

	Require(
		ACTION_COMPOSITION_GRAPH_INVALID_INDEX == CActionCompositionGraphModel::Hit_TestNode(Snapshot, Outside),
		"node hit-test selected a node outside graph bounds");
}

static bool Is_DashWallRecoveryEdge(const Client::ACTION_COMPOSITION_GRAPH_EDGE& Candidate)
{
	return "valtan.attack.dash-charge.active" == Candidate.strSourceActionId &&
		   "WALL_CONTACT" == Candidate.strOutcome && !Candidate.bTerminal &&
		   "valtan.attack.dash-charge.recovery" == Candidate.strTargetActionId && Candidate.strTargetPatternId.empty();
}

// 호출 위치 · Run_ActionCompositionGraphModelContractTests 내부 람다
// 검사 조건 중 iEdge == CActionCompositionGraphModel::Hit_TestEdge( Snapshot, OnEdge, 0.25f)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyEdgeHitTesting(const VALTAN_PATTERN_VIEW& Dash)
{
	const ACTION_COMPOSITION_GRAPH_SNAPSHOT Snapshot = ProjectOrThrow(Dash);
	const auto Edge = std::find_if(Snapshot.Edges.begin(), Snapshot.Edges.end(), Is_DashWallRecoveryEdge);

	Require(
		Edge != Snapshot.Edges.end() && Edge->Polyline.size() >= 2u,
		"projection is missing the CHARGE-to-GROGGY edge geometry");

	const size_t iEdge = static_cast<size_t>(std::distance(Snapshot.Edges.begin(), Edge));
	const ACTION_COMPOSITION_GRAPH_POINT OnEdge{
		(Edge->Polyline[0].fX + Edge->Polyline[1].fX) * 0.5f,
		(Edge->Polyline[0].fY + Edge->Polyline[1].fY) * 0.5f,
	};

	Require(
		iEdge == CActionCompositionGraphModel::Hit_TestEdge(Snapshot, OnEdge, 0.25f),
		"edge hit-test did not return the projected local continuation edge");

	const ACTION_COMPOSITION_GRAPH_POINT Outside{
		Snapshot.GraphBounds.fRight + 512.f,
		Snapshot.GraphBounds.fBottom + 512.f,
	};

	Require(
		ACTION_COMPOSITION_GRAPH_INVALID_INDEX == CActionCompositionGraphModel::Hit_TestEdge(Snapshot, Outside),
		"edge hit-test selected an edge outside graph bounds");
	Require(
		ACTION_COMPOSITION_GRAPH_INVALID_INDEX == CActionCompositionGraphModel::Hit_TestEdge(Snapshot, OnEdge, -1.f),
		"edge hit-test accepted a negative tolerance");
	Require(
		ACTION_COMPOSITION_GRAPH_INVALID_INDEX ==
			CActionCompositionGraphModel::Hit_TestEdge(Snapshot, OnEdge, (numeric_limits<float>::quiet_NaN)()),
		"edge hit-test accepted a non-finite tolerance");
}
NS_END
using namespace ActionCompositionGraphModelTestsDetail;

// 호출 위치 · Main.cpp의 main
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_ActionCompositionGraphModelContractTests()
{
	using namespace Client;

	VALTAN_PATTERN_TREE_VIEW View;
	string Status;

	if (!CValtanPatternTree::Load(View, Status))
	{
		cerr << "FAIL Action Composition graph load: " << Status << '\n';
		return 1;
	}

	const VALTAN_PATTERN_VIEW* pDash = nullptr;

	try
	{
		pDash = &FindPattern(View, "VALTAN_DASH_CHARGE");
	}
	catch (const exception& Error)
	{
		cerr << "FAIL Action Composition graph inventory: " << Error.what() << '\n';
		return 1;
	}

	const VALTAN_PATTERN_VIEW& Dash = *pDash;
	const vector<pair<const char*, function<void()>>> Tests{
		{"Trash counter retry graph and bounded preview",
		 [&]
		 {
			 VerifyTrashCounterRetry(FindPattern(View, "VALTAN_TRASH"));
		 }},
		{"production default/maximum path durations",
		 [&]
		 {
			 VerifyProductionDurations(Dash);
		 }},
		{"preview outcome selected path",
		 [&]
		 {
			 VerifyPreviewOutcomeOverride(Dash);
		 }},
		{"manual immediate TIMEOUT path",
		 [&]
		 {
			 VerifyManualImmediateTimeoutPath();
		 }},
		{"cross-Pattern boundary",
		 [&]
		 {
			 VerifyCrossPatternBoundary();
		 }},
		{"deleted route override reset",
		 [&]
		 {
			 VerifyDeletedRouteRecoversAfterOverrideReset();
		 }},
		{"authored edge source identity",
		 [&]
		 {
			 VerifyAuthoredEdgeSourceIdentity(Dash);
		 }},
		{"deterministic projection",
		 [&]
		 {
			 VerifyDeterministicProjection(Dash);
		 }},
		{"malformed graph rollback",
		 [&]
		 {
			 VerifyMalformedInputsPreserveSnapshot(Dash);
		 }},
		{"node hit testing",
		 [&]
		 {
			 VerifyNodeHitTesting(Dash);
		 }},
		{"edge hit testing",
		 [&]
		 {
			 VerifyEdgeHitTesting(Dash);
		 }},
	};

	size_t iFailures = 0u;

	for (const auto& [Name, Test] : Tests)
	{
		try
		{
			Test();
		}
		catch (const exception& Error)
		{
			++iFailures;
			cerr << "FAIL Action Composition graph " << Name << ": " << Error.what() << '\n';
		}
	}

	cout << "ActionCompositionGraphModelContractTests: " << Tests.size() - iFailures << "/" << Tests.size()
		 << " passed\n";

	return 0u == iFailures ? 0 : 1;
}
