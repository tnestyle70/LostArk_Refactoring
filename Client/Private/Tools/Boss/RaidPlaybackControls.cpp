#include "DevTool_Manager.h"
#include "ActionWorkbenchSessions.h"
#include "KoukuSaydonActionWorkbench.h"
#include "SequencerTool.h"
#include "ValtanBossTool.h"

using namespace Client;

// m_ValtanCompletePlay.Select_Pattern에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CDevTool_Manager::Debug_SelectCompletePlayPattern(const string& strPatternId)
{
	return m_ValtanCompletePlay.Select_Pattern(strPatternId);
}

// m_ValtanCompletePlay의 Get_SelectedPatternId에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
// 가상 호출 경로 · IWorkbenchPlaybackCommands::Debug_GetSelectedCompletePlayPatternId(DeveloperToolCommands.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
const string& CDevTool_Manager::Debug_GetSelectedCompletePlayPatternId() const
{
	return m_ValtanCompletePlay.Get_SelectedPatternId();
}

// m_ValtanCompletePlay.Try_PlaySelected에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CDevTool_Manager::Debug_CompletePlaySelected(string& strOutStatus)
{
	return m_ValtanCompletePlay.Try_PlaySelected(strOutStatus);
}

bool_t CDevTool_Manager::Debug_OpenValtanPatternFlow(string& strOutStatus)
{
	// 판단 1. Open_PatternFlow 호출은 Open_DebugTool 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (FAILED(Open_DebugTool(DEBUG_TOOL::VALTAN_BOSS)) || nullptr == m_ActionWorkbenches.ValtanBoss())
	{
		strOutStatus = "Pattern Flow owner could not be opened.";
		return false;
	}

	m_ActionWorkbenches.ValtanBoss()->Open_PatternFlow();
	strOutStatus = "Opened the canonical Boss Pattern Flow owner. Save/Apply and playback remain in that typed owner.";

	return true;
}
// Open_DebugTool에 DEBUG_TOOL::SEQUENCER를 인자로 전달한다.
void CDevTool_Manager::Open_KoukuBingoParent(string& status)
{
	if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::SEQUENCER)) && m_ActionWorkbenches.Sequencer() &&
		m_ActionWorkbenches.KoukuPattern())
	{
		Set_DebugToolVisible(DEBUG_TOOL::SEQUENCER, true);
		m_ActionWorkbenches.Sequencer()->Open(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_ENCORE);

		if (m_ActionWorkbenches.KoukuPattern()->Has_Composition() || m_ActionWorkbenches.KoukuPattern()->Reload(status))
		{
			(void)m_ActionWorkbenches.KoukuPattern()->Select_BingoParent(status);
		}
	}
}
