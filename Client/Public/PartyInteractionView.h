#pragma once

#include "Client_Defines.h"
#include "ClientReplication.h"

NS_BEGIN(Client)

class IPlayerCommandSink;
class CUILayoutRuntime;

/* Right-click another replicated player -> "파티초대" context menu -> Server
   invite -> target sees an accept/decline popup -> Server roster sync.
   Shared by every world that replicates other players (Bern, Valtan Arena),
   the same reasoning CWorldPlayerNameplateView already uses -- just with its
   own input/popup state instead of being a pure stateless render helper.
   Same-room-only: targeting is by NetEntityId, the same identity
   Try_PickGroundPlane/CWorldPlayerNameplateView already key off of. There is
   no cross-room player identity (nickname is display text only). */
class CPartyInteractionView final
{
public:
	/* True while either popup owns the mouse, including its opening frame.
	   Callers add LB/RB blocks before gameplay polling; Engine holds each
	   consumed physical press until release, even after the popup closes. */
	enum class INPUT_MODE
	{
		SUSPENDED,
		POPUPS_ONLY,
		WORLD_AND_POPUPS
	};
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	bool_t Update(
		CClientReplication& Replication,
		const shared_ptr<IPlayerCommandSink>& pCommandSink,
		const vector<REPLICATED_PLAYER_VIEW>& OtherPlayers,
		INPUT_MODE inputMode);
	// Notice-only consumers need no popup initialization or gameplay input ownership.
	// 대표 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update
	void Update_TransferNotice(CClientReplication& Replication);
	// 대표 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Render_InvitePopupText
	void Render_TransferNoticeText();
	// 스프라이트 상태는 Update에서 확정하고 글자는 제품 UI의 마지막 텍스트 패스에 제출한다.
	// 대표 호출 위치 · Level_Bern.h의 CLevel_Bern::Render_PartyInviteText
	void Render_InvitePopupText();
	/* Context menu's own nickname + "파티초대" label, same post-EndFrame() text-pass reasoning
	   as Render_InvitePopupText -- called from the same call site, right alongside it. */
	// 대표 호출 위치 · Level_Bern.h의 CLevel_Bern::Render_PartyInviteText
	void Render_ContextMenuText();
	/* Registers whichever popup is up (context menu, invite modal) as a modal text occluder
	   (CUITextOcclusion). Every frame from the level's Update, before anything renders. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_InteractionsAndController
	void Register_TextOccluders() const;

private:
	// 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update
	bool_t Update_ContextMenuTrigger(
		const vector<REPLICATED_PLAYER_VIEW>& OtherPlayers,
		const LostArk::Shared::S2C_PARTY_ROSTER& Roster,
		const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& Match,
		bool_t worldInteractionAllowed);
	// 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update
	void Update_ContextMenuInput(const shared_ptr<IPlayerCommandSink>& pCommandSink);
	// 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update
	void Update_InviteInput(const shared_ptr<IPlayerCommandSink>& pCommandSink);

private:
	unique_ptr<CUILayoutRuntime> m_pInviteView;
	unique_ptr<CUILayoutRuntime> m_pContextMenuView;
	uint32_t m_iNextRequestSequence = 1u;

	bool_t m_hasContextMenuTarget = false;
	bool_t m_hasContextMenuJustOpened = false;
	/* Reference-resolution position the menu's PartyContextMenu_Panel slot was last moved to
	   (Set_SlotPosition), not a raw screen pixel -- Get_SlotRect/Set_SlotPosition both work in
	   that unit. */
	f32_t m_fContextMenuScreenX = 0.f;
	f32_t m_fContextMenuScreenY = 0.f;
	/* PartyContextMenu_HoverHighlight's authored offset from PartyContextMenu_Panel, captured
	   once at Initialize() before either slot is ever moved -- reused on every open instead of
	   re-reading Get_SlotRect at open time, since Set_SlotPosition overwrites the Panel slot's
	   own rect with wherever it was moved to last, which would corrupt this delta after the
	   first open. */
	f32_t m_fContextMenuHighlightOffsetX = 0.f;
	f32_t m_fContextMenuHighlightOffsetY = 0.f;
	LostArk::Shared::NET_ENTITY_ID m_iContextMenuTargetNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	string m_strContextMenuTargetNickname;
	bool m_bContextMercenary = false;
	bool m_bContextGuide = false;
	bool m_bGuideStatusKnown = false, m_bGuideBusy = false, m_bGuideOwned = false;
	bool m_bGuideStartInRange = false;
	float2_t m_ContextPanelSize{}, m_ContextButtonSize{};
	uint64_t m_iContextMatchId = 0u;

	bool_t m_isInvitePopupOpen = false;
	bool_t m_hasInvitePopupJustOpened = false;
	LostArk::Shared::S2C_PARTY_INVITE_RECEIVED m_PendingInvite{};
	wstring m_strTransferFailureNotice;
	std::chrono::steady_clock::time_point m_TransferNoticeExpiresAt{};

public:
	/* iOwnerLevelIndex: the calling Level's own ETOUI(LEVEL::...) -- this view's context menu
	slots become real CUI_Sprite GameObjects on that Level's own "Layer_UI", so they get cleaned
	up the same way the rest of that Level's objects do on Change_Level. Bern and Valtan Arena
	each own their own CPartyInteractionView instance (see this class's own doc comment), so
	each passes its own real level index rather than this guessing from global state. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
	void Initialize(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iOwnerLevelIndex);
};

NS_END
