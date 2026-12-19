// 메인 창과 ImGui 보조 창에서 같은 F7 입력 정책을 사용한다.
#include <WinSock2.h>
#include "Client_StdDefines.h"
#include <Windows.h>

// F7의 ImGui 텍스트 입력 상태와 보조 overlay/settings widget을 읽고 그린다.
#include "imgui.h"
#include "DevTool_Manager.h"
#include "DeveloperToolRegistry.h"
#include "SequencerTool.h"
// Engine 측정기와 live 통계는 각 프레임 동안만 차용한다.
#include "GameInstance.h"
#include "Profiler.h"
// F1과 F7이 여는 창 객체와 비동기 저장 exporter는 한 번만 만든다.
#include "ProfilerTool.h"
// 제품 UI의 텍스트 입력도 F7보다 먼저 보호한다.
#include "UIInputRouter.h"
#include "VehicleDebugPanel.h"

// 액션 워크벤치와 이전 Effect 명령은 등록된 창 슬롯을 공유한다.
DEBUG_TOOL CDevTool_Manager::Get_WindowSlot(DEBUG_TOOL tool)
{
	const auto* entry = Find_DeveloperTool(tool);

	return entry && entry->windowAlias != DEBUG_TOOL::NONE ? entry->windowAlias : tool;
}

// 텍스트 입력에 쓰는 키를 보호하고, 막힌 프레임에도 F1 down 상태를 기억한다.
void CDevTool_Manager::Update_HubShortcut(bool focused)
{
	const bool down = focused && CUIInputRouter::Get().Is_ShortcutKeyDown(VK_F1);

	if (down && !m_F1Down && !ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive())
	{
		m_HubVisible = !m_HubVisible;
	}

	m_F1Down = down;
}

bool CDevTool_Manager::Begin_HubWindow()
{
	return ImGui::Begin("LostArk Developer Tools###LostArkDeveloperToolsResizableV1", &m_HubVisible);
}

// 입력 tool를 Get_WindowSlot에 전달한다.
bool CDevTool_Manager::IsWindowVisible(DEBUG_TOOL tool) const
{
	if (tool == DEBUG_TOOL::WORLD_OBJECT || tool == DEBUG_TOOL::SEQUENCER_BENCHMARK)
	{
		const auto* sequencer = m_ActionWorkbenches.Sequencer();

		return sequencer && m_Visible[static_cast<size_t>(DEBUG_TOOL::SEQUENCER)] &&
			   sequencer->Get_SelectedTarget() == (tool == DEBUG_TOOL::WORLD_OBJECT
													   ? COMPOSITION_WORKBENCH_TARGET::WORLD_OBJECT
													   : COMPOSITION_WORKBENCH_TARGET::SEQUENCE);
	}

	const auto window = Get_WindowSlot(tool);
	const auto index = static_cast<size_t>(window);

	return window != DEBUG_TOOL::NONE && index < m_Visible.size() && m_Visible[index];
}

bool CDevTool_Manager::Is_EffectSequencerVisible() const
{
	const auto* shell = m_ActionWorkbenches.Sequencer();

	return IsHubVisible() && IsWindowVisible(DEBUG_TOOL::SEQUENCER) && shell &&
		   shell->Get_SelectedTarget() == COMPOSITION_WORKBENCH_TARGET::EFFECT;
}

bool CDevTool_Manager::Has_EffectWorkspaceInput() const
{
	if (InputOwner() == DEBUG_TOOL::SEQUENCER)
	{
		return Is_EffectSequencerVisible();
	}

	return InputOwner() == DEBUG_TOOL::EFFECT && IsHubVisible() && IsWindowVisible(DEBUG_TOOL::EFFECT);
}

DEBUG_TOOL CDevTool_Manager::SetWindowVisibility(DEBUG_TOOL tool, bool visible)
{
	const auto window = Get_WindowSlot(tool);
	const auto index = static_cast<size_t>(window);

	// 판단 1. index를 m_Visible의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (window == DEBUG_TOOL::NONE || index >= m_Visible.size())
	{
		return DEBUG_TOOL::NONE;
	}

	m_Visible[index] = visible;

	return window;
}

// 프로파일러 도구가 처음 필요할 때 장치로 생성하고 창을 연다.
void CDevTool_Manager::Open_Profiler(ID3D11Device* device)
{
	if (!m_pProfilerTool)
	{
		m_pProfilerTool = std::make_unique<CProfilerTool>(device);
	}

	m_pProfilerTool->Open();
}

void CDevTool_Manager::Poll_ProfilerSave()
{
	if (m_pProfilerTool)
	{
		m_pProfilerTool->Update_SaveState();
	}
}

