#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"

// 발탄 패턴·전투 흐름의 편집 화면과 저장·게시를 처리하고 Server 시험 재생의 준비·요청·상태 조회를 연결한다.

#include "imgui.h"
#include "ValtanBossTool.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "BalanceTool.h"
#include "CombatHUDViewModel.h"
#include "Effect_Tool.h"
#include "Level_ValtanArena.h"
#include "ClientDeveloperTools.h"
#include "NetworkManager.h"
#include "PlayerCommandSink.h"
#include "ProjectDataRoot.h"
#include "ValtanPatternTestService.h"
#include "ValtanPatternFlowService.h"
#include "ValtanPatternSoundCueDocument.h"
#include "ValtanTuningCommandService.h"
#include <bcrypt.h>
#include <cctype>
#include <cstdio>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(Client)

//MainApp이 생성한다. 명령 sink의 공유 수명을 유지하고 BalanceTool은 생성자에서 차용한다.
// 생성 위치 · CActionWorkbenchSessions::Ensure_ValtanBoss(ActionWorkbenchSessions.cpp)에서 이 형식의 소유 객체를 생성한다.
CValtanBossTool::CValtanBossTool(shared_ptr<IPlayerCommandSink> CommandSink, CBalanceTool* const pBalanceTool)
	: m_pCommandSink(std::move(CommandSink)), m_pBalanceTool(pBalanceTool)
{
}

optional<BOSS_TIMELINE_SELECTION> CValtanBossTool::Consume_TimelineOpenRequest()
{
	return std::exchange(m_TimelineRequest, nullopt);
}

void CValtanBossTool::Set_TimelineOpenStatus(string status)
{
	m_strStatus = std::move(status);
}

//MainApp의 도구 선택·Workbench 연결에서 창을 열고 최초 graph 로드만 요청한다.
void CValtanBossTool::Open()
{
	m_bOpen = true;
	m_bFocusPending = true;

	if (!m_bGraphLoadAttempted)
	{
		(void)Reload_Graph();
	}
}

void CValtanBossTool::Open_PatternFlow()
{
	Open();
	m_bSelectPatternFlowTab = true;
}

// Play Pattern Flow는 현재 순서/HP draft를 값으로 고정해 기존 Server Flow로 제출한다.
// 패턴 정의와 연출은 Server 활성 세대를 유지하고, 전역 Publish/활성화 없이 이번 실행의 선택 조건만 바꾼다.
bool_t CValtanBossTool::Start_BattlePatterns(string& status)
{
	if ((!m_bGraphLoadAttempted || !m_bGraphReady) && !Reload_Graph())
	{
		status = m_strStatus;
		return false;
	}

	if (!Can_MutateCanonicalGraph(status) ||
		Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Play Pattern Flow", status))
	{
		return false;
	}

	LostArk::Shared::VALTAN_BATTLE_PREVIEW_WIRE preview;
	string previewRevision;

	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanDraftGeneration에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !m_pBalanceTool->Get_ValtanBattlePatternsPreview(preview, previewRevision, status))
	{
		return false;
	}

	const auto* saved = m_FlowDocument.Get_SavedDefaultFlow();

	if (!saved || saved->Slots.empty() || m_FlowDocument.Is_Dirty() || m_FlowDocument.Has_ExternalConflict())
	{
		status = "Load the saved Pattern inventory first; unrelated Ordered Sequence edits were preserved.";
		return false;
	}

	if (!m_FlowDocument.Verify_SourceRevision(status))
	{
		return false;
	}

	auto* arena = CLevel_ValtanArena::Get_Active();

	// 판단 2. arena의 멤버 Has_DebugValtanBoss에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!arena)
	{
		status = "Play Pattern Flow requires Valtan Arena.";
		return false;
	}

	auto& flowService = CValtanPatternFlowService::Get();
	flowService.Update();

	if (m_PlayPreparation || CValtanPatternTestService::Get().Has_PlaybackOwnership() ||
		flowService.Has_PlaybackOwnership())
	{
		status = "Another Valtan playback or preparation owns the command.";
		return false;
	}

	PLAY_PREPARATION pending;
	CValtanPatternSoundSourceReadAdmission soundAdmission;
	const bool admitted =
		arena->Has_DebugValtanBoss()
			? Acquire_ServerPlaybackAdmission(pending.revision, pending.sound, soundAdmission, status, false, true)
			: (Get_PatternFlowPreviewRevision(pending.revision, status) &&
			   soundAdmission.Acquire(pending.sound, status));

	if (!admitted)
	{
		return false;
	}

	pending.battleFlow = *saved;
	pending.battleFlow->strFlowId = LostArk::Shared::VALTAN_BATTLE_PATTERNS_FLOW_ID;
	pending.battlePreview = std::move(preview);
	pending.flowSourceRevision = std::move(previewRevision);
	pending.battleDocumentRevision = m_FlowDocument.Get_SourceRevision();
	pending.battleDraftGeneration = m_pBalanceTool->Get_ValtanDraftGeneration();
	// HP 기믹과 후속 Pattern도 동일한 정의로 실행한다. 기존 전체 준비 owner를 재사용한다.
	pending.preparationPatternIds = Build_AdmittedPatternIds();

	// 판단 3. pending.preparationPatternIds에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (pending.preparationPatternIds.empty())
	{
		status = "Pattern Flow has no admitted resources to prepare.";
		return false;
	}

	for (const auto& id : pending.preparationPatternIds)
	{
		if (!Find_Pattern(id))
		{
			status = "Pattern Flow resource inventory is incomplete: " + id;
			return false;
		}
	}

	pending.patternId = pending.preparationPatternIds.front();
	pending.worldGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();
	pending.startTick = GetTickCount64();
	bool_t bossReady = false;

	if (!arena->Debug_EnsureValtanBossForPlay(bossReady, status, true))
	{
		return false;
	}

	arena->Debug_ResetCompletePlayPreparation();
	m_PlayPreparation = std::move(pending);
	m_bBattleStopAfterAdmission = false;
	m_bRepeat = false;
	m_strRepeatPatternId.clear();
	m_bPreparationTerminal = false;
	m_strPreparationPatternId = m_PlayPreparation->patternId;
	status = m_strPreparationStatus = m_strStatus =
		"Preparing Pattern Flow preview; current order and HP settings are pinned. Server playback has not started.";

	return true;
}

//제출 전 Stop은 자원 준비만 취소한다. Start 응답 대기 중 Stop은 승인 후 같은 Flow에 전달한다.
bool_t CValtanBossTool::Stop_BattlePatterns(string& status)
{
	// 판단 1. 준비 중인 전투 흐름은 서버에 제출하기 전이므로 자원 준비를 취소하면 된다. 이미 시작 요청을 보낸 흐름은
	// 승인된 회차가 생긴 뒤 중지한다.
	if (m_PlayPreparation && m_PlayPreparation->battleFlow)
	{
		Cancel_PlayPreparation("Battle Patterns Stop requested.");
		status = m_strStatus;
		return true;
	}

	auto& service = CValtanPatternFlowService::Get();
	service.Update();

	if (service.Has_PendingStart() &&
		service.Get_PendingStart().Request.strFlowId == LostArk::Shared::VALTAN_BATTLE_PATTERNS_FLOW_ID)
	{
		m_bBattleStopAfterAdmission = true;
		status = m_strStatus = "Stop queued until the Battle Patterns Start verdict arrives.";
		return true;
	}

	if (service.Get_Snapshot().strFlowId != LostArk::Shared::VALTAN_BATTLE_PATTERNS_FLOW_ID)
	{
		status = "No Battle Patterns playback is owned by this tool.";
		return false;
	}

	const bool result = service.Stop_AfterCurrent(status);

	m_strStatus = status;

	return result;
}

void CValtanBossTool::Open_LogicPattern()
{
	m_bLogicPatternOpen = true;
	m_bLogicPatternFocusPending = true;

	if (!m_bGraphLoadAttempted)
	{
		(void)Reload_Graph();
	}
}

// 외부 패널에서 열어야 하는 로직 패턴 요청의 대상을 한 번 소비한다.
bool_t CValtanBossTool::Consume_LogicPatternOpenRequest()
{
	if (!m_bLogicPatternOpenRequest)
	{
		return false;
	}

	m_bLogicPatternOpenRequest = false;

	return true;
}

//Workbench는 시간 표시만 요청한다. 수신 큐나 recovery를 구동하지 않고 이미 승인된 receipt를
//차용하며, 저장/Reload가 새 Encounter를 가져왔으면 기존 Server occurrence에 그 길이를 섞지 않는다.
// 직접 호출 · CValtanActionWorkbench::Synchronize_ServerPatternPlayback(ValtanActionWorkbench_Preview.cpp)
const Client::CEncounterPatternReference* CValtanBossTool::Get_PatternTimingReference(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision) const
{
	const CNetworkManager& Network = CNetworkManager::Get();

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_EncounterReference.Is_Ready() || !m_EncounterTimingArtifactRevision.Is_Valid() ||
		!Network.Is_PresentationRevisionAvailable(ExpectedRevision))
	{
		return nullptr;
	}

	const auto& State = Network.Get_GameplayRevisionState();
	const VALTAN_PRESENTATION_GENERATION_RECEIPT* pReceipt = &State.BootstrapPresentationReceipt;

	if (!State.hasBootstrapPresentationRevision || ExpectedRevision != State.BootstrapPresentationRevision)
	{
		const auto Found = std::find_if(
			State.AvailablePresentationReceipts.begin(),
			State.AvailablePresentationReceipts.end(),
			[&ExpectedRevision](const VALTAN_PRESENTATION_GENERATION_RECEIPT& Receipt)
			{
				return Receipt.ServerGameplayRevision == ExpectedRevision;
			});

		if (Found != State.AvailablePresentationReceipts.end())
		{
			pReceipt = &*Found;
		}
		//명시 receipt가 없는 입장 시점 alias는 Network와 동일하게 검증된 bootstrap closure를 사용한다.
	}

	const auto Artifact = std::find_if(
		pReceipt->Artifacts.begin(),
		pReceipt->Artifacts.end(),
		[](const VALTAN_PRESENTATION_GENERATION_ARTIFACT_RECEIPT& Value)
		{
			return Value.strRelativePath == "Data/Encounters/Valtan/ValtanEncounter.json";
		});

	if (Artifact == pReceipt->Artifacts.end() || Artifact->Revision != m_EncounterTimingArtifactRevision)
	{
		return nullptr;
	}

	return &m_EncounterReference;
}

//MainApp 프레임에서 준비 작업을 먼저 진행한다. 표시 중인 창은 live 관찰을 갱신하고 Boss 창의 Repeat만 별도 처리한다.
// 직접 호출 · CDevTool_Manager::Update_ValtanBoss(AuthoringPreviewUpdate.cpp)
void CValtanBossTool::Update(const bool_t bValtanBossToolVisible, const bool_t bLogicPatternVisible)
{
	Update_PlayPreparation();

	if (m_PlayPreparation)
	{
		return;
	}

	if ((!bValtanBossToolVisible || !m_bOpen) && (!bLogicPatternVisible || !m_bLogicPatternOpen))
	{
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
		return;
	}

	if (m_bCanonicalReloadRetryPending && ImGui::GetTime() >= m_dNextCanonicalReloadRetrySeconds)
	{
		(void)Reload_Graph();
	}

	Synchronize_LiveSelection();
	Update_LogicFlowObservation();
	Refresh_PresentationFreshness();

	// 판단 1. Logic Pattern만 열린 경우에도 graph·복제 커서는 관찰하되, 숨겨진 Boss 창의 Repeat는 이어가지 않는다.
	//제출 전 자원 준비는 이 분기 앞 Update_PlayPreparation에서 별도로 처리한다.
	if (!bValtanBossToolVisible || !m_bOpen)
	{
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
		return;
	}

	Update_PlayRepeat();
}

void CValtanBossTool::Render()
{
	if (!m_bOpen)
	{
		return;
	}

	if (!m_bGraphLoadAttempted)
	{
		(void)Reload_Graph();
	}

	// 게임 캡처와 같은 viewport에 매 프레임 고정해 이전 외부 창 배치도 복구한다.
	// 크기 조절·접기·편집 focus는 유지하고 게임 밖으로의 이동과 docking만 막는다.
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	const ImVec2 available((std::max)(1.f, viewport->WorkSize.x - 32.f), (std::max)(1.f, viewport->WorkSize.y - 32.f));
	ImGui::SetNextWindowViewport(viewport->ID);
	ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 16.f, viewport->WorkPos.y + 16.f), ImGuiCond_Always);
	ImGui::SetNextWindowSizeConstraints(
		ImVec2((std::min)(480.f, available.x), (std::min)(320.f, available.y)),
		available);
	ImGui::SetNextWindowSize(
		ImVec2((std::min)(980.f, available.x), (std::min)(690.f, available.y)),
		ImGuiCond_FirstUseEver);
	constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove;

	if (m_bFocusPending)
	{
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
		ImGui::SetNextWindowFocus();
		m_bFocusPending = false;
	}

	if (!ImGui::Begin("Valtan Boss Tool", &m_bOpen, flags))
	{
		ImGui::End();
		return;
	}

	ImGui::TextDisabled("Repeat Patterns, HP mechanics, and Server pattern playback.");

	if (ImGui::BeginTabBar("##bossToolTabs"))
	{
		// 주 편집은 반복/HP Flow다. 기존 유한 순서 저작은 별도 탭으로 보존한다.
		const ImGuiTabItemFlags FlowFlags =
			m_bSelectPatternFlowTab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;

		// 판단 1. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
		if (ImGui::BeginTabItem("Pattern Flow", nullptr, FlowFlags))
		{
			Render_BattlePatternsTab();
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("All Patterns"))
		{
			Render_BossVerificationTab();
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("Timeline"))
		{
			Render_Timeline();
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("Play"))
		{
			Render_Play();
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("Document"))
		{
			Render_Document();
			ImGui::EndTabItem();
		}

		m_bSelectPatternFlowTab = false;
		ImGui::EndTabBar();
	}

	ImGui::End();
}

// 로직 패턴 그래프를 확인하고 편집할 전용 창을 그린다.
void CValtanBossTool::Render_LogicPatternWindow()
{
	if (!m_bLogicPatternOpen)
	{
		return;
	}

	// 판단 1. 로직 그래프 창을 처음 열 때만 원본 읽기를 시도한다. 매 프레임 다시 불러 편집 중인 그래프와 현재 포커스
	// 요청을 잃지 않게 한다.
	if (!m_bGraphLoadAttempted)
	{
		(void)Reload_Graph();
	}

	ImGui::SetNextWindowPos(ImVec2(52.f, 36.f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(1420.f, 840.f), ImGuiCond_FirstUseEver);

	if (m_bLogicPatternFocusPending)
	{
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
		ImGui::SetNextWindowFocus();
		m_bLogicPatternFocusPending = false;
	}

	if (!ImGui::Begin("Valtan Logic Pattern", &m_bLogicPatternOpen))
	{
		ImGui::End();
		return;
	}

	ImGui::TextDisabled(
		"Read-only blueprint over the Valtan Boss Tool's one admitted Pattern graph and replicated Server cursor.");
	Render_LogicPatternContent();
	ImGui::End();
}

bool_t CValtanBossTool::Play_ServerPattern(const string& strPatternId, string& strOutStatus)
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Pattern Play", strOutStatus))
	{
		return false;
	}

	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strPatternId.empty())
	{
		strOutStatus = "Complete Play requires a stable pattern ID.";
		return false;
	}

	if ((!m_bGraphLoadAttempted || !m_bGraphReady) && !Reload_Graph())
	{
		strOutStatus = m_strStatus.empty() ? "Valtan Boss Tool could not admit the current Valtan graph." : m_strStatus;
		return false;
	}

	if (nullptr == Find_TestPattern(strPatternId))
	{
		strOutStatus = "Pattern is not in the current Server test inventory: " + strPatternId + ".";
		return false;
	}

	m_strSelectedPatternId = strPatternId;

	const bool_t submitted = Submit_SelectedPattern();
	strOutStatus = m_strStatus;

	return submitted;
}

//선택·접속·정본 변경 또는 실패로 준비를 취소하고 결과를 보관한다. 아직 제출하지 않은 Pattern의 Server 중지 명령은 보내지 않는다.
void CValtanBossTool::Cancel_PlayPreparation(const string& reason)
{
	// 판단 1. m_PlayPreparation의 멤버 patternId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_PlayPreparation)
	{
		return;
	}

	m_strPreparationPatternId = m_PlayPreparation->patternId;
	m_PlayPreparation.reset();
	m_bPreparationTerminal = true;
	m_bRepeat = false;
	m_strRepeatPatternId.clear();
	m_strPreparationStatus = m_strStatus = "Complete Play stopped before Server submission. " + reason;

	if (auto* arena = CLevel_ValtanArena::Get_Active())
	{
		arena->Debug_ResetCompletePlayPreparation();
	}
}

bool_t CValtanBossTool::Restart_ServerPattern(const string& strPatternId, string& strOutStatus)
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Pattern Restart", strOutStatus))
	{
		return false;
	}

	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strPatternId.empty())
	{
		strOutStatus = "Select one stable Valtan Pattern before Restart.";
		return false;
	}

	LostArk::Shared::GameplayDataRevision ReplacementRevision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedSoundReceipt;
	string RevisionStatus;
	CValtanPatternSoundSourceReadAdmission SoundAdmission;

	// 판단 2. Restart_ActivePattern도 PinnedSoundReceipt를 사용하므로 먼저 Acquire_ServerPlaybackAdmission의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!Acquire_ServerPlaybackAdmission(ReplacementRevision, PinnedSoundReceipt, SoundAdmission, RevisionStatus))
	{
		strOutStatus = std::move(RevisionStatus);
		return false;
	}

	if (nullptr == Find_TestPattern(strPatternId))
	{
		strOutStatus = "Restart rejected because the selected Pattern is absent from the admitted canonical inventory.";
		return false;
	}

	m_strSelectedPatternId = strPatternId;
	m_bReviveFeedbackPending = false;
	m_strActionFeedback.clear();

	if (!CValtanPatternTestService::Get().Restart_ActivePattern(
			CONSUMER_ID,
			BOSS_PLACEMENT_ID,
			strPatternId,
			ReplacementRevision,
			PinnedSoundReceipt,
			strOutStatus))
	{
		m_strStatus = strOutStatus;
		return false;
	}

	m_bFollowLive = true;
	m_strStatus = strOutStatus;

	return true;
}

bool_t CValtanBossTool::Queue_NextServerPattern(const string& strPatternId, string& strOutStatus)
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Queue Next Pattern", strOutStatus))
	{
		return false;
	}

	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strPatternId.empty())
	{
		strOutStatus = "Next Pattern requires one stable Pattern ID.";
		return false;
	}

	if ((!m_bGraphLoadAttempted || !m_bGraphReady) && !Reload_Graph())
	{
		strOutStatus = m_strStatus.empty() ? "Next Pattern could not admit the current canonical graph." : m_strStatus;
		return false;
	}

	LostArk::Shared::GameplayDataRevision ExpectedRevision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedSoundReceipt;
	string RevisionStatus;
	CValtanPatternSoundSourceReadAdmission SoundAdmission;

	// 판단 2. Service.Can_QueueNextPattern도 ExpectedRevision를 사용하므로 먼저 Acquire_ServerPlaybackAdmission의
	// 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Acquire_ServerPlaybackAdmission(ExpectedRevision, PinnedSoundReceipt, SoundAdmission, RevisionStatus))
	{
		strOutStatus = std::move(RevisionStatus);
		return false;
	}

	const VALTAN_PATTERN_VIEW* const pPattern = Find_TestPattern(strPatternId);

	if (!m_bNextPatternInventoryReady || nullptr == pPattern || !pPattern->bAuthoringMasterManaged ||
		m_NextPatternIds.end() == std::find(m_NextPatternIds.begin(), m_NextPatternIds.end(), strPatternId))
	{
		strOutStatus = "Next Pattern is absent from the current admitted pending inventory: " + strPatternId + ".";
		return false;
	}

	CValtanPatternTestService& Service = CValtanPatternTestService::Get();

	string QueueStatus;

	if (!Service.Can_QueueNextPattern(BOSS_PLACEMENT_ID, ExpectedRevision, QueueStatus))
	{
		strOutStatus = std::move(QueueStatus);
		return false;
	}

	//명시적인 Next 예약이 다음 진행을 결정하므로 자동 Repeat를 해제한다.
	m_bRepeat = false;
	m_strRepeatPatternId.clear();

	const bool_t bQueued = Service.Queue_NextPattern(
		CONSUMER_ID,
		BOSS_PLACEMENT_ID,
		strPatternId,
		ExpectedRevision,
		PinnedSoundReceipt,
		QueueStatus);

	m_strNextPatternStatus = QueueStatus;
	strOutStatus = std::move(QueueStatus);

	return bQueued;
}

bool_t CValtanBossTool::Can_Play_ServerPattern(string& strOutStatus) const
{
	// 판단 1. 게시 중인 세대, 완주 준비, 이미 재생을 소유한 테스트는 새 서버 재생과 겹칠 수 없다. 해당 소유자가
	// 작업을 마치기 전에는 명령을 보내지 않는다.
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Pattern Play", strOutStatus))
	{
		return false;
	}

	if (m_PlayPreparation || CValtanPatternTestService::Get().Has_PlaybackOwnership() ||
		CValtanPatternFlowService::Get().Has_PlaybackOwnership())
	{
		strOutStatus = "Another Valtan playback or preparation owns the command.";
		return false;
	}

	if (const auto* arena = CLevel_ValtanArena::Get_Active(); arena && !arena->Has_DebugValtanBoss())
	{
		LostArk::Shared::GameplayDataRevision revision{};
		VALTAN_PATTERN_SOUND_SOURCE_RECEIPT sound;
		CValtanPatternSoundSourceReadAdmission admission;

		if (!Get_ServerActivePatternRevision(revision, strOutStatus) || !admission.Acquire(sound, strOutStatus))
		{
			return false;
		}

		strOutStatus = "Play Pattern will prepare the Server Valtan before exact presentation admission.";
		return true;
	}

	LostArk::Shared::GameplayDataRevision Revision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT SoundReceipt;
	CValtanPatternSoundSourceReadAdmission SoundAdmission;

	return Acquire_ServerPlaybackAdmission(Revision, SoundReceipt, SoundAdmission, strOutStatus);
}

bool_t CValtanBossTool::Get_ServerActivePatternRevision(
	LostArk::Shared::GameplayDataRevision& OutRevision, string& strOutStatus) const
{
	OutRevision = {};

	if (!Can_MutateCanonicalGraph(strOutStatus))
	{
		return false;
	}

	CValtanTuningCommandService& TuningService = CValtanTuningCommandService::Get();
	TuningService.Update();

	const VALTAN_TUNING_COMMAND_SNAPSHOT& TuningSnapshot = TuningService.Get_Snapshot();

	// 판단 1. 서버 튜닝 명령이 대기 중이면 지금 보이는 리비전은 적용될 최종 상태가 아닐 수 있다. 대기 진단을 돌려주고
	// 패턴 실행 기준으로 확정하지 않는다.
	if (TuningService.Has_PendingCommand())
	{
		strOutStatus =
			"Server Pattern playback is blocked while the latest saved Product candidate has no terminal Server verdict.";

		if (!TuningSnapshot.strStatus.empty())
		{
			strOutStatus += " " + TuningSnapshot.strStatus;
		}

		return false;
	}

	const LostArk::Shared::GameplayDataRevision activeRevision =
		CNetworkManager::Get().Get_GameplayRevisionState().ServerActiveRevision;

	if (!CNetworkManager::Get().Is_Connected() || !activeRevision.Is_Valid())
	{
		strOutStatus = "Complete Play requires one exact Server-active definition revision.";
		return false;
	}

	if (TuningService.Has_GameplaySourceActivationExpectation())
	{
		LostArk::Shared::GameplayDataRevision SavedCandidateRevision{};

		if (!TuningService.Try_GetLatestGameplaySourceServerActiveRevision(SavedCandidateRevision, strOutStatus))
		{
			if (!TuningSnapshot.strCandidateRevision.empty() && !TuningSnapshot.bCandidateIsServerActive)
			{
				strOutStatus += " The published candidate is not the Server-active revision.";
			}

			return false;
		}

		if (SavedCandidateRevision != activeRevision)
		{
			strOutStatus = "The latest saved Product candidate changed while resolving the Server-active revision.";
			return false;
		}

		OutRevision = SavedCandidateRevision;
	}
	else
	{
		OutRevision = activeRevision;
	}

	strOutStatus.clear();

	return true;
}

bool_t CValtanBossTool::Observe_ServerActivePatternRevision(
	LostArk::Shared::GameplayDataRevision& OutRevision, string& strOutStatus) const
{
	OutRevision = {};

	if (!Can_MutateCanonicalGraph(strOutStatus))
	{
		return false;
	}

	const CNetworkManager& Network = CNetworkManager::Get();

	const LostArk::Shared::GameplayDataRevision ActiveRevision =
		Network.Get_GameplayRevisionState().ServerActiveRevision;

	// 판단 1. 현재 연결에서 보고한 유효한 서버 리비전만 관측값으로 채택한다. 연결이 끊어졌을 때 로컬 저장본을 서버
	// 활성본이라고 간주하지 않는다.
	if (!Network.Is_Connected() || !ActiveRevision.Is_Valid())
	{
		strOutStatus = "Server Pattern playback requires one active Server revision.";
		return false;
	}

	OutRevision = ActiveRevision;
	strOutStatus = "Runtime revision observed. Exact Product/Sound admission runs when the command is pressed.";

	return true;
}

bool_t CValtanBossTool::Can_CommitPatternSoundGeneration(string& strOutStatus) const
{
	// 판단 1. 완주 준비나 서버 패턴 테스트가 음향 세대를 고정한 동안에는 사운드 원본을 교체하지 않는다. 한 회차가 재생
	// 도중 서로 다른 큐 세대를 참조하는 것을 막는다.
	if (m_PlayPreparation)
	{
		strOutStatus = "Pattern Sound changes are blocked during Complete Play preparation.";
		return false;
	}

	CValtanPatternTestService& Test = CValtanPatternTestService::Get();

	CValtanPatternFlowService& Flow = CValtanPatternFlowService::Get();
	Test.Update();
	Flow.Update();

	if (Test.Has_PatternSoundMutationBarrier())
	{
		strOutStatus = "Pattern Sound changes are blocked while Complete Play, Restart or Next owns an active request.";
		return false;
	}

	if (Flow.Has_PatternSoundMutationBarrier())
	{
		strOutStatus = "Pattern Sound changes are blocked while Pattern Flow is active.";
		return false;
	}

	strOutStatus.clear();

	return true;
}

bool_t CValtanBossTool::Get_ServerPatternStatus(
	const string& strPatternId, string& strOutStatus, bool_t& bOutInFlight) const
{
	// 판단 1. 조회한 패턴이 현재 준비 대상이면 아직 서버에서 재생을 시작하기 전에도 준비 상태를 표시한다. 준비 중과
	// 최종 성공·실패를 구분해 다른 패턴의 진단이 섞이지 않게 한다.
	if (strPatternId == m_strPreparationPatternId && (m_PlayPreparation || m_bPreparationTerminal))
	{
		strOutStatus = m_strPreparationStatus;
		bOutInFlight = m_PlayPreparation.has_value();
		return true;
	}

	bOutInFlight = false;

	const VALTAN_PATTERN_TEST_SNAPSHOT& snapshot = CValtanPatternTestService::Get().Get_Snapshot();

	if (CONSUMER_ID != snapshot.strConsumerId || strPatternId != snapshot.strPatternId || snapshot.strStatus.empty())
	{
		return false;
	}

	strOutStatus = snapshot.strStatus;
	bOutInFlight = snapshot.Is_InFlight();

	return true;
}

bool_t CValtanBossTool::Get_ServerPatternOptions(vector<SERVER_PATTERN_OPTION>& outOptions, string& strOutStatus)
{
	outOptions.clear();

	if ((!m_bGraphLoadAttempted || !m_bGraphReady) && !Reload_Graph())
	{
		strOutStatus = m_strStatus.empty() ? "Valtan Boss Tool could not admit the current Valtan graph." : m_strStatus;
		return false;
	}

	const auto append = [this, &outOptions](const vector<string>& patternIds)
	{
		// 판단 1. outOptions에 넣을 값은 patternIds의 각 항목에서 가져온다.
		for (const string& patternId : patternIds)
		{
			const VALTAN_PATTERN_VIEW* const pattern = Find_Pattern(patternId);

			// 판단 1-1. pattern의 멤버 strPatternId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (nullptr == pattern)
			{
				continue;
			}

			SERVER_PATTERN_OPTION option;
			option.strPatternId = pattern->strPatternId;
			option.strDisplayName = pattern->strDisplayName;
			outOptions.push_back(std::move(option));
		}
	};

	append(m_TestInventory.CorePatternIds);
	append(m_TestInventory.AnimatorPatternIds);
	append(m_TestInventory.DerivedPatternIds);

	// 판단 2. outOptions에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (outOptions.empty())
	{
		strOutStatus = "The current Valtan graph admitted no Complete Play pattern.";
		return false;
	}

	strOutStatus = Can_MutateValtanView(m_eGraphAdmission)
					   ? "Loaded " + std::to_string(outOptions.size()) + " Server-admitted Complete Play patterns."
					   : "Showing " + std::to_string(outOptions.size()) +
							 " preserved patterns as display-only rows; canonical mutation admission is stale.";

	return true;
}

bool_t CValtanBossTool::Reload_CanonicalGraph(string& strOutStatus)
{
	// Engine::CProfilerScope reloadScope(
	// CGameInstance::Get().Get_Profiler(), "Tool.ValtanBossTool.ReloadCanonicalGraph");
	const bool_t bReloaded = Reload_Graph();
	strOutStatus = m_strStatus.empty() ? (bReloaded ? "Boss canonical graph and test inventory reloaded."
													: "Boss canonical graph reload was rejected.")
									   : m_strStatus;

	return bReloaded;
}

// 직접 호출 · DEVELOPER_ARENA_CONTROLS::Render_ValtanPreset(RaidArenaControls.cpp)
bool_t CValtanBossTool::Set_ServerArenaPreset(const LostArk::Shared::VALTAN_ARENA_PRESET preset, string& strOutStatus)
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Arena Preset", strOutStatus))
	{
		return false;
	}

	//아레나 상태는 별도 typed Server 검증·파괴 트랜잭션을 사용한다. 미게시 Pattern draft로 환경 preset을 막지 않는다.
	CLevel_ValtanArena* const arena = CLevel_ValtanArena::Get_Active();

	// 판단 1. arena의 멤버 Set_ArenaPreset에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == arena)
	{
		strOutStatus = "Arena Preset requires the Server-approved Valtan Arena level.";
		return false;
	}

	return arena->Set_ArenaPreset(preset, strOutStatus);
}

// 실제 활성 발탄 아레나에서 서버 전투 상태를 조회해 도구에 전달한다.
bool_t CValtanBossTool::Get_ServerArenaActiveState(VALTAN_ARENA_ACTIVE_STATE& outState, string& strOutStatus) const
{
	outState = {};

	const CLevel_ValtanArena* const arena = CLevel_ValtanArena::Get_Active();

	// 판단 1. arena의 멤버 Get_ArenaActiveState에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == arena)
	{
		strOutStatus = "Arena Active requires the Server-approved Valtan Arena level.";
		return false;
	}

	const CLevel_ValtanArena::ARENA_ACTIVE_STATE source = arena->Get_ArenaActiveState();
	outState.bSynchronized = source.bSynchronized;
	outState.bOrdinaryWallsActive = source.bOrdinaryWallsActive;
	outState.bOuterRingActive = source.bOuterRingActive;
	outState.bThreeOClockFloorActive = source.bThreeOClockFloorActive;
	outState.bNineOClockFloorActive = source.bNineOClockFloorActive;
	outState.iDebrisActorCount = source.iDebrisActorCount;
	outState.iActiveCollisionCount = source.iActiveCollisionCount;
	outState.iActiveNavigationRegionCount = source.iActiveNavigationRegionCount;
	outState.iNavigationRevision = source.iNavigationRevision;
	strOutStatus = source.bSynchronized ? "Server destruction, collision and navigation state synchronized."
										: "Waiting for the Server destruction full-sync.";

	return source.bSynchronized;
}

// 서버 아레나 프리셋 요청의 현재 적용 결과를 화면 상태로 제공한다.
string CValtanBossTool::Get_ServerArenaPresetStatus() const
{
	const CLevel_ValtanArena* const arena = CLevel_ValtanArena::Get_Active();

	return nullptr == arena ? string("Enter Valtan Arena to stage a Server environment preset.")
							: arena->Get_ArenaTestStatus();
}

// 활성 아레나에서 아직 응답을 기다리는 프리셋 요청이 있는지 확인한다.
bool_t CValtanBossTool::Is_ServerArenaPresetPending() const
{
	const CLevel_ValtanArena* const arena = CLevel_ValtanArena::Get_Active();

	return nullptr != arena && arena->Is_ArenaPresetRequestPending();
}

bool_t CValtanBossTool::Consume_CameraToolOpenRequest(CAMERA_TOOL_OPEN_REQUEST& outRequest)
{
	if (!m_hasCameraToolOpenRequest)
	{
		return false;
	}

	outRequest = std::move(m_CameraToolOpenRequest);
	m_CameraToolOpenRequest = CAMERA_TOOL_OPEN_REQUEST{};
	m_hasCameraToolOpenRequest = false;

	return true;
}

