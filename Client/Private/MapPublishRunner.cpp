#include "MapPublishRunner.h"
#include "ToolProcessRunner.h"

//게시 스크립트가 있는 프로젝트 루트를 찾는다.
#include "ProjectDataRoot.h"
#include <cctype>

//명령행에 들어갈 Area ID를 영숫자와 _, ., -로 제한한다.
// 호출 위치 · CMapPublishRunner::Start
static bool_t Is_PublisherAreaId(const string& areaId)
{
	return !areaId.empty() && std::all_of(
								  areaId.begin(),
								  areaId.end(),
								  [](const unsigned char character)
								  {
									  return 0 != std::isalnum(character) || '_' == character || '.' == character ||
											 '-' == character;
								  });
}

NS_BEGIN(Client)

//추적 HANDLE만 해제한다. 이미 시작한 publisher는 자체 작업을 마친다.

CMapPublishRunner::~CMapPublishRunner()
{
	if (nullptr != m_hProcess)
	{
		CloseHandle(m_hProcess);
	}
}

// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Save
bool_t CMapPublishRunner::Start(const string& areaId, const string& scope, const wstring& logTag, string& outStatus)
{
	if (nullptr != m_hProcess)
	{
		outStatus = "A publish is already running for " + m_AreaId + ".";
		return false;
	}

	if (!Is_PublisherAreaId(areaId) ||
		("Area" != scope && "WorldSequences" != scope && "Lights" != scope && "Placements" != scope))
	{
		outStatus = "Publish rejected: invalid Area id or scope.";
		return false;
	}

	//현재 Data 루트의 형제 Tools에서 정식 게시 스크립트를 찾는다.
	const std::filesystem::path root = CProjectDataRoot::Get().parent_path();

	const std::filesystem::path script = root / L"Tools/MapPipeline/Publish-MapAuthoring.ps1";
	error_code error;

	// 판단 1. Open_Log 호출에 필요한 filesystem의 조건을 먼저 확인한다. !std::filesystem::is_regular_file(script, error)
	// || error인 경우에는 false를 반환한다.
	if (!std::filesystem::is_regular_file(script, error) || error)
	{
		outStatus = "Publish failed to start: publisher script is missing: " + script.string();
		return false;
	}

	//자식의 출력은 로그로, 입력은 NUL로 연결한다. 시작 실패 시 준비한 HANDLE을 닫는다.
	wchar_t temporary[MAX_PATH]{};

	if (!GetTempPathW(MAX_PATH, temporary))
	{
		outStatus = "Publish failed to start: log folder is unavailable.";
		return false;
	}

	const std::filesystem::path logPath =
		std::filesystem::path(temporary) /
		(L"LostArk-" + logTag + L"-" + std::to_wstring(GetCurrentProcessId()) + L".log");
	Client::CToolProcessRunner runner;
	const auto logStatus = runner.Open_Log(logPath.c_str(), FILE_SHARE_READ, CREATE_ALWAYS);

	// 판단 2. Client::TOOL_PROCESS_LOG_STATUS인 경우의 반환값은 false이다. 다른 상태에서 사용하는 Start 호출까지 진행하지 않는다.
	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::OUTPUT_FAILED)
	{
		outStatus = "Publish failed to start: cannot create log " + logPath.string();
		return false;
	}

	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::INPUT_FAILED)
	{
		outStatus = "Publish failed to start: cannot prepare standard input.";
		return false;
	}

	//검증한 Area·scope만 인자로 넘기고 별도 콘솔 창 없이 실행한다.
	wstring command = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + script.wstring() +
					  L"\" -AreaId " + wstring(areaId.begin(), areaId.end()) + L" -Scope " +
					  wstring(scope.begin(), scope.end()) + L" -Mode Publish";
	const auto process = runner.Start(command, root.c_str());

	if (!process.hProcess)
	{
		outStatus =
			"Publish failed to start: cannot start powershell (Windows error " + std::to_string(process.iError) + ").";
		return false;
	}

	m_hProcess = process.hProcess;
	m_AreaId = areaId;
	m_Scope = scope;
	m_LogPath = logPath;
	outStatus = "Publishing " + areaId + " (" + scope + "). Log: " + logPath.string();

	return true;
}

//저작 도구의 매 프레임 호출에서 사용한다. UI 스레드를 기다리게 하지 않는다.
// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Poll_PlacementPublish
bool_t CMapPublishRunner::Poll(bool_t& outSucceeded, uint32_t& outExitCode)
{
	if (nullptr == m_hProcess || WAIT_TIMEOUT == WaitForSingleObject(m_hProcess, 0))
	{
		return false;
	}

	DWORD code = 1u;

	GetExitCodeProcess(m_hProcess, &code);
	CloseHandle(m_hProcess);
	m_hProcess = nullptr;
	outExitCode = static_cast<uint32_t>(code);
	outSucceeded = 0u == code;

	return true;
}

NS_END
