// 레벨 이동 요청 및 카메라·플레이어·Character Select 환경 편집 창을 연결한다.
#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "imgui.h"
#include "DevTool_Manager.h"
#include "ClientUIManager.h"
#include "Gameplay/MaharakaWaterpangContract.h"
#include "PlayerCommandSink.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "Camera_Free.h"
#include "Character.h"
#include "CombatHUDViewModel.h"
#include "LevelTransitionService.h"
#include "Level_Bern.h"
#include "Level_CharacterSelect.h"
#include "Level_Development.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_Lobby.h"
#include "Level_ValtanArena.h"
#include "LobbyCommandService.h"
#include "PlayerController.h"

// 현재 도구 창에 “Level Navigation” 항목을 구성해 표시한다.

void CDeveloperLevelNavigation::Render()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.LevelNavigation");
	auto levelName = [](const LEVEL level) -> const char_t*
	{
		// 판단 1. level의 각 값에 대응하는 문자열을 여기서 선택한다. LEVEL::LOBBY에는 "Lobby"이 대응한다.
		switch (level)
		{
		case LEVEL::LOBBY:
			return "Lobby";
		case LEVEL::CHARACTER_SELECT:
			return "Character Select";
		case LEVEL::BERN:
			return "Bern";
		case LEVEL::VALTAN_ARENA:
			return "Valtan";
		case LEVEL::KOUKUSAYDON_ARENA:
			return "KoukuSaydon";
		case LEVEL::COLOSSEUM:
			return "Entrance PvP Arena";
		case LEVEL::MAHARAKA:
			return "Maharaka";
		case LEVEL::LOADING:
			return "Loading";
		case LEVEL::DEVELOPMENT:
			return "Development";
		default:
			return "Other";
		}
	};
	const LEVEL currentLevel = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	const bool_t transitionPending = CLevelTransitionService::Is_Pending();

	if (LEVEL::END != m_eDebugLevelNavigationTarget && !transitionPending &&
		currentLevel == m_eDebugLevelNavigationTarget)
	{
		m_strDebugLevelNavigationStatus =
			string("Arrived at ") + levelName(currentLevel) + " through the typed Level route.";
		m_eDebugLevelNavigationTarget = LEVEL::END;
		m_bDebugLevelNavigationDeadlineActive = false;
	}
	else if (
		LEVEL::END != m_eDebugLevelNavigationTarget && LEVEL::LOADING != currentLevel &&
		m_bDebugLevelNavigationDeadlineActive && std::chrono::steady_clock::now() >= m_DebugLevelNavigationDeadline)
	{
		const string ownerStatus =
			LEVEL::LOBBY == currentLevel ? CLevel_Lobby::Get_ProductStatus() : CLevelTransitionService::Get_Status();

		m_strDebugLevelNavigationStatus =
			"F1 route tracking timed out after 15 seconds and was unlocked. The typed owner remains authoritative; retry only after checking: " +
			ownerStatus;
		m_eDebugLevelNavigationTarget = LEVEL::END;
		m_bDebugLevelNavigationDeadlineActive = false;
	}

	ImGui::SeparatorText("Level Navigation");
	ImGui::Text("Current: %s", levelName(currentLevel));
	ImGui::SameLine();
	ImGui::TextDisabled(
		"| Pending: %s",
		LEVEL::END != m_eDebugLevelNavigationTarget ? levelName(m_eDebugLevelNavigationTarget)
													: (transitionPending ? "typed transition" : "None"));
	ImGui::TextWrapped("%s", m_strDebugLevelNavigationStatus.c_str());

	if (LEVEL::LOBBY == currentLevel)
	{
		ImGui::TextWrapped("Entry: %s", CLevel_Lobby::Get_ProductStatus().c_str());
	}

	ImGui::TextDisabled(
		"Destinations require Server approval. PvP Arena opens Colosseum directly; matchmaking remains in Bern.");

	constexpr array<pair<LEVEL, const char_t*>, 7> destinations = {{
		{LEVEL::LOBBY, "Lobby"},
		{LEVEL::CHARACTER_SELECT, "Character Select"},
		{LEVEL::BERN, "Bern"},
		{LEVEL::VALTAN_ARENA, "Valtan"},
		{LEVEL::KOUKUSAYDON_ARENA, "KoukuSaydon"},
		{LEVEL::COLOSSEUM, "Entrance PvP Arena"},
		{LEVEL::MAHARAKA, "Maharaka"},
	}};
	const float width = ImGui::GetContentRegionAvail().x;
	const int columns = width >= 660.f ? 3 : (width >= 420.f ? 2 : 1);

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##LevelNavigationDestinations", columns, ImGuiTableFlags_SizingStretchSame))
	{
		for (const auto& [target, label] : destinations)
		{
			ImGui::TableNextColumn();

			const bool_t disable = currentLevel == target || LEVEL::END != m_eDebugLevelNavigationTarget ||
								   transitionPending || LEVEL::LOADING == currentLevel ||
								   (LEVEL::LOBBY == currentLevel && !CLevel_Lobby::Can_SubmitProductCommand());

			ImGui::BeginDisabled(disable);

			if (ImGui::Button(label, ImVec2(ImGui::GetContentRegionAvail().x, 0.f)))
			{
				(void)Request(target);
			}

			ImGui::EndDisabled();
		}

		ImGui::EndTable();
	}

	if (transitionPending)
	{
		ImGui::TextDisabled("Transition owner: %s", CLevelTransitionService::Get_Status().c_str());
	}
}

