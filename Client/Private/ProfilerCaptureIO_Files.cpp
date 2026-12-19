#include "ProfilerCaptureIO_Internal.h"
#include "Client_StdDefines.h"
#include <cwctype>

// 파일명과 마지막으로 본 식별자·시각을 검증한 뒤 같은 디렉터리의 실제 파일 핸들로 읽거나 삭제한다.

NS_BEGIN(Client::ProfilerCaptureFiles)
// 성공한 Win32 핸들을 보관하고 범위를 벗어날 때 CloseHandle로 회수한다. 조기 반환에서도 같은 소멸 경로를 거친다.
struct FCaptureHandle final
{
	HANDLE Value = INVALID_HANDLE_VALUE;
	// 객체의 수명이 끝날 때 Value에 CloseHandle 적용으로 획득한 자원을 정리한다.
	~FCaptureHandle()
	{
		if (Value != INVALID_HANDLE_VALUE)
		{
			CloseHandle(Value);
		}
	}
};

// 대표 호출 위치 · CProfilerCaptureIO::Load_Comparison
// FILETIME의 상위·하위 32비트를 합쳐 캡처 시각을 비교할 수 있는 64비트 틱으로 만든다.
uint64_t CaptureTicks(const FILETIME& Time)
{
	return (uint64_t(Time.dwHighDateTime) << 32u) | Time.dwLowDateTime;
}

// 호출 위치 · ProfilerCaptureFiles::ReadCaptureFile
// 프로파일러 캡처 경로를 UTF-8 바이트 문자열로 바꿔 파일 목록과 저장 결과에서 같은 표기로 쓸 수 있게 한다.
string Utf8Path(const filesystem::path& Path)
{
	const auto Text = Path.u8string();

	return string(Text.begin(), Text.end());
}

// 대표 호출 위치 · CProfilerCaptureIO::Delete_JsonFile
// 입력 Error를 ProfilerCaptureJson::SetError에 전달한다.
bool CaptureError(string* Error, const char* Operation)
{
	ProfilerCaptureJson::SetError(
		Error,
		string(Operation) + ": " + error_code(static_cast<int>(GetLastError()), std::system_category()).message());
	return false;
}

// 대표 호출 위치 · CProfilerCaptureIO::Load_Comparison
// 입력 Error와 "Cannot resolve capture path"를 CaptureError에 전달한다.
bool CaptureFinalPath(HANDLE Handle, filesystem::path& Path, string* Error)
{
	wchar_t Buffer[32768]{};
	const DWORD Length =
		GetFinalPathNameByHandleW(Handle, Buffer, static_cast<DWORD>(size(Buffer)), FILE_NAME_NORMALIZED);

	if (!Length || Length >= size(Buffer))
	{
		return CaptureError(Error, "Cannot resolve capture path");
	}

	Path = filesystem::path(Buffer).lexically_normal();

	return true;
}

