#include "GuideAIDocument.h"
#include "Client_StdDefines.h"
#include "ToolProcessRunner.h"
#include "ProjectDataRoot.h"
#include <locale>

NS_BEGIN(Client)
NS_BEGIN(GuideJson)
// 호출 위치 · GuideJson::String
// field 조건을 만족하는 경우 *field를 반환한다. 그 밖에는 empty를 반환한다.
const J& Field(const J& value, const char* name)
{
	static const J empty;
	const auto* field = value.Find(name);

	return field ? *field : empty;
}
// 대표 호출 위치 · GuideAITool.cpp의 Choose
// name로 지정한 JSON 값을 문자열 형식으로 읽는다.
string String(const J& value, const char* name)
{
	const auto& field = Field(value, name);

	return field.Is_String() ? field.Get_String() : string{};
}
// 대표 호출 위치 · GuideAITool.cpp의 EditNumber
// field가 JSON 숫자인 경우 field.Get_Number()를 반환한다. 그 밖에는 fallback를 반환한다.
double Number(const J& value, const char* name, double fallback)
{
	const auto& field = Field(value, name);

	return field.Is_Number() ? field.Get_Number() : fallback;
}
// 대표 호출 위치 · GuideAITool.cpp의 EditBool
// field.Is_Boolean() 조건을 만족하는 경우 field.Get_Boolean()를 반환한다. 그 밖에는 fallback를 반환한다.
bool Boolean(const J& value, const char* name, bool fallback)
{
	const auto& field = Field(value, name);

	return field.Is_Boolean() ? field.Get_Boolean() : fallback;
}
// 대표 호출 위치 · GuideAITool.cpp의 Choose
// 안내 AI 문서의 JSON 객체 필드를 복사해 name에 지정한 값을 추가 또는 교체하고 새 객체를 원본 위치에 반영한다.
void Set(J& value, const char* name, J field)
{
	auto fields = value.Get_Object();
	fields[name] = std::move(field);
	value = J::Object(std::move(fields));
}
NS_END
using namespace GuideJson;
CGuideAIDocument::~CGuideAIDocument()
{
	if (m_Process)
	{
		CloseHandle(m_Process);
	}
}

// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Open
// Is_Busy 검사를 통과한 경우 또는 Is_Dirty 검사를 통과한 경우 false를 반환한다. candidate의 내용을 m_LoadCandidate로 이동해 보관한다. Read_Source에 candidate를 인자로 전달한다.
bool CGuideAIDocument::Load()
{
	if (Is_Busy() || Is_Dirty())
	{
		m_Status = "Save the current draft before Load. Existing draft preserved.";
		return false;
	}

	J candidate;

	// 판단 1. m_LoadCandidate 갱신에 필요한 candidate의 조건을 먼저 확인한다. !Read_Source(candidate)인 경우에는 false를 반환한다.
	if (!Read_Source(candidate))
	{
		return false;
	}

	m_LoadCandidate = std::move(candidate);

	return Start(L"Validate");
}

// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
// 문서를 불러온 상태에서만 Save 작업을 시작하고 실행을 시작했는지 반환한다.
bool CGuideAIDocument::Start_Save()
{
	return m_Loaded && Start(L"Save");
}

// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
// Is_Dirty 검사를 통과한 경우 false를 반환한다. Read_Source에 current를 인자로 전달한다.
bool CGuideAIDocument::Start_Publish()
{
	if (Is_Dirty())
	{
		m_Status = "Save the Guide draft before Publish.";
		return false;
	}

	J current;

	// 판단 1. Start 호출은 Read_Source 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Source(current) || Serialize(current) != Serialize(m_Baseline))
	{
		m_Status = "Guide source changed since Load. Load its latest saved version before Publish.";
		return false;
	}

	return m_Loaded && Start(L"Publish");
}

// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Update
// 가이드 AI 트랜잭션의 자식 프로세스 종료를 확인해 상태·로그를 읽고 핸들을 정리한다. 결과에 따라 원본 또는 게시 리비전을 다시 읽고 초안 상태를 갱신한다.
void CGuideAIDocument::Poll()
{
	if (!m_Process || WaitForSingleObject(m_Process, 0) != WAIT_OBJECT_0)
	{
		return;
	}

	DWORD exitCode = 1;

	GetExitCodeProcess(m_Process, &exitCode);
	CloseHandle(m_Process);
	m_Process = nullptr;
	ifstream log(m_LogPath, std::ios::binary);
	const string details{std::istreambuf_iterator<char>(log), {}};
	const auto mode = m_Mode;
	error_code ec;
	std::filesystem::remove(m_BaselinePath, ec);
	std::filesystem::remove(m_DraftPath, ec);

	if (exitCode != 0)
	{
		m_Status = "Guide transaction failed; draft preserved. " + details;
		return;
	}

	if (mode == L"Validate")
	{
		J current;

		// 판단 1. m_Draft 갱신은 Read_Source 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (!Read_Source(current) || Serialize(current) != Serialize(m_LoadCandidate))
		{
			m_Status = "Guide sources changed during Load validation. Previous draft preserved; retry Load.";
			return;
		}

		m_Draft = std::move(current);
		m_Baseline = m_Draft;
		m_Loaded = true;
		Read_PublishedRevision();
		m_Status = "Guide source loaded and validated. Save changes source; Publish installs the saved revision.";
	}
	else if (mode == L"Save")
	{
		m_Baseline = m_Draft;
		(void)Load();
	}
	else
	{
		Read_PublishedRevision();
		m_Status = "Guide published. Server must reload/restart to consume the new revision.";
	}
}

// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
// 저장본을 불러온 경우 현재 초안과 기준 문서의 직렬화 결과가 다른지 확인한다.
bool CGuideAIDocument::Is_Dirty() const
{
	return m_Loaded && Serialize(m_Draft) != Serialize(m_Baseline);
}

DATA_JSON_VALUE& CGuideAIDocument::Draft()
{
	return m_Draft;
}

void CGuideAIDocument::Set_Status(string value)
{
	m_Status = std::move(value);
}

// 대표 호출 위치 · CGuideAIDocument::Poll
// 현재 문서를 시스템 로캘과 무관한 숫자 표기로 직렬화해 저장·변경 비교에 사용할 문자열을 만든다.
string CGuideAIDocument::Serialize(const J& value)
{
	// 판단 1. 객체의 첫 항목 앞에는 쉼표를 쓰지 않는다. 다음 키부터 구분자를 넣어 빈 객체와 여러 항목을 같은 방식으로 직렬화한다.
	ostringstream out;
	out.imbue(std::locale::classic());
	out << std::setprecision(17);

	const auto write = [&](const auto& self, const J& item) -> void
	{
		switch (item.Get_Type())
		{
		case DATA_JSON_TYPE::NULL_VALUE:
			out << "null";
			break;
		case DATA_JSON_TYPE::BOOLEAN:
			out << (item.Get_Boolean() ? "true" : "false");
			break;
		case DATA_JSON_TYPE::NUMBER:
			out << item.Get_Number();
			break;
		case DATA_JSON_TYPE::STRING:
			out << '"' << CDataJson::Escape(item.Get_String()) << '"';
			break;
		case DATA_JSON_TYPE::ARRAY:
			out << '[';
			for (size_t i = 0; i < item.Get_Array().size(); ++i)
			{
				if (i)
				{
					out << ',';
				}

				self(self, item.Get_Array()[i]);
			}
			out << ']';
			break;
		case DATA_JSON_TYPE::OBJECT:
			out << '{';
			{
				bool first = true;

				for (const auto& [key, child] : item.Get_Object())
				{
					if (!first)
					{
						out << ',';
					}

					first = false;
					out << '"' << CDataJson::Escape(key) << "\":";
					self(self, child);
				}
			}
			out << '}';
			break;
		}
	};

	write(write, value);

	return out.str();
}

// 대표 호출 위치 · CGuideAIDocument::Read_Source
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
bool CGuideAIDocument::Read(const std::filesystem::path& path, J& value, string& status)
{
	error_code ec;
	const auto length = std::filesystem::file_size(path, ec);

	// 판단 1. CGuideAITool::Import_BernStart에서 이 반환값을 받으면 Set_Status 단계를 실행한다.
	if (ec || length > 4u * 1024u * 1024u)
	{
		status = "Guide source is missing or exceeds 4 MiB: " + path.filename().string();
		return false;
	}

	ifstream input(path, std::ios::binary);
	string bytes{std::istreambuf_iterator<char>(input), {}};

	if (!input || bytes.size() != length)
	{
		status = "Guide source changed while reading.";
		return false;
	}

	return CDataJson::Parse(bytes, value, status) && value.Is_Object();
}

