#include "Effect_RuntimeBinary.h"
#include "Client_StdDefines.h"
#include "EffectDataFormat.h"
#include <bcrypt.h>
#include <bit>
#include <cstring>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(Client::EffectBinary)

using Buffer = vector<unsigned char>;
using Digest = array<unsigned char, 32>;
using Parameters = map<string, array<float, 4>>;

// 숫자 필드만 little-endian으로 전송한다. 포인터, 정렬용 빈 공간과 STL 내부 상태는 저장하지 않는다.
static_assert(std::endian::native == std::endian::little);
static_assert(
	sizeof(float) == 4 && sizeof(double) == 8 && std::numeric_limits<float>::is_iec559 &&
	std::numeric_limits<double>::is_iec559);

constexpr char MAGIC[] = "LAEFF001";
constexpr uint32_t VERSION = 1;
constexpr size_t SOURCE_OFFSET = 16;
constexpr size_t SCHEMA_OFFSET = 48;
constexpr size_t HASH_OFFSET = 80;
constexpr size_t HEADER_SIZE = 112;
constexpr size_t MAX_PAYLOAD = 256u * 1024u * 1024u;
constexpr size_t MAX_STORAGE = 512u * 1024u * 1024u;
constexpr size_t MAX_ITEMS = 3'000'000u;
constexpr size_t MAX_STRING = 64u * 1024u * 1024u;

#include "Effect_RuntimeBinary_Fields.inl"

// 지문 필드 자신만 제외한다. 원문 SHA와 스키마를 바꾼 파일도 여기서 걸러진다.
static bool Hash_Document(Buffer& bytes, Digest& result)
{
	BCRYPT_ALG_HANDLE algorithm = nullptr;

	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
	{
		return false;
	}

	BCRYPT_HASH_HANDLE hash = nullptr;
	const bool success =
		BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0 &&
		BCryptHashData(hash, bytes.data(), static_cast<ULONG>(HASH_OFFSET), 0) >= 0 &&
		BCryptHashData(hash, bytes.data() + HEADER_SIZE, static_cast<ULONG>(bytes.size() - HEADER_SIZE), 0) >= 0 &&
		BCryptFinishHash(hash, result.data(), static_cast<ULONG>(result.size()), 0) >= 0;

	if (hash)
	{
		BCryptDestroyHash(hash);
	}

	BCryptCloseAlgorithmProvider(algorithm, 0);

	return success;
}

template <class T> inline constexpr bool IS_VECTOR = false;
template <class T> inline constexpr bool IS_VECTOR<vector<T>> = true;
template <class T> inline constexpr bool IS_OPTIONAL = false;
template <class T> inline constexpr bool IS_OPTIONAL<optional<T>> = true;
template <class T> inline constexpr bool IS_ARRAY = false;
template <class T, size_t N> inline constexpr bool IS_ARRAY<array<T, N>> = true;

