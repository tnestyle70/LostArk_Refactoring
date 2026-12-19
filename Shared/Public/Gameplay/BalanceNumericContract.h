#pragma once

#include "Shared_Defines.h"
#include "GameplayDataRevision.h"

#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#endif

NS_BEGIN(LostArk::Shared)

// JSON/Numeric의 double에도 정수 그대로 왕복하는 보스 HP 상한이다. 플레이어 HP는 U32 계약을 유지한다.
inline constexpr uint64_t MAX_BOSS_HP = 9007199254740991ULL;

// Server의 HP 재비례와 분할 피해가 호출한다. 곱을 128bit로 유지해 63억*63억에서도 손실 없이 나눈다.
// 분모0은0, U64 결과 초과는 포화한다. roundNearest는 HP migration의 기존 반올림 정책이다.
// 주요 호출 · CBossCombatRuntime::Apply_PlayerHit(BossCombatRuntime.cpp), CGameRoom::Commit_NumericBalance(GameRoom.cpp)
inline uint64_t Scale_HealthValue(
	const uint64_t value,
	const uint64_t numerator,
	const uint64_t denominator,
	const bool roundNearest = false) noexcept
{
	if (!denominator)
	{
		return 0u;
	}
	uint64_t quotient = 0u, remainder = 0u;
#if defined(_MSC_VER) && defined(_M_X64)
	uint64_t high = 0u;
	const uint64_t low = _umul128(value, numerator, &high);
	if (high >= denominator)
	{
		return (numeric_limits<uint64_t>::max)();
	}
	quotient = _udiv128(high, low, denominator, &remainder);
#elif defined(__SIZEOF_INT128__)
	const unsigned __int128 product = static_cast<unsigned __int128>(value) * numerator;
	const unsigned __int128 result = product / denominator;
	if (result > (numeric_limits<uint64_t>::max)())
	{
		return (numeric_limits<uint64_t>::max)();
	}
	quotient = static_cast<uint64_t>(result);
	remainder = static_cast<uint64_t>(product % denominator);
#else
#error HP arithmetic requires a compiler with exact 128-bit multiply/divide support.
#endif
	// 판단 1. 반올림 옵션이 켜지고 나머지가 절반 이상일 때만 몫을 올린다. 이미 최댓값인 몫을 다시 더해 0으로 감기지 않게 한다.
	if (roundNearest && remainder >= denominator - remainder && quotient != (numeric_limits<uint64_t>::max)())
	{
		++quotient;
	}
	return quotient;
}

class CPacketReader;
class CPacketWriter;

// 패킷의 목록과 문자열 크기를 제한한다. 실제 카탈로그 존재·수치 범위·권한 검사는 Server가 수행한다.
inline constexpr size_t MAX_BALANCE_CHANGES = 128u;
inline constexpr size_t MAX_BALANCE_PAGE_ENTRIES = 64u;
inline constexpr uint32_t MAX_BALANCE_PAGES = 512u;
inline constexpr size_t MAX_BALANCE_ID_BYTES = 128u;
inline constexpr size_t MAX_BALANCE_FIELD_BYTES = 64u;
inline constexpr size_t MAX_BALANCE_REASON_BYTES = 512u;

// Server 수치 store가 key의 첫 요소로 쓰는 분류다. codec는 END 미만만 확인하며 해당 Catalog/필드의 존재는 store가 검사한다.
enum class BALANCE_DOMAIN : uint8_t
{
	PLAYER,
	SKILL,
	DAMAGE,
	BOSS,
	MADNESS,
	STAGGER,
	PATTERN_DAMAGE,
	END
};
// Server의 적용 판정을 Client 요청 결과 큐로 전달한다. APPLIED의 세대는 Client가 다음 전체 페이지 조회를 시작하는 기준이다.
enum class BALANCE_APPLY_RESULT : uint8_t
{
	APPLIED,
	STALE_REVISION,
	INVALID_CHANGE,
	BUSY,
	SAVE_FAILED,
	INVALID_SESSION,
	END
};

// 페이지 조회에 담는 현재 수치다. 식별자는 domain + id + field 조합이며 vector 위치는 저장 ID가 아니다.
// 주요 사용처 · Client::CCombatHUDViewModel::Apply_ServerNumericSnapshot(CombatHUDViewModel.cpp), CNetworkManager::Copy_BalanceSnapshot(NetworkManager_DevTool.cpp)
struct BALANCE_NUMERIC_ENTRY
{
	BALANCE_DOMAIN eDomain = BALANCE_DOMAIN::PLAYER;
	string strId, strField;
	double fValue = 0.0;
	bool isIntegral = true;
};

