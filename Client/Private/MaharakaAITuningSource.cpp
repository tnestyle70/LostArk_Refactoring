#include "MaharakaAITuningSource.h"
#include "Client_StdDefines.h"
#include "Gameplay/MaharakaAITuningDocument.h"
#include <Windows.h>
#include <wrl/wrappers/corewrappers.h>

static string Read_MaharakaSource(const std::filesystem::path& path)
{
	ifstream input(path, std::ios::binary);

	return LostArk::Shared::MaharakaAI::Read_SourceBytes(input);
}

using namespace LostArk::Shared::MaharakaAI;

NS_BEGIN(Client)
LostArk::Shared::MAHARAKA_AI_TUNING CMaharakaAITuningSource::Load(const std::filesystem::path& path)
{
	const auto candidate = LostArk::Shared::MaharakaAI::Parse_Source(Read_MaharakaSource(path));

	m_path = path;
	m_baseline = candidate;

	return m_baseline;
}

LostArk::Shared::MAHARAKA_AI_TUNING CMaharakaAITuningSource::Save(const LostArk::Shared::MAHARAKA_AI_TUNING& draft)
{
	if (!Is_Loaded())
	{
		throw runtime_error("Load a local AI source before saving");
	}

	// 같은 경로에서 저장하는 에디터를 직렬화한다. 프로세스가 종료돼도 OS가 잠금 파일을 지운다.
	auto lockPath = m_path;
	lockPath += L".lock";

	const Microsoft::WRL::Wrappers::FileHandle lock(CreateFileW(
		lockPath.c_str(),
		DELETE,
		0,
		nullptr,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
		nullptr));

	if (!lock.IsValid())
	{
		throw runtime_error("Local AI source is busy or read-only; draft preserved");
	}

	const auto latestBytes = Read_MaharakaSource(m_path);
	const auto current = Parse_Source(latestBytes);
	const auto merged = Merge_Source(m_baseline, draft, current);

	if (merged.iRevision != current.iRevision)
	{
		const auto payload = Serialize_Source(merged);
		static atomic<uint64_t> sequence{};
		const auto transaction = std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) +
								 L"." + std::to_wstring(sequence++);
		auto temporary = m_path;
		temporary += L".tmp." + transaction;
		struct TEMPORARY_FILE
		{
			const std::filesystem::path& path;
			~TEMPORARY_FILE()
			{
				error_code ignored;
				std::filesystem::remove(path, ignored);
			}
		} cleanup{temporary};
		{
			ofstream output(temporary, std::ios::binary | std::ios::trunc);
			output.write(payload.data(), static_cast<std::streamsize>(payload.size()));
			output.close();

			if (!output)
			{
				throw runtime_error("Could not write local AI temporary file");
			}
		}

		if (Read_MaharakaSource(temporary) != payload || Read_MaharakaSource(m_path) != latestBytes)
		{
			throw runtime_error("Local AI source changed during save; draft preserved");
		}

		auto backup = m_path;
		backup += L".backup." + transaction;

		if (!ReplaceFileW(m_path.c_str(), temporary.c_str(), backup.c_str(), 0, nullptr, nullptr))
		{
			// 판단 1. Windows가 원본을 백업으로 옮긴 뒤 교체에 실패한 경우, 다른 파일을 덮어쓰지 않고 빈 목적지만 복구한다.
			if (GetLastError() == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 &&
				MoveFileExW(backup.c_str(), m_path.c_str(), MOVEFILE_WRITE_THROUGH))
			{
				throw runtime_error("Atomic local AI save failed; original restored. Draft preserved");
			}

			throw runtime_error("Atomic local AI save failed; inspect the source and its backup");
		}

		// 같은 잠금을 쓰지 않는 외부 편집기가 마지막 비교 직후 교체했으면 실제 교체된 파일을 복구한다.
		bool matched = false;

		try
		{
			matched = Read_MaharakaSource(backup) == latestBytes;
		}
		catch (const exception&)
		{
			// 외부 편집기가 빈 파일이나 더 큰 파일로 교체한 경우에도 백업에서 되돌린다.
		}

		if (!matched)
		{
			if (Read_MaharakaSource(m_path) == payload &&
				ReplaceFileW(m_path.c_str(), backup.c_str(), nullptr, 0, nullptr, nullptr))
			{
				throw runtime_error("Concurrent local edit restored; draft preserved");
			}

			throw runtime_error("Concurrent local edit; inspect the source and its backup. Draft preserved");
		}

		error_code cleanupError;
		std::filesystem::remove(backup, cleanupError);

		if (cleanupError)
		{
			OutputDebugStringW(L"Waterpang AI source saved. Recovery backup cleanup failed: ");
			OutputDebugStringW(backup.c_str());
			OutputDebugStringW(L"\n");
		}
	}

	m_baseline = merged;

	return m_baseline;
}
NS_END