bool CDevTool_Manager::Update_ProfilerShortcut(ID3D11Device* device, bool focused, bool visibleInMenu)
{
	if (!CProfilerTool::Consume_ToggleShortcut(focused, m_bF7Down))
	{
		return false;
	}

	m_bRuntimeProfilerVisible = !Is_ProfilerWindowVisible(visibleInMenu);

	if (m_bRuntimeProfilerVisible)
	{
		Open_Profiler(device);
	}

	return !m_bRuntimeProfilerVisible;
}

// m_bRuntimeProfilerVisible, visibleInMenu가 참인 조건이 하나라도 맞으면 true다.
bool CDevTool_Manager::Is_ProfilerWindowVisible(bool visibleInMenu) const
{
	return m_bRuntimeProfilerVisible || visibleInMenu;
}

// 프로파일러 도구가 생성돼 열려 있고 현재 메뉴·창 표시 조건도 충족할 때만 측정 화면을 표시 대상으로 본다.
bool CDevTool_Manager::Is_ProfilerMeasurementVisible(bool visibleInMenu) const
{
	return m_pProfilerTool && m_pProfilerTool->Is_Open() && Is_ProfilerWindowVisible(visibleInMenu);
}

bool CDevTool_Manager::Render_ProfilerWindow(
	CRenderingProfileService& profiles, const function<CRenderingBenchmark&()>& acquireBenchmark)
{
	// 판단 1. m_pProfilerTool의 멤버 Render에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pProfilerTool)
	{
		return false;
	}

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.CompositionProfiler.Build");
	// 렌더링 창과 공유하는 측정기는 기존 소유자에게 빌린다. 창을 여는 동작으로 측정을 시작하지 않는다.
	CRenderingBenchmark& benchmark = acquireBenchmark();

	m_pProfilerTool->Render(CGameInstance::Get().Get_Profiler(), benchmark, profiles);

	if (m_pProfilerTool->Is_Open())
	{
		return false;
	}

	m_bRuntimeProfilerVisible = false;

	return true;
}

// m_strProfilerCaptureStatus에 보관한 항목을 비운다.
void CDevTool_Manager::Release_ToolWindows()
{
	// 판단 1. m_pProfilerTool, m_VehiclePanel의 참조를 해제한다.
	if (auto* profiler = CGameInstance::Get().Get_Profiler())
	{
		profiler->Set_Enabled(false);
	}

	m_pProfilerTool.reset();
	m_bRuntimeProfilerVisible = false;
	m_bF7Down = false;
	m_Visible.fill(false);
	m_InputOwner = m_PendingFocus = DEBUG_TOOL::NONE;
	m_HubVisible = m_F1Down = false;
#ifdef _DEBUG
	m_VehiclePanel.reset();
	m_strProfilerCaptureStatus.clear();
	m_bProfilerVisible = false;
#endif
}

#ifdef _DEBUG

// 직접 호출 · CDevTool_Manager::Render_DeveloperTools(DeveloperHubPanel.cpp)
// m_VehiclePanel가 비어 있을 때만 CVehicleDebugPanel를 만들어 단독 소유한다.
CVehicleDebugPanel& CDevTool_Manager::VehiclePanel()
{
	if (!m_VehiclePanel)
	{
		m_VehiclePanel = std::make_unique<CVehicleDebugPanel>();
	}

	return *m_VehiclePanel;
}

// false 값을 m_bProfilerVisible에 기록한다. profiler->Set_Enabled에 false를 인자로 전달한다.
void CDevTool_Manager::Initialize_ProfilerDiagnostics()
{
	if (auto* profiler = CGameInstance::Get().Get_Profiler())
	{
		profiler->Reset_History();
		profiler->Set_Enabled(false);
	}

	m_bProfilerVisible = false;
}

// “Profiler” 편집 컨트롤을 m_bProfilerVisible에 연결해 입력값이 바뀐 프레임에 반영한다.
void CDevTool_Manager::Render_ProfilerToggle()
{
	// 판단 1. 체크박스는 매 프레임 그려도 선택이 바뀐 프레임에만 프로파일러 상태를 변경한다.
	if (!ImGui::Checkbox("Profiler", &m_bProfilerVisible))
	{
		return;
	}

	if (auto* profiler = CGameInstance::Get().Get_Profiler())
	{
		if (m_bProfilerVisible)
		{
			profiler->Reset_History();
		}

		profiler->Set_Enabled(m_bProfilerVisible);
	}
}

// 입력 openFromMenu를 Render_ProfilerSettings에 전달한다.
void CDevTool_Manager::Render_ProfilerDiagnostics(const function<bool()>& openFromMenu)
{
	if (m_bProfilerVisible)
	{
		Render_ProfilerOverlay();
		Render_ProfilerSettings(openFromMenu);
	}
}

