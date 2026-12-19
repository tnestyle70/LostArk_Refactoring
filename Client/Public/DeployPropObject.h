#pragma once

#include "Client_Defines.h"
#include "DeployPropCatalog.h"
#include "GameObject.h"

NS_BEGIN(Engine)
class CModel;
class CShader;
NS_END

NS_BEGIN(Client)

/* One bounded presentation packet is shared by Area surface authoring and
   authoritative destruction transitions.  The packet never changes authored
   placement/state or gameplay collision.  Area presentation owns the absolute
   emissive fields, while destruction owns the transition fields; callers read
   the current packet, replace only their lane, then submit it transactionally
   through CDeployPropRuntime. */
// DeployPropObject.cpp의 CDeployPropObject::Apply_SurfacePresentation에서 지역 선언에 쓰고, Is_FiniteSurfacePresentation에서 매개변수로 받는다.
struct DEPLOY_SURFACE_PRESENTATION_PACKET final
{
	f32_t fEmissiveIntensity = 1.f;
	float4_t vEmissiveColor = float4_t(1.f, 1.f, 1.f, 1.f);
	f32_t fEmissiveMaskPower = 1.f;
	f32_t fTransitionMultiplier = 1.f;
	float3_t vRootOffset{};
	float4_t vRootRotationOffset = float4_t(0.f, 0.f, 0.f, 1.f);
	f32_t fOpacity = 1.f;
};

// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance에서 참조하는 자료형이다.
struct DEPLOY_PROP_ANIMATION_CLIP final
{
	string name;
	f32_t durationSeconds = 0.f;
};

class CDeployPropObject final : public CGameObject
{
public:
	// DeployPropObject.cpp의 CDeployPropObject::Initialize에서 지역 선언에 쓰고, CDeployPropObject::Ready_Components에서 매개변수로 받는다.
	struct DEPLOY_PROP_DESC : public CGameObject::GAMEOBJECT_DESC
	{
		uint32_t prototypeLevelIndex = ETOUI(LEVEL::END);
		DEPLOY_PROP_PLACEMENT placement;
		DEPLOY_PROP_MODEL_KIND modelKind = DEPLOY_PROP_MODEL_KIND::STATIC;
		wstring intactPrototypeTag;
		wstring fracturedPrototypeTag;
		f32_t emissiveIntensity = 1.f;
		bool_t deferredEmissiveOverlay = false;
		DEPLOY_PROP_ANIMATION_ROLES animationRoles;
		bool_t strictAnimationRoles = false;
	};

	/* A debris preview instance names a CModel prototype already admitted by
	   MapTool and the additional scale applied after that prototype's fixed
	   asset pretransform. Runtime owns the deterministic choice/scale; this
	   object only clones and presents it. */
	// DeployPropObject.cpp의 CDeployPropObject::Begin_DebrisPresentation에서 참조하는 자료형이다.
	struct DEBRIS_PREVIEW_INSTANCE_DESC
	{
		wstring modelPrototypeTag;
		f32_t uniformScale = 1.f;
	};

	// DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Stage_Profile에서 지역 선언에 쓰고, DeployPropObject.cpp의 CDeployPropObject::Begin_DebrisPreview에서 매개변수로 받는다.
	struct DEBRIS_PREVIEW_DESC
	{
		vector<DEBRIS_PREVIEW_INSTANCE_DESC> instances;
		/* false keeps the source fractured Deploy presentation visible while
		   independent rigid bodies drive the flying debris. */
		bool_t suppressSource = false;
	};

	/* Product destruction uses the same admitted static CModel presentation
	   seam as MapTool, but has an explicit API so it can never enter the
	   preview clock/state restore path. These resources are transient only;
	   beginning or ending them does not read or write DEPLOY_PROP_STATE. */
	// DeployPropObject.cpp의 CDeployPropObject::Begin_DestructionDebrisPresentation에서 참조하는 자료형이다.
	struct DESTRUCTION_DEBRIS_INSTANCE_DESC
	{
		wstring modelPrototypeTag;
		f32_t uniformScale = 1.f;
	};

	// WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Stage_Emitter에서 지역 선언에 쓰는 형식이다.
	struct DESTRUCTION_DEBRIS_PRESENTATION_DESC
	{
		vector<DESTRUCTION_DEBRIS_INSTANCE_DESC> instances;
		bool_t suppressSource = false;
	};

public:
	// 재정의하는 가상 함수 · CGameObject::Update
	virtual void Update(f32_t fTimeDelta) override;
	virtual void Update_Late(f32_t fTimeDelta) override;
	virtual HRESULT Render() override;
	virtual HRESULT Render_DeferredOverlay() override;
	virtual HRESULT Render_Shadow() override;
	// 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Should_CullStaticIntact
	virtual bool_t Try_GetStaticShadowRevision(uint64_t& outRevision) const override;

	/* Query the currently rendered source model; transient flying debris never
	   becomes a movement receiver. The caller supplies a unit ray and world limit. */
	// 호출 위치 · DeployPropRuntime.cpp의 CDeployPropRuntime::Try_PickMovementSurface
	bool_t Try_PickMovementSurface(
		const float3_t& rayOrigin, const float3_t& rayDirection, f32_t maxDistance, f32_t& outDistance) const;
#ifdef _DEBUG
	// Exact currently rendered source model; flying debris stays a separate presentation.
	// 호출 위치 · DeployPropRuntime.cpp의 CDeployPropRuntime::Try_PickInspectionSurface
	bool_t Try_PickInspectionSurface(
		const float3_t& rayOrigin,
		const float3_t& rayDirection,
		f32_t maxDistance,
		f32_t& outDistance,
		uint32_t& outMeshIndex,
		string& outMaterialName) const;
#endif

	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Activate_Element (state에 DEPLOY_PROP_STATE::DESPAWNED 전달)
	bool_t Set_State(DEPLOY_PROP_STATE state);
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Select_Deploy
	// 이 객체에 저장된 m_State 값을 반환한다.
	DEPLOY_PROP_STATE Get_State() const
	{
		return m_State;
	}
	/* Camera-shot inspection can hide a prop without changing the Server-owned
	   persistent Deploy state. This overlay remains in effect across state
	   replication and authored cutscene sampling until the tool restores it. */
	// 호출 위치 · DeployPropRuntime.cpp의 CDeployPropRuntime::Set_CameraPreviewSuppressed
	void Set_CameraPreviewSuppressed(bool_t suppressed);
	// 현재 m_bCameraPreviewSuppressed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_CameraPreviewSuppressed() const
	{
		return m_bCameraPreviewSuppressed;
	}
	// 호출 위치 · MapTool_Placements.cpp의 PreserveLiveDeployPresentation
	bool_t Apply_SurfacePresentation(const DEPLOY_SURFACE_PRESENTATION_PACKET& packet);
	// 소유 객체의 m_SurfacePresentation에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDeployPropRuntime::Get_SurfacePresentation(DeployPropRuntime.cpp)
	const DEPLOY_SURFACE_PRESENTATION_PACKET& Get_SurfacePresentation() const
	{
		return m_SurfacePresentation;
	}
	// 호출 위치 · WorldSceneTool_Animation.cpp의 CWorldSceneTool::Render_DeployDetails
	// 이 객체에 저장된 m_Placement.runtimePlacementId 값을 반환한다.
	uint64_t Get_RuntimePlacementId() const
	{
		return m_Placement.runtimePlacementId;
	}
	// 이 객체에 저장된 m_Placement.deployActorId 값을 반환한다.
	uint32_t Get_DeployActorId() const
	{
		return m_Placement.deployActorId;
	}
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Stage_Profile
	// 현재 m_Placement.destructible 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Destructible() const
	{
		return m_Placement.destructible;
	}
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Stage_Profile
	// m_ModelKind가 DEPLOY_PROP_MODEL_KIND::STATIC 상태인지 확인한다.
	bool_t Is_StaticDeployModel() const
	{
		return DEPLOY_PROP_MODEL_KIND::STATIC == m_ModelKind;
	}
	// 호출 위치 · WorldSceneTool_Animation.cpp의 CWorldSceneTool::Render_DeployDetails
	bool_t Is_AnimBindPoseOnly() const;
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance
	vector<DEPLOY_PROP_ANIMATION_CLIP> Get_AnimationClips() const;
	/* WorldSequence authoring is presentation-only. Begin snapshots a live
	   clip when available and also admits STATIC/bind-pose root previews.
	   Sample requires an exact stored clip; End drops root/visibility overlays
	   and restores the clip without changing DEPLOY_PROP_STATE or source data. */
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play
	bool_t Begin_AnimationAuthoringPreview();
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance
	bool_t Sample_AnimationAuthoringPreview(
		const string& clipName, f32_t normalizedTime, bool_t loop, bool_t revealHidden = false);
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Set_State
	void End_AnimationAuthoringPreview();
	// Absolute presentation opacity; the authoritative surface packet stays intact.
	// 호출 위치 · WorldSceneTool_Animation.cpp의 CWorldSceneTool::Update_AnimationPreview
	bool_t Apply_AnimationAuthoringVisibility(f32_t opacity, bool_t revealHidden);
	// 대표 호출 위치 · Level_KoukuSaydonArena_WorldObjects.cpp의 CLevel_KoukuSaydonArena::Debug_PrepareGateObjects
	// 현재 m_bAnimationAuthoringPreviewActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_AnimationAuthoringPreviewActive() const
	{
		return m_bAnimationAuthoringPreviewActive;
	}
	/* World axis-aligned bounds of the model this prop currently renders.
	   Authoring tools use it to hit-test and outline a prop instead of
	   re-cloning a prototype by tag. Returns false when the model carries no
	   baked local bounds so the caller can skip the prop instead of using a
	   zero-sized box. */
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PickDeployProp
	bool_t Get_WorldBounds(float3_t& outCenter, float3_t& outHalfExtents) const;
	/* Local box used when the object enters its fractured preview state.
	   Values include placement uniform scale but not root rotation/translation. */
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Stage_Profile
	bool_t Get_PhysicsPreviewLocalBounds(float3_t& outCenter, float3_t& outHalfExtents) const;
	/* MapTool destruction test keeps the existing Deploy object and model
	   alive, then lets a presentation-only rigid body drive its root pose.
	   This is deliberately separate from the authored placement transform and
	   from the persistent destroyable state. End_PhysicsPreview restores both
	   values exactly, so scrubbing/restarting never dirties map data. */
	/* A cutscene may walk an animated prop while its clip chain plays. The
	   pose composes onto the authored placement the same way a world sequence
	   composes a map placement, and it is dropped together with the authoring
	   preview so a stopped cutscene never leaves the prop displaced. */
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance
	bool_t Apply_AnimationAuthoringPose(const float3_t& position, const float4_t& rotationQuaternion);
	// Absolute positive uniform root scale; source uniformScale is never written.
	// 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Apply_AnimationAuthoringPose
	bool_t Apply_AnimationAuthoringPose(
		const float3_t& position, const float4_t& rotationQuaternion, f32_t positiveUniformScale);
	// 이 객체에 저장된 m_Placement.uniformScale 값을 반환한다.
	f32_t Get_PlacedRootUniformScale() const
	{
		return m_Placement.uniformScale;
	}
	// Read the actual current root, including presentation offsets and preview pose.
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Request_SelectedFocus
	bool_t Try_GetRenderedRootPose(
		float3_t& outPosition, float4_t& outRotationQuaternion, f32_t& outPositiveUniformScale) const;
	// Read the root actually posed by the active World animation, including authored movement.
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance
	bool_t Try_GetAnimationAuthoringPivot(float4x4_t& outWorld) const;
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance
	bool_t Get_PlacedRootPose(float3_t& outPosition, float4_t& outRotationQuaternion) const;

	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Activate_Element (previewState에 DEPLOY_PROP_STATE::FRACTURED 전달)
	bool_t Begin_PhysicsPreview(DEPLOY_PROP_STATE previewState);
	bool_t Apply_PhysicsPreviewPose(const float3_t& position, const float4_t& rotationQuaternion);
	/* Advances an animated fractured model on the destruction preview's fixed
	   clock. Regular Update deliberately stops advancing it while the preview
	   seam is active, so seek/restart and PhysX always sample the same tick. */
	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Advance_Timeline
	bool_t Advance_PhysicsPreviewAnimation(f32_t fixedDeltaSeconds);
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Destroy_Actors
	void End_PhysicsPreview();
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Destroy_Actors
	// 현재 m_bPhysicsPreviewActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_PhysicsPreviewActive() const
	{
		return m_bPhysicsPreviewActive;
	}
	/* Stages every referenced static CModel before committing any preview
	   state. Instances begin hidden and do not mutate the Deploy state or root
	   transform; Begin_PhysicsPreview(FRACTURED) remains the runtime's separate
	   source-state seam. */
	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Stage_Profile 내부 람다
	// Begin_DebrisPresentation에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Begin_DebrisPreview(const DEBRIS_PREVIEW_DESC& desc, string& outError);
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Reset
	// Get_DebrisPresentationInstanceCount에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint32_t Get_DebrisPreviewInstanceCount() const;
	/* Model-local box after the admitted prototype's asset pretransform and
	   the authored per-instance uniform scale. Runtime uses its center as the
	   rigid-body local shape offset. */
	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Stage_Profile (outCenter에 piece.vShapeLocalCentre 전달)
	// Get_DebrisPresentationLocalBounds에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Get_DebrisPreviewLocalBounds(uint32_t instanceIndex, float3_t& outCenter, float3_t& outHalfExtents) const;
	/* position/rotation describe the model root in world space. Visibility is
	   explicit so staging and deterministic seek never flash at the origin. */
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Reset (instanceIndex에 piece.iVisualIndex 전달)
	// Apply_DebrisPresentationPose에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Apply_DebrisPreviewPose(
		uint32_t instanceIndex, const float3_t& position, const float4_t& rotationQuaternion, bool_t visible);
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Release_DebrisPreviews
	void End_DebrisPreview();
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Reset
	// m_bDebrisPreviewActive 조건이 켜진 경우 그리고 DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW 값이 m_eDebrisPresentationOwner와 같은 경우 true를 반환한다.
	bool_t Is_DebrisPreviewActive() const
	{
		return m_bDebrisPreviewActive && DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW == m_eDebrisPresentationOwner;
	}
	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Stage_Emitter
	bool_t Begin_DestructionDebrisPresentation(const DESTRUCTION_DEBRIS_PRESENTATION_DESC& desc, string& outError);
	// Get_DebrisPresentationInstanceCount에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint32_t Get_DestructionDebrisPresentationInstanceCount() const;
	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Stage_Emitter
	// Get_DebrisPresentationLocalBounds에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Get_DestructionDebrisPresentationLocalBounds(
		uint32_t instanceIndex, float3_t& outCenter, float3_t& outHalfExtents) const;
	// 대표 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Post_Physics_Update (instanceIndex에 fragment.visualIndex 전달)
	// Apply_DebrisPresentationPose에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Apply_DestructionDebrisPresentationPose(
		uint32_t instanceIndex, const float3_t& position, const float4_t& rotationQuaternion, bool_t visible);
	// 대표 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Release_Emitter
	void End_DestructionDebrisPresentation();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Can_ChangeMapAuthoringStructure
	bool_t Is_DestructionDebrisPresentationActive() const;
	/* Suppression aliases hide only this object's base Deploy mesh. They do
	   not change its persistent state, transform, animation, or map data. */
	// 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Stage_Emitter
	bool_t Begin_TransientDestructionSuppression(string& outError);
	// 대표 호출 위치 · WorldDestructionDebrisPresentationRuntime.cpp의 CWorldDestructionDebrisPresentationRuntime::Release_Emitter
	void End_TransientDestructionSuppression();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Can_ChangeMapAuthoringStructure
	// 현재 m_bTransientDestructionSuppressed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_TransientDestructionSuppressed() const
	{
		return m_bTransientDestructionSuppressed;
	}

