#include "Effect_Object.h"
#include "Client_StdDefines.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "EffectFailureDiagnostic.h"
#include "Engine_RenderTypes.h"
#include "Effect_DocumentRenderer.h"
#include "Effect_MaterialTemplate.h"
#include "Effect_LightPresentation.h"
#include "Effect_VisualProgramCorpus.h"
#include "GameInstance.h"
#include "Presentation_Manager.h"
#include "Profiler.h"
#include <cstdio>

NS_BEGIN(Client::EffectObjectDetail)

// 호출 위치 · Collect_ConfiguredPresentation
// Client::Find_DimensionMasterVProgram에 ProfileId를 인자로 전달한다.
bool_t Requires_ParticleSceneColor(const Client::EFFECT_ELEMENT_DESC& Element)
{
	const string& ProfileId = Element.Material.SourceMaterial.strRuntimeShaderProfileId;
	const auto* pNativeV = Client::Find_DimensionMasterVProgram(ProfileId);
	const auto* pNativeALTV = Client::Find_DimensionMasterALTVProgram(ProfileId);
	const auto* pNativeWR = Client::Find_DimensionMasterWRProgram(ProfileId);
	const auto* pNativeWarlord = Client::Find_WarlordNativeProgram(ProfileId);
	const auto* pNativeArtist = Client::Find_ArtistProgram(ProfileId);
	const auto* pNativeLance = Client::Find_LanceMasterVAProgram(ProfileId);

	return (nullptr != pNativeLance && pNativeLance->strRendererShape != "screenPost" &&
			pNativeLance->bNeedsSceneColor && Client::Has_LanceMasterVAMaterialContract(Element)) ||
		   (nullptr != pNativeWarlord && pNativeWarlord->strRendererShape != "screenPost" &&
			pNativeWarlord->bNeedsSceneColor && Client::Has_WarlordNativeMaterialContract(Element)) ||
		   (nullptr != pNativeArtist && pNativeArtist->strRendererShape != "screenPost" &&
			pNativeArtist->bNeedsSceneColor && Client::Has_ArtistMaterialContract(Element)) ||
		   (nullptr != pNativeWR && pNativeWR->bNeedsSceneColor &&
			Client::Has_DimensionMasterWRMaterialContract(Element)) ||
		   (nullptr != pNativeALTV && pNativeALTV->strRendererShape != "screenPost" && pNativeALTV->bNeedsSceneColor &&
			Client::Has_DimensionMasterALTVMaterialContract(Element)) ||
		   Client::Has_EffectCubeSampleSceneContract(Element) ||
		   (nullptr != pNativeV && !pNativeV->bScreenPost && pNativeV->bRequiresSceneColor);
}

// Effect_Object.cpp의 CEffectObject::Stage_Document에서 iLights·iScreenPosts 값을 읽는다.
struct CONFIGURED_PRESENTATION_COUNTS final
{
	uint64_t iLights = 0u;
	uint64_t iScreenPosts = 0u;
	vector<string> SceneColorElementIds;
};

// 대표 호출 위치 · CEffectObject::Stage_Document (반환값을 Counts에 저장)
// Counts.SceneColorElementIds 항목을 정렬해 후속 작업에 넘긴다.
CONFIGURED_PRESENTATION_COUNTS Collect_ConfiguredPresentation(const Client::EFFECT_DOCUMENT_DESC& Document)
{
	CONFIGURED_PRESENTATION_COUNTS Counts;

	// 판단 1. Counts.SceneColorElementIds에 넣을 값은 Document.Elements의 각 항목에서 가져온다.
	for (const Client::EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (!Element.bVisible)
		{
			continue;
		}

		if (Client::EFFECT_ELEMENT_KIND::PARTICLE == Element.eKind && Requires_ParticleSceneColor(Element))
		{
			Counts.SceneColorElementIds.push_back(Element.strElementId);
		}

		if (Client::EFFECT_ELEMENT_KIND::LIGHT == Element.eKind && Element.Detail.Light.bEnabled)
		{
			++Counts.iLights;
		}
		else if (Client::EFFECT_ELEMENT_KIND::SCREEN_POST == Element.eKind && Element.Detail.ScreenPost.bEnabled)
		{
			++Counts.iScreenPosts;
		}
	}

	std::sort(Counts.SceneColorElementIds.begin(), Counts.SceneColorElementIds.end());

	return Counts;
}

// 호출 위치 · CEffectObject::Submit_Presentation
// 로컬 표현 제출 시도 수를 올리고 HRESULT 결과별로 승인·거절 통계를 나눠 기록한다.
void Record_LocalSubmissionResult(PRESENTATION_CHANNEL_SUBMISSION_STATS& Stats, const HRESULT hResult)
{
	++Stats.iAttempted;

	if (S_OK == hResult)
	{
		++Stats.iAccepted;
	}
	else if (S_FALSE == hResult)
	{
		++Stats.iSuppressed;
	}
	else
	{
		++Stats.iFailed;
	}
}

// 호출 위치 · CEffectObject::Submit_Presentation
// iAttempted, iSuppressed, 0u 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool Is_CompleteLocalSubmission(const PRESENTATION_CHANNEL_SUBMISSION_STATS& Stats)
{
	return Stats.iExpected <= Stats.iConfigured && Stats.iAttempted == Stats.iExpected &&
		   Stats.iAccepted + Stats.iSuppressed == Stats.iAttempted && 0u == Stats.iFailed;
}

// 대표 호출 위치 · CEffectObject::Complete_LocalEffectFailure
// HRESULT를 8자리 16진수 문자열로 표시해 실패값을 로그에서 대조할 수 있게 한다.
string Format_Hresult(const HRESULT hResult)
{
	char Buffer[16]{};
	std::snprintf(Buffer, sizeof(Buffer), "0x%08X", static_cast<unsigned int>(hResult));

	return Buffer;
}

// 대표 호출 위치 · CEffectObject::Complete_RenderResult
// Client::Write_EffectFailureDiagnostic에 "V1.object"를 인자로 전달한다.
void Write_V1ObjectFailure(
	const Client::CEffectObject* object,
	const HRESULT result,
	const char* phase,
	const char* scope,
	const string& status) noexcept
{
	try
	{
		const auto program = object->Get_ReconstructedRuntimeProgram();
		Client::Write_EffectFailureDiagnostic(
			"V1.object",
			"object=" + std::to_string(reinterpret_cast<uintptr_t>(object)) +
				" asset=" + (program ? program->strRuntimeCatalogAssetId : string("unavailable")) + " phase=" + phase +
				" scope=" + scope + " hr=" + Format_Hresult(result) + " reason=" + status);
	}
	catch (...)
	{
	}
}

NS_END

NS_BEGIN(Client)

using namespace EffectObjectDetail;

// StagedPlayback의 내용을 m_Playback로 이동해 보관한다. Document.OwnerControls 값을 m_OwnerControls에 대응시켜 기록한다.
bool_t CEffectObject::Stage_Document(const EFFECT_DOCUMENT_DESC& Document, string& strOutError)
{
	CEffectPlayback StagedPlayback;

	if (!StagedPlayback.Stage_Document(Document, strOutError))
	{
		return false;
	}

	if (!m_pRenderer->Stage_Document(Document, strOutError))
	{
		return false;
	}

	m_Playback = std::move(StagedPlayback);
	Bind_ModelCueAnchorProvider();
	m_ReconstructedRuntimeBoundary.Clear();
	m_pReconstructedDiagnosticFrame.reset();
	m_eReconstructedDiagnosticSolo = RECONSTRUCTED_DIAGNOSTIC_SOLO::END;
	m_bReconstructedDiagnosticActive = false;
	m_bSourceVisualProgramActive = false;
	m_bReconstructedSourceRuntimeActive = false;
	m_OwnerControls = Document.OwnerControls;
	CONFIGURED_PRESENTATION_COUNTS Counts = Collect_ConfiguredPresentation(Document);

	m_iConfiguredLightCount = Counts.iLights;
	m_iConfiguredScreenPostCount = Counts.iScreenPosts;
	m_SceneColorElementIds = std::move(Counts.SceneColorElementIds);
	m_LastPresentationSubmissionStats = {};
	m_Playback.Seek(0.f, m_RootWorld);
	Update_PresentationOwnerControls();
	Reset_RenderFailureIsolation();
	m_strStatus = "Effect Document staged.";
	strOutError.clear();

	return true;
}

// StagedPlayback의 내용을 m_Playback로 이동해 보관한다. Document.OwnerControls 값을 m_OwnerControls에 대응시켜 기록한다.
bool_t CEffectObject::Stage_PreparedDocument(
	const EFFECT_DOCUMENT_DESC& Document,
	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPreparedResources,
	string& strOutError)
{
	CEffectPlayback StagedPlayback;
	const shared_ptr<const CEffectPlayback::PREPARED_RESOURCES> pPlaybackResources =
		CEffectDocumentRenderer::Get_PlaybackResources(pPreparedResources);

	if (!StagedPlayback.Stage_PrevalidatedDocument(Document, pPlaybackResources, strOutError))
	{
		return false;
	}

	if (!m_pRenderer->Stage_Prepared(Document, std::move(pPreparedResources), strOutError))
	{
		return false;
	}

	m_Playback = std::move(StagedPlayback);
	Bind_ModelCueAnchorProvider();
	m_ReconstructedRuntimeBoundary.Clear();
	m_pReconstructedDiagnosticFrame.reset();
	m_eReconstructedDiagnosticSolo = RECONSTRUCTED_DIAGNOSTIC_SOLO::END;
	m_bReconstructedDiagnosticActive = false;
	m_bSourceVisualProgramActive = false;
	m_bReconstructedSourceRuntimeActive = false;
	m_OwnerControls = Document.OwnerControls;
	CONFIGURED_PRESENTATION_COUNTS Counts = Collect_ConfiguredPresentation(Document);

	m_iConfiguredLightCount = Counts.iLights;
	m_iConfiguredScreenPostCount = Counts.iScreenPosts;
	m_SceneColorElementIds = std::move(Counts.SceneColorElementIds);
	m_LastPresentationSubmissionStats = {};
	Reset_RenderFailureIsolation();
	m_strStatus = "Prepared Effect Document staged.";
	strOutError.clear();

	return true;
}

