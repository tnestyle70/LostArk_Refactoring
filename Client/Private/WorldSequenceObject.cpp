// 시퀀스 오브젝트의 모델·부속물을 준비하고 샘플 자세·재질을 반영해 렌더하며 재사용 상태를 정리한다.

#include "WorldSequenceObject.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "DeferredMaterialRenderUtils.h"
#include "MapAssetRenderUtils.h"
#include "GameInstance.h"
#include "Model.h"
#include "Part_Equipment.h"
#include "Shader.h"
#include "KoukuSaydonPresentationPartsService.h"
#include "SourceEquipmentMaterialPrograms.h"
#include "SourceMovieMaterialPrograms.h"

using namespace Engine;

static constexpr uint32_t SOURCE_GHOST_OPAQUE_PASS = 16u;

// 기본 메시와 머리카락, 전방 패스의 바인딩 실패를 메시 이름과 재질 프로그램까지 추적한다.
static string MaterialBindingFailure(const CModel& model, uint32_t mesh, HRESULT result)
{
	ostringstream label;
	label << "material binding (mesh " << mesh << ", HRESULT=0x" << std::hex << static_cast<uint32_t>(result)
		  << std::dec << ", material=" << model.Get_MaterialName(mesh);

	const auto* surface = model.Get_MaterialSurface(mesh);

	if (surface && surface->family == MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		label << ", sourceProgram=" << surface->sourceCharacter.program;
	}

	label << ')';

	return label.str();
}
// Render_BaseMesh와 Render_ForwardSource에서 정적 표면의 그리기 방식을 고른다.
static MAP_ASSET_RENDER_PROFILE MovieStaticProfile(const MODEL_SURFACE_PARAMETERS* surface)
{
	MAP_ASSET_RENDER_PROFILE profile;
	profile.cullMode = MAP_ASSET_CULL_MODE::TWO_SIDED;

	if (surface && surface->family == MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
		SourceMovieMaterial::Is_Forward(surface->sourceCharacter.program))
	{
		profile.renderMode = SourceMovieMaterial::Is_Additive(surface->sourceCharacter.program)
								 ? MAP_ASSET_RENDER_MODE::ADDITIVE
								 : MAP_ASSET_RENDER_MODE::TRANSLUCENT;
	}

	return profile;
}

// 정적 표면은 기본 패스와 전방 패스에 중복 제출하지 않는다.
static bool Is_MovieTranslucent(const MODEL_SURFACE_PARAMETERS* surface)
{
	return MovieStaticProfile(surface).renderMode != MAP_ASSET_RENDER_MODE::DEFERRED;
}

// 스키닝 표면 중 유령 84는 NONLIGHT의 16번 패스, 나머지 전방 표면은 BLEND가 담당한다.
static uint32_t Resolve_ForwardSourcePass(const MODEL_SURFACE_PARAMETERS* surface)
{
	// 판단 1. surface의 멤버 sourceCharacter에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!surface || surface->family != MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		return 0u;
	}

	if (SourceEquipmentMaterial::Is_Translucent(surface->sourceCharacter.program))
	{
		return 9u;
	}

	switch (surface->sourceCharacter.program)
	{
	case 6u: // Same eyelash/hair coverage as Character and Part_Equipment.
	case 7u:
	case 18u:
		return 9u;
	case 99u:
		return 9u;
	case 84u:
		return SOURCE_GHOST_OPAQUE_PASS;
	case 88u:
		return 10u;
	default:
		return 0u;
	}
}

NS_BEGIN(Client)

// device, context를 기반 클래스 CGameObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CWorldSequenceObject::CWorldSequenceObject(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
	: CGameObject(device, context)
{
}

