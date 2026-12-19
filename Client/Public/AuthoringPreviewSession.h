#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "DeveloperToolId.h"

NS_BEGIN(Client)
struct SEQUENCER_PREVIEW_ROUTE;
class CKoukuRaidPlaybackSession;
class CActionWorkbenchSessions;
class CAnimation_Tool;
class CDevTool_Manager;
class CEffectAuthoringSequencer;
class CKoukuCompositionEditor;
using CKoukuSaydonActionWorkbench = CKoukuCompositionEditor;
class CKoukuSaydonPresentationPlayer;
class CSequencePlaybackSession;
class CToolWorkspace;

// 한 호출 동안만 빌리는 재생 경계다. 요청이 끝난 뒤 Level·플레이어 포인터를 보관하지 않는다.
// AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Preview_RecoveryCamera에서 workbenches 값을 읽는다.
struct AUTHORING_PREVIEW_BACKENDS
{
	CActionWorkbenchSessions& workbenches;
	CSequencePlaybackSession& playback;
	CToolWorkspace& workspace;
	CKoukuSaydonPresentationPlayer* player;
};

// 로컬 시퀀서들이 공유하는 미리보기 소유권·충돌 도형 세대·카메라 샘플러를 함께 전환한다.
class CAuthoringPreviewSession final
{
public:
	CAuthoringPreviewSession();
	~CAuthoringPreviewSession();

public:
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Animation
	// 이 객체에 저장된 m_eCompositionPreviewOwner 값을 반환한다.
	DEBUG_TOOL Get_Owner() const
	{
		return m_eCompositionPreviewOwner;
	}
	// 동일한 쿠크 재생기를 빌리는 서버와 이펙트 모델 참조는 각자 자신의 시각만 샘플한다.
	// 재생기 생성 전의 로컬 애니메이션 전용 세션도 편집 명령을 받을 수 있다.
	static bool Can_ControlSequencerPreviewClock(const CKoukuSaydonPresentationPlayer* player);
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Stop (owner에 DEBUG_TOOL::NONE 전달)
	void Claim(DEBUG_TOOL owner, CActionWorkbenchSessions& workbenches);
	// 대표 호출 위치 · SequencerPreviewOwnership.cpp의 CDevTool_Manager::Stop_CompositionPreview
	void Stop(DEBUG_TOOL owner, const AUTHORING_PREVIEW_BACKENDS& backends);
	// 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Update_CompositionColliders
	void Refresh_Collider(
		DEBUG_TOOL owner, const CKoukuSaydonActionWorkbench& workbench, CKoukuSaydonPresentationPlayer& player);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Play_RecoveryCameraPreview
	bool Preview_RecoveryCamera(
		const string& effectId,
		const string& cameraId,
		const float4x4_t& root,
		string& status,
		const AUTHORING_PREVIEW_BACKENDS& backends,
		ID3D11Device* device,
		ID3D11DeviceContext* context);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	bool Is_RecoveryCameraPlaying() const;
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_RecoveryCamera(
		float delta,
		bool activeValtanSession,
		CActionWorkbenchSessions& workbenches,
		const CDevTool_Manager& tools,
		CKoukuSaydonPresentationPlayer* player);
	// 시작 요청이 거절되면 같은 로컬 소유자의 시계와 애니메이션을 함께 멈춘다.
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PatternPreviewRequest
	void Pause_LocalPreview(DEBUG_TOOL owner, CKoukuSaydonPresentationPlayer* player, CAnimation_Tool* animation);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_SequencerPreview
	void Update_CompositionColliders(
		span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes,
		const CKoukuRaidPlaybackSession& raidPlayback,
		CKoukuSaydonPresentationPlayer* player);
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_RecoveryCamera();

private:
	unique_ptr<CEffectAuthoringSequencer> m_pRecoveryCameraPreview;
	uint32_t m_iRecoveryCameraPreviewLevel = UINT32_MAX;
	int m_iRecoveryCameraPreviewTarget = -1;
	bool m_bRecoveryCameraPreviewValtan = false;
	string m_strRecoveryCameraPreviewPattern;
	DEBUG_TOOL m_eCompositionPreviewOwner = DEBUG_TOOL::NONE;
	DEBUG_TOOL m_eColliderAuthoringOwner = DEBUG_TOOL::NONE;
	uint64_t m_iColliderAuthoringDraftGeneration = UINT64_MAX;
	uint64_t m_iColliderAuthoringSerial = 0;

};
NS_END
