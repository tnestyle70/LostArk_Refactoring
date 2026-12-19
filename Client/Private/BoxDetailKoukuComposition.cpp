#include "BoxDetailKoukuComposition.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench_Internal.h"
#include "imgui.h"

using namespace Client::KoukuWorkbenchDetail;

NS_BEGIN(Client)
// 선택 종류에 따라 전용 상세 편집기를 고른다. 적용으로 초안이 교체되면 바로 반환해 이전 행을 다시 읽지 않는다.
void CBoxDetailKoukuComposition::Render(CKoukuCompositionEditor& editor)
{
	using BOX_DETAIL_TRACK = CKoukuCompositionEditor::BOX_DETAIL_TRACK;

	// Engine::CProfilerScope paneScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.Details");
	// 판단 1. KOUKU_PATTERN_SELECTION::BINGO_PARENT 상태에 들어온 경우의 동작은 Render_BingoParentDetails 호출로 처리한다.
	if (editor.m_ePatternSelection == KOUKU_PATTERN_SELECTION::BINGO_PARENT)
	{
		editor.Render_BingoParentDetails();
		return;
	}

	if (editor.m_ePatternSelection != KOUKU_PATTERN_SELECTION::PATTERN)
	{
		editor.Render_HierarchyDetails();
		return;
	}

	const KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern =
		Find_Pattern(editor.Get_Composition(), editor.Get_SelectedPatternId());

	// 판단 2. pattern의 멤버 strPatternId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pattern)
	{
		ImGui::TextDisabled("%s", editor.m_bSequenceWorkspace ? "No Sequence selected." : "No Pattern selected.");
		return;
	}

	const string patternId = pattern->strPatternId;

	if (!pattern->strLoadError.empty())
	{
		ImGui::TextWrapped("%s", pattern->strLoadError.c_str());
		ImGui::TextWrapped("Original pattern JSON is preserved. Repair the source and Reload, or delete this pattern.");

		if (ImGui::Button(
				editor.m_bSequenceWorkspace ? "Delete Invalid Sequence###Delete Invalid Pattern"
											: "Delete Invalid Pattern"))
		{
			editor.Request_PatternDelete(patternId);
		}

		return;
	}

	// 판단 3. 복수 선택과 Collider 단일 선택은 전용 상세가 선점한다. 이후 공통 입력으로 같은 frame에 중복 적용하지 않는다.
	if (editor.Render_TimelineSelectionDetails(*pattern) || editor.Render_ColliderGroupDetails(*pattern) ||
		editor.Render_EffectGroupDetails(*pattern) || editor.Render_SoundGroupDetails(*pattern))
	{
		return;
	}

	if (Render_SelectedCollider(editor, *pattern, editor.Get_SelectedPresentationOccurrenceId()))
	{
		return;
	}

	if (editor.Render_ParentNavigation(*pattern, patternId))
	{
		return;
	}

	if (editor.Render_PatternProperties(pattern, patternId))
	{
		return;
	}

	if (editor.Render_PatternReferenceControls(*pattern))
	{
		return;
	}

	if (editor.Read_SelectedBox(BOX_DETAIL_TRACK::PATTERN).Has_Box())
	{
		return;
	}

	if (editor.Read_SelectedBox(BOX_DETAIL_TRACK::PRESENTATION).Has_Box())
	{
		editor.Render_PresentationBoxDetails(*pattern);
		return;
	}

	if (editor.Read_SelectedBox(BOX_DETAIL_TRACK::WORLD).Has_Box())
	{
		editor.Render_WorldBoxDetails(*pattern);
		return;
	}

	if (editor.Read_SelectedBox(BOX_DETAIL_TRACK::SCENE_PROFILE).Has_Box())
	{
		editor.Render_SceneProfileBoxDetails(*pattern);
		return;
	}

	if (editor.Read_SelectedBox(BOX_DETAIL_TRACK::SUMMON).Has_Box())
	{
		editor.Render_SummonBoxDetails(*pattern);
		return;
	}

	if (editor.Read_SelectedBox(BOX_DETAIL_TRACK::LOGIC).Has_Box())
	{
		// Logic box 전용 상세를 그린다. Stage/Animation 선택으로 돌아가기 전에는 아래 입력을 함께 그리지 않는다.
		editor.Render_LogicBoxDetails(*pattern);
		return;
	}

	const auto* stage = editor.Render_StageProperties(pattern, patternId);

	if (nullptr == stage)
	{
		return;
	}

	editor.Render_AnimationProperties(pattern, stage, patternId);
}

// 상세 호출 순서: stable ID로 종류 확인 → 미적용 입력 동기화 → 위젯 표시 → 요청한 명령만 편집기에 제출한다.
bool CBoxDetailKoukuComposition::Render_SelectedCollider(
	CKoukuCompositionEditor& editor, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string& occurrenceId)
{
	const auto* box = Find_PresentationBox(pattern, occurrenceId);
	const auto* resource = box ? Find_PresentationResource(editor.Get_Composition(), box->strResourceId) : nullptr;

	if (!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER)
	{
		return false;
	}

	Bind_Collider(editor, pattern, *box);
	Render_Collider(editor, pattern, *box, *resource);

	return true;
}

