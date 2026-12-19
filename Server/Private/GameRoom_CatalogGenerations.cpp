// 방이 승인한 gameplay 세대의 준비·확정·취소와 실행 중 필요한 revision 보관을 담당한다.
#include "GameplayCatalogGenerations.h"
#include "Server_Defines.h"

NS_BEGIN(LostArk::Server)

// 룸이 생성될 때 최대 16세대의 vector 공간을 먼저 확보한다. Commit은 용량을 다시 검사해 push_back의 vector 재할당을 피한다.
// 룸이 보유할 catalog 세대 목록에 동시 보관 상한만큼 공간을 예약한다. 실제 정의는 Load 또는 Initialize에서 준비한다.
CGameplayCatalogGenerations::CGameplayCatalogGenerations()
{
	m_Generations.reserve(MAX_GENERATION_COUNT);
}

// 초기화 호출이 새 catalog를 지역 shared_ptr로 로드한 뒤 Initialize로 넘긴다. 명시적 로드 실패는 현재 세대 목록을 유지하고 진단만 갱신한다.
// make_shared나 로드의 예외를 이 함수에서 false로 변환하지는 않는다.
// 호출 · CGameRoom::CGameRoom(GameRoom.cpp)
bool CGameplayCatalogGenerations::Load()
{
	auto initial = std::make_shared<CGameplayCatalog>();

	// 판단 1. 첫 카탈로그가 준비되지 않으면 방이 참조할 활성 버전이 없다. 할당 실패와 문서 로드 실패 중 실제 원인을 상태에 남긴다.
	if (nullptr == initial || !initial->Load())
	{
		m_strStatus = nullptr == initial ? "Gameplay catalog allocation failed" : initial->Get_Status();
		return false;
	}

	return Initialize(std::move(initial));
}

// CGameRoom::Stage_GameplayGeneration이 live pin 회수 뒤 새 choreography 세대를 예약한다. active revision·sequence·epoch·수치 transaction 배제를 검사하며 아직 active를 바꾸지 않는다.
// 검증/용량 실패는 기존 stage를 보존한다. 이미 같은 sequence/revision이 예약된 재호출은 true지만 입력 status를 지우지 않는다.
// 호출 · CGameRoom::Stage_GameplayGeneration(GameRoom.cpp)
bool CGameplayCatalogGenerations::Stage(
	const uint32_t transactionSequence,
	const LostArk::Shared::GameplayDataRevision& baseRevision,
	const shared_ptr<const CGameplayCatalog>& candidateGeneration,
	string& status)
{
	if (0u == transactionSequence || m_iNumericTransactionSequence || nullptr == m_pActiveGeneration ||
		(numeric_limits<uint16_t>::max)() == m_iActiveGenerationEpoch ||
		m_pActiveGeneration->Get_ActiveRevision() != baseRevision || nullptr == candidateGeneration ||
		!candidateGeneration->Get_ActiveRevision().Is_Valid() ||
		candidateGeneration->Get_ActiveRevision() == baseRevision)
	{
		status = "Room gameplay generation stage identity is invalid";
		return false;
	}

	// 판단 1. 이미 준비된 일반 교체가 있으면 그 거래 번호와 후보 리비전을 확인한다. 같은 준비 요청의 재시도와 별개 교체의 충돌을 구별한다.
	if (nullptr != m_pStagedGeneration)
	{
		if (m_iStagedTransactionSequence == transactionSequence &&
			m_pStagedGeneration->Get_ActiveRevision() == candidateGeneration->Get_ActiveRevision())
		{
			return true;
		}

		status = "Room already owns a different staged gameplay generation";
		return false;
	}

	// 같은 revision이 이미 보관되어 있으면 전달된 새 객체 대신 그 보관 객체를 다시 사용한다. 따라서 revision은 서로 같은 정의를 가리키는 식별자라는 호출 계약이 필요하다.
	const bool alreadyRetained = nullptr != Resolve(candidateGeneration->Get_ActiveRevision());

	if (!alreadyRetained && m_Generations.size() >= MAX_GENERATION_COUNT)
	{
		status = "Room gameplay generation capacity is exhausted";
		return false;
	}

	m_pStagedGeneration = alreadyRetained ? shared_ptr<const CGameplayCatalog>{} : candidateGeneration;

	// 판단 2. 같은 revision을 이미 보관 중이면 새 슬롯부터 확보하지 않고 그 실제 카탈로그를 찾는다. 같은 세대를 다른 인스턴스로 이중 등록하지 않게 한다.
	if (alreadyRetained)
	{
		for (const auto& generation : m_Generations)
		{
			if (nullptr != generation && generation->Get_ActiveRevision() == candidateGeneration->Get_ActiveRevision())
			{
				m_pStagedGeneration = generation;
				break;
			}
		}
	}

	m_iStagedTransactionSequence = transactionSequence;
	status.clear();

	return nullptr != m_pStagedGeneration;
}

