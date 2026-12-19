// 시퀀서 시간축을 그리며 행 선택·시간 편집·삭제·복제와 도구 간 값 전달을 기존 편집 경로에 적용한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "EffectAuthoringSequencer.h"
#include "Timeline_Playback.h"
#include "CompositionTimeline.h"
#include "EffectEditingSession.h"
#include "Effect_Object.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "RuntimeAssetRoot.h"
#include <cstdio>
#include <memory_resource>

NS_BEGIN(Client)

bool CEffectAuthoringSequencer::Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status)
{
	bool success = false;

	switch (action)
	{
	case COMPOSITION_WORKBENCH_ACTION::PLAY_PREVIEW:
		if (m_ClockMs >= DurationMs())
		{
			m_ClockMs = Is_ElementPreview() ? m_Transient->previewStartMs : 0u;
		}
		success = Play();
		break;
	case COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW:
		if (m_Active || m_Transient)
		{
			Stop();
		}
		m_ClockMs = 0;
		m_Status = "Preview stopped.";
		success = true;
		break;
	// 판단 1. 독립 창·Character 조합·Effect 셸에서 같은 시계와 선택을 사용한다. 삭제는 기존 행의 Undo와 소유자 검증을 거친다.
	case COMPOSITION_WORKBENCH_ACTION::DELETE_SELECTION:
		if (m_ModelRoot && (m_AssetName != CAnimationTargetService::Resolve_AssetName() ||
							m_InventoryGeneration != CAnimationTargetService::Resolve_TargetGeneration()))
		{
			m_Status = "Restore this composition's model before deleting an occurrence.";
			break;
		}
		m_Status = "Select an editable occurrence to delete.";
		success = Remove_SelectedRow();
		break;
	}

	status = m_Status;

	return success;
}

// 호출 위치 · CEffectAuthoringSequencer::Render_Sequencer
// 미리보기와 적용 대기 중인 편집은 저장된 행을 덮어쓸 수 없다.
bool CEffectAuthoringSequencer::Execute_CompositionEdit(const COMPOSITION_EDIT_COMMAND command, string& status)
{
	if (m_bEffectPreviewSelected && command != COMPOSITION_EDIT_COMMAND::PASTE)
	{
		status = m_Status = "Preview boxes are read-only. Select an appended occurrence to copy or duplicate.";
		return false;
	}

	if (Has_PendingBoxEdit())
	{
		status = m_Status = "Apply or reset the pending Box Detail edit first.";
		return false;
	}

	if (m_ModelRoot && (m_AssetName != CAnimationTargetService::Resolve_AssetName() ||
						m_InventoryGeneration != CAnimationTargetService::Resolve_TargetGeneration()))
	{
		status = m_Status = "Restore this composition's model before editing occurrences.";
		return false;
	}

	// 판단 1. 복사본이 유효할 때만 클립보드를 바꾸고, 붙여넣기는 현재 문서의 검증 절차를 거친다.
	bool result = false;

	switch (command)
	{
	case COMPOSITION_EDIT_COMMAND::COPY:
		if (auto candidate = Capture_CompositionSelection(status))
		{
			result = CCompositionClipboard::Get().Write(move(candidate));
		}
		break;
	case COMPOSITION_EDIT_COMMAND::PASTE:
		if (const auto& transfer = CCompositionClipboard::Get().Read())
		{
			result = Insert_CompositionTransfer(transfer, status);
		}
		else
		{
			status = "Copy a resource or timeline selection first.";
		}
		break;
	case COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION:
		result = Duplicate_CompositionSelection(status);
		break;
	default:
		status = "This selection does not support the requested edit.";
		break;
	}

	m_Status = status;

	return result;
}

// 입력 status와 false를 Append_CharacterAnimation에 전달한다. item.resourceKind가 "V1_EFFECT"인 분기에서는 row.key.eOwnerKind에 EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT를 기록한다.
bool CEffectAuthoringSequencer::Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status)
{
	TIMELINE_EDIT edit(*this);

	if (Has_PendingBoxEdit())
	{
		status = m_Status = "Apply or reset the pending Box Detail edit first.";
		return false;
	}

	if (m_KoukuEffectPreview || m_ValtanEffectPreview || Is_ElementPreview())
	{
		status = m_Status = "Finish the independent resource preview before pasting into the saved composition.";
		return false;
	}

	if (m_ModelRoot && (m_AssetName != CAnimationTargetService::Resolve_AssetName() ||
						m_InventoryGeneration != CAnimationTargetService::Resolve_TargetGeneration()))
	{
		status = m_Status = "Restore this composition's model before inserting resources.";
		return false;
	}

	if (const auto animation = std::dynamic_pointer_cast<const COMPOSITION_ANIMATION_TRANSFER>(transfer))
	{
		return Append_CharacterAnimation(animation->resource, false, status);
	}

	const auto native = std::dynamic_pointer_cast<const ROW_TRANSFER>(transfer);

	if (native)
	{
		const auto start = ClockMs();

		switch (native->kind)
		{
		case TRACK_KIND::ANIMATION:
		{
			if (native->asset != m_AssetName || m_UseKouku || !m_Panel || !m_Panel->Is_PreviewActive())
			{
				status = m_Status = "Animation occurrences require the exact source Character model.";
				return false;
			}

			auto row = native->animation;
			row.id = CEffectEditingSession::New_Id("animation.occurrence.");
			row.startMs = start;

			auto candidate = m_CustomAnimation ? m_AnimationRows
											   : (Selected_Sequence() ? Selected_Sequence()->clips : vector<CLIP>{});

			candidate.push_back(row);

			if (!Validate_AnimationRows(candidate))
			{
				status = m_Status;
				return false;
			}

			auto previous = m_AnimationRows;
			const bool wasCustom = m_CustomAnimation, wasDirty = m_Dirty;

			m_AnimationRows = std::move(candidate);
			m_CustomAnimation = true;

			if (!Refresh_AnimationTiming())
			{
				const auto error = m_Status;

				m_AnimationRows = std::move(previous);
				m_CustomAnimation = wasCustom;
				Refresh_AnimationTiming();
				m_Dirty = wasDirty;
				status = m_Status = error;
				return false;
			}

			Select_TimelineRow(native->kind, row.id);
			break;
		}
		case TRACK_KIND::EFFECT:
		case TRACK_KIND::SCREEN_POST:
		{
			if (native->effect.anchorSlotId != "root" && native->asset != m_AssetName)
			{
				status = m_Status = "Bone-bound Effects require the exact source Character model.";
				return false;
			}

			auto row = Authoring_EffectRow(native->effect);
			row.id = CEffectEditingSession::New_Id("effect.occurrence.");
			row.startMs = start;
			return Insert_EffectRows({std::move(row)}, status);
		}
		case TRACK_KIND::SOUND:
		{
			auto row = native->sound;
			row.id = CEffectEditingSession::New_Id("sound.occurrence.");
			row.startMs = start;
			row.handle = 0u;
			row.sampledAge = -1;

			auto candidate = m_Sounds;
			candidate.push_back(row);

			if (!Validate_SoundRows(candidate))
			{
				status = m_Status;
				return false;
			}

			m_Sounds = std::move(candidate);
			Select_TimelineRow(native->kind, row.id);
			break;
		}
		case TRACK_KIND::COLLIDER:
		{
			if (native->collider.anchorSlotId != "root" && native->asset != m_AssetName)
			{
				status = m_Status = "Bone-bound Colliders require the exact source Character model.";
				return false;
			}

			auto row = native->collider;
			row.id = CEffectEditingSession::New_Id("collider.occurrence.");
			row.startMs = start;

			auto candidate = m_Colliders;
			candidate.push_back(row);

			if (!Validate_ColliderRows(candidate) || !Validate_Anchor(row.anchorSlotId, m_ModelRoot, m_UseKouku))
			{
				status = m_Status;
				return false;
			}

			m_Colliders = std::move(candidate);
			Select_TimelineRow(native->kind, row.id);
			break;
		}
		case TRACK_KIND::CAMERA:
		{
			auto row = native->camera;
			row.id = CEffectEditingSession::New_Id("camera.row.");
			row.cue.strCueId = row.id;
			row.startMs = start;

			auto candidate = m_CameraRows;
			candidate.push_back(row);

			if (!Validate_CameraRows(candidate))
			{
				status = m_Status;
				return false;
			}

			m_CameraRows = std::move(candidate);
			Select_TimelineRow(native->kind, row.id);
			break;
		}
		}

		m_BoxDetailDraft.reset();
		m_Dirty = true;
		Preserve_ClockDuringAuthoring();
		status = m_Status = "Pasted occurrence at the cursor with a new stable ID.";
		return true;
	}

	if (const auto effects = std::dynamic_pointer_cast<const COMPOSITION_EFFECT_TRANSFER>(transfer))
	{
		// 판단 1. effects->items에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
		if (effects->items.empty())
		{
			status = m_Status = "This source selection contains owner-specific lanes or Effect policies.";
			return false;
		}

		vector<EFFECT_ROW> rows;

		for (const auto& item : effects->items)
		{
			if (!item.followOwner)
			{
				status = m_Status =
					"Cross-owner Effect paste cannot distinguish absolute World placement from an owner snapshot; use a following root Effect.";
				return false;
			}

			if (!item.bone.empty() || item.fitToDuration || item.loopToDuration ||
				item.followOwner != item.inheritOwnerRotation)
			{
				status = m_Status = "Character does not support this transferred bone, rotation, fit or loop policy.";
				return false;
			}

			EFFECT_ROW row;

			if (item.resourceKind == "V1_EFFECT")
			{
				row.key.eOwnerKind = EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT;
			}
			else if (item.resourceKind == "LEAF")
			{
				row.key.eOwnerKind = EFFECT_RESOURCE_OWNER_KIND::V2_LEAF;
			}
			else if (item.resourceKind == "GROUP")
			{
				row.key.eOwnerKind = EFFECT_RESOURCE_OWNER_KIND::V2_GROUP;
			}
			else
			{
				status = m_Status = "Character accepts complete V1 Effects and V2 leaf/group resources.";
				return false;
			}

			if (!item.durationMs && item.resourceKind != "V1_EFFECT")
			{
				status = m_Status = "A V2 Effect transfer needs an explicit duration.";
				return false;
			}

			if (item.startMs > MAX_SEQUENCE_MS || ClockMs() > MAX_SEQUENCE_MS - item.startMs)
			{
				status = m_Status = "Transferred Effect starts beyond the composition range.";
				return false;
			}

			row.key.strStableId = item.resourceId;
			row.id = CEffectEditingSession::New_Id("effect.occurrence.");
			row.startMs = ClockMs() + item.startMs;
			row.durationMs = item.durationMs ? item.durationMs : 1u;
			row.productNaturalDuration = item.durationMs == 0u;
			row.offset = {item.position[0], item.position[1], item.position[2]};
			row.rotation = {item.rotationDegrees[0], item.rotationDegrees[1], item.rotationDegrees[2]};
			row.scale = {item.scale[0], item.scale[1], item.scale[2]};
			row.worldAnchor = !item.followOwner;
			rows.push_back(std::move(row));
		}

		return Insert_EffectRows(std::move(rows), status);
	}

	status = m_Status = "This resource belongs to another composition owner and cannot be inserted here.";

	return false;
}