// StagedPlayback의 내용을 m_Playback로 이동해 보관한다. Document.OwnerControls 값을 m_OwnerControls에 대응시켜 기록한다.
bool_t CEffectObject::Stage_PrevalidatedVisualProgramDocument(
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPreparedResources,
	string& strOutError)
{
	// 판단 1. pProjection의 멤버 Get_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pProjection || !pProjection->Is_Valid() || nullptr == pPreparedResources)
	{
		strOutError = "Admitted source visual-program object inputs are missing.";
		return false;
	}

	const EFFECT_DOCUMENT_DESC& Document = pProjection->Get_Document();
	const shared_ptr<const CEffectPlayback::PREPARED_RESOURCES> pPlaybackResources =
		CEffectDocumentRenderer::Get_PlaybackResources(pPreparedResources);
	CEffectPlayback StagedPlayback;

	if (!StagedPlayback.Stage_PrevalidatedVisualProgramDocument(pProjection, pPlaybackResources, strOutError))
	{
		return false;
	}

	if (!m_pRenderer->Stage_PrevalidatedVisualProgramDocument(pProjection, std::move(pPreparedResources), strOutError))
	{
		return false;
	}

	const bool_t bSourceVisualProgramActive = StagedPlayback.Is_SourceVisualProgramActive();

	m_Playback = std::move(StagedPlayback);
	Bind_ModelCueAnchorProvider();
	m_ReconstructedRuntimeBoundary.Clear();
	m_pReconstructedDiagnosticFrame.reset();
	m_eReconstructedDiagnosticSolo = RECONSTRUCTED_DIAGNOSTIC_SOLO::END;
	m_bReconstructedDiagnosticActive = false;
	m_bSourceVisualProgramActive = bSourceVisualProgramActive;
	m_bReconstructedSourceRuntimeActive = false;
	m_OwnerControls = Document.OwnerControls;
	CONFIGURED_PRESENTATION_COUNTS Counts = Collect_ConfiguredPresentation(Document);

	m_iConfiguredLightCount = Counts.iLights;
	m_iConfiguredScreenPostCount = Counts.iScreenPosts;
	m_SceneColorElementIds = std::move(Counts.SceneColorElementIds);
	m_LastPresentationSubmissionStats = {};
	Reset_RenderFailureIsolation();
	m_strStatus = "Admitted source visual-program Effect Document staged.";
	strOutError.clear();

	return true;
}

// Desc.RootWorld 값을 m_RootWorld에 대응시켜 기록한다.
bool_t CEffectObject::Stage_ReconstructedRuntimeProgram(const EFFECT_OBJECT_DESC& Desc, string& strOutError)
{
	// 판단 1. Desc.fPlaybackRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == Desc.pReconstructedRuntimePreparation || nullptr != Desc.pDocument ||
		nullptr != Desc.pPreparedResources || nullptr != Desc.pVisualProgramProjection ||
		!std::isfinite(Desc.fPlaybackRate) || Desc.fPlaybackRate <= 0.f || Desc.fPlaybackRate > 16.f)
	{
		strOutError = "Reconstructed Effect inspection descriptor is not exclusive.";
		return false;
	}

	if (!Stage_ReconstructedRuntimeEntry(Desc.pReconstructedRuntimePreparation, strOutError))
	{
		return false;
	}

	m_RootWorld = Desc.RootWorld;
	m_fPlaybackRate = Desc.fPlaybackRate;

	return true;
}

bool_t CEffectObject::Stage_ReconstructedSourceRuntime(
	const EFFECT_DOCUMENT_DESC& Document,
	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPreparedResources,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
	string& strOutError)
{
	// 판단 1. 준비된 자원과 실행 계획을 확인한 뒤 복원형 원본 런타임을 준비한다. 이 단계의 성공은 제품 실행 승인을 뜻하지 않는다.
	if (nullptr == pPreparedResources || nullptr == pPreparation || nullptr == pPreparation->Get_Program() ||
		Document.strEffectAssetId != pPreparation->Get_Program()->strRuntimeCatalogAssetId)
	{
		strOutError = "Reconstructed source runtime object identity is invalid.";
		return false;
	}

	CEffectReconstructedRuntimeBoundary StagedBoundary;

	if (!StagedBoundary.Stage(pPreparation, EFFECT_RECONSTRUCTED_RUNTIME_SEAM::OBJECT, strOutError))
	{
		return false;
	}

	const shared_ptr<const CEffectPlayback::PREPARED_RESOURCES> pPlaybackResources =
		CEffectDocumentRenderer::Get_PlaybackResources(pPreparedResources);
	CEffectPlayback StagedPlayback;

	if (!StagedPlayback.Stage_ReconstructedSourceRuntime(Document, pPlaybackResources, pPreparation, strOutError))
	{
		return false;
	}

	if (!m_pRenderer
			 ->Stage_ReconstructedSourceRuntime(Document, std::move(pPreparedResources), pPreparation, strOutError))
	{
		return false;
	}

	if (StagedPlayback.Get_ReconstructedRuntimePreparation().get() != pPreparation.get() ||
		m_pRenderer->Get_ReconstructedRuntimePreparation().get() != pPreparation.get())
	{
		strOutError = "Reconstructed source runtime seam identity diverged.";
		return false;
	}

	m_Playback = std::move(StagedPlayback);
	Bind_ModelCueAnchorProvider();
	m_ReconstructedRuntimeBoundary = std::move(StagedBoundary);
	m_pReconstructedDiagnosticFrame.reset();
	m_eReconstructedDiagnosticSolo = RECONSTRUCTED_DIAGNOSTIC_SOLO::END;
	m_bReconstructedDiagnosticActive = false;
	m_bSourceVisualProgramActive = true;
	m_bReconstructedSourceRuntimeActive = true;
	m_OwnerControls = Document.OwnerControls;
	CONFIGURED_PRESENTATION_COUNTS Counts = Collect_ConfiguredPresentation(Document);

	m_iConfiguredLightCount = Counts.iLights;
	m_iConfiguredScreenPostCount = Counts.iScreenPosts;
	m_SceneColorElementIds = std::move(Counts.SceneColorElementIds);
	m_LastPresentationSubmissionStats = {};
	m_bVisible = true;
	m_Playback.Seek(0.f, m_RootWorld);
	Update_PresentationOwnerControls();
	Reset_RenderFailureIsolation();
	m_strStatus = "Artist F core renderer preview staged; Product remains blocked.";
	strOutError.clear();

	return true;
}

// StagedPlayback의 내용을 m_Playback로 이동해 보관한다. 입력 pPreparation와 EFFECT_RECONSTRUCTED_RUNTIME_SEAM::OBJECT, strOutError를 StagedBoundary.Stage에 전달한다.
bool_t CEffectObject::Stage_ReconstructedRuntimeEntry(
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation, string& strOutError)
{
	CEffectReconstructedRuntimeBoundary StagedBoundary;

	if (!StagedBoundary.Stage(pPreparation, EFFECT_RECONSTRUCTED_RUNTIME_SEAM::OBJECT, strOutError))
	{
		return false;
	}

	CEffectPlayback StagedPlayback;

	if (!StagedPlayback.Stage_ReconstructedRuntimeProgram(pPreparation, strOutError))
	{
		return false;
	}

	// 판단 1. 객체 단계의 실행 허가와 재생기 준비가 끝난 뒤 렌더러도 같은 프로그램을 받을 수 있어야 한다. 모두 성공한 경우에만 새 재생 상태를 보관한다.
	if (!m_pRenderer->Stage_ReconstructedRuntimeProgram(pPreparation, strOutError))
	{
		return false;
	}

	m_Playback = std::move(StagedPlayback);
	Bind_ModelCueAnchorProvider();
	m_ReconstructedRuntimeBoundary = std::move(StagedBoundary);
	m_pReconstructedDiagnosticFrame.reset();
	m_eReconstructedDiagnosticSolo = RECONSTRUCTED_DIAGNOSTIC_SOLO::END;
	m_bReconstructedDiagnosticActive = false;
	m_bSourceVisualProgramActive = false;
	m_bReconstructedSourceRuntimeActive = false;
	m_iConfiguredLightCount = 0u;
	m_iConfiguredScreenPostCount = 0u;
	m_SceneColorElementIds.clear();
	m_LastPresentationSubmissionStats = {};
	m_bPlaying = false;
	m_bVisible = false;
	Reset_RenderFailureIsolation();
	m_strStatus = "Reconstructed Effect program prepared; Product execution remains blocked.";
	strOutError.clear();

	return true;
}

