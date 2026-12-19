#include "FaceMorphApplier.h"
#include "Client_StdDefines.h"
#include "Model.h"
#include <cctype>
#include <cstring>

static constexpr f32_t WEIGHT_EPSILON = 1e-4f;

// 호출 위치 · CFaceMorphApplier::Set_Weight_ByName
// strLeft.size() 값이 strRight.size()와 다른 경우 false를 반환한다. strLeft에 size를 전달한다.
static bool_t Is_Same_Name(const string& strLeft, const string& strRight)
{
	if (strLeft.size() != strRight.size())
	{
		return false;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0; i < strLeft.size(); ++i)
	{
		const int32_t iLeft = std::tolower(static_cast<unsigned char>(strLeft[i]));
		const int32_t iRight = std::tolower(static_cast<unsigned char>(strRight[i]));

		if (iLeft != iRight)
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Read_FaceMorphs
// Path 경로를 바이너리 스트림 stream으로 열어 읽는다.
static bool_t Read_File(const std::filesystem::path& Path, vector<uint8_t>& OutBytes)
{
	ifstream stream(Path, std::ios::binary | std::ios::ate);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!stream.is_open())
	{
		return false;
	}

	const std::streamsize iSize = stream.tellg();

	if (iSize <= 0)
	{
		return false;
	}

	stream.seekg(0, std::ios::beg);
	OutBytes.resize(static_cast<size_t>(iSize));

	return !!stream.read(reinterpret_cast<char_t*>(OutBytes.data()), iSize);
}

// 호출 위치 · Read_FaceMorphs
// 성공 경로에서 iAt에 sizeof(T)를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
template <typename T> static bool_t Read_Value(const vector<uint8_t>& Bytes, size_t& iAt, T& OutValue)
{
	// 판단 1. Read_FaceMorphs에서 이 반환값을 받으면 reserve 단계에 들어가기 전에 반환한다.
	if (iAt + sizeof(T) > Bytes.size())
	{
		return false;
	}

	std::memcpy(&OutValue, Bytes.data() + iAt, sizeof(T));
	iAt += sizeof(T);

	return true;
}

/* One .facemorphs morph record, decoded straight off disk: sparse (wedgeIndex,
	positionDelta, normalDelta) triples, in the file's own ascending-wedgeIndex order. Kept
	separate from CFaceMorphApplier::MORPH because a wedge does not become a runtime vertex
	until it is looked up in the .facemorphmap. */
// Read_FaceMorphs가 원본 wedge 번호별 위치·법선 변화량을 읽어 담는다. Initialize가 이를 런타임 메시의 대상 정점으로 대응시킨다.
struct RAW_MORPH
{
	string strName;
	vector<uint32_t> WedgeIndices;
	vector<float3_t> PositionDeltas;
	vector<float3_t> NormalDeltas;
};

// 호출 위치 · CFaceMorphApplier::Initialize
// Read_File(Path, Bytes) 검사를 통과하지 못한 경우 false를 반환한다. iVertexIndexBound 값을 인자 OutVertexIndexBound에 기록한다. Morph 항목을 OutMorphs 끝에 추가해 수집한 순서를 보존한다.
static bool_t Read_FaceMorphs(
	const std::filesystem::path& Path, uint32_t& OutVertexIndexBound, vector<RAW_MORPH>& OutMorphs)
{
	vector<uint8_t> Bytes;

	if (!Read_File(Path, Bytes))
	{
		return false;
	}

	size_t iAt = 0u;
	char_t Magic[8]{};

	if (iAt + 8u > Bytes.size())
	{
		return false;
	}

	std::memcpy(Magic, Bytes.data(), 8u);
	iAt += 8u;

	if (0 != std::memcmp(Magic, "LAFMORPH", 8u))
	{
		return false;
	}

	uint32_t iVersion = 0u, iBaseVertexCount = 0u, iVertexIndexBound = 0u, iMorphCount = 0u, iTotalVertexCount = 0u;

	// 판단 1. Read_Value도 iAt를 사용하므로 먼저 Read_Value의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_Value(Bytes, iAt, iVersion) || 1u != iVersion || !Read_Value(Bytes, iAt, iBaseVertexCount) ||
		!Read_Value(Bytes, iAt, iVertexIndexBound) || !Read_Value(Bytes, iAt, iMorphCount) ||
		!Read_Value(Bytes, iAt, iTotalVertexCount))
	{
		return false;
	}

	OutVertexIndexBound = iVertexIndexBound;
	OutMorphs.clear();
	OutMorphs.reserve(iMorphCount);

	for (uint32_t iMorph = 0u; iMorph < iMorphCount; ++iMorph)
	{
		uint32_t iNameLength = 0u;

		if (!Read_Value(Bytes, iAt, iNameLength) || iAt + iNameLength > Bytes.size())
		{
			return false;
		}

		RAW_MORPH Morph;
		Morph.strName.assign(reinterpret_cast<const char_t*>(Bytes.data() + iAt), iNameLength);
		iAt += iNameLength;
		iAt += (4u - (iNameLength % 4u)) % 4u;

		uint32_t iVertexCount = 0u;

		if (!Read_Value(Bytes, iAt, iVertexCount))
		{
			return false;
		}

		Morph.WedgeIndices.reserve(iVertexCount);
		Morph.PositionDeltas.reserve(iVertexCount);
		Morph.NormalDeltas.reserve(iVertexCount);

		for (uint32_t iVertex = 0u; iVertex < iVertexCount; ++iVertex)
		{
			uint32_t iWedgeIndex = 0u;
			float3_t vPositionDelta{}, vNormalDelta{};

			if (!Read_Value(Bytes, iAt, iWedgeIndex) || !Read_Value(Bytes, iAt, vPositionDelta) ||
				!Read_Value(Bytes, iAt, vNormalDelta))
			{
				return false;
			}

			Morph.WedgeIndices.push_back(iWedgeIndex);
			Morph.PositionDeltas.push_back(vPositionDelta);
			Morph.NormalDeltas.push_back(vNormalDelta);
		}

		OutMorphs.push_back(std::move(Morph));
	}

	return true;
}

