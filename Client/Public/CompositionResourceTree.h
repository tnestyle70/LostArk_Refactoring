#pragma once

// 통합 리소스의 분류 트리 자료형과 정렬·목록 표시·drag 전달에 사용하는 공용 함수를 선언한다.

// Client 이름 공간과 공통 선언을 사용한다.
#include "Client_Defines.h"
// 편집 UI에서 공유하는 엔진 기본 선언을 유지한다.
#include "Engine_Defines.h"
// 불변 transfer snapshot의 shared_ptr 타입을 사용한다.
#include "imgui.h"
#include "CompositionEditing.h"

// leaf 그리기와 drag snapshot 캡처를 호출자의 callback으로 받는다.

// 분류 표시명과 ImGui 식별 경로를 값으로 보관한다.

// 자식 노드와 leaf index 목록을 노드가 소유한다.

NS_BEGIN(Client)

enum class COMPOSITION_TRACK : uint8_t;
enum class COMPOSITION_CATEGORY : uint8_t;

// 한 Resources 패널을 그리는 동안 탭바와 열린 탭을 소유한다. 각 세션은 돌려받은 트랙의 본문만 그린다.
class CCompositionResourceTabBar final
{
public:
	CCompositionResourceTabBar& operator=(const CCompositionResourceTabBar&) = delete;
	CCompositionResourceTabBar(const char* id, COMPOSITION_CATEGORY category);
	CCompositionResourceTabBar(const CCompositionResourceTabBar&) = delete;
	~CCompositionResourceTabBar();

	// 이전 본문을 닫고 지원 트랙을 등록 순서로 제출한다. 요청 탭이 실제 열리는 프레임에만 선택 요청을 소비한다.
	optional<COMPOSITION_TRACK> Next_VisibleTrack(optional<COMPOSITION_TRACK>& requestedTrack);

private:
	COMPOSITION_CATEGORY m_Category;
	size_t m_NextTab = 0u;
	bool m_BarOpen = false;
	bool m_ItemOpen = false;

};

// 호출자가 읽은 catalog snapshot의 분류 트리다. leaf는 해당 snapshot의 index이며 파일 I/O는 하지 않는다.
// 각 Workbench가 자기 catalog에 대해 트리를 만들고 같은 그리기 함수를 사용한다.
// CompositionResourceTree.cpp의 InsertResourceTree에서 지역 선언에 쓰고, RenderResourceTree에서 매개변수로 받는다.
struct COMPOSITION_RESOURCE_TREE_NODE final
{
	string strSegment;
	string strStablePath;
	vector<size_t> LeafIndices;
	vector<COMPOSITION_RESOURCE_TREE_NODE> Children;
	size_t iRecursiveLeafCount = 0u;
	// 이 node의 직접 leaf callback이 모두 한 줄 Selectable일 때만 clipper를 쓴다.
	// callback 안에서 자식 TreeNode나 여러 행을 그리는 기존 호출자는 false를 넘긴다.
	bool bSingleLineLeaves = false;
};

// 분류 경로의 빈 segment를 건너뛰고 필요한 노드를 만든 뒤 leaf index를 추가한다.
// 대표 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Render_SequenceBrowser (Root에 m_AnimationPanel.resourceTree 전달)
void InsertResourceTree(
	COMPOSITION_RESOURCE_TREE_NODE& Root,
	const vector<string>& CategorySegments,
	size_t iLeafIndex,
	bool bSingleLineLeaf = false);

// 자식 이름을 정렬하고 하위 leaf 수를 계산해 저장한다. leaf 자체 순서는 유지한다.
// 대표 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Render_SequenceBrowser (Node에 m_AnimationPanel.resourceTree 전달)
size_t FinalizeResourceTree(COMPOSITION_RESOURCE_TREE_NODE& Node);

