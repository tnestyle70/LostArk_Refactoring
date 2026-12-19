#pragma once

#include "Client_StdDefines.h"

// 발탄 gameplay 후보 revision의 Server 준비·활성화 요청과 대기 상태를 관리하는 서비스를 선언한다.

#include "GameplayDataRevision.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

enum class VALTAN_TUNING_COMMAND_STATE : uint8_t
{
	IDLE,
	UNCONFIRMED,
	PUBLISHED_APPLY_NEEDED,
	APPLY_PENDING,
	COMMITTED,
	ALREADY_ACTIVE,
	FAILED
};

// ValtanTuningCommandService.h의 CValtanTuningCommandService::Needs_FrameUpdate에서 strCandidateRevision 값을 읽는다.
struct VALTAN_TUNING_COMMAND_SNAPSHOT final
{
	VALTAN_TUNING_COMMAND_STATE eState = VALTAN_TUNING_COMMAND_STATE::IDLE;
	string strCandidateRevision;
	string strApplyClass;
	string strStatus;
	uint32_t iRequestSequence = 0u;
	uint64_t iConnectionGeneration = 0u;
	uint64_t iWorldInboundGeneration = 0u;
	bool bCandidateIsServerActive = false;
};

// 발탄 튜닝 명령 검증에서 기능 활성 여부, 연결·송신 성공 여부와 시각·연결 세대를 정해 입력한다.
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
// 테스트 프레임 하나에서 접속 세대·서버 입력 세대, 진행 중 요청과 현재 시각을 제어한다. 같은 요청이라도 어느 상태에서 승인·거절됐는지 재현할 수 있다.
struct VALTAN_TUNING_COMMAND_HARNESS_INPUT final
{
	bool bActivationEnabled = true;
	bool bConnected = true;
	bool bSendSucceeds = true;
	uint64_t iNowMilliseconds = 100u;
	uint64_t iConnectionGeneration = 1u;
	uint64_t iWorldInboundGeneration = 1u;
	bool bOutstandingPrepareRequest = false;
	bool bStagedPresentationAlias = false;
	bool bRejectedPrepareAwaitingAbort = false;
	bool bHasLatestResult = false;
	uint32_t iLatestTransactionSequence = 0u;
	LostArk::Shared::GameplayDataRevision ServerActiveRevision{};
	LostArk::Shared::GameplayDataRevision LatestCandidateRevision{};
	LostArk::Shared::DATA_REVISION_RESULT eLatestResult = LostArk::Shared::DATA_REVISION_RESULT::ABORTED;
	string strLatestTransactionReason;
	vector<LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST> SentRequests;
};
#endif

/* Main-thread owner for the Valtan Product-candidate 2PC command. Canonical
   authoring save/publish is owned by its typed document service; this service
   accepts only the resulting immutable candidate revision and never invokes a
   second saved-Flow publisher. */
