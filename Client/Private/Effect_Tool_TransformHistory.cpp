#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "Valtan.h"
#include "Loading_CharacterSkillBinding.h"
#include "Loading_BossValtanEffectBinding.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_Object.h"
#include "Effect_Playback.h"
#include "Effect_Presentation.h"
#include "Effect_RuntimeAuthority.h"
#include "GameInstance.h"
#include "Logic_DimensionMaster.h"
#include "MapEffectPlayer.h"
#include "Model.h"
#include "Transform.h"
#include "CharacterPreviewPanel.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

static bool Is_ArtistSkill31470(const PLAYER_SKILL_DEFINITION& Candidate)
{
	return Candidate.eCharacterClass == LostArk::Shared::CHARACTER_CLASS_ID::ARTIST && Candidate.iSkillId == 31470u;
}

// Ensure_PlayerSkillCatalog(CatalogStatus) 검사를 통과하지 못한 경우 false를 반환한다. m_Preview.strPreviewAnimationStatus에 보관한 항목을 비운다. pModel->Set_AnimationSpeed에 FirstClip.fPlayRate를 인자로 전달한다.
bool_t CEffect_Tool::Synchronize_Artist31470FullPreview(
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pPreparation)
{
	m_Preview.strPreviewAnimationStatus.clear();

	// 판단 1. pPreparation의 멤버 Get_AnchorRequests에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pPreparation || 5u != pPreparation->Get_AnchorRequests().size())
	{
		m_Preview.strPreviewAnimationStatus = "Artist F exact five-anchor preparation is unavailable.";
		return false;
	}

	string CatalogStatus;

	if (!Ensure_PlayerSkillCatalog(CatalogStatus))
	{
		m_Preview.strPreviewAnimationStatus = "Artist F animation catalog unavailable: " + CatalogStatus;
		return false;
	}

	const vector<PLAYER_SKILL_DEFINITION>& Skills = CPlayerSkillCatalog::Get_Skills();
	const auto Skill = std::find_if(Skills.begin(), Skills.end(), Is_ArtistSkill31470);

	// 판단 2. Skills의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Skill == Skills.end())
	{
		m_Preview.strPreviewAnimationStatus = "Artist F animation catalog row 31470 is unavailable.";
		return false;
	}

	const char* pAnimationAsset = Animation_AssetName(LostArk::Shared::CHARACTER_CLASS_ID::ARTIST);

	if (nullptr == pAnimationAsset || (CAnimationTargetService::Resolve_AssetName() != pAnimationAsset &&
									   !m_pCharacterPreviewPanel->Select_TargetAsset(pAnimationAsset)))
	{
		m_Preview.strPreviewAnimationStatus = "Artist preview character could not be staged.";
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 3. pModel의 멤버 Has_Bone에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		m_Preview.strPreviewAnimationStatus = "Artist preview animation model is unavailable.";
		return false;
	}

	float4x4_t PreviewRoot{};

	if (!CAnimationTargetService::Resolve_RootTransform(&PreviewRoot))
	{
		m_Preview.strPreviewAnimationStatus = "Artist preview root transform is unavailable.";
		return false;
	}

	for (const EFFECT_RECONSTRUCTED_ANCHOR_BINDING& Binding : pPreparation->Get_AnchorRequests())
	{
		const EFFECT_RUNTIME_PROGRAM_ANCHOR_REQUEST& Request = Binding.Request;

		if (!Request.bFollow || Request.strRuntimeAnchorSlotId.empty() || Request.strRuntimeBoneName.empty() ||
			!pModel->Has_Bone(Request.strRuntimeBoneName.c_str()))
		{
			m_Preview.strPreviewAnimationStatus =
				"Artist F required animation anchor is unavailable: " + Request.strRuntimeBoneName;
			return false;
		}

		EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC AnchorBuild;

		XMStoreFloat4x4(&AnchorBuild.RawBone, pModel->Get_BoneMatrix(Request.strRuntimeBoneName.c_str()));
		AnchorBuild.OwnerWorld = PreviewRoot;
		float4x4_t Anchor{};

		if (!CEffectPresentationService::Build_SourceBoneAnchorWorld(AnchorBuild, Anchor))
		{
			m_Preview.strPreviewAnimationStatus =
				"Artist F required animation anchor import transform is invalid: " + Request.strRuntimeBoneName;
			return false;
		}
	}

	ANIMATION_SKILL_BINDING_DOCUMENT Bindings;
	string BindingStatus;

	if (!CAnimationSkillBindingDocument::Load(
			pAnimationAsset,
			LostArk::Shared::CHARACTER_CLASS_ID::ARTIST,
			Skills,
			Collect_AnimationClipNames(pModel),
			Bindings,
			BindingStatus))
	{
		m_Preview.strPreviewAnimationStatus = "Artist F animation binding unavailable: " + BindingStatus;
		return false;
	}

	const auto Binding = ranges::find(Bindings.Bindings, 31470u, &ANIMATION_SKILL_BINDING::iSkillId);

	if (Binding == Bindings.Bindings.end())
	{
		m_Preview.strPreviewAnimationStatus = "Artist F animation binding row 31470 is unavailable.";
		return false;
	}

	vector<ANIMATION_SKILL_CLIP> StagedClips;

	for (const ANIMATION_SKILL_STAGE& Stage : Binding->Stages)
	{
		StagedClips.insert(StagedClips.end(), Stage.Clips.begin(), Stage.Clips.end());
	}

	// 판단 4. StagedClips에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (StagedClips.empty())
	{
		m_Preview.strPreviewAnimationStatus = "Artist F animation binding contains no clips.";
		return false;
	}

	const ANIMATION_SKILL_CLIP FirstClip = StagedClips.front();
	const bool_t bSingleClip = 1u == StagedClips.size();

	if (!pModel->Start_Animation(FirstClip.strClipName.c_str(), bSingleClip && m_Preview.bLoop))
	{
		m_Preview.strPreviewAnimationStatus = "Artist F first animation clip is unavailable: " + FirstClip.strClipName;
		return false;
	}

	m_SynchronizedAnimationClips.assign(StagedClips.begin(), StagedClips.end());
	m_iSynchronizedAnimationClipIndex = 0u;
	m_iSynchronizedAnimationLoopEpoch = 0u;
	m_iSynchronizedAnimationTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	pModel->Set_AnimationSpeed(FirstClip.fPlayRate);
	pModel->Set_AnimPaused(true);
	m_Preview.strPreviewAnimationStatus =
		"Artist F animation prepared at zero: " + FirstClip.strClipName + " (skill 31470).";

	return true;
}

// 진단용 이펙트의 루트에 카메라 기준 오프셋을 적용해 시야 앞에 표시한다. 대상이 사라지거나 진단이 끝나면 활성 표시를 해제한다.
void CEffect_Tool::Update_ReconstructedDiagnosticRoot()
{
	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	if (nullptr == pObject || !pObject->Is_ReconstructedDiagnosticActive())
	{
		m_bReconstructedDiagnosticActive = false;
		return;
	}

	matrix_t CameraWorld = XMLoadFloat4x4(CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW));

	float4x4_t DiagnosticRoot{};

	XMStoreFloat4x4(&DiagnosticRoot, XMMatrixTranslation(-2.25f, -0.4f, 4.5f) * CameraWorld);
	pObject->Set_RootWorld(DiagnosticRoot);
	pObject->Set_Visible(true);
}