// 다른 패널이 처리할 이펙트 편집기 열기 요청을 꺼내고 대기 상태를 비운다.
bool_t CValtanBossTool::Consume_EffectToolOpenRequest(EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST& outRequest)
{
	if (!m_hasEffectToolOpenRequest)
	{
		return false;
	}

	outRequest.strPatternId = std::move(m_strEffectToolOpenPatternId);
	outRequest.strStageId = std::move(m_strEffectToolOpenStageId);
	outRequest.strCueOccurrenceId = std::move(m_strEffectToolOpenCueOccurrenceId);
	outRequest.strEffectAssetId = std::move(m_strEffectToolOpenEffectAssetId);
	m_strEffectToolOpenPatternId.clear();
	m_strEffectToolOpenStageId.clear();
	m_strEffectToolOpenCueOccurrenceId.clear();
	m_strEffectToolOpenEffectAssetId.clear();
	m_hasEffectToolOpenRequest = false;

	return true;
}

void CValtanBossTool::Render_Timeline()
{
	// 판단 1. 발탄 보스 도구의 현재 선택을 시간 순서의 뷰에 표시한다.
	ImGui::TextDisabled("%s", m_strSelectedPatternId.c_str());
	ImGui::BeginDisabled(m_strSelectedPatternId.empty() || !Can_MutateValtanView(m_eGraphAdmission));

	if (ImGui::Button("Open Selected Timeline"))
	{
		m_TimelineRequest = BOSS_TIMELINE_SELECTION{
			COMPOSITION_WORKBENCH_BOSS::VALTAN,
			BOSS_TIMELINE_KIND::PATTERN,
			m_strSelectedPatternId};
	}

	ImGui::EndDisabled();

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}
}

// 패턴·흐름 실행에 필요한 서버 재생 조작과 현재 상태를 표시한다.
void CValtanBossTool::Render_Play()
{
	Render_LiveSummary();
	Render_ActionBar();
}

// 발탄 도구가 확보한 문서와 편집 가능 상태를 패널에 표시한다.
void CValtanBossTool::Render_Document()
{
	if (ImGui::BeginTabBar("##ValtanDocument"))
	{
		// 판단 1. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
		if (ImGui::BeginTabItem("Ordered Route"))
		{
			Render_PatternFlowTab();
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("Logic Flow"))
		{
			Render_LogicFlowTab();
			ImGui::EndTabItem();
		}

		ImGui::EndTabBar();
	}
}

//Open·Reload·저장 후 호출한다. 정본과 파생 목록을 지역값으로 검증한 뒤 함께 교체하고 실패 시 이전 표시 자료를 보존한다.
bool_t CValtanBossTool::Reload_Graph()
{
	Cancel_PlayPreparation("The pattern inventory was reloaded.");
	m_bReviveFeedbackPending = false;
	m_strActionFeedback.clear();
	m_bGraphLoadAttempted = true;
	m_bCanonicalReloadRetryPending = false;
	//다시 읽기를 시작하면 변경 권한부터 회수한다. 이전 graph는 진단용으로 보존하고 이번 검증이 commit돼야 명령을 허용한다.
	m_eGraphAdmission = Can_DisplayValtanView(m_eGraphAdmission) ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED
																 : VALTAN_VIEW_ADMISSION::UNLOADED;
	VALTAN_PATTERN_TREE_VIEW StagedGraph;
	VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;
	CValtanCanonicalProductReadAdmission CanonicalAdmission;

	if (!CanonicalAdmission.Acquire(Diagnostic))
	{
		if (Diagnostic.Is_AutomaticRetryable())
		{
			Schedule_CanonicalReloadRetry();
		}

		return Fail_GraphReload(Diagnostic.strStatus, nullptr);
	}

	if (!CValtanPatternTree::Load_WhileAdmitted(CanonicalAdmission, StagedGraph, Diagnostic))
	{
		if (Diagnostic.Is_AutomaticRetryable())
		{
			Schedule_CanonicalReloadRetry();
		}

		string Status = Diagnostic.strStatus;

		if (Diagnostic.Requires_ProductProjection())
		{
			Status = "REPROJECTION_REQUIRED: Save/Project the joined Valtan source "
					 "generation before command admission. Recovery command: " +
					 string{VALTAN_CANONICAL_READ_DIAGNOSTIC::PRODUCT_PROJECTION_COMMAND} + " | " + Status;

			if (!Diagnostic.strRejectedPatternId.empty())
			{
				Status += " | quarantined source owner=" + Diagnostic.strRejectedPatternId;

				if (!Diagnostic.strRejectedStageId.empty())
				{
					Status += "/" + Diagnostic.strRejectedStageId;
				}
			}
		}

		return Fail_GraphReload(Status, &CanonicalAdmission);
	}

	VALTAN_TOOL_TEST_INVENTORY StagedTestInventory;
	string InventoryError;

	if (!CValtanPatternTree::Build_PlayablePatternInventory(StagedGraph, StagedTestInventory, InventoryError))
	{
		return Fail_GraphReload(InventoryError, &CanonicalAdmission);
	}

	vector<string> StagedNextPatternIds;

	if (!CValtanPatternTree::Build_NextPatternInventory(StagedGraph, StagedNextPatternIds, InventoryError))
	{
		return Fail_GraphReload(InventoryError, &CanonicalAdmission);
	}

	vector<string> StagedAdmittedPatternIds;
	StagedAdmittedPatternIds.reserve(StagedTestInventory.Get_PatternCount());

	for (const auto* pPatternIds :
		 {&StagedTestInventory.CorePatternIds,
		  &StagedTestInventory.AnimatorPatternIds,
		  &StagedTestInventory.DerivedPatternIds})
	{
		StagedAdmittedPatternIds.insert(StagedAdmittedPatternIds.end(), pPatternIds->begin(), pPatternIds->end());
	}

	const bool_t bFlowWasReady = m_FlowDocument.Is_Ready();
	CValtanPatternFlowDocument CanonicalFlowDocument;
	string StagedFlowStatus;

	if (!CanonicalFlowDocument.Load_CanonicalSequence(
			StagedGraph.strScriptedSequenceId,
			StagedGraph.strScriptedSequenceMode,
			StagedGraph.iScriptedSequenceInterStepPursuitMs,
			StagedGraph.ScriptedSequenceTransitionPursuitMs,
			StagedGraph.ScriptedSequencePatternIds,
			StagedAdmittedPatternIds,
			StagedFlowStatus))
	{
		m_strFlowStatus = "Canonical scriptedSequence load failed; graph reload was not committed: " + StagedFlowStatus;
		return Fail_GraphReload(
			"gameplay scriptedSequence could not be staged: " + StagedFlowStatus,
			&CanonicalAdmission);
	}

	CValtanPatternFlowDocument StagedFlowDocument = CanonicalFlowDocument;

	if (bFlowWasReady && m_FlowDocument.Is_Dirty())
	{
		if (m_FlowDocument.Has_ExternalConflict() ||
			m_FlowDocument.Get_SourceRevision() != CanonicalFlowDocument.Get_SourceRevision() ||
			!CValtanPatternFlowDocument::Validate(
				m_FlowDocument.Get_Draft(),
				StagedAdmittedPatternIds,
				StagedFlowStatus))
		{
			m_strFlowStatus = "Save, discard, or reload the canonical scriptedSequence draft: " + StagedFlowStatus;
			return Fail_GraphReload(
				"an unsaved sequence draft conflicts with the current gameplay revision: " + StagedFlowStatus,
				&CanonicalAdmission);
		}

		StagedFlowDocument = m_FlowDocument;
	}

	CEncounterPatternReference StagedEncounter;
	string EncounterStatus;
	const bool_t bEncounterReady =
		StagedEncounter.Load(CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanEncounter.json"), EncounterStatus);
	LostArk::Shared::GameplayDataRevision StagedTimingRevision{};

	if (bEncounterReady)
	{
		(void)Read_EncounterTimingRevision(
			CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanEncounter.json"),
			StagedTimingRevision);
	}

	CValtanCinematicCameraDocument StagedCamera;
	string CameraStatus;
	const bool_t bCameraReady =
		bEncounterReady && StagedCamera.Load(
							   CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanCinematicCamera.json"),
							   StagedEncounter,
							   CameraStatus);

	//같은 정본 읽기 권한 아래 구성한 Pattern·Flow·검증 자료를 commit 직전 세대로 다시 확인한다.
	string FinalAdmissionStatus;

	if (!CanonicalAdmission.Validate_StillCurrent(FinalAdmissionStatus))
	{
		Schedule_CanonicalReloadRetry();
		return Fail_GraphReload("canonical Product generation changed before commit: " + FinalAdmissionStatus, nullptr);
	}

	m_Graph = std::move(StagedGraph);
	m_iLogicFlowSourceGeneration =
		(numeric_limits<uint64_t>::max)() == m_iLogicFlowSourceGeneration ? 1u : m_iLogicFlowSourceGeneration + 1u;
	m_LogicFlowSelection.Clear();
	m_LogicFlowObservedEdges.Reset();
	m_TestInventory = std::move(StagedTestInventory);
	m_NextPatternIds = std::move(StagedNextPatternIds);
	m_FlowDocument = std::move(StagedFlowDocument);
	m_bNextPatternInventoryReady = true;
	m_EncounterReference = bEncounterReady ? std::move(StagedEncounter) : CEncounterPatternReference{};
	m_EncounterTimingArtifactRevision = StagedTimingRevision;
	m_CameraDocument = bCameraReady ? std::move(StagedCamera) : CValtanCinematicCameraDocument{};
	m_strCameraStatus = bCameraReady ? "Camera cues loaded."
									 : "Camera lane unavailable: " + (bEncounterReady ? CameraStatus : EncounterStatus);
	m_bGraphReady = true;
	m_eGraphAdmission = VALTAN_VIEW_ADMISSION::ADMITTED;
	m_ProductFallbackEncounterReference.Clear();
	m_bProductFallbackReady = false;
	Refresh_PresentationFreshness(true);

	if (!bFlowWasReady)
	{
		m_strFlowStatus = StagedFlowStatus;

		const VALTAN_PATTERN_FLOW_DEFINITION* pFlow = m_FlowDocument.Get_DefaultFlow();

		if (nullptr != pFlow && !pFlow->Nodes.empty())
		{
			m_strSelectedFlowSlotId = pFlow->strEntryNodeId;
		}
	}

	const VALTAN_PATTERN_FLOW_DEFINITION* const pCommittedFlow = m_FlowDocument.Get_DefaultFlow();

	if (nullptr != pCommittedFlow && pCommittedFlow->Nodes.end() == std::find_if(
																		pCommittedFlow->Nodes.begin(),
																		pCommittedFlow->Nodes.end(),
																		[this](const VALTAN_PATTERN_FLOW_NODE& node)
																		{
																			return node.strNodeId ==
																				   m_strSelectedFlowSlotId;
																		}))
	{
		m_strSelectedFlowSlotId = pCommittedFlow->strEntryNodeId;
	}

	if (nullptr != pCommittedFlow && pCommittedFlow->Edges.end() == std::find_if(
																		pCommittedFlow->Edges.begin(),
																		pCommittedFlow->Edges.end(),
																		[this](const VALTAN_PATTERN_FLOW_EDGE& edge)
																		{
																			return edge.strEdgeId ==
																				   m_strSelectedFlowEdgeId;
																		}))
	{
		m_strSelectedFlowEdgeId.clear();
	}

	Normalize_CurrentFlowSelection();
	m_strFlowLinkSourceNodeId.clear();

	const VALTAN_PATTERN_VIEW* pSelected = Find_TestPattern(m_strSelectedPatternId);

	if (nullptr == pSelected)
	{
		m_strSelectedPatternId.clear();
		m_strSelectedStageId.clear();
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
	}

	// 판단 1. pSelected의 참조를 얻은 경우에만 멤버 Stages에 접근한다.
	if (nullptr != pSelected)
	{
		const auto Stage = std::find_if(
			pSelected->Stages.begin(),
			pSelected->Stages.end(),
			[this](const VALTAN_STAGE_VIEW& Candidate)
			{
				return Candidate.strStageId == m_strSelectedStageId;
			});

		if (Stage == pSelected->Stages.end())
		{
			m_strSelectedStageId = pSelected->Stages.empty() ? string{} : pSelected->Stages.front().strStageId;
		}
	}

	if (!m_strRepeatPatternId.empty() && nullptr == Find_TestPattern(m_strRepeatPatternId))
	{
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
	}

	m_strStatus = "Canonical graph ADMITTED with " + std::to_string(m_TestInventory.Get_PatternCount()) +
				  " split-owned playable patterns.";

	return true;
}

void CValtanBossTool::Schedule_CanonicalReloadRetry()
{
	m_bCanonicalReloadRetryPending = true;
	m_dNextCanonicalReloadRetrySeconds = ImGui::GetTime() + CANONICAL_RELOAD_RETRY_SECONDS;
}

// 호출 위치 · CValtanBossTool::Reload_Graph
bool_t CValtanBossTool::Fail_GraphReload(
	const string& strStrictFailure, CValtanCanonicalProductReadAdmission* const pCanonicalAdmission)
{
	if (m_bGraphReady)
	{
		//완전히 결합된 이전 graph를 축소된 Product 자료로 덮어쓰지 않는다.
		//Reload가 변경 권한을 회수했으므로 엄격한 재검증 성공 전에는 진단 표시만 허용한다.
		m_eGraphAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
		m_strStatus = "Canonical graph STALE_PRESERVED; previous rows are display-only: " + strStrictFailure;
		return false;
	}

	// 판단 1. pCanonicalAdmission의 멤버 Validate_StillCurrent에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pCanonicalAdmission)
	{
		//읽기 권한 획득 실패 시 고정된 세대가 없다. Product 파일을 따로 열어 서로 다른 저장 세대를 섞지 않는다.
		m_eGraphAdmission =
			m_bProductFallbackReady ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
		m_strStatus =
			m_bProductFallbackReady
				? "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED: canonical Product read admission failed, so the prior fallback generation was preserved and no files were reopened. Commands remain blocked. Failure: " +
					  strStrictFailure
				: "Graph reload failed before canonical Product read admission; no unpinned fallback read was attempted: " +
					  strStrictFailure;
		return false;
	}

	CEncounterPatternReference StagedProduct;
	string ProductStatus;

	if (StagedProduct.Load(CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanEncounter.json"), ProductStatus))
	{
		string CurrentStatus;

		if (!pCanonicalAdmission->Validate_StillCurrent(CurrentStatus))
		{
			Schedule_CanonicalReloadRetry();
			m_eGraphAdmission =
				m_bProductFallbackReady ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
			m_strStatus =
				m_bProductFallbackReady
					? "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED: Product generation changed before fallback commit; the prior fallback was preserved. Commands remain blocked. Strict failure: " +
						  strStrictFailure + " | Product admission failure: " + CurrentStatus
					: "Graph reload failed and the generated Product fallback generation changed before commit; no fallback was published. Strict failure: " +
						  strStrictFailure + " | Product admission failure: " + CurrentStatus;
			return false;
		}

		m_ProductFallbackEncounterReference = std::move(StagedProduct);
		m_bProductFallbackReady = true;
		m_eGraphAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;

		const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

		const ENCOUNTER_PATTERN_REFERENCE* pSelected =
			m_ProductFallbackEncounterReference.Find_Pattern(m_strSelectedPatternId);

		if (nullptr == pSelected && Boss.isValid)
		{
			pSelected = m_ProductFallbackEncounterReference.Find_Pattern(Boss.strPatternId);
		}

		if (nullptr == pSelected && !m_ProductFallbackEncounterReference.Get_Patterns().empty())
		{
			pSelected = &m_ProductFallbackEncounterReference.Get_Patterns().front();
		}

		m_strSelectedPatternId = nullptr == pSelected ? string{} : pSelected->patternId;
		m_strSelectedStageId =
			nullptr == pSelected || pSelected->stages.empty() ? string{} : pSelected->stages.front().stageId;
		m_strStatus = "READ-ONLY PRODUCT FALLBACK: strict split authoring join failed; " +
					  std::to_string(m_ProductFallbackEncounterReference.Get_Patterns().size()) +
					  " generated Product patterns remain visible. Save, Restart, Play, "
					  "Repeat, and Next stay blocked. Strict failure: " +
					  strStrictFailure;
		return false;
	}

	if (m_bProductFallbackReady)
	{
		m_eGraphAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
		m_strStatus = "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED: strict split authoring "
					  "join and Product fallback refresh both failed. Commands remain "
					  "blocked. Strict failure: " +
					  strStrictFailure + " | Product fallback failure: " + ProductStatus;
		return false;
	}

	m_eGraphAdmission = VALTAN_VIEW_ADMISSION::REJECTED;
	m_strStatus = "Graph reload failed: " + strStrictFailure + " | Product fallback failed: " + ProductStatus;

	return false;
}

// 현재 전투 그래프가 저작 수정을 허용하는지 검사하고 불가하면 이유를 상태에 전달한다.
bool_t CValtanBossTool::Can_MutateCanonicalGraph(string& strOutStatus) const
{
	if (Can_MutateValtanView(m_eGraphAdmission))
	{
		strOutStatus.clear();
		return true;
	}

	strOutStatus =
		Can_DisplayValtanView(m_eGraphAdmission) && m_bGraphReady
			? "Canonical graph is STALE_PRESERVED. Previous rows are display-only until a fresh reload is ADMITTED."
			: (m_bProductFallbackReady
				   ? "READ-ONLY PRODUCT FALLBACK has no command authority. Repair the strict split authoring join and reload it before using Save, Restart, Play, Repeat, or Next."
				   : "Canonical graph is not ADMITTED; reload it before using a mutation command.");

	return false;
}

// Preview는 게시된 패턴 정의를 현재 Server 세대에 고정하고 순서/HP만 요청에 담는다.
// Save 후 전역 candidate 활성화 여부와는 별개지만, 진행 중인 revision transaction이나
// source graph/접속 변경은 허용하지 않는다. 연출과 Sound 검증은 아래 공통 admission이 다시 수행한다.
bool_t CValtanBossTool::Get_PatternFlowPreviewRevision(
	LostArk::Shared::GameplayDataRevision& revision, string& status) const
{
	CValtanTuningCommandService& tuning = CValtanTuningCommandService::Get();
	tuning.Update();

	if (tuning.Has_PendingCommand())
	{
		status = "Wait for the current gameplay revision transaction before Play Pattern Flow.";
		return false;
	}

	return Observe_ServerActivePatternRevision(revision, status);
}

// 호출 위치 · CValtanBossTool::Submit_SelectedPattern
// Complete Play 준비와 다른 재생 요청의 충돌을 확인하고 서버 재생을 시작할 수 있는지 판정한다.
bool_t CValtanBossTool::Acquire_ServerPlaybackAdmission(
	LostArk::Shared::GameplayDataRevision& OutRevision,
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& OutSoundReceipt,
	CValtanPatternSoundSourceReadAdmission& SoundAdmission,
	string& strOutStatus,
	const bool_t preparedOwner,
	const bool_t previewFlow) const
{
	if (m_PlayPreparation && !preparedOwner)
	{
		strOutStatus = "Complete Play is preparing resources. Cancel preparation before another playback command.";
		return false;
	}

	OutRevision = {};
	OutSoundReceipt = {};

	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Server Pattern playback", strOutStatus))
	{
		return false;
	}

	const auto resolveRevision = [&](LostArk::Shared::GameplayDataRevision& revision)
	{
		return previewFlow ? Get_PatternFlowPreviewRevision(revision, strOutStatus)
						   : Get_ServerActivePatternRevision(revision, strOutStatus);
	};
	LostArk::Shared::GameplayDataRevision PreAdmissionRevision{};

	if (!resolveRevision(PreAdmissionRevision))
	{
		return false;
	}

	const CLevel_ValtanArena* const pArena = CLevel_ValtanArena::Get_Active();

	// 판단 1. pArena의 멤버 Can_Play_PrimaryValtanPresentation에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pArena)
	{
		strOutStatus =
			"Server Pattern playback requires the active Valtan Arena and its primary replicated presentation consumer.";
		return false;
	}

	if (!pArena->Can_Play_PrimaryValtanPresentation(PreAdmissionRevision, strOutStatus))
	{
		return false;
	}

	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT ConsumerSoundReceipt;

	if (!pArena->Get_PrimaryValtanPatternSoundSourceReceipt(ConsumerSoundReceipt, strOutStatus))
	{
		return false;
	}

	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT CurrentSoundReceipt;

	if (!SoundAdmission.Acquire(CurrentSoundReceipt, strOutStatus))
	{
		return false;
	}

	if (CurrentSoundReceipt != ConsumerSoundReceipt)
	{
		strOutStatus = "Server Pattern playback needs the latest saved Sound. Reload Sound, then try again.";
		return false;
	}

	LostArk::Shared::GameplayDataRevision PostAdmissionRevision{};

	if (!resolveRevision(PostAdmissionRevision) || PostAdmissionRevision != PreAdmissionRevision)
	{
		strOutStatus =
			"The Server-active Pattern revision changed across presentation admission; no command was submitted.";
		return false;
	}

	OutRevision = PreAdmissionRevision;
	OutSoundReceipt = CurrentSoundReceipt;
	strOutStatus.clear();

	return true;
}

//Play 버튼·Workbench·Repeat가 선택한 Pattern의 자원 준비를 시작한다. 최종 Server Submit은 준비 완료 Update에서 한 번 수행한다.
bool_t CValtanBossTool::Submit_SelectedPattern()
{
	m_bReviveFeedbackPending = false;
	m_strActionFeedback.clear();

	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Pattern Play", m_strStatus))
	{
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
		return false;
	}

	if (nullptr == Find_TestPattern(m_strSelectedPatternId))
	{
		m_strStatus = "Select a valid Valtan pattern first.";
		return false;
	}

	auto* arena = CLevel_ValtanArena::Get_Active();

	// 판단 1. arena의 멤버 Has_DebugValtanBoss에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!arena)
	{
		m_strStatus = "Complete Play requires Valtan Arena.";
		return false;
	}

	if (m_PlayPreparation || CValtanPatternTestService::Get().Has_PlaybackOwnership() ||
		CValtanPatternFlowService::Get().Has_PlaybackOwnership())
	{
		m_strStatus = "Another Valtan playback or preparation owns the command.";
		return false;
	}

	string Status;
	LostArk::Shared::GameplayDataRevision expectedActiveRevision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedSoundReceipt;
	CValtanPatternSoundSourceReadAdmission SoundAdmission;

	//보스가 없어도 준비는 시작할 수 있다. Server 스폰 복제 뒤와 패턴 제출 직전에 연출 소비자를 다시 검증한다.
	const bool admitted =
		arena->Has_DebugValtanBoss()
			? Acquire_ServerPlaybackAdmission(expectedActiveRevision, PinnedSoundReceipt, SoundAdmission, Status)
			: (Get_ServerActivePatternRevision(expectedActiveRevision, Status) &&
			   SoundAdmission.Acquire(PinnedSoundReceipt, Status));

	if (!admitted)
	{
		m_strStatus = std::move(Status);
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
		return false;
	}

	bool_t bossReady = false;

	if (!arena->Debug_EnsureValtanBossForPlay(bossReady, Status, true))
	{
		m_strStatus = std::move(Status);
		return false;
	}

	arena->Debug_ResetCompletePlayPreparation();
	PLAY_PREPARATION pending;
	pending.patternId = m_strSelectedPatternId;
	pending.revision = expectedActiveRevision;
	pending.sound = PinnedSoundReceipt;
	pending.worldGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();
	pending.startTick = GetTickCount64();
	m_PlayPreparation = std::move(pending);
	m_bPreparationTerminal = false;
	m_strPreparationPatternId = m_strSelectedPatternId;
	m_strPreparationStatus = m_strStatus =
		"Preparing selected Valtan pattern resources; Server playback has not started.";

	return true;
}

//매 Update에서 준비 입력과 revision을 검사한다. 전투는 전체 자원 준비 뒤 기존 Flow 명령을 한 번 제출한다.
void CValtanBossTool::Update_PlayPreparation()
{
	auto& flowService = CValtanPatternFlowService::Get();
	flowService.Update();

	if (m_bBattleStopAfterAdmission && !flowService.Has_PendingStart())
	{
		m_bBattleStopAfterAdmission = false;

		if (flowService.Get_Snapshot().Is_InFlight() &&
			flowService.Get_Snapshot().strFlowId == LostArk::Shared::VALTAN_BATTLE_PATTERNS_FLOW_ID)
		{
			(void)flowService.Stop_AfterCurrent(m_strStatus);
		}
	}

	if (!m_PlayPreparation)
	{
		return;
	}

	const auto pending = *m_PlayPreparation;
	const bool battle = pending.battleFlow.has_value();
	auto* arena = CLevel_ValtanArena::Get_Active();
	auto& network = CNetworkManager::Get();

	string reason;
	const auto* pattern = battle ? Find_Pattern(pending.patternId) : Find_TestPattern(pending.patternId);

	if (!arena || !network.Is_Connected() || pending.worldGeneration != network.Get_WorldInboundGeneration())
	{
		Cancel_PlayPreparation("The admitted world/session changed.");
		return;
	}

	if ((!battle && pending.patternId != m_strSelectedPatternId) || !pattern)
	{
		Cancel_PlayPreparation("The selected pattern changed.");
		return;
	}

	if (pending.revision != network.Get_GameplayRevisionState().ServerActiveRevision ||
		!Can_MutateCanonicalGraph(reason) ||
		Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Complete Play preparation", reason))
	{
		Cancel_PlayPreparation("The saved/admitted revision changed. " + reason);
		return;
	}

	if (battle && (m_FlowDocument.Is_Dirty() || m_FlowDocument.Has_ExternalConflict() ||
				   pending.battleDocumentRevision != m_FlowDocument.Get_SourceRevision() ||
				   !m_FlowDocument.Verify_SourceRevision(reason)))
	{
		Cancel_PlayPreparation("The saved Battle Patterns changed. " + reason);
		return;
	}

	if (battle)
	{
		string sourceRevision;
		bool_t dirty = false;

		if (!m_pBalanceTool || !m_pBalanceTool->Get_ValtanAuthoringState(sourceRevision, dirty, reason) ||
			pending.battleDraftGeneration != m_pBalanceTool->Get_ValtanDraftGeneration())
		{
			Cancel_PlayPreparation("The Pattern Flow draft changed during preparation. " + reason);
			return;
		}
	}

	if (GetTickCount64() - pending.startTick > 20ull * 60ull * 1000ull)
	{
		Cancel_PlayPreparation("Resource preparation exceeded 20 minutes. " + m_strPreparationStatus);
		return;
	}

	bool_t bossReady = false;

	if (!arena->Debug_EnsureValtanBossForPlay(bossReady, reason))
	{
		Cancel_PlayPreparation(reason);
		return;
	}

	if (!bossReady)
	{
		m_strPreparationStatus = m_strStatus = std::move(reason);
		return;
	}

	bool_t ready = false;

	if (!arena->Debug_PrepareCompletePlayResources(*pattern, ready, reason))
	{
		Cancel_PlayPreparation(reason);
		return;
	}

	m_strPreparationStatus = m_strStatus =
		battle ? "Battle Patterns resources " + std::to_string(pending.preparationPatternIndex + 1u) + "/" +
					 std::to_string(pending.preparationPatternIds.size()) + ": " + reason
			   : reason;

	if (!ready)
	{
		return;
	}

	// 판단 1. 1u를 pending.preparationPatternIds의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (battle && pending.preparationPatternIndex + 1u < pending.preparationPatternIds.size())
	{
		++m_PlayPreparation->preparationPatternIndex;
		m_PlayPreparation->patternId = pending.preparationPatternIds[m_PlayPreparation->preparationPatternIndex];
		return;
	}

	LostArk::Shared::GameplayDataRevision revision;
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT sound;
	CValtanPatternSoundSourceReadAdmission admission;

	if (battle)
	{
		LostArk::Shared::VALTAN_BATTLE_PREVIEW_WIRE current;
		string currentRevision;

		if (!m_pBalanceTool->Get_ValtanBattlePatternsPreview(current, currentRevision, reason) ||
			currentRevision != pending.flowSourceRevision)
		{
			Cancel_PlayPreparation("The Pattern Flow preview changed before submission. " + reason);
			return;
		}
	}

	if (!Acquire_ServerPlaybackAdmission(revision, sound, admission, reason, true, battle) ||
		revision != pending.revision || sound != pending.sound)
	{
		Cancel_PlayPreparation("Final Product/Sound admission changed. " + reason);
		return;
	}

	//자원 준비 동안 Server 응답 기한은 시작하지 않는다. 제출 직전 준비 점유를 해제한다.
	m_PlayPreparation.reset();
	m_bPreparationTerminal = false;

	const bool submitted =
		battle ? flowService.Start(
					 BOSS_PLACEMENT_ID,
					 *pending.battleFlow,
					 pending.flowSourceRevision,
					 pending.battleFlow->Slots.front().strSlotId,
					 revision,
					 sound,
					 reason,
					 pending.battlePreview)
			   : CValtanPatternTestService::Get()
					 .Submit(CONSUMER_ID, BOSS_PLACEMENT_ID, pending.patternId, revision, sound, reason);

	if (!submitted)
	{
		m_bPreparationTerminal = true;
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
		m_strPreparationStatus = m_strStatus = "Complete Play final submission rejected. " + reason;
		return;
	}

	m_strRepeatPatternId = !battle && m_bRepeat ? pending.patternId : string{};
	m_bFollowLive = true;
	m_strStatus = std::move(reason);
}

// 반복 재생의 현재 요청·완료 상태를 확인해 필요한 다음 재생을 준비한다.
void CValtanBossTool::Update_PlayRepeat()
{
	const bool_t bFlowOwnsPlayback = CValtanPatternFlowService::Get().Has_PlaybackOwnership();

	const HUD_PLAYER_STATE& Player = CCombatHUDViewModel::Get().Get_Player();

	if (m_bReviveFeedbackPending && Player.isValid && 0u != Player.iCurrentHp)
	{
		m_bReviveFeedbackPending = false;
		m_strActionFeedback.clear();
	}

	const VALTAN_PATTERN_TEST_SNAPSHOT& Test = CValtanPatternTestService::Get().Get_Snapshot();

	// 판단 1. 다음 실행이 이미 대기 중이면 반복 재생을 한 번 더 제출하지 않는다. 서버 테스트의 소비자와 실행 상태를
	// 대조해 이 도구가 맡은 회차만 이어 간다.
	if (CValtanPatternTestService::Get().Get_NextSnapshot().Is_Live() ||
		CValtanPatternTestService::Get().Has_PendingNextCommand())
	{
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
	}

	if (CONSUMER_ID == Test.strConsumerId &&
		(VALTAN_PATTERN_TEST_STATE::REJECTED == Test.eState || VALTAN_PATTERN_TEST_STATE::ABORTED == Test.eState))
	{
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
		m_strStatus = Test.strStatus;
		return;
	}

	if (!m_bRepeat || m_strRepeatPatternId.empty() || bFlowOwnsPlayback ||
		CValtanPatternTestService::Get().Has_PlaybackOwnership() || CONSUMER_ID != Test.strConsumerId ||
		m_strRepeatPatternId != Test.strPatternId || VALTAN_PATTERN_TEST_STATE::COMPLETED != Test.eState)
	{
		return;
	}

	if (nullptr == Find_TestPattern(m_strRepeatPatternId))
	{
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
		m_strStatus = "Repeat stopped because the Pattern left the All Effects inventory.";
		return;
	}

	if (!Player.isValid || 0u == Player.iCurrentHp)
	{
		m_strStatus = "Pattern complete. Revive the player to continue Repeat.";
		return;
	}

	m_strSelectedPatternId = m_strRepeatPatternId;
	(void)Submit_SelectedPattern();
}

//프레임 갱신에서는 파일을 열지 않고 이 artifact identity를 Network의 pinned receipt와 비교한다.
bool_t CValtanBossTool::Read_EncounterTimingRevision(
	const std::filesystem::path& path, LostArk::Shared::GameplayDataRevision& revision)
{
	revision = {};
	ifstream input(path, std::ios::binary | std::ios::ate);

	if (!input)
	{
		return false;
	}

	const std::streamoff size = input.tellg();

	if (size <= 0 || size > 64ll * 1024ll * 1024ll)
	{
		return false;
	}

	vector<unsigned char> bytes(static_cast<size_t>(size));
	input.seekg(0, std::ios::beg);

	// 판단 1. Reload_Graph가 canonical read 잠금을 보유한 동안 읽은 Encounter만
	// hash한다.
	if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size)))
	{
		return false;
	}

	BCRYPT_ALG_HANDLE algorithm = nullptr;

	if (0 > BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u))
	{
		return false;
	}

	LostArk::Shared::GameplayDataRevision candidate{};
	const bool_t succeeded = 0 <= BCryptHash(
									  algorithm,
									  nullptr,
									  0u,
									  bytes.data(),
									  static_cast<ULONG>(bytes.size()),
									  candidate.Bytes.data(),
									  static_cast<ULONG>(candidate.Bytes.size()));

	BCryptCloseAlgorithmProvider(algorithm, 0u);

	if (succeeded)
	{
		revision = candidate;
	}

	return succeeded;
}

// 발탄 저작본 저장 작업이나 서버 게시가 진행 중인지 조회해 같은 데이터를 동시에 편집하지 않게 한다.
bool_t CValtanBossTool::Has_ValtanAuthoringTransactionBarrier(const Client::CBalanceTool* const pBalanceTool)
{
	return nullptr != pBalanceTool &&
		   (pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || pBalanceTool->Is_ServerRuntimeSetPublishRunning());
}

