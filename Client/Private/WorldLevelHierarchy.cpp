#include "WorldLevelHierarchy.h"
#include "Client_StdDefines.h"
#include "DataJson.h"

static constexpr size_t MaximumFolders = 4096u;
static constexpr size_t MaximumAssignments = 131072u;
static constexpr size_t MaximumBytes = 16u * 1024u * 1024u;
static constexpr size_t MaximumUndo = 64u;
using Folder = Client::CWorldLevelHierarchy::FOLDER;
using Json = Client::DATA_JSON_VALUE;

// 대표 호출 위치 · CWorldLevelHierarchy::Validate (text에 folder.id 전달)
// text의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool StableId(const string& text)
{
	return !text.empty() && text.size() <= 128u &&
		   std::all_of(
			   text.begin(),
			   text.end(),
			   [](unsigned char c)
			   {
				   return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
						  c == '-' || c == '.';
			   });
}

// 대표 호출 위치 · CWorldLevelHierarchy::Validate (text에 folder.name 전달)
// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다.
static bool DisplayText(const string& text, size_t maximum)
{
	return !text.empty() && text.size() <= maximum &&
		   std::none_of(
			   text.begin(),
			   text.end(),
			   [](unsigned char c)
			   {
				   return c < 0x20u || c == 0x7fu;
			   }) &&
		   std::any_of(
			   text.begin(),
			   text.end(),
			   [](unsigned char c)
			   {
				   return c != ' ';
			   }) &&
		   MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0) >
			   0;
}

// 호출 위치 · CWorldLevelHierarchy::Parse
static bool Shape(const Json& value, initializer_list<const char*> fields)
{
	// 판단 1. fields의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
	if (!value.Is_Object() || value.Get_Object().size() != fields.size())
	{
		return false;
	}

	return std::all_of(
		fields.begin(),
		fields.end(),
		[&](const char* field)
		{
			return value.Find(field) != nullptr;
		});
}

// 호출 위치 · CWorldLevelHierarchy::Parse (out에 folder.id 전달)
// field로 지정한 JSON 값을 문자열 형식으로 읽는다. 해석된 결과는 out에 기록한다.
static bool StringField(const Json& value, const char* field, string& out)
{
	const auto* member = value.Find(field);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 member의 JSON 형식을 먼저 확인한다.
	if (!member || !member->Is_String())
	{
		return false;
	}

	out = member->Get_String();

	return true;
}

// 대표 호출 위치 · CWorldLevelHierarchy::Load
// path 경로를 바이너리 스트림 input으로 열어 읽는다. 읽은 데이터를 exists에 기록한다.
static bool ReadSource(const std::filesystem::path& path, bool& exists, string& bytes, string& status)
{
	error_code error;
	exists = std::filesystem::exists(path, error);

	if (error)
	{
		status = "Hierarchy source cannot be inspected: " + error.message();
		return false;
	}

	bytes.clear();

	if (!exists)
	{
		return true;
	}

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!std::filesystem::is_regular_file(path, error) || error)
	{
		status = "Hierarchy source is not a regular file.";
		return false;
	}

	const auto size = std::filesystem::file_size(path, error);

	if (error || size > MaximumBytes)
	{
		status = "Hierarchy source cannot be read or exceeds 16 MiB.";
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		status = "Hierarchy source cannot be opened.";
		return false;
	}

	bytes.resize(static_cast<size_t>(size));
	input.read(bytes.data(), static_cast<std::streamsize>(size));

	if (input.gcount() != static_cast<std::streamsize>(size) || input.bad() ||
		input.peek() != std::char_traits<char>::eof())
	{
		status = "Hierarchy source changed while reading; existing draft preserved.";
		return false;
	}

	return true;
}

// CWorldLevelHierarchy::Save에서 지역 선언에 쓰는 형식이다.
struct WriterLease final
{
	// 호출 위치 · CWorldLevelHierarchy::Save
	// 계층 문서 옆에 배타적인 .writer.lock 파일을 새로 열어 동시 작성을 차단한다. 핸들을 닫으면 파일이 제거되며 열 수 없으면 false다.
	bool Open(const std::filesystem::path& path)
	{
		const auto lock = path.wstring() + L".writer.lock";
		handle = CreateFileW(
			lock.c_str(),
			GENERIC_READ | GENERIC_WRITE,
			0,
			nullptr,
			CREATE_NEW,
			FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
			nullptr);

		return handle != INVALID_HANDLE_VALUE;
	}
	HANDLE handle = INVALID_HANDLE_VALUE;

public:
	// 객체의 수명이 끝날 때 handle에 CloseHandle 적용으로 획득한 자원을 정리한다.
	~WriterLease()
	{
		if (handle != INVALID_HANDLE_VALUE)
		{
			CloseHandle(handle);
		}
	}
};

