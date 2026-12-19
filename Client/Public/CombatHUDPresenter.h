#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "CombatHUDViewModel.h"

NS_BEGIN(Client)

class CUILayoutRuntime;
class CVehicleWindowView;

// 제품 UI 관리자가 보유한다. 서버 복제를 화면에 반영하고 관전 대상별 애니메이션 이력을 저장한다.
class CCombatHUDPresenter final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CCombatHUDPresenter& operator=(const CCombatHUDPresenter&) = delete;

	// STATIC 레이아웃과 표시 정의는 기존 창 겹침 순서에 맞추어 각각 준비한다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_Layout(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Load_SlotDefinitions();

	// 아이템 드래그 등 외부 소비자가 이 프레임의 슬롯 rect를 읽거나 슬롯을 갱신할 때만 차용한다.
	// 대표 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_QuickSlotDrag
	CUILayoutRuntime* Get_Layout() const
	{
		return m_pHUDRuntimeView.get();
	}
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_CombatHUD
	// 현재 m_bHudSpectating 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Spectating() const
	{
		return m_bHudSpectating;
	}
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_DungeonTimer
	// 이 객체에 저장된 m_iHudSubjectEntityId 값을 반환한다.
	LostArk::Shared::NET_ENTITY_ID Get_SubjectId() const
	{
		return m_iHudSubjectEntityId;
	}
	// 대표 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_WaterGunHud
	static bool_t Uses_WaterGunHUD(uint32_t level, const HUD_PLAYER_STATE& player);

	// 공용·직업 슬롯을 먼저 적용하고 로컬 아이템 슬롯 갱신 뒤 현재 모드가 덮어쓴다.
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Prepare_CombatHUDSlots
	void Update_ClassSlots();
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_CombatHUD
	void Update_ModeSlots(const CVehicleWindowView* vehicles);
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_CombatHUD
	void Finish_Update(f32_t delta);
	// 화면용 snapshot 복사본만 소유한다. controller·사망 UI·인벤토리는 singleton의 로컬 상태를 계속 읽는다.
	// 대표 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Begin_InputFrame
	bool_t Refresh_CombatHUDSubject(bool_t bOnlyIfChanged);
	const HUD_PLAYER_STATE& Get_CombatHUDPlayer() const;
	// 대표 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_SpecialSlot (반환값을 kouku에 저장)
	HUD_KOUKU_GIMMICK_STATE Get_CombatHUDGimmick() const;
	// m_pHUDRuntimeView의 슬롯만 숨긴다. 보스·에스더 등 별도 view는 각 Hide 함수가 맡는다.
	// 대표 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Initialize_Layout
	void Hide_CombatHUD();
	// UI 합성 뒤 스킬·특수·아이템 슬롯 그림 위에 단축키 글자를 그린다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void RenderQuickSlotKeyLabels();
	// class quick slot 밖 스킬의 남은 쿨다운 비율을 catalog cooldownMs로 계산한다. 0은 준비 완료이며 슬롯 위 초 단위 글자도 예약한다.
	// 대표 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_ItemQuickSlots (iSkillId에 pDefinition->iBattleSkillId 전달)
	f32_t Resolve_HudCooldownRatio(
		const HUD_PLAYER_STATE& player, uint32_t iSkillId, uint32_t iCooldownMs, const string& strTextSlotId);
	// 충전 gauge와 같은 표시 조건으로 스킬 이름을 track 가운데 그린다. EndFrame 이후의 제품 텍스트 pass를 사용한다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void RenderChargeGaugeText();
	// 스킬 슬롯·도화가 Z/X 위의 남은 초 글자를 EndFrame 이후 표시한다.
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Render_CooldownText
	void RenderSkillCooldownText(bool_t skillWindowOpen, const string (&itemSlots)[4]);
	// 제품 UI 합성 뒤 같은 표시 조건으로 HUD 글자와 보스 이름·HP·남은 줄 수를 그린다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void RenderCombatHUDText(bool_t skillWindowOpen);

