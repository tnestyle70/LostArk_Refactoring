#pragma once

// 쿠크 패턴·묶음·흐름의 서버 재생 요청과 승인·진행·종료 상태를 관측하는 자료형과 서비스 계약을 선언한다.

#include "Client_Defines.h"
#include "GameplayDataRevision.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)
enum class KOUKU_SAYDON_PATTERN_TEST_STATE : uint8_t
{
	IDLE,
	REQUEST_PENDING,
	QUEUED,
	ACTIVE,
	COMPLETED,
	REJECTED,
	ABORTED,
	END
};

// KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render에서 지역 선언에 쓰고, CKoukuSaydonBossTool::Render_Play에서 매개변수로 받는다.
struct KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT final
{
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	// 현재 쿠크 test이 진행 중인 단계인지 스냅샷 상태로 판정한다.
	bool Is_InFlight() const noexcept
	{
		return KOUKU_SAYDON_PATTERN_TEST_STATE::REQUEST_PENDING == eState ||
			   KOUKU_SAYDON_PATTERN_TEST_STATE::QUEUED == eState || KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE == eState;
	}

	// Natural completion retains room-owned projectiles. Their admitted epoch
	// remains stoppable until explicitly stopped or replaced by another run.
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	// 중지 명령 자체는 다시 중지하지 않는다. 진행 중이거나 서버 실행 epoch가 남은 완료 상태에서만 중지를 허용한다.
	bool Can_Stop() const noexcept
	{
		return eOperation != LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::STOP &&
			   (Is_InFlight() || (iRoomTestEpoch != 0u && KOUKU_SAYDON_PATTERN_TEST_STATE::COMPLETED == eState));
	}

	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_Play (patternId에 test.strLivePatternId 전달)
	// 쿠크 test 스냅샷이 활성 실행을 가리키는지 확인한다.
	bool Is_Live(string_view patternId, uint32_t localSourceRevision) const noexcept
	{
		return KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE == eState && !patternId.empty() &&
			   strLivePatternId == patternId && 0u != localSourceRevision &&
			   localSourceRevision == iExpectedSourceRevision && iExpectedSourceRevision == iPinnedSourceRevision;
	}
	KOUKU_SAYDON_PATTERN_TEST_STATE eState = KOUKU_SAYDON_PATTERN_TEST_STATE::IDLE;
	LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION eOperation =
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
	uint32_t iRequestSequence = 0u;
	uint64_t iWorldInboundGeneration = 0u;
	uint32_t iRoomTestEpoch = 0u;
	LostArk::Shared::NET_ENTITY_ID iBossNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	uint32_t iPatternSequence = 0u;
	uint32_t iStageIndex = 0u;
	LostArk::Shared::GameplayDataRevision ExpectedGameplayRevision{};
	LostArk::Shared::GameplayDataRevision PinnedGameplayRevision{};
	uint32_t iExpectedSourceRevision = 0u;
	LostArk::Shared::GameplayDataRevision DraftRowsRevision{};
	uint32_t iPinnedSourceRevision = 0u;
	string strBundleId;
	string strGateId;
	uint32_t iCommonStartTick = 0;
	uint32_t iExpectedRunEpoch = 0;
	// 서버가 한 묶음에 대해 보낸 여러 멤버의 진행 상태를 스냅샷과 함께 보관한다. 다음 갱신 전에는 이 목록 전체가 같은
	// 실행 관측값이다.
	vector<LostArk::Shared::KOUKUSAYDON_BUNDLE_MEMBER_STATE> Members;
	string strRequestedPatternId;
	string strLivePatternId;
	string strStatus;
};

// KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_PatternFlow에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_PATTERN_FLOW_ENTRY final
{
	string strEntryId;
	string strPatternId;
	string strBundleId;
	string strBossPlacementId;
	string strBossArchetypeId;
	uint32_t iWaitAfterMs = 0u;
};

// Get_FlowSnapshot이 현재 오디션의 활성 여부, 관문 및 흐름 항목의 ID·순번·전체 수를 전달한다.
struct KOUKU_SAYDON_PATTERN_FLOW_SNAPSHOT final
{
	bool bActive = false;
	string strGateId;
	size_t iEntryIndex = 0u;
	size_t iEntryCount = 0u;
	string strEntryId;
	string strStatus;
};

/* Sole Client consumer of the KoukuSaydon test result/lifecycle queues.
	   It never derives Live from a local preview or an ImGui selection. Only an
	   exact Server lifecycle tuple may put one pattern in ACTIVE. */
