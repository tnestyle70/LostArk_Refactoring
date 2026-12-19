#pragma once

#include "Client_Defines.h"
#include "SkeletalAfterimage.h"
// float4x4_t and the anchor query's math types come from here; the target
// contract used to be pointer-only and did not need it.
#include "Engine_Defines.h"

NS_BEGIN(Engine)
class CModel;
NS_END

NS_BEGIN(Client)

class CCharacter;
class CValtan;
class CPart_Body;

enum class ANIMATION_BONE_TARGET : uint8_t
{
	BODY,
	WEAPON
};

// Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Render에서 지역 선언에 쓰고, KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Make_Pivot에서 매개변수로 받는다.
struct ANIMATION_MODEL_TARGET_VIEW final
{
	shared_ptr<Engine::CModel> Model;
	float4x4_t BoneRoot{};
	float4x4_t TargetRoot{};
};

class CAnimationHistoricalPoseBinding final
{
public:
	// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 CEffect_Tool::Build_ValtanBossPatternTransformSample
	// m_Model.expired()의 참·거짓을 반전해 반환한다.
	bool_t Is_Valid() const
	{
		return !m_Model.expired();
	}
	// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 CEffect_Tool::Build_ValtanBossPatternTransformSample
	// m_BoneIndices의 원소 수를 반환한다.
	size_t Get_BoneCount() const
	{
		return m_BoneIndices.size();
	}
	// 이 객체에 저장된 m_iAnimationIndex 값을 반환한다.
	uint32_t Get_AnimationIndex() const
	{
		return m_iAnimationIndex;
	}
	// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 CEffect_Tool::Build_ValtanBossPatternTransformSample
	// 이 객체에 저장된 m_fDurationSeconds(초) 값을 반환한다.
	f32_t Get_DurationSeconds() const
	{
		return m_fDurationSeconds;
	}

private:
	friend class CAnimationTargetService;
	weak_ptr<Engine::CModel> m_Model;
	vector<uint32_t> m_BoneIndices;
	uint64_t m_iTargetGeneration = 0u;
	uint32_t m_iAnimationIndex = UINT32_MAX;
	/* Empty keeps the original current-clip binding contract. */
	string m_strExplicitClipName;
	f32_t m_fTickRate = 0.f;
	f32_t m_fDurationTicks = 0.f;
	f32_t m_fDurationSeconds = 0.f;
};

// Effect_Tool_TransformHistory.cpp의 CEffect_Tool::Build_ValtanBossPatternTransformSample에서 지역 선언에 쓰는 형식이다.
struct ANIMATION_HISTORICAL_POSE_SAMPLE final
{
	float4x4_t RootWorld{};
	vector<float4x4_t> BoneCombinedMatrices;
};

// The active scene publishes an editable character. Animation tooling consumes
// this contract and never searches a level/layer/part/index by convention.
//
// Effect authoring reads the same contract: an effect that will ride a weapon
// socket needs that socket's live world transform, so the anchor query below is
// the only sanctioned way for a tool to place a preview on the target. Tools do
// not walk bones or layers themselves.
class CAnimationTargetService final
{
public:
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Commit_PlayerSpawn
	static void Bind(const shared_ptr<CCharacter>& character);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	static void Unbind(const shared_ptr<CCharacter>& character);
	// The preview body is parented to a matrix the preview owner fixes when the
	// asset is selected, so it is copied instead of aliased; a scene character
	// keeps moving and is read from its live transform on every query.
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset (assetName에 asset.pAssetName 전달)
	static void Bind_Preview(
		const shared_ptr<Engine::CModel>& model, const string& assetName, const float4x4_t& rootMatrix);
	/* Playable preview targets are complete CCharacter clones, not isolated
	   body models. Keeping the character here makes tool queries see the same
	   body/PartObject owner and live root transform as Character Select. */
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
	static void Bind_Preview(const shared_ptr<CCharacter>& character);
	/* Boss preview targets keep their complete product composition so model
	   playback, weapon sockets and effect anchors share one owner. */
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset (assetName에 asset.pAssetName 전달)
	static void Bind_Preview(const shared_ptr<CValtan>& valtan, const string& assetName);
	static void Unbind_Preview(const shared_ptr<Engine::CModel>& model);
	static void Unbind_Preview(const shared_ptr<CCharacter>& character);
	static void Unbind_Preview(const shared_ptr<CValtan>& valtan);
	// Clears a preview whose weak model may already have expired. This still
	// advances the generation so pending cross-tool transfers cannot bind to a
	// different target with the same asset name.
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Release
	static void Clear_Preview();

