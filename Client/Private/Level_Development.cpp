#include "Level_Development.h"
#include "Client_StdDefines.h"
#include "Camera_Free.h"
#include "ArenaCameraProfile.h"
#include "Character.h"
#include "CharacterSelectionState.h"
#include "CombatHUDViewModel.h"
#include "ColosseumIntroCutscene.h"
#include "ColosseumMatchStart.h"
#include "ColosseumLoadingView.h"
#include "ColosseumMatchView.h"
#include "RaidGateProgressView.h"
#include "EffectFailureDiagnostic.h"
#include "Effect_Presentation.h"
#include "GameInstance.h"
#include "imgui.h"
#include "LevelRegistry.h"
#include "LevelTransitionService.h"
#include "ClientWindowDisplay.h"
#include "MapLightPresentationRuntime.h"
#include "Loading_MapCatalog.h"
#include "NetworkManager.h"
#include "NetworkPlayerCommandSink.h"
#include "Profiler.h"
#include "Transform.h"
#include "MaharakaWaterpangPresentation.h"
#include "UILayoutRuntime.h"
#include "UILabelFont.h"
#include "WorldGameplayDocument.h"
#include "RaidEntryPreviewView.h"
#include "UITextOcclusion.h"
#include "UIInputRouter.h"

// active 값을 m_bMapAuthoringActive에 기록한다.
#ifdef _DEBUG

NS_BEGIN(Client)

void CLevel_Development::Set_MapAuthoringActive(bool_t active)
{
	if (active && m_Waterpang)
	{
		m_Waterpang->Suspend_ForAuthoring();
	}

	m_bMapAuthoringActive = active;
}

NS_END
NS_BEGIN(Client)

// active 값을 m_bWaterpangEffectAuthoringActive에 기록한다.
void CLevel_Development::Set_WaterpangEffectAuthoringActive(bool_t active)
{
	if (active && m_Waterpang)
	{
		m_Waterpang->Suspend_ForAuthoring();
	}

	m_bWaterpangEffectAuthoringActive = active;
}

NS_END
#endif
#include "InteractKeyPromptView.h"

#ifdef _DEBUG
#include "MapEditorWorkspaceService.h"
#endif

CLevel_Development* CLevel_Development::s_pActiveInstance = nullptr;

using namespace LostArk::Shared;

NS_BEGIN(Client)
// Level_Manager.cpp의 CLevel_Manager::Update가 현재 레벨에 프레임 경과 시간(초)을 넘겨 가상 호출한다.
void CLevel_Development::Update(const f32_t fTimeDelta)
{
	__super::Update(fTimeDelta);

	// 전용 맵 편집의 미리보기는 도구가 갱신한다. 여기서 반환해 훈련장 복제와 전투 Controller를 건너뛴다.
	if (m_isMapEditorWorkspace)
	{
		return;
	}

	// 판단 1. 승인된 월드 이동을 처리한다. 목적지 로딩이나 오류 복구가 요청되면 이전 섬·경기의 입력과 연출을 끝낸다.
	if ((LEVEL::MAHARAKA == m_eLevel || LEVEL::COLOSSEUM == m_eLevel) &&
		SERVER_WORLD_TRANSFER_PUMP_RESULT::NONE != CLevelTransitionService::Pump_ServerApprovedWorldTransfer(m_eLevel))
	{
		return;
	}

	// 판단 2. LEVEL::MAHARAKA 상태에 들어온 경우의 동작은 Update_MaharakaMap 호출로 처리한다.
	if (m_eLevel == LEVEL::MAHARAKA)
	{
		Update_MaharakaMap(fTimeDelta);
	}

	if (!Update_Replication())
	{
		return;
	}

	Update_InteractionsAndController(fTimeDelta);
}

// 개발 레벨의 기본 렌더가 성공한 뒤 복제된 파티·체력·콜로세움 경기 상태로 이름과 경기 HUD·집결 카운트다운을 표시한다.
HRESULT CLevel_Development::Render()
{
	if (FAILED(__super::Render()))
	{
		return E_FAIL;
	}

	const auto& match = m_Replication.Get_ColosseumMatchState();
	const bool showWorldHUD =
		!Is_ColosseumIntroActive() && !(m_eLevel == LEVEL::COLOSSEUM && match.iMatchId &&
										match.ePhase == LostArk::Shared::COLOSSEUM_MATCH_PHASE::FINISHED);

	// 판단 1. 월드 HUD가 허용된 경우에만 해당 레벨 전용 HUD를 겹쳐 그린다. 전환·연출 화면에서도 레벨 ID 자체는 남아 있을 수 있다.
	if (showWorldHUD && (m_eLevel == LEVEL::MAHARAKA || m_eLevel == LEVEL::COLOSSEUM))
	{
		m_PlayerNameplateView.Render(
			m_NameplatePlayers,
			&m_Replication.Get_PartyRoster(),
			m_eLevel == LEVEL::COLOSSEUM ? &m_Replication.Get_ColosseumMatchState() : nullptr,
			m_eLevel == LEVEL::COLOSSEUM ? &m_Replication.Get_PlayerHealth() : nullptr);
		m_ChatBubbleView.Render(m_Replication, m_NameplatePlayers);
	}

	if (showWorldHUD && m_InteractPrompt)
	{
		m_InteractPrompt->Render_Text();
	}

	if (m_Waterpang)
	{
		m_Waterpang->Render();
	}

	if (m_ColosseumIntro)
	{
		m_ColosseumIntro->Render();
	}

	if (m_ColosseumMatchStart)
	{
		m_ColosseumMatchStart->Render();
	}

	if (m_ColosseumLoading)
	{
		m_ColosseumLoading->Render();
	}

	if (m_ColosseumMatchView)
	{
		m_ColosseumMatchView->Render();
	}

	if (m_eLevel == LEVEL::COLOSSEUM && match.iMatchId &&
		match.ePhase == LostArk::Shared::COLOSSEUM_MATCH_PHASE::ENTRY_COUNTDOWN)
	{
		CRaidGateProgressView::Render_AssemblyCountdown(
			static_cast<f32_t>((std::max)(0.0, (match.iPhaseEndTick - m_Replication.Get_ColosseumServerTick()) / 30.0)),
			L"\uC804\uD22C \uC544\uB808\uB098\uC5D0 \uC9C4\uC785\uD569\uB2C8\uB2E4.");
	}

#ifdef _DEBUG
	CClientWindowDisplay::Update_DebugWindowTitle(
		m_isMapEditorWorkspace        ? TEXT("LostArk Map Editor Workspace")
		: LEVEL::MAHARAKA == m_eLevel ? TEXT("LostArk Maharaka Paradise")
									  : TEXT("LostArk Test Training Ground"));
#endif
	return S_OK;
}

CPlayerController& CLevel_Development::Get_PlayerController()
{
	return m_PlayerController;
}

