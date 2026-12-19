#pragma once

#include "ProductEffectProbe_Defines.h"
#include "../Build/Tool_Defines.h"
#include <Windows.h>

NS_BEGIN(ProductEffectProbe)

// Resolve_Resource_Root가 pName에 지정한 환경 변수의 UTF-16 값을 요청한다. 설정이 비어 있으면 다음 경로 후보로 넘어간다.
inline wstring Get_Environment(const wchar_t* pName)
{
	const DWORD Length = GetEnvironmentVariableW(pName, nullptr, 0u);
	// 판단 1. 환경 변수가 없으면 후보 경로를 만들지 않는다. 다음 설정 후보나 프로브의 기본 리소스 위치를 조회하게 한다.
	if (0u == Length)
	{
		return {};
	}
	vector<wchar_t> Buffer(Length, L'\0');
	if (0u == GetEnvironmentVariableW(pName, Buffer.data(), Length))
	{
		return {};
	}
	return Buffer.data();
}

// 경로 진단과 wmain의 JSON 결과가 Windows 문자열을 UTF-8로 기록할 때 쓴다. 잘못된 UTF-16 입력은 빈 문자열이 된다.
inline string To_Utf8(const wstring& Value)
{
	if (Value.empty())
	{
		return {};
	}
	const int Bytes = WideCharToMultiByte(
		CP_UTF8,
		WC_ERR_INVALID_CHARS,
		Value.data(),
		static_cast<int>(Value.size()),
		nullptr,
		0,
		nullptr,
		nullptr);
	// 판단 1. UTF-16을 UTF-8로 옮길 바이트 수를 정하지 못하면 경로를 잘라 보고서에 넣는 대신 빈 결과를 반환한다.
	if (Bytes <= 0)
	{
		return {};
	}
	string Result(static_cast<size_t>(Bytes), '\0');
	WideCharToMultiByte(
		CP_UTF8,
		WC_ERR_INVALID_CHARS,
		Value.data(),
		static_cast<int>(Value.size()),
		Result.data(),
		Bytes,
		nullptr,
		nullptr);
	return Result;
}

// wmain이 경로와 어댑터 이름을 JSON 문자열 안에 쓸 때 호출한다. 따옴표와 제어 바이트를 이스케이프한 내용만 반환한다.
inline string Json_Escape(const string& Value)
{
	ostringstream Output;
	for (const unsigned char Character : Value)
	{
		// 판단 1. 파일 경로와 오류에 들어간 역슬래시·따옴표·제어 문자를 이스케이프해 진단 JSON의 필드 경계를 보존한다.
		switch (Character)
		{
		case '\\':
			Output << "\\\\";
			break;
		case '"':
			Output << "\\\"";
			break;
		case '\b':
			Output << "\\b";
			break;
		case '\f':
			Output << "\\f";
			break;
		case '\n':
			Output << "\\n";
			break;
		case '\r':
			Output << "\\r";
			break;
		case '\t':
			Output << "\\t";
			break;
		default:
			if (Character < 0x20u)
			{
				const char Hex[] = "0123456789abcdef";
				Output << "\\u00" << Hex[(Character >> 4u) & 0xfu] << Hex[Character & 0xfu];
			}
			else
			{
				Output << static_cast<char>(Character);
			}
			break;
		}
	}
	return Output.str();
}

// Resolve_Resource_Root가 후보 경로를 검사한다. 접근 오류와 디렉터리가 아닌 경로는 모두 false로 처리한다.
inline bool Is_Directory(const fs::path& Path)
{
	error_code Error;
	return fs::is_directory(Path, Error) && !Error;
}

// wmain이 리소스 경계를 점검한다. 두 경로를 정규화한 뒤 Windows 경로 요소별로 비교해 Root 자체 또는 그 아래인지 판정한다.
inline bool Is_Within(const fs::path& Root, const fs::path& Candidate)
{
	error_code Error;
	const fs::path CanonicalRoot = fs::weakly_canonical(Root, Error);
	// 판단 1. 정규화 과정에서 오류가 난 경로는 리소스 루트 아래라는 근거가 없다. 구성 요소 비교 전에 허용 대상에서 뺀다.
	if (Error)
	{
		return false;
	}
	const fs::path CanonicalCandidate = fs::weakly_canonical(Candidate, Error);
	if (Error)
	{
		return false;
	}
	auto RootIterator = CanonicalRoot.begin();
	auto CandidateIterator = CanonicalCandidate.begin();
	for (; RootIterator != CanonicalRoot.end(); ++RootIterator, ++CandidateIterator)
	{
		if (CandidateIterator == CanonicalCandidate.end() ||
			0 != _wcsicmp(RootIterator->c_str(), CandidateIterator->c_str()))
		{
			return false;
		}
	}
	return true;
}

// wmain에서 명시한 리소스 환경 변수 순서대로 검사한다. 지정한 경로가 잘못됐으면 OutError를 채워 종료하고, 두 변수 모두 비었을 때 저장소 기본 경로를 검사한다.
inline optional<fs::path> Resolve_Resource_Root(const fs::path& RepositoryRoot, string& OutError)
{
	const array<const wchar_t*, 2> Names = {L"LOSTARK_RESOURCE_ROOT", L"LOSTARK_SHARED_ASSET_ROOT"};
	for (const wchar_t* pName : Names)
	{
		const wstring Configured = Get_Environment(pName);
		// 판단 1. 지정하지 않은 환경 변수는 건너뛰어 다음 리소스 루트 후보를 찾는다. 빈 문자열을 현재 폴더로 잘못 해석하지 않는다.
		if (Configured.empty())
		{
			continue;
		}
		const fs::path Candidate = fs::path(Configured);
		if (!Is_Directory(Candidate))
		{
			OutError = "Product Effect resource root is unavailable: " + To_Utf8(Candidate.wstring());
			return nullopt;
		}
		return fs::absolute(Candidate).lexically_normal();
	}
	const fs::path DefaultRoot = RepositoryRoot / L"Client/Bin/Resources";
	if (!Is_Directory(DefaultRoot))
	{
		OutError = "Product Effect resource root is unavailable: " + To_Utf8(DefaultRoot.wstring());
		return nullopt;
	}
	return fs::absolute(DefaultRoot).lexically_normal();
}

// Validate_Family_Programs와 Draw_Compiled_Effect가 Path의 DXBC를 읽는다. 파일 열기·길이·읽기 실패는 빈 버퍼와 OutError로 전달한다.
inline vector<unsigned char> Read_Bytes(const fs::path& Path, string& OutError)
{
	ifstream Input(Path, ios::binary | ios::ate);
	if (!Input)
	{
		OutError = "compiled effect is missing: " + To_Utf8(Path.wstring());
		return {};
	}
	const streamoff Size = Input.tellg();
	// 판단 1. 설치된 이펙트가 빈 파일이면 실행할 바이트코드가 없다. 셰이더 생성 전에 경로를 포함한 실패를 돌려준다.
	if (Size <= 0)
	{
		OutError = "compiled effect is empty: " + To_Utf8(Path.wstring());
		return {};
	}
	vector<unsigned char> Bytes(static_cast<size_t>(Size));
	Input.seekg(0, ios::beg);
	if (!Input.read(reinterpret_cast<char*>(Bytes.data()), Size))
	{
		OutError = "compiled effect could not be read: " + To_Utf8(Path.wstring());
		return {};
	}
	return Bytes;
}
NS_END
