// Session 도메인의 typed 요청을 wire에 쓰고, 응답을 해당 소비자에 전달한다.
#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
#include "CharacterSelectionState.h"
#include "NetworkPresentationFiles.h"
#include "ValtanPatternTree.h"

using namespace LostArk::Shared;

using namespace Client::NetworkPresentationFiles;

// C2S_ENTER_WORLD 프레임으로 직렬화해 송신한다. NETWORK_PROTOCOL_VERSION는 패킷의 iProtocolVersion 필드에 기록한다.
// 직접 호출 · CLevel_Lobby::Submit_PendingNetworkEntry(Level_Lobby.cpp)
bool CNetworkManager::Send_EnterWorld(
	LostArk::Shared::WORLD_ID worldId, CHARACTER_CLASS_ID characterClass, string_view nickName, const uint8_t voiceType)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		m_SessionDiagnostic.Record_Terminal(
			SESSION_DIAGNOSTIC_REASON::CLIENT_ENTER_SEND_FAILED,
			WSAENOTCONN,
			PACKET_TYPE::C2S_ENTER_WORLD,
			"C2S_ENTER_WORLD was requested without a live socket.");
		return false;
	}

	C2S_ENTER_WORLD message{};
	message.iProtocolVersion = NETWORK_PROTOCOL_VERSION;
	message.eWorldId = worldId;
	message.eCharacterClass = characterClass;
	message.strNickName = string{nickName};
	message.iVoiceType = voiceType;

	if (worldId != WORLD_ID::CHARACTER_SELECT_ARENA)
	{
		message.strAppearanceJson = Client::CCharacterSelectionState::Get_ActiveAppearanceJson();
	}

	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		m_SessionDiagnostic.Record_Terminal(
			SESSION_DIAGNOSTIC_REASON::CLIENT_ENTER_SEND_FAILED,
			WSAEINVAL,
			PACKET_TYPE::C2S_ENTER_WORLD,
			"C2S_ENTER_WORLD serialization failed.");
		return false;
	}

	vector<uint8_t> frameBytes;

	if (!Build_Packet_Frame(PACKET_TYPE::C2S_ENTER_WORLD, payloadWriter.Get_Buffer(), frameBytes))
	{
		m_SessionDiagnostic.Record_Terminal(
			SESSION_DIAGNOSTIC_REASON::CLIENT_ENTER_SEND_FAILED,
			WSAEINVAL,
			PACKET_TYPE::C2S_ENTER_WORLD,
			"C2S_ENTER_WORLD frame construction failed.");
		return false;
	}

	if (!Send_All(frameBytes, PACKET_TYPE::C2S_ENTER_WORLD))
	{
		return false;
	}

	// C2S_ENTER_WORLD가 소켓으로 모두 전송된 시점에 월드 수신 세대를 갱신한다.
	// 이후에는 이번 입장에 대한 승인만 새 월드를 열 수 있으므로 이전 방의 수신 기록을 비운다.
	Reset_WorldInboundState();
	m_eLocalCharacterClass = characterClass;
	m_SessionDiagnostic.Record_EnterSent(worldId);

	return true;
}

bool CNetworkManager::Try_Consume_EnterAccepted(LostArk::Shared::S2C_ENTER_ACCEPTED& message)
{
	// 로비가 승인 한 건을 복사한 뒤 대기 표시를 비워 같은 승인으로 두 번 레벨을 열지 않게 한다.
	// 판단 1. CLevelTransitionService::Pump_ServerApprovedWorldTransfer에서 이 반환값을 받으면 결과를 SERVER_WORLD_TRANSFER_PUMP_RESULT::NONE로 돌려준다.
	if (!m_hasPendingEnterAccepted)
	{
		return false;
	}

	message = m_PendingEnterAccepted;

	m_hasPendingEnterAccepted = false;

	return true;
}

