#pragma once

#include "DataJsonFwd.h"
#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "BinaryAsset/ModelAssetData.h"

NS_BEGIN(Client)

class CRuntimeDocument;

enum class MAP_ASSET_ANCHOR
{
	ORIGIN,
	BOTTOM_CENTER,
};

enum class MAP_ASSET_RENDER_MODE
{
	DEFERRED,
	TRANSLUCENT,
	BACKGROUND,
	ADDITIVE,
	/* A translucent surface that also refracts what is behind it. The source
	   BlendMode alone cannot say this -- an ordinary translucent decal shares
	   it -- so an asset only becomes WATER when the published water
	   presentation document carries a row for it. */
	WATER,
};

enum class MAP_ASSET_CULL_MODE
{
	CULL_BACK,
	CULL_FRONT,
	TWO_SIDED,
};

// WorldSequenceObject.cpp의 CWorldSequenceObject::Render에서 지역 선언에 쓰고, MapGpuScene.cpp의 SameProfile에서 매개변수로 받는다.
struct MAP_ASSET_RENDER_PROFILE
{
	MAP_ASSET_RENDER_MODE renderMode = MAP_ASSET_RENDER_MODE::DEFERRED;
	MAP_ASSET_CULL_MODE cullMode = MAP_ASSET_CULL_MODE::CULL_BACK;
	float2_t uvScale = float2_t(1.f, 1.f);
	float2_t uvSpeed = float2_t(0.f, 0.f);
	float opacity = 1.f;
	float opacityPower = 1.f;
	float emissiveIntensity = 1.f;
	float specularIntensity = 1.f;
	float specularPower = 50.f;
	float4_t colorTint = float4_t(1.f, 1.f, 1.f, 1.f);
	/* Landscape heightfield tiles bake a top-down atlas whose UV is a pure
	   XZ projection, so a near-vertical cliff face smears one texel column
	   over the whole height. A positive value enables the triplanar blend
	   and converts world height into the texel density the authored UV
	   already uses on flat ground. Zero keeps the authored mapping. */
	float triplanarHeightScale = 0.f;
	/* Component shadow policy carried by immutable material variants. All
	   recovered rows of one variant must agree; inherited slots share it. */
	bool_t castsShadow = true;
};

/* One row of <AreaId>.mapwater.json. Every value is the source
   MaterialInstanceConstant parameter of the same name, folded down the parent
   chain by the publisher, so nothing here is tuned in code. An asset whose
   catalog render mode is WATER must have exactly one of these or the Area
   fails to load: a water pass with identity parameters would draw an opaque
   plate and look like a bug rather than a missing document. */
// Loading_MapCatalog.cpp의 CMapAssetCatalog::Load_WaterPresentation에서 지역 선언에 쓰고, EqualWaterProfile에서 매개변수로 받는다.
struct MAP_ASSET_WATER_PROFILE
{
	string materialName;
	/* Resources-relative IDs. Declared by the document and validated by the
	   publisher; the runtime does not bind them yet, so they stay empty of
	   meaning for drawing until the auxiliary texture path is opened. */
	string detailNormalTexture;
	string reflectionTexture;
	string foamTexture;
	float opacity = 1.f;
	float opacityPower = 1.f;
	float fresnelIntensity = 0.f;
	float fresnelPower = 1.f;
	float screenDistortionIntensity = 0.f;
	float normalIntensity = 0.f;
	float detailNormalIntensity = 0.f;
	float normalDistortionIntensity = 0.f;
	float reflectionIntensity = 0.f;
	float reflectionUv = 1.f;
	float depthBias = 0.f;
	float diffuseTiling = 1.f;
	float4_t diffuseColor = float4_t(1.f, 1.f, 1.f, 1.f);
	float4_t reflectionColor = float4_t(1.f, 1.f, 1.f, 1.f);
	float4_t normalTilingPanning = float4_t(1.f, 1.f, 0.f, 0.f);
	float4_t detailNormalTilingPanning = float4_t(1.f, 1.f, 0.f, 0.f);
	float4_t reflectionTilingPanning = float4_t(1.f, 1.f, 0.f, 0.f);
};

// Loading_MapCatalog.cpp의 CMapAssetCatalog::Parse_MaterialOverrides에서 지역 선언에 쓰는 형식이다.
struct MAP_PLACEMENT_LIGHTING
{
	string assetId;
	Engine::MODEL_BAKED_LIGHTING_INSTANCE inputs;
};

