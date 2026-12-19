#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "EffectV2_Target.h"

NS_BEGIN(Engine)
class CGameObject;
class CModel;
NS_END

NS_BEGIN(Client)

struct ANIMATION_PREVIEW_ASSET;
struct COMPOSITION_ANIMATION_RESOURCE;

enum class CHARACTER_PREVIEW_LOCK_OWNER : uint8_t
{
	ANIMATION_TOOL,
	EFFECT_TOOL,
	EQUIPMENT_TOOL,
	CHARACTER_ACTION_WORKBENCH,
	END
};

// Owns the one debug preview character every authoring tool looks at.
//
// This lifecycle used to live inside CAnimation_Tool, which made the preview a
// private detail of one tool even though Effect authoring needs the same target.
// MainApp shares one panel between tools. The panel owns creation, teardown and
// level scoping; it publishes the result
// through CAnimationTargetService so tools read one contract instead of
// searching a level/layer/part by convention.
//
// The panel deliberately does not own clip playback, animation events or effect
// assets. Those stay with the tool that authors them.
class CCharacterPreviewPanel final
{
public:
	~CCharacterPreviewPanel();

public:
	// 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Sync_ActiveLevel
	void On_LevelChanged();

	// Draws the target selector. `isLocked` disables switching while the caller
	// holds unsaved work, so a dirty document cannot lose its target.
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_Selector(bool_t isLocked, const string& strLockReason, bool_t includePreviewOnlyTargets = true);

	// Drops the preview when the level it was staged into is gone. Callers run
	// this before reading the target each frame.
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Refresh_Level();
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER eOwner, bool_t isLocked, string strReason);

	// Selects one admitted authoring model by its stable animation asset name.
	// Effect Tool uses this to replace a retained preview-only prop (for example
	// Dimension Core) with the playable class body that owns the loaded skill.
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Select
	bool_t Select_TargetAsset(const string& strAnimationAssetName, const char* requiredClip = nullptr);
	// 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_TargetAsset
	bool_t Select_TargetVehicle(uint32_t vehicleId, const char* requiredClip = nullptr);
	// 설치 library에서 고른 World Object의 실제 animated CModel을 기존 preview 수명에 넣는다.
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_TargetAsset
	bool_t Select_AnimationResource(const COMPOSITION_ANIMATION_RESOURCE& resource);
	// 실제 Select의 재사용 기준을 읽기 전용으로 공유해 같은 Object ID의 모델 교체도 사전에 보호한다.
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_AnimationResource
	bool_t Matches_AnimationResource(const COMPOSITION_ANIMATION_RESOURCE& resource) const;
	// Changes only this panel's selected generic preview root. The multiplier
	// always starts from the selected/recentered baseline, never the last scale.
	// 대표 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Apply_KoukuSaydonPreviewScale
	bool_t Set_PreviewScaleMultiplier(const shared_ptr<Engine::CModel>& expectedModel, f32_t multiplier);
	// Absolute model-frame displacement for this generic preview only. The
	// existing parent basis/scale is applied once; no scene or Server actor moves.
	// 대표 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Sample_KoukuSaydonCompositionPreview
	bool_t Set_PreviewRootMotionOffset(const shared_ptr<Engine::CModel>& expectedModel, const float3_t& modelOffset);
	// Samples the selected animated hammer from the body's current source time
	// and exact right-hand socket. Called after body playback/seek has settled.
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
	void Synchronize_PreviewWeapon();
	// Publishes the admitted generic body; the authoring tool owns its cues.
	// 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Sample_KoukuCompositionEffects
	EFFECT_V2_TARGET Get_PreviewEffectTarget() const;

	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render
	// m_pPreviewObject.expired()의 참·거짓을 반전해 반환한다.
	bool_t Is_PreviewActive() const
	{
		return !m_pPreviewObject.expired();
	}

	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAnimation_Tool::Preview_CompositionResourcePattern(Animation_Tool.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}

private:
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_TargetVehicle (asset에 candidate->value 전달)
	bool_t Select_Asset(const ANIMATION_PREVIEW_ASSET& asset, const char* requiredClip = nullptr);
	/* True when the asset declares a complete socketed weapon. A partially
	   declared one is a data error, so it is reported instead of previewed. */
	// 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
	static bool_t Declares_Weapon(const ANIMATION_PREVIEW_ASSET& asset);

private:
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	/* Playable targets hold a complete CCharacter, Valtan holds its complete
	   product CValtan composition, and preview-only props hold CPart_Body. */
	weak_ptr<Engine::CGameObject> m_pPreviewObject;
	/* The optional socketed weapon of a CPart_Body preview. It is a sibling in
	   the same layer rather than a child, so it is released with the body it
	   rides; an empty slot simply means the target declares no weapon. */
	weak_ptr<Engine::CGameObject> m_pPreviewWeaponObject;
	const ANIMATION_PREVIEW_ASSET* m_pPreviewAsset = nullptr;
	struct OWNED_PREVIEW_ASSET;
	shared_ptr<OWNED_PREVIEW_ASSET> m_DynamicPreviewAsset;
	uint32_t m_iPreviewLevelIndex = UINT32_MAX;
	/* Generic CPart_Body previews retain a raw parent pointer. The inactive slot
	   is staged first and becomes active only after the new object validates, so
	   a failed selection cannot move the previously committed body/root apart. */
	array<float4x4_t, 2u> m_PreviewParentMatrices{};
	float4x4_t m_PreviewUnscaledParentMatrix{};
	float3_t m_PreviewRootMotionOffset{};
	f32_t m_fPreviewScaleMultiplier = 1.f;
	array<float4x4_t, 2u> m_PreviewWeaponParentMatrices{};
	vector<float4x4_t> m_PreviewWeaponRestPose;
	size_t m_iPreviewParentMatrixIndex = 0u;
	uint32_t m_iPreparedGenericPreviewLevelIndex = UINT32_MAX;
	unordered_set<string> m_PreparedGenericPreviewAssetIds;
	string m_Status;
	array<bool_t, ETOI(CHARACTER_PREVIEW_LOCK_OWNER::END)> m_SessionLocks{};
	array<string, ETOI(CHARACTER_PREVIEW_LOCK_OWNER::END)> m_SessionLockReasons{};

public:
	// 캐릭터 미리보기 패널이 렌더 자원을 준비하고 그릴 때 사용할 장치·컨텍스트 COM 참조를 인계받는다.
	// 생성 위치 · CToolWorkspace::Ensure_CharacterPreview(ToolWorkspace.cpp)에서 이 형식의 소유 객체를 생성한다.
	CCharacterPreviewPanel(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
		: m_pDevice{std::move(pDevice)}, m_pContext{std::move(pContext)}
	{
	}
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
	void Release(bool_t removeFromLayer);
};

NS_END
