#include "SkillGroundTargetPreview.h"
#include "Client_StdDefines.h"
#include "GameInstance.h"
#include "RuntimeAssetRoot.h"
#include "Shader.h"
#include "Texture.h"
#include "VIBuffer_Rect.h"

NS_BEGIN(Client)

// Layer.cpp의 CLayer::Update_Late가 후처리 갱신에 등록된 객체에 가상 호출한다. fTimeDelta는 이번 프레임의 경과 시간(초)이다.
void CSkillGroundTargetPreview::Update_Late(f32_t fTimeDelta)
{
	UNREFERENCED_PARAMETER(fTimeDelta);

	if (m_isActive && nullptr != m_pRangeTexture && nullptr != m_pTargetTexture)
	{
		CGameInstance::Get().Add_RenderObject(RENDERGROUP::BLEND, static_pointer_cast<CGameObject>(shared_from_this()));
	}
}

// GameObject.cpp의 CGameObject::Render_Group이 이 객체의 Render를 가상 호출해 현재 그룹의 그리기를 수행한다.
HRESULT CSkillGroundTargetPreview::Render()
{
	if (!m_isActive)
	{
		return S_OK;
	}

	// 범위와 지점은 같은 유효 판정을 쓰지만 지름과 색상 값은 각각의 설정에서 가져온다.
	const float4_t& rangeTint = m_isTargetValid ? m_RangeSpec.vValidTint : m_RangeSpec.vInvalidTint;
	const float4_t& targetTint = m_isTargetValid ? m_TargetSpec.vValidTint : m_TargetSpec.vInvalidTint;

	if (FAILED(Render_Quad(m_pRangeTexture, m_CasterPosition, m_RangeSpec.fDiameter, rangeTint)) ||
		FAILED(Render_Quad(m_pTargetTexture, m_TargetPosition, m_TargetSpec.fDiameter, targetTint)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// Begin에 skill.RangePreview, skill.TargetPreview를 인자로 전달한다.
bool_t CSkillGroundTargetPreview::Begin(const PLAYER_SKILL_DEFINITION& skill)
{
	using LostArk::Shared::SKILL_TARGET_INTENT_KIND;
	return SKILL_TARGET_INTENT_KIND::GROUND_POINT == skill.eTargetIntent &&
		   Begin(skill.RangePreview, skill.TargetPreview);
}

// RGB 값은 1을 넘을 수 있다. 알파만 [0, 1] 범위로 제한해 합성에 쓴다.
static bool Is_ValidPreviewTint(const float4_t& tint)
{
	return std::isfinite(tint.x) && tint.x >= 0.f && std::isfinite(tint.y) && tint.y >= 0.f && std::isfinite(tint.z) &&
		   tint.z >= 0.f && std::isfinite(tint.w) && tint.w >= 0.f && tint.w <= 1.f;
}

static bool Is_ValidPreviewSpec(const PLAYER_SKILL_TARGET_PREVIEW& spec)
{
	return !spec.strAssetId.empty() && std::isfinite(spec.fDiameter) && spec.fDiameter > 0.f &&
		   Is_ValidPreviewTint(spec.vValidTint) && Is_ValidPreviewTint(spec.vInvalidTint);
}

// 사거리와 목표 지점을 한 쌍으로 준비한다. 둘 중 하나라도 잘못되면 이전에 쓰던 두 텍스처와 표시 상태를 유지한다.
bool_t CSkillGroundTargetPreview::Begin(
	const PLAYER_SKILL_TARGET_PREVIEW& rangePreview, const PLAYER_SKILL_TARGET_PREVIEW& targetPreview)
{
	if (!Is_ValidPreviewSpec(rangePreview) || !Is_ValidPreviewSpec(targetPreview))
	{
		return false;
	}

	const std::filesystem::path rangePath = CRuntimeAssetRoot::Resolve(rangePreview.strAssetId);
	const std::filesystem::path targetPath = CRuntimeAssetRoot::Resolve(targetPreview.strAssetId);
	error_code resourceError;

	if (rangePath.empty() || targetPath.empty() || !std::filesystem::is_regular_file(rangePath, resourceError) ||
		resourceError || !std::filesystem::is_regular_file(targetPath, resourceError) || resourceError)
	{
		return false;
	}

	shared_ptr<CTexture> stagedRange = CTexture::Create(m_pDevice, m_pContext, rangePath.c_str(), 1u);
	shared_ptr<CTexture> stagedTarget = CTexture::Create(m_pDevice, m_pContext, targetPath.c_str(), 1u);

	// 판단 1. 두 장 모두 준비된 뒤에만 현재 조준용 텍스처를 교체한다.
	if (nullptr == stagedRange || nullptr == stagedTarget)
	{
		return false;
	}

	m_pRangeTexture = std::move(stagedRange);
	m_pTargetTexture = std::move(stagedTarget);
	m_RangeSpec = rangePreview;
	m_TargetSpec = targetPreview;
	m_isTargetValid = false;
	// 키를 누른 프레임에는 아직 위치가 없다. Set_State가 첫 좌표 쌍을 줄 때까지 월드 원점에 그리지 않는다.
	m_isActive = false;

	return true;
}

// 직접 호출 · CPlayerController::Update(PlayerController.cpp)
// 두 좌표와 유효 여부를 같은 프레임에 기록해야 시전자와 목표의 표시색이 일치한다.
void CSkillGroundTargetPreview::Set_State(
	const float3_t& casterPosition, const float3_t& targetPosition, const bool_t targetValid)
{
	if (nullptr == m_pRangeTexture || nullptr == m_pTargetTexture)
	{
		return;
	}

	m_CasterPosition = casterPosition;
	m_TargetPosition = targetPosition;
	m_isTargetValid = targetValid;
	m_isActive = true;
}

// m_pRangeTexture, m_pTargetTexture의 참조를 해제한다. m_TargetSpec를 {}로 되돌린다.
void CSkillGroundTargetPreview::Clear()
{
	m_isActive = false;
	m_isTargetValid = false;
	m_pRangeTexture.reset();
	m_pTargetTexture.reset();
	m_RangeSpec = {};
	m_TargetSpec = {};
}

// 호출 위치 · CSkillGroundTargetPreview::Render
// 같은 사각형을 두 번 그리므로 매번 이번 지름·위치·색·텍스처로 셰이더 입력을 교체한다.
HRESULT CSkillGroundTargetPreview::Render_Quad(
	const shared_ptr<CTexture>& texture, const float3_t& position, const f32_t diameter, const float4_t& tint)
{
	// 판단 1. diameter가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == texture || nullptr == m_pShader || nullptr == m_pRect || !std::isfinite(diameter) || diameter <= 0.f)
	{
		return E_INVALIDARG;
	}

	// XY 사각형을 지름만큼 늘린 뒤 X축으로 90도 눕힌다. 지면과의 깊이 충돌을 줄이려고 Y를 0.035m 올린다.
	float4x4_t world{};

	XMStoreFloat4x4(
		&world,
		XMMatrixScaling(diameter, diameter, 1.f) * XMMatrixRotationX(XM_PIDIV2) *
			XMMatrixTranslation(position.x, position.y + 0.035f, position.z));

	if (FAILED(Bind_ShaderResources(texture, world, tint)))
	{
		return E_FAIL;
	}

	if (FAILED(m_pShader->Begin(0u)) || FAILED(m_pRect->Bind_Resources()) || FAILED(m_pRect->Render()))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 월드 행렬은 이번 사각형에서 계산한 값이다. 뷰와 투영은 렌더러가 호출한 시점의 카메라를 사용한다.
HRESULT CSkillGroundTargetPreview::Bind_ShaderResources(
	const shared_ptr<CTexture>& texture, const float4x4_t& world, const float4_t& tint)
{
	if (FAILED(m_pShader->Bind_Matrix("g_WorldMatrix", &world)) ||
		FAILED(m_pShader->Bind_Matrix("g_ViewMatrix", CGameInstance::Get().Get_Transform(D3DTS::VIEW))) ||
		FAILED(m_pShader->Bind_Matrix("g_ProjMatrix", CGameInstance::Get().Get_Transform(D3DTS::PROJ))) ||
		FAILED(m_pShader->Bind_RawValue("g_TintLinear", &tint, sizeof(tint))) ||
		FAILED(texture->Bind_ShaderResource(m_pShader, "g_CoverageTexture", 0u)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 생성 시 CGameObject를 초기화해 인스턴스가 이어 사용할 상태를 준비한다. 초기화 입력은 std::move이다.
CSkillGroundTargetPreview::CSkillGroundTargetPreview(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CGameObject(std::move(pDevice), std::move(pContext))
{
}

// prototype를 기반 클래스 CGameObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CSkillGroundTargetPreview::CSkillGroundTargetPreview(const CSkillGroundTargetPreview& prototype)
	: CGameObject(prototype)
{
}

CSkillGroundTargetPreview::~CSkillGroundTargetPreview() = default;

// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
HRESULT CSkillGroundTargetPreview::Initialize_Prototype()
{
	return S_OK;
}

// Clone마다 사각형과 셰이더를 한 번 준비한다. 스킬별 사거리와 목표 텍스처는 Begin에서 선택한다.
HRESULT CSkillGroundTargetPreview::Initialize(void* pArg)
{
	if (FAILED(__super::Initialize(pArg)))
	{
		return E_FAIL;
	}

	return Ready_Components();
}

HRESULT CSkillGroundTargetPreview::Ready_Components()
{
	if (FAILED(__super::Add_Component(ETOUI(LEVEL::STATIC), SHADER_TAG, TEXT("Com_Shader"), m_pShader)))
	{
		return E_FAIL;
	}

	if (FAILED(
			__super::Add_Component(
				ETOUI(LEVEL::STATIC),
				TEXT("Prototype_Component_VIBuffer_Rect"),
				TEXT("Com_VIBuffer"),
				m_pRect)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 스킬 지면 조준 미리보기의 원형을 생성한다. 초기화가 실패하면 nullptr를 반환한다.
unique_ptr<Client::CSkillGroundTargetPreview> CSkillGroundTargetPreview::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto instance =
		unique_ptr<CSkillGroundTargetPreview>(new CSkillGroundTargetPreview(std::move(pDevice), std::move(pContext)));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize_Prototype()))
	{
		return nullptr;
	}

	return instance;
}

// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 원형 태그를 찾은 뒤 가상 호출한다. pArg는 이번 인스턴스의 초기화 입력이다.
shared_ptr<CPrototype> CSkillGroundTargetPreview::Clone(void* pArg)
{
	auto instance = shared_ptr<CSkillGroundTargetPreview>(new CSkillGroundTargetPreview(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize(pArg)))
	{
		return nullptr;
	}

	return instance;
}

NS_END
