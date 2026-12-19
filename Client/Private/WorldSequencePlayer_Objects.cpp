// 시퀀스 오브젝트·모델·부착 대상을 준비하고 문서 교체·미리보기 반영·배치 및 재질 갱신을 처리한다.

#include "WorldSequencePlayer.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "ActorCatalog.h"
#include "WorldSequenceObject.h"
#include "DeployPropObject.h"
#include "GameInstance.h"
#include "Model.h"
#include "KoukuSaydonPresentationPartsService.h"
#include "ActorObject.h"
#include "Level_Development.h"
#include "Valtan.h"
#include "Loading_BossValtan.h"
#include "BinaryAsset/ModelDecoderRegistry.h"
#include "DirectXTK/DDSTextureLoader.h"
#include "RuntimeAssetRoot.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Runtime.h"
#include "Effect_Presentation.h"
#include "Effect_Playback.h"
#include "Loading_EffectDocumentCodec.h"
#include "Profiler.h"
#include <ranges>

using namespace Engine;

// 대표 호출 위치 · CWorldSequencePlayer::Apply_Objects
// materialName를 키로 name에서 대상 항목을 찾아 이후 처리 대상을 결정한다.
static bool_t Apply_ObjectMaterialConstants(
	CModel& model, const string& materialName, const MODEL_SOURCE_CHARACTER_PARAMETERS& parameters, string& status)
{
	bool exact = false;

	for (uint32_t mesh = 0u; mesh < model.Get_NumMeshes(); ++mesh)
	{
		const auto& name = model.Get_MaterialName(mesh);

		if (name.find(materialName) == string::npos)
		{
			continue;
		}

		const auto* surface = model.Get_MaterialSurface(mesh);

		// 판단 1. 재질 이름의 부분 일치는 후보를 찾는 데 쓰일 수 있지만 실제 상수를 덮을 대상은 이름과 표면 조건까지 확인한다.
		if (name != materialName || !surface || surface->family != MODEL_SURFACE_FAMILY::SOURCE_CHARACTER ||
			surface->sourceCharacter.program != parameters.program)
		{
			status = "World Object material name/program mismatch: " + materialName;
			return false;
		}

		exact = true;
	}

	if (!exact || model.Override_SourceCharacterConstants(materialName.c_str(), parameters) == 0u)
	{
		status = "World Object material override was rejected: " + materialName;
		return false;
	}

	return true;
}

NS_BEGIN(Client)

CWorldSequencePlayer::~CWorldSequencePlayer()
{
	Clear();
}

bool_t CWorldSequencePlayer::Set_ObjectMaterialConstants(
	const string& instanceId,
	const string& slotId,
	const string& materialName,
	const MODEL_SOURCE_CHARACTER_PARAMETERS& parameters)
{
	const auto active = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

	// 판단 1. m_Active의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (active == m_Active.end() || materialName.empty())
	{
		m_Status = "World Object material target is inactive: " + instanceId;
		return false;
	}

	bool matched = false;

	for (const auto& entry : active->objects)
	{
		// 판단 2. 이번 순회가 찾는 슬롯 ID는 slotId다. entry.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (entry.slotId != slotId || !entry.object)
		{
			continue;
		}

		const auto& model = entry.object->Get_Model();

		if (!model)
		{
			return false;
		}

		if (!Apply_ObjectMaterialConstants(*model, materialName, parameters, m_Status))
		{
			return false;
		}

		matched = true;
	}

	// 원본 배우는 첫 방출 전에는 숨길 수 있다. 한 번 방출된
	// 뒤에는 존재하며 복제본이 생기는 즉시 재질을 검사한다.
	if (!matched)
	{
		m_Status = "World Object material slot has no live clone: " + slotId;
		return false;
	}

	return true;
}

NS_END

static bool Validate_PresentationTransform(const float4x4_t& out, const string& instanceId, string& status)
{
	for (const auto& row : out.m)
	{
		for (const float component : row)
		{
			// 판단 1. component가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(component))
			{
				status = "World Object presentation transform is not finite: " + instanceId;
				return false;
			}
		}
	}

	return true;
}

// 대표 호출 위치 · CWorldSequencePlayer::Sample_ObjectWorld
static bool_t Sample_ObjectPresentationPostTransform(
	const CWorldSequencePlayer::TARGET_SET::POST_TRANSFORM& callback,
	const string& instanceId,
	const f32_t sourceMs,
	float4x4_t& out,
	string& status)
{
	// 판단 1. 출력 행렬을 항등으로 초기화하고 등록한 콜백이 있을 때만 해당 인스턴스의 추가 연출 변환을 샘플링한다.
	XMStoreFloat4x4(&out, XMMatrixIdentity());

	if (callback && !callback(instanceId, sourceMs, out, status))
	{
		if (status.empty())
		{
			status = "World Object presentation transform is unavailable: " + instanceId;
		}

		return false;
	}

	return Validate_PresentationTransform(out, instanceId, status);
}

NS_BEGIN(Client)

shared_ptr<CActorObject> CWorldSequencePlayer::TARGET_SET::Resolve_PreviewNpc(const string& placementId) const
{
	if (const auto* levelId = std::get_if<LEVEL>(&previewNpcSource))
	{
		// 판단 1. Get_Active 호출에 필요한 levelId의 조건을 먼저 확인한다. *levelId == LEVEL::END인 경우에는 빈 결과를 반환한다.
		if (*levelId == LEVEL::END)
		{
			return nullptr;
		}

		auto* active = CLevel_Development::Get_Active(*levelId);

		return active ? active->Get_Replication().Find_NpcPlacement(placementId) : nullptr;
	}

	const auto* replication = std::get<const CClientReplication*>(previewNpcSource);

	return replication ? replication->Find_NpcPlacement(placementId) : nullptr;
}

// 원본 시각은 밀리초, 한 바퀴의 주기는 초다. 모델의 자세를 유지한 채 이펙트의 월드 피벗만 회전시킨다.
void CWorldSequencePlayer::TARGET_SET::EFFECT_ROTATION::Sample(
	const string& selected, const f32_t sourceMs, float4x4_t& out) const
{
	const f32_t yaw =
		selected == instanceId ? startYawDegrees + direction * sourceMs * .001f * 360.f / secondsPerTurn : 0.f;

	XMStoreFloat4x4(
		&out,
		XMMatrixTranslation(-pivot.x, 0.f, -pivot.z) * XMMatrixRotationY(XMConvertToRadians(yaw)) *
			XMMatrixTranslation(pivot.x, 0.f, pivot.z));
}

bool_t CWorldSequencePlayer::TARGET_SET::Sample_EffectPostTransform(
	const string& instanceId, const f32_t sourceMs, optional<float4x4_t>& post, string& status) const
{
	post.reset();
	float4x4_t transform;

	if (effectRotation)
	{
		effectRotation->Sample(instanceId, sourceMs, transform);

		// 판단 1. Sample_ObjectPresentationPostTransform도 instanceId를 사용하므로 먼저
		// Validate_PresentationTransform의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Validate_PresentationTransform(transform, instanceId, status))
		{
			return false;
		}
	}
	else
	{
		const auto& sample = objectEffectPostTransform ? objectEffectPostTransform : objectWorldPostTransform;

		if (!sample)
		{
			return true;
		}

		if (!Sample_ObjectPresentationPostTransform(sample, instanceId, sourceMs, transform, status))
		{
			return false;
		}
	}

	if (!XMMatrixIsIdentity(XMLoadFloat4x4(&transform)))
	{
		post = transform;
	}

	return true;
}

NS_END

/* 제품 발탄의 파츠 구성은 CValtan과 같다. 몸체 손잡이 본에 정적
   무기를 부착하고 스킨 갑옷은 몸체 본 팔레트를 사용한다. */
// 대표 호출 위치 · CWorldSequencePlayer::Apply_Objects
static void Fill_PresentationParts(const string& archetypeId, CWorldSequenceObject::DESC& desc)
{
	desc.presentationParts.clear();
	desc.materialProfileId.clear();

	const BOSS_ACTOR_ENTRY* actor = archetypeId.empty() ? nullptr : CActorCatalog::Find_Boss(archetypeId);

	// 판단 1. actor의 멤버 armorParts에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!actor)
	{
		return;
	}

	desc.materialProfileId = "material.valtan.monster-base.v1";
	desc.presentationParts.push_back(
		{CLoading_BossValtan::Get_WeaponModelPrototypeTag(archetypeId),
		 L"Prototype_Component_Shader_VtxMeshBinary",
		 CValtan::WEAPON_SOCKET_BONE});

	// 판단 2. desc.presentationParts에 넣을 값은 actor->armorParts의 각 항목에서 가져온다.
	for (const BOSS_ARMOR_PART_ENTRY& armor : actor->armorParts)
	{
		desc.presentationParts.push_back(
			{CValtan::Build_ArmorModelPrototypeTag(armor.stateMask, archetypeId),
			 L"Prototype_Component_Shader_VtxAnimMeshBinary",
			 string()});
	}
}

// 호출 위치 · CWorldSequencePlayer::Admit_PresentationBossModel (tag에 part.modelPrototypeTag 전달)
// wide 프로토타입 태그를 좁은 문자열로 변환해 월드 시퀀스의 원형 식별에 사용한다.
static string Narrow_PrototypeTag(const wstring_t& tag)
{
	string text;
	text.reserve(tag.size());

	// 판단 1. text에 넣을 값은 tag의 각 항목에서 가져온다.
	for (const wchar_t character : tag)
	{
		text.push_back(character < 128 ? static_cast<char>(character) : '?');
	}

	return text;
}

// 호출 위치 · CWorldSequencePlayer::Apply_Objects
static bool Sample_ObjectCollider(
	const WORLD_SEQUENCE_COLLIDER_TRACK& collider,
	const WORLD_SEQUENCE_OBJECT_RESOURCE& resource,
	const WORLD_SEQUENCE_TRANSFORM_KEY& key,
	const WORLD_SEQUENCE_OBJECT_MOTION& motion,
	const uint32_t emitter,
	const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement,
	const CWorldSequenceObject& object,
	CWorldSequencePlayer::OBJECT_COLLIDER_SAMPLE& out)
{
	const float emissionYaw = motion.emissions.empty() ? 0.f : motion.emissions[emitter].yawDegrees;
	const vector_t localScale = XMLoadFloat3(&resource.scale) * XMLoadFloat3(&key.scaleMultiplier);
	const vector_t placementScale = placement ? XMLoadFloat3(&placement->scale) : XMVectorReplicate(1.f);
	const float placementYaw = placement ? placement->rotationDegrees.y : 0.f;
	const matrix_t groundBasis =
		XMMatrixScalingFromVector(localScale) * XMMatrixRotationY(XMConvertToRadians(emissionYaw)) *
		XMMatrixScalingFromVector(placementScale) * XMMatrixRotationY(XMConvertToRadians(placementYaw));

	out.behavior = collider.behavior;
	out.shape = collider.shape;
	out.yawDegrees = emissionYaw + placementYaw + collider.yawDegrees;
	XMStoreFloat3(&out.halfExtents, XMVectorAbs(XMLoadFloat3(&collider.halfExtents) * localScale * placementScale));

	if (collider.shape == "CYLINDER")
	{
		float3_t scale;

		XMStoreFloat3(&scale, XMVectorAbs(localScale * placementScale));
		// 서버 worldTrack 원기둥은 저작 X 반경과 지면 두 축 중 더 큰 배율을 사용한다.
		out.halfExtents.x = out.halfExtents.z = collider.halfExtents.x * (std::max)(scale.x, scale.z);
	}

	out.hasGrip = collider.behavior == "HOOK_CAPTURE";

	if (out.hasGrip)
	{
#ifdef _DEBUG
		float4x4_t attachment;
		// 판단 1. XMLoadFloat4x4도 attachment를 사용하므로 먼저 Try_GetAttachmentWorld의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!object.Try_GetAttachmentWorld(collider.attachmentBone, attachment))
		{
			return false;
		}
		const matrix_t world = XMLoadFloat4x4(&attachment);
		XMStoreFloat3(&out.center, XMVector3TransformCoord(XMLoadFloat3(&collider.positionOffset), world));
		XMStoreFloat3(&out.gripPosition, XMVector3TransformCoord(XMLoadFloat3(&collider.gripLocalOffset), world));
#else
		return false; // 본 부착 미리보기는 저작 도구에서만 제공한다.
#endif
	}
	else
	{
		const matrix_t world = XMLoadFloat4x4(&object.Get_SampledWorld());

		XMStoreFloat3(
			&out.center,
			world.r[3] + XMVector3TransformNormal(XMLoadFloat3(&collider.positionOffset), groundBasis));
	}

	return true;
}

// WorldSequenceObject::Sample과 같은 클립 구간·틱·종료 정책으로
// CModel의 불변 골격을 샘플한다. 화면에 쓰는 현재 본 팔레트는 바꾸지 않는다.
// 대표 호출 위치 · Sample_ObjectEffectAttachments (bone에 attachment.strRuntimeBoneName 전달)
static bool Sample_ObjectEffectBone(
	const shared_ptr<CModel>& model,
	const WORLD_SEQUENCE_TEMPLATE& sequence,
	const string& slotId,
	const string& bone,
	const float sampleMs,
	float4x4_t& out,
	string& error)
{
	// 판단 1. model의 멤버 Get_BoneMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!model || !model->Has_Bone(bone.c_str()))
	{
		error = "World Object Effect bone is unavailable: " + bone;
		return false;
	}

	f32_t windowEnd = 0.f;
	const auto* animation = CWorldSequencePlayer::Find_AnimationTrackAt(sequence, slotId, sampleMs, windowEnd);

	// 판단 2. animation의 멤버 clipName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!animation)
	{
		XMStoreFloat4x4(&out, model->Get_BoneMatrix(bone.c_str()));
		return true;
	}

	uint32_t index = UINT32_MAX;

	for (uint32_t i = 0; i < model->Get_NumAnimations(); ++i)
	{
		if (animation->clipName == model->Get_AnimationName(i))
		{
			index = i;
			break;
		}
	}

	float position = 0.f, duration = 0.f;

	if (index == UINT32_MAX || !model->Get_AnimationProgress(index, position, duration) || duration <= 0.f)
	{
		error = "World Object Effect animation is unavailable: " + animation->clipName;
		return false;
	}

	float ticks = 0.f;

	if (!CWorldSequenceDocument::Try_SampleAnimationTicks(
			*animation,
			sampleMs,
			windowEnd,
			model->Get_AnimationTickPerSecond(index),
			duration,
			ticks))
	{
		error = "World Object Effect animation source range is invalid: " + animation->clipName;
		return false;
	}

	const uint32_t boneIndex = static_cast<uint32_t>(model->Find_BoneIndex(bone.c_str()));

	if (!model->Sample_AnimationBoneCombinedMatrices(
			animation->clipName.c_str(),
			ticks,
			span<const uint32_t>(&boneIndex, 1u),
			span<float4x4_t>(&out, 1u)))
	{
		error = "World Object Effect bone sample failed: " + bone;
		return false;
	}

	return true;
}

// 호출 위치 · CWorldSequencePlayer::Apply_ObjectEffects 내부 호출 객체 (root에 output.RootWorld 전달)
static bool Sample_ObjectEffectAttachments(
	const EFFECT_DOCUMENT_DESC& document,
	const shared_ptr<CModel>& model,
	const WORLD_SEQUENCE_TEMPLATE& sequence,
	const string& slotId,
	const float sampleMs,
	const float4x4_t& root,
	unordered_map<string, float4x4_t>& anchors,
	string& error)
{
	unordered_map<string, float4x4_t> bones;

	for (const auto& element : document.Elements)
	{
		const auto& attachment = element.ActionCueAttachment;

		if (!element.bVisible || !attachment.bEnabled || !attachment.bFollow)
		{
			continue;
		}

		// 판단 1. 빈 슬롯 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (attachment.strRuntimeAnchorSlotId.empty())
		{
			error = "World Object Effect source attachment has no stable slot.";
			return false;
		}

		matrix_t anchor;

		if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW)
		{
			const auto* camera = CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW);

			if (!camera)
			{
				error = "World Object Effect camera anchor is unavailable.";
				return false;
			}

			anchor = XMLoadFloat4x4(camera);
		}
		else
		{
			auto found = bones.find(attachment.strRuntimeBoneName);

			if (found == bones.end())
			{
				float4x4_t bone;

				// 판단 2. 정적 소품에는 캐릭터 원본 골격(b_root, FX_*
				// 소켓)이 없다. 제품의 소유자 기준 부착처럼 없는 본을
				// 건너뛰되 변환 이력에는 모든 추적 슬롯이 필요하므로 슬롯을
				// 유지하고 오브젝트 피벗에 붙인다. 이펙트 트랙에서
				// 명시한 본(effect.bone)은 계속 엄격히 검사한다.
				if (model && !model->Has_Bone(attachment.strRuntimeBoneName.c_str()))
				{
					XMStoreFloat4x4(&bone, XMMatrixIdentity());
				}
				else if (!Sample_ObjectEffectBone(
							 model,
							 sequence,
							 slotId,
							 attachment.strRuntimeBoneName,
							 sampleMs,
							 bone,
							 error))
				{
					return false;
				}

				found = bones.emplace(attachment.strRuntimeBoneName, bone).first;
			}

			if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::BONE)
			{
				anchor = XMLoadFloat4x4(&found->second) * XMLoadFloat4x4(&root);
			}
			else if (attachment.eOrientation == EFFECT_ATTACHMENT_ORIENTATION::OWNER_YAW)
			{
				float4x4_t yawAnchor;

				// 판단 3. XMLoadFloat4x4도 yawAnchor를 사용하므로 먼저 Build_OwnerYawBoneAnchorWorld의 결과를 확인한다. 이 경우에는 false를
				// 반환한다.
				if (!CEffectPlayback::Build_OwnerYawBoneAnchorWorld(found->second, root, root, yawAnchor))
				{
					error = "World Object Effect owner-yaw anchor is invalid.";
					return false;
				}

				anchor = XMLoadFloat4x4(&yawAnchor);
			}
			else
			{
				error = "World Object Effect source attachment orientation is unsupported.";
				return false;
			}
		}

		const auto& socket = attachment.SocketLocalTransform;
		const matrix_t world = XMMatrixScalingFromVector(XMLoadFloat3(&socket.vScale)) *
							   XMMatrixRotationRollPitchYaw(
								   XMConvertToRadians(socket.vRotationDegrees.x),
								   XMConvertToRadians(socket.vRotationDegrees.y),
								   XMConvertToRadians(socket.vRotationDegrees.z)) *
							   XMMatrixTranslationFromVector(XMLoadFloat3(&socket.vPosition)) * anchor;
		const float determinant = XMVectorGetX(XMMatrixDeterminant(world));

		// 판단 4. determinant가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (XMMatrixIsNaN(world) || XMMatrixIsInfinite(world) || !std::isfinite(determinant) ||
			std::abs(determinant) < 1.e-12f)
		{
			error = "World Object Effect source attachment is singular or non-finite.";
			return false;
		}

		float4x4_t value;

		XMStoreFloat4x4(&value, world);

		const auto [found, inserted] = anchors.emplace(attachment.strRuntimeAnchorSlotId, value);

		if (!inserted)
		{
			for (size_t r = 0; r < 4; ++r)
			{
				for (size_t c = 0; c < 4; ++c)
				{
					if (std::abs(found->second.m[r][c] - value.m[r][c]) > .0001f)
					{
						error = "World Object Effect source slot has conflicting bones.";
						return false;
					}
				}
			}
		}
	}

	return true;
}