bool CGameplayCatalogGenerations::Has_GetActiveRevision(vector<shared_ptr<const CGameplayCatalog>>& entries)
{
	for (const auto& generation : entries)
	{
		// 판단 1. 보존 목록에 같은 게임 데이터 리비전이 있으면 새 후보를 중복 보관할 필요가 없다. 개체 주소 대신 내용 버전으로 찾는다.
		if (nullptr != generation && generation->Get_ActiveRevision() == m_pStagedGeneration->Get_ActiveRevision())
		{
			return true;
		}
	}

	return false;
}

// ServerApp이 모든 방의 stage와 Client 승인·게시 준비를 마친 뒤 룸 경유로 같은 sequence를 확정한다. identity/용량 실패는 stage를 남긴다.
// 새 세대를 보관 목록에 추가하고 active로 옮기며 epoch를1 증가시킨다. noexcept이지만 마지막 진단 문자열 대입의 할당 예외를 복구하지는 않는다.
// 호출 · CGameRoom::Commit_GameplayGeneration(GameRoom.cpp)
bool CGameplayCatalogGenerations::Commit(const uint32_t transactionSequence) noexcept
{
	// 판단 1. 준비한 거래의 번호와 후보가 모두 맞아야 활성 카탈로그를 바꾼다. 지연 도착한 다른 거래의 commit으로 현재 후보를 적용하지 않는다.
	if (0u == transactionSequence || transactionSequence != m_iStagedTransactionSequence ||
		nullptr == m_pStagedGeneration)
	{
		return false;
	}

	const bool alreadyRetained = Has_GetActiveRevision(m_Generations);

	if (!alreadyRetained)
	{
		if (m_Generations.size() >= m_Generations.capacity())
		{
			return false;
		}

		m_Generations.push_back(m_pStagedGeneration);
	}

	m_pActiveGeneration = std::move(m_pStagedGeneration);
	m_iStagedTransactionSequence = 0u;
	++m_iActiveGenerationEpoch;
	m_strStatus = "Committed immutable gameplay generation";

	return true;
}

// 실패한 전역 세대 교체가 일반 stage의 소유권만 해제한다. sequence0은 무조건 취소이고 다른 비영 sequence는 현재 예약을 건드리지 않는다. active/기존 보관 세대는 유지한다.
// 호출 · CGameRoom::Abort_GameplayGeneration(GameRoom.cpp)
void CGameplayCatalogGenerations::Abort(const uint32_t transactionSequence) noexcept
{
	// 판단 1. 거래 번호를 지정한 취소는 해당 준비에만 적용한다. 이미 새 거래가 시작됐다면 이전 취소가 그 후보를 지우지 못하게 한다.
	if (0u != transactionSequence && transactionSequence != m_iStagedTransactionSequence)
	{
		return;
	}

	m_pStagedGeneration.reset();
	m_iStagedTransactionSequence = 0u;
}

bool CGameplayCatalogGenerations::Matches_GetActiveRevision(
	const vector<LostArk::Shared::GameplayDataRevision>& livePins, const shared_ptr<const CGameplayCatalog>& generation)
{
	// 판단 1. 활성 또는 준비 중인 세대는 개별 실행의 참조 목록에 없어도 방이 사용한다. 이 둘을 보존한 뒤 나머지 세대에 대해서만 회수 여부를 판단한다.
	if (nullptr == generation || generation == m_pActiveGeneration || generation == m_pStagedGeneration)
	{
		return false;
	}

	return livePins.end() == std::find(livePins.begin(), livePins.end(), generation->Get_ActiveRevision());
}

