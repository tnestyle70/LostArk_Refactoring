#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

enum class DEPLOY_PROP_MODEL_KIND
{
	STATIC,
	ANIM,
};

enum class DEPLOY_PROP_STATE
{
	INTACT,
	FRACTURED,
	DESPAWNED,
};

enum class DEPLOY_PROP_PLACEMENT_PROVENANCE
{
	SOURCE_EXACT,
	PROJECT_AUTHORED,
};

// DEPLOY_PROP_ASSET_ENTRY가 animationRoles 멤버로 함께 보관하는 상태다. intactClip, fracturedClip 값은 이 멤버에 속한다.
struct DEPLOY_PROP_ANIMATION_ROLES
{
	/* Empty means that entering the state changes no animation. Catalog v2
	   rows are migrated in memory to the historical on/off logical names. */
	string intactClip;
	string fracturedClip;
};

// MapTool_Placements.cpp의 CMapTool::Try_PlaceSelectedDeploy에서 지역 선언에 쓰는 형식이다.
struct DEPLOY_PROP_ASSET_ENTRY
{
	string id;
	string label;
	string evidence;
	DEPLOY_PROP_MODEL_KIND kind = DEPLOY_PROP_MODEL_KIND::STATIC;
	std::filesystem::path intactRelativePath;
	std::filesystem::path intactResolvedPath;
	wstring intactPrototypeTag;
	std::filesystem::path fracturedRelativePath;
	std::filesystem::path fracturedResolvedPath;
	wstring fracturedPrototypeTag;
	f32_t emissiveIntensity = 1.f;
	bool_t deferredEmissiveOverlay = false;
	DEPLOY_PROP_ANIMATION_ROLES animationRoles;
	bool_t strictAnimationRoles = false;
};

// MapTool_Placements.cpp의 CMapTool::Save_DeployPlacements에서 지역 선언에 쓰고, MapEffectPlayer.cpp의 Find_DeployPlacement에서 매개변수로 받는다.
struct DEPLOY_PROP_PLACEMENT
{
	uint64_t runtimePlacementId = {};
	uint32_t deployActorId = {};
	uint32_t propDefinitionId = {};
	string sourcePlacementId;
	string assetId;
	float3_t position = {};
	float4_t rotationQuaternion = float4_t(0.f, 0.f, 0.f, 1.f);
	f32_t uniformScale = 1.f;
	bool_t destructible = false;
	uint32_t stateOffActionId = {};
	uint32_t triggerBinaryOccurrenceCount = {};
	DEPLOY_PROP_PLACEMENT_PROVENANCE provenance = DEPLOY_PROP_PLACEMENT_PROVENANCE::SOURCE_EXACT;
};

class CDeployPropCatalog final
{
public:
	// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Prepare_AreaLoad
	bool_t Load_Default(const string& expectedAreaId);
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh (catalogPath에 area.deployCatalog 전달)
	bool_t Load(
		const std::filesystem::path& catalogPath,
		const std::filesystem::path& placementPath,
		const string& expectedAreaId);
	bool_t Save_Placements();
	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_DeployPlacements (placementPath에 active->sourceDeployPlacements 전달)
	bool_t Save_Placements(const std::filesystem::path& placementPath);
	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PlaceSelectedDeploy
	bool_t Add_ProjectAuthoredPlacement(DEPLOY_PROP_PLACEMENT placement);
	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Apply_AnimatedPropTransform
	bool_t Update_ProjectAuthoredPlacement(const DEPLOY_PROP_PLACEMENT& placement);
	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Remove_SelectedAnimatedProp
	bool_t Remove_ProjectAuthoredPlacement(uint64_t runtimePlacementId);

	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh (반환값을 asset에 저장)
	const DEPLOY_PROP_ASSET_ENTRY* Find(const string& assetId) const;
	// 소유 객체의 m_Assets에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDeployPropRuntime::Ensure_AreaPrototypes(DeployPropRuntime.cpp)
	const vector<DEPLOY_PROP_ASSET_ENTRY>& Get_Assets() const
	{
		return m_Assets;
	}
	// 소유 객체의 m_Placements에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDeployPropRuntime::Load(DeployPropRuntime.cpp)
	const vector<DEPLOY_PROP_PLACEMENT>& Get_Placements() const
	{
		return m_Placements;
	}
	// 소유 객체의 m_AreaId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDeployPropRuntime::Load(DeployPropRuntime.cpp)
	const string& Get_AreaId() const
	{
		return m_AreaId;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDeployPropRuntime::Ensure_AreaPrototypes(DeployPropRuntime.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Commit_DeployCatalog
	// 현재 m_bReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_bReady;
	}

private:
	vector<DEPLOY_PROP_ASSET_ENTRY> m_Assets;
	vector<DEPLOY_PROP_PLACEMENT> m_Placements;
	string m_AreaId;
	std::filesystem::path m_PlacementPath;
	string m_Status = "DeployProp catalog not loaded";
	bool_t m_bReady = false;
};

NS_END
