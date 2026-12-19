// 발탄 Area의 고정 이펙트·에테르 배치를 편집·미리보기·저장하고 시네마틱 이펙트 목록과 편집 연결을 제공한다.

#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "EffectAuthoringPaths.h"
#include "imgui.h"
#include "EffectAuthoringSequencer.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_DirectAuthoredSourceIndex.h"
#include "EffectResourceCatalog.h"
#include "CompositionEditing.h"
#include "EffectV2_Catalog.h"
#include "Effect_Object.h"
#include "Effect_Presentation.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "Logic_DimensionMaster.h"
#include "ClientDeveloperTools.h"
#include "Model.h"
#include "Transform.h"
#include "MapEffectPlayer.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

// 편집 화면의 표시명과 실제 저작 원본 포인터를 분리해 둔다. 이름을 그리면서도 사용자가 선택한 원본을 다시 찾을 수 있다.
struct CEffect_Tool::SOURCE_ROW final
{
	const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY* pSource = nullptr;
	string strName;
};

struct CEffect_Tool::AREA_EFFECT_ROLLBACK final
{
	const string& CandidateMapRaw;
	const std::filesystem::path& EffectPath;
	string& PreviousCatalogRaw;
	string& CandidateCatalogRaw;
	std::filesystem::path& CatalogPath;
	const string& EffectRaw;
	bool_t& bEffectWritten;
	bool_t& bCatalogWritten;
	bool_t& bMapWritten;
	bool_t& bPublished;
	bool_t& bRuntimeCatalogCommitted;
	shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION>& RuntimeCandidate;
	const std::filesystem::path& ProjectRoot;
	const std::filesystem::path& Publisher;
};

void CEffect_Tool::Render_ValtanTreeResources(const string& strSearch)
{
	if (!ImGui::TreeNode("Resources"))
	{
		return;
	}

	Render_ValtanCinematicEffectSection(strSearch);
	Render_ValtanEffectResourceSection(strSearch);
	ImGui::TreePop();
}

void CEffect_Tool::Render_ValtanPatternActions(set<string, std::less<>>& VisiblePatternIds)
{
	const VALTAN_PATTERN_VIEW* pSelectedPattern =
		m_strSelectedValtanPatternId.empty() ? nullptr : Find_ValtanPattern(m_strSelectedValtanPatternId);

	if (nullptr != pSelectedPattern && !VisiblePatternIds.contains(pSelectedPattern->strPatternId))
	{
		pSelectedPattern = nullptr;
		m_strSelectedValtanPatternId.clear();
	}

	ImGui::TextWrapped(
		"Selected Pattern: %s",
		nullptr == pSelectedPattern
			? "(select one Pattern row)"
			: (pSelectedPattern->strDisplayName.empty() ? pSelectedPattern->strPatternId.c_str()
														: pSelectedPattern->strDisplayName.c_str()));
	string DeleteReason;
	const bool_t bCanDelete = Can_DeleteSelectedValtanPatternEffect(DeleteReason);
	ImGui::SameLine();
	ImGui::BeginDisabled(!bCanDelete);

	// 판단 1. ‘Delete Effect’에 선택 입력이 들어온 프레임에만 m_PendingValtanPatternEffectDeletion에
	// m_SelectedValtanPatternEffect 값을 저장한다.
	if (ImGui::Button("Delete Effect"))
	{
		m_PendingValtanPatternEffectDeletion = m_SelectedValtanPatternEffect;
		ImGui::OpenPopup("Delete Effect##ValtanPatternEffect");
	}

	ImGui::EndDisabled();

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("%s", DeleteReason.c_str());
	}

	bool_t bDeleteAttemptedThisFrame = false;

	if (ImGui::BeginPopupModal("Delete Effect##ValtanPatternEffect", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		if (!m_PendingValtanPatternEffectDeletion.has_value())
		{
			ImGui::TextWrapped("The selected Effect changed before confirmation. Cancel and select it again.");
		}
		else
		{
			const VALTAN_PATTERN_EFFECT_SELECTION& Pending = *m_PendingValtanPatternEffectDeletion;
			ImGui::TextWrapped("Pattern: %s", Pending.strPatternId.c_str());
			ImGui::TextWrapped("Effect: %s", Pending.strEffectAssetId.c_str());

			if (VALTAN_PATTERN_EFFECT_SELECTION_KIND::PRODUCT_CUE_LINK == Pending.eKind)
			{
				ImGui::TextWrapped(
					"Remove %zu exact Product cue connection(s) from this Pattern only?",
					Pending.CueIds.size());
				ImGui::TextDisabled(
					"The shared Effect asset, authored file, catalog row, and other Pattern links are preserved.");
			}
			else
			{
				ImGui::TextWrapped("Delete this unsaved DRAFT_ATTACHED ownership and its exact authored Effect file?");
				ImGui::TextDisabled("Server Pattern and Product presentation data are not changed.");
			}
		}

		if (ImGui::Button("Cancel"))
		{
			m_PendingValtanPatternEffectDeletion.reset();
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(!m_PendingValtanPatternEffectDeletion.has_value());

		if (ImGui::Button("Confirm Delete"))
		{
			bDeleteAttemptedThisFrame = true;
			(void)Try_DeleteSelectedValtanPatternEffect();
			m_PendingValtanPatternEffectDeletion.reset();
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndDisabled();
		ImGui::EndPopup();
	}

	/* Delete may replace the pattern tree or sidecar vectors. Never reuse the
			   render-frame pointers captured above after a confirmed transaction. */
	if (bDeleteAttemptedThisFrame)
	{
		return;
	}

	if (!m_strValtanPatternEffectStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strValtanPatternEffectStatus.c_str());
	}
}

void CEffect_Tool::Render_ValtanPatternTreeSection(const string& strSearch)
{

	// 판단 1. 목록 위치만 옮긴다. strict Product join 실패 때도 저장본의 exact-path
	// metadata와 편집 진입은 계속 준비하여 기존 authored source를 숨기지 않는다.
	if (!m_bValtanEffectResourceLoadAttempted)
	{
		(void)Refresh_ValtanEffectResourceSnapshot();
	}

	/* Retired local-preview labels are intentionally not rendered:
	   "Manual Test | P"
	   "Animation-first manual test | phase %u | source chain %s | automatic rotation disabled"
	   Animator order now comes from ManualTests. All Effects and Valtan Boss Tool
	   both submit the one shared typed Server test service. */
	if (m_ValtanPatternProductUnlinkOperation.has_value())
	{
		ImGui::TextDisabled("Updating Pattern links...");

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", m_strValtanPatternEffectStatus.c_str());
		}

		return;
	}

	if (!m_bValtanAreaMapEffectLoadAttempted)
	{
		Refresh_ValtanAreaStaticEffects();
	}

	if (VALTAN_VIEW_ADMISSION::UNLOADED == m_eValtanPatternTreeAdmission && !m_bValtanPatternTreeLoadAttempted)
	{
		Refresh_ValtanPatternTree();
	}

	if (m_bValtanPatternTreeReloadRetryPending && ImGui::GetTime() >= m_dNextValtanPatternTreeReloadRetrySeconds)
	{
		(void)Refresh_ValtanPatternTree();
	}

	if (!m_bValtanPatternTreeLastRefreshSucceeded && !m_strValtanPatternTreeStatus.empty())
	{
		ImGui::TextDisabled("Pattern refresh failed");

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", m_strValtanPatternTreeStatus.c_str());
		}
	}

	if (Can_DisplayValtanView(m_eValtanPatternTreeAdmission) && !Can_MutateValtanView(m_eValtanPatternTreeAdmission))
	{
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.18f, 1.f), "STALE PRESERVED / READ ONLY");
	}

	if (!m_bValtanPatternAuthoringEffectsLastRefreshSucceeded && !m_strValtanPatternAuthoringEffectsStatus.empty())
	{
		ImGui::TextDisabled("Pattern Effect ownership unavailable");

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", m_strValtanPatternAuthoringEffectsStatus.c_str());
		}
	}

	if (!Can_DisplayValtanView(m_eValtanPatternTreeAdmission) ||
		(!m_bValtanPatternTreeLoaded && m_bValtanProductFallbackReady))
	{
		// 판단 3. ‘Independent’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::TreeNode("Independent"))
		{
			Render_ValtanExactAuthoredSourceSection(strSearch);
			Render_ValtanAreaStaticEffectSection(strSearch);
			Render_ValtanTreeResources(strSearch);
			ImGui::TreePop();
		}

		if (ImGui::TreeNode("Pattern"))
		{
			if (m_bValtanProductFallbackReady)
			{
				Render_ValtanProductFallbackSection(strSearch);
			}
			else
			{
				ImGui::TextDisabled("Refresh to load Pattern folders.");
			}

			ImGui::TreePop();
		}

		return;
	}

	vector<const VALTAN_INDEPENDENT_EFFECT_VIEW*> IndependentRows;
	IndependentRows.reserve(m_ValtanPatternTree.IndependentEffects.size());
	set<string, std::less<>> VisibleIndependentIds;
	bool_t bInventoryExact = true;

	// 판단 4. IndependentRows에 넣을 값은 m_ValtanPatternTree.IndependentEffects의 각 항목에서 가져온다.
	for (const VALTAN_INDEPENDENT_EFFECT_VIEW& Effect : m_ValtanPatternTree.IndependentEffects)
	{
		// 판단 4-1. VisibleIndependentIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 bInventoryExact에 false 값을 저장한다.
		if (Effect.strIndependentEffectId.empty() || Effect.strEffectAssetId.empty() ||
			Effect.strOwnerPatternId.empty() || Effect.strOwnerStageId.empty() ||
			!VisibleIndependentIds.insert(Effect.strIndependentEffectId).second)
		{
			bInventoryExact = false;
			continue;
		}

		IndependentRows.push_back(&Effect);
	}

	vector<const VALTAN_PATTERN_VIEW*> CorePatterns;
	CorePatterns.reserve(m_ValtanToolTestInventory.CorePatternIds.size());
	set<string, std::less<>> VisiblePatternIds;

	for (const string& strPatternId : m_ValtanToolTestInventory.CorePatternIds)
	{
		const VALTAN_PATTERN_VIEW* pPattern = Find_ValtanPattern(strPatternId);

		// 판단 5. VisiblePatternIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 bInventoryExact에 false 값을 저장한다.
		if (nullptr == pPattern || !VisiblePatternIds.insert(pPattern->strPatternId).second)
		{
			bInventoryExact = false;
			continue;
		}

		CorePatterns.push_back(pPattern);
	}

	vector<const VALTAN_PATTERN_VIEW*> AnimatorPatterns;
	AnimatorPatterns.reserve(m_ValtanToolTestInventory.AnimatorPatternIds.size());

	for (const string& strPatternId : m_ValtanToolTestInventory.AnimatorPatternIds)
	{
		const VALTAN_PATTERN_VIEW* pPattern = Find_ValtanPattern(strPatternId);

		if (nullptr == pPattern || !pPattern->bManualServerTest || !VisiblePatternIds.insert(strPatternId).second)
		{
			bInventoryExact = false;
			continue;
		}

		AnimatorPatterns.push_back(pPattern);
	}

	vector<const VALTAN_PATTERN_VIEW*> DerivedPatterns;
	DerivedPatterns.reserve(m_ValtanToolTestInventory.DerivedPatternIds.size());

	for (const string& strPatternId : m_ValtanToolTestInventory.DerivedPatternIds)
	{
		const VALTAN_PATTERN_VIEW* pPattern = Find_ValtanPattern(strPatternId);

		if (nullptr == pPattern || !pPattern->bManualServerTest ||
			"DERIVED_SERVER_PATTERN" != pPattern->strAdmissionState || !VisiblePatternIds.insert(strPatternId).second)
		{
			bInventoryExact = false;
			continue;
		}

		DerivedPatterns.push_back(pPattern);
	}

	if (m_ValtanPatternTree.IndependentEffects.size() != IndependentRows.size() ||
		m_ValtanToolTestInventory.CorePatternIds.size() != CorePatterns.size() ||
		m_ValtanToolTestInventory.AnimatorPatternIds.size() != AnimatorPatterns.size() ||
		m_ValtanToolTestInventory.Get_PatternCount() != VisiblePatternIds.size() ||
		m_ValtanToolTestInventory.DerivedPatternIds.size() != DerivedPatterns.size())
	{
		bInventoryExact = false;
	}

	if (!bInventoryExact)
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.45f, 0.35f, 1.f),
			"Valtan All Effects inventory is incomplete (%zu/%zu Effects, %zu/%zu Patterns); no legacy or replacement row was substituted.",
			IndependentRows.size(),
			m_ValtanPatternTree.IndependentEffects.size(),
			VisiblePatternIds.size(),
			m_ValtanToolTestInventory.Get_PatternCount());
	}