bool_t CEffect_Tool::Prepare_Artist31470HistoricalPoseBinding(
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pPreparation,
	CAnimationHistoricalPoseBinding& OutPoseBinding,
	f32_t& fOutDurationSeconds,
	string& strOutError) const
{
	// 판단 1. pPreparation의 멤버 Get_AnchorRequests에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pPreparation || 5u != pPreparation->Get_AnchorRequests().size() ||
		1u != m_SynchronizedAnimationClips.size() || 0u != m_iSynchronizedAnimationClipIndex ||
		0u == m_iSynchronizedAnimationTargetGeneration ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
		CAnimationTargetService::Resolve_AssetName() !=
			Animation_AssetName(LostArk::Shared::CHARACTER_CLASS_ID::ARTIST))
	{
		strOutError = "Artist F historical anchor target identity is invalid.";
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 2. pModel의 멤버 Get_CurrentAnimIndex에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		strOutError = "Artist F historical anchor model is unavailable.";
		return false;
	}

	const uint32_t iAnimationIndex = pModel->Get_CurrentAnimIndex();
	const char_t* pCurrentClip = pModel->Get_AnimationName(iAnimationIndex);

	if (nullptr == pCurrentClip || m_SynchronizedAnimationClips.front().strClipName != pCurrentClip)
	{
		strOutError = "Artist F historical anchor clip identity changed.";
		return false;
	}

	vector<string> BoneNames;
	BoneNames.reserve(pPreparation->Get_AnchorRequests().size());

	// 판단 3. BoneNames에 넣을 값은 pPreparation->Get_AnchorRequests()의 각 항목에서 가져온다.
	for (const EFFECT_RECONSTRUCTED_ANCHOR_BINDING& Binding : pPreparation->Get_AnchorRequests())
	{
		const EFFECT_RUNTIME_PROGRAM_ANCHOR_REQUEST& Request = Binding.Request;

		if (!Request.bFollow || Request.strRuntimeAnchorSlotId.empty() || Request.strRuntimeBoneName.empty())
		{
			strOutError = "Artist F historical anchor request is incomplete: " + Binding.strOwnerEmitterId;
			return false;
		}

		BoneNames.push_back(Request.strRuntimeBoneName);
	}

	CAnimationHistoricalPoseBinding StagedBinding;

	if (!CAnimationTargetService::Prepare_HistoricalPoseBinding(
			m_iSynchronizedAnimationTargetGeneration,
			iAnimationIndex,
			BoneNames,
			StagedBinding) ||
		StagedBinding.Get_BoneCount() != BoneNames.size())
	{
		strOutError = "Artist F historical bone binding could not be prepared.";
		return false;
	}

	f32_t fDurationSeconds = StagedBinding.Get_DurationSeconds();
	const uint32_t iPlayMs = m_SynchronizedAnimationClips.front().iPlayMs;

	if (0u != iPlayMs)
	{
		fDurationSeconds = (std::min)(fDurationSeconds, static_cast<f32_t>(iPlayMs) * 0.001f);
	}

	// 판단 4. fDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fDurationSeconds) || fDurationSeconds <= 0.f)
	{
		strOutError = "Artist F historical animation duration is invalid.";
		return false;
	}

	OutPoseBinding = std::move(StagedBinding);
	fOutDurationSeconds = fDurationSeconds;
	strOutError.clear();

	return true;
}

// 호출 위치 · CEffect_Tool::Build_ReconstructedSourceRuntimeTransformSample
// 입력 pPreparation로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutSample로 옮긴다.
bool_t CEffect_Tool::Build_Artist31470HistoricalTransformSample(
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pPreparation,
	const CAnimationHistoricalPoseBinding& PoseBinding,
	const f32_t fAnimationDurationSeconds,
	const f32_t fEffectSampleTimeSeconds,
	EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample,
	string& strOutError) const
{
	// 판단 1. fAnimationDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == pPreparation || 5u != pPreparation->Get_AnchorRequests().size() ||
		!std::isfinite(fAnimationDurationSeconds) || fAnimationDurationSeconds <= 0.f ||
		!std::isfinite(fEffectSampleTimeSeconds) || fEffectSampleTimeSeconds < 0.f || !PoseBinding.Is_Valid() ||
		PoseBinding.Get_BoneCount() != pPreparation->Get_AnchorRequests().size() ||
		1u != m_SynchronizedAnimationClips.size() || 0u != m_iSynchronizedAnimationClipIndex ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
		CAnimationTargetService::Resolve_AssetName() !=
			Animation_AssetName(LostArk::Shared::CHARACTER_CLASS_ID::ARTIST))
	{
		strOutError = "Artist F historical transform sample identity is invalid.";
		return false;
	}

	const f32_t fAnimationEndSeconds = (std::min)(fAnimationDurationSeconds, PoseBinding.Get_DurationSeconds());
	const f32_t fAnimationSampleTimeSeconds = std::clamp(fEffectSampleTimeSeconds, 0.f, fAnimationEndSeconds);
	ANIMATION_HISTORICAL_POSE_SAMPLE PoseSample;

	if (!CAnimationTargetService::Sample_HistoricalPose(PoseBinding, fAnimationSampleTimeSeconds, PoseSample) ||
		PoseSample.BoneCombinedMatrices.size() != pPreparation->Get_AnchorRequests().size())
	{
		strOutError = "Artist F historical animation pose sampling failed.";
		return false;
	}

	EFFECT_FIXED_STEP_TRANSFORM_SAMPLE Staged;
	Staged.RootWorld = PoseSample.RootWorld;

	for (size_t iAnchor = 0u; iAnchor < pPreparation->Get_AnchorRequests().size(); ++iAnchor)
	{
		const EFFECT_RECONSTRUCTED_ANCHOR_BINDING& Binding = pPreparation->Get_AnchorRequests()[iAnchor];
		const EFFECT_RUNTIME_PROGRAM_ANCHOR_REQUEST& Request = Binding.Request;

		if (!Request.bFollow || Request.strRuntimeAnchorSlotId.empty() || Request.strRuntimeBoneName.empty())
		{
			strOutError = "Artist F historical anchor request became invalid: " + Binding.strOwnerEmitterId;
			return false;
		}

		EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC AnchorBuild;
		AnchorBuild.RawBone = PoseSample.BoneCombinedMatrices[iAnchor];
		AnchorBuild.OwnerWorld = PoseSample.RootWorld;
		float4x4_t BoneWorld{};

		if (!CEffectPresentationService::Build_SourceBoneAnchorWorld(AnchorBuild, BoneWorld))
		{
			strOutError = "Artist F historical anchor import transform is invalid: " + Request.strRuntimeBoneName;
			return false;
		}

		const auto& Local = Request.SocketLocalTransform;
		const matrix_t SocketLocal = XMMatrixScaling(
										 static_cast<f32_t>(Local.vScale[0]),
										 static_cast<f32_t>(Local.vScale[1]),
										 static_cast<f32_t>(Local.vScale[2])) *
									 XMMatrixRotationRollPitchYaw(
										 XMConvertToRadians(static_cast<f32_t>(Local.vRotationDegrees[0])),
										 XMConvertToRadians(static_cast<f32_t>(Local.vRotationDegrees[1])),
										 XMConvertToRadians(static_cast<f32_t>(Local.vRotationDegrees[2]))) *
									 XMMatrixTranslation(
										 static_cast<f32_t>(Local.vPosition[0]),
										 static_cast<f32_t>(Local.vPosition[1]),
										 static_cast<f32_t>(Local.vPosition[2]));
		float4x4_t AnchorWorld{};

		XMStoreFloat4x4(&AnchorWorld, SocketLocal * XMLoadFloat4x4(&BoneWorld));

		const auto [It, bInserted] = Staged.SourceAnchorWorlds.emplace(Request.strRuntimeAnchorSlotId, AnchorWorld);

		if (!bInserted && 0 != std::memcmp(&It->second, &AnchorWorld, sizeof(float4x4_t)))
		{
			strOutError = "Artist F duplicate historical anchor slot disagrees: " + Request.strRuntimeAnchorSlotId;
			return false;
		}
	}

	if (Staged.SourceAnchorWorlds.empty())
	{
		strOutError = "Artist F historical anchor map is empty.";
		return false;
	}

	OutSample = std::move(Staged);
	strOutError.clear();

	return true;
}