// 직접 호출 · CWorldSequencePlayer::Apply_Objects(WorldSequencePlayer_Objects.cpp)
// localMs가 유한하지 않은 경우 false를 반환한다. world 값을 m_World에 기록한다. m_Model->Set_Animation에 index, false를 인자로 전달한다.
bool_t CWorldSequenceObject::Sample(
	const float4x4_t& world,
	const bool_t visible,
	const WORLD_SEQUENCE_ANIMATION_TRACK* animation,
	const f32_t localMs,
	const f32_t windowEndMs)
{
	for (const auto& row : world.m)
	{
		for (const float component : row)
		{
			// 판단 1. component가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(component))
			{
				return false;
			}
		}
	}

	if (!std::isfinite(localMs))
	{
		return false;
	}

	if (animation)
	{
		uint32_t index = UINT32_MAX;

		for (uint32_t i = 0; i < m_Model->Get_NumAnimations(); ++i)
		{
			if (animation->clipName == m_Model->Get_AnimationName(i))
			{
				index = i;
				break;
			}
		}

		f32_t position = 0.f, duration = 0.f;

		if (index == UINT32_MAX || !m_Model->Get_AnimationProgress(index, position, duration) || duration <= 0.f)
		{
			return false;
		}

		const f32_t ticksPerSecond = m_Model->Get_AnimationTickPerSecond(index);
		f32_t ticks = 0.f;

		// 판단 2. m_Model->Set_AnimTrackPosition도 ticks를 사용하므로 먼저 Try_SampleAnimationTicks의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!CWorldSequenceDocument::Try_SampleAnimationTicks(
				*animation,
				localMs,
				windowEndMs,
				ticksPerSecond,
				duration,
				ticks))
		{
			return false;
		}

		m_Model->Set_Animation(index, false);
		m_Model->Skip_Blend();

		if (!m_Model->Set_AnimTrackPosition(index, ticks))
		{
			return false;
		}

		m_Model->Play_Animation(0.f);
	}

	m_SampleTimeSeconds = (std::max)(0.f, localMs) * 0.001f;
	m_World = world;
	m_Visible = visible;
	Refresh_InspectionHighlight();

	if (!visible)
	{
		Hide();
	}

	// Parts follow this exact pose: the weapon reads its grip bone from the body now.
	for (const auto& part : m_Parts)
	{
		part->Update(0.f);
	}

	return true;
}

// false 값을 m_HasTranslucentMeshes에 기록한다. desc.diffuseTexture 값을 m_Diffuse에 대응시켜 기록한다.
HRESULT CWorldSequenceObject::Initialize(void* argument)
{
	if (!argument)
	{
		return E_INVALIDARG;
	}

	const auto& desc = *static_cast<const DESC*>(argument);

	// 판단 1. desc.modelPrototype의 멤버 Clone에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!desc.modelPrototype || FAILED(__super::Initialize(argument)))
	{
		return E_FAIL;
	}

	m_Model = dynamic_pointer_cast<CModel>(desc.modelPrototype->Clone(nullptr));
	m_Diffuse = desc.diffuseTexture;

	if (!m_Model || FAILED(
						__super::Add_Component(
							desc.levelIndex,
							m_Model->Is_Skinned() ? L"Prototype_Component_Shader_VtxAnimMeshBinary"
												  : L"Prototype_Component_Shader_VtxMeshBinary",
							L"Com_Shader",
							m_Shader)))
	{
		return E_FAIL;
	}

	// Split-material Movie actors often sample identical cooked channels at
	// the same time. Reuse only interpolation; each actor keeps its own bones.
	m_Model->Enable_AnimationSampleReuse();

	// A newly authored skinned resource may have no animation track yet.
	// Its cloned rest pose still needs the same combined matrices as a sampled clip.
	if (m_Model->Is_Skinned())
	{
		m_Model->Refresh_BoneCombinedMatrices();
	}

	m_HasTranslucentMeshes = false;
	m_HasOpaqueGhostMeshes = false;

	for (uint32_t mesh = 0; mesh < m_Model->Get_NumMeshes(); ++mesh)
	{
		const auto* surface = m_Model->Get_MaterialSurface(mesh);

		if (m_Model->Is_Skinned())
		{
			const uint32_t pass = Resolve_ForwardSourcePass(surface);

			m_HasOpaqueGhostMeshes |= pass == SOURCE_GHOST_OPAQUE_PASS;
			m_HasTranslucentMeshes |= pass != 0u && pass != SOURCE_GHOST_OPAQUE_PASS;
		}
		else
		{
			m_HasTranslucentMeshes |= Is_MovieTranslucent(surface);
		}
	}

	if (FAILED(
			CKoukuSaydonPresentationPartsService::Prepare_SaydonHat(m_pDevice, m_pContext, m_Model, m_SaydonHatModel)))
	{
		OutputDebugStringA("[SaydonHat] Sequence head prop unavailable; body preserved.\n");
	}

	XMStoreFloat4x4(&m_World, XMMatrixIdentity());
	m_MaterialProfileId = desc.materialProfileId;
	m_Parts.clear();

	// 판단 2. m_Parts에 넣을 값은 desc.presentationParts의 각 항목에서 가져온다.
	for (const auto& part : desc.presentationParts)
	{
		// Parts ride m_World directly: the sampled key already carries the model's facing.
		CPart_Equipment::PART_EQUIPMENT_DESC partDesc{};
		partDesc.pParentMatrix = &m_World;
		partDesc.iPrototypeLevelIndex = desc.levelIndex;
		partDesc.strModelTag = part.modelPrototypeTag;
		partDesc.strShaderTag = part.shaderPrototypeTag;
		partDesc.pSkeletonModel = m_Model;
		partDesc.pSocketBoneName = part.socketBone.empty() ? nullptr : part.socketBone.c_str();
		partDesc.strMaterialProfileId = m_MaterialProfileId;
		partDesc.pEmissiveOverride = &m_CombatPresentation;

		auto cloned = dynamic_pointer_cast<CPart_Equipment>(
			CGameInstance::Get().Clone_Prototype(desc.levelIndex, L"Prototype_GameObject_Part_Equipment", &partDesc));

		if (!cloned)
		{
			return E_FAIL;
		}

		m_Parts.push_back(std::move(cloned));
	}

	return S_OK;
}

