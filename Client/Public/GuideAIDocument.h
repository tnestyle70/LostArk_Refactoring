#pragma once

#include "Client_StdDefines.h"
#include "DataJson.h"

NS_BEGIN(Client)

// Source-only editing. Save and Publish run the same strict Guide domain validator.
class CGuideAIDocument final
{
public:
	~CGuideAIDocument();

public:
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Open
	bool Load();
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	bool Start_Save();
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	bool Start_Publish();
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Update
	void Poll();
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Update
	// m_Process 값이 nullptr와 다른지 확인한다.
	bool Is_Busy() const
	{
		return m_Process != nullptr;
	}
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Open
	// 현재 m_Loaded 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Loaded() const
	{
		return m_Loaded;
	}
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	bool Is_Dirty() const;
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	// m_PublishedRevision에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	uint64_t Published_Revision() const
	{
		return m_PublishedRevision;
	}
	// 소유 객체의 m_Draft에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	DATA_JSON_VALUE& Draft();
	// 소유 객체의 m_Draft에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const DATA_JSON_VALUE& Draft() const
	{
		return m_Draft;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CGuideAITool::Render(GuideAITool.cpp)
	const string& Status() const
	{
		return m_Status;
	}
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render_Combos
	// 가이드 AI 문서의 현재 작업 상태 문구를 value로 교체한다. 문자열의 저장 공간은 문서가 넘겨받는다.
	void Set_Status(string value);
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render_BoxEditor
	static string Serialize(const DATA_JSON_VALUE& value);
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Import_BernStart
	static bool Read(const std::filesystem::path& path, DATA_JSON_VALUE& value, string& status);

private:
	bool Start(const wchar_t* mode);
	bool Read_Source(DATA_JSON_VALUE& candidate);
	void Read_PublishedRevision();
	DATA_JSON_VALUE m_Baseline, m_Draft, m_LoadCandidate;
	bool m_Loaded = false;
	uint64_t m_PublishedRevision = 0;
	HANDLE m_Process = nullptr;
	std::filesystem::path m_LogPath, m_BaselinePath, m_DraftPath;
	wstring m_Mode;
	string m_Status;

};
NS_BEGIN(GuideJson)
using J = DATA_JSON_VALUE;
const J& Field(const J& value, const char* name);
// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
string String(const J& value, const char* name);
// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render_Prompts
double Number(const J& value, const char* name, double fallback = 0.);
// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render_Combos
bool Boolean(const J& value, const char* name, bool fallback = false);
// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
void Set(J& value, const char* name, J field);
NS_END
NS_END
