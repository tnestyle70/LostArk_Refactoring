#include "AuthoringPreviewSession.h"
#include "Shared_Macros.h"
#include "ToolWorkspace.h"
#include "SequencePlaybackSession.h"
#include "ActionWorkbenchSessions.h"
#include "KoukuRaidPlaybackSession.h"
#include "Animation_Tool.h"
#include "Camera_Free.h"
#include "CameraTool.h"
#include "DevTool_Manager.h"
#include "EffectAuthoringSequencer.h"
#include "EffectRecoveryCamera.h"
#include "GameInstance.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Level_CharacterSelect.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "SequencerTool.h"
#include "SequencerAnimationBrowser.h"
#include "ValtanActionWorkbench.h"

NS_BEGIN(Client)
// CAuthoringPreviewSession의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CAuthoringPreviewSession::CAuthoringPreviewSession() = default;

CAuthoringPreviewSession::~CAuthoringPreviewSession() = default;

bool CAuthoringPreviewSession::Can_ControlSequencerPreviewClock(const CKoukuSaydonPresentationPlayer* player)
{
	return !player || (!player->Preview_IsServerClock() && !player->Preview_IsModelReference());
}

// 호출 위치 · CAuthoringPreviewSession::Stop
// m_eCompositionPreviewOwner 값이 owner와 같은 경우 이 단계에서 반환한다. owner 값을 m_eCompositionPreviewOwner에 기록한다. previousWorkbench->Set_PreviewState에 state를 인자로 전달한다.
void CAuthoringPreviewSession::Claim(const DEBUG_TOOL owner, CActionWorkbenchSessions& workbenches)
{
	if (m_pRecoveryCameraPreview)
	{
		m_pRecoveryCameraPreview->Stop();
	}

	// 판단 1. 현재 소유자가 다시 미리보기를 요청하면 다른 도구로의 인계가 필요 없다. 기존 세션을 중단하기 전에 소유자를 비교한다.
	if (m_eCompositionPreviewOwner == owner)
	{
		return;
	}

	auto* previousWorkbench =
		m_eCompositionPreviewOwner == DEBUG_TOOL::SEQUENCER
			? workbenches.KoukuPattern()
			: (m_eCompositionPreviewOwner == DEBUG_TOOL::SEQUENCER_BENCHMARK ? workbenches.Sequence() : nullptr);
	const bool hadSequencerPreview = m_eCompositionPreviewOwner == DEBUG_TOOL::SEQUENCER ||
									 m_eCompositionPreviewOwner == DEBUG_TOOL::SEQUENCER_BENCHMARK;
	auto* previousBrowser = hadSequencerPreview ? workbenches.AnimationBrowser() : nullptr;

	if (m_eCompositionPreviewOwner == DEBUG_TOOL::SEQUENCER_BENCHMARK)
	{
		if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
		{
			arena->Notify_SequencePlaybackEnded();
		}
	}

	if (previousWorkbench)
	{
		previousWorkbench->Cancel_CompleteSequencePlay();

		auto state = previousWorkbench->Get_PreviewState();
		state.bPlaying = false;
		state.bPaused = true;
		previousWorkbench->Set_PreviewState(state);
	}

	if (previousBrowser)
	{
		auto state = previousBrowser->Get_AnimationPreviewState();
		state.bPlaying = false;
		state.bPaused = true;
		previousBrowser->Set_AnimationPreviewState(std::move(state));
	}

	m_eCompositionPreviewOwner = owner;
	m_eColliderAuthoringOwner = DEBUG_TOOL::NONE;
	m_iColliderAuthoringDraftGeneration = UINT64_MAX;
}

// 도구를 넘겨받은 이펙트 시퀀서는 같은 재생기의 모델 참조와 월드 소품을 이미 점유한다.
// 이때 예전 패턴 세션은 자신의 도착 큐와 상태만 정리해야 새로 표시한 모델이 유지된다.
void CAuthoringPreviewSession::Stop(const DEBUG_TOOL owner, const AUTHORING_PREVIEW_BACKENDS& backends)
{
	if (m_eCompositionPreviewOwner != owner)
	{
		return;
	}

	if (m_pRecoveryCameraPreview)
	{
		m_pRecoveryCameraPreview->Stop();
	}

	if (owner == DEBUG_TOOL::NONE || (backends.player && backends.player->Preview_IsServerClock()))
	{
		return;
	}

	// 판단 1. DEBUG_TOOL::SEQUENCER_BENCHMARK 상태에 들어온 경우의 동작은 Clear_Arrivals 호출로 처리한다.
	if (owner == DEBUG_TOOL::SEQUENCER_BENCHMARK)
	{
		backends.playback.Clear_Arrivals();
	}

	if (!Can_ControlSequencerPreviewClock(backends.player))
	{
		Claim(DEBUG_TOOL::NONE, backends.workbenches);
		return;
	}

	if (backends.workspace.Find_Animation())
	{
		string stoppedAnimationStatus;
		(void)backends.workspace.Find_Animation()->Stop_KoukuCompositionPreview(stoppedAnimationStatus);
	}

	if (backends.player)
	{
		backends.player->Stop_Preview();
	}

	if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
	{
		arena->Debug_StopCompositionWorldPreview();
	}

	Claim(DEBUG_TOOL::NONE, backends.workbenches);
}

