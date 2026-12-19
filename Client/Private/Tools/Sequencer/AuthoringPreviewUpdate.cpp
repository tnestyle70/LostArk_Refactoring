// 저장·게시 작업과 시퀀서 preview를 프레임 순서대로 연결한다. 닫힌 창의 대기 응답도 이 단계에서 진행한다.
#include "Client_StdDefines.h"
#include <WinSock2.h>
#include "DevTool_Manager.h"
#include "SequenceViewerPanel.h"
#include "NetworkManager.h"
#include "ClientPresentationResources.h"
#include "KoukuRaidPlaybackSession.h"
#include "ActionWorkbenchSessions.h"
#include "GameInstance.h"
#include "LightResourceCatalog.h"
#include "RenderingProfileService.h"
#include "Profiler.h"
#include "AnimationTargetService.h"
#include "Animation_Tool.h"
#include "Character.h"
#include "CharacterPreviewPanel.h"
#include "CharacterActionWorkbench.h"
#include "Effect_Tool.h"
#include "Effect_Tool_V2.h"
#include "EffectAuthoringSequencer.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonBossTool.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "KoukuSaydonPatternTestService.h"
#include "ValtanActionWorkbench.h"
#include "ValtanBossTool.h"
#include "Valtan.h"
#include "CameraTool.h"
#include "Camera_Free.h"
#include "BalanceTool.h"
#include "MapTool.h"
#include "WorldObjectTool.h"
#include "WorldSequencePlayer.h"
#include "WorldSequenceDocument.h"
#include "Level_CharacterSelect.h"
#include "Level_ValtanArena.h"
#include "Level_KoukuSaydonArena.h"
#include "SequencerTool.h"
#include "SequencerAnimationBrowser.h"
#include "CompositionResourceInventory.h"

NS_BEGIN(Client)

bool CDevTool_Manager::Prepare_SequencePublish()
{
	return SUCCEEDED(Prepare_DebugTool(DEBUG_TOOL::SEQUENCER));
}

bool CDevTool_Manager::Needs_EditorFrame(DEBUG_TOOL tool)
{
	const auto slot = static_cast<size_t>(tool);
	const bool wasVisible = m_PreviousEditorVisibility[slot];
	const bool visible = IsHubVisible() && IsWindowVisible(tool);

	m_PreviousEditorVisibility[slot] = visible;

	return visible || wasVisible;
}

static bool Needs_SessionFrame(const CKoukuSaydonActionWorkbench* workbench)
{
	return workbench && (workbench->Has_PendingLocalPreviewRequest() || workbench->Has_PendingPreviewReset() ||
						 workbench->Is_CompleteSequencePlaying());
}

bool CDevTool_Manager::Preview_RecoveryCamera(const string& effectId, const string& cameraId, string& status)
{
	float4x4_t root;

	return CCameraTool::Resolve_RecoveryCameraRoot(root, status) &&
		   Play_RecoveryCameraPreview(effectId, cameraId, root, status);
}

bool CDevTool_Manager::Import_RecoveryCamera(
	const string& effectId,
	const string& cameraId,
	const string& patternId,
	const string& stageId,
	uint32_t remainingMs,
	string& cueId,
	uint32_t& durationMs,
	string& status)
{
	return m_ToolWorkspace.Ensure_Camera()
		.Import_RecoveryCameraToStage(effectId, cameraId, patternId, stageId, remainingMs, cueId, durationMs, status);
}

void CDevTool_Manager::Rollback_RecoveryCamera(const string& cueId)
{
	if (m_ToolWorkspace.Find_Camera())
	{
		m_ToolWorkspace.Find_Camera()->Rollback_RecoveryCameraImport(cueId);
	}
}

// 액션 게시 작업을 진행하며 발탄 이펙트 그래프 갱신 요청과 쿠크 완주 게시·관문 서버 재생 요청을 처리한다.
void CDevTool_Manager::Update_PublishJobs()
{
	m_ActionWorkbenches.Update_PublishJobs();

	if (auto* workbench = m_ActionWorkbenches.Valtan(); workbench && workbench->Has_EffectGraphRefreshRequest())
	{
		Update_ValtanEffectGraphRefresh();
	}

	m_KoukuCompletePlay.Update_Publish(*this);

	if (auto* pattern = m_ActionWorkbenches.KoukuPattern();
		pattern && pattern->Has_ServerPlayRequest() && !m_pKoukuRaidPlayback->Has_ActiveGate())
	{
		Update_ServerPlayRequests(*pattern);
	}
}

