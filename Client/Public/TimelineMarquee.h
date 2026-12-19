#pragma once

#include "imgui.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)
// 한 편집 패널의 사각 선택 gesture. 원점을 뺀 시작점을 보관하므로 창이 이동하거나
// 스크롤되어도 선택 시작점은 같은 타임라인 위치를 가리킨다. 선택될 행은 각 보스가 판정한다.
class CTimelineMarquee final
{
public:
	// 호출 위치 · CompositionSequencer.cpp의 CCompositionSequencer::Render
	// true 값을 m_Active에 기록한다.
	void Begin(const ImVec2& pointer, const ImVec2& canvasOrigin)
	{
		m_Anchor = {pointer.x - canvasOrigin.x, pointer.y - canvasOrigin.y};
		m_Active = true;
	}

	// 호출 위치 · CompositionSequencer.cpp의 CCompositionSequencer::Render
	// 선택 사각형을 시작한 캔버스 내부 좌표에 현재 캔버스 원점을 더해 화면상의 시작점을 반환한다.
	ImVec2 ScreenAnchor(const ImVec2& canvasOrigin) const
	{
		return {canvasOrigin.x + m_Anchor.x, canvasOrigin.y + m_Anchor.y};
	}

	// 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Process_TimelineClipboardShortcuts
	// 현재 m_Active 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool IsActive() const
	{
		return m_Active;
	}
	// 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Clear_TimelineSelection
	// false 값을 m_Active에 기록한다.
	void End()
	{
		m_Active = false;
	}

private:
	ImVec2 m_Anchor{};
	bool m_Active = false;
};
NS_END