void CBoxDetailKoukuComposition::Bind_Collider(
	const CKoukuCompositionEditor& editor,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box)
{
	const auto& occurrenceId = box.strOccurrenceId;
	auto& edit = m_PresentationEdit;

	if (edit.strOccurrenceId != occurrenceId)
	{
		edit = box;
	}

	const auto* linkedBox = Find_LogicBox(pattern, edit.Anchor.strLogicOccurrenceId);
	const auto* linkedLogic =
		nullptr == linkedBox ? nullptr : Find_Logic(editor.Get_Composition(), linkedBox->strLogicId);

	if (m_strPatternId != pattern.strPatternId || m_Collider.executionEditId != occurrenceId)
	{
		m_Collider.executionEditId = occurrenceId;
		m_Collider.executionType = nullptr == linkedLogic ? "DURATION" : linkedLogic->strLogicType;
		m_Collider.logicDefinitionId = nullptr == linkedLogic ? "" : linkedLogic->strLogicId;
		m_Collider.damageSettings = {};
		m_Collider.damageMode = false;
		m_Collider.detachDamage = linkedBox == nullptr;

		if (linkedLogic)
		{
			m_Collider.damageSettings.bRearmOnExit = linkedLogic->Contact.bRearmOnExit;
			m_Collider.damageSettings.bRepeatAfterKnockback = linkedLogic->Contact.bRepeatAfterKnockback;
			m_Collider.damageSettings.iRepeatIntervalMs = linkedLogic->Contact.iRepeatIntervalMs;
		}

		m_Collider.damageDirty = false;

		// 판단 1. linkedBox의 참조를 얻은 경우에만 멤버 OnSuccessLogicIds에 접근한다.
		if (nullptr != linkedBox)
		{
			for (const auto& id : linkedBox->OnSuccessLogicIds)
			{
				if (const auto* result = Find_Logic(editor.Get_Composition(), id);
					result &&
					(result->strOutcomeKind == "MAX_HP_PERCENT_DAMAGE" || result->strOutcomeKind == "FIXED_DAMAGE"))
				{
					m_Collider.damageSettings.iPercent =
						static_cast<int32_t>(result->Outcome.iPercent ? result->Outcome.iPercent : 10u);
					m_Collider.damageSettings.bFixedDamage = result->strOutcomeKind == "FIXED_DAMAGE";
					m_Collider.damageSettings.iDamageAmount =
						static_cast<int32_t>(result->Outcome.iDamageAmount ? result->Outcome.iDamageAmount : 500u);
					m_Collider.damageSettings.fPushRangeM = result->Push.fPushRangeM;
					m_Collider.damageSettings.iPushMs = result->Push.iPushMs;
					m_Collider.damageSettings.strPushDirection = result->Push.strPushDirection;
					m_Collider.damageSettings.bForcePush = result->Push.bForcePush;
					m_Collider.damageSettings.bPushCanLeaveArena = result->Push.bPushCanLeaveArena;
					m_Collider.damageSettings.bPushBallistic = result->Push.bPushBallistic;
					m_Collider.damageSettings.fPushHeightM = result->Push.fPushHeightM;
					m_Collider.damageSettings.fPushYawOffsetDegrees = result->Push.fPushYawOffsetDegrees;
					m_Collider.damageMode = linkedLogic && linkedLogic->strTriggerKind == "ENTER_AREA";
					break;
				}
			}
		}
	}

	if (!m_Collider.damageDirty)
	{
		if (const auto* contact = Find_Logic(editor.Get_Composition(), m_Collider.logicDefinitionId);
			contact && contact->strTriggerKind == "ENTER_AREA")
		{
			m_Collider.damageSettings.bRearmOnExit = contact->Contact.bRearmOnExit;
			m_Collider.damageSettings.bRepeatAfterKnockback = contact->Contact.bRepeatAfterKnockback;
			m_Collider.damageSettings.iRepeatIntervalMs = contact->Contact.iRepeatIntervalMs;
		}
	}

	m_strPatternId = pattern.strPatternId;
	m_iGeneration = editor.Get_DraftGeneration();
}

// 세대만 바뀌어도 이전 프레임의 Apply는 거부한다. 다음 프레임에서 입력을 이어 쓸 수 있는지는
// Commit이 교체 전후의 행·자원·연결된 구간·표시 결과를 검사해 결정한다. 문서 스냅샷은 저장하지 않는다.
bool CBoxDetailKoukuComposition::Has_SameColliderSource(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& previous, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& next) const
{
	const auto* oldPattern = Find_Pattern(previous, m_strPatternId);
	const auto* newPattern = Find_Pattern(next, m_strPatternId);

	if (!oldPattern || !newPattern)
	{
		return false;
	}

	const auto* oldBox = Find_PresentationBox(*oldPattern, m_Collider.executionEditId);
	const auto* newBox = Find_PresentationBox(*newPattern, m_Collider.executionEditId);

	// 판단 1. oldBox의 멤버 strResourceId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!oldBox || !newBox || oldBox->strResourceId != newBox->strResourceId)
	{
		return false;
	}

	// 별도 체크박스인 debugRender는 Apply 전의 크기·시간·피해를 보존한다. 동기화 시 flag만 새로 받는다.
	auto before = *oldBox;
	before.bDebugRender = newBox->bDebugRender;

	if (before != *newBox)
	{
		return false;
	}

	const auto* oldResource = Find_PresentationResource(previous, oldBox->strResourceId);
	const auto* newResource = Find_PresentationResource(next, newBox->strResourceId);

	if (!oldResource || !newResource || *oldResource != *newResource)
	{
		return false;
	}

	const auto sameLogic = [&](const string& id)
	{
		if (id.empty())
		{
			return true;
		}

		const auto* oldLogic = Find_Logic(previous, id);
		const auto* newLogic = Find_Logic(next, id);

		return oldLogic && newLogic && *oldLogic == *newLogic;
	};
	const auto sameWindow = [&](const string& id)
	{
		if (id.empty())
		{
			return true;
		}

		const auto* oldWindow = Find_LogicBox(*oldPattern, id);
		const auto* newWindow = Find_LogicBox(*newPattern, id);

		if (!oldWindow || !newWindow || *oldWindow != *newWindow || !sameLogic(oldWindow->strLogicId))
		{
			return false;
		}

		return std::all_of(oldWindow->OnSuccessLogicIds.begin(), oldWindow->OnSuccessLogicIds.end(), sameLogic);
	};

	return sameWindow(oldBox->Anchor.strLogicOccurrenceId) &&
		   (m_PresentationEdit.Anchor.strLogicOccurrenceId == oldBox->Anchor.strLogicOccurrenceId ||
			sameWindow(m_PresentationEdit.Anchor.strLogicOccurrenceId)) &&
		   sameLogic(m_Collider.logicDefinitionId) && sameLogic(m_Collider.logicValueDraftId);
}