// 직접 호출 위치 · CMainApp::Update(MainApp.cpp).
void CDevTool_Manager::Update_AuthoringPreviews(const f32_t dt)
{
	// 전 프레임에 보였던 창도 한 번 진행해 입력·카메라 소유권과 마지막 버튼 요청을 정리한다.
#ifdef _DEBUG
	const auto* map = m_ToolWorkspace.Find_Map();
	// 판단 1. 창을 그릴 필요와 진행 중인 미리보기를 갱신할 필요는 다를 수 있다. 도구별로 이번 프레임에 필요한 작업을 확인한다.
	if (Needs_EditorFrame(DEBUG_TOOL::MAP) || (map && map->Needs_AuthoringFrame()))
	{
		Update_Map(dt);
	}
	if (Needs_EditorFrame(DEBUG_TOOL::WORLD_LEVEL) || m_pWorldLevelPendingMapRequest)
	{
		Update_WorldLevelTool();
	}
#endif
	if (m_pSequenceViewer &&
		(m_pSequenceViewer->Has_PendingEditorAction() || m_SequencePlayback.Is_WaitingForViewerReply() ||
		 m_SequencePlayback.Has_PendingArrivals() || CNetworkManager::Get().Has_DebugWorldPlaybackResults()))
	{
		Update_SequenceViewer();
	}

	const bool sequencer = Needs_EditorFrame(DEBUG_TOOL::SEQUENCER);
	const auto* shell = m_ActionWorkbenches.Sequencer();
	const bool benchmark = Needs_EditorFrame(DEBUG_TOOL::SEQUENCER_BENCHMARK);
	const bool boss = Needs_EditorFrame(DEBUG_TOOL::VALTAN_BOSS);
	const bool pattern = Needs_EditorFrame(DEBUG_TOOL::VALTAN_LOGIC_PATTERN);
	const auto* valtan = m_ActionWorkbenches.ValtanBoss();

	if (boss || pattern || (valtan && valtan->Is_PlayPreparationPending()))
	{
		Update_ValtanBoss();
	}

	const bool ownedPreview = m_AuthoringPreview.Get_Owner() != DEBUG_TOOL::NONE;
	const bool composition = sequencer || benchmark || ownedPreview || m_bKoukuLocalPreviewStopRequested ||
							 Needs_SessionFrame(m_ActionWorkbenches.KoukuPattern()) ||
							 Needs_SessionFrame(m_ActionWorkbenches.Sequence());

	if (composition)
	{
		Update_ValtanPreviewClaim();
	}

	const auto* animation = m_ToolWorkspace.Find_Animation();
	const auto* previewPanel = m_ToolWorkspace.Find_CharacterPreview();
	const bool animationEditor = Needs_EditorFrame(DEBUG_TOOL::ANIMATION);
	const bool animationFrame = animationEditor || composition || (animation && animation->Has_ActivePreviewOrJob()) ||
								(previewPanel && previewPanel->Is_PreviewActive());

	if (animationFrame)
	{
		Update_Animation(dt);
	}

	const auto* effect = m_ToolWorkspace.Find_Effect();
	const auto* effectV2 = m_ToolWorkspace.Find_EffectV2();
	const bool v1 = Needs_EditorFrame(DEBUG_TOOL::EFFECT) || Is_EffectSequencerVisible() ||
					(effect && effect->Has_ActivePreviewOrJob());
	const bool v2 = Needs_EditorFrame(DEBUG_TOOL::EFFECT_V2) || (effectV2 && effectV2->Is_AuthoringPreviewActive());

	// 탭을 떠날 때 Select_Target이 기존 편집기의 모델·본 소유권을 반환한다.
	// 창만 닫히는 마지막 프레임에는 선택된 캐릭터 편집기에 입력 해제를 전달한다.
	auto* characterEditor = sequencer && shell && shell->Get_SelectedTarget() == COMPOSITION_WORKBENCH_TARGET::CHARACTER
								? m_ActionWorkbenches.Character()
								: nullptr;

	if (v1 || v2 || characterEditor)
	{
		Update_EffectAuthoringTools(dt, v1, v2);
	}

	if (boss || pattern || composition || animationEditor)
	{
		Update_ValtanWorkbenchRequests();
	}

	if (composition)
	{
		Update_SequencerPreview();
	}

	if (m_ValtanCinematicPreviewActive || (sequencer && shell && shell->Uses_ValtanSession() && animation &&
										   animation->Get_ValtanCompositionPreviewState().bPlaying))
	{
		m_ValtanCinematicPreviewActive = Sample_ValtanCinematic();
	}

	if (characterEditor)
	{
		characterEditor->Update(
			dt,
			IsHubVisible() && IsWindowVisible(DEBUG_TOOL::SEQUENCER) && InputOwner() == DEBUG_TOOL::SEQUENCER);
	}

	if (Needs_EditorFrame(DEBUG_TOOL::WORLD_OBJECT) ||
		(m_pWorldObjectTool && m_pWorldObjectTool->Has_ActivePreviewOrRequest()))
	{
		Update_WorldObjectAuthoring(dt);
	}

	if (Needs_EditorFrame(DEBUG_TOOL::CAMERA))
	{
		Update_Camera(dt);
	}

	if (m_AuthoringPreview.Is_RecoveryCameraPlaying())
	{
		m_AuthoringPreview.Update_RecoveryCamera(
			dt,
			m_ValtanCinematicPreviewActive,
			m_ActionWorkbenches,
			*this,
			m_Presentation.Find_RaidPlayer());
	}
}