class CKoukuSaydonPatternTestService final
{
private:
	// CKoukuSaydonPatternTestService의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CKoukuSaydonPatternTestService() = default;

public:
	// 서버에 보낸 패턴 시험 요청과 뒤에 도착할 승인·중지 응답을 같은 실행 상태에 연결한다.
	CKoukuSaydonPatternTestService(const CKoukuSaydonPatternTestService&) = delete;
	CKoukuSaydonPatternTestService& operator=(const CKoukuSaydonPatternTestService&) = delete;

public:
	static CKoukuSaydonPatternTestService& Get();
	// 대표 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Submit
	// 마리오 테스트의 시작 단계와 시드를 기록한다. 지원 범위 밖 단계는 0으로 처리한다.
	void Set_MarioTest(uint8_t stage, uint32_t seed) noexcept
	{
		m_iMarioTestStartStage = stage <= 4u ? stage : 0u;
		m_iMarioTestSeed = stage ? seed : 0u;
	}
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_Draft (반환값을 marioStage에 저장)
	// 이 객체에 저장된 m_iMarioTestStartStage 값을 반환한다.
	uint8_t Get_MarioTestStage() const noexcept
	{
		return m_iMarioTestStartStage;
	}
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_Draft (반환값을 marioSeed에 저장)
	// 이 객체에 저장된 m_iMarioTestSeed 값을 반환한다.
	uint32_t Get_MarioTestSeed() const noexcept
	{
		return m_iMarioTestSeed;
	}

	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_LoadedPatternById 내부 람다
	bool Play_Selected(
		string_view patternId,
		const LostArk::Shared::GameplayDataRevision& expectedGameplayRevision,
		uint32_t expectedSourceRevision,
		string& outStatus);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_Draft 내부 람다
	bool Play_DraftSelected(
		string_view patternId,
		const LostArk::Shared::GameplayDataRevision& expectedGameplayRevision,
		uint32_t sourceRevision,
		string_view rows,
		string& status);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_Draft 내부 람다
	bool Play_DraftBundle(
		string_view bundleId,
		string_view gateId,
		const LostArk::Shared::GameplayDataRevision& expectedGameplayRevision,
		uint32_t sourceRevision,
		string_view rows,
		string& status);
	bool Play_All(
		const LostArk::Shared::GameplayDataRevision& expectedGameplayRevision,
		uint32_t expectedSourceRevision,
		string& outStatus);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_LoadedBundleById 내부 람다
	bool Play_Bundle(
		string_view bundleId,
		string_view gateId,
		const LostArk::Shared::GameplayDataRevision& revision,
		uint32_t sourceRevision,
		string& status);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_LoadedFlow 내부 람다
	bool Play_Flow(
		string_view gateId,
		const vector<KOUKU_SAYDON_PATTERN_FLOW_ENTRY>& entries,
		const LostArk::Shared::GameplayDataRevision& revision,
		uint32_t sourceRevision,
		string& status,
		string_view loopStartEntryId = {});
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_RaidRequests
	// test·흐름 실행 또는 승인 뒤 중지가 대기 중인 동안 프레임 갱신이 필요함을 알려준다.
	bool Needs_FrameUpdate() const
	{
		return m_Snapshot.Is_InFlight() || m_FlowSnapshot.bActive || m_bStopWhenAdmitted;
	}
	// 소유 객체의 m_FlowSnapshot에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuCompletePlayPanel::Prepare_Gate(KoukuCompletePlayPanel.cpp)
	const KOUKU_SAYDON_PATTERN_FLOW_SNAPSHOT& Get_FlowSnapshot() const noexcept
	{
		return m_FlowSnapshot;
	}
	bool Stop(string& status);
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Restart_Bundle(string& status);
	// 대표 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_RaidRequests
	void Update();
	void Reset(string_view reason = {});