// 호출 위치 · CClassSelectionPresentation::Initialize(ClassSelectionPresentation.cpp)
// 전달된 장치·컨텍스트로 월드 시퀀스 객체를 만들고 단독 소유권을 반환한다.
unique_ptr<CWorldSequenceObject> CWorldSequenceObject::Create(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	return unique_ptr<CWorldSequenceObject>(new CWorldSequenceObject(device, context));
}

// 월드 시퀀스 원형을 복사한 뒤 argument로 초기화한다. 초기화하지 못한 부분 객체는 노출하지 않고 nullptr를 반환한다.
// 가상 호출 경로 · CWorldSequenceObject::Clone(WorldSequenceObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
shared_ptr<CPrototype> CWorldSequenceObject::Clone(void* argument)
{
	auto object = shared_ptr<CWorldSequenceObject>(new CWorldSequenceObject(*this));

	return SUCCEEDED(object->Initialize(argument)) ? object : nullptr;
}

NS_END

// sampled 값을 인자 out에 기록한다. m_Model->Get_BoneMatrix에 bone.c_str()를 인자로 전달한다.
#ifdef _DEBUG
bool_t CWorldSequenceObject::Try_GetAttachmentWorld(const string& bone, float4x4_t& out) const
{
	// 판단 1. m_Model의 멤버 Has_Bone에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Model || !m_Visible)
	{
		return false;
	}

	matrix_t attachment = XMMatrixIdentity();

	if (!bone.empty())
	{
		if (!m_Model->Has_Bone(bone.c_str()))
		{
			return false;
		}

		// Get_BoneMatrix includes model preScale, including the pivot translation.
		// Normalize only its axes: applying import scale again shrinks the grip offset.
		attachment = m_Model->Get_BoneMatrix(bone.c_str());

		for (int axis = 0; axis < 3; ++axis)
		{
			const float length = XMVectorGetX(XMVector3LengthSq(attachment.r[axis]));

			// 판단 2. length가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(length) || length < 1e-12f)
			{
				return false;
			}

			attachment.r[axis] = XMVectorSetW(XMVector3Normalize(attachment.r[axis]), 0.f);
		}
	}

	float4x4_t sampled;

	XMStoreFloat4x4(&sampled, attachment * XMLoadFloat4x4(&m_World));

	for (const auto& row : sampled.m)
	{
		for (const float component : row)
		{
			if (!std::isfinite(component))
			{
				return false;
			}
		}
	}

	out = sampled;

	return true;
}
#endif

NS_BEGIN(Client)

