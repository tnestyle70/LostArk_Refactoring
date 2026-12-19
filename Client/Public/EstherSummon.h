#pragma once

#include "Client_StdDefines.h"
#include "ActorObject.h"
#include "NpcActionEffectCueDocument.h"
#include "Gameplay/EstherStrikeContract.h"
NS_BEGIN(Client)

// 에스더 소환의 cue와 음향 수명은 소환 객체가 소유하고 생성 Effect는 Level이 소유한다.
class CEstherSummon final : public CActorObject
{
public:
	static constexpr f32_t ESTHER_OUTLINE_WIDTH = 0.04f;
#ifdef _DEBUG
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatDebugVisibility (visible에 Visibility.bPlayerSkillHitGeometry 전달)
	// visible 값을 m_isSkillHitAreaDebugVisible에 보관한다.
	void Set_SkillHitAreaDebugVisible(bool_t visible)
	{
		m_isSkillHitAreaDebugVisible = visible;
	}
#endif
private:
	// 재정의하는 가상 함수 · CActorObject::Initialize_Presentation
	HRESULT Initialize_Presentation(const ACTOR_DESC& descriptor) override;
	// 재정의하는 가상 함수 · CActorObject::On_AnimationStarted
	void On_AnimationStarted(const char_t* clip, bool_t networkAction) override;
	// 재정의하는 가상 함수 · CActorObject::After_AnimationUpdate
	void After_AnimationUpdate(f32_t delta) override;
	// 재정의하는 가상 함수 · CActorObject::Submit_PresentationDebug
	void Submit_PresentationDebug(f32_t delta) override;
	// 재정의하는 가상 함수 · CActorObject::Render_Attachments
	HRESULT Render_Attachments() override;
	// 호출 위치 · EstherSummon.cpp의 CEstherSummon::On_AnimationStarted
	void Arm_ActionEffectCues(const char_t* pClipName);
	// 호출 위치 · EstherSummon.cpp의 CEstherSummon::After_AnimationUpdate
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_ActionEffectCues(f32_t fTimeDelta);
	/* Stops the cue sounds this NPC still owns for the current action
	occurrence. Cue Effects are level-owned and keep their authored lifetime
	after the NPC despawns. */
	// 대표 호출 위치 · EstherSummon.cpp의 CEstherSummon::~CEstherSummon
	void Release_ActionEffectCues();
	// 호출 위치 · EstherSummon.cpp의 CEstherSummon::Update_ActionEffectCues
	void Play_ActionEffectCueSound(
		const NPC_ACTION_EFFECT_CUE& cue, f32_t fDueSeconds, f32_t fAgeSeconds, NPC_ACTION_EFFECT_LIVE_CUE& live);
	f32_t m_fOutlineWidth = 0.f;
	float4_t m_vOutlineColor = {1.f, 1.f, 1.f, 1.f};
	NPC_ACTION_EFFECT_PLAYBACK_STATE m_NpcActionEffectState;
	string m_strNpcActionEffectArchetype;
	uint32_t m_iNpcActionEffectOccurrence = 0u;
	bool_t m_bNpcActionEffectTargetsQueued = false;
	/* Equal-weight avoid-repeat-1 over this NPC's action cue sounds, the same
	selection the native hit-reaction containers already use. */
	string m_strLastActionEffectSoundAsset;

#ifdef _DEBUG
	bool_t m_isSkillHitAreaDebugVisible = {false};
	const LostArk::Shared::EstherStrike::DEFINITION* m_pDebugEstherStrike = nullptr;
	const LostArk::Shared::EstherStrike::GUARD* m_pDebugEstherGuard = nullptr;
	const LostArk::Shared::EstherStrike::ZONE* m_pDebugEstherZone = nullptr;
	f32_t m_fDebugEstherStrikeAgeSeconds = 0.f;
	// 호출 위치 · EstherSummon.cpp의 CEstherSummon::Submit_PresentationDebug
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Draw_EstherStrikeDebug(f32_t fTimeDelta);
#endif

private:
	// 호출 위치 · EstherSummon.cpp의 CEstherSummon::Create
	CEstherSummon(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

public:
	~CEstherSummon() override;
	// 호출 위치 · Loading_Npc.cpp의 CLoading_Npc::Ensure_Prototypes
	static unique_ptr<CEstherSummon> Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	shared_ptr<CPrototype> Clone(void* argument) override;
};
NS_END