// pModel가 null인 경우 false를 반환한다. StagedBinding의 내용을 m_ReconstructedSourceRuntimePoseBinding로 이동해 보관한다. Prepare_Artist31470HistoricalPoseBinding에 Preparation, StagedBinding, fDurationSeconds를 인자로 전달한다.
bool_t CEffect_Tool::Prepare_ReconstructedSourceRuntimeTransformHistory()
{
	m_Preview.strPreviewAnimationStatus.clear();

	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	// 판단 1. pObject의 멤버 Get_ReconstructedRuntimePreparation에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pObject || !pObject->Is_ReconstructedSourceRuntimeActive() ||
		1u != m_SynchronizedAnimationClips.size() || 0u != m_iSynchronizedAnimationClipIndex ||
		0u == m_iSynchronizedAnimationTargetGeneration ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
		CAnimationTargetService::Resolve_AssetName() !=
			Animation_AssetName(LostArk::Shared::CHARACTER_CLASS_ID::ARTIST))
	{
		m_Preview.strPreviewAnimationStatus = "Artist F historical anchor target identity is invalid.";
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 2. pModel의 멤버 Get_CurrentAnimIndex에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		m_Preview.strPreviewAnimationStatus = "Artist F historical anchor model is unavailable.";
		return false;
	}

	const uint32_t iAnimationIndex = pModel->Get_CurrentAnimIndex();
	const char_t* pCurrentClip = pModel->Get_AnimationName(iAnimationIndex);

	if (nullptr == pCurrentClip || m_SynchronizedAnimationClips.front().strClipName != pCurrentClip)
	{
		m_Preview.strPreviewAnimationStatus = "Artist F historical anchor clip identity changed.";
		return false;
	}

	const auto Preparation = pObject->Get_ReconstructedRuntimePreparation();

	if (nullptr == Preparation || 5u != Preparation->Get_AnchorRequests().size())
	{
		m_Preview.strPreviewAnimationStatus = "Artist F exact five-anchor preparation is unavailable.";
		return false;
	}

	string Error;
	CAnimationHistoricalPoseBinding StagedBinding;
	f32_t fDurationSeconds = 0.f;

	if (!Prepare_Artist31470HistoricalPoseBinding(Preparation, StagedBinding, fDurationSeconds, Error))
	{
		m_Preview.strPreviewAnimationStatus = std::move(Error);
		return false;
	}

	m_ReconstructedSourceRuntimePoseBinding = std::move(StagedBinding);
	m_Preview.fDurationSeconds = fDurationSeconds;
	m_Preview.strPreviewAnimationStatus = "Artist F historical root plus five ordered anchor samples prepared.";

	return true;
}

// 호출 위치 · CEffect_Tool::Update_ReconstructedSourceRuntimeTimeline
// Preparation, m_ReconstructedSourceRuntimePoseBinding, m_Preview.fDurationSeconds를 Build_Artist31470HistoricalTransformSample에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffect_Tool::Build_ReconstructedSourceRuntimeTransformSample(
	const f32_t fEffectSampleTimeSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample, string& strOutError) const
{
	// 판단 1. fEffectSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bReconstructedSourceRuntimeActive || !std::isfinite(fEffectSampleTimeSeconds) ||
		fEffectSampleTimeSeconds < 0.f || !m_ReconstructedSourceRuntimePoseBinding.Is_Valid() ||
		1u != m_SynchronizedAnimationClips.size() || 0u != m_iSynchronizedAnimationClipIndex ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
		CAnimationTargetService::Resolve_AssetName() !=
			Animation_AssetName(LostArk::Shared::CHARACTER_CLASS_ID::ARTIST))
	{
		strOutError = "Artist F historical transform sample identity is invalid.";
		return false;
	}

	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();
	const auto Preparation = nullptr == pObject ? nullptr : pObject->Get_ReconstructedRuntimePreparation();

	if (nullptr == pObject || !pObject->Is_ReconstructedSourceRuntimeActive() || nullptr == Preparation ||
		5u != Preparation->Get_AnchorRequests().size() ||
		m_ReconstructedSourceRuntimePoseBinding.Get_BoneCount() != Preparation->Get_AnchorRequests().size())
	{
		strOutError = "Artist F historical transform preparation was lost.";
		return false;
	}

	return Build_Artist31470HistoricalTransformSample(
		Preparation,
		m_ReconstructedSourceRuntimePoseBinding,
		m_Preview.fDurationSeconds,
		fEffectSampleTimeSeconds,
		OutSample,
		strOutError);
}

