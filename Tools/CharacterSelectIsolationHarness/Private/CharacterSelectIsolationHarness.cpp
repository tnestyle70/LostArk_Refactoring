#include "Network/PacketFrame.h"
#include "../../Build/Tool_Defines.h"
#include "Network/PacketMessages.h"
#include "Network/PacketReader.h"
#include "Network/PacketStreamParser.h"
#include "Network/PacketWriter.h"
#include <WinSock2.h>
#include <WS2tcpip.h>

int Run_ClientPresentationPrimitiveContractTests();

NS_BEGIN(CharacterSelectIsolationHarnessDetail)
using namespace LostArk::Shared;

constexpr string_view CHARACTER_SELECT_MONSTER_GROUP = "spawn.character-select.monster";
constexpr SKILL_ID CHARACTER_SELECT_DAMAGE_PROBE_SKILL_ID = 34110u;
constexpr float DAMAGE_PROBE_HIT_REACH_METERS = 3.f;

// CharacterSelectIsolationHarness.cpp의 Parse_Options에서 iBernPartySize·iPort 필드에 값을 기록한다.
// CharacterSelectIsolationHarness.cpp의 main에서 iBernPartySize 값을 읽는다.
// 검사 코드의 main에서 같은 값으로 묶이는 strHost, iPort, iTimeoutMilliseconds를 이 형식으로 전달한다.
struct HARNESS_OPTIONS final
{
	string strHost = "127.0.0.1";
	uint16_t iPort = 7777u;
	uint32_t iTimeoutMilliseconds = 4000u;
	uint32_t iBernPartySize = 0u;
	uint32_t iKoukuSourceRevision = 0u;
	bool isKoukuParty = false;
	bool isG02IdentityFast = false;
	bool isPresentationContractOnly = false;
	bool isWorldEntry = false;
};

// 자기 엔티티가 포함된 같은 스냅샷의 좌표(m)와 MOVE 처리 순번을 함께 보관한다.
struct WORLD_POSITION_SAMPLE
{
	uint32_t tick = 0u;
	uint32_t moveSequence = 0u;
	float x = 0.f;
	float y = 0.f;
	float z = 0.f;
};

// 호출 위치 · Parse_Options.
// 정수 옵션의 문자열 전체가 uint32_t 범위의 십진수인지 검사하고 성공한 경우에만 value에 기록한다.
static bool Parse_Unsigned(const string_view text, uint32_t& value)
{
	uint32_t parsed = 0;
	const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);

	if (result.ec != errc{} || result.ptr != text.data() + text.size())
	{
		return false;
	}

	value = parsed;

	return true;
}

// 호출 위치 · main.
// main에서 받은 인수로 접속 주소·포트·밀리초 제한과 테스트 모드를 정한다. 알 수 없는 옵션이나 잘못된 조합은 원인을 error로 돌려준다.
static bool Parse_Options(const int argumentCount, char** arguments, HARNESS_OPTIONS& options, string& error)
{
	bool hasHost = false;
	bool hasPort = false;
	bool hasTimeout = false;
	bool hasG02IdentityFast = false;
	bool hasBernPartySize = false;
	bool hasPartyTarget = false;
	bool hasPresentationContractOnly = false;

	for (int index = 1; index < argumentCount; ++index)
	{
		const string_view argument(arguments[index]);

		// 판단 1. 접속 IP는 값이 뒤따르고 앞서 지정하지 않은 경우에만 받아들인다. 실행 중 사용할 endpoint가 인자 순서에 따라 모호해지지 않게 한다.
		if ("--host" == argument && !hasHost && index + 1 < argumentCount)
		{
			options.strHost = arguments[++index];
			hasHost = true;
			continue;
		}

		// 판단 2. 포트 옵션은 값이 따라오는 첫 지정에서만 읽는다. 0 또는 65535 초과를 거절해 접속할 수 없는 TCP 포트로 검사를 시작하지 않는다.
		if ("--port" == argument && !hasPort && index + 1 < argumentCount)
		{
			uint32_t port = 0;

			if (!Parse_Unsigned(arguments[++index], port) || 0u == port || port > 65535u)
			{
				error = "--port must be an integer from 1 to 65535";
				return false;
			}

			options.iPort = static_cast<uint16_t>(port);
			hasPort = true;
			continue;
		}

		// 판단 3. 제한 시간은 밀리초로 읽고 1000~4000 범위 안에서만 받는다. 고장 난 상대를 정상 대기로 오인하거나 시험이 끝없이 기다리지 않게 한다.
		if ("--timeout-ms" == argument && !hasTimeout && index + 1 < argumentCount)
		{
			uint32_t timeout = 0;

			if (!Parse_Unsigned(arguments[++index], timeout) || timeout < 1000u || timeout > 4000u)
			{
				error = "--timeout-ms must be an integer from 1000 to 4000";
				return false;
			}

			options.iTimeoutMilliseconds = timeout;
			hasTimeout = true;
			continue;
		}

		if ("--g02-identity-fast" == argument && !hasG02IdentityFast)
		{
			options.isG02IdentityFast = true;
			hasG02IdentityFast = true;
			continue;
		}

		if ("--world-entry" == argument && !options.isWorldEntry)
		{
			options.isWorldEntry = true;
			continue;
		}

		// 판단 4. 베른 파티 인원은 하네스가 실제 준비할 수 있는 인원 구성만 허용한다. 잘못된 수로 참가 세션을 일부만 만들어 시험하지 않는다.
		if ("--bern-party-size" == argument && !hasBernPartySize && index + 1 < argumentCount)
		{
			uint32_t partySize = 0u;

			if (!Parse_Unsigned(arguments[++index], partySize) || (partySize != 2u && partySize != 4u))
			{
				error = "--bern-party-size must be 2 or 4";
				return false;
			}

			options.iBernPartySize = partySize;
			hasBernPartySize = true;
			continue;
		}

		if ("--kouku-source-revision" == argument && options.iKoukuSourceRevision == 0u && index + 1 < argumentCount)
		{
			if (!Parse_Unsigned(arguments[++index], options.iKoukuSourceRevision) || options.iKoukuSourceRevision == 0u)
			{
				error = "--kouku-source-revision requires the positive published Product revision";
				return false;
			}

			continue;
		}

		// 판단 5. 파티 목적지를 발탄·쿠크 중 하나로 정해 뒤의 방 전환 검사가 같은 월드를 기다리게 한다. 알 수 없는 인자는 기본 월드로 보내지 않는다.
		if ("--party-target" == argument && !hasPartyTarget && index + 1 < argumentCount)
		{
			const string_view target(arguments[++index]);

			if (target != "valtan" && target != "koukusaydon")
			{
				error = "--party-target must be valtan or koukusaydon";
				return false;
			}

			options.isKoukuParty = target == "koukusaydon";
			hasPartyTarget = true;
			continue;
		}

		if ("--presentation-contract-only" == argument && !hasPresentationContractOnly)
		{
			options.isPresentationContractOnly = true;
			hasPresentationContractOnly = true;
			continue;
		}

		error = "Usage: CharacterSelectIsolationHarness [--host IPv4] "
				"[--port 1..65535] [--timeout-ms 1000..4000] "
				"[--world-entry | --g02-identity-fast | --bern-party-size 2|4 | "
				"--presentation-contract-only] [--party-target valtan|koukusaydon]";
		return false;
	}

	if (hasPartyTarget && (!hasBernPartySize || (options.isKoukuParty && options.iBernPartySize != 4u)))
	{
		error = "--party-target requires a party scenario; koukusaydon requires four sessions";
		return false;
	}

	if (options.isKoukuParty && options.iTimeoutMilliseconds != 4000u)
	{
		error = "KoukuSaydon requires --timeout-ms 4000 for published pattern timing";
		return false;
	}

	if (options.isKoukuParty != (options.iKoukuSourceRevision != 0u))
	{
		error = "KoukuSaydon needs --kouku-source-revision from the isolated published bootstrap";
		return false;
	}

	if (options.isWorldEntry && (hasG02IdentityFast || hasBernPartySize || hasPresentationContractOnly))
	{
		error = "--world-entry cannot be combined with another scenario";
		return false;
	}

	if (hasG02IdentityFast && hasBernPartySize)
	{
		error = "--g02-identity-fast and --bern-party-size cannot be combined";
		return false;
	}

	if (hasPresentationContractOnly && (hasHost || hasPort || hasTimeout || hasG02IdentityFast || hasBernPartySize))
	{
		error = "--presentation-contract-only cannot be combined with a network scenario";
		return false;
	}

	IN_ADDR address{};

	if (options.strHost.empty() || 1 != ::InetPtonA(AF_INET, options.strHost.c_str(), &address))
	{
		error = "--host must be one IPv4 address";
		return false;
	}

	return true;
}

class CWinsockScope final
{
public:
	// 호출 위치 · main.
	// main이 테스트 소켓을 열기 전에 Winsock 2.2 초기화와 버전 확인까지 성공했는지 검사한다.
	bool Is_Ready() const
	{
		return m_isReady;
	}

private:
	bool m_isReady = false;

public:
	// main에서 네트워크 검사를 시작하기 전에 프로세스의 Winsock 2.2 사용을 요청하고 협상 버전을 검사한다.
	CWinsockScope()
	{
		WSADATA data{};

		if (0 != ::WSAStartup(MAKEWORD(2, 2), &data))
		{
			return;
		}

		m_isReady = data.wVersion == MAKEWORD(2, 2);

		if (!m_isReady)
		{
			// 시작에 성공했다면 협상 버전이 달라도 획득한 Winsock 참조를 돌려줘야 한다.
			::WSACleanup();
		}
	}
	// main의 네트워크 검사 블록을 떠날 때 획득한 Winsock 참조에 대해 WSACleanup을 한 번 수행한다.
	~CWinsockScope()
	{
		if (m_isReady)
		{
			::WSACleanup();
		}
	}
};

class CTestClient final
{
public:
	// 복사 대입을 금지해 기존 연결의 소유권이 다른 CTestClient의 소켓으로 덮이지 않게 한다.
	CTestClient& operator=(const CTestClient&) = delete;

	// 호출 위치 · Connect_Client.
	// options의 IPv4 주소·포트에 TCP로 접속하고 worldId와 characterClass를 입장 패킷에 싣는다. true는 전송 완료이며 서버 승인은 Poll에서 별도로 확인한다.
	bool Connect_AndEnter(
		const HARNESS_OPTIONS& options, const WORLD_ID worldId, const CHARACTER_CLASS_ID characterClass, string& error)
	{
		Close();
		m_eExpectedWorld = worldId;
		m_hSocket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

		if (INVALID_SOCKET == m_hSocket)
		{
			return Set_SocketError("socket", error);
		}

		const DWORD socketTimeout = 2000u;
		::setsockopt(
			m_hSocket,
			SOL_SOCKET,
			SO_SNDTIMEO,
			reinterpret_cast<const char*>(&socketTimeout),
			static_cast<int>(sizeof(socketTimeout)));
		::setsockopt(
			m_hSocket,
			SOL_SOCKET,
			SO_RCVTIMEO,
			reinterpret_cast<const char*>(&socketTimeout),
			static_cast<int>(sizeof(socketTimeout)));

		sockaddr_in address{};
		address.sin_family = AF_INET;
		address.sin_port = ::htons(options.iPort);

		// 판단 1. 명시한 서버 주소가 IPv4로 해석되지 않으면 접속할 상대가 확정되지 않았다. 잘못된 주소를 임의의 서버로 대체하지 않는다.
		if (1 != ::InetPtonA(AF_INET, options.strHost.c_str(), &address.sin_addr))
		{
			error = m_strLabel + ": invalid IPv4 address";
			Close();
			return false;
		}

		if (SOCKET_ERROR ==
			::connect(m_hSocket, reinterpret_cast<const sockaddr*>(&address), static_cast<int>(sizeof(address))))
		{
			return Set_SocketError("connect", error);
		}

		C2S_ENTER_WORLD enter{};
		enter.iProtocolVersion = NETWORK_PROTOCOL_VERSION;
		enter.eWorldId = worldId;
		enter.eCharacterClass = characterClass;
		enter.strNickName = m_strLabel;

		if (!Send_Message(PACKET_TYPE::C2S_ENTER_WORLD, enter, error))
		{
			Close();
			return false;
		}

		return true;
	}

	// 호출 위치 · Run_CharacterSelectIsolation, Run_KoukuCombatAndExit.
	// 배치·그룹의 stable placementId로 서버에 월드 개체 생성을 요청한다. 실제 생성 여부는 이후 응답·스냅샷으로 판정한다.
	bool Send_SpawnRequest(const string_view placementId, string& error)
	{
		C2S_SPAWN_WORLD_ENTITY request{};
		request.strPlacementId = placementId;

		return Send_Message(PACKET_TYPE::C2S_SPAWN_WORLD_ENTITY, request, error);
	}

	// 호출 위치 · Run_CharacterSelectIsolation, Run_KoukuCombatAndExit.
	// clientSequence로 식별한 입력에 스킬 ID와 XZ 조준 방향을 실어 전송한다. 피해·행동 발생은 수신한 서버 상태로 검증한다.
	bool Send_UseSkill(
		const uint32_t clientSequence, const SKILL_ID skillId, const float aimX, const float aimZ, string& error)
	{
		C2S_USE_SKILL request{};
		request.iClientSequence = clientSequence;
		request.iSkillId = skillId;
		request.fAimX = aimX;
		request.fAimZ = aimZ;

		return Send_Message(PACKET_TYPE::C2S_USE_SKILL, request, error);
	}

	// 대표 호출 위치 · Run_CharacterSelectIsolation, Run_BernToValtanTransferProof, Run_KoukuCombatAndExit.
	// 클라이언트 입력 순번과 월드 XZ 목적지를 보내고 송신 결과를 반환한다. 이동 완료는 후속 스냅샷 위치로 확인한다.
	bool Send_Move(const uint32_t clientSequence, const float goalX, const float goalZ, string& error)
	{
		C2S_MOVE request{};
		request.iClientSequence = clientSequence;
		request.fGoalX = goalX;
		request.fGoalZ = goalZ;

		return Send_Message(PACKET_TYPE::C2S_MOVE, request, error);
	}