// StagedPlayback의 내용을 m_Playback로 이동해 보관한다. Counts.iLights 값을 m_iConfiguredLightCount에 대응시켜 기록한다.
bool_t CEffectObject::Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPreparedResources,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
	string& strOutError)
{
	// 판단 1. pProjection의 멤버 Get_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pProjection || !pProjection->Is_Valid() ||
		pProjection->Get_ProjectionKind() != EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
		nullptr == pPreparedResources || nullptr == pPreparation || nullptr == pPreparation->Get_Program() ||
		pProjection->Get_EffectAssetId() != pPreparation->Get_Program()->strRuntimeCatalogAssetId)
	{
		strOutError = "Reconstructed source runtime visual adapter object identity is invalid.";
		return false;
	}

	CEffectReconstructedRuntimeBoundary StagedBoundary;

	if (!StagedBoundary.Stage(pPreparation, EFFECT_RECONSTRUCTED_RUNTIME_SEAM::OBJECT, strOutError))
	{
		return false;
	}

	const shared_ptr<const CEffectPlayback::PREPARED_RESOURCES> pPlaybackResources =
		CEffectDocumentRenderer::Get_PlaybackResources(pPreparedResources);
	CEffectPlayback StagedPlayback;

	if (!StagedPlayback.Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
			pProjection,
			pPlaybackResources,
			pPreparation,
			strOutError) ||
		StagedPlayback.Get_ReconstructedRuntimePreparation().get() != pPreparation.get() ||
		StagedPlayback.Get_SourceVisualProgramProjection().get() != pProjection.get())
	{
		if (strOutError.empty())
		{
			strOutError = "Reconstructed source runtime visual adapter playback seam diverged.";
		}

		return false;
	}

	if (!m_pRenderer->Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
			pProjection,
			std::move(pPreparedResources),
			pPreparation,
			strOutError))
	{
		return false;
	}

	m_Playback = std::move(StagedPlayback);
	Bind_ModelCueAnchorProvider();
	m_ReconstructedRuntimeBoundary = std::move(StagedBoundary);
	m_pReconstructedDiagnosticFrame.reset();
	m_eReconstructedDiagnosticSolo = RECONSTRUCTED_DIAGNOSTIC_SOLO::END;
	m_bReconstructedDiagnosticActive = false;
	m_bSourceVisualProgramActive = true;
	m_bReconstructedSourceRuntimeActive = true;
	m_OwnerControls = pProjection->Get_Document().OwnerControls;
	CONFIGURED_PRESENTATION_COUNTS Counts = Collect_ConfiguredPresentation(pProjection->Get_Document());

	m_iConfiguredLightCount = Counts.iLights;
	m_iConfiguredScreenPostCount = Counts.iScreenPosts;
	m_SceneColorElementIds = std::move(Counts.SceneColorElementIds);
	m_LastPresentationSubmissionStats = {};
	m_bVisible = true;
	m_Playback.Seek(0.f, m_RootWorld);
	Update_PresentationOwnerControls();
	Reset_RenderFailureIsolation();
	m_strStatus = "Reconstructed source runtime staged with immutable visual adapter.";
	strOutError.clear();

	return true;
}

// 직접 호출 · CEffectAuthoringSequencer::Stage_Row(EffectAuthoringSequencer.cpp)
// value, error를 m_pRenderer->Set_BloomIntensity에 넘긴다.
bool_t CEffectObject::Set_BloomIntensity(const f32_t value, string& error)
{
	// 판단 1. m_pRenderer의 멤버 Set_BloomIntensity에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pRenderer)
	{
		error = "Effect renderer is unavailable.";
		return false;
	}

	return m_pRenderer->Set_BloomIntensity(value, error);
}

// m_pRenderer 조건을 만족하는 경우 m_pRenderer->Get_BloomIntensity()를 반환한다. 그 밖에는 1.3f를 반환한다.
f32_t CEffectObject::Get_BloomIntensity() const
{
	return m_pRenderer ? m_pRenderer->Get_BloomIntensity() : 1.3f;
}

// 진단 프레임과 선택한 단독 표시 종류에 맞는 복원형 표현을 준비한다. 제품 실행 상태와 구분해 진단 상태를 기록한다.
bool_t CEffectObject::Stage_ReconstructedDiagnostic(
	shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_FRAME> pFrame,
	const RECONSTRUCTED_DIAGNOSTIC_SOLO eSolo,
	string& strOutError)
{
	// 판단 1. pFrame의 멤버 Get_Preparation에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pFrame ||
		(RECONSTRUCTED_DIAGNOSTIC_SOLO::MESH != eSolo && RECONSTRUCTED_DIAGNOSTIC_SOLO::SPRITE != eSolo))
	{
		strOutError = "Reconstructed diagnostic requires a frame and one valid solo kind.";
		return false;
	}

	const shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARATION> pSelectedPreparation =
		pFrame->Get_Preparation();
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pRuntimePreparation =
		nullptr == pSelectedPreparation ? nullptr : pSelectedPreparation->Get_RuntimePreparation();

	if (nullptr == pSelectedPreparation || nullptr == pRuntimePreparation ||
		pSelectedPreparation->Get_CatalogEntry().get() != pRuntimePreparation->Get_CatalogEntry().get() ||
		pSelectedPreparation->Get_Program().get() != pRuntimePreparation->Get_Program().get() ||
		pSelectedPreparation->Get_RenderResourceAuthority().get() !=
			pRuntimePreparation->Get_RenderResourceAuthority().get())
	{
		strOutError = "Reconstructed diagnostic frame/runtime preparation identity mismatch.";
		return false;
	}

	CEffectReconstructedRuntimeBoundary StagedBoundary;

	if (!StagedBoundary.Stage(pRuntimePreparation, EFFECT_RECONSTRUCTED_RUNTIME_SEAM::OBJECT, strOutError))
	{
		return false;
	}

	CEffectPlayback StagedPlayback;

	if (!StagedPlayback.Stage_ReconstructedRuntimeProgram(pRuntimePreparation, strOutError))
	{
		return false;
	}

	if (StagedPlayback.Get_ReconstructedRuntimePreparation().get() != pRuntimePreparation.get())
	{
		strOutError = "Reconstructed diagnostic playback preparation identity mismatch.";
		return false;
	}

	if (!m_pRenderer->Stage_ReconstructedDiagnostic(pFrame, strOutError))
	{
		return false;
	}

	if (m_pRenderer->Get_ReconstructedRuntimePreparation().get() != pRuntimePreparation.get())
	{
		strOutError = "Reconstructed diagnostic renderer preparation identity mismatch.";
		return false;
	}

	m_Playback = std::move(StagedPlayback);
	Bind_ModelCueAnchorProvider();
	m_ReconstructedRuntimeBoundary = std::move(StagedBoundary);
	m_pReconstructedDiagnosticFrame = std::move(pFrame);
	m_eReconstructedDiagnosticSolo = eSolo;
	m_bReconstructedDiagnosticActive = true;
	m_bSourceVisualProgramActive = false;
	m_bReconstructedSourceRuntimeActive = false;
	m_iConfiguredLightCount = 0u;
	m_iConfiguredScreenPostCount = 0u;
	m_SceneColorElementIds.clear();
	m_LastPresentationSubmissionStats = {};
	m_bPlaying = false;
	m_bVisible = true;
	Reset_RenderFailureIsolation();
	m_strStatus = "Reconstructed selected diagnostic staged; Product execution remains blocked.";
	strOutError.clear();

	return true;
}

// 진단 모드가 활성이고 허용된 단독 보기일 때만 표시 종류를 바꾼다. 변경 결과는 진단 상태 문구에 기록한다.
void CEffectObject::Set_ReconstructedDiagnosticSolo(const RECONSTRUCTED_DIAGNOSTIC_SOLO eSolo)
{
	if (!m_bReconstructedDiagnosticActive ||
		(RECONSTRUCTED_DIAGNOSTIC_SOLO::MESH != eSolo && RECONSTRUCTED_DIAGNOSTIC_SOLO::SPRITE != eSolo))
	{
		return;
	}

	m_eReconstructedDiagnosticSolo = eSolo;
	m_strStatus = RECONSTRUCTED_DIAGNOSTIC_SOLO::MESH == eSolo
					  ? "Reconstructed Mesh diagnostic solo active; Product execution remains blocked."
					  : "Reconstructed Sprite diagnostic solo active; Product execution remains blocked.";
}

// 직접 호출 · CEffectPresentationService::Spawn_Immediate(Effect_Presentation.cpp)
// m_pScreenOverlayPresentation에 보관한 참조를 해제한다. 입력 elementId와 status를 m_pRenderer->Select_OccurrenceElement에 전달한다.
bool_t CEffectObject::Select_OccurrenceElement(const string_view elementId, string& status)
{
	if (!m_pRenderer || !m_pRenderer->Select_OccurrenceElement(elementId, status))
	{
		return false;
	}

	// Asset-level overlay bindings belong to whole-effect playback, not an element.
	if (m_pScreenOverlayPresentation)
	{
		m_pScreenOverlayPresentation->Cancel();
	}

	m_pScreenOverlayPresentation.reset();

	return true;
}

// std::move(elementIds), error를 m_pRenderer->Set_SubmissionElementSet에 넘긴다.
bool_t CEffectObject::Set_SubmissionElementSet(vector<string> elementIds, string& error)
{
	// 판단 1. m_pRenderer의 멤버 Set_SubmissionElementSet에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (m_bReconstructedDiagnosticActive || !m_pRenderer)
	{
		error = "Element visibility requires a staged document.";
		return false;
	}

	return m_pRenderer->Set_SubmissionElementSet(std::move(elementIds), error);
}

// 입력 Isolation와 strOutError를 m_pRenderer->Set_PreviewSubmissionIsolation에 전달한다.
bool_t CEffectObject::Set_PreviewSubmissionIsolation(
	const EFFECT_PREVIEW_SUBMISSION_ISOLATION& Isolation, string& strOutError)
{
	// 판단 1. m_pRenderer의 멤버 Set_PreviewSubmissionIsolation에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if ((!m_bReconstructedSourceRuntimeActive && !m_bSourceVisualProgramActive) || m_bReconstructedDiagnosticActive ||
		nullptr == m_pRenderer)
	{
		strOutError = "Preview submission isolation requires an active admitted source visual program.";
		return false;
	}

	if (!m_pRenderer->Set_PreviewSubmissionIsolation(Isolation, strOutError))
	{
		return false;
	}

	m_strStatus = m_pRenderer->Get_Status();

	return true;
}

// 선택한 요소 ID로 미리보기 격리 요청을 구성해 공통 제출 격리 경로에 전달한다.
bool_t CEffectObject::Set_PreviewElementIsolation(vector<string> ElementIds, string& strOutError)
{
	EFFECT_PREVIEW_SUBMISSION_ISOLATION Isolation;
	Isolation.eKind = EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::ELEMENT_SET;
	Isolation.ElementIds = std::move(ElementIds);

	return Set_PreviewSubmissionIsolation(Isolation, strOutError);
}

