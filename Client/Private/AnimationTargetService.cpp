#include "AnimationTargetService.h"
#include "Client_StdDefines.h"
#include "Character.h"
#include "Model.h"
#include "Valtan.h"
#include "Part_Body.h"

weak_ptr<Client::CCharacter> Client::CAnimationTargetService::s_Target;
weak_ptr<Client::CCharacter> Client::CAnimationTargetService::s_PreviewCharacter;
weak_ptr<Client::CValtan> Client::CAnimationTargetService::s_PreviewBoss;
weak_ptr<Engine::CModel> Client::CAnimationTargetService::s_PreviewModel;
weak_ptr<Engine::CModel> Client::CAnimationTargetService::s_PreviewWeaponModel;
weak_ptr<Engine::CModel> Client::CAnimationTargetService::s_PreviewWeaponBody;
float4x4_t Client::CAnimationTargetService::s_PreviewWeaponRoot;
string Client::CAnimationTargetService::s_PreviewAssetName;
float4x4_t Client::CAnimationTargetService::s_PreviewRootMatrix;
uint64_t Client::CAnimationTargetService::s_TargetGeneration = 1u;

static weak_ptr<Client::CPart_Body> s_AfterimagePreviewBody, s_AfterimagePreviewWeapon;
// 대표 호출 위치 · CAnimationTargetService::Bind
static void Advance_TargetGeneration(uint64_t& targetGeneration)
{
	// 판단 1. targetGeneration를 증가시키고 순환해 0이 되면 한 번 더 증가시켜 유효한 세대 번호를 유지한다.
	++targetGeneration;

	if (0u == targetGeneration)
	{
		++targetGeneration;
	}
}

NS_BEGIN(Client)
// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Commit_PlayerSpawn
// s_Target.lock() 값이 character와 같은 경우 이 단계에서 반환한다. character 값을 s_Target에 기록한다. s_Target에 lock를 전달한다.
void CAnimationTargetService::Bind(const shared_ptr<CCharacter>& character)
{
	// 판단 1. Advance_TargetGeneration 호출에 필요한 s_Target의 조건을 먼저 확인한다. s_Target.lock() == character인 경우에는 이
	// 호출을 끝낸다.
	if (s_Target.lock() == character)
	{
		return;
	}

	s_Target = character;
	Advance_TargetGeneration(s_TargetGeneration);
}

// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
// s_Target.lock() 값이 character와 다른 경우 이 단계에서 반환한다. s_Target에 보관한 참조를 해제한다. s_Target에 lock를 전달한다.
void CAnimationTargetService::Unbind(const shared_ptr<CCharacter>& character)
{
	// 판단 1. s_Target.reset 호출에 필요한 s_Target의 조건을 먼저 확인한다. s_Target.lock() != character인 경우에는 이 호출을 끝낸다.
	if (s_Target.lock() != character)
	{
		return;
	}

	s_Target.reset();
	Advance_TargetGeneration(s_TargetGeneration);
}

// 같은 모델과 에셋을 다시 고르면 루트 행렬만 갱신한다. 바인딩 대상이 바뀌면 미리보기 모델과 타깃 세대를 함께 갱신한다.
// 직접 호출 위치 · CCharacterPreviewPanel::Select_Asset(CharacterPreviewPanel.cpp), CCharacterPreviewPanel::Select_TargetAsset(CharacterPreviewPanel.cpp), CCharacterPreviewPanel::Set_PreviewScaleMultiplier(CharacterPreviewPanel.cpp).
void CAnimationTargetService::Bind_Preview(
	const shared_ptr<Engine::CModel>& model, const string& assetName, const float4x4_t& rootMatrix)
{
	// 판단 1. s_PreviewCharacter.reset 호출에 필요한 s_PreviewModel의 조건을 먼저 확인한다. s_PreviewModel.lock() == model
	// && s_PreviewAssetName == assetName인 경우에는 이 호출을 끝낸다.
	if (s_PreviewModel.lock() == model && s_PreviewAssetName == assetName)
	{
		/* Re-selecting the same asset may still have moved it, so the root is
		   refreshed without disturbing the generation the tools compare. */
		s_PreviewRootMatrix = rootMatrix;
		return;
	}

	s_PreviewCharacter.reset();
	s_PreviewBoss.reset();
	s_PreviewModel = model;
	s_PreviewWeaponModel.reset();
	s_PreviewWeaponBody.reset();
	s_PreviewAssetName = assetName;
	s_PreviewRootMatrix = rootMatrix;
	Advance_TargetGeneration(s_TargetGeneration);
}

