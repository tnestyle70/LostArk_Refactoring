// CPU 저작기와 기존 CModel decoder가 함께 사용하는 순차 저폴리 형식이다.
#include "BinaryAsset/LowPolyModelBinary.h"
#include "Engine_StdDefines.h"
#include "BinaryAsset/BinaryReader.h"
#include <bcrypt.h>
#include <bit>
#include <cstring>

#pragma comment(lib, "bcrypt.lib")

using namespace Engine;

namespace fs = std::filesystem;
static constexpr size_t MaximumFileBytes = 128u * 1024u * 1024u;
static constexpr uint32_t MaximumMeshes = 4096u;
static constexpr uint32_t MaximumMaterials = 4096u;
static constexpr uint32_t MaximumVertices = 1024u * 1024u;
static constexpr uint32_t MaximumIndices = 3u * 1024u * 1024u;
static constexpr uint32_t KnownChannels = 0x1ffu;
static constexpr uint32_t KnownEvidence = (1u << 18u) - 1u;
static constexpr array<uint8_t, 4> Magic{'L', 'A', 'L', 'P'};
using Digest = array<uint8_t, 32>;

// 대표 호출 위치 · LowPolyModelBinary.cpp의 Hash
// 코덱의 입력·범위 조건이 깨지면 전달받은 진단으로 예외를 발생시킨다. 상위 Encode·Decode가 불완전한 결과의 사용을 막는다.
static void Require(bool condition, const char* message)
{
	// 판단 1. 코덱의 입력·범위 조건이 깨지면 전달받은 진단으로 예외를 발생시킨다.
	if (!condition)
	{
		throw runtime_error(message);
	}
}

// 해시 핸들은 호출 안에서만 소유한다. 읽은 데이터의 인증이 아닌 파일 내부 무결성 검사다.
// 대표 호출 위치 · LowPolyModelBinary.cpp의 ToolHash
static Digest Hash(span<const uint8_t> bytes)
{
	// ToolHash가 한 번의 바이트 해시에 사용하는 BCrypt 알고리즘·해시 핸들을 보관한다. 예외를 포함해 범위를 벗어나면 해시부터 해제한다.
	// 사용 위치 · LowPolyModelBinary.cpp의 Hash.
	struct HashOwner
	{
		BCRYPT_ALG_HANDLE algorithm = nullptr;
		BCRYPT_HASH_HANDLE hash = nullptr;
		// 판단 1. 해시 객체를 먼저 없애고 알고리즘 공급자 핸들을 닫아 중간 실패에서도 BCrypt 자원을 회수한다.
		// 호출 위치 · LowPolyModelBinary.cpp의 Hash가 지역 해시 소유 객체로 보관한다. 정상 반환이나 오류로 해당 블록을 벗어나면 소멸한다.
		~HashOwner()
		{
			if (hash)
			{
				BCryptDestroyHash(hash);
			}

			if (algorithm)
			{
				BCryptCloseAlgorithmProvider(algorithm, 0u);
			}
		}
	} owner;

	Require(
		bytes.size() <= ULONG_MAX &&
			BCryptOpenAlgorithmProvider(&owner.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) >= 0 &&
			BCryptCreateHash(owner.algorithm, &owner.hash, nullptr, 0u, nullptr, 0u, 0u) >= 0 &&
			BCryptHashData(owner.hash, const_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), 0u) >= 0,
		"LALP SHA256 initialization/update failed.");
	Digest result{};

	Require(
		BCryptFinishHash(owner.hash, result.data(), static_cast<ULONG>(result.size()), 0u) >= 0,
		"LALP SHA256 finish failed.");

	return result;
}

// 대표 호출 위치 · LowPolyModelBinary.cpp의 ToolHash
// path를 Win32 I/O 경로로 열고 파일 크기를 확인한 뒤 전체 바이트를 읽는다. 호출자는 완성된 배열을 해시 또는 디코딩에 사용한다.
static vector<uint8_t> ReadFile(const fs::path& path)
{
	ifstream stream(CBinaryReader::Win32IoPath(path), std::ios::binary | std::ios::ate);

	Require(bool(stream), "Cannot open LALP/source file.");

	const std::streamoff size = stream.tellg();

	Require(size > 0 && uint64_t(size) <= MaximumFileBytes, "LALP/source file exceeds 128 MiB or is empty.");
	vector<uint8_t> bytes(static_cast<size_t>(size));
	stream.seekg(0);
	Require(bool(stream.read(reinterpret_cast<char*>(bytes.data()), size)), "LALP/source read was incomplete.");

	return bytes;
}

// 호출 위치 · LowPolyModelBinary.cpp의 Write_Metadata
// 현재 코덱 모듈의 해시를 프로세스 안에서 한 번 계산해 이후 LALP 산출물의 도구 식별값으로 재사용한다.
static Digest ToolHash()
{
	// 한 프로세스의 고정 codec 모듈은 한 번만 해시한다. 모델별 결과에는 같은 도구 identity가 기록된다.
	static const Digest digest = []
	{
		HMODULE module = nullptr;

		Require(
			GetModuleHandleExW(
				GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCWSTR>(&ToolHash),
				&module) != FALSE,
			"Cannot identify LALP codec module.");
		vector<wchar_t> path(32768u);
		const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));

		Require(length != 0u && length < path.size(), "Cannot identify LALP codec path.");
		return Hash(ReadFile(fs::path(path.data())));
	}();

	return digest;
}

// 대표 호출 위치 · LowPolyModelBinary.cpp의 Writer::Text
// 저장 문자열에 내장 NUL이 없고 Win32가 엄격한 UTF-8로 해석할 수 있는지 확인한다.
static bool ValidUtf8(const string& value)
{
	return value.find('\0') == string::npos && (value.empty() || MultiByteToWideChar(
																	 CP_UTF8,
																	 MB_ERR_INVALID_CHARS,
																	 value.data(),
																	 static_cast<int>(value.size()),
																	 nullptr,
																	 0) > 0);
}

// 호출 위치 · LowPolyModelBinary.cpp의 Check_Contained
// Win32 확장 경로의 드라이브·UNC 접두사를 논리 경로 형태로 바꿔 루트 포함 여부를 같은 기준으로 비교한다.
static fs::path LogicalPath(const fs::path& path)
{
	const auto& text = path.native();

	// 판단 1. Win32 확장 경로의 드라이브·UNC 접두사를 논리 경로 형태로 바꿔 루트 포함 여부를 같은 기준으로 비교한다.
	if (text.rfind(L"\\\\?\\UNC\\", 0u) == 0u)
	{
		return fs::path(L"\\\\" + text.substr(8u));
	}

	if (text.rfind(L"\\\\?\\", 0u) == 0u)
	{
		return fs::path(text.substr(4u));
	}

	return path;
}

