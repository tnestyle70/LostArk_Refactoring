#pragma once

#include "Client_StdDefines.h"

// 발탄 패턴 흐름의 노드·연결·실행 제한 문서와 검증·편집·직렬화 인터페이스를 선언한다.

NS_BEGIN(Client)

// ValtanBossTool.cpp의 CValtanBossTool::Save_FlowDocument에서 지역 선언에 쓰고, ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start에서 매개변수로 받는다.
struct VALTAN_PATTERN_FLOW_SLOT final
{
	// VALTAN_PATTERN_FLOW_SLOT의 strSlotId·strPatternId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PATTERN_FLOW_SLOT&) const = default;
	string strSlotId;
	string strPatternId;
};

enum class VALTAN_PATTERN_FLOW_EDGE_OUTCOME : uint8_t
{
	COMPLETED,
	END
};

// ValtanPatternFlowDocument.cpp의 CValtanPatternFlowDocument::Parse_Text에서 지역 선언에 쓰고, ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph에서 매개변수로 받는다.
struct VALTAN_PATTERN_FLOW_NODE final
{
	// VALTAN_PATTERN_FLOW_NODE의 strNodeId·strPatternId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PATTERN_FLOW_NODE&) const = default;
	string strNodeId;
	string strPatternId;
	// Zero disables the optional per-pattern watchdog.
	uint32_t iWatchdogMs = 0u;
};

// ValtanPatternFlowDocument.cpp의 CValtanPatternFlowDocument::Validate에서 지역 선언에 쓰고, ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph에서 매개변수로 받는다.
struct VALTAN_PATTERN_FLOW_EDGE final
{
	// VALTAN_PATTERN_FLOW_EDGE의 strEdgeId·strFromNodeId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PATTERN_FLOW_EDGE&) const = default;
	string strEdgeId;
	string strFromNodeId;
	VALTAN_PATTERN_FLOW_EDGE_OUTCOME eOutcome = VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED;
	string strToNodeId;
	uint32_t iPursuitMs = 1000u;
	optional<uint32_t> iMaxTraversals;
};

// ValtanBossTool.cpp의 CValtanBossTool::Start_Flow에서 지역 선언에 쓰고, ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start에서 매개변수로 받는다.
struct VALTAN_PATTERN_FLOW_DEFINITION final
{
	// VALTAN_PATTERN_FLOW_DEFINITION의 strFlowId·strEntryNodeId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PATTERN_FLOW_DEFINITION&) const = default;
	string strFlowId;
	string strEntryNodeId;
	uint64_t iNextNodeOrdinal = 1u;
	uint64_t iNextEdgeOrdinal = 1u;
	uint32_t iDefaultPursuitMs = 1000u;
	uint32_t iMaxTransitionsPerRun = 255u;
	// 문서에는 편집한 노드 순서를 보존한다. 실행 연결은 각 노드의 안정 ID로 검사하므로 화면 순서를 바꿔도 간선 대상을
	// 다시 번호 매기지 않는다.
	vector<VALTAN_PATTERN_FLOW_NODE> Nodes;
	// 각 간선은 출발·도착 노드 ID와 추적 시간을 함께 가진다. 검증 때 목록에서 중복 출발과 끊긴 참조를 찾아야 하므로
	// 저장 순서만으로 다음 노드를 정하지 않는다.
	vector<VALTAN_PATTERN_FLOW_EDGE> Edges;

	/* Transitional read-only projection for the existing Valtan Boss Tool and
		   ordered Server test command. It is populated only when the v2
		   graph is one acyclic COMPLETED chain. Per-transition pursuit remains
		   owned by Edges and is projected into the canonical scriptedSequence.
		   This adapter is never a second serialized owner. */
	uint64_t iNextSlotOrdinal = 1u;
	uint32_t iInterStepPursuitMs = 1000u;
	vector<VALTAN_PATTERN_FLOW_SLOT> Slots;
};

// ValtanPatternFlowDocument.cpp의 CValtanPatternFlowDocument::Add_Slot에서 지역 선언에 쓰고, CValtanPatternFlowDocument::Validate에서 매개변수로 받는다.
struct VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT final
{
	// VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT의 iFormatVersion·Flows 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT&) const = default;
	uint32_t iFormatVersion = 2u;
	vector<VALTAN_PATTERN_FLOW_DEFINITION> Flows;
};

/* In-memory Valtan Boss Tool projection of the canonical gameplay
	   scriptedSequence.  Durable authoring is owned exclusively by the shared
	   Valtan gameplay transaction; this adapter never reads or writes a second
	   Flow file. */