#ifdef _DEBUG
	// 미리보기가 슬롯을 배정하는 동안 표시 정의의 원본 컨테이너를 차용하지 않도록 값으로 돌려준다.
	// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Get_ModePreview에서 참조하는 자료형이다.
	struct MODE_PREVIEW
	{
		size_t iSkillCount;
		bool bRandomOrder;
	};
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::RenderKoukuUiPreviewControls (mode에 m_KoukuUiPreview.eHudMode 전달)
	optional<MODE_PREVIEW> Get_ModePreview(HUD_KOUKU_HUD_MODE mode) const;
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::RenderKoukuUiPreviewControls
	// m_KoukuHudModes의 원소 수를 반환한다.
	size_t Get_ModeCount() const
	{
		return m_KoukuHudModes.size();
	}
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	// m_HudSkillBuffIcons의 원소 수를 반환한다.
	size_t Get_BuffIconCount() const
	{
		return m_HudSkillBuffIcons.size();
	}
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools (반환값을 icon에 저장)
	const string* Find_BuffIcon(uint32_t id) const;
#endif

private:
	CCombatHUDPresenter& operator=(CCombatHUDPresenter&&) noexcept;
	// KoukuHudModes.json 한 모드의 문양과 Q..F 아이콘 목록이다. 기믹 순서가 있으면 재배치하며 스킬 없는 슬롯은 비운다.
	// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Load_KoukuHudModes에서 strDisplayName·strIconPath 필드에 값을 기록한다.
	struct KOUKU_HUD_MODE_SKILL
	{
		string strDisplayName;
		string strIconPath;
	};

	// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Load_KoukuHudModes에서 bRandomOrder·strEmblemSlot 필드에 값을 기록한다.
	// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Get_ModePreview에서 Skills 값을 읽는다.
	struct KOUKU_HUD_MODE_DEF
	{
		string strId;
		string strEmblemSlot;
		bool_t bRandomOrder = false;
		vector<KOUKU_HUD_MODE_SKILL> Skills;
	};

	// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_SkillSlotMarks에서 참조하는 자료형이다.
	struct HUD_SKILL_MARK
	{
		uint32_t iSkillId = 0u;
		string strMark;
	};

	// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Load_HudQuickSlotData에서 bDebuff·strIconAsset 필드에 값을 기록한다.
	// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_BuffBar에서 bDebuff·strStance 값을 읽는다.
	struct HUD_BUFF_SOURCE
	{
		string strSource;
		string strStance;
		bool_t bDebuff = false;
		string strIconAsset;
	};

	// HUD 갱신이 그 프레임의 쿨다운·buff 남은 시간 글자를 예약한다. 제품 텍스트 단계가 소비한다.
	// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_SpecialSlot에서 strSlotId 값을 읽는다.
	struct HUD_TIMED_TEXT
	{
		string strSlotId;
		uint32_t iEndTick = 0u;
		bool_t bDebuff = false;
		bool_t bUnderSlot = false;
	};
	// 대표 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_KoukuHudMode (mode에 kouku.eHudMode 전달)
	const KOUKU_HUD_MODE_DEF* Find_KoukuMode(HUD_KOUKU_HUD_MODE mode) const;
	// HealthBar/ManaBar는 빈 배경을 유지하고 별도 Fill 슬롯의 g_FillRatio로 현재/최대 HP·resource 비율을 표시한다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots
	void Update_PlayerHealthManaBar();
	// 해양 HUD의 보급량·노트 속도와 슬롯·버튼 단축키 글자를 표시한다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::RenderQuickSlotKeyLabels
	void RenderShipHudTexts();
	// 쿠크 HUD 모드가 있으면 class identity와 T/V를 숨기고 Q..F에 모드 아이콘·쿨다운을 덮어쓴다.
	// 기본 스킬 아이콘·쿨다운 갱신 뒤 실행하며 모드가 없으면 추가 문양 슬롯을 숨긴다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ModeSlots
	void Update_KoukuHudMode();
	// 탑승 HUD가 class identity 대신 탈것 문양과 전용 스킬을 표시한다.
	// 쿠크 HUD 갱신 뒤 실행하며 미탑승 상태의 문양은 기본 ownerClass 갱신에서 숨긴다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ModeSlots
	void Update_VehicleHud(const CVehicleWindowView* pVehicles);
	// Server가 마하라카 물총 장착을 알리면 줍기 문양과 Q/W/E/R 물총 스킬·복제된 쿨다운을 표시한다.
	// 탈것 HUD 다음에 실행하고 class identity·T/V를 숨기며 A/S/D/F는 빈 어두운 슬롯으로 둔다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ModeSlots
	void Update_WaterGunHud();
	// Space 이동 스킬 또는 탑승 탈것의 Space 돌진 쿨다운을 문양 위에 표시한다.
	// 쿨다운이 없거나 쿠크 상호작용 모드이면 숨기며 탈것 HUD 다음에 갱신한다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ModeSlots
	void Update_SpecialSlot(const CVehicleWindowView* pVehicles);
	// 복제된 탈것·방어 태세·침묵·속박·공포 등의 상태로 buff/debuff 줄을 구성한다.
	// 아이콘 정의는 HudBuffSources.json, 남은 시간 글자는 RenderSkillCooldownText가 담당한다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ModeSlots
	void Update_BuffBar(const CVehicleWindowView* pVehicles);
	// SkillSlotMarks.json의 combo/holding/perfectCombo 표시와 Server combo 입력 시간의 원형 표시를 갱신한다.
	// 탑승 또는 쿠크 모드에서는 숨긴다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots
	void Update_SkillSlotMarks();
	// SkillSlotMarks.json과 HudBuffSources.json을 읽는다. 파일 누락·오류는 해당 표시를 비운 상태로 처리한다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Load_SlotDefinitions
	void Load_HudQuickSlotData();
	// KoukuHudModes.json의 모드 정의를 읽는다. 누락·오류면 빈 목록을 유지해 임의 모드를 표시하지 않는다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Load_SlotDefinitions
	void Load_KoukuHudModes();
	// Server의 combo stage·action 시작 tick과 PlayerSkills.json의 stage 길이로 HOLD 진행률을 재구성한다.
	// 네트워크에 연속 충전 퍼센트가 없으므로 관측한 단계 시간을 사용한다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots
	void Update_ChargeGauge();
	// 창술사의 3구간 identity를 퍼센트별 Gauge0/1/2 키프레임과 최초 점화→유지 반복 이펙트로 표시한다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots
	void Update_LanceMasterIdentityGauge();
	// Server snapshot의 identity·태세·socket 수로 가디언나이트 구슬과 Embereth 10개 socket을 표시한다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots
	void Update_GuardianKnightIdentity();
	// class·stance에 대응한 스킬 아이콘을 Skill_<X>_Icon에 넣는다. 기존 Frame 슬롯은 sprite 순서상 위에 남긴다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots
	void Update_SkillIcons();
	// 스킬 쿨다운을 g_ArcRatio로 원형 clip한다. 12시 방향에서 시계 방향으로 줄이며 남은 초 글자는 별도 텍스트 pass다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots
	void Update_SkillCooldowns();
	// 준비 완료→사용 불가 전환을 감지해 Skill_<X>_Flash 키프레임을 한 번 재생한다.
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots
	void Update_QuickSlotFlash();