CClientReplication& CLevel_Development::Get_Replication()
{
	return m_Replication;
}

void CLevel_Development::Drain_ChatLines(vector<CClientReplication::CHAT_LINE>& lines)
{
	m_Replication.Drain_ChatLines(lines);
}

// UILabelFont::Draw_Centered에 text.c_str()를 인자로 전달한다.
void CLevel_Development::Render_PartyInviteText()
{
	const auto& match = m_Replication.Get_ColosseumMatchState();

	if (Is_ColosseumIntroActive() || (m_eLevel == LEVEL::COLOSSEUM && match.iMatchId &&
									  match.ePhase == LostArk::Shared::COLOSSEUM_MATCH_PHASE::FINISHED))
	{
		return;
	}

	m_PartyInteraction.Render_InvitePopupText();
	m_PartyInteraction.Render_ContextMenuText();

	if (m_eLevel == LEVEL::COLOSSEUM && !Is_ColosseumIntroActive() &&
		m_Replication.Get_ColosseumMatchState().iMatchId != 0u)
	{
		const auto local = CNetworkManager::Get().Get_LocalEntityId();

		uint8_t ownTeam = COLOSSEUM_NO_TEAM;
		uint32_t count[2]{};

		for (const auto& row : match.Players)
		{
			// 판단 1. 팀 표시에는 로컬 플레이어의 실제 참가 정보가 필요하다. 같은 매치의 다른 행을 로컬의 팀으로 해석하지 않는다.
			if (row.iNetEntityId == local)
			{
				ownTeam = row.iTeam;
			}

			if (row.iTeam < 2u && row.bParticipant)
			{
				++count[row.iTeam];
			}
		}

		if (match.ePhase != COLOSSEUM_MATCH_PHASE::RECRUITING || ownTeam >= 2u)
		{
			return;
		}

		const auto remaining = 4u - (std::min)(4u, count[ownTeam]);
		wstring text = L"\uC6A9\uBCD1 \uBAA8\uC9D1 | 1\uD300 " + std::to_wstring(count[0]) + L"/4 | 2\uD300 " +
					   std::to_wstring(count[1]) + L"/4";

		text += remaining
					? L"  |  \uAC19\uC740 \uD300 \uD6C4\uBCF4\uB97C \uC6B0\uD074\uB9AD\uD558\uC5EC \uC6A9\uBCD1 " +
						  std::to_wstring(remaining) + L"\uBA85\uC744 \uCD08\uB300\uD558\uC138\uC694"
					: L"  |  \uC0C1\uB300 \uD300 \uBAA8\uC9D1 \uC644\uB8CC\uB97C \uAE30\uB2E4\uB9AC\uB294 \uC911...";

		const auto viewport = CGameInstance::Get().Get_ViewportSize();

		CUITextLayerScope hudText(UI_TEXT_LAYER::HUD);
		(void)UILabelFont::Draw_Centered(
			TEXT("Font_YoonGasiIIM"),
			text.c_str(),
			viewport.x * .5f,
			viewport.y * .13f,
			viewport.y / 1080.f * 22.f,
			XMVectorSet(1.f, .92f, .7f, 1.f),
			viewport.x * .9f);
	}
}

void CLevel_Development::Render_TravelModalText()
{
	// 판단 1. 이동 입장 창이 생성돼 있으면 제품 뷰의 텍스트 그리기 단계로 전달한다.
	if (m_TravelEntryView)
	{
		m_TravelEntryView->RenderText();
	}
}

// 이동 입장 뷰가 생성돼 있고 실제로 열려 있을 때 개발 레벨의 이동 모달이 열렸다고 반환한다.
bool_t CLevel_Development::Is_TravelModalOpen() const
{
	return m_TravelEntryView && m_TravelEntryView->Is_Open();
}

void CLevel_Development::Collect_MinimapMarkers(CClientReplication::MINIMAP_MARKER_SNAPSHOT& outSnapshot) const
{
	m_Replication.Collect_MinimapMarkers(outSnapshot);
}

void CLevel_Development::Submit_WorldPresentation(const string&)
{
	// 판단 1. LEVEL::MAHARAKA 상태에 들어온 경우의 동작은 Submit_TriggerMarkers 호출로 처리한다.
	if (m_eLevel == LEVEL::MAHARAKA)
	{
		Submit_TriggerMarkers();
	}
}

void CLevel_Development::Submit_TriggerMarkers()
{
	if (LEVEL::MAHARAKA != m_eLevel || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::MAHARAKA))
	{
		return;
	}

	// 판단 1. m_TriggerMarkers에는 개별 적용 대상이 들어 있다. handle.iValue 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (auto& marker : m_TriggerMarkers)
	{
		if (marker.retired)
		{
			continue;
		}

		EFFECT_WORLD_ROOT_HANDLE handle;
		handle.iValue = marker.iHandleValue;

		// 고정 표식의 전체 범위를 기존 반경 8 m 구 안에 둔다.
		const float3_t center{marker.rootWorld._41, marker.rootWorld._42, marker.rootWorld._43};
		const bool_t visible = CEffectPresentationService::Is_WorldPresentationVisible(center, 8.f, marker.active);

		if (!visible)
		{
			if (marker.active && handle.Is_Valid())
			{
				(void)CEffectPresentationService::Submit_LevelPlacementSample(handle, false);
			}

			marker.active = false;
			continue;
		}

		const bool_t firstSample = !marker.started;

		if (firstSample)
		{
			// 로더가 준비한 대상을 재사용해 이 표식만 적용한다.
			EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
			desc.iLevelIndex = ETOUI(LEVEL::MAHARAKA);
			desc.strPlacementId = "maharaka.trigger." + marker.placementId;
			desc.strEffectAssetId = "effect.world.move_destination";
			desc.RootWorld = marker.rootWorld;
			desc.bExternallySampled = true;
			string strStatus;

			// 판단 1-1. marker.iHandleValue 갱신에 필요한 handle의 조건을 먼저 확인한다.
			// !CEffectPresentationService::Spawn_LevelPlacement(desc, handle, strStatus)인 경우에는 다음 항목으로 넘어간다.
			if (!CEffectPresentationService::Spawn_LevelPlacement(desc, handle, strStatus))
			{
				marker.retired = true;
				OutputDebugStringA(("[MaharakaTriggerMarker] " + marker.placementId + ": " + strStatus + "\n").c_str());
				continue;
			}

			marker.iHandleValue = handle.iValue;
			CEffectPresentationService::Commit_PendingWorldRootSpawns({handle});
			marker.started = true;
		}

		const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER provider =
			[root = marker.rootWorld](f32_t, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& sample, string& status)
		{
			sample.RootWorld = root;
			sample.SourceAnchorWorlds.clear();
			status.clear();
			return true;
		};

		if (auto* profiler = CGameInstance::Get().Get_Profiler())
		{
			profiler->Add_Counter(EProfilerCounter::EffectMarkerSamples);

			if (firstSample || !marker.active)
			{
				profiler->Add_Counter(EProfilerCounter::EffectMarkerHistoryRequests);
			}
		}

		const bool_t sampled =
			CEffectPresentationService::Seek_WorldRoot(handle, marker.seconds, provider, firstSample || !marker.active);
		const HRESULT submitted =
			sampled ? CEffectPresentationService::Submit_LevelPlacementSample(handle, true) : E_FAIL;

		if (S_OK != submitted)
		{
			CEffectPresentationService::Stop_WorldRoot(handle);
			marker.iHandleValue = 0u;
			marker.retired = true;
			marker.active = false;
			OutputDebugStringA(("[MaharakaTriggerMarker] Sample/submission failed: " + marker.placementId + ": " +
								CEffectPresentationService::Get_Status() + "\n")
								   .c_str());
			continue;
		}

		marker.active = true;
	}
}

