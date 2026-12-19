#include "Model.h"
#include "Engine_StdDefines.h"
#include "Animation.h"
#include "Bone.h"
#include "Mesh.h"

// 로드한 기하와 현재 포즈에서 피킹·가림·컬링 경계를 계산한다. 조회 중 클립 시계를 진행하지 않는다.

// 호출 위치 · Model.cpp의 CModel::Initialize_Prototype
// 새 모델의 정점을 누적하기 전 최소·최대값과 유효 플래그를 초기화한다.

NS_BEGIN(Engine)
// 대표 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Try_ProjectCaptureTargetBounds
// 현재 포즈와 별개로 바인드 포즈 기하에서 준비한 모델 경계가 유효할 때만 최소·최대를 출력한다.
bool_t CModel::Try_GetBindGeometryBounds(float3_t& minimum, float3_t& maximum) const
{
	// 판단 1. 현재 포즈와 별개로 바인드 포즈 기하에서 준비한 모델 경계가 유효할 때만 최소·최대를 출력한다.
	if (MODEL::NONANIM == m_eType && m_bHasLocalBounds)
	{
		minimum = m_vLocalBoundsMin;
		maximum = m_vLocalBoundsMax;
		return true;
	}

	if (!m_bHasBindGeometryBounds)
	{
		return false;
	}

	minimum = m_vBindGeometryBoundsMin;
	maximum = m_vBindGeometryBoundsMax;

	return true;
}

void CModel::Reset_LocalBounds()
{
	const f32_t maximum = (numeric_limits<f32_t>::max)();

	m_vLocalBoundsMin = float3_t(maximum, maximum, maximum);
	m_vLocalBoundsMax = float3_t(-maximum, -maximum, -maximum);
	m_bHasLocalBounds = false;
	m_bHasBindGeometryBounds = false;
	m_vBindGeometryBoundsMin = float3_t(maximum, maximum, maximum);
	m_vBindGeometryBoundsMax = float3_t(-maximum, -maximum, -maximum);
}

// 호출 위치 · Model.cpp의 CModel::Ready_Meshes
// 유한한 위치를 모델 로컬 AABB에 포함한다. 비유한 값으로 이후의 공간 판정이 오염되지 않게 한다.
void CModel::Include_LocalPosition(fvector_t vPosition)
{
	float3_t position{};

	XMStoreFloat3(&position, vPosition);

	// 판단 1. 유한한 위치를 모델 로컬 AABB에 포함한다. 비유한 값으로 이후의 공간 판정이 오염되지 않게 한다.
	if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
	{
		return;
	}

	m_vLocalBoundsMin.x = (min)(m_vLocalBoundsMin.x, position.x);
	m_vLocalBoundsMin.y = (min)(m_vLocalBoundsMin.y, position.y);
	m_vLocalBoundsMin.z = (min)(m_vLocalBoundsMin.z, position.z);
	m_vLocalBoundsMax.x = (max)(m_vLocalBoundsMax.x, position.x);
	m_vLocalBoundsMax.y = (max)(m_vLocalBoundsMax.y, position.y);
	m_vLocalBoundsMax.z = (max)(m_vLocalBoundsMax.z, position.z);
	m_bHasLocalBounds = true;
}
NS_END