// 발탄 보스 워크벤치에 보스 창과 로직·패턴 창의 표시 여부를 따로 전달해 현재 열린 패널에 맞춰 갱신한다.
void CDevTool_Manager::Update_ValtanBoss()
{
	if (nullptr != m_ActionWorkbenches.ValtanBoss())
	{
		// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.ValtanBoss.Update");
		m_ActionWorkbenches.ValtanBoss()->Update(
			IsHubVisible() && IsWindowVisible(DEBUG_TOOL::VALTAN_BOSS),
			IsHubVisible() && IsWindowVisible(DEBUG_TOOL::VALTAN_LOGIC_PATTERN));
	}
}

// 맵 도구를 fTimeDelta만큼 갱신한다. 허브와 창이 보이고 맵이 현재 입력 소유자일 때만 편집 입력을 전달한다.
#ifdef _DEBUG
void CDevTool_Manager::Update_Map(f32_t fTimeDelta)
{
	if (nullptr != m_ToolWorkspace.Find_Map())
	{
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Map.Update");
			m_ToolWorkspace.Find_Map()->Update(
				fTimeDelta,
				IsHubVisible() && IsWindowVisible(DEBUG_TOOL::MAP) && DEBUG_TOOL::MAP == InputOwner());
		}
	}
}
#endif

void CDevTool_Manager::Update_ValtanPreviewClaim()
{
	// 판단 1. Composition의 일회성 점유 요청은 저작 세션이 확정한다.
	// Animation_Tool 갱신 전에 소비해 다른 도구 연결에서 복귀한 preview가 한 프레임 더 멈추지 않게 한다.
	if (nullptr != m_ActionWorkbenches.Valtan() && m_ActionWorkbenches.Valtan()->Consume_PreviewOwnerClaimRequest())
	{
		if (IsHubVisible() && IsWindowVisible(DEBUG_TOOL::SEQUENCER) && nullptr != m_ActionWorkbenches.Sequencer() &&
			m_ActionWorkbenches.Sequencer()->Uses_ValtanSession())
		{
			Stop_CompositionPreview(m_AuthoringPreview.Get_Owner());
			// 발탄 세션은 Boss 카테고리에서만 열리므로 입력 소유자는 공용 시퀀서다.
			SetInputOwner(DEBUG_TOOL::SEQUENCER);
			m_strToolStatus = "Sequencer reclaimed viewport/preview input.";
		}
		else
		{
			m_strToolStatus = "Preview-owner claim rejected because the Valtan Sequencer session is not visible.";
		}
	}
}

void CDevTool_Manager::Update_Animation(f32_t fTimeDelta)
{
	// 판단 1. 발탄 합성 미리보기 재생 여부와 애니메이션 도구 입력 소유권을 확인해 fTimeDelta와 미리보기 갱신 여부를 전달한다.
	if (nullptr != m_ToolWorkspace.Find_Animation())
	{
		const bool_t bValtanClockActive =
			m_ToolWorkspace.Find_Animation()->Get_ValtanCompositionPreviewState().bPlaying;
		const bool_t bAnimationPreviewOwned =
			(IsWindowVisible(DEBUG_TOOL::ANIMATION) && DEBUG_TOOL::ANIMATION == InputOwner()) ||
			(IsWindowVisible(DEBUG_TOOL::SEQUENCER) && m_ActionWorkbenches.Sequencer() &&
			 ((m_ActionWorkbenches.Sequencer()->Is_BossSelected() && DEBUG_TOOL::SEQUENCER == InputOwner()) ||
			  (m_ActionWorkbenches.Sequencer()->Get_SelectedTarget() == COMPOSITION_WORKBENCH_TARGET::SEQUENCE &&
			   DEBUG_TOOL::SEQUENCER_BENCHMARK == InputOwner()))) ||
			(IsWindowVisible(DEBUG_TOOL::SEQUENCER_BENCHMARK) && DEBUG_TOOL::SEQUENCER_BENCHMARK == InputOwner()) ||
			(m_AuthoringPreview.Get_Owner() != DEBUG_TOOL::NONE && !bValtanClockActive);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Animation.Update");
			m_ToolWorkspace.Find_Animation()->Update(fTimeDelta, IsHubVisible() && bAnimationPreviewOwned);
		}
	}
}

