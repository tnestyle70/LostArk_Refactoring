// 복원 카메라 편집본을 검증하고 최신 문서의 다른 필드를 보존하며 잠금·임시 파일·교체를 통해 저장한다.

#include "RecoveryCameraAuthoringSession.h"
#include "Client_StdDefines.h"
#include "EffectSequenceDataParser.h"
#include <locale>

NS_BEGIN(Client)

using J = DATA_JSON_VALUE;
// 대표 호출 위치 · Equal
static string Serialize(const J& value)
{
	// 판단 1. 복구 카메라 저작 설정을 로캘에 독립적인 수치 형식과 정밀도로 직렬화한다.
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
// 대표 호출 위치 · MergeValue
// (!a || !b) 조건을 만족하는 경우 a == b를 반환한다. 그 밖에는 Serialize(*a) == Serialize(*b)를 반환한다.
static bool Equal(const J* a, const J* b)
{
	return (!a || !b) ? a == b : Serialize(*a) == Serialize(*b);
}
// 대표 호출 위치 · MergeValue
// value에서 field에 대응하는 항목을 찾는다.
static const J* ById(const J::ARRAY& values, const string& id, const char* field)
{
	for (const auto& value : values)
	{
		if (const auto* name = value.Find(field); name && name->Is_String() && name->Get_String() == id)
		{
			return &value;
		}
	}

	return nullptr;
}
// Rebase changed fields only. Row/key identity replaces positional array indices.
// 호출 위치 · CRecoveryCameraAuthoringSession::Merge
// 이전 저장값과 편집 초안, 현재 디스크 값을 JSON 필드별로 비교해 병합한다. 양쪽이 서로 다르게 수정한 값은 경로가 포함된 충돌로 보고한다.
static bool MergeValue(const J* before, const J* draft, const J* current, J& out, const string& path, string& status)
{
	if (Equal(before, draft))
	{
		out = current ? *current : J::Null();
		return true;
	}

	if (Equal(current, before) || Equal(current, draft))
	{
		out = draft ? *draft : J::Null();
		return true;
	}

	// 판단 1. before의 JSON 태그를 검사한 뒤 Get_Object로 값을 읽는다.
	if (before && draft && current && before->Is_Object() && draft->Is_Object() && current->Is_Object())
	{
		auto fields = current->Get_Object();
		set<string> names;

		for (const auto& [name, value] : before->Get_Object())
		{
			names.insert(name);
		}

		for (const auto& [name, value] : draft->Get_Object())
		{
			names.insert(name);
		}

		for (const auto& name : names)
		{
			if (Equal(before->Find(name), draft->Find(name)))
			{
				continue;
			}

			J value;

			if (!MergeValue(
					before->Find(name),
					draft->Find(name),
					current->Find(name),
					value,
					path + "/" + name,
					status))
			{
				return false;
			}

			if (!draft->Find(name))
			{
				fields.erase(name);
			}
			else
			{
				fields[name] = std::move(value);
			}
		}

		out = J::Object(std::move(fields), current->Get_ObjectInsertionOrder());
		return true;
	}

	if (before && draft && current && before->Is_Array() && draft->Is_Array() && current->Is_Array() &&
		path.ends_with("/keys"))
	{
		auto values = current->Get_Array();
		set<string> ids;

		for (const auto* source : {before, draft})
		{
			for (const auto& item : source->Get_Array())
			{
				if (const auto* id = item.Find("keyId"); id && id->Is_String())
				{
					ids.insert(id->Get_String());
				}
			}
		}

		// 판단 2. ids에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
		for (const auto& id : ids)
		{
			const auto* old = ById(before->Get_Array(), id, "keyId");
			const auto* next = ById(draft->Get_Array(), id, "keyId");

			if (Equal(old, next))
			{
				continue;
			}

			const auto* now = ById(current->Get_Array(), id, "keyId");
			J value;

			if (!MergeValue(old, next, now, value, path + "/" + id, status))
			{
				return false;
			}

			auto found = std::find_if(
				values.begin(),
				values.end(),
				[&](const auto& item)
				{
					return item.Find("keyId")->Get_String() == id;
				});

			if (!next)
			{
				if (found != values.end())
				{
					values.erase(found);
				}
			}
			// 판단 2-1. values의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 values에 결과를 추가한다.
			else if (found == values.end())
			{
				values.push_back(std::move(value));
			}
			else
			{
				*found = std::move(value);
			}
		}

		std::stable_sort(
			values.begin(),
			values.end(),
			[](const auto& a, const auto& b)
			{
				return a.Find("timeMs")->Get_Number() < b.Find("timeMs")->Get_Number();
			});
		out = J::Array(std::move(values));
		return true;
	}

	status = "Camera save conflict at " + path + "; disk and draft were preserved.";

	return false;
}
// 호출 위치 · CRecoveryCameraAuthoringSession::Save_File
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool Read(const std::filesystem::path& path, string& bytes, J& document, string& status)
{
	error_code ec;
	const auto size = std::filesystem::file_size(path, ec);

	if (ec || !size || size > 1024u * 1024u)
	{
		status = "Recovery camera source is missing or exceeds 1 MiB.";
		return false;
	}

	ifstream input(path, std::ios::binary);
	bytes.assign(std::istreambuf_iterator<char>(input), {});

	if (!input || bytes.size() != size)
	{
		status = "Recovery camera source changed while reading.";
		return false;
	}

	return CDataJson::Parse(bytes, document, status);
}
// Save_File에서 연 파일 핸들을 범위 단위로 소유한다. 열기에 성공한 핸들만 소멸할 때 닫아 저장 도중의 반환도 처리한다.
struct FileHandle final
{
	HANDLE value = INVALID_HANDLE_VALUE;
	~FileHandle()
	{
		if (value != INVALID_HANDLE_VALUE)
		{
			CloseHandle(value);
		}
	}
};

// 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Open_RecoveryCameraTool
// CEffectRecoveryCamera::Load(id, source, status) 검사를 통과하지 못한 경우 false를 반환한다. source.document의 내용을 m_Baseline로 이동해 보관한다. 입력 id와 source, status를 CEffectRecoveryCamera::Load에 전달한다.
bool CRecoveryCameraAuthoringSession::Open(const string& id, string& status)
{
	if (m_Dirty)
	{
		status = "Save the current camera draft before opening another source.";
		return false;
	}

	EFFECT_RECOVERY_CAMERA_DOCUMENT source;

	// 판단 1. m_EffectId 갱신에 필요한 source의 조건을 먼저 확인한다. !CEffectRecoveryCamera::Load(id, source, status)인
	// 경우에는 false를 반환한다.
	if (!CEffectRecoveryCamera::Load(id, source, status))
	{
		return false;
	}

	if (!source.exists || source.rows.empty())
	{
		status = "This Effect has no canonical recovery camera.";
		return false;
	}

	m_EffectId = id;
	m_Baseline = std::move(source.document);
	m_Rows = std::move(source.rows);
	m_Dirty = false;
	std::stable_sort(
		m_Rows.begin(),
		m_Rows.end(),
		[](const auto& a, const auto& b)
		{
			return a.startMs < b.startMs;
		});
	status = "Opened Product recovery cameras. Save writes only their changed fields.";

	return true;
}

// 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Open_RecoveryCameraTool
// found 값이 rows.end()와 같은 경우 false를 반환한다. rows의 내용을 m_Rows로 이동해 보관한다. 입력 row를 CEffectRecoveryCamera::Write_Row에 전달한다.
bool CRecoveryCameraAuthoringSession::Apply(const EFFECT_CAMERA_ROW& row, string& status)
{
	auto rows = m_Rows;
	const auto found = std::find_if(
		rows.begin(),
		rows.end(),
		[&](const auto& old)
		{
			return old.id == row.id;
		});

	// 판단 1. rows의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == rows.end())
	{
		status = "Camera identity is no longer available.";
		return false;
	}

	// 판단 2. 저장 형식으로 비교한 두 값이 같으면 문서에서 관찰할 변경도 없다. 같은 내용을 다시 반영하는 경로를 생략한다.
	if (Serialize(CEffectRecoveryCamera::Write_Row(*found)) == Serialize(CEffectRecoveryCamera::Write_Row(row)))
	{
		return true;
	}

	*found = row;

	if (!CEffectRecoveryCamera::Validate(rows, status))
	{
		return false;
	}

	m_Rows = std::move(rows);
	m_Dirty = true;

	return true;
}

// saved.document의 내용을 m_Baseline로 이동해 보관한다. 입력 status와 m_EffectId, m_Baseline를 Save_File에 전달한다.
bool CRecoveryCameraAuthoringSession::Save(string& status)
{
	EFFECT_RECOVERY_CAMERA_DOCUMENT saved;
	std::filesystem::path path;

	// 판단 1. Save_File도 path를 사용하므로 먼저 Resolve_Path의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CEffectSequenceDataParser::Resolve_Path(m_EffectId, path, status))
	{
		return false;
	}

	if (!Save_File(path, m_EffectId, m_Baseline, m_Rows, saved, status))
	{
		return false;
	}

	m_Baseline = std::move(saved.document);
	m_Rows = std::move(saved.rows);
	m_Dirty = false;
	std::stable_sort(
		m_Rows.begin(),
		m_Rows.end(),
		[](const auto& a, const auto& b)
		{
			return a.startMs < b.startMs;
		});

	return true;
}

// 호출 위치 · CRecoveryCameraAuthoringSession::Save_File
// rows.size() 값이 before.size()와 다른 경우 false를 반환한다. candidate의 내용을 merged로 이동해 보관한다. CEffectRecoveryCamera::Write_Row에 old를 인자로 전달한다.
bool CRecoveryCameraAuthoringSession::Merge(
	const J& baseline, const vector<EFFECT_CAMERA_ROW>& rows, const J& current, J& merged, string& status)
{
	vector<EFFECT_CAMERA_ROW> oldRows, nowRows;

	// 판단 1. std::find_if도 oldRows를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CEffectRecoveryCamera::Parse(baseline, true, oldRows, status) ||
		!CEffectRecoveryCamera::Parse(current, true, nowRows, status) || !CEffectRecoveryCamera::Validate(rows, status))
	{
		return false;
	}

	const auto& before = baseline.Find("cameras")->Get_Array();
	auto cameras = current.Find("cameras")->Get_Array();

	if (rows.size() != before.size())
	{
		status = "Camera-only save preserves the canonical cut list.";
		return false;
	}

	for (const auto& row : rows)
	{
		const auto* old = ById(before, row.id, "cameraId");

		if (!old)
		{
			status = "Unknown canonical camera identity.";
			return false;
		}

		const auto typedOld = std::find_if(
			oldRows.begin(),
			oldRows.end(),
			[&](const auto& value)
			{
				return value.id == row.id;
			});
		const auto original = CEffectRecoveryCamera::Write_Row(*typedOld, old);
		const auto draft = CEffectRecoveryCamera::Write_Row(row, old);

		if (Equal(&original, &draft))
		{
			continue;
		}

		const auto* now = ById(current.Find("cameras")->Get_Array(), row.id, "cameraId");
		J replacement;

		if (!MergeValue(old, &draft, now, replacement, "camera/" + row.id, status))
		{
			return false;
		}

		auto found = std::find_if(
			cameras.begin(),
			cameras.end(),
			[&](const auto& item)
			{
				return item.Find("cameraId")->Get_String() == row.id;
			});

		// 판단 2. cameras의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (found == cameras.end())
		{
			status = "The edited camera was removed by another editor.";
			return false;
		}

		*found = std::move(replacement);
	}

	auto fields = current.Get_Object();
	fields["cameras"] = J::Array(std::move(cameras));

	auto candidate = J::Object(std::move(fields), current.Get_ObjectInsertionOrder());
	vector<EFFECT_CAMERA_ROW> check;

	if (!CEffectRecoveryCamera::Parse(candidate, true, check, status))
	{
		return false;
	}

	merged = std::move(candidate);

	return true;
}

