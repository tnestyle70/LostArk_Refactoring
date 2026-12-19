#include "ClassSelectionWorkbenchSession.h"
#include "Client_StdDefines.h"
#include "EffectRecoveryCamera.h"
#include "CompositionWorkbenchSession.h"
#include "SequencerMovieTransformCodec.h"
#include "CompositionTimeline.h"
#include "SequenceCameraEditor.h"
#include "ClassMovieInspector.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "imgui.h"

using namespace Client::CompositionTimeline;

NS_BEGIN(ClassSelectionWorkbenchSessionPrivate)
using PANE = Client::COMPOSITION_WORKBENCH_PANE;
using namespace Client::SequencerMovieTransform;

// Movie의 제외 목록은 직업별 objectId를 보관한다. 단일 박스 편집은 같은 원본을 쓰는
// 다른 박스가 현재 단계와 맞은편 단계 모두에 없을 때만 이 목록으로 표현할 수 있다.
static bool Is_FiniteNumber(double number)
{
	return std::isfinite(number);
}

//  복제한 키는 같은 행 안에서 충돌하지 않는 편집 ID를 부여한다.
static bool Has_MovieKey(const Client::DATA_JSON_VALUE::ARRAY& items, const string& candidate)
{
	// 판단 1. items의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& item : items)
	{
		const auto* other = item.Find("keyId");

		if (other && other->Is_String() && other->Get_String() == candidate)
		{
			return true;
		}
	}

	return false;
}

bool IsSingleMovieObjectBox(
	const Client::CLASS_MOVIE_WORLD_ITEM& selected,
	const Client::CLASS_MOVIE_INSPECTION_STATE& phase,
	const Client::CLASS_MOVIE_INSPECTION_STATE& otherPhase)
{
	return std::ranges::count(phase.items, selected.objectId, &Client::CLASS_MOVIE_WORLD_ITEM::objectId) == 1 &&
		   std::ranges::find(otherPhase.items, selected.objectId, &Client::CLASS_MOVIE_WORLD_ITEM::objectId) ==
			   otherPhase.items.end();
}

// Inspector가 임시 DATA_JSON_VALUE를 재귀 편집한다. 필드/배열 값을 복사해 바꾼 뒤 교체하며 identity 필드는 읽기 전용으로 전달한다.
// selections는 JSON 경로별 선택 index의 UI 상태다. 원본 ID·문서 저장을 소유하지 않는다.
// 호출 위치 · CClassSelectionWorkbenchSession::Render_Authoring
bool EditMovieValue(
	const char* label,
	Client::DATA_JSON_VALUE& value,
	map<string, int>& selections,
	const string& path,
	const bool readOnly = false)
{
	using Json = Client::DATA_JSON_VALUE;
	bool changed = false;
	ImGui::PushID(path.c_str());
	ImGui::BeginDisabled(readOnly);

	// 판단 1. value의 JSON 태그를 검사한 뒤 Get_Number로 값을 읽는다.
	if (value.Is_Number())
	{
		double number = value.Get_Number();

		if (ImGui::InputDouble(label, &number, 0., 0., "%.9g") && std::isfinite(number))
		{
			value = Json::Number(number, value.Was_FloatingPointToken());
			changed = true;
		}
	}
	// 판단 1-1. value의 JSON 태그를 검사한 뒤 Get_Boolean로 값을 읽는다.
	else if (value.Is_Boolean())
	{
		bool boolean = value.Get_Boolean();

		if (ImGui::Checkbox(label, &boolean))
		{
			value = Json::Boolean(boolean);
			changed = true;
		}
	}
	// 판단 1-1-1. value의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
	else if (value.Is_String())
	{
		if (readOnly)
		{
			ImGui::TextWrapped("%s: %s", label, value.Get_String().c_str());
		}
		else
		{
			vector<char> text((std::max)(size_t(2048), value.Get_String().size() + 512), '\0');
			std::copy(value.Get_String().begin(), value.Get_String().end(), text.begin());

			if (ImGui::InputText(label, text.data(), text.size()))
			{
				value = Json::String(text.data());
				changed = true;
			}
		}
	}
	// 판단 1-1-1-1. value의 JSON 태그를 검사한 뒤 Get_Object로 값을 읽는다.
	else if (value.Is_Object())
	{
		if (ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_DefaultOpen))
		{
			auto fields = value.Get_Object();

			for (auto& [name, child] : fields)
			{
				const bool identity = name.ends_with("Id") || name == "slotId" || name == "source" ||
									  name == "family" || name == "materialName" || name == "parameter";

				changed |= EditMovieValue(name.c_str(), child, selections, path + "/" + name, readOnly || identity);
			}

			if (changed)
			{
				value = Json::Object(std::move(fields), value.Get_ObjectInsertionOrder());
			}

			ImGui::TreePop();
		}
	}
	// 판단 1-1-1-1-1. value의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
	else if (value.Is_Array())
	{
		const auto& source = value.Get_Array();
		const bool vector = !source.empty() && source.size() <= 4u && std::ranges::all_of(source, &Json::Is_Number);

		if (vector)
		{
			array<double, 4> numbers{};

			for (size_t i = 0; i < source.size(); ++i)
			{
				numbers[i] = source[i].Get_Number();
			}

			if (ImGui::InputScalarN(
					label,
					ImGuiDataType_Double,
					numbers.data(),
					static_cast<int>(source.size()),
					nullptr,
					nullptr,
					"%.9g") &&
				std::ranges::all_of(numbers, Is_FiniteNumber))
			{
				Json::ARRAY items;

				for (size_t i = 0; i < source.size(); ++i)
				{
					items.push_back(Json::Number(numbers[i]));
				}

				value = Json::Array(std::move(items));
				changed = true;
			}
		}
		else if (ImGui::TreeNode(label, "%s (%zu)", label, source.size()))
		{
			if (!source.empty())
			{
				int& index = selections[path];
				ImGui::InputInt("Key / item", &index);
				index = std::clamp(index, 0, static_cast<int>(source.size()) - 1);
				Json edited = source[index];
				changed = EditMovieValue("Values", edited, selections, path + "/" + std::to_string(index), readOnly);

				auto items = source;

				if (changed)
				{
					items[index] = std::move(edited);
				}

				const bool key = items[index].Is_Object() && items[index].Find("timeMs");

				if (key && !readOnly)
				{
					// 판단 1-1-1-1-1-1. ‘Duplicate key’에 선택 입력이 들어온 프레임에만 items.insert을 호출한다.
					if (ImGui::Button("Duplicate key"))
					{
						auto duplicate = items[index];
						auto fields = duplicate.Get_Object();

						// 판단 1-1-1-1-1-1-1. id->second의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
						if (auto id = fields.find("keyId"); id != fields.end() && id->second.Is_String())
						{
							const string stem = id->second.Get_String() + ".edit";
							size_t suffix = 1;

							while (Has_MovieKey(items, stem + std::to_string(suffix)))
							{
								++suffix;
							}

							id->second = Json::String(stem + std::to_string(suffix));
						}

						if (auto time = fields.find("timeMs"); time != fields.end() && time->second.Is_Number())
						{
							time->second = Json::Number(time->second.Get_Number() + 1.);
						}

						items.insert(
							items.begin() + index + 1,
							Json::Object(std::move(fields), duplicate.Get_ObjectInsertionOrder()));
						++index;
						changed = true;
					}

					ImGui::SameLine();
					ImGui::BeginDisabled(items.size() <= 1u);

					if (ImGui::Button("Delete key"))
					{
						items.erase(items.begin() + index);
						index = (std::max)(0, index - 1);
						changed = true;
					}

					ImGui::EndDisabled();
				}

				if (changed)
				{
					value = Json::Array(std::move(items));
				}
			}

			ImGui::TreePop();
		}
	}
	else
	{
		ImGui::Text("%s: empty", label);
	}

	ImGui::EndDisabled();
	ImGui::PopID();

	return changed;
}

