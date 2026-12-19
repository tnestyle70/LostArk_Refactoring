#include "EncounterPropRuntime.h"
#include "Server_Defines.h"
#include <Windows.h>
#include <charconv>

NS_BEGIN(LostArk::Server)
using LostArk::Shared::ENCOUNTER_PROP_STATE;
using LostArk::Shared::WORLD_ID;

// 소품 파일 이름에 허용되는 world만 변환한다. 미지원 world는 빈 view이며 loader가 false로 처리한다.
// Load_EncounterPropSets가 방의 월드 ID를 파일에 기록된 월드 이름과 대조할 때 사용한다.
static string_view World_ToString(const WORLD_ID worldId)
{
	switch (worldId)
	{
	case WORLD_ID::BERN:
		return "BERN";
	case WORLD_ID::VALTAN_ARENA:
		return "VALTAN_ARENA";
	case WORLD_ID::TRAINING_GROUND:
		return "TRAINING_GROUND";
	case WORLD_ID::CHARACTER_SELECT_ARENA:
		return "CHARACTER_SELECT_ARENA";
	case WORLD_ID::KOUKUSAYDON_ARENA:
		return "KOUKUSAYDON_ARENA";
	default:
		return {};
	}
}

// 명시한 Server data root를 우선한다. 사용할 값이 없으면 EXE 상위 두 단계의 DataFiles를 사용한다.

// Load_EncounterPropSets가 소품 정의를 열기 전에 실행 데이터의 기준 경로를 찾는다.
static std::filesystem::path Resolve_DataRoot()
{
	wchar_t configured[32768]{};
	const DWORD configuredLength =
		GetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", configured, static_cast<DWORD>(size(configured)));

	if (0u != configuredLength && configuredLength < size(configured))
	{
		return std::filesystem::path(configured).lexically_normal();
	}

	wchar_t modulePath[32768]{};
	const DWORD moduleLength = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(size(modulePath)));

	if (0u == moduleLength || moduleLength >= size(modulePath))
	{
		return {};
	}

	return std::filesystem::path(modulePath).parent_path().parent_path() / L"DataFiles";
}

// line 메모리를 차용하는 탭 필드 view다. 다음 getline 전에 저장할 ID를 소유 string으로 복사한다.
// Load_EncounterPropSets가 탭 구분 행을 읽을 때 원래 문자열 안의 필드를 차용한다. 반환한 view는 그 행의 수명 안에서만 쓴다.
static vector<string_view> SplitTabs(const string& line)
{
	vector<string_view> result;
	string_view view(line);
	size_t start = 0;

	while (true)
	{
		const size_t tab = view.find('	', start);
		result.push_back(view.substr(start, string_view::npos == tab ? tab : tab - start));

		if (string_view::npos == tab)
		{
			break;
		}

		start = tab + 1u;
	}

	return result;
}

// 필드 전체를 숫자로 해석했을 때만 성공한다. 접미사 오류로 false여도 outValue가 바뀔 수 있어 지역 후보에만 사용한다.
// 소품 정의 reader가 행의 숫자 필드 전체를 T로 읽을 수 있는지 확인한다.
template <typename T> static bool ParseNumber(const string_view value, T& outValue)
{
	const auto parsed = std::from_chars(value.data(), value.data() + value.size(), outValue);

	return std::errc{} == parsed.ec && parsed.ptr == value.data() + value.size();
}

// getline으로 읽은 행 끝의 CR 한 글자만 제거한다. 필드 내부의 공백이나 CR은 정규화하지 않는다.
// Load_EncounterPropSets가 getline으로 행을 읽은 뒤 호출한다. CRLF의 마지막 CR 한 글자가 최종 필드에 섞이지 않게 제거한다.
static void StripCarriageReturn(string& line)
{
	if (!line.empty() && '\r' == line.back())
	{
		line.pop_back();
	}
}