void CDevTool_Manager::Update_ValtanEffectGraphRefresh()
{
	// 판단 1. Composition Save receipt는 Developer Tools 표시나 Render 호출과 관계없이 전달한다.
	// Effect Tool이 아직 없으면 Workbench의 요청을 소비하지 않고 대기시킨다.
	if (nullptr != m_ActionWorkbenches.Valtan() && nullptr != m_ToolWorkspace.Find_Effect())
	{
		string ExpectedValtanSourceRevision;

		if (m_ActionWorkbenches.Valtan()->Consume_EffectGraphRefreshRequest(ExpectedValtanSourceRevision))
		{
			m_ToolWorkspace.Find_Effect()->Request_ValtanGraphRefresh(ExpectedValtanSourceRevision);
		}
	}
}

// Update_AuthoringPreviews는 도구 표시·재생 소유권·대기 요청에 따라 이 프레임을 진행한다.
// 1. 열린 문서의 Resources와 Collider 표시를 갱신한다. 경로는 워크벤치의 두 문서를 호출 중에만 빌린다.
// 2. 각 경로에서 Play·Stop·Seek 등을 소비한다. routeStatus에는 상태 문구를 받을 재생 소유자가 남는다.
// 3. 입력이 없어도 현재 시각을 샘플해 배우·카메라·이펙트와 편집기의 표시 시간을 맞춘다.
void CDevTool_Manager::Update_SequencerPreview()
{
	const auto routes = m_ActionWorkbenches.Get_SequencerPreviewRoutes();

	Update_CompositionResources(routes);
	m_AuthoringPreview.Update_CompositionColliders(routes, *m_pKoukuRaidPlayback, m_Presentation.Find_RaidPlayer());

	SEQUENCER_PREVIEW_STATUS routeStatus;

	if (!m_pKoukuRaidPlayback->Has_ActiveGate())
	{
		m_bKoukuLocalPreviewStopRequested = false;
	}

	// 판단 1. routes에는 개별 적용 대상이 들어 있다. Update_SequencerPreviewRoute 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& route : routes)
	{
		Update_SequencerPreviewRoute(route, routeStatus);
	}

	Sample_SequencerPreview(routes, routeStatus);
}

// 카메라 도구를 fTimeDelta만큼 갱신한다.
void CDevTool_Manager::Update_Camera(f32_t fTimeDelta)
{
	// 판단 1. 허브·카메라 창 표시와 입력 소유권을 함께 확인한다.
	if (nullptr != m_ToolWorkspace.Find_Camera())
	{
		// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Camera.Update");
		m_ToolWorkspace.Find_Camera()->Update(
			fTimeDelta,
			IsHubVisible() && IsWindowVisible(DEBUG_TOOL::CAMERA) && DEBUG_TOOL::CAMERA == InputOwner());
	}
}

// 현재 레벨의 디버그 카메라를 이펙트 저작 도구에 연결하고 열려 있는 V1·V2 편집기와 캐릭터 워크벤치에 필요한 갱신을 실행한다.
void CDevTool_Manager::Update_EffectAuthoringTools(f32_t fTimeDelta, bool v1, bool v2)
{
	if (v1 || v2 || m_ActionWorkbenches.Character())
	{
		shared_ptr<CCamera_Free> effectCamera;
		const LEVEL effectLevel = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

		// 판단 1. 캐릭터 선택과 레이드 아레나는 이펙트 미리보기에 제공할 대상이 다르다. 현재 레벨을 확인하고 그 레벨의 표현 객체를 사용한다.
		if (effectLevel == LEVEL::CHARACTER_SELECT)
		{
			if (auto* arena = CLevel_CharacterSelect::Get_Active())
			{
				effectCamera = arena->Get_DebugCamera();
			}
		}
		else if (effectLevel == LEVEL::VALTAN_ARENA)
		{
			if (auto* arena = CLevel_ValtanArena::Get_Active())
			{
				effectCamera = arena->Get_DebugCamera();
			}
		}
		else if (effectLevel == LEVEL::KOUKUSAYDON_ARENA)
		{
			if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
			{
				effectCamera = arena->Get_DebugCamera();
			}
		}

		if (m_ActionWorkbenches.Character())
		{
			m_ActionWorkbenches.Character()->Set_Camera(effectCamera);
		}

		if (v2)
		{
			Update_EffectV2(fTimeDelta, effectCamera);
		}

		if (v1)
		{
			Update_EffectV1(fTimeDelta, effectCamera);
		}
	}
}

