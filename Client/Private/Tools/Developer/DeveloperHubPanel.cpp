// F1 허브의 창 선택·리소스 열기를 담당 도구에 전달한다.
#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "imgui.h"
#include "DevTool_Manager.h"
#include "DeveloperToolRegistry.h"
#include "ActionWorkbenchSessions.h"
#include "ClientDiagnostics.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "ActorCatalog.h"
#include "BalanceTestPanel.h"
#include "Animation_Tool.h"
#include "SequencerTool.h"
#include "CharacterActionWorkbench.h"
#include "Character.h"
#include "AnimationTargetService.h"
#include "ValtanActionWorkbench.h"
#include "KoukuSaydonActionWorkbench.h"
#include "ClientReplication.h"
#include "ClientUIManager.h"
#include "ClientLevel_Manager.h"
#include "LevelRegistry.h"
#include "CombatHUDViewModel.h"
#include "EstherCutinPresentationService.h"
#include "ItemCatalog.h"
#include "Level_Bern.h"
#include "Level_CharacterSelect.h"
#include "Level_Development.h"
#include "Level_KoukuSaydonArena.h"
#include "MapEditorWorkspaceService.h"
#include "NetworkManager.h"
#include "PlayerController.h"
#include "ProjectDataRoot.h"
#include "RaidBossShowcaseService.h"
#include "RuntimeAssetRoot.h"
#include "CameraDebugControls.h"
#include "VehicleDebugPanel.h"
#include <cctype>

#ifdef _DEBUG
// 검색 색인은 UTF-8 경로를 보존하고 기존 ASCII 소문자 비교 규칙을 사용한다.

string DEVELOPER_RESOURCE_FILES::Build_ResourceSearchText(string text)
{
	for (char& character : text)
	{
		character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
	}

	return text;
}