// 같은 편집기·세대는 한 번만 제출한다. 소유권 전환 뒤에도 직렬 번호는 단조 증가한다.
void CAuthoringPreviewSession::Refresh_Collider(
	DEBUG_TOOL owner, const CKoukuSaydonActionWorkbench& workbench, CKoukuSaydonPresentationPlayer& player)
{
	const auto generation = workbench.Get_DraftGeneration();

	// 판단 1. m_eColliderAuthoringOwner 갱신에 필요한 m_eColliderAuthoringOwner의 조건을 먼저 확인한다.
	// m_eColliderAuthoringOwner == owner && m_iColliderAuthoringDraftGeneration == generation인 경우에는 이
	// 호출을 끝낸다.
	if (m_eColliderAuthoringOwner == owner && m_iColliderAuthoringDraftGeneration == generation)
	{
		return;
	}

	m_eColliderAuthoringOwner = owner;
	m_iColliderAuthoringDraftGeneration = generation;
	player.Refresh_ColliderAuthoring(workbench.Get_Composition(), ++m_iColliderAuthoringSerial);
}

bool CAuthoringPreviewSession::Preview_RecoveryCamera(
	const string& effectId,
	const string& cameraId,
	const float4x4_t& root,
	string& status,
	const AUTHORING_PREVIEW_BACKENDS& backends,
	ID3D11Device* device,
	ID3D11DeviceContext* context)
{
	if (!backends.workbenches.Sequencer() || !backends.workbenches.Sequencer()->Is_Open() ||
		(backends.player && backends.player->Preview_IsServerClock()))
	{
		status = "Open Composition Resources and stop Server playback before previewing a Camera.";
		return false;
	}

	shared_ptr<CCamera_Free> camera;
	const auto level = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	if (level == LEVEL::VALTAN_ARENA)
	{
		if (auto* arena = CLevel_ValtanArena::Get_Active())
		{
			camera = arena->Get_DebugCamera();
		}
	}
	else if (level == LEVEL::KOUKUSAYDON_ARENA)
	{
		if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
		{
			camera = arena->Get_DebugCamera();
		}
	}
	else if (level == LEVEL::CHARACTER_SELECT)
	{
		if (auto* arena = CLevel_CharacterSelect::Get_Active())
		{
			camera = arena->Get_DebugCamera();
		}
	}

	// 판단 1. camera의 멤버 Is_FollowEnabled에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!camera)
	{
		status = "The current Level has no Composition preview camera.";
		return false;
	}

	if (!camera->Is_FollowEnabled())
	{
		status = "Switch to Follow camera (F6) to preview this Camera resource.";
		return false;
	}

	// 원본의 identity/keys와 현재 root/aspect의 첫 pose를 먼저 검사한다. 삭제·파손된
	// 리소스나 유효하지 않은 모델 basis는 이미 재생 중인 owner를 중단하지 않는다.
	EFFECT_CAMERA_ROW candidate;
	VALTAN_CINEMATIC_CAMERA_POSE firstPose;
	float3_t firstUp;

	// 판단 2. CEffectRecoveryCamera::Sample도 candidate를 사용하므로 먼저 Load_Resource의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!CEffectRecoveryCamera::Load_Resource(effectId, cameraId, candidate, status))
	{
		return false;
	}

	candidate.startMs = 0u;
	candidate.muted = false;

	if (!CEffectRecoveryCamera::Sample(candidate, 0u, root, camera->Get_AspectRatio(), firstPose, firstUp, status))
	{
		return false;
	}

	Stop(m_eCompositionPreviewOwner, backends);

	if (backends.workspace.Find_Animation() &&
		backends.workspace.Find_Animation()->Get_ValtanCompositionPreviewState().bPlaying)
	{
		string stopped;
		backends.workspace.Find_Animation()->Stop_ValtanCompositionPattern(stopped);
	}

	if (backends.workspace.Find_Camera())
	{
		backends.workspace.Find_Camera()->Stop_CompositionPreview();
	}

	if (!m_pRecoveryCameraPreview)
	{
		m_pRecoveryCameraPreview =
			make_unique<CEffectAuthoringSequencer>(device, context, nullptr, "camera.resource.preview");
	}

	m_pRecoveryCameraPreview->Set_Camera(camera);

	const bool ready = m_pRecoveryCameraPreview->Preview_CameraSource(effectId, cameraId, root);
	status = m_pRecoveryCameraPreview->Status();

	if (!ready)
	{
		return false;
	}

	m_iRecoveryCameraPreviewLevel = CGameInstance::Get().Get_CurrentLevelID();

	const auto target = backends.workbenches.Sequencer()->Get_SelectedTarget();

	m_iRecoveryCameraPreviewTarget = static_cast<int>(target);
	m_bRecoveryCameraPreviewValtan = backends.workbenches.Sequencer()->Uses_ValtanSession();

	const auto* workbench = target == COMPOSITION_WORKBENCH_TARGET::SEQUENCE ? backends.workbenches.Sequence()
																			 : backends.workbenches.KoukuPattern();

	m_strRecoveryCameraPreviewPattern = m_bRecoveryCameraPreviewValtan && backends.workbenches.Valtan()
											? backends.workbenches.Valtan()->Get_SelectedPatternId()
											: (workbench ? workbench->Get_SelectedPatternId() : string{});

	return true;
}

