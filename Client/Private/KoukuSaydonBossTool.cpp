// 쿠크 게시 패턴과 Pattern Flow를 표시·편집하고 자원 준비를 거쳐 서버 재생·중지 요청을 조율한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonBossTool.h"
#include "DataJson.h"
#include "KoukuSaydonPatternTestService.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonActionWorkbench.h"
#include "Loading_BossKoukuSaydon.h"
#include "Level_KoukuSaydonArena.h"
#include "NetworkManager.h"
#include "ProjectDataRoot.h"
#include "KoukuBossProductParser.h"

NS_BEGIN(Client)
// 실패하면 출력은 바꾸지 않아 상세 Pattern Flow에서 원래 draft를 계속 고칠 수 있다.
bool CKoukuSaydonBossTool::Read_BattleSections(
	const Client::KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, vector<KOUKU_BATTLE_SECTION>& output, string& error)
{
	// 판단 1. 저장된 범위의 순서·참조를 확인한 뒤 그룹 밖 행도 일회 구간으로 보존한다.
	vector<KOUKU_BATTLE_SECTION> sections;
	size_t cursor = 0u;
	const auto add = [&](size_t first, size_t end, optional<Client::KOUKU_SAYDON_COMPOSITION_FLOW_GROUP> group)
	{
		if (first == end)
		{
			return;
		}

		KOUKU_BATTLE_SECTION section;
		section.Group = std::move(group);
		section.Entries.assign(flow.Entries.begin() + first, flow.Entries.begin() + end);
		sections.push_back(std::move(section));
	};

	for (const auto& group : flow.EntryGroups)
	{
		const auto first = std::find_if(
			flow.Entries.begin(),
			flow.Entries.end(),
			[&](const auto& row)
			{
				return row.strEntryId == group.strStartEntryId;
			});
		const auto last = std::find_if(
			flow.Entries.begin(),
			flow.Entries.end(),
			[&](const auto& row)
			{
				return row.strEntryId == group.strEndEntryId;
			});
		const auto begin = static_cast<size_t>(first - flow.Entries.begin());

		if (first == flow.Entries.end() || last == flow.Entries.end() || first > last || begin < cursor)
		{
			error = "Fix overlapping or missing group endpoints in Pattern Flow first.";
			return false;
		}

		add(cursor, begin, nullopt);
		cursor = static_cast<size_t>(last - flow.Entries.begin()) + 1u;
		add(begin, cursor, group);
	}

	add(cursor, flow.Entries.size(), nullopt);
	output = std::move(sections);

	return true;
}

// 목록 편집의 후보를 만든 뒤 상한·ID·legacy loop 혼용을 검증한다.
// 구간의 처음/끝을 현재 stable entry ID로 재계산하므로 Up/Down/Remove가 dangling 범위를 만들지 않는다.
bool CKoukuSaydonBossTool::Write_BattleSections(
	Client::KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, const vector<KOUKU_BATTLE_SECTION>& sections, string& error)
{
	auto candidate = flow;
	candidate.Entries.clear();
	candidate.EntryGroups.clear();
	unordered_set<string> entryIds, groupIds;
	bool hasHealthRepeat = false;

	// 판단 1. candidate.Entries에 넣을 값은 sections의 각 항목에서 가져온다.
	for (const auto& section : sections)
	{
		// 판단 1-1. section.Entries에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (section.Entries.empty())
		{
			continue;
		}

		// 판단 1-2. candidate.Entries에 넣을 값은 section.Entries의 각 항목에서 가져온다.
		for (const auto& entry : section.Entries)
		{
			// 판단 1-2-1. entryIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (entry.strEntryId.empty() || !entryIds.insert(entry.strEntryId).second)
			{
				error = "Battle Patterns contains an empty or duplicate entry ID.";
				return false;
			}

			candidate.Entries.push_back(entry);
		}

		if (section.Group)
		{
			auto group = *section.Group;

			// 판단 1-3. groupIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (group.strGroupId.empty() || !groupIds.insert(group.strGroupId).second ||
				(group.RepeatUntilHealthBars && *group.RepeatUntilHealthBars > 1000u))
			{
				error = "Battle Patterns has an invalid group ID or HP threshold.";
				return false;
			}

			group.strStartEntryId = section.Entries.front().strEntryId;
			group.strEndEntryId = section.Entries.back().strEntryId;
			hasHealthRepeat |= group.RepeatUntilHealthBars.has_value();

			if (!group.RepeatUntilHealthBars)
			{
				group.bTransitionAtGroupEnd = false;
			}

			candidate.EntryGroups.push_back(std::move(group));
		}
	}

	if (candidate.Entries.size() > 256u || candidate.EntryGroups.size() > 64u)
	{
		error = "Battle Patterns supports at most 256 rows and 64 sections.";
		return false;
	}

	if (!candidate.strLoopStartEntryId.empty() && !entryIds.contains(candidate.strLoopStartEntryId))
	{
		candidate.strLoopStartEntryId.clear();
	}

	if (hasHealthRepeat && !candidate.strLoopStartEntryId.empty())
	{
		error = "Clear the legacy Repeat Start in Pattern Flow before adding HP repeats.";
		return false;
	}

	flow = std::move(candidate);

	return true;
}
NS_END
// BATTLE_SECTION_HELPERS_END

NS_BEGIN(Client::KoukuBossDisplay)
constexpr ImVec4 LIVE_COLOR{0.3f, 1.f, 0.45f, 1.f};
NS_END

NS_BEGIN(Client)
bool CKoukuSaydonBossTool::Play_Draft(KOUKU_DRAFT_PLAY_REQUEST request, string& status)
{
	// 빌드 구성과 관계없이 검증된 snapshot만 기존 gate 준비와 Server admission으로 전달한다.
	const auto& network = CNetworkManager::Get();

	if (!network.Is_Connected() || network.Get_WorldInboundGeneration() != request.iWorldGeneration)
	{
		status = m_strStatus = "The connected world changed. Start draft playback again.";
		return false;
	}

	// 판단 1. request.TargetPlacementIds에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (request.TargetPlacementIds.empty() || request.strTargetId.empty() || !request.iSourceRevision)
	{
		status = m_strStatus = "Draft playback has no validated selection.";
		return false;
	}

	auto draft = CLoading_BossKoukuSaydon::Prepare_DraftProduct(
		request.PresentationJson,
		request.EncounterJson,
		request.GameplayRows,
		request.iSourceRevision,
		status);

	if (!draft)
	{
		m_strStatus = status;
		return false;
	}

	const auto revision = network.Get_GameplayRevisionState().ServerActiveRevision;
	const auto target = request.TargetPlacementIds.front();
	const auto id = request.strTargetId, gate = request.strGateId;
	const auto sourceRevision = request.iSourceRevision;
	const bool bundle = request.bBundle;
	const auto marioStage = CKoukuSaydonPatternTestService::Get().Get_MarioTestStage();

	const auto marioSeed = CKoukuSaydonPatternTestService::Get().Get_MarioTestSeed();

	return Prepare_ServerPlay(
		gate,
		std::move(request.TargetPlacementIds),
		std::move(request.PatternIds),
		std::move(request.BundleIds),
		[id,
		 gate,
		 target,
		 revision,
		 sourceRevision,
		 bundle,
		 marioStage,
		 marioSeed,
		 rows = std::move(request.GameplayRows),
		 draft](string& reason)
		{
			if (!CLoading_BossKoukuSaydon::Stage_DraftProduct(draft, reason))
			{
				return false;
			}

			auto& service = CKoukuSaydonPatternTestService::Get();
			service.Set_TargetBoss(target, CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(target));
			service.Set_MarioTest(marioStage, marioSeed);
			return bundle ? service.Play_DraftBundle(id, gate, revision, sourceRevision, rows, reason)
						  : service.Play_DraftSelected(id, revision, sourceRevision, rows, reason);
		},
		status,
		draft);
}

// 직접 호출 · CDevTool_Manager::Update_ServerPlayRequests(SequencerPreviewRequests.cpp)
// 번들 식별자에 해당하는 구성과 재생할 대상을 결정한다.
bool CKoukuSaydonBossTool::Play_BundleById(
	const string_view bundleId, const uint32_t expectedSourceRevision, string& status)
{
	if (!Reload(status))
	{
		return false;
	}

	// 판단 1. 요청이 기억한 원본 리비전과 다시 읽은 묶음이 같아야 그 ID로 재생한다. 편집 중에 원본이 바뀌었으면 같은
	// 이름의 다른 구성으로 재생하지 않는다.
	if (!expectedSourceRevision || expectedSourceRevision != m_iSourceRevision)
	{
		status = m_strStatus =
			"Saved bundle and published revisions differ. Use Publish All Patterns before Complete Play.";
		return false;
	}

	return Play_LoadedBundleById(bundleId, status);
}

// 호출 위치 · CKoukuSaydonBossTool::Play_Selected
// 저장된 문서에서 패턴 ID를 확인하고 실제 로드한 정의를 재생한다.
bool CKoukuSaydonBossTool::Play_SavedPatternById(const string_view patternId, string& status)
{
	const string stableId(patternId);

	return Reload(status) && Play_LoadedPatternById(stableId, status);
}

// 호출 위치 · CKoukuSaydonBossTool::Play_Selected
// 번들 ID를 별도로 보관하고 저장 문서 Reload가 성공했을 때만 같은 ID로 Play_LoadedBundleById를 호출한다.
bool CKoukuSaydonBossTool::Play_SavedBundleById(const string_view bundleId, string& status)
{
	const string stableId(bundleId);

	return Reload(status) && Play_LoadedBundleById(stableId, status);
}

// 도구를 열린 상태로 바꾸고 아직 한 번도 로드를 시도하지 않았을 때만 Reload로 패턴 목록을 준비한다.
void CKoukuSaydonBossTool::Open()
{
	m_bOpen = true;

	if (!m_bLoadAttempted)
	{
		string status;
		(void)Reload(status);
	}
}

// 재생 준비 객체가 있으면 Update_PlayPreparation에 프레임 진행을 넘긴다.
void CKoukuSaydonBossTool::Update()
{
	if (m_PlayPreparation)
	{
		Update_PlayPreparation();
	}
}

bool CKoukuSaydonBossTool::Cancel_PlayPreparation(string& status)
{
	if (!m_PlayPreparation)
	{
		return false;
	}

	// 판단 1. 진행 중인 Complete Play 준비가 있으면 활성 아레나의 준비 상태와 도구의 대기 요청을 정리한다.
	if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
	{
		arena->Debug_ResetCompletePlayPreparation();
	}

	m_PlayPreparation.reset();
	status = m_strStatus = "Pending Server Play cancelled; the submitted gate placement may still finish.";

	return true;
}

void CKoukuSaydonBossTool::Render()
{
	Open();

	// 게임 캡처와 같은 viewport에 매 프레임 고정해 이전 외부 창 배치도 복구한다.
	// 크기 조절·접기·편집 focus는 유지하고 게임 밖으로의 이동과 docking만 막는다.
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	const ImVec2 available((std::max)(1.f, viewport->WorkSize.x - 32.f), (std::max)(1.f, viewport->WorkSize.y - 32.f));
	ImGui::SetNextWindowViewport(viewport->ID);
	ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 16.f, viewport->WorkPos.y + 16.f), ImGuiCond_Always);
	ImGui::SetNextWindowSizeConstraints(
		ImVec2((std::min)(480.f, available.x), (std::min)(320.f, available.y)),
		available);
	ImGui::SetNextWindowSize(
		ImVec2((std::min)(900.f, available.x), (std::min)(650.f, available.y)),
		ImGuiCond_FirstUseEver);
	constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove;

	if (!ImGui::Begin("KoukuSaydon Boss Tool###KoukuSaydonBossTool", &m_bOpen, flags))
	{
		ImGui::End();
		return;
	}

	const KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT& test = CKoukuSaydonPatternTestService::Get().Get_Snapshot();

	if (!m_bHasSavedComposition)
	{
		Render_Play(test);
		ImGui::Separator();
		ImGui::TextWrapped(
			"No admitted saved composition is available. Repair it in the "
			"Composition Actions > Boss > Saydon and reload this panel.");
		ImGui::End();
		return;
	}

	ImGui::Separator();
	static const char* gateLabels[] = {
		"1\xEA\xB4\x80\xEB\xAC\xB8",
		"2\xEA\xB4\x80\xEB\xAC\xB8",
		"3\xEA\xB4\x80\xEB\xAC\xB8",
		"\xEB\xB9\x99\xEA\xB3\xA0"};
	static const char* gates[] = {"GATE1", "GATE2", "GATE3", "BINGO"};

	m_iSelectedGate = (std::clamp)(m_iSelectedGate, 0, 3);
	ImGui::SetNextItemWidth(180.f);
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	// 판단 1. ‘Gate’의 값이 실제로 바뀐 경우에만 m_iSelectedInventoryKind에 0 값을 저장한다.
	if (ImGui::Combo("Gate##KoukuBossTree", &m_iSelectedGate, gateLabels, 4))
	{
		m_iSelectedInventoryKind = 0;
		m_strSelectedInventoryId.clear();
		m_strSelectedFlowEntryId.clear();
	}

	if (ImGui::BeginTabBar("##KoukuBossTabs"))
	{
		// 판단 2. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
		if (ImGui::BeginTabItem("Pattern Flow"))
		{
			Render_BattlePatterns(gates[m_iSelectedGate]);
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("All Patterns"))
		{
			Render_Play(test);
			Render_PatternList(gates[m_iSelectedGate], test);
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("Timeline"))
		{
			Render_Timeline();
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("Play"))
		{
			Render_Play(test);
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("Document"))
		{
			Render_Document(gates[m_iSelectedGate]);
			ImGui::EndTabItem();
		}

		ImGui::EndTabBar();
	}

	ImGui::End();
}

// 여러 Bundle가 같은 Pattern을 참조해도 화면 ID와 선택 문서 ID는 각각 자기 역할을 유지한다.
void CKoukuSaydonBossTool::Render_PatternTreeEntry(
	const PRODUCT_PATTERN& pattern,
	const string& uiId,
	const KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT& test,
	int& selectionKind,
	string& selectedId) const
{
	const auto label = pattern.strDisplayName + (pattern.strLoadError.empty() ? "" : " [Unavailable]") + "##" + uiId;

	if (ImGui::Selectable(label.c_str(), selectionKind == 3 && selectedId == pattern.strPatternId))
	{
		selectionKind = 3;
		selectedId = pattern.strPatternId;
	}

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"%s\n%s\n%s",
			pattern.strPatternId.c_str(),
			pattern.strTargetBossPlacementId.c_str(),
			pattern.strLoadError.c_str());
	}

	if (test.Is_Live(pattern.strPatternId, m_iSourceRevision))
	{
		ImGui::SameLine();
		ImGui::TextColored(KoukuBossDisplay::LIVE_COLOR, "[Live]");
	}
}

