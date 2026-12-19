#pragma once

// 발탄 몸체 모델의 재질·그림자·유령 표현과 돌진 잔상을 그리는 부품 객체를 선언한다.

#include "Client_Defines.h"
#include "PartObject.h"
#include "SkeletalAfterimage.h"

NS_BEGIN(Engine)
class CShader;
class CModel;
NS_END

NS_BEGIN(Client)

struct DEFERRED_EMISSIVE_OVERRIDE;

class CBody_Valtan final : public CPartObject
{
public:
	// 발탄 몸체 파트의 초기화 입력이다. 모델 원형을 찾을 레벨·태그와 부모 상태를 읽을 포인터를 전달해 몸체 표현을 부모와 맞춘다.
	typedef struct tagBodyValtanDesc : public CPartObject::PARTOBJECT_DESC
	{
		const uint32_t* pParentState = {nullptr};
		uint32_t iPrototypeLevelIndex = {};
		wstring_t strModelPrototypeTag = TEXT("Prototype_Component_Model_Valtan");
		const DEFERRED_EMISSIVE_OVERRIDE* pEmissiveOverride = {nullptr};
		const bool* pChargeAfterimageEnabled = nullptr;
	} BODY_VALTAN_DESC;

private:
	// 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Create
	CBody_Valtan(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CBody_Valtan();

public:
	virtual void Update_Priority(f32_t fTimeDelta) override;
	// 재정의하는 가상 함수 · CGameObject::Update
	virtual void Update(f32_t fTimeDelta) override;
	virtual void Update_Late(f32_t fTimeDelta) override;
	// 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Render_Group
	virtual HRESULT Render() override;
	virtual HRESULT Render_Group(RENDERGROUP group) override;
	virtual HRESULT Render_Shadow() override;
	// 호출 위치 · Valtan.cpp의 CValtan::Get_PresentationDiagnostic
	string Get_RenderDiagnostic() const;
	// 호출 위치 · Valtan.cpp의 CValtan::Update_Late
	// m_ChargeAfterimage가 가진 상태를 Reset으로 초기화한다.
	void Reset_ChargeAfterimage();

private:
	void Ready_ChargeAfterimage();
	HRESULT Ready_Components();
	HRESULT Bind_ShaderResources();
	HRESULT Bind_MeshResources(uint32_t mesh);
	HRESULT Render_OpaqueGhost();
	HRESULT Check_GhostPass(HRESULT result, const string& stage);
	HRESULT Bind_ShadowShaderResources();

	// 몸체가 모델과 셰이더를 보관한다. 피격·잔상 입력은 조립한 발탄 인스턴스에서 빌린다.
	shared_ptr<CShader> m_pShaderCom = {nullptr};
	shared_ptr<CModel> m_pModelCom = {nullptr};
	bool_t m_hasOpaqueGhostMeshes = {false};
	uint32_t m_iOpaqueGhostDrawCount = 0u;
	string m_strOpaqueGhostRenderFailure;
	const bool* m_pChargeAfterimageEnabled = nullptr;
	CSkeletalAfterimage m_ChargeAfterimage;
	const uint32_t* m_pParentState = {nullptr};
	uint32_t m_iPrototypeLevelIndex = {};
	wstring_t m_strModelPrototypeTag;
	const DEFERRED_EMISSIVE_OVERRIDE* m_pEmissiveOverride = {nullptr};

public:
	// 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · Body_Valtan.cpp의 CBody_Valtan::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · Loading_BossValtan.cpp의 CLoading_BossValtan::Ensure_Prototypes
	static unique_ptr<CBody_Valtan> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
