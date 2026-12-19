#pragma once

#include "Loading.h"
#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// NPC 카탈로그의 몸체 모델과 역할에 맞는 객체 원형을 레벨에 등록한다.
class CLoading_Npc final : public CLoading
{
public:
	// 새 입장을 준비할 때 해당 레벨의 NPC 준비 기록을 비운다.
	static void Begin_LevelLoad(uint32_t iLevelIndex);

	// 카탈로그의 모델과 shaderProfile에 맞는 마을 NPC 또는 에스더 소환 객체 원형을 준비한다.
	// 이미 준비한 레벨과 archetype 조합은 S_FALSE를 반환한다.
	static HRESULT Ensure_Prototypes(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint32_t iLevelIndex,
		string_view archetypeId);

	// 이번 레벨에서 해당 NPC의 원형 등록을 마쳤는지 확인한다.
	static bool_t Is_Ready(uint32_t iLevelIndex, string_view archetypeId);

	// 카탈로그의 모델 asset ID에서 NPC 모델 태그를 구한다. 등록된 NPC 정의가 없으면 빈 문자열을 반환한다.
	static wstring_t Get_ModelPrototypeTag(string_view archetypeId);

	// 스폰 시 카탈로그의 shaderProfile로 마을 NPC와 에스더 소환 객체 태그를 선택한다.
	static wstring_t Get_ObjectPrototypeTag(string_view archetypeId);

	// 마을 NPC를 복제할 때 쓰는 CNpc 객체 원형을 준비한다.
	static HRESULT Ensure_ObjectPrototype(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iLevelIndex);

	// 마하라카 복제 처리에서 AI 참가자로 생성할 CWaterpangActor 원형을 준비한다.
	static HRESULT Ensure_WaterpangObjectPrototype(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iLevelIndex);

	// 워터팡 AI 참가자 생성에 사용하는 객체 태그를 반환한다.
	static wstring_t Get_WaterpangObjectPrototypeTag();

	// 이펙트 도구가 모델을 표시할 CModelPreviewActor 원형을 준비한다.
	static HRESULT Ensure_ModelPreviewObjectPrototype(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iLevelIndex);

	// 도구가 미리보기 배우를 복제할 때 사용할 객체 태그를 반환한다.
	static wstring_t Get_ModelPreviewObjectPrototypeTag();
};

NS_END