#ifdef _DEBUG
void CDevTool_Manager::Render_ArenaCameraAndPlayerControls()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.CameraAndPlayer");
	const LEVEL level = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	CLevel_ValtanArena* valtan = LEVEL::VALTAN_ARENA == level ? CLevel_ValtanArena::Get_Active() : nullptr;
	CLevel_KoukuSaydonArena* kouku =
		LEVEL::KOUKUSAYDON_ARENA == level ? CLevel_KoukuSaydonArena::Get_Active() : nullptr;
	CLevel_CharacterSelect* characterSelect =
		LEVEL::CHARACTER_SELECT == level ? CLevel_CharacterSelect::Get_Active() : nullptr;
	CLevel_Bern* bern = LEVEL::BERN == level ? CLevel_Bern::Get_Active() : nullptr;
	CLevel_Development* development =
		LEVEL::DEVELOPMENT == level || LEVEL::MAHARAKA == level || LEVEL::COLOSSEUM == level
			? CLevel_Development::Get_Active(level)
			: nullptr;
	shared_ptr<CCamera_Free> camera;
	CPlayerController* controller = nullptr;
	const char* mapName = "Unavailable";

	// 판단 1. valtan의 참조를 얻은 경우에만 멤버 Get_DebugCamera에 접근한다.
	if (nullptr != valtan)
	{
		camera = valtan->Get_DebugCamera();
		controller = &valtan->Get_DebugPlayerController();
		mapName = "Valtan";
	}
	// 판단 1-1. kouku의 참조를 얻은 경우에만 멤버 Get_DebugCamera에 접근한다.
	else if (nullptr != kouku)
	{
		camera = kouku->Get_DebugCamera();
		controller = &kouku->Get_DebugPlayerController();
		mapName = "KoukuSaydon";
	}
	// 판단 1-1-1. characterSelect의 참조를 얻은 경우에만 멤버 Get_DebugCamera에 접근한다.
	else if (nullptr != characterSelect)
	{
		camera = characterSelect->Get_DebugCamera();
		mapName = "Character Select";
	}
	// 판단 1-1-1-1. bern의 참조를 얻은 경우에만 멤버 Get_DebugCamera에 접근한다.
	else if (nullptr != bern)
	{
		camera = bern->Get_DebugCamera();
		controller = &bern->Get_PlayerController();
		mapName = "Bern";
	}
	// 판단 1-1-1-1-1. development의 참조를 얻은 경우에만 멤버 Get_DebugCamera에 접근한다.
	else if (nullptr != development)
	{
		camera = development->Get_DebugCamera();
		mapName = LEVEL::MAHARAKA == level    ? "Maharaka"
				  : LEVEL::COLOSSEUM == level ? "Colosseum"
											  : "Development / Training";
	}

	// 판단 2. ‘Map Camera / Player’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (camera && ImGui::CollapsingHeader("Map Camera / Player", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Text("Current map: %s", mapName);
		/* 실제 로컬 플레이어 위치와 Server가 제시한 상호작용 영역을 표시해
		저작 트리거를 배치할 때 현재 좌표를 확인할 수 있게 한다. */
		{
			const shared_ptr<CCharacter> pDebugLocal =
				nullptr != valtan ? valtan->Get_LocalCharacter()
								  : (nullptr != kouku ? kouku->Get_LocalCharacter()
													  : (nullptr != bern ? bern->Get_LocalCharacter() : nullptr));

			if (nullptr != pDebugLocal && nullptr != pDebugLocal->Get_Transform())
			{
				float3_t vPlayer{};

				XMStoreFloat3(&vPlayer, pDebugLocal->Get_Transform()->Get_State(STATE::POSITION));
				ImGui::Text("Player world: (%.1f, %.1f, %.1f)", vPlayer.x, vPlayer.y, vPlayer.z);
			}

			const string& offered = CCombatHUDViewModel::Get().Get_InteractPromptTriggerId();
			ImGui::Text("Interact offer: %s", offered.empty() ? "(none)" : offered.c_str());
		}