private:
	enum class DEBRIS_PRESENTATION_OWNER : uint8_t
	{
		NONE,
		MAPTOOL_PREVIEW,
		PRODUCT_DESTRUCTION,
	};

	// DeployPropObject.cpp의 CDeployPropObject::Begin_DebrisPresentation에서 지역 선언에 쓰는 형식이다.
	struct DEBRIS_PREVIEW_RESOURCE
	{
		wstring modelPrototypeTag;
		shared_ptr<CModel> model;
	};

	// DeployPropObject.cpp의 CDeployPropObject::Begin_DebrisPresentation에서 지역 선언에 쓰고, CDeployPropObject::Has_VisibleDebrisPreviewInstance에서 매개변수로 받는다.
	struct DEBRIS_PREVIEW_INSTANCE
	{
		uint32_t resourceIndex = UINT32_MAX;
		f32_t uniformScale = 1.f;
		float3_t position = {};
		float4_t rotation = float4_t(0.f, 0.f, 0.f, 1.f);
		bool_t visible = false;
	};

	HRESULT Ready_Components(const DEPLOY_PROP_DESC& desc);
	HRESULT Ready_Animation();
	// 본체와 파편은 별도로 표시될 수 있다. 색상과 그림자는 같은 상태에서 모델을 선택한다.
	bool_t Is_SourceVisible() const;
	HRESULT Render_SourceAndDebris(bool_t shadowPass);
	HRESULT Bind_CommonShaderResources();
	// 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Render_DebrisPreview
	HRESULT Bind_DebrisShaderResources(const float4x4_t& worldMatrix);
	// 그림자 패스는 광원의 뷰와 투영을 사용한다.
	HRESULT Bind_ShadowShaderResources(const shared_ptr<CShader>& shader, const float4x4_t& worldMatrix);
	// 본체와 파편이 같은 정적 메시 경로를 사용한다.
	HRESULT Render_Static(
		const shared_ptr<CModel>& model,
		const shared_ptr<CShader>& shader,
		uint32_t passIndex,
		bool_t suppressDeferredEmissive);
	// 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Render_DeferredOverlay
	HRESULT Render_DeferredEmissiveOverlay();
	HRESULT Render_Animated(uint32_t passIndex);
	HRESULT Render_DebrisPreview(bool_t shadowPass);
	bool_t Has_VisibleDebrisPreviewInstance() const;
	bool_t Is_BasePresentationSuppressed() const;
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Update_Late
	bool_t Should_RenderDeferredEmissiveOverlay() const;
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Begin_DebrisPreview
	bool_t Begin_DebrisPresentation(
		const vector<DEBRIS_PREVIEW_INSTANCE_DESC>& instances,
		bool_t suppressSource,
		DEBRIS_PRESENTATION_OWNER owner,
		string& outError);
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Get_DebrisPreviewInstanceCount
	uint32_t Get_DebrisPresentationInstanceCount(DEBRIS_PRESENTATION_OWNER owner) const;
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Get_DebrisPreviewLocalBounds
	bool_t Get_DebrisPresentationLocalBounds(
		DEBRIS_PRESENTATION_OWNER owner, uint32_t instanceIndex, float3_t& outCenter, float3_t& outHalfExtents) const;
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Apply_DebrisPreviewPose
	bool_t Apply_DebrisPresentationPose(
		DEBRIS_PRESENTATION_OWNER owner,
		uint32_t instanceIndex,
		const float3_t& position,
		const float4_t& rotationQuaternion,
		bool_t visible);
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::End_DebrisPreview
	void End_DebrisPresentation(DEBRIS_PRESENTATION_OWNER owner);
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Initialize
	void Apply_Transform();
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Render
	f32_t Get_SourcePresentationOpacity() const;
	// 대표 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Render
	bool_t Should_CullStaticIntact(bool_t shadowPass) const;

