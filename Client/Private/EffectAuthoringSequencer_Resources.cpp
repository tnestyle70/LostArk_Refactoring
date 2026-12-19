// 시퀀서용 통합 리소스 목록과 분류 트리를 갱신하고 선택 리소스의 추가 명령과 배치 상세 편집을 제공한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "EffectAuthoringSequencer.h"
#include "Effect_Tool.h"
#include "KoukuSaydonCompositionDocument.h"
#include "EffectAuthoringResourceTree.h"
#include "EffectEditingSession.h"
#include "CompositionAnimationResource.h"
#include "Model.h"
#include "RuntimeAssetRoot.h"
#include "ProjectDataRoot.h"
#include "EffectSequenceDataParser.h"
#include <cctype>

NS_BEGIN(Client)

// All Effects의 World도 Composition Animation 정본을 차용한다. native clip이 없는 공/분열공은
// Object Motion으로 표시하며 가짜 Effect나 skeletal Animation을 생성하지 않는다.
void CEffectAuthoringSequencer::Render_WorldAnimationResources(const string& search)
{
	if (!ImGui::CollapsingHeader("World Models / Animation / Motion", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	ImGui::PushID("WorldAnimationResources");

	if (!m_ResourcesLoaded)
	{
		Refresh_CompositionResourceInventory();
	}

	Refresh_LoadedModelAnimationResources();

	if (m_WorldAnimationResourceTreeDirty || m_WorldAnimationResourceQuery != search)
	{
		m_WorldAnimationResourceTree = {};
		m_WorldAnimationResourceQuery = search;

		for (size_t i = 0u; i < m_CompositionResources.size(); ++i)
		{
			const auto& row = m_CompositionResources[i];

			if (row.kind != TRACK_KIND::ANIMATION || row.animation.strWorldObjectId.empty())
			{
				continue;
			}

			if (!Matches_Resource(row, search))
			{
				continue;
			}

			auto category = CompositionAnimationCategory(row.animation);

			if (!category.empty() && category.front() == "World")
			{
				category.erase(category.begin());
			}

			InsertResourceTree(m_WorldAnimationResourceTree, category, i, row.label.find('\n') == string::npos);
		}

		FinalizeResourceTree(m_WorldAnimationResourceTree);
		m_WorldAnimationResourceTreeDirty = false;
	}

	if (ImGui::BeginChild("WorldAnimationList", {0.f, 260.f}, ImGuiChildFlags_Borders))
	{
		RenderResourceTree(
			m_WorldAnimationResourceTree,
			nullptr,
			&CEffectAuthoringSequencer::Render_WorldAnimationEntry,
			*this);
	}

	ImGui::EndChild();

	const auto* selected = Selected_CompositionResource(TRACK_KIND::ANIMATION, true);

	if (selected)
	{
		ImGui::BeginDisabled(!selected->status.empty());
		Render_AnimationResourceActions(selected->animation);
		ImGui::EndDisabled();

		if (!selected->status.empty())
		{
			ImGui::TextWrapped("%s", selected->status.c_str());
		}
	}

	RenderResourceOperationStatus(m_Status);

	// 판단 1. ‘Resource status’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (!m_ResourceStatus.empty() && ImGui::TreeNode("Resource status"))
	{
		ImGui::TextWrapped("%s", m_ResourceStatus.c_str());
		ImGui::TreePop();
	}

	ImGui::PopID();
}

// Effect Resources와 Composition Resources는 Camera의 목록·선택·명령을 공유한다.
void CEffectAuthoringSequencer::Render_CameraResources()
{
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		m_Interaction = true;
	}

	if (!m_ResourcesLoaded)
	{
		Refresh_CompositionResourceInventory();
	}

	const auto family = static_cast<size_t>(TRACK_KIND::CAMERA);

	// 판단 1. ‘Refresh Cameras’에 선택 입력이 들어온 프레임에만 Refresh_CompositionResourceInventory을 호출한다.
	if (ImGui::SmallButton("Refresh Cameras"))
	{
		Refresh_CompositionResourceInventory();
	}

	ImGui::SetNextItemWidth(-1.f);

	if (ImGui::InputTextWithHint(
			"##CameraResourceSearch",
			"Search Character, ALT V, camera or source...",
			m_ResourceSearch[family].data(),
			m_ResourceSearch[family].size()))
	{
		Rebuild_CompositionResourceTrees();
	}

	if (ImGui::BeginChild("##EffectCameraLibrary", {0.f, 230.f}, ImGuiChildFlags_Borders))
	{
		RenderResourceTree(
			m_ResourceTrees[family],
			nullptr,
			&CEffectAuthoringSequencer::Render_CameraEntry,
			*this,
			family);
	}

	ImGui::EndChild();

	const auto* selected = Selected_CompositionResource(TRACK_KIND::CAMERA);

	if (selected)
	{
		Render_CameraResourceActions(*selected);
	}

	if (!m_ResourceStatus.empty() && ImGui::TreeNode("Camera / resource status"))
	{
		ImGui::TextWrapped("%s", m_ResourceStatus.c_str());
		ImGui::TreePop();
	}

	RenderResourceOperationStatus(m_Status);
}

// 작업 로그는 펼친 경우에만 표시해 리소스 목록과 Preview/Append의 공간을 유지한다.
void CEffectAuthoringSequencer::RenderResourceOperationStatus(const string& status)
{
	// 판단 1. ‘Status’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (!status.empty() && ImGui::TreeNode("Status##ResourceOperation"))
	{
		ImGui::TextWrapped("%s", status.c_str());
		ImGui::TreePop();
	}
}

// 파일시스템 경로를 일반 구분자를 쓰는 UTF-8 표현으로 바꿔 경로 문자열을 반환한다.
string CEffectAuthoringSequencer::ResourcePathUtf8(const std::filesystem::path& path)
{
	const auto text = path.generic_u8string();

	return string(text.begin(), text.end());
}

// 문자 부호와 무관하게 영문 대소문자를 비교하고 원본 UTF-8 바이트는 바꾸지 않는다.
static bool Is_SameResourceLetter(unsigned char left, unsigned char right)
{
	return std::tolower(left) == std::tolower(right);
}

bool CEffectAuthoringSequencer::ResourceMatches(const string& text, const string& query)
{
	return query.empty() ||
		   std::search(text.begin(), text.end(), query.begin(), query.end(), Is_SameResourceLetter) != text.end();
}

// category에서 start 위치부터 잘라 낸 문자열을 사용한다.
vector<string> CEffectAuthoringSequencer::ResourceSegments(const string& category)
{
	vector<string> result;
	size_t start = 0;

	while (start < category.size())
	{
		const auto end = category.find('/', start);

		if (end != start)
		{
			result.push_back(category.substr(start, end - start));
		}

		if (end == string::npos)
		{
			break;
		}

		start = end + 1;
	}

	return result;
}

// categoryPath가 비어 있는 경우 fallback를 반환한다.
string CEffectAuthoringSequencer::SavedEffectCategory(const string& assetId, const vector<string>& categoryPath)
{
	const pair<const char*, const char*> families[] = {
		{"effect.lancemaster.", "Character/LanceMaster"},
		{"effect.gunslinger.", "Character/Gunslinger"},
		{"effect.slayer.", "Character/Slayer"},
		{"effect.artist.", "Character/Artist"},
		{"effect.dimensionmaster.", "Character/DimensionMaster"},
		{"effect.warlord.", "Character/Warlord"},
		{"effect.guardianknight.", "Character/GuardianKnight"},
		{"effect.valtan.", "Boss/Valtan"},
		{"effect.kouku.", "Boss/KoukuSaydon"},
		{"effect.vehicle.", "Character Transform/Mounts"},
		{"effect.world.", "World"},
		{"effect.maharaka.", "World/Maharaka"},
		{"effect.bern.", "World/Bern"},
		{"effect.esther.", "World/Esther"},
		{"boss.kouku.", "Boss/KoukuSaydon"},
		{"kouku.", "Boss/KoukuSaydon"},
		{"bingo.", "Boss/KoukuSaydon/Bingo"},
		{"cardmaze.", "Boss/KoukuSaydon/Card Maze"},
		{"boss.valtan.", "Boss/Valtan"},
		{"esther.", "World/Esther"}};
	string fallback = "Other Effects";

	for (const auto& [prefix, category] : families)
	{
		if (assetId.starts_with(prefix))
		{
			fallback = category;
			break;
		}
	}

	// 판단 1. categoryPath에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (categoryPath.empty())
	{
		return fallback;
	}

	string result;
	const auto& root = categoryPath.front();

	if (root == "KoukuSaydon" || root == "Valtan")
	{
		result = "Boss";
	}
	else if (fallback.starts_with("Character/"))
	{
		result = "Character";
	}

	for (const auto& segment : categoryPath)
	{
		if (!result.empty())
		{
			result += '/';
		}

		result += segment;
	}

	return result;
}

bool CEffectAuthoringSequencer::ReadColliderDefinitions(
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE>& rows, string& error)
{
	const auto path = CKoukuSaydonCompositionDocument::Resolve_Path();
	string bytes;

	if (!CKoukuSaydonCompositionDocument::Read_Source(path, bytes, error))
	{
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT document;

	// 원본 코덱을 재사용하되 관련 없는 보스 게임플레이 그래프는 승인 대상으로 불러오지 않는다.
	if (!CKoukuSaydonCompositionDocument::Parse_Text(bytes, document, error))
	{
		return false;
	}

	// 판단 1. rows에 넣을 값은 document.PresentationResources의 각 항목에서 가져온다.
	for (auto& resource : document.PresentationResources)
	{
		if (resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER)
		{
			rows.push_back(std::move(resource));
		}
	}

	return true;
}

// commit에 ImGui::IsItemDeactivatedAfterEdit() 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
bool CEffectAuthoringSequencer::DetailMs(const char* label, uint32_t& value, bool& commit, const int minimum)
{
	int edit = static_cast<int>(value);
	const bool changed = ImGui::DragInt(label, &edit, 10.f, minimum, MAX_SEQUENCE_MS, "%d ms");
	commit |= ImGui::IsItemDeactivatedAfterEdit();

	if (changed)
	{
		value = static_cast<uint32_t>((std::clamp)(edit, minimum, int(MAX_SEQUENCE_MS)));
	}

	return changed;
}

// label 편집 컨트롤을 value.x에 연결한다. 반환값으로 이번 조작에서 값이 변경됐는지 알린다.
bool CEffectAuthoringSequencer::DetailVector(
	const char* label, float3_t& value, bool& commit, const float minimum, const float maximum)
{
	const bool changed = ImGui::DragFloat3(label, &value.x, .01f, minimum, maximum);
	commit |= ImGui::IsItemDeactivatedAfterEdit();

	return changed;
}

// 박스 상세 초안이 존재하고 dirty 표시가 켜져 있어 적용을 기다리는 편집이 있는지 확인한다.
bool CEffectAuthoringSequencer::Has_PendingBoxEdit() const
{
	return m_BoxDetailDraft && m_BoxDetailDraft->dirty;
}

// 직접 호출 · CEffectAuthoringSequencer::Render_Sequencer(EffectAuthoringSequencer_Timeline.cpp)
void CEffectAuthoringSequencer::Render_CompositionResources(const bool embedded, const bool showEffectTree)
{
	if (!embedded && !m_ResourcesOpen)
	{
		return;
	}

	if (!embedded)
	{
		ImGui::SetNextWindowSize({470.f, 570.f}, ImGuiCond_FirstUseEver);

		const string title =
			"Composition Resources###EffectCompositionResources." + std::to_string(reinterpret_cast<uintptr_t>(this));

		if (!ImGui::Begin(title.c_str(), &m_ResourcesOpen))
		{
			ImGui::End();
			return;
		}
	}

	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		m_Interaction = true;
	}

	if (!m_ResourcesLoaded)
	{
		Refresh_CompositionResourceInventory();
	}

	Refresh_LoadedModelAnimationResources();

	// 판단 1. ‘Refresh Resources’에 선택 입력이 들어온 프레임에만 Refresh_CompositionResourceInventory을 호출한다.
	if (ImGui::Button("Refresh Resources"))
	{
		Refresh_CompositionResourceInventory();
	}

	if (ImGui::BeginTabBar("CompositionResourceTabs"))
	{
		for (size_t family = 0; family < m_ResourceTrees.size(); ++family)
		{
			if (!ImGui::BeginTabItem(RESOURCE_TABS[family]))
			{
				continue;
			}

			m_ResourceTab = static_cast<int>(family);

			if (family == static_cast<size_t>(TRACK_KIND::EFFECT) && showEffectTree && m_pEffectTool)
			{
				m_pEffectTool->Render_CompositionResourceTree();
				ImGui::EndTabItem();
				continue;
			}

			ImGui::SetNextItemWidth(-1.f);

			if (ImGui::InputTextWithHint(
					"##ResourceSearch",
					"Search name, category or source...",
					m_ResourceSearch[family].data(),
					m_ResourceSearch[family].size()))
			{
				Rebuild_CompositionResourceTrees();
			}

			const float footer =
				ImGui::GetFrameHeightWithSpacing() * (family == static_cast<size_t>(TRACK_KIND::ANIMATION) ? 5.f : 3.f);

			if (ImGui::BeginChild(
					"ResourceList",
					{0.f, (std::max)(120.f, ImGui::GetContentRegionAvail().y - footer)},
					ImGuiChildFlags_Borders))
			{
				const char* empty = family == static_cast<size_t>(TRACK_KIND::EFFECT) ? "No saved effects." : nullptr;

				RenderResourceTree(
					m_ResourceTrees[family],
					empty,
					&CEffectAuthoringSequencer::Render_ResourceEntry,
					*this,
					family);
			}

			ImGui::EndChild();

			const auto* selected = Selected_CompositionResource(static_cast<TRACK_KIND>(family));

			if (family == static_cast<size_t>(TRACK_KIND::CAMERA))
			{
				if (selected != nullptr)
				{
					Render_CameraResourceActions(*selected);
				}

				RenderResourceOperationStatus(m_Status);

				if (!m_ResourceStatus.empty() && ImGui::TreeNode("Resource status"))
				{
					ImGui::TextWrapped("%s", m_ResourceStatus.c_str());
					ImGui::TreePop();
				}

				ImGui::EndTabItem();
				continue;
			}

			if (family == static_cast<size_t>(TRACK_KIND::ANIMATION))
			{
				// 판단 2. selected의 참조를 얻은 경우에만 멤버 status에 접근한다.
				if (selected != nullptr)
				{
					ImGui::BeginDisabled(!selected->status.empty());
					Render_AnimationResourceActions(selected->animation);
					ImGui::EndDisabled();

					if (!selected->status.empty())
					{
						ImGui::TextWrapped("%s", selected->status.c_str());
					}
				}

				RenderResourceOperationStatus(m_Status);

				if (ImGui::CollapsingHeader("Advanced Model / Anchor Options"))
				{
					Render_ModelView();
				}

				ImGui::EndTabItem();
				continue;
			}

			ImGui::BeginDisabled(selected == nullptr || !selected->status.empty());

			if (selected != nullptr &&
				(selected->kind == TRACK_KIND::EFFECT || selected->kind == TRACK_KIND::SCREEN_POST))
			{
				if (ImGui::Button("Play Effect"))
				{
					Preview(
						selected->key,
						selected->key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT ? 0u
																							: selected->durationMs);
				}

				ImGui::SameLine();
			}

			if (ImGui::Button("Add / Append"))
			{
				bool added = false;

				switch (selected->kind)
				{
				case TRACK_KIND::ANIMATION:
					break; // 위의 native / World Motion 분기에서 처리한다.
				case TRACK_KIND::EFFECT:
					added = Append(
						selected->key,
						selected->key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT ? 0u
																							: selected->durationMs);
					break;
				case TRACK_KIND::SCREEN_POST:
					added = Append(selected->key, selected->durationMs, true);
					break;
				case TRACK_KIND::SOUND:
					added = Append_Sound(selected->id, 0u);
					break;
				case TRACK_KIND::COLLIDER:
					added = Append_Collider(selected->collider);
					break;
				case TRACK_KIND::CAMERA:
					break; // Camera Preview/Append는 위의 공통 actions를 사용한다.
				}

				if (added)
				{
					m_BoxDetailOpen = true;
				}
			}

			ImGui::EndDisabled();

			if (selected != nullptr && !selected->status.empty())
			{
				ImGui::TextWrapped("%s", selected->status.c_str());
			}

			if (!m_ResourceStatus.empty())
			{
				ImGui::TextDisabled("Some resources could not refresh.");

				// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", m_ResourceStatus.c_str());
				}
			}

			RenderResourceOperationStatus(m_Status);
			ImGui::EndTabItem();
		}

		ImGui::EndTabBar();
	}

	if (!embedded)
	{
		ImGui::End();
	}
}

