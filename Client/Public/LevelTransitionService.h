#pragma once

// 전환 대상 LEVEL과 Client 공통 타입을 사용한다.
#include "Client_Defines.h"
// 복구 당시 연결 세대와 최초 종료 원인 snapshot을 값으로 보존한다.
#include "ClientSessionDiagnostic.h"
// HRESULT와 초상화 SRV의 COM 소유권 타입을 사용한다.
#include "Engine_Defines.h"
// 로비 명령과 전환을 연결하는 토큰 및 무효값을 사용한다.
#include "LobbyCommandService.h"
// Server가 승인한 콜로세움 참가 목록을 원래 패킷 값으로 보관한다.
#include "Network/PacketMessages.h"

// 요청·진단 문자열을 호출자 수명과 분리해 소유한다.

// 진단 입력은 호출 동안 차용하고 필요한 상태에만 복사한다.

NS_BEGIN(Client)

class CClientReplication;

// LOAD는 Loading 진입 준비, ACTIVATE는 로드 완료 후 실제 대상 Level 생성 요청이다.
enum class LEVEL_TRANSITION_PHASE
{
	LOAD,
	ACTIVATE
};

// 한 번에 하나만 대기하는 전환 값이다. MainApp이 현재 Level 갱신을 마친 뒤 소비한다.
// ClientLevel_Manager.cpp의 CClientLevel_Manager::Apply_LevelRequest에서 지역 선언에 쓰고, LevelTransitionService.cpp의 CLevelTransitionService::Try_Consume에서 매개변수로 받는다.
struct LEVEL_TRANSITION_REQUEST final
{
	LEVEL_TRANSITION_PHASE ePhase = LEVEL_TRANSITION_PHASE::LOAD;
	LEVEL eTargetLevel = LEVEL::END;
	string strSource;
	LOBBY_COMMAND_TOKEN iLobbyCommandToken = INVALID_LOBBY_COMMAND_TOKEN;
};

// 로비가 표시할 최초 복구 원인을 소유한다. 시각은 Unix epoch 기준 ms이며 Session은 연결 세대의 snapshot이다.
// LevelTransitionService.cpp의 CLevelTransitionService::Report_Recovery에서 Session·eReason 필드에 값을 기록한다.
// Level_Lobby.cpp의 CLevel_Lobby::Update_RecoveryNotice에서 strSource 값을 읽는다.
struct CLIENT_RECOVERY_DIAGNOSTIC final
{
	LostArk::Shared::SESSION_DIAGNOSTIC_REASON eReason = LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE;
	HRESULT hResult = S_OK;
	string strSource;
	string strDetail;
	std::uint64_t iOccurredUnixMs = 0u;
	CLIENT_SESSION_DIAGNOSTIC_SNAPSHOT Session;
};

// Loading 생성·프로필 적용 실패 지점에서 호출자가 받은 진단을 바로 채운다.
// 출력 생략 시에도 같은 HRESULT를 반환한다. 세션과 발생 시각은 Report_Recovery가 기록한다.
HRESULT Fail_LoadingEntry(
	CLIENT_RECOVERY_DIAGNOSTIC* pFailure,
	const char* source,
	string_view detail,
	HRESULT result,
	LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason =
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_LOADING_START_FAILED);

// 승인 메시지 없음, 대상 로드 예약 성공, 실패 후 로비 복구 요청을 호출자에게 구분해 알린다.
enum class SERVER_WORLD_TRANSFER_PUMP_RESULT
{
	NONE,
	REQUESTED,
	RECOVERY_REQUESTED
};

