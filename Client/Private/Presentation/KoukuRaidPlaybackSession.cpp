#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "KoukuRaidDiagnostics.h"
#include "KoukuRaidPlaybackSession.h"
#include "../KoukuBossProductParser.h"
#include "GameInstance.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Level_KoukuSaydonArena.h"
#include "Network/PacketWriter.h"
#include "NetworkManager.h"
#include "PlayerCommandSink.h"
#include "Profiler.h"

using namespace Client::KoukuRaidDetail;
using namespace LostArk::Shared;

NS_BEGIN(Client)
// 생성 위치 · CDevTool_Manager::CDevTool_Manager(DevTool_Manager.cpp)에서 이 형식의 소유 객체를 생성한다.
CKoukuRaidPlaybackSession::CKoukuRaidPlaybackSession(
	function<void()> stopLocalPreview, function<void()> applyGateProfile)
	: m_StopLocalPreview(std::move(stopLocalPreview)), m_ApplyGateProfile(std::move(applyGateProfile))
{
}

CKoukuRaidPlaybackSession::~CKoukuRaidPlaybackSession() = default;

// 제품 호스트는 편집 세션을 만들지 않고도 참가자 준비와 서버 시계 연출을 진행한다.
void CKoukuRaidPlaybackSession::Update_Participant(CKoukuSaydonPresentationPlayer* player, string& playbackStatus)
{
	if (auto* arena = Resolve_ConnectedArena(player, playbackStatus))
	{
		Update_ActiveRaid(*arena, player, playbackStatus);
	}
}

// 직접 호출 · CKoukuCompletePlayPanel::Try_StartGate(KoukuCompletePlayPanel.cpp)
// 선택 관문을 시작하기 전에 게시본과 현재 준비 상태를 확인하고 관문 재생을 요청한다.
void CKoukuRaidPlaybackSession::Cancel(
	const string& requestedReason, CKoukuSaydonPresentationPlayer* player, string& playbackStatus)
{
	const string reason = requestedReason;

	if (m_KoukuRaidResourcePreparation)
	{
		m_KoukuRaidResourcePreparation.reset();

		if (auto* level = CLevel_KoukuSaydonArena::Get_Active())
		{
			level->Debug_ResetCompletePlayPreparation();
		}

		playbackStatus = "Complete raid preparation cancelled before Server playback.";
		return;
	}

	auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. 시작을 제출하고 승인을 기다리는 동안은 서버 실행 번호가 없다.
	// 같은 월드의 대기 요청이면 중지를 예약하고, 승인 뒤 정확한 회차에 보낸다.
	if (arena && m_iKoukuRaidPendingRequest &&
		m_iKoukuCompletePlayWorldGeneration == CNetworkManager::Get().Get_WorldInboundGeneration())
	{
		m_bKoukuRaidStopAfterAdmission = true;
		playbackStatus = "Stop is queued until the Server confirms the pending raid request.";
		return;
	}

	if (arena && m_iKoukuCompletePlayWorldGeneration == CNetworkManager::Get().Get_WorldInboundGeneration())
	{
		const auto& state = arena->Get_KoukuRaidState();
		const bool active =
			state.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING || state.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC ||
			state.ePhase == KOUKUSAYDON_RAID_PHASE::COMBAT || state.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE ||
			state.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME || state.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY;

		if (active && state.iOwnerPlayerId == CNetworkManager::Get().Get_LocalPlayerId() && m_iNextKoukuRaidRequest &&
			arena->Get_PlayerCommandSink())
		{
			C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST request;
			request.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
			request.iRequestSequence = m_iNextKoukuRaidRequest++;
			request.eOperation = KOUKUSAYDON_RAID_OPERATION::STOP;
			request.iExpectedRunEpoch = state.iRunEpoch;
			request.ExpectedGameplayRevision = state.PinnedGameplayRevision;
			request.iActionSourceRevision = state.iActionSourceRevision;
			request.iSequenceSourceRevision = state.iSequenceSourceRevision;
			request.strStartGateId = state.strGateId;

			if (arena->Get_PlayerCommandSink()->Request_KoukuRaid(request))
			{
				arena->Expect_KoukuRaidReply(request.iRequestSequence);
				m_KoukuRaidRequest = request;
				m_iKoukuRaidPendingRequest = request.iRequestSequence;
				m_KoukuRaidReplyDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
				m_strKoukuRaidReplyStatus.clear();
				Record_KoukuRaidRequestEvent(
					"kouku.raid.request.sent",
					request,
					m_iKoukuCompletePlayWorldGeneration,
					request.iExpectedRunEpoch,
					{});
				playbackStatus = "Waiting for the Server to stop this raid epoch.";
				return;
			}
		}
		else if (active)
		{
			playbackStatus = "Only the player who started this raid can stop it.";
			return;
		}
	}

	if (player && player->Preview_IsServerClock())
	{
		player->Stop_Preview();
	}

	if (arena)
	{
		arena->Debug_SetSequenceCombatPending(false);
		arena->Debug_ReturnToPlayerCamera();
		string restore;

		if (!arena->End_ServerRaidCinematicPresentation(true, restore))
		{
			playbackStatus = "Previous gate restore failed: " + restore;
			return;
		}
	}

	m_strKoukuRaidPresentationKey.clear();
	m_strKoukuRaidFailedKey.clear();
	m_pKoukuRaidSequenceDocument.reset();
	m_iKoukuRaidDocumentEpoch = 0u;

	if (arena)
	{
		arena->Expect_KoukuRaidReply(0u);
	}

	m_strKoukuCompletePlayFlowGate.clear();
	m_iKoukuRaidPendingRequest = 0u;
	m_bKoukuRaidStopAfterAdmission = false;
	playbackStatus = reason;
	m_KoukuRaidRequest = {};
	m_KoukuRaidReplyDeadline = {};
	m_strKoukuRaidReplyStatus.clear();
}