class CValtanPatternFlowDocument final
{
public:
	// Must match the one-byte shared Pattern Flow wire count.
	static constexpr size_t MAX_NODES = 255u;
	static constexpr size_t MAX_EDGES = 255u;
	static constexpr size_t MAX_SLOTS = MAX_NODES;
	static constexpr uint32_t MIN_INTER_STEP_PURSUIT_MS = 100u;
	static constexpr uint32_t MAX_INTER_STEP_PURSUIT_MS = 10000u;
	/* A Flow edge may wait zero ticks (death -> respawn). The global default
		   keeps the 100 ms floor so an unauthored edge never becomes a same-tick
		   chain by accident. */
	static constexpr uint32_t MIN_EDGE_PURSUIT_MS = 0u;
	static constexpr uint32_t MIN_NODE_WATCHDOG_MS = 1000u;
	static constexpr uint32_t MAX_NODE_WATCHDOG_MS = 300000u;
	static constexpr uint32_t DEFAULT_NODE_WATCHDOG_MS = 0u;
	static constexpr uint32_t MIN_TRANSITIONS_PER_RUN = 1u;
	static constexpr uint32_t MAX_TRANSITIONS_PER_RUN = 4096u;
	static constexpr uint32_t MAX_EDGE_TRAVERSALS = 255u;
	static constexpr string_view DEFAULT_FLOW_ID = "flow.valtan.boss-tool.default";

public:
	// 호출 위치 · ValtanCanonicalGraphContractTests.cpp의 VerifyFlowDocumentV2AuthoringContract
	// staged의 값을 출력 참조 outDocument로 옮긴다.
	static bool Parse_Text(string_view text, VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& outDocument, string& outStatus);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Get_ValtanBattlePatternsPreview
	// Build_Revision에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool Compute_SourceRevision(string_view text, string& outRevision);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	static bool Validate(
		const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& document,
		const vector<string>& admittedPatternIds,
		string& outStatus);
	// 호출 위치 · ValtanCanonicalGraphContractTests.cpp의 VerifyFlowDocumentV2AuthoringContract (반환값을 Serialized에 저장)
	static string Serialize_Text(const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& document);

	/* Stage the canonical gameplay scriptedSequence as the existing linear
		   Valtan Boss Tool view.  Node/edge IDs are deterministic editor projections and
		   are never another durable source document. */
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph (sequenceId에 StagedGraph.strScriptedSequenceId 전달)
	bool Load_CanonicalSequence(
		string_view sequenceId,
		string_view mode,
		uint32_t interStepPursuitMs,
		const vector<uint32_t>& transitionPursuitMs,
		const vector<string>& patternIds,
		const vector<string>& admittedPatternIds,
		string& outStatus);
	/* Read-only preflight for the staged canonical sequence. The complete
		   Product/source revision is separately admitted by Valtan Boss Tool before the
		   Server command. */
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_FlowAtSlot
	bool Verify_SourceRevision(string& outStatus);

	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_AddPatternPopup 내부 람다
	bool Add_Slot(
		string_view patternId, const vector<string>& admittedPatternIds, string& outSlotId, string& outStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot (slotId에 pNode->strNodeId 전달)
	bool Move_Slot(string_view slotId, int32_t delta, const vector<string>& admittedPatternIds, string& outStatus);
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSlotList
	bool Remove_Slot(string_view slotId, string& outStatus);
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot
	bool Set_InterStepPursuitMs(uint32_t milliseconds, string& outStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot (nodeId에 pNode->strNodeId 전달)
	bool Set_NodeWatchdogMs(
		string_view nodeId, uint32_t milliseconds, const vector<string>& admittedPatternIds, string& outStatus);
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot
	bool Set_MaxTransitionsPerRun(uint32_t transitions, const vector<string>& admittedPatternIds, string& outStatus);
	/* Graph authoring mutations are staged on a copy and replace the live
		   draft only after the complete v2 graph validates.  A rejected edit
		   therefore never leaves an unreachable half-wire in memory. */
	// 대표 호출 위치 · ValtanCanonicalGraphContractTests.cpp의 VerifyFlowDocumentV2AuthoringContract
	bool Insert_Node_After(
		string_view afterNodeId,
		string_view patternId,
		const vector<string>& admittedPatternIds,
		string& outNodeId,
		string& outStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot
	bool Remove_Node(string_view nodeId, const vector<string>& admittedPatternIds, string& outStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot (nodeId에 pNode->strNodeId 전달)
	bool Set_EntryNode(string_view nodeId, const vector<string>& admittedPatternIds, string& outStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot (toNodeId에 pNode->strNodeId 전달)
	bool Connect_CompletedEdge(
		string_view fromNodeId,
		string_view toNodeId,
		uint32_t pursuitMs,
		uint32_t maximumTraversals,
		const vector<string>& admittedPatternIds,
		string& outEdgeId,
		string& outStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot (edgeId에 pEdge->strEdgeId 전달)
	bool Remove_Edge(string_view edgeId, const vector<string>& admittedPatternIds, string& outStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot (edgeId에 pEdge->strEdgeId 전달)
	bool Set_EdgePursuitMs(
		string_view edgeId, uint32_t pursuitMs, const vector<string>& admittedPatternIds, string& outStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot (edgeId에 pEdge->strEdgeId 전달)
	bool Set_EdgeMaxTraversals(
		string_view edgeId, uint32_t maximumTraversals, const vector<string>& admittedPatternIds, string& outStatus);

	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Save_FlowDocument
	static bool Has_LegacyLinearProjection(const VALTAN_PATTERN_FLOW_DEFINITION& flow) noexcept;

	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph (반환값을 bFlowWasReady에 저장)
	// 현재 m_bReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Ready() const noexcept
	{
		return m_bReady;
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	bool Is_Dirty() const noexcept;
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	// 현재 m_bExternalConflict 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Has_ExternalConflict() const noexcept
	{
		return m_bExternalConflict;
	}
	// 소유 객체의 m_Draft에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CValtanBossTool::Reload_Graph(ValtanBossTool.cpp)
	const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& Get_Draft() const noexcept
	{
		return m_Draft;
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_Flow (반환값을 pFlow에 저장)
	const VALTAN_PATTERN_FLOW_DEFINITION* Get_DefaultFlow() const noexcept;
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_BattlePatterns (반환값을 saved에 저장)
	const VALTAN_PATTERN_FLOW_DEFINITION* Get_SavedDefaultFlow() const noexcept;
	// 소유 객체의 m_strSourceRevision에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CValtanBossTool::Normalize_CurrentFlowSelection(ValtanBossTool.cpp)
	const string& Get_SourceRevision() const noexcept
	{
		return m_strSourceRevision;
	}

private:
	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT m_Baseline;
	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT m_Draft;
	string m_strSourceRevision;
	bool m_bReady = false;
	bool m_bExternalConflict = false;
};
NS_END