#ifdef _DEBUG
	if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands())
	{
		const string& strSharedPatternId = pApp->Debug_GetSelectedCompletePlayPatternId();

		if (!strSharedPatternId.empty() && VisiblePatternIds.contains(strSharedPatternId) &&
			m_strSelectedValtanPatternId != strSharedPatternId)
		{
			m_strSelectedValtanPatternId = strSharedPatternId;
			m_SelectedValtanPatternEffect.reset();
		}
	}
#endif

	string CreatedPattern;
	const bool_t bReveal = m_AllEffectsView.bRevealCreatedEffect && m_ActiveDocument &&
						   Try_GetValtanCreationPattern(m_ActiveDocument->strEffectAssetId, CreatedPattern);

	if (!strSearch.empty() || (bReveal && CreatedPattern.empty()))
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	if (ImGui::TreeNodeEx("Independent", ImGuiTreeNodeFlags_OpenOnArrow))
	{
		Render_ValtanExactAuthoredSourceSection(strSearch);

		if (ImGui::TreeNode("Placed Effects"))
		{
			for (const auto* Effect : IndependentRows)
			{
				Render_ValtanIndependentEffectNode(*Effect, strSearch);
			}

			Render_ValtanAreaStaticEffectSection(strSearch);
			ImGui::TreePop();
		}

		Render_ValtanTreeResources(strSearch);
		ImGui::TreePop();
	}

	if (!strSearch.empty() || (bReveal && !CreatedPattern.empty()))
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	if (!ImGui::TreeNodeEx("Pattern", ImGuiTreeNodeFlags_OpenOnArrow))
	{
		m_AllEffectsView.bRevealCreatedEffect = false;
		return;
	}

	vector<const VALTAN_PATTERN_VIEW*> Patterns = CorePatterns;
	Patterns.insert(Patterns.end(), DerivedPatterns.begin(), DerivedPatterns.end());
	Patterns.insert(Patterns.end(), AnimatorPatterns.begin(), AnimatorPatterns.end());
	ranges::stable_sort(Patterns, {}, &VALTAN_PATTERN_VIEW::strDisplayName);

	for (const auto* Pattern : Patterns)
	{
		Render_ValtanPatternNode(*Pattern, "Pattern", strSearch);
	}

	m_AllEffectsView.bRevealCreatedEffect = false;

	if (m_SelectedValtanPatternEffect && ImGui::TreeNode("Selected Effect"))
	{

		Render_ValtanPatternActions(VisiblePatternIds);
		ImGui::TreePop();
	}

	ImGui::TreePop();
}

bool CEffect_Tool::Matches_EncounterPattern(const string& strSearch, const ENCOUNTER_PATTERN_REFERENCE& Pattern)
{
	if (strSearch.empty() || Contains_NoCase(Pattern.patternId, strSearch) ||
		Contains_NoCase(Pattern.displayName, strSearch) || Contains_NoCase(Pattern.actionId, strSearch))
	{
		return true;
	}

	// 판단 1. Pattern.stages의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& Stage : Pattern.stages)
	{
		if (Contains_NoCase(Stage.stageId, strSearch) || Contains_NoCase(Stage.actionId, strSearch))
		{
			return true;
		}
	}

	return false;
}