// Layer.cpp의 CLayer::Update_Late가 후처리 갱신에 등록된 객체에 가상 호출한다. deltaSeconds는 이번 프레임의 경과 시간(초)이다.
void CWorldSequenceObject::Update_Late(f32_t deltaSeconds)
{
	// Apply_Objects temporarily hides each object before resampling it. Only a
	// still-hidden object at the render boundary has actually left presentation.
	if (!m_Visible)
	{
		m_CombatHovered = false;
		m_CombatPresentation = {};
		m_HitFlashSeconds = 0.f;
		return;
	}

	Refresh_InspectionHighlight();

	if (std::isfinite(deltaSeconds) && deltaSeconds > 0.f && m_HitFlashSeconds > 0.f)
	{
		m_HitFlashSeconds = (std::max)(0.f, m_HitFlashSeconds - deltaSeconds);
		m_CombatPresentation.fIntensity = 4.f * m_HitFlashSeconds / .12f;
		m_CombatPresentation.isEnabled = m_HitFlashSeconds > 0.f;
	}

	if (!m_InspectionDrawEnabled)
	{
		return;
	}

	const auto self = static_pointer_cast<CGameObject>(shared_from_this());
	CGameInstance::Get().Add_RenderObject(RENDERGROUP::NONBLEND, self);

	if (m_HasOpaqueGhostMeshes)
	{
		CGameInstance::Get().Add_RenderObject(RENDERGROUP::NONLIGHT, self);
	}

	if (m_HasTranslucentMeshes)
	{
		CGameInstance::Get().Add_RenderObject(RENDERGROUP::BLEND, self);
	}

	for (uint32_t mesh = 0; mesh < m_Model->Get_NumMeshes(); ++mesh)
	{
		const auto* surface = m_Model->Get_MaterialSurface(mesh);

		if (surface && surface->family == MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
			SourceMovieMaterial::Needs_SceneColor(surface->sourceCharacter.program))
		{
			CGameInstance::Get().Request_SceneColorSnapshot();
		}
	}

	// 판단 1. m_Parts에는 개별 적용 대상이 들어 있다. Add_RenderObject 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& part : m_Parts)
	{
		CGameInstance::Get().Add_RenderObject(RENDERGROUP::NONBLEND, static_pointer_cast<CGameObject>(part));
	}
}

static HRESULT Fail_ObjectRender(string& status, const char* prefix, const string& stage)
{
	status = prefix + stage;
	return E_FAIL;
}

// 기본 패스의 첫 실패를 보관한다. 유령과 반투명 패스는 각각 별도의 진단을 사용한다.
static constexpr const char* WORLD_OBJECT_RENDER_FAILURE = "World Object render failed: ";

// Update_Late에서 제출한 뒤 검사 표시가 바뀔 수 있다. 그리기 직전에 다시 확인하고,
// 모델 전체가 공유하는 입력을 한 번 연결한 뒤 메시와 부착물을 차례로 그린다.
HRESULT CWorldSequenceObject::Render()
{
	// 판단 1. 숨긴 프레임에는 직전 진단도 유지한다.
	if (!m_Visible || !m_InspectionDrawEnabled)
	{
		return S_OK;
	}

	if (FAILED(Bind_ShaderResources()))
	{
		return Fail_ObjectRender(m_RenderStatus, WORLD_OBJECT_RENDER_FAILURE, "world/view/projection binding");
	}

	// 판단 2. 스키닝 모델은 메시마다 본 행렬을 올린다. 정적 모델은 같은 법선 변환을 공유한다.
	const bool_t animated = m_Model->Is_Skinned();
	MAP_ASSET_RENDER_PROFILE profile;
	profile.cullMode = MAP_ASSET_CULL_MODE::TWO_SIDED;

	if (!animated && FAILED(Bind_NormalMatrix()))
	{
		return Fail_ObjectRender(m_RenderStatus, WORLD_OBJECT_RENDER_FAILURE, "normal matrix binding");
	}

	for (uint32_t mesh = 0; mesh < m_Model->Get_NumMeshes(); ++mesh)
	{
		if (FAILED(Render_BaseMesh(mesh, animated, profile)))
		{
			return E_FAIL;
		}
	}

	// 모든 메시를 통과해야 같은 자세로 모자를 그린다. 부착물까지 성공해야 이전 실패를 지운다.
	if (FAILED(
			CKoukuSaydonPresentationPartsService::
				Render_SaydonHat(m_Model, m_SaydonHatModel, m_Shader, m_World, 0u, true, false, &m_CombatPresentation)))
	{
		return Fail_ObjectRender(m_RenderStatus, WORLD_OBJECT_RENDER_FAILURE, "head prop submission");
	}

	m_RenderStatus.clear();

	return S_OK;
}

