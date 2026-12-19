#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "NetworkPresentationFiles.h"
#include "CharacterSelectionState.h"
#include "DataJson.h"
#include "PlayerSkillCatalog.h"
#include "CombatHUDViewModel.h"
#include "LevelTransitionService.h"
#include "ProjectDataRoot.h"
#include "ValtanPatternTree.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

#include <cwctype>

using namespace LostArk::Shared;

using namespace Client::NetworkPresentationFiles;

// text를 JSON 값 root으로 해석한다. 결과의 "schema", "formatVersion", "enabled" 필드를 확인한다.
#ifdef _DEBUG
string CNetworkManager::Resolve_DebugLocalServerHost()
{
	constexpr char OVERRIDE_PATH[] = "LocalServerEndpoint.user.json";
	ifstream input(OVERRIDE_PATH, std::ios::binary);

	if (!input)
	{
		return {};
	}

	const string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

	if (text.empty() || text.size() > 1024u)
	{
		return {};
	}

	Client::DATA_JSON_VALUE root;
	string error;

	// 판단 1. 개인 접속 설정은 파일을 읽은 것만으로 채택하지 않는다. JSON 형식과 스키마가 맞을 때만 주소 값을 사용한다.
	if (!Client::CDataJson::Parse(text, root, error) || !root.Is_Object() || 4u != root.Get_Object().size())
	{
		return {};
	}

	const Client::DATA_JSON_VALUE* schema = root.Find("schema");
	const Client::DATA_JSON_VALUE* formatVersion = root.Find("formatVersion");
	const Client::DATA_JSON_VALUE* enabled = root.Find("enabled");
	const Client::DATA_JSON_VALUE* host = root.Find("host");

	if (nullptr == schema || !schema->Is_String() || "lostark.local-server-endpoint" != schema->Get_String() ||
		nullptr == formatVersion || !formatVersion->Is_Number() || formatVersion->Was_FloatingPointToken() ||
		1.0 != formatVersion->Get_Number() || nullptr == enabled || !enabled->Is_Boolean() || !enabled->Get_Boolean() ||
		nullptr == host || !host->Is_String() || "127.0.0.1" != host->Get_String())
	{
		return {};
	}

	return host->Get_String();
}
#endif

// 수신 worker와 메인 스레드는 원시 프레임 큐에서 만난다.
// worker는 TCP 바이트를 완성된 프레임으로 조립해 큐에 넣는다.
// 메인 스레드는 프레임을 해석해 현재 월드의 복제 큐와 명령별 응답 큐에 전달한다.

// 처음 호출될 때 생성한 함수 지역 CNetworkManager 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · CBalanceTestPanel::Needs_FrameUpdate(BalanceTestPanel.cpp)
CNetworkManager& CNetworkManager::Get()
{
	static CNetworkManager instance;

	return instance;
}

string CNetworkManager::Resolve_ServerHost()
{
	// 직접 실행 시 팀 LAN 주소가 기본값이다. 별도 접속 환경을 지정한 프로세스는 그 host를 우선한다.
	constexpr char DEFAULT_SERVER_HOST[] = "192.0.2.9";
	constexpr char SERVER_HOST_ENVIRONMENT[] = "LOSTARK_SERVER_HOST";
	char configuredHost[64]{};
	const DWORD configuredLength = ::GetEnvironmentVariableA(
		SERVER_HOST_ENVIRONMENT,
		configuredHost,
		static_cast<DWORD>(std::size(configuredHost)));

	if (0u != configuredLength && configuredLength < std::size(configuredHost) &&
		"0.0.0.0" != string_view{configuredHost})
	{
		return configuredHost;
	}
#ifdef _DEBUG
	// 판단 1. 디버거의 명시적 host를 먼저 적용한다. Debug 단독 실행은 설정에서 선택한 경우에만 로컬 서버로 접속한다.
	if (const string localHost = Resolve_DebugLocalServerHost(); !localHost.empty())
	{
		return localHost;
	}
#endif
	return DEFAULT_SERVER_HOST;
}

string CNetworkManager::Resolve_MapEditorServerHost()
{
	// 맵 편집기와 제품 월드의 접속 주소는 Resolve_ServerHost에서 함께 정한다.
	// 로비의 기존 호출부는 이 진입점을 거쳐 같은 서버의 승인을 받는다.
	return Resolve_ServerHost();
}

// CMainApp이 메인 스레드에서 호출한다. 수신 스레드는 레벨이나 엔진 객체에 직접 접근하지 않는다.
void CNetworkManager::Update()
{
	m_SessionDiagnostic.Record_MainPump();

	// 판단 1. 수신 스레드가 실패를 알리면 연결을 한 번 정리하고 대기 중인 프레임 처리를 멈춘다.
	if (m_hasProtocolFailure.load())
	{
		if (INVALID_SOCKET != m_hServerSocket)
		{
			Fail_Protocol(m_iLastErrorCode.load());
		}

		return;
	}

	// 판단 2. 한 프레임의 처리량을 제한해 명령별 결과를 소비할 시간을 남긴다.
	for (size_t dispatched = 0u; dispatched < MAX_INBOUND_DISPATCH_PER_UPDATE; ++dispatched)
	{
		PACKET_FRAME frame;

		if (!Try_PopInboundFrame(frame))
		{
			break;
		}

		// 연결 종료 중 같은 큐를 비울 수 있다. 원시 큐의 잠금을 놓은 다음 본문을 해석한다.
		Handle_Frame(frame);

		if (m_hasProtocolFailure.load())
		{
			break;
		}
	}

	Pump_BalanceSnapshot();
}

bool CNetworkManager::Try_PopInboundFrame(PACKET_FRAME& frame)
{
	scoped_lock<std::mutex> lock{m_InboundMutex};

	// 판단 1. 목적지 큐가 가득 차도 앞 항목을 건너뛰지 않는다. 다음 Update에서 같은 항목부터 다시 본다.
	if (m_InboundFrames.empty() || !Has_DispatchCapacity(m_InboundFrames.front().ePacketType))
	{
		return false;
	}

	frame = std::move(m_InboundFrames.front());
	m_InboundFrames.pop_front();
	m_SessionDiagnostic.Record_RawQueueDepth(m_InboundFrames.size());

	return true;
}

