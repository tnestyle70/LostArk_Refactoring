// Collider 그룹의 기하 preview와 Logic/Result 연결 편집을 담당한다. 드래그 overlay와 Apply할 입력을 분리해 무관한 편집을 확정하지 않는다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonActionWorkbench_Internal.h"

// 후보 값 복사, stable ID 조회, 시간/좌표 계산에 필요한 표준 타입이다.

#include "KoukuWorkbenchGameplayOperations.h"

using namespace Client::KoukuWorkbenchCollider;

using namespace Client::KoukuWorkbenchDetail;

NS_BEGIN(Client::KoukuWorkbenchCollider)
// 선택 그룹은 서로 다른 anchor를 보존하는 metadata다. 공통 중심의 기하 변환만
// 같은 MAP 또는 Boss/World anchor 좌표계를 요구하므로 Set Group/시간 이동에서는 검사하지 않는다.
bool Can_TransformColliderSelection(
	const vector<Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE>& boxes, string& outStatus)
{
	// 판단 1. boxes에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (boxes.empty())
	{
		return false;
	}

	// 판단 2. boxes의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& box : boxes)
	{
		// MAP은 시작 시각과 무관하게 identity basis다. BOSS/WORLD는 실제 소비자의
		// 동일 anchor/bone/follow/capture 시각을 요구하여 서로 다른 local offset을 섞지 않는다.
		const auto fixedMap = [](const auto& row)
		{
			return row.Anchor.strAnchorKind == "MAP" && !row.Anchor.bFollowBoss && row.Anchor.strBone.empty() &&
				   row.Anchor.strWorldId.empty() && row.Anchor.strWorldOccurrenceId.empty() &&
				   row.Anchor.strAnchorPresentationOccurrenceId.empty();
		};
		const bool sameMap = fixedMap(boxes.front()) && fixedMap(box);
		const bool sameAnchor = (box.Anchor.strAnchorKind == "BOSS" || box.Anchor.strAnchorKind == "WORLD") &&
								Same_ColliderGroupFrame(boxes.front(), box);

		if (!sameMap && !sameAnchor)
		{
			outStatus =
				"Group position and rotation require fixed MAP coordinates or the same Boss/Object anchor, bone and Follow setting; frozen anchors also need the same start time. Grouping and timeline movement remain available.";
			return false;
		}
	}

	return true;
}
NS_END

NS_BEGIN(Client)

// 그룹 UI와 Transform_SelectedColliders가 선택 ID를 실제 편집 배치로 해석할 때 사용한다.
// draft 행에 미저장 기하 overlay를 합친 사본을 모으고 각 배치의 소유권/값만 검증한다.
// 실패 때 outBoxes에는 앞서 모은 일부 사본이 남을 수 있으므로 호출자는 성공한 목록만 사용한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Transform_SelectedColliders
bool_t CKoukuSaydonActionWorkbench::Collect_ColliderPlacements(
	const string_view patternId,
	const vector<string>& occurrenceIds,
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE>& outBoxes,
	string& outStatus) const
{
	outBoxes.clear();

	const auto reject = [&](const char* reason)
	{
		outStatus = reason;
		return false;
	};
	const auto* pattern = Find_Pattern(m_DraftEditor.Read(), patternId);

	if (!pattern || !pattern->strLoadError.empty())
	{
		return reject("Select a valid Pattern before grouping Colliders.");
	}

	// set은 중복 ID를 한 번만 처리하기 위한 보조 자료다. outBoxes에는 입력 vector 순서대로 값 사본을 쌓아 기하 검증 후 일괄 사용한다.
	unordered_set<string> selected;

	// 판단 1. occurrenceIds에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
	for (const auto& id : occurrenceIds)
	{
		// 판단 1-1. selected의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (!selected.insert(id).second)
		{
			continue;
		}

		const auto* source = Find_PresentationBox(*pattern, id);
		const auto* resource =
			source ? Find_PresentationResource(m_DraftEditor.Read(), source->strResourceId) : nullptr;

		if (!source || !resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER)
		{
			return reject("Select only Collider boxes from this Pattern.");
		}

		auto box = *source;

		// 판단 1-2. m_StagedPresentationGeometry에서 id에 대응하는 항목을 찾기 위해 staged를 하나씩 대조한다.
		for (const auto& staged : m_StagedPresentationGeometry)
		{
			if (staged.strPatternId == patternId && staged.Occurrence.strOccurrenceId == id)
			{
				if (staged.Occurrence.strResourceId != source->strResourceId)
				{
					return reject("Collider placement identity changed. Reopen the selected group.");
				}

				Copy_PresentationPlacement(staged.Occurrence, box, true);
				break;
			}
		}

		if (!Valid_PresentationPlacement(*resource, box))
		{
			return reject("Correct or revert invalid Collider placement before grouping or moving the selection.");
		}

		outBoxes.push_back(std::move(box));
	}

	if (outBoxes.size() < 2u)
	{
		return reject("Select at least two Collider boxes.");
	}

	return true;
}

// Collider 그룹 버튼의 요청을 공통 그룹 편집으로 전달한다. Collider 기하/anchor 검증은
// Set_PresentationSelectionGroup이 이 종류를 보고 수행하며 이 래퍼는 별도 상태를 만들지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_ColliderGroupDetails
bool_t CKoukuSaydonActionWorkbench::Set_ColliderSelectionGroup(
	const string_view patternId, const vector<string>& occurrenceIds, const bool_t grouped, string& outStatus)
{
	return Set_PresentationSelectionGroup(
		patternId,
		occurrenceIds,
		KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER,
		grouped,
		outStatus);
}

