#pragma once

#include "Client_StdDefines.h"
#include "DeveloperToolCommands.h"

NS_BEGIN(Client)

class CActionWorkbenchSessions;
class CKoukuRaidPlaybackSession;
class CClientPresentationResources;
struct KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW;

// 저작 UI는 관문·패턴 선택 및 표시 상태를 보관한다. 실제 ACK·자원 준비·레이드 상태는 기존 재생 세션이 처리한다.
class CKoukuCompletePlayPanel final
{
public:
	CKoukuCompletePlayPanel(
		CActionWorkbenchSessions& workbenches,
		CKoukuRaidPlaybackSession& playback,
		CClientPresentationResources& resources);

public:
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render(const function<void(string&)>& openBingoParent);
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	void Configure_BossPlayback();
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Try_StartGate(string_view gateId, string& status);
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	void Cancel(const string& reason);
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_RaidPreparation
	void Update_Preparation();
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_KoukuGatePlayback
	void Update_Gate();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_PublishJobs
	void Update_Publish(ISequencerAuthoringCommands& commands);
	// 소유 객체의 m_strKoukuCompletePlayStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Update_SequencerPreviewRoute(SequencerPreviewRequests.cpp)
	const string& Get_Status() const
	{
		return m_strKoukuCompletePlayStatus;
	}
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render
	// 현재 m_bKoukuBingoHammerColliders 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Should_DrawBingoHammerColliders() const
	{
		return m_bKoukuBingoHammerColliders;
	}

private:
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Try_StartPatternFlow (gateId에 flow.strGateId 전달)
	bool Prepare_Gate(string_view gateId, string& status, bool flowPreview = false);
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Configure_BossPlayback 내부 람다
	bool Try_StartPatternFlow(
		const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, uint32_t publishedRevision, string& status);
	CActionWorkbenchSessions& m_ActionWorkbenches;
	CKoukuRaidPlaybackSession& m_RaidPlayback;
	CClientPresentationResources& m_Resources;
	bool m_bWasInKoukuArena = false;
	bool m_bKoukuCompletePlayLoadAttempted = false;
	bool m_bKoukuBingoHammerColliders = false;
	int32_t m_iKoukuCompletePlayGate = 0;
	int32_t m_iKoukuCompletePlayCategory = 0;
	int32_t m_iKoukuCompletePlaySelection = 0;
	string m_strKoukuCompletePlayPatternId;
	string m_strKoukuCompletePlayStatus =
		"Load the KoukuSaydon inventory, pick a gate and a saved pattern, then Complete Play.";

};
NS_END