// 복구 카메라 미리보기가 존재하고 활성 상태인지 조회한다.
bool CAuthoringPreviewSession::Is_RecoveryCameraPlaying() const
{
	return m_pRecoveryCameraPreview && m_pRecoveryCameraPreview->Is_Active();
}

void CAuthoringPreviewSession::Update_RecoveryCamera(
	float delta,
	bool activeValtanSession,
	CActionWorkbenchSessions& workbenches,
	const CDevTool_Manager& tools,
	CKoukuSaydonPresentationPlayer* player)
{
	// 판단 1. 활성 복구 카메라 미리보기가 현재 워크벤치 대상·입력 소유자·레벨·서버 시계와 맞는지 판정하고 프레임 시간과 활성 여부를 전달한다.
	if (m_pRecoveryCameraPreview && m_pRecoveryCameraPreview->Is_Active())
	{
		const auto target = workbenches.Sequencer() ? workbenches.Sequencer()->Get_SelectedTarget()
													: COMPOSITION_WORKBENCH_TARGET::CHARACTER;
		const auto expectedOwner =
			target == COMPOSITION_WORKBENCH_TARGET::SEQUENCE ? DEBUG_TOOL::SEQUENCER_BENCHMARK : DEBUG_TOOL::SEQUENCER;
		const auto* workbench =
			target == COMPOSITION_WORKBENCH_TARGET::SEQUENCE ? workbenches.Sequence() : workbenches.KoukuPattern();
		const string pattern = m_bRecoveryCameraPreviewValtan && workbenches.Valtan()
								   ? workbenches.Valtan()->Get_SelectedPatternId()
								   : (workbench ? workbench->Get_SelectedPatternId() : string{});
		const bool active = tools.IsHubVisible() && tools.IsWindowVisible(DEBUG_TOOL::SEQUENCER) &&
							workbenches.Sequencer() && workbenches.Sequencer()->Is_Open() &&
							static_cast<int>(target) == m_iRecoveryCameraPreviewTarget &&
							workbenches.Sequencer()->Uses_ValtanSession() == m_bRecoveryCameraPreviewValtan &&
							CGameInstance::Get().Get_CurrentLevelID() == m_iRecoveryCameraPreviewLevel &&
							tools.InputOwner() == expectedOwner && pattern == m_strRecoveryCameraPreviewPattern &&
							m_eCompositionPreviewOwner == DEBUG_TOOL::NONE && !activeValtanSession &&
							(!player || !player->Preview_IsServerClock());

		m_pRecoveryCameraPreview->Update(delta, active);
	}
}

void CAuthoringPreviewSession::Pause_LocalPreview(
	DEBUG_TOOL owner, CKoukuSaydonPresentationPlayer* player, CAnimation_Tool* animation)
{
	if (Get_Owner() != owner || !player || !Can_ControlSequencerPreviewClock(player))
	{
		return;
	}

	// 교체가 거부되어 이전 장면을 남기는 경우에도 이전 소리 window는 정지시킨다.
	// 수정한 타임라인 뒤로 이전 preview 소리가 계속 나지 않게 한다.
	player->Pause_Preview(true);

	if (animation)
	{
		string pauseStatus;
		(void)animation->Set_KoukuCompositionPreviewPaused(true, pauseStatus);
	}
}

void CAuthoringPreviewSession::Update_CompositionColliders(
	span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes,
	const CKoukuRaidPlaybackSession& raidPlayback,
	CKoukuSaydonPresentationPlayer* player)
{
	// 판단 1. 초안 generation은 각 세션 내부 값이므로 소유자를 고른 뒤 공용 소비자용 증가 serial을 부여한다.
	// 서로 다른 초안에 같은 occurrence ID가 있어도 같은 편집으로 오인하지 않게 한다.
	for (const auto& route : compositionRoutes)
	{
		if (raidPlayback.Has_ActiveGate() || !route.workbench || !player || !Can_ControlSequencerPreviewClock(player))
		{
			continue;
		}

		const bool ownsPreview = route.owner == Get_Owner();
		const bool productDebugAuthoring =
			Get_Owner() == DEBUG_TOOL::NONE && !player->Preview_Playing() && route.owner == DEBUG_TOOL::SEQUENCER;

		if (!ownsPreview && !productDebugAuthoring)
		{
			continue;
		}

		Refresh_Collider(route.owner, *route.workbench, *player);
	}
}

// m_pRecoveryCameraPreview이 보유한 객체 참조를 해제한다.
void CAuthoringPreviewSession::Release_RecoveryCamera()
{
	m_pRecoveryCameraPreview.reset();
}

NS_END