// Level·Loader·네트워크가 실제 Change_Level을 직접 호출하지 않고 전환을 예약하는 공용 경계다.
// 대기 요청·진단·초상화·매치 상태는 CPP의 mutex로 보호하며 실제 Level 교체는 MainApp만 수행한다.
class CLevelTransitionService final
{
public:
	// 메뉴에서 capture를 요청한다. 즉시 로비 전환이 예약된 경우에만 true다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_SystemMenuButtons
	static bool_t Return_ToCharacterSelect();
	// 게임 스레드의 프레임 시작에서 응답·세대·제한 시간을 확인한다. 앱 종료 시에는 대기 기록을 버린다.
	// 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Update_LevelTransition
	static void Pump_ReturnToCharacterSelect();
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	static void Reset_CharacterReturnWait();

	// 호출자가 Loading 진입을 예약한다. 잘못된 대상이나 기존 대기 요청이 있으면 기존 요청을 유지하고 false다.
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	static bool_t Request_Load(
		LEVEL eTargetLevel, const char_t* pSource, LOBBY_COMMAND_TOKEN lobbyCommandToken = INVALID_LOBBY_COMMAND_TOKEN);
	// 로드가 완료된 Level이 활성화를 예약한다. 자원을 다시 읽거나 현재 Level을 즉시 바꾸지는 않는다.
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Request_LevelActivation
	static bool_t Request_Activation(
		LEVEL eTargetLevel, const char_t* pSource, LOBBY_COMMAND_TOKEN lobbyCommandToken = INVALID_LOBBY_COMMAND_TOKEN);
	// MainApp이 대기 요청을 한 번 이동해 받는다. 없으면 false이고 outRequest는 바꾸지 않는다.
	// 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Apply_LevelRequest
	static bool_t Try_Consume(LEVEL_TRANSITION_REQUEST& outRequest);
	// 입력·전환 요청자가 현재 예약 여부를 검사한다. 조회와 이후 요청 사이의 경쟁은 Request가 다시 검사한다.
	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Begin_StageRequest
	static bool_t Is_Pending();
	// 현재 Level의 표시 준비가 예약된 목적지를 조회한다. 비동기 준비 취소를 기다리는 동안 여러 Render에서 같은 요청을 볼 수 있다.
	// 요청을 소비하지 않고 복사하며, 없으면 outRequest를 보존하고 false를 반환한다.
	// 호출 위치 · PlayerWindowLifecycle.cpp의 CPlayerWindowSet::Render_ColosseumTransferPortrait
	static bool_t Peek_Pending(LEVEL_TRANSITION_REQUEST& outRequest);
	// 베른을 떠나기 직전 그린 로컬 캐릭터 초상화의 COM 참조를 보관한다.
	// 원래 캐릭터가 정리된 뒤에도 Loading이 사용하며 nullptr은 참조를 비워 2D 그림을 유지하게 한다.
	// 호출 위치 · PlayerWindowLifecycle.cpp의 CPlayerWindowSet::Render_ColosseumTransferPortrait
	static void Set_TransferPortraitSRV(ComPtr<ID3D11ShaderResourceView> pSRV);
	// 호출 위치 · ColosseumLoadingView.h의 CColosseumLoadingView::Layout
	static ComPtr<ID3D11ShaderResourceView> Get_TransferPortraitSRV();
	// 베른에서 받은 Server 확정 참가 목록을 월드 전환 전에 복사한다.
	// Loading은 이 목록으로 카드 수를 정하며 표시 준비 경계를 지나서도 유지하고 아레나 퇴장 때 비운다.
	// 호출 위치 · NetworkManager_Party.cpp의 CNetworkManager::Handle_ColosseumMatchFound
	static void Set_ColosseumMatch(const LostArk::Shared::S2C_COLOSSEUM_MATCH_FOUND& match);
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	static bool_t Try_Get_ColosseumMatch(LostArk::Shared::S2C_COLOSSEUM_MATCH_FOUND& outMatch);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ValtanEntryModal
	static void Clear_ColosseumMatch();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	static string Get_Status();
	// 실패한 준비 단계의 detail을 복구 진단으로 기록한다.
	// 이미 복구 진단이 있으면 후속 보고가 덮어쓰지 않아 최초 로드·연결 실패 이유를 보존한다.
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_ColosseumMatch
	static void Report_LoadFailure(HRESULT result, string_view detail = {});
	// 유효한 원인과 source를 네트워크 기록에 남긴다. 로비 표시용 상태는 최초 보고만 유지한다.
	// 대표 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Apply_LevelRequest (detail에 request.strSource 전달)
	static void Report_Recovery(
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
		string_view source,
		string_view detail = {},
		HRESULT result = S_OK);
	// 복제 단절 원인을 먼저 기록하고 연결을 닫는다. 로비 예약이 성공한 경우에만 단절을 소비한다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_Replication
	static bool_t Request_LobbyAfterConnectionLoss(
		CClientReplication& replication, string_view source, string_view detail);
	// 현재 연결의 종료 원인을 우선 사용하며 알려진 원인이 없으면 연결 끊김으로 보고한다.
	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Begin_NetworkEntry
	static void Report_NetworkRecovery(string_view source, string_view detail = {});
	// 로비가 진단을 한 번 가져간다. 같은 연결 세대의 최신 snapshot만 합친 뒤 보관 상태를 비운다.
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update_RecoveryNotice
	static bool_t Try_ConsumeRecovery(CLIENT_RECOVERY_DIAGNOSTIC& outDiagnostic);
	// 실패 HRESULT를 가진 진단만 한 번 소비한다. 없거나 성공 HRESULT면 출력과 진단을 유지한다.
	static bool_t Try_ConsumeLoadFailure(HRESULT& outResult, string& outDetail);
	// 현재 월드가 Server 승인 응답을 소비해 다음 Level을 예약한다. 무효·중복 대상이면 연결을 닫고 로비 복구를 요청한다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update (currentLevel에 LEVEL::BERN 전달)
	static SERVER_WORLD_TRANSFER_PUMP_RESULT Pump_ServerApprovedWorldTransfer(LEVEL currentLevel);
	// 마지막 Server 승인 전환의 출발 Level이다. 일반 요청이 새로 들어오면 LEVEL::END로 초기화한다.
	// Loading이 마하라카에서 베른으로 복귀하는 경우를 일반 베른 입장과 구분할 때 사용한다.
	// 대표 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Ready_Layer_Chrome
	static LEVEL Get_LastWorldTransferOrigin();

private:
	// 복귀 요청과 최초 로비 진단은 프로세스의 전환 서비스가 보관한다.
	struct CHARACTER_RETURN_WAIT
	{
		bool pending = false;
		double startedAt = 0.0;
		uint64_t generation = 0u;
	};

