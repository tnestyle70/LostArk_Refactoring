#include "Model.h"
#include "Engine_StdDefines.h"
#include "ModelMaterialSource.h"
#include "Assimp/Importer.hpp"
#include "Assimp/postprocess.h"
#include "Assimp/scene.h"
#include "BinaryAsset/ModelDecoderRegistry.h"
#include "Animation.h"
#include "Bone.h"
#include "Mesh.h"
#include "Profiler.h"
#include "GameInstance.h"
#include <cctype>
#include <new>

// 원형은 파일에서 메시·재질·골격·클립을 준비한다. Clone은 공유 자원과 실행별 포즈의 소유권을 복사 생성자에서 나눈다.

// 대표 호출 위치 · Model.cpp의 CModel::Create
// Create가 받은 장치·컨텍스트를 CComponent에 연결한다. 모델 경로 또는 로드 설명자는 이후 Initialize_Prototype에서 소비한다.

NS_BEGIN(Engine)

CModel::CModel(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext) : CComponent{pDevice, pContext}
{
}

// Clone의 기본 복사 단계다. 공유 가능한 메시·재질은 참조를 유지하고 아래 본·애니메이션은 새 상태로 복제한다.
// 대표 호출 위치 · Model_Materials.cpp의 CModel::Create_MaterialVariant
CModel::CModel(const CModel& Prototype)
	: CComponent{Prototype}, m_pAIScene{Prototype.m_pAIScene}, m_eType{Prototype.m_eType},
	  m_bPrepareStaticMeshLod{Prototype.m_bPrepareStaticMeshLod}, m_pAuthoredStaticLod{Prototype.m_pAuthoredStaticLod},
	  m_fAuthoredStaticLodDistance{Prototype.m_fAuthoredStaticLodDistance}, m_iNumMeshes{Prototype.m_iNumMeshes},
	  m_Meshes{Prototype.m_Meshes}, m_pMaterialSource{Prototype.m_pMaterialSource},
	  m_PreTransformMatrix{Prototype.m_PreTransformMatrix},
	  m_bRetainOrderedStaticGeometry{Prototype.m_bRetainOrderedStaticGeometry},
	  m_pOrderedStaticGeometrySource{Prototype.m_pOrderedStaticGeometrySource},
	  m_StaticCluster{Prototype.m_StaticCluster}, m_StaticProxy{Prototype.m_StaticProxy},
	  m_StaticProxyAtlases{Prototype.m_StaticProxyAtlases}, m_StaticProxyMetadata{Prototype.m_StaticProxyMetadata},
	  m_OrderedStaticGeometry{Prototype.m_OrderedStaticGeometry},
	  m_iNextOrderedStaticGeometryHandle{Prototype.m_iNextOrderedStaticGeometryHandle},
	  m_iNumMaterials{Prototype.m_iNumMaterials}, m_Materials{Prototype.m_Materials} // , m_Bones { Prototype.m_Bones }
	  ,
	  m_BoneRestLocalTransforms{Prototype.m_BoneRestLocalTransforms}, m_iSkeletonHash{Prototype.m_iSkeletonHash},
	  m_iCurrentAnimIndex{Prototype.m_iCurrentAnimIndex},
	  m_iNumAnimations{Prototype.m_iNumAnimations} // , m_Animations { Prototype.m_Animations }
	  ,
	  m_AuthoredAnimationNames{Prototype.m_AuthoredAnimationNames}, m_isAnimLoop{Prototype.m_isAnimLoop},
	  m_isAnimPaused{Prototype.m_isAnimPaused}, m_fAnimationSpeed{Prototype.m_fAnimationSpeed},
	  m_iRootMotionBoneIndex{Prototype.m_iRootMotionBoneIndex},
	  m_iRootMotionVerticalAxis{Prototype.m_iRootMotionVerticalAxis},
	  m_vRootMotionRestTranslation{Prototype.m_vRootMotionRestTranslation},
	  m_vRootMotionUnscaledTranslation{Prototype.m_vRootMotionUnscaledTranslation},
	  m_fRootMotionVerticalScale{Prototype.m_fRootMotionVerticalScale}, m_bHasLocalBounds{Prototype.m_bHasLocalBounds},
	  m_vLocalBoundsMin{Prototype.m_vLocalBoundsMin}, m_vLocalBoundsMax{Prototype.m_vLocalBoundsMax},
	  m_bAnimationEnvelopeAttempted{Prototype.m_bAnimationEnvelopeAttempted},
	  m_fAnimationEnvelopeRadius{Prototype.m_fAnimationEnvelopeRadius},
	  m_bAnimationEnvelopeExternalPose{Prototype.m_bAnimationEnvelopeExternalPose},
	  m_bHasBindGeometryBounds{Prototype.m_bHasBindGeometryBounds},
	  m_vBindGeometryBoundsMin{Prototype.m_vBindGeometryBoundsMin},
	  m_vBindGeometryBoundsMax{Prototype.m_vBindGeometryBoundsMax},
	  m_bHasSelfConsistentUnauthenticatedGeometryMetadata{
		  Prototype.m_bHasSelfConsistentUnauthenticatedGeometryMetadata},
	  m_iGeometryFormatVersionMajor{Prototype.m_iGeometryFormatVersionMajor},
	  m_iGeometryFormatVersionMinor{Prototype.m_iGeometryFormatVersionMinor},
	  m_iGeometryChannelMask{Prototype.m_iGeometryChannelMask},
	  m_iGeometryEvidenceFlags{Prototype.m_iGeometryEvidenceFlags}, m_fGeometryPreScale{Prototype.m_fGeometryPreScale},
	  m_GeometryPayloadSha256{Prototype.m_GeometryPayloadSha256},
	  m_GeometryMetadataIdentitySha256{Prototype.m_GeometryMetadataIdentitySha256}
{
	// 판단 1. 본의 자세와 클립 재생 커서는 clone마다 독립이다. 원본 개수만큼 한 번 확보해 포인터 배열의 반복 재할당을 피한다.
	m_Bones.reserve(Prototype.m_Bones.size());

	for (const auto& pPrototype : Prototype.m_Bones)
	{
		m_Bones.push_back(pPrototype->Clone());
	}

	m_Animations.reserve(Prototype.m_Animations.size());

	for (const auto& pPrototype : Prototype.m_Animations)
	{
		m_Animations.push_back(pPrototype->Clone());
	}
}