NS_BEGIN(Client)

// 월드 배치·배치형 소품의 검증 표가 필요한지 실제 바인딩 종류로 판정한다.
static bool Uses_PlacedTargets(const CWorldSequenceDocument& document)
{
	for (const auto& instance : document.Get_Instances())
	{
		// 판단 1. 시퀀스의 원본 종류만으로 현장 배치 사용 여부를 알 수 없다. 각 실행 인스턴스가 참조하는 바인딩의 대상 종류를 확인한다.
		for (const auto& binding : instance.bindings)
		{
			if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
			{
				return true;
			}
		}
	}

	return false;
}

static bool Is_WorldObjectSubset(const CWorldSequenceDocument& document)
{
	for (const auto& instance : document.Get_Instances())
	{
		if (instance.anchorKind != "WORLD")
		{
			return false;
		}
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 !Uses_PlacedTargets(document)이다.
	for (const auto& resource : document.Get_ObjectResources())
	{
		if (resource.anchorKind != "WORLD")
		{
			return false;
		}
	}

	return !Uses_PlacedTargets(document);
}

static const WORLD_SEQUENCE_BINDING* Find_ObjectBinding(const WORLD_SEQUENCE_INSTANCE& instance, const string& slotId)
{
	// 판단 1. instance.bindings의 항목이 조건을 만족하면 &binding을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& binding : instance.bindings)
	{
		if (binding.slotId == slotId && binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			return &binding;
		}
	}

	return nullptr;
}

// 재생 중인 복제본이 원래 NPC 표시를 대신한다. 마지막 참조가 사라지면 살아 있는 NPC만 다시 표시한다.
class CPreviewActorSuppression final
{
public:
	CPreviewActorSuppression& operator=(const CPreviewActorSuppression&) = delete;

private:
	weak_ptr<CActorObject> m_Actor;

public:
	explicit CPreviewActorSuppression(const shared_ptr<CActorObject>& actor) : m_Actor(actor)
	{
		actor->Acquire_CompositionPreviewSuppression();
	}
	~CPreviewActorSuppression()
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto actor = m_Actor.lock())
		{
			actor->Release_CompositionPreviewSuppression();
		}
	}
	CPreviewActorSuppression(const CPreviewActorSuppression&) = delete;
};

static float Next_RandomUnit(uint32_t& seed)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;

	return static_cast<float>(seed & 0xffffffu) / 16777215.f;
}

static void Replace_MaterialOverride(vector<MODEL_MATERIAL_OVERRIDE>& overrides, MODEL_MATERIAL_OVERRIDE material)
{
	const auto removed = ranges::remove(overrides, material.materialName, &MODEL_MATERIAL_OVERRIDE::materialName);
	overrides.erase(removed.begin(), removed.end());
	overrides.push_back(std::move(material));
}

// 미리보기는 편집 중인 문서의 길이를 사용하고, 그 외에는 준비된 제품 이펙트에서 읽는다.
static bool Read_EffectDuration(const string& id, const float* previewSeconds, float& duration)
{
	if (!previewSeconds)
	{
		return CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(id, duration);
	}

	duration = *previewSeconds;

	return std::isfinite(duration) && duration > 0.f;
}

static void Rollback_StagedObjects(const vector<shared_ptr<CWorldSequenceObject>>& staged, uint32_t levelIndex)
{
	// 판단 1. staged에는 개별 적용 대상이 들어 있다. Remove_GameObject_from_Layer 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& object : staged)
	{
		object->Hide();
		CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, CWorldSequenceObject::LAYER_TAG, object);
	}
}

// 입력 document와 targets, status를 Set_DocumentBatch에 전달한다.
bool_t CWorldSequencePlayer::Set_Document(
	const CWorldSequenceDocument& document, const TARGET_SET& targets, string& status)
{
	const bool_t admitted = Set_DocumentBatch(document, targets, {this}, status);

	m_Status = status;

	return admitted;
}

bool_t CWorldSequencePlayer::Prepare_PlaybackSubset(const string& root, const TARGET_SET& targets, string& status)
{
	if (!targets.Is_Complete())
	{
		status = "World Object runtime targets are unavailable.";
		return false;
	}

	if (const auto found = m_PreparedPlaybackSubsets.find(root);
		found != m_PreparedPlaybackSubsets.end() && found->second.document &&
		found->second.levelIndex == targets.levelIndex && found->second.deviceIdentity == targets.device.Get() &&
		found->second.contextIdentity == targets.context.Get() && found->second.catalogIdentity == targets.pCatalog &&
		found->second.document->Get_AreaId() == m_Document.Get_AreaId() &&
		found->second.document->Get_Revision() == m_Document.Get_Revision())
	{
		status.clear();
		return true;
	}

	CWorldSequenceDocument staged;

	// 판단 1. Is_WorldObjectSubset도 staged를 사용하므로 먼저 Build_PlaybackSubset의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!m_Document.Build_PlaybackSubset({root}, staged, status))
	{
		return false;
	}

	// 판단 2. 배치·Deploy 대상과 실시간 기준점은 기존 승인 경로를 사용한다.
	// 대상 표 없이도 유효한 경우는 독립적인 WORLD Object 바인딩뿐이다.
	if (!Is_WorldObjectSubset(staged))
	{
		m_PreparedPlaybackSubsets.erase(root);
		status.clear();
		return true;
	}

	if (!staged.Validate({}, {}, status))
	{
		return false;
	}

	PREPARED_PLAYBACK_SUBSET admitted;
	admitted.document = std::make_shared<const CWorldSequenceDocument>(std::move(staged));
	admitted.levelIndex = targets.levelIndex;
	admitted.deviceIdentity = targets.device.Get();
	admitted.contextIdentity = targets.context.Get();
	admitted.catalogIdentity = targets.pCatalog;
	m_PreparedPlaybackSubsets.insert_or_assign(root, std::move(admitted));
	status.clear();

	return true;
}

bool_t CWorldSequencePlayer::Set_PlaybackSubset(
	const CWorldSequencePlayer& source, const string& root, const TARGET_SET& targets, string& status)
{
	if (targets.Is_Complete() && targets.objectPreparationOwner == &source)
	{
		const auto found = source.m_PreparedPlaybackSubsets.find(root);

		if (found != source.m_PreparedPlaybackSubsets.end() && found->second.document &&
			found->second.levelIndex == targets.levelIndex && found->second.deviceIdentity == targets.device.Get() &&
			found->second.contextIdentity == targets.context.Get() &&
			found->second.catalogIdentity == targets.pCatalog &&
			found->second.document->Get_AreaId() == source.m_Document.Get_AreaId() &&
			found->second.document->Get_Revision() == source.m_Document.Get_Revision())
		{
			// 대상 변경 전에 필요한 사본 하나를 먼저 준비한다. source가
			// 현재 플레이어와 같을 때도 적용한다. 전용 캐시는 준비 때 검증한
			// 불변 문서를 보관하며 revision이 같아도 원본 교체 시 지운다.
			CWorldSequenceDocument staged = *found->second.document;

			Stop_All(targets, true);
			Clear_PreparedObjects();
			m_ObjectModels.clear();
			m_EffectSnapshots.clear();
			m_EffectPreviews.clear();
			m_EffectSelection.reset();
			m_Document = std::move(staged);
			status = m_Status = "World Object prepared playback subset admitted.";
			return true;
		}
	}

	CWorldSequenceDocument staged;

	// 판단 1. Set_Document도 staged를 사용하므로 먼저 Build_PlaybackSubset의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!source.m_Document.Build_PlaybackSubset({root}, staged, status))
	{
		return false;
	}

	return Set_Document(staged, targets, status);
}

bool CWorldSequencePlayer::Preview_EffectDocument(
	const EFFECT_DOCUMENT_DESC& document, const TARGET_SET& targets, string& status)
{
	bool used = false;

	for (const auto& sequence : m_Document.Get_Templates())
	{
		for (const auto& track : sequence.effectTracks)
		{
			used |= track.resourceKind == "V1_EFFECT" && track.resourceId == document.strEffectAssetId;
		}
	}

	if (!used || !targets.Is_Complete())
	{
		status = "The Effect is not part of this admitted World Sequence.";
		return false;
	}

	EFFECT_PREVIEW staged;

	// 판단 1. ranges::find도 document를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CEffectDocumentCodec::Validate(document, status))
	{
		return false;
	}

	const bool empty =
		document.OwnerControls.empty() &&
		ranges::find(document.Elements, true, &EFFECT_ELEMENT_DESC::bVisible) == document.Elements.end() &&
		ranges::find(document.ModelCues, true, &EFFECT_MODEL_CUE_DESC::bVisible) == document.ModelCues.end();

	// 판단 2. 마지막 행을 지운 상태도 유효한 저작 초안이다. 빈
	// 몸체를 그릴 준비를 요청하지 않고 원본 표시를 억제한다.
	if (!empty)
	{
		CEffectPlayback timing;

		// 판단 2-1. previews.insert_or_assign도 document를 사용하므로 먼저 Prepare_WorldPreviewTarget의 결과를 확인한다. 이
		// 경우에는 false를 반환한다.
		if (!timing.Stage_Document(document, status) || !CEffectPresentationService::Prepare_WorldPreviewTarget(
															targets.device,
															targets.context,
															document,
															staged.target,
															status))
		{
			return false;
		}

		staged.durationSeconds = timing.Get_DurationSeconds();
	}

	staged.document = std::make_shared<const EFFECT_DOCUMENT_DESC>(document);

	auto previews = m_EffectPreviews;
	previews.insert_or_assign(document.strEffectAssetId, std::move(staged));

	return Commit_EffectPreviews(std::move(previews), {}, status);
}

// status를 Commit_EffectPreviews에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CWorldSequencePlayer::Preview_EffectSelection(
	const EFFECT_DOCUMENT_DESC& full,
	const EFFECT_DOCUMENT_DESC& selected,
	const vector<string>& drawElementIds,
	const string& effectTrackId,
	const TARGET_SET& targets,
	string& status)
{
	bool used = false;

	for (const auto& sequence : m_Document.Get_Templates())
	{
		for (const auto& track : sequence.effectTracks)
		{
			used |= track.resourceKind == "V1_EFFECT" && track.resourceId == full.strEffectAssetId &&
					(effectTrackId.empty() || effectTrackId == track.effectTrackId);
		}
	}

	bool missing = false;

	for (const auto& element : selected.Elements)
	{
		if (ranges::find(full.Elements, element.strElementId, &EFFECT_ELEMENT_DESC::strElementId) ==
			full.Elements.end())
		{
			missing = true;
			break;
		}
	}

	if (!used || !targets.Is_Complete() || full.strEffectAssetId != selected.strEffectAssetId ||
		drawElementIds.empty() || selected.Elements.empty() || missing)
	{
		status = "World Sequence Solo needs elements of its exact Effect and occurrence.";
		return false;
	}

	EFFECT_PREVIEW staged;
	EFFECT_SELECTION selection{full.strEffectAssetId, effectTrackId, {}};
	CEffectPlayback timing;

	// 판단 1. previews.insert_or_assign도 full를 사용하므로 먼저 Prepare_WorldPreviewTarget의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!timing.Stage_Document(full, status) ||
		!CEffectPresentationService::Prepare_WorldPreviewTarget(
			targets.device,
			targets.context,
			full,
			staged.target,
			status) ||
		!CEffectPresentationService::Prepare_WorldPreviewTarget(
			targets.device,
			targets.context,
			selected,
			selection.target,
			status,
			&drawElementIds))
	{
		return false;
	}

	staged.document = std::make_shared<const EFFECT_DOCUMENT_DESC>(full);
	staged.durationSeconds = timing.Get_DurationSeconds();

	auto previews = m_EffectPreviews;
	previews.insert_or_assign(full.strEffectAssetId, std::move(staged));

	return Commit_EffectPreviews(std::move(previews), std::move(selection), status);
}

bool CWorldSequencePlayer::Clear_EffectPreviews(string& status)
{
	return Commit_EffectPreviews({}, {}, status);
}

bool_t CWorldSequencePlayer::Replace_DocumentKeepingModels(
	const CWorldSequenceDocument& document, const TARGET_SET& targets, string& status)
{
	if (!targets.Is_Complete())
	{
		status = "World Object runtime targets are unavailable.";
		m_Status = status;
		return false;
	}

	WORLD_SEQUENCE_PLACEMENT_MAP placements;
	WORLD_SEQUENCE_DEPLOY_MAP deploy;

	Collect_ValidationTargets(targets, placements, deploy);

	if (!document.Validate(placements, deploy, status))
	{
		m_Status = status;
		return false;
	}

	CWorldSequenceDocument staged = document;

	Stop_All(targets, true);
	Clear_PreparedObjects();

	// 유지한 모델이 현재 리소스의 입력과 여전히 일치해야 한다. 이름·모델
	// 입력이 바뀌거나 제거되면 다음 Play에서 다시 구성한다.
	size_t kept = 0u;

	// 판단 1. m_ObjectModels에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 entry에 이어 받는다.
	for (auto entry = m_ObjectModels.begin(); entry != m_ObjectModels.end();)
	{
		const auto* before = m_Document.Find_ObjectResource(entry->first);
		const auto* after = staged.Find_ObjectResource(entry->first);

		if (nullptr == before || nullptr == after || !Same_ObjectModelInputs(*before, *after))
		{
			entry = m_ObjectModels.erase(entry);
		}
		else
		{
			++kept;
			++entry;
		}
	}

	m_EffectSnapshots.clear();
	m_EffectPreviews.clear();
	m_EffectSelection.reset();
	m_Document = std::move(staged);
	status = "World Object document admitted; kept " + std::to_string(kept) + " prepared model(s).";
	m_Status = status;

	return true;
}

bool_t CWorldSequencePlayer::Patch_TransformTrack(
	const string& sequenceId, const WORLD_SEQUENCE_TRACK& track, string& status)
{
	// Movie 저작자는 리소스 정본과 현재 재생 사본에 같은 키를 제출한다. 구조가 같은
	// TRS만 받아 기존 클론·Effect·시계의 소유권을 유지하고 재생 재시작을 피한다.
	auto* sequence = m_Document.Find_Template(sequenceId);

	// 판단 1. sequence의 멤버 tracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!sequence)
	{
		status = "The Movie World template is unavailable; its existing keys were preserved.";
		return false;
	}

	const auto current = ranges::find(sequence->tracks, track.slotId, &WORLD_SEQUENCE_TRACK::slotId);

	// 판단 2. sequence->tracks의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (current == sequence->tracks.end())
	{
		status = "The Movie World transform slot is unavailable; its existing keys were preserved.";
		return false;
	}

	if (!CWorldSequenceDocument::Validate_TransformTrack(track, sequence->durationMs, status))
	{
		return false;
	}

	if (current->keys.size() != track.keys.size())
	{
		status = "Live Movie Transform cannot change the key count; its existing keys were preserved.";
		return false;
	}

	for (size_t index = 0u; index < track.keys.size(); ++index)
	{
		if (current->keys[index].timeMs != track.keys[index].timeMs ||
			current->keys[index].visible != track.keys[index].visible)
		{
			status = "Live Movie Transform cannot change key timing or visibility; its existing keys were preserved.";
			return false;
		}
	}

	// 검증과 복사를 먼저 끝내므로 실패한 요청은 기존 문서를 바꾸지 않는다. revision이
	// 같아도 키가 달라졌으므로 미리 만든 subset만 폐기하고 모델/clone pool은 보존한다.
	auto staged = track.keys;
	current->keys.swap(staged);
	m_PreparedPlaybackSubsets.clear();
	status.clear();

	return true;
}

bool_t CWorldSequencePlayer::Set_DocumentBatch(
	const CWorldSequenceDocument& document,
	const TARGET_SET& targets,
	const vector<CWorldSequencePlayer*>& players,
	string& status)
{
	if (!targets.Is_Complete())
	{
		status = "World Object runtime targets are unavailable.";
		return false;
	}

	unordered_set<CWorldSequencePlayer*> unique;

	for (CWorldSequencePlayer* player : players)
	{
		// 판단 1. unique의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 여기서 현재 탐색을 마친다.
		if (!player || !unique.insert(player).second)
		{
			break;
		}
	}

	if (players.empty() || unique.size() != players.size())
	{
		status = "World Object document batch has an empty or duplicate player.";
		return false;
	}

	WORLD_SEQUENCE_PLACEMENT_MAP placements;
	WORLD_SEQUENCE_DEPLOY_MAP deploy;

	// 판단 2. Object 전용 문서는 자체 바인딩을 소유한다. 해당 occurrence
	// 검증은 관련 없는 맵·Deploy 표를 읽거나 소비하지 않는다.
	if (Uses_PlacedTargets(document))
	{
		Collect_ValidationTargets(targets, placements, deploy);
	}

	if (!document.Validate(placements, deploy, status))
	{
		return false;
	}

	vector<CWorldSequenceDocument> staged;
	staged.reserve(players.size());

	for (size_t i = 0; i < players.size(); ++i)
	{
		staged.push_back(document);
	}

	for (size_t i = 0; i < players.size(); ++i)
	{
		auto& player = *players[i];
		player.Stop_All(targets, true);
		player.Clear_PreparedObjects();
		player.m_ObjectModels.clear();
		player.m_EffectSnapshots.clear();
		player.m_EffectPreviews.clear();
		player.m_EffectSelection.reset();
		player.m_Document = std::move(staged[i]);
		player.m_Status = "World Object document admitted.";
	}

	status = "World Object document admitted.";

	return true;
}

// targets를 Prepare_ObjectMotionChain에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CWorldSequencePlayer::Prepare_InstanceResources(const string& instanceId, const TARGET_SET& targets)
{
	const auto* instance = m_Document.Find_Instance(instanceId);

	// 판단 1. instance의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!instance || !instance->enabled)
	{
		m_Status = "World Object state is absent or disabled: " + instanceId;
		return false;
	}

	if (!targets.Is_Complete())
	{
		m_Status = "World Object runtime targets are unavailable.";
		return false;
	}

	for (const auto& binding : instance->bindings)
	{
		if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			continue;
		}

		uint64_t targetId = 0;

		if (!Try_ParseTargetId(binding, targetId) ||
			(binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT &&
			 !Find_Placement(*targets.pPlacements, targetId)) ||
			(binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT &&
			 !targets.pDeployRuntime->Find(targetId)))
		{
			m_Status = "World Object placement is outside the active map scope: " + binding.targetId;
			return false;
		}
	}

	return Prepare_ObjectMotionChain(*instance, targets);
}

// 직접 호출 · CClassSelectionPresentation::Initialize(ClassSelectionPresentation.cpp)
// instanceId, copies, targets를 Prewarm_ObjectInstancesInternal에 넘긴다.
bool_t CWorldSequencePlayer::Prewarm_ObjectInstances(
	const string& instanceId, const uint32_t copies, const TARGET_SET& targets)
{
	bool_t ready = false;

	return Prewarm_ObjectInstancesInternal(instanceId, copies, targets, copies, ready);
}

// 직접 호출 · CLevel_KoukuSaydonArena::Prepare_CardMazeResources(Level_KoukuSaydonArena.cpp)
// instanceId, copies, targets, 1u, ready를 Prewarm_ObjectInstancesInternal에 넘겨 그 결과를 반환한다.
bool_t CWorldSequencePlayer::Prewarm_ObjectInstancesStep(
	const string& instanceId, const uint32_t copies, const TARGET_SET& targets, bool_t& ready)
{
	return Prewarm_ObjectInstancesInternal(instanceId, copies, targets, 1u, ready);
}