// CGameRoom 초기화가 유효한 초기 세대의 공유 소유권을 받는다. 잘못된 입력은 기존 세대를 유지하고 성공하면 보관 목록·active·일반 stage를 초기 상태(epoch1)로 바꾼다.
// 수치 변경 예약을 정리하는 함수는 아니므로 실행 중 transaction의 재초기화 용도로 호출하지 않는다.
// 호출 · CGameplayCatalogGenerations::Load, CGameRoom::CGameRoom(GameRoom.cpp)
bool CGameplayCatalogGenerations::Initialize(const shared_ptr<const CGameplayCatalog>& initialGeneration)
{
	// 판단 1. 시작 세대에 식별 가능한 리비전이 있어야 이후 스냅숏과 실행에서 같은 카탈로그를 지정할 수 있다.
	if (nullptr == initialGeneration || !initialGeneration->Get_ActiveRevision().Is_Valid())
	{
		m_strStatus = "Initial gameplay generation is invalid";
		return false;
	}

	m_Generations.clear();
	m_Generations.push_back(initialGeneration);
	m_pActiveGeneration = initialGeneration;
	m_pStagedGeneration.reset();
	m_iStagedTransactionSequence = 0u;
	m_iActiveGenerationEpoch = 1u;
	m_strStatus = "Initialized immutable gameplay generation";

	return true;
}

auto CGameplayCatalogGenerations::Remove_GetActiveRevision(
	vector<shared_ptr<const CGameplayCatalog>>& entries, const vector<LostArk::Shared::GameplayDataRevision>& livePins)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& generation = *it;

		// 판단 1. 현재 방이나 진행 중인 실행에 필요 없는 세대만 건너뛰어 남은 세대를 앞으로 모은다. 반환 위치 뒤에서 보존 목록을 줄일 수 있다.
		if (Matches_GetActiveRevision(livePins, generation))
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	return next;
}

// 룸 tick 끝과 새 stage 직전이 실제 world entity·진행 occurrence·combat object에서 모은 revision pin을 전달한다.
// active/staged 및 pin에 남은 세대는 보존하고 나머지는 이 facade의 shared_ptr만 해제한다. 외부 shared_ptr 소유자가 있으면 객체는 계속 산다. null 항목도 현재 구현은 남긴다.
// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp), CGameRoom::Stage_GameplayGeneration(GameRoom.cpp)
void CGameplayCatalogGenerations::Collect_Garbage(const vector<LostArk::Shared::GameplayDataRevision>& livePins)
{

	m_Generations.erase(Remove_GetActiveRevision(m_Generations, livePins), m_Generations.end());
}

// 실행 중 패턴이 캡처한 revision을 보관 목록, 그다음 일반 stage에서 찾는다. 없거나 invalid면 nullptr이며 수치 후보 목록은 아직 노출하지 않는다.
// 반환 포인터는 소유권을 늘리지 않는다. 회수·재초기화·수치 commit을 넘겨 보관하려면 별도의 세대 소유권이나 다시 조회할 revision이 필요하다.
// 주요 호출 · CGameplayCatalogGenerations::Stage, CGameRoom::Commit_NumericBalance(GameRoom.cpp)
const LostArk::Server::CGameplayCatalog* CGameplayCatalogGenerations::Resolve(
	const LostArk::Shared::GameplayDataRevision& revision) const noexcept
{
	// 판단 1. 잘못된 버전 표시는 보존된 어느 세대도 가리키지 않는다. 현재 세대로 추정하지 않고 빈 결과로 전달한다.
	if (!revision.Is_Valid())
	{
		return nullptr;
	}

	for (const auto& generation : m_Generations)
	{
		if (nullptr != generation && generation->Get_ActiveRevision() == revision)
		{
			return generation.get();
		}
	}

	if (nullptr != m_pStagedGeneration && m_pStagedGeneration->Get_ActiveRevision() == revision)
	{
		return m_pStagedGeneration.get();
	}

	return nullptr;
}

