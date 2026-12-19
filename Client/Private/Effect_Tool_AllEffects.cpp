#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "EffectAuthoringPaths.h"
#include "Network/PacketType.h"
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

// 한 검색어로 시각 행과 보조 행이 참조하는 리소스를 함께 찾는다.
static bool Contains_ProgramResource(const auto& rows, string_view search)
{
	// 판단 1. rows의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& row : rows)
	{
		for (const auto& resource : row.Resources)
		{
			if (Contains_NoCase(resource.strAssetId, search) || Contains_NoCase(resource.strSlotId, search))
			{
				return true;
			}
		}
	}

	return false;
}

// 검색창의 단일 생성 명령. 선택 category는 정리 위치이며 runtime Pattern 연결을 만들지 않는다.
void CEffect_Tool::Render_NewEffectCommands()
{
	// 판단 1. ‘Create Effect’에 선택 입력이 들어온 프레임에만 m_AllEffectsView.iNewEffectCategory에 0 값을 저장한다.
	if (ImGui::Button("Create Effect"))
	{
		m_AllEffectsView.bNewEffectValtanOwner =
			m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS;
		m_AllEffectsView.bNewEffectKoukuOwner =
			m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::KOUKU_BOSS;
		m_AllEffectsView.iNewEffectCategory = 0;
		m_AllEffectsView.strNewEffectPatternId = m_strSelectedValtanPatternId;
		m_AllEffectsView.NewManualEffectName[0] = '\0';
		m_strEffectEditorOpenError.clear();
		m_AllEffectsView.bOpenNewEffectModal = true;
	}

	if (m_AllEffectsView.bOpenNewEffectModal)
	{
		ImGui::OpenPopup("Create Effect##NewEffectDialog");
		m_AllEffectsView.bOpenNewEffectModal = false;
	}

	if (!ImGui::BeginPopupModal("Create Effect##NewEffectDialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	// Pattern 행이 연 생성 창은 이전 Kouku 선택보다 Valtan 소속을 우선한다.
	const bool_t bKoukuOwner = m_AllEffectsView.bNewEffectKoukuOwner && !m_AllEffectsView.bNewEffectValtanOwner;
	ImGui::SetNextItemWidth(360.f);
	ImGui::InputText("Name", m_AllEffectsView.NewManualEffectName.data(), m_AllEffectsView.NewManualEffectName.size());
	ImGui::SetNextItemWidth(360.f);

	if (bKoukuOwner)
	{
		static const char* const gateLabels[] = {
			"\x31\xEA\xB4\x80\xEB\xAC\xB8",
			"\x32\xEA\xB4\x80\xEB\xAC\xB8",
			"\x33\xEA\xB4\x80\xEB\xAC\xB8",
			"\xEA\xB3\xB5\xED\x86\xB5"};

		ImGui::Combo("Category", &m_AllEffectsView.iNewEffectKoukuGate, gateLabels, IM_ARRAYSIZE(gateLabels));
	}
	else
	{
		ImGui::Combo("Category", &m_AllEffectsView.iNewEffectCategory, "Independent\0Pattern\0");
	}

	const VALTAN_PATTERN_VIEW* pPattern = nullptr;

	if (!bKoukuOwner && m_AllEffectsView.iNewEffectCategory == 1)
	{
		pPattern = Find_ValtanPattern(m_AllEffectsView.strNewEffectPatternId);

		const string CurrentName = pPattern ? pPattern->strDisplayName : "Select Pattern";
		ImGui::SetNextItemWidth(360.f);

		if (ImGui::BeginCombo("Pattern", CurrentName.c_str()))
		{
			vector<const VALTAN_PATTERN_VIEW*> Patterns;

			for (const auto* Rows : {&m_ValtanPatternTree.Gimmicks, &m_ValtanPatternTree.Rotation})
			{
				// 판단 2. Patterns에 넣을 값은 *Rows의 각 항목에서 가져온다.
				for (const auto& Pattern : *Rows)
				{
					if (Is_ValtanAllEffectsPattern(Pattern))
					{
						Patterns.push_back(&Pattern);
					}
				}
			}

			ranges::sort(Patterns, {}, &VALTAN_PATTERN_VIEW::strDisplayName);

			for (const auto* Pattern : Patterns)
			{
				ImGui::PushID(Pattern->strPatternId.c_str());

				if (ImGui::Selectable(
						Pattern->strDisplayName.c_str(),
						Pattern->strPatternId == m_AllEffectsView.strNewEffectPatternId))
				{
					m_AllEffectsView.strNewEffectPatternId = Pattern->strPatternId;
					pPattern = Pattern;
				}

				ImGui::PopID();
			}

			ImGui::EndCombo();
		}

		ImGui::TextDisabled("Creation folder only. Add a saved Effect to the Pattern separately.");
	}
	else if (!bKoukuOwner)
	{
		ImGui::TextDisabled("Create without selecting a Pattern.");
	}

	if (bKoukuOwner)
	{
		ImGui::TextDisabled("Create in the selected gate. Add Animation and Elements to the new Effect.");
	}
	else
	{
		ImGui::TextWrapped(
			"Pattern chooses the folder. Root / Bone / World chooses timeline placement.\nA new Effect starts with one empty Root row; add Animation to use the Valtan model.");
	}

	const bool_t bPatternReady =
		bKoukuOwner
			? (m_AllEffectsView.iNewEffectKoukuGate >= 0 && m_AllEffectsView.iNewEffectKoukuGate < 4)
			: (m_AllEffectsView.iNewEffectCategory == 0 || (m_AllEffectsView.bNewEffectValtanOwner && pPattern &&
															Can_MutateValtanView(m_eValtanPatternTreeAdmission)));
	const bool_t bNameReady =
		string_view(m_AllEffectsView.NewManualEffectName.data()).find_first_not_of(" \t\r\n") != string_view::npos;
	const bool_t bCanCreate = bNameReady && bPatternReady && !Has_UnsavedWork() && !Has_ClassMovieContext() &&
							  !m_ValtanPatternProductUnlinkOperation.has_value();

	if (Has_UnsavedWork())
	{
		ImGui::TextWrapped("Save or explicitly discard the current edits before creating another Effect.");
	}

	if (!bPatternReady)
	{
		ImGui::TextWrapped(
			"%s",
			bKoukuOwner ? "Select a gate before Create Effect."
						: "Select Valtan and refresh its Pattern list before choosing a Pattern folder.");
	}

	ImGui::BeginDisabled(!bCanCreate);

	if (ImGui::Button("Create"))
	{
		if (pPattern)
		{
			m_strSelectedValtanPatternId = pPattern->strPatternId;
		}

		const bool_t bCreated =
			Try_CreateManualEffect(!bKoukuOwner && m_AllEffectsView.iNewEffectCategory == 1 ? pPattern : nullptr);

		m_strEffectEditorOpenError = bCreated ? string{} : m_strDocumentStatus;

		if (bCreated)
		{
			ImGui::CloseCurrentPopup();
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Cancel"))
	{
		ImGui::CloseCurrentPopup();
	}

	if (!m_strEffectEditorOpenError.empty())
	{
		ImGui::TextWrapped("%s", m_strEffectEditorOpenError.c_str());
	}

	ImGui::EndPopup();
}

void CEffect_Tool::Render_AllEffectsWindow()
{
	ImGui::SetNextWindowPos(ImVec2(1110.f, 705.f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(620.f, 560.f), ImGuiCond_FirstUseEver);

	if (!ImGui::Begin("All Effects"))
	{
		ImGui::End();
		return;
	}

	Update_AllEffects_Catalog();
	Render_AllEffects_ShowCategory();
	Render_NewEffectCommands();

	ImGui::BeginChild("ElementFirstEffectTree", ImVec2(0.f, 0.f), true);
	Render_AllEffects_UnfoldCategory(m_AllEffectsView.search.data());
	ImGui::EndChild();

	if (!m_strElementStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strElementStatus.c_str());
	}

	ImGui::End();
}

// 전체 이펙트 카탈로그의 첫 조회 여부를 확인해 아직 시도하지 않았으면 갱신한다.
void CEffect_Tool::Update_AllEffects_Catalog()
{
	// Discover independent authored recoveries on the first visible open.
	// Only metadata is indexed here; Open/Play loads the selected document.
	if (!m_AllEffectsView.bAllEffectsRefreshAttempted)
	{
		Refresh_AllEffects();
	}

	if (!m_DataFilesWindow.bRefreshAttempted)
	{
		Refresh_DataFiles();
	}
}

// 화면의 “Refresh” 항목의 입력 분기에서 Update_AllEffects_RefreshCategory를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_AllEffects_ShowCategory()
{
	const bool_t bValtanProductUnlinkPending = m_ValtanPatternProductUnlinkOperation.has_value();
	ImGui::BeginDisabled(bValtanProductUnlinkPending);

	const char_t* pAllEffectsOwnerLabel =
		m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::WORLD        ? "World"
		: m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::KOUKU_BOSS ? "KoukuSaydon"
		: m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS
			? "Valtan"
			: Class_Label(m_AllEffectsView.playerClass);

	// 판단 1. ‘Character / Boss / World’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Character / Boss / World", pAllEffectsOwnerLabel))
	{
		for (const EFFECT_TOOL_ALL_EFFECTS_OWNER_OPTION& Owner : EFFECT_TOOL_ALL_EFFECTS_OWNER_OPTIONS)
		{
			const bool_t bValtanOwner = EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS == Owner.eKind;
			const bool_t bKoukuOwner = EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::KOUKU_BOSS == Owner.eKind;
			const bool_t bWorldOwner = EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::WORLD == Owner.eKind;

			if (bValtanOwner)
			{
				ImGui::SeparatorText("Boss Patterns");
			}

			const bool_t bSelected = m_AllEffectsView.category == Owner.eKind &&
									 (Owner.eKind != EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS ||
									  Owner.eCharacterClass == m_AllEffectsView.playerClass);

			if (ImGui::Selectable(Owner.strLabel.data(), bSelected))
			{
				m_AllEffectsView.category = Owner.eKind;

				if (bWorldOwner)
				{
					Select_AuthoringDomain("World");
				}
				else if (bKoukuOwner)
				{
					Select_AuthoringDomain("KoukuSaydon");
				}
				else if (!bValtanOwner)
				{
					m_AllEffectsView.playerClass = Owner.eCharacterClass;
					Select_AuthoringDomainForClass(Owner.eCharacterClass);
				}
			}
		}

		ImGui::EndCombo();
	}

	ImGui::InputTextWithHint(
		"##effect-search",
		(m_AllEffectsView.category != EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS)
			? "Search existing Effects, independent Effects or playable Patterns..."
			: "Search skill, Product cue, or saved Effect ID...",
		m_AllEffectsView.search.data(),
		m_AllEffectsView.search.size());
	ImGui::SameLine();

	if (ImGui::SmallButton("Refresh"))
	{
		Update_AllEffects_RefreshCategory();
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("Reload saved Effects and discover independent recovery copies under their Product source.");
	}

	ImGui::SameLine();

	if (ImGui::SmallButton("Hide Preview"))
	{
		Hide_WorldPreview();
	}

	ImGui::EndDisabled();
}

// false 값을 m_AllEffectsView.bSavedEffectOrganizationLoaded에 기록한다. Refresh_AllEffects에 true를 인자로 전달한다.
void CEffect_Tool::Update_AllEffects_RefreshCategory()
{
	m_AllEffectsView.bSavedEffectOrganizationLoaded = false;
	Refresh_AllEffects(true);
	Refresh_DataFiles();

	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Refresh_AnimationResources();
	}

	// 판단 1. EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS 상태에 들어온 경우의 동작은
	// Refresh_ValtanEffectResourceSnapshot 호출로 처리한다.
	if (m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS)
	{
		Refresh_ValtanEffectResourceSnapshot();
		Refresh_ValtanPatternTree();
		Refresh_ValtanAreaStaticEffects();
		Refresh_ValtanCinematicEffectLibrary();
	}
}

// 입력 Search를 Render_SavedAuthoredEffectSection에 전달한다.
void CEffect_Tool::Render_AllEffects_UnfoldCategory(const string& Search)
{
	if (m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::WORLD ||
		m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::KOUKU_BOSS)
	{
		// 판단 1. EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::WORLD 상태에 들어온 경우의 동작은 Render_AllEffects_World 호출로 처리한다.
		if (m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::WORLD)
		{
			Render_AllEffects_World(Search);
		}

		Render_SavedAuthoredEffectSection(
			Search,
			m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::WORLD);
	}
	else if (m_AllEffectsView.category == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS)
	{
		// Engine::CProfilerScope OwnerProfile(
		// CGameInstance::Get().Get_Profiler(), "EffectTool.AllEffects.Valtan");
		Render_ValtanPatternTreeSection(Search);
	}
	else
	{
		Render_AllEffects_Character(Search);
	}
}

// 화면의 “Open Editor” 항목의 입력 분기에서 Open_ClassMovie를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_AllEffects_World(const string& Search)
{
	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Render_WorldAnimationResources(Search);
	}

	ImGui::SeparatorText("Character Selection Movies");

	if (m_ClassMovieResources.empty())
	{
		ImGui::TextDisabled("Enter Character Select from Lobby to open the movie timelines.");
	}

	for (const auto& movie : m_ClassMovieResources)
	{
		if (!Search.empty() && !Contains_NoCase(movie.label, Search) && !Contains_NoCase(movie.classId, Search) &&
			!Contains_NoCase("Character Selection Movie", Search))
		{
			continue;
		}

		ImGui::PushID(movie.classId.c_str());
		ImGui::TextUnformatted(movie.label.c_str());
		ImGui::SameLine();
		ImGui::BeginDisabled(movie.classId.empty());

		// 판단 1. ‘Open Editor’에 선택 입력이 들어온 프레임에만 Open_ClassMovie을 호출한다.
		if (ImGui::SmallButton("Open Editor"))
		{
			(void)Open_ClassMovie(movie.classId);
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("Play All") && Open_ClassMovie(movie.classId))
		{
			(void)Play_ClassMovie();
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("Timeline / Camera"))
		{
			m_PendingClassMovieEditor = movie.classId;
		}

		ImGui::EndDisabled();
		ImGui::PopID();
	}

	if (!m_strClassMovieStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strClassMovieStatus.c_str());
	}

	ImGui::Spacing();

	if (!Search.empty())
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	if (ImGui::TreeNodeEx("Valtan###ValtanWorldPickups", ImGuiTreeNodeFlags_OpenOnArrow))
	{
		if (!m_bValtanAreaMapEffectLoadAttempted)
		{
			Refresh_ValtanAreaStaticEffects();
		}

		if (m_ValtanAreaMapEffectDocument.Is_Ready())
		{
			Render_ValtanEtherPickupSection(Search);
		}
		else
		{
			ImGui::TextWrapped("%s", m_strValtanAreaMapEffectStatus.c_str());

			if (ImGui::SmallButton("Reload saved##ValtanWorldPickups"))
			{
				Refresh_ValtanAreaStaticEffects();
			}
		}

		ImGui::TreePop();
	}
}

bool CEffect_Tool::Has_SingleCuePerStage(
	const vector<EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE>& ProductCues, const PLAYER_SKILL_DEFINITION& Skill)
{
	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t iStage = 0u; iStage < Skill.iComboStageCount; ++iStage)
	{
		if (1u != ranges::count(ProductCues, iStage, &EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE::iStageIndex))
		{
			return false;
		}
	}

	return true;
}