void DEVELOPER_RESOURCE_FILES::Refresh()
{
	// DEVELOPER_RESOURCE_FILES::Refresh의 roots에서 pDomain, pSource를 함께 보관한다.
	struct RESOURCE_ROOT
	{
		const char_t* pDomain;
		const char_t* pSource;
		filesystem::path Root;
		const char_t* pStablePrefix;
		DEBUG_TOOL eTool;
	};

	const filesystem::path resourceRoot = CRuntimeAssetRoot::Get_ResourceRoot();
	const filesystem::path dataRoot = CProjectDataRoot::Get();

	const filesystem::path publishedDataRoot = resourceRoot.parent_path() / L"DataFiles";
	const array<RESOURCE_ROOT, 27> roots = {{
		{"Character / Animation",
		 "Resources",
		 resourceRoot / L"Character",
		 "Resources/Character",
		 DEBUG_TOOL::ANIMATION},
		{"Character / Animation", "Data", dataRoot / L"Animation", "Data/Animation", DEBUG_TOOL::ANIMATION},
		{"Boss / Pattern", "Data", dataRoot / L"Valtan", "Data/Valtan", DEBUG_TOOL::VALTAN_ACTION_WORKBENCH},
		{"Boss / Pattern", "Data", dataRoot / L"Encounters", "Data/Encounters", DEBUG_TOOL::VALTAN_BOSS},
		{"Boss / Pattern", "Data", dataRoot / L"Actors", "Data/Actors", DEBUG_TOOL::VALTAN_BOSS},
		{"Effect Resource", "Resources", resourceRoot / L"Effect", "Resources/Effect", DEBUG_TOOL::EFFECT},
		{"Effect Resource", "Data", dataRoot / L"Effects" / L"Authored", "Data/Effects/Authored", DEBUG_TOOL::EFFECT},
		{"Effect Resource",
		 "Data",
		 dataRoot / L"Effects" / L"Assemblies",
		 "Data/Effects/Assemblies",
		 DEBUG_TOOL::EFFECT},
		{"Effect Resource", "Data", dataRoot / L"Effects" / L"V2", "Data/Effects/V2", DEBUG_TOOL::EFFECT_V2},
		{"Sound", "Resources", resourceRoot / L"Sound", "Resources/Sound", DEBUG_TOOL::ANIMATION},
		{"Sound", "Data", dataRoot / L"Sound", "Data/Sound", DEBUG_TOOL::ANIMATION},
		{"Map / World / Navigation", "Resources", resourceRoot / L"Map", "Resources/Map", DEBUG_TOOL::MAP},
		{"Map / World / Navigation", "Resources", resourceRoot / L"Deploy", "Resources/Deploy", DEBUG_TOOL::MAP},
		{"Map / World / Navigation", "Data", dataRoot / L"Maps", "Data/Maps", DEBUG_TOOL::MAP},
		{"Map / World / Navigation", "Data", dataRoot / L"Worlds", "Data/Worlds", DEBUG_TOOL::MAP},
		{"Map / World / Navigation", "Data", dataRoot / L"Navigation", "Data/Navigation", DEBUG_TOOL::MAP},
		{"Map / World / Navigation", "Published", publishedDataRoot / L"Map", "DataFiles/Map", DEBUG_TOOL::MAP},
		{"Map / World / Navigation", "Published", publishedDataRoot / L"World", "DataFiles/World", DEBUG_TOOL::MAP},
		{"Map / World / Navigation",
		 "Published",
		 publishedDataRoot / L"Navigation",
		 "DataFiles/Navigation",
		 DEBUG_TOOL::MAP},
		{"UI / Fonts", "Resources", resourceRoot / L"UI", "Resources/UI", DEBUG_TOOL::UI},
		{"UI / Fonts", "Resources", resourceRoot / L"Fonts", "Resources/Fonts", DEBUG_TOOL::UI},
		{"UI / Fonts", "Data", dataRoot / L"UI", "Data/UI", DEBUG_TOOL::UI},
		{"Gameplay / Rendering", "Data", dataRoot / L"Balance", "Data/Balance", DEBUG_TOOL::BALANCE},
		{"Gameplay / Rendering", "Data", dataRoot / L"Items", "Data/Items", DEBUG_TOOL::BALANCE},
		{"Gameplay / Rendering", "Data", dataRoot / L"Rendering", "Data/Rendering", DEBUG_TOOL::RENDERING},
		{"Gameplay / Rendering",
		 "Published",
		 publishedDataRoot / L"Rendering",
		 "DataFiles/Rendering",
		 DEBUG_TOOL::RENDERING},
		{"Gameplay / Rendering", "Data", dataRoot / L"ResourceIntake", "Data/ResourceIntake", DEBUG_TOOL::MAP},
	}};

	m_bDebugResourceScanAttempted = true;
	m_DebugResourceFiles.clear();
	m_iSelectedDebugResourceFile = static_cast<size_t>(-1);
	constexpr size_t MAX_RESOURCE_FILES = 50000u;
	error_code error;

	// 판단 1. m_DebugResourceFiles에 넣을 값은 roots의 각 항목에서 가져온다.
	for (const RESOURCE_ROOT& root : roots)
	{
		error.clear();

		if (!filesystem::is_directory(root.Root, error) || error)
		{
			continue;
		}

		filesystem::recursive_directory_iterator iterator(
			root.Root,
			filesystem::directory_options::skip_permission_denied,
			error);
		const filesystem::recursive_directory_iterator end;

		for (; !error && iterator != end; iterator.increment(error))
		{
			if (m_DebugResourceFiles.size() >= MAX_RESOURCE_FILES)
			{
				break;
			}

			if (!iterator->is_regular_file(error) || error)
			{
				error.clear();
				continue;
			}

			const filesystem::path relative = iterator->path().lexically_relative(root.Root);

			if (relative.empty())
			{
				continue;
			}

			DEBUG_RESOURCE_FILE file;
			file.strDomain = root.pDomain;
			file.strSource = root.pSource;

			const auto utf8Path = relative.generic_u8string();
			file.strRelativePath = string(root.pStablePrefix) + "/" + string(utf8Path.begin(), utf8Path.end());
			file.strSearchText =
				Build_ResourceSearchText(file.strDomain + " " + file.strSource + " " + file.strRelativePath);
			file.eTool = root.eTool;
			m_DebugResourceFiles.push_back(std::move(file));
		}

		if (m_DebugResourceFiles.size() >= MAX_RESOURCE_FILES)
		{
			break;
		}
	}

	/* 전용 도메인 루트가 없는 catalog도 찾기 위해 Data를 함께 검색한다. 같은 stable
	   경로가 반복되면 먼저 넣은 구체적 도메인 항목을 남기고 중복만 제거한다. */
	std::stable_sort(
		m_DebugResourceFiles.begin(),
		m_DebugResourceFiles.end(),
		[](const DEBUG_RESOURCE_FILE& left, const DEBUG_RESOURCE_FILE& right)
		{
			return std::tie(left.strRelativePath, left.strDomain) < std::tie(right.strRelativePath, right.strDomain);
		});
	m_DebugResourceFiles.erase(
		std::unique(
			m_DebugResourceFiles.begin(),
			m_DebugResourceFiles.end(),
			[](const DEBUG_RESOURCE_FILE& left, const DEBUG_RESOURCE_FILE& right)
			{
				return left.strRelativePath == right.strRelativePath;
			}),
		m_DebugResourceFiles.end());

	/* KoukuSaydon은 목록에 보여 줄 가상 묶음이다. LV_LUT_MIDNIGHTC_ED나 MN_RPCT_05
	   같은 원래 경로·Area 식별자는 보존하고 도메인 표시값을 바꾼 사본만 추가한다. */
	vector<DEBUG_RESOURCE_FILE> koukuSaydonCollection;

	for (const DEBUG_RESOURCE_FILE& file : m_DebugResourceFiles)
	{
		const string& path = file.strRelativePath;
		const bool_t isKoukuSaydonAsset =
			path.starts_with("Resources/Map/LV_LUT_MIDNIGHTC_ED/") ||
			path.starts_with("Data/Maps/Imported/LV_LUT_MIDNIGHTC_ED/") ||
			path.starts_with("Data/Maps/Authoring/LV_LUT_MIDNIGHTC_ED/") ||
			path.starts_with("DataFiles/Map/LV_LUT_MIDNIGHTC_ED") ||
			path.starts_with("Resources/Effect/KoukuSaydon/") ||
			path.starts_with("Resources/Effect/LV_LUT_MIDNIGHTC_ED/") || path.starts_with("Resources/UI/KoukuSaton/") ||
			path.starts_with("Resources/UI/LV_LUT_MIDNIGHTC_ED/") || path.starts_with("Resources/Sound/KoukuSaton/") ||
			path.starts_with("Data/Animation/Reference/KoukuSaydon/") ||
			path.starts_with("Data/Animation/Authored/KoukuSaydon/") ||
			path.starts_with("Data/ResourceIntake/LV_LUT_MIDNIGHTC_ED") ||
			path.starts_with("Resources/Character/KoukuSaton/") ||
			path.starts_with("Resources/Character/MN_RPCT_00/") ||
			path.starts_with("Resources/Character/MN_RPCT_05/") ||
			path.starts_with("Resources/Character/MN_RPCT_06/") ||
			path.starts_with("Resources/Character/MN_RPCZ_00/") ||
			path.starts_with("Resources/Character/WP_MN_RPCT_05/") ||
			path.starts_with("Resources/Character/WP_MN_RPCT_06/");

		if (!isKoukuSaydonAsset)
		{
			continue;
		}

		DEBUG_RESOURCE_FILE collectionFile = file;
		collectionFile.strDomain = "KoukuSaydon";
		collectionFile.strSearchText = Build_ResourceSearchText(
			collectionFile.strDomain + " " + collectionFile.strSource + " " + collectionFile.strRelativePath);
		koukuSaydonCollection.push_back(std::move(collectionFile));
	}

	m_DebugResourceFiles.insert(
		m_DebugResourceFiles.end(),
		std::make_move_iterator(koukuSaydonCollection.begin()),
		std::make_move_iterator(koukuSaydonCollection.end()));
	std::stable_sort(
		m_DebugResourceFiles.begin(),
		m_DebugResourceFiles.end(),
		[](const DEBUG_RESOURCE_FILE& left, const DEBUG_RESOURCE_FILE& right)
		{
			return std::tie(left.strDomain, left.strSource, left.strRelativePath) <
				   std::tie(right.strDomain, right.strSource, right.strRelativePath);
		});

	m_strDebugResourceStatus =
		"Indexed " + std::to_string(m_DebugResourceFiles.size()) + " files from the active Resources and Data roots.";

	if (m_DebugResourceFiles.size() >= MAX_RESOURCE_FILES)
	{
		m_strDebugResourceStatus += " Scan stopped at the 50,000-file safety limit.";
	}
}
#endif

