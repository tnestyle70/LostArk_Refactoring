#include "Model.h"
#include "Engine_StdDefines.h"
#include "ModelMaterialSource.h"
#include "BinaryAsset/ModelDecoderRegistry.h"
#include "Material.h"
#include "Mesh.h"
#include "Shader.h"
#include "Profiler.h"
#include "GameInstance.h"
#include "StaticMeshLod.h"
#include <cstring>
#include <new>

// 정적 모델의 LOD·배치·클러스터·프록시를 준비하고 선택한 기하를 렌더한다. 아래 두 구현은 동일한 CPU 디코드 캐시와 변환 검사를 사용한다.

#include "Model_StaticCluster.inl"
#include "Model_StaticProxy.inl"

// Loader 연결과 Debug 색상 비교는 같은 mesh/channel/bounds 검증을 공유한다.
// 이미 원본에 연결된 LOD는 검사 대상 후보와 별개이며 이 const 조회는 소유 상태를 바꾸지 않는다.
// 호출 위치 · Model_Geometry.cpp의 CModel::Attach_AuthoredStaticLod

NS_BEGIN(Engine)
// 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Initialize
// 설치된 LOD 패키지를 검색할 기준 디렉터리를 CStaticMeshLod에 전달한다.
HRESULT CModel::Set_StaticMeshLodPackageRoot(const std::filesystem::path& root)
{
	return CStaticMeshLod::Set_InstalledPackageRoot(root);
}

// 패키지 적중·누락·거절과 로컬 재사용·새 생성 횟수를 공개 모델 통계 값으로 복사해 돌려준다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CModel::Get_StaticMeshLodPackageStatistics에 대한 명시적 호출식을 확인하지 못했다.
CModel::STATIC_LOD_PACKAGE_STATS CModel::Get_StaticMeshLodPackageStatistics()
{
	const auto stats = CStaticMeshLod::Get_PackageStatistics();

	return {stats.installedHits, stats.installedMisses, stats.installedRejected, stats.localHits, stats.generated};
}

// 지정 모델의 정적 메시마다 LOD 패키지를 준비하고 원본별 결과를 출력에 모아 도구가 배포 자료를 만들 수 있게 한다.
// 호출 위치 · BernStaticLodBake.cpp의 wmain
HRESULT CModel::Bake_StaticMeshLodPackage(
	const MODEL_ASSET_LOAD_DESC& source,
	fmatrix_t preTransform,
	const std::filesystem::path& outputRoot,
	vector<STATIC_LOD_BAKE_MESH>& report,
	string& error)
{
	report.clear();
	error.clear();

	try
	{
		MODEL_ASSET_DATA asset;

		// 판단 1. 지정 모델의 정적 메시마다 LOD 패키지를 준비하고 원본별 결과를 출력에 모아 도구가 배포 자료를 만들 수 있게 한다.
		if (!CModelDecoderRegistry::Get().Decode(source, asset))
		{
			error = CModelDecoderRegistry::Get().Get_LastReport().error;
			return E_FAIL;
		}

		bool failed = false;

		for (uint32_t meshIndex = 0u; meshIndex < asset.meshes.size(); ++meshIndex)
		{
			const auto& mesh = asset.meshes[meshIndex];
			vector<VTXMESH> vertices;
			const bool supported = mesh.vertexKind == MODEL_VERTEX_KIND::STATIC;
			const HRESULT prepared =
				supported ? CStaticMeshLod::Prepare_Vertices(mesh, preTransform, vertices) : S_FALSE;

			for (uint32_t policy = 0u; policy < 2u; ++policy)
			{
				STATIC_LOD_BAKE_MESH row;
				row.meshIndex = meshIndex;
				row.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
				row.sourceIndices = static_cast<uint32_t>(mesh.indices.size());
				row.attributeSensitive = policy != 0u;
				CStaticMeshLod::BAKE_RESULT baked;
				row.status =
					!supported ? S_FALSE
					: FAILED(prepared)
						? prepared
						: CStaticMeshLod::Bake(vertices, mesh.indices, row.attributeSensitive, outputRoot, baked);
				row.reason = !supported                   ? "not-static"
							 : FAILED(row.status)         ? "bake-or-validation-failed"
							 : baked.relativeFile.empty() ? "below-minimum-or-size-bound-or-degenerate"
							 : row.status == S_FALSE      ? "no-reduction"
														  : "baked";
				row.relativeFile = baked.relativeFile;
				row.ordinaryRanges = baked.ordinaryRanges;
				row.indexCounts = baked.indexCounts;
				row.localErrors = baked.localErrors;
				row.sourceMetrics = baked.sourceMetrics;
				row.previewMetrics = baked.previewMetrics;
				row.recommendedLevel = baked.recommendedLevel;
				failed |= FAILED(row.status);
				report.push_back(std::move(row));
			}
		}

		return failed ? E_FAIL : S_OK;
	}
	catch (const exception& exception)
	{
		error = exception.what();
		return E_FAIL;
	}
}