void CEffect_Tool::Render_AllEffects_Character(const string& Search)
{
	// Engine::CProfilerScope OwnerProfile(
	// CGameInstance::Get().Get_Profiler(), "EffectTool.AllEffects.Character");
	// Open Editor의 모델 준비가 스킬 Catalog를 다시 로드하므로, 이 프레임의
	// 행과 라벨은 독립 복사본을 소유해 중첩 호출 뒤에도 참조를 유지한다.
	const vector<PLAYER_SKILL_DEFINITION> Skills = CPlayerSkillCatalog::Get_Skills();
	vector<const UNIFIED_EFFECT_CANDIDATE_BINDING*> UnjoinedEditorSources;

	// 판단 1. UnjoinedEditorSources에 넣을 값은 m_UnifiedCandidateBindings의 각 항목에서 가져온다.
	for (const UNIFIED_EFFECT_CANDIDATE_BINDING& Binding : m_UnifiedCandidateBindings)
	{
		if (Binding.eCharacterClass != m_AllEffectsView.playerClass ||
			(!Search.empty() && !Contains_NoCase(Binding.strEffectAssetId, Search)))
		{
			continue;
		}

		bool bHasSkillRow = false;

		for (const auto& Skill : Skills)
		{
			if (Skill.eCharacterClass == Binding.eCharacterClass && Skill.iSkillId == Binding.iSkillId)
			{
				bHasSkillRow = true;
				break;
			}
		}

		if (!bHasSkillRow)
		{
			UnjoinedEditorSources.push_back(&Binding);
		}
	}

	if (!UnjoinedEditorSources.empty())
	{
		const string UnjoinedLabel =
			"INDEPENDENT / EDITOR-ONLY EFFECTS (" + std::to_string(UnjoinedEditorSources.size()) + ")";

		if (ImGui::TreeNodeEx(UnjoinedLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			ImGui::TextDisabled(
				"PlayerSkills Product ownership is unavailable; exact authored JSON files remain editable and Play stays isolated.");

			for (const UNIFIED_EFFECT_CANDIDATE_BINDING* pBinding : UnjoinedEditorSources)
			{
				// 판단 2. pBinding의 멤버 strEffectAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (nullptr == pBinding)
				{
					continue;
				}

				ImGui::PushID(pBinding->strEffectAssetId.c_str());
				ImGui::TextWrapped(
					"%s | skill %u | %s",
					pBinding->strEffectAssetId.c_str(),
					static_cast<uint32_t>(pBinding->iSkillId),
					pBinding->Path.generic_string().c_str());

				const bool_t bActive = m_ActiveDocument.has_value() &&
									   m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
									   m_ActiveDocument->strEffectAssetId == pBinding->strEffectAssetId;
				string strEditableStatus;
				const std::filesystem::path* pEditablePath =
					Observe_DirectAuthoredEditablePath(pBinding->strEffectAssetId, strEditableStatus);

				ImGui::BeginDisabled(bActive || nullptr == pEditablePath);

				if (ImGui::SmallButton("Open Editor") && nullptr != pEditablePath)
				{
					string strExactStatus;
					const std::filesystem::path* pExactPath =
						Resolve_DirectAuthoredEditablePath(pBinding->strEffectAssetId, strExactStatus);

					if (nullptr == pExactPath)
					{
						m_strElementStatus = std::move(strExactStatus);
					}
					else
					{
						Try_LoadDocumentPath(*pExactPath, EFFECT_DOCUMENT_SOURCE::AUTHORED, pBinding->strEffectAssetId);
					}
				}

				ImGui::EndDisabled();

				// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip(
						"%s",
						bActive ? "This exact authored document is already the Current Effect."
								: strEditableStatus.c_str());
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}
	}

	static const vector<EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE> EmptyProductCues;
	ImGui::SeparatorText("CARD MAZE SKILLS");

	for (const bool jumpSlam : {false, true})
	{
		const char* asset = jumpSlam ? "effect.kouku.cardmaze.q" : "effect.kouku.cardmaze.lmb";

		// ImGui 입력은 UTF-8이다. PCH의 시스템 실행 문자셋과 무관하게 표시 바이트를 고정한다.
		const char* label =
			jumpSlam
				? reinterpret_cast<const char*>(u8"Skill | Q | \uCE74\uB4DC\uBBF8\uB85C \uB0B4\uB824\uCE58\uAE30")
				: reinterpret_cast<const char*>(u8"Skill | LMB | \uCE74\uB4DC\uBBF8\uB85C \uD718\uB450\uB974\uAE30");

		if (!Search.empty() && !Contains_NoCase(label, Search) && !Contains_NoCase(asset, Search))
		{
			continue;
		}

		ImGui::PushID(asset);

		if (ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_OpenOnArrow))
		{
			// 판단 4. ‘Play animation’에 선택 입력이 들어온 프레임에만 Try_PreviewMazeSkill을 호출한다.
			if (ImGui::SmallButton("Play animation"))
			{
				(void)Try_PreviewMazeSkill(jumpSlam);
			}

			ImGui::SameLine();

			if (ImGui::SmallButton("Open Effect"))
			{
				const auto path = Client::CEffectAuthoringPaths::Resolve(
					CProjectDataRoot::Resolve(
						std::filesystem::path("Effects/Authored") / (string(asset) + ".effect.json")));

				Try_LoadDocumentPath(path, EFFECT_DOCUMENT_SOURCE::AUTHORED, asset);
			}

			ImGui::TextDisabled("Shared by all six classes. Add the effect here; the animation is class-native.");
			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::SeparatorText("SAVED / PLAYABLE SKILL EFFECTS");

	for (const PLAYER_SKILL_DEFINITION& Skill : Skills)
	{
		if (Skill.eCharacterClass != m_AllEffectsView.playerClass)
		{
			continue;
		}

		auto ProductEntry = m_AllEffectsView.Skills.begin();

		for (; ProductEntry != m_AllEffectsView.Skills.end(); ++ProductEntry)
		{
			const auto& Entry = *ProductEntry;

			if (Entry.Skill.eCharacterClass == Skill.eCharacterClass && Entry.Skill.iSkillId == Skill.iSkillId)
			{
				break;
			}
		}

		const EFFECT_SKILL_TREE_ENTRY* pProductEntry =
			ProductEntry == m_AllEffectsView.Skills.end() ? nullptr : &*ProductEntry;
		const vector<EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE>& ProductCues =
			nullptr == pProductEntry ? EmptyProductCues : pProductEntry->ProductCues;
		vector<const UNIFIED_EFFECT_CANDIDATE_BINDING*> SavedBindings;

		for (const UNIFIED_EFFECT_CANDIDATE_BINDING& Binding : m_UnifiedCandidateBindings)
		{
			if (Binding.eCharacterClass == Skill.eCharacterClass && Binding.iSkillId == Skill.iSkillId)
			{
				SavedBindings.push_back(&Binding);
			}
		}

		const bool_t bArtistFSkill = Skill.eCharacterClass == LostArk::Shared::CHARACTER_CLASS_ID::ARTIST &&
									 Skill.iSkillId == ARTIST_F_CORE_SKILL_ID;
		const shared_ptr<const EFFECT_VISUAL_PROGRAM> pArtistFToolProgram =
			bArtistFSkill ? CEffectCatalog::Find_VisualProgram(ARTIST_F_VISUAL_PROGRAM_ASSET_ID) : nullptr;
		const bool_t bArtistFToolAdapter =
			nullptr != pArtistFToolProgram &&
			pArtistFToolProgram->eProjectionKind == EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1;

		if (ProductCues.empty() && SavedBindings.empty() && !bArtistFToolAdapter)
		{
			continue;
		}

		bool bSavedMatchesSearch = false;

		for (const auto& pBinding : SavedBindings)
		{
			if (nullptr != pBinding && Contains_NoCase(pBinding->strEffectAssetId, Search))
			{
				bSavedMatchesSearch = true;
				break;
			}
		}

		bool_t bCueMatchesSearch = false;

		for (const auto& ProductCue : ProductCues)
		{
			const auto& Cue = ProductCue.Cue;

			if (Contains_NoCase(Cue.strClipName, Search) || Contains_NoCase(Cue.strEffectAssetId, Search))
			{
				bCueMatchesSearch = true;
				break;
			}

			const auto Program = CEffectCatalog::Find_VisualProgram(Cue.strEffectAssetId);

			if (Program && (Contains_ProgramResource(Program->VisualRows, Search) ||
							Contains_ProgramResource(Program->SupplementalElements, Search)))
			{
				bCueMatchesSearch = true;
				break;
			}
		}

		if (!bCueMatchesSearch && bArtistFToolAdapter)
		{
			bCueMatchesSearch = Contains_NoCase(ARTIST_F_VISUAL_PROGRAM_ASSET_ID, Search) ||
								Contains_ProgramResource(pArtistFToolProgram->VisualRows, Search);
		}

		if (!Contains_NoCase(Skill.strInputSlot, Search) && !Contains_NoCase(Skill.strDisplayName, Search) &&
			!Contains_NoCase(Skill.strEffectId, Search) && !bCueMatchesSearch && !bSavedMatchesSearch)
		{
			continue;
		}

		ImGui::PushID(static_cast<int>(Skill.iSkillId));

		const string SkillLabel = "Skill | Input " + Skill.strInputSlot + " | " + Skill.strDisplayName +
								  Tool_SkillIdentitySuffix(Skill) + " | Saved " + std::to_string(SavedBindings.size());

		if (ImGui::TreeNodeEx(SkillLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{

			const bool_t bHoldPhaseFamily =
				Skill.eSkillKind == LostArk::Shared::PLAYER_SKILL_KIND::HOLD && 1u < Skill.iComboStageCount &&
				ProductCues.size() == Skill.iComboStageCount && Has_SingleCuePerStage(ProductCues, Skill);

			if (bHoldPhaseFamily)
			{
				ImGui::TextDisabled(
					"One HOLD family: Start / Charge / Release. Product documents remain phase-local because the Server owns release timing.");
			}

			if (Skill.eSkillKind == LostArk::Shared::PLAYER_SKILL_KIND::COMBO)
			{
				ImGui::BeginDisabled(nullptr == pProductEntry || ProductCues.empty());

				if (ImGui::Button("Play Buffered Combo Test"))
				{
					Try_PlayBufferedComboTest(*pProductEntry);
				}

				ImGui::EndDisabled();
				ImGui::SameLine();
				ImGui::TextDisabled(
					"Authoring only: non-final stages cut at Server comboAdvanceMs; the final stage uses actionDurationMs.");
			}

			if (!SavedBindings.empty())
			{
				ImGui::SeparatorText(bHoldPhaseFamily ? "Saved HOLD Phase Documents" : "Saved Unified Effects");

				for (const UNIFIED_EFFECT_CANDIDATE_BINDING* pBinding : SavedBindings)
				{
					if (nullptr == pBinding)
					{
						continue;
					}

					auto ExactProduct = ProductCues.begin();

					for (; ExactProduct != ProductCues.end(); ++ExactProduct)
					{
						const auto& Cue = *ExactProduct;

						if (Cue.Cue.strEffectAssetId == pBinding->strEffectAssetId)
						{
							break;
						}
					}

					const bool_t bExactProduct = ExactProduct != ProductCues.end();
					auto LegacyProduct = bExactProduct ? ProductCues.end() : ProductCues.begin();

					for (; LegacyProduct != ProductCues.end(); ++LegacyProduct)
					{
						const auto& Cue = *LegacyProduct;

						if (Unified_CandidateAssetId(Cue.Cue.strEffectAssetId) == pBinding->strEffectAssetId)
						{
							break;
						}
					}

					const bool_t bLegacyProduct = LegacyProduct != ProductCues.end();
					const auto MatchedProduct = bExactProduct ? ExactProduct : LegacyProduct;
					const bool_t bActive = m_ActiveDocument.has_value() &&
										   m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
										   m_ActiveDocument->strEffectAssetId == pBinding->strEffectAssetId;

					ImGui::PushID(pBinding->strEffectAssetId.c_str());

					const string SavedTreeLabel = bHoldPhaseFamily && MatchedProduct != ProductCues.end()
													  ? Build_AllEffects_PhaseLabel(Skill, *MatchedProduct, false) +
															"##" + pBinding->strEffectAssetId
													  : pBinding->strEffectAssetId;
					const bool_t bSavedOpen = ImGui::TreeNodeEx(
						SavedTreeLabel.c_str(),
						ImGuiTreeNodeFlags_OpenOnArrow | (bActive ? ImGuiTreeNodeFlags_Selected : 0));

					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("%s", pBinding->Path.generic_string().c_str());
					}

					if (bSavedOpen)
					{
						if (bHoldPhaseFamily)
						{
							ImGui::TextWrapped("Stable Product ID: %s", pBinding->strEffectAssetId.c_str());
						}

						if (bExactProduct)
						{
							ImGui::TextColored(
								ImVec4(0.36f, 0.72f, 1.f, 1.f),
								"Active Product cue uses this saved unified Effect.");
						}
						else if (bLegacyProduct)
						{
							ImGui::TextDisabled(
								"Saved authored source for a matching Legacy reference; this lane is not direct-source Product runtime.");
						}
						else
						{
							ImGui::TextDisabled("Saved authored source; no active Product cue mapping is inferred.");
						}

						ImGui::TextWrapped("Path: %s", pBinding->Path.generic_string().c_str());
						ImGui::BeginDisabled(bActive);

						if (ImGui::SmallButton("Open Editor"))
						{
							string strEditableStatus;
							const std::filesystem::path* pEditablePath =
								Resolve_DirectAuthoredEditablePath(pBinding->strEffectAssetId, strEditableStatus);

							if (nullptr == pEditablePath)
							{
								m_strElementStatus = strEditableStatus;
							}
							else if (!Try_LoadDocumentPath(
										 *pEditablePath,
										 EFFECT_DOCUMENT_SOURCE::AUTHORED,
										 pBinding->strEffectAssetId))
							{
								m_strElementStatus = m_strDocumentStatus;
							}
						}

						ImGui::EndDisabled();

						if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
						{
							ImGui::SetTooltip(
								"%s",
								bActive
									? "This saved document is open. Select an Element below to edit its Details."
									: "Open this saved document for editing, independently of Product cue mapping.");
						}

						ImGui::SameLine();

						if (ImGui::SmallButton("Play Saved Effect"))
						{
							Try_PlaySavedUnifiedEffect(*pBinding);
						}

						const auto Cache = m_UnifiedCandidateCaches.find(pBinding->strEffectAssetId);
						const bool_t bOpened = m_ActiveDocument &&
											   m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
											   m_ActiveDocument->strEffectAssetId == pBinding->strEffectAssetId;

						// 판단 5. Cache가 m_UnifiedCandidateCaches의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
						if (Cache != m_UnifiedCandidateCaches.end())
						{
							// Decode on Open/Play only. Editing a saved source does not
							// depend on the optional Product cue enrichment succeeding.
							if (bOpened && (!bActive || !Cache->second.bObserved))
							{
								Refresh_UnifiedEffectCache(Cache->second, pBinding->Path, pBinding->strEffectAssetId);
							}

							if (Cache->second.bObserved && !Cache->second.strStatus.empty())
							{
								ImGui::TextWrapped("Saved document: %s", Cache->second.strStatus.c_str());
							}

							if (Cache->second.bValid)
							{
								Render_UnifiedEffectTree(Cache->second, "Editable Elements");
							}
						}

						ImGui::TreePop();
					}

					ImGui::PopID();
				}
			}

			if (bArtistFSkill && bArtistFToolAdapter)
			{
				Render_ArtistFCoreAuthoring();
			}

			if (ProductCues.empty() && !bArtistFToolAdapter && SavedBindings.empty())
			{
				ImGui::TextDisabled("No saved authored or playable Product Effect is mapped to this skill.");
			}

			if (!bArtistFSkill && nullptr != pProductEntry)
			{
				if (bHoldPhaseFamily)
				{
					ImGui::SeparatorText("HOLD Product Family");

					const string FamilyLabel = "Start / Charge / Release (" + std::to_string(ProductCues.size()) +
											   " phase cues)##hold-product-family";

					if (ImGui::TreeNodeEx(
							FamilyLabel.c_str(),
							ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow))
					{
						for (size_t iCue = 0u; iCue < ProductCues.size(); ++iCue)
						{
							Render_AllEffects_ProductCue(Skill, *pProductEntry, SavedBindings, iCue);
						}

						ImGui::TreePop();
					}
				}
				else
				{
					for (size_t iCue = 0u; iCue < ProductCues.size(); ++iCue)
					{
						Render_AllEffects_ProductCue(Skill, *pProductEntry, SavedBindings, iCue);
					}
				}
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}
}

// 호출 위치 · CEffect_Tool::Render_AllEffects_Character
// Resolve_EffectToolSkillPhaseRole에 Skill.eSkillKind, Cue.iStageIndex, Skill.iComboStageCount를 인자로 전달한다.
string CEffect_Tool::Build_AllEffects_PhaseLabel(
	const PLAYER_SKILL_DEFINITION& Skill, const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Cue, const bool_t bIncludeClip)
{
	const EFFECT_TOOL_SKILL_PHASE_ROLE eRole =
		Resolve_EffectToolSkillPhaseRole(Skill.eSkillKind, Cue.iStageIndex, Skill.iComboStageCount);
	string Label(EffectToolSkillPhaseRoleLabel(eRole));

	if (EFFECT_TOOL_SKILL_PHASE_ROLE::BASIC_ATTACK == eRole || EFFECT_TOOL_SKILL_PHASE_ROLE::STAGE == eRole)
	{
		Label += " " + std::to_string(Cue.iStageIndex + 1u);
	}

	if (bIncludeClip && !Cue.Cue.strClipName.empty())
	{
		Label += " | " + Cue.Cue.strClipName;
	}

	return Label;
}

// 호출 위치 · CEffect_Tool::Render_AllEffects_Character
// 화면의 “Open Editor” 항목의 입력 분기에서 Resolve_DirectAuthoredEditablePath를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_AllEffects_ProductCue(
	const PLAYER_SKILL_DEFINITION& Skill,
	const EFFECT_SKILL_TREE_ENTRY& Entry,
	const vector<const UNIFIED_EFFECT_CANDIDATE_BINDING*>& SavedBindings,
	const size_t iCue)
{
	const auto& ProductCues = Entry.ProductCues;
	const EFFECT_SKILL_TREE_ENTRY::PRODUCT_CUE& Cue = ProductCues[iCue];
	bool bMultipleStageClips = false;

	for (const auto& Other : ProductCues)
	{
		if (Other.iStageIndex == Cue.iStageIndex && Other.iStageClipIndex != Cue.iStageClipIndex)
		{
			bMultipleStageClips = true;
			break;
		}
	}

	string StageLabel = Build_AllEffects_PhaseLabel(Skill, Cue, true);

	if (bMultipleStageClips)
	{
		StageLabel += " / Clip " + std::to_string(Cue.iStageClipIndex + 1u);
	}

	StageLabel += "##" + std::to_string(iCue);
	ImGui::PushID(static_cast<int>(iCue));

	if (ImGui::TreeNodeEx(StageLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
	{
		/* A Product cue is the primary authoring entry point.  Keep
		   its exact direct-authored document and family tree beside
		   Play Full Effect so Q/W/E/R/T and BA phases never require
		   discovering a second, detached Saved list. */
		const string strUnifiedCandidateId = Unified_CandidateAssetId(Cue.Cue.strEffectAssetId);
		auto AuthoredBinding = SavedBindings.begin();

		for (; AuthoredBinding != SavedBindings.end(); ++AuthoredBinding)
		{
			const auto& pBinding = *AuthoredBinding;

			if (nullptr != pBinding && (pBinding->strEffectAssetId == Cue.Cue.strEffectAssetId ||
										pBinding->strEffectAssetId == strUnifiedCandidateId))
			{
				break;
			}
		}

		string strEditorAssetId =
			AuthoredBinding == SavedBindings.end() ? Cue.Cue.strEffectAssetId : (*AuthoredBinding)->strEffectAssetId;
		string strEditableStatus;
		const std::filesystem::path* pEditablePath =
			Observe_DirectAuthoredEditablePath(strEditorAssetId, strEditableStatus);

		if (nullptr == pEditablePath && strUnifiedCandidateId != strEditorAssetId)
		{
			strEditorAssetId = strUnifiedCandidateId;
			pEditablePath = Observe_DirectAuthoredEditablePath(strEditorAssetId, strEditableStatus);
		}

		const bool_t bEditorDocumentActive = m_ActiveDocument.has_value() &&
											 m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED &&
											 m_ActiveDocument->strEffectAssetId == strEditorAssetId;

		/* Product cue ownership, decoded cache, drawable state and
		   Track A are Play/diagnostic contracts. The exact authored
		   source path alone owns this editor entry point. */
		ImGui::BeginDisabled(bEditorDocumentActive || nullptr == pEditablePath);

		if (ImGui::SmallButton("Open Editor") && nullptr != pEditablePath)
		{
			string strExactStatus;
			const std::filesystem::path* pExactPath =
				Resolve_DirectAuthoredEditablePath(strEditorAssetId, strExactStatus);

			if (nullptr == pExactPath)
			{
				m_strElementStatus = std::move(strExactStatus);
			}
			else
			{
				Try_LoadDocumentPath(*pExactPath, EFFECT_DOCUMENT_SOURCE::AUTHORED, strEditorAssetId);
			}
		}

		ImGui::EndDisabled();

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"%s",
				bEditorDocumentActive ? "This exact authored document is already the Current Effect."
									  : strEditableStatus.c_str());
		}

		if (AuthoredBinding != SavedBindings.end())
		{
			const UNIFIED_EFFECT_CANDIDATE_BINDING& Binding = **AuthoredBinding;
			auto Cache = m_UnifiedCandidateCaches.find(Binding.strEffectAssetId);

			if (Cache != m_UnifiedCandidateCaches.end() && Cache->second.bObserved && Cache->second.bValid)
			{
				Render_UnifiedEffectTree(Cache->second, "Editable Unified Effect | " + Binding.strEffectAssetId);
			}
			else
			{
				ImGui::TextDisabled(
					"Product preview tree unavailable: %s",
					Cache == m_UnifiedCandidateCaches.end()
						? "the authored cache lost this Product ID."
						: (!Cache->second.bObserved ? "Open Editor or Play Saved Effect to load Details on demand."
													: Cache->second.strStatus.c_str()));
			}
		}
		else if (nullptr == pEditablePath)
		{
			ImGui::TextDisabled("No exact direct-authored document is indexed for this Product cue.");
		}

		// 판단 2. ‘Play Full Effect’에 선택 입력이 들어온 프레임에만 Try_SelectProductCue을 호출한다.
		if (ImGui::Button("Play Full Effect"))
		{
			Try_SelectProductCue(Entry, iCue);
		}

		Render_VisualProgramAuthoring(Entry, iCue);
		Render_RecoveryEffectForProduct(Cue.Cue.strEffectAssetId);

		if (nullptr == CEffectCatalog::Find_VisualProgram(Cue.Cue.strEffectAssetId))
		{
			ImGui::TextDisabled("No Track A Family Elements are available for this Effect.");
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

auto CEffect_Tool::Matches_EffectOwner(bool_t bWorld, const string_view id)
{
	return bWorld ? Is_WorldEffectAssetId(id) : Is_KoukuEffectAssetId(id);
}

auto CEffect_Tool::Get_SavedEffectLabel(
	map<string, EFFECT_TOOL_KOUKU_EFFECT_VIEW>& worldLabels, const bool_t& bWorld, const string& id)
	-> const EFFECT_TOOL_KOUKU_EFFECT_VIEW&
{
	if (!bWorld)
	{
		return m_AllEffectsView.SavedKoukuEffectTree.views.at(
			m_AllEffectsView.SavedKoukuEffectTree.assetIndices.at(id));
	}

	auto [entry, inserted] = worldLabels.try_emplace(id);

	// 판단 1. 이미 저장한 표시 이름이 있으면 다시 계산하지 않는다. 새 월드 항목에만 정리 정보 또는 기본 이름을 사용해 화면에서 같은 ID가 계속 같은 항목을 가리킨다.
	if (!inserted)
	{
		return entry->second;
	}

	const auto organization = m_AllEffectsView.SavedEffectOrganization.find(id);
	entry->second.assetId = id;
	entry->second.text = entry->second.originalName =
		organization != m_AllEffectsView.SavedEffectOrganization.end() && !organization->second.first.empty()
			? organization->second.first
			: id;

	return entry->second;
}

bool CEffect_Tool::Matches_SavedEffectSearch(const string& strSearch, const string& id)
{
	if (strSearch.empty() || Contains_NoCase(id, strSearch))
	{
		return true;
	}

	const auto found = m_AllEffectsView.SavedEffectOrganization.find(id);

	// 판단 1. m_AllEffectsView.SavedEffectOrganization의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_AllEffectsView.SavedEffectOrganization.end())
	{
		return false;
	}

	if (Contains_NoCase(found->second.first, strSearch))
	{
		return true;
	}

	// 판단 2. found->second.second의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& name : found->second.second)
	{
		if (Contains_NoCase(name, strSearch))
		{
			return true;
		}
	}

	return false;
}

auto CEffect_Tool::Get_WorldEffectOrder(const string& id)
{
	constexpr array<string_view, 6u> first = {
		"effect.world.mouse_click",
		"effect.world.move_destination",
		"effect.world.item.destruction_bomb",
		"effect.world.item.whirlwind_grenade",
		"effect.world.item.holy_charm",
		"effect.world.item.time_stop"};
	const auto found = std::find(first.begin(), first.end(), id);

	return static_cast<size_t>(found - first.begin());
}

bool CEffect_Tool::Compare_WorldEffectIds(const string& left, const string& right)
{
	const auto leftOrder = Get_WorldEffectOrder(left), rightOrder = Get_WorldEffectOrder(right);

	return leftOrder != rightOrder ? leftOrder < rightOrder : left < right;
}

const std::filesystem::path* CEffect_Tool::Resolve_SavedEffectSource(
	map<string, SAVED_KOUKU_EFFECT_SOURCE>::iterator source,
	const string& strEffectAssetId,
	const bool_t& bWorld,
	const bool exact,
	string& status)
{
	// Registered sources retain their existing identity/provenance checks.
	// Only uncataloged Kouku sources use the canonical authoring directory.
	if (bWorld || CEffectCatalog::Is_DirectAuthoredDocument(strEffectAssetId) ||
		m_DirectAuthoredEditableEntries.contains(strEffectAssetId))
	{
		return exact ? Resolve_DirectAuthoredEditablePath(strEffectAssetId, status)
					 : Observe_DirectAuthoredEditablePath(strEffectAssetId, status);
	}

	// 판단 1. m_AllEffectsView.SavedKoukuEffectSources의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 nullptr를 반환한다.
	if (source == m_AllEffectsView.SavedKoukuEffectSources.end())
	{
		status = "Saved Effect source is missing from Data/Effects/Authored. Restore it and Refresh.";
		return nullptr;
	}

	if (!source->second.strStatus.empty() || source->second.Path.empty())
	{
		status =
			source->second.strStatus.empty() ? "Saved Effect source path is unavailable." : source->second.strStatus;
		return nullptr;
	}

	if (exact)
	{
		std::filesystem::path resolved;

		if (!Resolve_SavedKoukuEffectSource(strEffectAssetId, resolved, status))
		{
			return nullptr;
		}

		source->second.Path = std::move(resolved);
	}

	status = "Saved authoring source; exact document identity is checked on Open or Play.";

	return &source->second.Path;
}

void CEffect_Tool::Render_SavedEffectRow(
	map<string, EFFECT_TOOL_KOUKU_EFFECT_VIEW>& worldLabels, const bool_t& bWorld, const string& strEffectAssetId)
{
	ImGui::PushID(strEffectAssetId.c_str());

	const auto source = m_AllEffectsView.SavedKoukuEffectSources.find(strEffectAssetId);
	const auto& label = Get_SavedEffectLabel(worldLabels, bWorld, strEffectAssetId);
	const bool_t bActive = m_ActiveDocument && m_ActiveDocument->strEffectAssetId == strEffectAssetId &&
						   (m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED ||
							m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT);
	const bool_t bUnsaved = bActive && m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT;
	const string rowLabel = label.text + (bUnsaved ? " (Unsaved)" : "") + "###SavedEffect";
	const bool_t open = ImGui::TreeNodeEx(
		rowLabel.c_str(),
		ImGuiTreeNodeFlags_OpenOnArrow | (bActive ? ImGuiTreeNodeFlags_Selected : 0));

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s\n%s\n%s", label.originalName.c_str(), strEffectAssetId.c_str(), label.fullPath.c_str());
	}

	if (!open)
	{
		ImGui::PopID();
		return;
	}

	string strEditableStatus;

	const std::filesystem::path* pEditablePath =
		bUnsaved ? nullptr : Resolve_SavedEffectSource(source, strEffectAssetId, bWorld, false, strEditableStatus);

	if (bUnsaved)
	{
		ImGui::TextDisabled("Current Effect (Unsaved)");
	}
	else if (nullptr == pEditablePath)
	{
		ImGui::TextWrapped("%s", strEditableStatus.c_str());
	}

	if (!bWorld && source != m_AllEffectsView.SavedKoukuEffectSources.end() && !source->second.strLoadStatus.empty())
	{
		ImGui::TextWrapped("%s", source->second.strLoadStatus.c_str());
	}

	ImGui::BeginDisabled(bActive || nullptr == pEditablePath);

	if (ImGui::SmallButton("Open Editor") && nullptr != pEditablePath)
	{
		string strExactStatus;
		const std::filesystem::path* pExactPath =
			Resolve_SavedEffectSource(source, strEffectAssetId, bWorld, true, strExactStatus);

		if (nullptr == pExactPath)
		{
			m_strElementStatus = std::move(strExactStatus);
		}
		else
		{
			const bool loaded = Try_LoadDocumentPath(
				*pExactPath,
				EFFECT_DOCUMENT_SOURCE::AUTHORED,
				strEffectAssetId,
				EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT);

			if (!bWorld && source != m_AllEffectsView.SavedKoukuEffectSources.end())
			{
				source->second.strLoadStatus = loaded ? string{} : m_strDocumentStatus;
			}
		}
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("%s", bActive ? "This Effect is already open in Current Effect." : strEditableStatus.c_str());
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!bActive && nullptr == pEditablePath);

	if (ImGui::SmallButton("Play All"))
	{
		bool_t bLoaded = bActive;

		if (!bLoaded)
		{
			string strExactStatus;
			const std::filesystem::path* pExactPath =
				Resolve_SavedEffectSource(source, strEffectAssetId, bWorld, true, strExactStatus);

			if (nullptr == pExactPath)
			{
				m_strElementStatus = std::move(strExactStatus);
			}
			else
			{
				const std::filesystem::path ExactPath = *pExactPath;
				bLoaded = Try_LoadDocumentPath(
					ExactPath,
					EFFECT_DOCUMENT_SOURCE::AUTHORED,
					strEffectAssetId,
					EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT);

				if (!bWorld && source != m_AllEffectsView.SavedKoukuEffectSources.end())
				{
					source->second.strLoadStatus = bLoaded ? string{} : m_strDocumentStatus;
				}

				if (!bLoaded)
				{
					if (m_PendingDocumentLoad.has_value() && m_PendingDocumentLoad->Path == ExactPath &&
						m_PendingDocumentLoad->strSelectionId == strEffectAssetId &&
						m_PendingDocumentLoad->ePreviewIntent == EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT)
					{
						m_PendingDocumentLoad->strElementSelectionId.clear();
						m_PendingDocumentLoad->strModelCueSelectionId.clear();
						m_PendingDocumentLoad->bPlayCompleteAfterLoad = true;
					}

					m_strElementStatus = m_strDocumentStatus;
				}
			}
		}

		if (bLoaded)
		{
			(void)Try_PlayActiveUnifiedEffect();
			m_strElementStatus = m_Preview.strStatus;
		}
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"%s",
			!bActive && nullptr == pEditablePath ? strEditableStatus.c_str()
			: bWorld ? "Replay every Element from zero at the selected Player / World anchor."
					 : "Replay every Element from zero with its linked boss and saved attachment transforms.");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_Sequencer.pSequencer || (!bActive && nullptr == pEditablePath));

	// 판단 2. ‘Append Group’에 선택 입력이 들어온 프레임에만 m_Sequencer.pSequencer->Append을 호출한다.
	if (ImGui::SmallButton("Append Group"))
	{
		(void)m_Sequencer.pSequencer->Append({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strEffectAssetId}, 0u);
		m_strElementStatus = m_Sequencer.pSequencer->Status();
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Append an independent group at the benchmark cursor; tune its anchor, position and timing in Selected Group.");
	}

	ImGui::TreePop();
	ImGui::PopID();
}

// 호출 위치 · CEffect_Tool::Render_AllEffects_UnfoldCategory
void CEffect_Tool::Render_SavedAuthoredEffectSection(const string& strSearch, const bool_t bWorld)
{
	const char_t* pOwnerLabel = bWorld ? "World" : "KoukuSaydon";

	if (!m_AllEffectsView.bSavedEffectOrganizationLoaded)
	{
		vector<CEffectAuthoringResourceTree::RESOURCE> rows;
		string status;

		if (CEffectAuthoringResourceTree::Read_V1Organization(rows, status))
		{
			map<string, pair<string, vector<string>>> staged;

			for (auto& row : rows)
			{
				staged.emplace(
					row.strAssetId,
					std::make_pair(std::move(row.strDisplayName), std::move(row.CategoryPath)));
			}

			m_AllEffectsView.SavedEffectOrganization = std::move(staged);
		}
		else
		{
			m_strElementStatus = "Effect categories kept their previous state: " + status;
		}

		rows.clear();

		if (CEffectAuthoringResourceTree::Read_V1Inventory(rows, status))
		{
			map<string, SAVED_KOUKU_EFFECT_SOURCE> staged;

			for (auto& row : rows)
			{
				if (!Is_KoukuEffectAssetId(row.strAssetId))
				{
					continue;
				}

				SAVED_KOUKU_EFFECT_SOURCE source;
				source.strDisplayName = std::move(row.strDisplayName);
				source.strStatus = std::move(row.strStatus);

				if (source.strStatus.empty())
				{
					source.Path = CEffectCatalog::Get_DirectAuthoredPath(row.strAssetId);
				}

				staged.emplace(row.strAssetId, std::move(source));
			}

			m_AllEffectsView.SavedKoukuEffectSources = std::move(staged);
			m_AllEffectsView.strSavedKoukuInventoryStatus.clear();
		}
		else
		{
			m_AllEffectsView.strSavedKoukuInventoryStatus = "Previous saved Effect list preserved: " + status;
		}

		set<string> ids;

		for (const auto& id : CEffectCatalog::Get_EffectAssetIds())
		{
			if (Is_KoukuEffectAssetId(id) && CEffectCatalog::Is_DirectAuthoredDocument(id))
			{
				ids.insert(id);
			}
		}

		for (const auto& [id, source] : m_AllEffectsView.SavedKoukuEffectSources)
		{
			ids.insert(id);
		}

		// Preserve references even when their source is currently missing.
		for (const auto& [id, organization] : m_AllEffectsView.SavedEffectOrganization)
		{
			if (Is_KoukuEffectAssetId(id))
			{
				ids.insert(id);
			}
		}

		vector<EFFECT_TOOL_KOUKU_EFFECT_VIEW> views;
		views.reserve(ids.size());

		// 판단 1. views에 넣을 값은 ids의 각 항목에서 가져온다.
		for (const auto& id : ids)
		{
			const auto organization = m_AllEffectsView.SavedEffectOrganization.find(id);
			const auto source = m_AllEffectsView.SavedKoukuEffectSources.find(id);
			const string name =
				organization != m_AllEffectsView.SavedEffectOrganization.end() && !organization->second.first.empty()
					? organization->second.first
				: source != m_AllEffectsView.SavedKoukuEffectSources.end() && !source->second.strDisplayName.empty()
					? source->second.strDisplayName
					: id;

			views.push_back(Describe_KoukuSavedEffect(
				id,
				name,
				organization == m_AllEffectsView.SavedEffectOrganization.end() ? vector<string>{}
																			   : organization->second.second));
		}

		m_AllEffectsView.SavedKoukuEffectTree = Build_KoukuSavedEffectTree(std::move(views));
		m_AllEffectsView.strSavedKoukuDraftAssetId.clear();
		m_AllEffectsView.bSavedEffectOrganizationLoaded = true;
	}

	// 판단 2. 새 문서는 Save 전까지 inventory에 없다. 생성 때 확정한 parent로 현재 draft 하나만
	// 같은 관문 목록에 합치며 ID/이름/관문이 달라질 때만 재정렬해 매 프레임 복사를 피한다.
	if (!bWorld)
	{
		optional<EFFECT_TOOL_KOUKU_EFFECT_VIEW> draftView;

		if (m_ActiveDocument && m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT &&
			Is_KoukuEffectAssetId(m_ActiveDocument->strEffectAssetId))
		{
			const string key = std::to_string(static_cast<int>(EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)) + ":" +
							   m_ActiveDocument->strEffectAssetId;
			const auto parent = m_Sequencer.AuthoringParents.find(key);
			int32_t gate = 0;

			if (parent != m_Sequencer.AuthoringParents.end() &&
				CEffectAuthoringResourceTree::Try_ParseKoukuCreationParent(parent->second, gate))
			{
				const string gateName = gate == 4 ? "Common" : "Gate " + std::to_string(gate);
				draftView = Describe_KoukuSavedEffect(
					m_ActiveDocument->strEffectAssetId,
					m_ActiveDocument->strDisplayName,
					{"KoukuSaydon", gateName});
			}
		}

		const string draftId = draftView ? draftView->assetId : string{};
		bool changed = draftId != m_AllEffectsView.strSavedKoukuDraftAssetId;

		if (draftView && !changed)
		{
			const auto index = m_AllEffectsView.SavedKoukuEffectTree.assetIndices.find(draftId);
			changed =
				index == m_AllEffectsView.SavedKoukuEffectTree.assetIndices.end() ||
				m_AllEffectsView.SavedKoukuEffectTree.views[index->second].originalName != draftView->originalName ||
				m_AllEffectsView.SavedKoukuEffectTree.views[index->second].gateOrder != draftView->gateOrder;
		}

		if (changed)
		{
			auto views = std::move(m_AllEffectsView.SavedKoukuEffectTree.views);

			if (!m_AllEffectsView.strSavedKoukuDraftAssetId.empty())
			{
				const auto removed = ranges::remove(
					views,
					m_AllEffectsView.strSavedKoukuDraftAssetId,
					&EFFECT_TOOL_KOUKU_EFFECT_VIEW::assetId);

				views.erase(removed.begin(), removed.end());
			}

			if (draftView && ranges::find(views, draftId, &EFFECT_TOOL_KOUKU_EFFECT_VIEW::assetId) == views.end())
			{
				views.push_back(std::move(*draftView));
			}

			m_AllEffectsView.SavedKoukuEffectTree = Build_KoukuSavedEffectTree(std::move(views));
			m_AllEffectsView.strSavedKoukuDraftAssetId = draftId;
		}
	}

	map<string, EFFECT_TOOL_KOUKU_EFFECT_VIEW> worldLabels;

	vector<string> EffectIds;

	if (bWorld)
	{
		for (const auto& id : CEffectCatalog::Get_EffectAssetIds())
		{
			if (Matches_EffectOwner(bWorld, id) && CEffectCatalog::Is_DirectAuthoredDocument(id) &&
				Matches_SavedEffectSearch(strSearch, id))
			{
				EffectIds.push_back(id);
			}
		}

		ranges::sort(EffectIds, Compare_WorldEffectIds);
		EffectIds.erase(std::unique(EffectIds.begin(), EffectIds.end()), EffectIds.end());
	}

	size_t visibleCount = bWorld ? EffectIds.size() : 0u;

	if (!bWorld)
	{
		for (const size_t index : m_AllEffectsView.SavedKoukuEffectTree.order)
		{
			if (Matches_KoukuSavedEffect(m_AllEffectsView.SavedKoukuEffectTree.views[index], strSearch))
			{
				++visibleCount;
			}
		}
	}

	if (bWorld)
	{
		ImGui::SetNextItemOpen(true, strSearch.empty() ? ImGuiCond_FirstUseEver : ImGuiCond_Always);

		const string label = "World Saved Effects (" + std::to_string(EffectIds.size()) + ")";

		if (!ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow))
		{
			return;
		}
	}
	else
	{
		ImGui::TextDisabled("KoukuSaydon Effects (%zu)", visibleCount);
	}

	ImGui::TextWrapped(
		"%s",
		bWorld
			? "Play All uses the selected Player / World anchor. Mouse Click plays once; Move Destination repeats. Open Editor exposes every Element."
			: "Play All uses the linked boss, animation and saved Effect anchors. Open Editor exposes every Element's position, size and motion.");

	if (!m_Preview.strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_Preview.strStatus.c_str());
	}

	if (!bWorld && !m_AllEffectsView.strSavedKoukuInventoryStatus.empty())
	{
		ImGui::TextWrapped("%s", m_AllEffectsView.strSavedKoukuInventoryStatus.c_str());
	}

	if (m_Sequencer.pSequencer && m_ActiveDocument && Matches_EffectOwner(bWorld, m_ActiveDocument->strEffectAssetId))
	{
		ImGui::Text(
			"Preview: %s | %.2f s",
			m_Sequencer.pSequencer->Is_Active()
				? (m_Sequencer.pSequencer->Is_Paused() ? "Paused / finished" : "Playing")
				: "Stopped",
			m_Sequencer.pSequencer->ClockMs() * .001);
		ImGui::TextWrapped("%s", m_Sequencer.pSequencer->Status().c_str());
	}

	if (visibleCount == 0u)
	{
		ImGui::TextDisabled("No saved %s Effect matches the search.", pOwnerLabel);
	}

	if (bWorld)
	{
		for (const auto& id : EffectIds)
		{
			Render_SavedEffectRow(worldLabels, bWorld, id);
		}
	}
	else
	{
		const string revealId = m_AllEffectsView.bRevealCreatedEffect && m_ActiveDocument &&
										Is_KoukuEffectAssetId(m_ActiveDocument->strEffectAssetId)
									? m_ActiveDocument->strEffectAssetId
									: string{};
		const auto& tree = m_AllEffectsView.SavedKoukuEffectTree;

		for (int gate = 1; gate <= 4; ++gate)
		{
			vector<size_t> visibleRows;
			bool revealGate = false;

			for (const size_t index : tree.order)
			{
				const auto& row = tree.views[index];

				if (row.gateOrder == gate && Matches_KoukuSavedEffect(row, strSearch))
				{
					visibleRows.push_back(index);
					revealGate |= !revealId.empty() && row.assetId == revealId;
				}
			}

			if (!Begin_KoukuSavedEffectGate(gate, visibleRows.size(), !strSearch.empty() || revealGate))
			{
				continue;
			}

			for (const size_t index : visibleRows)
			{
				Render_SavedEffectRow(worldLabels, bWorld, tree.views[index].assetId);
			}

			End_KoukuSavedEffectGate();
		}

		const auto reveal = m_AllEffectsView.SavedKoukuEffectTree.assetIndices.find(revealId);

		if (reveal != m_AllEffectsView.SavedKoukuEffectTree.assetIndices.end() &&
			Matches_KoukuSavedEffect(m_AllEffectsView.SavedKoukuEffectTree.views[reveal->second], strSearch))
		{
			m_AllEffectsView.bRevealCreatedEffect = false;
		}
	}

	if (bWorld)
	{
		ImGui::TreePop();
	}
}

// strEffectAssetId를 키로 m_DirectAuthoredEditableEntries에서 존재 여부를 확인한다.
bool_t CEffect_Tool::Resolve_SavedKoukuEffectSource(
	const string& strEffectAssetId, std::filesystem::path& outPath, string& outStatus)
{
	const EFFECT_RESOURCE_KEY key{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, strEffectAssetId};

	if (!Is_KoukuEffectAssetId(strEffectAssetId) || !key.Is_Valid())
	{
		outStatus = "Select a Kouku Effect with a valid stable ID.";
		return false;
	}

	if (CEffectCatalog::Is_DirectAuthoredDocument(strEffectAssetId) ||
		m_DirectAuthoredEditableEntries.contains(strEffectAssetId))
	{
		const auto* registered = Resolve_DirectAuthoredEditablePath(strEffectAssetId, outStatus);

		if (!registered)
		{
			return false;
		}

		outPath = *registered;
		return true;
	}

	const auto path = Client::CEffectAuthoringPaths::Resolve(
		CProjectDataRoot::Resolve(std::filesystem::path("Effects/Authored") / (strEffectAssetId + ".effect.json")));
	error_code error;
	const auto directory = std::filesystem::weakly_canonical(CProjectDataRoot::Resolve("Effects/Authored"), error);

	if (error)
	{
		outStatus = "Cannot resolve the saved Effect directory: " + error.message();
		return false;
	}

	const auto resolved = std::filesystem::weakly_canonical(path, error);

	// 판단 1. 등록 파일을 실제 경로로 확인한 뒤 허용된 쿠크 디렉터리의 일반 파일인지 검사한다. 다른 경로에 있는 같은 이름을 편집 대상으로 열지 않는다.
	if (path.empty() || error || resolved.parent_path() != directory || resolved.filename() != path.filename())
	{
		outStatus = "Saved Effect source escaped its exact authored path.";
		return false;
	}

	if (!std::filesystem::is_regular_file(resolved, error) || error)
	{
		outStatus = "Saved Effect source is missing or unreadable. Restore it and Refresh.";
		return false;
	}

	outPath = resolved;
	outStatus = "Saved authoring source; exact document identity is checked on Open or Play.";

	return true;
}

NS_END

NS_BEGIN(EffectToolDetail)

// 호출 위치 · EffectToolDetail::Tool_SkillIdentitySuffix
// 열거값을 PLAYER_STANCE_ID::NONE → "NONE", PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR → "LANCE_MASTER_LONG_SPEAR" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char_t* Tool_PlayerStanceLabel(const LostArk::Shared::PLAYER_STANCE_ID eStance)
{
	// 판단 1. eStance의 각 값에 대응하는 문자열을 여기서 선택한다. PLAYER_STANCE_ID::NONE에는 "NONE"이 대응한다.
	switch (eStance)
	{
	case PLAYER_STANCE_ID::NONE:
		return "NONE";
	case PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR:
		return "LANCE_MASTER_LONG_SPEAR";
	case PLAYER_STANCE_ID::LANCE_MASTER_SHORT_SPEAR:
		return "LANCE_MASTER_SHORT_SPEAR";
	case PLAYER_STANCE_ID::WARLORD_NORMAL:
		return "WARLORD_NORMAL";
	case PLAYER_STANCE_ID::WARLORD_DEFENSE:
		return "WARLORD_DEFENSE";
	case PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN:
		return "GUARDIANKNIGHT_HUMAN";
	case PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON:
		return "GUARDIANKNIGHT_DRAGON";
	case PLAYER_STANCE_ID::END:
	default:
		return "INVALID";
	}
}

// 스킬 번호와 요구 스탠스 이름을 레이블에 덧붙여 같은 이름을 가진 스킬 선택지를 구분한다.
string Tool_SkillIdentitySuffix(const Client::PLAYER_SKILL_DEFINITION& Skill)
{
	return " | #" + std::to_string(Skill.iSkillId) + " | Stance " + Tool_PlayerStanceLabel(Skill.eRequiredStance);
}

// 직접 호출 · CEffect_Tool::Render_AllEffects_ShowCategory
// 열거값을 CHARACTER_CLASS_ID::LANCE_MASTER → "Lance Master", CHARACTER_CLASS_ID::GUNSLINGER → "Gunslinger" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char* Class_Label(const CHARACTER_CLASS_ID eClass)
{
	// 판단 1. eClass의 각 값에 대응하는 문자열을 여기서 선택한다. CHARACTER_CLASS_ID::LANCE_MASTER에는 "Lance Master"이 대응한다.
	switch (eClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "Lance Master";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "Gunslinger";
	case CHARACTER_CLASS_ID::SLAYER:
		return "Slayer";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "Dimension Master";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "Guardian Knight";
	case CHARACTER_CLASS_ID::END:
	default:
		return "Invalid";
	}
}

// 직접 호출 · CEffect_Tool::Initialize_CatalogMetadataView(Effect_Tool_CatalogPreview.cpp)
// 열거값을 CHARACTER_CLASS_ID::LANCE_MASTER → "LanceMaster", CHARACTER_CLASS_ID::GUNSLINGER → "Gunslinger" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char* Resource_DomainId(const CHARACTER_CLASS_ID eClass)
{
	switch (eClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "LanceMaster";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "Gunslinger";
	case CHARACTER_CLASS_ID::SLAYER:
		return "Slayer";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "DimensionMaster";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "GuardianKnight";
	case CHARACTER_CLASS_ID::END:
	default:
		return nullptr;
	}
}

// strEffectAssetId에 “.restore”, “effect.valtan.” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
bool Is_SequencerRecoveryEffectAssetId(const string_view strEffectAssetId)
{
	// A restore suffix does not make a boss document a player skill. Its
	// selected Valtan clip, source anchors and time remain with World Preview.
	return strEffectAssetId.ends_with(".restore") && !strEffectAssetId.starts_with("effect.valtan.");
}

// strEffectAssetId에 “effect.kouku.”, “effect.koukusaydon.” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
bool Is_KoukuEffectAssetId(const string_view strEffectAssetId)
{
	return strEffectAssetId.starts_with("effect.kouku.") || strEffectAssetId.starts_with("effect.koukusaydon.");
}

// strEffectAssetId에 “effect.world.”, “effect.maharaka.” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
bool Is_WorldEffectAssetId(const string_view strEffectAssetId)
{
	return strEffectAssetId.starts_with("effect.world.") || strEffectAssetId.starts_with("effect.maharaka.");
}

bool Is_SceneAnchoredEffectAssetId(const string_view strEffectAssetId)
{
	// 수동 제작물의 애니메이션은 현재 Sequencer가 소유한다. Product 쿠크 원본/Pattern 바인딩을 요구하지 않는다.
	const bool bManualKouku = strEffectAssetId.starts_with("effect.koukusaydon.gate1.manual.") ||
							  strEffectAssetId.starts_with("effect.koukusaydon.gate2.manual.") ||
							  strEffectAssetId.starts_with("effect.koukusaydon.gate3.manual.") ||
							  strEffectAssetId.starts_with("effect.koukusaydon.common.manual.");

	return (!bManualKouku && Is_KoukuEffectAssetId(strEffectAssetId)) || Is_WorldEffectAssetId(strEffectAssetId);
}

// 호출자가 이 항목을 구분하거나 표시할 때 사용하는 고정 문자열 "Uncategorized"를 반환한다.
string EffectAsset_DomainId(const string& strEffectAssetId)
{
	constexpr pair<string_view, string_view> Domains[] = {
		{"effect.lancemaster.", "LanceMaster"},
		{"effect.gunslinger.", "Gunslinger"},
		{"effect.slayer.", "Slayer"},
		{"effect.artist.", "Artist"},
		{"effect.dimensionmaster.", "DimensionMaster"},
		{"effect.warlord.", "Warlord"},
		{"effect.guardianknight.", "GuardianKnight"},
		{"effect.valtan.", "Valtan"},
		{"effect.kouku.", "KoukuSaydon"},
		{"effect.koukusaydon.", "KoukuSaydon"},
		{"effect.world.", "World"},
		{"effect.maharaka.", "World"}};

	for (const auto& [Prefix, DomainId] : Domains)
	{
		if (strEffectAssetId.starts_with(Prefix))
		{
			return string(DomainId);
		}
	}

	return "Uncategorized";
}

// Iterator 값이 Relative.end()와 같은 경우 빈 값을 반환한다. Relative에 begin를 전달한다.
string First_PathComponent(const std::filesystem::path& Relative)
{
	const auto Iterator = Relative.begin();

	// 판단 1. Relative의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 {}를 반환한다.
	if (Iterator == Relative.end())
	{
		return {};
	}

	return Iterator->generic_string();
}

static bool Is_AllowedNameCharacter(const char Character)
{
	const unsigned char Value = static_cast<unsigned char>(Character);

	return 0 != std::isalnum(Value) || Character == '_' || Character == '-' || Character == '.';
}

bool Try_DeriveEffectAssetIdFromFilename(
	const std::filesystem::path& Path, const Client::EFFECT_DOCUMENT_SOURCE eSource, string& OutAssetId)
{
	constexpr string_view EffectSuffix = ".effect.json";
	constexpr string_view ImportedSuffix = ".imported";
	const string Name = Path.filename().string();

	if (!Name.ends_with(EffectSuffix))
	{
		return false;
	}

	string AssetId = Name.substr(0u, Name.size() - EffectSuffix.size());

	// 판단 1. 저작/가져오기 파일의 접미사 규칙을 구분한 뒤 남은 문자열을 안정 ID로 확인한다. 파일명 일부를 잘못 잘라 다른 자산 ID로 등록하지 않는다.
	if (Client::EFFECT_DOCUMENT_SOURCE::IMPORTED == eSource && AssetId.ends_with(ImportedSuffix))
	{
		AssetId.resize(AssetId.size() - ImportedSuffix.size());
	}

	if (AssetId.empty() || AssetId.size() > 128u ||
		!std::all_of(AssetId.begin(), AssetId.end(), Is_AllowedNameCharacter))
	{
		return false;
	}

	OutAssetId = eSource == Client::EFFECT_DOCUMENT_SOURCE::AUTHORED
					 ? Client::CEffectCatalog::Get_AssetIdForAuthoredStem(std::move(AssetId))
					 : std::move(AssetId);

	return true;
}

NS_END
