#include "imgui.h"
#include "Network/PacketType.h"

#include "Client_StdDefines.h"
#include "Level_Lobby.h"
#include "LobbyAdmission.h"
#include "CharacterSelectionState.h"
#include "GameInstance.h"
#include "LevelTransitionService.h"
#include "ClientWindowDisplay.h"
#include "NetworkManager.h"
#include "RuntimeAssetRoot.h"

#ifdef _DEBUG
#include "MapEditorWorkspaceService.h"
#endif

using namespace Client::LobbyAdmission;

using namespace LostArk::Shared;

NS_BEGIN(Client::LobbyAdmission)
#ifdef _DEBUG

// 직접 호출 · CLevel_Lobby::Update_LevelChangeRequest
// 열거값을 CHARACTER_CLASS_ID::LANCE_MASTER → "Lance Master", CHARACTER_CLASS_ID::GUNSLINGER → "Gunslinger" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char_t* Get_CharacterClassName(const CHARACTER_CLASS_ID characterClass)
{
	// 판단 1. characterClass의 각 값에 대응하는 문자열을 여기서 선택한다. CHARACTER_CLASS_ID::LANCE_MASTER에는 "Lance Master"이
	// 대응한다.
	switch (characterClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "Lance Master";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "Gunslinger";
	case CHARACTER_CLASS_ID::SLAYER:
		return "Slayer";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "Dimension Master";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "Guardian Knight";
	default:
		return "Not selected";
	}
}

#endif
NS_END

CLevel_Lobby* CLevel_Lobby::s_pActiveInstance = nullptr;

NS_BEGIN(Client)
// Level_Manager.cpp의 CLevel_Manager::Update가 현재 레벨에 프레임 경과 시간(초)을 넘겨 가상 호출한다.
void CLevel_Lobby::Update(const f32_t fTimeDelta)
{
	Update_RecoveryNotice();
	// 제품 UI가 고른 명령과 Debug 버튼을 이 레벨에서 한 건으로 처리한다. 승인 대기 중에는 새 입장을 받지 않는다.
	Update_LevelChangeRequest();

	// 입력 없는 타이틀 프레임은 입장 처리를 건너뛴다. 늦게 온 응답은 IDLE에서도 검사한다.
	if (m_Entry.phase != ENTRY_STATE::IDLE || CNetworkManager::Get().Has_PendingWorldEntryResponse())
	{
		Update_EntryApproval();
	}

	__super::Update(fTimeDelta);
}

void CLevel_Lobby::Update_RecoveryNotice()
{
	// 대상 로드 또는 활성화가 거절되면 닫힌 연결의 사유를 전환 서비스에서 받아 로비로 가져온다.
	CLIENT_RECOVERY_DIAGNOSTIC recovery{};

	if (CLevelTransitionService::Try_ConsumeRecovery(recovery))
	{
		m_RecoveryDiagnostic = std::move(recovery);
		m_hasRecoveryDiagnostic = true;
		// 판단 1. 프로토콜·해시·전송 정보는 구조화된 복구 기록에 남기고 제품 로비에는 사용자 안내를 표시한다.
		using LostArk::Shared::SESSION_DIAGNOSTIC_REASON;
		const bool localLoadFailure =
			m_RecoveryDiagnostic.eReason == SESSION_DIAGNOSTIC_REASON::CLIENT_LOAD_FAILED ||
			m_RecoveryDiagnostic.eReason == SESSION_DIAGNOSTIC_REASON::CLIENT_LOADING_START_FAILED;

		m_strStatus =
			localLoadFailure ? "Game resources could not be loaded. Returned to Lobby." : "Server entry failed.";
		CNetworkManager::Get().Record_SessionEvent(
			"lobby.recovery.presented",
			"message=" + m_strStatus + "; recoveryReason=" +
				string(LostArk::Shared::To_SessionDiagnosticReasonName(m_RecoveryDiagnostic.eReason)) +
				"; source=" + m_RecoveryDiagnostic.strSource +
				"; hresult=" + std::to_string(static_cast<uint32_t>(m_RecoveryDiagnostic.hResult)) +
				"; detail=" + m_RecoveryDiagnostic.strDetail);
	}
}

