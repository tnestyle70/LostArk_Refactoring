#pragma once

//Win32 HANDLE과 Client 공통 타입을 사용한다. Windows보다 Winsock2를 먼저 읽는다.
#include "Client_Defines.h"
#include "Engine_Defines.h"

//게시 로그 경로와 Area·scope 문자열을 보관한다.

NS_BEGIN(Client)

//맵 저작 도구가 publisher를 별도 프로세스로 실행하고 종료 결과를 조회한다.
//실행 데이터 교체·rollback은 publisher가 맡는다. 소멸 시 HANDLE만 닫고 작업을 강제 종료하지 않는다.
class CMapPublishRunner final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CMapPublishRunner& operator=(const CMapPublishRunner&) = delete;
	// CMapPublishRunner의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CMapPublishRunner() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CMapPublishRunner(const CMapPublishRunner&) = delete;
	~CMapPublishRunner();

	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar
	// nullptr 값이 m_hProcess와 다른지 확인한다.
	bool_t Is_Running() const
	{
		return nullptr != m_hProcess;
	}
	//반환 참조는 이 객체가 소유한다. 다음 Start에서 값이 바뀔 수 있다.
	// 직접 호출 · CMapPlacementEditSession::Poll_Publish(MapPlacementEditSession.cpp)
	const string& Get_AreaId() const
	{
		return m_AreaId;
	}
	// 소유 객체의 m_Scope에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_Scope() const
	{
		return m_Scope;
	}
	// 소유 객체의 m_LogPath에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapPlacementEditSession::Poll_Publish(MapPlacementEditSession.cpp)
	const std::filesystem::path& Get_LogPath() const
	{
		return m_LogPath;
	}

	//Area·scope를 검증해 한 작업을 시작한다. 호출자는 도구별 logTag로 로그 이름을 구분한다.
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Save
	bool_t Start(const string& areaId, const string& scope, const wstring& logTag, string& outStatus);
	//대기 없이 상태를 확인한다. 종료를 수거한 호출에서만 true와 exit code를 돌려준다.
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Poll_PlacementPublish
	bool_t Poll(bool_t& outSucceeded, uint32_t& outExitCode);

private:
	//Start가 얻고 Poll 또는 소멸자가 닫는다. null이면 추적 중인 작업이 없다.
	HANDLE m_hProcess = nullptr;
	string m_AreaId;
	string m_Scope;
	std::filesystem::path m_LogPath;

};

NS_END
