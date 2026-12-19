#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "BinaryAsset/ModelAssetData.h"
#include "Network/PacketType.h"

NS_BEGIN(Client)

/* 로드 뒤에도 보관하는 원본 캐릭터 재질의 저작 값이다. 생성 화면에서 피부색·광택·화장·데칼
일부를 바꾸더라도 셰이더 상수 행은 전체 값으로 다시 만들어야 하므로 원래 매개변수들을 함께 둔다.
값 형태는 SourceCharacterMaterial::PARAMETER_VALUES와 같으며, 생성된 패킹 헤더에 의존하지 않는다. */
// Character.cpp의 CCharacter::Set_DyeColor에서 참조하는 자료형이다.
struct CHARACTER_MATERIAL_PARAMETERS final
{
	string materialName;
	string family;
	map<string, array<float, 4>> values;
};

// Server 직업 ID를 본체·장비·애니메이션·재질 정의에 연결한다. 생성된 캐릭터 객체는 별도 소유다.
// Character.cpp의 CCharacter::Initialize에서 지역 선언에 쓰는 형식이다.
struct CHARACTER_ACTOR_ENTRY final
{
	string archetypeId;
	CHARACTER_CLASS_ID networkClassId = LostArk::Shared::CHARACTER_CLASS_ID::END;
	string assetId;
	// 표시 크기만 조절하는 선택적 v4 값이다. 모델 단위 변환과 전투 판정 크기는 바꾸지 않는다.
	f32_t presentationScale = 1.f;
	string bodyModel;
	vector<string> equipmentModels;
	vector<string> weaponModels;
	map<string, vector<Engine::MODEL_MATERIAL_OVERRIDE>, std::less<>> modelMaterialOverrides;
	/* 원본 캐릭터 셰이더용 값만 재질 이름으로 modelMaterialOverrides와 연결한다.
	그 밖의 재질에는 이 목록을 만들지 않는다. */
	map<string, vector<CHARACTER_MATERIAL_PARAMETERS>, std::less<>> modelMaterialParameters;
	/* 본체를 준비할 때 선언 순서대로 붙일 공용 애니메이션의 .wmodel 목록이다.
	에스더 호출·커스터마이징 대기처럼 다른 묶음의 클립을 빌려 쓸 때만 항목을 둔다. */
	vector<string> animationSetModels;
	/* Drive로 배포하는 선택적 물총 클립이다. Maharaka에서만 준비하며,
	누락되면 캐릭터 전체 대신 물총 장착만 사용할 수 없게 한다. */
	vector<string> waterGunAnimationSetModels;
	string animationSetId;
	string runtimeStatus;
};

NS_END