// 호출 위치 · CFaceMorphApplier::Initialize
// Read_File(Path, Bytes) 검사를 통과하지 못한 경우 false를 반환한다. iSourceWedgeCount 값을 인자 OutSourceWedgeCount에 기록한다. 입력 Path와 Bytes를 Read_File에 전달한다.
static bool_t Read_FaceMorphMap(
	const std::filesystem::path& Path,
	uint32_t& OutSourceWedgeCount,
	vector<vector<pair<uint32_t, uint32_t>>>& OutTargetsByWedge)
{
	vector<uint8_t> Bytes;

	if (!Read_File(Path, Bytes))
	{
		return false;
	}

	size_t iAt = 0u;
	char_t Magic[8]{};

	if (iAt + 8u > Bytes.size())
	{
		return false;
	}

	std::memcpy(Magic, Bytes.data(), 8u);
	iAt += 8u;

	if (0 != std::memcmp(Magic, "LAFMVMAP", 8u))
	{
		return false;
	}

	uint32_t iVersion = 0u, iSourceWedgeCount = 0u, iMeshCount = 0u;

	// 판단 1. Read_Value도 iAt를 사용하므로 먼저 Read_Value의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_Value(Bytes, iAt, iVersion) || 2u != iVersion || !Read_Value(Bytes, iAt, iSourceWedgeCount) ||
		!Read_Value(Bytes, iAt, iMeshCount))
	{
		return false;
	}

	/* Per-mesh vertex counts follow the header for bounds validation on the tool side;
		this reader trusts CModel's own Get_MeshVertexCount() instead, so it only needs to
		skip past them here. */
	iAt += static_cast<size_t>(iMeshCount) * sizeof(uint32_t);

	OutSourceWedgeCount = iSourceWedgeCount;
	OutTargetsByWedge.assign(iSourceWedgeCount, {});

	for (uint32_t iWedge = 0u; iWedge < iSourceWedgeCount; ++iWedge)
	{
		uint32_t iTargetCount = 0u;

		if (!Read_Value(Bytes, iAt, iTargetCount))
		{
			return false;
		}

		vector<pair<uint32_t, uint32_t>>& Targets = OutTargetsByWedge[iWedge];
		Targets.reserve(iTargetCount);

		for (uint32_t iTarget = 0u; iTarget < iTargetCount; ++iTarget)
		{
			uint32_t iMeshIndex = 0u, iVertexIndex = 0u;

			if (!Read_Value(Bytes, iAt, iMeshIndex) || !Read_Value(Bytes, iAt, iVertexIndex))
			{
				return false;
			}

			Targets.emplace_back(iMeshIndex, iVertexIndex);
		}
	}

	return iAt == Bytes.size();
}

