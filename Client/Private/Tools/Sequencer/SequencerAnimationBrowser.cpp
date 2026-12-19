// 설치 clip 목록의 필터·선택·미리보기 요청을 관리한다. 재생과 저장은 현재 문서와 미리보기 소유자에 전달한다.
#include "SequencerAnimationBrowser.h"
#include "Client_StdDefines.h"
#include "CompositionEditing.h"
#include "SequencerDocument.h"
#include "imgui.h"
#include <cctype>

NS_BEGIN(Client)

static bool Equal_IgnoreCase(unsigned char left, unsigned char right)
{
	return std::tolower(left) == std::tolower(right);
}

CSequencerAnimationBrowser::CSequencerAnimationBrowser(
	const vector<COMPOSITION_ANIMATION_RESOURCE>& clips, const string& status, function<bool()> hasPreviewRoute)
	: m_HasPreviewRoute(std::move(hasPreviewRoute)), m_AnimationResources(clips)
{
	Refresh_AnimationResourceView(true, status);
}

// 세션의 기존 Animation tree 바로 뒤에서 호출한다. 별도 Library/검색창을 만들지 않고
// 같은 검색어와 선택 세션을 사용하므로 Append가 현재 보이는 Composition을 대상으로 한다.
bool CSequencerAnimationBrowser::Render(
	ISequencerDocument& document, COMPOSITION_CATEGORY category, const char* query, bool refresh, string& editStatus)
{
	m_bResourceRefreshRequested |= refresh;
	bool animationResourceFocused = false;
	const bool hasPreviewRoute = m_HasPreviewRoute && m_HasPreviewRoute();
	const bool omitBoss = category != COMPOSITION_CATEGORY::CHARACTER;

	const string_view requestedQuery = query ? query : "";

	if (m_bAnimationResourceTreeDirty || m_AnimationResourceQuery != requestedQuery ||
		m_bAnimationResourceTreeOmitsBoss != omitBoss)
	{
		COMPOSITION_RESOURCE_TREE_NODE tree;

		for (size_t index = 0u; index < m_AnimationResources.size(); ++index)
		{
			const auto& resource = m_AnimationResources[index];
			const auto categoryPath = CompositionAnimationCategory(resource);

			// Boss는 바로 위의 기존 action/sequence tree가 제공한다. 같은 모델을 두 번 표시하지 않는다.
			if (omitBoss && !categoryPath.empty() && categoryPath.front() == "Boss")
			{
				continue;
			}

			bool categoryMatches = false;

			for (const auto& name : categoryPath)
			{
				if (ResourceTextMatches(name, requestedQuery))
				{
					categoryMatches = true;
					break;
				}
			}

			if (!ResourceTextMatches(resource.strTargetAssetName, requestedQuery) &&
				!ResourceTextMatches(resource.strRuntimeClip, requestedQuery) &&
				!ResourceTextMatches(resource.strDisplayName, requestedQuery) &&
				!ResourceTextMatches(resource.strSourceAssetId, requestedQuery) && !categoryMatches)
			{
				continue;
			}

			const auto& label = resource.strDisplayName.empty() ? resource.strRuntimeClip : resource.strDisplayName;

			// native library callback은 Selectable 하나만 그린다. 여러 줄 이름은 기존 높이를 유지한다.
			InsertResourceTree(tree, categoryPath, index, label.find('\n') == string::npos);
		}

		FinalizeResourceTree(tree);
		m_AnimationResourceQuery.assign(requestedQuery);
		m_AnimationResourceTree = std::move(tree);
		m_bAnimationResourceTreeOmitsBoss = omitBoss;

		m_bAnimationResourceTreeDirty = false;
	}

	{
		RenderResourceTree(
			m_AnimationResourceTree,
			nullptr,
			&CSequencerAnimationBrowser::Render_AnimationRow,
			*this,
			animationResourceFocused,
			hasPreviewRoute);

		if (m_AnimationResourceTree.iRecursiveLeafCount == 0u)
		{
			ImGui::TextDisabled("No native resources match the current search.");
		}
	}

	if (m_SelectedAnimationResource)
	{
		const auto& resource = *m_SelectedAnimationResource;
		ImGui::TextWrapped(
			"%s / %s | %u ms",
			resource.strTargetAssetName.c_str(),
			resource.strRuntimeClip.c_str(),
			resource.iDurationMs);
		ImGui::BeginDisabled(!hasPreviewRoute);

		if (ImGui::Button(
				resource.Is_WorldMotion() ? "Open Object Motion##CompositionPhysicalAnimation"
										  : "Play Preview##CompositionPhysicalAnimation"))
		{
			Queue_AnimationPreview(resource);
		}

		ImGui::EndDisabled();

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (!hasPreviewRoute && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("This document has no installed clip preview player.");
		}

		ImGui::SameLine();

		// 판단 2. ‘Copy Resource’에 선택 입력이 들어온 프레임에만 Copy_SelectedResource을 호출한다.
		if (!resource.Is_WorldMotion() && ImGui::Button("Copy Resource##CompositionPhysicalAnimation"))
		{
			Copy_SelectedResource(editStatus);
		}
	}

	if (hasPreviewRoute && (m_SelectedAnimationResource || m_AnimationPreviewState.bPlaying))
	{
		ImGui::BeginDisabled(!m_AnimationPreviewState.bPlaying);

		if (ImGui::Button(
				m_AnimationPreviewState.bPaused ? "Resume##CompositionPhysicalAnimation"
												: "Pause##CompositionPhysicalAnimation"))
		{
			m_eAnimationPreviewTransport = m_AnimationPreviewState.bPaused ? ANIMATION_PREVIEW_TRANSPORT::RESUME
																		   : ANIMATION_PREVIEW_TRANSPORT::PAUSE;
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::Button("Stop##CompositionPhysicalAnimation"))
		{
			m_eAnimationPreviewTransport = ANIMATION_PREVIEW_TRANSPORT::STOP;
		}

		if (!m_AnimationPreviewState.strPatternId.empty())
		{
			ImGui::TextWrapped(
				"%s: %.3f / %.3f s%s",
				m_AnimationPreviewState.strPatternId.c_str(),
				m_AnimationPreviewState.iClockMs / 1000.0,
				m_AnimationPreviewState.iDurationMs / 1000.0,
				m_AnimationPreviewState.bPaused ? " (paused)" : "");
		}

		if (!m_AnimationPreviewState.strStatus.empty())
		{
			ImGui::TextWrapped("%s", m_AnimationPreviewState.strStatus.c_str());
		}
	}

	if (m_SelectedAnimationResource)
	{
		const auto& resource = *m_SelectedAnimationResource;

		string stageStatus;
		string rowStatus;

		const bool canStage =
			!resource.Is_WorldMotion() && document.Can_AppendCompositionAnimationResource(resource, true, stageStatus);
		const bool canRow =
			!resource.Is_WorldMotion() && document.Can_AppendCompositionAnimationResource(resource, false, rowStatus);

		if (resource.Is_WorldMotion())
		{
			stageStatus = "Open Object Motion to edit its existing Transform / Physics / Effect tracks.";
		}

		const bool characterAction = category == COMPOSITION_CATEGORY::CHARACTER;
		const bool valtanPattern = category == COMPOSITION_CATEGORY::BOSS_VALTAN;

		const char* stageLabel = characterAction ? "Replace selected Animation"
												 : (valtanPattern ? "Append to Pattern End" : "Append as Stage");

		const char* rowLabel = characterAction ? "Append Animation" : "Add Animation Row";

		const char* stageButton = characterAction
									  ? "Replace selected Animation##CompositionPhysicalAnimation"
									  : (valtanPattern ? "Append to Pattern End##CompositionPhysicalAnimation"
													   : "Append as Stage##CompositionPhysicalAnimation");

		const char* rowButton = characterAction ? "Append Animation##CompositionPhysicalAnimation"
												: "Add Animation Row##CompositionPhysicalAnimation";

		ImGui::BeginDisabled(!canStage);

		if (ImGui::Button(stageButton))
		{
			(void)document.Append_CompositionAnimationResource(resource, true, m_strAnimationBrowserStatus);
		}

		ImGui::EndDisabled();

		if (!valtanPattern)
		{
			ImGui::BeginDisabled(!canRow);

			if (ImGui::Button(rowButton))
			{
				(void)document.Append_CompositionAnimationResource(resource, false, m_strAnimationBrowserStatus);
			}

			ImGui::EndDisabled();
		}

		if (!canStage && !stageStatus.empty())
		{
			ImGui::TextWrapped("%s: %s", stageLabel, stageStatus.c_str());
		}

		if (!canRow && !rowStatus.empty() && rowStatus != stageStatus)
		{
			ImGui::TextWrapped("%s: %s", rowLabel, rowStatus.c_str());
		}
	}

	if (!m_strAnimationBrowserStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strAnimationBrowserStatus.c_str());
	}

	if (!m_strAnimationResourceStatus.empty() && ImGui::TreeNode("Resource status##CompositionPhysicalAnimation"))
	{
		ImGui::TextWrapped("%s", m_strAnimationResourceStatus.c_str());
		ImGui::TreePop();
	}

	ImGui::Separator();

	return animationResourceFocused;
}