// 인계 전 메인 스레드에서만 읽는다. 다음 패킷 종류에 따라 저장될 큐가 다르다.
bool CNetworkManager::Has_DispatchCapacity(const LostArk::Shared::PACKET_TYPE packetType) const
{
	using LostArk::Shared::PACKET_TYPE;

	switch (packetType)
	{
	case PACKET_TYPE::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT:
		return m_DebugTeleportResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_MARIO_RETURN_RESULT:
		return m_MarioReturnResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_ROOM_PING:
		return m_RoomPings.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_DEBUG_MARIO_JUMP_RESULT:
		return m_DebugMarioJumpResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_DEBUG_KILL_GATE_BOSSES_RESULT:
		return m_DebugKillGateBossesResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_SET_COOLDOWN_MODE_RESULT:
		return m_SetCooldownModeResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_MAHARAKA_AI_TUNING:
		return m_MaharakaAITuningResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_DEBUG_WORLD_PLAYBACK_RESULT:
		return m_DebugWorldPlaybackResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT:
		return m_DebugKoukuHudModeResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_DEBUG_SET_MADNESS_FORM_RESULT:
		return m_DebugMadnessFormResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_SET_VEHICLE_RIDING_RESULT:
		return m_VehicleRidingResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_SET_HONOR_TITLE_RESULT:
		return m_HonorTitleResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_WORLD_ENTITY_SPAWN_RESULT:
		return m_WorldEntitySpawnResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_CHARACTER_CLASS_CHANGE_RESULT:
		return m_CharacterClassChangeResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE:
		return m_ValtanTestLifecycleEvents.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT:
		return m_KoukuSaydonPatternTestResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE:
		return m_KoukuSaydonPatternTestLifecycleEvents.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT:
		return m_ValtanPatternFlowResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE:
		return m_ValtanPatternFlowLifecycleEvents.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_GATE_PROGRESS_STATE:
		return m_GateProgressStates.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_COLOSSEUM_QUEUE_STATE:
		return m_ColosseumQueueStates.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_RAID_MVP_RESULT:
		return m_RaidMvpResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_VALTAN_TEST_RESULT:
		// 발탄 test 결과의 두 소비자는 이 Update가 끝난 뒤에 실행된다.
		// 둘 중 어느 큐든 가득 찼다면 이 응답을 원시 FIFO의 맨 앞에 보관한다.
		return m_ValtanTestResults.size() < MAX_REVISION_CONTROL_QUEUE &&
			   m_ValtanPatternTestByIdResults.size() < MAX_REVISION_CONTROL_QUEUE;
	case PACKET_TYPE::S2C_WORLD_SNAPSHOT:
		if (!m_ReplicationEvents.empty() && Client::Can_CoalesceAdjacentReplicationEvents(
												m_ReplicationEvents.back().eType,
												Client::CLIENT_REPLICATION_EVENT_TYPE::WORLD_SNAPSHOT))
		{
			return true;
		}
		[[fallthrough]];
	case PACKET_TYPE::S2C_PLAYER_SPAWNED:
	case PACKET_TYPE::S2C_WORLD_ENTITY_SPAWNED:
	case PACKET_TYPE::S2C_COMBAT_OBJECT_SPAWNED:
	case PACKET_TYPE::S2C_COMBAT_OBJECT_PRESENTATION_EVENT:
	case PACKET_TYPE::S2C_WORLD_ENTITY_DESPAWNED:
	case PACKET_TYPE::S2C_COMBAT_OBJECT_DESPAWNED:
	case PACKET_TYPE::S2C_INVENTORY_SNAPSHOT:
	case PACKET_TYPE::S2C_RESTORE_CHARACTER_RESULT:
	case PACKET_TYPE::S2C_UPGRADE_EQUIPMENT_RESULT:
	case PACKET_TYPE::S2C_CAPTURE_CHARACTER_RESULT:
	case PACKET_TYPE::S2C_PARTY_INVITE_RECEIVED:
	case PACKET_TYPE::S2C_KOUKUSAYDON_RAID_STATE:
	case PACKET_TYPE::S2C_KOUKUSAYDON_BUNDLE_STATE:
	case PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY:
	case PACKET_TYPE::S2C_INTERACT_PROMPT:
	case PACKET_TYPE::S2C_PARTY_ROSTER:
	case PACKET_TYPE::S2C_COLOSSEUM_MATCH_STATE:
	case PACKET_TYPE::S2C_PARTY_TRANSFER_RESULT:
	case PACKET_TYPE::S2C_RAID_ENTRY_PROMPT:
	case PACKET_TYPE::S2C_RAID_ENTRY_VOTE:
	case PACKET_TYPE::S2C_GUIDE_PROMPT:
	case PACKET_TYPE::S2C_GUIDE_STATE:
	case PACKET_TYPE::S2C_CHAT:
	case PACKET_TYPE::S2C_WORLD_DESTRUCTION_FULL_SYNC:
	case PACKET_TYPE::S2C_ENCOUNTER_PROP_SYNC:
	case PACKET_TYPE::S2C_WORLD_DESTRUCTION_DELTA:
	case PACKET_TYPE::S2C_PLAYER_DESPAWNED:
		return m_ReplicationEvents.size() < MAX_REPLICATION_EVENT_QUEUE;
	default:
		// 입장·revision 패킷은 명령별 큐에 추가하지 않는다.
		// 이전 월드 큐가 가득 차 있어도 ENTER_ACCEPTED가 새 세대를 열고 해당 큐를 비울 수 있어야 한다.
		return true;
	}
}
// 직접 호출 위치 · CLevel_Lobby::Submit_PendingNetworkEntry(Level_Lobby.cpp), CNetworkManager::Connect_To_Server(NetworkManager.h).
bool CNetworkManager::Connect_To_Server(const string_view host, const uint16_t port)
{
	if (Is_Connected())
	{
		return true;
	}

	// 판단 1. 새 접속을 명시적으로 시작할 때만 직전 세션의 종료 사유를 초기화한다.
	// 이전 worker와 소켓을 회수한 뒤 새 세션 진단을 시작한다.
	if (INVALID_SOCKET != m_hServerSocket || m_ReceiveThread.joinable())
	{
		Close_ServerConnection();
	}

	m_SessionDiagnostic.Begin_Attempt(host, port, LostArk::Shared::NETWORK_PROTOCOL_VERSION);

	if (!m_isWinSocketInitialized)
	{
		m_iLastErrorCode = WSANOTINITIALISED;
		m_SessionDiagnostic.Record_Terminal(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
			WSANOTINITIALISED,
			LostArk::Shared::PACKET_TYPE::INVALID,
			"WinSock was not initialized before connect.");
		return false;
	}

	if (host.empty() || host.size() > 63u || 0u == port)
	{
		m_iLastErrorCode = WSAEINVAL;
		m_SessionDiagnostic.Record_Terminal(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
			WSAEINVAL,
			LostArk::Shared::PACKET_TYPE::INVALID,
			"Server host or port was invalid.");
		return false;
	}

	m_hServerSocket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	if (INVALID_SOCKET == m_hServerSocket)
	{
		m_iLastErrorCode = ::WSAGetLastError();
		m_SessionDiagnostic.Record_Terminal(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
			m_iLastErrorCode.load(),
			LostArk::Shared::PACKET_TYPE::INVALID,
			"TCP socket creation failed.");
		return false;
	}

	sockaddr_in serverAddress{};
	serverAddress.sin_family = AF_INET;

	const string hostText{host};

	if ("localhost" == hostText)
	{
		serverAddress.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
	}
	else if (1 != ::InetPtonA(AF_INET, hostText.c_str(), &serverAddress.sin_addr))
	{
		m_iLastErrorCode = WSAEINVAL;
		m_SessionDiagnostic.Record_Terminal(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
			WSAEINVAL,
			LostArk::Shared::PACKET_TYPE::INVALID,
			"Server host was not an IPv4 address or localhost.");
		Close_ServerConnection();
		return false;
	}

	serverAddress.sin_port = ::htons(port);

	u_long nonBlocking = 1;

	if (SOCKET_ERROR == ::ioctlsocket(m_hServerSocket, FIONBIO, &nonBlocking))
	{
		m_iLastErrorCode = ::WSAGetLastError();
		m_SessionDiagnostic.Record_Terminal(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
			m_iLastErrorCode.load(),
			LostArk::Shared::PACKET_TYPE::INVALID,
			"Could not enable non-blocking connect mode.");
		Close_ServerConnection();
		return false;
	}

	const int connectResult =
		::connect(m_hServerSocket, reinterpret_cast<const sockaddr*>(&serverAddress), sizeof(serverAddress));

	if (SOCKET_ERROR == connectResult)
	{
		const int connectError = ::WSAGetLastError();

		if (WSAEWOULDBLOCK != connectError)
		{
			m_iLastErrorCode = connectError;
			m_SessionDiagnostic.Record_Terminal(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
				connectError,
				LostArk::Shared::PACKET_TYPE::INVALID,
				"connect() failed before the socket became writable.");
			Close_ServerConnection();
			return false;
		}

		fd_set writableSockets;

		FD_ZERO(&writableSockets);
		FD_SET(m_hServerSocket, &writableSockets);
		fd_set errorSockets;

		FD_ZERO(&errorSockets);
		FD_SET(m_hServerSocket, &errorSockets);
		timeval timeout{};
		timeout.tv_sec = 1;
		timeout.tv_usec = 500000;

		const int selectResult = ::select(0, nullptr, &writableSockets, &errorSockets, &timeout);

		if (selectResult <= 0)
		{
			m_iLastErrorCode = 0 == selectResult ? WSAETIMEDOUT : ::WSAGetLastError();
			m_SessionDiagnostic.Record_Terminal(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
				m_iLastErrorCode.load(),
				LostArk::Shared::PACKET_TYPE::INVALID,
				0 == selectResult ? "Connect did not complete within 1500 ms."
								  : "select() failed while waiting for connect.");
			Close_ServerConnection();
			return false;
		}

		int socketError = 0;
		int socketErrorSize = sizeof(socketError);

		if (SOCKET_ERROR == ::getsockopt(
								m_hServerSocket,
								SOL_SOCKET,
								SO_ERROR,
								reinterpret_cast<char*>(&socketError),
								&socketErrorSize) ||
			0 != socketError)
		{
			m_iLastErrorCode = 0 != socketError ? socketError : ::WSAGetLastError();
			m_SessionDiagnostic.Record_Terminal(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
				m_iLastErrorCode.load(),
				LostArk::Shared::PACKET_TYPE::INVALID,
				"Connected socket reported SO_ERROR.");
			Close_ServerConnection();
			return false;
		}
	}

	nonBlocking = 0;

	if (SOCKET_ERROR == ::ioctlsocket(m_hServerSocket, FIONBIO, &nonBlocking))
	{
		m_iLastErrorCode = ::WSAGetLastError();
		m_SessionDiagnostic.Record_Terminal(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
			m_iLastErrorCode.load(),
			LostArk::Shared::PACKET_TYPE::INVALID,
			"Could not restore blocking socket mode after connect.");
		Close_ServerConnection();
		return false;
	}

	// 짧은 이동 입력이 다른 송신 데이터나 지연 ACK를 기다리지 않게 TCP_NODELAY를 설정한다.
	const int noDelay = 1;

	if (SOCKET_ERROR == ::setsockopt(
							m_hServerSocket,
							IPPROTO_TCP,
							TCP_NODELAY,
							reinterpret_cast<const char*>(&noDelay),
							sizeof(noDelay)))
	{
		m_iLastErrorCode = ::WSAGetLastError();
		m_SessionDiagnostic.Record_Terminal(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
			m_iLastErrorCode.load(),
			LostArk::Shared::PACKET_TYPE::INVALID,
			"Could not enable TCP_NODELAY for gameplay input.");
		Close_ServerConnection();
		return false;
	}

	sockaddr_in localAddress{};
	int localAddressLength = sizeof(localAddress);
	char localAddressText[INET_ADDRSTRLEN]{};

	if (0 == ::getsockname(m_hServerSocket, reinterpret_cast<sockaddr*>(&localAddress), &localAddressLength) &&
		nullptr != ::InetNtopA(
					   AF_INET,
					   &localAddress.sin_addr,
					   localAddressText,
					   static_cast<DWORD>(std::size(localAddressText))))
	{
		m_SessionDiagnostic.Record_LocalEndpoint(
			string{localAddressText} + ":" + std::to_string(::ntohs(localAddress.sin_port)));
	}
	else
	{
		// 로컬 주소는 양쪽 진단 로그의 연결을 맞추기 위한 부가 정보다.
		// getsockname 등 진단 조회에 실패해도 이미 연결된 게임 소켓은 유지한다.
		m_SessionDiagnostic.Record_LocalEndpoint("unavailable");
	}

	m_StreamParser.Reset();
	m_iLastErrorCode.store(0);
	m_hasProtocolFailure.store(false);
	m_isReceiveRunning.store(true);
	// 수신 worker를 시작하기 전에 연결 성공을 기록한다.
	// 연결 직후 FIN/RST가 와도 JSONL에서 연결과 종료 순서를 추적할 수 있다.
	m_SessionDiagnostic.Record_Event("connect.succeeded");
	m_ReceiveThread = thread(&CNetworkManager::Receive_Loop, this, m_hServerSocket);

	return true;
}

