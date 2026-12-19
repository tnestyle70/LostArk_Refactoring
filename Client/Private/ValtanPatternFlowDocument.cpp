// 발탄 패턴 흐름의 저장본과 revision을 검증하고 노드·연결·실행 제한의 편집 및 직렬화를 처리한다.

#include "ValtanPatternFlowDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include <Windows.h>
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(ValtanPatternFlowDocumentDetail)
constexpr string_view DOCUMENT_SCHEMA = "lostark.valtan-boss-test-flows";
constexpr string_view LEGACY_DOCUMENT_SCHEMA = "lostark.valtan-boss-audition-flows";
constexpr uint32_t DOCUMENT_VERSION = 2u;
constexpr size_t MAX_DOCUMENT_BYTES = 256u * 1024u;
constexpr size_t MAX_STABLE_ID_LENGTH = 128u;
constexpr uint64_t MAX_NODE_ORDINAL = 999999u;
constexpr uint64_t MAX_EDGE_ORDINAL = 999999u;
constexpr size_t SHA256_BYTE_COUNT = 32u;
constexpr string_view OPTIONAL_ENTRY_PATTERN_ID = "VALTAN_ENTRANCE_CINEMATIC";

// 호출 위치 · CValtanPatternFlowDocument::Parse_Text (type에 DATA_JSON_TYPE::STRING 전달)
// 패턴 흐름 객체에서 지정한 필드가 존재하고 기대한 타입일 때만 원본 노드를 빌려준다.
const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type)
{
	const DATA_JSON_VALUE* value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// 호출 위치 · CValtanPatternFlowDocument::Parse_Text
// 패턴 흐름 JSON 객체의 키가 허용된 전체 목록과 일치하는지 검사한다.
bool_t Has_ExactProperties(const DATA_JSON_VALUE& object, const initializer_list<string_view> names)
{
	if (!object.Is_Object() || object.Get_Object().size() != names.size())
	{
		return false;
	}

	// 판단 1. names의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const string_view name : names)
	{
		if (nullptr == object.Find(name))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CValtanPatternFlowDocument::Validate (value에 flow.strEntryNodeId 전달)
// 흐름에서 패턴·노드·슬롯을 참조할 저장 ID가 허용 문자와 길이 조건을 만족하는지 확인한다.
bool_t Is_StableId(const string_view value)
{
	if (value.empty() || value.size() > MAX_STABLE_ID_LENGTH)
	{
		return false;
	}

	// 판단 1. value의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const unsigned char character : value)
	{
		if (!(character >= 'a' && character <= 'z') && !(character >= 'A' && character <= 'Z') &&
			!(character >= '0' && character <= '9') && character != '_' && character != '-' && character != '.')
		{
			return false;
		}
	}

	return true;
}

// 부동소수점 표기로 작성된 JSON 숫자는 거부한다. 대상 부호 없는 정수형에 들어가는 값만 number에서 변환한다.
// 직접 호출 위치 · CValtanPatternFlowDocument::Parse_Text(ValtanPatternFlowDocument.cpp).
template <typename T> bool_t Try_ParseUnsignedInteger(const DATA_JSON_VALUE& value, const uint64_t maximum, T& outValue)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number() || value.Was_FloatingPointToken())
	{
		return false;
	}

	const double number = value.Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > static_cast<double>(maximum) || std::floor(number) != number)
	{
		return false;
	}

	outValue = static_cast<T>(number);

	return true;
}

// 호출 위치 · CValtanPatternFlowDocument::Validate (flowId에 flow.strFlowId 전달)
bool_t Try_ParseOrdinal(
	const string_view flowId,
	const string_view stableId,
	const initializer_list<string_view> kinds,
	const uint64_t maximum,
	uint64_t& outOrdinal)
{
	size_t ordinalOffset = string_view::npos;

	for (const string_view kind : kinds)
	{
		const string prefix = string(flowId) + "." + string(kind) + ".";

		if (stableId.starts_with(prefix) && stableId.size() == prefix.size() + 6u)
		{
			ordinalOffset = prefix.size();
			break;
		}
	}

	if (string_view::npos == ordinalOffset)
	{
		return false;
	}

	uint64_t ordinal = 0u;

	for (size_t index = ordinalOffset; index < stableId.size(); ++index)
	{
		const char character = stableId[index];

		if (character < '0' || character > '9')
		{
			return false;
		}

		ordinal = ordinal * 10u + static_cast<uint64_t>(character - '0');
	}

	// 판단 1. 직렬화된 식별자에서 순번을 해석해 유효한 ordinal만 출력한다.
	if (0u == ordinal || ordinal > maximum)
	{
		return false;
	}

	outOrdinal = ordinal;

	return true;
}

// 대표 호출 위치 · CValtanPatternFlowDocument::Add_Slot (flowId에 flow.strFlowId 전달)
// 접두사와 순번을 결합해 새 흐름 항목의 결정적인 식별자를 만든다.
string Build_OrdinalId(const string_view flowId, const string_view kind, const uint64_t ordinal)
{
	ostringstream output;
	output << flowId << "." << kind << "." << std::setw(6) << std::setfill('0') << ordinal;

	return output.str();
}

// 대표 호출 위치 · CValtanPatternFlowDocument::Connect_CompletedEdge
// flow.Nodes에서 strNodeId 값이 nodeId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const VALTAN_PATTERN_FLOW_NODE* Find_Node(const VALTAN_PATTERN_FLOW_DEFINITION& flow, const string_view nodeId)
{
	const auto found = std::find_if(
		flow.Nodes.begin(),
		flow.Nodes.end(),
		[nodeId](const VALTAN_PATTERN_FLOW_NODE& node)
		{
			return node.strNodeId == nodeId;
		});

	return flow.Nodes.end() == found ? nullptr : &*found;
}

// 대표 호출 위치 · CValtanPatternFlowDocument::Set_EntryNode (반환값을 edge에 저장)
// flow.Edges에서 strFromNodeId 값이 fromNodeId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const VALTAN_PATTERN_FLOW_EDGE* Find_CompletedEdge(
	const VALTAN_PATTERN_FLOW_DEFINITION& flow, const string_view fromNodeId)
{
	const auto found = std::find_if(
		flow.Edges.begin(),
		flow.Edges.end(),
		[fromNodeId](const VALTAN_PATTERN_FLOW_EDGE& edge)
		{
			return edge.strFromNodeId == fromNodeId && edge.eOutcome == VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED;
		});

	return flow.Edges.end() == found ? nullptr : &*found;
}

// 대표 호출 위치 · CValtanPatternFlowDocument::Parse_Text
// 현재 노드 표현을 이전 선형 슬롯 형식으로 투영해 호환 뷰가 읽을 순서와 기본 대기 시간을 채운다.
bool_t Build_LegacyProjection(VALTAN_PATTERN_FLOW_DEFINITION& flow)
{
	flow.iNextSlotOrdinal = flow.iNextNodeOrdinal;
	flow.iInterStepPursuitMs = flow.iDefaultPursuitMs;
	flow.Slots.clear();

	if (flow.strEntryNodeId.empty() || flow.Nodes.empty())
	{
		return false;
	}

	unordered_set<string> visited;
	string currentNodeId = flow.strEntryNodeId;

	while (true)
	{
		const VALTAN_PATTERN_FLOW_NODE* node = Find_Node(flow, currentNodeId);

		// 판단 1. visited의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 flow.Slots의 내용을 비운다.
		if (nullptr == node || !visited.insert(currentNodeId).second)
		{
			flow.Slots.clear();
			return false;
		}

		if (0u != node->iWatchdogMs)
		{
			flow.Slots.clear();
			return false;
		}

		flow.Slots.push_back({node->strNodeId, node->strPatternId});

		const VALTAN_PATTERN_FLOW_EDGE* edge = Find_CompletedEdge(flow, currentNodeId);

		// 판단 2. edge의 멤버 iMaxTraversals에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == edge)
		{
			break;
		}

		if (edge->iMaxTraversals.has_value())
		{
			flow.Slots.clear();
			return false;
		}

		currentNodeId = edge->strToNodeId;
	}

	if (visited.size() != flow.Nodes.size())
	{
		flow.Slots.clear();
		return false;
	}

	return true;
}

// 대표 호출 위치 · CValtanPatternFlowDocument::Remove_Slot (반환값을 admitted에 저장)
// 흐름이 참조할 수 있는 현재 발탄 패턴들의 인벤토리를 구성한다.
vector<string> Build_CurrentPatternInventory(const VALTAN_PATTERN_FLOW_DEFINITION& flow)
{
	vector<string> patternIds;
	unordered_set<string> seen;

	// 판단 1. patternIds에 넣을 값은 flow.Nodes의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_FLOW_NODE& node : flow.Nodes)
	{
		if (seen.insert(node.strPatternId).second)
		{
			patternIds.push_back(node.strPatternId);
		}
	}

	return patternIds;
}

