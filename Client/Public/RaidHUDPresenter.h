#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CUILayoutRuntime;
class CWorldHealthBarView;
class CEstherCutinPresentationService;
class CSkillWindowView;

// 보스/에스더 레이아웃, 세계 체력바와 전투 글자의 표시 상태를 한 앱 동안 보유한다.
// 로컬 입력과 서버 복제는 원 소유자가 처리하며, 두 아레나의 관전 갱신도 같은 presenter를 사용한다.
class CRaidHUDPresenter final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CRaidHUDPresenter& operator=(const CRaidHUDPresenter&) = delete;

private:
	CRaidHUDPresenter& operator=(CRaidHUDPresenter&&) noexcept;

public:
	CRaidHUDPresenter();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CRaidHUDPresenter(const CRaidHUDPresenter&) = delete;
	~CRaidHUDPresenter();

	// BossUI와 월드/에스더 사이에 던전 타이머가 생성되도록 최초 STATIC sprite의 순서를 나눈다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_BossLayout(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_WorldAndEsther(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_Bars
	static bool_t Is_MvpResultPageOpen();
	// 대표 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Update_Bars(LEVEL level, f32_t delta, const CSkillWindowView* skillWindow);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput (반환값을 cutin에 저장)
	// m_pEstherCutinService이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CEstherCutinPresentationService* Find_EstherCutin() const
	{
		return m_pEstherCutinService.get();
	}
	// 최종 카메라를 사용해 머리 위 기믹과 월드 HP를 투영한다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_HUDProjection
	void Update_WorldHealthBars(f32_t delta, bool_t screenSuppressed);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_HUDProjection
	void Update_MechanicBarAnchor(bool_t screenSuppressed);

	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void RenderBossHealthBarText(const CSkillWindowView* skillWindow);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void RenderEstherGaugeText(const CSkillWindowView* skillWindow);
	// 대표 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductText
	void RenderDamageNumbers(const CSkillWindowView* skillWindow);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_DeathText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_RaidClearText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_ItemAnnounceText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_WorldHealthBarText();
	// 대표 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void RenderHUDBarPositionControls();