bool_t CLevel_Development::Is_ColosseumIntroActive() const
{
	return (m_eLevel == LEVEL::COLOSSEUM && m_Replication.Get_ColosseumMatchState().ePhase ==
												LostArk::Shared::COLOSSEUM_MATCH_PHASE::ENTRY_COUNTDOWN) ||
		   (m_ColosseumLoading && m_ColosseumLoading->Is_Visible()) ||
		   (m_ColosseumIntro && m_ColosseumIntro->Is_Active()) ||
		   (m_ColosseumMatchView && m_ColosseumMatchView->Is_CinematicActive());
}

// m_ColosseumLoading->Submit_Portraits에 m_Replication를 넘겨 요청을 제출한다.
void CLevel_Development::Submit_ColosseumLoadingPortraits()
{
	if (m_ColosseumLoading)
	{
		m_ColosseumLoading->Submit_Portraits(m_Replication);
	}
}

void CLevel_Development::Render_ColosseumIntroControls()
{
	if (CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::COLOSSEUM))
	{
		return;
	}

	ImGui::PushID("ColosseumIntroCutscene");

	const auto* active = Get_Active(LEVEL::COLOSSEUM);
	const bool serverMatch = active && active->m_Replication.Get_ColosseumMatchState().iMatchId != 0u;

	if (active && active->m_ColosseumMatchView && !active->m_ColosseumMatchView->Get_Status().empty())
	{
		ImGui::TextWrapped("Match presentation: %s", active->m_ColosseumMatchView->Get_Status().c_str());
	}

	if (active && !active->m_Replication.Get_PlayerPresentationFailure().empty())
	{
		ImGui::TextWrapped("Player presentation: %s", active->m_Replication.Get_PlayerPresentationFailure().c_str());
	}

	if (serverMatch)
	{
		ImGui::TextDisabled("Server match clock: local replay/seek cannot change a live match.");
	}

	bool replayAllowed = !serverMatch;
#ifdef _DEBUG
	replayAllowed = replayAllowed && active && active->m_bColosseumPreview;
	if (active && active->m_bColosseumPreview)
	{
		ImGui::TextDisabled(
			"Debug preview only: real local character; no match score/result or Bern return is submitted.");
	}
#endif
	ImGui::BeginDisabled(!replayAllowed);

	// 판단 1. ‘Colosseum Intro Cutscene’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::CollapsingHeader("Colosseum Intro Cutscene", ImGuiTreeNodeFlags_DefaultOpen))
	{
		CLevel_Development* const level = Get_Active(LEVEL::COLOSSEUM);

		if (nullptr == level || nullptr == level->m_ColosseumIntro)
		{
			ImGui::TextDisabled("The Colosseum intro is not loaded.");
		}
		else
		{
			CColosseumIntroCutscene& intro = *level->m_ColosseumIntro;

			if (ImGui::Button(intro.Is_Active() ? "Restart" : "Play"))
			{
#ifdef _DEBUG
				if (level->m_ColosseumMatchView)
				{
					level->m_ColosseumMatchView->Stop_DebugPreview();
				}
#endif
				if (level->m_ColosseumMatchStart)
				{
					level->m_ColosseumMatchStart->Reset();
				}

				(void)intro.Restart();
			}
#ifdef _DEBUG
			ImGui::SameLine();
			// 판단 1-1. ‘Play Victory Cutscene’에 선택 입력이 들어온 프레임에만 intro.Stop을 호출한다.
			if (ImGui::Button("Play Victory Cutscene") && level->m_ColosseumMatchView)
			{
				intro.Stop();

				if (level->m_ColosseumMatchStart)
				{
					level->m_ColosseumMatchStart->Reset();
				}

				(void)level->m_ColosseumMatchView->Play_DebugPreview(
					CColosseumMatchView::DEBUG_PREVIEW::VICTORY_CUTSCENE,
					level->m_Replication);
			}
#endif
			ImGui::SameLine();
			ImGui::BeginDisabled(!intro.Is_Playing());

			if (ImGui::Button(intro.Is_Paused() ? "Resume" : "Pause"))
			{
				intro.Set_Paused(!intro.Is_Paused());
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!intro.Is_Active());

			if (ImGui::Button("Stop"))
			{
				intro.Stop();
			}

			ImGui::EndDisabled();

			if (intro.Is_Playing())
			{
				f32_t fSeconds = intro.Get_ClockMs() * 0.001f;

				if (ImGui::SliderFloat("Time (s)", &fSeconds, 0.f, intro.Get_DurationMs() * 0.001f, "%.2f"))
				{
					intro.Seek(fSeconds * 1000.f);
				}
			}

			ImGui::Text(
				"State: %s | FOV x %.1f | lineup actors %u",
				intro.Get_PhaseLabel(),
				intro.Get_FovXDegrees(),
				static_cast<unsigned>(intro.Get_ActorCount()));

			if (!intro.Get_Status().empty())
			{
				ImGui::TextWrapped("%s", intro.Get_Status().c_str());
			}

			ImGui::TextWrapped(
				"The Server roster chooses actual participants and fixed team slots. Live matches use one Server clock; these replay controls are only available outside a match.");
		}
	}
