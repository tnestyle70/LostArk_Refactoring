#pragma once
#include "ActorObject.h"
NS_BEGIN(Client)
// 마을 배치와 상호작용 외형을 나타내는 구체 타입이다.
class CNpc final : public CActorObject
{
private:
	CNpc(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

private:
	// 재정의하는 가상 함수 · CActorObject::Supports_DeferredAnimationPose
	// NPC가 애니메이션 포즈 계산을 지연 처리할 수 있음을 액터의 포즈 갱신 경로에 알린다.
	bool_t Supports_DeferredAnimationPose() const override
	{
		return true;
	}

public:
	// 호출 위치 · Loading_Npc.cpp의 CLoading_Npc::Ensure_Prototypes
	static unique_ptr<CNpc> Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	shared_ptr<CPrototype> Clone(void* argument) override;
};
NS_END