// 호출 위치 · CKoukuSaydonBossTool::Render_PatternList
// 보스 패턴을 관문과 계층의 선택 트리로 표시한다.
bool CKoukuSaydonBossTool::Render_PatternTree(const string_view gateId, int& selectionKind, string& selectedId) const
{
	if (!m_strProductLoadError.empty())
	{
		ImGui::TextWrapped("Inventory load failed: %s", m_strProductLoadError.c_str());
	}

	if (!m_bHasSavedComposition)
	{
		return false;
	}

	const string gate(gateId);
	const auto& patterns = m_ProductPatterns;
	const auto& folders = m_ProductFolders;
	const auto& bundles = m_ProductBundles;
	const auto& test = CKoukuSaydonPatternTestService::Get().Get_Snapshot();

	const auto findPattern = [&](const string& id) -> const CKoukuSaydonBossTool::PRODUCT_PATTERN*
	{
		auto it = std::find_if(
			patterns.begin(),
			patterns.end(),
			[&](const auto& p)
			{
				return p.strPatternId == id;
			});

		return it == patterns.end() ? nullptr : &*it;
	};
	const bool selectionExists =
		selectionKind == 1 ? std::any_of(
								 folders.begin(),
								 folders.end(),
								 [&](const auto& row)
								 {
									 return row.strFolderId == selectedId && row.strGateId == gate;
								 })
		: selectionKind == 2
			? std::any_of(
				  bundles.begin(),
				  bundles.end(),
				  [&](const auto& row)
				  {
					  return row.strBundleId == selectedId && row.strGateId == gate;
				  })
			: selectionKind == 3 && std::any_of(
										patterns.begin(),
										patterns.end(),
										[&](const auto& row)
										{
											return row.strPatternId == selectedId && row.strGateId == gate;
										});

	if (!selectionExists)
	{
		selectionKind = 0;
		selectedId.clear();
	}

	bool gateHasProduct = false;
	{
		for (const auto& folder : folders)
		{
			// 판단 1. 이번 순회의 ID 기준은 gate이다. folder.strGateId 값이 다르면 이 항목을 건너뛴다.
			if (folder.strGateId != gate)
			{
				continue;
			}

			gateHasProduct = true;

			const bool open = ImGui::TreeNodeEx(
				(folder.strDisplayName + " [Parent]##" + folder.strFolderId).c_str(),
				ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
					((selectionKind == 1 && selectedId == folder.strFolderId) ||
							 (!folder.strTimelinePatternId.empty() && selectionKind == 3 &&
							  selectedId == folder.strTimelinePatternId)
						 ? ImGuiTreeNodeFlags_Selected
						 : 0));

			if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
			{
				selectionKind = folder.strTimelinePatternId.empty() ? 1 : 3;
				selectedId = folder.strTimelinePatternId.empty() ? folder.strFolderId : folder.strTimelinePatternId;
			}

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered() && !folder.strTimelinePatternId.empty())
			{
				if (const auto* timeline = findPattern(folder.strTimelinePatternId))
				{
					ImGui::SetTooltip(
						"Parent timeline: %s\n%s",
						timeline->strPatternId.c_str(),
						timeline->strLoadError.c_str());
				}
			}

			if (open)
			{
				for (const auto& bundle : bundles)
				{
					if (bundle.strFolderId != folder.strFolderId || bundle.strGateId != gate)
					{
						continue;
					}

					const bool bundleOpen = ImGui::TreeNodeEx(
						(bundle.strDisplayName + " [" + std::to_string(bundle.Members.size()) + " actors]" +
						 (bundle.strLoadError.empty() ? "" : " [Unavailable]") + "##" + bundle.strBundleId)
							.c_str(),
						ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
							(selectionKind == 2 && selectedId == bundle.strBundleId ? ImGuiTreeNodeFlags_Selected : 0));

					if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
					{
						selectionKind = 2;
						selectedId = bundle.strBundleId;
					}

					if (ImGui::IsItemHovered() && !bundle.strLoadError.empty())
					{
						ImGui::SetTooltip("%s", bundle.strLoadError.c_str());
					}

					if (bundleOpen)
					{
						for (const auto& member : bundle.Members)
						{
							if (const auto* pattern = findPattern(member.strPatternId))
							{
								Render_PatternTreeEntry(*pattern, member.strMemberId, test, selectionKind, selectedId);
							}
							else
							{
								ImGui::TextDisabled("Missing: %s", member.strPatternId.c_str());
							}
						}

						ImGui::TreePop();
					}
				}

				for (const auto& pattern : patterns)
				{
					if (pattern.strGateId == gate && pattern.strFolderId == folder.strFolderId &&
						pattern.strPatternId != folder.strTimelinePatternId)
					{
						Render_PatternTreeEntry(pattern, pattern.strPatternId, test, selectionKind, selectedId);
					}
				}

				ImGui::TreePop();
			}
		}

		for (const auto& pattern : patterns)
		{
			if (pattern.strGateId != gate)
			{
				continue;
			}

			gateHasProduct = true;

			const bool linked = std::any_of(
				bundles.begin(),
				bundles.end(),
				[&](const auto& b)
				{
					return std::any_of(
						b.Members.begin(),
						b.Members.end(),
						[&](const auto& m)
						{
							return m.strPatternId == pattern.strPatternId;
						});
				});
			const bool parented = std::any_of(
				folders.begin(),
				folders.end(),
				[&](const auto& folder)
				{
					return folder.strFolderId == pattern.strFolderId && folder.strGateId == gate;
				});

			if (!linked && !parented)
			{
				Render_PatternTreeEntry(pattern, pattern.strPatternId, test, selectionKind, selectedId);
			}
		}

		if (!gateHasProduct)
		{
			ImGui::TextDisabled("No published tree for this Gate. Use Publish All Patterns in Composition.");
		}
	}
	return gateHasProduct;
}

// 호출 위치 · CKoukuSaydonBossTool::Open
bool CKoukuSaydonBossTool::Reload(string& outStatus)
{
	// 판단 1. 저장된 쿠크 패턴 목록을 다시 읽고 선택 가능한 인벤토리를 갱신한다.
	m_bLoadAttempted = true;
	vector<PRODUCT_PATTERN> stagedPatterns;
	vector<string> stagedPlayAll;
	vector<PRODUCT_FOLDER> stagedFolders;
	vector<PRODUCT_BUNDLE> stagedBundles;
	uint32_t stagedSourceRevision = 0u;

	if (!CKoukuBossProductParser::Load_ProductIndex(
			stagedPatterns,
			stagedPlayAll,
			stagedFolders,
			stagedBundles,
			stagedSourceRevision,
			outStatus))
	{
		m_strProductLoadError = outStatus;
		m_strStatus = outStatus;
		return false;
	}

	m_strProductLoadError.clear();
	m_ProductFolders = std::move(stagedFolders);
	m_ProductBundles = std::move(stagedBundles);
	m_ProductPatterns = std::move(stagedPatterns);
	m_PlayAllPatternIds = std::move(stagedPlayAll);
	m_iSourceRevision = stagedSourceRevision;
	m_bHasSavedComposition = true;
	Normalize_Selection();

	if (!m_bFlowDirty)
	{
		string flowStatus;

		if (!Load_PatternFlows(flowStatus))
		{
			outStatus += "\n" + flowStatus;
		}
	}

	m_strStatus = outStatus;
	outStatus = m_strStatus;

	return true;
}

// 직접 호출 · CDevTool_Manager::Update_WorldObjectAuthoring(AuthoringPreviewUpdate.cpp)
// stable 패턴 ID에 해당하는 정의를 찾아 보스 도구의 재생 경로로 넘긴다.
bool CKoukuSaydonBossTool::Play_PatternById(
	const string_view patternId, const uint32_t expectedSourceRevision, string& outStatus)
{
	if (!Reload(outStatus))
	{
		return false;
	}

	// 판단 1. 선택한 패턴 ID가 여전히 있어도 원본 리비전이 바뀌면 사용자가 확인한 흐름과 달라질 수 있다. 다시 읽은
	// 문서가 요청 시점과 같을 때만 재생한다.
	if (0u == expectedSourceRevision || m_iSourceRevision != expectedSourceRevision)
	{
		outStatus =
			"Saved authoring and published KoukuSaydon revisions differ; use Publish All Patterns before Server Play.";
		m_strStatus = outStatus;
		return false;
	}

	return Play_LoadedPatternById(patternId, outStatus);
}

bool CKoukuSaydonBossTool::Play_All(string& outStatus)
{
	static const char* gates[] = {"GATE1", "GATE2", "GATE3", "BINGO"};

	return Play_CompositionAll(gates[(std::clamp)(m_iSelectedGate, 0, 3)], outStatus);
}

// 호출 위치 · CKoukuSaydonBossTool::Play_All
// 조합에 포함된 패턴을 순서대로 재생할 입력 목록을 만든다.
bool CKoukuSaydonBossTool::Play_CompositionAll(const string_view gateId, string& status)
{
	if (!Reload(status))
	{
		return false;
	}

	vector<KOUKU_SAYDON_PATTERN_FLOW_ENTRY> entries;
	unordered_set<string> addedBundles;

	// 판단 1. entries에 넣을 값은 m_PlayAllPatternIds의 각 항목에서 가져온다.
	for (const auto& patternId : m_PlayAllPatternIds)
	{
		const auto pattern = std::find_if(
			m_ProductPatterns.begin(),
			m_ProductPatterns.end(),
			[&](const auto& row)
			{
				return row.strPatternId == patternId && row.strGateId == gateId;
			});

		if (pattern == m_ProductPatterns.end() || !pattern->strLoadError.empty())
		{
			continue;
		}

		bool bundled = false;

		// 판단 1-1. entries에 넣을 값은 m_ProductBundles의 각 항목에서 가져온다.
		for (const auto& bundle : m_ProductBundles)
		{
			// 판단 1-1-1. 이번 순회의 ID 기준은 gateId이다. bundle.strGateId 값이 다르면 이 항목을 건너뛴다.
			if (bundle.strGateId != gateId || !bundle.strLoadError.empty() || bundle.Members.empty() ||
				!std::any_of(
					bundle.Members.begin(),
					bundle.Members.end(),
					[&](const auto& member)
					{
						return member.strPatternId == patternId;
					}))
			{
				continue;
			}

			bundled = true;

			// 판단 1-1-2. addedBundles의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (!addedBundles.insert(bundle.strBundleId).second)
			{
				continue;
			}

			KOUKU_SAYDON_PATTERN_FLOW_ENTRY entry;
			entry.strEntryId = "all.bundle." + std::to_string(entries.size() + 1u);
			entry.strBundleId = bundle.strBundleId;
			entry.strBossPlacementId = bundle.Members.front().strTargetBossPlacementId;
			entry.strBossArchetypeId =
				CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(entry.strBossPlacementId);
			entries.push_back(std::move(entry));
		}

		if (bundled)
		{
			continue;
		}

		KOUKU_SAYDON_PATTERN_FLOW_ENTRY entry;
		entry.strEntryId = "all.pattern." + std::to_string(entries.size() + 1u);
		entry.strPatternId = patternId;
		entry.strBossPlacementId = pattern->strTargetBossPlacementId;
		entry.strBossArchetypeId = CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(entry.strBossPlacementId);
		entries.push_back(std::move(entry));
	}

	if (entries.empty())
	{
		status = m_strStatus = "This Gate has no published Pattern or Bundle to play.";
		return false;
	}

	return Play_LoadedFlow(gateId, entries, status);
}

// 직접 호출 · CKoukuCompletePlayPanel::Prepare_Gate(KoukuCompletePlayPanel.cpp)
// 지정한 관문에 대해 Prepare_PatternFlow의 검증을 수행하고 결과와 이유를 돌려준다.
bool CKoukuSaydonBossTool::Validate_PatternFlow(const string_view gateId, string& status)
{
	KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW flow;

	return Prepare_PatternFlow(gateId, flow, status);
}

// Pattern Flow의 현재 편집값만 복사해 MainApp의 전체 재생 준비에 전달한다.
// 원본 저장·게시·reload는 하지 않으며, 콜백은 이 사본을 pin한 뒤 기존 Server raid를 시작한다.
// 호출 위치 · CKoukuSaydonBossTool::Render_BattlePatterns
bool CKoukuSaydonBossTool::Play_DraftPatternFlow(const string_view gateId, string& status)
{
	const auto reject = [&](string reason)
	{
		status = m_strStatus = std::move(reason);
		return false;
	};

	if (!m_PatternFlowPreviewAdmission)
	{
		return reject("Pattern Flow preview admission is unavailable.");
	}

	auto& service = CKoukuSaydonPatternTestService::Get();

	if (Is_PlayPreparationPending() || service.Get_Snapshot().Is_InFlight() || service.Get_FlowSnapshot().bActive ||
		(m_CompletePlayActive && m_CompletePlayActive()))
	{
		return reject("Stop the current playback before starting Pattern Flow.");
	}

	const auto* source = Find_DraftFlow(gateId);

	if (!m_bHasSavedComposition || !m_iSourceRevision || !source || source->Entries.empty())
	{
		return reject("Load the Pattern inventory and add at least one row to this Gate's Flow.");
	}

	// UI의 vector와 콜백의 준비 수명을 분리한다. 이후 편집은 이미 요청한 실행을 바꾸지 않는다.
	KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW snapshot = *source;

	if (snapshot.strGateId != gateId || snapshot.strFlowId.empty() || snapshot.Entries.size() > 256u ||
		snapshot.EntryGroups.size() > 64u)
	{
		return reject("Pattern Flow has an invalid Gate, identity, or row count.");
	}

	unordered_set<string> entryIds;

	for (const auto& entry : snapshot.Entries)
	{
		if (entry.strEntryId.empty() || !entryIds.insert(entry.strEntryId).second || entry.iWaitAfterMs > 600000u)
		{
			return reject("Pattern Flow has an empty/duplicate row ID or an invalid wait time.");
		}

		string error;
		const string name = Describe_FlowEntry(entry, gateId, error);

		if (!error.empty())
		{
			return reject("Pattern Flow '" + name + "': " + error);
		}
	}

	if (!snapshot.strLoopStartEntryId.empty() && !entryIds.contains(snapshot.strLoopStartEntryId))
	{
		return reject("Repeat Start must reference an existing Flow row.");
	}

	for (const auto& group : snapshot.EntryGroups)
	{
		if (group.bTransitionAtGroupEnd && !group.RepeatUntilHealthBars)
		{
			return reject("Finish entire group requires an HP repeat condition.");
		}
	}

	vector<KOUKU_BATTLE_SECTION> sections;
	string error;

	if (!Read_BattleSections(snapshot, sections, error) || !Write_BattleSections(snapshot, sections, error))
	{
		return reject(error);
	}

	// 빙고의 별도 폭발 Parent는 반복 목록에 중복 배치하지 않는다.
	// 판단 1. 최종 유한 실행·자식 closure와 HP 상한은 Server가 pin할 catalog에서 다시 검증한다.
	if (gateId == "BINGO")
	{
		const auto special = std::find_if(
			m_ProductPatterns.begin(),
			m_ProductPatterns.end(),
			[&](const auto& pattern)
			{
				return pattern.strPatternId == snapshot.strBingoSpecialPatternId;
			});

		if (special == m_ProductPatterns.end() || special->strGateId != gateId || !special->strLoadError.empty() ||
			special->Stages.empty())
		{
			return reject("Select an available Bingo special Parent in Ordered Route.");
		}

		for (const auto& entry : snapshot.Entries)
		{
			if (entry.strKind == "PATTERN" && entry.strTargetId == snapshot.strBingoSpecialPatternId)
			{
				return reject("Bingo special Parent cannot also be a normal Flow row.");
			}

			if (entry.strKind != "BUNDLE")
			{
				continue;
			}

			const auto bundle = std::find_if(
				m_ProductBundles.begin(),
				m_ProductBundles.end(),
				[&](const auto& row)
				{
					return row.strBundleId == entry.strTargetId;
				});

			if (bundle != m_ProductBundles.end() && std::any_of(
														bundle->Members.begin(),
														bundle->Members.end(),
														[&](const auto& member)
														{
															return member.strPatternId ==
																   snapshot.strBingoSpecialPatternId;
														}))
			{
				return reject("Bingo special Parent cannot also be a normal Flow bundle member.");
			}
		}
	}

	// MainApp 준비가 callback 연결을 갱신해도 호출 중인 함수 객체의 수명을 보존한다.
	const auto admission = m_PatternFlowPreviewAdmission;
	const bool accepted = admission(snapshot, m_iSourceRevision, status);

	m_strStatus = status;

	return accepted;
}

