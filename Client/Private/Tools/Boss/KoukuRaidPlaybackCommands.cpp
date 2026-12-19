#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "../../Presentation/KoukuRaidDiagnostics.h"
#include "KoukuRaidPlaybackSession.h"
#include "ActionWorkbenchSessions.h"
#include "GameInstance.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonBossTool.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPatternTestService.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Level_KoukuSaydonArena.h"
#include "Network/PacketWriter.h"
#include "NetworkManager.h"
#include "PlayerCommandSink.h"
#include "Profiler.h"
#include "imgui.h"

using namespace Client::KoukuRaidDetail;
using namespace LostArk::Shared;

NS_BEGIN(Client)
void CKoukuRaidPlaybackSession::Update(
	const CActionWorkbenchSessions& workbenches,
	CKoukuSaydonBossTool* bossTool,
	CKoukuSaydonPresentationPlayer* player,
	string& playbackStatus)
{
	auto* arena = Resolve_ConnectedArena(player, playbackStatus);

	if (!arena)
	{
		return;
	}

	// 판단 1. 완주 준비 작업이 있는 동안에는 준비 결과부터 확인한다. 필요한 자료를 아직 모으고 있으면 서버 재생 단계로
	// 진행하지 않고 다음 프레임을 기다린다.
	if (m_KoukuRaidResourcePreparation && !Advance_StartPreparation(*arena, workbenches, bossTool, playbackStatus))
	{
		return;
	}

	Update_ActiveRaid(*arena, player, playbackStatus);
}

bool CKoukuRaidPlaybackSession::Advance_StartPreparation(
	CLevel_KoukuSaydonArena& arena,
	const CActionWorkbenchSessions& workbenches,
	CKoukuSaydonBossTool* bossTool,
	string& playbackStatus)
{
	const auto& pending = *m_KoukuRaidResourcePreparation;
	const auto fail = [&](string reason)
	{
		m_KoukuRaidResourcePreparation.reset();
		arena.Debug_ResetCompletePlayPreparation();
		playbackStatus = "Complete raid preparation stopped; no Server start was sent. " + reason;
	};

	if (!CNetworkManager::Get().Is_Connected() || !arena.Get_PlayerCommandSink() ||
		pending.worldGeneration != CNetworkManager::Get().Get_WorldInboundGeneration() ||
		pending.request.ExpectedGameplayRevision !=
			CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision)
	{
		fail("The connected world or gameplay revision changed.");
		return false;
	}

	// 판단 1. 서버 연결·명령 소비자·대상 아레나를 확인하고 준비 마감 시각을 넘으면 중단한다. 다음 프레임까지 기다릴
	// 준비 작업과 다시 시작해야 할 실패를 구분한다.
	if (std::chrono::steady_clock::now() >= pending.deadline)
	{
		fail("Preparation exceeded 20 minutes. " + playbackStatus);
		return false;
	}

	if ((workbenches.KoukuPattern() &&
		 (workbenches.KoukuPattern()->Is_Dirty() || workbenches.KoukuPattern()->Is_PublishRunning())) ||
		(workbenches.Sequence() &&
		 (workbenches.Sequence()->Is_Dirty() || workbenches.Sequence()->Is_PublishRunning())) ||
		(bossTool && bossTool->Is_PlayPreparationPending()) ||
		CKoukuSaydonPatternTestService::Get().Get_Snapshot().Is_InFlight() ||
		CKoukuSaydonPatternTestService::Get().Get_FlowSnapshot().bActive)
	{
		fail("An editor mutation or another playback replaced this preparation.");
		return false;
	}

	bool ready = false;
	string reason;

	if (!arena.Debug_PrepareCompletePlayResources(
			pending.patternIds,
			{},
			pending.request.iActionSourceRevision,
			ready,
			reason,
			pending.request.strStartGateId != "BINGO"))
	{
		fail(reason);
		return false;
	}

	playbackStatus = std::move(reason);

	if (!ready)
	{
		return false;
	}

	CKoukuSaydonCompositionDocument actions;
	CKoukuSaydonCompositionDocument sequences(CKoukuSaydonCompositionDocument::Resolve_SequencePath());
	CKoukuSaydonBossTool product;

	if (!pending.request.FlowPreview && !actions.Reload(reason))
	{
		fail("Saved Action reload failed: " + reason);
		return false;
	}

	if (!sequences.Reload(reason))
	{
		fail("Saved Sequence reload failed: " + reason);
		return false;
	}

	if (!product.Reload(reason))
	{
		fail("Published Action reload failed: " + reason);
		return false;
	}

	if (!pending.request.FlowPreview && actions.Get_LastGood().iRevision != pending.request.iActionSourceRevision)
	{
		fail(RevisionMismatch("Saved Action", pending.request.iActionSourceRevision, actions.Get_LastGood().iRevision));
		return false;
	}

	if (product.Get_SourceRevision() != pending.request.iActionSourceRevision)
	{
		fail(RevisionMismatch("Published Action", pending.request.iActionSourceRevision, product.Get_SourceRevision()));
		return false;
	}

	if (sequences.Get_LastGood().iRevision != pending.request.iSequenceSourceRevision)
	{
		fail(RevisionMismatch(
			"Saved Sequence",
			pending.request.iSequenceSourceRevision,
			sequences.Get_LastGood().iRevision));
		return false;
	}

	const auto request = pending.request;

	if (!arena.Get_PlayerCommandSink()->Request_KoukuRaid(request))
	{
		fail("The prepared raid request could not be submitted.");
		return false;
	}

	m_KoukuRaidResourcePreparation.reset();
	arena.Expect_KoukuRaidReply(request.iRequestSequence);
	m_KoukuRaidRequest = request;
	m_iKoukuRaidPendingRequest = request.iRequestSequence;
	m_KoukuRaidReplyDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	m_iKoukuCompletePlayWorldGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();
	m_strKoukuRaidReplyStatus.clear();
	playbackStatus = "All raid resources prepared; waiting for Server admission.";
	Record_KoukuRaidRequestEvent(
		"kouku.raid.request.sent",
		request,
		m_iKoukuCompletePlayWorldGeneration,
		request.iExpectedRunEpoch,
		{});

	return true;
}
NS_END