// 실행 데이터 게시 때문에 현재 편집 명령을 막아야 하는지 검사하고 차단 이유를 상태에 기록한다.
bool_t CValtanBossTool::Is_RuntimePublishMutationBlocked(
	const Client::CBalanceTool* const pBalanceTool, const char_t* const pCommand, string& strOutStatus)
{
	// 판단 1. pBalanceTool의 멤버 Is_ValtanSaveJobBlockingAuthoring에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pBalanceTool)
	{
		return false;
	}

	if (pBalanceTool->Is_ValtanSaveJobBlockingAuthoring())
	{
		Client::CBalanceTool::VALTAN_SAVE_JOB_RECEIPT Receipt;
		const Client::CBalanceTool::VALTAN_SAVE_JOB_STATE State = pBalanceTool->Get_ValtanSaveJobState(Receipt);
		strOutStatus = nullptr == pCommand ? "Boss command" : pCommand;

		if (Client::CBalanceTool::VALTAN_SAVE_JOB_STATE::OBSERVATION_LOST == State)
		{
			strOutStatus +=
				" blocked: the asynchronous Valtan Save can no longer be observed and may still own its canonical transaction. This Client will not start gameplay or another mutation until the child exits. ";
		}
		else
		{
			strOutStatus += " blocked until asynchronous Valtan Save receipt " + std::to_string(Receipt.jobId) +
							" reaches a terminal result and its owner consumes it. ";
		}

		strOutStatus += Receipt.status;
		return true;
	}

	if (!pBalanceTool->Is_ServerRuntimeSetPublishRunning())
	{
		return false;
	}

	string PublishStatus;
	double fElapsedSeconds = 0.0;
	const Client::CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE State =
		pBalanceTool->Get_ServerRuntimeSetPublishState(PublishStatus, fElapsedSeconds);

	strOutStatus =
		string(nullptr == pCommand ? "Boss command" : pCommand) +
		(Client::CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE::OBSERVATION_LOST == State
			 ? " blocked: the exact-revision Data-only publisher can no longer be observed and may still own its transaction. This Client will not start a duplicate transaction; restart it only after that child exits. "
			 : " blocked while the exact-revision Data-only publish transaction is running. Wait for its terminal receipt. ") +
		PublishStatus;

	return true;
}

// 패턴 ID가 생략 가능한 두 발탄 입장 시네마틱 중 하나인지 검사한다.
bool_t CValtanBossTool::Is_OptionalEntryPatternId(const string& PatternId)
{
	return VALTAN_CINEMATIC_ENTRANCE_PATTERN_ID == PatternId || VALTAN_IDLE_CINEMATIC_ENTRANCE_PATTERN_ID == PatternId;
}

// 도구에서 이름을 대소문자와 무관하게 비교하도록 문자열을 소문자로 정규화한다.
string CValtanBossTool::To_Lower(string Text)
{
	std::transform(
		Text.begin(),
		Text.end(),
		Text.begin(),
		[](const unsigned char Character)
		{
			return static_cast<char_t>(std::tolower(Character));
		});
	return Text;
}

// 검색어가 패턴 표시 이름에 포함되는지 대소문자 차이를 무시하고 확인한다.
bool_t CValtanBossTool::Contains_CaseInsensitive(const string& Text, const string& Query)
{
	return Query.empty() || To_Lower(Text).find(To_Lower(Query)) != string::npos;
}

// 이미 목록에 같은 값이 있으면 건너뛰고 새 항목만 추가한다.
void CValtanBossTool::Append_Unique(vector<string>& Values, const string& Value)
{
	if (!Value.empty() && Values.end() == std::find(Values.begin(), Values.end(), Value))
	{
		Values.push_back(Value);
	}
}

// 여러 연결 대상의 이름을 표시 문자열로 합치며 빈 목록은 None으로 표시한다.
string CValtanBossTool::Join(const vector<string>& Values)
{
	// 판단 1. Values에서 처리할 원소가 하나도 없을 때 반환할 값은 "None"이다. 이 경우 순회를 시작할 필요가 없다.
	if (Values.empty())
	{
		return "None";
	}

	ostringstream Stream;

	for (size_t i = 0u; i < Values.size(); ++i)
	{
		if (0u != i)
		{
			Stream << ", ";
		}

		Stream << Values[i];
	}

	return Stream.str();
}

// 그래프에 연결된 단계·분기의 정보를 한 행으로 표시한다.
void CValtanBossTool::Render_ConnectionRow(const char_t* pLane, const string& Value)
{
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::TextDisabled("%s", pLane);
	ImGui::TableSetColumnIndex(1);
	ImGui::TextWrapped("%s", Value.c_str());
}

// 실제 카운터 적중 분기가 있는 항목에만 COUNTER 표식을 표시한다.
void CValtanBossTool::Render_LogicCounterBadge(const bool_t bHasCounterHitBranch)
{
	if (!bHasCounterHitBranch)
	{
		return;
	}

	ImGui::SameLine();
	ImGui::TextColored(ImVec4(0.36f, 0.86f, 0.96f, 1.f), "COUNTER");
}

// 3차원 벡터의 x·y·z를 소수 둘째 자리까지 표시하는 디버그 문자열을 만든다.
string CValtanBossTool::Format_Vector3(const float3_t& Value)
{
	char_t Buffer[128]{};
	std::snprintf(Buffer, sizeof(Buffer), "(%.2f, %.2f, %.2f)", Value.x, Value.y, Value.z);

	return Buffer;
}

// 호출 위치 · CValtanBossTool::Render_ConnectionSummary
// Mode의 Client::VALTAN_CINEMATIC_TRACKING_MODE::WORLD 분기는 "WORLD"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char_t* CValtanBossTool::Camera_FrameLabel(const Client::VALTAN_CINEMATIC_TRACKING_MODE Mode)
{
	switch (Mode)
	{
	case Client::VALTAN_CINEMATIC_TRACKING_MODE::WORLD:
		return "WORLD";
	case Client::VALTAN_CINEMATIC_TRACKING_MODE::BOSS_XZ:
		return "BOSS_XZ";
	case Client::VALTAN_CINEMATIC_TRACKING_MODE::BOSS_FACING:
		return "BOSS_FACING";
	case Client::VALTAN_CINEMATIC_TRACKING_MODE::PLAYER_BOSS_FRAME:
		return "PLAYER_BOSS_FRAME";
	default:
		return "INVALID";
	}
}

// 해당 카메라 호출이 선택 패턴의 정확한 단계와 occurrence를 가리키는지 대조한다.
bool_t CValtanBossTool::Is_ExactCameraInvocation(
	const Client::VALTAN_PATTERN_VIEW& Pattern,
	const Client::VALTAN_STAGE_VIEW& Stage,
	const Client::VALTAN_CAMERA_INVOCATION_VIEW& Invocation,
	const Client::VALTAN_CINEMATIC_CAMERA_CUE& Cue)
{
	const auto StageAt = std::find_if(
		Pattern.Stages.begin(),
		Pattern.Stages.end(),
		[&Stage](const Client::VALTAN_STAGE_VIEW& Candidate)
		{
			return Candidate.strStageId == Stage.strStageId && Candidate.strActionId == Stage.strActionId;
		});

	if (Pattern.Stages.end() == StageAt)
	{
		return false;
	}

	return Cue.strPatternId == Pattern.strPatternId && Cue.strStageId == Stage.strStageId &&
		   Cue.strStageActionId == Stage.strActionId &&
		   Cue.iStageIndex == static_cast<uint32_t>(StageAt - Pattern.Stages.begin()) &&
		   Cue.iDurationMs == Invocation.iDurationMs &&
		   Invocation.strCameraInvocationId == Invocation.strCameraCueId + ".invocation" &&
		   Invocation.strTrigger == "ENTER" && 0u == Invocation.iStartOffsetMs &&
		   Invocation.strDurationPolicy == "EXPLICIT";
}

bool_t CValtanBossTool::Restart_SelectedPattern()
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Pattern Restart", m_strStatus))
	{
		return false;
	}

	m_bReviveFeedbackPending = false;
	m_strActionFeedback.clear();
	LostArk::Shared::GameplayDataRevision ReplacementRevision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedSoundReceipt;
	string RevisionStatus;
	CValtanPatternSoundSourceReadAdmission SoundAdmission;

	// 판단 1. Restart_ActivePattern도 PinnedSoundReceipt를 사용하므로 먼저 Acquire_ServerPlaybackAdmission의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!Acquire_ServerPlaybackAdmission(ReplacementRevision, PinnedSoundReceipt, SoundAdmission, RevisionStatus))
	{
		m_strStatus = std::move(RevisionStatus);
		return false;
	}

	if (nullptr == Find_TestPattern(m_strSelectedPatternId))
	{
		m_strStatus = "Select the active Valtan pattern before restarting it.";
		return false;
	}

	string Status;

	if (!CValtanPatternTestService::Get().Restart_ActivePattern(
			CONSUMER_ID,
			BOSS_PLACEMENT_ID,
			m_strSelectedPatternId,
			ReplacementRevision,
			PinnedSoundReceipt,
			Status))
	{
		m_strStatus = std::move(Status);
		return false;
	}

	m_bFollowLive = true;
	m_strStatus = std::move(Status);

	return true;
}

bool_t CValtanBossTool::Preview_SelectedFlowSlotIsolated()
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Flow Isolated Preview", m_strFlowStatus))
	{
		return false;
	}

	const VALTAN_PATTERN_FLOW_NODE* pNode = Find_SelectedFlowNode();

	// 판단 1. pNode의 멤버 strPatternId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pNode || nullptr == Find_TestPattern(pNode->strPatternId))
	{
		m_strFlowStatus = "Select a valid gameplay sequence node first.";
		return false;
	}

	if (CValtanPatternFlowService::Get().Has_PlaybackOwnership())
	{
		m_strFlowStatus = "Isolated preview is unavailable while Server Flow playback or a Start request is active.";
		return false;
	}

	LostArk::Shared::GameplayDataRevision ExpectedRevision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedSoundReceipt;
	string RevisionStatus;
	CValtanPatternSoundSourceReadAdmission SoundAdmission;

	// 판단 2. Submit도 PinnedSoundReceipt를 사용하므로 먼저 Acquire_ServerPlaybackAdmission의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Acquire_ServerPlaybackAdmission(ExpectedRevision, PinnedSoundReceipt, SoundAdmission, RevisionStatus))
	{
		m_strFlowStatus = std::move(RevisionStatus);
		return false;
	}

	m_bRepeat = false;
	m_strRepeatPatternId.clear();
	string Status;

	if (!CValtanPatternTestService::Get().Submit(
			FLOW_PREVIEW_CONSUMER_ID,
			BOSS_PLACEMENT_ID,
			pNode->strPatternId,
			ExpectedRevision,
			PinnedSoundReceipt,
			Status))
	{
		m_strFlowStatus = Status;
		return false;
	}

	m_strFlowStatus = Status;

	return true;
}

// 선택한 패턴 흐름을 현재 서버 아레나에서 실행하도록 준비한다.
bool_t CValtanBossTool::Start_Flow(const LostArk::Shared::GameplayDataRevision* pRequiredDefinitionRevision)
{
	const VALTAN_PATTERN_FLOW_DEFINITION* pFlow = m_FlowDocument.Get_DefaultFlow();

	// 판단 1. pFlow의 멤버 Slots에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pFlow || pFlow->Slots.empty())
	{
		m_strFlowStatus = "Save at least one Flow slot before playback.";
		return false;
	}

	const string StartSlotId = pFlow->Slots.front().strSlotId;

	return Start_FlowAtSlot(StartSlotId, pRequiredDefinitionRevision);
}

// 지정 슬롯을 시작점으로 정해 패턴 흐름 재생을 요청한다.
bool_t CValtanBossTool::Start_FlowAtSlot(
	const string& strStartSlotId, const LostArk::Shared::GameplayDataRevision* pRequiredDefinitionRevision)
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Restart Saved Flow", m_strFlowStatus))
	{
		return false;
	}

	const VALTAN_PATTERN_FLOW_DEFINITION* pFlow = m_FlowDocument.Get_DefaultFlow();

	if (nullptr == pFlow || pFlow->Slots.empty())
	{
		m_strFlowStatus = "Save at least one Flow slot before Restart.";
		return false;
	}

	if (m_FlowDocument.Is_Dirty() || m_FlowDocument.Has_ExternalConflict())
	{
		m_strFlowStatus = "Save the Flow before Restart.";
		return false;
	}

	string ValidationStatus;

	if (!CValtanPatternFlowDocument::Validate(m_FlowDocument.Get_Draft(), Build_AdmittedPatternIds(), ValidationStatus))
	{
		m_strFlowStatus = "Flow no longer matches the All Patterns inventory: " + ValidationStatus;
		return false;
	}

	if (!m_FlowDocument.Verify_SourceRevision(ValidationStatus))
	{
		m_strFlowStatus = "Restart blocked: " + ValidationStatus;
		return false;
	}

	// 판단 1. 빈 슬롯 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strStartSlotId.empty())
	{
		m_strFlowStatus = "The saved gameplay sequence has no first Pattern.";
		return false;
	}

	LostArk::Shared::GameplayDataRevision ExpectedRevision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedSoundReceipt;
	CValtanPatternSoundSourceReadAdmission SoundAdmission;
	string RevisionStatus;

	if (!Acquire_ServerPlaybackAdmission(ExpectedRevision, PinnedSoundReceipt, SoundAdmission, RevisionStatus))
	{
		m_strFlowStatus = std::move(RevisionStatus);
		return false;
	}

	if (nullptr != pRequiredDefinitionRevision && ExpectedRevision != *pRequiredDefinitionRevision)
	{
		m_strFlowStatus =
			"The Server-active Product changed after saved-candidate admission; no Flow command was submitted.";
		return false;
	}

	const CValtanPatternTestService& PatternService = CValtanPatternTestService::Get();

	const VALTAN_PATTERN_TEST_SNAPSHOT& PatternPlayback = PatternService.Get_Snapshot();
	const bool_t bCanReplaceOwnedPattern =
		(VALTAN_PATTERN_TEST_STATE::QUEUED == PatternPlayback.eState ||
		 VALTAN_PATTERN_TEST_STATE::ACTIVE == PatternPlayback.eState) &&
		CONSUMER_ID == PatternPlayback.strConsumerId && BOSS_PLACEMENT_ID == PatternPlayback.strBossPlacementId &&
		!PatternService.Get_NextSnapshot().Is_Live() && !PatternService.Has_PendingNextCommand();

	if (CValtanPatternFlowService::Get().Has_PendingStart() ||
		(PatternService.Has_PlaybackOwnership() && !bCanReplaceOwnedPattern))
	{
		m_strFlowStatus = "Resolve the pending Server command before restarting the gameplay sequence.";
		return false;
	}

	m_bRepeat = false;
	m_strRepeatPatternId.clear();
	string Status;

	if (!CValtanPatternFlowService::Get().Start(
			BOSS_PLACEMENT_ID,
			*pFlow,
			m_FlowDocument.Get_SourceRevision(),
			strStartSlotId,
			ExpectedRevision,
			PinnedSoundReceipt,
			Status))
	{
		m_strFlowStatus = Status;
		return false;
	}

	m_strFlowStatus = Status;

	return true;
}

bool_t CValtanBossTool::Restart_SavedFlow()
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Restart Saved Flow", m_strFlowStatus))
	{
		return false;
	}

	CValtanPatternFlowService& FlowService = CValtanPatternFlowService::Get();
	FlowService.Update();

	const VALTAN_PATTERN_FLOW_START_COMMAND& Pending = FlowService.Get_PendingStart();

	// 판단 1. VALTAN_PATTERN_FLOW_START_STATE::UNCONFIRMED 상태에 들어온 경우의 동작은 Update 호출로 처리한다.
	if (VALTAN_PATTERN_FLOW_START_STATE::UNCONFIRMED == Pending.eState)
	{
		CValtanTuningCommandService& TuningService = CValtanTuningCommandService::Get();
		TuningService.Update();
		LostArk::Shared::GameplayDataRevision SavedCandidateRevision{};
		const bool_t bHasSavedGameplayExpectation = TuningService.Has_GameplaySourceActivationExpectation();

		if (bHasSavedGameplayExpectation &&
			!TuningService.Try_GetLatestGameplaySourceServerActiveRevision(SavedCandidateRevision, m_strFlowStatus))
		{
			m_strFlowStatus =
				"Restart Saved Flow (Fresh Arena) is blocked until the exact Product candidate from the latest canonical Save is Server-active. " +
				m_strFlowStatus;
			return false;
		}

		LostArk::Shared::GameplayDataRevision ExpectedRevision{};
		VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedSoundReceipt;
		CValtanPatternSoundSourceReadAdmission SoundAdmission;
		string Status;

		// 판단 1-1. FlowService.Retry_Start도 PinnedSoundReceipt를 사용하므로 먼저 Acquire_ServerPlaybackAdmission의
		// 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Acquire_ServerPlaybackAdmission(ExpectedRevision, PinnedSoundReceipt, SoundAdmission, Status))
		{
			m_strFlowStatus = std::move(Status);
			return false;
		}

		if (bHasSavedGameplayExpectation && ExpectedRevision != SavedCandidateRevision)
		{
			m_strFlowStatus =
				"The Server-active Product changed after saved-candidate admission; no Flow retry was submitted.";
			return false;
		}

		if (Pending.Request.ExpectedDefinitionRevision != ExpectedRevision)
		{
			m_strFlowStatus =
				"The unresolved Flow is pinned to a different Product revision. Re-enter Valtan Arena to clear that ambiguous request, then use Restart Saved Flow (Fresh Arena) again.";
			return false;
		}

		return FlowService.Retry_Start(PinnedSoundReceipt, m_strFlowStatus);
	}

	if (FlowService.Has_PendingStart())
	{
		m_strFlowStatus = "Restart Saved Flow (Fresh Arena) is waiting for the Server response.";
		return false;
	}

	if (!Reload_FlowDocument())
	{
		return false;
	}

	//저장본 Reload가 commit된 뒤 그 Flow의 활성화 조건을 확인한다.
	//이전 메모리의 슬롯 수로 새 저장본의 재시작을 거절하지 않게 한다.
	CValtanTuningCommandService& TuningService = CValtanTuningCommandService::Get();
	TuningService.Update();
	LostArk::Shared::GameplayDataRevision SavedCandidateRevision{};
	const bool_t bHasSavedGameplayExpectation = TuningService.Has_GameplaySourceActivationExpectation();

	// 판단 2. Start_Flow도 SavedCandidateRevision를 사용하므로 먼저
	// Try_GetLatestGameplaySourceServerActiveRevision의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (bHasSavedGameplayExpectation &&
		!TuningService.Try_GetLatestGameplaySourceServerActiveRevision(SavedCandidateRevision, m_strFlowStatus))
	{
		m_strFlowStatus =
			"Restart Saved Flow (Fresh Arena) is blocked until the exact Product candidate from the latest canonical Save is Server-active. " +
			m_strFlowStatus;
		return false;
	}

	return Start_Flow(bHasSavedGameplayExpectation ? &SavedCandidateRevision : nullptr);
}

bool_t CValtanBossTool::Request_RevivePlayer(string& strOutStatus)
{
	// 판단 1. m_pCommandSink의 멤버 Request_RevivePlayer에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCommandSink)
	{
		strOutStatus = "Revive is unavailable because the command sink is missing.";
		return false;
	}

	const uint32_t Sequence = 0u == m_iNextReviveSequence ? 1u : m_iNextReviveSequence;

	m_iNextReviveSequence = (numeric_limits<uint32_t>::max)() == Sequence ? 1u : Sequence + 1u;
	m_bReviveFeedbackPending = m_pCommandSink->Request_RevivePlayer(Sequence);
	strOutStatus = m_bReviveFeedbackPending ? "Revive requested. Waiting for the Server snapshot."
											: "Revive failed: connect the Debug Server and remain in Valtan Arena.";

	return m_bReviveFeedbackPending;
}

bool_t CValtanBossTool::Reload_FlowDocument()
{
	// 판단 1. 저장된 패턴 흐름을 다시 읽어 도구의 초안·현재 선택을 유효한 항목에 맞춘다.
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Flow Load/Discard", m_strFlowStatus))
	{
		return false;
	}

	CValtanPatternFlowDocument PreviousFlow = m_FlowDocument;

	m_FlowDocument = CValtanPatternFlowDocument{};

	if (!Reload_Graph())
	{
		m_FlowDocument = std::move(PreviousFlow);
		m_strFlowStatus =
			"Canonical scriptedSequence reload failed; playback and the previous draft were preserved: " + m_strStatus;
		return false;
	}

	m_bConfirmDiscardDirtyFlow = false;

	const VALTAN_PATTERN_FLOW_DEFINITION* pFlow = m_FlowDocument.Get_DefaultFlow();

	m_strSelectedFlowSlotId = nullptr != pFlow && !pFlow->Nodes.empty() ? pFlow->strEntryNodeId : string{};
	m_strSelectedFlowEdgeId.clear();
	m_strFlowLinkSourceNodeId.clear();
	Normalize_CurrentFlowSelection();
	m_strFlowStatus = "Loaded the saved scriptedSequence from Valtan.gameplay.json. Server playback was not changed.";

	return true;
}

bool_t CValtanBossTool::Save_FlowDocument()
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Flow Save", m_strFlowStatus))
	{
		return false;
	}

	string MutationStatus;

	if (!Can_MutateCanonicalGraph(MutationStatus))
	{
		m_strFlowStatus = std::move(MutationStatus);
		return false;
	}

	// 판단 1. m_pBalanceTool의 멤버 Set_ValtanScriptedSequenceDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pBalanceTool)
	{
		m_strFlowStatus = "Flow save failed: the shared Valtan gameplay draft owner is unavailable.";
		return false;
	}

	const VALTAN_PATTERN_FLOW_DEFINITION* const pFlow = m_FlowDocument.Get_DefaultFlow();

	if (nullptr == pFlow || !CValtanPatternFlowDocument::Has_LegacyLinearProjection(*pFlow) || pFlow->Slots.empty())
	{
		m_strFlowStatus =
			"Flow save failed: Product scriptedSequence supports one finite ordered route. Remove debug-only branches, repeats, or watchdogs before Save.";
		return false;
	}

	vector<string> PatternIds;
	PatternIds.reserve(pFlow->Slots.size());

	// 판단 2. PatternIds에 넣을 값은 pFlow->Slots의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_FLOW_SLOT& Slot : pFlow->Slots)
	{
		PatternIds.push_back(Slot.strPatternId);
	}

	vector<uint32_t> TransitionPursuitMs;
	TransitionPursuitMs.reserve(pFlow->Slots.size() - 1u);

	for (size_t index = 0u; index + 1u < pFlow->Slots.size(); ++index)
	{
		const VALTAN_PATTERN_FLOW_SLOT& From = pFlow->Slots[index];
		const VALTAN_PATTERN_FLOW_SLOT& To = pFlow->Slots[index + 1u];
		const auto Edge = std::find_if(
			pFlow->Edges.begin(),
			pFlow->Edges.end(),
			[&From, &To](const VALTAN_PATTERN_FLOW_EDGE& Candidate)
			{
				return Candidate.strFromNodeId == From.strSlotId && Candidate.strToNodeId == To.strSlotId &&
					   !Candidate.iMaxTraversals.has_value();
			});

		if (pFlow->Edges.end() == Edge)
		{
			m_strFlowStatus = "Flow save failed: an ordered transition lost its stable edge identity.";
			return false;
		}

		TransitionPursuitMs.push_back(Edge->iPursuitMs);
	}

	string Status;

	if (!m_pBalanceTool
			 ->Set_ValtanScriptedSequenceDraft(PatternIds, pFlow->iInterStepPursuitMs, TransitionPursuitMs, Status))
	{
		m_strFlowStatus = "Canonical gameplay Save was rejected before the physical transaction: " + Status;
		return false;
	}

	if (!m_pBalanceTool->Save_ValtanCanonicalProduct(Status))
	{
		m_strFlowStatus =
			"Canonical gameplay Save failed; Valtan.gameplay.json and every generated Product were preserved: " +
			Status;
		return false;
	}

	const string SavedStatus = Status;
	string ActivationStatus;
	const bool_t bCanonicalReopened = 0u != SavedStatus.rfind("COMMIT_SUCCEEDED_REOPEN_FAILED:", 0u);
	const bool_t bActivationPrepared = bCanonicalReopened && m_pBalanceTool->Save_ValtanProduct(ActivationStatus);

	if (!bCanonicalReopened)
	{
		ActivationStatus =
			"Product candidate publication was skipped because the physical commit succeeded but the editor did not reopen that exact revision. Reload Flow, then Save again only if a new draft remains.";
	}

	m_FlowDocument = CValtanPatternFlowDocument{};

	const bool_t bReloaded = Reload_Graph();

	m_bConfirmDiscardDirtyFlow = false;
	Normalize_CurrentFlowSelection();
	m_strFlowStatus =
		string("Saved the scriptedSequence and Pattern closure to Valtan.gameplay.json as one canonical revision. ") +
		(bReloaded ? "Current Patterns now shows that saved revision. "
				   : "The physical Save succeeded, but the editor view could not reload yet; use Load Flow. ") +
		(SavedStatus.empty() ? string{} : SavedStatus + " ") +
		(bActivationPrepared
			 ? ActivationStatus + " "
			 : (bCanonicalReopened
					? "The physical Save succeeded, but Product candidate publication/activation preparation failed: " +
						  ActivationStatus + " "
					: ActivationStatus + " ")) +
		"The running Flow was not changed. Restart Saved Flow (Fresh Arena) is admitted only after that exact saved Product revision is Server-active.";

	if (bActivationPrepared)
	{
		//BalanceTool의 기존 서버 데이터 게시 경로를 사용해 저장한 Flow를 다음 Server 로드에도 연결한다.
		string PublishStatus;
		string PublishRevision;
		string RevisionStatus;

		if (!m_pBalanceTool->Get_ValtanPublishSourceRevision(PublishRevision, RevisionStatus))
		{
			m_strFlowStatus += " [Publish] FAILED: " + RevisionStatus;
		}
		else
		{
			m_strFlowStatus += m_pBalanceTool->Publish_ServerRuntimeSet(PublishRevision, PublishStatus)
								   ? " [Publish] " + PublishStatus
								   : " [Publish] FAILED: " + PublishStatus;
		}
	}

	return true;
}

bool_t CValtanBossTool::Retry_FlowProductPublishApply()
{
	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Flow Publish Retry", m_strFlowStatus))
	{
		return false;
	}

	if (m_FlowDocument.Is_Dirty() || m_FlowDocument.Has_ExternalConflict())
	{
		m_strFlowStatus =
			"Retry Product Publish / Apply requires the saved clean Flow. Save, discard, or reload the current Flow draft first.";
		return false;
	}

	// 판단 1. m_pBalanceTool의 멤버 Retry_ValtanProductPublishApply에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBalanceTool)
	{
		m_strFlowStatus =
			"Retry Product Publish / Apply is unavailable because the shared Valtan source owner is missing.";
		return false;
	}

	string RetryStatus;

	if (!m_pBalanceTool->Retry_ValtanProductPublishApply(RetryStatus))
	{
		m_strFlowStatus = std::move(RetryStatus);
		return false;
	}

	//게시는 저장한 Flow를 바꾸지 않는다. 저장 성공 뒤 일시적인 Product 재열기가 권한을 회수했다면 graph 검증도 재시도한다.
	const bool_t bGraphReopened = Can_MutateValtanView(m_eGraphAdmission) || Reload_Graph();

	m_strFlowStatus = std::move(RetryStatus);
	string PublishRevision;
	string RevisionStatus;
	string PublishStatus;

	if (!m_pBalanceTool->Get_ValtanPublishSourceRevision(PublishRevision, RevisionStatus))
	{
		m_strFlowStatus += " [Publish] FAILED: " + RevisionStatus;
	}
	else
	{
		m_strFlowStatus += m_pBalanceTool->Publish_ServerRuntimeSet(PublishRevision, PublishStatus)
							   ? " [Publish] " + PublishStatus
							   : " [Publish] FAILED: " + PublishStatus;
	}

	if (bGraphReopened)
	{
		m_strFlowStatus += " Canonical Pattern and Flow views are admitted for the current saved revision.";
	}
	else
	{
		m_strFlowStatus +=
			" Product publish/apply retry completed, but the canonical editor graph still could not reopen: " +
			m_strStatus;
	}

	return true;
}

// 호출 위치 · CValtanBossTool::Update
void CValtanBossTool::Refresh_PresentationFreshness(const bool_t bForce)
{
	// 판단 1. 현재 제품·저작 연출 자료가 기대 세대와 일치하는지 갱신해 표시·편집 자격에 반영한다.
	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	if (!CNetworkManager::Get().Is_Connected() || !Boss.isValid || !Boss.PinnedDefinitionRevision.Is_Valid())
	{
		m_strPresentationFreshnessRevision.clear();
		m_bPresentationBaselineIntact = false;
		m_strPresentationFreshnessStatus = "No Server-pinned presentation revision is active.";
		return;
	}

	const string Revision = LostArk::Shared::Format_GameplayDataRevision(Boss.PinnedDefinitionRevision);

	if (!bForce && Revision == m_strPresentationFreshnessRevision)
	{
		return;
	}

	m_strPresentationFreshnessRevision = Revision;
	m_bPresentationBaselineIntact =
		CNetworkManager::Get().Is_PresentationRevisionAvailable(Boss.PinnedDefinitionRevision);
	m_strPresentationFreshnessStatus = m_bPresentationBaselineIntact
										   ? "Server presentation is ready."
										   : "Re-enter Valtan to load the active Server revision.";
}

//표시 중 Update가 HUD의 Server Pattern/action을 현재 test graph에 대조한다.
//관찰 ID만 갱신하며 수동 Inspector 선택이나 Server 재생 상태는 바꾸지 않는다.
void CValtanBossTool::Synchronize_LiveSelection()
{
	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	if (!Boss.isValid || Boss.strPatternId.empty())
	{
		m_strLivePatternId.clear();
		m_strLiveStageId.clear();
		m_strLastAutoRevealedLivePatternId.clear();
		return;
	}

	const VALTAN_PATTERN_VIEW* pPattern = Find_TestPattern(Boss.strPatternId);

	// 판단 1. pPattern의 멤버 strPatternId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPattern)
	{
		m_strLivePatternId.clear();
		m_strLiveStageId.clear();
		m_strLastAutoRevealedLivePatternId.clear();
		return;
	}

	const VALTAN_STAGE_VIEW* pStage = Find_LiveStage(*pPattern);

	m_strLivePatternId = pPattern->strPatternId;
	m_strLiveStageId = nullptr == pStage ? string{} : pStage->strStageId;
}

void CValtanBossTool::Render_BossVerificationTab()
{
	Render_Play();
	ImGui::Separator();

	if (!Can_DisplayValtanView(m_eGraphAdmission))
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());

		// 판단 1. ‘Retry Graph Load’에 선택 입력이 들어온 프레임에만 Reload_Graph을 호출한다.
		if (ImGui::Button("Retry Graph Load"))
		{
			(void)Reload_Graph();
		}

		return;
	}

	if (!m_bGraphReady && m_bProductFallbackReady && Can_DisplayValtanView(m_eGraphAdmission))
	{
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.18f, 1.f), "READ-ONLY PRODUCT FALLBACK");
		ImGui::TextWrapped("%s", m_strStatus.c_str());

		if (ImGui::Button("Retry Strict Graph Load##productFallback"))
		{
			(void)Reload_Graph();
		}

		ImGui::Separator();

		// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (ImGui::BeginTable(
				"##bossToolProductFallbackLayout",
				2,
				ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
		{
			ImGui::TableSetupColumn("Generated Product Patterns", ImGuiTableColumnFlags_WidthFixed, 330.f);
			ImGui::TableSetupColumn("Read-only Product Detail", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			Render_ProductFallbackPatternList();
			ImGui::TableSetColumnIndex(1);
			Render_ProductFallbackSelectedPattern();
			ImGui::EndTable();
		}

		return;
	}

	if (!Can_MutateValtanView(m_eGraphAdmission))
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());

		if (ImGui::Button("Retry Graph Load##preserved"))
		{
			(void)Reload_Graph();
		}

		ImGui::Separator();
	}

	if (ImGui::BeginTable(
			"##bossToolLayout",
			2,
			ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("Patterns", ImGuiTableColumnFlags_WidthFixed, 330.f);
		ImGui::TableSetupColumn("Selected", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);

		if (ImGui::BeginTabBar("##bossVerificationPatternTabs"))
		{
			// 판단 3. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
			if (ImGui::BeginTabItem("All Patterns"))
			{
				Render_PatternList();
				ImGui::EndTabItem();
			}

			if (ImGui::BeginTabItem("Current Patterns"))
			{
				Render_CurrentPatternList();
				ImGui::EndTabItem();
			}

			ImGui::EndTabBar();
		}

		ImGui::TableSetColumnIndex(1);
		Render_SelectedPattern();
		ImGui::EndTable();
	}
}

