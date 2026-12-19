#include "ModelPreviewActor.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)
// device, context를 기반 클래스 CActorObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CModelPreviewActor::CModelPreviewActor(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
	: CActorObject(device, context)
{
}

// 등록 단계는 unique_ptr, 성공한 Clone만 Layer의 shared 소유권으로 전달한다.
unique_ptr<CModelPreviewActor> CModelPreviewActor::Create(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	auto instance = unique_ptr<CModelPreviewActor>(new CModelPreviewActor(device, context));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize_Prototype()))
	{
		MSG_BOX("Failed to create CModelPreviewActor");
		return nullptr;
	}

	return instance;
}

// 가상 호출 경로 · CActorObject::Clone(ActorObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
shared_ptr<CPrototype> CModelPreviewActor::Clone(void* argument)
{
	auto instance = shared_ptr<CModelPreviewActor>(new CModelPreviewActor(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize(argument)))
	{
		// 임시 clone의 component/부착물은 RAII로 정리되고 기존 prototype은 보존한다.
		MSG_BOX("Failed to clone CModelPreviewActor");
		return nullptr;
	}

	return instance;
}
NS_END
