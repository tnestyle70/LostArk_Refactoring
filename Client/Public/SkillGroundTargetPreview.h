#pragma once

#include "Client_Defines.h"
#include "GameObject.h"
#include "PlayerSkillCatalog.h"

NS_BEGIN(Engine)
class CShader;
class CTexture;
class CVIBuffer_Rect;
NS_END

NS_BEGIN(Client)

class CSkillGroundTargetPreview final : public CGameObject
{
public:
	static constexpr const wchar_t* PROTOTYPE_TAG = L"Prototype_GameObject_SkillGroundTargetPreview";
	static constexpr const wchar_t* SHADER_TAG = L"Prototype_Component_Shader_SkillGroundTargetPreview";

private:
	// 호출 위치 · SkillGroundTargetPreview.cpp의 CSkillGroundTargetPreview::Create
	CSkillGroundTargetPreview(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	// 호출 위치 · SkillGroundTargetPreview.cpp의 CSkillGroundTargetPreview::Clone
	CSkillGroundTargetPreview(const CSkillGroundTargetPreview& prototype);

public:
	virtual ~CSkillGroundTargetPreview();

public:
	virtual void Update_Late(f32_t fTimeDelta) override;
	virtual HRESULT Render() override;

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	bool_t Begin(const PLAYER_SKILL_DEFINITION& skill);
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Request_UseItem
	bool_t Begin(const PLAYER_SKILL_TARGET_PREVIEW& rangePreview, const PLAYER_SKILL_TARGET_PREVIEW& targetPreview);
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	void Set_State(const float3_t& casterPosition, const float3_t& targetPosition, bool_t targetValid);
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Cancel_GroundTargeting
	void Clear();

private:
	// 호출 위치 · SkillGroundTargetPreview.cpp의 CSkillGroundTargetPreview::Render (diameter에 m_RangeSpec.fDiameter 전달)
	HRESULT Render_Quad(
		const shared_ptr<Engine::CTexture>& texture, const float3_t& position, f32_t diameter, const float4_t& tint);
	// 사거리와 목표 표시가 공유하는 셰이더에 이번 사각형의 입력만 연결한다.
	HRESULT Bind_ShaderResources(
		const shared_ptr<Engine::CTexture>& texture, const float4x4_t& world, const float4_t& tint);
	HRESULT Ready_Components();

private:
	shared_ptr<Engine::CShader> m_pShader;
	shared_ptr<Engine::CVIBuffer_Rect> m_pRect;
	shared_ptr<Engine::CTexture> m_pRangeTexture;
	shared_ptr<Engine::CTexture> m_pTargetTexture;
	PLAYER_SKILL_TARGET_PREVIEW m_RangeSpec;
	PLAYER_SKILL_TARGET_PREVIEW m_TargetSpec;
	float3_t m_CasterPosition{};
	float3_t m_TargetPosition{};
	bool_t m_isTargetValid = false;
	bool_t m_isActive = false;

public:
	// 호출 위치 · SkillGroundTargetPreview.cpp의 CSkillGroundTargetPreview::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · SkillGroundTargetPreview.cpp의 CSkillGroundTargetPreview::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · MainApp.cpp의 CMainApp::Ready_Prototype_For_Static
	static unique_ptr<CSkillGroundTargetPreview> Create(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