#ifdef _DEBUG
	if (ImGui::CollapsingHeader("Colosseum HUD / Result UI Preview", ImGuiTreeNodeFlags_DefaultOpen))
	{
		auto* level = Get_Active(LEVEL::COLOSSEUM);

		if (level && level->m_ColosseumMatchView)
		{
			auto& view = *level->m_ColosseumMatchView;
			const auto play = [&](const CColosseumMatchView::DEBUG_PREVIEW kind)
			{
				if (level->m_ColosseumIntro)
				{
					level->m_ColosseumIntro->Stop();
				}

				if (level->m_ColosseumMatchStart)
				{
					level->m_ColosseumMatchStart->Reset();
				}

				(void)view.Play_DebugPreview(kind, level->m_Replication);
			};

			if (ImGui::Button("Show Score HUD"))
			{
				play(CColosseumMatchView::DEBUG_PREVIEW::SCORE_HUD);
			}

			ImGui::SameLine();

			if (ImGui::Button("Play Victory UI"))
			{
				play(CColosseumMatchView::DEBUG_PREVIEW::VICTORY_UI);
			}

			ImGui::SameLine();

			if (ImGui::Button("Play Defeat UI"))
			{
				play(CColosseumMatchView::DEBUG_PREVIEW::DEFEAT_UI);
			}

			ImGui::BeginDisabled(!view.Is_DebugPreviewActive());

			if (ImGui::Button(view.Is_DebugPreviewPaused() ? "Resume Preview" : "Pause Preview"))
			{
				view.Set_DebugPreviewPaused(!view.Is_DebugPreviewPaused());
			}

			ImGui::SameLine();

			if (ImGui::Button("Stop Preview"))
			{
				view.Stop_DebugPreview();
			}

			ImGui::EndDisabled();
			ImGui::Text(
				"Preview: %s | %.2f s",
				view.Is_DebugPreviewActive() ? "active" : "stopped",
				view.Get_DebugPreviewClockMs() / 1000.f);
			ImGui::TextWrapped(
				"HUD sample: left 3, right 1, 120-second timer. Victory / Defeat UI: each source animated banner. Defeat sample: local left team loses 1:3. Victory cutscene: actual local character only. F1 hides this panel while playback continues.");
		}
	}
#endif
	if (ImGui::CollapsingHeader("Colosseum Match Start (countdown + gate)", ImGuiTreeNodeFlags_DefaultOpen))
	{
		CLevel_Development* const level = Get_Active(LEVEL::COLOSSEUM);

		if (nullptr == level || nullptr == level->m_ColosseumMatchStart)
		{
			ImGui::TextDisabled("The Colosseum match start is not loaded.");
		}
		else
		{
			CColosseumMatchStart& start = *level->m_ColosseumMatchStart;
			ImGui::BeginDisabled(level->Is_ColosseumIntroActive());

			if (ImGui::Button("Play Countdown + Gate"))
			{
#ifdef _DEBUG
				if (level->m_ColosseumMatchView)
				{
					level->m_ColosseumMatchView->Stop_DebugPreview();
				}
#endif
				(void)start.Restart();
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!start.Is_Running());

			if (ImGui::Button(start.Is_Paused() ? "Resume##matchstart" : "Pause##matchstart"))
			{
				start.Set_Paused(!start.Is_Paused());
			}

			ImGui::SameLine();

			if (ImGui::Button("Stop / close gate##matchstart"))
			{
				start.Reset();
			}

			ImGui::EndDisabled();

			if (start.Is_Running())
			{
				f32_t fSeconds = start.Get_ClockMs() * 0.001f;

				if (ImGui::SliderFloat("Match time (s)", &fSeconds, 0.f, start.Get_TimelineMs() * 0.001f, "%.2f"))
				{
					start.Seek(fSeconds * 1000.f);
				}
			}

			ImGui::Text(
				"State: %s | count %u | gate sunk %.2f m (%u leaves)",
				start.Get_PhaseLabel(),
				static_cast<unsigned>(start.Get_CountDigit()),
				start.Get_GateSinkMeters(),
				static_cast<unsigned>(start.Get_GateCount()));

			if (!start.Get_Status().empty())
			{
				ImGui::TextWrapped("%s", start.Get_Status().c_str());
			}

			ImGui::TextWrapped(
				"The ten-second countdown and gate presentation follow the Server phase. The Server rejects combat and movement before PLAYING.");
		}
	}

	ImGui::EndDisabled();
	ImGui::PopID();
}

// 개발 레벨의 장치·컨텍스트와 레벨 종류를 준비하고 이 인스턴스를 현재 활성 개발 레벨로 등록한다.
CLevel_Development::CLevel_Development(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const LEVEL eLevel)
	: CLevel{pDevice, pContext}, m_eLevel{eLevel}
{
	s_pActiveInstance = this;
}

CLevel_Development::~CLevel_Development()
{
	// 판단 1. LEVEL::COLOSSEUM 상태에 들어온 경우의 동작은 Clear_ColosseumMatch 호출로 처리한다.
	if (m_eLevel == LEVEL::COLOSSEUM)
	{
		CLevelTransitionService::Clear_ColosseumMatch();
	}

	Clear_TriggerMarkers();
	m_Waterpang.reset(); // 맵과 복제 상태를 아직 사용할 수 있을 때 빌려 준 자세를 반환한다.
	if (this == s_pActiveInstance)
	{
		s_pActiveInstance = nullptr;
	}
#ifdef _DEBUG
	if (m_isMapEditorWorkspace)
	{
		CCombatHUDViewModel::Get().Reset_RuntimeState();
		CMapEditorWorkspaceService::Cancel();
	}
#endif
}