// 같은 값 또는 uint32 반 주기보다 짧은 전진 차이를 허용한다. tick과 occurrence의 역행 검사에 공통 사용한다.
// Prepare 단계에서 candidate와 reference가 같거나 순방향인지 확인한다. U32 뺄셈의 순환 거리가 반 주기 미만이어야 순방향으로 본다.
static bool Is_ForwardTick(const uint32_t candidate, const uint32_t reference)
{
	if (candidate == reference)
	{
		return true;
	}

	const uint32_t forward = candidate - reference;

	return forward < ((numeric_limits<uint32_t>::max)() / 2u);
}

NS_END

// GameRoom이 게시된 World/<world>.encounterpropsbootstrap을 읽는다. 시작 시 outSets를 비우므로 false에서도 기존 출력은 보존되지 않는다.
// 지역 후보의 개수/참조를 확인한 뒤 결과를 옮긴다. 파일·경로·할당 예외와 스트림 종료 원인의 별도 검사는 제공하지 않는다.
// GameRoom.cpp의 CGameRoom 생성자가 월드별 소품 세트를 읽는다. outSets에는 검증한 슬롯 목록을 넘기고 실패 사유는 status로 전달한다.
namespace ranges = std::ranges;

NS_BEGIN(LostArk::Server)

static bool Is_Slots(const ENCOUNTER_PROP_SET_DESCRIPTOR& set)
{
	return set.Slots.empty();
}

bool Load_EncounterPropSets(
	const LostArk::Shared::WORLD_ID worldId, vector<ENCOUNTER_PROP_SET_DESCRIPTOR>& outSets, string& status)
{
	outSets.clear();

	const string_view worldName = World_ToString(worldId);

	if (worldName.empty())
	{
		status = "Unknown encounter prop world ID";
		return false;
	}

	const std::filesystem::path path =
		Resolve_DataRoot() / L"World" / std::filesystem::path(string(worldName) + ".encounterpropsbootstrap");
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		// 파일이 없는 world를 허용한다. 현재 조건은 부재뿐 아니라 다른 열기 실패도 같은 빈 목록 성공으로 처리한다.
		status = "No encounter props for world";
		return true;
	}

	string line;

	if (!std::getline(input, line))
	{
		status = "Empty encounter prop bootstrap";
		return false;
	}

	StripCarriageReturn(line);

	const auto header = SplitTabs(line);
	uint32_t version = 0u;
	uint32_t revision = 0u;
	uint32_t setCount = 0u;
	uint32_t slotCount = 0u;

	// 판단 1. 버전/양수 revision/집합·슬롯 개수를 확인한다. header의 area 필드는 저장하지 않으며 revision도 반환 정의에는 남기지 않는다.
	if (7u != header.size() || "LOSTARK_ENCOUNTER_PROP_BOOTSTRAP" != header[0] || !ParseNumber(header[1], version) ||
		1u != version || header[2] != worldName || !ParseNumber(header[4], revision) || 0u == revision ||
		!ParseNumber(header[5], setCount) || 0u == setCount || setCount > 8u || !ParseNumber(header[6], slotCount) ||
		0u == slotCount || slotCount > setCount * LostArk::Shared::MAX_ENCOUNTER_PROP_SLOTS)
	{
		status = "Encounter prop bootstrap header is invalid";
		return false;
	}

	vector<ENCOUNTER_PROP_SET_DESCRIPTOR> staged;
	uint32_t observedSlots = 0u;

	while (std::getline(input, line))
	{
		StripCarriageReturn(line);

		if (line.empty())
		{
			continue;
		}

		const auto fields = SplitTabs(line);

		// 판단 2. PROPSET이 먼저 등장해야 이후 PROPSLOT이 소유 집합을 찾을 수 있다. 집합 ID 중복은 여기서, 슬롯 ID 중복은 Initialize에서 거른다.
		if (!fields.empty() && "PROPSET" == fields[0])
		{
			ENCOUNTER_PROP_SET_DESCRIPTOR set{};

			if (5u != fields.size() || fields[1].empty() || fields[2].empty() || fields[3].empty() ||
				!ParseNumber(fields[4], set.fCoverRadiusMeters) || !std::isfinite(set.fCoverRadiusMeters) ||
				set.fCoverRadiusMeters <= 0.f)
			{
				status = "Encounter prop set row is invalid";
				return false;
			}

			set.strPropSetId = string(fields[1]);
			set.strEncounterId = string(fields[2]);

			if ((std::ranges::find(staged, set.strPropSetId, &ENCOUNTER_PROP_SET_DESCRIPTOR::strPropSetId) !=
				 staged.end()))
			{
				status = "Duplicate encounter prop set: " + set.strPropSetId;
				return false;
			}

			staged.push_back(std::move(set));
		}
		// 판단 2-1. 소품 슬롯은 세트 전체와 별도 행으로 온다. 선언된 소유 세트를 찾은 뒤 해당 슬롯 정의를 넣어 어떤 인카운터의 소품인지 보존한다.
		else if (!fields.empty() && "PROPSLOT" == fields[0])
		{
			ENCOUNTER_PROP_SLOT_DESCRIPTOR slot{};

			if (5u != fields.size() || fields[1].empty() || fields[2].empty() ||
				!ParseNumber(fields[3], slot.fPositionX) || !ParseNumber(fields[4], slot.fPositionZ) ||
				!std::isfinite(slot.fPositionX) || !std::isfinite(slot.fPositionZ))
			{
				status = "Encounter prop slot row is invalid";
				return false;
			}

			slot.strSlotId = string(fields[2]);

			auto owner = staged.begin();

			for (; owner != staged.end(); ++owner)
			{
				const ENCOUNTER_PROP_SET_DESCRIPTOR& candidate = *owner;

				if (candidate.strPropSetId == fields[1])
				{
					break;
				}
			}

			if (staged.end() == owner || owner->Slots.size() >= LostArk::Shared::MAX_ENCOUNTER_PROP_SLOTS)
			{
				status = "Encounter prop slot has no set owner: " + slot.strSlotId;
				return false;
			}

			owner->Slots.push_back(std::move(slot));
			++observedSlots;
		}
		else
		{
			status = "Unknown encounter prop bootstrap row";
			return false;
		}
	}

	if (staged.size() != setCount || observedSlots != slotCount || std::any_of(staged.begin(), staged.end(), Is_Slots))
	{
		status = "Encounter prop bootstrap counts do not match its header";
		return false;
	}

	outSets = std::move(staged);
	status = "Encounter prop bootstrap loaded";

	return true;
}