// CEffectDocumentCodec::Validate_Drawable(Document, strOutError) 검사를 통과하지 못한 경우 false를 반환한다. StagedBinding의 내용을 m_ValtanBossPatternPoseBinding로 이동해 보관한다.
bool_t CEffect_Tool::Prepare_ValtanBossPatternTransformHistory(
	const BOSS_PATTERN_EFFECT_BINDING& Binding, const EFFECT_DOCUMENT_DESC& Document, string& strOutError)
{
	m_bValtanBossPatternTransformHistoryRequired = true;
	m_bValtanBossPatternTransformHistoryActive = false;
	m_strValtanBossPatternPreviewEffectAssetId = Document.strEffectAssetId;
	m_strValtanBossPatternAnchorSlotId.clear();
	m_strValtanBossPatternBoneName.clear();
	m_fValtanBossPatternAnimationDurationSeconds = 0.f;
	m_ValtanBossPatternPoseBinding = {};

	if (!Matches_ValtanExactHistoryBinding(Binding.strBindingId, Binding.strEffectAssetId, Document.strEffectAssetId) ||
		Binding.strRuntimeClipName.empty() || Binding.strRuntimeBoneName.empty() ||
		CAnimationTargetService::Resolve_AssetName() != VALTAN_ANIMATION_ASSET_NAME ||
		1u != m_SynchronizedAnimationClips.size() || 0u != m_iSynchronizedAnimationClipIndex ||
		m_SynchronizedAnimationClips.front().strClipName != Binding.strRuntimeClipName ||
		0u == m_iSynchronizedAnimationTargetGeneration ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		strOutError = "Valtan 420633 transform history target identity is invalid.";
		return false;
	}

	if (!CEffectDocumentCodec::Validate_Drawable(Document, strOutError))
	{
		return false;
	}

	size_t iFollowCarrierCount = 0u;
	EFFECT_TRANSFORM_DESC SocketLocalTransform{};
	bool_t bHasSocketLocalTransform = false;

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (!Element.bVisible || !Is_EffectElementAuthoringExecutionTarget(Element))
		{
			continue;
		}

		// Baked edges own their animation geometry in the validated document;
		// only source-follow carriers need the live B_EffectRoot pose history.
		if (Element.RuntimeCarrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::ANIMATION_TRAIL_BAKED_EDGE_V1 ||
			Element.RuntimeCarrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::LIGHT_BAKED_EDGE_ATTACHMENT_V1)
		{
			continue;
		}

		const EFFECT_ACTION_CUE_ATTACHMENT_DESC& Attachment = Element.ActionCueAttachment;

		if (!Attachment.bEnabled || !Attachment.bFollow || Attachment.strRuntimeAnchorSlotId.empty() ||
			Attachment.strRuntimeBoneName != Binding.strRuntimeBoneName)
		{
			strOutError = "Valtan 420633 visible carrier lost its exact follow attachment.";
			return false;
		}

		if (m_strValtanBossPatternAnchorSlotId.empty())
		{
			m_strValtanBossPatternAnchorSlotId = Attachment.strRuntimeAnchorSlotId;
			m_strValtanBossPatternBoneName = Attachment.strRuntimeBoneName;
			SocketLocalTransform = Attachment.SocketLocalTransform;
			bHasSocketLocalTransform = true;
		}
		else if (
			m_strValtanBossPatternAnchorSlotId != Attachment.strRuntimeAnchorSlotId ||
			m_strValtanBossPatternBoneName != Attachment.strRuntimeBoneName ||
			0 != std::memcmp(&SocketLocalTransform, &Attachment.SocketLocalTransform, sizeof(EFFECT_TRANSFORM_DESC)))
		{
			strOutError = "Valtan 420633 visible follow carriers disagree on their anchor contract.";
			return false;
		}

		++iFollowCarrierCount;
	}

	if (0u == iFollowCarrierCount || !bHasSocketLocalTransform ||
		m_strValtanBossPatternAnchorSlotId != "B_EffectRoot" || m_strValtanBossPatternBoneName != "b_effectroot")
	{
		strOutError = "Valtan 420633 preview has an invalid B_EffectRoot follow-carrier count.";
		return false;
	}

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	// 판단 1. pModel의 멤버 Get_CurrentAnimIndex에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		strOutError = "Valtan 420633 preview model is unavailable.";
		return false;
	}

	const uint32_t iAnimationIndex = pModel->Get_CurrentAnimIndex();
	const char_t* pCurrentClip = pModel->Get_AnimationName(iAnimationIndex);

	if (nullptr == pCurrentClip || Binding.strRuntimeClipName != pCurrentClip)
	{
		strOutError = "Valtan 420633 preview clip identity changed.";
		return false;
	}

	const array<string, 1u> BoneNames = {m_strValtanBossPatternBoneName};
	CAnimationHistoricalPoseBinding StagedBinding;

	if (!CAnimationTargetService::Prepare_HistoricalPoseBinding(
			m_iSynchronizedAnimationTargetGeneration,
			iAnimationIndex,
			BoneNames,
			StagedBinding) ||
		1u != StagedBinding.Get_BoneCount())
	{
		strOutError = "Valtan 420633 b_effectroot historical pose binding failed.";
		return false;
	}

	const f32_t fDurationSeconds = StagedBinding.Get_DurationSeconds();

	// 판단 2. fDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fDurationSeconds) || fDurationSeconds <= 0.f)
	{
		strOutError = "Valtan 420633 animation duration is invalid.";
		return false;
	}

	m_ValtanBossPatternPoseBinding = std::move(StagedBinding);
	m_ValtanBossPatternSocketLocalTransform = SocketLocalTransform;
	m_fValtanBossPatternAnimationDurationSeconds = fDurationSeconds;
	m_bValtanBossPatternTransformHistoryActive = true;
	strOutError.clear();

	return true;
}

// 호출 위치 · CEffect_Tool::Seek_ValtanBossPatternTransformHistory
// 입력 fEffectSampleTimeSeconds로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutSample로 옮긴다.
bool_t CEffect_Tool::Build_ValtanBossPatternTransformSample(
	const f32_t fEffectSampleTimeSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample, string& strOutError) const
{
	// 판단 1. fEffectSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bValtanBossPatternTransformHistoryRequired || !m_bValtanBossPatternTransformHistoryActive ||
		!m_ValtanBossPatternPoseBinding.Is_Valid() || 1u != m_ValtanBossPatternPoseBinding.Get_BoneCount() ||
		m_strValtanBossPatternPreviewEffectAssetId.empty() || m_strValtanBossPatternAnchorSlotId != "B_EffectRoot" ||
		m_strValtanBossPatternBoneName != "b_effectroot" || !std::isfinite(fEffectSampleTimeSeconds) ||
		fEffectSampleTimeSeconds < 0.f || !std::isfinite(m_fValtanBossPatternAnimationDurationSeconds) ||
		m_fValtanBossPatternAnimationDurationSeconds <= 0.f ||
		m_iSynchronizedAnimationTargetGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
		CAnimationTargetService::Resolve_AssetName() != VALTAN_ANIMATION_ASSET_NAME)
	{
		strOutError = "Valtan 420633 historical transform sample identity is invalid.";
		return false;
	}

	ANIMATION_HISTORICAL_POSE_SAMPLE PoseSample;
	const f32_t fAnimationSampleTimeSeconds = std::clamp(
		fEffectSampleTimeSeconds,
		0.f,
		(std::min)(m_fValtanBossPatternAnimationDurationSeconds, m_ValtanBossPatternPoseBinding.Get_DurationSeconds()));

	if (!CAnimationTargetService::Sample_HistoricalPose(
			m_ValtanBossPatternPoseBinding,
			fAnimationSampleTimeSeconds,
			PoseSample) ||
		1u != PoseSample.BoneCombinedMatrices.size())
	{
		strOutError = "Valtan 420633 b_effectroot historical sampling failed.";
		return false;
	}

	EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC AnchorBuild;
	AnchorBuild.RawBone = PoseSample.BoneCombinedMatrices.front();

	// 판단 2. m_ValtanProductPreview의 멤버 Cue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ValtanProductPreview.has_value())
	{
		strOutError = "Valtan 420633 cue scale policy is unavailable.";
		return false;
	}

	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue = m_ValtanProductPreview->Cue;
	float4x4_t EffectiveOwnerRoot{};
	float4x4_t CueRoot{};

	if (!CEffectPresentationService::Build_CueScalePolicyAnchor(
			Cue.eScalePolicy,
			Cue.vWorldScale,
			PoseSample.RootWorld,
			EffectiveOwnerRoot) ||
		!CEffectPresentationService::Build_CueScalePolicyRoot(
			Cue.LocalTransform,
			Cue.eScalePolicy,
			Cue.vWorldScale,
			PoseSample.RootWorld,
			CueRoot))
	{
		strOutError = "Valtan 420633 cue scale policy transform is invalid.";
		return false;
	}

	AnchorBuild.OwnerWorld = EffectiveOwnerRoot;
	float4x4_t BoneWorld{};

	// 판단 3. XMLoadFloat4x4도 BoneWorld를 사용하므로 먼저 Build_SourceBoneAnchorWorld의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!CEffectPresentationService::Build_SourceBoneAnchorWorld(AnchorBuild, BoneWorld))
	{
		strOutError = "Valtan 420633 b_effectroot import transform is invalid.";
		return false;
	}

	const EFFECT_TRANSFORM_DESC& Local = m_ValtanBossPatternSocketLocalTransform;
	const matrix_t SocketLocal = XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
								 XMMatrixRotationRollPitchYaw(
									 XMConvertToRadians(Local.vRotationDegrees.x),
									 XMConvertToRadians(Local.vRotationDegrees.y),
									 XMConvertToRadians(Local.vRotationDegrees.z)) *
								 XMMatrixTranslation(Local.vPosition.x, Local.vPosition.y, Local.vPosition.z);
	float4x4_t AnchorWorld{};

	XMStoreFloat4x4(&AnchorWorld, SocketLocal * XMLoadFloat4x4(&BoneWorld));

	EFFECT_FIXED_STEP_TRANSFORM_SAMPLE Staged;
	Staged.RootWorld = CueRoot;
	Staged.SourceAnchorWorlds.emplace(m_strValtanBossPatternAnchorSlotId, AnchorWorld);
	OutSample = std::move(Staged);
	strOutError.clear();

	return true;
}