// m_ReplicationEvents에서 가장 먼저 도착한 결과를 event에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_ReplicationEvent(Client::CLIENT_REPLICATION_EVENT& event)
{
	// 판단 1. m_ReplicationEvents에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_ReplicationEvents.empty())
	{
		return false;
	}

	event = std::move(m_ReplicationEvents.front());
	m_ReplicationEvents.pop_front();
	m_SessionDiagnostic.Record_EventQueueDepth(m_ReplicationEvents.size());

	return true;
}

bool CNetworkManager::Initialize()
{
	// 판단 1. m_isWinSocketInitialized 조건이 켜진 경우 true를 반환한다. true 값을 m_isWinSocketInitialized에 기록한다.
	if (m_isWinSocketInitialized)
	{
		return true;
	}

	WSADATA winSockData{};
	const int result = ::WSAStartup(MAKEWORD(2, 2), &winSockData);

	if (0 != result)
	{
		m_iLastErrorCode = result;
		return false;
	}

	const bool isVersionSupported = 2 == LOBYTE(winSockData.wVersion) && 2 == HIBYTE(winSockData.wVersion);

	if (!isVersionSupported)
	{
		m_iLastErrorCode = WSAVERNOTSUPPORTED;
		::WSACleanup();
		return false;
	}

	m_isWinSocketInitialized = true;
	m_iLastErrorCode = 0;

	return true;
}

