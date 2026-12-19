#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "imgui.h"
#include "Effect_ManualParticleAuthoring.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Loading_EffectCatalog.h"
#include "Effect_DocumentRenderer.h"
#include "EffectResourceCatalog.h"
#include "Effect_MaterialTemplate.h"
#include "Effect_Object.h"
#include "Effect_Playback.h"
#include "Effect_RuntimeAuthority.h"
#include "Effect_ThumbnailCache.h"
#include "Effect_VisualProgramCorpus.h"
#include "GameInstance.h"
#include "Logic_DimensionMaster.h"
#include "Logic_LanceMaster.h"
#include "MapEffectPlayer.h"
#include "Model.h"
#include "Transform.h"
#include "EffectAuthoringSequencer.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

struct CEffect_Tool::ATTACHMENT_GROUP_EDIT final
{
	unordered_map<string_view, const EFFECT_ELEMENT_DESC*>& elementsById;
	string& movedGroup;
	string& rotatedGroup;
	string& editedAnchor;
	string& rotatedElement;
	string& retimedGroup;
	vector<string>& duplicateGroup;
	float& groupStart;
	float3_t& translation;
	float3_t& rotationDegrees;
	float3_t& anchorPosition;
	float3_t& anchorRotation;
	float3_t& rotationPivot;
};

