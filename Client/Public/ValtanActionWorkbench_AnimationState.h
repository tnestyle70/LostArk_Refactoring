#pragma once

#include "Client_StdDefines.h"
#include "Animation_Tool.h"
#include "CompositionResourceTree.h"

NS_BEGIN(Client)

// 시퀀스 검색 결과와 선택은 패턴 편집 세션마다 보관한다. 적용 명령은 원래 Animation·Balance 소유자에게 전달한다.
// ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Render_SequenceBrowser에서 filterDirty·filterQuery 필드에 값을 기록한다.
// ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Reload_AnimationSequences에서 selectedStableId·sequences 값을 읽는다.
struct VALTAN_ANIMATION_PANEL_STATE final
{
	vector<CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW> sequences;
	vector<size_t> filteredIndices;
	COMPOSITION_RESOURCE_TREE_NODE resourceTree;
	vector<string> displayLabels;
	string filterQuery;
	bool filterDirty = true;
	bool loadAttempted = false;
	string selectedStableId;
	int32_t selectedSkillId = -1;
	int32_t selectedIndex = -1;
	string sourceServerPatternId;
	string status;
};
NS_END
