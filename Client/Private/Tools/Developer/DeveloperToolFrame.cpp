// 제품용 ImGui와 개발 도구를 한 프레임에 제출한다. 월드 제출과 제품 글자의 순서는 MainApp이 정한다.
#include "imgui.h"
#include "Network/PacketType.h"
#include "Client_StdDefines.h"
#include "ClientPresentationResources.h"
#include "DevTool_Manager.h"
#include "RenderingWorkbench.h"
#include "ClientUIManager.h"
#include "ActionWorkbenchSessions.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "ImGuiLayer.h"
#include "UIInputRouter.h"
#include "UI_Sprite.h"
#include "ChatWindowView.h"
#include "MapEditorWorkspaceService.h"
#include "NetworkManager.h"
#include "RenderingBenchmark.h"
#include "GuideAITool.h"
#include "MaharakaAITool.h"
#include "MapTool.h"
#include "WorldObjectTool.h"
#include "WorldLevelTool.h"
#include "WorldSceneTool.h"
#include "Effect_Tool.h"
#include "Effect_Tool_V2.h"
#include "Animation_Tool.h"
#include "ValtanActionWorkbench.h"
#include "KoukuSaydonActionWorkbench.h"
#include "BalanceTool.h"
#include "ValtanBossTool.h"
#include "KoukuSaydonBossTool.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "CameraTool.h"
#include "SequencerTool.h"
#include "CharacterActionWorkbench.h"
#include "Level_Bern.h"
#include "Level_CharacterSelect.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "Level_Development.h"
#include "ClientReplication.h"
#include "WorldSequencePlayer.h"

#ifdef _DEBUG

// Debug HUD 도구의 class 이름을 고른다. 미지원 enum은 도구의 Default 그룹으로 연결한다.
// 호출 위치 · CDevTool_Manager::Render_ProductOverlays
const char_t* CDevTool_Manager::Resolve_HUDLayoutClassId(const CHARACTER_CLASS_ID characterClass)
{

	// 판단 1. characterClass의 각 값에 대응하는 문자열을 여기서 선택한다. CHARACTER_CLASS_ID::LANCE_MASTER에는 "LanceMaster"이
	// 대응한다.
	switch (characterClass)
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
	default:
		return "Default";
	}
}
#endif

// ImGui 레이어가 준비된 프레임에서 제품 오버레이와 개발 도구 창들의 렌더 순서를 진행한다.
void CDevTool_Manager::Render()
{
	// 판단 1. m_pImGuiLayer의 멤버 EndFrame에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pImGuiLayer)
	{
		return;
	}

	// Engine::CProfilerScope frame(CGameInstance::Get().Get_Profiler(), "ImGui.BuildAndSubmit");
	Render_ProductOverlays();
	m_pRenderingWorkbench->UpdateMeasurement();

	if (IsHubVisible())
	{
		Render_ToolWindows();
	}

	Render_Profiler();

	if (m_KoukuCompletePlay.Should_DrawBingoHammerColliders())
	{
		if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
		{
			arena->Debug_DrawBingoHammerColliders();
		}
	}

	// Engine::CProfilerScope cpu(CGameInstance::Get().Get_Profiler(), "ImGui.BackendSubmit");
	// Engine::CProfilerGpuScope gpu(CGameInstance::Get().Get_Profiler(), "ImGui.BackendSubmit");
	m_pImGuiLayer->EndFrame();
}

// 각 제품·디버그 도구의 창 렌더러를 현재 빌드 및 표시 상태에 따라 호출한다.
void CDevTool_Manager::Render_ToolWindows()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "ImGui.DeveloperTools");
	Render_DeveloperTools();
#ifdef _DEBUG
	Render_WorldTools();
#endif
	Render_MaharakaAI();
	Render_GuideAI();
	Render_ColosseumAI();
#ifdef _DEBUG
	Render_MapWorkspace();
#endif
	Render_Animation();
	// 이번 프레임의 카테고리 전환을 먼저 적용한 뒤 독립 V1 창의 timeline/resources 표시를 결정한다.
	Render_Sequencer();
	Render_EffectV1();
	Render_EffectV2();
	Render_RenderingAndLayout();
	Render_Balance();
	Render_ValtanBoss();
	Render_KoukuBoss();