// 현재 쿠크 레이드 재생이 준비 중이거나 이미 실행 중인지 검사한다.
bool CKoukuRaidPlaybackSession::Has_PendingOrActivePlay() const
{
	return m_KoukuRaidResourcePreparation.has_value() || m_iKoukuRaidPendingRequest || Has_ActiveGate();
}

// 호출 위치 · CKoukuRaidPlaybackSession::Render_PreparationDiagnostics
// phase의 KOUKUSAYDON_RAID_PHASE::INACTIVE 분기는 "INACTIVE"로 대응한다. 별도 분기가 없는 값은 "UNKNOWN"를 반환한다.
const char* CKoukuRaidPlaybackSession::Get_PhaseName(const KOUKUSAYDON_RAID_PHASE phase)
{
	// 판단 1. phase의 각 값에 대응하는 문자열을 여기서 선택한다. KOUKUSAYDON_RAID_PHASE::INACTIVE에는 "INACTIVE"이 대응한다.
	switch (phase)
	{
	case KOUKUSAYDON_RAID_PHASE::INACTIVE:
		return "INACTIVE";
	case KOUKUSAYDON_RAID_PHASE::PREPARING:
		return "PREPARING";
	case KOUKUSAYDON_RAID_PHASE::CINEMATIC:
		return "CINEMATIC / PLAYING SEQUENCE";
	case KOUKUSAYDON_RAID_PHASE::COMBAT:
		return "COMBAT";
	case KOUKUSAYDON_RAID_PHASE::WAIT_GATE:
		return "WAIT_GATE";
	case KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME:
		return "WAIT_MINIGAME";
	case KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY:
		return "WAIT_ENTRY";
	case KOUKUSAYDON_RAID_PHASE::COMPLETE:
		return "COMPLETE";
	case KOUKUSAYDON_RAID_PHASE::ABORTED:
		return "ABORTED";
	default:
		return "UNKNOWN";
	}
}

