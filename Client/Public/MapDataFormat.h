#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "BinaryAsset/ModelAssetData.h"

NS_BEGIN(Client)

// MapTool_Placements.cpp의 CMapTool::Save_Placements에서 지역 선언에 쓰고, CMapTool::Create_Placement에서 매개변수로 받는다.
struct MAP_PLACEMENT_RECORD
{
	uint64_t placementId = {};
	string sourcePlacementId;
	string sourceLevel;
	string transformSource;
	string assetId;
	float3_t position = {};
	float4_t rotationQuaternion = float4_t(0.f, 0.f, 0.f, 1.f);
	float3_t signedScale = float3_t(1.f, 1.f, 1.f);
	bool_t visible = true;
	Engine::MODEL_BAKED_LIGHTING_INSTANCE bakedLighting;
	Engine::MODEL_SOURCE_FOLIAGE_WIND_INSTANCE sourceWind;
};

NS_END
