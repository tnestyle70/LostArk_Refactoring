#include "SequenceViewerPanel.h"
#include "Shared_Macros.h"
#include "ActionWorkbenchSessions.h"
#include "SequencePlaybackSession.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "imgui.h"
#include "MapEditorWorkspaceService.h"
#include "MapTool.h"
#include "WorldGameplayDocument.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "PlayerCommandSink.h"
#include "KoukuSaydonBossTool.h"
#include "PlayerController.h"
#include "ValtanBossTool.h"

using namespace Client;

NS_BEGIN(SequenceViewerPanelPrivate)
constexpr const char* KINDS[] = {"트리거", "맵 시퀀스", "보스 패턴"};
using PlaybackOp = LostArk::Shared::DEBUG_WORLD_PLAYBACK_OPERATION;

// 같은 종류와 ID를 함께 비교해야 다른 카탈로그의 같은 ID를 잘못 선택하지 않는다.
static string Get_SelectionKey(const SEQUENCE_VIEWER_ROW& row)
{
	return std::to_string(row.kind) + ":" + row.id;
}

NS_END

using namespace SequenceViewerPanelPrivate;

NS_BEGIN(Client)

// 생성 인자 commands로 m_Commands를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
// 생성 위치 · CDevTool_Manager::CDevTool_Manager(DevTool_Manager.cpp)에서 이 형식의 소유 객체를 생성한다.
CSequenceViewerPanel::CSequenceViewerPanel(
	ISequenceViewerCommands& commands, CSequencePlaybackSession& playback, CActionWorkbenchSessions& workbenches)
	: m_Commands(commands), m_SequencePlayback(playback), m_ActionWorkbenches(workbenches)
{
}