// 캐릭터 본체 모델과 명세를 확인한 뒤 캐릭터 미리보기 대상으로 등록한다. 대상 변경은 타깃 세대에 반영한다.
// 직접 호출 위치 · CCharacterPreviewPanel::Select_Asset(CharacterPreviewPanel.cpp), CCharacterPreviewPanel::Select_TargetAsset(CharacterPreviewPanel.cpp).
void CAnimationTargetService::Bind_Preview(const shared_ptr<CCharacter>& character)
{
	if (nullptr == character || nullptr == character->Get_BodyModel() || nullptr == character->Get_Spec() ||
		nullptr == character->Get_Spec()->pAssetName)
	{
		return;
	}

	if (s_PreviewCharacter.lock() == character)
	{
		return;
	}

	s_PreviewBoss.reset();
	s_PreviewModel.reset();
	s_PreviewCharacter = character;
	s_PreviewWeaponModel.reset();
	s_PreviewWeaponBody.reset();
	s_PreviewAssetName = character->Get_Spec()->pAssetName;
	XMStoreFloat4x4(&s_PreviewRootMatrix, XMMatrixIdentity());
	Advance_TargetGeneration(s_TargetGeneration);
}

// 발탄 본체와 표현 루트 행렬을 얻은 뒤 보스 미리보기 대상으로 등록하고 타깃 세대를 갱신한다.
// 직접 호출 위치 · CAnimation_Tool::Start_ValtanPatternMasterPreview(Animation_Tool_ValtanPlayback.cpp), CCharacterPreviewPanel::Select_Asset(CharacterPreviewPanel.cpp), CEffect_Tool::Play_ValtanStageSequence(Effect_Tool_Valtan.cpp).
void CAnimationTargetService::Bind_Preview(const shared_ptr<CValtan>& valtan, const string& assetName)
{
	float4x4_t presentationRoot{};

	// 판단 1. s_PreviewCharacter.reset 호출은 Try_Get_PresentationRootMatrix 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두
	// 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (nullptr == valtan || nullptr == valtan->Get_BodyModel() || assetName.empty() ||
		!valtan->Try_Get_PresentationRootMatrix(&presentationRoot))
	{
		return;
	}

	if (s_PreviewBoss.lock() == valtan && s_PreviewAssetName == assetName)
	{
		return;
	}

	s_PreviewCharacter.reset();
	s_PreviewModel.reset();
	s_PreviewBoss = valtan;
	s_PreviewWeaponModel.reset();
	s_PreviewWeaponBody.reset();
	s_PreviewAssetName = assetName;
	XMStoreFloat4x4(&s_PreviewRootMatrix, XMMatrixIdentity());
	Advance_TargetGeneration(s_TargetGeneration);
}

// s_PreviewModel에 등록된 대상과 인자 model가 같은 경우만 미리보기를 해제한다.
void CAnimationTargetService::Unbind_Preview(const shared_ptr<Engine::CModel>& model)
{
	// 판단 1. 다른 대상으로 교체된 바인딩은 유지한다.
	if (s_PreviewModel.lock() == model)
	{
		Clear_Preview();
	}
}

