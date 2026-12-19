// 양쪽 아레나의 디버그 입력과 현황을 표시하고 명령을 현재 레벨과 서버 소유자에게 전달한다.
#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "imgui.h"
#include "DevTool_Manager.h"
#include "KoukuSaydon.h"
#include "ActionWorkbenchSessions.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "ClientUIManager.h"
#include "ClientReplication.h"
#include "CombatHUDViewModel.h"
#include "KoukuEncorePlacementFile.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPatternTestService.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "NetworkPlayerCommandSink.h"
#include "PlayerController.h"
#include "ProjectDataRoot.h"
#include "ValtanBossTool.h"
#include "BalanceTool.h"
#include "WorldObjectTool.h"
#include "KoukuSaydonActionWorkbench.h"
#include "SequencerTool.h"

// “Encore yaw (degrees)” 조작을 받으면 m_RotationPreview를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
#ifdef _DEBUG

void CKoukuArenaDebugPanel::Render_EncoreRotation(CLevel_KoukuSaydonArena& arena)
{
	const auto path = CProjectDataRoot::Resolve(L"Worlds/LV_LUT_MIDNIGHTC_ED/Gameplay.world.json");
	const auto npc = arena.Debug_FindArenaBoss("BOSS_KOUKUSAYDON_BINGO_SAYDON");
	const auto load = [&]()
	{
		float savedYaw = 0.f;

		// 판단 1. CKoukuEncorePlacementFile::Save_Rotation도 path를 사용하므로 먼저 Load_Rotation의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!CKoukuEncorePlacementFile::Load_Rotation(path, savedYaw, m_RotationStatus))
		{
			return false;
		}

		m_BaselineYaw = m_TargetYaw = savedYaw;
		m_RotationLoaded = true;
		m_RotationPreview = false;

		if (npc)
		{
			npc->Set_DebugPresentationYawOffset(0.f);
		}

		m_RotationStatus = "Loaded the saved Encore rotation.";
		return true;
	};

	ImGui::SeparatorText("Bingo Encore Rotation");

	if (!m_RotationLoaded)
	{
		(void)load();
	}

	ImGui::BeginDisabled(!m_RotationLoaded);

	// 판단 2. ‘Encore yaw (degrees)’의 값이 실제로 바뀐 경우에만 m_RotationPreview에 true 값을 저장한다.
	if (ImGui::DragFloat(
			"Encore yaw (degrees)",
			&m_TargetYaw,
			.25f,
			-360.f,
			360.f,
			"%.2f",
			ImGuiSliderFlags_AlwaysClamp))
	{
		m_RotationPreview = true;
	}

	if (ImGui::Button("Save Encore Rotation"))
	{
		float savedYaw = 0.f;

		if (CKoukuEncorePlacementFile::Save_Rotation(path, m_BaselineYaw, m_TargetYaw, savedYaw, m_RotationStatus))
		{
			m_BaselineYaw = m_TargetYaw = savedYaw;
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Reload Saved Rotation"))
	{
		(void)load();
	}

	ImGui::SameLine();

	if (ImGui::Button("Reset Rotation Preview"))
	{
		m_RotationPreview = false;
		m_TargetYaw = m_BaselineYaw;

		if (npc)
		{
			npc->Set_DebugPresentationYawOffset(0.f);
		}
	}

	ImGui::EndDisabled();

	if (m_RotationPreview && npc)
	{
		npc->Set_DebugPresentationYawOffset(m_TargetYaw - npc->Get_DebugUnadjustedYawDegrees());
	}

	ImGui::TextDisabled(
		npc ? "Live authoring preview; combat keeps the Server rotation." : "Spawn Bingo Saydon to preview rotation.");

	if (!m_RotationStatus.empty())
	{
		ImGui::TextWrapped("%s", m_RotationStatus.c_str());
	}
}

void CDevTool_Manager::Render_WaveMonsterButtons(CPlayerController& controller, LEVEL arenaLevel)
{
	/* F1의 일반 몬스터 버튼 설명 자료다. trigger·spawn group·maxAlive는 tooltip에
	   보여 주고, 클릭은 정해진 버튼 명령만 Server에 제출한다. 실제 몬스터 제거·생성은
	   Server 경로가 맡으므로 아래 표시 자료가 로컬 spawn을 수행하지 않는다. */
	struct DEBUG_WAVE_MONSTER_BUTTON final
	{
		LostArk::Shared::WAVE_MONSTER_BUTTON eButton;
		const char* pLabel;
		const char* pTriggerName;
		const char* pSpawnGroupId;
		uint32_t iMaxAlive;
	};

	constexpr DEBUG_WAVE_MONSTER_BUTTON KOUKU_WAVE_MONSTER_BUTTONS[] = {
		{LostArk::Shared::WAVE_MONSTER_BUTTON::NORMAL_MONSTER_1,
		 "Normal Monster 1##KoukuWave",
		 "Book1_Monsters",
		 "spawn.kouku.book1",
		 22u},
		{LostArk::Shared::WAVE_MONSTER_BUTTON::NORMAL_MONSTER_2,
		 "Normal Monster 2##KoukuWave",
		 "Book2_Monsters",
		 "spawn.kouku.book2",
		 15u},
	};

	constexpr DEBUG_WAVE_MONSTER_BUTTON VALTAN_WAVE_MONSTER_BUTTONS[] = {
		{LostArk::Shared::WAVE_MONSTER_BUTTON::NORMAL_MONSTER_1,
		 "Normal Monster 1##ValtanWave",
		 "Stage_1",
		 "spawn.valtan.stage01",
		 10u},
		{LostArk::Shared::WAVE_MONSTER_BUTTON::NORMAL_MONSTER_2,
		 "Normal Monster 2##ValtanWave",
		 "Stage_2",
		 "spawn.valtan.stage03",
		 10u},
	};

	const auto& buttons =
		arenaLevel == LEVEL::KOUKUSAYDON_ARENA ? KOUKU_WAVE_MONSTER_BUTTONS : VALTAN_WAVE_MONSTER_BUTTONS;

	for (size_t iButton = 0; iButton < std::size(buttons); ++iButton)
	{
		const DEBUG_WAVE_MONSTER_BUTTON& button = buttons[iButton];

		if (0 != iButton)
		{
			ImGui::SameLine();
		}

		if (ImGui::Button(button.pLabel, ImVec2(160.f, 0.f)))
		{
			(void)controller.Request_DebugResummonWaveMonsters(button.eButton);
		}

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Trigger %s -> spawn group %s (max alive %u)\n"
				"Asks the Server to remove that group's live monsters and summon the wave again at its authored anchors.\n"
				"Debug only: stepping into the trigger no longer raises it.",
				button.pTriggerName,
				button.pSpawnGroupId,
				button.iMaxAlive);
		}
	}
}
#endif