const string& CWorldSequenceObject::Get_RenderStatus() const
{
	if (!m_RenderStatus.empty())
	{
		return m_RenderStatus;
	}

	return m_OpaqueGhostRenderStatus.empty() ? m_TranslucentRenderStatus : m_OpaqueGhostRenderStatus;
}

// 기본 패스와 전방 패스가 공통으로 사용한다. 실패 원인을 남길 진단 슬롯은 호출한 패스가 정한다.
HRESULT CWorldSequenceObject::Bind_ShaderResources()
{
	if (FAILED(m_Shader->Bind_Matrix("g_WorldMatrix", &m_World)))
	{
		return E_FAIL;
	}

	if (FAILED(CGameInstance::Get().Bind_Transform(m_Shader, "g_ViewMatrix", D3DTS::VIEW)))
	{
		return E_FAIL;
	}

	return CGameInstance::Get().Bind_Transform(m_Shader, "g_ProjMatrix", D3DTS::PROJ);
}

// 위치 이동을 제외한 월드 행렬의 역전치로 법선을 변환한다.
// 축마다 배율이 달라도 변환한 면에 수직인 방향을 얻기 위해 정적 메시 셰이더가 읽는다.
HRESULT CWorldSequenceObject::Bind_NormalMatrix()
{
	matrix_t basis = XMLoadFloat4x4(&m_World);
	basis.r[3] = XMVectorSet(0.f, 0.f, 0.f, 1.f);
	float4x4_t normal;

	XMStoreFloat4x4(&normal, XMMatrixTranspose(XMMatrixInverse(nullptr, basis)));

	return m_Shader->Bind_Matrix("g_WorldInvTransposeMatrix", &normal);
}

// Render가 모델 순서대로 호출한다. 전방 패스에 그릴 표면은 기본 패스에서 필요한 부분만 처리한다.
HRESULT CWorldSequenceObject::Render_BaseMesh(uint32_t mesh, bool_t animated, MAP_ASSET_RENDER_PROFILE& profile)
{
	const auto* surface = m_Model->Get_MaterialSurface(mesh);

	// 판단 1. 스키닝된 전방 재질은 머리카락 마스크가 필요한지 확인한다.
	// 유령과 반투명 표면의 색상은 이후 Render_ForwardSource가 각 그룹에서 그린다.
	if (animated && 0u != Resolve_ForwardSourcePass(surface))
	{
		return Render_HairMask(mesh);
	}

	// 판단 2. 정적 반투명 메시는 BLEND에서만 그린다. 나머지 정적 메시는 이번 표면의 설정으로 교체한다.
	if (!animated)
	{
		if (Is_MovieTranslucent(surface))
		{
			return S_OK;
		}

		profile = MovieStaticProfile(surface);
	}

	// 판단 3. 본으로 움직이는 얇은 맵 표면도 맵 재질과 양면 패스 6을 사용한다.
	const bool mapSurface = surface && surface->family == MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED;
	const DEFERRED_MATERIAL_PROFILE bodyProfile =
		m_MaterialProfileId.empty()
			? DEFERRED_MATERIAL_PROFILE{}
			: Resolve_DeferredMaterialProfile(m_MaterialProfileId, m_Model->Get_MaterialName(mesh));
	const HRESULT material =
		animated && !mapSurface
			? Bind_DeferredMaterialInputs(*m_Model, m_Shader, mesh, bodyProfile, &m_CombatPresentation, m_Diffuse)
			: CMapAssetRenderUtils::Bind_Material(m_Model, m_Shader, mesh, profile, m_SampleTimeSeconds, m_Diffuse);
	const auto meshLabel = " (mesh " + std::to_string(mesh) + ")";
	const char* prefix = WORLD_OBJECT_RENDER_FAILURE;

	if (FAILED(material))
	{
		return Fail_ObjectRender(m_RenderStatus, prefix, MaterialBindingFailure(*m_Model, mesh, material));
	}

	if (FAILED(Bind_CombatPresentationInputs(*m_Model, m_Shader, mesh, m_CombatPresentation)))
	{
		return Fail_ObjectRender(m_RenderStatus, prefix, "combat presentation binding" + meshLabel);
	}

	if (animated && FAILED(m_Model->Bind_BoneMatrices(m_Shader, "g_BoneMatrices", mesh)))
	{
		return Fail_ObjectRender(m_RenderStatus, prefix, "bone matrix binding" + meshLabel);
	}

	const uint32_t pass = animated ? (mapSurface ? 6u : 0u) : CMapAssetRenderUtils::Select_Pass(profile, false);

	if (FAILED(m_Shader->Begin(pass)))
	{
		return Fail_ObjectRender(m_RenderStatus, prefix, "shader pass" + meshLabel);
	}

	if (FAILED(Render_Mesh(mesh)))
	{
		return Fail_ObjectRender(m_RenderStatus, prefix, "mesh submission" + meshLabel);
	}

	// 본체가 그려진 뒤에만 반전 방향까지 맞춰 호버 강조를 시도한다. 보조 표시 실패는 본체 결과를 바꾸지 않는다.
	(void)Render_CombatHoverMesh(
		*m_Model,
		m_Shader,
		mesh,
		&m_CombatPresentation,
		animated,
		false,
		XMVectorGetX(XMMatrixDeterminant(XMLoadFloat4x4(&m_World))) < 0.f);

	return S_OK;
}

