#include "WaterpangActor.h"
#include "Part_Equipment.h"
#include "MaharakaWaterpangPresentation.h"
#include "GameInstance.h"
#include "Model.h"
#include "Transform.h"

NS_BEGIN(Client)

// device, context를 기반 클래스 CActorObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CWaterpangActor::CWaterpangActor(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
	: CActorObject(device, context)
{
}

// 복제된 배우의 모델과 Transform이 준비된 뒤 한 번만 장식 파츠를 만든다.
bool_t CWaterpangActor::Prepare_WaterGun(const uint32_t prototypeLevelIndex)
{
	// 판단 1. 이미 만든 파츠는 같은 배우에 다시 연결하지 않는다.
	if (m_pWaterGun)
	{
		return true;
	}

	if (!m_pModelCom || !m_pTransformCom || !m_pModelCom->Has_Bone("bip001-r-hand"))
	{
		return false;
	}

	CPart_Equipment::PART_EQUIPMENT_DESC desc{};
	desc.pParentMatrix = m_pTransformCom->Get_WorldMatrixPtr();
	desc.iPrototypeLevelIndex = prototypeLevelIndex;
	desc.strModelTag = CMaharakaWaterpangPresentation::WATER_GUN_PROTOTYPE_TAG;
	desc.strShaderTag = TEXT("Prototype_Component_Shader_VtxMeshBinary");
	desc.pSkeletonModel = m_pModelCom;
	desc.pSocketBoneName = "bip001-r-hand";
	desc.iHiddenMeshMask = 1u << 1; // 플레이어 파츠와 동일하게 미복원 반투명 메시를 숨긴다.

	auto part = std::dynamic_pointer_cast<CPart_Equipment>(
		CGameInstance::Get().Clone_Prototype(prototypeLevelIndex, TEXT("Prototype_GameObject_Part_Equipment"), &desc));

	// 판단 2. 원본 애니메이션의 손 본에 상대적인 소품 변환을 설정해야 파츠를 공개할 수 있다.
	// NPC 모델의 사전 배율까지 적용된 본 기준은 0.01 m다. 기존 오프셋에 단위 변환을 더 하지 않는다.
	if (!part ||
		!part->Set_SocketTransform({.112383735f, .040912395f, -.019941085f}, {-20.648280f, 41.948665f, 11.908303f}))
	{
		return false;
	}

	part->Set_Visible(false);
	m_pWaterGun = std::move(part);

	return true;
}

void CWaterpangActor::Set_WaterGunArmed(bool_t armed)
{
	m_bWaterGunArmed = armed;
}

void CWaterpangActor::Update_LatePresentation(f32_t fTimeDelta)
{
	// 판단 1. 파츠를 숨기는 프레임에도 가시성 변경을 전달한다.
	if (!m_pWaterGun)
	{
		return;
	}

	m_pWaterGun->Set_Visible(m_bWaterGunArmed);

	if (!m_bWaterGunArmed)
	{
		return;
	}

	// 이번 자세가 확정된 뒤 소켓을 갱신해야 손과 소품이 같은 프레임에 움직인다.
	Require_ImmediateAnimationPose();
	m_pWaterGun->Update(fTimeDelta);
	m_pWaterGun->Update_Late(fTimeDelta);
}

// 등록 단계는 unique_ptr, 성공한 Clone만 Layer의 shared 소유권으로 전달한다.
unique_ptr<CWaterpangActor> CWaterpangActor::Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	auto instance = unique_ptr<CWaterpangActor>(new CWaterpangActor(device, context));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize_Prototype()))
	{
		MSG_BOX("Failed to create CWaterpangActor");
		return nullptr;
	}

	return instance;
}

// 배우의 공통 초기화를 통과한 복제본만 호출자에게 돌려준다.
shared_ptr<CPrototype> CWaterpangActor::Clone(void* argument)
{
	auto instance = shared_ptr<CWaterpangActor>(new CWaterpangActor(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize(argument)))
	{
		// 임시 clone의 component/부착물은 RAII로 정리되고 기존 prototype은 보존한다.
		MSG_BOX("Failed to clone CWaterpangActor");
		return nullptr;
	}

	return instance;
}

NS_END