// CEffectAuthoringSequencer::Render_Sequencer의 lanes에서 kind, id를 함께 보관한다.
struct CEffectAuthoringSequencer::TIMELINE_BOX final
{
	// 리소스 카탈로그 표시 이름이 있으면 그 문자열을 빌려주고, 없으면 박스에 저장한 레이블을 사용한다.
	const char* Label() const noexcept
	{
		return resourceLabel ? resourceLabel->c_str() : label.c_str();
	}
	TRACK_KIND kind;
	string id, label;
	uint32_t start, duration;
	bool muted, editable;
	// catalog는 이 타임라인 소비가 끝난 뒤에만 갱신된다. 재생 중 해제될 수 있는
	// transient와 나머지 label/ID는 기존처럼 TIMELINE_BOX가 소유해 Seek/Stop 순서를 보존한다.
	const string* resourceLabel = nullptr;
	bool effectPreview = false;
};

void CEffectAuthoringSequencer::Add_TimelineBox(
	array<vector<TIMELINE_BOX>, 13>& lanes,
	bool embedded,
	TRACK_KIND kind,
	const string& id,
	const string& label,
	uint32_t start,
	uint32_t duration,
	bool muted,
	bool editable,
	const string* resourceLabel,
	bool effectPreview)
{
	// 통합 편집기에서는 애니메이션과 각 효과 트랙이 공용 레인 번호를 따른다.
	constexpr array<size_t, 6> workbenchLanes{{1u, 6u, 9u, 7u, 8u, 12u}};
	const size_t track = static_cast<size_t>(kind);
	lanes[embedded ? workbenchLanes[track] : track].push_back(
		{kind, id, resourceLabel ? string{} : label, start, duration, muted, editable, resourceLabel, effectPreview});
}

// TIMELINE_RESOURCE_KEY::operator==가 other로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct TIMELINE_RESOURCE_KEY final
{
	// owner, id 값이 각 상대 멤버와 모두 같을 때 같은 항목으로 취급한다.
	bool operator==(const TIMELINE_RESOURCE_KEY& other) const noexcept
	{
		return owner == other.owner && id == other.id;
	}
	// 같은 ID라도 문서 종류가 다르면 다른 라벨을 가리킨다.
	static size_t Hash(const TIMELINE_RESOURCE_KEY& key) noexcept
	{
		const auto idHash = std::hash<string_view>{}(key.id);

		return idHash ^ (static_cast<size_t>(key.owner) + 0x9e3779b9u + (idHash << 6u) + (idHash >> 2u));
	}
	EFFECT_RESOURCE_OWNER_KIND owner;
	string_view id;
};