#ifdef _DEBUG
	Render_ValtanLogic();
	Render_DebugInspectors();
#endif
}

// RequestFocus에 DEBUG_TOOL::NONE를 넘겨 요청을 제출한다.
void CDevTool_Manager::Focus_ToolWindow(DEBUG_TOOL tool)
{
	if (PendingFocus() == tool)
	{
		ImGui::SetNextWindowFocus();
		RequestFocus(DEBUG_TOOL::NONE);
	}
}

void CDevTool_Manager::Render_ProductOverlays()
{
	// Lobby 제품 sprite는 Update_LobbyButtons가 갱신하고 앞선 엔진 렌더 경로가 그린다.
#ifdef _DEBUG
	const HUD_PLAYER_STATE& hudPlayer = CCombatHUDViewModel::Get().Get_Player();
	const uint32_t hudLevel = CGameInstance::Get().Get_CurrentLevelID();
	const bool_t supportsAuthoredHUD = ETOUI(LEVEL::CHARACTER_SELECT) == hudLevel ||
									   ETOUI(LEVEL::DEVELOPMENT) == hudLevel || ETOUI(LEVEL::BERN) == hudLevel ||
									   ETOUI(LEVEL::VALTAN_ARENA) == hudLevel;
	const bool_t skillWindowOpenForPreview = CClientUIManager::Get().PlayerWindows().Is_SkillWindowOpen();
	// 캐릭터 생성·제품 presentation이 화면을 차지하면 아래 class HUD를 숨긴다.
	const auto* selection = hudLevel == ETOUI(LEVEL::CHARACTER_SELECT) ? CLevel_CharacterSelect::Get_Active() : nullptr;
	const bool_t isCharSelectOverlayOpen = selection && selection->Is_ProductPresentationOpen();
	if (!CUIInputRouter::Get().Is_CinematicSuppressed() && hudPlayer.isValid && supportsAuthoredHUD &&
		!skillWindowOpenForPreview && !isCharSelectOverlayOpen)
	{
		m_Editors.Render_HUDPreview(Resolve_HUDLayoutClassId(hudPlayer.eCharacterClass));
	}
#endif
#ifdef _DEBUG
	m_Editors.Render_NavigationOverlay();
#endif
	if (m_Presentation.Find_RaidPlayer())
	{
		m_Presentation.Find_RaidPlayer()->Render_Debug();
	}
}

// 월드 레벨 도구와 월드 장면 도구의 렌더를 같은 개발 도구 프레임에서 진행한다.
#ifdef _DEBUG
void CDevTool_Manager::Render_WorldTools()
{
	Render_WorldLevelTool();
	Render_WorldSceneTool();
}
#endif

// SetInputOwner에 DEBUG_TOOL::MAHARAKA_AI를 인자로 전달한다.
void CDevTool_Manager::Render_MaharakaAI()
{
	if (m_Editors.Maharaka() && IsWindowVisible(DEBUG_TOOL::MAHARAKA_AI))
	{
		Focus_ToolWindow(DEBUG_TOOL::MAHARAKA_AI);
		m_Editors.Maharaka()->Render();

		// 판단 1. 마하라카 도구를 표시하는 동안에도 상호작용은 요청이 발생한 프레임에만 소비한다. 창이 열렸다는 상태와 명령 입력을 구별한다.
		if (m_Editors.Maharaka()->Consume_InteractionRequest())
		{
			SetInputOwner(DEBUG_TOOL::MAHARAKA_AI);
		}

		if (!m_Editors.Maharaka()->Is_Open())
		{
			Set_DebugToolVisible(DEBUG_TOOL::MAHARAKA_AI, false);
		}
	}
}