NS_BEGIN(Client)
void CKoukuArenaDebugPanel::Render_Sight(CLevel_KoukuSaydonArena& arena, const CKoukuSaydonActionWorkbench* workbench)
{
	if (!m_GazeDocument)
	{
		m_GazeDocument = std::make_unique<CKoukuSaydonCompositionDocument>();
	}

	bool gazeVisible = arena.Is_DebugGazeViewVisible();
	auto bodyVisibility = CClientReplication::Get_GlobalCombatDebugVisibility();
#ifndef _DEBUG
	// Release는 진단 wire를 제출하지 않으므로 작동하지 않는 표시 스위치를 활성화하지 않는다.
	ImGui::TextWrapped(
		"Collider and sight-cone rendering is available in Debug. Release keeps the same Server judgement without debug wire rendering.");
	ImGui::BeginDisabled();
#endif
	bool bodyChanged = ImGui::Checkbox("Show boss body colliders##RealSaydon", &bodyVisibility.bBossBodyCollider);
	bodyChanged |= ImGui::Checkbox("Show player body colliders##RealSaydon", &bodyVisibility.bPlayerBodyCollider);

	if (bodyChanged)
	{
		CClientReplication::Set_GlobalCombatDebugVisibility(bodyVisibility);
	}
#ifndef _DEBUG
	ImGui::EndDisabled();
#endif
	ImGui::Separator();

	const bool useDraft = workbench && workbench->Has_Composition();

	// 판단 1. ‘Reload Saved Sight Settings’에 선택 입력이 들어온 프레임에만 m_GazeLoadAttempted에 true 값을 저장한다.
	if (!useDraft && (!m_GazeLoadAttempted || ImGui::SmallButton("Reload Saved Sight Settings")))
	{
		m_GazeLoadAttempted = true;
		m_GazeLoaded = m_GazeDocument->Reload(m_GazeStatus);
	}

	const auto* document =
		useDraft ? &workbench->Get_Composition() : (m_GazeLoaded ? &m_GazeDocument->Get_LastGood() : nullptr);
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* selected = nullptr;

	if (document)
	{
		for (const auto& logic : document->Logics)
		{
			if (logic.strJudgementKind == "GAZE_REAL_BOSS" && (!selected || logic.strLogicId == m_GazeLogicId))
			{
				selected = &logic;
			}
		}
	}

	if (selected)
	{
		m_GazeLogicId = selected->strLogicId;

		if (ImGui::BeginCombo("Sight Logic", selected->strDisplayName.c_str()))
		{
			for (const auto& logic : document->Logics)
			{
				if (logic.strJudgementKind == "GAZE_REAL_BOSS" &&
					ImGui::Selectable(
						(logic.strDisplayName + "##" + logic.strLogicId).c_str(),
						logic.strLogicId == m_GazeLogicId))
				{
					selected = &logic;
					m_GazeLogicId = logic.strLogicId;
				}
			}

			ImGui::EndCombo();
		}
	}
#ifndef _DEBUG
	ImGui::BeginDisabled();
#endif
	ImGui::Checkbox("Show player sight cone", &gazeVisible);
#ifndef _DEBUG
	ImGui::EndDisabled();
#endif
	ImGui::Checkbox("Follow Logic values", &m_FollowLogicValues);

	if (m_FollowLogicValues && selected)
	{
		m_GazeHalfAngle = static_cast<float>(selected->Region.fHalfAngleDegrees);
		m_GazeDistance =
			selected->Region.fMaxDistanceM > 0.0 ? static_cast<float>(selected->Region.fMaxDistanceM) : 30.f;
	}

	ImGui::BeginDisabled(m_FollowLogicValues);
	float fullAngle = m_GazeHalfAngle * 2.f;

	if (ImGui::SliderFloat("View angle (degrees)", &fullAngle, 2.f, 360.f))
	{
		m_GazeHalfAngle = fullAngle * .5f;
	}

	ImGui::SliderFloat("View distance (m)", &m_GazeDistance, .1f, 100.f);
	ImGui::EndDisabled();
	arena.Set_DebugGazeView(gazeVisible, m_GazeHalfAngle, m_GazeDistance);

	if (!m_GazeStatus.empty() && !useDraft)
	{
		ImGui::TextWrapped("%s", m_GazeStatus.c_str());
	}
}