// 시험용 요소 격리를 렌더러에 적용한다. 복원형 진단이 활성인 경우 또는 렌더러가 준비되지 않은 경우에는 거부한다.
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
bool_t CEffectObject::Set_TestPreviewElementIsolation(vector<string> ElementIds, string& strOutError)
{
	// 판단 1. m_pRenderer의 멤버 Set_PreviewSubmissionIsolation에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (m_bReconstructedDiagnosticActive || nullptr == m_pRenderer)
	{
		strOutError = "Test preview Element isolation requires a staged ordinary document.";
		return false;
	}

	EFFECT_PREVIEW_SUBMISSION_ISOLATION Isolation;
	Isolation.eKind = EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::ELEMENT_SET;
	Isolation.ElementIds = std::move(ElementIds);

	if (!m_pRenderer->Set_PreviewSubmissionIsolation(Isolation, strOutError))
	{
		return false;
	}

	m_strStatus = m_pRenderer->Get_Status();

	return true;
}
#endif

// Layer.cpp의 CLayer::Update가 일반 갱신에 등록된 객체에 가상 호출한다. fTimeDelta는 이번 프레임의 경과 시간(초)이다.
void CEffectObject::Update(const f32_t fTimeDelta)
{
	// CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Occurrence.Update");
	if (m_bRenderFailureIsolated)
	{
		return;
	}

	// 판단 1. 복원 진단 미리보기와 제품 재생은 시간의 소유자가 다르다. 각각의 실행 상태를 먼저 구분해 같은 프레임에 제품 시간을 또 진행하지 않게 한다.
	if (m_bReconstructedDiagnosticActive)
	{
		return;
	}

	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_ReconstructedRuntimeBoundary.Admit_Execution(GateStatus))
	{
		m_strStatus = std::move(GateStatus);
		return;
	}

	if (m_bPlaying)
	{
		const f32_t fCommittedDelta = (std::max)(0.f, fTimeDelta) * m_fPlaybackRate;

		Advance_Playback(fCommittedDelta);
	}
}

// 카메라 평가 뒤 따로 제출하는 배치는 여기서 제외한다. 두 곳에서 같은 객체를 넣으면 패스도 두 번 실행된다.
void CEffectObject::Update_Late(const f32_t fTimeDelta)
{
	UNREFERENCED_PARAMETER(fTimeDelta);

	if (m_bExplicitRenderSubmission)
	{
		return;
	}

	(void)Submit_RenderGroups();
}

void CEffectObject::Use_ExplicitRenderSubmission()
{
	m_bExplicitRenderSubmission = true;
}

// 명시적 제출과 Layer의 일반 제출이 이 함수를 공유한다. 한 번 제출한 프레임을 여러 패스에서 읽을 수 있다.
HRESULT CEffectObject::Submit_RenderGroups()
{
	Update_PresentationOwnerControls();
	// CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Occurrence.LateUpdate");
	m_bNonBlendModelCuePassPending = false;
	m_bWorldMarkPassPending = false;
	++m_iRenderSubmissionSerial;

	if (0u == m_iRenderSubmissionSerial)
	{
		++m_iRenderSubmissionSerial;
	}

	if (m_bRenderFailureIsolated)
	{
		return m_hRenderFailure;
	}

	if (!m_bInspectionVisible)
	{
		return S_FALSE;
	}

	// 판단 1. 복원 진단은 화면 합성·그림자 없이 BLEND 한 번만 필요하다.
	if (m_bReconstructedDiagnosticActive)
	{
		if (!m_bVisible)
		{
			return S_FALSE;
		}

		const shared_ptr<CEffectObject> Self = static_pointer_cast<CEffectObject>(shared_from_this());
		CGameInstance::Get().Add_RenderObject(RENDERGROUP::BLEND, static_pointer_cast<CGameObject>(Self));
		return S_OK;
	}

	// 판단 2. 일반 문서는 실행 허용 여부를 확인한 뒤 표시 가능한 객체만 등록한다.
	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_ReconstructedRuntimeBoundary.Admit_Execution(GateStatus))
	{
		m_strStatus = std::move(GateStatus);
		return E_FAIL;
	}

	if (!m_bVisible)
	{
		return S_FALSE;
	}

	const shared_ptr<CEffectObject> Self = static_pointer_cast<CEffectObject>(shared_from_this());

	return Submit_PresentationPasses(Self);
}

// 제공자 등록에 실패하면 렌더 큐에도 넣지 않는다. 장면 색상 복사는 실제 합성 직전에 하므로 여기서 중복 요청하지 않는다.
HRESULT CEffectObject::Submit_PresentationPasses(const shared_ptr<CEffectObject>& Self)
{
	const HRESULT hProviderResult =
		CPresentation_Manager::Get().Add_FrameProvider(static_pointer_cast<IPresentationProvider>(Self));

	if (FAILED(hProviderResult))
	{
		m_strStatus = "Effect presentation provider budget exceeded.";
		return hProviderResult;
	}

	// 배경이 있는 프레임에만 맵과 하늘을 교체한다.
	if (m_pRenderer->Has_ActiveSceneBackdrop(Get_PresentationFrame()))
	{
		CGameInstance::Get().Request_SceneEnvironmentReplacement();
	}

	// 그림자와 표면은 같은 포즈를 쓴다. 패스마다 재생 시각을 다시 진행하지 않는다.
	if (m_pRenderer->Has_ShadowModelCues(Get_PresentationFrame()))
	{
		CGameInstance::Get().Add_RenderObject(RENDERGROUP::SHADOW, static_pointer_cast<CGameObject>(Self));
	}

	if (m_pRenderer->Has_NonBlendModelCues())
	{
		// 불투명 모델은 조명 계산 전에 필요하다. Render의 첫 호출에서 이 표시를 한 번만 소비한다.
		m_bNonBlendModelCuePassPending = true;
		CGameInstance::Get().Add_RenderObject(RENDERGROUP::NONBLEND, static_pointer_cast<CGameObject>(Self));
	}

	if (m_pRenderer->Has_WorldMarkElements())
	{
		// 바닥 흔적은 불투명 조명 뒤, 일반 반투명 이펙트 앞에서 합성한다.
		m_bWorldMarkPassPending = true;
		CGameInstance::Get().Add_RenderObject(RENDERGROUP::NONLIGHT, static_pointer_cast<CGameObject>(Self));
	}

	CGameInstance::Get().Add_RenderObject(RENDERGROUP::BLEND, static_pointer_cast<CGameObject>(Self));

	return S_OK;
}

// GameObject.cpp의 CGameObject::Render_Group이 이 객체의 Render를 가상 호출해 현재 그룹의 그리기를 수행한다.
HRESULT CEffectObject::Render()
{
	// CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Occurrence.Render");
	// 판단 1. 한 객체가 불투명 모델 큐·바닥 흔적·일반 시각 효과로 여러 번 제출될 수 있다. 대기 중인 패스를 먼저 식별해 같은 프레임에 다른 종류의 그리기를 반복하지 않는다.
	if (m_bNonBlendModelCuePassPending)
	{
		m_bNonBlendModelCuePassPending = false;
		return Render_NonBlendModelCues();
	}

	if (m_bWorldMarkPassPending)
	{
		m_bWorldMarkPassPending = false;
		return Render_WorldMarks();
	}

	if (m_bRenderFailureIsolated || !m_bInspectionVisible)
	{
		return S_FALSE;
	}

	if (m_bReconstructedDiagnosticActive)
	{
		if (!m_bVisible)
		{
			return S_FALSE;
		}

		const HRESULT Result = m_pRenderer->Render_ReconstructedDiagnostic(m_RootWorld, m_eReconstructedDiagnosticSolo);

		m_strStatus = m_pRenderer->Get_Status();
		return Complete_RenderResult(Result, m_strStatus);
	}

	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_ReconstructedRuntimeBoundary.Admit_Render(GateStatus))
	{
		m_strStatus = std::move(GateStatus);
		return Complete_LocalEffectFailure(E_FAIL, m_strStatus, "render", false);
	}

	if (!m_bVisible)
	{
		return S_FALSE;
	}

	const HRESULT Result = m_pRenderer->Render(Get_PresentationFrame(), m_iRenderSubmissionSerial);

	m_strStatus = m_pRenderer->Get_Status();

	return Complete_RenderResult(Result, m_strStatus);
}

// Renderer.cpp의 CRenderer::Render_Shadow가 그림자 그룹에 제출된 객체에 가상 호출한다. 실패하면 현재 그림자 패스도 실패한다.
HRESULT CEffectObject::Render_Shadow()
{
	if (m_bRenderFailureIsolated || m_bReconstructedDiagnosticActive || !m_bVisible || !m_bInspectionVisible)
	{
		return S_FALSE;
	}

	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_ReconstructedRuntimeBoundary.Admit_Render(GateStatus))
	{
		m_strStatus = std::move(GateStatus);
		return Complete_LocalEffectFailure(E_FAIL, m_strStatus, "shadow", false);
	}

	const HRESULT Result = m_pRenderer->Render_ShadowModelCues(Get_PresentationFrame());

	m_strStatus = m_pRenderer->Get_Status();

	return Complete_RenderResult(Result, m_strStatus);
}

// m_bRenderFailureIsolated 조건이 켜진 경우 또는 m_bInspectionVisible 조건이 꺼진 경우 S_FALSE를 반환한다. m_pRenderer가 관리하는 상태의 표시를 Render_NonBlendModelCues에 맡긴다.
HRESULT CEffectObject::Render_NonBlendModelCues()
{
	// 판단 1. 검사 표시가 꺼졌거나 그리기 오류가 격리된 객체는 불투명 모델 큐도 생략한다. 조건을 통과한 제품 객체만 해당 프레임 패스로 보낸다.
	if (m_bRenderFailureIsolated || !m_bInspectionVisible)
	{
		return S_FALSE;
	}

	if (m_bReconstructedDiagnosticActive || !m_bVisible)
	{
		return S_FALSE;
	}

	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_ReconstructedRuntimeBoundary.Admit_Render(GateStatus))
	{
		m_strStatus = std::move(GateStatus);
		return Complete_LocalEffectFailure(E_FAIL, m_strStatus, "render", false);
	}

	const HRESULT Result = m_pRenderer->Render_NonBlendModelCues(Get_PresentationFrame());

	m_strStatus = m_pRenderer->Get_Status();

	return Complete_RenderResult(Result, m_strStatus);
}

