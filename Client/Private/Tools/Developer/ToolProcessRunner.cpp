#include "ToolProcessRunner.h"
#include "Client_StdDefines.h"
#include <new>

// 다른 편집 도구가 같은 시점에 연 로그를 상속하지 않도록 이번 자식의 두 핸들만 허용한다.
// 속성 목록은 생성 호출이 끝날 때까지 유지하고, 초기화된 목록만 해제한다.
// 호출 위치 · CToolProcessRunner::Start
static Client::TOOL_PROCESS_START_RESULT Start_Child(
	wstring& command,
	const wchar_t* pDirectory,
	const wchar_t* pExecutable,
	HANDLE hInput,
	HANDLE hOutput,
	bool bHideWindow)
{
	STARTUPINFOEXW startup{};
	startup.StartupInfo.cb = sizeof(STARTUPINFOW);
	DWORD flags = CREATE_NO_WINDOW;
	const bool bRedirect = hOutput != INVALID_HANDLE_VALUE;
	unique_ptr<unsigned char[]> storage;
	using AttributeList = std::remove_pointer_t<LPPROC_THREAD_ATTRIBUTE_LIST>;
	unique_ptr<AttributeList, decltype(&DeleteProcThreadAttributeList)> attributes(
		nullptr,
		DeleteProcThreadAttributeList);
	HANDLE handles[] = {hInput, hOutput};

	if (bRedirect)
	{
		SIZE_T size = 0;

		InitializeProcThreadAttributeList(nullptr, 1, 0, &size);

		if (size == 0)
		{
			return {nullptr, GetLastError()};
		}

		storage.reset(new (std::nothrow) unsigned char[size]);

		if (!storage)
		{
			return {nullptr, ERROR_NOT_ENOUGH_MEMORY};
		}

		auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.get());

		// 판단 1. attributes.reset도 list를 사용하므로 먼저 InitializeProcThreadAttributeList의 결과를 확인한다. 실패 경로의 결과는
		// {nullptr, GetLastError()}이다.
		if (!InitializeProcThreadAttributeList(list, 1, 0, &size))
		{
			return {nullptr, GetLastError()};
		}

		attributes.reset(list);

		if (!UpdateProcThreadAttribute(
				list,
				0,
				PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
				handles,
				sizeof(handles),
				nullptr,
				nullptr))
		{
			return {nullptr, GetLastError()};
		}

		startup.lpAttributeList = list;
		startup.StartupInfo.cb = sizeof(startup);
		startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		startup.StartupInfo.hStdInput = hInput;
		startup.StartupInfo.hStdOutput = hOutput;
		startup.StartupInfo.hStdError = hOutput;
		flags |= EXTENDED_STARTUPINFO_PRESENT;
	}

	if (bHideWindow)
	{
		startup.StartupInfo.dwFlags |= STARTF_USESHOWWINDOW;
		startup.StartupInfo.wShowWindow = SW_HIDE;
	}

	PROCESS_INFORMATION process{};

	if (!CreateProcessW(
			pExecutable,
			command.data(),
			nullptr,
			nullptr,
			bRedirect,
			flags,
			nullptr,
			pDirectory,
			&startup.StartupInfo,
			&process))
	{
		return {nullptr, GetLastError()};
	}

	CloseHandle(process.hThread);

	return {process.hProcess, ERROR_SUCCESS};
}

NS_BEGIN(Client)
CToolProcessRunner::~CToolProcessRunner()
{
	Close_Log();
}

// 대표 호출 위치 · GuideAIDocument.cpp의 CGuideAIDocument::Start
Client::TOOL_PROCESS_LOG_STATUS CToolProcessRunner::Open_Log(
	const wchar_t* pPath, DWORD iShare, DWORD iCreation, DWORD iAttributes)
{
	Close_Log();
	m_iLogError = ERROR_SUCCESS;
	SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};

	m_hOutput = CreateFileW(pPath, GENERIC_WRITE, iShare, &security, iCreation, iAttributes, nullptr);

	if (m_hOutput == INVALID_HANDLE_VALUE)
	{
		m_iLogError = GetLastError();
		return TOOL_PROCESS_LOG_STATUS::OUTPUT_FAILED;
	}

	m_hInput = CreateFileW(
		L"NUL",
		GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE,
		&security,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	// 판단 1. 입력 m_hInput == INVALID_HANDLE_VALUE에 대응하는 반환값은 TOOL_PROCESS_LOG_STATUS::INPUT_FAILED이다. 이
	// 조건을 통과하지 않은 입력에는 TOOL_PROCESS_LOG_STATUS::READY를 사용한다.
	if (m_hInput == INVALID_HANDLE_VALUE)
	{
		m_iLogError = GetLastError();
		Close_Log();
		return TOOL_PROCESS_LOG_STATUS::INPUT_FAILED;
	}

	return TOOL_PROCESS_LOG_STATUS::READY;
}

// 대표 호출 위치 · CToolProcessRunner::Start
void CToolProcessRunner::Close_Log()
{
	// 판단 1. 자식 프로세스에 사용한 입력·출력 핸들을 각각 닫고 두 값을 모두 무효 핸들로 되돌려 중복 해제를 막는다.
	if (m_hInput != INVALID_HANDLE_VALUE)
	{
		CloseHandle(m_hInput);
	}

	if (m_hOutput != INVALID_HANDLE_VALUE)
	{
		CloseHandle(m_hOutput);
	}

	m_hInput = INVALID_HANDLE_VALUE;
	m_hOutput = INVALID_HANDLE_VALUE;
}

// 대표 호출 위치 · GuideAIDocument.cpp의 CGuideAIDocument::Start
Client::TOOL_PROCESS_START_RESULT CToolProcessRunner::Start(
	wstring command, const wchar_t* pDirectory, const wchar_t* pExecutable, bool bHideWindow)
{
	if (m_iLogError != ERROR_SUCCESS)
	{
		return {nullptr, m_iLogError};
	}

	const auto result = Start_Child(command, pDirectory, pExecutable, m_hInput, m_hOutput, bHideWindow);

	Close_Log();

	return result;
}

NS_END