// 호출 위치 · CKoukuRaidPlaybackSession::Update

NS_BEGIN(Client)
bool CKoukuRaidPlaybackSession::Begin_Gate(const string_view gateId, CKoukuSaydonBossTool& bossTool, string& status)
{
	CKoukuSaydonCompositionDocument sequences(CKoukuSaydonCompositionDocument::Resolve_SequencePath());

	if (!sequences.Reload(status))
	{
		return false;
	}

	// 판단 1. 관문 시퀀스를 새로 읽어 확인한 뒤 사용 가능한 요청 번호를 배정한다. 번호가 없으면 어느 서버 결과와
	// 짝지을지 알 수 없어 실행하지 않는다.
	if (!m_iNextKoukuRaidRequest)
	{
		status = "Raid request sequence is exhausted.";
		return false;
	}

	auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST request;
	request.iRequestSequence = m_iNextKoukuRaidRequest++;
	request.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
	request.ExpectedGameplayRevision = CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision;
	request.iActionSourceRevision = bossTool.Get_SourceRevision();
	request.iSequenceSourceRevision = sequences.Get_LastGood().iRevision;
	request.strStartGateId = string(gateId);
	KOUKU_RAID_RESOURCE_PREPARATION pending;
	pending.request = request;
	pending.patternIds = bossTool.Get_PlayAllPatternIds();
	pending.worldGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();
	pending.deadline = std::chrono::steady_clock::now() + std::chrono::minutes(20);
	arena->Debug_ResetCompletePlayPreparation();
	m_KoukuRaidResourcePreparation = std::move(pending);
	m_strKoukuRaidReplyStatus.clear();
	status = "Preparing all raid Effect/Sequence/WORLD dependencies before the Server start request.";

	return true;
}