HRESULT CLevel_Development::Initialize()
{
	if (FAILED(__super::Initialize()))
	{
		return E_FAIL;
	}

#ifdef _DEBUG
	m_isMapEditorWorkspace = LEVEL::DEVELOPMENT == m_eLevel && CMapEditorWorkspaceService::Is_Requested();
	if (m_isMapEditorWorkspace)
	{
		auto previewClass = LostArk::Shared::CHARACTER_CLASS_ID::LANCE_MASTER;
		CCharacterSelectionState::Try_Get_SelectedClass(previewClass);

		if (FAILED(Ready_Lights()) || FAILED(Ready_Camera(TEXT("Layer_Camera"))) ||
			!CCombatHUDViewModel::Get().Initialize_Definitions() ||
			!CCombatHUDViewModel::Get().Apply_CharacterPreview(previewClass))
		{
			CCombatHUDViewModel::Get().Reset_RuntimeState();
			CMapEditorWorkspaceService::Cancel();
			return E_FAIL;
		}

		CMapEditorWorkspaceService::Set_Active(true);
		return S_OK;
	}
#endif

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(m_eLevel);

	if (!m_MapAssetManager.Load_Area(pEntry))
	{
		OutputDebugStringA(("[Level_Development] " + m_MapAssetManager.Get_Status() + "\n").c_str());
		Write_EffectFailureDiagnostic("map.area.load-failed", m_MapAssetManager.Get_Status());
		return E_FAIL;
	}

	// 마하라카 문서가 제공한 WATER 에셋과 물 행, 원본
	// 재질 행이 있는 에셋을 레벨 진입당 한 번 기록한다.
	// 판단 1. LEVEL::MAHARAKA 상태에 들어온 경우의 동작은 Get_Catalog 호출로 처리한다.
	if (LEVEL::MAHARAKA == m_eLevel)
	{
		const CMapAssetCatalog& catalog = m_MapAssetManager.Get_Catalog();
		size_t waterAssets = 0u;
		size_t waterRows = 0u;
		size_t materialAssets = 0u;

		for (const MAP_ASSET_ENTRY& entry : catalog.Get_Entries())
		{
			if (MAP_ASSET_RENDER_MODE::WATER == entry.renderProfile.renderMode)
			{
				++waterAssets;

				if (nullptr != catalog.Find_Water(entry.id))
				{
					++waterRows;
				}
			}

			if (!entry.materialOverrides.empty())
			{
				++materialAssets;
			}
		}

		Write_EffectFailureDiagnostic(
			"map.water.loaded",
			"area=" + catalog.Get_AreaId() + " assets=" + std::to_string(catalog.Get_Entries().size()) +
				" waterAssets=" + std::to_string(waterAssets) + " waterRows=" + std::to_string(waterRows) +
				" materialAssets=" + std::to_string(materialAssets));
	}

	// 판단 2. 마하라카의 EFActorMotion은 회전하거나 흔들리는 소품의 움직임이다.
	// 문서가 없으면 정상이며, 검증이 거절되면 기록하고 섬 소품은 정지 상태를 유지한다.
	if (LEVEL::MAHARAKA == m_eLevel && !m_MapAssetManager.Load_SelfMotions())
	{
		OutputDebugStringA("[Level_Development] Self-motion document was rejected.\n");
	}

	// 판단 3. Ready_Lights의 성공을 전제로 ETOUI이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
	if (FAILED(Ready_Lights()) || FAILED(Ready_Camera(TEXT("Layer_Camera"))))
	{
		m_MapAssetManager.Clear();
		return E_FAIL;
	}

	CClientReplication::DESC replicationDesc{};
	replicationDesc.pDevice = m_pDevice;
	replicationDesc.pContext = m_pContext;
	replicationDesc.iPrototypeLevelIndex = ETOUI(m_eLevel);
	replicationDesc.iLayerLevelIndex = ETOUI(m_eLevel);
	replicationDesc.strMapAreaId = pEntry->pMapAreaId;
	replicationDesc.strPlayerLayerTag = TEXT("Layer_Player");
	replicationDesc.strWorldEntityLayerTag = TEXT("Layer_WorldEntity");

	if (!m_Replication.Initialize(replicationDesc))
	{
		m_MapAssetManager.Clear();
		return E_FAIL;
	}

	if (LEVEL::COLOSSEUM == m_eLevel)
	{
		// 경기 도입 컷신 문서가 거절되면 컷신만 건너뛰고 아레나는 계속 플레이할 수 있다.
		auto intro = std::make_unique<CColosseumIntroCutscene>();
		// 문서가 거절돼도 객체를 보관해 F1에서 다시 시도할 수 있게 한다.
		(void)intro->Initialize(m_pDevice, m_pContext, ETOUI(m_eLevel), m_pCamera.lock());
		m_ColosseumIntro = std::move(intro);

		// 카운트다운 배너와 게이트도 문서 거절 뒤에 객체를 유지해 F1 재시도를 허용한다.
		auto matchStart = std::make_unique<CColosseumMatchStart>();
		(void)matchStart->Initialize(m_pDevice, m_pContext, ETOUI(m_eLevel), &m_MapAssetManager);
		m_ColosseumMatchStart = std::move(matchStart);
		m_ColosseumLoading = std::make_unique<CColosseumLoadingView>(m_pDevice, m_pContext, ETOUI(m_eLevel));
		m_ColosseumLoading->Set_Progress(1.f);
		m_iColosseumLoadingStartedMs = GetTickCount64();
		m_ColosseumMatchView = std::make_unique<CColosseumMatchView>();
		m_ColosseumMatchView->Initialize(m_pDevice, m_pContext, ETOUI(m_eLevel), m_pCamera.lock());
		LostArk::Shared::S2C_COLOSSEUM_MATCH_FOUND roster;

		m_bColosseumPreview = !CLevelTransitionService::Try_Get_ColosseumMatch(roster);

		if (m_bColosseumPreview)
		{
			m_ColosseumIntro->Stop();
			m_ColosseumLoading->Hide();
		}
	}

	m_pPlayerCommandSink = make_shared<CNetworkPlayerCommandSink>();
	m_PlayerController.Set_CommandSink(m_pPlayerCommandSink);
	m_PlayerController.Set_MovementSurfaceResolver(
		[this](const float3_t& origin, const float3_t& direction, float3_t& surface)
		{
			return m_MapAssetManager.Try_PickMovementSurface(origin, direction, surface);
		});

	if (m_eLevel == LEVEL::MAHARAKA || m_eLevel == LEVEL::COLOSSEUM)
	{
		m_PartyInteraction.Initialize(m_pDevice, m_pContext, ETOUI(m_eLevel));
		m_ChatBubbleView.Initialize(m_pDevice, m_pContext, ETOUI(m_eLevel));

		if (m_eLevel == LEVEL::MAHARAKA)
		{
			m_TravelEntryView = std::make_unique<CRaidEntryPreviewView>(m_pDevice, m_pContext, ETOUI(m_eLevel));
		}
	}

	if (!m_PlayerController.Initialize_TargetingPreview(ETOUI(m_eLevel)))
	{
		return E_FAIL;
	}

	if (!m_PlayerController.Initialize_ClickMoveEffect(ETOUI(m_eLevel)))
	{
		return E_FAIL;
	}

	if (m_eLevel == LEVEL::MAHARAKA)
	{
		m_InteractPrompt = std::make_unique<CInteractKeyPromptView>();
		m_InteractPrompt->Initialize(m_pDevice, m_pContext, ETOUI(m_eLevel), pEntry->pMapAreaId);
		(void)Load_TriggerMarkers(pEntry->pMapAreaId);
		m_Waterpang = std::make_unique<CMaharakaWaterpangPresentation>();
		CWorldSequencePlayer::TARGET_SET targets;
		targets.levelIndex = ETOUI(m_eLevel);
		targets.pCatalog = &m_MapAssetManager.Get_Catalog();
		targets.pPlacements = &m_MapAssetManager.Get_MutablePlacements();
		targets.pDeployRuntime = &m_WaterpangDeploy;
		targets.device = m_pDevice;
		targets.context = m_pContext;
		targets.previewNpcSource = &m_Replication;

		if (!m_Waterpang->Initialize(targets, m_pCamera.lock()))
		{
			Write_EffectFailureDiagnostic("maharaka.waterpang.prepare", m_Waterpang->Get_Status());
			m_Waterpang.reset();
		}
	}

	return S_OK;
}

void CLevel_Development::Update_MaharakaMap(f32_t fTimeDelta)
{
#ifdef _DEBUG
	// 판단 1. 섬에서 MapTool을 열면 자체 모션 포즈만 도구가 맡는다. 섬 표식·조명과 서버 복제는 계속 진행한다.
	if (!m_bMapAuthoringActive)
#endif
		m_MapAssetManager.Update_SelfMotions(fTimeDelta);
	Update_TriggerMarkerClocks(fTimeDelta);

	if (m_pMapLightPresentation && !m_pMapLightPresentation->Submit_Frame() && !m_bMapLightSubmissionFailureReported)
	{
		m_bMapLightSubmissionFailureReported = true;
		OutputDebugStringA(("[Level_Development][MapLight] " + m_pMapLightPresentation->Get_Status() + "\n").c_str());
	}
}