void CLevel_Lobby::Update_LevelChangeRequest()
{
	// 제품 UI 또는 이전 레벨에서 먼저 맡긴 요청을 이번 프레임의 단일 후보로 가져온다.
	LOBBY_COMMAND command{};
	CLobbyCommandService::Try_Consume(command);

#ifdef _DEBUG
	CClientWindowDisplay::Update_DebugWindowTitle(TEXT("LostArk Lobby"));
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	if (viewport)
	{
		ImGui::SetNextWindowViewport(viewport->ID);
		ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 24.f, viewport->WorkPos.y + 24.f), ImGuiCond_Always);
	}

	const bool panelOpen =
		ImGui::Begin("LostArk Lobby", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
	if (panelOpen)
	{
		CHARACTER_ENTRY_IDENTITY identity{};
		const bool_t hasIdentity =
			CCharacterSelectionState::Try_Resolve_ForWorld(LostArk::Shared::WORLD_ID::CHARACTER_SELECT_ARENA, identity);

		ImGui::Text(
			"Entry character: %s",
			hasIdentity ? Get_CharacterClassName(identity.eCharacterClass) : "Unavailable");

		if (hasIdentity)
		{
			ImGui::TextDisabled("Entry nickname: %s", identity.strNickname.c_str());
		}

		ImGui::Separator();

		// Update_FrameInput이 시작한 ImGui 프레임에서 선택하고, 바로 아래에서 같은 후보를 실행한다.
		ImGui::BeginDisabled(command.eStage != LOBBY_STAGE::END || !Can_SubmitProductCommand());

		if (ImGui::Button("Test"))
		{
			command = {LOBBY_STAGE::TEST, LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE};
		}

		ImGui::SameLine();

		// 판단 1. ‘Character Select’에 선택 입력이 들어온 프레임에만 command.eStage에 LOBBY_STAGE::CHARACTER_SELECT 값을 저장한다.
		if (ImGui::Button("Character Select"))
		{
			command.eStage = LOBBY_STAGE::CHARACTER_SELECT;
		}

		ImGui::SameLine();

		if (ImGui::Button("Valtan"))
		{
			command.eStage = LOBBY_STAGE::VALTAN;
		}

		ImGui::SameLine();

		if (ImGui::Button("KoukuSaydon"))
		{
			command.eStage = LOBBY_STAGE::KOUKU_SAYDON;
		}

		ImGui::SameLine();

		if (ImGui::Button("Bern"))
		{
			command.eStage = LOBBY_STAGE::BERN;
		}

		ImGui::SameLine();

		if (ImGui::Button("Maharaka"))
		{
			command.eStage = LOBBY_STAGE::MAHARAKA;
		}

		ImGui::SameLine();

		if (ImGui::Button("Colosseum Preview"))
		{
			command.eStage = LOBBY_STAGE::COLOSSEUM;
		}

		ImGui::EndDisabled();
	}
#endif

	if (command.eStage != LOBBY_STAGE::END && !Begin_StageRequest(command) && command.eStage == LOBBY_STAGE::BERN)
	{
		CCharacterSelectionState::Cancel_PendingCreation();
	}

#ifdef _DEBUG
	if (panelOpen)
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());

		if (m_hasRecoveryDiagnostic)
		{
			ImGui::TextDisabled(
				"Failure source: %s",
				m_RecoveryDiagnostic.strSource.empty() ? "unavailable" : m_RecoveryDiagnostic.strSource.c_str());
			ImGui::TextWrapped(
				"Failure detail: %s",
				m_RecoveryDiagnostic.strDetail.empty() ? "No diagnostic detail was reported."
													   : m_RecoveryDiagnostic.strDetail.c_str());
		}
	}
	ImGui::End();
#endif
}