// Collider 그룹 Detail의 중심 이동/Y 회전 입력을 선택된 모든 박스에 적용한다.
// 계산과 범위 검증을 사본에서 끝낸 뒤 history와 기하 overlay를 갱신하며 m_DraftEditor.Read() 교체는 하지 않는다.
// preview만 불가능한 경우에도 staged 값은 Save 대상으로 남기고 true와 상태 메시지를 돌려준다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_ColliderGroupDetails
bool_t CKoukuSaydonActionWorkbench::Transform_SelectedColliders(
	const array<double, 3u>& translation, const double yawDeltaDegrees, string& outStatus)
{
	const auto reject = [&](const char* reason)
	{
		outStatus = m_strStatus = reason;
		return false;
	};

	if (m_ePatternSelection != KOUKU_PATTERN_SELECTION::PATTERN ||
		m_TimelinePanel.selectionPatternId != m_strSelectedPatternId || !m_TimelinePanel.selectedStageIds.empty())
	{
		return reject("Select only Collider boxes from the current Pattern.");
	}

	if (!std::isfinite(yawDeltaDegrees) || std::abs(yawDeltaDegrees) > 36000.0 ||
		!std::all_of(
			translation.begin(),
			translation.end(),
			[](double value)
			{
				return std::isfinite(value);
			}))
	{
		return reject("Group translation and Y rotation must be finite and within the authoring range.");
	}

	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE> boxes;

	if (!Collect_ColliderPlacements(m_strSelectedPatternId, m_TimelinePanel.selectedOccurrenceIds, boxes, outStatus) ||
		!Can_TransformColliderSelection(boxes, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	array<double, 3u> center{};

	for (const auto& box : boxes)
	{
		if (yawDeltaDegrees != 0.0 &&
			(box.Transform.RotationDegrees[0] != 0.0 || box.Transform.RotationDegrees[2] != 0.0))
		{
			return reject(
				"Group Y rotation requires zero X/Z rotation on every Collider. Ungroup to correct those individual rotations.");
		}

		for (size_t axis = 0u; axis < 3u; ++axis)
		{
			center[axis] += box.Transform.PositionOffset[axis] / double(boxes.size());
		}
	}

	const double radians = yawDeltaDegrees * 3.14159265358979323846 / 180.0;
	const double cosine = std::cos(radians), sine = std::sin(radians);

	for (auto& box : boxes)
	{
		const double dx = box.Transform.PositionOffset[0] - center[0], dz = box.Transform.PositionOffset[2] - center[2];
		// DirectX 행 벡터의 Y축 회전이다. +Z 전방이 +X 쪽으로 회전한다.
		box.Transform.PositionOffset[0] = center[0] + cosine * dx + sine * dz + translation[0];
		box.Transform.PositionOffset[1] += translation[1];
		box.Transform.PositionOffset[2] = center[2] - sine * dx + cosine * dz + translation[2];

		if (box.ColliderMotion.strColliderMotion == "LINEAR")
		{
			const double endX = box.ColliderMotion.ColliderEndPositionOffset[0] - center[0],
						 endZ = box.ColliderMotion.ColliderEndPositionOffset[2] - center[2];

			box.ColliderMotion.ColliderEndPositionOffset[0] = center[0] + cosine * endX + sine * endZ + translation[0];
			box.ColliderMotion.ColliderEndPositionOffset[1] += translation[1];
			box.ColliderMotion.ColliderEndPositionOffset[2] = center[2] - sine * endX + cosine * endZ + translation[2];
		}

		box.Transform.RotationDegrees[1] += yawDeltaDegrees;

		if (!Valid_PresentationGeometry(box))
		{
			return reject(
				"Group transform exceeds a Collider's position or rotation range. The entire selection is unchanged.");
		}
	}

	const string patternId = m_strSelectedPatternId;

	// 묶음 전체를 먼저 검증한다. 드래그 중에는 작은 기하 overlay만 바꾸고,
	// Save에서 문서 사본에 합쳐 기존 Composition 검증/원자적 저장을 수행한다.
	Begin_EditHistory();

	// 판단 1. m_StagedPresentationGeometry에 넣을 값은 boxes의 각 항목에서 가져온다.
	for (const auto& box : boxes)
	{
		const auto staged = std::find_if(
			m_StagedPresentationGeometry.begin(),
			m_StagedPresentationGeometry.end(),
			[&](const auto& row)
			{
				return row.strPatternId == patternId && row.Occurrence.strOccurrenceId == box.strOccurrenceId;
			});
		KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST request{patternId, box};

		// 판단 1-1. m_StagedPresentationGeometry의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 m_StagedPresentationGeometry에
		// 결과를 추가한다.
		if (staged == m_StagedPresentationGeometry.end())
		{
			m_StagedPresentationGeometry.push_back(std::move(request));
		}
		else
		{
			*staged = std::move(request);
		}

		if (m_BoxDetailKouku.m_PresentationEdit.strOccurrenceId == box.strOccurrenceId)
		{
			Copy_PresentationPlacement(box, m_BoxDetailKouku.m_PresentationEdit, true);
		}
	}

	for (const auto& box : boxes)
	{
		if (!Request_PresentationGeometryPreview(patternId, box, outStatus))
		{
			outStatus = m_strStatus = "Group geometry is staged for Save; preview is unavailable: " + outStatus;
			return true;
		}
	}

	outStatus = m_strStatus =
		"Moved the Collider selection around its shared center. Timing and sizes are unchanged; Save keeps the geometry.";

	return true;
}

// Render_Details가 단일 박스 화면보다 먼저 호출한다. 반환 true는 이 선택의 Detail 처리를
// 그룹 화면이 맡았다는 뜻이며 변경 성공 여부가 아니다. commit/선택 변경 뒤에는 즉시 반환하여
// 입력 pattern에서 차용한 행을 다시 쓰지 않고 다음 프레임에 새 선택을 조회한다.
bool_t CKoukuSaydonActionWorkbench::Render_ColliderGroupDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	if (m_TimelinePanel.selectionPatternId != pattern.strPatternId ||
		m_TimelinePanel.selectedStageIds.size() + m_TimelinePanel.selectedOccurrenceIds.size() < 2u)
	{
		return false;
	}

	bool anyCollider = false, anyGroup = false, onlyColliders = m_TimelinePanel.selectedStageIds.empty();

	for (const auto& id : m_TimelinePanel.selectedOccurrenceIds)
	{
		const auto* box = Find_PresentationBox(pattern, id);
		const auto* resource = box ? Find_PresentationResource(m_DraftEditor.Read(), box->strResourceId) : nullptr;
		anyCollider |= resource && resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
		onlyColliders &= resource && resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
		anyGroup |= box && !box->strSelectionGroupId.empty();
	}

	if (!anyCollider)
	{
		return false;
	}

	ImGui::SeparatorText("Collider selection");
	ImGui::Text(
		"%zu boxes selected",
		m_TimelinePanel.selectedOccurrenceIds.size() + m_TimelinePanel.selectedStageIds.size());
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE> boxes;
	string reason;
	const bool valid =
		m_TimelinePanel.selectedStageIds.empty() &&
		Collect_ColliderPlacements(pattern.strPatternId, m_TimelinePanel.selectedOccurrenceIds, boxes, reason);

	if (!m_TimelinePanel.selectedStageIds.empty())
	{
		reason = "Select only Collider boxes to group or transform them.";
	}

	const bool sameGroup = valid && !boxes.front().strSelectionGroupId.empty() &&
						   std::all_of(
							   boxes.begin(),
							   boxes.end(),
							   [&](const auto& box)
							   {
								   return box.strSelectionGroupId == boxes.front().strSelectionGroupId;
							   });
	const string patternId = pattern.strPatternId;
	ImGui::BeginDisabled(!valid || sameGroup);

	const bool setGroup = ImGui::Button("Set Collider Group");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!anyGroup || !m_TimelinePanel.selectedStageIds.empty());

	const bool ungroup = ImGui::Button("Ungroup Collider");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!onlyColliders);

	const bool duplicate = ImGui::Button("Duplicate (same time)##ColliderGroup");
	ImGui::EndDisabled();

	if (duplicate)
	{
		string status;
		(void)Dispatch_CompositionEdit(
			COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION,
			{},
			{},
			[&](string& message)
			{
				return Duplicate_TimelineSelection(patternId, {}, m_TimelinePanel.selectedOccurrenceIds, message, true);
			},
			status);
		return true;
	}

	if (setGroup || ungroup)
	{
		string status;
		(void)Set_ColliderSelectionGroup(patternId, m_TimelinePanel.selectedOccurrenceIds, setGroup, status);
		return true;
	}

	if (onlyColliders && anyGroup)
	{
		ImGui::SeparatorText("Individual Colliders");
		size_t memberIndex = 0u;

		for (const auto& id : m_TimelinePanel.selectedOccurrenceIds)
		{
			const auto* member = Find_PresentationBox(pattern, id);
			const auto* definition =
				member ? Find_PresentationResource(m_DraftEditor.Read(), member->strResourceId) : nullptr;

			// 판단 1. member의 멤버 iStartMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!member || !definition || member->strSelectionGroupId.empty())
			{
				continue;
			}

			const string label = "Edit " + std::to_string(++memberIndex) + ": " + definition->strDisplayName + " (" +
								 std::to_string(member->iStartMs) + " ms)##" + id;

			if (ImGui::Selectable(label.c_str()))
			{
				string status;
				(void)Select_ColliderGroupMemberById(patternId, id, status);
				return true;
			}

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", id.c_str());
			}
		}
	}

	if (!valid)
	{
		ImGui::TextWrapped("%s", reason.c_str());
		return true;
	}

	if (sameGroup)
	{
		ImGui::TextDisabled("%s", boxes.front().strSelectionGroupId.c_str());
	}

	if (!Can_TransformColliderSelection(boxes, reason))
	{
		ImGui::TextWrapped("%s", reason.c_str());
		return true;
	}

	string selectionKey = patternId;
	vector<string> sortedIds = m_TimelinePanel.selectedOccurrenceIds;
	std::sort(sortedIds.begin(), sortedIds.end());

	for (const auto& id : sortedIds)
	{
		selectionKey += "\n" + id;
	}

	if (selectionKey != m_strColliderGroupSelection)
	{
		m_strColliderGroupSelection = std::move(selectionKey);
		m_fColliderGroupYaw = 0.f;
	}

	array<double, 3u> center{};

	for (const auto& box : boxes)
	{
		for (size_t axis = 0u; axis < 3u; ++axis)
		{
			center[axis] += box.Transform.PositionOffset[axis] / double(boxes.size());
		}
	}

	float position[3] = {float(center[0]), float(center[1]), float(center[2])};
	const bool fixedMap = boxes.front().Anchor.strAnchorKind == "MAP";
	const bool moved = ImGui::DragFloat3(
		fixedMap ? "Group position (world m)" : "Group center offset (m)",
		position,
		.05f,
		-100000.f,
		100000.f,
		"%.3f");
	float yaw = m_fColliderGroupYaw;
	const bool rotated = ImGui::DragFloat("Group Y rotation (degrees)", &yaw, .1f, -36000.f, 36000.f, "%.3f");
	ImGui::TextDisabled(
		fixedMap ? "Pivot: average of Collider centers in world coordinates. Rotation is relative to this selection."
				 : "Pivot: average of Collider offsets in the shared anchor. Rotation is relative to this selection.");

	if (moved || rotated)
	{
		array<double, 3u> translation{};

		if (moved)
		{
			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				translation[axis] = double(position[axis]) - center[axis];
			}
		}

		string status;

		if (Transform_SelectedColliders(translation, double(yaw) - m_fColliderGroupYaw, status))
		{
			m_fColliderGroupYaw = yaw;
		}
	}

	return true;
}

