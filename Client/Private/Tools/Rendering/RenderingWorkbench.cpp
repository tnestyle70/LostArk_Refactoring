// 렌더링·조명 저작과 F7 측정은 같은 장면 프로필과 하나의 벤치마크를 사용한다.
#include "Client_StdDefines.h"
#include <WinSock2.h>
#include "imgui.h"
#include "RenderingWorkbench.h"
#include "DevTool_Manager.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "LevelRegistry.h"
#include "RenderingBenchmark.h"
#include "RenderingProfileService.h"

NS_BEGIN(Client)
HRESULT CRenderingWorkbench::Open(ID3D11Device* device)
{
	// 판단 1. m_RenderingProfiles.Get_ActiveProfile()가 null인 경우 E_FAIL로 실패한다. true 값을 m_bLightResourcesWindowVisible에 기록한다. m_RenderingProfiles가 관리하는 상태의 조회를 Get_ActiveProfile에 맡긴다.
	if (nullptr == m_RenderingProfiles.Get_ActiveProfile())
	{
		return E_FAIL;
	}
#ifdef _DEBUG
	m_bLightResourcesWindowVisible = true;
	m_bLightDetailWindowVisible = true;
	m_bLightSequencerWindowVisible = true;
	m_bRenderQualityDraftInitialized = false;
#endif
	m_bRenderingQualityWindowVisible = true;
	AcquireBenchmark(device);

	return S_OK;
}

NS_END

// 호출 위치 · CRenderingWorkbench::Open
// 입력 device를 m_pRenderingBenchmark->Set_DeviceInfo에 전달한다.
CRenderingBenchmark& CRenderingWorkbench::AcquireBenchmark(ID3D11Device* device)
{
	if (!m_pRenderingBenchmark)
	{
		m_pRenderingBenchmark = make_unique<CRenderingBenchmark>();
		m_pRenderingBenchmark->Set_DeviceInfo(device);
	}

	return *m_pRenderingBenchmark;
}

NS_BEGIN(Client)
void CRenderingWorkbench::UpdatePreview(const CDevTool_Manager& tools)
{
#ifdef _DEBUG
	UpdateLightingPreview(tools.IsHubVisible() && tools.IsWindowVisible(DEBUG_TOOL::RENDERING));
#endif
	if (m_pRenderingBenchmark)
	{
		// F7 측정은 F7 창, F1 미리보기는 렌더링 창을 닫는 시점에 복원한다.
		const bool_t profilerVisible =
			tools.Is_ProfilerMeasurementVisible(tools.IsHubVisible() && tools.IsWindowVisible(DEBUG_TOOL::PROFILER));

		m_pRenderingBenchmark->Update_ProfilerMeasurementVisibility(profilerVisible);

		const bool_t measurementVisible = m_pRenderingBenchmark->Is_ProfilerMeasurementOwned()
											  ? profilerVisible
											  : (tools.IsHubVisible() && tools.IsWindowVisible(DEBUG_TOOL::RENDERING) &&
												 m_bRenderingQualityWindowVisible);

		m_pRenderingBenchmark->Update_RestorationPreview(m_RenderingProfiles, measurementVisible);
	}
}

// 벤치마크가 준비돼 있을 때 엔진 프로파일러의 측정 상태를 받아 갱신한다.
void CRenderingWorkbench::UpdateMeasurement()
{
	// 판단 1. m_pRenderingBenchmark의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pRenderingBenchmark)
	{
		m_pRenderingBenchmark->Update(CGameInstance::Get().Get_Profiler());
	}
}

// 생성 인자 profiles로 m_RenderingProfiles를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
// 생성 위치 · CDevTool_Manager::CDevTool_Manager(DevTool_Manager.cpp)에서 이 형식의 소유 객체를 생성한다.
CRenderingWorkbench::CRenderingWorkbench(
	CRenderingProfileService& profiles, CLightResourceCatalog& lights, string& profileStatus)
	: m_RenderingProfiles(profiles), m_LightResources(lights), m_strRenderingStatus(profileStatus)
{
}
CRenderingWorkbench::~CRenderingWorkbench() = default;
void CRenderingWorkbench::Shutdown()
{
	// 판단 1. m_pRenderingBenchmark의 참조를 해제한다.
	if (m_pRenderingBenchmark)
	{
		m_pRenderingBenchmark->Shutdown(m_RenderingProfiles);
	}

	m_pRenderingBenchmark.reset();
}
NS_END