#ifdef _DEBUG
void CDevTool_Manager::Open_DebugResourceFile(const size_t iFile)
{
	// 판단 1. iFile를 m_ResourceFiles.m_DebugResourceFiles의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iFile >= m_ResourceFiles.m_DebugResourceFiles.size())
	{
		return;
	}

	const DEVELOPER_RESOURCE_FILES::DEBUG_RESOURCE_FILE& file = m_ResourceFiles.m_DebugResourceFiles[iFile];

	if (FAILED(Open_DebugTool(file.eTool)))
	{
		m_strToolStatus = "Resource selected, but its domain tool failed to initialize: " + file.strRelativePath;
		return;
	}

	/* Boss/Pattern 행은 레인 편집 Workbench와 Server 명령용 Valtan Boss Tool을 함께
	   사용한다. 각 도구의 기존 역할을 연결하고 여기서 새 재생 객체를 만들지는 않는다. */
	bool_t bValtanWorkspaceOpened = false;

	if ("Boss / Pattern" == file.strDomain)
	{
		(void)Open_DebugTool(DEBUG_TOOL::VALTAN_ACTION_WORKBENCH);

		if (nullptr != m_ActionWorkbenches.Valtan() && string::npos != file.strRelativePath.find("Valtan"))
		{
			bValtanWorkspaceOpened = m_ActionWorkbenches.Valtan()->Open_Valtan();
		}
	}

	/* 쿠크 action/reference 경로에서 구체적인 저작 프로필을 찾아 Workbench에 넘긴다.
	   같은 프로필의 물리 WModel과 action 문서를 연결하기 위한 선택이며, 나머지 리소스는
	   각 도메인의 기존 도구 열기 흐름을 따른다. */
	const bool_t isKoukuSaydonAnimationPath =
		0u == file.strRelativePath.rfind("Data/Animation/Reference/KoukuSaydon/", 0u) ||
		0u == file.strRelativePath.rfind("Data/Animation/Authored/KoukuSaydon/", 0u) ||
		0u == file.strRelativePath.rfind("Resources/Character/KoukuSaton/", 0u);
	const char_t* pKoukuSaydonProfile = nullptr;

	if (isKoukuSaydonAnimationPath)
	{
		constexpr const char_t* profiles[] =
			{"MN_RPCT_00", "MN_RPCT_03", "MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00-1", "MN_RPCZ_00"};

		for (const char_t* pProfile : profiles)
		{
			if (string::npos != file.strRelativePath.find(pProfile))
			{
				pKoukuSaydonProfile = pProfile;
				break;
			}
		}
	}

	bool_t bKoukuSaydonProfileOpened = false;

	if (nullptr != pKoukuSaydonProfile && SUCCEEDED(Open_DebugTool(DEBUG_TOOL::ANIMATION)) &&
		nullptr != m_ToolWorkspace.Find_Animation())
	{
		bKoukuSaydonProfileOpened = m_ToolWorkspace.Find_Animation()->Open_KoukuSaydonProfile(pKoukuSaydonProfile);
	}

	m_ResourceFiles.m_iSelectedDebugResourceFile = iFile;

	if (nullptr != pKoukuSaydonProfile)
	{
		m_strToolStatus =
			bKoukuSaydonProfileOpened
				? ("Selected " + file.strRelativePath +
				   ". Workbench opened the exact KoukuSaydon profile as Local Extracted Action Preview.")
				: ("Selected " + file.strRelativePath +
				   ", but the KoukuSaydon profile preview could not open. Enter Development and preserve any unsaved draft.");
		return;
	}

	m_strToolStatus =
		bValtanWorkspaceOpened
			? ("Read-only raw path selected: " + file.strRelativePath +
			   ". Opened the Valtan pattern in Sequencer. Select a row to edit its Box Detail.")
			: ("Read-only raw path selected: " + file.strRelativePath +
			   ". Opened its domain owner only; this arbitrary file was not loaded or presented as an editable canonical document.");
}
#endif

void CDevTool_Manager::Render_BalanceTestLauncher()
{
	ImGui::SeparatorText("Balance Test");

	// 판단 1. m_strToolStatus 갱신은 위젯을 그리는 모든 프레임에 실행할 작업이 아니다. Button에서 입력을 받은 경우에만 반영한다.
	if (ImGui::Button("Open Balance Test", ImVec2(ImGui::GetContentRegionAvail().x, 0.f)))
	{
		m_strToolStatus = SUCCEEDED(Open_DebugTool(DEBUG_TOOL::BALANCE)) ? "Balance Test opened."
																		 : "Balance Test initialization failed.";
	}

	ImGui::TextWrapped("Player / Skill / Damage / Boss tuning and room cooldown: Debug (3s) or Release (Retail).");

	/* F1 도구에서 아이템 수리 창을 직접 여는 진입점이다. 여기서는 기존 view의 Open을
	호출하며 NPC 배치나 상호작용 경로를 정의하지 않는다. */
	if (CClientUIManager::Get().Has_RepairWindow())
	{
		ImGui::SeparatorText("Item Repair");
		bool_t bRepairOpen = CClientUIManager::Get().Is_RepairWindowOpen();

		if (ImGui::Checkbox("Item Repair Window", &bRepairOpen))
		{
			bRepairOpen ? CClientUIManager::Get().Open_RepairWindow() : CClientUIManager::Get().Close_RepairWindow();
		}
	}
}