// m_bRenderFailureIsolated 조건이 켜진 경우 또는 m_bInspectionVisible 조건이 꺼진 경우 S_FALSE를 반환한다. m_pRenderer->Render_WorldMarks에 m_iRenderSubmissionSerial를 인자로 전달한다.
HRESULT CEffectObject::Render_WorldMarks()
{
	if (m_bRenderFailureIsolated || !m_bInspectionVisible)
	{
		return S_FALSE;
	}

	// 판단 1. 진단용 미리보기와 숨겨진 객체는 바닥 흔적을 월드 패스에 남기지 않는다. 제품 표시가 가능한 경우에만 준비된 흔적을 그린다.
	if (m_bReconstructedDiagnosticActive || !m_bVisible)
	{
		return S_FALSE;
	}

	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_ReconstructedRuntimeBoundary.Admit_Render(GateStatus))
	{
		m_strStatus = std::move(GateStatus);
		return Complete_LocalEffectFailure(E_FAIL, m_strStatus, "render", false);
	}

	const HRESULT Result = m_pRenderer->Render_WorldMarks(Get_PresentationFrame(), m_iRenderSubmissionSerial);

	m_strStatus = m_pRenderer->Get_Status();

	return Complete_RenderResult(Result, m_strStatus);
}

// 새 제출을 시작할 때 직전 실패의 범위와 격리 상태를 초기화하고 이번에 준비한 오버레이 수를 기록한다.
// 가상 호출 경로 · CEffectObject::Begin_PresentationSubmission(Effect_Object.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
void CEffectObject::Begin_PresentationSubmission()
{
	m_bPresentationFailureIsolated = false;
	m_ePresentationFailureScope = PRESENTATION_FAILURE_SCOPE::NONE;
	m_LastPresentationSubmissionStats = {};
	m_LastPresentationSubmissionStats.Lights.iConfigured = m_iConfiguredLightCount;
	m_LastPresentationSubmissionStats.ScreenPosts.iConfigured = m_iConfiguredScreenPostCount;

	// 판단 1. m_pScreenOverlayPresentation의 참조를 얻은 경우에만 멤버 Begin_PresentationSubmission에 접근한다.
	if (nullptr != m_pScreenOverlayPresentation)
	{
		m_pScreenOverlayPresentation->Begin_PresentationSubmission();
		m_LastPresentationSubmissionStats.ScreenOverlays.iConfigured =
			m_pScreenOverlayPresentation->Get_PreparedOverlayCount();
	}
}

HRESULT CEffectObject::Complete_Submission(const HRESULT hResult)
{
	m_LastPresentationSubmissionStats.bCompleted = true;
	m_LastPresentationSubmissionStats.bCommitted = false;

	if (FAILED(hResult))
	{
		++m_LastPresentationSubmissionStats.iProviderFailures;
		return Complete_PresentationResult(hResult, m_strStatus);
	}

	return hResult;
}

// 현재 이펙트의 표현을 제출하고 완료 시 HRESULT와 제출 통계를 함께 확정한다.
// 가상 호출 경로 · CEffectObject::Submit_Presentation(Effect_Object.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
HRESULT CEffectObject::Submit_Presentation()
{

	if (m_bReconstructedDiagnosticActive)
	{
		return Complete_Submission(S_OK);
	}

	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_ReconstructedRuntimeBoundary.Admit_Submit(GateStatus))
	{
		m_ePresentationFailureScope = PRESENTATION_FAILURE_SCOPE::LOCAL_PROVIDER_CONTRACT;
		m_strStatus = std::move(GateStatus);
		return Complete_Submission(E_FAIL);
	}

	if (!m_bVisible || !m_bInspectionVisible)
	{
		return Complete_Submission(S_OK);
	}

	const EFFECT_EVALUATED_FRAME& Frame = Get_PresentationFrame();
	uint64_t iVisibleLightCount = 0u;
	uint64_t iVisibleScreenPostCount = 0u;

	for (const auto& Light : Frame.Lights)
	{
		if (Should_SubmitPreviewElement(Light.pElement))
		{
			++iVisibleLightCount;
		}
	}

	for (const auto& Post : Frame.ScreenPosts)
	{
		if (Should_SubmitPreviewElement(Post.pElement))
		{
			++iVisibleScreenPostCount;
		}
	}

	m_LastPresentationSubmissionStats.Lights.iExpected = iVisibleLightCount;
	m_LastPresentationSubmissionStats.ScreenPosts.iExpected = iVisibleScreenPostCount;
	CPresentation_Manager& Presentation = CPresentation_Manager::Get();

	const bool_t bElementSetIsolation =
		nullptr != m_pRenderer &&
		m_pRenderer->Get_PreviewSubmissionIsolation().eKind == EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::ELEMENT_SET;

	Presentation.Register_ProviderSubmissionExpectation(
		!bElementSetIsolation ? m_iConfiguredLightCount : iVisibleLightCount,
		iVisibleLightCount,
		!bElementSetIsolation ? m_iConfiguredScreenPostCount : iVisibleScreenPostCount,
		iVisibleScreenPostCount);
	bool_t bSuppressed = false;

	for (const EFFECT_EVALUATED_LIGHT& Evaluated : Frame.Lights)
	{
		if (!Should_SubmitPreviewElement(Evaluated.pElement))
		{
			continue;
		}

		LIGHT_DESC Light{};

		// 판단 1. Presentation.Add_TransientLight도 Light를 사용하므로 먼저 Try_BuildEffectLightDesc의 결과를 확인한다. 이 경우에는
		// Complete_Submission(E_INVALIDARG)를 반환한다.
		if (!Try_BuildEffectLightDesc(Evaluated, Light))
		{
			Record_LocalSubmissionResult(m_LastPresentationSubmissionStats.Lights, E_INVALIDARG);
			Presentation.Record_TransientLightValidationFailure();
			m_ePresentationFailureScope = PRESENTATION_FAILURE_SCOPE::LOCAL_PROVIDER_CONTRACT;
			m_strStatus = "Effect light presentation validation failed.";
			return Complete_Submission(E_INVALIDARG);
		}

		const HRESULT hResult = Presentation.Add_TransientLight(Light);

		Record_LocalSubmissionResult(m_LastPresentationSubmissionStats.Lights, hResult);

		if (FAILED(hResult))
		{
			m_ePresentationFailureScope = Presentation.Get_LastFailureScope();
			m_strStatus = "Effect light presentation submission failed.";
			return Complete_Submission(hResult);
		}

		bSuppressed = bSuppressed || S_FALSE == hResult;
	}

	for (const EFFECT_EVALUATED_SCREEN_POST& Evaluated : Frame.ScreenPosts)
	{
		if (!Should_SubmitPreviewElement(Evaluated.pElement))
		{
			continue;
		}

		PRESENTATION_SCREEN_POST_DESC Post;
		const HRESULT hNative = m_pRenderer->Build_NativeScreenPost(Frame, Evaluated, Post.pMaterial, m_strStatus);

		if (FAILED(hNative))
		{
			Record_LocalSubmissionResult(m_LastPresentationSubmissionStats.ScreenPosts, hNative);
			Presentation.Record_ScreenPostValidationFailure();
			m_ePresentationFailureScope = PRESENTATION_FAILURE_SCOPE::LOCAL_PROVIDER_CONTRACT;
			return Complete_Submission(hNative);
		}

		if (hNative == S_OK)
		{
			Post.eProfile = PRESENTATION_SCREEN_POST_PROFILE::PREPARED_MATERIAL;
		}
		else
		{
			switch (Evaluated.eProfile)
			{
			case EFFECT_SCREEN_POST_PROFILE::RGB_NOISE_RECONSTRUCTED_V1:
				Post.eProfile = PRESENTATION_SCREEN_POST_PROFILE::RGB_NOISE_RECONSTRUCTED;
				break;
			case EFFECT_SCREEN_POST_PROFILE::ZOOM_BLUR_RECONSTRUCTED_V1:
				Post.eProfile = PRESENTATION_SCREEN_POST_PROFILE::ZOOM_BLUR_RECONSTRUCTED;
				break;
			case EFFECT_SCREEN_POST_PROFILE::CHROMATIC_ABERRATION_RECONSTRUCTED_V1:
				Post.eProfile = PRESENTATION_SCREEN_POST_PROFILE::CHROMATIC_ABERRATION_RECONSTRUCTED;
				break;
			case EFFECT_SCREEN_POST_PROFILE::FILM_NOISE_RECONSTRUCTED_V1:
				Post.eProfile = PRESENTATION_SCREEN_POST_PROFILE::FILM_NOISE_RECONSTRUCTED;
				break;
			default:
				Record_LocalSubmissionResult(m_LastPresentationSubmissionStats.ScreenPosts, E_INVALIDARG);
				Presentation.Record_ScreenPostValidationFailure();
				m_ePresentationFailureScope = PRESENTATION_FAILURE_SCOPE::LOCAL_PROVIDER_CONTRACT;
				m_strStatus = "Effect screen-post profile validation failed.";
				return Complete_Submission(E_INVALIDARG);
			}
		}

		Post.iSourceOrder = Evaluated.iSourceOrder;
		Post.iRandomSeed = Evaluated.iRandomSeed;
		Post.fSampleTimeSeconds = Evaluated.fSampleTimeSeconds;
		Post.fIntensity = Evaluated.fIntensity;
		Post.fSecondaryIntensity = Evaluated.fSecondaryIntensity;
		Post.fFrequency = Evaluated.fFrequency;
		Post.vTint = Evaluated.vTint;

		const HRESULT hResult = Presentation.Add_ScreenPost(Post);

		Record_LocalSubmissionResult(m_LastPresentationSubmissionStats.ScreenPosts, hResult);

		if (FAILED(hResult))
		{
			m_ePresentationFailureScope = Presentation.Get_LastFailureScope();
			m_strStatus = "Effect screen-post presentation submission failed.";
			return Complete_Submission(hResult);
		}

		bSuppressed = bSuppressed || S_FALSE == hResult;
	}

	// 판단 2. m_pScreenOverlayPresentation의 참조를 얻은 경우에만 멤버 Get_ActiveOverlayCount에 접근한다.
	if (nullptr != m_pScreenOverlayPresentation)
	{
		PRESENTATION_CHANNEL_SUBMISSION_STATS& OverlayStats = m_LastPresentationSubmissionStats.ScreenOverlays;
		OverlayStats.iExpected = m_pScreenOverlayPresentation->Get_ActiveOverlayCount();
		OverlayStats.iAttempted = OverlayStats.iExpected;
		m_pScreenOverlayPresentation->Set_BloomIntensity(Get_BloomIntensity());

		const HRESULT hOverlayResult = m_pScreenOverlayPresentation->Submit_Presentation();

		if (FAILED(hOverlayResult))
		{
			OverlayStats.iFailed = OverlayStats.iExpected;
			m_ePresentationFailureScope = m_pScreenOverlayPresentation->Get_PresentationFailureScope();
			m_strStatus = "Effect screen-overlay presentation submission failed.";
			return Complete_Submission(hOverlayResult);
		}

		if (S_FALSE == hOverlayResult)
		{
			OverlayStats.iSuppressed = OverlayStats.iExpected;
		}
		else
		{
			OverlayStats.iAccepted = OverlayStats.iExpected;
		}

		bSuppressed = bSuppressed || S_FALSE == hOverlayResult;
	}

	if (!Is_CompleteLocalSubmission(m_LastPresentationSubmissionStats.Lights) ||
		!Is_CompleteLocalSubmission(m_LastPresentationSubmissionStats.ScreenPosts) ||
		!Is_CompleteLocalSubmission(m_LastPresentationSubmissionStats.ScreenOverlays))
	{
		m_ePresentationFailureScope = PRESENTATION_FAILURE_SCOPE::LOCAL_PROVIDER_CONTRACT;
		m_strStatus = "Effect typed presentation denominator mismatch.";
		return Complete_Submission(E_FAIL);
	}

	if (bSuppressed)
	{
		m_strStatus = "Effect typed presentation was suppressed by runtime channel controls.";
		return Complete_Submission(S_FALSE);
	}

	return Complete_Submission(S_OK);
}