// 대표 호출 위치 · CWorldLevelHierarchy::Save (반환값을 suffix에 저장)
// 현재 시각·프로세스 ID·원자적 일련번호를 조합해 같은 프로세스나 동시 저장 간 임시 파일명이 겹치지 않게 한다.
static string UniqueSuffix()
{
	static atomic<uint64_t> serial{0u};
	FILETIME time{};

	GetSystemTimeAsFileTime(&time);

	const auto ticks = (uint64_t(time.dwHighDateTime) << 32u) | time.dwLowDateTime;

	return "." + std::to_string(GetCurrentProcessId()) + "." + std::to_string(ticks) + "." + std::to_string(++serial);
}

// WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Save에서 owned 필드에 값을 기록한다.
// WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Save에서 path 값을 읽는다.
struct TemporaryFile final
{
	// 호출 위치 · CWorldLevelHierarchy::Save
	// handle 값이 INVALID_HANDLE_VALUE와 같은 경우 false를 반환한다. WriteFile에 handle, bytes.data(), &written를 인자로 전달한다.
	bool Write(const string& bytes)
	{
		const HANDLE handle =
			CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

		// 판단 1. WriteFile 호출에 필요한 handle의 조건을 먼저 확인한다. handle == INVALID_HANDLE_VALUE인 경우에는 false를 반환한다.
		if (handle == INVALID_HANDLE_VALUE)
		{
			return false;
		}

		owned = true;
		DWORD written = 0u;
		const bool success = WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
							 written == bytes.size() && FlushFileBuffers(handle);
		const bool closed = CloseHandle(handle) != FALSE;

		return success && closed;
	}
	std::filesystem::path path;
	bool owned = false;

public:
	~TemporaryFile()
	{
		// 판단 1. 임시 파일을 소유한 경우에만 범위를 벗어날 때 해당 파일을 제거한다. 정리 오류를 예외로 전달하지 않는다.
		if (owned)
		{
			error_code ignored;
			std::filesystem::remove(path, ignored);
		}
	}
};

// 대표 호출 위치 · CWorldLevelHierarchy::Merge (반환값을 before에 저장)
// folders에서 id 값이 id와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static const Folder* Find_Folder(const vector<Folder>& folders, const string& id)
{
	const auto found = std::find_if(
		folders.begin(),
		folders.end(),
		[&](const auto& folder)
		{
			return folder.id == id;
		});

	return found == folders.end() ? nullptr : &*found;
}

// 로컬 값이 기준과 같으면 디스크 값을 채택하고 디스크가 기준 또는 로컬과 같으면 로컬 값을 채택한다. 양쪽이 다르게 변하면 충돌로 반환한다.
// 직접 호출 위치 · CWorldLevelHierarchy::Merge(WorldLevelHierarchy.cpp).
template <class Value>
static bool MergeValue(
	const optional<Value>& before,
	const optional<Value>& local,
	const optional<Value>& disk,
	optional<Value>& result)
{
	if (local == before)
	{
		result = disk;
	}
	else if (disk == before || local == disk)
	{
		result = local;
	}
	else
	{
		return false;
	}

	return true;
}

NS_BEGIN(Client)
// bytes의 내용을 m_BaselineBytes로 이동해 보관한다. 입력 path와 exists, bytes를 ReadSource에 전달한다.
bool CWorldLevelHierarchy::Load(const std::filesystem::path& path, const string& areaId, string& status)
{
	// 판단 1. m_Path 갱신에 필요한 path의 조건을 먼저 확인한다. path.empty() || !StableId(areaId)인 경우에는 false를 반환한다.
	if (path.empty() || !StableId(areaId))
	{
		status = "Hierarchy path or Area ID is invalid; existing draft preserved.";
		return false;
	}

	bool exists = false;
	string bytes;
	STATE staged;

	if (!ReadSource(path, exists, bytes, status) || (exists && !Parse(bytes, areaId, staged, status)))
	{
		return false;
	}

	m_Path = path;
	m_AreaId = areaId;
	m_BaselineBytes = std::move(bytes);
	m_Draft = staged;
	m_Baseline = std::move(staged);
	m_BaselineExists = exists;
	m_Loaded = true;
	m_Dirty = false;
	m_Undo.clear();
	m_Redo.clear();
	m_Selection = {};
	status = exists ? "World hierarchy loaded." : "No saved World hierarchy; a new empty hierarchy is ready.";

	return true;
}