// s_PreviewCharacter에 등록된 대상과 인자 character가 같은 경우만 미리보기를 해제한다.
void CAnimationTargetService::Unbind_Preview(const shared_ptr<CCharacter>& character)
{
	// 판단 1. 다른 대상으로 교체된 바인딩은 유지한다.
	if (s_PreviewCharacter.lock() == character)
	{
		Clear_Preview();
	}
}

// s_PreviewBoss에 등록된 대상과 인자 valtan가 같은 경우만 미리보기를 해제한다.
void CAnimationTargetService::Unbind_Preview(const shared_ptr<CValtan>& valtan)
{
	// 판단 1. 다른 대상으로 교체된 바인딩은 유지한다.
	if (s_PreviewBoss.lock() == valtan)
	{
		Clear_Preview();
	}
}

// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Release
// s_PreviewAssetName에 보관한 항목을 비운다.
void CAnimationTargetService::Clear_Preview()
{
	// 판단 1. s_AfterimagePreviewBody, s_AfterimagePreviewWeapon, s_PreviewCharacter의 참조를 해제한다.
	s_AfterimagePreviewBody.reset();
	s_AfterimagePreviewWeapon.reset();

	if (s_PreviewCharacter.expired() && s_PreviewBoss.expired() && s_PreviewModel.expired() &&
		s_PreviewAssetName.empty())
	{
		return;
	}

	s_PreviewCharacter.reset();
	s_PreviewBoss.reset();
	s_PreviewModel.reset();
	s_PreviewAssetName.clear();
	s_PreviewWeaponModel.reset();
	s_PreviewWeaponBody.reset();
	XMStoreFloat4x4(&s_PreviewRootMatrix, XMMatrixIdentity());
	Advance_TargetGeneration(s_TargetGeneration);
}

// 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
// body 값을 s_AfterimagePreviewBody에 기록한다.
void CAnimationTargetService::Bind_PreviewAfterimageParts(
	const shared_ptr<CPart_Body>& body, const shared_ptr<CPart_Body>& weapon)
{
	s_AfterimagePreviewBody = body;
	s_AfterimagePreviewWeapon = weapon;
}

// 호출 위치 · CEffectObject::Bind_ModelCueAnchorProvider(Effect_Object.cpp)
// part 값이 2u 초과인 경우 false를 반환한다. 입력 part와 views를 character->Collect_PresentationAfterimageModels에 전달한다.
bool_t CAnimationTargetService::Resolve_PresentationAfterimageModels(
	const uint32_t part, vector<CSkeletalAfterimage::MODEL_VIEW>& views)
{
	if (part > 2u)
	{
		return false;
	}

	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto character = s_PreviewCharacter.lock())
	{
		return character->Collect_PresentationAfterimageModels(part, views);
	}

	if (const auto model = s_PreviewModel.lock())
	{
		const auto body = s_AfterimagePreviewBody.lock();

		// 판단 2. body의 멤버 Get_AfterimageView에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!body || body->Get_Model() != model)
		{
			return false;
		}

		vector<CSkeletalAfterimage::MODEL_VIEW> staged;
		CSkeletalAfterimage::MODEL_VIEW view;

		if (part != 1u && body->Get_AfterimageView(view))
		{
			staged.push_back(view);
		}

		if (part != 0u)
		{
			if (const auto weapon = s_AfterimagePreviewWeapon.lock())
			{
				if (weapon->Get_AfterimageView(view))
				{
					staged.push_back(view);
				}
			}
		}

		views = std::move(staged);
		return true;
	}

	if (!s_PreviewBoss.expired() || !s_PreviewAssetName.empty())
	{
		return false;
	}

	const auto character = s_Target.lock();

	return character && character->Collect_PresentationAfterimageModels(part, views);
}

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Resolve_Character
shared_ptr<Client::CCharacter> CAnimationTargetService::Resolve_Character()
{
	// 판단 1. preview가 유효한 경우 preview를 반환한다.
	const shared_ptr<CCharacter> preview = s_PreviewCharacter.lock();

	if (nullptr != preview)
	{
		return preview;
	}

	return s_Target.lock();
}