// 일반 player/새 패턴 조회가 현재 active를 차용한다. 초기화 전에는 함수 정적 빈 catalog를 반환한다. 참조는 해당 객체의 실제 소유 수명까지만 유효하다.
// 주요 호출 · CGameplayCatalogGenerations::Find_Boss, CGameplayCatalogGenerations::Find_BossCombatObject
const CGameplayCatalog& CGameplayCatalogGenerations::Active() const noexcept
{
	static const CGameplayCatalog EMPTY_CATALOG{};

	// 판단 1. 아직 활성 세대가 없어도 호출자에게 참조를 돌려줘야 한다. 공통 빈 카탈로그를 사용해 빈 포인터를 역참조하지 않는다.
	return nullptr == m_pActiveGeneration ? EMPTY_CATALOG : *m_pActiveGeneration;
}

// player skill 실행이 현재 active의 stable skill ID를 조회한다. 아래 Find 계열은 진행 occurrence의 과거 pin을 선택하지 않으며 반환 포인터는 catalog 내부를 차용한다.
// 주요 호출 · CGameRoom::Commit_NumericBalance(GameRoom.cpp), CGameRoom::Update_Colosseum(GameRoom_Colosseum.cpp)
const LostArk::Server::PLAYER_SKILL_DEFINITION* CGameplayCatalogGenerations::Find_Skill(
	const LostArk::Shared::SKILL_ID skillId) const
{
	return Active().Find_Skill(skillId);
}

// 보스 생성·수치 갱신이 archetype의 현재 profile을 조회한다. 해당 ID가 없으면 nullptr다.
// 주요 호출 · CGameRoom::Commit_NumericBalance(GameRoom.cpp), CGameRoom::Transfer_ColosseumMatchTo(GameRoom_Colosseum.cpp)
const BOSS_RUNTIME_PROFILE* CGameplayCatalogGenerations::Find_Boss(const string& archetypeId) const
{
	return Active().Find_Boss(archetypeId);
}

// 보스 구성 경로가 archetype의 부위 정의 목록을 차용한다. 목록 부재와 비어 있는 목록은 반환 포인터로 구분한다.
// 활성 catalog의 보스 부위 정의를 ID로 조회한다. 결과 포인터를 사용하는 동안 해당 세대를 유지해야 한다.
const vector<BOSS_PART_DEFINITION>* CGameplayCatalogGenerations::Find_BossParts(
	const string& archetypeId) const
{
	return Active().Find_BossParts(archetypeId);
}

// encounter의 현재 패턴 목록을 차용한다. 기존 occurrence의 정의가 필요하면 호출부가 Resolve(pin)한 catalog를 직접 조회해야 한다.
// 호출 · CGameRoom::Stage_ValtanTimelineRowStart(GameRoom_ValtanTest.cpp), CGameRoom::Start_ValtanFightPage(GameRoom_ValtanTest.cpp)
const vector<BOSS_PATTERN_DEFINITION>* CGameplayCatalogGenerations::Find_BossPatterns(
	const string& encounterId) const
{
	return Active().Find_BossPatterns(encounterId);
}

// 전투 개체 생성/검증이 archetype에 맞는 현재 정의를 조회한다. lookup 실패는 nullptr이며 개체를 생성하거나 소유하지 않는다.
// 검사 호출 · CServerGameplayContractRunner::Run_ValtanSkyAxe(ServerGameplayContractTests_ValtanSkyAxe.cpp), CServerGameplayContractRunner::Run_ValtanTimelines(ServerGameplayContractTests_ValtanTimelines.cpp)
const BOSS_COMBAT_OBJECT_DEFINITION* CGameplayCatalogGenerations::Find_BossCombatObject(const string& archetypeId) const
{
	return Active().Find_BossCombatObject(archetypeId);
}

// 발탄 timeline 시작/조회가 encounter의 현재 저작 timeline을 차용한다.
// encounterId로 활성 세대의 발탄 타임라인 정의를 찾는다. 정의 소유권은 그 catalog에 남는다.
const LostArk::Server::VALTAN_TIMELINE_DEFINITION* CGameplayCatalogGenerations::Find_ValtanTimeline(
	const string& encounterId) const
{
	return Active().Find_ValtanTimeline(encounterId);
}