#ifdef _DEBUG
		// 마하라카 워터팡 물총의 로컬 팔 덮어쓰기와 발사 clip·이펙트를 시험한다.
		if (nullptr != development && LEVEL::MAHARAKA == level)
		{
			if (const shared_ptr<CCharacter> pWaterGunLocal = development->Get_DebugLocalCharacter())
			{
				bool forced = pWaterGunLocal->Is_WaterGunPreviewForced();

				// 판단 2-1. ‘Water Gun preview arm’의 값이 실제로 바뀐 경우에만 pWaterGunLocal->Set_WaterGunPreviewForced을 호출한다.
				if (ImGui::Checkbox("Water Gun preview arm", &forced))
				{
					pWaterGunLocal->Set_WaterGunPreviewForced(forced);
				}

				for (uint32_t attack = 1u; attack <= 6u; ++attack)
				{
					const string label = "Fire " + std::to_string(attack) + "##watergun";

					if (attack > 1u)
					{
						ImGui::SameLine();
					}

					if (ImGui::Button(label.c_str()))
					{
						(void)pWaterGunLocal->Play_WaterGunAttackPreview(attack);
					}
				}
			}
		}
		/* 워터팡 패턴 버튼은 방 전체의 강제 이벤트를 Debug Server에 요청한다.
			   적중·알림·예고·공격·소리의 진행 시점은 Server가 소유한다. */
		if (nullptr != development && LEVEL::MAHARAKA == level)
		{
			const shared_ptr<IPlayerCommandSink> waterpangSink = development->Get_DebugCommandSink();
			const auto requestWaterpang = [&](const char* instanceId, const char* label)
			{
				LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK message{};

				if (0u == ++m_ArenaControls.m_WaterpangRouteRequest.sequence)
				{
					m_ArenaControls.m_WaterpangRouteRequest.sequence = 1u;
				}

				message.iRequestSequence = m_ArenaControls.m_WaterpangRouteRequest.sequence;
				message.eWorldId = LostArk::Shared::WORLD_ID::MAHARAKA;
				message.eOperation = LostArk::Shared::DEBUG_WORLD_PLAYBACK_OPERATION::PLAY_SEQUENCE;
				message.strTargetId = instanceId;

				const bool sent = waterpangSink && waterpangSink->Request_DebugWorldPlayback(message);

				m_ArenaControls.m_WaterpangRouteRequest.awaiting = sent ? message.iRequestSequence : 0u;
				m_ArenaControls.m_WaterpangRouteRequest.status =
					string(label) + (sent ? ": sent" : ": not sent (no Server connection)");
			};

			if (ImGui::Button("물벼락##waterpangdebug"))
			{
				requestWaterpang(LostArk::Shared::MAHARAKA_WATERPANG_DEBUG_WATERFALL_INSTANCE, "Waterfall");
			}

			ImGui::SameLine();

			if (ImGui::Button("워터캐논##waterpangdebug"))
			{
				requestWaterpang(LostArk::Shared::MAHARAKA_WATERPANG_DEBUG_CANNON_INSTANCE, "Water cannon");
			}

			LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT waterpangResult{};

			while (waterpangSink && waterpangSink->Consume_DebugWorldPlaybackResult(waterpangResult))
			{
				if (waterpangResult.iRequestSequence != m_ArenaControls.m_WaterpangRouteRequest.awaiting)
				{
					continue;
				}

				m_ArenaControls.m_WaterpangRouteRequest.awaiting = 0u;
				static const char* const RESULTS[] = {
					"accepted",
					"disabled (Release Server)",
					"wrong world",
					"invalid target",
					"invalid player",
					"already used",
					"rejected (countdown/intro running)",
					"stale request",
					"skipped player"};
				const auto index = static_cast<size_t>(waterpangResult.eResult);

				m_ArenaControls.m_WaterpangRouteRequest.status =
					waterpangResult.strTargetId + ": " + (index < std::size(RESULTS) ? RESULTS[index] : "unknown");
			}

			if (!m_ArenaControls.m_WaterpangRouteRequest.status.empty())
			{
				ImGui::SameLine();
				ImGui::TextUnformatted(m_ArenaControls.m_WaterpangRouteRequest.status.c_str());
			}
		}