// 직접 호출 · CLevel_KoukuSaydonArena::Debug_PrepareGateObjects(Level_KoukuSaydonArena_WorldObjects.cpp)
bool_t CWorldSequencePlayer::Prewarm_HiddenObjectPose(
	const string& instanceId, const f32_t elapsedMs, const TARGET_SET& targets)
{
	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "WorldSequence.HiddenPose.Prewarm");
	const auto* instance = m_Document.Find_Instance(instanceId);
	const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

	// 판단 1. elapsedMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!instance || !sequence || !instance->enabled || instance->anchorKind != "WORLD" ||
		instance->motionEnd != WORLD_SEQUENCE_MOTION_END::HOLD || instance->bindings.size() != 1u ||
		instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
		sequence->objectMotion.EmissionCount() != 1u || !sequence->effectTracks.empty() || !std::isfinite(elapsedMs) ||
		elapsedMs < instance->startDelayMs || !std::isfinite(instance->playbackSpeed) ||
		instance->playbackSpeed <= 0.f || targets.objectPreparationOwner != this)
	{
		m_Status = "Hidden pose prewarm requires one prepared WORLD HOLD model without Effect tracks: " + instanceId;
		return false;
	}

	const auto& binding = instance->bindings.front();
	const auto* resource = m_Document.Find_ObjectResource(binding.targetId);
	const auto pool = m_PreparedObjectPools.find(binding.targetId);

	// 판단 2. m_PreparedObjectPools의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (!resource || pool == m_PreparedObjectPools.end() || !pool->second->acceptsReturns ||
		pool->second->levelIndex != targets.levelIndex || pool->second->idle.empty())
	{
		m_Status = "Hidden pose prewarm has no idle prepared clone: " + instanceId;
		return false;
	}

	const f32_t localMs = (std::min)(static_cast<f32_t>(sequence->durationMs),
									 (elapsedMs - instance->startDelayMs) * instance->playbackSpeed);
	const f32_t ageMs = localMs - sequence->objectMotion.EmissionDelayMs(0u);

	if (!std::isfinite(ageMs) || ageMs < 0.f)
	{
		m_Status = "Hidden pose prewarm precedes the object birth: " + instanceId;
		return false;
	}

	ACTIVE_INSTANCE active;
	active.instanceId = instanceId;
	PLAYER_ANCHOR anchor;

	XMStoreFloat4x4(&anchor.world, XMMatrixIdentity());
	float4x4_t world;

	if (!Sample_ObjectWorld(
			active,
			*instance,
			*sequence,
			*resource,
			binding.slotId,
			anchor,
			0u,
			ageMs,
			world,
			m_Status,
			true,
			targets.objectWorldPostTransform))
	{
		return false;
	}

	f32_t windowEnd = 0.f;
	const auto* animation = Find_AnimationTrackAt(*sequence, binding.slotId, ageMs, windowEnd);

	// 판단 3. 전투에서 빌릴 실제 복제본에 애니메이션을 한 번 평가한다. 복제본은
	// 숨긴 대기 상태를 유지하며 재생·소리·이펙트·장면 표시 변경을 시작하지 않는다.
	for (const auto& object : pool->second->idle)
	{
		if (!object || !object->Sample(world, false, animation, ageMs, windowEnd))
		{
			m_Status = "Hidden pose prewarm sample failed: " + instanceId;
			return false;
		}
	}

	m_Status = "Hidden endpoint pose prepared: " + instanceId;

	return true;
}

bool_t CWorldSequencePlayer::Resolve_BossBoneAnchor(
	const shared_ptr<CModel>& model, const float4x4_t& root, const string& bone, PLAYER_ANCHOR& out, string& status)
{
	// 판단 1. model의 멤버 Get_BoneMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!model || (!bone.empty() && !model->Has_Bone(bone.c_str())))
	{
		status = "World Object boss BODY bone is unavailable: " + bone;
		return false;
	}

	const matrix_t basis =
		bone.empty() ? XMLoadFloat4x4(&root) : model->Get_BoneMatrix(bone.c_str()) * XMLoadFloat4x4(&root);

	XMStoreFloat4x4(&out.world, basis);

	const auto* values = reinterpret_cast<const f32_t*>(&out.world);

	for (size_t i = 0u; i < 16u; ++i)
	{
		if (!std::isfinite(values[i]))
		{
			status = "World Object boss BODY bone pose is not finite: " + bone;
			return false;
		}
	}

	if (std::abs(XMVectorGetX(XMMatrixDeterminant(basis))) < .000001f)
	{
		status = "World Object boss BODY bone pose is singular: " + bone;
		return false;
	}

	out.bodyModel = model;

	// 오브젝트 샘플러는 소켓의 이동값을 보존하고 축을 정규화한다. 가져오기
	// 배율은 소품에만 적용하며 보스 배율은 이미 이 자세에 들어 있다.
	return true;
}

void CWorldSequencePlayer::Collect_ValidationTargets(
	const TARGET_SET& targets, WORLD_SEQUENCE_PLACEMENT_MAP& placements, WORLD_SEQUENCE_DEPLOY_MAP& deploy)
{
	placements.clear();
	deploy.clear();

	if (!targets.Is_Complete())
	{
		return;
	}

	// 현재 렌더 범위 밖까지 포함한 전체 배치 원본을 불러온다.
	vector<MAP_PLACEMENT_RECORD> records;
	string status;

	if (CMapAssetManager::Read_Placements(*targets.pCatalog, records, status))
	{
		for (const auto& row : records)
		{
			const auto* asset = targets.pCatalog->Find(row.assetId);
			placements.emplace(
				row.placementId,
				WORLD_SEQUENCE_PLACEMENT_INFO{
					row.signedScale,
					asset && asset->renderProfile.renderMode != MAP_ASSET_RENDER_MODE::BACKGROUND});
		}
	}

	for (const auto& entry : *targets.pPlacements)
	{
		const auto* asset = targets.pCatalog->Find(entry.record.assetId);
		placements.insert_or_assign(
			entry.record.placementId,
			WORLD_SEQUENCE_PLACEMENT_INFO{
				entry.record.signedScale,
				asset && asset->renderProfile.renderMode != MAP_ASSET_RENDER_MODE::BACKGROUND});
	}

	// 판단 1. info.animationClips에 넣을 값은 targets.pDeployRuntime->Get_Entries()의 각 항목에서 가져온다.
	for (const auto& entry : targets.pDeployRuntime->Get_Entries())
	{
		WORLD_SEQUENCE_DEPLOY_INFO info;

		if (entry.object && !entry.object->Is_StaticDeployModel())
		{
			// 판단 1-1. info.animationClips에 넣을 값은 entry.object->Get_AnimationClips()의 각 항목에서 가져온다.
			for (const auto& clip : entry.object->Get_AnimationClips())
			{
				info.animationClips.push_back(clip.name);
			}

			info.animationTargetSupported = !info.animationClips.empty();
		}

		deploy.emplace(entry.placement.runtimePlacementId, std::move(info));
	}
}

// 현재 표본의 본과 트랙 변환을 합성해 편집기의 월드 기준점을 얻는다.
static bool Sample_ObjectAnchor(
	const CWorldSequenceObject& object,
	const WORLD_SEQUENCE_EFFECT_TRACK* effect,
	const string& bone,
	bool_t boneRotation,
	float4x4_t& out)
{
	const auto& root = object.Get_SampledWorld();

	if (bone.empty())
	{
		out = root;
		return true;
	}

	const auto model = object.Get_Model();

	// 판단 1. model의 멤버 Get_BoneMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!model || !model->Has_Bone(bone.c_str()))
	{
		return false;
	}

	matrix_t objectWorld = XMLoadFloat4x4(&root);

	if (effect)
	{
		// WORLD 이펙트 루트와 동일하게 본 × EffectTrackTRS × ObjectWorld
		// 순으로 합성한다. ID가 비면 기존 모델 본의 피벗과 배율을 그대로 사용한다.
		objectWorld = XMMatrixScalingFromVector(XMLoadFloat3(&effect->scale)) *
					  XMMatrixRotationRollPitchYaw(
						  XMConvertToRadians(effect->rotationDegrees.x),
						  XMConvertToRadians(effect->rotationDegrees.y),
						  XMConvertToRadians(effect->rotationDegrees.z)) *
					  XMMatrixTranslationFromVector(XMLoadFloat3(&effect->positionOffset)) * objectWorld;
	}

	const matrix_t socket = model->Get_BoneMatrix(bone.c_str()) * objectWorld;
	const vector_t forward = boneRotation ? socket.r[2] : objectWorld.r[2];
	const float x = XMVectorGetX(forward), z = XMVectorGetZ(forward);

	// 판단 2. x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(x) || !std::isfinite(z) || (!boneRotation && x * x + z * z < 0.00000001f))
	{
		return false;
	}

	const float sx = XMVectorGetX(XMVector3Length(objectWorld.r[0]));
	const float sy = XMVectorGetX(XMVector3Length(objectWorld.r[1]));
	const float sz = XMVectorGetX(XMVector3Length(objectWorld.r[2]));
	matrix_t pivot = XMMatrixRotationY(std::atan2(x, z));

	if (boneRotation)
	{
		for (size_t axis = 0u; axis < 3u; ++axis)
		{
			// 판단 3. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
			if (XMVectorGetX(XMVector3LengthSq(socket.r[axis])) < 0.00000001f)
			{
				return false;
			}

			pivot.r[axis] = XMVector3Normalize(socket.r[axis]);
		}
	}

	pivot = XMMatrixScaling(sx, sy, sz) * pivot;
	pivot.r[3] = XMVectorSetW(socket.r[3], 1.f);
	XMStoreFloat4x4(&out, pivot);

	const auto* values = reinterpret_cast<const float*>(&out);

	for (size_t i = 0; i < 16u; ++i)
	{
		if (!std::isfinite(values[i]))
		{
			return false;
		}
	}

	return true;
}
// 호출 위치 · CWorldSequencePlayer::Try_GetSequencePivot
bool_t CWorldSequencePlayer::Try_GetObjectPivot(
	const string& instanceId,
	float4x4_t& out,
	const uint32_t emissionIndex,
	const string& bone,
	const bool_t boneRotation,
	const string& effectTrackId) const
{
	const auto active = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

	// 판단 1. m_Active의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (active == m_Active.end())
	{
		return false;
	}

	const auto* instance = m_Document.Find_Instance(instanceId);
	const auto* sequence = nullptr != instance ? m_Document.Find_Template(instance->templateId) : nullptr;
	const WORLD_SEQUENCE_EFFECT_TRACK* effect = nullptr;

	if (!effectTrackId.empty())
	{
		// 판단 2. instance의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!instance || !sequence || bone.empty() || !boneRotation || instance->anchorKind != "WORLD" ||
			instance->bindings.size() != 1u ||
			instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			return false;
		}

		for (const auto& track : sequence->effectTracks)
		{
			if (track.effectTrackId == effectTrackId)
			{
				if (effect)
				{
					return false;
				}

				effect = &track;
			}
		}

		// 판단 3. effect->rotationDegrees.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!effect || effect->slotId != instance->bindings.front().slotId || effect->resourceKind != "V1_EFFECT" ||
			!effect->followObject || !effect->inheritObjectRotation || !effect->bone.empty() ||
			!std::isfinite(effect->rotationDegrees.x) || !std::isfinite(effect->rotationDegrees.y) ||
			!std::isfinite(effect->rotationDegrees.z) || std::abs(effect->rotationDegrees.x) > .00001f ||
			std::abs(effect->rotationDegrees.z) > .00001f || !std::isfinite(effect->scale.x) ||
			!std::isfinite(effect->scale.y) || !std::isfinite(effect->scale.z) || effect->scale.x <= 0.f ||
			std::abs(effect->scale.x - effect->scale.y) > .00001f ||
			std::abs(effect->scale.x - effect->scale.z) > .00001f || !std::isfinite(effect->positionOffset.x) ||
			!std::isfinite(effect->positionOffset.y) || !std::isfinite(effect->positionOffset.z))
		{
			return false;
		}
	}

	if (nullptr == sequence || sequence->objectMotion.emissions.empty())
	{
		if (0u != emissionIndex || active->objects.size() != 1 || !active->objects.front().object ||
			!active->objects.front().object->Is_Visible())
		{
			return false;
		}

		return Sample_ObjectAnchor(*active->objects.front().object, effect, bone, boneRotation, out);
	}

	// 저작 행 하나는 기준점마다 복제본 하나를 만든다. WORLD 움직임은 기준점 하나만 갖는다.
	const CWorldSequenceObject* found = nullptr;

	for (const auto& entry : active->objects)
	{
		// 판단 4. 이번 순회의 인덱스 기준은 emissionIndex이다. entry.emissionIndex 값이 다르면 이 항목을 건너뛴다.
		if (entry.emissionIndex != emissionIndex || !entry.object)
		{
			continue;
		}

		if (found)
		{
			return false;
		}

		found = entry.object.get();
	}

	if (!found || !found->Is_Visible())
	{
		return false;
	}

	return Sample_ObjectAnchor(*found, effect, bone, boneRotation, out);
}

bool_t CWorldSequencePlayer::Try_GetPresentationBossAnchor(
	const string& archetype, const string& bone, PLAYER_ANCHOR& out, string& status) const
{
	status.clear();

	const CWorldSequenceObject* selected = nullptr;
	bool declared = false;

	for (const auto& active : m_Active)
	{
		const auto* instance = m_Document.Find_Instance(active.instanceId);

		// 판단 1. instance의 멤버 bindings에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!instance)
		{
			continue;
		}

		for (const auto& binding : instance->bindings)
		{
			if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
			{
				continue;
			}

			const auto* resource = m_Document.Find_ObjectResource(binding.targetId);

			if (!resource)
			{
				continue;
			}

			const auto* actor = CActorCatalog::Find_Boss(archetype);
			const bool derivedActor = actor && resource->animated &&
									  resource->materialSourceModelAssetId == actor->bodyModel &&
									  std::abs(resource->modelPreScale - actor->bodyModelPreScale) < .0000001f;

			// 판단 2. 이번 순회의 ID 기준은 archetype이다. resource->presentationBossArchetypeId 값이 다르면 이 항목을 건너뛴다.
			if (resource->presentationBossArchetypeId != archetype && !derivedActor)
			{
				continue;
			}

			declared = true;

			for (const auto& entry : active.objects)
			{
				if (entry.slotId != binding.slotId || !entry.object || !entry.object->Is_Visible())
				{
					continue;
				}

				if (selected && selected != entry.object.get())
				{
					status = "Cinematic World boss anchor is ambiguous: " + archetype;
					return false;
				}

				selected = entry.object.get();
			}
		}
	}

	if (!selected)
	{
		if (declared)
		{
			status = "Cinematic World boss anchor is waiting for its sampled actor: " + archetype;
		}

		return false;
	}

	if (!Resolve_BossBoneAnchor(selected->Get_Model(), selected->Get_SampledWorld(), bone, out, status))
	{
		return false;
	}

	out.liveBossAnchor = true;

	return true;
}

// 직접 호출 · CKoukuSaydonPresentationPlayer::Resolve_ModelReferenceWorldPivot(KoukuSaydonPresentationPlayer.cpp)
bool_t CWorldSequencePlayer::Try_GetSequencePivot(
	const string& instanceId,
	float4x4_t& out,
	const uint32_t emissionIndex,
	const string& bone,
	const bool_t boneRotation,
	const string& effectTrackId) const
{
	if (Try_GetObjectPivot(instanceId, out, emissionIndex, bone, boneRotation, effectTrackId))
	{
		return true;
	}

	if (!bone.empty() || !effectTrackId.empty())
	{
		return false;
	}

	// 판단 1. 맵·Deploy 배치를 가리키는 별칭에는 방출 행이 없으므로 인덱스 0에서만 참조할 수 있다.
	if (0u != emissionIndex)
	{
		return false;
	}

	const auto* instance = Get_Document().Find_Instance(instanceId);

	// 판단 2. instance의 멤버 bindings에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!instance)
	{
		return false;
	}

	const WORLD_SEQUENCE_BINDING* binding = nullptr;

	// 판단 3. 기존 맵 별칭 선택을 유지한다. Deploy 전용 시퀀스는 애니메이션 대상 소품을 찾는다.
	for (const auto kind : {WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT, WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT})
	{
		for (const auto& candidate : instance->bindings)
		{
			// 판단 3-1. 이번 순회의 ID 기준은 kind이다. candidate.targetKind 값이 다르면 이 항목을 건너뛴다.
			if (candidate.targetKind != kind)
			{
				continue;
			}

			if (candidate.slotId == "object")
			{
				binding = &candidate;
				break;
			}

			if (binding)
			{
				return false;
			}

			binding = &candidate;
		}

		if (binding)
		{
			break;
		}
	}

	if (!binding)
	{
		return false;
	}

	uint64_t placementId = 0;

	// 판단 4. active->sampledDeployPivots.find도 placementId를 사용하므로 먼저 Try_ParseTargetId의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!CWorldSequencePlayer::Try_ParseTargetId(*binding, placementId))
	{
		return false;
	}

	if (binding->targetKind == WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT)
	{
		const auto active = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

		// 판단 5. m_Active의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (active == m_Active.end())
		{
			return false;
		}

		const auto sampled = active->sampledDeployPivots.find(placementId);

		if (sampled == active->sampledDeployPivots.end())
		{
			return false;
		}

		out = sampled->second;
		return true;
	}

	MAP_PLACEMENT_RECORD record;

	if (!Try_GetSampledPlacementRecord(instanceId, placementId, record))
	{
		return false;
	}

	XMStoreFloat4x4(
		&out,
		XMMatrixScaling(record.signedScale.x, record.signedScale.y, record.signedScale.z) *
			XMMatrixRotationQuaternion(XMLoadFloat4(&record.rotationQuaternion)) *
			XMMatrixTranslation(record.position.x, record.position.y, record.position.z));

	return true;
}

// m_Active에서 instanceId 값이 instanceId와 일치하는 항목을 찾는다.
string CWorldSequencePlayer::Get_ObjectSampleStatus(const string& instanceId) const
{
	const auto active = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

	if (active == m_Active.end())
	{
		return "World Object preview is not active.";
	}

	if (!active->objectSampleStatus.empty())
	{
		return active->objectSampleStatus;
	}

	const auto* instance = m_Document.Find_Instance(instanceId);

	// 판단 1. instance의 멤버 bindings에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!instance)
	{
		return "World Object preview instance is unavailable.";
	}

	const bool hasObjects =
		(ranges::find(
			 instance->bindings,
			 WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE,
			 &WORLD_SEQUENCE_BINDING::targetKind) != instance->bindings.end());

	if (!hasObjects)
	{
		return "Placed World Object state sampled at its authored map placement.";
	}

	size_t visible = 0;
	const CWorldSequenceObject* first = nullptr;

	for (const auto& entry : active->objects)
	{
		if (entry.object && entry.object->Is_Visible())
		{
			++visible;

			if (!first)
			{
				first = entry.object.get();
			}
		}
	}

	if (!first)
	{
		return "World Object: 0 visible (outside lifetime or hidden by the current key).";
	}

	const auto& world = first->Get_SampledWorld();
	ostringstream status;
	status << "World Object: " << visible << " visible, first position (" << std::fixed << std::setprecision(2)
		   << world._41 << ", " << world._42 << ", " << world._43 << ").";

	return status.str();
}