// 저장된 Logic ID로 연결을 요청하는 진입점이다. 정의가 없으면 상태만 알리고 연결을 유지한다.
// 정의를 찾은 뒤의 값/시간 구간/Collider 연결 검증과 commit은 Set_ColliderLogicValues에 모은다.
bool_t CKoukuSaydonActionWorkbench::Connect_ColliderLogic(
	const string& patternId,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence,
	const string& logicId,
	string& outStatus)
{
	const auto* logic = Find_Logic(m_DraftEditor.Read(), logicId);

	if (!logic)
	{
		outStatus = m_strStatus = "Selected Logic definition is unavailable; previous Collider preserved.";
		return false;
	}

	return Set_ColliderLogicValues(patternId, occurrence, *logic, outStatus);
}

// Collider Detail과 Render_LogicDefinitionValues의 Apply가 함께 사용하는 commit 경계다.
// 입력 occurrence와 정의 값을 후보 문서에 복사하고, 재사용/신규 Logic 구간 및 공유 시간 연결을 정한다.
// 검증 실패는 기존 draft와 미적용 입력을 유지하며, 성공한 뒤에만 Collider 편집 식별자와 dirty를 초기화한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Connect_ColliderLogic
bool_t CKoukuSaydonActionWorkbench::Set_ColliderLogicValues(
	const string_view patternId,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence,
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& values,
	string& outStatus)
{
	const auto reject = [&](const char* reason)
	{
		outStatus = m_strStatus = reason;
		return false;
	};
	const bool editedOpenDetail = m_BoxDetailKouku.m_Collider.executionEditId.empty() ||
								  m_BoxDetailKouku.m_Collider.executionEditId == occurrence.strOccurrenceId;
	auto candidate = m_DraftEditor.Read();
	auto* pattern = Find_Pattern(candidate, patternId);
	const auto definition = std::find_if(
		candidate.Logics.begin(),
		candidate.Logics.end(),
		[&](const auto& logic)
		{
			return logic.strLogicId == values.strLogicId;
		});
	const auto* resource = Find_PresentationResource(candidate, occurrence.strResourceId);

	if (!Has_Composition() || !pattern || !pattern->strLoadError.empty() || definition == candidate.Logics.end() ||
		!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER)
	{
		return reject("Select an existing Collider and Logic definition; previous draft preserved.");
	}

	const auto collider = std::find_if(
		pattern->PresentationOccurrences.begin(),
		pattern->PresentationOccurrences.end(),
		[&](const auto& row)
		{
			return row.strOccurrenceId == occurrence.strOccurrenceId && row.strResourceId == occurrence.strResourceId;
		});

	if (collider == pattern->PresentationOccurrences.end())
	{
		return reject("Collider identity changed; previous draft preserved.");
	}

	auto updated = values;
	updated.strLogicId = definition->strLogicId;
	updated.strDisplayName = definition->strDisplayName;
	updated.strLogicType = definition->strLogicType;

	if (!Kouku_LogicAcceptsColliders(updated))
	{
		return reject(
			"Collider connection needs a Duration or ENTER_AREA/OBJECT_CONTACT Trigger. Complete the Trigger settings before Apply; previous draft preserved.");
	}

	*definition = std::move(updated);

	// 명시적으로 고른 Shared 항목은 자신의 시계를 유지한다. 현재 연결이나 연결되지 않은
	// 단일 구간은 ID를 유지하면서 이 Collider의 시계를 사용한다.
	bool_t adoptColliderClock = false;
	auto window = pattern->LogicOccurrences.end();

	if (!occurrence.Anchor.strLogicOccurrenceId.empty())
	{
		window = std::find_if(
			pattern->LogicOccurrences.begin(),
			pattern->LogicOccurrences.end(),
			[&](const auto& row)
			{
				return row.strOccurrenceId == occurrence.Anchor.strLogicOccurrenceId;
			});

		if (window == pattern->LogicOccurrences.end())
		{
			return reject("Selected shared Logic window is unavailable; previous draft preserved.");
		}

		if (window->strLogicId != definition->strLogicId)
		{
			window = pattern->LogicOccurrences.end();
		}
	}

	if (window == pattern->LogicOccurrences.end())
	{
		for (auto row = pattern->LogicOccurrences.begin(); row != pattern->LogicOccurrences.end(); ++row)
		{
			if (row->strLogicId == definition->strLogicId && row->iStartMs == occurrence.iStartMs &&
				row->iDurationMs == occurrence.iDurationMs)
			{
				if (window != pattern->LogicOccurrences.end())
				{
					return reject(
						"Several Logic windows match this interval. Select the intended Shared Logic window; previous draft preserved.");
				}

				window = row;
			}
		}
	}

	if (window == pattern->LogicOccurrences.end())
	{
		for (auto row = pattern->LogicOccurrences.begin(); row != pattern->LogicOccurrences.end(); ++row)
		{
			if (row->strLogicId == definition->strLogicId && std::none_of(
																 pattern->PresentationOccurrences.begin(),
																 pattern->PresentationOccurrences.end(),
																 [&](const auto& other)
																 {
																	 return other.Anchor.strLogicOccurrenceId ==
																			row->strOccurrenceId;
																 }))
			{
				if (window != pattern->LogicOccurrences.end())
				{
					return reject(
						"Several unconnected Logic windows use this definition. Select the intended Shared Logic window; previous draft preserved.");
				}

				window = row;
				adoptColliderClock = true;
			}
		}
	}

	// 판단 1. pattern->LogicOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 created.strLogicId에
	// definition->strLogicId 값을 저장한다.
	if (window == pattern->LogicOccurrences.end())
	{
		if (pattern->iNextLogicOccurrenceOrdinal >= 1000000u)
		{
			return reject("Logic window IDs are exhausted; previous draft preserved.");
		}

		KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE created;
		created.strOccurrenceId =
			string(patternId) + ".logic." + std::to_string(pattern->iNextLogicOccurrenceOrdinal++);
		created.strLogicId = definition->strLogicId;
		created.iStartMs = occurrence.iStartMs;
		created.iDurationMs = occurrence.iDurationMs;
		pattern->LogicOccurrences.push_back(std::move(created));
		window = std::prev(pattern->LogicOccurrences.end());
	}

	if (adoptColliderClock || collider->Anchor.strLogicOccurrenceId == window->strOccurrenceId)
	{
		window->iStartMs = occurrence.iStartMs;
		window->iDurationMs = occurrence.iDurationMs;

		for (auto& other : pattern->PresentationOccurrences)
		{
			if (other.Anchor.strLogicOccurrenceId == window->strOccurrenceId)
			{
				other.iStartMs = occurrence.iStartMs;
				other.iDurationMs = occurrence.iDurationMs;
			}
		}
	}

	*collider = occurrence;
	collider->Anchor.strLogicOccurrenceId = window->strOccurrenceId;
	collider->iStartMs = window->iStartMs;
	collider->iDurationMs = window->iDurationMs;

	if (!Valid_GameplayColliderScale(*resource, *collider))
	{
		return reject(
			"Apply rejected: Collider scale must be finite and positive. Adjust Scale / size; pending edits and previous draft are preserved.");
	}

	Mark_Draft(candidate, *pattern);

	if (!Commit_Candidate(
			std::move(candidate),
			"Applied Collider values, Logic definition and window link together. Save keeps the connection.",
			outStatus))
	{
		return false;
	}

	if (editedOpenDetail)
	{
		m_BoxDetailKouku.Invalidate_ColliderBinding();
	}

	return true;
}