// 머리카락의 불투명한 중심을 깊이에 먼저 기록해야 BLEND에서 뒤쪽 면이 비치지 않는다.
// 공용 함수가 마스크 대상이 아닌 표면에 S_FALSE를 돌려주면 기본 패스 처리는 여기서 끝난다.
HRESULT CWorldSequenceObject::Render_HairMask(uint32_t mesh)
{
	if (FAILED(m_Model->Bind_BoneMatrices(m_Shader, "g_BoneMatrices", mesh)))
	{
		return Fail_ObjectRender(m_RenderStatus, WORLD_OBJECT_RENDER_FAILURE, "hair bone matrix binding");
	}

	const DEFERRED_MATERIAL_PROFILE hairProfile =
		m_MaterialProfileId.empty()
			? DEFERRED_MATERIAL_PROFILE{}
			: Resolve_DeferredMaterialProfile(m_MaterialProfileId, m_Model->Get_MaterialName(mesh));
	const HRESULT masked =
		Render_SourceHairMaskedMesh(*m_Model, m_Shader, mesh, hairProfile, &m_CombatPresentation, m_Diffuse);

	if (FAILED(masked))
	{
		return Fail_ObjectRender(
			m_RenderStatus,
			WORLD_OBJECT_RENDER_FAILURE,
			"hair masked core" + MaterialBindingFailure(*m_Model, mesh, masked));
	}

	return S_OK;
}

// Renderer.cpp의 CRenderer가 객체가 제출된 렌더 그룹을 인자로 가상 호출한다.
HRESULT CWorldSequenceObject::Render_Group(RENDERGROUP group)
{
	// 판단 1. 같은 객체도 그룹에 따라 다른 패스로 그릴 수 있다.
	if (!m_Visible || !m_InspectionDrawEnabled)
	{
		return S_OK;
	}

	if (RENDERGROUP::NONLIGHT == group)
	{
		return Render_ForwardSource(true);
	}

	return RENDERGROUP::BLEND == group ? Render_ForwardSource(false) : Render();
}

void CWorldSequenceObject::Hide()
{
	m_Visible = false;
	m_CombatPresentation.isCombatHovered = false;
}

// 호출 위치 · CWorldSequenceObject::Reset_ForReuse
// drawEnabled 값을 m_InspectionDrawEnabled에 기록한다.
void CWorldSequenceObject::Set_InspectionState(const bool_t drawEnabled, const bool_t selected)
{
	m_InspectionDrawEnabled = drawEnabled;
	m_InspectionSelected = selected;
	Refresh_InspectionHighlight();

	// Parts can already be in a render queue when the inspection selection changes.
	for (const auto& part : m_Parts)
	{
		if (part)
		{
			part->Set_PresentationSuppressed(!drawEnabled);
		}
	}
}

// m_World, rayOrigin, rayDirection를 m_Model->Try_PickCurrentPose에 넘긴다.
bool_t CWorldSequenceObject::Try_PickInspection(
	const float3_t& rayOrigin, const float3_t& rayDirection, f32_t& distance, uint32_t& meshIndex) const
{
	if (!m_Visible || !m_InspectionDrawEnabled || !m_Model)
	{
		return false;
	}

	return m_Model->Try_PickCurrentPose(m_World, rayOrigin, rayDirection, distance, meshIndex);
}