// 완료된 제출 통계에만 bCommitted를 기록한다. 시작했지만 완료되지 않은 제출을 커밋 완료로 표시하지 않는다.
// 가상 호출 경로 · CEffectObject::Finalize_PresentationSubmission(Effect_Object.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
void CEffectObject::Finalize_PresentationSubmission(const bool_t bCommitted)
{
	if (!m_LastPresentationSubmissionStats.bCompleted)
	{
		return;
	}

	m_LastPresentationSubmissionStats.bCommitted = bCommitted;
}

// 재생기의 내부 모델 큐 앵커 공급자를 비우고 자체 모델 큐 렌더링을 끈다. 앵커와 모델 표시는 외부 재생 주체가 제공한다.
void CEffectObject::Use_ExternalModelCueAnchors()
{
	m_Playback.Set_ModelCueOwner(nullptr);
	m_pRenderer->Set_ModelCueRenderingEnabled(false);
}

// owner 값을 m_ControlOwner에 기록한다.
void CEffectObject::Set_PresentationControlOwner(
	const weak_ptr<CCharacter>& owner, bool_t preview, uint32_t actionStartTick)
{
	Release_PresentationOwnerControls();
	m_ControlOwner = owner;
	m_bControlOwnerBound = true;
	m_bControlPreview = preview;
	m_iControlActionStartTick = actionStartTick;
	Update_PresentationOwnerControls();
}

// 렌더러가 있으면 잔상 소유자를 조회할 콜백을 이동해 등록한다. 이후 잔상 샘플은 렌더러가 이 공급자를 통해 소유자를 찾는다.
void CEffectObject::Set_AfterimageOwnerProvider(CEffectDocumentRenderer::AFTERIMAGE_OWNER_PROVIDER provider)
{
	if (m_pRenderer)
	{
		m_pRenderer->Set_AfterimageOwnerProvider(std::move(provider));
	}
}

// 렌더러가 연결된 경우 미리보기 렌더 제출을 격리할 때 유지하던 상태를 초기화한다.
void CEffectObject::Reset_PreviewSubmissionIsolation()
{
	// 판단 1. m_pRenderer의 참조를 얻은 경우에만 멤버 Reset_PreviewSubmissionIsolation에 접근한다.
	if (nullptr != m_pRenderer)
	{
		m_pRenderer->Reset_PreviewSubmissionIsolation();
	}
}

// RootWorld 값을 m_RootWorld에 기록한다. m_Playback에 Update를 호출해 현재 프레임의 갱신을 맡긴다. 입력에는 0.f, m_RootWorld를 사용한다.
void CEffectObject::Set_RootWorld(const float4x4_t& RootWorld)
{
	m_RootWorld = RootWorld;

	if (!m_bReconstructedDiagnosticActive)
	{
		m_Playback.Update(0.f, m_RootWorld);
	}
}

// candidate의 내용을 m_PresentationFrame로 이동해 보관한다. CEffectPlayback::Build_PresentationFrame에 m_Playback.Get_Frame(), candidate를 인자로 전달한다.
bool_t CEffectObject::Set_PresentationPostTransform(const float4x4_t* postTransform, string& error)
{
	if (!postTransform)
	{
		m_PresentationFrame.reset();
		return true;
	}

	EFFECT_EVALUATED_FRAME candidate;

	if (!CEffectPlayback::Build_PresentationFrame(m_Playback.Get_Frame(), *postTransform, candidate))
	{
		error = "Effect presentation post transform produced an invalid frame.";
		return false;
	}

	m_PresentationFrame = std::move(candidate);

	return true;
}

// m_bReconstructedDiagnosticActive 조건이 켜진 경우 false를 반환한다. Parameters, strOutError를 m_Playback.Validate_ParticleParameters에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffectObject::Validate_ParticleParameters(
	const vector<EFFECT_PARAMETER_INPUT>& Parameters, string& strOutError) const
{
	if (m_bReconstructedDiagnosticActive)
	{
		strOutError = "Particle parameter sampling is unavailable in diagnostic mode.";
		return false;
	}

	return m_Playback.Validate_ParticleParameters(Parameters, strOutError);
}

// Validate_ParticleParameters에서 Parameters, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CEffectObject::Set_PresentationSample(
	const float4x4_t& RootWorld, const vector<EFFECT_PARAMETER_INPUT>& Parameters, string& strOutError)
{
	if (!Validate_ParticleParameters(Parameters, strOutError) ||
		!m_Playback.Set_CurrentParticleParameters(Parameters, strOutError))
	{
		return false;
	}

	m_RootWorld = RootWorld;
	m_Playback.Update(0.f, m_RootWorld);

	return true;
}

void CEffectObject::Set_RootWorldForNextUpdate(const float4x4_t& RootWorld)
{
	m_RootWorld = RootWorld;
}

// 입력 SourceAnchorWorlds를 m_Playback.Set_SourceAnchorWorlds에 전달한다.
void CEffectObject::Set_SourceAnchorWorlds(const unordered_map<string, float4x4_t>& SourceAnchorWorlds)
{
	m_Playback.Set_SourceAnchorWorlds(SourceAnchorWorlds);
}

// 원본 앵커 이름별 월드 행렬을 재생기에 전달해 해당 앵커를 따르는 이펙트의 좌표를 해석할 수 있게 한다.
void CEffectObject::Set_SourceAnchorWorlds(unordered_map<string, float4x4_t>&& SourceAnchorWorlds)
{
	m_Playback.Set_SourceAnchorWorlds(std::move(SourceAnchorWorlds));
}

// 직접 호출 · CEffectPresentationService::Commit_LocalBossPreviewSpawns(Effect_Presentation.cpp)
// m_bReconstructedDiagnosticActive 조건이 켜진 경우 이 단계에서 반환한다. false 값을 m_bPlaying에 기록한다. 입력 fSampleTimeSeconds와 m_RootWorld를 m_Playback.Seek에 전달한다.
void CEffectObject::Set_SampleTime(const f32_t fSampleTimeSeconds)
{
	if (m_bReconstructedDiagnosticActive)
	{
		return;
	}

	m_bPlaying = false;
	m_Playback.Seek(fSampleTimeSeconds, m_RootWorld);
	Update_PresentationOwnerControls();

	if (m_pRenderer)
	{
		m_pRenderer->Reset_ModelCueAfterimages();
	}

	// 판단 1. m_pScreenOverlayPresentation의 참조를 얻은 경우에만 멤버 Seek에 접근한다.
	if (nullptr != m_pScreenOverlayPresentation)
	{
		(void)m_pScreenOverlayPresentation->Seek(fSampleTimeSeconds);
	}
}

// 복원형 진단 중에는 일반 미리보기를 진행하지 않는다. 실제 반영한 시간만큼 본체와 화면 오버레이 표현을 갱신한다.
void CEffectObject::Advance_Preview(const f32_t fTimeDelta)
{
	if (m_bReconstructedDiagnosticActive)
	{
		return;
	}

	const f32_t fCommittedDelta = (std::max)(0.f, fTimeDelta);

	Advance_Playback(fCommittedDelta);
}

// 전달한 RootWorld를 미리보기 루트에 설치한 뒤 이번 갱신에서 반영한 시간만큼 오버레이를 진행한다.
// 직접 호출 위치 · CEffect_Tool::Update_EffectTool_WorldPreview(Effect_Tool.cpp).
void CEffectObject::Advance_Preview(const f32_t fTimeDelta, const float4x4_t& RootWorld)
{
	m_RootWorld = RootWorld;
	Advance_Preview(fTimeDelta);
}

void CEffectObject::Advance_Playback(const f32_t fDeltaSeconds)
{
	m_Playback.Update(fDeltaSeconds, m_RootWorld);
	Update_PresentationOwnerControls();

	if (m_pScreenOverlayPresentation)
	{
		(void)m_pScreenOverlayPresentation->Update(fDeltaSeconds);
	}
}

