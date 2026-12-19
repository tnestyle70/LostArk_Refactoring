#pragma once

#include "Client_StdDefines.h"
#include <winsock2.h>
#include <windows.h>

NS_BEGIN(Client)

enum class TOOL_PROCESS_LOG_STATUS : uint8_t
{
	READY,
	OUTPUT_FAILED,
	INPUT_FAILED
};

// CToolProcessRunner::Start가 돌려주는 자식 프로세스 시작 결과다. 성공 시 프로세스 핸들, 실패 시 Win32 오류를 호출 측에 전달한다.
struct TOOL_PROCESS_START_RESULT
{
	HANDLE hProcess = nullptr;
	DWORD iError = ERROR_SUCCESS;
};

// 편집 도구 하나가 한 자식을 시작할 동안만 로그와 표준 입력을 소유한다.
// 성공한 프로세스 핸들은 호출 도구가 받아 완료·시간 초과·재시도 시점을 정한다.
class CToolProcessRunner final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CToolProcessRunner& operator=(const CToolProcessRunner&) = delete;
	// CToolProcessRunner의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CToolProcessRunner() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CToolProcessRunner(const CToolProcessRunner&) = delete;
	~CToolProcessRunner();

	// 도메인은 로그의 경로·공유·생성 정책을 지정하고 어느 준비 단계가 실패했는지 확인한다.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Start_Publish (반환값을 logStatus에 저장)
	TOOL_PROCESS_LOG_STATUS Open_Log(
		const wchar_t* pPath, DWORD iShare, DWORD iCreation, DWORD iAttributes = FILE_ATTRIBUTE_NORMAL);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::LaunchPipelineProcess
	// 이 객체에 저장된 m_iLogError 값을 반환한다.
	DWORD Get_LogError() const
	{
		return m_iLogError;
	}
	// 호출 위치 · KoukuSaydonActionWorkbench_Publish.cpp의 CKoukuSaydonActionWorkbench::Start_DraftPlayPreparation
	void Close_Log();

	// 쓰기 가능한 명령줄을 소유한다. 실행 파일을 지정하면 Windows가 그 파일을 직접 시작한다.
	// 로그를 열었으면 입력과 출력만 상속하며 시작 성공·실패 양쪽에서 부모 사본을 닫는다.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Start_Publish (반환값을 process에 저장)
	TOOL_PROCESS_START_RESULT Start(
		wstring command, const wchar_t* pDirectory, const wchar_t* pExecutable = nullptr, bool bHideWindow = false);

private:
	HANDLE m_hOutput = INVALID_HANDLE_VALUE;
	HANDLE m_hInput = INVALID_HANDLE_VALUE;
	DWORD m_iLogError = ERROR_SUCCESS;

};
NS_END