// 단일 필드 목록을 읽을 때는 새 문서에 기록하고 쓸 때는 const 원본을 순회한다.
// 컬렉션은 원소 수와 최소 바이트를 먼저 확인해 잘린 입력이 큰 할당을 유발하지 않게 한다.
template <bool Reading> class CArchive final
{
public:
	bool Is_Complete() const
	{
		return m_Offset == m_Bytes.size();
	}

	template <class T> bool Field(T& value)
	{
		using U = std::remove_cv_t<T>;

		// 판단 1. 바이너리의 참·거짓은 플랫폼의 bool 표현과 무관하게 0 또는 1 한 바이트로 약속한다. 다른 비트 값은 입력 손상으로 보고 필드 읽기를 실패시킨다.
		if constexpr (std::is_same_v<U, bool>)
		{
			uint8_t flag = value ? 1u : 0u;

			if (!Number(flag) || flag > 1u)
			{
				return false;
			}

			if constexpr (Reading)
			{
				value = flag != 0u;
			}

			return true;
		}
		else if constexpr (std::is_enum_v<U>)
		{
			constexpr uint8_t last = Last_Enum(std::type_identity<U>{});

			if constexpr (!Reading)
			{
				if (static_cast<uint32_t>(value) > last)
				{
					return false;
				}
			}

			uint8_t code = static_cast<uint8_t>(value);

			if (!Number(code) || code > last)
			{
				return false;
			}

			if constexpr (Reading)
			{
				value = static_cast<U>(code);
			}

			return true;
		}
		else if constexpr (std::is_arithmetic_v<U>)
		{
			return Number(value);
		}
		else if constexpr (std::is_same_v<U, string>)
		{
			return Text(value);
		}
		else if constexpr (std::is_same_v<U, float2_t>)
		{
			return Field(value.x) && Field(value.y);
		}
		else if constexpr (std::is_same_v<U, float3_t>)
		{
			return Field(value.x) && Field(value.y) && Field(value.z);
		}
		else if constexpr (std::is_same_v<U, float4_t>)
		{
			return Field(value.x) && Field(value.y) && Field(value.z) && Field(value.w);
		}
		else if constexpr (IS_OPTIONAL<U>)
		{
			bool present = value.has_value();

			if (!Field(present))
			{
				return false;
			}

			if constexpr (Reading)
			{
				value.reset();

				if (present)
				{
					value.emplace();
				}
			}

			return !present || Field(*value);
		}
		else if constexpr (IS_VECTOR<U>)
		{
			return Sequence(value);
		}
		else if constexpr (IS_ARRAY<U>)
		{
			return Items(value);
		}
		else if constexpr (std::is_same_v<U, Parameters>)
		{
			return Material_Parameters(value);
		}
		else
		{
			return Transfer_Fields(*this, value, std::type_identity<U>{});
		}
	}

private:
	Buffer& m_Bytes;
	size_t m_Offset = HEADER_SIZE;
	size_t m_StorageLeft = MAX_STORAGE;
	size_t m_ItemsLeft = MAX_ITEMS;

	template <class T> bool Number(T& value)
	{
		using U = std::remove_cv_t<T>;
		static_assert(
			std::is_same_v<U, uint8_t> || std::is_same_v<U, int32_t> || std::is_same_v<U, uint32_t> ||
			std::is_same_v<U, uint64_t> || std::is_same_v<U, float> || std::is_same_v<U, double>);

		if constexpr (Reading)
		{
			// 판단 1. 읽기는 남은 바이트 수, 쓰기는 허용 페이로드 상한을 기준으로 범위를 검사한다. 숫자 폭만큼 커서를 옮기기 전 경계를 확보한다.
			if (sizeof(U) > m_Bytes.size() - m_Offset)
			{
				return false;
			}

			std::memcpy(&value, m_Bytes.data() + m_Offset, sizeof(U));
		}
		else
		{
			if (sizeof(U) > HEADER_SIZE + MAX_PAYLOAD - m_Offset)
			{
				return false;
			}

			m_Bytes.resize(m_Offset + sizeof(U));
			std::memcpy(m_Bytes.data() + m_Offset, &value, sizeof(U));
		}

		m_Offset += sizeof(U);

		if constexpr (std::is_floating_point_v<U>)
		{
			return std::isfinite(value);
		}

		return true;
	}

	template <class TextType> bool Text(TextType& value)
	{
		if (value.size() > MAX_STRING)
		{
			return false;
		}

		uint32_t size = static_cast<uint32_t>(value.size());

		// 판단 1. 선언한 문자열 길이가 필드 상한과 남은 저장 예산에 들어가는지 먼저 본다. 실제 읽기 버퍼 또는 쓰기 용량 확인을 거쳐 바이트를 복사한다.
		if (!Number(size) || size > MAX_STRING || size > m_StorageLeft)
		{
			return false;
		}

		if constexpr (Reading)
		{
			if (size > m_Bytes.size() - m_Offset)
			{
				return false;
			}

			value.assign(reinterpret_cast<const char*>(m_Bytes.data() + m_Offset), size);
		}
		else
		{
			if (size > HEADER_SIZE + MAX_PAYLOAD - m_Offset)
			{
				return false;
			}

			m_Bytes.insert(m_Bytes.end(), value.begin(), value.end());
		}

		m_StorageLeft -= size;
		m_Offset += size;

		return true;
	}

	bool Count(uint32_t& count, size_t minBytes, size_t itemSize)
	{
		// 판단 1. 요소 수에는 남은 항목 수와 메모리 예산을 함께 적용한다. 읽을 때는 최소 레코드 길이로도 실제 입력을 넘지 않아야 배열을 만들 수 있다.
		if (!Number(count) || count > m_ItemsLeft || count > m_StorageLeft / itemSize)
		{
			return false;
		}

		if constexpr (Reading)
		{
			if (count > (m_Bytes.size() - m_Offset) / minBytes)
			{
				return false;
			}
		}

		m_StorageLeft -= count * itemSize;
		m_ItemsLeft -= count;

		return true;
	}

	template <class Container> bool Items(Container& values)
	{
		for (auto& item : values)
		{
			if (!Field(item))
			{
				return false;
			}
		}

		return true;
	}

	template <class Container> bool Sequence(Container& values)
	{
		using Item = typename Container::value_type;
		static_assert(MIN_RECORD_BYTES<Item> > 0);

		if (values.size() > MAX_ITEMS)
		{
			return false;
		}

		uint32_t count = static_cast<uint32_t>(values.size());

		if (!Count(count, MIN_RECORD_BYTES<Item>, sizeof(Item)))
		{
			return false;
		}

		// 판단 1. 문서 전체의 항목 예산을 통과해도 요소·모델 큐에는 각자 더 작은 개수 제한이 있다. 읽기용 배열의 크기는 그 상한을 확인한 뒤 변경한다.
		if constexpr (std::is_same_v<Item, EFFECT_ELEMENT_DESC>)
		{
			if (count > 2048u)
			{
				return false;
			}
		}

		if constexpr (std::is_same_v<Item, EFFECT_MODEL_CUE_DESC>)
		{
			if (count > 16u)
			{
				return false;
			}
		}

		if constexpr (Reading)
		{
			values.resize(count);
		}

		return Items(values);
	}

	// 월드 모델 재질만 이름별 float4를 저장한다. 중복 이름은 마지막 값으로 덮지 않고 거부한다.
	template <class Container> bool Material_Parameters(Container& values)
	{
		if (values.size() > MAX_ITEMS)
		{
			return false;
		}

		uint32_t count = static_cast<uint32_t>(values.size());

		if (!Count(count, 20u, sizeof(Parameters::value_type) + 4 * sizeof(void*)))
		{
			return false;
		}

		if constexpr (Reading)
		{
			for (uint32_t i = 0; i < count; ++i)
			{
				string name;
				array<float, 4> components{};

				// 판단 1. values의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!Field(name) || !Field(components) || !values.emplace(std::move(name), components).second)
				{
					return false;
				}
			}
		}
		else
		{
			for (const auto& [name, components] : values)
			{
				if (!Field(name) || !Field(components))
				{
					return false;
				}
			}
		}

		return true;
	}

public:
	explicit CArchive(Buffer& bytes) : m_Bytes(bytes)
	{
	}
};