// Loading_MapCatalog.cpp의 CMapAssetCatalog::Parse_MaterialOverrides에서 지역 선언에 쓰는 형식이다.
struct MAP_PLACEMENT_WIND
{
	string assetId;
	Engine::MODEL_SOURCE_FOLIAGE_WIND_INSTANCE inputs;
};

// Loader.cpp의 CLoader::Ready_MapArea에서 지역 선언에 쓰고, MapTool.cpp의 CMapTool::Select_Asset에서 매개변수로 받는다.
struct MAP_ASSET_ENTRY
{
	string id;
	string label;
	string groupId;
	string groupLabel;
	string evidence;
	std::filesystem::path modelRelativePath;
	std::filesystem::path resolvedModelPath;
	wstring prototypeTag;
	float3_t defaultScale = float3_t(1.f, 1.f, 1.f);
	MAP_ASSET_ANCHOR anchor = MAP_ASSET_ANCHOR::BOTTOM_CENTER;
	MAP_ASSET_RENDER_PROFILE renderProfile;
	vector<Engine::MODEL_MATERIAL_OVERRIDE> materialOverrides;
};

// Loading_MapCatalog.cpp의 CMapAssetCatalog::Load_AreaStaged에서 지역 선언에 쓰는 형식이다.
struct MAP_ASSET_SHARD
{
	string shardId;
	std::filesystem::path catalogPath;
	std::filesystem::path placementPath;
	uint32_t assetCount = {};
	uint32_t placementCount = {};
};

class CMapAssetCatalog final
{
public:
	bool_t Load_Default();
	// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
	bool_t Load_Area(const string& areaId);
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (catalogPath에 descriptor.sourceCatalog 전달)
	// Load_SourceInternal에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Load_Source(
		const std::filesystem::path& catalogPath,
		const std::filesystem::path& placementPath,
		const string& expectedAreaId,
		const std::filesystem::path& materialsPath = {});
	/* Inventory/placement editing validates the same source metadata without
	   building another material JSON DOM. It is not a renderable catalog until
	   Bind_RuntimeView succeeds. */
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh (catalogPath에 area.catalog 전달)
	// Load_SourceInternal에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Load_SourceMetadata(
		const std::filesystem::path& catalogPath,
		const std::filesystem::path& placementPath,
		const string& expectedAreaId,
		const std::filesystem::path& materialsPath = {});
	/* Validates source bytes against the already loaded runtime payload and
	   retains its owner. Duplicate/clone sees the original material overrides,
	   baked lighting and wind, including after the source catalog is detached. */
	// 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Bind
	bool_t Bind_RuntimeView(const CMapAssetCatalog& runtimeCatalog);
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Update
	bool_t Is_RuntimeViewOf(const CMapAssetCatalog& runtimeCatalog) const;
	// 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Load_AreaStaged (path에 shard.catalogPath 전달)
	bool_t Load(const std::filesystem::path& path, const string& expectedAreaId = {});
	// Keep source documents/metadata, but use the models owned by this live Area.
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	bool_t Bind_RuntimePrototypes(const CMapAssetCatalog& runtimeCatalog);

	// 호출 위치 · Loading_MapPlacement.cpp의 CMapPlacementDocument::Read
	const MAP_PLACEMENT_LIGHTING* Find_PlacementLighting(const string& sourcePlacementId) const;
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_MaterialDetails
	const MAP_PLACEMENT_WIND* Find_PlacementWind(const string& sourcePlacementId) const;
	// 대표 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Bind_RuntimeView (assetId에 asset.id 전달)
	const MAP_ASSET_ENTRY* Find(const string& assetId) const;
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize (assetId에 entry.id 전달)
	const MAP_ASSET_WATER_PROFILE* Find_Water(const string& assetId) const;
	// 직접 호출 · CMapAssetCatalog::Load_AreaStaged(Loading_MapCatalog.cpp)
	// m_RuntimeData 조건을 만족하는 경우 m_RuntimeData->entries를 반환한다. 그 밖에는 m_Data->entries를 반환한다.
	const vector<MAP_ASSET_ENTRY>& Get_Entries() const
	{
		return m_RuntimeData ? m_RuntimeData->entries : m_Data->entries;
	}
	// 소유 객체의 m_Shards에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapAssetManager::Read_Placements(MapAssetManager.cpp)
	const vector<MAP_ASSET_SHARD>& Get_Shards() const
	{
		return m_Shards;
	}
	// 소유 객체의 m_AreaId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Read_Config(CharacterSelectShowcase.cpp)
	const string& Get_AreaId() const
	{
		return m_AreaId;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLoader::Ready_MapArea(Loader.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}
	// 소유 객체의 m_CatalogPath에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const std::filesystem::path& Get_CatalogPath() const
	{
		return m_CatalogPath;
	}
	// 소유 객체의 m_PlacementPath에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapAssetManager::Read_Placements(MapAssetManager.cpp)
	const std::filesystem::path& Get_PlacementPath() const
	{
		return m_PlacementPath;
	}
	// 호출 위치 · MapAssetManager.cpp의 CMapAssetManager::Read_Placements
	// 현재 m_bSharded 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Sharded() const
	{
		return m_bSharded;
	}
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
	// 현재 m_bReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_bReady;
	}

	// Actor-owned static props use the same source-surface parser as map assets.
	// 호출 위치 · ActorCatalog.cpp의 ParseModelMaterialOverrides
	static bool_t Parse_ModelSurface(const DATA_JSON_VALUE& row, Engine::MODEL_MATERIAL_OVERRIDE& out, string& status);
	// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Load_Area
	static std::filesystem::path Get_MapDataRoot();
	// 대표 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Get_AreaSelectionPath
	// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static std::filesystem::path Get_MapAuthoringRoot();
	static std::filesystem::path Get_AuthoringPlacementPath(const string& areaId);
	// 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Load_Default (반환값을 selectionPath에 저장)
	static std::filesystem::path Get_AreaSelectionPath();

