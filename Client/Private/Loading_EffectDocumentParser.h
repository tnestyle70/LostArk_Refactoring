#pragma once
#include "Client_StdDefines.h"
#include "DataJsonFwd.h"

NS_BEGIN(Client)

struct EFFECT_DOCUMENT_DESC;

// 저작 JSON의 버전별 필드와 선택 키를 검사한 뒤 정상 문서만 전달한다.
class CEffectDocumentParser final
{
public:
	// 호출 위치 · Loading_EffectDocumentCodec.cpp의 CEffectDocumentCodec::Parse
	static bool Parse_Document(string_view Json, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError);
	// 호출 위치 · Loading_EffectDocumentCodec.cpp의 CEffectDocumentCodec::Parse_Value
	static bool Parse_Value(const DATA_JSON_VALUE& Root, EFFECT_DOCUMENT_DESC& OutDocument, string& strOutError);
	// 호출 위치 · Loading_EffectDocumentCodec.cpp의 CEffectDocumentCodec::Serialize
	static string Write_Document(const EFFECT_DOCUMENT_DESC& Document);

private:
	// 각 reader는 이번 Parse_Value의 지역 후보만 변경한다.
	static bool Parse_OwnerControls(const DATA_JSON_VALUE& Root, EFFECT_DOCUMENT_DESC& Staged, string& strOutError);
	static bool Parse_SourceModelPreview(
		const DATA_JSON_VALUE& Root, EFFECT_DOCUMENT_DESC& Staged, string& strOutError);
	static bool Parse_ModelCues(
		const DATA_JSON_VALUE& Root, EFFECT_DOCUMENT_DESC& Staged, string& strOutError, bool bSourceContract);
	static bool Parse_Elements(
		const DATA_JSON_VALUE& Elements,
		EFFECT_DOCUMENT_DESC& Staged,
		string& strOutError,
		unsigned iSourceVersion,
		bool bSourceContract,
		bool bRuntimeExtensionDocument);
	static void Write_ModelCues(
		ostringstream& Output, const EFFECT_DOCUMENT_DESC& Document, unsigned iSerializedVersion);
	static void Write_RuntimeExtensions(
		ostringstream& Output, const EFFECT_DOCUMENT_DESC& Document, unsigned iSerializedVersion);
	static void Write_Elements(
		ostringstream& Output, const EFFECT_DOCUMENT_DESC& Document, unsigned iSerializedVersion, bool bSourceContract);
};
NS_END