// GameRoom의 전투 정리가 슬롯 version을 1, occurrence를 0으로 초기화하고 epoch를 올려 이전 준비 결과와 구분한다.
// GameRoom_WorldEntities.cpp가 전투 상태를 초기화할 때 호출한다. resetServerTick이 새 소품 상태의 시작 시각이다.
bool CEncounterPropRuntime::Reset(string& status, const uint32_t resetServerTick)
{
	if (!m_bInitialized || 0u == resetServerTick)
	{
		status = "Encounter prop runtime is not initialized";
		return false;
	}

	for (ENCOUNTER_PROP_SLOT_STATE& slot : m_Slots)
	{
		slot.eState = ENCOUNTER_PROP_STATE::HIDDEN;
		slot.iStateVersion = 1u;
		slot.iStateStartTick = resetServerTick;
		slot.iOccurrenceSequence = 0u;
	}

	m_iEncounterEpoch = (numeric_limits<uint32_t>::max)() == m_iEncounterEpoch ? 1u : m_iEncounterEpoch + 1u;
	m_iOccurrenceSequence = 0u;
	status = "Encounter prop runtime reset";

	return true;
}

// 현재 회차가 0이 아닐 때 그 이하 요청은 NO_CHANGE로 끝낸다. 새 회차는 모든 슬롯이 HIDDEN일 때만 INTACT 전이를 준비할 수 있다.
// GameRoom_WorldEntities.cpp의 패턴 처리와 발탄 시험 재생에서 사용한다. 소품 세트를 이번 회차에 보일 후보로 준비한다.
LostArk::Server::ENCOUNTER_PROP_PREPARE_RESULT CEncounterPropRuntime::Prepare_Spawn(
	const uint32_t occurrenceSequence,
	const uint32_t serverTick,
	ENCOUNTER_PROP_TRANSACTION& transaction,
	string& status) const
{
	// 판단 1. 회차의 일반 정수 비교가 현재 이하 요청을 먼저 건너뛴다. 이후 Prepare_Transition이 tick식 전진 검사도 수행한다.
	if (0u != m_iOccurrenceSequence && occurrenceSequence <= m_iOccurrenceSequence)
	{
		transaction = ENCOUNTER_PROP_TRANSACTION{};
		status = "Encounter prop spawn repeated an occurrence";
		return ENCOUNTER_PROP_PREPARE_RESULT::NO_CHANGE;
	}

	return Prepare_Transition(
		ENCOUNTER_PROP_STATE::HIDDEN,
		ENCOUNTER_PROP_STATE::INTACT,
		occurrenceSequence,
		serverTick,
		transaction,
		status);
}

