#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Engine)
class CGameObject;
class CModel;
NS_END

NS_BEGIN(Client)

class CActorObject;
class CPart_Body;
class CValtan;

enum class EFFECT_V2_TARGET_KIND : uint8_t
{
	NONE,
	ACTOR,
	VALTAN,
	PREVIEW_BODY
};

// 보스·몬스터·NPC·소환·미리보기는 공통 표시 기반을 통해 본과 Transform을 제공한다.
// pKey는 런타임 검색 키일 뿐 소유권이 없고, 수명은 pOwner.lock()으로 확인한다.
// strArchetypeId는 카탈로그의 이펙트 바인딩 소유자이며 GameObject 종류와는 별개다.
// EstherSummon.cpp의 CEstherSummon::Arm_ActionEffectCues에서 지역 선언에 쓰고, EffectV2_Runtime.cpp의 CEffectV2Runtime::Tick에서 매개변수로 받는다.
struct EFFECT_V2_TARGET final
{
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 CEffectV2Runtime::Tick
	// EFFECT_V2_TARGET_KIND::NONE 값이 eKind와 다른 경우 그리고 pOwner가 만료되지 않은 경우 true를 반환한다.
	bool_t Is_Valid() const
	{
		return EFFECT_V2_TARGET_KIND::NONE != eKind && !pOwner.expired();
	}
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Despawn_Target
	// strArchetypeId에 보관한 항목을 비운다.
	void Reset()
	{
		eKind = EFFECT_V2_TARGET_KIND::NONE;
		pOwner.reset();
		pKey = nullptr;
		strArchetypeId.clear();
	}

	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Resolve_ModelReferenceTarget (pActor에 selected->actor 전달)
	static EFFECT_V2_TARGET From_Actor(const shared_ptr<CActorObject>& pActor);
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Update_Late
	static EFFECT_V2_TARGET From_Valtan(const shared_ptr<CValtan>& pValtan);
	EFFECT_V2_TARGET_KIND eKind = EFFECT_V2_TARGET_KIND::NONE;
	weak_ptr<Engine::CGameObject> pOwner;
	const Engine::CGameObject* pKey = nullptr;
	string strArchetypeId;
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Get_PreviewEffectTarget (strArchetypeId에 m_pPreviewAsset->pAssetName 전달)
	static EFFECT_V2_TARGET From_PreviewBody(const shared_ptr<CPart_Body>& pBody, string strArchetypeId);
};

/* BoneRoot maps CModel::Get_BoneMatrix into world space (ACTOR: owner world;
   Valtan: body visual root x owner world; preview body: body local x parent).
   YawBasis is the owner world for PIVOT_ROTATION::TARGET_YAW on every kind. */
// EffectV2_Runtime.cpp의 CEffectV2Runtime::Tick에서 지역 선언에 쓰고, EffectV2_Object.cpp의 CEffectV2Object::Resolve_TargetView에서 매개변수로 받는다.
struct EFFECT_V2_TARGET_VIEW final
{
	shared_ptr<Engine::CModel> pModel;
	float4x4_t BoneRoot{};
	float4x4_t YawBasis{};
	bool_t bHasPortalRushRoute = false;
	float4x4_t PortalRushStart{};
	float4x4_t PortalRushEnd{};
};

NS_END