void CBoxDetailKoukuComposition::Invalidate_ColliderBinding()
{
	m_Collider.executionEditId.clear();
	m_Collider.logicValueDraftId.clear();
	m_Collider.damageDirty = false;
}

// 위젯과 Duplicate가 같은 Apply를 호출한다. 성공·거부, 이력 단위와 연결 Logic 시간은 문서 명령이 결정한다.
bool CBoxDetailKoukuComposition::Apply_Collider(CKoukuCompositionEditor& editor, string& status)
{
	// 판단 1. 콜라이더 상세가 열려 있던 동안 패널·초안 세대·패턴 선택이 바뀌면 이전 입력이 다른 박스를 덮을 수 있다.
	// 현재 선택과 맞는 초안만 피해 또는 로직 편집 명령으로 전달한다.
	if (this != &editor.m_BoxDetailKouku || editor.Get_DraftGeneration() != m_iGeneration ||
		editor.Get_SelectedPatternId() != m_strPatternId ||
		editor.Get_SelectedPresentationOccurrenceId() != m_Collider.executionEditId ||
		m_PresentationEdit.strOccurrenceId != m_Collider.executionEditId || m_Collider.executionEditId.empty())
	{
		status = "The selected Collider changed. Select it again before applying.";
		return false;
	}

	const auto value = m_PresentationEdit;
	const auto patternId = m_strPatternId;

	if (m_Collider.damageMode)
	{
		return editor.Set_ColliderTriggerDamage(patternId, value, m_Collider.damageSettings, status);
	}

	if (m_Collider.detachDamage)
	{
		auto detached = value;
		detached.Anchor.strLogicOccurrenceId.clear();
		return editor.Set_PresentationBox(patternId, detached, status);
	}

	if (const auto* selected = Find_Logic(editor.Get_Composition(), m_Collider.logicDefinitionId))
	{
		auto values = m_Collider.logicValueDraftId == selected->strLogicId ? m_Collider.logicValueDraft : *selected;

		if (values.strTriggerKind == "ENTER_AREA" && m_Collider.damageDirty)
		{
			values.Contact.bRearmOnExit = m_Collider.damageSettings.bRearmOnExit;
			values.Contact.bRepeatAfterKnockback = m_Collider.damageSettings.bRepeatAfterKnockback;
			values.Contact.iRepeatIntervalMs = m_Collider.damageSettings.iRepeatIntervalMs;
		}

		return editor.Set_ColliderLogicValues(patternId, value, values, status);
	}

	return editor.Set_PresentationBox(patternId, value, status);
}