// staged.path에 준비한 파일을 m_Path 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
bool CWorldLevelHierarchy::Save(string& status)
{
	if (!m_Loaded)
	{
		status = "Load an Area hierarchy first.";
		return false;
	}

	if (!Validate(m_Draft, status))
	{
		return false;
	}

	error_code error;

	if (!m_Path.parent_path().empty())
	{
		std::filesystem::create_directories(m_Path.parent_path(), error);
	}

	if (error)
	{
		status = "Hierarchy directory could not be created; draft preserved.";
		return false;
	}

	WriterLease lease;

	if (!lease.Open(m_Path))
	{
		status =
			"Another writer owns this hierarchy or its lock is unavailable; retry after it finishes. Draft preserved.";
		return false;
	}

	bool diskExists = false;
	string diskBytes;

	// 판단 1. Parse도 diskBytes를 사용하므로 먼저 ReadSource의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ReadSource(m_Path, diskExists, diskBytes, status))
	{
		return false;
	}

	if (m_BaselineExists && !diskExists)
	{
		status = "Hierarchy was deleted on disk; draft preserved. Reload explicitly before recreating it.";
		return false;
	}

	STATE disk, merged;

	if (diskExists && !Parse(diskBytes, m_AreaId, disk, status))
	{
		return false;
	}

	if (!Merge(m_Baseline, m_Draft, disk, merged, status))
	{
		return false;
	}

	const auto bytes = Serialize(merged, m_AreaId);

	if (bytes.size() > MaximumBytes)
	{
		status = "Hierarchy save exceeds 16 MiB; draft preserved.";
		return false;
	}

	STATE verified;

	if (!Parse(bytes, m_AreaId, verified, status) || verified != merged)
	{
		status = "Hierarchy serialization verification failed; draft preserved.";
		return false;
	}

	if (diskBytes != bytes || !diskExists)
	{
		const auto suffix = UniqueSuffix();
		const wstring wideSuffix(suffix.begin(), suffix.end());
		TemporaryFile staged{m_Path.wstring() + wideSuffix + L".stage"};

		if (!staged.Write(bytes))
		{
			status = "Hierarchy staging write failed; draft and disk preserved.";
			return false;
		}

		bool latestExists = false;
		string latestBytes;

		if (!ReadSource(m_Path, latestExists, latestBytes, status))
		{
			return false;
		}

		if (latestExists != diskExists || latestBytes != diskBytes)
		{
			status =
				"Hierarchy changed immediately before replacement; draft preserved. Retry Save to merge the latest source.";
			return false;
		}

		TemporaryFile backup{m_Path.wstring() + wideSuffix + L".rollback"};
		bool replaced = false;

		if (diskExists)
		{
			// ReplaceFile creates a rollback copy as part of the atomic commit.
			replaced = ReplaceFileW(
						   m_Path.c_str(),
						   staged.path.c_str(),
						   backup.path.c_str(),
						   REPLACEFILE_WRITE_THROUGH,
						   nullptr,
						   nullptr) != FALSE;

			// A failed replacement may retain a recovery file; never delete it.
			if (replaced)
			{
				backup.owned = true;
			}
		}
		else
		{
			// No REPLACE_EXISTING: a concurrent creator must not be overwritten.
			replaced = MoveFileExW(staged.path.c_str(), m_Path.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;
		}

		if (!replaced)
		{
			const auto replaceError = GetLastError();

			// Windows may retain the old file under the backup name on a
			// partially failed ReplaceFile. Restore only that exact preimage,
			// only when the destination is still absent, without replacement.
			bool currentExists = false, backupExists = false;
			string currentBytes, backupBytes, recoveryStatus;
			const bool recoveryReady = diskExists && ReadSource(m_Path, currentExists, currentBytes, recoveryStatus) &&
									   !currentExists &&
									   ReadSource(backup.path, backupExists, backupBytes, recoveryStatus) &&
									   backupExists && backupBytes == diskBytes;
			const bool restored =
				recoveryReady && MoveFileExW(backup.path.c_str(), m_Path.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;

			status =
				"Hierarchy atomic replacement failed (Windows " + std::to_string(replaceError) + "); draft preserved.";

			if (restored)
			{
				status += " The previous source was restored.";
			}
			else if (backupExists)
			{
				status += " Recovery copy retained: " + backup.path.generic_string();
			}

			return false;
		}

		staged.owned = false;
	}

	const bool combined = diskExists != m_BaselineExists || diskBytes != m_BaselineBytes;

	m_Draft = merged;
	m_Baseline = std::move(merged);
	m_BaselineBytes = bytes;
	m_BaselineExists = true;
	m_Dirty = false;

	if (combined)
	{
		m_Undo.clear();
		m_Redo.clear();
	}

	status = combined ? "World hierarchy saved with unrelated disk edits preserved."
					  : "World hierarchy saved. Runtime data and transforms are unchanged.";

	return true;
}

// 현재 m_Dirty 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
bool CWorldLevelHierarchy::Is_Dirty() const
{
	return m_Dirty;
}

// rowKey를 키로 m_Draft.assignments에서 대응 항목을 찾는다.
string CWorldLevelHierarchy::Get_Parent(const string& rowKey) const
{
	const auto found = m_Draft.assignments.find(rowKey);

	return found == m_Draft.assignments.end() ? string{} : found->second;
}

// id 값을 인자 newId에 기록한다. 입력 status를 Commit에 전달한다.
bool CWorldLevelHierarchy::Create_Folder(const string& name, const string& parent, string& newId, string& status)
{
	auto candidate = m_Draft;
	const auto suffix = UniqueSuffix();
	const string id = "world.level.folder" + suffix;
	candidate.folders.push_back({id, name, parent});

	if (!Commit(std::move(candidate), "Parent created. Save hierarchy to keep the organization.", status))
	{
		return false;
	}

	newId = id;

	return true;
}

// found 값이 candidate.folders.end()와 같은 경우 false를 반환한다. status를 Commit에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CWorldLevelHierarchy::Rename_Folder(const string& id, const string& name, string& status)
{
	auto candidate = m_Draft;
	const auto found = std::find_if(
		candidate.folders.begin(),
		candidate.folders.end(),
		[&](const auto& folder)
		{
			return folder.id == id;
		});

	// 판단 1. candidate.folders의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == candidate.folders.end())
	{
		status = "The selected parent no longer exists.";
		return false;
	}

	found->name = name;

	return Commit(std::move(candidate), "Parent renamed. Save hierarchy to keep the organization.", status);
}

// found 값이 candidate.folders.end()와 같은 경우 false를 반환한다. status를 Commit에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CWorldLevelHierarchy::Move_Folder(const string& id, const string& parent, string& status)
{
	auto candidate = m_Draft;
	const auto found = std::find_if(
		candidate.folders.begin(),
		candidate.folders.end(),
		[&](const auto& folder)
		{
			return folder.id == id;
		});

	// 판단 1. candidate.folders의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == candidate.folders.end())
	{
		status = "The selected parent no longer exists.";
		return false;
	}

	found->parent = parent;

	return Commit(std::move(candidate), "Parent moved. Object transforms are unchanged.", status);
}

// candidate.folders에서 id가 id와 일치하는 원소만 지운다.
bool CWorldLevelHierarchy::Delete_Folder(const string& id, string& status)
{
	const auto* existing = Find_Folder(m_Draft.folders, id);

	// 판단 1. existing의 멤버 parent에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!existing)
	{
		status = "The selected parent no longer exists.";
		return false;
	}

	const string parent = existing->parent;
	auto candidate = m_Draft;
	std::erase_if(
		candidate.folders,
		[&](const auto& folder)
		{
			return folder.id == id;
		});

	for (auto& folder : candidate.folders)
	{
		if (folder.parent == id)
		{
			folder.parent = parent;
		}
	}

	// 판단 2. candidate.assignments에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = candidate.assignments.begin(); it != candidate.assignments.end();)
	{
		if (it->second != id)
		{
			++it;
			continue;
		}

		if (parent.empty())
		{
			it = candidate.assignments.erase(it);
		}
		else
		{
			it->second = parent;
			++it;
		}
	}

	return Commit(std::move(candidate), "Parent removed; its children and objects were moved to its parent.", status);
}

// parent가 비어 있지 않은 경우 그리고 Find_Folder(m_Draft.folders, parent) 검사를 통과하지 못한 경우 false를 반환한다. status를 Commit에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CWorldLevelHierarchy::Assign(const vector<string>& keys, const string& parent, string& status)
{
	// 판단 1. 부모 ID가 비어 있으면 루트 배치지만, 명시한 부모는 초안에 실제로 존재해야 한다. 사라진 폴더를 부모로 저장하지 않는다.
	if (!parent.empty() && !Find_Folder(m_Draft.folders, parent))
	{
		status = "The destination parent no longer exists.";
		return false;
	}

	auto candidate = m_Draft;

	for (const auto& key : keys)
	{
		if (!DisplayText(key, 512u))
		{
			status = "The selected row has an invalid stable key.";
			return false;
		}

		if (parent.empty())
		{
			candidate.assignments.erase(key);
		}
		else
		{
			candidate.assignments[key] = parent;
		}
	}

	return Commit(
		std::move(candidate),
		"Objects organized. Their transforms and authoring owners are unchanged.",
		status);
}

// staged.m_Draft, status를 Commit에 넘긴다.
bool CWorldLevelHierarchy::Commit_Edit(const CWorldLevelHierarchy& staged, string& status)
{
	if (!m_Loaded || !staged.m_Loaded || m_Path != staged.m_Path || m_AreaId != staged.m_AreaId ||
		m_BaselineExists != staged.m_BaselineExists || m_BaselineBytes != staged.m_BaselineBytes ||
		m_Baseline != staged.m_Baseline)
	{
		status = "Hierarchy edit belongs to another source or baseline; current draft preserved.";
		return false;
	}

	return Commit(staged.m_Draft, "Selected branches organized. Object transforms are unchanged.", status);
}

// 계층 문서가 로드되어 있고 미저장 편집 이력이 남았을 때 이전 상태를 복원하며, 없으면 이유를 반환한다.
bool CWorldLevelHierarchy::Undo(string& status)
{
	// 판단 1. m_Undo에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (!m_Loaded || m_Undo.empty())
	{
		status = "There is no unsaved hierarchy edit to undo.";
		return false;
	}

	m_Redo.push_back({m_Draft, m_Selection});
	m_Draft = std::move(m_Undo.back().state);
	m_Selection = std::move(m_Undo.back().selection);
	m_Undo.pop_back();
	m_Dirty = m_Draft != m_Baseline;
	status = "Hierarchy edit undone. Object transforms are unchanged.";

	return true;
}

// 되돌리기 이력이 남긴 다음 상태를 복구하고 다시 실행할 편집이 없으면 상태 메시지를 남긴다.
bool CWorldLevelHierarchy::Redo(string& status)
{
	// 판단 1. m_Redo에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (!m_Loaded || m_Redo.empty())
	{
		status = "There is no hierarchy edit to redo.";
		return false;
	}

	m_Undo.push_back({m_Draft, m_Selection});
	m_Draft = std::move(m_Redo.back().state);
	m_Selection = std::move(m_Redo.back().selection);
	m_Redo.pop_back();
	m_Dirty = m_Draft != m_Baseline;
	status = "Hierarchy edit redone. Selection restored; object transforms are unchanged.";

	return true;
}

// state.folders.size() 값이 MaximumFolders 초과인 경우 또는 state.assignments.size() 값이 MaximumAssignments 초과인 경우 false를 반환한다.
bool CWorldLevelHierarchy::Validate(const STATE& state, string& status)
{
	if (state.folders.size() > MaximumFolders || state.assignments.size() > MaximumAssignments)
	{
		status = "Hierarchy exceeds its folder or assignment limit.";
		return false;
	}

	unordered_map<string, const FOLDER*> folders;

	for (const auto& folder : state.folders)
	{
		// 판단 1. folders의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!StableId(folder.id) || !DisplayText(folder.name, 128u) ||
			(!folder.parent.empty() && !StableId(folder.parent)) || !folders.emplace(folder.id, &folder).second)
		{
			status = "Hierarchy has an invalid or duplicate folder: " + folder.id;
			return false;
		}
	}

	for (const auto& folder : state.folders)
	{
		unordered_set<string> visited{folder.id};
		string parent = folder.parent;
		size_t depth = 0u;

		while (!parent.empty())
		{
			const auto found = folders.find(parent);

			// 판단 2. folders의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (found == folders.end())
			{
				status = "Hierarchy parent does not exist: " + parent;
				return false;
			}

			if (!visited.insert(parent).second || ++depth > 64u)
			{
				status = "Hierarchy contains a cycle or more than 64 parents: " + folder.id;
				return false;
			}

			parent = found->second->parent;
		}
	}

	for (const auto& [key, parent] : state.assignments)
	{
		if (!DisplayText(key, 512u) || parent.empty() || !folders.contains(parent))
		{
			status = "Hierarchy has an invalid row assignment: " + key;
			return false;
		}
	}

	return true;
}

bool CWorldLevelHierarchy::Parse(const string& bytes, const string& areaId, STATE& out, string& status)
{
	Json root;

	// 판단 1. Shape도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(bytes, root, status))
	{
		return false;
	}

	if (!Shape(root, {"schema", "version", "areaId", "folders", "assignments"}))
	{
		status = "Hierarchy root fields are invalid.";
		return false;
	}

	string schema, area;
	const auto* version = root.Find("version");
	const auto* folders = root.Find("folders");
	const auto* assignments = root.Find("assignments");

	if (!StringField(root, "schema", schema) || schema != "lostark.world-level-hierarchy" ||
		!StringField(root, "areaId", area) || area != areaId || !version->Is_Number() || version->Get_Number() != 1. ||
		!folders->Is_Array() || !assignments->Is_Array() || folders->Get_Array().size() > MaximumFolders ||
		assignments->Get_Array().size() > MaximumAssignments)
	{
		status = "Hierarchy schema, version, Area or array limits are invalid.";
		return false;
	}

	STATE staged;

	// 판단 2. staged.folders에 넣을 값은 folders->Get_Array()의 각 항목에서 가져온다.
	for (const auto& row : folders->Get_Array())
	{
		FOLDER folder;

		if (!Shape(row, {"id", "name", "parent"}) || !StringField(row, "id", folder.id) ||
			!StringField(row, "name", folder.name) || !StringField(row, "parent", folder.parent))
		{
			status = "Hierarchy folder fields are invalid.";
			return false;
		}

		staged.folders.push_back(std::move(folder));
	}

	unordered_set<string> keys;

	// 판단 3. assignments->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& row : assignments->Get_Array())
	{
		string key, parent;

		// 판단 3-1. keys의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Shape(row, {"key", "parent"}) || !StringField(row, "key", key) || !StringField(row, "parent", parent) ||
			!DisplayText(key, 512u) || !keys.insert(key).second)
		{
			status = "Hierarchy assignment fields or duplicate row keys are invalid.";
			return false;
		}

		if (!parent.empty())
		{
			staged.assignments.emplace(std::move(key), std::move(parent));
		}
	}

	if (!Validate(staged, status))
	{
		return false;
	}

	out = std::move(staged);

	return true;
}