void CDevTool_Manager::Update_EffectV2(f32_t fTimeDelta, const shared_ptr<CCamera_Free>& effectCamera)
{
	// 판단 1. 이펙트 편집 도구에 저작 카메라를 전달하고 경과 시간과 현재 입력 소유 여부로 작업공간을 갱신한다.
	if (m_ToolWorkspace.Find_EffectV2())
	{
		m_ToolWorkspace.Find_EffectV2()->Set_AuthoringCamera(effectCamera);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(),
			// "ImGui.Tool.EffectV2.Update_AuthoringWorkspace");
			m_ToolWorkspace.Find_EffectV2()->Update_AuthoringWorkspace(
				fTimeDelta,
				IsHubVisible() && IsWindowVisible(DEBUG_TOOL::EFFECT_V2) && InputOwner() == DEBUG_TOOL::EFFECT_V2);
		}
	}
}

void CDevTool_Manager::Update_EffectV1(f32_t fTimeDelta, const shared_ptr<CCamera_Free>& effectCamera)
{
	if (m_ToolWorkspace.Find_Effect())
	{
		vector<CEffect_Tool::CLASS_MOVIE_RESOURCE_ROW> movies;

		if (auto* level = CLevel_CharacterSelect::Get_Active();
			level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
		{
			// 판단 1. movies에 넣을 값은 level->Get_ClassMovieOptions()의 각 항목에서 가져온다.
			for (const auto& option : level->Get_ClassMovieOptions())
			{
				movies.push_back({option.classId, option.label});
			}
		}

		m_ToolWorkspace.Find_Effect()->Set_ClassMovieResources(std::move(movies));

		m_ToolWorkspace.Find_Effect()->Set_AuthoringCamera(effectCamera);
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(),
			// "ImGui.Tool.EffectV1.Update_AuthoringWorkspace");
			m_ToolWorkspace.Find_Effect()->Update_AuthoringWorkspace(fTimeDelta, Has_EffectWorkspaceInput());
		}
		{
			// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.EffectV1.Update");
			m_ToolWorkspace.Find_Effect()->Update(fTimeDelta);
		}

		// 판단 2. 원본 열기와 미저장 확인은 독립 V1 편집기에서 처리한다. 타임라인은 공용 패널이 계속 그린다.
		if (m_ToolWorkspace.Find_Effect()->Consume_EffectSourceEditorRequest())
		{
			(void)Open_DebugTool(DEBUG_TOOL::EFFECT);
		}

		EFFECT_RESOURCE_KEY ResourceKey;

		if (m_ToolWorkspace.Find_Effect()->Consume_TypedEffectResourceOpenRequest(ResourceKey))
		{
			const bool_t bOpened = ResourceKey.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT
									   ? m_ToolWorkspace.Find_Effect()->Open_AuthoringResource(ResourceKey)
									   : SUCCEEDED(Open_DebugTool(DEBUG_TOOL::EFFECT_V2)) &&
											 m_ToolWorkspace.Find_EffectV2()->Open_Resource(ResourceKey);

			m_strToolStatus = bOpened ? "Opened the selected resource in its typed Effect owner."
									  : "The typed Effect owner preserved its current draft; inspect the owner status.";
		}

		// Effect 파일의 저장과 Pattern occurrence 추가를 분리하고 기존 Composition 소유자에게 전달한다.
		string strEffectPatternId;
		string strPatternEffectAssetId;

		if (m_ToolWorkspace.Find_Effect()->Consume_ValtanPatternEffectAppendRequest(
				strEffectPatternId,
				strPatternEffectAssetId))
		{
			bool_t bAppended = false;
			string strAppendStatus;

			if (SUCCEEDED(Prepare_DebugTool(DEBUG_TOOL::SEQUENCER)) && m_ActionWorkbenches.Valtan())
			{
				bAppended = m_ActionWorkbenches.Valtan()->Append_SavedEffectToPattern(
					strEffectPatternId,
					strPatternEffectAssetId,
					strAppendStatus);

				if (bAppended && m_ActionWorkbenches.Sequencer())
				{
					m_ActionWorkbenches.Sequencer()->Open(
						COMPOSITION_WORKBENCH_TARGET::BOSS,
						COMPOSITION_WORKBENCH_BOSS::VALTAN);
					Set_DebugToolVisible(DEBUG_TOOL::SEQUENCER, true);
				}
			}
			else
			{
				strAppendStatus = "The Valtan Composition owner could not initialize. The saved Effect was preserved.";
			}

			m_ToolWorkspace.Find_Effect()->Set_ValtanPatternEffectAppendStatus(bAppended, strAppendStatus);
			m_strToolStatus = strAppendStatus;
		}

		string movieClassId;

		if (m_ToolWorkspace.Find_Effect()->Consume_ClassMovieEditorRequest(movieClassId))
		{
			auto* level = CLevel_CharacterSelect::Get_Active();
			bool opened = false;

			if (level && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
			{
				const auto& options = level->Get_ClassMovieOptions();
				const auto option = std::ranges::find(options, movieClassId, &CHARACTER_SELECT_MOVIE_OPTION::classId);

				if (option != options.end() && SUCCEEDED(Open_DebugTool(DEBUG_TOOL::SEQUENCER)) &&
					level->Select_ClassMovieCategory(static_cast<size_t>(std::distance(options.begin(), option))))
				{
					m_ActionWorkbenches.Sequencer()->Open(COMPOSITION_WORKBENCH_TARGET::MOVIE);
					SetInputOwner(DEBUG_TOOL::SEQUENCER);
					opened = true;
				}
			}

			m_strToolStatus = opened ? "Opened the selected class movie timeline."
									 : "Enter Character Select from Lobby before opening a class movie timeline.";
		}
	}
}

void CDevTool_Manager::Update_ValtanWorkbenchRequests()
{
	if (nullptr != m_ActionWorkbenches.ValtanBoss())
	{
		if (m_ActionWorkbenches.ValtanBoss()->Consume_LogicPatternOpenRequest())
		{
			(void)Open_DebugTool(DEBUG_TOOL::VALTAN_LOGIC_PATTERN);
		}

		CAMERA_TOOL_OPEN_REQUEST cameraRequest;

		if (m_ActionWorkbenches.ValtanBoss()->Consume_CameraToolOpenRequest(cameraRequest))
		{
			if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::CAMERA)) && nullptr != m_ToolWorkspace.Find_Camera())
			{
				(void)m_ToolWorkspace.Find_Camera()->Open_Cue(cameraRequest);
			}
		}

		EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST effectRequest;

		if (m_ActionWorkbenches.ValtanBoss()->Consume_EffectToolOpenRequest(effectRequest))
		{
			if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::EFFECT)) && nullptr != m_ToolWorkspace.Find_Effect())
			{
				const bool_t bOpened = m_ToolWorkspace.Find_Effect()->Open_ValtanProductEffect(effectRequest);

				m_strToolStatus = bOpened ? "Opened the exact Valtan Product Effect in Effect Tool."
										  : "Effect Tool opened, but the exact Product occurrence needs attention.";
			}
		}
	}

	// 판단 1. Workbench의 일회성 연결 요청을 기존 Effect·Camera 소유자에게 전달한다.
	// 새 런타임 객체 경로를 만드는 대신 제품에서 쓰는 stable 요청을 소비한다.
	if (nullptr != m_ToolWorkspace.Find_Animation())
	{
		EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST effectRequest;

		if (m_ToolWorkspace.Find_Animation()->Consume_EffectToolOpenRequest(effectRequest))
		{
			if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::EFFECT)) && nullptr != m_ToolWorkspace.Find_Effect())
			{
				const bool_t bOpened = m_ToolWorkspace.Find_Effect()->Open_ValtanProductEffect(effectRequest);

				m_strToolStatus = bOpened ? "Opened the Sequencer Product Effect in Effect Tool."
										  : "Effect Tool opened, but the Sequencer occurrence needs attention.";
			}
		}

		CAMERA_TOOL_OPEN_REQUEST cameraRequest;

		if (m_ToolWorkspace.Find_Animation()->Consume_CameraToolOpenRequest(cameraRequest))
		{
			if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::CAMERA)) && nullptr != m_ToolWorkspace.Find_Camera())
			{
				const bool_t bOpened = m_ToolWorkspace.Find_Camera()->Open_Cue(cameraRequest);

				m_strToolStatus = bOpened ? "Opened the Sequencer camera sequence in Camera Tool."
										  : "Camera Tool opened, but the Sequencer cue needs attention.";
			}
		}
	}

	if (nullptr != m_ActionWorkbenches.Valtan())
	{
		m_ActionWorkbenches.Valtan()->Set_AuthoringCommands(*this);
		EFFECT_RESOURCE_KEY resourceKey;

		if (m_ActionWorkbenches.Valtan()->Consume_EffectResourcePreviewRequest(resourceKey) &&
			SUCCEEDED(Open_DebugTool(DEBUG_TOOL::EFFECT)) && nullptr != m_ToolWorkspace.Find_Effect())
		{
			(void)m_ToolWorkspace.Find_Effect()->Preview_EffectResource(resourceKey, m_strToolStatus);
		}

		if (m_ActionWorkbenches.Valtan()->Consume_EffectResourceOpenRequest(resourceKey) &&
			SUCCEEDED(Open_DebugTool(DEBUG_TOOL::EFFECT)) && nullptr != m_ToolWorkspace.Find_Effect())
		{
			const bool opened = m_ToolWorkspace.Find_Effect()->Open_AuthoringResource(resourceKey);

			m_strToolStatus =
				opened ? "Opened the saved Composition resource in its Effect editor."
					   : "Effect editor preserved its draft; finish the pending edit or check its source status.";
		}

		EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST effectRequest;

		if (m_ActionWorkbenches.Valtan()->Consume_EffectToolOpenRequest(effectRequest))
		{
			if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::EFFECT)) && nullptr != m_ToolWorkspace.Find_Effect())
			{
				const bool_t bOpened = m_ToolWorkspace.Find_Effect()->Open_ValtanProductEffect(effectRequest);

				m_strToolStatus = bOpened
									  ? "Opened the exact Sequencer Effect in its owner Tool."
									  : "Effect Tool opened, but the selected Composition occurrence needs attention.";
			}
		}

		CAMERA_TOOL_OPEN_REQUEST cameraRequest;

		if (m_ActionWorkbenches.Valtan()->Consume_CameraToolOpenRequest(cameraRequest))
		{
			if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::CAMERA)) && nullptr != m_ToolWorkspace.Find_Camera())
			{
				const bool_t bOpened = cameraRequest.strCueId.empty()
										   ? (m_ToolWorkspace.Find_Camera()->Open(), true)
										   : m_ToolWorkspace.Find_Camera()->Open_Cue(cameraRequest);

				m_strToolStatus = bOpened ? "Opened the exact Sequencer camera cue."
										  : "Camera Tool opened, but the selected Composition cue needs attention.";
			}
		}

		if (m_ActionWorkbenches.Valtan()->Consume_AnimationToolOpenRequest())
		{
			if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::ANIMATION)) && nullptr != m_ToolWorkspace.Find_Animation())
			{
				(void)m_ToolWorkspace.Find_Animation()->Open_ValtanWorkspace();
				m_strToolStatus = "Opened Animation Clip/Sequence Intake beside the Valtan session in Sequencer.";
			}
		}

		m_ActionWorkbenches.Valtan()->Set_PreviewOwnerActive(
			IsHubVisible() && IsWindowVisible(DEBUG_TOOL::SEQUENCER) && nullptr != m_ActionWorkbenches.Sequencer() &&
			m_ActionWorkbenches.Sequencer()->Uses_ValtanSession() &&
			InputOwner() ==
				(m_ActionWorkbenches.Sequencer()->Get_SelectedTarget() == COMPOSITION_WORKBENCH_TARGET::SEQUENCE
					 ? DEBUG_TOOL::SEQUENCER_BENCHMARK
					 : DEBUG_TOOL::SEQUENCER));
	}
}

