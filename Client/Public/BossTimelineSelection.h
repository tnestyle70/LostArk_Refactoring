#pragma once

#include "Client_StdDefines.h"
#include "CompositionWorkbenchTypes.h"

NS_BEGIN(Client)

enum class BOSS_TIMELINE_KIND : uint8_t
{
	PATTERN,
	BUNDLE,
	FOLDER,
	BINGO_PARENT
};

// Boss Tool과 시퀀서의 프레임이 다르므로 pointer 대신 관문·종류·원본 stable ID를 값으로 전한다.
// ValtanBossTool.cpp의 CValtanBossTool::Render_Timeline에서 참조하는 자료형이다.
struct BOSS_TIMELINE_SELECTION final
{
	COMPOSITION_WORKBENCH_BOSS boss;
	BOSS_TIMELINE_KIND kind;
	string id;
};
NS_END