NS_BEGIN(Client)
// pModel가 유효해야 Initialize의 결과를 돌려준다. 조건이 맞지 않으면 false를 반환한다.
bool_t CFaceMorphApplier::Initialize(
	const shared_ptr<Engine::CModel>& pModel,
	const std::filesystem::path& FaceMorphsPath,
	const std::filesystem::path& FaceMorphMapPath)
{
	// 판단 1. Initialize 호출에 필요한 pModel의 조건을 먼저 확인한다. !pModel인 경우에는 false를 반환한다.
	if (!pModel)
	{
		return false;
	}

	return Initialize(*pModel, FaceMorphsPath, FaceMorphMapPath);
}

// 인덱스에 대응하는 얼굴 모프 이름을 빌려준다. 범위를 벗어나면 수명이 유지되는 빈 문자열을 반환한다.
const string& CFaceMorphApplier::Get_MorphName(const size_t iMorph) const
{
	static const string Empty;

	return iMorph < m_Morphs.size() ? m_Morphs[iMorph].strName : Empty;
}

// 해당 얼굴 모프의 현재 가중치를 반환한다. 인덱스가 범위를 벗어나면 0이다.
f32_t CFaceMorphApplier::Get_Weight(const size_t iMorph) const
{
	return iMorph < m_Morphs.size() ? m_Morphs[iMorph].fWeight : 0.f;
}

// 호출 위치 · CFaceMorphApplier::Set_Weight_ByName
// iMorph 값이 m_Morphs.size() 이상인 경우 또는 fWeight가 유한하지 않은 경우 false를 반환한다.
bool_t CFaceMorphApplier::Set_Weight(const size_t iMorph, const f32_t fWeight)
{
	// 판단 1. fWeight가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (iMorph >= m_Morphs.size() || !std::isfinite(fWeight))
	{
		return false;
	}

	const f32_t fClamped = std::clamp(fWeight, 0.f, 1.f);
	MORPH& Morph = m_Morphs[iMorph];

	if (std::fabs(fClamped - Morph.fWeight) > WEIGHT_EPSILON)
	{
		Morph.fWeight = fClamped;
		m_isDirty = true;
	}

	return true;
}

// 이름이 일치하는 얼굴 모프를 찾아 인덱스 기반 Set_Weight로 변경한다.
// 직접 호출 위치 · CCharacter::Set_FaceMorphWeight(Character.h).
bool_t CFaceMorphApplier::Set_Weight_ByName(const string& strName, const f32_t fWeight)
{
	// 판단 1. 찾지 못하면 false다.
	for (size_t i = 0; i < m_Morphs.size(); ++i)
	{
		if (Is_Same_Name(m_Morphs[i].strName, strName))
		{
			return Set_Weight(i, fWeight);
		}
	}

	return false;
}

// m_isDirty를 true로 되돌린다.
void CFaceMorphApplier::Reset_Weights()
{
	for (MORPH& Morph : m_Morphs)
	{
		if (std::fabs(Morph.fWeight) > WEIGHT_EPSILON)
		{
			Morph.fWeight = 0.f;
			m_isDirty = true;
		}
	}
}