// 출력 문서에 schema, lostark.world-level-hierarchy, version 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
string CWorldLevelHierarchy::Serialize(const STATE& state, const string& areaId)
{
	const auto quote = [](const string& value)
	{
		return "\"" + CDataJson::Escape(value) + "\"";
	};
	ostringstream output;
	output << "{\n  \"schema\": \"lostark.world-level-hierarchy\",\n  \"version\": 1,\n  \"areaId\": " << quote(areaId)
		   << ",\n  \"folders\": [";

	for (size_t index = 0u; index < state.folders.size(); ++index)
	{
		const auto& folder = state.folders[index];
		output << (index ? ",\n" : "\n") << "    {\"id\": " << quote(folder.id) << ", \"name\": " << quote(folder.name)
			   << ", \"parent\": " << quote(folder.parent) << "}";
	}

	output << (state.folders.empty() ? "],\n" : "\n  ],\n") << "  \"assignments\": [";
	size_t index = 0u;

	// 판단 1. state.assignments의 각 [key, parent]를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
	for (const auto& [key, parent] : state.assignments)
	{
		output << (index++ ? ",\n" : "\n") << "    {\"key\": " << quote(key) << ", \"parent\": " << quote(parent)
			   << "}";
	}

	output << (state.assignments.empty() ? "]\n" : "\n  ]\n") << "}\n";

	return output.str();
}