static bool Load_Checked(const std::filesystem::path& binaryPath, const Digest* expected, Buffer& bytes, string& error)
{
	std::ifstream stream(binaryPath, std::ios::ate | std::ios::binary);
	const std::streamoff size = stream.tellg();

	// 판단 1. 본문을 해석하기 전에 버전·스키마·길이·지문을 검사한다. Verify와 Read 모두 같은 파일을 한 번만 연다.
	if (size <= static_cast<std::streamoff>(HEADER_SIZE) ||
		size > static_cast<std::streamoff>(HEADER_SIZE + MAX_PAYLOAD))
	{
		error = "Effect binary is missing or has an invalid length.";
		return false;
	}

	bytes.resize(static_cast<size_t>(size));
	stream.seekg(0);

	if (!stream.read(reinterpret_cast<char*>(bytes.data()), size) || stream.peek() != std::char_traits<char>::eof() ||
		stream.bad())
	{
		error = "Effect binary changed during read.";
		return false;
	}

	uint32_t version = 0;
	uint32_t length = 0;
	std::memcpy(&version, bytes.data() + 8, 4);
	std::memcpy(&length, bytes.data() + 12, 4);

	const bool rejected = std::memcmp(bytes.data(), "LAREJ001", 8) == 0;

	if ((!rejected && std::memcmp(bytes.data(), MAGIC, 8) != 0) || version != VERSION || (rejected && length > 4096) ||
		length != bytes.size() - HEADER_SIZE ||
		std::memcmp(bytes.data() + SCHEMA_OFFSET, SCHEMA_HASH.data(), SCHEMA_HASH.size()) != 0)
	{
		error = "Effect binary version, schema or payload length mismatch.";
		return false;
	}

	if (expected && std::memcmp(bytes.data() + SOURCE_OFFSET, expected->data(), expected->size()) != 0)
	{
		error = "Effect binary belongs to another published source.";
		return false;
	}

	Digest actual{};

	if (!Hash_Document(bytes, actual) || std::memcmp(bytes.data() + HASH_OFFSET, actual.data(), actual.size()) != 0)
	{
		error = "Effect binary checksum mismatch.";
		return false;
	}

	error.clear();

	return true;
}

