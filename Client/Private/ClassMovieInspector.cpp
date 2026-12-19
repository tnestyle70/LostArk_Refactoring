// Movie 월드 오브젝트의 검색·선택·가시성·카메라 검사 UI를 그리고 조작을 Movie 소유자 콜백으로 전달한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "ClassMovieInspector.h"
#include <cctype>

// 대표 호출 위치 · Matches
// 영문 대문자를 소문자로 바꿔 이름의 대소문자 차이 없이 비교할 수 있게 한다.
static string Lower(string value)
{
	std::transform(
		value.begin(),
		value.end(),
		value.begin(),
		[](unsigned char c)
		{
			return static_cast<char>(std::tolower(c));
		});
	return value;
}
// 호출 위치 · CClassMovieInspector::Render
// query가 비어 있는 경우 true를 반환한다.
static bool Matches(const Client::CLASS_MOVIE_WORLD_ITEM& item, const string& query)
{
	// 판단 1. query에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (query.empty())
	{
		return true;
	}

	string text = item.label + " " + item.id + " " + item.instanceId + " " + item.slotId + " " + item.objectId + " " +
				  item.modelAssetId;

	for (const auto& material : item.materials)
	{
		text += " " + material;
	}

	return Lower(std::move(text)).find(query) != string::npos;
}