// 대표 호출 위치 · CValtanPatternFlowDocument::Add_Slot
// 편집한 선형 슬롯 순서로부터 진입 노드와 다음 노드 연결을 다시 만든다.
bool_t Rebuild_LinearFlow(VALTAN_PATTERN_FLOW_DEFINITION& flow, const vector<string>& orderedNodeIds, string& outStatus)
{
	if (orderedNodeIds.empty() || orderedNodeIds.size() != flow.Nodes.size())
	{
		outStatus = "The compatibility Flow must retain every node.";
		return false;
	}

	unordered_map<string, VALTAN_PATTERN_FLOW_NODE> nodes;

	for (const VALTAN_PATTERN_FLOW_NODE& node : flow.Nodes)
	{
		// 판단 1. nodes의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!nodes.emplace(node.strNodeId, node).second)
		{
			outStatus = "The compatibility Flow contains duplicate nodes.";
			return false;
		}
	}

	unordered_map<string, VALTAN_PATTERN_FLOW_EDGE> oldOutgoing;

	for (const VALTAN_PATTERN_FLOW_EDGE& edge : flow.Edges)
	{
		oldOutgoing.emplace(edge.strFromNodeId, edge);
	}

	vector<VALTAN_PATTERN_FLOW_NODE> orderedNodes;
	orderedNodes.reserve(orderedNodeIds.size());

	// 판단 2. orderedNodes에 넣을 값은 orderedNodeIds의 각 항목에서 가져온다.
	for (const string& nodeId : orderedNodeIds)
	{
		const auto found = nodes.find(nodeId);

		// 판단 2-1. nodes의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (nodes.end() == found)
		{
			outStatus = "The compatibility Flow references a missing node.";
			return false;
		}

		orderedNodes.push_back(found->second);
	}

	vector<VALTAN_PATTERN_FLOW_EDGE> edges;
	edges.reserve(orderedNodes.size() - 1u);

	for (size_t index = 0u; index + 1u < orderedNodes.size(); ++index)
	{
		const string& fromNodeId = orderedNodes[index].strNodeId;
		VALTAN_PATTERN_FLOW_EDGE edge;
		const auto oldEdge = oldOutgoing.find(fromNodeId);

		if (oldOutgoing.end() != oldEdge)
		{
			edge = oldEdge->second;
		}
		else
		{
			if (flow.iNextEdgeOrdinal > MAX_EDGE_ORDINAL)
			{
				outStatus = "Valtan Boss Flow exhausted its stable edge ID range.";
				return false;
			}

			edge.strEdgeId = Build_OrdinalId(flow.strFlowId, "edge", flow.iNextEdgeOrdinal++);
			edge.iPursuitMs = flow.iDefaultPursuitMs;
		}

		edge.strFromNodeId = fromNodeId;
		edge.eOutcome = VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED;
		edge.strToNodeId = orderedNodes[index + 1u].strNodeId;
		edge.iMaxTraversals.reset();
		edges.push_back(std::move(edge));
	}

	flow.strEntryNodeId = orderedNodes.front().strNodeId;
	flow.Nodes = std::move(orderedNodes);
	flow.Edges = std::move(edges);

	if (!Build_LegacyProjection(flow))
	{
		outStatus = "Could not rebuild the ordered compatibility Flow.";
		return false;
	}

	return true;
}

// 호출 위치 · ValtanPatternFlowDocumentDetail::Build_Revision
// 입력 바이트의 SHA-256을 계산해 파일·문서 원본의 revision 대조에 사용한다.
bool_t Compute_Sha256(const string_view bytes, array<uint8_t, SHA256_BYTE_COUNT>& outDigest)
{
	// 판단 1. 입력 길이가 해시 API의 ULONG 표현 범위를 넘으면 잘린 길이로 해시하지 않는다. 제공자와 해시 객체
	// 초기화가 끝나야 원본 ID를 만들 수 있다.
	if (bytes.size() > static_cast<size_t>(ULONG_MAX))
	{
		return false;
	}

	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	DWORD objectSize = 0u;
	DWORD resultSize = 0u;
	vector<uint8_t> object;
	bool_t succeeded = false;

	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) < 0)
	{
		goto cleanup;
	}

	if (BCryptGetProperty(
			algorithm,
			BCRYPT_OBJECT_LENGTH,
			reinterpret_cast<PUCHAR>(&objectSize),
			sizeof(objectSize),
			&resultSize,
			0u) < 0 ||
		resultSize != sizeof(objectSize) || 0u == objectSize)
	{
		goto cleanup;
	}

	object.resize(objectSize);

	if (BCryptCreateHash(algorithm, &hash, object.data(), objectSize, nullptr, 0u, 0u) < 0)
	{
		goto cleanup;
	}

	if (BCryptHashData(
			hash,
			reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
			static_cast<ULONG>(bytes.size()),
			0u) < 0 ||
		BCryptFinishHash(hash, outDigest.data(), static_cast<ULONG>(outDigest.size()), 0u) < 0)
	{
		goto cleanup;
	}

	succeeded = true;

cleanup:
	if (nullptr != hash)
	{
		BCryptDestroyHash(hash);
	}

	if (nullptr != algorithm)
	{
		BCryptCloseAlgorithmProvider(algorithm, 0u);
	}

	return succeeded;
}

// 대표 호출 위치 · CValtanPatternFlowDocument::Compute_SourceRevision
// revision의 값을 출력 참조 outRevision로 옮긴다.
bool_t Build_Revision(const string_view bytes, string& outRevision)
{
	array<uint8_t, SHA256_BYTE_COUNT> digest{};

	if (!Compute_Sha256(bytes, digest))
	{
		return false;
	}

	constexpr char HEX[] = "0123456789abcdef";
	string revision;
	revision.reserve(digest.size() * 2u);

	// 판단 1. revision에 넣을 값은 digest의 각 항목에서 가져온다.
	for (const uint8_t byte : digest)
	{
		revision.push_back(HEX[(byte >> 4u) & 0x0fu]);
		revision.push_back(HEX[byte & 0x0fu]);
	}

	outRevision = std::move(revision);

	return true;
}

// 호출 위치 · CValtanPatternFlowDocument::Is_Dirty
// 두 패턴 흐름 문서의 저장 필드가 모두 같은지 비교해 변경 여부를 판단한다.
bool_t Documents_AreEqual(
	const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& left, const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& right)
{
	return left == right;
}
NS_END

using namespace ValtanPatternFlowDocumentDetail;