void CDevTool_Manager::Render_GuideAI()
{
	// 판단 1. 가이드 AI 디버그 창에 현재 Area와 서버 안내 상태를 연결해 그리고 편집기의 포커스·월드 배치 지점 선택 요청을 입력 담당자에게 전달한다.
	if (m_Editors.Guide())
	{
		if (IsWindowVisible(DEBUG_TOOL::GUIDE_AI))
		{
			const LostArk::Shared::S2C_GUIDE_STATE* guideState = nullptr;
			const auto guideLevel = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

			if (guideLevel == LEVEL::BERN)
			{
				if (auto* level = CLevel_Bern::Get_Active())
				{
					guideState = level->Get_GuideState();
				}
			}
			else if (guideLevel == LEVEL::VALTAN_ARENA)
			{
				if (auto* level = CLevel_ValtanArena::Get_Active())
				{
					guideState = level->Get_GuideState();
				}
			}
			else if (guideLevel == LEVEL::KOUKUSAYDON_ARENA)
			{
				if (auto* level = CLevel_KoukuSaydonArena::Get_Active())
				{
					guideState = level->Get_GuideState();
				}
			}

			m_Editors.Guide()->Set_RuntimeState(guideState);
			m_Editors.Guide()->Set_ActiveArea(Find_WorldLevelAreaId());
			Focus_ToolWindow(DEBUG_TOOL::GUIDE_AI);
			m_Editors.Guide()->Render();

			if (m_Editors.Guide()->Consume_InteractionRequest())
			{
				SetInputOwner(DEBUG_TOOL::GUIDE_AI);
			}

			if (m_Editors.Guide()->Consume_PlacementPickRequest())
			{
#ifdef _DEBUG
				m_WorldPicking.m_bWorldMeshPickArmed = false;
#endif
				if (auto* bern = CLevel_Bern::Get_Active())
				{
					bern->Get_PlayerController().Cancel_DebugPlayerPlacement();
				}

				if (auto* arena = CLevel_ValtanArena::Get_Active())
				{
					arena->Get_DebugPlayerController().Cancel_DebugPlayerPlacement();
				}

				if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
				{
					arena->Get_DebugPlayerController().Cancel_DebugPlayerPlacement();
				}

				if (auto* select = CLevel_CharacterSelect::Get_Active())
				{
					select->Get_DebugPlayerController().Cancel_DebugPlayerPlacement();
				}

				m_WorldPicking.m_eWorldLevelPickOwner = DEBUG_TOOL::GUIDE_AI;
				SetInputOwner(DEBUG_TOOL::GUIDE_AI);
				m_WorldPicking.Arm_Placement(CGameInstance::Get().Get_CurrentLevelID());
			}

			if (!m_Editors.Guide()->Is_Open())
			{
				Set_DebugToolVisible(DEBUG_TOOL::GUIDE_AI, false);
			}
		}
	}
}

void CDevTool_Manager::Render_ColosseumAI()
{
	// 판단 1. 콜로세움은 현재 Level 소유 복제 view만 빌려 안내한다. 워터팡 설정 요청은 보내지 않는다.
	if (m_Editors.Maharaka() && IsWindowVisible(DEBUG_TOOL::COLOSSEUM_AI))
	{
		bool open = true;
		auto* level = CLevel_Development::Get_Active(LEVEL::COLOSSEUM);

		Focus_ToolWindow(DEBUG_TOOL::COLOSSEUM_AI);
		m_Editors.Maharaka()->Render_ColosseumGuide(
			level && CNetworkManager::Get().Is_Connected() ? &level->Get_Replication() : nullptr,
			open);

		if (m_Editors.Maharaka()->Consume_InteractionRequest())
		{
			SetInputOwner(DEBUG_TOOL::COLOSSEUM_AI);
		}

		if (!open)
		{
			Set_DebugToolVisible(DEBUG_TOOL::COLOSSEUM_AI, false);
		}
	}
}

