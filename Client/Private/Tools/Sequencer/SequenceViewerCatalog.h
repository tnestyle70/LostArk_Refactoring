#pragma once

#include "Shared_Macros.h"
#include "SequenceViewerCommands.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)
class CActionWorkbenchSessions;

// 목록용 stable ID·표시 이름·관련 실행 대상을 소유한다. vector index를 Server identity로 보내지 않는다.
// SequenceViewerPanel.cpp의 CSequenceViewerPanel::Execute에서 id 값을 읽는다.
struct SEQUENCE_VIEWER_ROW
{
	int kind = 0; // trigger, 월드 시퀀스, 보스 패턴의 종류 값이다.
	string id, name, location, action, sequenceId, related, error;
	float3_t position{};
	bool enabled = true, hasPosition = false;
};

// 두 아레나의 저작·게시 목록을 종류별로 교체한다. 한 종류가 로드에 실패하면 그 종류의 기존 행을 유지한다.
class CSequenceViewerCatalog final
{
public:
	// 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Refresh
	void Reload(ISequenceViewerCommands& commands, CActionWorkbenchSessions& workbenches);

	// 직접 호출 · CSequenceViewerPanel::Execute(SequenceViewerPanel.cpp)
	// area를 인덱스로 사용해 m_SequenceViewerRows의 해당 항목을 반환한다.
	const vector<SEQUENCE_VIEWER_ROW>& Rows(int area) const
	{
		return m_SequenceViewerRows[area];
	}

	// 직접 호출 · CSequenceViewerPanel::Render_Tools(SequenceViewerPanel.cpp)
	// area를 인덱스로 사용해 m_SequenceViewerLoadStatus의 해당 항목을 반환한다.
	const string& Status(int area) const
	{
		return m_SequenceViewerLoadStatus[area];
	}
	// 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Render_Tools (반환값을 query에 저장)
	static string SearchText(string value);

	static const char* const AREAS[2];
	static const char* const AREA_NAMES[2];

private:
	// 두 영역은 번호로 바로 접근하지만 영역마다 행 수는 다르다. Reload가 한 영역의 후보 행을 모두 읽고 그 영역의 vector만 교체한다.
	array<vector<SEQUENCE_VIEWER_ROW>, 2> m_SequenceViewerRows;
	array<string, 2> m_SequenceViewerLoadStatus;
};

NS_END
