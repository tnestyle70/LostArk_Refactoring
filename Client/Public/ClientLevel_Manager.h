#pragma once

// 제품 레벨의 진입과 교체를 처리한다. 표시 자원은 도구가 차용하는 동안 유지한다.

#include "LobbyCommandService.h"
#include "ClientPresentationResources.h"

NS_BEGIN(Client)

struct CLIENT_RECOVERY_DIAGNOSTIC;
class ILevelFrameTools;

// 제품 Level의 입장과 표시 프로필을 관리한다. 활성 CLevel의 소유권 및 교체는 Engine의 CLevel_Manager에 있다.
class CClientLevel_Manager final
{
public:
	CClientLevel_Manager& operator=(const CClientLevel_Manager&) = delete;
	// CMainApp::Initialize가 장치 준비 후 생성한다. 레벨을 교체할 때 앱이 소유한 장치와 컨텍스트를 사용한다.
	CClientLevel_Manager(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	CClientLevel_Manager(const CClientLevel_Manager&) = delete;

	// CMainApp::Initialize와 Apply_LevelRequest의 LOAD 분기가 호출한다. target은 도착할 레벨이고 token은 완료·취소할 로비 명령을 식별한다.
	HRESULT Enter_LoadingLevel(
		LEVEL target,
		LOBBY_COMMAND_TOKEN token = INVALID_LOBBY_COMMAND_TOKEN,
		CLIENT_RECOVERY_DIAGNOSTIC* pFailure = nullptr);
	// 입력을 읽기 전에 이전 방의 AI 응답과 캐릭터 선택 복귀를 확인하고 전환 요청을 적용한다.
	// CMainApp::Update가 현재 프레임 호스트를 넘긴다.
	// 활성 레벨이 갱신되는 도중 그 자신을 교체하지 않도록 예약된 전환은 이 호출 지점에서 처리한다.
	void Update_LevelTransition(ILevelFrameTools& tools);

	// MainApp의 도구가 같은 프로필·조명·재생기를 차용한다. 앱은 도구를 먼저 해제한다.
	CClientPresentationResources& Presentation()
	{
		return m_Presentation;
	}

private:
	// Update_LevelTransition에서 준비 작업의 취소 완료를 확인한 뒤 요청을 꺼낸다. LOAD는 Loading을 열고 ACTIVATE는 준비된 목적지를 활성화한다.
	// Update_LevelTransition 한 곳에서 대기 요청을 소비한다.
	// UI와 로더는 요청을 예약하고 활성 프로필의 교체·실패 복구는 이 함수가 처리한다.
	void Apply_LevelRequest(ILevelFrameTools& tools);

	// 엔진 초기화가 반환한 COM 핸들은 MainApp에 있다. 같은 핸들을 제품 Level 생성과 월드 연출에 사용한다.
	const ComPtr<ID3D11Device>& m_pDevice;
	const ComPtr<ID3D11DeviceContext>& m_pContext;

	CClientPresentationResources m_Presentation;

};

NS_END