#ifdef _DEBUG
void CDevTool_Manager::Render_MapWorkspace()
{
	// 판단 1. Workbench shell은 선택한 boss session 하나를 표시한다. 다른 도구 창과 각각의 초안 소유권은 독립적으로 유지한다.
	if (IsWindowVisible(DEBUG_TOOL::MAP) && nullptr != m_ToolWorkspace.Find_Map())
	{
		Focus_ToolWindow(DEBUG_TOOL::MAP);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Map.Build");
			m_ToolWorkspace.Find_Map()->Render();
		}
	}

	// 판단 2. 통합 Save 버튼에 초안 변경 상태를 전달하고 요청된 저작 저장을 수행한다. 이 경로는 publisher를 실행하지 않는다.
	if (nullptr != m_ToolWorkspace.Find_Map() && m_ToolWorkspace.Find_Map()->Is_IntegratedCutsceneViewOpen())
	{
		// 이 통합 저장은 현재 host가 쿠크 composition일 때만 소유한다. 발탄은 자체 분할 저작 저장 경로를 사용한다.
		const bool_t koukuHosted = m_ToolWorkspace.Find_Map()->Get_HostedCompositionSession() ==
								   static_cast<ICompositionWorkbenchSession*>(m_ActionWorkbenches.Sequence());
		const bool_t sequenceDirty =
			koukuHosted && m_ActionWorkbenches.Sequence() && m_ActionWorkbenches.Sequence()->Is_Dirty();

		// WorldObjectTool의 Area는 쿠크로 고정되어 있다. 발탄을 host한 저장에서 쿠크 오브젝트 문서를 함께 쓰지 않게 제한한다.
		const bool_t objectDirty = koukuHosted && m_pWorldObjectTool && m_pWorldObjectTool->Is_Dirty();
		string integratedStatus;

		if (m_ToolWorkspace.Find_Map()->Consume_IntegratedSaveRequest())
		{
			// 각 초안을 순서대로 저장한다. 뒤 저장이 실패해도 앞에서 성공한 원본 저장을 이 함수가 되돌리지는 않는다.
			bool_t saved = true;

			if (sequenceDirty && m_ActionWorkbenches.Sequence())
			{
				saved = m_ActionWorkbenches.Sequence()->Save(integratedStatus) && saved;
			}

			if (objectDirty && m_pWorldObjectTool && m_pWorldObjectTool->Is_Dirty())
			{
				// false는 저작 원본 저장만 의미한다. Area 게시와 연결된 전투 패턴 게시는 별도 명시 동작으로 남긴다.
				saved = m_pWorldObjectTool->Save_Source(false) && saved;
			}

			if (integratedStatus.empty())
			{
				integratedStatus = saved ? "Saved authoring sources. Runtime data was not published."
										 : "Save failed; the existing authoring edits are preserved.";
			}
		}

		m_ToolWorkspace.Find_Map()->Set_IntegratedSaveState(sequenceDirty, objectDirty, std::move(integratedStatus));
	}

	// 판단 3. MapTool을 먼저 그린 뒤 이번 프레임에 이미 연 session을 shell에 알려 중복 창 생성을 막는다.
	if (nullptr != m_ActionWorkbenches.Sequencer())
	{
		// 고정 session 대신 현재 편집 Area에서 실제 host한 composition·object session을 넘긴다.
		m_ActionWorkbenches.Sequencer()->Suppress_SessionFrameThisFrame(
			nullptr != m_ToolWorkspace.Find_Map() ? m_ToolWorkspace.Find_Map()->Get_HostedCompositionSession()
												  : nullptr,
			nullptr != m_ToolWorkspace.Find_Map() ? m_ToolWorkspace.Find_Map()->Get_HostedObjectSession() : nullptr);
	}

	Render_MapEffectPlacementMarker();
}
#endif

void CDevTool_Manager::Render_Animation()
{
	// 판단 1. 두 구성의 Animation 창은 같은 preview backend를 사용하고 실제 상호작용으로 입력 소유권을 되찾는다.
	if (IsWindowVisible(DEBUG_TOOL::ANIMATION) && nullptr != m_ToolWorkspace.Find_Animation())
	{
		Focus_ToolWindow(DEBUG_TOOL::ANIMATION);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Animation.Build");
			m_ToolWorkspace.Find_Animation()->Render();
		}

		if (m_ToolWorkspace.Find_Animation()->Consume_AuthoringInteraction())
		{
			SetInputOwner(DEBUG_TOOL::ANIMATION);
		}
	}
}

void CDevTool_Manager::Render_EffectV1()
{
	// 판단 1. 명시적으로 연 V1/V2 창은 두 구성에서 같은 도구 인스턴스로 렌더하고 입력 소유자를 갱신한다.
	if (IsWindowVisible(DEBUG_TOOL::EFFECT) && m_ToolWorkspace.Find_Effect())
	{
		Focus_ToolWindow(DEBUG_TOOL::EFFECT);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.EffectV1.Build");
			m_ToolWorkspace.Find_Effect()->Render(!Is_EffectSequencerVisible());
		}

		if (m_ToolWorkspace.Find_Effect()->Consume_AuthoringInteraction())
		{
			SetInputOwner(DEBUG_TOOL::EFFECT);
		}
	}
}

