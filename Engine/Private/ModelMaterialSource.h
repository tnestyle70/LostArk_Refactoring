#pragma once

#include "BinaryAsset/ModelAssetData.h"
#include "Engine_StdDefines.h"

NS_BEGIN(Engine)
// 원형과 재질 variant가 공유하는 원본 재질·메시 채널이다. 재질을 바꿀 때에는 결과 배열만 새로 만든다.
struct MODEL_MATERIAL_SOURCE
{
	// 메시 하나가 사용하는 재질과 정점 종류, UV·색·접선 채널 유무를 묶는다. 같은 재질을 쓰는 실제 메시가 어떤 입력을 제공하는지 확인한다.
	// 사용 위치 · Model.cpp의 CModel::Ready_BinaryModel이 materialSource->meshes에 채우고 제작 LOD를 비교할 때 원본과 후보의 채널을 대조한다.
	struct MESH_CHANNELS
	{
		uint32_t materialIndex;
		MODEL_VERTEX_KIND vertexKind;
		bool_t hasColor0, hasTexcoord1, hasTexcoord2, hasTangentHandedness;
	};

	// 원본 채널로 모든 override를 검사하고, 성공했을 때만 호출자가 받을 재질 배열을 교체한다.
	HRESULT Build_Materials(const MODEL_ASSET_LOAD_DESC& loadDesc, vector<MODEL_MATERIAL_DATA>& output) const;
	MODEL_ASSET_LOAD_DESC identity;
	vector<MODEL_MATERIAL_DATA> materials;
	vector<MESH_CHANNELS> meshes;
};
NS_END
