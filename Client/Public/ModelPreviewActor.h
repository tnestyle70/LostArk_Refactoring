#pragma once
#include "ActorObject.h"
NS_BEGIN(Client)
// 도구가 소유하는 모델 preview이며 마을/몬스터/보스 동작을 소유하지 않는다.
class CModelPreviewActor final : public CActorObject
{
private:
	CModelPreviewActor(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

public:
	static unique_ptr<CModelPreviewActor> Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	shared_ptr<CPrototype> Clone(void* argument) override;
};
NS_END