	static uint64_t Get_UnixMilliseconds() noexcept;
	static void Store_LobbyRecovery(
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
		string_view source,
		string_view detail,
		HRESULT result,
		CLIENT_SESSION_DIAGNOSTIC_SNAPSHOT session);
	// 대표 호출 위치 · LevelTransitionService.cpp의 CLevelTransitionService::Request_Load (ePhase에 LEVEL_TRANSITION_PHASE::LOAD 전달)
	static bool_t Request(
		LEVEL_TRANSITION_PHASE ePhase,
		LEVEL eTargetLevel,
		const char_t* pSource,
		LOBBY_COMMAND_TOKEN lobbyCommandToken);
	static CHARACTER_RETURN_WAIT g_CharacterReturn;
	static mutex g_TransitionMutex;
	static optional<LEVEL_TRANSITION_REQUEST> g_PendingRequest;
	static optional<CLIENT_RECOVERY_DIAGNOSTIC> g_RecoveryDiagnostic;
	static string g_Status;
	static LEVEL g_LastWorldTransferOrigin;
	static ComPtr<ID3D11ShaderResourceView> g_TransferPortraitSRV;
	static optional<LostArk::Shared::S2C_COLOSSEUM_MATCH_FOUND> g_ColosseumMatch;
};

NS_END