// CLevelTransitionService::Request_LobbyAfterConnectionLoss에 m_Replication, "level-development.network-connection-lost"를 넘겨 요청을 제출한다. m_Replication에 Update를 호출해 현재 프레임의 갱신을 맡긴다.
bool CLevel_Development::Update_Replication()
{
	if (!m_Replication.Update())
	{
		OutputDebugStringA("[Level_Development] Failed to apply training replication.\n");
	}

	if (m_Replication.Has_PendingConnectionLoss() &&
		CLevelTransitionService::Request_LobbyAfterConnectionLoss(
			m_Replication,
			"level-development.network-connection-lost",
			"Training replication observed a disconnected Server session."))
	{
		return false;
	}

	return true;
}

void CLevel_Development::Update_InteractionsAndController(f32_t fTimeDelta)
{
	Bind_CameraToLocalCharacter();

	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	m_PlayerController.Set_LocalCharacter(localCharacter);

	const shared_ptr<CCamera_Free> camera = m_pCamera.lock();
	bool editing = false;
#ifdef _DEBUG
	editing = m_bMapAuthoringActive || m_bWaterpangEffectAuthoringActive;
#endif
	const bool_t travelOwnedInput = (m_eLevel == LEVEL::MAHARAKA || m_eLevel == LEVEL::COLOSSEUM) &&
									Update_TravelAndPartyInput(camera, editing, fTimeDelta);

	if (m_Waterpang)
	{
		Update_WaterpangPresentation(fTimeDelta, editing);
	}

	if (m_InteractPrompt)
	{
		m_InteractPrompt->Update(
			fTimeDelta,
			localCharacter,
			CCombatHUDViewModel::Get().Get_InteractPromptTriggerId(),
			!editing && camera && !camera->Is_PresentationOverrideActive());
	}

	// 판단 1. LEVEL::COLOSSEUM 상태에 들어온 경우의 동작은 Update_ColosseumMatch 호출로 처리한다.
	if (m_eLevel == LEVEL::COLOSSEUM)
	{
		Update_ColosseumMatch(fTimeDelta);
	}

	// 경기 연출이나 여행 창이 방금 바뀔 수 있으므로 게임 입력은 마지막 상태로 판단한다.
	m_PlayerController.Update({.gameplayCommands = !travelOwnedInput && Can_ControlPlayer(camera)});
}

// 입력 delta를 m_TravelEntryView->Update에 전달한다.
bool_t CLevel_Development::Update_TravelAndPartyInput(
	const shared_ptr<CCamera_Free>& camera, bool_t editing, f32_t delta)
{
	const bool_t modalWasOpen = Is_TravelModalOpen();

	m_Replication.Collect_PlayerViews(m_NameplatePlayers);

	if (m_TravelEntryView)
	{
		LostArk::Shared::S2C_RAID_ENTRY_PROMPT prompt{};

		while (m_Replication.Try_Consume_RaidEntryPrompt(prompt))
		{
			m_TravelEntryView->Open_VoteConfirm(prompt.iProposalId, prompt.eTarget);
		}

		LostArk::Shared::S2C_RAID_ENTRY_VOTE vote{};

		while (m_Replication.Try_Consume_RaidEntryVote(vote))
		{
			if (vote.bClosed)
			{
				m_TravelEntryView->Close_VoteConfirm(vote.iProposalId);
			}
		}
	}

	const bool_t travelOwnedInput = modalWasOpen || Is_TravelModalOpen();

	if (Is_TravelModalOpen() && m_pPlayerCommandSink && !CUIInputRouter::Get().Is_CinematicSuppressed() &&
		!CLevelTransitionService::Is_Pending() && !m_Replication.Has_PendingConnectionLoss())
	{
		const auto intent = m_TravelEntryView->Update(delta);

		// 판단 1. CRaidEntryPreviewView::RAID_ENTRY_INTENT::RESPOND 상태에 들어온 경우의 동작은 Request_RaidEntryRespond
		// 호출로 처리한다.
		if (intent.eKind == CRaidEntryPreviewView::RAID_ENTRY_INTENT::RESPOND)
		{
			m_pPlayerCommandSink->Request_RaidEntryRespond(
				m_iNextTravelVoteSequence++,
				intent.iProposalId,
				intent.bAccepted);
		}
	}

	m_PartyInteraction.Register_TextOccluders();

	if (Is_TravelModalOpen())
	{
		const auto viewport = CGameInstance::Get().Get_ViewportSize();
		CUITextOcclusion::Get().Add_Occluder(UI_TEXT_LAYER::MODAL, 0.f, 0.f, viewport.x, viewport.y);
	}

	using PartyInput = CPartyInteractionView::INPUT_MODE;
	const auto& match = m_Replication.Get_ColosseumMatchState();
	const bool_t hidden = travelOwnedInput || Is_ColosseumIntroActive() ||
						  (m_eLevel == LEVEL::COLOSSEUM && match.iMatchId &&
						   match.ePhase == LostArk::Shared::COLOSSEUM_MATCH_PHASE::FINISHED);
	const bool_t worldPick =
		!editing && camera && camera->Is_FollowEnabled() && !camera->Is_PresentationOverrideActive();
	const auto partyInput =
		hidden ? PartyInput::SUSPENDED : (worldPick ? PartyInput::WORLD_AND_POPUPS : PartyInput::POPUPS_ONLY);

	if (m_PartyInteraction.Update(m_Replication, m_pPlayerCommandSink, m_NameplatePlayers, partyInput) ||
		travelOwnedInput)
	{
		CGameInstance::Get().SetMouseButtonBlocked(DIM::LB, true);
		CGameInstance::Get().SetMouseButtonBlocked(DIM::RB, true);
	}

	return travelOwnedInput;
}

// 입력 dt와 m_Replication.Get_LastServerTick(), editing를 m_Waterpang->Update에 전달한다. m_Waterpang에 Update를 호출해 현재 프레임의 갱신을 맡긴다. 입력에는 dt, m_Replication.Get_LastServerTick()를 사용한다.
void CLevel_Development::Update_WaterpangPresentation(f32_t dt, bool_t editing)
{
	for (const auto& play : m_Replication.Consume_WorldSequencePlays())
	{
		m_Waterpang->Accept(play);
	}

	m_Waterpang->Update(dt, m_Replication.Get_LastServerTick(), editing);
}