// F1 표의 한 칸은 현재 창의 표시 상태로 버튼을 만들고, 누른 프레임에 기존 도메인 도구를 연다.
void CDevTool_Manager::Render_ToolCell(const char_t* pLabel, DEBUG_TOOL eTool)
{
	ImGui::TableNextColumn();

	const bool_t bVisible = IsWindowVisible(eTool);
	const string label = string(bVisible ? "Hide " : "Open ") + pLabel;

	if (ImGui::Button(label.c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0.f)))
	{
		// 판단 1. bVisible에 따라 실행 대상이 갈린다. 이 조건이면 Set_DebugToolVisible 호출로 진행하고 반대쪽은 m_strToolStatus 갱신을 수행한다.
		if (bVisible)
		{
			Set_DebugToolVisible(eTool, false);
			m_strToolStatus = string(pLabel) + " hidden; its domain draft was not discarded.";
		}
		else
		{
			m_strToolStatus = SUCCEEDED(Open_DebugTool(eTool)) ? string(pLabel) + " opened alongside existing tools."
															   : string(pLabel) + " initialization failed.";
		}
	}
}

void CDevTool_Manager::Render_DeveloperTools()
{
	auto& raidHUD = CClientUIManager::Get().RaidHUD();

	auto& combatHUD = CClientUIManager::Get().Get_CombatHUD();

	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.Build");
	const ImGuiViewport* const pViewport = ImGui::GetMainViewport();
	ImVec2 vDefaultSize(720.f, 760.f);

	// 판단 1. pViewport의 참조를 얻은 경우에만 멤버 WorkSize에 접근한다.
	if (nullptr != pViewport)
	{
		const ImVec2 vFirstUseAvailableSize(
			(std::max)(320.f, pViewport->WorkSize.x - 48.f),
			(std::max)(240.f, pViewport->WorkSize.y - 48.f));

		vDefaultSize = ImVec2(
			(std::min)(vDefaultSize.x, vFirstUseAvailableSize.x),
			(std::min)(vDefaultSize.y, vFirstUseAvailableSize.y));
		ImGui::SetNextWindowPos(
			ImVec2(pViewport->WorkPos.x + 24.f, pViewport->WorkPos.y + 24.f),
			ImGuiCond_FirstUseEver);
	}

	ImGui::SetNextWindowSize(vDefaultSize, ImGuiCond_FirstUseEver);

	/* 처음 열 때의 창 크기만 제안한다. 최소·최대 크기를 강제하지 않아 이후 크기는
	   ImGui의 가장자리 조절과 저장된 창 배치를 따른다. */
	if (!Begin_HubWindow())
	{
		ImGui::End();
		return;
	}

	const auto& current = m_Frame.current;
	const auto& previous = m_Frame.previous;
	const uint32_t currentLevelId = ETOUI(current.level);
	const bool_t isMapEditorWorkspace =
		ETOUI(LEVEL::DEVELOPMENT) == currentLevelId && CMapEditorWorkspaceService::Is_Active();
	const auto* descriptor = CLevelRegistry::Find(current.level);
	ImGui::Text("Frame: %s / %s", descriptor ? descriptor->pStableId : "unregistered", current.Get_PhaseName());

	if (previous.level != LEVEL::END && (previous.level != current.level || previous.phase != current.phase))
	{
		const auto* previousLevel = CLevelRegistry::Find(previous.level);
		ImGui::Text(
			"Previous: %s / %s",
			previousLevel ? previousLevel->pStableId : "unregistered",
			previous.Get_PhaseName());
	}

	ImGui::Text(
		"Server: %s / generation %llu%s",
		current.connected ? "connected" : "disconnected",
		static_cast<unsigned long long>(current.worldGeneration),
		current.transitionPending ? " / level change pending" : "");

	if (previous.worldGeneration && previous.worldGeneration != current.worldGeneration)
	{
		ImGui::Text("Previous generation: %llu", static_cast<unsigned long long>(previous.worldGeneration));
	}

	ImGui::Text(
		"Update input (previous -> current): pointer claimed %d -> %d / text active %d -> %d",
		previous.pointerClaimed,
		current.pointerClaimed,
		previous.textInputActive,
		current.textInputActive);

	if (current.koukuRaidPhase)
	{
		ImGui::Text("Kouku raid: %s", current.koukuRaidPhase);
	}

	// 판단 2. ‘Character presentation’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::CollapsingHeader("Character presentation"))
	{
		auto character = CAnimationTargetService::Resolve_SceneCharacter();

		if (!character)
		{
			character = CAnimationTargetService::Resolve_Character();
		}

		if (character)
		{
			// 해당 배우가 마지막으로 저장한 제출 단계의 판정을 표시한다.
			const auto& state = character->Read_PresentationState();
			const auto& transform = state.transform;
			using SOURCE = CHARACTER_TRANSFORM_STATE::SOURCE;
			using GRIP = CHARACTER_TRANSFORM_STATE::GRIP;
			ImGui::TextWrapped(
				"Transform: %s%s%s%s%s%s | %s",
				transform.source == SOURCE::LOCAL_PATH ? "local" : "network",
				transform.source == SOURCE::LOCAL_PREDICTION ? " / prediction enabled" : "",
				transform.localPath ? " / navigation path" : "",
				transform.moveHandoff ? " / handoff" : "",
				transform.grip == GRIP::ATTACHED    ? " / grip"
				: transform.grip == GRIP::RELEASING ? " / grip release"
													: "",
				transform.cutsceneOverride ? " / cutscene override" : "",
				transform.locallyControlled ? "local player" : "scene actor");

			const auto& animation = state.animation;
			ImGui::TextWrapped(
				"Animation: %s, server action %u%s%s%s%s%s%s%s",
				animation.moving ? "moving" : "stationary",
				static_cast<unsigned>(animation.action),
				animation.skillChain ? " / skill chain" : "",
				animation.knockdown ? " / knockdown" : "",
				animation.action == LostArk::Shared::PLAYER_ACTION_STATE::WALL_CLIMB ? " / wall climb" : "",
				animation.waterGunCast ? " / water gun cast" : "",
				animation.pendingWaterGunSounds ? " / queued shot audio" : "",
				animation.partPose == CHARACTER_ANIMATION_STATE::PART_POSE::FLIGHT_RIDER ? " / flight rider" : "",
				animation.cutsceneAnimation ? " / cutscene clip" : "");

			const auto& appearance = state.appearance;
			ImGui::TextWrapped(
				"Appearance: %s%s%s%s%s%s%s",
				appearance.worldParts == CHARACTER_APPEARANCE_STATE::WORLD_PARTS::HIDDEN ? "hidden" : "visible",
				appearance.mounted ? " / vehicle" : "",
				appearance.ship ? " / ship" : "",
				appearance.mario ? " / Mario" : "",
				appearance.maze ? " / maze" : "",
				appearance.waterGun ? " / water gun" : "",
				appearance.creationPreview ? " / creation preview" : "");
		}
		else
		{
			ImGui::TextDisabled("No character in this scene.");
		}
	}

	// 판단 3. F1에서 현재 관문을 바로 종료하도록 기존 Server 권위 요청을 상단에 모은다.
	// 수치 편집이나 Save 없이 기존 사망·관문 전환을 사용하며 저장 데이터는 바꾸지 않는다.
	if (currentLevelId == ETOUI(LEVEL::VALTAN_ARENA) || currentLevelId == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		ImGui::SeparatorText("Raid Test / Kill Boss");
		CBalanceTestPanel::Render_KillBossControl();
		ImGui::TextWrapped("Ends the current gate through the Server. No balance values are saved.");
	}

	if (currentLevelId == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		CameraDebugControls::Render();
	}

	if (ImGui::CollapsingHeader("Bern Entrance Camera", ImGuiTreeNodeFlags_DefaultOpen))
	{
		// 같은 F1 구역에서 FOV를 고른 뒤 재생한다. UI는 현재 Level에 요청만 전달한다.
		auto* const bern = currentLevelId == ETOUI(LEVEL::BERN) ? CLevel_Bern::Get_Active() : nullptr;
		ImGui::BeginDisabled(nullptr == bern);

		if (ImGui::Button("Start Bern Cutscene") && nullptr != bern)
		{
			(void)bern->Request_DebugEntranceReplay();
		}

		ImGui::EndDisabled();

		if (nullptr == bern)
		{
			ImGui::TextDisabled("Enter Bern to replay its entrance cutscene.");
		}
		else if (!bern->Get_DebugEntranceReplayStatus().empty())
		{
			ImGui::TextWrapped("%s", bern->Get_DebugEntranceReplayStatus().c_str());
		}

		float bernFov = CLevel_Bern::Get_EntranceCinematicFovYOverride().value_or(
			CLevel_Bern::Get_EntranceCinematicAuthoredFovYDegrees());

		ImGui::SetNextItemWidth(260.f);

		if (ImGui::SliderFloat(
				"Cutscene vertical FOV (session)",
				&bernFov,
				20.f,
				60.f,
				"%.1f deg",
				ImGuiSliderFlags_AlwaysClamp))
		{
			(void)CLevel_Bern::Set_EntranceCinematicFovYOverride(bernFov);
		}

		for (const float preset : {30.f, 35.f, 40.f, 45.f})
		{
			if (preset != 30.f)
			{
				ImGui::SameLine();
			}

			ImGui::PushID(static_cast<int>(preset));

			const string label = std::to_string(static_cast<int>(preset)) + " deg";

			if (ImGui::SmallButton(label.c_str()))
			{
				(void)CLevel_Bern::Set_EntranceCinematicFovYOverride(preset);
			}

			ImGui::PopID();
		}

		ImGui::SameLine();

		if (ImGui::Button("Use authored FOV"))
		{
			CLevel_Bern::Clear_EntranceCinematicFovYOverride();
		}

		ImGui::TextDisabled(
			"Authored %.1f deg / session override %s",
			CLevel_Bern::Get_EntranceCinematicAuthoredFovYDegrees(),
			CLevel_Bern::Get_EntranceCinematicFovYOverride().has_value() ? "ON" : "OFF");
		ImGui::TextWrapped(
			"Only the Bern entrance cinematic, from its next camera sample. You can select this before entering Bern. Gameplay and ship cameras are unchanged; this session control does not save JSON.");
	}

	m_LevelNavigation.Render();
#ifdef _DEBUG
	Render_WorldMeshInspection();
	ImGui::TextDisabled(
		isMapEditorWorkspace
			? "Map Editor is active. Open Map Tool to author the selected Area."
			: (currentLevelId == ETOUI(LEVEL::KOUKUSAYDON_ARENA)
				   ? "Kouku runtime supports Map, Object, Camera and Sequence authoring through F1."
				   : "F1 opens tools. Map authoring is available in Lobby Test or the Kouku runtime."));
#endif
	ImGui::SeparatorText("Tools");

	const float fToolButtonWidth = ImGui::GetContentRegionAvail().x;
	const int32_t iToolButtonColumns = fToolButtonWidth >= 1080.f ? 3 : (fToolButtonWidth >= 660.f ? 2 : 1);

	// 판단 4. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##DeveloperToolLaunchGrid", iToolButtonColumns, ImGuiTableFlags_SizingStretchSame))
	{
		for (const auto& entry : Get_DeveloperTools())
		{
			if (entry.inHub)
			{
				Render_ToolCell(entry.label, entry.tool);
			}
		}

		ImGui::EndTable();
	}

	if (ImGui::Button("Close All Tools"))
	{
		Hide_AllDebugTools();
	}
#ifdef _DEBUG
	const auto* owner = Find_DeveloperTool(InputOwner());
	const char* pInputOwnerLabel = owner && owner->focusOrder ? owner->Focus_Label() : "None";
	ImGui::SetNextItemWidth(310.f);
	if (ImGui::BeginCombo("Explicit viewport/preview owner", pInputOwnerLabel))
	{
		for (const auto* entry : Get_DeveloperFocusOptions())
		{
			const DEBUG_TOOL eTool = entry->tool;
			const char* pLabel = entry->Focus_Label();

			if (!IsWindowVisible(eTool))
			{
				continue;
			}

			const bool_t isSelected = eTool == InputOwner();

			if (ImGui::Selectable(pLabel, isSelected))
			{
				SetInputOwner(eTool);
				RequestFocus(eTool);
			}

			if (isSelected)
			{
				ImGui::SetItemDefaultFocus();
			}
		}

		ImGui::EndCombo();
	}
	if (!isMapEditorWorkspace && !Find_ActiveMapAuthoringHost() && IsWindowVisible(DEBUG_TOOL::MAP))
	{
		ImGui::TextDisabled(
			"Map Tool has no live Area to attach here. Enter its owning Level to inspect or edit the loaded map.");
	}

	Render_ArenaCameraAndPlayerControls();
	if (!CLevel_KoukuSaydonArena::Get_Active())
	{
		raidHUD.RenderHUDBarPositionControls();
	}
#else
	Render_BalanceTestLauncher();
	raidHUD.RenderHUDBarPositionControls();
#endif
	if (ImGui::CollapsingHeader("Battle Items"))
	{
		CPlayerController* controller = CClientUIManager::Find_ActivePlayerController();
		const auto& player = CCombatHUDViewModel::Get().Get_Player();

		const bool ready = controller && player.isValid && !player.isPreview;
		ImGui::BeginDisabled(!ready);

		// 일괄 지급과 개별 버튼은 이 프레임에 찾은 컨트롤러를 함께 사용한다.
		const auto give = [&](const char* itemId)
		{
			const auto sequence = m_ArenaControls.m_iNextDebugGiveItemSequence++;

			if (!m_ArenaControls.m_iNextDebugGiveItemSequence)
			{
				m_ArenaControls.m_iNextDebugGiveItemSequence = 1u;
			}

			return controller && controller->Request_DebugGiveItem(sequence, itemId, 10u);
		};

		if (ImGui::Button("Give all four (10 each)"))
		{
			unsigned sent = 0u;

			for (const auto& binding : BATTLE_ITEM_EFFECTS)
			{
				if (give(binding.itemId))
				{
					++sent;
				}
			}

			m_ArenaControls.m_strDebugItemStatus =
				"Requested " + std::to_string(sent) + " of 4 item stacks. Check inventory.";
		}

		for (const auto& binding : BATTLE_ITEM_EFFECTS)
		{
			const auto* item = CItemCatalog::Find_ById(binding.itemId);

			// 판단 5. item의 멤버 strDisplayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (!item)
			{
				continue;
			}

			const auto label = item->strDisplayName + " x10##" + binding.itemId;

			if (ImGui::Button(label.c_str()))
			{
				m_ArenaControls.m_strDebugItemStatus =
					give(binding.itemId) ? "Requested " + item->strDisplayName + " x10." : "Item request was not sent.";
			}
		}

		ImGui::EndDisabled();

		if (!ready)
		{
			ImGui::TextDisabled("Enter a Server world first.");
		}

		ImGui::TextWrapped(
			"Open inventory (I), then drag the four items into HUD slots 1 / 2 / 3 / 4. Close F1 and press the matching number to use.");
		ImGui::TextWrapped(
			"Aim bombs at the ground and Holy Charm at another party member. Time Stop protects yourself for 3 seconds. Item cooldowns still apply.");

		if (!m_ArenaControls.m_strDebugItemStatus.empty())
		{
			ImGui::TextWrapped("%s", m_ArenaControls.m_strDebugItemStatus.c_str());
		}
	}

	if (currentLevelId != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		CameraDebugControls::Render();
	}
#ifdef _DEBUG
	VehiclePanel().Render(
		[this]()
		{
			return CClientUIManager::Find_ActivePlayerController();
		});
#endif
	CLevel_Development::Render_ColosseumIntroControls();
	ImGui::TextWrapped("%s", m_strToolStatus.c_str());

	if (ImGui::CollapsingHeader("Character Select Movie", ImGuiTreeNodeFlags_DefaultOpen))
	{
		CLevel_CharacterSelect::Render_ClassSelectMovieControls();
	}

	Render_KoukuSaydonArenaControls();
	Render_ValtanArenaControls();
	m_ValtanCompletePlay.Render();
	m_KoukuCompletePlay.Render(
		[this](string& status)
		{
			Open_KoukuBingoParent(status);
		});
#ifdef _DEBUG
	m_ArenaControls.Render_ServerState(m_ActionWorkbenches);

	ImGui::SeparatorText("Diagnostics");
	const ImGuiIO& io = ImGui::GetIO();
	ImGui::Text("FPS: %.1f  |  Frame: %.2f ms", io.Framerate, io.DeltaTime > 0.f ? io.DeltaTime * 1000.f : 0.f);
	// 판단 6. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("FPS is ImGui's rolling average; Frame is the latest frame time.");
	}
	Render_ProfilerToggle();
	ImGui::SeparatorText("Replicated Buffs");
	{
		const HUD_PLAYER_STATE& buffPlayer = CCombatHUDViewModel::Get().Get_Player();
		ImGui::Text(
			"valid=%d  tick=%u  shield=%u  buffs=%u  icons=%u",
			buffPlayer.isValid ? 1 : 0,
			buffPlayer.iServerTick,
			buffPlayer.iShield,
			static_cast<uint32_t>(buffPlayer.iActiveBuffCount),
			static_cast<uint32_t>(combatHUD.Get_BuffIconCount()));

		for (size_t i = 0; i < buffPlayer.iActiveBuffCount && i < LostArk::Shared::MAX_ACTIVE_BUFFS; ++i)
		{
			const auto* icon = combatHUD.Find_BuffIcon(buffPlayer.ActiveBuffs[i].iBuffId);
			ImGui::Text(
				"  buff %u  end=%u  icon=%s",
				buffPlayer.ActiveBuffs[i].iBuffId,
				buffPlayer.ActiveBuffs[i].iEndTick,
				icon ? icon->c_str() : "none");
		}
	}
	ImGui::SeparatorText("Live Combat Geometry");
	Client::COMBAT_DEBUG_VISIBILITY_SNAPSHOT CombatDebug =
		Client::CClientReplication::Get_GlobalCombatDebugVisibility();
	bool_t bCombatDebugChanged = false;
	if (ImGui::Checkbox("Boss Body Collider", &CombatDebug.bBossBodyCollider))
	{
		bCombatDebugChanged = true;
	}
	if (ImGui::Checkbox("Boss Pattern Hit Pulse", &CombatDebug.bBossPatternHitPulse))
	{
		bCombatDebugChanged = true;
	}
	if (ImGui::Checkbox("Boss Stage Geometry (whole Stage)", &CombatDebug.bBossStageGeometry))
	{
		bCombatDebugChanged = true;
	}
	if (ImGui::Checkbox("Combat Object Hit", &CombatDebug.bCombatObjectHit))
	{
		bCombatDebugChanged = true;
	}
	if (ImGui::Checkbox("Counter Proxy", &CombatDebug.bCounterProxy))
	{
		bCombatDebugChanged = true;
	}
	if (ImGui::Checkbox("Player Skill Hit Geometry", &CombatDebug.bPlayerSkillHitGeometry))
	{
		bCombatDebugChanged = true;
	}
	if (bCombatDebugChanged)
	{
		Client::CClientReplication::Set_GlobalCombatDebugVisibility(CombatDebug);
		CombatDebug = Client::CClientReplication::Get_GlobalCombatDebugVisibility();
	}
	ImGui::TextDisabled(
		"Global revision %llu. Pink=pulse, amber=Stage, green=combat object, cyan=counter. Authoring preview remains independent.",
		static_cast<unsigned long long>(CombatDebug.iRevision));
	ImGui::SeparatorText("Inventory (Debug)");
	const vector<Client::ITEM_DEFINITION>& debugItems = Client::CItemCatalog::Get_Items();
	CNetworkManager& debugNetworkManager = CNetworkManager::Get();
	const bool_t canGiveItem = !debugItems.empty() && debugNetworkManager.Is_Connected() &&
							   LostArk::Shared::INVALID_PLAYER_ID != debugNetworkManager.Get_LocalPlayerId();
	if (debugItems.empty())
	{
		ImGui::TextDisabled("Item catalog failed to load.");
	}
	else
	{
		if (m_ArenaControls.m_iSelectedDebugItemIndex >= static_cast<int32_t>(debugItems.size()))
		{
			m_ArenaControls.m_iSelectedDebugItemIndex = 0;
		}

		const Client::ITEM_DEFINITION& selectedItem = debugItems[m_ArenaControls.m_iSelectedDebugItemIndex];

		if (ImGui::BeginCombo("Item", selectedItem.strDisplayName.c_str()))
		{
			for (int32_t index = 0; index < static_cast<int32_t>(debugItems.size()); ++index)
			{
				const bool_t isSelected = index == m_ArenaControls.m_iSelectedDebugItemIndex;

				if (ImGui::Selectable(debugItems[index].strDisplayName.c_str(), isSelected))
				{
					m_ArenaControls.m_iSelectedDebugItemIndex = index;
				}

				if (isSelected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}

			ImGui::EndCombo();
		}

		ImGui::BeginDisabled(!canGiveItem);

		if (ImGui::Button("Give"))
		{
			CPlayerController* controller = CClientUIManager::Find_ActivePlayerController();

			if (controller && controller->Request_DebugGiveItem(
								  m_ArenaControls.m_iNextDebugGiveItemSequence,
								  selectedItem.strItemId,
								  1u))
			{
				m_ArenaControls.m_strDebugItemStatus = "Requested " + selectedItem.strDisplayName;
				++m_ArenaControls.m_iNextDebugGiveItemSequence;
			}
			else
			{
				m_ArenaControls.m_strDebugItemStatus = "Give item request failed to send.";
			}
		}

		ImGui::EndDisabled();

		if (!canGiveItem)
		{
			ImGui::SameLine();
			ImGui::TextDisabled("Connect and enter a world first.");
		}

		if (!m_ArenaControls.m_strDebugItemStatus.empty())
		{
			ImGui::TextDisabled("%s", m_ArenaControls.m_strDebugItemStatus.c_str());
		}
	}

	ImGui::TextUnformatted("Current inventory (Server truth):");
	const LostArk::Shared::S2C_INVENTORY_SNAPSHOT& debugInventory = Client::CCombatHUDViewModel::Get().Get_Inventory();
	if (debugInventory.Items.empty())
	{
		ImGui::TextDisabled("(empty)");
	}
	else
	{
		for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& item : debugInventory.Items)
		{
			const Client::ITEM_DEFINITION* definition = Client::CItemCatalog::Find_ById(item.strItemId);
			ImGui::Text(
				"%s x%u",
				nullptr != definition ? definition->strDisplayName.c_str() : item.strItemId.c_str(),
				item.iQuantity);
		}
	}

	if (ImGui::CollapsingHeader("Vehicle Riding (Debug)"))
	{
		ImGui::TextDisabled(
			"H mounts the selected vehicle. A class without its rider pose uses the first catalog vehicle.");

		const HUD_PLAYER_STATE& ridingPlayer = CCombatHUDViewModel::Get().Get_Player();

		const uint32_t preferredVehicleId = CPlayerController::Get_PreferredVehicleId();

		if (ImGui::RadioButton("First available##VehicleRiding", 0u == preferredVehicleId))
		{
			CPlayerController::Set_PreferredVehicleId(0u);
		}

		for (const VEHICLE_ACTOR_ENTRY& vehicle : CActorCatalog::Get_Vehicles())
		{
			const bool_t hasRider = ridingPlayer.isValid && nullptr != vehicle.Find_Rider(ridingPlayer.eCharacterClass);
			const string label = vehicle.archetypeId + "  (" + std::to_string(vehicle.vehicleId) + ")" +
								 (hasRider ? "" : "  - no rider pose") + "##VehicleRiding" +
								 std::to_string(vehicle.vehicleId);

			if (ImGui::RadioButton(label.c_str(), vehicle.vehicleId == preferredVehicleId))
			{
				CPlayerController::Set_PreferredVehicleId(vehicle.vehicleId);
			}
		}

		ImGui::TextDisabled("Riding now: %u", ridingPlayer.iVehicleId);
	}

	Render_SequenceViewer();

	if (ImGui::CollapsingHeader("Esther Skill (Debug)"))
	{
		ImGui::TextDisabled(
			"Summon asks the Server for that Esther by name: no gauge, no roster slot,"
			" same cast and summon as Ctrl+Z/X/C. Needs a live player standing idle.");
		CPlayerController* const pEstherController = CClientUIManager::Find_ActivePlayerController();
		ImGui::BeginDisabled(nullptr == pEstherController);

		// 같은 창의 다섯 버튼이 이번 프레임의 컨트롤러를 차용한다.
		const auto summonButton = [pEstherController](const char_t* pLabel, const LostArk::Shared::ESTHER_ID esther)
		{
			if (ImGui::Button(pLabel) && nullptr != pEstherController)
			{
				(void)pEstherController->Request_DebugUseEsther(esther);
			}
		};

		summonButton("Summon Sillian", LostArk::Shared::ESTHER_ID::SILLIAN);
		ImGui::SameLine();
		summonButton("Summon Wei", LostArk::Shared::ESTHER_ID::WEI);
		ImGui::SameLine();
		summonButton("Summon Bahuntur", LostArk::Shared::ESTHER_ID::BAHUNTUR);
		ImGui::SameLine();
		summonButton("Summon Ninav", LostArk::Shared::ESTHER_ID::NINAV);
		ImGui::SameLine();
		summonButton("Summon Inanna", LostArk::Shared::ESTHER_ID::INANNA);
		ImGui::EndDisabled();

		if (nullptr == pEstherController)
		{
			ImGui::TextDisabled("No Server-driven player in this level.");
		}

		ImGui::TextDisabled("Preview replays the full-screen cutin movie (NpcCatalog cutinMovie) once.");

		// 아래 세 버튼은 표시 문구와 미리보기 ID만 다르고 상태를 캡처하지 않는다.
		const auto previewButton = [](const char_t* pLabel, const char_t* pArchetypeId)
		{
			if (ImGui::Button(pLabel))
			{
				CEstherCutinPresentationService::Debug_Preview(pArchetypeId);
			}
		};

		previewButton("Preview Sillian", "NPC_59030");
		ImGui::SameLine();
		previewButton("Preview Wei", "NPC_58700");
		ImGui::SameLine();
		previewButton("Preview Bahuntur", "NPC_59060");
	}

	if (ImGui::CollapsingHeader("Raid Boss Showcase (Debug)"))
	{
		RAID_BOSS_SHOWCASE_TUNING& showcaseTuning = CRaidBossShowcaseService::Debug_Tuning();
		ImGui::DragFloat("Yaw (deg)##Showcase", &showcaseTuning.fModelYawDegrees, 1.f, -360.f, 360.f);
		ImGui::DragFloat("Eye X / Height##Showcase", &showcaseTuning.fEyeXPerHeight, 0.01f, -2.f, 2.f);
		ImGui::DragFloat("Eye Y / Height##Showcase", &showcaseTuning.fEyeYPerHeight, 0.01f, -1.f, 3.f);
		ImGui::DragFloat("Distance / Height##Showcase", &showcaseTuning.fDistancePerHeight, 0.02f, 0.3f, 6.f);
		ImGui::DragFloat("Target Y / Height##Showcase", &showcaseTuning.fAtYPerHeight, 0.01f, 0.f, 2.f);
		ImGui::DragFloat("FOV (deg)##Showcase", &showcaseTuning.fFovDegrees, 0.5f, 10.f, 90.f);
		ImGui::DragFloat4("Rect X/Y/W/H (720p)##Showcase", &showcaseTuning.fRectX, 2.f, -400.f, 1600.f);

		if (ImGui::Button("Reset Tuning##Showcase"))
		{
			CRaidBossShowcaseService::Debug_ResetTuning();
		}

		ImGui::TextDisabled(
			"Open the raid entry popup on its Valtan tab to see the live"
			" boss; values apply immediately.");
		ImGui::Text(
			"yaw %.1f  eye(%.2f, %.2f)  dist %.2f  target %.2f  fov %.1f\n"
			"rect (%.0f, %.0f, %.0f, %.0f)",
			showcaseTuning.fModelYawDegrees,
			showcaseTuning.fEyeXPerHeight,
			showcaseTuning.fEyeYPerHeight,
			showcaseTuning.fDistancePerHeight,
			showcaseTuning.fAtYPerHeight,
			showcaseTuning.fFovDegrees,
			showcaseTuning.fRectX,
			showcaseTuning.fRectY,
			showcaseTuning.fRectWidth,
			showcaseTuning.fRectHeight);
	}

#endif
	ImGui::TextDisabled("F1: Developer Tools  |  F6: Follow/Free Camera  |  F7: Profiler");
	ImGui::End();
}