// 트리는 화면에 보이는 행 번호만 정한다. 소유자가 메서드와 인수를 직접 넘기며 목록 전체에서 같은 참조를 사용한다.
template <class Render, class... Args>
void Render_ResourceLeaves(const COMPOSITION_RESOURCE_TREE_NODE& Node, const Render& render, Args&... args)
{
	// 판단 1. 폴더 구조와 스크롤 높이는 유지하면서 viewport 밖 leaf의 label/ID 해석과 callback을 건너뛴다.
	// drag source는 화면 밖으로 이동해도 살아 있어야 하므로 drag 중에는 이전 제출 경로를 사용한다.
	if (Node.bSingleLineLeaves && ImGui::GetDragDropPayload() == nullptr &&
		Node.LeafIndices.size() <= static_cast<size_t>((numeric_limits<int>::max)()))
	{
		ImGuiListClipper Clipper;

		Clipper.Begin(static_cast<int>(Node.LeafIndices.size()), ImGui::GetTextLineHeightWithSpacing());

		while (Clipper.Step())
		{
			for (int Index = Clipper.DisplayStart; Index < Clipper.DisplayEnd; ++Index)
			{
				std::invoke(render, args..., Node.LeafIndices[static_cast<size_t>(Index)]);
			}
		}
	}
	else
	{
		for (const size_t iLeafIndex : Node.LeafIndices)
		{
			std::invoke(render, args..., iLeafIndex);
		}
	}
}

template <class Render, class... Args>
void RenderResourceTree(
	const COMPOSITION_RESOURCE_TREE_NODE& Node, const char* emptyMessage, const Render& render, Args&... args)
{
	for (const COMPOSITION_RESOURCE_TREE_NODE& Child : Node.Children)
	{
		ImGui::PushID(Child.strStablePath.c_str());
		// 판단 1. 검색으로 leaf 개수가 바뀌어도 분류 경로를 ImGui ID로 유지한다.
		if (ImGui::TreeNodeEx(
				"##ResourceCategory",
				ImGuiTreeNodeFlags_SpanAvailWidth,
				"%s (%zu)",
				Child.strSegment.c_str(),
				Child.iRecursiveLeafCount))
		{
			RenderResourceTree(Child, emptyMessage, render, args...);
			ImGui::TreePop();
		}
		ImGui::PopID();
	}

	Render_ResourceLeaves(Node, render, args...);

	if (emptyMessage && Node.iRecursiveLeafCount == 0u)
	{
		ImGui::TextDisabled("%s", emptyMessage);
	}
}

// 이전 워크벤치의 편집 명령도 위와 같은 트리 순회와 스크롤 범위를 사용한다.
void RenderResourceTree(
	const COMPOSITION_RESOURCE_TREE_NODE& Node,
	const function<void(size_t)>& RenderLeaf,
	const char* emptyMessage = nullptr);

// 사용자 정의 분류 UI에서도 동일한 leaf clipping 계약을 재사용한다. Children은 방문하지 않는다.
// 대표 호출 위치 · CompositionResourceTree.cpp의 RenderResourceTree
void RenderResourceTreeLeaves(const COMPOSITION_RESOURCE_TREE_NODE& Node, const function<void(size_t)>& RenderLeaf);

// 드래그가 시작되었을 때만 복사본을 만든다. 트리를 순회하는 동안에는 행과 이름을 빌려 쓴다.
template <class Capture, class... Args>
void Offer_ResourceDrag(const char* label, const Capture& capture, const Args&... args)
{
	// 판단 1. Get_DragToken 호출은 BeginDragDropSource 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (!ImGui::BeginDragDropSource())
	{
		return;
	}

	const ImGuiPayload* active = ImGui::GetDragDropPayload();

	auto& clipboard = CCompositionClipboard::Get();
	if (!active || !active->IsDataType(COMPOSITION_RESOURCE_DRAG_PAYLOAD))
	{
		clipboard.Begin_Drag(capture ? capture(args...) : COMPOSITION_TRANSFER{});
	}

	const auto token = clipboard.Get_DragToken();
	if (const auto snapshot = clipboard.Read_Drag(token))
	{
		ImGui::SetDragDropPayload(COMPOSITION_RESOURCE_DRAG_PAYLOAD, &token, sizeof(token), ImGuiCond_Once);
		ImGui::TextUnformatted(label ? label : snapshot->label.c_str());
		ImGui::TextDisabled("Drop in the destination Sequencer or Box Detail.");
	}
	else
	{
		ImGui::TextDisabled("This resource cannot be transferred.");
	}

	ImGui::EndDragDropSource();
}

// resource 항목 직후 호출한다. drag 시작 때 불변 snapshot을 한 번 받아 보관한다.
// ImGui에는 원본 객체 주소 대신 token만 전달한다.
// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_EffectResources
void Offer_CompositionResourceDrag(const char* label, const function<COMPOSITION_TRANSFER()>& capture);

// 현재 창에서 전달 완료된 token이 일치할 때 불변 snapshot의 공유 참조를 반환한다. 아니면 빈 참조다.
// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
COMPOSITION_TRANSFER Accept_CompositionResourceDropInWindow();

NS_END
