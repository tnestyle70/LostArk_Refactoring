#pragma once
// 목적지 로딩 화면과 준비 상태를 소유하고, 완료 시 Level 활성화를 요청하는 Level.

#include "Client_Defines.h"
#include "Level.h"
#include "Loading.h"
#include "LobbyCommandService.h"

NS_BEGIN(Client)

class CCharacterSelectWindowView;
struct CLIENT_RECOVERY_DIAGNOSTIC;

class CLevel_Loading final : public CLevel
{
public:
	// 재정의하는 가상 함수 · CLevel::Update
	virtual void Update(f32_t fTimeDelta) override;
	// 재정의하는 가상 함수 · CLevel::Render
	virtual HRESULT Render() override;

private:
	// 이 프레임에 읽은 워커 완료 여부로 메인의 표현 준비를 진행한다.
	// S_FALSE면 다음 프레임에 계속하고, 실패하면 해당 목적지의 복구를 시작한다.
	HRESULT Update_TargetPreparation(bool_t bLoaderFinished);
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Update
	void Update_LoadProgress(f32_t fTimeDelta, bool_t bLoaderFinished, bool_t bTargetPresentationReady);
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Update
	void Update_ProgressSprites();
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Update
	void Request_LevelActivation();

	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Initialize
	void Initialize_LoadingText();
	HRESULT Ready_LoadingScreen();
	HRESULT Ready_Loader(CLIENT_RECOVERY_DIAGNOSTIC* pFailure);
	// 작업을 취소·합류한 뒤 부분 자원을 회수하고 로비 재시도나 복귀를 연다.
	void Recover_FromFailure(HRESULT result, const char_t* source, const string& detail);
	void Recover_FromEffectFailure();
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Recover_FromFailure
	void Cancel_LobbyCommand(const char_t* pReason);
	// 대표 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Recover_FromFailure
	void Retry_LobbyLoad();
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Initialize
	HRESULT Ready_Layer_Chrome();
	// 워커 실행 중 이펙트 요청을 진행하고, 쿠크 V2 원형은 워커 성공 뒤에 준비한다.
	bool_t Advance_TargetEffectPreparation(bool_t bLoaderFinished);
	bool_t Isolate_EffectPreparationFailure(const string& targetLabel, const string& status);
	// 로비 자체의 로딩이 실패할 때만 연다. 입력과 텍스트가 같은 문서 기준 사각형을 사용한다.
	using RECOVERY_RECT = CLoading::RECOVERY_RECT;
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Recover_FromFailure
	void Show_LoadingRecovery();
	RECOVERY_RECT Read_RecoveryRect(const char_t* slotId, const RECOVERY_RECT& fallback) const;
	// 실패 복구 화면이 열린 프레임에 Update가 입력을 전달한다.
	void Update_RecoveryInput();
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Render
	void Render_LoadingRecoveryProduct();
	// 콜로세움에서는 전용 레이아웃에 경기 안내와 참가자 초상을 표시한다.
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Initialize
	void Ready_ColosseumMatchView();
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Render
#ifdef _DEBUG
	void Render_LoadingProgressDiagnostics();
#endif

private:
	LEVEL m_eNextLevelID = LEVEL::END;
	// 캐릭터 선택 복귀에만 MainApp 소유의 선택창을 빌린다. 초기 로비와 생성 아레나는 이 준비 대상이 없다.
	CCharacterSelectWindowView* m_pCharacterSelectReturn = nullptr;
	bool_t m_bReturnChromeRendered = false;
	string m_strCharacterSelectPreparationStatus;
	f32_t m_fCharacterSelectPreparationProgress = 0.f;
	LOBBY_COMMAND_TOKEN m_iLobbyCommandToken = INVALID_LOBBY_COMMAND_TOKEN;
	unique_ptr<class CLoader> m_pLoader = {nullptr};
	// 로비 실패 복구에 쓰는 제품 스프라이트다. 이 Loading의 Layer_UI가 보관하고 실패를 확정한 뒤에 표시한다.
	unique_ptr<class CUILayoutRuntime> m_pRecoveryView = {nullptr};
	unique_ptr<class CColosseumLoadingView> m_pColosseumLoading;
	bool_t m_isActivationRequested = {false};
	bool_t m_isFailureReported = {false};
	RECOVERY_RECT m_RecoveryMessageRect{}, m_RecoveryRetryRect{};
	bool_t m_isEffectPreparationRegistered = {false};
	bool_t m_isEffectLoadJobStarted = {false};
	uint64_t m_iEffectLoadJobEpoch = 0u;
	vector<string> m_EffectPreparationTargets;
	vector<pair<string, string>> m_KoukuV2EffectTargets;
	bool_t m_isKoukuV2Prepared = false;
	uint64_t m_iKoukuLoadStartedMs = 0u;
	uint64_t m_iKoukuV1StartedMs = 0u;
	bool_t m_isKoukuV1TimingRecorded = false;
	string m_strEffectPreparationStatus;
	string m_strEffectPreparationRegistrationFailure;
	uint32_t m_iEffectPreparationTargetCount = 0u;
	uint32_t m_iEffectPreparationPreparedCount = 0u;
	uint32_t m_iEffectPreparationFailedCount = 0u;