// 직접 호출 · CCharacterActionWorkbench::Render_WorkbenchPane(CharacterActionWorkbench.cpp)
void CEffectAuthoringSequencer::Render_Sequencer(
	const char* title, const bool integratedEffectWorkspace, const bool embedded)
{
	// 판단 1. Engine::CProfilerScope Profile(CGameInstance::Get().Get_Profiler(), "EffectSequencer.Render");
	// 카메라 키·월드 위치를 여러 프레임 동안 끌어도 최초 값과 버튼을 놓은 뒤의 값만 남긴다.
	if (m_TimelineHistory.Is_Pending() && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsAnyItemActive())
	{
		Finish_TimelineEdit();
	}

	if (!embedded)
	{
		ImGui::SetNextWindowSize({1180.f, 420.f}, ImGuiCond_FirstUseEver);
	}

	const bool expanded =
		embedded || ImGui::Begin(title, nullptr, integratedEffectWorkspace ? 0 : ImGuiWindowFlags_MenuBar);

	if (!embedded && !integratedEffectWorkspace && ImGui::BeginMenuBar())
	{
		if (ImGui::BeginMenu("Window"))
		{
			ImGui::MenuItem("Composition Resources", nullptr, &m_ResourcesOpen);
			ImGui::MenuItem("Box Detail", nullptr, &m_BoxDetailOpen);
			ImGui::EndMenu();
		}

		ImGui::EndMenuBar();
	}

	if (expanded)
	{
		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
		{
			m_Interaction = true;
		}

		const auto restartMs = Is_ElementPreview() ? m_Transient->previewStartMs : 0u;

		// 판단 2. ‘Play’에 선택 입력이 들어온 프레임에만 Execute_WorkbenchAction을 호출한다.
		if (ImGui::Button("Play"))
		{
			Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION::PLAY_PREVIEW, m_Status);
		}

		ImGui::SameLine();

		if (ImGui::Button(m_Paused ? "Resume" : "Pause"))
		{
			Pause(!m_Paused);
		}

		ImGui::SameLine();

		if (ImGui::Button("Restart"))
		{
			m_ClockMs = restartMs;
			Play();
		}

		ImGui::SameLine();

		if (ImGui::Button("Stop"))
		{
			Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW, m_Status);
		}

		ImGui::SameLine();
		ImGui::Checkbox("Loop", Uses_TransientLoop() ? &m_Transient->previewLoop : &m_Loop);
		ImGui::SameLine();

		if (ImGui::Button("Refresh Effects"))
		{
			Refresh_Effects();
		}

		if (!integratedEffectWorkspace)
		{
			ImGui::SameLine();

			if (ImGui::Button("Resources"))
			{
				m_ResourcesOpen = true;
			}

			ImGui::SameLine();

			if (ImGui::Button("Details"))
			{
				m_BoxDetailOpen = true;
			}
		}

		ImGui::SetNextItemWidth(255.f);
		ImGui::InputText("Sequence ID", m_SequenceId, sizeof(m_SequenceId));
		ImGui::SameLine();

		if (ImGui::Button(embedded && m_WorkbenchSave ? "Save" : embedded ? "Save Effect Sequence" : "Save"))
		{
			if (embedded && m_WorkbenchSave)
			{
				m_WorkbenchSave();
			}
			else
			{
				Save_Sequence();
			}
		}

		ImGui::SameLine();

		if (ImGui::Button(embedded ? "Load Effect Sequence" : "Load"))
		{
			Load_Sequence();
		}

		ImGui::SameLine();

		if (ImGui::Button("Revert"))
		{
			Load_Sequence(true);
		}

		ImGui::SameLine();

		if (ImGui::Button("New"))
		{
			if (m_Dirty)
			{
				m_Status = "Save or Revert this sequence before creating another.";
			}
			else
			{
				Reset_TimelineHistory();
				Stop();
				m_Effects.clear();
				m_CameraRows.clear();
				m_Sounds.clear();
				m_Colliders.clear();
				m_AnimationRows.clear();
				m_CustomAnimation = false;
				m_SelectedSequence.clear();
				m_UseKouku = false;
				m_SourceModelEffectId.clear();
				m_SelectedCamera.clear();
				m_SelectedEffect.clear();
				m_SelectedRowId.clear();
				m_BoxDetailDraft.reset();
				m_ClockMs = 0;
				m_NextEffectOrdinal = 1u;
				std::snprintf(
					m_SequenceId,
					sizeof(m_SequenceId),
					"%s",
					CEffectEditingSession::New_Id("effect.sequence.").c_str());
				m_SequenceBaseline.clear();
				m_PersistedSequenceId.clear();
				m_SequenceExisted = false;
				m_Dirty = true;
			}
		}

		if (m_Dirty)
		{
			ImGui::SameLine();
			ImGui::TextDisabled("Unsaved");
		}

		int clock = static_cast<int>(ClockMs());
		ImGui::SetNextItemWidth(300.f);

		if (ImGui::SliderInt("Time", &clock, 0, static_cast<int>(DurationMs()), "%d ms"))
		{
			Seek(clock);
		}

		ImGui::SameLine();
		ImGui::SetNextItemWidth(130.f);
		ImGui::SliderFloat("Zoom", &m_Zoom, 10.f, 300.f, "%.0f px/s");
		ImGui::SameLine();

		if (ImGui::Button("Copy"))
		{
			Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::COPY, m_Status);
		}

		ImGui::SameLine();

		if (ImGui::Button("Paste"))
		{
			Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::PASTE, m_Status);
		}

		ImGui::SameLine();

		if (ImGui::Button("Duplicate"))
		{
			Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION, m_Status);
		}

		ImGui::SameLine();

		if (ImGui::Button("Remove"))
		{
			Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION::DELETE_SELECTION, m_Status);
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(!Can_Undo());

		if (ImGui::Button("Undo##EffectSequence"))
		{
			Undo();
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(!Can_Redo());

		if (ImGui::Button("Redo##EffectSequence"))
		{
			Redo();
		}

		ImGui::EndDisabled();

		// 판단 3. Effect 원본·텍스트 편집기의 같은 단축키와 경쟁하지 않도록 현재 타임라인 자식 창에서만 받는다.
		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput &&
			!ImGui::IsAnyItemActive() && ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyAlt)
		{
			if (ImGui::IsKeyPressed(ImGuiKey_Y, false) ||
				(ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false)))
			{
				Redo();
			}
			else if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
			{
				Undo();
			}
		}

		const auto firstLineEnd = m_Status.find('\n');
		ImGui::TextUnformatted(
			m_Status.data(),
			m_Status.data() + (firstLineEnd == string::npos ? m_Status.size() : firstLineEnd));

		// 판단 4. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", m_Status.c_str());
		}

		if (integratedEffectWorkspace && !embedded &&
			ImGui::CollapsingHeader("Selected Group", ImGuiTreeNodeFlags_DefaultOpen))
		{
			if (ImGui::BeginChild("GroupSettings", {0.f, 190.f}, ImGuiChildFlags_Borders))
			{
				Render_BoxDetail(true);
			}

			ImGui::EndChild();
		}

		array<vector<TIMELINE_BOX>, 13> lanes;

		if (m_UseKouku && !m_ValtanEffectPreview)
		{
			for (const auto& clip : m_Kouku.Rows())
			{
				Add_TimelineBox(
					lanes,
					embedded,
					TRACK_KIND::ANIMATION,
					clip.memberId + "." + clip.occurrenceId,
					clip.runtimeClip,
					static_cast<uint32_t>(clip.startMs),
					clip.durationMs,
					false,
					false);
			}
		}
		else
		{
			const auto* sequence = Selected_Sequence();
			const bool recoveryAnimation = !m_TransientAnimationRows.empty();
			const auto* clips = recoveryAnimation
									? &m_TransientAnimationRows
									: (m_CustomAnimation ? &m_AnimationRows : (sequence ? &sequence->clips : nullptr));

			if (clips)
			{
				for (const auto& clip : *clips)
				{
					Add_TimelineBox(
						lanes,
						embedded,
						TRACK_KIND::ANIMATION,
						clip.id,
						clip.label.empty() ? clip.clipName : clip.label,
						clip.startMs,
						clip.durationMs,
						clip.muted,
						!recoveryAnimation);
				}
			}

			if (embedded && clips)
			{
				for (const auto& clip : *clips)
				{
					const auto id = clip.memberId.empty() ? "stage.0" : clip.memberId;
					const auto found = Find_TimelineRow(lanes[0], id);

					if (found == lanes[0].end())
					{
						lanes[0].push_back(
							{TRACK_KIND::ANIMATION, id, id, clip.startMs, clip.durationMs, false, false});
					}
					else
					{
						const auto end = (std::max)(found->start + found->duration, clip.startMs + clip.durationMs);
						found->start = (std::min)(found->start, clip.startMs);
						found->duration = end - found->start;
					}
				}
			}
		}

		const bool elementPreview = m_Transient && !m_Transient->previewElementIds.empty();

		// UI 스레드의 한 프레임만 빌린 key/label을 소비한다. Element preview만 있으면
		// inventory를 순회하지 않고, 필요할 때 한 번 색인해 Effect 행마다 선형 탐색하지 않는다.
		// arena가 hash node 수명을 묶어 프레임마다 개별 heap 해제를 반복하지 않는다.
		std::pmr::monotonic_buffer_resource resourceLabelMemory;
		using RESOURCE_LABEL_INDEX =
			std::pmr::unordered_map<TIMELINE_RESOURCE_KEY, const string*, size_t (*)(const TIMELINE_RESOURCE_KEY&)>;
		optional<RESOURCE_LABEL_INDEX> resourceLabels;

		// 소수 행은 색인 준비가 더 비싸므로 기존 선형 탐색을 유지한다.
		const bool useResourceLabelIndex = m_Effects.size() + (m_Transient ? 1u : 0u) >= 512u;
		const auto maximumSearchBudget = (numeric_limits<size_t>::max)();
		size_t remainingSearchBudget = m_CompositionResources.size() > maximumSearchBudget / 16u
										   ? maximumSearchBudget
										   : m_CompositionResources.size() * 16u;
		bool resourceIndexWorthwhile = false;

		// 일반 행을 먼저 배치하고 독립 미리보기는 맨 끝에 한 번만 표시한다.
		const size_t savedCount = elementPreview ? 0u : m_Effects.size();
		const size_t effectCount = savedCount + (m_Transient ? 1u : 0u);

		for (size_t index = 0; index < effectCount; ++index)
		{
			const bool transient = index == savedCount;
			const EFFECT_ROW& row = transient ? *m_Transient : m_Effects[index];
			const string* label = nullptr;
			const string* resourceLabel = nullptr;

			if (row.previewElementIds.empty())
			{
				if (useResourceLabelIndex && resourceIndexWorthwhile)
				{
					if (!resourceLabels)
					{
						resourceLabels.emplace(0u, &TIMELINE_RESOURCE_KEY::Hash, &resourceLabelMemory);
						resourceLabels->reserve(m_CompositionResources.size());

						for (const auto& resource : m_CompositionResources)
						{
							resourceLabels->emplace(
								TIMELINE_RESOURCE_KEY{resource.key.eOwnerKind, resource.key.strStableId},
								&resource.label);
						}
					}

					const auto resource =
						resourceLabels->find(TIMELINE_RESOURCE_KEY{row.key.eOwnerKind, row.key.strStableId});

					if (resource != resourceLabels->end())
					{
						resourceLabel = resource->second;
					}
				}
				else
				{
					const auto resource = std::ranges::find(m_CompositionResources, row.key, &RESOURCE_ENTRY::key);

					// 판단 5. resource가 m_CompositionResources의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
					if (resource != m_CompositionResources.end())
					{
						resourceLabel = &resource->label;
					}

					// 앞쪽의 같은 Effect를 반복하면 전체 inventory 색인이 오히려 비싸다.
					// 실제 비교량이 inventory 16회분을 넘긴 다음 조회부터만 승격한다.
					const auto comparisons = static_cast<size_t>(resource - m_CompositionResources.begin()) +
											 (resource != m_CompositionResources.end() ? 1u : 0u);

					if (comparisons > remainingSearchBudget)
					{
						resourceIndexWorthwhile = true;
					}

					remainingSearchBudget =
						comparisons >= remainingSearchBudget ? 0u : remainingSearchBudget - comparisons;
				}

				label = resourceLabel ? resourceLabel : &row.key.strStableId;
			}
			else
			{
				label = row.previewElementLabel.empty() ? &row.previewElementIds.front() : &row.previewElementLabel;
			}

			const auto kind = row.screenPost ? TRACK_KIND::SCREEN_POST : TRACK_KIND::EFFECT;

			if (transient)
			{
				// 문서에는 빈 occurrence ID가 허용되지 않는다. 단 하나인 Preview 행을 별도 표시 키로 배치한다.
				Add_TimelineBox(
					lanes,
					embedded,
					kind,
					{},
					(row.previewElementIds.empty() ? "Preview / " : "Element / ") + *label,
					row.startMs,
					row.durationMs,
					row.muted,
					false,
					nullptr,
					true);
			}
			else
			{
				Add_TimelineBox(
					lanes,
					embedded,
					kind,
					row.id,
					*label,
					row.startMs,
					row.durationMs,
					row.muted,
					true,
					resourceLabel);
			}
		}

		if (!elementPreview)
		{
			for (const auto& row : m_Colliders)
			{
				Add_TimelineBox(
					lanes,
					embedded,
					TRACK_KIND::COLLIDER,
					row.id,
					row.label,
					row.startMs,
					row.durationMs,
					row.muted);
			}

			for (const auto& row : m_Sounds)
			{
				Add_TimelineBox(
					lanes,
					embedded,
					TRACK_KIND::SOUND,
					row.id,
					row.label,
					row.startMs,
					row.durationMs,
					row.muted);
			}
		}

		const auto& cameras = m_Transient ? m_TransientCameraRows : m_CameraRows;

		for (const auto& row : cameras)
		{
			Add_TimelineBox(
				lanes,
				embedded,
				TRACK_KIND::CAMERA,
				row.id,
				row.label,
				row.startMs,
				row.cue.iDurationMs,
				row.muted,
				!m_Transient);
		}

		const char* regularNames[] = {"Animation", "Effect", "Collider", "Sound", "Camera", "Screen Post"};
		const char* workbenchNames[] = {
			"Stages",
			"Animation",
			"Logic",
			"Summon",
			"World",
			"Scene Profile",
			"Effect",
			"Sound",
			"Camera",
			"Collider",
			"Light",
			"Subtitle",
			"Screen Post"};
		const auto* names = embedded ? workbenchNames : regularNames;
		const auto laneCount = embedded ? lanes.size() : 6u;
		const auto metrics = CompositionTimeline::GetCompactRowMetrics();
		const float labels = (std::max)(CompositionTimeline::GetCompactLabelWidth(names, laneCount),
										ImGui::CalcTextSize("0  Timeline").x + 16.f);
		const float rowHeight = metrics.laneHeight;
		const auto canvasMs = (std::min)(MAX_SEQUENCE_MS, (std::max)(10000u, DurationMs() + 1000u));
		const float width =
			(std::max)(ImGui::GetContentRegionAvail().x - 5.f, labels + canvasMs * m_Zoom * .001f + 30.f);

		ImGui::SetNextWindowContentSize({width, 0.f});

		if (ImGui::BeginChild("Timeline", {0.f, 0.f}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar))
		{
			const auto origin = ImGui::GetCursorScreenPos();
			auto* draw = ImGui::GetWindowDrawList();
			CompositionTimeline::DrawCenteredLabel(
				draw,
				origin,
				{origin.x + labels, origin.y + metrics.rulerHeight},
				ImGui::GetColorU32(ImGuiCol_TextDisabled),
				"0  Timeline");
			CompositionTimeline::DrawRuler(
				draw,
				{origin.x + labels, origin.y},
				{origin.x + width, origin.y + metrics.rulerHeight},
				canvasMs,
				m_Zoom);
			ImGui::SetCursorScreenPos({origin.x + labels, origin.y});
			ImGui::InvisibleButton("Timeline cursor", {width - labels, metrics.rulerHeight});

			if (ImGui::IsItemActive())
			{
				const auto ms = static_cast<uint32_t>(
					(std::clamp)((ImGui::GetIO().MousePos.x - origin.x - labels) * 1000.f / m_Zoom,
								 0.f,
								 float(DurationMs())));

				if (!m_Active || ms != ClockMs())
				{
					Seek(ms);
				}

				m_Interaction = true;
			}

			const ImU32 regularColors[] = {
				IM_COL32(68, 125, 177, 230),
				IM_COL32(173, 107, 48, 230),
				IM_COL32(65, 171, 165, 230),
				IM_COL32(130, 176, 83, 230),
				IM_COL32(118, 85, 184, 230),
				IM_COL32(190, 90, 144, 230)};
			const ImU32 workbenchColors[] = {
				IM_COL32(108, 108, 126, 230),
				IM_COL32(68, 125, 177, 230),
				IM_COL32(196, 118, 64, 230),
				IM_COL32(103, 165, 140, 230),
				IM_COL32(92, 148, 195, 230),
				IM_COL32(153, 150, 183, 230),
				IM_COL32(91, 164, 154, 230),
				IM_COL32(91, 164, 154, 230),
				IM_COL32(91, 164, 154, 230),
				IM_COL32(91, 164, 154, 230),
				IM_COL32(91, 164, 154, 230),
				IM_COL32(91, 164, 154, 230),
				IM_COL32(190, 90, 144, 230)};
			const auto* colors = embedded ? workbenchColors : regularColors;
			float y = origin.y + metrics.rulerHeight;

			for (size_t lane = 0; lane < laneCount; ++lane)
			{
				auto& boxes = lanes[lane];
				auto& laneLayout = m_TimelineLaneLayouts[lane];
				const double minimumBoxMs = CompositionTimeline::MinimumBoxWidth / (m_Zoom * .001);

				// 배치가 소비하는 실제 입력만 순서대로 비교한다. label/mute/선택/DPI는
				// 현재 프레임에서 계속 읽고, drag preview는 기존처럼 배치 입력에 넣지 않는다.
				bool sameLayout = laneLayout.valid && laneLayout.minimumBoxMs == minimumBoxMs &&
								  laneLayout.inputs.size() == boxes.size();

				for (size_t index = 0u; sameLayout && index < boxes.size(); ++index)
				{
					const auto& input = laneLayout.inputs[index];
					const auto& box = boxes[index];
					sameLayout = input.id == box.id && input.start == box.start && input.duration == box.duration;
				}

				if (!sameLayout)
				{
					// Engine::CProfilerScope LayoutProfile(CGameInstance::Get().Get_Profiler(), "EffectSequencer.LaneLayout");
					TIMELINE_LANE_LAYOUT candidate;
					candidate.inputs.reserve(boxes.size());
					vector<CompositionTimeline::DISPLAY_INTERVAL> intervals;
					intervals.reserve(boxes.size());

					// 판단 6. candidate.inputs에 넣을 값은 boxes의 각 항목에서 가져온다.
					for (const auto& box : boxes)
					{
						candidate.inputs.push_back({box.id, box.start, box.duration});
						intervals.push_back({box.id, double(box.start), double(box.duration)});
					}

					const auto layout = CompositionTimeline::AllocateDisplayRows(std::move(intervals), minimumBoxMs);
					candidate.displayRows.reserve(boxes.size());

					for (const auto& box : boxes)
					{
						candidate.displayRows.push_back(layout.occurrenceRows.at(box.id));
					}

					candidate.minimumBoxMs = minimumBoxMs;
					candidate.rowCount = layout.rowCount;
					candidate.valid = true;
					// 후보 준비가 모두 성공한 뒤 교체한다. 같은 ID의 중복 행도 기존 map의
					// 첫 삽입 결과를 복사하므로 그리기와 hit-test의 행 번호가 달라지지 않는다.
					laneLayout = std::move(candidate);
				}

				const auto laneGeometry = CompositionTimeline::DrawCategoryLane(
					draw,
					{origin.x, y},
					width,
					labels,
					laneLayout.rowCount,
					rowHeight,
					names[lane],
					colors[lane],
					lane % 2 != 0,
					0.f,
					CompositionTimeline::TRACK_LABEL_STYLE::CENTERED);

				if (boxes.empty() && !embedded)
				{
					CompositionTimeline::DrawCenteredLabel(
						draw,
						{origin.x + labels, y},
						{origin.x + width, y + rowHeight},
						IM_COL32(115, 118, 127, 255),
						integratedEffectWorkspace ? "Append from All Effects" : "Add from Composition Resources");
				}

				for (size_t i = 0; i < boxes.size(); ++i)
				{
					const auto& box = boxes[i];
					const bool dragging =
						box.editable && !m_DragRowId.empty() && m_DragRowId == box.id && m_DragTrack == box.kind;
					const auto startMs = dragging ? m_DragPreviewStartMs : box.start;
					const auto durationMs = dragging ? m_DragPreviewDurationMs : box.duration;
					const float top = y + laneLayout.displayRows[i] * rowHeight + (rowHeight - metrics.boxHeight) * .5f;
					const float left = origin.x + labels + startMs * m_Zoom * .001f;
					const float right =
						(std::max)(left + CompositionTimeline::MinimumBoxWidth, left + durationMs * m_Zoom * .001f);
					const ImVec2 boxMin{left, top}, boxMax{right, top + metrics.boxHeight};

					// 판단 7. 드래그가 뷰포트 밖으로 나가도 활성 아이템을 유지한다. 아래의 마지막
					// Dummy가 여전히 스크롤 가능한 레이아웃 전체 범위를 정한다.
					if (!dragging &&
						!ImGui::IsRectVisible({boxMin.x - 2.f, boxMin.y - 2.f}, {boxMax.x + 2.f, boxMax.y + 2.f}))
					{
						continue;
					}

					const bool selected =
						box.effectPreview ? m_bEffectPreviewSelected
										  : !m_bEffectPreviewSelected && Read_SelectedBox().Matches(box.kind, box.id);

					CompositionTimeline::Render_Box(
						draw,
						{boxMin, boxMax},
						box.muted ? IM_COL32(73, 75, 81, 200) : colors[lane],
						selected,
						box.Label(),
						box.editable,
						box.editable);
					ImGui::PushID(static_cast<int>(lane));
					ImGui::PushID(box.effectPreview ? "preview" : "timeline");
					ImGui::PushID(box.id.c_str());
					CompositionTimeline::Register_Box("Occurrence", boxMin, {boxMax.x - boxMin.x, boxMax.y - boxMin.y});

					if (box.kind == TRACK_KIND::CAMERA && ImGui::IsItemHovered() &&
						ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					{
						const auto& cameras = m_Transient ? m_TransientCameraRows : m_CameraRows;
						const auto camera = Find_TimelineRow(cameras, box.id);

						if (camera != cameras.end())
						{
							Open_RecoveryCameraTool(*camera);
						}
					}

					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip(
							"%s\n%u ms / %u ms%s",
							box.Label(),
							startMs,
							durationMs,
							box.muted ? " / Muted" : "");
					}

					if (ImGui::IsItemActivated())
					{
						if (box.effectPreview)
						{
							Select_EffectPreviewBox();
						}
						else
						{
							Select_TimelineRow(box.kind, box.id);
						}

						m_Interaction = true;

						if (box.editable)
						{
							m_DragRowId = box.id;
							m_DragTrack = box.kind;
							m_DragMouseX = ImGui::GetIO().MousePos.x;
							m_DragStartMs = m_DragPreviewStartMs = box.start;
							m_DragDurationMs = m_DragPreviewDurationMs = box.duration;
							m_DragWasPaused = m_Paused;
							Pause(true);
							m_DragKind = static_cast<int>(
								CompositionTimeline::HitBoxGesture(m_DragMouseX, left, right, 6.f, true, true));
						}
					}

					if (box.editable && dragging && ImGui::IsItemActive())
					{
						const auto delta = static_cast<int64_t>(
							std::llround((ImGui::GetIO().MousePos.x - m_DragMouseX) * 1000. / m_Zoom));
						const int64_t lifetime = MAX_SEQUENCE_MS;
						const auto [start, duration] = CompositionTimeline::Update_BoxWindow(
							static_cast<CompositionTimeline::BoxGesture>(m_DragKind),
							{m_DragStartMs, m_DragDurationMs},
							delta,
							CompositionTimeline::BOX_TIME_POLICY::CONTAINED,
							lifetime);

						m_DragPreviewStartMs = static_cast<uint32_t>(start);
						m_DragPreviewDurationMs = static_cast<uint32_t>(duration);
					}

					ImGui::PopID();
					ImGui::PopID();
					ImGui::PopID();
				}

				y = laneGeometry.contentMax.y;
			}

			const float cursorX = origin.x + labels + float(m_ClockMs) * m_Zoom * .001f;
			draw->AddLine({cursorX, origin.y}, {cursorX, y}, IM_COL32(255, 222, 90, 255), 2.f);
			draw->AddTriangleFilled(
				{cursorX - 6.f, origin.y},
				{cursorX + 6.f, origin.y},
				{cursorX, origin.y + 8.f},
				IM_COL32(255, 222, 90, 255));
			ImGui::SetCursorScreenPos({origin.x, y});
			ImGui::Dummy({width, 2.f});
		}

		ImGui::EndChild();

		if (!m_DragRowId.empty() && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			if (m_DragPreviewStartMs != m_DragStartMs || m_DragPreviewDurationMs != m_DragDurationMs)
			{
				switch (m_DragTrack)
				{
				case TRACK_KIND::ANIMATION:
				{
					const auto* sequence = Selected_Sequence();
					const auto* clips = m_CustomAnimation ? &m_AnimationRows : (sequence ? &sequence->clips : nullptr);

					if (clips)
					{
						auto found = Find_TimelineRow(*clips, m_DragRowId);

						if (found != clips->end())
						{
							auto row = *found;
							bool valid = true;

							if (m_DragKind == static_cast<int>(CompositionTimeline::BoxGesture::TRIM_START))
							{
								const auto sourceDelta = static_cast<int64_t>(
									std::llround((int64_t(m_DragPreviewStartMs) - row.startMs) * double(row.playRate)));
								const auto sourceStart = int64_t(row.sourceStartMs) + sourceDelta;
								const auto sourcePlay = row.sourcePlayMs ? int64_t(row.sourcePlayMs) - sourceDelta : 0;
								valid = sourceStart >= 0 && sourceStart <= MAX_SEQUENCE_MS &&
										(!row.sourcePlayMs || (sourcePlay > 0 && sourcePlay <= MAX_SEQUENCE_MS));

								if (valid)
								{
									row.sourceStartMs = static_cast<uint32_t>(sourceStart);
									row.sourcePlayMs = static_cast<uint32_t>(sourcePlay);
								}
							}

							if (valid)
							{
								row.startMs = m_DragPreviewStartMs;
								row.durationMs = m_DragPreviewDurationMs;
								Apply_AnimationRow(row);
							}
							else
							{
								m_Status =
									"Animation trim extends outside its source window; the occurrence is preserved.";
							}
						}
					}

					break;
				}
				case TRACK_KIND::EFFECT:
				case TRACK_KIND::SCREEN_POST:
				{
					auto found = Find_TimelineRow(m_Effects, m_DragRowId);

					if (found != m_Effects.end())
					{
						auto row = *found;
						row.startMs = m_DragPreviewStartMs;
						row.durationMs = m_DragPreviewDurationMs;
						Apply_EffectRow(row);
					}

					break;
				}
				case TRACK_KIND::SOUND:
				{
					auto found = Find_TimelineRow(m_Sounds, m_DragRowId);

					if (found != m_Sounds.end())
					{
						auto row = *found;
						const auto sourceStart =
							int64_t(row.sourceStartMs) +
							(m_DragKind == static_cast<int>(CompositionTimeline::BoxGesture::TRIM_START)
								 ? int64_t(m_DragPreviewStartMs) - row.startMs
								 : 0);

						if (sourceStart >= 0 && sourceStart <= MAX_SEQUENCE_MS)
						{
							row.sourceStartMs = static_cast<uint32_t>(sourceStart);
							row.startMs = m_DragPreviewStartMs;
							row.durationMs = m_DragPreviewDurationMs;
							Apply_SoundRow(row);
						}
						else
						{
							m_Status = "Sound trim extends before its source; the occurrence is preserved.";
						}
					}

					break;
				}
				case TRACK_KIND::COLLIDER:
				{
					auto found = Find_TimelineRow(m_Colliders, m_DragRowId);

					if (found != m_Colliders.end())
					{
						auto row = *found;
						row.startMs = m_DragPreviewStartMs;
						row.durationMs = m_DragPreviewDurationMs;
						Apply_ColliderRow(row);
					}

					break;
				}
				case TRACK_KIND::CAMERA:
				{
					auto candidate = m_CameraRows;
					auto found = Find_TimelineRow(candidate, m_DragRowId);

					if (found != candidate.end())
					{
						if (!found->sourceEffectId.empty())
						{
							found->sourcePlayRate *= float(found->cue.iDurationMs) / m_DragPreviewDurationMs;
						}

						for (auto& key : found->cue.Keyframes)
						{
							key.iTimeMs = static_cast<uint32_t>(
								std::llround(double(key.iTimeMs) * m_DragPreviewDurationMs / found->cue.iDurationMs));
						}

						found->startMs = m_DragPreviewStartMs;
						found->cue.iDurationMs = m_DragPreviewDurationMs;

						if (Validate_CameraRows(candidate))
						{
							TIMELINE_EDIT edit(*this);

							m_CameraRows = std::move(candidate);
							m_Dirty = true;

							if (m_Active)
							{
								Sample();
							}
						}
					}

					break;
				}
				}
			}

			m_DragRowId.clear();
			Pause(m_DragWasPaused);
		}
	}

	if (!embedded)
	{
		ImGui::End();
	}

	if (!embedded && !integratedEffectWorkspace)
	{
		if (m_ResourcesOpen)
		{
			Render_CompositionResources();
		}

		if (m_BoxDetailOpen)
		{
			Render_BoxDetail();
		}
	}

	Render_Colliders();
	Render_RecoveryCameraTool();
}

