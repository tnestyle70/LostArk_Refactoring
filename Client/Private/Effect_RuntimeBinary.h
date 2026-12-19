#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

struct EFFECT_DOCUMENT_DESC;

// 저작 도구는 검증한 문서를 게시한다. 제품은 원본 파일을 열지 않고 게시본 하나로 문서를 복원한다.
class CEffectRuntimeBinary final
{
public:
	CEffectRuntimeBinary() = delete;

public:
	// 헤더와 본문 전체를 검증하고 모든 필드를 읽은 뒤에만 기존 문서를 교체한다.
	static bool Read(
		const std::filesystem::path& binaryPath,
		EFFECT_DOCUMENT_DESC& out,
		string& error,
		const array<unsigned char, 32>* pExpectedSourceHash = nullptr);

	// 게시 목록의 원문 지문과 파일 무결성만 확인한다. 아직 실행할 필요가 없는 문서는 생성하지 않는다.
	static bool Verify(
		const std::filesystem::path& binaryPath, const array<unsigned char, 32>& expectedSourceHash, string& error);

	// 원문 지문은 게시기가 읽은 바이트를 기준으로 한다. 실패한 쓰기는 기존 게시본을 덮지 않는다.
	static bool Write(
		const std::filesystem::path& binaryPath,
		const EFFECT_DOCUMENT_DESC& doc,
		const array<unsigned char, 32>& sourceHash,
		string& error);

};

NS_END
