#pragma once

// 월드 시퀀스가 제어하는 모델·부속물의 표시 상태와 시간 샘플링·부착·렌더 계약을 정의한다.

#include "Client_Defines.h"
#include "GameObject.h"
#include "WorldSequenceDocument.h"
#include "DeferredMaterialRenderUtils.h"

NS_BEGIN(Engine)

class CModel;
class CShader;

NS_END

NS_BEGIN(Client)

class CPart_Equipment;
struct MAP_ASSET_RENDER_PROFILE;

// 시각과 자세는 재생기가 정하고 이 객체는 확정된 표본으로 모델을 그린다.
class CWorldSequenceObject final : public CGameObject
{
public:
	// 소켓을 지정하면 해당 본에 고정하고, 비어 있으면 본체의 본 팔레트로 스키닝한다.
	// WorldSequenceObject.cpp의 CWorldSequenceObject::Initialize에서 modelPrototypeTag·shaderPrototypeTag 값을 읽는다.
	struct PRESENTATION_PART
	{
		wstring_t modelPrototypeTag;
		wstring_t shaderPrototypeTag;
		string socketBone;
	};
	// WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects에서 diffuseTexture·levelIndex 필드에 값을 기록한다.
	// WorldSequenceObject.cpp의 CWorldSequenceObject::Initialize에서 diffuseTexture·levelIndex 값을 읽는다.
	struct DESC : CGameObject::GAMEOBJECT_DESC
	{
		uint32_t levelIndex = ETOUI(LEVEL::END);
		shared_ptr<Engine::CModel> modelPrototype;
		ComPtr<ID3D11ShaderResourceView> diffuseTexture;
		vector<PRESENTATION_PART> presentationParts;
		string materialProfileId;
	};
	void Update_Late(f32_t) override;
	// 호출 위치 · WorldSequenceObject.cpp의 CWorldSequenceObject::Render_Group
	HRESULT Render() override;
	HRESULT Render_Group(RENDERGROUP group) override;
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects
	// animation의 clipName 값을 입력으로 사용한다.
	bool_t Sample(
		const float4x4_t& world,
		bool_t visible,
		const WORLD_SEQUENCE_ANIMATION_TRACK* animation,
		f32_t localMs,
		f32_t windowEndMs);
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects
	// 현재 m_Visible 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Visible() const
	{
		return m_Visible;
	}
	// 대표 호출 위치 · WorldSequenceObject.cpp의 CWorldSequenceObject::Sample
	// m_CombatPresentation.isCombatHovered를 false로 되돌린다.
	void Hide();
	// 검사 표시를 꺼도 원본의 자세와 가시성, 본 표본은 계속 갱신한다.
	// 대표 호출 위치 · WorldSequenceObject.cpp의 CWorldSequenceObject::Reset_ForReuse
	void Set_InspectionState(bool_t drawEnabled, bool_t selected);
	// 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Get_WorldInspection
	// 현재 m_InspectionDrawEnabled 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_InspectionDrawEnabled() const
	{
		return m_InspectionDrawEnabled;
	}
	// 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Pick_WorldInspection
	bool_t Try_PickInspection(
		const float3_t& rayOrigin, const float3_t& rayDirection, f32_t& distance, uint32_t& meshIndex) const;
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Set_WorldCombatTargets
	void Trigger_HitFlash();
	// 전투 호버 여부를 저장한 즉시 월드 시퀀스 객체의 검사 강조 표시를 갱신한다.
	void Set_CombatHovered(bool_t hovered);
	// 풀에서 다시 사용할 수 있도록 새 복제본과 같은 기본 자세로 되돌린다.
	// 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Release_Objects
	bool_t Reset_ForReuse();
	// 소유 객체의 m_Model에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CClassSelectionPresentation::Get_WorldInspection(ClassSelectionPresentation_Inspection.cpp)
	const shared_ptr<Engine::CModel>& Get_Model() const
	{
		return m_Model;
	}
	// 소유 객체의 m_World에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CClassSelectionPresentation::Get_WorldInspection(ClassSelectionPresentation_Inspection.cpp)
	const float4x4_t& Get_SampledWorld() const
	{
		return m_World;
	}
	// 직접 호출 · CWorldSequenceObject::Reset_ForReuse(WorldSequenceObject.cpp)
	// m_OpaqueGhostRenderStatus가 비어 있는 경우 m_TranslucentRenderStatus를 반환한다. 그 밖에는 m_OpaqueGhostRenderStatus를 반환한다.
	const string& Get_RenderStatus() const;
	static constexpr const wchar_t* PROTOTYPE_TAG = L"Prototype_GameObject_WorldSequenceObject";
	static constexpr const wchar_t* LAYER_TAG = L"Layer_WorldSequenceObjects";
#ifdef _DEBUG
	// 화면에 표시하는 자세를 기준으로 정규화한 본 축에 미터 단위 오프셋을 더한다.
	// 호출 위치 · WorldSequencePlayer_Objects.cpp의 Sample_ObjectCollider (bone에 collider.attachmentBone 전달)
	bool_t Try_GetAttachmentWorld(const string& bone, float4x4_t& out) const;
#endif
private:
	// 기본·전방 패스가 같은 시퀀스 표본의 행렬을 읽는다. 법선 행렬은 정적 모델에만 연결한다.
	HRESULT Bind_ShaderResources();
	HRESULT Bind_NormalMatrix();
	// Render의 지역 설정을 이번 반복에서만 차용한다. 스키닝 모델은 양면 설정을 유지한다.
	HRESULT Render_BaseMesh(uint32_t mesh, bool_t animated, MAP_ASSET_RENDER_PROFILE& profile);
	HRESULT Render_HairMask(uint32_t mesh);
	// 호출 위치 · WorldSequenceObject.cpp의 CWorldSequenceObject::Render_Group
	HRESULT Render_ForwardSource(bool opaqueGhost);
	// Render_BaseMesh와 Render_ForwardSource가 반전된 월드 행렬의 컬링 방향까지 맞춰 제출한다.
	HRESULT Render_Mesh(uint32_t mesh);
	// 대표 호출 위치 · WorldSequenceObject.cpp의 CWorldSequenceObject::Sample
	void Refresh_InspectionHighlight();
	shared_ptr<Engine::CModel> m_Model;
	shared_ptr<Engine::CModel> m_SaydonHatModel;
	shared_ptr<Engine::CShader> m_Shader;
	ComPtr<ID3D11ShaderResourceView> m_Diffuse;
	ComPtr<ID3D11RasterizerState> m_SourceRasterState;
	ComPtr<ID3D11RasterizerState> m_ReflectedRasterState;
	vector<shared_ptr<CPart_Equipment>> m_Parts;
	string m_MaterialProfileId;
	float4x4_t m_World{};
	f32_t m_SampleTimeSeconds = 0.f;
	DEFERRED_EMISSIVE_OVERRIDE m_CombatPresentation;
	f32_t m_HitFlashSeconds = 0.f;
	bool_t m_Visible = false;
	bool_t m_InspectionDrawEnabled = true;
	bool_t m_InspectionSelected = false;
	bool_t m_CombatHovered = false;
	bool_t m_HasTranslucentMeshes = false;
	bool_t m_HasOpaqueGhostMeshes = false;
	string m_RenderStatus;
	string m_TranslucentRenderStatus;
	string m_OpaqueGhostRenderStatus;

private:
	// 호출 위치 · WorldSequenceObject.cpp의 CWorldSequenceObject::Create
	CWorldSequenceObject(ComPtr<ID3D11Device>, ComPtr<ID3D11DeviceContext>);

public:
	// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
	// 가상 호출 경로 · CWorldSequenceObject::Initialize_Prototype(WorldSequenceObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	HRESULT Initialize_Prototype() override
	{
		return S_OK;
	}
	// 호출 위치 · WorldSequenceObject.cpp의 CWorldSequenceObject::Clone
	HRESULT Initialize(void*) override;
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Initialize
	static unique_ptr<CWorldSequenceObject> Create(ComPtr<ID3D11Device>, ComPtr<ID3D11DeviceContext>);
	shared_ptr<CPrototype> Clone(void*) override;
};

NS_END