bool CEffectAuthoringSequencer::FinitePosition(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) &&
		   std::abs(value.x) <= 100000.f && std::abs(value.y) <= 100000.f && std::abs(value.z) <= 100000.f;
}

CEffectAuthoringSequencer::EFFECT_ROW CEffectAuthoringSequencer::Authoring_EffectRow(const EFFECT_ROW& source)
{
	// 저작 필드만으로 클립보드 데이터를 구성한다. 미리보기 오브젝트·카탈로그
	// 스냅샷·피벗 이력·샘플 시각·제품 스폰 행렬은 복사하지 않는다.
	EFFECT_ROW row;
	row.id = source.id;
	row.key = source.key;
	row.anchorSlotId = source.anchorSlotId;
	row.startMs = source.startMs;
	row.durationMs = source.durationMs;
	row.offset = source.offset;
	row.rotation = source.rotation;
	row.scale = source.scale;
	row.worldAnchor = source.worldAnchor;
	row.muted = source.muted;
	row.screenPost = source.screenPost;
	row.productNaturalDuration = source.productNaturalDuration;
	row.productSnapshot = source.productSnapshot;
	row.productActionFacing = source.productActionFacing;
	row.productExternalOwner = source.productExternalOwner;
	row.productStopDuration = source.productStopDuration;
	row.bloomIntensityOverride = source.bloomIntensityOverride;
	row.productSourcePlayRate = source.productSourcePlayRate;
	row.productSourceOffsetMs = source.productSourceOffsetMs;
	row.productScalePolicy = source.productScalePolicy;
	row.productWorldScale = source.productWorldScale;
	row.draftDocument = source.draftDocument;

	return row;
}

