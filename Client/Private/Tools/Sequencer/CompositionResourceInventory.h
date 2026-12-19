#pragma once

#include "Shared_Macros.h"

NS_BEGIN(Client)
class CAnimation_Tool;
class CKoukuCompositionWorkbench;
class CRenderingProfileService;
class CLightResourceCatalog;
class CSequencerAnimationBrowser;

NS_BEGIN(CompositionResourceInventory)
// DevTool이 Refresh 요청을 소비하면 실행한다. 파일·서비스의 ID 목록을 읽고 열린 문서의 표시 캐시를 갱신한다.
void Refresh_Presentation(
	CKoukuCompositionWorkbench& workbench, CRenderingProfileService& profiles, CLightResourceCatalog& lights);
void Refresh_Animations(
	CAnimation_Tool& animation, CKoukuCompositionWorkbench& workbench, CSequencerAnimationBrowser* browser);
NS_END
NS_END