// Developer Tools가 목록·필터·stable 선택·실행 버튼을 그린다.
// 목록 조회 자체는 게임 상태를 바꾸지 않으며 명시 버튼만 Execute이나 입장 요청으로 전달한다.
void CSequenceViewerPanel::Render_Tools()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.SequenceViewer.Build");
	if (!ImGui::CollapsingHeader("Sequence Viewer / 시퀀스 뷰어"))
	{
		return;
	}

	if (!m_bSequenceViewerLoaded)
	{
		Refresh();
	}

	ImGui::TextWrapped("현재 맵과 관계없이 목록을 볼 수 있습니다. Test = 내 화면 미리보기 / Arena = 서버 공동 실행");

	// 판단 1. ‘Refresh / 목록 새로고침’에 선택 입력이 들어온 프레임에만 Refresh을 호출한다.
	if (ImGui::Button("Refresh / 목록 새로고침"))
	{
		Refresh();
	}

	ImGui::SameLine();
	ImGui::SetNextItemWidth(300.f);
	ImGui::InputTextWithHint(
		"##SequenceSearch",
		"한글 이름 / 구역 / 트리거·시퀀스 ID 검색",
		m_SequenceViewerSearch.data(),
		m_SequenceViewerSearch.size());
	ImGui::SameLine();
	ImGui::SetNextItemWidth(155.f);
	ImGui::Combo("##SequenceKind", &m_iSequenceViewerKind, "전체\0트리거\0맵 시퀀스\0보스 패턴\0");

	if (ImGui::BeginTabBar("SequenceViewerAreas"))
	{
		for (int area = 0; area < 2; ++area)
		{
			if (!ImGui::BeginTabItem(area == 0 ? "KoukuSaydon / 쿠크세이튼" : "Valtan / 발탄"))
			{
				continue;
			}

			if (m_iSequenceViewerArea != area)
			{
				m_iSequenceViewerArea = area;
				m_SequenceViewerSelection.clear();
				m_iSequenceViewerPendingEditorAction = -1;
			}

			ImGui::TextDisabled(
				"Area: %s | %zu items",
				CSequenceViewerCatalog::AREAS[area],
				m_Catalog.Rows(area).size());

			if (!m_Catalog.Status(area).empty())
			{
				ImGui::TextWrapped("%s", m_Catalog.Status(area).c_str());
			}

			const auto query = CSequenceViewerCatalog::SearchText(m_SequenceViewerSearch.data());

			// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
			if (ImGui::BeginTable(
					"SequenceRows",
					4,
					ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
						ImGuiTableFlags_ScrollY,
					ImVec2(0.f, 270.f)))
			{
				ImGui::TableSetupColumn("구분", ImGuiTableColumnFlags_WidthFixed, 90.f);
				ImGui::TableSetupColumn("이름 / 원본 ID", ImGuiTableColumnFlags_WidthStretch, 3.f);
				ImGui::TableSetupColumn("위치 / 구역", ImGuiTableColumnFlags_WidthStretch, 1.f);
				ImGui::TableSetupColumn("동작 / 상태", ImGuiTableColumnFlags_WidthStretch, 2.f);
				ImGui::TableSetupScrollFreeze(0, 1);
				ImGui::TableHeadersRow();

				for (const auto& row : m_Catalog.Rows(area))
				{
					// 판단 2-1. row.kind와 m_iSequenceViewerKind가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
					if (m_iSequenceViewerKind && row.kind != m_iSequenceViewerKind - 1)
					{
						continue;
					}

					if (!query.empty() &&
						CSequenceViewerCatalog::SearchText(row.name + row.id + row.location + row.action + row.related)
								.find(query) == string::npos)
					{
						continue;
					}

					const auto key = std::to_string(row.kind) + ":" + row.id;
					ImGui::PushID(key.c_str());
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(KINDS[row.kind]);
					ImGui::TableNextColumn();

					if (ImGui::Selectable(
							(row.name + "##select").c_str(),
							m_SequenceViewerSelection == key,
							ImGuiSelectableFlags_SpanAllColumns))
					{
						m_SequenceViewerSelection = key;
						m_iSequenceViewerPendingEditorAction = -1;
					}

					ImGui::TextDisabled("%s", row.id.c_str());
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(row.location.c_str());
					ImGui::TableNextColumn();
					ImGui::TextWrapped("%s", (row.enabled ? row.action : "비활성: " + row.error).c_str());
					ImGui::PopID();
				}

				ImGui::EndTable();
			}

			const auto& rows = m_Catalog.Rows(area);
			const auto row = std::ranges::find(rows, m_SequenceViewerSelection, Get_SelectionKey);

			// 판단 3. row가 rows의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (row != rows.end())
			{
				ImGui::TextWrapped(
					"선택: %s\nID: %s\n연결: %s",
					row->name.c_str(),
					row->id.c_str(),
					row->related.c_str());

				if (row->hasPosition)
				{
					ImGui::Text("위치 (m): %.2f, %.2f, %.2f", row->position.x, row->position.y, row->position.z);
				}

				ImGui::BeginDisabled(
					!row->enabled || m_iSequenceViewerPendingEditorAction >= 0 ||
					m_SequencePlayback.Is_WaitingForViewerReply());

				// 판단 3-1. ‘Play / 재생’에 선택 입력이 들어온 프레임에만 Execute을 호출한다.
				if (ImGui::Button("Play / 재생"))
				{
					Execute(0);
				}

				ImGui::SameLine();

				if (ImGui::Button("Replay / 다시 재생"))
				{
					Execute(1);
				}

				ImGui::BeginDisabled(row->sequenceId.empty());
				ImGui::SameLine();

				if (ImGui::Button("Stop / 연출 정지"))
				{
					Execute(2);
				}

				ImGui::EndDisabled();
				ImGui::EndDisabled();
				ImGui::SameLine();

				if (ImGui::Button("Open Editor / 세부 조정"))
				{
					Execute(3);
				}

				ImGui::BeginDisabled(!row->hasPosition);
				ImGui::SameLine();

				if (ImGui::Button("Go To / 트리거 위치"))
				{
					Execute(4);
				}

				ImGui::EndDisabled();
			}

			if (ImGui::Button("Enter Arena / 해당 아레나 입장"))
			{
				m_Commands.Request_LevelNavigation(area == 0 ? LEVEL::KOUKUSAYDON_ARENA : LEVEL::VALTAN_ARENA);
			}

			ImGui::TextWrapped(
				"이동·소환·보스 패턴은 서버 아레나에서 실행합니다. Go To는 내 캐릭터만 이동하며 트리거가 발동할 수 있습니다. Stop은 연출만 정지하며 전투·소환·피해를 되돌리지 않습니다.");
			ImGui::EndTabItem();
		}

		ImGui::EndTabBar();
	}

	if (!m_SequenceViewerStatus.empty())
	{
		ImGui::TextWrapped("%s", m_SequenceViewerStatus.c_str());
	}
}

// Debug 갱신이 두 아레나의 playback 응답과 편집기 준비 대기를 처리한다.
void CSequenceViewerPanel::Update()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.SequenceViewer.Update");
	// 판단 1. Server 응답은 5초, 편집기 준비는 60초 제한이며 timeout 뒤 자동 Server 재전송은 하지 않는다.
	m_SequencePlayback.Poll_Results(m_SequenceViewerStatus);

	if (m_iSequenceViewerPendingEditorAction >= 0)
	{
		if (std::chrono::steady_clock::now() > m_SequenceViewerPendingDeadline)
		{
			m_iSequenceViewerPendingEditorAction = -1;
			m_SequenceViewerStatus = "Area 준비 시간이 초과됐습니다. Map Tool 상태를 확인해 주세요.";
		}
		else
		{
			Execute(m_iSequenceViewerPendingEditorAction);
		}
	}
}

// true 값을 m_bSequenceViewerLoaded에 기록한다. m_Catalog에 Reload를 전달한다. 이 단계에 사용하는 인자는 m_Commands, m_ActionWorkbenches이다.
void CSequenceViewerPanel::Refresh()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.SequenceViewer.Refresh");
	m_bSequenceViewerLoaded = true;
	m_iSequenceViewerPendingEditorAction = -1;
	m_Catalog.Reload(m_Commands, m_ActionWorkbenches);
}

