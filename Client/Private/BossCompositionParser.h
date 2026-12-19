#pragma once

#include "Client_StdDefines.h"
#include "DataJsonFwd.h"

NS_BEGIN(Client)

class CBossCompositionDocument;
class CArenaSequencerDocument;

// 게시된 두 descriptor의 원본 참조ㆍ트랙ㆍ종류별 payload를 검증한다.
// 소유 문서의 Load는 파일 I/O를 수행하고 파서는 전체 검사에 성공한 후보만 결과로 넘긴다.
class CBossCompositionParser final
{
public:
	// 호출 위치 · BossCompositionDocument.cpp의 CBossCompositionDocument::Load
	// staged의 값을 출력 참조 outDocument로 옮긴다.
	static bool Parse_Boss(const DATA_JSON_VALUE& root, CBossCompositionDocument& outDocument, string& outStatus);
	// 호출 위치 · BossCompositionDocument.cpp의 CArenaSequencerDocument::Load
	// staged의 값을 출력 참조 outDocument로 옮긴다.
	static bool Parse_Arena(const DATA_JSON_VALUE& root, CArenaSequencerDocument& outDocument, string& outStatus);
};
NS_END