void CLevel_Lobby::Update_EntryApproval()
{
	// 판단 1. ENTRY_STATE::WAITING_FOR_LOCAL_SERVER 상태에 들어온 경우의 동작은 Update_LocalServerStartupWait 호출로
	// 처리한다.
	if (m_Entry.phase == ENTRY_STATE::WAITING_FOR_LOCAL_SERVER)
	{
		Update_LocalServerStartupWait();
		return;
	}

	const auto& network = CNetworkManager::Get();

	if (network.Has_PendingWorldEntryResponse())
	{
		Consume_EnterRejected();
		Consume_EnterAccepted();
	}

	// 판단 2. 응답 처리에서 입장이 끝나거나 취소될 수 있다. 아직 기다리는 요청의 기한만 확인한다.
	if (m_Entry.phase != ENTRY_STATE::WAITING_FOR_APPROVAL)
	{
		return;
	}

	if (!network.Is_Connected())
	{
		Cancel_PendingEntry(
			"Server disconnected before approving entry. Lobby remains active.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECTION_LOST,
			"lobby.entry-approval-disconnected");
	}
	else if (std::chrono::steady_clock::now() >= m_Entry.approvalDeadline)
	{
		Cancel_PendingEntry(
			"Server entry approval timed out after 5 seconds. Lobby remains active.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_APPROVAL_TIMEOUT,
			"lobby.entry-approval-timeout");
	}
}

// ENTRY_STATE::IDLE 값이 m_Entry.phase와 다른 경우 또는 CLevelTransitionService::Is_Pending 검사를 통과한 경우 false를 반환한다. worldId, targetLevel, command.ePurpose를 Begin_NetworkEntry에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CLevel_Lobby::Begin_StageRequest(const LOBBY_COMMAND& command)
{
	if (ENTRY_STATE::IDLE != m_Entry.phase || CLevelTransitionService::Is_Pending())
	{
		m_strStatus = "Another entry or level transition is already pending.";
		return false;
	}

	LostArk::Shared::WORLD_ID worldId = LostArk::Shared::WORLD_ID::END;
	LEVEL targetLevel = LEVEL::END;

	// 판단 1. Begin_NetworkEntry도 targetLevel를 사용하므로 먼저 Resolve_Stage의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve_Stage(command.eStage, command.ePurpose, worldId, targetLevel))
	{
		m_strStatus = "The selected stage is not registered.";
		return false;
	}

	return Begin_NetworkEntry(worldId, targetLevel, command.ePurpose);
}

// 호출 위치 · CLevel_Lobby::Begin_StageRequest
// LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE 값이 purpose와 같은 경우 false를 반환한다. eWorldId 값을 m_Entry.worldId에 기록한다. identity.eCharacterClass 값을 m_Entry.characterClass에 대응시켜 기록한다.
bool_t CLevel_Lobby::Begin_NetworkEntry(
	const LostArk::Shared::WORLD_ID eWorldId, const LEVEL eTargetLevel, const LOBBY_COMMAND_PURPOSE purpose)
{
	if (LOBBY_COMMAND_PURPOSE::END == purpose ||
		(LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE == purpose && LEVEL::DEVELOPMENT != eTargetLevel))
	{
		m_strStatus = "The entry purpose is not valid for the selected stage.";
		return false;
	}
#ifndef _DEBUG
	if (LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE == purpose)
	{
		m_strStatus = "Map Editor workspace is available only in Debug.";
		return false;
	}
#endif

	CHARACTER_ENTRY_IDENTITY identity{};

	// 판단 1. m_Entry.worldId 갱신에 필요한 eWorldId의 조건을 먼저 확인한다.
	// !CCharacterSelectionState::Try_Resolve_ForWorld( eWorldId, identity)인 경우에는 false를 반환한다.
	if (!CCharacterSelectionState::Try_Resolve_ForWorld(eWorldId, identity))
	{
		m_strStatus = "The entry identity could not be resolved.";
		return false;
	}

	const bool_t usesPendingCreation = CHARACTER_ENTRY_IDENTITY_SOURCE::PENDING_CREATION == identity.eSource;

	m_Entry.worldId = eWorldId;
	m_Entry.targetLevel = eTargetLevel;
	m_Entry.purpose = purpose;
	m_Entry.characterClass = identity.eCharacterClass;
	m_Entry.nickname = identity.strNickname;
	m_Entry.voiceType = identity.iVoiceType;
	m_Entry.usesPendingCreation = usesPendingCreation;

	switch (Submit_PendingNetworkEntry())
	{
	case ENTRY_REQUEST_RESULT::SENT:
		return true;
	case ENTRY_REQUEST_RESULT::CONNECTION_UNAVAILABLE:
	{
		if ("127.0.0.1" == m_Entry.serverHost)
		{
			Begin_LocalServerStartupWait();
			return true;
		}

		const string diagnosticDetail = "Server connection failed for " + m_Entry.serverHost + ":" +
										to_string(CNetworkManager::DEFAULT_SERVER_PORT) + " (WSA " +
										to_string(CNetworkManager::Get().Get_LastErrorCode()) + ").";

		m_strStatus = "Could not connect to Server. Check that Server is running, then try again.";
		CLevelTransitionService::Report_NetworkRecovery("lobby.connect-failed", diagnosticDetail);

		if (m_Entry.usesPendingCreation)
		{
			CCharacterSelectionState::Cancel_PendingCreation();
		}

		Reset_PendingEntryState();
		return false;
	}
	case ENTRY_REQUEST_RESULT::SEND_FAILED:
	{
		const string diagnosticDetail =
			"C2S_ENTER_WORLD send failed (WSA " + to_string(CNetworkManager::Get().Get_LastErrorCode()) + ").";

		m_strStatus = "Could not send the entry request. Check the Server connection, then try again.";
		CLevelTransitionService::Report_NetworkRecovery("lobby.enter-send-failed", diagnosticDetail);
		CNetworkManager::Get().Close_ServerConnection();

		if (m_Entry.usesPendingCreation)
		{
			CCharacterSelectionState::Cancel_PendingCreation();
		}

		Reset_PendingEntryState();
		return false;
	}
	default:
		Reset_PendingEntryState();
		return false;
	}
}

