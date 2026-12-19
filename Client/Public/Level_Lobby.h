#pragma once

#include "Client_Defines.h"
#include "Level.h"
#include "ILevelScenePresentation.h"
#include "LevelTransitionService.h"
#include "LobbyCommandService.h"
#include "Network/PacketType.h"

NS_BEGIN(Client)

class CLevel_Lobby final : public CLevel, public ILevelScenePresentation
{
public:
	// 타이틀·6슬롯 표시는 CLobbyScreens가 소유한다. 이 단계는 그 화면이 제출한 입장 요청의 수명이다.
	enum class ENTRY_STATE
	{
		IDLE,
		WAITING_FOR_LOCAL_SERVER,
		WAITING_FOR_APPROVAL
	};

private:
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Create
	CLevel_Lobby(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CLevel_Lobby();

	// 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Build_FrameSample
	// 이 객체에 저장된 m_Entry.phase 값을 반환한다.
	ENTRY_STATE Get_EntryState() const
	{
		return m_Entry.phase;
	}

private:
	enum class ENTRY_REQUEST_RESULT
	{
		SENT,
		CONNECTION_UNAVAILABLE,
		SEND_FAILED
	};

public:
	// 재정의하는 가상 함수 · ILevelScenePresentation::Read_CameraEnvironment
	// 로비 카메라는 캐릭터 선택 조명을 요청한다. 시네마틱 플래그는 끄고 선박 안개는 전달하지 않는다.
	LEVEL_CAMERA_ENVIRONMENT Read_CameraEnvironment() const override
	{
		return {false, true, nullptr};
	}

public:
	// 재정의하는 가상 함수 · CLevel::Update
	virtual void Update(f32_t fTimeDelta) override;

private:
	// 저장된 복구 메시지, 선택한 명령, Server 승인 상태를 같은 순서로 확인한다.
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update
	void Update_RecoveryNotice();
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update
	void Update_LevelChangeRequest();
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update
	void Update_EntryApproval();

	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update_LevelChangeRequest
	bool_t Begin_StageRequest(const LOBBY_COMMAND& command);
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Begin_StageRequest (purpose에 command.ePurpose 전달)
	bool_t Begin_NetworkEntry(LostArk::Shared::WORLD_ID eWorldId, LEVEL eTargetLevel, LOBBY_COMMAND_PURPOSE purpose);
	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Begin_NetworkEntry
	ENTRY_REQUEST_RESULT Submit_PendingNetworkEntry();
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Begin_NetworkEntry
	void Begin_LocalServerStartupWait();
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update_EntryApproval
	void Update_LocalServerStartupWait();
	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Begin_NetworkEntry
	void Reset_PendingEntryState();
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Begin_StageRequest (purpose에 command.ePurpose 전달)
	bool_t Resolve_Stage(
		LOBBY_STAGE eStage,
		LOBBY_COMMAND_PURPOSE purpose,
		LostArk::Shared::WORLD_ID& outWorldId,
		LEVEL& outTargetLevel) const;
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update_EntryApproval
	void Consume_EnterRejected();
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update_EntryApproval
	void Consume_EnterAccepted();
	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Consume_EnterAccepted (reason에 CLevelTransitionService::Get_Status() 전달)
	void Cancel_PendingEntry(
		const string& reason,
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON diagnosticReason,
		const char_t* pDiagnosticSource);

private:
	// 로비가 요청을 선택한 순간부터 승인·거절·만료까지 보관한다. 소켓과 수신 큐는 NetworkManager 소유다.
	// Level_Lobby.cpp의 CLevel_Lobby::Begin_NetworkEntry에서 characterClass·nickname 필드에 값을 기록한다.
	// Level_Lobby.cpp의 CLevel_Lobby::Consume_EnterAccepted에서 targetLevel 값을 읽는다.
	struct PENDING_ENTRY final
	{
		ENTRY_STATE phase = ENTRY_STATE::IDLE;
		LostArk::Shared::WORLD_ID worldId = LostArk::Shared::WORLD_ID::END;
		LEVEL targetLevel = LEVEL::END;
		LOBBY_COMMAND_PURPOSE purpose = LOBBY_COMMAND_PURPOSE::GAMEPLAY;
		CHARACTER_CLASS_ID characterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
		string nickname;
		uint8_t voiceType = LostArk::Shared::MIN_VOICE_TYPE;
		string serverHost;
		bool_t usesPendingCreation = false;
		std::chrono::steady_clock::time_point approvalDeadline{};
		std::chrono::steady_clock::time_point startupDeadline{};
		std::chrono::steady_clock::time_point nextConnectAttempt{};
		uint32_t connectAttempts = 0u;
	};
	PENDING_ENTRY m_Entry;
	bool_t m_hasRecoveryDiagnostic = false;
	CLIENT_RECOVERY_DIAGNOSTIC m_RecoveryDiagnostic;
	string m_strStatus = "Choose a stage directly or open Character Select to change class.";
	static CLevel_Lobby* s_pActiveInstance;

public:
	// 대표 호출 위치 · LevelNavigationPanel.cpp의 CDeveloperLevelNavigation::Render
	static bool_t Can_SubmitProductCommand();
	// 대표 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update_CharacterSelectWindow (eStage에 LOBBY_STAGE::BERN 전달)
	static bool_t Submit_ProductCommand(LOBBY_STAGE eStage);
	// 대표 호출 위치 · LevelNavigationPanel.cpp의 CDeveloperLevelNavigation::Render
	static string Get_ProductStatus();

public:
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Create
	virtual HRESULT Initialize() override;
	// 호출 위치 · LevelRegistry.cpp의 CreateLobby
	static unique_ptr<CLevel_Lobby> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
};

NS_END