// 직접 호출 · CEffectAuthoringSequencer::Render_Sequencer(EffectAuthoringSequencer_Timeline.cpp)
// ImGui에 End를 호출해 진행 중인 단계를 닫는다.
void CEffectAuthoringSequencer::Render_BoxDetail(const bool embedded)
{
	if (!embedded && !m_BoxDetailOpen)
	{
		return;
	}

	if (!embedded)
	{
		ImGui::SetNextWindowSize({440.f, 470.f}, ImGuiCond_FirstUseEver);

		const string title =
			"Box Detail###EffectCompositionDetail." + std::to_string(reinterpret_cast<uintptr_t>(this));

		if (!ImGui::Begin(title.c_str(), &m_BoxDetailOpen))
		{
			ImGui::End();
			return;
		}
	}

	CBoxDetail::Render(*this, embedded ? BOX_DETAIL_HOST::WORKBENCH : BOX_DETAIL_HOST::STANDALONE);

	if (!embedded)
	{
		ImGui::End();
	}
}

void CEffectAuthoringSequencer::Preserve_Resources(
	TRACK_KIND kind, const string& error, vector<RESOURCE_ENTRY>& staged, string& problems) const
{
	if (!problems.empty())
	{
		problems += "\n";
	}

	problems += string(RESOURCE_TABS[static_cast<size_t>(kind)]) + ": " + error;

	// 판단 1. staged에 넣을 값은 m_CompositionResources의 각 항목에서 가져온다.
	for (const auto& previous : m_CompositionResources)
	{
		if (previous.kind != kind)
		{
			continue;
		}

		// 판단 1-1. 현재 카메라는 파일이 없는 가상 항목이다. 목록을 완성할 때 한 번만 추가한다.
		if (kind == TRACK_KIND::CAMERA && previous.id == "camera.capture.current")
		{
			continue;
		}

		staged.push_back(previous);
	}
}