CLevel_Lobby::ENTRY_REQUEST_RESULT CLevel_Lobby::Submit_PendingNetworkEntry()
{
	CNetworkManager& networkManager = CNetworkManager::Get();

	// 판단 1. 살아 있는 이전 연결만 닫는다. 새 소켓의 월드 경계는 첫 입장 패킷 송신 성공 시 확정한다.
	if (networkManager.Has_ServerSocket())
	{
		networkManager.Close_ServerConnection();
	}

	m_Entry.serverHost = LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE == m_Entry.purpose
							 ? CNetworkManager::Resolve_MapEditorServerHost()
							 : CNetworkManager::Resolve_ServerHost();

	if (!networkManager.Connect_To_Server(m_Entry.serverHost, CNetworkManager::DEFAULT_SERVER_PORT))
	{
		return ENTRY_REQUEST_RESULT::CONNECTION_UNAVAILABLE;
	}

	if (!networkManager.Send_EnterWorld(m_Entry.worldId, m_Entry.characterClass, m_Entry.nickname, m_Entry.voiceType))
	{
		return ENTRY_REQUEST_RESULT::SEND_FAILED;
	}

	m_Entry.phase = ENTRY_STATE::WAITING_FOR_APPROVAL;
	m_Entry.approvalDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	m_Entry.startupDeadline = {};
	m_Entry.nextConnectAttempt = {};
	m_Entry.connectAttempts = 0u;
	m_strStatus = "Entry request sent. Waiting for Server approval.";

	return ENTRY_REQUEST_RESULT::SENT;
}

// ENTRY_STATE::WAITING_FOR_LOCAL_SERVER 값을 m_Entry.phase에 기록한다.
void CLevel_Lobby::Begin_LocalServerStartupWait()
{
	const auto now = std::chrono::steady_clock::now();

	m_Entry.phase = ENTRY_STATE::WAITING_FOR_LOCAL_SERVER;
	m_Entry.startupDeadline = now + LOCAL_DEBUG_SERVER_STARTUP_TIMEOUT;
	m_Entry.nextConnectAttempt = now + LOCAL_DEBUG_SERVER_RETRY_INTERVAL;
	m_Entry.connectAttempts = 1u;
	m_strStatus = "Local Debug Server is starting. Waiting for 127.0.0.1:7777.";
}

