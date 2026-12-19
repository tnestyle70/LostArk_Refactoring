#pragma once
#include "../../../Shared/Public/Shared_Macros.h"
#include "../../Build/Tool_Defines.h"
#include "Engine_Defines.h"
#include "Sound/Sound_Manager.h"
NS_BEGIN(Engine)
class CGameInstance
{
public: /* Get · 호출자에게 돌려주는 결과는 instance이다. */
	static CGameInstance& Get()
	{
		static CGameInstance instance;
		return instance;
	} /* Apply_SoundCategoryVolume · 사용자 설정 검사가 음량 변경을 전달할 수 있도록 둔 오디오 엔진의 무동작 대역이다. */
	void Apply_SoundCategoryVolume(SOUND_CATEGORY, float)
	{
	} /* Set_SoundMuteOnFocusLoss · 사용자 설정 검사가 창 포커스에 따른 음소거 요청을 제출할 수 있도록 마련한 무동작 대역이다. */
	void Set_SoundMuteOnFocusLoss(bool)
	{
	}
};
NS_END