// CKoukuArenaDebugPanel의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CKoukuArenaDebugPanel::CKoukuArenaDebugPanel() = default;

CKoukuArenaDebugPanel::~CKoukuArenaDebugPanel() = default;
NS_END

void CDevTool_Manager::Render_KoukuSaydonArenaControls()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.KoukuArena");
	if (!ImGui::CollapsingHeader("KoukuSaydon Arena", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	ImGui::TextDisabled(
		"Each gate asks the Server to raise its disabled boss placements, moves only your player, and points the boss HUD at that gate's boss.");
	ImGui::TextDisabled(
		"Spawned bosses wait idle. The Boss Tool (Play Isolated / Start Full Pattern) and Complete Play target the raised gate boss; a pattern plays only when the Product lists that boss body.");

	if (ETOUI(LEVEL::KOUKUSAYDON_ARENA) != CGameInstance::Get().Get_CurrentLevelID())
	{
		ImGui::TextDisabled("Enter KoukuSaydon Arena through Lobby Server admission first.");
		return;
	}

	CLevel_KoukuSaydonArena* pArena = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. pArena의 멤버 Debug_Is_MvpResultVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pArena)
	{
		ImGui::TextDisabled("KoukuSaydon Arena Level instance is unavailable.");
		return;
	}
#ifdef _DEBUG
	/* 레이드 클리어 MVP의 배치와 등장 시간을 확인하는 Debug 표본 화면이다.
	아래 버튼은 샘플 표시를 요청하며 실제 기여도 집계나 MVP 판정을 수행하지 않는다. */
	ImGui::SeparatorText("MVP Result Page (Debug)");
	ImGui::TextDisabled("Sample page: three contribution rows, three party columns, the default background.");
	ImGui::TextDisabled(
		"Intro runs 135 frames at the source movie's 40fps (3.375s); the medal strip waits 3.5s (mvp.gfx's own Setting component).");
	{
		const bool_t bMvpVisible = pArena->Debug_Is_MvpResultVisible();

		// 판단 2. ‘Play Dungeon Clear -> MVP’에 선택 입력이 들어온 프레임에만 pArena->Debug_Play_ClearThenMvp을 호출한다.
		if (ImGui::Button("Play Dungeon Clear -> MVP"))
		{
			pArena->Debug_Play_ClearThenMvp();
		}

		ImGui::SameLine();

		if (ImGui::Button(bMvpVisible ? "Replay MVP Page" : "Show MVP Page"))
		{
			pArena->Debug_Show_MvpResult();
		}

		ImGui::SameLine();

		if (ImGui::Button("Hide"))
		{
			pArena->Debug_Hide_MvpResult();
		}
	}

	/* 아래 빙고 시험 버튼은 Play1에 0~2번 셀, Play2에 3~4번 셀의 마스크를
	Server로 제출한다. 보드의 흰색·빨간색 판정 결과는 아래 HUD view model에서 읽는다. */
	if (ImGui::TreeNode("Kouku Whirlwind Hammer Transform"))
	{
		if ((m_ActionWorkbenches.KoukuPattern() || SUCCEEDED(Prepare_DebugTool(DEBUG_TOOL::SEQUENCER))) &&
			m_ActionWorkbenches.KoukuPattern())
		{
			m_ActionWorkbenches.KoukuPattern()->Render_WorldPlacementTuning(
				"KOUKUSAYDON_G1_PATTERN_24",
				"KOUKUSAYDON_G1_PATTERN_24.world.1");
		}

		ImGui::TreePop();
	}
	ImGui::SeparatorText("Bingo Board");
	ImGui::TextDisabled("Play1 paints cells 0-2, Play2 paints 3-4 and completes row 0. Only rows and columns count.");
	{
		CPlayerController& bingoController = pArena->Get_DebugPlayerController();

		if (ImGui::Button("Bingo_Play1", ImVec2(160.f, 0.f)))
		{
			(void)bingoController.Request_DebugBingoFill(0x7u, false);
		}

		ImGui::SameLine();

		if (ImGui::Button("Bingo_Play2", ImVec2(160.f, 0.f)))
		{
			(void)bingoController.Request_DebugBingoFill(0x18u, false);
		}

		ImGui::SameLine();

		if (ImGui::Button("Bingo_Reset", ImVec2(160.f, 0.f)))
		{
			(void)bingoController.Request_DebugBingoFill(0u, true);
		}

		/* 폭탄 버튼은 Server에 시험 요청만 보낸다. 표식·설치 단계와 위치는
		아래에서 복제된 Bombs를 읽으며 여기서 보드 상태를 직접 고치지 않는다. */
		if (ImGui::Button("Bingo_Bomb", ImVec2(160.f, 0.f)))
		{
			(void)bingoController.Request_DebugBingoBomb();
		}

		ImGui::SameLine();

		/* 망치 버튼은 Server에 시험 요청을 제출한다. 선택된 anchor·단계·tick은
		아래 복제 상태로 확인하며 이 UI에서 이동 경로나 적중을 판정하지 않는다. */
		if (ImGui::Button("Bingo_Hammer", ImVec2(160.f, 0.f)))
		{
			(void)bingoController.Request_DebugBingoHammer();
		}

		if ((m_pWorldObjectTool || SUCCEEDED(Prepare_DebugTool(DEBUG_TOOL::WORLD_OBJECT))) && m_pWorldObjectTool)
		{
			m_pWorldObjectTool->Render_BingoSizeTuning();
		}

		/* 일반 몬스터 시험 버튼도 같은 플레이어의 typed 요청 경로를 사용한다.
		이 패널은 트리거의 자동 발동 여부를 변경하지 않는다. */
		Render_WaveMonsterButtons(bingoController, LEVEL::KOUKUSAYDON_ARENA);

		const auto& board = CCombatHUDViewModel::Get().Get_BingoBoard();
		ImGui::TextDisabled(
			"white 0x%07X   red 0x%07X   bombs %u",
			board.iWhiteMask,
			board.iRedMask,
			static_cast<uint32_t>(board.iBombCount));

		for (uint8_t iBomb = 0u; iBomb < board.iBombCount; ++iBomb)
		{
			const auto& bomb = board.Bombs[iBomb];
			ImGui::TextDisabled(
				"  bomb %u  %s  carrier %u  x %.2f  z %.2f",
				static_cast<uint32_t>(iBomb),
				LostArk::Shared::BINGO_BOMB_PHASE::MARKED == bomb.ePhase ? "MARKED" : "PLANTED",
				static_cast<uint32_t>(bomb.iCarrierNetEntityId),
				bomb.fPositionX,
				bomb.fPositionZ);
		}

		if (LostArk::Shared::BINGO_HAMMER_PHASE::NONE != board.Hammer.ePhase)
		{
			const char* phase = LostArk::Shared::BINGO_HAMMER_PHASE::RAISED == board.Hammer.ePhase       ? "RAISED"
								: LostArk::Shared::BINGO_HAMMER_PHASE::DESCENDING == board.Hammer.ePhase ? "DESCENDING"
																										 : "SWEEPING";

			ImGui::TextDisabled(
				"  hammer anchor %d (line %d)  %s  ticks %u..%u",
				board.Hammer.iAnchor,
				board.Hammer.iAnchor / 2,
				phase,
				board.Hammer.iPhaseStartTick,
				board.Hammer.iPhaseEndTick);
		}
	}
	ImGui::Separator();
#endif
	const auto& gates = CLevel_KoukuSaydonArena::Get_DebugGates();

	/* 앞선 관문 전환이나 플레이어 배치 응답이 남아 있으면 새 요청을 막는다.
	   아래 관문 버튼은 처리 대기·현재 활성 관문·지연 사유를 함께 확인해 중복 요청을 피한다. */
	const bool_t placementPending =
		pArena->Is_DebugGatePending() || pArena->Get_DebugPlayerController().Is_DebugPlayerPlacementPending();

	ImGui::BeginDisabled(placementPending);

	if (ImGui::Button("Return to Start", ImVec2(260.f, 0.f)))
	{
		string status;
		(void)pArena->Debug_ReturnToStart(status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled("Reset this arena's bosses and entry triggers; return your player to start.");
	ImGui::BeginDisabled(placementPending);

	if (ImGui::Button(
			"3\xea\xb4\x80\xeb\xac\xb8 \xec\x9e\x85\xec\x9e\xa5 \xec\xa0\x84 \xea\xb3\xb5\xea\xb0\x84",
			ImVec2(260.f, 0.f)))
	{
		(void)pArena->Get_DebugPlayerController().Request_DebugTeleportToPosition(
			LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA,
			-17.509552f,
			25.600000f,
			960.530156f);
	}

	ImGui::EndDisabled();

	for (size_t iGate = 0u; iGate < gates.size(); ++iGate)
	{
		const CLevel_KoukuSaydonArena::KOUKU_DEBUG_GATE& gate = gates[iGate];
		ImGui::PushID(static_cast<int32_t>(iGate));

		const bool_t deferred = nullptr != gate.pDeferredReason;
		const bool_t active = iGate == pArena->Get_ActiveDebugGate();
		ImGui::BeginDisabled(deferred || active || placementPending);

		if (ImGui::Button(gate.pLabel, ImVec2(260.f, 0.f)))
		{
			string status;
			(void)pArena->Debug_ActivateGate(iGate, status);
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (deferred)
		{
			ImGui::TextDisabled("%s", gate.pDeferredReason);
		}
		else if (active)
		{
			ImGui::TextColored(
				ImVec4(0.3f, 0.85f, 0.45f, 1.f),
				"active | player (%.2f, %.2f, %.2f) | HUD %s",
				gate.vPlayerPosition.x,
				gate.vPlayerPosition.y,
				gate.vPlayerPosition.z,
				nullptr != gate.pHudFocusArchetypeId ? gate.pHudFocusArchetypeId : "(none)");
		}
		else
		{
			ImGui::TextDisabled(
				"player (%.2f, %.2f, %.2f) | HUD %s",
				gate.vPlayerPosition.x,
				gate.vPlayerPosition.y,
				gate.vPlayerPosition.z,
				nullptr != gate.pHudFocusArchetypeId ? gate.pHudFocusArchetypeId : "(none)");
		}
#ifdef _DEBUG
		if (gate.pTestPlacementId && string_view(gate.pTestPlacementId) == "boss.koukusaydon.bingo.saydon")
		{
			m_KoukuArenaDebug.Render_EncoreRotation(*pArena);
		}
#endif
		ImGui::PopID();
	}

	ImGui::BeginDisabled(placementPending);

	if (ImGui::SmallButton("Despawn Arena Bosses"))
	{
		string status;
		(void)pArena->Debug_DespawnArenaBosses(status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	const string& focus = CCombatHUDViewModel::Get().Get_BossFocusArchetype();
	ImGui::TextDisabled("HUD focus: %s", focus.empty() ? "(last primary boss)" : focus.c_str());
#ifdef _DEBUG
	ImGui::BeginDisabled(placementPending);
	if (ImGui::SmallButton("Despawn Fire Object"))
	{
		string status;
		(void)pArena->Debug_DespawnFireObjects(status);
	}
	ImGui::EndDisabled();
	// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Remove the gate-entry outer fire. Activate Gate 3 again to restore it.");
	}
#endif
	ImGui::TextDisabled(
		"Pattern test target: %s (%s)",
		CKoukuSaydonPatternTestService::Get().Get_TargetBossPlacementId().c_str(),
		CKoukuSaydonPatternTestService::Get().Get_TargetBossArchetypeId().c_str());

	if (placementPending)
	{
		ImGui::TextDisabled("Gate controls wait for all boss-spawn and player-move replies.");
	}

	ImGui::TextWrapped("%s", pArena->Get_DebugGateStatus().c_str());
	ImGui::TextWrapped("%s", pArena->Get_DebugPlayerController().Get_DebugPlayerPlacementStatus().c_str());
#ifdef _DEBUG
	if (ImGui::CollapsingHeader("Mario Controls (Debug Jump)", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::TextWrapped(
			"Mario 1/2/3/4: auto Clown. Left / Right: move along the fixed course line (release to stop). Camera / mouse cannot steer the player. Up: use an offered crossing, otherwise jump along the same line (up to 4 m / 0.6 s). Down / Shift jump: disabled. F6 free camera keeps Shift acceleration.");
		ImGui::TextWrapped("%s", pArena->Get_DebugPlayerController().Get_DebugMarioJumpStatus().c_str());
		ImGui::TextWrapped("0: return from Mario to Gate 3 through the Server-approved exit.");
		ImGui::TextWrapped("%s", pArena->Get_DebugPlayerController().Get_MarioReturnStatus().c_str());
	}

#endif
	// 판단 4. 표시값은 Workbench의 적용된 draft 또는 저장본에서 읽는다. 이 패널은
	// Logic을 저장하거나 서버 판정값을 바꾸지 않아 편집 중 draft와 충돌하지 않는다.
	if (ImGui::CollapsingHeader("Find the Real Saydon - Colliders / Sight Guide", ImGuiTreeNodeFlags_DefaultOpen))
	{
		m_KoukuArenaDebug.Render_Sight(*pArena, m_ActionWorkbenches.KoukuPattern());
	}
#ifdef _DEBUG

	/* 광기 외형은 Server 상태를 snapshot으로 받아 교체한다. 버튼은 의도만
	   제출하고 현재 형태는 복제된 값을 따라 표시한다. */
	if (ImGui::CollapsingHeader("Clown", ImGuiTreeNodeFlags_DefaultOpen))
	{
		const HUD_PLAYER_STATE& hudPlayer = CCombatHUDViewModel::Get().Get_Player();

		const bool_t isClown = LostArk::Shared::PLAYER_MADNESS_FORM::CLOWN == hudPlayer.eMadnessForm;
		CPlayerController& controller = pArena->Get_DebugPlayerController();
		int mode = static_cast<int>(hudPlayer.eKoukuHudMode);

		if (ImGui::Combo("HUD mode", &mode, "Player\0Clown\0Mario\0Dance\0Card Maze\0"))
		{
			(void)controller.Request_DebugKoukuHudMode(static_cast<LostArk::Shared::KOUKU_HUD_MODE>(mode));
		}

		ImGui::BeginDisabled(isClown || controller.Is_DebugMadnessFormPending());

		if (ImGui::Button("Change to Clown", ImVec2(160.f, 0.f)))
		{
			(void)controller.Request_DebugMadnessForm(LostArk::Shared::PLAYER_MADNESS_FORM::CLOWN);
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		// Dance도 기존 HUD mode 명령으로 요청한다. 몸체·QWER 배치는 Server snapshot이 확정한다.
		ImGui::BeginDisabled(
			LostArk::Shared::KOUKU_HUD_MODE::DANCE == hudPlayer.eKoukuHudMode ||
			controller.Is_DebugMadnessFormPending());

		if (ImGui::Button("Change to Dance", ImVec2(160.f, 0.f)))
		{
			(void)controller.Request_DebugKoukuHudMode(LostArk::Shared::KOUKU_HUD_MODE::DANCE);
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(!isClown || controller.Is_DebugMadnessFormPending());

		if (ImGui::Button("Return to Player", ImVec2(160.f, 0.f)))
		{
			(void)controller.Request_DebugMadnessForm(LostArk::Shared::PLAYER_MADNESS_FORM::NORMAL);
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::TextDisabled(
			"Madness %u / %u | form: %s",
			hudPlayer.iCurrentMadness,
			hudPlayer.iMaximumMadness,
			isClown ? "clown" : "player");

		if (!controller.Get_DebugMadnessFormStatus().empty())
		{
			ImGui::TextWrapped("%s", controller.Get_DebugMadnessFormStatus().c_str());
		}
	}
#endif
}

void CDevTool_Manager::Render_ValtanArenaControls()
{
	/* 해당 아레나 밖에서는 빈 제목이 남지 않도록 패널 전체를 숨긴다. */
	if (ETOUI(LEVEL::VALTAN_ARENA) != CGameInstance::Get().Get_CurrentLevelID())
	{
		return;
	}

	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.ValtanArena");
	ImGui::SeparatorText("Valtan Arena");
	CLevel_ValtanArena* pArena = CLevel_ValtanArena::Get_Active();

	// 판단 1. pArena의 멤버 Get_DebugPlayerController에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pArena)
	{
		ImGui::TextDisabled("Valtan Arena Level instance is unavailable.");
		return;
	}

	auto& controller = pArena->Get_DebugPlayerController();
	ImGui::BeginDisabled(controller.Is_DebugPlayerPlacementPending() || pArena->Is_DebugValtanBossCommandPending());

	// 판단 2. ‘Start Position’에 선택 입력이 들어온 프레임에만 controller.Request_DebugTeleportToPosition을 호출한다.
	if (ImGui::Button("Start Position"))
	{
		(void)controller.Request_DebugTeleportToPosition(LostArk::Shared::WORLD_ID::VALTAN_ARENA, 8.8f, 9.77f, -20.22f);
	}

	ImGui::SameLine();

	if (ImGui::Button("Before Entrance"))
	{
		(void)controller
			.Request_DebugTeleportToPosition(LostArk::Shared::WORLD_ID::VALTAN_ARENA, 125.9f, 23.0176f, -93.1f);
	}

	ImGui::SameLine();

	if (ImGui::Button("Arena Start"))
	{
		(void)controller
			.Request_DebugTeleportToPosition(LostArk::Shared::WORLD_ID::VALTAN_ARENA, 147.75f, 23.0176f, -117.25f);
	}

	if (ImGui::Button("Despawn Valtan Boss"))
	{
		string status;
		(void)pArena->Debug_DespawnValtanBoss(status);
	}

	ImGui::EndDisabled();
	ImGui::PushID("ValtanArenaState");
	m_ArenaControls.Render_ValtanState(m_ActionWorkbenches);
	ImGui::PopID();
	m_ActionWorkbenches.ValtanBoss()->Render_AxeEditor();

	if (!pArena->Get_DebugValtanBossCommandStatus().empty())
	{
		ImGui::TextWrapped("%s", pArena->Get_DebugValtanBossCommandStatus().c_str());
	}

	if (ImGui::TreeNode("Valtan Presentation Status"))
	{
		ImGui::TextWrapped("%s", pArena->Get_DebugValtanPresentationDiagnostic().c_str());
		ImGui::TextWrapped("%s", pArena->Get_SourceCinematicPreparationStatus().c_str());
		ImGui::TreePop();
	}
#ifdef _DEBUG
	ImGui::SeparatorText("Wave Monsters");
	ImGui::TextDisabled(
		"Debug builds no longer raise the Stage_1 / Stage_2 corridor waves when you step into their trigger; these buttons summon them again.");
	Render_WaveMonsterButtons(pArena->Get_DebugPlayerController(), LEVEL::VALTAN_ARENA);
#endif
}

// 발탄 서버 아레나 프리셋 선택을 그리며 입장 준비가 안 됐거나 이전 요청이 대기 중이면 조작을 비활성화한다.
void DEVELOPER_ARENA_CONTROLS::Render_ValtanPreset(
	CActionWorkbenchSessions& workbenches, bool ready, const char_t* label, LostArk::Shared::VALTAN_ARENA_PRESET preset)
{
	ImGui::BeginDisabled(!ready || workbenches.ValtanBoss()->Is_ServerArenaPresetPending());

	// 판단 1. Set_ServerArenaPreset 호출은 위젯을 그리는 모든 프레임에 실행할 작업이 아니다. SmallButton에서 입력을 받은 경우에만 반영한다.
	if (ImGui::SmallButton(label))
	{
		string submitStatus;
		const bool_t submitted = workbenches.ValtanBoss()->Set_ServerArenaPreset(preset, submitStatus);

		m_strServerArenaActiveStatus = std::move(submitStatus);

		if (submitted)
		{
			m_bServerArenaPresetStatusTracking = true;
		}
	}

	ImGui::EndDisabled();
}

// 입력 workbenches와 ready, LostArk::Shared::VALTAN_ARENA_PRESET::FRESH를 Render_ValtanPreset에 전달한다.
void DEVELOPER_ARENA_CONTROLS::Render_ValtanState(CActionWorkbenchSessions& workbenches)
{
	ImGui::SeparatorText(
		"\xEB\xB0\x9C\xED\x83\x84\x20\xEB\xB2\xBD\x20\x2F\x20\xEC\xA7\x80\xED\x98\x95\x20\xEC\x83\x81\xED\x83\x9C");
	workbenches.Ensure_Balance();
	workbenches.Ensure_ValtanBoss();

	CValtanBossTool::VALTAN_ARENA_ACTIVE_STATE state{};
	string readStatus;
	const bool_t ready = workbenches.ValtanBoss()->Get_ServerArenaActiveState(state, readStatus);

	if (m_bServerArenaPresetStatusTracking)
	{
		m_strServerArenaActiveStatus = workbenches.ValtanBoss()->Get_ServerArenaPresetStatus();
		m_bServerArenaPresetStatusTracking = workbenches.ValtanBoss()->Is_ServerArenaPresetPending();
	}

	const auto actualCheckbox = [](const char_t* label, const bool_t actual)
	{
		bool_t value = actual;
		ImGui::BeginDisabled(true);
		ImGui::Checkbox(label, &value);
		ImGui::EndDisabled();
	};

	actualCheckbox("Ordinary walls / debris sources Active##GlobalArena", state.bOrdinaryWallsActive);
	actualCheckbox("109 outer ring Active##GlobalArena", state.bOuterRingActive);
	actualCheckbox("3 o'clock floor / collision / Nav Active##GlobalArena", state.bThreeOClockFloorActive);
	actualCheckbox("9 o'clock floor / collision / Nav Active##GlobalArena", state.bNineOClockFloorActive);
	ImGui::TextDisabled(
		"Active boxes are replicated facts. Arena mutations use exact Server presets because the encounter does not admit arbitrary wall/floor combinations.");

	Render_ValtanPreset(
		workbenches,
		ready,
		"\xEC\xA0\x84\xEC\xB2\xB4\x20\xEB\xB2\xBD\x20\xEB\xB3\xB5\xEC\x9B\x90\x23\x23\x47\x6C\x6F\x62\x61\x6C\x41\x72\x65\x6E\x61\x50\x72\x65\x73\x65\x74",
		LostArk::Shared::VALTAN_ARENA_PRESET::FRESH);
	ImGui::SameLine();
	Render_ValtanPreset(
		workbenches,
		ready,
		"\xEC\x99\xB8\xEA\xB3\xBD\x20\xEB\xB2\xBD\x20\xEC\xA0\x9C\xEA\xB1\xB0\x23\x23\x47\x6C\x6F\x62\x61\x6C\x41\x72\x65\x6E\x61\x50\x72\x65\x73\x65\x74",
		LostArk::Shared::VALTAN_ARENA_PRESET::CIRCLE_WALLS_GONE);
	Render_ValtanPreset(
		workbenches,
		ready,
		"\x33\xEC\x8B\x9C\x20\xEC\xA7\x80\xED\x98\x95\x20\xEB\xB6\x95\xEA\xB4\xB4\x23\x23\x47\x6C\x6F\x62\x61\x6C\x41\x72\x65\x6E\x61\x50\x72\x65\x73\x65\x74",
		LostArk::Shared::VALTAN_ARENA_PRESET::THREE_OCLOCK_BROKEN);
	ImGui::SameLine();
	Render_ValtanPreset(
		workbenches,
		ready,
		"\x39\xEC\x8B\x9C\x20\xEC\xA7\x80\xED\x98\x95\x20\xEB\xB6\x95\xEA\xB4\xB4\x23\x23\x47\x6C\x6F\x62\x61\x6C\x41\x72\x65\x6E\x61\x50\x72\x65\x73\x65\x74",
		LostArk::Shared::VALTAN_ARENA_PRESET::NINE_OCLOCK_BROKEN);
	ImGui::SameLine();
	Render_ValtanPreset(
		workbenches,
		ready,
		"\xEC\xA0\x84\xEC\xB2\xB4\x20\xEB\xB6\x95\xEA\xB4\xB4\x20\x28\x33\xEC\x8B\x9C\x20\x2B\x20\x39\xEC\x8B\x9C\x29\x23\x23\x47\x6C\x6F\x62\x61\x6C\x41\x72\x65\x6E\x61\x50\x72\x65\x73\x65\x74",
		LostArk::Shared::VALTAN_ARENA_PRESET::BOTH_SIDES_BROKEN);
	ImGui::Text(
		"Debris actors %u | active collision %u | active nav regions %u | nav revision %llu",
		state.iDebrisActorCount,
		state.iActiveCollisionCount,
		state.iActiveNavigationRegionCount,
		static_cast<unsigned long long>(state.iNavigationRevision));

	// 판단 1. 서버 프리셋을 추적 중일 때는 이번 조회에서 실제로 받은 상태 문구가 있는지 확인한다. 빈 응답을 새 진단 내용으로 표시하지 않는다.
	if (!readStatus.empty())
	{
		ImGui::TextDisabled("%s", readStatus.c_str());
	}

	if (!m_strServerArenaActiveStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strServerArenaActiveStatus.c_str());
	}
}

// 현재 도구 창에 “Server Arena Active”, “Valtan”, “KoukuSaydon” 항목을 구성해 표시한다.
#ifdef _DEBUG
void DEVELOPER_ARENA_CONTROLS::Render_ServerState(CActionWorkbenchSessions& workbenches)
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.ServerArena");
	if (!ImGui::CollapsingHeader("Server Arena Active"))
	{
		return;
	}

	ImGui::TextDisabled(
		"Shared control for Effect Resource, Boss, Map, UI and Workbench. Values are replicated Server actual state.");

	if (!ImGui::BeginTabBar("##ServerArenaActiveTabs"))
	{
		return;
	}

	// 판단 1. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
	if (ImGui::BeginTabItem("Valtan"))
	{
		if (ETOUI(LEVEL::VALTAN_ARENA) != CGameInstance::Get().Get_CurrentLevelID())
		{
			ImGui::TextDisabled(
				"Enter Valtan from Lobby. No local wall, debris, collision or NavCell fallback exists.");
		}
		else
		{
			ImGui::PushID("SharedValtanArenaState");
			Render_ValtanState(workbenches);
			ImGui::PopID();
		}

		ImGui::EndTabItem();
	}

	if (ImGui::BeginTabItem("KoukuSaydon"))
	{
		if (ETOUI(LEVEL::KOUKUSAYDON_ARENA) != CGameInstance::Get().Get_CurrentLevelID())
		{
			ImGui::TextDisabled(
				"Enter KoukuSaydon Arena through Server admission. Stage controls never move a local Character directly.");
		}
		else if (CLevel_KoukuSaydonArena* pKoukuArena = CLevel_KoukuSaydonArena::Get_Active())
		{
			const auto& stageMarkers = pKoukuArena->Get_StageMarkers();
			ImGui::Text("Runtime-projected stages (%zu)", stageMarkers.size());
			ImGui::TextDisabled(
				"SL identities come from the published StageMarkers document; no Mario/gate meaning or local coordinate is inferred.");

			if (stageMarkers.empty())
			{
				ImGui::TextDisabled("No admitted KoukuSaydon StageMarkers are available in this Level instance.");
			}

			for (const auto& marker : stageMarkers)
			{
				string stageLabel = marker.strSourceLevelId;
				const size_t separator = stageLabel.find_last_of('_');

				if (string::npos != separator && separator + 1u < stageLabel.size())
				{
					stageLabel = stageLabel.substr(separator + 1u);
				}

				const string buttonLabel = stageLabel + "##KoukuStageTeleport_" + marker.strPlacementId;
				const bool_t sequenceExhausted = 0u == m_iNextKoukuStageTeleportRequestSequence;
				ImGui::BeginDisabled(sequenceExhausted);

				if (ImGui::SmallButton(buttonLabel.c_str()))
				{
					const uint32_t requestSequence = m_iNextKoukuStageTeleportRequestSequence;

					if ((numeric_limits<uint32_t>::max)() == m_iNextKoukuStageTeleportRequestSequence)
					{
						m_iNextKoukuStageTeleportRequestSequence = 0u;
					}
					else
					{
						++m_iNextKoukuStageTeleportRequestSequence;
					}

					(void)pKoukuArena->Request_StageTeleport(
						requestSequence,
						marker.strPlacementId,
						m_strKoukuStageTeleportStatus);
				}

				ImGui::EndDisabled();
				ImGui::SameLine();
				ImGui::TextWrapped("%s | %s", marker.strDisplayNameKo.c_str(), marker.strPlacementId.c_str());
			}

			if (0u == m_iNextKoukuStageTeleportRequestSequence)
			{
				m_strKoukuStageTeleportStatus =
					"KoukuSaydon stage teleport request sequence is exhausted; restart the Client before another request.";
			}
		}
		else
		{
			ImGui::TextDisabled("KoukuSaydon Arena is selected, but its active Level instance is unavailable.");
		}

		ImGui::TextWrapped("%s", m_strKoukuStageTeleportStatus.c_str());
		ImGui::EndTabItem();
	}

	ImGui::EndTabBar();
}
#endif