NS_BEGIN(Client)
// root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "flows", "flowId"도 각 필드 형식에 맞춰 읽는다.
// 검증 코드 호출 위치 · VerifyFlowDocumentV2AuthoringContract(ValtanCanonicalGraphContractTests.cpp).
bool_t CValtanPatternFlowDocument::Parse_Text(
	const string_view text, VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& outDocument, string& outStatus)
{
	DATA_JSON_PARSE_LIMITS limits;
	limits.iMaximumBytes = MAX_DOCUMENT_BYTES;
	limits.iMaximumDepth = 8u;
	// Root/flow metadata is bounded and every edge contributes at most one
	// object plus six scalar values.
	limits.iMaximumValues = 32u + MAX_NODES * 4u + MAX_EDGES * 7u;
	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError, limits) ||
		!Has_ExactProperties(root, {"schema", "formatVersion", "flows"}))
	{
		outStatus = "Valtan Boss Flow JSON is malformed or has unknown properties: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* flows = Required(root, "flows", DATA_JSON_TYPE::ARRAY);
	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged;

	if (nullptr == schema ||
		(schema->Get_String() != DOCUMENT_SCHEMA && schema->Get_String() != LEGACY_DOCUMENT_SCHEMA) ||
		nullptr == version || !Try_ParseUnsignedInteger(*version, DOCUMENT_VERSION, staged.iFormatVersion) ||
		staged.iFormatVersion != DOCUMENT_VERSION || nullptr == flows || 1u != flows->Get_Array().size())
	{
		outStatus = "Valtan Boss Flow header or version is invalid.";
		return false;
	}

	// 판단 2. flows->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& flowValue : flows->Get_Array())
	{
		if (!Has_ExactProperties(
				flowValue,
				{"flowId",
				 "entryNodeId",
				 "nextNodeOrdinal",
				 "nextEdgeOrdinal",
				 "defaultPursuitMs",
				 "maxTransitionsPerRun",
				 "nodes",
				 "edges"}))
		{
			outStatus = "Valtan Boss Flow row has unknown or missing properties.";
			return false;
		}

		const DATA_JSON_VALUE* flowId = Required(flowValue, "flowId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* entryNodeId = Required(flowValue, "entryNodeId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* nextNodeOrdinal = Required(flowValue, "nextNodeOrdinal", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* nextEdgeOrdinal = Required(flowValue, "nextEdgeOrdinal", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* defaultPursuit = Required(flowValue, "defaultPursuitMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* maxTransitions = Required(flowValue, "maxTransitionsPerRun", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* nodes = Required(flowValue, "nodes", DATA_JSON_TYPE::ARRAY);
		const DATA_JSON_VALUE* edges = Required(flowValue, "edges", DATA_JSON_TYPE::ARRAY);
		VALTAN_PATTERN_FLOW_DEFINITION stagedFlow;

		// 예외 1. 흐름 ID와 시작 노드 ID가 안정 문자열인지 먼저 확인한 다음 노드·간선의 다음 발급 번호를 범위 안에서
		// 읽는다.
		// 예외 2. 기본 추적 ms·최대 전환 수가 정수가 아니거나 노드·간선 배열이 없거나 상한을 넘으면 흐름의 하위 행을 읽지
		// 않는다.
		if (nullptr == flowId || !Is_StableId(flowId->Get_String()) || nullptr == entryNodeId ||
			!Is_StableId(entryNodeId->Get_String()) || nullptr == nextNodeOrdinal ||
			!Try_ParseUnsignedInteger(*nextNodeOrdinal, MAX_NODE_ORDINAL + 1u, stagedFlow.iNextNodeOrdinal) ||
			nullptr == nextEdgeOrdinal ||
			!Try_ParseUnsignedInteger(*nextEdgeOrdinal, MAX_EDGE_ORDINAL + 1u, stagedFlow.iNextEdgeOrdinal) ||
			nullptr == defaultPursuit ||
			!Try_ParseUnsignedInteger(
				*defaultPursuit,
				(numeric_limits<uint32_t>::max)(),
				stagedFlow.iDefaultPursuitMs) ||
			nullptr == maxTransitions ||
			!Try_ParseUnsignedInteger(
				*maxTransitions,
				(numeric_limits<uint32_t>::max)(),
				stagedFlow.iMaxTransitionsPerRun) ||
			nullptr == nodes || nodes->Get_Array().size() > MAX_NODES || nullptr == edges ||
			edges->Get_Array().size() > MAX_EDGES)
		{
			outStatus = "Valtan Boss Flow row is invalid or oversized.";
			return false;
		}

		stagedFlow.strFlowId = flowId->Get_String();
		stagedFlow.strEntryNodeId = entryNodeId->Get_String();
		stagedFlow.Nodes.reserve(nodes->Get_Array().size());

		// 판단 2-2. stagedFlow.Nodes에 넣을 값은 nodes->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& nodeValue : nodes->Get_Array())
		{
			if (!Has_ExactProperties(nodeValue, {"nodeId", "patternId", "watchdogMs"}))
			{
				outStatus = "Valtan Boss Flow node has unknown or missing properties.";
				return false;
			}

			const DATA_JSON_VALUE* nodeId = Required(nodeValue, "nodeId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* patternId = Required(nodeValue, "patternId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* watchdog = Required(nodeValue, "watchdogMs", DATA_JSON_TYPE::NUMBER);
			VALTAN_PATTERN_FLOW_NODE stagedNode;

			// 판단 2-2-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
			if (nullptr == nodeId || !Is_StableId(nodeId->Get_String()) || nullptr == patternId ||
				!Is_StableId(patternId->Get_String()) || nullptr == watchdog ||
				!Try_ParseUnsignedInteger(*watchdog, (numeric_limits<uint32_t>::max)(), stagedNode.iWatchdogMs))
			{
				outStatus = "Valtan Boss Flow node identity or watchdog is invalid.";
				return false;
			}

			stagedNode.strNodeId = nodeId->Get_String();
			stagedNode.strPatternId = patternId->Get_String();
			stagedFlow.Nodes.push_back(std::move(stagedNode));
		}

		stagedFlow.Edges.reserve(edges->Get_Array().size());

		// 판단 2-3. edges->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& edgeValue : edges->Get_Array())
		{
			const bool_t hasMaxTraversals = nullptr != edgeValue.Find("maxTraversals");

			if ((!hasMaxTraversals &&
				 !Has_ExactProperties(edgeValue, {"edgeId", "fromNodeId", "outcome", "toNodeId", "pursuitMs"})) ||
				(hasMaxTraversals &&
				 !Has_ExactProperties(
					 edgeValue,
					 {"edgeId", "fromNodeId", "outcome", "toNodeId", "pursuitMs", "maxTraversals"})))
			{
				outStatus = "Valtan Boss Flow edge has unknown or missing properties.";
				return false;
			}

			const DATA_JSON_VALUE* edgeId = Required(edgeValue, "edgeId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* fromNodeId = Required(edgeValue, "fromNodeId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* outcome = Required(edgeValue, "outcome", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* toNodeId = Required(edgeValue, "toNodeId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* pursuit = Required(edgeValue, "pursuitMs", DATA_JSON_TYPE::NUMBER);
			VALTAN_PATTERN_FLOW_EDGE stagedEdge;

			// 예외 1. 간선과 출발·도착 노드 ID가 모두 있어야 하고 완료된 노드만 다음으로 넘기는 COMPLETED 결과여야 한다.
			// 예외 2. 추적 ms까지 uint32로 읽을 수 있어야 한 간선이 완성된다. 어느 단계든 실패하면 이 간선을 거절한다.
			if (nullptr == edgeId || !Is_StableId(edgeId->Get_String()) || nullptr == fromNodeId ||
				!Is_StableId(fromNodeId->Get_String()) || nullptr == outcome || outcome->Get_String() != "COMPLETED" ||
				nullptr == toNodeId || !Is_StableId(toNodeId->Get_String()) || nullptr == pursuit ||
				!Try_ParseUnsignedInteger(*pursuit, (numeric_limits<uint32_t>::max)(), stagedEdge.iPursuitMs))
			{
				outStatus = "Valtan Boss Flow edge identity or timing is invalid.";
				return false;
			}

			stagedEdge.strEdgeId = edgeId->Get_String();
			stagedEdge.strFromNodeId = fromNodeId->Get_String();
			stagedEdge.strToNodeId = toNodeId->Get_String();

			if (hasMaxTraversals)
			{
				const DATA_JSON_VALUE* maximum = Required(edgeValue, "maxTraversals", DATA_JSON_TYPE::NUMBER);
				uint32_t stagedMaximum = 0u;

				if (nullptr == maximum ||
					!Try_ParseUnsignedInteger(*maximum, (numeric_limits<uint32_t>::max)(), stagedMaximum))
				{
					outStatus = "Valtan Boss Flow edge traversal cap is invalid.";
					return false;
				}

				stagedEdge.iMaxTraversals = stagedMaximum;
			}

			stagedFlow.Edges.push_back(std::move(stagedEdge));
		}

		(void)Build_LegacyProjection(stagedFlow);
		staged.Flows.push_back(std::move(stagedFlow));
	}

	outDocument = std::move(staged);
	outStatus = "Parsed Valtan Boss Flow authoring document.";

	return true;
}

// 호출 위치 · CBalanceTool::Get_ValtanBattlePatternsPreview(BalanceTool.cpp)
// text, outRevision를 Build_Revision에 넘겨 그 결과를 반환한다.
bool_t CValtanPatternFlowDocument::Compute_SourceRevision(const string_view text, string& outRevision)
{
	return Build_Revision(text, outRevision);
}

// 패턴·노드·간선 식별자와 실행 제약 등 흐름 문서의 관계가 유효한지 확인한다.
bool_t CValtanPatternFlowDocument::Validate(
	const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& document, const vector<string>& admittedPatternIds, string& outStatus)
{
	if (DOCUMENT_VERSION != document.iFormatVersion || 1u != document.Flows.size())
	{
		outStatus = "Valtan Boss Flow document version or flow count is invalid.";
		return false;
	}

	unordered_set<string> admitted;
	admitted.reserve(admittedPatternIds.size());

	for (const string& patternId : admittedPatternIds)
	{
		// 판단 1. admitted의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_StableId(patternId) || !admitted.insert(patternId).second)
		{
			outStatus = "Valtan Boss Flow inventory is empty, invalid, or duplicate.";
			return false;
		}
	}

	if (admitted.empty())
	{
		outStatus = "Valtan Boss Flow inventory is empty, invalid, or duplicate.";
		return false;
	}

	const VALTAN_PATTERN_FLOW_DEFINITION& flow = document.Flows.front();

	// 판단 2. flow.Nodes에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (flow.Nodes.empty())
	{
		outStatus = "The default Valtan Flow must contain at least one node.";
		return false;
	}

	// 예외 1. 흐름과 진입 노드의 ID, 기본 추적 시간 및 실행당 최대 전환 수가 허용 범위여야 한다.
	// 예외 2. 노드·간선 발급 번호와 실제 목록 크기를 함께 확인한다. 비었거나 상한을 벗어난 필수 노드로 실행 그래프를 만들지
	// 않는다.
	if (flow.strFlowId != DEFAULT_FLOW_ID || !Is_StableId(flow.strEntryNodeId) ||
		flow.iDefaultPursuitMs < MIN_INTER_STEP_PURSUIT_MS || flow.iDefaultPursuitMs > MAX_INTER_STEP_PURSUIT_MS ||
		flow.iMaxTransitionsPerRun < MIN_TRANSITIONS_PER_RUN || flow.iMaxTransitionsPerRun > MAX_TRANSITIONS_PER_RUN ||
		0u == flow.iNextNodeOrdinal || flow.iNextNodeOrdinal > MAX_NODE_ORDINAL + 1u || 0u == flow.iNextEdgeOrdinal ||
		flow.iNextEdgeOrdinal > MAX_EDGE_ORDINAL + 1u || flow.Nodes.size() > MAX_NODES || flow.Edges.size() > MAX_EDGES)
	{
		outStatus = "Valtan Boss Flow identity, limits, default pursuit, or size is invalid.";
		return false;
	}

	unordered_map<string, const VALTAN_PATTERN_FLOW_NODE*> nodesById;
	unordered_set<uint64_t> nodeOrdinals;
	nodesById.reserve(flow.Nodes.size());
	nodeOrdinals.reserve(flow.Nodes.size());
	uint64_t maximumNodeOrdinal = 0u;
	size_t entryCinematicCount = 0u;

	for (const VALTAN_PATTERN_FLOW_NODE& node : flow.Nodes)
	{
		uint64_t ordinal = 0u;

		// 예외 1. 노드 ID에서 이 흐름이 발급한 slot/node 번호를 읽고 번호와 전체 ID의 중복을 따로 검사한다.
		// 예외 2. 패턴은 허용 목록에 있어야 하고 감시 시간은 0으로 끄거나 허용 ms 범위여야 한다. 실패한 노드는 흐름을 실행할
		// 수 없다.
		if (!Is_StableId(node.strNodeId) ||
			!Try_ParseOrdinal(flow.strFlowId, node.strNodeId, {"slot", "node"}, MAX_NODE_ORDINAL, ordinal) ||
			!nodeOrdinals.insert(ordinal).second || !nodesById.emplace(node.strNodeId, &node).second ||
			!Is_StableId(node.strPatternId) || !admitted.contains(node.strPatternId) ||
			(0u != node.iWatchdogMs &&
			 (node.iWatchdogMs < MIN_NODE_WATCHDOG_MS || node.iWatchdogMs > MAX_NODE_WATCHDOG_MS)))
		{
			outStatus =
				"Valtan Boss Flow node is duplicate, malformed, outside watchdog limits, or not in All Effects inventory.";
			return false;
		}

		maximumNodeOrdinal = (std::max)(maximumNodeOrdinal, ordinal);

		if (OPTIONAL_ENTRY_PATTERN_ID == node.strPatternId)
		{
			++entryCinematicCount;

			if (node.strNodeId != flow.strEntryNodeId)
			{
				outStatus = "The optional entry cinematic must be the Flow entry node.";
				return false;
			}
		}
	}

	if (!nodesById.contains(flow.strEntryNodeId))
	{
		outStatus = "Valtan Boss Flow entryNodeId is dangling.";
		return false;
	}

	if (entryCinematicCount > 1u)
	{
		outStatus = "The optional entry cinematic may occur only once.";
		return false;
	}

	if (flow.iNextNodeOrdinal <= maximumNodeOrdinal)
	{
		outStatus = "Valtan Boss Flow nextNodeOrdinal would reuse a stable node ID.";
		return false;
	}

	unordered_set<string> edgeIds;
	unordered_map<string, const VALTAN_PATTERN_FLOW_EDGE*> outgoing;
	edgeIds.reserve(flow.Edges.size());
	outgoing.reserve(flow.Edges.size());
	uint64_t maximumEdgeOrdinal = 0u;

	for (const VALTAN_PATTERN_FLOW_EDGE& edge : flow.Edges)
	{
		uint64_t ordinal = 0u;

		// 예외 1. 간선 번호·전체 ID가 유일하고 결과가 COMPLETED여야 한다. 양쪽 노드가 실재하며 같은 출발에서 두 갈래로
		// 결정되지 않도록 출발 키도 한 번만 등록한다.
		// 예외 2. 추적 ms가 범위 밖이거나 선택적 최대 통과 횟수가 0·상한 초과면 실행 그래프를 거절한다.
		if (!Is_StableId(edge.strEdgeId) ||
			!Try_ParseOrdinal(flow.strFlowId, edge.strEdgeId, {"edge"}, MAX_EDGE_ORDINAL, ordinal) ||
			!edgeIds.insert(edge.strEdgeId).second || edge.eOutcome != VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED ||
			!nodesById.contains(edge.strFromNodeId) || !nodesById.contains(edge.strToNodeId) ||
			!outgoing.emplace(edge.strFromNodeId, &edge).second || edge.iPursuitMs < MIN_EDGE_PURSUIT_MS ||
			edge.iPursuitMs > MAX_INTER_STEP_PURSUIT_MS ||
			(edge.iMaxTraversals.has_value() &&
			 (0u == *edge.iMaxTraversals || *edge.iMaxTraversals > MAX_EDGE_TRAVERSALS)))
		{
			outStatus =
				"Valtan Boss Flow edge is duplicate, dangling, non-deterministic, or outside timing/traversal limits.";
			return false;
		}

		if (entryCinematicCount > 0u && edge.strToNodeId == flow.strEntryNodeId)
		{
			outStatus = "The entry cinematic node cannot be targeted by another edge.";
			return false;
		}

		maximumEdgeOrdinal = (std::max)(maximumEdgeOrdinal, ordinal);
	}

	if (flow.iNextEdgeOrdinal <= maximumEdgeOrdinal)
	{
		outStatus = "Valtan Boss Flow nextEdgeOrdinal would reuse a stable edge ID.";
		return false;
	}

	/* With one COMPLETED edge per node, the entry walk is the entire
	   executable topology. A repeated target is the one cycle-closing
	   back-edge and must own the only finite traversal cap. */
	unordered_set<string> reachable;
	reachable.reserve(flow.Nodes.size());
	reachable.insert(flow.strEntryNodeId);

	const VALTAN_PATTERN_FLOW_EDGE* cycleClosingEdge = nullptr;
	string currentNodeId = flow.strEntryNodeId;

	while (true)
	{
		const auto edgeAt = outgoing.find(currentNodeId);

		// 판단 4. outgoing의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (outgoing.end() == edgeAt)
		{
			break;
		}

		const VALTAN_PATTERN_FLOW_EDGE* edge = edgeAt->second;

		if (reachable.contains(edge->strToNodeId))
		{
			cycleClosingEdge = edge;
			break;
		}

		reachable.insert(edge->strToNodeId);
		currentNodeId = edge->strToNodeId;
	}

	if (reachable.size() != flow.Nodes.size())
	{
		outStatus = "Valtan Boss Flow contains an unreachable node or edge.";
		return false;
	}

	for (const VALTAN_PATTERN_FLOW_EDGE& edge : flow.Edges)
	{
		const bool_t isCycleClosingEdge = &edge == cycleClosingEdge;

		// 판단 5. edge.iMaxTraversals가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
		if ((isCycleClosingEdge && !edge.iMaxTraversals.has_value()) ||
			(!isCycleClosingEdge && edge.iMaxTraversals.has_value()))
		{
			outStatus = "Only a cycle-closing back-edge may own maxTraversals, and every back-edge must be capped.";
			return false;
		}
	}

	/* Simulate the deterministic cursor. A capped back-edge becomes a
	   terminal hold when exhausted; maxTransitionsPerRun must not pre-empt
	   the authored terminal. */
	unordered_map<string, uint32_t> traversalCounts;
	currentNodeId = flow.strEntryNodeId;
	uint32_t transitionCount = 0u;

	while (true)
	{
		const auto edgeAt = outgoing.find(currentNodeId);

		if (outgoing.end() == edgeAt)
		{
			break;
		}

		const VALTAN_PATTERN_FLOW_EDGE& edge = *edgeAt->second;
		uint32_t& traversals = traversalCounts[edge.strEdgeId];

		if (edge.iMaxTraversals.has_value() && traversals >= *edge.iMaxTraversals)
		{
			break;
		}

		if (transitionCount >= flow.iMaxTransitionsPerRun)
		{
			outStatus = "Valtan Boss Flow cannot reach its terminal within maxTransitionsPerRun.";
			return false;
		}

		++traversals;
		++transitionCount;
		currentNodeId = edge.strToNodeId;
	}

	outStatus = "Validated Valtan Boss Flow v2: " + std::to_string(flow.Nodes.size()) + " node(s), " +
				std::to_string(flow.Edges.size()) + " edge(s).";

	return true;
}

string CValtanPatternFlowDocument::Serialize_Text(const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& document)
{
	// 판단 1. 패턴 흐름의 순서·노드·연결 설정을 저장할 JSON 텍스트로 직렬화한다.
	ostringstream output;
	output << "{\n"
		   << "  \"schema\": \"" << DOCUMENT_SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << document.iFormatVersion << ",\n"
		   << "  \"flows\": [\n";

	for (size_t flowIndex = 0u; flowIndex < document.Flows.size(); ++flowIndex)
	{
		const VALTAN_PATTERN_FLOW_DEFINITION& flow = document.Flows[flowIndex];
		output << "    {\n"
			   << "      \"flowId\": \"" << CDataJson::Escape(flow.strFlowId) << "\",\n"
			   << "      \"entryNodeId\": \"" << CDataJson::Escape(flow.strEntryNodeId) << "\",\n"
			   << "      \"nextNodeOrdinal\": " << flow.iNextNodeOrdinal << ",\n"
			   << "      \"nextEdgeOrdinal\": " << flow.iNextEdgeOrdinal << ",\n"
			   << "      \"defaultPursuitMs\": " << flow.iDefaultPursuitMs << ",\n"
			   << "      \"maxTransitionsPerRun\": " << flow.iMaxTransitionsPerRun << ",\n"
			   << "      \"nodes\": [\n";

		for (size_t nodeIndex = 0u; nodeIndex < flow.Nodes.size(); ++nodeIndex)
		{
			const VALTAN_PATTERN_FLOW_NODE& node = flow.Nodes[nodeIndex];
			output << "        { \"nodeId\": \"" << CDataJson::Escape(node.strNodeId) << "\", \"patternId\": \""
				   << CDataJson::Escape(node.strPatternId) << "\", \"watchdogMs\": " << node.iWatchdogMs << " }"
				   << (nodeIndex + 1u < flow.Nodes.size() ? "," : "") << "\n";
		}

		output << "      ],\n"
			   << "      \"edges\": [\n";

		for (size_t edgeIndex = 0u; edgeIndex < flow.Edges.size(); ++edgeIndex)
		{
			const VALTAN_PATTERN_FLOW_EDGE& edge = flow.Edges[edgeIndex];
			output << "        { \"edgeId\": \"" << CDataJson::Escape(edge.strEdgeId) << "\", \"fromNodeId\": \""
				   << CDataJson::Escape(edge.strFromNodeId) << "\", \"outcome\": \"COMPLETED\", \"toNodeId\": \""
				   << CDataJson::Escape(edge.strToNodeId) << "\", \"pursuitMs\": " << edge.iPursuitMs;

			if (edge.iMaxTraversals.has_value())
			{
				output << ", \"maxTraversals\": " << *edge.iMaxTraversals;
			}

			output << " }" << (edgeIndex + 1u < flow.Edges.size() ? "," : "") << "\n";
		}

		output << "      ]\n"
			   << "    }" << (flowIndex + 1u < document.Flows.size() ? "," : "") << "\n";
	}

	output << "  ]\n}\n";

	return output.str();
}

// 직접 호출 · CValtanBossTool::Reload_Graph(ValtanBossTool.cpp)
// 호출자가 준 시퀀스 ID·실행 모드·패턴 순서를 검증해 정본 흐름과 원본 revision의 편집 기준을 구성한다.
bool_t CValtanPatternFlowDocument::Load_CanonicalSequence(
	const string_view sequenceId,
	const string_view mode,
	const uint32_t interStepPursuitMs,
	const vector<uint32_t>& transitionPursuitMs,
	const vector<string>& patternIds,
	const vector<string>& admittedPatternIds,
	string& outStatus)
{
	outStatus.clear();

	// 예외 1. 시퀀스의 안정 ID와 지원 순서/체력 줄 모드, 비어 있지 않은 패턴 목록과 노드 상한을 확인한다.
	// 예외 2. 기본 추적 ms는 범위 안이고 전환 간격은 패턴 수보다 하나 적어야 한다. 간격 하나라도 허용 범위 밖이면 이
	// 순서를 채택하지 않는다.
	if (!Is_StableId(sequenceId) || ("ORDERED_ONCE_THEN_IDLE" != mode && "HEALTH_BAR_ROTATIONS" != mode) ||
		patternIds.empty() || patternIds.size() > MAX_NODES || interStepPursuitMs < MIN_INTER_STEP_PURSUIT_MS ||
		interStepPursuitMs > MAX_INTER_STEP_PURSUIT_MS || transitionPursuitMs.size() + 1u != patternIds.size() ||
		!std::all_of(
			transitionPursuitMs.begin(),
			transitionPursuitMs.end(),
			[](const uint32_t pursuitMs)
			{
				return pursuitMs >= MIN_EDGE_PURSUIT_MS && pursuitMs <= MAX_INTER_STEP_PURSUIT_MS;
			}))
	{
		outStatus = "Canonical gameplay scriptedSequence identity, mode, size, or pursuit interval is invalid.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged;
	staged.iFormatVersion = DOCUMENT_VERSION;
	VALTAN_PATTERN_FLOW_DEFINITION flow;
	flow.strFlowId = string(DEFAULT_FLOW_ID);
	flow.iDefaultPursuitMs = interStepPursuitMs;
	flow.iInterStepPursuitMs = interStepPursuitMs;
	flow.iMaxTransitionsPerRun = 255u;
	flow.iNextNodeOrdinal = 1u;
	flow.iNextEdgeOrdinal = 1u;
	vector<string> orderedNodeIds;
	orderedNodeIds.reserve(patternIds.size());
	flow.Nodes.reserve(patternIds.size());

	// 판단 2. orderedNodeIds에 넣을 값은 patternIds의 각 항목에서 가져온다.
	for (const string& patternId : patternIds)
	{
		const string nodeId = Build_OrdinalId(flow.strFlowId, "slot", flow.iNextNodeOrdinal++);
		orderedNodeIds.push_back(nodeId);
		flow.Nodes.push_back({nodeId, patternId, 0u});
	}

	if (!Rebuild_LinearFlow(flow, orderedNodeIds, outStatus))
	{
		return false;
	}

	for (size_t index = 0u; index < transitionPursuitMs.size(); ++index)
	{
		flow.Edges[index].iPursuitMs = transitionPursuitMs[index];
	}

	if (!Build_LegacyProjection(flow))
	{
		outStatus = "Canonical gameplay scriptedSequence could not project its transition pursuit intervals.";
		return false;
	}

	staged.Flows.push_back(std::move(flow));

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	ostringstream identity;
	identity << sequenceId << '\n' << mode << '\n' << interStepPursuitMs << '\n';

	for (size_t index = 0u; index < patternIds.size(); ++index)
	{
		identity << patternIds[index] << '\n';

		// 판단 3. index를 transitionPursuitMs의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (index < transitionPursuitMs.size())
		{
			identity << transitionPursuitMs[index] << '\n';
		}
	}

	string revision;

	if (!Build_Revision(identity.str(), revision))
	{
		outStatus = "Could not compute the canonical gameplay scriptedSequence revision.";
		return false;
	}

	m_Baseline = staged;
	m_Draft = std::move(staged);
	m_strSourceRevision = std::move(revision);
	m_bReady = true;
	m_bExternalConflict = false;
	outStatus = "Loaded the canonical Valtan.gameplay.json scriptedSequence revision " + m_strSourceRevision + ".";

	return true;
}

// 저장 시 기준 revision이 여전히 같은지 확인한다. 문서 미준비나 외부 충돌이 있으면 상태에 이유를 남긴다.
bool_t CValtanPatternFlowDocument::Verify_SourceRevision(string& outStatus)
{
	outStatus.clear();

	// 판단 1. 재생을 요청할 때는 불러 둔 그래프의 리비전으로 서버와 대조한다.
	// 외부 변경 충돌이 남아 있다면 현재 편집 상태가 어느 저작본인지 보장할 수 없어 재로드를 요구한다.
	if (!m_bReady || m_strSourceRevision.empty() || m_bExternalConflict)
	{
		outStatus = "Canonical gameplay scriptedSequence must be reloaded before Server playback.";
		return false;
	}

	outStatus = "Canonical gameplay scriptedSequence is pinned to the staged graph revision.";

	return true;
}

// 현재 발탄 흐름 정의를 확인하고 선택한 흐름에 슬롯을 추가한 결과를 상태 문자열에 기록한다.
// 직접 호출 위치 · CValtanBossTool::Render_AddPatternPopup(ValtanBossTool.cpp).
bool_t CValtanPatternFlowDocument::Add_Slot(
	const string_view patternId, const vector<string>& admittedPatternIds, string& outSlotId, string& outStatus)
{
	outStatus.clear();

	const VALTAN_PATTERN_FLOW_DEFINITION* current = Get_DefaultFlow();

	if (nullptr == current || !Has_LegacyLinearProjection(*current) || current->Nodes.size() >= MAX_NODES ||
		current->iNextNodeOrdinal > MAX_NODE_ORDINAL ||
		admittedPatternIds.end() == std::find(admittedPatternIds.begin(), admittedPatternIds.end(), patternId))
	{
		outStatus =
			"Valtan Boss Flow cannot add this pattern, is not a linear compatibility graph, or has reached 255 nodes.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	const string nodeId = Build_OrdinalId(flow.strFlowId, "node", flow.iNextNodeOrdinal);
	const bool_t bEntryPattern = OPTIONAL_ENTRY_PATTERN_ID == patternId;
	flow.Nodes.push_back({nodeId, string(patternId), DEFAULT_NODE_WATCHDOG_MS});
	vector<string> orderedNodeIds;
	orderedNodeIds.reserve(flow.Slots.size() + 1u);

	// 판단 1. orderedNodeIds에 넣을 값은 flow.Slots의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_FLOW_SLOT& slot : flow.Slots)
	{
		orderedNodeIds.push_back(slot.strSlotId);
	}

	if (bEntryPattern)
	{
		orderedNodeIds.insert(orderedNodeIds.begin(), nodeId);
	}
	else
	{
		/* Authoring convenience: a newly chosen Pattern becomes Pattern 01 so
		   Restart Flow can test it immediately.  The optional entrance
		   cinematic remains the immutable entry when it is present. */
		const auto insertAt = !flow.Slots.empty() && OPTIONAL_ENTRY_PATTERN_ID == flow.Slots.front().strPatternId
								  ? std::next(orderedNodeIds.begin())
								  : orderedNodeIds.begin();

		orderedNodeIds.insert(insertAt, nodeId);
	}

	++flow.iNextNodeOrdinal;

	if (!Rebuild_LinearFlow(flow, orderedNodeIds, outStatus))
	{
		return false;
	}

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outSlotId = nodeId;
	outStatus =
		"Added " + string(patternId) + " as " + nodeId +
		(bEntryPattern ? " at the Flow entry node." : " at Pattern 01 (after the entrance cinematic when present).");

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
// 지정한 흐름 슬롯을 목적 위치로 옮겨 실행 순서를 변경한다.
bool_t CValtanPatternFlowDocument::Move_Slot(
	const string_view slotId, const int32_t delta, const vector<string>& admittedPatternIds, string& outStatus)
{
	outStatus.clear();

	const VALTAN_PATTERN_FLOW_DEFINITION* current =
		m_bReady && 1u == m_Draft.Flows.size() ? &m_Draft.Flows.front() : nullptr;

	// 판단 1. current의 멤버 Slots에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == current || !Has_LegacyLinearProjection(*current) || (delta != -1 && delta != 1))
	{
		outStatus = "Valtan Boss Flow move requires a loaded linear graph and delta -1 or +1.";
		return false;
	}

	const auto found = std::find_if(
		current->Slots.begin(),
		current->Slots.end(),
		[slotId](const VALTAN_PATTERN_FLOW_SLOT& slot)
		{
			return slot.strSlotId == slotId;
		});

	// 판단 2. current->Slots의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == current->Slots.end())
	{
		outStatus = "Valtan Boss Flow slot no longer exists.";
		return false;
	}

	const ptrdiff_t source = found - current->Slots.begin();
	const ptrdiff_t destination = source + delta;

	if (destination < 0 || destination >= static_cast<ptrdiff_t>(current->Slots.size()))
	{
		outStatus = "Valtan Boss Flow slot is already at that boundary.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	vector<string> orderedNodeIds;
	orderedNodeIds.reserve(flow.Slots.size());

	// 판단 3. orderedNodeIds에 넣을 값은 flow.Slots의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_FLOW_SLOT& slot : flow.Slots)
	{
		orderedNodeIds.push_back(slot.strSlotId);
	}

	std::iter_swap(orderedNodeIds.begin() + source, orderedNodeIds.begin() + destination);

	if (!Rebuild_LinearFlow(flow, orderedNodeIds, outStatus))
	{
		return false;
	}

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outStatus = "Moved Valtan Boss Flow slot " + string(slotId) + ".";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSlotList(ValtanBossTool.cpp)
// 선택 슬롯을 제거하고 남은 항목의 선형 순서·연결을 갱신한다.
bool_t CValtanPatternFlowDocument::Remove_Slot(const string_view slotId, string& outStatus)
{
	outStatus.clear();

	const VALTAN_PATTERN_FLOW_DEFINITION* current =
		m_bReady && 1u == m_Draft.Flows.size() ? &m_Draft.Flows.front() : nullptr;

	// 판단 1. current의 멤버 Slots에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == current || !Has_LegacyLinearProjection(*current))
	{
		outStatus = "Valtan Boss Flow must be a loaded linear graph before removing a node.";
		return false;
	}

	const auto found = std::find_if(
		current->Slots.begin(),
		current->Slots.end(),
		[slotId](const VALTAN_PATTERN_FLOW_SLOT& slot)
		{
			return slot.strSlotId == slotId;
		});

	// 판단 2. current->Slots의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == current->Slots.end())
	{
		outStatus = "Valtan Boss Flow node no longer exists.";
		return false;
	}

	if (1u == current->Slots.size())
	{
		outStatus = "The default Valtan Flow must retain at least one node.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	flow.Nodes.erase(
		std::remove_if(
			flow.Nodes.begin(),
			flow.Nodes.end(),
			[slotId](const VALTAN_PATTERN_FLOW_NODE& node)
			{
				return node.strNodeId == slotId;
			}),
		flow.Nodes.end());
	vector<string> orderedNodeIds;
	orderedNodeIds.reserve(current->Slots.size() - 1u);

	// 판단 3. orderedNodeIds에 넣을 값은 current->Slots의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_FLOW_SLOT& slot : current->Slots)
	{
		if (slot.strSlotId != slotId)
		{
			orderedNodeIds.push_back(slot.strSlotId);
		}
	}

	if (!Rebuild_LinearFlow(flow, orderedNodeIds, outStatus))
	{
		return false;
	}

	const vector<string> admitted = Build_CurrentPatternInventory(flow);

	if (!Validate(staged, admitted, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outStatus = "Removed Valtan Boss Flow node " + string(slotId) + ".";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
// 연속된 흐름 단계 사이의 추적 시간을 밀리초로 설정한다.
bool_t CValtanPatternFlowDocument::Set_InterStepPursuitMs(const uint32_t milliseconds, string& outStatus)
{
	outStatus.clear();

	const VALTAN_PATTERN_FLOW_DEFINITION* current =
		m_bReady && 1u == m_Draft.Flows.size() ? &m_Draft.Flows.front() : nullptr;

	if (nullptr == current || milliseconds < MIN_INTER_STEP_PURSUIT_MS || milliseconds > MAX_INTER_STEP_PURSUIT_MS)
	{
		outStatus = "Valtan Boss Flow pursuit interval must be 100..10000 ms.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	flow.iDefaultPursuitMs = milliseconds;

	// 판단 1. 단계 사이 추적 시간은 ms 범위를 먼저 확인한다. 선형 호환 뷰가 있는 흐름은 후보에 함께 반영해 검증된
	// 값만 현재 문서로 교체한다.
	if (Has_LegacyLinearProjection(*current))
	{
		for (VALTAN_PATTERN_FLOW_EDGE& edge : flow.Edges)
		{
			edge.iPursuitMs = milliseconds;
		}
	}

	(void)Build_LegacyProjection(flow);

	const vector<string> admitted = Build_CurrentPatternInventory(flow);

	if (!Validate(staged, admitted, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outStatus = "Updated every Valtan Boss Flow transition pursuit interval.";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
bool_t CValtanPatternFlowDocument::Set_NodeWatchdogMs(
	const string_view nodeId, const uint32_t milliseconds, const vector<string>& admittedPatternIds, string& outStatus)
{
	// 판단 1. 지정 노드가 한 번 실행될 때 적용할 최대 대기 시간을 설정한다.
	outStatus.clear();

	if (!m_bReady ||
		(0u != milliseconds && (milliseconds < MIN_NODE_WATCHDOG_MS || milliseconds > MAX_NODE_WATCHDOG_MS)))
	{
		outStatus = "Node watchdog must be disabled (0) or within 1000..300000 ms.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	const auto found = std::find_if(
		flow.Nodes.begin(),
		flow.Nodes.end(),
		[nodeId](const VALTAN_PATTERN_FLOW_NODE& node)
		{
			return node.strNodeId == nodeId;
		});

	if (flow.Nodes.end() == found)
	{
		outStatus = "Valtan Boss Flow node no longer exists.";
		return false;
	}

	found->iWatchdogMs = milliseconds;
	(void)Build_LegacyProjection(flow);

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outStatus = "Updated Valtan Boss Flow node watchdog.";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
// 한 실행에서 허용할 최대 전이 수를 지정해 순환 경로의 진행을 제한한다.
bool_t CValtanPatternFlowDocument::Set_MaxTransitionsPerRun(
	const uint32_t transitions, const vector<string>& admittedPatternIds, string& outStatus)
{
	outStatus.clear();

	// 판단 1. 한 회차의 최대 전환 수는 흐름 무한 반복을 제한한다. 허용 범위 안에서 변경한 후보 전체가 현재 패턴
	// 집합으로 검증돼야 적용한다.
	if (!m_bReady || transitions < MIN_TRANSITIONS_PER_RUN || transitions > MAX_TRANSITIONS_PER_RUN)
	{
		outStatus = "Flow transition watchdog must be within 1..4096 transitions.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	staged.Flows.front().iMaxTransitionsPerRun = transitions;

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outStatus = "Updated Valtan Boss Flow transition watchdog.";

	return true;
}

// 기준 노드 뒤에 새 흐름 노드를 삽입하고 생성한 ID를 outNodeId에 전달한다. 입력 시 출력 ID와 상태를 먼저 비운다.
// 직접 호출 위치 · CValtanBossTool::Render_AddPatternNodePopup(ValtanBossTool.cpp), VerifyFlowDocumentV2AuthoringContract(ValtanCanonicalGraphContractTests.cpp).
bool_t CValtanPatternFlowDocument::Insert_Node_After(
	const string_view afterNodeId,
	const string_view patternId,
	const vector<string>& admittedPatternIds,
	string& outNodeId,
	string& outStatus)
{
	outNodeId.clear();
	outStatus.clear();

	const VALTAN_PATTERN_FLOW_DEFINITION* current = Get_DefaultFlow();

	if (nullptr == current || current->Nodes.size() >= MAX_NODES || current->Edges.size() >= MAX_EDGES ||
		current->iNextNodeOrdinal > MAX_NODE_ORDINAL || current->iNextEdgeOrdinal > MAX_EDGE_ORDINAL ||
		admittedPatternIds.end() == std::find(admittedPatternIds.begin(), admittedPatternIds.end(), patternId))
	{
		outStatus = "Valtan Boss Flow cannot insert this Pattern or has reached its graph limits.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();

	// 판단 1. 선택 노드 뒤에 새 패턴을 붙이기 전에 노드 상한과 선택 가능한 패턴을 확인한다. 선택적 진입 전용 패턴은
	// 기존 노드와 중복되지 않게 따로 검사한다.
	if (OPTIONAL_ENTRY_PATTERN_ID == patternId)
	{
		const auto existingEntrance = std::find_if(
			flow.Nodes.begin(),
			flow.Nodes.end(),
			[](const VALTAN_PATTERN_FLOW_NODE& node)
			{
				return OPTIONAL_ENTRY_PATTERN_ID == node.strPatternId;
			});

		if (flow.Nodes.end() != existingEntrance)
		{
			outStatus = "The optional entrance cinematic is already the Flow entry node.";
			return false;
		}

		/* The entrance is not an ordinary repeatable combat node. Insert it
		   ahead of the current entry and preserve the complete existing graph
		   behind one deterministic COMPLETED edge. */
		const string insertedNodeId = Build_OrdinalId(flow.strFlowId, "node", flow.iNextNodeOrdinal++);
		const string insertedEdgeId = Build_OrdinalId(flow.strFlowId, "edge", flow.iNextEdgeOrdinal++);
		const string previousEntryId = flow.strEntryNodeId;
		flow.Nodes.insert(flow.Nodes.begin(), {insertedNodeId, string(patternId), DEFAULT_NODE_WATCHDOG_MS});
		flow.Edges.push_back(
			{insertedEdgeId,
			 insertedNodeId,
			 VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED,
			 previousEntryId,
			 flow.iDefaultPursuitMs,
			 nullopt});
		flow.strEntryNodeId = insertedNodeId;
		(void)Build_LegacyProjection(flow);

		if (!Validate(staged, admittedPatternIds, outStatus))
		{
			return false;
		}

		m_Draft = std::move(staged);
		outNodeId = insertedNodeId;
		outStatus = "Inserted " + string(patternId) + " as the Flow entry node before " + previousEntryId + ".";
		return true;
	}

	auto after = flow.Nodes.end();

	if (!afterNodeId.empty())
	{
		after = std::find_if(
			flow.Nodes.begin(),
			flow.Nodes.end(),
			[afterNodeId](const VALTAN_PATTERN_FLOW_NODE& node)
			{
				return node.strNodeId == afterNodeId;
			});
	}
	else
	{
		after = std::find_if(
			flow.Nodes.begin(),
			flow.Nodes.end(),
			[&flow](const VALTAN_PATTERN_FLOW_NODE& node)
			{
				return flow.Edges.end() == std::find_if(
											   flow.Edges.begin(),
											   flow.Edges.end(),
											   [&node](const VALTAN_PATTERN_FLOW_EDGE& edge)
											   {
												   return edge.strFromNodeId == node.strNodeId;
											   });
			});
	}

	if (flow.Nodes.end() == after)
	{
		outStatus = afterNodeId.empty() ? "The graph has no terminal node. Remove its repeat edge before appending."
										: "The selected Valtan Boss Flow node no longer exists.";
		return false;
	}

	const string insertedNodeId = Build_OrdinalId(flow.strFlowId, "node", flow.iNextNodeOrdinal++);
	const string afterId = after->strNodeId;
	flow.Nodes.insert(std::next(after), {insertedNodeId, string(patternId), DEFAULT_NODE_WATCHDOG_MS});

	auto outgoing = std::find_if(
		flow.Edges.begin(),
		flow.Edges.end(),
		[&afterId](const VALTAN_PATTERN_FLOW_EDGE& edge)
		{
			return edge.strFromNodeId == afterId;
		});
	VALTAN_PATTERN_FLOW_EDGE insertedEdge;
	insertedEdge.strEdgeId = Build_OrdinalId(flow.strFlowId, "edge", flow.iNextEdgeOrdinal++);
	insertedEdge.eOutcome = VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED;

	if (flow.Edges.end() == outgoing)
	{
		insertedEdge.strFromNodeId = afterId;
		insertedEdge.strToNodeId = insertedNodeId;
		insertedEdge.iPursuitMs = flow.iDefaultPursuitMs;
	}
	else
	{
		insertedEdge.strFromNodeId = insertedNodeId;
		insertedEdge.strToNodeId = outgoing->strToNodeId;
		insertedEdge.iPursuitMs = outgoing->iPursuitMs;
		insertedEdge.iMaxTraversals = outgoing->iMaxTraversals;
		outgoing->strToNodeId = insertedNodeId;
		outgoing->iMaxTraversals.reset();
	}

	flow.Edges.push_back(std::move(insertedEdge));
	(void)Build_LegacyProjection(flow);

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outNodeId = insertedNodeId;
	outStatus = "Inserted " + string(patternId) + " as " + insertedNodeId + " after " + afterId + ".";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
// 그래프에서 지정 노드와 관련 연결을 제거한다.
bool_t CValtanPatternFlowDocument::Remove_Node(
	const string_view nodeId, const vector<string>& admittedPatternIds, string& outStatus)
{
	outStatus.clear();

	const VALTAN_PATTERN_FLOW_DEFINITION* current = Get_DefaultFlow();

	if (nullptr == current || current->Nodes.size() <= 1u)
	{
		outStatus = "The default Valtan Flow must retain at least one node.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	const auto node = std::find_if(
		flow.Nodes.begin(),
		flow.Nodes.end(),
		[nodeId](const VALTAN_PATTERN_FLOW_NODE& candidate)
		{
			return candidate.strNodeId == nodeId;
		});

	// 판단 1. flow.Nodes의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (flow.Nodes.end() == node)
	{
		outStatus = "The selected Valtan Boss Flow node no longer exists.";
		return false;
	}

	const auto outgoing = std::find_if(
		flow.Edges.begin(),
		flow.Edges.end(),
		[nodeId](const VALTAN_PATTERN_FLOW_EDGE& edge)
		{
			return edge.strFromNodeId == nodeId;
		});
	const bool_t hasUsableOutgoing = flow.Edges.end() != outgoing && outgoing->strToNodeId != nodeId;
	const VALTAN_PATTERN_FLOW_EDGE outgoingCopy = hasUsableOutgoing ? *outgoing : VALTAN_PATTERN_FLOW_EDGE{};

	vector<VALTAN_PATTERN_FLOW_EDGE> rebuiltEdges;
	rebuiltEdges.reserve(flow.Edges.size());

	// 판단 2. rebuiltEdges에 넣을 값은 flow.Edges의 각 항목에서 가져온다.
	for (VALTAN_PATTERN_FLOW_EDGE edge : flow.Edges)
	{
		if (edge.strFromNodeId == nodeId)
		{
			continue;
		}

		if (edge.strToNodeId == nodeId)
		{
			if (!hasUsableOutgoing)
			{
				continue;
			}

			edge.strToNodeId = outgoingCopy.strToNodeId;

			if (outgoingCopy.iMaxTraversals.has_value())
			{
				edge.iPursuitMs = outgoingCopy.iPursuitMs;
				edge.iMaxTraversals = outgoingCopy.iMaxTraversals;
			}
		}

		rebuiltEdges.push_back(std::move(edge));
	}

	if (flow.strEntryNodeId == nodeId)
	{
		if (!hasUsableOutgoing)
		{
			outStatus = "The Flow entry node has no successor to promote before removal.";
			return false;
		}

		flow.strEntryNodeId = outgoingCopy.strToNodeId;
	}

	flow.Nodes.erase(node);
	flow.Edges = std::move(rebuiltEdges);
	(void)Build_LegacyProjection(flow);

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outStatus = "Removed Valtan Boss Flow node " + string(nodeId) + " and rejoined its deterministic path.";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
// 흐름을 시작할 진입 노드를 지정한다.
bool_t CValtanPatternFlowDocument::Set_EntryNode(
	const string_view nodeId, const vector<string>& admittedPatternIds, string& outStatus)
{
	outStatus.clear();

	const VALTAN_PATTERN_FLOW_DEFINITION* current = Get_DefaultFlow();

	// 판단 1. current의 멤버 Nodes에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == current)
	{
		outStatus = "Load the Valtan Boss Flow before changing its start node.";
		return false;
	}

	const auto selected = std::find_if(
		current->Nodes.begin(),
		current->Nodes.end(),
		[nodeId](const VALTAN_PATTERN_FLOW_NODE& node)
		{
			return node.strNodeId == nodeId;
		});

	// 판단 2. current->Nodes의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (current->Nodes.end() == selected)
	{
		outStatus = "The selected Valtan Boss Flow node no longer exists.";
		return false;
	}

	// 판단 3. 요청한 식별자와 이미 적용한 식별자가 같으면 대상 교체 작업을 반복할 필요가 없다.
	if (current->strEntryNodeId == nodeId)
	{
		outStatus = "The selected node is already the Valtan Boss Flow start.";
		return true;
	}

	const auto entrance = std::find_if(
		current->Nodes.begin(),
		current->Nodes.end(),
		[](const VALTAN_PATTERN_FLOW_NODE& node)
		{
			return OPTIONAL_ENTRY_PATTERN_ID == node.strPatternId;
		});

	if (current->Nodes.end() != entrance)
	{
		outStatus = "Remove the optional entrance cinematic before choosing a different start node.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	const auto cappedEdge = std::find_if(
		flow.Edges.begin(),
		flow.Edges.end(),
		[](const VALTAN_PATTERN_FLOW_EDGE& edge)
		{
			return edge.iMaxTraversals.has_value();
		});

	if (flow.Edges.end() != cappedEdge)
	{
		const uint32_t cap = *cappedEdge->iMaxTraversals;
		cappedEdge->iMaxTraversals.reset();

		const auto closesAtNewEntry = std::find_if(
			flow.Edges.begin(),
			flow.Edges.end(),
			[nodeId](const VALTAN_PATTERN_FLOW_EDGE& edge)
			{
				return edge.strToNodeId == nodeId;
			});

		if (flow.Edges.end() == closesAtNewEntry)
		{
			outStatus =
				"This repeat graph cannot rotate to the selected start node without breaking its finite back-edge.";
			return false;
		}

		closesAtNewEntry->iMaxTraversals = cap;
		flow.strEntryNodeId = string(nodeId);
	}
	else
	{
		vector<string> orderedNodeIds;
		orderedNodeIds.reserve(flow.Nodes.size());
		string cursor = flow.strEntryNodeId;

		while (!cursor.empty())
		{
			if (orderedNodeIds.end() != std::find(orderedNodeIds.begin(), orderedNodeIds.end(), cursor))
			{
				break;
			}

			orderedNodeIds.push_back(cursor);

			const VALTAN_PATTERN_FLOW_EDGE* edge = Find_CompletedEdge(flow, cursor);
			cursor = nullptr == edge ? string{} : edge->strToNodeId;
		}

		if (orderedNodeIds.size() != flow.Nodes.size())
		{
			outStatus = "The current Flow path cannot be rotated because it is not one admitted acyclic chain.";
			return false;
		}

		const auto start = std::find(orderedNodeIds.begin(), orderedNodeIds.end(), nodeId);
		std::rotate(orderedNodeIds.begin(), start, orderedNodeIds.end());

		unordered_map<string, VALTAN_PATTERN_FLOW_NODE> nodesById;
		unordered_map<string, VALTAN_PATTERN_FLOW_EDGE> edgesBySource;

		for (const VALTAN_PATTERN_FLOW_NODE& node : flow.Nodes)
		{
			nodesById.emplace(node.strNodeId, node);
		}

		for (const VALTAN_PATTERN_FLOW_EDGE& edge : flow.Edges)
		{
			edgesBySource.emplace(edge.strFromNodeId, edge);
		}

		vector<VALTAN_PATTERN_FLOW_NODE> orderedNodes;
		vector<VALTAN_PATTERN_FLOW_EDGE> orderedEdges;
		orderedNodes.reserve(orderedNodeIds.size());
		orderedEdges.reserve(orderedNodeIds.size() - 1u);

		// 판단 4. orderedNodes에 넣을 값은 orderedNodeIds의 각 항목에서 가져온다.
		for (const string& orderedNodeId : orderedNodeIds)
		{
			orderedNodes.push_back(nodesById.at(orderedNodeId));
		}

		for (size_t index = 0u; index + 1u < orderedNodeIds.size(); ++index)
		{
			VALTAN_PATTERN_FLOW_EDGE edge;
			const auto oldEdge = edgesBySource.find(orderedNodeIds[index]);

			if (edgesBySource.end() != oldEdge)
			{
				edge = oldEdge->second;
			}
			else
			{
				if (flow.iNextEdgeOrdinal > MAX_EDGE_ORDINAL)
				{
					outStatus = "Valtan Boss Flow exhausted its stable edge ID range.";
					return false;
				}

				edge.strEdgeId = Build_OrdinalId(flow.strFlowId, "edge", flow.iNextEdgeOrdinal++);
				edge.iPursuitMs = flow.iDefaultPursuitMs;
			}

			edge.strFromNodeId = orderedNodeIds[index];
			edge.strToNodeId = orderedNodeIds[index + 1u];
			edge.eOutcome = VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED;
			edge.iMaxTraversals.reset();
			orderedEdges.push_back(std::move(edge));
		}

		flow.strEntryNodeId = string(nodeId);
		flow.Nodes = std::move(orderedNodes);
		flow.Edges = std::move(orderedEdges);
	}

	(void)Build_LegacyProjection(flow);

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outStatus =
		"Set Valtan Boss Flow start node to " + string(nodeId) + " and preserved one deterministic reachable path.";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
// 원본 노드가 완료된 뒤 진행할 대상 노드로 간선을 연결한다.
bool_t CValtanPatternFlowDocument::Connect_CompletedEdge(
	const string_view fromNodeId,
	const string_view toNodeId,
	const uint32_t pursuitMs,
	const uint32_t maximumTraversals,
	const vector<string>& admittedPatternIds,
	string& outEdgeId,
	string& outStatus)
{
	outEdgeId.clear();
	outStatus.clear();

	const VALTAN_PATTERN_FLOW_DEFINITION* current = Get_DefaultFlow();

	if (nullptr == current || current->Edges.size() >= MAX_EDGES || current->iNextEdgeOrdinal > MAX_EDGE_ORDINAL ||
		pursuitMs < MIN_EDGE_PURSUIT_MS || pursuitMs > MAX_INTER_STEP_PURSUIT_MS || 0u == maximumTraversals ||
		maximumTraversals > MAX_EDGE_TRAVERSALS)
	{
		outStatus = "A Flow link needs 0..10000 ms pursuit and 1..255 finite back-edge traversals.";
		return false;
	}

	if (nullptr == Find_Node(*current, fromNodeId) || nullptr == Find_Node(*current, toNodeId))
	{
		outStatus = "A Flow link endpoint no longer exists.";
		return false;
	}

	// 판단 1. 한 노드가 끝났을 때 다음으로 갈 곳은 하나로 정해야 한다.
	// 기존 COMPLETED 연결이 있으면 새 연결을 덧붙이지 않고 먼저 원래 연결을 지우도록 한다.
	if (nullptr != Find_CompletedEdge(*current, fromNodeId))
	{
		outStatus =
			"The source node already owns its deterministic COMPLETED edge. Remove that edge before reconnecting.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	const string edgeId = Build_OrdinalId(flow.strFlowId, "edge", flow.iNextEdgeOrdinal++);
	flow.Edges.push_back(
		{edgeId,
		 string(fromNodeId),
		 VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED,
		 string(toNodeId),
		 pursuitMs,
		 maximumTraversals});
	(void)Build_LegacyProjection(flow);

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outEdgeId = edgeId;
	outStatus = "Connected finite Valtan Boss Flow back-edge " + edgeId +
				" (maxTraversals=" + std::to_string(maximumTraversals) + ").";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
// 선택한 간선을 제거해 두 노드 사이의 해당 전이를 끊는다.
bool_t CValtanPatternFlowDocument::Remove_Edge(
	const string_view edgeId, const vector<string>& admittedPatternIds, string& outStatus)
{
	outStatus.clear();

	const VALTAN_PATTERN_FLOW_DEFINITION* current = Get_DefaultFlow();

	if (nullptr == current)
	{
		outStatus = "Load the Valtan Boss Flow before removing an edge.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	const auto edge = std::find_if(
		flow.Edges.begin(),
		flow.Edges.end(),
		[edgeId](const VALTAN_PATTERN_FLOW_EDGE& candidate)
		{
			return candidate.strEdgeId == edgeId;
		});

	// 판단 1. 지울 간선을 stable ID로 찾은 뒤 후보 흐름에서만 먼저 제거한다. 남은 연결이 유효해야 교체하므로
	// 잘못된 삭제가 실행 흐름을 끊지 않는다.
	if (flow.Edges.end() == edge)
	{
		outStatus = "The selected Valtan Boss Flow edge no longer exists.";
		return false;
	}

	flow.Edges.erase(edge);
	(void)Build_LegacyProjection(flow);

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		outStatus =
			"Removing this edge would orphan part of the graph. Remove its nodes or reconnect atomically instead: " +
			outStatus;
		return false;
	}

	m_Draft = std::move(staged);
	outStatus = "Removed Valtan Boss Flow edge " + string(edgeId) + ".";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
// 지정 간선을 따라갈 때 적용할 추적 구간을 밀리초로 설정한다.
bool_t CValtanPatternFlowDocument::Set_EdgePursuitMs(
	const string_view edgeId, const uint32_t pursuitMs, const vector<string>& admittedPatternIds, string& outStatus)
{
	outStatus.clear();

	// 판단 1. 추적 시간은 간선 하나의 ms 값이다. 해당 ID의 간선과 허용 범위를 확인하고 전체 흐름 검증을 통과한
	// 후보만 반영한다.
	if (!m_bReady || pursuitMs < MIN_EDGE_PURSUIT_MS || pursuitMs > MAX_INTER_STEP_PURSUIT_MS)
	{
		outStatus = "Flow edge pursuit must be within 0..10000 ms.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	const auto edge = std::find_if(
		flow.Edges.begin(),
		flow.Edges.end(),
		[edgeId](const VALTAN_PATTERN_FLOW_EDGE& candidate)
		{
			return candidate.strEdgeId == edgeId;
		});

	if (flow.Edges.end() == edge)
	{
		outStatus = "The selected Valtan Boss Flow edge no longer exists.";
		return false;
	}

	edge->iPursuitMs = pursuitMs;
	(void)Build_LegacyProjection(flow);

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outStatus = "Updated Valtan Boss Flow edge pursuit.";

	return true;
}

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
bool_t CValtanPatternFlowDocument::Set_EdgeMaxTraversals(
	const string_view edgeId,
	const uint32_t maximumTraversals,
	const vector<string>& admittedPatternIds,
	string& outStatus)
{
	// 판단 1. 지정 간선을 한 실행에서 몇 번까지 통과할 수 있는지 설정한다.
	outStatus.clear();

	if (!m_bReady || 0u == maximumTraversals || maximumTraversals > MAX_EDGE_TRAVERSALS)
	{
		outStatus = "Flow back-edge traversals must be within 1..255.";
		return false;
	}

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT staged = m_Draft;
	VALTAN_PATTERN_FLOW_DEFINITION& flow = staged.Flows.front();
	const auto edge = std::find_if(
		flow.Edges.begin(),
		flow.Edges.end(),
		[edgeId](const VALTAN_PATTERN_FLOW_EDGE& candidate)
		{
			return candidate.strEdgeId == edgeId;
		});

	if (flow.Edges.end() == edge)
	{
		outStatus = "The selected Valtan Boss Flow edge no longer exists.";
		return false;
	}

	edge->iMaxTraversals = maximumTraversals;
	(void)Build_LegacyProjection(flow);

	if (!Validate(staged, admittedPatternIds, outStatus))
	{
		return false;
	}

	m_Draft = std::move(staged);
	outStatus = "Updated finite Valtan Boss Flow repeat traversal cap.";

	return true;
}

// 노드가 있고 슬롯 수가 노드 수와 같아 기존 선형 목록 형태로 확인할 수 있는지 검사한다.
bool CValtanPatternFlowDocument::Has_LegacyLinearProjection(const VALTAN_PATTERN_FLOW_DEFINITION& flow) noexcept
{
	return !flow.Nodes.empty() && flow.Slots.size() == flow.Nodes.size();
}

// 편집 중인 패턴 흐름이 저장 기준 문서와 달라졌는지 확인한다.
bool_t CValtanPatternFlowDocument::Is_Dirty() const noexcept
{
	return m_bReady && !Documents_AreEqual(m_Baseline, m_Draft);
}

// 호출 위치 · CValtanPatternFlowDocument::Add_Slot
// 준비된 편집 문서에서 기본 흐름을 조회한다.
const Client::VALTAN_PATTERN_FLOW_DEFINITION* CValtanPatternFlowDocument::Get_DefaultFlow() const noexcept
{
	return m_bReady && 1u == m_Draft.Flows.size() ? &m_Draft.Flows.front() : nullptr;
}

// 직접 호출 · CValtanBossTool::Normalize_CurrentFlowSelection(ValtanBossTool.cpp)
// 저장 기준 문서가 유효하고 기본 흐름이 하나일 때 그 흐름의 주소를 빌려준다.
const Client::VALTAN_PATTERN_FLOW_DEFINITION* CValtanPatternFlowDocument::Get_SavedDefaultFlow() const noexcept
{
	return m_bReady && 1u == m_Baseline.Flows.size() ? &m_Baseline.Flows.front() : nullptr;
}
NS_END