CLevel_KoukuSaydonArena* CKoukuRaidPlaybackSession::Resolve_ConnectedArena(
	CKoukuSaydonPresentationPlayer* player, string& playbackStatus)
{
	auto* arena = CLevel_KoukuSaydonArena::Get_Active();
	auto& network = CNetworkManager::Get();

	const bool worldChanged = m_iKoukuCompletePlayWorldGeneration != 0u &&
							  m_iKoukuCompletePlayWorldGeneration != network.Get_WorldInboundGeneration();

	// 판단 1. 연결이 끊기거나 월드 세대가 바뀌면 이전 아레나의 완주 요청을 정리한다. 새 방의 보스나 플레이어에 이전
	// 실행의 배치를 적용하지 않는다.
	if (!arena || !network.Is_Connected() || worldChanged)
	{
		if (arena)
		{
			arena->Expect_KoukuRaidReply(0u);
		}

		if (m_iKoukuCompletePlayWorldGeneration || m_iKoukuRaidPendingRequest)
		{
			playbackStatus = "The connected world session changed; the previous raid request is no longer tracked.";
		}

		if (m_iKoukuRaidPendingRequest)
		{
			Record_KoukuRaidRequestEvent(
				"kouku.raid.request.reset",
				m_KoukuRaidRequest,
				m_iKoukuCompletePlayWorldGeneration,
				0u,
				playbackStatus);
		}

		if (arena)
		{
			arena->Debug_ResetCompletePlayPreparation();
		}

		m_KoukuRaidResourcePreparation.reset();
		m_iKoukuRaidResourceEpoch = 0u;
		m_KoukuRaidResourcePatternIds.clear();

		if (player && player->Preview_IsServerClock())
		{
			player->Stop_Preview();
		}

		if (arena)
		{
			string restore;

			if (!arena->End_ServerRaidCinematicPresentation(true, restore))
			{
				playbackStatus += " / Previous gate restore: " + restore;
			}

			arena->Debug_SetSequenceCombatPending(false);
		}

		m_pKoukuRaidSequenceDocument.reset();
		m_iKoukuRaidDocumentEpoch = m_iKoukuRaidAcknowledgedEpoch = 0u;
		m_strKoukuRaidPresentationKey.clear();
		m_strKoukuRaidFailedKey.clear();
		m_strKoukuCompletePlayFlowGate.clear();
		m_iKoukuRaidPendingRequest = 0u;
		m_bKoukuRaidStopAfterAdmission = false;
		m_KoukuRaidRequest = {};
		m_KoukuRaidReplyDeadline = {};
		m_strKoukuRaidReplyStatus.clear();
		m_iKoukuCompletePlayWorldGeneration = 0u;
		m_KoukuRaidPreparationDiagnostics = {};
		return nullptr;
	}

	return arena;
}

void CKoukuRaidPlaybackSession::Update_ActiveRaid(
	CLevel_KoukuSaydonArena& arena, CKoukuSaydonPresentationPlayer* player, string& playbackStatus)
{
	const auto reply = arena.Get_KoukuRaidReply();

	if (m_iKoukuRaidPendingRequest && reply.iRequestSequence == m_iKoukuRaidPendingRequest &&
		(!reply.iRunEpoch || reply.iOwnerPlayerId == CNetworkManager::Get().Get_LocalPlayerId()))
	{
		Record_KoukuRaidRequestEvent(
			"kouku.raid.request.reply",
			m_KoukuRaidRequest,
			m_iKoukuCompletePlayWorldGeneration,
			reply.iRunEpoch,
			reply.strReason);
		arena.Expect_KoukuRaidReply(0u);
		m_iKoukuRaidPendingRequest = 0u;
		m_KoukuRaidReplyDeadline = {};
		m_strKoukuRaidReplyStatus.clear();

		if (!reply.iRunEpoch)
		{
			m_bKoukuRaidStopAfterAdmission = false;
			m_strKoukuRaidReplyStatus = playbackStatus = reply.strReason;
			return;
		}
	}

	if (m_iKoukuRaidPendingRequest && m_KoukuRaidReplyDeadline != std::chrono::steady_clock::time_point{} &&
		std::chrono::steady_clock::now() >= m_KoukuRaidReplyDeadline)
	{
		// 기한 초과는 알림이며 Server의 최종 판정이 아니다. 같은 요청을 보존하고
		// 응답을 받거나 해당 월드 세션이 끝날 때까지 두 번째 START를 허용하지 않는다.
		m_KoukuRaidReplyDeadline = {};
		m_strKoukuRaidReplyStatus = playbackStatus =
			"Server raid reply timed out; still waiting for this request's final Server response.";
		Record_KoukuRaidRequestEvent(
			"kouku.raid.request.timeout",
			m_KoukuRaidRequest,
			m_iKoukuCompletePlayWorldGeneration,
			m_KoukuRaidRequest.iExpectedRunEpoch,
			m_strKoukuRaidReplyStatus);
	}

	const auto& state = arena.Get_KoukuRaidState();

	if (!state.iRunEpoch)
	{
		return;
	}

	const bool active =
		state.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING || state.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC ||
		state.ePhase == KOUKUSAYDON_RAID_PHASE::COMBAT || state.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE ||
		state.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME || state.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY;

	m_iKoukuCompletePlayWorldGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();
	m_strKoukuCompletePlayFlowGate = active ? state.strGateId : string{};

	if (m_bKoukuRaidStopAfterAdmission && !m_iKoukuRaidPendingRequest)
	{
		m_bKoukuRaidStopAfterAdmission = false;

		if (active && state.iRunEpoch == reply.iRunEpoch && state.iOwnerPlayerId == reply.iOwnerPlayerId)
		{
			Cancel("Queued Complete Play stop.", player, playbackStatus);
			return;
		}
	}

	// 판단 1. KOUKUSAYDON_RAID_PHASE::PREPARING 상태에 들어온 경우의 동작은 Update_Readiness 호출로 처리한다.
	if (state.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING)
	{
		Update_Readiness(arena, state, playbackStatus);
		return;
	}

	Update_Presentation(arena, state, active, player, playbackStatus);
}

