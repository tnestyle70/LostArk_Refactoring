#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "imgui.h"
#include "Effect_ManualParticleAuthoring.h"
#include "Effect_MaterialDomainAuthoring.h"
#include "EffectAuthoringResourceTree.h"
#include "Loading_CharacterSkillBinding.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "EffectAuthoringTransfer.h"
#include "Loading_EffectCatalog.h"
#include "Effect_DocumentRenderer.h"
#include "EffectResourceCatalog.h"
#include "Effect_Object.h"
#include "Effect_RuntimeAuthority.h"
#include "Effect_ThumbnailCache.h"
#include "Effect_VisualProgramCorpus.h"
#include "GameInstance.h"
#include "Logic_DimensionMaster.h"
#include "MapEffectPlayer.h"
#include "Model.h"
#include "Profiler.h"
#include "Transform.h"
#include "CharacterPreviewPanel.h"
#include "EffectAuthoringSequencer.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

// 현재 도구 창에 “Data Files” 항목을 구성해 표시한다.
void CEffect_Tool::Render_DataFilesWindow()
{
	// Engine::CProfilerScope DataFilesProfile(
	// CGameInstance::Get().Get_Profiler(), "EffectTool.DataFilesBrowser");
	ImGui::SetNextWindowPos(ImVec2(10.f, 705.f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(760.f, 560.f), ImGuiCond_FirstUseEver);

	if (!ImGui::Begin("Data Files"))
	{
		ImGui::End();
		return;
	}

	Render_DataFiles_DocumentCommands();

	const string search = m_DataFilesWindow.Search.data();
	const auto authoredIds = Collect_DataFiles_AuthoredIds();

	Render_DataFiles_SavedEffects(search, authoredIds);
	Render_DataFiles_Selection(authoredIds);
	Render_DataFiles_References(search);

	if (!m_strDocumentStatus.empty())
	{
		const size_t iFirstLineEnd = m_strDocumentStatus.find_first_of("\r\n");
		const char* pStatus = m_strDocumentStatus.c_str();
		ImGui::TextUnformatted(
			pStatus,
			pStatus + (iFirstLineEnd == string::npos ? m_strDocumentStatus.size() : iFirstLineEnd));

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", m_strDocumentStatus.c_str());
		}
	}

	ImGui::End();
}

