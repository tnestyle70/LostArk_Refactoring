#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "ClientFrameHost.h"
#include "ClientLevel_Manager.h"
#include "ILevelScenePresentation.h"
#include "KoukuRaidPlaybackSession.h"
#include "ClientWindowDisplay.h"
#include "Level_KoukuSaydonArena.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "GameInstance.h"
#include "ImGuiLayer.h"
#include "Profiler.h"
#include "ProfilerTool.h"
#include "RenderingBenchmark.h"
#include "imgui.h"

// 게임 EXE에서 프레임을 소비한다. 레이드 방송과 F7은 편집 문서나 저작 창 없이 작동한다.
class CRuntimeFrameHost final : public IClientFrameHost, public ILevelSceneTools
{
public:
	ILevelSceneTools& ScenePreviewTools() override
	{
		return *this;
	}

	void Update_FrameShortcuts() override
	{
		if (m_Profiler)
		{
			m_Profiler->Update_SaveState();
		}

		const bool focused = CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow());

		if (CProfilerTool::Consume_ToggleShortcut(focused, m_F7Down))
		{
			m_ProfilerVisible = !m_ProfilerVisible;

			// 판단 1. 프로파일러를 표시하는 입력과 실제 도구 객체의 생성 시점을 구별한다. 도구가 필요한 시점에만 객체를 준비한다.
			if (m_ProfilerVisible)
			{
				if (!m_Profiler)
				{
					m_Profiler = std::make_unique<CProfilerTool>(m_Device.Get());
					m_Benchmark = std::make_unique<CRenderingBenchmark>();
					m_Benchmark->Set_DeviceInfo(m_Device.Get());
				}

				m_Profiler->Open();
			}
		}
	}

	FRAME_INPUT_CAPTURE Update_FrameInput(float) override
	{
		m_Frame.BeginFrame();
		return {m_Frame.WantsCaptureKeyboard(), m_Frame.WantsCaptureMouse()};
	}

	// 서버가 알린 같은 run epoch와 clock을 사용한다. 아레나를 떠나는 프레임에도 지난 관문 상태를 정리한다.
	void Update_KoukuGatePlayback() override
	{
		auto* player = m_Resources.Find_RaidPlayer();
		const bool inArena = CLevel_KoukuSaydonArena::Get_Active() != nullptr;

		if (inArena || m_WasInArena || m_Raid.Has_PendingOrActivePlay() || (player && player->Preview_IsServerClock()))
		{
			m_Raid.Update_Participant(player, m_PlaybackStatus);
		}

		m_WasInArena = inArena;
	}

	void Reset_ArenaPlayback() override
	{
		m_Raid.Cancel("Returned to arena start after Server reset.", m_Resources.Find_RaidPlayer(), m_PlaybackStatus);
	}

	void Update_RenderingPreview() override
	{
		// 판단 1. m_Benchmark의 멤버 Update_ProfilerMeasurementVisibility에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!m_Benchmark)
		{
			return;
		}

		const bool visible = m_ProfilerVisible && m_Profiler->Is_Open();

		m_Benchmark->Update_ProfilerMeasurementVisibility(visible);
		m_Benchmark->Update_RestorationPreview(
			m_Resources.Profiles,
			visible && m_Benchmark->Is_ProfilerMeasurementOwned());
	}

	void Render() override
	{
		if (auto* player = m_Resources.Find_RaidPlayer())
		{
			player->Render_Debug();
		}

		if (m_Benchmark)
		{
			m_Benchmark->Update(CGameInstance::Get().Get_Profiler());
		}

		// 판단 1. 프로파일러 표시 옵션을 확인해 진단 창을 그릴지 선택한다. 제품 장면의 렌더와 별도로 제어하는 화면이다.
		if (m_ProfilerVisible)
		{
			m_Profiler->Render(CGameInstance::Get().Get_Profiler(), *m_Benchmark, m_Resources.Profiles);
			m_ProfilerVisible = m_Profiler->Is_Open();
		}

		m_Frame.EndFrame();
	}

	void Cancel_ImGuiFrame() override
	{
		m_Frame.CancelFrame();
	}
	void Present_ImGuiWindows() override
	{
		m_Frame.PresentPlatformWindows();
	}

	void Release_ToolWindows() override
	{
		if (m_Benchmark)
		{
			m_Benchmark->Shutdown(m_Resources.Profiles);
		}

		if (auto* profiler = CGameInstance::Get().Get_Profiler())
		{
			profiler->Set_Enabled(false);
		}

		m_Profiler.reset();
		m_Benchmark.reset();
	}

	void Shutdown_ImGui() override
	{
		if (m_Initialized)
		{
			m_Frame.Shutdown();
		}
	}

	// 이 단계는 편집기의 도구에만 전달된다. 게임 EXE의 실제 레이드 READY는 Update_KoukuGatePlayback이 맡는다.
	void Update_AI() override
	{
	}
	void Prepare_LevelTransition() override
	{
	}
	void Release_PreviousLevelBindings() override
	{
	}
	void Sync_ActiveLevel() override
	{
	}
	void Update_RaidPreparation() override
	{
	}
	void Set_EffectAuthoringPlayer(CKoukuSaydonPresentationPlayer*) override
	{
	}
	void Stop_ActiveCompositionPreview() override
	{
	}

private:
	const ComPtr<ID3D11Device>& m_Device;
	const ComPtr<ID3D11DeviceContext>& m_Context;
	CClientPresentationResources& m_Resources;
	Engine::CImGuiLayer m_Frame;
	CKoukuRaidPlaybackSession m_Raid;
	string m_PlaybackStatus;
	unique_ptr<CProfilerTool> m_Profiler;
	unique_ptr<CRenderingBenchmark> m_Benchmark;
	bool m_WasInArena = false;
	bool m_Initialized = false;
	bool m_F7Down = false;
	bool m_ProfilerVisible = false;

public:
	CRuntimeFrameHost(
		const ComPtr<ID3D11Device>& device,
		const ComPtr<ID3D11DeviceContext>& context,
		CClientPresentationResources& resources)
		: m_Device(device), m_Context(context), m_Resources(resources),
		  m_Raid(
			  []
			  {
			  },
			  [this]()
			  {
				  if (auto* raid = dynamic_cast<ILevelRaidPresentation*>(CGameInstance::Get().Get_CurrentLevel()))
				  {
					  raid->Update_GateSceneProfile(m_Resources.Profiles, m_Resources.ProfileStatus);
				  }
			  })
	{
	}
	HRESULT Initialize_Host() override
	{
		if (!m_Frame.Initialize(g_hWnd, m_Device.Get(), m_Context.Get()))
		{
			return E_FAIL;
		}

		m_Initialized = true;
		ImGui::GetIO().IniFilename = "imgui.runtime.ini";

		return S_OK;
	}
};

unique_ptr<IClientFrameHost> Client::Create_RuntimeFrameHost(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context, CClientLevel_Manager& levels)
{
	return std::make_unique<CRuntimeFrameHost>(device, context, levels.Presentation());
}