// 선택한 stable 행에서 버튼 의미를 해석한다. Test 편집기는 MapTool 미리보기, 아레나는 기존 typed Server 명령을 사용한다.
// 전송 성공은 실제 실행 성공이 아니므로 sequence와 응답 제한 시간을 별도로 보관한다.
// 호출 위치 · CSequenceViewerPanel::Render_Tools
void CSequenceViewerPanel::Execute(const int action)
{
	const int area = m_iSequenceViewerArea;
	const auto& rows = m_Catalog.Rows(area);
	const auto found = std::ranges::find(rows, m_SequenceViewerSelection, Get_SelectionKey);

	if (found == rows.end())
	{
		return;
	}

	const auto& row = *found;
	auto* kouku = CLevel_KoukuSaydonArena::Get_Active();
	auto* valtan = CLevel_ValtanArena::Get_Active();
	const auto sink = area == 0 ? (kouku ? kouku->Get_PlayerCommandSink() : nullptr)
								: (valtan ? valtan->Get_PlayerCommandSink() : nullptr);
	const bool editor = CMapEditorWorkspaceService::Is_Active() &&
						CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::DEVELOPMENT);

	// 버튼 값은 0 재생, 1 재시작, 2 연출 정지, 3 편집기, 4 trigger 위치 이동이다.
	if (action == 3 && row.kind == 2)
	{
		const auto tool = area ? DEBUG_TOOL::VALTAN_BOSS : DEBUG_TOOL::KOUKU_SAYDON_BOSS;

		m_Commands.Open_SequenceViewerBoss(tool);
		return;
	}

	if (editor && row.kind != 2)
	{
		auto* const map = m_Commands.Open_SequenceViewerMap();

		// 판단 1. map의 멤버 Debug_SequenceViewer에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!map)
		{
			m_SequenceViewerStatus = "Map Tool을 준비하지 못했습니다.";
			return;
		}

		const auto result = map->Debug_SequenceViewer(
			CSequenceViewerCatalog::AREAS[area],
			row.sequenceId,
			row.kind == 0 ? row.id : "",
			action <= 1,
			action == 2,
			action == 4 && row.hasPosition ? &row.position : nullptr,
			m_SequenceViewerStatus);

		if (!result)
		{
			if (m_iSequenceViewerPendingEditorAction < 0)
			{
				m_SequenceViewerPendingDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
			}

			m_iSequenceViewerPendingEditorAction = action;
		}
		else
		{
			m_iSequenceViewerPendingEditorAction = -1;
		}

		return;
	}

	if (action == 3)
	{
		m_SequenceViewerStatus = "맵 세부 편집은 Lobby > Test에서 이 항목의 Open Editor를 눌러 주세요.";
		return;
	}

	if (!sink)
	{
		m_SequenceViewerStatus = "해당 아레나 입장이 필요합니다. Enter Arena를 눌러 주세요.";
		return;
	}

	if (action == 4 && row.hasPosition)
	{
		const bool ok = area == 0 ? kouku->Get_DebugPlayerController().Request_DebugTeleportToPosition(
										LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA,
										row.position.x,
										row.position.y,
										row.position.z)
								  : valtan->Get_DebugPlayerController().Request_DebugTeleportToPosition(
										LostArk::Shared::WORLD_ID::VALTAN_ARENA,
										row.position.x,
										row.position.y,
										row.position.z);

		m_SequenceViewerStatus = ok ? "트리거 위치로 이동을 요청했습니다. 도착하면 트리거가 발동할 수 있습니다."
									: "서버 이동 요청을 보내지 못했습니다.";
		return;
	}

	if (row.kind == 2)
	{
		if (area == 0)
		{
			m_ActionWorkbenches.KoukuBoss()->Play_PatternById(
				row.id,
				m_ActionWorkbenches.KoukuBoss()->Get_SourceRevision(),
				m_SequenceViewerStatus);
		}
		else if (action == 1)
		{
			m_ActionWorkbenches.ValtanBoss()->Restart_ServerPattern(row.id, m_SequenceViewerStatus);
		}
		else
		{
			m_ActionWorkbenches.ValtanBoss()->Play_ServerPattern(row.id, m_SequenceViewerStatus);
		}

		return;
	}

	// Server가 재검증할 world·stable target·연산·요청 순번을 채운다. 로컬에서 trigger 동작을 흉내 내지 않는다.
	LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK request{};
	request.eWorldId =
		area == 0 ? LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA : LostArk::Shared::WORLD_ID::VALTAN_ARENA;
	request.strTargetId = action == 2 ? row.sequenceId : row.id;
	request.eOperation = action == 2     ? PlaybackOp::STOP_SEQUENCE
						 : row.kind == 0 ? (action == 1 ? PlaybackOp::REPLAY_TRIGGER : PlaybackOp::PLAY_TRIGGER)
										 : (action == 1 ? PlaybackOp::REPLAY_SEQUENCE : PlaybackOp::PLAY_SEQUENCE);
	m_SequencePlayback.Submit_ViewerRequest(*sink, request, row.id, m_SequenceViewerStatus);
}

NS_END
