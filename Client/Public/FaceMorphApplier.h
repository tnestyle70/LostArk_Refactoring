#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Engine)
class CModel;
NS_END

NS_BEGIN(Client)

/* Applies the character-creation base tab's face MorphTargets to a character's mesh.

Reads a class' cooked <Class>.facemorphs (deltas, indexed by retail wedge) and
<Class>.facemorphmap (wedge -> one or more runtime (meshIndex, localVertexIndex) targets on
the model's own CModel::m_Meshes) once, then on a weight change recomputes every touched
vertex as base + sum(weight * delta) over every currently-nonzero morph and pushes the
result through CModel::Update_Mesh_Vertices. The base itself is never cached here -- it is
read back from the model each time via CModel::Get_MorphBaseVertex(), so this class holds no
per-character mesh data of its own beyond the deltas (which are shared, read-only, per class,
not per character).

Nothing is opt-in at load time: the first actual weight change is what makes that character's
mesh give itself its own vertex buffer (CModel::Make_MeshVertexBuffer_Unique), so a class with
no face morph data, or a character nobody ever edits, costs nothing. See
Tools/CharacterCustomizing/FACEMORPH_FORMAT.md for the on-disk formats. */
class CFaceMorphApplier final
{
public:
	// 대표 호출 위치 · Character.h의 CCharacter::Has_FaceMorphs
	// m_Morphs의 원소 수를 반환한다.
	size_t Get_MorphCount() const
	{
		return m_Morphs.size();
	}
	const string& Get_MorphName(size_t iMorph) const;
	f32_t Get_Weight(size_t iMorph) const;
	/* Clamped to [0, 1]. Returns false (and leaves the weight unchanged) for a bad index or
	a non-finite value. Marks this applier dirty on an actual change; Apply() only does work
	when dirty. */
	// 호출 위치 · Character.h의 CCharacter::Set_FaceMorphWeight
	bool_t Set_Weight(size_t iMorph, f32_t fWeight);
	/* Matched case-insensitively: .facemorphs carries the retail name table's lowercase
	spelling (mm_eye_meshtype_01_ui) and the preset document the authoring one
	(MM_Eye_MeshType_01_UI). Returns false for a name this class has no morph for. */
	// 호출 위치 · Character.h의 CCharacter::Set_FaceMorphWeight
	bool_t Set_Weight_ByName(const string& strName, f32_t fWeight);
	// 호출 위치 · Character.h의 CCharacter::Reset_FaceMorphs
	void Reset_Weights();

	/* Recomputes and pushes every vertex touched by a currently- or previously-nonzero
	morph. Cheap no-op when nothing changed since the last call. Safe to call every frame;
	only actually touches the GPU buffer on a real weight change. */
	// 호출 위치 · Character.cpp의 CCharacter::Apply_FaceAndBoneChains
	void Apply(const shared_ptr<Engine::CModel>& pModel);

private:
	// CFaceMorphApplier::MORPH가 Targets의 원소로 보관한다. 한 원소에는 iMeshIndex, iVertexIndex 값이 함께 들어간다.
	struct VERTEX_TARGET
	{
		uint32_t iMeshIndex = 0u;
		uint32_t iVertexIndex = 0u;
		float3_t vPositionDelta{};
		float3_t vNormalDelta{};
	};
	// 얼굴 모프의 이름·가중치를 변형 대상 정점 목록과 연결한다. 읽기 전용 대상 목록의 수명은 shared_ptr로 공유한다.
	struct MORPH
	{
		string strName;
		f32_t fWeight = 0.f;
		shared_ptr<const vector<VERTEX_TARGET>> Targets;
	};
	// CFaceMorphApplier::TOUCHED_KEY_HASH::operator()의 매개변수 형식으로 쓰인다.
	struct TOUCHED_KEY
	{
		// iMeshIndex, iVertexIndex 값이 각 상대 멤버와 모두 같을 때 같은 항목으로 취급한다.
		bool_t operator==(const TOUCHED_KEY& other) const
		{
			return iMeshIndex == other.iMeshIndex && iVertexIndex == other.iVertexIndex;
		}
		uint32_t iMeshIndex;
		uint32_t iVertexIndex;
	};
	// 얼굴 모프 Apply에서 메시 인덱스와 정점 인덱스를 함께 해시한다. 서로 다른 메시의 같은 번호 정점을 별도 키로 구분한다.
	struct TOUCHED_KEY_HASH
	{
		// 메시 인덱스를 상위 비트로 옮기고 정점 인덱스와 결합해 얼굴 모프가 건드린 정점의 해시를 만든다.
		size_t operator()(const TOUCHED_KEY& key) const
		{
			return (static_cast<size_t>(key.iMeshIndex) << 32) ^ key.iVertexIndex;
		}
	};

private:
	vector<MORPH> m_Morphs;
	/* Every (meshIndex, vertexIndex) any morph has ever touched while active, so a morph
	going back to weight 0 still gets its vertices recomputed (and reverted to base, or to
	whatever other still-active morph now owns them) instead of staying stuck at its last
	pushed value. */
	vector<TOUCHED_KEY> m_EverTouched;
	bool_t m_isDirty = {false};

public:
	/* Reads both files against pModel's mesh layout (out-of-range mesh/vertex indices fail
	the whole load rather than silently dropping one morph's vertex -- a corrupt or
	out-of-sync pair of files is exactly the case that must not run half-applied). Returns
	false, leaving this applier empty (Apply() then does nothing), if either file is
	missing/malformed or the two disagree on wedge count. */
	// 호출 위치 · Character.cpp의 CCharacter::Load_FaceMorphs
	bool_t Initialize(
		const shared_ptr<Engine::CModel>& pModel,
		const std::filesystem::path& FaceMorphsPath,
		const std::filesystem::path& FaceMorphMapPath);
	// CPU-only decode/layout validation, also used while the body prototype is staged.
	// 호출 위치 · Loading_CharacterPrototype.cpp의 CLoading_Character::Prepare_Models
	bool_t Initialize(
		const Engine::CModel& model,
		const std::filesystem::path& FaceMorphsPath,
		const std::filesystem::path& FaceMorphMapPath);
};

NS_END