// Debug Render가 m_bProfilerVisible일 때 호출하는 입력 없는 보조 overlay다. F7 창의 표시 플래그와 별개다.
// live 통계는 값으로 읽으며 측정기가 없으면 그리지 않는다. ImGui FPS는 표시하고 CPU/GPU는 유효한 통계가 있을 때만 추가한다.
void CDevTool_Manager::Render_ProfilerOverlay()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.ProfilerOverlay");

	Engine::CProfiler* pProfiler = CGameInstance::Get().Get_Profiler();

	// 판단 1. pProfiler의 멤버 Get_LiveStats에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pProfiler)
	{
		return;
	}

	// Get_LiveStats는 Engine 내부 mutex 아래에서 통계를 이 지역 값으로 복사한다.
	// 반환 뒤 UI는 history container의 주소를 계속 붙잡지 않는다. 최신 CPU 프레임과 가장 최근 완료 GPU 프레임은 번호가 다를 수 있다.
	Engine::FProfilerLiveStats stats{};
	const bool_t hasStats = pProfiler->Get_LiveStats(stats);
	const ImGuiIO& io = ImGui::GetIO();
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowViewport(viewport->ID);
	ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 10.f, viewport->WorkPos.y + 30.f), ImGuiCond_Always);
	constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
									   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
									   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs;

	if (ImGui::Begin("##LostArkPerfOverlay", nullptr, flags))
	{
		// 1000 / FPS는 ImGui의 프레임률에서 환산한 평균 간격(ms)이다.
		// 아래 CPU/GPU scope 측정 시간과 같은 값으로 해석하지 않으며 FPS가 0이면 나누지 않는다.
		ImGui::Text("FPS: %.1f  (%.3f ms)", io.Framerate, io.Framerate > 0.f ? 1000.f / io.Framerate : 0.f);

		if (hasStats)
		{
			ImGui::Text("CPU: %.3f ms", stats.CpuFrameMs);
			ImGui::Text("GPU: %s", stats.GpuValid ? "available" : "warming up");

			if (stats.GpuValid)
			{
				ImGui::Text("GPU time: %.3f ms", stats.GpuFrameMs);
			}
		}
	}

	ImGui::End();
}

// Debug Render가 overlay 다음에 호출한다. Reset은 현재 측정 이력을 즉시 비우고 Save는 기존 ProfilerTool에 요청한다.
// 저장 중 중복 클릭은 막는다. 측정기나 도구 준비가 없으면 상태 문구만 남기며 Save 성공·실패는 도구의 비동기 상태로 표시한다.
void CDevTool_Manager::Render_ProfilerSettings(const function<bool()>& openFromMenu)
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.ProfilerDetails");

	if (!ImGui::Begin("LostArk Profiler Details", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::End();
		return;
	}

	Engine::CProfiler* pProfiler = CGameInstance::Get().Get_Profiler();

	// 판단 1. ‘Reset profiler history’에 선택 입력이 들어온 프레임에만 pProfiler->Reset_History을 호출한다.
	if (ImGui::Button("Reset profiler history") && nullptr != pProfiler)
	{
		pProfiler->Reset_History();
	}

	ImGui::SameLine();
	// 현재 저장 여부를 보고 중복 요청 버튼을 막는다. Request_Save도 exporter 상태를 확인한다.
	// 저장 시 ProfilerTool이 완료 프레임 snapshot을 값으로 만들고 exporter에 이동시켜 이후 live history 변경과 분리한다.
	ImGui::BeginDisabled(m_pProfilerTool && m_pProfilerTool->Is_Saving());

	if (ImGui::Button("Save profiler JSON"))
	{
		if (nullptr == pProfiler)
		{
			m_strProfilerCaptureStatus = "Profiler is not available.";
		}
		else
		{
			// 판단 2. F7 창과 이 보조 설정 창은 같은 ProfilerTool 비동기 저장 경로를 사용한다.
			if (openFromMenu() && m_pProfilerTool)
			{
				m_pProfilerTool->Request_Save(*pProfiler);
				m_strProfilerCaptureStatus.clear();
			}
			else
			{
				m_strProfilerCaptureStatus = "Composition Profiler could not be opened.";
			}
		}
	}

	ImGui::EndDisabled();

	// 판단 3. 버튼을 누른 사실이 저장 성공은 아니다. Update_SaveState가 exporter 완료 결과를 Poll한 뒤
	// 성공 경로 또는 오류를 도구 상태에 기록하며 여기서는 그 상태를 표시한다.
	if (m_pProfilerTool && !m_pProfilerTool->Get_CaptureStatus().empty())
	{
		ImGui::TextWrapped("%s", m_pProfilerTool->Get_CaptureStatus().c_str());
	}

	if (!m_strProfilerCaptureStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strProfilerCaptureStatus.c_str());
	}

	ImGui::End();
}

#endif
