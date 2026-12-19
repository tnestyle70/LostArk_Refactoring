// 저장본의 정식 Publish와 클릭 시점 draft의 임시 실행 준비를 서로 다른 process로 관리한다.
// 실제 build-domain transaction·Server admission은 기존 script와 BossTool이 소유한다.
#include "KoukuSaydonActionWorkbench.h"
#include "ToolProcessRunner.h"
#include "KoukuSaydonPatternTestService.h"
#include "Level_KoukuSaydonArena.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include "NetworkManager.h"

#include <Windows.h>

NS_BEGIN(Client)

static string Read_PublishDiagnosticTail(const std::filesystem::path& Path)
{
	// 판단 1. 완료 후 UI 진단에 사용할 마지막 4096 byte만 읽는다. 로그가 없으면 빈 진단이며 process
	// 결과와 구분한다.
	constexpr std::streamoff MAX_TAIL_BYTES = 4096;
	ifstream Input(Path, std::ios::binary);

	if (!Input)
	{
		return {};
	}

	Input.seekg(0, std::ios::end);

	const std::streamoff iSize = Input.tellg();

	if (iSize > MAX_TAIL_BYTES)
	{
		Input.seekg(iSize - MAX_TAIL_BYTES, std::ios::beg);
	}
	else
	{
		Input.seekg(0, std::ios::beg);
	}

	return {std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
}

static bool_t Reject_DraftPreparation(string& strStatus, string& strOutStatus, const string& strReason)
{
	strOutStatus = strStatus = strReason;
	return false;
}

static void Clear_DraftPlayRequest(
	bool_t& bReady,
	KOUKU_DRAFT_PLAY_REQUEST& Request,
	string& strStatus,
	const std::filesystem::path& Directory,
	const string& strReason)
{
	bReady = false;
	Request = {};
	strStatus = strReason + " Log: " + (Directory / L"prepare.log").string();
}

// 크기 상한을 확인하고 정확한 길이만 읽는다. 읽는 동안 파일 길이가 달라졌어도 결과를 채택하지 않는다.
static string Read_DraftOutput(const std::filesystem::path& Directory, const wchar_t* pName, const uint64_t iLimit)
{
	const auto Path = Directory / pName;
	error_code Error;
	const auto iSize = std::filesystem::file_size(Path, Error);

	if (Error || !iSize || iSize > iLimit)
	{
		throw std::runtime_error("Missing or oversized draft output: " + Path.string());
	}

	ifstream Input(Path, std::ios::binary);
	string strBytes(static_cast<size_t>(iSize), '\0');
	Input.read(strBytes.data(), static_cast<std::streamsize>(iSize));

	if (!Input || Input.peek() != std::char_traits<char>::eof())
	{
		throw std::runtime_error("Draft output changed while reading.");
	}

	return strBytes;
}

// Pattern pane의 명시 Publish가 호출한다. 저장 완료·freshness·중복 실행을 확인한 뒤 정본 build-domain 소유자를 숨김 실행한다.
// input/output handle은 CreateProcess 뒤 부모에서 닫고 process 관찰 handle만 세션이 계속 소유한다.
bool_t CKoukuSaydonActionWorkbench::Publish_AllPatterns(string& strOutStatus)
{
	if (m_bSequenceWorkspace)
	{
		strOutStatus = m_strStatus = "The Sequencer workspace supports local preview and Save only.";
		return false;
	}

	if (!Has_Composition() || Is_Dirty() || !m_DraftEditor.Source().Is_Fresh())
	{
		strOutStatus = "Save all Composition changes before Publish All Patterns; reload if the saved source changed.";
		m_strStatus = strOutStatus;
		return false;
	}

	if (nullptr != m_hPublishProcess)
	{
		strOutStatus = "A KoukuSaydon Product publisher is already running or still observed.";
		m_strStatus = strOutStatus;
		return false;
	}

	error_code Error;
	const std::filesystem::path ProjectRoot =
		std::filesystem::weakly_canonical(CProjectDataRoot::Get().parent_path(), Error);

	const std::filesystem::path Script = ProjectRoot / L"Tools" / L"Build" / L"Invoke-BuildDomainOwner.ps1";
	const std::filesystem::path DiagnosticDirectory = ProjectRoot / L"out" / L"KoukuSaydon";

	if (Error || ProjectRoot.empty() || !std::filesystem::is_regular_file(Script, Error) || Error)
	{
		strOutStatus = "The canonical KoukuSaydon Product publisher could not be resolved.";
		m_strStatus = strOutStatus;
		return false;
	}

	array<wchar_t, MAX_PATH> SystemDirectory{};
	const UINT iSystemLength = GetSystemDirectoryW(SystemDirectory.data(), static_cast<UINT>(SystemDirectory.size()));
	const std::filesystem::path PowerShell =
		iSystemLength && iSystemLength < SystemDirectory.size()
			? std::filesystem::path(SystemDirectory.data()) / L"WindowsPowerShell" / L"v1.0" / L"powershell.exe"
			: std::filesystem::path{};

	if (PowerShell.empty() || !std::filesystem::is_regular_file(PowerShell, Error) || Error)
	{
		strOutStatus = m_strStatus = "The Windows PowerShell executable for Product publish could not be resolved.";
		return false;
	}

	std::filesystem::create_directories(DiagnosticDirectory, Error);

	if (Error)
	{
		strOutStatus = "The KoukuSaydon publish diagnostic directory could not be created.";
		m_strStatus = strOutStatus;
		return false;
	}

	m_PublishDiagnosticPath =
		DiagnosticDirectory / (L"KoukuSaydonComposition." + std::to_wstring(GetCurrentProcessId()) + L"." +
								  std::to_wstring(GetTickCount64()) + L".publish.log");

	CToolProcessRunner Runner;
	const auto eLogStatus =
		Runner.Open_Log(m_PublishDiagnosticPath.c_str(), FILE_SHARE_READ | FILE_SHARE_DELETE, CREATE_NEW);

	if (eLogStatus == TOOL_PROCESS_LOG_STATUS::OUTPUT_FAILED)
	{
		strOutStatus = "Could not create the preserved KoukuSaydon publish log.";
		m_strStatus = strOutStatus;
		return false;
	}

	if (eLogStatus == TOOL_PROCESS_LOG_STATUS::INPUT_FAILED)
	{
		strOutStatus = "Could not create the KoukuSaydon publisher input handle.";
		m_strStatus = strOutStatus;
		return false;
	}

	// 판단 1. 게시 도구에는 저장한 쿠크 원본의 리비전을 함께 넘긴다.
	// 게시 과정에서 어느 저장본과 대조할지 명령에 고정해 둔다.
	const wstring strCommand = L"\"" + PowerShell.wstring() +
							   L"\" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" +
							   Script.wstring() + L"\" -Owner KoukuSaydon " + L"-ExpectedKoukuSaydonSourceRevision " +
							   std::to_wstring(m_DraftEditor.Read().iRevision);
	const auto Process = Runner.Start(strCommand, ProjectRoot.c_str(), PowerShell.c_str(), true);

	if (!Process.hProcess)
	{
		strOutStatus = "Could not start the KoukuSaydon Product publisher (Win32 " + std::to_string(Process.iError) +
					   "): " + PowerShell.string() + ". Preserved log: " + m_PublishDiagnosticPath.string();
		ofstream strDiagnostic(m_PublishDiagnosticPath, std::ios::binary | std::ios::app);

		if (strDiagnostic)
		{
			strDiagnostic << strOutStatus << '\n';
		}

		m_strStatus = strOutStatus;
		return false;
	}

	m_hPublishProcess = Process.hProcess;
	m_iPublishStartedAtMilliseconds = GetTickCount64();
	strOutStatus =
		"Publishing saved Patterns and Kouku world placements. Timeline editing remains available; Save and another Publish must wait for completion.";
	m_strStatus = strOutStatus;

	return true;
}

// MainApp background tick이 0 ms wait로 종료만 확인한다. UI를 막지 않고, 관찰 실패 시 handle을 유지해 중복 게시를 막는다.
void CKoukuSaydonActionWorkbench::Poll_PublishProcess()
{
	if (nullptr == m_hPublishProcess)
	{
		return;
	}

	const HANDLE hProcess = static_cast<HANDLE>(m_hPublishProcess);
	const DWORD iWait = WaitForSingleObject(hProcess, 0u);

	// 판단 1. 60초는 강제 종료 시간이 아니다. 진행 중 진단만 바꾸고 transaction의 완료/rollback을 계속 기다린다.
	if (WAIT_TIMEOUT == iWait)
	{
		if (GetTickCount64() - m_iPublishStartedAtMilliseconds >= 60000u &&
			m_strStatus.find("still running") == string::npos)
		{
			m_strStatus =
				"KoukuSaydon Product publish is still running. Timeline editing remains available; Save waits for the atomic domain transaction to finish.";
		}

		return;
	}

	if (WAIT_OBJECT_0 != iWait)
	{
		m_strStatus =
			"KoukuSaydon publisher observation failed; no second publisher will start while this handle remains live.";
		return;
	}

	DWORD iExitCode = 1u;
	const bool_t bExitKnown = FALSE != GetExitCodeProcess(hProcess, &iExitCode);

	CloseHandle(hProcess);
	m_hPublishProcess = nullptr;

	const string strDiagnostic = Read_PublishDiagnosticTail(m_PublishDiagnosticPath);

	// 판단 2. 게시 파일 성공은 실행 중 Server 메모리 교체가 아니다. 제품 목록 refresh edge만 MainApp으로 보낸다.
	if (bExitKnown && 0u == iExitCode)
	{
		m_bProductInventoryRefreshRequested = true;
		m_strStatus =
			"Published saved Patterns. The next Complete Play admits this revision on the Server; a running replay keeps its original revision. F1 shows unavailable items with their reasons. World placement edits still require a Server restart.";

		if (Is_Dirty())
		{
			m_strStatus += " Edits made during publish are still unsaved. Save and Publish again to include them.";
		}

		return;
	}

	m_strStatus =
		"Publish All Patterns failed. Previous runtime data is retained unless the log reports a rollback failure. Use Publish All Patterns to retry";

	if (bExitKnown)
	{
		m_strStatus += " with exit code " + std::to_string(iExitCode);
	}

	m_strStatus += ". Preserved log: " + m_PublishDiagnosticPath.string();

	if (!strDiagnostic.empty())
	{
		m_strStatus += "\n" + strDiagnostic;
	}
}

// Play 클릭이 고정한 문서를 임시 디렉터리에 직렬화하고 projection script를 실행한다.

// 저작 source와 정식 runtime은 변경하지 않는다. 모든 준비가 끝나기 전까지 Server Play 요청으로 소비할 수 없다.
bool_t CKoukuSaydonActionWorkbench::Start_DraftPlayPreparation(
	KOUKU_DRAFT_PLAY_REQUEST Request, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Snapshot, string& strStatus)
{
	// Debug/Release가 같은 불변 draft를 projection하고 Server 승인 뒤에만 재생한다.
	if (m_hDraftPlayProcess || m_bDraftPlayReady)
	{
		return Reject_DraftPreparation(m_strStatus, strStatus, "A draft playback snapshot is already being prepared.");
	}

	if (!CNetworkManager::Get().Is_Connected() || !CLevel_KoukuSaydonArena::Get_Active())
	{
		return Reject_DraftPreparation(
			m_strStatus,
			strStatus,
			"Enter the connected KoukuSaydon arena before Server preview.");
	}

	error_code Error;
	const auto Root = std::filesystem::weakly_canonical(CProjectDataRoot::Get().parent_path(), Error);

	const auto Script = Root / L"Tools/KoukuSaydonPipeline/Prepare-KoukuDraftPlay.ps1";

	if (Error || !std::filesystem::is_regular_file(Script, Error))
	{
		return Reject_DraftPreparation(m_strStatus, strStatus, "Draft playback compiler is unavailable.");
	}

	array<wchar_t, MAX_PATH> SystemDirectory{};
	const auto iLength = GetSystemDirectoryW(SystemDirectory.data(), static_cast<UINT>(SystemDirectory.size()));

	if (!iLength || iLength >= SystemDirectory.size())
	{
		return Reject_DraftPreparation(m_strStatus, strStatus, "Windows PowerShell could not be resolved.");
	}

	const auto PowerShell = std::filesystem::path(SystemDirectory.data()) / L"WindowsPowerShell/v1.0/powershell.exe";
	const auto Directory =
		Root / L"out/KoukuSaydon" /
		(L"draft-play-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));

	std::filesystem::create_directories(Directory, Error);

	if (Error)
	{
		return Reject_DraftPreparation(
			m_strStatus,
			strStatus,
			"The temporary draft playback directory could not be created.");
	}

	// 각 클릭마다 고유 디렉터리를 사용하여 진행 중 UI 편집과 다른 실행의 결과가 섞이지 않게 한다.
	const auto Source = Directory / L"snapshot.json";
	{
		const auto strBytes = CKoukuSaydonCompositionDocument::Serialize(Snapshot);
		ofstream Output(Source, std::ios::binary | std::ios::trunc);
		Output.write(strBytes.data(), static_cast<std::streamsize>(strBytes.size()));
		Output.close();

		if (!Output)
		{
			return Reject_DraftPreparation(
				m_strStatus,
				strStatus,
				"Could not write the immutable draft playback snapshot.");
		}
	}
	const auto Log = Directory / L"prepare.log";
	CToolProcessRunner Runner;
	const auto eLogStatus = Runner.Open_Log(Log.c_str(), FILE_SHARE_READ | FILE_SHARE_DELETE, CREATE_NEW);

	if (eLogStatus == TOOL_PROCESS_LOG_STATUS::OUTPUT_FAILED)
	{
		return Reject_DraftPreparation(m_strStatus, strStatus, "Could not create the draft preparation log.");
	}

	if (eLogStatus == TOOL_PROCESS_LOG_STATUS::INPUT_FAILED)
	{
		return Reject_DraftPreparation(m_strStatus, strStatus, "Could not create draft compiler input.");
	}

	// 판단 1. command 인자에 넣을 stable ID는 저작 식별자 문자만 허용한다. shell 의미가 있는 문자는 준비 전에 거부한다.
	if (Request.strTargetId.empty() ||
		Request.strTargetId.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") !=
			string::npos)
	{
		Runner.Close_Log();
		return Reject_DraftPreparation(m_strStatus, strStatus, "Draft playback target is not a valid stable ID.");
	}

	const wstring strTargetId(Request.strTargetId.begin(), Request.strTargetId.end());
	const auto strCommand = L"\"" + PowerShell.wstring() +
							L"\" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" +
							Script.wstring() + L"\" -RepoRoot \"" + Root.wstring() + L"\" -SourcePath \"" +
							Source.wstring() + L"\" -OutputDirectory \"" + Directory.wstring() + L"\" " +
							(Request.bBundle ? L"-BundleId \"" : L"-PatternId \"") + strTargetId + L"\"";
	const auto Process = Runner.Start(strCommand, Root.c_str(), PowerShell.c_str(), true);

	if (!Process.hProcess)
	{
		return Reject_DraftPreparation(
			m_strStatus,
			strStatus,
			"Could not start draft playback preparation (Win32 " + std::to_string(Process.iError) + ").");
	}

	m_hDraftPlayProcess = Process.hProcess;
	m_DraftPlayDirectory = Directory;
	m_DraftPlayRequest = std::move(Request);
	m_bDraftPlayCancelled = false;
	m_bDraftPlayReady = false;
	m_bServerPlayPreparationPending = true;
	strStatus = m_strStatus =
		"Validating the current draft for Server preview. Editing may continue; this click keeps its original values.";

	return true;
}

// 외부 준비 종료 뒤 취소/월드 세대/출력 크기/target·revision을 확인한다. 세 파일을 모두 읽은 뒤에만 ready로 공개한다.
void CKoukuSaydonActionWorkbench::Poll_DraftPlayProcess()
{
	if (!m_hDraftPlayProcess)
	{
		return;
	}

	DWORD iExitCode = STILL_ACTIVE;

	if (!GetExitCodeProcess(static_cast<HANDLE>(m_hDraftPlayProcess), &iExitCode))
	{
		iExitCode = ERROR_GEN_FAILURE;
	}

	if (iExitCode == STILL_ACTIVE)
	{
		return;
	}

	CloseHandle(static_cast<HANDLE>(m_hDraftPlayProcess));
	m_hDraftPlayProcess = nullptr;
	m_bServerPlayPreparationPending = false;

	if (m_bDraftPlayCancelled)
	{
		Clear_DraftPlayRequest(
			m_bDraftPlayReady,
			m_DraftPlayRequest,
			m_strStatus,
			m_DraftPlayDirectory,
			"Draft playback preparation cancelled.");
		return;
	}

	if (iExitCode != 0u)
	{
		Clear_DraftPlayRequest(
			m_bDraftPlayReady,
			m_DraftPlayRequest,
			m_strStatus,
			m_DraftPlayDirectory,
			"Draft playback validation failed: " + Read_PublishDiagnosticTail(m_DraftPlayDirectory / L"prepare.log"));
		return;
	}

	// 판단 1. 접속이 바뀐 뒤 오래된 월드의 projection으로 실행을 요청할 수 없게 generation을 비교한다.
	if (!CNetworkManager::Get().Is_Connected() ||
		CNetworkManager::Get().Get_WorldInboundGeneration() != m_DraftPlayRequest.iWorldGeneration)
	{
		Clear_DraftPlayRequest(
			m_bDraftPlayReady,
			m_DraftPlayRequest,
			m_strStatus,
			m_DraftPlayDirectory,
			"The connected world changed while the draft was being prepared. Start playback again.");
		return;
	}

	try
	{
		auto strRows = Read_DraftOutput(m_DraftPlayDirectory, L"gameplay.rows", 16u * 1024u * 1024u);
		auto strPresentation = Read_DraftOutput(m_DraftPlayDirectory, L"presentation.json", 64u * 1024u * 1024u);
		auto strEncounter = Read_DraftOutput(m_DraftPlayDirectory, L"encounter.json", 64u * 1024u * 1024u);
		DATA_JSON_VALUE Admission;
		string strReason;

		if (!CDataJson::Parse(
				Read_DraftOutput(m_DraftPlayDirectory, L"admission.json", 1024u * 1024u),
				Admission,
				strReason) ||
			!Admission.Is_Object())
		{
			throw std::runtime_error("Invalid draft admission: " + strReason);
		}

		const auto* pTarget = Admission.Find("targetId");
		const auto* pRevision = Admission.Find("sourceRevision");

		if (!pTarget || !pTarget->Is_String() || pTarget->Get_String() != m_DraftPlayRequest.strTargetId ||
			!pRevision || !pRevision->Is_Number() || pRevision->Get_Number() != m_DraftPlayRequest.iSourceRevision)
		{
			throw std::runtime_error("Draft compiler returned a different target or source revision.");
		}

		// admission까지 검증한 뒤 요청이 bytes를 소유한다. 일부 파일만 준비된 상태는 ready로 내보내지 않는다.
		m_DraftPlayRequest.GameplayRows = std::move(strRows);
		m_DraftPlayRequest.PresentationJson = std::move(strPresentation);
		m_DraftPlayRequest.EncounterJson = std::move(strEncounter);
		m_bDraftPlayReady = true;
		m_bServerPlayPreparationPending = true;
		m_strStatus = "Draft validated. Preparing its Gate and resources before Server admission.";
	}
	catch (const exception& Error)
	{
		Clear_DraftPlayRequest(m_bDraftPlayReady, m_DraftPlayRequest, m_strStatus, m_DraftPlayDirectory, Error.what());
	}
}

// MainApp이 ready 결과를 BossTool로 넘기도록 한 번 꺼낸다. 준비 중 추가 편집이 있어도 클릭 snapshot은 유지한다.
// draft generation 차이는 실행 거부가 아니라 자동 Pattern 선택 추적 보류에 사용한다.
bool_t CKoukuSaydonActionWorkbench::Consume_DraftServerPlayRequest(KOUKU_DRAFT_PLAY_REQUEST& Request)
{
	if (!m_bDraftPlayReady || m_bSequenceWorkspace)
	{
		return false;
	}

	Request = std::move(m_DraftPlayRequest);
	m_DraftPlayRequest = {};
	m_bDraftPlayReady = false;
	m_iServerFollowDraftGeneration = Request.iDraftGeneration;
	m_strServerFollowRootPatternId = Request.bBundle ? string{} : Request.strTargetId;
	m_strServerFollowLivePatternId.clear();
	m_iServerFollowPreviousRequest = CKoukuSaydonPatternTestService::Get().Get_Snapshot().iRequestSequence;
	// 판단 1. 서버로 보낼 초안을 만든 뒤 사용자가 다시 편집했을 수 있다.
	// 세대가 달라졌다면 요청은 전달하되 그 실행의 응답으로 현재 편집 선택을 따라 바꾸지 않는다.
	m_bServerSelectionFollowSuspended = Get_DraftGeneration() != Request.iDraftGeneration;

	return true;
}

// 취소는 결과 채택을 막는다. 이미 실행 중인 compiler는 강제 종료하지 않고 poll에서 종료 결과를 버린다.
void CKoukuSaydonActionWorkbench::Cancel_DraftPlayPreparation()
{
	m_bDraftPlayCancelled = true;
	m_bDraftPlayReady = false;
	m_DraftPlayRequest = {};
	m_bServerPlayPreparationPending = m_hDraftPlayProcess != nullptr;
	m_strStatus = "Draft playback cancelled; temporary compiler output will be discarded.";
}

NS_END