void CWorldSequencePlayer::Collect_VisibleObjects(vector<shared_ptr<CWorldSequenceObject>>& out) const
{
	// 판단 1. out에 넣을 값은 {&m_Active, &m_Held}의 각 항목에서 가져온다.
	for (const auto* instances : {&m_Active, &m_Held})
	{
		// 판단 1-1. out에 넣을 값은 *instances의 각 항목에서 가져온다.
		for (const auto& instance : *instances)
		{
			// 판단 1-1-1. out에 넣을 값은 instance.objects의 각 항목에서 가져온다.
			for (const auto& entry : instance.objects)
			{
				if (entry.object && entry.object->Is_Visible())
				{
					out.push_back(entry.object);
				}
			}
		}
	}
}

void CWorldSequencePlayer::Collect_ObjectInspectionSamples(vector<OBJECT_INSPECTION_SAMPLE>& out) const
{
	// 판단 1. out에 넣을 값은 {&m_Active, &m_Held}의 각 항목에서 가져온다.
	for (const auto* instances : {&m_Active, &m_Held})
	{
		// 판단 1-1. out에 넣을 값은 *instances의 각 항목에서 가져온다.
		for (const auto& active : *instances)
		{
			const auto* instance = m_Document.Find_Instance(active.instanceId);

			if (!instance)
			{
				continue;
			}

			// 판단 1-1-1. out에 넣을 값은 active.objects의 각 항목에서 가져온다.
			for (const auto& entry : active.objects)
			{
				if (!entry.object)
				{
					continue;
				}

				const auto* binding = Find_ObjectBinding(*instance, entry.slotId);

				// 판단 1-1-1-1. binding의 멤버 targetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (!binding)
				{
					continue;
				}

				const auto* resource = m_Document.Find_ObjectResource(binding->targetId);

				if (!resource)
				{
					continue;
				}

				out.push_back(
					{active.instanceId,
					 entry.slotId,
					 resource->objectId,
					 resource->modelAssetId,
					 entry.emissionIndex,
					 entry.object});
			}
		}
	}
}

void CWorldSequencePlayer::Collect_ObjectColliderSamples(vector<OBJECT_COLLIDER_SAMPLE>& out) const
{
	out.clear();

	// 판단 1. m_Active에는 개별 적용 대상이 들어 있다. out.insert 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& active : m_Active)
	{
		out.insert(out.end(), active.objectColliderSamples.begin(), active.objectColliderSamples.end());
	}
}

// 직접 호출 · CClassSelectionPresentation::Set_Paused(ClassSelectionPresentation.cpp)
// paused 값을 m_bPaused에 기록한다.
void CWorldSequencePlayer::Set_Paused(const bool_t paused)
{
	m_bPaused = paused;
	auto& audio = CGameInstance::Get();

	for (const auto& active : m_Active)
	{
		for (const auto& sound : active.sounds)
		{
			audio.Pause_SoundCue(sound.handle, paused);
		}
	}

	// 판단 1. 활성 인스턴스에서 분리된 잔향도 아직 소리가 날 수 있다. 일시 정지 전환은 활성 사운드와 잔향 목록에 함께 적용한다.
	for (const auto& sound : m_RetiredSounds)
	{
		audio.Pause_SoundCue(sound.handle, paused);
	}
}

// 직접 호출 · CClassSelectionPresentation::Update(ClassSelectionPresentation.cpp)
// CGameInstance::Get().Stop_SoundCue에 해당 음향 재생을 중지한다.
void CWorldSequencePlayer::Update_SoundTails(const f32_t timeDelta)
{
	if (m_bPaused || !std::isfinite(timeDelta) || timeDelta < 0.f)
	{
		return;
	}

	// 판단 1. m_RetiredSounds에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 at에 이어 받는다.
	for (auto at = m_RetiredSounds.begin(); at != m_RetiredSounds.end();)
	{
		if (m_SoundAudience && !m_SoundAudience(at->ownerId))
		{
			CGameInstance::Get().Stop_SoundCue(at->handle);
			at = m_RetiredSounds.erase(at);
			continue;
		}

		at->remainingMs -= timeDelta * 1000.f;

		if (at->remainingMs > 0.f && CGameInstance::Get().Is_SoundCueActive(at->handle))
		{
			++at;
			continue;
		}

		CGameInstance::Get().Stop_SoundCue(at->handle);
		at = m_RetiredSounds.erase(at);
	}
}

void CWorldSequencePlayer::Finish_Sounds()
{
	auto& audio = CGameInstance::Get();

	// 판단 1. m_Active에는 개별 적용 대상이 들어 있다. clear 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (auto& active : m_Active)
	{
		for (const auto& sound : active.sounds)
		{
			audio.Stop_SoundCue(sound.handle);
		}

		active.sounds.clear();
		active.soundPlaybackFinished = true;
		active.seekSounds = false;
	}

	Stop_RetiredSounds();
}

void CWorldSequencePlayer::Retire_InstanceSoundTails(const string& instanceId)
{
	// 판단 1. 지정한 인스턴스 ID와 일치하는 활성 시퀀스를 찾아 잔류 사운드의 정리 경로로 전달한다.
	for (auto& active : m_Active)
	{
		if (active.instanceId == instanceId)
		{
			Retire_Sounds(active);
			active.soundPlaybackFinished = true;
		}
	}
}

// MainApp/World Object Tool의 리소스 시청은 저장 원점이 아니라 실제 첫 모델을
// 플레이어 앞에 놓는다. 기존 Sample_ObjectWorld를 읽기 전용으로 재사용하므로 방출
// 회전, key offset, seeded spawn을 제품과 같은 순서로 계산하고 공유 배치는 건드리지 않는다.
bool_t CWorldSequencePlayer::Try_GetObjectPreviewOrigin(
	const CWorldSequenceDocument& document, const string& instanceId, float3_t& outPosition, string& status)
{
	const auto* group = document.Find_ObjectResource(instanceId);
	vector<string> ids =
		group && !group->motionInstanceIds.empty() ? group->motionInstanceIds : vector<string>{instanceId};
	double sumX = 0.0, sumY = 0.0, sumZ = 0.0;
	size_t count = 0u;

	for (const auto& id : ids)
	{
		const auto* instance = document.Find_Instance(id);

		if (instance && !instance->enabled && group)
		{
			continue;
		}

		const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

		// 판단 1. instance의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!instance || !instance->enabled || instance->anchorKind != "WORLD" || instance->bindings.empty() ||
			!sequence || !sequence->objectMotion.EmissionCount())
		{
			status = "Near-character preview requires enabled WORLD model motions: " + id;
			return false;
		}

		// 첫 방출 행의 실제 출생 pose가 기준이다. 나머지 행에는 같은 이동만 더해서
		// 사용자가 만든 간격·경로·delay를 그대로 보존한다.
		const auto& emissions = sequence->objectMotion.emissions;
		uint32_t emitter = 0u;

		for (uint32_t index = 1u; index < emissions.size(); ++index)
		{
			if (emissions[index].startDelayMs < emissions[emitter].startDelayMs)
			{
				emitter = index;
			}
		}

		ACTIVE_INSTANCE active;
		active.instanceId = id;
		PLAYER_ANCHOR anchor;

		XMStoreFloat4x4(&anchor.world, XMMatrixIdentity());

		for (const auto& binding : instance->bindings)
		{
			const auto* resource = binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE
									   ? document.Find_ObjectResource(binding.targetId)
									   : nullptr;

			if (!resource || resource->modelAssetId.empty())
			{
				status = "Near-character preview cannot move a shared map/deploy placement: " + id;
				return false;
			}

			float4x4_t world;

			if (!Sample_ObjectWorld(
					active,
					*instance,
					*sequence,
					*resource,
					binding.slotId,
					anchor,
					emitter,
					0.f,
					world,
					status))
			{
				return false;
			}

			// 판단 2. world._41가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(world._41) || !std::isfinite(world._42) || !std::isfinite(world._43))
			{
				status = "Object preview birth position is not finite: " + id;
				return false;
			}

			sumX += world._41;
			sumY += world._42;
			sumZ += world._43;
			++count;
		}
	}

	if (!count)
	{
		status = "Object group has no enabled model motions.";
		return false;
	}

	const float3_t position{float(sumX / count), float(sumY / count), float(sumZ / count)};

	if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
	{
		status = "Object preview group position is not finite.";
		return false;
	}

	outPosition = position;

	return true;
}

bool_t CWorldSequencePlayer::Prepare_ObjectResources(const WORLD_SEQUENCE_INSTANCE& instance, const TARGET_SET& targets)
{
	const auto* sequence = m_Document.Find_Template(instance.templateId);

	if (sequence)
	{
		for (const auto& effect : sequence->effectTracks)
		{
			if (effect.resourceKind == "V1_EFFECT")
			{
				const vector<string> ids{effect.resourceId};
				vector<string> queued;

				if (!CEffectPresentationService::Queue_ProductTargets_Priority(ids, queued, m_Status))
				{
					return false;
				}

				const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(ids);

				if (probe.iFailedCount || probe.iUnavailableCount)
				{
					m_Status = "World Object V1 effect preparation failed: " + effect.resourceId;
					return false;
				}

				if (!probe.bCatalogRevisionCurrent || !probe.bSettled)
				{
					m_Status = "World Object V1 effect is preparing: " + effect.resourceId;
					return false;
				}

				const auto document = CEffectCatalog::Find_Loaded(effect.resourceId);
				const auto* binding = Find_ObjectBinding(instance, effect.slotId);
				const auto* owner = binding ? m_Document.Find_ObjectResource(binding->targetId) : nullptr;

				// 판단 1. document의 멤버 ModelCues에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!document || !owner)
				{
					m_Status = "World Object V1 effect has no prepared document or owner: " + effect.resourceId;
					return false;
				}

				for (const auto& cue : document->ModelCues)
				{
					if (cue.strModelAssetId != owner->modelAssetId)
					{
						m_Status = "World Object V1 model cue names a different model: " + cue.strCueId;
						return false;
					}
				}

				continue;
			}

			const auto key = effect.resourceKind + ":" + effect.resourceId;

			if (m_EffectSnapshots.contains(key))
			{
				continue;
			}

			shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> snapshot;
			string error;
			const auto kind =
				effect.resourceKind == "GROUP" ? EFFECT_V2_RESOURCE_KIND::GROUP : EFFECT_V2_RESOURCE_KIND::LEAF;

			if (!CEffectV2Catalog::Get().Load_ResourceSnapshot(kind, effect.resourceId, snapshot, error))
			{
				m_Status = "World Object effect admission failed: " + effect.resourceId + " / " + error;
				return false;
			}

			EFFECT_V2_GROUP group;

			if (kind == EFFECT_V2_RESOURCE_KIND::GROUP)
			{
				group = *snapshot->Find_Group(effect.resourceId);
			}
			else
			{
				group.strGroupId = effect.resourceId;
				EFFECT_V2_GROUP_CHILD child;
				child.strChildId = "object.effect.leaf";
				child.strResourceId = child.strEffectId = effect.resourceId;
				group.Children.push_back(child);
			}

			if (!CEffectV2Runtime::Prewarm_Group(group, snapshot, targets.device, targets.context))
			{
				m_Status =
					"World Object effect prewarm failed: " + effect.resourceId + " / " + CEffectV2Runtime::Last_Error();
				return false;
			}

			m_EffectSnapshots.emplace(key, std::move(snapshot));
		}
	}

	for (const auto& binding : instance.bindings)
	{
		if (sequence && binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT)
		{
			// 판단 2. 허용되는 원본 범위를 잘라낸 입력은 기존 미리보기 소유권을 반환하기 전에 거절한다.
			for (const auto& animation : sequence->animationTracks)
			{
				// 판단 2-1. 이번 순회가 찾는 슬롯 ID는 binding다. animation.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (animation.slotId != binding.slotId ||
					(animation.sourceStartMs == 0u && animation.sourceEndMs == 0u))
				{
					continue;
				}

				uint64_t targetId = 0u;
				const auto object = Try_ParseTargetId(binding, targetId) && targets.pDeployRuntime
										? targets.pDeployRuntime->Find(targetId)
										: nullptr;
				float duration = 0.f, seconds = 0.f;

				if (object)
				{
					for (const auto& clip : object->Get_AnimationClips())
					{
						if (clip.name == animation.clipName)
						{
							duration = clip.durationSeconds;
							break;
						}
					}
				}

				if (!CWorldSequenceDocument::Try_SampleAnimationTicks(
						animation,
						static_cast<float>(animation.startMs),
						static_cast<float>(sequence->durationMs),
						1.f,
						duration,
						seconds))
				{
					m_Status = "World sequence Deploy animation source range is unavailable: " + animation.clipName;
					return false;
				}
			}
		}

		if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			continue;
		}

		const auto* resource = m_Document.Find_ObjectResource(binding.targetId);

		if (!resource || resource->modelAssetId.empty())
		{
			m_Status = "World Object model binding is unavailable: " + binding.targetId;
			return false;
		}

		if (!targets.device || !targets.context)
		{
			m_Status = "World Object render device is unavailable.";
			return false;
		}

		auto model = m_ObjectModels.find(resource->objectId);

		if (model != m_ObjectModels.end() && (model->second.deviceIdentity != targets.device.Get() ||
											  model->second.contextIdentity != targets.context.Get() ||
											  model->second.catalogIdentity != targets.pCatalog))
		{
			m_Status = "World Object prepared model belongs to different render targets; reload its owner: " +
					   resource->objectId;
			return false;
		}

		if (model == m_ObjectModels.end())
		{
			const auto* prepared = Find_PreparedObjectModel(*resource, targets);

			if (!prepared)
			{
				prepared = Find_SharedObjectModel(*resource, targets);
			}

			if (prepared)
			{
				model = m_ObjectModels.emplace(resource->objectId, *prepared).first;
			}
		}

		if (model == m_ObjectModels.end() && !resource->presentationBossArchetypeId.empty())
		{
			OBJECT_MODEL staged;

			if (!Admit_PresentationBossModel(*resource, targets, staged))
			{
				return false;
			}

			model = m_ObjectModels.emplace(resource->objectId, std::move(staged)).first;
		}

		// 판단 3. m_ObjectModels의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 staged.deviceIdentity에 targets.device.Get() 값을
		// 저장한다.
		if (model == m_ObjectModels.end())
		{
			OBJECT_MODEL staged;
			staged.deviceIdentity = targets.device.Get();
			staged.contextIdentity = targets.context.Get();
			staged.catalogIdentity = targets.pCatalog;

			const auto path = CRuntimeAssetRoot::Resolve(resource->modelAssetId);

			// 판단 3-1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
			if (path.empty())
			{
				m_Status = "World Object model path is invalid: " + resource->modelAssetId;
				return false;
			}

			MODEL_ASSET_LOAD_DESC load;

			if (!CActorCatalog::Build_DerivedModelLoadDescription(
					resource->modelAssetId,
					resource->materialSourceModelAssetId,
					load,
					m_Status))
			{
				return false;
			}

			for (const auto& binding : resource->mapMaterialBindings)
			{
				const auto* asset = targets.pCatalog->Find(binding.sourceAssetId);

				// 판단 3-2. asset의 멤버 materialOverrides에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
				if (!asset)
				{
					m_Status = "World Object map material asset is missing: " + binding.sourceAssetId;
					return false;
				}

				const auto found = ranges::find(
					asset->materialOverrides,
					binding.sourceMaterialName,
					&MODEL_MATERIAL_OVERRIDE::materialName);

				// 판단 3-3. asset->materialOverrides의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (found == asset->materialOverrides.end() ||
					found->surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED)
				{
					m_Status =
						"World Object map surface binding is missing or unsupported: " + binding.sourceMaterialName;
					return false;
				}

				auto material = *found;
				material.materialName = binding.materialName;
				material.surface.sourceBgUnlit = binding.unlit;
				material.surface.hasBakedLighting = false;
				material.surface.hasStaticShadow = false;
				material.bakedAveragePath.clear();
				material.bakedDirectionalPath.clear();
				material.staticShadowPath.clear();

				if (!binding.diffuseTextureAssetId.empty())
				{
					material.surfaceDiffusePath = CRuntimeAssetRoot::Resolve(binding.diffuseTextureAssetId);

					if (material.surfaceDiffusePath.empty())
					{
						m_Status = "World Object surface texture is invalid";
						return false;
					}
				}

				Replace_MaterialOverride(load.materialOverrides, std::move(material));
			}

			if (resource->materialProfile)
			{
				MODEL_MATERIAL_OVERRIDE material;

				if (!CWorldSequenceDocument::Build_MaterialOverride(
						*resource->materialProfile,
						load.assetRoot,
						material))
				{
					m_Status = "World Object material admission failed: " + resource->objectId;
					return false;
				}

				Replace_MaterialOverride(load.materialOverrides, std::move(material));
			}

			staged.model = CModel::Create(
				targets.device,
				targets.context,
				resource->animated ? MODEL::ANIM : MODEL::NONANIM,
				load,
				XMMatrixScaling(resource->modelPreScale, resource->modelPreScale, resource->modelPreScale));

			// 판단 3-4. staged.model의 멤버 Attach_AnimationSet에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!staged.model || !staged.model->Get_NumMeshes())
			{
				m_Status = "World Object model admission failed: " + resource->modelAssetId;

				// 이 Create 오버로드는 비어 있지 않은 load.meshPath를 현재 스레드에서 디코딩한다.
				const auto report = CModelDecoderRegistry::Get().Get_LastReport();

				if (report.meshPath == load.meshPath)
				{
					if (!report.succeeded && !report.error.empty())
					{
						m_Status += " / " + report.error;
					}
					else if (report.succeeded)
					{
						m_Status += " / binary decoded; model setup failed";
					}
				}

				return false;
			}

			if (!resource->animationSetAssetId.empty())
			{
				/* 발탄 몸체 클립은 별도 AnimSet WModel에 들어
                   있다. 복제 전에 프로토타입에 부착해 모든 occurrence가
                   제품 보스와 같은 클립 표를 샘플하게 한다. */
				const auto animationSetPath = CRuntimeAssetRoot::Resolve(resource->animationSetAssetId);

				if (animationSetPath.empty())
				{
					m_Status = "World Object animation set path is invalid: " + resource->animationSetAssetId;
					return false;
				}

				const unique_ptr<CModel> animationSet = CModel::Create(
					targets.device,
					targets.context,
					MODEL::ANIM,
					animationSetPath.string().c_str(),
					XMMatrixScaling(resource->modelPreScale, resource->modelPreScale, resource->modelPreScale));

				if (!animationSet || !animationSet->Has_Animations() ||
					FAILED(staged.model->Attach_AnimationSet(*animationSet)))
				{
					m_Status = "World Object animation set does not match the body: " + resource->animationSetAssetId;
					return false;
				}
			}

			if (!resource->diffuseTextureAssetId.empty())
			{
				const auto texture = CRuntimeAssetRoot::Resolve(resource->diffuseTextureAssetId);

				if (texture.empty() ||
					FAILED(
						DirectX::CreateDDSTextureFromFileEx(
							targets.device.Get(),
							texture.c_str(),
							0u,
							D3D11_USAGE_DEFAULT,
							D3D11_BIND_SHADER_RESOURCE,
							0u,
							0u,
							DirectX::DDS_LOADER_FORCE_SRGB,
							nullptr,
							&staged.diffuse)) ||
					!staged.diffuse)
				{
					m_Status = "World Object texture admission failed: " + resource->diffuseTextureAssetId;
					return false;
				}
			}

			if (!staged.diffuse)
			{
				for (uint32_t mesh = 0; mesh < staged.model->Get_NumMeshes(); ++mesh)
				{
					if (!staged.model->Has_MaterialTexture(mesh, aiTextureType_DIFFUSE))
					{
						m_Status = "World Object diffuse texture is unavailable: " + resource->modelAssetId +
								   " (mesh " + std::to_string(mesh) + ")";
						return false;
					}
				}
			}

			model = m_ObjectModels.emplace(resource->objectId, std::move(staged)).first;
		}

		if (sequence)
		{
			for (const auto& animation : sequence->animationTracks)
			{
				// 판단 4. 이번 순회가 찾는 슬롯 ID는 binding다. animation.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (animation.slotId != binding.slotId)
				{
					continue;
				}

				uint32_t index = UINT32_MAX;

				for (uint32_t i = 0; i < model->second.model->Get_NumAnimations(); ++i)
				{
					if (animation.clipName == model->second.model->Get_AnimationName(i))
					{
						index = i;
						break;
					}
				}

				if (index == UINT32_MAX)
				{
					m_Status = "World Object clip is absent: " + animation.clipName;
					return false;
				}

				if (animation.sourceStartMs != 0u || animation.sourceEndMs != 0u)
				{
					float position = 0.f, duration = 0.f, ticks = 0.f;

					if (!model->second.model->Get_AnimationProgress(index, position, duration) ||
						!CWorldSequenceDocument::Try_SampleAnimationTicks(
							animation,
							static_cast<float>(animation.startMs),
							static_cast<float>(sequence->durationMs),
							model->second.model->Get_AnimationTickPerSecond(index),
							duration,
							ticks))
					{
						m_Status =
							"World Object animation source range exceeds the native clip range: " + animation.clipName;
						return false;
					}
				}
			}
		}

		if (sequence)
		{
			for (const auto& effect : sequence->effectTracks)
			{
				if (effect.slotId != binding.slotId)
				{
					continue;
				}

				if (!effect.bone.empty() && !model->second.model->Has_Bone(effect.bone.c_str()))
				{
					m_Status = "World Object Effect bone is unavailable: " + effect.bone;
					return false;
				}

				if (effect.resourceKind != "V1_EFFECT")
				{
					continue;
				}

				const auto document = CEffectCatalog::Find_Loaded(effect.resourceId);

				for (const auto& element : document->Elements)
				{
					const auto& attachment = element.ActionCueAttachment;

					if (element.bVisible && attachment.bEnabled && attachment.bFollow &&
						attachment.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::CAMERA_VIEW &&
						!model->second.model->Has_Bone(attachment.strRuntimeBoneName.c_str()))
					{
						// 이 슬롯에 본이 없어도 거절하지 않는다. Sample_ObjectEffectAttachments는
						// 제품의 소유자 부착 경로와 같이 오브젝트 피벗을 대체 기준으로 사용한다.
						OutputDebugStringA(("[Client][WorldObject] V1 source bone '" + attachment.strRuntimeBoneName +
											"' is absent on " + resource->modelAssetId + "; slot '" +
											attachment.strRuntimeAnchorSlotId + "' follows the object pivot (" +
											effect.resourceId + ")\n")
											   .c_str());
						break;
					}
				}
			}
		}

		if (sequence)
		{
			for (const auto& collider : sequence->colliderTracks)
			{
				if (collider.slotId == binding.slotId && !collider.attachmentBone.empty() &&
					!model->second.model->Has_Bone(collider.attachmentBone.c_str()))
				{
					m_Status = "World Object collider bone is unavailable: " + collider.attachmentBone;
					return false;
				}
			}
		}

		Remember_SharedObjectModel(*resource, model->second, targets);
	}

	return true;
}