// SetInputOwner에 DEBUG_TOOL::EFFECT_V2를 인자로 전달한다.
void CDevTool_Manager::Render_EffectV2()
{
	if (IsWindowVisible(DEBUG_TOOL::EFFECT_V2) && m_ToolWorkspace.Find_EffectV2())
	{
		Focus_ToolWindow(DEBUG_TOOL::EFFECT_V2);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.EffectV2.Build");
			m_ToolWorkspace.Find_EffectV2()->Render();
		}

		if (m_ToolWorkspace.Find_EffectV2()->Consume_AuthoringInteraction())
		{
			SetInputOwner(DEBUG_TOOL::EFFECT_V2);
		}
	}
}

void CDevTool_Manager::Render_RenderingAndLayout()
{
	if (IsWindowVisible(DEBUG_TOOL::RENDERING))
	{
		Focus_ToolWindow(DEBUG_TOOL::RENDERING);

		if (m_pRenderingWorkbench->Render())
		{
			Set_DebugToolVisible(DEBUG_TOOL::RENDERING, false);
		}
	}
#ifdef _DEBUG
	// 판단 1. UI 저작 창도 기존 HUDLayoutTool 소유자를 그린다. 제품 sprite의 생성·갱신 경로를 추가하지 않는다.
	if (IsWindowVisible(DEBUG_TOOL::UI))
	{
		m_Editors.Render_HUDLayout(
			[this]()
			{
				Focus_ToolWindow(DEBUG_TOOL::UI);
			});
	}
#endif
}

void CDevTool_Manager::Render_Sequencer()
{
	// Effect V1/V2도 같은 World Object Motion을 값 identity로 연다. Effect 문서를 저장/교체하지 않는다.
	COMPOSITION_ANIMATION_RESOURCE motion;

	if (auto* effect = m_ToolWorkspace.Find_Effect(); effect && effect->Consume_WorldMotionRequest(motion))
	{
		Open_WorldMotion(motion);
	}

	if (auto* effect = m_ToolWorkspace.Find_EffectV2(); effect && effect->Consume_WorldMotionRequest(motion))
	{
		Open_WorldMotion(motion);
	}

	if (IsWindowVisible(DEBUG_TOOL::SEQUENCER) && nullptr != m_ActionWorkbenches.Sequencer())
	{
		Focus_ToolWindow(DEBUG_TOOL::SEQUENCER);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(),
			// "ImGui.Tool.Composition.Build");
			m_ActionWorkbenches.Sequencer()->Render();
		}

		if (m_ActionWorkbenches.Character() && m_ActionWorkbenches.Character()->Consume_InteractionRequest() &&
			m_ActionWorkbenches.Sequencer()->Get_SelectedTarget() == COMPOSITION_WORKBENCH_TARGET::CHARACTER)
		{
			SetInputOwner(DEBUG_TOOL::SEQUENCER);
		}

		if (Is_EffectSequencerVisible() && m_ToolWorkspace.Find_Effect()->Consume_AuthoringInteraction())
		{
			SetInputOwner(DEBUG_TOOL::SEQUENCER);
		}

		if (m_pWorldObjectTool && m_pWorldObjectTool->Consume_InteractionRequest() &&
			m_ActionWorkbenches.Sequencer()->Get_SelectedTarget() == COMPOSITION_WORKBENCH_TARGET::WORLD_OBJECT)
		{
			SetInputOwner(DEBUG_TOOL::WORLD_OBJECT);
		}

		if (!m_ActionWorkbenches.Sequencer()->Is_Open())
		{
			Set_DebugToolVisible(DEBUG_TOOL::SEQUENCER, false);
		}
	}

	// 판단 1. 두 Workbench의 오브젝트 편집 요청을 실제 WorldObjectTool로 연결한다. 임시 배치는 값으로 변환해 넘기고 결과 상태를 원래 요청자에게 돌려준다.
	for (auto* workbench : {m_ActionWorkbenches.KoukuPattern(), m_ActionWorkbenches.Sequence()})
	{
		KOUKU_WORLD_OBJECT_EDIT_REQUEST request;

		// 판단 1-1. workbench의 멤버 Notify_WorldObjectEditResult에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!workbench || !workbench->Consume_WorldObjectEditRequest(request))
		{
			continue;
		}

		string status;

		if (FAILED(Open_DebugTool(DEBUG_TOOL::WORLD_OBJECT)) || !m_pWorldObjectTool)
		{
			status = "Object Tool is unavailable. Existing authoring edits are preserved.";
		}
		else
		{
			optional<CWorldSequencePlayer::OBJECT_PLACEMENT> placement;

			if (request.PreviewPlacement)
			{
				const auto& value = *request.PreviewPlacement;
				placement = CWorldSequencePlayer::OBJECT_PLACEMENT{
					{float(value.Position[0]), float(value.Position[1]), float(value.Position[2])},
					{float(value.RotationDegrees[0]), float(value.RotationDegrees[1]), float(value.RotationDegrees[2])},
					{float(value.Scale[0]), float(value.Scale[1]), float(value.Scale[2])}};
			}

			(void)m_pWorldObjectTool->Open_ObjectMotion(
				request.strObjectId,
				request.strMotionInstanceId,
				status,
				placement,
				request.strPatternId,
				request.strOccurrenceId,
				request.bSequenceWorkspace,
				request.bExplicitPlacement,
				request.bFocusAnimationClips);
		}

		workbench->Notify_WorldObjectEditResult(std::move(status));
	}
}