// 문서를 교체하는 명령 뒤에는 즉시 반환한다. 다음 프레임에 stable ID로 행과 정의를 다시 조회한다.
void CBoxDetailKoukuComposition::Render_Collider(
	CKoukuCompositionEditor& editor,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& selected,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& definition)
{
	const auto patternId = pattern.strPatternId;
	const auto occurrenceId = selected.strOccurrenceId;
	auto& edit = m_PresentationEdit;
	const auto vectorControl = [](const char* label, array<double, 3u>& values, float minimum, float maximum)
	{
		float v[3] = {float(values[0]), float(values[1]), float(values[2])};

		if (!ImGui::DragFloat3(label, v, .05f, minimum, maximum, "%.3f"))
		{
			return false;
		}

		for (size_t axis = 0; axis < 3; ++axis)
		{
			values[axis] = v[axis];
		}

		return true;
	};

	ImGui::TextWrapped("Collider: %s", definition.strDisplayName.c_str());

	const bool grouped = !selected.strSelectionGroupId.empty();

	if (grouped)
	{
		// 판단 1. ‘Back to Group’에 선택 입력이 들어온 프레임에만 editor.Select_PresentationBoxById을 호출한다.
		if (ImGui::Button("Back to Group##ColliderDetails"))
		{
			string status;
			(void)editor.Select_PresentationBoxById(patternId, occurrenceId, status);
			return;
		}

		ImGui::SameLine();
	}

	ImGui::BeginDisabled(!grouped);

	const bool ungroup =
		ImGui::Button(grouped ? "Ungroup Collider##ColliderDetails" : "Set Collider Group##ColliderDetails");

	ImGui::EndDisabled();

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (!grouped && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("Ctrl/Shift-click two or more Collider boxes, then Set Collider Group.");
	}

	if (ungroup)
	{
		string status;
		(void)editor.Set_ColliderSelectionGroup(patternId, {occurrenceId}, false, status);
		return;
	}

	ImGui::SameLine();

	if (ImGui::Button("Duplicate##ColliderDetails"))
	{
		string status;

		if (Apply_Collider(editor, status))
		{
			(void)Dispatch_CompositionEdit(
				COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION,
				{},
				{},
				[&](string& message)
				{
					return editor.Duplicate_TimelineSelection(patternId, {}, {occurrenceId}, message, true);
				},
				status);
		}

		return;
	}

	const char* sections[] = {"1. Lifetime", "2. Motion / shape", "3. Trigger", "4. Logic"};

	for (int i = 0; i < 4; ++i)
	{
		if (i % 2)
		{
			ImGui::SameLine();
		}

		if (ImGui::RadioButton(sections[i], m_Collider.detailSection == i))
		{
			m_Collider.detailSection = i;
		}
	}

	ImGui::SeparatorText("Collider values");
	int startMs = int(edit.iStartMs), lifetimeMs = int(edit.iDurationMs);

	if (ImGui::InputInt("Start ms", &startMs))
	{
		edit.iStartMs = uint32_t(std::clamp(startMs, 0, int(MAX_EDITOR_TIME_MS)));
	}

	if (ImGui::InputInt("Lifetime ms", &lifetimeMs))
	{
		edit.iDurationMs = uint32_t(std::clamp(lifetimeMs, 1, int(MAX_EDITOR_TIME_MS)));
	}

	ImGui::Text(
		"Active: %u to %llu ms",
		edit.iStartMs,
		static_cast<unsigned long long>(edit.iStartMs) + edit.iDurationMs);

	const bool movable = edit.ColliderMotion.strColliderMotion == "LINEAR";
	bool changed = vectorControl("Position offset (m)", edit.Transform.PositionOffset, -100000.f, 100000.f);
	changed |= vectorControl("Rotation (degrees)", edit.Transform.RotationDegrees, -36000.f, 36000.f);
	changed |= vectorControl("Scale / size", edit.Transform.Scale, .001f, 10000.f);
	ImGui::SeparatorText("Placement anchor");

	const auto beforeAnchor = edit;
	editor.Render_PresentationAnchor(pattern, edit, false);

	if (edit.Anchor.strAnchorKind != "MAP")
	{
		ImGui::Checkbox("Follow anchor", &edit.Anchor.bFollowBoss);
	}

	if (movable && (definition.Collider.strShape == "CYLINDER" || definition.Collider.strShape == "CIRCLE"))
	{
		ImGui::TextDisabled("Circular motion requires equal X/Z scale at both ends.");
	}

	changed |= beforeAnchor.Anchor.strAnchorKind != edit.Anchor.strAnchorKind ||
			   beforeAnchor.Anchor.bFollowBoss != edit.Anchor.bFollowBoss ||
			   beforeAnchor.Anchor.strBone != edit.Anchor.strBone ||
			   beforeAnchor.Anchor.strBoneTarget != edit.Anchor.strBoneTarget ||
			   beforeAnchor.Anchor.strBoneRotation != edit.Anchor.strBoneRotation ||
			   beforeAnchor.Anchor.strWorldId != edit.Anchor.strWorldId ||
			   beforeAnchor.Anchor.strWorldOccurrenceId != edit.Anchor.strWorldOccurrenceId ||
			   beforeAnchor.Anchor.iWorldEmissionIndex != edit.Anchor.iWorldEmissionIndex ||
			   beforeAnchor.Anchor.strWorldEffectTrackId != edit.Anchor.strWorldEffectTrackId;
	ImGui::BeginDisabled(!movable);
	changed |=
		vectorControl("End position offset (m)", edit.ColliderMotion.ColliderEndPositionOffset, -100000.f, 100000.f);
	changed |= vectorControl("End size (scale)", edit.ColliderMotion.ColliderEndScale, .001f, 10000.f);
	ImGui::EndDisabled();

	if (movable)
	{
		if (definition.Collider.strShape == "CYLINDER" || definition.Collider.strShape == "BOX")
		{
			if (ImGui::Button("Keep bottom fixed while growing"))
			{
				edit.ColliderMotion.ColliderEndPositionOffset = edit.Transform.PositionOffset;
				edit.ColliderMotion.ColliderEndPositionOffset[1] +=
					definition.Collider.HalfExtents[1] *
					(edit.ColliderMotion.ColliderEndScale[1] - edit.Transform.Scale[1]);
				changed = true;
			}
		}
	}

	if (changed)
	{
		Preview_Geometry(editor, patternId);
	}

	if ((edit.Transform.RotationDegrees[0] != 0.0 || edit.Transform.RotationDegrees[2] != 0.0) &&
		edit.Anchor.strBoneRotation != "BONE")
	{
		ImGui::TextWrapped("Server contact supports Y rotation, or a BONE frame projected after local rotation.");
	}

	if (!movable)
	{
		ImGui::TextDisabled("End position and size: choose Movable / growing in 2. Motion / shape.");
	}

	ImGui::Separator();

	switch (m_Collider.detailSection)
	{
	case 1:
		if (Render_Motion(editor, patternId, occurrenceId, definition))
		{
			return;
		}
		break;
	case 2:
		Render_ContactPolicy(editor);
		break;
	case 3:
		if (Render_LogicConnection(editor, pattern, selected, definition))
		{
			return;
		}
		break;
	}

	ImGui::Separator();

	if (ImGui::Button("Apply##ColliderDetails"))
	{
		string status;
		(void)Apply_Collider(editor, status);
		return;
	}

	ImGui::SameLine();

	if (ImGui::Button("Preview##ColliderDetails"))
	{
		editor.Queue_PresentationPreview(definition, &edit);
	}

	ImGui::SameLine();

	if (ImGui::Button("Revert##ColliderDetails"))
	{
		edit = selected;
		m_Collider.executionEditId.clear();
		Preview_Geometry(editor, patternId);
		return;
	}

	ImGui::SameLine();

	if (ImGui::Button("Delete##ColliderDetails"))
	{
		string status;
		(void)editor.Delete_PresentationBox(patternId, occurrenceId, status);
		return;
	}

	ImGui::TextWrapped("%s", editor.Get_Status().c_str());
}

// 기하 입력은 placement overlay를 먼저 보낸다. 시간과 Logic을 확정하는 Apply는 호출자가 따로 받는다.
void CBoxDetailKoukuComposition::Preview_Geometry(CKoukuCompositionEditor& editor, const string& patternId)
{
	string status;
	(void)editor.Request_PresentationGeometryPreview(patternId, m_PresentationEdit, status);
}

