#include "SequencePlaybackSession.h"
#include "KoukuSaydonCompositionDocument.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "NetworkManager.h"
#include "PlayerCommandSink.h"
#include "PlayerController.h"

NS_BEGIN(Client)

NS_BEGIN(SequencePlaybackSessionPrivate)
using PlaybackOp = LostArk::Shared::DEBUG_WORLD_PLAYBACK_OPERATION;
using PlaybackResult = LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT;

// Server가 보낸 typed 실행 결과를 사용자 문구에 대응시킨다. 알 수 없는 결과는 성공으로 표시하지 않는다.
// 대표 호출 위치 · CSequencePlaybackSession::Poll_Results (result에 result.eResult 전달)
const char* ResultText(const PlaybackResult result)
{
	// 판단 1. result의 각 값에 대응하는 문자열을 여기서 선택한다. PlaybackResult::ACCEPTED에는 "서버가 실행을 승인했습니다. 같은 아레나 참가자에게
	// 전달됩니다."이 대응한다.
	switch (result)
	{
	case PlaybackResult::ACCEPTED:
		return "서버가 실행을 승인했습니다. 같은 아레나 참가자에게 전달됩니다.";
	case PlaybackResult::DISABLED:
		return "서버의 Debug 기능이 비활성화되어 있습니다.";
	case PlaybackResult::WRONG_WORLD:
		return "선택한 보스의 아레나에 입장해야 합니다.";
	case PlaybackResult::INVALID_TARGET:
		return "서버 배포 데이터에 없거나 비활성화된 항목입니다. Publish 후 서버를 재시작해 주세요.";
	case PlaybackResult::INVALID_PLAYER:
		return "플레이어가 없거나 사망/강제 이동 중입니다.";
	case PlaybackResult::ALREADY_USED:
		return "한 번 실행된 트리거입니다. Replay로 다시 요청할 수 있습니다.";
	case PlaybackResult::ACTION_REJECTED:
		return "동작 실행이 거절됐습니다. 위치·대상·이미 활성화된 소환 상태를 확인해 주세요.";
	case PlaybackResult::STALE_REQUEST:
		return "중복되거나 오래된 요청입니다.";
	default:
		return "알 수 없는 실행 결과입니다.";
	}
}

NS_END

using namespace SequencePlaybackSessionPrivate;

// 저작 preview 시작이 ROOM_PLAYER_ARRIVAL 박스의 slot 중복·목적지를 검사해 시각순 cue를 만든다.
// 이전 cue는 시작 시 먼저 비우며 실패하면 그 상태를 복원하지 않는다. 검증 성공 후에만 새 실행 epoch와 월드 세대를 고정한다.
// 직접 호출 · CDevTool_Manager::Update_PatternPreviewRequest(SequencerPreviewRequests.cpp)
bool CSequencePlaybackSession::Begin_Arrivals(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const uint32_t startClockMs,
	string& status)
{
	Clear_Arrivals();
	vector<KOUKU_SEQUENCE_ARRIVAL_CUE> cues;
	array<bool, 4> usedSlots{};

	// 판단 1. cues에 넣을 값은 pattern.LogicOccurrences의 각 항목에서 가져온다.
	for (const auto& box : pattern.LogicOccurrences)
	{
		if (!box.bEnabled)
		{
			continue;
		}

		const auto definition =
			std::ranges::find(document.Logics, box.strLogicId, &KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		// 판단 1-1. document.Logics의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (definition == document.Logics.end() || definition->strLogicType != "TRIGGER" ||
			definition->strTriggerKind != "ROOM_PLAYER_ARRIVAL")
		{
			continue;
		}

		// 판단 1-2. box.RoomPlayerArrival->iPlayerSlot를 usedSlots의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음
		// 위치다.
		if (!box.RoomPlayerArrival || box.RoomPlayerArrival->iPlayerSlot >= usedSlots.size() ||
			usedSlots[box.RoomPlayerArrival->iPlayerSlot])
		{
			status = "Sequence player arrival requires distinct slots 1..4 and a destination per box.";
			return false;
		}

		const auto& arrival = *box.RoomPlayerArrival;
		usedSlots[arrival.iPlayerSlot] = true;
		KOUKU_SEQUENCE_ARRIVAL_CUE cue;
		cue.occurrenceId = box.strOccurrenceId;
		cue.startMs = box.iStartMs;
		cue.playerSlot = arrival.iPlayerSlot;
		cue.position = {float(arrival.Position[0]), float(arrival.Position[1]), float(arrival.Position[2])};
		// 저작 preview를 중간 시각에서 시작하면 앞선 gameplay 이동을 다시 실행하지 않는다.
		cue.submitted = cue.completed = cue.startMs < startClockMs;
		cues.push_back(std::move(cue));
	}

	if (cues.empty())
	{
		return true;
	}

	if (!CLevel_KoukuSaydonArena::Get_Active() || m_iKoukuSequenceArrivalRunEpoch == UINT32_MAX)
	{
		status = "Sequence player arrival requires the Kouku arena and an available run epoch.";
		return false;
	}

	// 같은 저작 시각은 player slot 순으로 고정해 한 preview 실행의 제출 순서를 일정하게 유지한다.
	std::stable_sort(cues.begin(), cues.end(), Is_EarlierArrival);
	++m_iKoukuSequenceArrivalRunEpoch;
	m_KoukuSequenceArrivalCues = std::move(cues);
	m_strKoukuSequenceArrivalPatternId = pattern.strPatternId;
	m_iKoukuSequenceArrivalWorldGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();

	return true;
}