// 현재 호출자가 전달한 회차로 INTACT -> BREAKING을 준비한다. 동일 회차에서 이미 BREAKING인 슬롯은 중복 후보로 만들지 않는다.
// 소품 세트 전체의 파괴를 준비하는 API다. 호출자가 전달한 회차와 서버 tick을 슬롯 전이 후보에 기록한다.
LostArk::Server::ENCOUNTER_PROP_PREPARE_RESULT CEncounterPropRuntime::Prepare_Break(
	const uint32_t occurrenceSequence,
	const uint32_t serverTick,
	ENCOUNTER_PROP_TRANSACTION& transaction,
	string& status) const
{
	return Prepare_Transition(
		ENCOUNTER_PROP_STATE::INTACT,
		ENCOUNTER_PROP_STATE::BREAKING,
		occurrenceSequence,
		serverTick,
		transaction,
		status);
}

// Room의 stage가 지정한 stable slot ID만 파괴 후보로 만든다. 요청 중복/누락/숨겨진 슬롯이면 live는 그대로 두고 거절한다.
// GameRoom_WorldEntities.cpp의 단계 처리에서 지정한 슬롯만 파괴할 때 사용한다. 조회는 저작된 슬롯 ID를 기준으로 한다.
LostArk::Server::ENCOUNTER_PROP_PREPARE_RESULT CEncounterPropRuntime::Prepare_BreakSlots(
	const vector<string>& slotIds,
	const uint32_t occurrenceSequence,
	const uint32_t serverTick,
	ENCOUNTER_PROP_TRANSACTION& transaction,
	string& status) const
{
	transaction = ENCOUNTER_PROP_TRANSACTION{};

	if (!m_bInitialized || 0u == serverTick || 0u == occurrenceSequence || slotIds.empty())
	{
		status = "Encounter prop partial break input is invalid";
		return ENCOUNTER_PROP_PREPARE_RESULT::REJECTED;
	}

	if (!Is_ForwardTick(occurrenceSequence, m_iOccurrenceSequence))
	{
		status = "Encounter prop occurrence sequence went backwards";
		return ENCOUNTER_PROP_PREPARE_RESULT::REJECTED;
	}

	transaction.iEncounterEpoch = m_iEncounterEpoch;
	transaction.iCommitTick = serverTick;
	transaction.iOccurrenceSequence = occurrenceSequence;

	for (const string& slotId : slotIds)
	{
		// 한 요청에서 같은 slot ID를 두 번 지목하면 거절한다. 하나의 사건에 같은 슬롯 후보가 중복되는 것을 막는다.
		const bool duplicated = std::count(slotIds.begin(), slotIds.end(), slotId) > 1;

		if (duplicated)
		{
			status = "Encounter prop partial break names a slot twice: " + slotId;
			return ENCOUNTER_PROP_PREPARE_RESULT::REJECTED;
		}

		const auto found = ranges::find(m_Slots.begin(), m_Slots.end(), slotId, &ENCOUNTER_PROP_SLOT_STATE::strSlotId);

		if (m_Slots.end() == found)
		{
			status = "Encounter prop partial break names an unknown slot: " + slotId;
			return ENCOUNTER_PROP_PREPARE_RESULT::REJECTED;
		}

		// 판단 1. 같은 회차에서 이미 BREAKING이면 이 요청에 다시 넣지 않는다. HIDDEN까지 제거된 슬롯은 이 중복 조건에 해당하지 않는다.
		if (ENCOUNTER_PROP_STATE::BREAKING == found->eState && found->iOccurrenceSequence == occurrenceSequence)
		{
			continue;
		}

		if (ENCOUNTER_PROP_STATE::INTACT != found->eState)
		{
			status = "Encounter prop slot is not raised: " + slotId;
			return ENCOUNTER_PROP_PREPARE_RESULT::REJECTED;
		}

		ENCOUNTER_PROP_SLOT_STATE next = *found;
		next.eState = ENCOUNTER_PROP_STATE::BREAKING;
		next.iStateVersion = (numeric_limits<uint32_t>::max)() == found->iStateVersion ? 1u : found->iStateVersion + 1u;
		next.iStateStartTick = serverTick;
		next.iOccurrenceSequence = occurrenceSequence;
		transaction.Slots.push_back(std::move(next));
	}

	if (transaction.Slots.empty())
	{
		status = "Encounter prop partial break is already applied";
		return ENCOUNTER_PROP_PREPARE_RESULT::NO_CHANGE;
	}

	status = "Encounter prop partial break prepared";

	return ENCOUNTER_PROP_PREPARE_RESULT::READY;
}