// 직접 호출 · CKoukuCompletePlayPanel::Try_StartPatternFlow(KoukuCompletePlayPanel.cpp)
// 패턴 목록이 기대한 게시 revision과 일치할 때만 흐름 미리보기를 시작한다.
bool CKoukuRaidPlaybackSession::Begin_FlowPreview(
	const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow,
	const uint32_t publishedRevision,
	CKoukuSaydonBossTool& bossTool,
	string& status)
{
	if (!publishedRevision || bossTool.Get_SourceRevision() != publishedRevision)
	{
		status = "The published Pattern inventory changed before Pattern Flow preparation.";
		return false;
	}

	CKoukuSaydonCompositionDocument sequences(CKoukuSaydonCompositionDocument::Resolve_SequencePath());

	if (!sequences.Reload(status))
	{
		return false;
	}

	if (!m_iNextKoukuRaidRequest)
	{
		status = "Raid request sequence is exhausted.";
		return false;
	}

	KOUKU_RAID_FLOW_PREVIEW_WIRE preview;
	preview.strFlowId = flow.strFlowId;
	preview.strLoopStartEntryId = flow.strLoopStartEntryId;
	preview.strBingoSpecialPatternId = flow.strBingoSpecialPatternId;

	// 판단 1. preview.Entries에 넣을 값은 flow.Entries의 각 항목에서 가져온다.
	for (const auto& entry : flow.Entries)
	{
		if (entry.strKind != "PATTERN" && entry.strKind != "BUNDLE")
		{
			status = "Pattern Flow contains an unsupported entry kind.";
			return false;
		}

		KOUKU_RAID_FLOW_ENTRY_WIRE row;
		row.strEntryId = entry.strEntryId;
		row.strTargetId = entry.strTargetId;
		row.bBundle = entry.strKind == "BUNDLE";
		row.iWaitAfterMs = entry.iWaitAfterMs;
		preview.Entries.push_back(std::move(row));
	}

	for (const auto& group : flow.EntryGroups)
	{
		KOUKU_RAID_FLOW_GROUP_WIRE row;
		row.strGroupId = group.strGroupId;
		row.strStartEntryId = group.strStartEntryId;
		row.strEndEntryId = group.strEndEntryId;
		row.RepeatUntilHealthBars = group.RepeatUntilHealthBars;
		row.bTransitionAtGroupEnd = group.bTransitionAtGroupEnd;
		preview.EntryGroups.push_back(std::move(row));
	}

	C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST request;
	request.iRequestSequence = m_iNextKoukuRaidRequest;
	request.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
	request.ExpectedGameplayRevision = CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision;
	request.iActionSourceRevision = publishedRevision;
	request.iSequenceSourceRevision = sequences.Get_LastGood().iRevision;
	request.strStartGateId = flow.strGateId;
	request.FlowPreview = std::move(preview);
	CPacketWriter validation;

	// 판단 2. 패킷 본문을 끝까지 기록한 경우에만 송신 단계에서 그 바이트를 사용할 수 있다.
	if (!Write_Message(validation, request))
	{
		status = "Pattern Flow order or HP settings exceed the supported playback limits.";
		return false;
	}

	KOUKU_RAID_RESOURCE_PREPARATION pending;
	pending.request = std::move(request);
	pending.patternIds = bossTool.Get_PlayAllPatternIds();

	// 판단 3. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (pending.patternIds.empty())
	{
		status = "Pattern Flow has no published resources to prepare.";
		return false;
	}

	pending.worldGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();
	pending.deadline = std::chrono::steady_clock::now() + std::chrono::minutes(20);
	CLevel_KoukuSaydonArena::Get_Active()->Debug_ResetCompletePlayPreparation();
	m_KoukuRaidResourcePreparation = std::move(pending);
	++m_iNextKoukuRaidRequest;
	m_strKoukuRaidReplyStatus.clear();
	status = "Preparing Pattern Flow preview with the current order and HP settings.";

	return true;
}
NS_END

// 쿠크 레이드 재생 준비나 진행 중인 예약을 취소한다.

