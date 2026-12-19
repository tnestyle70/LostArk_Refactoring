#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CUILayoutRuntime;

// 제품 UI 관리자가 소유한다. 선택한 장비와 요청 번호를 묶어 Server가 보낸 결과만 해당 창에 표시한다.
class CItemUpgradeWindow final
{
private:
	CItemUpgradeWindow& operator=(CItemUpgradeWindow&&) noexcept;

public:
	CItemUpgradeWindow();
	~CItemUpgradeWindow();

public:
	// 대표 호출 위치 · ClientUIManager.h의 CClientUIManager::Open_ItemUpgradeWindow
	void Open();
	// 대표 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Close_UpgradeForLoading
	void Close();
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Is_AnyRuntimeWindowOpen
	// 현재 m_bItemUpgradePreviewVisible 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bItemUpgradePreviewVisible;
	}
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Update(f32_t fTimeDelta);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_Text();
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Register_UITextOccluders
	void Register_TextOccluder() const;

private:
	// 재련 요청·응답의 화면 단계다. WAITING은 응답/공개 대기, SUCCESS/FAIL은 결과 modal이며 확인 전 새 시도를 막는다.
	enum class ITEM_UPGRADE_ATTEMPT_RESULT
	{
		NONE,
		WAITING,
		SUCCESS,
		FAIL
	};

	// UI 합성 뒤 빈 버튼 그림 위에 흰색 "장비 재련"을 그린다.
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Render_Text
	void RenderItemUpgradeButtonText();
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Render_Text
	void RenderItemUpgradeLevelText();
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Render_Text
	void RenderItemUpgradeMaterialCounts();
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Render_Text
	void RenderItemUpgradeGaugePercentText();
	// WAITING에서 대기 원 위에 "화면을 클릭하여 결과 즉시 확인"을 표시한다.
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Render_Text
	void RenderItemUpgradeResultWaitText();
	// SUCCESS frame 위에 아이템 이름·등급·"재련 성공"을 표시한다.
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Render_Text
	void RenderItemUpgradeSuccessDetailText();
	// FAIL frame 위에 아이템 이름·"재련 실패"를 표시한다. 강화 단계는 그대로다.
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Render_Text
	void RenderItemUpgradeFailDetailText();
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Render_Text
	void RenderItemUpgradeListText();
	// 대표 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Close
	void Hide_ItemUpgrade();
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update
	void Update_ItemUpgradeSelection();
	// 성장 버튼을 누르면 gauge를 0부터 다시 채우고 CoreFlash를 한 번 시작한다.
	// 100%가 될 때까지 WingedRingGold·LevelUpMotion2Big·CompleteEffect는 숨긴다.
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update
	void Update_ItemUpgradeGrowButton();
	// 선택한 인벤토리 identity와 기대 강화 단계를 Server 재련 요청에 담는다.
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update
	void Update_ItemUpgradeReforgeButton();
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update
	void Update_ItemUpgradeServerResult();
	// 요청과 일치하는 Server 결과가 도착해야 클릭으로 결과를 공개한다. 응답 대기 중에는 성공을 만들어 내지 않는다.
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update
	void Update_ItemUpgradeResultWaitClick();
	// 표시 중인 성공/실패 확인 버튼을 누르면 결과 modal을 닫고 gauge를 대기 상태 0%로 되돌린다.
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update
	void Update_ItemUpgradeResultOkButton();
	// 재련 요청/결과 닫기 때 gauge를 대기 0%로 돌려 이전 완료 표시를 지운다.
	// 대표 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update_ItemUpgradeReforgeButton
	void Reset_ItemUpgradeIdleGauge();
	// 결과 modal 뒤의 기본 중앙 패널을 숨기거나 복원한다. 완료 이펙트는 성장/초기화 흐름이 따로 관리한다.
	// 대표 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Open
	void Set_ItemUpgradeCenterPanelVisible(bool_t bVisible);

	// 재련 layout과 gauge/결과 연출을 보관한다. 실제 강화 단계는 Server 응답을 읽으며 P 키는 캐릭터 정보 창이 사용한다.
	unique_ptr<CUILayoutRuntime> m_pItemUpgradeView = {nullptr};
	bool_t m_bItemUpgradePreviewVisible = false;
	// BuildItemUpgradeSlots의 현재 표시 목록에 대한 index다. 행 선택으로 바뀌며 열기·프레임 동기화 때 유효 범위로 제한한다.
	int32_t m_iItemUpgradeSelectedSlot = 0;
	// 성장 버튼이 시작한 0~100 표시값이다. gauge와 퍼센트 글자가 같은 값을 읽는다.
	int32_t m_iItemUpgradePreviousPercent = 0;
	// 0→100 채우기 진행 여부다. 완료 이펙트는 채우기 중 숨기고 100에서 표시하며 SmeltGlow는 대기 0%에서만 반복한다.
	bool_t m_bItemUpgradeGrowing = false;
	f64_t m_dItemUpgradeGrowStartSeconds = -1.0;
	// 채우기 완료 뒤 WingedRingGold·LevelUpMotion2Big의 alpha 0→1 시작 시각이다.
	// 음수는 fade 대기가 없음을 뜻하며 새 클릭마다 초기화한다.
	f64_t m_dItemUpgradeCompleteRevealStartSeconds = -1.0;
	// 성장 클릭 때 CoreFlash를 한 번 시작할 예약이다. 프레임 갱신이 소비해 비우며 ShockwaveRing은 28프레임/20fps 뒤에 예약한다.
	bool_t m_bItemUpgradeCoreFlashPending = false;
	f64_t m_dItemUpgradeShockwaveScheduledAt = -1.0;
	ITEM_UPGRADE_ATTEMPT_RESULT m_eItemUpgradeAttemptResult = ITEM_UPGRADE_ATTEMPT_RESULT::NONE;
	// 결과 연출만 위한 상태다. 실제 강화 단계는 Server 인벤토리 snapshot에서 읽는다.
	bool_t m_bItemUpgradePendingAttemptSuccess = false;
	bool_t m_bItemUpgradeResultUnavailable = false;
	uint32_t m_iNextItemUpgradeRequest = 1;
	uint32_t m_iPendingItemUpgradeRequest = 0;
	f64_t m_dItemUpgradeRequestDeadline = -1.0;
	string m_strItemUpgradeAttemptItemId;
	string m_strItemUpgradeAttemptIcon;
	wstring m_strItemUpgradeAttemptName;
	LostArk::Shared::EQUIPMENT_SLOT m_eItemUpgradeAttemptSlot = LostArk::Shared::EQUIPMENT_SLOT::NONE;
	uint16_t m_iItemUpgradeConfirmedLevel = 0;
	// SmeltSuccess/Fail 표시 후 120프레임/30fps에 맞춘 4초 대기의 만료 시각이다. 애니메이션 완료 통지를 받는 값은 아니다.
	// 그 뒤 대기 원과 burst를 숨겨 결과 문구만 남기며 음수는 종료 예약이 없음을 뜻한다.
	f64_t m_dItemUpgradeResultSettleAt = -1.0;

public:
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Shutdown
	void Shutdown();
};

NS_END
