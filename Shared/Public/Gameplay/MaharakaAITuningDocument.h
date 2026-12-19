#pragma once

#include "Shared_Defines.h"
#include "Network/PacketMessages.h"
#include <iosfwd>

NS_BEGIN(LostArk::Shared::MaharakaAI)

// 워터팡 에디터와 서버 시작 로더가 같은 키·타입·범위를 검사한다. 실패 시 호출자의 이전 설정을 보존한다.
string Read_SourceBytes(istream& input);
MAHARAKA_AI_TUNING Parse_Source(const string& text);
string Serialize_Source(const MAHARAKA_AI_TUNING& tuning);

// 저장 후 다른 편집기가 바꾼 필드는 유지한다. 같은 필드를 다른 값으로 수정했으면 필드명을 담아 실패한다.
MAHARAKA_AI_TUNING Merge_Source(
	const MAHARAKA_AI_TUNING& baseline, const MAHARAKA_AI_TUNING& draft, const MAHARAKA_AI_TUNING& current);
NS_END
