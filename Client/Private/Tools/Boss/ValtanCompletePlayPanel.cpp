#include "ValtanCompletePlayPanel.h"
#include "Client_StdDefines.h"
#include "ToolWorkspace.h"
#include "AuthoringPreviewSession.h"
#include "ActionWorkbenchSessions.h"
#include "Animation_Tool.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "ValtanBossTool.h"
#include "imgui.h"

NS_BEGIN(Client)
// 대표 호출 위치 · CValtanCompletePlayPanel::Render
bool_t CValtanCompletePlayPanel::Select_Pattern(const string& strPatternId)
{
	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strPatternId.empty())
	{
		m_strCompletePlayStatus = "Complete Play selection requires a stable pattern ID.";
		return false;
	}

	if (!m_bCompletePlayPatternLoadAttempted)
	{
		Refresh_Options();
	}

	auto found = std::find(m_CompletePlayPatternIds.begin(), m_CompletePlayPatternIds.end(), strPatternId);

	if (m_CompletePlayPatternIds.end() == found)
	{
		/* 도메인 소유자가 workspace 목록보다 먼저 결합된 그래프를 갱신할 수 있다.
		   선택 시점에 한 번만 Reload해 두 목록의 시점 차이를 해소한다. */
		Refresh_Options();
		found = std::find(m_CompletePlayPatternIds.begin(), m_CompletePlayPatternIds.end(), strPatternId);
	}

	// 판단 2. m_CompletePlayPatternIds의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (m_CompletePlayPatternIds.end() == found)
	{
		m_strCompletePlayStatus =
			"Pattern is not in the current Server-admitted Complete Play inventory: " + strPatternId + ".";
		return false;
	}

	if (m_strCompletePlayPatternId != *found && m_ActionWorkbenches.ValtanBoss())
	{
		m_ActionWorkbenches.ValtanBoss()->Cancel_PlayPreparation("The Complete Play selection changed.");
	}

	m_strCompletePlayPatternId = *found;
	m_strCompletePlayStatus = "Complete Play selection: " + m_strCompletePlayPatternId + ".";

	return true;
}

// 호출 위치 · SequenceViewerCommands.cpp의 CDevTool_Manager::Read_SequenceViewerValtanOptions
// 발탄 Complete Play의 선택 목록을 갱신하고 ID와 화면 표시 이름을 함께 반환한다.
SEQUENCE_VIEWER_VALTAN_OPTIONS CValtanCompletePlayPanel::Read_Options()
{
	Refresh_Options();
	return {m_CompletePlayPatternIds, m_CompletePlayPatternLabels};
}

NS_END

// 소유 객체의 m_strCompletePlayPatternId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
// 직접 호출 · CDevTool_Manager::Debug_GetSelectedCompletePlayPatternId(RaidPlaybackControls.cpp)
const string& CValtanCompletePlayPanel::Get_SelectedPatternId() const
{
	return m_strCompletePlayPatternId;
}

NS_BEGIN(Client)
// 대표 호출 위치 · CValtanCompletePlayPanel::Render
// 선택한 발탄 패턴을 실제 재생 요청으로 보내기 전에 현재 선택을 확인한다.
bool_t CValtanCompletePlayPanel::Try_PlaySelected(string& strOutStatus)
{
	if (!m_bCompletePlayPatternLoadAttempted)
	{
		Refresh_Options();
	}

	// 판단 1. 워크벤치와 선택 패턴이 준비되어야 완주 요청을 낼 수 있다. 제출 성공 후에만 로컬 애니메이션 미리보기를
	// 내려놓아 서버 재생과 겹치지 않게 한다.
	if (nullptr == m_ActionWorkbenches.ValtanBoss() || m_strCompletePlayPatternId.empty() ||
		m_CompletePlayPatternIds.end() ==
			std::find(m_CompletePlayPatternIds.begin(), m_CompletePlayPatternIds.end(), m_strCompletePlayPatternId))
	{
		strOutStatus = "Complete Play requires one Server-admitted saved pattern selection.";
		m_strCompletePlayStatus = strOutStatus;
		return false;
	}

	const bool_t submitted =
		m_ActionWorkbenches.ValtanBoss()->Play_ServerPattern(m_strCompletePlayPatternId, strOutStatus);

	m_strCompletePlayStatus = strOutStatus;

	if (submitted)
	{
		if (nullptr != m_ToolWorkspace.Find_Animation())
		{
			m_ToolWorkspace.Find_Animation()->Release_ValtanCompositionPreviewForServerPlayback();
		}

		m_AuthoringPreview.Claim(DEBUG_TOOL::NONE, m_ActionWorkbenches);
		m_bCompletePlayStatusTracking = true;
		m_strCompletePlayTrackedPatternId = m_strCompletePlayPatternId;
	}

	return submitted;
}

// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
// 발탄 Complete Play의 선택·재생 조작과 현재 상태를 패널에 표시한다.
void CValtanCompletePlayPanel::Render()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.ValtanCompletePlay");
	if (!ImGui::CollapsingHeader("Valtan Complete Play (Server Boss Replay)"))
	{
		return;
	}

	ImGui::TextDisabled(
		"Shared by every open tool: semantic pattern ID -> Server stages/hits -> replicated animation, Effect, Sound, camera and world events.");
	ImGui::TextDisabled(
		"A raw clip or unsaved/unbound asset remains Local Asset Preview and cannot become Complete Play.");
	ImGui::TextDisabled(
		"Complete Play resets boss-owned replay state only; the current replicated arena walls, floors, debris, collision, and Nav state are preserved.");

	if (m_bCompletePlayStatusTracking && nullptr != m_ActionWorkbenches.ValtanBoss())
	{
		string serverStatus;
		bool_t inFlight = false;

		if (m_ActionWorkbenches.ValtanBoss()
				->Get_ServerPatternStatus(m_strCompletePlayTrackedPatternId, serverStatus, inFlight))
		{
			m_strCompletePlayStatus = std::move(serverStatus);
			m_bCompletePlayStatusTracking = inFlight;
		}
	}

	if (ImGui::SmallButton(
			m_bCompletePlayPatternLoadAttempted ? "Reload Complete Play Inventory" : "Load Complete Play Inventory"))
	{
		Refresh_Options();
	}

	if (!m_bCompletePlayPatternLoadAttempted)
	{
		ImGui::TextDisabled(
			"Inventory is loaded only on request so opening F1 never parses the canonical Pattern graph.");
		return;
	}

	if (!m_CompletePlayPatternIds.empty())
	{
		ImGui::Text("Saved Patterns (%zu)", m_CompletePlayPatternIds.size());

		if (ImGui::BeginChild("CompletePlayPatternInventory", ImVec2(0.f, 220.f), true))
		{
			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int32_t>(m_CompletePlayPatternIds.size()));

			while (clipper.Step())
			{
				for (int32_t iPattern = clipper.DisplayStart; iPattern < clipper.DisplayEnd; ++iPattern)
				{
					if (ImGui::Selectable(
							m_CompletePlayPatternLabels[static_cast<size_t>(iPattern)].c_str(),
							m_CompletePlayPatternIds[static_cast<size_t>(iPattern)] == m_strCompletePlayPatternId))
					{
						(void)Select_Pattern(m_CompletePlayPatternIds[static_cast<size_t>(iPattern)]);
					}
				}
			}
		}

		ImGui::EndChild();
	}

	const bool_t isValtanArena = ETOUI(LEVEL::VALTAN_ARENA) == CGameInstance::Get().Get_CurrentLevelID();

	const bool_t canCompletePlay =
		nullptr != m_ActionWorkbenches.ValtanBoss() && !m_strCompletePlayPatternId.empty() && isValtanArena;
	const bool_t preparing =
		m_ActionWorkbenches.ValtanBoss() && m_ActionWorkbenches.ValtanBoss()->Is_PlayPreparationPending();

	ImGui::BeginDisabled(!canCompletePlay || preparing);

	// 판단 1. ‘Complete Play’에 선택 입력이 들어온 프레임에만 Try_PlaySelected을 호출한다.
	if (ImGui::Button("Complete Play##GlobalServerPattern"))
	{
		(void)Try_PlaySelected(m_strCompletePlayStatus);
	}

	ImGui::EndDisabled();

	if (preparing && ImGui::Button("Cancel Complete Play Preparation##GlobalServerPattern"))
	{
		m_ActionWorkbenches.ValtanBoss()->Cancel_PlayPreparation("Cancelled by user.");
	}

	if (!canCompletePlay)
	{
		ImGui::TextDisabled("Complete Play requires a loaded Pattern selection and Lobby -> Valtan Server admission.");
	}
	else
	{
		ImGui::TextDisabled(
			"Complete Play prepares every selected dependency before automatically submitting. Product and Sound are checked at request time and once more before Server submission.");
	}

	ImGui::TextWrapped("%s", m_strCompletePlayStatus.c_str());
}

// 대표 호출 위치 · CValtanCompletePlayPanel::Render
// 현재 보스 도구의 인벤토리를 기준으로 Complete Play에서 선택 가능한 목록을 다시 만든다.
void CValtanCompletePlayPanel::Refresh_Options()
{
	m_ActionWorkbenches.Ensure_Balance();
	m_ActionWorkbenches.Ensure_ValtanBoss();
	m_bCompletePlayPatternLoadAttempted = true;
	vector<CValtanBossTool::SERVER_PATTERN_OPTION> options;

	if (!m_ActionWorkbenches.ValtanBoss()->Get_ServerPatternOptions(options, m_strCompletePlayStatus))
	{
		return;
	}

	const string previous = m_strCompletePlayPatternId;

	m_CompletePlayPatternIds.clear();
	m_CompletePlayPatternLabels.clear();
	m_CompletePlayPatternIds.reserve(options.size());
	m_CompletePlayPatternLabels.reserve(options.size());

	// 판단 1. m_CompletePlayPatternIds에 넣을 값은 options의 각 항목에서 가져온다.
	for (const CValtanBossTool::SERVER_PATTERN_OPTION& option : options)
	{
		m_CompletePlayPatternIds.push_back(option.strPatternId);
		m_CompletePlayPatternLabels.push_back(option.strPatternId + " | " + option.strDisplayName);
	}

	m_strCompletePlayPatternId.clear();

	// 판단 2. m_CompletePlayPatternIds에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!m_CompletePlayPatternIds.empty())
	{
		const auto found = std::find(m_CompletePlayPatternIds.begin(), m_CompletePlayPatternIds.end(), previous);

		if (m_CompletePlayPatternIds.end() != found)
		{
			m_strCompletePlayPatternId = *found;
		}
		else
		{
			m_strCompletePlayPatternId = m_CompletePlayPatternIds.front();
		}
	}
}
// 생성 인자 workbenches로 m_ActionWorkbenches를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
CValtanCompletePlayPanel::CValtanCompletePlayPanel(
	CActionWorkbenchSessions& workbenches, CToolWorkspace& workspace, CAuthoringPreviewSession& preview)
	: m_ActionWorkbenches(workbenches), m_ToolWorkspace(workspace), m_AuthoringPreview(preview)
{
}
NS_END