NS_BEGIN(Client)
void CKoukuRaidPlaybackSession::Render_PreparationDiagnostics() const
{
	auto& network = CNetworkManager::Get();

	const auto connection = network.Get_SessionDiagnosticSnapshot();
	ImGui::Separator();
	ImGui::Text(
		"Connection: %s | %s | local Player %u | process %lu",
		network.Is_Connected() ? "CONNECTED" : "DISCONNECTED",
		connection.strEndpoint.c_str(),
		network.Get_LocalPlayerId(),
		GetCurrentProcessId());

	if (connection.iLastReceiveUnixMs)
	{
		const auto nowMs =
			std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
				.count();
		const auto ageMs = nowMs > static_cast<int64_t>(connection.iLastReceiveUnixMs)
							   ? nowMs - static_cast<int64_t>(connection.iLastReceiveUnixMs)
							   : 0;

		ImGui::Text("Last packet: %.1f s ago | receive queue: %zu", ageMs / 1000.0, connection.iRawQueueDepth);

		if (ageMs >= 5000)
		{
			ImGui::TextWrapped(
				"No recent Server packet. Readiness below is the last received state, not a live confirmation.");
		}
	}

	const auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. arena의 멤버 Get_KoukuRaidState에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!arena)
	{
		ImGui::TextWrapped("Raid: no active KoukuSaydon arena.");
		return;
	}

	const auto& state = arena->Get_KoukuRaidState();
	const char* phase = Get_PhaseName(state.ePhase);
	ImGui::Text("Server raid: %s | run %u | gate %s", phase, state.iRunEpoch, state.strGateId.c_str());

	if (m_KoukuRaidResourcePreparation)
	{
		ImGui::TextWrapped(
			"Before START: this Client is preparing resources. The Server participant roster is not fixed yet.");
	}

	if (m_iKoukuRaidPendingRequest)
	{
		ImGui::Text("Waiting for the final Server reply to request %u.", m_iKoukuRaidPendingRequest);
	}

	if (!state.strReason.empty())
	{
		ImGui::TextWrapped("Server reason: %s", state.strReason.c_str());
	}

	if (!state.iRunEpoch)
	{
		return;
	}

	const auto count = state.ParticipantPlayerIds.size();
	size_t readyCount = 0u;

	for (size_t i = 0u; i < count; ++i)
	{
		if (state.iReadyMask & (1u << i))
		{
			++readyCount;
		}
	}

	ImGui::Text("Server-confirmed preparation: %zu / %zu | maximum room size: 4", readyCount, count);
	ImGui::ProgressBar(count ? static_cast<float>(readyCount) / static_cast<float>(count) : 0.f);

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("KoukuRaidParticipants", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
	{
		ImGui::TableSetupColumn("Participant");
		ImGui::TableSetupColumn("Server confirmation");
		ImGui::TableSetupColumn("Waiting on");
		ImGui::TableHeadersRow();

		for (size_t i = 0u; i < count; ++i)
		{
			const auto id = state.ParticipantPlayerIds[i];
			const bool local = id == network.Get_LocalPlayerId();
			const bool ready = (state.iReadyMask & (1u << i)) != 0u;
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::Text(
				"Player %u%s%s",
				id,
				local ? " (this Client)" : "",
				id == state.iOwnerPlayerId ? " (owner)" : "");
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(ready ? "READY received" : "READY not received");
			ImGui::TableNextColumn();
			ImGui::TextWrapped(
				"%s",
				ready
					? "Prepared"
					: (local
						   ? "See local preparation below"
						   : "Remote Client preparation / READY delivery. Open its F1 panel for the exact resource stage."));
		}

		ImGui::EndTable();
	}

	const auto& diagnostics = m_KoukuRaidPreparationDiagnostics;

	if (diagnostics.epoch == state.iRunEpoch)
	{
		ImGui::Text("Local preparation stage: %s%s", diagnostics.stage.c_str(), diagnostics.failed ? " [FAILED]" : "");
		ImGui::TextWrapped("%s", diagnostics.detail.c_str());

		const auto local = std::find(
			state.ParticipantPlayerIds.begin(),
			state.ParticipantPlayerIds.end(),
			network.Get_LocalPlayerId());
		const bool serverConfirmed =
			local != state.ParticipantPlayerIds.end() &&
			(state.iReadyMask & (1u << std::distance(state.ParticipantPlayerIds.begin(), local))) != 0u;

		if (serverConfirmed)
		{
			ImGui::TextUnformatted("Server confirmed this Client READY.");
		}
		else if (!diagnostics.submission.empty())
		{
			ImGui::TextWrapped("%s", diagnostics.submission.c_str());
		}

		if (state.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING)
		{
			const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(
									 std::chrono::steady_clock::now() - diagnostics.observedAt)
									 .count();

			ImGui::Text(
				"Preparation observed on this Client: %lld s | Server limit: 20 min",
				static_cast<long long>(seconds));
		}
	}

	if (state.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING)
	{
		ImGui::TextWrapped(
			"%s",
			readyCount == count
				? "All READY confirmations received; waiting for the Server cinematic state."
				: "Playback has not started. It starts automatically after every listed participant is ready. Debug builds use the same barrier.");
	}

	if (state.ePhase == KOUKUSAYDON_RAID_PHASE::ABORTED)
	{
		ImGui::TextWrapped(
			"This run was aborted. Waiting will not restart it; resolve the Server/local reason and start again explicitly.");
	}

	if (!state.strSequencePatternId.empty())
	{
		ImGui::TextWrapped("Sequence: %s", state.strSequencePatternId.c_str());
	}

	if (state.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC)
	{
		ImGui::Text(
			"Sequence ticks: %u -> %u | latest Server tick: %u",
			state.iStartTick,
			state.iEndTick,
			connection.iLastServerTick);
	}
}
NS_END