void CKoukuRaidPlaybackSession::Update_Readiness(
	CLevel_KoukuSaydonArena& arena, const S2C_KOUKUSAYDON_RAID_STATE& state, string& playbackStatus)
{
	auto& diagnostics = m_KoukuRaidPreparationDiagnostics;

	if (diagnostics.epoch != state.iRunEpoch)
	{
		diagnostics = {};
		diagnostics.epoch = state.iRunEpoch;
		diagnostics.observedAt = std::chrono::steady_clock::now();
	}

	size_t readyCount = 0u;

	for (size_t i = 0u; i < state.ParticipantPlayerIds.size(); ++i)
	{
		if (state.iReadyMask & (1u << i))
		{
			++readyCount;
		}
	}

	playbackStatus = "Raid preparation: " + std::to_string(readyCount) + " / " +
					 std::to_string(state.ParticipantPlayerIds.size()) +
					 " participants confirmed by Server. Playback starts automatically when all are ready.";

	const auto localId = CNetworkManager::Get().Get_LocalPlayerId();

	if (std::find(state.ParticipantPlayerIds.begin(), state.ParticipantPlayerIds.end(), localId) ==
		state.ParticipantPlayerIds.end())
	{
		diagnostics.stage = "observer";
		diagnostics.detail = "Joined after START; this Client is not part of the preparation barrier.";
		return;
	}

	if (m_iKoukuRaidAcknowledgedEpoch == state.iRunEpoch)
	{
		return;
	}

	if (!arena.Get_PlayerCommandSink())
	{
		diagnostics.stage = "command.sink";
		diagnostics.detail = "Cannot report readiness: the player command sink is unavailable.";
		return;
	}

	string preparationError;
	CKoukuSaydonCompositionDocument actions;
	CKoukuSaydonCompositionDocument sequences(CKoukuSaydonCompositionDocument::Resolve_SequencePath());
	string& preparationStage = diagnostics.stage;
	preparationStage = "action.reload";
	bool ready = true;

	if (m_iKoukuRaidDocumentEpoch != state.iRunEpoch || !m_pKoukuRaidSequenceDocument)
	{
		// Server가 승인한 Flow Preview에서는 게시 inventory가 패턴 본문 정본이다.
		// 모든 참가자는 동일한 flag와 product/Sequence revision을 확인한 뒤 READY를 보낸다.
		ready = state.bPatternFlowPreview || actions.Reload(preparationError);

		if (ready)
		{
			preparationStage = "sequence.reload";
			ready = sequences.Reload(preparationError);
		}

		if (ready)
		{
			preparationStage = "revision.match";
		}

		if (ready && !state.bPatternFlowPreview && actions.Get_LastGood().iRevision != state.iActionSourceRevision)
		{
			ready = false;
			preparationError =
				RevisionMismatch("Saved Action", state.iActionSourceRevision, actions.Get_LastGood().iRevision);
		}

		if (ready && sequences.Get_LastGood().iRevision != state.iSequenceSourceRevision)
		{
			ready = false;
			preparationError =
				RevisionMismatch("Saved Sequence", state.iSequenceSourceRevision, sequences.Get_LastGood().iRevision);
		}

		if (ready && sequences.Get_LastGood().strCompositionId != state.strSequenceCompositionId)
		{
			ready = false;
			preparationError = "Saved Sequence composition mismatch: expected " + state.strSequenceCompositionId +
							   ", current " + sequences.Get_LastGood().strCompositionId;
		}

		if (ready &&
			CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision != state.PinnedGameplayRevision)
		{
			ready = false;
			preparationError =
				"Gameplay revision mismatch: expected " + Format_GameplayDataRevision(state.PinnedGameplayRevision) +
				", current " +
				Format_GameplayDataRevision(CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision);
		}

		if (ready)
		{
			// 여기서는 불변 문서를 미리 읽고 검증한다. 재생·생성·카메라·순간이동은 시작하지 않는다.
			for (const auto& pattern : sequences.Get_LastGood().Patterns)
			{
				preparationStage = "sequence.expand:" + pattern.strPatternId;
				KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

				if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(
						sequences.Get_LastGood(),
						pattern.strPatternId,
						expanded,
						preparationError))
				{
					ready = false;
					break;
				}
			}
		}

		if (ready)
		{
			m_pKoukuRaidSequenceDocument =
				std::make_unique<KOUKU_SAYDON_COMPOSITION_DOCUMENT>(sequences.Get_LastGood());
			m_iKoukuRaidDocumentEpoch = state.iRunEpoch;
		}
		else if (preparationError.empty())
		{
			preparationError = "Raid document preparation failed";
		}
	}

	if (ready)
	{
		preparationStage = "resources.prepare";
		KOUKU_BOSS_PRODUCT_INDEX published;

		if (m_iKoukuRaidResourceEpoch != state.iRunEpoch)
		{
			if (!CKoukuBossProductParser::Load_ProductIndex(published, preparationError))
			{
				ready = false;
			}
			else if (published.sourceRevision != state.iActionSourceRevision)
			{
				ready = false;
				preparationError =
					RevisionMismatch("Published Action", state.iActionSourceRevision, published.sourceRevision);
			}
			else
			{
				m_KoukuRaidResourcePatternIds = published.playOrder;
				m_iKoukuRaidResourceEpoch = state.iRunEpoch;
			}
		}

		bool resourcesReady = false;

		if (ready && !arena.Debug_PrepareCompletePlayResources(
						 m_KoukuRaidResourcePatternIds,
						 {},
						 state.iActionSourceRevision,
						 resourcesReady,
						 preparationError,
						 true))
		{
			ready = false;
		}

		if (ready && !resourcesReady)
		{
			diagnostics.detail = preparationError;
			diagnostics.submission = "READY has not been sent; local resources are still preparing.";
			return; // PREPARING에는 재생 시계가 없으므로 큐 등록만 끝난 작업을 준비 완료로 회신하지 않는다.
		}

		if (ready)
		{
			preparationStage = "resources.final_revision";
			ready = (state.bPatternFlowPreview || actions.Reload(preparationError)) &&
					sequences.Reload(preparationError) &&
					CKoukuBossProductParser::Load_ProductIndex(published, preparationError);

			if (ready && !state.bPatternFlowPreview && actions.Get_LastGood().iRevision != state.iActionSourceRevision)
			{
				ready = false;
				preparationError =
					RevisionMismatch("Saved Action", state.iActionSourceRevision, actions.Get_LastGood().iRevision);
			}

			if (ready && sequences.Get_LastGood().iRevision != state.iSequenceSourceRevision)
			{
				ready = false;
				preparationError = RevisionMismatch(
					"Saved Sequence",
					state.iSequenceSourceRevision,
					sequences.Get_LastGood().iRevision);
			}

			if (ready && published.sourceRevision != state.iActionSourceRevision)
			{
				ready = false;
				preparationError =
					RevisionMismatch("Published Action", state.iActionSourceRevision, published.sourceRevision);
			}

			if (ready)
			{
				preparationError.clear();
			}
			else if (preparationError.empty())
			{
				preparationError = "Saved or published data changed during resource preparation";
			}
		}
	}

	if (ready)
	{
		preparationStage = "gate.prepare";
		ready = arena.Prepare_ServerRaidGatePresentation(state.strGateId, preparationError);
	}

	diagnostics.failed = !ready;
	diagnostics.detail = ready ? "Local documents, resources and gate presentation are prepared." : preparationError;

	// 전송 사유가 길이 제한으로 축약되기 전에 로컬 사전 검증 결과 원문을 보관한다.
	try
	{
		CNetworkManager::Get().Record_SessionEvent(
			"kouku.raid.prepare",
			"runEpoch=" + std::to_string(state.iRunEpoch) + "; ready=" + (ready ? "true" : "false") +
				"; stage=" + preparationStage + "; actionLocal=" +
				(state.bPatternFlowPreview ? string("published-preview")
										   : std::to_string(actions.Get_LastGood().iRevision)) +
				"; actionPinned=" + std::to_string(state.iActionSourceRevision) +
				"; sequenceLocal=" + std::to_string(sequences.Get_LastGood().iRevision) +
				"; sequencePinned=" + std::to_string(state.iSequenceSourceRevision) +
				"; compositionLocal=" + sequences.Get_LastGood().strCompositionId +
				"; compositionPinned=" + state.strSequenceCompositionId + "; gameplayLocal=" +
				Format_GameplayDataRevision(CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision) +
				"; gameplayPinned=" + Format_GameplayDataRevision(state.PinnedGameplayRevision) +
				"; reason=" + preparationError);
	}
	catch (...)
	{
	} // 진단 기록은 준비 상태를 판정하거나 확인 응답을 변경하지 않는다.
	if (preparationError.size() > MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES)
	{
		auto cut = MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES;

		while (cut && (static_cast<unsigned char>(preparationError[cut]) & 0xc0u) == 0x80u)
		{
			--cut;
		}

		preparationError.resize(cut);
	}

	if (!m_iNextKoukuRaidRequest || state.iRequestSequence == UINT32_MAX)
	{
		diagnostics.submission = playbackStatus = "Raid request sequence is exhausted; readiness cannot be submitted.";
		return;
	}

	m_iNextKoukuRaidRequest = (std::max)(m_iNextKoukuRaidRequest, state.iRequestSequence + 1u);
	C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST acknowledgement;
	acknowledgement.iRequestSequence = m_iNextKoukuRaidRequest++;
	acknowledgement.eWorldId = state.eWorldId;
	acknowledgement.eOperation = ready ? KOUKUSAYDON_RAID_OPERATION::READY : KOUKUSAYDON_RAID_OPERATION::FAILED;
	// 판단 1. 준비 결과에는 실행 번호와 준비에 사용한 게임플레이·액션·시퀀스 리비전을 함께 보낸다.
	// 이전 관문의 늦은 응답이 새 회차의 준비 완료로 집계되는 일을 막는다.
	acknowledgement.iExpectedRunEpoch = state.iRunEpoch;
	acknowledgement.ExpectedGameplayRevision = state.PinnedGameplayRevision;
	acknowledgement.iActionSourceRevision = state.iActionSourceRevision;
	acknowledgement.iSequenceSourceRevision = state.iSequenceSourceRevision;
	acknowledgement.strStartGateId = state.strGateId;

	if (!ready)
	{
		acknowledgement.strReason = preparationError;
	}

	const bool submitted = arena.Get_PlayerCommandSink()->Request_KoukuRaid(acknowledgement);
	const string submission = submitted ? (ready ? "READY submitted; waiting for Server confirmation."
												 : "FAILED submitted; waiting for Server abort.")
										: "Readiness submission failed; the Server has not confirmed this Client.";

	if (submitted || diagnostics.submission != submission)
	{
		Record_KoukuRaidRequestEvent(
			submitted ? "kouku.raid.prepare.submitted" : "kouku.raid.prepare.submit_failed",
			acknowledgement,
			m_iKoukuCompletePlayWorldGeneration,
			state.iRunEpoch,
			diagnostics.detail);
	}

	diagnostics.submission = submission;

	if (submitted)
	{
		m_iKoukuRaidAcknowledgedEpoch = state.iRunEpoch;
	}

	if (!ready)
	{
		playbackStatus = preparationStage + ": " + diagnostics.detail;
	}

	return;
}