// 편집 전 값과 요청 값을 함께 보내 낡은 draft가 현재 수치를 덮어쓰지 않도록 한다.
// 주요 사용처 · CGameplayCatalog::Load_NumericBalancePatch(GameplayCatalog.cpp), CGameplayCatalog::Load_NumericBalanceValues(GameplayCatalog.cpp)
struct BALANCE_NUMERIC_CHANGE
{
	BALANCE_DOMAIN eDomain = BALANCE_DOMAIN::PLAYER;
	string strId, strField;
	double fBefore = 0.0, fValue = 0.0;
};

// Client의 Send_BalanceQueryPage가 한 페이지씩 요청한다. 번호는 0이 아니어야 하고 페이지 index는 0부터 시작한다.
// 송신 CNetworkManager::Send_BalanceQueryPage(NetworkManager_DevTool.cpp)
struct C2S_BALANCE_QUERY
{
	uint32_t iRequestSequence = 0u, iPageIndex = 0u;
};

// Server BuildSnapshot이 만드는 단일 페이지다. Client는 요청 번호·다음 페이지·세대 일치를 확인한 뒤 전체 목록을 모아 교체한다.
// codec의 key 중복 검사는 이 페이지 안에 한정되며 여러 페이지 사이 중복은 Receive_BalanceSnapshot이 거부한다.
// 송신 CGameData_Manager::Process_NumericBalanceEvent(GameData_Manager_Balance.cpp) / 수신 CNetworkManager::Handle_BalanceSnapshot(NetworkManager_DevTool.cpp)
struct S2C_BALANCE_SNAPSHOT
{
	uint32_t iRequestSequence = 0u;
	GameplayDataRevision NumericRevision{};
	uint32_t iPageIndex = 0u, iPageCount = 0u;
	vector<BALANCE_NUMERIC_ENTRY> Entries;
};

// Server는 BaseNumericRevision과 현재 세대를 대조한다. 이 패킷 타입 자체가 적용/저장을 수행하지는 않는다.
// 송신 CNetworkManager::Send_BalancePatch(NetworkManager_DevTool.cpp)
struct C2S_BALANCE_PATCH
{
	uint32_t iRequestSequence = 0u;
	GameplayDataRevision BaseNumericRevision{};
	vector<BALANCE_NUMERIC_CHANGE> Changes;
};

// Server Send_NumericBalanceResult가 요청 응답 또는 적용 알림을 보낸다. reason은 표시/진단 문자열이며 수치 저장 결과 자체는 eResult와 세대로 판단한다.
// 송신 CGameData_Manager::Send_NumericBalanceResult(GameData_Manager_Balance.cpp) / 수신 CNetworkManager::Handle_BalanceResult(NetworkManager_DevTool.cpp)
struct S2C_BALANCE_RESULT
{
	// 0은 특정 요청의 응답이 아닌 프로세스 전체 적용 세대 알림이며 APPLIED에서만 허용한다.
	uint32_t iRequestSequence = 0u;
	BALANCE_APPLY_RESULT eResult = BALANCE_APPLY_RESULT::INVALID_CHANGE;
	GameplayDataRevision ActiveNumericRevision{};
	string strReason;
};

// codec는 길이·형식·유한 수치·목록 중복을 검사한다. Read 실패는 출력 메시지를 보존한다.
// reader 위치나 writer 버퍼까지 rollback하지는 않으므로 실패한 패킷 후보는 호출자가 폐기해야 한다.
// 이 계층에는 연결·store·공유 잠금 상태가 없다. 호출자는 메시지와 reader/writer를 호출 동안 유효하게 유지하고 동시 변경을 막는다.
// 남은 payload가 0인지 여부는 Client/Server의 패킷 분배기가 별도로 검사한다. 할당 예외를 bool false로 바꾸는 함수는 아니다.
bool Write_Message(CPacketWriter&, const C2S_BALANCE_QUERY&);
bool Read_Message(CPacketReader&, C2S_BALANCE_QUERY&);
bool Write_Message(CPacketWriter&, const S2C_BALANCE_SNAPSHOT&);
bool Read_Message(CPacketReader&, S2C_BALANCE_SNAPSHOT&);
bool Write_Message(CPacketWriter&, const C2S_BALANCE_PATCH&);
bool Read_Message(CPacketReader&, C2S_BALANCE_PATCH&);
bool Write_Message(CPacketWriter&, const S2C_BALANCE_RESULT&);
bool Read_Message(CPacketReader&, S2C_BALANCE_RESULT&);
NS_END