// 목록 교체 후에도 선택 snapshot의 리소스 식별자를 복사하므로 행 인덱스는 clipboard에 남지 않는다.
void CSequencerAnimationBrowser::Copy_SelectedResource(string& editStatus) const
{
	// 판단 1. transfer->resource 갱신에 필요한 m_SelectedAnimationResource의 조건을 먼저 확인한다.
	// !m_SelectedAnimationResource인 경우에는 이 호출을 끝낸다.
	if (!m_SelectedAnimationResource)
	{
		editStatus = "Select an Animation resource first.";
		return;
	}

	const auto& resource = *m_SelectedAnimationResource;
	auto transfer = std::make_shared<COMPOSITION_ANIMATION_TRANSFER>();
	transfer->resource = resource;
	transfer->label = resource.strDisplayName.empty() ? resource.strRuntimeClip : resource.strDisplayName;
	CCompositionClipboard::Get().Write(std::move(transfer));
	editStatus = "Animation resource copied.";
}

void CSequencerAnimationBrowser::Cancel_PreviewRequests() noexcept
{
	m_PendingAnimationPreview.reset();
	m_eAnimationPreviewTransport = ANIMATION_PREVIEW_TRANSPORT::NONE;
}

void CSequencerAnimationBrowser::Refresh_AnimationResourceView(bool clipsReplaced, const string& status)
{
	// 목록이 교체되면 이전 트리의 인덱스를 다시 쓰지 않도록 먼저 무효화한다.
	m_bAnimationResourceTreeDirty = true;

	// 판단 1. reader는 누락된 패키지를 격리하고 해당 패키지의 마지막 행을 유지한다.
	// 이 부분 snapshot을 받아 정상 모델의 목록은 계속 사용할 수 있게 한다.
	if (clipsReplaced)
	{
		// 표시 ID는 원본 inventory와 같은 index/수명으로 준비한다. 매 프레임 clip|motion을 합치지 않는다.
		vector<string> widgetIds;
		widgetIds.reserve(m_AnimationResources.size());

		// 판단 1-1. widgetIds에 넣을 값은 m_AnimationResources의 각 항목에서 가져온다.
		for (const auto& resource : m_AnimationResources)
		{
			string id;
			id.reserve(resource.strRuntimeClip.size() + resource.strWorldMotionId.size() + 1u);
			id.append(resource.strRuntimeClip).append("|").append(resource.strWorldMotionId);
			widgetIds.push_back(std::move(id));
		}

		m_AnimationResourceWidgetIds = std::move(widgetIds);
	}

	m_strAnimationResourceStatus = status;

	if (m_SelectedAnimationResource)
	{
		auto selected = m_AnimationResources.begin();

		while (selected != m_AnimationResources.end() &&
			   !SameAnimationResource(*selected, *m_SelectedAnimationResource))
		{
			++selected;
		}

		if (selected != m_AnimationResources.end())
		{
			m_SelectedAnimationResource = *selected;
		}
		else
		{
			m_SelectedAnimationResource.reset();
		}
	}
}