// preview 시계(ms)가 도달한 cue를 Server 플레이어 이동 명령으로 한 번 제출한다.
// advance가 false여도 응답 timeout은 확인한다. 실패는 상태에 고정하며 Client Transform을 직접 이동하지 않는다.
// 직접 호출 · CDevTool_Manager::Sample_SequencerPreview(SequencerPreviewSampling.cpp)
bool CSequencePlaybackSession::Sample_Arrivals(const uint32_t clockMs, const bool advance, string& status)
{
	// 판단 1. m_KoukuSequenceArrivalCues에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_KoukuSequenceArrivalCues.empty())
	{
		return true;
	}

	if (!m_strKoukuSequenceArrivalFailure.empty())
	{
		status = m_strKoukuSequenceArrivalFailure;
		return false;
	}

	auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	if (!arena || m_iKoukuSequenceArrivalWorldGeneration != CNetworkManager::Get().Get_WorldInboundGeneration())
	{
		return Fail_Arrival(status, "Sequence player arrival cancelled because the Server room changed.");
	}

	const auto now = std::chrono::steady_clock::now();

	for (auto& cue : m_KoukuSequenceArrivalCues)
	{
		if (cue.submitted && !cue.completed && now >= cue.deadline)
		{
			return Fail_Arrival(status, "Server player arrival timed out: " + cue.occurrenceId);
		}

		if (!advance || cue.submitted || clockMs < cue.startMs)
		{
			continue;
		}

		if (m_iSequenceViewerRequest == UINT32_MAX)
		{
			return Fail_Arrival(status, "Sequence request IDs are exhausted; restart the Client.");
		}

		cue.requestSequence = ++m_iSequenceViewerRequest;

		if (!arena->Get_DebugPlayerController().Request_KoukuRoomPlayerArrival(
				cue.requestSequence,
				m_iKoukuSequenceArrivalRunEpoch,
				m_strKoukuSequenceArrivalPatternId,
				cue.occurrenceId,
				static_cast<uint8_t>(cue.playerSlot),
				cue.position.x,
				cue.position.y,
				cue.position.z,
				status))
		{
			return Fail_Arrival(
				status,
				"Sequence player arrival could not be submitted: " + cue.occurrenceId + ": " + status);
		}

		cue.submitted = true;
		cue.deadline = now + std::chrono::seconds(5);
	}

	return true;
}

// 미리보기 종료·새 시작이 cue·패턴·실패·월드 세대를 비운다. 재사용 방지를 위한 실행 epoch는 여기서 초기화하지 않는다.
void CSequencePlaybackSession::Clear_Arrivals()
{
	m_KoukuSequenceArrivalCues.clear();
	m_strKoukuSequenceArrivalPatternId.clear();
	m_strKoukuSequenceArrivalFailure.clear();
	m_strKoukuSequenceArrivalCompletedPreview.clear();
	m_iKoukuSequenceArrivalWorldGeneration = 0u;
}

// 쿠크 도착 큐 가운데 moved 표시가 있는 항목이 하나라도 있는지 확인해 플레이어를 이미 옮긴 시퀀스를 식별한다.
bool CSequencePlaybackSession::Has_MovedPlayer() const
{
	return std::ranges::find(m_KoukuSequenceArrivalCues, true, &KOUKU_SEQUENCE_ARRIVAL_CUE::moved) !=
		   m_KoukuSequenceArrivalCues.end();
}

void CSequencePlaybackSession::Update_PreviewCompletion(string& completedPreviewId, string& status)
{
	// 판단 1. 재생이 끝나도 제출한 도착 cue가 대기 중이면 완료 패턴을 보관한다. 최종 응답이 온 프레임에 한 번 꺼낸다.
	if (!completedPreviewId.empty())
	{
		m_strKoukuSequenceArrivalCompletedPreview = completedPreviewId;
	}

	if (!m_strKoukuSequenceArrivalCompletedPreview.empty())
	{
		if (Has_PendingArrivals())
		{
			completedPreviewId.clear();
			status = "Sequence finished; waiting for Server player arrival approval.";
		}
		else
		{
			completedPreviewId = std::exchange(m_strKoukuSequenceArrivalCompletedPreview, {});
		}
	}
}

