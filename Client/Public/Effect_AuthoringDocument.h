#pragma once

#include "Client_StdDefines.h"
#include "EffectDataFormat.h"

NS_BEGIN(Client)

// 한 그룹의 초안 이동을 먼저 검증한다. 실패하면 원래 요소와 추종 요소 위치를 보존한다.
bool_t Try_ApplyEffectMasterGroupTranslation(
	EFFECT_DOCUMENT_DESC& Document, const EFFECT_ELEMENT_DESC& DraftMaster, string& strOutError);

// 편집 가능한 요소 필드만 교체하고 저장 ID와 실행 핸들의 소유권은 유지한다.
void Apply_EffectElementDetailDraft(EFFECT_ELEMENT_DESC& Target, const EFFECT_ELEMENT_DESC& Draft);

NS_END