void CValtanBossTool::Render_PatternFlowTab()
{
	const VALTAN_PATTERN_FLOW_DEFINITION* const pCurrentFlow = m_FlowDocument.Get_DefaultFlow();
	const bool_t bHasServerProjection =
		nullptr != pCurrentFlow && CValtanPatternFlowDocument::Has_LegacyLinearProjection(*pCurrentFlow);

	ImGui::TextDisabled(
		bHasServerProjection
			? "Pattern Play/Restart in Boss Verification runs one selected Pattern from Stage 1 and keeps the current arena. Restart Saved Flow here reloads the complete scriptedSequence, restores the arena, starts Pattern 01, then follows every saved Next Pattern and Wait."
			: "Product Save supports one finite ordered scriptedSequence; remove debug-only routing before Save.");

	if (!Can_MutateValtanView(m_eGraphAdmission))
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());

		// 판단 1. ‘Retry Graph Load’에 선택 입력이 들어온 프레임에만 Reload_Graph을 호출한다.
		if (ImGui::Button("Retry Graph Load##flow"))
		{
			(void)Reload_Graph();
		}
	}

	const CValtanPatternFlowService& FlowService = CValtanPatternFlowService::Get();

	const VALTAN_PATTERN_FLOW_START_COMMAND& PendingFlowStart = FlowService.Get_PendingStart();
	const bool_t bPatternPlaybackOwnership = CValtanPatternTestService::Get().Has_PlaybackOwnership();

	const bool_t bAuthoringTransactionBlocked = Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool);
	const bool_t bOtherCommandPending = Is_ServerArenaPresetPending() || bPatternPlaybackOwnership;
	const bool_t bDocumentCommandPending =
		FlowService.Has_PendingStart() || bOtherCommandPending || bAuthoringTransactionBlocked;
	const bool_t bRestartWaiting = VALTAN_PATTERN_FLOW_START_STATE::WAITING_VERDICT == PendingFlowStart.eState ||
								   bOtherCommandPending || bAuthoringTransactionBlocked;
	const char_t* pDocumentState =
		!m_FlowDocument.Is_Ready()
			? "NOT LOADED"
			: (m_FlowDocument.Has_ExternalConflict() ? "EXTERNAL CONFLICT"
													 : (m_FlowDocument.Is_Dirty() ? "UNSAVED" : "SAVED"));

	ImGui::Text("Flow: %s", pDocumentState);
	ImGui::SameLine();
	ImGui::BeginDisabled(bDocumentCommandPending || !Can_MutateValtanView(m_eGraphAdmission));

	if (ImGui::Button("Load Flow"))
	{
		if (m_FlowDocument.Is_Dirty())
		{
			m_bConfirmDiscardDirtyFlow = true;
			m_strFlowStatus =
				"Load discards this draft and reads scriptedSequence from Valtan.gameplay.json. Confirm below.";
		}
		else
		{
			(void)Reload_FlowDocument();
		}
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("Load the canonical gameplay scriptedSequence from disk.");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_FlowDocument.Is_Ready() || !m_FlowDocument.Is_Dirty());

	if (ImGui::Button("Save Flow"))
	{
		(void)Save_FlowDocument();
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::SameLine();

	const bool_t bCleanFlowProductRetry = !m_FlowDocument.Is_Dirty() && !m_FlowDocument.Has_ExternalConflict();
	ImGui::BeginDisabled(bDocumentCommandPending || nullptr == m_pBalanceTool || !bCleanFlowProductRetry);

	if (ImGui::Button("Retry Product Publish / Apply"))
	{
		(void)Retry_FlowProductPublishApply();
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Retry only Product reopen, candidate publication, and runtime apply for the clean saved Flow. Canonical source files are not saved again.");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(
		bDocumentCommandPending || !Can_MutateValtanView(m_eGraphAdmission) || !m_FlowDocument.Is_Ready() ||
		!m_FlowDocument.Is_Dirty());

	if (ImGui::Button("Discard Changes..."))
	{
		m_bConfirmDiscardDirtyFlow = true;
		m_strFlowStatus =
			"Discard restores the last saved gameplay scriptedSequence and removes every unsaved order, route, wait, and limit edit. Confirm below.";
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(bRestartWaiting || !Can_MutateValtanView(m_eGraphAdmission) || m_FlowDocument.Is_Dirty());

	if (ImGui::Button("Restart Saved Flow (Fresh Arena)"))
	{
		(void)Restart_SavedFlow();
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Reload the complete saved scriptedSequence from Valtan.gameplay.json, restore the authoritative walls, floors, props, collision, Nav, and combat objects, then start saved Pattern 01 and follow every saved Next Pattern and inter-pattern Wait.");
	}

	if (m_bConfirmDiscardDirtyFlow)
	{
		ImGui::TextWrapped(
			"Discard every unsaved sequence change and restore scriptedSequence from Valtan.gameplay.json?");
		ImGui::BeginDisabled(bDocumentCommandPending || !Can_MutateValtanView(m_eGraphAdmission));

		if (ImGui::Button("Discard Changes##ConfirmFlowDiscard"))
		{
			(void)Reload_FlowDocument();
		}

		ImGui::SameLine();

		if (ImGui::Button("Keep Draft"))
		{
			m_bConfirmDiscardDirtyFlow = false;
			m_strFlowStatus = "Kept the current unsaved gameplay sequence draft.";
		}

		ImGui::EndDisabled();
	}

	if (!m_strFlowStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strFlowStatus.c_str());
	}

	// 판단 3. m_pBalanceTool의 참조를 얻은 경우에만 멤버 Get_ServerRuntimeSetPublishState에 접근한다.
	if (nullptr != m_pBalanceTool)
	{
		string PublishJobStatus;
		double fPublishElapsedSeconds = 0.0;
		const CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE ePublishState =
			m_pBalanceTool->Get_ServerRuntimeSetPublishState(PublishJobStatus, fPublishElapsedSeconds);

		if (CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE::IDLE != ePublishState)
		{
			ImGui::TextColored(
				(CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE::FAILED == ePublishState ||
				 CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE::OBSERVATION_LOST == ePublishState)
					? ImVec4(1.f, 0.45f, 0.35f, 1.f)
					: (CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE::RUNNING == ePublishState
						   ? ImVec4(1.f, 0.72f, 0.25f, 1.f)
						   : ImVec4(0.35f, 0.86f, 0.45f, 1.f)),
				"Runtime publish: %s%s",
				CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE::RUNNING == ePublishState ? "running " : "",
				PublishJobStatus.c_str());
		}
	}

	ImGui::Checkbox("Pattern Route Editor", &m_bFlowGraphEditor);
	ImGui::SameLine();
	ImGui::TextDisabled(
		m_bFlowGraphEditor ? "Choose Pattern order, the next Pattern, and the wait between them."
						   : "Edit the simple ordered list.");

	//Next는 draft의 변경 허용·선택 상태와 분리해 표시한다. 작은 창에서도 오른쪽 두 영역의 최소 크기를 유지한다.
	const float fNextCardHeight = 280.f;
	const float fColumnHeight = (std::max)(480.f, ImGui::GetContentRegionAvail().y);
	const float fSelectedHeight = fColumnHeight - fNextCardHeight - ImGui::GetStyle().ItemSpacing.y;

	// 판단 4. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable(
			"##bossPatternFlowLayout",
			2,
			ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn(
			m_bFlowGraphEditor ? "Pattern Route" : "Ordered Patterns",
			ImGuiTableColumnFlags_WidthFixed,
			430.f);
		ImGui::TableSetupColumn(
			m_bFlowGraphEditor ? "Pattern / Next Settings" : "Selected Pattern",
			ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);

		if (ImGui::BeginChild("##bossFlowSlotsPane", ImVec2(0.f, fColumnHeight)))
		{
			if (Can_DisplayValtanView(m_eGraphAdmission) && m_bGraphReady && m_FlowDocument.Is_Ready())
			{
				if (m_bFlowGraphEditor)
				{
					Render_FlowGraphEditor();
				}
				else
				{
					Render_FlowSlotList();
				}
			}
			else
			{
				ImGui::TextWrapped("Flow slots are unavailable. Next runtime state is still visible on the right.");
			}
		}

		ImGui::EndChild();
		ImGui::TableSetColumnIndex(1);

		if (ImGui::BeginChild("##bossFlowSelectedPane", ImVec2(0.f, fSelectedHeight), true))
		{
			if (Can_DisplayValtanView(m_eGraphAdmission) && m_bGraphReady && m_FlowDocument.Is_Ready())
			{
				Render_FlowSelectedSlot();
			}
			else
			{
				ImGui::TextWrapped("%s", m_strFlowStatus.c_str());
			}
		}

		ImGui::EndChild();

		if (ImGui::BeginChild("##bossNextPatternCard", ImVec2(0.f, fNextCardHeight), true))
		{
			Render_NextPatternCard();
		}

		ImGui::EndChild();
		ImGui::EndTable();
	}
}

// Pattern Flow는 공유 Balance draft의 반복 구간과 HP 기믹을 한 흐름으로 표시한다.
// 표시용 구간은 값을 소유하며, 한 번 편집한 프레임에는 재배치 전 참조를 다시 사용하지 않는다.
void CValtanBossTool::Render_BattlePatternsTab()
{
	vector<VALTAN_SELECTION_SET_VIEW> sets;
	vector<VALTAN_SELECTION_WINDOW_VIEW> windows;
	vector<VALTAN_MECHANIC_VIEW> mechanics;
	string status;

	if (nullptr == m_pBalanceTool || !m_pBalanceTool->Get_ValtanBattlePatternsDraft(sets, windows, mechanics, status))
	{
		ImGui::TextWrapped("%s", status.empty() ? "Load the canonical Valtan gameplay first." : status.c_str());

		// 판단 1. m_pBalanceTool의 참조를 얻은 경우에만 멤버 Reload_ValtanSource에 접근한다.
		if (nullptr != m_pBalanceTool)
		{
			// 명시 Reload만 실행하며 기존 dirty draft와 Save/Publish transaction은 보존한다.
			ImGui::BeginDisabled(Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool));

			if (ImGui::Button("Reload Valtan Source##Battle"))
			{
				if (m_pBalanceTool->Reload_ValtanSource(m_strBattleStatus) && !Reload_Graph())
				{
					m_strBattleStatus = m_strStatus;
				}
			}

			ImGui::EndDisabled();
		}

		if (!m_strBattleStatus.empty() && m_strBattleStatus != status)
		{
			ImGui::TextWrapped("%s", m_strBattleStatus.c_str());
		}

		return;
	}

	const bool_t blocked =
		Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool) || !Can_MutateValtanView(m_eGraphAdmission);
	string sourceRevision;
	bool_t dirty = false;
	(void)m_pBalanceTool->Get_ValtanAuthoringState(sourceRevision, dirty, status);

	const auto& playback = CValtanPatternFlowService::Get().Get_Snapshot();

	const auto& pendingStart = CValtanPatternFlowService::Get().Get_PendingStart();

	const bool_t playbackOwned =
		m_PlayPreparation.has_value() || CValtanPatternFlowService::Get().Has_PlaybackOwnership();

	ImGui::TextUnformatted("Pattern Flow | Repeat Patterns / HP Mechanics");
	ImGui::TextWrapped(
		"Play Pattern Flow skips the selected battle entrance cinematic and keeps Pattern animations and effects. Repeat sections cycle above their HP boundary; HP mechanics wait for the current Pattern and its follow-up. Boss HP changes through actual combat.");
	ImGui::BeginDisabled(blocked || !dirty || playbackOwned);

	// 판단 2. ‘Save’에 선택 입력이 들어온 프레임에만 Save_BattlePatterns을 호출한다.
	if (ImGui::Button("Save##Battle"))
	{
		(void)Save_BattlePatterns();
	}

	ImGui::EndDisabled();

	// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Save the current canonical Pattern Flow source. Server runtime publication is a separate command.");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(blocked || playbackOwned);

	if (ImGui::Button("Play Pattern Flow"))
	{
		(void)Start_BattlePatterns(m_strBattleStatus);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!playbackOwned);

	if (ImGui::Button("Stop Pattern Flow"))
	{
		(void)Stop_BattlePatterns(m_strBattleStatus);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled(dirty ? "UNSAVED" : "SAVED");
	// 구간이 접혀 있거나 목록이 길어도 탭 위에서 같은 stable-ID 추가 경로에 진입한다.
	ImGui::BeginDisabled(blocked || playbackOwned || windows.empty() || sets.empty());

	if (ImGui::Button("Add Pattern"))
	{
		const auto target = std::find_if(
			windows.begin(),
			windows.end(),
			[&](const auto& row)
			{
				return row.strWindowId == m_strBattleAppendWindowId;
			});
		const auto& window = target == windows.end() ? windows.front() : *target;

		m_strBattleAppendWindowId = window.strWindowId;
		m_bBattleAppendMechanic = false;
		m_iBattleAppendHealthBar = static_cast<int32_t>((std::max)(1u, window.iMinimumHealthBarExclusive));
		ImGui::OpenPopup("Append Saved Pattern##ValtanBattle");
	}

	ImGui::EndDisabled();

	if (!m_strBattleStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strBattleStatus.c_str());
	}

	if ((m_PlayPreparation && m_PlayPreparation->battleFlow) || m_bPreparationTerminal)
	{
		ImGui::TextWrapped("%s", m_strPreparationStatus.c_str());
	}

	if (playback.strFlowId == LostArk::Shared::VALTAN_BATTLE_PATTERNS_FLOW_ID)
	{
		ImGui::TextWrapped("Server: %s", playback.strStatus.c_str());
	}

	if (pendingStart.Request.strFlowId == LostArk::Shared::VALTAN_BATTLE_PATTERNS_FLOW_ID &&
		!pendingStart.strStatus.empty())
	{
		ImGui::TextWrapped("Start request: %s", pendingStart.strStatus.c_str());
	}

	if (windows.empty() || sets.empty())
	{
		return;
	}

	uint32_t maximumHealthBars = 1u;

	for (const auto& window : windows)
	{
		maximumHealthBars = (std::max)(maximumHealthBars, window.iMaximumHealthBarInclusive);
	}

	const auto label = [this](const string& id)
	{
		const auto* pattern = Find_Pattern(id);

		return nullptr == pattern || pattern->strDisplayName.empty() ? id : pattern->strDisplayName;
	};
	const auto required = [](const string& id)
	{
		return id == "VALTAN_ARENA_BREAK_109" || id == "VALTAN_STRUGGLING";
	};
	bool_t editedThisFrame = false;
	const auto commit = [&]()
	{
		// 세 목록은 기존 setter가 함께 검증·교체한다. 실패한 후보는 다음 프레임에 버린다.
		editedThisFrame = true;
		return m_pBalanceTool->Set_ValtanBattlePatternsDraft(sets, windows, mechanics, m_strBattleStatus);
	};
	const auto openAppend = [&](const string& windowId, const bool_t mechanic, const uint32_t healthBar)
	{
		m_strBattleAppendWindowId = windowId;
		m_bBattleAppendMechanic = mechanic;
		m_iBattleAppendHealthBar = static_cast<int32_t>((std::max)(1u, healthBar));
		ImGui::OpenPopup("Append Saved Pattern##ValtanBattle");
	};

	// Popup은 렌더 인덱스를 장기 보관하지 않고 stable window ID를 다시 확인한다.
	ImGui::BeginDisabled(blocked || playbackOwned);
	// 목록과 중첩 Combo도 main viewport에 남겨 게임 캡처에서 빠지지 않게 한다.
	ImGui::SetNextWindowSizeConstraints(
		ImVec2(0.f, 0.f),
		ImVec2(
			(std::max)(1.f, ImGui::GetMainViewport()->WorkSize.x - 32.f),
			(std::max)(1.f, ImGui::GetMainViewport()->WorkSize.y - 32.f)));
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (ImGui::BeginPopup("Append Saved Pattern##ValtanBattle"))
	{
		int32_t addKind = m_bBattleAppendMechanic ? 1 : 0;
		const char* kinds[] = {"Repeat Pattern", "HP Mechanic"};
		ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

		if (ImGui::Combo("Add as", &addKind, kinds, 2))
		{
			m_bBattleAppendMechanic = addKind == 1;
		}

		const auto sectionLabel = [](const VALTAN_SELECTION_WINDOW_VIEW& window)
		{
			return "Phase " + std::to_string(window.iGameplayPhase) + " | " +
				   std::to_string(window.iMaximumHealthBarInclusive) + " >= HP > " +
				   std::to_string(window.iMinimumHealthBarExclusive);
		};
		const auto selected = std::find_if(
			windows.begin(),
			windows.end(),
			[&](const auto& row)
			{
				return row.strWindowId == m_strBattleAppendWindowId;
			});
		const string selectedLabel = selected == windows.end() ? "Select repeat section" : sectionLabel(*selected);

		if (!m_bBattleAppendMechanic)
		{
			ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

			if (ImGui::BeginCombo("Target section", selectedLabel.c_str()))
			{
				for (const auto& window : windows)
				{
					const string option = sectionLabel(window) + "##" + window.strWindowId;

					if (ImGui::Selectable(option.c_str(), window.strWindowId == m_strBattleAppendWindowId))
					{
						m_strBattleAppendWindowId = window.strWindowId;
						m_iBattleAppendHealthBar =
							static_cast<int32_t>((std::max)(1u, window.iMinimumHealthBarExclusive));
					}
				}

				ImGui::EndCombo();
			}
		}

		const auto target = std::find_if(
			windows.begin(),
			windows.end(),
			[&](const auto& row)
			{
				return row.strWindowId == m_strBattleAppendWindowId;
			});

		if (target == windows.end())
		{
			ImGui::TextWrapped("The selected repeat section changed. Close this popup and choose a current section.");
		}
		else
		{
			ImGui::TextUnformatted(m_bBattleAppendMechanic ? "Append HP mechanic" : "Append repeat Pattern");

			if (m_bBattleAppendMechanic)
			{
				ImGui::SetNextItemWidth(140.f);
				ImGui::InputInt("HP bars##BattleAppend", &m_iBattleAppendHealthBar);
				m_iBattleAppendHealthBar =
					std::clamp(m_iBattleAppendHealthBar, 1, static_cast<int32_t>(maximumHealthBars));
			}

			// 작은 게임 화면에서도 추가 목록을 스크롤할 수 있게 고정 child 크기를 제한한다.
			const ImVec2 listSize(
				(std::min)(560.f, (std::max)(1.f, ImGui::GetMainViewport()->WorkSize.x - 64.f)),
				(std::min)(300.f, (std::max)(1.f, ImGui::GetMainViewport()->WorkSize.y - 200.f)));

			ImGui::BeginChild("SavedTargets", listSize, true);
			set<string> shown;
			const auto* saved = m_FlowDocument.Get_SavedDefaultFlow();

			if (nullptr != saved)
			{
				for (const auto& slot : saved->Slots)
				{
					// 판단 4. shown의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
					if (!shown.insert(slot.strPatternId).second || Is_OptionalEntryPatternId(slot.strPatternId))
					{
						continue;
					}

					const auto* pattern = Find_Pattern(slot.strPatternId);
					const bool_t phaseAllowed =
						nullptr != pattern &&
						(m_bBattleAppendMechanic ? std::any_of(
													   windows.begin(),
													   windows.end(),
													   [&](const auto& row)
													   {
														   return row.iGameplayPhase >= pattern->iMinimumPhase &&
																  row.iGameplayPhase <= pattern->iMaximumPhase &&
																  row.iMinimumHealthBarExclusive <=
																	  static_cast<uint32_t>(m_iBattleAppendHealthBar) &&
																  row.iMaximumHealthBarInclusive >=
																	  static_cast<uint32_t>(m_iBattleAppendHealthBar);
													   })
												 : target->iGameplayPhase >= pattern->iMinimumPhase &&
													   target->iGameplayPhase <= pattern->iMaximumPhase);
					const bool_t roleAllowed = m_bBattleAppendMechanic
												   ? std::none_of(
														 mechanics.begin(),
														 mechanics.end(),
														 [&](const auto& row)
														 {
															 return row.strPatternId == slot.strPatternId;
														 })
												   : !required(slot.strPatternId);

					ImGui::BeginDisabled(!phaseAllowed || !roleAllowed);

					if (ImGui::Selectable((label(slot.strPatternId) + "##" + slot.strPatternId).c_str()))
					{
						const string patternId = slot.strPatternId;

						if (m_bBattleAppendMechanic)
						{
							for (auto& set : sets)
							{
								std::erase(set.PatternIds, patternId);
							}

							VALTAN_MECHANIC_VIEW row;
							row.strPatternId = patternId;
							row.strMechanicId = "mechanic.battle." + patternId;
							row.strTriggerKind = "HEALTH_BAR_CROSSING";
							row.iHealthBar = static_cast<uint32_t>(m_iBattleAppendHealthBar);
							row.iTriggerOrder = 1u;

							for (const auto& other : mechanics)
							{
								if (other.iHealthBar == row.iHealthBar)
								{
									row.iTriggerOrder = (std::max)(row.iTriggerOrder, other.iTriggerOrder + 1u);
								}
							}

							row.bOncePerEncounter = true;
							row.strFailurePolicy = "ABORT_ENCOUNTER_REQUIRE_RESET";
							mechanics.push_back(std::move(row));
						}
						else
						{
							const auto set = std::find_if(
								sets.begin(),
								sets.end(),
								[&](const auto& row)
								{
									return row.strSelectionSetId == target->strSelectionSetId;
								});

							// 판단 5. set가 sets의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
							if (set != sets.end())
							{
								std::erase_if(
									mechanics,
									[&](const auto& row)
									{
										return row.strPatternId == patternId;
									});
								set->PatternIds.push_back(patternId);
							}
						}

						if (commit())
						{
							ImGui::CloseCurrentPopup();
						}
					}

					ImGui::EndDisabled();

					if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
					{
						ImGui::SetTooltip(
							"%s%s",
							slot.strPatternId.c_str(),
							phaseAllowed && roleAllowed ? "" : " / incompatible phase or automatic role");
					}

					if (editedThisFrame)
					{
						break;
					}
				}
			}

			ImGui::EndChild();
		}

		ImGui::EndPopup();
	}

	ImGui::EndDisabled();

	// HP 기믹은 runtime의 한 항목으로만 표시한다. 다른 phase의 HP reset과 겹치는
	// 조건은 선형 순서를 추측하지 않고 별도 공통 조건 목록에 남긴다.
	vector<vector<size_t>> mechanicsByWindow(windows.size());
	vector<size_t> sharedMechanics;

	for (size_t mechanicIndex = 0u; mechanicIndex < mechanics.size(); ++mechanicIndex)
	{
		const auto& mechanic = mechanics[mechanicIndex];
		const auto* pattern = Find_Pattern(mechanic.strPatternId);
		vector<size_t> owners;

		for (size_t windowIndex = 0u; pattern && windowIndex < windows.size(); ++windowIndex)
		{
			const auto& window = windows[windowIndex];

			if (window.iGameplayPhase >= pattern->iMinimumPhase && window.iGameplayPhase <= pattern->iMaximumPhase &&
				window.iMinimumHealthBarExclusive <= mechanic.iHealthBar &&
				window.iMaximumHealthBarInclusive >= mechanic.iHealthBar)
			{
				owners.push_back(windowIndex);
			}
		}

		const bool_t sharedAcrossReset =
			!owners.empty() &&
			std::any_of(
				owners.begin(),
				owners.end(),
				[&](const size_t index)
				{
					return windows[index].iGameplayPhase != windows[owners.front()].iGameplayPhase &&
						   (windows[owners.front()].iMinimumHealthBarExclusive != mechanic.iHealthBar ||
							windows[index].iMaximumHealthBarInclusive != mechanic.iHealthBar);
				});

		if (owners.empty() || sharedAcrossReset)
		{
			sharedMechanics.push_back(mechanicIndex);
		}
		else
		{
			mechanicsByWindow[owners.front()].push_back(mechanicIndex);
		}
	}

	bool_t appendRequested = false;
	bool_t appendMechanic = false;
	uint32_t appendHealthBar = 1u;
	string appendWindowId;
	const auto requestAppend = [&](const VALTAN_SELECTION_WINDOW_VIEW& window, const bool_t mechanic, const uint32_t hp)
	{
		appendRequested = true;
		appendWindowId = window.strWindowId;
		appendMechanic = mechanic;
		appendHealthBar = hp;
	};
	size_t sectionOrdinal = 0u;
	const auto renderMechanics =
		[&](const vector<size_t>& indices, const VALTAN_SELECTION_WINDOW_VIEW* window, const bool_t shared)
	{
		for (size_t first = 0u; first < indices.size() && !editedThisFrame;)
		{
			const uint32_t hp = mechanics[indices[first]].iHealthBar;
			size_t last = first + 1u;

			while (last < indices.size() && mechanics[indices[last]].iHealthBar == hp)
			{
				++last;
			}

			ImGui::PushID(mechanics[indices[first]].strMechanicId.c_str());

			const string title = std::to_string(++sectionOrdinal) + ". HP mechanic / " + std::to_string(hp) + " HP";

			if (ImGui::TreeNodeEx("Section", ImGuiTreeNodeFlags_DefaultOpen, "%s", title.c_str()))
			{
				if (shared)
				{
					ImGui::TextWrapped(
						"One shared HP trigger. After actual damage reaches this value, the mechanic is queued once in its compatible phase range, including when that phase begins later. The current pattern finishes first.");
				}

				const bool_t fixedBoundary = std::any_of(
					indices.begin() + first,
					indices.begin() + last,
					[&](const size_t index)
					{
						return mechanics[index].strPatternId == "VALTAN_STRUGGLING";
					});
				int32_t bars = static_cast<int32_t>(hp);
				ImGui::BeginDisabled(fixedBoundary);
				ImGui::SetNextItemWidth(150.f);

				if (ImGui::InputInt("HP bars", &bars))
				{
					// 전환 HP는 양쪽 반복 구간과 함께 이동한다. 이웃 경계를 넘거나 빈 구간을 만들지 않는다.
					uint32_t minimum = 1u;
					uint32_t maximum = maximumHealthBars;

					for (const auto& band : windows)
					{
						if (band.iGameplayPhase == 3u)
						{
							continue;
						}

						if (band.iMaximumHealthBarInclusive == hp)
						{
							minimum = (std::max)(minimum, band.iMinimumHealthBarExclusive + 1u);
						}

						if (band.iMinimumHealthBarExclusive == hp)
						{
							maximum = (std::min)(maximum, band.iMaximumHealthBarInclusive - 1u);
						}
					}

					const uint32_t changed = static_cast<uint32_t>(
						std::clamp(bars, static_cast<int32_t>(minimum), static_cast<int32_t>(maximum)));

					for (size_t index = first; index < last; ++index)
					{
						mechanics[indices[index]].iHealthBar = changed;
					}

					// 판단 6. 기존 경계의 이동은 두 인접 band와 함께 처리한다. ghost HP reset은 보존한다.
					for (auto& band : windows)
					{
						if (band.iGameplayPhase == 3u)
						{
							continue;
						}

						if (band.iMaximumHealthBarInclusive == hp)
						{
							band.iMaximumHealthBarInclusive = changed;
						}

						if (band.iMinimumHealthBarExclusive == hp)
						{
							band.iMinimumHealthBarExclusive = changed;
						}
					}

					(void)commit();
				}

				ImGui::EndDisabled();

				if (fixedBoundary)
				{
					ImGui::TextDisabled("The final ghost transition HP stays fixed.");
				}
				else if (
					std::any_of(
						indices.begin() + first,
						indices.begin() + last,
						[&](const size_t index)
						{
							return mechanics[index].strPatternId == "VALTAN_ARENA_BREAK_109";
						}))
				{
					ImGui::TextDisabled("Changing this HP also moves both adjacent repeat sections.");
				}

				for (size_t rowIndex = first; rowIndex < last && !editedThisFrame; ++rowIndex)
				{
					const size_t index = indices[rowIndex];
					const auto& mechanic = mechanics[index];
					ImGui::PushID(mechanic.strMechanicId.c_str());
					ImGui::Text("%zu. %s", rowIndex - first + 1u, label(mechanic.strPatternId).c_str());

					if (const auto* pattern = Find_Pattern(mechanic.strPatternId))
					{
						ImGui::SameLine();
						ImGui::TextDisabled("Phase %u-%u", pattern->iMinimumPhase, pattern->iMaximumPhase);
					}

					for (const int32_t direction : {-1, 1})
					{
						const bool_t boundary = direction < 0 ? rowIndex == first : rowIndex + 1u == last;
						ImGui::SameLine();
						ImGui::BeginDisabled(boundary || editedThisFrame);

						if (ImGui::SmallButton(direction < 0 ? "Up" : "Down"))
						{
							const size_t neighbor = static_cast<size_t>(static_cast<int64_t>(rowIndex) + direction);
							std::swap(mechanics[index].iTriggerOrder, mechanics[indices[neighbor]].iTriggerOrder);
							(void)commit();
						}

						ImGui::EndDisabled();
					}

					ImGui::SameLine();
					ImGui::BeginDisabled(editedThisFrame || required(mechanic.strPatternId) || mechanics.size() <= 1u);

					if (ImGui::SmallButton("Remove"))
					{
						mechanics.erase(mechanics.begin() + index);
						(void)commit();
					}

					ImGui::EndDisabled();
					ImGui::PopID();
				}

				ImGui::BeginDisabled(editedThisFrame);

				if (ImGui::SmallButton("Add Pattern"))
				{
					requestAppend(window ? *window : windows.front(), true, hp);
				}

				ImGui::EndDisabled();
				ImGui::TreePop();
			}

			ImGui::PopID();
			first = last;
		}
	};
	const auto renderRepeat =
		[&](const size_t windowIndex, const uint32_t upper, const uint32_t lower, const bool_t continued)
	{
		const auto& window = windows[windowIndex];
		const auto set = std::find_if(
			sets.begin(),
			sets.end(),
			[&](const auto& row)
			{
				return row.strSelectionSetId == window.strSelectionSetId;
			});

		if (set == sets.end() || upper <= lower)
		{
			return;
		}

		ImGui::PushID(window.strWindowId.c_str());
		ImGui::PushID(static_cast<int32_t>(lower));

		const string title = std::to_string(++sectionOrdinal) +
							 (continued ? ". Continue repeat / " : ". Normal repeat / ") + std::to_string(upper) +
							 " >= HP > " + std::to_string(lower);

		if (ImGui::TreeNodeEx("Section", ImGuiTreeNodeFlags_DefaultOpen, "%s", title.c_str()))
		{
			ImGui::TextDisabled(
				"Phase %u | %u >= HP > %u | %zu Patterns",
				window.iGameplayPhase,
				window.iMaximumHealthBarInclusive,
				window.iMinimumHealthBarExclusive,
				set->PatternIds.size());

			if (continued)
			{
				ImGui::TextDisabled(
					"Continues the same repeat list after the HP mechanic. Editing either view changes this one list.");
			}

			// phase 1의 끝은 phase 2 첫 구간과 연결된다. 필수 전환 패턴은 유지하고 HP만 함께 옮긴다.
			const bool_t phaseTransition =
				window.iGameplayPhase == 1u && std::any_of(
												   mechanics.begin(),
												   mechanics.end(),
												   [&](const auto& row)
												   {
													   return row.strPatternId == "VALTAN_ARENA_BREAK_109" &&
															  row.iHealthBar == window.iMinimumHealthBarExclusive;
												   });
			const auto adjacent = std::find_if(
				windows.begin(),
				windows.end(),
				[&](const auto& row)
				{
					return row.strWindowId != window.strWindowId &&
						   (row.iGameplayPhase == window.iGameplayPhase ||
							(phaseTransition && row.iGameplayPhase == 2u)) &&
						   row.iMaximumHealthBarInclusive == window.iMinimumHealthBarExclusive;
				});
			const bool_t fixedBoundary = lower != window.iMinimumHealthBarExclusive || window.iGameplayPhase == 3u ||
										 adjacent == windows.end() ||
										 std::any_of(
											 mechanics.begin(),
											 mechanics.end(),
											 [&](const auto& row)
											 {
												 return row.iHealthBar == window.iMinimumHealthBarExclusive &&
														row.strPatternId == "VALTAN_STRUGGLING";
											 });
			int32_t bars = static_cast<int32_t>(lower);
			ImGui::BeginDisabled(fixedBoundary);
			ImGui::SetNextItemWidth(170.f);

			if (ImGui::InputInt("Repeat until HP bars", &bars))
			{
				const uint32_t previous = window.iMinimumHealthBarExclusive;
				const uint32_t changed = static_cast<uint32_t>(std::clamp(
					bars,
					static_cast<int32_t>(adjacent->iMinimumHealthBarExclusive + 1u),
					static_cast<int32_t>(window.iMaximumHealthBarInclusive - 1u)));

				windows[windowIndex].iMinimumHealthBarExclusive = changed;
				adjacent->iMaximumHealthBarInclusive = changed;

				for (auto& mechanic : mechanics)
				{
					if (mechanic.iHealthBar == previous)
					{
						mechanic.iHealthBar = changed;
					}
				}

				(void)commit();
			}

			ImGui::EndDisabled();

			if (lower != window.iMinimumHealthBarExclusive)
			{
				ImGui::TextDisabled("Edit this crossing value in the following HP mechanic section.");
			}

			for (size_t rowIndex = 0u; rowIndex < set->PatternIds.size() && !editedThisFrame; ++rowIndex)
			{
				ImGui::PushID(static_cast<int32_t>(rowIndex));
				ImGui::Text("%zu. %s", rowIndex + 1u, label(set->PatternIds[rowIndex]).c_str());

				for (const int32_t direction : {-1, 1})
				{
					const bool_t boundary = direction < 0 ? rowIndex == 0u : rowIndex + 1u == set->PatternIds.size();
					ImGui::SameLine();
					ImGui::BeginDisabled(boundary || editedThisFrame);

					if (ImGui::SmallButton(direction < 0 ? "Up" : "Down"))
					{
						const size_t neighbor = static_cast<size_t>(static_cast<int64_t>(rowIndex) + direction);
						std::swap(set->PatternIds[rowIndex], set->PatternIds[neighbor]);
						(void)commit();
					}

					ImGui::EndDisabled();
				}

				ImGui::SameLine();
				ImGui::BeginDisabled(editedThisFrame || set->PatternIds.size() <= 1u);

				if (ImGui::SmallButton("Remove"))
				{
					set->PatternIds.erase(set->PatternIds.begin() + rowIndex);
					(void)commit();
				}

				ImGui::EndDisabled();
				ImGui::PopID();
			}

			ImGui::BeginDisabled(editedThisFrame);

			if (ImGui::SmallButton("Add Pattern"))
			{
				requestAppend(window, false, lower);
			}

			ImGui::SameLine();

			if (ImGui::SmallButton("Add HP Mechanic"))
			{
				requestAppend(window, true, lower);
			}

			ImGui::EndDisabled();
			ImGui::TreePop();
		}

		ImGui::PopID();
		ImGui::PopID();
	};

	ImGui::Separator();
	ImGui::TextDisabled(
		"Phase 1-to-2 HP moves with both adjacent repeat sections. Required transition Patterns and the final ghost HP band stay fixed.");
	ImGui::BeginDisabled(blocked || playbackOwned);
	uint32_t displayedPhase = 0u;

	for (size_t windowIndex = 0u; windowIndex < windows.size() && !editedThisFrame; ++windowIndex)
	{
		const auto window = windows[windowIndex];

		if (displayedPhase != window.iGameplayPhase)
		{
			displayedPhase = window.iGameplayPhase;
			ImGui::SeparatorText(("Phase " + std::to_string(displayedPhase)).c_str());
		}

		uint32_t upper = window.iMaximumHealthBarInclusive;
		bool_t continued = false;
		const auto& indices = mechanicsByWindow[windowIndex];

		for (size_t first = 0u; first < indices.size() && !editedThisFrame;)
		{
			const uint32_t hp = mechanics[indices[first]].iHealthBar;
			size_t last = first + 1u;

			while (last < indices.size() && mechanics[indices[last]].iHealthBar == hp)
			{
				++last;
			}

			renderRepeat(windowIndex, upper, hp, continued);

			if (!editedThisFrame)
			{
				const vector<size_t> group(indices.begin() + first, indices.begin() + last);

				renderMechanics(group, &window, false);
			}

			upper = hp;
			continued = true;
			first = last;
		}

		if (!editedThisFrame)
		{
			renderRepeat(windowIndex, upper, window.iMinimumHealthBarExclusive, continued);
		}
	}

	if (!sharedMechanics.empty() && !editedThisFrame)
	{
		ImGui::SeparatorText("HP mechanics across phases");
		renderMechanics(sharedMechanics, nullptr, true);
	}

	ImGui::EndDisabled();

	if (appendRequested)
	{
		// 모든 Tree/PushID scope를 닫은 뒤 popup ID를 열어 다음 프레임과 같은 owner를 사용한다.
		openAppend(appendWindowId, appendMechanic, appendHealthBar);
	}
}