// 직접 호출 · CEffectAuthoringSequencer::Sample_Row(EffectAuthoringSequencer.cpp)
// m_bReconstructedDiagnosticActive 조건이 켜진 경우 false를 반환한다. false 값을 m_bPlaying에 기록한다. 입력 fSampleTimeSeconds와 TransformProvider, strOutError를 m_Playback.Seek_WithTransformHistory에 전달한다.
bool_t CEffectObject::Set_SampleTimeWithTransformHistory(
	const f32_t fSampleTimeSeconds, const IEffectTransformSource& TransformProvider, string& strOutError)
{
	if (m_bReconstructedDiagnosticActive)
	{
		strOutError = "Effect object transform-history seek is unavailable in diagnostic mode.";
		return false;
	}

	if (!m_Playback.Seek_WithTransformHistory(fSampleTimeSeconds, TransformProvider, strOutError))
	{
		return false;
	}

	m_RootWorld = m_Playback.Get_Frame().RootWorld;
	Update_PresentationOwnerControls();

	if (m_pRenderer)
	{
		m_pRenderer->Reset_ModelCueAfterimages();
	}

	m_bPlaying = false;

	// 판단 1. m_pScreenOverlayPresentation의 참조를 얻은 경우에만 멤버 Seek에 접근한다.
	if (nullptr != m_pScreenOverlayPresentation)
	{
		(void)m_pScreenOverlayPresentation->Seek(fSampleTimeSeconds);
	}

	return true;
}

// 직접 호출 · CEffectAuthoringSequencer::Sample_Row(EffectAuthoringSequencer.cpp)
// m_bReconstructedDiagnosticActive 조건이 켜진 경우 false를 반환한다. 입력 fTimeDelta와 TransformProvider, strOutError를 m_Playback.Update_WithTransformHistory에 전달한다.
bool_t CEffectObject::Advance_PreviewWithTransformHistory(
	const f32_t fTimeDelta, const IEffectTransformSource& TransformProvider, string& strOutError)
{
	if (m_bReconstructedDiagnosticActive)
	{
		strOutError = "Effect object transform-history update is unavailable in diagnostic mode.";
		return false;
	}

	if (!m_Playback.Update_WithTransformHistory(fTimeDelta, TransformProvider, strOutError))
	{
		return false;
	}

	m_RootWorld = m_Playback.Get_Frame().RootWorld;
	Update_PresentationOwnerControls();

	// 판단 1. m_pScreenOverlayPresentation의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pScreenOverlayPresentation)
	{
		(void)m_pScreenOverlayPresentation->Update(fTimeDelta);
	}

	return true;
}

void CEffectObject::Set_Playing(bool_t bPlaying)
{
	if (!m_bRenderFailureIsolated || !bPlaying)
	{
		m_bPlaying = bPlaying;
	}
}

// 이전·현재 이펙트 객체 모두 렌더러를 가진 경우 이전 시작 장면 캡처를 이어받아 화면 후처리가 같은 장면을 사용하게 한다.
void CEffectObject::Preserve_StartingSceneCapture(const CEffectObject& Previous)
{
	if (m_pRenderer && Previous.m_pRenderer)
	{
		m_pRenderer->Preserve_StartingSceneCapture(*Previous.m_pRenderer);
	}
}

// 렌더러가 지정한 elementId의 화면 후처리 캡처를 보유하는지 조회한다. 렌더러가 없으면 false다.
bool_t CEffectObject::Has_CapturedScreenPost(const string& elementId) const
{
	return m_pRenderer && m_pRenderer->Has_CapturedScreenPost(elementId);
}

// m_pRenderer 조건을 만족하는 경우 m_pRenderer->Get_ScreenPostCaptureResult(elementId)를 반환한다. 그 밖에는 E_FAIL를 반환한다.
HRESULT CEffectObject::Get_ScreenPostCaptureResult(const string& elementId) const
{
	return m_pRenderer ? m_pRenderer->Get_ScreenPostCaptureResult(elementId) : E_FAIL;
}

// 직접 호출 · CEffectPresentationService::Set_ScreenPostCaptureAllowed(Effect_Presentation.cpp)
// 입력 allowed를 m_pRenderer->Set_ScreenPostCaptureAllowed에 전달한다.
void CEffectObject::Set_ScreenPostCaptureAllowed(const bool_t allowed)
{
	if (m_pRenderer)
	{
		m_pRenderer->Set_ScreenPostCaptureAllowed(allowed);
	}
}

// 직접 호출 · CEffectPresentationService::Replace_WorldRootPreviews(Effect_Presentation.cpp)
// 입력 endSeconds를 m_pRenderer->Set_ScreenPostPlaybackEnd에 전달한다.
void CEffectObject::Set_ScreenPostPlaybackEnd(const f32_t endSeconds)
{
	if (m_pRenderer)
	{
		m_pRenderer->Set_ScreenPostPlaybackEnd(endSeconds);
	}
}

// 직접 호출 · CEffectAuthoringSequencer::Release_Row(EffectAuthoringSequencer.cpp)
// m_bRenderFailureIsolated 조건이 켜진 경우 그리고 bVisible 조건이 켜진 경우 이 단계에서 반환한다. bVisible 값을 m_bVisible에 기록한다.
void CEffectObject::Set_Visible(const bool_t bVisible)
{
	// 판단 1. 격리된 렌더 오류는 가시성 토글로 해제할 수 없다. 숨김 요청은 렌더러와 화면 오버레이에도 전달해 이전 프레임의 오버레이가 남지 않게 한다.
	if (m_bRenderFailureIsolated && bVisible)
	{
		return;
	}

	m_bVisible = bVisible;
	Update_PresentationOwnerControls();

	if (!bVisible && m_pRenderer)
	{
		m_pRenderer->Reset_ModelCueAfterimages();
	}

	if (!bVisible && nullptr != m_pScreenOverlayPresentation)
	{
		m_pScreenOverlayPresentation->Cancel();
	}
}

void CEffectObject::Set_InspectionVisible(bool_t visible)
{
	m_bInspectionVisible = visible;
}

// m_bReconstructedDiagnosticActive 조건이 켜진 경우 이 단계에서 반환한다. m_Playback.Seek에 0.f, m_RootWorld를 인자로 전달한다.
void CEffectObject::Reset()
{
	if (m_bReconstructedDiagnosticActive)
	{
		return;
	}

	m_Playback.Seek(0.f, m_RootWorld);
	Update_PresentationOwnerControls();

	if (m_pRenderer)
	{
		m_pRenderer->Reset_ModelCueAfterimages();
	}

	// 판단 1. m_pScreenOverlayPresentation의 참조를 얻은 경우에만 멤버 Seek에 접근한다.
	if (nullptr != m_pScreenOverlayPresentation)
	{
		(void)m_pScreenOverlayPresentation->Seek(0.f);
	}
}

// 호출 위치 · CEffectObject::Submit_Presentation
// m_pRenderer가 null인 경우 true를 반환한다. m_pRenderer에 Get_PreviewSubmissionIsolation를 전달한다.
bool_t CEffectObject::Should_SubmitPreviewElement(const EFFECT_ELEMENT_DESC* const pElement) const
{
	// 판단 1. m_pRenderer의 멤버 Get_PreviewSubmissionIsolation에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pRenderer)
	{
		return true;
	}

	const EFFECT_PREVIEW_SUBMISSION_ISOLATION& Isolation = m_pRenderer->Get_PreviewSubmissionIsolation();

	return Isolation.eKind != EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::ELEMENT_SET ||
		   (nullptr != pElement &&
			std::binary_search(Isolation.ElementIds.begin(), Isolation.ElementIds.end(), pElement->strElementId));
}

// 호출 위치 · CEffectObject::Render_Shadow
// hResult, std::move(strFailureContext), "render"를 Complete_LocalEffectFailure에 넘긴다.
HRESULT CEffectObject::Complete_RenderResult(const HRESULT hResult, string strFailureContext)
{
	if (FAILED(hResult) && !m_pRenderer->Is_LastRenderFailureObjectLocal())
	{
		Write_V1ObjectFailure(this, hResult, "render", "GLOBAL_RUNTIME", strFailureContext);
		return hResult;
	}

	return Complete_LocalEffectFailure(hResult, std::move(strFailureContext), "render", false);
}

// 호출 위치 · CEffectObject::Submit_Presentation
// hResult, std::move(strFailureContext), "presentation"를 Complete_LocalEffectFailure에 넘긴다.
HRESULT CEffectObject::Complete_PresentationResult(const HRESULT hResult, string strFailureContext)
{
	if (FAILED(hResult) && m_ePresentationFailureScope != PRESENTATION_FAILURE_SCOPE::LOCAL_PROVIDER_CONTRACT)
	{
		Write_V1ObjectFailure(this, hResult, "presentation", "GLOBAL_RUNTIME", strFailureContext);
		return hResult;
	}

	return Complete_LocalEffectFailure(hResult, std::move(strFailureContext), "presentation", true);
}

// 호출 위치 · CEffectObject::Render_Shadow
// bPreserveFailedResult 조건이 켜진 경우 hResult를 반환한다. 그 밖에는 S_FALSE를 반환한다.
HRESULT CEffectObject::Complete_LocalEffectFailure(
	const HRESULT hResult,
	string strFailureContext,
	const char* const pFailureChannel,
	const bool_t bPreserveFailedResult)
{
	// 판단 1. hResult의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 호출자에게 hResult를 반환한다.
	if (SUCCEEDED(hResult))
	{
		return hResult;
	}

	// Callers reach this helper only after the renderer or presentation
	// provider has explicitly classified the failure as object-local.  Do not
	// infer ownership from a shared HRESULT value such as E_FAIL/E_INVALIDARG.

	if (!m_bRenderFailureIsolated)
	{
		m_bRenderFailureIsolated = true;
		m_bPresentationFailureIsolated = bPreserveFailedResult;
		m_hRenderFailure = hResult;
		m_bVisible = false;
		Release_PresentationOwnerControls();
		m_bPlaying = false;

		// 판단 2. m_pScreenOverlayPresentation의 참조를 얻은 경우에만 멤버 Cancel에 접근한다.
		if (nullptr != m_pScreenOverlayPresentation)
		{
			m_pScreenOverlayPresentation->Cancel();
		}

		if (strFailureContext.empty())
		{
			strFailureContext = "Effect renderer returned no failure detail.";
		}

		m_strStatus = string("Effect ") + pFailureChannel + " failure isolated [" + Format_Hresult(hResult) +
					  "]: " + strFailureContext;
		Write_V1ObjectFailure(this, hResult, pFailureChannel, "LOCAL_CONTRACT", m_strStatus);
		OutputDebugStringA(("[Client][Effect] " + m_strStatus + "\n").c_str());
	}

	return bPreserveFailedResult ? hResult : S_FALSE;
}

