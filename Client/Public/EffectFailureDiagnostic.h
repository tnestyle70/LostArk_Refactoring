#pragma once

#include "Client_StdDefines.h"
#include <Windows.h>

NS_BEGIN(Client)

// Failure-only diagnostics remain available in the shared Release package.
// No rendering/admission state is changed if logging is unavailable.
// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
// records 값이 1024u 이상인 경우 이 단계에서 반환한다. detail에 substr를 전달한다. 이 단계에 사용하는 인자는 0u, 4096u이다.
inline void Write_EffectFailureDiagnostic(const char* channel, string_view detail) noexcept
{
	try
	{
		static mutex diagnosticMutex;
		static unsigned int records = 0u;
		static unordered_map<string, unsigned long long> repeats;
		const lock_guard<mutex> lock(diagnosticMutex);
		if (records >= 1024u)
		{
			return;
		}
		string line(detail.substr(0u, 4096u));
		for (char& value : line)
		{
			if (value == '\r' || value == '\n')
			{
				value = ' ';
			}
		}
		const string key = string(channel) + ':' + line;
		auto repeated = repeats.find(key);
		if (repeated == repeats.end() && repeats.size() < 256u)
		{
			repeated = repeats.emplace(key, 0ULL).first;
		}
		const auto occurrences = repeated == repeats.end() ? 1ULL : ++repeated->second;
		// First and power-of-two repetitions retain a count without per-frame flooding.
		if (occurrences > 1u && (occurrences & (occurrences - 1u)) != 0u)
		{
			return;
		}
		++records;
		wchar_t modulePath[32768]{};
		const DWORD length = GetModuleFileNameW(nullptr, modulePath, 32768u);
		std::filesystem::path path = "EffectFailure.user.log";
		if (length > 0u && length < 32768u)
		{
			path = std::filesystem::path(modulePath).parent_path().parent_path().parent_path() / L"Default" /
				   L"EffectFailure.user.log";
		}
		error_code error;
		const auto bytes = std::filesystem::file_size(path, error);
		const bool rotate = !error && bytes >= 4u * 1024u * 1024u;
		ofstream output(path, std::ios::binary | (rotate ? std::ios::trunc : std::ios::app));
		if (!output)
		{
			return;
		}
		FILETIME fileTime{};
		GetSystemTimeAsFileTime(&fileTime);
		ULARGE_INTEGER ticks{};
		ticks.LowPart = fileTime.dwLowDateTime;
		ticks.HighPart = fileTime.dwHighDateTime;
		const auto utcMs = (ticks.QuadPart - 116444736000000000ULL) / 10000ULL;
		SYSTEMTIME time{};
		GetLocalTime(&time);
		output << std::setfill('0') << std::setw(4) << time.wYear << '-' << std::setw(2) << time.wMonth << '-'
			   << std::setw(2) << time.wDay << ' ' << std::setw(2) << time.wHour << ':' << std::setw(2) << time.wMinute
			   << ':' << std::setw(2) << time.wSecond << '.' << std::setw(3) << time.wMilliseconds
			   << " utc_ms=" << utcMs << " pid=" << GetCurrentProcessId() << " occurrence_count=" << occurrences
			   << " channel=" << channel << ' ' << line << '\n';
	}
	catch (...)
	{
	}
}

// Only startup/prepare/spawn scopes use this; no per-frame/particle logging.
// EffectV2_Runtime.cpp의 Spawn에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SLOW_SCOPE_DIAGNOSTIC final
{
	const char* phase;
	string_view asset;
	string_view group;
	ULONGLONG start = GetTickCount64();
	// 범위를 벗어날 때 경과 시간(밀리초)을 측정해 기준보다 오래 걸린 이펙트 그룹을 진단에 남긴다.
	~EFFECT_SLOW_SCOPE_DIAGNOSTIC() noexcept
	{
		const auto elapsed = GetTickCount64() - start;
		if (elapsed < 50u)
		{
			return;
		}
		try
		{
			Write_EffectFailureDiagnostic(
				phase,
				"elapsed_ms=" + std::to_string(elapsed) + " asset=" + string(asset) + " group=" + string(group));
		}
		catch (...)
		{
		}
	}
};
NS_END