// movie callback을 공용 세션 interface에 맞추는 구현이다. movie clock을 별도로 돌리지 않고 Level이 준 state와 명령을 연결한다.
class CClassSelectionWorkbenchSession final : public Client::ICompositionWorkbenchSession,
											  private Client::ISequenceCameraSource
{
public:
	// 무비는 전용 편집·이력 명령을 사용한다. 공용 단축키에는 지원하지 않는 명령의 기존 상태 설명을 돌려준다.
	Client::ISequencerDocument& Get_EditCommands() noexcept override
	{
		return m_UnsupportedCompositionEdits;
	}

	bool Capture_FreeCamera(Client::VALTAN_CINEMATIC_CAMERA_POSE& pose, string& status) override
	{
		return m_Callbacks.captureFreeCamera && m_Callbacks.captureFreeCamera(pose, status);
	}

	using CALLBACKS = Client::CLASS_SELECTION_PREVIEW_CALLBACKS;
	using STATE = Client::CLASS_SELECTION_PREVIEW_STATE;

	// 셸과 Movie 전용 재생 버튼이 패널 렌더 뒤에 호출한다. 실제 Level의 재생권과
	// 선택 모델의 instance·slot ID를 최신 상태에서 확인한 뒤 기존 Movie 명령을 사용한다.
	bool Execute_WorkbenchAction(Client::COMPOSITION_WORKBENCH_ACTION action, string& status) override
	{
		using ACTION = Client::COMPOSITION_WORKBENCH_ACTION;
		const auto state = Read_State();

		if (action == ACTION::PLAY_PREVIEW)
		{
			if (!state.available || !m_Callbacks.pAuthoring || !m_Callbacks.pAuthoring->Play_SelectionMovie())
			{
				status = Read_State().status;

				if (status.empty())
				{
					status = "This Movie preview is unavailable.";
				}

				return false;
			}

			m_FollowPlayback = true;
			Claim_Playback();
			status = "Movie preview started.";
			return true;
		}

		// 판단 1. ACTION::STOP_PREVIEW 상태에 들어온 경우의 동작은 stop 호출로 처리한다.
		if (action == ACTION::STOP_PREVIEW)
		{
			if (!m_OwnsPlayback || !state.active || state.ownerToken != m_OwnerToken || !m_Callbacks.stop)
			{
				status = "This Movie session has no active preview to stop.";
				return false;
			}

			m_Callbacks.stop();
			m_OwnsPlayback = false;
			status = "Movie preview stopped.";
			return true;
		}

		if (action != ACTION::DELETE_SELECTION || m_SelectedKind != "World Model" || m_SelectedBox.empty() ||
			m_SelectedBox == "background")
		{
			status = "Select a Movie actor or world model to remove from this Movie.";
			return false;
		}

		const auto& readItems =
			m_Callbacks.inspection.timelineState ? m_Callbacks.inspection.timelineState : m_Callbacks.inspection.state;

		if (!m_OpenedAuthoring || !state.available || state.selectedClassId != m_State.selectedClassId || m_RowDirty ||
			m_Drag || state.authoringPublishPending || !readItems || !m_Callbacks.inspection.command)
		{
			status = "The selected Movie model cannot be removed during the current edit.";
			return false;
		}

		const auto inspection = readItems(state.selectedClassId, m_ViewLoop);
		auto selected = inspection.items.begin();

		while (selected != inspection.items.end() && (selected->id != m_SelectedBox || selected->excluded))
		{
			++selected;
		}

		// 판단 2. inspection.items의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (selected == inspection.items.end())
		{
			status = "The selected model is absent or already excluded.";
			return false;
		}

		// Movie의 기존 제외 목록은 Intro와 Loop가 공유하는 objectId를 저장한다. 박스 하나를
		// 지우라는 명령이 다른 배치까지 숨기게 되면, 사용자가 장면 전체 제외를 직접 선택하게 한다.
		const auto otherPhase = readItems(state.selectedClassId, !m_ViewLoop);

		if (!IsSingleMovieObjectBox(*selected, inspection, otherPhase))
		{
			status =
				"This Movie object has other model boxes. Use Delete from Movie to exclude it across Intro and Loop.";
			return false;
		}

		const bool removed = Submit_Inspection(Client::CLASS_MOVIE_INSPECTION_ACTION::EXCLUDE, m_SelectedBox);
		status = m_EditStatus;

		return removed;
	}

	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::On_WorkbenchDeactivated
	// false 값을 m_OwnsPlayback에 기록한다.
	void On_WorkbenchDeactivated() override
	{
		const auto state = Read_State();

		if (m_OwnsPlayback && state.active && state.ownerToken == m_OwnerToken && m_Callbacks.stop)
		{
			m_Callbacks.stop();
		}

		m_OwnsPlayback = false;
		m_Scrubbing = false;
		m_Pending = COMMAND::NONE;
		m_Drag.reset();
		m_DeleteWorldItem.clear();
		m_RequestedRepeatMovie.reset();
		m_ShowDetailsRequested = false;
		m_MovieLayout = {};
		m_HistoryRequest = 0;

		if (m_Callbacks.finishHistory)
		{
			m_Callbacks.finishHistory();
		}
	}

	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::Begin_WorkbenchFrame
	void Begin_WorkbenchFrame() override
	{
		m_State = Read_State();

		if (!m_State.available)
		{
			m_OpenedAuthoring = false;
		}
		else if (!m_OpenedAuthoring && m_Callbacks.beginAuthoring)
		{
			m_OpenedAuthoring = m_Callbacks.beginAuthoring(m_EditStatus);
			m_State = Read_State();
		}

		// 다른 도구의 Save/Undo가 들어오면 과거 선택 모델의 Revert로 새 값을 덮지 않는다.
		if (m_ModelTransformRevert && m_ModelTransformRevert->generation != m_State.authoringGeneration)
		{
			m_ModelTransformRevert.reset();
		}

		Refresh_RowSource();

		// 판단 1. 작업대가 열려 있어도 소유 토큰이 바뀌면 이전 세션의 편집 명령을 적용할 수 없다. 현재 프레임의 편집 권한을 먼저 확인한다.
		if (!m_State.active || m_State.ownerToken != m_OwnerToken)
		{
			m_OwnsPlayback = false;
		}

		if (!m_RowDirty && m_FollowPlayback && m_State.active && m_State.activeClassId == m_State.selectedClassId &&
			m_ViewLoop != m_State.looping)
		{
			m_ViewLoop = m_State.looping;
			m_SelectedBox.clear();
			m_SelectedKind.clear();
			m_SelectedRow.clear();
			m_EditBox.reset();
			m_CameraEditor = {};
			m_Drag.reset();
		}

		m_Timeline = m_Callbacks.timeline ? m_Callbacks.timeline(m_State.selectedClassId, m_ViewLoop) : nullptr;

		if (!m_Scrubbing && MatchesPlayback())
		{
			m_EditMs = static_cast<float>(m_State.clockMs);
		}
		else if (!m_Scrubbing)
		{
			m_EditMs = static_cast<float>(std::clamp(
				double(m_EditMs),
				0.,
				(std::max)(0., m_ViewLoop ? m_State.loopDurationMs : m_State.introDurationMs)));
		}

		Sync_WorldSelection();
	}

	// CBoxDetail이 요청할 때 현재 Movie 문서의 이력 선택 ID를 동기화한 뒤 해당 박스의 입력을 그린다.
	void Render_SelectedBoxDetail(Client::BOX_DETAIL_HOST) override
	{
		Sync_HistorySelection();
		Render_Details();
	}

	// Resources에서 성공한 사용자 선택 한 번에만 닫힌 Box Detail을 다시 연다.
	Client::COMPOSITION_WORKBENCH_VIEW_REQUEST Consume_WorkbenchViewRequest() override
	{
		Client::COMPOSITION_WORKBENCH_VIEW_REQUEST request;
		request.showDetails = std::exchange(m_ShowDetailsRequested, false);

		return request;
	}

	void Render_ContentPane(const PANE pane) override
	{
		Sync_HistorySelection();

		// 판단 1. PANE::ACTIONS은 SeparatorText, PANE::TOOLBAR은 Render_Transport에서 처리한다.
		switch (pane)
		{
		case PANE::ACTIONS:
			ImGui::SeparatorText("World sequences");
			// 판단 1-1. ‘World’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
			if (ImGui::BeginCombo("World##ClassSelection", "Character Select"))
			{
				ImGui::Selectable("Character Select", true);
				ImGui::EndCombo();
			}
			Render_CategorySelector();
			break;
		case PANE::TOOLBAR:
			Render_Transport();
			break;
		case PANE::SEQUENCER:
			Render_Timeline();
			break;
		case PANE::RESOURCES:
			Render_MovieResources();
			break;
		case PANE::PREVIEW:
			ImGui::TextWrapped("Play opens the selected class movie on its original stage.");
			ImGui::TextWrapped("All rows use Movie time. Source time preserves the original slow-motion curve.");
			ImGui::TextWrapped(
				"Select a box to edit its rows and keys. Apply, Save, Reload and Play use the same F1 movie owner.");
			m_WorldInspector.Render(m_Callbacks.inspection, m_State.selectedClassId, m_ViewLoop, m_RowDirty);
			break;
		default:
			break;
		}
	}

	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::End_WorkbenchFrame
	void End_WorkbenchFrame() override
	{
		// Inspector의 원본 변경 명령은 행 pane 렌더가 끝난 뒤 처리한다.
		// 이번 프레임의 카메라 창이 행을 편집하기 전에, 수정 중이 아닌 캐시 행만 새 원본으로 맞춘다.
		m_State = Read_State();
		Refresh_RowSource();
		Render_CameraWindow();
		Render_VisibilityWindow();
		Sync_WorldSelection();
		Sync_HistorySelection();

		if (Process_HistoryRequest())
		{
			return;
		}

		if (!m_DeleteWorldItem.empty())
		{
			if (!m_RowDirty && !m_State.authoringPublishPending)
			{
				(void)Submit_Inspection(Client::CLASS_MOVIE_INSPECTION_ACTION::EXCLUDE, m_DeleteWorldItem);
			}

			m_DeleteWorldItem.clear();
		}

		if (m_RequestedRepeatMovie)
		{
			// 판단 1. Save 전에 대기 중인 변경을 제출한다. 이후 같은 프레임에 열린 카메라 편집이
			// 소유하는 미적용 행까지 무효화하지 않도록 적용 순서를 유지한다.
			if (!m_RowDirty && m_OpenedAuthoring && !m_State.authoringPublishPending && m_Callbacks.setRepeatMovie)
			{
				(void)m_Callbacks.setRepeatMovie(
					m_RequestedRepeatMovie->classId,
					m_RequestedRepeatMovie->repeat,
					m_EditStatus);
				m_State = Read_State();
				Refresh_RowSource();
			}
			else
			{
				m_EditStatus = "Apply or revert pending row edits before changing Movie repeat.";
			}

			m_RequestedRepeatMovie.reset();
		}

		if (m_SaveRequested && m_RowDirty)
		{
			m_ApplyRequested = true;
		}

		if (m_RequestedRate && m_Callbacks.setPlaybackRate)
		{
			(void)m_Callbacks.setPlaybackRate(*m_RequestedRate);
		}

		m_RequestedRate.reset();

		if (m_ApplyRequested && m_EditBox && m_Callbacks.applyBox)
		{
			// 판단 2. 카메라 key 추가·삭제는 행 적용보다 먼저 선택을 바꾼다.
			// Undo에는 편집 전 key를, Redo에는 편집 후 key를 남긴다.
			if (m_CameraHistorySelection && m_Callbacks.setHistorySelection)
			{
				m_Callbacks.setHistorySelection(*m_CameraHistorySelection);
			}

			// clockKeys가 수천 개일 수 있다. 표시 프레임에는 현재 행을 사용하고 Apply 때만 설정과 함께 복사한다.
			Client::DATA_JSON_VALUE clock;

			if (m_EditBox->kind == "Time Control")
			{
				clock = Client::DATA_JSON_VALUE::Object(
					{{"timeControlEnabled", Client::DATA_JSON_VALUE::Boolean(m_EditTimeControlEnabled)},
					 {"clockKeys", m_EditValue}});
			}

			const auto& replacement = m_EditBox->kind == "Time Control" ? clock : m_EditValue;

			if (!Row_SourceChanged() && m_Callbacks.applyBox(*m_EditBox, replacement, m_EditStatus))
			{
				// 다음 프레임이 자기 live 변경을 외부 충돌로 보지 않도록 generation을 함께 갱신한다.
				m_State = Read_State();

				if (m_ModelTransformRevert)
				{
					m_ModelTransformRevert->generation = m_State.authoringGeneration;
				}

				if (m_ModelTransformReverting)
				{
					m_ModelTransformRevert.reset();
				}

				m_EditBox.reset();
				m_RowDirty = false;
			}

			m_ModelTransformReverting = false;
			Sync_HistorySelection();
		}

		if (!m_RowDirty)
		{
			m_CameraHistorySelection.reset();
		}

		m_ApplyRequested = false;

		if (m_SaveRequested && !m_RowDirty && m_Callbacks.saveAuthoring && m_Callbacks.saveAuthoring(m_EditStatus))
		{
			m_EditBox.reset();
			m_ModelTransformRevert.reset();
		}

		if (m_PublishRequested && !m_RowDirty && m_Callbacks.publishAuthoring)
		{
			m_Callbacks.publishAuthoring(m_EditStatus);
		}

		m_PublishRequested = false;
		m_SaveRequested = false;

		if (m_ReloadRequested && m_Callbacks.reloadAuthoring && m_Callbacks.reloadAuthoring(m_EditStatus))
		{
			m_EditBox.reset();
			m_RowDirty = false;
			m_CameraHistorySelection.reset();
			m_ModelTransformRevert.reset();
		}

		m_ReloadRequested = false;

		if (!m_OpenEffect.empty() && m_Callbacks.pAuthoring)
		{
			// V1 편집기를 여는 callback이 이 pane를 즉시 비활성화할 수 있다.
			// 먼저 movie를 넘기고, 수락에 실패하면 이쪽의 재생 소유 표시를 복구한다.
			const bool owned = std::exchange(m_OwnsPlayback, false);

			if (!m_Callbacks.pAuthoring
					 ->Open_MovieEffectEditor(m_State.selectedClassId, m_ViewLoop, m_OpenEffect, m_EditStatus))
			{
				m_OwnsPlayback = owned;
			}
		}

		m_OpenEffect.clear();

		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsAnyItemActive() && m_Callbacks.finishHistory)
		{
			m_Callbacks.finishHistory();
		}

		const auto command = std::exchange(m_Pending, COMMAND::NONE);

		switch (command)
		{
		case COMMAND::PLAY:
			Execute_WorkbenchAction(Client::COMPOSITION_WORKBENCH_ACTION::PLAY_PREVIEW, m_EditStatus);
			break;
		case COMMAND::STOP:
			Execute_WorkbenchAction(Client::COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW, m_EditStatus);
			break;
		case COMMAND::DELETE_BOX:
			Execute_WorkbenchAction(Client::COMPOSITION_WORKBENCH_ACTION::DELETE_SELECTION, m_EditStatus);
			break;
		case COMMAND::PAUSE:
			if (m_Callbacks.setPaused)
			{
				m_Callbacks.setPaused(m_RequestedPause);
				Claim_Playback();
			}
			break;
		case COMMAND::SEEK:
			if (m_Callbacks.setPaused)
			{
				m_Callbacks.setPaused(true);
			}
			if (m_Callbacks.seek && m_Callbacks.seek(m_SeekLoop, m_SeekMs))
			{
				if (m_Callbacks.setPaused)
				{
					m_Callbacks.setPaused(true);
				}

				Claim_Playback();
			}
			break;
		default:
			break;
		}
	}