// 호출 위치 · Character.cpp의 CCharacter::Apply_FaceAndBoneChains
// false 값을 m_isDirty에 기록한다. Entry.first 항목을 m_EverTouched 끝에 추가해 수집한 순서를 보존한다.
void CFaceMorphApplier::Apply(const shared_ptr<Engine::CModel>& pModel)
{
	if (!m_isDirty || nullptr == pModel || m_Morphs.empty())
	{
		return;
	}

	m_isDirty = false;

	unordered_map<TOUCHED_KEY, pair<float3_t, float3_t>, TOUCHED_KEY_HASH> AccumulatedByVertex;

	for (const TOUCHED_KEY& Key : m_EverTouched)
	{
		AccumulatedByVertex.emplace(Key, pair<float3_t, float3_t>{});
	}

	for (const MORPH& Morph : m_Morphs)
	{
		// 판단 1. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
		if (std::fabs(Morph.fWeight) <= WEIGHT_EPSILON)
		{
			continue;
		}

		for (const VERTEX_TARGET& Target : *Morph.Targets)
		{
			const TOUCHED_KEY Key{Target.iMeshIndex, Target.iVertexIndex};
			pair<float3_t, float3_t>& Accumulated = AccumulatedByVertex[Key];
			Accumulated.first.x += Morph.fWeight * Target.vPositionDelta.x;
			Accumulated.first.y += Morph.fWeight * Target.vPositionDelta.y;
			Accumulated.first.z += Morph.fWeight * Target.vPositionDelta.z;
			Accumulated.second.x += Morph.fWeight * Target.vNormalDelta.x;
			Accumulated.second.y += Morph.fWeight * Target.vNormalDelta.y;
			Accumulated.second.z += Morph.fWeight * Target.vNormalDelta.z;
		}
	}

	unordered_map<uint32_t, vector<uint32_t>> IndicesByMesh;
	unordered_map<uint32_t, vector<float3_t>> PositionsByMesh;
	unordered_map<uint32_t, vector<float3_t>> NormalsByMesh;

	for (const pair<const TOUCHED_KEY, pair<float3_t, float3_t>>& Entry : AccumulatedByVertex)
	{
		/* The base pose is captured when a mesh is first given its own vertex buffer, so a
		mesh has to be made unique before it can be read back. Doing it in the write loop
		below was too late: every vertex failed this read, the write loop then had nothing
		to iterate, and no mesh was ever made unique -- the morphs never applied at all. */
		if (!pModel->Has_MorphBaseVertices(Entry.first.iMeshIndex) &&
			FAILED(pModel->Make_MeshVertexBuffer_Unique(Entry.first.iMeshIndex)))
		{
			continue;
		}

		float3_t vBasePosition{}, vBaseNormal{};

		if (!pModel->Get_MorphBaseVertex(Entry.first.iMeshIndex, Entry.first.iVertexIndex, vBasePosition, vBaseNormal))
		{
			continue;
		}

		const float3_t& vAccumulatedPosition = Entry.second.first;
		const float3_t& vAccumulatedNormal = Entry.second.second;
		IndicesByMesh[Entry.first.iMeshIndex].push_back(Entry.first.iVertexIndex);
		PositionsByMesh[Entry.first.iMeshIndex].push_back(
			float3_t{
				vBasePosition.x + vAccumulatedPosition.x,
				vBasePosition.y + vAccumulatedPosition.y,
				vBasePosition.z + vAccumulatedPosition.z});
		NormalsByMesh[Entry.first.iMeshIndex].push_back(
			float3_t{
				vBaseNormal.x + vAccumulatedNormal.x,
				vBaseNormal.y + vAccumulatedNormal.y,
				vBaseNormal.z + vAccumulatedNormal.z});
	}

	string strReport = "[FaceMorph] apply:";

	for (const pair<const uint32_t, vector<uint32_t>>& Entry : IndicesByMesh)
	{
		const uint32_t iMeshIndex = Entry.first;
		strReport += " mesh" + std::to_string(iMeshIndex) + "=" + std::to_string(Entry.second.size());
		pModel->Update_Mesh_Vertices(iMeshIndex, Entry.second, PositionsByMesh[iMeshIndex], NormalsByMesh[iMeshIndex]);
	}

	strReport += " (morphs=" + std::to_string(m_Morphs.size()) +
				 " accumulated=" + std::to_string(AccumulatedByVertex.size()) + ")\n";
	OutputDebugStringA(strReport.c_str());
	m_EverTouched.clear();
	m_EverTouched.reserve(AccumulatedByVertex.size());

	// 판단 2. m_EverTouched에 넣을 값은 AccumulatedByVertex의 각 항목에서 가져온다.
	for (const pair<const TOUCHED_KEY, pair<float3_t, float3_t>>& Entry : AccumulatedByVertex)
	{
		m_EverTouched.push_back(Entry.first);
	}
}
// Read_FaceMorphs(FaceMorphsPath, iVertexIndexBound, RawMorphs) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 m_Morphs로 이동해 보관한다. 입력 FaceMorphsPath와 iVertexIndexBound, RawMorphs를 Read_FaceMorphs에 전달한다.
bool_t CFaceMorphApplier::Initialize(
	const Engine::CModel& model,
	const std::filesystem::path& FaceMorphsPath,
	const std::filesystem::path& FaceMorphMapPath)
{
	m_Morphs.clear();
	m_EverTouched.clear();
	m_isDirty = false;

	uint32_t iVertexIndexBound = 0u;
	vector<RAW_MORPH> RawMorphs;

	// 판단 1. staged.reserve도 RawMorphs를 사용하므로 먼저 Read_FaceMorphs의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_FaceMorphs(FaceMorphsPath, iVertexIndexBound, RawMorphs))
	{
		OutputDebugStringA(("[FaceMorph] failed to read " + FaceMorphsPath.string() + "\n").c_str());
		return false;
	}

	uint32_t iSourceWedgeCount = 0u;
	vector<vector<pair<uint32_t, uint32_t>>> TargetsByWedge;

	if (!Read_FaceMorphMap(FaceMorphMapPath, iSourceWedgeCount, TargetsByWedge))
	{
		OutputDebugStringA(("[FaceMorph] failed to read " + FaceMorphMapPath.string() + "\n").c_str());
		return false;
	}

	if (iSourceWedgeCount < iVertexIndexBound)
	{
		OutputDebugStringA("[FaceMorph] .facemorphmap has fewer wedges than .facemorphs references\n");
		return false;
	}

	vector<MORPH> staged;
	staged.reserve(RawMorphs.size());

	// 판단 2. targets에 넣을 값은 RawMorphs의 각 항목에서 가져온다.
	for (const RAW_MORPH& Raw : RawMorphs)
	{
		MORPH Morph;
		Morph.strName = Raw.strName;
		vector<VERTEX_TARGET> targets;

		for (size_t i = 0; i < Raw.WedgeIndices.size(); ++i)
		{
			const uint32_t iWedgeIndex = Raw.WedgeIndices[i];

			// 판단 2-1. iWedgeIndex를 TargetsByWedge의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (iWedgeIndex >= TargetsByWedge.size())
			{
				return false;
			}

			// 판단 2-2. targets에 넣을 값은 TargetsByWedge[iWedgeIndex]의 각 항목에서 가져온다.
			for (const pair<uint32_t, uint32_t>& Target : TargetsByWedge[iWedgeIndex])
			{
				if (Target.second >= model.Get_MeshVertexCount(Target.first))
				{
					return false;
				}

				VERTEX_TARGET VertexTarget;
				VertexTarget.iMeshIndex = Target.first;
				VertexTarget.iVertexIndex = Target.second;
				VertexTarget.vPositionDelta = Raw.PositionDeltas[i];
				VertexTarget.vNormalDelta = Raw.NormalDeltas[i];
				targets.push_back(VertexTarget);
			}
		}

		Morph.Targets = std::make_shared<const vector<VERTEX_TARGET>>(std::move(targets));
		staged.push_back(std::move(Morph));
	}

	m_Morphs = std::move(staged);

	return !m_Morphs.empty();
}
NS_END