// 직접 호출 · CEffect_Tool::Update_EffectTool_WorldPreview(Effect_Tool.cpp)
// fEffectSampleTimeSeconds, TransformProvider, strOutError를 pObject->Set_SampleTimeWithTransformHistory에 넘긴다.
bool_t CEffect_Tool::Seek_ValtanBossPatternTransformHistory(
	const shared_ptr<CEffectObject>& pObject, const f32_t fEffectSampleTimeSeconds, string& strOutError) const
{
	// 판단 1. pObject의 멤버 Set_SampleTimeWithTransformHistory에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pObject || !m_bValtanBossPatternTransformHistoryRequired ||
		!m_bValtanBossPatternTransformHistoryActive)
	{
		strOutError = "Valtan 420633 exact transform history is unavailable.";
		return false;
	}

	const VALTAN_HISTORY TransformProvider{*this};

	return pObject->Set_SampleTimeWithTransformHistory(fEffectSampleTimeSeconds, TransformProvider, strOutError);
}

// m_strValtanBossPatternPreviewEffectAssetId, m_strValtanBossPatternAnchorSlotId, m_strValtanBossPatternBoneName를 비우고 m_bValtanBossPatternTransformHistoryActive 값을 false로 되돌린다.
void CEffect_Tool::Reset_ValtanBossPatternTransformHistory()
{
	m_ValtanBossPatternPoseBinding = {};
	m_ValtanBossPatternSocketLocalTransform = {};
	m_strValtanBossPatternPreviewEffectAssetId.clear();
	m_strValtanBossPatternAnchorSlotId.clear();
	m_strValtanBossPatternBoneName.clear();
	m_fValtanBossPatternAnimationDurationSeconds = 0.f;
	m_bValtanBossPatternTransformHistoryRequired = false;
	m_bValtanBossPatternTransformHistoryActive = false;
}

bool CEffect_Tool::Report_ReconstructionFailure(const shared_ptr<CEffectObject>& pObject, const string& Reason)
{
	pObject->Set_Playing(false);
	pObject->Set_Visible(false);
	Set_SynchronizedAnimationPaused(true);
	Reset_SynchronizedAnimationSequence();
	Reset_ReconstructedSourceRuntimeTimeline();
	m_bReconstructedSourceRuntimeActive = false;
	m_Preview.bPlaying = false;
	m_Preview.bPreviewVisibleRequested = false;
	m_Preview.strStatus = Reason;

	return false;
}

