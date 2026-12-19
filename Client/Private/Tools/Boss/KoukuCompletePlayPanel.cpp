#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "KoukuCompletePlayPanel.h"
#include "KoukuRaidPlaybackSession.h"
#include "ClientPresentationResources.h"
#include "KoukuSaydonActionWorkbench.h"
#include "ActionWorkbenchSessions.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "ClientReplication.h"
#include "KoukuSaydonBossTool.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPatternTestService.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Level_KoukuSaydonArena.h"
#include "imgui.h"

NS_BEGIN(Client)
void CKoukuCompletePlayPanel::Render(const function<void(string&)>& openBingoParent)
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.KoukuCompletePlay");
	if (!ImGui::CollapsingHeader("KoukuSaydon Complete Play (Server Boss Replay)"))
	{
		return;
	}

	m_ActionWorkbenches.Ensure_KoukuBoss();
	Configure_BossPlayback();
	ImGui::TextWrapped(
		"Complete Play runs the selected Gate and its Saved Pattern Flow. Bingo begins its repeating flow after Server preparation.");

	if (ImGui::SmallButton(
			m_bKoukuCompletePlayLoadAttempted ? "Reload KoukuSaydon Inventory" : "Load KoukuSaydon Inventory"))
	{
		(void)m_ActionWorkbenches.KoukuBoss()->Reload(m_strKoukuCompletePlayStatus);
		m_bKoukuCompletePlayLoadAttempted = true;
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(
		m_ActionWorkbenches.KoukuPattern() &&
		(m_ActionWorkbenches.KoukuPattern()->Is_Dirty() || m_ActionWorkbenches.KoukuPattern()->Is_PublishRunning()));

	// 판단 1. ‘Publish Saved Patterns’에 선택 입력이 들어온 프레임에만 m_ActionWorkbenches.KoukuBoss을 호출한다.
	if (ImGui::SmallButton("Publish Saved Patterns##KoukuCompletePlay"))
	{
		(void)m_ActionWorkbenches.KoukuBoss()->Request_PublishSavedPatterns(m_strKoukuCompletePlayStatus);
	}

	ImGui::EndDisabled();

	if (!m_bKoukuCompletePlayLoadAttempted)
	{
		ImGui::TextDisabled("Load the published Boss Patterns tree.");
		return;
	}

	auto bodyVisibility = CClientReplication::Get_GlobalCombatDebugVisibility();
	bool_t showBodyColliders = bodyVisibility.bPlayerBodyCollider && bodyVisibility.bBossBodyCollider;

	if (ImGui::Checkbox("Player / Boss Body Colliders##KoukuCompletePlay", &showBodyColliders))
	{
		bodyVisibility.bPlayerBodyCollider = showBodyColliders;
		bodyVisibility.bBossBodyCollider = showBodyColliders;
		CClientReplication::Set_GlobalCombatDebugVisibility(bodyVisibility);
	}

	ImGui::Checkbox("Bingo Hammer Colliders##KoukuCompletePlay", &m_bKoukuBingoHammerColliders);
	static const char* labels[] = {
		"\x31\xEA\xB4\x80\xEB\xAC\xB8",
		"\x32\xEA\xB4\x80\xEB\xAC\xB8",
		"\x33\xEA\xB4\x80\xEB\xAC\xB8",
		"\xEB\xB9\x99\xEA\xB3\xA0"};
	static const char* gates[] = {"GATE1", "GATE2", "GATE3", "BINGO"};

	m_iKoukuCompletePlayGate = (std::clamp)(m_iKoukuCompletePlayGate, 0, 3);

	if (ImGui::Combo("Gate##KoukuCompletePlayGate", &m_iKoukuCompletePlayGate, labels, 4))
	{
		m_iKoukuCompletePlaySelection = 0;
		m_strKoukuCompletePlayPatternId.clear();
	}

	const string gate = gates[m_iKoukuCompletePlayGate];
#ifdef _DEBUG
	if (gate == "BINGO" && ImGui::Button("Open Bingo Parent"))
	{
		openBingoParent(m_strKoukuCompletePlayStatus);
	}
#endif
	if (ImGui::Combo(
			"Category##KoukuCompletePlay",
			&m_iKoukuCompletePlayCategory,
			"Saved Pattern Flow\0All Patterns\0"))
	{
		m_iKoukuCompletePlaySelection = 0;
		m_strKoukuCompletePlayPatternId.clear();
	}

	const auto& patterns = m_ActionWorkbenches.KoukuBoss()->Get_ProductPatterns();
	const auto& bundles = m_ActionWorkbenches.KoukuBoss()->Get_ProductBundles();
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

	if (ImGui::BeginChild("KoukuCompletePlayInventory", ImVec2(0, 720), true))
	{
		(void)(m_iKoukuCompletePlayCategory == 0
				   ? m_ActionWorkbenches.KoukuBoss()
						 ->Render_SavedPatternFlow(gate, m_iKoukuCompletePlaySelection, m_strKoukuCompletePlayPatternId)
				   : m_ActionWorkbenches.KoukuBoss()
						 ->Render_PatternTree(gate, m_iKoukuCompletePlaySelection, m_strKoukuCompletePlayPatternId));
	}

	ImGui::EndChild();

	const auto* pattern = m_iKoukuCompletePlaySelection == 3 ? findPattern(m_strKoukuCompletePlayPatternId) : nullptr;
	const auto selectedBundle = std::find_if(
		bundles.begin(),
		bundles.end(),
		[&](const auto& b)
		{
			return m_iKoukuCompletePlaySelection == 2 && b.strBundleId == m_strKoukuCompletePlayPatternId &&
				   b.strGateId == gate;
		});
	const bool bundleSelected = selectedBundle != bundles.end();
	const auto* savedFlow = gate == "BINGO" ? m_ActionWorkbenches.KoukuBoss()->Get_SavedFlow(gate) : nullptr;
	const bool bingoParentSelected =
		m_iKoukuCompletePlaySelection == 4 && savedFlow && m_strKoukuCompletePlayPatternId == savedFlow->strFlowId;

	if (bingoParentSelected)
	{
		ImGui::TextWrapped(
			"Selected: Bingo Complete [Parent]. Plays Common Logic, opening and repeating Patterns, with the saved special Parent.");
	}
	else if (bundleSelected)
	{
		ImGui::Text("Selected bundle: %s", selectedBundle->strDisplayName.c_str());

		for (const auto& member : selectedBundle->Members)
		{
			const auto* p = findPattern(member.strPatternId);
			ImGui::BulletText(
				"%s -> %s | %u ms",
				member.strTargetBossPlacementId.c_str(),
				p ? p->strDisplayName.c_str() : member.strPatternId.c_str(),
				member.iStartOffsetMs);
		}

		if (!selectedBundle->strLoadError.empty())
		{
			ImGui::TextWrapped("%s", selectedBundle->strLoadError.c_str());
		}
	}
	else if (pattern)
	{
		ImGui::TextWrapped(
			"Selected Pattern: %s | %s",
			pattern->strDisplayName.c_str(),
			pattern->strTargetBossPlacementId.c_str());

		if (!pattern->strLoadError.empty())
		{
			ImGui::TextWrapped("%s", pattern->strLoadError.c_str());
		}
	}
	else
	{
		ImGui::TextDisabled(
			gate == "BINGO" ? "Select Bingo Complete [Parent], a bundle or a child Pattern."
							: "Select a playback bundle or child Pattern. Parent folders are not executable.");
	}

	auto& service = CKoukuSaydonPatternTestService::Get();

	const auto test = service.Get_Snapshot();
	const auto flow = service.Get_FlowSnapshot();
	const bool preparing = m_ActionWorkbenches.KoukuBoss()->Is_PlayPreparationPending();
	const bool arena = ETOUI(LEVEL::KOUKUSAYDON_ARENA) == CGameInstance::Get().Get_CurrentLevelID();

	const auto patternReady = [&](const string& id)
	{
		const auto* row = findPattern(id);

		return row && row->strGateId == gate && row->strLoadError.empty() && !row->Stages.empty();
	};
	const bool bingoParentReady =
		bingoParentSelected && !savedFlow->Entries.empty() && patternReady(savedFlow->strBingoSpecialPatternId) &&
		std::all_of(
			savedFlow->Entries.begin(),
			savedFlow->Entries.end(),
			[&](const auto& entry)
			{
				if (entry.strKind == "PATTERN")
				{
					return patternReady(entry.strTargetId);
				}

				const auto found = std::find_if(
					bundles.begin(),
					bundles.end(),
					[&](const auto& row)
					{
						return entry.strKind == "BUNDLE" && row.strBundleId == entry.strTargetId &&
							   row.strGateId == gate;
					});

				return found != bundles.end() && found->strLoadError.empty() && !found->Members.empty();
			}) &&
		(!m_ActionWorkbenches.KoukuPattern() || (!m_ActionWorkbenches.KoukuPattern()->Is_Dirty() &&
												 !m_ActionWorkbenches.KoukuPattern()->Is_PublishRunning())) &&
		(!m_ActionWorkbenches.Sequence() ||
		 (!m_ActionWorkbenches.Sequence()->Is_Dirty() && !m_ActionWorkbenches.Sequence()->Is_PublishRunning()));
	const bool ready = bingoParentSelected ? bingoParentReady
					   : bundleSelected    ? selectedBundle->strLoadError.empty() && !selectedBundle->Members.empty()
										   : pattern && pattern->strGateId == gate && pattern->strLoadError.empty();
	const bool sequencePlaying =
		m_RaidPlayback.Has_PendingOrActivePlay() ||
		(m_ActionWorkbenches.Sequence() && m_ActionWorkbenches.Sequence()->Is_CompleteSequencePlaying());

	ImGui::BeginDisabled(!arena || !ready || test.Is_InFlight() || flow.bActive || sequencePlaying || preparing);

	const auto prepareSavedProduct = [&]()
	{
		if (m_ActionWorkbenches.KoukuPattern() && m_ActionWorkbenches.KoukuPattern()->Has_Composition())
		{
			if (m_ActionWorkbenches.KoukuPattern()->Is_PublishRunning())
			{
				m_strKoukuCompletePlayStatus =
					"Publish All Patterns is still running. Wait for completion before Complete Play.";
				return false;
			}

			if (m_ActionWorkbenches.KoukuPattern()->Is_Dirty())
			{
				m_strKoukuCompletePlayStatus =
					"Save Composition changes and use Publish All Patterns before Complete Play.";
				return false;
			}
		}

		if (!m_ActionWorkbenches.KoukuBoss()->Reload(m_strKoukuCompletePlayStatus))
		{
			return false;
		}

		// dirty가 없는 편집기도 외부 publish 이전의 revision을 보유할 수 있다.
		// 열린 편집기의 draft와 선택은 보존하고 저장된 원본을 비교한다.
		CKoukuSaydonCompositionDocument savedComposition;

		if (!savedComposition.Reload(m_strKoukuCompletePlayStatus))
		{
			return false;
		}

		const auto savedRevision = savedComposition.Get_LastGood().iRevision;
		const auto publishedRevision = m_ActionWorkbenches.KoukuBoss()->Get_SourceRevision();

		if (savedRevision != publishedRevision)
		{
			m_strKoukuCompletePlayStatus = "Saved Composition revision " + std::to_string(savedRevision) +
										   " differs from published revision " + std::to_string(publishedRevision) +
										   ". Use Publish Saved Patterns here, then retry Complete Play.";
			return false;
		}

		return true;
	};
	const string playLabel =
		(bingoParentSelected ? "Complete Play - Bingo Parent"
		 : bundleSelected    ? "Complete Play - " + std::to_string(selectedBundle->Members.size()) + " actors"
							 : "Complete Play - Selected Pattern") +
		string("##KoukuServerPattern");

	if (ImGui::Button(playLabel.c_str()))
	{
		if (bingoParentSelected)
		{
			(void)Try_StartGate(gate, m_strKoukuCompletePlayStatus);
		}
		else
		{
			// Reload가 UI 포인터의 원본 목록을 교체할 수 있으므로 선택 ID를 값으로 먼저 복사한다.
			const string selectedId = bundleSelected ? selectedBundle->strBundleId : pattern->strPatternId;

			if (prepareSavedProduct())
			{
				if (bundleSelected)
				{
					(void)m_ActionWorkbenches.KoukuBoss()->Play_SavedBundleById(
						selectedId,
						m_strKoukuCompletePlayStatus);
				}
				else
				{
					(void)m_ActionWorkbenches.KoukuBoss()->Play_SavedPatternById(
						selectedId,
						m_strKoukuCompletePlayStatus);
				}
			}
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!arena || (!sequencePlaying && !flow.bActive && !test.Can_Stop() && !preparing));

	if (ImGui::Button("Stop Complete Play"))
	{
		if (preparing)
		{
			(void)m_ActionWorkbenches.KoukuBoss()->Cancel_PlayPreparation(m_strKoukuCompletePlayStatus);
		}
		else if (sequencePlaying)
		{
			Cancel("Complete Play stop requested.");
		}
		else
		{
			(void)service.Stop(m_strKoukuCompletePlayStatus);
		}
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(test.strBundleId.empty() || sequencePlaying || flow.bActive || !test.iRoomTestEpoch);

	if (ImGui::Button("Restart Bundle"))
	{
		(void)service.Restart_Bundle(m_strKoukuCompletePlayStatus);
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::BeginDisabled(!arena || test.Is_InFlight() || flow.bActive || sequencePlaying || preparing);

	if (ImGui::Button(gate == "BINGO" ? "Complete Play - Bingo Parent" : "Complete Play - Sequences + Pattern Flow"))
	{
		(void)Try_StartGate(gate, m_strKoukuCompletePlayStatus);
	}

	ImGui::SameLine();

	if (ImGui::Button("Play Saved Pattern Flow"))
	{
		(void)m_ActionWorkbenches.KoukuBoss()->Play_PatternFlow(gate, m_strKoukuCompletePlayStatus);
	}

	ImGui::SameLine();

	if (ImGui::Button("Composition Play All") && prepareSavedProduct())
	{
		(void)m_ActionWorkbenches.KoukuBoss()->Play_CompositionAll(gate, m_strKoukuCompletePlayStatus);
	}

	ImGui::EndDisabled();

	if (preparing)
	{
		ImGui::TextWrapped("%s", m_ActionWorkbenches.KoukuBoss()->Get_Status().c_str());
	}

	m_RaidPlayback.Render_PreparationDiagnostics();
	ImGui::Text("Individual pattern: %s", Describe_KoukuSaydonPatternTestState(test.eState));

	if (!flow.strStatus.empty())
	{
		ImGui::TextWrapped("%s", flow.strStatus.c_str());
	}

	if (!test.strBundleId.empty())
	{
		ImGui::Text(
			"Bundle %s | run %u | common tick %u",
			test.strBundleId.c_str(),
			test.iRoomTestEpoch,
			test.iCommonStartTick);
	}

	for (const auto& member : test.Members)
	{
		ImGui::BulletText(
			"%s | boss %u | %s | state %u",
			member.strMemberId.c_str(),
			member.iBossNetEntityId,
			member.strPatternId.c_str(),
			unsigned(member.eState));
	}

	const auto* raidArena = CLevel_KoukuSaydonArena::Get_Active();

	if (!raidArena || !raidArena->Get_KoukuRaidState().iRunEpoch ||
		test.strStatus != "Level changed; no KoukuSaydon Server pattern is Live in this Client session.")
	{
		ImGui::TextWrapped("%s", test.strStatus.c_str());
	}

	// 판단 2. 제출 직후에는 대기 메시지를 한 번 표시하고 이후 결과 판정은 서비스가 맡는다.
	if (!m_strKoukuCompletePlayStatus.starts_with("Waiting for the Server to admit") &&
		m_strKoukuCompletePlayStatus != test.strStatus)
	{
		ImGui::TextWrapped("%s", m_strKoukuCompletePlayStatus.c_str());
	}

	// 이전 레이드 상태의 broadcast가 위 표시 상태를 갱신하더라도
	// 아직 결론 나지 않았거나 거부된 명령의 상태 메시지는 보존한다.
	const auto& replyStatus = m_RaidPlayback.Get_ReplyStatus();

	if (!replyStatus.empty() && replyStatus != m_strKoukuCompletePlayStatus && replyStatus != test.strStatus)
	{
		ImGui::TextWrapped("%s", replyStatus.c_str());
	}
}

// 보스툴 생성·재사용 경로가 같은 Complete Play 소유자를 바라보도록 연결한다.
// 보스 도구의 콜백은 이 패널을 차용한다. 도구는 저작 세션의 명시적 종료에서 먼저 해제된다.
void CKoukuCompletePlayPanel::Configure_BossPlayback()
{
	if (!m_ActionWorkbenches.KoukuBoss())
	{
		return;
	}

	m_ActionWorkbenches.KoukuBoss()->Set_CompletePlayAdmission(
		[this](string_view gate, string& status)
		{
			return Try_StartGate(gate, status);
		});
	m_ActionWorkbenches.KoukuBoss()->Set_PatternFlowPreviewAdmission(
		[this](const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, const uint32_t revision, string& status)
		{
			return Try_StartPatternFlow(flow, revision, status);
		});
	m_ActionWorkbenches.KoukuBoss()->Set_CompletePlayControl(
		[this]()
		{
			Cancel("Stopped from Battle Patterns.");
		},
		[this]()
		{
			// 판단 1. 준비/응답 대기도 실행 소유권이다. UI가 두 번째 START를 보내거나 중지를 놓치지 않게 한다.
			if (m_RaidPlayback.Has_PendingOrActivePlay())
			{
				return true;
			}

			const auto* arena = CLevel_KoukuSaydonArena::Get_Active();

			// 판단 2. arena의 멤버 Get_KoukuRaidState에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!arena)
			{
				return false;
			}

			using LostArk::Shared::KOUKUSAYDON_RAID_PHASE;
			const auto phase = arena->Get_KoukuRaidState().ePhase;

			return phase == KOUKUSAYDON_RAID_PHASE::PREPARING || phase == KOUKUSAYDON_RAID_PHASE::CINEMATIC ||
				   phase == KOUKUSAYDON_RAID_PHASE::COMBAT || phase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE ||
				   phase == KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME || phase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY;
		},
		[this]()
		{
			return m_strKoukuCompletePlayStatus;
		});
}

// 호출 위치 · CKoukuCompletePlayPanel::Render
// 선택한 관문을 시작할 수 있는지 확인하고 실제 재생 세션에 요청한다.
bool_t CKoukuCompletePlayPanel::Try_StartGate(const string_view gateId, string& status)
{
	if (!Prepare_Gate(gateId, status) || !m_RaidPlayback.Begin_Gate(gateId, *m_ActionWorkbenches.KoukuBoss(), status))
	{
		return false;
	}

	m_strKoukuCompletePlayStatus = status;

	return true;
}

// 패널이 보유한 Complete Play 준비 요청을 취소한다.
void CKoukuCompletePlayPanel::Cancel(const string& status)
{
	m_RaidPlayback.Cancel(status, m_Resources.Find_RaidPlayer(), m_strKoukuCompletePlayStatus);
}

// 준비 작업을 프레임마다 확인해 게시·리소스 준비가 끝난 뒤 재생으로 넘어가게 한다.
void CKoukuCompletePlayPanel::Update_Preparation()
{
	auto* const pattern = m_ActionWorkbenches.KoukuPattern();
	auto* const boss = m_ActionWorkbenches.KoukuBoss();

	if (pattern && pattern->Consume_ServerPlayCancelRequest())
	{
		pattern->Cancel_DraftPlayPreparation();

		if (boss)
		{
			(void)boss->Cancel_PlayPreparation(m_strKoukuCompletePlayStatus);
		}
	}

	// 판단 1. boss의 멤버 Is_PlayPreparationPending에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!boss)
	{
		return;
	}

	const bool preparing = boss->Is_PlayPreparationPending();

	if (preparing)
	{
		boss->Update();
		m_strKoukuCompletePlayStatus = boss->Get_Status();
	}

	if (pattern && (preparing || pattern->Needs_ServerPreparationSync()))
	{
		pattern->Set_ServerPlayPreparationPending(
			boss->Is_PlayPreparationPending(),
			preparing ? string_view(boss->Get_Status()) : string_view{});
	}
}

void CKoukuCompletePlayPanel::Update_Gate()
{
	auto* const player = m_Resources.Find_RaidPlayer();
	const bool inArena = CLevel_KoukuSaydonArena::Get_Active() != nullptr;

	// 판단 1. 관문 방송은 다른 파티원이 시작할 수 있다. 퇴장 첫 프레임에는 이전 세대의 연출도 반드시 정리한다.
	if (inArena || m_bWasInKoukuArena || m_RaidPlayback.Has_PendingOrActivePlay() ||
		(player && player->Preview_IsServerClock()))
	{
		m_RaidPlayback
			.Update(m_ActionWorkbenches, m_ActionWorkbenches.KoukuBoss(), player, m_strKoukuCompletePlayStatus);
	}

	m_bWasInKoukuArena = inArena;
}

// 게시 작업의 진행·완료 상태를 확인해 Complete Play에서 사용할 revision을 갱신한다.
void CKoukuCompletePlayPanel::Update_Publish(ISequencerAuthoringCommands& commands)
{
	m_ActionWorkbenches.Update_KoukuPublish(m_strKoukuCompletePlayStatus, commands);
}

// 호출 위치 · CKoukuCompletePlayPanel::Try_StartGate
bool_t CKoukuCompletePlayPanel::Prepare_Gate(const string_view gateId, string& status, const bool_t flowPreview)
{
	auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	if (!arena || !arena->Get_PlayerCommandSink() || m_RaidPlayback.Has_PendingOrActivePlay() ||
		(m_ActionWorkbenches.KoukuBoss() && m_ActionWorkbenches.KoukuBoss()->Is_PlayPreparationPending()) ||
		CKoukuSaydonPatternTestService::Get().Get_Snapshot().Is_InFlight() ||
		CKoukuSaydonPatternTestService::Get().Get_FlowSnapshot().bActive)
	{
		status = "Complete Play requires an idle Kouku arena with a Server connection.";
		return false;
	}

	if (gateId != "GATE1" && gateId != "GATE2" && gateId != "GATE3" && gateId != "BINGO")
	{
		status = "Complete raid playback requires a saved Gate or Bingo flow.";
		return false;
	}

	if ((m_ActionWorkbenches.KoukuPattern() &&
		 (m_ActionWorkbenches.KoukuPattern()->Is_Dirty() || m_ActionWorkbenches.KoukuPattern()->Is_PublishRunning())) ||
		(m_ActionWorkbenches.Sequence() &&
		 (m_ActionWorkbenches.Sequence()->Is_Dirty() || m_ActionWorkbenches.Sequence()->Is_PublishRunning())))
	{
		status = "Save the Action and Sequence documents and publish before Complete Play.";
		return false;
	}

	m_ActionWorkbenches.Ensure_KoukuBoss();
	Configure_BossPlayback();

	// 판단 1. Preview의 Flow는 호출자가 검증한 값 사본이다. Reload로 편집 중인 목록을 교체하지 않는다.
	// 실제 패턴 본문과 리소스는 기존 게시 inventory를 사용하고 준비 완료 시 다시 검증한다.
	if (flowPreview)
	{
		return true;
	}

	if (!m_ActionWorkbenches.KoukuBoss()->Reload(status) ||
		!m_ActionWorkbenches.KoukuBoss()->Validate_PatternFlow(gateId, status))
	{
		return false;
	}

	CKoukuSaydonCompositionDocument actions;

	if (!actions.Reload(status))
	{
		return false;
	}

	if (actions.Get_LastGood().iRevision != m_ActionWorkbenches.KoukuBoss()->Get_SourceRevision())
	{
		status = "Saved Actions differ from the published Product. Publish Saved Patterns, then retry.";
		return false;
	}

	return true;
}

// Boss Tool에서 클릭한 현재 Flow만 실행별 요청에 복사한다. 게시 패턴·번들·Sequence의
// revision과 준비 경로는 Complete Play와 같고, 순서/HP 편집은 Save/Publish를 요구하지 않는다.
// 준비 실패는 이 임시 요청만 폐기하며 이전 실행이나 사용자의 편집 내용을 바꾸지 않는다.
// 호출 위치 · CKoukuCompletePlayPanel::Configure_BossPlayback
bool_t CKoukuCompletePlayPanel::Try_StartPatternFlow(
	const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, const uint32_t publishedRevision, string& status)
{
	if (!Prepare_Gate(flow.strGateId, status, true) ||
		!m_RaidPlayback.Begin_FlowPreview(flow, publishedRevision, *m_ActionWorkbenches.KoukuBoss(), status))
	{
		return false;
	}

	m_strKoukuCompletePlayStatus = status;

	return true;
}

// 생성 인자 workbenches로 m_ActionWorkbenches를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
CKoukuCompletePlayPanel::CKoukuCompletePlayPanel(
	CActionWorkbenchSessions& workbenches, CKoukuRaidPlaybackSession& playback, CClientPresentationResources& resources)
	: m_ActionWorkbenches(workbenches), m_RaidPlayback(playback), m_Resources(resources)
{
}
NS_END
