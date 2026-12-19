#include "Client_StdDefines.h"
#ifdef _DEBUG
#include <WinSock2.h>
#include "KoukuEncorePlacementFile.h"
#include "DataJson.h"
#include "WorldGameplayDocument.h"
#include <cmath>

// 앙코르 배치 파일의 현재 회전값을 읽어 편집 상태에 넘긴다.
bool CKoukuEncorePlacementFile::Load_Rotation(const std::filesystem::path& path, float& savedYaw, string& status)
{
	CWorldGameplayDocument document;

	if (!document.Load(path, AreaId, status))
	{
		return false;
	}

	const auto* row = document.Find(PlacementId);

	// 판단 1. row의 멤버 yawDegrees에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!row)
	{
		status = "Encore placement is missing.";
		return false;
	}

	savedYaw = row->yawDegrees;

	return true;
}

// 호출 위치 · RaidArenaControls.cpp의 CKoukuArenaDebugPanel::Render_EncoreRotation
bool CKoukuEncorePlacementFile::Save_Rotation(
	const std::filesystem::path& path, float baselineYaw, float targetYaw, float& savedYaw, string& status)
{
	string original;
	CWorldGameplayDocument latest;

	if (!Read_Contents(path, original) || !latest.Load(path, AreaId, status))
	{
		if (status.empty())
		{
			status = "Could not read the latest Encore placement.";
		}

		return false;
	}

	const auto* row = latest.Find(PlacementId);

	if (!row || std::abs(row->yawDegrees - baselineYaw) > .00001f)
	{
		status = "Encore yaw changed on disk. Reload Saved Rotation before saving.";
		return false;
	}

	const float wrapped = std::fmod(std::fmod(targetYaw, 360.f) + 360.f, 360.f);
	string replacement = original;
	DATA_JSON_VALUE checked;

	// 판단 1. Commit_Files도 replacement를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Patch_Number(replacement, "\"" + string(PlacementId) + "\"", "\"yawDegrees\"", wrapped) ||
		!Patch_Number(replacement, "\"revision\"", "\"revision\"", latest.Get_Revision() + 1.0) ||
		!CDataJson::Parse(replacement, checked, status))
	{
		status = "Could not validate the Encore rotation patch.";
		return false;
	}

	if (!Commit_Files({path}, {original}, {replacement}, status))
	{
		return false;
	}

	savedYaw = wrapped;
	status = "Saved Encore rotation. Publish World Gameplay and reload the Server world to use it for combat.";

	return true;
}

// 대표 호출 위치 · CKoukuEncorePlacementFile::Commit_Files
// 지정 파일을 바이너리 모드로 열어 전체 텍스트를 읽고 읽기 오류를 보고한다.
bool CKoukuEncorePlacementFile::Read_Contents(const std::filesystem::path& path, string& text)
{
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		return false;
	}

	text.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());

	return !input.bad();
}

/* 교체할 파일을 먼저 임시 파일로 기록·검증한다. 현재 입력 배열은 한 파일이며,
   기존 바이트와 다르면 중단한다. 복원 실패 때는 복구용 백업을 지우지 않는다. */