// now 값이 m_Entry.nextConnectAttempt 미만인 경우 이 단계에서 반환한다. Cancel_PendingEntry에 "lobby.local-debug-server-startup-timeout"를 인자로 전달한다.
void CLevel_Lobby::Update_LocalServerStartupWait()
{
	const auto now = std::chrono::steady_clock::now();

	if (now >= m_Entry.startupDeadline)
	{
		Cancel_PendingEntry(
			"Local Debug Server did not open 127.0.0.1:7777 within 30 seconds.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
			"lobby.local-debug-server-startup-timeout");
		return;
	}

	// 판단 1. 로컬 서버가 뜨기를 기다리는 동안 매 프레임 접속을 재시도하지 않는다. 전체 마감 시간 안에서 다음 시도 시각이 됐을 때만 연결한다.
	if (now < m_Entry.nextConnectAttempt)
	{
		return;
	}

	++m_Entry.connectAttempts;

	switch (Submit_PendingNetworkEntry())
	{
	case ENTRY_REQUEST_RESULT::SENT:
		return;
	case ENTRY_REQUEST_RESULT::CONNECTION_UNAVAILABLE:
		if ("127.0.0.1" == m_Entry.serverHost)
		{
			m_Entry.nextConnectAttempt = now + LOCAL_DEBUG_SERVER_RETRY_INTERVAL;
			m_strStatus =
				"Waiting for local Debug Server at 127.0.0.1:7777 (retry " + to_string(m_Entry.connectAttempts) + ").";
			return;
		}
		Cancel_PendingEntry(
			"The local Debug Server endpoint changed while waiting for startup.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECT_FAILED,
			"lobby.local-debug-server-endpoint-changed");
		return;
	case ENTRY_REQUEST_RESULT::SEND_FAILED:
		Cancel_PendingEntry(
			"Could not send the entry request. Check the Server connection, then try again.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_ENTER_SEND_FAILED,
			"lobby.local-debug-server-send-failed");
		return;
	default:
		return;
	}
}

void CLevel_Lobby::Reset_PendingEntryState()
{
	// 다음 요청은 이전 목적지·캐릭터·재시도 기한을 상속하지 않는다.
	m_Entry = {};
}

// 호출 위치 · CLevel_Lobby::Begin_StageRequest
bool_t CLevel_Lobby::Resolve_Stage(
	const LOBBY_STAGE eStage,
	const LOBBY_COMMAND_PURPOSE purpose,
	LostArk::Shared::WORLD_ID& outWorldId,
	LEVEL& outTargetLevel) const
{
	outWorldId = WORLD_ID::END;
	outTargetLevel = LEVEL::END;

	switch (eStage)
	{
	case LOBBY_STAGE::CHARACTER_SELECT:
		// 판단 1. CLevel_Lobby::Begin_StageRequest에서 이 반환값을 받으면 m_strStatus 값을 갱신한다.
		if (LOBBY_COMMAND_PURPOSE::GAMEPLAY != purpose)
		{
			return false;
		}
		outWorldId = WORLD_ID::CHARACTER_SELECT_ARENA;
		outTargetLevel = LEVEL::CHARACTER_SELECT;
		return true;
	case LOBBY_STAGE::TEST:
		if (LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE == purpose)
		{
			outWorldId = WORLD_ID::TRAINING_GROUND;
			outTargetLevel = LEVEL::DEVELOPMENT;
		}
		else
		{
			outWorldId = WORLD_ID::CHARACTER_SELECT_ARENA;
			outTargetLevel = LEVEL::CHARACTER_SELECT;
		}
		return true;
	case LOBBY_STAGE::VALTAN:
		outWorldId = WORLD_ID::VALTAN_ARENA;
		outTargetLevel = LEVEL::VALTAN_ARENA;
		return true;
	case LOBBY_STAGE::KOUKU_SAYDON:
		outWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
		outTargetLevel = LEVEL::KOUKUSAYDON_ARENA;
		return true;
	case LOBBY_STAGE::BERN:
		outWorldId = WORLD_ID::BERN;
		outTargetLevel = LEVEL::BERN;
		return true;
	case LOBBY_STAGE::MAHARAKA:
		outWorldId = WORLD_ID::MAHARAKA;
		outTargetLevel = LEVEL::MAHARAKA;
		return true;
	case LOBBY_STAGE::COLOSSEUM:
		// 디버그 콜로세움도 기존 복제 월드에 들어가므로 같은 서버 승인을 거친다.
		outWorldId = WORLD_ID::COLOSSEUM;
		outTargetLevel = LEVEL::COLOSSEUM;
		return true;
	default:
		return false;
	}
}