// 화면의 “Save As” 항목의 입력 분기에서 Try_SaveDocumentAs를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_DataFiles_DocumentCommands()
{
	// 판단 1. ‘Authoring Category’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Authoring Category##DataFilesDomain", m_DataFilesWindow.strSelectedDomainId.c_str()))
	{
		for (const string& DomainId : m_DataFilesWindow.Domains)
		{
			if (ImGui::Selectable(DomainId.c_str(), DomainId == m_DataFilesWindow.strSelectedDomainId))
			{
				Select_AuthoringDomain(DomainId);
			}
		}

		ImGui::EndCombo();
	}

	if (ImGui::CollapsingHeader("Advanced Document Commands"))
	{
		ImGui::InputText("Effect Asset ID", m_NewAssetId.data(), m_NewAssetId.size());
		ImGui::InputText("Display Name", m_NewDisplayName.data(), m_NewDisplayName.size());
		ImGui::TextDisabled("Create new Effects in All Effects > Create Effect.");

		const bool_t bRegistryBoundTestActive =
			m_ActiveDocument.has_value() && m_ActiveRegistryBoundTestProvenance.has_value() &&
			m_ActiveDocument->strEffectAssetId == m_ActiveRegistryBoundTestProvenance->strEffectAssetId;

		ImGui::BeginDisabled(bRegistryBoundTestActive);

		if (ImGui::Button("Save As"))
		{
			Try_SaveDocumentAs(m_NewAssetId.data());
		}

		ImGui::EndDisabled();

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (bRegistryBoundTestActive && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("This Effect keeps its current stable ID. Use Save in Effect Detail.");
		}

		ImGui::SameLine();

		if (ImGui::Button("Load Saved"))
		{
			Try_ReloadActiveDocument();
		}

		ImGui::BeginDisabled(EFFECT_DOCUMENT_SOURCE::IMPORTED != m_eActiveDocumentSource);

		if (ImGui::Button("Promote Imported to Authored Skill"))
		{
			m_bPromoteConfirmationRequested = true;
		}

		ImGui::EndDisabled();
	}

	if (m_bDiscardConfirmationRequested)
	{
		ImGui::OpenPopup("Unload Effect with unsaved changes?");
		m_bDiscardConfirmationRequested = false;
	}

	if (ImGui::BeginPopupModal("Unload Effect with unsaved changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("The in-memory changes will be lost. The saved Data File will not be deleted.");

		if (ImGui::Button("Unload and Discard Changes"))
		{
			Discard_ActiveDocument();
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	if (m_bPromoteConfirmationRequested)
	{
		ImGui::OpenPopup("Promote Imported Effect?");
		m_bPromoteConfirmationRequested = false;
	}

	if (ImGui::BeginPopupModal("Promote Imported Effect?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("Replace the matching skill Authored Document atomically?");

		if (ImGui::Button("Promote and Replace"))
		{
			if (Try_PromoteImportedDocument())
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

	if (m_ActiveDocument.has_value())
	{
		const string CurrentName = FriendlyDocumentLabel(
			*m_ActiveDocument,
			m_ActiveDocument->strEffectAssetId,
			&m_ValtanPatternTree,
			&m_ValtanFullRestoreSourceClips);

		ImGui::Text(
			"Current: %s | %zu Elements%s",
			CurrentName.c_str(),
			m_ActiveDocument->Elements.size(),
			Has_UnsavedWork() ? " | DIRTY" : "");
	}

	ImGui::InputTextWithHint(
		"##DataFilesSearch",
		"Search Effect name, Pattern name or ID",
		m_DataFilesWindow.Search.data(),
		m_DataFilesWindow.Search.size());
}

// DataFiles 목록에서 저작 이펙트 에셋 ID를 집합으로 모아 같은 ID를 중복 집계하지 않는다.
unordered_set<string> CEffect_Tool::Collect_DataFiles_AuthoredIds() const
{
	unordered_set<string> AuthoredAssetIds;
	AuthoredAssetIds.reserve(m_DataFilesWindow.Files.size());

	for (const EFFECT_DATA_FILE_ENTRY& DataFile : m_DataFilesWindow.Files)
	{
		if (DataFile.eSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
			DataFile.strDomainId == m_DataFilesWindow.strSelectedDomainId)
		{
			AuthoredAssetIds.insert(DataFile.strAssetId);
		}
	}

	return AuthoredAssetIds;
}

// DataFile.strAssetId의 접미사를 ".unified"와 비교해 문자열을 분류한다.
bool CEffect_Tool::Is_DataFiles_MigrationReference(
	const EFFECT_DATA_FILE_ENTRY& DataFile, const unordered_set<string>& AuthoredAssetIds)
{
	if (DataFile.eSource != EFFECT_DOCUMENT_SOURCE::AUTHORED || DataFile.strAssetId.ends_with(".unified"))
	{
		return false;
	}

	return AuthoredAssetIds.contains(Unified_CandidateAssetId(DataFile.strAssetId));
}

void CEffect_Tool::Register_SavedEffectAsset(
	unordered_map<string, const EFFECT_SKILL_TREE_ENTRY*>& SavedEffectSkillByAssetId,
	const EFFECT_SKILL_TREE_ENTRY& Entry,
	const string_view AssetId)
{
	if (AssetId.empty())
	{
		return;
	}

	SavedEffectSkillByAssetId.try_emplace(string(AssetId), &Entry);

	if (!AssetId.ends_with(".unified"))
	{
		SavedEffectSkillByAssetId.try_emplace(Unified_CandidateAssetId(AssetId), &Entry);
	}
}

auto CEffect_Tool::Find_SavedEffectSkill(
	unordered_map<string, const EFFECT_SKILL_TREE_ENTRY*>& SavedEffectSkillByAssetId,
	const EFFECT_DATA_FILE_ENTRY& DataFile) -> const EFFECT_SKILL_TREE_ENTRY*
{
	const auto Found = SavedEffectSkillByAssetId.find(DataFile.strAssetId);

	return Found == SavedEffectSkillByAssetId.end() ? nullptr : Found->second;
}

bool CEffect_Tool::Matches_SavedEffectContent(
	const string& strDataFileSearch,
	unordered_map<string, const EFFECT_SKILL_TREE_ENTRY*>& SavedEffectSkillByAssetId,
	const EFFECT_DATA_FILE_ENTRY& DataFile)
{
	if (DataFile.eSource != EFFECT_DOCUMENT_SOURCE::AUTHORED ||
		DataFile.strDomainId != m_DataFilesWindow.strSelectedDomainId)
	{
		return false;
	}

	const auto Label = m_ValtanEffectAuthoringLabels.find(DataFile.strAssetId);

	if ((DataFile.pParsedDocument && Contains_NoCase(DataFile.pParsedDocument->strDisplayName, strDataFileSearch)) ||
		(Label != m_ValtanEffectAuthoringLabels.end() &&
		 Contains_NoCase(Label->second.strSearchText, strDataFileSearch)))
	{
		return true;
	}

	if (Contains_NoCase(DataFile.strAssetId, strDataFileSearch))
	{
		return true;
	}

	const EFFECT_SKILL_TREE_ENTRY* pSkill = Find_SavedEffectSkill(SavedEffectSkillByAssetId, DataFile);

	return nullptr != pSkill && (Contains_NoCase(pSkill->Skill.strInputSlot, strDataFileSearch) ||
								 Contains_NoCase(pSkill->Skill.strDisplayName, strDataFileSearch));
}

void CEffect_Tool::Render_DataFiles_SavedEffects(
	const string& strDataFileSearch, const unordered_set<string>& AuthoredAssetIds)
{
	unordered_map<string, const EFFECT_SKILL_TREE_ENTRY*> SavedEffectSkillByAssetId;
	SavedEffectSkillByAssetId.reserve(m_AllEffectsView.Skills.size() * 4u);

	for (const EFFECT_SKILL_TREE_ENTRY& Entry : m_AllEffectsView.Skills)
	{
		const char* pDomainId = Resource_DomainId(Entry.Skill.eCharacterClass);

		// 판단 1. 이번 순회의 ID 기준은 pDomainId이다. m_DataFilesWindow.strSelectedDomainId 값이 다르면 이 항목을 건너뛴다.
		if (nullptr == pDomainId || m_DataFilesWindow.strSelectedDomainId != pDomainId)
		{
			continue;
		}

		Register_SavedEffectAsset(SavedEffectSkillByAssetId, Entry, Entry.Skill.strEffectId);

		for (const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Cue : Entry.ProductCues)
		{
			Register_SavedEffectAsset(SavedEffectSkillByAssetId, Entry, Cue.Cue.strEffectAssetId);
		}

		if (Entry.Skill.eCharacterClass == LostArk::Shared::CHARACTER_CLASS_ID::ARTIST &&
			Entry.Skill.iSkillId == ARTIST_F_CORE_SKILL_ID)
		{
			Register_SavedEffectAsset(SavedEffectSkillByAssetId, Entry, ARTIST_F_UNIFIED_EFFECT_ASSET_ID);
		}

		if (Entry.Skill.eCharacterClass == LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER &&
			Entry.Skill.iSkillId == DIMENSION_MASTER_T_SKILL_ID)
		{
			Register_SavedEffectAsset(SavedEffectSkillByAssetId, Entry, DIMENSION_MASTER_T_UNIFIED_EFFECT_ASSET_ID);
		}
	}

	vector<const EFFECT_DATA_FILE_ENTRY*> MigrationReferences;
	unordered_map<const EFFECT_SKILL_TREE_ENTRY*, vector<EFFECT_DATA_FILE_ENTRY*>> SavedEffectsBySkill;
	SavedEffectsBySkill.reserve(m_AllEffectsView.Skills.size());
	vector<EFFECT_DATA_FILE_ENTRY*> UnassignedEffects;
	size_t iVisibleSavedEffects = 0u;

	// 판단 2. MigrationReferences에 넣을 값은 m_DataFilesWindow.Files의 각 항목에서 가져온다.
	for (EFFECT_DATA_FILE_ENTRY& DataFile : m_DataFilesWindow.Files)
	{
		// 판단 2-1. 검색과 legacy 분류는 행마다 한 번만 평가한다. 목록 표시가 문서를 변경하지 않는다.
		if (!Matches_SavedEffectContent(strDataFileSearch, SavedEffectSkillByAssetId, DataFile))
		{
			continue;
		}

		if (Is_DataFiles_MigrationReference(DataFile, AuthoredAssetIds))
		{
			MigrationReferences.push_back(&DataFile);
			continue;
		}

		++iVisibleSavedEffects;

		if (const EFFECT_SKILL_TREE_ENTRY* pSkill = Find_SavedEffectSkill(SavedEffectSkillByAssetId, DataFile))
		{
			SavedEffectsBySkill[pSkill].push_back(&DataFile);
		}
		else
		{
			UnassignedEffects.push_back(&DataFile);
		}
	}

	ImGui::SeparatorText("Saved Skill Effects");
	ImGui::TextDisabled("%zu saved Effects", iVisibleSavedEffects);

	const bool_t bReferenceFilesOpen =
		ImGui::GetStateStorage()->GetInt(ImGui::GetID("Reference Files (read-only)"), 0) != 0;
	const f32_t fFooterHeight =
		3.f * ImGui::GetFrameHeightWithSpacing() +
		(m_strDocumentStatus.empty() ? 0.f : ImGui::GetTextLineHeightWithSpacing()) +
		(bReferenceFilesOpen ? 110.f + ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y : 0.f);
	const f32_t fSavedListHeight = (std::max)(180.f, ImGui::GetContentRegionAvail().y - fFooterHeight);
	ImGui::BeginChild("SavedEffectDataFileList", ImVec2(0.f, fSavedListHeight), true);

	for (const EFFECT_SKILL_TREE_ENTRY& SkillEntry : m_AllEffectsView.Skills)
	{
		const char* pDomainId = Resource_DomainId(SkillEntry.Skill.eCharacterClass);

		if (nullptr == pDomainId || m_DataFilesWindow.strSelectedDomainId != pDomainId)
		{
			continue;
		}

		const auto SkillEffects = SavedEffectsBySkill.find(&SkillEntry);

		// 판단 3. SavedEffectsBySkill의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (SkillEffects == SavedEffectsBySkill.end() || SkillEffects->second.empty())
		{
			continue;
		}

		ImGui::PushID(static_cast<int>(SkillEntry.Skill.iSkillId));

		const string SkillLabel = "[" + SkillEntry.Skill.strInputSlot + "] " + SkillEntry.Skill.strDisplayName + " (" +
								  std::to_string(SkillEffects->second.size()) + ")";

		if (ImGui::TreeNodeEx(SkillLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			for (EFFECT_DATA_FILE_ENTRY* pDataFile : SkillEffects->second)
			{
				Render_DataFiles_SavedEffectRow(*pDataFile, &SkillEntry);
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	if (!UnassignedEffects.empty() &&
		ImGui::TreeNodeEx(
			("Unassigned / Test Effects (" + std::to_string(UnassignedEffects.size()) + ")").c_str(),
			ImGuiTreeNodeFlags_OpenOnArrow))
	{
		for (EFFECT_DATA_FILE_ENTRY* pDataFile : UnassignedEffects)
		{
			Render_DataFiles_SavedEffectRow(*pDataFile, nullptr);
		}

		ImGui::TreePop();
	}

	if (!MigrationReferences.empty())
	{
		ImGui::Separator();

		const string MigrationLabel =
			"Advanced Migration Reference (" + std::to_string(MigrationReferences.size()) + ")";

		if (ImGui::TreeNodeEx(MigrationLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			ImGui::TextDisabled(
				"Authoring reference only. Gameplay may keep this baseline until its .unified candidate is visually approved and mapped.");

			for (const EFFECT_DATA_FILE_ENTRY* pDataFile : MigrationReferences)
			{
				const EFFECT_SKILL_TREE_ENTRY* pSkill = Find_SavedEffectSkill(SavedEffectSkillByAssetId, *pDataFile);
				string Label = "Legacy / Rollback | ";

				// 판단 4. pSkill의 참조를 얻은 경우에만 멤버 Skill에 접근한다.
				if (nullptr != pSkill)
				{
					Label += "[" + pSkill->Skill.strInputSlot + "] " + pSkill->Skill.strDisplayName + " | ";
				}

				Label += pDataFile->strAssetId + "##migration-" + pDataFile->strAssetId;

				if (ImGui::Selectable(Label.c_str(), pDataFile->strAssetId == m_DataFilesWindow.strSelectedAssetId))
				{
					m_DataFilesWindow.strSelectedAssetId = pDataFile->strAssetId;
					m_DataFilesWindow.strSelectedElementId.clear();
					Select_AuthoringDomain(pDataFile->strDomainId);
					Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), pDataFile->strAssetId + ".migrated");

					if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					{
						Try_LoadDocumentPath(
							pDataFile->Path,
							EFFECT_DOCUMENT_SOURCE::MIGRATION_REFERENCE,
							pDataFile->strAssetId);
					}
				}

				// 판단 5. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					bool bCurrentGameplayBaseline = false;

					if (pSkill)
					{
						for (const auto& Cue : pSkill->ProductCues)
						{
							if (Cue.Cue.strEffectAssetId == pDataFile->strAssetId)
							{
								bCurrentGameplayBaseline = true;
								break;
							}
						}
					}

					ImGui::SetTooltip(
						"Legacy/Rollback migration reference\nCurrent gameplay baseline: %s\nEffect Asset ID: %s\n%s",
						bCurrentGameplayBaseline ? "yes" : "no",
						pDataFile->strAssetId.c_str(),
						pDataFile->Path.string().c_str());
				}
			}

			ImGui::TreePop();
		}
	}

	ImGui::EndChild();
}

void CEffect_Tool::Open_DataFiles_SavedEffect(const EFFECT_DATA_FILE_ENTRY& Entry)
{
	// 목록의 exact 파일을 먼저 확인하고 resource owner가 원본 모델/애니메이션을 준비하게 한다.
	const string Id = Entry.strAssetId;
	const auto Expected = CEffectCatalog::Get_DirectAuthoredPath(Id);
	error_code Error;

	if (Entry.eSource != EFFECT_DOCUMENT_SOURCE::AUTHORED || Expected.empty() ||
		!std::filesystem::equivalent(Expected, Entry.Path, Error) || Error)
	{
		m_strDocumentStatus = "Saved Effect source no longer matches its exact authored path. Refresh Index.";
		return;
	}

	(void)Open_AuthoringResource({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, Id});
}

void CEffect_Tool::Render_DataFiles_SavedEffectRow(
	EFFECT_DATA_FILE_ENTRY& DataFile, const EFFECT_SKILL_TREE_ENTRY* pSkill)
{
	string RowLabel = "Saved Effect";
	bool_t bGameplayLinked = false;

	if (nullptr == pSkill)
	{
		RowLabel = nullptr != DataFile.pParsedDocument && !DataFile.pParsedDocument->strDisplayName.empty()
					   ? DataFile.pParsedDocument->strDisplayName + " | " + DataFile.strAssetId
					   : DataFile.strAssetId;
	}
	else
	{
		auto Cue = pSkill->ProductCues.begin();

		for (; Cue != pSkill->ProductCues.end(); ++Cue)
		{
			const auto& Candidate = *Cue;

			if (Candidate.Cue.strEffectAssetId == DataFile.strAssetId)
			{
				break;
			}
		}

		// 판단 1. Cue가 pSkill->ProductCues의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (Cue != pSkill->ProductCues.end())
		{
			bGameplayLinked = true;

			if (pSkill->Skill.eSkillKind == LostArk::Shared::PLAYER_SKILL_KIND::COMBO)
			{
				RowLabel = "BA " + std::to_string(Cue->iBoundClipOrdinal + 1u);
			}
			else if (pSkill->ProductCues.size() > 1u)
			{
				RowLabel = "Stage " + std::to_string(Cue->iBoundClipOrdinal + 1u);
			}
			else
			{
				RowLabel = "Gameplay Effect";
			}
		}
		else if (
			DataFile.strAssetId == ARTIST_F_UNIFIED_EFFECT_ASSET_ID ||
			DataFile.strAssetId == DIMENSION_MASTER_T_UNIFIED_EFFECT_ASSET_ID)
		{
			RowLabel = "Editable Draft (not linked to gameplay)";
		}
		else
		{
			RowLabel = "Saved Skill Draft (not cataloged or gameplay-bound)";
		}
	}

	/* The physical document is decoded only after this row opens. Its
       display name may therefore appear on the next frame; keep the ImGui
       identity stable so that loading the Element tree does not collapse it. */
	RowLabel += "###saved-" + DataFile.strAssetId;

	const bool_t bEffectSelected =
		DataFile.strAssetId == m_DataFilesWindow.strSelectedAssetId && m_DataFilesWindow.strSelectedElementId.empty();
	const bool_t bEffectOpen = ImGui::TreeNodeEx(
		RowLabel.c_str(),
		ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth |
			(bEffectSelected ? ImGuiTreeNodeFlags_Selected : 0));

	// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 m_DataFilesWindow.strSelectedAssetId에
	// DataFile.strAssetId 값을 저장한다.
	if (ImGui::IsItemClicked())
	{
		m_DataFilesWindow.strSelectedAssetId = DataFile.strAssetId;
		m_DataFilesWindow.strSelectedElementId.clear();
		Select_AuthoringDomain(DataFile.strDomainId);
		Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), DataFile.strAssetId);

		if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
		{
			Open_DataFiles_SavedEffect(DataFile);
		}
	}

	// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Effect Asset ID: %s\nGameplay mapping: %s\nTree parse: %s\n%s",
			DataFile.strAssetId.c_str(),
			bGameplayLinked ? "linked" : "not linked",
			DataFile.strDocumentParseStatus.empty() ? "not available" : DataFile.strDocumentParseStatus.c_str(),
			DataFile.Path.string().c_str());
	}

	if (!bEffectOpen)
	{
		return;
	}

	(void)Ensure_DataFileDocumentParsed(DataFile);

	if (nullptr == DataFile.pParsedDocument)
	{
		ImGui::TextDisabled(
			"%s",
			DataFile.strDocumentParseStatus.empty() ? "Saved Effect tree is unavailable."
													: DataFile.strDocumentParseStatus.c_str());
		ImGui::TreePop();
		return;
	}

	const EFFECT_DOCUMENT_DESC& Document = *DataFile.pParsedDocument;

	if (Document.Elements.empty())
	{
		ImGui::TextDisabled("This saved Effect has no drawable Elements yet.");
	}

	for (int32_t iFamily = 0; iFamily < static_cast<int32_t>(EFFECT_AUTHORING_FAMILY::END); ++iFamily)
	{
		const EFFECT_AUTHORING_FAMILY eFamily = static_cast<EFFECT_AUTHORING_FAMILY>(iFamily);
		size_t iCount = 0u;

		for (const auto& Element : Document.Elements)
		{
			if (Resolve_AuthoringFamily(Element) == eFamily)
			{
				++iCount;
			}
		}

		if (0u == iCount)
		{
			continue;
		}

		ImGui::PushID(iFamily);

		const string FamilyLabel = string(AuthoringFamily_Label(eFamily)) + " (" + std::to_string(iCount) + ")";

		if (ImGui::TreeNodeEx(FamilyLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			size_t iOrdinal = 0u;

			for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
			{
				if (Resolve_AuthoringFamily(Element) != eFamily)
				{
					continue;
				}

				++iOrdinal;
				ImGui::PushID(Element.strElementId.c_str());

				const string ElementLabel = FriendlyAuthoringElementLabel(eFamily, iOrdinal, Element);
				const bool_t bElementSelected = DataFile.strAssetId == m_DataFilesWindow.strSelectedAssetId &&
												Element.strElementId == m_DataFilesWindow.strSelectedElementId;

				if (ImGui::Selectable(ElementLabel.c_str(), bElementSelected))
				{
					m_DataFilesWindow.strSelectedAssetId = DataFile.strAssetId;
					m_DataFilesWindow.strSelectedElementId = Element.strElementId;
					Select_AuthoringDomain(DataFile.strDomainId);
					Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), DataFile.strAssetId);
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip(
						"Stable Element: %s\nFamily: %s\nSlots: %s",
						Element.strElementId.c_str(),
						AuthoringFamily_Label(eFamily),
						AuthoringElementResourceSlotSummary(Element).c_str());
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

// 화면의 “Add Element to Current Effect” 항목의 입력 분기에서 Try_AppendSavedElementToActiveDocument를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_DataFiles_Selection(const unordered_set<string>& AuthoredAssetIds)
{
	const auto SelectedDataFile = ranges::find(
		m_DataFilesWindow.Files,
		m_DataFilesWindow.strSelectedAssetId,
		&EFFECT_DATA_FILE_ENTRY::strAssetId);
	const bool_t bSelectedSavedEffect = SelectedDataFile != m_DataFilesWindow.Files.end() &&
										EFFECT_DOCUMENT_SOURCE::AUTHORED == SelectedDataFile->eSource &&
										!Is_DataFiles_MigrationReference(*SelectedDataFile, AuthoredAssetIds);
	const EFFECT_ELEMENT_DESC* pSelectedSavedElement = nullptr;

	if (bSelectedSavedEffect && nullptr != SelectedDataFile->pParsedDocument &&
		!m_DataFilesWindow.strSelectedElementId.empty())
	{
		const auto SelectedElement = ranges::find(
			SelectedDataFile->pParsedDocument->Elements,
			m_DataFilesWindow.strSelectedElementId,
			&EFFECT_ELEMENT_DESC::strElementId);

		if (SelectedElement != SelectedDataFile->pParsedDocument->Elements.end())
		{
			pSelectedSavedElement = &*SelectedElement;
		}
	}

	const bool_t bCanAppendSavedElement = nullptr != pSelectedSavedElement &&
										  AuthoringFamily_CanCreate(Resolve_AuthoringFamily(*pSelectedSavedElement)) &&
										  m_ActiveDocument.has_value() &&
										  (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource ||
										   EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource) &&
										  !Has_UnappliedDetailDraft();
	const bool_t bSelectedMigrationReference = SelectedDataFile != m_DataFilesWindow.Files.end() &&
											   Is_DataFiles_MigrationReference(*SelectedDataFile, AuthoredAssetIds);

	ImGui::BeginDisabled(!bCanAppendSavedElement);

	// 판단 1. ‘Add Element to Current Effect’에 선택 입력이 들어온 프레임에만 Try_AppendSavedElementToActiveDocument을
	// 호출한다.
	if (ImGui::Button("Add Element to Current Effect") && SelectedDataFile != m_DataFilesWindow.Files.end())
	{
		Try_AppendSavedElementToActiveDocument(
			SelectedDataFile->Path,
			SelectedDataFile->strAssetId,
			m_DataFilesWindow.strSelectedElementId);
	}

	ImGui::EndDisabled();

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Select one self-contained Mesh, Sprite, Particle, or Decal child row. Apply or Revert the open Detail draft before adding it to Current Effect. "
			"Elements with owner or transform-history dependencies require the complete Effect.");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!bSelectedSavedEffect);

	if (ImGui::Button("Load Saved Effect for Editing") && SelectedDataFile != m_DataFilesWindow.Files.end())
	{
		Open_DataFiles_SavedEffect(*SelectedDataFile);
	}

	ImGui::EndDisabled();
	ImGui::BeginDisabled(!bSelectedMigrationReference);

	if (ImGui::Button("Load Migration Reference") && SelectedDataFile != m_DataFilesWindow.Files.end())
	{
		Try_LoadDocumentPath(
			SelectedDataFile->Path,
			EFFECT_DOCUMENT_SOURCE::MIGRATION_REFERENCE,
			SelectedDataFile->strAssetId);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!m_ActiveDocument.has_value());

	if (ImGui::Button("Unload Document"))
	{
		if (Has_UnsavedWork())
		{
			m_bDiscardConfirmationRequested = true;
		}
		else
		{
			Discard_ActiveDocument();
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Refresh Index"))
	{
		Refresh_AllEffects(true);
		Refresh_DataFiles();
	}
}

// 화면의 “Load Advanced Document” 항목의 입력 분기에서 Try_LoadDocumentPath를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_DataFiles_References(const string& strDataFileSearch)
{
	// 판단 1. ‘Reference Files (read-only)’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::CollapsingHeader("Reference Files (read-only)"))
	{
		ImGui::BeginChild("AdvancedEffectDataFileList", ImVec2(0.f, 110.f), true);

		for (const EFFECT_DATA_FILE_ENTRY& Entry : m_DataFilesWindow.Files)
		{
			if (Entry.eSource == EFFECT_DOCUMENT_SOURCE::AUTHORED ||
				Entry.strDomainId != m_DataFilesWindow.strSelectedDomainId ||
				!Contains_NoCase(Entry.strAssetId, strDataFileSearch))
			{
				continue;
			}

			const string Label = string("[") + Source_Label(Entry.eSource) + "] " + Entry.strAssetId;

			if (ImGui::Selectable(Label.c_str(), Entry.strAssetId == m_DataFilesWindow.strSelectedAssetId))
			{
				m_DataFilesWindow.strSelectedAssetId = Entry.strAssetId;
				m_DataFilesWindow.strSelectedElementId.clear();
				Select_AuthoringDomain(Entry.strDomainId);

				if (EFFECT_DOCUMENT_SOURCE::IMPORTED_REFERENCE == Entry.eSource)
				{
					m_strDocumentStatus =
						"Selected extraction draft is reference-only; use All Effects to load one admitted Source Element.";
				}
				else
				{
					Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), Entry.strAssetId);

					if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					{
						Try_LoadDocumentPath(Entry.Path, Entry.eSource, Entry.strAssetId);
					}
				}
			}
		}

		ImGui::EndChild();

		const auto SelectedAdvancedDocument = ranges::find(
			m_DataFilesWindow.Files,
			m_DataFilesWindow.strSelectedAssetId,
			&EFFECT_DATA_FILE_ENTRY::strAssetId);
		const bool_t bSelectedAdvancedDocumentLoadable =
			SelectedAdvancedDocument != m_DataFilesWindow.Files.end() &&
			SelectedAdvancedDocument->eSource != EFFECT_DOCUMENT_SOURCE::AUTHORED &&
			SelectedAdvancedDocument->eSource != EFFECT_DOCUMENT_SOURCE::IMPORTED_REFERENCE;

		ImGui::BeginDisabled(!bSelectedAdvancedDocumentLoadable);

		// 판단 1-1. ‘Load Advanced Document’에 선택 입력이 들어온 프레임에만 Try_LoadDocumentPath을 호출한다.
		if (ImGui::Button("Load Advanced Document") && SelectedAdvancedDocument != m_DataFilesWindow.Files.end())
		{
			Try_LoadDocumentPath(
				SelectedAdvancedDocument->Path,
				SelectedAdvancedDocument->eSource,
				SelectedAdvancedDocument->strAssetId);
		}

		ImGui::EndDisabled();
	}
}

NS_END
