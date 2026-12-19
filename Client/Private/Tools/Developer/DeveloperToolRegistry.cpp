// 등록표는 도구 ID를 표시 이름·기존 창 슬롯·실제 지연 초기화 동작에 연결한다.
#include "DeveloperToolRegistry.h"
#include "Client_StdDefines.h"
#include "DevTool_Manager.h"
#include "ClientPresentationResources.h"
#include "RenderingWorkbench.h"
#include "BalanceTool.h"
#include "ValtanBossTool.h"
#include "KoukuSaydonBossTool.h"
#include "Effect_Tool_V2.h"
#include "SequencerTool.h"
#ifdef _DEBUG
#include "MapTool.h"
#include "WorldSceneTool.h"
#include "WorldLevelTool.h"
#include "CameraTool.h"
#endif

NS_BEGIN(Client)
// 등록한 동작만 매니저가 소유한 세션을 준비한다. 표시·입력·포커스의 공통 순서는 호출자가 유지한다.
class CDeveloperToolActions final
{
public:
	static HRESULT Rendering(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		// 판단 1. 입력 FAILED(manager.m_pRenderingWorkbench->Open(manager.m_pDevice.Get()))에 대응하는 반환값은 E_FAIL이다.
		// 이 조건을 통과하지 않은 입력에는 S_OK를 사용한다.
		if (FAILED(manager.m_pRenderingWorkbench->Open(manager.m_pDevice.Get())))
		{
			return E_FAIL;
		}

		return S_OK;
	}

	static HRESULT Maharaka(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_Editors.Open_Maharaka();
		return S_OK;
	}

	static HRESULT Guide(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_Editors.Open_Guide();
		return S_OK;
	}

	static HRESULT Colosseum(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_Editors.Prepare_Colosseum();
		return S_OK;
	}

	static HRESULT Animation(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		// 판단 1. 입력 FAILED(manager.Ensure_AnimationPreview())에 대응하는 반환값은 E_FAIL이다. 이 조건을 통과하지 않은 입력에는 S_OK를
		// 사용한다.
		if (FAILED(manager.Ensure_AnimationPreview()))
		{
			return E_FAIL;
		}

		return S_OK;
	}

	static HRESULT Effect(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.Connect_EffectWorkspace();
		return S_OK;
	}

	static HRESULT EffectV2(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_ToolWorkspace.Open_EffectV2(
			manager.m_pDevice.Get(),
			manager.m_pContext.Get(),
			manager.m_Presentation.Find_RaidPlayer());
		return S_OK;
	}

	static HRESULT Sequencer(CDevTool_Manager& manager, DEBUG_TOOL, bool show)
	{
		// 판단 1. 입력 FAILED(manager.Configure_SequencerWorkspace(show))에 대응하는 반환값은 E_FAIL이다. 이 조건을 통과하지 않은
		// 입력에는 S_OK를 사용한다.
		if (FAILED(manager.Configure_SequencerWorkspace(show)))
		{
			return E_FAIL;
		}

		return S_OK;
	}

	static HRESULT Profiler(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.Open_Profiler(manager.m_pDevice.Get());
		return S_OK;
	}

	static HRESULT Balance(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_ActionWorkbenches.Ensure_Balance(false);
		manager.m_ActionWorkbenches.Balance()->Open();

		return S_OK;
	}

	static HRESULT ValtanBoss(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_ActionWorkbenches.Ensure_Balance();
		(void)manager.m_ActionWorkbenches.Balance()->Ensure_Initialized();
		manager.m_ActionWorkbenches.Ensure_ValtanBoss();
		manager.m_ActionWorkbenches.ValtanBoss()->Open();

		return S_OK;
	}

	static HRESULT KoukuBoss(CDevTool_Manager& manager, DEBUG_TOOL, bool show)
	{
		manager.m_ActionWorkbenches.Ensure_KoukuBoss();
		manager.m_KoukuCompletePlay.Configure_BossPlayback();

		// Play Pattern은 같은 재생 서비스를 준비하되 창과 입력 포커스를 열지 않는다.
		if (show)
		{
			manager.m_ActionWorkbenches.KoukuBoss()->Open();
		}

		return S_OK;
	}

	// 하위 대상은 먼저 열린 시퀀서에서 선택한다. World/Sequence는 viewport 입력 소유자도 구분한다.
	static HRESULT Select_Target(CDevTool_Manager& manager, DEBUG_TOOL tool, bool)
	{
		manager.m_ActionWorkbenches.Sequencer()->Open(
			tool == DEBUG_TOOL::WORLD_OBJECT ? COMPOSITION_WORKBENCH_TARGET::WORLD_OBJECT
											 : COMPOSITION_WORKBENCH_TARGET::SEQUENCE);
		manager.SetInputOwner(tool);

		return S_OK;
	}

