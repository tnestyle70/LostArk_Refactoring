#pragma once

#include "Server_Defines.h"
#include "GameplayCatalog.h"

NS_BEGIN(LostArk::Server)

// 룸은 승인한 catalog 객체를 제자리 수정하지 않고 shared_ptr<const>로 공유한다.
// 진행 occurrence의 revision pin이 필요한 이전 세대를 보관하며 룸 실행 경로가 조회·교체·회수를 직렬로 호출한다.
// 수치 변경도 객체를 교체한다. 같은 revision이라고 raw 포인터의 수명이 자동으로 유지되지는 않는다.
class CGameplayCatalogGenerations final
{
public:
	// 룸 생성 시 일반 세대 vector 공간을 미리 확보한다. 메모리 할당 예외를 이 생성자가 처리하지는 않는다.
	CGameplayCatalogGenerations();

public:
	// 초기 룸이 새 catalog를 로드해 Initialize한다. 명시적 로드 실패는 기존 세대를 유지하고 진단만 바꾼다.
	bool Load();

	// CGameRoom이 live pin을 회수한 뒤 일반 정의 세대를 예약한다. revision·sequence·용량 실패는 기존 예약을 유지한다.
	// 같은 sequence/revision 재요청은 true이며 status가 그대로일 수 있다. 승인 전 active는 바꾸지 않는다.
	bool Stage(
		uint32_t transactionSequence,
		const LostArk::Shared::GameplayDataRevision& baseRevision,
		const shared_ptr<const CGameplayCatalog>& candidateGeneration,
		string& status);

	// 예약 sequence를 확인해 active를 교체하고 epoch를 증가시킨다. false는 기존 예약을 남긴다.
	// 호출자는 전 방 준비를 끝내야 하며 noexcept이 진단 문자열 할당 실패의 복구를 보장하지는 않는다.
	bool Commit(uint32_t transactionSequence) noexcept;

	// CGameRoom의 수치 준비가 같은 active revision의 후보를 전달한다.
	// 과거 세대마다 choreography를 보존한 수치 복사본을 먼저 만들며 명시적 false에서는 active·보관 목록을 유지한다.
	bool Stage_NumericBalance(
		uint32_t transactionSequence, const shared_ptr<const CGameplayCatalog>& candidate, string& status);

	// 준비한 수치 vector와 active를 교체한다. 잘못된 sequence/빈 예약은 false이며 revision과 epoch는 유지한다.
	bool Commit_NumericBalance(uint32_t transactionSequence) noexcept;

	// 일치한 수치 예약만 해제한다. sequence 0은 무조건 취소이며 active는 되돌리지 않는다.
	void Abort_NumericBalance(uint32_t transactionSequence) noexcept;

	// 일반 stage의 공유 소유권만 해제한다. sequence 0은 무조건 취소, 다른 비영 sequence는 무시한다.
	void Abort(uint32_t transactionSequence) noexcept;

	// Tick 끝과 일반 Stage 직전이 살아 있는 occurrence의 revision을 전달한다.
	// active·일반 stage·live pin을 제외한 보관 소유권만 놓는다. 외부 shared_ptr가 있으면 객체는 계속 유지된다.
	void Collect_Garbage(const vector<LostArk::Shared::GameplayDataRevision>& livePins);

	// 보관 목록과 일반 stage에서 revision을 찾는다. 없거나 invalid이면 nullptr이며 수치 후보는 아직 노출하지 않는다.
	// 반환 포인터는 차용이다. 회수·재초기화·수치 Commit을 넘겨 보관하려면 별도 소유권 또는 revision 재조회가 필요하다.
	const CGameplayCatalog* Resolve(const LostArk::Shared::GameplayDataRevision& revision) const noexcept;

	// 현재 active를 차용한다. 초기화 전에는 정적 빈 catalog를 반환하며 보관 소유권을 추가하지 않는다.
	const CGameplayCatalog& Active() const noexcept;

	// 생성 준비·전역 세대 처리에 현재 객체의 공유 소유권을 돌려준다. 이후 active 교체와 반환 객체 수명은 분리된다.
	// 주요 호출 · CGameRoom::Commit_NumericBalance(GameRoom.cpp), CGameRoom::Stage_NumericBalance(GameRoom.cpp)
	shared_ptr<const CGameplayCatalog> Get_ActiveGeneration() const noexcept
	{
		return m_pActiveGeneration;
	}

	// 현재 일반 보관 목록의 크기다. 별도 수치 준비 vector의 항목 수는 더하지 않는다.
	// 검사 호출 · CServerGameplayContractRunner::Run_RevisionProtocol(ServerGameplayContractTests_RevisionProtocol.cpp), CServerGameplayContractRunner::Run_ValtanLifecycle(ServerGameplayContractTests_ValtanLifecycle.cpp)
	size_t Get_GenerationCount() const noexcept
	{
		return m_Generations.size();
	}

	// 초기화는 1, 일반 Commit은 1씩 증가시킨다. 수치만 교체할 때는 이 값이 바뀌지 않는다.
	// 주요 호출 · CGameRoom::Evaluate_ValtanPatternFlowStart(GameRoom_ValtanTest.cpp), CGameRoom::Start_ValtanFightPage(GameRoom_ValtanTest.cpp)
	uint16_t Get_ActiveGenerationEpoch() const noexcept
	{
		return m_iActiveGenerationEpoch;
	}