	/* The live arena boss the next request names. The F1 gate buttons set
		it to the gate boss they raised; despawn returns it to the Gate 1
		Kouku. A request in flight keeps the scope it was sent with. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Commit_GatePresentation (placementId에 gate.pTestPlacementId 전달)
	void Set_TargetBoss(string_view placementId, string_view archetypeId);
	/* Gate activation blocks new playback until its Server results settle.
		Existing request results and lifecycles continue to be consumed. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_ActivateGate
	// pending 값을 m_bTargetTransitionPending에 보관한다.
	void Set_TargetTransitionPending(const bool pending) noexcept
	{
		m_bTargetTransitionPending = pending;
	}
	// 소유 객체의 m_strTargetBossPlacementId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_KoukuSaydonArenaControls(RaidArenaControls.cpp)
	const string& Get_TargetBossPlacementId() const noexcept
	{
		return m_strTargetBossPlacementId;
	}
	// 소유 객체의 m_strTargetBossArchetypeId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_KoukuSaydonArenaControls(RaidArenaControls.cpp)
	const string& Get_TargetBossArchetypeId() const noexcept
	{
		return m_strTargetBossArchetypeId;
	}

	// 소유 객체의 m_Snapshot에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuCompletePlayPanel::Prepare_Gate(KoukuCompletePlayPanel.cpp)
	const KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT& Get_Snapshot() const noexcept
	{
		return m_Snapshot;
	}

private:
	// 수신 판정과 lifecycle은 같은 보스·월드·revision에 보낸 요청만 변경한다.
	// 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Submit
	static LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE Make_Scope(
		string_view placementId,
		string_view archetypeId,
		const LostArk::Shared::GameplayDataRevision& revision,
		uint32_t sourceRevision);
	// 대표 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Apply_Result (left에 result.Scope 전달)
	static bool Exact_Scope(
		const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE& left,
		const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE& right);
	// 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Apply_Result (result에 result.eResult 전달)
	static string Describe_Rejection(LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT result);
	static constexpr uint64_t VERDICT_TIMEOUT_MILLISECONDS = 5000u;
	static constexpr uint64_t QUEUED_START_TIMEOUT_MILLISECONDS = 15000u;
	static constexpr string_view ENCOUNTER_ID = "ENCOUNTER_KOUKUSAYDON_G1";
	static constexpr string_view BOSS_PLACEMENT_ID = "boss.koukusaydon.g1.kouku";
	static constexpr string_view BOSS_ARCHETYPE_ID = "BOSS_KOUKUSAYDON_G1_KOUKU";

	// 대표 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Stop
	bool Submit(
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION operation,
		string_view patternId,
		const LostArk::Shared::GameplayDataRevision& expectedGameplayRevision,
		uint32_t expectedSourceRevision,
		string& outStatus,
		string_view bundleId = {},
		string_view gateId = {},
		uint32_t expectedEpoch = 0,
		string_view draftRows = {});
	// 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Update
	void Apply_Result(const LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& result);
	// 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Update
	void Apply_Lifecycle(const LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE& lifecycle);
	// 대표 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Update
	void Set_Terminal(KOUKU_SAYDON_PATTERN_TEST_STATE state, string status);
	// 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Submit
	void Advance_RequestSequence();
	// 대표 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Play_Flow
	bool Submit_FlowEntry(string& status);
	// 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Update
	void Update_Flow();
	// 대표 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Stop
	void Cancel_Flow(string status);
	// 대표 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Submit
	uint64_t Now_Milliseconds() const noexcept;

private:
	uint8_t m_iMarioTestStartStage = 0u;
	uint32_t m_iMarioTestSeed = 0u;
	KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT m_Snapshot;
	KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT m_ControlPreviousSnapshot;
	bool m_bControlRequest = false;
	bool m_bRunHasStarted = false;
	/* Exact scope of the in-flight request; results and lifecycles must
		echo it even if the target boss changed afterwards. */
	LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE m_RequestScope{};
	string m_strTargetBossPlacementId = "boss.koukusaydon.g1.kouku";
	string m_strTargetBossArchetypeId = "BOSS_KOUKUSAYDON_G1_KOUKU";
	bool m_bTargetTransitionPending = false;
	uint32_t m_iNextRequestSequence = 1u;
	uint64_t m_iStateStartedAtMilliseconds = 0u;
	KOUKU_SAYDON_PATTERN_FLOW_SNAPSHOT m_FlowSnapshot;
	// 시작 때 승인한 흐름 목록을 복사해 둔다. 실행 중에는 iEntryIndex로 그 사본을 읽으므로 사용자가 편집 중인
	// 순서에 영향을 받지 않는다.
	vector<KOUKU_SAYDON_PATTERN_FLOW_ENTRY> m_FlowEntries;
	string m_strFlowLoopStartEntryId;
	LostArk::Shared::GameplayDataRevision m_FlowRevision{};
	uint32_t m_iFlowSourceRevision = 0u;
	uint32_t m_iFlowRequestSequence = 0u;
	uint64_t m_iFlowWorldGeneration = 0u;
	uint64_t m_iFlowNextStartAtMilliseconds = 0u;
	bool m_bSubmittingFlowEntry = false;
	bool m_bFlowEntryCompleted = false;
	bool m_bStopWhenAdmitted = false;

};

// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render (state에 test.eState 전달)
const char* Describe_KoukuSaydonPatternTestState(KOUKU_SAYDON_PATTERN_TEST_STATE state) noexcept;
NS_END
