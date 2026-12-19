#include "imgui.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "Animation_Tool_Internal.h"
#include "Character.h"
#include "EffectEditingSession.h"
#include "Model.h"
#include "SoundCueCatalog.h"
#include <charconv>
#include <cerrno>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <io.h>

NS_BEGIN(Client)

static int32_t Get_SkillSlotOrder(const string& slot)
{
	constexpr const char_t* preferred[] = {"Q", "W", "E", "R", "A", "S", "D", "F", "T", "V", "ALT_V", "LMB"};

	for (int32_t index = 0; index < static_cast<int32_t>(std::size(preferred)); ++index)
	{
		if (slot == preferred[index])
		{
			return index;
		}
	}

	return static_cast<int32_t>(std::size(preferred));
}

static bool Compare_SkillSlot(const PLAYER_SKILL_DEFINITION* left, const PLAYER_SKILL_DEFINITION* right)
{
	const int32_t leftRank = Get_SkillSlotOrder(left->strInputSlot);
	const int32_t rightRank = Get_SkillSlotOrder(right->strInputSlot);

	return leftRank != rightRank ? leftRank < rightRank : left->strInputSlot < right->strInputSlot;
}

// 화면의 “Create Repair Draft from Current Clip” 항목의 입력 분기에서 Create_SkillBindingDraft를 호출해 편집 명령을 적용한다.
void CAnimation_Tool::Render_SkillBindings(
	const shared_ptr<Engine::CModel>& pModel, const shared_ptr<CCharacter>& pCharacter)
{
	ImGui::SeparatorText("Key -> Skill Animation");

	if (nullptr == pCharacter || nullptr == pCharacter->Get_Spec() || nullptr == pCharacter->Get_Spec()->pAssetName ||
		m_AssetName != pCharacter->Get_Spec()->pAssetName)
	{
		ImGui::TextDisabled(
			"Select Scene Character to author gameplay key bindings."
			" Reference-only preview assets are not playable classes.");
		return;
	}

	const CHARACTER_SPEC* spec = pCharacter->Get_Spec();

	if (!m_bSkillBindingLoadAttempted)
	{
		m_bSkillBindingLoadAttempted = true;
		Load_SkillBindings(pModel, spec->eCharacterClass);
	}

	if (m_SkillBindingDocument.Bindings.empty())
	{
		ImGui::TextWrapped("%s", m_SkillBindingStatus.c_str());
		ImGui::TextWrapped(
			"The Character remains available even when this document is missing or "
			"invalid. Create a complete in-memory repair draft from the currently "
			"selected model clip, then assign each skill and Save.");

		// 판단 1. ‘Create Repair Draft from Current Clip’에 선택 입력이 들어온 프레임에만 Create_SkillBindingDraft을 호출한다.
		if (ImGui::Button("Create Repair Draft from Current Clip"))
		{
			Create_SkillBindingDraft(pModel, spec->eCharacterClass);
		}

		return;
	}

	ImGui::TextWrapped(
		"PlayerSkills owns key -> skillId and Server timing. This panel saves only "
		"the approved skillId -> ordered presentation clips. BA1/BA2/... are "
		"indexed directly by the replicated comboStage.");

	if (ImGui::Button("Save Skill Bindings"))
	{
		Save_SkillBindings(pModel, pCharacter);
	}

	ImGui::SameLine();

	if (ImGui::Button("Reload Skill Bindings"))
	{
		if (m_bSkillBindingDirty)
		{
			m_bSkillBindingReloadConfirmationRequested = true;
		}
		else
		{
			Load_SkillBindings(pModel, spec->eCharacterClass);
		}
	}

	if (m_bSkillBindingDirty)
	{
		ImGui::SameLine();
		ImGui::TextUnformatted("*");
	}

	Render_SkillBindingReloadConfirmation(pModel, spec->eCharacterClass);

	if (!m_SkillBindingStatus.empty())
	{
		ImGui::TextWrapped("%s", m_SkillBindingStatus.c_str());
	}

	const uint32_t currentAnimationIndex = pModel->Get_CurrentAnimIndex();
	const char_t* currentClip = pModel->Get_AnimationName(currentAnimationIndex);
	ImGui::TextDisabled("Current clip: %s", nullptr != currentClip ? currentClip : "(none)");

	vector<const PLAYER_SKILL_DEFINITION*> classSkills;

	// 판단 2. classSkills에 넣을 값은 CPlayerSkillCatalog::Get_Skills()의 각 항목에서 가져온다.
	for (const PLAYER_SKILL_DEFINITION& definition : CPlayerSkillCatalog::Get_Skills())
	{
		if (definition.eCharacterClass == spec->eCharacterClass)
		{
			classSkills.push_back(&definition);
		}
	}

	std::sort(classSkills.begin(), classSkills.end(), Compare_SkillSlot);

	if (!ImGui::BeginChild(
			"##skillbindings",
			ImVec2(0.f, 300.f),
			ImGuiChildFlags_Borders,
			ImGuiWindowFlags_NoScrollWithMouse))
	{
		ImGui::EndChild();
		return;
	}

	for (const PLAYER_SKILL_DEFINITION* definition : classSkills)
	{
		const string slotLabel = "ALT_V" == definition->strInputSlot
									 ? "ALT+V"
									 : ("LMB" == definition->strInputSlot ? "BA / LMB" : definition->strInputSlot);
		ANIMATION_SKILL_BINDING* binding = Find_SkillBinding(definition->iSkillId);

		// 판단 3. binding의 멤버 Stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == binding)
		{
			ImGui::TextColored(
				ImVec4(1.f, 0.35f, 0.35f, 1.f),
				"%-8s  %u missing authored binding",
				slotLabel.c_str(),
				definition->iSkillId);
			continue;
		}

		const int32_t bindingIndex = static_cast<int32_t>(binding - m_SkillBindingDocument.Bindings.data());
		ImGui::PushID(bindingIndex);

		const bool_t isCombo = LostArk::Shared::PLAYER_SKILL_KIND::COMBO == definition->eSkillKind;
		const bool_t isStaged = isCombo || LostArk::Shared::PLAYER_SKILL_KIND::HOLD == definition->eSkillKind ||
								LostArk::Shared::PLAYER_SKILL_KIND::COUNTER == definition->eSkillKind;
		char_t header[192]{};

		snprintf(
			header,
			sizeof(header),
			"%s  %u  %s  [%s]",
			slotLabel.c_str(),
			definition->iSkillId,
			definition->strDisplayName.c_str(),
			isCombo ? "COMBO" : "ACTIVE");

		if (ImGui::TreeNodeEx("##binding", ImGuiTreeNodeFlags_DefaultOpen, "%s", header))
		{
			for (int32_t stageIndex = 0; stageIndex < static_cast<int32_t>(binding->Stages.size()); ++stageIndex)
			{
				ImGui::PushID(stageIndex);

				const ANIMATION_SKILL_STAGE& stage = binding->Stages[stageIndex];

				if (isStaged)
				{
					ImGui::TextDisabled("BA%d", stageIndex + 1);
				}

				for (int32_t clipIndex = 0; clipIndex < static_cast<int32_t>(stage.Clips.size()); ++clipIndex)
				{
					ImGui::PushID(clipIndex);
					char_t clipLabel[MAX_PATH + 32]{};

					if (isStaged)
					{
						snprintf(
							clipLabel,
							sizeof(clipLabel),
							"  BA%d.%d  %s",
							stageIndex + 1,
							clipIndex + 1,
							stage.Clips[clipIndex].strClipName.c_str());
					}
					else
					{
						snprintf(
							clipLabel,
							sizeof(clipLabel),
							"clip%d  %s",
							clipIndex + 1,
							stage.Clips[clipIndex].strClipName.c_str());
					}

					const bool_t selected = m_iSelectedSkillBinding == bindingIndex &&
											m_iSelectedSkillStage == stageIndex && m_iSelectedSkillClip == clipIndex;

					if (ImGui::Selectable(clipLabel, selected))
					{
						m_iSelectedSkillBinding = bindingIndex;
						m_iSelectedSkillStage = stageIndex;
						m_iSelectedSkillClip = clipIndex;
						Select_Clip(pModel, stage.Clips[clipIndex].strClipName);
					}

					ImGui::PopID();
				}

				ImGui::PopID();
			}

			int32_t selectedStage = m_iSelectedSkillBinding == bindingIndex ? m_iSelectedSkillStage : 0;

			if (selectedStage < 0 || selectedStage >= static_cast<int32_t>(binding->Stages.size()))
			{
				selectedStage = 0;
			}

			vector<ANIMATION_SKILL_CLIP>& selectedClips = binding->Stages[selectedStage].Clips;
			int32_t selectedClip = m_iSelectedSkillBinding == bindingIndex ? m_iSelectedSkillClip : 0;

			if (selectedClip < 0 || selectedClip >= static_cast<int32_t>(selectedClips.size()))
			{
				selectedClip = 0;
			}

			size_t boundClips = 0u;

			for (const ANIMATION_SKILL_STAGE& stage : binding->Stages)
			{
				boundClips += stage.Clips.size();
			}

			ImGui::BeginDisabled(nullptr == currentClip);

			if (ImGui::Button("Assign Current Clip to Selected Step"))
			{
				selectedClips[selectedClip].strClipName = currentClip;
				m_iSelectedSkillBinding = bindingIndex;
				m_iSelectedSkillStage = selectedStage;
				m_iSelectedSkillClip = selectedClip;
				m_bSkillBindingDirty = true;
				m_SkillBindingStatus =
					"Assigned " + string(currentClip) + " to " + slotLabel +
					(isStaged ? (" BA" + std::to_string(selectedStage + 1) + "." + std::to_string(selectedClip + 1))
							  : (" clip" + std::to_string(selectedClip + 1)));
			}

			ImGui::SameLine();

			/* A stage may hold several clips, so this adds inside the selected
			stage. The stage count itself stays Server-owned. */
			if (ImGui::Button("Add Current Step") && boundClips < 16u)
			{
				selectedClips.insert(
					selectedClips.begin() + selectedClip + 1,
					ANIMATION_SKILL_CLIP{currentClip, 0u, 1.f});
				m_iSelectedSkillBinding = bindingIndex;
				m_iSelectedSkillStage = selectedStage;
				m_iSelectedSkillClip = selectedClip + 1;
				m_bSkillBindingDirty = true;
			}

			ImGui::EndDisabled();

			if (selectedClips.size() > 1u)
			{
				if (ImGui::SmallButton("Up") && selectedClip > 0)
				{
					std::swap(selectedClips[selectedClip], selectedClips[selectedClip - 1]);
					m_iSelectedSkillBinding = bindingIndex;
					m_iSelectedSkillStage = selectedStage;
					m_iSelectedSkillClip = selectedClip - 1;
					m_bSkillBindingDirty = true;
				}

				ImGui::SameLine();

				if (ImGui::SmallButton("Down") && selectedClip + 1 < static_cast<int32_t>(selectedClips.size()))
				{
					std::swap(selectedClips[selectedClip], selectedClips[selectedClip + 1]);
					m_iSelectedSkillBinding = bindingIndex;
					m_iSelectedSkillStage = selectedStage;
					m_iSelectedSkillClip = selectedClip + 1;
					m_bSkillBindingDirty = true;
				}

				ImGui::SameLine();

				if (ImGui::SmallButton("Remove Step"))
				{
					selectedClips.erase(selectedClips.begin() + selectedClip);
					m_iSelectedSkillBinding = bindingIndex;
					m_iSelectedSkillStage = selectedStage;
					m_iSelectedSkillClip = std::min(selectedClip, static_cast<int32_t>(selectedClips.size()) - 1);
					m_bSkillBindingDirty = true;
				}
			}

			if (isStaged)
			{
				ImGui::TextDisabled(
					"BA stage count is fixed by PlayerSkills comboStages (%zu).",
					definition->iComboStageCount);
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::EndChild();
}

// 호출 위치 · CAnimation_Tool::Render_SkillBindings
// 현재 도구 창에 “Reload replaces only the unsaved key/skill animation binding document.” 항목을 구성해 표시한다.
void CAnimation_Tool::Render_SkillBindingReloadConfirmation(
	const shared_ptr<Engine::CModel>& pModel, const CHARACTER_CLASS_ID characterClass)
{
	if (m_bSkillBindingReloadConfirmationRequested)
	{
		ImGui::OpenPopup("Discard unsaved Skill Animation Bindings?");
		m_bSkillBindingReloadConfirmationRequested = false;
	}

	if (!ImGui::BeginPopupModal(
			"Discard unsaved Skill Animation Bindings?",
			nullptr,
			ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	ImGui::TextUnformatted("Reload replaces only the unsaved key/skill animation binding document.");

	if (ImGui::Button("Discard Bindings and Reload"))
	{
		if (Load_SkillBindings(pModel, characterClass))
		{
			ImGui::CloseCurrentPopup();
		}
	}

	ImGui::SameLine();

	// 판단 1. CloseCurrentPopup 호출은 위젯을 그리는 모든 프레임에 실행할 작업이 아니다. Button에서 입력을 받은 경우에만 반영한다.
	if (ImGui::Button("Cancel"))
	{
		ImGui::CloseCurrentPopup();
	}

	ImGui::EndPopup();
}

// 호출 위치 · CAnimation_Tool::Render_SkillBindingReloadConfirmation
// CAnimationSkillBindingDocument::Resolve_Path 경로를 바이너리 스트림 input으로 열어 읽는다.
bool_t CAnimation_Tool::Load_SkillBindings(
	const shared_ptr<Engine::CModel>& pModel, const CHARACTER_CLASS_ID characterClass)
{
	ANIMATION_SKILL_BINDING_DOCUMENT staged;
	string status;
	ifstream input(CAnimationSkillBindingDocument::Resolve_Path(m_AssetName), std::ios::binary);
	const string baseline{std::istreambuf_iterator<char>(input), {}};

	// 판단 1. m_SkillBindingSourceBaseline 갱신은 Parse_Text 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!input || input.bad() || !CAnimationSkillBindingDocument::Parse_Text(baseline, staged, status) ||
		!CAnimationSkillBindingDocument::Validate(
			staged,
			m_AssetName,
			characterClass,
			CPlayerSkillCatalog::Get_Skills(),
			Collect_ClipNames(pModel),
			status))
	{
		m_SkillBindingStatus = "Load rejected; current Skill Bindings preserved: " + status;
		return false;
	}

	m_SkillBindingSourceBaseline = baseline;
	m_bSkillBindingSourceBaselineKnown = true;
	m_SkillBindingDocument = std::move(staged);
	m_iSelectedSkillBinding = -1;
	m_iSelectedSkillClip = 0;
	m_bSkillBindingDirty = false;
	m_SkillBindingStatus = status;

	return true;
}

// staged의 내용을 m_SkillBindingDocument로 이동해 보관한다. 입력 pModel를 Collect_ClipNames에 전달한다.
bool_t CAnimation_Tool::Save_SkillBindings(
	const shared_ptr<Engine::CModel>& pModel, const shared_ptr<CCharacter>& pCharacter)
{
	// 판단 1. pCharacter의 멤버 Get_Spec에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pCharacter || nullptr == pCharacter->Get_Spec() || nullptr == pCharacter->Get_Spec()->pAssetName ||
		m_AssetName != pCharacter->Get_Spec()->pAssetName)
	{
		m_SkillBindingStatus = "Skill Bindings can only be saved for the selected Scene Character.";
		return false;
	}

	string status, committed;
	auto staged = m_SkillBindingDocument;

	for (auto& binding : staged.Bindings)
	{
		for (auto& stage : binding.Stages)
		{
			for (auto& clip : stage.Clips)
			{
				if (clip.strClipOccurrenceId.empty())
				{
					clip.strClipOccurrenceId = CEffectEditingSession::New_Id("character.clip.");
				}
			}
		}
	}

	const bool saved = m_bSkillBindingSourceBaselineKnown ? CAnimationSkillBindingDocument::Save_AtomicWithBaseline(
																staged,
																m_AssetName,
																pCharacter->Get_Spec()->eCharacterClass,
																CPlayerSkillCatalog::Get_Skills(),
																Collect_ClipNames(pModel),
																m_SkillBindingSourceBaseline,
																committed,
																status)
														  : CAnimationSkillBindingDocument::Save_Atomic(
																staged,
																m_AssetName,
																pCharacter->Get_Spec()->eCharacterClass,
																CPlayerSkillCatalog::Get_Skills(),
																Collect_ClipNames(pModel),
																status);

	if (!saved)
	{
		m_SkillBindingStatus = "Save rejected; destination and current bindings preserved: " + status;
		return false;
	}

	m_SkillBindingDocument = std::move(staged);

	if (committed.empty())
	{
		ifstream input(CAnimationSkillBindingDocument::Resolve_Path(m_AssetName), std::ios::binary);
		committed.assign(std::istreambuf_iterator<char>(input), {});
	}

	m_SkillBindingSourceBaseline = std::move(committed);
	m_bSkillBindingSourceBaselineKnown = true;
	m_bSkillBindingDirty = false;

	if (!pCharacter->Reload_SkillAnimationBindings())
	{
		m_SkillBindingStatus = status + " [saved, but the live Character kept its previous binding set]";
		return true;
	}

	m_SkillBindingStatus = status + " [live Character refreshed]";

	return true;
}

// 호출 위치 · CAnimation_Tool::Render_SkillBindings
// pModel가 null인 경우 또는 m_AssetName가 비어 있는 경우 false를 반환한다. staged의 내용을 m_SkillBindingDocument로 이동해 보관한다. pModel->Get_AnimationName에 pModel->Get_CurrentAnimIndex()를 인자로 전달한다.
bool_t CAnimation_Tool::Create_SkillBindingDraft(
	const shared_ptr<Engine::CModel>& pModel, const CHARACTER_CLASS_ID characterClass)
{
	// 판단 1. pModel의 멤버 Get_AnimationName에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pModel || m_AssetName.empty())
	{
		return false;
	}

	const char_t* currentClip = pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex());

	if (nullptr == currentClip)
	{
		m_SkillBindingStatus = "Select one model clip before creating a repair draft.";
		return false;
	}

	ANIMATION_SKILL_BINDING_DOCUMENT staged;
	staged.strAnimationAssetId = m_AssetName;
	staged.eCharacterClass = characterClass;

	// 판단 2. staged.Bindings에 넣을 값은 CPlayerSkillCatalog::Get_Skills()의 각 항목에서 가져온다.
	for (const PLAYER_SKILL_DEFINITION& definition : CPlayerSkillCatalog::Get_Skills())
	{
		if (definition.eCharacterClass != characterClass)
		{
			continue;
		}

		ANIMATION_SKILL_BINDING binding;
		binding.iSkillId = definition.iSkillId;

		const bool_t isStaged = LostArk::Shared::PLAYER_SKILL_KIND::COMBO == definition.eSkillKind ||
								LostArk::Shared::PLAYER_SKILL_KIND::HOLD == definition.eSkillKind ||
								LostArk::Shared::PLAYER_SKILL_KIND::COUNTER == definition.eSkillKind;
		const size_t stageCount = isStaged ? definition.iComboStageCount : 1u;
		ANIMATION_SKILL_STAGE seedStage;
		seedStage.Clips.assign(1u, ANIMATION_SKILL_CLIP{currentClip, 0u, 1.f});
		binding.Stages.assign(stageCount, seedStage);
		staged.Bindings.push_back(std::move(binding));
	}

	if (staged.Bindings.empty())
	{
		m_SkillBindingStatus = "PlayerSkills has no definitions for this Character class.";
		return false;
	}

	m_SkillBindingDocument = std::move(staged);
	m_iSelectedSkillBinding = 0;
	m_iSelectedSkillClip = 0;
	m_bSkillBindingDirty = true;
	m_SkillBindingStatus = "Created a complete repair draft. Every row currently uses " + string(currentClip) +
						   "; assign intended clips before Save.";

	return true;
}

// 호출 위치 · CAnimation_Tool::Render_SkillBindings
// m_SkillBindingDocument.Bindings를 순회해 조건에 맞는 항목의 &binding를 반환한다. 찾지 못하면 nullptr다.
Client::ANIMATION_SKILL_BINDING* CAnimation_Tool::Find_SkillBinding(const LostArk::Shared::SKILL_ID skillId)
{
	// 판단 1. m_SkillBindingDocument.Bindings의 항목이 조건을 만족하면 &binding을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (ANIMATION_SKILL_BINDING& binding : m_SkillBindingDocument.Bindings)
	{
		if (binding.iSkillId == skillId)
		{
			return &binding;
		}
	}

	return nullptr;
}

NS_END
