#pragma once

#include "Client_StdDefines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CActionWorkbenchSessions;
class CKoukuSaydonBossTool;
class CKoukuSaydonPresentationPlayer;
class CLevel_KoukuSaydonArena;
struct KOUKU_SAYDON_COMPOSITION_DOCUMENT;
struct KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW;

// 한 앱의 쿠크 레이드 실행. 창을 닫아도 준비·응답·READY·연출이 월드 프레임에서 계속 진행된다.
class CKoukuRaidPlaybackSession final
{
public:
	// 연출을 실제로 인계하는 시점에만 앱의 기존 preview와 관문 profile 소유자에게 알린다.
	CKoukuRaidPlaybackSession(function<void()> stopLocalPreview, function<void()> applyGateProfile);
	~CKoukuRaidPlaybackSession();

public:
	// 편집기에서 요청하지 않은 레이드에도 참가해야 하므로 제품 호스트가 매 프레임 호출한다.
	void Update_Participant(CKoukuSaydonPresentationPlayer* player, string& status);

	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Try_StartGate
	bool Begin_Gate(string_view gateId, CKoukuSaydonBossTool& bossTool, string& status);
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Try_StartPatternFlow
	bool Begin_FlowPreview(
		const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow,
		uint32_t publishedRevision,
		CKoukuSaydonBossTool& bossTool,
		string& status);
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Update_Gate
	void Update(
		const CActionWorkbenchSessions& workbenches,
		CKoukuSaydonBossTool* bossTool,
		CKoukuSaydonPresentationPlayer* player,
		string& status);
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update
	void Cancel(const string& reason, CKoukuSaydonPresentationPlayer* player, string& status);
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_PublishJobs
	// m_strKoukuCompletePlayFlowGate에 원소가 있으면 true를 반환한다.
	bool Has_ActiveGate() const
	{
		return !m_strKoukuCompletePlayFlowGate.empty();
	}
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Has_PendingOrActivePlay() const;
	// 소유 객체의 m_strKoukuRaidReplyStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuCompletePlayPanel::Render(KoukuCompletePlayPanel.cpp)
	const string& Get_ReplyStatus() const
	{
		return m_strKoukuRaidReplyStatus;
	}
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	void Render_PreparationDiagnostics() const;
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Render_PreparationDiagnostics (phase에 state.ePhase 전달)
	static const char* Get_PhaseName(LostArk::Shared::KOUKUSAYDON_RAID_PHASE phase);

private:
	CLevel_KoukuSaydonArena* Resolve_ConnectedArena(CKoukuSaydonPresentationPlayer* player, string& status);
	void Update_ActiveRaid(CLevel_KoukuSaydonArena& arena, CKoukuSaydonPresentationPlayer* player, string& status);
	// START 전 자원을 검증한다. 이번 프레임에 아직 전송할 수 없으면 기존 Update처럼 후속 처리도 종료한다.
	// 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update
	// reason의 값을 출력 참조 playbackStatus로 옮긴다.
	bool Advance_StartPreparation(
		CLevel_KoukuSaydonArena& arena,
		const CActionWorkbenchSessions& workbenches,
		CKoukuSaydonBossTool* bossTool,
		string& status);
	// 한 run에서 READY/FAILED가 제출된 뒤에는 다시 제출하지 않고 이후 서버 확인 상태만 표시한다.
	// 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update
	void Update_Readiness(
		CLevel_KoukuSaydonArena& arena, const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& state, string& status);
	// 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update
	void Update_Presentation(
		CLevel_KoukuSaydonArena& arena,
		const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& state,
		bool active,
		CKoukuSaydonPresentationPlayer* player,
		string& status);

	// 현재 run epoch의 준비·전송 진단이다. observedAt은 로컬 표시용 시각이다.
	// KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update_Readiness에서 detail·epoch 필드에 값을 기록한다.
	// KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update_Readiness에서 detail·stage 값을 읽는다.
	struct KOUKU_RAID_PREPARATION_DIAGNOSTICS final
	{
		uint32_t epoch = 0u;
		string stage, detail, submission;
		bool failed = false;
		std::chrono::steady_clock::time_point observedAt{};
	};

	// START를 보내기 전의 임시 준비다. 요청의 revision과 대상 패턴을 값으로 고정하고 연결 세대·20분 제한을 Update에서 재검사한다.
	// 실패·취소 시 이 준비를 폐기한다. 서버에 이미 전송한 요청은 pending 순번으로 따로 추적한다.
	// KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Begin_Gate에서 deadline·patternIds 필드에 값을 기록한다.
	// KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Advance_StartPreparation에서 request 값을 읽는다.
	struct KOUKU_RAID_RESOURCE_PREPARATION final
	{
		LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST request;
		vector<string> patternIds;
		uint64_t worldGeneration = 0u;
		std::chrono::steady_clock::time_point deadline;
	};

	function<void()> m_StopLocalPreview;
	function<void()> m_ApplyGateProfile;
	KOUKU_RAID_PREPARATION_DIAGNOSTICS m_KoukuRaidPreparationDiagnostics;
	// Update와 도구 화면이 공유하는 관문 실행 상태다. Sequence 복사본은 document epoch가 바뀌면 다시 읽는다.
	string m_strKoukuCompletePlayFlowGate;
	unique_ptr<KOUKU_SAYDON_COMPOSITION_DOCUMENT> m_pKoukuRaidSequenceDocument;
	// 전송한 START/STOP 원문과 대기 순번을 보존해 정확한 응답에 대응한다. 다음 순번이 0이 되면 새 요청을 거부한다.
	LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST m_KoukuRaidRequest;
	uint32_t m_iNextKoukuRaidRequest = 1u, m_iKoukuRaidPendingRequest = 0u, m_iKoukuRaidDocumentEpoch = 0u;
	// run·문서·패턴·시작 tick의 키로 이미 시작한 연출과 실패한 연출을 구분한다. 같은 실패 키의 재시작을 막는다.
	string m_strKoukuRaidPresentationKey, m_strKoukuRaidFailedKey;
	// START/STOP 전송 후 5초가 지나면 지연 안내만 기록한다. timeout으로 대기 순번을 지우거나 두 번째 START를 허용하지 않는다.
	std::chrono::steady_clock::time_point m_KoukuRaidReplyDeadline{};
	string m_strKoukuRaidReplyStatus; // broadcast 레이드 표시와 별도로 보관하는 최신 미해결·거절 요청 상태다.
	optional<KOUKU_RAID_RESOURCE_PREPARATION> m_KoukuRaidResourcePreparation;
	// Server PREPARING의 run epoch별 게시 패턴 목록이다. 같은 실행의 자원 준비를 이어갈 때 목록을 재사용한다.
	uint32_t m_iKoukuRaidResourceEpoch = 0u;
	vector<string> m_KoukuRaidResourcePatternIds;
	// START/STOP 응답을 기다리는 중 요청된 중지는 응답을 받은 뒤 처리한다. 로컬 preview 중지 예약과 Server 실행 epoch를 구분한다.
	bool m_bKoukuRaidStopAfterAdmission = false;
	uint64_t m_iKoukuCompletePlayWorldGeneration = 0u;
	// 이 Client가 READY 또는 FAILED 제출에 성공한 run epoch다. Server의 READY 확인 여부는 수신한 ready mask로 별도 판정한다.
	uint32_t m_iKoukuRaidAcknowledgedEpoch = 0u;

};
NS_END