void CEffect_Tool::Render_AttachmentGroupControls(
	const ATTACHMENT_GROUP_EDIT& State, const EffectToolDetail::ATTACHMENT_ELEMENT_GROUP& group)
{
	auto& [elementsById, movedGroup, rotatedGroup, editedAnchor, rotatedElement, retimedGroup, duplicateGroup, groupStart, translation, rotationDegrees, anchorPosition, anchorRotation, rotationPivot] =
		State;

	// Socket values change while dragging; keep the widget identity stable.
	ImGui::PushID(group.elementIds.front().c_str());
	bool selected = true;

	for (const auto& id : group.elementIds)
	{
		if (!(m_MarkedElementIds.contains(id)))
		{
			selected = false;
			break;
		}
	}

	const auto* first = elementsById.at(group.elementIds.front());
	const string label = (group.manual ? ManualGroup_Label(first->strGroupId) : "Socket / source transform") + " (" +
						 std::to_string(group.elementIds.size()) + " Elements)";
	const bool opened =
		ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow | (selected ? ImGuiTreeNodeFlags_Selected : 0));

	if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
	{
		m_MarkedElementIds = set<string, std::less<>>(group.elementIds.begin(), group.elementIds.end());
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_bActiveDocumentDrawable || !m_Sequencer.pSequencer);

	// 판단 1. ‘Play Group’에 선택 입력이 들어온 프레임에만 Try_PreviewElementsTimeline을 호출한다.
	if (ImGui::SmallButton("Play Group"))
	{
		(void)Try_PreviewElementsTimeline(group.elementIds, true);
	}

	ImGui::EndDisabled();

	if (group.manual)
	{
		ImGui::SameLine();
		ImGui::BeginDisabled(Has_UnappliedDetailDraft());

		if (ImGui::SmallButton("Duplicate Group"))
		{
			duplicateGroup = group.elementIds;
		}

		ImGui::EndDisabled();
	}

	if (opened)
	{
		if (group.manual)
		{
			ImGui::BeginDisabled(Has_UnappliedDetailDraft());

			auto start = group.startSeconds;

			if (ImGui::DragFloat("Start (s)", &start, .01f, 0.f, 600.f, "%.3f"))
			{
				retimedGroup = group.key;
				groupStart = start;
			}

			ImGui::EndDisabled();
		}

		if (group.anchorEditable)
		{
			ImGui::BeginDisabled(Has_UnappliedDetailDraft());

			auto position = group.anchorPosition, rotation = group.anchorRotationDegrees;
			const bool moved =
				ImGui::DragFloat3("Anchor Position (bone-local m)", &position.x, .01f, -100000.f, 100000.f, "%.3f");
			const bool rotated =
				ImGui::DragFloat3("Anchor Rotation (deg)", &rotation.x, .25f, -36000.f, 36000.f, "%.2f");

			if (moved || rotated)
			{
				editedAnchor = group.key;
				anchorPosition = position;
				anchorRotation = rotation;
			}

			ImGui::TextWrapped(
				"Anchor Rotation turns this group at its socket origin, including source tracks and native particle motion. Element offsets stay unchanged.");
			ImGui::EndDisabled();
		}

		ImGui::BeginDisabled(!group.editable || Has_UnappliedDetailDraft());

		auto center = group.center;

		if (ImGui::DragFloat3(
				group.rootLocal ? "Group Center (effect-local m)" : "Group Center (anchor-local m)",
				&center.x,
				.01f,
				-100000.f,
				100000.f,
				"%.3f"))
		{
			movedGroup = group.key;
			translation = float3_t(center.x - group.center.x, center.y - group.center.y, center.z - group.center.z);
		}

		ImGui::EndDisabled();
		ImGui::BeginDisabled(Has_UnappliedDetailDraft());
		auto& edit = m_GroupRotationEdits[m_ActiveDocument->strEffectAssetId + ":" + group.elementIds.front()];

		if (!edit.elementId.empty() &&
			std::find(group.elementIds.begin(), group.elementIds.end(), edit.elementId) == group.elementIds.end())
		{
			edit.elementId.clear();
		}

		if (ImGui::BeginCombo("Rotation target", edit.elementId.empty() ? "Whole group" : edit.elementId.c_str()))
		{
			if (ImGui::Selectable("Whole group", edit.elementId.empty()))
			{
				edit.elementId.clear();
			}

			for (const auto& id : group.elementIds)
			{
				if (ImGui::Selectable(id.c_str(), edit.elementId == id))
				{
					edit.elementId = id;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::Combo("Rotation pivot", &edit.pivotMode, "Group center\0Anchor origin\0Custom point\0Element origin\0");

		if (edit.pivotMode == 2)
		{
			ImGui::InputFloat3("Pivot (anchor-local m)", &edit.customPivot.x, "%.3f");
		}

		float3_t pivot = edit.pivotMode == 0 || (edit.pivotMode == 3 && edit.elementId.empty()) ? group.center
						 : edit.pivotMode == 1                                                  ? float3_t{}
																								: edit.customPivot;
		auto angles = group.rotationDegrees;

		if (!edit.elementId.empty())
		{
			const auto* target = elementsById.at(edit.elementId);
			angles = target->Detail.Transform.vRotationDegrees;

			if (edit.pivotMode == 3)
			{
				pivot = target->Detail.Transform.vPosition;
			}
		}

		const auto targetGroups = edit.elementId.empty()
									  ? vector<ATTACHMENT_ELEMENT_GROUP>{}
									  : Build_AttachmentElementGroups(*m_ActiveDocument, edit.elementId);
		const bool canUseCenter =
			group.editable || (edit.pivotMode != 0 && (edit.pivotMode != 3 || !edit.elementId.empty()));
		const bool targetCanRotate = edit.elementId.empty()
										 ? group.rotationEditable
										 : !targetGroups.empty() && targetGroups.front().rotationEditable;
		const bool canRotate = canUseCenter && targetCanRotate;
		ImGui::BeginDisabled(!canRotate);

		if (ImGui::DragFloat3("Rotation about pivot (deg)", &angles.x, .25f, -36000.f, 36000.f, "%.2f"))
		{
			rotatedGroup = group.key;
			rotatedElement = edit.elementId;
			rotationDegrees = angles;
			rotationPivot = pivot;
		}

		ImGui::EndDisabled();
		ImGui::EndDisabled();

		if (!canUseCenter)
		{
			ImGui::TextWrapped(
				"Group center is unavailable across distinct transform owners. Choose Anchor origin, Custom point or Element origin.");
		}
		else if (!targetCanRotate)
		{
			ImGui::TextWrapped(
				"%s",
				edit.elementId.empty() ? group.rotationEditReason.c_str()
				: targetGroups.empty() ? "The rotation target is unavailable."
									   : targetGroups.front().rotationEditReason.c_str());
		}
		else if (Has_UnappliedDetailDraft())
		{
			ImGui::TextDisabled("Apply or Revert the open Detail draft first; its edits are preserved.");
		}
		else
		{
			ImGui::TextWrapped(
				"Anchor origin keeps the emission end fixed. Custom point rotates around an exact local coordinate. Whole group uses its first Element as the angle reference. Save Changes persists the resulting Element transforms, not the editor pivot choice.");
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

void CEffect_Tool::Render_CurrentEffectAttachmentGroups()
{
	ImGui::TextDisabled(
		"Target model > actual bone / root anchor > Elements. Edit groups and socket offsets are under Advanced.");
	ImGui::TextDisabled(
		"Effect Root uses the Timeline placement (Root / Bone / World); bone rows show saved Element bindings.");

	const auto groups = Build_AttachmentElementGroups(*m_ActiveDocument);
	unordered_map<string_view, const EFFECT_ELEMENT_DESC*> elementsById;
	elementsById.reserve(m_ActiveDocument->Elements.size());

	for (const auto& element : m_ActiveDocument->Elements)
	{
		elementsById.emplace(element.strElementId, &element);
	}

	// 표시 계층은 실제 대상과 본으로 묶는다. manual group이나 Element별 runtime slot은
	// 같은 본 아래의 편집 범위이며, 목록을 정리하려고 저장 attachment를 합치거나 수정하지 않는다.
	struct ANCHOR_VIEW
	{
		string key, label;
		vector<const ATTACHMENT_ELEMENT_GROUP*> groups;
		vector<string> elements;
	};
	// CEffect_Tool::Render_CurrentEffectAttachmentGroups의 owners에서 key, anchors를 함께 보관한다.
	struct OWNER_VIEW
	{
		string key, label;
		vector<ANCHOR_VIEW> anchors;
	};
	vector<OWNER_VIEW> owners;
	string targetName = CAnimationTargetService::Resolve_AssetName();

	if (m_ActiveDocument->SourceModelPreview && !m_ActiveDocument->SourceModelPreview->strActorProfileId.empty())
	{
		targetName = m_ActiveDocument->SourceModelPreview->strActorProfileId;
	}

	if (targetName.empty())
	{
		targetName = "Effect placement (load an Animation model for bones)";
	}

	// 판단 1. owners에 넣을 값은 groups의 각 항목에서 가져온다.
	for (const auto& group : groups)
	{
		// 판단 1-1. group.elementIds에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (group.elementIds.empty())
		{
			continue;
		}

		const auto& element = *elementsById.at(group.elementIds.front());
		const auto& attachment = element.ActionCueAttachment;
		const string modelCue = attachment.bEnabled ? attachment.strModelCueId : string{};
		const string ownerKey = modelCue.empty() ? "effect.target" : "model.cue." + modelCue;
		string ownerLabel = "Target model / " + targetName;

		if (!modelCue.empty())
		{
			const auto model = ranges::find(m_ActiveDocument->ModelCues, modelCue, &EFFECT_MODEL_CUE_DESC::strCueId);
			ownerLabel = "Model cue / " + modelCue;

			// 판단 1-2. model가 m_ActiveDocument->ModelCues의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (model != m_ActiveDocument->ModelCues.end())
			{
				ownerLabel += " / " + std::filesystem::path(model->strModelAssetId).stem().string();
			}
		}

		auto owner = ranges::find(owners, ownerKey, &OWNER_VIEW::key);

		if (owner == owners.end())
		{
			owners.push_back({ownerKey, std::move(ownerLabel), {}});
			owner = std::prev(owners.end());
		}

		string anchorKey = "effect.root", anchorLabel = "Effect Root / timeline placement";

		if (attachment.bEnabled)
		{
			const string bone = attachment.strRuntimeBoneName.empty() ? "Root" : attachment.strRuntimeBoneName;
			anchorKey = (attachment.bFollow ? "follow." : "snapshot.") + bone;
			anchorLabel = bone + (attachment.bFollow ? " / Follow" : " / Captured at start");

			if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
			{
				anchorKey += ".camera";
				anchorLabel += " / Camera view";
			}
		}

		auto anchor = ranges::find(owner->anchors, anchorKey, &ANCHOR_VIEW::key);

		if (anchor == owner->anchors.end())
		{
			owner->anchors.push_back({std::move(anchorKey), std::move(anchorLabel), {}, {}});
			anchor = std::prev(owner->anchors.end());
		}

		anchor->groups.push_back(&group);
		anchor->elements.insert(anchor->elements.end(), group.elementIds.begin(), group.elementIds.end());
	}

	string movedGroup, rotatedGroup, editedAnchor, rotatedElement, retimedGroup;
	vector<string> duplicateGroup;
	float groupStart = 0.f;
	float3_t translation{}, rotationDegrees{}, anchorPosition{}, anchorRotation{}, rotationPivot{};
	const ATTACHMENT_GROUP_EDIT RenderGroupControlsState{
		elementsById,
		movedGroup,
		rotatedGroup,
		editedAnchor,
		rotatedElement,
		retimedGroup,
		duplicateGroup,
		groupStart,
		translation,
		rotationDegrees,
		anchorPosition,
		anchorRotation,
		rotationPivot};

	for (const auto& owner : owners)
	{
		ImGui::PushID(owner.key.c_str());

		if (ImGui::TreeNodeEx(owner.label.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow))
		{
			for (const auto& anchor : owner.anchors)
			{
				ImGui::PushID(anchor.key.c_str());
				bool selected = true;

				for (const auto& id : anchor.elements)
				{
					if (!(m_MarkedElementIds.contains(id)))
					{
						selected = false;
						break;
					}
				}

				const string label = anchor.label + " (" + std::to_string(anchor.elements.size()) + ")";
				const bool opened = ImGui::TreeNodeEx(
					label.c_str(),
					ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
						(selected ? ImGuiTreeNodeFlags_Selected : 0));

				if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
				{
					m_MarkedElementIds = set<string, std::less<>>(anchor.elements.begin(), anchor.elements.end());
				}

				ImGui::SameLine();
				ImGui::BeginDisabled(!m_bActiveDocumentDrawable || !m_Sequencer.pSequencer);

				// 판단 2. ‘Play Anchor’에 선택 입력이 들어온 프레임에만 Try_PreviewElementsTimeline을 호출한다.
				if (ImGui::SmallButton("Play Anchor"))
				{
					(void)Try_PreviewElementsTimeline(anchor.elements, true);
				}

				ImGui::EndDisabled();

				if (opened)
				{
					for (size_t index = 0; index < anchor.elements.size(); ++index)
					{
						Render_ActiveAuthoredElementRow(*elementsById.at(anchor.elements[index]), index + 1u);
					}

					if (ImGui::TreeNode("Advanced / offsets and edit groups"))
					{
						ImGui::TextWrapped(
							"These groups keep their own socket offsets and edit centers on the same anchor. Group edits preserve other groups; the anchor list itself does not change saved bindings.");

						for (const auto* group : anchor.groups)
						{
							Render_AttachmentGroupControls(RenderGroupControlsState, *group);
						}

						ImGui::TreePop();
					}

					ImGui::TreePop();
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	// Commit only after the complete view releases every pointer into the old document.
	if (!duplicateGroup.empty())
	{
		m_MarkedElementIds = set<string, std::less<>>(duplicateGroup.begin(), duplicateGroup.end());
		(void)Try_DuplicateSelectedElement();
	}
	else if (!retimedGroup.empty())
	{
		(void)Try_SetAttachmentGroupStart(retimedGroup, groupStart);
	}
	else if (!editedAnchor.empty())
	{
		(void)Try_SetAttachmentGroupAnchor(editedAnchor, anchorPosition, anchorRotation);
	}
	else if (!movedGroup.empty())
	{
		(void)Try_TranslateAttachmentGroup(movedGroup, translation);
	}
	else if (!rotatedGroup.empty())
	{
		(void)Try_RotateAttachmentGroup(rotatedGroup, rotationDegrees, rotationPivot, rotatedElement);
	}
}

void CEffect_Tool::Render_ProjectileDestinationControls()
{
	// 판단 1. 쿠크 3관문 백스텝 감전빔 미리보기에서 세 도착점을 읽고 전방·우측·높이를 편집한다. 현재 에셋이나 도착점 형식이 맞지 않으면 적용하지 않는다.
	if (!m_ActiveDocument ||
		m_ActiveDocument->strEffectAssetId != "effect.kouku.gate3.backstep.electric.source.aim.preview")
	{
		return;
	}

	array<float3_t, 3> destinations{};
	string error;

	if (!Resolve_ElectricPreviewDestinations(*m_ActiveDocument, destinations, error))
	{
		ImGui::TextWrapped("%s", error.c_str());
		return;
	}

	ImGui::SeparatorText("\xea\xb0\x90\xec\xa0\x84\xeb\xb9\x94\x20\xeb\x8f\x84\xec\xb0\xa9\xec\xa0\x90");
	ImGui::TextWrapped(
		"\xec\xa0\x84\xeb\xb0\xa9\x20\x2f\x20\xec\x9a\xb0\xec\xb8\xa1\x20\x2f\x20\xeb\x86\x92\xec\x9d\xb4\x20\x28\x6d\x29\x2e\x20\xec\x88\x98\xec\xa0\x95\xed\x95\x98\xeb\xa9\xb4\x20\xeb\xb9\x84\xed\x96\x89\xc2\xb7\xed\x8f\xad\xeb\xb0\x9c\xc2\xb7\xeb\x9d\xbc\xec\x9d\xb4\xed\x8a\xb8\xea\xb0\x80\x20\xed\x95\xa8\xea\xbb\x98\x20\xec\x9d\xb4\xeb\x8f\x99\xed\x95\xa9\xeb\x8b\x88\xeb\x8b\xa4\x2e\x20\x53\x61\x76\x65\x20\x43\x68\x61\x6e\x67\x65\x73\xeb\xa1\x9c\x20\xec\xa0\x80\xec\x9e\xa5\xed\x95\xa9\xeb\x8b\x88\xeb\x8b\xa4\x2e");
	ImGui::TextDisabled(
		"\xec\x9b\x90\xeb\xb3\xb8\x20\xec\xa0\x84\xed\x88\xac\xec\x9d\x98\x20\xec\xa1\xb0\xec\xa4\x80\x20\xec\x9c\x84\xec\xb9\x98\xeb\xa5\xbc\x20\xeb\x8c\x80\xec\x8b\xa0\xed\x95\x98\xeb\x8a\x94\x20\xed\x8e\xb8\xec\xa7\x91\xec\x9a\xa9\x20\xeb\x8f\x84\xec\xb0\xa9\xec\xa0\x90\xec\x9e\x85\xeb\x8b\x88\xeb\x8b\xa4\x2e");
	ImGui::BeginDisabled(Has_UnappliedDetailDraft());

	for (size_t branch = 0; branch < destinations.size(); ++branch)
	{
		auto value = destinations[branch];
		value.x *= .01f;
		value.y *= .01f;
		value.z *= .01f;

		const string label = "\xeb\x8f\x84\xec\xb0\xa9\xec\xa0\x90\x20" + std::to_string(branch + 1);

		if (!ImGui::InputFloat3(label.c_str(), &value.x, "%.2f"))
		{
			continue;
		}

		value.x *= 100.f;
		value.y *= 100.f;
		value.z *= 100.f;

		auto staged = *m_ActiveDocument;

		if (!Change_ElectricPreviewDestination(staged, branch, value, error))
		{
			m_strElementStatus = error;
			break;
		}

		if (Try_CommitDocument(std::move(staged)))
		{
			Reset_DetailDraft();
			m_strElementStatus = m_strDocumentStatus =
				"\xeb\x8f\x84\xec\xb0\xa9\xec\xa0\x90\xea\xb3\xbc\x20\xeb\xb9\x84\xed\x96\x89\xc2\xb7\xed\x8f\xad\xeb\xb0\x9c\xc2\xb7\xeb\x9d\xbc\xec\x9d\xb4\xed\x8a\xb8\x20\xec\x8b\x9c\xea\xb0\x81\xec\x9d\x84\x20\xeb\xb3\x80\xea\xb2\xbd\xed\x96\x88\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4\x2e\x20\x53\x61\x76\x65\x20\x43\x68\x61\x6e\x67\x65\x73\xeb\xa1\x9c\x20\xec\xa0\x80\xec\x9e\xa5\xed\x95\x98\xec\x84\xb8\xec\x9a\x94\x2e";
		}

		break;
	}

	ImGui::EndDisabled();

	if (Has_UnappliedDetailDraft())
	{
		ImGui::TextDisabled(
			"\xeb\xa8\xbc\xec\xa0\x80\x20\xec\x97\xb4\xeb\xa6\xb0\x20\x44\x65\x74\x61\x69\x6c\x20\xed\x8e\xb8\xec\xa7\x91\xec\x9d\x84\x20\x41\x70\x70\x6c\x79\x20\xeb\x98\x90\xeb\x8a\x94\x20\x52\x65\x76\x65\x72\x74\x20\xed\x95\x98\xec\x84\xb8\xec\x9a\x94\x2e");
	}
}

// 직접 호출 · CEffect_Tool::Render_ModelViewWindow(Effect_Tool_ResourceBrowser.cpp)
// 화면의 “Reload Labels” 항목의 입력 분기에서 Refresh_AnimationClipLabels를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_AnimationControls(const shared_ptr<Engine::CModel>& pModel)
{
	ImGui::SeparatorText("Animation");

	if (nullptr == pModel || 0u == pModel->Get_NumAnimations())
	{
		ImGui::TextDisabled("Select a Character model with animations.");
		return;
	}

	Refresh_AnimationClipLabels(pModel, false);
	ImGui::InputTextWithHint(
		"##AnimationClipFilter",
		"Search clip or Valtan action...",
		m_AnimationClipFilter.data(),
		m_AnimationClipFilter.size());
	ImGui::SameLine();

	if (ImGui::SmallButton("Clear##AnimationClipFilter"))
	{
		m_AnimationClipFilter[0u] = '\0';
	}

	uint32_t iCurrent = pModel->Get_CurrentAnimIndex();
	const char* pCurrentName = pModel->Get_AnimationName(iCurrent);
	const char* pCurrentLabel =
		iCurrent < m_AnimationClipDisplayLabels.size() ? m_AnimationClipDisplayLabels[iCurrent].c_str() : pCurrentName;

	// 판단 1. ‘Animation Clip’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Animation Clip", nullptr != pCurrentLabel ? pCurrentLabel : "Invalid"))
	{
		size_t iVisibleClipCount = 0u;

		for (uint32_t iAnimation = 0u; iAnimation < pModel->Get_NumAnimations(); ++iAnimation)
		{
			const char* pName = pModel->Get_AnimationName(iAnimation);
			const char* pLabel = iAnimation < m_AnimationClipDisplayLabels.size()
									 ? m_AnimationClipDisplayLabels[iAnimation].c_str()
									 : pName;
			const string_view Filter = m_AnimationClipFilter.data();
			const bool_t bMatches = nullptr != pName && nullptr != pLabel &&
									(Contains_NoCase(pLabel, Filter) || Contains_NoCase(pName, Filter) ||
									 (iAnimation < m_AnimationClipSearchTokens.size() &&
									  Contains_NoCase(m_AnimationClipSearchTokens[iAnimation], Filter)));

			if (!bMatches)
			{
				continue;
			}

			++iVisibleClipCount;

			if (nullptr != pName && nullptr != pLabel && ImGui::Selectable(pLabel, iAnimation == iCurrent))
			{
				Reset_BufferedComboTest();
				Reset_SynchronizedAnimationSequence();
				pModel->Start_Animation(iAnimation, true);
				pModel->Set_AnimPaused(false);
				iCurrent = iAnimation;
			}
		}

		if (0u == iVisibleClipCount)
		{
			ImGui::TextDisabled("No animation matches this search.");
		}

		ImGui::EndCombo();
	}

	if (ImGui::Button("Reload Labels"))
	{
		Refresh_AnimationClipLabels(pModel, true);
	}

	ImGui::SameLine();
	ImGui::TextDisabled(
		CAnimationTargetService::Resolve_AssetName() == VALTAN_ANIMATION_ASSET_NAME
			? "[Valtan] Pattern Action | Model Clip"
			: "[Input] Korean Skill Name | Model Clip");

	if (!m_strAnimationClipLabelStatus.empty())
	{
		ImGui::TextDisabled("%s", m_strAnimationClipLabelStatus.c_str());
	}

	const bool_t bSkillTimelineOwnsAnimation =
		!m_SynchronizedAnimationClips.empty() &&
		m_iSynchronizedAnimationTargetGeneration == CAnimationTargetService::Resolve_TargetGeneration();

	if (bSkillTimelineOwnsAnimation)
	{
		ImGui::TextDisabled("Bound Effect Timeline owns animation Play/Pause/Restart/Sample Time.");
	}

	ImGui::BeginDisabled(bSkillTimelineOwnsAnimation);

	if (ImGui::Button(pModel->Is_AnimPaused() ? "Play Animation" : "Pause Animation"))
	{
		pModel->Set_AnimPaused(!pModel->Is_AnimPaused());
	}

	ImGui::SameLine();

	if (ImGui::Button("Restart Animation"))
	{
		pModel->Set_AnimTrackPosition(iCurrent, 0.f);
	}

	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;

	if (pModel->Get_AnimationProgress(iCurrent, fPosition, fDuration) && fDuration > 0.f &&
		ImGui::SliderFloat("Animation Frame", &fPosition, 0.f, fDuration, "%.2f"))
	{
		pModel->Set_AnimPaused(true);
		pModel->Set_AnimTrackPosition(iCurrent, fPosition);
	}

	ImGui::EndDisabled();
}

void CEffect_Tool::Render_EffectDetailWindow()
{
	ImGui::SetNextWindowPos(ImVec2(1545.f, 35.f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(430.f, 660.f), ImGuiCond_FirstUseEver);

	if (!ImGui::Begin("Effect Detail"))
	{
		ImGui::End();
		return;
	}

	// 판단 1. EFFECT_DETAIL_SELECTION::RUNTIME_OCCURRENCE 상태에 들어온 경우의 동작은 Render_RuntimeOccurrenceDetail
	// 호출로 처리한다.
	if (EFFECT_DETAIL_SELECTION::RUNTIME_OCCURRENCE == m_EffectDetail.eSelection)
	{
		Render_RuntimeOccurrenceDetail();
		Render_ValtanPatternEffectAppendCommands();

		if (Has_ClassMovieContext())
		{
			Render_ClassMovieControls();
		}

		ImGui::End();
		return;
	}

	if (!m_ActiveDocument.has_value())
	{
		Reset_ParticleSystemDraft();
		Reset_DetailDraft();
		Reset_ModelCueDraft();
		m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::NONE;
		ImGui::TextDisabled("No Effect selected");

		if (Has_ClassMovieContext())
		{
			Render_ClassMovieControls();
		}

		ImGui::End();
		return;
	}

	// 저장과 재로드 명령은 선택 항목의 수치 편집보다 먼저 찾을 수 있게 둔다.
	Render_AuthoringSessionBar();

	if (EFFECT_DETAIL_SELECTION::SKILL == m_EffectDetail.eSelection)
	{
		Render_SkillSelectionDetail();
		Render_EffectDetail_Footer();
		return;
	}

	if (EFFECT_DETAIL_SELECTION::PARTICLE_SYSTEM == m_EffectDetail.eSelection)
	{
		Render_ParticleSystemDetail();
		Render_EffectDetail_Footer();
		return;
	}

	if (EFFECT_DETAIL_SELECTION::COMPONENT == m_EffectDetail.eSelection)
	{
		Render_ComponentSelectionDetail();
		Render_EffectDetail_Footer();
		return;
	}

	// 판단 2. 이전 편집 이력의 모듈 선택도 같은 Emitter의 일반 수치 편집으로 복귀.
	// 저장된 SourceRecipe는 유지하고 내부 복원 데이터의 편집 화면만 제거.
	if (EFFECT_DETAIL_SELECTION::SOURCE_MODULE == m_EffectDetail.eSelection)
	{
		m_EffectDetail.eSelection = EFFECT_DETAIL_SELECTION::EMITTER;
		m_EffectDetail.strSelectedSourceModuleId.clear();
	}

	if (EFFECT_DETAIL_SELECTION::MODEL_CUE == m_EffectDetail.eSelection)
	{
		Render_ModelCueDetail();
		Render_EffectDetail_Footer();
		return;
	}

	const EFFECT_ELEMENT_DESC* pCurrent = Find_SelectedElement();
	const bool_t bElementOrEmitter = EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection ||
									 EFFECT_DETAIL_SELECTION::EMITTER == m_EffectDetail.eSelection;

	if (!bElementOrEmitter || nullptr == pCurrent)
	{
		ImGui::TextDisabled("Select one Element under Effect Tool > Current Effect.");
		Render_EffectDetail_Footer();
		return;
	}

	const bool_t bAdapterPacketInspection = EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource &&
											nullptr != m_pSelectedVisualSourceProjection &&
											m_pSelectedVisualSourceProjection->Get_ProjectionKind() ==
												EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1;

	if (!m_EffectDetail.ElementDraft.has_value() || m_EffectDetail.strDetailDraftElementId != pCurrent->strElementId)
	{
		m_EffectDetail.ElementDraft = *pCurrent;
		m_EffectDetail.strDetailDraftElementId = pCurrent->strElementId;
		Refresh_DetailDraftAdmission(*pCurrent);
		m_EffectDetail.bDetailDraftDirty = false;
		m_EffectDetail.bDetailDraftPreviewPending = false;
		m_EffectDetail.bDetailDraftPreviewRestartRequested = false;
		m_EffectDetail.strStatus.clear();
	}

	bool_t bChanged = false;
	ImGui::BeginDisabled(bAdapterPacketInspection);
	Render_Detail(*m_EffectDetail.ElementDraft, bChanged);

	if (bChanged)
	{
		m_EffectDetail.bDetailDraftDirty = true;
		m_EffectDetail.strStatus = "Live preview only; Apply Detail commits this draft to memory.";

		// 드래그 중 새 값이 들어와도 예약 시각을 밀지 않아 60 ms마다 최신 draft를 반영한다.
		if (!m_EffectDetail.bDetailDraftPreviewPending)
		{
			m_EffectDetail.fDetailDraftPreviewDueSeconds = ImGui::GetTime() + 0.060;
		}

		m_EffectDetail.bDetailDraftPreviewPending = true;
	}

	if (m_EffectDetail.bDetailDraftPreviewPending &&
		(!ImGui::IsAnyItemActive() || ImGui::GetTime() >= m_EffectDetail.fDetailDraftPreviewDueSeconds))
	{
		m_EffectDetail.bDetailDraftPreviewPending = false;
		Stage_DetailDraftPreview();
	}

	// 리소스 연결은 Effect Tool 창에서 처리한다. Live preview가 문서를 교체할 수
	// 있으므로 적용 명령 전에는 stable 선택을 다시 조회한다.
	pCurrent = Find_SelectedElement();

	if (!pCurrent || !m_EffectDetail.ElementDraft)
	{
		ImGui::EndDisabled();
		Render_EffectDetail_Footer();
		return;
	}

	ImGui::Separator();
	ImGui::BeginDisabled(!m_EffectDetail.bDetailDraftDirty);

	if (ImGui::Button("Set on Current Effect (Unsaved)"))
	{
		EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

		if (!Apply_DetailDraft(Staged))
		{
			m_EffectDetail.strStatus = "Apply failed; the selected Element is no longer present.";
		}
		else if (Try_CommitDocument(std::move(Staged)))
		{
			m_EffectDetail.bDetailDraftDirty = false;
			m_EffectDetail.bDetailDraftPreviewPending = false;
			m_EffectDetail.bDetailDraftPreviewRestartRequested = false;

			if (const EFFECT_ELEMENT_DESC* pCommitted = Find_SelectedElement())
			{
				m_EffectDetail.ElementDraft = *pCommitted;
				Refresh_DetailDraftAdmission(*pCommitted);
			}

			m_EffectDetail.strStatus = "Applied to active Document memory; Save required to persist.";
		}
	}

	ImGui::SameLine();

	// 판단 3. ‘Revert Detail’에 선택 입력이 들어온 프레임에만 m_EffectDetail.ElementDraft에 *pCurrent 값을 저장한다.
	if (ImGui::Button("Revert Detail") && (pCurrent = Find_SelectedElement()))
	{
		m_EffectDetail.ElementDraft = *pCurrent;
		Refresh_DetailDraftAdmission(*pCurrent);
		m_EffectDetail.bDetailDraftDirty = false;
		m_EffectDetail.bDetailDraftPreviewPending = false;
		m_EffectDetail.bDetailDraftPreviewRestartRequested = false;
		Recalculate_PreviewDuration(*m_ActiveDocument);

		// 정지한 편집 timeline의 Revert는 별도 preview를 만들지 않는다.
		const bool deferPreview = !Has_ClassMovieContext() && m_Sequencer.pSequencer &&
								  !m_Sequencer.pSequencer->Is_Active() &&
								  m_Sequencer.pSequencer->Uses_Resource(
									  {EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId});

		if (!deferPreview && Stage_WorldPreview(*m_ActiveDocument))
		{
			m_Preview.strStatus = "Detail draft reverted to the active Document preview.";
		}

		m_EffectDetail.strStatus = "Reverted the Detail draft to the active Document.";
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	const bool_t bDetailExecutionTarget = Is_EffectElementAuthoringExecutionTarget(*m_EffectDetail.ElementDraft);
	const bool_t bDetailPreviewLocked = m_EffectDetail.bDetailDraftCapabilityDeferred || !bDetailExecutionTarget ||
										!m_EffectDetail.ElementDraft->bVisible;

	ImGui::BeginDisabled(bDetailPreviewLocked);

	if (ImGui::Button("Test Selected"))
	{
		Try_TestSelectedElement();
	}

	ImGui::EndDisabled();

	// 판단 4. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (bDetailPreviewLocked && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		if (m_EffectDetail.bDetailDraftCapabilityDeferred)
		{
			ImGui::SetTooltip(
				"Play is locked because this SourceRecipe is outside the supported authoring-preview capability. Editing and Save remain available.");
		}
		else if (!bDetailExecutionTarget)
		{
			ImGui::SetTooltip(
				"Play is locked by hard material/runtime fail-closed admission. Editing and Save remain available.");
		}
		else
		{
			ImGui::SetTooltip(
				"Enable Visible to test this Element. Runtime availability remains fail-closed; editing and Save remain available.");
		}
	}

	if (m_EffectDetail.bDetailDraftDirty)
	{
		ImGui::TextDisabled("Detail changes are local until Save.");
	}

	if (!m_EffectDetail.strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_EffectDetail.strStatus.c_str());
	}

	ImGui::EndDisabled();
	pCurrent = Find_SelectedElement();

	if (pCurrent &&
		(Has_ClassMovieContext() || (m_Sequencer.pSequencer && !m_ProductPreview &&
									 (m_ActiveDocument->strEffectAssetId.starts_with("effect.valtan.") ||
									  Is_SequencerRecoveryEffectAssetId(m_ActiveDocument->strEffectAssetId) ||
									  Is_SceneAnchoredEffectAssetId(m_ActiveDocument->strEffectAssetId)))))
	{
		if (ImGui::Button("Timeline Solo##SelectedElement"))
		{
			(void)Try_PreviewElementTimeline(pCurrent->strElementId);
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Play only this Element immediately from its original start time in the Sequencer.");
		}
	}

	Render_EffectDetail_Footer();
}

void CEffect_Tool::Render_AuthoringSessionBar()
{
	if (!m_ActiveDocument.has_value())
	{
		return;
	}

	const bool_t bEditableSource = EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource ||
								   EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource;
	const bool_t bMigrationReference = EFFECT_DOCUMENT_SOURCE::MIGRATION_REFERENCE == m_eActiveDocumentSource;
	const bool_t bVisualProgramCopy = EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource;
	const bool_t bAdapterPacketVisualCopy = bVisualProgramCopy && nullptr != m_pSelectedVisualSourceProjection &&
											m_pSelectedVisualSourceProjection->Get_ProjectionKind() ==
												EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1;

	ImGui::SeparatorText("Editing Session");
	ImGui::BeginDisabled(!bEditableSource || !Has_UnsavedWork());

	// 판단 1. ‘Save’에 선택 입력이 들어온 프레임에만 Try_ApplyDraftAndSave을 호출한다.
	if (ImGui::Button("Save"))
	{
		Try_ApplyDraftAndSave();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	const bool_t bCanReloadSaved =
		(EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource || bMigrationReference) &&
		!m_ActiveDocumentPath.empty();

	ImGui::BeginDisabled(!bCanReloadSaved);

	if (ImGui::Button(Has_UnsavedWork() ? "Load Saved..." : "Load Saved"))
	{
		if (Has_UnsavedWork())
		{
			Try_LoadDocumentPath(m_ActiveDocumentPath, m_eActiveDocumentSource, m_ActiveDocument->strEffectAssetId);
		}
		else
		{
			Try_ReloadActiveDocument();
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	const bool_t bHasActiveDocumentDraft = m_bDocumentDirty || m_EffectDetail.bParticleSystemDraftDirty ||
										   m_EffectDetail.bDetailDraftDirty || m_EffectDetail.bModelCueDraftDirty;
	const bool_t bDiscardBlockedByAnotherOwner = m_bOccurrenceTuningDirty || m_bOccurrenceTransformDraftDirty ||
												 m_bValtanAreaMapEffectDirty ||
												 m_UnpublishedStaticAreaWorldDraft.has_value();
	const bool_t bCanDiscardActiveDocumentDraft = EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource &&
												  !m_ActiveDocumentPath.empty() && bHasActiveDocumentDraft &&
												  !bDiscardBlockedByAnotherOwner;

	ImGui::BeginDisabled(!bCanDiscardActiveDocumentDraft);

	if (ImGui::Button("Discard Changes..."))
	{
		m_bDiscardActiveDocumentDraftConfirmationRequested = true;
	}

	ImGui::EndDisabled();

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			bDiscardBlockedByAnotherOwner
				? "Save or discard occurrence/Area work through its typed owner first; this command discards only Current Effect changes."
				: "Reload the exact saved authored Effect and discard only Current Effect memory/detail changes. The file is not deleted.");
	}

	ImGui::SameLine();

	if (ImGui::Button("Restart Preview"))
	{
		if (Has_ClassMovieContext())
		{
			(void)Restart_ClassMoviePreview();
		}
		else
		{
			Start_WorldPreviewFromBeginning();
		}
	}

	if (m_bDiscardActiveDocumentDraftConfirmationRequested)
	{
		ImGui::OpenPopup("Discard Current Effect changes?");
		m_bDiscardActiveDocumentDraftConfirmationRequested = false;
	}

	if (ImGui::BeginPopupModal("Discard Current Effect changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("Reload the exact saved Effect and discard only its in-memory Document/Detail changes?");
		ImGui::TextDisabled("The authored file, Area draft, and occurrence tuning are not deleted or rewritten.");

		if (ImGui::Button("Discard Changes"))
		{
			if (Try_ReloadActiveDocument(true))
			{
				ImGui::CloseCurrentPopup();
			}
		}

		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	// 판단 3. 저장 결과는 짧게 표시하고 내부 source/draft/runtime 진단을 화면에 나열하지 않는다.
	if (!m_strDocumentStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strDocumentStatus.c_str());
	}

	if (!bEditableSource)
	{
		if (bMigrationReference)
		{
			ImGui::TextWrapped(
				"This Legacy/Rollback document is an immutable migration reference. In-memory inspection and preview are allowed, but Save Changes cannot overwrite the original file.");
			ImGui::InputText("Migrated Authored Copy ID", m_NewAssetId.data(), m_NewAssetId.size());
			ImGui::BeginDisabled(Has_UnappliedDetailDraft());

			if (ImGui::Button("Save As New Authored Effect"))
			{
				Try_SaveDocumentAs(m_NewAssetId.data());
			}

			ImGui::EndDisabled();
		}
		else if (bVisualProgramCopy)
		{
			if (bAdapterPacketVisualCopy)
			{
				ImGui::TextWrapped(
					"This exact adapter projection is immutable. Full Details are available for inspection and temporary preview only; ordinary Save As would discard its projector/VF/resource packet and is blocked.");
				ImGui::TextDisabled(
					"Persistent position / rotation / scale: use Stable occurrences and the PROJECT_TUNED Transform Save / Reload controls.");
				ImGui::BeginDisabled(true);
				ImGui::Button("Direct Save As (adapter packet unsupported)");
				ImGui::EndDisabled();
				ImGui::InputText("Generic Starting Copy ID", m_NewAssetId.data(), m_NewAssetId.size());
				ImGui::BeginDisabled(Has_UnappliedDetailDraft());

				if (ImGui::Button("Save Selected As Generic Authored Starting Copy"))
				{
					Try_SaveSelectedAdapterElementAsGenericAuthoredCopy(m_NewAssetId.data());
				}

				ImGui::EndDisabled();
				ImGui::TextDisabled(
					"The generic copy keeps this Element's Detail, Material, and resource bindings, but intentionally does not keep the exact adapter packet.");
			}
			else
			{
				ImGui::TextWrapped(
					"The extracted Visual Program is immutable. This in-memory copy exposes full Element Details and Resource Library editing; persist it only as a new Authored Effect.");
				ImGui::InputText("Authored Copy ID", m_NewAssetId.data(), m_NewAssetId.size());
				ImGui::BeginDisabled(Has_UnappliedDetailDraft());

				if (ImGui::Button("Save As Authored Copy"))
				{
					Try_SaveDocumentAs(m_NewAssetId.data());
				}

				ImGui::EndDisabled();
			}
		}
		else
		{
			ImGui::TextDisabled("Imported/runtime views use Promote or Save As before authoring save.");
		}
	}

	ImGui::Separator();
}

void CEffect_Tool::Render_ParticleSystemDetail()
{
	if (!m_ActiveDocument.has_value())
	{
		return;
	}

	if (!m_EffectDetail.ParticleSystemDraft.has_value())
	{
		m_EffectDetail.ParticleSystemDraft = m_ActiveDocument->ParticleSystem;
		m_EffectDetail.bParticleSystemDraftDirty = false;
		m_EffectDetail.strStatus.clear();
	}

	const PARTICLE_LAYER_SUMMARY Summary = Summarize_ParticleLayers(*m_ActiveDocument);
	ImGui::Text(
		"Cascade System: %s",
		FriendlyDocumentLabel(
			*m_ActiveDocument,
			m_ActiveDocument->strEffectAssetId,
			&m_ValtanPatternTree,
			&m_ValtanFullRestoreSourceClips)
			.c_str());
	ImGui::TextDisabled(
		"Source Systems %zu | Emitters %zu | Layers %zu",
		Summary.iSourceSystemCount,
		Summary.iSourceEmitterCount,
		Summary.iLayerCount);
	ImGui::TextDisabled(
		"Mesh Particles %zu | Sprite Particles %zu | Unresolved %zu | Budget %llu",
		Summary.iMeshRendererCount,
		Summary.iSpriteRendererCount,
		Summary.iUnresolvedRendererCount,
		static_cast<unsigned long long>(Summary.iParticleBudget));
	ImGui::TextWrapped(
		"These controls preserve every source emitter, renderer, material, burst, "
		"and lifetime. They apply only to Cascade emitters; Model Cues and Decals "
		"are unchanged.");

	// 판단 1. ‘Open First Emitter’에 선택 입력이 들어온 프레임에만 Try_SelectFirstEmitter을 호출한다.
	if (ImGui::Button("Open First Emitter"))
	{
		Try_SelectFirstEmitter(m_ActiveDocument->strEffectAssetId, {});
		return;
	}

	ImGui::SameLine();
	ImGui::TextDisabled("Emitter selection reveals Renderer, Resources, and Modules.");

	bool_t bChanged = false;
	bChanged |= ImGui::DragFloat(
		"Uniform Scale Multiplier",
		&m_EffectDetail.ParticleSystemDraft->fUniformScaleMultiplier,
		0.01f,
		0.001f,
		100.f,
		"%.3f");
	bChanged |= ImGui::DragFloat(
		"System Yaw Offset (Degrees)",
		&m_EffectDetail.ParticleSystemDraft->fYawOffsetDegrees,
		0.25f,
		-360.f,
		360.f,
		"%.3f");
	bChanged |= ImGui::DragFloat(
		"Emission Direction Yaw (Degrees)",
		&m_EffectDetail.ParticleSystemDraft->fDirectionYawDegrees,
		0.25f,
		-360.f,
		360.f,
		"%.3f");
	bChanged |= ImGui::DragFloat(
		"Initial Speed Multiplier",
		&m_EffectDetail.ParticleSystemDraft->fInitialSpeedMultiplier,
		0.01f,
		0.f,
		100.f,
		"%.3f");
	ImGui::TextDisabled("System Yaw rotates the whole layout; Direction Yaw rotates initial emission only.");

	if (bChanged)
	{
		m_EffectDetail.bParticleSystemDraftDirty = true;
		m_EffectDetail.strStatus = "Live preview only; Apply Particle System commits this draft to memory.";
		Stage_ParticleSystemDraftPreview();
	}

	ImGui::Separator();
	ImGui::BeginDisabled(!m_EffectDetail.bParticleSystemDraftDirty);

	if (ImGui::Button("Set Particle System"))
	{
		EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

		if (!Apply_ParticleSystemDraft(Staged))
		{
			m_EffectDetail.strStatus = "Apply failed; Particle System draft is missing.";
		}
		else if (Try_CommitDocument(std::move(Staged)))
		{
			m_EffectDetail.bParticleSystemDraftDirty = false;
			m_EffectDetail.ParticleSystemDraft = m_ActiveDocument->ParticleSystem;
			m_EffectDetail.strStatus = "Applied Particle System to active Document memory; Save required to persist.";
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Revert Particle System"))
	{
		m_EffectDetail.ParticleSystemDraft = m_ActiveDocument->ParticleSystem;
		m_EffectDetail.bParticleSystemDraftDirty = false;
		Recalculate_PreviewDuration();

		// 방출 설정을 되돌릴 때도 기존 timeline의 Play/Seek 시계를 유지한다.
		const bool deferPreview = !Has_ClassMovieContext() && m_Sequencer.pSequencer &&
								  !m_Sequencer.pSequencer->Is_Active() &&
								  m_Sequencer.pSequencer->Uses_Resource(
									  {EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId});

		if (!deferPreview && Stage_WorldPreview())
		{
			m_Preview.strStatus = "Particle System draft reverted to the active Document preview.";
		}

		m_EffectDetail.strStatus = "Reverted the Particle System draft to the active Document.";
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Test Particle System"))
	{
		Try_TestParticleSystem();
	}

	ImGui::SameLine();

	if (ImGui::Button("Play Mesh Particles") && Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::SOLO_MESH_EMITTERS))
	{
		Start_WorldPreviewFromBeginning();
	}

	if (m_EffectDetail.bParticleSystemDraftDirty)
	{
		ImGui::TextDisabled("Particle System draft is local until Apply Particle System.");
	}

	if (!m_EffectDetail.strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_EffectDetail.strStatus.c_str());
	}
}

void CEffect_Tool::Render_Detail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	const EFFECT_AUTHORING_FAMILY eSurface = Resolve_AuthoringFamily(Element);
	const EFFECT_AUTHORING_FIDELITY eFidelity = Get_EffectAuthoringFidelity(Element.Material.Execution);
	bool_t bModified = !Element.AuthoringOverrides.Is_Empty();

	// 가장 자주 조절하는 수치를 먼저 그려 리소스·출처 설명이 편집 시작점을 밀지 않게 한다.
	Render_TransformDetail(Element, bChanged);
	Render_TimingDetail(Element, bChanged);
	Render_ParticleDomainDetail(Element, bChanged);
	Render_SizeDetail(Element, bChanged);

	const bool_t bParticleMasterNamedEmission = Is_ParticleMasterEmissionProgram(Element);
	const bool_t bLockProjectTunedCarrierColor =
		Element.Material.Execution.bEnabled &&
		Element.Material.Execution.eBackend == EFFECT_MATERIAL_EXECUTION_BACKEND::RUNTIME_MATERIAL_V2 &&
		(Element.Material.Execution.iOpcode == 1003u || Element.Material.Execution.iOpcode == 1004u);
	const bool_t bLight = Element.eKind == EFFECT_ELEMENT_KIND::LIGHT;
	const bool_t bScreenPost = Element.eKind == EFFECT_ELEMENT_KIND::SCREEN_POST;
	const bool_t bMaterialSurface = !bLight && !bScreenPost;

	if (bLight)
	{
		// 판단 1. ‘Color’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::CollapsingHeader("Color", ImGuiTreeNodeFlags_DefaultOpen))
		{
			bChanged |= DragFloat4("Color Multiply", Element.Detail.Color.vColorMultiply, 0.01f, 0.f, 10.f);
			ImGui::TextDisabled(
				"Light uses Color Multiply and its Lerp. Offset, alpha clip, emission, distortion and UV belong to material surfaces.");
		}
	}
	else if (bScreenPost)
	{
		ImGui::TextDisabled(
			"ScreenPost uses Type Detail > Post Intensity / Lerp / Tint; common material Color and UV do not apply.");
	}
	else
	{
		Render_ColorDetail(
			Element.Detail,
			bChanged,
			Has_EffectiveEmissiveRadianceInput(Element),
			bParticleMasterNamedEmission,
			bLockProjectTunedCarrierColor);
	}

	const bool_t bVisibilityLocked = m_EffectDetail.bDetailDraftCapabilityDeferred ||
									 Is_MissingBaseSourceDecal(Element) ||
									 (eFidelity != EFFECT_AUTHORING_FIDELITY::APPROXIMATE &&
									  eFidelity != EFFECT_AUTHORING_FIDELITY::PROJECT_TUNED_APPROX &&
									  !Is_EffectElementAuthoringExecutionTarget(Element));

	if (bVisibilityLocked)
	{
		// 표시만 줄이고 원본 재생 가능 여부와 잠긴 Visible 상태는 그대로 유지한다.
		bool_t bLockedVisible = false;
		ImGui::BeginDisabled();
		ImGui::Checkbox("Visible", &bLockedVisible);
		ImGui::EndDisabled();

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("Preview is unavailable for this Element. Numeric editing remains available.");
		}
	}
	else
	{
		bChanged |= ImGui::Checkbox("Visible", &Element.bVisible);
	}

	if (bModified)
	{
		if (ImGui::SmallButton("Reset Material / Resource Overrides"))
		{
			string strError;

			if (Reset_AllAuthoringOverrides(Element, strError))
			{
				bChanged = true;
				bModified = false;
				m_EffectDetail.strStatus = "Named material and resource overrides reset to their source baseline.";
			}
			else
			{
				m_EffectDetail.strStatus = "Reset to Source failed: " + strError;
			}
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Resets named material values and resource overrides. Particle curves and texture sampling use Revert before Apply or document Undo after Apply.");
		}
	}

	if (bMaterialSurface)
	{
		Render_LinearRevealDetail(Element, bChanged);
	}

	if (bMaterialSurface && Element.Detail.Mesh.SourceMaterialSlots.empty())
	{
		Render_AuthoringMaterialParameters(Element, bChanged);
	}

	if (bMaterialSurface)
	{
		// 편집용 목록은 모호한 동명 입력을 제외하지만 저장된 MI 값의 조회는
		// 원본 이름과 그룹을 모두 보존한다. 조회만으로 저작 override를 만들지 않는다.

		ImGui::PushID(Element.strElementId.c_str());

		if (Element.Detail.Mesh.SourceMaterialSlots.empty())
		{
			Render_StoredMaterialParameters(Element.Material);
		}
		else
		{
			// section 재질이 있으면 사용하지 않는 primary 대신 실제 각 slot을 표시한다.
			for (const EFFECT_SOURCE_MATERIAL_SLOT_DESC& Slot : Element.Detail.Mesh.SourceMaterialSlots)
			{
				ImGui::PushID(static_cast<int>(Slot.iSourceMaterialIndex));
				ImGui::SeparatorText(("Source material slot " + std::to_string(Slot.iSourceMaterialIndex)).c_str());
				Render_StoredMaterialParameters(Slot.Material);
				ImGui::PopID();
			}
		}

		ImGui::PopID();
		Render_UVDetail(Element.Detail, bChanged);
		Render_UVKeyframes(Element, bChanged);
	}

	Render_KindDetail(Element, bChanged);
	Render_LerpDetail(Element, bChanged, bLockProjectTunedCarrierColor);
	Render_CompositionDetail(Element, bChanged);

	const bool_t bEditableSourceMeshAttachment = Element.SourceRecipe.bEnabled &&
												 eSurface == EFFECT_AUTHORING_FAMILY::MESH_PARTICLE &&
												 Element.ActionCueAttachment.strModelCueId.empty();

	if (Element.ActionCueAttachment.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW &&
		(Can_EditElementFollowAttachment(Element) || bEditableSourceMeshAttachment) &&
		Element.ActionCueAttachment.bEnabled && Element.ActionCueAttachment.bFollow &&
		(Element.RuntimeCarrier.Is_Empty() || Is_ManualParticleElement(Element)) && m_ActiveDocument.has_value() &&
		!m_ActiveDocument->bSourceContract && ImGui::CollapsingHeader("Element Follow Attachment"))
	{
		auto& Attachment = Element.ActionCueAttachment;
		int iOrientation = static_cast<int>(Attachment.eOrientation);
		const char* OrientationItems[] = {"Bone", "Owner yaw (unit scale)"};
		bool_t bAttachmentChanged = ImGui::Combo(
			"Follow Orientation",
			&iOrientation,
			OrientationItems,
			static_cast<int>(std::size(OrientationItems)));

		if (bAttachmentChanged)
		{
			Attachment.eOrientation = static_cast<EFFECT_ATTACHMENT_ORIENTATION>(iOrientation);
		}

		bAttachmentChanged |=
			ImGui::DragFloat3("Socket Offset (Meters)", &Attachment.SocketLocalTransform.vPosition.x, 0.01f);
		bAttachmentChanged |=
			ImGui::DragFloat3("Socket Rotation (Degrees)", &Attachment.SocketLocalTransform.vRotationDegrees.x, 0.25f);
		bAttachmentChanged |=
			ImGui::DragFloat3("Socket Scale", &Attachment.SocketLocalTransform.vScale.x, 0.01f, 0.0001f, 100.f);

		if (bAttachmentChanged)
		{
			// Runtime anchor maps deduplicate by this ID. An edited socket must
			// not inherit another emitter's first Midcontrol binding.
			Attachment.strRuntimeAnchorSlotId = Element.strElementId;
			bChanged = true;
		}
	}

	if (!bMaterialSurface || !Element.Detail.Mesh.SourceMaterialSlots.empty())
	{
		return;
	}

	const bool_t bCompilerOwnsRenderProfile = !Element.Material.strSourceMaterialPath.empty() ||
											  Element.Material.SourceMaterial.bEnabled ||
											  Element.Material.Execution.bEnabled;

	// 원본 재질이 소유한 Blend는 값만 보여 주고 변경을 허용하지 않는다.
	ImGui::BeginDisabled(bCompilerOwnsRenderProfile);
	static const char* const s_RenderProfileLabels[] = {
		"Opaque (back faces, depth write)",
		"Alpha (two sided, depth read)",
		"Additive (two sided, depth read)",
		"Alpha (one sided, depth read)",
		"Additive (one sided, depth read)"};
	int32_t iRenderProfile = static_cast<int32_t>(Element.Material.eRenderProfile);

	if (ImGui::Combo("Blend", &iRenderProfile, s_RenderProfileLabels, IM_ARRAYSIZE(s_RenderProfileLabels)))
	{
		Element.Material.eRenderProfile = static_cast<EFFECT_RENDER_PROFILE>(iRenderProfile);
		bChanged = true;
	}

	ImGui::EndDisabled();
}

void CEffect_Tool::Render_StoredMaterialParameters(const EFFECT_MATERIAL_DESC& Material)
{
	const EFFECT_SOURCE_MATERIAL_DESC& Source = Material.SourceMaterial;

	if (Source.bEnabled || !Source.Textures.empty() || !Source.Scalars.empty() || !Source.Vectors.empty() ||
		!Source.StaticSwitches.empty())
	{
		Render_SourceMaterialParameterGroups(Source, m_pThumbnailCache.get());
	}
}

// 현재 도구 창에 “Ground / World Mark” 항목을 구성해 표시한다.
void CEffect_Tool::Render_CompositionDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	if (!ImGui::CollapsingHeader("Ground / World Mark"))
	{
		return;
	}

	const bool_t bEligible = Is_EffectWorldMarkCarrier(Element);
	const bool_t bBackdropEligible = Is_EffectSceneBackdropCarrier(Element);
	static const char* const s_CompositionLabels[] = {
		"Normal Translucency",
		"World Mark (before translucent FX)",
		"Scene Backdrop (replace map / sky)"};
	const int32_t iLayer = static_cast<int32_t>(Element.eCompositionLayer);

	// 판단 1. ‘Composition Layer’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Composition Layer", s_CompositionLabels[iLayer]))
	{
		for (int32_t iCandidate = 0; iCandidate < IM_ARRAYSIZE(s_CompositionLabels); ++iCandidate)
		{
			const bool_t bCanSelect = iCandidate == 0 || (iCandidate == 1 ? bEligible : bBackdropEligible);
			ImGui::BeginDisabled(!bCanSelect);

			if (ImGui::Selectable(s_CompositionLabels[iCandidate], iLayer == iCandidate))
			{
				Element.eCompositionLayer = static_cast<EFFECT_COMPOSITION_LAYER>(iCandidate);
				bChanged = true;
			}

			ImGui::EndDisabled();
		}

		ImGui::EndCombo();
	}

	ImGui::BeginDisabled(!bEligible);

	if (ImGui::Button("Configure as Ground Mark"))
	{
		Element.eCompositionLayer = EFFECT_COMPOSITION_LAYER::WORLD_MARK;

		if (Element.eKind == EFFECT_ELEMENT_KIND::DECAL)
		{
			Element.Detail.Decal.eReceiverMode = EFFECT_DECAL_RECEIVER_MODE::UPWARD_SURFACES;
			Element.Detail.Decal.fNormalCutoff = 0.75f;
			Element.Detail.Decal.fDepth = 0.25f;
			Element.Detail.Decal.fEdgeFade = 0.05f;
		}

		bChanged = true;
	}

	ImGui::EndDisabled();

	if (!bEligible)
	{

		return;
	}

	if (Element.eKind == EFFECT_ELEMENT_KIND::DECAL)
	{
	}
	else
	{
	}
}

// “Rotation pivot” 편집 컨트롤을 edit.pivotMode에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffect_Tool::Render_TransformDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	if (!ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	auto& Detail = Element.Detail;

	bChanged |= DragFloat3("Position", Detail.Transform.vPosition, 0.01f, -1000.f, 1000.f);

	const auto groups =
		m_ActiveDocument ? Build_AttachmentElementGroups(*m_ActiveDocument) : vector<ATTACHMENT_ELEMENT_GROUP>{};
	auto group = groups.begin();

	for (; group != groups.end(); ++group)
	{
		const auto& candidate = *group;

		if (std::find(candidate.elementIds.begin(), candidate.elementIds.end(), Element.strElementId) !=
			candidate.elementIds.end())
		{
			break;
		}
	}

	const auto targetGroups = m_ActiveDocument ? Build_AttachmentElementGroups(*m_ActiveDocument, Element.strElementId)
											   : vector<ATTACHMENT_ELEMENT_GROUP>{};

	if (group != groups.end() && !targetGroups.empty() && targetGroups.front().rotationEditable)
	{
		auto& edit = m_GroupRotationEdits[m_ActiveDocument->strEffectAssetId + ":" + group->elementIds.front()];
		ImGui::Combo("Rotation pivot", &edit.pivotMode, "Group center\0Anchor origin\0Custom point\0Element origin\0");

		if (edit.pivotMode == 2)
		{
			ImGui::InputFloat3("Pivot (anchor-local m)", &edit.customPivot.x, "%.3f");
		}

		const bool canUseCenter = edit.pivotMode != 0 || group->editable;

		ImGui::BeginDisabled(!canUseCenter);

		auto angles = Detail.Transform.vRotationDegrees;

		if (DragFloat3("Rotation about pivot (Degrees)", angles, .25f, -36000.f, 36000.f))
		{
			// Rotate the current Detail draft, not a stale ActiveDocument copy.
			auto staged = *m_ActiveDocument;
			const auto member = ranges::find(staged.Elements, Element.strElementId, &EFFECT_ELEMENT_DESC::strElementId);

			if (member != staged.Elements.end())
			{
				*member = Element;

				const auto stagedGroups = Build_AttachmentElementGroups(staged);
				auto current = stagedGroups.begin();

				for (; current != stagedGroups.end(); ++current)
				{
					const auto& value = *current;

					if (std::find(value.elementIds.begin(), value.elementIds.end(), Element.strElementId) !=
						value.elementIds.end())
					{
						break;
					}
				}

				// 판단 1. current가 stagedGroups의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
				if (current != stagedGroups.end())
				{
					const auto pivot = edit.pivotMode == 0   ? current->center
									   : edit.pivotMode == 1 ? float3_t{}
									   : edit.pivotMode == 3 ? Element.Detail.Transform.vPosition
															 : edit.customPivot;

					if (Rotate_AttachmentElementGroup(
							staged,
							current->key,
							angles,
							m_EffectDetail.strStatus,
							edit.pivotMode == 0 ? nullptr : &pivot,
							Element.strElementId))
					{
						Element = *member;
						bChanged = true;
					}
				}
			}
		}

		ImGui::EndDisabled();
	}
	else
	{
		if (DragFloat3("Local Rotation (Degrees)", Detail.Transform.vRotationDegrees, .25f, -36000.f, 36000.f))
		{
			if (Has_SourceLockedAxisSprite(Element))
			{
				Detail.Sprite.bFollowEmitterAxisRotation = true;
			}

			bChanged = true;
		}
	}

	bChanged |=
		DragFloat3("Revolution (Degrees/Second)", Detail.Transform.vRevolutionDegreesPerSecond, 0.5f, -3600.f, 3600.f);
	bChanged |= DragFloat3("Scaling", Detail.Transform.vScale, 0.01f, 0.001f, 100.f);
	bChanged |= DragFloat3("Velocity", Detail.Transform.vVelocityPerSecond, 0.01f, -1000.f, 1000.f);
}

// 호출 위치 · CEffect_Tool::Render_Detail
// “Color Clip (Alpha Threshold)” 편집 컨트롤을 Detail.Color.fColorClip에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffect_Tool::Render_ColorDetail(
	EFFECT_DETAIL_DESC& Detail,
	bool_t& bChanged,
	const bool_t bHasEmissiveRadianceInput,
	const bool_t bParticleMasterNamedEmission,
	const bool_t bLockProjectTunedCarrierColor)
{
	if (!ImGui::CollapsingHeader("Color", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	ImGui::BeginDisabled(bLockProjectTunedCarrierColor);
	bChanged |= DragFloat4("Color Offset", Detail.Color.vColorOffset, 0.01f, -10.f, 10.f);
	bChanged |= DragFloat4("Color Multiply", Detail.Color.vColorMultiply, 0.01f, 0.f, 10.f);
	bChanged |= ImGui::SliderFloat("Color Clip (Alpha Threshold)", &Detail.Color.fColorClip, 0.f, 1.f);

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Current v12 runtime clips pixels below this final alpha threshold.");
	}

	ImGui::BeginDisabled(!bHasEmissiveRadianceInput);
	bChanged |= ImGui::DragFloat(
		"Emissive Intensity (HDR)",
		&Detail.Color.fEmissiveIntensity,
		0.05f,
		0.f,
		100.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	ImGui::EndDisabled();

	bChanged |= ImGui::DragFloat(
		"Distortion Intensity",
		&Detail.Color.fDistortionIntensity,
		0.01f,
		0.f,
		100.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	bChanged |= ImGui::Checkbox("Distortion On Base Material", &Detail.Color.bDistortionOnBaseMaterial);
	bChanged |= ImGui::DragFloat(
		"Radial Time",
		&Detail.Color.fRadialTime,
		0.01f,
		-100.f,
		100.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	bChanged |= ImGui::DragFloat(
		"Radial Intensity",
		&Detail.Color.fRadialIntensity,
		0.01f,
		-100.f,
		100.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	ImGui::EndDisabled();

	if (bLockProjectTunedCarrierColor)
	{
	}
}

// “Enable Linear Reveal” 편집 컨트롤을 bEnabled에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffect_Tool::Render_LinearRevealDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	if (!Is_GenericLinearRevealCarrier(Element))
	{
		return;
	}

	if (!ImGui::CollapsingHeader("Linear Reveal + Edge Glow", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	EFFECT_LINEAR_REVEAL_DESC& Reveal = Element.Detail.Sprite.LinearReveal;
	bool_t bEnabled = Reveal.bEnabled;

	// 판단 1. ‘Enable Linear Reveal’의 값이 실제로 바뀐 경우에만 Reveal에 EFFECT_LINEAR_REVEAL_DESC{} 값을 저장한다.
	if (ImGui::Checkbox("Enable Linear Reveal", &bEnabled))
	{
		Reveal = EFFECT_LINEAR_REVEAL_DESC{};
		Reveal.bEnabled = bEnabled;

		if (bEnabled)
		{
			const f32_t fSuggestedLife = Reveal.fStartSeconds + Reveal.fDurationSeconds + 0.2f;
			Element.Detail.Timing.fLifeTimeSeconds = (std::max)(Element.Detail.Timing.fLifeTimeSeconds, fSuggestedLife);

			if (Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE)
			{
				const f32_t fFixedLife = (std::max)(Element.Detail.Particle.vLifeTimeSeconds.y, fSuggestedLife);
				Element.Detail.Particle.vLifeTimeSeconds = {fFixedLife, fFixedLife};
			}
		}

		bChanged = true;
	}

	if (!Reveal.bEnabled)
	{
		return;
	}

	static const char* const s_AxisLabels[] = {"U (horizontal raw UV)", "V (vertical raw UV)"};
	int32_t iAxis = static_cast<int32_t>(Reveal.eAxis);

	if (ImGui::Combo("Reveal Axis", &iAxis, s_AxisLabels, IM_ARRAYSIZE(s_AxisLabels)))
	{
		Reveal.eAxis = static_cast<EFFECT_LINEAR_REVEAL_AXIS>(iAxis);
		bChanged = true;
	}

	bChanged |= ImGui::Checkbox("Invert Reveal Axis", &Reveal.bInvert);
	bChanged |= ImGui::DragFloat(
		"Reveal Start (Seconds)",
		&Reveal.fStartSeconds,
		0.01f,
		0.f,
		30.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	bChanged |= ImGui::DragFloat(
		"Reveal Duration (Seconds)",
		&Reveal.fDurationSeconds,
		0.01f,
		0.01f,
		30.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	bChanged |= ImGui::DragFloat(
		"Edge Half Width",
		&Reveal.fEdgeWidth,
		0.001f,
		0.f,
		0.5f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	bChanged |=
		ImGui::DragFloat("Edge Softness", &Reveal.fSoftness, 0.001f, 0.f, 0.25f, "%.3f", ImGuiSliderFlags_AlwaysClamp);

	if (Reveal.fEdgeWidth + Reveal.fSoftness > 0.5f)
	{
		Reveal.fSoftness = (std::max)(0.f, 0.5f - Reveal.fEdgeWidth);
		bChanged = true;
	}

	bChanged |= ImGui::ColorEdit4("Edge Color", &Reveal.vEdgeColor.x, ImGuiColorEditFlags_Float);
	bChanged |= ImGui::DragFloat(
		"Edge Emissive (HDR)",
		&Reveal.fEdgeEmissive,
		0.05f,
		0.f,
		100.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);

	const f32_t fRequiredLife = Reveal.fStartSeconds + Reveal.fDurationSeconds;

	if (Element.Detail.Timing.fLifeTimeSeconds < fRequiredLife)
	{
		Element.Detail.Timing.fLifeTimeSeconds = fRequiredLife;
		bChanged = true;
	}

	if (Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE)
	{
		const f32_t fFixedLife = (std::max)(Element.Detail.Particle.vLifeTimeSeconds.y, fRequiredLife);

		if (Element.Detail.Particle.vLifeTimeSeconds.x != fFixedLife ||
			Element.Detail.Particle.vLifeTimeSeconds.y != fFixedLife)
		{
			Element.Detail.Particle.vLifeTimeSeconds = {fFixedLife, fFixedLife};
			bChanged = true;
		}
	}
}

// “UV Wave” 편집 컨트롤을 Detail.UV.bWave에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffect_Tool::Render_UVDetail(EFFECT_DETAIL_DESC& Detail, bool_t& bChanged)
{
	if (!ImGui::CollapsingHeader("UV", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	bChanged |= DragFloat2("UV Start", Detail.UV.vStart, 0.001f, -100.f, 100.f);
	bChanged |= DragFloat2("UV Speed", Detail.UV.vSpeed, 0.001f, -100.f, 100.f);
	bChanged |= ImGui::Checkbox("UV Wave", &Detail.UV.bWave);
	bChanged |= DragFloat2("Wave Amplitude", Detail.UV.vWaveAmplitude, 0.001f, -100.f, 100.f);
	bChanged |= ImGui::DragFloat(
		"Wave Frequency",
		&Detail.UV.fWaveFrequency,
		0.01f,
		0.f,
		100.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);

	// 판단 1. 입자 수명이 SubUV 프레임을 고를 때는 일반 UV 시퀀스·루프·간격의 자동 진행을 함께 편집할 수 없다. 이 세 조작을 비활성화한 뒤 타일 크기 입력을 따로 그린다.
	if (Detail.Particle.bSubUVOverLife)
	{
		ImGui::BeginDisabled();
	}

	bChanged |= ImGui::Checkbox("UV Sequence", &Detail.UV.bSequence);
	bChanged |= ImGui::Checkbox("UV Loop", &Detail.UV.bLoop);
	bChanged |= ImGui::DragFloat(
		"Sequence Term",
		&Detail.UV.fSequenceTerm,
		0.001f,
		0.001f,
		60.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);

	if (Detail.Particle.bSubUVOverLife)
	{
		ImGui::EndDisabled();
	}

	bool_t bTileChanged =
		ImGui::DragInt("UV Tile Columns", &Detail.UV.iTileColumns, 0.1f, 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp);

	bTileChanged |=
		ImGui::DragInt("UV Tile Rows", &Detail.UV.iTileRows, 0.1f, 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp);

	const int32_t iMaximumTile = (std::max)(0, Detail.UV.iTileColumns * Detail.UV.iTileRows - 1);

	if (Detail.Particle.bSubUVOverLife)
	{
		ImGui::BeginDisabled();
	}

	bTileChanged |= ImGui::DragInt(
		"UV Tile Index",
		&Detail.UV.iTileIndex,
		0.1f,
		0,
		iMaximumTile,
		"%d",
		ImGuiSliderFlags_AlwaysClamp);

	if (Detail.Particle.bSubUVOverLife)
	{
		ImGui::EndDisabled();
	}

	Detail.UV.iTileIndex = std::clamp(Detail.UV.iTileIndex, 0, iMaximumTile);
	bChanged |= bTileChanged;
}

// 현재 도구 창에 “Keyframes” 항목을 구성해 표시한다.
void CEffect_Tool::Render_UVKeyframes(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	EFFECT_UV_DESC& UV = Element.Detail.UV;

	if (!UV.bSequence || UV.iTileColumns <= 0 || UV.iTileRows <= 0)
	{
		return;
	}

	const auto Base = ranges::find(Element.ResourceBindings, "base", &EFFECT_RESOURCE_BINDING_DESC::strSlotId);

	if (Base == Element.ResourceBindings.end())
	{

		return;
	}

	const CEffectThumbnailCache::RESULT Thumbnail =
		m_pThumbnailCache->Request(Base->strAssetId, EFFECT_RESOURCE_FILE_KIND::TEXTURE);

	if (nullptr == Thumbnail.pTextureView)
	{

		return;
	}

	ImGui::SeparatorText("Keyframes");

	const int64_t iTotal = static_cast<int64_t>(UV.iTileColumns) * UV.iTileRows;
	const int32_t iVisible = static_cast<int32_t>((std::min<int64_t>)(iTotal, 64));

	for (int32_t iTile = 0; iTile < iVisible; ++iTile)
	{
		if (0 != iTile % 8)
		{
			ImGui::SameLine();
		}

		ImGui::PushID(iTile);

		const int32_t iColumn = iTile % UV.iTileColumns;
		const int32_t iRow = iTile / UV.iTileColumns;
		const ImVec2 UV0(static_cast<float>(iColumn) / UV.iTileColumns, static_cast<float>(iRow) / UV.iTileRows);
		const ImVec2 UV1(
			static_cast<float>(iColumn + 1) / UV.iTileColumns,
			static_cast<float>(iRow + 1) / UV.iTileRows);
		const ImVec4 Border = iTile == UV.iTileIndex ? ImVec4(0.2f, 0.75f, 1.f, 1.f) : ImVec4(0.f, 0.f, 0.f, 0.f);
		ImGui::Image(Thumbnail.pTextureView, ImVec2(42.f, 42.f), UV0, UV1, ImVec4(1.f, 1.f, 1.f, 1.f), Border);

		if (ImGui::IsItemClicked())
		{
			UV.iTileIndex = iTile;
			bool_t bCommitted = false;

			if (m_ActiveDocument.has_value())
			{
				EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

				for (EFFECT_ELEMENT_DESC& Active : Staged.Elements)
				{
					// 판단 1. 이번 순회의 ID 기준은 Element이다. Active.strElementId 값이 다르면 이 항목을 건너뛴다.
					if (Active.strElementId != Element.strElementId)
					{
						continue;
					}

					Active.Detail.UV.iTileIndex = iTile;
					bCommitted = Try_CommitDocument(std::move(Staged));
					break;
				}
			}

			if (bCommitted)
			{
				const bool_t bWasPlaying = m_Preview.bPlaying;

				Start_WorldPreviewFromBeginning();

				if (!bWasPlaying)
				{
					m_Preview.bPlaying = false;
					Set_SynchronizedAnimationPaused(true);
				}
			}
			else
			{
				bChanged = true;
			}
		}

		ImGui::PopID();
	}
}

// “Life Time” 편집 컨트롤을 Detail.Timing.fLifeTimeSeconds에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffect_Tool::Render_TimingDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	if (!ImGui::CollapsingHeader("Timing", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	EFFECT_DETAIL_DESC& Detail = Element.Detail;
	bChanged |= ImGui::DragFloat(
		"Life Time",
		&Detail.Timing.fLifeTimeSeconds,
		0.01f,
		0.001f,
		60.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	bChanged |= ImGui::DragFloat(
		"Start Delay Timer",
		&Detail.Timing.fStartDelaySeconds,
		0.01f,
		0.f,
		60.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);

	const f32_t fNativeEmitterDelay = Element.SourceRecipe.bEnabled ? Element.SourceRecipe.fEmitterDelaySeconds : 0.f;
	const f32_t fEmitterStart = Detail.Timing.fStartDelaySeconds + fNativeEmitterDelay;

	const bool_t bSupportsSeparateTransformMotion =
		Element.eKind == EFFECT_ELEMENT_KIND::MESH ||
		Resolve_AuthoringFamily(Element) == EFFECT_AUTHORING_FAMILY::MESH_PARTICLE;

	if (bSupportsSeparateTransformMotion)
	{
		bool_t bSeparateTransformMotion = Detail.Timing.fTransformMotionDurationSeconds > 0.f;

		// 판단 1. ‘Separate Transform Motion From Life’의 값이 실제로 바뀐 경우에만 bChanged에 true 값을 저장한다.
		if (ImGui::Checkbox("Separate Transform Motion From Life", &bSeparateTransformMotion))
		{
			Detail.Timing.fTransformMotionDurationSeconds =
				bSeparateTransformMotion ? Detail.Timing.fLifeTimeSeconds : 0.f;
			bChanged = true;
		}

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Freezes the Element root position, rotation, scale, velocity, and revolution when Motion Duration ends. Particle Initial Velocity and Acceleration keep their own particle-life clock.");
		}

		if (bSeparateTransformMotion)
		{
			f32_t& fMotionDuration = Detail.Timing.fTransformMotionDurationSeconds;

			if (fMotionDuration > Detail.Timing.fLifeTimeSeconds)
			{
				fMotionDuration = Detail.Timing.fLifeTimeSeconds;
				bChanged = true;
			}

			f32_t fHoldAfterMotion = (std::max)(0.f, Detail.Timing.fLifeTimeSeconds - fMotionDuration);

			if (ImGui::DragFloat(
					"Motion Duration",
					&fMotionDuration,
					0.01f,
					0.001f,
					(std::max)(0.001f, 60.f - fHoldAfterMotion),
					"%.3f",
					ImGuiSliderFlags_AlwaysClamp))
			{
				Detail.Timing.fLifeTimeSeconds = fMotionDuration + fHoldAfterMotion;
				bChanged = true;
			}

			const f32_t fMaximumHold = (std::max)(0.f, 60.f - fMotionDuration);

			if (ImGui::DragFloat(
					"Hold After Motion",
					&fHoldAfterMotion,
					0.01f,
					0.f,
					fMaximumHold,
					"%.3f",
					ImGuiSliderFlags_AlwaysClamp))
			{
				Detail.Timing.fLifeTimeSeconds = fMotionDuration + fHoldAfterMotion;
				bChanged = true;
			}
		}
	}

	if (Element.eKind == EFFECT_ELEMENT_KIND::MESH || Element.eKind == EFFECT_ELEMENT_KIND::SPRITE)
	{
		bChanged |= ImGui::DragFloat(
			"After Image Timer",
			&Detail.Timing.fAfterImageSeconds,
			0.01f,
			0.f,
			60.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
	}

	if (Is_SourceParticleCarrier(Element))
	{

		const f32_t fMotionDuration = Detail.Timing.fTransformMotionDurationSeconds > 0.f
										  ? Detail.Timing.fTransformMotionDurationSeconds
										  : Detail.Timing.fLifeTimeSeconds;

		if (Detail.LinearLerp.bScale && fNativeEmitterDelay >= fMotionDuration)
		{
		}
	}
	else if (Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE)
	{
	}

	bChanged |= ImGui::SliderFloat("Dissolve Start", &Detail.Timing.fDissolveStartNormalized, 0.f, 1.f);
}

void CEffect_Tool::Render_DecalReceiver(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{
	EFFECT_DECAL_DETAIL_DESC& Decal = Element.Detail.Decal;
	static const char* const s_ReceiverLabels[] = {"All Opaque (legacy)", "Upward Surfaces"};
	int32_t iReceiver = static_cast<int32_t>(Decal.eReceiverMode);

	// 판단 1. ‘Receiver’의 값이 실제로 바뀐 경우에만 Decal.eReceiverMode에
	// static_cast<EFFECT_DECAL_RECEIVER_MODE>(iReceiver) 값을 저장한다.
	if (ImGui::Combo("Receiver", &iReceiver, s_ReceiverLabels, IM_ARRAYSIZE(s_ReceiverLabels)))
	{
		Decal.eReceiverMode = static_cast<EFFECT_DECAL_RECEIVER_MODE>(iReceiver);
		Decal.fNormalCutoff = Decal.eReceiverMode == EFFECT_DECAL_RECEIVER_MODE::UPWARD_SURFACES ? 0.75f : -1.f;
		bChanged = true;
	}

	ImGui::BeginDisabled(Decal.eReceiverMode != EFFECT_DECAL_RECEIVER_MODE::UPWARD_SURFACES);
	bChanged |= ImGui::SliderFloat("Upward Normal Cutoff", &Decal.fNormalCutoff, 0.f, 1.f, "%.2f");
	ImGui::EndDisabled();
	bChanged |= ImGui::SliderFloat("Projection Edge Fade", &Decal.fEdgeFade, 0.f, 1.f, "%.2f");
}

// “Model Import Scale” 편집 컨트롤을 Element.Detail.Mesh.fModelPreScale에 연결해 입력값이 바뀐 프레임에 반영한다.
void CEffect_Tool::Render_SizeDetail(EFFECT_ELEMENT_DESC& Element, bool_t& bChanged)
{

	const bool_t bAuthoredSourceRibbon = Element.SourceRecipe.bEnabled &&
										 Element.SourceRecipe.bAuthoredModuleOverrides &&
										 Element.SourceRecipe.strRendererShape == "ribbon";
	const bool_t bSourceParticleCarrier = Is_SourceParticleCarrier(Element) || bAuthoredSourceRibbon;
	const bool_t bHasSizeSurface = Element.eKind == EFFECT_ELEMENT_KIND::MESH ||
								   Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE ||
								   Element.eKind == EFFECT_ELEMENT_KIND::DECAL ||
								   Element.eKind == EFFECT_ELEMENT_KIND::TRAIL || bSourceParticleCarrier;

	if (!bHasSizeSurface || !ImGui::CollapsingHeader(
								bSourceParticleCarrier ? "Playback Multipliers###SizeDetail" : "Size###SizeDetail",
								bSourceParticleCarrier ? ImGuiTreeNodeFlags_None : ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	if (bSourceParticleCarrier)
	{
		if (Element.SourceRecipe.strRendererShape == "mesh")
		{
			ImGui::SeparatorText("Mesh Carrier Geometry");
			bChanged |= ImGui::DragFloat(
				"Model Import Scale",
				&Element.Detail.Mesh.fModelPreScale,
				0.001f,
				0.0001f,
				100.f,
				"%.4f",
				ImGuiSliderFlags_AlwaysClamp);

			// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"Applied once to the WModel carrier. It is independent from the source particle Size multiplier below.");
			}
		}

		ImGui::SeparatorText("Evaluated Source Multipliers");
		EFFECT_PARTICLE_SOURCE_SCALE_DESC& Tuning = Element.Detail.Particle.SourceScale;
		bChanged |=
			ImGui::DragFloat("Count x", &Tuning.fCount, 0.01f, 0.01f, 16.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Scales time emission, bursts and the particle ceiling. Distance spacing is edited in Particle Settings.");
		}

		bChanged |= ImGui::DragFloat(
			bAuthoredSourceRibbon ? "Width x" : "Size x",
			&Tuning.fSize,
			0.01f,
			0.01f,
			16.f,
			"%.2f",
			ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Size x is a constant source multiplier (editor range 0.01-16); zero is invalid.\n"
				"For growth, set Transform > Scaling to a positive start (editor minimum 0.001), then enable Linear Lerp > Lerp Scaling and set Scaling End.\n"
				"Keep Timing > Motion Duration (or Life Time) longer than the native emitter delay so scaling continues after particles appear.");
		}

		bChanged |=
			ImGui::DragFloat("Life x", &Tuning.fLifeTime, 0.01f, 0.01f, 16.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Life x multiplies each source particle lifetime; 16 means 16 times, not 16 seconds.\n"
				"The editor and saved-document validator both allow up to 16x. Timing > Life Time is a separate duration in seconds.");
		}

		bChanged |=
			ImGui::DragFloat("Speed x", &Tuning.fSpeed, 0.01f, -16.f, 16.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Scales source spawn/base velocity. A later absolute VelocityOverLife or vector-field module may still own the final velocity.");
		}

		bChanged |=
			ImGui::DragFloat("Rotation x", &Tuning.fRotation, 0.01f, -16.f, 16.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		bChanged |= ImGui::DragFloat("Alpha x", &Tuning.fAlpha, 0.01f, 0.f, 16.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Scales source base alpha. A later absolute ColorOverLife module may still own the final alpha.");
		}

		// 판단 2. EFFECT_ELEMENT_KIND::DECAL 상태에 들어온 경우의 동작은 Render_DecalReceiver 호출로 처리한다.
		if (Element.eKind == EFFECT_ELEMENT_KIND::DECAL)
		{
			ImGui::SeparatorText("Decal Projection");
			bChanged |= ImGui::DragFloat(
				"Projection Depth",
				&Element.Detail.Decal.fDepth,
				0.01f,
				0.001f,
				1000.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp);

			// 판단 2-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"Projection depth is a working Decal overlay. Source Size x owns the projected width and height.");
			}

			Render_DecalReceiver(Element, bChanged);
		}

		// 판단 3. ‘Reset Source Playback Tuning’에 선택 입력이 들어온 프레임에만 Tuning에
		// EFFECT_PARTICLE_SOURCE_SCALE_DESC{} 값을 저장한다.
		if (!Tuning.Is_Default() && ImGui::Button("Reset Source Playback Tuning"))
		{
			Tuning = EFFECT_PARTICLE_SOURCE_SCALE_DESC{};
			bChanged = true;
		}

		return;
	}

	if (Element.eKind == EFFECT_ELEMENT_KIND::MESH ||
		(Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE &&
		 Resolve_AuthoringFamily(Element) == EFFECT_AUTHORING_FAMILY::MESH_PARTICLE))
	{
		if (Element.eKind == EFFECT_ELEMENT_KIND::MESH)
		{
			bChanged |= ImGui::Checkbox("Inherit Parent Rotation", &Element.Detail.Mesh.bInheritParentRotation);
		}

		bChanged |= ImGui::DragFloat(
			"Model Import Scale",
			&Element.Detail.Mesh.fModelPreScale,
			0.001f,
			0.0001f,
			100.f,
			"%.4f",
			ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Applied once when the WModel is loaded. Valtan Effect WModels commonly use 0.01; particle size remains a separate authored or source-tuning axis.");
		}
	}

	if (Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE)
	{
		bChanged |= DragFloat2("Start Size", Element.Detail.Particle.vStartSize, 0.01f, 0.001f, 100.f);
		bChanged |= DragFloat2("End Size", Element.Detail.Particle.vEndSize, 0.01f, 0.f, 100.f);
	}
	else if (Element.eKind == EFFECT_ELEMENT_KIND::DECAL)
	{
		bChanged |= DragFloat2("Decal Size", Element.Detail.Decal.vSize, 0.01f, 0.001f, 1000.f);
		bChanged |= ImGui::DragFloat(
			"Projection Depth",
			&Element.Detail.Decal.fDepth,
			0.01f,
			0.001f,
			1000.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		Render_DecalReceiver(Element, bChanged);
	}
	else if (Element.eKind == EFFECT_ELEMENT_KIND::TRAIL)
	{
		bChanged |= ImGui::DragFloat(
			"Start Width",
			&Element.Detail.Trail.fStartWidth,
			0.01f,
			0.001f,
			100.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		bChanged |= ImGui::DragFloat(
			"End Width",
			&Element.Detail.Trail.fEndWidth,
			0.01f,
			0.f,
			100.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
	}
}

// 활성 소스가 런타임 시각 프로그램일 때 실행 증거와 유지된 제한 정보를 도구의 상세 트리에 표시한다.
using EVIDENCE_FIELDS = vector<pair<string, string>>;

static void Append_EvidenceText(EVIDENCE_FIELDS& Fields, const string_view strLabel, const string& strValue)
{
	if (!strValue.empty())
	{
		Fields.emplace_back(string(strLabel), strValue);
	}
}

static void Append_EvidenceUnsigned(EVIDENCE_FIELDS& Fields, const string_view strLabel, const uint64_t iValue)
{
	if (0u != iValue)
	{
		Fields.emplace_back(string(strLabel), std::to_string(iValue));
	}
}

static void Append_EvidenceNumber(EVIDENCE_FIELDS& Fields, const string_view strLabel, const double fValue)
{
	if (0.0 == fValue)
	{
		return;
	}

	ostringstream Text;
	Text << fValue;
	Fields.emplace_back(string(strLabel), Text.str());
}

static void Append_EvidenceFlag(EVIDENCE_FIELDS& Fields, const string_view strLabel, const bool_t bValue)
{
	Fields.emplace_back(string(strLabel), bValue ? "true" : "false");
}

static void Render_EvidenceFields(const char_t* pTableId, const EVIDENCE_FIELDS& Fields)
{
	if (Fields.empty() || !ImGui::BeginTable(
							  pTableId,
							  2,
							  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
	{
		return;
	}

	ImGui::TableSetupColumn("Typed field", ImGuiTableColumnFlags_WidthFixed, 124.f);
	ImGui::TableSetupColumn("Exact value", ImGuiTableColumnFlags_WidthStretch);
	ImGui::TableHeadersRow();

	for (const auto& [strLabel, strValue] : Fields)
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::TextUnformatted(strLabel.c_str());
		ImGui::TableSetColumnIndex(1);
		ImGui::TextWrapped("%s", strValue.c_str());
	}

	ImGui::EndTable();
}

static void Render_EvidenceResources(
	const char_t* pSectionId, const vector<EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW>& Resources)
{
	if (Resources.empty())
	{
		return;
	}

	const string Header = string(pSectionId) + " (" + std::to_string(Resources.size()) + ")";

	if (!ImGui::TreeNodeEx(Header.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	for (size_t iResource = 0u; iResource < Resources.size(); ++iResource)
	{
		const EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW& Resource = Resources[iResource];
		EVIDENCE_FIELDS Fields;

		Append_EvidenceText(Fields, "Role", Resource.strRole);
		Append_EvidenceText(Fields, "Slot ID", Resource.strSlotId);
		Append_EvidenceText(Fields, "Asset ID", Resource.strAssetId);
		Append_EvidenceText(Fields, "Resolution", Resource.strResolutionStatus);
		Append_EvidenceText(Fields, "Raw SHA-256", Resource.strRawSha256);
		Append_EvidenceUnsigned(Fields, "Byte count", Resource.iByteCount);
		Append_EvidenceText(Fields, "Shader register", Resource.strShaderRegister);
		Append_EvidenceText(Fields, "Source channel", Resource.strSourceChannel);

		if (Fields.empty())
		{
			continue;
		}

		ImGui::PushID(static_cast<int>(iResource));

		const string Label = "Resource " + std::to_string(iResource + 1u) +
							 (Resource.strRole.empty() ? string{} : ": " + Resource.strRole);

		if (ImGui::TreeNodeEx(Label.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
		{
			Render_EvidenceFields("resource_evidence", Fields);
			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

static void Render_EvidenceLimits(const vector<string>& Limitations)
{
	for (const string& strLimitation : Limitations)
	{
		if (!strLimitation.empty())
		{
			ImGui::BulletText("%s", strLimitation.c_str());
		}
	}
}

void CEffect_Tool::Render_SelectedVisualProgramEvidence() const
{
	if (EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM != m_eActiveDocumentSource ||
		nullptr == m_pSelectedVisualSourceProjection || m_EffectDetail.strSelectedRuntimeOccurrenceEffectId.empty() ||
		m_EffectDetail.strSelectedRuntimeOccurrenceId.empty() ||
		m_EffectDetail.strSelectedRuntimeOccurrenceElementId.empty())
	{
		return;
	}

	const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION& Projection = *m_pSelectedVisualSourceProjection;
	const EFFECT_VISUAL_PROGRAM_ROW* pVisualRow =
		Projection.Find_RowByOccurrenceId(m_EffectDetail.strSelectedRuntimeOccurrenceId);
	const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* pSupplemental =
		Projection.Find_SupplementalElementByOccurrenceId(m_EffectDetail.strSelectedRuntimeOccurrenceId);
	const bool_t bSelectedTargetMatches =
		m_EffectDetail.strSelectedElementId == m_EffectDetail.strSelectedRuntimeOccurrenceElementId;
	const bool_t bVisualMatches =
		bSelectedTargetMatches && nullptr != pVisualRow &&
		Projection.Get_EffectAssetId() == m_EffectDetail.strSelectedRuntimeOccurrenceEffectId &&
		pVisualRow->Selector.strEffectAssetId == m_EffectDetail.strSelectedRuntimeOccurrenceEffectId &&
		pVisualRow->Selector.strOccurrenceId == m_EffectDetail.strSelectedRuntimeOccurrenceId &&
		pVisualRow->strRowSha256 == m_EffectDetail.strSelectedRuntimeOccurrenceRowSha256 &&
		pVisualRow->TargetIdentity.has_value() &&
		pVisualRow->TargetIdentity->strTargetElementId == m_EffectDetail.strSelectedRuntimeOccurrenceElementId &&
		pVisualRow->SourceIdentity.strSourceRecordId == m_EffectDetail.strSelectedRuntimeOccurrenceEmitterPath;
	const bool_t bSupplementalMatches =
		bSelectedTargetMatches && nullptr != pSupplemental &&
		Projection.Get_EffectAssetId() == m_EffectDetail.strSelectedRuntimeOccurrenceEffectId &&
		pSupplemental->Selector.strEffectAssetId == m_EffectDetail.strSelectedRuntimeOccurrenceEffectId &&
		pSupplemental->Selector.strOccurrenceId == m_EffectDetail.strSelectedRuntimeOccurrenceId &&
		pSupplemental->strRowSha256 == m_EffectDetail.strSelectedRuntimeOccurrenceRowSha256 &&
		pSupplemental->TargetIdentity.strTargetElementId == m_EffectDetail.strSelectedRuntimeOccurrenceElementId &&
		pSupplemental->strSourceRecordId == m_EffectDetail.strSelectedRuntimeOccurrenceEmitterPath;

	ImGui::SeparatorText("Read-only Exact Source Evidence");
	ImGui::TextDisabled(
		"Immutable Visual Program packet data. Standard authored Mesh/Base/Noise/Mask/Emissive/Dissolve slots are edited separately below.");

	if (bVisualMatches == bSupplementalMatches)
	{
		ImGui::TextWrapped(
			"Evidence unavailable: the selected occurrence/target stable identity no longer resolves to exactly one admitted packet row.");
		return;
	}

	EVIDENCE_FIELDS Identity;

	Append_EvidenceText(Identity, "Effect asset ID", m_EffectDetail.strSelectedRuntimeOccurrenceEffectId);
	Append_EvidenceText(Identity, "Occurrence ID", m_EffectDetail.strSelectedRuntimeOccurrenceId);
	Append_EvidenceText(Identity, "Target element ID", m_EffectDetail.strSelectedRuntimeOccurrenceElementId);
	Append_EvidenceText(Identity, "Row SHA-256", m_EffectDetail.strSelectedRuntimeOccurrenceRowSha256);
	Append_EvidenceText(Identity, "Source record ID", m_EffectDetail.strSelectedRuntimeOccurrenceEmitterPath);

	if (bVisualMatches)
	{
		Append_EvidenceText(Identity, "Selector SHA-256", pVisualRow->Selector.strSelectorSha256);
		Append_EvidenceText(Identity, "Source row ID", pVisualRow->SourceIdentity.strSourceRowId);
		Append_EvidenceText(Identity, "Source row SHA-256", pVisualRow->SourceIdentity.strSourceRowSha256);
		Append_EvidenceText(Identity, "Source record SHA-256", pVisualRow->SourceIdentity.strSourceRecordSha256);
		Append_EvidenceText(Identity, "Source recipe SHA-256", pVisualRow->SourceIdentity.strSourceRecipeSha256);
		Append_EvidenceText(Identity, "Module closure SHA-256", pVisualRow->SourceIdentity.strModuleClosureSha256);
		Append_EvidenceUnsigned(Identity, "Module count", pVisualRow->SourceIdentity.iModuleCount);
		Append_EvidenceText(Identity, "Target record SHA-256", pVisualRow->TargetIdentity->strTargetRecordSha256);
		Append_EvidenceText(
			Identity,
			"Target payload raw SHA-256",
			pVisualRow->TargetIdentity->strTargetPayloadRawSha256);
	}
	else
	{
		Append_EvidenceText(Identity, "Selector SHA-256", pSupplemental->Selector.strSelectorSha256);
		Append_EvidenceText(Identity, "Source record SHA-256", pSupplemental->strSourceRecordSha256);
		Append_EvidenceText(Identity, "Source payload raw SHA-256", pSupplemental->strSourcePayloadRawSha256);
		Append_EvidenceText(Identity, "Target record SHA-256", pSupplemental->TargetIdentity.strTargetRecordSha256);
		Append_EvidenceText(
			Identity,
			"Target payload raw SHA-256",
			pSupplemental->TargetIdentity.strTargetPayloadRawSha256);
	}

	Render_EvidenceFields("selected_visual_identity", Identity);

	if (bVisualMatches)
	{
		Render_EvidenceResources("Row.Resources", pVisualRow->Resources);

		if (!pVisualRow->LocalDecalPacket.has_value())
		{
			return;
		}

		const EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_PACKET& Packet = *pVisualRow->LocalDecalPacket;
		EVIDENCE_FIELDS PacketFields;

		Append_EvidenceUnsigned(PacketFields, "Packet version", Packet.iPacketVersion);
		Append_EvidenceText(PacketFields, "Adapter ID", Packet.strAdapterId);
		Append_EvidenceFlag(PacketFields, "Bounded semantic replay", Packet.bBoundedSemanticReplay);
		Append_EvidenceFlag(PacketFields, "Native execution", Packet.bNativeExecution);
		Append_EvidenceFlag(PacketFields, "Native vertex factory admitted", Packet.bNativeVertexFactoryAdmitted);
		Append_EvidenceFlag(PacketFields, "Native MRT admitted", Packet.bNativeMrtAdmitted);
		Append_EvidenceText(PacketFields, "Runtime carrier", Packet.strRuntimeCarrier);
		Append_EvidenceText(PacketFields, "Native VF candidate", Packet.strNativeVertexFactoryCandidate);
		Append_EvidenceText(PacketFields, "Native VS SHA-256", Packet.strNativeVertexShaderSha256);
		Append_EvidenceText(PacketFields, "Native PS SHA-256", Packet.strNativePixelShaderSha256);
		Append_EvidenceText(PacketFields, "Render profile", Packet.strRenderProfile);
		Append_EvidenceText(PacketFields, "Rasterizer state", Packet.strRasterizerState);
		Append_EvidenceText(PacketFields, "Depth stencil state", Packet.strDepthStencilState);
		Append_EvidenceText(PacketFields, "Blend state", Packet.strBlendState);
		Append_EvidenceUnsigned(PacketFields, "Texture lane count", Packet.iTextureLaneCount);
		Append_EvidenceUnsigned(PacketFields, "Texture mask", Packet.iTextureMask);
		Append_EvidenceText(PacketFields, "Packet SHA-256", Packet.strPacketSha256);

		// 판단 1. ‘LocalDecal packet’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::TreeNodeEx("LocalDecal packet", ImGuiTreeNodeFlags_DefaultOpen))
		{
			Render_EvidenceFields("local_decal_packet", PacketFields);

			for (size_t iSrv = 0u; iSrv < Packet.Srvs.size(); ++iSrv)
			{
				const EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_SRV& Srv = Packet.Srvs[iSrv];
				EVIDENCE_FIELDS SrvFields;

				Append_EvidenceText(SrvFields, "Role", Srv.strRole);
				Append_EvidenceText(SrvFields, "Asset ID", Srv.strAssetId);
				Append_EvidenceText(SrvFields, "Raw SHA-256", Srv.strRawSha256);
				Append_EvidenceUnsigned(SrvFields, "Byte count", Srv.iByteCount);
				Append_EvidenceText(SrvFields, "Shader register", Srv.strShaderRegister);
				Append_EvidenceText(SrvFields, "Source channel", Srv.strSourceChannel);
				Append_EvidenceText(SrvFields, "Runtime sampler", Srv.strRuntimeSamplerRegister);
				Append_EvidenceText(SrvFields, "Source sampler evidence", Srv.strSourceSamplerEvidence);
				Append_EvidenceText(SrvFields, "Sampler policy", Srv.strSamplerPolicy);
				Append_EvidenceText(SrvFields, "Linear format", Srv.strLinearFormat);

				if (!SrvFields.empty())
				{
					Append_EvidenceFlag(SrvFields, "sRGB", Srv.bSrgb);
				}

				Append_EvidenceUnsigned(SrvFields, "Width", Srv.iWidth);
				Append_EvidenceUnsigned(SrvFields, "Height", Srv.iHeight);
				Append_EvidenceUnsigned(SrvFields, "Mip count", Srv.iMipCount);
				Append_EvidenceUnsigned(SrvFields, "Array size", Srv.iArraySize);

				if (SrvFields.empty())
				{
					continue;
				}

				ImGui::PushID(static_cast<int>(iSrv));

				const string Label =
					"SRV " + std::to_string(iSrv) + (Srv.strRole.empty() ? string{} : ": " + Srv.strRole);

				if (ImGui::TreeNodeEx(Label.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
				{
					Render_EvidenceFields("local_decal_srv", SrvFields);
					ImGui::TreePop();
				}

				ImGui::PopID();
			}

			Render_EvidenceLimits(Packet.PreservedLimitations);
			ImGui::TreePop();
		}

		return;
	}

	Render_EvidenceResources("Supplemental Resources", pSupplemental->Resources);
	EVIDENCE_FIELDS SupplementalFields;

	Append_EvidenceText(SupplementalFields, "Adapter ID", pSupplemental->strAdapterId);
	Append_EvidenceText(SupplementalFields, "Packet layout", pSupplemental->strPacketLayout);
	Append_EvidenceText(SupplementalFields, "Fidelity", pSupplemental->strFidelity);
	Append_EvidenceText(SupplementalFields, "Stage ID", pSupplemental->strStageId);
	Append_EvidenceText(SupplementalFields, "Source event ID", pSupplemental->strSourceEventId);
	Append_EvidenceNumber(SupplementalFields, "Source timeline seconds", pSupplemental->fSourceTimelineSeconds);
	Append_EvidenceNumber(SupplementalFields, "Local time seconds", pSupplemental->fLocalTimeSeconds);
	Append_EvidenceNumber(SupplementalFields, "Duration seconds", pSupplemental->fDurationSeconds);
	Render_EvidenceFields("supplemental_row_packet", SupplementalFields);

	if (pSupplemental->CascadeRibbonPacket.has_value())
	{
		const EFFECT_VISUAL_PROGRAM_CASCADE_RIBBON_PACKET& Packet = *pSupplemental->CascadeRibbonPacket;
		EVIDENCE_FIELDS Fields;

		Append_EvidenceUnsigned(Fields, "Packet version", Packet.iPacketVersion);
		Append_EvidenceText(Fields, "Adapter ID", Packet.strAdapterId);
		Append_EvidenceFlag(Fields, "Bounded semantic replay", Packet.bBoundedSemanticReplay);
		Append_EvidenceFlag(Fields, "Native execution", Packet.bNativeExecution);
		Append_EvidenceText(Fields, "Runtime carrier", Packet.strRuntimeCarrier);
		Append_EvidenceText(Fields, "TypeData stable ID", Packet.strTypeDataStableId);
		Append_EvidenceText(Fields, "TypeData class", Packet.strTypeDataClassName);
		Append_EvidenceText(Fields, "TypeData object path", Packet.strTypeDataObjectPath);
		Append_EvidenceText(Fields, "TypeData module SHA-256", Packet.strTypeDataModuleSha256);
		Append_EvidenceText(Fields, "Resolved renderer", Packet.strResolvedRendererShape);
		Append_EvidenceNumber(Fields, "Tiling distance", Packet.fTilingDistance);
		Append_EvidenceNumber(Fields, "Distance tessellation step", Packet.fDistanceTessellationStepSize);
		Append_EvidenceNumber(Fields, "Tangent tessellation scalar", Packet.fTangentTessellationScalar);
		Append_EvidenceUnsigned(Fields, "Operational max points", Packet.iOperationalMaxPoints);
		Append_EvidenceText(Fields, "Source recipe SHA-256", Packet.strSourceRecipeSha256);
		Append_EvidenceText(Fields, "Module closure SHA-256", Packet.strModuleClosureSha256);
		Append_EvidenceUnsigned(Fields, "Module count", Packet.iModuleCount);
		Append_EvidenceText(Fields, "Packet SHA-256", Packet.strPacketSha256);

		if (ImGui::TreeNodeEx("CascadeRibbon packet", ImGuiTreeNodeFlags_DefaultOpen))
		{
			Render_EvidenceFields("cascade_ribbon_packet", Fields);
			Render_EvidenceLimits(Packet.PreservedLimitations);
			ImGui::TreePop();
		}
	}

	if (pSupplemental->AnimationTrailPacket.has_value())
	{
		const EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_PACKET& Packet = *pSupplemental->AnimationTrailPacket;
		EVIDENCE_FIELDS Fields;

		Append_EvidenceUnsigned(Fields, "Packet version", Packet.iPacketVersion);
		Append_EvidenceText(Fields, "Adapter ID", Packet.strAdapterId);
		Append_EvidenceFlag(Fields, "Bounded semantic replay", Packet.bBoundedSemanticReplay);
		Append_EvidenceFlag(Fields, "Native execution", Packet.bNativeExecution);
		Append_EvidenceText(Fields, "Runtime carrier", Packet.strRuntimeCarrier);
		Append_EvidenceText(Fields, "Source notify type", Packet.strSourceNotifyType);
		Append_EvidenceText(Fields, "Source event ID", Packet.strSourceEventId);
		Append_EvidenceText(Fields, "Source event record SHA-256", Packet.strSourceEventRecordSha256);
		Append_EvidenceText(Fields, "Source asset", Packet.strSourceAsset);
		Append_EvidenceText(Fields, "Clip", Packet.strClip);
		Append_EvidenceNumber(Fields, "Local time seconds", Packet.fLocalTimeSeconds);
		Append_EvidenceNumber(Fields, "Global time seconds", Packet.fGlobalTimeSeconds);
		Append_EvidenceNumber(Fields, "Duration seconds", Packet.fDurationSeconds);
		Append_EvidenceText(Fields, "Target element ID", Packet.strTargetElementId);
		Append_EvidenceText(Fields, "Packet SHA-256", Packet.strPacketSha256);

		if (ImGui::TreeNodeEx("AnimationTrail packet", ImGuiTreeNodeFlags_DefaultOpen))
		{
			Render_EvidenceFields("animation_trail_packet", Fields);
			Render_EvidenceLimits(Packet.PreservedLimitations);
			ImGui::TreePop();
		}
	}
}

void CEffect_Tool::Render_SelectionPath() const
{
	if (!m_ActiveDocument.has_value())
	{
		return;
	}

	ImGui::SeparatorText("Selection");

	const char* pSelectionLevel = "None";

	// 판단 1. 활성 문서가 있으면 선택한 요소·모델 큐의 경로와 식별 정보를 상세 패널에 표시한다.
	switch (m_EffectDetail.eSelection)
	{
	case EFFECT_DETAIL_SELECTION::SKILL:
		pSelectionLevel = "Skill";
		break;
	case EFFECT_DETAIL_SELECTION::PARTICLE_SYSTEM:
		pSelectionLevel = "Particle System";
		break;
	case EFFECT_DETAIL_SELECTION::COMPONENT:
		pSelectionLevel = "Component";
		break;
	case EFFECT_DETAIL_SELECTION::EMITTER:
		pSelectionLevel = "Emitter";
		break;
	case EFFECT_DETAIL_SELECTION::SOURCE_MODULE:
		pSelectionLevel = "Module";
		break;
	case EFFECT_DETAIL_SELECTION::ELEMENT:
		pSelectionLevel = "Element";
		break;
	case EFFECT_DETAIL_SELECTION::MODEL_CUE:
		pSelectionLevel = "Model / Summon";
		break;
	case EFFECT_DETAIL_SELECTION::NONE:
	case EFFECT_DETAIL_SELECTION::END:
	default:
		break;
	}

	ImGui::Text("Level: %s", pSelectionLevel);
	ImGui::TextWrapped("Skill / Document: %s", m_ActiveDocument->strEffectAssetId.c_str());

	if (m_ProductPreview.has_value())
	{
		const PLAYER_SKILL_DEFINITION* pSkill = CPlayerSkillCatalog::Find_ById(m_ProductPreview->iSkillId);

		if (nullptr != pSkill && pSkill->eCharacterClass == m_ProductPreview->eCharacterClass)
		{
			const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& ProductCue = m_ProductPreview->ProductCue;
			ImGui::TextWrapped(
				"Product Skill: #%u | Input %s | Required Stance %s",
				static_cast<uint32_t>(pSkill->iSkillId),
				pSkill->strInputSlot.c_str(),
				Tool_PlayerStanceLabel(pSkill->eRequiredStance));
			ImGui::TextWrapped(
				"Product Cue: Stage %zu / Clip %zu | %s @ %u ms | %s",
				ProductCue.iStageIndex + 1u,
				ProductCue.iStageClipIndex + 1u,
				ProductCue.Cue.strClipName.c_str(),
				ProductCue.Cue.iStartMs,
				ProductCue.Cue.strEffectAssetId.c_str());
			ImGui::TextDisabled(
				"Apply / Save replaces only this Product target at the current "
				"catalog revision. An active occurrence stays immutable; Restart "
				"or the next cast consumes it.");

			if (m_bBufferedComboTestActive && m_eBufferedComboTestClass == pSkill->eCharacterClass &&
				m_iBufferedComboTestSkillId == pSkill->iSkillId)
			{
				ImGui::TextColored(
					ImVec4(0.36f, 0.72f, 1.f, 1.f),
					"Animation Mode: Buffered Combo Test | %.3f s",
					m_fBufferedComboTestDurationSeconds);
				ImGui::TextDisabled(
					"The selected Product Effect stays occurrence-local; Play Full Effect returns to exact stage playback.");
			}
		}
	}

	if (!m_EffectDetail.strSelectedComponentId.empty())
	{
		ImGui::TextWrapped("Component: %s", m_EffectDetail.strSelectedComponentId.c_str());
	}

	if (!m_EffectDetail.strSelectedEmitterId.empty())
	{
		ImGui::TextWrapped("Emitter: %s", m_EffectDetail.strSelectedEmitterId.c_str());
	}

	if (!m_EffectDetail.strSelectedSourceModuleId.empty())
	{
		ImGui::TextWrapped("Module: %s", m_EffectDetail.strSelectedSourceModuleId.c_str());
	}

	if (EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection && !m_EffectDetail.strSelectedElementId.empty())
	{
		if (!m_EffectDetail.strSelectedElementGroupId.empty())
		{
			ImGui::TextWrapped("Group: %s", m_EffectDetail.strSelectedElementGroupId.c_str());
		}

		ImGui::TextWrapped("Element: %s", m_EffectDetail.strSelectedElementId.c_str());
	}

	if (EFFECT_DETAIL_SELECTION::MODEL_CUE == m_EffectDetail.eSelection &&
		!m_EffectDetail.strSelectedModelCueId.empty())
	{
		ImGui::TextWrapped("Model Cue: %s", m_EffectDetail.strSelectedModelCueId.c_str());
	}
}

// 화면의 “Select Particle System” 항목의 입력 분기에서 Try_SelectParticleSystem를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_SkillSelectionDetail()
{
	if (!m_ActiveDocument.has_value())
	{
		return;
	}

	const shared_ptr<const EFFECT_ASSEMBLY_DESC> Assembly =
		CEffectCatalog::Find_Assembly(m_ActiveDocument->strEffectAssetId);
	const PARTICLE_LAYER_SUMMARY Summary = Summarize_ParticleLayers(*m_ActiveDocument);
	size_t iEmitterCount = 0u;
	size_t iModuleCount = 0u;
	size_t iResourceCount = 0u;

	// 판단 1. Assembly의 참조를 얻은 경우에만 멤버 ComponentCues에 접근한다.
	if (nullptr != Assembly)
	{
		for (const EFFECT_COMPONENT_CUE_DESC& Cue : Assembly->ComponentCues)
		{
			const shared_ptr<const EFFECT_COMPONENT_DESC> Component =
				CEffectCatalog::Find_Component(Cue.strComponentAssetId);

			// 판단 1-1. Component의 멤버 Emitters에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (nullptr == Component)
			{
				continue;
			}

			iEmitterCount += Component->Emitters.size();

			for (const EFFECT_ELEMENT_DESC& Element : Component->Document.Elements)
			{
				iModuleCount += Element.SourceRecipe.Modules.size();
				iResourceCount += Element.ResourceBindings.size();
			}
		}
	}

	ImGui::Text(
		"Skill Effect: %s",
		FriendlyDocumentLabel(
			*m_ActiveDocument,
			m_ActiveDocument->strEffectAssetId,
			&m_ValtanPatternTree,
			&m_ValtanFullRestoreSourceClips)
			.c_str());
	ImGui::TextDisabled("Stable ID: %s", m_ActiveDocument->strEffectAssetId.c_str());
	ImGui::TextDisabled(
		"Timeline Cues %zu | Components %zu | Emitters %zu | Elements %zu",
		nullptr == Assembly ? 0u : Assembly->ComponentCues.size(),
		nullptr == Assembly ? 0u : Assembly->ComponentCues.size(),
		iEmitterCount,
		m_ActiveDocument->Elements.size());
	ImGui::TextDisabled(
		"Particle Source Systems %zu | Layers %zu | Resources %zu | Modules %zu",
		Summary.iSourceSystemCount,
		Summary.iLayerCount,
		iResourceCount,
		iModuleCount);
	ImGui::TextWrapped(
		"This is the complete Skill Effect. Select Particle System for aggregate "
		"multipliers, a Component for one source cue, an Emitter for renderer and "
		"particle controls, or a Module for the original Cascade values.");

	// 판단 2. ‘Select Particle System’에 선택 입력이 들어온 프레임에만 Try_SelectParticleSystem을 호출한다.
	if (Summary.iLayerCount > 0u && ImGui::Button("Select Particle System"))
	{
		Try_SelectParticleSystem(m_ActiveDocument->strEffectAssetId);
		return;
	}

	if (Summary.iLayerCount > 0u)
	{
		ImGui::SameLine();
	}

	ImGui::BeginDisabled(0u == iEmitterCount);

	if (ImGui::Button("Open First Emitter"))
	{
		Try_SelectFirstEmitter(m_ActiveDocument->strEffectAssetId, {});
	}

	ImGui::EndDisabled();
}

void CEffect_Tool::Render_ModelCueDetail()
{
	const EFFECT_MODEL_CUE_DESC* pCurrent = Find_SelectedModelCue();

	// 판단 1. pCurrent의 멤버 strCueId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pCurrent)
	{
		ImGui::TextDisabled("Select one row under Current Effect > Model / Summon.");
		return;
	}

	if (!m_EffectDetail.ModelCueDraft.has_value() || m_EffectDetail.ModelCueDraft->strCueId != pCurrent->strCueId)
	{
		m_EffectDetail.ModelCueDraft = *pCurrent;
		Copy_Buffer(
			m_EffectDetail.ModelCueAssetIdDraft.data(),
			m_EffectDetail.ModelCueAssetIdDraft.size(),
			pCurrent->strModelAssetId);
		Copy_Buffer(
			m_EffectDetail.ModelCueClipNameDraft.data(),
			m_EffectDetail.ModelCueClipNameDraft.size(),
			pCurrent->strClipName);
		m_EffectDetail.bModelCueDraftDirty = false;
		m_EffectDetail.strStatus.clear();
	}

	EFFECT_MODEL_CUE_DESC& Draft = *m_EffectDetail.ModelCueDraft;
	bool_t bChanged = ImGui::Checkbox("Visible", &Draft.bVisible);

	// 판단 2. ‘WModel’의 값이 실제로 바뀐 경우에만 Draft.strModelAssetId에 m_EffectDetail.ModelCueAssetIdDraft.data()
	// 값을 저장한다.
	if (ImGui::InputText(
			"WModel",
			m_EffectDetail.ModelCueAssetIdDraft.data(),
			m_EffectDetail.ModelCueAssetIdDraft.size()))
	{
		Draft.strModelAssetId = m_EffectDetail.ModelCueAssetIdDraft.data();
		bChanged = true;
	}

	if (ImGui::InputText(
			"Animation Clip",
			m_EffectDetail.ModelCueClipNameDraft.data(),
			m_EffectDetail.ModelCueClipNameDraft.size()))
	{
		Draft.strClipName = m_EffectDetail.ModelCueClipNameDraft.data();
		bChanged = true;
	}

	bChanged |= ImGui::DragFloat("Start Delay (Seconds)", &Draft.fStartDelaySeconds, 0.01f, 0.f, 30.f, "%.3f");
	bChanged |= ImGui::DragFloat("Duration (Seconds)", &Draft.fDurationSeconds, 0.01f, 0.001f, 30.f, "%.3f");

	if (ImGui::Checkbox("Loop Animation", &Draft.bLoop))
	{
		if (Draft.bLoop)
		{
			Draft.bHoldLastFrame = false;
		}

		bChanged = true;
	}

	ImGui::SameLine();

	if (ImGui::Checkbox("Hold Last Frame", &Draft.bHoldLastFrame))
	{
		if (Draft.bHoldLastFrame)
		{
			Draft.bLoop = false;
		}

		bChanged = true;
	}

	array<char_t, 257> animationSet{};

	Copy_Buffer(animationSet.data(), animationSet.size(), Draft.strAnimationSetAssetId);

	if (ImGui::InputText(
			"Animation Set Asset (Optional)",
			animationSet.data(),
			animationSet.size(),
			ImGuiInputTextFlags_EnterReturnsTrue))
	{
		Draft.strAnimationSetAssetId = animationSet.data();
		bChanged = true;
	}

	bool afterimageOnly = Draft.Afterimage.has_value();

	if (ImGui::Checkbox("Skeletal Afterimage Only", &afterimageOnly))
	{
		if (afterimageOnly)
		{
			Draft.Afterimage.emplace();
			Draft.Afterimage->fEmissionEndSeconds = Draft.fDurationSeconds;
			Draft.vColorMultiply = {1.8f, 1.8f, 1.8f, .38f};
		}
		else
		{
			Draft.Afterimage.reset();
		}

		bChanged = true;
	}

	if (Draft.Afterimage)
	{
		auto& history = *Draft.Afterimage;
		ImGui::TextDisabled("PROJECT_AUTHORED appearance; source notify controls emission timing.");
		bChanged |=
			ImGui::DragFloat("Emission Start (Cue Seconds)", &history.fEmissionStartSeconds, .001f, 0.f, 30.f, "%.4f");
		bChanged |=
			ImGui::DragFloat("Emission End (Cue Seconds)", &history.fEmissionEndSeconds, .001f, 0.f, 30.f, "%.4f");
		bChanged |=
			ImGui::DragFloat("Sample Interval (Seconds)", &history.fSampleIntervalSeconds, .005f, .005f, 2.f, "%.3f");
		bChanged |=
			ImGui::DragFloat("Sample Lifetime (Seconds)", &history.fSampleLifetimeSeconds, .01f, .005f, 2.f, "%.3f");
		int count = static_cast<int>(history.iMaxSamples);

		if (ImGui::SliderInt("Maximum Afterimages", &count, 1, 64))
		{
			history.iMaxSamples = static_cast<uint32_t>(count);
			bChanged = true;
		}

		bChanged |= ImGui::ColorEdit4(
			"Afterimage Color / Alpha",
			&Draft.vColorMultiply.x,
			ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
		bChanged |= ImGui::Checkbox("Sample Live Owner Outfit", &history.bLiveOwnerPose);

		if (history.bLiveOwnerPose)
		{
			bChanged |= ImGui::Checkbox("Only Local Player", &history.bOnlyLocalPlayer);
			bChanged |= ImGui::Checkbox("Capture First Pose", &history.bCaptureInitialPose);
			int part = static_cast<int>(history.iSourcePartType);

			if (ImGui::Combo(
					"Source Part Type",
					&part,
					"NONE / base outfit\0WP / socketed weapon\0ALL / outfit and weapon\0"))
			{
				history.iSourcePartType = static_cast<uint32_t>(part);
				bChanged = true;
			}
		}

		bChanged |=
			ImGui::DragFloat("Source Surface Color Intensity", &history.fSourceColorIntensity, .01f, 0.f, 100.f);
		bool endColor = history.EndColor.has_value();

		if (ImGui::Checkbox("Interpolate End Color", &endColor))
		{
			if (endColor)
			{
				history.EndColor = Draft.vColorMultiply;
			}
			else
			{
				history.EndColor.reset();
			}

			bChanged = true;
		}

		if (history.EndColor)
		{
			bChanged |= ImGui::ColorEdit4(
				"Afterimage End Color",
				&history.EndColor->x,
				ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
		}

		int axis = static_cast<int>(Draft.iRootMotionVerticalAxis);

		if (ImGui::SliderInt("Source Root Vertical Axis", &axis, 0, 2))
		{
			Draft.iRootMotionVerticalAxis = static_cast<uint32_t>(axis);
			bChanged = true;
		}

		bChanged |= ImGui::SliderFloat("Source Root Vertical Scale", &Draft.fRootMotionVerticalScale, 0.f, 1.f);
		ImGui::TextDisabled("Seek clears old history. Play records the actual sampled poses again.");
	}

	ImGui::TextDisabled("Owner axes: +X right, +Y up, +Z forward. Local position is in meters.");
	bChanged |= ImGui::DragFloat3("Local Position", &Draft.LocalTransform.vPosition.x, 0.01f);
	bChanged |= ImGui::DragFloat3("Local Rotation (Degrees)", &Draft.LocalTransform.vRotationDegrees.x, 0.25f);
	bChanged |= ImGui::DragFloat3("Local Scale", &Draft.LocalTransform.vScale.x, 0.01f, 0.0001f, 100.f);
	bChanged |= ImGui::DragFloat3("Local Velocity Per Second", &Draft.LocalTransform.vVelocityPerSecond.x, 0.01f);
	bChanged |=
		ImGui::DragFloat3("Local Rotation Per Second", &Draft.LocalTransform.vRevolutionDegreesPerSecond.x, 0.25f);

	if (ImGui::CollapsingHeader("Asset Pre-Transform"))
	{
		bChanged |= ImGui::DragFloat3("Asset Pre-Scale", &Draft.vAssetPreScale.x, 0.0001f, 0.000001f, 100.f, "%.6f");
		bChanged |= ImGui::DragFloat3("Asset Pre-Rotation", &Draft.vAssetPreRotationDegrees.x, 0.25f);
	}

	if (bChanged)
	{
		m_EffectDetail.bModelCueDraftDirty = true;
		m_EffectDetail.strStatus = "Live Model / Summon preview; Apply commits this draft to memory.";
		Stage_ModelCueDraftPreview();
	}

	ImGui::Separator();
	ImGui::BeginDisabled(!m_EffectDetail.bModelCueDraftDirty);

	if (ImGui::Button("Use Model Cue"))
	{
		EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

		if (!Apply_ModelCueDraft(Staged))
		{
			m_EffectDetail.strStatus = "Apply failed; the selected Model Cue is no longer present.";
		}
		else if (Try_CommitDocument(std::move(Staged)))
		{
			m_EffectDetail.bModelCueDraftDirty = false;

			if (const EFFECT_MODEL_CUE_DESC* pCommitted = Find_SelectedModelCue())
			{
				m_EffectDetail.ModelCueDraft = *pCommitted;
			}

			m_EffectDetail.strStatus = "Applied Model / Summon to active Document memory; Save required.";
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Revert Model Cue"))
	{
		m_EffectDetail.ModelCueDraft = *pCurrent;
		Copy_Buffer(
			m_EffectDetail.ModelCueAssetIdDraft.data(),
			m_EffectDetail.ModelCueAssetIdDraft.size(),
			pCurrent->strModelAssetId);
		Copy_Buffer(
			m_EffectDetail.ModelCueClipNameDraft.data(),
			m_EffectDetail.ModelCueClipNameDraft.size(),
			pCurrent->strClipName);
		m_EffectDetail.bModelCueDraftDirty = false;

		// 정지한 편집 timeline의 Revert는 별도 preview를 만들지 않는다.
		const bool deferPreview = !Has_ClassMovieContext() && m_Sequencer.pSequencer &&
								  !m_Sequencer.pSequencer->Is_Active() &&
								  m_Sequencer.pSequencer->Uses_Resource(
									  {EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId});

		if (!deferPreview)
		{
			Stage_WorldPreview(*m_ActiveDocument);
		}

		m_EffectDetail.strStatus = "Reverted the Model Cue draft.";
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Test Summon"))
	{
		Try_SoloModelCue(m_ActiveDocument->strEffectAssetId, Draft.strCueId);
	}

	if (!m_EffectDetail.strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_EffectDetail.strStatus.c_str());
	}
}

// 화면의 “Open First Emitter” 항목의 입력 분기에서 Try_SelectFirstEmitter를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ComponentSelectionDetail()
{
	const shared_ptr<const EFFECT_COMPONENT_DESC> Component =
		CEffectCatalog::Find_Component(m_EffectDetail.strSelectedComponentId);

	// 판단 1. Component의 멤버 Document에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Component)
	{
		ImGui::TextDisabled("Selected Component is no longer admitted.");
		return;
	}

	size_t iResourceCount = 0u;
	size_t iModuleCount = 0u;

	for (const EFFECT_ELEMENT_DESC& Element : Component->Document.Elements)
	{
		iResourceCount += Element.ResourceBindings.size();
		iModuleCount += Element.SourceRecipe.Modules.size();
	}

	ImGui::Text("Component: %s", Component->strDisplayName.c_str());
	ImGui::TextDisabled("Stable ID: %s", Component->strComponentAssetId.c_str());
	ImGui::TextDisabled(
		"Type: %s | Emitters %zu | Resources %zu | Modules %zu",
		Component->strComponentType.c_str(),
		Component->Emitters.size(),
		iResourceCount,
		iModuleCount);
	ImGui::TextDisabled("Source Group: %s", Component->strSourceGroupId.c_str());

	// 판단 2. ‘Source Nodes’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::TreeNode("Source Nodes"))
	{
		for (const string& Node : Component->SourceNodes)
		{
			ImGui::BulletText("%s", Node.c_str());
		}

		ImGui::TreePop();
	}

	ImGui::TextWrapped(
		"A Component owns the original Emitters in source order. "
		"Select an Emitter to edit its Renderer, Resource Set, and Module Stack.");
	ImGui::BeginDisabled(Component->Emitters.empty());

	if (ImGui::Button("Open First Emitter"))
	{
		Try_SelectFirstEmitter(m_ActiveDocument->strEffectAssetId, Component->strComponentAssetId);
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Test Component"))
	{
		EFFECT_DOCUMENT_DESC Preview = Component->Document;
		f32_t fCueOffset = 0.f;

		if (m_ActiveDocument.has_value())
		{
			const shared_ptr<const EFFECT_ASSEMBLY_DESC> Assembly =
				CEffectCatalog::Find_Assembly(m_ActiveDocument->strEffectAssetId);

			// 판단 3. Assembly의 참조를 얻은 경우에만 멤버 ComponentCues에 접근한다.
			if (nullptr != Assembly)
			{
				const auto Cue = ranges::find(
					Assembly->ComponentCues,
					m_EffectDetail.strSelectedComponentId,
					&EFFECT_COMPONENT_CUE_DESC::strComponentAssetId);

				if (Assembly->ComponentCues.end() != Cue)
				{
					fCueOffset = Cue->fStartDelaySeconds;
				}
			}
		}

		for (EFFECT_ELEMENT_DESC& Element : Preview.Elements)
		{
			Element.Detail.Timing.fStartDelaySeconds += fCueOffset;
		}

		Recalculate_PreviewDuration(Preview);

		if (Stage_WorldPreview(Preview))
		{
			m_Preview.fTimeSeconds = fCueOffset;
			m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
			m_Preview.strStatus = "Selected Component test staged at its Assembly cue.";
		}
	}
}

// 선택한 emitter의 구성요소 설명을 조회해 도구의 typed emitter 상세 화면을 구성한다.
void CEffect_Tool::Render_EmitterSelectionDetail()
{
	const shared_ptr<const EFFECT_COMPONENT_DESC> Component =
		CEffectCatalog::Find_Component(m_EffectDetail.strSelectedComponentId);

	// 판단 1. Component의 멤버 Emitters에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Component)
	{
		return;
	}

	const auto Emitter = ranges::find(
		Component->Emitters,
		m_EffectDetail.strSelectedEmitterId,
		&EFFECT_COMPONENT_EMITTER_DESC::strEmitterId);

	if (Component->Emitters.end() == Emitter)
	{
		return;
	}

	ImGui::Text("Emitter: %s", Emitter->strEmitterId.c_str());
	ImGui::TextDisabled(
		"Component: %s | Renderer: %s",
		Component->strComponentAssetId.c_str(),
		Emitter->strRendererType.c_str());
	ImGui::TextDisabled(
		"Source order %u | Resources %u | Modules %u",
		Emitter->iSourceElementIndex,
		Emitter->iResourceBindingCount,
		Emitter->iModuleCount);

	if (const EFFECT_ELEMENT_DESC* pElement = Find_SelectedElement())
	{
		ImGui::TextWrapped(
			"Source Material: %s",
			pElement->Material.strSourceMaterialPath.empty() ? "(none)"
															 : pElement->Material.strSourceMaterialPath.c_str());
		ImGui::TextDisabled(
			"Template %s | Render %s",
			pElement->Material.strTemplateId.c_str(),
			Profile_Label(pElement->Material.eRenderProfile));
	}

	ImGui::SeparatorText("Typed Emitter Detail");
}

// 화면의 “Skill Bloom Intensity” 값을 바꾸면 Try_SetDocumentBloomIntensity를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_EffectDetail_Footer()
{
	if (m_ActiveDocument)
	{
		float bloomIntensity = m_ActiveDocument->fBloomIntensity;
		ImGui::BeginDisabled(
			(EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource &&
			 EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource) ||
			m_ActiveDocument->bSourceContract);

		// 판단 1. ‘Skill Bloom Intensity’의 값이 실제로 바뀐 경우에만 Try_SetDocumentBloomIntensity을 호출한다.
		if (ImGui::SliderFloat(
				"Skill Bloom Intensity",
				&bloomIntensity,
				0.f,
				16.f,
				"%.3f",
				ImGuiSliderFlags_AlwaysClamp))
		{
			(void)Try_SetDocumentBloomIntensity(bloomIntensity);
		}

		ImGui::EndDisabled();
	}

	Render_ValtanPatternEffectAppendCommands();

	if (Has_ClassMovieContext())
	{
		Render_ClassMovieControls();
	}

	ImGui::End();
}

// 호출 위치 · CEffect_Tool::Render_EffectDetail_Footer
// true 값을 m_bDocumentDirty에 기록한다. 입력 value와 key, error를 m_Sequencer.pSequencer->Set_BloomIntensity에 전달한다.
bool_t CEffect_Tool::Try_SetDocumentBloomIntensity(const f32_t value)
{
	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument || m_ActiveDocument->bSourceContract ||
		(EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource &&
		 EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource) ||
		!Is_ValidEffectBloomIntensity(value))
	{
		m_strDocumentStatus = "Select an authored Effect and use Bloom Intensity from 0 to 16.";
		return false;
	}

	if (Has_ClassMovieContext())
	{
		EFFECT_DOCUMENT_DESC staged = *m_ActiveDocument;
		staged.fBloomIntensity = value;
		return Try_CommitDocument(std::move(staged));
	}

	const auto& assetId = m_ActiveDocument->strEffectAssetId;
	const EFFECT_RESOURCE_KEY key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, assetId};
	string error;

	if (m_Sequencer.pSequencer && !m_Sequencer.pSequencer->Set_BloomIntensity(key, value, error))
	{
		m_strDocumentStatus = error;
		return false;
	}

	if (m_WorldPreviewDocument && m_WorldPreviewDocument->strEffectAssetId == assetId)
	{
		if (auto object = m_pWorldPreviewObject.lock(); object && !object->Set_BloomIntensity(value, error))
		{
			m_strDocumentStatus = error;
			return false;
		}

		m_WorldPreviewDocument->fBloomIntensity = value;
	}

	if (m_SourcePreviewDocument && m_SourcePreviewDocument->strEffectAssetId == assetId)
	{
		m_SourcePreviewDocument->fBloomIntensity = value;
	}

	Begin_DocumentHistory();
	m_ActiveDocument->fBloomIntensity = value;
	m_bDocumentDirty = true;
	m_bActiveDocumentMatchesRuntime = false;
	m_strDocumentStatus =
		"Skill Bloom Intensity applied to this Effect's running previews. Save Changes stores this document.";

	return true;
}

bool_t CEffect_Tool::Try_TranslateAttachmentGroup(const string& groupKey, const float3_t& delta)
{
	if (!m_ActiveDocument || (m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::AUTHORED &&
							  m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT))
	{
		m_strElementStatus = "Open an authored Current Effect before moving an anchor group.";
		return false;
	}

	// 판단 1. 저작 문서 사본에서 groupKey의 부착 요소들을 delta만큼 평행 이동하고 성공할 때만 반영한다. 아직 적용하지 않은 상세 편집은 보호한다.
	if (Has_UnappliedDetailDraft())
	{
		m_strElementStatus =
			"Apply or Revert the open Detail draft before moving an anchor group; its edits are preserved.";
		return false;
	}

	auto staged = *m_ActiveDocument;

	if (!Translate_AttachmentElementGroup(staged, groupKey, delta, m_strElementStatus))
	{
		return false;
	}

	if (!Try_CommitDocument(std::move(staged)))
	{
		return false;
	}

	Reset_DetailDraft();
	m_strElementStatus = m_strDocumentStatus =
		"Updated the anchor group's local center in Current Effect memory. Save Changes keeps every member's offset.";

	return true;
}

// groupId의 내용을 m_EffectDetail.strSelectedElementGroupId로 이동해 보관한다. Create_IndependentElementGroup에 staged, ids, groupId를 인자로 전달한다.
bool_t CEffect_Tool::Try_CreateMarkedElementGroup()
{
	if (!m_ActiveDocument || Has_UnappliedDetailDraft() ||
		(m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::AUTHORED &&
		 m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT))
	{
		m_strElementStatus = "Open an authored Effect and Apply or Revert the open Detail draft before grouping.";
		return false;
	}

	auto staged = *m_ActiveDocument;
	string groupId;
	const vector<string> ids(m_MarkedElementIds.begin(), m_MarkedElementIds.end());

	if (!Create_IndependentElementGroup(staged, ids, groupId, m_strElementStatus) ||
		!Try_CommitDocument(std::move(staged)))
	{
		return false;
	}

	Reset_DetailDraft();
	m_EffectDetail.strSelectedElementGroupId = std::move(groupId);
	m_bCurrentEffectGroupByAnchor = true;
	m_strElementStatus = m_strDocumentStatus =
		"Created an independent group from the marked Elements. Anchor Position, Anchor Rotation and Start edit only this group. Save Changes persists it.";

	return true;
}

// 호출 위치 · CEffect_Tool::Render_CurrentEffectAttachmentGroups
// 저작 문서 사본에서 부착 그룹의 시작 시각을 초 단위로 바꾸고 검증 후 반영한다. 미적용 상세 초안이나 작업 실패가 있으면 기존 문서를 보존한다.
bool_t CEffect_Tool::Try_SetAttachmentGroupStart(const string& groupKey, const float startSeconds)
{
	if (!m_ActiveDocument || Has_UnappliedDetailDraft() ||
		(m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::AUTHORED &&
		 m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT))
	{
		m_strElementStatus = "Apply or Revert the open Detail draft before changing an authored group's start.";
		return false;
	}

	auto staged = *m_ActiveDocument;

	if (!Set_AttachmentGroupStart(staged, groupKey, startSeconds, m_strElementStatus) ||
		!Try_CommitDocument(std::move(staged)))
	{
		return false;
	}

	Reset_DetailDraft();
	m_strElementStatus = m_strDocumentStatus =
		"Changed this group's start while preserving its relative timing and source motion phase. Save Changes persists it.";

	return true;
}

bool_t CEffect_Tool::Try_SetAttachmentGroupAnchor(
	const string& groupKey, const float3_t& position, const float3_t& rotationDegrees)
{
	// 판단 1. 현재 이펙트 사본의 부착 그룹 앵커에 위치와 회전을 적용해 커밋한다. 편집할 저작 문서가 없거나 상세 초안이 대기 중이면 거절한다.
	if (!m_ActiveDocument || (m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::AUTHORED &&
							  m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT))
	{
		m_strElementStatus = "Open an authored Current Effect before editing its anchor.";
		return false;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_strElementStatus = "Apply or Revert the open Detail draft first; its edits are preserved.";
		return false;
	}

	auto staged = *m_ActiveDocument;

	if (!Set_AttachmentGroupAnchor(staged, groupKey, position, rotationDegrees, m_strElementStatus) ||
		!Try_CommitDocument(std::move(staged)))
	{
		return false;
	}

	Reset_DetailDraft();
	m_strElementStatus = m_strDocumentStatus =
		"Updated the shared anchor. All member offsets and native particle motion are preserved. Save Changes persists it.";

	return true;
}

bool_t CEffect_Tool::Try_RotateAttachmentGroup(
	const string& groupKey, const float3_t& rotationDegrees, const float3_t& pivot, const string& elementId)
{
	if (!m_ActiveDocument || (m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::AUTHORED &&
							  m_eActiveDocumentSource != EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT))
	{
		m_strElementStatus = "Open an authored Current Effect before rotating an anchor group.";
		return false;
	}

	// 판단 1. 지정한 피벗과 도 단위 회전으로 저작 부착 그룹을 회전해 검증된 사본을 반영한다. 열려 있는 미반영 상세 초안은 덮어쓰지 않는다.
	if (Has_UnappliedDetailDraft())
	{
		m_strElementStatus =
			"Apply or Revert the open Detail draft before rotating an anchor group; its edits are preserved.";
		return false;
	}

	auto staged = *m_ActiveDocument;

	if (!Rotate_AttachmentElementGroup(staged, groupKey, rotationDegrees, m_strElementStatus, &pivot, elementId))
	{
		return false;
	}

	// The existing commit refreshes paused/playing previews at their current
	// cursor and preserves the old document and preview when staging fails.
	if (!Try_CommitDocument(std::move(staged)))
	{
		return false;
	}

	Reset_DetailDraft();
	m_strElementStatus = m_strDocumentStatus =
		"Rotated the selected Elements around the chosen pivot. Save Changes persists their transforms; the pivot choice belongs to this editor session.";

	return true;
}

// EFFECT_PREVIEW_PIVOT_KIND::WORLD 값을 m_Preview.ePreviewPivotKind에 기록한다.
void CEffect_Tool::Update_Picking()
{
	if (!m_Preview.bPendingWorldPivotPick || !ImGui::IsWindowHovered() || ImGui::IsAnyItemHovered() ||
		!ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		return;
	}

	float4_t Picked{};

	if (!CGameInstance::Get().Picking(Picked))
	{
		m_Preview.strStatus = "No world surface was hit.";
		return;
	}

	m_Preview.vPickedWorldPosition = {Picked.x, Picked.y, Picked.z};
	XMStoreFloat4x4(&m_PreviewWorldRoot, XMMatrixTranslation(Picked.x, Picked.y, Picked.z));
	m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::WORLD;
	m_Preview.bPendingWorldPivotPick = false;
	m_Preview.strStatus = "World pivot committed from CGameInstance::Picking.";
}

NS_END

NS_BEGIN(EffectToolDetail)

static auto Find_LockedAxisLiteral(auto& Module, const string_view Property)
{
	return ranges::find(Module.Literals, Property, &EFFECT_SOURCE_LITERAL_DESC::strPropertyPath);
}

// FindLiteral에 "benabled"를 인자로 전달한다.
bool Has_SourceLockedAxisSprite(const Client::EFFECT_ELEMENT_DESC& Element)
{
	if (!Element.SourceRecipe.bEnabled || Element.SourceRecipe.strRendererShape != "sprite")
	{
		return false;
	}

	bool bFixedAxis = false;

	for (const auto& Module : Element.SourceRecipe.Modules)
	{

		const auto Enabled = Find_LockedAxisLiteral(Module, "benabled");

		if (Enabled != Module.Literals.end() && Enabled->eKind == Client::EFFECT_SOURCE_LITERAL_KIND::BOOLEAN &&
			!Enabled->bBoolean)
		{
			continue;
		}

		string_view Class = Module.strClassName;

		if (Class.starts_with("efparticlemodule"))
		{
			Class.remove_prefix(2u);
		}

		if (Class.ends_with("_seeded"))
		{
			Class.remove_suffix(7u);
		}

		const bool bRequired = Class == "particlemodulerequired";

		// 판단 1. 스프라이트 축 고정은 필수 모듈의 화면 정렬과 축 고정 모듈이 정한다. 다른 모듈에 비슷한 문자열이 있어도 편집기의 축 고정 판정에는 사용하지 않는다.
		if (!bRequired && Class != "particlemoduleorientationaxislock")
		{
			continue;
		}

		const auto Value = Find_LockedAxisLiteral(Module, bRequired ? "screenalignment" : "lockaxisflags");

		if (Value == Module.Literals.end() || Value->eKind != Client::EFFECT_SOURCE_LITERAL_KIND::STRING)
		{
			continue;
		}

		const string_view Alignment = Value->strString;

		// Preserve runtime module order: later Required modules can replace
		// an earlier fixed or rotating axis orientation.
		if (bRequired)
		{
			if (Alignment.ends_with("psa_rectangle") || Alignment.ends_with("psa_velocity") ||
				Alignment.ends_with("psa_square"))
			{
				bFixedAxis = false;
			}
		}
		else if (
			Alignment.ends_with("epal_x") || Alignment.ends_with("epal_y") || Alignment.ends_with("epal_z") ||
			Alignment.ends_with("epal_negative_x") || Alignment.ends_with("epal_negative_y") ||
			Alignment.ends_with("epal_negative_z"))
		{
			bFixedAxis = true;
		}
		else if (
			Alignment.ends_with("epal_rotate_x") || Alignment.ends_with("epal_rotate_y") ||
			Alignment.ends_with("epal_rotate_z"))
		{
			bFixedAxis = true;
		}
	}

	return bFixedAxis;
}

// Element.ResourceBindings의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
CASCADE_RENDERER_KIND Resolve_CascadeRendererKind(const Client::EFFECT_ELEMENT_DESC& Element)
{
	const bool_t bHasMeshModel =
		(ranges::find(
			 Element.ResourceBindings,
			 Client::EFFECT_MESH_SHAPE_SLOT_ID,
			 &Client::EFFECT_RESOURCE_BINDING_DESC::strSlotId) != Element.ResourceBindings.end());

	if (!Element.SourceRecipe.bEnabled)
	{
		return bHasMeshModel ? CASCADE_RENDERER_KIND::MESH : CASCADE_RENDERER_KIND::SPRITE;
	}

	// 판단 1. 소스가 선언한 Mesh/Sprite 형태를 실제 모델 바인딩과 대조한다. 둘이 어긋나면 임의의 Sprite로 대체하지 않고 미해결로 표시한다.
	if (Element.SourceRecipe.strRendererShape == "mesh")
	{
		return bHasMeshModel ? CASCADE_RENDERER_KIND::MESH : CASCADE_RENDERER_KIND::UNRESOLVED;
	}

	if (Element.SourceRecipe.strRendererShape == "sprite")
	{
		return bHasMeshModel ? CASCADE_RENDERER_KIND::UNRESOLVED : CASCADE_RENDERER_KIND::SPRITE;
	}

	return CASCADE_RENDERER_KIND::UNRESOLVED;
}

// 호출 위치 · EffectToolDetail::Element_RendererLabel
// eKind의 CASCADE_RENDERER_KIND::MESH 분기는 "Mesh Renderer"로 대응한다. 별도 분기가 없는 값은 "Unresolved Renderer"를 반환한다.
const char* CascadeRenderer_Label(const CASCADE_RENDERER_KIND eKind)
{
	// 판단 1. eKind의 각 값에 대응하는 문자열을 여기서 선택한다. CASCADE_RENDERER_KIND::MESH에는 "Mesh Renderer"이 대응한다.
	switch (eKind)
	{
	case CASCADE_RENDERER_KIND::MESH:
		return "Mesh Renderer";
	case CASCADE_RENDERER_KIND::SPRITE:
		return "Sprite Renderer";
	case CASCADE_RENDERER_KIND::UNRESOLVED:
	default:
		return "Unresolved Renderer";
	}
}

// 직접 호출 · CEffect_Tool::Render_AssemblyHierarchy(Effect_Tool_MaterialDetail.cpp)
// 입력 Element를 Resolve_CascadeRendererKind에 전달한다.
const char* Element_RendererLabel(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Client::EFFECT_ELEMENT_KIND::PARTICLE == Element.eKind
			   ? CascadeRenderer_Label(Resolve_CascadeRendererKind(Element))
			   : Kind_Label(Element.eKind);
}

// Element.Material.strSourceMaterialPath, Element.Material.SourceMaterial를 Client::Resolve_EffectStrictTypedSourceProfile에 넘긴다.
bool Is_ParticleMasterEmissionProgram(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Client::Resolve_EffectStrictTypedSourceProfile(
			   Element.Material.strSourceMaterialPath,
			   Element.Material.SourceMaterial) == Client::EFFECT_STRICT_TYPED_SOURCE_PROFILE::PARTICLE_MASTER_01;
}

// pEmissive가 유효한 경우 그리고 pEmissive->strAssetId가 비어 있지 않은 경우 true를 반환한다.
bool Has_EffectiveEmissiveRadianceInput(const Client::EFFECT_ELEMENT_DESC& Element)
{
	if (Is_ParticleMasterEmissionProgram(Element))
	{
		return Client::Has_EffectParticleMasterNamedTextureContract(Element.Material.SourceMaterial);
	}

	const Client::EFFECT_RESOURCE_BINDING_DESC* pEmissive = Find_Binding(Element, "emissive");

	return nullptr != pEmissive && !pEmissive->strAssetId.empty();
}

// DECAL, strTemplateId 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool Is_SourceDecalBaseAdmissionCarrier(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Client::EFFECT_ELEMENT_KIND::DECAL == Element.eKind && Element.SourceRecipe.bEnabled &&
		   Element.SourceRecipe.strRendererShape == "decal" &&
		   Element.Material.strTemplateId == Client::EFFECT_STANDARD_MATERIAL_TEMPLATE_ID &&
		   !Element.Material.SourceMaterial.bEnabled && !Element.Material.Execution.bEnabled;
}

// pBase가 유효한 경우 그리고 pBase->strAssetId가 비어 있지 않은 경우 true를 반환한다.
bool Has_BaseTextureBinding(const Client::EFFECT_ELEMENT_DESC& Element)
{
	const Client::EFFECT_RESOURCE_BINDING_DESC* pBase =
		Find_Binding(Element, Client::EFFECT_STANDARD_MATERIAL_INPUTS.front().strSlotId);

	return nullptr != pBase && !pBase->strAssetId.empty();
}

// Element를 Is_SourceDecalBaseAdmissionCarrier에 넘긴다.
bool Is_MissingBaseSourceDecal(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Is_SourceDecalBaseAdmissionCarrier(Element) && Element.Material.Execution.bFailClosed &&
		   !Has_BaseTextureBinding(Element);
}

// 슬롯 ID가 표준 재질 입력 중 기본 텍스처 슬롯을 가리키는지 확인한다.
bool Is_BaseTextureSlot(const string_view strSlotId)
{
	return strSlotId == Client::EFFECT_STANDARD_MATERIAL_INPUTS.front().strSlotId;
}

// 요소 종류·표시 상태와 실행 대상 조건을 확인해 단독 미리보기에 허용되는지 판정한다.
bool Is_ElementPreviewAdmitted(const Client::EFFECT_ELEMENT_DESC& Element)
{
	if (Element.eKind == Client::EFFECT_ELEMENT_KIND::LIGHT ||
		Element.eKind == Client::EFFECT_ELEMENT_KIND::SCREEN_POST)
	{
		return Client::Is_EffectToolPresentationPreviewAdmitted(Element);
	}

	// An authoring-approximate carrier owns its exact source resources and
	// only lacks proven material semantics.  It previews so the artist can
	// tune it; product admission is refused elsewhere and is unaffected.
	return Element.bVisible && Client::Is_EffectElementAuthoringExecutionTarget(Element);
}

// 직접 호출 · CEffect_Tool::Build_ElementsPreviewDocument(Effect_Tool_Playback.cpp)
const char* ElementPreviewAdmissionReason(const Client::EFFECT_ELEMENT_DESC& Element)
{
	// 판단 1. 숨겨진 요소 등 단독 미리보기 조건에 맞지 않는 이유를 편집기에 표시할 문구로 반환한다.
	if (!Element.bVisible)
	{
		return "Hidden Element: enable Visible before Solo.";
	}

	if (Element.eKind == Client::EFFECT_ELEMENT_KIND::LIGHT ||
		Element.eKind == Client::EFFECT_ELEMENT_KIND::SCREEN_POST)
	{
		return Is_ElementPreviewAdmitted(Element)
				   ? "Presentation payload is eligible; Solo checks its preview preparation."
				   : "Presentation payload is not admitted for preview; document validation does not make it playable.";
	}

	if (!Client::Is_EffectElementAuthoringExecutionTarget(Element))
	{
		return Element.Detail.Mesh.SourceMaterialSlots.empty()
				   ? "Material execution is fail-closed; editing and Save remain available."
				   : "A source material slot is not admitted; inspect the Material slot list.";
	}

	return "Eligible for Solo; resources and source dependencies are checked when Solo is pressed.";
}

// Summary에 iSourceSystemCount, iSourceEmitterCount 값을 모아 결과로 반환한다.
PARTICLE_LAYER_SUMMARY Summarize_ParticleLayers(const Client::EFFECT_DOCUMENT_DESC& Document)
{
	PARTICLE_LAYER_SUMMARY Summary;
	// EffectToolDetail::Summarize_ParticleLayers의 SourceEmitterBudgets에서 iMaxParticles, bHasBaseLayer를 함께 보관한다.
	struct SOURCE_EMITTER_BUDGET final
	{
		uint32_t iMaxParticles = 0u;
		bool_t bHasBaseLayer = false;
	};
	map<string, SOURCE_EMITTER_BUDGET> SourceEmitterBudgets;
	set<string> SourceSystems;

	for (const Client::EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (Client::EFFECT_ELEMENT_KIND::MESH == Element.eKind)
		{
			++Summary.iStandaloneMeshCount;
			continue;
		}

		if (Client::EFFECT_ELEMENT_KIND::SPRITE == Element.eKind)
		{
			++Summary.iStandaloneSpriteCount;
			continue;
		}

		if (Client::EFFECT_ELEMENT_KIND::PARTICLE != Element.eKind)
		{
			continue;
		}

		++Summary.iLayerCount;

		if (!Element.strGroupId.empty())
		{
			SourceSystems.insert(Element.strGroupId);
		}

		Summary.iParticleBudget += Element.Detail.Particle.iMaxParticles;

		switch (Resolve_CascadeRendererKind(Element))
		{
		case CASCADE_RENDERER_KIND::MESH:
			++Summary.iMeshRendererCount;
			break;
		case CASCADE_RENDERER_KIND::SPRITE:
			++Summary.iSpriteRendererCount;
			break;
		case CASCADE_RENDERER_KIND::UNRESOLVED:
		default:
			++Summary.iUnresolvedRendererCount;
			break;
		}

		if (!Element.strSourceNode.empty())
		{
			string strSourceEmitter = Element.strSourceNode;
			const size_t iBurstMarker = strSourceEmitter.rfind("|burst:");
			const bool_t bBurstLayer =
				string::npos != iBurstMarker || string::npos != Element.strDisplayName.rfind(" Burst ");

			if (string::npos != iBurstMarker)
			{
				strSourceEmitter.erase(iBurstMarker);
			}

			SOURCE_EMITTER_BUDGET& EmitterBudget = SourceEmitterBudgets[strSourceEmitter];
			EmitterBudget.iMaxParticles =
				(std::max)(EmitterBudget.iMaxParticles, Element.Detail.Particle.iMaxParticles);
			EmitterBudget.bHasBaseLayer = EmitterBudget.bHasBaseLayer || !bBurstLayer;
		}
	}

	Summary.iSourceSystemCount = SourceSystems.size();
	Summary.iSourceEmitterCount = SourceEmitterBudgets.size();

	for (const auto& Entry : SourceEmitterBudgets)
	{
		const SOURCE_EMITTER_BUDGET& EmitterBudget = Entry.second;

		// 판단 1. 같은 원본 이미터의 파생 레이어를 모두 별도 방출원으로 세면 입자 예산이 중복된다. 기본 레이어가 없을 때만 이 집계에서 이미터의 최대 수를 더한다.
		if (!EmitterBudget.bHasBaseLayer)
		{
			Summary.iParticleBudget += EmitterBudget.iMaxParticles;
		}
	}

	return Summary;
}

NS_END