// m_PresentationFrame의 참조를 해제한다. m_bPresentationFailureIsolated를 false로 되돌린다.
void CEffectObject::Reset_RenderFailureIsolation()
{
	m_PresentationFrame.reset();
	m_bRenderFailureIsolated = false;
	m_bPresentationFailureIsolated = false;
	m_ePresentationFailureScope = PRESENTATION_FAILURE_SCOPE::NONE;
	m_hRenderFailure = S_OK;
}
// nextControlToken의 fetch_add(1u) 결과를 m_iOwnerControlToken에 기록한다.
CEffectObject::CEffectObject(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CGameObject(pDevice, pContext),
	  m_pRenderer(make_unique<CEffectDocumentRenderer>(std::move(pDevice), std::move(pContext)))
{
	static atomic<uint64_t> nextControlToken{1u};

	m_iOwnerControlToken = nextControlToken.fetch_add(1u);
	XMStoreFloat4x4(&m_RootWorld, XMMatrixIdentity());
}
CEffectObject::~CEffectObject()
{
	Release_PresentationOwnerControls();
}
// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
HRESULT CEffectObject::Initialize_Prototype()
{
	return S_OK;
}
// Clone은 빈 미리보기 객체도 만들 수 있다. 이 경우에도 Transform과 문서 렌더러는 먼저 준비한다.
HRESULT CEffectObject::Initialize(void* pArg)
{
	if (FAILED(__super::Initialize(pArg)))
	{
		return E_FAIL;
	}

	if (FAILED(m_pRenderer->Initialize()))
	{
		return E_FAIL;
	}

	if (nullptr == pArg)
	{
		return S_OK;
	}

	const EFFECT_OBJECT_DESC& Desc = *static_cast<EFFECT_OBJECT_DESC*>(pArg);

	// 판단 1. 이후 모든 프레임에서 재생 속도를 곱하므로 무한대와 NaN도 거부한다.
	if (!std::isfinite(Desc.fPlaybackRate) || Desc.fPlaybackRate <= 0.f || Desc.fPlaybackRate > 16.f)
	{
		return E_FAIL;
	}

	m_ControlOwner = Desc.pControlOwner;
	m_bControlOwnerBound = Desc.bExplicitControlOwner;
	m_bControlPreview = Desc.bControlPreview;
	m_iControlActionStartTick = Desc.iControlActionStartTick;
	m_RootWorld = Desc.RootWorld;
	m_bPlaying = Desc.bAutoPlay;
	m_fPlaybackRate = Desc.fPlaybackRate;

	if (FAILED(Ready_ScreenOverlay(Desc)))
	{
		return E_FAIL;
	}

	return Ready_Playback(Desc);
}

bool_t CEffectObject::Enable_OwnerSustainedSourceLoops(string& strOutError)
{
	return m_Playback.Enable_OwnerSustainedSourceLoops(strOutError);
}

bool_t CEffectObject::Set_SourceLoopEndSeconds(f32_t fEndSeconds, string& strOutError)
{
	return m_Playback.Set_SourceLoopEndSeconds(fEndSeconds, strOutError);
}

// 같은 화면 효과를 여러 번 배치해도 재생 커서는 독립적이어야 한다. 템플릿을 직접 되감지 않는다.
HRESULT CEffectObject::Ready_ScreenOverlay(const EFFECT_OBJECT_DESC& Desc)
{
	if (nullptr != Desc.pScreenOverlayPresentationTemplate)
	{
		if (nullptr != Desc.pReconstructedRuntimePreparation ||
			(nullptr == Desc.pDocument && nullptr == Desc.pVisualProgramProjection))
		{
			return E_FAIL;
		}

		m_pScreenOverlayPresentation = Desc.pScreenOverlayPresentationTemplate->Clone_PlaybackInstance();

		if (nullptr == m_pScreenOverlayPresentation || FAILED(m_pScreenOverlayPresentation->Seek(0.f)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// 판단 1. 시각 프로그램이 있으면 준비된 리소스와 함께 사용한다. 복원 자료가 있으면 해당 어댑터를 선택한다.
HRESULT CEffectObject::Ready_Playback(const EFFECT_OBJECT_DESC& Desc)
{
	if (nullptr != Desc.pVisualProgramProjection)
	{
		if (nullptr != Desc.pDocument || nullptr == Desc.pPreparedResources)
		{
			return E_FAIL;
		}

		const bool_t bStaged = nullptr == Desc.pReconstructedRuntimePreparation
								   ? Stage_PrevalidatedVisualProgramDocument(
										 Desc.pVisualProgramProjection,
										 Desc.pPreparedResources,
										 m_strStatus)
								   : Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
										 Desc.pVisualProgramProjection,
										 Desc.pPreparedResources,
										 Desc.pReconstructedRuntimePreparation,
										 m_strStatus);

		if (!bStaged)
		{
			return E_FAIL;
		}

		return S_OK;
	}

	if (nullptr != Desc.pReconstructedRuntimePreparation)
	{
		if (!Stage_ReconstructedRuntimeProgram(Desc, m_strStatus))
		{
			return E_FAIL;
		}

		return S_OK;
	}

	// 판단 2. 일반 문서는 준비본을 우선한다. 준비본이 필수인 경우 누락을 직접 로드로 덮지 않는다.
	if (nullptr == Desc.pDocument)
	{
		return Desc.bRequirePreparedResources ? E_FAIL : S_OK;
	}

	if (nullptr != Desc.pPreparedResources)
	{
		return Stage_PreparedDocument(*Desc.pDocument, Desc.pPreparedResources, m_strStatus) ? S_OK : E_FAIL;
	}

	if (Desc.bRequirePreparedResources)
	{
		return E_FAIL;
	}

	return Stage_Document(*Desc.pDocument, m_strStatus) ? S_OK : E_FAIL;
}

// 미리보기는 현재 선택한 모델을 사용한다. 전투에서는 소유자별 공급자로 교체한다.
static bool_t Resolve_PreviewAfterimages(uint32_t iPart, bool_t, vector<CSkeletalAfterimage::MODEL_VIEW>& Views)
{
	return CAnimationTargetService::Resolve_PresentationAfterimageModels(iPart, Views);
}

void CEffectObject::Bind_ModelCueAnchorProvider()
{
	Release_PresentationOwnerControls();
	m_OwnerControls.clear();
	Set_AfterimageOwnerProvider(Resolve_PreviewAfterimages);
	m_Playback.Set_ModelCueOwner(this);
}

bool_t CEffectObject::Sample_ModelCueAnchors(
	const f32_t fTime, const float4x4_t& Root, unordered_map<string, float4x4_t>& Anchors, string& strError)
{
	// 판단 1. m_pRenderer의 멤버 Collect_ModelCueAnchorWorlds에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pRenderer)
	{
		strError = "Model Cue renderer is unavailable.";
		return false;
	}

	return m_pRenderer->Collect_ModelCueAnchorWorlds(fTime, Root, Anchors, strError);
}

// owner->Apply_PresentationOwnerControls에 m_iOwnerControlToken, m_OwnerControls, m_bControlPreview를 인자로 전달한다.
void CEffectObject::Update_PresentationOwnerControls()
{
	if (!m_bVisible || m_bRenderFailureIsolated || m_OwnerControls.empty())
	{
		Release_PresentationOwnerControls();
		return;
	}

	const auto owner = m_bControlOwnerBound ? m_ControlOwner.lock() : CAnimationTargetService::Resolve_Character();

	if (owner != m_LastControlRecipient.lock())
	{
		Release_PresentationOwnerControls();
	}

	// 판단 1. owner의 멤버 Is_EffectActionCurrent에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!owner)
	{
		return;
	}

	if (!m_bControlPreview && m_iControlActionStartTick && !owner->Is_EffectActionCurrent(m_iControlActionStartTick))
	{
		Release_PresentationOwnerControls();
		return;
	}

	owner->Apply_PresentationOwnerControls(
		m_iOwnerControlToken,
		m_OwnerControls,
		m_Playback.Get_Frame().fSampleTimeSeconds,
		m_bControlPreview);
	m_LastControlRecipient = owner;
}

// m_LastControlRecipient의 참조를 해제한다.
void CEffectObject::Release_PresentationOwnerControls()
{
	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto owner = m_LastControlRecipient.lock())
	{
		owner->Remove_PresentationOwnerControls(m_iOwnerControlToken);
	}

	m_LastControlRecipient.reset();
}

// 이펙트 원형을 생성해 초기화를 끝낸 단독 소유 객체를 반환한다. 실패하면 nullptr다.
unique_ptr<Client::CEffectObject> CEffectObject::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	unique_ptr<CEffectObject> Instance(new CEffectObject(std::move(pDevice), std::move(pContext)));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(Instance->Initialize_Prototype()))
	{
		return nullptr;
	}

	return Instance;
}

// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 원형 태그를 찾은 뒤 가상 호출한다. pArg는 이번 인스턴스의 초기화 입력이다.
shared_ptr<CPrototype> CEffectObject::Clone(void* pArg)
{
	shared_ptr<CEffectObject> Instance(new CEffectObject(m_pDevice, m_pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(Instance->Initialize(pArg)))
	{
		return nullptr;
	}

	return Instance;
}

NS_END