	static HRESULT Select_Boss(CDevTool_Manager& manager, DEBUG_TOOL tool, bool)
	{
		manager.m_ActionWorkbenches.Sequencer()->Open(
			tool == DEBUG_TOOL::VALTAN_ACTION_WORKBENCH ? COMPOSITION_WORKBENCH_BOSS::VALTAN
														: COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON);
		return S_OK;
	}

#ifdef _DEBUG
	static HRESULT WorldScene(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		if (!manager.m_pWorldSceneTool)
		{
			// 저폴리 저작 서비스의 GPU 준비가 끝난 도구만 보관한다. 실패한 후보는
			// 지역 소유자가 정리하므로 다음 요청은 깨끗한 상태에서 다시 시작한다.
			unique_ptr<CWorldSceneTool> candidate = std::make_unique<CWorldSceneTool>();
			const HRESULT result = candidate->Initialize(manager.m_pDevice, manager.m_pContext);

			if (FAILED(result))
			{
				return result;
			}

			manager.m_pWorldSceneTool = std::move(candidate);
		}

		manager.m_pWorldSceneTool->Open();

		return S_OK;
	}

	static HRESULT WorldLevel(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		if (!manager.m_pWorldLevelTool)
		{
			manager.m_pWorldLevelTool = std::make_unique<CWorldLevelTool>();
		}

		manager.m_pWorldLevelTool->Open(manager.Find_WorldLevelAreaId());

		return S_OK;
	}

	static HRESULT Map(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		// 판단 1. 입력 !manager.m_ToolWorkspace.Open_Map(manager.m_pDevice.Get(), manager.m_pContext.Get())에
		// 대응하는 반환값은 E_FAIL이다. 이 조건을 통과하지 않은 입력에는 S_OK를 사용한다.
		if (!manager.m_ToolWorkspace.Open_Map(manager.m_pDevice.Get(), manager.m_pContext.Get()))
		{
			return E_FAIL;
		}

		return S_OK;
	}

	static HRESULT HUD(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_Editors.Ensure_HUDLayout(manager.m_pDevice.Get(), manager.m_pContext.Get());
		return S_OK;
	}

	static HRESULT ValtanLogic(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_ActionWorkbenches.Ensure_Balance();
		(void)manager.m_ActionWorkbenches.Balance()->Ensure_Initialized();
		manager.m_ActionWorkbenches.Ensure_ValtanBoss();
		manager.m_ActionWorkbenches.ValtanBoss()->Open_LogicPattern();

		return S_OK;
	}

	static HRESULT Camera(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_ToolWorkspace.Ensure_Camera().Open();
		return S_OK;
	}

	static HRESULT Equipment(CDevTool_Manager& manager, DEBUG_TOOL, bool)
	{
		manager.m_ToolWorkspace.Ensure_CharacterPreview(manager.m_pDevice.Get(), manager.m_pContext.Get());
		manager.m_Editors.Ensure_Equipment(
			manager.m_pDevice.Get(),
			manager.m_pContext.Get(),
			manager.m_ToolWorkspace.Share_CharacterPreview());

		return S_OK;
	}

#endif
};

using Action = CDeveloperToolActions;
using Tool = DEBUG_TOOL;
#ifdef _DEBUG
static constexpr bool ShowProfilerInHub = true;
static constexpr Tool LegacyEffectParent = Tool::EFFECT;
#else
static constexpr bool ShowProfilerInHub = false;
static constexpr Tool LegacyEffectParent = Tool::NONE;
#endif