bool_t CValtanBossTool::Save_BattlePatterns()
{
	// 판단 1. m_pBalanceTool의 멤버 Save_ValtanCanonicalProduct에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pBalanceTool ||
		Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Pattern Flow Save", m_strBattleStatus))
	{
		return false;
	}

	if (!Can_MutateCanonicalGraph(m_strBattleStatus))
	{
		return false;
	}

	if (m_FlowDocument.Is_Dirty())
	{
		m_strBattleStatus = "Save or discard the Ordered Route draft before saving Pattern Flow.";
		return false;
	}

	if (!m_pBalanceTool->Save_ValtanCanonicalProduct(m_strBattleStatus))
	{
		return false;
	}

	const string saved = m_strBattleStatus;

	if (saved.rfind("COMMIT_SUCCEEDED_REOPEN_FAILED:", 0u) == 0u)
	{
		return true;
	}

	// 판단 2. 저장은 기존 canonical source commit까지만 맡는다. 실행 세션의 preview와
	// 공유 Server runtime publication을 자동으로 함께 시작하지 않는다.
	if (!Reload_Graph())
	{
		m_strBattleStatus = "Saved Pattern Flow; editor reload failed. " + m_strStatus;
		return true;
	}

	m_strBattleStatus = "Saved Pattern Flow source. " + saved;

	return true;
}

// 패턴 흐름의 순서와 기믹 구성을 편집하는 탭을 그린다.
void CValtanBossTool::Render_LogicFlowTab()
{
	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	if (Boss.isValid && !Boss.strPatternId.empty())
	{
		const VALTAN_PATTERN_VIEW* const pLivePattern = Find_TestPattern(Boss.strPatternId);
		const ENCOUNTER_PATTERN_REFERENCE* const pFallbackPattern =
			nullptr == pLivePattern ? Find_ProductFallbackPattern(Boss.strPatternId) : nullptr;
		const ENCOUNTER_STAGE_REFERENCE* const pFallbackStage =
			nullptr == pFallbackPattern ? nullptr : Find_ProductFallbackStage(*pFallbackPattern, Boss.strActionId);
		const bool_t bHasCounterHitBranch =
			(nullptr != pLivePattern && CBossLogicFlowViewModel::Has_CounterHitBranch(*pLivePattern)) ||
			(nullptr != pFallbackPattern && std::any_of(
												pFallbackPattern->stages.begin(),
												pFallbackPattern->stages.end(),
												[](const ENCOUNTER_STAGE_REFERENCE& Stage)
												{
													return Stage.bHasCounterHitBranch;
												}));
		const string& DisplayName =
			nullptr != pLivePattern && !pLivePattern->strDisplayName.empty()
				? pLivePattern->strDisplayName
				: (nullptr != pFallbackPattern && !pFallbackPattern->displayName.empty() ? pFallbackPattern->displayName
																						 : Boss.strPatternId);

		ImGui::Text("Server live: %s | Sequence %u", DisplayName.c_str(), Boss.iPatternSequence);
		Render_LogicCounterBadge(bHasCounterHitBranch);
		ImGui::SameLine();
		ImGui::Text("| Stage %u", Boss.iPatternStageIndex);

		if (nullptr != pFallbackPattern)
		{
			ImGui::TextColored(ImVec4(1.f, 0.72f, 0.18f, 1.f), "READ-ONLY PRODUCT FALLBACK");
		}

		ImGui::TextWrapped(
			"Action: %s%s%s",
			Boss.strActionId.empty() ? "None" : Boss.strActionId.c_str(),
			nullptr == pFallbackStage ? "" : " | Product Stage: ",
			nullptr == pFallbackStage ? "" : pFallbackStage->stageId.c_str());
	}
	else
	{
		ImGui::TextDisabled("Server live: IDLE");
	}

	const auto& History = m_LogicFlowObservedEdges.Get_History();

	// 판단 1. History에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!History.empty())
	{
		const BOSS_LOGIC_FLOW_OBSERVED_EDGE& Latest = History.back();
		ImGui::TextWrapped(
			"Latest fail-closed observation: %s / %s",
			Latest.strSourceStageId.c_str(),
			Latest.strOutcome.c_str());
	}

	// 판단 2. ‘Open Large Valtan Logic Pattern Window’에 선택 입력이 들어온 프레임에만 Open_LogicPattern을 호출한다.
	if (ImGui::Button("Open Large Valtan Logic Pattern Window"))
	{
		Open_LogicPattern();
		m_bLogicPatternOpenRequest = true;
	}
}

// 선택한 발탄 로직 패턴의 단계와 연결 내용을 표시한다.
void CValtanBossTool::Render_LogicPatternContent()
{
	if (!Can_DisplayValtanView(m_eGraphAdmission))
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());

		// 판단 1. ‘Retry Graph Load’에 선택 입력이 들어온 프레임에만 Reload_Graph을 호출한다.
		if (ImGui::Button("Retry Graph Load##logicPattern"))
		{
			(void)Reload_Graph();
		}

		return;
	}

	if (!m_bGraphReady && m_bProductFallbackReady)
	{
		Render_ProductFallbackLogicPattern();
		return;
	}

	if (!Can_MutateValtanView(m_eGraphAdmission))
	{
		ImGui::TextWrapped(
			"Valtan Logic Pattern is showing the previous admitted graph read-only: %s",
			m_strStatus.c_str());
	}

	const VALTAN_PATTERN_FLOW_SNAPSHOT& FlowPlayback = CValtanPatternFlowService::Get().Get_Snapshot();

	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	const bool_t bFlowLifecycleMatchesBoss =
		FlowPlayback.Is_InFlight() && Boss.isValid && !FlowPlayback.strCurrentPatternId.empty() &&
		FlowPlayback.strCurrentPatternId == Boss.strPatternId && 0u != FlowPlayback.iPatternSequence &&
		FlowPlayback.iPatternSequence == Boss.iPatternSequence;

	if (FlowPlayback.Is_InFlight())
	{
		ImGui::TextWrapped(
			"Current Flow: %s | Slot %u / %u | %s",
			FlowPlayback.strFlowId.empty() ? "Server Flow" : FlowPlayback.strFlowId.c_str(),
			static_cast<uint32_t>(FlowPlayback.iCurrentSlotOrdinal),
			static_cast<uint32_t>(FlowPlayback.iSlotCount),
			bFlowLifecycleMatchesBoss ? "LIVE SYNC" : "WAITING FOR LIVE SYNC");
	}

	string PatternId;
	bool_t bLivePattern = false;

	if (Boss.isValid && !Boss.strPatternId.empty())
	{
		PatternId = Boss.strPatternId;
		bLivePattern = true;
	}
	else if (!FlowPlayback.strCurrentPatternId.empty())
	{
		PatternId = FlowPlayback.strCurrentPatternId;
	}
	else
	{
		PatternId = m_strSelectedPatternId;
	}

	const VALTAN_PATTERN_VIEW* const pPattern = Find_TestPattern(PatternId);

	// 판단 2. pPattern의 멤버 strPatternId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPattern)
	{
		ImGui::TextWrapped("Current Pattern: %s", PatternId.empty() ? "None" : PatternId.c_str());
		ImGui::TextDisabled(
			"Start a Server Pattern or select one in Boss Verification to inspect its admitted blueprint.");
		return;
	}

	if (!Project_LogicFlowView(*pPattern))
	{
		ImGui::TextWrapped("%s", m_strLogicFlowStatus.c_str());
		return;
	}

	BOSS_LOGIC_FLOW_RENDER_CONTEXT Context;

	if (m_LogicFlowSelection.strPatternId == pPattern->strPatternId &&
		BOSS_LOGIC_FLOW_SELECTION_KIND::NONE != m_LogicFlowSelection.eKind)
	{
		Context.strSelectedStageId = m_LogicFlowSelection.strStageId;
	}
	else if (pPattern->strPatternId == m_strSelectedPatternId)
	{
		Context.strSelectedStageId = m_strSelectedStageId;
	}

	Context.strLiveActionId = bLivePattern ? string_view(Boss.strActionId) : string_view{};

	const auto& History = m_LogicFlowObservedEdges.Get_History();
	Context.pObservedEdge = History.empty() ? nullptr : &History.back();
	Context.bLivePattern = bLivePattern;
	Context.bAllowSelection = true;
	Context.fMinimumCanvasHeight = 560.f;

	// 판단 3. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable(
			"##LogicPatternWorkspace",
			2,
			ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp,
			ImGui::GetContentRegionAvail()))
	{
		ImGui::TableSetupColumn("Blueprint", ImGuiTableColumnFlags_WidthStretch, 0.72f);
		ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthStretch, 0.28f);
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::BeginChild("##LogicPatternCanvasPane", ImVec2(0.f, 0.f), false, ImGuiWindowFlags_NoScrollbar);
		BOSS_LOGIC_FLOW_SELECTION Selection;

		if (CBossLogicFlowRenderer::Render(m_LogicFlowView, Context, m_LogicFlowCanvasState, Selection))
		{
			m_LogicFlowSelection = std::move(Selection);
		}

		ImGui::EndChild();

		ImGui::TableNextColumn();
		ImGui::BeginChild("##LogicPatternInspectorPane", ImVec2(0.f, 0.f), false);
		Render_LogicPatternInspector(*pPattern, Boss, bLivePattern);
		ImGui::EndChild();
		ImGui::EndTable();
	}
}

// 호출 위치 · CValtanBossTool::Render_LogicPatternContent
// 라이브 보스 스냅샷에서 현재 패턴 ID·실행 순번·틱과 분기 정보를 확인할 수 있도록 로직 검사 패널에 표시한다.
void CValtanBossTool::Render_LogicPatternInspector(
	const VALTAN_PATTERN_VIEW& Pattern, const HUD_BOSS_STATE& Boss, const bool_t bLivePattern)
{
	ImGui::SeparatorText("Live snapshot");

	if (bLivePattern)
	{
		ImGui::TextWrapped("Pattern %s", Boss.strPatternId.c_str());
		ImGui::Text("Sequence %u", Boss.iPatternSequence);
		Render_LogicCounterBadge(m_LogicFlowView.bHasCounterHitBranch);
		ImGui::SameLine();
		ImGui::Text("| Stage %u | Tick %u", Boss.iPatternStageIndex, Boss.iServerTick);
		ImGui::TextWrapped("Action %s", Boss.strActionId.c_str());

		if (Boss.iResponseThreshold > 0u)
		{
			ImGui::TextWrapped(
				"Response: %u / %u confirmed HP damage",
				Boss.iResponseProgress,
				Boss.iResponseThreshold);
		}

		const bool_t bCounterable = LostArk::Shared::Has_BossCombatFlag(
			Boss.iBossCombatFlags,
			LostArk::Shared::BOSS_COMBAT_STATE_FLAG::COUNTERABLE);
		const bool_t bGroggy =
			LostArk::Shared::Has_BossCombatFlag(Boss.iBossCombatFlags, LostArk::Shared::BOSS_COMBAT_STATE_FLAG::GROGGY);

		ImGui::TextDisabled("COUNTERABLE %s | GROGGY %s", bCounterable ? "ON" : "OFF", bGroggy ? "ON" : "OFF");
	}
	else
	{
		ImGui::TextDisabled("Sequence --");
		Render_LogicCounterBadge(m_LogicFlowView.bHasCounterHitBranch);
		ImGui::TextDisabled("No matching live Server Pattern.");
	}

	string InspectorActionId;

	if (m_LogicFlowSelection.strPatternId == Pattern.strPatternId && !m_LogicFlowSelection.strActionId.empty())
	{
		InspectorActionId = m_LogicFlowSelection.strActionId;
	}
	else if (bLivePattern)
	{
		InspectorActionId = Boss.strActionId;
	}
	else if (Pattern.strPatternId == m_strSelectedPatternId)
	{
		const VALTAN_STAGE_VIEW* const pSelected = Find_SelectedStage(Pattern);

		// 판단 1. pSelected의 참조를 얻은 경우에만 멤버 strActionId에 접근한다.
		if (nullptr != pSelected)
		{
			InspectorActionId = pSelected->strActionId;
		}
	}

	const auto NodeAt = std::find_if(
		m_LogicFlowView.Nodes.begin(),
		m_LogicFlowView.Nodes.end(),
		[&InspectorActionId](const BOSS_LOGIC_FLOW_NODE_VIEW& Node)
		{
			return Node.strActionId == InspectorActionId;
		});

	ImGui::SeparatorText("Stage conditions");

	if (m_LogicFlowView.Nodes.end() == NodeAt)
	{
		ImGui::TextDisabled("Click a Stage or branch to inspect it.");
	}
	else
	{
		ImGui::Text("%s | %s", NodeAt->strStageKind.c_str(), NodeAt->strStageId.c_str());
		ImGui::TextWrapped("%s", NodeAt->strActionId.c_str());

		if (NodeAt->ConditionSummaries.empty())
		{
			ImGui::TextDisabled("No authored conditional input on this Stage.");
		}
		else
		{
			for (const string& Summary : NodeAt->ConditionSummaries)
			{
				ImGui::BulletText("%s", Summary.c_str());
			}
		}

		ImGui::TextDisabled(
			"Counter contract: %s",
			NodeAt->bCounterWindow ? "CLOSED" : (NodeAt->bCounterContractIncomplete ? "INCOMPLETE" : "N/A"));

		ImGui::SeparatorText("Outgoing branches");

		for (const ACTION_COMPOSITION_GRAPH_EDGE& Edge : m_LogicFlowView.Graph.Edges)
		{
			// 판단 2. 이번 순회의 ID 기준은 NodeAt이다. Edge.strSourceActionId 값이 다르면 이 항목을 건너뛴다.
			if (Edge.strSourceActionId != NodeAt->strActionId)
			{
				continue;
			}

			string Destination = !Edge.strTargetPatternId.empty()
									 ? ("Pattern " + Edge.strTargetPatternId)
									 : (!Edge.strTargetActionId.empty() ? Edge.strTargetActionId : "END");

			ImGui::BulletText(
				"%s -> %s%s",
				Edge.strOutcome.c_str(),
				Destination.c_str(),
				ACTION_COMPOSITION_GRAPH_EDGE_ORIGIN::DERIVED_TIMEOUT == Edge.eOrigin ? " (derived)" : "");
		}
	}

	if (BOSS_LOGIC_FLOW_SELECTION_KIND::BRANCH == m_LogicFlowSelection.eKind &&
		m_LogicFlowSelection.strPatternId == Pattern.strPatternId)
	{
		ImGui::SeparatorText("Selected branch");
		ImGui::Text("Outcome: %s", m_LogicFlowSelection.strOutcome.c_str());

		if (!m_LogicFlowSelection.strTargetPatternId.empty())
		{
			ImGui::TextWrapped("Target Pattern: %s", m_LogicFlowSelection.strTargetPatternId.c_str());
		}
		else if (!m_LogicFlowSelection.strTargetActionId.empty())
		{
			ImGui::TextWrapped("Target Action: %s", m_LogicFlowSelection.strTargetActionId.c_str());
		}
		else
		{
			ImGui::TextDisabled("Target: END");
		}
	}

	ImGui::SeparatorText("Observed edge history");
	ImGui::TextDisabled(
		"Only consecutive Server ticks plus one unique graph edge are admitted. Gaps and ambiguous targets stay blank.");

	const auto& History = m_LogicFlowObservedEdges.Get_History();

	if (History.empty())
	{
		ImGui::TextDisabled("No fail-closed edge observed yet.");
	}
	else
	{
		// 판단 3. ‘Clear observed history’에 선택 입력이 들어온 프레임에만 m_LogicFlowObservedEdges.Reset을 호출한다.
		if (ImGui::SmallButton("Clear observed history"))
		{
			m_LogicFlowObservedEdges.Reset();
		}

		for (auto At = History.rbegin(); At != History.rend(); ++At)
		{
			const string Destination = !At->strTargetPatternId.empty()
										   ? ("Pattern " + At->strTargetPatternId)
										   : (!At->strTargetActionId.empty() ? At->strTargetActionId : "END");

			ImGui::PushID(static_cast<int>(At->iObservationSequence));
			ImGui::TextWrapped(
				"#%llu  tick %u -> %u",
				static_cast<unsigned long long>(At->iObservationSequence),
				At->iSourceServerTick,
				At->iTargetServerTick);
			ImGui::TextWrapped(
				"%s / %s -> %s",
				At->strSourceStageId.c_str(),
				At->strOutcome.c_str(),
				Destination.c_str());
			ImGui::Separator();
			ImGui::PopID();
		}
	}
}

void CValtanBossTool::Render_ProductFallbackPatternList()
{
	ImGui::TextUnformatted("Generated Product Patterns");
	ImGui::TextDisabled("Selection is display-only; no Tool command is armed.");
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint(
		"##bossProductFallbackPatternSearch",
		"Search Product pattern...",
		m_PatternSearch.data(),
		m_PatternSearch.size());

	const string Query = m_PatternSearch.data();

	if (!ImGui::BeginChild("##bossProductFallbackPatternList", ImVec2(0.f, 0.f), true))
	{
		ImGui::EndChild();
		return;
	}

	size_t iVisible = 0u;

	for (const ENCOUNTER_PATTERN_REFERENCE& Pattern : m_ProductFallbackEncounterReference.Get_Patterns())
	{
		bool_t bMatches = Contains_CaseInsensitive(Pattern.patternId, Query) ||
						  Contains_CaseInsensitive(Pattern.displayName, Query) ||
						  Contains_CaseInsensitive(Pattern.actionId, Query);

		if (!bMatches)
		{
			bMatches = std::any_of(
				Pattern.stages.begin(),
				Pattern.stages.end(),
				[&Query](const ENCOUNTER_STAGE_REFERENCE& Stage)
				{
					return Contains_CaseInsensitive(Stage.stageId, Query) ||
						   Contains_CaseInsensitive(Stage.actionId, Query);
				});
		}

		if (!bMatches)
		{
			continue;
		}

		++iVisible;
		ImGui::PushID(Pattern.patternId.c_str());

		if (ImGui::Selectable(
				Pattern.displayName.empty() ? Pattern.patternId.c_str() : Pattern.displayName.c_str(),
				m_strSelectedPatternId == Pattern.patternId))
		{
			m_strSelectedPatternId = Pattern.patternId;
			m_strSelectedStageId = Pattern.stages.empty() ? string{} : Pattern.stages.front().stageId;
			m_bFollowLive = false;
			m_bRepeat = false;
			m_strRepeatPatternId.clear();
		}

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Product Pattern ID: %s\nEntry action: %s",
				Pattern.patternId.c_str(),
				Pattern.actionId.c_str());
		}

		ImGui::PopID();
	}

	if (0u == iVisible)
	{
		ImGui::TextDisabled("No Product pattern matches this search.");
	}

	ImGui::EndChild();
}

// 저작 패턴 대신 제품 자료를 표시할 때 선택된 패턴의 상세를 그린다.
void CValtanBossTool::Render_ProductFallbackSelectedPattern()
{
	const ENCOUNTER_PATTERN_REFERENCE* const pPattern = Find_ProductFallbackPattern(m_strSelectedPatternId);

	// 판단 1. pPattern의 멤버 displayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPattern)
	{
		ImGui::TextDisabled("Select a generated Product pattern on the left.");
		return;
	}

	ImGui::TextColored(ImVec4(1.f, 0.72f, 0.18f, 1.f), "READ-ONLY PRODUCT FALLBACK");
	ImGui::Text(
		"Selected: %s",
		pPattern->displayName.empty() ? pPattern->patternId.c_str() : pPattern->displayName.c_str());
	ImGui::TextWrapped("Pattern ID: %s | Entry action: %s", pPattern->patternId.c_str(), pPattern->actionId.c_str());
	ImGui::TextDisabled(
		"Target %s | Aim %s | %u ms total",
		pPattern->targetPolicy.c_str(),
		pPattern->aimPolicy.c_str(),
		pPattern->iTotalDurationMs);
	ImGui::TextWrapped(
		"This generated Product projection can identify patterns and live actions only. Strict split authoring did not pass, so Save, Restart, Play, Repeat, Next, and authoring branch edits remain unavailable.");

	// 판단 2. pPattern->stages에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (pPattern->stages.empty())
	{
		return;
	}

	const ENCOUNTER_STAGE_REFERENCE* pSelectedStage = Find_ProductFallbackStage(*pPattern, m_strSelectedStageId);

	if (nullptr == pSelectedStage)
	{
		m_strSelectedStageId = pPattern->stages.front().stageId;
		pSelectedStage = &pPattern->stages.front();
	}

	const string Preview = pSelectedStage->stageId + " / " + pSelectedStage->actionId;
	ImGui::SetNextItemWidth(-1.f);
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (ImGui::BeginCombo("##bossProductFallbackStage", Preview.c_str()))
	{
		for (const ENCOUNTER_STAGE_REFERENCE& Stage : pPattern->stages)
		{
			const bool_t bSelected = Stage.stageId == m_strSelectedStageId;
			const string Label = Stage.stageId + " / " + Stage.actionId;

			if (ImGui::Selectable(Label.c_str(), bSelected))
			{
				m_strSelectedStageId = Stage.stageId;
			}

			if (bSelected)
			{
				ImGui::SetItemDefaultFocus();
			}
		}

		ImGui::EndCombo();
	}

	pSelectedStage = Find_ProductFallbackStage(*pPattern, m_strSelectedStageId);

	// 판단 3. pSelectedStage의 참조를 얻은 경우에만 멤버 stageKind에 접근한다.
	if (nullptr != pSelectedStage)
	{
		ImGui::Text("%s | %u ms", pSelectedStage->stageKind.c_str(), pSelectedStage->iDurationMs);
		ImGui::TextWrapped("Action: %s", pSelectedStage->actionId.c_str());

		if (pSelectedStage->bHasCounterHitBranch)
		{
			ImGui::TextColored(ImVec4(0.36f, 0.86f, 0.96f, 1.f), "COUNTER");
		}
	}
}

// 제품 데이터에서 읽은 로직 패턴을 읽기 전용 탐색 화면에 표시한다.
void CValtanBossTool::Render_ProductFallbackLogicPattern()
{
	ImGui::TextColored(ImVec4(1.f, 0.72f, 0.18f, 1.f), "READ-ONLY PRODUCT FALLBACK");
	ImGui::TextWrapped("%s", m_strStatus.c_str());

	// 판단 1. ‘Retry Strict Graph Load’에 선택 입력이 들어온 프레임에만 Reload_Graph을 호출한다.
	if (ImGui::Button("Retry Strict Graph Load##logicProductFallback"))
	{
		(void)Reload_Graph();
	}

	ImGui::Separator();

	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	const bool_t bHasLivePattern =
		Boss.isValid && !Boss.strPatternId.empty() && nullptr != Find_ProductFallbackPattern(Boss.strPatternId);
	const string& PatternId = bHasLivePattern ? Boss.strPatternId : m_strSelectedPatternId;
	const ENCOUNTER_PATTERN_REFERENCE* const pPattern = Find_ProductFallbackPattern(PatternId);

	// 판단 2. pPattern의 멤버 stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPattern)
	{
		ImGui::TextDisabled("No live or selected generated Product pattern can be resolved.");
		return;
	}

	const bool_t bHasCounterHitBranch = std::any_of(
		pPattern->stages.begin(),
		pPattern->stages.end(),
		[](const ENCOUNTER_STAGE_REFERENCE& Stage)
		{
			return Stage.bHasCounterHitBranch;
		});

	ImGui::Text(
		"%s | %s",
		pPattern->displayName.empty() ? pPattern->patternId.c_str() : pPattern->displayName.c_str(),
		bHasLivePattern ? "SERVER LIVE" : "SELECTED");

	if (bHasLivePattern)
	{
		ImGui::Text("Sequence %u", Boss.iPatternSequence);
		Render_LogicCounterBadge(bHasCounterHitBranch);
		ImGui::SameLine();
		ImGui::Text("| Stage %u | Tick %u", Boss.iPatternStageIndex, Boss.iServerTick);
	}
	else if (bHasCounterHitBranch)
	{
		ImGui::TextColored(ImVec4(0.36f, 0.86f, 0.96f, 1.f), "COUNTER");
	}

	ImGui::TextDisabled(
		"Generated Product stage topology only. Conditional branch authoring requires a successful strict split join.");

	// 판단 3. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable(
			"##logicProductFallbackStages",
			4,
			ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("Stage");
		ImGui::TableSetupColumn("Kind");
		ImGui::TableSetupColumn("Action");
		ImGui::TableSetupColumn("Duration");
		ImGui::TableHeadersRow();

		for (const ENCOUNTER_STAGE_REFERENCE& Stage : pPattern->stages)
		{
			const bool_t bLive = bHasLivePattern && Stage.actionId == Boss.strActionId;
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::Text("%s%s", bLive ? "> " : "", Stage.stageId.c_str());
			ImGui::TableSetColumnIndex(1);
			ImGui::TextUnformatted(Stage.stageKind.c_str());
			ImGui::TableSetColumnIndex(2);
			ImGui::TextWrapped("%s", Stage.actionId.c_str());

			if (Stage.bHasCounterHitBranch)
			{
				ImGui::SameLine();
				ImGui::TextColored(ImVec4(0.36f, 0.86f, 0.96f, 1.f), "COUNTER");
			}

			ImGui::TableSetColumnIndex(3);
			ImGui::Text("%u ms", Stage.iDurationMs);
		}

		ImGui::EndTable();
	}

	if (bHasLivePattern && nullptr == Find_ProductFallbackStage(*pPattern, Boss.strActionId))
	{
		ImGui::TextWrapped(
			"Live action is not present in the generated Product fallback: %s",
			Boss.strActionId.c_str());
	}
}

void CValtanBossTool::Update_LogicFlowObservation()
{
	// 판단 1. HUD tick·Pattern sequence·action을 읽어 관찰된 graph edge 이력을
	// 갱신한다. 분기를 실행하거나 Server 결과를 추측하지 않는다.
	BOSS_LOGIC_FLOW_LIVE_SNAPSHOT Snapshot;
	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();
	Snapshot.bValid = Can_DisplayValtanView(m_eGraphAdmission) && m_bGraphReady && Boss.isValid &&
					  0u != Boss.iCurrentHp && !Boss.strPatternId.empty() && !Boss.strActionId.empty();
	Snapshot.iServerTick = Boss.iServerTick;
	Snapshot.iPatternSequence = Boss.iPatternSequence;
	Snapshot.strPatternId = Boss.strPatternId;
	Snapshot.strActionId = Boss.strActionId;

	const BOSS_LOGIC_FLOW_VIEW* pCurrentView = nullptr;

	if (Snapshot.bValid)
	{
		const VALTAN_PATTERN_VIEW* const pPattern = Find_TestPattern(Snapshot.strPatternId);

		if (nullptr != pPattern && Project_LogicFlowView(*pPattern))
		{
			pCurrentView = &m_LogicFlowView;
		}
	}

	(void)m_LogicFlowObservedEdges.Observe(Snapshot, pCurrentView, nullptr);
}

bool_t CValtanBossTool::Project_LogicFlowView(const VALTAN_PATTERN_VIEW& Pattern)
{
	// 판단 1. 패턴 ID와 원본 세대가 같으면 기존 그래프 뷰를 재사용하고 바뀌면 최신 패턴에서 다시 구성한다.
	if (m_LogicFlowView.strPatternId == Pattern.strPatternId &&
		m_LogicFlowView.Graph.iSourceGeneration == m_iLogicFlowSourceGeneration)
	{
		return true;
	}

	ACTION_COMPOSITION_GRAPH_ERROR Error;

	if (!CBossLogicFlowViewModel::Project(Pattern, m_iLogicFlowSourceGeneration, m_LogicFlowView, Error))
	{
		m_strLogicFlowStatus = Error.strMessage.empty() ? "Valtan Logic Pattern projection failed." : Error.strMessage;
		return false;
	}

	if (m_LogicFlowSelection.strPatternId != Pattern.strPatternId)
	{
		m_LogicFlowSelection.Clear();
	}

	m_strLogicFlowStatus = "Valtan Logic Pattern projected from the admitted Pattern graph.";

	return true;
}

void CValtanBossTool::Render_FlowGraphEditor()
{
	const VALTAN_PATTERN_FLOW_DEFINITION* const pFlow = m_FlowDocument.Get_DefaultFlow();

	// 판단 1. pFlow의 멤버 Nodes에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pFlow)
	{
		ImGui::TextDisabled("No saved Pattern Flow is loaded.");
		return;
	}

	const VALTAN_PATTERN_FLOW_SNAPSHOT& Playback = CValtanPatternFlowService::Get().Get_Snapshot();

	const bool_t bEditingLocked =
		Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool) || !Can_MutateValtanView(m_eGraphAdmission) ||
		CValtanPatternFlowService::Get().Has_PendingStart() ||
		CValtanPatternTestService::Get().Has_PlaybackOwnership() || Is_ServerArenaPresetPending();

	ImGui::Text("Pattern Flow  |  %zu Patterns", pFlow->Nodes.size());
	ImGui::SameLine();
	ImGui::BeginDisabled(bEditingLocked);

	if (ImGui::Button("Add From Pattern Slot..."))
	{
		ImGui::OpenPopup("##addBossFlowGraphNode");
	}

	ImGui::EndDisabled();

	//노드 추가는 문서 draft를 교체하므로 팝업 전에 얻은 Flow 포인터를 이 프레임에서 다시 사용하지 않는다.
	if (Render_AddPatternNodePopup())
	{
		return;
	}

	if (CValtanPatternFlowDocument::Has_LegacyLinearProjection(*pFlow))
	{
		ImGui::TextColored(ImVec4(0.38f, 0.88f, 0.58f, 1.f), "Ready for Server playback");
	}
	else
	{
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.25f, 1.f), "Draft has a custom route");
		ImGui::TextDisabled("Save is available. Choose one Next Pattern per row before Server playback.");
	}

	if (ImGui::BeginChild("##bossPatternFlowGraphCanvas", ImVec2(0.f, 0.f), true))
	{
		// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		// 허용 조건 1. 패턴·다음 패턴·대기 시간을 포함한 네 열은 ImGui가 해당 프레임에 실제 표를 열었을 때 구성한다. 열
		// 수 없으면 행 렌더와 EndTable 호출을 건너뛴다.
		if (ImGui::BeginTable(
				"##bossPatternRouteTable",
				4,
				ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
					ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY,
				ImVec2(0.f, 0.f)))
		{
			ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 34.f);
			ImGui::TableSetupColumn("Pattern", ImGuiTableColumnFlags_WidthStretch, 1.35f);
			ImGui::TableSetupColumn("Next Pattern", ImGuiTableColumnFlags_WidthStretch, 1.f);
			ImGui::TableSetupColumn("Wait", ImGuiTableColumnFlags_WidthFixed, 76.f);
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableHeadersRow();

			for (size_t index = 0u; index < pFlow->Nodes.size(); ++index)
			{
				const VALTAN_PATTERN_FLOW_NODE& Node = pFlow->Nodes[index];
				const VALTAN_PATTERN_VIEW* const pPattern = Find_TestPattern(Node.strPatternId);
				const string Name = nullptr != pPattern && !pPattern->strDisplayName.empty() ? pPattern->strDisplayName
																							 : Node.strPatternId;
				const bool_t bSelected = m_strSelectedFlowSlotId == Node.strNodeId && m_strSelectedFlowEdgeId.empty();
				const bool_t bEntry = pFlow->strEntryNodeId == Node.strNodeId;
				const bool_t bLive = Playback.strFlowRevision == m_FlowDocument.Get_SourceRevision() &&
									 Playback.strCurrentSlotId == Node.strNodeId;
				const bool_t bLinkSource = m_strFlowLinkSourceNodeId == Node.strNodeId;
				const auto Outgoing = std::find_if(
					pFlow->Edges.begin(),
					pFlow->Edges.end(),
					[&Node](const VALTAN_PATTERN_FLOW_EDGE& Edge)
					{
						return Edge.strFromNodeId == Node.strNodeId;
					});

				ImGui::PushID(Node.strNodeId.c_str());
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::Text("%02zu", index + 1u);

				ImGui::TableSetColumnIndex(1);
				string PatternLabel = Name;

				if (bEntry)
				{
					PatternLabel += "  [First]";
				}

				if (bLive)
				{
					PatternLabel += "  [Playing]";
				}

				if (bLinkSource)
				{
					PatternLabel += "  [Choose Next]";
				}

				if (ImGui::Selectable(PatternLabel.c_str(), bSelected, ImGuiSelectableFlags_None))
				{
					m_strSelectedFlowSlotId = Node.strNodeId;
					m_strSelectedFlowEdgeId.clear();
				}

				// 판단 2-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip(
						"Node: %s\nPattern: %s\nTimeout: %u ms",
						Node.strNodeId.c_str(),
						Node.strPatternId.c_str(),
						Node.iWatchdogMs);
				}

				ImGui::TableSetColumnIndex(2);

				if (pFlow->Edges.end() == Outgoing)
				{
					ImGui::TextDisabled("End");
				}
				else
				{
					const auto Target = std::find_if(
						pFlow->Nodes.begin(),
						pFlow->Nodes.end(),
						[&Outgoing](const VALTAN_PATTERN_FLOW_NODE& Candidate)
						{
							return Candidate.strNodeId == Outgoing->strToNodeId;
						});
					const VALTAN_PATTERN_VIEW* const pTargetPattern =
						pFlow->Nodes.end() == Target ? nullptr : Find_TestPattern(Target->strPatternId);
					string NextName = pFlow->Nodes.end() == Target
										  ? string("Missing Pattern")
										  : (nullptr != pTargetPattern && !pTargetPattern->strDisplayName.empty()
												 ? pTargetPattern->strDisplayName
												 : Target->strPatternId);

					if (Outgoing->iMaxTraversals.has_value())
					{
						NextName += "  [Repeat]";
					}

					const bool_t bEdgeSelected = m_strSelectedFlowEdgeId == Outgoing->strEdgeId;
					ImGui::PushID(Outgoing->strEdgeId.c_str());

					if (ImGui::Selectable(NextName.c_str(), bEdgeSelected, ImGuiSelectableFlags_None))
					{
						m_strSelectedFlowEdgeId = Outgoing->strEdgeId;
						m_strSelectedFlowSlotId = Node.strNodeId;
					}

					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip(
							"Edge: %s\nFrom: %s\nTo: %s",
							Outgoing->strEdgeId.c_str(),
							Outgoing->strFromNodeId.c_str(),
							Outgoing->strToNodeId.c_str());
					}

					ImGui::PopID();

					ImGui::TableSetColumnIndex(3);
					char_t WaitLabel[64]{};
					std::snprintf(WaitLabel, sizeof(WaitLabel), "%u ms##wait", Outgoing->iPursuitMs);
					ImGui::PushID(Outgoing->strEdgeId.c_str());

					if (ImGui::Selectable(WaitLabel, bEdgeSelected, ImGuiSelectableFlags_None))
					{
						m_strSelectedFlowEdgeId = Outgoing->strEdgeId;
						m_strSelectedFlowSlotId = Node.strNodeId;
					}

					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("Wait before the next Pattern starts.");
					}

					ImGui::PopID();
				}

				ImGui::PopID();
			}

			ImGui::EndTable();
		}
	}

	ImGui::EndChild();
}