#ifdef _DEBUG
bool CRenderingWorkbench::Render()
{
	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Rendering.Build");
	const bool experimentOwned = m_pRenderingBenchmark && m_pRenderingBenchmark->Is_ExperimentActive();
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (m_iRenderingLastLevel != currentLevel)
	{
		m_iRenderingLastLevel = currentLevel;

		if (const auto* descriptor = CLevelRegistry::Find(static_cast<LEVEL>(currentLevel)))
		{
			m_eRenderingSelectedLevel = descriptor->eLevel;
			m_strRenderingSelectedProfileId = descriptor->pRenderingProfileId;
			m_bRenderQualityDraftInitialized = false;
		}
	}

	const string previousQualityOwner = m_strRenderingQualityProfileId;

	if (const auto* descriptor = CLevelRegistry::Find(m_eRenderingSelectedLevel))
	{
		m_strRenderingQualityProfileId = descriptor->pRenderingProfileId;

		const auto* selected = m_RenderingProfiles.Find_Profile(m_strRenderingSelectedProfileId);
		const auto* active = m_RenderingProfiles.Get_ActiveProfile();

		// Mario처럼 자체 quality override를 가진 장면은 해당 장면의 품질 프로필을 사용한다.
		// 현재 Level의 기본 프로필을 선택해 보는 중이면 활성 장면의 override를 우선한다.
		if (m_strRenderingSelectedProfileId == descriptor->pRenderingProfileId &&
			currentLevel == ETOUI(m_eRenderingSelectedLevel) && active && active->bHasQualityOverride)
		{
			m_strRenderingQualityProfileId = active->strProfileId;
		}
		else if (selected && selected->bHasQualityOverride)
		{
			m_strRenderingQualityProfileId = selected->strProfileId;
		}
	}

	if (previousQualityOwner != m_strRenderingQualityProfileId)
	{
		m_bRenderQualityDraftInitialized = false;
	}

	if (m_strRenderingSelectedProfileId.empty())
	{
		m_strRenderingSelectedProfileId = m_RenderingProfiles.Get_ActiveProfileId();
	}

	const auto syncDraft = [this]()
	{
		if (const auto* profile = m_RenderingProfiles.Find_Profile(m_strRenderingSelectedProfileId))
		{
			m_SceneRenderingDraft = *profile;
			m_RenderQualityDraft = m_RenderingProfiles.Get_ProfileQuality(m_strRenderingQualityProfileId);
			m_strRenderingDraftProfileId = profile->strProfileId;
			m_bRenderQualityDraftInitialized = true;
		}
	};

	if (!m_bRenderQualityDraftInitialized || m_strRenderingDraftProfileId != m_strRenderingSelectedProfileId)
	{
		syncDraft();
	}

	const bool resetLayout = m_bResetLightingLayout;

	m_bResetLightingLayout = false;

	const auto beginPane = [this, resetLayout](const char* title, bool_t& visible, const int pane)
	{
		if (!visible)
		{
			return false;
		}

		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const ImVec2 origin = viewport->WorkPos;
		const ImVec2 available = viewport->WorkSize;
		constexpr float margin = 8.f;
		constexpr float gap = 8.f;
		const float width = (std::max)(1.f, available.x - margin * 2.f - gap * 2.f);
		const float height = (std::max)(1.f, available.y - margin * 2.f);
		const float leftWidth = width * .24f;
		const float rightWidth = width * .28f;
		const float centerWidth = width - leftWidth - rightWidth;
		const float rightX = origin.x + margin + leftWidth + gap + centerWidth + gap;
		ImVec2 position(origin.x + margin, origin.y + margin);
		ImVec2 size(leftWidth, height);

		if (pane == 1)
		{
			position = ImVec2(rightX, origin.y + margin);
			size = ImVec2(rightWidth, height * .48f);
		}
		else if (pane == 2)
		{
			position = ImVec2(origin.x + margin + leftWidth + gap, origin.y + margin + height * .66f);
			size = ImVec2(centerWidth, height * .34f);
		}
		else if (pane == 3)
		{
			position = ImVec2(rightX, origin.y + margin + height * .48f + gap);
			size = ImVec2(rightWidth, height * .52f - gap);
		}

		const ImGuiCond condition = resetLayout ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
		ImGui::SetNextWindowPos(position, condition);
		ImGui::SetNextWindowSize(size, condition);

		const bool expanded = ImGui::Begin(title, &visible, ImGuiWindowFlags_MenuBar);

		if (expanded && ImGui::BeginMenuBar())
		{
			if (ImGui::BeginMenu("Windows"))
			{
				ImGui::MenuItem("Light Resources", nullptr, &m_bLightResourcesWindowVisible);
				ImGui::MenuItem("Light Detail", nullptr, &m_bLightDetailWindowVisible);
				ImGui::MenuItem("Light Sequencer", nullptr, &m_bLightSequencerWindowVisible);
				ImGui::MenuItem("Rendering Workbench", nullptr, &m_bRenderingQualityWindowVisible);

				if (ImGui::MenuItem("Show All"))
				{
					m_bLightResourcesWindowVisible = m_bLightDetailWindowVisible = m_bLightSequencerWindowVisible =
						m_bRenderingQualityWindowVisible = true;
				}

				// 판단 1. ‘Reset Layout’에 선택 입력이 들어온 프레임에만 m_bResetLightingLayout에 true 값을 저장한다.
				if (ImGui::MenuItem("Reset Layout"))
				{
					m_bResetLightingLayout = true;
					m_bLightResourcesWindowVisible = m_bLightDetailWindowVisible = m_bLightSequencerWindowVisible =
						m_bRenderingQualityWindowVisible = true;
				}

				ImGui::EndMenu();
			}

			ImGui::EndMenuBar();
		}

		if (!expanded)
		{
			ImGui::End();
		}

		return expanded;
	};

	if (beginPane("Light Resources###LightResourcesWindowV1", m_bLightResourcesWindowVisible, 0))
	{
		ImGui::BeginDisabled(experimentOwned);
		static constexpr LEVEL levels[] = {
			LEVEL::LOBBY,
			LEVEL::CHARACTER_SELECT,
			LEVEL::BERN,
			LEVEL::VALTAN_ARENA,
			LEVEL::KOUKUSAYDON_ARENA,
			LEVEL::DEVELOPMENT};
		static constexpr const char* names[] =
			{"Lobby", "Character Select", "Bern", "Valtan", "KoukuSaydon", "Development"};
		int selectedLevel = 0;

		for (int i = 0; i < 6; ++i)
		{
			if (levels[i] == m_eRenderingSelectedLevel)
			{
				selectedLevel = i;
			}
		}

		if (ImGui::Combo("Level category", &selectedLevel, names, 6))
		{
			m_eRenderingSelectedLevel = levels[selectedLevel];

			if (const auto* descriptor = CLevelRegistry::Find(m_eRenderingSelectedLevel))
			{
				m_strRenderingSelectedProfileId = m_strRenderingQualityProfileId = descriptor->pRenderingProfileId;
			}

			StopLightingPreview();
			syncDraft();
		}

		RenderLightingWorkbench();
		ImGui::EndDisabled();
		ImGui::End();
	}

	if (beginPane("Light Detail###LightDetailWindowV1", m_bLightDetailWindowVisible, 1))
	{
		ImGui::BeginDisabled(experimentOwned);
		RenderLightDetail();
		ImGui::EndDisabled();
		ImGui::End();
	}

	if (beginPane("Light Sequencer###LightSequencerWindowV1", m_bLightSequencerWindowVisible, 2))
	{
		ImGui::BeginDisabled(experimentOwned);
		RenderLightSequencer();
		ImGui::EndDisabled();
		ImGui::End();
	}

	if (beginPane("Rendering Workbench###RenderingQualityWindowV1", m_bRenderingQualityWindowVisible, 3))
	{
		const auto* pActiveProfile = m_RenderingProfiles.Get_ActiveProfile();

		if (!pActiveProfile || !m_RenderingProfiles.Find_Profile(m_strRenderingSelectedProfileId))
		{
			ImGui::TextWrapped("Selected rendering profile is unavailable.");
		}
		// 판단 2. 촬영 화면에서는 현재값의 체크박스·수치와 실제 Render Target만 직접 조절한다.
		// 저작 저장과 A/B 페이지 선택을 거치지 않고 기존 세션 소유권으로 적용한다.
		else if (m_pRenderingBenchmark)
		{
			m_pRenderingBenchmark->Render_DirectControls(m_RenderingProfiles);
		}

		ImGui::End();
	}

	// 판단 3. 도구 전체의 표시 여부는 호출자가 관리한다. 설정 창 접힘은 RT 조회를 중단하지 않는다.
	if (m_pRenderingBenchmark)
	{
		m_pRenderingBenchmark->Render_RenderTargetWindow();
	}

	return false;
}
#else
bool CRenderingWorkbench::Render()
{
	// 판단 1. m_pRenderingBenchmark의 멤버 Render_DirectControls에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pRenderingBenchmark || !m_bRenderingQualityWindowVisible)
	{
		return false;
	}

	ImGui::SetNextWindowSize(ImVec2(960.f, 640.f), ImGuiCond_FirstUseEver);

	if (ImGui::Begin("Rendering Workbench###RenderingOptimizationBenchmarkV1", &m_bRenderingQualityWindowVisible))
	{
		ImGui::Text("Scene: %s", m_RenderingProfiles.Get_ActiveProfileId().c_str());
		m_pRenderingBenchmark->Render_DirectControls(m_RenderingProfiles);
	}

	ImGui::End();

	//설정 창을 접어도 독립 RT 창은 갱신하고, 도구를 닫으면 기존 숨김 경계를 따른다.
	if (m_bRenderingQualityWindowVisible)
	{
		m_pRenderingBenchmark->Render_RenderTargetWindow();
	}

	return !m_bRenderingQualityWindowVisible;
}
#endif