COMPOSITION_TRANSFER CEffectAuthoringSequencer::Capture_CompositionSelection(string& status)
{
	auto transfer = std::make_shared<ROW_TRANSFER>();
	transfer->kind = m_SelectedTrack;
	transfer->asset = m_AssetName;
	transfer->label = m_SelectedRowId;

	switch (m_SelectedTrack)
	{
	case TRACK_KIND::ANIMATION:
	{
		const auto& rows =
			m_CustomAnimation ? m_AnimationRows : (Selected_Sequence() ? Selected_Sequence()->clips : m_AnimationRows);
		const auto found = Find_TimelineRow(rows, m_SelectedRowId);

		// 판단 1. rows의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (found == rows.end() || m_UseKouku)
		{
			break;
		}

		transfer->animation = *found;
		status = "Copied Animation occurrence.";
		return transfer;
	}
	case TRACK_KIND::EFFECT:
	case TRACK_KIND::SCREEN_POST:
	{
		const auto found = Find_TimelineRow(m_Effects, m_SelectedRowId);

		if (found == m_Effects.end() || !found->previewElementIds.empty() || found->productExternalOwner)
		{
			break;
		}

		transfer->effect = Authoring_EffectRow(*found);

		// 판단 2. 같은 도메인의 원본 스냅샷은 모든 정책을 보존한다. 다른 소유자는 본·블룸·음소거·스냅샷
		// 정책을 빠뜨리지 않고 표현할 수 있는 이식 가능한 부분만 수락한다.
		if (!found->muted && !found->screenPost && !found->productSnapshot && !found->productActionFacing &&
			!found->bloomIntensityOverride && found->anchorSlotId == "root" && !found->productScalePolicy &&
			found->productSourcePlayRate == 1.f && found->productSourceOffsetMs == 0u)
		{
			COMPOSITION_EFFECT_ITEM item;
			item.resourceKind = found->key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT ? "V1_EFFECT"
								: found->key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V2_LEAF   ? "LEAF"
																								 : "GROUP";
			item.resourceId = found->key.strStableId;
			item.displayName = item.resourceId;
			item.durationMs = found->productNaturalDuration && !found->productStopDuration ? 0u : found->durationMs;
			item.position = {found->offset.x, found->offset.y, found->offset.z};
			item.rotationDegrees = {found->rotation.x, found->rotation.y, found->rotation.z};
			item.scale = {found->scale.x, found->scale.y, found->scale.z};
			item.followOwner = item.inheritOwnerRotation = !found->worldAnchor;
			transfer->items.push_back(std::move(item));
		}

		status = "Copied Effect occurrence authoring values.";
		return transfer;
	}
	case TRACK_KIND::SOUND:
	{
		const auto found = Find_TimelineRow(m_Sounds, m_SelectedRowId);

		// 판단 3. m_Sounds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 여기서 현재 탐색을 마친다.
		if (found == m_Sounds.end())
		{
			break;
		}

		transfer->sound = *found;
		transfer->sound.handle = 0u;
		transfer->sound.sampledAge = -1;
		status = "Copied Sound occurrence.";
		return transfer;
	}
	case TRACK_KIND::COLLIDER:
	{
		const auto found = Find_TimelineRow(m_Colliders, m_SelectedRowId);

		if (found == m_Colliders.end())
		{
			break;
		}

		transfer->collider = *found;
		status = "Copied Collider occurrence.";
		return transfer;
	}
	case TRACK_KIND::CAMERA:
	{
		const auto found = Find_TimelineRow(m_CameraRows, m_SelectedRowId);

		if (found == m_CameraRows.end())
		{
			break;
		}

		transfer->camera = *found;
		status = "Copied Camera occurrence.";
		return transfer;
	}
	}

	status = "Select a saved, editable timeline occurrence before Copy.";

	return {};
}