// 현재 패턴 흐름의 순서대로 슬롯을 표시하고 선택·편집 입력을 받는다.
void CValtanBossTool::Render_FlowSlotList()
{
	const VALTAN_PATTERN_FLOW_SNAPSHOT& Playback = CValtanPatternFlowService::Get().Get_Snapshot();

	const bool_t bEditingLocked =
		Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool) || !Can_MutateValtanView(m_eGraphAdmission) ||
		CValtanPatternFlowService::Get().Has_PendingStart() ||
		CValtanPatternTestService::Get().Has_PlaybackOwnership() || Is_ServerArenaPresetPending();

	ImGui::TextUnformatted("Ordered Slots");
	ImGui::SameLine();
	ImGui::BeginDisabled(bEditingLocked);

	if (ImGui::Button("Add From Pattern Slot..."))
	{
		ImGui::OpenPopup("##addBossFlowPattern");
	}

	ImGui::EndDisabled();
	Render_AddPatternPopup();

	const VALTAN_PATTERN_FLOW_DEFINITION* pFlow = m_FlowDocument.Get_DefaultFlow();

	// 판단 1. pFlow의 멤버 Slots에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pFlow)
	{
		ImGui::TextDisabled("No admitted Flow is loaded.");
		return;
	}

	if (ImGui::BeginChild("##bossPatternFlowSlots", ImVec2(0.f, -42.f), true))
	{
		for (size_t i = 0u; i < pFlow->Slots.size(); ++i)
		{
			const VALTAN_PATTERN_FLOW_SLOT& Slot = pFlow->Slots[i];
			const VALTAN_PATTERN_VIEW* pPattern = Find_TestPattern(Slot.strPatternId);
			const string Name =
				nullptr != pPattern && !pPattern->strDisplayName.empty() ? pPattern->strDisplayName : Slot.strPatternId;
			char_t Label[512]{};
			const bool_t bLive = Playback.strFlowRevision == m_FlowDocument.Get_SourceRevision() &&
								 Playback.strCurrentSlotId == Slot.strSlotId;

			std::snprintf(Label, sizeof(Label), "%02zu  %s%s", i + 1u, Name.c_str(), bLive ? "  [LIVE]" : "");
			ImGui::PushID(Slot.strSlotId.c_str());

			if (ImGui::Selectable(Label, m_strSelectedFlowSlotId == Slot.strSlotId))
			{
				m_strSelectedFlowSlotId = Slot.strSlotId;
			}

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				if (nullptr != pPattern)
				{
					ImGui::SetTooltip(
						"Slot: %s\n%s",
						Slot.strSlotId.c_str(),
						CValtanPatternTree::Build_PatternIdentitySummary(*pPattern).c_str());
				}
				else
				{
					ImGui::SetTooltip(
						"Slot: %s\nPattern ID: %s (outside shared inventory)",
						Slot.strSlotId.c_str(),
						Slot.strPatternId.c_str());
				}
			}

			ImGui::PopID();
		}

		// 판단 3. pFlow->Slots에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (pFlow->Slots.empty())
		{
			ImGui::TextDisabled("Add a Pattern from the shared All Effects inventory.");
		}
	}

	ImGui::EndChild();

	const VALTAN_PATTERN_FLOW_SLOT* pSelected = Find_SelectedFlowSlot();
	const auto SelectedAt = nullptr == pSelected ? pFlow->Slots.end()
												 : std::find_if(
													   pFlow->Slots.begin(),
													   pFlow->Slots.end(),
													   [this](const VALTAN_PATTERN_FLOW_SLOT& Slot)
													   {
														   return Slot.strSlotId == m_strSelectedFlowSlotId;
													   });
	const bool_t bHasSelection = pFlow->Slots.end() != SelectedAt;
	const bool_t bSelectedIsEntry = nullptr != pSelected && Is_OptionalEntryPatternId(pSelected->strPatternId);
	const bool_t bFirstIsEntry = !pFlow->Slots.empty() && Is_OptionalEntryPatternId(pFlow->Slots.front().strPatternId);
	const bool_t bWouldCrossEntry = bHasSelection && bFirstIsEntry && SelectedAt == std::next(pFlow->Slots.begin());
	const bool_t bCanMoveUp = bHasSelection && SelectedAt != pFlow->Slots.begin() && !bWouldCrossEntry;
	const bool_t bCanMoveDown = bHasSelection && std::next(SelectedAt) != pFlow->Slots.end() && !bSelectedIsEntry;
	ImGui::BeginDisabled(bEditingLocked || !bCanMoveUp);

	if (ImGui::Button("Up"))
	{
		string Status;

		if (!m_FlowDocument.Move_Slot(m_strSelectedFlowSlotId, -1, Build_AdmittedPatternIds(), Status))
		{
			m_strFlowStatus = Status;
		}
		else
		{
			m_strFlowStatus = Status;
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(bEditingLocked || !bCanMoveDown);

	if (ImGui::Button("Down"))
	{
		string Status;

		if (!m_FlowDocument.Move_Slot(m_strSelectedFlowSlotId, 1, Build_AdmittedPatternIds(), Status))
		{
			m_strFlowStatus = Status;
		}
		else
		{
			m_strFlowStatus = Status;
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(bEditingLocked || !bHasSelection);

	// 판단 4. ‘Discard Selected’에 선택 입력이 들어온 프레임에만 m_strFlowStatus에 Status 값을 저장한다.
	if (ImGui::Button("Discard Selected"))
	{
		const size_t OldIndex = static_cast<size_t>(std::distance(pFlow->Slots.begin(), SelectedAt));
		const string RemovedSlotId = m_strSelectedFlowSlotId;
		string Status;

		if (m_FlowDocument.Remove_Slot(RemovedSlotId, Status))
		{
			const VALTAN_PATTERN_FLOW_DEFINITION* pUpdated = m_FlowDocument.Get_DefaultFlow();

			if (nullptr == pUpdated || pUpdated->Slots.empty())
			{
				m_strSelectedFlowSlotId.clear();
			}
			else
			{
				m_strSelectedFlowSlotId = pUpdated->Slots[std::min(OldIndex, pUpdated->Slots.size() - 1u)].strSlotId;
			}
		}

		m_strFlowStatus = Status;
	}

	ImGui::EndDisabled();
}

// 선택된 흐름 슬롯의 패턴·실행 설정을 상세 화면에 표시한다.
void CValtanBossTool::Render_FlowSelectedSlot()
{
	const VALTAN_PATTERN_FLOW_DEFINITION* const pFlow = m_FlowDocument.Get_DefaultFlow();

	// 판단 1. pFlow의 멤버 Nodes에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pFlow)
	{
		return;
	}

	const VALTAN_PATTERN_FLOW_NODE* const pNode = Find_SelectedFlowNode();
	const VALTAN_PATTERN_FLOW_EDGE* const pEdge = Find_SelectedFlowEdge();
	const VALTAN_PATTERN_VIEW* const pPattern = nullptr == pNode ? nullptr : Find_TestPattern(pNode->strPatternId);
	CValtanPatternFlowService& FlowService = CValtanPatternFlowService::Get();

	const bool_t bEditingLocked = Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool) ||
								  !Can_MutateValtanView(m_eGraphAdmission) || FlowService.Has_PendingStart() ||
								  CValtanPatternTestService::Get().Has_PlaybackOwnership() ||
								  Is_ServerArenaPresetPending();

	const vector<string> AdmittedIds = Build_AdmittedPatternIds();

	if (nullptr == pNode || nullptr == pPattern)
	{
		ImGui::TextUnformatted("Select a Pattern on the left.");
	}
	else
	{
		const auto NodeAt = std::find_if(
			pFlow->Nodes.begin(),
			pFlow->Nodes.end(),
			[this](const VALTAN_PATTERN_FLOW_NODE& Node)
			{
				return Node.strNodeId == m_strSelectedFlowSlotId;
			});
		const size_t Ordinal =
			pFlow->Nodes.end() == NodeAt ? 0u : static_cast<size_t>(std::distance(pFlow->Nodes.begin(), NodeAt)) + 1u;

		ImGui::Text(
			"%02zu  %s",
			Ordinal,
			pPattern->strDisplayName.empty() ? pPattern->strPatternId.c_str() : pPattern->strDisplayName.c_str());

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Node: %s\nPattern: %s", pNode->strNodeId.c_str(), pNode->strPatternId.c_str());
		}

		ImGui::TextWrapped("%s", CValtanPatternTree::Build_PatternIdentitySummary(*pPattern).c_str());

		ImGui::SeparatorText("Pattern Order");
		ImGui::BeginDisabled(bEditingLocked);

		const bool_t bLinearOrder = CValtanPatternFlowDocument::Has_LegacyLinearProjection(*pFlow);
		const auto LinearSlotAt = !bLinearOrder ? pFlow->Slots.end()
												: std::find_if(
													  pFlow->Slots.begin(),
													  pFlow->Slots.end(),
													  [this](const VALTAN_PATTERN_FLOW_SLOT& Slot)
													  {
														  return Slot.strSlotId == m_strSelectedFlowSlotId;
													  });
		const bool_t bHasLinearSelection = bLinearOrder && pFlow->Slots.end() != LinearSlotAt;
		const bool_t bSelectedIsEntrance =
			bHasLinearSelection && "VALTAN_ENTRANCE_CINEMATIC" == LinearSlotAt->strPatternId;
		const bool_t bFirstIsEntrance =
			bLinearOrder && !pFlow->Slots.empty() && "VALTAN_ENTRANCE_CINEMATIC" == pFlow->Slots.front().strPatternId;
		const bool_t bWouldCrossEntrance =
			bHasLinearSelection && bFirstIsEntrance && LinearSlotAt == std::next(pFlow->Slots.begin());
		const bool_t bCanMoveUp = bHasLinearSelection && LinearSlotAt != pFlow->Slots.begin() && !bWouldCrossEntrance;
		const bool_t bCanMoveDown =
			bHasLinearSelection && std::next(LinearSlotAt) != pFlow->Slots.end() && !bSelectedIsEntrance;
		bool_t bOrderMutated = false;
		ImGui::BeginDisabled(!bCanMoveUp);

		// 판단 3. ‘Up’에 선택 입력이 들어온 프레임에만 m_strFlowStatus에 std::move(Status) 값을 저장한다.
		if (ImGui::Button("Up##FlowGraphOrder"))
		{
			string Status;
			bOrderMutated = m_FlowDocument.Move_Slot(pNode->strNodeId, -1, AdmittedIds, Status);
			m_strFlowStatus = std::move(Status);
		}

		ImGui::EndDisabled();

		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !bLinearOrder)
		{
			ImGui::SetTooltip("Up/Down is available when this route is one saved-order-compatible linear chain.");
		}

		if (bOrderMutated)
		{
			m_strSelectedFlowEdgeId.clear();
			ImGui::EndDisabled();
			return;
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(!bCanMoveDown);

		if (ImGui::Button("Down##FlowGraphOrder"))
		{
			string Status;
			bOrderMutated = m_FlowDocument.Move_Slot(pNode->strNodeId, 1, AdmittedIds, Status);
			m_strFlowStatus = std::move(Status);
		}

		ImGui::EndDisabled();

		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !bLinearOrder)
		{
			ImGui::SetTooltip("Up/Down is available when this route is one saved-order-compatible linear chain.");
		}

		if (bOrderMutated)
		{
			m_strSelectedFlowEdgeId.clear();
			ImGui::EndDisabled();
			return;
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(pFlow->strEntryNodeId == pNode->strNodeId);

		if (ImGui::Button("Make First Pattern"))
		{
			string Status;

			if (m_FlowDocument.Set_EntryNode(pNode->strNodeId, AdmittedIds, Status))
			{
				m_strFlowStatus = std::move(Status);
				ImGui::EndDisabled();
				ImGui::EndDisabled();
				return;
			}

			m_strFlowStatus = std::move(Status);
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(pFlow->Nodes.size() <= 1u);

		if (ImGui::Button("Discard Selected"))
		{
			const string RemovedNodeId = pNode->strNodeId;
			string Status;

			if (m_FlowDocument.Remove_Node(RemovedNodeId, AdmittedIds, Status))
			{
				const VALTAN_PATTERN_FLOW_DEFINITION* const pUpdated = m_FlowDocument.Get_DefaultFlow();

				m_strSelectedFlowSlotId = nullptr == pUpdated ? string{} : pUpdated->strEntryNodeId;
				m_strSelectedFlowEdgeId.clear();

				if (m_strFlowLinkSourceNodeId == RemovedNodeId)
				{
					m_strFlowLinkSourceNodeId.clear();
				}

				m_strFlowStatus = std::move(Status);
				ImGui::EndDisabled();
				ImGui::EndDisabled();
				return;
			}

			m_strFlowStatus = std::move(Status);
		}

		ImGui::EndDisabled();

		bool_t bWatchdogEnabled = 0u != pNode->iWatchdogMs;

		if (ImGui::Checkbox("Pattern Timeout", &bWatchdogEnabled))
		{
			string Status;
			const uint32_t Watchdog = bWatchdogEnabled ? CValtanPatternFlowDocument::MIN_NODE_WATCHDOG_MS : 0u;

			if (m_FlowDocument.Set_NodeWatchdogMs(pNode->strNodeId, Watchdog, AdmittedIds, Status))
			{
				m_strFlowStatus = std::move(Status);
				ImGui::EndDisabled();
				return;
			}

			m_strFlowStatus = std::move(Status);
		}

		if (0u != pNode->iWatchdogMs)
		{
			int32_t WatchdogMs = static_cast<int32_t>(pNode->iWatchdogMs);
			ImGui::SetNextItemWidth(230.f);

			if (ImGui::SliderInt(
					"Timeout (ms)",
					&WatchdogMs,
					static_cast<int32_t>(CValtanPatternFlowDocument::MIN_NODE_WATCHDOG_MS),
					static_cast<int32_t>(CValtanPatternFlowDocument::MAX_NODE_WATCHDOG_MS),
					"%d ms",
					ImGuiSliderFlags_AlwaysClamp))
			{
				string Status;

				if (m_FlowDocument
						.Set_NodeWatchdogMs(pNode->strNodeId, static_cast<uint32_t>(WatchdogMs), AdmittedIds, Status))
				{
					m_strFlowStatus = std::move(Status);
					ImGui::EndDisabled();
					return;
				}

				m_strFlowStatus = std::move(Status);
			}
		}

		if (m_strFlowLinkSourceNodeId.empty())
		{
			if (ImGui::Button("Choose Next Pattern"))
			{
				m_strFlowLinkSourceNodeId = pNode->strNodeId;
				m_strSelectedFlowEdgeId.clear();
				m_strFlowStatus = "Choose the destination Pattern on the left, then confirm it here.";
			}
		}
		else
		{
			const auto SourceNode = std::find_if(
				pFlow->Nodes.begin(),
				pFlow->Nodes.end(),
				[this](const VALTAN_PATTERN_FLOW_NODE& Candidate)
				{
					return Candidate.strNodeId == m_strFlowLinkSourceNodeId;
				});
			const VALTAN_PATTERN_VIEW* const pSourcePattern =
				pFlow->Nodes.end() == SourceNode ? nullptr : Find_TestPattern(SourceNode->strPatternId);
			const string SourceName = pFlow->Nodes.end() == SourceNode
										  ? string("Missing Pattern")
										  : (nullptr != pSourcePattern && !pSourcePattern->strDisplayName.empty()
												 ? pSourcePattern->strDisplayName
												 : SourceNode->strPatternId);

			ImGui::TextWrapped("From: %s", SourceName.c_str());
			ImGui::TextWrapped(
				"To: %s",
				pPattern->strDisplayName.empty() ? pPattern->strPatternId.c_str() : pPattern->strDisplayName.c_str());
			int32_t Traversals = static_cast<int32_t>(m_iFlowLinkMaximumTraversals);
			ImGui::SetNextItemWidth(230.f);

			if (ImGui::SliderInt(
					"Repeat returns",
					&Traversals,
					1,
					static_cast<int32_t>(CValtanPatternFlowDocument::MAX_EDGE_TRAVERSALS),
					"%d",
					ImGuiSliderFlags_AlwaysClamp))
			{
				m_iFlowLinkMaximumTraversals = static_cast<uint32_t>(Traversals);
			}

			ImGui::TextDisabled("After reaching the destination once, repeat this return a limited number of times.");

			if (ImGui::Button("Set Next to Selected"))
			{
				string EdgeId;
				string Status;

				if (m_FlowDocument.Connect_CompletedEdge(
						m_strFlowLinkSourceNodeId,
						pNode->strNodeId,
						pFlow->iDefaultPursuitMs,
						m_iFlowLinkMaximumTraversals,
						AdmittedIds,
						EdgeId,
						Status))
				{
					m_strSelectedFlowEdgeId = EdgeId;
					m_strFlowLinkSourceNodeId.clear();
					m_strFlowStatus = std::move(Status);
					ImGui::EndDisabled();
					return;
				}

				m_strFlowStatus = std::move(Status);
			}

			ImGui::SameLine();

			if (ImGui::Button("Cancel"))
			{
				m_strFlowLinkSourceNodeId.clear();
				m_strFlowStatus = "Cancelled the pending Flow link.";
			}
		}

		ImGui::EndDisabled();
	}

	// 판단 4. pEdge의 참조를 얻은 경우에만 멤버 strToNodeId에 접근한다.
	if (nullptr != pEdge)
	{
		const auto TargetNode = std::find_if(
			pFlow->Nodes.begin(),
			pFlow->Nodes.end(),
			[pEdge](const VALTAN_PATTERN_FLOW_NODE& Candidate)
			{
				return Candidate.strNodeId == pEdge->strToNodeId;
			});
		const VALTAN_PATTERN_VIEW* const pTargetPattern =
			pFlow->Nodes.end() == TargetNode ? nullptr : Find_TestPattern(TargetNode->strPatternId);
		const string TargetName =
			pFlow->Nodes.end() == TargetNode
				? string("Missing Pattern")
				: (nullptr != pTargetPattern && !pTargetPattern->strDisplayName.empty() ? pTargetPattern->strDisplayName
																						: TargetNode->strPatternId);

		ImGui::SeparatorText("Next Pattern");
		ImGui::TextWrapped("%s", TargetName.c_str());

		// 판단 4-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"Edge: %s\nFrom: %s\nTo: %s",
				pEdge->strEdgeId.c_str(),
				pEdge->strFromNodeId.c_str(),
				pEdge->strToNodeId.c_str());
		}

		ImGui::BeginDisabled(bEditingLocked);
		int32_t EdgePursuitMs = static_cast<int32_t>(pEdge->iPursuitMs);
		ImGui::SetNextItemWidth(230.f);

		// 판단 4-2. ‘Wait before next (ms)’의 값이 실제로 바뀐 경우에만 m_strFlowStatus에 std::move(Status) 값을 저장한다.
		if (ImGui::SliderInt("Wait before next (ms)", &EdgePursuitMs, 0, 10000, "%d ms", ImGuiSliderFlags_AlwaysClamp))
		{
			string Status;

			if (m_FlowDocument
					.Set_EdgePursuitMs(pEdge->strEdgeId, static_cast<uint32_t>(EdgePursuitMs), AdmittedIds, Status))
			{
				m_strFlowStatus = std::move(Status);
				ImGui::EndDisabled();
				return;
			}

			m_strFlowStatus = std::move(Status);
		}

		if (pEdge->iMaxTraversals.has_value())
		{
			int32_t Traversals = static_cast<int32_t>(*pEdge->iMaxTraversals);
			ImGui::SetNextItemWidth(230.f);

			if (ImGui::SliderInt(
					"Repeat returns",
					&Traversals,
					1,
					static_cast<int32_t>(CValtanPatternFlowDocument::MAX_EDGE_TRAVERSALS),
					"%d",
					ImGuiSliderFlags_AlwaysClamp))
			{
				string Status;

				if (m_FlowDocument.Set_EdgeMaxTraversals(
						pEdge->strEdgeId,
						static_cast<uint32_t>(Traversals),
						AdmittedIds,
						Status))
				{
					m_strFlowStatus = std::move(Status);
					ImGui::EndDisabled();
					return;
				}

				m_strFlowStatus = std::move(Status);
			}
		}
		else
		{
			ImGui::TextDisabled("This is the normal next Pattern. A repeated return also exposes a repeat count.");
		}

		if (ImGui::Button("Remove Next Pattern"))
		{
			string Status;

			if (m_FlowDocument.Remove_Edge(pEdge->strEdgeId, AdmittedIds, Status))
			{
				m_strSelectedFlowEdgeId.clear();
				m_strFlowStatus = std::move(Status);
				ImGui::EndDisabled();
				return;
			}

			m_strFlowStatus = std::move(Status);
		}

		ImGui::EndDisabled();
	}

	ImGui::SeparatorText("Run Limit");
	int32_t MaxTransitions = static_cast<int32_t>(pFlow->iMaxTransitionsPerRun);
	ImGui::BeginDisabled(bEditingLocked);
	ImGui::SetNextItemWidth(230.f);

	if (ImGui::SliderInt(
			"Maximum Pattern changes",
			&MaxTransitions,
			static_cast<int32_t>(CValtanPatternFlowDocument::MIN_TRANSITIONS_PER_RUN),
			static_cast<int32_t>(CValtanPatternFlowDocument::MAX_TRANSITIONS_PER_RUN),
			"%d",
			ImGuiSliderFlags_AlwaysClamp))
	{
		string Status;

		if (m_FlowDocument.Set_MaxTransitionsPerRun(static_cast<uint32_t>(MaxTransitions), AdmittedIds, Status))
		{
			m_strFlowStatus = std::move(Status);
			ImGui::EndDisabled();
			return;
		}

		m_strFlowStatus = std::move(Status);
	}

	ImGui::EndDisabled();
	ImGui::TextDisabled("Stops a repeated route after this many Pattern changes.");

	const VALTAN_PATTERN_FLOW_SNAPSHOT& Playback = FlowService.Get_Snapshot();
	const VALTAN_PATTERN_TEST_SNAPSHOT& Isolated = CValtanPatternTestService::Get().Get_Snapshot();

	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	const HUD_PLAYER_STATE& Player = CCombatHUDViewModel::Get().Get_Player();

	const bool_t bRuntimeReady = CNetworkManager::Get().Is_Connected() && Boss.isValid && Player.isValid &&
								 0u != Player.iCurrentHp && Player.isCombatReady;

	const bool_t bCanPreview = Can_MutateValtanView(m_eGraphAdmission) && nullptr != pNode && nullptr != pPattern &&
							   bRuntimeReady && !FlowService.Has_PlaybackOwnership() &&
							   !CValtanPatternTestService::Get().Has_PlaybackOwnership() &&
							   !Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool);

	ImGui::BeginDisabled(!bCanPreview);

	if (ImGui::Button("Preview Isolated"))
	{
		(void)Preview_SelectedFlowSlotIsolated();
	}

	ImGui::EndDisabled();
	ImGui::TextDisabled("Uses the same Server single-pattern path as Play Selected.");

	ImGui::SeparatorText("Flow Playback");
	int32_t PursuitMs = static_cast<int32_t>(pFlow->iDefaultPursuitMs);
	ImGui::BeginDisabled(bEditingLocked);
	ImGui::SetNextItemWidth(190.f);

	if (ImGui::SliderInt(
			"Set every transition wait (ms)",
			&PursuitMs,
			100,
			10000,
			"%d ms",
			ImGuiSliderFlags_AlwaysClamp))
	{
		string Status;

		if (m_FlowDocument.Set_InterStepPursuitMs(static_cast<uint32_t>(PursuitMs), Status))
		{
			m_strFlowStatus = std::move(Status);
			ImGui::EndDisabled();
			return;
		}

		m_strFlowStatus = std::move(Status);
	}

	ImGui::EndDisabled();
	ImGui::TextDisabled("Bulk edit only. Use Wait before next on a selected transition to change one gap.");

	const bool_t bSavedClean =
		m_FlowDocument.Is_Ready() && !m_FlowDocument.Is_Dirty() && !m_FlowDocument.Has_ExternalConflict();
	string DraftValidationStatus;
	const bool_t bDraftAdmitted = CValtanPatternFlowDocument::Validate(
		m_FlowDocument.Get_Draft(),
		Build_AdmittedPatternIds(),
		DraftValidationStatus);
	const bool_t bHasServerProjection = CValtanPatternFlowDocument::Has_LegacyLinearProjection(*pFlow);
	ImGui::BeginDisabled(
		!Playback.Is_InFlight() || 0u == Playback.iRoomFlowEpoch || Playback.bStopAfterCurrentRequested);

	if (ImGui::Button("Stop After Current##flow"))
	{
		string Status;

		if (Can_MutateCanonicalGraph(Status))
		{
			(void)CValtanPatternFlowService::Get().Stop_AfterCurrent(Status);
		}

		m_strFlowStatus = Status;
	}

	ImGui::EndDisabled();

	if (Player.isValid && 0u == Player.iCurrentHp)
	{
		ImGui::SameLine();
		ImGui::BeginDisabled(nullptr == m_pCommandSink);

		if (ImGui::Button("Revive Player##flow"))
		{
			(void)Request_RevivePlayer(m_strFlowStatus);
		}

		ImGui::EndDisabled();
	}

	ImGui::TextWrapped("Tool: %s", m_strFlowStatus.c_str());
	ImGui::TextWrapped(
		"Server: %s | %s",
		Describe_ValtanPatternFlowState(Playback.eState),
		Playback.strStatus.empty()
			? "No gameplay sequence is active. Restart Saved Flow (Fresh Arena) reloads the complete saved order, restores the arena, starts Pattern 01, then follows its saved Next Pattern and Wait values."
			: Playback.strStatus.c_str());

	if (!Playback.strFlowRevision.empty())
	{
		if (Playback.Is_InFlight() && Playback.strFlowRevision != m_FlowDocument.Get_SourceRevision())
		{
			ImGui::TextWrapped(
				"The current run keeps its pinned revision. Restart Saved Flow (Fresh Arena) loads the latest complete saved gameplay order and restores the arena before Pattern 01.");
		}
	}

	const VALTAN_PATTERN_FLOW_START_COMMAND& StartCommand = FlowService.Get_PendingStart();

	if (!StartCommand.strStatus.empty())
	{
		ImGui::TextWrapped("Start request: %s", StartCommand.strStatus.c_str());
	}

	if (FLOW_PREVIEW_CONSUMER_ID == Isolated.strConsumerId && VALTAN_PATTERN_TEST_STATE::IDLE != Isolated.eState &&
		!Playback.Is_InFlight())
	{
		ImGui::TextWrapped("Isolated preview: %s", Isolated.strStatus.c_str());
	}

	if ((!bSavedClean || !bDraftAdmitted) && !Playback.Is_InFlight())
	{
		ImGui::TextDisabled("Save a clean Flow to enable Restart. Isolated preview remains available.");

		if (!bDraftAdmitted)
		{
			ImGui::TextWrapped("Inventory validation: %s", DraftValidationStatus.c_str());
		}
	}

	if (!bHasServerProjection && !Playback.Is_InFlight())
	{
		ImGui::TextDisabled(
			"This v2 graph can be saved, but Server Flow playback stays disabled until the graph runtime admits watchdogs/back-edges/per-edge pursuit.");
	}
}

// 흐름에 추가할 패턴을 찾고 선택할 수 있는 팝업을 표시한다.
void CValtanBossTool::Render_AddPatternPopup()
{
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (!ImGui::BeginPopup("##addBossFlowPattern"))
	{
		return;
	}

	const bool_t bEditingLocked =
		Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool) || !Can_MutateValtanView(m_eGraphAdmission) ||
		CValtanPatternFlowService::Get().Has_PendingStart() ||
		CValtanPatternTestService::Get().Has_PlaybackOwnership() || Is_ServerArenaPresetPending();

	ImGui::BeginDisabled(bEditingLocked);
	ImGui::TextUnformatted("Add From Pattern Slot");
	ImGui::SetNextItemWidth(360.f);
	ImGui::InputTextWithHint(
		"##flowPatternSearch",
		"Search pattern...",
		m_FlowPatternSearch.data(),
		m_FlowPatternSearch.size());

	const string Query = m_FlowPatternSearch.data();
	const vector<string> AdmittedIds = Build_AdmittedPatternIds();

	if (ImGui::BeginChild("##flowPatternChoices", ImVec2(420.f, 330.f), true))
	{
		const auto RenderIds = [this, &Query, &AdmittedIds](const vector<string>& PatternIds)
		{
			for (const string& PatternId : PatternIds)
			{
				const VALTAN_PATTERN_VIEW* pPattern = Find_TestPattern(PatternId);

				// 판단 1. pPattern의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (nullptr == pPattern || (!Contains_CaseInsensitive(pPattern->strPatternId, Query) &&
											!Contains_CaseInsensitive(pPattern->strDisplayName, Query)))
				{
					continue;
				}

				ImGui::PushID(PatternId.c_str());

				const char_t* pLabel = pPattern->strDisplayName.empty() ? pPattern->strPatternId.c_str()
																		: pPattern->strDisplayName.c_str();

				if (ImGui::Selectable(pLabel, false))
				{
					string SlotId;
					string Status;

					if (m_FlowDocument.Add_Slot(PatternId, AdmittedIds, SlotId, Status))
					{
						m_strSelectedFlowSlotId = SlotId;
						ImGui::CloseCurrentPopup();
					}

					m_strFlowStatus = Status;
				}

				// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", CValtanPatternTree::Build_PatternIdentitySummary(*pPattern).c_str());
				}

				ImGui::PopID();
			}
		};

		ImGui::SeparatorText(
			(string("CORE SERVER PATTERNS (") + std::to_string(m_TestInventory.CorePatternIds.size()) + ")").c_str());
		RenderIds(m_TestInventory.CorePatternIds);
		ImGui::SeparatorText(
			(string("ANIMATOR PATTERNS (") + std::to_string(m_TestInventory.AnimatorPatternIds.size()) + ")").c_str());
		RenderIds(m_TestInventory.AnimatorPatternIds);

		if (!m_TestInventory.DerivedPatternIds.empty())
		{
			ImGui::SeparatorText(
				(string("DERIVED SERVER PATTERNS (") + std::to_string(m_TestInventory.DerivedPatternIds.size()) + ")")
					.c_str());
			RenderIds(m_TestInventory.DerivedPatternIds);
		}
	}

	ImGui::EndChild();
	ImGui::EndDisabled();
	ImGui::EndPopup();
}