private:
	enum class COMMAND
	{
		NONE,
		PLAY,
		STOP,
		PAUSE,
		SEEK,
		DELETE_BOX
	};

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Claim_Playback (반환값을 state에 저장)
	// state에 status 값을 모아 결과로 반환한다.
	STATE Read_State() const
	{
		// 판단 1. state.status 갱신에 필요한 state의 조건을 먼저 확인한다. m_Callbacks.state인 경우에는 이 호출을 끝낸다.
		if (m_Callbacks.state)
		{
			return m_Callbacks.state();
		}

		STATE state;
		state.status = "Enter Character Select from the Lobby to play this sequence.";

		return state;
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_CameraWindow (반환값을 beforeSelection에 저장)
	// 반환할 selection의 classId에 m_State.selectedClassId를 기록한다. kind에는 m_SelectedKind를 대응시킨다.
	Client::CLASS_MOVIE_HISTORY_SELECTION Capture_HistorySelection() const
	{
		Client::CLASS_MOVIE_HISTORY_SELECTION selection;
		selection.classId = m_State.selectedClassId;
		selection.kind = m_SelectedKind;
		selection.boxId = m_SelectedBox;
		selection.keyId = m_CameraEditor.selectedKeyId;
		selection.loop = m_ViewLoop;
		selection.cursorMs = MatchesPlayback() ? m_State.clockMs : double(m_EditMs);

		return selection;
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::End_WorkbenchFrame
	// 편집기의 현재 선택 상태를 캡처해 이력 선택 콜백으로 보낸다.
	void Sync_HistorySelection()
	{
		// 판단 1. 연결된 콜백이 없으면 건너뛴다.
		if (m_Callbacks.setHistorySelection)
		{
			m_Callbacks.setHistorySelection(Capture_HistorySelection());
		}
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_HistoryButtons (반환값을 blocked에 저장)
	// 저작 데이터가 없거나 편집·드래그·탐색·저장·게시·재로드·기타 명령이 대기 중이면 이력 이동을 막아 진행 중인 작업을 보존한다.
	bool History_Blocked() const
	{
		return !m_State.available || !m_OpenedAuthoring || m_State.authoringPublishPending || m_RowDirty ||
			   m_Drag.has_value() || m_Scrubbing || m_ApplyRequested || m_SaveRequested || m_PublishRequested ||
			   m_ReloadRequested || m_RequestedRepeatMovie.has_value() || !m_DeleteWorldItem.empty() ||
			   !m_OpenEffect.empty() || m_Pending != COMMAND::NONE;
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_CameraWindow
	// “Redo” 조작을 받으면 m_HistoryRequest를 1로 갱신해 선택 상태를 다음 프레임에 유지한다.
	void Render_HistoryButtons()
	{
		const bool blocked = History_Blocked();
		ImGui::BeginDisabled(blocked || !m_State.canUndoAuthoring || !m_Callbacks.undoAuthoring);

		// 판단 1. ‘Undo’에 선택 입력이 들어온 프레임에만 m_HistoryRequest에 -1 값을 저장한다.
		if (ImGui::Button("Undo"))
		{
			m_HistoryRequest = -1;
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(blocked || !m_State.canRedoAuthoring || !m_Callbacks.redoAuthoring);

		if (ImGui::Button("Redo"))
		{
			m_HistoryRequest = 1;
		}

		ImGui::EndDisabled();

		if (!blocked && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
			!ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() && ImGui::GetIO().KeyCtrl)
		{
			if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
			{
				m_HistoryRequest = ImGui::GetIO().KeyShift ? 1 : -1;
			}
			else if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
			{
				m_HistoryRequest = 1;
			}
		}
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::End_WorkbenchFrame
	// false 값을 m_OwnsPlayback에 기록한다. selection.loop 값을 m_ViewLoop에 대응시켜 기록한다.
	bool Process_HistoryRequest()
	{
		const int direction = std::exchange(m_HistoryRequest, 0);

		if (!direction || History_Blocked())
		{
			return false;
		}

		const auto& apply = direction < 0 ? m_Callbacks.undoAuthoring : m_Callbacks.redoAuthoring;
		Client::CLASS_MOVIE_HISTORY_SELECTION selection;

		// 판단 1. undo·redo가 실제 데이터를 복원한 경우에만 화면 선택과 타임라인을 그 결과에 맞춘다.
		if (!apply || !apply(selection, m_EditStatus))
		{
			return false;
		}

		m_State = Read_State();

		const auto option =
			std::ranges::find(m_State.options, selection.classId, &Client::CLASS_SELECTION_PREVIEW_OPTION::classId);

		if (option != m_State.options.end() && m_Callbacks.selectCategory)
		{
			m_Callbacks.selectCategory(static_cast<size_t>(option - m_State.options.begin()));
		}

		m_State = Read_State();
		m_OwnsPlayback = false;
		m_FollowPlayback = false;
		m_ViewLoop = selection.loop;
		m_EditMs = static_cast<float>(std::clamp(
			selection.cursorMs,
			0.,
			(std::max)(0., m_ViewLoop ? m_State.loopDurationMs : m_State.introDurationMs)));
		m_SelectedKind.clear();
		m_SelectedRow.clear();
		m_SelectedBox.clear();
		m_EditBox.reset();
		m_CameraEditor = {};
		m_KeySelections.clear();
		m_ModelPositionDelta = {};
		m_Timeline = m_Callbacks.timeline ? m_Callbacks.timeline(m_State.selectedClassId, m_ViewLoop) : nullptr;

		if (m_Timeline && m_State.selectedClassId == selection.classId)
		{
			for (const auto& row : m_Timeline->rows)
			{
				if (row.kind == selection.kind)
				{
					for (const auto& box : row.boxes)
					{
						if (box.id == selection.boxId)
						{
							m_InspectedWorldId.clear();

							const auto historyStatus = m_EditStatus;

							Select_Box(row, box);
							m_EditStatus = historyStatus;
							m_CameraEditor.selectedKeyId = selection.keyId;
						}
					}
				}
			}
		}

		m_PendingWorldSelection.clear();
		m_ObservedWorldClass = m_State.selectedClassId;
		m_ObservedWorldLoop = m_ViewLoop;

		if (m_Callbacks.inspection.selection)
		{
			const auto inspection = m_Callbacks.inspection.selection(m_State.selectedClassId, m_ViewLoop);

			m_ObservedWorldId = inspection.selectedId;
			m_ObservedWorldGeneration = inspection.selectionGeneration;
		}

		return true;
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::End_WorkbenchFrame
	// state.ownerToken 값을 m_OwnerToken에 대응시켜 기록한다.
	void Claim_Playback()
	{
		const auto state = Read_State();

		m_OwnerToken = state.ownerToken;
		m_OwnsPlayback = state.active;
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_Details (timeMs에 box->movieStartMs 전달)
	void Queue_Seek(const bool loop, const double timeMs)
	{
		m_SeekLoop = loop;

		// 슬라이더 입력은 float이고 원본 slomo 길이는 double이다.
		// 반올림으로 마지막 tick이 끝을 넘어도 유효한 phase 끝을 seek하도록 제한한다.
		const double durationMs = loop ? m_State.loopDurationMs : m_State.introDurationMs;

		m_SeekMs = std::clamp(timeMs, 0., (std::max)(0., durationMs));
		m_Pending = COMMAND::SEEK;
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_Transport
	// 0.f 값을 m_EditMs에 대응시켜 기록한다.
	void Render_CategorySelector()
	{
		ImGui::BeginDisabled(!m_Callbacks.selectCategory || m_State.options.empty() || m_RowDirty);

		// 판단 1. ‘Category’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Category##ClassMovie", m_State.selectedLabel.c_str()))
		{
			for (size_t i = 0u; i < m_State.options.size(); ++i)
			{
				const auto& option = m_State.options[i];
				ImGui::PushID(option.categoryId.c_str());

				const bool selected = i == m_State.selectedCategory;

				if (ImGui::Selectable(option.label.c_str(), selected) && m_Callbacks.selectCategory)
				{
					m_Callbacks.selectCategory(i);
					m_Scrubbing = false;
					m_Pending = COMMAND::NONE;
					m_RequestedRepeatMovie.reset();
					m_State = Read_State();
					m_SelectedBox.clear();
					m_SelectedRow.clear();
					m_SelectedKind.clear();
					m_ViewLoop = false;
					m_EditMs = 0.f;
					m_EditBox.reset();
					m_CameraEditor = {};
					m_Drag.reset();
					m_Timeline = m_Callbacks.timeline ? m_Callbacks.timeline(m_State.selectedClassId, false) : nullptr;
				}

				if (selected)
				{
					ImGui::SetItemDefaultFocus();
				}

				ImGui::PopID();
			}

			ImGui::EndCombo();
		}

		ImGui::EndDisabled();
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_Timeline
	// “Save” 조작을 받으면 m_SaveRequested를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
	void Render_PlaybackButtons(const bool sequencer)
	{
		if (sequencer)
		{
			ImGui::BeginDisabled(!m_OpenedAuthoring || m_State.authoringPublishPending);

			// 판단 1. ‘Save’에 선택 입력이 들어온 프레임에만 m_SaveRequested에 true 값을 저장한다.
			if (ImGui::Button("Save"))
			{
				m_SaveRequested = true;
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
		}

		ImGui::BeginDisabled(!m_State.available || !m_Callbacks.pAuthoring);

		const bool restarting = m_State.active && m_State.activeClassId == m_State.selectedClassId;

		if (ImGui::Button(sequencer ? "Play" : restarting ? "Play All (restart intro)" : "Play All"))
		{
			m_Pending = COMMAND::PLAY;
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(!m_State.active || m_State.completedHold || !m_Callbacks.setPaused);

		if (ImGui::Button(m_State.paused ? "Resume" : "Pause"))
		{
			m_RequestedPause = !m_State.paused;
			m_Pending = COMMAND::PAUSE;
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(
			!m_OwnsPlayback || !m_State.active || m_State.ownerToken != m_OwnerToken || !m_Callbacks.stop);

		if (ImGui::Button("Stop"))
		{
			m_Pending = COMMAND::STOP;
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		Render_HistoryButtons();

		if (sequencer)
		{
			ImGui::SameLine();
			ImGui::BeginDisabled(
				m_RowDirty || m_State.authoringPublishPending || !m_State.available || !m_Callbacks.seek);

			if (ImGui::Button("Reset"))
			{
				Queue_Seek(m_ViewLoop, 0.);
			}

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip("Pause at the start of the selected Intro or Loop.");
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::Text(
				"%s | %.0f / %.0f ms",
				m_State.authoringDirty || m_RowDirty ? "Unsaved" : "Saved",
				MatchesPlayback() ? m_State.clockMs : double(m_EditMs),
				m_ViewLoop ? m_State.loopDurationMs : m_State.introDurationMs);
		}
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::Render_ContentPane
	// “Save movie” 조작을 받으면 m_SaveRequested를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
	void Render_Transport()
	{
		ImGui::TextUnformatted("World / Character Select");
		Render_CategorySelector();
		bool repeatMovie = m_State.repeatMovie;
		ImGui::BeginDisabled(
			!m_State.available || !m_OpenedAuthoring || !m_Callbacks.setRepeatMovie || m_RowDirty ||
			m_State.authoringPublishPending);

		if (ImGui::Checkbox("Repeat movie", &repeatMovie))
		{
			m_RequestedRepeatMovie = REPEAT_MOVIE_REQUEST{m_State.selectedClassId, repeatMovie};
		}

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"Off: Play All runs the intro once and holds its last frame. An explicit Loop preview also plays once.\nOn: the intro continues into the repeating loop. Save movie keeps this class setting.");
		}

		ImGui::EndDisabled();
		Render_PlaybackButtons(false);

		if (m_State.completedHold)
		{
			ImGui::TextWrapped("Movie complete - holding last frame. Play All replays.");
		}

		Render_RateControl();
		ImGui::BeginDisabled(!m_OpenedAuthoring || m_State.authoringPublishPending);

		// 판단 2. ‘Save movie’에 선택 입력이 들어온 프레임에만 m_SaveRequested에 true 값을 저장한다.
		if (ImGui::Button("Save movie"))
		{
			m_SaveRequested = true;
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(m_RowDirty || m_State.authoringDirty || !m_Callbacks.publishAuthoring);

		if (ImGui::Button("Publish movie"))
		{
			m_PublishRequested = true;
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::Button("Reload saved movie"))
		{
			if (m_State.authoringDirty || m_RowDirty)
			{
				ImGui::OpenPopup("Discard movie draft?");
			}
			else
			{
				m_ReloadRequested = true;
			}
		}

		ImGui::EndDisabled();

		if (ImGui::BeginPopupModal("Discard movie draft?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::TextUnformatted("Reload replaces this unsaved movie draft with the saved sources.");

			if (ImGui::Button("Reload"))
			{
				m_ReloadRequested = true;
				ImGui::CloseCurrentPopup();
			}

			ImGui::SameLine();

			if (ImGui::Button("Keep editing"))
			{
				ImGui::CloseCurrentPopup();
			}

			ImGui::EndPopup();
		}

		if (!m_State.authoringStatus.empty())
		{
			ImGui::TextWrapped("%s", m_State.authoringStatus.c_str());
		}

		if (m_State.authoringDirty)
		{
			ImGui::TextUnformatted("Movie has unsaved changes.");
		}

		if (m_RowDirty)
		{
			ImGui::TextWrapped(
				Row_SourceChanged()
					? "Movie sources changed in another editor. This pending row is preserved; discard it and reopen the current source before applying or saving."
					: "Save includes this pending row. Apply or revert before selecting another movie row.");

			if (m_EditBox && ImGui::Button("Return to edited row"))
			{
				for (size_t i = 0; i < m_State.options.size(); ++i)
				{
					if (m_State.options[i].classId == m_EditBox->classId && m_Callbacks.selectCategory)
					{
						m_Callbacks.selectCategory(i);
					}
				}

				m_State = Read_State();
				m_ViewLoop = m_EditBox->loop;
				m_FollowPlayback = false;
				m_SelectedKind = m_EditBox->kind;
				m_SelectedBox = m_EditBox->boxId;

				if (const auto timeline =
						m_Callbacks.timeline ? m_Callbacks.timeline(m_EditBox->classId, m_EditBox->loop) : nullptr)
				{
					for (const auto& row : timeline->rows)
					{
						for (const auto& box : row.boxes)
						{
							if (row.kind == m_SelectedKind && box.id == m_SelectedBox)
							{
								m_SelectedRow = row.id;
							}
						}
					}
				}
			}

			ImGui::SameLine();

			if (ImGui::Button(Row_SourceChanged() ? "Discard pending row and reopen" : "Revert pending row"))
			{
				m_RowDirty = false;
				m_EditBox.reset();
				m_CameraEditor = {};
				m_EditStatus.clear();
			}
		}

		if (!m_EditStatus.empty())
		{
			ImGui::TextWrapped("%s", m_EditStatus.c_str());
		}

		if (!m_State.status.empty())
		{
			ImGui::TextWrapped("%s", m_State.status.c_str());
		}
	}

	// MOVIE_LANES의 한 행에서 원본 항목 종류를 타임라인 레인 이름·글자색·박스색과 연결한다.
	struct MOVIE_LANE
	{
		const char* sourceKind;
		const char* label;
		ImU32 labelColor, boxColor;
	};

	// 표시 category는 Boss/Sequence와 같은 순서를 사용한다.
	// 실제 movie 편집 callback의 식별은 원본 종류와 actor/slot 행이 담당한다.
	inline static constexpr array<MOVIE_LANE, 8> MOVIE_LANES = {
		{{"Animation",
		  "Animation",
		  Client::CompositionTimeline::AnimationLabelColor,
		  Client::CompositionTimeline::AnimationColor},
		 {"World Model",
		  "World",
		  Client::CompositionTimeline::WorldLabelColor,
		  Client::CompositionTimeline::WorldColor},
		 {"Material",
		  "Material",
		  Client::CompositionTimeline::SceneProfileLabelColor,
		  Client::CompositionTimeline::SceneProfileColor},
		 {"Effect",
		  "Effect",
		  Client::CompositionTimeline::PresentationLabelColor,
		  Client::CompositionTimeline::PresentationColor},
		 {"Sound",
		  "Sound",
		  Client::CompositionTimeline::PresentationLabelColor,
		  Client::CompositionTimeline::PresentationColor},
		 {"Camera",
		  "Camera",
		  Client::CompositionTimeline::PresentationLabelColor,
		  Client::CompositionTimeline::PresentationColor},
		 {"Light",
		  "Light",
		  Client::CompositionTimeline::PresentationLabelColor,
		  Client::CompositionTimeline::PresentationColor},
		 {"Time Control",
		  "Time Control",
		  Client::CompositionTimeline::LogicLabelColor,
		  Client::CompositionTimeline::LogicColor}}};

	using MOVIE_BOX_REF = pair<const Client::CLASS_MOVIE_TIMELINE_ROW*, const Client::CLASS_MOVIE_TIMELINE_BOX*>;

	// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Refresh_MovieLayout에서 activeBeginMs·activeEndMs 필드에 값을 기록한다.
	// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Refresh_MovieLayout에서 cursorMs·filter 값을 읽는다.
	struct MOVIE_LANE_LAYOUT
	{
		// 이 lane이 준비한 immutable snapshot을 소유한다. 접힌 동안 옛 캐시를 유지해도
		// row/box 차용 포인터는 유효하며, 다시 열 때 최신 snapshot/filter와 대조한다.
		shared_ptr<const Client::CLASS_MOVIE_TIMELINE> timeline;
		string filter;
		vector<MOVIE_BOX_REF> allBoxes, filteredBoxes;
		vector<vector<MOVIE_BOX_REF>> rows;
		size_t shown = 0u;
		double minimumBoxMs = 0., cursorMs = 0.;
		double activeBeginMs = 0., activeEndMs = 0.;
		bool activeOnly = false, layoutReady = false;
	};

	// 직업 선택 연출의 각 MOVIE_LANES 항목에 대응하는 타임라인 배치 결과를 m_MovieLayout에 보관한다.
	struct MOVIE_LAYOUT_CACHE
	{
		array<MOVIE_LANE_LAYOUT, MOVIE_LANES.size()> lanes;
	};

	// Render_Timeline가 호출한다. 접기 상태는 UI 세션에만 있고 playback/draft는 바꾸지 않는다.
	// 닫힌 lane은 원본 box, 검색 문자열, 구간 배치 모두 방문하지 않는다.
	// 호출 위치 · CClassSelectionWorkbenchSession::Render_Timeline
	void Refresh_MovieLayout(const double cursorMs)
	{
		const double minimumBoxMs = MinimumBoxWidth * 1000. / m_PixelsPerSecond;
		const bool hasFilter = m_RowFilter.IsActive();

		for (size_t laneIndex = 0u; laneIndex < MOVIE_LANES.size(); ++laneIndex)
		{
			if (m_MovieLaneCollapsed[laneIndex])
			{
				continue;
			}

			auto& cached = m_MovieLayout.lanes[laneIndex];
			const bool sourceChanged = cached.timeline != m_Timeline || cached.filter != m_RowFilter.InputBuf;

			// Active 목록은 시작/끝 경계를 넘을 때만 변한다. 같은 cursor는 물론 경계 사이
			// 재생 tick도 이미 배치한 행을 재사용하며, 되감기는 같은 반열린 구간으로 검사한다.
			const bool sameActiveSet = !m_ActiveOnly || cached.cursorMs == cursorMs ||
									   (cursorMs >= cached.activeBeginMs && cursorMs < cached.activeEndMs);

			if (!sourceChanged && cached.layoutReady && cached.minimumBoxMs == minimumBoxMs &&
				cached.activeOnly == m_ActiveOnly && sameActiveSet)
			{
				continue;
			}

			// Engine::CProfilerScope scope(Engine::CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Movie.LayoutBuild");
			if (sourceChanged)
			{
				MOVIE_LANE_LAYOUT candidate;
				candidate.timeline = m_Timeline;
				candidate.filter = m_RowFilter.InputBuf;
				size_t count = 0u;

				for (const auto& row : m_Timeline->rows)
				{
					if (row.kind == MOVIE_LANES[laneIndex].sourceKind)
					{
						count += row.boxes.size();
					}
				}

				candidate.allBoxes.reserve(count);
				candidate.filteredBoxes.reserve(count);
				string searchText;

				// 판단 1. candidate.allBoxes에 넣을 값은 m_Timeline->rows의 각 항목에서 가져온다.
				for (const auto& row : m_Timeline->rows)
				{
					if (row.kind == MOVIE_LANES[laneIndex].sourceKind)
					{
						// 판단 1-1. candidate.allBoxes에 넣을 값은 row.boxes의 각 항목에서 가져온다.
						for (const auto& box : row.boxes)
						{
							candidate.allBoxes.push_back({&row, &box});

							if (hasFilter)
							{
								// ImGuiTextFilter의 포함/제외 및 필드 경계 검색 의미는 유지한다.
								// 검색어 또는 snapshot이 바뀔 때만 scratch buffer를 재사용한다.
								searchText.clear();
								searchText.append(row.label).append(" ").append(box.label).append(" ").append(
									box.resource);

								if (!m_RowFilter.PassFilter(searchText.c_str()))
								{
									continue;
								}
							}

							candidate.filteredBoxes.push_back({&row, &box});
						}
					}
				}

				cached = std::move(candidate);
			}

			vector<MOVIE_BOX_REF> shown;
			vector<DISPLAY_INTERVAL> intervals;
			shown.reserve(cached.filteredBoxes.size());
			intervals.reserve(cached.filteredBoxes.size());
			cached.activeBeginMs = -(numeric_limits<double>::infinity)();
			cached.activeEndMs = (numeric_limits<double>::infinity)();

			for (const auto& ref : cached.filteredBoxes)
			{
				const auto& box = *ref.second;

				if (m_ActiveOnly)
				{
					const double end = (std::max)(box.movieEndMs, box.movieHoldEndMs);

					for (const double boundary : {box.movieStartMs, end})
					{
						if (boundary <= cursorMs)
						{
							cached.activeBeginMs = (std::max)(cached.activeBeginMs, boundary);
						}
						else
						{
							cached.activeEndMs = (std::min)(cached.activeEndMs, boundary);
						}
					}

					if (cursorMs < box.movieStartMs || cursorMs >= end)
					{
						continue;
					}
				}

				shown.push_back(ref);
				intervals.push_back(
					{box.id,
					 box.movieStartMs,
					 box.movieEndMs - box.movieStartMs,
					 (std::max)(0., box.movieHoldEndMs - box.movieEndMs),
					 {}});
			}

			const auto layout = AllocateDisplayRows(std::move(intervals), minimumBoxMs);
			cached.rows.clear();
			cached.rows.resize(layout.rowCount);
			cached.shown = shown.size();

			for (const auto& ref : shown)
			{
				cached.rows[layout.occurrenceRows.at(ref.second->id)].push_back(ref);
			}

			cached.minimumBoxMs = minimumBoxMs;
			cached.cursorMs = cursorMs;
			cached.activeOnly = m_ActiveOnly;
			cached.layoutReady = true;
		}
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_Transport
	// 열려 있는 편집 박스의 세대와 현재 저작 세대를 대조해 편집 도중 원본 행이 바뀌었는지 확인한다.
	bool Row_SourceChanged() const
	{
		return m_EditBox && m_EditBox->generation != m_State.authoringGeneration;
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::End_WorkbenchFrame
	void Refresh_RowSource()
	{
		// 판단 1. m_EditBox에 보관한 참조를 해제한다.
		if (m_Drag && m_Drag->before.generation != m_State.authoringGeneration)
		{
			m_Drag.reset();
		}

		if (!Row_SourceChanged())
		{
			return;
		}

		if (m_RowDirty)
		{
			m_EditStatus =
				"Movie sources changed after this pending row was opened. Your edits are preserved. Discard the pending row and reopen it to use the current source.";
			return;
		}

		m_EditBox.reset();
		m_CameraEditor = {};
		m_KeySelections.clear();
		m_ModelTransformRevert.reset();
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_Details
	// activeClassId, looping 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
	bool MatchesPlayback() const
	{
		return m_State.active && m_State.activeClassId == m_State.selectedClassId && m_State.looping == m_ViewLoop;
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::End_WorkbenchFrame
	// m_PendingWorldSelection가 비어 있는 경우 이 단계에서 반환한다. m_PendingWorldSelection에 보관한 항목을 비운다. state.selectedId 값을 m_InspectedWorldId에 대응시켜 기록한다.
	void Sync_WorldSelection()
	{
		// Engine::CProfilerScope scope(Engine::CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Movie.Selection");
		if (!m_Callbacks.inspection.selection)
		{
			return;
		}

		const auto state = m_Callbacks.inspection.selection(m_State.selectedClassId, m_ViewLoop);

		m_InspectedWorldId = state.selectedId;

		if (m_ObservedWorldClass != m_State.selectedClassId || m_ObservedWorldLoop != m_ViewLoop)
		{
			m_ObservedWorldClass = m_State.selectedClassId;
			m_ObservedWorldLoop = m_ViewLoop;
			m_ObservedWorldGeneration = 0u;
			m_ObservedWorldId.clear();
			m_PendingWorldSelection.clear();
		}

		// 판단 1. 직업이 같아도 사용자가 월드 선택을 바꾸면 세대가 달라진다. 이미 처리한 선택과 새 선택을 세대로 구별한다.
		if (state.selectionGeneration != m_ObservedWorldGeneration || state.selectedId != m_ObservedWorldId)
		{
			m_ObservedWorldGeneration = state.selectionGeneration;
			m_ObservedWorldId = state.selectedId;
			m_PendingWorldSelection = state.selectedId;
		}

		if (m_PendingWorldSelection.empty())
		{
			return;
		}

		if (m_SelectedKind == "World Model" && m_SelectedBox == m_PendingWorldSelection)
		{
			m_PendingWorldSelection.clear();
			return;
		}

		if (m_RowDirty || m_Drag)
		{
			m_EditStatus =
				"A picked model is waiting. Apply, save or revert the pending row before changing selection.";
			return;
		}

		if (!m_Timeline)
		{
			return;
		}

		(void)Select_WorldBox(m_PendingWorldSelection);
		m_PendingWorldSelection.clear();
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_Details
	// “Movie speed” 조작을 받으면 m_RequestedRate를 rate로 갱신해 선택 상태를 다음 프레임에 유지한다.
	void Render_RateControl()
	{
		float rate = static_cast<float>(m_RequestedRate.value_or(m_State.playbackRate));
		ImGui::BeginDisabled(!m_Callbacks.setPlaybackRate || !m_State.available);
		ImGui::SetNextItemWidth(170.f);

		// 판단 1. ‘Movie speed’의 값이 실제로 바뀐 경우에만 m_RequestedRate에 rate 값을 저장한다.
		if (ImGui::SliderFloat("Movie speed", &rate, .05f, 2.f, "%.2fx"))
		{
			m_RequestedRate = rate;
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("1x"))
		{
			m_RequestedRate = 1.;
		}

		ImGui::EndDisabled();
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_VisibilityControls
	bool Submit_Inspection(
		const Client::CLASS_MOVIE_INSPECTION_ACTION action, const string& itemId = {}, const bool enabled = true)
	{
		// 판단 1. 검사 명령 콜백이 있을 때 선택한 직업·대상 정보로 검사 요청을 구성해 전달한다.
		if (!m_Callbacks.inspection.command)
		{
			return false;
		}

		Client::CLASS_MOVIE_INSPECTION_COMMAND command;
		command.action = action;
		command.itemId = itemId;
		command.enabled = enabled;

		return m_Callbacks.inspection.command(m_State.selectedClassId, m_ViewLoop, command, m_EditStatus);
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::Render_Timeline
	void Render_VisibilityControls()
	{
		using ACTION = Client::CLASS_MOVIE_INSPECTION_ACTION;

		// 판단 1. ‘Movie visibility / models’에 선택 입력이 들어온 프레임에만 m_VisibilityWindow에 true 값을 저장한다.
		if (ImGui::Button("Movie visibility / models"))
		{
			m_VisibilityWindow = true;
		}

		ImGui::SameLine();

		if (ImGui::Button("Clear model Mute / Solo"))
		{
			(void)Submit_Inspection(ACTION::CLEAR_PREVIEW);
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(!m_OpenedAuthoring || m_State.authoringPublishPending);

		if (ImGui::Button("Save movie##visibility"))
		{
			m_SaveRequested = true;
		}

		ImGui::EndDisabled();
		// frame-local index는 아래 새 inspection의 문자열/항목만 차용한다.
		m_MovieWorldItemIndex.clear();
		m_MovieWorldItemIndexReady = false;

		const auto& readState =
			m_Callbacks.inspection.timelineState ? m_Callbacks.inspection.timelineState : m_Callbacks.inspection.state;

		m_Inspection =
			readState ? readState(m_State.selectedClassId, m_ViewLoop) : Client::CLASS_MOVIE_INSPECTION_STATE{};
		m_InspectedWorldId = m_Inspection.selectedId;
		bool background = m_Inspection.showBackground, effects = m_Inspection.showEffects;
		ImGui::BeginDisabled(!m_Callbacks.inspection.command);

		if (ImGui::Checkbox("Background (preview)", &background))
		{
			(void)Submit_Inspection(ACTION::BACKGROUND, {}, background);
		}

		ImGui::SameLine();

		if (ImGui::Checkbox("Effects (preview)", &effects))
		{
			(void)Submit_Inspection(ACTION::EFFECTS, {}, effects);
		}

		ImGui::EndDisabled();

		const auto selected =
			m_SelectedKind == "World Model"
				? std::ranges::find(m_Inspection.items, m_SelectedBox, &Client::CLASS_MOVIE_WORLD_ITEM::id)
				: m_Inspection.items.end();

		if (selected != m_Inspection.items.end())
		{
			const auto& item = *selected;
			ImGui::TextWrapped("Model: %s", item.label.c_str());

			if (ImGui::Button(item.muted ? "Unmute model" : "Mute model"))
			{
				(void)Submit_Inspection(ACTION::MUTE, item.id, !item.muted);
			}

			ImGui::SameLine();

			if (ImGui::Button(item.solo ? "Unsolo model" : "Solo model"))
			{
				(void)Submit_Inspection(ACTION::SOLO, item.id, !item.solo);
			}

			ImGui::SameLine();
			ImGui::BeginDisabled(m_RowDirty || m_State.authoringPublishPending);

			if (ImGui::Button(item.excluded ? "Restore to Movie" : "Delete from Movie"))
			{
				if (item.excluded)
				{
					(void)Submit_Inspection(ACTION::EXCLUDE, item.id, false);
				}
				else
				{
					m_DeleteWorldItem = item.id;
				}
			}

			ImGui::EndDisabled();
			ImGui::TextDisabled(
				"Mute / Solo are temporary. Delete removes this model from the Movie; Save movie persists it. Restore keeps the resource available.");
		}
		else if (m_SelectedKind == "Effect")
		{
			for (const auto& row : m_Timeline->rows)
			{
				if (row.kind == "Effect" && row.id == m_SelectedRow)
				{
					for (const auto& box : row.boxes)
					{
						if (box.id == m_SelectedBox)
						{
							ImGui::BeginDisabled(m_RowDirty || !m_Callbacks.pAuthoring);

							if (ImGui::Button("Edit Elements / Mute / Hide"))
							{
								m_OpenEffect = box.resource;
							}

							ImGui::EndDisabled();
							ImGui::SameLine();
							ImGui::TextWrapped("%s", box.resource.c_str());
						}
					}
				}
			}
		}
		else
		{
			ImGui::TextDisabled("Select a World Model for Mute / Solo / Delete, or an Effect to edit its Elements.");
		}

		if (m_State.authoringDirty)
		{
			ImGui::TextUnformatted("Movie has unsaved changes.");
		}

		if (!m_EditStatus.empty())
		{
			ImGui::TextWrapped("%s", m_EditStatus.c_str());
		}
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::End_WorkbenchFrame
	// “Movie visibility / models” 편집 컨트롤을 m_VisibilityWindow에 연결해 입력값이 바뀐 프레임에 반영한다.
	void Render_VisibilityWindow()
	{
		if (!m_VisibilityWindow)
		{
			return;
		}

		ImGui::SetNextWindowSize({820.f, 620.f}, ImGuiCond_FirstUseEver);

		if (ImGui::Begin("Movie visibility / models###WorldMovieVisibility", &m_VisibilityWindow))
		{
			m_WorldInspector.Render(m_Callbacks.inspection, m_State.selectedClassId, m_ViewLoop, m_RowDirty);
		}

		ImGui::End();
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::Render_ContentPane
	void Render_Timeline()
	{
		// Engine::CProfilerScope scope(Engine::CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Movie.Timeline");
		Render_PlaybackButtons(true);
		ImGui::Text("%s / %s", m_State.selectedLabel.c_str(), m_ViewLoop ? "Loop" : "Intro");
		ImGui::BeginDisabled(m_RowDirty);

		// 판단 1. ‘Intro’에 선택 입력이 들어온 프레임에만 m_ViewLoop에 false 값을 저장한다.
		if (ImGui::RadioButton("Intro", !m_ViewLoop))
		{
			m_ViewLoop = false;
			m_FollowPlayback = false;
			m_EditBox.reset();
			m_SelectedBox.clear();
			m_SelectedKind.clear();
			m_Drag.reset();
		}

		ImGui::SameLine();

		if (ImGui::RadioButton("Loop", m_ViewLoop))
		{
			m_ViewLoop = true;
			m_FollowPlayback = false;
			m_EditBox.reset();
			m_SelectedBox.clear();
			m_SelectedKind.clear();
			m_Drag.reset();
		}

		ImGui::SameLine();
		ImGui::Checkbox("Follow playback", &m_FollowPlayback);
		ImGui::EndDisabled();
		m_Timeline = m_Callbacks.timeline ? m_Callbacks.timeline(m_State.selectedClassId, m_ViewLoop) : nullptr;

		// 판단 2. m_Timeline의 멤버 movieDurationMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!m_Timeline)
		{
			ImGui::TextUnformatted("Movie timeline is not loaded.");
			return;
		}

		ImGui::Text(
			"Movie duration %.3f s / source duration %.3f s",
			m_Timeline->movieDurationMs * .001,
			m_Timeline->sourceDurationMs * .001);

		if (MatchesPlayback())
		{
			ImGui::Text(
				"Movie %.3f s -> source %.3f s | source rate %.3fx | movie speed %.2fx",
				m_State.clockMs * .001,
				m_State.sourceClockMs * .001,
				m_State.sourceRate,
				m_State.playbackRate);
		}

		const float duration = static_cast<float>(m_Timeline->movieDurationMs);

		Render_VisibilityControls();
		m_RowFilter.Draw("Filter boxes", 220.f);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(155.f);
		ImGui::BeginDisabled(m_Drag.has_value() || m_Scrubbing);

		if (ImGui::SliderFloat("Zoom", &m_PixelsPerSecond, 1.f, 500.f, "%.1f px/s"))
		{
			m_TimelineFitRequested = false;
		}

		ImGui::SameLine();

		if (ImGui::Button("Fit##MovieTimeline"))
		{
			m_TimelineFitRequested = true;
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::Checkbox("Active at cursor", &m_ActiveOnly);

		// 표시 접기는 pending edit와 재생 상태에 관여하지 않으므로 재생 중에도 허용한다.
		if (ImGui::Button("Expand all##MovieRows"))
		{
			m_MovieLaneCollapsed.fill(false);
		}

		ImGui::SameLine();

		if (ImGui::Button("Collapse all##MovieRows"))
		{
			m_MovieLaneCollapsed.fill(true);
		}

		ImGui::TextDisabled("Ctrl + mouse wheel: zoom at cursor | Drag the ruler to seek on release");

		if (ImGui::BeginChild(
				"MovieRows",
				ImVec2(0.f, 0.f),
				ImGuiChildFlags_Borders,
				ImGuiWindowFlags_HorizontalScrollbar))
		{
			constexpr float labelWidth = LabelWidth;
			const auto rowMetrics = GetCompactRowMetrics();
			auto* draw = ImGui::GetWindowDrawList();
			const auto origin = ImGui::GetCursorScreenPos();
			const float availableWidth = (std::max)(40.f,
													ImGui::GetWindowSize().x - ImGui::GetStyle().WindowPadding.x * 2.f -
														ImGui::GetStyle().ScrollbarSize - labelWidth - 24.f);

			if (m_TimelineFitRequested)
			{
				m_PixelsPerSecond = FitPixelsPerSecond(availableWidth, duration);
				m_TimelineFitRequested = false;
				ImGui::SetScrollX(0.f);
			}

			const auto& io = ImGui::GetIO();

			if (ImGui::IsWindowHovered() && io.KeyCtrl && io.MouseWheel != 0.f && !io.WantTextInput &&
				!ImGui::IsAnyItemActive() && !m_Drag && !m_Scrubbing)
			{
				const float oldScale = m_PixelsPerSecond;

				m_PixelsPerSecond = std::clamp(m_PixelsPerSecond * std::pow(1.2f, io.MouseWheel), 1.f, 500.f);
				ImGui::SetScrollX((std::max)(0.f,
											 ImGui::GetScrollX() + (io.MousePos.x - origin.x - labelWidth) *
																	   (m_PixelsPerSecond / oldScale - 1.f)));
			}

			// 저작된 시간 배율을 바꾸지 않고도 canvas가 창 너비를 채우도록 표시 폭을 계산한다.
			const float width = (std::max)(availableWidth, duration * .001f * m_PixelsPerSecond);
			const float timeX = origin.x + labelWidth;

			DrawRuler(
				draw,
				{timeX, origin.y},
				{timeX + width, origin.y + rowMetrics.rulerHeight},
				static_cast<uint32_t>(duration),
				m_PixelsPerSecond);
			ImGui::SetCursorScreenPos({timeX, origin.y});

			const bool canRulerSeek = !m_RowDirty && !m_State.authoringPublishPending && m_State.available &&
									  bool(m_Callbacks.seek) && !m_Drag;

			ImGui::BeginDisabled(!canRulerSeek);
			ImGui::InvisibleButton("MovieRulerSeek", {width, rowMetrics.rulerHeight});

			if (ImGui::IsItemActivated())
			{
				m_Scrubbing = true;
				m_ScrubLoop = m_ViewLoop;
				m_RequestedPause = true;
				m_Pending = COMMAND::PAUSE;
			}

			if (ImGui::IsItemActive())
			{
				m_EditMs =
					std::clamp((io.MousePos.x - timeX) * 1000.f / m_PixelsPerSecond, 0.f, (std::max)(0.f, duration));
			}

			if (ImGui::IsItemDeactivated())
			{
				if (m_Scrubbing && canRulerSeek)
				{
					Queue_Seek(m_ScrubLoop, m_EditMs);
				}

				m_Scrubbing = false;
			}

			ImGui::EndDisabled();
			float y = origin.y + rowMetrics.rulerHeight;
			const double cursorMs = m_Scrubbing ? m_EditMs : MatchesPlayback() ? m_State.clockMs : m_EditMs;

			Refresh_MovieLayout(cursorMs);

			const auto clipMin = draw->GetClipRectMin(), clipMax = draw->GetClipRectMax();

			for (size_t laneIndex = 0u; laneIndex < MOVIE_LANES.size(); ++laneIndex)
			{
				const auto& lane = MOVIE_LANES[laneIndex];
				ImGui::PushID(lane.sourceKind);
				ImGui::SetCursorScreenPos({origin.x, y});

				if (ImGui::InvisibleButton("laneFold", {labelWidth, rowMetrics.laneHeight}))
				{
					m_MovieLaneCollapsed[laneIndex] = !m_MovieLaneCollapsed[laneIndex];

					// 열기 클릭 프레임부터 최신 snapshot/filter를 쓰고 닫기는 box를 방문하지 않는다.
					if (!m_MovieLaneCollapsed[laneIndex])
					{
						Refresh_MovieLayout(cursorMs);
					}
				}

				const bool headerHovered = ImGui::IsItemHovered();
				const bool collapsed = m_MovieLaneCollapsed[laneIndex];
				const auto& cached = m_MovieLayout.lanes[laneIndex];
				const auto& refsByLane = cached.rows;
				const auto geometry = DrawCategoryLane(
					draw,
					{origin.x, y},
					labelWidth + width,
					labelWidth,
					collapsed ? 1u : refsByLane.size(),
					rowMetrics.laneHeight,
					lane.label,
					lane.labelColor,
					laneIndex % 2u != 0u,
					22.f);
				const ImVec2 arrow{origin.x + labelWidth - 12.f, y + rowMetrics.laneHeight * .5f};

				if (collapsed)
				{
					draw->AddTriangleFilled(
						{arrow.x - 2.f, arrow.y - 4.f},
						{arrow.x - 2.f, arrow.y + 4.f},
						{arrow.x + 3.f, arrow.y},
						lane.labelColor);
				}
				else
				{
					draw->AddTriangleFilled(
						{arrow.x - 4.f, arrow.y - 2.f},
						{arrow.x + 4.f, arrow.y - 2.f},
						{arrow.x, arrow.y + 3.f},
						lane.labelColor);
				}

				if (headerHovered)
				{
					if (collapsed)
					{
						ImGui::SetTooltip("%s / collapsed - click to expand", lane.label);
					}
					else
					{
						size_t active = 0u;

						for (const auto& ref : cached.allBoxes)
						{
							if (cursorMs >= ref.second->movieStartMs &&
								cursorMs < (std::max)(ref.second->movieEndMs, ref.second->movieHoldEndMs))
							{
								++active;
							}
						}

						ImGui::SetTooltip(
							"%s / %zu boxes / %zu active / %zu shown - click to collapse",
							lane.label,
							cached.allBoxes.size(),
							static_cast<size_t>(active),
							cached.shown);
					}
				}

				// 판단 3. 닫힌 lane 및 viewport 밖 subrow는 box 목록에 들어가기 전에 건너뛴다.
				// 전체 canvas 높이는 유지해 scrolling과 펼친 다음 lane의 좌표가 바뀌지 않는다.
				if (!collapsed && geometry.contentMax.y > clipMin.y && geometry.contentMin.y < clipMax.y)
				{
					const auto firstRow = static_cast<size_t>(
						(std::max)(0.f, std::floor((clipMin.y - geometry.contentMin.y) / geometry.rowHeight)));
					const auto lastRow =
						(std::min)(refsByLane.size(),
								   static_cast<size_t>((
									   std::max)(0.f,
												 std::ceil((clipMax.y - geometry.contentMin.y) / geometry.rowHeight))));

					for (size_t subrow = firstRow; subrow < lastRow; ++subrow)
					{
						const ImVec2 p{origin.x, geometry.SubrowOrigin(subrow).y};
						ImGui::PushID(static_cast<int>(subrow));
						ImGui::SetCursorScreenPos({geometry.contentMin.x, p.y});
						ImGui::InvisibleButton("lane", {width, geometry.rowHeight});

						const bool hovered = ImGui::IsItemHovered();

						for (const auto& [row, box] : refsByLane[subrow])
						{
							Render_TimelineBox(*row, *box, p, labelWidth, hovered, lane.boxColor, rowMetrics);
						}

						ImGui::PopID();
					}
				}

				ImGui::PopID();
				y = geometry.contentMax.y;
			}

			const double clockMs = m_Scrubbing ? m_EditMs : MatchesPlayback() ? m_State.clockMs : m_EditMs;
			const float cursorX = timeX + float(clockMs * .001 * m_PixelsPerSecond);
			draw->AddLine({cursorX, origin.y}, {cursorX, y}, IM_COL32(255, 210, 80, 255), 2.f);
			ImGui::SetCursorScreenPos(origin);
			ImGui::Dummy({labelWidth + width + 24.f, y - origin.y});
		}

		ImGui::EndChild();

		const auto& io = ImGui::GetIO();

		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput &&
			!ImGui::IsAnyItemActive() && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper &&
			!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
			!ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !ImGui::GetDragDropPayload() && !m_Drag && !m_RowDirty &&
			!m_State.authoringPublishPending && m_SelectedKind == "World Model" &&
			ImGui::IsKeyPressed(ImGuiKey_Delete, false))
		{
			m_Pending = COMMAND::DELETE_BOX;
		}

		Update_TimelineGesture();
	}

	// Resources와 타임라인의 선택을 같은 행으로 보낸다. 모델 파일이 같아도 박스 ID는 instance와 slot을 구별한다.
	void Render_MovieResources()
	{
		ImGui::Text("Character Select / %s", m_State.selectedLabel.c_str());

		// 판단 1. m_Timeline의 멤버 rows에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!m_Timeline)
		{
			return;
		}

		m_ResourceFilter.Draw("Filter resources", 220.f);

		for (const auto& lane : MOVIE_LANES)
		{
			size_t count = 0;

			for (const auto& row : m_Timeline->rows)
			{
				if (row.kind == lane.sourceKind)
				{
					count += row.boxes.size();
				}
			}

			const string heading = string(lane.label) + " (" + std::to_string(count) + ")###" + lane.sourceKind;
			const bool models = string_view(lane.sourceKind) == "World Model";

			if (!ImGui::CollapsingHeader(heading.c_str(), models ? ImGuiTreeNodeFlags_DefaultOpen : 0))
			{
				continue;
			}

			for (const auto& row : m_Timeline->rows)
			{
				if (row.kind != lane.sourceKind)
				{
					continue;
				}

				for (const auto& box : row.boxes)
				{
					if (m_ResourceFilter.IsActive() &&
						!m_ResourceFilter.PassFilter((box.label + " " + box.resource + " " + box.id).c_str()))
					{
						continue;
					}

					ImGui::PushID(lane.sourceKind);
					ImGui::PushID(box.id.c_str());

					const bool selected =
						row.kind == m_SelectedKind && row.id == m_SelectedRow && box.id == m_SelectedBox;

					if (ImGui::Selectable(
							models && box.id == "background" ? "Background map" : box.label.c_str(),
							selected) &&
						Select_Box(row, box))
					{
						m_ShowDetailsRequested = true;
					}

					// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("%s\n%s", box.id.c_str(), box.resource.c_str());
					}

					ImGui::PopID();
					ImGui::PopID();
				}
			}
		}
	}

	// Animation 또는 Material이 가리키는 모델과 장면 피킹 모두 같은 슬롯의 TRS 박스를 연다.
	bool Select_WorldBox(const string& boxId)
	{
		// 판단 1. m_Timeline의 멤버 rows에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!m_Timeline || m_RowDirty || m_Drag)
		{
			return false;
		}

		for (const auto& row : m_Timeline->rows)
		{
			if (row.kind == "World Model" && row.id == boxId)
			{
				for (const auto& box : row.boxes)
				{
					if (box.id == boxId)
					{
						return Select_Box(row, box);
					}
				}
			}
		}

		return false;
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_TimelineBox
	// false 값을 m_FollowPlayback에 기록한다. row.kind가 "World Model"인 분기에서는 command.action에 Client::CLASS_MOVIE_INSPECTION_ACTION::SELECT를 기록한다.
	bool Select_Box(const Client::CLASS_MOVIE_TIMELINE_ROW& row, const Client::CLASS_MOVIE_TIMELINE_BOX& box)
	{
		// 판단 1. 현재 행에 미반영 편집이 있으면 다른 박스를 선택하는 과정에서 덮어쓸 수 있다. 선택 전환 전에 행 상태를 확인한다.
		if (m_RowDirty)
		{
			m_EditStatus = "Apply, save or revert pending edits before selecting another box.";
			return false;
		}

		m_ModelTransformClass.clear();
		m_ModelRotationKey = -1;
		m_ModelTransformRevert.reset();
		m_SelectedKind = row.kind;
		m_SelectedRow = row.id;
		m_SelectedBox = box.id;

		if (row.kind == "World Model" && box.id != "background" && m_Callbacks.inspection.command &&
			m_InspectedWorldId != box.id)
		{
			Client::CLASS_MOVIE_INSPECTION_COMMAND command;
			command.action = Client::CLASS_MOVIE_INSPECTION_ACTION::SELECT;
			command.itemId = box.id;

			if (m_Callbacks.inspection.command(m_State.selectedClassId, m_ViewLoop, command, m_EditStatus))
			{
				m_InspectedWorldId = box.id;
			}
		}

		m_CameraKey = 0;
		m_EditBox.reset();
		m_CameraEditor = {};
		m_FollowPlayback = false;
		m_CameraHistorySelection.reset();
		m_ModelPositionDelta = {};

		return true;
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::Render_Timeline
	// p의 x·y 값을 입력으로 사용한다.
	void Render_TimelineBox(
		const Client::CLASS_MOVIE_TIMELINE_ROW& row,
		const Client::CLASS_MOVIE_TIMELINE_BOX& box,
		const ImVec2 p,
		float labelWidth,
		bool hovered,
		const ImU32 boxColor,
		const Client::CompositionTimeline::ROW_METRICS& rowMetrics)
	{
		auto* draw = ImGui::GetWindowDrawList();
		double start = box.movieStartMs, end = box.movieEndMs;

		if (m_Drag && m_Drag->before.boxId == box.id && m_Drag->before.kind == row.kind)
		{
			start = m_Drag->startMovie;
			end = m_Drag->endMovie;
		}

		const float x = p.x + labelWidth + float(start * .001 * m_PixelsPerSecond);
		const float endX = (std::max)(x + MinimumBoxWidth, p.x + labelWidth + float(end * .001 * m_PixelsPerSecond));
		const ImVec2 min{x, p.y}, max{endX, p.y + rowMetrics.boxHeight};
		const auto clipMin = draw->GetClipRectMin(), clipMax = draw->GetClipRectMax();
		const float holdEndX = p.x + labelWidth + float(box.movieHoldEndMs * .001 * m_PixelsPerSecond);
		const bool bodyVisible = max.x > clipMin.x && min.x < clipMax.x && max.y > clipMin.y && min.y < clipMax.y;
		const bool holdVisible = box.movieHoldEndMs > end && holdEndX > clipMin.x && endX < clipMax.x &&
								 max.y > clipMin.y && min.y < clipMax.y;

		if (!bodyVisible && !holdVisible)
		{
			return;
		}

		if (holdVisible)
		{
			draw->AddRectFilled(
				{endX, p.y + rowMetrics.boxHeight * .3f},
				{holdEndX, p.y + rowMetrics.boxHeight * .7f},
				IM_COL32(72, 116, 79, 70));
		}

		// 판단 1. hold tail만 보일 때도 원래 tail은 남기되 box label/inspection 검색/hit test는 만들지 않는다.
		if (!bodyVisible)
		{
			return;
		}

		const bool selected = (m_SelectedKind == row.kind && m_SelectedBox == box.id) ||
							  (row.kind == "World Model" && m_InspectedWorldId == box.id);
		const bool editable = row.kind == "Camera" || row.kind == "Effect" || row.kind == "Sound" ||
							  (row.kind == "Animation" && !box.loopAnimation && box.nativeDurationMs > 0.);

		// 대부분의 box는 snapshot의 label을 그대로 빌린다. 보이는 Animation 또는
		// 상태 접미사가 필요한 World box에서만 문자열을 구성한다.
		const char* label = box.label.c_str();
		string decoratedLabel;

		if (row.kind == "Animation")
		{
			decoratedLabel.reserve(row.label.size() + box.label.size() + 3u);
			decoratedLabel.append(row.label).append(" | ").append(box.label);
			label = decoratedLabel.c_str();
		}

		ImU32 color = boxColor;

		if (row.kind == "World Model")
		{
			// 판단 2. 보이는 World box가 있는 프레임에만 index를 만든다. inspection은 프레임 내
			// 불변이며 다음 Render_VisibilityControls가 교체하기 전에 index부터 비운다.
			if (!m_MovieWorldItemIndexReady)
			{
				m_MovieWorldItemIndex.reserve(m_Inspection.items.size());

				for (const auto& item : m_Inspection.items)
				{
					m_MovieWorldItemIndex.emplace(item.id, &item);
				}

				m_MovieWorldItemIndexReady = true;
			}

			const auto item = m_MovieWorldItemIndex.find(box.id);
			const char* suffix = nullptr;

			// 판단 3. item가 m_MovieWorldItemIndex의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (item != m_MovieWorldItemIndex.end())
			{
				if (item->second->excluded)
				{
					suffix = " [excluded]";
					color = IM_COL32(73, 62, 62, 220);
				}
				else if (item->second->muted)
				{
					suffix = " [muted]";
					color = IM_COL32(67, 70, 77, 220);
				}
				else if (item->second->solo)
				{
					suffix = " [solo]";
					color = IM_COL32(72, 126, 94, 255);
				}
			}

			if (suffix)
			{
				decoratedLabel = box.label;
				decoratedLabel.append(suffix);
				label = decoratedLabel.c_str();
			}
		}

		DrawBox(draw, min, max, color, selected, label, editable, editable);

		if (hovered && ImGui::IsMouseHoveringRect(min, max))
		{
			ImGui::SetTooltip(
				"%s\n%s\n%s\nMovie %.3f - %.3f s | Source %.3f - %.3f s\n%s",
				row.label.c_str(),
				box.label.c_str(),
				box.resource.c_str(),
				start * .001,
				end * .001,
				box.sourceStartMs * .001,
				box.sourceEndMs * .001,
				editable
					? (row.kind == "Camera"
						   ? "Drag to reorder cuts; drag an edge to move the shared cut boundary. Double-click to edit camera."
						   : "Drag to move; drag an edge to trim. Double-click to open the resource.")
					: "This track spans its phase. Select it to edit its keys.");

			if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_RowDirty)
			{
				Select_Box(row, box);

				if (editable && m_Callbacks.editableBox && m_Callbacks.editTiming && !m_State.authoringPublishPending)
				{
					Client::CLASS_MOVIE_AUTHORING_BOX before;

					if (m_Callbacks
							.editableBox(m_State.selectedClassId, m_ViewLoop, row.kind, box.id, before, m_EditStatus))
					{
						const auto hit = HitBoxGesture(ImGui::GetIO().MousePos.x, x, endX, 6.f, true, true);

						m_Drag = DRAG{
							std::move(before),
							static_cast<Client::CLASS_MOVIE_TIMING_EDIT>(hit),
							ImGui::GetIO().MousePos.x,
							start,
							end,
							start,
							end};
					}
				}
			}

			if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && selected)
			{
				m_Drag.reset();

				if (row.kind == "Camera")
				{
					m_CameraWindow = true;
				}

				if (row.kind == "Effect")
				{
					m_OpenEffect = box.resource;
				}
			}
		}
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::Render_Timeline
	void Update_TimelineGesture()
	{
		if (!m_Drag || !m_Timeline)
		{
			return;
		}

		const double delta = (ImGui::GetIO().MousePos.x - m_Drag->mouseX) * 1000. / m_PixelsPerSecond;
		auto& drag = *m_Drag;
		drag.startMovie = drag.originalStart;
		drag.endMovie = drag.originalEnd;

		const double minimumSpan = (std::min)(.1, drag.originalEnd - drag.originalStart);

		if (drag.gesture == Client::CLASS_MOVIE_TIMING_EDIT::MOVE)
		{
			// 카메라 body 이동은 이동하는 cut의 길이와 독립적으로 삽입 지점을 고른다.
			// 그래야 긴 첫 cut도 마지막 cut 위치까지 옮길 수 있다.
			const bool reorder = drag.before.kind == "Camera";
			const double limit = reorder ? m_Timeline->movieDurationMs - .1
										 : m_Timeline->movieDurationMs - (drag.originalEnd - drag.originalStart);

			drag.startMovie = std::clamp(drag.originalStart + delta, 0., (std::max)(0., limit));
			drag.endMovie =
				(std::min)(m_Timeline->movieDurationMs, drag.startMovie + drag.originalEnd - drag.originalStart);
		}
		else if (drag.gesture == Client::CLASS_MOVIE_TIMING_EDIT::TRIM_START)
		{
			drag.startMovie = std::clamp(drag.originalStart + delta, 0., drag.originalEnd - minimumSpan);
		}
		else
		{
			drag.endMovie =
				std::clamp(drag.originalEnd + delta, drag.originalStart + minimumSpan, m_Timeline->movieDurationMs);
		}

		if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
		{
			if (std::abs(delta) >= 3. * 1000. / m_PixelsPerSecond && m_Callbacks.mapTime)
			{
				const double start = m_Callbacks.mapTime(drag.before.classId, drag.before.loop, drag.startMovie, true);
				double end = m_Callbacks.mapTime(drag.before.classId, drag.before.loop, drag.endMovie, true);

				// 판단 1. 시각 track은 원본 길이를, Sound track은 WAV 길이를 유지한다.
				if (drag.gesture == Client::CLASS_MOVIE_TIMING_EDIT::MOVE && drag.before.kind != "Camera" &&
					drag.before.kind != "Sound")
				{
					end = start + m_Callbacks.mapTime(drag.before.classId, drag.before.loop, drag.originalEnd, true) -
						  m_Callbacks.mapTime(drag.before.classId, drag.before.loop, drag.originalStart, true);
				}

				Sync_HistorySelection();

				if (m_Callbacks.editTiming(drag.before, start, end, drag.gesture, m_EditStatus))
				{
					m_EditBox.reset();
					m_RowDirty = false;
				}
			}

			m_Drag.reset();
		}
		else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			m_Drag.reset();
		}
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::Render_SelectedBoxDetail
	// 화면의 “Seek to box start” 항목의 입력 분기에서 Queue_Seek를 호출해 편집 명령을 적용한다.
	void Render_Details()
	{
		// Engine::CProfilerScope scope(Engine::CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Movie.Details");
		const Client::CLASS_MOVIE_TIMELINE_BOX* box = nullptr;

		if (m_Timeline)
		{
			for (const auto& row : m_Timeline->rows)
			{
				if (row.id == m_SelectedRow && row.kind == m_SelectedKind)
				{
					for (const auto& value : row.boxes)
					{
						if (value.id == m_SelectedBox)
						{
							box = &value;
						}
					}
				}
			}
		}

		// 판단 1. box의 멤버 label에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!box)
		{
			ImGui::TextWrapped("Select a timeline box to inspect its source and movie timing.");
			return;
		}

		ImGui::SeparatorText(m_SelectedKind.c_str());
		ImGui::TextWrapped("%s", box->label.c_str());

		if (m_SelectedKind == "World Model")
		{
			if (box->id == "background")
			{
				ImGui::TextWrapped("Map area: %s", box->resource.empty() ? "Class default" : box->resource.c_str());

				const bool ready = m_Callbacks.inspection.pAuthoring &&
								   (m_Callbacks.inspection.state || !box->resource.empty()) && m_State.active &&
								   m_State.activeClassId == m_State.selectedClassId && !m_State.authoringPublishPending;

				ImGui::BeginDisabled(!ready);

				// 판단 2. ‘Open background in Map Tool’에 선택 입력이 들어온 프레임에만 m_Callbacks.inspection.Open_Background을
				// 호출한다.
				if (ImGui::Button("Open background in Map Tool"))
				{
					// Area를 생략한 직업은 Level이 준비한 기본 배경을 쓴다. 전체 Inspector 조회는 클릭 때 한 번만 한다.
					const string area =
						box->resource.empty()
							? m_Callbacks.inspection.state(m_State.selectedClassId, m_ViewLoop).backgroundAreaId
							: box->resource;

					(void)m_Callbacks.inspection.Open_Background(m_State.selectedClassId, area, m_EditStatus);
				}

				ImGui::EndDisabled();

				if (!ready)
				{
					ImGui::TextDisabled("Play this Movie to edit its loaded background.");
				}

				if (!m_EditStatus.empty())
				{
					ImGui::TextWrapped("%s", m_EditStatus.c_str());
				}

				return;
			}

			ImGui::TextWrapped("Model track: %s", box->id.c_str());
			Render_Authoring(*box);

			if (ImGui::CollapsingHeader("Source / Movie timing"))
			{
				ImGui::TextWrapped("Resource: %s", box->resource.c_str());
				ImGui::Text("Movie: %.3f - %.3f s", box->movieStartMs * .001, box->movieEndMs * .001);
				ImGui::Text("Source: %.3f - %.3f s", box->sourceStartMs * .001, box->sourceEndMs * .001);
				ImGui::BeginDisabled(
					!m_State.active || m_State.activeClassId != m_State.selectedClassId || !m_Callbacks.seek);

				if (ImGui::Button("Seek to box start"))
				{
					Queue_Seek(m_ViewLoop, box->movieStartMs);
				}

				ImGui::EndDisabled();
			}

			return;
		}

		ImGui::TextWrapped("Resource: %s", box->resource.c_str());
		ImGui::Text("Movie: %.3f - %.3f s", box->movieStartMs * .001, box->movieEndMs * .001);
		ImGui::Text("Source: %.3f - %.3f s", box->sourceStartMs * .001, box->sourceEndMs * .001);

		const bool canSeek = m_State.active && m_State.activeClassId == m_State.selectedClassId && m_Callbacks.seek;
		ImGui::BeginDisabled(!canSeek);

		if (ImGui::Button("Seek to box start"))
		{
			Queue_Seek(m_ViewLoop, box->movieStartMs);
		}

		ImGui::EndDisabled();

		if (!box->modelTransformBoxId.empty())
		{
			ImGui::BeginDisabled(m_RowDirty || m_Drag.has_value() || m_State.authoringPublishPending);

			const bool open = ImGui::Button("Edit actor transform");
			ImGui::EndDisabled();

			if (open)
			{
				if (Select_WorldBox(box->modelTransformBoxId))
				{
					return;
				}

				m_EditStatus = "The actor transform track could not be found in this Movie phase.";
			}
		}

		if (m_SelectedKind == "Animation")
		{
			ImGui::Text("Clip offset %.3f s / clip rate %.3fx", box->sourceOffsetMs * .001, box->playbackRate);
		}

		if (m_SelectedKind == "Sound")
		{
			ImGui::Text("Audio source in: %.3f s", box->sourceOffsetMs * .001);
		}

		if (m_SelectedKind == "Time Control")
		{
			Render_RateControl();
			ImGui::Text("Source dilation: %.4fx", m_State.sourceRate);
			ImGui::Text("Effective speed: %.4fx", m_State.sourceRate * m_State.playbackRate);
			ImGui::TextWrapped("Movie speed controls preview playback. The source time curve is saved per phase.");
		}

		Render_Authoring(*box);

		if (!box->camera)
		{
			ImGui::Text("Keys: %zu", box->keyMovieTimes.size());
			return;
		}

		const auto& row = *box->camera;

		if (row.cue.Keyframes.empty())
		{
			return;
		}

		ImGui::SeparatorText("Applied camera key");

		const int count = static_cast<int>(row.cue.Keyframes.size());

		m_CameraKey = (std::clamp)(m_CameraKey, 0, count - 1);

		const auto& key = row.cue.Keyframes[m_CameraKey];
		const double movieMs = box->keyMovieTimes[m_CameraKey];
		ImGui::Text("Key %d / %d | %s", m_CameraKey + 1, count, key.cutBefore ? "Cut" : "Continuous");
		ImGui::Text(
			"Movie %.3f s / source %.3f s / box-local %.3f s",
			movieMs * .001,
			(row.startMs + key.iTimeMs) * .001,
			key.iTimeMs * .001);
		ImGui::Text("Eye (m): %.4f, %.4f, %.4f", key.vEye.x, key.vEye.y, key.vEye.z);
		ImGui::Text("Look at (m): %.4f, %.4f, %.4f", key.vLookAt.x, key.vLookAt.y, key.vLookAt.z);
		ImGui::Text("Saved %s FOV: %.4f deg", row.horizontalFov ? "horizontal" : "vertical", key.fFovYDegrees);
		ImGui::BeginDisabled(!canSeek);

		if (ImGui::Button("Seek to camera key"))
		{
			Queue_Seek(m_ViewLoop, movieMs);
		}

		ImGui::EndDisabled();

		const bool freeCamera = m_Callbacks.inspection.selection &&
								m_Callbacks.inspection.selection(m_State.selectedClassId, m_ViewLoop).freeCamera;

		ImGui::SeparatorText(
			freeCamera ? "Authored Movie camera sample (free view detached)" : "Applied camera sample");

		const auto& sample = m_State.cameraSample;

		if (!MatchesPlayback() || !sample.valid || sample.rowId != row.id)
		{
			ImGui::TextWrapped("This camera box is not currently applied. Seek to the box to compare.");
			return;
		}

		ImGui::Text("Movie %.3f s / sampled source %.3f s", sample.movieMs * .001, sample.sourceMs * .001);
		ImGui::Text("Eye (m): %.4f, %.4f, %.4f", sample.pose.vEye.x, sample.pose.vEye.y, sample.pose.vEye.z);
		ImGui::Text(
			"Look at (m): %.4f, %.4f, %.4f",
			sample.pose.vLookAt.x,
			sample.pose.vLookAt.y,
			sample.pose.vLookAt.z);
		ImGui::Text("Up: %.4f, %.4f, %.4f", sample.up.x, sample.up.y, sample.up.z);
		ImGui::Text(
			freeCamera ? "Authored vertical FOV: %.4f deg | aspect %.4f"
					   : "Applied vertical FOV: %.4f deg | aspect %.4f",
			sample.pose.fFovYDegrees,
			sample.aspect);
		ImGui::TextWrapped(
			freeCamera
				? "These are the authored Movie camera values at this time. The detached view uses the actual Camera XYZ shown in Movie world models."
				: "Applied values come from the movie's camera submission after interpolation and FOV conversion.");
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::Render_Details
	void Render_Authoring(const Client::CLASS_MOVIE_TIMELINE_BOX& box)
	{
		if (!m_Callbacks.editableBox || !m_OpenedAuthoring)
		{
			return;
		}

		const bool matches = m_EditBox && m_EditBox->classId == m_State.selectedClassId &&
							 m_EditBox->loop == m_ViewLoop && m_EditBox->kind == m_SelectedKind &&
							 m_EditBox->boxId == box.id;

		if (!matches && !m_RowDirty)
		{
			Client::CLASS_MOVIE_AUTHORING_BOX edit;

			if (m_Callbacks
					.editableBox(m_State.selectedClassId, m_ViewLoop, m_SelectedKind, box.id, edit, m_EditStatus))
			{
				m_EditValue = edit.value;
				m_EditBox = std::move(edit);
				m_EditTimeControlEnabled = m_Timeline->timeControlEnabled;

				// 판단 1. 같은 모델의 Apply/Save 후에도 기준 key를 유지한다. 다른 모델/phase의 초기화는 Transform UI가 맡는다.
				if (m_SelectedKind != "World Model")
				{
					m_KeySelections.clear();
				}
			}
			else
			{
				m_EditBox.reset();
			}
		}

		// 판단 2. m_EditBox의 멤버 value에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!m_EditBox)
		{
			if (!m_EditStatus.empty())
			{
				ImGui::TextWrapped("%s", m_EditStatus.c_str());
			}

			return;
		}

		if (!matches && m_RowDirty)
		{
			return;
		}

		if (m_SelectedKind == "World Model")
		{
			ImGui::BeginDisabled(m_State.authoringPublishPending);
			Render_ModelTransform();
			ImGui::BeginDisabled(!m_RowDirty && !m_ModelTransformRevert);

			if (ImGui::Button("Revert"))
			{
				if (m_ModelTransformRevert && m_ModelTransformRevert->generation == m_State.authoringGeneration)
				{
					m_EditValue = m_ModelTransformRevert->value;
					m_RowDirty = true;
					m_ApplyRequested = true;
					m_ModelTransformReverting = true;
				}
				else
				{
					m_EditValue = m_EditBox->value;
					m_RowDirty = false;
					m_ModelTransformRevert.reset();
					m_ApplyRequested = false;
				}
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!m_Callbacks.saveAuthoring);

			// 판단 3. ‘Save movie’에 선택 입력이 들어온 프레임에만 m_SaveRequested에 true 값을 저장한다.
			if (ImGui::Button("Save movie##ModelTransform"))
			{
				m_SaveRequested = true;
			}

			// 판단 4. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip(
					"Apply pending edits, then save all current Movie changes through the existing source transaction.");
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::TextDisabled("%s", m_RowDirty || m_State.authoringDirty ? "Unsaved" : "Saved");

			if (!m_EditStatus.empty())
			{
				ImGui::TextWrapped("%s", m_EditStatus.c_str());
			}

			Render_ModelTransformTools();

			if (ImGui::CollapsingHeader("All model track fields"))
			{
				if (EditMovieValue("Row values", m_EditValue, m_KeySelections, "movie-row"))
				{
					m_RowDirty = true;
					m_FollowPlayback = false;
				}

				ImGui::BeginDisabled(!m_RowDirty);

				if (ImGui::Button("Apply fields"))
				{
					m_ApplyRequested = true;
				}

				ImGui::EndDisabled();
			}

			ImGui::EndDisabled();
			return;
		}

		ImGui::SeparatorText("Movie row editor");

		if (m_SelectedKind == "Time Control" && ImGui::Checkbox("Use source time curve", &m_EditTimeControlEnabled))
		{
			m_RowDirty = true;
			m_FollowPlayback = false;
		}

		ImGui::TextWrapped(
			m_SelectedKind == "Camera"
				? "Position and FOV edits preserve playback. Advanced box timing changes stop playback after full validation. Save movie keeps the changes."
				: "Times are source milliseconds; the timeline maps them through the movie clock. Apply validates the whole movie and stops playback.");

		if (m_SelectedKind == "Effect" && m_Callbacks.pAuthoring)
		{
			if (ImGui::Button("Open Effect Editor"))
			{
				m_OpenEffect = box.resource;
			}

			ImGui::TextWrapped(
				"The V1 editor keeps this movie's actors and animation. Play All previews its elements in the same movie.");
		}

		ImGui::BeginDisabled(!m_RowDirty);

		if (ImGui::Button(m_SelectedKind == "Camera" ? "Apply camera live" : "Apply row"))
		{
			m_ApplyRequested = true;
		}

		ImGui::SameLine();

		if (ImGui::Button("Revert row"))
		{
			m_EditValue = m_EditBox->value;
			m_EditTimeControlEnabled = m_Timeline->timeControlEnabled;
			m_RowDirty = false;
		}

		ImGui::EndDisabled();

		if (m_SelectedKind == "Camera")
		{
			if (ImGui::Button("Open Sequence Camera Tool"))
			{
				m_CameraWindow = true;
			}

			ImGui::TextWrapped(
				"Edit the ordered camera cuts and keys in Sequence Camera Tool. Save movie includes pending key edits.");
		}

		if (m_SelectedKind == "Sound")
		{
			const auto* field = m_EditValue.Find("sourceStartMs");
			double sourceIn = field ? field->Get_Number() : 0.;

			if (ImGui::InputDouble("Audio source in (ms)", &sourceIn, 1., 100., "%.0f") && std::isfinite(sourceIn))
			{
				auto fields = m_EditValue.Get_Object();
				fields["sourceStartMs"] = Client::DATA_JSON_VALUE::Number(std::round(sourceIn));
				m_EditValue =
					Client::DATA_JSON_VALUE::Object(std::move(fields), m_EditValue.Get_ObjectInsertionOrder());
				m_RowDirty = true;
				m_FollowPlayback = false;
			}

			ImGui::TextWrapped(
				"Source in skips the beginning of the audio without moving the box. The left edge trims audio; dragging the body only moves it.");
		}

		const bool showRaw = m_SelectedKind == "Camera" ? ImGui::CollapsingHeader("All camera row fields") : true;

		if (showRaw)
		{
			if (EditMovieValue("Row values", m_EditValue, m_KeySelections, "movie-row"))
			{
				m_RowDirty = true;
				m_FollowPlayback = false;
			}
		}
	}

	// 대표 호출 위치 · CClassSelectionWorkbenchSession::Render_ModelTransform
	// 편집 중인 JSON의 키 목록에서 현재 시각과 가장 가까운 모델 키를 찾는다.
	int Nearest_ModelKey() const
	{
		const auto* source = m_EditValue.Find("keys");

		// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 source의 JSON 형식을 먼저 확인한다.
		if (!source || !source->Is_Array() || !m_Callbacks.mapTime)
		{
			return 0;
		}

		const auto& keys = source->Get_Array();
		const double clock = m_Scrubbing ? m_EditMs : MatchesPlayback() ? m_State.clockMs : m_EditMs;
		double distance = (numeric_limits<double>::max)();
		int nearest = 0;

		for (size_t i = 0u; i < keys.size(); ++i)
		{
			if (const auto* time = keys[i].Find("timeMs"); time && time->Is_Number())
			{
				const double movieMs =
					m_Callbacks.mapTime(m_State.selectedClassId, m_ViewLoop, time->Get_Number(), false);
				const double candidate = std::abs(movieMs - clock);

				if (std::isfinite(candidate) && candidate < distance)
				{
					distance = candidate;
					nearest = static_cast<int>(i);
				}
			}
		}

		return nearest;
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::Render_Authoring
	void Render_ModelTransform()
	{
		const auto* source = m_EditValue.Find("keys");

		// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 source의 JSON 형식을 먼저 확인한다.
		if (!source || !source->Is_Array() || source->Get_Array().empty())
		{
			return;
		}

		const auto& keys = source->Get_Array();
		int& selected = m_KeySelections["movie-row/keys"];
		const bool newModel = m_ModelTransformClass != m_State.selectedClassId ||
							  m_ModelTransformBox != m_SelectedBox || m_ModelTransformLoop != m_ViewLoop;

		if (newModel)
		{
			m_ModelTransformClass = m_State.selectedClassId;
			m_ModelTransformBox = m_SelectedBox;
			m_ModelTransformLoop = m_ViewLoop;
			m_ModelRotationKey = -1;
			m_ModelTransformRevert.reset();
			selected = Nearest_ModelKey();
		}

		selected = std::clamp(selected, 0, static_cast<int>(keys.size()) - 1);

		const auto& key = keys[static_cast<size_t>(selected)];
		MOVIE_MODEL_TRANSFORM_EDIT edit;
		array<double, 4> rotation{};

		if (!ReadMovieModelTransform(key, edit, rotation))
		{
			ImGui::TextWrapped("This model key is invalid. Inspect All model track fields or revert the pending row.");
			return;
		}

		// 판단 2. 실제 저장 quaternion이 달라질 때만 다시 표시각을 만든다. 입력 중 ±180/±90을 넘어도 축이 뒤집히지 않는다.
		if (m_ModelRotationKey != selected || m_ModelRotationQuaternion != rotation)
		{
			m_ModelRotationKey = selected;
			m_ModelRotationQuaternion = rotation;
			m_ModelRotationDegrees = MovieModelRotationDegrees(rotation);
		}

		edit.rotationDegrees = m_ModelRotationDegrees;
		ImGui::SeparatorText("Transform");

		if (ImGui::RadioButton(m_ViewLoop ? "Entire Loop" : "Entire Intro", m_ModelTransformEntirePhase))
		{
			m_ModelTransformEntirePhase = true;
		}

		ImGui::SameLine();

		// 판단 3. ‘Selected key’에 선택 입력이 들어온 프레임에만 m_ModelTransformEntirePhase에 false 값을 저장한다.
		if (ImGui::RadioButton("Selected key", !m_ModelTransformEntirePhase))
		{
			m_ModelTransformEntirePhase = false;
		}

		const auto* keyTime = key.Find("timeMs");
		ImGui::TextDisabled(
			"Reference key %d / %zu | source %.3f s",
			selected + 1,
			keys.size(),
			keyTime && keyTime->Is_Number() ? keyTime->Get_Number() * .001 : 0.);
		edit.entirePhase = m_ModelTransformEntirePhase;
		ImGui::PushItemWidth(-ImGui::GetFontSize() * 11.f);
		edit.positionChanged = ImGui::DragScalarN(
			"Position (m)",
			ImGuiDataType_Double,
			edit.position.data(),
			3,
			.05f,
			nullptr,
			nullptr,
			"%.5f");
		edit.rotationChanged = ImGui::DragScalarN(
			"Rotation (deg XYZ)",
			ImGuiDataType_Double,
			edit.rotationDegrees.data(),
			3,
			.25f,
			nullptr,
			nullptr,
			"%.3f");
		edit.scaleChanged =
			ImGui::DragScalarN("Scale XYZ", ImGuiDataType_Double, edit.scale.data(), 3, .01f, nullptr, nullptr, "%.5f");
		ImGui::PopItemWidth();

		if (edit.positionChanged || edit.rotationChanged || edit.scaleChanged)
		{
			Client::DATA_JSON_VALUE candidate;

			if (EditMovieModelTransform(m_EditValue, static_cast<size_t>(selected), edit, candidate, m_EditStatus))
			{
				// 판단 4. 첫 live 변경값을 보관해 Revert가 화면과 저장 draft를 함께 되돌리게 한다.
				if (!m_ModelTransformRevert && m_EditBox)
				{
					m_ModelTransformRevert = *m_EditBox;
				}

				m_EditValue = std::move(candidate);
				m_RowDirty = true;
				m_FollowPlayback = false;
				m_ApplyRequested = true;

				if (edit.rotationChanged)
				{
					m_ModelRotationDegrees = edit.rotationDegrees;
					m_ModelRotationQuaternion = MovieModelRotationQuaternion(edit.rotationDegrees);
				}
			}
		}
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::Render_Authoring
	void Render_ModelTransformTools()
	{
		if (!ImGui::CollapsingHeader("Key selection / Phase tools"))
		{
			return;
		}

		// 위의 Transform 입력이 row를 교체했을 수 있으므로 key 배열을 이 위치에서 다시 차용한다.
		const auto* source = m_EditValue.Find("keys");

		// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 source의 JSON 형식을 먼저 확인한다.
		if (!source || !source->Is_Array() || source->Get_Array().empty())
		{
			return;
		}

		const int keyCount = static_cast<int>(source->Get_Array().size());
		int& selected = m_KeySelections["movie-row/keys"];
		int displayedKey = std::clamp(selected, 0, keyCount - 1) + 1;

		if (ImGui::InputInt("Reference key (1-based)", &displayedKey))
		{
			selected = std::clamp(displayedKey - 1, 0, keyCount - 1);
		}

		ImGui::BeginDisabled(!m_Callbacks.mapTime);

		// 판단 2. ‘Nearest key to cursor’에 선택 입력이 들어온 프레임에만 selected에 Nearest_ModelKey() 값을 저장한다.
		if (ImGui::Button("Nearest key to cursor"))
		{
			selected = Nearest_ModelKey();
		}

		ImGui::EndDisabled();
		ImGui::TextWrapped(
			"Transform uses sequence-local values before the instance and anchor. Entire phase adds the position difference, applies one rotation difference to every direction, and multiplies each scale axis by the reference-key ratio. Rotation and Scale leave the position path unchanged. Key times, visibility and animation variation stay intact.");
		ImGui::TextWrapped(
			"Selected key changes only one existing key and can blend toward the next. Scrubbing does not change the reference key. Ctrl+click a Transform value to type.");
		ImGui::InputScalarN(
			"Translate this phase (m)",
			ImGuiDataType_Double,
			m_ModelPositionDelta.data(),
			3,
			nullptr,
			nullptr,
			"%.6f");

		if (ImGui::Button("Stage translation for all keys"))
		{
			Client::DATA_JSON_VALUE candidate;

			if (EditMovieModelPosition(
					m_EditValue,
					static_cast<size_t>(selected),
					m_ModelPositionDelta,
					true,
					candidate,
					m_EditStatus))
			{
				m_EditValue = std::move(candidate);
				m_RowDirty = true;
				m_FollowPlayback = false;
				m_ModelPositionDelta = {};
			}
		}

		ImGui::TextWrapped(
			"Transform values update immediately and preserve playback. Save movie keeps the changes. Advanced timing and visibility edits use Apply fields.");
	}

	// 호출 위치 · CClassSelectionWorkbenchSession::End_WorkbenchFrame
	// “Save” 조작을 받으면 m_SaveRequested를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
	void Render_CameraWindow()
	{
		if (!m_CameraWindow)
		{
			return;
		}

		ImGui::SetNextWindowSize({1000.f, 650.f}, ImGuiCond_FirstUseEver);

		if (!ImGui::Begin("Sequence Camera Tool###WorldMovieCamera", &m_CameraWindow))
		{
			ImGui::End();
			return;
		}

		ImGui::Text("%s / %s", m_State.selectedLabel.c_str(), m_ViewLoop ? "Loop" : "Intro");
		ImGui::BeginDisabled(!m_OpenedAuthoring || m_State.authoringPublishPending);

		// 판단 1. ‘Save’에 선택 입력이 들어온 프레임에만 m_SaveRequested에 true 값을 저장한다.
		if (ImGui::Button("Save"))
		{
			m_SaveRequested = true;
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(m_RowDirty || m_State.authoringDirty || !m_Callbacks.publishAuthoring);

		if (ImGui::Button("Publish"))
		{
			m_PublishRequested = true;
		}

		ImGui::EndDisabled();
		ImGui::EndDisabled();
		ImGui::SameLine();
		Render_HistoryButtons();
		ImGui::SameLine();
		ImGui::Checkbox("Live preview", &m_LiveCamera);
		ImGui::TextWrapped(
			"Camera keys are saved for Client playback. Publish applies saved World changes; server action timing is unchanged.");

		if (!m_EditStatus.empty())
		{
			ImGui::TextWrapped("%s", m_EditStatus.c_str());
		}

		if (m_RowDirty && Row_SourceChanged() && ImGui::Button("Discard pending row and reopen"))
		{
			m_RowDirty = false;
			m_EditBox.reset();
			m_CameraEditor = {};
			m_EditStatus.clear();
		}

		if (!m_State.authoringStatus.empty())
		{
			ImGui::TextWrapped("%s", m_State.authoringStatus.c_str());
		}

		m_Timeline = m_Callbacks.timeline ? m_Callbacks.timeline(m_State.selectedClassId, m_ViewLoop) : nullptr;
		ImGui::BeginChild("CameraCuts", {260.f, 0.f}, ImGuiChildFlags_Borders);

		if (m_Timeline)
		{
			for (const auto& row : m_Timeline->rows)
			{
				if (row.kind == "Camera")
				{
					for (size_t i = 0; i < row.boxes.size(); ++i)
					{
						const auto& box = row.boxes[i];
						ImGui::PushID(box.id.c_str());

						const string label = std::to_string(i + 1u) + ". " + box.label;

						if (ImGui::Selectable(label.c_str(), m_SelectedKind == "Camera" && m_SelectedBox == box.id))
						{
							Select_Box(row, box);
						}

						ImGui::TextDisabled("%.3f - %.3f s", box.movieStartMs * .001, box.movieEndMs * .001);
						ImGui::PopID();
					}
				}
			}
		}

		ImGui::EndChild();
		ImGui::SameLine();
		ImGui::BeginChild("CameraKeys", {0.f, 0.f}, ImGuiChildFlags_Borders);

		if (m_SelectedKind != "Camera")
		{
			ImGui::TextUnformatted("Select a camera cut on the left.");
		}
		else
		{
			if (!m_EditBox && m_Callbacks.editableBox)
			{
				Client::CLASS_MOVIE_AUTHORING_BOX box;

				if (m_Callbacks
						.editableBox(m_State.selectedClassId, m_ViewLoop, "Camera", m_SelectedBox, box, m_EditStatus))
				{
					m_EditValue = box.value;
					m_EditBox = std::move(box);
				}
			}

			if (m_EditBox && m_EditBox->kind == "Camera")
			{
				using Json = Client::DATA_JSON_VALUE;
				vector<Client::EFFECT_CAMERA_ROW> rows;
				string error;

				if (Client::CEffectRecoveryCamera::Parse(
						Json::Object({{"cameras", Json::Array({m_EditValue})}}),
						true,
						rows,
						error))
				{
					auto& row = rows.front();
					double sourceCursor = MatchesPlayback() ? m_State.sourceClockMs
										  : m_Callbacks.mapTime
											  ? m_Callbacks.mapTime(m_State.selectedClassId, m_ViewLoop, m_EditMs, true)
											  : 0.;
					const auto local =
						static_cast<uint32_t>(std::clamp(sourceCursor - row.startMs, 0., double(row.cue.iDurationMs)));
					const auto beforeSelection = Capture_HistorySelection();
					const auto result = Client::CSequenceCameraEditor::Render(
						row,
						m_CameraEditor,
						local,
						m_Callbacks.captureFreeCamera ? this : nullptr);

					if (result.changed)
					{
						if (!m_CameraHistorySelection)
						{
							m_CameraHistorySelection = beforeSelection;
						}

						m_EditValue = Client::CEffectRecoveryCamera::Write_Row(row, &m_EditValue);
						m_RowDirty = true;
						m_FollowPlayback = false;

						if (m_LiveCamera)
						{
							m_ApplyRequested = true;
						}
					}

					for (size_t i = 0; i < row.cue.Keyframes.size(); ++i)
					{
						if (row.cue.Keyframes[i].strSceneId == m_CameraEditor.selectedKeyId)
						{
							m_CameraKey = static_cast<int>(i);
						}
					}

					if (result.seekLocalMs && m_Callbacks.mapTime)
					{
						const double movieMs = m_Callbacks.mapTime(
							m_State.selectedClassId,
							m_ViewLoop,
							row.startMs + *result.seekLocalMs,
							false);

						if (m_RowDirty)
						{
							m_ApplyRequested = true;
						}

						Queue_Seek(m_ViewLoop, movieMs);
					}

					ImGui::BeginDisabled(!m_RowDirty);

					if (ImGui::Button("Apply camera"))
					{
						m_ApplyRequested = true;
					}

					ImGui::SameLine();

					if (ImGui::Button("Revert pending key edits"))
					{
						m_EditValue = m_EditBox->value;
						m_RowDirty = false;
					}

					ImGui::EndDisabled();
				}
				else
				{
					ImGui::TextWrapped("%s", error.c_str());
					ImGui::BeginDisabled(!m_RowDirty);

					if (ImGui::Button("Revert invalid camera row"))
					{
						m_EditValue = m_EditBox->value;
						m_RowDirty = false;
					}

					ImGui::EndDisabled();
				}
			}
		}

		ImGui::EndChild();
		ImGui::End();
	}

	// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Update_TimelineGesture에서 endMovie·startMovie 필드에 값을 기록한다.
	// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Update_TimelineGesture에서 before·originalEnd 값을 읽는다.
	struct DRAG
	{
		Client::CLASS_MOVIE_AUTHORING_BOX before;
		Client::CLASS_MOVIE_TIMING_EDIT gesture;
		float mouseX;
		double originalStart, originalEnd, startMovie, endMovie;
	};

	optional<DRAG> m_Drag;
	Client::SEQUENCE_CAMERA_EDITOR_STATE m_CameraEditor;
	bool m_CameraWindow = false, m_ActiveOnly = false, m_PublishRequested = false;
	CALLBACKS m_Callbacks;
	STATE m_State;
	COMMAND m_Pending = COMMAND::NONE;
	int m_HistoryRequest = 0;
	uint64_t m_OwnerToken = 0;
	bool m_OwnsPlayback = false;
	bool m_RequestedPause = false;
	bool m_Scrubbing = false;
	bool m_ScrubLoop = false;
	bool m_SeekLoop = false;
	float m_EditMs = 0.f;
	double m_SeekMs = 0.;
	bool m_ViewLoop = false, m_FollowPlayback = true;
	float m_PixelsPerSecond = 45.f;
	bool m_TimelineFitRequested = true;
	int m_CameraKey = 0;
	bool m_LiveCamera = true;
	ImGuiTextFilter m_RowFilter, m_ResourceFilter;
	bool m_ShowDetailsRequested = false;
	MOVIE_LAYOUT_CACHE m_MovieLayout;
	// 종류 순서는 MOVIE_LANES의 고정 UI 계약이다. false는 기존처럼 펼친 상태이며 저장하지 않는다.
	array<bool, MOVIE_LANES.size()> m_MovieLaneCollapsed{};
	unordered_map<string_view, const Client::CLASS_MOVIE_WORLD_ITEM*> m_MovieWorldItemIndex;
	bool m_MovieWorldItemIndexReady = false;
	optional<double> m_RequestedRate;

	// CClassSelectionWorkbenchSession::Render_Transport에서 참조하는 자료형이다.
	struct REPEAT_MOVIE_REQUEST
	{
		string classId;
		bool repeat;
	};

	optional<REPEAT_MOVIE_REQUEST> m_RequestedRepeatMovie;
	shared_ptr<const Client::CLASS_MOVIE_TIMELINE> m_Timeline;
	string m_SelectedKind, m_SelectedRow, m_SelectedBox;
	Client::CClassMovieInspector m_WorldInspector;
	Client::CLASS_MOVIE_INSPECTION_STATE m_Inspection;
	bool m_VisibilityWindow = false;
	string m_InspectedWorldId;
	string m_ObservedWorldClass, m_ObservedWorldId, m_PendingWorldSelection;
	uint64_t m_ObservedWorldGeneration = 0u;
	bool m_ObservedWorldLoop = false;
	array<double, 3> m_ModelPositionDelta{};
	// UI 전용 reference key/Euler 표시 상태. Apply/Save가 row snapshot을 교체해도 같은 모델의 기준 선택을 유지한다.
	string m_ModelTransformClass, m_ModelTransformBox;
	bool m_ModelTransformLoop = false, m_ModelTransformEntirePhase = true;
	int m_ModelRotationKey = -1;
	array<double, 3> m_ModelRotationDegrees{};
	array<double, 4> m_ModelRotationQuaternion{};
	Client::ISequencerDocument m_UnsupportedCompositionEdits;
	bool m_OpenedAuthoring = false, m_RowDirty = false;
	bool m_ApplyRequested = false, m_SaveRequested = false, m_ReloadRequested = false;
	optional<Client::CLASS_MOVIE_AUTHORING_BOX> m_EditBox;
	// 현재 모델의 live 편집 시작값. 저장 성공·선택 변경·외부 갱신에서는 폐기한다.
	optional<Client::CLASS_MOVIE_AUTHORING_BOX> m_ModelTransformRevert;
	bool m_ModelTransformReverting = false;
	optional<Client::CLASS_MOVIE_HISTORY_SELECTION> m_CameraHistorySelection;
	Client::DATA_JSON_VALUE m_EditValue;
	bool m_EditTimeControlEnabled = true;
	map<string, int> m_KeySelections;
	string m_EditStatus, m_OpenEffect, m_DeleteWorldItem;

public:
	// 캐릭터 선택 연출 워크벤치가 외부 동작을 호출할 콜백 묶음을 세션에 인계받는다.
	// 생성 위치 · CreateClassSelectionWorkbenchSession(ClassSelectionWorkbenchSession.cpp)에서 이 형식의 소유 객체를 생성한다.
	explicit CClassSelectionWorkbenchSession(CALLBACKS callbacks = {}) : m_Callbacks(std::move(callbacks))
	{
	}
};

NS_END

using namespace ClassSelectionWorkbenchSessionPrivate;

NS_BEGIN(Client)

unique_ptr<ICompositionWorkbenchSession> CreateClassSelectionWorkbenchSession(
	CLASS_SELECTION_PREVIEW_CALLBACKS callbacks)
{
	return std::make_unique<CClassSelectionWorkbenchSession>(std::move(callbacks));
}

NS_END