// Collider Detail의 Debug Render 체크박스가 표시 플래그 하나를 즉시 commit할 때 호출한다.
// 박스/resource ID를 다시 검증하고 실패하면 draft를 유지한다. 성공 후에도 다른 Detail 임시 입력은
// 복원하므로 크기나 시간 입력까지 이 체크박스 동작에 섞여 확정되지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_ColliderBoxDetails
bool_t CKoukuSaydonActionWorkbench::Set_PresentationBoxDebugRender(
	const string_view patternId, const string_view occurrenceId, const bool_t visible, string& outStatus)
{
	auto candidate = m_DraftEditor.Read();
	auto* pattern = Find_Pattern(candidate, patternId);

	// 판단 1. pattern의 멤버 PresentationOccurrences에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pattern || !pattern->strLoadError.empty())
	{
		outStatus = m_strStatus = "Collider debug target Pattern is unavailable.";
		return false;
	}

	const auto box = std::find_if(
		pattern->PresentationOccurrences.begin(),
		pattern->PresentationOccurrences.end(),
		[occurrenceId](const auto& row)
		{
			return row.strOccurrenceId == occurrenceId;
		});
	const auto* resource = box == pattern->PresentationOccurrences.end()
							   ? nullptr
							   : Find_PresentationResource(candidate, box->strResourceId);

	if (nullptr == resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER)
	{
		outStatus = m_strStatus = "Debug Render requires an existing Collider box.";
		return false;
	}

	auto pendingEdit = m_BoxDetailKouku.m_PresentationEdit;
	box->bDebugRender = visible;

	if (!Commit_Candidate(std::move(candidate), "Updated Collider Debug Render. Save keeps this flag.", outStatus))
	{
		return false;
	}

	// Synchronize_EditorFields는 commit된 행에서 입력을 다시 읽는다. 이 체크박스가
	// 미적용 크기/회전/시간까지 Apply하지 않게 해당 임시 입력을 복원한다.
	if (pendingEdit.strOccurrenceId == occurrenceId)
	{
		pendingEdit.bDebugRender = visible;
	}

	m_BoxDetailKouku.m_PresentationEdit = std::move(pendingEdit);

	return true;
}