bool_t CModel::Validate_StaticGeometryReplacement(const CModel& candidate, string& error) const
{
	error.clear();

	const auto fail = [&](const char* reason)
	{
		error = reason;
		return false;
	};

	// 판단 1. 기존 모델 자신이나 이미 대체 LOD가 붙은 후보는 다시 연결하지 않는다. 같은 장치에서 쓸 수 있는 정적 geometry인지 확인한 뒤에만 교체를 허용한다.
	if (&candidate == this || candidate.m_pAuthoredStaticLod)
	{
		return fail("authored_lod.invalid_candidate");
	}

	if (m_eType != MODEL::NONANIM || candidate.m_eType != MODEL::NONANIM || m_StaticCluster ||
		candidate.m_StaticCluster || m_StaticProxy || candidate.m_StaticProxy || !m_Bones.empty() ||
		!candidate.m_Bones.empty() || !m_Animations.empty() || !candidate.m_Animations.empty())
	{
		return fail("authored_lod.static_geometry_required");
	}

	if (m_pDevice != candidate.m_pDevice || m_pContext != candidate.m_pContext || m_Meshes.empty() ||
		m_Meshes.size() != candidate.m_Meshes.size() || m_Materials.size() != candidate.m_Materials.size() ||
		!m_pMaterialSource || !candidate.m_pMaterialSource || m_pMaterialSource->meshes.size() != m_Meshes.size() ||
		candidate.m_pMaterialSource->meshes.size() != m_Meshes.size() ||
		m_iGeometryChannelMask != candidate.m_iGeometryChannelMask ||
		m_fGeometryPreScale != candidate.m_fGeometryPreScale)
	{
		return fail("authored_lod.geometry_contract_mismatch");
	}

	for (size_t row = 0u; row < 4u; ++row)
	{
		for (size_t column = 0u; column < 4u; ++column)
		{
			if (!std::isfinite(m_PreTransformMatrix.m[row][column]) ||
				m_PreTransformMatrix.m[row][column] != candidate.m_PreTransformMatrix.m[row][column])
			{
				return fail("authored_lod.pretransform_mismatch");
			}
		}
	}

	// 판단 2. 원본과 저해상도 후보 양쪽의 로컬 경계가 준비돼야 비교가 의미 있다. 경계가 없으면 대체 후보를 채택하지 않는다.
	if (!m_bHasLocalBounds || !candidate.m_bHasLocalBounds)
	{
		return fail("authored_lod.bounds_missing");
	}

	for (size_t axis = 0u; axis < 3u; ++axis)
	{
		const float lo = (&m_vLocalBoundsMin.x)[axis], hi = (&m_vLocalBoundsMax.x)[axis];
		const float lowLo = (&candidate.m_vLocalBoundsMin.x)[axis], lowHi = (&candidate.m_vLocalBoundsMax.x)[axis];
		const float tolerance = (std::max)(1.f, std::abs(hi - lo)) * 1.e-5f;

		if (!std::isfinite(lo) || !std::isfinite(hi) || !std::isfinite(lowLo) || !std::isfinite(lowHi) || lo > hi ||
			lowLo > lowHi || lowLo < lo - tolerance || lowHi > hi + tolerance)
		{
			return fail("authored_lod.original_bounds_exceeded");
		}
	}

	for (size_t mesh = 0u; mesh < m_Meshes.size(); ++mesh)
	{
		const auto& source = m_Meshes[mesh];
		const auto& low = candidate.m_Meshes[mesh];
		const auto& channels = m_pMaterialSource->meshes[mesh];
		const auto& lowChannels = candidate.m_pMaterialSource->meshes[mesh];

		if (channels.vertexKind != MODEL_VERTEX_KIND::STATIC || lowChannels.vertexKind != channels.vertexKind ||
			channels.materialIndex != lowChannels.materialIndex || channels.hasColor0 != lowChannels.hasColor0 ||
			channels.hasTexcoord1 != lowChannels.hasTexcoord1 || channels.hasTexcoord2 != lowChannels.hasTexcoord2 ||
			channels.hasTangentHandedness != lowChannels.hasTangentHandedness)
		{
			return fail("authored_lod.mesh_channels_mismatch");
		}

		if (!source || !low || source->Has_MorphBaseVertices() || low->Has_MorphBaseVertices() ||
			source->Get_MaterialIndex() != low->Get_MaterialIndex() ||
			std::strcmp(source->m_szName, low->m_szName) != 0 || source->Get_MaterialIndex() >= m_Materials.size() ||
			!m_Materials[source->Get_MaterialIndex()] || !candidate.m_Materials[low->Get_MaterialIndex()] ||
			!low->Get_NumVertices() || low->Get_NumVertices() > source->Get_NumVertices() ||
			!candidate.Get_MeshIndexCount(static_cast<uint32_t>(mesh)) ||
			candidate.Get_MeshIndexCount(static_cast<uint32_t>(mesh)) > Get_MeshIndexCount(static_cast<uint32_t>(mesh)))
		{
			return fail("authored_lod.mesh_contract_mismatch");
		}
	}

	return true;
}

// 전체 검증을 끝낸 뒤에만 후보를 소유한다. 외부 material override는 원본 CModel에 남는다.
// 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Poll
bool_t CModel::Attach_AuthoredStaticLod(shared_ptr<CModel> lowModel, f32_t distance, string& error)
{
	error.clear();

	// 판단 1. 전체 검증을 끝낸 뒤에만 후보를 소유한다.
	if (!lowModel || m_pAuthoredStaticLod || !std::isfinite(distance) || distance <= 0.f)
	{
		error = "authored_lod.invalid_policy";
		return false;
	}

	if (!Validate_StaticGeometryReplacement(*lowModel, error))
	{
		return false;
	}

	m_pAuthoredStaticLod = std::move(lowModel);
	m_fAuthoredStaticLodDistance = distance;

	return true;
}

// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Try_Render
// 현재 정적 LOD 경로가 참조할 정점 수를 구한다. 메시의 인덱스 범위를 정점 개수로 혼동하지 않도록 분리한 조회다.
uint32_t CModel::Get_StaticMeshLodVertexCount(uint32_t meshIndex, uint32_t level) const
{
	// 판단 1. 현재 정적 LOD 경로가 참조할 정점 수를 구한다. 메시의 인덱스 범위를 정점 개수로 혼동하지 않도록 분리한 조회다.
	if (meshIndex >= m_Meshes.size() || !m_Meshes[meshIndex])
	{
		return 0u;
	}

	if (m_pAuthoredStaticLod && level == AuthoredStaticLodLevel)
	{
		return m_pAuthoredStaticLod->Get_MeshVertexCount(meshIndex);
	}

	return Get_MeshVertexCount(meshIndex);
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Render
// 메시 인덱스로 모델의 그리기 대상을 선택한다. 뷰를 받는 경로에서 해당 메시의 기하와 드로우 범위를 정한 뒤 GPU에 제출한다.
HRESULT CModel::Render(uint32_t iMeshIndex)
{
	return Render(iMeshIndex, nullptr);
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Render
// 메시 인덱스로 모델의 그리기 대상을 선택한다. 뷰를 받는 경로에서 해당 메시의 기하와 드로우 범위를 정한 뒤 GPU에 제출한다.
HRESULT CModel::Render(uint32_t iMeshIndex, const MESH_SCREEN_LOD_DESC* screenLod)
{
	// 판단 1. 메시 인덱스로 모델의 그리기 대상을 선택한다. 뷰를 받는 경로에서 해당 메시의 기하와 드로우 범위를 정한 뒤 GPU에 제출한다.
	if (iMeshIndex >= m_Meshes.size() || !m_Meshes[iMeshIndex])
	{
		return E_INVALIDARG;
	}

	if (Select_AuthoredStaticLod(screenLod) && Can_UseStaticMeshLod(iMeshIndex))
	{
		return m_pAuthoredStaticLod->Render(iMeshIndex);
	}

	MESH_SCREEN_LOD_DESC resolved{};
	screenLod = Resolve_StaticMeshLodView(iMeshIndex, screenLod, resolved);

	if (FAILED(m_Meshes[iMeshIndex]->Bind_Resources()))
	{
		return E_FAIL;
	}

	const HRESULT drawResult = m_Meshes[iMeshIndex]->Render(screenLod);

	if (FAILED(drawResult))
	{
		return E_FAIL;
	}

	if (S_OK == drawResult)
	{
		if (auto* profiler = CGameInstance::Get().Get_Profiler())
		{
			profiler->Record_ModelSubmitted(this);
		}
	}

	return S_OK;
}

// GPU가 쓴 인스턴스 스트림과 간접 인자 버퍼의 오프셋을 사용해 메시를 제출한다. CPU에서 인스턴스 개수를 다시 읽지 않는다.
// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Try_Render가 가시성 결과를 사용하는 모델에 간접 드로우 인수를 전달한다.
HRESULT CModel::Render_InstancedIndirect(
	uint32_t meshIndex,
	ID3D11Buffer* instanceBuffer,
	uint32_t stride,
	uint32_t byteOffset,
	ID3D11Buffer* args,
	uint32_t argsByteOffset,
	const MESH_SCREEN_LOD_DESC* screenLod)
{
	return Render_InstancedIndirect(
		meshIndex,
		instanceBuffer,
		stride,
		byteOffset,
		args,
		argsByteOffset,
		Get_StaticMeshLodLevel(meshIndex, screenLod));
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Render_InstancedIndirect
// GPU가 쓴 인스턴스 스트림과 간접 인자 버퍼의 오프셋을 사용해 메시를 제출한다. CPU에서 인스턴스 개수를 다시 읽지 않는다.
HRESULT CModel::Render_InstancedIndirect(
	uint32_t meshIndex,
	ID3D11Buffer* instanceBuffer,
	uint32_t stride,
	uint32_t byteOffset,
	ID3D11Buffer* args,
	uint32_t argsByteOffset,
	uint32_t lodLevel)
{
	// 판단 1. GPU가 쓴 인스턴스 스트림과 간접 인자 버퍼의 오프셋을 사용해 메시를 제출한다. CPU에서 인스턴스 개수를 다시 읽지 않는다.
	if (meshIndex >= m_Meshes.size() || !m_Meshes[meshIndex] || (lodLevel && !Can_UseStaticMeshLod(meshIndex)))
	{
		return E_INVALIDARG;
	}

	if (m_pAuthoredStaticLod)
	{
		if (lodLevel == AuthoredStaticLodLevel)
		{
			return m_pAuthoredStaticLod
				->Render_InstancedIndirect(meshIndex, instanceBuffer, stride, byteOffset, args, argsByteOffset, 0u);
		}

		if (lodLevel != 0u)
		{
			return E_INVALIDARG;
		}
	}

	const HRESULT result = m_Meshes[meshIndex]->Render_InstancedIndirect(
		instanceBuffer,
		stride,
		byteOffset,
		args,
		argsByteOffset,
		lodLevel,
		Uses_AttributeSensitiveLod(meshIndex));

	if (result == S_OK)
	{
		if (auto* profiler = CGameInstance::Get().Get_Profiler())
		{
			profiler->Record_ModelSubmitted(this);
		}
	}

	return result;
}

// 대표 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Render
// 한 메시를 여러 배치 인스턴스로 그린다. 인스턴스 입력과 선택한 메시 범위를 맞춘 뒤 실제 드로우 결과를 호출자에게 돌려준다.
HRESULT CModel::Render_Instanced(
	uint32_t iMeshIndex,
	ID3D11Buffer* pInstanceBuffer,
	uint32_t iInstanceStride,
	uint32_t iNumInstances,
	uint32_t iInstanceByteOffset,
	const MESH_SCREEN_LOD_DESC* screenLod)
{
	// 판단 1. 한 메시를 여러 배치 인스턴스로 그린다. 인스턴스 입력과 선택한 메시 범위를 맞춘 뒤 실제 드로우 결과를 호출자에게 돌려준다.
	if (iMeshIndex >= m_Meshes.size() || nullptr == m_Meshes[iMeshIndex])
	{
		return E_INVALIDARG;
	}

	if (Select_AuthoredStaticLod(screenLod) && Can_UseStaticMeshLod(iMeshIndex))
	{
		return m_pAuthoredStaticLod->Render_Instanced(
			iMeshIndex,
			pInstanceBuffer,
			iInstanceStride,
			iNumInstances,
			iInstanceByteOffset,
			nullptr);
	}

	MESH_SCREEN_LOD_DESC resolved{};
	screenLod = Resolve_StaticMeshLodView(iMeshIndex, screenLod, resolved);

	const HRESULT drawResult =
		m_Meshes[iMeshIndex]
			->Render_Instanced(pInstanceBuffer, iInstanceStride, iNumInstances, iInstanceByteOffset, screenLod);

	if (S_OK == drawResult)
	{
		if (auto* profiler = CGameInstance::Get().Get_Profiler())
		{
			profiler->Record_ModelSubmitted(this);
		}
	}

	return drawResult;
}

// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Try_RenderIdenticalInstances
// 두 정적 모델의 메시·재질 상태가 한 인스턴스 제출에 함께 쓰일 수 있는지 검사한다. 차이가 있으면 개별 제출이 필요하다.
bool_t CModel::Can_ShareStaticInstanceStateWith(const CModel& other) const
{
	// 판단 1. 두 정적 모델의 메시·재질 상태가 한 인스턴스 제출에 함께 쓰일 수 있는지 검사한다. 차이가 있으면 개별 제출이 필요하다.
	if (!Has_SameAuthoredStaticLodPolicy(other))
	{
		return false;
	}

	if (m_eType != MODEL::NONANIM || other.m_eType != MODEL::NONANIM || m_StaticCluster || other.m_StaticCluster ||
		m_pDevice != other.m_pDevice || m_pContext != other.m_pContext || m_Meshes.empty() ||
		m_Meshes != other.m_Meshes || m_Materials != other.m_Materials ||
		m_fGeometryPreScale != other.m_fGeometryPreScale)
	{
		return false;
	}

	for (size_t row = 0u; row < 4u; ++row)
	{
		for (size_t column = 0u; column < 4u; ++column)
		{
			if (m_PreTransformMatrix.m[row][column] != other.m_PreTransformMatrix.m[row][column])
			{
				return false;
			}
		}
	}

	for (const auto& mesh : m_Meshes)
	{
		if (!mesh || mesh->Has_MorphBaseVertices() || mesh->Get_MaterialIndex() >= m_Materials.size() ||
			!m_Materials[mesh->Get_MaterialIndex()])
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Bind_StaticLightingBank
// 두 모델에서 대응하는 재질들의 조명 입력을 대조해 하나의 정적 조명 배치로 묶을 수 있는지 결정한다.
bool_t CModel::Can_BatchStaticLightingWith(const CModel& other) const
{
	// 판단 1. 두 모델에서 대응하는 재질들의 조명 입력을 대조해 하나의 정적 조명 배치로 묶을 수 있는지 결정한다.
	if (!Has_SameAuthoredStaticLodPolicy(other))
	{
		return false;
	}

	if (m_eType != MODEL::NONANIM || other.m_eType != MODEL::NONANIM || m_StaticCluster || other.m_StaticCluster ||
		m_pDevice != other.m_pDevice || m_pContext != other.m_pContext || m_Meshes.empty() ||
		m_Meshes != other.m_Meshes || m_fGeometryPreScale != other.m_fGeometryPreScale)
	{
		return false;
	}

	for (size_t row = 0u; row < 4u; ++row)
	{
		for (size_t column = 0u; column < 4u; ++column)
		{
			if (m_PreTransformMatrix.m[row][column] != other.m_PreTransformMatrix.m[row][column])
			{
				return false;
			}
		}
	}

	for (const auto& mesh : m_Meshes)
	{
		if (!mesh || mesh->Has_MorphBaseVertices())
		{
			return false;
		}

		const uint32_t material = mesh->Get_MaterialIndex();

		if (material >= m_Materials.size() || material >= other.m_Materials.size() || !m_Materials[material] ||
			!other.m_Materials[material] ||
			!m_Materials[material]->Can_BatchStaticLightingWith(*other.m_Materials[material]))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Create
// 각 메시의 대응 재질이 같은 조명 텍스처를 참조하는지 확인한다. 다른 텍스처를 한 번의 공통 바인딩으로 그리지 않게 한다.
bool_t CModel::Has_SameStaticLightingTextures(const CModel& other) const
{
	// 판단 1. 하나의 instance slot을 모든 submesh가 공유하므로 순서가 같은 전체 재질·조명 묶음만 대표 객체를 재사용한다.
	if (m_Meshes.empty() || m_Meshes.size() != other.m_Meshes.size())
	{
		return false;
	}

	for (size_t meshIndex = 0u; meshIndex < m_Meshes.size(); ++meshIndex)
	{
		const auto& mesh = m_Meshes[meshIndex];
		const auto& otherMesh = other.m_Meshes[meshIndex];

		if (!mesh || !otherMesh)
		{
			return false;
		}

		const uint32_t material = mesh->Get_MaterialIndex();
		const uint32_t otherMaterial = otherMesh->Get_MaterialIndex();

		if (material >= m_Materials.size() || otherMaterial >= other.m_Materials.size() || !m_Materials[material] ||
			!other.m_Materials[otherMaterial] ||
			!m_Materials[material]->Has_SameStaticLightingTextures(*other.m_Materials[otherMaterial]))
		{
			return false;
		}
	}

	return true;
}

// 여러 모델에서 선택한 조명 재질을 모아 shader의 조명 bank에 전달한다. 참조할 모델이나 재질이 유효하지 않으면 실패한다.
// 호출 위치 · Model.cpp의 CModel::Bind_StaticLightingBankMesh에서 호출하는 동명 함수는 재질의 메서드다. 현재 CModel의 공개 진입점까지 연결되는 호출은 확인되지 않았다.
HRESULT CModel::Bind_StaticLightingBank(
	const shared_ptr<CShader>& shader, span<const CModel* const> models, uint32_t meshIndex) const
{
	// 판단 1. 여러 모델에서 선택한 조명 재질을 모아 shader의 조명 bank에 전달한다. 참조할 모델이나 재질이 유효하지 않으면 실패한다.
	if (!shader || models.size() < 2u || models.size() > 8u || models.front() != this || meshIndex >= m_Meshes.size() ||
		!m_Meshes[meshIndex])
	{
		return E_INVALIDARG;
	}

	array<const CMaterial*, 8> materials{};

	for (size_t i = 0u; i < models.size(); ++i)
	{
		if (!models[i] || !Can_BatchStaticLightingWith(*models[i]))
		{
			return E_INVALIDARG;
		}

		materials[i] = models[i]->m_Materials[m_Meshes[meshIndex]->Get_MaterialIndex()].get();
	}

	return materials[0]->Bind_StaticLightingBank(shader, span<const CMaterial* const>(materials.data(), models.size()));
}

// 대표 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Try_Render
// 모델별 메시 선택을 반영해 재질들을 해석하고 실제 그릴 정적 메시의 조명 bank를 바인딩한다.
HRESULT CModel::Bind_StaticLightingBankMesh(
	const shared_ptr<CShader>& shader, span<const CModel* const> models, uint32_t meshIndex) const
{
	// 판단 1. 모델별 메시 선택을 반영해 재질들을 해석하고 실제 그릴 정적 메시의 조명 bank를 바인딩한다.
	if (!shader || models.size() < 2u || models.size() > 8u || models.front() != this || meshIndex >= m_Meshes.size() ||
		!m_Meshes[meshIndex] || m_Meshes[meshIndex]->Has_MorphBaseVertices())
	{
		return E_INVALIDARG;
	}

	const uint32_t materialIndex = m_Meshes[meshIndex]->Get_MaterialIndex();
	array<const CMaterial*, 8> materials{};

	for (size_t i = 0u; i < models.size(); ++i)
	{
		const CModel* model = models[i];

		if (!model || m_eType != MODEL::NONANIM || model->m_eType != MODEL::NONANIM || m_StaticCluster ||
			model->m_StaticCluster || m_pDevice != model->m_pDevice || m_pContext != model->m_pContext ||
			m_Meshes.size() != model->m_Meshes.size() || m_Meshes[meshIndex] != model->m_Meshes[meshIndex] ||
			m_fGeometryPreScale != model->m_fGeometryPreScale || materialIndex >= model->m_Materials.size() ||
			!model->m_Materials[materialIndex])
		{
			return E_INVALIDARG;
		}

		for (size_t row = 0u; row < 4u; ++row)
		{
			for (size_t column = 0u; column < 4u; ++column)
			{
				if (m_PreTransformMatrix.m[row][column] != model->m_PreTransformMatrix.m[row][column])
				{
					return E_INVALIDARG;
				}
			}
		}

		materials[i] = model->m_Materials[materialIndex].get();
	}

	// CMaterial이 현재 표면·override·비조명 자원·필수 조명 입력을 재검증한 뒤 SRV를 바인딩한다. 다른 mesh는 각자의 바인딩 때 확인한다.
	return materials[0]->Bind_StaticLightingBank(shader, span<const CMaterial* const>(materials.data(), models.size()));
}

// 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Try_RenderNativeMeshParticles
// 동일하게 처리할 수 있는 연속 메시를 모으고 원본별 드로우 범위와 재사용 handle을 준비한다.
HRESULT CModel::Prepare_OrderedStaticGeometry(
	const uint32_t iFirstMesh, const uint32_t iMeshCount, uint32_t& iOutHandle)
{
	if (iMeshCount == 0u || iFirstMesh >= m_Meshes.size() || iMeshCount > m_Meshes.size() - iFirstMesh)
	{
		return E_INVALIDARG;
	}

	if (!Can_UseOrderedStaticGeometry(iFirstMesh, iMeshCount))
	{
		return S_FALSE;
	}

	for (const auto& Existing : m_OrderedStaticGeometry)
	{
		if (Existing->iFirstMesh == iFirstMesh && Existing->iMeshCount == iMeshCount)
		{
			iOutHandle = Existing->iHandle;
			return S_OK;
		}
	}

	if (m_iNextOrderedStaticGeometryHandle == UINT32_MAX)
	{
		return E_OUTOFMEMORY;
	}

	try
	{
		MODEL_MESH_DATA Combined;
		Combined.name = "ordered-static-geometry";
		Combined.vertexKind = MODEL_VERTEX_KIND::STATIC;
		// 판단 1. 재질 identity는 보존된 원래 범위에 속하며 이 carrier가 새로 정의하지 않는다.
		Combined.materialIndex = UINT32_MAX;
		Combined.hasColor0 = true;
		uint64_t iVertices = 0u, iIndices = 0u;

		for (uint32_t i = iFirstMesh; i < iFirstMesh + iMeshCount; ++i)
		{
			const auto& Source = (*m_pOrderedStaticGeometrySource)[i];

			if (Source.vertices.empty() || Source.indices.empty() || Source.indices.size() % 3u != 0u ||
				(Source.hasColor0 && Source.color0Rgba8.size() != Source.vertices.size()))
			{
				return E_INVALIDARG;
			}

			iVertices += Source.vertices.size();
			iIndices += Source.indices.size();
		}

		// 판단 2. 정점·인덱스 수를 D3D 버퍼의 바이트 크기로 바꾸기 전에 곱셈 한도를 검사한다. 크기가 넘쳐 잘린 버퍼에 원본을 복사하는 일을 막는다.
		if (iVertices > UINT32_MAX / sizeof(VTXMESH) || iIndices > UINT32_MAX / sizeof(uint32_t))
		{
			return E_INVALIDARG;
		}

		Combined.vertices.reserve(static_cast<size_t>(iVertices));
		Combined.indices.reserve(static_cast<size_t>(iIndices));
		Combined.color0Rgba8.reserve(static_cast<size_t>(iVertices));

		auto Staged = make_shared<ORDERED_STATIC_GEOMETRY>();
		Staged->iHandle = m_iNextOrderedStaticGeometryHandle;
		Staged->iFirstMesh = iFirstMesh;
		Staged->iMeshCount = iMeshCount;
		Staged->Ranges.reserve(iMeshCount);

		for (uint32_t i = iFirstMesh; i < iFirstMesh + iMeshCount; ++i)
		{
			const auto& Source = (*m_pOrderedStaticGeometrySource)[i];
			const uint32_t iBaseVertex = static_cast<uint32_t>(Combined.vertices.size());
			Staged->Ranges.push_back(
				{i,
				 Source.materialIndex,
				 iBaseVertex,
				 static_cast<uint32_t>(Source.vertices.size()),
				 static_cast<uint32_t>(Combined.indices.size()),
				 static_cast<uint32_t>(Source.indices.size())});
			Combined.vertices.insert(Combined.vertices.end(), Source.vertices.begin(), Source.vertices.end());

			for (size_t v = 0u; v < Source.vertices.size(); ++v)
			{
				Combined.color0Rgba8.push_back(Source.hasColor0 ? Source.color0Rgba8[v] : 0xffffffffu);
			}

			for (const uint32_t iIndex : Source.indices)
			{
				if (iIndex >= Source.vertices.size())
				{
					return E_INVALIDARG;
				}

				Combined.indices.push_back(iBaseVertex + iIndex);
			}

			Combined.hasTexcoord1 |= Source.hasTexcoord1;
			Combined.hasTexcoord2 |= Source.hasTexcoord2;
		}

		// 기존 CMesh의 정적 변환·pretransform을 재사용한다.
		Staged->pMesh = shared_ptr<CMesh>(new CMesh(m_pDevice, m_pContext));

		const MODEL_SKELETON_DATA NoSkeleton{};
		const HRESULT Result = Staged->pMesh->Initialize_Prototype(
			MODEL::NONANIM,
			Combined,
			NoSkeleton,
			XMLoadFloat4x4(&m_PreTransformMatrix));

		if (FAILED(Result))
		{
			return Result;
		}

		m_OrderedStaticGeometry.push_back(Staged);
		++m_iNextOrderedStaticGeometryHandle;
		iOutHandle = Staged->iHandle;
		return S_OK;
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

// 준비된 handle에 대응하는 원본별 인덱스 구간을 조회한다. 렌더링은 이 순서로 재질과 메시를 대응시킨다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CModel::Get_OrderedStaticGeometryRanges에 대한 명시적 호출식을 확인하지 못했다.
bool_t CModel::Get_OrderedStaticGeometryRanges(
	const uint32_t iHandle, span<const ORDERED_STATIC_GEOMETRY_RANGE>& OutRanges) const
{
	for (const auto& Geometry : m_OrderedStaticGeometry)
	{
		// 판단 1. 등록 시 반환한 핸들이 일치하는 묶음에서만 메시 범위를 꺼낸다. 현재도 같은 순서로 묶어 그릴 수 있는지 확인한 뒤 그리기 호출자에게 전달한다.
		if (Geometry->iHandle != iHandle)
		{
			continue;
		}

		if (!Can_UseOrderedStaticGeometry(Geometry->iFirstMesh, Geometry->iMeshCount))
		{
			return false;
		}

		OutRanges = Geometry->Ranges;
		return true;
	}

	return false;
}

// 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh
// 준비된 결합 메시의 지정 범위를 인스턴스로 그린다. 원본의 그리기 순서와 선택한 인덱스 구간을 유지한다.
HRESULT CModel::Render_OrderedStaticGeometryInstanced(
	const uint32_t iHandle,
	ID3D11Buffer* pInstanceBuffer,
	const uint32_t iInstanceStride,
	const uint32_t iNumInstances,
	const uint32_t iInstanceByteOffset)
{
	// 판단 1. 준비된 결합 메시의 지정 범위를 인스턴스로 그린다.
	for (const auto& Geometry : m_OrderedStaticGeometry)
	{
		if (Geometry->iHandle != iHandle)
		{
			continue;
		}

		if (!Can_UseOrderedStaticGeometry(Geometry->iFirstMesh, Geometry->iMeshCount))
		{
			return S_FALSE;
		}

		const HRESULT drawResult =
			Geometry->pMesh->Render_Instanced(pInstanceBuffer, iInstanceStride, iNumInstances, iInstanceByteOffset);

		if (S_OK == drawResult)
		{
			if (auto* profiler = CGameInstance::Get().Get_Profiler())
			{
				profiler->Record_ModelSubmitted(this);
			}
		}

		return drawResult;
	}

	return E_INVALIDARG;
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Get_StaticMeshLodVertexCount
// 메시 인덱스를 검사한 뒤 그 메시가 가진 정점 수를 반환한다. 인덱스 버퍼 원소 수와 구별한다.
uint32_t CModel::Get_MeshVertexCount(uint32_t iMeshIndex) const
{
	// 판단 1. 메시 인덱스를 검사한 뒤 그 메시가 가진 정점 수를 반환한다. 인덱스 버퍼 원소 수와 구별한다.
	if (iMeshIndex >= m_Meshes.size())
	{
		return 0u;
	}

	return m_Meshes[iMeshIndex]->Get_NumVertices();
}

// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Try_GetStaticShadowRevision
// 해당 메시가 원래 정점 데이터를 보관하는지 검사해 morph 수정이나 원복 가능 여부를 판단한다.
bool_t CModel::Has_MorphBaseVertices(uint32_t iMeshIndex) const
{
	if (iMeshIndex >= m_Meshes.size())
	{
		return false;
	}

	return m_Meshes[iMeshIndex]->Has_MorphBaseVertices();
}

// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Ready_Components
// 현재 메시에서 실제 사용 가능한 정적 LOD가 있는지 Get_StaticMeshLodSupport 정책을 거쳐 확인한다.
bool_t CModel::Has_StaticMeshLod(uint32_t meshIndex) const
{
	return Can_UseStaticMeshLod(meshIndex);
}

// 호출 위치 · Model_Geometry.cpp의 CModel::Can_UseStaticMeshLod
// 모델 종류와 메시·재질의 LOD 사용 조건을 검사해 지원 상태를 반환한다. 호출자는 AVAILABLE일 때 해당 LOD를 선택한다.
CModel::STATIC_MESH_LOD_SUPPORT CModel::Get_StaticMeshLodSupport(uint32_t meshIndex) const
{
	using S = STATIC_MESH_LOD_SUPPORT;

	if (meshIndex >= m_Meshes.size() || !m_Meshes[meshIndex])
	{
		return S::INVALID_MESH;
	}

	if (m_eType != MODEL::NONANIM)
	{
		return S::SKINNED;
	}

	if (m_Meshes[meshIndex]->Has_MorphBaseVertices())
	{
		return S::MORPHED;
	}

	if (m_pAuthoredStaticLod)
	{
		return S::AVAILABLE;
	}

	const auto* surface = Get_MaterialSurface(meshIndex);

	if (!surface)
	{
		return S::INVALID_MESH;
	}

	// 판단 1. native wind는 위치/색/phase/owner를 비선형 소비한다. static error만으로 변형된
	// 삼각형의 오차를 보증할 수 없으므로 단순 family 허용으로 원본을 제거하지 않는다.
	if (surface->sourceFoliageWind)
	{
		return S::WIND_DEFORMATION;
	}

	if (surface->family == MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		return S::SOURCE_PROGRAM;
	}

	if (surface->renderMode != MODEL_SURFACE_RENDER_MODE::INHERIT &&
		surface->renderMode != MODEL_SURFACE_RENDER_MODE::DEFERRED)
	{
		return S::RENDER_MODE;
	}

	if (surface->family == MODEL_SURFACE_FAMILY::LEGACY)
	{
		return S::UNSUPPORTED_FAMILY;
	}

	if (!m_Meshes[meshIndex]->Get_StaticLod(Uses_AttributeSensitiveLod(meshIndex), true))
	{
		return S::NO_DERIVED_RANGE;
	}

	return S::AVAILABLE;
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Render
// 정적 LOD 지원 결과가 AVAILABLE일 때만 true로 돌려 후속 범위 선택을 허용한다.
bool_t CModel::Can_UseStaticMeshLod(uint32_t meshIndex) const
{
	return Get_StaticMeshLodSupport(meshIndex) == STATIC_MESH_LOD_SUPPORT::AVAILABLE;
}

// 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Uses_DerivedVisibilityGeometry
// 속성 민감도에 맞는 LOD에서 일반 드로우 범위가 준비됐는지 확인한다. 실험용 미리보기 범위와 구분한다.
bool_t CModel::Has_OrdinaryStaticMeshLod(uint32_t meshIndex) const
{
	// 판단 1. Client의 depth admission은 색상용 일반 LOD의 존재를 확인한다. slot5만
	// 추가된 mesh도 기본 카메라에서는 기존 LOD0 가림자 자격을 유지해야 한다.
	if (!Can_UseStaticMeshLod(meshIndex))
	{
		return false;
	}

	if (m_pAuthoredStaticLod)
	{
		return true;
	}

	const auto* lod = m_Meshes[meshIndex]->Get_StaticLod(Uses_AttributeSensitiveLod(meshIndex));

	return lod && lod->Has_OrdinaryRanges();
}

// 호출 위치 · Model_Geometry.cpp의 CModel::Get_StaticMeshSelectedIndexCount
// 뷰 기반 LOD 선택 결과를 첫 인덱스와 그릴 개수로 옮겨 메시 제출에서 사용할 수 있게 한다.
bool_t CModel::Get_StaticMeshDrawRange(
	uint32_t meshIndex, const MESH_SCREEN_LOD_DESC* view, uint32_t& count, uint32_t& firstIndex) const
{
	// 판단 1. 뷰 기반 LOD 선택 결과를 첫 인덱스와 그릴 개수로 옮겨 메시 제출에서 사용할 수 있게 한다.
	if (meshIndex >= m_Meshes.size() || !m_Meshes[meshIndex])
	{
		return false;
	}

	if (m_pAuthoredStaticLod)
	{
		f32_t unusedError = 0.f;

		return Get_StaticMeshLodRange(
			meshIndex,
			Get_StaticMeshLodLevel(meshIndex, view),
			count,
			firstIndex,
			unusedError);
	}

	MESH_SCREEN_LOD_DESC resolved{};
	view = Resolve_StaticMeshLodView(meshIndex, view, resolved);
	m_Meshes[meshIndex]->Select_StaticLod(view, count, firstIndex);

	return true;
}

// 대표 호출 위치 · MapGpuScene.cpp의 SelectGpuMeshLodRanges
// 지정한 미리보기 모드에서 점검할 구간을 조회한다. 해당 메시의 속성 보존 여부도 범위 선택에 반영한다.
bool_t CModel::Get_StaticMeshPreviewRange(
	uint32_t meshIndex,
	MESH_LOD_PREVIEW_MODE mode,
	uint32_t& level,
	uint32_t& count,
	uint32_t& firstIndex,
	f32_t& localError) const
{
	if (meshIndex >= m_Meshes.size() || !m_Meshes[meshIndex] || mode <= MESH_LOD_PREVIEW_MODE::AUTO ||
		mode >= MESH_LOD_PREVIEW_MODE::END)
	{
		return false;
	}

	// 판단 1. 재질·변형 지원 판정은 기존 경계를 따른다. 미지원 모델의 원본 draw는 계속 유효하다.
	if (m_pAuthoredStaticLod || !Can_UseStaticMeshLod(meshIndex))
	{
		level = 0u;
		count = Get_MeshIndexCount(meshIndex);
		firstIndex = 0u;
		localError = 0.f;
		return true;
	}

	return m_Meshes[meshIndex]
		->Get_StaticPreviewRange(mode, Uses_AttributeSensitiveLod(meshIndex), level, count, firstIndex, localError);
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Get_StaticMeshDrawRange
// LOD 번호를 명시해 해당 메시의 첫 인덱스·개수·오차 등 준비된 범위를 조회한다.
bool_t CModel::Get_StaticMeshLodRange(
	uint32_t meshIndex, uint32_t level, uint32_t& count, uint32_t& firstIndex, f32_t& localError) const
{
	// 판단 1. LOD 번호를 명시해 해당 메시의 첫 인덱스·개수·오차 등 준비된 범위를 조회한다.
	if (meshIndex >= m_Meshes.size() || !m_Meshes[meshIndex] || (level && !Can_UseStaticMeshLod(meshIndex)))
	{
		return false;
	}

	if (m_pAuthoredStaticLod)
	{
		if (level == AuthoredStaticLodLevel)
		{
			return m_pAuthoredStaticLod->Get_StaticMeshLodRange(meshIndex, 0u, count, firstIndex, localError);
		}

		if (level != 0u)
		{
			return false;
		}
	}

	return m_Meshes[meshIndex]
		->Get_StaticLodRange(level, Uses_AttributeSensitiveLod(meshIndex), count, firstIndex, localError);
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Render_InstancedIndirect
// 현재 뷰에서 사용할 메시 LOD를 골라 해당 레벨 번호를 반환한다.
uint32_t CModel::Get_StaticMeshLodLevel(uint32_t meshIndex, const MESH_SCREEN_LOD_DESC* view) const
{
	// 판단 1. 저작자가 넣은 LOD와 자동 LOD의 선택 경로를 구분한다. 적용할 메시나 선택 가능한 단계가 없으면 원래 메시 단계인 0을 반환한다.
	if (meshIndex >= m_Meshes.size() || !m_Meshes[meshIndex])
	{
		return 0u;
	}

	if (m_pAuthoredStaticLod)
	{
		return Can_UseStaticMeshLod(meshIndex) && Select_AuthoredStaticLod(view) ? AuthoredStaticLodLevel : 0u;
	}

	MESH_SCREEN_LOD_DESC resolved{};
	view = Resolve_StaticMeshLodView(meshIndex, view, resolved);
	uint32_t count = 0u, first = 0u;

	return m_Meshes[meshIndex]->Select_StaticLod(view, count, first);
}

// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Render_ColorProxyFallback
// 현재 뷰가 고른 LOD의 실제 인덱스 수를 반환해 원본 전체와 선택된 드로우 비용을 구별한다.
uint32_t CModel::Get_StaticMeshSelectedIndexCount(uint32_t meshIndex, const MESH_SCREEN_LOD_DESC* view) const
{
	uint32_t count = 0u, first = 0u;

	Get_StaticMeshDrawRange(meshIndex, view, count, first);

	return count;
}

// 원본 보관본에서 지정 정점의 위치·법선을 출력한다. 변형된 현재 GPU 버퍼를 읽어오지 않는다.
// 호출 위치 · FaceMorphApplier.cpp의 CFaceMorphApplier::Apply.
bool_t CModel::Get_MorphBaseVertex(
	uint32_t iMeshIndex, uint32_t iVertexIndex, float3_t& OutPosition, float3_t& OutNormal) const
{
	if (iMeshIndex >= m_Meshes.size())
	{
		return false;
	}

	return m_Meshes[iMeshIndex]->Get_MorphBaseVertex(iVertexIndex, OutPosition, OutNormal);
}

// 지정 메시의 정점 버퍼를 독립화해 한 인스턴스의 morph 수정이 공유 원형이나 다른 인스턴스에 전파되지 않게 한다.
// 호출 위치 · FaceMorphApplier.cpp의 CFaceMorphApplier::Apply
HRESULT CModel::Make_MeshVertexBuffer_Unique(uint32_t iMeshIndex)
{
	if (iMeshIndex >= m_Meshes.size())
	{
		return E_INVALIDARG;
	}

	return m_Meshes[iMeshIndex]->Make_VertexBuffer_Unique();
}

// 정점 번호와 대응 위치·법선 배열을 지정 메시의 변형 버퍼에 반영한다.
// 호출 위치 · FaceMorphApplier.cpp의 CFaceMorphApplier::Apply
HRESULT CModel::Update_Mesh_Vertices(
	uint32_t iMeshIndex,
	const vector<uint32_t>& iVertexIndices,
	const vector<float3_t>& Positions,
	const vector<float3_t>& Normals)
{
	if (iMeshIndex >= m_Meshes.size())
	{
		return E_INVALIDARG;
	}

	return m_Meshes[iMeshIndex]->Update_Vertices(iVertexIndices, Positions, Normals);
}

// 지정 메시의 변형된 정점을 보관한 기본 정점 데이터로 되돌린다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CModel::Reset_Mesh_Vertices에 대한 명시적 호출식을 확인하지 못했다.
HRESULT CModel::Reset_Mesh_Vertices(uint32_t iMeshIndex)
{
	if (iMeshIndex >= m_Meshes.size())
	{
		return E_INVALIDARG;
	}

	return m_Meshes[iMeshIndex]->Reset_Vertices();
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Render
// 뷰와 모델 경계의 가까운 거리로 저작 LOD의 전환 거리 도달 여부를 결정한다. 유한한 거리만 선택에 사용한다.
bool_t CModel::Select_AuthoredStaticLod(const MESH_SCREEN_LOD_DESC* view) const
{
	// 판단 1. 원본 구의 카메라 최근접 거리(m)만 소비한다. shadow/no-view와 잘못된 입력은 원본이다.
	// 전역 MeshLodEnabled·AUTO 화면 오차는 사용자가 저장한 모델 정책을 덮어쓰지 않는다.
	if (!m_pAuthoredStaticLod || !view)
	{
		return false;
	}

	const auto& b = view->viewBounds;

	if (!std::isfinite(b.x) || !std::isfinite(b.y) || !std::isfinite(b.z) || !std::isfinite(b.w) || b.w <= 0.f)
	{
		return false;
	}

	const double nearest = std::sqrt(double(b.x) * b.x + double(b.y) * b.y + double(b.z) * b.z) - b.w;

	return std::isfinite(nearest) && nearest >= m_fAuthoredStaticLodDistance;
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Can_ShareStaticInstanceStateWith
// 두 모델에 저작된 대체 LOD와 전환 거리 정책이 같은지 확인해 묶음 제출 시 서로 다른 표시 선택이 섞이지 않게 한다.
bool_t CModel::Has_SameAuthoredStaticLodPolicy(const CModel& other) const
{
	// 판단 1. 두 모델을 같은 정적 배치로 그리려면 저작 LOD의 유무와 전환 거리·대체 메시가 같아야 한다. 어느 한 모델만 먼저 저해상도 메시로 바뀌는 조합은 제외한다.
	if (Has_AuthoredStaticLod() != other.Has_AuthoredStaticLod())
	{
		return false;
	}

	return !m_pAuthoredStaticLod || (m_fAuthoredStaticLodDistance == other.m_fAuthoredStaticLodDistance &&
									 m_pAuthoredStaticLod->m_Meshes == other.m_pAuthoredStaticLod->m_Meshes);
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Prepare_OrderedStaticGeometry
// 현재 정적 메시·재질 상태가 순서를 보존하는 기하 결합에 적합한지 확인한다. 필요한 입력이 빠지면 준비를 시작하지 않는다.
bool_t CModel::Can_UseOrderedStaticGeometry(const uint32_t iFirstMesh, const uint32_t iMeshCount) const
{
	// 판단 1. 현재 정적 메시·재질 상태가 순서를 보존하는 기하 결합에 적합한지 확인한다. 필요한 입력이 빠지면 준비를 시작하지 않는다.
	if (m_pAuthoredStaticLod || MODEL::NONANIM != m_eType || nullptr == m_pOrderedStaticGeometrySource ||
		iMeshCount < 2u || iFirstMesh >= m_Meshes.size() || iMeshCount > m_Meshes.size() - iFirstMesh ||
		m_pOrderedStaticGeometrySource->size() != m_Meshes.size())
	{
		return false;
	}

	for (uint32_t i = iFirstMesh; i < iFirstMesh + iMeshCount; ++i)
	{
		if (nullptr == m_Meshes[i] || m_Meshes[i]->Has_MorphBaseVertices() ||
			(*m_pOrderedStaticGeometrySource)[i].vertexKind != MODEL_VERTEX_KIND::STATIC)
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Render
// 호출자가 준 뷰에 메시별 LOD 정책을 조합해 선택 계산에 사용할 뷰 설명을 돌려준다.
const MESH_SCREEN_LOD_DESC* CModel::Resolve_StaticMeshLodView(
	uint32_t meshIndex, const MESH_SCREEN_LOD_DESC* input, MESH_SCREEN_LOD_DESC& resolved) const
{
	// 판단 1. 호출자가 준 뷰에 메시별 LOD 정책을 조합해 선택 계산에 사용할 뷰 설명을 돌려준다.
	if (m_pAuthoredStaticLod || !input || !Can_UseStaticMeshLod(meshIndex))
	{
		return nullptr;
	}

	resolved = *input;
	resolved.attributeSensitive = Uses_AttributeSensitiveLod(meshIndex);

	return &resolved;
}

// 대표 호출 위치 · Model_Geometry.cpp의 CModel::Render_InstancedIndirect
// 메시가 쓰는 재질의 표면 계열·정점 채널을 바탕으로 속성 보존 경로를 선택한다.
bool_t CModel::Uses_AttributeSensitiveLod(uint32_t meshIndex) const
{
	const auto* surface = Get_MaterialSurface(meshIndex);

	// 기존 불투명 BG만 v3 원경 규칙을 유지한다. alpha/paint/terrain 등은 UV 가중치를
	// 원경에도 낮추지 않고 RGBA 오차 가중치를 높인 별도 v4 index cache를 소비한다.
	return !surface || surface->family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED ||
		   (surface->sourceBgFlags & 64u) != 0u || surface->pbrAlphaMasked ||
		   Has_MaterialTexture(meshIndex, aiTextureType_OPACITY);
}
NS_END
