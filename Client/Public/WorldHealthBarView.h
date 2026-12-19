#pragma once

#include "CombatHUDViewModel.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)
class CUILayoutRuntime;

/* One JSON image layout per visible replicated actor. Health comes from the HUD
read model; this view owns neither gameplay values nor the actors' lifetimes. */
class CWorldHealthBarView final
{
public:
	CWorldHealthBarView(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	~CWorldHealthBarView();

public:
	// 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_WorldHealthBars
	void Update(f32_t timeDelta, const vector<HUD_WORLD_HEALTH_BAR_STATE>& states, bool allowed, bool cardMazeActive);
	/* Pair order: ally, normal monster, KoukuSaydon, Kouku, Valtan.
	Reference pixels; each offset moves the complete HP/shield group. */
	// 호출 위치 · RaidHUDBarTuning.cpp의 CRaidHUDPresenter::Set_HealthBarPositions
	bool Set_Offsets(const array<float2_t, 5>& offsets);
	// Reference-pixel head offset and non-accumulating layout scale; debug changes visibility only.
	// 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_WorldHealthBars
	bool Set_ValtanArmorBreakTuning(const float2_t& offset, const float2_t& scale, bool showDebug);
	// Called in the existing world-text pass, after UI occluders are registered.
	// 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Render_WorldHealthBarText
	void Render_Text() const;
	// Shared by the mechanic gauge so both bars follow the visible, interpolated actor.
	// 대표 호출 위치 · WorldHealthBarView.cpp의 CWorldHealthBarView::Update
	static bool Try_GetHeadAnchor(const HUD_WORLD_HEALTH_BAR_STATE& state, float3_t& position);

private:
	// WorldHealthBarView.cpp의 CWorldHealthBarView::Update에서 height·width 값을 읽는다.
	struct RECT
	{
		f32_t x = 0.f, y = 0.f, width = 0.f, height = 0.f;
	};
	// WorldHealthBarView.cpp의 CWorldHealthBarView::Update에서 armorBreakView·hasArmorBreakBaseRect 필드에 값을 기록한다.
	// WorldHealthBarView.cpp의 CWorldHealthBarView::Update에서 armorBreakBaseRect·armorBreakView 값을 읽는다.
	struct BAR
	{
		unique_ptr<CUILayoutRuntime> view;
		unique_ptr<CUILayoutRuntime> armorBreakView;
		array<RECT, 4> rects;
		RECT armorBreakBaseRect;
		bool hasArmorBreakBaseRect = false;

	public:
		~BAR();
	};
	// 호출 위치 · WorldHealthBarView.cpp의 CWorldHealthBarView::Update (반환값을 bar에 저장)
	unique_ptr<BAR> Create_Bar() const;

	// 발탄 방어구 파괴 문구 하나의 표시 위치와 투명도를 m_BreakTexts에 보관한다.
	struct BREAK_TEXT
	{
		float2_t position;
		f32_t alpha = 1.f;
	};
	vector<BREAK_TEXT> m_BreakTexts;
	array<float2_t, 5> m_Offsets{};
	float2_t m_ValtanArmorBreakOffset{-24.f, -40.f};
	float2_t m_ValtanArmorBreakScale{1.f, 1.f};
	bool m_ShowValtanArmorBreakDebug = false;
	ComPtr<ID3D11Device> m_Device;
	ComPtr<ID3D11DeviceContext> m_Context;
	unordered_map<LostArk::Shared::NET_ENTITY_ID, unique_ptr<BAR>> m_Bars;

};
NS_END