// Shape 또는 공유 치수 명령을 제출하면 현재 frame의 행 차용을 마쳐야 하므로 true를 돌려준다.
bool CBoxDetailKoukuComposition::Render_Motion(
	CKoukuCompositionEditor& editor,
	const string& patternId,
	const string& occurrenceId,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& definition)
{
	auto& edit = m_PresentationEdit;

	// 판단 1. ‘Shape’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Shape", definition.Collider.strShape.c_str()))
	{
		string selectedShape;

		for (const char* shape : {"BOX", "CIRCLE", "CYLINDER", "SECTOR", "REVERSE_SECTOR"})
		{
			if (ImGui::Selectable(shape, definition.Collider.strShape == shape) &&
				definition.Collider.strShape != shape)
			{
				selectedShape = shape;
			}
		}

		ImGui::EndCombo();

		if (!selectedShape.empty())
		{
			string status;
			(void)editor.Change_ColliderShape(patternId, occurrenceId, selectedShape, status);
			return true;
		}
	}

	int motion = edit.ColliderMotion.strColliderMotion == "LINEAR" ? 1 : 0;

	if (ImGui::Combo("Type", &motion, "Static\0Movable / growing\0"))
	{
		edit.ColliderMotion.strColliderMotion = motion ? "LINEAR" : "STATIC";

		if (motion)
		{
			edit.ColliderMotion.ColliderEndPositionOffset = edit.Transform.PositionOffset;
			edit.ColliderMotion.ColliderEndScale = edit.Transform.Scale;
		}

		Preview_Geometry(editor, patternId);
	}

	if (definition.Collider.strShape == "BOX")
	{
		float fullSize[3]{};

		for (size_t i = 0u; i < 3u; ++i)
		{
			fullSize[i] = static_cast<float>(2.0 * definition.Collider.HalfExtents[i] * edit.Transform.Scale[i]);
		}

		if (ImGui::DragFloat3("Width / height / depth (m)", fullSize, 0.05f, 0.01f, 10000.f))
		{
			for (size_t i = 0u; i < 3u; ++i)
			{
				edit.Transform.Scale[i] = fullSize[i] / (2.0 * definition.Collider.HalfExtents[i]);
			}

			Preview_Geometry(editor, patternId);
		}
	}
	else
	{
		if ((definition.Collider.strShape == "CIRCLE" || definition.Collider.strShape == "CYLINDER"))
		{
			float radius = static_cast<float>(
				definition.Collider.fRadiusM * (std::max)(edit.Transform.Scale[0], edit.Transform.Scale[2]));

			if (ImGui::DragFloat("Radius (m)", &radius, .05f, .01f, 10000.f))
			{
				edit.Transform.Scale[0] = edit.Transform.Scale[2] = radius / definition.Collider.fRadiusM;
				Preview_Geometry(editor, patternId);
			}
		}
		else
		{
			float axes[2] = {
				static_cast<float>(definition.Collider.fRadiusM * edit.Transform.Scale[0]),
				static_cast<float>(definition.Collider.fRadiusM * edit.Transform.Scale[2])};

			if (definition.Collider.fInnerRadiusM > 0.0)
			{
				if (ImGui::DragFloat("Outer radius (m)", &axes[0], .05f, .01f, 10000.f))
				{
					edit.Transform.Scale[0] = edit.Transform.Scale[2] = axes[0] / definition.Collider.fRadiusM;
					Preview_Geometry(editor, patternId);
				}
			}
			else if (ImGui::DragFloat2("Radius X / Z (m)", axes, .05f, .01f, 10000.f))
			{
				edit.Transform.Scale[0] = axes[0] / definition.Collider.fRadiusM;
				edit.Transform.Scale[2] = axes[1] / definition.Collider.fRadiusM;
				Preview_Geometry(editor, patternId);
			}

			float angle = static_cast<float>(definition.Collider.fHalfAngleDegrees * 2.0);

			if (ImGui::DragFloat(
					definition.Collider.strShape == "REVERSE_SECTOR" ? "Safe angle (degrees)"
																	 : "Sector angle (degrees)",
					&angle,
					.1f,
					definition.Collider.strShape == "REVERSE_SECTOR" ? 0.f : .002f,
					360.f))
			{
				const auto halfAngle =
					std::clamp(angle, definition.Collider.strShape == "REVERSE_SECTOR" ? 0.f : .002f, 360.f) * .5;
				string status;
				(void)editor.Set_SharedColliderBounds(
					definition.strResourceId,
					halfAngle,
					definition.Collider.fInnerRadiusM,
					status);
				return true;
			}

			if (definition.Collider.strShape == "REVERSE_SECTOR")
			{
				ImGui::TextDisabled(
					"Safe angle 0 = full ellipse; 360 = empty. X/Z scale changes each axis independently.");
			}
		}
	}

	if (definition.Collider.strShape == "CYLINDER")
	{
		float height = float(2.0 * definition.Collider.HalfExtents[1] * edit.Transform.Scale[1]);

		if (ImGui::DragFloat("Height (m)", &height, .05f, .001f, 10000.f))
		{
			edit.Transform.Scale[1] = height / (2.0 * definition.Collider.HalfExtents[1]);
			Preview_Geometry(editor, patternId);
		}
	}

	if (definition.Collider.strShape == "CIRCLE" || definition.Collider.strShape == "SECTOR")
	{
		float inner = static_cast<float>(definition.Collider.fInnerRadiusM * edit.Transform.Scale[0]);
		const float limit = static_cast<float>(definition.Collider.fRadiusM * edit.Transform.Scale[0] * .999);

		if (ImGui::DragFloat("Inner radius (m)##Collider", &inner, .01f, 0.f, limit))
		{
			const auto radius = std::clamp(inner, 0.f, limit) / edit.Transform.Scale[0];
			string status;
			(void)editor.Set_SharedColliderBounds(
				definition.strResourceId,
				definition.Collider.fHalfAngleDegrees,
				radius,
				status);
			return true;
		}

		ImGui::TextDisabled("Inner radius 0 fills the center. A hollow region requires equal X/Z scale.");
	}

	bool debugRender = edit.bDebugRender;

	if (ImGui::Checkbox("Debug Render", &debugRender))
	{
		string status;
		(void)editor.Set_PresentationBoxDebugRender(patternId, occurrenceId, debugRender, status);
		return true;
	}

	return false;
}

