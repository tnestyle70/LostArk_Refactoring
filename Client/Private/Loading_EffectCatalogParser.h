#pragma once

#include "Client_StdDefines.h"
#include "DataJson.h"

NS_BEGIN(Client)

struct EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING;

NS_BEGIN(EffectCatalogSource)
// Loading_EffectCatalog.cpp의 CEffectCatalog::Stage_ProductLoadTarget에서 지역 선언에 쓰고, EffectCatalogSource::Parse_DirectAuthoredRuntimeDocument에서 매개변수로 받는다.
struct DIRECT_AUTHORED_RUNTIME_SOURCE final
{
	// 도구와 공유하는 논리 경로다. 제품은 .lbin 파일을 읽을 때 인덱스의 원문 지문을 대조한다.
	std::filesystem::path DocumentPath;
	array<unsigned char, 32> SourceHash{};
};

// catalog가 stable Effect ID로 보유하는 불변 정의와 UI overlay 게시 연결이다.
using DOCUMENT_SOURCES = map<string, shared_ptr<const DIRECT_AUTHORED_RUNTIME_SOURCE>, std::less<>>;
using SCREEN_OVERLAYS = map<string, shared_ptr<const EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING>, std::less<>>;

class CEffectCatalogParser final
{
public:
	// V1 제품 카탈로그의 선택적 schema와 구형 파일을 같은 순서·형식으로 검사한다.
	// 반환 포인터는 root의 배열을 빌리며, 호출자가 행을 모두 검증한 뒤에만 제품 목록을 교체한다.
	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 EffectCatalogSource::CEffectCatalogParser::Parse_Document (반환값을 pEffects에 저장)
	static const DATA_JSON_VALUE* Read_Entries(const DATA_JSON_VALUE& root, bool product)
	{
		// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 root의 JSON 형식을 먼저 확인한다.
		if (!root.Is_Object())
		{
			return nullptr;
		}
		const auto& keys = root.Get_ObjectInsertionOrder();
		if (root.Get_Object().size() != keys.size())
		{
			return nullptr;
		}
		const auto* schema = root.Find("schema");
		if (schema)
		{
			// 판단 2. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!product || !schema->Is_String() || schema->Get_String() != "lostark.effect-catalog" ||
				keys.size() != 3 || keys[0] != "schema")
			{
				return nullptr;
			}
		}
		const size_t offset = schema ? 1 : 0;
		if (keys.size() != offset + 2 || keys[offset] != "formatVersion" || keys[offset + 1] != "effects")
		{
			return nullptr;
		}
		const auto* version = root.Find("formatVersion");
		const auto* entries = root.Find("effects");
		if (!version || !version->Is_Number() || version->Was_FloatingPointToken() || version->Get_Number() != 1.0 ||
			!entries || !entries->Is_Array())
		{
			return nullptr;
		}
		return entries;
	}

	// 저작 루트 기준 경로와 연출 ID를 검사한다. 모든 행이 통과할 때만 두 출력 목록을 함께 교체한다.
	// 호출 위치 · Loading_EffectCatalog.cpp의 EffectCatalogSource::Stage_SourceDirectAuthoredCatalog
	// StagedSources의 값을 출력 참조 OutSources로 옮긴다.
	static bool Parse_Document(
		string_view text,
		const std::filesystem::path& authoredRoot,
		DOCUMENT_SOURCES& outSources,
		SCREEN_OVERLAYS& outScreenOverlays,
		string& status);
};
NS_END
NS_END