// 로직 그래프에 새 패턴 노드를 추가할 대상과 입력 항목을 팝업에 표시한다.
bool_t CValtanBossTool::Render_AddPatternNodePopup()
{
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (!ImGui::BeginPopup("##addBossFlowGraphNode"))
	{
		return false;
	}

	bool_t bDocumentMutated = false;
	const bool_t bEditingLocked =
		Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool) || !Can_MutateValtanView(m_eGraphAdmission) ||
		CValtanPatternFlowService::Get().Has_PendingStart() ||
		CValtanPatternTestService::Get().Has_PlaybackOwnership() || Is_ServerArenaPresetPending();

	ImGui::BeginDisabled(bEditingLocked);
	ImGui::TextUnformatted("Insert a Pattern after the selected Pattern");
	ImGui::SetNextItemWidth(360.f);
	ImGui::InputTextWithHint(
		"##flowGraphPatternSearch",
		"Search Pattern...",
		m_FlowPatternSearch.data(),
		m_FlowPatternSearch.size());

	const string Query = m_FlowPatternSearch.data();
	const vector<string> AdmittedIds = Build_AdmittedPatternIds();

	if (ImGui::BeginChild("##flowGraphPatternChoices", ImVec2(420.f, 330.f), true))
	{
		const auto RenderIds = [this, &Query, &AdmittedIds, &bDocumentMutated](const vector<string>& PatternIds)
		{
			for (const string& PatternId : PatternIds)
			{
				if (bDocumentMutated)
				{
					break;
				}

				const VALTAN_PATTERN_VIEW* const pPattern = Find_TestPattern(PatternId);

				// 판단 1. pPattern의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (nullptr == pPattern || (!Contains_CaseInsensitive(pPattern->strPatternId, Query) &&
											!Contains_CaseInsensitive(pPattern->strDisplayName, Query)))
				{
					continue;
				}

				ImGui::PushID(PatternId.c_str());

				const char_t* const pLabel = pPattern->strDisplayName.empty() ? pPattern->strPatternId.c_str()
																			  : pPattern->strDisplayName.c_str();

				if (ImGui::Selectable(pLabel, false))
				{
					string NodeId;
					string Status;

					if (m_FlowDocument
							.Insert_Node_After(m_strSelectedFlowSlotId, PatternId, AdmittedIds, NodeId, Status))
					{
						m_strSelectedFlowSlotId = NodeId;
						m_strSelectedFlowEdgeId.clear();
						bDocumentMutated = true;
						ImGui::CloseCurrentPopup();
					}

					m_strFlowStatus = std::move(Status);
				}

				// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", CValtanPatternTree::Build_PatternIdentitySummary(*pPattern).c_str());
				}

				ImGui::PopID();
			}
		};

		ImGui::SeparatorText("CORE SERVER PATTERNS");
		RenderIds(m_TestInventory.CorePatternIds);

		if (!bDocumentMutated)
		{
			ImGui::SeparatorText("ANIMATOR PATTERNS");
			RenderIds(m_TestInventory.AnimatorPatternIds);
		}

		if (!bDocumentMutated && !m_TestInventory.DerivedPatternIds.empty())
		{
			ImGui::SeparatorText("DERIVED SERVER PATTERNS");
			RenderIds(m_TestInventory.DerivedPatternIds);
		}
	}

	ImGui::EndChild();
	ImGui::EndDisabled();
	ImGui::EndPopup();

	return bDocumentMutated;
}

// 현재 실행에 이어서 재생할 다음 패턴의 선택·예약 상태를 카드로 표시한다.
void CValtanBossTool::Render_NextPatternCard()
{
	CValtanPatternTestService& Service = CValtanPatternTestService::Get();

	const VALTAN_PATTERN_TEST_SNAPSHOT& Current = Service.Get_Snapshot();
	const VALTAN_NEXT_PATTERN_SNAPSHOT& Next = Service.Get_NextSnapshot();
	const VALTAN_NEXT_PATTERN_COMMAND& Command = Service.Get_NextCommand();
	const bool_t bFlowActive = CValtanPatternFlowService::Get().Get_Snapshot().Is_InFlight();

	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	const auto LabelFor = [this](const string& Id)
	{
		const VALTAN_PATTERN_VIEW* pPattern = Find_Pattern(Id);

		return nullptr != pPattern && !pPattern->strDisplayName.empty() ? pPattern->strDisplayName
																		: (Id.empty() ? string("None") : Id);
	};

	ImGui::SeparatorText("Next Pattern (no reset)");
	ImGui::TextWrapped(
		"Current: %s | %s",
		LabelFor(Boss.isValid ? Boss.strPatternId : Current.strPatternId).c_str(),
		Boss.isValid && !Boss.strPatternId.empty() ? "SERVER" : Describe_ValtanPatternTestState(Current.eState));
	ImGui::TextWrapped(
		"Next: %s | %s",
		LabelFor(Next.strPatternId).c_str(),
		Describe_ValtanNextPatternState(Next.eState));

	if (Next.Is_Live())
	{
		ImGui::TextWrapped(
			"Reservation %u | epoch %u | predecessor %u -> %u",
			Next.iRequestSequence,
			Next.iRoomTestEpoch,
			Next.iPredecessorPatternSequence,
			Next.iExpectedPatternSequence);

		if (Next.bReservationConsumed)
		{
			ImGui::TextWrapped(
				"Reservation consumed: this occurrence is awaiting ACTIVE. Choose or cancel becomes available for the next reservation after it starts.");
		}
	}

	if (!Next.strStatus.empty())
	{
		ImGui::TextWrapped("%s", Next.strStatus.c_str());
	}

	if (!Command.strStatus.empty())
	{
		ImGui::TextWrapped(
			"Command: %s | %s",
			Describe_ValtanNextCommandState(Command.eState),
			Command.strStatus.c_str());
	}

	string SelectionStatus;
	LostArk::Shared::GameplayDataRevision ExpectedNextRevision{};
	const bool_t bRevisionAdmitted = Observe_ServerActivePatternRevision(ExpectedNextRevision, SelectionStatus);
	const bool_t bAuthoringTransactionBlocked = Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool);

	if (bAuthoringTransactionBlocked)
	{
		(void)Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Queue Next Pattern", SelectionStatus);
	}

	const bool_t bRuntimeCanChoose =
		!bAuthoringTransactionBlocked && bRevisionAdmitted &&
		Service.Can_QueueNextPattern(BOSS_PLACEMENT_ID, ExpectedNextRevision, SelectionStatus);
	const bool_t bCanChoose = Can_MutateValtanView(m_eGraphAdmission) && m_bNextPatternInventoryReady &&
							  !m_NextPatternIds.empty() && bRuntimeCanChoose;

	ImGui::BeginDisabled(!bCanChoose);

	if (ImGui::Button("Next Pattern..."))
	{
		ImGui::OpenPopup("##chooseBossNextPattern");
	}

	ImGui::EndDisabled();
	Render_NextPatternPicker();
	ImGui::BeginDisabled(!Next.Is_Live() || Next.bReservationConsumed || Service.Has_PendingNextCommand());

	if (ImGui::Button("Cancel Reservation"))
	{
		string MutationStatus;

		if (!Can_MutateCanonicalGraph(MutationStatus))
		{
			m_strNextPatternStatus = std::move(MutationStatus);
		}
		else
		{
			(void)Service.Clear_NextPattern(m_strNextPatternStatus);
		}
	}

	ImGui::EndDisabled();

	if (VALTAN_NEXT_COMMAND_STATE::UNCONFIRMED == Command.eState)
	{
		ImGui::BeginDisabled(bAuthoringTransactionBlocked);

		if (ImGui::Button("Retry Same Next Command"))
		{
			LostArk::Shared::GameplayDataRevision ExpectedRevision{};
			VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedSoundReceipt;
			CValtanPatternSoundSourceReadAdmission SoundAdmission;
			string RevisionStatus;

			if (!Acquire_ServerPlaybackAdmission(ExpectedRevision, PinnedSoundReceipt, SoundAdmission, RevisionStatus))
			{
				m_strNextPatternStatus = std::move(RevisionStatus);
			}
			else if (Command.Request.ExpectedDefinitionRevision != ExpectedRevision)
			{
				m_strNextPatternStatus = "Next retry rejected because the active Pattern changed. Choose Next again.";
			}
			else
			{
				(void)Service.Retry_NextPatternCommand(PinnedSoundReceipt, m_strNextPatternStatus);
			}
		}

		ImGui::EndDisabled();
	}

	const HUD_PLAYER_STATE& Player = CCombatHUDViewModel::Get().Get_Player();

	if (Next.Is_Live() && Player.isValid && 0u == Player.iCurrentHp)
	{
		ImGui::BeginDisabled(nullptr == m_pCommandSink);

		// 판단 1. ‘Revive Player’에 선택 입력이 들어온 프레임에만 Request_RevivePlayer을 호출한다.
		if (ImGui::Button("Revive Player##next"))
		{
			(void)Request_RevivePlayer(m_strNextPatternStatus);
		}

		ImGui::EndDisabled();
	}

	if (!Can_MutateValtanView(m_eGraphAdmission))
	{
		ImGui::TextWrapped("Preserved Next rows are display-only until canonical reload is ADMITTED.");

		if (ImGui::Button("Reload Graph##next"))
		{
			(void)Reload_Graph();
		}
	}
	else if (!m_bNextPatternInventoryReady)
	{
		ImGui::TextWrapped(
			"New selection is unavailable until the canonical graph reload succeeds. Reservation controls remain available.");

		if (ImGui::Button("Reload Graph##next"))
		{
			(void)Reload_Graph();
		}
	}

	if (!bRuntimeCanChoose)
	{
		ImGui::TextWrapped("%s", SelectionStatus.c_str());
	}

	ImGui::TextWrapped("%s", m_strNextPatternStatus.c_str());
	ImGui::TextWrapped(
		"Next starts after the current Server pattern without resetting the arena. Repeat is turned off.");

	if (bFlowActive)
	{
		ImGui::TextWrapped(
			"Choosing Next stops the remaining Flow order after this occurrence; the saved slots are unchanged.");
	}
}

void CValtanBossTool::Render_NextPatternPicker()
{
	ImGui::SetNextWindowSize(ImVec2(470.f, 440.f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (!ImGui::BeginPopup("##chooseBossNextPattern"))
	{
		return;
	}

	ImGui::Text("Saved Boss Patterns: %zu", m_NextPatternIds.size());
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint(
		"##bossNextPatternSearch",
		"Search name or stable pattern ID...",
		m_NextPatternSearch.data(),
		m_NextPatternSearch.size());

	const string Query = m_NextPatternSearch.data();
	CValtanPatternTestService& Service = CValtanPatternTestService::Get();

	string SelectionStatus;
	LostArk::Shared::GameplayDataRevision ExpectedRevision{};

	//팝업 표시는 메모리 자료만 사용한다. typed source·Sound의 최종 검증은 Queue_NextServerPattern 제출 때 수행한다.
	const bool_t bPlaybackAdmitted = Observe_ServerActivePatternRevision(ExpectedRevision, SelectionStatus);
	ImGui::BeginDisabled(
		Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool) || !Can_MutateValtanView(m_eGraphAdmission) ||
		!m_bNextPatternInventoryReady || !bPlaybackAdmitted ||
		!Service.Can_QueueNextPattern(BOSS_PLACEMENT_ID, ExpectedRevision, SelectionStatus));

	if (ImGui::BeginChild("##bossNextPatternChoices", ImVec2(0.f, 330.f), true))
	{
		for (const string& PatternId : m_NextPatternIds)
		{
			const VALTAN_PATTERN_VIEW* pPattern = Find_Pattern(PatternId);

			// 판단 1. pPattern의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == pPattern || !pPattern->bAuthoringMasterManaged ||
				(!Contains_CaseInsensitive(PatternId, Query) &&
				 !Contains_CaseInsensitive(pPattern->strDisplayName, Query)))
			{
				continue;
			}

			const bool_t bCompatibilityManual = "VALTAN_TRASH_CATCH_SUCCESS" == PatternId ||
												"VALTAN_TRASH_CATCH_FAIL" == PatternId ||
												"VALTAN_TRASH_CATCH_IF" == PatternId;
			const string Label = (pPattern->strDisplayName.empty() ? PatternId : pPattern->strDisplayName) +
								 (bCompatibilityManual ? " [compatibility manual]" : "");

			ImGui::PushID(PatternId.c_str());

			if (ImGui::Selectable(Label.c_str(), false))
			{
				//Next를 선택했다면 Server가 거절해도 그 결정을 자동 Repeat로 대체하지 않는다.
				m_bRepeat = false;
				m_strRepeatPatternId.clear();
				(void)Queue_NextServerPattern(PatternId, m_strNextPatternStatus);
				ImGui::CloseCurrentPopup();
			}

			ImGui::TextDisabled("%s", PatternId.c_str());
			ImGui::PopID();
		}
	}

	ImGui::EndChild();
	ImGui::EndDisabled();
	ImGui::EndPopup();
}

void CValtanBossTool::Render_LiveSummary()
{
	const bool_t bConnected = CNetworkManager::Get().Is_Connected();

	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();
	ImGui::Checkbox("Follow Live", &m_bFollowLive);

	if (!bConnected)
	{
		ImGui::TextUnformatted("Live: Server disconnected. Start Debug Server and enter Valtan Arena.");
	}
	else if (!Boss.isValid)
	{
		ImGui::TextUnformatted("Live: No replicated Valtan. Enter the Arena or spawn the encounter boss.");
	}
	else
	{
		const VALTAN_PATTERN_VIEW* pPattern = Find_Pattern(Boss.strPatternId);
		const VALTAN_STAGE_VIEW* pStage = nullptr == pPattern ? nullptr : Find_LiveStage(*pPattern);
		const ENCOUNTER_PATTERN_REFERENCE* const pFallbackPattern =
			nullptr == pPattern ? Find_ProductFallbackPattern(Boss.strPatternId) : nullptr;
		const ENCOUNTER_STAGE_REFERENCE* const pFallbackStage =
			nullptr == pFallbackPattern ? nullptr : Find_ProductFallbackStage(*pFallbackPattern, Boss.strActionId);
		string PatternText = Boss.strPatternId.empty()
								 ? "IDLE"
								 : (nullptr != pPattern && !pPattern->strDisplayName.empty()
										? pPattern->strDisplayName
										: (nullptr != pFallbackPattern && !pFallbackPattern->displayName.empty()
											   ? pFallbackPattern->displayName
											   : Boss.strPatternId));

		if (nullptr != pFallbackPattern)
		{
			PatternText += " [READ-ONLY PRODUCT FALLBACK]";
		}
		else if (!Boss.strPatternId.empty() && !m_TestInventory.Contains(Boss.strPatternId))
		{
			PatternText += " [live only; outside All Effects list]";
		}

		string StageText = nullptr == pStage
							   ? (nullptr != pFallbackStage
									  ? pFallbackStage->stageId
									  : (Boss.strActionId.empty() ? "IDLE" : "UNKNOWN ACTION " + Boss.strActionId))
							   : pStage->strStageId;

		string TimeText = "tick " + std::to_string(Boss.iServerTick);
		const CEncounterPatternReference* const pTimingReference =
			nullptr != pStage ? &m_EncounterReference
							  : (nullptr != pFallbackStage ? &m_ProductFallbackEncounterReference : nullptr);
		const uint32_t iStageDurationMs =
			nullptr != pStage ? pStage->iDurationMs : (nullptr != pFallbackStage ? pFallbackStage->iDurationMs : 0u);

		if (nullptr != pTimingReference && pTimingReference->Is_Ready() && 0u != pTimingReference->Get_FixedTickHz() &&
			0u != iStageDurationMs)
		{
			const uint32_t iElapsedTicks =
				Boss.iServerTick >= Boss.iActionStartTick ? Boss.iServerTick - Boss.iActionStartTick : 0u;
			const f32_t fElapsedSeconds =
				static_cast<f32_t>(iElapsedTicks) / static_cast<f32_t>(pTimingReference->Get_FixedTickHz());
			char_t Buffer[96]{};
			std::snprintf(
				Buffer,
				sizeof(Buffer),
				"%.2f / %.2f s",
				fElapsedSeconds,
				static_cast<f32_t>(iStageDurationMs) / 1000.f);
			TimeText = Buffer;
		}

		const uint32_t iHealthBars =
			0u == Boss.iMaximumHp
				? 0u
				: static_cast<uint32_t>(
					  (static_cast<uint64_t>(Boss.iCurrentHp) * Boss.iMaximumHealthBars + Boss.iMaximumHp - 1u) /
					  Boss.iMaximumHp);
		const char_t* pFreshness = "revision pending";

		if (Boss.PinnedDefinitionRevision.Is_Valid())
		{
			const bool_t bRevisionAvailable =
				CNetworkManager::Get().Is_PresentationRevisionAvailable(Boss.PinnedDefinitionRevision);

			pFreshness = !bRevisionAvailable ? "presentation UNAVAILABLE"
											 : (m_bPresentationBaselineIntact ? "core presentation matches workspace"
																			  : "saved files changed; restart Server");
		}

		ImGui::TextWrapped(
			"Live: %s / %s  |  %s  |  Phase %u  |  HP %u bars  |  %s",
			PatternText.c_str(),
			StageText.c_str(),
			TimeText.c_str(),
			static_cast<uint32_t>(Boss.iPhase),
			iHealthBars,
			pFreshness);

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (((nullptr != pPattern && !pPattern->strDisplayName.empty()) ||
			 (nullptr != pFallbackPattern && !pFallbackPattern->displayName.empty())) &&
			ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Pattern ID: %s", Boss.strPatternId.c_str());
		}
	}
}

void CValtanBossTool::Render_ActionBar()
{
	if (m_PlayPreparation)
	{
		ImGui::TextWrapped("%s", m_strPreparationStatus.c_str());

		// 판단 1. ‘Cancel Complete Play Preparation’에 선택 입력이 들어온 프레임에만 Cancel_PlayPreparation을 호출한다.
		if (ImGui::Button("Cancel Complete Play Preparation"))
		{
			Cancel_PlayPreparation("Cancelled by user.");
		}

		return;
	}

	const CValtanPatternTestService& PatternService = CValtanPatternTestService::Get();

	const VALTAN_PATTERN_TEST_SNAPSHOT& Test = PatternService.Get_Snapshot();
	const CValtanPatternFlowService& FlowService = CValtanPatternFlowService::Get();

	const bool_t bFlowOwnsPlayback = FlowService.Has_PlaybackOwnership();
	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	const HUD_PLAYER_STATE& Player = CCombatHUDViewModel::Get().Get_Player();

	const VALTAN_PATTERN_VIEW* pSelected = Find_TestPattern(m_strSelectedPatternId);
	const bool_t bAuthoringTransactionBlocked = Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool);

	// 보스 생성은 공통 Server 준비 경로에 맡기고, 중복 준비 요청은 버튼에서 막는다.
	const bool_t bCanPlay = !bAuthoringTransactionBlocked && Can_MutateValtanView(m_eGraphAdmission) &&
							nullptr != pSelected && nullptr != CLevel_ValtanArena::Get_Active() &&
							CNetworkManager::Get().Is_Connected() && !m_PlayPreparation && Player.isValid &&
							0u != Player.iCurrentHp && Player.isCombatReady &&
							!PatternService.Has_PlaybackOwnership() && !bFlowOwnsPlayback;

	const bool_t bNextOwnsPlayback =
		PatternService.Get_NextSnapshot().Is_Live() || PatternService.Has_PendingNextCommand();
	const bool_t bRestartablePatternOccurrence =
		VALTAN_PATTERN_TEST_STATE::ACTIVE == Test.eState || VALTAN_PATTERN_TEST_STATE::COMPLETED == Test.eState;
	const bool_t bCanRestartActivePattern =
		!bAuthoringTransactionBlocked && Can_MutateValtanView(m_eGraphAdmission) && nullptr != pSelected &&
		m_strSelectedPatternId == Test.strPatternId && CNetworkManager::Get().Is_Connected() && Boss.isValid &&
		Player.isValid && 0u != Player.iCurrentHp && Player.isCombatReady && !Is_ServerArenaPresetPending() &&
		!bFlowOwnsPlayback && !bNextOwnsPlayback && bRestartablePatternOccurrence &&
		CONSUMER_ID == Test.strConsumerId && BOSS_PLACEMENT_ID == Test.strBossPlacementId;

	const bool_t bCanRetryRestart = !bAuthoringTransactionBlocked && CNetworkManager::Get().Is_Connected() &&
									VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED == Test.eState &&
									CONSUMER_ID == Test.strConsumerId && BOSS_PLACEMENT_ID == Test.strBossPlacementId;

	ImGui::TextDisabled("Pattern Playback:");
	ImGui::SameLine();
	ImGui::TextUnformatted(
		nullptr == pSelected ? "Select a pattern"
							 : (pSelected->strDisplayName.empty() ? pSelected->strPatternId.c_str()
																  : pSelected->strDisplayName.c_str()));
	ImGui::SameLine();
	ImGui::BeginDisabled(!bCanPlay);

	if (ImGui::Button("Play Selected Pattern (Keep Arena)"))
	{
		if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands())
		{
			if (pApp->Debug_SelectCompletePlayPattern(m_strSelectedPatternId))
			{
				(void)pApp->Debug_CompletePlaySelected(m_strStatus);
			}
			else
			{
				m_strStatus = "Selected Boss pattern is not in the shared Server inventory.";
			}
		}
		else
		{
			m_strStatus = "Complete Play workspace is unavailable.";
		}
	}

	ImGui::EndDisabled();

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Boss-only reset through PLAY_PATTERN_ID. Plays only the selected Pattern from its first Stage; keeps current walls, floors, props, collision, and Nav; cancels only the replaced boss's combat objects; and does not run the saved Flow, Next Pattern, or inter-pattern Wait.");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!bCanRestartActivePattern);

	if (ImGui::Button("Restart Active Pattern (Keep Arena)"))
	{
		(void)Restart_SelectedPattern();
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Exact-occurrence restart through RESTART_PATTERN_ID. Restarts only this Tool's active or completed selected Pattern from its first Stage; keeps current walls, floors, props, collision, and Nav; cancels only the replaced boss's combat objects; and does not reload the saved Flow.");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!bCanRetryRestart);

	if (ImGui::Button("Retry Restart Verdict"))
	{
		string RetryStatus;
		LostArk::Shared::GameplayDataRevision ExpectedRevision{};
		VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedSoundReceipt;
		CValtanPatternSoundSourceReadAdmission SoundAdmission;

		if (Acquire_ServerPlaybackAdmission(ExpectedRevision, PinnedSoundReceipt, SoundAdmission, RetryStatus))
		{
			const VALTAN_PATTERN_TEST_SNAPSHOT& RetrySnapshot = CValtanPatternTestService::Get().Get_Snapshot();

			if (RetrySnapshot.PinnedDefinitionRevision.Is_Valid() &&
				RetrySnapshot.PinnedDefinitionRevision != ExpectedRevision)
			{
				RetryStatus =
					"Restart retry rejected because the active Pattern changed. Start a fresh Pattern request.";
			}
			else
			{
				(void)CValtanPatternTestService::Get().Retry_UnconfirmedRestart(PinnedSoundReceipt, RetryStatus);
			}
		}

		m_strStatus = std::move(RetryStatus);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(
		(!m_bRepeat && bAuthoringTransactionBlocked) || !Can_MutateValtanView(m_eGraphAdmission) ||
		nullptr == pSelected || bNextOwnsPlayback || bFlowOwnsPlayback);

	if (ImGui::Checkbox("Repeat", &m_bRepeat))
	{
		m_bReviveFeedbackPending = false;
		m_strActionFeedback.clear();

		if (!m_bRepeat)
		{
			m_strRepeatPatternId.clear();
		}
		else if (Test.Is_InFlight() && CONSUMER_ID == Test.strConsumerId)
		{
			m_strRepeatPatternId = Test.strPatternId;
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!m_bRepeat && m_strRepeatPatternId.empty());

	if (ImGui::Button("Stop After Current"))
	{
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
		m_bReviveFeedbackPending = false;
		m_strActionFeedback = "Repeat stopped. The current Server pattern will finish normally.";
	}

	ImGui::EndDisabled();

	if (Player.isValid && 0u == Player.iCurrentHp)
	{
		ImGui::SameLine();
		ImGui::BeginDisabled(nullptr == m_pCommandSink);

		if (ImGui::Button("Revive Player"))
		{
			(void)Request_RevivePlayer(m_strActionFeedback);
		}

		ImGui::EndDisabled();
	}

	string Status = m_strActionFeedback.empty() ? m_strStatus : m_strActionFeedback;

	if (m_strActionFeedback.empty())
	{
		if (bAuthoringTransactionBlocked)
		{
			(void)Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Pattern Play / Restart", Status);
		}
		else if (!Can_DisplayValtanView(m_eGraphAdmission) || !m_bGraphReady)
		{
			Status = "Play unavailable: canonical Valtan graph did not load.";
		}
		else if (nullptr == pSelected)
		{
			Status = "Play unavailable: select one pattern from the list.";
		}
		else if (!CNetworkManager::Get().Is_Connected())
		{
			Status = "Play unavailable: connect the Debug Server, then enter Valtan Arena.";
		}
		else if (!Boss.isValid)
		{
			Status = "Play unavailable: no replicated Valtan exists in this room.";
		}
		else if (!Player.isValid)
		{
			Status = "Play unavailable: the Server player snapshot is not ready.";
		}
		else if (0u == Player.iCurrentHp)
		{
			Status = "Play paused: revive the player, then Repeat continues from the same selection.";
		}
		else if (!Player.isCombatReady)
		{
			Status = "Play unavailable: wait for the Server player to become combat-ready.";
		}
		else if (bFlowOwnsPlayback)
		{
			Status = "Play unavailable while ordered Pattern Flow is active.";
		}
		else if (bNextOwnsPlayback)
		{
			Status = "Play and Repeat are locked while Next owns a reservation or unresolved command.";
		}
		else if (
			Test.Is_InFlight() || (CONSUMER_ID == Test.strConsumerId && VALTAN_PATTERN_TEST_STATE::IDLE != Test.eState))
		{
			Status = Test.strStatus;
		}
	}

	ImGui::TextWrapped("%s", Status.c_str());
}

void CValtanBossTool::Render_PatternList()
{
	//Effect·Workbench·F1의 공유 선택을 목록을 그리기 전에 반영한다.
	//다른 Pattern으로 바뀌면 이 Boss 도구의 Repeat를 중지한다.
	if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands())
	{
		const string& strSharedPatternId = pApp->Debug_GetSelectedCompletePlayPatternId();
		const VALTAN_PATTERN_VIEW* pShared = Find_TestPattern(strSharedPatternId);

		if (nullptr != pShared && m_strSelectedPatternId != strSharedPatternId)
		{
			m_strSelectedPatternId = strSharedPatternId;
			m_strSelectedStageId = pShared->Stages.empty() ? string{} : pShared->Stages.front().strStageId;
			m_bFollowLive = false;

			if (m_bRepeat || !m_strRepeatPatternId.empty())
			{
				m_bRepeat = false;
				m_strRepeatPatternId.clear();
				m_strActionFeedback = "Repeat stopped after another Tool selected a different Pattern.";
			}
		}
	}

	ImGui::TextUnformatted("Patterns");
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint(
		"##bossPatternSearch",
		"Search pattern...",
		m_PatternSearch.data(),
		m_PatternSearch.size());

	const string Query = m_PatternSearch.data();
	size_t iVisiblePatternCount = 0u;

	if (!ImGui::BeginChild("##bossPatternList", ImVec2(0.f, 0.f), true))
	{
		ImGui::EndChild();
		return;
	}

	const auto Matches = [&Query](const VALTAN_PATTERN_VIEW& Pattern)
	{
		bool_t bMatches = Contains_CaseInsensitive(Pattern.strPatternId, Query) ||
						  Contains_CaseInsensitive(Pattern.strDisplayName, Query) ||
						  Contains_CaseInsensitive(Pattern.strActionId, Query);

		if (!bMatches)
		{
			bMatches = std::any_of(
				Pattern.Stages.begin(),
				Pattern.Stages.end(),
				[&Query](const VALTAN_STAGE_VIEW& Stage)
				{
					return Contains_CaseInsensitive(Stage.strActionId, Query);
				});
		}

		return bMatches;
	};
	const auto IsVisible = [this, &Matches](const VALTAN_PATTERN_VIEW& Pattern)
	{
		return Matches(Pattern) || (m_bFollowLive && Pattern.strPatternId == m_strLivePatternId);
	};
	const auto HasVisible = [this, &IsVisible](const vector<string>& PatternIds)
	{
		return std::any_of(
			PatternIds.begin(),
			PatternIds.end(),
			[this, &IsVisible](const string& strPatternId)
			{
				const VALTAN_PATTERN_VIEW* pPattern = Find_TestPattern(strPatternId);

				return nullptr != pPattern && IsVisible(*pPattern);
			});
	};
	const auto RenderPatternIds = [this, &IsVisible, &iVisiblePatternCount](const vector<string>& PatternIds)
	{
		for (const string& strPatternId : PatternIds)
		{
			const VALTAN_PATTERN_VIEW* pPattern = Find_TestPattern(strPatternId);

			// 판단 1. pPattern의 멤버 strPatternId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == pPattern || !IsVisible(*pPattern))
			{
				continue;
			}

			++iVisiblePatternCount;

			const bool_t bLive = pPattern->strPatternId == m_strLivePatternId;
			string Label = pPattern->strDisplayName.empty() ? pPattern->strPatternId : pPattern->strDisplayName;

			if (bLive)
			{
				Label += "  [LIVE]";
			}

			ImGui::PushID(pPattern->strPatternId.c_str());

			if (bLive)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.30f, 0.92f, 1.f, 1.f));
			}

			if (ImGui::Selectable(Label.c_str(), m_strSelectedPatternId == pPattern->strPatternId))
			{
				Select_Pattern(*pPattern);
			}

			if (bLive)
			{
				ImGui::PopStyleColor();
			}

			if (bLive && m_bFollowLive && m_strLastAutoRevealedLivePatternId != pPattern->strPatternId)
			{
				ImGui::SetScrollHereY(0.5f);
				m_strLastAutoRevealedLivePatternId = pPattern->strPatternId;
			}

			//패턴 설명은 선택 상세에만 표시해 목록 hover가 전투 화면을 가리지 않게 한다.
			ImGui::PopID();
		}
	};

	if (HasVisible(m_TestInventory.CorePatternIds))
	{
		ImGui::SeparatorText(
			(string("CORE SERVER PATTERNS (") + std::to_string(m_TestInventory.CorePatternIds.size()) + ")").c_str());
		RenderPatternIds(m_TestInventory.CorePatternIds);
	}

	if (HasVisible(m_TestInventory.AnimatorPatternIds))
	{
		ImGui::SeparatorText(
			(string("ANIMATOR PATTERNS (") + std::to_string(m_TestInventory.AnimatorPatternIds.size()) + ")").c_str());
		RenderPatternIds(m_TestInventory.AnimatorPatternIds);
	}

	if (HasVisible(m_TestInventory.DerivedPatternIds))
	{
		ImGui::SeparatorText(
			(string("DERIVED SERVER PATTERNS (") + std::to_string(m_TestInventory.DerivedPatternIds.size()) + ")")
				.c_str());
		RenderPatternIds(m_TestInventory.DerivedPatternIds);
	}

	if (0u == iVisiblePatternCount)
	{
		ImGui::TextDisabled("No pattern matches this search.");
	}

	ImGui::EndChild();
}

// 현재 보스 도구가 사용할 수 있는 패턴 목록과 선택 항목을 표시한다.
void CValtanBossTool::Render_CurrentPatternList()
{
	Normalize_CurrentFlowSelection();
	ImGui::TextUnformatted("Saved Gameplay Sequence");

	const VALTAN_PATTERN_FLOW_DEFINITION* const pSavedFlow = m_FlowDocument.Get_SavedDefaultFlow();

	if (nullptr == pSavedFlow || pSavedFlow->Slots.empty())
	{
		ImGui::TextWrapped("No canonical scriptedSequence is loaded. Add Patterns in Pattern Flow, then Save Flow.");
		return;
	}

	const VALTAN_PATTERN_FLOW_SNAPSHOT& Playback = CValtanPatternFlowService::Get().Get_Snapshot();

	const bool_t bPlaybackMatchesSavedRevision =
		!Playback.strFlowRevision.empty() && Playback.strFlowRevision == m_FlowDocument.Get_SourceRevision();

	// 판단 1. 화면의 저장 흐름과 실행 중인 서버 흐름은 리비전이 다를 수 있다. 미저장 편집과 실행 기준의 불일치를
	// 표시해 현재 하이라이트를 저장 완료로 오해하지 않게 한다.
	if (m_FlowDocument.Is_Dirty())
	{
		ImGui::TextDisabled(
			"Unsaved Pattern Flow edits are hidden here. Save Flow updates Valtan.gameplay.json and Current Patterns.");
	}

	if (Playback.Is_InFlight() && !bPlaybackMatchesSavedRevision)
	{
		ImGui::TextDisabled(
			"The previous gameplay revision is running. Restart Saved Flow (Fresh Arena) uses the latest complete saved order below and restores the arena before Pattern 01.");
	}

	if (!ImGui::BeginChild("##bossCurrentPatternList", ImVec2(0.f, 0.f), true))
	{
		ImGui::EndChild();
		return;
	}

	for (size_t Index = 0u; Index < pSavedFlow->Slots.size(); ++Index)
	{
		const VALTAN_PATTERN_FLOW_SLOT& Slot = pSavedFlow->Slots[Index];
		const VALTAN_PATTERN_VIEW* const pPattern = Find_TestPattern(Slot.strPatternId);
		const bool_t bPlaying = bPlaybackMatchesSavedRevision && Playback.strCurrentSlotId == Slot.strSlotId &&
								(Playback.Is_InFlight() || Playback.Is_TerminalHold());
		string Label =
			(Index < 9u ? "0" : "") + std::to_string(Index + 1u) + "  " +
			(nullptr != pPattern && !pPattern->strDisplayName.empty() ? pPattern->strDisplayName : Slot.strPatternId);

		if (bPlaying)
		{
			Label += "  [PLAYING]";
		}

		ImGui::PushID(Slot.strSlotId.c_str());

		if (ImGui::Selectable(Label.c_str(), m_strSelectedCurrentFlowSlotId == Slot.strSlotId) && nullptr != pPattern)
		{
			m_strSelectedCurrentFlowSlotId = Slot.strSlotId;
			Select_Pattern(*pPattern);
		}

		ImGui::PopID();
	}

	ImGui::EndChild();
}