void CSequencePlaybackSession::Poll_Results(string& viewerStatus)
{
	for (const auto& sink :
		 {CLevel_KoukuSaydonArena::Get_Active() ? CLevel_KoukuSaydonArena::Get_Active()->Get_PlayerCommandSink()
												: nullptr,
		  CLevel_ValtanArena::Get_Active() ? CLevel_ValtanArena::Get_Active()->Get_PlayerCommandSink() : nullptr})
	{
		LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT result{};

		while (sink && sink->Consume_DebugWorldPlaybackResult(result))
		{
			if (Consume_ArrivalResult(result))
			{
				continue;
			}

			// 판단 1. result.iRequestSequence와 m_iSequenceViewerAwaitingRequest가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서
			// 건너뛴다.
			if (result.iRequestSequence != m_iSequenceViewerAwaitingRequest)
			{
				continue;
			}

			m_iSequenceViewerAwaitingRequest = 0u;
			viewerStatus = string(ResultText(result.eResult)) + "\n" + result.strTargetId;
		}
	}

	if (m_iSequenceViewerAwaitingRequest && std::chrono::steady_clock::now() > m_SequenceViewerReplyDeadline)
	{
		m_iSequenceViewerAwaitingRequest = 0u;
		viewerStatus = "서버 응답이 5초 안에 도착하지 않았습니다. 실행 여부는 미확인이며 자동 재시도하지 않습니다.";
	}
}

// 이미 제출했지만 Server 결과가 없는 cue가 있는지 조회한다. 아직 시작 시각 전인 cue는 대기로 세지 않는다.
bool CSequencePlaybackSession::Has_PendingArrivals() const
{
	return std::ranges::any_of(m_KoukuSequenceArrivalCues, &KOUKU_SEQUENCE_ARRIVAL_CUE::Is_Pending);
}

// 입력 request를 sink.Request_DebugWorldPlayback에 전달한다. sink가 해당 처리를 맡는다.
void CSequencePlaybackSession::Submit_ViewerRequest(
	IPlayerCommandSink& sink,
	LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request,
	const string& displayTarget,
	string& status)
{
	request.iRequestSequence = ++m_iSequenceViewerRequest;

	const bool sent = sink.Request_DebugWorldPlayback(request);

	m_iSequenceViewerAwaitingRequest = sent ? request.iRequestSequence : 0u;
	m_SequenceViewerReplyDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	status = sent ? "서버 응답 대기 중: " + displayTarget : "요청 전송 실패: 서버 접속과 아레나 상태를 확인해 주세요.";
}

// 월드 playback 응답 중 PLACE_ROOM_PLAYER를 분리해 처리한다.
// 대응 요청의 world·pattern·연결 세대를 확인한 뒤 완료를 기록하며 거절은 다음 sample이 읽을 실패로 남긴다.
bool CSequencePlaybackSession::Consume_ArrivalResult(const LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT& result)
{
	if (result.eOperation != PlaybackOp::PLACE_ROOM_PLAYER)
	{
		return false;
	}

	auto found = m_KoukuSequenceArrivalCues.begin();

	while (found != m_KoukuSequenceArrivalCues.end() &&
		   (!found->Is_Pending() || found->requestSequence != result.iRequestSequence))
	{
		++found;
	}

	// 판단 1. m_KoukuSequenceArrivalCues의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 true를 반환한다.
	if (found == m_KoukuSequenceArrivalCues.end())
	{
		return true;
	}

	if (result.eWorldId != LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA ||
		result.strTargetId != m_strKoukuSequenceArrivalPatternId ||
		m_iKoukuSequenceArrivalWorldGeneration != CNetworkManager::Get().Get_WorldInboundGeneration())
	{
		m_strKoukuSequenceArrivalFailure = "Player arrival reply belongs to another Sequence or room.";
		return true;
	}

	found->completed = true;
	found->moved = result.eResult == PlaybackResult::ACCEPTED;

	if (result.eResult != PlaybackResult::ACCEPTED && result.eResult != PlaybackResult::SKIPPED_PLAYER)
	{
		m_strKoukuSequenceArrivalFailure =
			"Server rejected player arrival " + found->occurrenceId + ": " + ResultText(result.eResult);
	}

	return true;
}

bool CSequencePlaybackSession::Is_EarlierArrival(
	const KOUKU_SEQUENCE_ARRIVAL_CUE& left, const KOUKU_SEQUENCE_ARRIVAL_CUE& right)
{
	return left.startMs != right.startMs ? left.startMs < right.startMs : left.playerSlot < right.playerSlot;
}

bool CSequencePlaybackSession::Fail_Arrival(string& status, string reason)
{
	m_strKoukuSequenceArrivalFailure = std::move(reason);
	status = m_strKoukuSequenceArrivalFailure;

	return false;
}

NS_END
