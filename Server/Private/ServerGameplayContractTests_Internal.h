#pragma once

#include "Server_Defines.h"
#include <WinSock2.h>
#include "Network/NetworkIds.h"
#include "Network/PacketFrame.h"

NS_BEGIN(LostArk::Server)

class CGameplayCatalog;
class CSpawnGroupBootstrap;
NS_END

NS_BEGIN(ServerGameplayContractDetail)

// 서버 계약 검사에서 개별 검사의 성공·실패를 모은다. 선택 실행 옵션을 함께 보관해 같은 실행 안에서 결과를 집계한다.
// 검사 사용처 · CServerGameplayContractRunner::Run_BattleItemsOnly(ServerGameplayContractTests_BattleItems.cpp), CServerGameplayContractRunner::Run_CharacterStateOnly(ServerGameplayContractTests_BattleItems.cpp)
struct TESTS
{
	// 검사 호출 · CServerGameplayContractRunner::Run_BattleItemsOnly(ServerGameplayContractTests_BattleItems.cpp), CServerGameplayContractRunner::Run_CharacterStateOnly(ServerGameplayContractTests_BattleItems.cpp)
	void Require(const bool condition, const char* name)
	{
		// 지면 대상만 실행하는 모드에서는 일반 Require 결과를 집계하지 않는다.
		// Require_GroundTarget은 이 분기를 거치지 않고 같은 실패 집계기에 전달한다.
		if (groundTargetOnly)
		{
			return;
		}
		Record(condition, name);
	}

	// 검사 호출 · CServerGameplayContractRunner::Run_GroundTarget(ServerGameplayContractTests_GroundTarget.cpp), CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp)
	void Require_GroundTarget(const bool condition, const char* name)
	{
		Record(condition, name);
	}

	// 검사 호출 · ServerGameplayContractDetail::TESTS::Require, ServerGameplayContractDetail::TESTS::Require_GroundTarget
	void Record(const bool condition, const char* name)
	{
		std::cout << (condition ? "[PASS] " : "[FAILURE] ") << name << '\n';
		if (!condition)
		{
			++failures;
		}
	}

	int failures = 0;
	bool groundTargetOnly = false;

public:
	// 선택 검사 여부를 저장해 이후 같은 실행에서 누적하는 결과의 문맥을 유지한다.
	explicit TESTS(const bool groundTargetOnly = false) : groundTargetOnly(groundTargetOnly)
	{
	}
};

// 계약 검사 전용 worker가 실행할 함수 포인터와 전달할 문맥을 한 쌍으로 받는다. worker가 끝날 때까지 원래 문맥이 유효해야 한다.
struct CONTRACT_STACK_WORK final
{
	void (*pFunction)(void*) = nullptr;
	void* pContext = nullptr;
};

unsigned __stdcall Run_ContractStackWork(void* opaque) noexcept;

bool Run_WithReservedWorkerStack(void (*function)(void*), void* context, const unsigned stackReserve);

bool Run_WithContractWorkerStack(void (*function)(void*), void* context);

bool Run_WithProductionServerStack(void (*function)(void*), void* context);

constexpr uint32_t VALID_VALTAN_TIMELINE_ROW_COUNT = 3u;
enum class TEST_TIMELINE_VARIANT : uint8_t
{
	VALID,
	MISSING_ROW,
	MISSING_ACTION,
	OVERSIZED_ACTION_INDEX,
	COMMAND_HASH_MISMATCH,
	COMMAND_HASH_COLLISION
};

uint32_t Calculate_TestTimelineCommandId(const std::string_view rowId);

uint32_t Count_TestTimelineRows(const TEST_TIMELINE_VARIANT variant);

void Write_TestValtanTimelineRows(std::ofstream& bootstrap, const TEST_TIMELINE_VARIANT variant);

void Write_ValidValtanTimelineRows(std::ofstream& bootstrap);

// 계약 검사에서 받은 패킷 종류와 본문 바이트의 복사본을 보유한다. 나중에 해당 메시지 형식으로 읽어 예상값과 대조한다.
struct RECEIVED_TEST_FRAME final
{
	LostArk::Shared::PACKET_TYPE packetType = LostArk::Shared::PACKET_TYPE::INVALID;
	std::vector<uint8_t> payload;
};

void Close_TestSocket(SOCKET& socket);

void Abort_TestSocket(SOCKET& socket);

bool Create_LoopbackSocketPair(SOCKET& outSessionSocket, SOCKET& outPeerSocket);

bool Receive_Exact(const SOCKET socket, std::span<uint8_t> bytes);

bool Receive_TestFrame(const SOCKET socket, RECEIVED_TEST_FRAME& outFrame);

// 비동기 검사에서 predicate가 참이 될 때까지 timeout 범위 안에서 기다린다.
template <typename Predicate, typename... Args>
bool Wait_Until(const std::chrono::milliseconds timeout, Predicate&& predicate, const Args&... args)
{
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	do
	{
		if (predicate(args...))
		{
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	} while (std::chrono::steady_clock::now() < deadline);
	return predicate(args...);
}

bool Replace_FirstSpawnAnchorField(
	std::string& bootstrapText, const size_t fieldIndex, const std::string_view replacement);

bool Reject_CorruptSpawnAnchorReloadTransactionally(LostArk::Server::CSpawnGroupBootstrap& bootstrap);

void Run_KoukuObjectOverlapContracts(TESTS& tests, const LostArk::Server::CGameplayCatalog& catalog);

void Run_KoukuObjectContactContracts(TESTS& tests, const LostArk::Server::CGameplayCatalog& catalog);

void Run_KoukuWorldPlacementContracts(TESTS& tests, const LostArk::Server::CGameplayCatalog& catalog);

void Run_KoukuBoneContactContracts(TESTS& tests, const LostArk::Server::CGameplayCatalog& catalog);

/* KoukuSaydon Logic runtime: synthetic windows judged on a fixed clock so
	the verdict rules never depend on which pattern the composition authors.
	A function of its own keeps these rooms and players off the contract
	frame, which already sits close to the 1 MiB production stack. */
void Run_KoukuFearAndCounterContracts(TESTS& tests, const LostArk::Server::CGameplayCatalog& catalog);

void Run_KoukuSaydonLogicRuntimeContracts(TESTS& tests, const LostArk::Server::CGameplayCatalog& catalog);

void Run_PlayerBossHealthBarDamageContracts(TESTS& tests, const LostArk::Server::CGameplayCatalog& catalog);

// 검사 사용처 · CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp)
struct CONTRACT_TEST_RUN_CONTEXT final
{
	bool dimensionMasterGroundTargetOnly = false;
	bool debugTeleportOnly = false;
	bool koukuBundlesOnly = false;
	bool worldPlaybackOnly = false;
	int result = 1;
};

NS_END
using namespace ServerGameplayContractDetail;