// 직접 호출 · CKoukuCompletePlayPanel::Render(KoukuCompletePlayPanel.cpp)
bool CKoukuSaydonBossTool::Play_PatternFlow(
	const string_view gateId, string& status, const uint32_t expectedSourceRevision)
{
	KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW flow;

	// 판단 1. std::any_of도 flow를 사용하므로 먼저 Prepare_PatternFlow의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Prepare_PatternFlow(gateId, flow, status))
	{
		return false;
	}

	// 판단 2. 준비 단계에서 저장된 흐름과 게시 목록을 다시 읽는다. 사전 검사 뒤
	// 게시가 끝난 경우까지 포함해 실제 제출할 원본 revision을 확인한다.
	if (expectedSourceRevision != 0u && m_iSourceRevision != expectedSourceRevision)
	{
		status = m_strStatus =
			"Saved Pattern Flow changed after entry admission. Start the updated Pattern Flow explicitly.";
		return false;
	}

	if (gateId == "BINGO" || std::any_of(
								 flow.EntryGroups.begin(),
								 flow.EntryGroups.end(),
								 [](const auto& group)
								 {
									 return group.RepeatUntilHealthBars.has_value();
								 }))
	{
		if (!m_CompletePlayAdmission)
		{
			status = m_strStatus = "This Pattern Flow requires Server Complete Play admission.";
			return false;
		}

		return m_CompletePlayAdmission(gateId, status);
	}

	vector<KOUKU_SAYDON_PATTERN_FLOW_ENTRY> entries;

	// 판단 3. entries에 넣을 값은 flow.Entries의 각 항목에서 가져온다.
	for (const auto& source : flow.Entries)
	{
		KOUKU_SAYDON_PATTERN_FLOW_ENTRY entry;
		entry.strEntryId = source.strEntryId;
		entry.iWaitAfterMs = source.iWaitAfterMs;

		if (source.strKind == "BUNDLE")
		{
			const auto bundle = std::find_if(
				m_ProductBundles.begin(),
				m_ProductBundles.end(),
				[&](const auto& row)
				{
					return row.strBundleId == source.strTargetId;
				});

			entry.strBundleId = source.strTargetId;
			entry.strBossPlacementId = bundle->Members.front().strTargetBossPlacementId;
		}
		else
		{
			const auto pattern = std::find_if(
				m_ProductPatterns.begin(),
				m_ProductPatterns.end(),
				[&](const auto& row)
				{
					return row.strPatternId == source.strTargetId;
				});

			entry.strPatternId = source.strTargetId;
			entry.strBossPlacementId = pattern->strTargetBossPlacementId;
		}

		entry.strBossArchetypeId = CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(entry.strBossPlacementId);
		entries.push_back(std::move(entry));
	}

	return Play_LoadedFlow(gateId, entries, status, flow.strLoopStartEntryId);
}

// 호출 위치 · CKoukuSaydonBossTool::Render_SavedPatternFlow
// flows에서 strGateId 값이 gateId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW* CKoukuSaydonBossTool::Get_SavedFlow(const string_view gateId) const
{
	if (!m_FlowDocument.Has_LastGood())
	{
		return nullptr;
	}

	const auto& flows = m_FlowDocument.Get_LastGood().PatternFlows;
	const auto found = std::find_if(
		flows.begin(),
		flows.end(),
		[&](const auto& flow)
		{
			return flow.strGateId == gateId;
		});

	return found == flows.end() ? nullptr : &*found;
}

// 직접 호출 · CKoukuCompletePlayPanel::Render(KoukuCompletePlayPanel.cpp)
// 저장된 관문별 패턴 흐름을 표시하고 편집·재생 요청을 받는다.
bool CKoukuSaydonBossTool::Render_SavedPatternFlow(
	const string_view gateId, int& selectionKind, string& selectedId) const
{
	if (!m_strProductLoadError.empty())
	{
		ImGui::TextWrapped("Inventory load failed: %s", m_strProductLoadError.c_str());
	}

	if (!m_bHasSavedComposition)
	{
		return false;
	}

	if (!m_strFlowLoadError.empty())
	{
		ImGui::TextWrapped("Pattern Flow load failed: %s", m_strFlowLoadError.c_str());
	}

	if (!m_FlowDocument.Has_LastGood())
	{
		return false;
	}

	const auto* flow = Get_SavedFlow(gateId);

	// 판단 1. flow의 멤버 strFlowId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!flow || flow->Entries.empty())
	{
		ImGui::TextWrapped(
			"No saved Pattern Flow for this Gate. Open Boss Tool > Pattern Flow to choose the battle order.");
		selectionKind = 0;
		selectedId.clear();
		return false;
	}

	if (gateId == "BINGO")
	{
		const auto& source = m_FlowDocument.Get_LastGood();
		const auto findSource = [&](const string& id) -> const KOUKU_SAYDON_COMPOSITION_PATTERN*
		{
			const auto found = std::find_if(
				source.Patterns.begin(),
				source.Patterns.end(),
				[&](const auto& row)
				{
					return row.strPatternId == id;
				});

			return found == source.Patterns.end() ? nullptr : &*found;
		};
		const auto isBoardBox = [&](const auto& box)
		{
			return std::any_of(
				source.Logics.begin(),
				source.Logics.end(),
				[&](const auto& logic)
				{
					return logic.strLogicId == box.strLogicId && logic.strLogicType == "DURATION" &&
						   logic.strJudgementKind == "BINGO_BOARD";
				});
		};
		const auto isBoardControl = [&](const auto& pattern)
		{
			if (pattern.strGateId != "BINGO" || pattern.bResetBossToSpawn || pattern.bEnterCombatOnFinish ||
				pattern.ResetBossYawDegrees || pattern.BossMotion || !pattern.PatternOccurrences.empty())
			{
				return false;
			}

			for (const auto& stage : pattern.Stages)
			{
				if (!stage.AnimationOccurrences.empty())
				{
					return false;
				}
			}

			if (!pattern.SummonOccurrences.empty() || !pattern.WorldOccurrences.empty() ||
				!pattern.SceneProfileOccurrences.empty() || !pattern.PresentationOccurrences.empty())
			{
				return false;
			}

			size_t count = 0u;

			for (const auto& box : pattern.LogicOccurrences)
			{
				if (isBoardBox(box))
				{
					++count;
				}
				else if (box.bEnabled)
				{
					return false;
				}
			}

			return count == 1u;
		};
		const auto drawTarget = [&](const string& id, const string& kind, const string& uiId)
		{
			KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY entry;
			entry.strKind = kind;
			entry.strTargetId = id;
			string error;
			const auto name = Describe_FlowEntry(entry, gateId, error);
			const int targetKind = kind == "BUNDLE" ? 2 : 3;

			if (ImGui::Selectable(
					(name + (error.empty() ? "" : " [Unavailable]") + "##" + uiId).c_str(),
					selectionKind == targetKind && selectedId == id))
			{
				selectionKind = targetKind;
				selectedId = id;
			}

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s\n%s", id.c_str(), error.c_str());
			}
		};

		ImGui::PushID(flow->strFlowId.c_str());

		const bool open = ImGui::TreeNodeEx(
			"Bingo Complete [Parent]##BingoParent",
			ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
				(selectionKind == 4 && selectedId == flow->strFlowId ? ImGuiTreeNodeFlags_Selected : 0));

		if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
		{
			selectionKind = 4;
			selectedId = flow->strFlowId;
		}

		if (open)
		{
			// 판단 3. ‘Common Logic’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
			if (ImGui::TreeNodeEx("Common Logic", ImGuiTreeNodeFlags_DefaultOpen))
			{
				unordered_set<string> shown;

				for (const auto& entry : flow->Entries)
				{
					if (entry.strKind == "PATTERN")
					{
						if (const auto* pattern = findSource(entry.strTargetId);
							pattern &&
							std::any_of(
								pattern->LogicOccurrences.begin(),
								pattern->LogicOccurrences.end(),
								isBoardBox) &&
							shown.insert(pattern->strPatternId).second)
						{
							drawTarget(pattern->strPatternId, "PATTERN", "board." + pattern->strPatternId);
						}
					}
				}

				if (shown.empty())
				{
					ImGui::TextDisabled("No Bingo board Logic in this Flow.");
				}

				ImGui::TreePop();
			}

			if (ImGui::TreeNodeEx("Special Patterns", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (flow->strBingoSpecialPatternId.empty())
				{
					ImGui::TextDisabled("No special Parent assigned.");
				}
				else
				{
					drawTarget(flow->strBingoSpecialPatternId, "PATTERN", "special.parent");

					if (const auto* special = findSource(flow->strBingoSpecialPatternId))
					{
						ImGui::Indent();

						for (const auto& child : special->PatternOccurrences)
						{
							drawTarget(child.strPatternId, "PATTERN", "special." + child.strOccurrenceId);
						}

						ImGui::Unindent();
					}
				}

				ImGui::TreePop();
			}

			const auto loop = std::find_if(
				flow->Entries.begin(),
				flow->Entries.end(),
				[&](const auto& entry)
				{
					return entry.strEntryId == flow->strLoopStartEntryId;
				});
			const auto loopIndex = static_cast<size_t>(loop - flow->Entries.begin());

			for (const bool repeating : {false, true})
			{
				if (ImGui::TreeNodeEx(
						repeating ? "Repeating Patterns" : "Opening Patterns",
						ImGuiTreeNodeFlags_DefaultOpen))
				{
					size_t shown = 0u;
					const auto begin = repeating ? loopIndex : 0u;
					const auto end = repeating ? flow->Entries.size() : loopIndex;

					for (auto index = begin; index < end; ++index)
					{
						const auto& entry = flow->Entries[index];
						const auto* pattern = entry.strKind == "PATTERN" ? findSource(entry.strTargetId) : nullptr;

						if (pattern && isBoardControl(*pattern))
						{
							continue;
						}

						drawTarget(entry.strTargetId, entry.strKind, entry.strEntryId);
						++shown;
					}

					if (!shown)
					{
						ImGui::TextDisabled("No Patterns in this section.");
					}

					ImGui::TreePop();
				}
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
		return true;
	}

	ImGui::TextUnformatted(flow->strDisplayName.c_str());

	const bool hasHealthRepeats = std::any_of(
		flow->EntryGroups.begin(),
		flow->EntryGroups.end(),
		[](const auto& group)
		{
			return group.RepeatUntilHealthBars.has_value();
		});

	if (hasHealthRepeats)
	{
		string mechanics;

		for (const auto& entry : flow->Entries)
		{
			const auto group = std::find_if(
				flow->EntryGroups.begin(),
				flow->EntryGroups.end(),
				[&](const auto& row)
				{
					return !row.RepeatUntilHealthBars && row.strStartEntryId == entry.strEntryId;
				});

			// 판단 4. flow->EntryGroups의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (group == flow->EntryGroups.end())
			{
				continue;
			}

			if (!mechanics.empty())
			{
				mechanics += " -> ";
			}

			mechanics += group->strDisplayName;
		}

		if (!mechanics.empty())
		{
			ImGui::TextWrapped("HP mechanics (once): %s", mechanics.c_str());
		}

		ImGui::TextWrapped("Normal sections repeat between HP mechanics. Complete Play runs the full saved order.");
	}

	if (!flow->EntryGroups.empty())
	{
		ImGui::TextWrapped("Group headers only expand/collapse. Select a Pattern or Bundle row for Load Pattern.");
	}

	ImGui::PushID(flow->strFlowId.c_str());

	const auto drawEntry = [&](const size_t i)
	{
		const auto& entry = flow->Entries[i];
		string error;
		const string name = Describe_FlowEntry(entry, gateId, error);
		const int kind = entry.strKind == "BUNDLE" ? 2 : 3;
		const string label = std::to_string(i + 1u) + ". [" + entry.strKind + "] " + name +
							 (error.empty() ? "" : " [Unavailable]") + "##" + entry.strEntryId;

		if (ImGui::Selectable(label.c_str(), selectionKind == kind && selectedId == entry.strTargetId))
		{
			selectionKind = kind;
			selectedId = entry.strTargetId;
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"%s\nWait after: %u ms\n%s",
				entry.strTargetId.c_str(),
				entry.iWaitAfterMs,
				error.c_str());
		}
	};

	for (size_t i = 0u; i < flow->Entries.size();)
	{
		const auto group = std::find_if(
			flow->EntryGroups.begin(),
			flow->EntryGroups.end(),
			[&](const auto& row)
			{
				return row.strStartEntryId == flow->Entries[i].strEntryId;
			});

		if (group == flow->EntryGroups.end())
		{
			drawEntry(i++);
			continue;
		}

		const auto last = std::find_if(
			flow->Entries.begin() + i,
			flow->Entries.end(),
			[&](const auto& row)
			{
				return row.strEntryId == group->strEndEntryId;
			});

		if (last == flow->Entries.end())
		{
			drawEntry(i++);
			continue;
		}

		const size_t end = static_cast<size_t>(last - flow->Entries.begin()) + 1u;
		const bool repeat = group->RepeatUntilHealthBars.has_value();
		string label = repeat ? "[Repeat] " : hasHealthRepeats ? "[Once] " : "[Group] ";
		label += group->strDisplayName;

		if (repeat)
		{
			label += " | until " + std::to_string(*group->RepeatUntilHealthBars) + " HP bars" +
					 (*group->RepeatUntilHealthBars == 0u ? " (boss defeated)" : "");
		}

		label += " | " + std::to_string(end - i) + " rows";
		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth;

		if (!repeat)
		{
			flags |= ImGuiTreeNodeFlags_DefaultOpen;
		}

		ImGui::PushStyleColor(ImGuiCol_Header, repeat ? ImVec4{.12f, .23f, .32f, 1.f} : ImVec4{.34f, .26f, .10f, 1.f});

		const bool open = ImGui::TreeNodeEx(group->strGroupId.c_str(), flags, "%s", label.c_str());
		ImGui::PopStyleColor();

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"%s\nRows %zu-%zu; header is not a playable selection.\n%s",
				label.c_str(),
				i + 1u,
				end,
				repeat
					? (group->bTransitionAtGroupEnd ? "Advance after the whole group completes."
													: "Advance after the running pattern and its follow-up complete.")
					: "This section runs once in the saved order.");
		}

		if (open)
		{
			if (repeat)
			{
				ImGui::TextWrapped(
					"Repeat this section until the boss reaches %u HP bars. Transition after %s completes.",
					*group->RepeatUntilHealthBars,
					group->bTransitionAtGroupEnd ? "the whole group" : "the running pattern and its follow-up");
			}
			else if (hasHealthRepeats)
			{
				ImGui::TextDisabled("One-time HP mechanic and its saved transition");
			}

			while (i < end)
			{
				drawEntry(i++);
			}

			ImGui::TreePop();
		}
		else
		{
			i = end;
		}
	}

	ImGui::PopID();

	return true;
}

