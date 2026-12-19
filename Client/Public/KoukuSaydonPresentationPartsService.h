#pragma once

// 보스·월드 시퀀스·미리보기가 공유하는 세이튼 모자·망치의 포즈·표시 대체·렌더링 함수 계약을 선언한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Engine)
class CModel;
class CShader;
NS_END

NS_BEGIN(Client)

class CWorldSequenceObject;
struct SAYDON_WEAPON_REPLACEMENT;
struct SAYDON_HAT_REPLACEMENT;
struct DEFERRED_EMISSIVE_OVERRIDE;

// 보스, 월드 시퀀스와 모델 미리보기가 같은 세이튼 모자/무기 pose를 소비한다.
// 특정 GameObject 역할의 생성이나 수명은 소유하지 않고 현재 표시 부품의 계산·억제만 공유한다.
class CKoukuSaydonPresentationPartsService final
{
public:
	// 몸체의 원본 재생 시간을 망치 클립으로 옮긴다. 대응 클립이 없으면 전달된 기본 pose를 유지한다.
	// 대표 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Synchronize_WeaponPose
	static void Synchronize_SaydonHammerPose(
		const shared_ptr<Engine::CModel>& body,
		const shared_ptr<Engine::CModel>& weapon,
		const vector<float4x4_t>& restPose);
	// 활성 WORLD 오브젝트가 등록을 소유하며, 해제·재사용 시 원래 망치 표시가 복원된다.
	// 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects (registration에 found->weaponReplacement 전달)
	static void Track_SaydonWeaponReplacement(
		shared_ptr<const SAYDON_WEAPON_REPLACEMENT>& registration,
		const shared_ptr<Engine::CModel>& body,
		const shared_ptr<CWorldSequenceObject>& object);
	// 대표 호출 위치 · Part_Body.cpp의 CPart_Body::Render_Pass
	static bool_t Is_SaydonHammerSuppressed(const shared_ptr<Engine::CModel>& body);
	// 쿠크세이튼 본체, 캐릭터 미리보기와 시퀀스가 같은 원본 모자를 사용한다.
	// 지원하지 않는 몸체는 S_FALSE를 반환하며, 로드 실패 시 기존 몸체와 출력 모델을 보존한다.
	// 대표 호출 위치 · Part_Body.cpp의 CPart_Body::Initialize
	// staged의 값을 출력 참조 outHat로 옮긴다.
	static HRESULT Prepare_SaydonHat(
		ComPtr<ID3D11Device> device,
		ComPtr<ID3D11DeviceContext> context,
		const shared_ptr<Engine::CModel>& body,
		shared_ptr<Engine::CModel>& outHat);
	// 대표 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Render_Afterimages
	static bool_t Try_GetSaydonHatWorld(
		const shared_ptr<Engine::CModel>& body, const float4x4_t& bodyWorld, float4x4_t& outWorld);
	// 대표 호출 위치 · Part_Body.cpp의 CPart_Body::Render_Pass
	static HRESULT Render_SaydonHat(
		const shared_ptr<Engine::CModel>& body,
		const shared_ptr<Engine::CModel>& hat,
		const shared_ptr<Engine::CShader>& shader,
		const float4x4_t& bodyWorld,
		uint32_t pass = 0u,
		bool_t nativeBinaryBasePass = false,
		bool_t shadow = false,
		const DEFERRED_EMISSIVE_OVERRIDE* combatPresentation = nullptr);
	// 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects (registration에 found->hatReplacement 전달)
	static void Track_SaydonHatReplacement(
		shared_ptr<const SAYDON_HAT_REPLACEMENT>& registration,
		const shared_ptr<Engine::CModel>& body,
		const shared_ptr<CWorldSequenceObject>& object);
	// 대표 호출 위치 · KoukuSaydonPresentationPartsService.cpp의 CKoukuSaydonPresentationPartsService::Render_SaydonHat
	static bool_t Is_SaydonHatSuppressed(const shared_ptr<Engine::CModel>& body);
};

NS_END