// s_Target의 lock를 호출해 그 결과를 반환한다.
shared_ptr<Client::CCharacter> CAnimationTargetService::Resolve_SceneCharacter()
{
	return s_Target.lock();
}

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
// s_PreviewBoss의 lock를 호출해 그 결과를 반환한다.
shared_ptr<Client::CValtan> CAnimationTargetService::Resolve_Boss()
{
	return s_PreviewBoss.lock();
}

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
// 미리보기 캐릭터의 몸체, 미리보기 발탄의 몸체, 단독 미리보기 모델 순으로 찾고 없으면 현재 조작 캐릭터의 몸체 모델을 반환한다.
shared_ptr<Engine::CModel> CAnimationTargetService::Resolve_Model()
{
	const shared_ptr<CCharacter> previewCharacter = s_PreviewCharacter.lock();

	// 판단 1. previewCharacter의 참조를 얻은 경우에만 멤버 Get_BodyModel에 접근한다.
	if (nullptr != previewCharacter)
	{
		return previewCharacter->Get_BodyModel();
	}

	const shared_ptr<CValtan> previewBoss = s_PreviewBoss.lock();

	if (nullptr != previewBoss)
	{
		return previewBoss->Get_BodyModel();
	}

	const shared_ptr<Engine::CModel> preview = s_PreviewModel.lock();

	if (nullptr != preview)
	{
		return preview;
	}

	const shared_ptr<CCharacter> character = Resolve_Character();

	return nullptr == character ? nullptr : character->Get_BodyModel();
}

string CAnimationTargetService::Resolve_AssetName()
{
	const shared_ptr<CCharacter> previewCharacter = s_PreviewCharacter.lock();

	if (nullptr != previewCharacter && nullptr != previewCharacter->Get_Spec() &&
		nullptr != previewCharacter->Get_Spec()->pAssetName)
	{
		return previewCharacter->Get_Spec()->pAssetName;
	}

	// 판단 1. s_PreviewBoss.lock()가 유효한 경우 s_PreviewAssetName를 반환한다.
	if (nullptr != s_PreviewBoss.lock())
	{
		return s_PreviewAssetName;
	}

	if (nullptr != s_PreviewModel.lock())
	{
		return s_PreviewAssetName;
	}

	const shared_ptr<CCharacter> character = Resolve_Character();
	const CHARACTER_SPEC* spec = nullptr == character ? nullptr : character->Get_Spec();

	return nullptr == spec || nullptr == spec->pAssetName ? string{} : string{spec->pAssetName};
}

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
// s_TargetGeneration에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
uint64_t CAnimationTargetService::Resolve_TargetGeneration()
{
	return s_TargetGeneration;
}

// 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Synchronize_PreviewWeapon
// body 값을 s_PreviewWeaponBody에 기록한다.
void CAnimationTargetService::Bind_PreviewWeapon(
	const shared_ptr<Engine::CModel>& body, const shared_ptr<Engine::CModel>& weapon, const float4x4_t& weaponRoot)
{
	if (!body || Resolve_Model() != body)
	{
		return;
	}

	s_PreviewWeaponBody = body;
	s_PreviewWeaponModel = weapon;
	s_PreviewWeaponRoot = weaponRoot;
}