void CValtanBossTool::Render_SelectedPattern()
{
	const VALTAN_PATTERN_VIEW* pPattern = Find_TestPattern(m_strSelectedPatternId);

	// 판단 1. pPattern의 멤버 strDisplayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPattern)
	{
		ImGui::TextUnformatted("Select a pattern on the left.");
		return;
	}

	ImGui::Text(
		"Selected: %s",
		pPattern->strDisplayName.empty() ? pPattern->strPatternId.c_str() : pPattern->strDisplayName.c_str());

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", pPattern->strPatternId.c_str());
	}

	ImGui::TextWrapped("%s", CValtanPatternTree::Build_PatternIdentitySummary(*pPattern).c_str());

	if (0 != pPattern->iTriggerHealthBar)
	{
		ImGui::Text(
			"Gate: %d health bars | Phase %u-%u",
			pPattern->iTriggerHealthBar,
			pPattern->iMinimumPhase,
			pPattern->iMaximumPhase);
	}
	else
	{
		ImGui::TextDisabled(
			"Runtime phase %u-%u | Selection mode: %s",
			pPattern->iMinimumPhase,
			pPattern->iMaximumPhase,
			Client::Get_ValtanPatternModeLabel(pPattern->strSelectionMode));
	}

	const HUD_BOSS_STATE& LiveBoss = CCombatHUDViewModel::Get().Get_Boss();

	if (LiveBoss.isValid && LiveBoss.strPatternId == pPattern->strPatternId &&
		LiveBoss.PinnedDefinitionRevision.Is_Valid())
	{
		const bool_t bRevisionAvailable =
			CNetworkManager::Get().Is_PresentationRevisionAvailable(LiveBoss.PinnedDefinitionRevision);

		if (!bRevisionAvailable || !m_bPresentationBaselineIntact)
		{
			ImGui::TextWrapped(
				"Connections are unverified: %s",
				bRevisionAvailable ? m_strPresentationFreshnessStatus.c_str()
								   : "the Server-pinned presentation revision is unavailable locally.");
		}
	}

	// 판단 3. pPattern->Stages에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (pPattern->Stages.empty())
	{
		ImGui::TextUnformatted("This pattern has no admitted Server stage.");
		return;
	}

	const VALTAN_STAGE_VIEW* pStage = Find_SelectedStage(*pPattern);

	if (nullptr == pStage)
	{
		m_strSelectedStageId = pPattern->Stages.front().strStageId;
		pStage = &pPattern->Stages.front();
	}

	string Preview = pStage->strStageId + " / " + pStage->strActionId;

	if (pPattern->strPatternId == m_strLivePatternId && pStage->strStageId == m_strLiveStageId)
	{
		Preview += "  [LIVE]";
	}

	ImGui::SetNextItemWidth(-1.f);
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);

	if (ImGui::BeginCombo("##bossStage", Preview.c_str()))
	{
		for (const VALTAN_STAGE_VIEW& Stage : pPattern->Stages)
		{
			ImGui::PushID(Stage.strStageId.c_str());

			const bool_t bSelected = Stage.strStageId == m_strSelectedStageId;
			const bool_t bLiveStage =
				pPattern->strPatternId == m_strLivePatternId && Stage.strStageId == m_strLiveStageId;
			string Label = Stage.strStageId + " / " + Stage.strActionId;

			if (bLiveStage)
			{
				Label += "  [LIVE]";
			}

			if (bLiveStage)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.30f, 0.92f, 1.f, 1.f));
			}

			if (ImGui::Selectable(Label.c_str(), bSelected))
			{
				m_strSelectedStageId = Stage.strStageId;
				m_bFollowLive = false;
			}

			if (bLiveStage)
			{
				ImGui::PopStyleColor();
			}

			if (bSelected)
			{
				ImGui::SetItemDefaultFocus();
			}

			ImGui::PopID();
		}

		ImGui::EndCombo();
	}

	pStage = Find_SelectedStage(*pPattern);

	if (nullptr == pStage)
	{
		return;
	}

	ImGui::TextDisabled("Gameplay rows: LOCAL AUTHORING - Server parity unverified.");

	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Gate, hit, motion, world, and next-edge values come from the "
			"current local gameplay authoring. Equality with the "
			"Server-pinned gameplay generation is not proven.");
	}

	if (pPattern->strPatternId == m_strLivePatternId)
	{
		ImGui::TextColored(
			ImVec4(0.30f, 0.92f, 1.f, 1.f),
			"LIVE: %s / %s",
			m_strLivePatternId.c_str(),
			m_strLiveStageId.empty() ? "stage unresolved" : m_strLiveStageId.c_str());
	}

	// 판단 4. 링 저장 성공은 m_Graph를 다시 읽어 pPattern/pStage를 무효화한다. 이전 포인터를 다시 쓰지 않도록 이 프레임을 끝낸다.
	if (Render_SelectedPatternRingAuthoring(*pPattern))
	{
		return;
	}

	Render_ConnectionSummary(*pPattern, *pStage);
}

bool_t CValtanBossTool::Render_SelectedPatternRingAuthoring(const VALTAN_PATTERN_VIEW& Pattern)
{
	size_t iRingCount = 0u;

	for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
	{
		if ("RING" == Stage.strHitShape)
		{
			++iRingCount;
		}

		for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Object : Stage.CombatObjectEffects)
		{
			iRingCount += static_cast<size_t>(std::count_if(
				Object.Hits.begin(),
				Object.Hits.end(),
				[](const VALTAN_COMBAT_OBJECT_HIT_VIEW& Hit)
				{
					return "RING" == Hit.strHitShape;
				}));
		}
	}

	if (0u == iRingCount)
	{
		return false;
	}

	ImGui::SeparatorText("Canonical Donut / Ring Geometry");
	ImGui::TextWrapped(
		"These numeric slots edit the exact Server-owned RING hit. "
		"Pattern, Stage, combat-object and hit IDs remain read-only.");
	ImGui::TextDisabled(
		"Shared Pattern definition: every Flow occurrence of %s uses these same radii. Different radii require a different stable Pattern definition.",
		Pattern.strPatternId.c_str());

	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanStageDraft에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBalanceTool)
	{
		ImGui::TextDisabled("The shared canonical Valtan draft owner is unavailable.");
		return false;
	}

	const bool_t bAuthoringTransactionBlocked = Has_ValtanAuthoringTransactionBarrier(m_pBalanceTool);
	const double Step = 0.1;
	const double FastStep = 1.0;
	//진단용 draft는 표시하되 정본 저장·runtime 게시가 점유한 동안 다른 수치 저작 명령을 제출하지 않는다.
	ImGui::BeginDisabled(bAuthoringTransactionBlocked);

	for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
	{
		if ("RING" == Stage.strHitShape)
		{
			CBalanceTool::PATTERN_STAGE_EDIT Draft;
			string Status;
			ImGui::PushID((Stage.strStageId + "/stage-ring").c_str());

			if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, Draft, Status) ||
				"RING" != Draft.hitShape)
			{
				ImGui::TextDisabled("Stage RING unavailable: %s", Status.c_str());
				ImGui::PopID();
				continue;
			}

			ImGui::Text("Stage hit | %s / %s", Stage.strStageId.c_str(), Stage.strActionId.c_str());
			ImGui::SetNextItemWidth(180.f);

			if (ImGui::InputDouble("Inner radius m", &Draft.hitInnerRadius, Step, FastStep, "%.3f") &&
				!m_pBalanceTool->Set_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, Draft, Status))
			{
				m_strActionFeedback = Status;
			}
			else if (!Status.empty())
			{
				m_strActionFeedback = Status;
			}

			ImGui::SameLine();
			ImGui::SetNextItemWidth(180.f);
			Status.clear();

			if (ImGui::InputDouble("Outer radius m", &Draft.hitOuterRadius, Step, FastStep, "%.3f") &&
				!m_pBalanceTool->Set_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, Draft, Status))
			{
				m_strActionFeedback = Status;
			}
			else if (!Status.empty())
			{
				m_strActionFeedback = Status;
			}

			ImGui::PopID();
		}

		for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Object : Stage.CombatObjectEffects)
		{
			for (const VALTAN_COMBAT_OBJECT_HIT_VIEW& Hit : Object.Hits)
			{
				if ("RING" != Hit.strHitShape)
				{
					continue;
				}

				CBalanceTool::VALTAN_COMBAT_OBJECT_RING_HIT_EDIT Draft;
				string Status;
				ImGui::PushID(
					(Stage.strStageId + "/" + Object.strCombatObjectArchetypeId + "/" + Hit.strHitId).c_str());

				if (!m_pBalanceTool->Get_ValtanCombatObjectRingHitDraft(
						Pattern.strPatternId,
						Stage.strStageId,
						Object.strCombatObjectArchetypeId,
						Hit.strHitId,
						Draft,
						Status))
				{
					ImGui::TextDisabled("Combat-object RING unavailable: %s", Status.c_str());
					ImGui::PopID();
					continue;
				}

				ImGui::TextWrapped(
					"Combat object | %s / %s / %s",
					Stage.strStageId.c_str(),
					Object.strCombatObjectArchetypeId.c_str(),
					Hit.strHitId.c_str());
				ImGui::SetNextItemWidth(180.f);

				if (ImGui::InputDouble("Inner radius m", &Draft.innerRadiusM, Step, FastStep, "%.3f") &&
					!m_pBalanceTool
						 ->Set_ValtanCombatObjectRingHitDraft(Pattern.strPatternId, Stage.strStageId, Draft, Status))
				{
					m_strActionFeedback = Status;
				}
				else if (!Status.empty())
				{
					m_strActionFeedback = Status;
				}

				ImGui::SameLine();
				ImGui::SetNextItemWidth(180.f);
				Status.clear();

				if (ImGui::InputDouble("Outer radius m", &Draft.outerRadiusM, Step, FastStep, "%.3f") &&
					!m_pBalanceTool
						 ->Set_ValtanCombatObjectRingHitDraft(Pattern.strPatternId, Stage.strStageId, Draft, Status))
				{
					m_strActionFeedback = Status;
				}
				else if (!Status.empty())
				{
					m_strActionFeedback = Status;
				}

				ImGui::PopID();
			}
		}
	}

	ImGui::EndDisabled();

	string SourceRevision;
	string StateStatus;
	bool_t bDirty = false;
	const bool_t bStateReady = m_pBalanceTool->Get_ValtanAuthoringState(SourceRevision, bDirty, StateStatus);

	if (bAuthoringTransactionBlocked)
	{
		(void)Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Canonical Ring Save", StateStatus);
	}

	ImGui::BeginDisabled(bAuthoringTransactionBlocked || !bStateReady || !bDirty);

	const bool_t bSaveRequested = ImGui::Button("Save Canonical Ring Geometry");
	ImGui::EndDisabled();

	if (bSaveRequested)
	{
		(void)Save_SelectedPatternRingAuthoring();
		return true;
	}

	if (bStateReady)
	{
		ImGui::SameLine();
		ImGui::TextDisabled("%s | source %.12s", bDirty ? "UNSAVED" : "SAVED", SourceRevision.c_str());
	}
	else
	{
		ImGui::TextDisabled("Save unavailable: %s", StateStatus.c_str());
	}

	if (!m_strActionFeedback.empty())
	{
		ImGui::TextWrapped("%s", m_strActionFeedback.c_str());
	}

	return false;
}

// 게시 작업과 충돌이 없는지 확인한 뒤 선택된 패턴의 반복 순서 저작본을 저장한다.
bool_t CValtanBossTool::Save_SelectedPatternRingAuthoring()
{
	string Status;

	if (Is_RuntimePublishMutationBlocked(m_pBalanceTool, "Canonical Ring Save", Status))
	{
		m_strActionFeedback = std::move(Status);
		return false;
	}

	if (!Can_MutateCanonicalGraph(Status))
	{
		m_strActionFeedback = std::move(Status);
		return false;
	}

	// 판단 1. m_pBalanceTool의 멤버 Save_ValtanCanonicalProduct에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBalanceTool)
	{
		m_strActionFeedback = "Ring Save failed: the shared canonical Valtan draft owner is unavailable.";
		return false;
	}

	if (!m_pBalanceTool->Save_ValtanCanonicalProduct(Status))
	{
		m_strActionFeedback = "Canonical Ring Save failed atomically: " + Status;
		return false;
	}

	const string SavedStatus = Status;
	const bool_t bCanonicalReopened = 0u != SavedStatus.rfind("COMMIT_SUCCEEDED_REOPEN_FAILED:", 0u);
	string ActivationStatus;
	const bool_t bActivationPrepared = bCanonicalReopened && m_pBalanceTool->Save_ValtanProduct(ActivationStatus);
	const bool_t bReloaded = Reload_Graph();

	m_strActionFeedback =
		"Canonical RING geometry was saved through the shared CAS transaction. " +
		(bReloaded ? string("Boss Verification reloaded the saved revision. ")
				   : string("The physical Save succeeded, but Boss Verification could not reload it yet. ")) +
		SavedStatus + " " +
		(bActivationPrepared
			 ? ActivationStatus
			 : (bCanonicalReopened
					? "Product candidate publication/activation preparation failed: " + ActivationStatus
					: "Product candidate publication was skipped until the committed revision can reopen."));

	return true;
}

//패턴 목록 클릭의 수동 선택을 공유 도구 선택과 맞춘다. Stage는 첫 항목으로 두고 Follow Live·다른 Pattern의 Repeat를 해제한다.
void CValtanBossTool::Select_Pattern(const VALTAN_PATTERN_VIEW& Pattern)
{
	const bool_t bSelectionChanged = m_strSelectedPatternId != Pattern.strPatternId;

	m_bReviveFeedbackPending = false;

	// 판단 1. 다른 패턴을 선택하면 이전 패턴에 걸린 반복 예약을 먼저 취소한다. 선택 표시만 바뀌고 서버에 옛 패턴이
	// 다시 제출되는 것을 막는다.
	if (bSelectionChanged && (m_bRepeat || !m_strRepeatPatternId.empty()))
	{
		m_bRepeat = false;
		m_strRepeatPatternId.clear();
		m_strActionFeedback =
			"Repeat stopped after selecting a different Pattern. The current Server pattern will finish normally.";
	}
	else
	{
		m_strActionFeedback.clear();
	}

	m_strSelectedPatternId = Pattern.strPatternId;

	if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands())
	{
		(void)pApp->Debug_SelectCompletePlayPattern(m_strSelectedPatternId);
	}

	m_strSelectedStageId = Pattern.Stages.empty() ? string{} : Pattern.Stages.front().strStageId;
	m_bFollowLive = false;
}

// 문서 재로드나 삭제 뒤 현재 흐름 선택이 여전히 존재하는 슬롯을 가리키도록 맞춘다.
void CValtanBossTool::Normalize_CurrentFlowSelection()
{
	const VALTAN_PATTERN_FLOW_DEFINITION* const pSavedFlow = m_FlowDocument.Get_SavedDefaultFlow();

	if (nullptr == pSavedFlow || pSavedFlow->Slots.empty())
	{
		m_strSelectedCurrentFlowSlotId.clear();
		return;
	}

	const VALTAN_PATTERN_FLOW_SNAPSHOT& Playback = CValtanPatternFlowService::Get().Get_Snapshot();

	// 판단 1. 라이브 추적이 켜지면 서버가 알려 준 슬롯 ID를 저장된 흐름에서 찾는다. 슬롯이 없는 빈 흐름이나 다른
	// 리비전의 행을 인덱스로 억지로 선택하지 않는다.
	if (m_bFollowLive && !Playback.strCurrentSlotId.empty() &&
		Playback.strFlowRevision == m_FlowDocument.Get_SourceRevision() &&
		pSavedFlow->Slots.end() != std::find_if(
									   pSavedFlow->Slots.begin(),
									   pSavedFlow->Slots.end(),
									   [&Playback](const VALTAN_PATTERN_FLOW_SLOT& Slot)
									   {
										   return Slot.strSlotId == Playback.strCurrentSlotId;
									   }))
	{
		m_strSelectedCurrentFlowSlotId = Playback.strCurrentSlotId;
		return;
	}

	const auto Selected = std::find_if(
		pSavedFlow->Slots.begin(),
		pSavedFlow->Slots.end(),
		[this](const VALTAN_PATTERN_FLOW_SLOT& Slot)
		{
			return Slot.strSlotId == m_strSelectedCurrentFlowSlotId;
		});

	if (pSavedFlow->Slots.end() == Selected)
	{
		m_strSelectedCurrentFlowSlotId = pSavedFlow->Slots.front().strSlotId;
	}
}

// 선택된 그래프 항목의 연결 대상과 분기 상태를 요약해 표시한다.
void CValtanBossTool::Render_ConnectionSummary(const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage)
{
	ImGui::Spacing();

	if (!ImGui::BeginTable(
			"##bossConnections",
			2,
			ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp))
	{
		return;
	}

	ImGui::TableSetupColumn("Lane", ImGuiTableColumnFlags_WidthFixed, 92.f);
	ImGui::TableSetupColumn("Connection", ImGuiTableColumnFlags_WidthStretch);

	vector<string> Animations;

	for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : Stage.ClipOccurrences)
	{
		Append_Unique(Animations, Clip.strClipName);
	}

	const string Animation = Stage.bSuppressAnimation
								 ? "No body animation (keep current pose)"
								 : (Animations.empty() ? "Missing animation binding" : Join(Animations));

	Render_ConnectionRow("Animation", Animation);

	vector<string> Effects;

	for (const VALTAN_STAGE_EFFECT_VIEW& Effect : Stage.Effects)
	{
		Append_Unique(Effects, Effect.strEffectAssetId);
	}

	for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Stage.ProductCues)
	{
		Append_Unique(Effects, Cue.strEffectAssetId);
	}

	for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Object : Stage.CombatObjectEffects)
	{
		Append_Unique(Effects, Object.strEffectAssetId + " [combat object]");
	}

	for (const string& IndependentId : Stage.IndependentEffectIds)
	{
		const VALTAN_INDEPENDENT_EFFECT_VIEW* pIndependent = Find_IndependentEffect(IndependentId);

		// 판단 1. pIndependent의 참조를 얻은 경우에만 멤버 strEffectAssetId에 접근한다.
		if (nullptr != pIndependent)
		{
			Append_Unique(Effects, pIndependent->strEffectAssetId);
		}
	}

	Render_ConnectionRow("Effect", Join(Effects));

	vector<string> Cameras;

	if (!m_CameraDocument.Is_Ready() && !Stage.CameraInvocations.empty())
	{
		Cameras.push_back(m_strCameraStatus);
	}
	else
	{
		for (const VALTAN_CAMERA_INVOCATION_VIEW& Invocation : Stage.CameraInvocations)
		{
			const VALTAN_CINEMATIC_CAMERA_CUE* pCue = Find_CameraCue(Invocation.strCameraCueId);

			Append_Unique(
				Cameras,
				nullptr == pCue ? "Missing cue: " + Invocation.strCameraCueId
								: (Is_ExactCameraInvocation(Pattern, Stage, Invocation, *pCue)
									   ? Invocation.strCameraCueId + " [" + Camera_FrameLabel(pCue->eTrackingMode) + "]"
									   : "Tuple mismatch: " + Invocation.strCameraCueId));
		}
	}

	Render_ConnectionRow("Camera", Join(Cameras));

	vector<string> HitMotion;

	if (Stage.Has_HitShape())
	{
		string Hit = Stage.strHitShape;

		if (!Stage.strServerDamageProfileId.empty())
		{
			Hit += " / " + Stage.strServerDamageProfileId;
		}

		if (0u != Stage.iHitCount)
		{
			Hit += " / " + std::to_string(Stage.iHitCount) + " hit(s)";
		}

		Append_Unique(HitMotion, Hit);
	}

	if (Stage.Motion.has_value())
	{
		Append_Unique(
			HitMotion,
			"TO_ARENA_CENTER" == Stage.Motion->strKind
				? "Arena center / " + std::to_string(Stage.iDurationMs) + " ms"
				: Stage.Motion->strKind + " / " + std::to_string(Stage.Motion->fDistance) + " m");
	}

	if (Pattern.ServerMotion.has_value())
	{
		Append_Unique(
			HitMotion,
			"pattern " + Pattern.ServerMotion->strKind + " -> " + Pattern.ServerMotion->strAnchorId);
	}

	if (!Stage.strAimTargetPolicy.empty())
	{
		Append_Unique(HitMotion, "Aim / " + Stage.strAimTargetPolicy);
	}

	Render_ConnectionRow("Hit / Motion", Join(HitMotion));

	vector<string> World;

	for (const VALTAN_STAGE_ACTION_VIEW& Action : Stage.Actions)
	{
		Append_Unique(World, Action.strKind + (Action.strTargetId.empty() ? string{} : " -> " + Action.strTargetId));
	}

	for (const VALTAN_WORLD_EVENT_TRIGGER_REF_VIEW& Reference : Pattern.WorldEventTriggerRefs)
	{
		if (Reference.strStageId == Stage.strStageId)
		{
			Append_Unique(World, Reference.strTriggerKind);
		}
	}

	Render_ConnectionRow("World", Join(World));

	vector<string> Next;

	// 판단 2. Next에 넣을 값은 Stage.Branches의 각 항목에서 가져온다.
	for (const VALTAN_STAGE_BRANCH_VIEW& Branch : Stage.Branches)
	{
		Next.push_back(
			Branch.strOutcome + " -> " + (Branch.strNextActionId.has_value() ? *Branch.strNextActionId : "terminal"));
	}

	if (Next.empty())
	{
		const auto Current = std::find_if(
			Pattern.Stages.begin(),
			Pattern.Stages.end(),
			[&Stage](const VALTAN_STAGE_VIEW& Candidate)
			{
				return Candidate.strStageId == Stage.strStageId;
			});

		if (Current != Pattern.Stages.end() && std::next(Current) != Pattern.Stages.end())
		{
			Next.push_back("fallthrough -> " + std::next(Current)->strActionId);
		}
		else
		{
			Next.push_back("terminal");
		}
	}

	Render_ConnectionRow("Next", Join(Next));
	ImGui::EndTable();

	for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Stage.ProductCues)
	{
		ImGui::PushID(Cue.strOccurrenceId.c_str());

		// 판단 3. ‘Edit Linked Effect’에 선택 입력이 들어온 프레임에만 m_strEffectToolOpenPatternId에 Pattern.strPatternId
		// 값을 저장한다.
		if (ImGui::Button("Edit Linked Effect"))
		{
			m_strEffectToolOpenPatternId = Pattern.strPatternId;
			m_strEffectToolOpenStageId = Stage.strStageId;
			m_strEffectToolOpenCueOccurrenceId = Cue.strOccurrenceId;
			m_strEffectToolOpenEffectAssetId = Cue.strEffectAssetId;
			m_hasEffectToolOpenRequest = true;
			m_strActionFeedback = "Opening exact Product Effect: " + Cue.strEffectAssetId;
		}

		// 판단 4. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				"%s\n%s\n%s",
				Cue.strEffectAssetId.c_str(),
				Cue.strOccurrenceId.c_str(),
				Cue.bUsesStageClock
					? "Stage-clock cue: Effect Tool opens a static Valtan target with no animation timeline."
					: "Clip-bound cue: Effect Tool opens the complete synchronized Product timeline.");
		}

		ImGui::PopID();
	}

	for (const VALTAN_CAMERA_INVOCATION_VIEW& Invocation : Stage.CameraInvocations)
	{
		if (nullptr == Find_CameraCue(Invocation.strCameraCueId))
		{
			continue;
		}

		const string label = "Open Camera Tool##" + Invocation.strCameraCueId;

		if (ImGui::Button(label.c_str()))
		{
			m_CameraToolOpenRequest.strCueId = Invocation.strCameraCueId;
			m_hasCameraToolOpenRequest = true;
			m_strActionFeedback = "Opening Camera Tool: " + Invocation.strCameraCueId;
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", Invocation.strCameraCueId.c_str());
		}
	}
}

// 호출 위치 · CValtanBossTool::Start_BattlePatterns
// m_Graph.Rotation에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const Client::VALTAN_PATTERN_VIEW* CValtanBossTool::Find_Pattern(const string& strPatternId) const
{
	// 판단 1. 빈 패턴 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 nullptr를 돌려준다.
	if (strPatternId.empty())
	{
		return nullptr;
	}

	const auto FindIn = [&strPatternId](const vector<VALTAN_PATTERN_VIEW>& Patterns)
	{
		return std::find_if(
			Patterns.begin(),
			Patterns.end(),
			[&strPatternId](const VALTAN_PATTERN_VIEW& Pattern)
			{
				return Pattern.strPatternId == strPatternId;
			});
	};
	const auto Gimmick = FindIn(m_Graph.Gimmicks);

	if (Gimmick != m_Graph.Gimmicks.end())
	{
		return &*Gimmick;
	}

	const auto Rotation = FindIn(m_Graph.Rotation);

	return Rotation == m_Graph.Rotation.end() ? nullptr : &*Rotation;
}

// 호출 위치 · CValtanBossTool::Update_PlayRepeat
// 서버 test 대상으로 사용할 패턴 ID를 현재 목록에서 조회한다.
const Client::VALTAN_PATTERN_VIEW* CValtanBossTool::Find_TestPattern(const string& strPatternId) const
{
	if (!m_TestInventory.Contains(strPatternId))
	{
		return nullptr;
	}

	return Find_Pattern(strPatternId);
}

// 호출 위치 · CValtanBossTool::Render_LogicFlowTab
// 저작본이 아닌 제품 참조에서 지정 ID의 발탄 패턴을 찾는다.
const Client::ENCOUNTER_PATTERN_REFERENCE* CValtanBossTool::Find_ProductFallbackPattern(
	const string& strPatternId) const
{
	if (!Can_DisplayValtanView(m_eGraphAdmission) || !m_bProductFallbackReady || strPatternId.empty())
	{
		return nullptr;
	}

	return m_ProductFallbackEncounterReference.Find_Pattern(strPatternId);
}

// 호출 위치 · CValtanBossTool::Render_LogicFlowTab
// Pattern.stages에서 actionId 값이 strActionId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::ENCOUNTER_STAGE_REFERENCE* CValtanBossTool::Find_ProductFallbackStage(
	const ENCOUNTER_PATTERN_REFERENCE& Pattern, const string& strActionId) const
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 nullptr를 돌려준다.
	if (strActionId.empty())
	{
		return nullptr;
	}

	const auto Stage = std::find_if(
		Pattern.stages.begin(),
		Pattern.stages.end(),
		[&strActionId](const ENCOUNTER_STAGE_REFERENCE& Candidate)
		{
			return Candidate.actionId == strActionId || Candidate.stageId == strActionId;
		});

	return Pattern.stages.end() == Stage ? nullptr : &*Stage;
}

//HUD actionId를 이 Pattern의 Stage actionId에 대조해 첫 일치 항목을 차용한다. stable Stage ID는 그 항목에서 읽는다.
// 호출 위치 · CValtanBossTool::Synchronize_LiveSelection
const Client::VALTAN_STAGE_VIEW* CValtanBossTool::Find_LiveStage(const VALTAN_PATTERN_VIEW& Pattern) const
{
	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	if (!Boss.isValid || Boss.strPatternId != Pattern.strPatternId || Boss.strActionId.empty())
	{
		return nullptr;
	}

	const auto Stage = std::find_if(
		Pattern.Stages.begin(),
		Pattern.Stages.end(),
		[&Boss](const VALTAN_STAGE_VIEW& Candidate)
		{
			return Candidate.strActionId == Boss.strActionId;
		});

	return Stage == Pattern.Stages.end() ? nullptr : &*Stage;
}

//수동 Inspector의 stable Stage ID로 선택 항목을 찾는다. 반환 포인터는 graph reload 전까지만 유효하다.
// 호출 위치 · CValtanBossTool::Render_LogicPatternInspector
const Client::VALTAN_STAGE_VIEW* CValtanBossTool::Find_SelectedStage(const VALTAN_PATTERN_VIEW& Pattern) const
{
	const auto Stage = std::find_if(
		Pattern.Stages.begin(),
		Pattern.Stages.end(),
		[this](const VALTAN_STAGE_VIEW& Candidate)
		{
			return Candidate.strStageId == m_strSelectedStageId;
		});

	return Stage == Pattern.Stages.end() ? nullptr : &*Stage;
}

// 호출 위치 · CValtanBossTool::Render_ConnectionSummary
// m_Graph.IndependentEffects에서 strIndependentEffectId 값이 strIndependentEffectId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::VALTAN_INDEPENDENT_EFFECT_VIEW* CValtanBossTool::Find_IndependentEffect(
	const string& strIndependentEffectId) const
{
	const auto Effect = std::find_if(
		m_Graph.IndependentEffects.begin(),
		m_Graph.IndependentEffects.end(),
		[&strIndependentEffectId](const VALTAN_INDEPENDENT_EFFECT_VIEW& Candidate)
		{
			return Candidate.strIndependentEffectId == strIndependentEffectId;
		});

	return Effect == m_Graph.IndependentEffects.end() ? nullptr : &*Effect;
}

// 호출 위치 · CValtanBossTool::Render_ConnectionSummary
// 선택한 카메라 큐 식별자를 보스의 연출 정의에서 찾는다.
const Client::VALTAN_CINEMATIC_CAMERA_CUE* CValtanBossTool::Find_CameraCue(const string& strCueId) const
{
	const auto Cue = std::find_if(
		m_CameraDocument.Get_Cues().begin(),
		m_CameraDocument.Get_Cues().end(),
		[&strCueId](const VALTAN_CINEMATIC_CAMERA_CUE& Candidate)
		{
			return Candidate.strCueId == strCueId;
		});

	return Cue == m_CameraDocument.Get_Cues().end() ? nullptr : &*Cue;
}

// 호출 위치 · CValtanBossTool::Render_FlowSlotList
// 현재 선택 키에 해당하는 패턴 흐름 슬롯을 조회한다.
const Client::VALTAN_PATTERN_FLOW_SLOT* CValtanBossTool::Find_SelectedFlowSlot() const
{
	const VALTAN_PATTERN_FLOW_DEFINITION* pFlow = m_FlowDocument.Get_DefaultFlow();

	// 판단 1. pFlow의 멤버 Slots에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pFlow || m_strSelectedFlowSlotId.empty())
	{
		return nullptr;
	}

	const auto Slot = std::find_if(
		pFlow->Slots.begin(),
		pFlow->Slots.end(),
		[this](const VALTAN_PATTERN_FLOW_SLOT& Candidate)
		{
			return Candidate.strSlotId == m_strSelectedFlowSlotId;
		});

	return Slot == pFlow->Slots.end() ? nullptr : &*Slot;
}

// 호출 위치 · CValtanBossTool::Preview_SelectedFlowSlotIsolated
// 선택한 그래프 노드를 현재 흐름 문서에서 조회한다.
const Client::VALTAN_PATTERN_FLOW_NODE* CValtanBossTool::Find_SelectedFlowNode() const
{
	const VALTAN_PATTERN_FLOW_DEFINITION* const pFlow = m_FlowDocument.Get_DefaultFlow();

	// 판단 1. pFlow의 멤버 Nodes에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pFlow || m_strSelectedFlowSlotId.empty())
	{
		return nullptr;
	}

	const auto Node = std::find_if(
		pFlow->Nodes.begin(),
		pFlow->Nodes.end(),
		[this](const VALTAN_PATTERN_FLOW_NODE& Candidate)
		{
			return Candidate.strNodeId == m_strSelectedFlowSlotId;
		});

	return Node == pFlow->Nodes.end() ? nullptr : &*Node;
}

// 호출 위치 · CValtanBossTool::Render_FlowSelectedSlot
// 선택한 그래프 간선을 현재 흐름 문서에서 조회한다.
const Client::VALTAN_PATTERN_FLOW_EDGE* CValtanBossTool::Find_SelectedFlowEdge() const
{
	const VALTAN_PATTERN_FLOW_DEFINITION* const pFlow = m_FlowDocument.Get_DefaultFlow();

	// 판단 1. pFlow의 멤버 Edges에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pFlow || m_strSelectedFlowEdgeId.empty())
	{
		return nullptr;
	}

	const auto Edge = std::find_if(
		pFlow->Edges.begin(),
		pFlow->Edges.end(),
		[this](const VALTAN_PATTERN_FLOW_EDGE& Candidate)
		{
			return Candidate.strEdgeId == m_strSelectedFlowEdgeId;
		});

	return Edge == pFlow->Edges.end() ? nullptr : &*Edge;
}

// 현재 허용된 패턴 정의들의 ID를 모아 후속 검증·선택에 전달한다.
vector<string> CValtanBossTool::Build_AdmittedPatternIds() const
{
	vector<string> PatternIds;
	PatternIds.reserve(m_TestInventory.Get_PatternCount());
	PatternIds.insert(PatternIds.end(), m_TestInventory.CorePatternIds.begin(), m_TestInventory.CorePatternIds.end());
	PatternIds.insert(
		PatternIds.end(),
		m_TestInventory.AnimatorPatternIds.begin(),
		m_TestInventory.AnimatorPatternIds.end());
	PatternIds.insert(
		PatternIds.end(),
		m_TestInventory.DerivedPatternIds.begin(),
		m_TestInventory.DerivedPatternIds.end());

	return PatternIds;
}
NS_END
