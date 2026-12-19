#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CUILayoutRuntime;

// 베른의 레이드 입장·콜로세움 대기와 마하라카의 귀환 투표가 사용하는 제품 sprite 화면이다.
// 소유 Level이 Update 결과를 command sink로 제출하고 최종 UI pass가 글자를 그린다.
class CRaidEntryPreviewView
{
public:
	CRaidEntryPreviewView(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iOwnerLevelIndex);
	~CRaidEntryPreviewView();

public:
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Advance_ValtanEntryWalk
	void Open();
	// 대표 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::Update
	// m_eScreen 값이 SCREEN::CLOSED와 다른지 확인한다.
	bool_t Is_Open() const
	{
		return m_eScreen != SCREEN::CLOSED;
	}

	/* "나의 아이템 레벨 N". There is no item-level system yet -- equipment upgrade is meant to
	   feed this -- so the value lives here as one number the owner sets rather than baked into
	   the drawn string, which is what made it a fixed 1556. */
	void Set_MyItemLevel(int32_t iItemLevel);
	// 이 객체에 저장된 m_iMyItemLevel 값을 반환한다.
	int32_t Get_MyItemLevel() const
	{
		return m_iMyItemLevel;
	}

	// 포인터가 이번 프레임에 결정한 명령이다. 서버 승인과 레벨 전환은 호출자가 처리한다.
	// RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::Update_ConfirmStep에서 bAccepted·eKind 필드에 값을 기록한다.
	struct RAID_ENTRY_INTENT
	{
		enum KIND
		{
			NONE,
			PROPOSE,
			RESPOND,
			COLOSSEUM_JOIN,
			COLOSSEUM_LEAVE
		} eKind = NONE;
		LostArk::Shared::RAID_ENTRY_TARGET eTarget = LostArk::Shared::RAID_ENTRY_TARGET::VALTAN;
		uint32_t iProposalId = 0u;
		bool_t bAccepted = false;
	};
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ValtanEntryModal (반환값을 intent에 저장)
	RAID_ENTRY_INTENT Update(f32_t fTimeDelta);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Render_ValtanEntryModalText
	void RenderText();

	/* 서버 프롬프트 수신 시 수락/거절 창만 연다 -- 파티원은 입장 UI를 안 열었을 수 있으므로
	   메인 화면 없이 confirm step만 표시한다. iProposalId는 응답에 그대로 되돌린다. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Poll_RaidEntryVote (target에 prompt.eTarget 전달)
	void Open_VoteConfirm(uint32_t iProposalId, LostArk::Shared::RAID_ENTRY_TARGET target);
	/* 투표가 거절/타임아웃/취소로 종료되면 수락/거절 창을 닫고 Bern에 남는다. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Poll_RaidEntryVote (proposalId에 vote.iProposalId 전달)
	void Close_VoteConfirm(uint32_t proposalId);
	/* Colosseum match queue dialogs (the retail generic timer dialog, Data/UI/Colosseum/
	QueueDialog_Layout.json). Open_ColosseumOffer shows the accept / decline offer with a bar that
	shrinks over 15 seconds; declining or letting it run out closes it and sends nothing. Accepting
	reports COLOSSEUM_JOIN and turns the window into the wait window (a turning ring) that stays
	until the transfer happens; Esc there reports COLOSSEUM_LEAVE and closes it. Close_ColosseumWait
	is the Server's answer that the join was refused or the player left the queue. */
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Advance_ValtanEntryWalk
	void Open_ColosseumOffer();
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ValtanEntryModal
	void Close_ColosseumWait();
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Poll_ColosseumQueueState
	void Set_ColosseumQueueState(const LostArk::Shared::S2C_COLOSSEUM_QUEUE_STATE& state);

private:
	enum class SCREEN
	{
		CLOSED,
		RAID_LIST,
		VOTE_CONFIRM,
		QUEUE_OFFER,
		QUEUE_WAIT
	};
	// 대표 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::Open (next에 SCREEN::RAID_LIST 전달)
	void Set_Screen(SCREEN next);
	// 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::Update
	RAID_ENTRY_INTENT Update_RaidList(f32_t delta, bool_t acceptClick);
	// 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::Update
	RAID_ENTRY_INTENT Update_ConfirmStep(bool_t acceptClick);
	// 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::Update
	RAID_ENTRY_INTENT Update_ColosseumQueue(f32_t delta, bool_t acceptClick, bool_t escapePressed);
	// 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::RenderText
	void RenderText_ColosseumQueue();
	// 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::RenderText
	void RenderText_ConfirmStep();
	/* Applies the selected raid to every slot that differs per raid (boss art, left panel,
	   esther portraits, reward icons and their grade colours) and drives the tab strip's own
	   selected look. Called on open and whenever the selection changes, not per frame. */
	// 대표 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::Open
	void Apply_RaidSelection();
	/* Tab strip hit-test plus the selected tab's grow/lit pass. Separate from Apply because the
	   grow is eased over a few frames while the raid swap is a one-shot. */
	// 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::Update_RaidList
	void Update_TabStrip(f32_t fTimeDelta, bool_t acceptClick);

private:
	unique_ptr<CUILayoutRuntime> m_pView;
	SCREEN m_eScreen = SCREEN::CLOSED;
	bool_t m_hasJustOpened = false;
	/* Index into RAID_DEFS, not a tab slot number -- only the raids with real content are
	   selectable, and the tab a raid sits on is the raid's own property. */
	int32_t m_iSelectedRaid = 0;
	/* 0..1 ease driving the selected tab's grow. Reset on selection change so the new tab
	   grows in rather than snapping. */
	f32_t m_fTabGrow = 1.f;
	/* Free-running clock for the selected tab's gold pulse -- independent of the grow, which
	   settles, so the lit look keeps breathing after the tab has finished rising. */
	f32_t m_fGlowPhase = 0.f;
	int32_t m_iMyItemLevel = 1556;
	/* Authored tab rects, captured once: the grow rewrites them through Set_SlotRect, so the
	   document's own values have to survive somewhere to grow from. */
	bool_t m_hasTabBaseRects = false;
	f32_t m_TabBaseRect[8][4] = {};
	/* ImGui's own modal consumed Escape; with no popup left, this reproduces that close
	   gesture (the screen itself is labelled "닫기 (Esc)") with its own down-edge state. */
	bool_t m_wasEscapeDown = false;

	unique_ptr<CUILayoutRuntime> m_pConfirmView;
	/* 열린 투표의 proposalId(프롬프트가 준 값). 수락/거절 응답에 되돌린다. */
	uint32_t m_iVoteProposalId = 0u;
	LostArk::Shared::RAID_ENTRY_TARGET m_eVoteTarget = LostArk::Shared::RAID_ENTRY_TARGET::END;

	/* Colosseum queue dialogs: OFFER is the 15 second accept / decline, WAIT the ring until the
	transfer. The layout has its own document; the text anchors are hidden marker slots in it. */
	unique_ptr<CUILayoutRuntime> m_pQueueView;
	f32_t m_fColosseumOfferRemaining = 0.f;
	f32_t m_fColosseumRingSeconds = 0.f;
	LostArk::Shared::S2C_COLOSSEUM_QUEUE_STATE m_ColosseumQueueState{};
	uint64_t m_iColosseumQueueReceivedMs = 0u;

};

NS_END