private:
	DEPLOY_PROP_PLACEMENT m_Placement;
	DEPLOY_PROP_MODEL_KIND m_ModelKind = DEPLOY_PROP_MODEL_KIND::STATIC;
	DEPLOY_PROP_STATE m_State = DEPLOY_PROP_STATE::INTACT;
	DEPLOY_PROP_ANIMATION_ROLES m_AnimationRoles;
	bool_t m_bStrictAnimationRoles = false;
	DEPLOY_SURFACE_PRESENTATION_PACKET m_SurfacePresentation{};
	bool_t m_bDeferredEmissiveOverlay = false;
	DEPLOY_PROP_STATE m_PrePhysicsPreviewState = DEPLOY_PROP_STATE::INTACT;
	uint32_t m_iPrePhysicsPreviewAnimationIndex = UINT32_MAX;
	f32_t m_fPrePhysicsPreviewAnimationTrackPosition = 0.f;
	uint32_t m_iPreAuthoringAnimationIndex = UINT32_MAX;
	f32_t m_fPreAuthoringAnimationTrackPosition = 0.f;
	bool_t m_bPreAuthoringAnimationLoop = false;
	bool_t m_bPreAuthoringAnimationPaused = false;
	bool_t m_bAnimationAuthoringPreviewActive = false;
	bool_t m_bAnimationAuthoringRevealHidden = false;
	bool_t m_bAnimationAuthoringPoseActive = false;
	bool_t m_bAnimationAuthoringVisibilityActive = false;
	float3_t m_AnimationAuthoringPosition = {};
	float4_t m_AnimationAuthoringRotation = float4_t(0.f, 0.f, 0.f, 1.f);
	f32_t m_fAnimationAuthoringUniformScale = 1.f;
	f32_t m_fAnimationAuthoringOpacity = 1.f;
	bool_t m_bPhysicsPreviewActive = false;
	float3_t m_PhysicsPreviewPosition = {};
	float4_t m_PhysicsPreviewRotation = float4_t(0.f, 0.f, 0.f, 1.f);
	uint32_t m_iPrototypeLevelIndex = ETOUI(LEVEL::END);
	bool_t m_bDebrisPreviewActive = false;
	bool_t m_bDebrisSuppressSource = false;
	bool_t m_bTransientDestructionSuppressed = false;
	bool_t m_bCameraPreviewSuppressed = false;
	DEBRIS_PRESENTATION_OWNER m_eDebrisPresentationOwner = DEBRIS_PRESENTATION_OWNER::NONE;
	shared_ptr<CShader> m_pShaderCom = {nullptr};
	shared_ptr<CShader> m_pDebrisShaderCom = {nullptr};
	shared_ptr<CModel> m_pIntactModelCom = {nullptr};
	shared_ptr<CModel> m_pFracturedModelCom = {nullptr};
	vector<DEBRIS_PREVIEW_RESOURCE> m_DebrisPreviewResources;
	vector<DEBRIS_PREVIEW_INSTANCE> m_DebrisPreviewInstances;

	// The intact model and its alpha inputs are immutable; actual root changes,
	// fades, destruction and preview/debris ownership leave the shared depth cache.
	mutable const CModel* m_pStaticShadowModel = nullptr;
	mutable float4x4_t m_StaticShadowWorld{};
	mutable uint64_t m_iStaticShadowRevision = 0u;
	mutable bool_t m_bStaticShadowSnapshotValid = false;
	mutable bool_t m_bStaticCullBoundsValid = false;
	mutable float3_t m_vStaticCullCenter{};
	mutable f32_t m_fStaticCullRadius = 0.f;

private:
	// 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Create
	CDeployPropObject(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CDeployPropObject();
	// 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · DeployPropObject.cpp의 CDeployPropObject::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · DeployPropRuntime.cpp의 CDeployPropRuntime::Ensure_ObjectPrototype
	static unique_ptr<CDeployPropObject> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
