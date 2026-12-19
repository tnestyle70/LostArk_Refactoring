#pragma once

#include "Client_StdDefines.h"

// Movie 소유자의 검사 콜백을 사용하는 월드 오브젝트 검사 패널의 표시 상태와 렌더링 계약을 선언한다.

#include "ClassMovieInspection.h"

NS_BEGIN(Client)

// Only panel preferences live here. Selection, visibility and drafts belong to Movie.
class CClassMovieInspector final
{
public:
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_ClassMovieControls
	void Render(
		const CLASS_MOVIE_INSPECTION_CALLBACKS& callbacks,
		const string& classId,
		bool loop,
		bool unappliedRowDraft = false);

private:
	array<char, 192> m_Search{};
	bool m_VisibleAtCursorOnly = false;
	bool m_ShowDeleted = true;
	string m_Status;
};
NS_END