// 흐름 초안에 미저장 변경이 있으면 이유를 남기고 게시하지 않는다. 저장본을 게시할 수 있으면 게시 요청 플래그를 설정한다.
bool CKoukuSaydonBossTool::Request_PublishSavedPatterns(string& status)
{
	if (m_bFlowDirty)
	{
		status = m_strStatus = "Save Pattern Flow edits before publishing saved Patterns.";
		return false;
	}

	m_bPublishRequested = true;
	status = m_strStatus = "Preparing the saved Patterns publisher.";

	return true;
}

// 현재 선택한 패턴의 단계와 시간 구성을 타임라인에 표시한다.
void CKoukuSaydonBossTool::Render_Timeline()
{
	constexpr COMPOSITION_WORKBENCH_BOSS gates[] = {
		COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON,
		COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_GATE2,
		COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_GATE3,
		COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_ENCORE};
	const auto gate = gates[m_iSelectedGate];
	ImGui::TextDisabled("%s", m_strSelectedInventoryId.c_str());
	ImGui::BeginDisabled(m_strSelectedInventoryId.empty());

	if (ImGui::Button("Open Selected Timeline"))
	{
		const auto kind = m_iSelectedInventoryKind == 2 ? BOSS_TIMELINE_KIND::BUNDLE
														: (m_iSelectedInventoryKind == 1 ? BOSS_TIMELINE_KIND::FOLDER
																						 : BOSS_TIMELINE_KIND::PATTERN);

		m_TimelineRequest = BOSS_TIMELINE_SELECTION{gate, kind, m_strSelectedInventoryId};
	}

	ImGui::EndDisabled();

	// 판단 1. 빙고 부모 타임라인은 앙코르의 별도 흐름이다. 일반 관문에서는 선택 타임라인만 열고 앙코르를 고른 경우에만
	// 부모 열기를 제공한다.
	if (gate == COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_ENCORE && ImGui::Button("Open Bingo Parent Timeline"))
	{
		m_TimelineRequest = BOSS_TIMELINE_SELECTION{gate, BOSS_TIMELINE_KIND::BINGO_PARENT, {}};
	}

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}
}

// 선택된 보스 패턴 문서의 저작 상태와 내용을 그린다.
void CKoukuSaydonBossTool::Render_Document(string_view gateId)
{
	if (ImGui::BeginTabBar("##KoukuDocument"))
	{
		// 판단 1. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
		if (ImGui::BeginTabItem("Ordered Route"))
		{
			Render_PatternFlowEditor(gateId);
			ImGui::EndTabItem();
		}

		ImGui::EndTabBar();
	}
}

// 호출 위치 · CKoukuSaydonBossTool::Play_Draft
bool CKoukuSaydonBossTool::Prepare_ServerPlay(
	const string_view gateId,
	vector<string> targets,
	vector<string> patternIds,
	vector<string> bundleIds,
	function<bool(string&)> submit,
	string& status,
	shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft)
{
	auto& service = CKoukuSaydonPatternTestService::Get();
	service.Update();
	auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const auto& network = CNetworkManager::Get();

	const auto revision = network.Get_GameplayRevisionState().ServerActiveRevision;

	if (m_PlayPreparation || service.Get_Snapshot().Is_InFlight() || service.Get_FlowSnapshot().bActive)
	{
		status = m_strStatus = "Finish or stop the pending Server Play before starting another Pattern.";
		return false;
	}

	// 판단 1. arena의 멤버 Is_DebugGatePending에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!arena || !network.Is_Connected() || !revision.Is_Valid())
	{
		status = m_strStatus = "Enter the connected KoukuSaydon arena before Server Play.";
		return false;
	}

	if (arena->Is_DebugGatePending() || arena->Get_DebugPlayerController().Is_DebugPlayerPlacementPending())
	{
		status = m_strStatus = "Wait for the current Server gate or player placement before Server Play.";
		return false;
	}

	const size_t gateIndex = gateId == "GATE1"   ? 0u
							 : gateId == "GATE2" ? 1u
							 : gateId == "GATE3" ? 2u
							 : gateId == "BINGO" ? 8u
												 : CLevel_KoukuSaydonArena::NO_ACTIVE_DEBUG_GATE;

	if (gateIndex == CLevel_KoukuSaydonArena::NO_ACTIVE_DEBUG_GATE || targets.empty() ||
		std::any_of(
			targets.begin(),
			targets.end(),
			[gateId](const auto& target)
			{
				const auto actor = CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(target);

				return actor.empty() ||
					   CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(gateId, actor) != target;
			}))
	{
		status = m_strStatus = "Published Pattern has no supported Gate and boss target.";
		return false;
	}

	// 관문 준비는 레벨의 타입별 서버 스폰·순간이동 승인과 맵·조명 적용을
	// 재사용한다. 패턴을 선택하는 것만으로 로컬 보스를 생성하지 않는다.
	CKoukuSaydonCompositionDocument saved;

	if (!draft && (!saved.Reload(status) || saved.Get_LastGood().iRevision != m_iSourceRevision))
	{
		status = m_strStatus = "Save and publish the selected Composition before preparing its Gate. " + status;
		return false;
	}

	PLAY_PREPARATION pending;
	pending.TargetPlacementIds = std::move(targets);
	pending.PatternIds = std::move(patternIds);
	pending.BundleIds = std::move(bundleIds);
	arena->Debug_ResetCompletePlayPreparation();
	pending.GameplayRevision = revision;
	pending.iSourceRevision = draft ? draft->iSourceRevision : m_iSourceRevision;
	pending.Draft = std::move(draft);
	pending.iWorldGeneration = network.Get_WorldInboundGeneration();
	pending.iPreviousRequestSequence = service.Get_Snapshot().iRequestSequence;
	pending.iGateIndex = gateIndex;
	pending.iDeadlineMilliseconds = GetTickCount64() + 20000u;
	pending.Submit = std::move(submit);

	// 판단 2. 현재 월드와 레이드 실행 세대가 일치하는 관문 승인만 재사용한다.
	// 전체 레이드 중지는 장면을 남기고 보스를 제거한다. 실제
	// Debug 승인 뒤 NPC 생성이 늦으면 다시 스폰하지 않고 기다린다.
	if (!arena->Is_DebugGateApprovedForServerPlay(gateIndex) && !arena->Debug_ActivateGate(gateIndex, status))
	{
		m_strStatus = status;
		return false;
	}

	pending.iGateGeneration = arena->Get_DebugGateGeneration();
	m_PlayPreparation = std::move(pending);
	status = m_strStatus =
		"Preparing " + string(gateId) +
		" on the Server; playback waits for approved placement and the complete Effect/WORLD dependency closure.";

	return true;
}

// 모든 단계의 지속 시간을 더해 패턴 전체 길이를 밀리초로 계산한다.
uint32_t CKoukuSaydonBossTool::Pattern_DurationMs(const Client::CKoukuSaydonBossTool::PRODUCT_PATTERN& pattern)
{
	uint64_t total = 0u;

	for (const Client::CKoukuSaydonBossTool::PRODUCT_STAGE& stage : pattern.Stages)
	{
		total += stage.iDurationMs;
	}

	return total > (numeric_limits<uint32_t>::max)() ? (numeric_limits<uint32_t>::max)() : static_cast<uint32_t>(total);
}

void CKoukuSaydonBossTool::Update_PlayPreparation()
{
	auto& pending = *m_PlayPreparation;
	const auto& network = CNetworkManager::Get();

	auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const auto& service = CKoukuSaydonPatternTestService::Get();

	if (!arena || !network.Is_Connected() || network.Get_WorldInboundGeneration() != pending.iWorldGeneration)
	{
		Fail_PlayPreparation("the connected world changed.");
		return;
	}

	if (network.Get_GameplayRevisionState().ServerActiveRevision != pending.GameplayRevision ||
		service.Get_Snapshot().iRequestSequence != pending.iPreviousRequestSequence ||
		service.Get_Snapshot().Is_InFlight() || service.Get_FlowSnapshot().bActive)
	{
		Fail_PlayPreparation("another request or gameplay revision replaced this preparation.");
		return;
	}

	if (arena->Get_DebugGateGeneration() != pending.iGateGeneration)
	{
		Fail_PlayPreparation("another gate activation replaced this preparation.");
		return;
	}

	if (GetTickCount64() >= pending.iDeadlineMilliseconds)
	{
		Fail_PlayPreparation(
			pending.bPreparingResources
				? "the complete resource preparation exceeded 20 minutes; no Pattern was started. " + m_strStatus
				: "timed out waiting for the approved Gate and replicated boss. " + arena->Get_DebugGateStatus());
		return;
	}

	if (arena->Is_DebugGatePending())
	{
		return;
	}

	if (!arena->Is_DebugGateApprovedForServerPlay(pending.iGateIndex))
	{
		Fail_PlayPreparation("the Server gate approval was replaced. " + arena->Get_DebugGateStatus());
		return;
	}

	if (!std::all_of(
			pending.TargetPlacementIds.begin(),
			pending.TargetPlacementIds.end(),
			[arena](const auto& target)
			{
				return arena->Debug_FindArenaBoss(CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(target)) !=
					   nullptr;
			}))
	{
		return;
	}

	if (!pending.bPreparingResources)
	{
		pending.bPreparingResources = true;
		pending.iDeadlineMilliseconds = GetTickCount64() + 20u * 60u * 1000u;
	}

	bool resourcesReady = false;
	string preparationStatus;

	if (!arena->Debug_PrepareCompletePlayResources(
			pending.PatternIds,
			pending.BundleIds,
			pending.iSourceRevision,
			resourcesReady,
			preparationStatus,
			false,
			pending.Draft))
	{
		Fail_PlayPreparation(preparationStatus);
		return;
	}

	m_strStatus = std::move(preparationStatus);

	if (!resourcesReady)
	{
		return;
	}

	// 판단 1. 지연 제출을 위해 임시 객체에 따로 읽는다. 편집 초안을 다시
	// 로드하거나 최초 클릭에서 선택한 정확한 원본을 교체하지 않는다.
	CKoukuSaydonCompositionDocument saved;
	CKoukuSaydonBossTool published;
	string status;

	if (!pending.Draft)
	{
		if (!saved.Reload(status) || !published.Reload(status))
		{
			Fail_PlayPreparation("saved or published data could not be rechecked. " + status);
			return;
		}

		if (saved.Get_LastGood().iRevision != pending.iSourceRevision ||
			published.Get_SourceRevision() != pending.iSourceRevision)
		{
			Fail_PlayPreparation("the saved or published Composition changed. Start the updated Pattern explicitly.");
			return;
		}
	}

	auto submit = std::move(m_PlayPreparation->Submit);

	m_PlayPreparation.reset();
	(void)submit(status);
	m_strStatus = status;
}

// 준비 실패 원인을 남기고 진행 중인 재생 준비를 끝낸다.
void CKoukuSaydonBossTool::Fail_PlayPreparation(const string& reason)
{
	if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
	{
		arena->Debug_ResetCompletePlayPreparation();
	}

	m_PlayPreparation.reset();
	m_strStatus = "Server Play preparation stopped: " + reason;
}

// 보스 도구에서 현재 선택의 재생·정지 명령을 제공한다.
void CKoukuSaydonBossTool::Render_Play(const KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT& test)
{
	const bool exactLiveProduct = test.Is_Live(test.strLivePatternId, m_iSourceRevision);
	const bool flowActive = CKoukuSaydonPatternTestService::Get().Get_FlowSnapshot().bActive;

	const bool completeActive = m_CompletePlayActive && m_CompletePlayActive();

	// 판단 1. ‘Reload Published Patterns’에 선택 입력이 들어온 프레임에만 Reload을 호출한다.
	if (ImGui::Button("Reload Published Patterns"))
	{
		string status;
		(void)Reload(status);
	}

	ImGui::SameLine();
#ifdef _DEBUG
	if (const auto* arena = CLevel_KoukuSaydonArena::Get_Active(); arena && arena->Get_ActiveDebugGate() == 8u)
	{
		ImGui::Checkbox("Reuse Gate 3 attacks on Encore", &m_bReplayGate3OnEncore);
		ImGui::TextDisabled(
			"Select a saved Gate 3 attack and Play Isolated. Layout/mechanic sequences keep their Gate.");
	}
#endif
	const auto* selectedPattern = Find_SelectedPattern();
	const auto* selectedBundle = Find_SelectedBundle();
	const bool ready = selectedBundle ? selectedBundle->strLoadError.empty() && !selectedBundle->Members.empty()
									  : selectedPattern && selectedPattern->strLoadError.empty();

	ImGui::BeginDisabled(
		!m_bHasSavedComposition || !ready || test.Is_InFlight() || flowActive || completeActive ||
		Is_PlayPreparationPending());

	if (ImGui::Button(selectedBundle ? "Play Bundle" : "Play Isolated"))
	{
		(void)Play_Selected(m_strStatus);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(
		!m_bHasSavedComposition || m_PlayAllPatternIds.empty() || test.Is_InFlight() || flowActive || completeActive ||
		Is_PlayPreparationPending());

	if (ImGui::Button("Composition Play All"))
	{
		(void)Play_All(m_strStatus);
	}

	ImGui::EndDisabled();

	ImGui::SameLine();
	ImGui::TextDisabled("Server: %s", Describe_KoukuSaydonPatternTestState(test.eState));

	if (!test.strStatus.empty())
	{
		if (exactLiveProduct)
		{
			ImGui::TextColored(KoukuBossDisplay::LIVE_COLOR, "%s", test.strStatus.c_str());
		}
		else if (KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE == test.eState)
		{
			ImGui::TextWrapped(
				"This replay keeps its original Product revision. Stop Server Play, then start Complete Play to use the newly published revision.");
		}
		else
		{
			ImGui::TextWrapped("%s", test.strStatus.c_str());
		}
	}

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}

	if (m_bHasSavedComposition)
	{
		ImGui::TextDisabled("Product source revision: %u", m_iSourceRevision);
	}
}