// false 값을 m_bResourceRefreshRequested에 기록한다.
bool CSequencerAnimationBrowser::Consume_ResourceRefreshRequest()
{
	const bool requested = m_bResourceRefreshRequested;

	m_bResourceRefreshRequested = false;

	return requested;
}

bool CSequencerAnimationBrowser::Consume_AnimationPreviewRequest(COMPOSITION_ANIMATION_RESOURCE& resource)
{
	// 판단 1. m_PendingAnimationPreview에 보관한 참조를 해제한다.
	if (!m_PendingAnimationPreview)
	{
		return false;
	}

	resource = std::move(*m_PendingAnimationPreview);
	m_PendingAnimationPreview.reset();

	return true;
}

// 애니메이션 미리본 처리 결과를 시퀀서의 애니메이션 브라우저 상태 문구에 저장한다.
void CSequencerAnimationBrowser::Set_AnimationPreviewStatus(string status)
{
	m_strAnimationBrowserStatus = std::move(status);
}

// m_eAnimationPreviewTransport 값을 인자 transport에 기록한다.
bool CSequencerAnimationBrowser::Consume_AnimationPreviewTransportRequest(ANIMATION_PREVIEW_TRANSPORT& transport)
{
	transport = m_eAnimationPreviewTransport;
	m_eAnimationPreviewTransport = ANIMATION_PREVIEW_TRANSPORT::NONE;

	return transport != ANIMATION_PREVIEW_TRANSPORT::NONE;
}