	// 호출 위치 · Run_BernToValtanTransferProof, Run_BernPartyTransferProof.
	// requestSequence와 NPC 배치 ID를 서버에 보내 현재 상호작용을 확정한다. 이후 월드 승인 메시지를 별도로 기다린다.
	bool Send_ConfirmNpcEntry(const uint32_t requestSequence, const string_view npcPlacementId, string& error)
	{
		C2S_CONFIRM_NPC_ENTRY request{};
		request.iRequestSequence = requestSequence;
		request.strNpcPlacementId = string(npcPlacementId);

		return Send_Message(PACKET_TYPE::C2S_CONFIRM_NPC_ENTRY, request, error);
	}

	// 호출 위치 · Enter_KoukuParty, Run_KoukuCombatAndExit.
	// 입장·퇴장 투표를 보내기 전에 허용할 목적 월드를 기록한다. Handle_Frame이 다음 입장 승인의 목적지를 대조한다.
	void Expect_Transfer(const WORLD_ID world)
	{
		m_ePendingTransfer = world;
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 승인된 gameplay revision과 인수의 source revision을 쿠크 1관문 패턴 6 선택 재생 요청에 넣어 서버에 제출한다.
	bool Send_KoukuDamagePattern(const uint32_t sourceRevision, string& error)
	{
		C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request{};
		request.iRequestSequence = 25u;
		request.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
		request.Scope.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
		request.Scope.strEncounterId = "ENCOUNTER_KOUKUSAYDON_G1";
		request.Scope.strGateId = "GATE1";
		request.Scope.strBossPlacementId = "boss.koukusaydon.g1.saydon";
		request.Scope.strBossArchetypeId = "BOSS_KOUKUSAYDON_G1_SAYDON";
		request.Scope.ExpectedGameplayRevision = m_EnterAccepted.ActiveGameplayRevision;
		request.Scope.iExpectedSourceRevision = sourceRevision;
		request.strPatternId = "KOUKUSAYDON_G1_PATTERN_6";

		return Send_Message(PACKET_TYPE::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST, request, error);
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 쿠크 패턴 검증이 Handle_Frame에 보관된 최근 audition 결과의 승인·거부 상태를 읽도록 한다.
	const S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& Get_PatternResult() const
	{
		return m_PatternResult;
	}
	// 호출 위치 · Enter_KoukuParty.
	// 파티장이 상호작용한 NPC 배치 ID로 쿠크 레이드 입장 투표를 제안한다. 다른 멤버는 서버가 발급한 제안 ID를 사용한다.
	bool Send_KoukuEntry(const string_view npc, string& error)
	{
		C2S_RAID_ENTRY_PROPOSE request{};
		request.iRequestSequence = 10u;
		request.strNpcPlacementId = npc;
		request.eTarget = RAID_ENTRY_TARGET::KOUKUSAYDON;

		return Send_Message(PACKET_TYPE::C2S_RAID_ENTRY_PROPOSE, request, error);
	}
	// 호출 위치 · Enter_KoukuParty.
	// 서버의 레이드 입장 프롬프트에서 읽은 proposal ID로 해당 파티원이 찬성 응답을 보낸다.
	bool Accept_RaidEntry(const uint32_t proposal, string& error)
	{
		C2S_RAID_ENTRY_RESPOND request{};
		request.iRequestSequence = 11u;
		request.iProposalId = proposal;
		request.bAccepted = true;

		return Send_Message(PACKET_TYPE::C2S_RAID_ENTRY_RESPOND, request, error);
	}
	// 호출 위치 · Enter_KoukuParty.
	// Enter_KoukuParty가 서버 프롬프트의 제안 ID·목적지·제안자를 서로 대조할 수 있도록 최근 수신값을 빌려준다.
	const S2C_RAID_ENTRY_PROMPT& Get_RaidPrompt() const
	{
		return m_RaidPrompt;
	}
	// 호출 위치 · Enter_KoukuParty.
	// Enter_KoukuParty가 서버가 확정한 입장 투표의 종료 상태와 결과를 읽는다.
	const S2C_RAID_ENTRY_VOTE& Get_RaidVote() const
	{
		return m_RaidVote;
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 쿠크 퇴장 검사가 최근 수신한 관문 진행 투표에서 제안 ID·상태·결과를 확인한다.
	const S2C_GATE_PROGRESS_STATE& Get_GateVote() const
	{
		return m_GateVote;
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 쿠크 아레나의 현재 파티에 EXIT 종류의 관문 진행 투표를 제안하고 패킷 송신 결과를 반환한다.
	bool Send_ExitVote(string& error)
	{
		C2S_GATE_PROGRESS_PROPOSE request{};
		request.iRequestSequence = 30u;
		request.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
		request.eKind = GATE_PROGRESS_KIND::EXIT;

		return Send_Message(PACKET_TYPE::C2S_GATE_PROGRESS_PROPOSE, request, error);
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 서버에서 받은 관문 진행 proposal ID로 퇴장 찬성을 보낸다. 이동 결과는 다음 월드 승인으로 확인한다.
	bool Accept_ExitVote(const uint32_t proposal, string& error)
	{
		C2S_GATE_PROGRESS_RESPOND request{};
		request.iRequestSequence = 31u;
		request.iProposalId = proposal;
		request.bAccepted = true;

		return Send_Message(PACKET_TYPE::C2S_GATE_PROGRESS_RESPOND, request, error);
	}
	// 서로 겹치지 않는 시험 위치도 Server의 navigation·높이·충돌 승인을 거침.
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 검증에 사용할 파티원의 memberIndex로 서로 다른 테스트 위치를 계산해 쿠크 아레나 서버에 디버그 이동을 요청한다.
	bool Send_DebugPosition(const size_t memberIndex, string& error)
	{
		C2S_DEBUG_TELEPORT_TO_POSITION request{};
		request.iRequestSequence = 20u;
		request.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
		request.fPositionX = -5.f + 2.f * static_cast<float>(memberIndex);
		request.fPositionY = 1.3f;
		request.fPositionZ = 730.f;

		return Send_Message(PACKET_TYPE::C2S_DEBUG_TELEPORT_TO_POSITION, request, error);
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 전투 검증이 디버그 이동 요청의 서버 처리 결과를 확인하도록 가장 최근 응답을 빌려준다.
	const S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& Get_DebugPositionResult() const
	{
		return m_DebugPositionResult;
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 서버 스폰 메시지에서 수집한 배치 ID로 네트워크 엔티티를 찾는다. 아직 관측되지 않았으면 INVALID_NET_ENTITY_ID를 반환한다.
	NET_ENTITY_ID Get_PlacementEntity(const string_view placement) const
	{
		const auto found = m_WorldEntityIdByPlacement.find(string(placement));

		return found == m_WorldEntityIdByPlacement.end() ? INVALID_NET_ENTITY_ID : found->second;
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 스냅샷에 기록된 엔티티의 HP를 읽는다. 이 클라이언트의 관측표에 없는 엔티티에는 0을 반환한다.
	uint32_t Get_EntityHp(const NET_ENTITY_ID entity) const
	{
		const auto found = m_EntityHp.find(entity);

		return found == m_EntityHp.end() ? 0u : found->second;
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 이 테스트 클라이언트가 가해자로 기록된 피해 이벤트에 target이 포함됐는지 확인한다.
	bool Has_OwnDamageTo(const NET_ENTITY_ID target) const
	{
		return m_OwnDamageTargets.contains(target);
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 서버 상태에서 테스트 대상 스킬을 관측했는지 확인한다. 송신 함수의 성공만으로 이 표식이 켜지지 않는다.
	bool Has_ProbeSkill() const
	{
		return m_hasProbeSkill;
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 자신을 대상으로 한 피해 이벤트와 자기 HP 감소를 모두 관측해야 피격 검증을 통과시킨다.
	bool Has_IncomingDamage() const
	{
		return m_hasIncomingDamage && m_hasOwnHpLoss;
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 테스트 동안 자기 캐릭터의 사망 상태가 관측됐는지 조회한다.
	bool Has_Died() const
	{
		return m_hasDied;
	}
	// 호출 위치 · Run_KoukuCombatAndExit.
	// 전투 검증에서 전후 HP를 비교할 수 있도록 서버 상태로부터 저장한 자기 캐릭터의 HP를 읽는다.
	uint32_t Get_OwnHp() const
	{
		return m_iOwnHp;
	}
	// 호출 위치 · Handle_Frame, Run_KoukuCombatAndExit.
	// 서버 입장 승인에 실린 플레이어 ID를 반환한다. 월드 전환 전후 같은 세션의 신원인지 대조할 때 쓴다.
	PLAYER_ID Get_PlayerId() const
	{
		return m_EnterAccepted.iPlayerId;
	}

	// 호출 위치 · Run_BernPartyTransferProof.
	// 요청 순번과 초대할 대상의 서버 엔티티 ID를 파티 초대 패킷에 실어 보낸다.
	bool Send_PartyInvite(const uint32_t requestSequence, const NET_ENTITY_ID targetEntityId, string& error)
	{
		C2S_PARTY_INVITE request{};
		request.iRequestSequence = requestSequence;
		request.iTargetNetEntityId = targetEntityId;

		return Send_Message(PACKET_TYPE::C2S_PARTY_INVITE, request, error);
	}

	// 호출 위치 · Run_BernPartyTransferProof.
	// 초대자의 서버 엔티티 ID를 명시해 그 초대에 수락 응답을 보낸다.
	bool Accept_PartyInvite(const NET_ENTITY_ID inviterEntityId, string& error)
	{
		C2S_PARTY_INVITE_RESPOND response{};
		response.iRequestSequence = 1u;
		response.iFromNetEntityId = inviterEntityId;
		response.bAccepted = true;

		return Send_Message(PACKET_TYPE::C2S_PARTY_INVITE_RESPOND, response, error);
	}

	// 호출 위치 · Run_BernPartyTransferProof.
	// 최근 대기 중인 초대자의 ID를 기대값과 비교해 해당 파티 초대를 수신했는지 확인한다.
	bool Has_PartyInviteFrom(const NET_ENTITY_ID entityId) const
	{
		return entityId == m_iPendingPartyInviter;
	}

	// 호출 위치 · Run_BernPartyTransferProof.
	// 현재 월드에서 서버가 파티 전환 실패 메시지를 보냈는지 조회한다.
	bool Has_PartyTransferFailure() const
	{
		return m_hasPartyTransferFailure;
	}

	// 호출 위치 · Run_BernPartyTransferProof.
	// 기대하는 순서대로 모든 멤버 ID를 대조하고 각 닉네임도 같은 엔티티의 스폰에서 관측한 값과 비교한다.
	bool Has_ExactPartyRoster(const vector<NET_ENTITY_ID>& expected) const
	{
		// 판단 1. 예상 인원과 명단 크기가 맞아야 같은 위치끼리 플레이어 ID를 비교할 수 있다. 누락된 파티원이 있어도 일부만 맞는 경우를 거절한다.
		if (m_PartyRoster.Members.size() != expected.size())
		{
			return false;
		}

		for (size_t index = 0u; index < expected.size(); ++index)
		{
			if (m_PartyRoster.Members[index].iNetEntityId != expected[index] ||
				!Has_ExactSpawnNickname(expected[index], m_PartyRoster.Members[index].strNickname))
			{
				return false;
			}
		}

		return true;
	}

	// 호출 위치 · Pump_Until.
	// Pump_Until에서 대기 없이 읽기 가능 여부를 검사한다. 받은 바이트를 누적해 완성된 프레임만 Handle_Frame에 전달하고 불완전한 프레임은 다음 조회까지 보관한다.
	bool Poll(string& error)
	{
		if (INVALID_SOCKET == m_hSocket)
		{
			error = m_strLabel + ": socket is not open";
			return false;
		}

		fd_set readable{};

		FD_ZERO(&readable);
		FD_SET(m_hSocket, &readable);
		timeval noWait{};
		const int selected = ::select(0, &readable, nullptr, nullptr, &noWait);

		// 판단 1. select 오류는 아직 데이터가 없는 상태와 다르다. 해당 WinSock 오류를 즉시 전해 시간 초과 대기로 진단 원인이 가려지지 않게 한다.
		if (SOCKET_ERROR == selected)
		{
			return Set_SocketError("select", error);
		}

		if (0 == selected)
		{
			return true;
		}

		array<uint8_t, 8192> receiveBuffer{};
		const int received =
			::recv(m_hSocket, reinterpret_cast<char*>(receiveBuffer.data()), static_cast<int>(receiveBuffer.size()), 0);

		if (0 == received)
		{
			error = m_strLabel + ": server closed the connection";
			return false;
		}

		if (SOCKET_ERROR == received)
		{
			return Set_SocketError("recv", error);
		}

		if (!m_StreamParser.Append(span<const uint8_t>(receiveBuffer.data(), static_cast<size_t>(received))))
		{
			error = m_strLabel + ": receive buffer exceeded protocol bound";
			return false;
		}

		for (;;)
		{
			PACKET_FRAME frame{};
			const PACKET_PARSE_RESULT result = m_StreamParser.Try_Pop(frame);

			if (PACKET_PARSE_RESULT::NEED_MORE_DATA == result)
			{
				break;
			}

			if (PACKET_PARSE_RESULT::INVALID_FRAME == result)
			{
				error = m_strLabel + ": received an invalid packet frame";
				return false;
			}

			if (!Handle_Frame(frame, error))
			{
				return false;
			}
		}

		return true;
	}

	// 대표 호출 위치 · ~CTestClient, Connect_AndEnter, Set_SocketError.
	// 열려 있는 TCP 연결을 양방향 종료하고 소켓 핸들을 무효화한다. 재호출은 이미 닫힌 핸들을 건드리지 않는다.
	void Close()
	{
		if (INVALID_SOCKET == m_hSocket)
		{
			return;
		}

		::shutdown(m_hSocket, SD_BOTH);
		::closesocket(m_hSocket);
		m_hSocket = INVALID_SOCKET;
	}

	// 대표 호출 위치 · Has_OwnOnlyPlayerSnapshot, Has_ExactHumanPlayerSnapshot, Run_BernSharedProof.
	// 입장 승인 패킷을 수신하고 거부 패킷이 없을 때만 true로 판정한다.
	bool Is_Accepted() const
	{
		return m_hasEnterAccepted && !m_hasEnterRejected;
	}

	// 대표 호출 위치 · Check_PrivateClient, Run_BernSharedProof, Run_BernToValtanTransferProof.
	// 서버에서 해당 연결의 입장을 거부한 응답을 관측했는지 조회한다.
	bool Is_Rejected() const
	{
		return m_hasEnterRejected;
	}

	// 호출 위치 · Run_BernToValtanTransferProof, Run_KoukuCombatAndExit, Run_BernPartyTransferProof.
	// 입장 요청 시 설정하고 서버 승인으로 갱신하는 기대 월드를 읽는다. 승인 횟수와 함께 전환 완료를 확인한다.
	WORLD_ID Get_CurrentWorld() const
	{
		return m_eExpectedWorld;
	}

	// 호출 위치 · Run_BernToValtanTransferProof, Run_KoukuCombatAndExit, Run_BernPartyTransferProof.
	// 이 연결에서 검증을 통과한 입장 승인 누적 횟수를 돌려줘 전환 뒤 새 승인을 구분한다.
	size_t Get_AcceptanceCount() const
	{
		return m_iAcceptanceCount;
	}

	// 대표 호출 위치 · Has_OwnOnlyPlayerSnapshot, Has_PrivatePlayerLeak, Handle_Frame.
	// 최근 입장 승인에 실린 자기 캐릭터의 네트워크 엔티티 ID를 돌려줘 스폰·스냅샷·전투 이벤트의 대상을 식별한다.
	NET_ENTITY_ID Get_NetEntityId() const
	{
		return m_EnterAccepted.iNetEntityId;
	}

	// 대표 호출 위치 · Has_ExactPartyRoster, Run_CharacterSelectIsolation, Run_BernSharedProof.
	// entityId의 스폰에 실린 표시 닉네임이 expected와 정확히 일치해야 성공한다. 미관측 엔티티는 실패다.
	bool Has_ExactSpawnNickname(const NET_ENTITY_ID entityId, const string_view expected) const
	{
		const auto iter = m_ObservedSpawnedPlayerNicknames.find(entityId);

		return iter != m_ObservedSpawnedPlayerNicknames.end() && string_view(iter->second) == expected;
	}

	// 호출 위치 · Run_CharacterSelectIsolation, Run_BernToValtanTransferProof.
	// 최근 스냅샷에서 저장한 서버 틱을 읽어 세션의 시뮬레이션 진행을 관측한다.
	uint32_t Get_ServerTick() const
	{
		return m_iLastServerTick;
	}

	// 대표 호출 위치 · Run_CharacterSelectIsolation, Run_BernToValtanTransferProof, Run_KoukuCombatAndExit.
	// 최신 서버 상태로부터 기록한 자기 캐릭터의 월드 X 좌표를 이동 검증에 제공한다.
	float Get_OwnPositionX() const
	{
		return m_OwnPosition.x;
	}

	// 대표 호출 위치 · Run_CharacterSelectIsolation, Run_BernToValtanTransferProof, Run_KoukuCombatAndExit.
	// 최신 서버 상태로부터 기록한 자기 캐릭터의 월드 Z 좌표를 이동 검증에 제공한다.
	float Get_OwnPositionZ() const
	{
		return m_OwnPosition.z;
	}

	const WORLD_POSITION_SAMPLE& Get_OwnPosition() const
	{
		return m_OwnPosition;
	}

	// 현재까지 관측한 피해 이벤트 수를 읽어 새 이벤트 발생 또는 격리 대상 방으로의 누출을 확인한다.
	size_t Get_DamageEventCount() const
	{
		return m_iDamageEventCount;
	}

	// 호출 위치 · Run_CharacterSelectIsolation.
	// 이 클라이언트에서 추적한 발신 피해 대상 집합에 지정한 엔티티가 있는지 조회한다.
	bool Has_OutgoingDamageTo(const NET_ENTITY_ID entityId) const
	{
		return m_OutgoingDamageTargetIds.contains(entityId);
	}

	// 호출 위치 · Has_PrivatePlayerLeak, Run_CharacterSelectIsolation, Run_BernToValtanTransferProof.
	// 승인된 연결이 스냅샷을 받고 플레이어 엔티티 집합에 자기 ID 하나만 있는지 검사한다.
	bool Has_OwnOnlyPlayerSnapshot() const
	{
		return Is_Accepted() && m_hasWorldSnapshot && 1u == m_LatestPlayerEntityIds.size() &&
			   m_LatestPlayerEntityIds.contains(Get_NetEntityId());
	}

	// 대표 호출 위치 · Run_BernSharedProof, Run_BernToValtanTransferProof, Run_KoukuCombatAndExit.
	// 승인·스냅샷 수신을 확인한 뒤 사람 플레이어의 ID 집합을 expected와 동일성 비교한다.
	bool Has_ExactHumanPlayerSnapshot(const set<NET_ENTITY_ID>& expected) const
	{
		return Is_Accepted() && m_hasWorldSnapshot && m_LatestHumanPlayerEntityIds == expected;
	}

	// 호출 위치 · Check_PrivateClient.
	// 개인방에서 다른 플레이어의 스폰을 관측했거나 받은 스냅샷에 자기 외의 플레이어가 있는지 검사한다.
	bool Has_PrivatePlayerLeak() const
	{
		for (const NET_ENTITY_ID entityId : m_ObservedSpawnedPlayerEntityIds)
		{
			if (entityId != Get_NetEntityId())
			{
				return true;
			}
		}

		return m_hasWorldSnapshot && !Has_OwnOnlyPlayerSnapshot();
	}

	// 호출 위치 · Run_CharacterSelectIsolation.
	// 현재 클라이언트에 월드 개체 스폰·스냅샷·스폰 응답 또는 피해 이벤트가 관측됐는지 확인한다.
	bool Has_AnyWorldActivity() const
	{
		return !m_ObservedSpawnedWorldEntityIds.empty() || !m_LatestWorldEntityIds.empty() || !m_SpawnResults.empty() ||
			   0u != m_iDamageEventCount;
	}

	// 호출 위치 · Run_CharacterSelectIsolation, Run_KoukuCombatAndExit.
	// 배치 ID에 해당하는 서버 스폰 응답을 찾아 기대 결과 코드와 비교한다. 응답이 없으면 false다.
	bool Has_SpawnResult(const string_view placementId, const WORLD_ENTITY_SPAWN_RESULT expected) const
	{
		const auto iter = m_SpawnResults.find(string(placementId));

		return iter != m_SpawnResults.end() && expected == iter->second;
	}

	// m_LatestWorldEntityIds에 원소가 있으면 true를 반환한다.
	// 호출 위치 · Run_CharacterSelectIsolation.
	// 최근 월드 스냅샷의 엔티티 ID 집합이 비어 있는지 검사한다.
	bool Has_AnyWorldEntity() const
	{
		return !m_LatestWorldEntityIds.empty();
	}

	// 호출 위치 · Run_CharacterSelectIsolation, Run_KoukuCombatAndExit.
	// 특정 서버 엔티티가 최근 월드 스냅샷에 존재하는지 검사한다.
	bool Has_WorldEntity(const NET_ENTITY_ID entityId) const
	{
		return m_LatestWorldEntityIds.contains(entityId);
	}

	// 호출 위치 · Run_CharacterSelectIsolation.
	// 최근 관측한 월드 엔티티 집합에서 첫 ID를 고른다. 비어 있으면 INVALID_NET_ENTITY_ID를 돌려준다.
	NET_ENTITY_ID Get_FirstWorldEntityId() const
	{
		return m_LatestWorldEntityIds.empty() ? INVALID_NET_ENTITY_ID : *m_LatestWorldEntityIds.begin();
	}

	// 호출 위치 · Get_WorldEntityPositionByPlacement, Run_CharacterSelectIsolation, Run_KoukuCombatAndExit.
	// 최근 스냅샷의 entityId로 좌표를 찾아 성공 시 outX와 outZ를 쓴다. 미발견이면 출력값을 보존한다.
	bool Get_WorldEntityPosition(const NET_ENTITY_ID entityId, float& outX, float& outZ) const
	{
		const auto iter = m_LatestWorldEntityPositions.find(entityId);

		if (iter == m_LatestWorldEntityPositions.end())
		{
			return false;
		}

		outX = iter->second.first;
		outZ = iter->second.second;

		return true;
	}

	// 호출 위치 · Run_BernToValtanTransferProof, Run_BernPartyTransferProof.
	// placementId로 스폰된 엔티티 ID를 먼저 찾고 그 ID의 최신 스냅샷에서 XZ 좌표를 조회한다.
	bool Get_WorldEntityPositionByPlacement(const string_view placementId, float& outX, float& outZ) const
	{
		const auto entity = m_WorldEntityIdByPlacement.find(string(placementId));

		return entity != m_WorldEntityIdByPlacement.end() && Get_WorldEntityPosition(entity->second, outX, outZ);
	}

private:
	// 대표 호출 위치 · Connect_AndEnter, Send_SpawnRequest, Send_UseSkill.
	// 요청 형식에 맞게 payload를 직렬화하고 packetType의 프레임으로 감싼다. 인코딩 실패는 error에 남기고 성공한 프레임만 Send_All에 넘긴다.
	template <typename MESSAGE> bool Send_Message(const PACKET_TYPE packetType, const MESSAGE& message, string& error)
	{
		CPacketWriter payloadWriter;
		vector<uint8_t> frameBytes;

		if (!Write_Message(payloadWriter, message) ||
			!Build_Packet_Frame(packetType, payloadWriter.Get_Buffer(), frameBytes))
		{
			error = m_strLabel + ": failed to encode packet";
			return false;
		}

		return Send_All(frameBytes, error);
	}

	// 호출 위치 · Send_Message.
	// 프레임의 미전송 부분만 반복해서 send한다. 전체 바이트가 전송돼야 true이며 소켓 오류나 0바이트 전송은 실패다.
	bool Send_All(const span<const uint8_t> bytes, string& error)
	{
		size_t sent = 0;

		// 판단 1. 한 번의 send가 전체 프레임을 보내지 않을 수 있다. 이미 보낸 길이 뒤에서 이어 보내 연결 분할이 메시지 손실처럼 보이지 않게 한다.
		while (sent < bytes.size())
		{
			const int result = ::send(
				m_hSocket,
				reinterpret_cast<const char*>(bytes.data() + sent),
				static_cast<int>(bytes.size() - sent),
				0);

			if (SOCKET_ERROR == result)
			{
				return Set_SocketError("send", error);
			}

			if (0 == result)
			{
				error = m_strLabel + ": send returned zero bytes";
				return false;
			}

			sent += static_cast<size_t>(result);
		}

		return true;
	}

	// 호출 위치 · Poll.
	// Poll이 꺼낸 서버 프레임을 타입별로 해석해 입장·파티·스폰·스냅샷·전투의 관측 상태를 갱신한다. 잘못된 승인 순서나 메시지 형식은 error로 돌려준다.
	bool Handle_Frame(const PACKET_FRAME& frame, string& error)
	{
		CPacketReader reader{frame.Payload};

		if (PACKET_TYPE::S2C_ENTER_ACCEPTED == frame.ePacketType)
		{
			S2C_ENTER_ACCEPTED accepted{};

			// 판단 1. 입장 승인은 본문 전체를 소비하고 해당 상태의 올바른 월드를 가리켜야 한다. 중복 승인이나 남은 바이트를 새 입장으로 세지 않는다.
			if (!Read_Message(reader, accepted) || 0u != reader.Get_RemainingSize() ||
				(!m_hasEnterAccepted && m_eExpectedWorld != accepted.eWorldId) ||
				(m_hasEnterAccepted &&
				 !(WORLD_ID::BERN == m_eExpectedWorld && WORLD_ID::VALTAN_ARENA == accepted.eWorldId) &&
				 m_ePendingTransfer != accepted.eWorldId))
			{
				error = m_strLabel + ": invalid or duplicate enter acceptance";
				return false;
			}

			m_EnterAccepted = accepted;
			m_eExpectedWorld = accepted.eWorldId;
			m_ePendingTransfer = WORLD_ID::END;
			m_LatestPlayerEntityIds.clear();
			m_LatestHumanPlayerEntityIds.clear();
			m_LatestWorldEntityIds.clear();
			m_ObservedSpawnedPlayerEntityIds.clear();
			m_ObservedSpawnedPlayerNicknames.clear();
			m_ObservedSpawnedWorldEntityIds.clear();
			m_WorldEntityIdByPlacement.clear();
			m_OutgoingDamageTargetIds.clear();
			m_PartyRoster.Members.clear();
			m_iPendingPartyInviter = INVALID_NET_ENTITY_ID;
			m_hasPartyTransferFailure = false;
			m_iLastServerTick = 0;
			m_OwnPosition = {};
			m_hasWorldSnapshot = false;
			m_hasEnterAccepted = true;
			++m_iAcceptanceCount;
			return true;
		}

		// 판단 2. 입장 거절은 중복 없이 정확한 길이로 읽어야 한 번의 거절 결과로 기록한다. 본문이 깨졌거나 남은 바이트가 있으면 입장 거절 증거로 쓰지 않는다.
		if (PACKET_TYPE::S2C_ENTER_REJECTED == frame.ePacketType)
		{
			S2C_ENTER_REJECTED rejected{};

			if (m_hasEnterRejected || !Read_Message(reader, rejected) || 0u != reader.Get_RemainingSize())
			{
				error = m_strLabel + ": invalid or duplicate enter rejection";
				return false;
			}

			m_hasEnterRejected = true;
			return true;
		}

		// 판단 3. 플레이어 스폰은 전체 메시지를 소비한 뒤 기록한다. 끝에 알 수 없는 바이트가 붙은 프레임으로 이후 개인 방 관측을 통과시키지 않는다.
		if (PACKET_TYPE::S2C_PLAYER_SPAWNED == frame.ePacketType)
		{
			S2C_PLAYER_SPAWNED spawned{};

			if (!Read_Message(reader, spawned) || 0u != reader.Get_RemainingSize())
			{
				error = m_strLabel + ": invalid player-spawn packet";
				return false;
			}

			m_ObservedSpawnedPlayerEntityIds.insert(spawned.iNetEntityId);
			m_ObservedSpawnedPlayerNicknames.insert_or_assign(spawned.iNetEntityId, spawned.strNickName);
			return true;
		}

		// 판단 4. 월드 개체가 나타났다는 증거는 스폰 본문을 끝까지 읽었을 때만 남긴다. 부분 메시지에 있던 개체 ID를 실제 등장한 대상으로 취급하지 않는다.
		if (PACKET_TYPE::S2C_WORLD_ENTITY_SPAWNED == frame.ePacketType)
		{
			S2C_WORLD_ENTITY_SPAWNED spawned{};

			if (!Read_Message(reader, spawned) || 0u != reader.Get_RemainingSize())
			{
				error = m_strLabel + ": invalid world-entity spawn packet";
				return false;
			}

			m_ObservedSpawnedWorldEntityIds.insert(spawned.iNetEntityId);

			if (!spawned.strPlacementId.empty())
			{
				m_WorldEntityIdByPlacement.insert_or_assign(spawned.strPlacementId, spawned.iNetEntityId);
			}

			return true;
		}

		// 판단 5. 생성 요청의 결과는 한 프레임을 완전히 해석해야 보관한다. 단순 스폰 알림과 생성 성공 응답을 다른 관찰값으로 다룬다.
		if (PACKET_TYPE::S2C_WORLD_ENTITY_SPAWN_RESULT == frame.ePacketType)
		{
			S2C_WORLD_ENTITY_SPAWN_RESULT result{};

			if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
			{
				error = m_strLabel + ": invalid world-entity spawn result";
				return false;
			}

			m_SpawnResults.insert_or_assign(result.strPlacementId, result.eResult);
			return true;
		}

		if (PACKET_TYPE::S2C_WORLD_SNAPSHOT == frame.ePacketType)
		{
			S2C_WORLD_SNAPSHOT snapshot{};

			if (!Read_Message(reader, snapshot) || 0u != reader.Get_RemainingSize() ||
				m_eExpectedWorld != snapshot.eWorldId)
			{
				error = m_strLabel + ": invalid world snapshot";
				return false;
			}

			m_iLastServerTick = snapshot.iServerTick;
			m_LatestPlayerEntityIds.clear();
			m_LatestHumanPlayerEntityIds.clear();

			for (const PLAYER_SNAPSHOT& player : snapshot.Players)
			{
				m_LatestPlayerEntityIds.insert(player.iNetEntityId);

				if (player.eControlKind == PLAYER_CONTROL_KIND::HUMAN)
				{
					m_LatestHumanPlayerEntityIds.insert(player.iNetEntityId);
				}

				// 판단 6. 자기 개체 ID의 행에서만 서버 위치와 마지막 처리 입력 번호를 함께 기록한다. 같은 스냅샷의 파티원 위치로 내 이동 승인을 판정하지 않는다.
				if (player.iNetEntityId == Get_NetEntityId())
				{
					m_OwnPosition = {
						snapshot.iServerTick,
						player.iLastProcessedMoveSequence,
						player.fPositionX,
						player.fPositionY,
						player.fPositionZ};
					m_iOwnHp = player.iCurrentHp;

					if (m_eExpectedWorld == WORLD_ID::KOUKUSAYDON_ARENA)
					{
						m_hasOwnHpLoss |= player.iCurrentHp < player.iMaximumHp;
						m_hasDied |= player.iCurrentHp == 0u;
						m_hasProbeSkill |= player.iSkillId == CHARACTER_SELECT_DAMAGE_PROBE_SKILL_ID;
					}
				}
			}

			m_LatestWorldEntityIds.clear();
			m_LatestWorldEntityPositions.clear();

			for (const WORLD_ENTITY_SNAPSHOT& entity : snapshot.Entities)
			{
				m_LatestWorldEntityIds.insert(entity.iNetEntityId);
				m_EntityHp.insert_or_assign(entity.iNetEntityId, entity.iCurrentHp);
				m_LatestWorldEntityPositions.insert_or_assign(
					entity.iNetEntityId,
					pair{entity.fPositionX, entity.fPositionZ});
			}

			m_iDamageEventCount += snapshot.DamageEvents.size();

			for (const DAMAGE_EVENT& damage : snapshot.DamageEvents)
			{
				// 회복·흡수·카드 미로 수치는 HP 피해 증거에서 제외.
				const bool hpDamage =
					damage.iAmount > 0u && damage.eCardMazeSuit == MECHANIC_CARD_SYMBOL::NONE &&
					(damage.eHitFlag == DAMAGE_HIT_FLAG::NORMAL || damage.eHitFlag == DAMAGE_HIT_FLAG::CRITICAL ||
					 damage.eHitFlag == DAMAGE_HIT_FLAG::DAMAGE_REDUCED ||
					 damage.eHitFlag == DAMAGE_HIT_FLAG::CRITICAL_DAMAGE_REDUCED);

				// 판단 7. 쿠크에서 실제 HP 피해가 난 경우에만 공격 방향과 발신 플레이어 ID로 내 공격 대상을 추적한다. 다른 세션의 공격을 내 시험 성과에 포함하지 않는다.
				if (m_eExpectedWorld == WORLD_ID::KOUKUSAYDON_ARENA && hpDamage)
				{
					if (damage.isOutgoing && damage.iSourcePlayerId == Get_PlayerId())
					{
						m_OwnDamageTargets.insert(damage.iTargetNetEntityId);
					}

					if (!damage.isOutgoing && damage.iTargetNetEntityId == Get_NetEntityId())
					{
						m_hasIncomingDamage = true;
					}
				}

				if (damage.isOutgoing)
				{
					m_OutgoingDamageTargetIds.insert(damage.iTargetNetEntityId);
				}
			}

			m_hasWorldSnapshot = true;
			return true;
		}

		// 판단 8. 파티 초대를 받으면 초대 본문과 남은 길이까지 확인한 뒤 하네스에 전달한다. 잘린 초대가 참가 승낙의 근거가 되지 않는다.
		if (PACKET_TYPE::S2C_PARTY_INVITE_RECEIVED == frame.ePacketType)
		{
			S2C_PARTY_INVITE_RECEIVED invite{};

			if (!Read_Message(reader, invite) || 0u != reader.Get_RemainingSize())
			{
				error = m_strLabel + ": invalid party invite";
				return false;
			}

			m_iPendingPartyInviter = invite.iFromNetEntityId;
			return true;
		}

		// 판단 9. 파티 명단은 수신한 메시지를 끝까지 복원해야 갱신한다. 미완성 프레임을 근거로 현재 참가자 수를 바꾸지 않는다.
		if (PACKET_TYPE::S2C_PARTY_ROSTER == frame.ePacketType)
		{
			S2C_PARTY_ROSTER roster{};

			if (!Read_Message(reader, roster) || 0u != reader.Get_RemainingSize())
			{
				error = m_strLabel + ": invalid party roster";
				return false;
			}

			m_PartyRoster = std::move(roster);
			return true;
		}

		// 판단 10. 파티 이동의 응답은 상태 패킷과 따로 읽어 이동 결과를 기록한다. 본문을 다 소비하지 못하면 새 방에 들어갔다는 증거로 쓰지 않는다.
		if (PACKET_TYPE::S2C_PARTY_TRANSFER_RESULT == frame.ePacketType)
		{
			S2C_PARTY_TRANSFER_RESULT result{};

			if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
			{
				error = m_strLabel + ": invalid party transfer result";
				return false;
			}

			m_hasPartyTransferFailure = true;
			return true;
		}

		if (PACKET_TYPE::S2C_RAID_ENTRY_PROMPT == frame.ePacketType)
		{
			if (!Read_Message(reader, m_RaidPrompt) || reader.Get_RemainingSize() != 0u)
			{
				error = m_strLabel + ": malformed raid prompt";
				return false;
			}

			return true;
		}

		if (PACKET_TYPE::S2C_RAID_ENTRY_VOTE == frame.ePacketType)
		{
			if (!Read_Message(reader, m_RaidVote) || reader.Get_RemainingSize() != 0u)
			{
				error = m_strLabel + ": malformed raid vote";
				return false;
			}

			return true;
		}

		if (PACKET_TYPE::S2C_GATE_PROGRESS_STATE == frame.ePacketType)
		{
			if (!Read_Message(reader, m_GateVote) || reader.Get_RemainingSize() != 0u)
			{
				error = m_strLabel + ": malformed gate vote";
				return false;
			}

			return true;
		}

		if (PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT == frame.ePacketType)
		{
			if (!Read_Message(reader, m_PatternResult) || reader.Get_RemainingSize() != 0u)
			{
				error = m_strLabel + ": malformed published pattern result";
				return false;
			}

			return true;
		}

		if (PACKET_TYPE::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT == frame.ePacketType)
		{
			if (!Read_Message(reader, m_DebugPositionResult) || reader.Get_RemainingSize() != 0u)
			{
				error = m_strLabel + ": malformed Debug position result";
				return false;
			}

			return true;
		}

		// 제거·보스·직업 변경 등 이 검사가 관측하지 않는 정상 패킷은 다음 프레임으로 넘긴다.
		return true;
	}

	// 호출 위치 · Connect_AndEnter, Poll, Send_All.
	// 소켓 연산이 실패한 직후 WSA 오류 코드를 보존하고 연산명·클라이언트 식별자를 error에 적은 뒤 연결을 정리한다.
	bool Set_SocketError(const char* operation, string& error)
	{
		const int code = ::WSAGetLastError();
		error = m_strLabel + ": " + operation + " failed, WSA=" + to_string(code);
		Close();

		return false;
	}

private:
	string m_strLabel;
	SOCKET m_hSocket = INVALID_SOCKET;
	WORLD_ID m_eExpectedWorld = WORLD_ID::END;
	WORLD_ID m_ePendingTransfer = WORLD_ID::END;
	S2C_RAID_ENTRY_PROMPT m_RaidPrompt{};
	S2C_RAID_ENTRY_VOTE m_RaidVote{};
	S2C_GATE_PROGRESS_STATE m_GateVote{};
	S2C_DEBUG_TELEPORT_TO_POSITION_RESULT m_DebugPositionResult{};
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT m_PatternResult{};
	map<NET_ENTITY_ID, uint32_t> m_EntityHp;
	set<NET_ENTITY_ID> m_OwnDamageTargets;
	uint32_t m_iOwnHp = 0u;
	bool m_hasProbeSkill = false;
	bool m_hasIncomingDamage = false;
	bool m_hasOwnHpLoss = false;
	bool m_hasDied = false;
	CPacketStreamParser m_StreamParser;
	S2C_ENTER_ACCEPTED m_EnterAccepted{};
	S2C_PARTY_ROSTER m_PartyRoster{};
	NET_ENTITY_ID m_iPendingPartyInviter = INVALID_NET_ENTITY_ID;
	bool m_hasPartyTransferFailure = false;
	set<NET_ENTITY_ID> m_LatestPlayerEntityIds;
	// Guide companions occupy no human party seat; private-world checks still use all players.
	set<NET_ENTITY_ID> m_LatestHumanPlayerEntityIds;
	set<NET_ENTITY_ID> m_LatestWorldEntityIds;
	map<NET_ENTITY_ID, pair<float, float>> m_LatestWorldEntityPositions;
	set<NET_ENTITY_ID> m_ObservedSpawnedPlayerEntityIds;
	map<NET_ENTITY_ID, string> m_ObservedSpawnedPlayerNicknames;
	set<NET_ENTITY_ID> m_ObservedSpawnedWorldEntityIds;
	map<string, NET_ENTITY_ID> m_WorldEntityIdByPlacement;
	set<NET_ENTITY_ID> m_OutgoingDamageTargetIds;
	map<string, WORLD_ENTITY_SPAWN_RESULT> m_SpawnResults;
	uint32_t m_iLastServerTick = 0;
	WORLD_POSITION_SAMPLE m_OwnPosition;
	size_t m_iDamageEventCount = 0;
	size_t m_iAcceptanceCount = 0;
	bool m_hasEnterAccepted = false;
	bool m_hasEnterRejected = false;
	bool m_hasWorldSnapshot = false;

public:
	// Connect_Client가 진단·닉네임에 사용할 label을 보관한다. 소켓은 뒤이은 Connect_AndEnter에서 만든다.
	explicit CTestClient(string label) : m_strLabel(std::move(label))
	{
	}
	// 테스트 시나리오의 소유 포인터가 사라질 때 Close로 이 클라이언트의 연결을 닫는다.
	~CTestClient()
	{
		Close();
	}
	// 복사 생성은 컴파일 단계에서 막는다. 두 CTestClient가 같은 연결의 소켓을 닫는 일을 방지한다.
	CTestClient(const CTestClient&) = delete;
};

enum class PROBE_RESULT
{
	WAIT,
	PASS,
	FAIL
};

static bool Has_HumanSnapshots(span<CTestClient*> clients, const set<NET_ENTITY_ID>& expected)
{
	for (const CTestClient* client : clients)
	{
		if (!client->Has_ExactHumanPlayerSnapshot(expected))
		{
			return false;
		}
	}

	return true;
}

static bool Has_PartySnapshots(
	span<CTestClient*> clients, const set<NET_ENTITY_ID>& expected, const vector<NET_ENTITY_ID>& roster)
{
	for (const CTestClient* client : clients)
	{
		if (!client->Has_ExactHumanPlayerSnapshot(expected) || !client->Has_ExactPartyRoster(roster))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Run_CharacterSelectIsolation, Run_BernSharedProof, Run_BernToValtanTransferProof.
// 지정한 클라이언트들의 수신을 진행하면서 probe가 PASS 또는 FAIL을 반환할 때까지 기다린다. timeout이 지나면 stage와 마지막 관측 정보를 error에 남긴다.
template <typename PROBE, typename... INPUTS>
static bool Pump_Until(
	const span<CTestClient*> clients,
	const chrono::milliseconds timeout,
	const string_view stage,
	string& error,
	PROBE probe,
	INPUTS&&... inputs)
{
	const auto deadline = chrono::steady_clock::now() + timeout;

	// 판단 1. 같은 마감 시간 동안 모든 시험 피어를 함께 폴링한다. 한 클라이언트만 응답을 읽어 다른 참여자의 방송이 큐에 남은 상태로 판정하지 않는다.
	while (chrono::steady_clock::now() < deadline)
	{
		for (CTestClient* client : clients)
		{
			if (nullptr != client && !client->Poll(error))
			{
				error = string(stage) + ": " + error;
				return false;
			}
		}

		const PROBE_RESULT result = probe(error, inputs...);

		if (PROBE_RESULT::PASS == result)
		{
			return true;
		}

		if (PROBE_RESULT::FAIL == result)
		{
			error = string(stage) + ": " + error;
			return false;
		}

		this_thread::sleep_for(chrono::milliseconds(2));
	}

	const string lastProbeDetail = error;
	error = string(stage) + ": timed out after " + to_string(timeout.count()) + " ms";

	if (!lastProbeDetail.empty())
	{
		error += "; last probe: " + lastProbeDetail;
	}

	return false;
}

// 대표 호출 위치 · Run_CharacterSelectIsolation, Run_BernSharedProof, Run_BernToValtanTransferProof.
// 각 시나리오의 접속 주소·닉네임·대상 월드·직업으로 클라이언트를 만들고 입장 요청을 보낸다. 전송 실패 시 빈 소유 포인터를 돌려준다.
static unique_ptr<CTestClient> Connect_Client(
	const HARNESS_OPTIONS& options,
	const string& label,
	const WORLD_ID worldId,
	const CHARACTER_CLASS_ID characterClass,
	string& error)
{
	auto client = std::make_unique<CTestClient>(label);

	if (!client->Connect_AndEnter(options, worldId, characterClass, error))
	{
		return {};
	}

	return client;
}

// 월드 승인을 받은 엔티티의 실제 좌표 표본만 이동 전후 비교에 쓴다. 다른 플레이어의 표본은 수신기가 제외한다.
static PROBE_RESULT Check_WorldPosition(string& error, const CTestClient& client, WORLD_ID world)
{
	if (client.Is_Rejected())
	{
		error = "entry rejected by Server";
		return PROBE_RESULT::FAIL;
	}

	// 판단 1. 입장 승인이 왔더라도 자신 위치의 유효한 서버 틱이 없으면 아직 판정할 스냅숏이 없다. 거절과 구분해 추가 입력을 기다린다.
	if (!client.Is_Accepted() || !client.Get_OwnPosition().tick)
	{
		return PROBE_RESULT::WAIT;
	}

	const auto& position = client.Get_OwnPosition();

	if (client.Get_CurrentWorld() != world || client.Get_AcceptanceCount() != 1u ||
		client.Get_PlayerId() == INVALID_PLAYER_ID || client.Get_NetEntityId() == INVALID_NET_ENTITY_ID ||
		!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
	{
		error = "invalid world, identity, or non-finite player position";
		return PROBE_RESULT::FAIL;
	}

	return PROBE_RESULT::PASS;
}

static PROBE_RESULT Check_WorldMovement(
	string& error, const CTestClient& client, WORLD_ID world, const WORLD_POSITION_SAMPLE& start, uint32_t sequence)
{
	const PROBE_RESULT snapshot = Check_WorldPosition(error, client, world);

	if (snapshot != PROBE_RESULT::PASS)
	{
		return snapshot;
	}

	const auto& current = client.Get_OwnPosition();

	// 판단 1. 서버가 거절한 MOVE에도 같은 ack가 올 수 있어, 이후 tick에 목표 방향의 실제 변위가 10cm 이상인지 함께 확인한다.
	if (current.tick > start.tick && current.moveSequence == sequence && current.x - start.x >= 0.1f)
	{
		return PROBE_RESULT::PASS;
	}

	error = "move ack=" + to_string(current.moveSequence) + ", tick=" + to_string(current.tick) +
			", deltaX=" + to_string(current.x - start.x);

	return PROBE_RESULT::WAIT;
}

static bool Run_WorldEntries(const HARNESS_OPTIONS& options, string& error)
{
	constexpr pair<WORLD_ID, const char*> worlds[] = {
		{WORLD_ID::BERN, "Bern"},
		{WORLD_ID::VALTAN_ARENA, "Valtan"},
		{WORLD_ID::TRAINING_GROUND, "Training"},
		{WORLD_ID::CHARACTER_SELECT_ARENA, "CharacterSelect"},
		{WORLD_ID::KOUKUSAYDON_ARENA, "Kouku"},
		{WORLD_ID::MAHARAKA, "Maharaka"},
		{WORLD_ID::COLOSSEUM, "Colosseum"},
	};
	const chrono::milliseconds timeout(options.iTimeoutMilliseconds);
	cout << setprecision(9);

	// 판단 1. 지원하는 월드를 각각 별도 접속에서 시작한다. 직전 방에 남아 있는 위치가 다음 입장의 성공으로 보이지 않게 한다.
	for (const auto& [world, name] : worlds)
	{
		const string label = string("WorldEntry-") + name;
		auto client = Connect_Client(options, label, world, CHARACTER_CLASS_ID::ARTIST, error);

		if (!client)
		{
			return false;
		}

		array<CTestClient*, 1> clients = {client.get()};

		if (!Pump_Until(clients, timeout, label + " admission", error, Check_WorldPosition, *client, world))
		{
			return false;
		}

		const auto start = client->Get_OwnPosition();
		const uint32_t sequence = start.moveSequence + 1u;

		if (!client->Send_Move(sequence, start.x + 1.5f, start.z, error) || !Pump_Until(
																				clients,
																				timeout,
																				label + " movement",
																				error,
																				Check_WorldMovement,
																				*client,
																				world,
																				start,
																				sequence))
		{
			return false;
		}

		const auto& end = client->Get_OwnPosition();
		cout << "[PASS] " << name << " world=" << static_cast<unsigned>(world) << " player=" << client->Get_PlayerId()
			 << " entity=" << client->Get_NetEntityId() << " start_tick=" << start.tick << " start_xyz_m=(" << start.x
			 << ',' << start.y << ',' << start.z << ") move_ack=" << end.moveSequence << " end_tick=" << end.tick
			 << " end_xyz_m=(" << end.x << ',' << end.y << ',' << end.z << ")\n";
	}

	return true;
}

// 호출 위치 · Run_CharacterSelectIsolation.
// 캐릭터 선택 개인방의 입장 거부나 다른 플레이어 관측을 검사한다. 실패하면 어느 연결에서 발생했는지 label을 error에 덧붙인다.
static bool Check_PrivateClient(const CTestClient& client, const string_view label, string& error)
{
	if (client.Is_Rejected())
	{
		error = string(label) + " was rejected";
		return false;
	}

	if (client.Has_PrivatePlayerLeak())
	{
		error = string(label) + " observed another Character Select player";
		return false;
	}

	return true;
}

static PROBE_RESULT Check_PrivateAdmissions(string& probeError, CTestClient* clientA, CTestClient* clientB)
{
	if (!Check_PrivateClient(*clientA, "client A", probeError) ||
		!Check_PrivateClient(*clientB, "client B", probeError))
	{
		return PROBE_RESULT::FAIL;
	}

	if (clientA->Has_AnyWorldActivity() || clientB->Has_AnyWorldActivity())
	{
		probeError = "a fresh private arena was not empty";
		return PROBE_RESULT::FAIL;
	}

	return clientA->Has_OwnOnlyPlayerSnapshot() && clientB->Has_OwnOnlyPlayerSnapshot() &&
				   clientA->Has_ExactSpawnNickname(clientA->Get_NetEntityId(), "CS-Isolation-A") &&
				   clientB->Has_ExactSpawnNickname(clientB->Get_NetEntityId(), "CS-Isolation-B")
			   ? PROBE_RESULT::PASS
			   : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_PrivateMonsterSpawn(string& probeError, CTestClient* clientA, CTestClient* clientB)
{
	if (!Check_PrivateClient(*clientA, "client A", probeError) ||
		!Check_PrivateClient(*clientB, "client B", probeError))
	{
		return PROBE_RESULT::FAIL;
	}

	// 판단 1. A의 전용 방에서 몬스터를 생성하는 동안 B가 월드 활동을 하나라도 받으면 격리가 깨졌다. A의 생성 성공만으로 통과시키지 않는다.
	if (clientB->Has_AnyWorldActivity())
	{
		probeError = "client B observed client A's entity or damage";
		return PROBE_RESULT::FAIL;
	}

	if (clientA->Has_SpawnResult(CHARACTER_SELECT_MONSTER_GROUP, WORLD_ENTITY_SPAWN_RESULT::REJECTED))
	{
		probeError = "client A's monster spawn was rejected";
		return PROBE_RESULT::FAIL;
	}

	return clientA->Has_SpawnResult(CHARACTER_SELECT_MONSTER_GROUP, WORLD_ENTITY_SPAWN_RESULT::ACTIVATED) &&
				   clientA->Has_AnyWorldEntity()
			   ? PROBE_RESULT::PASS
			   : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_PrivateMonsterApproach(
	string& probeError,
	CTestClient* clientA,
	CTestClient* clientB,
	NET_ENTITY_ID clientAMonsterId,
	float& monsterX,
	float& monsterZ)
{
	if (!Check_PrivateClient(*clientA, "client A", probeError) ||
		!Check_PrivateClient(*clientB, "client B", probeError))
	{
		return PROBE_RESULT::FAIL;
	}

	// 판단 1. A에서 몬스터가 이동하는 동안 B에도 활동이 나타나는지 확인한다. 최초 생성만 분리되고 후속 이동이 다른 전용 방에 새는 경우를 잡는다.
	if (clientB->Has_AnyWorldActivity())
	{
		probeError = "client B observed client A's entity or damage";
		return PROBE_RESULT::FAIL;
	}

	/* The monster now owns a real chase path and can leave its spawn
		coordinate while the player approaches. Keep the isolation proof
		bound to the replicated entity instead of waiting at a stale point. */
	if (!clientA->Get_WorldEntityPosition(clientAMonsterId, monsterX, monsterZ))
	{
		probeError = "client A lost the moving monster snapshot";
		return PROBE_RESULT::FAIL;
	}

	const float deltaX = clientA->Get_OwnPositionX() - monsterX;
	const float deltaZ = clientA->Get_OwnPositionZ() - monsterZ;
	const float distanceSquared = deltaX * deltaX + deltaZ * deltaZ;

	if (distanceSquared <= DAMAGE_PROBE_HIT_REACH_METERS * DAMAGE_PROBE_HIT_REACH_METERS)
	{
		return PROBE_RESULT::PASS;
	}

	probeError = "distance to moving monster is " + to_string(std::sqrt(distanceSquared)) + " m";

	return PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_PrivateSkillDamage(
	string& probeError,
	CTestClient* clientA,
	CTestClient* clientB,
	NET_ENTITY_ID clientAMonsterId,
	uint32_t& clientADamageTick)
{
	if (!Check_PrivateClient(*clientA, "client A", probeError) ||
		!Check_PrivateClient(*clientB, "client B", probeError))
	{
		return PROBE_RESULT::FAIL;
	}

	// 판단 1. 전용 방의 스킬 피해도 상대방에게는 보이지 않아야 한다. A의 타격으로 B의 월드가 바뀌면 격리 테스트는 즉시 실패한다.
	if (clientB->Has_AnyWorldActivity())
	{
		probeError = "client B observed client A's entity or damage";
		return PROBE_RESULT::FAIL;
	}

	if (!clientA->Has_OutgoingDamageTo(clientAMonsterId))
	{
		return PROBE_RESULT::WAIT;
	}

	if (0u == clientADamageTick)
	{
		clientADamageTick = clientA->Get_ServerTick();
	}

	return clientA->Get_ServerTick() > clientADamageTick + 10u ? PROBE_RESULT::PASS : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_SecondPrivateMonster(string& probeError, CTestClient* clientA, CTestClient* clientB)
{
	if (!Check_PrivateClient(*clientA, "client A", probeError) ||
		!Check_PrivateClient(*clientB, "client B", probeError))
	{
		return PROBE_RESULT::FAIL;
	}

	if (clientB->Has_SpawnResult(CHARACTER_SELECT_MONSTER_GROUP, WORLD_ENTITY_SPAWN_RESULT::REJECTED))
	{
		probeError = "client B's monster spawn was rejected";
		return PROBE_RESULT::FAIL;
	}

	return clientB->Has_SpawnResult(CHARACTER_SELECT_MONSTER_GROUP, WORLD_ENTITY_SPAWN_RESULT::ACTIVATED) &&
				   clientB->Has_AnyWorldEntity()
			   ? PROBE_RESULT::PASS
			   : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_PrivateReentry(
	string& probeError,
	CTestClient* clientB,
	CTestClient* reenteredA,
	NET_ENTITY_ID retainedEntityId,
	uint32_t retainedArenaTick)
{
	if (!Check_PrivateClient(*clientB, "client B", probeError) ||
		!Check_PrivateClient(*reenteredA, "re-entered client A", probeError))
	{
		return PROBE_RESULT::FAIL;
	}

	// 판단 1. 재접속한 A는 B의 전용 방에서 진행한 활동을 받으면 안 된다. 새 세션이 과거의 공유 방처럼 보이는 경우를 확인한다.
	if (reenteredA->Has_AnyWorldActivity())
	{
		probeError = "re-entered client A observed client B's arena";
		return PROBE_RESULT::FAIL;
	}

	if (!clientB->Has_WorldEntity(retainedEntityId))
	{
		probeError = "client B's entity disappeared during client A re-entry";
		return PROBE_RESULT::FAIL;
	}

	const bool bContinued = clientB->Get_ServerTick() > retainedArenaTick + 10u;

	return reenteredA->Has_OwnOnlyPlayerSnapshot() && bContinued ? PROBE_RESULT::PASS : PROBE_RESULT::WAIT;
}

// 호출 위치 · main.
// 두 연결의 캐릭터 선택 개인방을 동시에 열어 상대의 플레이어·몬스터·피해가 새지 않는지 확인하고, 한쪽 재입장이 다른 쪽 상태를 초기화하지 않는지 검사한다.
static bool Run_CharacterSelectIsolation(const HARNESS_OPTIONS& options, string& error)
{
	const auto timeout = chrono::milliseconds(options.iTimeoutMilliseconds);
	auto clientA = Connect_Client(
		options,
		"CS-Isolation-A",
		WORLD_ID::CHARACTER_SELECT_ARENA,
		CHARACTER_CLASS_ID::LANCE_MASTER,
		error);

	if (nullptr == clientA)
	{
		return false;
	}

	auto clientB = Connect_Client(
		options,
		"CS-Isolation-B",
		WORLD_ID::CHARACTER_SELECT_ARENA,
		CHARACTER_CLASS_ID::GUNSLINGER,
		error);

	if (nullptr == clientB)
	{
		return false;
	}

	array privateClients{clientA.get(), clientB.get()};

	// 판단 1. 두 클라이언트가 동시에 자기 전용 아레나에 들어간 상태를 먼저 확보한다. 한 명만 접속한 상태에서는 방 사이의 가시성 누출을 검사할 수 없다.
	if (!Pump_Until(
			privateClients,
			timeout,
			"simultaneous Character Select admission",
			error,
			Check_PrivateAdmissions,
			clientA.get(),
			clientB.get()))
	{
		return false;
	}

	cout << "[PASS] simultaneous Character Select clients received "
			"one-player private snapshots\n";

	if (!clientA->Send_SpawnRequest(CHARACTER_SELECT_MONSTER_GROUP, error))
	{
		return false;
	}

	if (!Pump_Until(
			privateClients,
			timeout,
			"client A entity isolation",
			error,
			Check_PrivateMonsterSpawn,
			clientA.get(),
			clientB.get()))
	{
		return false;
	}

	const NET_ENTITY_ID clientAMonsterId = clientA->Get_FirstWorldEntityId();
	float monsterX = 0.f;
	float monsterZ = 0.f;

	if (INVALID_NET_ENTITY_ID == clientAMonsterId ||
		!clientA->Get_WorldEntityPosition(clientAMonsterId, monsterX, monsterZ))
	{
		error = "client A did not expose a monster entity ID";
		return false;
	}

	if (!clientA->Send_Move(1u, monsterX, monsterZ, error))
	{
		return false;
	}

	if (!Pump_Until(
			privateClients,
			timeout,
			"client A approach into damage-probe hit reach",
			error,
			Check_PrivateMonsterApproach,
			clientA.get(),
			clientB.get(),
			clientAMonsterId,
			monsterX,
			monsterZ))
	{
		return false;
	}

	if (!clientA->Send_UseSkill(1u, CHARACTER_SELECT_DAMAGE_PROBE_SKILL_ID, monsterX, monsterZ, error))
	{
		return false;
	}

	error.clear();
	uint32_t clientADamageTick = 0;

	if (!Pump_Until(
			privateClients,
			timeout,
			"client A server-authoritative skill damage isolation",
			error,
			Check_PrivateSkillDamage,
			clientA.get(),
			clientB.get(),
			clientAMonsterId,
			clientADamageTick))
	{
		return false;
	}

	cout << "[PASS] client A's spawned monster and damage stayed in "
			"client A's private arena\n";

	if (!clientB->Send_SpawnRequest(CHARACTER_SELECT_MONSTER_GROUP, error))
	{
		return false;
	}

	if (!Pump_Until(
			privateClients,
			timeout,
			"client B private entity setup",
			error,
			Check_SecondPrivateMonster,
			clientA.get(),
			clientB.get()))
	{
		return false;
	}

	const NET_ENTITY_ID retainedEntityId = clientB->Get_FirstWorldEntityId();
	const uint32_t retainedArenaTick = clientB->Get_ServerTick();

	if (INVALID_NET_ENTITY_ID == retainedEntityId)
	{
		error = "client B did not expose a retained entity ID";
		return false;
	}

	clientA->Close();
	clientA.reset();

	auto reenteredA = Connect_Client(
		options,
		"CS-Isolation-A",
		WORLD_ID::CHARACTER_SELECT_ARENA,
		CHARACTER_CLASS_ID::LANCE_MASTER,
		error);

	if (nullptr == reenteredA)
	{
		return false;
	}

	array reentryClients{clientB.get(), reenteredA.get()};

	if (!Pump_Until(
			reentryClients,
			timeout,
			"disconnect and Character Select re-entry",
			error,
			Check_PrivateReentry,
			clientB.get(),
			reenteredA.get(),
			retainedEntityId,
			retainedArenaTick))
	{
		return false;
	}

	cout << "[PASS] client A re-entry did not reset or observe "
			"client B's live private arena\n";

	clientB->Close();
	reenteredA->Close();

	return true;
}

static PROBE_RESULT Check_SharedBernPlayers(string& probeError, CTestClient* first, CTestClient* second)
{
	if (first->Is_Rejected() || second->Is_Rejected())
	{
		probeError = "a Bern client was rejected";
		return PROBE_RESULT::FAIL;
	}

	// 판단 1. 베른은 공유 방이므로 두 명 모두 입장할 때까지 동료의 출현을 판단하지 않는다. 접속 대기와 잘못된 격리를 구별한다.
	if (!first->Is_Accepted() || !second->Is_Accepted())
	{
		return PROBE_RESULT::WAIT;
	}

	const set<NET_ENTITY_ID> expected{first->Get_NetEntityId(), second->Get_NetEntityId()};

	if (2u != expected.size())
	{
		probeError = "Bern assigned duplicate player entity IDs";
		return PROBE_RESULT::FAIL;
	}

	return first->Has_ExactHumanPlayerSnapshot(expected) && second->Has_ExactHumanPlayerSnapshot(expected) &&
				   first->Has_ExactSpawnNickname(first->Get_NetEntityId(), "Bern-Shared-A") &&
				   first->Has_ExactSpawnNickname(second->Get_NetEntityId(), "Bern-Shared-B") &&
				   second->Has_ExactSpawnNickname(first->Get_NetEntityId(), "Bern-Shared-A") &&
				   second->Has_ExactSpawnNickname(second->Get_NetEntityId(), "Bern-Shared-B")
			   ? PROBE_RESULT::PASS
			   : PROBE_RESULT::WAIT;
}

// 호출 위치 · main.
// 두 Bern 연결이 같은 플레이어 집합을 수신하는지 확인해 개인방 검증과 함께 공유 월드의 복제 동작을 검증한다.
static bool Run_BernSharedProof(const HARNESS_OPTIONS& options, string& error)
{
	const auto timeout = chrono::milliseconds(options.iTimeoutMilliseconds);
	auto first = Connect_Client(options, "Bern-Shared-A", WORLD_ID::BERN, CHARACTER_CLASS_ID::ARTIST, error);

	if (nullptr == first)
	{
		return false;
	}

	auto second = Connect_Client(options, "Bern-Shared-B", WORLD_ID::BERN, CHARACTER_CLASS_ID::WARLORD, error);

	// 판단 1. 두 번째 접속까지 만들어야 서로의 출현을 대조할 수 있다. 한 피어만 준비된 실행은 베른 공유 검증으로 인정하지 않는다.
	if (nullptr == second)
	{
		return false;
	}

	array clients{first.get(), second.get()};

	if (!Pump_Until(
			clients,
			timeout,
			"Bern shared simulation",
			error,
			Check_SharedBernPlayers,
			first.get(),
			second.get()))
	{
		return false;
	}

	cout << "[PASS] Bern clients converged on the same two-player "
			"shared snapshot\n";
	first->Close();
	second->Close();

	return true;
}

static PROBE_RESULT Check_BernTransferAdmission(string& probeError, CTestClient* client)
{
	if (client->Is_Rejected())
	{
		probeError = "Bern transfer client was rejected";
		return PROBE_RESULT::FAIL;
	}

	// 베른은 안내 NPC도 player snapshot에 싣는다. 입장 직후 이 연결만 인간 참가자인지 검사한다.
	return client->Is_Accepted() && client->Has_ExactHumanPlayerSnapshot({client->Get_NetEntityId()}) &&
				   client->Has_ExactSpawnNickname(client->Get_NetEntityId(), "Bern-To-Valtan")
			   ? PROBE_RESULT::PASS
			   : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_BernTransferGuideApproach(
	string& probeError, CTestClient* client, string_view VALTAN_GUIDE_PLACEMENT, float& guideX, float& guideZ)
{
	if (!client->Get_WorldEntityPositionByPlacement(VALTAN_GUIDE_PLACEMENT, guideX, guideZ))
	{
		probeError = "Bern transfer guide disappeared";
		return PROBE_RESULT::FAIL;
	}

	const float deltaX = client->Get_OwnPositionX() - guideX;
	const float deltaZ = client->Get_OwnPositionZ() - guideZ;
	const float distanceSquared = deltaX * deltaX + deltaZ * deltaZ;

	if (distanceSquared <= 8.41f)
	{
		return PROBE_RESULT::PASS;
	}

	probeError = "player=(" + to_string(client->Get_OwnPositionX()) + "," + to_string(client->Get_OwnPositionZ()) +
				 "), guide=(" + to_string(guideX) + "," + to_string(guideZ) +
				 "), distance=" + to_string(std::sqrt(distanceSquared));

	return PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_ValtanAdmission(string& probeError, CTestClient* client)
{
	if (client->Is_Rejected())
	{
		probeError = "Bern-to-Valtan transfer was rejected";
		return PROBE_RESULT::FAIL;
	}

	const bool hasAcceptedTarget = 2u == client->Get_AcceptanceCount() &&
								   WORLD_ID::VALTAN_ARENA == client->Get_CurrentWorld() &&
								   client->Has_OwnOnlyPlayerSnapshot();

	// 판단 1. 전송 뒤 첫 방의 승인만 있는 동안은 발탄 이동 성공을 판정할 수 없다. 목적지 월드의 별도 승인까지 기다린다.
	if (!hasAcceptedTarget)
	{
		probeError = "acceptances=" + to_string(client->Get_AcceptanceCount()) +
					 ", world=" + to_string(static_cast<unsigned>(client->Get_CurrentWorld())) + ", position=(" +
					 to_string(client->Get_OwnPositionX()) + "," + to_string(client->Get_OwnPositionZ()) + ")";
		return PROBE_RESULT::WAIT;
	}

	if (!client->Has_ExactSpawnNickname(client->Get_NetEntityId(), "Bern-To-Valtan"))
	{
		probeError = "Valtan spawn did not preserve the submitted nickname";
		return PROBE_RESULT::FAIL;
	}

	return PROBE_RESULT::PASS;
}

static PROBE_RESULT Check_ValtanMovement(
	string& probeError, CTestClient* client, float beforeCommandX, float beforeCommandZ, uint32_t beforeCommandTick)
{
	if (client->Is_Rejected())
	{
		probeError = "post-transfer gameplay command closed the session";
		return PROBE_RESULT::FAIL;
	}

	const float deltaX = client->Get_OwnPositionX() - beforeCommandX;
	const float deltaZ = client->Get_OwnPositionZ() - beforeCommandZ;
	probeError = "before=(" + to_string(beforeCommandX) + "," + to_string(beforeCommandZ) + "), current=(" +
				 to_string(client->Get_OwnPositionX()) + "," + to_string(client->Get_OwnPositionZ()) +
				 "), tick=" + to_string(client->Get_ServerTick()) + ", initialTick=" + to_string(beforeCommandTick);

	return client->Get_ServerTick() > beforeCommandTick + 10u && deltaX * deltaX + deltaZ * deltaZ > 0.01f &&
				   client->Has_OwnOnlyPlayerSnapshot()
			   ? PROBE_RESULT::PASS
			   : PROBE_RESULT::WAIT;
}

// 호출 위치 · main.
// Bern 안내 NPC를 거쳐 Valtan 입장을 승인받고 같은 연결로 이동·게임플레이 명령이 계속 반영되는지 폴링한다.
static bool Run_BernToValtanTransferProof(const HARNESS_OPTIONS& options, string& error)
{
	const auto timeout = chrono::milliseconds(options.iTimeoutMilliseconds);
	const auto transitionTimeout = timeout * 5;
	auto client = Connect_Client(options, "Bern-To-Valtan", WORLD_ID::BERN, CHARACTER_CLASS_ID::LANCE_MASTER, error);

	if (nullptr == client)
	{
		return false;
	}

	array clients{client.get()};

	// 판단 1. 먼저 베른 입장 상태를 확정한 후 NPC 전환을 보낸다. 최초 접속 실패와 발탄 이동 실패가 같은 원인으로 기록되지 않게 한다.
	if (!Pump_Until(clients, timeout, "Bern transfer admission", error, Check_BernTransferAdmission, client.get()))
	{
		return false;
	}

	constexpr string_view VALTAN_GUIDE_PLACEMENT = "npc.bern.beda.guide";
	float guideX = 0.f;
	float guideZ = 0.f;

	if (!client->Get_WorldEntityPositionByPlacement(VALTAN_GUIDE_PLACEMENT, guideX, guideZ))
	{
		error = "Bern transfer guide was not replicated";
		return false;
	}

	if (!client->Send_Move(1u, guideX, guideZ, error))
	{
		return false;
	}

	if (!Pump_Until(
			clients,
			transitionTimeout,
			"Bern transfer guide approach",
			error,
			Check_BernTransferGuideApproach,
			client.get(),
			VALTAN_GUIDE_PLACEMENT,
			guideX,
			guideZ))
	{
		return false;
	}

	if (!client->Send_ConfirmNpcEntry(2u, VALTAN_GUIDE_PLACEMENT, error))
	{
		return false;
	}

	if (!Pump_Until(
			clients,
			transitionTimeout,
			"Bern-to-Valtan accepted transition",
			error,
			Check_ValtanAdmission,
			client.get()))
	{
		return false;
	}

	const uint32_t beforeCommandTick = client->Get_ServerTick();
	const float beforeCommandX = client->Get_OwnPositionX();
	const float beforeCommandZ = client->Get_OwnPositionZ();

	/* The current Valtan spawn is on the boss deck. The old (20, -30)
		approach waypoint is disconnected from that deck, so Find_Path correctly
		rejects it. Probe a one-metre move on the admitted deck instead. */
	if (!client->Send_Move(2u, beforeCommandX + 1.f, beforeCommandZ, error))
	{
		return false;
	}

	if (!Pump_Until(
			clients,
			timeout,
			"post-transfer Valtan gameplay command",
			error,
			Check_ValtanMovement,
			client.get(),
			beforeCommandX,
			beforeCommandZ,
			beforeCommandTick))
	{
		return false;
	}

	cout << "[PASS] Bern-to-Valtan transfer retained the live session "
			"for post-transfer gameplay commands\n";
	client->Close();

	return true;
}

static PROBE_RESULT Check_KoukuEntryPrompts(
	string&, span<CTestClient*> clients, CTestClient* leader, NET_ENTITY_ID proposer)
{
	const uint32_t proposal = leader->Get_RaidPrompt().iProposalId;

	for (const CTestClient* client : clients)
	{
		const S2C_RAID_ENTRY_PROMPT& prompt = client->Get_RaidPrompt();

		if (proposal == 0u || prompt.iProposalId != proposal || prompt.eTarget != RAID_ENTRY_TARGET::KOUKUSAYDON ||
			prompt.iProposerNetEntityId != proposer)
		{
			return PROBE_RESULT::WAIT;
		}
	}

	return PROBE_RESULT::PASS;
}

static PROBE_RESULT Check_KoukuEntryVotes(string& probeError, span<CTestClient*> clients, uint32_t proposal)
{
	for (const CTestClient* client : clients)
	{
		const S2C_RAID_ENTRY_VOTE& vote = client->Get_RaidVote();

		// 판단 1. 같은 제안 ID의 투표가 전원 동의 외의 결과로 닫혔으면 파티 입장에 실패했다. 끝나지 않은 투표는 별도로 기다린다.
		if (vote.iProposalId == proposal && vote.bClosed && vote.eResult != RAID_ENTRY_VOTE_RESULT::ALL_ACCEPTED)
		{
			probeError = "Kouku entry vote did not accept all four sessions";
			return PROBE_RESULT::FAIL;
		}

		if (vote.iProposalId != proposal || !vote.bClosed || vote.iAccepted != 4u || vote.iTotal != 4u)
		{
			return PROBE_RESULT::WAIT;
		}
	}

	return PROBE_RESULT::PASS;
}

// 실제 4개 소켓의 투표·입장 응답만 사용. Client 렌더링 준비 완료는 보내지 않음.
// 호출 위치 · Run_BernPartyTransferProof.
// 리더가 쿠크 입장을 제안하고 각 실제 세션이 같은 제안에 응답하도록 한다. 모든 멤버가 받은 투표·월드 승인으로 입장을 확인한다.
static bool Enter_KoukuParty(const span<CTestClient*> clients, const chrono::milliseconds timeout, string& error)
{
	CTestClient* leader = clients.front();
	const NET_ENTITY_ID proposer = leader->Get_NetEntityId();

	// 판단 1. 각 클라이언트가 다음 승인의 목적지를 쿠크로 알고 있는 상태에서 리더가 NPC 상호작용을 시작한다. 기존 베른 승인을 전송 완료와 구분한다.
	for (CTestClient* client : clients)
	{
		client->Expect_Transfer(WORLD_ID::KOUKUSAYDON_ARENA);
	}

	if (!leader->Send_KoukuEntry("npc.bern.beda.guide", error))
	{
		return false;
	}

	if (!Pump_Until(
			clients,
			timeout,
			"Kouku four matching entry prompts",
			error,
			Check_KoukuEntryPrompts,
			clients,
			leader,
			proposer))
	{
		return false;
	}

	const uint32_t proposal = leader->Get_RaidPrompt().iProposalId;

	for (CTestClient* client : clients)
	{
		if (!client->Accept_RaidEntry(proposal, error))
		{
			return false;
		}
	}

	return Pump_Until(
		clients,
		timeout,
		"Kouku four accepted entry votes",
		error,
		Check_KoukuEntryVotes,
		clients,
		proposal);
}

static PROBE_RESULT Check_KoukuDebugPositions(string& probeError, span<CTestClient*> clients)
{
	for (size_t index = 0u; index < clients.size(); ++index)
	{
		const CTestClient* client = clients[index];
		const S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& result = client->Get_DebugPositionResult();

		// 판단 1. 요청 번호 20이 아닌 위치 응답은 이번 디버그 이동의 결과가 아니다. 각 참가자의 해당 응답을 받을 때까지 최종 좌표를 판정하지 않는다.
		if (result.iRequestSequence != 20u)
		{
			probeError = "Debug position reply pending for member " + to_string(index);
			return PROBE_RESULT::WAIT;
		}

		if (result.eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || result.eResult != DEBUG_TELEPORT_RESULT::ACCEPTED)
		{
			probeError = "Debug position rejected for member " + to_string(index) +
						 ", result=" + to_string(static_cast<unsigned>(result.eResult));
			return PROBE_RESULT::FAIL;
		}

		const float dx = client->Get_OwnPositionX() - result.fPositionX;
		const float dz = client->Get_OwnPositionZ() - result.fPositionZ;

		if (dx * dx + dz * dz > 0.25f)
		{
			probeError = "Debug position snapshot pending for member " + to_string(index) +
						 ", x=" + to_string(client->Get_OwnPositionX()) +
						 ", z=" + to_string(client->Get_OwnPositionZ());
			return PROBE_RESULT::WAIT;
		}
	}

	return PROBE_RESULT::PASS;
}

static PROBE_RESULT Check_KoukuBossSnapshots(string&, span<CTestClient*> clients, CTestClient* leader, string_view BOSS)
{
	// 판단 1. 보스 생성 또는 기존 보스 확인 결과를 받기 전에는 참가자 스냅숏에 있을 개체 번호가 확정되지 않았다. 먼저 생성 승인을 기다린다.
	if (!leader->Has_SpawnResult(BOSS, WORLD_ENTITY_SPAWN_RESULT::SPAWNED) &&
		!leader->Has_SpawnResult(BOSS, WORLD_ENTITY_SPAWN_RESULT::ALREADY_EXISTS))
	{
		return PROBE_RESULT::WAIT;
	}

	const NET_ENTITY_ID boss = leader->Get_PlacementEntity(BOSS);

	for (const CTestClient* client : clients)
	{
		if (boss == INVALID_NET_ENTITY_ID || client->Get_PlacementEntity(BOSS) != boss ||
			!client->Has_WorldEntity(boss) || client->Get_EntityHp(boss) == 0u)
		{
			return PROBE_RESULT::WAIT;
		}
	}

	return PROBE_RESULT::PASS;
}

static PROBE_RESULT Check_KoukuApproach(string&, span<CTestClient*> clients, NET_ENTITY_ID boss)
{
	for (const CTestClient* client : clients)
	{
		float x = 0.f;
		float z = 0.f;

		// 판단 1. 한 피어라도 해당 번호의 보스 좌표를 받지 못했으면 접근 거리를 계산할 수 없다. 그 경우는 이동 실패로 단정하지 않고 기다린다.
		if (!client->Get_WorldEntityPosition(boss, x, z))
		{
			return PROBE_RESULT::WAIT;
		}

		const float dx = client->Get_OwnPositionX() - x;
		const float dz = client->Get_OwnPositionZ() - z;

		if (dx * dx + dz * dz > 9.f)
		{
			return PROBE_RESULT::WAIT;
		}
	}

	return PROBE_RESULT::PASS;
}

static PROBE_RESULT Check_KoukuSkillDamage(
	string& probeError, span<CTestClient*> clients, NET_ENTITY_ID boss, CTestClient* leader, uint32_t beforeHp)
{
	size_t contributors = 0u;

	for (const CTestClient* client : clients)
	{
		contributors += client->Has_ProbeSkill() && client->Has_OwnDamageTo(boss) ? 1u : 0u;
	}

	probeError = "own skill/damage contributors=" + to_string(contributors);

	return contributors == 4u && leader->Get_EntityHp(boss) < beforeHp ? PROBE_RESULT::PASS : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_KoukuPatternAdmission(
	string& probeError, CTestClient* leader, NET_ENTITY_ID boss, uint32_t sourceRevision)
{
	const S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& result = leader->Get_PatternResult();

	if (result.iRequestSequence != 25u)
	{
		return PROBE_RESULT::WAIT;
	}

	if (result.eResult != KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED || result.iBossNetEntityId != boss ||
		result.iPinnedSourceRevision != sourceRevision || result.strResolvedPatternId != "KOUKUSAYDON_G1_PATTERN_6")
	{
		probeError = "published pattern was not admitted: " + result.strReason;
		return PROBE_RESULT::FAIL;
	}

	return PROBE_RESULT::PASS;
}

static PROBE_RESULT Check_KoukuIncomingDamage(string&, span<CTestClient*> clients)
{
	return ranges::any_of(clients, &CTestClient::Has_IncomingDamage) ? PROBE_RESULT::PASS : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_KoukuExitVotes(string&, span<CTestClient*> clients, CTestClient* leader)
{
	const uint32_t proposal = leader->Get_GateVote().iProposalId;

	for (const CTestClient* client : clients)
	{
		const S2C_GATE_PROGRESS_STATE& vote = client->Get_GateVote();

		if (proposal == 0u || vote.iProposalId != proposal || vote.bClosed ||
			vote.eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || vote.eKind != GATE_PROGRESS_KIND::EXIT || vote.iTotal != 4u)
		{
			return PROBE_RESULT::WAIT;
		}
	}

	return PROBE_RESULT::PASS;
}

static PROBE_RESULT Check_KoukuReturnToBern(string&, span<CTestClient*> clients)
{
	set<NET_ENTITY_ID> expected;

	for (const CTestClient* client : clients)
	{
		if (client->Get_AcceptanceCount() != 3u || client->Get_CurrentWorld() != WORLD_ID::BERN)
		{
			return PROBE_RESULT::WAIT;
		}

		expected.insert(client->Get_NetEntityId());
	}

	return expected.size() == 4u && Has_HumanSnapshots(clients, expected) ? PROBE_RESULT::PASS : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_RemainingBernPlayers(
	string&, span<CTestClient*> remaining, const set<NET_ENTITY_ID>& remainingIds)
{
	return Has_HumanSnapshots(remaining, remainingIds) ? PROBE_RESULT::PASS : PROBE_RESULT::WAIT;
}

// 호출 위치 · Run_BernPartyTransferProof.
// 네 세션에 서로 다른 디버그 위치를 설정하고 서버 권위 전투를 관측한다. 퇴장 투표와 Bern 복귀 뒤 연결 하나를 닫아 roster 변화를 확인한다.
static bool Run_KoukuCombatAndExit(
	const span<CTestClient*> clients, const chrono::milliseconds timeout, const uint32_t sourceRevision, string& error)
{
	CTestClient* leader = clients.front();
	constexpr string_view BOSS = "boss.koukusaydon.g1.saydon";
	cout << "[SETUP] Four distinct Debug positions near authored stage.sl04 and published boss spawn; "
			"not natural traversal, raid readiness or raid clear\n";

	for (size_t index = 0u; index < clients.size(); ++index)
	{
		cout << "[EVIDENCE] arena member=" << index << " playerId=" << clients[index]->Get_PlayerId()
			 << " netId=" << clients[index]->Get_NetEntityId() << " hp=" << clients[index]->Get_OwnHp()
			 << " x=" << clients[index]->Get_OwnPositionX() << " z=" << clients[index]->Get_OwnPositionZ() << '\n';

		if (!clients[index]->Send_DebugPosition(index, error))
		{
			return false;
		}
	}

	// 판단 1. 네 피어의 위치 변경이 각각 서버 응답으로 확인된 후 보스 접근과 공격을 시도한다. 이동 지연을 피해 판정 실패로 혼동하지 않는다.
	if (!Pump_Until(
			clients,
			timeout,
			"four typed Debug position approvals and server snapshots",
			error,
			Check_KoukuDebugPositions,
			clients))
	{
		return false;
	}

	for (size_t index = 0u; index < clients.size(); ++index)
	{
		cout << "[EVIDENCE] Debug position member=" << index
			 << " result=" << static_cast<unsigned>(clients[index]->Get_DebugPositionResult().eResult)
			 << " x=" << clients[index]->Get_OwnPositionX() << " z=" << clients[index]->Get_OwnPositionZ() << '\n';
	}

	if (!leader->Send_SpawnRequest(BOSS, error))
	{
		return false;
	}

	if (!Pump_Until(
			clients,
			timeout,
			"published Kouku boss on all four server snapshots",
			error,
			Check_KoukuBossSnapshots,
			clients,
			leader,
			BOSS))
	{
		return false;
	}

	const NET_ENTITY_ID boss = leader->Get_PlacementEntity(BOSS);
	const uint32_t beforeHp = leader->Get_EntityHp(boss);
	float bossX = 0.f;
	float bossZ = 0.f;

	if (!leader->Get_WorldEntityPosition(boss, bossX, bossZ))
	{
		error = "Kouku boss position missing";
		return false;
	}

	for (CTestClient* client : clients)
	{
		if (!client->Send_Move(21u, bossX, bossZ, error))
		{
			return false;
		}
	}

	if (!Pump_Until(
			clients,
			timeout * 3,
			"four players approach published Kouku boss",
			error,
			Check_KoukuApproach,
			clients,
			boss))
	{
		return false;
	}

	for (CTestClient* client : clients)
	{
		if (!client->Get_WorldEntityPosition(boss, bossX, bossZ) ||
			!client->Send_UseSkill(22u, CHARACTER_SELECT_DAMAGE_PROBE_SKILL_ID, bossX, bossZ, error))
		{
			return false;
		}
	}

	if (!Pump_Until(
			clients,
			timeout * 3,
			"four authoritative skills and attributed boss HP damage",
			error,
			Check_KoukuSkillDamage,
			clients,
			boss,
			leader,
			beforeHp))
	{
		return false;
	}

	// 게시 댄스 패턴의 실제 입력 시간 초과 피해를 관측. HP나 전투 조건을 직접 변경하지 않음.
	cout << "[SETUP] PLAY_SELECTED published KOUKUSAYDON_G1_PATTERN_6; sourceRevision=" << sourceRevision
		 << "; pose timeout uses the existing server damage rules\n";

	if (!leader->Send_KoukuDamagePattern(sourceRevision, error))
	{
		return false;
	}

	if (!Pump_Until(
			clients,
			timeout,
			"published pattern typed server approval",
			error,
			Check_KoukuPatternAdmission,
			leader,
			boss,
			sourceRevision))
	{
		return false;
	}

	if (!Pump_Until(
			clients,
			timeout * 4,
			"authoritative incoming damage event and player HP loss",
			error,
			Check_KoukuIncomingDamage,
			clients))
	{
		return false;
	}

	for (size_t index = 0u; index < clients.size(); ++index)
	{
		cout << "[EVIDENCE] member=" << index << " playerId=" << clients[index]->Get_PlayerId()
			 << " ownSkill=" << clients[index]->Has_ProbeSkill()
			 << " outgoingToBoss=" << clients[index]->Has_OwnDamageTo(boss)
			 << " incoming=" << clients[index]->Has_IncomingDamage() << " hp=" << clients[index]->Get_OwnHp()
			 << " death=" << clients[index]->Has_Died() << '\n';
	}

	cout << "[PASS] four-player authoritative combat after explicit Debug setup; bossHP " << beforeHp << " -> "
		 << leader->Get_EntityHp(boss) << '\n';
	cout << "[LIMIT] Death is observation-only; no forced kill, full gate clear or GUI proof\n";

	for (CTestClient* client : clients)
	{
		client->Expect_Transfer(WORLD_ID::BERN);
	}

	if (!leader->Send_ExitVote(error))
	{
		return false;
	}

	if (!Pump_Until(
			clients,
			timeout,
			"Kouku four exit vote participants",
			error,
			Check_KoukuExitVotes,
			clients,
			leader))
	{
		return false;
	}

	const uint32_t exitProposal = leader->Get_GateVote().iProposalId;

	for (CTestClient* client : clients)
	{
		if (!client->Accept_ExitVote(exitProposal, error))
		{
			return false;
		}
	}

	if (!Pump_Until(
			clients,
			timeout * 5,
			"Kouku exit accepted and four Bern human snapshots",
			error,
			Check_KoukuReturnToBern,
			clients))
	{
		return false;
	}

	for (size_t index = 0u; index < clients.size(); ++index)
	{
		cout << "[EVIDENCE] Bern return member=" << index << " playerId=" << clients[index]->Get_PlayerId()
			 << " netId=" << clients[index]->Get_NetEntityId()
			 << " acceptanceCount=" << clients[index]->Get_AcceptanceCount() << " hp=" << clients[index]->Get_OwnHp()
			 << '\n';
	}

	// 한 소켓 종료가 남은 세 명의 서버 스냅샷에서 실제 제거되는지 확인.
	clients.back()->Close();

	const span<CTestClient*> remaining = clients.first(clients.size() - 1u);
	set<NET_ENTITY_ID> remainingIds;

	for (const CTestClient* client : remaining)
	{
		remainingIds.insert(client->Get_NetEntityId());
	}

	if (!Pump_Until(
			remaining,
			timeout,
			"disconnected member removed from all remaining Bern snapshots",
			error,
			Check_RemainingBernPlayers,
			remaining,
			remainingIds))
	{
		return false;
	}

	cout << "[PASS] Kouku exit vote returned four real sessions to Bern; disconnect removed one\n";

	return true;
}

static PROBE_RESULT Check_PartyBernAdmission(string& probeError, span<CTestClient*> clients, size_t memberCount)
{
	set<NET_ENTITY_ID> expected;

	for (const CTestClient* client : clients)
	{
		// 판단 1. 파티원 한 명이라도 베른 입장을 거절당하면 전체 파티의 이동 표본이 성립하지 않는다. 남은 피어의 성공만으로 통과시키지 않는다.
		if (client->Is_Rejected())
		{
			probeError = "party member Bern admission rejected";
			return PROBE_RESULT::FAIL;
		}

		if (!client->Is_Accepted())
		{
			return PROBE_RESULT::WAIT;
		}

		expected.insert(client->Get_NetEntityId());
	}

	return expected.size() == memberCount && Has_HumanSnapshots(clients, expected) ? PROBE_RESULT::PASS
																				   : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_PartyInvite(string&, span<CTestClient*> clients, size_t index, CTestClient* leader)
{
	return clients[index]->Has_PartyInviteFrom(leader->Get_NetEntityId()) ? PROBE_RESULT::PASS : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_AcceptedPartyRoster(
	string&, span<CTestClient*> clients, size_t index, const vector<NET_ENTITY_ID>& roster)
{
	for (size_t member = 0u; member <= index; ++member)
	{
		if (!clients[member]->Has_ExactPartyRoster(roster))
		{
			return PROBE_RESULT::WAIT;
		}
	}

	return PROBE_RESULT::PASS;
}

static PROBE_RESULT Check_PartyGuideApproach(string&, CTestClient* leader, float& guideX, float& guideZ)
{
	const float dx = leader->Get_OwnPositionX() - guideX;
	const float dz = leader->Get_OwnPositionZ() - guideZ;

	return dx * dx + dz * dz <= 8.41f ? PROBE_RESULT::PASS : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_TransferredPartyRoster(
	string& probeError, span<CTestClient*> clients, WORLD_ID targetWorld, size_t memberCount)
{
	vector<NET_ENTITY_ID> targetRoster;

	for (const CTestClient* client : clients)
	{
		// 판단 1. 파티원 한 명에게라도 명시적인 이전 실패가 오면 명단을 더 기다리지 않는다. 전원 자리가 있는 시나리오에서 실패로 진단한다.
		if (client->Is_Rejected() || client->Has_PartyTransferFailure())
		{
			probeError = "party transfer rejected with available target capacity";
			return PROBE_RESULT::FAIL;
		}

		if (client->Get_AcceptanceCount() != 2u || client->Get_CurrentWorld() != targetWorld)
		{
			return PROBE_RESULT::WAIT;
		}

		targetRoster.push_back(client->Get_NetEntityId());
	}

	const set<NET_ENTITY_ID> expected(targetRoster.begin(), targetRoster.end());

	return expected.size() == memberCount && Has_PartySnapshots(clients, expected, targetRoster) ? PROBE_RESULT::PASS
																								 : PROBE_RESULT::WAIT;
}

static PROBE_RESULT Check_TransferredPartyMovement(
	string& probeError, span<CTestClient*> clients, const vector<pair<float, float>>& beforePositions)
{
	for (size_t index = 0u; index < clients.size(); ++index)
	{
		const float dx = clients[index]->Get_OwnPositionX() - beforePositions[index].first;
		const float dz = clients[index]->Get_OwnPositionZ() - beforePositions[index].second;

		if (dx * dx + dz * dz <= 0.01f)
		{
			probeError = "party member " + to_string(index) + " has not moved";
			return PROBE_RESULT::WAIT;
		}
	}

	return PROBE_RESULT::PASS;
}

// 호출 위치 · main.
// memberCount개의 Bern 연결로 초대·수락을 진행하고 서버 roster 순서와 리더를 확인한다. 선택한 레이드로 전환한 뒤에도 각 세션의 명령·roster를 검증한다.
static bool Run_BernPartyTransferProof(const HARNESS_OPTIONS& options, const size_t memberCount, string& error)
{
	const auto timeout = chrono::milliseconds(options.iTimeoutMilliseconds);
	const auto transitionTimeout = timeout * 5;
	const WORLD_ID targetWorld = options.isKoukuParty ? WORLD_ID::KOUKUSAYDON_ARENA : WORLD_ID::VALTAN_ARENA;
	const array classes{
		CHARACTER_CLASS_ID::LANCE_MASTER,
		CHARACTER_CLASS_ID::GUNSLINGER,
		CHARACTER_CLASS_ID::ARTIST,
		CHARACTER_CLASS_ID::WARLORD};

	// 판단 1. 시험할 직업 수만큼 서로 다른 참가자를 구성할 수 있고 최소 두 명이어야 파티 전환 뒤 전원 명단이 유지되는지 검사할 수 있다.
	if (memberCount < 2u || memberCount > classes.size())
	{
		return false;
	}

	vector<unique_ptr<CTestClient>> ownedClients;
	vector<CTestClient*> clients;

	for (size_t index = 0u; index < memberCount; ++index)
	{
		auto client = Connect_Client(
			options,
			"Party-" + to_string(memberCount) + "-" + to_string(index),
			WORLD_ID::BERN,
			options.isKoukuParty ? CHARACTER_CLASS_ID::LANCE_MASTER : classes[index],
			error);

		if (nullptr == client)
		{
			return false;
		}

		clients.push_back(client.get());
		ownedClients.push_back(std::move(client));
	}

	if (!Pump_Until(clients, timeout, "party Bern admission", error, Check_PartyBernAdmission, clients, memberCount))
	{
		return false;
	}

	CTestClient* leader = clients.front();
	vector<NET_ENTITY_ID> roster{leader->Get_NetEntityId()};

	for (size_t index = 1u; index < memberCount; ++index)
	{
		if (!leader->Send_PartyInvite(static_cast<uint32_t>(index), clients[index]->Get_NetEntityId(), error) ||
			!Pump_Until(clients, timeout, "party invite delivery", error, Check_PartyInvite, clients, index, leader) ||
			!clients[index]->Accept_PartyInvite(leader->Get_NetEntityId(), error))
		{
			return false;
		}

		roster.push_back(clients[index]->Get_NetEntityId());

		if (!Pump_Until(
				clients,
				timeout,
				"party roster after accept",
				error,
				Check_AcceptedPartyRoster,
				clients,
				index,
				roster))
		{
			return false;
		}
	}

	constexpr string_view GUIDE = "npc.bern.beda.guide";
	float guideX = 0.f;
	float guideZ = 0.f;

	if (!leader->Get_WorldEntityPositionByPlacement(GUIDE, guideX, guideZ) ||
		!leader->Send_Move(1u, guideX, guideZ, error))
	{
		error = "party leader could not resolve/approach Bern guide: " + error;
		return false;
	}

	if (!Pump_Until(
			clients,
			transitionTimeout,
			"party leader guide approach",
			error,
			Check_PartyGuideApproach,
			leader,
			guideX,
			guideZ) ||
		!(options.isKoukuParty ? Enter_KoukuParty(clients, timeout, error)
							   : leader->Send_ConfirmNpcEntry(1u, GUIDE, error)))
	{
		return false;
	}

	if (!Pump_Until(
			clients,
			transitionTimeout,
			"party target roster and leader preservation",
			error,
			Check_TransferredPartyRoster,
			clients,
			targetWorld,
			memberCount))
	{
		return false;
	}

	vector<pair<float, float>> beforePositions;

	for (CTestClient* client : clients)
	{
		beforePositions.emplace_back(client->Get_OwnPositionX(), client->Get_OwnPositionZ());

		if (!client->Send_Move(2u, client->Get_OwnPositionX() + 1.f, client->Get_OwnPositionZ(), error))
		{
			return false;
		}
	}

	if (!Pump_Until(
			clients,
			timeout,
			"post-transfer party gameplay commands",
			error,
			Check_TransferredPartyMovement,
			clients,
			beforePositions))
	{
		return false;
	}

	cout << "[PASS] " << memberCount
		 << "-member Bern party retained exact "
			"roster/leader and live commands after "
		 << (options.isKoukuParty ? "KoukuSaydon" : "Valtan") << " transfer\n";

	if (options.isKoukuParty)
	{
		return Run_KoukuCombatAndExit(clients, timeout, options.iKoukuSourceRevision, error);
	}

	return true;
}
NS_END
using namespace CharacterSelectIsolationHarnessDetail;

// 옵션을 검증하고 연출 기본 계약 검사 뒤 선택한 네트워크 시나리오를 실행한다. 잘못된 인수는 2, 네트워크 검사 실패는 1, 성공은 0을 반환한다.
int main(const int argumentCount, char** arguments)
{
	cout.setf(ios_base::unitbuf);
	HARNESS_OPTIONS options{};
	string error;

	// 판단 1. 실행 인자가 잘못되면 어떤 월드·파티 구성을 검사할지 정할 수 없다. 네트워크 초기화 전에 설정 오류를 반환한다.
	if (!Parse_Options(argumentCount, arguments, options, error))
	{
		cerr << "[FAILURE] " << error << '\n';
		return 2;
	}

	const int presentationFailures = Run_ClientPresentationPrimitiveContractTests();

	// 판단 2. 로컬 표현 계약이 실패했거나 이 검사만 요청한 실행이면 그 결과로 끝낸다. 서버 연결은 온라인 시나리오가 필요한 경우에만 준비한다.
	if (0 != presentationFailures || options.isPresentationContractOnly)
	{
		return presentationFailures;
	}

	const CWinsockScope winsock;

	// 판단 3. WinSock 2.2 초기화가 실패하면 실제 연결을 만들 수 없으므로 월드·파티 검사에 들어가지 않는다.
	if (!winsock.Is_Ready())
	{
		cerr << "[FAILURE] WSAStartup 2.2 failed\n";
		return 1;
	}

	bool passed;

	// 판단 4. 월드 입장 시나리오면 지정된 입장을 실행한다. 나머지는 파티 인원 지정 여부에 따라 베른 파티 이동 또는 기본 캐릭터 격리 경로를 따른다.
	if (options.isWorldEntry)
	{
		passed = Run_WorldEntries(options, error);
	}
	else if (options.iBernPartySize != 0u)
	{
		passed = Run_BernPartyTransferProof(options, options.iBernPartySize, error);
	}
	else
	{
		passed = Run_CharacterSelectIsolation(options, error) && Run_BernSharedProof(options, error) &&
				 (options.isG02IdentityFast || Run_BernToValtanTransferProof(options, error));
	}

	// 판단 5. 선택한 시나리오가 실패하면 수집한 구체적인 원인을 stderr에 남기고 자동 검증에 실패 종료 코드를 전달한다.
	if (!passed)
	{
		cerr << "[FAILURE] " << error << '\n';
		return 1;
	}

	cout << "failures : 0\n";

	return 0;
}