// Update_SequencerPreview가 호출한다. 선택 카테고리와 무관하게 창의 새로고침을 소비하고,
// 문서마다 들어온 요청을 합쳐 같은 프레임에 공통 설치 목록을 한 번만 읽는다.
void CDevTool_Manager::Update_CompositionResources(span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes)
{
	auto* browser = m_ActionWorkbenches.AnimationBrowser();
	const bool browserRefresh = browser && browser->Consume_ResourceRefreshRequest();
	bool animationRefresh = browserRefresh;
	bool presentationRefresh = false;

	for (const auto& route : compositionRoutes)
	{
		// 판단 1. route.workbench의 멤버 Consume_ResourceRefreshRequest에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!route.workbench)
		{
			continue;
		}

		animationRefresh |= route.workbench->Consume_ResourceRefreshRequest();
		presentationRefresh |= route.workbench->Consume_PresentationResourceRefreshRequest();
	}

	if (presentationRefresh)
	{
		CompositionResourceInventory::Refresh_Presentation(
			m_ActionWorkbenches.CompositionWorkbench(),
			m_Presentation.Profiles,
			m_Presentation.Lights);
	}

	if ((browserRefresh || presentationRefresh) && m_ActionWorkbenches.Valtan())
	{
		vector<string> lights;

		// 판단 2. lights에 넣을 값은 m_Presentation.Lights.Get_Resources()의 각 항목에서 가져온다.
		for (const auto& light : m_Presentation.Lights.Get_Resources())
		{
			lights.push_back(light.strLightResourceId);
		}

		m_ActionWorkbenches.Valtan()->Set_EnvironmentResources(
			m_Presentation.Profiles.Collect_ProfileIds(),
			std::move(lights));
	}

	if (!animationRefresh)
	{
		return;
	}

	auto& workbench = m_ActionWorkbenches.CompositionWorkbench();

	if (FAILED(Ensure_AnimationPreview()))
	{
		m_strToolStatus = "Animation preview backend could not initialize for Resources.";
		workbench.Set_AnimationResources({}, m_strToolStatus, {}, m_strToolStatus, false);

		if (browser)
		{
			browser->Refresh_AnimationResourceView(false, m_strToolStatus);
		}

		return;
	}

	CompositionResourceInventory::Refresh_Animations(*m_ToolWorkspace.Find_Animation(), workbench, browser);
}