// 직접 호출 · CEffect_Tool::Update_EffectTool_PreviewTarget(Effect_Tool.cpp)
// 재구성 원본 미리보기의 시각을 동기 애니메이션과 맞추고 변환 이력과 함께 고정 스텝으로 샘플링한다. 정지·반복·종료·렌더 실패 상태를 처리한다.
bool_t CEffect_Tool::Update_ReconstructedSourceRuntimeTimeline(const f32_t fTimeDelta)
{
	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	// 판단 1. pObject의 멤버 Is_RenderFailureIsolated에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pObject || !m_bReconstructedSourceRuntimeActive)
	{
		m_bReconstructedSourceRuntimeActive = false;
		Reset_ReconstructedSourceRuntimeTimeline();
		return false;
	}

	if (pObject->Is_RenderFailureIsolated())
	{
		return Report_ReconstructionFailure(pObject, pObject->Get_Status());
	}

	if (!pObject->Is_ReconstructedSourceRuntimeActive())
	{
		m_bReconstructedSourceRuntimeActive = false;
		Reset_ReconstructedSourceRuntimeTimeline();
		return false;
	}

	const SOURCE_HISTORY TransformProvider{*this};

	/* Tool previews are clocked only from the bound animation.  Keeping the
	   Object's autonomous update disabled prevents the same wall-clock delta
	   from being consumed by both the Level and the Effect Tool. */
	pObject->Set_Playing(false);

	if (m_bReconstructedSourceRuntimeStartPending)
	{
		/* Force the model's zero pose to refresh without exposing an unpaused
		   Engine update to the cache-build delta. */
		Seek_SynchronizedAnimationSequence(0.f);
		Set_SynchronizedAnimationPaused(true);
		f32_t fVisibleAnimationTimeSeconds = 0.f;

		if (!Try_ResolveSynchronizedAnimationTime(fVisibleAnimationTimeSeconds) ||
			std::abs(fVisibleAnimationTimeSeconds) > 1.0e-5f)
		{
			return Report_ReconstructionFailure(
				pObject,
				"Artist F visible animation could not commit synchronized time zero.");
		}

		/* The expensive prepared-cache frame has already passed through Engine
		   update while both participants were paused.  Publish an exact zero frame
		   before allowing the animation clock to advance. */
		string Error;

		if (!pObject->Set_SampleTimeWithTransformHistory(0.f, TransformProvider, Error))
		{
			return Report_ReconstructionFailure(pObject, "Artist F zero-frame history sample failed: " + Error);
		}

		if (std::abs(pObject->Get_PreviewFixedStepClockSeconds()) > 1.0e-6)
		{
			return Report_ReconstructionFailure(
				pObject,
				"Artist F zero-frame effect clock diverged from animation time zero.");
		}

		m_Preview.fTimeSeconds = 0.f;
		m_fReconstructedSourceRuntimeClockSeconds = 0.f;
		m_bReconstructedSourceRuntimeStartPending = false;
		pObject->Set_Visible(m_Preview.bPreviewVisibleRequested);
		Set_SynchronizedAnimationPaused(!m_Preview.bPlaying);
		m_Preview.strStatus = m_Preview.bPlaying
								  ? "Artist Core F (33) is running from synchronized time zero; Product remains OFF."
								  : "Artist Core F (33) is paused at synchronized time zero; Product remains OFF.";
		return true;
	}

	if (m_bReconstructedSourceRuntimeNaturalTailActive)
	{
		const f32_t fTailDelta = std::isfinite(fTimeDelta) ? std::clamp(fTimeDelta, 0.f, 0.1f) : 0.f;

		if (m_Preview.bPlaying && fTailDelta > 0.f)
		{
			string Error;

			if (!pObject->Advance_PreviewWithTransformHistory(fTailDelta, TransformProvider, Error))
			{
				return Report_ReconstructionFailure(pObject, "Artist F Natural Stop anchor history failed: " + Error);
			}

			m_fReconstructedSourceRuntimeTailSeconds += fTailDelta;
		}

		if (pObject->Is_Finished())
		{
			m_bReconstructedSourceRuntimeNaturalTailActive = false;
			m_Preview.bPlaying = false;
			m_Preview.strStatus = "Artist Core F (33) Natural Stop tail completed; Product remains OFF.";
		}

		return true;
	}

	f32_t fAnimationTimeSeconds = 0.f;

	if (!Try_ResolveSynchronizedAnimationTime(fAnimationTimeSeconds))
	{
		return Report_ReconstructionFailure(
			pObject,
			"Artist F preview stopped: synchronized animation time is unavailable.");
	}

	fAnimationTimeSeconds = std::clamp(fAnimationTimeSeconds, 0.f, m_Preview.fDurationSeconds);

	const f32_t fPreviousTimeSeconds = m_fReconstructedSourceRuntimeClockSeconds;
	const bool_t bTimelineWrapped = fAnimationTimeSeconds + 0.0001f < fPreviousTimeSeconds;

	string Error;

	if (bTimelineWrapped)
	{
		if (!pObject->Set_SampleTimeWithTransformHistory(fAnimationTimeSeconds, TransformProvider, Error))
		{
			return Report_ReconstructionFailure(pObject, "Artist F loop history replay failed: " + Error);
		}
	}
	else if (m_Preview.bPlaying && fAnimationTimeSeconds > fPreviousTimeSeconds)
	{
		if (!pObject->Advance_PreviewWithTransformHistory(
				fAnimationTimeSeconds - fPreviousTimeSeconds,
				TransformProvider,
				Error))
		{
			return Report_ReconstructionFailure(pObject, "Artist F fixed-step anchor history failed: " + Error);
		}
	}

	const f64_t fEffectClockSeconds = pObject->Get_PreviewFixedStepClockSeconds();

	if (!std::isfinite(fEffectClockSeconds) ||
		std::abs(fEffectClockSeconds - static_cast<f64_t>(fAnimationTimeSeconds)) > 1.0e-5)
	{
		return Report_ReconstructionFailure(pObject, "Artist F effect clock diverged from its animation clock.");
	}

	m_Preview.fTimeSeconds = fAnimationTimeSeconds;
	m_fReconstructedSourceRuntimeClockSeconds = fAnimationTimeSeconds;

	if (m_Preview.bPlaying && !m_Preview.bLoop && fAnimationTimeSeconds + 0.0001f >= m_Preview.fDurationSeconds)
	{
		Set_SynchronizedAnimationPaused(true);
		m_bReconstructedSourceRuntimeNaturalTailActive = !pObject->Is_Finished();
		m_fReconstructedSourceRuntimeTailSeconds = 0.f;

		if (m_bReconstructedSourceRuntimeNaturalTailActive)
		{
			m_Preview.strStatus =
				"Artist F animation reached its synchronized end; Natural Stop particle tail is running.";
		}
		else
		{
			m_Preview.bPlaying = false;
			m_Preview.strStatus = "Artist Core F (33) reached its synchronized end and completed; Product remains OFF.";
		}
	}

	return true;
}

// 직접 호출 · CEffect_Tool::Stage_RuntimeOccurrenceTuningPreview(Effect_Tool_OccurrenceAuthoring.cpp)
// false 값을 m_Preview.bPlaying에 기록한다.
bool_t CEffect_Tool::Seek_ReconstructedSourceRuntimeTimeline(const f32_t fSampleTimeSeconds)
{
	const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock();

	// 판단 1. fSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == pObject || !m_bReconstructedSourceRuntimeActive || !std::isfinite(fSampleTimeSeconds))
	{
		return false;
	}

	const f32_t fClampedTime = std::clamp(fSampleTimeSeconds, 0.f, m_Preview.fDurationSeconds);
	const SOURCE_HISTORY TransformProvider{*this};
	string Error;

	/* History replay is validated and committed before the visible model seek.
	   Internal fixed steps never seek or mutate the live animation cursor. */
	if (!pObject->Set_SampleTimeWithTransformHistory(fClampedTime, TransformProvider, Error))
	{
		m_Preview.strStatus = "Artist F synchronized history seek failed: " + Error;
		return false;
	}

	if (std::abs(pObject->Get_PreviewFixedStepClockSeconds() - static_cast<f64_t>(fClampedTime)) > 1.0e-5)
	{
		m_Preview.strStatus = "Artist F synchronized history seek produced a divergent effect clock.";
		return false;
	}

	m_Preview.bPlaying = false;
	m_bReconstructedSourceRuntimeStartPending = false;
	m_bReconstructedSourceRuntimeNaturalTailActive = false;
	m_fReconstructedSourceRuntimeTailSeconds = 0.f;
	m_Preview.fTimeSeconds = fClampedTime;
	m_fReconstructedSourceRuntimeClockSeconds = fClampedTime;
	pObject->Set_Playing(false);
	Seek_SynchronizedAnimationSequence(fClampedTime);
	Set_SynchronizedAnimationPaused(true);
	f32_t fVisibleAnimationTimeSeconds = 0.f;

	if (!Try_ResolveSynchronizedAnimationTime(fVisibleAnimationTimeSeconds) ||
		std::abs(fVisibleAnimationTimeSeconds - fClampedTime) > 1.0e-4f)
	{
		pObject->Set_Visible(false);
		Reset_SynchronizedAnimationSequence();
		Reset_ReconstructedSourceRuntimeTimeline();
		m_bReconstructedSourceRuntimeActive = false;
		m_Preview.bPlaying = false;
		m_Preview.bPreviewVisibleRequested = false;
		m_Preview.strStatus = "Artist F visible animation seek diverged from the effect clock.";
		return false;
	}

	pObject->Set_Visible(m_Preview.bPreviewVisibleRequested);
	m_Preview.strStatus = "Artist Core F (33) sampled from the synchronized animation clock; Product remains OFF.";

	return true;
}