private:
	// sprite는 STATIC Layer에 등록된다. 이 객체는 해당 레이아웃과 관전 표시의 이력만 소유한다.
	unique_ptr<CUILayoutRuntime> m_pHUDRuntimeView;
	vector<KOUKU_HUD_MODE_DEF> m_KoukuHudModes;
	vector<HUD_SKILL_MARK> m_HudSkillMarks;
	vector<pair<string, string>> m_HudSkillMarkAssets;
	vector<HUD_BUFF_SOURCE> m_HudBuffSources;
	// SkillBuff ID를 HudBuffIcons.json의 이미지에 대응시킨다. snapshot에만 있고 정의가 없는 buff는 슬롯을 그리지 않는다.
	unordered_map<uint32_t, string> m_HudSkillBuffIcons;
	vector<HUD_TIMED_TEXT> m_HudTimedTexts;
	bool_t m_bHudSpecialSlotShown = false;
	// 로컬 플레이어가 배에 탔을 때 해양 HUD가 숨긴 HP/마나·아이템·class 특수 슬롯의 글자도 숨기는 표시 상태다.
	bool_t m_bShipHudActive = false;
	// Update_VehicleHud가 채우는 보급량/최대 보급량과 노트 단위 선박 속도다.
	uint32_t m_iShipSupply = 0u;
	uint32_t m_iShipSupplyMax = 0u;
	f32_t m_fShipKnots = 0.f;
	// 아래 cache는 메인 스레드의 관전 표시 전용이다. Level 캐시의 포인터를 프레임 너머 보관하지 않는다.
	HUD_PLAYER_STATE m_HudObservedPlayer;
	HUD_KOUKU_GIMMICK_STATE m_HudObservedGimmick;
	LostArk::Shared::NET_ENTITY_ID m_iHudSubjectEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	uint32_t m_iHudSubjectLevel = ETOUI(LEVEL::END);
	CHARACTER_CLASS_ID m_eHudSubjectClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	LostArk::Shared::PLAYER_STANCE_ID m_eHudSubjectStance = LostArk::Shared::PLAYER_STANCE_ID::END;
	HUD_KOUKU_HUD_MODE m_eHudSubjectMode = HUD_KOUKU_HUD_MODE::NONE;
	bool_t m_bHudSpectating = false;
	// 대상의 첫 관측은 이전 대상의 ready→cooldown 효과로 취급하지 않는다.
	bool_t m_bHudSubjectChanged = true;
	bool_t m_bHudQuickSlotFlashActive[10] = {};
	// 표시 대상의 stance가 바뀔 때만 identity 아이콘 전환을 재생한다. END는 최초 관측도 전환으로 만든다.
	LostArk::Shared::PLAYER_STANCE_ID m_ePreviousHudStance = LostArk::Shared::PLAYER_STANCE_ID::NONE;
	// HOLD는 조기 해제로 stage가 짧아질 수 있어 관측한 combo stage·시작 tick으로 실제 누적 시간을 계산한다.
	// 현재 stage의 시작 tick과 앞서 완료한 stage의 ms를 별도 보관하며 INVALID_SKILL_ID는 추적하지 않는 상태다.
	// 단축·건너뛴 stage를 관측하면 같은 스킬 사용 동안 취소를 유지해 충전 gauge를 숨긴다.
	LostArk::Shared::SKILL_ID m_iChargeGaugeTrackedSkillId = LostArk::Shared::INVALID_SKILL_ID;
	uint8_t m_iChargeGaugeTrackedComboStage = 0;
	uint32_t m_iChargeGaugeStageStartTick = 0;
	f32_t m_fChargeGaugeElapsedBeforeCurrentStageMs = 0.f;
	bool_t m_bChargeGaugeCancelled = false;
	// Q/W/E/R/A/S/D/F/T/V 순서의 준비 완료 여부다. ready→not-ready 전환만 사용 이펙트를 시작한다.
	// 준비된 스킬의 cooldown end tick은 매번 현재 tick일 수 있으므로 raw tick 증가로 판정하지 않는다.
	bool_t m_bPreviousQuickSlotReady[10] = {true, true, true, true, true, true, true, true, true, true};
	// 창술사 identity 3구간 각각이 100에 도달하는 전환을 감지해 점화 이펙트를 한 번만 시작한다.
	bool_t m_bLanceGaugeSegmentWasFull[3] = {false, false, false};
	// 제품 표시 시계의 구간별 점화 시작 초다. 단발 점화가 끝난 후 유지 loop로 바꾸며 음수는 비활성이다.
	f64_t m_dLanceGaugeIgniteStartSeconds[3] = {-1.0, -1.0, -1.0};
	bool_t m_bLanceGaugeLoopStarted[3] = {false, false, false};
	// 각 Ember socket의 마지막 show/hide/lock 상태다. 바뀔 때만 전환을 재생하고 같으면 끝 프레임을 유지한다. 빈 값은 최초 상태다.
	string m_EmberSocketStates[10];
	bool_t m_bArtistBrushLoopStarted = false;
	bool_t m_ArtistOrbPopped[3]{};

public:
	// 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Shutdown
	CCombatHUDPresenter();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CCombatHUDPresenter(const CCombatHUDPresenter&) = delete;
	~CCombatHUDPresenter();
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Shutdown
	void Shutdown();
};

NS_END