bool CWorldLevelHierarchy::Merge(
	const STATE& baseline, const STATE& local, const STATE& disk, STATE& out, string& status)
{
	STATE merged;

	// Preserve disk order; new local folders are appended in their authored order.
	vector<string> folderIds;
	unordered_set<string> seen;

	// 판단 1. folderIds에 넣을 값은 {&disk, &local, &baseline}의 각 항목에서 가져온다.
	for (const auto* state : {&disk, &local, &baseline})
	{
		// 판단 1-1. folderIds에 넣을 값은 state->folders의 각 항목에서 가져온다.
		for (const auto& folder : state->folders)
		{
			if (seen.insert(folder.id).second)
			{
				folderIds.push_back(folder.id);
			}
		}
	}

	for (const auto& id : folderIds)
	{
		const auto* before = Find_Folder(baseline.folders, id);
		const auto* ours = Find_Folder(local.folders, id);
		const auto* theirs = Find_Folder(disk.folders, id);

		if (before && ours && theirs)
		{
			FOLDER folder{id, {}, {}};
			optional<string> name, parent;

			if (!MergeValue<string>(before->name, ours->name, theirs->name, name) ||
				!MergeValue<string>(before->parent, ours->parent, theirs->parent, parent))
			{
				status = "Hierarchy save conflict in parent " + id + "; draft and disk preserved.";
				return false;
			}

			folder.name = *name;
			folder.parent = *parent;
			merged.folders.push_back(std::move(folder));
		}
		else
		{
			const auto Copy_Folder = [](const FOLDER* folder)
			{
				return folder ? optional<FOLDER>(*folder) : nullopt;
			};
			optional<FOLDER> folder;

			if (!MergeValue<FOLDER>(Copy_Folder(before), Copy_Folder(ours), Copy_Folder(theirs), folder))
			{
				status = "Hierarchy save conflict in added/deleted parent " + id + "; draft and disk preserved.";
				return false;
			}

			if (folder)
			{
				merged.folders.push_back(std::move(*folder));
			}
		}
	}

	set<string> keys;

	for (const auto* state : {&baseline, &local, &disk})
	{
		for (const auto& [key, parent] : state->assignments)
		{
			keys.insert(key);
		}
	}

	const auto assigned = [](const STATE& state, const string& key) -> optional<string>
	{
		const auto found = state.assignments.find(key);

		return found == state.assignments.end() ? nullopt : optional<string>(found->second);
	};

	for (const auto& key : keys)
	{
		optional<string> parent;

		if (!MergeValue<string>(assigned(baseline, key), assigned(local, key), assigned(disk, key), parent))
		{
			status = "Hierarchy save conflict in row " + key + "; draft and disk preserved.";
			return false;
		}

		if (parent)
		{
			merged.assignments.emplace(key, *parent);
		}
	}

	if (!Validate(merged, status))
	{
		status = "Concurrent hierarchy edits cannot be combined: " + status + ". Draft and disk preserved.";
		return false;
	}

	out = std::move(merged);

	return true;
}

// Validate(candidate, status) 검사를 통과하지 못한 경우 false를 반환한다. candidate의 내용을 m_Draft로 이동해 보관한다. 입력 candidate와 status를 Validate에 전달한다.
bool CWorldLevelHierarchy::Commit(STATE candidate, const char* message, string& status)
{
	if (!m_Loaded)
	{
		status = "Load an Area hierarchy first.";
		return false;
	}

	// 판단 1. m_Undo.push_back 호출에 필요한 candidate의 조건을 먼저 확인한다. !Validate(candidate, status)인 경우에는 false를
	// 반환한다.
	if (!Validate(candidate, status))
	{
		return false;
	}

	if (candidate == m_Draft)
	{
		status = "Hierarchy is unchanged.";
		return true;
	}

	m_Undo.push_back({m_Draft, m_Selection});
	m_Redo.clear();

	if (m_Undo.size() > MaximumUndo)
	{
		m_Undo.erase(m_Undo.begin());
	}

	m_Draft = std::move(candidate);
	m_Dirty = m_Draft != m_Baseline;
	status = message;

	return true;
}
NS_END