// 추적 카메라와 인트로 상태를 확인하고 마하라카의 연출 카메라, 콜로세움의 모집·전투 단계에 맞춰 플레이어 입력 허용 여부를 반환한다.
bool_t CLevel_Development::Can_ControlPlayer(const shared_ptr<CCamera_Free>& camera) const
{
	// 판단 1. camera의 멤버 Is_PresentationOverrideActive에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!camera || !camera->Is_FollowEnabled() || Is_ColosseumIntroActive())
	{
		return false;
	}

	switch (m_eLevel)
	{
	case LEVEL::MAHARAKA:
		return !camera->Is_PresentationOverrideActive();
	case LEVEL::COLOSSEUM:
	{
		using PHASE = LostArk::Shared::COLOSSEUM_MATCH_PHASE;
		const PHASE phase = m_Replication.Get_ColosseumMatchState().ePhase;

		return m_bColosseumPreview || phase == PHASE::RECRUITING || phase == PHASE::PLAYING;
	}
	default:
		return true;
	}
}

HRESULT CLevel_Development::Ready_Lights()
{
	if (LEVEL::MAHARAKA != m_eLevel)
	{
		return S_OK;
	}

	// 마하라카 Area에는 조명 파일 쌍이 선언돼 있다. 캐릭터 선택과 같이
	// 조명 문서가 누락되거나 거절되면 어두운 섬을 여는 대신 로드를 실패시킨다.
	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(m_eLevel);
	auto staged = make_shared<CMapLightPresentationRuntime>();

	// 판단 1. m_pMapLightPresentation 갱신은 Load_Runtime 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (nullptr == pEntry || nullptr == pEntry->pMapAreaId || !staged->Load_Runtime(pEntry->pMapAreaId))
	{
		OutputDebugStringA(("[Level_Development][MapLight] " + staged->Get_Status() + "\n").c_str());
		return E_FAIL;
	}

	m_pMapLightPresentation = std::move(staged);
	m_bMapLightSubmissionFailureReported = false;

	return S_OK;
}

HRESULT CLevel_Development::Ready_Camera(const wstring_t& strLayerTag)
{
	// 수련장·마하라카는 캐릭터 선택에 저장한 크기를 공유한다. 직전에 다른
	// 아레나가 기록한 프로세스 표현 프로필과 독립적으로 적용한다.
	ARENA_CAMERA_PROFILE sizeProfile = CArenaCameraProfile::Default(ARENA_CAMERA_MAP::CHARACTER_SELECT);
	string sizeStatus;

	if (!CArenaCameraProfile::Load(ARENA_CAMERA_MAP::CHARACTER_SELECT, sizeProfile, sizeStatus))
	{
		OutputDebugStringA(("[Level_Development][CharacterSize] " + sizeStatus + "\n").c_str());
	}

	CCharacter::Set_MapPresentationSizeProfile(sizeProfile);
	CCamera_Free::CAMERA_FREE_DESC cameraDesc{};
	cameraDesc.vEye = float3_t(-18.f, 10.f, -18.f);
	cameraDesc.vAt = float3_t(0.f, 3.f, 0.f);
	cameraDesc.fFovy = 60.f;
	cameraDesc.fNear = 0.1f;
	cameraDesc.fFar = 4000.f;
	cameraDesc.fSpeedPerSec = 20.f;
	cameraDesc.fRotationPerSec = 90.f;
	cameraDesc.fMouseSensor = 0.1f;
	cameraDesc.pFollowTarget = nullptr;
	cameraDesc.vPositionOffset = float3_t(0.4f, 7.5f, 4.5f);
	cameraDesc.vLookOffset = float3_t(0.f, 1.2f, 0.f);
	cameraDesc.fFollowResponse = 18.f;
	cameraDesc.isFollowEnabled = false;

	shared_ptr<CGameObject> gameObject;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(m_eLevel),
				TEXT("Prototype_GameObject_Camera_Free"),
				ETOUI(m_eLevel),
				strLayerTag,
				&cameraDesc,
				&gameObject)))
	{
		return E_FAIL;
	}

	const shared_ptr<CCamera_Free> camera = dynamic_pointer_cast<CCamera_Free>(gameObject);

	// 판단 1. 카메라 원형이 레이어에 추가됐더라도 다음 단계가 사용할 카메라 객체를 조회할 수 있어야 준비가 끝난다.
	if (nullptr == camera)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(ETOUI(m_eLevel), strLayerTag, gameObject);
		return E_FAIL;
	}

	m_pCamera = camera;

	return S_OK;
}

// camera가 null인 경우 false를 반환한다.
bool_t CLevel_Development::Bind_CameraToLocalCharacter()
{
	const shared_ptr<CCamera_Free> camera = m_pCamera.lock();

	// 판단 1. camera의 멤버 Set_FollowTarget에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == camera)
	{
		return false;
	}

	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	if (nullptr == localCharacter)
	{
		m_pCameraTarget.reset();
		camera->Set_FollowTarget(nullptr);
		camera->Set_FollowEnabled(false);
		return true;
	}

	if (m_pCameraTarget.lock() == localCharacter)
	{
		return true;
	}

	const shared_ptr<CTransform> transform = localCharacter->Get_Transform();

	if (nullptr == transform)
	{
		return false;
	}

	m_pCameraTarget = localCharacter;
	camera->Set_PositionOffset(float3_t(0.4f, 7.5f, 4.5f));
	camera->Set_FollowTarget(transform);
	camera->Set_FollowEnabled(true);

	return true;
}