// Collider Detail의 Damage Apply가 접촉 Trigger, 성공 Damage Result, 시간 구간과 박스를
// 하나의 후보로 구성하는 경계다. 기존 정의 자체를 덮어쓰지 않고 일치하는 정의를 재사용하거나 새로 만든다.
// ID/연결/피해 값 검증이 실패하면 후보를 버리며, 같은 구간을 공유한 Collider의 시간은 함께 맞춘다.
bool_t CKoukuSaydonActionWorkbench::Set_ColliderTriggerDamage(
	const string& patternId,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence,
	const KOUKU_COLLIDER_DAMAGE_SETTINGS& settings,
	string& outStatus)
{
	const auto percent = settings.bFixedDamage ? 0u : static_cast<uint32_t>(settings.iPercent);
	const auto amount = settings.bFixedDamage ? static_cast<uint32_t>(settings.iDamageAmount) : 0u;
	const string damageKind = settings.bFixedDamage ? "FIXED_DAMAGE" : "MAX_HP_PERCENT_DAMAGE";

	// 예외 1. 비율 피해는 1~100%, 고정 피해는 1~10억이어야 한다. 퇴장 후 재무장·밀친 뒤 반복·주기 반복을 함께
	// 쓰거나 주기가 34 ms~편집 상한 밖이면 거절한다.
	// 예외 2. 일반 밀침은 0~20 m, 탄도는 수평·높이 각각 0~100 m다. 이동량과 시간이 짝을 이뤄야 하며 탄도에는
	// 100~5000 ms가 필요하다.
	// 예외 3. 지정된 세 방향만 허용한다. 이동이 없는데 강제·장외·반복을 고르거나, 전방 밀침 이외에 각도 보정을 주거나,
	// 각도가 유한한 ±360도를 벗어나면 초안을 적용하지 않는다.
	if ((!settings.bFixedDamage && (settings.iPercent < 1 || settings.iPercent > 100)) ||
		(settings.bFixedDamage && (settings.iDamageAmount < 1 || settings.iDamageAmount > 1000000000)) ||
		(settings.bRearmOnExit && settings.bRepeatAfterKnockback) ||
		(settings.iRepeatIntervalMs &&
		 (settings.iRepeatIntervalMs < 34u || settings.iRepeatIntervalMs > MAX_EDITOR_TIME_MS ||
		  settings.bRearmOnExit || settings.bRepeatAfterKnockback)) ||
		!std::isfinite(settings.fPushHeightM) || settings.fPushHeightM < 0.0 || settings.fPushHeightM > 100.0 ||
		(settings.fPushHeightM > 0.0 && !settings.bPushBallistic) ||
		(settings.bRepeatAfterKnockback && (settings.fPushRangeM <= 0.0 && settings.fPushHeightM <= 0.0)) ||
		!std::isfinite(settings.fPushRangeM) || settings.fPushRangeM < 0.0 ||
		settings.fPushRangeM > (settings.bPushBallistic ? 100.0 : 20.0) || settings.iPushMs > MAX_EDITOR_TIME_MS ||
		((settings.fPushRangeM == 0.0 && settings.fPushHeightM == 0.0) != (settings.iPushMs == 0u)) ||
		(settings.strPushDirection != "AWAY_FROM_BOSS" && settings.strPushDirection != "BOSS_FORWARD" &&
		 settings.strPushDirection != "AWAY_FROM_CONTACT") ||
		(settings.strPushDirection != "AWAY_FROM_BOSS" &&
		 (settings.fPushRangeM <= 0.0 && settings.fPushHeightM <= 0.0)) ||
		((settings.bForcePush || settings.bPushCanLeaveArena) &&
		 (settings.fPushRangeM <= 0.0 && settings.fPushHeightM <= 0.0)) ||
		(settings.bPushBallistic && ((settings.fPushRangeM <= 0.0 && settings.fPushHeightM <= 0.0) ||
									 settings.iPushMs < 100u || settings.iPushMs > 5000u)) ||
		!std::isfinite(settings.fPushYawOffsetDegrees) || std::abs(settings.fPushYawOffsetDegrees) > 360.0 ||
		(settings.fPushYawOffsetDegrees != 0.0 && (settings.strPushDirection != "BOSS_FORWARD" ||
												   (settings.fPushRangeM <= 0.0 && settings.fPushHeightM <= 0.0))))
	{
		outStatus = m_strStatus = "Damage settings require bounded paired push values and one repeat policy.";
		return false;
	}

	const bool editedOpenDetail = m_BoxDetailKouku.m_Collider.executionEditId.empty() ||
								  m_BoxDetailKouku.m_Collider.executionEditId == occurrence.strOccurrenceId;
	auto candidate = m_DraftEditor.Read();
	auto* pattern = Find_Pattern(candidate, patternId);
	const auto* resource = Find_PresentationResource(candidate, occurrence.strResourceId);

	// 판단 2. pattern의 멤버 PresentationOccurrences에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Has_Composition() || nullptr == pattern || !pattern->strLoadError.empty() || nullptr == resource ||
		resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER || resource->Collider.strColliderKind != "GEOMETRY")
	{
		outStatus = m_strStatus = "Trigger damage requires a Geometry Collider and bounded damage values.";
		return false;
	}

	auto collider = std::find_if(
		pattern->PresentationOccurrences.begin(),
		pattern->PresentationOccurrences.end(),
		[&](const auto& row)
		{
			return row.strOccurrenceId == occurrence.strOccurrenceId && row.strResourceId == occurrence.strResourceId;
		});

	// 판단 3. pattern->PresentationOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (collider == pattern->PresentationOccurrences.end())
	{
		outStatus = m_strStatus = "Trigger Collider identity changed; previous draft preserved.";
		return false;
	}

	const auto oldWindowId = collider->Anchor.strLogicOccurrenceId;
	auto* linked = Find_LogicBox(*pattern, occurrence.Anchor.strLogicOccurrenceId);
	const auto* linkedLogic = nullptr == linked ? nullptr : Find_Logic(candidate, linked->strLogicId);

	if (!occurrence.Anchor.strLogicOccurrenceId.empty() && nullptr == linked)
	{
		outStatus = m_strStatus = "Selected Trigger window is unavailable.";
		return false;
	}

	const string contactRole = settings.fPushRangeM > 0.0 || settings.fPushHeightM > 0.0 ? "KNOCKBACK" : "DAMAGE";
	const auto isPlainContact = [](const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& row)
	{
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION expected;
		expected.strLogicId = row.strLogicId;
		expected.strDisplayName = row.strDisplayName;
		expected.strLogicType = "TRIGGER";
		expected.strTriggerKind = "ENTER_AREA";
		expected.Contact.strColliderDamageContactRole = row.Contact.strColliderDamageContactRole;
		expected.Contact.bRearmOnExit = row.Contact.bRearmOnExit;
		expected.Contact.bRepeatAfterKnockback = row.Contact.bRepeatAfterKnockback;
		expected.Contact.iRepeatIntervalMs = row.Contact.iRepeatIntervalMs;
		return row == expected;
	};
	const bool linkedContact =
		linkedLogic && linkedLogic->strLogicType == "TRIGGER" && linkedLogic->strTriggerKind == "ENTER_AREA";
	const bool replacePlainContact =
		linkedContact && isPlainContact(*linkedLogic) && linked->strHoldLogicOccurrenceId.empty() &&
		!linked->RoomPlayerArrival && linked->OnFailLogicIds.empty() && linked->OnTimeoutLogicIds.empty() &&
		std::all_of(
			linked->OnSuccessLogicIds.begin(),
			linked->OnSuccessLogicIds.end(),
			[&](const auto& id)
			{
				const auto* result = Find_Logic(candidate, id);

				return result && result->strLogicType == "RESULT" &&
					   (result->strOutcomeKind == "MAX_HP_PERCENT_DAMAGE" || result->strOutcomeKind == "FIXED_DAMAGE");
			});

	if (!linkedContact || replacePlainContact)
	{
		// 명시적 damage contact만 재사용한다. grab 이름이나 기본값 일치는 소유 관계의 근거가 아니다.
		auto logic = std::find_if(
			candidate.Logics.begin(),
			candidate.Logics.end(),
			[&](const auto& row)
			{
				return row.Contact.strColliderDamageContactRole == contactRole && isPlainContact(row) &&
					   row.Contact.bRearmOnExit == settings.bRearmOnExit &&
					   row.Contact.bRepeatAfterKnockback == settings.bRepeatAfterKnockback &&
					   row.Contact.iRepeatIntervalMs == settings.iRepeatIntervalMs;
			});

		if (logic == candidate.Logics.end())
		{
			if (candidate.iNextLogicOrdinal >= 1000000u)
			{
				outStatus = m_strStatus = "Logic IDs are exhausted.";
				return false;
			}

			KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION created;
			created.strLogicId = "koukusaydon.g1.logic." + std::to_string(candidate.iNextLogicOrdinal++);
			created.strDisplayName =
				contactRole == "KNOCKBACK"
					? "\xED\x8A\xB8\xEB\xA6\xAC\xEA\xB1\xB0\x5F\xEB\x8C\x80\xEB\xAF\xB8\xEC\xA7\x80\x5F\xEB\x84\x89\xEB\xB0\xB1"
					: "\xED\x8A\xB8\xEB\xA6\xAC\xEA\xB1\xB0\x5F\xEB\x8C\x80\xEB\xAF\xB8\xEC\xA7\x80";
			created.strLogicType = "TRIGGER";
			created.strTriggerKind = "ENTER_AREA";
			created.Contact.strColliderDamageContactRole = contactRole;
			created.Contact.bRearmOnExit = settings.bRearmOnExit;
			created.Contact.bRepeatAfterKnockback = settings.bRepeatAfterKnockback;
			created.Contact.iRepeatIntervalMs = settings.iRepeatIntervalMs;
			candidate.Logics.push_back(std::move(created));
			logic = std::prev(candidate.Logics.end());
		}

		if (replacePlainContact)
		{
			linked->strLogicId = logic->strLogicId;
		}
		else
		{
			if (pattern->iNextLogicOccurrenceOrdinal >= 1000000u)
			{
				outStatus = m_strStatus = "Logic window IDs are exhausted.";
				return false;
			}

			KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE window;
			window.strOccurrenceId = patternId + ".logic." + std::to_string(pattern->iNextLogicOccurrenceOrdinal++);
			window.strLogicId = logic->strLogicId;
			pattern->LogicOccurrences.push_back(std::move(window));
			linked = &pattern->LogicOccurrences.back();
		}
	}

	// 이 박스 편집이 공유 Trigger 정의를 변경하지 않도록 분리한다.
	const auto* currentTrigger = Find_Logic(candidate, linked->strLogicId);

	// 판단 4. currentTrigger의 멤버 Contact에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!currentTrigger)
	{
		outStatus = m_strStatus = "Damage Trigger is missing.";
		return false;
	}

	if (currentTrigger->Contact.bRearmOnExit != settings.bRearmOnExit ||
		currentTrigger->Contact.bRepeatAfterKnockback != settings.bRepeatAfterKnockback ||
		currentTrigger->Contact.iRepeatIntervalMs != settings.iRepeatIntervalMs)
	{
		if (candidate.iNextLogicOrdinal >= 1000000u)
		{
			outStatus = m_strStatus = "Logic IDs are exhausted.";
			return false;
		}

		auto changed = *currentTrigger;
		changed.strLogicId = "koukusaydon.g1.logic." + std::to_string(candidate.iNextLogicOrdinal++);
		changed.strDisplayName = resource->strDisplayName + " Damage contact";
		changed.Contact.bRearmOnExit = settings.bRearmOnExit;
		changed.Contact.bRepeatAfterKnockback = settings.bRepeatAfterKnockback;
		changed.Contact.iRepeatIntervalMs = settings.iRepeatIntervalMs;
		linked->strLogicId = changed.strLogicId;
		candidate.Logics.push_back(std::move(changed));
	}

	const auto windowId = linked->strOccurrenceId;
	auto damageSlot = linked->OnSuccessLogicIds.end();

	for (auto slot = linked->OnSuccessLogicIds.begin(); slot != linked->OnSuccessLogicIds.end(); ++slot)
	{
		const auto* result = Find_Logic(candidate, *slot);

		if (nullptr == result ||
			(result->strOutcomeKind != "MAX_HP_PERCENT_DAMAGE" && result->strOutcomeKind != "FIXED_DAMAGE"))
		{
			continue;
		}

		if (damageSlot != linked->OnSuccessLogicIds.end())
		{
			outStatus = m_strStatus =
				"Trigger has several damage Results; choose one in Success before editing damage.";
			return false;
		}

		damageSlot = slot;
	}

	if (damageSlot == linked->OnSuccessLogicIds.end() && linked->OnSuccessLogicIds.size() >= 4u)
	{
		outStatus = m_strStatus = "Success already has four Results; remove one before adding damage.";
		return false;
	}

	auto damage = std::find_if(
		candidate.Logics.begin(),
		candidate.Logics.end(),
		[&](const auto& row)
		{
			KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION desired;
			desired.strLogicId = row.strLogicId;
			desired.strDisplayName = row.strDisplayName;
			desired.strLogicType = "RESULT";
			desired.strOutcomeKind = damageKind;
			desired.Outcome.iPercent = percent;
			desired.Outcome.iDamageAmount = amount;
			desired.Push.fPushRangeM = settings.fPushRangeM;
			desired.Push.iPushMs = settings.iPushMs;
			desired.Push.strPushDirection = settings.strPushDirection;
			desired.Push.bForcePush = settings.bForcePush;
			desired.Push.bPushCanLeaveArena = settings.bPushCanLeaveArena;
			desired.Push.bPushBallistic = settings.bPushBallistic;
			desired.Push.fPushHeightM = settings.fPushHeightM;
			desired.Push.fPushYawOffsetDegrees = settings.fPushYawOffsetDegrees;
			return row == desired;
		});

	if (damage == candidate.Logics.end())
	{
		if (candidate.iNextLogicOrdinal >= 1000000u)
		{
			outStatus = m_strStatus = "Logic IDs are exhausted.";
			return false;
		}

		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION result;
		result.strLogicId = "koukusaydon.g1.logic." + std::to_string(candidate.iNextLogicOrdinal++);
		result.strDisplayName = resource->strDisplayName + " Damage " +
								std::to_string(settings.bFixedDamage ? amount : percent) +
								(settings.bFixedDamage ? " HP" : "% max HP");
		result.strLogicType = "RESULT";
		result.strOutcomeKind = damageKind;
		result.Outcome.iPercent = percent;
		result.Outcome.iDamageAmount = amount;
		result.Push.fPushRangeM = settings.fPushRangeM;
		result.Push.iPushMs = settings.iPushMs;
		result.Push.strPushDirection = settings.strPushDirection;
		result.Push.bForcePush = settings.bForcePush;
		result.Push.bPushCanLeaveArena = settings.bPushCanLeaveArena;
		result.Push.bPushBallistic = settings.bPushBallistic;
		result.Push.fPushHeightM = settings.fPushHeightM;
		result.Push.fPushYawOffsetDegrees = settings.fPushYawOffsetDegrees;
		candidate.Logics.push_back(std::move(result));
		damage = std::prev(candidate.Logics.end());
	}

	// 다른 구간이 쓰는 Result를 바꾸지 않고 이 구간의 연결을 교체한다.
	if (damageSlot == linked->OnSuccessLogicIds.end())
	{
		linked->OnSuccessLogicIds.push_back(damage->strLogicId);
	}
	else
	{
		*damageSlot = damage->strLogicId;
	}

	linked->iStartMs = occurrence.iStartMs;
	linked->iDurationMs = occurrence.iDurationMs;
	*collider = occurrence;
	collider->Anchor.strLogicOccurrenceId = windowId;

	if (!Valid_GameplayColliderScale(*resource, *collider))
	{
		outStatus = m_strStatus =
			"Apply rejected: Collider scale must be finite and positive. Adjust Scale / size; pending edits and previous draft are preserved.";
		return false;
	}

	for (auto& other : pattern->PresentationOccurrences)
	{
		if (other.Anchor.strLogicOccurrenceId == windowId)
		{
			other.iStartMs = occurrence.iStartMs;
			other.iDurationMs = occurrence.iDurationMs;
		}
	}

	if (!oldWindowId.empty() && oldWindowId != windowId &&
		std::none_of(
			pattern->PresentationOccurrences.begin(),
			pattern->PresentationOccurrences.end(),
			[&](const auto& row)
			{
				return row.Anchor.strLogicOccurrenceId == oldWindowId;
			}))
	{
		const auto* old = Find_LogicBox(*pattern, oldWindowId);
		const auto* oldLogic = nullptr == old ? nullptr : Find_Logic(candidate, old->strLogicId);

		if (nullptr != oldLogic && oldLogic->strJudgementKind == "AREA_OVERLAP")
		{
			std::erase_if(
				pattern->LogicOccurrences,
				[&](const auto& row)
				{
					return row.strOccurrenceId == oldWindowId;
				});
		}
	}

	Mark_Draft(candidate, *pattern);

	if (!Commit_Candidate(
			std::move(candidate),
			"Saved Trigger geometry, ENTER_AREA window and damage Result.",
			outStatus))
	{
		return false;
	}

	if (editedOpenDetail)
	{
		m_BoxDetailKouku.Invalidate_ColliderBinding();
	}

	return true;
}