// 대표 호출 위치 · CGuideAIDocument::Load
// Is_Busy 검사를 통과한 경우 false를 반환한다. mode 값을 m_Mode에 기록한다.
bool CGuideAIDocument::Start(const wchar_t* mode)
{
	if (Is_Busy())
	{
		return false;
	}

	const auto root = CProjectDataRoot::Get().parent_path();

	const auto script = root / L"Tools/GuidePipeline/Publish-Guide.ps1";

	// 판단 1. m_LogPath 갱신에 필요한 filesystem의 조건을 먼저 확인한다. !std::filesystem::exists(script)인 경우에는 false를
	// 반환한다.
	if (!std::filesystem::exists(script))
	{
		m_Status = "Guide publisher script is missing.";
		return false;
	}

	wchar_t temp[MAX_PATH]{};

	if (!GetTempPathW(MAX_PATH, temp))
	{
		return false;
	}

	const wstring tag =
		L"LostArkGuide." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());

	m_LogPath = std::filesystem::path(temp) / (tag + L".log");
	m_BaselinePath = std::filesystem::path(temp) / (tag + L".baseline.json");
	m_DraftPath = std::filesystem::path(temp) / (tag + L".draft.json");

	if (wstring(mode) == L"Save")
	{
		ofstream before(m_BaselinePath, std::ios::binary), after(m_DraftPath, std::ios::binary);
		before << Serialize(m_Baseline);
		after << Serialize(m_Draft);
		before.flush();
		after.flush();

		if (!before || !after)
		{
			m_Status = "Could not stage Guide save. Draft preserved.";
			return false;
		}
	}

	wchar_t system[MAX_PATH]{};

	GetSystemDirectoryW(system, MAX_PATH);

	const auto executable = std::filesystem::path(system) / L"WindowsPowerShell/v1.0/powershell.exe";
	wstring command = L"\"" + executable.wstring() + L"\" -NoProfile -ExecutionPolicy Bypass -File \"" +
					  script.wstring() + L"\" -RepositoryRoot \"" + root.wstring() + L"\" -Mode " + mode;

	if (wstring(mode) == L"Save")
	{
		command +=
			L" -BaselinePath \"" + m_BaselinePath.wstring() + L"\" -DraftPath \"" + m_DraftPath.wstring() + L"\"";
	}

	Client::CToolProcessRunner runner;

	if (runner.Open_Log(m_LogPath.c_str(), FILE_SHARE_READ | FILE_SHARE_WRITE, CREATE_ALWAYS) !=
		Client::TOOL_PROCESS_LOG_STATUS::READY)
	{
		m_Status = "Guide publisher log could not be opened.";
		return false;
	}

	const auto process = runner.Start(command, root.c_str(), executable.c_str(), true);

	if (!process.hProcess)
	{
		m_Status = "Guide publisher could not start; draft preserved.";
		return false;
	}

	m_Process = process.hProcess;
	m_Mode = mode;
	m_Status = "Guide validation and transaction running...";

	return true;
}

// 대표 호출 위치 · CGuideAIDocument::Load
// value에서 "formatVersion" 필드를 찾아 해당 값으로 저작 문서를 구성한다.
bool CGuideAIDocument::Read_Source(J& candidate)
{
	const pair<const char*, const char*> files[] = {
		{"catalog", "GuideCatalog.json"},
		{"placement", "DimensionMaster/Placement.json"},
		{"prompts", "DimensionMaster/Prompts.json"},
		{"triggers", "DimensionMaster/Triggers.json"},
		{"combat", "DimensionMaster/Combat.json"}};
	J::OBJECT values;

	for (const auto& [key, file] : files)
	{
		J value;

		if (!Read(CProjectDataRoot::Resolve(std::filesystem::path("Guide") / file), value, m_Status))
		{
			return false;
		}

		// 판단 1. 여러 파일을 한 카탈로그로 모으므로 읽기 성공만으로 병합할 수 없다. 각 소스가 기대한 schema를 사용하는지 먼저 확인한다.
		if (String(value, "schema") != string("lostark.guide-") + key || Number(value, "formatVersion") != 1)
		{
			m_Status = "Guide schema mismatch. Previous document preserved.";
			return false;
		}

		values[key] = std::move(value);
	}

	candidate = J::Object(std::move(values));

	if (!Field(Field(candidate, "catalog"), "categories").Is_Array() ||
		Field(Field(candidate, "catalog"), "categories").Get_Array().empty() ||
		!Field(Field(candidate, "prompts"), "prompts").Is_Array() ||
		!Field(Field(candidate, "triggers"), "triggers").Is_Array() ||
		!Field(Field(candidate, "combat"), "combos").Is_Array() ||
		!Field(Field(candidate, "combat"), "commands").Is_Array())
	{
		m_Status = "Guide document collections are invalid. Previous draft preserved.";
		return false;
	}

	return true;
}

// 호출 위치 · CGuideAIDocument::Poll
// published에서 "revision" 필드를 찾아 해당 값으로 저작 문서를 구성한다.
void CGuideAIDocument::Read_PublishedRevision()
{
	J published;
	string ignored;

	m_PublishedRevision = Read(
							  CProjectDataRoot::Get().parent_path() / "Client/Bin/DataFiles/Guide/Guide.runtime.json",
							  published,
							  ignored) &&
								  String(published, "schema") == "lostark.guide-runtime"
							  ? static_cast<uint64_t>(Number(published, "revision"))
							  : 0;
}

NS_END