// Cancel_PendingEntry에 SESSION_DIAGNOSTIC_REASON::CLIENT_EXPECTED_ROOM_FULL, "lobby.entry-room-full"를 인자로 전달한다.
void CLevel_Lobby::Consume_EnterRejected()
{
	S2C_ENTER_REJECTED rejected{};

	if (!CNetworkManager::Get().Try_Consume_EnterRejected(rejected))
	{
		return;
	}

	if (ENTRY_STATE::WAITING_FOR_APPROVAL != m_Entry.phase || NETWORK_PROTOCOL_VERSION != rejected.iProtocolVersion ||
		rejected.eWorldId != m_Entry.worldId || ENTER_WORLD_REJECTION_REASON::ROOM_FULL != rejected.eReason)
	{
		Cancel_PendingEntry(
			"Server returned an invalid world-entry rejection.",
			SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
			"lobby.entry-rejected-invalid");
		return;
	}

	// 판단 1. WORLD_ID::VALTAN_ARENA 상태에 들어온 경우의 동작은 Cancel_PendingEntry 호출로 처리한다.
	if (WORLD_ID::VALTAN_ARENA == rejected.eWorldId)
	{
		Cancel_PendingEntry(
			"Valtan human player slots are full. Lobby remains active.",
			SESSION_DIAGNOSTIC_REASON::CLIENT_EXPECTED_ROOM_FULL,
			"lobby.entry-room-full");
		return;
	}

	Cancel_PendingEntry(
		"The selected world is full. Lobby remains active.",
		SESSION_DIAGNOSTIC_REASON::CLIENT_EXPECTED_ROOM_FULL,
		"lobby.entry-room-full");
}

void CLevel_Lobby::Consume_EnterAccepted()
{
	LostArk::Shared::S2C_ENTER_ACCEPTED accepted{};
	CNetworkManager& networkManager = CNetworkManager::Get();

	if (!networkManager.Try_Consume_EnterAccepted(accepted))
	{
		return;
	}

	// 판단 1. 승인 패킷이 도착해도 지금 승인 대기 중인 입장 요청과 대응해야 한다. 늦게 온 응답이 다른 전환을 열지 않게 한다.
	if (ENTRY_STATE::WAITING_FOR_APPROVAL != m_Entry.phase)
	{
		Cancel_PendingEntry(
			"Unexpected server approval was rejected.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
			"lobby.entry-accepted-unexpected");
		return;
	}

	if (accepted.iProtocolVersion != LostArk::Shared::NETWORK_PROTOCOL_VERSION ||
		accepted.eWorldId != m_Entry.worldId || accepted.iPlayerId == LostArk::Shared::INVALID_PLAYER_ID ||
		accepted.iNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID)
	{
		Cancel_PendingEntry(
			"Server returned an invalid world approval.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
			"lobby.entry-accepted-invalid");
		return;
	}

	const LEVEL approvedLevel = m_Entry.targetLevel;
#ifdef _DEBUG
	const bool_t opensMapEditorWorkspace = LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE == m_Entry.purpose;
	if (opensMapEditorWorkspace)
	{
		CMapEditorWorkspaceService::Request();
	}
#endif
	if (!CLevelTransitionService::Request_Load(approvedLevel, "lobby.enter-accepted"))
	{
#ifdef _DEBUG
		if (opensMapEditorWorkspace)
		{
			CMapEditorWorkspaceService::Cancel();
		}
#endif
		Cancel_PendingEntry(
			CLevelTransitionService::Get_Status(),
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_LOADING_START_FAILED,
			"lobby.loading-request-rejected");
		return;
	}

	// 레벨 전환 요청이 승인돼 실제로 떠나는 시점에 로비 음악을 끝낸다.
	// 위의 로드 요청이 실패한 경우에는 로비 음악도 계속 재생한다.
	CGameInstance::Get().Stop_Music();

#ifdef _DEBUG
	if (opensMapEditorWorkspace)
	{
		networkManager.Close_ServerConnection();
	}
#endif

	Reset_PendingEntryState();
	m_strStatus = "Server approved the world. Loading the stage.";
}