// Shape를 바꾸는 박스만 새 정의를 받는다. ID 발급과 참조 교체를 같은 Undo 단위로 묶는다.
bool CKoukuCompositionEditor::Change_ColliderShape(
	const string& patternId, const string& occurrenceId, const string& shape, string& status)
{
	auto candidate = m_DraftEditor.Read();
	auto* owner = Find_Pattern(candidate, patternId);

	// 판단 1. owner의 멤버 PresentationOccurrences에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!owner)
	{
		status = m_strStatus = "Collider pattern is unavailable.";
		return false;
	}

	auto row = std::find_if(
		owner->PresentationOccurrences.begin(),
		owner->PresentationOccurrences.end(),
		[&](const auto& item)
		{
			return item.strOccurrenceId == occurrenceId;
		});
	const auto* resource = row == owner->PresentationOccurrences.end()
							   ? nullptr
							   : Find_PresentationResource(candidate, row->strResourceId);

	if (!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER ||
		candidate.iNextPresentationResourceOrdinal >= 1000000u)
	{
		status = m_strStatus = "Collider resource is unavailable or its IDs are exhausted.";
		return false;
	}

	auto dedicated = *resource;
	dedicated.strResourceId =
		"koukusaydon.g1.presentation." + std::to_string(candidate.iNextPresentationResourceOrdinal++);
	dedicated.Collider.strShape = shape;

	if (shape == "BOX" || shape == "CYLINDER" || shape == "REVERSE_SECTOR")
	{
		dedicated.Collider.fInnerRadiusM = 0.0;
	}

	row->strResourceId = dedicated.strResourceId;

	auto pending = m_BoxDetailKouku.m_PresentationEdit;
	pending.strResourceId = dedicated.strResourceId;
	candidate.PresentationResources.push_back(std::move(dedicated));
	Mark_Draft(candidate, *owner);

	if (!Commit_Candidate(std::move(candidate), "Changed this Collider shape. Other boxes keep their shape.", status))
	{
		return false;
	}

	m_BoxDetailKouku.m_PresentationEdit = std::move(pending);

	return true;
}