// 호출 위치 · CBoneAnimationWorkbench::Render_Viewport(BoneAnimationWorkbench_Viewport.cpp)
// 입력 target로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 outView로 옮긴다.
bool_t CAnimationTargetService::Resolve_ModelTarget(
	const ANIMATION_BONE_TARGET target, ANIMATION_MODEL_TARGET_VIEW& outView)
{
	ANIMATION_MODEL_TARGET_VIEW staged;

	// 판단 1. outView 갱신에 필요한 staged의 조건을 먼저 확인한다. !Resolve_RootTransform(&staged.TargetRoot)인 경우에는 false를
	// 반환한다.
	if (!Resolve_RootTransform(&staged.TargetRoot))
	{
		return false;
	}

	if (target == ANIMATION_BONE_TARGET::BODY)
	{
		staged.Model = Resolve_Model();
		staged.BoneRoot = staged.TargetRoot;
	}
	else if (target == ANIMATION_BONE_TARGET::WEAPON)
	{
		if (s_PreviewWeaponBody.lock() != Resolve_Model())
		{
			return false;
		}

		staged.Model = s_PreviewWeaponModel.lock();
		staged.BoneRoot = s_PreviewWeaponRoot;
	}
	else
	{
		return false;
	}

	if (!staged.Model)
	{
		return false;
	}

	outView = std::move(staged);

	return true;
}

// pOut가 유효해야 character.Try_Get_PresentationRootMatrix의 결과를 돌려준다. 조건이 맞지 않으면 false를 반환한다.
bool_t CAnimationTargetService::Resolve_RootTransform(float4x4_t* pOut)
{
	if (nullptr == pOut)
	{
		return false;
	}

	const shared_ptr<CCharacter> previewCharacter = s_PreviewCharacter.lock();

	// 판단 1. previewCharacter의 참조를 얻은 경우에만 멤버 Try_Get_PresentationRootMatrix에 접근한다.
	if (nullptr != previewCharacter)
	{
		return previewCharacter->Try_Get_PresentationRootMatrix(pOut);
	}

	const shared_ptr<CValtan> previewBoss = s_PreviewBoss.lock();

	if (nullptr != previewBoss)
	{
		return previewBoss->Try_Get_PresentationRootMatrix(pOut);
	}

	/* A selected preview body owns the target, so its fixed parent matrix wins
	   over the scene character exactly as Resolve_Model() prefers its model. */
	if (nullptr != s_PreviewModel.lock())
	{
		*pOut = s_PreviewRootMatrix;
		return true;
	}

	const shared_ptr<CCharacter> character = Resolve_Character();

	// 판단 2. character의 멤버 Try_Get_PresentationRootMatrix에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == character)
	{
		return false;
	}

	return character->Try_Get_PresentationRootMatrix(pOut);
}

// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Resolve_PreviewRoot
// 선택한 모델에서 앵커 슬롯의 본 행렬과 소유 루트 월드 행렬을 곱해 pOut에 기록한다. 인자·모델·본·루트 중 하나라도 없으면 실패한다.
bool_t CAnimationTargetService::Resolve_AnchorTransform(const char_t* pAnchorSlotId, float4x4_t* pOut)
{
	if (nullptr == pAnchorSlotId || '\0' == pAnchorSlotId[0] || nullptr == pOut)
	{
		return false;
	}

	const shared_ptr<Engine::CModel> model = Resolve_Model();

	// 판단 1. model의 멤버 Get_BoneMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == model || !model->Has_Bone(pAnchorSlotId))
	{
		return false;
	}

	float4x4_t root{};

	if (!Resolve_RootTransform(&root))
	{
		return false;
	}

	/* Same composition CPart_Equipment uses for a socketed piece: the bone
	   matrix already carries the animated pose, so it only needs the owner's
	   world matrix applied on top. */
	XMStoreFloat4x4(pOut, model->Get_BoneMatrix(pAnchorSlotId) * XMLoadFloat4x4(&root));

	return true;
}

// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Seek_WorldPreviewWithSourceAnchorHistory
// Prepare_HistoricalPoseBindingForAnimation에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CAnimationTargetService::Prepare_HistoricalPoseBinding(
	const uint64_t iExpectedTargetGeneration,
	const uint32_t iExpectedAnimationIndex,
	const span<const string> BoneNames,
	CAnimationHistoricalPoseBinding& OutBinding)
{
	return Prepare_HistoricalPoseBindingForAnimation(
		iExpectedTargetGeneration,
		iExpectedAnimationIndex,
		{},
		BoneNames,
		OutBinding);
}