// 직접 호출 · CWorldSequencePlayer::Apply_Instance(WorldSequencePlayer.cpp)
bool_t CWorldSequencePlayer::Apply_Objects(
	ACTIVE_INSTANCE& active,
	const WORLD_SEQUENCE_INSTANCE& instance,
	const WORLD_SEQUENCE_TEMPLATE& sequence,
	const TARGET_SET& targets,
	const f32_t localMs,
	const bool_t visible,
	const bool_t holdFinalPose,
	const f32_t emissionStartMs,
	const f32_t emissionRate,
	const string& emissionMotionId)
{
	active.objectSampleStatus.clear();
	active.objectColliderSamples.clear();
	vector<OBJECT_COLLIDER_SAMPLE> colliderSamples;

	for (auto& entry : active.objects)
	{
		entry.object->Hide();
		entry.npcPreviewSuppression.reset();
	}

	if (!visible || (ranges::find(
						 instance.bindings,
						 WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE,
						 &WORLD_SEQUENCE_BINDING::targetKind) == instance.bindings.end()))
	{
		return true;
	}

	vector<PLAYER_ANCHOR> anchors;

	if (instance.anchorKind == "BOSS")
	{
		const auto* resource = m_Document.Find_ObjectResource(instance.bindings.front().targetId);
		PLAYER_ANCHOR anchor;
		anchor.liveBossAnchor = true;

		// 판단 1. resource의 멤버 objectId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!resource || !targets.bossAnchor ||
			!targets
				 .bossAnchor(resource->anchorBossArchetypeId, resource->anchorBone, anchor, active.objectSampleStatus))
		{
			if (active.objectSampleStatus.empty())
			{
				active.objectSampleStatus = "World Object Boss anchor is unavailable.";
			}

			m_Status = active.objectSampleStatus;
			return true;
		}

		anchors.push_back(anchor);
	}
	else if (!targets.objectEmissionAnchor && instance.anchorKind == "PLAYER")
	{
		if (targets.playerAnchors)
		{
			anchors = targets.playerAnchors();
		}

		if (anchors.empty())
		{
			active.objectSampleStatus = "World Object Character anchor is waiting for a living replicated player.";
			return true;
		}
	}
	else
	{
		PLAYER_ANCHOR world;

		XMStoreFloat4x4(&world.world, XMMatrixIdentity());
		anchors.push_back(world);
	}

	const auto& motion = sequence.objectMotion;

	for (const auto& binding : instance.bindings)
	{
		if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			continue;
		}

		const auto* resource = m_Document.Find_ObjectResource(binding.targetId);
		const auto model = m_ObjectModels.find(binding.targetId);
		const auto* track = Find_Track(sequence, binding.slotId);

		if (!resource || model == m_ObjectModels.end())
		{
			m_Status = "World Object model was not prepared: " + binding.targetId;
			return false;
		}

		for (const auto& anchor : anchors)
		{
			for (uint32_t emitter = 0; emitter < motion.EmissionCount(); ++emitter)
			{
				const f32_t delayMs = static_cast<f32_t>(motion.EmissionDelayMs(emitter));
				const f32_t ageMs = localMs - delayMs;

				if (ageMs < 0.f || (!holdFinalPose && !sequence.effectTracks.empty() && ageMs >= sequence.durationMs))
				{
					continue;
				}

				const f32_t birthMs = emissionStartMs + delayMs / emissionRate;

				if (!sequence.effectTracks.empty() && active.durationMs && birthMs >= active.durationMs)
				{
					continue;
				}

				PLAYER_ANCHOR emissionAnchor;
				const auto emissionKey =
					emissionMotionId + ":" + std::to_string(emissionStartMs) + ":" + std::to_string(emitter);

				if (!Get_EmissionAnchor(active, targets, emissionKey, birthMs, anchor, emissionAnchor))
				{
					return false;
				}

				auto found = active.objects.begin();

				for (; found != active.objects.end(); ++found)
				{
					if (found->slotId == binding.slotId && found->entityId == anchor.entityId &&
						found->emissionIndex == emitter)
					{
						break;
					}
				}

				// 판단 2. active.objects의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 active.objects에 결과를 추가한다.
				if (found == active.objects.end())
				{
					size_t total = 0;

					for (const auto& value : m_Active)
					{
						total += value.objects.size();
					}

					if (total >= 1024u)
					{
						m_Status = "World Object instance budget reached (1024).";
						return false;
					}

					shared_ptr<CWorldSequenceObject> object;
					shared_ptr<PREPARED_OBJECT_POOL> pool;
					const auto* prepared = Find_SharedObjectModel(*resource, targets);

					if (prepared && prepared->model == model->second.model)
					{
						const auto available =
							targets.objectPreparationOwner->m_PreparedObjectPools.find(resource->objectId);

						if (available != targets.objectPreparationOwner->m_PreparedObjectPools.end() &&
							available->second->acceptsReturns && available->second->levelIndex == targets.levelIndex &&
							!available->second->idle.empty())
						{
							pool = available->second;
							object = std::move(pool->idle.back());
							pool->idle.pop_back();
						}
					}

					if (!object)
					{
						CWorldSequenceObject::DESC desc;
						desc.levelIndex = targets.levelIndex;
						desc.modelPrototype = model->second.model;
						desc.diffuseTexture = model->second.diffuse;
						Fill_PresentationParts(model->second.presentationBossArchetypeId, desc);
						shared_ptr<CGameObject> staged;

						if (FAILED(
								CGameInstance::Get().Add_GameObject_to_Layer(
									targets.levelIndex,
									CWorldSequenceObject::PROTOTYPE_TAG,
									targets.levelIndex,
									CWorldSequenceObject::LAYER_TAG,
									&desc,
									&staged)))
						{
							m_Status = "World Object clone/shader creation failed: " + resource->objectId;
							return false;
						}

						object = dynamic_pointer_cast<CWorldSequenceObject>(staged);

						// 판단 2-1. object의 멤버 Get_RenderStatus에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
						if (!object)
						{
							CGameInstance::Get().Remove_GameObject_from_Layer(
								targets.levelIndex,
								CWorldSequenceObject::LAYER_TAG,
								staged);
							m_Status = "World Object clone type is invalid: " + resource->objectId;
							return false;
						}
					}

					active.objects.push_back(
						{binding.slotId,
						 anchor.entityId,
						 emitter,
						 targets.levelIndex,
						 std::move(object),
						 std::move(pool)});
					found = active.objects.end() - 1;
				}

				const auto key = track ? Sample_Track(sequence, *track, ageMs) : WORLD_SEQUENCE_TRANSFORM_KEY{};
				float4x4_t stored;

				if (!Sample_ObjectWorld(
						active,
						instance,
						sequence,
						*resource,
						binding.slotId,
						emissionAnchor,
						emitter,
						(std::min)(ageMs, static_cast<f32_t>(sequence.durationMs)),
						stored,
						m_Status,
						true,
						targets.objectWorldPostTransform))
				{
					return false;
				}

				f32_t windowEnd = 0.f;
				const auto* animation = Find_AnimationTrackAt(sequence, binding.slotId, ageMs, windowEnd);

				// 판단 3. found->object의 멤버 Get_RenderStatus에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
				if (!found->object)
				{
					m_Status = "World Object clone type is invalid: " + resource->objectId;
					return false;
				}

				if (!found->object->Get_RenderStatus().empty())
				{
					m_Status = found->object->Get_RenderStatus() + " / " + resource->objectId;
					return false;
				}

				for (const auto& material : sequence.materialTracks)
				{
					// 판단 4. 이번 순회가 찾는 슬롯 ID는 binding다. material.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
					if (material.slotId != binding.slotId)
					{
						continue;
					}

					MODEL_SOURCE_CHARACTER_PARAMETERS parameters;
					const auto& objectModel = found->object->Get_Model();

					// 판단 5. Apply_ObjectMaterialConstants도 parameters를 사용하므로 먼저 Try_SampleMaterialParameters의 결과를 확인한다.
					// 이 경우에는 false를 반환한다.
					if (!resource->materialProfile || !objectModel ||
						!CWorldSequenceDocument::Try_SampleMaterialParameters(
							*resource->materialProfile,
							material,
							ageMs,
							parameters))
					{
						m_Status = "World Object native material sample failed: " + material.materialName;
						return false;
					}

					if (!Apply_ObjectMaterialConstants(*objectModel, material.materialName, parameters, m_Status))
					{
						return false;
					}
				}

				if (!found->object->Sample(stored, key.visible, animation, ageMs, windowEnd))
				{
					m_Status = "World Object transform/animation sample failed: " + resource->objectId;
					return false;
				}

				if (found->object->Is_Visible() && !binding.previewNpcPlacementId.empty())
				{
					const auto npc = targets.Resolve_PreviewNpc(binding.previewNpcPlacementId);

					if (!npc)
					{
						found->object->Hide();
						m_Status = "NPC preview requires its live placement: " + binding.previewNpcPlacementId;
						return false;
					}

					found->npcPreviewSuppression = std::make_shared<CPreviewActorSuppression>(npc);
				}

				if (found->object->Is_Visible())
				{
					// 판단 6. colliderSamples에 넣을 값은 sequence.colliderTracks의 각 항목에서 가져온다.
					for (const auto& collider : sequence.colliderTracks)
					{
#ifndef _DEBUG
						// 판단 6-1. Release의 F1은 빙고 머리 위치만 조회한다. 저작용 본 미리보기는 Debug에서만 제공한다.
						if (collider.colliderTrackId != "collider.bingo.hammer.head")
						{
							continue;
						}
#endif
						// 판단 6-2. 이번 순회가 찾는 슬롯 ID는 binding다. collider.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
						if (collider.slotId != binding.slotId || ageMs < collider.startMs ||
							ageMs >= static_cast<double>(collider.startMs) + collider.durationMs)
						{
							continue;
						}

						OBJECT_COLLIDER_SAMPLE sample;

						if (!Sample_ObjectCollider(
								collider,
								*resource,
								key,
								motion,
								emitter,
								active.placement,
								*found->object,
								sample))
						{
							m_Status = "World Object collider attachment sample failed: " + collider.colliderTrackId;
							return false;
						}

						sample.instanceId = active.instanceId;
						sample.colliderTrackId = collider.colliderTrackId;
						sample.emissionIndex = emitter;
						colliderSamples.push_back(std::move(sample));
					}
				}

				if (anchor.liveBossAnchor && (resource->objectId == "world.object.kouku.saydon_showtime_gun_left" ||
											  resource->objectId == "world.object.kouku.saydon_showtime_gun_right"))
				{
					CKoukuSaydonPresentationPartsService::Track_SaydonWeaponReplacement(
						found->weaponReplacement,
						anchor.bodyModel,
						found->object);
				}
				else
				{
					found->weaponReplacement.reset();
				}

				if (anchor.liveBossAnchor && resource->objectId == "world.object.kouku.saydon_hat_right")
				{
					CKoukuSaydonPresentationPartsService::Track_SaydonHatReplacement(
						found->hatReplacement,
						anchor.bodyModel,
						found->object);
				}
				else
				{
					found->hatReplacement.reset();
				}
			}
		}
	}

	active.objectColliderSamples = std::move(colliderSamples);

	return true;
}

// 호출 위치 · CWorldSequencePlayer::Apply_Objects
// key를 키로 active.emissionAnchors에서 대응 항목을 찾는다.
bool_t CWorldSequencePlayer::Get_EmissionAnchor(
	ACTIVE_INSTANCE& active,
	const TARGET_SET& targets,
	const string& key,
	const f32_t birthMs,
	const PLAYER_ANCHOR& baseline,
	PLAYER_ANCHOR& out)
{
	out = baseline;

	if (!targets.objectEmissionAnchor || baseline.liveBossAnchor)
	{
		return true;
	}

	const auto existing = active.emissionAnchors.find(key);

	// 판단 1. existing가 active.emissionAnchors의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (existing != active.emissionAnchors.end())
	{
		out = existing->second;
		return true;
	}

	// 판단 2. birthMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(birthMs) || birthMs < 0.f || !targets.objectEmissionAnchor(birthMs, out.world))
	{
		m_Status = "World Object emission origin is unavailable at " + std::to_string(birthMs) + " ms.";
		return false;
	}

	const auto* values = reinterpret_cast<const f32_t*>(&out.world);

	for (size_t i = 0; i < 16u; ++i)
	{
		if (!std::isfinite(values[i]))
		{
			m_Status = "World Object emission origin is not finite.";
			return false;
		}
	}

	const matrix_t world = XMLoadFloat4x4(&out.world);

	if (std::abs(out.world._14) > .00001f || std::abs(out.world._24) > .00001f || std::abs(out.world._34) > .00001f ||
		std::abs(out.world._44 - 1.f) > .00001f || std::abs(XMVectorGetX(XMMatrixDeterminant(world))) < .000001f)
	{
		m_Status = "World Object emission origin is not an invertible affine transform.";
		return false;
	}

	out.emissionOverride = true;
	active.emissionAnchors.emplace(key, out);

	return true;
}