bool CKoukuCompositionEditor::Set_SharedColliderBounds(
	const string& resourceId, const double halfAngleDegrees, const double innerRadiusM, string& status)
{
	// 판단 1. 부채꼴 각도·안쪽 반경은 공유 정의의 값이다. 같은 정의를 참조하는 패턴을 모두 표시하고 한 번만 확정한다.
	auto candidate = m_DraftEditor.Read();
	auto item = std::find_if(
		candidate.PresentationResources.begin(),
		candidate.PresentationResources.end(),
		[&](const auto& row)
		{
			return row.strResourceId == resourceId;
		});

	if (item == candidate.PresentationResources.end() || item->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER)
	{
		status = m_strStatus = "Shared Collider resource is unavailable.";
		return false;
	}

	item->Collider.fHalfAngleDegrees = halfAngleDegrees;
	item->Collider.fInnerRadiusM = innerRadiusM;

	for (auto& pattern : candidate.Patterns)
	{
		if (std::any_of(
				pattern.PresentationOccurrences.begin(),
				pattern.PresentationOccurrences.end(),
				[&](const auto& row)
				{
					return row.strResourceId == resourceId;
				}))
		{
			Mark_Draft(candidate, pattern);
		}
	}

	auto pending = m_BoxDetailKouku.m_PresentationEdit;

	if (!Commit_Candidate(std::move(candidate), "Updated shared Collider dimensions.", status))
	{
		return false;
	}

	m_BoxDetailKouku.m_PresentationEdit = std::move(pending);

	return true;
}
NS_END