// m_isWinSocketInitialized를 false로 되돌린다.
void CNetworkManager::Shutdown()
{
	Close_ServerConnection();

	if (!m_isWinSocketInitialized)
	{
		return;
	}

	::WSACleanup();
	m_isWinSocketInitialized = false;
}

// 이미 해석한 두 표본을 합칠 때만 사용한다. 상태는 최신 값이지만 개별 피해와 보스 사건은 한 틱에만 있다.
template <typename TEvent> static void Carry_SnapshotEvents(vector<TEvent>& older, vector<TEvent>& newer)
{
	// 판단 1. 앞 표본에 사건이 없으면 이번 표본은 그대로 둔다. 상한은 이월할 때만 적용한다.
	if (older.empty())
	{
		return;
	}

	newer.insert(newer.begin(), std::make_move_iterator(older.begin()), std::make_move_iterator(older.end()));

	// 판단 2. 오래된 사건부터 지워 종류별로 최근 256개를 원래 순서대로 남긴다.
	constexpr size_t MAX_CARRIED_TICK_EVENTS = 256u;

	if (newer.size() > MAX_CARRIED_TICK_EVENTS)
	{
		newer.erase(newer.begin(), newer.begin() + (newer.size() - MAX_CARRIED_TICK_EVENTS));
	}
}

// 파싱을 끝낸 메시지를 현재 레벨이 소비할 때까지 메인 스레드의 FIFO에 보관한다.
bool CNetworkManager::Enqueue_ReplicationEvent(Client::CLIENT_REPLICATION_EVENT&& event)
{
	// 판단 1. 로딩 중에는 복제를 소비할 레벨이 없어 30Hz 월드 표본이 쌓인다. 서로 이웃한 표본은 최신 상태에 합친다.
	// 스폰·디스폰·지형 파괴 이벤트를 가로질러 병합하면 월드 객체의 생성 순서가 깨진다.
	if (!m_ReplicationEvents.empty() &&
		Client::Can_CoalesceAdjacentReplicationEvents(m_ReplicationEvents.back().eType, event.eType))
	{
		auto& previous = m_ReplicationEvents.back();

		Carry_SnapshotEvents(previous.WorldSnapshot.DamageEvents, event.WorldSnapshot.DamageEvents);
		Carry_SnapshotEvents(previous.WorldSnapshot.BossCombatEvents, event.WorldSnapshot.BossCombatEvents);
		previous = std::move(event);
		m_SessionDiagnostic.Record_EventQueueDepth(m_ReplicationEvents.size());
		return true;
	}

	// 판단 2. 교체할 수 없는 사건은 순서를 지켜야 한다. 상한을 넘기면 조용히 버리지 않고 연결 실패를 기록한다.
	if (m_ReplicationEvents.size() >= MAX_REPLICATION_EVENT_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			LostArk::Shared::PACKET_TYPE::INVALID,
			"Replication event queue reached its 4096-event bound.");
		return false;
	}

	m_ReplicationEvents.push_back(std::move(event));
	m_SessionDiagnostic.Record_EventQueueDepth(m_ReplicationEvents.size());

	return true;
}

// 호출 위치 · CNetworkManager::Update
// m_InboundFrames에 보관한 항목을 비운다. 입력 reason와 errorCode, triggeringPacket를 m_SessionDiagnostic.Record_Terminal에 전달한다.
void CNetworkManager::Fail_Protocol(
	const int errorCode,
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
	const LostArk::Shared::PACKET_TYPE triggeringPacket,
	const string_view detail)
{
	m_iLastErrorCode.store(errorCode);
	m_SessionDiagnostic.Record_Terminal(reason, errorCode, triggeringPacket, detail);
	m_hasProtocolFailure.store(true);
	m_isReceiveRunning.store(false);

	const SOCKET socketToClose = m_hServerSocket;

	m_hServerSocket = INVALID_SOCKET;

	if (INVALID_SOCKET != socketToClose)
	{
		::shutdown(socketToClose, SD_BOTH);
		::closesocket(socketToClose);
	}

	if (m_ReceiveThread.joinable() && m_ReceiveThread.get_id() != std::this_thread::get_id())
	{
		m_ReceiveThread.join();
	}

	{
		scoped_lock lock{m_InboundMutex};

		m_InboundFrames.clear();
		m_SessionDiagnostic.Record_RawQueueDepth(0u);
	}
	m_StreamParser.Reset();
	Reset_WorldInboundState();
}