// 호출 위치 · CWorldSequencePlayer::Prewarm_HiddenObjectPose
bool_t CWorldSequencePlayer::Sample_ObjectWorld(
	const ACTIVE_INSTANCE& active,
	const WORLD_SEQUENCE_INSTANCE& instance,
	const WORLD_SEQUENCE_TEMPLATE& sequence,
	const WORLD_SEQUENCE_OBJECT_RESOURCE& resource,
	const string& slotId,
	const PLAYER_ANCHOR& anchor,
	const uint32_t emitter,
	const f32_t ageMs,
	float4x4_t& out,
	string& status,
	const bool_t inheritObjectRotation,
	const TARGET_SET::POST_TRANSFORM& postTransform)
{
	const auto& motion = sequence.objectMotion;
	const auto* track = Find_Track(sequence, slotId);
	const auto key = track ? Sample_Track(sequence, *track, ageMs) : WORLD_SEQUENCE_TRANSFORM_KEY{};
	const float seconds = ageMs * 0.001f;
	uint32_t random = motion.seed ^ ((emitter + 1u) * 0x9e3779b9u);
	const float spread = XMConvertToRadians(motion.spreadDegrees);
	const matrix_t direction = sequence.effectTracks.empty()
								   ? XMMatrixRotationRollPitchYaw(
										 (Next_RandomUnit(random) - .5f) * spread,
										 (Next_RandomUnit(random) - .5f) * spread * 2.f,
										 0.f)
								   : XMMatrixRotationY((Next_RandomUnit(random) - .5f) * spread);
	const vector_t velocity = XMVector3TransformNormal(XMLoadFloat3(&motion.velocity), direction);

	// 기존 속도 난수를 뽑은 뒤 위치를 샘플해 분포 크기가 0이면 예전 경로를 보존한다.
	// 경과 시각을 다시 샘플하거나 이펙트를 붙여도 시드와 방출기 조합은 같다.
	const float spawnX = (Next_RandomUnit(random) * 2.f - 1.f) * motion.spawnHalfExtents.x;
	const float spawnY = (Next_RandomUnit(random) * 2.f - 1.f) * motion.spawnHalfExtents.y;
	const float spawnZ = (Next_RandomUnit(random) * 2.f - 1.f) * motion.spawnHalfExtents.z;
	const vector_t spawnOffset = XMVectorSet(spawnX, spawnY, spawnZ, 0.f);
	const matrix_t revolution = XMMatrixRotationRollPitchYaw(
		XMConvertToRadians(motion.revolutionDegreesPerSecond.x * seconds),
		XMConvertToRadians(motion.revolutionDegreesPerSecond.y * seconds),
		XMConvertToRadians(motion.revolutionDegreesPerSecond.z * seconds));
	const vector_t orbit = XMLoadFloat3(&motion.revolutionOffset);
	const bool hasAuthoredEmissions = !motion.emissions.empty();
	const bool hasInstanceOffset = !((active.placement && instance.anchorKind == "WORLD") || anchor.emissionOverride);

	// 기존 방출기는 기존 덧셈 순서를 보존한다. 저작 행은 로컬 움직임을 먼저
	// 회전시키고 그 뒤 인스턴스의 이동이 적용되지 않은 고리 중심을 더한다.
	const vector_t instanceOffset = hasInstanceOffset ? XMLoadFloat3(&instance.position) : XMVectorZero();
	const vector_t position = (hasAuthoredEmissions ? XMVectorZero() : instanceOffset) +
							  XMLoadFloat3(&key.positionOffset) + spawnOffset + velocity * seconds +
							  XMLoadFloat3(&motion.acceleration) * (.5f * seconds * seconds) +
							  XMVector3TransformNormal(orbit, revolution) - orbit;
	const vector_t scale = XMLoadFloat3(&resource.scale) * XMLoadFloat3(&key.scaleMultiplier);
	matrix_t basis = XMLoadFloat4x4(&anchor.world);

	for (int axis = 0; axis < 3; ++axis)
	{
		const float length = XMVectorGetX(XMVector3LengthSq(basis.r[axis]));

		// 판단 1. length가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(length) || length < 1e-6f)
		{
			status = "World Object anchor transform is invalid: " + resource.objectId;
			return false;
		}

		basis.r[axis] = XMVectorSetW(XMVector3Normalize(basis.r[axis]), 0.f);
	}

	// 바닥 콜라이더는 방출과 배치의 방향만 사용한다. 메시를 세우는 보정이나 자체 회전은 제외한다.
	// 부착 이펙트도 표시 모델의 자세를 바꾸지 않고 이 좌표계를 공유할 수 있다.
	const matrix_t rotation = inheritObjectRotation
								  ? XMMatrixRotationQuaternion(XMLoadFloat4(&key.rotationQuaternion)) *
										XMMatrixRotationRollPitchYaw(
											XMConvertToRadians(motion.angularVelocityDegrees.x * seconds),
											XMConvertToRadians(motion.angularVelocityDegrees.y * seconds),
											XMConvertToRadians(motion.angularVelocityDegrees.z * seconds))
								  : XMMatrixIdentity();
	matrix_t world = XMMatrixScalingFromVector(scale) * rotation * XMMatrixTranslationFromVector(position);

	/* 저작 행의 회전은 궤도와 시드 기반 스폰 오프셋을 포함한 로컬 움직임
       전체에 먼저 적용한다. 그 뒤 기존 배치·실시간 기준점과 합성한다. */
	if (hasAuthoredEmissions)
	{
		const auto& emission = motion.emissions[(std::min)(static_cast<size_t>(emitter), motion.emissions.size() - 1u)];
		world *= XMMatrixRotationY(XMConvertToRadians(emission.yawDegrees)) *
				 XMMatrixTranslationFromVector(XMLoadFloat3(&emission.positionOffset));

		if (hasInstanceOffset)
		{
			world *= XMMatrixTranslationFromVector(instanceOffset);
		}
	}

	const bool localPlacement = active.placement && (instance.anchorKind == "BOSS" || instance.anchorKind == "PLAYER");

	if (!anchor.emissionOverride && !localPlacement)
	{
		world *= basis;
	}

	if (active.placement)
	{
		const auto& placement = *active.placement;
		world *= XMMatrixScalingFromVector(XMLoadFloat3(&placement.scale)) *
				 XMMatrixRotationRollPitchYaw(
					 XMConvertToRadians(placement.rotationDegrees.x),
					 XMConvertToRadians(placement.rotationDegrees.y),
					 XMConvertToRadians(placement.rotationDegrees.z)) *
				 (anchor.emissionOverride ? XMMatrixIdentity()
										  : XMMatrixTranslationFromVector(XMLoadFloat3(&placement.position)));
	}
	else if (!anchor.emissionOverride)
	{
		world.r[3] += XMVectorSet(active.positionOffset.x, active.positionOffset.y, active.positionOffset.z, 0.f);
	}

	if (anchor.emissionOverride || localPlacement)
	{
		world *= basis;
	}

	if (postTransform)
	{
		float4x4_t post;

		if (!Sample_ObjectPresentationPostTransform(postTransform, instance.instanceId, ageMs, post, status))
		{
			return false;
		}

		world *= XMLoadFloat4x4(&post);
	}

	XMStoreFloat4x4(&out, world);

	return true;
}

// 현재 프레임 뒤에도 이력을 다시 계산하므로 배치와 트랙을 복사하고 원본 문서와 모델의 수명을 공유한다.
struct CWorldSequencePlayer::EFFECT_TRANSFORM_PROVIDER final : public IEffectTransformSource
{
	EFFECT_TRANSFORM_PROVIDER(
		const ACTIVE_INSTANCE& inPlacementState,
		const WORLD_SEQUENCE_INSTANCE& inOwner,
		const WORLD_SEQUENCE_TEMPLATE& inSequence,
		const WORLD_SEQUENCE_OBJECT_RESOURCE& inResource,
		const WORLD_SEQUENCE_EFFECT_TRACK& inEffect,
		const PLAYER_ANCHOR& inEmissionAnchor,
		uint32_t inEmitter,
		f32_t inTrigger,
		float inEffectTimeScale,
		float inSourceCycleStartMs,
		const shared_ptr<CModel>& inModel,
		const shared_ptr<const EFFECT_DOCUMENT_DESC>& inDocument,
		bool inV1)
		: placementState{inPlacementState}, owner{inOwner}, sequence{inSequence}, resource{inResource},
		  effect{inEffect}, emissionAnchor{inEmissionAnchor}, emitter{inEmitter}, trigger{inTrigger},
		  effectTimeScale{inEffectTimeScale}, sourceCycleStartMs{inSourceCycleStartMs}, model{inModel},
		  document{inDocument}, v1{inV1}
	{
	}

	bool_t Sample_Transform(float seconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& output, string& error) const override
	{
		output.SourceAnchorWorlds.clear();

		// 판단 1. seconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(seconds) || seconds < 0.f)
		{
			return false;
		}

		const float sampleMs =
			(std::min)(trigger + (effect.followObject ? sourceCycleStartMs + seconds * 1000.f / effectTimeScale : 0.f),
					   static_cast<float>(sequence.durationMs));
		float4x4_t objectWorld;

		if (!Sample_ObjectWorld(
				placementState,
				owner,
				sequence,
				resource,
				effect.slotId,
				emissionAnchor,
				emitter,
				sampleMs,
				objectWorld,
				error,
				effect.inheritObjectRotation))
		{
			return false;
		}

		matrix_t pivot = XMLoadFloat4x4(&objectWorld);

		// 판단 2. V2는 기존 미터 단위 크기를 유지한다. V1은 Object의
		// 저작 소유자 배율을 공유해 두 인형 변형 모두 같은 비율로 부착되게 한다.
		if (!v1)
		{
			for (int axis = 0; axis < 3; ++axis)
			{
				pivot.r[axis] = XMVectorSetW(XMVector3Normalize(pivot.r[axis]), 0.f);
			}
		}

		if (!effect.bone.empty())
		{
			float4x4_t bone;

			if (!Sample_ObjectEffectBone(model, sequence, effect.slotId, effect.bone, sampleMs, bone, error))
			{
				return false;
			}

			pivot = XMLoadFloat4x4(&bone) * pivot;
		}

		const matrix_t local = XMMatrixScalingFromVector(XMLoadFloat3(&effect.scale)) *
							   XMMatrixRotationRollPitchYaw(
								   XMConvertToRadians(effect.rotationDegrees.x),
								   XMConvertToRadians(effect.rotationDegrees.y),
								   XMConvertToRadians(effect.rotationDegrees.z)) *
							   XMMatrixTranslationFromVector(XMLoadFloat3(&effect.positionOffset));

		XMStoreFloat4x4(&output.RootWorld, local * pivot);

		return !document || Sample_ObjectEffectAttachments(
								*document,
								model,
								sequence,
								effect.slotId,
								sampleMs,
								output.RootWorld,
								output.SourceAnchorWorlds,
								error);
	}

	ACTIVE_INSTANCE placementState;
	WORLD_SEQUENCE_INSTANCE owner;
	WORLD_SEQUENCE_TEMPLATE sequence;
	WORLD_SEQUENCE_OBJECT_RESOURCE resource;
	WORLD_SEQUENCE_EFFECT_TRACK effect;
	PLAYER_ANCHOR emissionAnchor;
	uint32_t emitter;
	f32_t trigger;
	float effectTimeScale;
	float sourceCycleStartMs;
	shared_ptr<CModel> model;
	shared_ptr<const EFFECT_DOCUMENT_DESC> document;
	bool v1;
};

bool_t CWorldSequencePlayer::Apply_ObjectEffects(
	ACTIVE_INSTANCE& active, const WORLD_SEQUENCE_INSTANCE& instance, const TARGET_SET& targets)
{
	// 오디오의 seek flag는 앞선 Apply_Sounds가 소비하므로 effect 요청을 별도로 한 번 소비한다.
	const bool_t exactEffectSample = active.exactEffectSample;
	active.exactEffectSample = false;
	vector<PLAYER_ANCHOR> anchors;

	if (instance.anchorKind == "BOSS")
	{
		const auto* resource = m_Document.Find_ObjectResource(instance.bindings.front().targetId);
		PLAYER_ANCHOR anchor;
		anchor.liveBossAnchor = true;

		if (resource && targets.bossAnchor &&
			targets
				.bossAnchor(resource->anchorBossArchetypeId, resource->anchorBone, anchor, active.objectSampleStatus))
		{
			anchors.push_back(anchor);
		}
	}
	else if (!targets.objectEmissionAnchor && instance.anchorKind == "PLAYER")
	{
		if (targets.playerAnchors)
		{
			anchors = targets.playerAnchors();
		}
	}
	else
	{
		PLAYER_ANCHOR anchor;

		XMStoreFloat4x4(&anchor.world, XMMatrixIdentity());
		anchors.push_back(anchor);
	}

	unordered_set<string> wanted;

	// 판단 1. 아직 보이는 사건을 소유 시계에서 매번 다시 계산한다. 앞선 NEXT·LOOP의
	// 잔여 표현을 보존하므로 직접 탐색해도 보통 재생과 같은 결과가 나온다.

	const f32_t end = active.durationMs ? static_cast<f32_t>(active.durationMs) : (numeric_limits<f32_t>::max)();
	const bool changed = !active.motionInstanceId.empty() && active.elapsedMs >= active.motionStartMs;

	if (!Sample_EffectChain(
			active,
			targets,
			anchors,
			wanted,
			exactEffectSample,
			active.instanceId,
			0.f,
			changed ? (std::min)(end, active.motionStartMs) : end) ||
		(changed && !Sample_EffectChain(
						active,
						targets,
						anchors,
						wanted,
						exactEffectSample,
						active.motionInstanceId,
						active.motionStartMs,
						end)))
	{
		return false;
	}

	for (size_t index = 0; index < active.effects.size();)
	{
		if (wanted.contains(active.effects[index].key))
		{
			++index;
			continue;
		}

		if (active.effects[index].handle)
		{
			CEffectV2Runtime::Stop_Group(active.effects[index].handle);
		}

		if (active.effects[index].v1Handle)
		{
			CEffectPresentationService::Stop_WorldRoot({active.effects[index].v1Handle});
		}

		active.effects.erase(active.effects.begin() + static_cast<ptrdiff_t>(index));
	}

	return true;
}

