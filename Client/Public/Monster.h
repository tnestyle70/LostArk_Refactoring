#pragma once

#include "Client_StdDefines.h"
#include "ActorObject.h"
NS_BEGIN(Client)

// 일반 몬스터의 일시 피격과 clip 종료 notify를 소유한다. 서버 AI는 소유하지 않는다.
class CMonster final : public CActorObject
{
private:
	CMonster(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

public:
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (levelIndex에 m_Desc.iLayerLevelIndex 전달)
	bool_t Schedule_ClipEndEffect(const string& effectAssetId, uint32_t levelIndex, const string& occurrenceId);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	bool_t Play_TransientNetworkAction(
		const char_t* clip,
		f32_t rate,
		f32_t durationSeconds,
		const char_t* returnClip,
		bool_t returnLoop,
		f32_t returnRate = 1.f,
		f32_t blendSeconds = 0.05f);

private:
	// 컴포넌트 준비와 렌더 제출은 CActorObject가 맡는다. 몬스터는 공통 애니메이션 단계 전후에만 개입한다.
	void Reset_AnimationPlayback(bool_t networkAction) override;
	void On_AnimationStarted(const char_t* clip, bool_t networkAction) override;
	void Before_AnimationUpdate(f32_t delta) override;
	void After_AnimationUpdate(f32_t delta) override;
	void Update_ClipEndEffect(f32_t frameDelta);
	void Arm_HitReactionSound(const char_t* clip);
	bool Matches_Model(string_view archetype) const;
	void Cancel_HitReactionSound();
	void Update_HitReactionSound();

	// 한 번 재생할 효과의 원본과 발생 ID를 따로 보관한다. 새 서버 동작이 오면 이전 예약을 취소한다.
	string m_strClipEndEffect, m_strClipEndEffectOccurrence;
	f32_t m_fClipEndEffectRemaining = 0.f;
	uint32_t m_iClipEndEffectLevel = ETOUI(LEVEL::END);
	f32_t m_fTransientActionRemainingSeconds = 0.f;
	string m_strTransientReturnClip;
	f32_t m_fTransientReturnPlaybackRate = 1.f;
	bool_t m_isTransientReturnLoop = true;
	uint32_t m_iPendingHitReactionSoundClip = UINT32_MAX;
	uint32_t m_iPendingHitReactionSoundEvent = UINT32_MAX;

public:
	static unique_ptr<CMonster> Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	shared_ptr<CPrototype> Clone(void* argument) override;
};
NS_END