// m_fReconstructedSourceRuntimeTailSeconds를 0.f로 되돌린다.
void CEffect_Tool::Reset_ReconstructedSourceRuntimeTimeline()
{
	m_bReconstructedSourceRuntimeStartPending = false;
	m_bReconstructedSourceRuntimeNaturalTailActive = false;
	m_fReconstructedSourceRuntimeClockSeconds = 0.f;
	m_fReconstructedSourceRuntimeTailSeconds = 0.f;
}

NS_END

NS_BEGIN(EffectToolDetail)

static void Add_SourceAnchorRequest(vector<TOOL_SOURCE_ANCHOR_REQUEST>& Requests, TOOL_SOURCE_ANCHOR_REQUEST Request)
{
	if (Request.strRuntimeAnchorSlotId.empty() ||
		(Request.eOrientation != Client::EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW &&
		 Request.strRuntimeBoneName.empty()))
	{
		return;
	}

	const auto Existing =
		ranges::find(Requests, Request.strRuntimeAnchorSlotId, &TOOL_SOURCE_ANCHOR_REQUEST::strRuntimeAnchorSlotId);

	// 판단 1. Requests의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 Requests에 결과를 추가한다.
	if (Existing == Requests.end())
	{
		Requests.push_back(std::move(Request));
	}
}

// Requests 항목을 strRuntimeAnchorSlotId 값의 오름차순으로 정렬한다.
vector<TOOL_SOURCE_ANCHOR_REQUEST> Collect_ToolSourceAnchorRequests(const Client::EFFECT_DOCUMENT_DESC& Document)
{
	vector<TOOL_SOURCE_ANCHOR_REQUEST> Requests;

	for (const Client::EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (Element.bVisible && Element.ActionCueAttachment.bEnabled && Element.ActionCueAttachment.bFollow &&
			Element.ActionCueAttachment.strModelCueId.empty())
		{
			Add_SourceAnchorRequest(
				Requests,
				{Element.ActionCueAttachment.strRuntimeAnchorSlotId,
				 Element.ActionCueAttachment.strRuntimeBoneName,
				 Element.ActionCueAttachment.SocketLocalTransform,
				 Element.ActionCueAttachment.eOrientation,
				 Client::CEffectPresentationService::Requires_SourceBoneImportScaleNormalization(
					 Document.strEffectAssetId,
					 Element.ActionCueAttachment.strRuntimeAnchorSlotId)});
		}
	}

	ranges::sort(Requests, {}, &TOOL_SOURCE_ANCHOR_REQUEST::strRuntimeAnchorSlotId);

	return Requests;
}

// Document.Elements의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
static bool Has_VisibleCueAttachment(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Element.bVisible && Element.ActionCueAttachment.bEnabled && Element.ActionCueAttachment.bFollow &&
		   (Element.ActionCueAttachment.eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW ||
			Element.ActionCueAttachment.eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW);
}

bool_t Has_RequiredSourceFollowAttachments(const Client::EFFECT_DOCUMENT_DESC& Document)
{
	return std::any_of(Document.Elements.begin(), Document.Elements.end(), Has_VisibleCueAttachment);
}

// pTransform가 null인 경우 false를 반환한다.
bool Try_ResolveToolAttachmentOwnerWorld(float4x4_t& OutWorld)
{
	const auto pBoss = Client::CAnimationTargetService::Resolve_Boss();
	const auto pCharacter = Client::CAnimationTargetService::Resolve_Character();
	const auto pTargetModel = Client::CAnimationTargetService::Resolve_Model();

	// 판단 1. pBoss의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if ((nullptr != pBoss && pBoss->Get_BodyModel() != pTargetModel) ||
		(nullptr == pBoss && (nullptr == pCharacter || pCharacter->Get_BodyModel() != pTargetModel)))
	{
		return false;
	}

	const auto pTransform =
		nullptr != pBoss ? pBoss->Get_Transform() : (nullptr != pCharacter ? pCharacter->Get_Transform() : nullptr);

	// 판단 2. pTransform의 멤버 Get_WorldMatrixPtr에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pTransform)
	{
		return false;
	}

	OutWorld = *pTransform->Get_WorldMatrixPtr();

	return true;
}

// eOrientation 값이 Client::EFFECT_ATTACHMENT_ORIENTATION::BONE와 다른 경우 false를 반환한다. AnchorBuild, OutWorld를 Client::CEffectPresentationService::Build_SourceBoneAnchorWorld에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool Build_ToolValtanSourceAnchorWorld(
	const float4x4_t& RawBone,
	const float4x4_t& SampledOwnerRoot,
	const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
	const float3_t& WorldScale,
	const float4x4_t& ActualOwnerWorld,
	const Client::EFFECT_ATTACHMENT_ORIENTATION eOrientation,
	float4x4_t& OutWorld)
{
	if (eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW)
	{
		return Client::CEffectPlayback::Build_OwnerYawBoneAnchorWorld(
			RawBone,
			SampledOwnerRoot,
			ActualOwnerWorld,
			OutWorld);
	}

	// 판단 1. 소유자 yaw와 본의 기저는 다른 좌표에서 만들어진다. 본을 사용할 때만 배율 정책에 따른 앵커를 구성한 뒤 원본 본의 월드 변환을 계산한다.
	if (eOrientation != Client::EFFECT_ATTACHMENT_ORIENTATION::BONE)
	{
		return false;
	}

	float4x4_t EffectiveOwnerRoot{};

	if (!Client::CEffectPresentationService::Build_CueScalePolicyAnchor(
			eScalePolicy,
			WorldScale,
			SampledOwnerRoot,
			EffectiveOwnerRoot))
	{
		return false;
	}

	Client::EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC AnchorBuild;
	AnchorBuild.RawBone = RawBone;
	AnchorBuild.OwnerWorld = EffectiveOwnerRoot;

	return Client::CEffectPresentationService::Build_SourceBoneAnchorWorld(AnchorBuild, OutWorld);
}

// Local.vRotationDegrees.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool Try_ResolveToolCameraAnchorWorld(const Client::EFFECT_TRANSFORM_DESC& Local, float4x4_t& OutWorld)
{
	const float4x4_t* pCameraWorld = Engine::CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW);

	if (nullptr == pCameraWorld)
	{
		return false;
	}

	const matrix_t CameraWorld = XMLoadFloat4x4(pCameraWorld);
	const float fDeterminant = XMVectorGetX(XMMatrixDeterminant(CameraWorld));

	// 판단 1. fDeterminant가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (XMMatrixIsNaN(CameraWorld) || XMMatrixIsInfinite(CameraWorld) || !std::isfinite(fDeterminant) ||
		std::abs(fDeterminant) < 1.0e-12f)
	{
		return false;
	}

	const matrix_t SocketLocal = XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
								 XMMatrixRotationRollPitchYaw(
									 XMConvertToRadians(Local.vRotationDegrees.x),
									 XMConvertToRadians(Local.vRotationDegrees.y),
									 XMConvertToRadians(Local.vRotationDegrees.z)) *
								 XMMatrixTranslation(Local.vPosition.x, Local.vPosition.y, Local.vPosition.z);

	XMStoreFloat4x4(&OutWorld, SocketLocal * CameraWorld);

	return true;
}