// true 값을 m_CombatPresentation.isEnabled에 기록한다. .12f 값을 m_HitFlashSeconds에 대응시켜 기록한다.
void CWorldSequenceObject::Trigger_HitFlash()
{
	if (!m_Visible)
	{
		return;
	}

	m_HitFlashSeconds = .12f;
	m_CombatPresentation.isEnabled = true;
	m_CombatPresentation.vColor = {1.f, .72f, .08f, 1.f};
	m_CombatPresentation.fIntensity = 4.f;
	m_CombatPresentation.usesSurfaceDetailMask = true;
}

void CWorldSequenceObject::Set_CombatHovered(bool_t hovered)
{
	m_CombatHovered = hovered;
	Refresh_InspectionHighlight();
}

// m_SampleTimeSeconds를 0.f로 되돌린다.
bool_t CWorldSequenceObject::Reset_ForReuse()
{
	Hide();
	m_CombatHovered = false;
	Set_InspectionState(true, false);
	m_CombatPresentation = {};
	m_HitFlashSeconds = 0.f;

	// 판단 1. m_Model의 멤버 Clear_SourceCharacterOverrides에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Model || !Get_RenderStatus().empty())
	{
		return false;
	}

	m_Model->Clear_SourceCharacterOverrides();

	if (m_Model->Is_Skinned())
	{
		m_Model->Clear_AnimationTransitionPose();
		m_Model->Skip_Blend();
		matrix_t rest;

		for (uint32_t bone = 0u; m_Model->Get_BoneRestLocalMatrix(bone, rest); ++bone)
		{
			if (!m_Model->Set_BoneLocalMatrix(bone, rest))
			{
				return false;
			}
		}

		m_Model->Refresh_BoneCombinedMatrices();
	}

	XMStoreFloat4x4(&m_World, XMMatrixIdentity());
	m_SampleTimeSeconds = 0.f;

	return true;
}

// 셰이더의 "g_WorldMatrix", "g_WorldInvTransposeMatrix" 슬롯을 현재 그리기 입력으로 바인딩한다. m_World는 "g_WorldMatrix"에 전달한다.
HRESULT CWorldSequenceObject::Render_ForwardSource(bool opaqueGhost)
{
	if (!m_Visible || !m_InspectionDrawEnabled)
	{
		return S_OK;
	}

	string& status = opaqueGhost ? m_OpaqueGhostRenderStatus : m_TranslucentRenderStatus;
	const char* prefix =
		opaqueGhost ? "World Object opaque ghost render failed: " : "World Object translucent render failed: ";

	// 판단 1. 공통 행렬을 연결한 후 스키닝 표면의 전방 조명을 준비한다. 실패 진단은 해당 그룹에만 남긴다.
	if (FAILED(Bind_ShaderResources()) ||
		(m_Model->Is_Skinned() && FAILED(CMapAssetRenderUtils::Bind_SourceCharacterForwardLights(m_Shader))))
	{
		return Fail_ObjectRender(status, prefix, "world/view/projection/forward light binding");
	}

	const bool animated = m_Model->Is_Skinned();

	if (!animated && FAILED(Bind_NormalMatrix()))
	{
		return Fail_ObjectRender(status, prefix, "normal matrix binding");
	}

	for (uint32_t mesh = 0; mesh < m_Model->Get_NumMeshes(); ++mesh)
	{
		const auto* surface = m_Model->Get_MaterialSurface(mesh);
		const auto profile = MovieStaticProfile(surface);
		const uint32_t pass =
			animated ? Resolve_ForwardSourcePass(surface)
					 : (Is_MovieTranslucent(surface) ? CMapAssetRenderUtils::Select_Pass(profile, false) : 0u);

		if (0u == pass || (animated && pass == SOURCE_GHOST_OPAQUE_PASS) != opaqueGhost)
		{
			continue;
		}

		const auto meshLabel = " (mesh " + std::to_string(mesh) + ")";
		const DEFERRED_MATERIAL_PROFILE bodyProfile =
			m_MaterialProfileId.empty()
				? DEFERRED_MATERIAL_PROFILE{}
				: Resolve_DeferredMaterialProfile(m_MaterialProfileId, m_Model->Get_MaterialName(mesh));

		// 판단 2. animated에 따라 실행 대상이 갈린다. 이 조건이면 Bind_DeferredMaterialInputs 호출로 진행하고 반대쪽은 Bind_Material 호출을
		// 수행한다.
		if (animated)
		{
			HRESULT material =
				Bind_DeferredMaterialInputs(*m_Model, m_Shader, mesh, bodyProfile, &m_CombatPresentation, m_Diffuse);

			if (SUCCEEDED(material))
			{
				material = m_Model->Bind_SourceCharacterForwardLight(m_Shader, mesh);
			}

			if (FAILED(material))
			{
				return Fail_ObjectRender(status, prefix, MaterialBindingFailure(*m_Model, mesh, material));
			}
		}
		else
		{
			const HRESULT material =
				CMapAssetRenderUtils::Bind_Material(m_Model, m_Shader, mesh, profile, m_SampleTimeSeconds, m_Diffuse);

			if (FAILED(material))
			{
				return Fail_ObjectRender(status, prefix, MaterialBindingFailure(*m_Model, mesh, material));
			}
		}

		// 판단 3. Render_CombatHoverMesh 호출에 필요한 m_Model의 조건을 먼저 확인한다.
		// FAILED(Bind_CombatPresentationInputs(*m_Model, m_Shader, mesh, m_CombatPresentation))인 경우에는 이 호출을
		// 끝낸다.
		if (FAILED(Bind_CombatPresentationInputs(*m_Model, m_Shader, mesh, m_CombatPresentation)))
		{
			return Fail_ObjectRender(status, prefix, "combat presentation binding" + meshLabel);
		}

		if (animated && FAILED(m_Model->Bind_BoneMatrices(m_Shader, "g_BoneMatrices", mesh)))
		{
			return Fail_ObjectRender(status, prefix, "bone matrix binding" + meshLabel);
		}

		if (FAILED(m_Shader->Begin(pass)))
		{
			return Fail_ObjectRender(status, prefix, "shader pass" + meshLabel);
		}

		if (FAILED(Render_Mesh(mesh)))
		{
			return Fail_ObjectRender(status, prefix, "mesh submission" + meshLabel);
		}

		// Reuse the existing forward outline pass; native material constants stay unchanged.
		(void)Render_CombatHoverMesh(
			*m_Model,
			m_Shader,
			mesh,
			&m_CombatPresentation,
			animated,
			true,
			XMVectorGetX(XMMatrixDeterminant(XMLoadFloat4x4(&m_World))) < 0.f);
	}

	status.clear();

	return S_OK;
}