// 선택할 수 있는 패턴 목록과 현재 선택 상태를 화면에 표시한다.
void CKoukuSaydonBossTool::Render_PatternList(string_view gateId, const KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT& test)
{
	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable(
			"##KoukuBossSplit",
			2,
			ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV,
			ImVec2(0.f, -1.f)))
	{
		ImGui::TableSetupColumn("Boss Patterns", ImGuiTableColumnFlags_WidthFixed, 300.f);
		ImGui::TableSetupColumn("Server Playback", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		(void)Render_PatternTree(gateId, m_iSelectedInventoryKind, m_strSelectedInventoryId);

		ImGui::TableSetColumnIndex(1);

		const PRODUCT_PATTERN* const selected = Find_SelectedPattern();
		const PRODUCT_BUNDLE* const bundle = Find_SelectedBundle();

		if (bundle)
		{
			ImGui::Text("%s", bundle->strDisplayName.c_str());

			if (!bundle->strLoadError.empty())
			{
				ImGui::TextWrapped("%s", bundle->strLoadError.c_str());
			}

			ImGui::TextDisabled("%s", bundle->strBundleId.c_str());

			for (const auto& member : bundle->Members)
			{
				ImGui::BulletText(
					"%s | %s | %u ms",
					member.strPatternId.c_str(),
					member.strTargetBossPlacementId.c_str(),
					member.iStartOffsetMs);
			}
		}
		else if (nullptr == selected)
		{
			ImGui::TextDisabled("Select a bundle or child Pattern. Parent folders organize the tree.");
		}
		else
		{
			ImGui::Text("%s", selected->strDisplayName.c_str());

			if (!selected->strLoadError.empty())
			{
				ImGui::TextWrapped("%s", selected->strLoadError.c_str());
			}

			ImGui::TextDisabled("%s", selected->strPatternId.c_str());
			ImGui::Text(
				"%zu stages / %.3f sec",
				selected->Stages.size(),
				static_cast<double>(Pattern_DurationMs(*selected)) / 1000.0);

			if (test.Is_Live(selected->strPatternId, m_iSourceRevision))
			{
				ImGui::TextColored(
					KoukuBossDisplay::LIVE_COLOR,
					"[Live] sequence %u / stage %u",
					test.iPatternSequence,
					test.iStageIndex + 1u);
			}

			ImGui::SeparatorText("Stages");

			for (size_t index = 0u; index < selected->Stages.size(); ++index)
			{
				const PRODUCT_STAGE& stage = selected->Stages[index];
				const bool liveStage =
					test.Is_Live(selected->strPatternId, m_iSourceRevision) && test.iStageIndex == index;

				if (liveStage)
				{
					ImGui::TextColored(KoukuBossDisplay::LIVE_COLOR, "[Live]");
				}
				else
				{
					ImGui::TextDisabled("%02zu", index + 1u);
				}

				ImGui::SameLine();
				ImGui::Text("%s  %s  %u ms", stage.strStageId.c_str(), stage.strStageKind.c_str(), stage.iDurationMs);
			}
		}

		ImGui::EndTable();
	}
}

// 선택한 stable ID와 인벤토리 종류에 따라 저장된 번들 또는 패턴 재생으로 전달한다.
bool CKoukuSaydonBossTool::Play_Selected(string& outStatus)
{
	const string stableId = m_strSelectedInventoryId;

	return m_iSelectedInventoryKind == 2 ? Play_SavedBundleById(stableId, outStatus)
										 : Play_SavedPatternById(stableId, outStatus);
}

// 호출 위치 · CKoukuSaydonBossTool::Play_PatternById
// 현재 로드된 패턴 정의에서 ID를 찾아 해당 보스의 재생 요청을 준비한다.
bool CKoukuSaydonBossTool::Play_LoadedPatternById(const string_view patternId, string& outStatus)
{
	const auto found = std::find_if(
		m_ProductPatterns.begin(),
		m_ProductPatterns.end(),
		[&](const auto& row)
		{
			return row.strPatternId == patternId;
		});
	const PRODUCT_PATTERN* const pattern = found == m_ProductPatterns.end() ? nullptr : &*found;

	// 판단 1. pattern의 멤버 strPatternId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pattern || !pattern->strLoadError.empty())
	{
		outStatus = m_strStatus =
			"Pattern '" + string(patternId) + "' is not ready in published revision " +
			std::to_string(m_iSourceRevision) + ". " +
			(pattern ? pattern->strLoadError : "Use Publish All Patterns in Composition to synchronize the tree.");
		return false;
	}

	m_iSelectedInventoryKind = 3;
	m_strSelectedInventoryId = pattern->strPatternId;

	const auto revision = CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision;
#ifdef _DEBUG
	const auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	const bool encoreReplay = m_bReplayGate3OnEncore && arena && arena->Get_ActiveDebugGate() == 8u &&
							  pattern->strGateId == "GATE3" && pattern->strActorProfileId == "MN_RPCT_05";
#else
	constexpr bool encoreReplay = false;
#endif
	if (encoreReplay)
	{
		const auto& document = m_FlowDocument.Get_LastGood();
		const auto source = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& row)
			{
				return row.strPatternId == patternId;
			});
		const bool hasScene = source != document.Patterns.end() &&
							  std::any_of(
								  source->PresentationOccurrences.begin(),
								  source->PresentationOccurrences.end(),
								  [&](const auto& cue)
								  {
									  const auto resource = std::find_if(
										  document.PresentationResources.begin(),
										  document.PresentationResources.end(),
										  [&](const auto& row)
										  {
											  return row.strResourceId == cue.strResourceId;
										  });

									  return resource != document.PresentationResources.end() &&
											 resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::CAMERA;
								  });

		if (source == document.Patterns.end() || !source->WorldOccurrences.empty() ||
			!source->SceneProfileOccurrences.empty() || !source->LogicOccurrences.empty() ||
			!source->SummonOccurrences.empty() || !source->PatternOccurrences.empty() || source->BossMotion || hasScene)
		{
			outStatus = m_strStatus =
				"This pattern owns a Gate 3 layout or mechanic. Disable Encore reuse to play it in Gate 3.";
			return false;
		}
	}

	const string id = pattern->strPatternId;
	const string target = encoreReplay ? "boss.koukusaydon.bingo.saydon" : pattern->strTargetBossPlacementId;
	const auto sourceRevision = m_iSourceRevision;
	const auto marioStage = CKoukuSaydonPatternTestService::Get().Get_MarioTestStage();

	const auto marioSeed = CKoukuSaydonPatternTestService::Get().Get_MarioTestSeed();

	return Prepare_ServerPlay(
		encoreReplay ? "BINGO" : pattern->strGateId,
		{target},
		{id},
		{},
		[id, target, revision, sourceRevision, marioStage, marioSeed](string& status)
		{
			auto& service = CKoukuSaydonPatternTestService::Get();
			service.Set_TargetBoss(target, CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(target));
			service.Set_MarioTest(marioStage, marioSeed);
			return service.Play_Selected(id, revision, sourceRevision, status);
		},
		outStatus);
}

// 호출 위치 · CKoukuSaydonBossTool::Play_SavedBundleById
// 현재 확보한 번들의 패턴·대상을 기준으로 서버 test 요청을 준비한다.
bool CKoukuSaydonBossTool::Play_LoadedBundleById(const string_view bundleId, string& status)
{
	const auto found = std::find_if(
		m_ProductBundles.begin(),
		m_ProductBundles.end(),
		[&](const auto& b)
		{
			return b.strBundleId == bundleId;
		});

	if (found == m_ProductBundles.end() || !found->strLoadError.empty() || found->Members.empty())
	{
		status = m_strStatus =
			"Bundle '" + string(bundleId) + "' is not ready in published revision " +
			std::to_string(m_iSourceRevision) + ". " +
			(found == m_ProductBundles.end() ? "Use Publish All Patterns in Composition to synchronize the tree."
											 : found->strLoadError);
		return false;
	}

	m_iSelectedInventoryKind = 2;
	m_strSelectedInventoryId = found->strBundleId;

	const string target = found->Members.front().strTargetBossPlacementId;
	const string id = found->strBundleId, gate = found->strGateId;
	vector<string> targets;

	// 판단 1. targets에 넣을 값은 found->Members의 각 항목에서 가져온다.
	for (const auto& member : found->Members)
	{
		targets.push_back(member.strTargetBossPlacementId);
	}

	const auto revision = CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision;

	const auto sourceRevision = m_iSourceRevision;

	return Prepare_ServerPlay(
		gate,
		std::move(targets),
		{},
		{id},
		[id, gate, target, revision, sourceRevision](string& output)
		{
			auto& service = CKoukuSaydonPatternTestService::Get();
			service.Set_TargetBoss(target, CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(target));
			return service.Play_Bundle(id, gate, revision, sourceRevision, output);
		},
		status);
}

// 호출 위치 · CKoukuSaydonBossTool::Play_PatternFlow
// 로드한 흐름 항목을 대상·패턴·번들 ID 목록으로 풀어 실행 순서를 준비한다.
bool CKoukuSaydonBossTool::Play_LoadedFlow(
	const string_view gateId,
	const vector<KOUKU_SAYDON_PATTERN_FLOW_ENTRY>& entries,
	string& status,
	const string_view loopStartEntryId)
{
	vector<string> targets, patternIds, bundleIds;

	// 판단 1. targets에 넣을 값은 entries의 각 항목에서 가져온다.
	for (const auto& entry : entries)
	{
		if (entry.strBundleId.empty())
		{
			targets.push_back(entry.strBossPlacementId);
			patternIds.push_back(entry.strPatternId);
		}
		else
		{
			bundleIds.push_back(entry.strBundleId);

			const auto bundle = std::find_if(
				m_ProductBundles.begin(),
				m_ProductBundles.end(),
				[&](const auto& item)
				{
					return item.strBundleId == entry.strBundleId;
				});

			// 판단 1-1. m_ProductBundles의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (bundle == m_ProductBundles.end())
			{
				status = m_strStatus = "The selected Flow bundle is unavailable.";
				return false;
			}

			// 판단 1-2. targets에 넣을 값은 bundle->Members의 각 항목에서 가져온다.
			for (const auto& member : bundle->Members)
			{
				targets.push_back(member.strTargetBossPlacementId);
			}
		}
	}

	const auto revision = CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision;

	const auto sourceRevision = m_iSourceRevision;

	return Prepare_ServerPlay(
		gateId,
		std::move(targets),
		std::move(patternIds),
		std::move(bundleIds),
		[gate = string(gateId), entries, revision, sourceRevision, loopStart = string(loopStartEntryId)](string& output)
		{
			return CKoukuSaydonPatternTestService::Get()
				.Play_Flow(gate, entries, revision, sourceRevision, output, loopStart);
		},
		status);
}

// 다시 읽은 목록에 존재하는 항목을 기준으로 선택 인덱스와 ID를 맞춘다.
void CKoukuSaydonBossTool::Normalize_Selection()
{
	if (Find_SelectedPattern() || Find_SelectedBundle() ||
		(m_iSelectedInventoryKind == 1 && std::any_of(
											  m_ProductFolders.begin(),
											  m_ProductFolders.end(),
											  [this](const auto& row)
											  {
												  return row.strFolderId == m_strSelectedInventoryId;
											  })))
	{
		return;
	}

	m_iSelectedInventoryKind = 0;
	m_strSelectedInventoryId.clear();
}

// 호출 위치 · CKoukuSaydonBossTool::Normalize_Selection
// m_ProductPatterns에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const Client::CKoukuSaydonBossTool::PRODUCT_PATTERN* CKoukuSaydonBossTool::Find_SelectedPattern() const
{
	if (m_iSelectedInventoryKind != 3)
	{
		return nullptr;
	}

	const auto found = std::find_if(
		m_ProductPatterns.begin(),
		m_ProductPatterns.end(),
		[this](const PRODUCT_PATTERN& pattern)
		{
			return pattern.strPatternId == m_strSelectedInventoryId;
		});

	return found == m_ProductPatterns.end() ? nullptr : &*found;
}

// 호출 위치 · CKoukuSaydonBossTool::Normalize_Selection
// m_ProductBundles에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const Client::CKoukuSaydonBossTool::PRODUCT_BUNDLE* CKoukuSaydonBossTool::Find_SelectedBundle() const
{
	if (m_iSelectedInventoryKind != 2)
	{
		return nullptr;
	}

	const auto found = std::find_if(
		m_ProductBundles.begin(),
		m_ProductBundles.end(),
		[this](const auto& row)
		{
			return row.strBundleId == m_strSelectedInventoryId;
		});

	return found == m_ProductBundles.end() ? nullptr : &*found;
}

// 패턴 흐름 문서를 다시 읽어 유효한 마지막 저장본을 초안으로 삼고 실패한 이유는 상태에 남긴다.
bool CKoukuSaydonBossTool::Load_PatternFlows(string& status)
{
	if (!m_FlowDocument.Reload(status))
	{
		m_strFlowLoadError = status;
		return false;
	}

	m_strFlowLoadError.clear();
	m_FlowDraft = m_FlowDocument.Get_LastGood().PatternFlows;
	m_bFlowDirty = false;
	m_strSelectedFlowEntryId.clear();
	status = "Loaded saved Pattern Flows.";

	return true;
}

// 편집한 패턴 흐름을 저작 문서에 저장하고 결과를 상태 메시지로 전달한다.
bool CKoukuSaydonBossTool::Save_PatternFlows(string& status)
{
	if (!m_FlowDocument.Has_LastGood())
	{
		status = "Load the Composition before saving Pattern Flow.";
		return false;
	}

	auto candidate = m_FlowDocument.Get_LastGood();
	candidate.PatternFlows = m_FlowDraft;

	// 판단 1. 마지막 정상 저장본을 기준으로 만든 후보만 원자적으로 저장한다. 실패하면 편집 중인 흐름을 저장 완료로
	// 표시하지 않는다.
	if (!m_FlowDocument.Save_Atomic(candidate, status))
	{
		return false;
	}

	m_FlowDraft = m_FlowDocument.Get_LastGood().PatternFlows;
	m_bFlowDirty = false;
	status = "Saved Pattern Flow. Play Pattern Flow previews the current order and HP conditions.";

	return true;
}