string CEffectAuthoringSequencer::Join_ResourceCategory(const vector<string>& segments)
{
	string category;

	for (const auto& segment : segments)
	{
		if (!category.empty())
		{
			category += '/';
		}

		category += segment;
	}

	return category;
}

bool CEffectAuthoringSequencer::Compare_ResourceEntries(const RESOURCE_ENTRY& left, const RESOURCE_ENTRY& right)
{
	return std::tie(left.kind, left.category, left.label, left.id) <
		   std::tie(right.kind, right.category, right.label, right.id);
}

bool CEffectAuthoringSequencer::Compare_AnimationCategories(
	const COMPOSITION_RESOURCE_TREE_NODE& left, const COMPOSITION_RESOURCE_TREE_NODE& right)
{
	return CompositionAnimationDisplayCategoryOrder(left.strSegment) <
		   CompositionAnimationDisplayCategoryOrder(right.strSegment);
}

bool CEffectAuthoringSequencer::Matches_Resource(
	const RESOURCE_ENTRY& row, const string& query, const vector<string>& category)
{
	if (query.empty() || ResourceMatches(row.label, query) || ResourceMatches(row.id, query) ||
		ResourceMatches(row.category, query))
	{
		return true;
	}

	// 판단 1. category의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& segment : category)
	{
		if (ResourceMatches(segment, query))
		{
			return true;
		}
	}

	return false;
}

size_t CEffectAuthoringSequencer::Find_ResourceIndex(TRACK_KIND kind, const string& id, bool worldAnimationOnly) const
{
	// 판단 1. 조건을 만족한 시점의 반환값은 index이다. 끝까지 순회한 뒤의 반환값은 m_CompositionResources.size()이다.
	for (size_t index = 0; index < m_CompositionResources.size(); ++index)
	{
		const auto& row = m_CompositionResources[index];

		if (row.kind != kind || row.id != id)
		{
			continue;
		}

		if (!worldAnimationOnly || !row.animation.strWorldObjectId.empty())
		{
			return index;
		}
	}

	return m_CompositionResources.size();
}