bool Resolve_ToolSourceAnchorWorlds(
	const Client::EFFECT_DOCUMENT_DESC& Document,
	const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW* pValtanCue,
	unordered_map<string, float4x4_t>& OutWorlds,
	string& strOutError)
{
	OutWorlds.clear();

	const vector<TOOL_SOURCE_ANCHOR_REQUEST> Requests = Collect_ToolSourceAnchorRequests(Document);
	OutWorlds.reserve(Requests.size());
	shared_ptr<Engine::CModel> pValtanModel;
	float4x4_t SampledValtanOwnerRoot{};
	float4x4_t ActualOwnerWorld{};
	const bool_t bNeedsOwnerYaw =
		(ranges::find(
			 Requests,
			 Client::EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW,
			 &TOOL_SOURCE_ANCHOR_REQUEST::eOrientation) != Requests.end());

	if (bNeedsOwnerYaw && !Try_ResolveToolAttachmentOwnerWorld(ActualOwnerWorld))
	{
		strOutError = "owner_yaw attachment requires the actual preview owner transform.";
		return false;
	}

	const bool_t bNeedsImportScaleNormalization =
		ranges::any_of(Requests, &TOOL_SOURCE_ANCHOR_REQUEST::bNormalizeSourceImportScale);

	if ((nullptr != pValtanCue || bNeedsOwnerYaw || bNeedsImportScaleNormalization) && !Requests.empty())
	{
		pValtanModel = Client::CAnimationTargetService::Resolve_Model();

		// 판단 1. pValtanModel의 멤버 Has_Bone에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pValtanModel || !Client::CAnimationTargetService::Resolve_RootTransform(&SampledValtanOwnerRoot))
		{
			strOutError = "preview model cannot resolve the Valtan cue owner root.";
			return false;
		}
	}

	bool_t bAllResolved = true;

	for (const TOOL_SOURCE_ANCHOR_REQUEST& Request : Requests)
	{
		if (Request.eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
		{
			float4x4_t CameraAnchorWorld{};

			// 판단 2. OutWorlds.emplace도 CameraAnchorWorld를 사용하므로 먼저 Try_ResolveToolCameraAnchorWorld의 결과를 확인한다.
			// 이 항목은 건너뛴다.
			if (!Try_ResolveToolCameraAnchorWorld(Request.SocketLocalTransform, CameraAnchorWorld))
			{
				strOutError = "camera_view requires the actual invertible scene view.";
				bAllResolved = false;
				continue;
			}

			OutWorlds.emplace(Request.strRuntimeAnchorSlotId, CameraAnchorWorld);
			continue;
		}

		float4x4_t BoneAnchorWorld{};
		const bool_t bUsesRawBone = nullptr != pValtanCue || Request.bNormalizeSourceImportScale ||
									Request.eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW;
		const bool_t bResolved =
			bUsesRawBone ? (nullptr != pValtanModel && pValtanModel->Has_Bone(Request.strRuntimeBoneName.c_str()))
						 : Client::CAnimationTargetService::Resolve_AnchorTransform(
							   Request.strRuntimeBoneName.c_str(),
							   &BoneAnchorWorld);

		if (!bResolved)
		{
			if (strOutError.empty())
			{
				strOutError = "preview model cannot resolve source slot '" + Request.strRuntimeAnchorSlotId +
							  "' from bone '" + Request.strRuntimeBoneName + "'.";
			}

			bAllResolved = false;
			continue;
		}

		if (bUsesRawBone)
		{
			float4x4_t RawBone{};

			XMStoreFloat4x4(&RawBone, pValtanModel->Get_BoneMatrix(Request.strRuntimeBoneName.c_str()));

			// Source-restored sockets stay on the actual scaled boss/weapon.
			// The cue's arena scale remains reserved for snapshot-root Effects.
			const bool_t bSourceRestore = Document.strEffectAssetId.starts_with("effect.valtan.action.") &&
										  Document.strEffectAssetId.ends_with(".full.restore");

			if (Request.bNormalizeSourceImportScale && (nullptr == pValtanCue || bSourceRestore) &&
				Request.eOrientation == Client::EFFECT_ATTACHMENT_ORIENTATION::BONE)
			{
				Client::EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC AnchorBuild;
				AnchorBuild.RawBone = RawBone;
				AnchorBuild.OwnerWorld = SampledValtanOwnerRoot;

				if (!Client::CEffectPresentationService::Build_SourceBoneAnchorWorld(AnchorBuild, BoneAnchorWorld))
				{
					strOutError =
						"Source follow bone does not match its admitted import scale: " + Request.strRuntimeBoneName;
					bAllResolved = false;
					continue;
				}
			}
			else if (!Build_ToolValtanSourceAnchorWorld(
						 RawBone,
						 SampledValtanOwnerRoot,
						 nullptr != pValtanCue ? pValtanCue->eScalePolicy
											   : Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE,
						 nullptr != pValtanCue ? pValtanCue->vWorldScale : float3_t{1.f, 1.f, 1.f},
						 ActualOwnerWorld,
						 Request.eOrientation,
						 BoneAnchorWorld))
			{
				if (strOutError.empty())
				{
					strOutError = "preview model cannot normalize the Valtan source bone '" +
								  Request.strRuntimeBoneName + "' with its cue scale policy.";
				}

				bAllResolved = false;
				continue;
			}
		}

		const Client::EFFECT_TRANSFORM_DESC& Local = Request.SocketLocalTransform;
		const matrix_t SocketLocal = XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
									 XMMatrixRotationRollPitchYaw(
										 XMConvertToRadians(Local.vRotationDegrees.x),
										 XMConvertToRadians(Local.vRotationDegrees.y),
										 XMConvertToRadians(Local.vRotationDegrees.z)) *
									 XMMatrixTranslation(Local.vPosition.x, Local.vPosition.y, Local.vPosition.z);
		float4x4_t World{};

		XMStoreFloat4x4(&World, SocketLocal * XMLoadFloat4x4(&BoneAnchorWorld));
		OutWorlds.emplace(Request.strRuntimeAnchorSlotId, World);
	}

	if (bAllResolved)
	{
		strOutError.clear();
	}

	return bAllResolved;
}

// fYawDegrees가 유한하지 않은 경우 false를 반환한다. fYawDegrees 값을 인자 fOutYawDegrees에 기록한다.
bool_t Try_ExtractPlanarYawDegrees(const float4x4_t& Root, f32_t& fOutYawDegrees)
{
	const f32_t fForwardLength = std::sqrt(Root._31 * Root._31 + Root._33 * Root._33);

	// 판단 1. Root._31가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(Root._31) || !std::isfinite(Root._33) || !std::isfinite(fForwardLength) ||
		fForwardLength <= 1.0e-6f)
	{
		return false;
	}

	const f32_t fYawDegrees = XMConvertToDegrees(std::atan2(Root._31, Root._33));

	if (!std::isfinite(fYawDegrees))
	{
		return false;
	}

	fOutYawDegrees = fYawDegrees;

	return true;
}

// DirectX의 단위 행렬을 4×4 저장형으로 변환해 초기 변환값으로 제공한다.
float4x4_t Identity_Matrix()
{
	float4x4_t Result{};

	XMStoreFloat4x4(&Result, XMMatrixIdentity());

	return Result;
}

NS_END