// 월드 진입 요청을 보낸 뒤, 새 승인을 수락할 때, 연결을 닫을 때 호출한다.
// 이전 레벨의 복제 소비자는 세대 불일치로 새 큐를 건너뛴다. 명령별 대기 결과도 이 경계에서 비운다.
void CNetworkManager::Reset_WorldInboundState()
{
	m_iWorldInboundGeneration =
		(numeric_limits<uint64_t>::max)() == m_iWorldInboundGeneration ? 1u : m_iWorldInboundGeneration + 1u;
	m_ReplicationEvents.clear();
	m_SessionDiagnostic.Record_EventQueueDepth(0u);
	m_DebugTeleportResults.clear();
	m_DebugMarioJumpResults.clear();
	m_MarioReturnResults.clear();
	m_RoomPings.clear();
	m_DebugKillGateBossesResults.clear();
	m_SetCooldownModeResults.clear();
	m_BalanceResults.clear();
	m_BalanceEntries.clear();
	m_BalanceStagingEntries.clear();
	m_BalanceNumericRevision = {};
	m_BalanceStagingRevision = {};
	m_BalanceExpectedRevision = {};
	m_iBalancePendingQuery = m_iBalanceNextPage = m_iBalancePageCount = 0u;
	m_bBalanceRefreshRequested = true;
	Client::CPlayerSkillCatalog::Apply_ServerNumericSnapshot({});
	Client::CCombatHUDViewModel::Get().Apply_ServerNumericSnapshot({});
	m_DebugWorldPlaybackResults.clear();
	m_MaharakaAITuningResults.clear();
	m_DebugMadnessFormResults.clear();
	m_VehicleRidingResults.clear();
	m_HonorTitleResults.clear();
	m_GateProgressStates.clear();
	m_ColosseumQueueStates.clear();
	m_ColosseumMatchState = {};
	m_iColosseumStateReceivedMs = 0u;
	m_RaidMvpResults.clear();
	m_DebugKoukuHudModeResults.clear();
	m_WorldEntitySpawnResults.clear();
	// 같은 소켓에서 ENTER_ACCEPTED는 이전 방의 명령·응답 뒤에 도착한다.
	// 이 순서가 달라지면 지연된 스폰 응답을 식별할 요청 토큰을 서버가 패킷에 되돌려 주어야 한다.
	m_WorldEntitySpawnRequests.clear();
	m_CharacterClassChangeResults.clear();
	m_ValtanTestResults.clear();
	m_ValtanPatternTestByIdResults.clear();
	m_ValtanTestLifecycleEvents.clear();
	m_KoukuSaydonPatternTestResults.clear();
	m_KoukuSaydonPatternTestLifecycleEvents.clear();
	m_ValtanPatternFlowResults.clear();
	m_ValtanPatternFlowLifecycleEvents.clear();
	m_pStagedPresentationAdmission.reset();
	m_GameplayRevisionState = {};
	m_ValtanDecisionTraceState = {};
	m_hasPendingEnterAccepted = false;
	m_PendingEnterAccepted = {};
	m_hasPendingEnterRejected = false;
	m_PendingEnterRejected = {};
	m_iLocalPlayerId = LostArk::Shared::INVALID_PLAYER_ID;
	m_iLocalNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	m_eWorldId = LostArk::Shared::WORLD_ID::END;
	m_eLocalCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	m_hasLocalSpawn = false;
	m_LocalSpawn = {};
}

// 직접 호출 · CValtanTuningCommandService::Submit_Candidate(ValtanTuningCommandService.cpp)
// 입력 status와 currentArtifacts, currentReceipt를 CapturePresentationArtifactBaseline에 전달한다.
CNetworkManager::PRESENTATION_CANDIDATE_PREFLIGHT_RESULT CNetworkManager::Preflight_PresentationCandidate(
	const LostArk::Shared::GameplayDataRevision& candidateRevision,
	const uint32_t requiredPresentationLaneMask,
	string& status) const
{
#if !defined(_DEBUG)
	(void)candidateRevision;
	(void)requiredPresentationLaneMask;
	status = "Release Client does not initiate presentation revision transactions.";
	return PRESENTATION_CANDIDATE_PREFLIGHT_RESULT::REJECTED;
#else
	vector<PRESENTATION_ARTIFACT_BASELINE> currentArtifacts;
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT currentReceipt;
	if (!CapturePresentationArtifactBaseline(currentArtifacts, currentReceipt, status))
	{
		return PRESENTATION_CANDIDATE_PREFLIGHT_RESULT::REJECTED;
	}
	if (ValidateCurrentCandidatePresentationGeneration(
			candidateRevision,
			requiredPresentationLaneMask,
			currentReceipt.PresentationGenerationId,
			currentArtifacts,
			status))
	{
		return PRESENTATION_CANDIDATE_PREFLIGHT_RESULT::CURRENT_GENERATION_READY;
	}
	return PRESENTATION_CANDIDATE_PREFLIGHT_RESULT::REJECTED;
#endif
}

// m_InboundFrames에 보관한 항목을 비운다.
void CNetworkManager::Close_ServerConnection()
{
	if (0u != m_SessionDiagnostic.Get_Snapshot().iConnectionGeneration)
	{
		m_SessionDiagnostic.Record_Event("connection.close-requested");
	}

	m_isReceiveRunning.store(false);

	const SOCKET socketToClose = m_hServerSocket;

	m_hServerSocket = INVALID_SOCKET;

	if (INVALID_SOCKET != socketToClose)
	{
		::shutdown(socketToClose, SD_BOTH);
		::closesocket(socketToClose);
	}

	// 판단 1. 수신 스레드가 소켓을 기다릴 수 있어 소켓 종료를 먼저 처리하고 실제로 시작한 스레드만 합류한다.
	if (m_ReceiveThread.joinable())
	{
		m_ReceiveThread.join();
	}

	{
		scoped_lock lock{m_InboundMutex};

		m_InboundFrames.clear();
		m_SessionDiagnostic.Record_RawQueueDepth(0u);
	}

	m_StreamParser.Reset();
	Reset_WorldInboundState();
	m_hasProtocolFailure.store(false);
}

// 서버 소켓이 유효하고 수신 루프가 실행 중이라는 두 조건이 충족돼야 연결 중으로 판정한다.
bool CNetworkManager::Is_Connected() const
{
	return INVALID_SOCKET != m_hServerSocket && m_isReceiveRunning.load();
}

int CNetworkManager::Get_LastErrorCode() const
{
	return m_iLastErrorCode.load();
}

// 직접 호출 · RecordRenderFailure(ClientDiagnostics.cpp)
// 입력 eventName와 detail를 m_SessionDiagnostic.Record_Event에 전달한다.
void CNetworkManager::Record_SessionEvent(const string_view eventName, const string_view detail)
{
	m_SessionDiagnostic.Record_Event(eventName, detail);
}

// 직접 호출 · CLevelTransitionService::Report_Recovery(LevelTransitionService.cpp)
// 입력 reason와 source, detail를 m_SessionDiagnostic.Record_Recovery에 전달한다.
void CNetworkManager::Record_SessionRecovery(
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason, const string_view source, const string_view detail)
{
	m_SessionDiagnostic.Record_Recovery(reason, source, detail);
}

