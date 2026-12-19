// 게시 전용 콘솔 도구. 제품과 같은 저작 파서로 검증한 구조체를 바로 기록한다.
#include "Loading_EffectDocumentCodec.h"
#include "../Build/Tool_Defines.h"
#include "Effect_RuntimeBinary.h"
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

using namespace Client;

static bool Compile_Document(const string& id, const filesystem::path& source, const filesystem::path& target, string& error)
{
	ifstream input(source, ios::binary | ios::ate);
	const streamoff size = input.tellg();

	// 판단 1. 저작 파일의 크기를 본문 버퍼에 반영하기 전 비어 있거나 문서 상한을 넘는 입력을 거절한다. 파일 열기가 실패해 길이를 구하지 못한 경우도 이 경로다.
	if (size <= 0 || size > CEffectDocumentCodec::MAXIMUM_DOCUMENT_BYTES)
	{
		error = "Invalid source document size.";
		return false;
	}

	string bytes(static_cast<size_t>(size), '\0');
	input.seekg(0);

	// 판단 2. 처음 잰 길이만큼 읽고 실제 끝에 도달했는지 함께 본다. 읽는 동안 달라졌거나 일부만 도착한 내용을 원본 해시로 게시하지 않는다.
	if (!input.read(bytes.data(), size) || input.peek() != std::char_traits<char>::eof() || input.bad())
	{
		error = "Could not read complete effect source.";
		return false;
	}

	// 파싱한 바로 그 바이트에 지문을 붙인다. 게시기는 교체 직전에 원본과 다시 대조한다.
	array<unsigned char, 32> digest{};
	BCRYPT_ALG_HANDLE algorithm = nullptr;

	// 판단 3. SHA-256을 열 수 없으면 게시기가 대조할 지문을 만들 수 없으므로 파싱과 산출물 기록을 시작하지 않는다.
	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
	{
		error = "Could not open SHA-256.";
		return false;
	}

	const auto status = BCryptHash(
		algorithm,
		nullptr,
		0,
		reinterpret_cast<PUCHAR>(bytes.data()),
		static_cast<ULONG>(bytes.size()),
		digest.data(),
		static_cast<ULONG>(digest.size()));

	BCryptCloseAlgorithmProvider(algorithm, 0);

	// 판단 4. 원본 바이트로부터 해시를 얻지 못하면 진단을 남기고 멈춘다. 열었던 알고리즘 핸들은 이 검사 전에 닫는다.
	if (status < 0)
	{
		error = "Could not hash effect source.";
		return false;
	}

	EFFECT_DOCUMENT_DESC document;

	// 판단 5. 제품 파서가 저작 바이트를 거절하면 도구가 필드를 추측해 보정하지 않고 해당 문서의 실패로 돌려보낸다.
	if (!CEffectDocumentCodec::Parse(bytes, document, error))
	{
		return false;
	}

	// 판단 6. 요청한 ID와 문서 ID가 일치하고 제품용 버전이어야 한다. 원본 추출 계약이나 다른 효과의 문서는 같은 경로에 쓰지 않는다.
	if (id != document.strEffectAssetId || document.bSourceContract ||
		(document.iLoadedFormatVersion != EFFECT_AUTHORING_FORMAT_VERSION &&
		 document.iLoadedFormatVersion != EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION))
	{
		error = "Effect ID or product version does not match.";
		return false;
	}

	// 판단 7. 바이너리 기록이 성공했을 때만 같은 지문으로 다시 읽어 실제 제품 reader가 복원할 수 있는지 확인한다.
	if (!CEffectRuntimeBinary::Write(target, document, digest, error))
	{
		return false;
	}

	// 신규 파일은 교체 전에 직접 복원 및 제품 검증까지 끝낸다.
	EFFECT_DOCUMENT_DESC restored;

	return CEffectRuntimeBinary::Read(target, restored, error, &digest) && restored.strEffectAssetId == id &&
		   CEffectDocumentCodec::Validate(restored, error);
}

int wmain(int argc, wchar_t** argv)
{
	// 판단 1. 이 실행에는 작업 목록 파일 하나가 필요하다. 인자 형태가 다르면 파일을 열기 전에 사용 오류로 끝낸다.
	if (argc != 2)
	{
		return 2;
	}

	ifstream jobs(argv[1]);
	string line;
	size_t count = 0;
	bool failed = false;

	// 판단 2. 작업 목록을 한 줄씩 읽어 효과 ID와 원본·출력 경로를 하나의 게시 작업으로 묶는다.
	while (std::getline(jobs, line))
	{
		istringstream fields(line);
		string id, source, target, error;

		// 판단 2-1. 필드 세 개 중 하나라도 없으면 어느 파일에 쓸지 결정할 수 없으므로 이 작업 목록의 형식 오류로 중단한다.
		if (!std::getline(fields, id, '\t') || !std::getline(fields, source, '\t') || !std::getline(fields, target) ||
			id.empty() || source.empty() || target.empty())
		{
			return 3;
		}

		// 판단 2-2. 식별된 한 효과의 컴파일 실패는 ID와 원인을 기록하고 다음 행을 계속 읽는다. 여러 효과의 문제를 한 번에 보고할 수 있다.
		if (!Compile_Document(
				id,
				u8string(source.begin(), source.end()),
				u8string(target.begin(), target.end()),
				error))
		{
			std::fprintf(stderr, "%s: %s\n", id.c_str(), error.c_str());
			failed = true;
		}

		++count;
	}

	// 판단 3. 개별 작업의 실패가 기록됐으면 오류 코드를 돌려준다. 모두 성공해도 빈 목록이거나 정상 EOF에 도달하지 못했다면 성공으로 집계하지 않는다.
	if (failed)
	{
		return 4;
	}

	return jobs.eof() && count ? 0 : 5;
}