private:
	// 대표 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Load_Source
	bool_t Load_SourceInternal(
		const std::filesystem::path& catalogPath,
		const std::filesystem::path& placementPath,
		const string& expectedAreaId,
		const std::filesystem::path& materialsPath,
		bool_t loadMaterials);
	// 대표 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Load_Area
	bool_t Load_AreaStaged(const string& areaId);
	// 대표 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Load_Area
	bool_t Resolve_MaterialDocumentPath();
	// 대표 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Load_Area
	bool_t Load_MaterialOverrides();
	// 대표 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Parse_ModelSurface
	bool_t Parse_MaterialOverrides(const DATA_JSON_VALUE& root, CRuntimeDocument* pDocument = nullptr);

	/* Reads <AreaId>.mapwater.json beside the runtime catalog when it exists,
	   then requires that the WATER render modes and the water rows agree in
	   both directions. Called at the end of a successful Area load. */
	// 호출 위치 · Loading_MapCatalog.cpp의 CMapAssetCatalog::Load_AreaStaged
	bool_t Load_WaterPresentation(const string& areaId);

private:
	/* Loaders only mutate their staged payload. Public Load and prototype
	   rebinding detach before writing, so runtime edit views remain immutable. */
	// Loading_MapCatalog.cpp의 CMapAssetCatalog::Load에서 참조하는 자료형이다.
	struct CATALOG_DATA final
	{
		unordered_map<string, MAP_PLACEMENT_LIGHTING> placementLighting;
		unordered_map<string, MAP_PLACEMENT_WIND> placementWind;
		vector<MAP_ASSET_ENTRY> entries;
		unordered_map<string, size_t> entryLookup;
		unordered_map<string, MAP_ASSET_WATER_PROFILE> waterProfiles;
		array<unsigned char, 32> materialDigest{};
		bool_t materialPayloadReady = false;
	};
	shared_ptr<CATALOG_DATA> m_Data = std::make_shared<CATALOG_DATA>();
	shared_ptr<const CATALOG_DATA> m_RuntimeData;
	vector<MAP_ASSET_SHARD> m_Shards;
	string m_AreaId;
	string m_Status = "Catalog not loaded";
	std::filesystem::path m_CatalogPath;
	std::filesystem::path m_PlacementPath;
	bool_t m_bSharded = false;
	bool_t m_bReady = false;
	std::filesystem::path m_SourceCatalogOverride;
	std::filesystem::path m_SourcePlacementOverride;
	std::filesystem::path m_SourceMaterialOverride;
	string m_MaterialDocumentFilename;
	std::filesystem::path m_MaterialDocumentPath;
};

NS_END