// 직접 호출 · CLevelTransitionService::Report_Recovery(LevelTransitionService.cpp)
// reason, wsaError, triggeringPacket, detail를 m_SessionDiagnostic의 Record_Terminal에 넘겨 그 결과를 반환한다.
bool CNetworkManager::Record_SessionTerminal(
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
	const int wsaError,
	const LostArk::Shared::PACKET_TYPE triggeringPacket,
	const string_view detail)
{
	return m_SessionDiagnostic.Record_Terminal(reason, wsaError, triggeringPacket, detail);
}

// 이 객체에 저장된 m_iLocalPlayerId 값을 반환한다.
LostArk::Shared::PLAYER_ID CNetworkManager::Get_LocalPlayerId() const
{
	return m_iLocalPlayerId;
}

// 이 객체에 저장된 m_iLocalNetEntityId 값을 반환한다.
LostArk::Shared::NET_ENTITY_ID CNetworkManager::Get_LocalEntityId() const
{
	return m_iLocalNetEntityId;
}

// 이 객체에 저장된 m_eLocalCharacterClass 값을 반환한다.
CHARACTER_CLASS_ID
CNetworkManager::Get_LocalCharacterClass() const
{
	return m_eLocalCharacterClass;
}

// m_LocalSpawn 값을 인자 outSpawn에 기록한다.
bool CNetworkManager::Try_Get_LocalSpawn(LostArk::Shared::S2C_PLAYER_SPAWNED& outSpawn) const
{
	if (!m_hasLocalSpawn)
	{
		return false;
	}

	outSpawn = m_LocalSpawn;

	return true;
}

bool CNetworkManager::Enqueue_InboundFrame(LostArk::Shared::PACKET_FRAME&& frame)
{
	scoped_lock<std::mutex> lock{m_InboundMutex};

	// 판단 1. 수신 큐가 밀렸을 때만 연속한 마지막 월드 표본을 교체한다.
	// worker는 페이로드를 해석하지 않아 교체한 표본의 개별 피격·보스 이벤트를 이 단계에서 이월할 수 없다.
	// 원시 큐가 30개 미만이면 그대로 전달해 메인 스레드가 이벤트를 보관하며 병합하게 한다.
	constexpr size_t INBOUND_SNAPSHOT_COALESCE_DEPTH = 30u;

	if (m_InboundFrames.size() >= INBOUND_SNAPSHOT_COALESCE_DEPTH &&
		Client::Can_CoalesceAdjacentInboundFrames(m_InboundFrames.back().ePacketType, frame.ePacketType))
	{
		m_InboundFrames.back() = std::move(frame);
		m_SessionDiagnostic.Record_RawSnapshotCoalesced();
		m_SessionDiagnostic.Record_InboundFrame(m_InboundFrames.back().ePacketType, m_InboundFrames.size());
		return true;
	}

	// 판단 2. 교체할 수 없고 빈자리도 없으면 수신을 중단한다. 연결 정리는 메인 스레드가 맡는다.
	if (m_InboundFrames.size() >= MAX_INBOUND_FRAME_QUEUE)
	{
		m_iLastErrorCode.store(WSAENOBUFS);
		m_SessionDiagnostic.Record_Terminal(
			SESSION_DIAGNOSTIC_REASON::CLIENT_RAW_QUEUE_OVERFLOW,
			WSAENOBUFS,
			frame.ePacketType,
			"Inbound raw frame queue reached its 4096-frame bound.");
		m_hasProtocolFailure.store(true);
		m_isReceiveRunning.store(false);
		return false;
	}

	m_InboundFrames.push_back(std::move(frame));
	m_SessionDiagnostic.Record_InboundFrame(m_InboundFrames.back().ePacketType, m_InboundFrames.size());

	return true;
}

// 콜백 참조 위치 · CNetworkManager::Connect_To_Server(NetworkManager.cpp)에서 이 멤버 함수의 주소를 전달한다.
void CNetworkManager::Receive_Loop(const SOCKET serverSocket)
{
	// 이 worker는 연결을 열 때 넘겨받은 소켓 하나를 읽는다.
	// recv 한 번에 헤더 일부만 오거나 여러 패킷이 함께 올 수 있어 스트림 파서가 미완성 바이트를 보관한다.
	// 현재 버퍼에서 완료된 프레임을 도착 순서대로 꺼낸다.
	// 메인 스레드가 typed 메시지를 해석할 때까지 소유권을 원시 FIFO에 넘긴다.

	array<uint8_t, 4096> receiveBuffer{};

	// 판단 1. 메인 스레드가 종료를 요청하면 worker는 다음 반복을 시작하지 않는다.
	while (m_isReceiveRunning.load())
	{
		// recv가 돌려준 길이만 아래 파서에 넘긴다. 수신 버퍼는 다음 반복에서 재사용한다.
		const int receiveByteCount = ::recv(
			serverSocket,
			reinterpret_cast<char*>(receiveBuffer.data()),
			static_cast<int>(receiveBuffer.size()),
			0);

		// 판단 1-1. recv가 0이면 상대가 순서대로 연결을 닫은 상태다. 로컬 종료가 진행 중인 경우는 별도로 구별한다.
		if (0 == receiveByteCount)
		{
			if (m_isReceiveRunning.load())
			{
				m_SessionDiagnostic.Record_Terminal(
					SESSION_DIAGNOSTIC_REASON::CLIENT_PEER_CLOSED,
					0,
					PACKET_TYPE::INVALID,
					"Server completed an orderly TCP close (FIN).");
			}

			break;
		}

		// 소켓 오류와 로컬 shutdown은 둘 다 대기 중인 recv를 깨울 수 있다.
		if (SOCKET_ERROR == receiveByteCount)
		{
			const int errorCode = ::WSAGetLastError();

			// 로컬 종료 중에는 이미 정해진 종료 사유를 수신 오류로 덮어쓰지 않는다.
			if (m_isReceiveRunning.load())
			{
				m_iLastErrorCode.store(errorCode);
				m_SessionDiagnostic.Record_Terminal(
					SESSION_DIAGNOSTIC_REASON::CLIENT_RECEIVE_ERROR,
					errorCode,
					PACKET_TYPE::INVALID,
					"recv() failed while the connection was active.");
			}

			break;
		}

		// 이 범위는 현재 recv에서 받은 바이트만 가리킨다.
		// 미완성 헤더와 페이로드는 파서 버퍼에 남아 다음 recv와 합쳐진다.
		const span<const uint8_t> receiveBytes{receiveBuffer.data(), static_cast<size_t>(receiveByteCount)};

		// 버퍼 한도를 넘으면 현재 세션 진단에 원인을 남기고 수신을 끝낸다.
		if (!m_StreamParser.Append(receiveBytes))
		{
			m_iLastErrorCode.store(WSAEMSGSIZE);
			m_SessionDiagnostic.Record_Terminal(
				SESSION_DIAGNOSTIC_REASON::CLIENT_PARSER_OVERFLOW,
				WSAEMSGSIZE,
				PACKET_TYPE::INVALID,
				"TCP parser buffered-byte bound was exceeded.");
			break;
		}

		// 한 번 받은 바이트에 패킷이 여럿 있을 수 있어 완성된 프레임을 모두 꺼낸다.
		for (;;)
		{
			// 헤더의 패킷 종류와 해당 페이로드를 한 항목으로 메인 스레드에 전달한다.
			PACKET_FRAME frame{};

			const PACKET_PARSE_RESULT parseResult = m_StreamParser.Try_Pop(frame);

			if (PACKET_PARSE_RESULT::NEED_MORE_DATA == parseResult)
			{
				// 미완성 프레임은 파서에 남겨 두고 다음 TCP 바이트를 기다린다.
				break;
			}

			// 판단 1-2. PACKET_PARSE_RESULT::INVALID_FRAME 상태에 들어온 경우의 동작은 store 호출로 처리한다.
			if (PACKET_PARSE_RESULT::INVALID_FRAME == parseResult)
			{
				// 헤더 크기나 패킷 종류가 잘못되면 이후 바이트 경계를 신뢰할 수 없어 수신을 중단한다.
				m_iLastErrorCode.store(WSAEPROTONOSUPPORT);
				m_SessionDiagnostic.Record_Terminal(
					SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_FRAME,
					WSAEPROTONOSUPPORT,
					PACKET_TYPE::INVALID,
					"TCP parser rejected an invalid frame header or packet type.");

				m_isReceiveRunning.store(false);
				return;
			}

			// 판단 1-3. 큐가 프레임을 받으면 파서는 같은 수신 버퍼의 다음 패킷을 계속 해석한다.
			if (!Enqueue_InboundFrame(std::move(frame)))
			{
				return;
			}
		}
	}

	m_isReceiveRunning.store(false);
}

