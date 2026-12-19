#pragma once
#include "../../../Shared/Public/Shared_Macros.h"
#include "../../Build/Tool_Defines.h"
#include "Engine_Defines.h"
// 테스트에서 사용하는 렌더 설정 사본이다. 적용 코드가 읽는 감마·블룸·색 필터·텍스처 단계를 한 설정으로 전달한다.
NS_BEGIN(Engine) /* RENDER_QUALITY_SETTINGS · 사용자 설정 하네스가 감마·후처리·텍스처 품질 값을 전달할 때 쓰는 엔진 설정의 테스트 대역이다. */
struct RENDER_QUALITY_SETTINGS
{
	float fGamma = 2.2f;
	bool bBloomEnabled = true, bFXAAEnabled = true, bSSAOEnabled = true;
	int iColorFilterType = 0;
	float fColorFilterStrength = 0;
	uint32_t iTextureMinMip = 0u;
};
NS_END