// 호출 위치 · CRecoveryCameraAuthoringSession::Save
// temporary에 준비한 파일을 path 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
bool CRecoveryCameraAuthoringSession::Save_File(
	const std::filesystem::path& path,
	const string& id,
	const J& baseline,
	const vector<EFFECT_CAMERA_ROW>& rows,
	EFFECT_RECOVERY_CAMERA_DOCUMENT& saved,
	string& status)
{
	FileHandle lock;
	const auto lockPath = path.wstring() + L".camera-save.lock";
	lock.value = CreateFileW(
		lockPath.c_str(),
		GENERIC_READ | GENERIC_WRITE,
		0,
		nullptr,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
		nullptr);

	if (lock.value == INVALID_HANDLE_VALUE)
	{
		status = "Another camera save owns this source.";
		return false;
	}

	string bytes;
	J current, merged;
	EFFECT_RECOVERY_CAMERA_DOCUMENT check;

	// 판단 1. CEffectRecoveryCamera::Parse_Document도 check를 사용하므로 먼저 Parse_Document의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Read(path, bytes, current, status) || !CEffectRecoveryCamera::Parse_Document(id, current, check, status) ||
		!Merge(baseline, rows, current, merged, status) ||
		!CEffectRecoveryCamera::Parse_Document(id, merged, check, status))
	{
		return false;
	}

	const string text = Serialize(merged) + "\n";

	if (text.size() > 1024u * 1024u)
	{
		status = "Camera source exceeds 1 MiB.";
		return false;
	}

	J emitted;

	if (!CDataJson::Parse(text, emitted, status) || !CEffectRecoveryCamera::Parse_Document(id, emitted, check, status))
	{
		return false;
	}

	const auto suffix = L".camera." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
	const std::filesystem::path temporary = path.wstring() + suffix + L".tmp",
								backup = path.wstring() + suffix + L".bak";
	FileHandle output;
	output.value =
		CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	DWORD written = 0;
	const bool flushed = output.value != INVALID_HANDLE_VALUE &&
						 WriteFile(output.value, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
						 written == text.size() && FlushFileBuffers(output.value);

	if (output.value != INVALID_HANDLE_VALUE)
	{
		CloseHandle(output.value);
		output.value = INVALID_HANDLE_VALUE;
	}

	error_code ec;
	const auto cleanup = [&]()
	{
		std::filesystem::remove(temporary, ec);
	};
	string latest;
	J latestJson;

	if (!flushed || !Read(path, latest, latestJson, status) || latest != bytes)
	{
		cleanup();
		status = "Camera source changed before atomic replacement; draft preserved.";
		return false;
	}

	if (!ReplaceFileW(path.c_str(), temporary.c_str(), backup.c_str(), 0u, nullptr, nullptr))
	{
		cleanup();
		status = "Camera atomic replacement failed; draft preserved.";
		return false;
	}

	string displaced;
	J ignored;

	if (!Read(backup, displaced, ignored, status) || displaced != bytes)
	{
		string installed;

		if (Read(path, installed, ignored, status) && installed == text)
		{
			const std::filesystem::path recovery = path.wstring() + suffix + L".recovery";

			if (ReplaceFileW(path.c_str(), backup.c_str(), recovery.c_str(), 0u, nullptr, nullptr))
			{
				string recovered;

				if (Read(recovery, recovered, ignored, status) && recovered == text)
				{
					std::filesystem::remove(recovery, ec);
				}
			}
		}

		status = "Concurrent write during camera replacement. Draft retained; conflict backups are beside the source.";
		return false;
	}

	std::filesystem::remove(backup, ec);
	saved = std::move(check);
	status = "Camera source saved. Publish applies the saved cameras to Client playback.";

	return true;
}
NS_END
