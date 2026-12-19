#pragma once

#include "Client_Defines.h"
#include "EffectDataFormat.h"
#include "Loading_EffectCatalog.h"
#include "Effect_DocumentRenderer.h"
#include "Effect_Playback.h"
#include "Effect_ScreenOverlayPresentation.h"
#include "GameObject.h"
#include "Presentation_Manager.h"
#include "PresentationProvider.h"

NS_BEGIN(Client)

class CCharacter;

class CEffectObject final : public CGameObject, public IPresentationProvider
{
private:
	friend class CEffectPlayback;

public:
	// Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate에서 RootWorld·bAutoPlay 필드에 값을 기록한다.
	// Effect_Object.cpp의 CEffectObject::Initialize에서 RootWorld·bAutoPlay 값을 읽는다.
	struct EFFECT_OBJECT_DESC : public CGameObject::GAMEOBJECT_DESC
	{
		const EFFECT_DOCUMENT_DESC* pDocument = nullptr;
		shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPreparedResources;
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProgramProjection;
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pReconstructedRuntimePreparation;
		shared_ptr<const CEffectScreenOverlayPresentation> pScreenOverlayPresentationTemplate;
		float4x4_t RootWorld{};
		bool_t bAutoPlay = true;
		bool_t bRequirePreparedResources = false;
		f32_t fPlaybackRate = 1.f;
		weak_ptr<CCharacter> pControlOwner;
		bool_t bExplicitControlOwner = false;
		bool_t bControlPreview = true;
		uint32_t iControlActionStartTick = 0u;
	};

public:
	// 재정의하는 가상 함수 · CGameObject::Update
	virtual void Update(f32_t fTimeDelta) override;
	virtual void Update_Late(f32_t fTimeDelta) override;
	// 레벨이 최종 카메라를 확정한 뒤 직접 제출할 때는 Update_Late의 자동 제출을 끈다.
	void Use_ExplicitRenderSubmission();
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Update_Late
	HRESULT Submit_RenderGroups();
	virtual HRESULT Render() override;
	virtual HRESULT Render_Shadow() override;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Render
	HRESULT Render_NonBlendModelCues();
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Render
	HRESULT Render_WorldMarks();
	virtual void Begin_PresentationSubmission() override;
	virtual HRESULT Submit_Presentation() override;
	// 현재 m_bPresentationFailureIsolated 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	// 가상 호출 경로 · CEffectObject::Is_PresentationFailureIsolated(Effect_Object.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	virtual bool_t Is_PresentationFailureIsolated() const override
	{
		return m_bPresentationFailureIsolated;
	}
	// 이 객체에 저장된 m_ePresentationFailureScope 값을 반환한다.
	// 가상 호출 경로 · CEffectObject::Get_PresentationFailureScope(Effect_Object.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	virtual PRESENTATION_FAILURE_SCOPE Get_PresentationFailureScope() const override
	{
		return m_ePresentationFailureScope;
	}
	virtual void Finalize_PresentationSubmission(bool_t bCommitted) override;

	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Stage_Row
	bool_t Set_BloomIntensity(f32_t value, string& error);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_Presentation
	f32_t Get_BloomIntensity() const;
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Initialize
	bool_t Stage_Document(const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Initialize
	bool_t Stage_PreparedDocument(
		const EFFECT_DOCUMENT_DESC& Document,
		shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPreparedResources,
		string& strOutError);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Initialize (pProjection에 Desc.pVisualProgramProjection 전달)
	bool_t Stage_PrevalidatedVisualProgramDocument(
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
		shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPreparedResources,
		string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Initialize
	bool_t Stage_ReconstructedRuntimeProgram(const EFFECT_OBJECT_DESC& Desc, string& strOutError);
	bool_t Stage_ReconstructedSourceRuntime(
		const EFFECT_DOCUMENT_DESC& Document,
		shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPreparedResources,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		string& strOutError);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Initialize (pProjection에 Desc.pVisualProgramProjection 전달)
	bool_t Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
		shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPreparedResources,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		string& strOutError);
	bool_t Stage_ReconstructedDiagnostic(
		shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_FRAME> pFrame,
		RECONSTRUCTED_DIAGNOSTIC_SOLO eSolo,
		string& strOutError);
	void Set_ReconstructedDiagnosticSolo(RECONSTRUCTED_DIAGNOSTIC_SOLO eSolo);
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate
	void Use_ExternalModelCueAnchors();
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate
	void Set_PresentationControlOwner(const weak_ptr<CCharacter>& owner, bool_t preview, uint32_t actionStartTick = 0u);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Bind_ModelCueAnchorProvider
	void Set_AfterimageOwnerProvider(CEffectDocumentRenderer::AFTERIMAGE_OWNER_PROVIDER provider);
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate (elementId에 Desc.strElementId 전달)
	bool_t Select_OccurrenceElement(string_view elementId, string& status);
	// Product source-local visibility reuses the same object-local submission mask.
	// Evaluation and the admitted document remain unchanged.
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview
	bool_t Set_SubmissionElementSet(vector<string> elementIds, string& error);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_PreviewElementIsolation
	bool_t Set_PreviewSubmissionIsolation(const EFFECT_PREVIEW_SUBMISSION_ISOLATION& Isolation, string& strOutError);
	bool_t Set_PreviewElementIsolation(vector<string> ElementIds, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ResetVisualPreviewIsolation
	void Reset_PreviewSubmissionIsolation();
	// m_pRenderer의 Get_PreviewSubmissionIsolation에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
	// 직접 호출 · CEffect_Tool::Stage_RuntimeOccurrenceTuningPreview(Effect_Tool_OccurrenceAuthoring.cpp)
	const EFFECT_PREVIEW_SUBMISSION_ISOLATION& Get_PreviewSubmissionIsolation() const
	{
		return m_pRenderer->Get_PreviewSubmissionIsolation();
	}
	// 호출 위치 · Effect_Tool_TransformHistory.cpp의 CEffect_Tool::Update_ReconstructedDiagnosticRoot
	// 현재 m_bReconstructedDiagnosticActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_ReconstructedDiagnosticActive() const
	{
		return m_bReconstructedDiagnosticActive;
	}
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	// m_bReconstructedSourceRuntimeActive가 참이고 m_bRenderFailureIsolated가 거짓일 때만 true다.
	bool_t Is_ReconstructedSourceRuntimeActive() const
	{
		return m_bReconstructedSourceRuntimeActive && !m_bRenderFailureIsolated;
	}
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
	// m_bSourceVisualProgramActive가 참이고 m_bRenderFailureIsolated가 거짓일 때만 true다.
	bool_t Is_SourceVisualProgramActive() const
	{
		return m_bSourceVisualProgramActive && !m_bRenderFailureIsolated;
	}
	// m_Playback의 Get_SourceVisualProgramProjection에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
	// 직접 호출 · CEffect_Tool::Resolve_VisualProgramProjectionForAuthoring(Effect_Tool_OccurrenceAuthoring.cpp)
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& Get_SourceVisualProgramProjection() const
	{
		return m_Playback.Get_SourceVisualProgramProjection();
	}
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Update
	// 현재 m_bRenderFailureIsolated 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_RenderFailureIsolated() const
	{
		return m_bRenderFailureIsolated;
	}
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Submit_LevelPlacementSample
	// 이 객체에 저장된 m_hRenderFailure 값을 반환한다.
	HRESULT Get_IsolatedRenderFailure() const
	{
		return m_hRenderFailure;
	}
	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	void Set_RootWorld(const float4x4_t& RootWorld);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Seek_WorldRoot
	bool_t Set_PresentationPostTransform(const float4x4_t* postTransform, string& error);
	// 직접 호출 · CEffectObject::Render(Effect_Object.cpp)
	// m_PresentationFrame 조건을 만족하는 경우 *m_PresentationFrame를 반환한다. 그 밖에는 m_Playback.Get_Frame()를 반환한다.
	const EFFECT_EVALUATED_FRAME& Get_PresentationFrame() const
	{
		return m_PresentationFrame ? *m_PresentationFrame : m_Playback.Get_Frame();
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_PresentationSample
	bool_t Validate_ParticleParameters(const vector<EFFECT_PARAMETER_INPUT>& Parameters, string& strOutError) const;
	// 호출 위치 · Effect_Presentation.cpp의 Commit_ExternalTransformHistorySample
	bool_t Set_PresentationSample(
		const float4x4_t& RootWorld, const vector<EFFECT_PARAMETER_INPUT>& Parameters, string& strOutError);
	/* PresentationService calls this immediately before its single seek/update.
	   It changes only the pending root so FOLLOW does not rebuild twice. */
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Synchronize_FollowAnchors (RootWorld에 Effect.WorldRoot 전달)
	// RootWorld 값을 m_RootWorld에 보관한다.
	void Set_RootWorldForNextUpdate(const float4x4_t& RootWorld);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Record_V1Anchors
	void Set_SourceAnchorWorlds(const unordered_map<string, float4x4_t>& SourceAnchorWorlds);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Record_V1Anchors
	void Set_SourceAnchorWorlds(unordered_map<string, float4x4_t>&& SourceAnchorWorlds);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview
	void Set_SampleTime(f32_t fSampleTimeSeconds);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Update
	void Advance_Preview(f32_t fTimeDelta);
	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update_EffectTool_WorldPreview
	void Advance_Preview(f32_t fTimeDelta, const float4x4_t& RootWorld);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_ReconstructedArtist31470 (fSampleTimeSeconds에 Desc.fInitialSampleTimeSeconds 전달)
	bool_t Set_SampleTimeWithTransformHistory(
		f32_t fSampleTimeSeconds, const IEffectTransformSource& TransformProvider, string& strOutError);
	// 대표 호출 위치 · Effect_Presentation.cpp의 Commit_ExternalTransformHistorySample (TransformProvider에 Effect.ExternalTransformProvider 전달)
	bool_t Advance_PreviewWithTransformHistory(
		f32_t fTimeDelta, const IEffectTransformSource& TransformProvider, string& strOutError);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Update (반환값을 fCommittedClock에 저장)
	// m_Playback.Get_FixedStepClockSeconds에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	f64_t Get_PreviewFixedStepClockSeconds() const
	{
		return m_Playback.Get_FixedStepClockSeconds();
	}
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Submit_VisibleLevelPresentations (반환값을 previousStep에 저장)
	// m_Playback.Get_SimulationStep에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint64_t Get_PreviewSimulationStep() const
	{
		return m_Playback.Get_SimulationStep();
	}
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview
	// bPlaying 입력으로 계산한 값을 m_bPlaying에 저장해 다음 처리에서 사용한다.
	void Set_Playing(bool_t bPlaying);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Refresh_Effects
	void Preserve_StartingSceneCapture(const CEffectObject& Previous);
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Has_CapturedScreenPost
	bool_t Has_CapturedScreenPost(const string& elementId) const;
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Get_ScreenPostCaptureResult
	HRESULT Get_ScreenPostCaptureResult(const string& elementId) const;
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Set_ScreenPostCaptureAllowed
	void Set_ScreenPostCaptureAllowed(bool_t allowed);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate (endSeconds에 Desc.fExternalPlaybackEndSeconds 전달)
	void Set_ScreenPostPlaybackEnd(f32_t endSeconds);
	// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Update_EffectTool_WorldPreview (bVisible에 m_Preview.bPreviewVisibleRequested 전달)
	void Set_Visible(bool_t bVisible);
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Replace_WorldRootPreviews
	// 현재 m_bVisible 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Visible() const
	{
		return m_bVisible;
	}
	// Inspection hides drawing without touching owner controls or sample history.
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate (visible에 Active.bInspectionVisible 전달)
	// visible를 m_bInspectionVisible에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Set_InspectionVisible(bool_t visible);
	// 현재 m_bInspectionVisible 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_InspectionVisible() const
	{
		return m_bInspectionVisible;
	}
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_TestParticleSystem
	void Reset();
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate
	// m_Playback.Enable_OwnerSustainedSourceLoops에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Enable_OwnerSustainedSourceLoops(string& strOutError);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate (fEndSeconds에 Desc.fSourceLoopEndSeconds 전달)
	// m_Playback.Set_SourceLoopEndSeconds에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Set_SourceLoopEndSeconds(f32_t fEndSeconds, string& strOutError);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Update
	// 이펙트 본 재생이 끝나고 화면 오버레이도 없거나 재생을 마쳤을 때만 객체 전체의 재생 종료로 판단한다.
	bool_t Is_Finished() const
	{
		return m_Playback.Is_Finished() &&
			   (nullptr == m_pScreenOverlayPresentation || !m_pScreenOverlayPresentation->Is_Playing());
	}
	// m_Playback.Query_ParticleRuntimeProbe에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Query_ParticleRuntimeProbe(string_view strElementId, EFFECT_PARTICLE_RUNTIME_PROBE& OutProbe) const
	{
		return m_Playback.Query_ParticleRuntimeProbe(strElementId, OutProbe);
	}
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Stage_Row
	// m_Playback.Has_InfiniteSourceEmitters에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Has_InfiniteSourceEmitters() const
	{
		return m_Playback.Has_InfiniteSourceEmitters();
	}
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append
	// m_Playback.Get_DurationSeconds에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	f32_t Get_PreviewDurationSeconds() const
	{
		return m_Playback.Get_DurationSeconds();
	}
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringSequencer::Sample_Row(EffectAuthoringSequencer.cpp)
	const string& Get_Status() const
	{
		return m_strStatus;
	}
	// 소유 객체의 m_LastPresentationSubmissionStats에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const PRESENTATION_SUBMISSION_STATS& Get_LastPresentationSubmissionStats() const
	{
		return m_LastPresentationSubmissionStats;
	}
	// m_pRenderer의 Get_LastRenderSubmissionStats에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
	const EFFECT_GPU_RENDER_SUBMISSION_STATS& Get_LastRenderSubmissionStats() const
	{
		return m_pRenderer->Get_LastRenderSubmissionStats();
	}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	bool_t Set_TestPreviewElementIsolation(vector<string> ElementIds, string& strOutError);
	// m_Playback의 Get_Frame에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
	const EFFECT_EVALUATED_FRAME& Get_ReconstructedTestFrame() const
	{
		return m_Playback.Get_Frame();
	}
#endif
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	// m_ReconstructedRuntimeBoundary.Get_Preparation에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> Get_ReconstructedRuntimePreparation() const
	{
		return m_ReconstructedRuntimeBoundary.Get_Preparation();
	}
	// m_ReconstructedRuntimeBoundary.Get_CatalogEntry에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> Get_ReconstructedRuntimeEntry() const
	{
		return m_ReconstructedRuntimeBoundary.Get_CatalogEntry();
	}
	// 대표 호출 위치 · Effect_Object.cpp의 Write_V1ObjectFailure (반환값을 program에 저장)
	// m_ReconstructedRuntimeBoundary.Get_Program에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_ReconstructedRuntimeProgram() const
	{
		return m_ReconstructedRuntimeBoundary.Get_Program();
	}
	// m_Playback.Get_ReconstructedRuntimeProgram에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_PlaybackReconstructedRuntimeProgram() const
	{
		return m_Playback.Get_ReconstructedRuntimeProgram();
	}
	// m_pRenderer->Get_ReconstructedRuntimeProgram에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_RendererReconstructedRuntimeProgram() const
	{
		return m_pRenderer->Get_ReconstructedRuntimeProgram();
	}

private:
	// Clone이 넘긴 설정은 초기화 중에만 빌린다. 시간과 패스 진행 상태는 이 인스턴스가 소유한다.
	HRESULT Ready_ScreenOverlay(const EFFECT_OBJECT_DESC& Desc);
	HRESULT Ready_Playback(const EFFECT_OBJECT_DESC& Desc);
	HRESULT Submit_PresentationPasses(const shared_ptr<CEffectObject>& Self);

	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedRuntimeProgram (pPreparation에 Desc.pReconstructedRuntimePreparation 전달)
	bool_t Stage_ReconstructedRuntimeEntry(
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation, string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_Presentation
	// pElement의 strElementId 값을 입력으로 사용한다.
	bool_t Should_SubmitPreviewElement(const EFFECT_ELEMENT_DESC* pElement) const;
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Render
	HRESULT Complete_RenderResult(HRESULT hResult, string strFailureContext);
	// 제출 결과와 통계를 성공·생략·실패마다 한 번만 확정한다.
	HRESULT Complete_Submission(HRESULT hResult);
	HRESULT Complete_PresentationResult(HRESULT hResult, string strFailureContext);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Render
	HRESULT Complete_LocalEffectFailure(
		HRESULT hResult, string strFailureContext, const char* pFailureChannel, bool_t bPreserveFailedResult);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_Document
	void Reset_RenderFailureIsolation();
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_Document
	void Bind_ModelCueAnchorProvider();
	bool_t Sample_ModelCueAnchors(
		f32_t fTime, const float4x4_t& Root, unordered_map<string, float4x4_t>& Anchors, string& strError);

	// 자동 재생과 도구 재생이 확정한 초 단위 간격을 같은 객체와 화면 오버레이에 적용한다.
	void Advance_Playback(f32_t fDeltaSeconds);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Reset
	void Update_PresentationOwnerControls();
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::~CEffectObject
	void Release_PresentationOwnerControls();
	uint64_t m_iOwnerControlToken = 0u;
	vector<EFFECT_OWNER_CONTROL_DESC> m_OwnerControls;
	weak_ptr<CCharacter> m_ControlOwner, m_LastControlRecipient;
	bool_t m_bControlOwnerBound = false, m_bControlPreview = true;
	uint32_t m_iControlActionStartTick = 0u;

private:
	unique_ptr<CEffectDocumentRenderer> m_pRenderer;
	CEffectReconstructedRuntimeBoundary m_ReconstructedRuntimeBoundary;
	CEffectPlayback m_Playback;
	optional<EFFECT_EVALUATED_FRAME> m_PresentationFrame;
	shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_FRAME> m_pReconstructedDiagnosticFrame;
	float4x4_t m_RootWorld{};
	RECONSTRUCTED_DIAGNOSTIC_SOLO m_eReconstructedDiagnosticSolo = RECONSTRUCTED_DIAGNOSTIC_SOLO::END;
	bool_t m_bReconstructedDiagnosticActive = false;
	bool_t m_bSourceVisualProgramActive = false;
	bool_t m_bReconstructedSourceRuntimeActive = false;
	bool_t m_bRenderFailureIsolated = false;
	bool_t m_bPresentationFailureIsolated = false;
	PRESENTATION_FAILURE_SCOPE m_ePresentationFailureScope = PRESENTATION_FAILURE_SCOPE::NONE;
	HRESULT m_hRenderFailure = S_OK;
	bool_t m_bPlaying = true;
	bool_t m_bVisible = true;
	bool_t m_bInspectionVisible = true;
	bool_t m_bExplicitRenderSubmission = false;
	bool_t m_bNonBlendModelCuePassPending = false;
	bool_t m_bWorldMarkPassPending = false;
	uint64_t m_iRenderSubmissionSerial = 0u;
	f32_t m_fPlaybackRate = 1.f;
	uint64_t m_iConfiguredLightCount = 0u;
	uint64_t m_iConfiguredScreenPostCount = 0u;
	vector<string> m_SceneColorElementIds;
	shared_ptr<CEffectScreenOverlayPresentation> m_pScreenOverlayPresentation;
	PRESENTATION_SUBMISSION_STATS m_LastPresentationSubmissionStats;
	string m_strStatus;

private:
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Clone
	CEffectObject(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CEffectObject();
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · MainApp.cpp의 CMainApp::Ready_Prototype_For_Static
	static unique_ptr<CEffectObject> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