// 대표 호출 위치 · Model_SpatialQueries.cpp의 CModel::Try_PickStaticSurface
// 월드 광선을 모델 공간으로 변환해 CPU가 보관한 메시 삼각형과 같은 좌표에서 교차 검사하도록 한다.
static bool Make_ModelPickRay(
	const float4x4_t& world,
	const float3_t& rayOrigin,
	const float3_t& rayDirection,
	vector_t& origin,
	vector_t& direction,
	float& localLength,
	float& windingSign)
{
	const auto finite = [](vector_t value)
	{
		return !XMVector3IsNaN(value) && !XMVector3IsInfinite(value);
	};
	const vector_t ray = XMLoadFloat3(&rayDirection);
	const float rayLength = XMVectorGetX(XMVector3Length(ray));

	if (!finite(ray) || !finite(XMLoadFloat3(&rayOrigin)) || !std::isfinite(rayLength) || rayLength <= 1.e-8f)
	{
		return false;
	}

	for (const auto& row : world.m)
	{
		for (const float value : row)
		{
			if (!std::isfinite(value))
			{
				return false;
			}
		}
	}

	// 판단 1. world 변환은 affine이어야 한다. 역변환 ray를 직선으로 다룰 수 없는 projective 행렬은 거부한다.
	if (world._14 != 0.f || world._24 != 0.f || world._34 != 0.f || world._44 != 1.f)
	{
		return false;
	}

	vector_t determinant;
	const matrix_t inverse = XMMatrixInverse(&determinant, XMLoadFloat4x4(&world));
	const float det = XMVectorGetX(determinant);

	if (!std::isfinite(det) || det == 0.f)
	{
		return false;
	}

	origin = XMVector3TransformCoord(XMLoadFloat3(&rayOrigin), inverse);

	const vector_t localRay = XMVector3TransformNormal(ray / rayLength, inverse);
	localLength = XMVectorGetX(XMVector3Length(localRay));

	if (!finite(origin) || !finite(localRay) || !std::isfinite(localLength) || localLength <= 0.f)
	{
		return false;
	}

	direction = localRay / localLength;
	windingSign = det < 0.f ? -1.f : 1.f;

	return true;
}

NS_BEGIN(Engine)
// 대표 호출 위치 · Model_SpatialQueries.cpp의 CModel::Try_PickCurrentPose
// 현재 골격 포즈를 반영한 메시 경계를 계산해 유효한 최소·최대만 출력한다.
bool_t CModel::Try_GetCurrentPoseBounds(float3_t& minimum, float3_t& maximum) const
{
	// 판단 1. 현재 골격 포즈를 반영한 메시 경계를 계산해 유효한 최소·최대만 출력한다.
	if (MODEL::NONANIM == m_eType)
	{
		if (!m_bHasLocalBounds)
		{
			return false;
		}

		minimum = m_vLocalBoundsMin;
		maximum = m_vLocalBoundsMax;
		return true;
	}

	if (MODEL::ANIM != m_eType || m_Meshes.empty())
	{
		return false;
	}

	const float limit = (numeric_limits<float>::max)();
	vector_t low = XMVectorReplicate(limit), high = XMVectorReplicate(-limit);
	bool hasPoint = false;

	for (const auto& mesh : m_Meshes)
	{
		if (!mesh || mesh->m_hasUniqueVertexBuffer || mesh->m_BoneVertexBounds.size() != mesh->m_iNumBones ||
			mesh->m_BoneIndices.size() != mesh->m_iNumBones || mesh->m_OffsetMatrices.size() != mesh->m_iNumBones)
		{
			return false;
		}

		for (uint32_t index = 0u; index < mesh->m_iNumBones; ++index)
		{
			const auto& bounds = mesh->m_BoneVertexBounds[index];

			if (!bounds.valid)
			{
				continue;
			}

			const uint32_t bone = mesh->m_BoneIndices[index];

			if (bone >= m_Bones.size() || !m_Bones[bone])
			{
				return false;
			}

			// GPU palette와 같은 inverse-bind * combined 순서다. combined에 포함된 asset pretransform을 중복 적용하지 않는다.
			const matrix_t skin =
				XMLoadFloat4x4(&mesh->m_OffsetMatrices[index]) * m_Bones[bone]->Get_CombinedTransformationMatrix();

			// 판단 2. 본별 로컬 상자의 여덟 모서리를 현재 포즈로 변환해 전체 경계를 다시 합친다. 축 정렬 상자의 최솟값과 최댓값 두 점만 옮기면 회전한 본의 일부가 잘릴 수 있다.
			for (uint32_t corner = 0u; corner < 8u; ++corner)
			{
				const vector_t point = XMVector3TransformCoord(
					XMVectorSet(
						(corner & 1u) ? bounds.maximum.x : bounds.minimum.x,
						(corner & 2u) ? bounds.maximum.y : bounds.minimum.y,
						(corner & 4u) ? bounds.maximum.z : bounds.minimum.z,
						1.f),
					skin);

				if (XMVector3IsNaN(point) || XMVector3IsInfinite(point))
				{
					return false;
				}

				low = XMVectorMin(low, point);
				high = XMVectorMax(high, point);
				hasPoint = true;
			}
		}
	}

	if (!hasPoint)
	{
		return false;
	}

	// 모델 배율은 그대로 두고, 정규화한 스키닝 가중치의 반올림 오차만큼 경계 상자를 넓힌다.
	const vector_t margin = XMVectorReplicate(1.e-4f);

	XMStoreFloat3(&minimum, XMVectorSubtract(low, margin));
	XMStoreFloat3(&maximum, XMVectorAdd(high, margin));

	return true;
}

