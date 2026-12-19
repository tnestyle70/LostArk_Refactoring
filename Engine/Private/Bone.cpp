// 본의 local 포즈와 계층 누적 행렬을 구현한다.
#include "Bone.h"
#include "Engine_StdDefines.h"
// aiNode의 이름·초기 행렬을 읽는다.
#include "Assimp/scene.h"

// 변환된 WModel 본의 parentIndex와 restLocal 계약을 소비한다.
#include "BinaryAsset/ModelAssetData.h"

NS_BEGIN(Engine)
// Create가 본 하나의 저장 공간을 만든 뒤 Initialize에 원본 노드 또는 바이너리 본을 넘겨 이름·부모 인덱스와 변환을 설정한다.
// 호출 위치 · Bone.cpp의 CBone::Create에서 CBone 인스턴스를 생성한다.
CBone::CBone()
{
}

// 모델이 마지막 CBone 참조를 놓을 때 이름과 자세 행렬이 함께 소멸한다. 부모는 인덱스로만 연결된다.
// 호출 위치 · Bone.cpp의 CBone::Create에서 만든 CBone의 소유 수명이 끝날 때 C++ 해제 경로가 소멸자를 호출한다.
CBone::~CBone()
{
}

// 애니메이션 채널 또는 모델의 명시 포즈 적용이 local 값만 교체한다.
// 호출 위치 · Animation.cpp의 CAnimation::Update_TransformationMatrix가 대상 본 인덱스의 CBone에 채널별 변환을 반영한다.
void CBone::Update_TransformationMatrix(fmatrix_t TransformationMatrix)
{
	XMStoreFloat4x4(&m_TransformationMatrix, TransformationMatrix);
}

// 모델 전환의 이전 포즈와 이번 포즈를 보간한다. 두 행렬 중 하나라도 분해되지 않으면 아무 행렬도 저장하지 않는다.
// 호출 위치 · Model.cpp의 CModel::Update_AnimBlend가 m_Bones의 각 본에 이전·현재 포즈 사이의 블렌드를 적용한다.
void CBone::Blend_TransformationMatrix(fmatrix_t FromMatrix, f32_t fWeight)
{
	vector_t vFromScale{}, vFromRotation{}, vFromTranslation{};
	vector_t vToScale{}, vToRotation{}, vToTranslation{};

	// 판단 1. 모델 전환의 이전 포즈와 이번 포즈를 보간한다. 두 행렬 중 하나라도 분해되지 않으면 아무 행렬도 저장하지 않는다.
	if (!XMMatrixDecompose(&vFromScale, &vFromRotation, &vFromTranslation, FromMatrix) ||
		!XMMatrixDecompose(&vToScale, &vToRotation, &vToTranslation, XMLoadFloat4x4(&m_TransformationMatrix)))
	{
		return;
	}

	// scale/translation은 선형, rotation은 quaternion slerp로 결합한다. combined 행렬은 다음 계층 갱신에서 다시 만든다.
	XMStoreFloat4x4(
		&m_TransformationMatrix,
		XMMatrixAffineTransformation(
			XMVectorLerp(vFromScale, vToScale, fWeight),
			XMVectorZero(),
			XMQuaternionSlerp(vFromRotation, vToRotation, fWeight),
			XMVectorLerp(vFromTranslation, vToTranslation, fWeight)));
}

// 모델이 부모→자식 순서로 호출한다. 루트에만 PreTransform을 곱하고 자식은 부모에 누적된 변환을 이어받는다.
// 호출 위치 · Model.cpp의 CModel::Pose_BonesFrom, Model.cpp의 CModel::Refresh_BoneCombinedMatrices
void CBone::Update_CombinedTransformationMatrix(const vector<shared_ptr<CBone>>& Bones, fmatrix_t PreTransformMatrix)
{
	// 판단 1. 모델이 부모→자식 순서로 호출한다. 루트에만 PreTransform을 곱하고 자식은 부모에 누적된 변환을 이어받는다.
	if (-1 == m_iParentBoneIndex)
	{
		XMStoreFloat4x4(&m_CombinedTransformationMatrix, XMLoadFloat4x4(&m_TransformationMatrix) * PreTransformMatrix);
	}

	else
	{
		XMStoreFloat4x4(
			&m_CombinedTransformationMatrix,
			XMLoadFloat4x4(&m_TransformationMatrix) *
				XMLoadFloat4x4(&Bones[m_iParentBoneIndex]->m_CombinedTransformationMatrix));
	}
}