// 발탄 명령 조회가 encounter와 stable command ID로 현재 timeline 행을 찾는다. 누락은 nullptr다.
// 주요 호출 · CGameRoom::Stage_ValtanTimelineRowStart(GameRoom_ValtanTest.cpp), CGameRoom::Start_ValtanFightPage(GameRoom_ValtanTest.cpp)
const LostArk::Server::VALTAN_TIMELINE_ROW* CGameplayCatalogGenerations::Find_ValtanTimelineRow(
	const string& encounterId, const uint32_t commandId) const
{
	return Active().Find_ValtanTimelineRow(encounterId, commandId);
}

// 패턴 선택이 encounter·gameplay phase·현재 체력 줄 수에 맞는 rotation을 조회한다. 구간/phase 판정은 catalog의 기존 규칙에 위임한다.
// encounterId·현재 phase·체력 줄에 대응하는 회전 설정을 활성 catalog에서 찾는다.
const BOSS_PATTERN_ROTATION_DEFINITION* CGameplayCatalogGenerations::Find_BossPatternRotation(const string& encounterId, const uint32_t gameplayPhase, const uint32_t healthBar) const
{
	return Active().Find_BossPatternRotation(encounterId, gameplayPhase, healthBar);
}

// 보스 입장 준비가 encounter의 도입 pattern ID를 차용한다. 없으면 catalog 조회가 제공하는 정적 빈 문자열 참조를 반환한다.
// 입장 패턴의 문자열 ID를 활성 catalog에서 차용한다. 해당 ID의 실행은 호출 측이 맡는다.
const string& CGameplayCatalogGenerations::Find_IntroPatternId(const string& encounterId) const
{
	return Active().Find_IntroPatternId(encounterId);
}

using LostArk::Shared::CHARACTER_CLASS_ID;

// player 생성·class 변경·수치 갱신이 현재 class profile을 차용한다. 인스턴스 HP나 위치를 이 조회가 변경하지 않는다.
// 주요 호출 · CGameRoom::Commit_NumericBalance(GameRoom.cpp), CGameRoom::Stage_PlayerEntry(GameRoom_Admission.cpp)
const LostArk::Server::PLAYER_RUNTIME_PROFILE* CGameplayCatalogGenerations::Find_Player(
	const CHARACTER_CLASS_ID characterClass) const
{
	return Active().Find_Player(characterClass);
}

// 피해 계산 경로가 profile ID의 배율 percent를 값으로 받는다. 정의가 없는 경우0이라는 catalog의 반환값을 그대로 전달한다.
// 활성 세대의 피해 프로필에서 damageProfileId의 적용 비율(%)을 읽어 돌려준다.
uint32_t CGameplayCatalogGenerations::Find_DamageRatePercent(const string& damageProfileId) const
{
	return Active().Find_DamageRatePercent(damageProfileId);
}

// snapshot·새 occurrence·transaction 검증이 현재 choreography revision을 차용한다. 수치만 바꾸는 commit은 이 revision이나 epoch를 새로 만들지 않는다.
// 주요 호출 · CGameRoom::Commit_GameplayGeneration(GameRoom.cpp), CGameRoom::Build_PlayerEntryFrames(GameRoom_Admission.cpp)
const LostArk::Shared::GameplayDataRevision& CGameplayCatalogGenerations::Get_ActiveRevision() const noexcept
{
	return Active().Get_ActiveRevision();
}

// 초기화 진단 조회는 facade 자체 상태가 비어 있지 않으면 그것을 우선한다. Stage의 외부 status나 수치 commit 결과를 자동으로 최신 진단에 합치지는 않는다.
// 호출 · CGameRoom::CGameRoom(GameRoom.cpp)
const string& CGameplayCatalogGenerations::Get_Status() const noexcept
{
	// 판단 1. 세대 전환에서 따로 기록한 오류가 없으면 현재 카탈로그의 진단을 보여준다. 방이 가진 구체적인 상태가 있으면 그쪽을 우선한다.
	return m_strStatus.empty() ? Active().Get_Status() : m_strStatus;
}