// 호출 위치 · ActorObject.cpp의 CActorObject::Can_DeferAnimationPose
// 현재 모델이 준비한 애니메이션 포괄 구의 반지름을 조회한다. 지원하지 않는 변형을 정적 경계로 간주하지 않게 성공 여부를 확인한다.
bool_t CModel::Try_GetAnimationEnvelopeRadius(f32_t& radius) const
{
	// 판단 1. 현재 모델이 준비한 애니메이션 포괄 구의 반지름을 조회한다. 지원하지 않는 변형을 정적 경계로 간주하지 않게 성공 여부를 확인한다.
	if (m_bAnimationEnvelopeExternalPose || m_bExplicitAnimationPose || m_fAnimationSpeed < 0.f ||
		m_fBlendElapsed < 0.f)
	{
		return false;
	}

	for (const auto& mesh : m_Meshes)
	{
		if (!mesh || mesh->m_hasUniqueVertexBuffer)
		{
			return false;
		}
	}

	if (!m_bAnimationEnvelopeAttempted)
	{
		m_bAnimationEnvelopeAttempted = true;
		m_fAnimationEnvelopeRadius = -1.f;
		Build_AnimationEnvelopeRadius(m_fAnimationEnvelopeRadius);
	}

	if (!std::isfinite(m_fAnimationEnvelopeRadius) || m_fAnimationEnvelopeRadius <= 0.f)
	{
		return false;
	}

	radius = m_fAnimationEnvelopeRadius;

	return true;
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Try_PickPresentation
// 현재 포즈가 적용된 기하와 월드 광선을 검사한다. 포즈·메시 입력이 유효하고 교차한 경우에만 결과를 사용한다.
bool_t CModel::Try_PickCurrentPose(
	const float4x4_t& world, const float3_t& rayOrigin, const float3_t& rayDirection, f32_t& distance) const
{
	uint32_t meshIndex = 0u;

	return Try_PickCurrentPose(world, rayOrigin, rayDirection, distance, meshIndex);
}

// 대표 호출 위치 · Model_SpatialQueries.cpp의 CModel::Try_PickCurrentPose
// 현재 포즈가 적용된 기하와 월드 광선을 검사한다. 포즈·메시 입력이 유효하고 교차한 경우에만 결과를 사용한다.
bool_t CModel::Try_PickCurrentPose(
	const float4x4_t& world,
	const float3_t& rayOrigin,
	const float3_t& rayDirection,
	f32_t& distance,
	uint32_t& meshIndex) const
{
	const auto finite = [](vector_t value)
	{
		return !XMVector3IsNaN(value) && !XMVector3IsInfinite(value);
	};
	vector_t origin, direction;
	float localLength = 0.f, windingSign = 1.f;

	// 판단 1. 현재 포즈가 적용된 기하와 월드 광선을 검사한다. 포즈·메시 입력이 유효하고 교차한 경우에만 결과를 사용한다.
	if (!Make_ModelPickRay(world, rayOrigin, rayDirection, origin, direction, localLength, windingSign))
	{
		return false;
	}

	float3_t minimum, maximum;

	if (!Try_GetCurrentPoseBounds(minimum, maximum))
	{
		return false;
	}

	BoundingBox bounds;
	BoundingBox::CreateFromPoints(bounds, XMLoadFloat3(&minimum), XMLoadFloat3(&maximum));
	float boundDistance;

	if (!bounds.Intersects(origin, direction, boundDistance))
	{
		return false;
	}

	float closest = (numeric_limits<float>::max)();
	bool hit = false;
	uint32_t closestMesh = 0u;

	for (uint32_t meshOrdinal = 0u; meshOrdinal < m_Meshes.size(); ++meshOrdinal)
	{
		const auto& mesh = m_Meshes[meshOrdinal];

		if (!mesh || mesh->m_hasUniqueVertexBuffer || !mesh->m_PickGeometry)
		{
			continue;
		}

		const auto& geometry = *mesh->m_PickGeometry;

		if (!geometry.skinned)
		{
			float candidate;

			if (mesh->Try_PickStaticLocal(origin, direction, closest, 0.f, candidate) && candidate < closest)
			{
				closest = candidate;
				closestMesh = meshOrdinal;
				hit = true;
			}

			continue;
		}

		vector<float4x4_t> palette;

		// 판단 2. 스킨 정점은 현재 본 포즈에 따라 화면 위치가 달라진다. 이 경우 정적 원본 위치 대신 현재 자세의 geometry로 광선 교차를 판단한다.
		if (geometry.skinned)
		{
			if (mesh->m_iNumBones == 0u || mesh->m_iNumBones > 512u)
			{
				continue;
			}

			palette.resize(mesh->m_iNumBones);
			mesh->Build_SkinPalette(m_Bones, palette.data());
		}

		vector<float3_t> positions(geometry.vertices.size());
		bool valid = true;

		for (size_t index = 0; index < geometry.vertices.size(); ++index)
		{
			const auto& vertex = geometry.vertices[index];
			vector_t position = XMLoadFloat3(&vertex.position);

			if (geometry.skinned)
			{
				const uint32_t bones[] = {vertex.bones.x, vertex.bones.y, vertex.bones.z, vertex.bones.w};
				const float weights[] = {vertex.weights.x, vertex.weights.y, vertex.weights.z, vertex.weights.w};
				position = XMVectorZero();

				for (size_t lane = 0; lane < 4u; ++lane)
				{
					if (bones[lane] >= palette.size())
					{
						valid = false;
						break;
					}

					position +=
						XMVector3TransformCoord(XMLoadFloat3(&vertex.position), XMLoadFloat4x4(&palette[bones[lane]])) *
						weights[lane];
				}
			}

			if (!valid || !finite(position))
			{
				valid = false;
				break;
			}

			XMStoreFloat3(&positions[index], position);
		}

		if (!valid)
		{
			continue;
		}

		for (size_t index = 0; index + 2u < geometry.indices.size(); index += 3u)
		{
			const auto a = geometry.indices[index], b = geometry.indices[index + 1u], c = geometry.indices[index + 2u];

			if (a >= positions.size() || b >= positions.size() || c >= positions.size())
			{
				continue;
			}

			float candidate;

			if (TriangleTests::Intersects(
					origin,
					direction,
					XMLoadFloat3(&positions[a]),
					XMLoadFloat3(&positions[b]),
					XMLoadFloat3(&positions[c]),
					candidate) &&
				candidate < closest)
			{
				closest = candidate;
				closestMesh = meshOrdinal;
				hit = true;
			}
		}
	}

	if (!hit)
	{
		return false;
	}

	const float worldDistance = closest / localLength;

	if (!std::isfinite(worldDistance))
	{
		return false;
	}

	distance = worldDistance;
	meshIndex = closestMesh;

	return true;
}

// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Try_PickMovementSurface
// 모델 공간 광선으로 정적 메시 표면을 검사해 실제 맞은 위치까지의 거리와 메시 정보를 반환한다.
bool_t CModel::Try_PickStaticSurface(
	const uint32_t meshIndex,
	const float4x4_t& world,
	const float3_t& rayOrigin,
	const float3_t& rayDirection,
	const f32_t maxDistance,
	const PICK_CULL_MODE cullMode,
	f32_t& distance) const
{
	// 판단 1. 원본 삼각형이 변하지 않는 정적 모델에만 이 경로를 사용한다. 월드 광선을 로컬로 바꾼 뒤 경계 상자를 먼저 검사해 먼 메시의 삼각형 탐색을 건너뛴다.
	if (MODEL::NONANIM != m_eType || meshIndex >= m_Meshes.size() || !m_Meshes[meshIndex] || !m_bHasLocalBounds ||
		!std::isfinite(maxDistance) || maxDistance < 0.f ||
		(cullMode != PICK_CULL_MODE::NONE && cullMode != PICK_CULL_MODE::BACK && cullMode != PICK_CULL_MODE::FRONT))
	{
		return false;
	}

	vector_t origin, direction;
	float localLength = 0.f, windingSign = 1.f;

	if (!Make_ModelPickRay(world, rayOrigin, rayDirection, origin, direction, localLength, windingSign))
	{
		return false;
	}

	const float localLimit = static_cast<float>((std::min)(static_cast<double>(maxDistance) * localLength,
														   static_cast<double>((numeric_limits<float>::max)())));
	BoundingBox bounds;
	BoundingBox::CreateFromPoints(bounds, XMLoadFloat3(&m_vLocalBoundsMin), XMLoadFloat3(&m_vLocalBoundsMax));
	float entry = 0.f;

	if (!bounds.Intersects(origin, direction, entry) || entry > localLimit)
	{
		return false;
	}

	const float cullSign =
		cullMode == PICK_CULL_MODE::NONE ? 0.f : windingSign * (cullMode == PICK_CULL_MODE::BACK ? 1.f : -1.f);
	float localDistance = 0.f;

	if (!m_Meshes[meshIndex]->Try_PickStaticLocal(origin, direction, localLimit, cullSign, localDistance))
	{
		return false;
	}

	const float worldDistance = localDistance / localLength;

	if (!std::isfinite(worldDistance) || worldDistance > maxDistance)
	{
		return false;
	}

	distance = worldDistance;

	return true;
}

// 대표 호출 위치 · MapStaticBatchObject.cpp의 CMapStaticBatchObject::Try_GetStaticOcclusionDesc
// 정적 원본 메시에서 인덱스와 CPU 피킹 기하를 빌린다. 클러스터·프록시, 변형된 정점 버퍼나 불완전한 기하를 가림 깊이에 제공하지 않는다.
bool_t CModel::Try_GetStaticOcclusionMesh(const uint32_t meshIndex, STATIC_OCCLUSION_MESH& output) const
{
	if (MODEL::NONANIM != m_eType || m_StaticCluster || m_StaticProxy || meshIndex >= m_Meshes.size())
	{
		return false;
	}

	const auto& mesh = m_Meshes[meshIndex];

	if (!mesh || mesh->m_hasUniqueVertexBuffer || !mesh->m_PickGeometry)
	{
		return false;
	}

	const auto& geometry = *mesh->m_PickGeometry;

	// 판단 1. 초기화 때 모든 index·참조 정점을 검증한다. 삼각형이 걸러졌다면 원래 IB를 그대로 사용할 수 없다.
	if (geometry.skinned || geometry.vertices.empty() || geometry.nodes.empty() ||
		geometry.vertices.size() > (numeric_limits<uint32_t>::max)() || geometry.indices.empty() ||
		geometry.indices.size() % 3u != 0u || geometry.triangles.size() != geometry.indices.size() / 3u)
	{
		return false;
	}

	static_assert(offsetof(CMesh::PICK_VERTEX, position) == 0u);
	output = {
		&geometry.vertices.front().position.x,
		static_cast<uint32_t>(geometry.vertices.size()),
		static_cast<uint32_t>(sizeof(CMesh::PICK_VERTEX)),
		geometry.indices};

	return true;
}

// 호출 위치 · Model_SpatialQueries.cpp의 CModel::Try_GetAnimationEnvelopeRadius
// 골격과 지원하는 클립에서 보수적인 모델 공간 포괄 반지름을 준비한다. 근거가 부족하면 안전한 컬링 경계로 공개하지 않는다.
bool_t CModel::Build_AnimationEnvelopeRadius(f32_t& radius) const
{
	if (MODEL::ANIM != m_eType || m_Bones.empty() || m_Animations.empty() || m_Meshes.empty() ||
		m_BoneRestLocalTransforms.size() != m_Bones.size())
	{
		return false;
	}

	const auto matrixEnvelope = [](const float4x4_t& m, double& stretch, array<double, 3>& translation)
	{
		const float* values = &m._11;

		for (size_t i = 0; i < 16; ++i)
		{
			if (!std::isfinite(values[i]))
			{
				return false;
			}
		}

		if (m._14 != 0.f || m._24 != 0.f || m._34 != 0.f || m._44 != 1.f)
		{
			return false;
		}

		// A*A^T의 Gershgorin 상계의 제곱근으로 shear를 포함한 최대 stretch를 제한한다.
		double squaredStretch = 0.;

		for (size_t row = 0; row < 3; ++row)
		{
			double sum = 0.;

			for (size_t other = 0; other < 3; ++other)
			{
				double dot = 0.;

				for (size_t axis = 0; axis < 3; ++axis)
				{
					dot += double(values[row * 4 + axis]) * values[other * 4 + axis];
				}

				sum += std::abs(dot);
			}

			squaredStretch = (std::max)(squaredStretch, sum);
		}

		stretch = std::sqrt(squaredStretch) * 1.0001;
		translation = {std::abs(double(m._41)), std::abs(double(m._42)), std::abs(double(m._43))};
		return std::isfinite(stretch);
	};
	const auto length = [](const array<double, 3>& v)
	{
		return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	};
	vector<array<double, 3>> localTranslation(m_Bones.size());
	vector<double> localScale(m_Bones.size()), combinedScale(m_Bones.size()), combinedRadius(m_Bones.size());

	for (size_t i = 0; i < m_Bones.size(); ++i)
	{
		if (!m_Bones[i] || !matrixEnvelope(m_BoneRestLocalTransforms[i], localScale[i], localTranslation[i]))
		{
			return false;
		}
	}

	for (const auto& animation : m_Animations)
	{
		if (!animation || !animation->Accumulate_TransformEnvelope(localTranslation, localScale))
		{
			return false;
		}
	}

	if (m_iRootMotionBoneIndex >= 0)
	{
		if (size_t(m_iRootMotionBoneIndex) >= localTranslation.size() || m_iRootMotionVerticalAxis < -1 ||
			m_iRootMotionVerticalAxis > 2 || !std::isfinite(m_fRootMotionVerticalScale) ||
			m_fRootMotionVerticalScale < 0.f)
		{
			return false;
		}

		const double rest[3] = {
			m_vRootMotionRestTranslation.x,
			m_vRootMotionRestTranslation.y,
			m_vRootMotionRestTranslation.z};
		auto& bound = localTranslation[size_t(m_iRootMotionBoneIndex)];

		for (size_t axis = 0; axis < 3; ++axis)
		{
			if (!std::isfinite(rest[axis]))
			{
				return false;
			}

			bound[axis] = int32_t(axis) == m_iRootMotionVerticalAxis
							  ? std::abs(rest[axis] * (1. - m_fRootMotionVerticalScale)) +
									bound[axis] * m_fRootMotionVerticalScale
							  : std::abs(rest[axis]);
		}
	}

	double preScale = 0.;
	array<double, 3> preTranslation{};

	if (!matrixEnvelope(m_PreTransformMatrix, preScale, preTranslation))
	{
		return false;
	}

	for (size_t i = 0; i < m_Bones.size(); ++i)
	{
		const int32_t parent = m_Bones[i]->Get_ParentBoneIndex();

		if (parent < -1 || (parent >= 0 && size_t(parent) >= i))
		{
			return false;
		}

		const double parentScale = parent < 0 ? preScale : combinedScale[size_t(parent)];
		const double parentRadius = parent < 0 ? length(preTranslation) : combinedRadius[size_t(parent)];
		combinedScale[i] = localScale[i] * parentScale;
		combinedRadius[i] = length(localTranslation[i]) * parentScale + parentRadius;

		if (!std::isfinite(combinedScale[i]) || !std::isfinite(combinedRadius[i]))
		{
			return false;
		}
	}

	double result = 0.;
	bool hasVertex = false;

	for (const auto& mesh : m_Meshes)
	{
		if (!mesh || mesh->m_hasUniqueVertexBuffer || mesh->m_BoneVertexBounds.size() != mesh->m_iNumBones ||
			mesh->m_BoneIndices.size() != mesh->m_iNumBones || mesh->m_OffsetMatrices.size() != mesh->m_iNumBones)
		{
			return false;
		}

		for (size_t index = 0; index < mesh->m_iNumBones; ++index)
		{
			const auto& bounds = mesh->m_BoneVertexBounds[index];

			if (!bounds.valid)
			{
				continue;
			}

			const uint32_t bone = mesh->m_BoneIndices[index];

			if (bone >= m_Bones.size())
			{
				return false;
			}

			const auto& offset = mesh->m_OffsetMatrices[index];

			for (const auto& row : offset.m)
			{
				for (const float value : row)
				{
					if (!std::isfinite(value))
					{
						return false;
					}
				}
			}

			// 판단 1. inverse-bind의 양수 동차 배율은 실제 w로 나눈다. GPU가 동차 가중치를 정규화하면 양수 skin weight의 볼록 결합이 유지된다.
			if (offset._14 != 0.f || offset._24 != 0.f || offset._34 != 0.f || offset._44 <= 0.f)
			{
				return false;
			}

			const double inverseW = 1. / double(offset._44);

			for (uint32_t corner = 0; corner < 8; ++corner)
			{
				const double x = (corner & 1u) ? bounds.maximum.x : bounds.minimum.x;
				const double y = (corner & 2u) ? bounds.maximum.y : bounds.minimum.y;
				const double z = (corner & 4u) ? bounds.maximum.z : bounds.minimum.z;
				const array<double, 3> point = {
					x * offset._11 + y * offset._21 + z * offset._31 + offset._41,
					x * offset._12 + y * offset._22 + z * offset._32 + offset._42,
					x * offset._13 + y * offset._23 + z * offset._33 + offset._43};
				const double bound = length(point) * inverseW * combinedScale[bone] + combinedRadius[bone];

				if (!std::isfinite(bound))
				{
					return false;
				}

				result = (std::max)(result, bound);
				hasVertex = true;
			}
		}
	}

	// 판단 2. CMesh가 허용한 스키닝 가중치는 음수가 아니며 합이 1이다. 따라서 가중
	// 평균 위치는 이 구 안에 있다. 부동소수점 합산 오차만큼 반지름에 여유를 둔다.
	result = result * 1.0001 + .0001;

	if (!hasVertex || result <= 0. || result >= (numeric_limits<float>::max)())
	{
		return false;
	}

	radius = std::nextafter(static_cast<float>(result), (numeric_limits<float>::infinity)());

	return true;
}

// 호출 위치 · Model.cpp의 CModel::Ready_Meshes
// 유한한 바인드 포즈 정점을 모델 공간 경계에 누적해 애니메이션 전 기하의 범위를 보존한다.
void CModel::Include_BindGeometryPosition(fvector_t value)
{
	float3_t position;

	XMStoreFloat3(&position, value);

	// 판단 1. 유한한 바인드 포즈 정점을 모델 공간 경계에 누적해 애니메이션 전 기하의 범위를 보존한다.
	if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
	{
		return;
	}

	m_vBindGeometryBoundsMin.x = (std::min)(m_vBindGeometryBoundsMin.x, position.x);
	m_vBindGeometryBoundsMin.y = (std::min)(m_vBindGeometryBoundsMin.y, position.y);
	m_vBindGeometryBoundsMin.z = (std::min)(m_vBindGeometryBoundsMin.z, position.z);
	m_vBindGeometryBoundsMax.x = (std::max)(m_vBindGeometryBoundsMax.x, position.x);
	m_vBindGeometryBoundsMax.y = (std::max)(m_vBindGeometryBoundsMax.y, position.y);
	m_vBindGeometryBoundsMax.z = (std::max)(m_vBindGeometryBoundsMax.z, position.z);
	m_bHasBindGeometryBounds = true;
}
NS_END