NS_BEGIN(Client)
// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_ClassMovieControls
void CClassMovieInspector::Render(
	const CLASS_MOVIE_INSPECTION_CALLBACKS& callbacks,
	const string& classId,
	const bool loop,
	const bool unappliedRowDraft)
{
	if (!callbacks.state || !callbacks.command || classId.empty())
	{
		return;
	}

	ImGui::PushID(this);

	// 판단 1. ‘Movie world models’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (!ImGui::CollapsingHeader("Movie world models", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::PopID();
		return;
	}

	const auto state = callbacks.state(classId, loop);
	const auto submit =
		[&](const CLASS_MOVIE_INSPECTION_ACTION action, const string& id = string{}, const bool enabled = true)
	{
		CLASS_MOVIE_INSPECTION_COMMAND command;
		command.action = action;
		command.itemId = id;
		command.enabled = enabled;
		return callbacks.command(classId, loop, command, m_Status);
	};
	using ACTION = CLASS_MOVIE_INSPECTION_ACTION;
	ImGui::Text(
		"%s | Movie %.3f s | Source %.3f s",
		loop ? "Loop" : "Intro",
		state.movieMs * .001,
		state.sourceMs * .001);
	ImGui::BeginDisabled(!state.active);

	if (ImGui::RadioButton("Cinematic camera", !state.freeCamera))
	{
		(void)submit(ACTION::FREE_CAMERA, {}, false);
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("Free camera (F6)", state.freeCamera))
	{
		(void)submit(ACTION::FREE_CAMERA);
	}

	ImGui::Text(
		"Camera XYZ: %.3f, %.3f, %.3f m",
		state.cameraPosition.x,
		state.cameraPosition.y,
		state.cameraPosition.z);

	if (ImGui::Button(state.pickArmed ? "Cancel WORLD model pick" : "Pick WORLD model in scene"))
	{
		(void)submit(ACTION::PICK_IN_SCENE, {}, !state.pickArmed);
	}

	if (state.pickArmed)
	{
		ImGui::TextWrapped(
			"Click one WORLD model outside the tool windows. Static background placements are selected in Map Tool.");
	}

	bool background = state.showBackground, effects = state.showEffects;

	if (ImGui::Checkbox("Show entire background map (preview)", &background))
	{
		(void)submit(ACTION::BACKGROUND, {}, background);
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Preview visibility for the entire background map; individual placements are edited and saved in Map Tool.");
	}

	if (ImGui::Checkbox("Show Effects (preview)", &effects))
	{
		(void)submit(ACTION::EFFECTS, {}, effects);
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Background Area: %s",
		state.backgroundAreaId.empty() ? "Unavailable" : state.backgroundAreaId.c_str());

	if (!state.backgroundAreaId.empty())
	{
		ImGui::TextWrapped(
			"Map folder: Data/Catalog/Maps.json, area %s, Placements/Scene",
			state.backgroundAreaId.c_str());
	}

	ImGui::BeginDisabled(!state.canEditBackground || !callbacks.pAuthoring);

	if (ImGui::Button("Edit background in Map Tool"))
	{
		(void)callbacks.Open_Background(classId, state.backgroundAreaId, m_Status);
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Edit Position, Rotation, Scale and Visible for each background placement in Map Tool. Use Save changes to store the edits and publish them for the next level entry.");

	if (!state.canEditBackground)
	{
		ImGui::TextDisabled("Play this Movie to edit its loaded background map.");
	}

	if (ImGui::Button("Clear preview filters"))
	{
		(void)submit(ACTION::CLEAR_PREVIEW);
	}

	ImGui::TextWrapped(
		"Solo isolates WORLD models. Background and Effects use their own preview checkboxes. These filters keep Movie time running and are not saved.");
	ImGui::InputTextWithHint("Search models", "Name, stable ID, WModel or material", m_Search.data(), m_Search.size());
	ImGui::Checkbox("Authored visible at cursor only", &m_VisibleAtCursorOnly);
	ImGui::Checkbox("Show deleted models (restore)", &m_ShowDeleted);

	const auto query = Lower(m_Search.data());
	vector<const CLASS_MOVIE_WORLD_ITEM*> visibleItems;
	visibleItems.reserve(state.items.size());

	// 판단 3. visibleItems에 넣을 값은 state.items의 각 항목에서 가져온다.
	for (const auto& item : state.items)
	{
		if ((!item.excluded || m_ShowDeleted) &&
			(item.excluded || !m_VisibleAtCursorOnly || (item.sampled && item.authoredVisible)) && Matches(item, query))
		{
			visibleItems.push_back(&item);
		}
	}

	const auto tableFlags =
		ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;

	// 판단 4. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("Models", 6, tableFlags, {0.f, 250.f}))
	{
		ImGui::TableSetupColumn("Model", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Preview", ImGuiTableColumnFlags_WidthFixed, 105.f);
		ImGui::TableSetupColumn("In Movie", ImGuiTableColumnFlags_WidthFixed, 65.f);
		ImGui::TableSetupColumn("Authored", ImGuiTableColumnFlags_WidthFixed, 70.f);
		ImGui::TableSetupColumn("Draw enabled", ImGuiTableColumnFlags_WidthFixed, 95.f);
		ImGui::TableSetupColumn("World XYZ (m)", ImGuiTableColumnFlags_WidthFixed, 155.f);
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableHeadersRow();

		// 필터는 전체 목록에 적용하되 버튼·문자열·셀은 실제 보이는 행만 제출한다.
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(visibleItems.size()));

		while (clipper.Step())
		{
			for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
			{
				const auto& item = *visibleItems[static_cast<size_t>(row)];
				ImGui::PushID(item.id.c_str());
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				string label = item.label.empty() ? item.id : item.label;

				if (item.excluded)
				{
					label += " [deleted]";
				}
				else if (item.solo)
				{
					label += " [solo]";
				}
				else if (item.muted)
				{
					label += " [muted]";
				}

				if (ImGui::Selectable((label + "##model").c_str(), item.selected))
				{
					(void)submit(ACTION::SELECT, item.id);
				}

				// 판단 4-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s\n%s", item.id.c_str(), item.modelAssetId.c_str());
				}

				ImGui::TableSetColumnIndex(1);
				bool muted = item.muted, solo = item.solo;

				// 판단 4-2. ‘M’의 값이 실제로 바뀐 경우에만 submit을 호출한다.
				if (ImGui::Checkbox("M", &muted))
				{
					(void)submit(ACTION::MUTE, item.id, muted);
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Mute this model in preview only.");
				}

				ImGui::SameLine();

				if (ImGui::Checkbox("S", &solo))
				{
					(void)submit(ACTION::SOLO, item.id, solo);
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Solo this WORLD model in preview only.");
				}

				ImGui::TableSetColumnIndex(2);
				bool included = !item.excluded;
				ImGui::BeginDisabled(unappliedRowDraft);

				if (ImGui::Checkbox("##included", &included))
				{
					(void)submit(ACTION::EXCLUDE, item.id, !included);
				}

				ImGui::EndDisabled();

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Include / exclude this model in the Movie. Save Movie persists it.");
				}

				ImGui::TableSetColumnIndex(3);
				ImGui::TextUnformatted(!item.sampled ? "No sample" : item.authoredVisible ? "Visible" : "Hidden");
				ImGui::TableSetColumnIndex(4);
				ImGui::TextUnformatted(item.drawn ? "Yes" : "No");
				ImGui::TableSetColumnIndex(5);

				if (item.sampled)
				{
					ImGui::Text("%.2f, %.2f, %.2f", item.position.x, item.position.y, item.position.z);
				}
				else
				{
					ImGui::TextUnformatted("Not sampled");
				}

				ImGui::PopID();
			}
		}

		ImGui::EndTable();
	}

	ImGui::TextDisabled(
		"%zu / %zu models. Authored is source visibility; Draw enabled includes preview filters, not material opacity.",
		visibleItems.size(),
		state.items.size());

	const auto selected = std::find_if(
		state.items.begin(),
		state.items.end(),
		[&](const auto& item)
		{
			return item.id == state.selectedId;
		});

	if (selected != state.items.end())
	{
		const auto& item = *selected;
		ImGui::SeparatorText("Selected model");
		ImGui::TextWrapped("%s", item.label.c_str());
		ImGui::TextWrapped("Stable ID: %s", item.id.c_str());
		ImGui::TextWrapped(
			"Instance: %s | Slot: %s | Object: %s",
			item.instanceId.c_str(),
			item.slotId.c_str(),
			item.objectId.c_str());
		ImGui::TextWrapped("WModel: %s", item.modelAssetId.c_str());

		if (item.sampled)
		{
			ImGui::Text("World XYZ: %.3f, %.3f, %.3f m", item.position.x, item.position.y, item.position.z);
		}

		ImGui::BeginDisabled(!state.active);

		if (ImGui::Button(item.solo ? "Unsolo WORLD" : "Solo WORLD"))
		{
			(void)submit(ACTION::SOLO, item.id, !item.solo);
		}

		ImGui::SameLine();

		if (ImGui::Button(item.muted ? "Unmute" : "Mute"))
		{
			(void)submit(ACTION::MUTE, item.id, !item.muted);
		}

		ImGui::SameLine();

		if (ImGui::Button("Focus selected"))
		{
			(void)submit(ACTION::FOCUS, item.id);
		}

		ImGui::EndDisabled();
		ImGui::Text("Meshes: %u | Materials: %zu", item.meshCount, item.materials.size());

		if (state.pickedMesh != UINT32_MAX)
		{
			ImGui::Text("Picked mesh: %u", state.pickedMesh);
		}

		if (ImGui::TreeNode("Mesh / material information"))
		{
			for (const auto& material : item.materials)
			{
				ImGui::TextWrapped("%s", material.c_str());
			}

			if (item.materials.empty())
			{
				ImGui::TextDisabled("No material information is available for this model.");
			}

			ImGui::TreePop();
		}

		ImGui::BeginDisabled(unappliedRowDraft);

		if (ImGui::Button(item.excluded ? "Restore to Movie" : "Delete from Movie"))
		{
			(void)submit(ACTION::EXCLUDE, item.id, !item.excluded);
		}

		ImGui::EndDisabled();
	}

	ImGui::SeparatorText("Movie source");
	ImGui::TextWrapped(
		"Delete / Restore changes the Movie draft immediately. Save Movie stores that change. Deleted models remain in this list for Restore; Clear preview filters does not restore them.");

	if (unappliedRowDraft)
	{
		ImGui::TextWrapped(
			"Apply the edited timeline row or use its Save movie button before deleting, saving or reloading here.");
	}

	ImGui::BeginDisabled(unappliedRowDraft);

	if (ImGui::Button("Save Movie"))
	{
		(void)submit(ACTION::SAVE);
	}

	ImGui::SameLine();

	if (ImGui::Button("Reload saved Movie"))
	{
		if (state.dirty)
		{
			ImGui::OpenPopup("Discard Movie draft?");
		}
		else
		{
			(void)submit(ACTION::RELOAD);
		}
	}

	ImGui::EndDisabled();

	if (ImGui::BeginPopupModal("Discard Movie draft?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextWrapped("Reload discards the unsaved Movie changes and reads the saved Movie sources.");

		if (ImGui::Button("Discard draft and reload"))
		{
			(void)submit(ACTION::RELOAD);
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Keep editing"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	if (state.dirty)
	{
		ImGui::TextUnformatted("Movie has unsaved source changes.");
	}

	ImGui::TextWrapped("Save / Reload can stop playback. Press Play All again to replay the resulting Movie.");

	if (!state.status.empty())
	{
		ImGui::TextWrapped("%s", state.status.c_str());
	}

	if (!m_Status.empty())
	{
		ImGui::TextWrapped("%s", m_Status.c_str());
	}

	ImGui::PopID();
}
NS_END