// 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Seek_WorldPreviewWithSourceAnchorHistory
// Model가 null인 경우 false를 반환한다. 입력 iExpectedTargetGeneration와 iAnimationIndex, strClipName를 Prepare_HistoricalPoseBindingForAnimation에 전달한다.
bool_t CAnimationTargetService::Prepare_HistoricalClipPoseBinding(
	const uint64_t iExpectedTargetGeneration,
	const string& strClipName,
	const span<const string> BoneNames,
	CAnimationHistoricalPoseBinding& OutBinding)
{
	if (strClipName.empty() || strClipName.find('\0') != string::npos ||
		iExpectedTargetGeneration != Resolve_TargetGeneration())
	{
		return false;
	}

	const shared_ptr<Engine::CModel> Model = Resolve_Model();

	// 판단 1. Model의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Model)
	{
		return false;
	}

	uint32_t iAnimationIndex = UINT32_MAX;

	for (uint32_t i = 0u; i < Model->Get_NumAnimations(); ++i)
	{
		const char_t* pName = Model->Get_AnimationName(i);

		if (nullptr == pName || strClipName != pName)
		{
			continue;
		}

		if (iAnimationIndex != UINT32_MAX)
		{
			return false;
		}

		iAnimationIndex = i;
	}

	return iAnimationIndex != UINT32_MAX && Prepare_HistoricalPoseBindingForAnimation(
												iExpectedTargetGeneration,
												iAnimationIndex,
												strClipName,
												BoneNames,
												OutBinding);
}

// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 CEffect_Tool::Build_ValtanBossPatternTransformSample
// fTrackPositionTicks가 유한하지 않은 경우 false를 반환한다. Staged의 내용을 OutSample로 이동해 보관한다. Resolve_RootTransform에 &Staged.RootWorld를 인자로 전달한다.
bool_t CAnimationTargetService::Sample_HistoricalPose(
	const CAnimationHistoricalPoseBinding& Binding,
	const f32_t fAnimationLocalTimeSeconds,
	ANIMATION_HISTORICAL_POSE_SAMPLE& OutSample)
{
	// 판단 1. fAnimationLocalTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Binding.Is_Valid() || !std::isfinite(fAnimationLocalTimeSeconds) || fAnimationLocalTimeSeconds < 0.f ||
		fAnimationLocalTimeSeconds > Binding.m_fDurationSeconds || Binding.m_BoneIndices.empty() ||
		Binding.m_iTargetGeneration != Resolve_TargetGeneration())
	{
		return false;
	}

	const shared_ptr<Engine::CModel> Model = Binding.m_Model.lock();

	// 판단 2. Model의 멤버 Sample_CurrentAnimationBoneCombinedMatrices에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == Model || Resolve_Model() != Model || Binding.m_iAnimationIndex >= Model->Get_NumAnimations() ||
		(Binding.m_strExplicitClipName.empty() && Binding.m_iAnimationIndex != Model->Get_CurrentAnimIndex()))
	{
		return false;
	}

	ANIMATION_HISTORICAL_POSE_SAMPLE Staged;

	if (!Resolve_RootTransform(&Staged.RootWorld))
	{
		return false;
	}

	Staged.BoneCombinedMatrices.resize(Binding.m_BoneIndices.size());

	const f32_t fTrackPositionTicks =
		(std::min)(Binding.m_fDurationTicks, fAnimationLocalTimeSeconds * Binding.m_fTickRate);

	if (!std::isfinite(fTrackPositionTicks))
	{
		return false;
	}

	const bool_t bSampled = Binding.m_strExplicitClipName.empty() ? Model->Sample_CurrentAnimationBoneCombinedMatrices(
																		Binding.m_iAnimationIndex,
																		fTrackPositionTicks,
																		Binding.m_BoneIndices,
																		Staged.BoneCombinedMatrices)
																  : Model->Sample_AnimationBoneCombinedMatrices(
																		Binding.m_strExplicitClipName.c_str(),
																		fTrackPositionTicks,
																		Binding.m_BoneIndices,
																		Staged.BoneCombinedMatrices);

	if (!bSampled || Binding.m_iTargetGeneration != Resolve_TargetGeneration() || Resolve_Model() != Model)
	{
		return false;
	}

	OutSample = std::move(Staged);

	return true;
}