static bool Store_Atomic(const std::filesystem::path& target, const Buffer& bytes, string& error)
{
	static std::atomic<uint64_t> serial{};
	std::filesystem::path temp = target;
	temp += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." +
			std::to_wstring(serial.fetch_add(1, std::memory_order_relaxed));
	HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (file == INVALID_HANDLE_VALUE)
	{
		error = "Cannot create temporary effect binary.";
		return false;
	}

	DWORD written = 0;
	const bool complete = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
						  written == bytes.size() && FlushFileBuffers(file);
	const bool closed = CloseHandle(file) != FALSE;

	if (!complete || !closed ||
		!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		DeleteFileW(temp.c_str());
		error = "Cannot publish effect binary.";
		return false;
	}

	error.clear();

	return true;
}

NS_END

NS_BEGIN(Client)

using namespace EffectBinary;

bool CEffectRuntimeBinary::Read(
	const std::filesystem::path& binaryPath, EFFECT_DOCUMENT_DESC& out, string& error, const Digest* pExpectedSourceHash)
try
{
	Buffer bytes;

	// 판단 1. std::memcmp도 bytes를 사용하므로 먼저 Load_Checked의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Load_Checked(binaryPath, pExpectedSourceHash, bytes, error))
	{
		return false;
	}

	// 판단 2. 이전 저작 파서에서 거절된 문서도 게시 지문은 보존한다. 재생에는 전달하지 않는다.
	if (std::memcmp(bytes.data(), "LAREJ001", 8) == 0)
	{
		error.assign(reinterpret_cast<const char*>(bytes.data() + HEADER_SIZE), bytes.size() - HEADER_SIZE);
		return false;
	}

	EFFECT_DOCUMENT_DESC candidate;
	CArchive<true> reader(bytes);

	if (!reader.Field(candidate) || !reader.Is_Complete())
	{
		error = "Effect binary contains invalid fields or trailing bytes.";
		return false;
	}

	static_assert(std::is_nothrow_move_assignable_v<EFFECT_DOCUMENT_DESC>);
	out = std::move(candidate);
	return true;
}
catch (const exception& exception)
{
	error = exception.what();
	return false;
}

bool CEffectRuntimeBinary::Verify(const std::filesystem::path& binaryPath, const Digest& expectedSourceHash, string& error)
try
{
	Buffer bytes;

	return Load_Checked(binaryPath, &expectedSourceHash, bytes, error);
}
catch (const exception& exception)
{
	error = exception.what();
	return false;
}

bool CEffectRuntimeBinary::Write(
	const std::filesystem::path& binaryPath, const EFFECT_DOCUMENT_DESC& doc, const Digest& sourceHash, string& error)
try
{
	Buffer bytes(HEADER_SIZE);
	CArchive<false> writer(bytes);

	if (!writer.Field(doc) || !writer.Is_Complete())
	{
		error = "Effect document exceeds the binary format limits or has invalid fields.";
		return false;
	}

	const uint32_t length = static_cast<uint32_t>(bytes.size() - HEADER_SIZE);
	std::memcpy(bytes.data(), MAGIC, 8);
	std::memcpy(bytes.data() + 8, &VERSION, 4);
	std::memcpy(bytes.data() + 12, &length, 4);
	std::memcpy(bytes.data() + SOURCE_OFFSET, sourceHash.data(), sourceHash.size());
	std::memcpy(bytes.data() + SCHEMA_OFFSET, SCHEMA_HASH.data(), SCHEMA_HASH.size());

	Digest digest{};

	// 판단 1. 문서 필드 전체를 기록한 후 실제 바이트에 대한 해시를 완성한다. 직렬화나 해시가 실패하면 불완전한 버퍼를 성공 결과로 주지 않는다.
	if (!Hash_Document(bytes, digest))
	{
		error = "Cannot compute the effect binary checksum.";
		return false;
	}

	std::memcpy(bytes.data() + HASH_OFFSET, digest.data(), digest.size());
	return Store_Atomic(binaryPath, bytes, error);
}
catch (const exception& exception)
{
	error = exception.what();
	return false;
}

NS_END
