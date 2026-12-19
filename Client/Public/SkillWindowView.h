#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CUITextureCache;
class CHUDRuntimeView;

/* Runtime (Release-safe) skill window overlay, toggled with K. Shows the local player's full
skill roster from Data/UI/SkillWindow/<ClassId>.skillroster.json -- a display-only catalog,
separate from Data/Balance/PlayerSkills.json's gameplay-active subset -- next to static
tripod and rune panels that mirror the reference layout's structure but carry no selection
state yet (CLAUDE.md scopes actual tripod/rune application out of this pass). Quick-slot
registration (clicking a skill onto a HUD slot) is a separate follow-up, not wired here. */
class CSkillWindowView final
{
public:
	CSkillWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CSkillWindowView();

public:
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_Bars
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bOpen;
	}
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Hide_SpectatorPrivateHUD
	// m_bOpen를 반전해 다음 호출에서 반대 상태를 사용하게 한다.
	void Toggle();

	/* No-op while closed. characterClass selects which class's roster document loads and
	which rows show, since each class owns a different skill set. */
	void Render(CHARACTER_CLASS_ID characterClass);

private:
	// Get_Roster로 읽는 스킬 창 목록의 한 행이다. 스킬 ID를 표시 이름·스탠스와 아이콘 경로에 대응시킨다.
	struct SKILL_ROSTER_ENTRY
	{
		LostArk::Shared::SKILL_ID iSkillId = LostArk::Shared::INVALID_SKILL_ID;
		string strDisplayName;
		string strStance;
		string strIconPath;
	};

private:
	/* Parses Data/UI/SkillWindow/<ClassId>.skillroster.json for characterClass if it has not
	been loaded yet this run. A document that fails parse/validate leaves that class absent
	from m_Rosters, so Render shows a status line instead of a half-built list. */
	const vector<SKILL_ROSTER_ENTRY>* Get_Roster(CHARACTER_CLASS_ID characterClass);

private:
	unique_ptr<CUITextureCache> m_pTextureCache;
	unique_ptr<CHUDRuntimeView> m_pBackgroundView;
	unordered_map<int32_t, vector<SKILL_ROSTER_ENTRY>> m_Rosters;
	unordered_map<int32_t, string> m_RosterLoadStatus;

	bool_t m_bOpen = false;
	LostArk::Shared::SKILL_ID m_SelectedSkillId = LostArk::Shared::INVALID_SKILL_ID;

public:
	/* Owns a second CHUDRuntimeView pointed at Data/UI/SkillWindow/SkillWindow_Layout.json
	(authored the same way as HUD_Layout.json, via CHUDLayoutTool's "Skill Window" document)
	so the panel/tripod-plate art you place there draws as this window's own background
	instead of a plain ImGui panel. */
};

NS_END
