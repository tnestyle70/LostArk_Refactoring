#include "Loading_EffectIndex.h"
#include "Client_StdDefines.h"
#include <Windows.h>
#include <bcrypt.h>
#include <cstring>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(Client)

// LAIDX001은 little-endian 길이 뒤에 문자열 바이트만 둔다. 모든 읽기는 남은 범위에서 진행한다.
static bool Read_IndexNumber(string_view& bytes, uint32_t& number)
{
	if (bytes.size() < sizeof(number))
	{
		return false;
	}

	memcpy(&number, bytes.data(), sizeof(number));
	bytes.remove_prefix(sizeof(number));

	return true;
}

static bool Read_IndexString(string_view& bytes, string& text)
{
	uint32_t length = 0;

	// 판단 1. bytes.remove_prefix도 length를 사용하므로 먼저 Read_IndexNumber의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_IndexNumber(bytes, length) || length == 0 || length > 512 || length > bytes.size())
	{
		return false;
	}

	text.assign(bytes.data(), length);
	bytes.remove_prefix(length);

	return true;
}

static bool Read_IndexHash(string_view& bytes, CLoading_EffectIndex::SOURCE& source)
{
	if (bytes.size() < source.Hash.size())
	{
		return false;
	}

	memcpy(source.Hash.data(), bytes.data(), source.Hash.size());
	bytes.remove_prefix(source.Hash.size());

	return source.Hash != array<unsigned char, 32>{};
}

static bool Is_EffectIndexId(string_view id)
{
	constexpr string_view valid = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";

	return !id.empty() && id.size() <= 256 && id.front() != '.' && id.back() != '.' &&
		   id.find("..") == string_view::npos && id.find_first_not_of(valid) == string_view::npos;
}

static bool Is_EffectIndexPath(string_view path)
{
	constexpr string_view prefix = "Effects/Authored/";
	constexpr string_view suffix = ".effect.json";

	if (!path.starts_with(prefix) || !path.ends_with(suffix) || path.size() <= prefix.size() + suffix.size())
	{
		return false;
	}

	path.remove_prefix(prefix.size());
	path.remove_suffix(suffix.size());

	return Is_EffectIndexId(path);
}

// 인덱스는 모든 제품 문서가 공유하므로 손상된 행이 하나라도 있으면 기존 목록을 보존한다.
static bool Read_IndexEntry(string_view& bytes, string& id, CLoading_EffectIndex::ENTRY& entry)
{
	string kind;

	return Read_IndexString(bytes, id) && Is_EffectIndexId(id) && Read_IndexString(bytes, kind) &&
		   kind == "DIRECT_AUTHORED_DOCUMENT" && Read_IndexString(bytes, entry.strAuthoredPath) &&
		   Is_EffectIndexPath(entry.strAuthoredPath) && Read_IndexString(bytes, entry.strResolvedPath) &&
		   Is_EffectIndexPath(entry.strResolvedPath) && Read_IndexHash(bytes, entry.Source) &&
		   Read_IndexNumber(bytes, entry.Source.iBytes) && entry.Source.iBytes > 0 &&
		   entry.Source.iBytes <= 64u * 1024u * 1024u;
}

static string Fold_IndexPath(string path)
{
	for (char& c : path)
	{
		if (c >= 'A' && c <= 'Z')
		{
			c = static_cast<char>(c + 'a' - 'A');
		}
	}

	return path;
}

// 헤더 앞 48바이트와 행 전체를 함께 검증한다. 체크섬 32바이트는 자기 자신을 계산에서 뺀다.
static bool Verify_EffectIndex(string& bytes)
{
	if (bytes.size() <= 80 || !bytes.starts_with("LAIDX001"))
	{
		return false;
	}

	array<unsigned char, 32> digest{};
	const string expected = bytes.substr(48, digest.size());
	bytes.erase(48, digest.size());
	BCRYPT_ALG_HANDLE algorithm = nullptr;

	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
	{
		return false;
	}

	const auto result = BCryptHash(
		algorithm,
		nullptr,
		0,
		reinterpret_cast<PUCHAR>(bytes.data()),
		static_cast<ULONG>(bytes.size()),
		digest.data(),
		static_cast<ULONG>(digest.size()));

	BCryptCloseAlgorithmProvider(algorithm, 0);

	return result >= 0 && memcmp(digest.data(), expected.data(), digest.size()) == 0;
}

bool CLoading_EffectIndex::Load(const std::filesystem::path& dataRoot, string& status)
{
	error_code error;
	const auto root = std::filesystem::canonical(dataRoot, error);

	if (error || root.empty())
	{
		status = "Effect data root is inaccessible.";
		return false;
	}

	const auto path = root / "Effects/EffectCatalog.json.lbin";

	if (std::filesystem::canonical(path, error) != path || error)
	{
		status = "Effect index is missing or outside the data root.";
		return false;
	}

	ifstream input(path, std::ios::binary | std::ios::ate);
	const std::streamoff length = input.tellg();

	if (length <= 80 || length > 32 * 1024 * 1024)
	{
		status = "Effect index size is invalid.";
		return false;
	}

	string bytes(static_cast<size_t>(length), '\0');
	input.seekg(0);

	if (!input.read(bytes.data(), length) || input.peek() != std::char_traits<char>::eof() || input.bad() ||
		!Verify_EffectIndex(bytes))
	{
		status = "Effect index header or checksum is invalid.";
		return false;
	}

	string_view records(bytes);
	records.remove_prefix(8);
	uint32_t count = 0;
	SOURCE catalog;

	// 판단 1. Read_IndexEntry도 records를 사용하므로 먼저 Read_IndexNumber의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_IndexNumber(records, count) || count == 0 || count > 100'000 ||
		!Read_IndexNumber(records, catalog.iBytes) || !catalog.iBytes || catalog.iBytes > 16u * 1024u * 1024u ||
		!Read_IndexHash(records, catalog))
	{
		status = "Effect index count or catalog identity is invalid.";
		return false;
	}

	ENTRIES entries;
	set<string> authoredPaths;
	set<string> resolvedPaths;

	for (uint32_t i = 0; i < count; ++i)
	{
		string id;
		ENTRY entry;

		// 판단 2. authoredPaths의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Read_IndexEntry(records, id, entry) ||
			!authoredPaths.insert(Fold_IndexPath(entry.strAuthoredPath)).second ||
			!resolvedPaths.insert(Fold_IndexPath(entry.strResolvedPath)).second ||
			!entries.emplace(id, std::move(entry)).second)
		{
			status = "Invalid or duplicate Effect index row " + std::to_string(i) + ".";
			return false;
		}
	}

	if (!records.empty())
	{
		status = "Effect index contains trailing bytes.";
		return false;
	}

	m_Entries = std::move(entries);
	m_Catalog = catalog;
	status.clear();

	return true;
}

std::filesystem::path CLoading_EffectIndex::Get_BinaryPath(std::filesystem::path documentPath)
{
	documentPath += L".lbin";
	return documentPath;
}

NS_END