	// 아래 Find 계열은 현재 Active의 조회를 그대로 전달한다. 과거 occurrence는 Resolve(pin)한 catalog를 직접 사용한다.
	// 반환 포인터·참조는 catalog 내부를 차용한다. ID가 없는 포인터 조회는 nullptr이며 값을 생성하지 않는다.
	// 스킬 입력은 stable SKILL_ID다.
	const PLAYER_SKILL_DEFINITION* Find_Skill(LostArk::Shared::SKILL_ID skillId) const;

	// 보스 생성·수치 갱신이 archetype ID로 현재 profile을 조회한다.
	const BOSS_RUNTIME_PROFILE* Find_Boss(const string& archetypeId) const;

	// archetype별 부위 목록을 차용한다. nullptr와 존재하지만 빈 목록을 구분할 수 있다.
	const vector<BOSS_PART_DEFINITION>* Find_BossParts(const string& archetypeId) const;

	// encounter별 현재 패턴 목록을 차용한다. 실행 중 pattern의 이전 세대를 자동 선택하지는 않는다.
	const vector<BOSS_PATTERN_DEFINITION>* Find_BossPatterns(const string& encounterId) const;

	// 전투 개체 생성·검증에 필요한 archetype 정의를 차용한다.
	const BOSS_COMBAT_OBJECT_DEFINITION* Find_BossCombatObject(const string& archetypeId) const;

	// 발탄 timeline 준비가 encounter별 timeline 정의를 차용한다.
	const VALTAN_TIMELINE_DEFINITION* Find_ValtanTimeline(const string& encounterId) const;

	// encounter와 stable command ID로 발탄 timeline의 한 행을 차용한다.
	const VALTAN_TIMELINE_ROW* Find_ValtanTimelineRow(const string& encounterId, uint32_t commandId) const;

	// encounter·gameplay phase·체력 줄 수를 catalog의 rotation 구간 판정에 전달한다.
	const BOSS_PATTERN_ROTATION_DEFINITION* Find_BossPatternRotation(
		const string& encounterId, uint32_t gameplayPhase, uint32_t healthBar) const;

	// 입장 패턴 ID를 차용한다. 정의가 없으면 catalog가 제공하는 정적 빈 문자열 참조다.
	const string& Find_IntroPatternId(const string& encounterId) const;

	// 생성·class 변경·수치 갱신이 class별 현재 profile을 차용한다.
	const PLAYER_RUNTIME_PROFILE* Find_Player(CHARACTER_CLASS_ID characterClass) const;

	// 피해 profile의 percent를 값으로 반환한다. 정의가 없을 때의 0도 catalog 반환값 그대로다.
	uint32_t Find_DamageRatePercent(const string& damageProfileId) const;

	// snapshot·새 occurrence가 쓰는 현재 choreography revision을 차용한다. 수치 Commit은 같은 revision을 유지한다.
	const LostArk::Shared::GameplayDataRevision& Get_ActiveRevision() const noexcept;

	// facade 자체 진단이 있으면 우선하고 없으면 active 진단을 차용한다. 외부 status 출력과 자동 동기화되지는 않는다.
	const string& Get_Status() const noexcept;
	// 일반 세대 보관 상한이다. 생성자가 용량을 예약하며 live pin 때문에 가득 차면 새 revision의 Stage를 거절한다.
	static constexpr size_t MAX_GENERATION_COUNT = 16u;

	// 기존 catalog 입력 API에 Active 참조로 전달한다. 변환이 공유 소유권을 만들지는 않는다.
	// 활성 세대의 catalog를 읽는 코드가 const 참조로 받는다. 그 참조로 계속 일하는 동안 소유 세대의 수명이 유지되어야 한다.
	operator const CGameplayCatalog&() const noexcept
	{
		return Active();
	}

private:
	// 현재·일반 예약 객체와 그 sequence다. 일반 세대들은 m_Generations가 공유 소유한다.
	shared_ptr<const CGameplayCatalog> m_pActiveGeneration;
	shared_ptr<const CGameplayCatalog> m_pStagedGeneration;
	uint32_t m_iStagedTransactionSequence = 0u;
	uint16_t m_iActiveGenerationEpoch = 0u;
	// 세대 수가 제한된 보관 목록에서 revision으로 직접 찾는다. 회수 시에는 활성 세대·준비 중인 세대·현재 틱이 참조하는 세대인지 각각 대조한다.
	vector<shared_ptr<const CGameplayCatalog>> m_Generations;

	// 수치 교체는 별도 후보 vector에 모아 둔다. Commit이 일반 보관 vector와 바꾸고 이전 소유권을 해제한다.
	vector<shared_ptr<const CGameplayCatalog>> m_NumericStagedGenerations;
	shared_ptr<const CGameplayCatalog> m_pNumericStagedActive;
	uint32_t m_iNumericTransactionSequence = 0u;

	string m_strStatus;

private:
	// GameRoom_CatalogGenerations.cpp
	bool Has_GetActiveRevision(vector<shared_ptr<const CGameplayCatalog>>& entries);
	auto Remove_GetActiveRevision(
		vector<shared_ptr<const CGameplayCatalog>>& entries,
		const vector<LostArk::Shared::GameplayDataRevision>& livePins);
	bool Matches_GetActiveRevision(
		const vector<LostArk::Shared::GameplayDataRevision>& livePins,
		const shared_ptr<const CGameplayCatalog>& generation);

public:
	// 유효한 초기 세대를 공유 소유하고 일반 보관 목록·stage·epoch를 초기화한다. 잘못된 입력은 false다.
	// 수치 예약을 정리하지 않으므로 실행 중 수치 transaction의 재설정 용도로 쓰지 않는다.
	bool Initialize(const shared_ptr<const CGameplayCatalog>& initialGeneration);
};

NS_END