bool CEffectAuthoringSequencer::Refresh_CompositionResourceInventory()
{
	vector<RESOURCE_ENTRY> staged;
	string problems;
	bool complete = true;

	if (!Client::Read_CompositionAnimationResources(m_AnimationLibrary, problems))
	{
		complete = false;
	}

	// 판단 1. staged에 넣을 값은 m_AnimationLibrary의 각 항목에서 가져온다.
	for (const auto& source : m_AnimationLibrary)
	{
		RESOURCE_ENTRY row;
		row.kind = TRACK_KIND::ANIMATION;
		row.animation = source;
		row.id = source.strTargetAssetName + "|" + source.strSourceAssetId + "|" + source.strRuntimeClip + "|" +
				 source.strWorldMotionId;
		row.label = source.strDisplayName.empty() ? source.strRuntimeClip : source.strDisplayName;
		row.category = Join_ResourceCategory(CompositionAnimationCategory(source));
		row.durationMs = source.iDurationMs;
		staged.push_back(std::move(row));
	}

	vector<CEffectAuthoringResourceTree::RESOURCE> authored;
	string error;

	if (CEffectAuthoringResourceTree::Read_V1Inventory(authored, error))
	{
		vector<CEffectAuthoringResourceTree::RESOURCE> organization;
		string organizationError;

		if (CEffectAuthoringResourceTree::Read_V1Organization(organization, organizationError))
		{
			unordered_map<string, const CEffectAuthoringResourceTree::RESOURCE*> byId;

			for (const auto& row : organization)
			{
				byId.emplace(row.strAssetId, &row);
			}

			for (auto& source : authored)
			{
				if (const auto found = byId.find(source.strAssetId); found != byId.end())
				{
					source.CategoryPath = found->second->CategoryPath;

					if (!found->second->strDisplayName.empty())
					{
						source.strDisplayName = found->second->strDisplayName;
					}
				}
			}
		}
		else
		{
			complete = false;
			problems += "Effect categories: " + organizationError;
		}

		for (const auto& source : authored)
		{
			RESOURCE_ENTRY row;
			row.kind = TRACK_KIND::EFFECT;
			row.key = {source.eKind, source.strAssetId};
			row.id = "authored:" + source.strAssetId;
			row.label = source.strDisplayName.empty() ? source.strAssetId : source.strDisplayName;
			row.category = SavedEffectCategory(source.strAssetId, source.CategoryPath);
			row.status = source.strStatus;
			staged.push_back(std::move(row));
		}
	}
	else
	{
		complete = false;
		problems += "Saved Effects: " + error;

		for (const auto& previous : m_CompositionResources)
		{
			if (previous.kind == TRACK_KIND::EFFECT &&
				previous.key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
			{
				staged.push_back(previous);
			}
		}
	}

	vector<EFFECT_V2_RESOURCE_SUMMARY> typed;
	error.clear();

	if (CEffectV2Catalog::Get().Read_Inventory(typed, error))
	{
		for (const auto& source : typed)
		{
			RESOURCE_ENTRY row;
			row.kind = source.eKind == EFFECT_V2_RESOURCE_KIND::LEAF && source.strCategory == "ScreenPost"
						   ? TRACK_KIND::SCREEN_POST
						   : TRACK_KIND::EFFECT;
			row.key = {
				source.eKind == EFFECT_V2_RESOURCE_KIND::GROUP ? EFFECT_RESOURCE_OWNER_KIND::V2_GROUP
															   : EFFECT_RESOURCE_OWNER_KIND::V2_LEAF,
				source.strResourceId};
			row.id =
				string(source.eKind == EFFECT_V2_RESOURCE_KIND::GROUP ? "group:" : "effect:") + source.strResourceId;
			row.label = source.strDisplayName.empty() ? source.strResourceId : source.strDisplayName;
			CEffectAuthoringResourceTree::RESOURCE owner;
			owner.strAssetId = source.strResourceId;
			row.category = SavedEffectCategory(owner.strAssetId, owner.CategoryPath) + "/V2/" + source.strCategory;
			row.status = source.strStatus;
			row.durationMs = source.iDurationMs;
			staged.push_back(std::move(row));
		}
	}
	else
	{
		complete = false;

		if (!problems.empty())
		{
			problems += "\n";
		}

		problems += "Effect catalog: " + error;

		for (const auto& previous : m_CompositionResources)
		{
			if ((previous.kind == TRACK_KIND::EFFECT || previous.kind == TRACK_KIND::SCREEN_POST) &&
				previous.key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
			{
				staged.push_back(previous);
			}
		}
	}

	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> colliders;
	error.clear();

	if (ReadColliderDefinitions(colliders, error))
	{
		for (const auto& source : colliders)
		{
			RESOURCE_ENTRY row;
			row.kind = TRACK_KIND::COLLIDER;
			row.id = source.strResourceId;
			row.label = source.strDisplayName.empty() ? row.id : source.strDisplayName;
			row.category = source.Collider.strShape;
			row.collider = source;
			row.durationMs = source.iDurationMs;

			if (source.Collider.strColliderKind != "GEOMETRY")
			{
				row.status = "Open its boss pattern in Composition Actions to edit gameplay Logic.";
			}

			staged.push_back(std::move(row));
		}
	}
	else
	{
		complete = false;
		Preserve_Resources(TRACK_KIND::COLLIDER, error, staged, problems);
	}

	vector<RESOURCE_ENTRY> sounds;
	const auto resourceRoot = CRuntimeAssetRoot::Get_ResourceRoot();
	const auto soundRoot = CRuntimeAssetRoot::Resolve("Sound");
	error_code ec;

	if (!soundRoot.empty())
	{
		std::filesystem::recursive_directory_iterator it(
			soundRoot,
			std::filesystem::directory_options::skip_permission_denied,
			ec),
			end;

		for (; !ec && it != end; it.increment(ec))
		{
			if (!it->is_regular_file(ec))
			{
				continue;
			}

			auto extension = it->path().extension().string();

			for (char& letter : extension)
			{
				letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
			}

			if (extension != ".wav" && extension != ".ogg" && extension != ".mp3")
			{
				continue;
			}

			RESOURCE_ENTRY row;
			row.kind = TRACK_KIND::SOUND;
			row.id = ResourcePathUtf8(it->path().lexically_relative(resourceRoot));

			if (CRuntimeAssetRoot::Resolve(std::filesystem::path(std::u8string(row.id.begin(), row.id.end()))).empty())
			{
				continue;
			}

			row.label = ResourcePathUtf8(it->path().filename());
			row.category = ResourcePathUtf8(it->path().parent_path().lexically_relative(soundRoot));

			if (row.category == ".")
			{
				row.category.clear();
			}

			sounds.push_back(std::move(row));
		}
	}

	if (soundRoot.empty() || ec)
	{
		complete = false;
		Preserve_Resources(
			TRACK_KIND::SOUND,
			ec ? ec.message() : "Sound resource root is unavailable.",
			staged,
			problems);
	}
	else
	{
		staged.insert(staged.end(), std::make_move_iterator(sounds.begin()), std::make_move_iterator(sounds.end()));
	}

	// ALT V 카메라는 실제 recovery sequence의 원본 cut을 조회한다. 목록 재구축 때만
	// codec을 실행하고, 재생·저장은 기존 source ID와 camera owner를 그대로 사용한다.
	const auto cameraRoot = CProjectDataRoot::Resolve("Effects/Sequences");
	error_code cameraError;
	vector<RESOURCE_ENTRY> cameras;

	if (!cameraRoot.empty())
	{
		std::filesystem::directory_iterator it(cameraRoot, cameraError), end;

		for (; !cameraError && it != end; it.increment(cameraError))
		{
			// 판단 2. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
			if (!it->is_regular_file(cameraError))
			{
				continue;
			}

			const auto effectId = CEffectSequenceDataParser::Recovery_IdFromFilename(it->path());

			// 판단 3. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
			if (effectId.empty())
			{
				continue;
			}

			EFFECT_RECOVERY_CAMERA_DOCUMENT recovery;
			string readError;

			// 판단 4. CompositionAnimationCategory도 recovery를 사용하므로 먼저 Load의 결과를 확인한다. 이 항목은 건너뛴다.
			if (!CEffectRecoveryCamera::Load(effectId, recovery, readError))
			{
				complete = false;

				if (!problems.empty())
				{
					problems += "\n";
				}

				problems += "Camera " + effectId + ": " + readError;

				// 판단 4-1. cameras에 넣을 값은 m_CompositionResources의 각 항목에서 가져온다.
				for (const auto& previous : m_CompositionResources)
				{
					if (previous.kind == TRACK_KIND::CAMERA && previous.cameraEffectId == effectId)
					{
						cameras.push_back(previous);
					}
				}

				continue;
			}

			const string cameraCategory =
				Join_ResourceCategory(CompositionAnimationCategory(recovery.asset)) + "/ALT V";

			for (const auto& source : recovery.rows)
			{
				RESOURCE_ENTRY row;
				row.kind = TRACK_KIND::CAMERA;
				row.id = "camera:" + effectId + "|" + source.id;
				row.label = recovery.sequence + " | " + (source.label.empty() ? source.id : source.label);
				row.category = cameraCategory;
				row.durationMs = source.cue.iDurationMs;
				row.cameraEffectId = effectId;
				row.cameraSourceId = source.id;
				cameras.push_back(std::move(row));
			}
		}
	}

	if (cameraRoot.empty() || cameraError)
	{
		complete = false;
		Preserve_Resources(
			TRACK_KIND::CAMERA,
			cameraError ? cameraError.message() : "Camera sequence root is unavailable.",
			staged,
			problems);
	}
	else
	{
		staged.insert(staged.end(), std::make_move_iterator(cameras.begin()), std::make_move_iterator(cameras.end()));
	}

	// 캡처 항목은 원본 카메라 inventory 실패와 무관하게 하나만 제공한다.
	RESOURCE_ENTRY camera;
	camera.kind = TRACK_KIND::CAMERA;
	camera.id = "camera.capture.current";
	camera.label = "Current camera view";
	camera.category = "Capture";
	camera.durationMs = 1000u;
	staged.push_back(std::move(camera));

	std::stable_sort(staged.begin(), staged.end(), Compare_ResourceEntries);
	m_CompositionResources = std::move(staged);
	m_ResourcesLoaded = true;
	m_ResourceStatus = std::move(problems);
	m_ResourceModelGeneration = ~uint64_t{0u};
	Refresh_LoadedModelAnimationResources();

	return complete;
}

// 고정 설치 library에 없는 Vehicle/authored clip을 현재 CModel에서 보충한다. 목록용 가짜 경로나 clip을 만들지 않는다.
// target generation이나 명시 Refresh sentinel이 바뀌면 이전 모델의 보충분만 제거해 전체 library를 보존한다.
void CEffectAuthoringSequencer::Refresh_LoadedModelAnimationResources()
{
	const auto generation = CAnimationTargetService::Resolve_TargetGeneration();

	if (m_ResourceModelGeneration == generation)
	{
		return;
	}

	const auto supplements = std::ranges::remove(m_CompositionResources, true, &RESOURCE_ENTRY::loadedModelSupplement);

	m_CompositionResources.erase(supplements.begin(), supplements.end());

	const auto model = CAnimationTargetService::Resolve_Model();
	const auto asset = CAnimationTargetService::Resolve_AssetName();

	if (model && !asset.empty())
	{
		const auto displayNames = Read_CompositionAnimationDisplayNames(asset);

		COMPOSITION_ANIMATION_RESOURCE target;

		for (const auto& source : m_AnimationLibrary)
		{
			if (source.strTargetAssetName == asset && !source.Is_WorldMotion())
			{
				target = source;
				break;
			}
		}

		if (target.strTargetAssetName.empty())
		{
			target.strTargetAssetName = target.strProfileId = asset;

			if (asset.starts_with("Vehicle_"))
			{
				target.CategoryPath = {"Character Transform", "Mounts", asset};
			}
		}

		// 보충 clip은 현재 모델에서만 확인했으므로 다른 native package의 source ID를 물려주지 않는다.
		target.strSourceAssetId.clear();
		target.strWorldMotionId.clear();

		// 설치 목록과 방금 추가한 클립의 이름을 함께 검사한다. 각 모델 클립마다 전체 목록을 다시 훑지 않는다.
		set<string> seen;

		for (const auto& row : m_CompositionResources)
		{
			if (row.kind == TRACK_KIND::ANIMATION && row.animation.strTargetAssetName == asset)
			{
				seen.insert(row.animation.strRuntimeClip);
			}
		}

		for (uint32_t index = 0u; index < model->Get_NumAnimations(); ++index)
		{
			const char* name = model->Get_AnimationName(index);

			// 판단 1. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (!name || !*name || !seen.insert(name).second)
			{
				continue;
			}

			RESOURCE_ENTRY row;
			row.kind = TRACK_KIND::ANIMATION;
			row.loadedModelSupplement = true;
			row.animation = target;
			row.animation.strRuntimeClip = name;

			const auto display = displayNames.find(name);
			row.label = row.animation.strDisplayName =
				display == displayNames.end() ? name : display->second + " | " + name;
			row.id = asset + "|loaded-model|" + name;
			row.category = Join_ResourceCategory(CompositionAnimationCategory(row.animation));
			float position = 0.f, duration = 0.f;
			const float rate = model->Get_AnimationTickPerSecond(index);

			if (!model->Get_AnimationProgress(index, position, duration) || !std::isfinite(duration) ||
				duration <= 0.f || !std::isfinite(rate) || rate <= 0.f || duration / rate > MAX_SEQUENCE_MS * .001f)
			{
				row.status = "The loaded model clip has invalid duration metadata.";
			}
			else
			{
				row.durationMs = row.animation.iDurationMs =
					static_cast<uint32_t>(std::ceil(double(duration) / rate * 1000.));
				row.animation.fDurationTicks = duration;
				row.animation.fTicksPerSecond = rate;
			}

			m_CompositionResources.push_back(std::move(row));
		}
	}

	m_ResourceModelGeneration = generation;

	const auto& selected = m_SelectedResourceIds[static_cast<size_t>(TRACK_KIND::ANIMATION)];

	if (!selected.empty() &&
		Find_ResourceIndex(TRACK_KIND::ANIMATION, selected, false) == m_CompositionResources.size())
	{
		m_SelectedResourceIds[static_cast<size_t>(TRACK_KIND::ANIMATION)].clear();
	}

	Rebuild_CompositionResourceTrees();
}

// Model View와 Composition Resources는 같은 설치 inventory를 사용한다.
// V1은 Action Workbench처럼 Preview와 Append를 분리하고 V2의 기존 명령은 유지한다.
void CEffectAuthoringSequencer::Render_AnimationResourceActions(const COMPOSITION_ANIMATION_RESOURCE& resource)
{
	ImGui::TextWrapped(
		"%s",
		resource.strDisplayName.empty() ? resource.strRuntimeClip.c_str() : resource.strDisplayName.c_str());

	if (resource.Is_WorldMotion())
	{
		ImGui::TextWrapped("World Object: %s", resource.strWorldObjectId.c_str());

		// 판단 1. ‘Open Object Motion’에 선택 입력이 들어온 프레임에만 m_WorldMotionRequest에 resource 값을 저장한다.
		if (ImGui::Button("Open Object Motion"))
		{
			m_WorldMotionRequest = resource;
		}

		return;
	}

	if (m_AnimationResourcePreviewEnabled)
	{
		if (ImGui::Button("Load Model"))
		{
			Load_AnimationResource(resource);
		}

		ImGui::SameLine();

		if (ImGui::Button("Play Preview"))
		{
			Preview_AnimationResource(resource);
		}

		ImGui::SameLine();

		if (ImGui::Button("Append"))
		{
			if (Load_AnimationResource(resource))
			{
				Append_Animation(resource.strRuntimeClip, true);
			}
		}

		if (!m_AnimationResourcePreviewRows.empty())
		{
			ImGui::SameLine();

			if (ImGui::Button("Stop Preview"))
			{
				Stop();
			}
		}
	}
	else
	{
		if (ImGui::Button("Load Model"))
		{
			Load_AnimationResource(resource);
		}

		ImGui::SameLine();

		if (ImGui::Button("Add Animation"))
		{
			if (Load_AnimationResource(resource))
			{
				Append_Animation(resource.strRuntimeClip, true);
			}
		}

		ImGui::SameLine();

		if (ImGui::Button("Add & Play"))
		{
			if (Load_AnimationResource(resource) && Append_Animation(resource.strRuntimeClip, true))
			{
				Play();
			}
		}
	}

	ImGui::TextWrapped("%s / %u ms", resource.strModelAssetId.c_str(), resource.iDurationMs);

	if (!resource.strWorldObjectId.empty() && ImGui::SmallButton("Open Object Motions"))
	{
		auto request = resource;
		request.strRuntimeClip.clear();
		request.strWorldMotionId.clear();
		m_WorldMotionRequest = std::move(request);
	}
}

void CEffectAuthoringSequencer::Rebuild_CompositionResourceTrees()
{
	m_WorldAnimationResourceTreeDirty = true;
	m_SelectedResourceLookupIds = {};
	m_SelectedResourceLookupIndices.fill(static_cast<size_t>(-1));

	for (size_t family = 0; family < m_ResourceTrees.size(); ++family)
	{
		m_ResourceTrees[family] = {};
		m_ResourceQueries[family] = m_ResourceSearch[family].data();

		for (size_t i = 0; i < m_CompositionResources.size(); ++i)
		{
			const auto& row = m_CompositionResources[i];

			if (static_cast<size_t>(row.kind) != family)
			{
				continue;
			}

			const auto& query = m_ResourceQueries[family];
			const auto category = row.kind == TRACK_KIND::ANIMATION ? CompositionAnimationDisplayCategory(row.animation)
																	: ResourceSegments(row.category);

			if (!Matches_Resource(row, query, category))
			{
				continue;
			}

			// 한 줄짜리 항목만 고정 높이로 처리해 개행된 이름이 잘리지 않게 한다.
			InsertResourceTree(m_ResourceTrees[family], category, i, row.label.find('\n') == string::npos);
		}

		if (family == static_cast<size_t>(TRACK_KIND::EFFECT) && m_ResourceQueries[family].empty())
		{
			auto& tree = m_ResourceTrees[family];
			auto characters =
				std::ranges::find(tree.Children, "Character", &COMPOSITION_RESOURCE_TREE_NODE::strSegment);

			// 판단 1. tree.Children의 끝 반복자는 실제 항목을 가리키지 않는다. 찾지 못한 이유를 node.strSegment에 기록한다.
			if (characters == tree.Children.end())
			{
				COMPOSITION_RESOURCE_TREE_NODE node;
				node.strSegment = node.strStablePath = "Character";
				tree.Children.push_back(std::move(node));
				characters = std::prev(tree.Children.end());
			}

			for (size_t index = 0u; index < 7u; ++index)
			{
				const auto category = CompositionAnimationCategory(COMPOSITION_ANIMATION_TARGET_ASSET_NAMES[index]);

				if ((std::ranges::find(
						 characters->Children,
						 category.back(),
						 &COMPOSITION_RESOURCE_TREE_NODE::strSegment) == characters->Children.end()))
				{
					COMPOSITION_RESOURCE_TREE_NODE node;
					node.strSegment = category.back();
					node.strStablePath = "Character/" + node.strSegment;
					characters->Children.push_back(std::move(node));
				}
			}
		}

		FinalizeResourceTree(m_ResourceTrees[family]);

		if (family == static_cast<size_t>(TRACK_KIND::ANIMATION))
		{
			// leaf와 source identity는 그대로 두고 Action의 Boss 목록과 같은 최상위 표시 순서만 적용한다.
			auto& categories = m_ResourceTrees[family].Children;

			std::stable_sort(categories.begin(), categories.end(), Compare_AnimationCategories);
		}
	}
}

// 표시 footer 세 곳은 같은 family 선택을 사용한다. Reload/모델 보충은 tree와 함께
// index를 무효화하고, 조회 중 반환한 주소는 현재 호출에서만 소비한다.
// 호출 위치 · CEffectAuthoringSequencer::Render_CameraResources
const CEffectAuthoringSequencer::RESOURCE_ENTRY* CEffectAuthoringSequencer::Selected_CompositionResource(
	const TRACK_KIND kind, const bool worldAnimationOnly)
{
	const auto family = static_cast<size_t>(kind);
	const auto cacheIndex = worldAnimationOnly ? m_ResourceTrees.size() : family;
	const auto& id = m_SelectedResourceIds[family];

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 nullptr를 돌려준다.
	if (id.empty())
	{
		return nullptr;
	}

	if (m_SelectedResourceLookupIds[cacheIndex] != id)
	{
		m_SelectedResourceLookupIndices[cacheIndex] = Find_ResourceIndex(kind, id, worldAnimationOnly);
		m_SelectedResourceLookupIds[cacheIndex] = id;
	}

	const auto index = m_SelectedResourceLookupIndices[cacheIndex];

	return index < m_CompositionResources.size() ? &m_CompositionResources[index] : nullptr;
}

void CEffectAuthoringSequencer::Render_SelectedBoxDetail(BOX_DETAIL_HOST)
{
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		m_Interaction = true;
	}

	// 판단 1. Preview는 저작 vector와 수명이 다르다. 같은 ID의 저장 행이 있어도 이 경로에서는 조회하지 않는다.
	if (m_bEffectPreviewSelected && m_Transient)
	{
		const auto& row = *m_Transient;
		ImGui::TextUnformatted(row.previewElementIds.empty() ? "Effect Preview" : "Element Preview");
		ImGui::TextWrapped("Resource: %s", row.key.strStableId.c_str());
		ImGui::Text("Start: %u ms / Duration: %u ms", row.startMs, row.durationMs);

		if (!row.previewElementIds.empty())
		{
			if (!row.previewElementLabel.empty())
			{
				ImGui::TextWrapped("%s", row.previewElementLabel.c_str());
			}

			ImGui::Text("Selected elements: %zu", row.previewElementIds.size());

			for (const auto& id : row.previewElementIds)
			{
				ImGui::TextWrapped("%s", id.c_str());
			}

			ImGui::Text("Original document time: %u ms", ClockMs());
		}

		ImGui::TextDisabled("Read-only preview");
		return;
	}

	const auto selected = Read_SelectedBox();

	if (selected.track == TRACK_KIND::CAMERA)
	{
		m_SelectedCamera = selected.boxId;

		const auto previous = m_SelectedCamera;

		Render_CameraEditor();

		if (previous != m_SelectedCamera)
		{
			Select_TimelineRow(TRACK_KIND::CAMERA, m_SelectedCamera);
		}

		return;
	}

	if (!selected.Has_Box())
	{
		ImGui::TextDisabled("Select a timeline box.");
		return;
	}

	if (!Update_BoxDetail_Draft())
	{
		ImGui::TextDisabled("The selected box is no longer available.");
		return;
	}

	// Apply/Remove는 멤버 draft를 교체한다. 이번 프레임의 마지막 상태 표시까지 같은 사본을 유지한다.
	const auto draftOwner = m_BoxDetailDraft;

	Render_BoxDetail_Fields(*draftOwner);
}

bool CEffectAuthoringSequencer::Update_BoxDetail_Draft()
{
	const auto selected = Read_SelectedBox();

	if (!m_BoxDetailDraft || !selected.Matches(m_BoxDetailDraft->kind, m_BoxDetailDraft->id) ||
		!m_BoxDetailDraft->dirty)
	{
		// 판단 1. Clean draft는 매 프레임 현재 source를 다시 동기화해 외부 편집·재생 준비값을 놓치지 않는다.
		// 같은 선택의 저장공간은 재사용하므로 문자열/vector capacity와 shared allocation을 버리지 않는다.
		auto draft = m_BoxDetailDraft && selected.Matches(m_BoxDetailDraft->kind, m_BoxDetailDraft->id)
						 ? m_BoxDetailDraft
						 : std::make_shared<BOX_DETAIL_DRAFT>();

		draft->kind = selected.track;
		draft->id = selected.boxId;
		bool found = false;

		// 네 종류의 행은 id만 공통이다. 호출 중의 draft를 찾아 값으로 복사한다.

		switch (draft->kind)
		{
		case TRACK_KIND::ANIMATION:
			if (m_CustomAnimation)
			{
				found = Copy_SelectedRow(selected, m_AnimationRows, draft->animation);
			}
			else if (const auto* sequence = Selected_Sequence())
			{
				found = Copy_SelectedRow(selected, sequence->clips, draft->animation);
			}
			break;
		case TRACK_KIND::EFFECT:
		case TRACK_KIND::SCREEN_POST:
			found = Copy_SelectedRow(selected, m_Effects, draft->effect);
			break;
		case TRACK_KIND::SOUND:
			found = Copy_SelectedRow(selected, m_Sounds, draft->sound);
			break;
		case TRACK_KIND::COLLIDER:
			found = Copy_SelectedRow(selected, m_Colliders, draft->collider);
			break;
		case TRACK_KIND::CAMERA:
			break;
		}

		if (!found)
		{
			return false;
		}

		draft->effect.v1.reset();
		draft->effect.v2 = 0;
		draft->effect.snapshot.reset();
		draft->effect.history.reset();
		draft->effect.anchorHistory.reset();
		draft->sound.handle = 0;
		draft->sound.sampledAge = -1;
		m_BoxDetailDraft = std::move(draft);
	}

	return true;
}

// 화면의 “Revert” 항목의 입력 분기에서 m_BoxDetailDraft.reset를 호출해 편집 명령을 적용한다.
void CEffectAuthoringSequencer::Render_BoxDetail_Fields(BOX_DETAIL_DRAFT& draft)
{
	ImGui::TextUnformatted(RESOURCE_TABS[static_cast<size_t>(draft.kind)]);
	ImGui::TextDisabled("%s", draft.id.c_str());
	bool changed = false, commit = false;
	ImGui::PushItemWidth(-1.f);

	switch (draft.kind)
	{
	case TRACK_KIND::ANIMATION:
		Render_BoxDetail_Animation(draft.animation, changed, commit);
		break;
	case TRACK_KIND::EFFECT:
	case TRACK_KIND::SCREEN_POST:
		Render_BoxDetail_Effect(draft, changed, commit);
		break;
	case TRACK_KIND::SOUND:
		Render_BoxDetail_Sound(draft.sound, changed, commit);
		break;
	case TRACK_KIND::COLLIDER:
		Render_BoxDetail_Collider(draft.collider, changed, commit);
		break;
	case TRACK_KIND::CAMERA:
		break;
	}

	ImGui::PopItemWidth();
	draft.dirty |= changed;

	// 판단 1. ‘Apply’에 선택 입력이 들어온 프레임에만 commit에 true 값을 저장한다.
	if (ImGui::Button("Apply"))
	{
		commit = true;
	}

	ImGui::SameLine();

	if (ImGui::Button("Revert"))
	{
		m_BoxDetailDraft.reset();
		return;
	}

	if (commit && draft.dirty && Update_BoxDetail_Apply(draft))
	{
		draft.dirty = false;
	}

	if (draft.dirty)
	{
		ImGui::TextDisabled("Unapplied values");
	}

	ImGui::BeginDisabled(draft.dirty);

	if (ImGui::Button("Duplicate"))
	{
		if (Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION, m_Status))
		{
			m_BoxDetailDraft.reset();
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Remove") && Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION::DELETE_SELECTION, m_Status))
	{
		m_BoxDetailDraft.reset();
	}

	ImGui::EndDisabled();
	RenderResourceOperationStatus(m_Status);
}

// “Playback rate” 편집 컨트롤을 row.playRate에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffectAuthoringSequencer::Render_BoxDetail_Animation(CLIP& row, bool& changed, bool& commit)
{
	ImGui::TextWrapped("%s", row.clipName.c_str());
	changed |= DetailMs("Start", row.startMs, commit);
	changed |= DetailMs("Duration", row.durationMs, commit, 1);
	changed |= DetailMs("Source start", row.sourceStartMs, commit);
	changed |= DetailMs("Source play", row.sourcePlayMs, commit);
	changed |= ImGui::DragFloat("Playback rate", &row.playRate, .01f, .01f, 100.f);
	commit |= ImGui::IsItemDeactivatedAfterEdit();

	// 판단 1. ‘Loop’의 값이 실제로 바뀐 경우에만 changed에 commit = true 값을 저장한다.
	if (ImGui::Checkbox("Loop", &row.loop))
	{
		changed = commit = true;
	}

	if (ImGui::Checkbox("Mute", &row.muted))
	{
		changed = commit = true;
	}
}

// “World anchor” 편집 컨트롤을 row.worldAnchor에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffectAuthoringSequencer::Render_BoxDetail_Effect(BOX_DETAIL_DRAFT& draft, bool& changed, bool& commit)
{
	auto& row = draft.effect;
	ImGui::TextWrapped("%s", row.key.strStableId.c_str());
	changed |= DetailMs("Start", row.startMs, commit);
	changed |= DetailMs("Duration", row.durationMs, commit, 1);

	if (draft.kind == TRACK_KIND::EFFECT)
	{
		// 판단 1. ‘World anchor’의 값이 실제로 바뀐 경우에만 changed에 commit = true 값을 저장한다.
		if (ImGui::Checkbox("World anchor", &row.worldAnchor))
		{
			row.anchorSlotId = "root";
			changed = commit = true;
		}

		changed |= DetailVector(row.worldAnchor ? "World position (m)" : "Anchor offset (m)", row.offset, commit);
		changed |= DetailVector("Rotation (degrees)", row.rotation, commit);
		changed |= DetailVector("Scale", row.scale, commit, .001f, 1000.f);

		if (!row.worldAnchor && Render_AnchorChoice("Bone / socket", row.anchorSlotId))
		{
			changed = commit = true;
		}
	}

	if (ImGui::Checkbox("Mute", &row.muted))
	{
		changed = commit = true;
	}
}

// “Volume” 편집 컨트롤을 row.volume에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffectAuthoringSequencer::Render_BoxDetail_Sound(SOUND_ROW& row, bool& changed, bool& commit)
{
	ImGui::TextWrapped("%s", row.assetId.c_str());
	changed |= DetailMs("Start", row.startMs, commit);
	changed |= DetailMs("Duration", row.durationMs, commit, 1);
	changed |= DetailMs("Source start", row.sourceStartMs, commit);
	changed |= ImGui::SliderFloat("Volume", &row.volume, 0.f, 1.f);
	commit |= ImGui::IsItemDeactivatedAfterEdit();

	// 판단 1. ‘Mute’의 값이 실제로 바뀐 경우에만 changed에 commit = true 값을 저장한다.
	if (ImGui::Checkbox("Mute", &row.muted))
	{
		changed = commit = true;
	}
}

// “Debug Render” 편집 컨트롤을 row.debugRender에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffectAuthoringSequencer::Render_BoxDetail_Collider(COLLIDER_ROW& row, bool& changed, bool& commit)
{
	ImGui::TextWrapped("%s", row.label.c_str());
	ImGui::TextDisabled("%s", row.resource.Collider.strShape.c_str());

	changed |= DetailMs("Start", row.startMs, commit);
	changed |= DetailMs("Duration", row.durationMs, commit, 1);
	changed |= DetailVector("Offset (m)", row.offset, commit);
	changed |= DetailVector("Rotation (degrees)", row.rotation, commit);
	changed |= DetailVector("Scale", row.scale, commit, .001f, 10000.f);

	if (Render_AnchorChoice("Bone / socket", row.anchorSlotId))
	{
		changed = commit = true;
	}

	// 판단 1. ‘Debug Render’의 값이 실제로 바뀐 경우에만 changed에 commit = true 값을 저장한다.
	if (ImGui::Checkbox("Debug Render", &row.debugRender))
	{
		changed = commit = true;
	}

	if (ImGui::Checkbox("Mute", &row.muted))
	{
		changed = commit = true;
	}
}

// Apply_AnimationRow에 draft.animation를 인자로 전달한다. draft.kind가 TRACK_KIND::ANIMATION인 분기에서는 Apply_AnimationRow(draft.animation)를 반환한다. TRACK_KIND::SCREEN_POST 분기의 결과는 Apply_EffectRow(draft.effect)다.
bool CEffectAuthoringSequencer::Update_BoxDetail_Apply(BOX_DETAIL_DRAFT& draft)
{
	// 판단 1. TRACK_KIND::ANIMATION은 Apply_AnimationRow, TRACK_KIND::SCREEN_POST은 Apply_EffectRow에서 처리한다.
	switch (draft.kind)
	{
	case TRACK_KIND::ANIMATION:
		return Apply_AnimationRow(draft.animation);
	case TRACK_KIND::EFFECT:
	case TRACK_KIND::SCREEN_POST:
		return Apply_EffectRow(draft.effect);
	case TRACK_KIND::SOUND:
		return Apply_SoundRow(draft.sound);
	case TRACK_KIND::COLLIDER:
		return Apply_ColliderRow(draft.collider);
	case TRACK_KIND::CAMERA:
		return false;
	}

	return false;
}

void CEffectAuthoringSequencer::Render_WorldAnimationEntry(size_t index)
{
	const auto& row = m_CompositionResources[index];
	ImGui::PushID(row.id.c_str());

	if (ImGui::Selectable(row.label.c_str(), m_SelectedResourceIds[0] == row.id, ImGuiSelectableFlags_AllowDoubleClick))
	{
		m_SelectedResourceIds[0] = row.id;

		if (row.status.empty() && ImGui::IsMouseDoubleClicked(0))
		{
			if (row.animation.Is_WorldMotion())
			{
				m_WorldMotionRequest = row.animation;
			}
			else
			{
				Preview_AnimationResource(row.animation);
			}
		}
	}

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"%s\n%s",
			row.animation.strWorldObjectId.c_str(),
			row.animation.Is_WorldMotion() ? row.animation.strWorldMotionId.c_str()
										   : row.animation.strModelAssetId.c_str());
	}

	ImGui::PopID();
}