// 대표 호출 위치 · LowPolyModelBinary.cpp의 Check_Contained
// 저장할 리소스 경로가 상대 경로인지 확인하고 루트 성분이나 상위 이동을 거부해 기준 디렉터리를 벗어나지 않게 한다.
static bool SafeRelative(const fs::path& relative)
{
	// 판단 1. 저장할 리소스 경로가 상대 경로인지 확인하고 루트 성분이나 상위 이동을 거부해 기준 디렉터리를 벗어나지 않게 한다.
	if (relative.empty() || relative.is_absolute() || relative.has_root_name() || relative.has_root_directory())
	{
		return false;
	}

	for (const auto& part : relative)
	{
		if (part == L".." || part == L"." || part.native().find(L':') != wstring::npos)
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · LowPolyModelBinary.cpp의 Writer::Path
// root와 path를 실제 파일시스템 기준으로 정규화한 뒤 리소스가 지정 루트 밖을 가리키는지 검사한다.
static void Check_Contained(const fs::path& root, const fs::path& path)
{
	const fs::path actualRoot = LogicalPath(fs::weakly_canonical(CBinaryReader::Win32IoPath(root)));
	const fs::path actual = LogicalPath(fs::weakly_canonical(CBinaryReader::Win32IoPath(path)));

	Require(SafeRelative(actual.lexically_relative(actualRoot)), "LALP texture/source escapes assetRoot.");
}

// primitive 별 순서를 고정한다. Raw는 magic/digest/UTF-8 byte에만 쓰며 구조체에는 사용하지 않는다.
class Writer final
{
public:
	// 대표 호출 위치 · LowPolyModelBinary.cpp의 Writer::Value
	// 현재 출력 크기와 추가 바이트 수가 파일 한도를 넘지 않을 때만 value를 뒤에 이어 쓴다.
	void Raw(span<const uint8_t> value)
	{
		Require(
			value.size() <= MaximumFileBytes && bytes.size() <= MaximumFileBytes - value.size(),
			"LALP output exceeds 128 MiB.");
		bytes.insert(bytes.end(), value.begin(), value.end());
	}
	// 대표 호출 위치 · LowPolyModelBinary.cpp의 Writer::Value
	// 32비트 정수의 낮은 바이트부터 네 바이트를 기록해 플랫폼의 기본 정수 배치에 의존하지 않는 형식을 만든다.
	void Value(uint32_t value)
	{
		const array<uint8_t, 4> encoded{
			uint8_t(value),
			uint8_t(value >> 8u),
			uint8_t(value >> 16u),
			uint8_t(value >> 24u)};

		Raw(encoded);
	}
	// 하위 32비트와 상위 32비트를 순서대로 기록해 Reader가 같은 순서로 64비트 값을 복원하게 한다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode 경로에서 기록 형식과 필드의 정적 타입에 따라 Writer::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(uint64_t value)
	{
		Value(static_cast<uint32_t>(value));
		Value(static_cast<uint32_t>(value >> 32u));
	}
	// 호출 위치 · LowPolyModelBinary.cpp의 Write_Metadata
	// 불리언 필드를 0 또는 1인 32비트 정수로 저장해 bool의 메모리 크기가 파일에 노출되지 않게 한다.
	void Value(bool value)
	{
		Value(uint32_t(value));
	}
	// 대표 호출 위치 · LowPolyModelBinary.cpp의 Writer::Value
	// 유한한 실수만 32비트 비트 패턴으로 바꿔 기록한다. 비유한 값으로 만들어진 모델 파일을 쓰지 않는다.
	void Value(float value)
	{
		Require(std::isfinite(value), "LALP contains a non-finite float.");
		Value(std::bit_cast<uint32_t>(value));
	}
	// 성분 또는 열거값을 포맷이 정한 스칼라 순서로 기록한다. 구조체의 패딩을 원본 바이트처럼 덤프하지 않는다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode 경로에서 기록 형식과 필드의 정적 타입에 따라 Writer::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(const float2_t& value)
	{
		Value(value.x);
		Value(value.y);
	}
	// 성분 또는 열거값을 포맷이 정한 스칼라 순서로 기록한다. 구조체의 패딩을 원본 바이트처럼 덤프하지 않는다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode 경로에서 기록 형식과 필드의 정적 타입에 따라 Writer::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(const float3_t& value)
	{
		Value(value.x);
		Value(value.y);
		Value(value.z);
	}
	// 성분 또는 열거값을 포맷이 정한 스칼라 순서로 기록한다. 구조체의 패딩을 원본 바이트처럼 덤프하지 않는다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode 경로에서 기록 형식과 필드의 정적 타입에 따라 Writer::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(const float4_t& value)
	{
		Value(value.x);
		Value(value.y);
		Value(value.z);
		Value(value.w);
	}
	fs::path root;
	vector<uint8_t> bytes;
	template <class T>
		requires std::is_enum_v<T>
	// 성분 또는 열거값을 포맷이 정한 스칼라 순서로 기록한다. 구조체의 패딩을 원본 바이트처럼 덤프하지 않는다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode 경로에서 기록 형식과 필드의 정적 타입에 따라 Writer::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(T value)
	{
		Value(static_cast<uint32_t>(value));
	}
	// 대표 호출 위치 · LowPolyModelBinary.cpp의 Writer::Path
	// UTF-8 문자열의 길이와 maximum을 확인한 뒤 문자열 길이와 실제 바이트를 이어 쓴다.
	void Text(const string& value, uint32_t maximum = 4096u)
	{
		Require(value.size() <= maximum && ValidUtf8(value), "Invalid LALP UTF-8 text or text length.");
		Value(static_cast<uint32_t>(value.size()));
		Raw(span<const uint8_t>(reinterpret_cast<const uint8_t*>(value.data()), value.size()));
	}
	// 경로를 기준 root의 상대 경로로 확인한 뒤 LALP 문자열 필드로 저장해 다른 설치 폴더에서도 해석할 수 있게 한다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode 경로에서 재질 텍스처 경로를 Writer로 처리하는 직렬화 코드가 호출한다.
	void Path(const fs::path& value)
	{
		// 판단 1. 경로를 기준 root의 상대 경로로 확인한 뒤 LALP 문자열 필드로 저장해 다른 설치 폴더에서도 해석할 수 있게 한다.
		if (value.empty())
		{
			Text({});
			return;
		}

		Require(value.is_absolute(), "LALP texture must be resolved before encoding.");

		const fs::path relative = value.lexically_normal().lexically_relative(root);

		Require(SafeRelative(relative), "LALP texture is not relative to assetRoot.");
		Check_Contained(root, value);

		const auto utf8 = relative.generic_u8string();

		Text(string(reinterpret_cast<const char*>(utf8.data()), utf8.size()));
	}

public:
	// 경로 필드를 상대 경로로 기록할 기준 root를 보관하고 빈 바이트 배열에서 직렬화를 시작한다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode가 파일 한 건을 처리하는 동안 지역 Writer를 생성하여 보관한다.
	explicit Writer(const fs::path& root) : root(root.lexically_normal())
	{
	}
};

class Reader final
{
public:
	// 대표 호출 위치 · LowPolyModelBinary.cpp의 Reader::Raw
	// 현재 커서 뒤에 남은 바이트 수를 계산해 이후 Raw가 끝을 넘어 읽지 않게 한다.
	size_t Remaining() const
	{
		return bytes.size() - position;
	}
	// 대표 호출 위치 · LowPolyModelBinary.cpp의 Reader::Value
	// count만큼 남아 있는지 검사한 뒤 그 구간을 차용하는 span을 돌려주고 읽기 커서를 전진시킨다.
	span<const uint8_t> Raw(size_t count)
	{
		Require(count <= Remaining(), "Truncated LALP category.");

		const auto result = bytes.subspan(position, count);
		position += count;

		return result;
	}
	// 대표 호출 위치 · LowPolyModelBinary.cpp의 Reader::Value
	// 다음 네 바이트를 리틀엔디언 순서로 조립해 value에 기록한다. 범위 검사는 Raw가 먼저 수행한다.
	void Value(uint32_t& value)
	{
		const auto encoded = Raw(4u);
		value = uint32_t(encoded[0]) | (uint32_t(encoded[1]) << 8u) | (uint32_t(encoded[2]) << 16u) |
				(uint32_t(encoded[3]) << 24u);
	}
	// 연속된 두 32비트 값을 하위·상위 단어로 읽어 value에 64비트 정수를 복원한다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode 경로에서 기록 형식과 필드의 정적 타입에 따라 Reader::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(uint64_t& value)
	{
		uint32_t low = 0u, high = 0u;

		Value(low);
		Value(high);
		value = uint64_t(low) | (uint64_t(high) << 32u);
	}
	// 호출 위치 · LowPolyModelBinary.cpp의 Read_Metadata
	// 저장된 32비트 필드가 허용된 불리언 값인지 검증한 뒤 value에 복원한다.
	void Value(bool& value)
	{
		uint32_t encoded = 0u;

		Value(encoded);
		Require(encoded <= 1u, "Unknown LALP boolean value.");
		value = encoded != 0u;
	}
	// 대표 호출 위치 · LowPolyModelBinary.cpp의 Reader::Value
	// 32비트 저장 패턴을 실수로 복원하고 유한성을 검사해 후속 좌표·재질 계산에 넘긴다.
	void Value(float& value)
	{
		uint32_t encoded = 0u;

		Value(encoded);
		value = std::bit_cast<float>(encoded);
		Require(std::isfinite(value), "LALP contains a non-finite float.");
	}
	// 정해진 스칼라 순서로 각 성분 또는 열거값을 복원한다. Writer의 오버로드와 같은 필드 순서를 지켜야 한다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode 경로에서 기록 형식과 필드의 정적 타입에 따라 Reader::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(float2_t& value)
	{
		Value(value.x);
		Value(value.y);
	}
	// 정해진 스칼라 순서로 각 성분 또는 열거값을 복원한다. Writer의 오버로드와 같은 필드 순서를 지켜야 한다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode 경로에서 기록 형식과 필드의 정적 타입에 따라 Reader::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(float3_t& value)
	{
		Value(value.x);
		Value(value.y);
		Value(value.z);
	}
	// 정해진 스칼라 순서로 각 성분 또는 열거값을 복원한다. Writer의 오버로드와 같은 필드 순서를 지켜야 한다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode 경로에서 기록 형식과 필드의 정적 타입에 따라 Reader::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(float4_t& value)
	{
		Value(value.x);
		Value(value.y);
		Value(value.z);
		Value(value.w);
	}
	fs::path root;
	span<const uint8_t> bytes;
	size_t position = 0u;
	template <class T>
		requires std::is_enum_v<T>
	// 정해진 스칼라 순서로 각 성분 또는 열거값을 복원한다. Writer의 오버로드와 같은 필드 순서를 지켜야 한다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode 경로에서 기록 형식과 필드의 정적 타입에 따라 Reader::Value 오버로드를 선택한다. 구체 입력형은 아래 시그니처를 따른다.
	void Value(T& value)
	{
		uint32_t encoded = 0u;

		Value(encoded);
		value = static_cast<T>(encoded);
	}
	// 대표 호출 위치 · LowPolyModelBinary.cpp의 Reader::Path
	// 저장 길이·remaining·UTF-8 조건을 확인해 문자열을 읽는다. maximum은 해당 필드에 허용한 바이트 한도다.
	void Text(string& value, uint32_t maximum = 4096u)
	{
		uint32_t count = 0u;

		Value(count);
		Require(count <= maximum, "LALP text exceeds its bound.");

		const auto text = Raw(count);
		value.assign(reinterpret_cast<const char*>(text.data()), text.size());
		Require(ValidUtf8(value), "Invalid LALP UTF-8 text.");
	}
	// 저장된 상대 경로를 root에 결합해 실제 포함 관계를 확인한 뒤 파일을 찾을 런타임 경로를 만든다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode 경로에서 재질 텍스처 경로를 Reader로 처리하는 직렬화 코드가 호출한다.
	void Path(fs::path& value)
	{
		string text;

		Text(text);

		// 판단 1. 저장된 상대 경로를 root에 결합해 실제 포함 관계를 확인한 뒤 파일을 찾을 런타임 경로를 만든다.
		if (text.empty())
		{
			value.clear();
			return;
		}

		const fs::path relative(std::u8string(text.begin(), text.end()));

		Require(SafeRelative(relative), "Invalid LALP relative texture path.");
		value = (root / relative).lexically_normal();
		Check_Contained(root, value);
	}

public:
	// root와 입력 바이트를 차용하고 읽기 커서를 처음에 둔다. 개별 필드가 입력 수명 안에서 순서대로 소비된다.
	// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode가 파일 한 건을 처리하는 동안 지역 Reader를 생성하여 보관한다.
	Reader(const fs::path& root, span<const uint8_t> bytes) : root(root.lexically_normal()), bytes(bytes)
	{
	}
};

// 각 transfer는 저장과 읽기에서 같은 명시 필드 순서를 사용한다. 신규 필드는 버전 변경 없이 추측하지 않는다.
// 호출 위치 · LowPolyModelBinary.cpp의 Material
template <class IO, class T> static void ColorTint(IO& io, T& value)
{
	io.Value(value.isEnabled);
	io.Value(value.isHairMask);
	io.Value(value.vDiffuse);
	io.Value(value.vRegionA);
	io.Value(value.vRegionB);
	io.Value(value.vRegionC);
}

// 호출 위치 · LowPolyModelBinary.cpp의 Surface
// Writer와 Reader가 캐릭터 프로그램·상수·텍스처 필드를 같은 순서로 방문해 왕복할 수 있게 한다.
template <class IO, class T> static void Character(IO& io, T& value)
{
	io.Value(value.program);
	io.Value(value.baseTextureMask);
	io.Value(value.lightTextureMask);
	io.Value(value.requiredExtraUVMask);

	// 판단 1. Writer와 Reader가 캐릭터 프로그램·상수·텍스처 필드를 같은 순서로 방문해 왕복할 수 있게 한다.
	for (auto& item : value.baseConstants)
	{
		io.Value(item);
	}

	for (auto& item : value.lightConstants)
	{
		io.Value(item);
	}
}

// 호출 위치 · LowPolyModelBinary.cpp의 Surface
// 특수 표면의 플래그와 입력 채널 순서를 한 루틴에 모아 저폴리 파일을 쓸 때와 읽을 때의 재질 계약을 맞춘다.
template <class IO, class T> static void Special(IO& io, T& value)
{
	io.Value(value.flags);
	io.Value(value.normalTiling);
	io.Value(value.iceCoreColor);
	io.Value(value.iceOuterColor);
	io.Value(value.iceBlend);
	io.Value(value.iceBumpOffset);
	io.Value(value.wetParameters);
	io.Value(value.wetSpecularPower);

	// 판단 1. 특수 표면의 플래그와 입력 채널 순서를 한 루틴에 모아 저폴리 파일을 쓸 때와 읽을 때의 재질 계약을 맞춘다.
	for (auto& item : value.blendDiffuse)
	{
		io.Value(item);
	}

	for (auto& item : value.blendSpecular)
	{
		io.Value(item);
	}

	for (auto& item : value.blendLayers)
	{
		io.Value(item);
	}

	io.Value(value.blendSharpness);
	io.Value(value.maskSRGB);
	io.Value(value.blendGSRGB);
	io.Value(value.blendBSRGB);
}

// 호출 위치 · LowPolyModelBinary.cpp의 Surface
// 지형 레이어·그리드·텍스처 입력을 같은 순서로 직렬화·복원해 파생 모델이 원본의 지형 표면을 유지하게 한다.
template <class IO, class T> static void Landscape(IO& io, T& value)
{
	io.Value(value.layerMask);
	io.Value(value.normalMask);
	io.Value(value.weightmapCount);
	io.Value(value.grid);
	io.Value(value.weightmapScaleBias);
	io.Value(value.heightmapScaleBias);

	// 판단 1. 지형 레이어·그리드·텍스처 입력을 같은 순서로 직렬화·복원해 파생 모델이 원본의 지형 표면을 유지하게 한다.
	for (auto& item : value.uv)
	{
		io.Value(item);
	}

	for (auto& item : value.diffuse)
	{
		io.Value(item);
	}

	for (auto& item : value.specular)
	{
		io.Value(item);
	}

	for (auto& item : value.factors)
	{
		io.Value(item);
	}

	for (auto& item : value.weight)
	{
		io.Value(item);
	}

	for (auto& item : value.diffuseSRGB)
	{
		io.Value(item);
	}
}

// 호출 위치 · LowPolyModelBinary.cpp의 Material
// 표면 종류와 원본 프로그램별 재질 입력을 IO에 순서대로 전달한다. Reader와 Writer가 같은 함수에서 순서를 공유한다.
template <class IO, class T> static void Surface(IO& io, T& value)
{
	io.Value(value.renderMode);
	io.Value(value.cullMode);
	io.Value(value.family);
	io.Value(value.pbrAlphaMasked);
	Character(io, value.sourceCharacter);
	io.Value(value.sourceBgFlags);
	io.Value(value.sourceBgUnlit);
	io.Value(value.sourceBgBump);
	io.Value(value.sourceBgUV);
	io.Value(value.sourceBgFlicker);
	io.Value(value.sourceBgSubspecular);
	io.Value(value.sourceBgRimlight);
	io.Value(value.sourceBgSpecularSaturation);
	io.Value(value.sourceBgPanning);
	Special(io, value.sourceSpecial);
	Landscape(io, value.sourceLandscape);
	io.Value(value.sourceFoliageFlags);
	io.Value(value.sourceFoliageTransmission);
	io.Value(value.sourceFoliageMaskSRGB);
	io.Value(value.sourceFoliageWind);
	io.Value(value.sourceFoliageWindProgram);
	io.Value(value.sourceFoliageWindLocalCenter);
	io.Value(value.sourceFoliageWindLocalBounds);
	io.Value(value.sourceFoliageWindActorPosition);
	io.Value(value.sourceFoliageWindDirectionSpeed);
	io.Value(value.sourceFoliageWindPlayerPosition);

	// 판단 1. 표면 종류와 원본 프로그램별 재질 입력을 IO에 순서대로 전달한다. Reader와 Writer가 같은 함수에서 순서를 공유한다.
	for (auto& item : value.sourceFoliageWindScalars)
	{
		io.Value(item);
	}

	io.Value(value.overlayColor);
	io.Value(value.overlayTiling);
	io.Value(value.overlayNormalIntensity);
	io.Value(value.overlaySharpness);
	io.Value(value.overlayBrightness);
	io.Value(value.overlaySaturation);
	io.Value(value.overlaySpecularIntensity);
	io.Value(value.overlaySRGB);
	io.Value(value.overlaySeparateSpecular);
	io.Value(value.sourceOverlayFlags);
	io.Value(value.sourceOverlayDirection);
	io.Value(value.diffuseBrightness);
	io.Value(value.normalIntensity);
	io.Value(value.specularIntensity);
	io.Value(value.specularPower);
	io.Value(value.reflectionIntensity);
	io.Value(value.reflectionContrast);
	io.Value(value.reflectionTiling);
	io.Value(value.diffuseSaturation);
	io.Value(value.diffuseColor);
	io.Value(value.specularColor);
	io.Value(value.reflectionColor);
	io.Value(value.diffuseSRGB);
	io.Value(value.specularSRGB);
	io.Value(value.reflectionSRGB);
	io.Value(value.ormSRGB);
	io.Value(value.castsShadow);
	io.Value(value.hasEmissive);
	io.Value(value.emissiveColor);
	io.Value(value.emissiveIntensity);
	io.Value(value.emissiveUVTiling);
	io.Value(value.emissiveFlickerMinimum);
	io.Value(value.emissiveFlickerSpeed);
	io.Value(value.emissivePhaseOffset);
	io.Value(value.emissiveSRGB);
	io.Value(value.uvTiling);
	io.Value(value.uvFixedNormal);
	io.Value(value.useWorldReflection);
	io.Value(value.detailNormalIntensity);
	io.Value(value.detailNormalTiling);
	io.Value(value.metallicIntensity);
	io.Value(value.metallicPower);
	io.Value(value.roughnessIntensity);
	io.Value(value.roughnessPower);
	io.Value(value.aoIntensity);
	io.Value(value.aoPower);
	io.Value(value.specularPBRIntensity);
	io.Value(value.nonmetallicBrightness);
	io.Value(value.metallicBrightness);
	io.Value(value.minimumRoughness);
	io.Value(value.reflectionOriginOffset);
	io.Value(value.vertexAlpha);
	io.Value(value.hasBakedLighting);
	io.Value(value.bakedLightingSRGB);
	io.Value(value.hasStaticShadow);
	io.Value(value.staticShadowChannel);
	io.Value(value.staticShadowTransfer);
	io.Value(value.hasEnvironmentCube);
	io.Value(value.environmentColor);
	io.Value(value.environmentRotation);
	io.Value(value.environmentLegacyEnabled);
	io.Value(value.hasSourceIndirect);

	for (auto& item : value.sourceIndirectSH)
	{
		io.Value(item);
	}

	io.Value(value.sourceIndirectColor);
	io.Value(value.sourceIndirectRotation);
	io.Value(value.sourceUpperSkyColor);
	io.Value(value.sourceLowerSkyColor);
	io.Value(value.sourceAmbientAndSkyFactor);
	Require(
		value.renderMode <= MODEL_SURFACE_RENDER_MODE::WATER && value.cullMode <= MODEL_SURFACE_CULL_MODE::TWO_SIDED &&
			value.family <= MODEL_SURFACE_FAMILY::SOURCE_LANDSCAPE_OPAQUE,
		"Unknown LALP material enum.");
	Require(
		(value.sourceBgFlags & ~65535u) == 0u && (value.sourceFoliageFlags & ~127u) == 0u &&
			value.sourceBgFlicker <= 2u && value.staticShadowChannel <= 3u,
		"Unknown LALP material flags.");
	Require(!value.sourceFoliageWind || value.Has_ValidSourceFoliageWindProgramInputs(), "Invalid LALP wind inputs.");
	Require(
		value.family != MODEL_SURFACE_FAMILY::SOURCE_LANDSCAPE_OPAQUE || value.sourceLandscape.Has_ValidInputs(),
		"Invalid LALP landscape inputs.");
}

// 재질 이름·표면과 텍스처 경로 등 메시의 재질 인덱스가 가리킬 데이터를 LALP 재질 레코드로 읽거나 쓴다.
// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode, LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode.
template <class IO, class T> static void Material(IO& io, T& value)
{
	io.Text(value.name, 1024u);
	io.Value(value.nameHash);
	io.Value(value.diffuseMirrorU);
	io.Path(value.diffusePath);
	io.Path(value.normalPath);
	io.Path(value.specularPath);
	io.Path(value.emissivePath);
	io.Path(value.opacityPath);
	io.Path(value.ormPath);
	io.Path(value.metallicPath);
	io.Path(value.roughnessPath);
	io.Path(value.ambientOcclusionPath);
	io.Path(value.colorMaskPath);
	ColorTint(io, value.colorTint);
	Surface(io, value.surface);
	io.Path(value.surfaceSpecularPath);
	io.Path(value.reflectionPath);
	io.Path(value.surfaceDiffusePath);
	io.Path(value.surfaceNormalPath);
	io.Path(value.overlayDiffusePath);
	io.Path(value.overlayNormalPath);
	io.Path(value.detailNormalPath);
	io.Path(value.surfaceORMPath);
	io.Path(value.sourceFoliageMaskPath);
	io.Path(value.sourceSpecialMaskPath);
	io.Path(value.sourceBlendDiffuseGPath);
	io.Path(value.sourceBlendDiffuseBPath);
	io.Path(value.sourceBlendNormalGPath);
	io.Path(value.sourceBlendNormalBPath);
	io.Path(value.surfaceEmissivePath);

	// 판단 1. 텍스처마다 저해상도 패키지에 필요한 경로를 같은 순서로 기록하거나 읽는다. 캐릭터 레이어와 지형의 diffuse·normal을 구분해야 역직렬화 때 재질 슬롯이 바뀌지 않는다.
	for (auto& texture : value.sourceCharacterTextures)
	{
		io.Path(texture.path);
		io.Value(texture.srgb);
	}

	for (auto& texture : value.sourceLandscapeTextures.diffuse)
	{
		io.Path(texture);
	}

	for (auto& texture : value.sourceLandscapeTextures.normal)
	{
		io.Path(texture);
	}

	for (auto& texture : value.sourceLandscapeTextures.weightmaps)
	{
		io.Path(texture);
	}

	io.Path(value.sourceLandscapeTextures.heightmap);
	io.Path(value.bakedAveragePath);
	io.Path(value.bakedDirectionalPath);
	io.Path(value.staticShadowPath);
	io.Path(value.environmentCubePath);
	io.Path(value.environmentBRDFPath);
	io.Path(value.sourceIndirectCubePath);
	io.Path(value.sourceIndirectBRDFPath);
}

// 정점 위치·표면 basis·UV·색 채널을 파일에 정의한 순서로 방문해 CPU 정점 배치의 패딩과 독립적으로 처리한다.
// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode, LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode.
template <class IO, class T> static void Vertex(IO& io, T& value)
{
	io.Value(value.vPosition);
	io.Value(value.vNormal);
	io.Value(value.vTangent);
	io.Value(value.vBinormal);
	io.Value(value.vTexcoord);
	io.Value(value.vTexcoord1);
	io.Value(value.color0Rgba8);
	io.Value(value.vTexcoord2);
}

// 경계의 유효성 및 범위 성분을 IO로 전달해 저폴리 메시의 공간 경계를 같은 형식으로 읽고 쓴다.
// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode, LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode.
template <class IO, class T> static void Bounds(IO& io, T& value)
{
	io.Value(value.minimum);
	io.Value(value.maximum);
	io.Value(value.center);
	io.Value(value.radius);
}

// 대표 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode
// 실제 메시 정점에서 기하 범위를 다시 구해 파일에 기록된 경계와 대조할 기준을 만든다.
static MODEL_MESH_BOUNDS_DATA CalculateBounds(const MODEL_MESH_DATA& mesh)
{
	Require(!mesh.vertices.empty(), "LALP mesh has no vertices.");
	MODEL_MESH_BOUNDS_DATA bounds;
	bounds.present = true;
	bounds.minimum = bounds.maximum = mesh.vertices.front().vPosition;

	// 판단 1. 실제 메시 정점에서 기하 범위를 다시 구해 파일에 기록된 경계와 대조할 기준을 만든다.
	for (const auto& vertex : mesh.vertices)
	{
		const float3_t& p = vertex.vPosition;

		Require(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z), "Non-finite LALP position.");
		bounds.minimum.x = (std::min)(bounds.minimum.x, p.x);
		bounds.maximum.x = (std::max)(bounds.maximum.x, p.x);
		bounds.minimum.y = (std::min)(bounds.minimum.y, p.y);
		bounds.maximum.y = (std::max)(bounds.maximum.y, p.y);
		bounds.minimum.z = (std::min)(bounds.minimum.z, p.z);
		bounds.maximum.z = (std::max)(bounds.maximum.z, p.z);
	}

	bounds.center = {
		float((double(bounds.minimum.x) + bounds.maximum.x) * .5),
		float((double(bounds.minimum.y) + bounds.maximum.y) * .5),
		float((double(bounds.minimum.z) + bounds.maximum.z) * .5)};
	double squared = 0.;

	for (const auto& vertex : mesh.vertices)
	{
		const double x = double(vertex.vPosition.x) - bounds.center.x;
		const double y = double(vertex.vPosition.y) - bounds.center.y;
		const double z = double(vertex.vPosition.z) - bounds.center.z;
		squared = (std::max)(squared, x * x + y * y + z * z);
	}

	bounds.radius = float(std::sqrt(squared));
	Require(std::isfinite(bounds.radius), "LALP bounds overflow.");

	return bounds;
}

// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode
// 저장된 경계와 재구성한 경계가 같은지 비교해 잘못된 메시 경계를 승인하지 않도록 한다.
static bool SameBounds(const MODEL_MESH_BOUNDS_DATA& a, const MODEL_MESH_BOUNDS_DATA& b)
{
	const auto same3 = [](const float3_t& x, const float3_t& y)
	{
		return x.x == y.x && x.y == y.y && x.z == y.z;
	};

	return same3(a.minimum, b.minimum) && same3(a.maximum, b.maximum) && same3(a.center, b.center) &&
		   a.radius == b.radius;
}

// 대표 호출 위치 · LowPolyModelBinary.cpp의 Write_Metadata
// 디코딩한 기하 메타데이터의 형식·채널·근거 필드를 검사해 지원하지 않는 입력이 정적 모델로 처리되지 않게 한다.
static void ValidateMetadata(const MODEL_GEOMETRY_METADATA_DATA& value)
{
	Require(
		(value.channelMask & ~KnownChannels) == 0u && (value.evidenceFlags & ~KnownEvidence) == 0u &&
			std::isfinite(value.sourceToWModelScale) && value.sourceToWModelScale > 0.f &&
			std::isfinite(value.geometryPreScale) && value.geometryPreScale > 0.f,
		"Invalid LALP geometry metadata.");
	Require(
		!value.present || ((value.channelMask & 15u) == 15u && (value.channelMask & 16u) == 0u),
		"LALP metadata requires static position/normal/UV/tangent channels.");
}

// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode
// 검증할 기하 메타데이터를 Writer가 읽기와 동일한 필드 순서로 바이트 배열에 기록한다.
static void Write_Metadata(Writer& writer, const MODEL_GEOMETRY_METADATA_DATA& value)
{
	ValidateMetadata(value);
	writer.Value(value.present);
	writer.Value(uint32_t(value.versionMajor));
	writer.Value(uint32_t(value.versionMinor));
	writer.Value(value.channelMask);
	writer.Value(value.evidenceFlags);
	writer.Value(value.sourceToWModelScale);
	writer.Value(value.geometryPreScale);
	writer.Raw(value.sourceGltfSha256);
	writer.Raw(value.sourceBufferSetSha256);
	writer.Raw(value.sourcePackageObservedUnboundSha256);
	writer.Raw(value.sourceObjectPathHash);
	writer.Raw(value.legacyConverterObservedUnboundSha256);
	writer.Raw(ToolHash());
	writer.Raw(value.sourceExportReceiptSha256);
	writer.Raw(value.legacyCookReceiptSha256);
}

// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelDecoder::Decode
// Writer가 기록한 순서로 메타데이터를 복원하고 후속 검증에서 현재 기하와의 일치를 확인한다.
static void Read_Metadata(Reader& reader, MODEL_GEOMETRY_METADATA_DATA& value)
{
	uint32_t major = 0u, minor = 0u;
	reader.Value(value.present);
	reader.Value(major);
	reader.Value(minor);
	Require(major <= UINT16_MAX && minor <= UINT16_MAX, "LALP source format version overflow.");
	value.versionMajor = static_cast<uint16_t>(major);
	value.versionMinor = static_cast<uint16_t>(minor);
	reader.Value(value.channelMask);
	reader.Value(value.evidenceFlags);
	reader.Value(value.sourceToWModelScale);
	reader.Value(value.geometryPreScale);

	const auto digest = [&reader](Digest& output)
	{
		const auto bytes = reader.Raw(output.size());
		std::copy(bytes.begin(), bytes.end(), output.begin());
	};

	digest(value.sourceGltfSha256);
	digest(value.sourceBufferSetSha256);
	digest(value.sourcePackageObservedUnboundSha256);
	digest(value.sourceObjectPathHash);
	digest(value.legacyConverterObservedUnboundSha256);
	digest(value.geometryToolSha256);
	digest(value.sourceExportReceiptSha256);
	digest(value.legacyCookReceiptSha256);
	ValidateMetadata(value);
}

// 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode
// 메시의 정점 채널·지원 여부를 파일의 비트 플래그로 구성해 디코더가 어떤 데이터가 따라오는지 알 수 있게 한다.
static uint32_t MeshFlags(const MODEL_MESH_DATA& mesh)
{
	return (mesh.hasColor0 ? 1u : 0u) | (mesh.hasTexcoord1 ? 2u : 0u) | (mesh.hasTexcoord2 ? 4u : 0u) |
		   (!mesh.tangentHandedness.empty() ? 8u : 0u);
}

// 대표 호출 위치 · LowPolyModelBinary.cpp의 CLowPolyModelBinary::Encode
// 정점·인덱스·재질 범위와 저장된 기하 정보를 검사한다. materials는 이 메시가 참조할 수 있는 재질 배열의 크기다.
static void Validate_Mesh(const MODEL_MESH_DATA& mesh, size_t materials)
{
	Require(
		mesh.vertexKind == MODEL_VERTEX_KIND::STATIC && mesh.skinnedVertices.empty() && !mesh.name.empty() &&
			mesh.name.size() < MAX_PATH && mesh.materialIndex < materials,
		"LALP only supports named static meshes with valid material slots.");
	Require(
		!mesh.vertices.empty() && mesh.vertices.size() <= MaximumVertices && !mesh.indices.empty() &&
			mesh.indices.size() <= MaximumIndices && mesh.indices.size() % 3u == 0u,
		"Invalid LALP vertex/index counts.");
	Require(
		(mesh.hasColor0 ? mesh.color0Rgba8.size() == mesh.vertices.size() : mesh.color0Rgba8.empty()) &&
			(mesh.tangentHandedness.empty() || mesh.tangentHandedness.size() == mesh.vertices.size()),
		"LALP side-channel count differs from vertices.");

	// 판단 1. 정점·인덱스·재질 범위와 저장된 기하 정보를 검사한다.
	for (size_t i = 0u; i < mesh.vertices.size(); ++i)
	{
		if (mesh.hasColor0)
		{
			Require(mesh.vertices[i].color0Rgba8 == mesh.color0Rgba8[i], "LALP packed/side COLOR0 mismatch.");
		}

		if (!mesh.tangentHandedness.empty())
		{
			const float sign = mesh.tangentHandedness[i];

			Require(sign == 1.f || sign == -1.f, "LALP tangent handedness must be +1 or -1.");
		}
	}

	for (uint32_t index : mesh.indices)
	{
		Require(index < mesh.vertices.size(), "LALP index exceeds vertex count.");
	}
}

NS_BEGIN(Engine)
// 대표 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
// 원본과 저폴리 자산의 기하·재질을 검사하고 메타데이터와 해시를 포함한 LALP 바이트를 준비한다. 실패하면 진단을 호출자에게 전달한다.
bool CLowPolyModelBinary::Encode(
	const MODEL_ASSET_LOAD_DESC& source, const MODEL_ASSET_DATA& asset, vector<uint8_t>& bytes, string& error)
{
	error.clear();

	try
	{
		Require(
			source.assetRoot.is_absolute() && source.meshPath.is_absolute(),
			"LALP requires absolute source/assetRoot.");
		Check_Contained(source.assetRoot, source.meshPath);
		Require(
			!asset.hasSkeleton && asset.skeleton.bones.empty() && asset.skeleton.sockets.empty() &&
				asset.animations.empty(),
			"LALP v1 does not support bones, sockets, or animations.");
		Require(
			!asset.meshes.empty() && asset.meshes.size() <= MaximumMeshes && !asset.materials.empty() &&
				asset.materials.size() <= MaximumMaterials,
			"LALP category count exceeds its bound.");
		Writer writer(source.assetRoot);
		writer.Raw(Magic);
		writer.Value(1u);
		writer.Value(0u);
		writer.Raw(Hash(ReadFile(source.meshPath)));
		Write_Metadata(writer, asset.geometryMetadata);

		// 판단 1. 재질 이름/hash와 현재 decoded 입력 전체를 보존한다. catalog의 runtime override는 이 단계에서 적용하지 않는다.
		writer.Value(static_cast<uint32_t>(asset.materials.size()));

		for (const auto& material : asset.materials)
		{
			Material(writer, material);
		}

		// mesh 안에 vertex 목록, index 목록이 이어진다. 개별 submesh의 재질 경계를 합치지 않는다.
		writer.Value(static_cast<uint32_t>(asset.meshes.size()));

		for (const auto& mesh : asset.meshes)
		{
			Validate_Mesh(mesh, asset.materials.size());
			writer.Text(mesh.name, MAX_PATH - 1u);
			writer.Value(mesh.materialIndex);
			writer.Value(MeshFlags(mesh));
			writer.Value(static_cast<uint32_t>(mesh.vertices.size()));
			writer.Value(static_cast<uint32_t>(mesh.indices.size()));

			const auto bounds = CalculateBounds(mesh);

			Bounds(writer, bounds);

			for (size_t index = 0u; index < mesh.vertices.size(); ++index)
			{
				Vertex(writer, mesh.vertices[index]);

				if (!mesh.tangentHandedness.empty())
				{
					writer.Value(mesh.tangentHandedness[index]);
				}
			}

			for (uint32_t index : mesh.indices)
			{
				writer.Value(index);
			}
		}

		// 카테고리 자체는 명시하고 이 버전의 정적 범위를 벗어나는 자료는 위에서 거절한다.
		writer.Value(0u); // 본 개수
		writer.Value(0u); // 소켓 개수
		writer.Value(0u); // 애니메이션 개수
		writer.Raw(Hash(writer.bytes));
		bytes.swap(writer.bytes);
		return true;
	}
	catch (const exception& failure)
	{
		error = failure.what();
		return false;
	}
}

// 디코더 레지스트리가 결과 보고서에 기록할 저폴리 포맷 처리기의 이름을 반환한다.
// 호출 위치 · ModelDecoderRegistry.cpp의 CModelDecoderRegistry::Decode가 선택한 디코더의 IModelDecoder 가상 함수로 이름을 조회한다.
const char_t* CLowPolyModelDecoder::Get_Name() const
{
	return "LostArk LowPoly LALP v1";
}

// 레지스트리가 meshPath의 파일 형식으로 LALP 디코더를 선택할 수 있는지 확인한다. 실제 파일 본문 검증은 Decode에서 수행한다.
// 호출 위치 · ModelDecoderRegistry.cpp의 CModelDecoderRegistry::Decode가 등록된 디코더를 돌며 CanDecode에 입력 메시 경로를 전달한다.
bool_t CLowPolyModelDecoder::CanDecode(const fs::path& meshPath) const
{
	// 판단 1. 레지스트리가 meshPath의 파일 형식으로 LALP 디코더를 선택할 수 있는지 확인한다. 실제 파일 본문 검증은 Decode에서 수행한다.
	try
	{
		ifstream stream(CBinaryReader::Win32IoPath(meshPath), std::ios::binary);
		array<uint8_t, 4> magic{};

		return bool(stream.read(reinterpret_cast<char*>(magic.data()), magic.size())) && magic == Magic;
	}
	catch (const exception&)
	{
		return false;
	}
}

// 저폴리 파일의 헤더·무결성과 기하/재질을 검사하고 복원한 자산을 outAsset에 전달한다. 손상된 입력을 완성 모델로 게시하지 않는다.
// 호출 위치 · ModelDecoderRegistry.cpp의 CModelDecoderRegistry::Decode가 이 디코더의 CanDecode를 통과한 입력만 가상 Decode에 전달한다.
bool_t CLowPolyModelDecoder::Decode(
	const MODEL_ASSET_LOAD_DESC& desc, MODEL_ASSET_DATA& outAsset, MODEL_DECODE_REPORT& outReport) const
{
	try
	{
		Require(desc.assetRoot.is_absolute(), "LALP requires an absolute assetRoot.");

		const auto bytes = ReadFile(desc.meshPath);

		Require(bytes.size() >= Magic.size() + 8u + 32u + 32u, "LALP header/trailer is truncated.");

		const size_t payloadSize = bytes.size() - 32u;
		const auto payload = span<const uint8_t>(bytes.data(), payloadSize);
		const Digest actual = Hash(payload);

		Require(std::equal(actual.begin(), actual.end(), bytes.begin() + payloadSize), "LALP SHA256 mismatch.");
		Reader reader(desc.assetRoot, payload);
		const auto magic = reader.Raw(Magic.size());

		Require(std::equal(Magic.begin(), Magic.end(), magic.begin()), "Invalid LALP magic.");
		uint32_t version = 0u, flags = 0u;
		reader.Value(version);
		reader.Value(flags);
		Require(version == 1u && flags == 0u, "Unsupported LALP version or flags.");

		const auto sourceHash = reader.Raw(32u);

		Require(
			std::any_of(
				sourceHash.begin(),
				sourceHash.end(),
				[](uint8_t value)
				{
					return value != 0u;
				}),
			"LALP source identity is empty.");
		MODEL_ASSET_DATA staged;
		const size_t metadataBegin = reader.position;

		Read_Metadata(reader, staged.geometryMetadata);

		const auto metadataBytes = payload.subspan(metadataBegin, reader.position - metadataBegin);
		staged.geometryMetadata.metadataSha256 = Hash(metadataBytes);
		staged.geometryMetadata.metadataIdentitySha256 = staged.geometryMetadata.metadataSha256;

		uint32_t materialCount = 0u;
		reader.Value(materialCount);
		Require(
			materialCount > 0u && materialCount <= MaximumMaterials &&
				uint64_t(materialCount) * 64u <= reader.Remaining(),
			"Invalid LALP material count.");
		staged.materials.resize(materialCount);

		// 판단 1. 저폴리 파일의 헤더·무결성과 기하/재질을 검사하고 복원한 자산을 outAsset에 전달한다.
		for (auto& material : staged.materials)
		{
			Material(reader, material);
		}

		const size_t geometryBegin = reader.position;
		uint32_t meshCount = 0u;
		reader.Value(meshCount);
		Require(
			meshCount > 0u && meshCount <= MaximumMeshes && uint64_t(meshCount) * 64u <= reader.Remaining(),
			"Invalid LALP mesh count.");
		staged.meshes.resize(meshCount);
		uint64_t vertices = 0u, indices = 0u;

		for (auto& mesh : staged.meshes)
		{
			uint32_t meshFlags = 0u, vertexCount = 0u, indexCount = 0u;
			reader.Text(mesh.name, MAX_PATH - 1u);
			reader.Value(mesh.materialIndex);
			reader.Value(meshFlags);
			reader.Value(vertexCount);
			reader.Value(indexCount);
			Require(
				(meshFlags & ~15u) == 0u && vertexCount > 0u && vertexCount <= MaximumVertices && indexCount > 0u &&
					indexCount <= MaximumIndices && indexCount % 3u == 0u,
				"Invalid LALP mesh flags/counts.");

			const bool handedness = (meshFlags & 8u) != 0u;

			Require(
				uint64_t(vertexCount) * (handedness ? 80u : 76u) + uint64_t(indexCount) * 4u + 40u <=
					reader.Remaining(),
				"LALP mesh arrays exceed the remaining file.");
			mesh.hasColor0 = (meshFlags & 1u) != 0u;
			mesh.hasTexcoord1 = (meshFlags & 2u) != 0u;
			mesh.hasTexcoord2 = (meshFlags & 4u) != 0u;
			mesh.embeddedBounds.present = true;
			Bounds(reader, mesh.embeddedBounds);
			mesh.vertices.resize(vertexCount);

			if (mesh.hasColor0)
			{
				mesh.color0Rgba8.resize(vertexCount);
			}

			if (handedness)
			{
				mesh.tangentHandedness.resize(vertexCount);
			}

			for (uint32_t index = 0u; index < vertexCount; ++index)
			{
				Vertex(reader, mesh.vertices[index]);

				if (mesh.hasColor0)
				{
					mesh.color0Rgba8[index] = mesh.vertices[index].color0Rgba8;
				}

				if (handedness)
				{
					reader.Value(mesh.tangentHandedness[index]);
				}
			}

			mesh.indices.resize(indexCount);

			for (uint32_t& index : mesh.indices)
			{
				reader.Value(index);
			}

			Validate_Mesh(mesh, staged.materials.size());
			Require(SameBounds(mesh.embeddedBounds, CalculateBounds(mesh)), "LALP bounds do not match geometry.");
			vertices += vertexCount;
			indices += indexCount;
		}

		staged.geometryMetadata.payloadSize = static_cast<uint32_t>(reader.position - geometryBegin);
		staged.geometryMetadata.payloadSha256 =
			Hash(payload.subspan(geometryBegin, staged.geometryMetadata.payloadSize));

		uint32_t bones = 0u, sockets = 0u, animations = 0u;
		reader.Value(bones);
		reader.Value(sockets);
		reader.Value(animations);
		Require(
			bones == 0u && sockets == 0u && animations == 0u,
			"LALP v1 does not support bones, sockets, or animations.");
		Require(reader.Remaining() == 0u, "Unknown/trailing LALP fields.");
		outReport.meshCount = meshCount;
		outReport.materialCount = materialCount;
		outReport.vertexCount = vertices;
		outReport.indexCount = indices;
		outReport.boneCount = 0u;
		outReport.animationCount = 0u;
		outReport.animationKeyCount = 0u;
		outReport.hasGeometryMetadata = staged.geometryMetadata.present;
		outReport.geometryEvidenceFlags = staged.geometryMetadata.evidenceFlags;
		outReport.error.clear();
		outAsset = std::move(staged);
		return true;
	}
	catch (const exception& failure)
	{
		outReport.error = failure.what();
		return false;
	}
}
NS_END