// 입력 mesh를 m_Model->Render에 전달한다.
HRESULT CWorldSequenceObject::Render_Mesh(uint32_t mesh)
{
	if (XMVectorGetX(XMMatrixDeterminant(XMLoadFloat4x4(&m_World))) >= 0.f)
	{
		return m_Model->Render(mesh);
	}

	ComPtr<ID3D11RasterizerState> source;

	m_pContext->RSGetState(source.GetAddressOf());

	// 판단 1. source의 멤버 GetDesc에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!source)
	{
		return E_FAIL;
	}

	D3D11_RASTERIZER_DESC desc{};
	source->GetDesc(&desc);

	if (desc.CullMode == D3D11_CULL_NONE)
	{
		return m_Model->Render(mesh);
	}

	if (m_SourceRasterState.Get() != source.Get())
	{
		desc.FrontCounterClockwise = !desc.FrontCounterClockwise;
		ComPtr<ID3D11RasterizerState> reflected;

		// 판단 2. m_pDevice->CreateRasterizerState의 성공을 전제로 m_pContext->RSSetState이 이어진다. 실패 경로에서는 E_FAIL를
		// 반환해 후속 단계를 중단한다.
		if (FAILED(m_pDevice->CreateRasterizerState(&desc, reflected.GetAddressOf())))
		{
			return E_FAIL;
		}

		m_SourceRasterState = source;
		m_ReflectedRasterState = reflected;
	}

	m_pContext->RSSetState(m_ReflectedRasterState.Get());

	const HRESULT result = m_Model->Render(mesh);

	m_pContext->RSSetState(source.Get());

	return result;
}

// 현재 객체의 가시 상태와 검사 드로우 활성 여부를 반영해 강조 표시 상태를 다시 계산한다.
void CWorldSequenceObject::Refresh_InspectionHighlight()
{
	m_CombatPresentation.isCombatHovered =
		m_Visible && m_InspectionDrawEnabled && (m_CombatHovered || m_InspectionSelected);
}

NS_END