// 모델의 Assimp 계층 순회가 정한 부모 index를 저장한다. local은 Assimp 행렬을 전치해 엔진 행렬 배치로 옮긴다.
// 호출 위치 · Bone.cpp의 CBone::Create.
HRESULT CBone::Initialize(const aiNode* pAINode, int32_t iParentBoneIndex)
{
	m_iParentBoneIndex = iParentBoneIndex;

	strcpy_s(m_szName, pAINode->mName.C_Str());

	memcpy(&m_TransformationMatrix, &pAINode->mTransformation, sizeof(float4x4_t));
	XMStoreFloat4x4(&m_TransformationMatrix, XMMatrixTranspose(XMLoadFloat4x4(&m_TransformationMatrix)));

	XMStoreFloat4x4(&m_CombinedTransformationMatrix, XMMatrixIdentity());

	return S_OK;
}

// 이름 검사 실패는 기존 본 값을 바꾸지 않는다. 성공 시 restLocal은 이미 엔진 형식이므로 다시 전치하지 않는다.
// 호출 위치 · Bone.cpp의 CBone::Create.
HRESULT CBone::Initialize(const MODEL_BONE_DATA& bone)
{
	// 판단 1. 이름 검사 실패는 기존 본 값을 바꾸지 않는다. 성공 시 restLocal은 이미 엔진 형식이므로 다시 전치하지 않는다.
	if (bone.name.empty() || bone.name.size() >= MAX_PATH)
	{
		return E_FAIL;
	}

	strcpy_s(m_szName, bone.name.c_str());
	m_iParentBoneIndex = bone.parentIndex;
	m_TransformationMatrix = bone.restLocal;
	XMStoreFloat4x4(&m_CombinedTransformationMatrix, XMMatrixIdentity());

	return S_OK;
}

// 새 본의 초기화가 실패하면 shared_ptr가 임시 객체를 정리한다.
// 대표 호출 위치 · Model.cpp의 CModel::Ready_Bones
shared_ptr<CBone> CBone::Create(const aiNode* pAINode, int32_t iParentBoneIndex)
{
	auto pInstance = shared_ptr<CBone>(new CBone());

	// 판단 1. 새 본의 초기화가 실패하면 shared_ptr가 임시 객체를 정리한다.
	if (FAILED(pInstance->Initialize(pAINode, iParentBoneIndex)))
	{
		MSG_BOX("Failed to Created : CBone");
		return nullptr;
	}

	return pInstance;
}

// 검증에 성공한 변환 모델 본만 호출자에게 넘긴다.
// 대표 호출 위치 · Model.cpp의 CModel::Ready_Bones
shared_ptr<CBone> CBone::Create(const MODEL_BONE_DATA& bone)
{
	auto pInstance = shared_ptr<CBone>(new CBone());

	// 판단 1. 검증에 성공한 변환 모델 본만 호출자에게 넘긴다.
	if (FAILED(pInstance->Initialize(bone)))
	{
		MSG_BOX("Failed to Created : CBone");
		return nullptr;
	}

	return pInstance;
}

// 본에는 외부 자원 소유 멤버가 없으므로 기본 복사로 독립 포즈를 만든다.
// 호출 위치 · Model.cpp의 CModel 복사 생성자가 원형의 m_Bones를 순회하면서 본마다 Clone을 호출한다.
shared_ptr<CBone> CBone::Clone()
{
	return shared_ptr<CBone>(new CBone(*this));
}
NS_END