// 모델의 마지막 소유자가 해제할 때 메시·재질·본·클립 컨테이너의 참조가 정리된다. 다른 모델이 공유하는 자원은 그 소유자에게 남는다.
// 호출 위치 · Model.cpp의 CModel::Create에서 만든 CModel의 소유 수명이 끝날 때 C++ 해제 경로가 소멸자를 호출한다.
CModel::~CModel()
{
}

void CModel::Set_AnimPaused(bool_t isPaused)
{
	m_isAnimPaused = isPaused;
}

void CModel::Clear_AnimationTransitionPose()
{
	m_bExplicitAnimationPose = false;
}

void CModel::Skip_Blend()
{
	m_fBlendDuration = 0.f;
	m_fBlendElapsed = 0.f;
}

// 호출 위치 · Model.cpp의 CModel::Initialize_Prototype
// 입력 모델의 메시별 정점·인덱스·본 연결을 런타임 CMesh 목록으로 준비한다. 실패한 메시를 완성된 모델로 넘기지 않는다.
HRESULT CModel::Ready_Meshes()
{
	m_iNumMeshes = m_pAIScene->mNumMeshes;

	// 판단 1. 입력 모델의 메시별 정점·인덱스·본 연결을 런타임 CMesh 목록으로 준비한다. 실패한 메시를 완성된 모델로 넘기지 않는다.
	for (size_t i = 0; i < m_iNumMeshes; i++)
	{
		if (MODEL::NONANIM == m_eType)
		{
			const aiMesh* pAIMesh = m_pAIScene->mMeshes[i];

			for (uint32_t vertexIndex = 0; vertexIndex < pAIMesh->mNumVertices; ++vertexIndex)
			{
				float3_t position{};

				memcpy(&position, &pAIMesh->mVertices[vertexIndex], sizeof(float3_t));
				Include_LocalPosition(
					XMVector3TransformCoord(XMLoadFloat3(&position), XMLoadFloat4x4(&m_PreTransformMatrix)));
			}
		}
		else if (MODEL::ANIM == m_eType)
		{
			const aiMesh* pAIMesh = m_pAIScene->mMeshes[i];

			for (uint32_t vertexIndex = 0; vertexIndex < pAIMesh->mNumVertices; ++vertexIndex)
			{
				float3_t position{};

				memcpy(&position, &pAIMesh->mVertices[vertexIndex], sizeof(float3_t));
				Include_BindGeometryPosition(
					XMVector3TransformCoord(XMLoadFloat3(&position), XMLoadFloat4x4(&m_PreTransformMatrix)));
			}
		}

		auto pMesh = CMesh::Create(
			m_pDevice,
			m_pContext,
			m_eType,
			m_pAIScene->mMeshes[i],
			m_Bones,
			XMLoadFloat4x4(&m_PreTransformMatrix));

		if (nullptr == pMesh)
		{
			return E_FAIL;
		}

		m_Meshes.push_back(pMesh);
	}

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Ready_BinaryModel
// 입력 모델의 메시별 정점·인덱스·본 연결을 런타임 CMesh 목록으로 준비한다. 실패한 메시를 완성된 모델로 넘기지 않는다.
HRESULT CModel::Ready_Meshes(const MODEL_ASSET_DATA& asset)
{
	// Engine::CProfilerScope loadScope(CGameInstance::Get().Get_Profiler(), "Model.Load.Meshes");
	m_iNumMeshes = static_cast<uint32_t>(asset.meshes.size());
	m_Meshes.reserve(m_iNumMeshes);

	for (const MODEL_MESH_DATA& mesh : asset.meshes)
	{
		if (MODEL::NONANIM == m_eType)
		{
			/* culling 경계는 복원한 모든 정점으로 구한다. 파일의 AABB는 검증용 import 정보이며 단독으로 가시성을 결정하지 않는다. */
			for (const VTXMESH& vertex : mesh.vertices)
			{
				Include_LocalPosition(
					XMVector3TransformCoord(XMLoadFloat3(&vertex.vPosition), XMLoadFloat4x4(&m_PreTransformMatrix)));
			}
		}
		else if (MODEL::ANIM == m_eType)
		{
			for (const VTXANIMMESH& vertex : mesh.skinnedVertices)
			{
				Include_BindGeometryPosition(
					XMVector3TransformCoord(XMLoadFloat3(&vertex.vPosition), XMLoadFloat4x4(&m_PreTransformMatrix)));
			}
		}

		auto pMesh =
			CMesh::Create(m_pDevice, m_pContext, m_eType, mesh, asset.skeleton, XMLoadFloat4x4(&m_PreTransformMatrix));

		if (nullptr == pMesh)
		{
			return E_FAIL;
		}

		// 판단 1. geometry cache는 첫 material variant의 family에 묶지 않는다. 모든 static
		// 원본에서 두 파생 IB를 준비하고 실제 draw 시 현재 material/변형 계약을 검사한다.
		// 실패/축약 불가 mesh는 원본 IB를 그대로 유지하며 Resources에는 쓰지 않는다.
		if (MODEL::NONANIM == m_eType && m_bPrepareStaticMeshLod)
		{
			const HRESULT lodResult = pMesh->Prepare_StaticLod(mesh, XMLoadFloat4x4(&m_PreTransformMatrix));

			if (FAILED(lodResult))
			{
				char message[192]{};

				sprintf_s(
					message,
					"[Engine][MeshLOD] optional index LOD unavailable hr=0x%08X; keeping original mesh\n",
					static_cast<uint32_t>(lodResult));
				OutputDebugStringA(message);
			}
		}

		m_Meshes.push_back(pMesh);
	}

	// 판단 2. 명시적으로 선택한 다중 submesh 이펙트만 원본 geometry를 보관하고 복제본끼리 공유한다.
	if (m_bRetainOrderedStaticGeometry && MODEL::NONANIM == m_eType && asset.meshes.size() > 1u)
	{
		try
		{
			m_pOrderedStaticGeometrySource = make_shared<const vector<MODEL_MESH_DATA>>(asset.meshes);
		}
		catch (const std::bad_alloc&)
		{
			return E_OUTOFMEMORY;
		}
		catch (const length_error&)
		{
			return E_OUTOFMEMORY;
		}
	}

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Initialize_Prototype
// 원본 골격을 부모 인덱스와 함께 런타임 본 배열로 구성해 포즈 평가가 부모부터 누적할 수 있게 한다.
HRESULT CModel::Ready_Bones(const aiNode* pAINode, int32_t iParentBoneIndex)
{
	auto pBone = CBone::Create(pAINode, iParentBoneIndex);

	// 판단 1. 원본 골격을 부모 인덱스와 함께 런타임 본 배열로 구성해 포즈 평가가 부모부터 누적할 수 있게 한다.
	if (nullptr == pBone)
	{
		return E_FAIL;
	}

	float4x4_t RestLocal{};

	//ResetLocal은 Bone의 원래 Matrix를 가지고 와서 언제 사용을 하려고 멤버 변수로 저장을 하는 것일까?
	XMStoreFloat4x4(&RestLocal, pBone->Get_TransformationMatrix());
	m_Bones.push_back(pBone);
	m_BoneRestLocalTransforms.push_back(RestLocal);

	int32_t iParentIndex = m_Bones.size() - 1;

	//재귀 함수를 통해서 DFS로 Node의 Children의 Bones를 준비한다.
	for (uint32_t i = 0; i < pAINode->mNumChildren; ++i)
	{
		Ready_Bones(pAINode->mChildren[i], iParentIndex);
	}

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Ready_BinaryModel
// 원본 골격을 부모 인덱스와 함께 런타임 본 배열로 구성해 포즈 평가가 부모부터 누적할 수 있게 한다.
HRESULT CModel::Ready_Bones(const MODEL_ASSET_DATA& asset)
{
	// Engine::CProfilerScope loadScope(CGameInstance::Get().Get_Profiler(), "Model.Load.Bones");
	m_Bones.reserve(asset.skeleton.bones.size());
	m_BoneRestLocalTransforms.reserve(asset.skeleton.bones.size());

	// 판단 1. 원본 골격을 부모 인덱스와 함께 런타임 본 배열로 구성해 포즈 평가가 부모부터 누적할 수 있게 한다.
	for (const MODEL_BONE_DATA& bone : asset.skeleton.bones)
	{
		auto pBone = CBone::Create(bone);

		if (nullptr == pBone)
		{
			return E_FAIL;
		}

		m_Bones.push_back(pBone);
		m_BoneRestLocalTransforms.push_back(bone.restLocal);
	}

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Initialize_Prototype
// 원본 클립들의 채널을 준비된 골격에 연결하고 모델의 애니메이션 목록으로 만든다.
HRESULT CModel::Ready_Animations()
{
	m_iNumAnimations = m_pAIScene->mNumAnimations;

	// 판단 1. 원본 클립들의 채널을 준비된 골격에 연결하고 모델의 애니메이션 목록으로 만든다.
	for (uint32_t i = 0; i < m_iNumAnimations; i++)
	{
		auto pAnimation = CAnimation::Create(m_pAIScene->mAnimations[i], m_Bones);

		if (nullptr == pAnimation)
		{
			return E_FAIL;
		}

		m_Animations.push_back(pAnimation);
	}

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Ready_BinaryModel
// 원본 클립들의 채널을 준비된 골격에 연결하고 모델의 애니메이션 목록으로 만든다.
HRESULT CModel::Ready_Animations(const MODEL_ASSET_DATA& asset)
{
	// Engine::CProfilerScope loadScope(CGameInstance::Get().Get_Profiler(), "Model.Load.Animations");
	m_iNumAnimations = static_cast<uint32_t>(asset.animations.size());
	m_Animations.reserve(m_iNumAnimations);

	// 판단 1. 원본 클립들의 채널을 준비된 골격에 연결하고 모델의 애니메이션 목록으로 만든다.
	for (const MODEL_ANIMATION_DATA& animation : asset.animations)
	{
		auto pAnimation = CAnimation::Create(animation, m_Bones);

		if (nullptr == pAnimation)
		{
			return E_FAIL;
		}

		m_Animations.push_back(pAnimation);
	}

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Initialize_Prototype
// 모델 파일 또는 로드 설명의 자산을 디코딩한 뒤 메시·재질·골격 등 런타임 자원을 구성하는 진입점이다.
HRESULT CModel::Ready_BinaryModel(const char_t* pModelFilePath)
{
	MODEL_ASSET_LOAD_DESC desc{};

	desc.meshPath = filesystem::path(pModelFilePath).lexically_normal();

	filesystem::path absolutePath = filesystem::absolute(desc.meshPath).lexically_normal();

	// 판단 1. 모델 파일 또는 로드 설명의 자산을 디코딩한 뒤 메시·재질·골격 등 런타임 자원을 구성하는 진입점이다.
	for (filesystem::path current = absolutePath.parent_path(); !current.empty(); current = current.parent_path())
	{
		if (L"Resources" == current.filename())
		{
			desc.assetRoot = current;
			break;
		}

		if (current == current.root_path())
		{
			break;
		}
	}

	return Ready_BinaryModel(desc);
}

// 대표 호출 위치 · Model.cpp의 CModel::Initialize_Prototype
// 모델 파일 또는 로드 설명의 자산을 디코딩한 뒤 메시·재질·골격 등 런타임 자원을 구성하는 진입점이다.
HRESULT CModel::Ready_BinaryModel(const MODEL_ASSET_LOAD_DESC& loadDesc)
{
	// Engine::CProfilerScope loadScope(CGameInstance::Get().Get_Profiler(), "Model.Load.Binary");
	MODEL_ASSET_DATA asset{};
	bool decoded = false;
	{
		// Engine::CProfilerScope decodeScope(CGameInstance::Get().Get_Profiler(), "Model.Load.Decode");
		decoded = CModelDecoderRegistry::Get().Decode(loadDesc, asset);
	}

	// 판단 1. 모델 파일 또는 로드 설명의 자산을 디코딩한 뒤 메시·재질·골격 등 런타임 자원을 구성하는 진입점이다.
	if (!decoded)
	{
		const MODEL_DECODE_REPORT report = CModelDecoderRegistry::Get().Get_LastReport();

		OutputDebugStringA(
			("[CModel] Binary decode failed for " + loadDesc.meshPath.string() + ": " + report.error + "\n").c_str());
		return E_FAIL;
	}

	if (asset.meshes.empty() || ((MODEL::ANIM == m_eType) != asset.hasSkeleton))
	{
		OutputDebugStringA(("[CModel] Binary decode produced an unusable asset for " + loadDesc.meshPath.string() +
							" (meshes=" + std::to_string(asset.meshes.size()) +
							", hasSkeleton=" + (asset.hasSkeleton ? "true" : "false") + ").\n")
							   .c_str());
		return E_FAIL;
	}

	auto materialSource = std::make_shared<MODEL_MATERIAL_SOURCE>();
	materialSource->identity = loadDesc;
	materialSource->identity.materialOverrides.clear();
	materialSource->materials = std::move(asset.materials);
	materialSource->meshes.reserve(asset.meshes.size());

	for (const auto& mesh : asset.meshes)
	{
		materialSource->meshes.push_back(
			{mesh.materialIndex,
			 mesh.vertexKind,
			 mesh.hasColor0,
			 mesh.hasTexcoord1,
			 mesh.hasTexcoord2,
			 !mesh.tangentHandedness.empty()});
	}

	// 작은 재질 행·채널 정보만 보관하고 복원한 vertex·index 배열은 보관하지 않는다.
	m_pMaterialSource = materialSource;

	if (FAILED(materialSource->Build_Materials(loadDesc, asset.materials)))
	{
		return E_INVALIDARG;
	}

	m_iSkeletonHash = asset.hasSkeleton ? asset.skeleton.skeletonHash : 0;

	m_bHasSelfConsistentUnauthenticatedGeometryMetadata = asset.geometryMetadata.present;
	m_iGeometryFormatVersionMajor = {};
	m_iGeometryFormatVersionMinor = {};
	m_iGeometryChannelMask = {};
	m_iGeometryEvidenceFlags = {};
	m_fGeometryPreScale = 1.f;
	m_GeometryPayloadSha256.fill(0);
	m_GeometryMetadataIdentitySha256.fill(0);

	if (m_bHasSelfConsistentUnauthenticatedGeometryMetadata)
	{
		m_iGeometryFormatVersionMajor = asset.geometryMetadata.versionMajor;
		m_iGeometryFormatVersionMinor = asset.geometryMetadata.versionMinor;
		m_iGeometryChannelMask = asset.geometryMetadata.channelMask;
		m_iGeometryEvidenceFlags = asset.geometryMetadata.evidenceFlags;
		m_fGeometryPreScale = asset.geometryMetadata.geometryPreScale;
		m_GeometryPayloadSha256 = asset.geometryMetadata.payloadSha256;
		m_GeometryMetadataIdentitySha256 = asset.geometryMetadata.metadataIdentitySha256;
	}

	m_bPrepareStaticMeshLod = loadDesc.prepareStaticMeshLod;

	if (FAILED(Ready_Bones(asset)) || FAILED(Ready_Meshes(asset)) || FAILED(Ready_Materials(asset)) ||
		FAILED(Ready_Animations(asset)))
	{
		return E_FAIL;
	}

	Refresh_BoneCombinedMatrices();

	// 판단 2. 애니메이션이 들어 있는 패키지에서만 클립을 준비한다. 정적 모델이나 골격 전용 패키지에 존재하지 않는 재생 목록을 요구하지 않는다.
	if (!asset.animations.empty())
	{
		uint32_t animationIndex = {};

		if (!loadDesc.defaultAnimationName.empty())
		{
			const auto iterator = find_if(
				asset.animations.begin(),
				asset.animations.end(),
				[&loadDesc](const MODEL_ANIMATION_DATA& animation)
				{
					return animation.name == loadDesc.defaultAnimationName;
				});

			if (iterator == asset.animations.end())
			{
				return E_FAIL;
			}

			animationIndex = static_cast<uint32_t>(distance(asset.animations.begin(), iterator));
		}

		if (!Start_Animation(animationIndex, asset.animations[animationIndex].defaultLoop))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// Assimp scene을 소유한 원형만 importer의 scene을 해제한다. 복제본이 같은 scene을 다시 해제하지 않게 소유 표시를 확인한다.
// 호출 위치 · 자체 C++에 Free 동명 호출이 있으나 CModel::Free 구현으로 이어지는 수신 객체·오버로드는 확인되지 않았다.
void CModel::Free()
{
	if (false == m_isCloned && nullptr != m_pImporter)
	{
		m_pImporter->FreeScene();
	}
}

// 호출 위치 · Model.cpp의 CModel::Create
// 모델 원형에 메시·재질·골격·클립을 준비한다. 파일 입력과 로드 설명을 받는 경로는 각각 자신의 디코딩 경로를 통해 같은 모델 데이터를 구성한다.
HRESULT CModel::Initialize_Prototype(MODEL eType, const char_t* pModelFilePath, fmatrix_t PreTransformMatrix)
{
	// 판단 1. 모델 원형에 메시·재질·골격·클립을 준비한다.
	if (nullptr == pModelFilePath)
	{
		return E_FAIL;
	}

	XMStoreFloat4x4(&m_PreTransformMatrix, PreTransformMatrix);
	m_eType = eType;
	Reset_LocalBounds();
	m_pOrderedStaticGeometrySource.reset();
	m_OrderedStaticGeometry.clear();

	string extension = filesystem::path(pModelFilePath).extension().string();

	transform(
		extension.begin(),
		extension.end(),
		extension.begin(),
		[](unsigned char value)
		{
			return static_cast<char_t>(tolower(value));
		});

	if (".wmodel" == extension)
	{
		return Ready_BinaryModel(pModelFilePath);
	}

	uint32_t iFlag = {aiProcess_ConvertToLeftHanded | aiProcessPreset_TargetRealtime_Fast};

	if (MODEL::NONANIM == eType)
	{
		iFlag |= aiProcess_PreTransformVertices;
	}

	m_pImporter = make_unique<Assimp::Importer>();
	m_pAIScene = m_pImporter->ReadFile(pModelFilePath, iFlag);

	if (nullptr == m_pAIScene)
	{
		return E_FAIL;
	}

	if (FAILED(Ready_Bones(m_pAIScene->mRootNode)))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_Meshes()))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_Materials(pModelFilePath)))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_Animations()))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Create
// 모델 원형에 메시·재질·골격·클립을 준비한다. 파일 입력과 로드 설명을 받는 경로는 각각 자신의 디코딩 경로를 통해 같은 모델 데이터를 구성한다.
HRESULT CModel::Initialize_Prototype(
	const MODEL eType, const MODEL_ASSET_LOAD_DESC& loadDesc, fmatrix_t PreTransformMatrix)
{
	// 판단 1. 모델 원형에 메시·재질·골격·클립을 준비한다.
	if (loadDesc.meshPath.empty())
	{
		return E_INVALIDARG;
	}

	XMStoreFloat4x4(&m_PreTransformMatrix, PreTransformMatrix);
	m_eType = eType;
	Reset_LocalBounds();
	m_pOrderedStaticGeometrySource.reset();
	m_OrderedStaticGeometry.clear();

	return Ready_BinaryModel(loadDesc);
}

// Clone이 복사 생성한 인스턴스에 호출한다. 복사 생성자가 이미 상태를 구성하므로 이 기본 초기화는 pArg를 읽지 않고 S_OK를 반환한다.
// 호출 위치 · Model.cpp의 CModel::Clone.
HRESULT CModel::Initialize(void* pArg)
{
	return S_OK;
}

// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
// 파일 경로와 사전 변환을 쓰는 프로토타입 팩터리다. 원순서 정적 지오메트리 보관 옵션을 먼저 기록하고 초기화 실패 시 nullptr를 반환한다.
unique_ptr<CModel> CModel::Create(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	MODEL eType,
	const char_t* pModelFilePath,
	fmatrix_t PreTransformMatrix,
	const bool_t bRetainOrderedStaticGeometry)
{
	auto pInstance = unique_ptr<CModel>(new CModel(pDevice, pContext));
	pInstance->m_bRetainOrderedStaticGeometry = bRetainOrderedStaticGeometry;

	// 판단 1. 파일 경로와 사전 변환을 쓰는 프로토타입 팩터리다. 원순서 정적 지오메트리 보관 옵션을 먼저 기록하고 초기화 실패 시 nullptr를 반환한다.
	if (FAILED(pInstance->Initialize_Prototype(eType, pModelFilePath, PreTransformMatrix)))
	{
		OutputDebugStringA("[CModel] Prototype creation failed.\n");
		return nullptr;
	}

	return pInstance;
}

// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
// 바이너리 로드 설명자의 채널로 모델을 만든다. 정적 지오메트리 보관 옵션·사전 변환을 적용한 초기화가 끝난 뒤 소유권을 넘긴다.
unique_ptr<CModel> CModel::Create(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const MODEL eType,
	const MODEL_ASSET_LOAD_DESC& loadDesc,
	fmatrix_t PreTransformMatrix,
	const bool_t bRetainOrderedStaticGeometry)
{
	auto pInstance = unique_ptr<CModel>(new CModel(pDevice, pContext));
	pInstance->m_bRetainOrderedStaticGeometry = bRetainOrderedStaticGeometry;

	// 판단 1. 모델은 메시·재질 등 여러 하위 자원을 소유한다. 원형 초기화가 끝난 모델만 등록할 수 있게 하고 중간 실패 때는 새 모델의 수명 안에서 하위 자원을 정리한다.
	if (FAILED(pInstance->Initialize_Prototype(eType, loadDesc, PreTransformMatrix)))
	{
		OutputDebugStringA("[CModel] Binary prototype creation failed.\n");
		return nullptr;
	}

	return pInstance;
}

// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Acquire_Model
// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype에서 해당 태그의 원형이 이 타입이면 pArg를 이 복제 구현으로 전달한다.
shared_ptr<CPrototype> CModel::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CPrototype>(new CModel(*this));

	// 판단 1. 프로토타입으로 복사한 모델의 인스턴스 초기화가 실패하면 레이어에 넣지 않는다. 원형을 그대로 두고 이번 복제본의 소유 참조만 되돌린다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		OutputDebugStringA("[CModel] Clone failed.\n");
		return nullptr;
	}

	return pInstance;
}
NS_END