// 준비한 이펙트가 문서에 넘어가기 전에 거절되면 이 배치가 소유한 자원만 반환한다.
bool CEffectAuthoringSequencer::Reject_EffectRows(vector<EFFECT_ROW>& rows, string& status, const string& reason)
{
	for (auto& row : rows)
	{
		Release_Row(row);
	}

	status = m_Status = reason;

	return false;
}
bool CEffectAuthoringSequencer::Insert_EffectRows(vector<EFFECT_ROW> rows, string& status)
{
	if (rows.empty() || rows.size() > 256u || m_Effects.size() > 256u - rows.size())
	{
		return Reject_EffectRows(
			rows,
			status,
			"This transfer has no compatible Effects, or exceeds the 256 occurrence limit.");
	}

	const auto generation = CAnimationTargetService::Resolve_TargetGeneration();
	float4x4_t root = m_WorldRoot;

	// 판단 1. Stage_Row도 root를 사용하므로 먼저 Resolve_Root의 결과를 확인한다. 실패 경로의 결과는 Reject_EffectRows(rows,
	// status, m_Status)이다.
	if (m_Active && !Resolve_Root(root))
	{
		return Reject_EffectRows(rows, status, m_Status);
	}

	for (auto& row : rows)
	{
		const auto duration = row.durationMs;

		if (!Stage_Row(row, root))
		{
			return Reject_EffectRows(rows, status, m_Status);
		}

		// 판단 2. V1 준비 결과는 이펙트의 자연 수명을 제공한다. 복사된 중지 구간을 포함해
		// 명시한 저작 시간 구간은 해당 occurrence가 소유한다.
		if (!row.productNaturalDuration || row.productStopDuration)
		{
			row.durationMs = duration;
		}

		if (!row.durationMs || row.durationMs > MAX_SEQUENCE_MS || row.startMs > MAX_SEQUENCE_MS - row.durationMs)
		{
			return Reject_EffectRows(rows, status, "Transferred Effect timing exceeds the composition range.");
		}

		if (m_Active && !m_Transient && !Sample_Row(row, root))
		{
			return Reject_EffectRows(rows, status, m_Status);
		}
	}

	if (m_ModelRoot && generation != CAnimationTargetService::Resolve_TargetGeneration())
	{
		return Reject_EffectRows(rows, status, "The model changed during Effect preparation; the draft is preserved.");
	}

	const auto lastId = rows.back().id;
	const auto kind = rows.back().screenPost ? TRACK_KIND::SCREEN_POST : TRACK_KIND::EFFECT;

	m_Effects.insert(m_Effects.end(), std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
	Select_TimelineRow(kind, lastId);
	m_BoxDetailDraft.reset();
	m_Dirty = true;
	Preserve_ClockDuringAuthoring();
	status = m_Status = "Pasted Effect occurrences. Save keeps the authoring values.";

	return true;
}

// 현재 선택한 트랙·행 ID와 시퀀스 ID를 한 번에 반환해 선택한 박스를 원래 시퀀스 문맥에서 식별한다.
SEQUENCER_BOX_VIEW<CEffectAuthoringSequencer::TRACK_KIND> CEffectAuthoringSequencer::Read_SelectedBox() const noexcept
{
	return {m_SelectedTrack, m_SelectedRowId, m_SequenceId, {}};
}

// 호출 위치 · CEffectAuthoringSequencer::Insert_EffectRows
void CEffectAuthoringSequencer::Select_TimelineRow(const TRACK_KIND kind, const string& id)
{
	m_bEffectPreviewSelected = false;
	m_SelectedTrack = kind;
	m_SelectedRowId = id;
	m_BoxDetailOpen = true;
	// Screen Post도 Effect occurrence를 쓴다. Camera만 별도의 cue 행을 고른다.
	m_SelectedEffect = kind == TRACK_KIND::EFFECT || kind == TRACK_KIND::SCREEN_POST ? id : "";
	m_SelectedCamera = kind == TRACK_KIND::CAMERA ? id : "";
}

void CEffectAuthoringSequencer::Select_EffectPreviewBox() noexcept
{
	if (!m_Transient)
	{
		return;
	}

	m_bEffectPreviewSelected = true;
	m_BoxDetailOpen = true;
}

// found 값이 candidate.end()와 같은 경우 false를 반환한다. candidate의 내용을 m_AnimationRows로 이동해 보관한다. Find_TimelineRow에 candidate, row.id를 인자로 전달한다.
bool CEffectAuthoringSequencer::Apply_AnimationRow(const CLIP& row)
{
	TIMELINE_EDIT edit(*this);

	if (m_UseKouku)
	{
		m_Status = "Edit the saved boss composition in Composition Actions > Boss.";
		return false;
	}

	auto candidate =
		m_CustomAnimation ? m_AnimationRows : (Selected_Sequence() ? Selected_Sequence()->clips : vector<CLIP>{});

	auto found = Find_TimelineRow(candidate, row.id);

	// 판단 1. candidate의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == candidate.end())
	{
		m_Status = "The selected Animation occurrence is unavailable.";
		return false;
	}

	*found = row;

	if (!Validate_AnimationRows(candidate))
	{
		return false;
	}

	auto previous = m_AnimationRows;
	const bool wasCustom = m_CustomAnimation, wasDirty = m_Dirty;

	m_AnimationRows = std::move(candidate);
	m_CustomAnimation = true;

	if (!Refresh_AnimationTiming())
	{
		const auto error = m_Status;

		m_AnimationRows = std::move(previous);
		m_CustomAnimation = wasCustom;
		Refresh_AnimationTiming();
		m_Dirty = wasDirty;
		m_Status = error;
		return false;
	}

	m_BoxDetailDraft.reset();
	m_Dirty = true;
	m_Status = "Animation occurrence applied.";

	return true;
}

bool CEffectAuthoringSequencer::Apply_EffectRow(const EFFECT_ROW& value)
{
	TIMELINE_EDIT edit(*this);
	auto found = Find_TimelineRow(m_Effects, value.id);

	// 판단 1. m_Effects의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_Effects.end())
	{
		m_Status = "Append this preview before editing its occurrence.";
		return false;
	}

	if (!FinitePosition(value.offset))
	{
		m_Status = "Effect offset must be finite and within 100000 m.";
		return false;
	}

	auto candidate = value;

	// 판단 2. 사용자가 bar 끝/Box duration을 바꾸면 그 구간이 정본이다. 이후 Stage가 자연수명/이전 stop으로 되돌리지 않는다.
	if (candidate.durationMs != found->durationMs)
	{
		candidate.productNaturalDuration = false;
		candidate.productStopDuration = candidate.durationMs;
	}

	candidate.productSpawnPivot.reset();
	candidate.productSpawnOwner.reset();
	candidate.v1.reset();
	candidate.v2 = 0u;
	candidate.history.reset();
	candidate.anchorHistory.reset();
	candidate.playback.Reset_Sample();
	candidate.recordedAge = -1.f;
	float4x4_t root = m_WorldRoot;

	// 판단 3. Stage_Row도 root를 사용하므로 먼저 Resolve_Root의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (m_Active && !Resolve_Root(root))
	{
		return false;
	}

	if (!Stage_Row(candidate, root) || (m_Active && !m_Transient && !Sample_Row(candidate, root)))
	{
		Release_Row(candidate);
		return false;
	}

	Release_Row(*found);
	*found = std::move(candidate);
	m_Dirty = true;
	m_BoxDetailDraft.reset();
	Preserve_ClockDuringAuthoring();
	m_Status = "Effect occurrence applied.";

	return true;
}

// found 값이 candidate.end()와 같은 경우 false를 반환한다. true 값을 m_Dirty에 기록한다. CRuntimeAssetRoot가 관리하는 상태의 조회를 Resolve에 맡긴다.
bool CEffectAuthoringSequencer::Apply_SoundRow(const SOUND_ROW& value)
{
	TIMELINE_EDIT edit(*this);
	auto candidate = m_Sounds;
	auto found = Find_TimelineRow(candidate, value.id);

	// 판단 1. candidate의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == candidate.end())
	{
		m_Status = "The selected Sound occurrence is unavailable.";
		return false;
	}

	const auto index = static_cast<size_t>(found - candidate.begin());
	*found = value;

	if (!Validate_SoundRows(candidate))
	{
		return false;
	}

	auto staged = value;
	staged.handle = 0u;
	staged.sampledAge = -1;
	auto& sound = CGameInstance::Get();

	if (m_Active && !m_Transient && !staged.muted &&
		CTimeline_Playback::Is_Active(ClockMs(), staged.startMs, staged.durationMs))
	{
		const auto path = CRuntimeAssetRoot::Resolve(
			std::filesystem::path(std::u8string(staged.assetId.begin(), staged.assetId.end())));
		uint32_t sourceDuration = 0u;

		if (path.empty() || !sound.Get_SoundDurationMs(path.wstring(), sourceDuration))
		{
			m_Status = "Sound source preparation failed; the previous occurrence is preserved.";
			return false;
		}

		const auto age = staged.sourceStartMs + ClockMs() - staged.startMs;

		if (age < sourceDuration)
		{
			staged.handle = sound.Play_SoundCue(path.wstring(), staged.volume, age, true);

			if (!staged.handle)
			{
				m_Status = "Sound channel preparation failed; the previous occurrence is preserved.";
				return false;
			}
		}

		staged.sampledAge = age;
	}

	if (m_Sounds[index].handle)
	{
		sound.Stop_SoundCue(m_Sounds[index].handle);
	}

	m_Sounds[index] = std::move(staged);

	if (m_Sounds[index].handle)
	{
		sound.Pause_SoundCue(m_Sounds[index].handle, m_Paused);
	}

	m_BoxDetailDraft.reset();
	m_Dirty = true;
	m_Status = "Sound occurrence applied.";

	return true;
}

// found 값이 candidate.end()와 같은 경우 false를 반환한다. candidate의 내용을 m_Colliders로 이동해 보관한다. Find_TimelineRow에 candidate, value.id를 인자로 전달한다.
bool CEffectAuthoringSequencer::Apply_ColliderRow(const COLLIDER_ROW& value)
{
	TIMELINE_EDIT edit(*this);
	auto candidate = m_Colliders;
	auto found = Find_TimelineRow(candidate, value.id);

	// 판단 1. candidate의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == candidate.end())
	{
		m_Status = "The selected Collider occurrence is unavailable.";
		return false;
	}

	*found = value;

	if (!Validate_ColliderRows(candidate) || !Validate_Anchor(value.anchorSlotId, m_ModelRoot, m_UseKouku))
	{
		return false;
	}

	m_Colliders = std::move(candidate);
	m_BoxDetailDraft.reset();
	m_Dirty = true;
	m_Status = "Collider occurrence applied.";

	return true;
}

// m_SelectedRowId가 비어 있는 경우 false를 반환한다. true 값을 m_Dirty에 기록한다. m_SelectedRowId를 비워 등록된 항목을 정리한다.
bool CEffectAuthoringSequencer::Remove_SelectedRow()
{
	if (m_bEffectPreviewSelected)
	{
		m_Status = "Preview boxes are read-only. Select an appended occurrence to remove it.";
		return false;
	}

	if (Has_PendingBoxEdit())
	{
		m_Status = "Apply or reset the pending Box Detail edit first.";
		return false;
	}

	TIMELINE_EDIT edit(*this);

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (m_SelectedRowId.empty())
	{
		return false;
	}

	switch (m_SelectedTrack)
	{
	case TRACK_KIND::ANIMATION:
	{
		if (m_UseKouku)
		{
			return false;
		}

		auto candidate =
			m_CustomAnimation ? m_AnimationRows : (Selected_Sequence() ? Selected_Sequence()->clips : vector<CLIP>{});
		auto row = Find_TimelineRow(candidate, m_SelectedRowId);

		// 판단 2. candidate의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (row == candidate.end())
		{
			return false;
		}

		auto previous = m_AnimationRows;
		const bool wasCustom = m_CustomAnimation, wasDirty = m_Dirty;
		candidate.erase(row);
		m_AnimationRows = std::move(candidate);
		m_CustomAnimation = true;

		if (!Refresh_AnimationTiming())
		{
			const auto error = m_Status;

			m_AnimationRows = std::move(previous);
			m_CustomAnimation = wasCustom;
			Refresh_AnimationTiming();
			m_Dirty = wasDirty;
			m_Status = error;
			return false;
		}

		break;
	}
	case TRACK_KIND::EFFECT:
	case TRACK_KIND::SCREEN_POST:
	{
		auto row = Find_TimelineRow(m_Effects, m_SelectedRowId);

		if (row == m_Effects.end())
		{
			return false;
		}

		Release_Row(*row);
		m_Effects.erase(row);
		break;
	}
	case TRACK_KIND::SOUND:
	{
		auto row = Find_TimelineRow(m_Sounds, m_SelectedRowId);

		if (row == m_Sounds.end())
		{
			return false;
		}

		if (row->handle)
		{
			CGameInstance::Get().Stop_SoundCue(row->handle);
		}

		m_Sounds.erase(row);
		break;
	}
	case TRACK_KIND::COLLIDER:
	{
		auto row = Find_TimelineRow(m_Colliders, m_SelectedRowId);

		if (row == m_Colliders.end())
		{
			return false;
		}

		m_Colliders.erase(row);
		break;
	}
	case TRACK_KIND::CAMERA:
	{
		auto row = Find_TimelineRow(m_CameraRows, m_SelectedRowId);

		if (row == m_CameraRows.end())
		{
			return false;
		}

		m_CameraRows.erase(row);

		if (m_Active)
		{
			float4x4_t root;

			if (Resolve_Root(root))
			{
				Sample_Camera(ClockMs(), root);
			}
		}

		break;
	}
	}

	m_SelectedRowId.clear();
	m_SelectedEffect.clear();
	m_SelectedCamera.clear();
	m_BoxDetailDraft.reset();
	m_Dirty = true;
	m_Status = "Occurrence removed.";

	return true;
}

// Select_TimelineRow에 TRACK_KIND::ANIMATION, row.id를 인자로 전달한다.
bool CEffectAuthoringSequencer::Duplicate_SelectedRow()
{
	TIMELINE_EDIT edit(*this);

	switch (m_SelectedTrack)
	{
	case TRACK_KIND::ANIMATION:
	{
		if (m_UseKouku)
		{
			break;
		}

		auto candidate =
			m_CustomAnimation ? m_AnimationRows : (Selected_Sequence() ? Selected_Sequence()->clips : vector<CLIP>{});
		auto found = Find_TimelineRow(candidate, m_SelectedRowId);

		// 판단 1. candidate의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (found == candidate.end() || !Can_AppendDuplicate(found->startMs, found->durationMs))
		{
			break;
		}

		auto row = *found;
		row.id = CEffectEditingSession::New_Id("animation.occurrence.");
		row.startMs += row.durationMs;
		candidate.push_back(row);

		if (!Validate_AnimationRows(candidate))
		{
			return false;
		}

		auto previous = m_AnimationRows;
		const bool wasCustom = m_CustomAnimation, wasDirty = m_Dirty;

		m_AnimationRows = std::move(candidate);
		m_CustomAnimation = true;

		if (!Refresh_AnimationTiming())
		{
			const auto error = m_Status;

			m_AnimationRows = std::move(previous);
			m_CustomAnimation = wasCustom;
			Refresh_AnimationTiming();
			m_Dirty = wasDirty;
			m_Status = error;
			return false;
		}

		Select_TimelineRow(TRACK_KIND::ANIMATION, row.id);
		m_Dirty = true;
		return true;
	}
	case TRACK_KIND::EFFECT:
	case TRACK_KIND::SCREEN_POST:
	{
		auto found = Find_TimelineRow(m_Effects, m_SelectedRowId);

		if (found == m_Effects.end() || found->productExternalOwner || !found->previewElementIds.empty() ||
			m_Effects.size() >= 256u || !Can_AppendDuplicate(found->startMs, found->durationMs))
		{
			break;
		}

		auto row = Authoring_EffectRow(*found);
		row.id = CEffectEditingSession::New_Id("effect.occurrence.");
		row.startMs += row.durationMs;
		return Insert_EffectRows({std::move(row)}, m_Status);
	}
	case TRACK_KIND::SOUND:
	{
		auto found = Find_TimelineRow(m_Sounds, m_SelectedRowId);

		if (found == m_Sounds.end() || !Can_AppendDuplicate(found->startMs, found->durationMs))
		{
			break;
		}

		auto row = *found;
		row.id = CEffectEditingSession::New_Id("sound.occurrence.");
		row.startMs += row.durationMs;
		row.handle = 0u;
		row.sampledAge = -1;

		auto candidate = m_Sounds;
		candidate.push_back(row);

		if (!Validate_SoundRows(candidate))
		{
			return false;
		}

		m_Sounds = std::move(candidate);
		Select_TimelineRow(TRACK_KIND::SOUND, row.id);
		m_Dirty = true;
		return true;
	}
	case TRACK_KIND::COLLIDER:
	{
		auto found = Find_TimelineRow(m_Colliders, m_SelectedRowId);

		if (found == m_Colliders.end() || !Can_AppendDuplicate(found->startMs, found->durationMs))
		{
			break;
		}

		auto row = *found;
		row.id = CEffectEditingSession::New_Id("collider.occurrence.");
		row.startMs += row.durationMs;

		auto candidate = m_Colliders;
		candidate.push_back(row);

		if (!Validate_ColliderRows(candidate))
		{
			return false;
		}

		m_Colliders = std::move(candidate);
		Select_TimelineRow(TRACK_KIND::COLLIDER, row.id);
		m_Dirty = true;
		return true;
	}
	case TRACK_KIND::CAMERA:
	{
		auto found = Find_TimelineRow(m_CameraRows, m_SelectedRowId);

		if (found == m_CameraRows.end() || !Can_AppendDuplicate(found->startMs, found->cue.iDurationMs))
		{
			break;
		}

		auto row = *found;
		row.id = CEffectEditingSession::New_Id("camera.row.");
		row.cue.strCueId = row.id;
		row.startMs += row.cue.iDurationMs;

		auto candidate = m_CameraRows;
		candidate.push_back(row);

		if (!Validate_CameraRows(candidate))
		{
			return false;
		}

		m_CameraRows = std::move(candidate);
		Select_TimelineRow(TRACK_KIND::CAMERA, row.id);
		m_Dirty = true;
		return true;
	}
	}

	m_Status = "The selected occurrence cannot be duplicated at its end time.";

	return false;
}

bool CEffectAuthoringSequencer::Duplicate_CompositionSelection(string& message)
{
	const bool changed = Duplicate_SelectedRow();

	if (changed)
	{
		m_Status = "Duplicated occurrence with a new stable ID.";
	}

	message = m_Status;

	return changed;
}

bool CEffectAuthoringSequencer::Can_AppendDuplicate(uint32_t start, uint32_t duration)
{
	return duration <= MAX_SEQUENCE_MS && start <= MAX_SEQUENCE_MS - duration &&
		   start + duration <= MAX_SEQUENCE_MS - duration;
}

NS_END