// state의 내용을 m_AnimationPreviewState로 이동해 보관한다.
void CSequencerAnimationBrowser::Set_AnimationPreviewState(ANIMATION_PREVIEW_STATE state)
{
	m_AnimationPreviewState = std::move(state);
}

// 자원 드래그가 시작된 뒤에만 복사본을 만든다. 트리 그리기가 끝나면 행 참조를 보관하지 않는다.
static COMPOSITION_TRANSFER Create_AnimationTransfer(
	const COMPOSITION_ANIMATION_RESOURCE& resource, const string& label)
{
	auto transfer = std::make_shared<COMPOSITION_ANIMATION_TRANSFER>();

	transfer->resource = resource;
	transfer->label = label;

	return transfer;
}

void CSequencerAnimationBrowser::Render_AnimationRow(bool& animationResourceFocused, bool hasPreviewRoute, size_t index)
{
	const auto& resource = m_AnimationResources[index];
	ImGui::PushID(resource.strTargetAssetName.c_str());
	ImGui::PushID(resource.strSourceAssetId.c_str());
	ImGui::PushID(m_AnimationResourceWidgetIds[index].c_str());

	const bool selected = m_SelectedAnimationResource && SameAnimationResource(resource, *m_SelectedAnimationResource);
	const auto& label = resource.strDisplayName.empty() ? resource.strRuntimeClip : resource.strDisplayName;

	if (ImGui::Selectable(label.c_str(), selected))
	{
		m_SelectedAnimationResource = resource;
	}

	// Boss와 native 행이 한 child를 공유하므로 창 focus만으로 Ctrl+C를 가로채지 않는다.
	// 현재 native selectable의 keyboard focus일 때만 이 자원의 복사를 shell이 처리한다.
	animationResourceFocused |= ImGui::IsItemFocused();

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"%s\nModel: %s\nPackage: %s\nNative: %u ms%s",
			resource.strRuntimeClip.c_str(),
			resource.strModelAssetId.c_str(),
			resource.strSourceAssetId.c_str(),
			resource.iDurationMs,
			hasPreviewRoute ? "\nDouble-click to preview" : "");

		if (hasPreviewRoute && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
		{
			Queue_AnimationPreview(resource);
		}
	}

	if (!resource.Is_WorldMotion())
	{
		Offer_ResourceDrag(label.c_str(), &Create_AnimationTransfer, resource, label);
	}

	ImGui::PopID();
	ImGui::PopID();
	ImGui::PopID();
}

// resource 값을 m_PendingAnimationPreview에 기록한다.
void CSequencerAnimationBrowser::Queue_AnimationPreview(const COMPOSITION_ANIMATION_RESOURCE& resource)
{
	m_PendingAnimationPreview = resource;
	m_strAnimationBrowserStatus = "Preview requested: " + resource.strRuntimeClip;
}

// strTargetAssetName, strModelAssetId, strSourceAssetId, strRuntimeClip 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool CSequencerAnimationBrowser::SameAnimationResource(
	const Client::COMPOSITION_ANIMATION_RESOURCE& left, const Client::COMPOSITION_ANIMATION_RESOURCE& right)
{
	return left.strTargetAssetName == right.strTargetAssetName && left.strModelAssetId == right.strModelAssetId &&
		   left.strSourceAssetId == right.strSourceAssetId && left.strRuntimeClip == right.strRuntimeClip &&
		   left.strWorldObjectId == right.strWorldObjectId && left.strWorldMotionId == right.strWorldMotionId;
}

// 검색어가 없으면 모든 시퀀서 리소스를 허용하고, 있으면 텍스트의 대소문자 무관 부분 일치로 표시 대상을 거른다.
bool CSequencerAnimationBrowser::ResourceTextMatches(const string_view text, const string_view query)
{
	return query.empty() ||
		   std::search(text.begin(), text.end(), query.begin(), query.end(), Equal_IgnoreCase) != text.end();
}

NS_END