// BREAKING 시작부터 breakingTicks가 지난 슬롯을 HIDDEN으로 준비한다. 기간의 단위는 ms가 아니라 서버 tick이다.
// 파괴 연출을 시작한 슬롯의 경과 tick을 검사해 숨김 상태로 바꿀 후보를 만든다.
LostArk::Server::ENCOUNTER_PROP_PREPARE_RESULT CEncounterPropRuntime::Prepare_DueRemoval(
	const uint32_t serverTick,
	const uint32_t breakingTicks,
	ENCOUNTER_PROP_TRANSACTION& transaction,
	string& status) const
{
	transaction = ENCOUNTER_PROP_TRANSACTION{};

	if (!m_bInitialized || 0u == serverTick)
	{
		status = "Encounter prop removal input is invalid";
		return ENCOUNTER_PROP_PREPARE_RESULT::REJECTED;
	}

	transaction.iEncounterEpoch = m_iEncounterEpoch;
	transaction.iCommitTick = serverTick;
	transaction.iOccurrenceSequence = m_iOccurrenceSequence;

	// 판단 1. 파괴 중인 슬롯마다 시작 틱으로부터 얼마나 지났는지 본다. 보이지 않게 할 예정 틱에 닿은 슬롯만 제거 거래에 넣는다.
	for (const ENCOUNTER_PROP_SLOT_STATE& slot : m_Slots)
	{
		if (ENCOUNTER_PROP_STATE::BREAKING != slot.eState)
		{
			continue;
		}

		const uint32_t elapsed = serverTick - slot.iStateStartTick;

		if (!Is_ForwardTick(serverTick, slot.iStateStartTick) || elapsed < breakingTicks)
		{
			continue;
		}

		ENCOUNTER_PROP_SLOT_STATE next = slot;
		next.eState = ENCOUNTER_PROP_STATE::HIDDEN;
		next.iStateVersion = (numeric_limits<uint32_t>::max)() == slot.iStateVersion ? 1u : slot.iStateVersion + 1u;
		next.iStateStartTick = serverTick;
		transaction.Slots.push_back(std::move(next));
	}

	if (transaction.Slots.empty())
	{
		status = "No encounter prop removal is due";
		return ENCOUNTER_PROP_PREPARE_RESULT::NO_CHANGE;
	}

	status = "Encounter prop removal prepared";

	return ENCOUNTER_PROP_PREPARE_RESULT::READY;
}