static constexpr DEVELOPER_TOOL_REGISTRATION Registrations[] = {
	{.tool = Tool::VALTAN_BOSS, .label = "Valtan Boss Tool", .activate = Action::ValtanBoss, .focusOrder = 17},
	{.tool = Tool::KOUKU_SAYDON_BOSS,
	 .label = "KoukuSaydon Boss Tool",
	 .activate = Action::KoukuBoss,
	 .focusOrder = 18,
	 .canPrepare = true},
	{.tool = Tool::SEQUENCER, .label = "Sequencer", .activate = Action::Sequencer, .focusOrder = 8, .canPrepare = true},
	{.tool = Tool::GUIDE_AI, .label = "DimensionMaster Guide", .activate = Action::Guide, .focusOrder = 5},
	{.tool = Tool::MAHARAKA_AI, .label = "Waterpang AI Tool", .activate = Action::Maharaka, .focusOrder = 6},
	{.tool = Tool::COLOSSEUM_AI, .label = "Colosseum AI Guide", .activate = Action::Colosseum, .focusOrder = 7},
#ifdef _DEBUG
	{.tool = Tool::VALTAN_LOGIC_PATTERN,
	 .label = "Valtan Logic Pattern",
	 .activate = Action::ValtanLogic,
	 .takesInput = false},
	{.tool = Tool::CAMERA, .label = "Camera Tool", .activate = Action::Camera, .focusOrder = 19},
#endif
	{.tool = Tool::ANIMATION, .label = "Animation Clip Tool", .activate = Action::Animation, .focusOrder = 10},
	{.tool = Tool::EFFECT, .label = "Effect Tool V1", .activate = Action::Effect, .focusOrder = 11},
	{.tool = Tool::EFFECT_V2, .label = "Effect Tool V2", .activate = Action::EffectV2, .focusOrder = 12},
#ifdef _DEBUG
	{.tool = Tool::WORLD_SCENE, .label = "World Scene Tool", .activate = Action::WorldScene, .focusOrder = 4},
	{.tool = Tool::WORLD_LEVEL,
	 .label = "World Level Tool",
	 .activate = Action::WorldLevel,
	 .focusOrder = 3,
	 .focusLabel = "Open World Level Tool"},
	{.tool = Tool::MAP, .label = "Map Tool", .activate = Action::Map, .focusOrder = 1},
#endif
	{.tool = Tool::RENDERING, .label = "Rendering Workbench", .activate = Action::Rendering, .focusOrder = 13},
	{.tool = Tool::PROFILER,
	 .label = "Composition Profiler",
	 .activate = Action::Profiler,
	 .focusOrder = 14,
	 .inHub = ShowProfilerInHub},
#ifdef _DEBUG
	{.tool = Tool::UI, .label = "HUD Layout Tool", .activate = Action::HUD, .focusOrder = 15},
	{.tool = Tool::EQUIPMENT, .label = "Equipment Authoring Tool", .activate = Action::Equipment, .focusOrder = 20},
#endif
	{.tool = Tool::BALANCE, .label = "Balance Test", .activate = Action::Balance, .focusOrder = 16, .inHub = false},
	{.tool = Tool::WORLD_OBJECT,
	 .label = "Sequencer / World Object",
	 .activate = Action::Select_Target,
	 .focusOrder = 2,
	 .inHub = false,
	 .canPrepare = true,
	 .activationParent = Tool::SEQUENCER},
	{.tool = Tool::SEQUENCER_BENCHMARK,
	 .label = "Sequencer / Sequence",
	 .activate = Action::Select_Target,
	 .focusOrder = 9,
	 .inHub = false,
	 .activationParent = Tool::SEQUENCER},
	{.tool = Tool::VALTAN_ACTION_WORKBENCH,
	 .label = nullptr,
	 .activate = Action::Select_Boss,
	 .inHub = false,
	 .activationParent = Tool::SEQUENCER,
	 .windowAlias = Tool::SEQUENCER},
	{.tool = Tool::KOUKU_SAYDON_ACTION_WORKBENCH,
	 .label = nullptr,
	 .activate = Action::Select_Boss,
	 .inHub = false,
	 .activationParent = Tool::SEQUENCER,
	 .windowAlias = Tool::SEQUENCER},
	{.tool = Tool::EFFECT_COMPOSITION,
	 .label = nullptr,
	 .activate = nullptr,
	 .inHub = false,
	 .activationParent = LegacyEffectParent,
	 .windowAlias = Tool::EFFECT},
};

// 창 조회는 렌더 중에도 반복된다. 등록 순서를 보존하고 lookup만 ID로 직접 찾는다.
static constexpr auto ById = []
{
	array<const DEVELOPER_TOOL_REGISTRATION*, static_cast<size_t>(Tool::COUNT)> result{};

	for (const auto& entry : Registrations)
	{
		result[static_cast<size_t>(entry.tool)] = &entry;
	}

	return result;
}();
static_assert(
	[]
	{
		for (const auto& entry : Registrations)
		{
			if (ById[static_cast<size_t>(entry.tool)] != &entry || (entry.inHub && !entry.label))
			{
				return false;
			}
		}

		return true;
	}());

#ifdef _DEBUG
static constexpr auto FocusOptions = []
{
	constexpr auto count = []
	{
		size_t entries = 0;

		for (const auto& entry : Registrations)
		{
			if (entry.focusOrder)
			{
				++entries;
			}
		}

		return entries;
	}();
	array<const DEVELOPER_TOOL_REGISTRATION*, count> result{};

	for (const auto& entry : Registrations)
	{
		if (entry.focusOrder)
		{
			result[entry.focusOrder - 1] = &entry;
		}
	}

	return result;
}();
static_assert(
	[]
	{
		for (const auto* entry : FocusOptions)
		{
			if (!entry || !entry->label)
			{
				return false;
			}
		}

		return std::size(Registrations) + 1 == ById.size();
	}());
#endif

span<const DEVELOPER_TOOL_REGISTRATION> Get_DeveloperTools()
{
	return Registrations;
}

const DEVELOPER_TOOL_REGISTRATION* Find_DeveloperTool(DEBUG_TOOL tool)
{
	const auto index = static_cast<size_t>(tool);

	return index < ById.size() ? ById[index] : nullptr;
}

#ifdef _DEBUG
span<const DEVELOPER_TOOL_REGISTRATION* const> Get_DeveloperFocusOptions()
{
	return FocusOptions;
}
#endif
NS_END