	// 초기화 도중 추가한 스프라이트까지 추적해 이 Loading 인스턴스가 만든 것만 회수한다.
	vector<shared_ptr<class CUI_Sprite>> m_ChromeSprites;
	// 진행률에 따라 위치가 바뀌는 채움·끝점 스프라이트를 고정 배경과 따로 보관한다.
	shared_ptr<class CUI_Sprite> m_pProgressFill = {nullptr};
	shared_ptr<class CUI_Sprite> m_pProgressGlow = {nullptr};
	// ProgressMask의 왼쪽 끝은 고정하고 너비에 현재 진행률을 곱한 범위를 보여준다.
	f32_t m_fProgressMaskLeft = 0.f, m_fProgressMaskWidth = 0.f;
	// 채움 이미지의 바깥 광택을 살리기 위해 원래 배치 사각형을 유지하고 UV로 보이는 구간을 자른다.
	f32_t m_fProgressFillLeft = 0.f, m_fProgressFillWidth = 0.f;
	f32_t m_fProgressFillCenterY = 0.f, m_fProgressFillHeight = 0.f;
	// 끝점 스프라이트는 X축만 현재 진행률을 따르고 나머지 값은 저작 배치를 쓴다.
	f32_t m_fProgressGlowCenterY = 0.f;
	f32_t m_fProgressGlowWidth = 40.f, m_fProgressGlowHeight = 23.f;

	// 로더 단계와 이펙트 준비의 진행률을 합산한다. 표시는 증가 방향으로 보간하고 실제 준비가 끝날 때 100%로 맞춘다.
	f32_t m_fTargetProgress = 0.f;
	f32_t m_fShownProgress = 0.f;

	wstring_t m_strTitleText;
	// 안내 위의 금색 분류 문구. Initialize_LoadingText에서 목적지별로 선택한다.
	wstring_t m_strScenarioLabel;
	wstring_t m_strTipText;

	// 텍스트의 위치 기본값은 LoadingLayout.json의 위치 표시 슬롯으로 교체한다. 색상·크기·정렬은 그리기 단계가 정한다.
	float2_t m_vChromeResolution = {1280.f, 720.f};
	float2_t m_vTitlePos = {640.f, 22.f};
	float2_t m_vScenarioPos = {640.f, 600.7f};
	float2_t m_vTipPos = {660.f, 657.1f};

private:
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Create
	CLevel_Loading(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CLevel_Loading();
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Create
	virtual HRESULT Initialize(
		LEVEL eNextLevelID,
		LOBBY_COMMAND_TOKEN lobbyCommandToken,
		CCharacterSelectWindowView* pCharacterSelectReturn = nullptr,
		CLIENT_RECOVERY_DIAGNOSTIC* pFailure = nullptr);
	// 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Enter_LoadingLevel (반환값을 loading에 저장)
	static unique_ptr<CLevel_Loading> Create(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		LEVEL eNextLevelID,
		LOBBY_COMMAND_TOKEN lobbyCommandToken = INVALID_LOBBY_COMMAND_TOKEN,
		CCharacterSelectWindowView* pCharacterSelectReturn = nullptr,
		CLIENT_RECOVERY_DIAGNOSTIC* pFailure = nullptr);
};

NS_END