// 호출 위치 · CKoukuEncorePlacementFile::Save_Rotation
bool CKoukuEncorePlacementFile::Commit_Files(
	const array<std::filesystem::path, 1>& paths,
	const array<string, 1>& expected,
	const array<string, 1>& replacements,
	string& status)
{
	status.clear();

	const wstring suffix =
		L".kouku-encore." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
	array<std::filesystem::path, 1> staged, backups;
	size_t promoted = 0u;
	auto cleanup = [&]()
	{
		for (const auto& path : staged)
		{
			error_code error;

			if (!path.empty())
			{
				std::filesystem::remove(path, error);
			}
		}
	};

	for (size_t i = 0u; i < paths.size(); ++i)
	{
		string current;

		if (!Read_Contents(paths[i], current) || current != expected[i])
		{
			status = "Encore source changed; Reload Baseline before saving. Nothing was written.";
			cleanup();
			return false;
		}

		staged[i] = paths[i];
		staged[i] += suffix + L".tmp";
		backups[i] = paths[i];
		backups[i] += suffix + L".rollback";

		const HANDLE file =
			CreateFileW(staged[i].c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		DWORD written = 0u;
		const bool_t durable =
			INVALID_HANDLE_VALUE != file &&
			WriteFile(file, replacements[i].data(), static_cast<DWORD>(replacements[i].size()), &written, nullptr) &&
			written == replacements[i].size() && FlushFileBuffers(file);

		if (INVALID_HANDLE_VALUE != file)
		{
			CloseHandle(file);
		}

		string verified;

		if (!durable || !Read_Contents(staged[i], verified) || verified != replacements[i])
		{
			status = "Could not stage encore files; original files are unchanged.";
			cleanup();
			return false;
		}
	}

	for (size_t i = 0u; i < paths.size(); ++i)
	{
		string current;

		// 판단 1. Read_Contents도 current를 사용하므로 먼저 Read_Contents의 결과를 확인한다. 여기서 반복 또는 분기 처리를 마친다.
		if (!Read_Contents(paths[i], current) || current != expected[i])
		{
			status = "Encore source changed during save; reverting committed files.";
			break;
		}

		if (!ReplaceFileW(paths[i].c_str(), staged[i].c_str(), backups[i].c_str(), 0, nullptr, nullptr))
		{
			const DWORD error = GetLastError();
			status = "Encore file replacement failed (" + std::to_string(error) + "); reverting committed files.";

			// 판단 2. ReplaceFile은 원본을 백업으로 옮긴 뒤 실패할 수 있다.
			// 기대한 원본인지 확인하고 대상 덮어쓰기 없이 옮겨 동시 작성자의 파일을 보존한다.
			if (ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 == error &&
				(!Read_Contents(backups[i], current) || current != expected[i] ||
				 !MoveFileExW(backups[i].c_str(), paths[i].c_str(), MOVEFILE_WRITE_THROUGH)))
			{
				status += " Recovery copy retained at " + backups[i].string();
			}

			break;
		}

		++promoted;

		// 판단 3. 원자 교체가 남긴 백업은 실제로 교체된 직전 원본이다.
		// 사전 읽기 이후 다른 작성자가 변경했다면 그 원본을 복원 대상으로 남긴다.
		if (!Read_Contents(backups[i], current) || current != expected[i])
		{
			status = "Encore source changed at replacement; reverting committed files.";
			break;
		}

		if (!Read_Contents(paths[i], current) || current != replacements[i])
		{
			status = "Encore write verification failed; reverting committed files.";
			break;
		}
	}

	if (promoted != paths.size() || !status.empty())
	{
		while (promoted > 0u)
		{
			const size_t i = --promoted;
			string current;

			if (!Read_Contents(paths[i], current) || current != replacements[i] ||
				!MoveFileExW(backups[i].c_str(), paths[i].c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
			{
				status += " Recovery copy retained at " + backups[i].string();
			}
		}

		cleanup();
		return false;
	}

	for (const auto& path : backups)
	{
		error_code error;
		std::filesystem::remove(path, error);
	}

	cleanup();

	return true;
}

// 호출 위치 · CKoukuEncorePlacementFile::Save_Rotation
// 배치 문서에서 지정한 숫자 항목의 텍스트를 찾아 새 값으로 바꾼다.
bool CKoukuEncorePlacementFile::Patch_Number(
	string& text, const string_view anchor, const string_view key, const double value)
{
	const auto row = text.find(anchor);
	const auto field = row == string::npos ? row : text.find(key, row);

	// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (field == string::npos || !std::isfinite(value))
	{
		return false;
	}

	auto begin = text.find(':', field + key.size());

	if (begin == string::npos)
	{
		return false;
	}

	begin = text.find_first_not_of(" \t\r\n", begin + 1u);

	const auto end = text.find_first_not_of("0123456789.eE+-", begin);

	if (begin == string::npos || begin == end)
	{
		return false;
	}

	ostringstream number;
	number << std::setprecision(9) << value;
	text.replace(begin, end - begin, number.str());

	return true;
}
#endif