// 호출 위치 · CLevel_Development::Update_InteractionsAndController
void CLevel_Development::Update_ColosseumMatch(const f32_t deltaSeconds)
{
	using P = LostArk::Shared::COLOSSEUM_MATCH_PHASE;
	const auto& state = m_Replication.Get_ColosseumMatchState();
	const double tick = m_Replication.Get_ColosseumServerTick();

	if (m_bColosseumPreview && state.iMatchId)
	{
		// 미리보기에서 서버 match ID를 처음 받는 경계다. 로컬 연출·카메라를 정리한 뒤 서버 시계를 사용한다.
#ifdef _DEBUG
		if (m_ColosseumMatchView)
		{
			m_ColosseumMatchView->Stop_DebugPreview();
		}
#endif
		if (m_ColosseumIntro)
		{
			m_ColosseumIntro->Stop();
		}

		if (m_ColosseumMatchStart)
		{
			m_ColosseumMatchStart->Reset();
		}

		m_bColosseumPreview = false;
		m_iColosseumLoadingStartedMs = GetTickCount64();
	}

	if (m_bColosseumPreview)
	{
		if (m_ColosseumLoading)
		{
			m_ColosseumLoading->Hide();
		}

		if (m_ColosseumIntro)
		{
			m_ColosseumIntro->Update(deltaSeconds, m_Replication);
		}

		if (m_ColosseumMatchStart)
		{
			m_ColosseumMatchStart->Update(deltaSeconds);
		}
#ifdef _DEBUG
		if (m_ColosseumMatchView)
		{
			m_ColosseumMatchView->Update_DebugPreview(deltaSeconds, m_Replication);
		}
#endif
		return;
	}

	const bool waiting =
		!state.iMatchId || state.ePhase == P::LOADING || (state.ePhase == P::INTRO && tick < state.iPhaseStartTick);

	if (waiting)
	{
		// 참가자 모델·외형 적용이 끝나야 이 경기의 ready를 보낼 수 있다. 입력이 없어도 준비와 만료를 검사한다.
		if (state.iMatchId && state.ePhase == P::LOADING && m_iColosseumReadyMatch != state.iMatchId &&
			m_Replication.Are_ColosseumCharactersReady() && m_pPlayerCommandSink &&
			m_pPlayerCommandSink->Request_ColosseumLoadReady(state.iMatchId))
		{
			m_iColosseumReadyMatch = state.iMatchId;
		}

		if (m_ColosseumLoading)
		{
			LostArk::Shared::S2C_COLOSSEUM_MATCH_FOUND roster;

			if (CLevelTransitionService::Try_Get_ColosseumMatch(roster) && roster.iMatchId == state.iMatchId)
			{
				// 실제 참가자 순서는 서버의 MATCH_FOUND가 확정한다. 용병은 각 팀에서 그 뒤의 슬롯을 사용한다.
				const size_t expected = roster.Participants.size();
				const auto ready = std::count_if(
					state.Participants.begin(),
					state.Participants.end(),
					[expected](const auto& player)
					{
						return player.iArrivalIndex < expected && player.bReady;
					});

				m_ColosseumLoading->Set_Waiting(
					L"\xCC38\xAC00\xC790 \xC900\xBE44 \xC911 (" + std::to_wstring(ready) + L"/" +
					std::to_wstring(expected) + L")");
			}
		}

		// 판단 1. 연출 준비 실패나 상대의 무응답으로 로딩이 무기한 지속되지 않게
		// 한다. 연결 종료로 실패를 알리고 점유한 참가 자리를 반환한다.
		if (GetTickCount64() - m_iColosseumLoadingStartedMs > 180000ull)
		{
			CLevelTransitionService::Report_LoadFailure(
				HRESULT_FROM_WIN32(WAIT_TIMEOUT),
				"Colosseum readiness timed out: " + m_Replication.Get_PlayerPresentationFailure());
			CNetworkManager::Get().Close_ServerConnection();
			CLevelTransitionService::Request_Load(LEVEL::LOBBY, "colosseum.readiness-timeout");
			return;
		}
	}
	else if (m_ColosseumLoading)
	{
		m_ColosseumLoading->Hide();
	}

	if (m_ColosseumIntro && state.iMatchId)
	{
		m_ColosseumIntro->Update(deltaSeconds, m_Replication);
	}

	if (m_ColosseumMatchStart && state.iMatchId)
	{
		m_ColosseumMatchStart->Update_ServerTimeline(state, tick);
	}

	if (m_ColosseumMatchView && state.iMatchId)
	{
		m_ColosseumMatchView->Update(deltaSeconds, m_Replication, state, tick);

		if (m_ColosseumMatchView->Consume_ReturnIntent() && m_pPlayerCommandSink)
		{
			m_pPlayerCommandSink->Request_ColosseumReturn(state.iMatchId);
		}
	}
}

bool_t CLevel_Development::Load_TriggerMarkers(const char* pAreaId)
{
	if (nullptr == pAreaId)
	{
		return false;
	}

	/* 서버와 상호작용 안내가 사용하는 Gameplay.world.json에서
	   같은 방식으로 박스 중심을 읽는다. 별도로 좌표를 복사하거나
	   추측하지 않는다. */
	CWorldGameplayDocument world;
	string strStatus;
	const std::filesystem::path path =
		CMapAssetCatalog::Get_MapDataRoot().parent_path() / "World" / (string(pAreaId) + ".viewer.world.json");

	if (!world.Load(path, pAreaId, strStatus))
	{
		OutputDebugStringA(("[MaharakaTriggerMarker] " + strStatus + "\n").c_str());
		return false;
	}

	vector<TRIGGER_MARKER> staged;

	// 판단 1. staged에 넣을 값은 world.Get_Placements()의 각 항목에서 가져온다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : world.Get_Placements())
	{
		/* 표식은 플레이어가 밟을 출발 박스 jump1/jump2/jump3에 둔다.
		   비활성 도착 박스 jump*_1에는 이벤트가 없으며 베른 출구와 경기 시작은
		   changeLevel·playSequence라서 대상에서 제외한다. */
		if (WORLD_PLACEMENT_KIND::TRIGGER_BOX != placement.eKind || !placement.isEnabled ||
			1u != placement.triggerEvents.size() ||
			WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER != placement.triggerEvents.front().eKind)
		{
			continue;
		}

		TRIGGER_MARKER marker;
		marker.placementId = placement.placementId;
		XMStoreFloat4x4(
			&marker.rootWorld,
			XMMatrixTranslation(placement.position.x, placement.position.y, placement.position.z));
		staged.push_back(std::move(marker));
	}

	Clear_TriggerMarkers();
	m_TriggerMarkers = std::move(staged);

	return true;
}

// m_TriggerMarkers에 보관한 항목을 비운다.
void CLevel_Development::Clear_TriggerMarkers()
{
	// 판단 1. m_TriggerMarkers에는 개별 적용 대상이 들어 있다. handle.iValue 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (auto& marker : m_TriggerMarkers)
	{
		EFFECT_WORLD_ROOT_HANDLE handle;
		handle.iValue = marker.iHandleValue;
		CEffectPresentationService::Stop_WorldRoot(handle);
	}

	m_TriggerMarkers.clear();
}

// 호출 위치 · CLevel_Development::Update_MaharakaMap
// deltaSeconds가 유한하지 않은 경우 또는 deltaSeconds 값이 0.f 미만인 경우 이 단계에서 반환한다.
void CLevel_Development::Update_TriggerMarkerClocks(const f32_t deltaSeconds)
{
	if (!std::isfinite(deltaSeconds) || deltaSeconds < 0.f)
	{
		return;
	}

	// 판단 1. m_TriggerMarkers에는 개별 적용 대상이 들어 있다. marker.clockStarted 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (auto& marker : m_TriggerMarkers)
	{
		if (marker.retired)
		{
			continue;
		}

		if (marker.clockStarted)
		{
			marker.seconds = std::fmod(marker.seconds + deltaSeconds, 7.f);
		}

		marker.clockStarted = true;
	}
}

// 호출 위치 · CreateDevelopment(LevelRegistry.cpp)
// 요청한 eLevel에 맞춰 개발 레벨을 생성한다. 초기화가 끝난 인스턴스만 반환한다.
unique_ptr<CLevel_Development> CLevel_Development::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const LEVEL eLevel)
{
	auto instance = unique_ptr<CLevel_Development>(new CLevel_Development(pDevice, pContext, eLevel));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize()))
	{
		return nullptr;
	}

	return instance;
}
NS_END