// 대표 호출 위치 · CAnimationTargetService::Prepare_HistoricalPoseBinding
// 입력 iExpectedTargetGeneration로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutBinding로 옮긴다.
bool_t CAnimationTargetService::Prepare_HistoricalPoseBindingForAnimation(
	const uint64_t iExpectedTargetGeneration,
	const uint32_t iExpectedAnimationIndex,
	const string& strExplicitClipName,
	const span<const string> BoneNames,
	CAnimationHistoricalPoseBinding& OutBinding)
{
	if (0u == iExpectedTargetGeneration || iExpectedTargetGeneration != Resolve_TargetGeneration() || BoneNames.empty())
	{
		return false;
	}

	const shared_ptr<Engine::CModel> Model = Resolve_Model();

	// 판단 1. Model의 멤버 Get_AnimationName에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == Model || (strExplicitClipName.empty() && iExpectedAnimationIndex != Model->Get_CurrentAnimIndex()) ||
		iExpectedAnimationIndex >= Model->Get_NumAnimations())
	{
		return false;
	}

	if (!strExplicitClipName.empty())
	{
		const char_t* pName = Model->Get_AnimationName(iExpectedAnimationIndex);

		if (nullptr == pName || strExplicitClipName != pName)
		{
			return false;
		}
	}

	CAnimationHistoricalPoseBinding Staged;
	Staged.m_Model = Model;
	Staged.m_iTargetGeneration = iExpectedTargetGeneration;
	Staged.m_iAnimationIndex = iExpectedAnimationIndex;
	Staged.m_strExplicitClipName = strExplicitClipName;
	Staged.m_BoneIndices.reserve(BoneNames.size());

	// 판단 2. Staged.m_BoneIndices에 넣을 값은 BoneNames의 각 항목에서 가져온다.
	for (const string& BoneName : BoneNames)
	{
		// 판단 2-1. 빈 이름로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (BoneName.empty())
		{
			return false;
		}

		const int32_t iBoneIndex = Model->Find_BoneIndex(BoneName.c_str());

		if (iBoneIndex < 0)
		{
			return false;
		}

		Staged.m_BoneIndices.push_back(static_cast<uint32_t>(iBoneIndex));
	}

	f32_t fTrackPosition = 0.f;

	if (!Model->Get_AnimationProgress(iExpectedAnimationIndex, fTrackPosition, Staged.m_fDurationTicks))
	{
		return false;
	}

	Staged.m_fTickRate = Model->Get_AnimationTickPerSecond(iExpectedAnimationIndex);

	// 판단 3. Staged.m_fTickRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(Staged.m_fTickRate) || Staged.m_fTickRate <= 0.f || !std::isfinite(Staged.m_fDurationTicks) ||
		Staged.m_fDurationTicks <= 0.f)
	{
		return false;
	}

	Staged.m_fDurationSeconds = Staged.m_fDurationTicks / Staged.m_fTickRate;

	if (!std::isfinite(Staged.m_fDurationSeconds) || Staged.m_fDurationSeconds <= 0.f ||
		iExpectedTargetGeneration != Resolve_TargetGeneration() || Resolve_Model() != Model)
	{
		return false;
	}

	OutBinding = std::move(Staged);

	return true;
}
NS_END