// Trigger 접촉의 반복 정책은 문서별 미적용 입력에만 기록한다.
void CBoxDetailKoukuComposition::Render_ContactPolicy(const CKoukuCompositionEditor& editor)
{
	auto& settings = m_Collider.damageSettings;
	const auto* selectedLogic = Find_Logic(editor.Get_Composition(), m_Collider.logicDefinitionId);
	const bool otherMechanic = !m_Collider.damageMode && selectedLogic && selectedLogic->strTriggerKind != "ENTER_AREA";

	if (otherMechanic)
	{
		ImGui::TextDisabled("Player contact requires ENTER_AREA.");
	}

	ImGui::BeginDisabled(otherMechanic);
	int repeat = settings.iRepeatIntervalMs ? 3 : settings.bRepeatAfterKnockback ? 2 : settings.bRearmOnExit ? 1 : 0;

	// 판단 1. ‘Player contact’의 값이 실제로 바뀐 경우에만 settings.bRearmOnExit에 repeat == 1 값을 저장한다.
	if (ImGui::Combo(
			"Player contact",
			&repeat,
			"Once per lifetime\0On exit and re-entry\0After knockback finishes\0Every interval while touching\0"))
	{
		settings.bRearmOnExit = repeat == 1;
		settings.bRepeatAfterKnockback = repeat == 2;
		settings.iRepeatIntervalMs = repeat == 3 ? 500u : 0u;

		if (repeat == 2 && settings.fPushRangeM == 0.0)
		{
			settings.fPushRangeM = 2.0;
			settings.iPushMs = 242u;
		}

		m_Collider.damageDirty = true;
	}

	if (repeat == 3)
	{
		int interval = int(settings.iRepeatIntervalMs);

		if (ImGui::InputInt("Tick interval ms", &interval, 10, 100))
		{
			settings.iRepeatIntervalMs = uint32_t(std::clamp(interval, 34, int(MAX_EDITOR_TIME_MS)));
			m_Collider.damageDirty = true;
		}
	}

	ImGui::EndDisabled();
}