// 호출 위치 · CKoukuSaydonBossTool::Validate_PatternFlow
// 관문의 패턴 흐름을 준비하면서 저작 문서와 현재 패턴 목록의 revision을 대조한다.
bool CKoukuSaydonBossTool::Prepare_PatternFlow(
	const string_view gateId, KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, string& status)
{
	if (!Reload(status))
	{
		return false;
	}

	CKoukuSaydonCompositionDocument saved;

	if (!saved.Reload(status))
	{
		return false;
	}

	if (saved.Get_LastGood().iRevision != m_iSourceRevision)
	{
		status = m_strStatus =
			"Saved Pattern Flow and published Patterns differ. Publish Saved Patterns before Complete Play.";
		return false;
	}

	const auto& flows = saved.Get_LastGood().PatternFlows;
	const auto found = std::find_if(
		flows.begin(),
		flows.end(),
		[&](const auto& row)
		{
			return row.strGateId == gateId;
		});

	if (found == flows.end() || found->Entries.empty())
	{
		status = m_strStatus =
			"This Gate has no saved Pattern Flow. Add Pattern or Bundle rows in Boss Tool > Pattern Flow and Save Pattern Flow.";
		return false;
	}

	if (gateId == "BINGO")
	{
		if (!CKoukuSaydonCompositionDocument::Validate_BingoSpecialPatternTarget(
				saved.Get_LastGood(),
				found->strBingoSpecialPatternId,
				status))
		{
			m_strStatus = status;
			return false;
		}

		for (const auto& entry : found->Entries)
		{
			const bool direct = entry.strKind == "PATTERN" && entry.strTargetId == found->strBingoSpecialPatternId;
			const auto bundle = std::find_if(
				saved.Get_LastGood().Bundles.begin(),
				saved.Get_LastGood().Bundles.end(),
				[&](const auto& row)
				{
					return entry.strKind == "BUNDLE" && row.strBundleId == entry.strTargetId;
				});

			// 판단 1. .Bundles의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (direct || (bundle != saved.Get_LastGood().Bundles.end() &&
						   std::any_of(
							   bundle->Members.begin(),
							   bundle->Members.end(),
							   [&](const auto& row)
							   {
								   return row.strPatternId == found->strBingoSpecialPatternId;
							   })))
			{
				status = m_strStatus = "Bingo special cannot also be a normal Flow row or Bundle member.";
				return false;
			}
		}

		const auto special = std::find_if(
			m_ProductPatterns.begin(),
			m_ProductPatterns.end(),
			[&](const auto& row)
			{
				return row.strPatternId == found->strBingoSpecialPatternId;
			});

		if (special == m_ProductPatterns.end() || !special->strLoadError.empty())
		{
			status = m_strStatus = "The selected Bingo special Parent is not published.";
			return false;
		}
	}

	for (const auto& entry : found->Entries)
	{
		string error;
		const auto name = Describe_FlowEntry(entry, gateId, error);

		if (!error.empty())
		{
			status = m_strStatus = "Pattern Flow '" + name + "': " + error;
			return false;
		}
	}

	flow = *found;
	status = "Saved Pattern Flow is ready.";

	return true;
}