// 호출 위치 · CLevel_Lobby::Update_EntryApproval
void CLevel_Lobby::Cancel_PendingEntry(
	const string& reason,
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON diagnosticReason,
	const char_t* pDiagnosticSource)
{
	// 판단 1. 대기 중인 입장을 취소하고 실패 사유를 레벨 전환 복구 경로에 전달한다.
	CLevelTransitionService::Report_Recovery(
		diagnosticReason,
		nullptr == pDiagnosticSource ? "lobby.entry-cancelled" : pDiagnosticSource,
		reason);
	CNetworkManager::Get().Close_ServerConnection();

	if (m_Entry.usesPendingCreation)
	{
		CCharacterSelectionState::Cancel_PendingCreation();
	}

	Reset_PendingEntryState();
	m_strStatus = reason;
}

// s_pActiveInstance가 유효한 경우 그리고 ENTRY_STATE::IDLE 값이 s_pActiveInstance->m_Entry.phase와 같은 경우 그리고 CLevelTransitionService::Is_Pending 검사를 통과하지 못한 경우 true를 반환한다.
bool_t CLevel_Lobby::Can_SubmitProductCommand()
{
	return nullptr != s_pActiveInstance && ENTRY_STATE::IDLE == s_pActiveInstance->m_Entry.phase &&
		   !CLevelTransitionService::Is_Pending();
}

// 호출 위치 · CDeveloperLevelNavigation::Request_ThroughLobby(LevelNavigationPanel.cpp)
// Can_SubmitProductCommand 검사를 통과하지 못한 경우 false를 반환한다. eStage를 CLobbyCommandService::Request에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CLevel_Lobby::Submit_ProductCommand(const LOBBY_STAGE eStage)
{
	if (!Can_SubmitProductCommand())
	{
		return false;
	}
#ifdef _DEBUG
	if (LOBBY_STAGE::TEST == eStage)
	{
		return CLobbyCommandService::Request(eStage, LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE);
	}
#endif
	return CLobbyCommandService::Request(eStage);
}

// 활성 레벨이 있으면 현재 제품 상태 문자열을, 없으면 빈 문자열을 돌려준다.
string CLevel_Lobby::Get_ProductStatus()
{
	return nullptr != s_pActiveInstance ? s_pActiveInstance->m_strStatus : string{};
}

// pDevice, pContext를 기반 클래스 CLevel의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CLevel_Lobby::CLevel_Lobby(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CLevel{pDevice, pContext}
{
}

CLevel_Lobby::~CLevel_Lobby()
{
	if (s_pActiveInstance == this)
	{
		s_pActiveInstance = nullptr;
	}
}

HRESULT CLevel_Lobby::Initialize()
{
	const HRESULT hr = __super::Initialize();

	if (FAILED(hr))
	{
		return hr;
	}

	// 판단 1. s_pActiveInstance가 유효한 경우 그리고 s_pActiveInstance 값이 this와 다른 경우 E_FAIL로 실패한다. CRuntimeAssetRoot::Resolve에 L"Sound/BGM/Lobby/bgm_wallpaperin.wav"를 인자로 전달한다.
	if (nullptr != s_pActiveInstance && s_pActiveInstance != this)
	{
		return E_FAIL;
	}

	s_pActiveInstance = this;

	const filesystem::path bgmPath = CRuntimeAssetRoot::Resolve(L"Sound/BGM/Lobby/bgm_wallpaperin.wav");
	CGameInstance::Get().Play_Music(bgmPath.wstring(), 1.f);

	return S_OK;
}

// 로비 레벨을 생성한다. 초기화가 실패하면 임시 레벨을 해제하고 nullptr를 반환한다.
unique_ptr<CLevel_Lobby> CLevel_Lobby::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto instance = unique_ptr<CLevel_Lobby>(new CLevel_Lobby(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize()))
	{
		return nullptr;
	}

	return instance;
}
NS_END