// 공유 Logic 선택과 피해 입력을 표시한다. 즉시 실행한 편집 명령은 이 frame의 나머지 위젯을 건너뛴다.
bool CBoxDetailKoukuComposition::Render_LogicConnection(
	CKoukuCompositionEditor& editor,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& selected,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& definition)
{
	const auto patternId = pattern.strPatternId;
	auto& edit = m_PresentationEdit;
	const auto* linkedBox = Find_LogicBox(pattern, edit.Anchor.strLogicOccurrenceId);
	const auto* linkedLogic = linkedBox ? Find_Logic(editor.Get_Composition(), linkedBox->strLogicId) : nullptr;

	if (linkedBox)
	{
		const auto shared = std::count_if(
			pattern.PresentationOccurrences.begin(),
			pattern.PresentationOccurrences.end(),
			[&](const auto& row)
			{
				return row.Anchor.strLogicOccurrenceId == linkedBox->strOccurrenceId;
			});

		if (shared > 1)
		{
			ImGui::TextDisabled("Shared Colliders: %d", static_cast<int>(shared));
		}
	}

	int mode = m_Collider.damageMode ? 1 : m_Collider.detachDamage ? 0 : 2;

	// 판단 1. ‘Logic connection’의 값이 실제로 바뀐 경우에만 m_Collider.damageMode에 mode == 1 값을 저장한다.
	if (ImGui::Combo("Logic connection", &mode, "None (preview only)\0Damage / knockback\0Existing Logic / mechanic\0"))
	{
		m_Collider.damageMode = mode == 1;
		m_Collider.detachDamage = mode == 0;

		if (mode == 0)
		{
			edit.Anchor.strLogicOccurrenceId.clear();
			m_Collider.logicDefinitionId.clear();
		}

		if (mode == 2)
		{
			m_Collider.detachDamage = false;
			m_Collider.executionType = "TRIGGER";
		}

		m_Collider.damageDirty = true;
	}

	if (m_Collider.damageMode)
	{
		auto& damage = m_Collider.damageSettings;
		const auto previousDamage = damage;
		int damageType = damage.bFixedDamage ? 1 : 0;

		if (ImGui::Combo("Damage type", &damageType, "Max HP percent\0Fixed HP\0"))
		{
			damage.bFixedDamage = damageType == 1;
		}

		if (damage.bFixedDamage)
		{
			if (ImGui::InputInt("Damage (HP)", &damage.iDamageAmount, 50, 500))
			{
				damage.iDamageAmount = std::clamp(damage.iDamageAmount, 1, 1000000000);
			}
		}
		else if (ImGui::InputInt("Damage (% max HP)", &damage.iPercent))
		{
			damage.iPercent = std::clamp(damage.iPercent, 1, 100);
		}

		bool push = damage.fPushRangeM > 0.0 || damage.fPushHeightM > 0.0;

		if (ImGui::Checkbox("Knockback", &push))
		{
			damage.fPushRangeM = push ? 2.0 : 0.0;
			damage.iPushMs = push ? 500u : 0u;

			if (!push)
			{
				damage.strPushDirection = "AWAY_FROM_BOSS";
				damage.bRepeatAfterKnockback = false;
				damage.bForcePush = damage.bPushCanLeaveArena = damage.bPushBallistic = false;
				damage.fPushYawOffsetDegrees = damage.fPushHeightM = 0.0;
			}
		}

		if (push)
		{
			if (ImGui::Checkbox("Rise and fall", &damage.bPushBallistic))
			{
				damage.fPushHeightM = damage.bPushBallistic ? 2.0 : 0.0;

				if (!damage.bPushBallistic)
				{
					damage.fPushRangeM = std::clamp(damage.fPushRangeM, .01, 20.0);
				}

				damage.iPushMs = std::clamp(damage.iPushMs, 100u, 5000u);
			}

			float distance = float(damage.fPushRangeM);
			int duration = int(damage.iPushMs);

			if (ImGui::DragFloat(
					"Horizontal distance (m)",
					&distance,
					.05f,
					damage.bPushBallistic ? 0.f : .01f,
					damage.bPushBallistic ? 100.f : 20.f))
			{
				damage.fPushRangeM = distance;
			}

			if (ImGui::InputInt("Knockback lifetime ms", &duration, 10, 100))
			{
				damage.iPushMs = uint32_t(
					std::clamp(
						duration,
						damage.bPushBallistic ? 100 : 1,
						damage.bPushBallistic ? 5000 : int(MAX_EDITOR_TIME_MS)));
			}

			if (damage.bPushBallistic)
			{
				float height = float(damage.fPushHeightM);

				if (ImGui::DragFloat("Rise height (m)", &height, .05f, .01f, 100.f))
				{
					damage.fPushHeightM = height;
				}
			}

			int direction = damage.strPushDirection == "BOSS_FORWARD"        ? 1
							: damage.strPushDirection == "AWAY_FROM_CONTACT" ? 2
																			 : 0;

			if (ImGui::Combo("Direction", &direction, "Away from boss\0Boss forward\0Away from contact\0"))
			{
				damage.strPushDirection = direction == 1   ? "BOSS_FORWARD"
										  : direction == 2 ? "AWAY_FROM_CONTACT"
														   : "AWAY_FROM_BOSS";

				if (direction != 1)
				{
					damage.fPushYawOffsetDegrees = 0.0;
				}
			}

			if (direction == 1)
			{
				float yaw = float(damage.fPushYawOffsetDegrees);

				if (ImGui::SliderFloat("Direction offset (degrees)", &yaw, -360.f, 360.f))
				{
					damage.fPushYawOffsetDegrees = yaw;
				}
			}

			ImGui::Checkbox("Force knockback reaction", &damage.bForcePush);

			if (pattern.strGateId == "GATE1")
			{
				damage.bPushCanLeaveArena = false;
				ImGui::TextDisabled("Gate 1: landing stays inside the arena fence.");
			}
			else
			{
				ImGui::Checkbox("Allow arena-edge fall", &damage.bPushCanLeaveArena);
			}
		}

		// 판단 2. Apply 전에는 현재 임시 입력을 유지한다. 특히 knockback을 끌 때
		// 이전 repeat-after-knockback 정책을 다시 읽어 오지 않는다.
		// 허용 조건 1. 피해 방식과 고정량·백분율 중 하나라도 이전 입력과 다르면 피해 초안을 수정 상태로 표시한다.
		// 허용 조건 2. 밀침 거리·높이·시간·방향, 강제·장외·탄도·회전, 밀친 뒤 반복도 같은 초안에 속한다. 첫 차이에서 비교를
		// 마치며 저장은 Apply가 맡는다.
		if (damage.bFixedDamage != previousDamage.bFixedDamage ||
			damage.iDamageAmount != previousDamage.iDamageAmount || damage.iPercent != previousDamage.iPercent ||
			damage.fPushRangeM != previousDamage.fPushRangeM || damage.fPushHeightM != previousDamage.fPushHeightM ||
			damage.iPushMs != previousDamage.iPushMs || damage.strPushDirection != previousDamage.strPushDirection ||
			damage.bForcePush != previousDamage.bForcePush ||
			damage.bPushCanLeaveArena != previousDamage.bPushCanLeaveArena ||
			damage.bPushBallistic != previousDamage.bPushBallistic ||
			damage.fPushYawOffsetDegrees != previousDamage.fPushYawOffsetDegrees ||
			damage.bRepeatAfterKnockback != previousDamage.bRepeatAfterKnockback)
		{
			m_Collider.damageDirty = true;
		}
	}
	else if (!m_Collider.detachDamage)
	{
		if (ImGui::CollapsingHeader("Choose existing Logic / outcomes"))
		{
			if (ImGui::BeginCombo("Execution", m_Collider.executionType.c_str()))
			{
				for (const char* type : {"DURATION", "TRIGGER"})
				{
					if (ImGui::Selectable(type, m_Collider.executionType == type))
					{
						m_Collider.executionType = type;
						m_Collider.logicDefinitionId.clear();
						m_Collider.damageDirty = false;
					}
				}

				ImGui::EndCombo();
			}

			const auto compatibleWindowCount = std::count_if(
				pattern.LogicOccurrences.begin(),
				pattern.LogicOccurrences.end(),
				[&](const auto& window)
				{
					const auto* logic = Find_Logic(editor.Get_Composition(), window.strLogicId);

					return logic && logic->strLogicType == m_Collider.executionType &&
						   (Kouku_LogicAcceptsColliders(*logic) ||
							(logic->strLogicType == "TRIGGER" && logic->strTriggerKind.empty()));
				});

			if (ImGui::BeginCombo(
					"Shared Logic window",
					nullptr == linkedBox ? "(none)" : linkedBox->strOccurrenceId.c_str()))
			{
				if (ImGui::Selectable("(none)", edit.Anchor.strLogicOccurrenceId.empty()))
				{
					edit.Anchor.strLogicOccurrenceId.clear();
					m_Collider.logicDefinitionId.clear();
					m_Collider.damageDirty = false;
				}

				for (const auto& window : pattern.LogicOccurrences)
				{
					const auto* logic = Find_Logic(editor.Get_Composition(), window.strLogicId);
					const bool nameOnlyTrigger =
						logic && logic->strLogicType == "TRIGGER" && logic->strTriggerKind.empty();

					// 판단 3. logic의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
					if (nullptr == logic || logic->strLogicType != m_Collider.executionType ||
						(!Kouku_LogicAcceptsColliders(*logic) && !nameOnlyTrigger))
					{
						continue;
					}

					const auto label = logic->strDisplayName + (nameOnlyTrigger ? " (set Trigger kind)" : "") + " | " +
									   window.strOccurrenceId;

					if (ImGui::Selectable(label.c_str(), edit.Anchor.strLogicOccurrenceId == window.strOccurrenceId))
					{
						edit.Anchor.strLogicOccurrenceId = window.strOccurrenceId;
						m_Collider.logicDefinitionId = window.strLogicId;
						m_Collider.damageDirty = false;
						edit.iStartMs = window.iStartMs;
						edit.iDurationMs = window.iDurationMs;
					}
				}

				ImGui::EndCombo();
			}

			if (m_Collider.executionType == "TRIGGER" && compatibleWindowCount == 0)
			{
				ImGui::TextDisabled("No placed Trigger window.");
			}

			const auto* definitionLogic = Find_Logic(editor.Get_Composition(), m_Collider.logicDefinitionId);
			string definitionLabel = definitionLogic ? definitionLogic->strDisplayName : "(select Logic)";

			if (definitionLogic && definitionLogic->strLogicType == "TRIGGER" &&
				definitionLogic->strTriggerKind.empty())
			{
				definitionLabel += " (set Trigger kind)";
			}

			if (ImGui::BeginCombo("Logic definition", definitionLabel.c_str()))
			{
				for (const auto& logic : editor.Get_Composition().Logics)
				{
					const bool nameOnlyTrigger = logic.strLogicType == "TRIGGER" && logic.strTriggerKind.empty();

					if (logic.strLogicType != m_Collider.executionType ||
						(!Kouku_LogicAcceptsColliders(logic) && !nameOnlyTrigger))
					{
						continue;
					}

					const string label =
						logic.strDisplayName + (nameOnlyTrigger ? " (set Trigger kind)" : "") + "##" + logic.strLogicId;

					if (ImGui::Selectable(label.c_str(), m_Collider.logicDefinitionId == logic.strLogicId))
					{
						m_Collider.logicDefinitionId = logic.strLogicId;
						m_Collider.damageDirty = false;
					}
				}

				ImGui::EndCombo();
			}

			// 위쪽 선택 처리에서 같은 프레임에 정의가 바뀌었을 수 있어 다시 조회한다.
			definitionLogic = Find_Logic(editor.Get_Composition(), m_Collider.logicDefinitionId);

			if (definitionLogic && definitionLogic->strLogicType == "TRIGGER")
			{
				const auto definitionCopy = *definitionLogic;
				const auto pendingPresentation = edit;
				const auto generation = editor.Get_DraftGeneration();
				editor.Render_LogicDefinitionValues(definitionCopy, patternId, &pendingPresentation);

				// 하나의 Apply에서 정의, 시간 구간, Collider 연결을 함께 commit한다.
				if (generation != editor.Get_DraftGeneration())
				{
					return true;
				}

				m_PresentationEdit = pendingPresentation;
			}

			const auto* connectionLogic = definitionLogic;

			if (definitionLogic && definitionLogic->strLogicType == "TRIGGER" &&
				m_Collider.logicValueDraftId == definitionLogic->strLogicId)
			{
				connectionLogic = &m_Collider.logicValueDraft;
			}

			ImGui::BeginDisabled(!connectionLogic || !Kouku_LogicAcceptsColliders(*connectionLogic));

			if (ImGui::Button("Append / reuse Logic window"))
			{
				string status;
				const auto value = edit;
				(void)editor.Set_ColliderLogicValues(patternId, value, *connectionLogic, status);
				ImGui::EndDisabled();
				return true;
			}

			ImGui::EndDisabled();

			if (nullptr != linkedLogic && linkedLogic->strJudgementKind == "AREA_OVERLAP" &&
				ImGui::BeginCombo("Inside outcome##ColliderBox", linkedLogic->Judgement.strInsideOutcome.c_str()))
			{
				for (const char* outcome : {"SUCCESS", "FAIL"})
				{
					if (ImGui::Selectable(outcome, linkedLogic->Judgement.strInsideOutcome == outcome))
					{
						auto value = *linkedLogic;
						value.Judgement.strInsideOutcome = outcome;
						string status;
						(void)editor.Set_LogicDefinitionValues(value.strLogicId, value, status);
						ImGui::EndCombo();
						return true;
					}
				}

				ImGui::EndCombo();
			}

			if (!selected.Anchor.strLogicOccurrenceId.empty() &&
				editor.Render_LogicOutcomeSlots(patternId, selected.Anchor.strLogicOccurrenceId))
			{
				return true;
			}
		}
	}

	if (definition.Collider.strColliderKind == "ROULETTE_CARD_REGION")
	{
		char regionId[256]{};
		(void)Copy_Text(regionId, std::size(regionId), edit.Card.strRegionId);

		if (ImGui::InputText("Region ID", regionId, std::size(regionId)))
		{
			edit.Card.strRegionId = regionId;
		}

		if (ImGui::BeginCombo("Card symbol", edit.Card.strCardSymbol.c_str()))
		{
			for (const char* symbol : {"NONE", "HEART", "SPADE", "CLUB", "DIAMOND"})
			{
				if (ImGui::Selectable(symbol, edit.Card.strCardSymbol == symbol))
				{
					edit.Card.strCardSymbol = symbol;
				}
			}

			ImGui::EndCombo();
		}

		if (ImGui::BeginCombo("Card color", edit.Card.strCardColor.c_str()))
		{
			for (const char* color : {"NONE", "RED", "BLACK"})
			{
				if (ImGui::Selectable(color, edit.Card.strCardColor == color))
				{
					edit.Card.strCardColor = color;
				}
			}

			ImGui::EndCombo();
		}
	}

	return false;
}
NS_END