// 호출 위치 · CKoukuSaydonBossTool::Render_Document
void CKoukuSaydonBossTool::Render_PatternFlowEditor(const string_view gateId)
{
	if (!m_FlowDocument.Has_LastGood())
	{
		// 판단 1. ‘Load Pattern Flow’에 선택 입력이 들어온 프레임에만 Load_PatternFlows을 호출한다.
		if (ImGui::Button("Load Pattern Flow"))
		{
			(void)Load_PatternFlows(m_strStatus);
		}

		ImGui::TextWrapped("Pattern Flow could not be loaded. The previous saved Composition is preserved.");
		return;
	}

	if (ImGui::Button("Load Pattern Flow"))
	{
		if (m_bFlowDirty)
		{
			ImGui::OpenPopup("Discard Pattern Flow edits?");
		}
		else
		{
			(void)Load_PatternFlows(m_strStatus);
		}
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_bFlowDirty);

	if (ImGui::Button("Save Pattern Flow"))
	{
		(void)Save_PatternFlows(m_strStatus);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(m_bFlowDirty);

	if (ImGui::Button("Publish Saved Patterns"))
	{
		(void)Request_PublishSavedPatterns(m_strStatus);
	}

	ImGui::EndDisabled();
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (ImGui::BeginPopupModal("Discard Pattern Flow edits?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("Load replaces unsaved Pattern Flow edits for every Gate.");

		if (ImGui::Button("Discard and Load"))
		{
			(void)Load_PatternFlows(m_strStatus);
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Keep Editing"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	ImGui::TextDisabled(
		"%s | Source revision %u | Published revision %u",
		m_bFlowDirty ? "Unsaved Flow" : "Saved Flow",
		m_FlowDocument.Get_LastGood().iRevision,
		m_iSourceRevision);
	ImGui::TextWrapped(
		"Choose the battle order for this Gate. A Bundle plays every member together; the next row waits for Server completion.");
	auto& service = CKoukuSaydonPatternTestService::Get();

	const auto& run = service.Get_FlowSnapshot();
	const bool completeActive = m_CompletePlayActive && m_CompletePlayActive();
	const auto* draft = Find_DraftFlow(gateId);
	ImGui::BeginDisabled(
		!draft || draft->Entries.empty() || completeActive || service.Get_Snapshot().Is_InFlight() || run.bActive ||
		Is_PlayPreparationPending() || !m_PatternFlowPreviewAdmission);

	if (ImGui::Button("Play Pattern Flow"))
	{
		(void)Play_DraftPatternFlow(gateId, m_strStatus);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(
		!completeActive && !run.bActive && !service.Get_Snapshot().Is_InFlight() && !Is_PlayPreparationPending());

	if (ImGui::Button("Stop Pattern Flow"))
	{
		if (completeActive && m_CompletePlayStop)
		{
			m_CompletePlayStop();
			m_strStatus = "Stop requested for Pattern Flow. The Server reply determines completion.";
		}
		else if (!Cancel_PlayPreparation(m_strStatus))
		{
			(void)service.Stop(m_strStatus);
		}
	}

	ImGui::EndDisabled();

	const string completeStatus = m_CompletePlayStatus ? m_CompletePlayStatus() : string{};

	if (!completeStatus.empty())
	{
		ImGui::TextWrapped("%s", completeStatus.c_str());
	}

	if (run.bActive && !run.strStatus.empty())
	{
		ImGui::TextWrapped("%s", run.strStatus.c_str());
	}

	ImGui::Separator();

	if (ImGui::Button("Add From All Patterns..."))
	{
		ImGui::OpenPopup("Add From All Patterns");
	}

	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (ImGui::BeginPopup("Add From All Patterns"))
	{
		const char* kinds[] = {"Pattern", "Bundle"};
		ImGui::SetNextItemWidth(180.f);
		ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
		ImGui::Combo("Type", &m_iFlowAddKind, kinds, 2);
		ImGui::TextDisabled(
			"%.*s | Click an available row to append it.",
			static_cast<int>(gateId.size()),
			gateId.data());
		ImGui::BeginChild("##FlowAvailableRows", ImVec2(530.f, 350.f), ImGuiChildFlags_Borders);

		const auto append = [&](const string& targetId, const char* kind)
		{
			auto* flow = Find_DraftFlow(gateId);

			if (!flow)
			{
				KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW created;
				created.strFlowId = "flow." + string(gateId);
				created.strGateId = gateId;
				created.strDisplayName = string(gateId) + " Pattern Flow";
				m_FlowDraft.push_back(std::move(created));
				flow = &m_FlowDraft.back();
			}

			if (flow->Entries.size() >= 256u)
			{
				m_strStatus = "Pattern Flow supports at most 256 rows.";
				return;
			}

			uint32_t ordinal = 1u;
			string entryId;

			do
			{
				entryId = flow->strFlowId + ".entry." + std::to_string(ordinal++);
			} while (std::any_of(
				flow->Entries.begin(),
				flow->Entries.end(),
				[&](const auto& row)
				{
					return row.strEntryId == entryId;
				}));

			KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY entry;
			entry.strEntryId = entryId;
			entry.strKind = kind;
			entry.strTargetId = targetId;
			flow->Entries.push_back(std::move(entry));
			m_strSelectedFlowEntryId = entryId;
			m_bFlowDirty = true;
			m_strStatus = "Appended " + targetId + ". Save Pattern Flow keeps this order.";
		};

		if (m_iFlowAddKind == 0)
		{
			for (const auto& pattern : m_ProductPatterns)
			{
				// 판단 2. 이번 순회의 ID 기준은 gateId이다. pattern.strGateId 값이 다르면 이 항목을 건너뛴다.
				if (pattern.strGateId != gateId)
				{
					continue;
				}

				const bool ready = pattern.strLoadError.empty() && !pattern.Stages.empty();
				ImGui::BeginDisabled(!ready);

				if (ImGui::Selectable(
						(pattern.strDisplayName + (ready ? "" : " [Unavailable]") + "##add." + pattern.strPatternId)
							.c_str()))
				{
					append(pattern.strPatternId, "PATTERN");
				}

				ImGui::EndDisabled();

				// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("%s\n%s", pattern.strPatternId.c_str(), pattern.strLoadError.c_str());
				}
			}
		}
		else
		{
			for (const auto& bundle : m_ProductBundles)
			{
				if (bundle.strGateId != gateId)
				{
					continue;
				}

				const bool ready = bundle.strLoadError.empty() && !bundle.Members.empty();
				ImGui::BeginDisabled(!ready);

				if (ImGui::Selectable((bundle.strDisplayName + " [" + std::to_string(bundle.Members.size()) +
									   " actors]" + (ready ? "" : " [Unavailable]") + "##add." + bundle.strBundleId)
										  .c_str()))
				{
					append(bundle.strBundleId, "BUNDLE");
				}

				ImGui::EndDisabled();

				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("%s\n%s", bundle.strBundleId.c_str(), bundle.strLoadError.c_str());
				}
			}
		}

		ImGui::EndChild();

		if (ImGui::Button("Close"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	auto* flow = Find_DraftFlow(gateId);

	if (!flow || flow->Entries.empty())
	{
		ImGui::TextWrapped("The Flow is empty. Add only the Patterns and Bundles used in this Gate's battle.");
		return;
	}

	if (gateId == "BINGO")
	{
		ImGui::TextWrapped(
			"Normal rows run in order. Every third bomb interrupts the current row with the special Parent. Afterwards, that row restarts from its beginning.");

		const auto& source = m_FlowDocument.Get_LastGood();
		const auto selectedSpecial = std::find_if(
			source.Patterns.begin(),
			source.Patterns.end(),
			[&](const auto& row)
			{
				return row.strPatternId == flow->strBingoSpecialPatternId;
			});
		const string label =
			selectedSpecial == source.Patterns.end() ? "Select special Parent" : selectedSpecial->strDisplayName;

		ImGui::SetNextItemWidth(330.f);
		ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

		if (ImGui::BeginCombo("Bingo special Parent", label.c_str()))
		{
			if (ImGui::Selectable("Unassigned (draft)", flow->strBingoSpecialPatternId.empty()))
			{
				flow->strBingoSpecialPatternId.clear();
				m_bFlowDirty = true;
			}

			for (const auto& candidate : source.Patterns)
			{
				string error;

				if (!CKoukuSaydonCompositionDocument::Validate_BingoSpecialPatternTarget(
						source,
						candidate.strPatternId,
						error))
				{
					continue;
				}

				if (ImGui::Selectable(
						(candidate.strDisplayName + "##special." + candidate.strPatternId).c_str(),
						flow->strBingoSpecialPatternId == candidate.strPatternId))
				{
					flow->strBingoSpecialPatternId = candidate.strPatternId;
					m_bFlowDirty = true;
				}
			}

			ImGui::EndCombo();
		}

		string error;

		if (!CKoukuSaydonCompositionDocument::Validate_BingoSpecialPatternTarget(
				source,
				flow->strBingoSpecialPatternId,
				error))
		{
			ImGui::TextWrapped(
				"Save keeps this draft; Publish and Complete Play require a valid special Parent. %s",
				error.c_str());
		}
	}

	ImGui::Text("%zu rows", flow->Entries.size());

	const auto selected = std::find_if(
		flow->Entries.begin(),
		flow->Entries.end(),
		[&](const auto& entry)
		{
			return entry.strEntryId == m_strSelectedFlowEntryId;
		});
	const size_t index = static_cast<size_t>(selected - flow->Entries.begin());
	const bool hasSelection = index < flow->Entries.size();

	if (ImGui::CollapsingHeader("Flow Groups / HP Repeats"))
	{
		ImGui::TextWrapped(
			"Groups reference the saved rows below. HP repeats run through Server Complete Play and wait for the selected completion boundary.");
		ImGui::BeginDisabled(!hasSelection || flow->EntryGroups.size() >= 64u);

		if (ImGui::Button("Group Selected Row"))
		{
			KOUKU_SAYDON_COMPOSITION_FLOW_GROUP group;
			uint32_t ordinal = 1u;

			do
			{
				group.strGroupId = flow->strFlowId + ".group." + std::to_string(ordinal++);
			} while (std::any_of(
				flow->EntryGroups.begin(),
				flow->EntryGroups.end(),
				[&](const auto& row)
				{
					return row.strGroupId == group.strGroupId;
				}));

			group.strDisplayName = "Pattern Group";
			group.strStartEntryId = group.strEndEntryId = flow->Entries[index].strEntryId;
			flow->EntryGroups.push_back(std::move(group));
			m_bFlowDirty = true;
		}

		ImGui::EndDisabled();

		for (size_t groupIndex = 0u; groupIndex < flow->EntryGroups.size();)
		{
			auto& group = flow->EntryGroups[groupIndex];
			ImGui::PushID(group.strGroupId.c_str());
			bool remove = false;

			if (ImGui::TreeNodeEx(group.strDisplayName.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
			{
				char name[512]{};
				std::copy_n(
					group.strDisplayName.begin(),
					(std::min)(group.strDisplayName.size(), sizeof(name) - 1u),
					name);

				if (ImGui::InputText("Name", name, sizeof(name)))
				{
					group.strDisplayName = name;
					m_bFlowDirty = true;
				}

				const auto chooseEntry = [&](const char* label, string& selectedId)
				{
					ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

					if (!ImGui::BeginCombo(label, selectedId.c_str()))
					{
						return;
					}

					for (const auto& entry : flow->Entries)
					{
						string error;
						const auto title = Describe_FlowEntry(entry, gateId, error) + "##" + entry.strEntryId;

						if (ImGui::Selectable(title.c_str(), entry.strEntryId == selectedId))
						{
							selectedId = entry.strEntryId;
							m_bFlowDirty = true;
						}
					}

					ImGui::EndCombo();
				};

				chooseEntry("First row", group.strStartEntryId);
				chooseEntry("Last row", group.strEndEntryId);
				bool repeat = group.RepeatUntilHealthBars.has_value();

				if (ImGui::Checkbox("Repeat until HP bars", &repeat))
				{
					group.RepeatUntilHealthBars = repeat ? optional<uint32_t>(0u) : nullopt;
					group.bTransitionAtGroupEnd = false;
					m_bFlowDirty = true;
				}

				if (repeat)
				{
					int bars = static_cast<int>(*group.RepeatUntilHealthBars);

					if (ImGui::InputInt("HP bars", &bars))
					{
						group.RepeatUntilHealthBars = static_cast<uint32_t>((std::clamp)(bars, 0, 1000));
						m_bFlowDirty = true;
					}

					if (ImGui::Checkbox("Finish entire group before transition", &group.bTransitionAtGroupEnd))
					{
						m_bFlowDirty = true;
					}
				}

				remove = ImGui::Button("Remove Group");
				ImGui::TreePop();
			}

			ImGui::PopID();

			if (remove)
			{
				flow->EntryGroups.erase(flow->EntryGroups.begin() + groupIndex);
				m_bFlowDirty = true;
			}
			else
			{
				++groupIndex;
			}
		}

		// 구간을 화면에 보이는 항목 순서대로 저장한다. 겹치는 범위와 뒤집힌 시작·끝은 검증에서 거절한다.
		std::stable_sort(
			flow->EntryGroups.begin(),
			flow->EntryGroups.end(),
			[&](const auto& a, const auto& b)
			{
				const auto position = [&](const auto& id)
				{
					return std::find_if(
						flow->Entries.begin(),
						flow->Entries.end(),
						[&](const auto& row)
						{
							return row.strEntryId == id;
						});
				};

				return position(a.strStartEntryId) < position(b.strStartEntryId);
			});
	}

	ImGui::BeginDisabled(!hasSelection || index == 0u);

	if (ImGui::Button("Up"))
	{
		std::swap(flow->Entries[index], flow->Entries[index - 1u]);
		m_bFlowDirty = true;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!hasSelection || index + 1u >= flow->Entries.size());

	if (ImGui::Button("Down"))
	{
		std::swap(flow->Entries[index], flow->Entries[index + 1u]);
		m_bFlowDirty = true;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!hasSelection);

	if (ImGui::Button("Remove"))
	{
		if (flow->strLoopStartEntryId == flow->Entries[index].strEntryId)
		{
			flow->strLoopStartEntryId.clear();
		}

		flow->Entries.erase(flow->Entries.begin() + index);
		m_strSelectedFlowEntryId.clear();
		m_bFlowDirty = true;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!hasSelection || m_strSelectedFlowEntryId.empty());

	if (ImGui::Button("Repeat From Selected"))
	{
		flow->strLoopStartEntryId = m_strSelectedFlowEntryId;
		m_bFlowDirty = true;
	}

	ImGui::EndDisabled();

	if (!flow->strLoopStartEntryId.empty())
	{
		ImGui::SameLine();

		if (ImGui::Button("Clear Repeat"))
		{
			flow->strLoopStartEntryId.clear();
			m_bFlowDirty = true;
		}
	}

	// 판단 4. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable(
			"##KoukuPatternFlowRows",
			4,
			ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY,
			ImVec2(0.f, (std::max)(140.f, ImGui::GetContentRegionAvail().y))))
	{
		ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 34.f);
		ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 68.f);
		ImGui::TableSetupColumn("Pattern / Bundle", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Wait after (ms)", ImGuiTableColumnFlags_WidthFixed, 115.f);
		ImGui::TableHeadersRow();

		for (size_t i = 0u; i < flow->Entries.size(); ++i)
		{
			auto& entry = flow->Entries[i];
			string error;
			const auto name = Describe_FlowEntry(entry, gateId, error);
			ImGui::PushID(entry.strEntryId.c_str());
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::Text("%02zu", i + 1u);
			ImGui::TableSetColumnIndex(1);
			ImGui::TextUnformatted(entry.strKind.c_str());
			ImGui::TableSetColumnIndex(2);

			if (ImGui::Selectable(
					(name + (entry.strEntryId == flow->strLoopStartEntryId ? " [Repeat Start]" : "") +
					 (error.empty() ? "" : " [Unavailable]"))
						.c_str(),
					m_strSelectedFlowEntryId == entry.strEntryId))
			{
				m_strSelectedFlowEntryId = entry.strEntryId;
			}

			// 판단 4-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s\n%s", entry.strTargetId.c_str(), error.c_str());
			}

			ImGui::TableSetColumnIndex(3);
			int wait = static_cast<int>(entry.iWaitAfterMs);
			ImGui::SetNextItemWidth(-1.f);

			if (ImGui::InputInt("##wait", &wait, 0, 0))
			{
				entry.iWaitAfterMs = static_cast<uint32_t>((std::clamp)(wait, 0, 600000));
				m_bFlowDirty = true;
			}

			ImGui::PopID();
		}

		ImGui::EndTable();
	}
}

// Pattern Flow 탭에서 기존 stable target을 고르고 같은 Flow draft를 편집한다.
// Save는 원본 저장, Play는 현재 사본을 기존 raid admission으로 전달하는 별도 동작이다.
// 호출 위치 · CKoukuSaydonBossTool::Render
void CKoukuSaydonBossTool::Render_BattlePatterns(const string_view gateId)
{
	ImGui::PushID("KoukuBattlePatterns");

	if (!m_FlowDocument.Has_LastGood())
	{
		// 판단 1. ‘Load Saved Patterns’에 선택 입력이 들어온 프레임에만 Load_PatternFlows을 호출한다.
		if (ImGui::Button("Load Saved Patterns"))
		{
			(void)Load_PatternFlows(m_strStatus);
		}

		ImGui::TextWrapped("Load the saved Composition before editing battle patterns.");
		ImGui::PopID();
		return;
	}

	if (ImGui::Button("Reload Saved"))
	{
		if (m_bFlowDirty)
		{
			ImGui::OpenPopup("Discard battle edits?");
		}
		else
		{
			(void)Load_PatternFlows(m_strStatus);
		}
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_bFlowDirty);

	if (ImGui::Button("Save"))
	{
		(void)Save_PatternFlows(m_strStatus);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(m_bFlowDirty);

	if (ImGui::Button("Publish"))
	{
		(void)Request_PublishSavedPatterns(m_strStatus);
	}

	ImGui::EndDisabled();
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (ImGui::BeginPopupModal("Discard battle edits?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("Reload replaces unsaved Flow edits for every Gate.");

		if (ImGui::Button("Discard and Reload"))
		{
			(void)Load_PatternFlows(m_strStatus);
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Keep Editing"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	auto& service = CKoukuSaydonPatternTestService::Get();

	const bool completeActive = m_CompletePlayActive && m_CompletePlayActive();
	const bool playbackActive = service.Get_FlowSnapshot().bActive || service.Get_Snapshot().Is_InFlight();
	const auto* draft = Find_DraftFlow(gateId);
	ImGui::BeginDisabled(
		!draft || draft->Entries.empty() || completeActive || playbackActive || Is_PlayPreparationPending() ||
		!m_PatternFlowPreviewAdmission);

	if (ImGui::Button("Play Pattern Flow"))
	{
		(void)Play_DraftPatternFlow(gateId, m_strStatus);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!completeActive && !playbackActive && !Is_PlayPreparationPending());

	if (ImGui::Button("Stop Pattern Flow"))
	{
		if (completeActive && m_CompletePlayStop)
		{
			m_CompletePlayStop();
			m_strStatus = "Stop requested for Complete Play. The Server reply determines completion.";
		}
		else if (!Cancel_PlayPreparation(m_strStatus))
		{
			(void)service.Stop(m_strStatus);
		}
	}

	ImGui::EndDisabled();

	// 접힌 구간 안의 편집 버튼과 별개로 같은 추가 popup을 탭 위에서도 열 수 있게 한다.
	const bool addPatternRequested = ImGui::Button("Add Pattern");
	ImGui::TextDisabled(
		"%s | Saved %u / Published %u",
		m_bFlowDirty ? "Unsaved edits" : "Saved",
		m_FlowDocument.Get_LastGood().iRevision,
		m_iSourceRevision);
	ImGui::TextWrapped(
		"Play Pattern Flow skips the selected battle entrance cinematic and previews the current order and HP conditions without saving or publishing. Pattern animations and effects remain active. Repeats advance after actual boss HP reaches the threshold and the current completion boundary finishes.");

	if (gateId == "BINGO")
	{
		ImGui::TextWrapped(
			"Bingo keeps its bomb/special Parent and Repeat Start settings in Ordered Route. HP repeats are not added here.");
	}

	// 새 Flow는 MainApp raid owner가 진행하므로 중지·거절 후에도 그 최종 상태를 표시한다.
	const string completeStatus = m_CompletePlayStatus ? m_CompletePlayStatus() : string{};

	if (!completeStatus.empty())
	{
		ImGui::TextWrapped("%s", completeStatus.c_str());
	}

	if (service.Get_FlowSnapshot().bActive && !service.Get_FlowSnapshot().strStatus.empty())
	{
		ImGui::TextWrapped("%s", service.Get_FlowSnapshot().strStatus.c_str());
	}

	auto* flow = Find_DraftFlow(gateId);
	vector<KOUKU_BATTLE_SECTION> sections;
	string error;

	if (flow && !Read_BattleSections(*flow, sections, error))
	{
		ImGui::TextWrapped("%s", error.c_str());
		ImGui::PopID();
		return;
	}

	// 빙고의 legacy 반복 시작은 기존 entry ID를 표시 경계로만 읽는다.
	// Opening/Repeating 제목을 위해 EntryGroups를 만들거나 저장 순서를 바꾸지 않는다.
	size_t bingoLoopIndex = flow ? flow->Entries.size() : 0u;

	if (flow && gateId == "BINGO" && !flow->strLoopStartEntryId.empty())
	{
		const auto loop = std::find_if(
			flow->Entries.begin(),
			flow->Entries.end(),
			[&](const auto& entry)
			{
				return entry.strEntryId == flow->strLoopStartEntryId;
			});

		bingoLoopIndex = static_cast<size_t>(loop - flow->Entries.begin());
	}

	const bool legacyBingoLoop = flow && bingoLoopIndex < flow->Entries.size();
	const auto commit = [&](const vector<KOUKU_BATTLE_SECTION>& edited)
	{
		// 판단 2. flow의 멤버 Entries에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!flow)
		{
			return false;
		}

		if (!Write_BattleSections(*flow, edited, m_strStatus))
		{
			return false;
		}

		// 판단 3. 삭제가 실제 반영된 뒤만 선택을 해제한다. 순서 변경은 같은 entry ID를 계속 선택한다.
		if (!m_strSelectedFlowEntryId.empty() && std::none_of(
													 flow->Entries.begin(),
													 flow->Entries.end(),
													 [&](const auto& entry)
													 {
														 return entry.strEntryId == m_strSelectedFlowEntryId;
													 }))
		{
			m_strSelectedFlowEntryId.clear();
		}

		m_bFlowDirty = true;
		m_strStatus = "Pattern Flow updated. Play Pattern Flow uses these edits; Save keeps them for later.";
		return true;
	};
	const auto openAppend = [&](const string& sectionId, bool repeat, bool newSection)
	{
		m_strBattleAppendSectionId = sectionId;
		m_bBattleAppendRepeat = repeat;
		m_bBattleAppendNewSection = newSection;
		ImGui::OpenPopup("Append Saved Pattern");
	};

	if (addPatternRequested)
	{
		auto target = std::find_if(
			sections.begin(),
			sections.end(),
			[&](const auto& section)
			{
				return std::any_of(
					section.Entries.begin(),
					section.Entries.end(),
					[&](const auto& entry)
					{
						return entry.strEntryId == m_strSelectedFlowEntryId;
					});
			});

		if (target == sections.end())
		{
			target = std::find_if(
				sections.begin(),
				sections.end(),
				[&](const auto& section)
				{
					return section.Id() == m_strBattleAppendSectionId;
				});
		}

		// 판단 4. sections의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 target에 sections.begin() 값을 저장한다.
		if (target == sections.end())
		{
			target = sections.begin();
		}

		if (target == sections.end())
		{
			openAppend({}, gateId != "BINGO", true);
		}
		else
		{
			openAppend(target->Id(), target->Group && target->Group->RepeatUntilHealthBars.has_value(), false);
		}
	}

	ImGui::Separator();
	ImGui::BeginDisabled(gateId == "BINGO" || (flow && !flow->strLoopStartEntryId.empty()));

	if (ImGui::Button("Add Repeat Section"))
	{
		openAppend({}, true, true);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Add Mechanic Section"))
	{
		openAppend({}, false, true);
	}

	if (legacyBingoLoop)
	{
		ImGui::TextDisabled(
			"Opening runs once; Repeating loops from Repeat Start. The Bingo special Parent remains separate.");
	}
	else
	{
		ImGui::TextDisabled("Mechanics run once after the preceding section. HP 0 repeats until boss defeat.");

		if (flow && !flow->strLoopStartEntryId.empty())
		{
			ImGui::TextDisabled(
				"Legacy Repeat Start is preserved. Clear it in Ordered Route before adding HP repeats.");
		}
	}

	// Popup은 열 때의 index가 아니라 stable 구간 ID를 다시 찾는다. 상세 탭 편집이나
	// Reload로 대상이 사라졌다면 append를 거절하고 현재 draft를 유지한다.
	// 목록과 중첩 Combo도 main viewport에 남겨 게임 캡처에서 빠지지 않게 한다.
	ImGui::SetNextWindowSizeConstraints(
		ImVec2(0.f, 0.f),
		ImVec2(
			(std::max)(1.f, ImGui::GetMainViewport()->WorkSize.x - 32.f),
			(std::max)(1.f, ImGui::GetMainViewport()->WorkSize.y - 32.f)));
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (ImGui::BeginPopup("Append Saved Pattern"))
	{
		if (!m_bBattleAppendNewSection)
		{
			const auto sectionLabel = [](const KOUKU_BATTLE_SECTION& section, const size_t index)
			{
				const bool repeat = section.Group && section.Group->RepeatUntilHealthBars.has_value();

				return std::to_string(index + 1u) + (repeat ? ". Normal repeat" : ". Once / HP mechanic");
			};
			const auto selected = std::find_if(
				sections.begin(),
				sections.end(),
				[&](const auto& section)
				{
					return section.Id() == m_strBattleAppendSectionId;
				});
			const string selectedLabel =
				selected == sections.end() ? "Select section"
										   : sectionLabel(*selected, static_cast<size_t>(selected - sections.begin()));

			ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

			if (ImGui::BeginCombo("Target section", selectedLabel.c_str()))
			{
				for (size_t index = 0u; index < sections.size(); ++index)
				{
					const auto& section = sections[index];
					const string option = sectionLabel(section, index) + "##" + section.Id();

					if (ImGui::Selectable(option.c_str(), section.Id() == m_strBattleAppendSectionId))
					{
						m_strBattleAppendSectionId = section.Id();
						m_bBattleAppendRepeat = section.Group && section.Group->RepeatUntilHealthBars.has_value();
					}
				}

				ImGui::EndCombo();
			}
		}
		else
		{
			ImGui::TextUnformatted(m_bBattleAppendRepeat ? "New repeat section" : "New mechanic section");
		}

		const char* kinds[] = {"Pattern", "Bundle"};
		ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
		ImGui::Combo("Type", &m_iBattleAppendKind, kinds, 2);
		ImGui::TextDisabled("%.*s: click a saved target to append", static_cast<int>(gateId.size()), gateId.data());

		// 작은 게임 화면에서도 추가 목록을 스크롤할 수 있게 고정 child 크기를 제한한다.
		const ImVec2 listSize(
			(std::min)(570.f, (std::max)(1.f, ImGui::GetMainViewport()->WorkSize.x - 64.f)),
			(std::min)(300.f, (std::max)(1.f, ImGui::GetMainViewport()->WorkSize.y - 200.f)));

		ImGui::BeginChild("SavedTargets", listSize, ImGuiChildFlags_Borders);

		const auto append = [&](const string& targetId, const char* kind)
		{
			auto candidate = flow ? *flow : KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW{};

			if (!flow)
			{
				candidate.strFlowId = "flow." + string(gateId);
				candidate.strGateId = gateId;
				candidate.strDisplayName = string(gateId) + " Battle Patterns";
			}

			auto edited = sections;
			const auto nextId = [&](const string& prefix, bool group)
			{
				uint32_t ordinal = 1u;
				string id;

				do
				{
					id = candidate.strFlowId + prefix + std::to_string(ordinal++);
				} while (group ? std::any_of(
									 candidate.EntryGroups.begin(),
									 candidate.EntryGroups.end(),
									 [&](const auto& row)
									 {
										 return row.strGroupId == id;
									 })
							   : std::any_of(
									 candidate.Entries.begin(),
									 candidate.Entries.end(),
									 [&](const auto& row)
									 {
										 return row.strEntryId == id;
									 }));

				return id;
			};
			size_t destination = edited.size();

			if (m_bBattleAppendNewSection)
			{
				KOUKU_BATTLE_SECTION section;
				KOUKU_SAYDON_COMPOSITION_FLOW_GROUP group;
				group.strGroupId = nextId(".battle.group.", true);
				group.strDisplayName = m_bBattleAppendRepeat ? "Normal repeat" : "HP mechanic";

				if (m_bBattleAppendRepeat)
				{
					group.RepeatUntilHealthBars = 0u;
				}

				section.Group = std::move(group);
				edited.push_back(std::move(section));
			}
			else
			{
				const auto found = std::find_if(
					edited.begin(),
					edited.end(),
					[&](const auto& section)
					{
						return section.Id() == m_strBattleAppendSectionId;
					});

				if (found == edited.end())
				{
					m_strStatus = "The selected section changed. Reopen Append for the current section.";
					return;
				}

				destination = static_cast<size_t>(found - edited.begin());
			}

			KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY entry;
			entry.strEntryId = nextId(".battle.entry.", false);
			entry.strKind = kind;
			entry.strTargetId = targetId;
			edited[destination].Entries.push_back(std::move(entry));

			if (!Write_BattleSections(candidate, edited, m_strStatus))
			{
				return;
			}

			if (flow)
			{
				*flow = std::move(candidate);
			}
			else
			{
				m_FlowDraft.push_back(std::move(candidate));
			}

			m_bFlowDirty = true;
			m_strStatus = "Appended target. Play Pattern Flow uses this order; Save keeps it for later.";
			ImGui::CloseCurrentPopup();
		};
		const auto& source = m_FlowDocument.Get_LastGood();

		if (m_iBattleAppendKind == 0)
		{
			for (const auto& pattern : source.Patterns)
			{
				// 판단 5. 이번 순회의 ID 기준은 gateId이다. pattern.strGateId 값이 다르면 이 항목을 건너뛴다.
				if (pattern.strGateId != gateId)
				{
					continue;
				}

				ImGui::BeginDisabled(!pattern.strLoadError.empty());

				if (ImGui::Selectable((pattern.strDisplayName + "##" + pattern.strPatternId).c_str()))
				{
					append(pattern.strPatternId, "PATTERN");
				}

				ImGui::EndDisabled();

				// 판단 6. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("%s\n%s", pattern.strPatternId.c_str(), pattern.strLoadError.c_str());
				}
			}
		}
		else
		{
			for (const auto& bundle : source.Bundles)
			{
				if (bundle.strGateId != gateId)
				{
					continue;
				}

				ImGui::BeginDisabled(!bundle.strLoadError.empty());

				if (ImGui::Selectable((bundle.strDisplayName + "##" + bundle.strBundleId).c_str()))
				{
					append(bundle.strBundleId, "BUNDLE");
				}

				ImGui::EndDisabled();
			}
		}

		ImGui::EndChild();
		ImGui::EndPopup();
	}

	// 각 구간은 값 사본으로 그린다. 한 조작 뒤 다음 프레임에 다시 읽어 vector 재배치로
	// UI의 참조·index가 오래된 행을 가리키지 않게 한다. row ID와 wait는 변경하지 않는다.
	bool editedThisFrame = false;

	for (size_t sectionIndex = 0u; sectionIndex < sections.size() && !editedThisFrame; ++sectionIndex)
	{
		auto& section = sections[sectionIndex];
		ImGui::PushID(section.Id().c_str());

		const bool repeat = section.Group && section.Group->RepeatUntilHealthBars.has_value();
		const string title =
			std::to_string(sectionIndex + 1u) +
			(legacyBingoLoop ? ". Opening / Repeating flow" : (repeat ? ". Normal repeat" : ". Once / HP mechanic")) +
			" (" + std::to_string(section.Entries.size()) + " rows)";

		if (ImGui::TreeNodeEx("Section", ImGuiTreeNodeFlags_DefaultOpen, "%s", title.c_str()))
		{
			if (legacyBingoLoop)
			{
				ImGui::TextDisabled("The boundary below follows the current Repeat Start row.");
			}
			else if (repeat)
			{
				int bars = static_cast<int>(*section.Group->RepeatUntilHealthBars);
				ImGui::SetNextItemWidth(160.f);

				if (ImGui::InputInt("Repeat until HP bars", &bars))
				{
					section.Group->RepeatUntilHealthBars = static_cast<uint32_t>((std::clamp)(bars, 0, 1000));
					(void)commit(sections);
					editedThisFrame = true;
				}

				if (ImGui::Checkbox("Finish whole section before mechanic", &section.Group->bTransitionAtGroupEnd))
				{
					(void)commit(sections);
					editedThisFrame = true;
				}
			}
			else if (
				sectionIndex > 0u && sections[sectionIndex - 1u].Group &&
				sections[sectionIndex - 1u].Group->RepeatUntilHealthBars)
			{
				ImGui::Text(
					"Runs after %u HP bars and the preceding completion boundary.",
					*sections[sectionIndex - 1u].Group->RepeatUntilHealthBars);
			}
			else
			{
				ImGui::TextDisabled("Runs once when the previous section completes.");
			}

			const bool appendClicked = ImGui::Button("Add Pattern");

			if (appendClicked)
			{
				// Popup ID는 탭의 공용 scope에서 연다.
				m_strBattleAppendSectionId = section.Id();
				m_bBattleAppendNewSection = false;
				m_bBattleAppendRepeat = repeat;
			}

			ImGui::SameLine();
			ImGui::BeginDisabled(sectionIndex == 0u);

			if (ImGui::Button("Section Up"))
			{
				std::swap(sections[sectionIndex], sections[sectionIndex - 1u]);
				(void)commit(sections);
				editedThisFrame = true;
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(sectionIndex + 1u == sections.size());

			if (ImGui::Button("Section Down"))
			{
				std::swap(sections[sectionIndex], sections[sectionIndex + 1u]);
				(void)commit(sections);
				editedThisFrame = true;
			}

			ImGui::EndDisabled();
			ImGui::SameLine();

			if (ImGui::Button("Remove Section"))
			{
				sections.erase(sections.begin() + sectionIndex);
				(void)commit(sections);
				editedThisFrame = true;
			}

			if (!editedThisFrame)
			{
				for (size_t rowIndex = 0u; rowIndex < section.Entries.size() && !editedThisFrame; ++rowIndex)
				{
					const auto& entry = section.Entries[rowIndex];

					if (legacyBingoLoop)
					{
						if (bingoLoopIndex > 0u && entry.strEntryId == flow->Entries.front().strEntryId)
						{
							const string heading = "Opening Patterns (" + std::to_string(bingoLoopIndex) + " rows)";
							ImGui::SeparatorText(heading.c_str());
						}

						if (entry.strEntryId == flow->strLoopStartEntryId)
						{
							const string heading = "Repeating Patterns (" +
												   std::to_string(flow->Entries.size() - bingoLoopIndex) + " rows)";

							ImGui::SeparatorText(heading.c_str());
						}
					}

					ImGui::PushID(entry.strEntryId.c_str());
					string name = entry.strTargetId;
					const auto& source = m_FlowDocument.Get_LastGood();

					if (entry.strKind == "PATTERN")
					{
						const auto found = std::find_if(
							source.Patterns.begin(),
							source.Patterns.end(),
							[&](const auto& row)
							{
								return row.strPatternId == entry.strTargetId;
							});

						if (found != source.Patterns.end())
						{
							name = found->strDisplayName;
						}
					}
					else
					{
						const auto found = std::find_if(
							source.Bundles.begin(),
							source.Bundles.end(),
							[&](const auto& row)
							{
								return row.strBundleId == entry.strTargetId;
							});

						if (found != source.Bundles.end())
						{
							name = found->strDisplayName;
						}
					}

					// 저장 ID로 선택하고 기존 긴 이름의 줄바꿈 높이 전체를 클릭 영역으로 사용한다.
					const string label = std::to_string(rowIndex + 1u) + ". " + name + " [" + entry.strKind + "]";
					const float width = (std::max)(1.f, ImGui::GetContentRegionAvail().x);
					const float height =
						(std::max)(ImGui::GetTextLineHeight(),
								   ImGui::CalcTextSize(label.data(), label.data() + label.size(), false, width).y);
					const ImVec2 position = ImGui::GetCursorScreenPos();

					if (ImGui::Selectable(
							"##BattleEntry",
							m_strSelectedFlowEntryId == entry.strEntryId,
							ImGuiSelectableFlags_None,
							ImVec2(0.f, height)))
					{
						m_strSelectedFlowEntryId = entry.strEntryId;
					}

					if (ImGui::IsItemVisible())
					{
						ImGui::GetWindowDrawList()->AddText(
							ImGui::GetFont(),
							ImGui::GetFontSize(),
							position,
							ImGui::GetColorU32(ImGuiCol_Text),
							label.data(),
							label.data() + label.size(),
							width);
					}

					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("%s\nWait after: %u ms", entry.strTargetId.c_str(), entry.iWaitAfterMs);
					}

					// 선택하지 않은 행에는 편집 widget을 제출하지 않는다. 수정 뒤에는 이 값 사본을 다시 읽지 않는다.
					if (m_strSelectedFlowEntryId == entry.strEntryId)
					{
						ImGui::BeginDisabled(rowIndex == 0u);

						if (ImGui::SmallButton("Up"))
						{
							std::swap(section.Entries[rowIndex], section.Entries[rowIndex - 1u]);
							(void)commit(sections);
							editedThisFrame = true;
						}

						ImGui::EndDisabled();

						if (!editedThisFrame)
						{
							ImGui::SameLine();
							ImGui::BeginDisabled(rowIndex + 1u == section.Entries.size());

							if (ImGui::SmallButton("Down"))
							{
								std::swap(section.Entries[rowIndex], section.Entries[rowIndex + 1u]);
								(void)commit(sections);
								editedThisFrame = true;
							}

							ImGui::EndDisabled();
						}

						if (!editedThisFrame)
						{
							ImGui::SameLine();

							if (ImGui::SmallButton("Remove"))
							{
								section.Entries.erase(section.Entries.begin() + rowIndex);
								(void)commit(sections);
								editedThisFrame = true;
							}
						}
					}

					ImGui::PopID();
				}
			}

			ImGui::TreePop();

			if (appendClicked)
			{
				ImGui::PopID();
				ImGui::OpenPopup("Append Saved Pattern");
				break;
			}
		}

		ImGui::PopID();
	}

	if (sections.empty())
	{
		ImGui::TextWrapped(
			"Add a repeat section, then a mechanic section. Both lists select from this Gate's saved Patterns and Bundles.");
	}

	ImGui::PopID();
}

// 호출 위치 · CKoukuSaydonBossTool::Play_DraftPatternFlow
// m_FlowDraft에서 strGateId 값이 gateId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
Client::KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW* CKoukuSaydonBossTool::Find_DraftFlow(const string_view gateId)
{
	const auto found = std::find_if(
		m_FlowDraft.begin(),
		m_FlowDraft.end(),
		[&](const auto& flow)
		{
			return flow.strGateId == gateId;
		});

	return found == m_FlowDraft.end() ? nullptr : &*found;
}

// 호출 위치 · CKoukuSaydonBossTool::Prepare_PatternFlow
// 흐름 항목의 패턴·번들 식별 정보를 편집 화면의 설명으로 구성한다.
string CKoukuSaydonBossTool::Describe_FlowEntry(
	const KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY& entry, const string_view gateId, string& error) const
{
	error.clear();

	if (entry.strKind == "PATTERN")
	{
		const auto found = std::find_if(
			m_ProductPatterns.begin(),
			m_ProductPatterns.end(),
			[&](const auto& pattern)
			{
				return pattern.strPatternId == entry.strTargetId;
			});

		// 판단 1. found가 m_ProductPatterns의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (found != m_ProductPatterns.end())
		{
			error = found->strGateId != gateId ? "Pattern belongs to another Gate." : found->strLoadError;

			if (error.empty() && found->Stages.empty())
			{
				error = "Pattern has no published stages.";
			}

			return found->strDisplayName;
		}
	}
	else if (entry.strKind == "BUNDLE")
	{
		const auto found = std::find_if(
			m_ProductBundles.begin(),
			m_ProductBundles.end(),
			[&](const auto& bundle)
			{
				return bundle.strBundleId == entry.strTargetId;
			});

		if (found != m_ProductBundles.end())
		{
			error = found->strGateId != gateId ? "Bundle belongs to another Gate." : found->strLoadError;

			if (error.empty() && found->Members.empty())
			{
				error = "Bundle has no published members.";
			}

			return found->strDisplayName;
		}
	}

	error = "Saved target is missing from All Patterns. Publish Saved Patterns or replace this row.";

	return entry.strTargetId;
}
NS_END