// 대표 호출 위치 · CProfilerCaptureIO::List_JsonFiles
// 캡처 경로를 디렉터리 핸들로 열어 속성과 실제 최종 경로를 확인한다.
bool OpenCaptureDirectory(
	const filesystem::path& Directory, FCaptureHandle& Handle, filesystem::path& FinalPath, string* Error)
{
	// Deny renaming this directory until the list/delete operation completes.
	// 판단 1. 잘못된 대상이나 Windows 조회 오류는 사유와 함께 실패로 반환한다.
	Handle.Value = CreateFileW(
		Directory.c_str(),
		FILE_READ_ATTRIBUTES,
		FILE_SHARE_READ | FILE_SHARE_WRITE,
		nullptr,
		OPEN_EXISTING,
		FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
		nullptr);

	if (Handle.Value == INVALID_HANDLE_VALUE)
	{
		return CaptureError(Error, "Cannot open capture directory");
	}

	BY_HANDLE_FILE_INFORMATION Info{};

	if (!GetFileInformationByHandle(Handle.Value, &Info))
	{
		return CaptureError(Error, "Cannot inspect capture directory");
	}

	if (!(Info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (Info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
	{
		ProfilerCaptureJson::SetError(Error, "Capture directory must be a regular directory, not a link.");
		return false;
	}

	return CaptureFinalPath(Handle.Value, FinalPath, Error);
}

// 대표 호출 위치 · CProfilerCaptureIO::List_JsonFiles
// Name.native()에서 L"/\\:"에 포함된 문자가 처음 나타나는 위치를 찾아 입력이 허용되는지 판정한다.
bool IsCaptureFileName(const filesystem::path& Name)
{
	return !Name.empty() && !Name.has_root_path() && Name == Name.filename() &&
		   Name.native().find_first_of(L"/\\:") == wstring::npos && _wcsicmp(Name.extension().c_str(), L".json") == 0;
}

// 대표 호출 위치 · CProfilerCaptureIO::List_JsonFiles
// IsCaptureFileName(Name) 검사를 통과하지 못한 경우 false를 반환한다. Out.FileName에 Name 값을 기록한다. Info.dwVolumeSerialNumber 값을 Out.VolumeSerial에 대응시켜 기록한다.
bool ReadCaptureFile(
	const filesystem::path& Directory,
	const filesystem::path& FinalDirectory,
	const filesystem::path& Name,
	bool ForDelete,
	FCaptureHandle& Handle,
	Client::FProfilerCaptureFile& Out,
	string* Error)
{
	// 판단 1. CProfilerCaptureIO::List_JsonFiles에서 이 반환값을 받으면 Staged.push_back 단계에 들어가기 전에 반환한다.
	if (!IsCaptureFileName(Name))
	{
		ProfilerCaptureJson::SetError(Error, "Select a JSON file inside the capture directory.");
		return false;
	}

	Handle.Value = CreateFileW(
		(Directory / Name).c_str(),
		FILE_READ_ATTRIBUTES | (ForDelete ? DELETE : 0u),
		ForDelete ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS,
		nullptr);

	if (Handle.Value == INVALID_HANDLE_VALUE)
	{
		return CaptureError(Error, "Cannot open selected capture");
	}

	BY_HANDLE_FILE_INFORMATION Info{};

	if (!GetFileInformationByHandle(Handle.Value, &Info))
	{
		return CaptureError(Error, "Cannot inspect selected capture");
	}

	filesystem::path FinalFile;

	if (!CaptureFinalPath(Handle.Value, FinalFile, Error))
	{
		return false;
	}

	if ((Info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
		_wcsicmp(FinalFile.parent_path().c_str(), FinalDirectory.c_str()) != 0)
	{
		ProfilerCaptureJson::SetError(Error, "Selected capture is not a regular file inside this directory.");
		return false;
	}

	Out.FileName = Name;
	Out.DisplayName = Utf8Path(Name);
	Out.VolumeSerial = Info.dwVolumeSerialNumber;
	Out.FileIndex = (uint64_t(Info.nFileIndexHigh) << 32u) | Info.nFileIndexLow;
	Out.SizeBytes = (uint64_t(Info.nFileSizeHigh) << 32u) | Info.nFileSizeLow;
	Out.LastWriteTicks = CaptureTicks(Info.ftLastWriteTime);
	Out.StableId = std::to_string(Out.VolumeSerial) + ":" + std::to_string(Out.FileIndex) + ":" + Out.DisplayName;

	return true;
}

// 대표 호출 위치 · CProfilerCaptureIO::Validate_Name
// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다. 먼저 필요한 출력 길이를 구한 뒤 같은 변환기로 버퍼를 채운다.
bool CaptureName(string_view Name, wstring& Wide, string* Error)
{
	// 판단 1. Name에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Name.empty())
	{
		Wide = L"profiler";
		return true;
	}

	if (Name.size() > 240u)
	{
		ProfilerCaptureJson::SetError(Error, "Capture name is too long (maximum 80 UTF-16 characters). ");
		return false;
	}

	const int Count =
		MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Name.data(), static_cast<int>(Name.size()), nullptr, 0);

	if (Count <= 0 || Count > 80)
	{
		ProfilerCaptureJson::SetError(Error, "Capture name must be valid UTF-8 and at most 80 UTF-16 characters.");
		return false;
	}

	Wide.resize(static_cast<size_t>(Count));
	MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Name.data(), static_cast<int>(Name.size()), Wide.data(), Count);

	if (Wide == L"." || Wide == L".." || Wide.back() == L'.' || Wide.back() == L' ' ||
		std::any_of(
			Wide.begin(),
			Wide.end(),
			[](wchar_t C)
			{
				return C < 32 || C == 127 || wstring_view(L"<>:\"/\\|?*").find(C) != wstring_view::npos;
			}))
	{
		ProfilerCaptureJson::SetError(
			Error,
			"Capture name must be a file label without path separators, reserved characters, or trailing dots/spaces.");
		return false;
	}

	wstring Stem = Wide.substr(0, Wide.find(L'.'));

	// 판단 2. Stem에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
	while (!Stem.empty() && (Stem.back() == L' ' || Stem.back() == L'.'))
	{
		Stem.pop_back();
	}

	std::transform(
		Stem.begin(),
		Stem.end(),
		Stem.begin(),
		[](wchar_t C)
		{
			return static_cast<wchar_t>(std::towupper(C));
		});

	const bool DeviceNumber =
		Stem.size() == 4u && (Stem.starts_with(L"COM") || Stem.starts_with(L"LPT")) &&
		((Stem[3] >= L'1' && Stem[3] <= L'9') || Stem[3] == L'\u00b9' || Stem[3] == L'\u00b2' || Stem[3] == L'\u00b3');

	if (Stem == L"CON" || Stem == L"PRN" || Stem == L"AUX" || Stem == L"NUL" || Stem == L"CLOCK$" ||
		Stem == L"CONIN$" || Stem == L"CONOUT$" || DeviceNumber)
	{
		ProfilerCaptureJson::SetError(Error, "Capture name is reserved by Windows. Choose another name.");
		return false;
	}

	return true;
}
NS_END

NS_BEGIN(Client)
// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Comparison
// ProfilerCaptureFiles::IsCaptureFileName(selected.FileName) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 out로 이동해 보관한다. 입력 directory와 root, finalDirectory를 ProfilerCaptureFiles::OpenCaptureDirectory에 전달한다.
bool_t CProfilerCaptureIO::Load_Comparison(
	const filesystem::path& directory,
	const FProfilerCaptureFile& selected,
	FProfilerComparisonCapture& out,
	string* error)
{
	try
	{
		ProfilerCaptureFiles::FCaptureHandle root;
		filesystem::path finalDirectory;

		// 판단 1. file.Value 갱신은 OpenCaptureDirectory 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (!ProfilerCaptureFiles::OpenCaptureDirectory(directory, root, finalDirectory, error))
		{
			return false;
		}

		if (!ProfilerCaptureFiles::IsCaptureFileName(selected.FileName))
		{
			ProfilerCaptureJson::SetError(error, "Select a capture filename inside the capture directory.");
			return false;
		}

		ProfilerCaptureFiles::FCaptureHandle file;
		// Read and validate the same handle; exclude writers and rename until parse finishes.
		file.Value = CreateFileW(
			(directory / selected.FileName).c_str(),
			GENERIC_READ,
			FILE_SHARE_READ,
			nullptr,
			OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN,
			nullptr);

		if (file.Value == INVALID_HANDLE_VALUE)
		{
			return ProfilerCaptureFiles::CaptureError(error, "Cannot read selected capture");
		}

		BY_HANDLE_FILE_INFORMATION info{};
		filesystem::path finalFile;

		if (!GetFileInformationByHandle(file.Value, &info) ||
			!ProfilerCaptureFiles::CaptureFinalPath(file.Value, finalFile, error))
		{
			return ProfilerCaptureFiles::CaptureError(error, "Cannot inspect selected capture");
		}

		const uint64_t size = (uint64_t(info.nFileSizeHigh) << 32u) | info.nFileSizeLow;
		const uint64_t index = (uint64_t(info.nFileIndexHigh) << 32u) | info.nFileIndexLow;

		if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
			_wcsicmp(finalFile.parent_path().c_str(), finalDirectory.c_str()) != 0 ||
			info.dwVolumeSerialNumber != selected.VolumeSerial || index != selected.FileIndex ||
			size != selected.SizeBytes ||
			ProfilerCaptureFiles::CaptureTicks(info.ftLastWriteTime) != selected.LastWriteTicks)
		{
			ProfilerCaptureJson::SetError(error, "Selected capture changed. Refresh the list and select it again.");
			return false;
		}

		if (size == 0 || size > MAX_COMPARISON_BYTES)
		{
			ProfilerCaptureJson::SetError(error, "Comparison import requires a nonempty capture of at most 32 MiB.");
			return false;
		}

		string bytes(static_cast<size_t>(size), '\0');
		DWORD read = 0;

		if (!ReadFile(file.Value, bytes.data(), static_cast<DWORD>(size), &read, nullptr) || read != size)
		{
			return ProfilerCaptureFiles::CaptureError(error, "Cannot read entire capture");
		}

		FProfilerComparisonCapture staged;

		// 판단 2. staged.Source 갱신에 필요한 staged의 조건을 먼저 확인한다. !Parse_Comparison(bytes, staged, error)인 경우에는
		// false를 반환한다.
		if (!Parse_Comparison(bytes, staged, error))
		{
			return false;
		}

		staged.Source = selected.DisplayName;
		staged.Label = selected.DisplayName;
		out = std::move(staged);

		if (error)
		{
			error->clear();
		}

		return true;
	}
	catch (const exception& exception)
	{
		ProfilerCaptureJson::SetError(error, string("Cannot load capture: ") + exception.what());
		return false;
	}
}

// 지정 프레임에 해당하는 기본 캡처 경로를 공통 이름 생성 함수로 구성해 돌려준다.
filesystem::path CProfilerCaptureIO::Make_DefaultPath(uint64_t Frame)
{
	filesystem::path Result;

	Make_NamedPath({}, Frame, Result);

	return Result;
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Request_Save
// 입력 Name와 Wide, Error를 ProfilerCaptureFiles::CaptureName에 전달한다.
bool_t CProfilerCaptureIO::Validate_Name(string_view Name, string* Error)
{
	try
	{
		wstring Wide;

		// 판단 1. CProfilerTool::Request_Save에서 이 반환값을 받으면 m_strCaptureStatus 값을 갱신한다.
		if (!ProfilerCaptureFiles::CaptureName(Name, Wide, Error))
		{
			return false;
		}

		if (Error)
		{
			Error->clear();
		}

		return true;
	}
	catch (const exception& Exception)
	{
		ProfilerCaptureJson::SetError(Error, string("Invalid capture name: ") + Exception.what());
		return false;
	}
}

// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Request_Save
// 입력 Name와 Label, Error를 ProfilerCaptureFiles::CaptureName에 전달한다.
bool_t CProfilerCaptureIO::Make_NamedPath(string_view Name, uint64_t Frame, filesystem::path& OutPath, string* Error)
{
	try
	{
		wstring Label;

		// 판단 1. CProfilerTool::Request_Save에서 이 반환값을 받으면 m_strCaptureStatus 값을 갱신한다.
		if (!ProfilerCaptureFiles::CaptureName(Name, Label, Error))
		{
			return false;
		}

		const auto Now = chrono::system_clock::now();
		const time_t CalendarTime = chrono::system_clock::to_time_t(Now);
		tm LocalTime{};

		localtime_s(&LocalTime, &CalendarTime);

		const auto Milliseconds = chrono::duration_cast<chrono::milliseconds>(Now.time_since_epoch()).count() % 1000;
		static std::atomic_uint64_t Sequence = 0;
		wostringstream FileName;
		FileName << Label << L"_" << put_time(&LocalTime, L"%Y%m%d_%H%M%S") << L"_" << setw(3) << setfill(L'0')
				 << Milliseconds << L"_frame" << Frame << L"_" << GetCurrentProcessId() << L"_" << Sequence.fetch_add(1)
				 << L".json";
		OutPath = Get_CaptureDirectory() / FileName.str();

		if (Error)
		{
			Error->clear();
		}

		return true;
	}
	catch (const exception& Exception)
	{
		ProfilerCaptureJson::SetError(Error, string("Cannot name capture: ") + Exception.what());
		return false;
	}
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh_CaptureFiles
// Staged의 내용을 OutFiles로 이동해 보관한다. Staged 항목을 FileName 값의 오름차순으로 정렬한다.
bool_t CProfilerCaptureIO::List_JsonFiles(
	const filesystem::path& Directory, vector<FProfilerCaptureFile>& OutFiles, string* Error)
{
	try
	{
		error_code Code;

		if (!filesystem::exists(Directory, Code) && !Code)
		{
			OutFiles.clear();

			if (Error)
			{
				Error->clear();
			}

			return true;
		}

		ProfilerCaptureFiles::FCaptureHandle Root;
		filesystem::path FinalDirectory;

		if (!ProfilerCaptureFiles::OpenCaptureDirectory(Directory, Root, FinalDirectory, Error))
		{
			return false;
		}

		vector<FProfilerCaptureFile> Staged;

		// 판단 1. Staged에 넣을 값은 filesystem::directory_iterator(Directory)의 각 항목에서 가져온다.
		for (const auto& Entry : filesystem::directory_iterator(Directory))
		{
			if (!ProfilerCaptureFiles::IsCaptureFileName(Entry.path().filename()))
			{
				continue;
			}

			const DWORD Attributes = GetFileAttributesW(Entry.path().c_str());

			// 판단 1-1. Attributes와 INVALID_FILE_ATTRIBUTES가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
			if (Attributes != INVALID_FILE_ATTRIBUTES &&
				(Attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
			{
				continue;
			}

			ProfilerCaptureFiles::FCaptureHandle File;
			FProfilerCaptureFile Row;

			if (!ProfilerCaptureFiles::ReadCaptureFile(
					Directory,
					FinalDirectory,
					Entry.path().filename(),
					false,
					File,
					Row,
					Error))
			{
				return false;
			}

			Staged.push_back(std::move(Row));
		}

		std::sort(
			Staged.begin(),
			Staged.end(),
			[](const auto& A, const auto& B)
			{
				return A.LastWriteTicks != B.LastWriteTicks ? A.LastWriteTicks > B.LastWriteTicks
															: A.FileName < B.FileName;
			});
		OutFiles = std::move(Staged);

		if (Error)
		{
			Error->clear();
		}

		return true;
	}
	catch (const exception& Exception)
	{
		ProfilerCaptureJson::SetError(Error, string("Cannot list captures: ") + Exception.what());
		return false;
	}
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_CaptureFiles
// 입력 Directory와 Root, FinalDirectory를 ProfilerCaptureFiles::OpenCaptureDirectory에 전달한다.
bool_t CProfilerCaptureIO::Delete_JsonFile(
	const filesystem::path& Directory, const FProfilerCaptureFile& Selected, string* Error)
{
	try
	{
		ProfilerCaptureFiles::FCaptureHandle Root;
		filesystem::path FinalDirectory;

		if (!ProfilerCaptureFiles::OpenCaptureDirectory(Directory, Root, FinalDirectory, Error))
		{
			return false;
		}

		ProfilerCaptureFiles::FCaptureHandle File;
		FProfilerCaptureFile Current;

		// 판단 1. SetFileInformationByHandle도 File를 사용하므로 먼저 ReadCaptureFile의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!ProfilerCaptureFiles::ReadCaptureFile(
				Directory,
				FinalDirectory,
				Selected.FileName,
				true,
				File,
				Current,
				Error))
		{
			return false;
		}

		if (Current.StableId != Selected.StableId || Current.SizeBytes != Selected.SizeBytes ||
			Current.LastWriteTicks != Selected.LastWriteTicks)
		{
			ProfilerCaptureJson::SetError(
				Error,
				"Selected capture changed since the last refresh. Refresh and select it again.");
			return false;
		}

		FILE_DISPOSITION_INFO Disposition{TRUE};

		if (!SetFileInformationByHandle(File.Value, FileDispositionInfo, &Disposition, sizeof(Disposition)))
		{
			return ProfilerCaptureFiles::CaptureError(Error, "Cannot delete selected capture");
		}

		if (Error)
		{
			Error->clear();
		}

		return true;
	}
	catch (const exception& Exception)
	{
		ProfilerCaptureJson::SetError(Error, string("Cannot delete capture: ") + Exception.what());
		return false;
	}
}
NS_END