void CEffect_Tool::Render_EncounterGroup(
	const string& strSearch, const char_t* const pLabel, const vector<const ENCOUNTER_PATTERN_REFERENCE*>& Patterns)
{
	size_t iVisible = 0u;

	for (const auto& pPattern : Patterns)
	{
		if (nullptr != pPattern && Matches_EncounterPattern(strSearch, *pPattern))
		{
			++iVisible;
		}
	}

	if (0u == iVisible)
	{
		return;
	}

	const string Label = string(pLabel) + " (" + std::to_string(Patterns.size()) + ")";

	if (!ImGui::TreeNodeEx(Label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
	{
		return;
	}

	for (const ENCOUNTER_PATTERN_REFERENCE* const pPattern : Patterns)
	{
		// 판단 1. pPattern의 멤버 patternId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pPattern || !Matches_EncounterPattern(strSearch, *pPattern))
		{
			continue;
		}

		ImGui::PushID(pPattern->patternId.c_str());

		const string PatternLabel =
			(pPattern->displayName.empty() ? pPattern->patternId : pPattern->displayName) + "###productFallbackPattern";

		if (ImGui::TreeNodeEx(PatternLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			ImGui::TextDisabled(
				"%s | entry %s | %u ms",
				pPattern->patternId.c_str(),
				pPattern->actionId.c_str(),
				pPattern->iTotalDurationMs);

			for (const ENCOUNTER_STAGE_REFERENCE& Stage : pPattern->stages)
			{
				ImGui::BulletText(
					"%s | %s | %s | %u ms%s",
					Stage.stageId.c_str(),
					Stage.stageKind.c_str(),
					Stage.actionId.c_str(),
					Stage.iDurationMs,
					Stage.bHasCounterHitBranch ? " | COUNTER" : "");
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

// RenderGroup에 "PRODUCT GIMMICK PATTERNS / READ-ONLY", Gimmicks를 인자로 전달한다.
void CEffect_Tool::Render_ValtanProductFallbackSection(const string& strSearch)
{
	ImGui::TextColored(ImVec4(1.f, 0.72f, 0.18f, 1.f), "READ-ONLY PRODUCT FALLBACK");

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Refresh the Pattern list before playback. Saved Effects remain available in Independent.");
	}

	vector<const ENCOUNTER_PATTERN_REFERENCE*> Gimmicks;
	vector<const ENCOUNTER_PATTERN_REFERENCE*> Rotation;

	for (const ENCOUNTER_PATTERN_REFERENCE& Pattern : m_ValtanProductFallbackEncounter.Get_Patterns())
	{
		(0u != Pattern.iTriggerHealthBar ? Gimmicks : Rotation).push_back(&Pattern);
	}

	Render_EncounterGroup(strSearch, "PRODUCT GIMMICK PATTERNS / READ-ONLY", Gimmicks);
	Render_EncounterGroup(strSearch, "PRODUCT ROTATION PATTERNS / READ-ONLY", Rotation);
}

bool CEffect_Tool::Compare_ValtanSourceRows(const SOURCE_ROW& A, const SOURCE_ROW& B)
{
	if (A.strName != B.strName)
	{
		return A.strName < B.strName;
	}

	return A.pSource->strEffectAssetId < B.pSource->strEffectAssetId;
}

void CEffect_Tool::Render_ValtanSourceRows(vector<SOURCE_ROW>& Rows)
{

	ranges::sort(Rows, Compare_ValtanSourceRows);

	// Use the All Effects window's scrollbar; each source has one compact row.
	if (!ImGui::BeginTable("##SavedEffectRows", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
	{
		return;
	}

	ImGui::TableSetupColumn("Effect", ImGuiTableColumnFlags_WidthStretch);
	ImGui::TableSetupColumn(
		"Editor",
		ImGuiTableColumnFlags_WidthFixed,
		ImGui::CalcTextSize("Open Editor").x + ImGui::GetStyle().FramePadding.x * 2.f);

	for (const auto& Row : Rows)
	{
		const auto* Source = Row.pSource;
		ImGui::PushID(Source->strEffectAssetId.c_str());

		const bool_t bActive = m_ActiveDocument.has_value() &&
							   m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
							   m_ActiveDocument->strEffectAssetId == Source->strEffectAssetId;

		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);

		const bool_t bOpen = ImGui::TreeNodeEx(
			(Row.strName + "###SavedEffect").c_str(),
			ImGuiTreeNodeFlags_OpenOnArrow | (bActive ? ImGuiTreeNodeFlags_Selected : 0));

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s\n%s", Row.strName.c_str(), Source->strEffectAssetId.c_str());
		}

		ImGui::TableSetColumnIndex(1);
		string EditableStatus;
		const auto* EditablePath = Observe_DirectAuthoredEditablePath(Source->strEffectAssetId, EditableStatus);
		ImGui::BeginDisabled(bActive || nullptr == EditablePath);

		if (ImGui::SmallButton("Open Editor") && EditablePath)
		{
			string ExactStatus;
			const auto* ExactPath = Resolve_DirectAuthoredEditablePath(Source->strEffectAssetId, ExactStatus);

			if (!ExactPath)
			{
				m_strElementStatus = std::move(ExactStatus);
			}
			else
			{
				Try_OpenValtanStandaloneEffect(*ExactPath, Source->strEffectAssetId);
			}
		}

		ImGui::EndDisabled();

		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("%s", bActive ? "This saved Effect is already open." : EditableStatus.c_str());
		}

		if (bOpen)
		{
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextWrapped("Effect: %s", Source->strEffectAssetId.c_str());
			ImGui::TextWrapped("Path: %s", Source->Path.generic_string().c_str());

			if (!Source->strPatternId.empty())
			{
				ImGui::TextWrapped(
					"Linked occurrence: %s / %s / %s",
					Source->strPatternId.c_str(),
					Source->strStageId.c_str(),
					Source->strActionId.c_str());
			}
			else if (!Source->strCombatObjectArchetypeId.empty())
			{
				ImGui::TextWrapped(
					"Combat object: %s / %s",
					Source->strCombatObjectArchetypeId.c_str(),
					Source->strClientVisualId.c_str());
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::EndTable();
}

void CEffect_Tool::Render_ValtanExactAuthoredSourceSection(const string& strSearch, const string& strPatternId)
{
	// Engine::CProfilerScope SourceProfile(
	// CGameInstance::Get().Get_Profiler(), "EffectTool.Valtan.SavedSources");
	vector<const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY*> VisibleSources;
	VisibleSources.reserve(m_ValtanExactAuthoredSources.size());

	// 판단 1. VisibleSources에 넣을 값은 m_ValtanExactAuthoredSources의 각 항목에서 가져온다.
	for (const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Source : m_ValtanExactAuthoredSources)
	{
		string CreationPattern;
		const bool_t bHasFolder = Try_GetValtanCreationPattern(Source.strEffectAssetId, CreationPattern);

		// 판단 1-1. CreationPattern와 strPatternId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (strPatternId.empty() ? (bHasFolder && !CreationPattern.empty())
								 : (!bHasFolder || CreationPattern != strPatternId))
		{
			continue;
		}

		const auto AuthoringLabel = m_ValtanEffectAuthoringLabels.find(Source.strEffectAssetId);
		const bool_t bMatches =
			strSearch.empty() ||
			(AuthoringLabel != m_ValtanEffectAuthoringLabels.end() &&
			 Contains_NoCase(AuthoringLabel->second.strSearchText, strSearch)) ||
			Contains_NoCase(Source.strEffectAssetId, strSearch) ||
			Contains_NoCase(Source.strOwnerArchetypeId, strSearch) || Contains_NoCase(Source.strPatternId, strSearch) ||
			Contains_NoCase(Source.strStageId, strSearch) || Contains_NoCase(Source.strActionId, strSearch) ||
			Contains_NoCase(Source.strCombatObjectArchetypeId, strSearch) ||
			Contains_NoCase(Source.strClientVisualId, strSearch) ||
			// 파일 경로 변환은 검색의 다른 metadata가 모두 불일치할 때만 필요하다.
			Contains_NoCase(Source.Path.generic_string(), strSearch);

		if (bMatches)
		{
			VisibleSources.push_back(&Source);
		}
	}

	// 아직 저장하지 않은 새 Effect도 생성 위치에 즉시 보인다. 파일 inventory에 가짜 행을 추가하지 않는다.
	string ActivePattern;

	if (m_ActiveDocument && m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT &&
		Try_GetValtanCreationPattern(m_ActiveDocument->strEffectAssetId, ActivePattern) &&
		ActivePattern == strPatternId)
	{
		ImGui::Selectable((m_ActiveDocument->strDisplayName + " *###NewEffect").c_str(), true);

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Unsaved Effect. Save Changes preserves this folder.");
		}
	}

	if (m_ValtanEffectAuthoringLabels.empty() && !m_strValtanEffectAuthoringLabelStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strValtanEffectAuthoringLabelStatus.c_str());
	}

	if (VisibleSources.empty())
	{
		if (strPatternId.empty())
		{
			ImGui::TextDisabled("No saved Effect matches the search.");
		}

		return;
	}

	// CEffect_Tool::Render_ValtanExactAuthoredSourceSection의 Sources에서 pSource, strName를 함께 보관한다.

	vector<SOURCE_ROW> Sources;
	Sources.reserve(VisibleSources.size());

	for (const auto* Source : VisibleSources)
	{
		const auto Label = m_ValtanEffectAuthoringLabels.find(Source->strEffectAssetId);
		Sources.push_back(
			{Source,
			 Label != m_ValtanEffectAuthoringLabels.end() ? Label->second.strDisplayName : Source->strEffectAssetId});
	}

	Render_ValtanSourceRows(Sources);
}

void CEffect_Tool::Render_ValtanResourceRows(
	const string& strSearch, const char_t* pLabel, const vector<const EFFECT_RESOURCE_DESCRIPTOR*>& Rows)
{
	const string Label = string(pLabel) + " (" + std::to_string(Rows.size()) + ")";

	if (!strSearch.empty())
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	if (!ImGui::TreeNodeEx(Label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
	{
		return;
	}

	for (const EFFECT_RESOURCE_DESCRIPTOR* pResource : Rows)
	{
		// 판단 1. pResource의 멤버 Key에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pResource)
		{
			continue;
		}

		ImGui::PushID(pResource->Key.strStableId.c_str());

		const auto AuthoringLabel = m_ValtanEffectAuthoringLabels.find(pResource->Key.strStableId);
		const string& DisplayName = AuthoringLabel != m_ValtanEffectAuthoringLabels.end()
										? AuthoringLabel->second.strDisplayName
										: pResource->strDisplayLabel;

		ImGui::TextWrapped("%s | %s", DisplayName.c_str(), pResource->strCategoryLabel.c_str());

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", pResource->Key.strStableId.c_str());
		}

		ImGui::SameLine();

		const bool_t bCanOpen =
			Can_MutateValtanView(m_eValtanEffectResourceAdmission) && pResource->Capabilities.bCanLoad;

		ImGui::BeginDisabled(!bCanOpen);

		const char_t* pAction =
			EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT == pResource->Key.eOwnerKind ? "Open Editor" : "Open Owner Tool";

		if (ImGui::SmallButton(pAction))
		{
			(void)Open_ValtanEffectResource(*pResource);
		}

		ImGui::EndDisabled();

		if (!bCanOpen && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"Read-only last-good snapshot. Resolve the join error and Refresh "
				"before opening a mutable owner editor.");
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

// 발탄 이펙트 리소스 스냅샷을 갱신해 그룹·합성과 단일 요소를 분리하고 검색·선택 및 수정 가능 상태에 맞춰 리소스 섹션을 그린다.
void CEffect_Tool::Render_ValtanEffectResourceSection(const string& strSearch)
{
	if (!m_bValtanEffectResourceLoadAttempted)
	{
		(void)Refresh_ValtanEffectResourceSnapshot();
	}

	if (!Can_MutateValtanView(m_eValtanEffectResourceAdmission) && !m_strValtanEffectResourceStatus.empty())
	{
		ImGui::TextDisabled("Effect resources unavailable");

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", m_strValtanEffectResourceStatus.c_str());
		}
	}

	if (!Can_DisplayValtanView(m_eValtanEffectResourceAdmission) || nullptr == m_pValtanEffectResourceSnapshot ||
		!m_pValtanEffectResourceSnapshot->Is_Ready())
	{
		return;
	}

	vector<const EFFECT_RESOURCE_DESCRIPTOR*> Groups;
	vector<const EFFECT_RESOURCE_DESCRIPTOR*> Leaves;
	unordered_set<string> SeparateRestoreIds;

	for (const auto& Source : m_ValtanExactAuthoredSources)
	{
		if (m_ValtanFullRestoreSourceClips.contains(Source.strEffectAssetId))
		{
			SeparateRestoreIds.insert(Source.strEffectAssetId);
		}
	}

	for (const EFFECT_RESOURCE_DESCRIPTOR& Resource : m_pValtanEffectResourceSnapshot->Get_Resources())
	{
		// Exact saved restores are listed once in the dedicated Pattern tree.
		if (Resource.Key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
			SeparateRestoreIds.contains(Resource.Key.strStableId))
		{
			continue;
		}

		const auto AuthoringLabel = m_ValtanEffectAuthoringLabels.find(Resource.Key.strStableId);

		if (!strSearch.empty() && !Contains_NoCase(Resource.Key.strStableId, strSearch) &&
			!Contains_NoCase(Resource.strDisplayLabel, strSearch) &&
			!Contains_NoCase(Resource.strCategoryLabel, strSearch) &&
			(AuthoringLabel == m_ValtanEffectAuthoringLabels.end() ||
			 !Contains_NoCase(AuthoringLabel->second.strSearchText, strSearch)))
		{
			continue;
		}

		(Resource.Capabilities.bComposite ? Groups : Leaves).push_back(&Resource);
	}

	const string RootLabel = "EFFECT RESOURCES (" + std::to_string(Groups.size() + Leaves.size()) + "/" +
							 std::to_string(m_pValtanEffectResourceSnapshot->Get_Resources().size()) + ")";

	if (!strSearch.empty())
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	if (!ImGui::TreeNodeEx(RootLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
	{
		return;
	}

	if (!Can_MutateValtanView(m_eValtanEffectResourceAdmission))
	{
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.18f, 1.f), "STALE PRESERVED / READ ONLY");
	}

	Render_ValtanResourceRows(strSearch, "GROUPS / COMPOSITIONS", Groups);
	Render_ValtanResourceRows(strSearch, "LEAVES", Leaves);
	ImGui::TreePop();
}

// 화면의 “Open Editor” 항목의 입력 분기에서 Open_ClassMovie를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ValtanCinematicEffectSection(const string& strSearch)
{
	if (!m_bValtanCinematicEffectLoadAttempted)
	{
		(void)Refresh_ValtanCinematicEffectLibrary();
	}

	if (!m_bValtanEffectResourceLoadAttempted)
	{
		(void)Refresh_ValtanEffectResourceSnapshot();
	}

	if (!strSearch.empty())
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	if (!ImGui::TreeNodeEx("CINEMATIC EFFECTS", ImGuiTreeNodeFlags_OpenOnArrow))
	{
		return;
	}

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", m_strValtanCinematicEffectStatus.c_str());
	}

	for (const auto& group : m_ValtanCinematicEffectLibrary.Groups)
	{
		const bool groupMatches = strSearch.empty() || Contains_NoCase(group.strDisplayName, strSearch) ||
								  Contains_NoCase(group.strSourceDisplayName, strSearch) ||
								  Contains_NoCase(group.strSequenceId, strSearch) ||
								  Contains_NoCase(group.strPatternId, strSearch);

		// Keep every track occurrence visible while giving each shared Effect one editor row.
		map<string, vector<const VALTAN_CINEMATIC_EFFECT_OCCURRENCE*>> rows;

		for (const auto& effect : group.Effects)
		{
			const auto* resource =
				m_pValtanEffectResourceSnapshot ? m_pValtanEffectResourceSnapshot->Find(effect.Key) : nullptr;

			if (groupMatches || Contains_NoCase(effect.Key.strStableId, strSearch) ||
				Contains_NoCase(effect.strTrackId, strSearch) ||
				(resource && Contains_NoCase(resource->strDisplayLabel, strSearch)))
			{
				rows[effect.Key.strStableId].push_back(&effect);
			}
		}

		if (!groupMatches && rows.empty())
		{
			continue;
		}

		ImGui::PushID(group.strSequenceId.c_str());

		if (!strSearch.empty())
		{
			ImGui::SetNextItemOpen(true, ImGuiCond_Always);
		}

		const string label = group.strDisplayName + " (" + std::to_string(rows.size()) + " Effects / " +
							 std::to_string(group.Effects.size()) + " occurrences)";

		if (ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			ImGui::TextWrapped("%s | %u ms", group.strSourceDisplayName.c_str(), group.iDurationMs);

			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s\n%s", group.strSequenceId.c_str(), group.strInstanceId.c_str());
			}

			if (group.strPatternId == "VALTAN_ENTRANCE_CINEMATIC")
			{
				// 판단 2. ‘Open Editor’에 선택 입력이 들어온 프레임에만 Open_ClassMovie을 호출한다.
				if (ImGui::Button("Open Editor##CompleteCinematic"))
				{
					(void)Open_ClassMovie("valtan.entrance");
				}

				ImGui::SameLine();

				if (ImGui::Button("Play All##CompleteCinematic") && Open_ClassMovie("valtan.entrance"))
				{
					(void)Play_ClassMovie();
				}
			}

			if (group.Effects.empty())
			{
				ImGui::TextDisabled("This sequence has no Effect tracks.");
			}

			for (const auto& [id, occurrences] : rows)
			{
				const EFFECT_RESOURCE_KEY key = occurrences.front()->Key;
				const auto* resource =
					m_pValtanEffectResourceSnapshot ? m_pValtanEffectResourceSnapshot->Find(key) : nullptr;
				string editableStatus;
				const bool exactSource = key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
										 Observe_DirectAuthoredEditablePath(id, editableStatus) != nullptr;
				const bool available = exactSource || (resource && resource->Capabilities.bCanLoad);
				const string effectLabel =
					resource && !resource->strDisplayLabel.empty() ? resource->strDisplayLabel : id;

				ImGui::PushID(id.c_str());

				const bool open = ImGui::TreeNodeEx(effectLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow);

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s\n%zu sequence occurrences", id.c_str(), occurrences.size());
				}

				if (open)
				{
					ImGui::BeginDisabled(!available);

					if (ImGui::SmallButton("Open Editor"))
					{
						(void)Open_AuthoringResource(key);
					}

					ImGui::SameLine();

					if (ImGui::SmallButton("Preview"))
					{
						(void)Preview_EffectResource(key, m_strElementStatus);
					}

					ImGui::SameLine();

					if (ImGui::SmallButton("Copy Resource"))
					{
						auto transfer = std::make_shared<COMPOSITION_EFFECT_TRANSFER>();
						COMPOSITION_EFFECT_ITEM item;
						item.resourceKind = key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT ? "V1_EFFECT"
											: key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V2_LEAF   ? "LEAF"
																									  : "GROUP";
						item.resourceId = id;
						item.displayName = effectLabel;
						transfer->label = effectLabel;
						transfer->items.push_back(std::move(item));
						CCompositionClipboard::Get().Write(std::move(transfer));
						m_strElementStatus =
							"Copied Effect resource. Paste into the selected Composition at its cursor.";
					}

					ImGui::EndDisabled();

					if (!available)
					{
						ImGui::TextWrapped(
							"Effect owner unavailable: %s",
							editableStatus.empty() ? id.c_str() : editableStatus.c_str());
					}

					for (const auto* occurrence : occurrences)
					{
						ImGui::Text(
							"%u - %u ms%s%s",
							occurrence->iStartMs,
							occurrence->iStartMs + occurrence->iDurationMs,
							occurrence->bLoopEffectToDuration ? " | Loop to duration" : "",
							occurrence->bFitEffectToDuration ? " | Fit to duration" : "");

						if (ImGui::IsItemHovered())
						{
							ImGui::SetTooltip("%s", occurrence->strTrackId.c_str());
						}
					}

					ImGui::TreePop();
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

auto CEffect_Tool::Matches_MapSurface(const string& strSearch, const MAP_EFFECT_SURFACE_PRESENTATION& row)
{
	return strSearch.empty() || Contains_NoCase(row.independentEffectId, strSearch) ||
		   Contains_NoCase(row.displayName, strSearch);
}

bool CEffect_Tool::Matches_MapWorldEffect(const string& strSearch, const MAP_EFFECT_WORLD_PRESENTATION& row)
{
	if (row.pickup.has_value())
	{
		return false;
	}

	return strSearch.empty() || Contains_NoCase(row.independentEffectId, strSearch) ||
		   Contains_NoCase(row.displayName, strSearch) || Contains_NoCase(row.effectAssetId, strSearch) ||
		   Contains_NoCase(row.placementId, strSearch);
}

// 화면의 “Reload Area Source” 항목의 입력 분기에서 Refresh_ValtanAreaStaticEffects를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ValtanAreaStaticEffectSection(const string& strSearch)
{
	if (!m_bValtanAreaMapEffectLoadAttempted)
	{
		Refresh_ValtanAreaStaticEffects();
	}

	if (!m_ValtanAreaMapEffectDocument.Is_Ready())
	{
		if (!ImGui::TreeNodeEx("AREA-STATIC (unavailable)", ImGuiTreeNodeFlags_OpenOnArrow))
		{
			return;
		}

		ImGui::TextWrapped("%s", m_strValtanAreaMapEffectStatus.c_str());
		ImGui::BeginDisabled(m_bValtanAreaMapEffectDirty);

		// 판단 1. ‘Reload Area Source’에 선택 입력이 들어온 프레임에만 Refresh_ValtanAreaStaticEffects을 호출한다.
		if (ImGui::SmallButton("Reload Area Source"))
		{
			Refresh_ValtanAreaStaticEffects();
		}

		ImGui::EndDisabled();
		ImGui::TreePop();
		return;
	}

	Render_ValtanEtherPickupSection(strSearch);

	size_t visibleCount = 0u;

	for (const auto& surface : m_ValtanAreaMapEffectDocument.Get_Surfaces())
	{
		if (Matches_MapSurface(strSearch, surface))
		{
			++visibleCount;
		}
	}

	for (const auto& world : m_ValtanAreaMapEffectDocument.Get_WorldEffects())
	{
		if (Matches_MapWorldEffect(strSearch, world))
		{
			++visibleCount;
		}
	}

	if (0u == visibleCount)
	{
		return;
	}

	if (!strSearch.empty())
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	const string label = "AREA-STATIC (" + std::to_string(visibleCount) + ")";

	if (!ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
	{
		return;
	}

	ImGui::TextDisabled(
		"Area-owned static presentation rows share Independent Effect authoring without creating a fake boss/model owner.");
	ImGui::TextWrapped("Source: %s", m_ValtanAreaMapEffectPath.generic_string().c_str());
	ImGui::BeginDisabled(!m_bValtanAreaMapEffectDirty);

	if (ImGui::SmallButton("Preview Draft on Valtan"))
	{
		Try_ApplyValtanAreaStaticEffectDraft();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!m_bValtanAreaMapEffectDirty);

	if (ImGui::SmallButton("Save"))
	{
		Try_SavePublishValtanAreaStaticEffects();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(m_bValtanAreaMapEffectDirty);

	if (ImGui::SmallButton("Reload Source"))
	{
		Refresh_ValtanAreaStaticEffects();
	}

	ImGui::EndDisabled();

	if (m_bValtanAreaMapEffectDirty)
	{
		ImGui::SameLine();

		if (ImGui::SmallButton("Discard Area Draft"))
		{
			Discard_ValtanAreaStaticEffectDraft();
		}
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(ETOUI(LEVEL::VALTAN_ARENA) != CGameInstance::Get().Get_CurrentLevelID());

	if (ImGui::SmallButton("Load Saved"))
	{
		string status;

		if (!CMapEffectPlayer::Request_PublishedReload(ETOUI(LEVEL::VALTAN_ARENA), status))
		{
			m_strValtanAreaMapEffectStatus = "Saved reload preserved the live runtime: " + status;
		}
		else
		{
			m_strValtanAreaMapEffectStatus = status;
		}
	}

	ImGui::EndDisabled();

	if (!m_strValtanAreaMapEffectStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strValtanAreaMapEffectStatus.c_str());
	}

	if (m_bValtanAreaMapEffectDirty)
	{
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.24f, 1.f), "UNSAVED AREA DRAFT");
	}

	ImGui::TextDisabled(
		"Create new Effects in All Effects > Create Effect. Saved area placements remain editable below.");

	if (m_UnpublishedStaticAreaWorldDraft.has_value())
	{
		MAP_EFFECT_WORLD_PRESENTATION& Draft = *m_UnpublishedStaticAreaWorldDraft;
		ImGui::PushID("unpublished-static-area-world");
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.24f, 1.f), "UNPUBLISHED DRAFT");
		ImGui::TextWrapped(
			"%s | %s | %s",
			Draft.effectAssetId.c_str(),
			Draft.independentEffectId.c_str(),
			Draft.placementId.c_str());
		bool_t bDraftTransformChanged = false;
		bDraftTransformChanged |= ImGui::DragFloat3("Position", &Draft.position.x, 0.05f, -100000.f, 100000.f, "%.3f");
		bDraftTransformChanged |= ImGui::DragFloat3("Scale", &Draft.scale.x, 0.01f, 0.001f, 1000.f, "%.3f");
		float Quaternion[4] = {
			Draft.rotationQuaternion.x,
			Draft.rotationQuaternion.y,
			Draft.rotationQuaternion.z,
			Draft.rotationQuaternion.w};

		if (ImGui::DragFloat4("Rotation Quaternion", Quaternion, 0.005f, -1.f, 1.f, "%.4f"))
		{
			const f32_t fLength = std::sqrt(
				Quaternion[0] * Quaternion[0] + Quaternion[1] * Quaternion[1] + Quaternion[2] * Quaternion[2] +
				Quaternion[3] * Quaternion[3]);

			if (std::isfinite(fLength) && fLength > 0.000001f)
			{
				Draft.rotationQuaternion = {
					Quaternion[0] / fLength,
					Quaternion[1] / fLength,
					Quaternion[2] / fLength,
					Quaternion[3] / fLength};
				bDraftTransformChanged = true;
			}
			else
			{
				m_strValtanAreaMapEffectStatus = "Unsaved placement quaternion cannot be zero.";
			}
		}

		const char_t* pOrientation =
			MAP_EFFECT_ORIENTATION_POLICY::WORLD == Draft.orientationPolicy ? "WORLD" : "CAMERA_FACING_WORLD";

		if (ImGui::BeginCombo("Orientation Policy", pOrientation))
		{
			for (const MAP_EFFECT_ORIENTATION_POLICY Policy :
				 {MAP_EFFECT_ORIENTATION_POLICY::WORLD, MAP_EFFECT_ORIENTATION_POLICY::CAMERA_FACING_WORLD})
			{
				const char_t* pOption =
					MAP_EFFECT_ORIENTATION_POLICY::WORLD == Policy ? "WORLD" : "CAMERA_FACING_WORLD";

				if (ImGui::Selectable(pOption, Draft.orientationPolicy == Policy))
				{
					Draft.orientationPolicy = Policy;
					bDraftTransformChanged = true;
				}
			}

			ImGui::EndCombo();
		}

		if (bDraftTransformChanged)
		{
			m_StaticAreaPreviewPresentation = Draft;
			(void)Update_StaticAreaPreviewRoot();
			m_strValtanAreaMapEffectStatus = "Unsaved static placement transform changed in memory.";
		}

		ImGui::BeginDisabled(!m_bActiveDocumentDrawable);

		if (ImGui::SmallButton("Preview Draft at Placement"))
		{
			Try_PreviewValtanAreaWorldEffect(Draft, false);
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("Play Draft"))
		{
			Try_PreviewValtanAreaWorldEffect(Draft, true);
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(!m_bActiveDocumentDrawable || Has_UnappliedDetailDraft());

		if (ImGui::SmallButton("Register in Area"))
		{
			Try_RegisterStaticAreaWorldEffectDraft();
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::SmallButton("Discard Unsaved Draft"))
		{
			Discard_ActiveDocument();
			m_strValtanAreaMapEffectStatus = "Discarded only the unsaved in-memory Effect/placement draft.";
		}

		if (!m_bActiveDocumentDrawable)
		{
			ImGui::TextDisabled(
				"Registration is locked until the Current Effect has at least one drawable element: %s",
				m_strActiveDocumentDrawableError.c_str());
		}

		ImGui::PopID();
	}

	for (const MAP_EFFECT_SURFACE_PRESENTATION& view : m_ValtanAreaMapEffectDocument.Get_Surfaces())
	{
		if (!Matches_MapSurface(strSearch, view))
		{
			continue;
		}

		MAP_EFFECT_SURFACE_PRESENTATION* row = m_ValtanAreaMapEffectDocument.Edit_Surface(view.independentEffectId);

		// 판단 2. row의 멤버 independentEffectId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == row)
		{
			continue;
		}

		ImGui::PushID(row->independentEffectId.c_str());

		const string rowLabel = "Surface | " + row->displayName + " | " + row->independentEffectId;

		if (ImGui::TreeNodeEx(rowLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			ImGui::TextDisabled("DEPLOY_SURFACE_OVERLAY | visible exactly while Server destruction state is INTACT");
			ImGui::Text("Owners: %zu | Material: %u", row->owners.size(), row->materialIndex);

			for (const MAP_EFFECT_SURFACE_OWNER& owner : row->owners)
			{
				ImGui::BulletText(
					"%s / %llu",
					owner.groupId.c_str(),
					static_cast<unsigned long long>(owner.placementId));
			}

			bool_t changed = false;
			changed |= ImGui::DragFloat("Emissive Intensity", &row->emissiveIntensity, 0.01f, 0.f, 64.f, "%.3f");
			changed |= ImGui::ColorEdit4(
				"Emissive Color",
				&row->emissiveColor.x,
				ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
			changed |= ImGui::DragFloat("Mask Power", &row->maskPower, 0.01f, 0.01f, 32.f, "%.3f");

			if (changed)
			{
				m_bValtanAreaMapEffectDirty = true;
				m_strValtanAreaMapEffectStatus =
					"Surface presentation draft changed; Preview shows it and Save stores it.";
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	for (const MAP_EFFECT_WORLD_PRESENTATION& view : m_ValtanAreaMapEffectDocument.Get_WorldEffects())
	{
		if (!Matches_MapWorldEffect(strSearch, view))
		{
			continue;
		}

		MAP_EFFECT_WORLD_PRESENTATION* row = m_ValtanAreaMapEffectDocument.Edit_WorldEffect(view.independentEffectId);

		if (nullptr == row)
		{
			continue;
		}

		ImGui::PushID(row->independentEffectId.c_str());

		const string rowLabel = "World | " + row->displayName + " | " + row->independentEffectId;

		if (ImGui::TreeNodeEx(rowLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			ImGui::TextWrapped("Effect: %s", row->effectAssetId.c_str());
			ImGui::TextWrapped("Placement: %s", row->placementId.c_str());
			ImGui::TextDisabled(
				"Activation set: %s | %zu Server stage windows",
				row->activationSetId.c_str(),
				row->activationWindows.size());
			bool_t changed = false;
			changed |= ImGui::DragFloat3("Position", &row->position.x, 0.05f, -100000.f, 100000.f, "%.3f");
			changed |= ImGui::DragFloat3("Scale", &row->scale.x, 0.01f, 0.001f, 1000.f, "%.3f");
			float quaternion[4] = {
				row->rotationQuaternion.x,
				row->rotationQuaternion.y,
				row->rotationQuaternion.z,
				row->rotationQuaternion.w};

			if (ImGui::DragFloat4("Rotation Quaternion", quaternion, 0.005f, -1.f, 1.f, "%.4f"))
			{
				const f32_t length = std::sqrt(
					quaternion[0] * quaternion[0] + quaternion[1] * quaternion[1] + quaternion[2] * quaternion[2] +
					quaternion[3] * quaternion[3]);

				if (std::isfinite(length) && length > 0.000001f)
				{
					row->rotationQuaternion = {
						quaternion[0] / length,
						quaternion[1] / length,
						quaternion[2] / length,
						quaternion[3] / length};
					changed = true;
				}
				else
				{
					m_strValtanAreaMapEffectStatus = "World placement quaternion cannot be zero.";
				}
			}

			const char_t* orientationLabel =
				MAP_EFFECT_ORIENTATION_POLICY::CAMERA_FACING_WORLD == row->orientationPolicy ? "CAMERA_FACING_WORLD"
																							 : "WORLD";

			if (ImGui::BeginCombo("Orientation Policy", orientationLabel))
			{
				for (const MAP_EFFECT_ORIENTATION_POLICY policy :
					 {MAP_EFFECT_ORIENTATION_POLICY::WORLD, MAP_EFFECT_ORIENTATION_POLICY::CAMERA_FACING_WORLD})
				{
					const char_t* option =
						MAP_EFFECT_ORIENTATION_POLICY::WORLD == policy ? "WORLD" : "CAMERA_FACING_WORLD";

					if (ImGui::Selectable(option, row->orientationPolicy == policy))
					{
						row->orientationPolicy = policy;
						changed = true;
					}
				}

				ImGui::EndCombo();
			}

			if (changed)
			{
				m_bValtanAreaMapEffectDirty = true;

				if (m_ActiveDocument.has_value() &&
					m_eActiveDocumentPreviewIntent == EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT &&
					m_ActiveDocument->strEffectAssetId == row->effectAssetId)
				{
					m_StaticAreaPreviewPresentation = *row;
					(void)Update_StaticAreaPreviewRoot();
				}

				m_strValtanAreaMapEffectStatus = "World placement draft changed; Preview shows it and Save stores it.";
			}

			const std::filesystem::path authoredPath = Client::CEffectAuthoringPaths::Resolve(
				CProjectDataRoot::Resolve(
					std::filesystem::path("Effects") / "Authored" / (row->effectAssetId + ".effect.json")));
			const bool_t hasAuthored =
				!authoredPath.empty() && (CEffectCatalog::Is_DirectAuthoredDocument(row->effectAssetId) ||
										  m_DirectAuthoredEditableEntries.contains(row->effectAssetId));
			const bool_t active = m_ActiveDocument.has_value() &&
								  m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
								  m_ActiveDocument->strEffectAssetId == row->effectAssetId;

			ImGui::BeginDisabled(!hasAuthored || active);

			if (ImGui::SmallButton("Open Editor") && hasAuthored)
			{
				Try_OpenValtanStaticAreaEffect(*row, false, false);
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!hasAuthored);

			if (ImGui::SmallButton("Preview at Placement"))
			{
				Try_PreviewValtanAreaWorldEffect(*row, false);
			}

			ImGui::SameLine();

			if (ImGui::SmallButton("Play"))
			{
				Try_PreviewValtanAreaWorldEffect(*row, true);
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::Checkbox("Loop", &m_Preview.bLoop);
			ImGui::SameLine();

			if (ImGui::SmallButton("Stop"))
			{
				Hide_WorldPreview();
			}

			const VALTAN_PATTERN_VIEW* ownerPattern =
				row->activationWindows.empty() ? nullptr : Find_ValtanPattern(row->activationWindows.front().patternId);
			string serverReason;
			const bool_t canPlayServer =
				nullptr != ownerPattern && Can_PlayValtanServerPattern(*ownerPattern, serverReason);

			if (nullptr == ownerPattern)
			{
				serverReason = "No exact Server activation owner Pattern was resolved.";
			}

			ImGui::BeginDisabled(!canPlayServer);

			if (ImGui::SmallButton("Complete Play Activation Owner") && nullptr != ownerPattern)
			{
				Try_PlayValtanServerPattern(*ownerPattern);
			}

			ImGui::EndDisabled();

			// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip(
					"%s",
					canPlayServer ? "Run the complete Server-owned activation Pattern." : serverReason.c_str());
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

// “Fall progress” 조작을 받으면 m_bValtanEtherFallPreviewPlaying를 false로 갱신해 선택 상태를 다음 프레임에 유지한다.
void CEffect_Tool::Render_ValtanEtherPickupSection(const string& strSearch)
{
	vector<const MAP_EFFECT_WORLD_PRESENTATION*> pickups;

	for (const auto& row : m_ValtanAreaMapEffectDocument.Get_WorldEffects())
	{
		if (row.pickup.has_value() &&
			(strSearch.empty() || Contains_NoCase(row.displayName, strSearch) ||
			 Contains_NoCase(row.placementId, strSearch) || Contains_NoCase("ether", strSearch)))
		{
			pickups.push_back(&row);
		}
	}

	// 판단 1. pickups에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (pickups.empty())
	{
		return;
	}

	if (!strSearch.empty())
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	if (!ImGui::TreeNodeEx(
			"\xEC\x97\x90\xED\x85\x8C\xEB\xA5\xB4 \xEA\xB5\xAC\xEC\x8A\xAC###ValtanEtherPickups",
			ImGuiTreeNodeFlags_OpenOnArrow))
	{
		return;
	}

	ImGui::PushID("ValtanEtherPickups");

	if (m_strSelectedValtanEtherPlacement.empty())
	{
		m_strSelectedValtanEtherPlacement = pickups.front()->placementId;
	}

	for (const auto* row : pickups)
	{
		const string label = row->displayName + "###" + row->placementId;

		if (ImGui::Selectable(label.c_str(), m_strSelectedValtanEtherPlacement == row->placementId))
		{
			m_strSelectedValtanEtherPlacement = row->placementId;
			m_fValtanEtherPreviewFraction = 0.f;
			m_bValtanEtherFallPreviewPlaying = false;
			m_Preview.bLoop = true;
			Try_PreviewValtanAreaWorldEffect(*row, true);
		}
	}

	auto selected =
		ranges::find(pickups, m_strSelectedValtanEtherPlacement, &MAP_EFFECT_WORLD_PRESENTATION::placementId);
	MAP_EFFECT_WORLD_PRESENTATION* row =
		selected == pickups.end() ? nullptr
								  : m_ValtanAreaMapEffectDocument.Edit_WorldEffect((*selected)->independentEffectId);

	if (row && row->pickup.has_value())
	{
		MAP_EFFECT_PICKUP& pickup = *row->pickup;
		ImGui::SeparatorText(row->displayName.c_str());
		bool_t changed = false;
		changed |= ImGui::DragFloat3("Wall position", &row->position.x, 0.05f, -100000.f, 100000.f, "%.3f");
		changed |= ImGui::DragFloat3("Landing position", &pickup.landingPosition.x, 0.05f, -100000.f, 100000.f, "%.3f");
		changed |= ImGui::DragFloat3("Scale", &row->scale.x, 0.01f, 0.001f, 1000.f, "%.3f");
		int duration = static_cast<int>(pickup.fallDurationMs);

		if (ImGui::DragInt("Fall duration (ms)", &duration, 10.f, 1, 60000))
		{
			pickup.fallDurationMs = static_cast<uint32_t>((std::clamp)(duration, 1, 60000));
			changed = true;
		}

		changed |= ImGui::DragFloat("Pickup radius (m)", &pickup.pickupRadiusM, 0.01f, 0.001f, 20.f, "%.3f");

		const bool_t refreshWalls = ImGui::SmallButton("Refresh wall choices");

		if (!m_bValtanEtherWallLoadAttempted || refreshWalls)
		{
			m_bValtanEtherWallLoadAttempted = true;
			string status;

			if (!m_ValtanEtherWallDocument.Load(
					CProjectDataRoot::Resolve("Encounters/Valtan/ValtanWorldEvents.json"),
					VALTAN_AREA_ID,
					"ENCOUNTER_VALTAN",
					status))
			{
				m_strValtanAreaMapEffectStatus = status;
			}
		}

		// 판단 2. ‘Wall ID’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Wall ID", pickup.wallGroupId.c_str()))
		{
			for (const auto& group : m_ValtanEtherWallDocument.Get_Groups())
			{
				if (group.eNavPolarity == DESTRUCTION_NAV_POLARITY::BLOCK_WHILE_INTACT &&
					ImGui::Selectable(group.groupId.c_str(), group.groupId == pickup.wallGroupId))
				{
					pickup.wallGroupId = group.groupId;
					changed = true;
				}
			}

			ImGui::EndCombo();
		}

		if (changed)
		{
			m_bValtanAreaMapEffectDirty = true;

			if (m_StaticAreaPreviewPresentation.has_value() &&
				m_StaticAreaPreviewPresentation->placementId == row->placementId)
			{
				m_StaticAreaPreviewPresentation = *row;
				(void)Update_StaticAreaPreviewRoot();
			}
		}

		ImGui::SeparatorText("Placement / Fall Preview");
		ImGui::TextUnformatted(
			m_fValtanEtherPreviewFraction <= 0.f ? "Wait" : (m_fValtanEtherPreviewFraction >= 1.f ? "Landed" : "Fall"));

		if (ImGui::SliderFloat("Fall progress", &m_fValtanEtherPreviewFraction, 0.f, 1.f, "%.2f"))
		{
			m_bValtanEtherFallPreviewPlaying = false;

			if (!m_StaticAreaPreviewPresentation.has_value() ||
				m_StaticAreaPreviewPresentation->placementId != row->placementId)
			{
				m_Preview.bLoop = true;
				Try_PreviewValtanAreaWorldEffect(*row, true);
			}

			(void)Update_StaticAreaPreviewRoot();
		}

		if (ImGui::SmallButton("Preview position"))
		{
			m_fValtanEtherPreviewFraction = 0.f;
			m_bValtanEtherFallPreviewPlaying = false;
			m_Preview.bLoop = true;
			Try_PreviewValtanAreaWorldEffect(*row, true);
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("Play fall"))
		{
			m_fValtanEtherPreviewFraction = 0.f;
			m_Preview.bLoop = true;
			m_bValtanEtherFallPreviewPlaying = Try_PreviewValtanAreaWorldEffect(*row, true);
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("Reset preview"))
		{
			m_fValtanEtherPreviewFraction = 0.f;
			m_bValtanEtherFallPreviewPlaying = false;
			(void)Update_StaticAreaPreviewRoot();
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("Stop preview"))
		{
			Hide_WorldPreview();
		}
	}

	ImGui::Separator();
	ImGui::BeginDisabled(!m_bValtanAreaMapEffectDirty);

	if (ImGui::SmallButton("Save"))
	{
		Try_SavePublishValtanAreaStaticEffects();
	}

	ImGui::SameLine();

	if (ImGui::SmallButton("Discard draft"))
	{
		Discard_ValtanAreaStaticEffectDraft();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(m_bValtanAreaMapEffectDirty);

	if (ImGui::SmallButton("Reload saved"))
	{
		Refresh_ValtanAreaStaticEffects();
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped("%s", m_strValtanAreaMapEffectStatus.c_str());
	ImGui::PopID();
	ImGui::TreePop();
}

bool_t CEffect_Tool::Refresh_ValtanCinematicEffectLibrary()
{
	m_bValtanCinematicEffectLoadAttempted = true;
	return Load_ValtanCinematicEffectLibrary(m_ValtanCinematicEffectLibrary, m_strValtanCinematicEffectStatus);
}

// m_pValtanEffectResourceSnapshot가 null인 경우 또는 m_pValtanEffectResourceSnapshot가 준비되지 않은 경우 false를 반환한다. true 값을 m_bValtanEffectResourceLoadAttempted에 기록한다. m_pValtanEffectResourceSnapshot가 관리하는 상태의 조회를 Get_Revision에 맡긴다.
bool_t CEffect_Tool::Refresh_ValtanEffectResourceSnapshot()
{
	m_bValtanEffectResourceLoadAttempted = true;
	string OwnerStatus;
	const shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pTypedBefore = CEffectV2Catalog::Get().Get_Snapshot();

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if ((nullptr == pTypedBefore || !pTypedBefore->Is_Ready()) &&
		!CEffectV2Catalog::Get().Reload_BossValtan(OwnerStatus))
	{
		const auto pPrevious = CEffectResourceCatalog::Get().Get_Snapshot();

		if (nullptr != pPrevious && pPrevious->Is_Ready())
		{
			m_pValtanEffectResourceSnapshot = pPrevious;
			m_eValtanEffectResourceAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
			m_strValtanEffectResourceStatus = "STALE PRESERVED / READ ONLY: typed Effect owner reload failed; "
											  "the last validated V1/V2 namespace remains visible. " +
											  OwnerStatus;
		}
		else
		{
			m_eValtanEffectResourceAdmission = VALTAN_VIEW_ADMISSION::REJECTED;
			m_strValtanEffectResourceStatus = "Unified Effect Resources rejected before first commit: " + OwnerStatus;
		}

		return false;
	}

	string FacadeStatus;

	if (!CEffectResourceCatalog::Get().Reload_Valtan(FacadeStatus))
	{
		const auto pPrevious = CEffectResourceCatalog::Get().Get_Snapshot();

		if (nullptr != pPrevious && pPrevious->Is_Ready())
		{
			m_pValtanEffectResourceSnapshot = pPrevious;
			m_eValtanEffectResourceAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
			m_strValtanEffectResourceStatus = "STALE PRESERVED / READ ONLY: the V1/V2 owner join was rejected; "
											  "the last collision-free namespace remains visible. " +
											  FacadeStatus;
		}
		else
		{
			m_pValtanEffectResourceSnapshot.reset();
			m_eValtanEffectResourceAdmission = VALTAN_VIEW_ADMISSION::REJECTED;
			m_strValtanEffectResourceStatus = "Unified Effect Resources rejected before first commit: " + FacadeStatus;
		}

		return false;
	}

	m_pValtanEffectResourceSnapshot = CEffectResourceCatalog::Get().Get_Snapshot();

	// 판단 2. m_pValtanEffectResourceSnapshot의 멤버 Get_Revision에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pValtanEffectResourceSnapshot || !m_pValtanEffectResourceSnapshot->Is_Ready())
	{
		m_eValtanEffectResourceAdmission = VALTAN_VIEW_ADMISSION::REJECTED;
		m_strValtanEffectResourceStatus = "Unified Effect Resources committed no readable snapshot.";
		return false;
	}

	m_eValtanEffectResourceAdmission = VALTAN_VIEW_ADMISSION::ADMITTED;
	m_strValtanEffectResourceStatus = "ADMITTED: one collision-free V1 document / V2 leaf / V2 group "
									  "namespace is ready (revision " +
									  std::to_string(m_pValtanEffectResourceSnapshot->Get_Revision()) + ").";

	return true;
}

// Can_MutateValtanView(m_eValtanEffectResourceAdmission) 검사를 통과하지 못한 경우 false를 반환한다. Resource.Key 값을 m_PendingTypedEffectResourceOpen에 대응시켜 기록한다.
bool_t CEffect_Tool::Open_ValtanEffectResource(const EFFECT_RESOURCE_DESCRIPTOR& Resource)
{
	if (!Can_MutateValtanView(m_eValtanEffectResourceAdmission))
	{
		m_strValtanEffectResourceStatus = "Resource open is read-only while the owner join is stale. Refresh "
										  "after resolving the displayed rejection reason.";
		return false;
	}

	if (!Resource.Key.Is_Valid())
	{
		m_strValtanEffectResourceStatus = "Resource open rejected an invalid owner/stable-ID key.";
		return false;
	}

	// 판단 1. EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT 상태에 들어온 경우의 동작은 Resolve_DirectAuthoredEditablePath
	// 호출로 처리한다.
	if (EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT == Resource.Key.eOwnerKind)
	{
		string Status;
		const std::filesystem::path* pPath = Resolve_DirectAuthoredEditablePath(Resource.Key.strStableId, Status);

		if (nullptr == pPath)
		{
			m_strValtanEffectResourceStatus = std::move(Status);
			return false;
		}

		const bool_t bOpened = Try_LoadDocumentPath(
			*pPath,
			EFFECT_DOCUMENT_SOURCE::AUTHORED,
			Resource.Key.strStableId,
			EFFECT_DOCUMENT_PREVIEW_INTENT::STANDALONE_EFFECT);

		m_strValtanEffectResourceStatus =
			bOpened ? "Opened the V1 composition document in its owning Effect editor: " + Resource.Key.strStableId
					: "V1 owner preserved the current editor state: " + m_Preview.strStatus;
		return bOpened;
	}

	if (EFFECT_RESOURCE_OWNER_KIND::V2_LEAF == Resource.Key.eOwnerKind ||
		EFFECT_RESOURCE_OWNER_KIND::V2_GROUP == Resource.Key.eOwnerKind)
	{
		m_PendingTypedEffectResourceOpen = Resource.Key;
		m_strValtanEffectResourceStatus =
			"Queued the selected resource for its typed Effect owner: " + Resource.Key.strStableId;
		return true;
	}

	m_strValtanEffectResourceStatus = "Resource open rejected an unknown owner kind.";

	return false;
}

// m_bValtanAreaMapEffectDirty 조건이 켜진 경우 false를 반환한다. staged의 내용을 m_ValtanAreaMapEffectDocument로 이동해 보관한다. CProjectDataRoot::Resolve에 VALTAN_AREA_MAP_EFFECT_SOURCE를 인자로 전달한다.
bool_t CEffect_Tool::Refresh_ValtanAreaStaticEffects()
{
	m_bValtanAreaMapEffectLoadAttempted = true;

	// 판단 1. 저장 전 초안이 있으면 디스크를 다시 읽어 덮지 않는다. 새 지도 배치를 읽은 경우에도 현재 미리보기가 게시된 배치와 연결되는지 확인한다.
	if (m_bValtanAreaMapEffectDirty)
	{
		m_bValtanAreaMapEffectLastRefreshSucceeded = false;
		m_strValtanAreaMapEffectStatus =
			"Reload Source refused to discard the dirty Area draft. Use Discard Area Draft explicitly.";
		return false;
	}

	const std::filesystem::path path = CProjectDataRoot::Resolve(VALTAN_AREA_MAP_EFFECT_SOURCE);
	CMapEffectDocument staged;
	string rawBaseline;
	string status;

	if (path.empty() || !staged.Load_WithRawBaseline(path, VALTAN_AREA_ID, rawBaseline, status))
	{
		m_bValtanAreaMapEffectLastRefreshSucceeded = false;
		m_strValtanAreaMapEffectStatus = path.empty()
											 ? "Valtan Area Map Effect source path escaped the project Data root."
											 : "Valtan Area Map Effect refresh preserved the current draft: " + status;
		return false;
	}

	m_ValtanAreaMapEffectDocument = std::move(staged);
	m_ValtanAreaMapEffectPath = path;
	m_strValtanAreaMapEffectBaseline = std::move(rawBaseline);
	m_bValtanAreaMapEffectDirty = false;
	m_bValtanAreaMapEffectLastRefreshSucceeded = true;

	if (m_StaticAreaPreviewPresentation.has_value() && !m_UnpublishedStaticAreaWorldDraft.has_value())
	{
		const MAP_EFFECT_WORLD_PRESENTATION* pReloadedPlacement =
			m_ValtanAreaMapEffectDocument.Find_WorldEffect(m_StaticAreaPreviewPresentation->independentEffectId);

		if (nullptr != pReloadedPlacement &&
			pReloadedPlacement->effectAssetId == m_StaticAreaPreviewPresentation->effectAssetId)
		{
			m_StaticAreaPreviewPresentation = *pReloadedPlacement;
			(void)Update_StaticAreaPreviewRoot();
		}
	}

	m_strValtanAreaMapEffectStatus =
		"Loaded Area/static authoring source: " + std::to_string(m_ValtanAreaMapEffectDocument.Get_Surfaces().size()) +
		" surface + " + std::to_string(m_ValtanAreaMapEffectDocument.Get_WorldEffects().size()) +
		" world presentation rows.";

	return true;
}

// m_bValtanAreaMapEffectDirty 조건이 꺼진 경우 true를 반환한다. restored의 내용을 m_ValtanAreaMapEffectDocument로 이동해 보관한다. m_ValtanAreaMapEffectDocument가 관리하는 상태의 조회를 Find_WorldEffect에 맡긴다.
bool_t CEffect_Tool::Discard_ValtanAreaStaticEffectDraft()
{
	if (!m_bValtanAreaMapEffectDirty)
	{
		m_strValtanAreaMapEffectStatus = "No dirty Area draft exists.";
		return true;
	}

	CMapEffectDocument restored;
	string status;

	// 판단 1. 초안을 버릴 때는 보관한 원본 바이트에서 배치를 복원한다. 같은 배치가 여전히 있는 경우에만 화면 미리보기를 그 데이터로 돌린다.
	if (m_strValtanAreaMapEffectBaseline.empty() ||
		!restored.Parse(m_strValtanAreaMapEffectBaseline, VALTAN_AREA_ID, status))
	{
		m_strValtanAreaMapEffectStatus = "Discard Area Draft failed; the dirty draft was preserved: " + status;
		return false;
	}

	m_ValtanAreaMapEffectDocument = std::move(restored);
	m_bValtanAreaMapEffectDirty = false;

	if (m_StaticAreaPreviewPresentation.has_value() && !m_UnpublishedStaticAreaWorldDraft.has_value())
	{
		const MAP_EFFECT_WORLD_PRESENTATION* pRestoredPlacement =
			m_ValtanAreaMapEffectDocument.Find_WorldEffect(m_StaticAreaPreviewPresentation->independentEffectId);

		if (nullptr != pRestoredPlacement &&
			pRestoredPlacement->effectAssetId == m_StaticAreaPreviewPresentation->effectAssetId)
		{
			m_StaticAreaPreviewPresentation = *pRestoredPlacement;
			(void)Update_StaticAreaPreviewRoot();
		}
	}

	m_strValtanAreaMapEffectStatus =
		"Discarded only the in-memory Area Map Effect draft; active Effect edits and source bytes were preserved.";

	return true;
}

// m_ValtanAreaMapEffectDocument가 준비되지 않은 경우 false를 반환한다. CMapEffectPlayer::Request_DebugApply에 levelIndex, roundTrip, status를 넘겨 요청을 제출한다.
bool_t CEffect_Tool::Try_ApplyValtanAreaStaticEffectDraft()
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_ValtanAreaMapEffectDocument.Is_Ready())
	{
		m_strValtanAreaMapEffectStatus = "Load the Valtan Area Map Effect source before Apply.";
		return false;
	}

	CMapEffectDocument roundTrip;
	string status;
	const string canonical = m_ValtanAreaMapEffectDocument.Serialize();

	if (!roundTrip.Parse(canonical, VALTAN_AREA_ID, status))
	{
		m_strValtanAreaMapEffectStatus = "Map Effect draft Apply rejected before staging: " + status;
		return false;
	}

	const uint32_t levelIndex = CGameInstance::Get().Get_CurrentLevelID();

	if (!CMapEffectPlayer::Request_DebugApply(levelIndex, roundTrip, status))
	{
		m_strValtanAreaMapEffectStatus = "Map Effect live Apply preserved the current runtime: " + status;
		return false;
	}

	m_strValtanAreaMapEffectStatus = status + " Source remains dirty until Save.";

	return true;
}

// m_ValtanAreaMapEffectDocument가 준비되지 않은 경우 또는 m_ValtanAreaMapEffectPath가 비어 있는 경우 false를 반환한다. false 값을 m_bValtanAreaMapEffectDirty에 기록한다.
bool_t CEffect_Tool::Try_SavePublishValtanAreaStaticEffects()
{
	if (!m_ValtanAreaMapEffectDocument.Is_Ready() || m_ValtanAreaMapEffectPath.empty())
	{
		m_strValtanAreaMapEffectStatus = "Load the Valtan Area Map Effect source before Save.";
		return false;
	}

	const string previousBaseline = m_strValtanAreaMapEffectBaseline;
	const string savedRaw = m_ValtanAreaMapEffectDocument.Serialize();
	string status;

	if (!m_ValtanAreaMapEffectDocument.Save_AtomicIfUnchanged(m_ValtanAreaMapEffectPath, previousBaseline, status))
	{
		m_strValtanAreaMapEffectStatus = "Map Effect source save failed; source/runtime were preserved: " + status;
		return false;
	}

	const std::filesystem::path projectRoot = CProjectDataRoot::Get().parent_path();

	const std::filesystem::path publisher = projectRoot / L"Tools" / L"MapPipeline" / L"Publish-MapAuthoring.ps1";
	wstring command = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + publisher.wstring() +
					  L"\" -AreaId \"" + std::filesystem::path(VALTAN_AREA_ID).wstring() + L"\" -ProjectRoot \"" +
					  projectRoot.wstring() + L"\" -Scope Effects";
	string publishStatus;

	// 판단 1. 저장 직전 원본이 그대로일 때만 교체하고 게시 도구의 실제 결과를 확인한다. 게시가 실패했으면 방금 쓴 사본에만 조건부 복구를 적용해 다른 편집을 보호한다.
	if (!Run_OwnedToolProcess(command, projectRoot, 60000u, "Map Effect save", publishStatus))
	{
		string rollbackStatus;
		const bool_t rolledBack = CMapEffectDocument::Restore_RawBytesAtomicIfUnchanged(
			m_ValtanAreaMapEffectPath,
			VALTAN_AREA_ID,
			previousBaseline,
			savedRaw,
			rollbackStatus);

		m_bValtanAreaMapEffectDirty = true;
		m_strValtanAreaMapEffectStatus =
			publishStatus + (rolledBack ? " Source CAS rollback succeeded; the draft remains in memory."
										: " Source rollback failed: " + rollbackStatus);
		return false;
	}

	m_strValtanAreaMapEffectBaseline = savedRaw;
	m_bValtanAreaMapEffectDirty = false;

	if (ETOUI(LEVEL::VALTAN_ARENA) == CGameInstance::Get().Get_CurrentLevelID())
	{
		string reloadStatus;

		if (!CMapEffectPlayer::Request_PublishedReload(ETOUI(LEVEL::VALTAN_ARENA), reloadStatus))
		{
			m_strValtanAreaMapEffectStatus =
				publishStatus + " Saved files committed, but live reload preserved the prior runtime: " + reloadStatus;
			return false;
		}

		m_strValtanAreaMapEffectStatus = publishStatus + " " + reloadStatus;
	}
	else
	{
		m_strValtanAreaMapEffectStatus = publishStatus + " Saved data will load on the next Valtan Arena activation.";
	}

	return true;
}

// 호출 위치 · CEffect_Tool::Render_ValtanEtherPickupSection
// presentation, true, play를 Try_OpenValtanStaticAreaEffect에 넘겨 그 결과를 반환한다.
bool_t CEffect_Tool::Try_PreviewValtanAreaWorldEffect(
	const MAP_EFFECT_WORLD_PRESENTATION& presentation, const bool_t play)
{
	return Try_OpenValtanStaticAreaEffect(presentation, true, play);
}

// 호출 위치 · CEffect_Tool::Try_PreviewValtanAreaWorldEffect
// preview가 null인 경우 false를 반환한다. presentation 값을 m_StaticAreaPreviewPresentation에 기록한다. 0.f 값을 m_Preview.fTimeSeconds에 대응시켜 기록한다.
bool_t CEffect_Tool::Try_OpenValtanStaticAreaEffect(
	const MAP_EFFECT_WORLD_PRESENTATION& presentation, const bool_t previewAtPlacement, const bool_t play)
{
	const bool_t bAlreadyActive = m_ActiveDocument.has_value() &&
								  m_ActiveDocument->strEffectAssetId == presentation.effectAssetId &&
								  (EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource ||
								   EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource);
	const std::filesystem::path authoredPath = Client::CEffectAuthoringPaths::Resolve(
		CProjectDataRoot::Resolve(
			std::filesystem::path("Effects") / "Authored" / (presentation.effectAssetId + ".effect.json")));
	error_code pathError;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!bAlreadyActive &&
		(authoredPath.empty() || !std::filesystem::is_regular_file(authoredPath, pathError) || pathError))
	{
		m_strValtanAreaMapEffectStatus =
			"World presentation has no exact direct-authored Effect document: " + presentation.effectAssetId;
		return false;
	}

	m_StaticAreaPreviewPresentation = presentation;

	if (!bAlreadyActive && !Try_LoadDocumentPath(
							   authoredPath,
							   EFFECT_DOCUMENT_SOURCE::AUTHORED,
							   presentation.effectAssetId,
							   EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT))
	{
		if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == authoredPath)
		{
			m_PendingDocumentLoad->bPreviewAtPlacementAfterLoad = previewAtPlacement;
			m_PendingDocumentLoad->bPlayCompleteAfterLoad = play;
		}

		return false;
	}

	if (bAlreadyActive)
	{
		m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT;
		m_strActiveValtanPatternDraftId.clear();
		m_eActiveValtanPatternDraftPreviewPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
	}

	if (!Update_StaticAreaPreviewRoot())
	{
		return false;
	}

	if (!previewAtPlacement)
	{
		m_strValtanAreaMapEffectStatus = "Opened the exact Area placement Effect without a boss/model preview owner.";
		return true;
	}

	m_Preview.fTimeSeconds = 0.f;
	m_Preview.bPlaying = false;
	m_Preview.bPreviewVisibleRequested = true;
	Release_WorldPreview(true);

	if (!Stage_WorldPreview())
	{
		m_Preview.bPreviewVisibleRequested = false;
		m_strValtanAreaMapEffectStatus = "World presentation preview stage failed: " + m_Preview.strStatus;
		return false;
	}

	const shared_ptr<CEffectObject> preview = m_pWorldPreviewObject.lock();

	// 판단 2. preview의 멤버 Set_RootWorld에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == preview)
	{
		m_Preview.bPreviewVisibleRequested = false;
		m_strValtanAreaMapEffectStatus = "World presentation preview object was not committed.";
		return false;
	}

	preview->Set_RootWorld(m_PreviewWorldRoot);
	preview->Set_SampleTime(0.f);
	preview->Set_Playing(false);
	preview->Set_Visible(true);
	m_Preview.bPlaying = play;
	m_strValtanAreaMapEffectStatus = play ? "Playing direct-authored Effect at the Area placement."
										  : "Previewing direct-authored Effect at the Area placement at time zero.";

	return true;
}

bool_t CEffect_Tool::Update_StaticAreaPreviewRoot()
{
	// 판단 1. m_StaticAreaPreviewPresentation가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_StaticAreaPreviewPresentation.has_value())
	{
		return false;
	}

	MAP_EFFECT_WORLD_PRESENTATION presentation = *m_StaticAreaPreviewPresentation;

	if (presentation.pickup.has_value())
	{
		const float3_t landing = presentation.pickup->landingPosition;
		const f32_t fraction = (std::clamp)(m_fValtanEtherPreviewFraction, 0.f, 1.f);
		presentation.position.x += (landing.x - presentation.position.x) * fraction;
		presentation.position.y += (landing.y - presentation.position.y) * fraction;
		presentation.position.z += (landing.z - presentation.position.z) * fraction;
	}

	if (m_ActiveDocument.has_value() && m_ActiveDocument->strEffectAssetId != presentation.effectAssetId)
	{
		return false;
	}

	const vector_t quaternion = XMQuaternionNormalize(XMVectorSet(
		presentation.rotationQuaternion.x,
		presentation.rotationQuaternion.y,
		presentation.rotationQuaternion.z,
		presentation.rotationQuaternion.w));
	matrix_t orientation = XMMatrixRotationQuaternion(quaternion);

	if (MAP_EFFECT_ORIENTATION_POLICY::CAMERA_FACING_WORLD == presentation.orientationPolicy)
	{
		const float4_t* camera = CGameInstance::Get().Get_CamPosition();

		if (nullptr != camera)
		{
			const vector_t position =
				XMVectorSet(presentation.position.x, presentation.position.y, presentation.position.z, 1.f);
			vector_t forward = XMVectorSubtract(XMLoadFloat4(camera), position);

			if (XMVectorGetX(XMVector3LengthSq(forward)) > 0.000001f)
			{
				forward = XMVector3Normalize(forward);
				vector_t upReference = XMVectorSet(0.f, 1.f, 0.f, 0.f);

				if (std::abs(XMVectorGetX(XMVector3Dot(forward, upReference))) > 0.98f)
				{
					upReference = XMVectorSet(0.f, 0.f, 1.f, 0.f);
				}

				const vector_t right = XMVector3Normalize(XMVector3Cross(upReference, forward));
				const vector_t up = XMVector3Cross(forward, right);
				orientation *= matrix_t(right, up, forward, XMVectorSet(0.f, 0.f, 0.f, 1.f));
			}
		}
	}

	XMStoreFloat4x4(
		&m_PreviewWorldRoot,
		XMMatrixScaling(presentation.scale.x, presentation.scale.y, presentation.scale.z) * orientation *
			XMMatrixTranslation(presentation.position.x, presentation.position.y, presentation.position.z));
	m_Preview.vPickedWorldPosition = presentation.position;
	m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::WORLD;
	m_Preview.strPreviewAnchorSlotId.clear();
	Copy_Buffer(
		m_Preview.PreviewAnchorBuffer.data(),
		m_Preview.PreviewAnchorBuffer.size(),
		m_Preview.strPreviewAnchorSlotId);

	// 판단 2. Area의 실제 배치 owner가 준비한 root를 정지한 새 편집 행에도 전달한다.
	// 실행 중인 Area preview와 사용자가 편집한 timeline은 각 owner가 계속 관리한다.
	if (m_Sequencer.pSequencer && !m_Sequencer.pSequencer->Is_Active() &&
		!m_Sequencer.pSequencer->Has_EffectTimelineEdits())
	{
		const EFFECT_RESOURCE_KEY key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, presentation.effectAssetId};

		if (m_Sequencer.pSequencer->Has_RecoveryTimeline(key))
		{
			const auto duration = static_cast<uint32_t>(
				(std::clamp)(std::ceil((std::max)(.001f, m_Preview.fDurationSeconds) * 1000.f), 1.f, 600000.f));

			if (!m_Sequencer.pSequencer->Set_WorldEffectTimelineOccurrence(key, 0u, duration, m_PreviewWorldRoot))
			{
				m_Preview.strStatus = m_Sequencer.pSequencer->Status();
				return false;
			}
		}
	}

	return true;
}

bool_t CEffect_Tool::Try_CreateStaticAreaWorldEffectDraft()
{
	// 판단 1. 발탄 Area의 맵 이펙트 문서가 준비되었을 때 정적 월드 이펙트 초안을 만든다. 생성 뒤 Area 등록을 별도 단계로 안내한다.
	if (!m_ValtanAreaMapEffectDocument.Is_Ready())
	{
		m_strValtanAreaMapEffectStatus = "Load the Area Map Effect source before creating a static world draft.";
		return false;
	}

	if (Has_UnsavedWork() || m_UnpublishedStaticAreaWorldDraft.has_value())
	{
		m_strValtanAreaMapEffectStatus = "Save, register, or explicitly discard the current Effect/Area draft first.";
		return false;
	}

	const string EffectAssetId = m_NewStaticAreaEffectAssetId.data();
	const string IndependentEffectId = m_NewStaticAreaIndependentId.data();
	const string PlacementId = m_NewStaticAreaPlacementId.data();
	string DisplayName = m_NewStaticAreaDisplayName.data();

	if (DisplayName.empty())
	{
		DisplayName = IndependentEffectId;
	}

	if (EffectAssetId.empty() || IndependentEffectId.empty() || PlacementId.empty())
	{
		m_strValtanAreaMapEffectStatus = "Effect Asset ID, Independent Effect ID, and Placement ID are required.";
		return false;
	}

	if (CEffectCatalog::Contains(EffectAssetId))
	{
		m_strValtanAreaMapEffectStatus = "New static world Effect refuses an ID already loaded by EffectCatalog.";
		return false;
	}

	const std::filesystem::path EffectPath = Client::CEffectAuthoringPaths::Resolve(
		CProjectDataRoot::Resolve(std::filesystem::path("Effects") / "Authored" / (EffectAssetId + ".effect.json")));
	error_code FileError;

	if (EffectPath.empty() || std::filesystem::exists(EffectPath, FileError) || FileError)
	{
		m_strValtanAreaMapEffectStatus = EffectPath.empty()
											 ? "New static world Effect path escaped Data/Effects/Authored."
											 : "New static world Effect refuses an existing destination file.";
		return false;
	}

	MAP_EFFECT_WORLD_PRESENTATION Presentation;
	Presentation.independentEffectId = IndependentEffectId;
	Presentation.displayName = DisplayName;
	Presentation.placementId = PlacementId;
	Presentation.effectAssetId = EffectAssetId;
	Presentation.position = m_Preview.vPickedWorldPosition;
	Presentation.rotationQuaternion = {0.f, 0.f, 0.f, 1.f};
	Presentation.scale = {1.f, 1.f, 1.f};
	Presentation.orientationPolicy = MAP_EFFECT_ORIENTATION_POLICY::WORLD;
	Presentation.activationPolicy = MAP_EFFECT_ACTIVATION_POLICY::LEVEL_ACTIVE;
	Presentation.playbackPolicy = MAP_EFFECT_PLAYBACK_POLICY::LOCAL_LOOP;
	CMapEffectDocument CandidateMap = m_ValtanAreaMapEffectDocument;
	string Error;

	if (!CandidateMap.Add_WorldEffectForAuthoring(Presentation, Error))
	{
		m_strValtanAreaMapEffectStatus = "New static world placement identity is invalid or collides: " + Error;
		return false;
	}

	Copy_Buffer(m_NewAssetId.data(), m_NewAssetId.size(), EffectAssetId);
	Copy_Buffer(m_NewDisplayName.data(), m_NewDisplayName.size(), DisplayName);

	if (!Try_CreateDocument())
	{
		m_strValtanAreaMapEffectStatus = m_strDocumentStatus;
		return false;
	}

	m_eActiveDocumentPreviewIntent = EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT;
	m_StaticAreaPreviewPresentation = Presentation;
	m_UnpublishedStaticAreaWorldDraft = Presentation;
	(void)Update_StaticAreaPreviewRoot();
	m_strValtanAreaMapEffectStatus =
		"UNPUBLISHED DRAFT created in memory. Add drawable Effect elements and tune the placement, then Register in Area.";

	return true;
}

auto CEffect_Tool::Run_AreaEffectPublisher(
	const std::filesystem::path& ProjectRoot, const std::filesystem::path& Publisher, string& OutStatus)
{
	wstring Command = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + Publisher.wstring() +
					  L"\" -AreaId \"" + std::filesystem::path(VALTAN_AREA_ID).wstring() + L"\" -ProjectRoot \"" +
					  ProjectRoot.wstring() + L"\"";

	return Run_OwnedToolProcess(Command, ProjectRoot, 60000u, "Map Effect save", OutStatus);
}

bool CEffect_Tool::Rollback_AreaEffectWrite(const AREA_EFFECT_ROLLBACK& State, const string& Failure)
{
	auto& [CandidateMapRaw, EffectPath, PreviousCatalogRaw, CandidateCatalogRaw, CatalogPath, EffectRaw, bEffectWritten, bCatalogWritten, bMapWritten, bPublished, bRuntimeCatalogCommitted, RuntimeCandidate, ProjectRoot, Publisher] =
		State;

	vector<string> RollbackStatuses;
	bool_t bSourcesRestored = true;

	// 판단 1. 되돌리기는 런타임 반영과 지도·카탈로그·이펙트 중 실제로 기록된 단계만 역으로 처리한다. 원본 복구가 확인된 경우에만 게시 상태도 복구한다.
	if (bRuntimeCatalogCommitted)
	{
		string Status;
		const bool_t Restored = CEffectCatalog::Restore_DebugDirectAuthoredRegistration(RuntimeCandidate, Status);
		bSourcesRestored = bSourcesRestored && Restored;
		RollbackStatuses.push_back(string("runtime catalog: ") + Status);
	}

	if (bMapWritten)
	{
		string Status;
		const bool_t Restored = CMapEffectDocument::Restore_RawBytesAtomicIfUnchanged(
			m_ValtanAreaMapEffectPath,
			VALTAN_AREA_ID,
			m_strValtanAreaMapEffectBaseline,
			CandidateMapRaw,
			Status);

		bSourcesRestored = bSourcesRestored && Restored;
		RollbackStatuses.push_back(string("Area source: ") + Status);
	}

	if (bCatalogWritten)
	{
		string Status;
		const bool_t Restored =
			Write_TransactionRawBytesAtomicIfUnchanged(CatalogPath, PreviousCatalogRaw, CandidateCatalogRaw, Status);

		bSourcesRestored = bSourcesRestored && Restored;
		RollbackStatuses.push_back(string("EffectCatalog source: ") + Status);
	}

	if (bEffectWritten)
	{
		string Status;
		const bool_t Restored = Remove_TransactionFileIfExactRaw(EffectPath, EffectRaw, Status);
		bSourcesRestored = bSourcesRestored && Restored;
		RollbackStatuses.push_back(string("Effect source: ") + Status);
	}

	if (bPublished && bSourcesRestored)
	{
		string Status;
		const bool_t Republished = Run_AreaEffectPublisher(ProjectRoot, Publisher, Status);
		bSourcesRestored = bSourcesRestored && Republished;
		RollbackStatuses.push_back(string("saved runtime restore: ") + Status);
	}

	m_strValtanAreaMapEffectStatus = Failure;

	for (const string& Status : RollbackStatuses)
	{
		m_strValtanAreaMapEffectStatus += " | " + Status;
	}

	if (!bSourcesRestored)
	{
		m_strValtanAreaMapEffectStatus += " | CRITICAL: exact transaction rollback was incomplete.";
	}

	return false;
}

// Has_UnappliedDetailDraft 검사를 통과한 경우 false를 반환한다. CandidateMap의 내용을 m_ValtanAreaMapEffectDocument로 이동해 보관한다. CandidateMap.Add_WorldEffectForAuthoring에 Presentation, Error를 인자로 전달한다.
bool_t CEffect_Tool::Try_RegisterStaticAreaWorldEffectDraft()
{
	// 판단 1. m_UnpublishedStaticAreaWorldDraft가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!m_UnpublishedStaticAreaWorldDraft.has_value() || !m_ActiveDocument.has_value() ||
		EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource ||
		EFFECT_DOCUMENT_PREVIEW_INTENT::STATIC_AREA_PLACEMENT != m_eActiveDocumentPreviewIntent ||
		m_ActiveDocument->strEffectAssetId != m_UnpublishedStaticAreaWorldDraft->effectAssetId)
	{
		m_strValtanAreaMapEffectStatus = "Register requires the active unsaved static world Effect draft.";
		return false;
	}

	if (Has_UnappliedDetailDraft())
	{
		m_strValtanAreaMapEffectStatus = "Apply or Revert the open Effect Detail draft before registration.";
		return false;
	}

	if (m_bValtanAreaMapEffectDirty || !m_ValtanAreaMapEffectDocument.Is_Ready() || m_ValtanAreaMapEffectPath.empty() ||
		m_strValtanAreaMapEffectBaseline.empty())
	{
		m_strValtanAreaMapEffectStatus = "Register requires a clean, exact-baseline Area Map Effect source.";
		return false;
	}

	string Error;

	if (!CEffectDocumentCodec::Validate(*m_ActiveDocument, Error) ||
		!CEffectDocumentCodec::Validate_Drawable(*m_ActiveDocument, Error))
	{
		m_strValtanAreaMapEffectStatus = "Register requires one structurally valid drawable Effect: " + Error;
		return false;
	}

	const MAP_EFFECT_WORLD_PRESENTATION Presentation = *m_UnpublishedStaticAreaWorldDraft;
	CMapEffectDocument CandidateMap = m_ValtanAreaMapEffectDocument;

	if (!CandidateMap.Add_WorldEffectForAuthoring(Presentation, Error))
	{
		m_strValtanAreaMapEffectStatus = "Area registration collision/validation failed: " + Error;
		return false;
	}

	const string CandidateMapRaw = CandidateMap.Serialize();
	const std::filesystem::path EffectPath = Client::CEffectAuthoringPaths::Resolve(
		CProjectDataRoot::Resolve(
			std::filesystem::path("Effects") / "Authored" / (Presentation.effectAssetId + ".effect.json")));
	error_code FileError;

	if (EffectPath.empty() || CEffectCatalog::Contains(Presentation.effectAssetId) ||
		std::filesystem::exists(EffectPath, FileError) || FileError)
	{
		m_strValtanAreaMapEffectStatus =
			"Registration collision: the Effect catalog identity or authored path already exists.";
		return false;
	}

	string PreviousCatalogRaw;
	string CandidateCatalogRaw;
	std::filesystem::path CatalogPath;

	if (!Build_EffectCatalogWithDirectAuthoredRow(
			Presentation.effectAssetId,
			PreviousCatalogRaw,
			CandidateCatalogRaw,
			CatalogPath,
			Error))
	{
		m_strValtanAreaMapEffectStatus = "EffectCatalog registration candidate failed: " + Error;
		return false;
	}

	const string EffectRaw = CEffectDocumentCodec::Serialize(*m_ActiveDocument);
	bool_t bEffectWritten = false;
	bool_t bCatalogWritten = false;
	bool_t bMapWritten = false;
	bool_t bPublished = false;
	bool_t bRuntimeCatalogCommitted = false;
	shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REGISTRATION> RuntimeCandidate;

	const std::filesystem::path ProjectRoot = CProjectDataRoot::Get().parent_path();

	const std::filesystem::path Publisher = ProjectRoot / L"Tools" / L"MapPipeline" / L"Publish-MapAuthoring.ps1";

	const AREA_EFFECT_ROLLBACK RollbackState{
		CandidateMapRaw,
		EffectPath,
		PreviousCatalogRaw,
		CandidateCatalogRaw,
		CatalogPath,
		EffectRaw,
		bEffectWritten,
		bCatalogWritten,
		bMapWritten,
		bPublished,
		bRuntimeCatalogCommitted,
		RuntimeCandidate,
		ProjectRoot,
		Publisher};

	if (!Create_TransactionRawBytesDurableIfAbsent(EffectPath, EffectRaw, Error))
	{
		m_strValtanAreaMapEffectStatus = "Registration did not create the Effect source: " + Error;
		return false;
	}

	bEffectWritten = true;

	if (!Write_TransactionRawBytesAtomicIfUnchanged(CatalogPath, CandidateCatalogRaw, PreviousCatalogRaw, Error))
	{
		return Rollback_AreaEffectWrite(RollbackState, "EffectCatalog exact-byte CAS failed: " + Error);
	}

	bCatalogWritten = true;

	if (!CEffectCatalog::Stage_DebugDirectAuthoredRegistration(
			Presentation.effectAssetId,
			EffectPath,
			RuntimeCandidate,
			Error))
	{
		return Rollback_AreaEffectWrite(RollbackState, "Runtime catalog registration staging failed: " + Error);
	}

	if (!CandidateMap.Save_AtomicIfUnchanged(m_ValtanAreaMapEffectPath, m_strValtanAreaMapEffectBaseline, Error))
	{
		return Rollback_AreaEffectWrite(RollbackState, "Area source exact-byte CAS failed: " + Error);
	}

	bMapWritten = true;
	string PublishStatus;

	if (!Run_AreaEffectPublisher(ProjectRoot, Publisher, PublishStatus))
	{
		return Rollback_AreaEffectWrite(RollbackState, "Three-document save failed: " + PublishStatus);
	}

	bPublished = true;

	if (!CEffectCatalog::Commit_DebugDirectAuthoredRegistration(RuntimeCandidate, Error))
	{
		return Rollback_AreaEffectWrite(RollbackState, "Runtime catalog registration commit failed: " + Error);
	}

	bRuntimeCatalogCommitted = true;

	if (!CEffectPresentationService::Replace_ProductPreparedTarget(
			m_pDevice,
			m_pContext,
			RuntimeCandidate->Get_RuntimeRevision(),
			RuntimeCandidate->Get_EffectAssetId(),
			RuntimeCandidate->Get_DocumentShared(),
			RuntimeCandidate->Get_VisualProjection(),
			Error))
	{
		return Rollback_AreaEffectWrite(RollbackState, "Current-session Product prewarm failed: " + Error);
	}

	m_ValtanAreaMapEffectDocument = std::move(CandidateMap);
	m_strValtanAreaMapEffectBaseline = CandidateMapRaw;
	m_bValtanAreaMapEffectDirty = false;
	m_ActiveDocumentPath = EffectPath;
	m_eActiveDocumentSource = EFFECT_DOCUMENT_SOURCE::AUTHORED;
	m_strActiveDocumentBaselineCanonical = EffectRaw;
	m_bDocumentDirty = false;
	m_UnpublishedStaticAreaWorldDraft.reset();
	m_StaticAreaPreviewPresentation = Presentation;
	Refresh_RuntimeEquivalence();
	(void)Refresh_DataFiles();
	(void)Refresh_AllEffects();
	(void)Update_StaticAreaPreviewRoot();

	string ReloadStatus;

	// 판단 2. 현재 활성 레벨과 VALTAN_ARENA의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (ETOUI(LEVEL::VALTAN_ARENA) == CGameInstance::Get().Get_CurrentLevelID() &&
		!CMapEffectPlayer::Request_PublishedReload(ETOUI(LEVEL::VALTAN_ARENA), ReloadStatus))
	{
		m_strValtanAreaMapEffectStatus =
			"Registered and prewarmed the three-document static world Effect, but live Area reload preserved the prior runtime: " +
			ReloadStatus;
		return true;
	}

	m_strValtanAreaMapEffectStatus =
		"Registered, saved, and loaded static world Effect '" + Presentation.effectAssetId + "'. " + PublishStatus;

	if (!ReloadStatus.empty())
	{
		m_strValtanAreaMapEffectStatus += " " + ReloadStatus;
	}

	return true;
}

NS_END