void CDevTool_Manager::Update_WorldObjectAuthoring(f32_t fTimeDelta)
{
	// 판단 1. 월드 오브젝트 창이 입력을 소유하는지 전달해 갱신하고 서버 재생 요청이 있으면 충돌하는 로컬 미리보기를 멈춘 뒤 쿠크 보스 워크벤치로 넘긴다.
	if (m_pWorldObjectTool)
	{
		// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.WorldObjects.Update");
		m_pWorldObjectTool->Update(
			fTimeDelta,
			IsHubVisible() && IsWindowVisible(DEBUG_TOOL::WORLD_OBJECT) && DEBUG_TOOL::WORLD_OBJECT == InputOwner());
	}

	if (m_pWorldObjectTool)
	{
		string patternId, status;
		uint32_t sourceRevision = 0u;

		if (m_pWorldObjectTool->Consume_ServerPlayRequest(patternId, sourceRevision))
		{
			if (SUCCEEDED(Prepare_DebugTool(DEBUG_TOOL::KOUKU_SAYDON_BOSS)) && m_ActionWorkbenches.KoukuBoss())
			{
				if (m_ActionWorkbenches.KoukuBoss()->Play_PatternById(patternId, sourceRevision, status))
				{
					Stop_CompositionPreview(m_AuthoringPreview.Get_Owner());
				}
			}
			else
			{
				status = "KoukuSaydon Boss Tool could not prepare Server collision playback.";
			}

			m_pWorldObjectTool->Set_ServerPlayStatus(std::move(status));
		}

		if (m_pWorldObjectTool->Consume_ServerStopRequest())
		{
			if (m_ActionWorkbenches.KoukuBoss())
			{
				(void)m_ActionWorkbenches.KoukuBoss()->Cancel_PlayPreparation(status);
			}

			(void)CKoukuSaydonPatternTestService::Get().Stop(status);
			m_pWorldObjectTool->Set_ServerPlayStatus(std::move(status));
		}

		m_pWorldObjectTool->Set_ServerPlayPreparationPending(
			m_ActionWorkbenches.KoukuBoss() && m_ActionWorkbenches.KoukuBoss()->Is_PlayPreparationPending());
	}

	Refresh_WorldObjectResources();
}

bool CDevTool_Manager::Play_RecoveryCameraPreview(
	const string& effectId, const string& cameraId, const float4x4_t& root, string& status)
{
	return m_AuthoringPreview.Preview_RecoveryCamera(
		effectId,
		cameraId,
		root,
		status,
		{m_ActionWorkbenches, m_SequencePlayback, m_ToolWorkspace, m_Presentation.Find_RaidPlayer()},
		m_pDevice.Get(),
		m_pContext.Get());
}

NS_END