// 전환 직전과 직후의 트랙이 같은 활성 목록을 갱신한다. 두 구간을 모두 평가한 뒤 만료된 항목을 정리한다.
bool_t CWorldSequencePlayer::Sample_EffectChain(
	ACTIVE_INSTANCE& active,
	const TARGET_SET& targets,
	const vector<PLAYER_ANCHOR>& anchors,
	unordered_set<string>& wanted,
	bool_t exactEffectSample,
	const string& firstId,
	f32_t firstStartMs,
	f32_t cutoffMs)
{
	const auto* motion = m_Document.Find_Instance(firstId);
	f32_t start = firstStartMs;

	for (uint32_t depth = 0; motion && depth <= 32u; ++depth)
	{
		const auto* sequence = m_Document.Find_Template(motion->templateId);

		// 판단 1. sequence의 멤버 effectTracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!sequence)
		{
			return false;
		}

		const f32_t rate = motion->playbackSpeed * active.playbackSpeed;
		start += motion->startDelayMs;

		const f32_t localMs = (active.elapsedMs - start) * rate;

		if (localMs < 0.f || start > cutoffMs)
		{
			break;
		}

		const f32_t period = static_cast<f32_t>(motion->CycleSpanMs(*sequence));

		for (const auto& effect : sequence->effectTracks)
		{
			const auto preview = m_EffectPreviews.find(effect.resourceId);
			const bool selectedTrack =
				!m_EffectSelection || (m_EffectSelection->assetId == effect.resourceId &&
									   (m_EffectSelection->effectTrackId.empty() ||
										m_EffectSelection->effectTrackId == effect.effectTrackId));

			// 판단 2. V1은 표시 마스크 뒤에도 샘플 이력을 유지한다. V2에는 문서
			// Solo 투영 경로가 없어 전체 재생을 다시 할 때까지 정리한다.
			if (m_EffectSelection && effect.resourceKind != "V1_EFFECT")
			{
				continue;
			}

			if (preview != m_EffectPreviews.end() && !preview->second.target)
			{
				continue;
			}

			// 여러 배우의 시네마틱 또는 NEXT 움직임에서 골격·배율이
			// 달라도 각 이펙트는 자신에게 선언된 슬롯을 사용한다.
			const auto* binding = Find_ObjectBinding(*motion, effect.slotId);

			if (!binding)
			{
				m_Status = "World Object effect slot has no object binding: " + effect.slotId;
				return false;
			}

			const auto* resource = m_Document.Find_ObjectResource(binding->targetId);

			// 판단 3. resource의 멤버 objectId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!resource)
			{
				m_Status = "World Object effect resource is unavailable: " + binding->targetId;
				return false;
			}

			const auto snapshot = m_EffectSnapshots.find(effect.resourceKind + ":" + effect.resourceId);

			if (effect.resourceKind != "V1_EFFECT" && snapshot == m_EffectSnapshots.end())
			{
				m_Status = "World Object effect was not prepared: " + effect.resourceId;
				return false;
			}

			const f32_t trigger = static_cast<f32_t>(sequence->EffectStartMs(effect));

			for (uint32_t emitter = 0; emitter < sequence->objectMotion.EmissionCount(); ++emitter)
			{
				const f32_t birth = static_cast<f32_t>(sequence->objectMotion.EmissionDelayMs(emitter)) + trigger;

				if (localMs < birth)
				{
					continue;
				}

				const bool loop = motion->motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP;
				const uint64_t last = loop ? static_cast<uint64_t>(std::floor((localMs - birth) / period)) : 0u;
				const uint64_t first =
					loop ? static_cast<uint64_t>(
							   (std::max)(0.0, std::floor((localMs - birth - effect.durationMs) / period) + 1.0))
						 : 0u;

				if (last < first)
				{
					continue;
				}

				if (last - first > 1024u)
				{
					m_Status = "World Object Effect overlap exceeds 1024 occurrences; increase Motion Lifetime.";
					return false;
				}

				for (uint64_t epoch = first; epoch <= last; ++epoch)
				{
					const f32_t eventLocal = birth + static_cast<f32_t>(epoch) * period;
					const f32_t ageMs = localMs - eventLocal;
					const f32_t birthMs = start + (eventLocal - trigger) / rate;

					if (ageMs < 0.f || ageMs >= effect.durationMs || birthMs >= cutoffMs)
					{
						continue;
					}

					for (const auto& anchor : anchors)
					{
						auto key = firstId + ":" + motion->instanceId + ":" + std::to_string(firstStartMs) + ":" +
								   effect.effectTrackId + ":" + std::to_string(epoch) + ":" + std::to_string(emitter) +
								   ":" + std::to_string(anchor.entityId);
						PLAYER_ANCHOR emissionAnchor;
						const f32_t emissionStartMs = start + static_cast<f32_t>(epoch) * period / rate;
						const auto emissionKey =
							motion->instanceId + ":" + std::to_string(emissionStartMs) + ":" + std::to_string(emitter);

						if (!Get_EmissionAnchor(active, targets, emissionKey, birthMs, anchor, emissionAnchor))
						{
							return false;
						}

						const auto prepared = m_ObjectModels.find(resource->objectId);

						// 판단 4. m_ObjectModels의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
						if (prepared == m_ObjectModels.end())
						{
							m_Status = "World Object Effect model was not prepared: " + resource->objectId;
							return false;
						}

						const bool v1 = effect.resourceKind == "V1_EFFECT";
						const auto document = !v1 ? nullptr
											  : preview != m_EffectPreviews.end()
												  ? preview->second.document
												  : CEffectCatalog::Find_Loaded(effect.resourceId);

						if (v1 && !document)
						{
							m_Status = "World Object V1 Effect document was not prepared: " + effect.resourceId;
							return false;
						}

						// 판단 5. 모든 저작 행을 삭제해도 아무것도 재생하지 않는 정상 카탈로그
						// 원본이다. 반복·길이 맞춤 검사 전에 건너뛴다. 저장 후 원본을 교체했을
						// 때 키가 빠지면 기존 활성 occurrence도 정리된다.
						if (v1 && !document->bSourceContract && document->Elements.empty() &&
							document->ModelCues.empty() && document->OwnerControls.empty() &&
							document->RuntimeExtensions.Is_Empty())
						{
							continue;
						}

						const float* previewSeconds =
							preview == m_EffectPreviews.end() ? nullptr : &preview->second.durationSeconds;
						float effectTimeScale = 1.f;

						if (effect.fitEffectToDuration)
						{
							float sourceDuration = 0.f;

							// 판단 6. Read_EffectDuration도 sourceDuration를 사용하므로 먼저 Read_EffectDuration의 결과를 확인한다. 이 경우에는 false를
							// 반환한다.
							if (!Read_EffectDuration(effect.resourceId, previewSeconds, sourceDuration) ||
								!CWorldSequenceDocument::Try_EffectTimeScale(effect, sourceDuration, effectTimeScale))
							{
								m_Status =
									"World Object Effect fit needs a finite prepared V1 duration: " + effect.resourceId;
								return false;
							}
						}

						double sourceCycleMs = 0.0;
						uint64_t firstSourceCycle = 0u, lastSourceCycle = 0u;
						bool nativeInfiniteLoop = false;

						if (effect.loopEffectToDuration)
						{
							for (const auto& element : document->Elements)
							{
								if (element.SourceRecipe.bEnabled && element.SourceRecipe.iEmitterLoopCount == 0u)
								{
									nativeInfiniteLoop = true;
									break;
								}
							}

							if (!nativeInfiniteLoop)
							{
								float sourceDuration = 0.f;

								// 판단 7. sourceDuration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
								if (!Read_EffectDuration(effect.resourceId, previewSeconds, sourceDuration) ||
									!std::isfinite(sourceDuration) || sourceDuration <= 0.f)
								{
									m_Status = "World Object Effect loop needs a finite prepared V1 duration: " +
											   effect.resourceId;
									return false;
								}

								// 준비된 총길이에는 파티클·잔상 잔여 시간이 포함된다. 방출은
								// 저작된 종료 시각에서 반복하되 살아 있는 이전 주기는 유지한다.
								double emissionSeconds = 0.0;

								for (const auto& element : document->Elements)
								{
									if (!element.bVisible)
									{
										continue;
									}

									const auto& recipe = element.SourceRecipe;
									const auto& timing = element.Detail.Timing;
									const double duration = recipe.bEnabled && recipe.fEmitterDurationSeconds > 0.f
																? static_cast<double>(recipe.fEmitterDurationSeconds) *
																	  recipe.iEmitterLoopCount
																: timing.fLifeTimeSeconds;

									emissionSeconds =
										(std::max)(emissionSeconds,
												   timing.fStartDelaySeconds +
													   (recipe.bEnabled ? recipe.fEmitterDelaySeconds : 0.f) +
													   duration);
								}

								for (const auto& cue : document->ModelCues)
								{
									if (cue.bVisible)
									{
										emissionSeconds = (std::max)(emissionSeconds,
																	 static_cast<double>(cue.fStartDelaySeconds) +
																		 cue.fDurationSeconds);
									}
								}

								if (!std::isfinite(emissionSeconds) || emissionSeconds <= 0.0)
								{
									m_Status =
										"World Object Effect loop has no finite emission window: " + effect.resourceId;
									return false;
								}

								sourceCycleMs =
									(std::min)(emissionSeconds, static_cast<double>(sourceDuration)) * 1000.0;

								const double lastSourceEpoch = std::floor(ageMs / sourceCycleMs);
								const double firstSourceEpoch =
									(std::max)(0.0,
											   std::floor((ageMs - sourceDuration * 1000.0) / sourceCycleMs) + 1.0);

								if (!std::isfinite(lastSourceEpoch) ||
									lastSourceEpoch >= static_cast<double>((numeric_limits<uint64_t>::max)()) ||
									lastSourceEpoch - firstSourceEpoch >= 1024.0)
								{
									m_Status = "World Object Effect source tails exceed the bounded occurrence range.";
									return false;
								}

								firstSourceCycle = static_cast<uint64_t>(firstSourceEpoch);
								lastSourceCycle = static_cast<uint64_t>(lastSourceEpoch);
							}
						}

						const auto occurrenceKey = key;

						for (uint64_t sourceCycle = firstSourceCycle; sourceCycle <= lastSourceCycle; ++sourceCycle)
						{
							const float sourceCycleStartMs = static_cast<float>(sourceCycle * sourceCycleMs);
							key = occurrenceKey;

							if (sourceCycleMs > 0.0)
							{
								key += ":source-cycle:" + std::to_string(sourceCycle);
							}

							wanted.insert(key);

							auto found = ranges::find(active.effects, key, &ACTIVE_INSTANCE::EFFECT_INSTANCE::key);
							const float sourceSeconds =
								(std::max)(0.f, ageMs - sourceCycleStartMs) * .001f * effectTimeScale;
							ACTIVE_INSTANCE placementState;
							placementState.positionOffset = active.positionOffset;
							placementState.placement = active.placement;

							// PresentationService에 넘긴 제공자는 이 스택 프레임 이후에도
							// 살아 있다. 입력은 자체 값 또는 준비된 불변 모델·문서 핸들로 보관한다.
							const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER provider{
								std::make_shared<EFFECT_TRANSFORM_PROVIDER>(
									placementState,
									*motion,
									*sequence,
									*resource,
									effect,
									emissionAnchor,
									emitter,
									trigger,
									effectTimeScale,
									sourceCycleStartMs,
									prepared->second.model,
									document,
									v1)};
							EFFECT_FIXED_STEP_TRANSFORM_SAMPLE frame;

							if (!provider.Sample_Transform(sourceSeconds, frame, m_Status))
							{
								return false;
							}

							// 생성 시점과 이력의 원본 변환을 보존한다. WORLD
							// 파티클에는 전체 프레임을 평가한 뒤 현재 표현 변환을 적용한다.
							optional<float4x4_t> presentationPost;
							const float currentSourceMs =
								(std::min)(trigger + ageMs, static_cast<float>(sequence->durationMs));

							if (!targets.Sample_EffectPostTransform(
									motion->instanceId,
									currentSourceMs,
									presentationPost,
									m_Status))
							{
								return false;
							}

							// 판단 8. V2는 기존 미터 크기 변환을 끝낸 뒤 현재 피벗을 소비한다.
							if (!v1 && presentationPost)
							{
								XMStoreFloat4x4(
									&frame.RootWorld,
									XMLoadFloat4x4(&frame.RootWorld) * XMLoadFloat4x4(&*presentationPost));
							}

							if (found == active.effects.end())
							{
								size_t total = active.effects.size();

								for (const auto& value : m_Active)
								{
									if (&value != &active)
									{
										total += value.effects.size();
									}
								}

								if (total >= 1024u)
								{
									m_Status = "World Object Effect occurrence budget reached (1024).";
									return false;
								}

								if (v1)
								{
									EFFECT_LEVEL_PLACEMENT_SPAWN_DESC spawn;
									spawn.iLevelIndex = targets.levelIndex;
									// 핸들은 현재 프로세스에서만 대상을 식별한다. 포인터는 직렬화하지 않는다.
									spawn.strPlacementId =
										"world-object:" + std::to_string(reinterpret_cast<uintptr_t>(this)) + ":" + key;
									spawn.strEffectAssetId = effect.resourceId;
									spawn.RootWorld = frame.RootWorld;
									spawn.fInitialSampleTimeSeconds = sourceSeconds;
									// 유한한 원본은 준비된 문서를 보관하고 위에서 반복 처리한다. 원본
									// EmitterLoops=0은 공통의 제한된 방출 규칙을 사용한다.
									spawn.fSourceLoopEndSeconds = nativeInfiniteLoop ? effect.durationMs * .001f : 0.f;
									spawn.bExternallySampled = true;
									spawn.bExternalModelCueAnchors = !document->ModelCues.empty();
									spawn.pAuthoringPreview =
										m_EffectSelection && selectedTrack  ? m_EffectSelection->target
										: preview != m_EffectPreviews.end() ? preview->second.target
																			: nullptr;
									EFFECT_WORLD_ROOT_HANDLE handle;

									if (!CEffectPresentationService::Spawn_LevelPlacement(spawn, handle, m_Status))
									{
										return false;
									}

									/* 일반 런타임은 CMainApp에서 오브젝트 관리자 갱신이 끝날 때까지
                                           새 요청을 대기시킨다. MapTool은 그 뒤에 현재 프레임을
                                           탐색하므로 지금은 편집기가 소유한 이 월드 루트만 적용한다. */
									if (targets.bCommitWorldRootEffectsAfterSpawn)
									{
										CEffectPresentationService::Commit_PendingWorldRootSpawns({handle});
									}

									active.effects.push_back({key, 0u, handle.iValue, document});
									active.effects.back().effectTrackId = effect.effectTrackId;
								}
								else
								{
									EFFECT_V2_GROUP_PLAYBACK_DESC playback;
									playback.PivotWorld = frame.RootWorld;
									playback.bExternalClock = true;
									playback.bProductOwned = true;
									// Sample_Group에는 저작 단위인 초를 넘긴다. Motion 속도는 이미 반영됐다.
									playback.fDurationSeconds = -1.f;

									const uint32_t handle = effect.resourceKind == "GROUP"
																? CEffectV2Runtime::Play_Group(
																	  *snapshot->second->Find_Group(effect.resourceId),
																	  snapshot->second,
																	  playback,
																	  targets.device,
																	  targets.context)
																: CEffectV2Runtime::Play_Leaf(
																	  effect.resourceId,
																	  snapshot->second,
																	  playback,
																	  targets.device,
																	  targets.context);

									if (!handle)
									{
										m_Status = "World Object effect play failed: " + effect.resourceId + " / " +
												   CEffectV2Runtime::Last_Error();
										return false;
									}

									active.effects.push_back({key, handle});
								}

								found = active.effects.end() - 1;
							}

							if (v1)
							{
								(void)CEffectPresentationService::Set_WorldRootInspectionVisible(
									{found->v1Handle},
									selectedTrack);

								const bool placementEdited =
									found->sampledPlacement != active.placement ||
									found->sampledPositionOffset.x != active.positionOffset.x ||
									found->sampledPositionOffset.y != active.positionOffset.y ||
									found->sampledPositionOffset.z != active.positionOffset.z;

								if (!CEffectPresentationService::Update_WorldRoot({found->v1Handle}, frame.RootWorld) ||
									!CEffectPresentationService::Seek_WorldRoot(
										{found->v1Handle},
										sourceSeconds,
										provider,
										placementEdited,
										0.f,
										nullptr,
										nullptr,
										presentationPost ? &*presentationPost : nullptr) ||
									(exactEffectSample &&
									 FAILED(
										 CEffectPresentationService::Commit_WorldRootCaptureSample({found->v1Handle}))))
								{
									m_Status = "World Object V1 effect sample failed: " + effect.resourceId + " / " +
											   CEffectPresentationService::Get_Status();
									return false;
								}

								found->sampledPlacement = active.placement;
								found->sampledPositionOffset = active.positionOffset;
							}
							else
							{
								CEffectV2Runtime::Set_GroupPivot(found->handle, frame.RootWorld);

								if (!CEffectV2Runtime::Sample_Group(
										found->handle,
										ageMs * .001f,
										true,
										targets.device,
										targets.context))
								{
									m_Status = "World Object effect sample failed: " + effect.resourceId + " / " +
											   CEffectV2Runtime::Last_Error();
									return false;
								}
							}
						}
					}
				}
			}
		}

		if (motion->motionEnd != WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			break;
		}

		start += period / rate;
		motion = m_Document.Find_Instance(motion->nextMotionId);
	}

	return true;
}

void CWorldSequencePlayer::Apply_Sounds(ACTIVE_INSTANCE& active)
{
	if (m_SoundAudience && !m_SoundAudience(active.instanceId))
	{
		for (const auto& sound : active.sounds)
		{
			CGameInstance::Get().Stop_SoundCue(sound.handle);
		}

		active.sounds.clear();
		active.seekSounds = false;
		return;
	}

	if (active.soundPlaybackFinished && !active.seekSounds)
	{
		return;
	}

	active.soundPlaybackFinished = false;
	unordered_set<string> wanted;
	auto& audio = CGameInstance::Get();

	const f32_t soundElapsedMs = m_SourceToSoundTime ? m_ExternalSoundElapsedMs : active.elapsedMs;

	const f32_t end = active.durationMs ? static_cast<f32_t>(active.durationMs) : (numeric_limits<f32_t>::max)();
	const bool changed = !active.motionInstanceId.empty() && active.elapsedMs >= active.motionStartMs;

	Sample_SoundChain(
		active,
		wanted,
		soundElapsedMs,
		active.instanceId,
		0.f,
		changed ? (std::min)(end, active.motionStartMs) : end);

	if (changed)
	{
		Sample_SoundChain(active, wanted, soundElapsedMs, active.motionInstanceId, active.motionStartMs, end);
	}

	// 판단 1. active.sounds에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 at에 이어 받는다.
	for (auto at = active.sounds.begin(); at != active.sounds.end();)
	{
		if (wanted.contains(at->key))
		{
			++at;
			continue;
		}

		audio.Stop_SoundCue(at->handle);
		at = active.sounds.erase(at);
	}

	active.seekSounds = false;
}

// 현재 재생 시각을 기준으로 반복 회차별 소리의 시작 위치를 구하고 살아 있는 핸들을 기록한다.
// 시퀀스의 회차별 시작 시각을 재생기에 연결한 외부 시계로 환산한다.
f32_t CWorldSequencePlayer::Get_SoundBirthTime(
	f32_t start, uint32_t rowStart, uint64_t epoch, f32_t period, f32_t rate) const
{
	const f32_t birthMs = start + (rowStart + static_cast<f32_t>(epoch) * period) / rate;

	return m_SourceToSoundTime ? m_SourceToSoundTime(birthMs) : birthMs;
}

void CWorldSequencePlayer::Sample_SoundChain(
	ACTIVE_INSTANCE& active,
	unordered_set<string>& wanted,
	f32_t soundElapsedMs,
	const string& firstId,
	f32_t firstStartMs,
	f32_t cutoffMs)
{
	auto& audio = CGameInstance::Get();

	const auto* motion = m_Document.Find_Instance(firstId);
	f32_t start = firstStartMs;

	for (uint32_t depth = 0u; motion && depth <= 32u; ++depth)
	{
		const auto* sequence = m_Document.Find_Template(motion->templateId);

		// 판단 1. sequence의 멤버 soundTracks에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!sequence)
		{
			break;
		}

		const f32_t rate = motion->playbackSpeed * active.playbackSpeed;

		// 판단 2. rate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(rate) || rate <= 0.f)
		{
			break;
		}

		start += motion->startDelayMs;

		const f32_t localMs = (active.elapsedMs - start) * rate;

		if (localMs < 0.f || start >= cutoffMs)
		{
			break;
		}

		const f32_t period = static_cast<f32_t>(motion->CycleSpanMs(*sequence));
		const bool loop = motion->motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP;

		for (const auto& row : sequence->soundTracks)
		{
			if (row.loopToDuration && (active.elapsedMs >= cutoffMs || (!loop && localMs >= period)))
			{
				continue;
			}

			if (localMs < row.startMs)
			{
				continue;
			}

			const uint64_t last = loop ? static_cast<uint64_t>(std::floor((localMs - row.startMs) / period)) : 0u;
			uint64_t first =
				loop ? static_cast<uint64_t>(
						   (std::max)(0.0, std::floor((localMs - row.startMs - row.durationMs) / period) + 1.0))
					 : 0u;

			if (loop && m_SourceToSoundTime)
			{
				// 소리 시계에서 아직 들릴 수 있는 첫 occurrence를
				// 찾는다. 원본 시각으로 잘라내면 화면 배속 시 잔향이
				// 사라지거나 슬로모션 중 이미 끝난 음성이 남는다.
				uint64_t low = 0u, high = last + 1u;

				while (low < high)
				{
					const uint64_t middle = low + (high - low) / 2u;

					if ((soundElapsedMs - Get_SoundBirthTime(start, row.startMs, middle, period, rate)) * rate >=
						row.durationMs)
					{
						low = middle + 1u;
					}
					else
					{
						high = middle;
					}
				}

				first = low;
			}

			if (last < first || last - first > 1024u)
			{
				continue;
			}

			for (uint64_t epoch = first; epoch <= last; ++epoch)
			{
				const f32_t eventMs = row.startMs + static_cast<f32_t>(epoch) * period;
				const f32_t birthMs = start + eventMs / rate;
				const f32_t soundBirthMs = Get_SoundBirthTime(start, row.startMs, epoch, period, rate);
				const f32_t ageMs = m_SourceToSoundTime ? (soundElapsedMs - soundBirthMs) * rate : localMs - eventMs;

				if (!std::isfinite(ageMs) || ageMs < 0.f || ageMs >= row.durationMs || birthMs >= cutoffMs)
				{
					continue;
				}

				const auto key = firstId + ":" + motion->instanceId + ":" + std::to_string(firstStartMs) + ":" +
								 row.soundTrackId + ":" + std::to_string(epoch);

				wanted.insert(key);

				auto found = ranges::find(active.sounds, key, &SOUND_INSTANCE::key);

				if (found != active.sounds.end() && active.seekSounds)
				{
					audio.Stop_SoundCue(found->handle);
					active.sounds.erase(found);
					found = active.sounds.end();
				}

				// 판단 3. active.sounds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 active.sounds에 결과를 추가한다.
				if (found == active.sounds.end())
				{
					const auto path = CRuntimeAssetRoot::Resolve(row.assetId);
					uint32_t mediaDurationMs = 0u;
					const bool loopReady =
						!row.loopToDuration || audio.Get_SoundDurationMs(path.wstring(), mediaDurationMs);
					const auto sampleMs = row.sourceStartMs + static_cast<uint32_t>(ageMs);
					const auto cycle = row.loopToDuration && mediaDurationMs ? sampleMs / mediaDurationMs : 0u;
					const auto offsetMs = row.loopToDuration && mediaDurationMs ? sampleMs % mediaDurationMs : sampleMs;
					const auto handle = loopReady ? audio.Play_SoundCue(
														path.wstring(),
														row.volume,
														offsetMs,
														m_bPaused,
														rate * m_ExternalSoundClockRate,
														row.loopToDuration ? 0u : row.sourceStartMs + row.durationMs)
												  : 0u;

					// 누락된 큐는 해당 항목에만 실패를 기록한다. 깨진 에셋 때문에
					// 파일 I/O가 반복되거나 나머지 장면이 무효화되지 않게 한다.
					active.sounds.push_back(
						{key,
						 handle,
						 soundBirthMs + row.durationMs / rate,
						 mediaDurationMs,
						 cycle,
						 row.loopToDuration});

					if (!handle)
					{
						m_Status = "World sequence sound unavailable: " + row.assetId;
					}
				}
				else
				{
					const auto sampleMs = row.sourceStartMs + static_cast<uint32_t>(ageMs);

					if (row.loopToDuration && found->mediaDurationMs &&
						sampleMs / found->mediaDurationMs != found->mediaCycle)
					{
						// 이전 주기를 멈춘 뒤 현재 주기를 시작한다. 시계를 주기
						// 길이로 나눈 나머지를 사용해 프레임 건너뜀·탐색·속도
						// 변경에도 오차가 누적되거나 루프 음성이 겹치지 않게 한다.
						audio.Stop_SoundCue(found->handle);
						found->mediaCycle = sampleMs / found->mediaDurationMs;

						const auto path = CRuntimeAssetRoot::Resolve(row.assetId);
						found->handle = audio.Play_SoundCue(
							path.wstring(),
							row.volume,
							sampleMs % found->mediaDurationMs,
							m_bPaused,
							rate * m_ExternalSoundClockRate);
					}
					else
					{
						audio.Set_SoundCuePlaybackRate(found->handle, rate * m_ExternalSoundClockRate);

						if (m_HasExternalSoundClock && found->handle)
						{
							const auto offsetMs = row.loopToDuration && found->mediaDurationMs
													  ? sampleMs % found->mediaDurationMs
													  : sampleMs;

							if (!audio.Synchronize_SoundCue(found->handle, offsetMs))
							{
								// 긴 렌더·로드 지연이 생기면 무비 시계가 아직 이 소리
								// 구간에 있어도 실제 믹서 채널은 먼저 끝날 수 있다.
								audio.Stop_SoundCue(found->handle);

								const auto path = CRuntimeAssetRoot::Resolve(row.assetId);
								found->handle = audio.Play_SoundCue(
									path.wstring(),
									row.volume,
									offsetMs,
									m_bPaused,
									rate * m_ExternalSoundClockRate,
									row.loopToDuration ? 0u : row.sourceStartMs + row.durationMs);
							}
						}
					}
				}
			}
		}

		if (motion->motionEnd != WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			break;
		}

		start += period / rate;
		motion = m_Document.Find_Instance(motion->nextMotionId);
	}
}

void CWorldSequencePlayer::Retire_Sounds(ACTIVE_INSTANCE& active)
{
	// 화면 연출이 자연스럽게 끝난 뒤에는 재생이 남은 핸들만 유지한다.
	// 카메라·배우·제어 시계의 저작 길이는 보존하며 명시적 Stop이 정리를 담당한다.
	const f32_t elapsedMs = m_SourceToSoundTime ? m_ExternalSoundElapsedMs : active.elapsedMs;

	// 판단 1. m_RetiredSounds에 넣을 값은 active.sounds의 각 항목에서 가져온다.
	for (const auto& sound : active.sounds)
	{
		if (!sound.loopToDuration && sound.handle && sound.endElapsedMs > elapsedMs)
		{
			m_RetiredSounds.push_back({active.instanceId, sound.handle, sound.endElapsedMs - elapsedMs});
		}
		else
		{
			CGameInstance::Get().Stop_SoundCue(sound.handle);
		}
	}

	active.sounds.clear();
}

// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Seek_ActiveInstance (ownerId에 active.instanceId 전달)
// CGameInstance::Get().Stop_SoundCue에 해당 음향 재생을 중지한다.
void CWorldSequencePlayer::Stop_RetiredSounds(const string& ownerId)
{
	// 판단 1. m_RetiredSounds에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 at에 이어 받는다.
	for (auto at = m_RetiredSounds.begin(); at != m_RetiredSounds.end();)
	{
		// 판단 1-1. 이번 순회의 ID 기준은 ownerId이다. at->ownerId 값이 다르면 이 항목을 건너뛴다.
		if (!ownerId.empty() && at->ownerId != ownerId)
		{
			++at;
			continue;
		}

		CGameInstance::Get().Stop_SoundCue(at->handle);
		at = m_RetiredSounds.erase(at);
	}
}

// 시퀀스에서 재생한 소리·이펙트·모델 교체·방출 앵커를 해제하고 오브젝트를 재사용 가능한 경우 풀에 돌리거나 레이어에서 제거한다.
void CWorldSequencePlayer::Release_Objects(ACTIVE_INSTANCE& active)
{
	for (const auto& sound : active.sounds)
	{
		CGameInstance::Get().Stop_SoundCue(sound.handle);
	}

	active.sounds.clear();
	active.objectColliderSamples.clear();

	for (const auto& effect : active.effects)
	{
		if (effect.handle)
		{
			CEffectV2Runtime::Stop_Group(effect.handle);
		}

		if (effect.v1Handle)
		{
			CEffectPresentationService::Stop_WorldRoot({effect.v1Handle});
		}
	}

	active.effects.clear();
	active.emissionAnchors.clear();

	// 판단 1. pool->idle에 넣을 값은 active.objects의 각 항목에서 가져온다.
	for (auto& entry : active.objects)
	{
		entry.weaponReplacement.reset();
		entry.hatReplacement.reset();
		entry.npcPreviewSuppression.reset();

		if (entry.object)
		{
			entry.object->Hide();
			auto& pool = entry.preparationPool;

			if (pool && pool->acceptsReturns && pool->levelIndex == entry.levelIndex &&
				pool->idle.size() < pool->capacity)
			{
				if (entry.object->Reset_ForReuse())
				{
					pool->idle.push_back(std::move(entry.object));
					continue;
				}

				--pool->capacity;
				m_Status = "World Object prepared clone could not return to its pool: " +
						   (entry.object->Get_RenderStatus().empty() ? entry.slotId : entry.object->Get_RenderStatus());
			}

			CGameInstance::Get().Remove_GameObject_from_Layer(
				entry.levelIndex,
				CWorldSequenceObject::LAYER_TAG,
				entry.object);
		}
	}

	active.objects.clear();
}

void CWorldSequencePlayer::Clear_PreparedObjects()
{
	// revision이 같더라도 문서를 교체할 때마다 이전 준비 완료 기록을 무효화한다.
	m_PreparedPlaybackSubsets.clear();

	// 판단 1. m_PreparedObjectPools에는 개별 적용 대상이 들어 있다. pool->acceptsReturns 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (auto& [id, pool] : m_PreparedObjectPools)
	{
		// 빌린 복제본은 반환 토큰을 계속 보관한다. 소유자가 초기화된
		// 뒤 반환되면 폐기된 풀로 돌아가지 않고 스스로 정리한다.
		pool->acceptsReturns = false;

		for (auto& object : pool->idle)
		{
			object->Hide();
			CGameInstance::Get().Remove_GameObject_from_Layer(
				pool->levelIndex,
				CWorldSequenceObject::LAYER_TAG,
				object);
		}

		pool->idle.clear();
	}

	m_PreparedObjectPools.clear();
}

// 호출 위치 · CWorldSequencePlayer::Prewarm_ObjectInstances
bool_t CWorldSequencePlayer::Prewarm_ObjectInstancesInternal(
	const string& instanceId,
	const uint32_t copies,
	const TARGET_SET& targets,
	const uint32_t maximumNewCopies,
	bool_t& ready)
{
	ready = false;

	const auto* instance = m_Document.Find_Instance(instanceId);
	const auto* sequence = instance ? m_Document.Find_Template(instance->templateId) : nullptr;

	// 판단 1. instance의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!instance || !sequence || !instance->enabled || instance->anchorKind != "WORLD" ||
		instance->bindings.size() != 1u ||
		instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
		sequence->objectMotion.EmissionCount() == 0u || sequence->objectMotion.EmissionCount() > 128u || copies == 0u ||
		copies > 128u || (targets.objectPreparationOwner && targets.objectPreparationOwner != this))
	{
		m_Status =
			"World Object prewarm requires its owner, one enabled WORLD object binding, 1..128 emissions and copies: " +
			instanceId;
		return false;
	}

	if (!Prepare_InstanceResources(instanceId, targets))
	{
		return false;
	}

	const auto& objectId = instance->bindings.front().targetId;
	const auto model = m_ObjectModels.find(objectId);

	// 판단 2. m_ObjectModels의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (model == m_ObjectModels.end())
	{
		m_Status = "World Object prewarm model is unavailable: " + objectId;
		return false;
	}

	const auto found = m_PreparedObjectPools.find(objectId);
	auto pool = found == m_PreparedObjectPools.end() ? std::make_shared<PREPARED_OBJECT_POOL>() : found->second;

	if (found != m_PreparedObjectPools.end() && (!pool->acceptsReturns || pool->levelIndex != targets.levelIndex))
	{
		m_Status = "World Object prewarm belongs to another level; reload its owner: " + objectId;
		return false;
	}

	if (pool->capacity >= copies)
	{
		ready = true;
		m_Status = "World Object clones already prepared: " + objectId + " / " + std::to_string(pool->capacity);
		return true;
	}

	size_t total = copies - pool->capacity;

	for (const auto& [id, prepared] : m_PreparedObjectPools)
	{
		total += prepared->capacity;
	}

	if (total > 1024u)
	{
		m_Status = "World Object prepared clone budget reached (1024).";
		return false;
	}

	const uint32_t nextCapacity = pool->capacity + (std::min)(copies - pool->capacity, maximumNewCopies);
	pool->idle.reserve(copies);
	vector<shared_ptr<CWorldSequenceObject>> staged;
	staged.reserve(nextCapacity - pool->capacity);

	try
	{
		for (uint32_t index = pool->capacity; index < nextCapacity; ++index)
		{
			CWorldSequenceObject::DESC desc;
			desc.levelIndex = targets.levelIndex;
			desc.modelPrototype = model->second.model;
			desc.diffuseTexture = model->second.diffuse;
			Fill_PresentationParts(model->second.presentationBossArchetypeId, desc);
			shared_ptr<CGameObject> created;
			const HRESULT result = CGameInstance::Get().Add_GameObject_to_Layer(
				targets.levelIndex,
				CWorldSequenceObject::PROTOTYPE_TAG,
				targets.levelIndex,
				CWorldSequenceObject::LAYER_TAG,
				&desc,
				&created);

			auto object = dynamic_pointer_cast<CWorldSequenceObject>(created);

			if (FAILED(result) || !object)
			{
				if (created)
				{
					CGameInstance::Get().Remove_GameObject_from_Layer(
						targets.levelIndex,
						CWorldSequenceObject::LAYER_TAG,
						created);
				}

				Rollback_StagedObjects(staged, targets.levelIndex);
				m_Status = "World Object prewarm clone/shader creation failed: " + objectId + " / copy " +
						   std::to_string(index + 1u) + " / HRESULT " + std::to_string(static_cast<int32_t>(result));
				return false;
			}

			object->Hide();
			staged.push_back(std::move(object));
		}

		// 판단 3. 복제본 적용 전에 소유자 항목부터 확보한다. 삽입에 실패하면
		// 이번 단계에서 준비한 레이어 오브젝트만 제거하고 기존 풀을 보존한다.
		if (found == m_PreparedObjectPools.end())
		{
			m_PreparedObjectPools.emplace(objectId, pool);
		}
	}
	catch (...)
	{
		Rollback_StagedObjects(staged, targets.levelIndex);
		throw;
	}

	pool->idle.insert(pool->idle.end(), staged.begin(), staged.end());
	pool->levelIndex = targets.levelIndex;
	pool->capacity = nextCapacity;
	ready = pool->capacity >= copies;
	m_Status = ready ? "World Object hidden clones prepared: " + objectId + " / " + std::to_string(copies)
					 : "World Object hidden clones preparing: " + objectId + " / " + std::to_string(pool->capacity) +
						   "/" + std::to_string(copies);

	return true;
}

// modelAssetId, modelPreScale, animated, diffuseTextureAssetId 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t CWorldSequencePlayer::Same_ObjectModelInputs(
	const WORLD_SEQUENCE_OBJECT_RESOURCE& left, const WORLD_SEQUENCE_OBJECT_RESOURCE& right)
{
	return left.modelAssetId == right.modelAssetId && left.modelPreScale == right.modelPreScale &&
		   left.animated == right.animated && left.diffuseTextureAssetId == right.diffuseTextureAssetId &&
		   left.materialSourceModelAssetId == right.materialSourceModelAssetId &&
		   left.animationSetAssetId == right.animationSetAssetId &&
		   left.presentationBossArchetypeId == right.presentationBossArchetypeId &&
		   left.materialProfile == right.materialProfile && left.mapMaterialBindings == right.mapMaterialBindings;
}

bool_t CWorldSequencePlayer::Admit_PresentationBossModel(
	const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const TARGET_SET& targets, OBJECT_MODEL& out)
{
	/* 제품 보스 준비 결과를 재사용해 몸체를 다시 디코딩하지 않는다.
       레벨이 AnimSet을 붙인 몸체와 갑옷·무기를 소유한다. */
	const string& archetypeId = resource.presentationBossArchetypeId;
	const BOSS_ACTOR_ENTRY* actor = CActorCatalog::Find_Boss(archetypeId);

	// 판단 1. actor의 멤버 bodyModel에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!actor)
	{
		m_Status = "World Object presentation boss is not in the boss catalog: " + archetypeId;
		return false;
	}

	if (actor->bodyModel != resource.modelAssetId || actor->animationSetId != resource.animationSetAssetId ||
		actor->bodyModelPreScale != resource.modelPreScale)
	{
		m_Status = "World Object body fields must match presentation boss " + archetypeId + ": " + resource.objectId;
		return false;
	}

	const wstring_t bodyTag = CLoading_BossValtan::Get_BodyModelPrototypeTag(archetypeId);

	if (bodyTag.empty())
	{
		m_Status = "World Object presentation boss has no product assembly: " + archetypeId;
		return false;
	}

	if (FAILED(
			CLoading_BossValtan::Ensure_Prototypes(targets.device, targets.context, targets.levelIndex, archetypeId)))
	{
		m_Status = "World Object presentation boss admission failed: " + archetypeId;
		return false;
	}

	out.model = dynamic_pointer_cast<CModel>(CGameInstance::Get().Clone_Prototype(targets.levelIndex, bodyTag));

	// 판단 2. out.model의 멤버 Has_Bone에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!out.model || !out.model->Get_NumMeshes() || !out.model->Has_Animations())
	{
		m_Status = "World Object presentation boss body is unavailable: " + Narrow_PrototypeTag(bodyTag);
		return false;
	}

	CWorldSequenceObject::DESC parts;

	Fill_PresentationParts(archetypeId, parts);

	for (const auto& part : parts.presentationParts)
	{
		if (!CGameInstance::Get().Clone_Prototype(targets.levelIndex, part.modelPrototypeTag))
		{
			m_Status =
				"World Object presentation boss part is unavailable: " + Narrow_PrototypeTag(part.modelPrototypeTag);
			return false;
		}

		if (!part.socketBone.empty() && !out.model->Has_Bone(part.socketBone.c_str()))
		{
			m_Status = "World Object presentation boss socket bone is unavailable: " + part.socketBone;
			return false;
		}
	}

	out.presentationBossArchetypeId = archetypeId;
	out.deviceIdentity = targets.device.Get();
	out.contextIdentity = targets.context.Get();
	out.catalogIdentity = targets.pCatalog;

	return true;
}

bool CWorldSequencePlayer::Matches_PreparedModel(
	const string& objectId,
	const OBJECT_MODEL& model,
	const WORLD_SEQUENCE_OBJECT_RESOURCE& resource,
	const TARGET_SET& targets) const
{
	const auto* prepared = m_Document.Find_ObjectResource(objectId);

	return prepared && Same_ObjectModelInputs(*prepared, resource) && model.model &&
		   model.deviceIdentity == targets.device.Get() && model.contextIdentity == targets.context.Get() &&
		   model.catalogIdentity == targets.pCatalog;
}
// 호출 위치 · CWorldSequencePlayer::Prepare_ObjectResources
const CWorldSequencePlayer::OBJECT_MODEL* CWorldSequencePlayer::Find_PreparedObjectModel(
	const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const TARGET_SET& targets) const
{
	// 기존 오브젝트 복제본 풀이 사용하던 정확한 프로토타입 식별자를 유지한다.
	const auto exact = m_ObjectModels.find(resource.objectId);

	if (exact != m_ObjectModels.end() && Matches_PreparedModel(exact->first, exact->second, resource, targets))
	{
		return &exact->second;
	}

	// 판단 1. m_ObjectModels의 항목이 조건을 만족하면 &entry.second을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& entry : m_ObjectModels)
	{
		if (Matches_PreparedModel(entry.first, entry.second, resource, targets))
		{
			return &entry.second;
		}
	}

	return nullptr;
}

// 호출 위치 · CWorldSequencePlayer::Prepare_ObjectResources
// resource, targets를 owner->Find_PreparedObjectModel에 넘긴다.
const CWorldSequencePlayer::OBJECT_MODEL* CWorldSequencePlayer::Find_SharedObjectModel(
	const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const TARGET_SET& targets) const
{
	const auto* owner = targets.objectPreparationOwner;

	// 판단 1. owner의 멤버 Find_PreparedObjectModel에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!owner || owner->m_Document.Get_AreaId() != m_Document.Get_AreaId() ||
		owner->m_Document.Get_Revision() != m_Document.Get_Revision())
	{
		return nullptr;
	}

	return owner->Find_PreparedObjectModel(resource, targets);
}

void CWorldSequencePlayer::Remember_SharedObjectModel(
	const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const OBJECT_MODEL& model, const TARGET_SET& targets) const
{
	auto* owner = targets.objectPreparationOwner;

	if (!owner || owner == this || owner->m_Document.Get_AreaId() != m_Document.Get_AreaId() ||
		owner->m_Document.Get_Revision() != m_Document.Get_Revision() || !model.model ||
		model.deviceIdentity != targets.device.Get() || model.contextIdentity != targets.context.Get() ||
		model.catalogIdentity != targets.pCatalog)
	{
		return;
	}

	const auto* prepared = owner->m_Document.Find_ObjectResource(resource.objectId);

	if (!prepared || !Same_ObjectModelInputs(*prepared, resource))
	{
		const auto& resources = owner->m_Document.Get_ObjectResources();
		prepared = nullptr;

		for (const auto& row : resources)
		{
			if (Same_ObjectModelInputs(row, resource))
			{
				prepared = &row;
				break;
			}
		}

		// 판단 1. prepared의 멤버 objectId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!prepared)
		{
			return;
		}
	}

	// 승인된 소유 문서가 이 항목을 보관하고 재로드 때 지운다. 화면에 보이는
	// 오브젝트마다 프로토타입에서 CModel·본·애니메이션 상태를 각각 복제한다.
	owner->m_ObjectModels.emplace(prepared->objectId, model);
}

shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> CWorldSequencePlayer::Find_PreviewTarget(
	const unordered_map<string, EFFECT_PREVIEW>& source,
	const optional<EFFECT_SELECTION>& filter,
	const ACTIVE_INSTANCE::EFFECT_INSTANCE& effect)
{
	// 판단 1. effect.sourceDocument의 멤버 strEffectAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!effect.sourceDocument)
	{
		return {};
	}

	const auto& id = effect.sourceDocument->strEffectAssetId;

	if (filter && filter->assetId == id &&
		(filter->effectTrackId.empty() || filter->effectTrackId == effect.effectTrackId))
	{
		return filter->target;
	}

	const auto found = source.find(id);

	return found == source.end() ? nullptr : found->second.target;
}
bool CWorldSequencePlayer::Commit_EffectPreviews(
	unordered_map<string, EFFECT_PREVIEW> previews, optional<EFFECT_SELECTION> selection, string& status)
{
	vector<pair<EFFECT_WORLD_ROOT_HANDLE, shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>>> replacements;
	unordered_set<uint64_t> retired;

	// 판단 1. replacements에 넣을 값은 {&m_Active, &m_Held}의 각 항목에서 가져온다.
	for (const auto* instances : {&m_Active, &m_Held})
	{
		// 판단 1-1. replacements에 넣을 값은 *instances의 각 항목에서 가져온다.
		for (const auto& active : *instances)
		{
			// 판단 1-1-1. replacements에 넣을 값은 active.effects의 각 항목에서 가져온다.
			for (const auto& effect : active.effects)
			{
				if (!effect.v1Handle || !effect.sourceDocument)
				{
					continue;
				}

				const auto draft = previews.find(effect.sourceDocument->strEffectAssetId);

				if (draft != previews.end() && !draft->second.target)
				{
					retired.insert(effect.v1Handle);
					continue;
				}

				if (Find_PreviewTarget(m_EffectPreviews, m_EffectSelection, effect) !=
					Find_PreviewTarget(previews, selection, effect))
				{
					replacements.emplace_back(
						EFFECT_WORLD_ROOT_HANDLE{effect.v1Handle},
						Find_PreviewTarget(previews, selection, effect));
				}
			}
		}
	}

	if (!CEffectPresentationService::Replace_WorldRootPreviews(replacements, status))
	{
		return false;
	}

	m_EffectPreviews = std::move(previews);
	m_EffectSelection = std::move(selection);

	for (auto* instances : {&m_Active, &m_Held})
	{
		for (auto& active : *instances)
		{
			// 교체할 대상을 모두 준비한 뒤 기존 오브젝트를 정리한다.
			// 다른 편집값이 잘못되면 이전 장면 전체를 보존한다.
			auto kept = active.effects.begin();

			for (auto entry = active.effects.begin(); entry != active.effects.end(); ++entry)
			{
				if (retired.contains(entry->v1Handle))
				{
					CEffectPresentationService::Stop_WorldRoot({entry->v1Handle});
					continue;
				}

				if (kept != entry)
				{
					*kept = std::move(*entry);
				}

				++kept;
			}

			active.effects.erase(kept, active.effects.end());

			for (auto& effect : active.effects)
			{
				if (!effect.v1Handle || !effect.sourceDocument)
				{
					continue;
				}

				const string id = effect.sourceDocument->strEffectAssetId;
				const auto found = m_EffectPreviews.find(id);
				effect.sourceDocument =
					found == m_EffectPreviews.end() ? CEffectCatalog::Find_Loaded(id) : found->second.document;

				const bool visible = !m_EffectSelection || (m_EffectSelection->assetId == id &&
															(m_EffectSelection->effectTrackId.empty() ||
															 m_EffectSelection->effectTrackId == effect.effectTrackId));

				(void)CEffectPresentationService::Set_WorldRootInspectionVisible({effect.v1Handle}, visible);
			}
		}
	}

	status = m_EffectSelection ? "Selected sequence elements staged; actor animation and source time are preserved."
							   : "Sequence Effect drafts staged; actor animation and source time are preserved.";

	return true;
}

NS_END