// 준비 후 live version이 달라졌는지 모든 변경 슬롯을 확인한다. Prepare가 만든 후보라는 전제 아래 확인 성공 후 일괄 대입한다.
// 발탄 패턴·시험 경로가 Prepare 단계에서 받은 전이를 확정한다. 슬롯 버전이 달라진 경우에는 오래된 후보의 적용을 거부한다.
bool CEncounterPropRuntime::Commit(const ENCOUNTER_PROP_TRANSACTION& transaction, string& status)
{
	if (!m_bInitialized || transaction.Slots.empty() || transaction.iEncounterEpoch != m_iEncounterEpoch ||
		0u == transaction.iCommitTick)
	{
		status = "Encounter prop transaction does not match the live runtime";
		return false;
	}

	// 판단 1. 모든 변경 슬롯의 ID와 다음 version을 먼저 검사한다. 하나라도 달라졌으면 live에 대입하기 전에 false로 끝낸다.
	for (const ENCOUNTER_PROP_SLOT_STATE& staged : transaction.Slots)
	{
		auto live = m_Slots.begin();

		for (; live != m_Slots.end(); ++live)
		{
			const ENCOUNTER_PROP_SLOT_STATE& slot = *live;

			if (slot.strSlotId == staged.strSlotId)
			{
				break;
			}
		}

		// 이 +1 비교는 uint32 덧셈 그대로다. Prepare의 최댓값 -> 1 규칙을 별도로 승인하는 분기는 없다.
		if (m_Slots.end() == live || staged.iStateVersion != live->iStateVersion + 1u)
		{
			status = "Encounter prop slot changed before commit: " + staged.strSlotId;
			return false;
		}
	}

	// 명시적 실패 검사는 끝났지만 string 대입 예외까지 복원하는 transaction은 아니다. 실제 방송은 호출자가 성공 뒤 수행한다.
	for (const ENCOUNTER_PROP_SLOT_STATE& staged : transaction.Slots)
	{
		auto live = m_Slots.begin();

		for (; live != m_Slots.end(); ++live)
		{
			const ENCOUNTER_PROP_SLOT_STATE& slot = *live;

			if (slot.strSlotId == staged.strSlotId)
			{
				break;
			}
		}

		*live = staged;
	}

	if (0u != transaction.iOccurrenceSequence)
	{
		m_iOccurrenceSequence = transaction.iOccurrenceSequence;
	}

	status = "Encounter prop transaction committed";

	return true;
}

// 소환/전체 파괴가 공유하는 준비 단계다. 출력 transaction만 만들며 현재 슬롯/회차는 Commit 전까지 바꾸지 않는다.
// Prepare_Spawn과 Prepare_Break가 공통으로 사용한다. 요구한 원래 상태를 검사하고 적용할 슬롯 변경들을 트랜잭션으로 반환한다.
LostArk::Server::ENCOUNTER_PROP_PREPARE_RESULT CEncounterPropRuntime::Prepare_Transition(
	const ENCOUNTER_PROP_STATE fromState,
	const ENCOUNTER_PROP_STATE toState,
	const uint32_t occurrenceSequence,
	const uint32_t serverTick,
	ENCOUNTER_PROP_TRANSACTION& transaction,
	string& status) const
{
	transaction = ENCOUNTER_PROP_TRANSACTION{};

	if (!m_bInitialized || 0u == serverTick || 0u == occurrenceSequence)
	{
		status = "Encounter prop transition input is invalid";
		return ENCOUNTER_PROP_PREPARE_RESULT::REJECTED;
	}

	if (!Is_ForwardTick(occurrenceSequence, m_iOccurrenceSequence))
	{
		status = "Encounter prop occurrence sequence went backwards";
		return ENCOUNTER_PROP_PREPARE_RESULT::REJECTED;
	}

	transaction.iEncounterEpoch = m_iEncounterEpoch;
	transaction.iCommitTick = serverTick;
	transaction.iOccurrenceSequence = occurrenceSequence;

	for (const ENCOUNTER_PROP_SLOT_STATE& slot : m_Slots)
	{
		// 판단 1. 같은 회차에서 목적 상태에 이미 도달한 슬롯은 중복 후보를 만들지 않는다.
		if (slot.eState == toState && slot.iOccurrenceSequence == occurrenceSequence)
		{
			continue;
		}

		if (slot.eState != fromState)
		{
			status = "Encounter prop slot is not in the expected state: " + slot.strSlotId;
			return ENCOUNTER_PROP_PREPARE_RESULT::REJECTED;
		}

		// 변경 슬롯의 다음 version/시작 tick/회차를 기록한다. version 최댓값에서는 여기서 1을 만들지만 Commit의 +1 검사와는 별도다.
		ENCOUNTER_PROP_SLOT_STATE next = slot;
		next.eState = toState;
		next.iStateVersion = (numeric_limits<uint32_t>::max)() == slot.iStateVersion ? 1u : slot.iStateVersion + 1u;
		next.iStateStartTick = serverTick;
		next.iOccurrenceSequence = occurrenceSequence;
		transaction.Slots.push_back(std::move(next));
	}

	if (transaction.Slots.empty())
	{
		status = "Encounter prop transition is already applied";
		return ENCOUNTER_PROP_PREPARE_RESULT::NO_CHANGE;
	}

	status = "Encounter prop transition prepared";

	return ENCOUNTER_PROP_PREPARE_RESULT::READY;
}

