#pragma once
#include "ActorObject.h"
NS_BEGIN(Client)
class CPart_Equipment;
// Server AI player의 NPC 외형과 물총 부착물만 소유한다. 이동 권위는 기존 player 복제에 있다.
class CWaterpangActor final : public CActorObject
{
private:
	CWaterpangActor(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

public:
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Create_WaterpangNpcPlayer (prototypeLevelIndex에 m_Desc.iPrototypeLevelIndex 전달)
	bool_t Prepare_WaterGun(uint32_t prototypeLevelIndex);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update_WaterpangNpcPlayer
	// armed 값을 m_bWaterGunArmed에 보관한다.
	void Set_WaterGunArmed(bool_t armed);

private:
	// 재정의하는 가상 함수 · CActorObject::Update_LatePresentation
	void Update_LatePresentation(f32_t delta) override;
	shared_ptr<CPart_Equipment> m_pWaterGun;
	bool_t m_bWaterGunArmed = false;

public:
	static unique_ptr<CWaterpangActor> Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	shared_ptr<CPrototype> Clone(void* argument) override;
};
NS_END