#endif

		// 이 경로는 현재 월드의 저작 navigation으로 투영할 이동 요청을 Server에 제출한다.
		// Bern의 분리된 Bern3 갑판 위치도 같은 Debug 전용 이동 경로로 확인한다.
		if (controller)
		{
			const bool_t freeCamera = !camera->Is_FollowRequested() && !camera->Is_PresentationOverrideActive();
			ImGui::BeginDisabled(
				!freeCamera || controller->Is_DebugPlayerPlacementPending() ||
				controller->Is_DebugPlayerPlacementArmed());

			if (ImGui::Button("Move Player"))
			{
				const auto world = nullptr != valtan ? LostArk::Shared::WORLD_ID::VALTAN_ARENA
													 : (nullptr != bern ? LostArk::Shared::WORLD_ID::BERN
																		: LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA);

				if (controller->Begin_DebugPlayerPlacement(world))
				{
					camera->Set_MouseLookEnabled(false);
				}
			}

			ImGui::EndDisabled();

			if (controller->Is_DebugPlayerPlacementArmed())
			{
				ImGui::SameLine();

				if (ImGui::Button("Cancel Pick"))
				{
					controller->Cancel_DebugPlayerPlacement();
				}
			}

			ImGui::TextDisabled("F6 free camera -> Move Player -> click ground. Esc / right-click cancels.");
			ImGui::TextDisabled("Tab toggles mouse-look. Only your player moves after Server approval.");

			if (!controller->Get_DebugPlayerPlacementStatus().empty())
			{
				ImGui::TextWrapped("%s", controller->Get_DebugPlayerPlacementStatus().c_str());
			}
		}
		else
		{
			ImGui::TextDisabled("F6 toggles follow / free camera when a player is available. Tab toggles mouse-look.");
		}
	}

	m_Editors.Render_NavigationControls();

	if (nullptr != characterSelect)
	{
		m_ArenaControls.Render_CharacterSelectFloor();
	}

	Render_BalanceTestLauncher();

	if (nullptr != kouku)
	{
		CClientUIManager::Get().PlayerWindows().RenderKoukuUiPreviewControls();
	}
}
#endif