// false 값을 m_hasPendingEnterRejected에 기록한다.
bool CNetworkManager::Try_Consume_EnterRejected(LostArk::Shared::S2C_ENTER_REJECTED& message)
{
	if (!m_hasPendingEnterRejected)
	{
		return false;
	}

	message = m_PendingEnterRejected;
	m_hasPendingEnterRejected = false;

	return true;
}

void CNetworkManager::Handle_EnterAccepted(LostArk::Shared::CPacketReader& reader)
{
	S2C_ENTER_ACCEPTED accepted{};

	if (!Read_Message(reader, accepted) || 0 != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_ENTER_ACCEPTED,
			"S2C_ENTER_ACCEPTED payload decode or trailing-byte validation failed.");
		return;
	}

	bool stagedHasBootstrapPresentationRevision = false;

	GameplayDataRevision stagedBootstrapPresentationRevision{};

	vector<GameplayDataRevision> stagedPresentationAliases;

	vector<CNetworkManager::PRESENTATION_ARTIFACT_BASELINE> stagedPresentationArtifactBaseline;

	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT stagedPresentationReceipt;

	Client::VALTAN_CANONICAL_READ_DIAGNOSTIC stagedPresentationDiagnostic;

	string baselineStatus;

	const bool hasPresentationArtifactBaseline = CapturePresentationArtifactBaseline(
		stagedPresentationArtifactBaseline,
		stagedPresentationReceipt,
		baselineStatus,
		&stagedPresentationDiagnostic);

	if (!hasPresentationArtifactBaseline)
	{
		stagedPresentationArtifactBaseline.clear();
		stagedPresentationReceipt = {};
		m_SessionDiagnostic.Record_Event(
			"presentation.baseline-unavailable",
			baselineStatus.empty()
				? "Client presentation sources could not be validated; gameplay entry continues and presentation reload is required."
				: baselineStatus);
	}

	const auto admitEntryRevision =
		[&stagedHasBootstrapPresentationRevision, &stagedBootstrapPresentationRevision, &stagedPresentationAliases](
			const GameplayDataRevision& revision,
			const bool_t bPrimaryRevision,
			string& failure)
	{
		// 판단 1. stagedPresentationAliases.push_back 호출에 필요한 revision의 조건을 먼저 확인한다. !revision.Is_Valid()인
		// 경우에는 false를 반환한다.
		if (!revision.Is_Valid())
		{
			failure = "World entry announced an invalid gameplay revision.";
			return false;
		}

		if ((stagedHasBootstrapPresentationRevision && revision == stagedBootstrapPresentationRevision) ||
			stagedPresentationAliases.end() !=
				std::find(stagedPresentationAliases.begin(), stagedPresentationAliases.end(), revision))
		{
			return true;
		}

		if (bPrimaryRevision)
		{
			if (stagedHasBootstrapPresentationRevision && stagedBootstrapPresentationRevision != revision)
			{
				failure = "World entry declared conflicting bootstrap revisions.";
				return false;
			}

			stagedHasBootstrapPresentationRevision = true;
			stagedBootstrapPresentationRevision = revision;
			return true;
		}

		if (stagedPresentationAliases.size() >= MAX_PRESENTATION_ALIAS_GENERATIONS)
		{
			failure = "World entry presentation alias bound was exceeded.";
			return false;
		}

		stagedPresentationAliases.push_back(revision);
		return true;
	};
	string entryAdmissionFailure;

	if (!admitEntryRevision(accepted.ActiveGameplayRevision, true, entryAdmissionFailure))
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_ENTRY_PRESENTATION_REVISION_FAILED,
			PACKET_TYPE::S2C_ENTER_ACCEPTED,
			entryAdmissionFailure);
		return;
	}

	for (const GameplayDataRevision& required : accepted.RequiredPinnedGameplayRevisions)
	{
		if (!admitEntryRevision(required, false, entryAdmissionFailure))
		{
			Fail_Protocol(
				WSAEINVAL,
				SESSION_DIAGNOSTIC_REASON::CLIENT_ENTRY_PRESENTATION_REVISION_FAILED,
				PACKET_TYPE::S2C_ENTER_ACCEPTED,
				entryAdmissionFailure);
			return;
		}
	}

	if (hasPresentationArtifactBaseline)
	{
		stagedPresentationReceipt.ServerGameplayRevision = accepted.ActiveGameplayRevision;
	}

	// 활성·고정 gameplay revision이 유효하면 이전 수신 세대를 닫고 승인된 플레이어·월드와 준비 기록을 함께 설치한다.
	const CHARACTER_CLASS_ID requestedCharacterClass = m_eLocalCharacterClass;

	Reset_WorldInboundState();
	m_eLocalCharacterClass = requestedCharacterClass;
	m_iLocalPlayerId = accepted.iPlayerId;
	m_iLocalNetEntityId = accepted.iNetEntityId;
	m_eWorldId = accepted.eWorldId;
	m_GameplayRevisionState.ServerActiveRevision = accepted.ActiveGameplayRevision;
	m_GameplayRevisionState.RequiredPinnedRevisions = accepted.RequiredPinnedGameplayRevisions;
	m_GameplayRevisionState.hasPresentationArtifactBaseline = hasPresentationArtifactBaseline;
	m_GameplayRevisionState.PresentationArtifactBaseline = std::move(stagedPresentationArtifactBaseline);
	m_GameplayRevisionState.BootstrapPresentationReceipt = std::move(stagedPresentationReceipt);
	m_GameplayRevisionState.hasBootstrapPresentationRevision =
		hasPresentationArtifactBaseline && stagedHasBootstrapPresentationRevision;
	m_GameplayRevisionState.BootstrapPresentationRevision =
		hasPresentationArtifactBaseline ? stagedBootstrapPresentationRevision : GameplayDataRevision{};

	if (hasPresentationArtifactBaseline)
	{
		m_GameplayRevisionState.AvailablePresentationAliases = std::move(stagedPresentationAliases);
	}
	else
	{
		m_GameplayRevisionState.hasPendingEntryPresentationBaselineRecovery =
			stagedPresentationDiagnostic.Is_AutomaticRetryable();
		m_GameplayRevisionState.iNextEntryPresentationBaselineRecoveryAtMilliseconds =
			m_GameplayRevisionState.hasPendingEntryPresentationBaselineRecovery
				? ::GetTickCount64() + ENTRY_PRESENTATION_BASELINE_RETRY_MILLISECONDS
				: 0u;
		m_GameplayRevisionState.isPresentationIsolated = true;
		m_GameplayRevisionState.strIsolationReason =
			"Gameplay entry was admitted, but Client presentation source validation failed. Reload the presentation sources before using revision-dependent preview or live apply. " +
			(baselineStatus.empty() ? string{"No validation detail was reported."} : baselineStatus);
	}

	m_hasLocalSpawn = false;
	m_LocalSpawn = {};
	m_hasPendingEnterAccepted = true;
	m_PendingEnterAccepted = accepted;
	m_SessionDiagnostic.Record_EnterAccepted(accepted.eWorldId, accepted.iPlayerId, accepted.iNetEntityId);
}

// true 값을 m_hasPendingEnterRejected에 기록한다. 입력 reader와 rejected를 Read_Message에 전달한다.
void CNetworkManager::Handle_EnterRejected(LostArk::Shared::CPacketReader& reader)
{
	S2C_ENTER_REJECTED rejected{};

	// 판단 1. m_hasPendingEnterRejected 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할
	// 수 없다.
	if (!Read_Message(reader, rejected) || 0 != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_ENTER_REJECTED,
			"S2C_ENTER_REJECTED payload decode or trailing-byte validation failed.");
		return;
	}

	m_hasPendingEnterRejected = true;
	m_PendingEnterRejected = rejected;
	m_SessionDiagnostic.Record_EnterRejected(rejected.eWorldId);
}