class CValtanTuningCommandService final
{
public:
	static CValtanTuningCommandService& Get();
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::RequestValtanHotReload
	bool ApplyCandidate(string_view strCandidateRevision, string_view strApplyClass, string& strOutStatus);
	/* Records the Product candidate (or the absence of one) produced after an
	   immutable gameplay authoring save.  Complete Play uses this independent
	   gate because restart-class and failed publications never enter the live
	   ApplyCandidate transaction snapshot. */
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
	void Record_GameplaySourceActivationExpectation(
		string_view strCandidateRevision, string_view strApplyClass, string_view strStatus);
	/* A second immutable Save must not replace an unresolved 2PC request, but it
	   also must not strand the newer saved revision forever. Queue exactly that
	   latest HOT_RELOAD candidate and submit it once the prior transaction has an
	   exact terminal observation or its immutable candidate is explicitly the
	   current Server-active revision. Newer Saves replace only this deferred
	   identity; they never mutate the in-flight request. */
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Save_ValtanProduct
	bool Queue_GameplaySourceCandidateAfterPending(
		string_view strCandidateRevision, string_view strApplyClass, string& strOutStatus);
	bool Is_LatestGameplaySourceServerActive(string& strOutStatus) const;
	/* Returns the exact immutable Product revision only when the latest saved
	   gameplay source expectation and the current Server-active revision match.
	   Callers compare this value again after their own presentation admission so
	   a concurrent revision change cannot authorize playback of another Product. */
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Restart_SavedFlow
	bool Try_GetLatestGameplaySourceServerActiveRevision(
		LostArk::Shared::GameplayDataRevision& outRevision, string& strOutStatus) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
	// 현재 m_bGameplaySourceActivationObserved 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Has_GameplaySourceActivationExpectation() const
	{
		return m_bGameplaySourceActivationObserved;
	}
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_RaidRequests
	// 적용 대기·다음 gameplay revision·현재 튜닝 후보 중 하나라도 남아 있는 동안 프레임 갱신을 요청한다.
	bool Needs_FrameUpdate() const
	{
		return m_bApplyPending || !m_strQueuedGameplayCandidateRevision.empty() ||
			   !m_Snapshot.strCandidateRevision.empty();
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Restart_SavedFlow
	void Update();
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Save_ValtanProduct
	bool Has_PendingCommand() const;
	// 소유 객체의 m_Snapshot에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const VALTAN_TUNING_COMMAND_SNAPSHOT& Get_Snapshot() const
	{
		return m_Snapshot;
	}

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	void Harness_Reset();
	// 소유 객체의 m_HarnessInput에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	VALTAN_TUNING_COMMAND_HARNESS_INPUT& Harness_Input()
	{
		return m_HarnessInput;
	}
	// iSequence를 m_iNextRequestSequence에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Harness_SetNextRequestSequence(uint32_t iSequence)
	{
		m_iNextRequestSequence = iSequence;
	}
#endif

private:
	// CValtanTuningCommandService::Submit_Candidate(ValtanTuningCommandService.cpp)가 Observation로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
	struct REVISION_OBSERVATION final
	{
		bool bConnected = false;
		bool bOtherTransactionPending = false;
		bool bOutstandingPrepareRequest = false;
		bool bHasLatestResult = false;
		uint32_t iLatestTransactionSequence = 0u;
		uint64_t iConnectionGeneration = 0u;
		uint64_t iWorldInboundGeneration = 0u;
		LostArk::Shared::GameplayDataRevision ServerActiveRevision{};
		LostArk::Shared::GameplayDataRevision LatestCandidateRevision{};
		LostArk::Shared::DATA_REVISION_RESULT eLatestResult = LostArk::Shared::DATA_REVISION_RESULT::ABORTED;
		string strReason;
	};

	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CValtanTuningCommandService& operator=(const CValtanTuningCommandService&) = delete;
	bool Is_ActivationEnabled() const;
	uint64_t Now_Milliseconds() const;
	REVISION_OBSERVATION Read_RevisionObservation() const;
	bool Submit_Candidate(const REVISION_OBSERVATION& Observation, string& strOutStatus);
	bool Send_PrepareRequest(const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& Request);
	void Refresh_ActiveCandidate(const REVISION_OBSERVATION& Observation);
	void Submit_QueuedGameplayCandidateAfterPending(
		const REVISION_OBSERVATION& Observation, bool bPriorApplyResolvedExactly);

	VALTAN_TUNING_COMMAND_SNAPSHOT m_Snapshot;
	LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST m_ApplyRequest;
	bool m_bApplyPending = false;
	uint64_t m_iApplyStartedAtMilliseconds = 0u;
	uint32_t m_iNextRequestSequence = 1u;
	bool m_bGameplaySourceActivationObserved = false;
	string m_strGameplayCandidateRevision;
	string m_strGameplayCandidateApplyClass;
	string m_strGameplayActivationStatus;
	string m_strQueuedGameplayCandidateRevision;
	string m_strQueuedGameplayCandidateApplyClass;
	bool m_bQueuedGameplayCandidateWaitsForPriorResolution = false;
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	VALTAN_TUNING_COMMAND_HARNESS_INPUT m_HarnessInput;
#endif

private:
	// CValtanTuningCommandService의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CValtanTuningCommandService() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CValtanTuningCommandService(const CValtanTuningCommandService&) = delete;
	// CValtanTuningCommandService의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	~CValtanTuningCommandService() = default;
};

const char* Describe_ValtanTuningCommandState(VALTAN_TUNING_COMMAND_STATE eState);

NS_END