void CDevTool_Manager::Render_Balance()
{
	// 판단 1. 밸런스 창이 열려 있고 워크벤치가 준비됐을 때만 해당 편집 UI를 그린다.
	if (IsWindowVisible(DEBUG_TOOL::BALANCE) && nullptr != m_ActionWorkbenches.Balance())
	{
		Focus_ToolWindow(DEBUG_TOOL::BALANCE);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Balance.Build");
			m_ActionWorkbenches.Balance()->Render();
		}
	}
}

// 입력 selection와 status를 m_ActionWorkbenches.Open_BossTimeline에 전달한다.
string CDevTool_Manager::Open_BossTimeline(const BOSS_TIMELINE_SELECTION& selection)
{
	if (FAILED(Activate_DebugTool(DEBUG_TOOL::SEQUENCER, true)))
	{
		return "The sequencer could not be opened.";
	}

	string status;

	m_ActionWorkbenches.Open_BossTimeline(selection, status);

	return status;
}

void CDevTool_Manager::Render_ValtanBoss()
{
	// 판단 1. 발탄 보스 창이 열려 있고 담당 도구가 있을 때만 보스 패널을 그린다.
	if (IsWindowVisible(DEBUG_TOOL::VALTAN_BOSS) && nullptr != m_ActionWorkbenches.ValtanBoss())
	{
		Focus_ToolWindow(DEBUG_TOOL::VALTAN_BOSS);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(),
			// "ImGui.Tool.ValtanBoss.Build");
			m_ActionWorkbenches.ValtanBoss()->Render();
		}

		if (const auto selection = m_ActionWorkbenches.ValtanBoss()->Consume_TimelineOpenRequest())
		{
			m_ActionWorkbenches.ValtanBoss()->Set_TimelineOpenStatus(Open_BossTimeline(*selection));
		}

		if (!m_ActionWorkbenches.ValtanBoss()->Is_Open())
		{
			Set_DebugToolVisible(DEBUG_TOOL::VALTAN_BOSS, false);
		}
	}
}

void CDevTool_Manager::Render_KoukuBoss()
{
	// 판단 1. 쿠크 보스 창이 열려 있고 담당 도구가 있을 때만 쿠크 보스 패널을 그린다.
	if (IsWindowVisible(DEBUG_TOOL::KOUKU_SAYDON_BOSS) && nullptr != m_ActionWorkbenches.KoukuBoss())
	{
		Focus_ToolWindow(DEBUG_TOOL::KOUKU_SAYDON_BOSS);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.KoukuBoss.Build");
			m_ActionWorkbenches.KoukuBoss()->Render();
		}

		if (const auto selection = m_ActionWorkbenches.KoukuBoss()->Consume_TimelineOpenRequest())
		{
			m_ActionWorkbenches.KoukuBoss()->Set_TimelineOpenStatus(Open_BossTimeline(*selection));
		}

		if (!m_ActionWorkbenches.KoukuBoss()->Is_Open())
		{
			Set_DebugToolVisible(DEBUG_TOOL::KOUKU_SAYDON_BOSS, false);
		}
	}
}