	// 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
	static void Bind_PreviewAfterimageParts(const shared_ptr<CPart_Body>& body, const shared_ptr<CPart_Body>& weapon);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Bind_ModelCueAnchorProvider 내부 람다
	static bool_t Resolve_PresentationAfterimageModels(
		uint32_t sourcePartType, vector<CSkeletalAfterimage::MODEL_VIEW>& views);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Try_PreviewMazeSkill (반환값을 character에 저장)
	static shared_ptr<CCharacter> Resolve_Character();
	/* Resolve_Character() prefers a selected playable preview. This accessor is
	   only for positioning a new preview beside the actual scene character. */
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset (반환값을 character에 저장)
	static shared_ptr<CCharacter> Resolve_SceneCharacter();
	/* The bound boss preview target, for Debug tooling that drives the boss
	   object itself. Null when the current target is not a boss. */
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	static shared_ptr<CValtan> Resolve_Boss();
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	static shared_ptr<Engine::CModel> Resolve_Model();
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Sync_AssetName (반환값을 assetName에 저장)
	static string Resolve_AssetName();
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	static uint64_t Resolve_TargetGeneration();
	// The preview owner supplies the actual attachment after its pose settles.
	// 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Synchronize_PreviewWeapon
	static void Bind_PreviewWeapon(
		const shared_ptr<Engine::CModel>& body, const shared_ptr<Engine::CModel>& weapon, const float4x4_t& weaponRoot);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_Preview (target에 ANIMATION_BONE_TARGET::WEAPON 전달)
	static bool_t Resolve_ModelTarget(ANIMATION_BONE_TARGET target, ANIMATION_MODEL_TARGET_VIEW& outView);

	// World matrix of the target's root. False when nothing is bound.
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Resolve_PreviewRoot
	static bool_t Resolve_RootTransform(float4x4_t* pOut);
	// World matrix of a named skeleton anchor on the current target. False when
	// nothing is bound or the target's skeleton has no such bone, so a caller
	// cannot mistake a missing anchor for the origin.
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Resolve_PreviewRoot
	static bool_t Resolve_AnchorTransform(const char_t* pAnchorSlotId, float4x4_t* pOut);

	/* Pins one target generation, current clip and ordered bone-name list.  The
	   resulting binding samples clip-local bone time without seeking the live
	   model. RootWorld is the current resolved actor/preview root at call time;
	   this contract does not fabricate historical moving-actor root poses. */
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Seek_WorldPreviewWithSourceAnchorHistory
	static bool_t Prepare_HistoricalPoseBinding(
		uint64_t iExpectedTargetGeneration,
		uint32_t iExpectedAnimationIndex,
		span<const string> BoneNames,
		CAnimationHistoricalPoseBinding& OutBinding);
	/* Pins an explicit clip on the same target without changing its current
	   animation. Multi-stage history uses clip-local time; each named clip is
	   sampled from rest without the unrelated live transition blend. */
	// 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Seek_WorldPreviewWithSourceAnchorHistory
	static bool_t Prepare_HistoricalClipPoseBinding(
		uint64_t iExpectedTargetGeneration,
		const string& strClipName,
		span<const string> BoneNames,
		CAnimationHistoricalPoseBinding& OutBinding);
	// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 CEffect_Tool::Build_ValtanBossPatternTransformSample
	static bool_t Sample_HistoricalPose(
		const CAnimationHistoricalPoseBinding& Binding,
		f32_t fAnimationLocalTimeSeconds,
		ANIMATION_HISTORICAL_POSE_SAMPLE& OutSample);

private:
	static bool_t Prepare_HistoricalPoseBindingForAnimation(
		uint64_t iExpectedTargetGeneration,
		uint32_t iExpectedAnimationIndex,
		const string& strExplicitClipName,
		span<const string> BoneNames,
		CAnimationHistoricalPoseBinding& OutBinding);
	static weak_ptr<CCharacter> s_Target;
	static weak_ptr<CCharacter> s_PreviewCharacter;
	static weak_ptr<CValtan> s_PreviewBoss;
	static weak_ptr<Engine::CModel> s_PreviewModel;
	static weak_ptr<Engine::CModel> s_PreviewWeaponModel;
	static weak_ptr<Engine::CModel> s_PreviewWeaponBody;
	static float4x4_t s_PreviewWeaponRoot;
	static string s_PreviewAssetName;
	static float4x4_t s_PreviewRootMatrix;
	static uint64_t s_TargetGeneration;
};

NS_END