// CGameRoom의 수치 transaction 준비가 같은 active choreography revision의 후보를 받는다. 일반 stage/다른 수치 예약과 겹치면 거절한다.
// 지역 vector에서 모든 보관 세대의 수치 복사본을 완성한 뒤 한꺼번에 예약한다. 명시적 false는 active/보관 목록을 유지하며 할당 예외는 잡지 않는다.
// 호출 · CGameRoom::Stage_NumericBalance(GameRoom.cpp)
bool CGameplayCatalogGenerations::Stage_NumericBalance(
	const uint32_t transactionSequence, const shared_ptr<const CGameplayCatalog>& candidate, string& status)
{
	if (!transactionSequence || !candidate || !m_pActiveGeneration || m_pStagedGeneration ||
		m_iNumericTransactionSequence || candidate->Get_ActiveRevision() != m_pActiveGeneration->Get_ActiveRevision())
	{
		status = "Numeric stage conflicts with the room's active or pending generation";
		return false;
	}

	vector<shared_ptr<const CGameplayCatalog>> staged;
	staged.reserve(m_Generations.capacity());

	// 판단 1. active 슬롯은 후보 shared_ptr를 그대로 쓰고 과거 revision은 각자의 choreography를 복사한 뒤 공통 숫자만 덮는다. 기존 세대 객체를 제자리 수정하지 않는다.
	// 보관 목록에는 Initialize/Commit으로 넣은 non-null 세대만 있다는 내부 불변식을 전제로 역참조한다.
	for (const auto& generation : m_Generations)
	{
		if (generation == m_pActiveGeneration)
		{
			staged.push_back(candidate);
		}
		else
		{
			auto updated = std::make_shared<CGameplayCatalog>();

			if (!updated->Load_NumericBalanceValues(*generation, *candidate))
			{
				status = "Retained occurrence rejects numeric balance: " + updated->Get_Status();
				return false;
			}

			staged.push_back(std::move(updated));
		}
	}

	m_NumericStagedGenerations = std::move(staged);
	m_pNumericStagedActive = candidate;
	m_iNumericTransactionSequence = transactionSequence;
	status.clear();

	return true;
}

// 전 방 준비·디스크 영속화 뒤 같은 수치 sequence의 후보 vector와 active를 교체한다. 잘못된 sequence/비어 있는 후보는 기존 상태를 유지한다.
// 기존 raw 조회 포인터의 수명은 별도 shared_ptr 소유 여부에 달려 있으므로 commit 후에는 revision으로 다시 조회한다.
// 호출 · CGameRoom::Commit_NumericBalance(GameRoom.cpp)
bool CGameplayCatalogGenerations::Commit_NumericBalance(const uint32_t transactionSequence) noexcept
{
	// 판단 1. 같은 수치 거래 번호와 준비된 세대 묶음이 있어야 한 번에 교체할 수 있다. 일부만 준비된 상태를 활성으로 만들지 않는다.
	if (!transactionSequence || transactionSequence != m_iNumericTransactionSequence || !m_pNumericStagedActive ||
		m_NumericStagedGenerations.empty())
	{
		return false;
	}

	// choreography revision과 epoch를 유지한 채 그 revision에 대응하는 객체를 새 수치 복사본으로 바꾼다. 숫자 편집마다 보관 세대 수를 추가하지 않는다.
	m_Generations.swap(m_NumericStagedGenerations);
	m_pActiveGeneration = std::move(m_pNumericStagedActive);
	m_NumericStagedGenerations.clear();
	m_iNumericTransactionSequence = 0u;

	return true;
}

// 수치 저장/준비 실패가 예약 vector와 후보 active의 공유 소유권을 해제한다. sequence0은 무조건 취소, 다른 비영 sequence는 무시하며 일반 stage에는 영향이 없다.
// 호출 · CGameRoom::Abort_NumericBalance(GameRoom.cpp)
void CGameplayCatalogGenerations::Abort_NumericBalance(const uint32_t transactionSequence) noexcept
{
	// 판단 1. 지정한 번호가 예약한 수치 거래와 다르면 후보는 그대로 둔다. 과거 거래의 취소로 새 수치 변경이 사라지지 않게 한다.
	if (transactionSequence && transactionSequence != m_iNumericTransactionSequence)
	{
		return;
	}

	m_NumericStagedGenerations.clear();
	m_pNumericStagedActive.reset();
	m_iNumericTransactionSequence = 0u;
}

NS_END