// 수신 프레임을 패킷 종류에 맞는 처리기로 전달한다. 이미 프로토콜 실패가 확정된 연결은 추가 프레임을 처리하지 않는다.
void CNetworkManager::Handle_Frame(const LostArk::Shared::PACKET_FRAME& frame)
{
	if (m_hasProtocolFailure.load())
	{
		return;
	}

	CPacketReader reader{frame.Payload};

	// 판단 1. PACKET_TYPE::S2C_ENTER_ACCEPTED은 Handle_EnterAccepted, PACKET_TYPE::S2C_ENTER_REJECTED은
	// Handle_EnterRejected에서 처리한다.
	switch (frame.ePacketType)
	{
	case PACKET_TYPE::S2C_ENTER_ACCEPTED:
		Handle_EnterAccepted(reader);
		break;
	case PACKET_TYPE::S2C_ENTER_REJECTED:
		Handle_EnterRejected(reader);
		break;
	case PACKET_TYPE::S2C_PLAYER_SPAWNED:
		Handle_PlayerSpawned(reader);
		break;
	case PACKET_TYPE::S2C_WORLD_ENTITY_SPAWNED:
		Handle_WorldEntitySpawned(reader);
		break;
	case PACKET_TYPE::S2C_COMBAT_OBJECT_SPAWNED:
		Handle_CombatObjectSpawned(reader);
		break;
	case PACKET_TYPE::S2C_COMBAT_OBJECT_PRESENTATION_EVENT:
		Handle_CombatObjectPresentationEvent(reader);
		break;
	case PACKET_TYPE::S2C_WORLD_ENTITY_DESPAWNED:
		Handle_WorldEntityDespawned(reader);
		break;
	case PACKET_TYPE::S2C_COMBAT_OBJECT_DESPAWNED:
		Handle_CombatObjectDespawned(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT:
		Handle_DebugTeleportToPositionResult(reader);
		break;
	case PACKET_TYPE::S2C_MARIO_RETURN_RESULT:
		Handle_MarioReturnResult(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_MARIO_JUMP_RESULT:
		Handle_DebugMarioJumpResult(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_KILL_GATE_BOSSES_RESULT:
		Handle_DebugKillGateBossesResult(reader);
		break;
	case PACKET_TYPE::S2C_BALANCE_SNAPSHOT:
		Handle_BalanceSnapshot(reader);
		break;
	case PACKET_TYPE::S2C_BALANCE_RESULT:
		Handle_BalanceResult(reader);
		break;
	case PACKET_TYPE::S2C_SET_COOLDOWN_MODE_RESULT:
		Handle_SetCooldownModeResult(reader);
		break;
	case PACKET_TYPE::S2C_MAHARAKA_AI_TUNING:
		Handle_MaharakaAITuning(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_WORLD_PLAYBACK_RESULT:
		Handle_DebugWorldPlaybackResult(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT:
		Handle_DebugSetKoukuHUDModeResult(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_SET_MADNESS_FORM_RESULT:
		Handle_DebugSetMadnessFormResult(reader);
		break;
	case PACKET_TYPE::S2C_SET_VEHICLE_RIDING_RESULT:
		Handle_SetVehicleRidingResult(reader);
		break;
	case PACKET_TYPE::S2C_SET_HONOR_TITLE_RESULT:
		Handle_SetHonorTitleResult(reader);
		break;
	case PACKET_TYPE::S2C_WORLD_ENTITY_SPAWN_RESULT:
		Handle_WorldEntitySpawnResult(reader);
		break;
	case PACKET_TYPE::S2C_VALTAN_TEST_RESULT:
		Handle_ValtanTestResult(reader);
		break;
	case PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE:
		Handle_ValtanTestLifecycle(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT:
		Handle_DebugKoukuSaydonPatternTestResult(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE:
		Handle_DebugKoukuSaydonPatternTestLifecycle(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT:
		Handle_DebugValtanPatternFlowResult(reader);
		break;
	case PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE:
		Handle_DebugValtanPatternFlowLifecycle(reader);
		break;
	case PACKET_TYPE::S2C_VALTAN_DECISION_TRACE_RESPONSE:
		Handle_ValtanDecisionTraceResponse(reader);
		break;
	case PACKET_TYPE::S2C_DATA_REVISION_PREPARE:
		Handle_DataRevisionPrepare(reader);
		break;
	case PACKET_TYPE::S2C_DATA_REVISION_RESULT:
		Handle_DataRevisionResult(reader);
		break;
	case PACKET_TYPE::S2C_CHARACTER_CLASS_CHANGE_RESULT:
		Handle_CharacterClassChangeResult(reader);
		break;
	case PACKET_TYPE::S2C_UPGRADE_EQUIPMENT_RESULT:
		Handle_UpgradeEquipmentResult(reader);
		break;
	case PACKET_TYPE::S2C_CAPTURE_CHARACTER_RESULT:
		Handle_CaptureCharacterResult(reader);
		break;
	case PACKET_TYPE::S2C_RESTORE_CHARACTER_RESULT:
		Handle_RestoreCharacterResult(reader);
		break;
	case PACKET_TYPE::S2C_INVENTORY_SNAPSHOT:
		Handle_InventorySnapshot(reader);
		break;
	case PACKET_TYPE::S2C_PARTY_INVITE_RECEIVED:
		Handle_PartyInviteReceived(reader);
		break;
	case PACKET_TYPE::S2C_KOUKUSAYDON_RAID_STATE:
		Handle_KoukuSaydonRaidState(reader);
		break;
	case PACKET_TYPE::S2C_KOUKUSAYDON_BUNDLE_STATE:
		Handle_KoukuSaydonBundleState(reader);
		break;
	case PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY:
		Handle_WorldSequencePlay(reader);
		break;
	case PACKET_TYPE::S2C_INTERACT_PROMPT:
		Handle_InteractPrompt(reader);
		break;
	case PACKET_TYPE::S2C_PARTY_ROSTER:
		Handle_PartyRoster(reader);
		break;
	case PACKET_TYPE::S2C_PARTY_TRANSFER_RESULT:
		Handle_PartyTransferResult(reader);
		break;
	case PACKET_TYPE::S2C_RAID_ENTRY_PROMPT:
		Handle_RaidEntryPrompt(reader);
		break;
	case PACKET_TYPE::S2C_COLOSSEUM_QUEUE_STATE:
		Handle_ColosseumQueueState(reader);
		break;
	case PACKET_TYPE::S2C_COLOSSEUM_MATCH_FOUND:
		Handle_ColosseumMatchFound(reader);
		break;
	case PACKET_TYPE::S2C_COLOSSEUM_MATCH_STATE:
		Handle_ColosseumMatchState(reader);
		break;
	case PACKET_TYPE::S2C_GATE_PROGRESS_STATE:
		Handle_GateProgressState(reader);
		break;
	case PACKET_TYPE::S2C_RAID_MVP_RESULT:
		Handle_RaidMvpResult(reader);
		break;
	case PACKET_TYPE::S2C_RAID_ENTRY_VOTE:
		Handle_RaidEntryVote(reader);
		break;
	case PACKET_TYPE::S2C_ROOM_PING:
		Handle_RoomPing(reader);
		break;
	case PACKET_TYPE::S2C_GUIDE_PROMPT:
		Handle_GuidePrompt(reader);
		break;
	case PACKET_TYPE::S2C_GUIDE_STATE:
		Handle_GuideState(reader);
		break;
	case PACKET_TYPE::S2C_CHAT:
		Handle_Chat(reader);
		break;
	case PACKET_TYPE::S2C_WORLD_SNAPSHOT:
		Handle_WorldSnapshot(reader);
		break;
	case PACKET_TYPE::S2C_WORLD_DESTRUCTION_FULL_SYNC:
		Handle_WorldDestructionFullSync(reader);
		break;
	case PACKET_TYPE::S2C_ENCOUNTER_PROP_SYNC:
		Handle_EncounterPropSync(reader);
		break;
	case PACKET_TYPE::S2C_WORLD_DESTRUCTION_DELTA:
		Handle_WorldDestructionDelta(reader);
		break;
	case PACKET_TYPE::S2C_PLAYER_DESPAWNED:
		Handle_PlayerDespawned(reader);
		break;
	default:
		break;
	}
}

// 직접 호출 · CNetworkManager::Send_DebugBingoBomb(NetworkManager_Boss.cpp)
bool CNetworkManager::Send_All(span<const uint8_t> bytes, const LostArk::Shared::PACKET_TYPE triggeringPacket)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		m_iLastErrorCode.store(WSAENOTCONN);

		m_SessionDiagnostic.Record_Terminal(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECTION_LOST,
			WSAENOTCONN,
			triggeringPacket,
			"A packet send was attempted without a live connection.");

		return false;
	}

	// 판단 2. 캐릭터 상태 저장·복원 응답을 기다리는 동안 뒤따르는 전투·경제 명령이 앞서지 않게 한다.
	// 패킷 종류를 생략한 기존 호출도 같은 검사를 받도록 실제 프레임 헤더를 확인한다.
	if (Client::CCharacterSelectionState::Is_WorldStateSyncPending())
	{
		LostArk::Shared::PACKET_HEADER header{};

		if (!LostArk::Shared::Read_Packet_Header(bytes, header) ||
			(header.ePacketType != LostArk::Shared::PACKET_TYPE::C2S_RESTORE_CHARACTER &&
			 header.ePacketType != LostArk::Shared::PACKET_TYPE::C2S_CAPTURE_CHARACTER &&
			 !(header.ePacketType == LostArk::Shared::PACKET_TYPE::C2S_ENTER_WORLD &&
			   m_iLocalPlayerId == LostArk::Shared::INVALID_PLAYER_ID)))
		{
			return false;
		}
	}

	size_t sentByteCount = 0;

	while (sentByteCount < bytes.size())
	{
		const int result = ::send(
			m_hServerSocket,
			reinterpret_cast<const char*>(bytes.data() + sentByteCount),
			static_cast<int>(bytes.size() - sentByteCount),
			0);

		if (SOCKET_ERROR == result)
		{
			const int errorCode = ::WSAGetLastError();

			m_iLastErrorCode.store(errorCode);
			m_SessionDiagnostic.Record_Terminal(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_SEND_ERROR,
				errorCode,
				triggeringPacket,
				"send() failed before the full packet frame was written.");
			return false;
		}

		if (0 == result)
		{
			m_iLastErrorCode.store(WSAECONNRESET);
			m_SessionDiagnostic.Record_Terminal(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_SEND_ERROR,
				WSAECONNRESET,
				triggeringPacket,
				"send() returned zero before the full packet frame was written.");
			return false;
		}

		sentByteCount += static_cast<size_t>(result);
	}

	return true;
}