// 화면의 “Reload floor options” 항목의 입력 분기에서 Debug_ReloadFloorSwapOptions를 호출해 편집 명령을 적용한다.
#ifdef _DEBUG
void DEVELOPER_ARENA_CONTROLS::Render_CharacterSelectFloor()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.CharacterSelectFloorSwap");
	if (!ImGui::CollapsingHeader("Character Select Floor Swap", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	CLevel_CharacterSelect* characterSelect = CLevel_CharacterSelect::Get_Active();

	// 판단 1. characterSelect의 멤버 Debug_ReloadFloorSwapOptions에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == characterSelect)
	{
		ImGui::TextDisabled("Enter Character Select to change its center floor.");
		return;
	}

	ImGui::PushID("CharacterSelectFloorSwap");

	// 판단 2. ‘Reload floor options’에 선택 입력이 들어온 프레임에만 characterSelect->Debug_ReloadFloorSwapOptions을
	// 호출한다.
	if (ImGui::Button("Reload floor options"))
	{
		(void)characterSelect->Debug_ReloadFloorSwapOptions();
	}

	const auto& options = characterSelect->Debug_GetFloorSwapOptions();
	const auto findOption = [&options](const string& id)
	{
		return std::find_if(
			options.begin(),
			options.end(),
			[&id](const auto& option)
			{
				return option.id == id;
			});
	};

	if (m_strCharacterSelectFloorDraftId.empty() && !options.empty())
	{
		m_strCharacterSelectFloorDraftId = options.front().id;
	}

	const auto selected = findOption(m_strCharacterSelectFloorDraftId);
	const char* preview = selected != options.end() ? selected->label.c_str() : "Choose a floor";

	if (ImGui::BeginCombo("Floor", preview))
	{
		for (const auto& option : options)
		{
			ImGui::PushID(option.id.c_str());

			const bool isSelected = option.id == m_strCharacterSelectFloorDraftId;

			if (ImGui::Selectable(option.label.c_str(), isSelected))
			{
				m_strCharacterSelectFloorDraftId = option.id;
			}

			if (isSelected)
			{
				ImGui::SetItemDefaultFocus();
			}

			ImGui::PopID();
		}

		ImGui::EndCombo();
	}

	if (options.empty())
	{
		ImGui::TextDisabled("Reload floor options to load the available presets.");
	}

	ImGui::DragFloat3(
		"Additional offset XYZ (m)",
		&m_vCharacterSelectFloorOffsetMeters.x,
		0.01f,
		-50.f,
		50.f,
		"%.3f",
		ImGuiSliderFlags_AlwaysClamp);
	ImGui::DragFloat(
		"Additional yaw (deg)",
		&m_fCharacterSelectFloorYawDegrees,
		0.25f,
		-180.f,
		180.f,
		"%.2f",
		ImGuiSliderFlags_AlwaysClamp);
	constexpr const char* environmentNames[] = {"Source stage environment", "Center floor environment"};
	ImGui::Combo("Environment", &m_iCharacterSelectFloorEnvironment, environmentNames, IM_ARRAYSIZE(environmentNames));
	ImGui::Checkbox("Compare shader default brightness (1)", &m_bCharacterSelectFloorShaderDefaultBrightness);
	ImGui::TextDisabled("Off keeps authored brightness. On sets floor and star brightness to 1; use Apply floor.");
	ImGui::TextWrapped(
		"The preset keeps the floor at its original layer and raises only the star to clear the bridge.");
	ImGui::TextDisabled("Additional XYZ offset moves both pieces from their preset positions.");
	ImGui::BeginDisabled(findOption(m_strCharacterSelectFloorDraftId) == options.end());

	if (ImGui::Button("Apply floor"))
	{
		CHARACTER_SELECT_FLOOR_SWAP_SETTINGS settings;
		settings.offsetMeters = m_vCharacterSelectFloorOffsetMeters;
		settings.yawDegrees = m_fCharacterSelectFloorYawDegrees;
		settings.environment = static_cast<CHARACTER_SELECT_FLOOR_ENVIRONMENT>(m_iCharacterSelectFloorEnvironment);
		settings.useShaderDefaultBrightness = m_bCharacterSelectFloorShaderDefaultBrightness;
		(void)characterSelect->Debug_ApplyFloorSwap(m_strCharacterSelectFloorDraftId, settings);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Restore original floor"))
	{
		(void)characterSelect->Debug_ResetFloorSwap();
	}

	ImGui::SameLine();

	if (ImGui::Button("Reset adjustments"))
	{
		m_vCharacterSelectFloorOffsetMeters = {};
		m_fCharacterSelectFloorYawDegrees = 0.f;
		m_iCharacterSelectFloorEnvironment = 1;
		m_bCharacterSelectFloorShaderDefaultBrightness = false;
	}

	const auto& appliedId = characterSelect->Debug_GetFloorSwapSelectedId();
	const auto applied = findOption(appliedId);
	ImGui::TextWrapped(
		"Applied floor: %s",
		appliedId.empty() ? "Original layout"
						  : (applied != options.end() ? applied->label.c_str() : appliedId.c_str()));

	if (!appliedId.empty())
	{
		const auto& appliedSettings = characterSelect->Debug_GetFloorSwapSettings();
		const char* appliedEnvironment = "Unknown environment";

		switch (appliedSettings.environment)
		{
		case CHARACTER_SELECT_FLOOR_ENVIRONMENT::SOURCE_STAGE:
			appliedEnvironment = "Source stage environment";
			break;
		case CHARACTER_SELECT_FLOOR_ENVIRONMENT::CENTER_FLOOR:
			appliedEnvironment = "Center floor environment";
			break;
		}

		ImGui::Text(
			"Applied additional offset: (%.3f, %.3f, %.3f) m | yaw: %.2f deg",
			appliedSettings.offsetMeters.x,
			appliedSettings.offsetMeters.y,
			appliedSettings.offsetMeters.z,
			appliedSettings.yawDegrees);
		ImGui::Text("Applied environment: %s", appliedEnvironment);
		ImGui::Text(
			"Applied brightness: %s",
			appliedSettings.useShaderDefaultBrightness ? "Shader default 1 (comparison)"
													   : "Authored material setting (star brightness 1)");
	}

	ImGui::TextDisabled("Use Apply floor after changing the draft settings.");
	ImGui::TextWrapped("After updating presets, Reset adjustments then Apply floor.");
	ImGui::TextDisabled("Session only. Leaving this map restores the original layout.");
	ImGui::TextDisabled("Close character customization before applying or restoring a floor.");
	ImGui::TextWrapped("Baked lighting stays with the source floor; it has not been rebaked for the center position.");

	const auto& status = characterSelect->Debug_GetFloorSwapStatus();

	if (!status.empty())
	{
		ImGui::TextWrapped("%s", status.c_str());
	}

	ImGui::PopID();
}
#endif

// 호출 위치 · CDeveloperLevelNavigation::Render
// LEVEL::END 값이 eTargetLevel와 같은 경우 또는 LEVEL::LOADING 값이 currentLevel와 같은 경우 false를 반환한다. 입력 eTargetLevel와 currentLevel, LOBBY_STAGE::CHARACTER_SELECT를 Request_ThroughLobby에 전달한다.
bool_t CDeveloperLevelNavigation::Request(const LEVEL eTargetLevel)
{
	const LEVEL currentLevel = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	if (LEVEL::END == eTargetLevel || LEVEL::LOADING == currentLevel)
	{
		m_strDebugLevelNavigationStatus =
			"Level navigation is unavailable while the current Level is loading or the target is invalid.";
		return false;
	}

	if (eTargetLevel == currentLevel)
	{
		m_strDebugLevelNavigationStatus = "The selected Level is already current.";
		return false;
	}

	if (LEVEL::END != m_eDebugLevelNavigationTarget || CLevelTransitionService::Is_Pending())
	{
		m_strDebugLevelNavigationStatus = "Another Server entry or Level transition is already pending.";
		return false;
	}

	if (LEVEL::LOBBY == eTargetLevel)
	{
		if (!CLevelTransitionService::Request_Load(LEVEL::LOBBY, "f1.level-navigation.return-lobby"))
		{
			m_strDebugLevelNavigationStatus = CLevelTransitionService::Get_Status();
			return false;
		}

		m_eDebugLevelNavigationTarget = LEVEL::LOBBY;
		m_DebugLevelNavigationDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
		m_bDebugLevelNavigationDeadlineActive = true;
		m_strDebugLevelNavigationStatus =
			"Typed Lobby return staged. Gameplay Areas remain Server-authoritative and no destination admission was fabricated.";
		return true;
	}

	// 판단 1. m_strDebugLevelNavigationStatus 갱신에 필요한 eTargetLevel의 조건을 먼저 확인한다. LEVEL::CHARACTER_SELECT
	// == eTargetLevel인 경우에는 이 호출을 끝낸다.
	if (LEVEL::CHARACTER_SELECT == eTargetLevel)
	{
		return Request_ThroughLobby(currentLevel, LOBBY_STAGE::CHARACTER_SELECT, eTargetLevel, "Character Select");
	}

	if (LEVEL::BERN == eTargetLevel)
	{
		return Request_ThroughLobby(currentLevel, LOBBY_STAGE::BERN, eTargetLevel, "Bern");
	}

	if (LEVEL::VALTAN_ARENA == eTargetLevel)
	{
		return Request_ThroughLobby(currentLevel, LOBBY_STAGE::VALTAN, eTargetLevel, "Valtan");
	}

	if (LEVEL::KOUKUSAYDON_ARENA == eTargetLevel)
	{
		return Request_ThroughLobby(currentLevel, LOBBY_STAGE::KOUKU_SAYDON, eTargetLevel, "KoukuSaydon");
	}

	if (LEVEL::COLOSSEUM == eTargetLevel)
	{
		return Request_ThroughLobby(currentLevel, LOBBY_STAGE::COLOSSEUM, eTargetLevel, "Entrance PvP Arena");
	}

	if (LEVEL::MAHARAKA == eTargetLevel)
	{
		return Request_ThroughLobby(currentLevel, LOBBY_STAGE::MAHARAKA, eTargetLevel, "Maharaka");
	}

	m_strDebugLevelNavigationStatus = "The selected destination is not available in F1 Level Navigation.";

	return false;
}

// finalTarget 값을 m_eDebugLevelNavigationTarget에 기록한다. 입력 stage를 CLevel_Lobby::Submit_ProductCommand에 전달한다.
bool CDeveloperLevelNavigation::Request_ThroughLobby(
	LEVEL currentLevel, LOBBY_STAGE stage, LEVEL finalTarget, const char_t* targetName)
{
	bool_t accepted = false;

	// 판단 1. 입장 명령을 받을 서비스는 현재 레벨에 따라 다르다. 로비와 캐릭터 선택 단계가 자기 명령을 수락한 뒤에만 다음 단계로 진행한다.
	if (LEVEL::LOBBY == currentLevel)
	{
		accepted = CLevel_Lobby::Submit_ProductCommand(stage);

		if (!accepted)
		{
			m_strDebugLevelNavigationStatus = CLevel_Lobby::Get_ProductStatus();
			return false;
		}
	}
	else if (LEVEL::CHARACTER_SELECT == currentLevel)
	{
		CLevel_CharacterSelect* pCharacterSelect = CLevel_CharacterSelect::Get_Active();
		accepted = nullptr != pCharacterSelect && pCharacterSelect->Submit_StageEntry(stage);

		if (!accepted)
		{
			m_strDebugLevelNavigationStatus = nullptr != pCharacterSelect
												  ? pCharacterSelect->Get_NavigationStatus()
												  : "The active Character Select owner is unavailable.";
			return false;
		}
	}
	else
	{
		LOBBY_COMMAND_TOKEN token = INVALID_LOBBY_COMMAND_TOKEN;

		if (!CLobbyCommandService::Request(stage, token))
		{
			m_strDebugLevelNavigationStatus = CLobbyCommandService::Get_Status();
			return false;
		}

		if (!CLevelTransitionService::Request_Load(LEVEL::LOBBY, "f1.level-navigation.route-via-lobby", token))
		{
			CLobbyCommandService::Cancel(token, "F1 Level Navigation load was rejected");
			m_strDebugLevelNavigationStatus = CLevelTransitionService::Get_Status();
			return false;
		}

		accepted = true;
	}

	m_eDebugLevelNavigationTarget = finalTarget;
	m_DebugLevelNavigationDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
	m_bDebugLevelNavigationDeadlineActive = true;
	m_strDebugLevelNavigationStatus = string("Server-approved route staged for ") + targetName +
									  ". Lobby owns connection and admission; F1 does not send a packet directly.";

	return accepted;
}

bool_t CDevTool_Manager::Request_LevelNavigation(LEVEL target)
{
	return m_LevelNavigation.Request(target);
}
