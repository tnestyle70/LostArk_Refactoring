#pragma once

#include "Client_StdDefines.h"
#include "ClientReplication.h"

NS_BEGIN(Client)

class CUILayoutRuntime;

/* Renders whichever replicated player currently has a live chat bubble
(CClientReplication::Try_Get_ActiveChatBubble) as the retail HeadStatus_Balloon: the
headstatus.gfx normalBG art (72x50, tail bottom-left) stretched as a 9-slice through nine
CUI_Sprite slots per bubble (Data/UI/HeadStatus/ChatBubble_Layout.json, level-owned like the
nameplate gauges) with the text in $YG760 12 px #EEEEEE, wrapped at the retail 200 px, sitting
right above the name plate the way BaseHeadStatus::alignHeadStatus stacks it. Up to five bubbles
a frame; the projection is CWorldPlayerNameplateView::Try_ProjectWorldPosition. */
class CWorldPlayerChatBubbleView final
{
public:
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Render
	void Render(const CClientReplication& Replication, const vector<REPLICATED_PLAYER_VIEW>& Players);

private:
	/* Greedy wrap in screen px: breaks at the last space when there is one, otherwise per
	character (Korean has no word gaps to lean on). */
	// 호출 위치 · WorldPlayerChatBubbleView.cpp의 CWorldPlayerChatBubbleView::Render
	// 출력 outLines의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	void Wrap_Text(
		const wstring_t& strFont,
		f32_t fFontScale,
		const wstring& strText,
		f32_t fMaxWidth,
		vector<wstring>& outLines) const;
	// 대표 호출 위치 · WorldPlayerChatBubbleView.cpp의 CWorldPlayerChatBubbleView::Render
	void Hide_Bubble(size_t iBubble);

private:
	/* One text line already placed in screen px. The nine art slices are CUI_Sprite objects the
	level's UI render group draws, and that group runs before this view is reached, so a rect set
	here only reaches the screen on the next frame. Drawing the text immediately therefore let it
	slide ahead of its own bubble while the speaker moved. The line is kept here and drawn on the
	next call instead, so art and text always show the same frame's anchor. */
	// WorldPlayerChatBubbleView.cpp의 CWorldPlayerChatBubbleView::Render에서 참조하는 자료형이다.
	struct PLACED_LINE
	{
		wstring strText;
		float2_t vPosition{};
	};

private:
	unique_ptr<CUILayoutRuntime> m_pView;
	vector<wstring> m_Lines;
	vector<PLACED_LINE> m_PlacedLines;
	wstring_t m_strPlacedFont;
	f32_t m_fPlacedFontScale = 1.f;

public:
	/* Creates the bubble piece sprites on the owning level's Layer_UI. Without it nothing draws. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
	void Initialize(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iOwnerLevelIndex);
};

NS_END
