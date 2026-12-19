// 리소스 목록을 분류 트리로 구성·정렬하고 검색된 잎 목록과 drag 전달 UI를 그린다.

// 트리 표시와 drag source/target·payload 검사를 사용한다.
#include "CompositionEditing.h"
#include "Client_StdDefines.h"
#include "imgui.h"
#include "CompositionResourceTree.h"
#include "CompositionModel.h"

// 분류 검색·정렬과 drop 영역 최소 크기를 계산한다.

// 추가한 vector의 마지막 자식 iterator를 구한다.

// ImGui clipper의 int 개수 경계를 넘는 입력은 기존 순회로 안전하게 처리한다.

NS_BEGIN(Client)

CCompositionResourceTabBar::CCompositionResourceTabBar(const char* id, const COMPOSITION_CATEGORY category)
	: m_Category(category), m_BarOpen(ImGui::BeginTabBar(id))
{
}

CCompositionResourceTabBar::~CCompositionResourceTabBar()
{
	// 판단 1. 발탄 Effect의 편집으로 현재 패턴이 교체되면 세션은 순회를 바로 끝낸다. 이 경우에도 열린 ImGui 항목을 짝지어 닫는다.
	if (m_ItemOpen)
	{
		ImGui::EndTabItem();
	}

	if (m_BarOpen)
	{
		ImGui::EndTabBar();
	}
}

optional<Client::COMPOSITION_TRACK> CCompositionResourceTabBar::Next_VisibleTrack(
	optional<COMPOSITION_TRACK>& requestedTrack)
{
	if (!m_BarOpen)
	{
		return nullopt;
	}

	if (m_ItemOpen)
	{
		ImGui::EndTabItem();
		m_ItemOpen = false;
	}

	while (m_NextTab < COMPOSITION_RESOURCE_TABS.size())
	{
		const auto& tab = COMPOSITION_RESOURCE_TABS[m_NextTab++];

		if (!tab.Supports(m_Category))
		{
			continue;
		}

		const bool requested = requestedTrack == tab.eTrack;
		const auto flags = requested ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;

		// 판단 1. m_ItemOpen 갱신은 BeginTabItem 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (!ImGui::BeginTabItem(Get_CompositionTrackInfo(tab.eTrack).pLabel, nullptr, flags))
		{
			continue;
		}

		m_ItemOpen = true;

		if (requested)
		{
			requestedTrack.reset();
		}

		return tab.eTrack;
	}

	return nullopt;
}

NS_END

// 새 resource drag에서만 캡처하고 token을 발행한다. callback이 빈 참조를 주면 payload를 만들지 않는다.
void Client::Offer_CompositionResourceDrag(const char* label, const function<COMPOSITION_TRANSFER()>& capture)
{
	Offer_ResourceDrag(label, capture);
}

// payload 형식·전달 완료·크기·현재 token을 모두 확인한 뒤 보관된 snapshot 참조를 복사한다.
Client::COMPOSITION_TRANSFER Client::Accept_CompositionResourceDropInWindow()
{
	const ImGuiPayload* active = ImGui::GetDragDropPayload();

	if (!active || !active->IsDataType(COMPOSITION_RESOURCE_DRAG_PAYLOAD))
	{
		return {};
	}

	// 판단 1. resource drag가 있을 때만 창 내용 영역 크기의 비대화형 ImGui 항목을 만든다.
	// drop 검사 뒤 원래 cursor 위치로 돌려놓는다.
	const ImVec2 cursor = ImGui::GetCursorScreenPos();
	const ImVec2 position = ImGui::GetWindowPos();
	const ImVec2 size = ImGui::GetWindowSize();
	const ImVec2 padding = ImGui::GetStyle().WindowPadding;
	ImGui::SetCursorScreenPos({position.x + padding.x, position.y + padding.y});
	ImGui::Dummy({(std::max)(1.f, size.x - 2.f * padding.x), (std::max)(1.f, size.y - 2.f * padding.y)});

	COMPOSITION_TRANSFER result;

	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(COMPOSITION_RESOURCE_DRAG_PAYLOAD))
		{
			if (payload->IsDelivery() && payload->DataSize == sizeof(uint64_t))
			{
				result = CCompositionClipboard::Get().Read_Drag(*static_cast<const uint64_t*>(payload->Data));
			}
		}

		ImGui::EndDragDropTarget();
	}

	ImGui::SetCursorScreenPos(cursor);

	return result;
}

// 호출 위치 · ValtanWorkbenchDetail::InsertEffectResourcePaths(ValtanActionWorkbench.cpp)
// pNode->Children에서 strSegment 값이 Segment와 일치하는 항목을 찾는다.
void Client::InsertResourceTree(
	COMPOSITION_RESOURCE_TREE_NODE& Root,
	const vector<string>& CategorySegments,
	const size_t iLeafIndex,
	const bool bSingleLineLeaf)
{
	COMPOSITION_RESOURCE_TREE_NODE* pNode = &Root;

	string strPath;

	// 판단 1. pNode->Children에 넣을 값은 CategorySegments의 각 항목에서 가져온다.
	for (const string& Segment : CategorySegments)
	{
		if (Segment.empty())
		{
			continue;
		}

		if (!strPath.empty())
		{
			strPath += '/';
		}

		strPath += Segment;

		auto Child = std::ranges::find(pNode->Children, Segment, &COMPOSITION_RESOURCE_TREE_NODE::strSegment);

		if (pNode->Children.end() == Child)
		{
			COMPOSITION_RESOURCE_TREE_NODE NewChild;

			NewChild.strSegment = Segment;
			NewChild.strStablePath = strPath;

			pNode->Children.push_back(std::move(NewChild));

			Child = std::prev(pNode->Children.end());
		}

		pNode = &*Child;
	}

	pNode->bSingleLineLeaves = (pNode->LeafIndices.empty() || pNode->bSingleLineLeaves) && bSingleLineLeaf;
	pNode->LeafIndices.push_back(iLeafIndex);
}

size_t Client::FinalizeResourceTree(COMPOSITION_RESOURCE_TREE_NODE& Node)
{
	std::ranges::sort(Node.Children, {}, &COMPOSITION_RESOURCE_TREE_NODE::strSegment);

	Node.iRecursiveLeafCount = Node.LeafIndices.size();

	// 판단 1. Node.Children에는 개별 적용 대상이 들어 있다. Node.iRecursiveLeafCount 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (COMPOSITION_RESOURCE_TREE_NODE& Child : Node.Children)
	{
		Node.iRecursiveLeafCount += FinalizeResourceTree(Child);
	}

	return Node.iRecursiveLeafCount;
}

void Client::RenderResourceTreeLeaves(
	const COMPOSITION_RESOURCE_TREE_NODE& Node, const function<void(size_t)>& RenderLeaf)
{
	Render_ResourceLeaves(Node, RenderLeaf);
}

void Client::RenderResourceTree(
	const COMPOSITION_RESOURCE_TREE_NODE& Node, const function<void(size_t)>& RenderLeaf, const char* emptyMessage)
{
	RenderResourceTree(Node, emptyMessage, RenderLeaf);
}