// 호출 위치 · CKoukuRaidPlaybackSession::Update
void CKoukuRaidPlaybackSession::Update_Presentation(
	CLevel_KoukuSaydonArena& arena,
	const S2C_KOUKUSAYDON_RAID_STATE& state,
	const bool active,
	CKoukuSaydonPresentationPlayer* player,
	string& playbackStatus)
{
	const bool cinematic = active && state.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC;

	if (cinematic)
	{
		arena.Debug_SetSequenceCombatPending(true);
	}

	if (!cinematic)
	{
		if (player && player->Preview_IsServerClock())
		{
			// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Kouku.Cinematic.StopPreview");
			player->Stop_Preview();
			// 시네마틱이 자연 종료되면 저작된 복귀 블렌드를 유지한다.
			// 명시적인 Stop/중단은 아래 Debug_ReturnToPlayerCamera 경로를 사용한다.
			arena.Stop_CompositionCamera(!active);
		}

		// 시네마틱 사용권을 반환하기 전에 준비된 전투 소유자를 먼저 확정한다.
		// 이전 book을 먼저 복원하면 다시 교체할 재생본에 Play/Seek를 수행하게 된다.
		string restorationStatus;

		if (active)
		{
			string gateStatus;

			if (!arena.Apply_ServerRaidGatePresentation(state.strGateId, state.iRunEpoch, gateStatus))
			{
				(void)arena.End_ServerRaidCinematicPresentation(true, restorationStatus);
				playbackStatus = "Server gate presentation failed: " + gateStatus;

				if (!restorationStatus.empty())
				{
					playbackStatus += " / " + restorationStatus;
				}

				return;
			}

			// Stop_Preview가 진입 때의 프로필을 복원하므로 이 관문의 환경을 여기서 확정해
			// 복귀 카메라와 처음 다시 보이는 HUD 프레임이 같은 장면을 사용하게 한다.
			m_ApplyGateProfile();
		}

		if (!arena.End_ServerRaidCinematicPresentation(!active, restorationStatus))
		{
			playbackStatus = "Previous gate restore failed: " + restorationStatus;
			return;
		}

		// 준비된 장면 인계가 성공한 뒤 입력과 HUD의 잠금을 함께 해제한다.
		arena.Debug_SetSequenceCombatPending(false);
		m_strKoukuRaidPresentationKey.clear();
		m_strKoukuRaidFailedKey.clear();
		playbackStatus =
			state.strReason.empty()
				? "Server " + state.strGateId + " | " +
					  (state.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY ? "waiting for Gate 3 entry approval"
					   : state.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE
						   ? "boss defeated: waiting for the gate entry vote"
					   : state.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME
						   ? "waiting for every maze hunter to return"
					   : state.ePhase == KOUKUSAYDON_RAID_PHASE::COMPLETE ? "raid completed"
																		  : "saved flow " + state.strFlowEntryId)
				: state.strReason;

		if (!active)
		{
			m_pKoukuRaidSequenceDocument.reset();
			m_iKoukuRaidDocumentEpoch = 0u;
		}

		return;
	}

	const string key = std::to_string(state.iRunEpoch) + ":" + state.strSequenceCompositionId + ":" +
					   state.strSequencePatternId + ":" + std::to_string(state.iStartTick);

	if (key == m_strKoukuRaidFailedKey)
	{
		arena.Debug_SetSequenceCombatPending(false);
		string restore;

		if (!arena.End_ServerRaidCinematicPresentation(true, restore))
		{
			playbackStatus = "Previous gate restore failed: " + restore;
		}

		return;
	}

	// 판단 1. player의 멤버 Preview_IsServerClock에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!player)
	{
		return;
	}

	string status;
	const auto fail = [&](const string& reason)
	{
		m_strKoukuRaidFailedKey = key;

		if (player->Preview_IsServerClock())
		{
			player->Stop_Preview();
		}

		arena.Debug_SetSequenceCombatPending(false);
		arena.Debug_ReturnToPlayerCamera();
		CNetworkManager::Get().Record_SessionEvent("kouku.cinematic.failed", key + " / " + reason);
		string restore;
		playbackStatus = "Server cinematic presentation failed: " + reason;

		if (!arena.End_ServerRaidCinematicPresentation(true, restore))
		{
			playbackStatus += " / " + restore;
		}
	};

	if (m_iKoukuRaidDocumentEpoch != state.iRunEpoch || !m_pKoukuRaidSequenceDocument)
	{
		CKoukuSaydonCompositionDocument source(CKoukuSaydonCompositionDocument::Resolve_SequencePath());

		if (!source.Reload(status))
		{
			fail(status);
			return;
		}

		if (source.Get_LastGood().iRevision != state.iSequenceSourceRevision ||
			source.Get_LastGood().strCompositionId != state.strSequenceCompositionId)
		{
			fail(
				"Saved Sequence identity/revision differs from the Server pin. Reload the published source before restarting.");
			return;
		}

		m_pKoukuRaidSequenceDocument = std::make_unique<KOUKU_SAYDON_COMPOSITION_DOCUMENT>(source.Get_LastGood());
		m_iKoukuRaidDocumentEpoch = state.iRunEpoch;
	}

	const auto snapshotTick = arena.Get_PresentationServerTick();
	const auto serverTick =
		static_cast<int32_t>(snapshotTick - state.iServerTick) >= 0 ? snapshotTick : state.iServerTick;
	const auto elapsedTicks = static_cast<int32_t>(serverTick - state.iStartTick);
	const uint32_t clockMs =
		elapsedTicks <= 0 ? 0u
						  : static_cast<uint32_t>((std::min)(uint64_t(elapsedTicks) * 1000u / 30u, uint64_t(600000u)));

	if (m_strKoukuRaidPresentationKey != key)
	{
		KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

		if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(
				*m_pKoukuRaidSequenceDocument,
				state.strSequencePatternId,
				expanded,
				status))
		{
			fail(status);
			return;
		}

		const auto pattern = std::find_if(
			expanded.Patterns.begin(),
			expanded.Patterns.end(),
			[&](const auto& item)
			{
				return item.strPatternId == state.strSequencePatternId;
			});

		// 판단 2. expanded.Patterns의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 fail을 호출한다.
		if (pattern == expanded.Patterns.end())
		{
			fail("Pinned Sequence pattern is absent.");
			return;
		}

		KOUKU_SAYDON_COMPOSITION_BUNDLE wrapper;
		wrapper.strBundleId = "raid.sequence." + std::to_string(state.iRunEpoch);
		wrapper.strGateId = pattern->strGateId;
		wrapper.Members.push_back({wrapper.strBundleId + ".member", state.strSequencePatternId, 0u});

		const auto bundleId = wrapper.strBundleId;
		expanded.Bundles.push_back(std::move(wrapper));
		m_StopLocalPreview();

		// 후속 관문이나 늦게 합류한 관찰자는 최초 PREPARING 단계를 거치지 않을 수 있다.
		if (!arena.Prepare_ServerRaidGatePresentation(state.strGateId, status))
		{
			fail(status);
			return;
		}

		if (!arena.Begin_ServerRaidCinematicPresentation(status))
		{
			fail(status);
			return;
		}

		// Sequence의 장면 복귀 대상을 준비된 전투 프로필로 바로 설정한다.
		m_ApplyGateProfile();

		if (!player->Begin_BundlePreview(
				expanded,
				bundleId,
				clockMs,
				false,
				status,
				&arena.Get_WorldSequenceDocument(),
				true,
				false))
		{
			fail(status);
			return;
		}

		m_strKoukuRaidPresentationKey = key;
	}

	player->Sample_ServerSequence(clockMs);

	if (!player->Preview_Playing())
	{
		fail(player->Status());
		return;
	}

	playbackStatus =
		"Server " + state.strGateId + " | " + state.strSequencePatternId + " | " + std::to_string(clockMs) + " ms";
}

NS_END

// Complete Play가 어느 준비 단계에 있는지와 실패 사유를 패널에 표시한다.
