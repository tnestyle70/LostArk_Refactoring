#pragma once

#include "Shared_Macros.h"
#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(LostArk::Shared)
struct C2S_DEBUG_WORLD_PLAYBACK;
struct S2C_DEBUG_WORLD_PLAYBACK_RESULT;
NS_END

NS_BEGIN(Client)

class IPlayerCommandSink;
struct KOUKU_SAYDON_COMPOSITION_DOCUMENT;
struct KOUKU_SAYDON_COMPOSITION_PATTERN;

// 한 앱의 Viewer와 쿠크 미리보기가 공유하는 재생 요청 세션이다. 창을 닫아도 제출된 요청 결과는 계속 처리한다.
class CSequencePlaybackSession final
{
public:
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PatternPreviewRequest
	bool Begin_Arrivals(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		uint32_t startClockMs,
		string& status);
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview (clockMs에 finalPreview.iClockMs 전달)
	bool Sample_Arrivals(uint32_t clockMs, bool advance, string& status);
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Stop
	void Clear_Arrivals();
	bool Has_MovedPlayer() const;
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview (status에 finalPreview.strStatus 전달)
	void Update_PreviewCompletion(string& completedPreviewId, string& status);

	// 기존 두 Arena sink의 결과를 한 번씩 비운다. 도착 cue 응답을 먼저 분배하고 Viewer에 필요한 상태만 넘긴다.
	// 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Update
	void Poll_Results(string& viewerStatus);
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	bool Has_PendingArrivals() const;

	// 대표 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Render_Tools
	// m_iSequenceViewerAwaitingRequest 값이 0u와 다른지 확인한다.
	bool Is_WaitingForViewerReply() const
	{
		return m_iSequenceViewerAwaitingRequest != 0u;
	}

	// 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Execute (displayTarget에 row.id 전달)
	void Submit_ViewerRequest(
		IPlayerCommandSink& sink,
		LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request,
		const string& displayTarget,
		string& status);

private:
	// 호출 위치 · SequencePlaybackSession.cpp의 CSequencePlaybackSession::Poll_Results
	bool Consume_ArrivalResult(const LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT& result);

	// 저작 ROOM_PLAYER_ARRIVAL의 시각(ms)과 player slot, Server 요청 순번·응답 deadline을 함께 보관한다.
	// SequencePlaybackSession.cpp의 CSequencePlaybackSession::Begin_Arrivals에서 completed·occurrenceId 필드에 값을 기록한다.
	// SequencePlaybackSession.cpp의 CSequencePlaybackSession::Begin_Arrivals에서 startMs 값을 읽는다.
	struct KOUKU_SEQUENCE_ARRIVAL_CUE final
	{
		bool Is_Pending() const
		{
			return submitted && !completed;
		}
		string occurrenceId;
		uint32_t startMs = 0u, playerSlot = 0u, requestSequence = 0u;
		float3_t position{};
		bool submitted = false, completed = false, moved = false;
		std::chrono::steady_clock::time_point deadline{};
	};

	// 도착 시각이 같으면 플레이어 슬롯 순서로 서버 요청을 보낸다.
	static bool Is_EarlierArrival(const KOUKU_SEQUENCE_ARRIVAL_CUE& left, const KOUKU_SEQUENCE_ARRIVAL_CUE& right);
	bool Fail_Arrival(string& status, string reason);

	// cue는 이 세션 소유다. 실행 epoch는 요청에 싣고, 응답은 요청 순번·월드·패턴·현재 연결 world generation으로 구분한다.
	vector<KOUKU_SEQUENCE_ARRIVAL_CUE> m_KoukuSequenceArrivalCues;
	string m_strKoukuSequenceArrivalPatternId, m_strKoukuSequenceArrivalFailure;
	string m_strKoukuSequenceArrivalCompletedPreview;
	uint32_t m_iKoukuSequenceArrivalRunEpoch = 0u;
	uint64_t m_iKoukuSequenceArrivalWorldGeneration = 0u;
	uint32_t m_iSequenceViewerRequest = 0;
	uint32_t m_iSequenceViewerAwaitingRequest = 0;
	std::chrono::steady_clock::time_point m_SequenceViewerReplyDeadline{};
};

NS_END