void CEffectAuthoringSequencer::Render_CameraEntry(size_t family, size_t index)
{
	const auto& row = m_CompositionResources[index];
	ImGui::PushID(row.id.c_str());

	if (ImGui::Selectable(
			row.label.c_str(),
			m_SelectedResourceIds[family] == row.id,
			ImGuiSelectableFlags_AllowDoubleClick))
	{
		m_SelectedResourceIds[family] = row.id;

		if (ImGui::IsMouseDoubleClicked(0))
		{
			Preview_CameraResource(row);
		}
	}

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s\n%s", row.cameraEffectId.c_str(), row.cameraSourceId.c_str());
	}

	ImGui::PopID();
}

COMPOSITION_TRANSFER CEffectAuthoringSequencer::Build_ResourceTransfer(const RESOURCE_ENTRY& row)
{
	auto transfer = std::make_shared<COMPOSITION_EFFECT_TRANSFER>();
	transfer->label = row.label;
	COMPOSITION_EFFECT_ITEM item;
	item.resourceId = row.key.strStableId;
	item.displayName = row.label;
	item.resourceKind = row.key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT ? "V1_EFFECT"
						: row.key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V2_LEAF   ? "LEAF"
																					  : "GROUP";
	item.durationMs = row.durationMs;
	transfer->items.push_back(std::move(item));

	return transfer;
}

void CEffectAuthoringSequencer::Render_ResourceEntry(size_t family, size_t index)
{
	const auto& row = m_CompositionResources[index];
	ImGui::PushID(row.id.c_str());

	if (ImGui::Selectable(
			row.label.c_str(),
			m_SelectedResourceIds[family] == row.id,
			ImGuiSelectableFlags_AllowDoubleClick))
	{
		m_SelectedResourceIds[family] = row.id;

		if (m_AnimationResourcePreviewEnabled && row.kind == TRACK_KIND::ANIMATION && row.status.empty() &&
			!row.animation.Is_WorldMotion() && ImGui::IsMouseDoubleClicked(0))
		{
			Preview_AnimationResource(row.animation);
		}
	}

	if (row.kind == TRACK_KIND::EFFECT && row.status.empty() && row.key.Is_Valid())
	{
		Offer_ResourceDrag(row.label.c_str(), &CEffectAuthoringSequencer::Build_ResourceTransfer, row);
	}

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"%s%s%s",
			row.key.Is_Valid() ? row.key.strStableId.c_str() : row.id.c_str(),
			row.status.empty() ? "" : "\n",
			row.status.c_str());
	}

	ImGui::PopID();
}

NS_END