// Set_DebugToolVisible에 DEBUG_TOOL::VALTAN_LOGIC_PATTERN, false를 인자로 전달한다.
#ifdef _DEBUG
void CDevTool_Manager::Render_ValtanLogic()
{
	if (IsWindowVisible(DEBUG_TOOL::VALTAN_LOGIC_PATTERN) && nullptr != m_ActionWorkbenches.ValtanBoss())
	{
		Focus_ToolWindow(DEBUG_TOOL::VALTAN_LOGIC_PATTERN);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(),
			// "ImGui.Tool.ValtanBoss.Render_LogicPatternWindow");
			m_ActionWorkbenches.ValtanBoss()->Render_LogicPatternWindow();
		}

		if (!m_ActionWorkbenches.ValtanBoss()->Is_LogicPatternOpen())
		{
			Set_DebugToolVisible(DEBUG_TOOL::VALTAN_LOGIC_PATTERN, false);
		}
	}
}
#endif

// 카메라·프로파일러 등 현재 열린 검사 창을 찾아 각 도구의 UI 렌더를 진행한다.
#ifdef _DEBUG
void CDevTool_Manager::Render_DebugInspectors()
{
	if (IsWindowVisible(DEBUG_TOOL::CAMERA) && nullptr != m_ToolWorkspace.Find_Camera())
	{
		Focus_ToolWindow(DEBUG_TOOL::CAMERA);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Camera.Build");
			m_ToolWorkspace.Find_Camera()->Render();
		}
	}

	if (IsWindowVisible(DEBUG_TOOL::EQUIPMENT))
	{
		m_Editors.Render_Equipment(
			[this]()
			{
				Focus_ToolWindow(DEBUG_TOOL::EQUIPMENT);
			},
			[this]()
			{
				return InputOwner() == DEBUG_TOOL::EQUIPMENT;
			});
	}

	Render_ProfilerDiagnostics(
		[this]()
		{
			return SUCCEEDED(Open_DebugTool(DEBUG_TOOL::PROFILER));
		});
}
#endif

// Render_ProfilerWindow에 m_Presentation.Profiles를 인자로 전달한다.
void CDevTool_Manager::Render_Profiler()
{
	if (Is_ProfilerWindowVisible(IsHubVisible() && IsWindowVisible(DEBUG_TOOL::PROFILER)))
	{
		Focus_ToolWindow(DEBUG_TOOL::PROFILER);

		if (Render_ProfilerWindow(
				m_Presentation.Profiles,
				[this]() -> CRenderingBenchmark&
				{
					return m_pRenderingWorkbench->AcquireBenchmark(m_pDevice.Get());
				}))
		{
			Set_DebugToolVisible(DEBUG_TOOL::PROFILER, false);
		}
	}
}

// Effect의 Animation 목록이 고른 World Motion을 Debug·Release 편집 클라이언트에서 같은 경로로 연다.
void CDevTool_Manager::Open_WorldMotion(const COMPOSITION_ANIMATION_RESOURCE& motion)
{
	// 판단 1. SUCCEEDED(Open_DebugTool(DEBUG_TOOL::WORLD_OBJECT)) && m_pWorldObjectTool에 따라 실행 대상이 갈린다. 이
	// 조건이면 Open_ObjectMotion 호출로 진행하고 반대쪽은 m_strToolStatus 갱신을 수행한다.
	if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::WORLD_OBJECT)) && m_pWorldObjectTool)
	{
		(void)m_pWorldObjectTool->Open_ObjectMotion(motion.strWorldObjectId, motion.strWorldMotionId, m_strToolStatus);
	}
	else
	{
		m_strToolStatus = "Object Tool is unavailable; existing Effect and Object drafts are preserved.";
	}
}