// 로드한 정의를 Room의 live 상태로 만든다. 유효성 검사를 지역 슬롯 목록에서 마친 뒤 멤버를 교체한다.
// 발탄 방의 CGameRoom 생성자가 읽은 세트 하나를 넘긴다. 서버가 이후 틱마다 바꿀 슬롯 실행 상태를 정의에서 준비한다.
bool CEncounterPropRuntime::Initialize(
	const ENCOUNTER_PROP_SET_DESCRIPTOR& descriptor, string& status, const uint32_t initialServerTick)
{
	if (descriptor.strPropSetId.empty() || descriptor.strEncounterId.empty() || descriptor.Slots.empty() ||
		descriptor.Slots.size() > LostArk::Shared::MAX_ENCOUNTER_PROP_SLOTS ||
		!std::isfinite(descriptor.fCoverRadiusMeters) || descriptor.fCoverRadiusMeters <= 0.f ||
		0u == initialServerTick)
	{
		status = "Encounter prop descriptor is invalid";
		return false;
	}

	vector<ENCOUNTER_PROP_SLOT_STATE> staged;
	staged.reserve(descriptor.Slots.size());

	// 판단 1. 소품 세트의 모든 슬롯에 대해 ID와 정의를 먼저 확인한다. 한 슬롯이 잘못됐을 때 활성 방의 일부만 새 세트로 교체되는 일을 막는다.
	for (const ENCOUNTER_PROP_SLOT_DESCRIPTOR& slot : descriptor.Slots)
	{
		const string& slotId = slot.strSlotId;

		if (slotId.empty() || !std::isfinite(slot.fPositionX) || !std::isfinite(slot.fPositionZ))
		{
			status = "Encounter prop slot identity is invalid";
			return false;
		}

		if ((ranges::find(staged.begin(), staged.end(), slotId, &ENCOUNTER_PROP_SLOT_STATE::strSlotId) != staged.end()))
		{
			status = "Duplicate encounter prop slot: " + slotId;
			return false;
		}

		ENCOUNTER_PROP_SLOT_STATE state{};
		state.strSlotId = slotId;
		state.eState = ENCOUNTER_PROP_STATE::HIDDEN;
		state.iStateVersion = 1u;
		state.iStateStartTick = initialServerTick;
		state.iOccurrenceSequence = 0u;
		state.fPositionX = slot.fPositionX;
		state.fPositionZ = slot.fPositionZ;
		staged.push_back(std::move(state));
	}

	// 복제할 슬롯 순서를 stable ID 오름차순으로 고정한다. 정의의 원래 vector 순서를 실행 식별자로 사용하지 않는다.
	std::ranges::sort(staged, {}, &ENCOUNTER_PROP_SLOT_STATE::strSlotId);

	m_Descriptor = descriptor;
	m_Slots = std::move(staged);
	m_iEncounterEpoch = 1u;
	m_iOccurrenceSequence = 0u;
	m_bInitialized = true;
	status = "Encounter prop runtime initialized";

	return true;
}

NS_END