private:
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_Bars
	bool_t Is_KoukuBossHealthBarHidden() const;
	// 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_Bars
	void Update_BossHealthBar();
	// 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_Bars
	void Update_EstherGauge(f32_t delta, LEVEL level, uint32_t maximum);
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_Bars
	void Hide_BossHealthBar();
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_Bars
	void Hide_EstherUI();
	// 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::RenderHUDBarPositionControls (반환값을 offsets에 저장)
	array<f32_t, 12> Get_HealthBarPositions() const;
	// 대표 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::Save_HealthBarPositions
	bool_t Set_HealthBarPositions(const array<f32_t, 12>& offsets);
	// 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::RenderHUDBarPositionControls (반환값을 mechanicScale에 저장)
	array<f32_t, 2> Get_MechanicBarScale() const;
	// 대표 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::Save_HealthBarPositions
	bool_t Set_MechanicBarScale(const array<f32_t, 2>& scale);
	// 대표 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::Save_HealthBarPositions
	bool_t Set_ValtanMechanicTuning(const array<f32_t, 8>& tuning);
	// 대표 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::Set_MechanicBarScale
	void Apply_MechanicBarRect();
	// 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::RenderHUDBarPositionControls
	bool_t Save_HealthBarPositions(string& status);
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Initialize_WorldAndEsther
	bool_t Reload_HealthBarPositions(string& status);

	inline static constexpr const char* HUD_MECHANIC_SLOTS[] = {
		"Boss_StaggerBg", "Boss_StaggerTrack", "Boss_StaggerFill"};
	// ViewModel의 Server 피격 정보에 Client 표시 시각·애니메이션 상태를 더한 숫자 표시 기록이다.
	// RaidHUDCombatText.cpp의 CRaidHUDPresenter::RenderDamageNumbers에서 dSpawnSeconds·eCardMazeSuit 필드에 값을 기록한다.
	// RaidHUDCombatText.cpp의 CRaidHUDPresenter::RenderDamageNumbers에서 dSpawnSeconds·eHitFlag 값을 읽는다.
	struct FLOATING_DAMAGE_NUMBER
	{
		LostArk::Shared::NET_ENTITY_ID iTargetNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		LostArk::Shared::PLAYER_ID iSourcePlayerId = LostArk::Shared::INVALID_PLAYER_ID;
		f64_t dSpawnSeconds = 0.0;
		float3_t vWorldPosition = {};
		uint64_t iAmount = 0;
		bool_t isOutgoing = false;
		// 0은 피해량, 1은 카운터, 2는 무력화 성공이다.
		uint8_t iMechanicSuccess = 0u;
		// NONE이면 iAmount를 피해량으로, 문양이 있으면 카드 미로 사냥꾼의 조각 수로 표시한다.
		LostArk::Shared::MECHANIC_CARD_SYMBOL eCardMazeSuit = LostArk::Shared::MECHANIC_CARD_SYMBOL::NONE;
		// 피격 종류에 대응하는 숫자 색과 재생 구간을 고른다.
		LostArk::Shared::DAMAGE_HIT_FLAG eHitFlag = LostArk::Shared::DAMAGE_HIT_FLAG::NORMAL;
		// 같은 대상의 여러 숫자가 겹치지 않도록 anchor에서 벌리는 기준 pixel 거리다.
		// 원본 영상에서 추적한 수치가 아닌 프로젝트 표시값이다.
		f32_t fScatterX = 0.f;
		f32_t fScatterY = 0.f;
	};
	// BossUI.json의 layout을 보관한다. 보스 HP는 class별 전투 HUD와 따로 갱신한다.
	unique_ptr<CUILayoutRuntime> m_pBossUIView = {nullptr};
	unique_ptr<CWorldHealthBarView> m_pWorldHealthBarView = {nullptr};
	// X/Y 쌍 순서는 기믹·아군·일반 몬스터·쿠크세이튼·쿠크·발탄이다.
	array<f32_t, 12> m_HealthBarOffsets{}, m_SavedHealthBarOffsets{};
	// 기믹 줄에 적용할 너비/높이 배율이다. 기준 rect를 직접 덮어쓰지 않는다.
	array<f32_t, 2> m_MechanicBarScale{1.f / 3.f, 1.f};
	array<f32_t, 2> m_SavedMechanicBarScale{1.f / 3.f, 1.f};
	// 그룹마다 머리 기준 X/Y offset과 너비/높이 배율을 둔다. 발탄 무력화와 갑옷 PNG는 각각 조절한다.
	array<f32_t, 8> m_ValtanMechanicTuning{0.f, 0.f, 1.f / 3.f, 1.f, -24.f, -40.f, 1.f, 1.f};
	array<f32_t, 8> m_SavedValtanMechanicTuning{0.f, 0.f, 1.f / 3.f, 1.f, -24.f, -40.f, 1.f, 1.f};
	bool_t m_bValtanStaggerDebug = false;
	bool_t m_bValtanArmorBreakDebug = false;
	array<float4_t, 3> m_MechanicBarBaseRects{};
	array<bool_t, 3> m_MechanicBarHasBase{};
	// 최종 카메라 갱신 뒤 월드 HP bar와 같은 실제 머리 anchor에서 읽은 화면 위치다.
	float2_t m_MechanicBarHeadAnchor{};
	bool_t m_bMechanicBarHasHeadAnchor = false;
	bool_t m_bMechanicBarUIAllowed = false;
	string m_strHealthBarPositionStatus;
	// 레이드 공통 에스더 gauge의 STATIC layout을 보관한다.
	unique_ptr<CUILayoutRuntime> m_pEstherUIView = {nullptr};
	bool_t m_bEstherVisible = false;
	// 에스더 전면 컷인 flipbook을 소유한다. gauge UI 뒤에 생성해 gauge와 전투 HUD 위에 그린다.
	unique_ptr<CEstherCutinPresentationService> m_pEstherCutinService = {nullptr};
	vector<FLOATING_DAMAGE_NUMBER> m_FloatingDamageNumbers;
	// 보스 줄 전환과 피격을 감지하는 이전 상태다. 줄 감소 시 흰 fill과 교차 fade하고 HP 감소 시 fill 끝에 광택을 준다.
	// 원본 mark의 확장·감쇠 움직임은 절차적 표시로 근사하며 별도 원본 이미지 추출 성공을 의미하지 않는다.
	string m_strPreviousBossArchetypeId;
	uint32_t m_iPreviousBossBarsRemaining = 0u;
	f64_t m_dBossBarTickFlashStartSeconds = -1.0;
	uint64_t m_iPreviousBossCurrentHp = 0u;
	uint64_t m_iPreviousBossMaximumHp = 0u;
	f64_t m_dBossHitGlowStartSeconds = -1.0;
	f32_t m_fBossHitGlowFillRatio = 0.f;
	// rolling damage buffer에서 이미 띄운 snapshot batch를 구분하는 Server tick 커서다.
	// 동일 snapshot의 이벤트들은 같은 tick으로 묶이므로 처리한 이전 batch가 buffer에서 잘려도 중복 표시하지 않는다.
	uint32_t m_iLastRenderedDamageServerTick = 0u;
	f64_t m_dLastDamageSeconds = -1000.0;

public:
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Shutdown
	void Shutdown();
};
NS_END
