#include "BinaryAsset/ModelAssetData.h"
#include "../../Build/Tool_Defines.h"
#include "Engine_VertexTypes.h"
#include "BinaryAsset/ModelDecoderRegistry.h"
#include <bcrypt.h>
#include <process.h>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(WModelGeometryHarnessDetail)
using namespace Engine;

constexpr uint32_t kStaticBase = 0x0fu;
constexpr uint32_t kTangentHandedness = 1u << 5;
constexpr uint32_t kColor0 = 1u << 6;
constexpr float kTangentHandednessAbsoluteTolerance = 1e-6f;
constexpr uint32_t kExpectedLegacyResourceCorpusCount = 2586u;
constexpr uint32_t kExpectedLegacyStaticCount = 2535u;
constexpr uint32_t kExpectedLegacySkinnedCount = 51u;
constexpr uint32_t kExpectedLegacyBoundsCount = 2586u;
constexpr uint32_t kExpectedLegacyMultiSubmeshCount = 665u;
constexpr size_t kWriterIndependentGoldenByteCount = 850u;
constexpr string_view kWriterIndependentGoldenSha256 =
	"6bb409094185d9c41f6cb241d42bdc767b0a3868f7ed981d194e8fe1ccd23627";
constexpr string_view kWriterIndependentManifestSha256 =
	"73b1753200514f534baf622d1732623f70842afddc4c83da551faac5df19ccdd";
constexpr string_view kWriterIndependentPayloadSha256 =
	"c50feb075b6ef7509238f4cdabe0a247ad44036c31a0664b923d118f2c828dfe";
constexpr string_view kWriterIndependentMetadataIdentitySha256 =
	"e99ee5ce041cc1f2d050f9737bb81e6acebe56c02370f7022418914144164f6a";
enum class CORRUPT_FIXTURE_KIND
{
	MODEL,
	SKELETON,
	ANIMATION,
};
// 검사 코드의 Validate_Corrupt_Fixture_Manifest, wmain에서 같은 값으로 묶이는 byteCount, sha256, kind를 이 형식으로 전달한다.
struct CORRUPT_FIXTURE_EXPECTATION
{
	const wchar_t* fileName = nullptr;
	uint64_t byteCount = 0;
	string_view sha256{};
	CORRUPT_FIXTURE_KIND kind = CORRUPT_FIXTURE_KIND::MODEL;
	string_view expectedError{};
};
// 검사 코드의 Validate_Corrupt_Baseline_Manifest, Validate_Corrupt_Fixture_Manifest에서 같은 값으로 묶이는 byteCount, sha256를 이 형식으로 전달한다.
struct BASELINE_FIXTURE_EXPECTATION
{
	const wchar_t* fileName = nullptr;
	uint64_t byteCount = 0;
	string_view sha256{};
};
constexpr array<BASELINE_FIXTURE_EXPECTATION, 3> kCorruptBaselineManifest = {{
	{L"valid_color.wmodel", 850u, "6bb409094185d9c41f6cb241d42bdc767b0a3868f7ed981d194e8fe1ccd23627"},
	{L"legacy_skinned.wskel", 432u, "3375287a42f781d54e50826c0de9fd1cb9fc46ae46a68fba0c12f92c068616e0"},
	{L"legacy_skinned.wanim", 148u, "b0721a69086eae96eef0fd04208b4eb1d5b1425433d689301dfecfd39f57ed8f"},
}};
constexpr array<CORRUPT_FIXTURE_EXPECTATION, 31> kCorruptFixtureManifest = {{
	{L"corrupt_animation.wanim",
	 148u,
	 "bbbbb9019f278ee0c078f45c3ed1a05f78402135e4658dec091e17ab4fea265f",
	 CORRUPT_FIXTURE_KIND::ANIMATION,
	 "Invalid WANM metadata: corrupt_animation"},
	{L"corrupt_bounds.wmodel",
	 850u,
	 "9bd4b7f44edca83471e6986b8b5798a61777e3a5d381f29cc127fd8a4f21b5f0",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH contains invalid WModel-space bounds metadata."},
	{L"corrupt_bounds_float_intermediate.wmodel",
	 850u,
	 "8a9c8e1034e0a4cf416a00d08553ec1beac7a13691267262a26a989e30b75b8a",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH embedded and vertex-derived bounds do not match."},
	{L"corrupt_bounds_inverted.wmodel",
	 850u,
	 "3c74156504b8c6c36196c1b05a4a1e041f4d5cf4632b5e2e1cfaaa736f7ad9d6",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH contains invalid WModel-space bounds metadata."},
	{L"corrupt_bounds_nonfinite.wmodel",
	 850u,
	 "da8b56c50d55e8837ffb74bdf022f4968b4cdb62a03c60cd3a38fcdeae1ae4cd",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH contains invalid WModel-space bounds metadata."},
	{L"corrupt_channel.wmodel",
	 850u,
	 "61578034467430020cea905502564a99e0d28ec301e1e1bf115f620ce353be84",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "Invalid WMSH version, flags, stride, or bone metadata."},
	{L"corrupt_evidence.wmodel",
	 850u,
	 "88aa61ea27bd9cc773e518a5fc328664b513e2cf3d0a49442789e9272bbe6e99",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH geometry metadata evidence flags do not match its channels."},
	{L"corrupt_header.wmodel",
	 850u,
	 "b6cf2472d2aa6dde78782f9e70192f2052867d829b76a3ff34c7b1d8c891adc9",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "Invalid WINT WModel file header."},
	{L"corrupt_material_container.wmodel",
	 850u,
	 "bf79355981923cf48542d64c5eea4cf3920a02f93ea16b1e023f9ccc5c572ad1",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "Invalid WMAT metadata."},
	{L"corrupt_material_index.wmodel",
	 850u,
	 "0a82aa4536aa4a89101cc5a6e3062a69e8c453905094930cf383c1e6c0a749d3",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "A submesh material index exceeds the supported range."},
	{L"corrupt_mesh_version.wmodel",
	 850u,
	 "83cacb9581abcf86ac6e82e66c7b119d6a18360f71650e6ffd00dcf2d677c336",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "Invalid WMSH version, flags, stride, or bone metadata."},
	{L"corrupt_metadata_hash.wmodel",
	 850u,
	 "1476ab40e74f84b64e7ef55b6a39f3c81974f034d90fa696ca043fc655670ae8",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH geometry metadata SHA-256 is invalid."},
	{L"corrupt_metadata_version.wmodel",
	 850u,
	 "4d8a288812a1550e442cfe71d9be9118a57fd113105274042c2b3a3a19a26bf5",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH geometry metadata version or payload size is invalid."},
	{L"corrupt_outer_metadata.wmodel",
	 850u,
	 "8fec665a966a04d8c246d1b208af1487efde2336970bab303bbe63a4b3e1cef5",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WModel 1.1 requires canonical static WMOD metadata."},
	{L"corrupt_outer_version.wmodel",
	 850u,
	 "b1f682537b61f41439b7b7e0ac8db35a820adff6bea9911c3452931c956bd035",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMOD and WMSH geometry format versions do not match."},
	{L"corrupt_parallel_basis.wmodel",
	 850u,
	 "653ecf159ad99026b95b817f8c0315c06fc47977176f00284fa762ce34747a9b",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "A static vertex contains invalid geometry channel data."},
	{L"corrupt_payload_hash.wmodel",
	 850u,
	 "68bdaa85cca17b8829ab9ed8983acdafc1528d1d8852970738350a1410517184",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH geometry payload SHA-256 does not match its metadata."},
	{L"corrupt_provenance.wmodel",
	 850u,
	 "df16480791aad5512d95350770906934b5c408249a380b947e051737fecbc1d6",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH geometry metadata contains an empty SHA-256 digest."},
	{L"corrupt_scale_overflow_pair.wmodel",
	 850u,
	 "0d7430637941e7c8b6bfe8e23da0648802e855e0cf0d80af606213126112bb54",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH geometry metadata scale contract is invalid."},
	{L"corrupt_scale_wrong_reciprocal.wmodel",
	 850u,
	 "671eb91e77d561448f6d35db47c29f33143c87413ef339bed44a9073d988a47c",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH geometry metadata scale contract is invalid."},
	{L"corrupt_section_gap.wmodel",
	 851u,
	 "eb6e9ec13adb552654b3dfdcd6b7339fd73097f287290477c7dd6ebdd2b39811",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WModel 1.1 sections must be non-empty and contiguous."},
	{L"corrupt_skeleton.wskel",
	 432u,
	 "ccf0f7a314a3b2880cfdcbd872618aa763ba7586b142acac2f186463dfd21019",
	 CORRUPT_FIXTURE_KIND::SKELETON,
	 "Invalid WSKL metadata or unsupported bone count."},
	{L"corrupt_stride.wmodel",
	 850u,
	 "25ab69da72d66bb9051eb767115c1c1a1a90c653d4ed841c562e43ed9cbf35e1",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "Invalid WMSH version, flags, stride, or bone metadata."},
	{L"corrupt_tangent_w.wmodel",
	 850u,
	 "516402943fd686fd7a25451d14a3ade1e9298165b2ba3aacd20ac88320fc7e61",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "A static vertex contains invalid geometry channel data."},
	{L"corrupt_tangent_w_boundary_out.wmodel",
	 850u,
	 "ea214464093cf8f5a1b61c51fc475a795ede3be1b4ccdceac47baf38c3d17471",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "A static vertex contains invalid geometry channel data."},
	{L"corrupt_tangent_w_minus_1_000005.wmodel",
	 850u,
	 "db68b7c6804d40d238f40c8c772a63cd79c76c58690d1d4d6cf0f1f0738e3e5a",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "A static vertex contains invalid geometry channel data."},
	{L"corrupt_truncated.wmodel",
	 849u,
	 "a946854daa1b3af293157859f2b54729f9edfdfd6fc7065915fa6bf64da688be",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "Invalid WINT WModel file header."},
	{L"corrupt_unknown_channel.wmodel",
	 850u,
	 "a21d103f9ad769146fb62217fea665f1a1ae4915a8c4ccb280cb153fd4c96f77",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "Invalid WMSH version, flags, stride, or bone metadata."},
	{L"corrupt_unverified_source_fidelity.wmodel",
	 850u,
	 "2e5cfec173eda702a7c303da76387e9c68e212fb4ed52bea197f9cd55a1e415b",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "WMSH geometry metadata evidence flags do not match its channels."},
	{L"corrupt_zero_normal.wmodel",
	 850u,
	 "89cc46a57cac7e11052cdf980366bb335ff7c4271b02ea2f62ac5d98a2f37f6c",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "A static vertex contains invalid geometry channel data."},
	{L"corrupt_zero_tangent.wmodel",
	 850u,
	 "8d4c403c17b9ae9b602b2f22a2fe8d3ca49bff75f7102d23b61857c77c37d5f4",
	 CORRUPT_FIXTURE_KIND::MODEL,
	 "A static vertex contains invalid geometry channel data."},
}};
static_assert(kCorruptFixtureManifest.size() == 31u);
constexpr size_t kExpectedCorruptModelFixtureCount = 29u;
constexpr size_t kExpectedCorruptSkeletonFixtureCount = 1u;
constexpr size_t kExpectedCorruptAnimationFixtureCount = 1u;
constexpr uint32_t kProductSourceFidelity =
	MODEL_GEOMETRY_CLEAN_SOURCE_EXPORT | MODEL_GEOMETRY_UPK_TO_GLTF_EXACT | MODEL_GEOMETRY_PIVOT_EXACT;

// 호출 위치 · Validate_Common_V11, Validate_Color_V11. 호출자에게 돌려주는 결과는 std::fabs(left - right) <= tolerance * scale이다.
static bool Nearly_Equal(float left, float right, float tolerance = 1e-5f)
{
	const float scale = (std::max)(1.f, (std::max)(std::fabs(left), std::fabs(right)));

	return std::fabs(left - right) <= tolerance * scale;
}

// 호출 위치 · Validate_Tangent_W_Boundary.
static bool Is_Valid_Tangent_Handedness(float value)
{
	return std::isfinite(value) && std::fabs(std::fabs(value) - 1.f) <= kTangentHandednessAbsoluteTolerance;
}

// 호출 위치 · Hex_Digest. 호출자에게 돌려주는 결과는 stream.str()이다.
static string Hex_Bytes(const uint8_t* pBytes, size_t byteCount)
{
	ostringstream stream;
	stream << hex << setfill('0');

	// 판단 1. 각 바이트를 정확히 두 자리로 기록해 선행 0이 다른 바이트와 합쳐 보이지 않게 한다. 결과 문자열을 고정 다이제스트와 비교한다.
	for (size_t i = 0; i < byteCount; ++i)
	{
		stream << setw(2) << static_cast<uint32_t>(pBytes[i]);
	}

	return stream.str();
}

// 호출 위치 · Sha256_Hex, Validate_Writer_Independent_Golden. 호출자에게 돌려주는 결과는 Hex_Bytes(digest.data(), digest.size())이다.
template <size_t Size> static string Hex_Digest(const array<uint8_t, Size>& digest)
{
	return Hex_Bytes(digest.data(), digest.size());
}

// 호출 위치 · Append_F32_LE, Dump_Artist_Candidate. 이 단계에서 bytes의 끝에 원소를 추가한다.
static void Append_U32_LE(vector<uint8_t>& bytes, uint32_t value)
{
	bytes.push_back(static_cast<uint8_t>(value & 0xffu));
	bytes.push_back(static_cast<uint8_t>((value >> 8u) & 0xffu));
	bytes.push_back(static_cast<uint8_t>((value >> 16u) & 0xffu));
	bytes.push_back(static_cast<uint8_t>((value >> 24u) & 0xffu));
}

// 호출 위치 · Validate_Skinned_Basis_V15, Dump_Artist_Candidate.
static void Append_F32_LE(vector<uint8_t>& bytes, float value)
{
	Append_U32_LE(bytes, std::bit_cast<uint32_t>(value));
}

// 호출 위치 · Validate_Fixture_Identity, Validate_Writer_Independent_Golden. 이 단계에서 object의 원소 수를 맞춘다.
static string Sha256_Hex(const vector<uint8_t>& bytes)
{
	BCRYPT_ALG_HANDLE algorithm = {nullptr};
	BCRYPT_HASH_HANDLE hash = {nullptr};
	DWORD objectSize = {};
	DWORD resultSize = {};
	vector<uint8_t> object;
	array<uint8_t, 32> digest{};
	bool succeeded = false;

	// 판단 1. 해시 공급자가 없어 원본 식별값을 측정할 수 없으면 공통 정리 경로로 이동해 성공한 핸들만 해제한다.
	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
	{
		goto cleanup;
	}

	if (BCryptGetProperty(
			algorithm,
			BCRYPT_OBJECT_LENGTH,
			reinterpret_cast<PUCHAR>(&objectSize),
			sizeof(objectSize),
			&resultSize,
			0) < 0 ||
		sizeof(objectSize) != resultSize || 0 == objectSize)
	{
		goto cleanup;
	}

	object.resize(objectSize);

	if (BCryptCreateHash(algorithm, &hash, object.data(), objectSize, nullptr, 0, 0) < 0)
	{
		goto cleanup;
	}

	if (!bytes.empty() &&
		(bytes.size() > ULONG_MAX ||
		 BCryptHashData(hash, const_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), 0) < 0))
	{
		goto cleanup;
	}

	if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
	{
		goto cleanup;
	}

	succeeded = true;

cleanup:
	if (nullptr != hash)
	{
		BCryptDestroyHash(hash);
	}

	if (nullptr != algorithm)
	{
		BCryptCloseAlgorithmProvider(algorithm, 0);
	}

	return succeeded ? Hex_Digest(digest) : string{};
}

// 호출 위치 · Decode_Lowercase_Hex_File, Validate_Fixture_Identity. 이 단계에서 outBytes의 원소 수를 맞춘다.
static bool Read_File_Bytes(const filesystem::path& path, vector<uint8_t>& outBytes)
{
	ifstream stream(path, ios::binary | ios::ate);

	if (!stream)
	{
		return false;
	}

	const streamoff length = stream.tellg();

	// 판단 1. 파일 길이가 음수이거나 메모리 크기 형식으로 표현되지 않으면 같은 크기의 바이트열을 만들 수 없다. 파일 전체 비교 전에 실패한다.
	if (length < 0 || static_cast<uint64_t>(length) > SIZE_MAX)
	{
		return false;
	}

	outBytes.resize(static_cast<size_t>(length));
	stream.seekg(0, ios::beg);

	return outBytes.empty() || static_cast<bool>(stream.read(reinterpret_cast<char*>(outBytes.data()), length));
}

// 호출 위치 · Validate_Writer_Independent_Golden. 이 단계에서 outBytes의 기존 원소를 비운다.
static bool Canonicalize_Utf8_Lf(const vector<uint8_t>& source, vector<uint8_t>& outBytes)
{
	// 판단 1. 기준 표본은 BOM 없는 UTF-8을 요구한다. 첫 세 바이트가 BOM이면 줄바꿈 정규화로 가려 버리지 않고 형식 불일치로 반환한다.
	if (source.size() >= 3u && source[0] == 0xefu && source[1] == 0xbbu && source[2] == 0xbfu)
	{
		return false;
	}

	outBytes.clear();
	outBytes.reserve(source.size());

	for (size_t index = 0; index < source.size(); ++index)
	{
		if ('\r' == source[index])
		{
			if (index + 1u < source.size() && '\n' == source[index + 1u])
			{
				++index;
			}

			outBytes.push_back('\n');
		}
		else
		{
			outBytes.push_back(source[index]);
		}
	}

	return true;
}

// 호출 위치 · Decode_Lowercase_Hex_File.
static int Hex_Nibble(uint8_t value)
{
	// 판단 1. 숫자와 소문자 a~f만 한 자리의 16진 값으로 해석한다. 다른 문자는 잘못된 표본 표기라는 결과를 상위 판독기에 준다.
	if (value >= '0' && value <= '9')
	{
		return value - '0';
	}

	if (value >= 'a' && value <= 'f')
	{
		return value - 'a' + 10;
	}

	return -1;
}

// 호출 위치 · Validate_Writer_Independent_Golden. 이 단계에서 nibbles에서 사용할 저장 공간을 미리 확보한다.
static bool Decode_Lowercase_Hex_File(const filesystem::path& path, vector<uint8_t>& outBytes)
{
	vector<uint8_t> encoded;

	if (!Read_File_Bytes(path, encoded))
	{
		return false;
	}

	vector<uint8_t> nibbles;
	nibbles.reserve(encoded.size());

	// 판단 1. 표본 파일의 줄바꿈과 공백은 표기를 위한 것이다. 숫자를 이루는 문자만 남기고 허용하지 않는 자릿값이 나오면 복원을 중단한다.
	for (const uint8_t value : encoded)
	{
		if (0 != std::isspace(static_cast<unsigned char>(value)))
		{
			continue;
		}

		if (Hex_Nibble(value) < 0)
		{
			return false;
		}

		nibbles.push_back(value);
	}

	if (nibbles.empty() || 0 != nibbles.size() % 2u)
	{
		return false;
	}

	outBytes.clear();
	outBytes.reserve(nibbles.size() / 2u);

	for (size_t index = 0; index < nibbles.size(); index += 2u)
	{
		outBytes.push_back(static_cast<uint8_t>((Hex_Nibble(nibbles[index]) << 4) | Hex_Nibble(nibbles[index + 1u])));
	}

	return true;
}

// 호출 위치 · Validate_Corrupt_Baseline_Manifest, Validate_Corrupt_Fixture_Manifest.
static bool Validate_Fixture_Identity(
	const filesystem::path& root, const wchar_t* fileName, uint64_t expectedByteCount, string_view expectedSha256)
{
	// 판단 1. 파일명·기대 크기·64자리 SHA-256이 갖춰져야 표본의 동일성을 검증할 수 있다. 누락된 기준으로는 디코더 결과를 판정하지 않는다.
	if (nullptr == fileName || 0u == expectedByteCount || 64u != expectedSha256.size())
	{
		return false;
	}

	const filesystem::path path = root / fileName;
	error_code error;
	const filesystem::file_status status = filesystem::symlink_status(path, error);

	if (error || !filesystem::is_regular_file(status))
	{
		return false;
	}

	const uintmax_t byteCount = filesystem::file_size(path, error);

	if (error || 0u == byteCount || byteCount != expectedByteCount)
	{
		return false;
	}

	vector<uint8_t> bytes;

	return Read_File_Bytes(path, bytes) && bytes.size() == expectedByteCount && Sha256_Hex(bytes) == expectedSha256;
}

// 호출 위치 · Validate_Corrupt_Fixture_Manifest.
static const BASELINE_FIXTURE_EXPECTATION* Find_Corrupt_Baseline(CORRUPT_FIXTURE_KIND kind)
{
	// 판단 1. 손상시킨 파일 종류에 따라 정상 모델·골격·애니메이션의 기준 항목이 다르다. 대응 기준을 선택해 어떤 의존성이 손상됐는지 구분한다.
	switch (kind)
	{
	case CORRUPT_FIXTURE_KIND::MODEL:
		return &kCorruptBaselineManifest[0];
	case CORRUPT_FIXTURE_KIND::SKELETON:
		return &kCorruptBaselineManifest[1];
	case CORRUPT_FIXTURE_KIND::ANIMATION:
		return &kCorruptBaselineManifest[2];
	default:
		return nullptr;
	}
}

// 호출 위치 · wmain.
static bool Validate_Corrupt_Baseline_Manifest(const filesystem::path& root)
{
	return std::all_of(
		kCorruptBaselineManifest.begin(),
		kCorruptBaselineManifest.end(),
		[&root](const BASELINE_FIXTURE_EXPECTATION& baseline)
		{
			return Validate_Fixture_Identity(root, baseline.fileName, baseline.byteCount, baseline.sha256);
		});
}

// 호출 위치 · wmain. 이 단계에서 corruptNamedEntries의 끝에 원소를 추가한다.
static bool Validate_Corrupt_Fixture_Manifest(const filesystem::path& root)
{
	for (size_t left = 0; left < kCorruptFixtureManifest.size(); ++left)
	{
		const CORRUPT_FIXTURE_EXPECTATION& expectation = kCorruptFixtureManifest[left];
		const BASELINE_FIXTURE_EXPECTATION* baseline = Find_Corrupt_Baseline(expectation.kind);

		// 판단 1. 손상 표본은 식별 해시와 기대 오류를 모두 가져야 한다. 실패했다는 사실만으로 다른 원인의 디코드 오류를 통과시키지 않는다.
		if (nullptr == expectation.fileName || 0u == expectation.byteCount || 64u != expectation.sha256.size() ||
			expectation.expectedError.empty() || nullptr == baseline || expectation.sha256 == baseline->sha256 ||
			wstring_view(expectation.fileName) == baseline->fileName)
		{
			return false;
		}

		for (size_t right = left + 1u; right < kCorruptFixtureManifest.size(); ++right)
		{
			if (wstring_view(kCorruptFixtureManifest[left].fileName) ==
				wstring_view(kCorruptFixtureManifest[right].fileName))
			{
				return false;
			}
		}
	}

	error_code error;
	filesystem::directory_iterator iterator(root, error);

	if (error)
	{
		return false;
	}

	const filesystem::directory_iterator end;
	vector<wstring> corruptNamedEntries;

	for (; iterator != end; iterator.increment(error))
	{
		if (error)
		{
			return false;
		}

		const wstring fileName = iterator->path().filename().wstring();

		if (wstring_view(fileName).starts_with(L"corrupt_"))
		{
			corruptNamedEntries.push_back(fileName);
		}
	}

	if (error || corruptNamedEntries.size() != kCorruptFixtureManifest.size())
	{
		return false;
	}

	for (const CORRUPT_FIXTURE_EXPECTATION& expectation : kCorruptFixtureManifest)
	{
		if (corruptNamedEntries.end() ==
			std::find(corruptNamedEntries.begin(), corruptNamedEntries.end(), wstring(expectation.fileName)))
		{
			return false;
		}
	}

	const auto countKind = [](CORRUPT_FIXTURE_KIND kind)
	{
		return ranges::count(
			kCorruptFixtureManifest,
			kind,
			&WModelGeometryHarnessDetail::CORRUPT_FIXTURE_EXPECTATION::kind);
	};

	if (static_cast<size_t>(countKind(CORRUPT_FIXTURE_KIND::MODEL)) != kExpectedCorruptModelFixtureCount ||
		static_cast<size_t>(countKind(CORRUPT_FIXTURE_KIND::SKELETON)) != kExpectedCorruptSkeletonFixtureCount ||
		static_cast<size_t>(countKind(CORRUPT_FIXTURE_KIND::ANIMATION)) != kExpectedCorruptAnimationFixtureCount)
	{
		return false;
	}

	return std::all_of(
		kCorruptFixtureManifest.begin(),
		kCorruptFixtureManifest.end(),
		[&root](const CORRUPT_FIXTURE_EXPECTATION& expectation)
		{
			return Validate_Fixture_Identity(root, expectation.fileName, expectation.byteCount, expectation.sha256);
		});
}

// 호출 위치 · Dump_Artist_Candidate. 호출자에게 돌려주는 결과는 stream.str()이다.
static string Json_Escape(const string& value)
{
	ostringstream stream;

	for (const unsigned char character : value)
	{
		// 판단 1. 문자열 경로나 진단 안의 특수문자가 보고서 JSON의 경계를 바꾸지 않도록 문자별 표기로 기록한다.
		switch (character)
		{
		case '\\':
			stream << "\\\\";
			break;
		case '"':
			stream << "\\\"";
			break;
		case '\b':
			stream << "\\b";
			break;
		case '\f':
			stream << "\\f";
			break;
		case '\n':
			stream << "\\n";
			break;
		case '\r':
			stream << "\\r";
			break;
		case '\t':
			stream << "\\t";
			break;
		default:
			if (character < 0x20u)
			{
				stream << "\\u" << hex << setw(4) << setfill('0') << static_cast<uint32_t>(character) << dec;
			}
			else
			{
				stream << static_cast<char>(character);
			}
			break;
		}
	}

	return stream.str();
}

// 호출 위치 · Dump_Artist_Candidate. 호출자에게 돌려주는 결과는 stream.str()이다.
static string F32_Hex(float value)
{
	ostringstream stream;
	stream << hex << setw(8) << setfill('0') << std::bit_cast<uint32_t>(value);

	return stream.str();
}

#pragma pack(push, 1)
// 검사 코드의 Inspect_Legacy_WModel, Validate_Skinned_Basis_V15에서 같은 값으로 묶이는 versionMajor, versionMinor, flags를 이 형식으로 전달한다.
struct LEGACY_FILE_HEADER
{
	char magic[4];
	uint16_t versionMajor;
	uint16_t versionMinor;
	uint32_t flags;
	uint32_t contentSize;
};

// 검사 코드의 Inspect_Legacy_WModel, Validate_Skinned_Basis_Candidate에서 같은 값으로 묶이는 sectionCount, animationCount, flags를 이 형식으로 전달한다.
struct LEGACY_MODEL_HEADER
{
	char magic[4];
	uint32_t sectionCount;
	uint32_t animationCount;
	uint32_t flags;
	uint32_t reserved[4];
};

// 검사 코드의 Inspect_Legacy_WModel, Validate_Skinned_Basis_Candidate에서 같은 값으로 묶이는 type, index, offset를 이 형식으로 전달한다.
struct LEGACY_SECTION_DESC
{
	uint32_t type;
	uint32_t index;
	uint64_t offset;
	uint64_t size;
	char name[40];
};

// 검사 코드의 Inspect_Legacy_WModel, Validate_Skinned_Basis_V15에서 같은 값으로 묶이는 submeshCount, boneCount, vertexFormatFlags를 이 형식으로 전달한다.
struct LEGACY_MESH_HEADER
{
	char magic[4];
	uint32_t submeshCount;
	uint32_t boneCount;
	uint32_t vertexFormatFlags;
	uint32_t vertexStride;
	uint32_t totalVertexCount;
	uint32_t totalIndexCount;
	uint32_t indexStride;
	uint8_t hasBounding;
	uint8_t reserved[3];
};
#pragma pack(pop)

static_assert(sizeof(LEGACY_FILE_HEADER) == 16);
static_assert(sizeof(LEGACY_MODEL_HEADER) == 32);
static_assert(sizeof(LEGACY_SECTION_DESC) == 64);
static_assert(sizeof(LEGACY_MESH_HEADER) == 36);

// 검사 코드의 Sweep_Legacy_Resource_Corpus에서 같은 값으로 묶이는 submeshCount, skinned, hasBounds를 이 형식으로 전달한다.
struct LEGACY_LAYOUT
{
	uint32_t submeshCount = {};
	bool skinned = {false};
	bool hasBounds = {false};
};

// 호출 위치 · Inspect_Legacy_WModel, Validate_Skinned_Basis_V15.
template <typename Value> static bool Read_At(const vector<uint8_t>& bytes, size_t offset, Value& outValue)
{
	// 판단 1. 먼저 시작 위치를 검사한 뒤 남은 크기와 읽을 타입 크기를 비교한다. 잘린 이진 표본의 끝을 넘어 헤더나 정점을 읽지 않는다.
	if (offset > bytes.size() || sizeof(Value) > bytes.size() - offset)
	{
		return false;
	}

	memcpy(&outValue, bytes.data() + offset, sizeof(Value));

	return true;
}

// 호출 위치 · Inspect_Legacy_WModel. 호출자에게 돌려주는 결과는 0 == memcmp(pValue, pExpected, 4)이다.
static bool Has_Magic(const char* pValue, const char* pExpected)
{
	return 0 == memcmp(pValue, pExpected, 4);
}

// 호출 위치 · Sweep_Legacy_Resource_Corpus.
static bool Inspect_Legacy_WModel(const filesystem::path& path, LEGACY_LAYOUT& outLayout)
{
	ifstream stream(path, ios::binary | ios::ate);

	if (!stream)
	{
		return false;
	}

	const streamoff length = stream.tellg();

	// 판단 1. 빈 파일과 메모리에 표현할 수 없는 파일에는 검사할 구형 WModel 본문이 없다. 전체 읽기 버퍼를 만들기 전에 걸러낸다.
	if (length <= 0 || static_cast<uint64_t>(length) > SIZE_MAX)
	{
		return false;
	}

	vector<uint8_t> bytes(static_cast<size_t>(length));
	stream.seekg(0, ios::beg);

	if (!stream.read(reinterpret_cast<char*>(bytes.data()), length))
	{
		return false;
	}

	LEGACY_FILE_HEADER outer{};
	LEGACY_MODEL_HEADER model{};

	if (!Read_At(bytes, 0, outer) || !Has_Magic(outer.magic, "WINT") || outer.versionMajor != 1 ||
		outer.versionMinor != 0 || outer.flags != 0 || outer.contentSize != bytes.size() - sizeof(outer) ||
		!Read_At(bytes, sizeof(outer), model) || !Has_Magic(model.magic, "WMOD") || model.sectionCount < 2 ||
		model.sectionCount > 4096)
	{
		return false;
	}

	const size_t tableOffset = sizeof(outer) + sizeof(model);

	if (model.sectionCount > (bytes.size() - (min)(bytes.size(), tableOffset)) / sizeof(LEGACY_SECTION_DESC))
	{
		return false;
	}

	uint32_t meshSections = {};
	LEGACY_SECTION_DESC meshSection{};

	for (uint32_t row = 0; row < model.sectionCount; ++row)
	{
		LEGACY_SECTION_DESC section{};

		if (!Read_At(bytes, tableOffset + static_cast<size_t>(row) * sizeof(section), section))
		{
			return false;
		}

		if (1 == section.type)
		{
			meshSection = section;
			++meshSections;
		}
	}

	if (1 != meshSections || meshSection.offset > outer.contentSize ||
		meshSection.size > outer.contentSize - meshSection.offset ||
		meshSection.size < sizeof(LEGACY_FILE_HEADER) + sizeof(LEGACY_MESH_HEADER))
	{
		return false;
	}

	const size_t meshOffset = sizeof(outer) + static_cast<size_t>(meshSection.offset);
	LEGACY_FILE_HEADER meshOuter{};
	LEGACY_MESH_HEADER mesh{};

	if (!Read_At(bytes, meshOffset, meshOuter) || !Has_Magic(meshOuter.magic, "WINT") || meshOuter.versionMajor != 1 ||
		meshOuter.versionMinor != 0 || meshOuter.flags != 0 ||
		meshOuter.contentSize != meshSection.size - sizeof(meshOuter) ||
		!Read_At(bytes, meshOffset + sizeof(meshOuter), mesh) || !Has_Magic(mesh.magic, "WMSH") ||
		0 == mesh.submeshCount || mesh.hasBounding > 1)
	{
		return false;
	}

	outLayout.submeshCount = mesh.submeshCount;
	outLayout.skinned = 0 != (mesh.vertexFormatFlags & (1u << 4));
	outLayout.hasBounds = 0 != mesh.hasBounding;

	return true;
}

// 호출 위치 · Validate_Common_V11.
template <size_t Size> static bool Has_NonZero_Digest(const array<uint8_t, Size>& digest)
{
	for (const uint8_t value : digest)
	{
		// 판단 1. 다이제스트에 0이 아닌 바이트가 하나라도 있으면 초기화 상태와 구별된다. 모든 바이트가 0일 때만 비어 있는 지문으로 본다.
		if (0 != value)
		{
			return true;
		}
	}

	return false;
}

// 호출 위치 · Decode, Validate_Legacy_Skinned. 호출자에게 돌려주는 결과는 succeeded이다.
static bool Decode_Desc(const MODEL_ASSET_LOAD_DESC& desc, MODEL_ASSET_DATA& outAsset, MODEL_DECODE_REPORT& outReport)
{
	const bool succeeded = CModelDecoderRegistry::Get().Decode(desc, outAsset);
	outReport = CModelDecoderRegistry::Get().Get_LastReport();

	return succeeded;
}

// 호출 위치 · Validate_Color_V11, Validate_Writer_Independent_Golden. 호출자에게 돌려주는 결과는 Decode_Desc(desc, outAsset, outReport)이다.
static bool Decode(const filesystem::path& path, MODEL_ASSET_DATA& outAsset, MODEL_DECODE_REPORT& outReport)
{
	MODEL_ASSET_LOAD_DESC desc{};
	desc.assetRoot = path.parent_path();
	desc.meshPath = path;

	return Decode_Desc(desc, outAsset, outReport);
}

// 호출 위치 · Validate_Skinned_Basis_V15, Reject_Corrupt_Dependency.
static bool Is_Default_Asset(const MODEL_ASSET_DATA& asset)
{
	return asset.meshes.empty() && asset.materials.empty() && !asset.geometryMetadata.present && !asset.hasSkeleton &&
		   asset.skeleton.bones.empty() && asset.skeleton.sockets.empty() && asset.animations.empty();
}

// 호출 위치 · Validate_Color_V11, Validate_NoColor_V11.
static bool Validate_Common_V11(const MODEL_ASSET_DATA& asset, const MODEL_DECODE_REPORT& report)
{
	// 판단 1. 새 형식의 공통 메타데이터와 올바른 버전을 먼저 확보해야 채널·경계 상자를 같은 기준값으로 해석할 수 있다.
	//   정상 디코드와 메타데이터 양쪽의 존재 표시·1.1 버전을 먼저 요구한다. 원본 변환 100·기하 배율 0.01, 내용/메타 해시를 확인한 뒤 이 표본에 없는 제품 원본 증거 플래그도 검사한다.
	//   메시가 정확히 하나일 때만 첫 메시를 읽어 정점 셋·인덱스 0,2,1·내장 경계를 확인한다. 불일치면 이후 좌표 비교로 가지 않는다.
	if (!report.succeeded || !report.hasGeometryMetadata || !asset.geometryMetadata.present ||
		1 != asset.geometryMetadata.versionMajor || 1 != asset.geometryMetadata.versionMinor ||
		!Nearly_Equal(asset.geometryMetadata.sourceToWModelScale, 100.f) ||
		!Nearly_Equal(asset.geometryMetadata.geometryPreScale, 0.01f) ||
		!Has_NonZero_Digest(asset.geometryMetadata.payloadSha256) ||
		!Has_NonZero_Digest(asset.geometryMetadata.metadataIdentitySha256) ||
		0 != (asset.geometryMetadata.evidenceFlags & kProductSourceFidelity) || asset.meshes.size() != 1 ||
		asset.meshes.front().vertices.size() != 3 || asset.meshes.front().indices != vector<uint32_t>({0, 2, 1}) ||
		!asset.meshes.front().embeddedBounds.present)
	{
		return false;
	}

	const MODEL_MESH_BOUNDS_DATA& bounds = asset.meshes.front().embeddedBounds;

	return Nearly_Equal(bounds.minimum.x, 100.f) && Nearly_Equal(bounds.minimum.y, 200.f) &&
		   Nearly_Equal(bounds.minimum.z, -800.f) && Nearly_Equal(bounds.maximum.x, 400.f) &&
		   Nearly_Equal(bounds.maximum.y, 600.f) && Nearly_Equal(bounds.maximum.z, -300.f) &&
		   Nearly_Equal(bounds.center.x, 250.f) && Nearly_Equal(bounds.center.y, 400.f) &&
		   Nearly_Equal(bounds.center.z, -550.f);
}

// 호출 위치 · Validate_Writer_Independent_Golden, wmain.
static bool Validate_Color_V11(const filesystem::path& path)
{
	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};

	if (!Decode(path, asset, report) || !Validate_Common_V11(asset, report))
	{
		return false;
	}

	const MODEL_MESH_DATA& mesh = asset.meshes.front();
	const uint32_t expectedMask = kStaticBase | kTangentHandedness | kColor0;

	// 판단 1. 정점색 보존을 확인하려면 채널 마스크와 실제 정점색 자료가 일치해야 한다. 이후 원소 단위 비교에 들어가기 전에 양쪽을 함께 본다.
	if (!mesh.hasColor0 || asset.geometryMetadata.channelMask != expectedMask ||
		0 == (asset.geometryMetadata.evidenceFlags & MODEL_GEOMETRY_COLOR0_PRESERVED_FROM_GLTF))
	{
		return false;
	}

	const array<float, 3> expectedW = {-1.f, 1.f, -1.f};
	const array<float, 3> expectedBinormalZ = {1.f, -1.f, 1.f};
	const array<float3_t, 3> expectedPosition = {
		float3_t{100.f, 200.f, -300.f},
		float3_t{400.f, 200.f, -300.f},
		float3_t{100.f, 600.f, -800.f},
	};
	const array<float2_t, 3> expectedUv0 = {
		float2_t{0.f, 0.f},
		float2_t{1.f, 0.f},
		float2_t{0.f, 1.f},
	};
	const array<uint32_t, 3> expectedColor = {0x44332211u, 0x88776655u, 0xccbbaa99u};

	if (mesh.tangentHandedness.size() != mesh.vertices.size() || mesh.color0Rgba8.size() != mesh.vertices.size() ||
		mesh.name != "fixture" || 0 != mesh.materialIndex)
	{
		return false;
	}

	for (size_t i = 0; i < mesh.vertices.size(); ++i)
	{
		const VTXMESH& vertex = mesh.vertices[i];

		// 판단 2. 한 정점에서 위치 XYZ·법선·접선·UV0를 같은 인덱스의 기대값과 순서대로 비교한다. 좌표만 보존된 경우를 통과시키지 않는다.
		//   접선 부호·종법선 Z·정점색까지 맞아야 해당 정점이 같은 기하 증거다. 첫 차이에서 반환하므로 이후 성분이나 다음 정점은 검사하지 않는다.
		if (!Nearly_Equal(vertex.vPosition.x, expectedPosition[i].x) ||
			!Nearly_Equal(vertex.vPosition.y, expectedPosition[i].y) ||
			!Nearly_Equal(vertex.vPosition.z, expectedPosition[i].z) || !Nearly_Equal(vertex.vNormal.x, 0.f) ||
			!Nearly_Equal(vertex.vNormal.y, 1.f) || !Nearly_Equal(vertex.vNormal.z, 0.f) ||
			!Nearly_Equal(vertex.vTangent.x, 1.f) || !Nearly_Equal(vertex.vTangent.y, 0.f) ||
			!Nearly_Equal(vertex.vTangent.z, 0.f) || !Nearly_Equal(vertex.vTexcoord.x, expectedUv0[i].x) ||
			!Nearly_Equal(vertex.vTexcoord.y, expectedUv0[i].y) ||
			!Nearly_Equal(mesh.tangentHandedness[i], expectedW[i]) ||
			!Nearly_Equal(vertex.vBinormal.z, expectedBinormalZ[i]) || mesh.color0Rgba8[i] != expectedColor[i])
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · wmain.
static bool Validate_Writer_Independent_Golden(const filesystem::path& hexPath, const filesystem::path& manifestPath)
{
	vector<uint8_t> manifestBytes;
	vector<uint8_t> canonicalManifestBytes;
	vector<uint8_t> goldenBytes;

	// 판단 1. 독립 표본은 작성기가 다시 만든 결과와 독립된 기준이어야 한다. 기준 매니페스트의 정규화 바이트와 해시부터 확인한다.
	if (!Read_File_Bytes(manifestPath, manifestBytes) || !Canonicalize_Utf8_Lf(manifestBytes, canonicalManifestBytes) ||
		Sha256_Hex(canonicalManifestBytes) != kWriterIndependentManifestSha256 ||
		!Decode_Lowercase_Hex_File(hexPath, goldenBytes) || goldenBytes.size() != kWriterIndependentGoldenByteCount ||
		Sha256_Hex(goldenBytes) != kWriterIndependentGoldenSha256)
	{
		return false;
	}

	error_code error;
	const filesystem::path temporaryPath =
		filesystem::temp_directory_path(error) /
		(L"lostark-wmodel-v11-independent-" + to_wstring(static_cast<uint32_t>(_getpid())) + L".wmodel");

	if (error)
	{
		return false;
	}

	{
		ofstream stream(temporaryPath, ios::binary | ios::trunc);

		if (!stream || !stream.write(
						   reinterpret_cast<const char*>(goldenBytes.data()),
						   static_cast<streamsize>(goldenBytes.size())))
		{
			filesystem::remove(temporaryPath, error);
			return false;
		}
	}

	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};
	const bool valid =
		Validate_Color_V11(temporaryPath) && Decode(temporaryPath, asset, report) && report.succeeded &&
		Hex_Digest(asset.geometryMetadata.payloadSha256) == kWriterIndependentPayloadSha256 &&
		Hex_Digest(asset.geometryMetadata.metadataIdentitySha256) == kWriterIndependentMetadataIdentitySha256;

	filesystem::remove(temporaryPath, error);

	return valid && !error;
}

// 호출 위치 · wmain.
static bool Validate_NoColor_V11(const filesystem::path& path)
{
	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};

	// 판단 1. 색상이 없는 v1.1 표본도 공통 메타데이터를 먼저 통과해야 한다. 이후 정점색 채널·배열·보존 표시가 모두 비었는지 비교한다.
	if (!Decode(path, asset, report) || !Validate_Common_V11(asset, report))
	{
		return false;
	}

	const MODEL_MESH_DATA& mesh = asset.meshes.front();

	return !mesh.hasColor0 && mesh.tangentHandedness.size() == mesh.vertices.size() && mesh.color0Rgba8.empty() &&
		   asset.geometryMetadata.channelMask == (kStaticBase | kTangentHandedness) &&
		   0 == (asset.geometryMetadata.evidenceFlags & MODEL_GEOMETRY_COLOR0_PRESERVED_FROM_GLTF);
}

// 호출 위치 · wmain.
static bool Validate_Tangent_W_Boundary(const filesystem::path& path)
{
	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};

	// 판단 1. 공통 형식을 읽은 뒤 접선 부호 경계값의 정확한 비트열과 허용 여부를 함께 확인해 반올림으로 가려지는 차이를 검출한다.
	if (!Decode(path, asset, report) || !Validate_Common_V11(asset, report))
	{
		return false;
	}

	const MODEL_MESH_DATA& mesh = asset.meshes.front();

	return !mesh.tangentHandedness.empty() && std::bit_cast<uint32_t>(mesh.tangentHandedness.front()) == 0xbf800008u &&
		   Is_Valid_Tangent_Handedness(mesh.tangentHandedness.front());
}

// 호출 위치 · wmain.
static bool Validate_Legacy_Metadata_Absent(const filesystem::path& path)
{
	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};

	// 판단 1. 구형 표본은 정상적으로 복원돼야 메타데이터의 부재를 확인할 수 있다. 읽기 실패를 선택 채널이 없다는 근거로 삼지 않는다.
	if (!Decode(path, asset, report))
	{
		return false;
	}

	return report.succeeded && !report.hasGeometryMetadata && !asset.geometryMetadata.present &&
		   asset.meshes.size() == 1 && !asset.meshes.front().embeddedBounds.present &&
		   !asset.meshes.front().hasColor0 && asset.meshes.front().tangentHandedness.empty() &&
		   asset.meshes.front().color0Rgba8.empty();
}

static bool Has_LegacyTriangleLayout(const Engine::MODEL_MESH_DATA& mesh)
{
	return mesh.vertices.size() == 3 && mesh.indices.size() == 3 && !mesh.embeddedBounds.present && !mesh.hasColor0 &&
		   mesh.tangentHandedness.empty() && mesh.color0Rgba8.empty();
}

// 호출 위치 · wmain.
static bool Validate_Legacy_Static_Multisubmesh(const filesystem::path& path)
{
	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};

	// 판단 1. 구형 정적 모델을 복원한 뒤 두 서브메시와 두 재질이 모두 남는지 확인한다. 첫 메시 하나의 성공만으로 파일 전체 호환성을 판정하지 않는다.
	if (!Decode(path, asset, report))
	{
		return false;
	}

	return report.succeeded && !report.hasGeometryMetadata && asset.meshes.size() == 2 && asset.materials.size() == 2 &&
		   std::all_of(asset.meshes.begin(), asset.meshes.end(), Has_LegacyTriangleLayout);
}

// 호출 위치 · wmain. 이 단계에서 desc.animationPaths의 끝에 원소를 추가한다.
static bool Validate_Legacy_Skinned(const filesystem::path& root)
{
	MODEL_ASSET_LOAD_DESC desc{};
	desc.assetRoot = root;
	desc.meshPath = root / L"legacy_skinned.wmesh";
	desc.skeletonPath = root / L"legacy_skinned.wskel";
	desc.animationPaths.push_back(root / L"legacy_skinned.wanim");
	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};

	// 판단 1. 구형 스키닝은 모델·골격·애니메이션을 함께 열어야 검증할 수 있다. 복원 성공 뒤 스키닝 정점과 정적 정점의 분리 상태를 대조한다.
	if (!Decode_Desc(desc, asset, report))
	{
		return false;
	}

	return report.succeeded && asset.hasSkeleton && asset.skeleton.bones.size() == 1 && asset.animations.size() == 1 &&
		   asset.meshes.size() == 1 && asset.meshes.front().skinnedVertices.size() == 3 &&
		   asset.meshes.front().vertices.empty() && asset.meshes.front().tangentHandedness.empty() &&
		   asset.meshes.front().color0Rgba8.empty();
}

// 호출 위치 · wmain. 검사 조건 중 valid가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool Validate_Skinned_Basis_V15(const filesystem::path& root)
{
	vector<uint8_t> legacy;
	LEGACY_FILE_HEADER file{};
	LEGACY_MESH_HEADER mesh{};
	constexpr size_t vertexOffset = 16u + 36u + 48u;

	if (!Read_File_Bytes(root / L"legacy_skinned.wmesh", legacy) || !Read_At(legacy, 0, file) ||
		!Read_At(legacy, 16, mesh) || file.versionMinor != 0 || mesh.submeshCount != 1 || mesh.totalVertexCount != 3 ||
		mesh.vertexStride != 76 || legacy.size() < vertexOffset + 3u * 76u)
	{
		return false;
	}

	vector<uint8_t> valid(legacy.begin(), legacy.begin() + vertexOffset);

	// 판단 1. 구형 정점에서 각 정점의 입력 범위를 차례로 취해 새 기저 표본을 만든다. 정상본에서 한 필드만 바꾼 잘못된 입력도 같은 기준으로 비교한다.
	for (size_t vertex = 0; vertex < 3; ++vertex)
	{
		const size_t source = vertexOffset + vertex * 76u;
		valid.insert(valid.end(), legacy.begin() + source, legacy.begin() + source + 76u);
		Append_F32_LE(valid, vertex == 1 ? -1.f : 1.f);

		const float normal[3] = {0.f, 1.f, 0.f};
		const float tangent[3] = {1.f, 0.f, 0.f};

		memcpy(valid.data() + vertexOffset + vertex * 80u + 12u, normal, sizeof(normal));
		memcpy(valid.data() + vertexOffset + vertex * 80u + 32u, tangent, sizeof(tangent));
	}

	valid.insert(valid.end(), legacy.begin() + vertexOffset + 3u * 76u, legacy.end());
	file.versionMinor = 5;
	file.contentSize = static_cast<uint32_t>(valid.size() - sizeof(file));
	mesh.vertexStride = 80;
	mesh.vertexFormatFlags = 0x3fu;
	memcpy(valid.data(), &file, sizeof(file));
	memcpy(valid.data() + sizeof(file), &mesh, sizeof(mesh));

	const auto temporaryPath = root / (L"skinned_basis_v15_" + to_wstring(_getpid()) + L".wmesh");
	const auto check = [&](const vector<uint8_t>& bytes, bool expectSuccess)
	{
		{
			ofstream stream(temporaryPath, ios::binary | ios::trunc);

			if (!stream.write(reinterpret_cast<const char*>(bytes.data()), bytes.size()))
			{
				return false;
			}
		}
		MODEL_ASSET_LOAD_DESC desc{};
		desc.assetRoot = root;
		desc.meshPath = temporaryPath;
		desc.skeletonPath = root / L"legacy_skinned.wskel";
		MODEL_ASSET_DATA asset{};
		MODEL_DECODE_REPORT report{};
		const bool decoded = Decode_Desc(desc, asset, report);
		error_code removeError;
		filesystem::remove(temporaryPath, removeError);

		if (removeError)
		{
			return false;
		}

		if (!expectSuccess)
		{
			return !decoded && !report.succeeded && !report.error.empty() && Is_Default_Asset(asset);
		}

		if (!decoded || !report.succeeded || !asset.hasSkeleton || asset.meshes.size() != 1 ||
			asset.meshes.front().skinnedVertices.size() != 3)
		{
			return false;
		}

		for (size_t vertex = 0; vertex < 3; ++vertex)
		{
			const auto& value = asset.meshes.front().skinnedVertices[vertex];

			if (!Nearly_Equal(value.vNormal.y, 1.f) || !Nearly_Equal(value.vTangent.x, 1.f) ||
				!Nearly_Equal(value.vBinormal.x, 0.f) || !Nearly_Equal(value.vBinormal.y, 0.f) ||
				!Nearly_Equal(value.vBinormal.z, vertex == 1 ? 1.f : -1.f))
			{
				return false;
			}
		}

		return true;
	};
	bool succeeded = check(valid, true);
	const auto rejectU32 = [&](size_t offset, uint32_t value)
	{
		auto bytes = valid;

		memcpy(bytes.data() + offset, &value, sizeof(value));
		return check(bytes, false);
	};

	succeeded = rejectU32(vertexOffset + 76u, 0u) && succeeded;
	succeeded = rejectU32(vertexOffset + 76u, 0x7fc00000u) && succeeded;
	succeeded = rejectU32(vertexOffset + 16u, 0u) && succeeded; // Zero normal.
	succeeded = rejectU32(vertexOffset + 16u, 0x7f800000u) && succeeded;
	succeeded = rejectU32(vertexOffset + 32u, 0u) && succeeded; // Zero tangent.
	auto parallel = valid;

	memcpy(parallel.data() + vertexOffset + 32u, parallel.data() + vertexOffset + 12u, 12u);
	succeeded = check(parallel, false) && succeeded;
	succeeded = rejectU32(16u + 12u, 0x1fu) && succeeded; // Missing handedness flag.
	succeeded = rejectU32(16u + 12u, 0xbfu) && succeeded; // Unsupported UV1.
	succeeded = rejectU32(16u + 16u, 76u) && succeeded;

	return succeeded;
}

// 호출 위치 · wmain.
static bool Validate_Skinned_Basis_Candidate(const filesystem::path& path)
{
	vector<uint8_t> bytes;
	LEGACY_FILE_HEADER file{};
	LEGACY_MODEL_HEADER model{};

	if (!Read_File_Bytes(path, bytes) || !Read_At(bytes, 0, file) || file.versionMinor != 5 ||
		!Read_At(bytes, sizeof(file), model))
	{
		return false;
	}

	size_t meshOffset = 0;

	// 판단 1. 단면마다 저장한 위치가 다를 수 있어 섹션 표를 따라가며 기저 판정에 쓸 데이터의 범위를 찾는다.
	for (uint32_t row = 0; row < model.sectionCount; ++row)
	{
		LEGACY_SECTION_DESC section{};

		if (!Read_At(bytes, sizeof(file) + sizeof(model) + row * sizeof(section), section))
		{
			return false;
		}

		if (section.type == 1)
		{
			meshOffset = sizeof(file) + static_cast<size_t>(section.offset);
		}
	}

	LEGACY_FILE_HEADER meshFile{};
	LEGACY_MESH_HEADER mesh{};

	if (!meshOffset || !Read_At(bytes, meshOffset, meshFile) || meshFile.versionMinor != 5 ||
		!Read_At(bytes, meshOffset + sizeof(meshFile), mesh) || mesh.vertexStride != 80)
	{
		return false;
	}

	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};

	if (!Decode(path, asset, report) || !report.succeeded || !asset.hasSkeleton ||
		asset.meshes.size() != mesh.submeshCount)
	{
		return false;
	}

	const size_t vertexBlob = meshOffset + sizeof(meshFile) + sizeof(mesh) + mesh.submeshCount * 48u;
	size_t positive = 0, negative = 0, vertexIndex = 0;

	for (const auto& decodedMesh : asset.meshes)
	{
		for (const auto& vertex : decodedMesh.skinnedVertices)
		{
			float sign = 0.f;

			if (!Read_At(bytes, vertexBlob + vertexIndex++ * 80u + 76u, sign))
			{
				return false;
			}

			const auto cross = DirectX::XMVector3Normalize(
				DirectX::XMVector3Cross(
					DirectX::XMLoadFloat3(&vertex.vNormal),
					DirectX::XMLoadFloat3(&vertex.vTangent)));
			const float decodedSign =
				DirectX::XMVectorGetX(DirectX::XMVector3Dot(cross, DirectX::XMLoadFloat3(&vertex.vBinormal)));

			if (!Nearly_Equal(decodedSign, sign))
			{
				return false;
			}

			(sign > 0.f ? positive : negative)++;
		}
	}

	cout << "WModel skinned source basis: vertices=" << vertexIndex << " positive=" << positive
		 << " negative=" << negative << '\n';

	return vertexIndex == mesh.totalVertexCount && positive != 0 && negative != 0;
}

// 검사 코드의 wmain에서 같은 값으로 묶이는 decodeRejected, transactionalRollback, errorCategoryMatched를 이 형식으로 전달한다.
struct CORRUPT_REJECTION_RESULT
{
	bool decodeRejected = false;
	bool transactionalRollback = false;
	bool errorCategoryMatched = false;
	string error{};
};

// 호출 위치 · wmain. 이 단계에서 desc.animationPaths의 끝에 원소를 추가한다.
static CORRUPT_REJECTION_RESULT Reject_Corrupt_Dependency(
	const filesystem::path& root, const CORRUPT_FIXTURE_EXPECTATION& expectation)
{
	const bool corruptSkeleton = CORRUPT_FIXTURE_KIND::SKELETON == expectation.kind;

	// 판단 1. 이 검사는 골격이나 애니메이션 의존성의 손상을 다룬다. 모델 본체 표본은 해당 의존성 조합에서 검사할 대상으로 만들지 않는다.
	if (!corruptSkeleton && CORRUPT_FIXTURE_KIND::ANIMATION != expectation.kind)
	{
		return {};
	}

	MODEL_ASSET_LOAD_DESC desc{};
	desc.assetRoot = root;
	desc.meshPath = root / L"legacy_skinned.wmesh";
	desc.skeletonPath = root / (corruptSkeleton ? expectation.fileName : L"legacy_skinned.wskel");

	if (!corruptSkeleton)
	{
		desc.animationPaths.push_back(root / expectation.fileName);
	}

	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};
	const bool decoded = Decode_Desc(desc, asset, report);

	return {
		!decoded && !report.succeeded && !report.error.empty(),
		Is_Default_Asset(asset),
		report.error == expectation.expectedError,
		report.error,
	};
}

// 호출 위치 · Validate_Artist_Candidate, Dump_Artist_Candidate.
static bool Is_Valid_Artist_Candidate(const MODEL_ASSET_DATA& asset, const MODEL_DECODE_REPORT& report)
{
	if (!report.succeeded || !report.hasGeometryMetadata || !asset.geometryMetadata.present ||
		!Nearly_Equal(asset.geometryMetadata.sourceToWModelScale, 100.f) ||
		!Nearly_Equal(asset.geometryMetadata.geometryPreScale, 0.01f) ||
		0 != (asset.geometryMetadata.evidenceFlags & kProductSourceFidelity) || asset.meshes.empty())
	{
		return false;
	}

	// 판단 1. 메시마다 삼각형 인덱스 구성과 접선·색 채널의 원소 수가 정점 수에 맞아야 실제 아티스트 후보로 비교할 수 있다.
	for (const MODEL_MESH_DATA& mesh : asset.meshes)
	{
		if (mesh.vertices.empty() || mesh.indices.empty() || 0 != mesh.indices.size() % 3 ||
			!mesh.embeddedBounds.present || mesh.tangentHandedness.size() != mesh.vertices.size() ||
			(mesh.hasColor0 != !mesh.color0Rgba8.empty()) ||
			(mesh.hasColor0 && mesh.color0Rgba8.size() != mesh.vertices.size()))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · wmain. 호출자에게 돌려주는 결과는 Decode(path, asset, report) && Is_Valid_Artist_Candidate(asset, report)이다.
static bool Validate_Artist_Candidate(const filesystem::path& path)
{
	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};

	return Decode(path, asset, report) && Is_Valid_Artist_Candidate(asset, report);
}

// 호출 위치 · wmain. 이 단계에서 positions에서 사용할 저장 공간을 미리 확보한다.
static bool Dump_Artist_Candidate(const filesystem::path& path)
{
	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};

	if (!Decode(path, asset, report) || !Is_Valid_Artist_Candidate(asset, report))
	{
		return false;
	}

	ostringstream output;
	output << "{\"schema\":\"lostark.wmodel-decoded-semantic-dump\",";
	output << "\"formatVersion\":1,";
	output << "\"channelMask\":" << asset.geometryMetadata.channelMask << ',';
	output << "\"evidenceFlags\":" << asset.geometryMetadata.evidenceFlags << ',';
	output << "\"sourceToWModelScaleF32Hex\":\"" << F32_Hex(asset.geometryMetadata.sourceToWModelScale) << "\",";
	output << "\"geometryPreScaleF32Hex\":\"" << F32_Hex(asset.geometryMetadata.geometryPreScale) << "\",";
	output << "\"payloadSha256\":\"" << Hex_Digest(asset.geometryMetadata.payloadSha256) << "\",";
	output << "\"metadataIdentitySha256\":\"" << Hex_Digest(asset.geometryMetadata.metadataIdentitySha256) << "\",";
	output << "\"meshes\":[";

	// 판단 1. 메시별 위치와 속성을 각각 추출해 보고한다. 한 모델 안에서도 서로 다른 서브메시의 기하 정보가 섞이지 않게 한다.
	for (size_t meshIndex = 0; meshIndex < asset.meshes.size(); ++meshIndex)
	{
		const MODEL_MESH_DATA& mesh = asset.meshes[meshIndex];
		vector<uint8_t> positions;
		vector<uint8_t> normals;
		vector<uint8_t> tangents;
		vector<uint8_t> uv0;
		vector<uint8_t> uv1;
		vector<uint8_t> tangentW;
		vector<uint8_t> color0;
		vector<uint8_t> indices;
		positions.reserve(mesh.vertices.size() * 12u);
		normals.reserve(mesh.vertices.size() * 12u);
		tangents.reserve(mesh.vertices.size() * 12u);
		uv0.reserve(mesh.vertices.size() * 8u);
		tangentW.reserve(mesh.tangentHandedness.size() * 4u);
		color0.reserve(mesh.color0Rgba8.size() * 4u);
		indices.reserve(mesh.indices.size() * 4u);

		for (const VTXMESH& vertex : mesh.vertices)
		{
			Append_F32_LE(positions, vertex.vPosition.x);
			Append_F32_LE(positions, vertex.vPosition.y);
			Append_F32_LE(positions, vertex.vPosition.z);
			Append_F32_LE(normals, vertex.vNormal.x);
			Append_F32_LE(normals, vertex.vNormal.y);
			Append_F32_LE(normals, vertex.vNormal.z);
			Append_F32_LE(tangents, vertex.vTangent.x);
			Append_F32_LE(tangents, vertex.vTangent.y);
			Append_F32_LE(tangents, vertex.vTangent.z);
			Append_F32_LE(uv0, vertex.vTexcoord.x);
			Append_F32_LE(uv0, vertex.vTexcoord.y);

			if (mesh.hasTexcoord1)
			{
				Append_F32_LE(uv1, vertex.vTexcoord1.x);
				Append_F32_LE(uv1, vertex.vTexcoord1.y);
			}
		}

		for (const float value : mesh.tangentHandedness)
		{
			Append_F32_LE(tangentW, value);
		}

		for (const uint32_t value : mesh.color0Rgba8)
		{
			Append_U32_LE(color0, value);
		}

		for (const uint32_t value : mesh.indices)
		{
			Append_U32_LE(indices, value);
		}

		const string positionSha = Sha256_Hex(positions);
		const string normalSha = Sha256_Hex(normals);
		const string tangentSha = Sha256_Hex(tangents);
		const string uvSha = Sha256_Hex(uv0);
		const string tangentWSha = Sha256_Hex(tangentW);
		const string colorSha = mesh.hasColor0 ? Sha256_Hex(color0) : string{};
		const string indexSha = Sha256_Hex(indices);

		if (positionSha.empty() || normalSha.empty() || tangentSha.empty() || uvSha.empty() || tangentWSha.empty() ||
			indexSha.empty() || (mesh.hasColor0 && colorSha.empty()))
		{
			return false;
		}

		if (0 != meshIndex)
		{
			output << ',';
		}

		output << "{\"name\":\"" << Json_Escape(mesh.name) << "\",";
		output << "\"materialIndex\":" << mesh.materialIndex << ',';
		output << "\"vertexCount\":" << mesh.vertices.size() << ',';
		output << "\"indexCount\":" << mesh.indices.size() << ',';
		output << "\"positionSha256\":\"" << positionSha << "\",";
		output << "\"normalSha256\":\"" << normalSha << "\",";
		output << "\"tangentXyzSha256\":\"" << tangentSha << "\",";
		output << "\"uv0Sha256\":\"" << uvSha << "\",";

		if (mesh.hasTexcoord1)
		{
			output << "\"uv1Sha256\":\"" << Sha256_Hex(uv1) << "\",";
		}

		output << "\"tangentWSha256\":\"" << tangentWSha << "\",";
		output << "\"hasColor0\":" << (mesh.hasColor0 ? "true" : "false") << ',';
		output << "\"color0Sha256\":";

		if (mesh.hasColor0)
		{
			output << '"' << colorSha << '"';
		}
		else
		{
			output << "null";
		}

		output << ",\"indexU32Sha256\":\"" << indexSha << "\",";
		output << "\"boundsF32Hex\":[";

		const float bounds[] = {
			mesh.embeddedBounds.minimum.x,
			mesh.embeddedBounds.minimum.y,
			mesh.embeddedBounds.minimum.z,
			mesh.embeddedBounds.maximum.x,
			mesh.embeddedBounds.maximum.y,
			mesh.embeddedBounds.maximum.z,
			mesh.embeddedBounds.center.x,
			mesh.embeddedBounds.center.y,
			mesh.embeddedBounds.center.z,
			mesh.embeddedBounds.radius,
		};

		for (size_t valueIndex = 0; valueIndex < std::size(bounds); ++valueIndex)
		{
			if (0 != valueIndex)
			{
				output << ',';
			}

			output << '"' << F32_Hex(bounds[valueIndex]) << '"';
		}

		output << "]}";
	}

	output << "]}\n";
	cout << output.str();

	return cout.good();
}

static bool Is_SkinnedMesh(const Engine::MODEL_MESH_DATA& mesh)
{
	return Engine::MODEL_VERTEX_KIND::SKINNED == mesh.vertexKind;
}

static bool Is_StaticMesh(const Engine::MODEL_MESH_DATA& mesh)
{
	return Engine::MODEL_VERTEX_KIND::STATIC == mesh.vertexKind;
}

static bool Has_LegacyMeshGeometry(const Engine::MODEL_MESH_DATA& mesh)
{
	return !mesh.embeddedBounds.present && !mesh.hasColor0 && mesh.tangentHandedness.empty() &&
		   mesh.color0Rgba8.empty() && !mesh.indices.empty() &&
		   (!mesh.vertices.empty() || !mesh.skinnedVertices.empty());
}

// 호출 위치 · wmain. 이 단계에서 files의 끝에 원소를 추가한다.
static bool Sweep_Legacy_Resource_Corpus(const filesystem::path& root, uint32_t expectedFiles = 0u)
{
	error_code error;

	if (!filesystem::is_directory(root, error) || error)
	{
		return false;
	}

	vector<filesystem::path> files;

	// 판단 1. 리소스 트리에는 다른 자산도 있다. 접근 오류와 일반 파일 여부를 확인하며 구형 모델 형식에 해당하는 파일만 검사한다.
	for (filesystem::recursive_directory_iterator
			 iterator(root, filesystem::directory_options::skip_permission_denied, error),
		 end;
		 iterator != end;
		 iterator.increment(error))
	{
		if (error)
		{
			return false;
		}

		if (!iterator->is_regular_file(error) || error)
		{
			continue;
		}

		wstring extension = iterator->path().extension().wstring();
		std::transform(
			extension.begin(),
			extension.end(),
			extension.begin(),
			[](wchar_t value)
			{
				return static_cast<wchar_t>(std::towlower(value));
			});

		if (extension == L".wmodel")
		{
			files.push_back(iterator->path());
		}
	}

	std::sort(files.begin(), files.end());

	uint32_t staticCount = {};
	uint32_t skinnedCount = {};
	uint32_t hasBoundsCount = {};
	uint32_t multiSubmeshCount = {};

	for (const filesystem::path& path : files)
	{
		LEGACY_LAYOUT layout{};
		MODEL_ASSET_DATA asset{};
		MODEL_DECODE_REPORT report{};
		MODEL_ASSET_LOAD_DESC desc{};
		desc.assetRoot = root;
		desc.meshPath = path;

		if (!Inspect_Legacy_WModel(path, layout) || !Decode_Desc(desc, asset, report) || !report.succeeded ||
			report.hasGeometryMetadata || asset.geometryMetadata.present ||
			asset.meshes.size() != layout.submeshCount || asset.meshes.empty())
		{
			wcerr << L"Legacy WModel corpus rejection: " << path << L'\n';
			return false;
		}

		const bool decodedSkinned = std::all_of(asset.meshes.begin(), asset.meshes.end(), Is_SkinnedMesh);
		const bool decodedStatic = std::all_of(asset.meshes.begin(), asset.meshes.end(), Is_StaticMesh);
		const bool legacySidecarsAbsent = std::all_of(asset.meshes.begin(), asset.meshes.end(), Has_LegacyMeshGeometry);

		if ((layout.skinned && !decodedSkinned) || (!layout.skinned && !decodedStatic) || !legacySidecarsAbsent)
		{
			return false;
		}

		if (layout.skinned)
		{
			++skinnedCount;
		}
		else
		{
			++staticCount;
		}

		if (layout.hasBounds)
		{
			++hasBoundsCount;
		}

		if (layout.submeshCount > 1)
		{
			++multiSubmeshCount;
		}
	}

	const bool defaultCorpusValid =
		files.size() == kExpectedLegacyResourceCorpusCount && staticCount == kExpectedLegacyStaticCount &&
		skinnedCount == kExpectedLegacySkinnedCount && hasBoundsCount == kExpectedLegacyBoundsCount &&
		multiSubmeshCount == kExpectedLegacyMultiSubmeshCount;

	// An explicit bounded subset retains every per-file decoder/legacy check.
	// The established complete-corpus counts remain mandatory by default.
	const bool valid = expectedFiles ? files.size() == expectedFiles : defaultCorpusValid;
	cout << "Legacy WModel C++ corpus sweep: files=" << files.size() << " static=" << staticCount
		 << " skinned=" << skinnedCount << " hasBounds=" << hasBoundsCount << " multiSubmesh=" << multiSubmeshCount
		 << " metadataAbsent=" << files.size()
		 << " expectedFiles=" << (expectedFiles ? expectedFiles : kExpectedLegacyResourceCorpusCount)
		 << " valid=" << valid << '\n';

	return valid;
}

// 호출 위치 · wmain.
static CORRUPT_REJECTION_RESULT Reject_Corrupt(const filesystem::path& path, string_view expectedError)
{
	MODEL_ASSET_DATA asset{};
	MODEL_DECODE_REPORT report{};
	const bool decoded = Decode(path, asset, report);

	return {
		!decoded && !report.succeeded && !report.error.empty(),
		Is_Default_Asset(asset),
		report.error == expectedError,
		report.error,
	};
}
NS_END
using namespace WModelGeometryHarnessDetail;

// CRT가 시작하는 이 하네스의 진입점이다. 검사 결과를 호출한 프로세스에 종료 코드로 돌려준다.
int wmain(int argc, wchar_t** argv)
{
	// 판단 1. 스키닝 기저 후보 확인 인자를 사용하면 지정 파일 하나의 결과로 종료한다. 전체 회귀 표본의 집계와 개별 후보의 적합성을 구분한다.
	if (3 == argc && wstring_view(argv[1]) == L"--skinned-basis-candidate")
	{
		return Validate_Skinned_Basis_Candidate(filesystem::absolute(argv[2]).lexically_normal()) ? 0 : 1;
	}

	if (3 == argc && wstring_view(argv[1]) == L"--candidate")
	{
		const filesystem::path candidate = filesystem::absolute(argv[2]).lexically_normal();
		const bool valid = Validate_Artist_Candidate(candidate);
		cout << "WModel Artist candidate decoder gate: selfConsistentUnauthenticated=" << valid
			 << " externallyAuthenticated=0 product=false\n";
		return valid ? 0 : 1;
	}

	if (3 == argc && wstring_view(argv[1]) == L"--dump-candidate")
	{
		const filesystem::path candidate = filesystem::absolute(argv[2]).lexically_normal();

		return Dump_Artist_Candidate(candidate) ? 0 : 1;
	}

	// 판단 2. 레거시 묶음을 선택하면 파일 목록을 한꺼번에 검사한다. 예상 파일 수를 명시한 실행은 그 값도 파싱해 일부만 읽은 결과가 성공으로 남지 않도록 한다.
	if ((3 == argc || 5 == argc) && wstring_view(argv[1]) == L"--legacy-corpus")
	{
		uint32_t expectedFiles = 0u;

		// 판단 2-1. 파일 수를 지정한 형태에서는 옵션 이름과 개수를 같이 확인한다. 잘못된 명령 인자가 레거시 형식 검사 실패로 보고되지 않도록 먼저 걸러낸다.
		if (5 == argc)
		{
			if (wstring_view(argv[3]) != L"--expected-files")
			{
				return 2;
			}

			const wstring_view count(argv[4]);

			if (count.empty())
			{
				return 2;
			}

			for (const wchar_t digit : count)
			{
				if (digit < L'0' || digit > L'9')
				{
					return 2;
				}

				expectedFiles = expectedFiles * 10u + static_cast<uint32_t>(digit - L'0');

				if (expectedFiles > 4096u)
				{
					return 2;
				}
			}

			if (!expectedFiles)
			{
				return 2;
			}
		}

		const filesystem::path resourceRoot = filesystem::absolute(argv[2]).lexically_normal();

		return Sweep_Legacy_Resource_Corpus(resourceRoot, expectedFiles) ? 0 : 1;
	}

	// 판단 3. 독립 작성한 골든 데이터는 입력과 기대 자료의 절대 경로를 함께 넘긴다. 같은 writer로 기록하고 읽는 과정에만 의존하지 않고 실제 호환성을 검사한다.
	if (4 == argc && wstring_view(argv[1]) == L"--writer-independent-golden")
	{
		const bool valid = Validate_Writer_Independent_Golden(
			filesystem::absolute(argv[2]).lexically_normal(),
			filesystem::absolute(argv[3]).lexically_normal());

		cout << "WModel writer-independent immutable golden: bytes=" << kWriterIndependentGoldenByteCount << ' '
			 << "decodedSemantic=" << valid << " externallyAuthenticated=0 product=false\n";
		return valid ? 0 : 1;
	}

	if (2 != argc)
	{
		wcerr << L"usage: WModelGeometryContractHarness <suite-directory> "
				 L"| --candidate <wmodel> | --dump-candidate <wmodel> "
				 L"| --skinned-basis-candidate <wmodel> "
				 L"| --legacy-corpus <Resources> [--expected-files <1..4096>] "
				 L"| --writer-independent-golden <hex> <expected-json>\n";
		return 2;
	}

	const filesystem::path root = filesystem::absolute(argv[1]).lexically_normal();
	const bool validColor = Validate_Color_V11(root / L"valid_color.wmodel");
	const bool validNoColor = Validate_NoColor_V11(root / L"valid_no_color.wmodel");
	const bool validTangentBoundary = Validate_Tangent_W_Boundary(root / L"valid_tangent_w_boundary_in.wmodel");
	const bool legacyAbsent = Validate_Legacy_Metadata_Absent(root / L"legacy_v10.wmodel");
	const bool legacyStatic = Validate_Legacy_Static_Multisubmesh(root / L"legacy_static_multisubmesh_bounds.wmesh");
	const bool legacySkinned = Validate_Legacy_Skinned(root);
	const bool skinnedBasisV15 = Validate_Skinned_Basis_V15(root);
	const bool corruptBaselineIdentity = Validate_Corrupt_Baseline_Manifest(root);
	const bool corruptFixtureManifest = Validate_Corrupt_Fixture_Manifest(root);
	const bool corruptMutationIdentities = corruptBaselineIdentity && corruptFixtureManifest;
	CORRUPT_REJECTION_RESULT corruptSkeleton{};
	CORRUPT_REJECTION_RESULT corruptAnimation{};
	bool corruptModelBytesRejected = corruptMutationIdentities;
	bool corruptModelTransactional = corruptMutationIdentities;
	bool corruptModelErrorCategories = corruptMutationIdentities;

	// 판단 4. 손상 사례의 신원이 맞은 뒤 개별 손상 형식의 기대 실패를 확인한다. 엉뚱한 파일의 디코딩 실패를 의도한 손상 탐지로 인정하지 않는다.
	if (corruptMutationIdentities)
	{
		for (const CORRUPT_FIXTURE_EXPECTATION& expectation : kCorruptFixtureManifest)
		{
			if (CORRUPT_FIXTURE_KIND::SKELETON == expectation.kind)
			{
				corruptSkeleton = Reject_Corrupt_Dependency(root, expectation);
				continue;
			}

			if (CORRUPT_FIXTURE_KIND::ANIMATION == expectation.kind)
			{
				corruptAnimation = Reject_Corrupt_Dependency(root, expectation);
				continue;
			}

			const CORRUPT_REJECTION_RESULT result =
				Reject_Corrupt(root / expectation.fileName, expectation.expectedError);

			corruptModelBytesRejected = result.decodeRejected && corruptModelBytesRejected;
			corruptModelTransactional = result.transactionalRollback && corruptModelTransactional;
			corruptModelErrorCategories = result.errorCategoryMatched && corruptModelErrorCategories;

			if (!result.errorCategoryMatched)
			{
				cout << "WModel corrupt error category mismatch: " << filesystem::path(expectation.fileName).string()
					 << " expected=" << expectation.expectedError << " actual=" << result.error << '\n';
			}
		}
	}

	cout << "WModel geometry decoder contract: validColor=" << validColor << " validNoColor=" << validNoColor
		 << " validTangentBoundary=" << validTangentBoundary << " legacyMetadataAbsent=" << legacyAbsent
		 << " legacyStaticMultiBounds=" << legacyStatic << " legacySkinned=" << legacySkinned
		 << " skinnedBasisV15=" << skinnedBasisV15 << " corruptBaselineIdentity=" << corruptBaselineIdentity
		 << " corruptFixtureManifest=" << corruptFixtureManifest
		 << " corruptMutationIdentities=" << corruptMutationIdentities
		 << " corruptModelBytesRejected=" << corruptModelBytesRejected
		 << " corruptModelTransactional=" << corruptModelTransactional
		 << " corruptModelErrorCategories=" << corruptModelErrorCategories
		 << " corruptSkeletonBytesRejected=" << corruptSkeleton.decodeRejected
		 << " corruptSkeletonTransactional=" << corruptSkeleton.transactionalRollback
		 << " corruptSkeletonErrorCategory=" << corruptSkeleton.errorCategoryMatched
		 << " corruptAnimationBytesRejected=" << corruptAnimation.decodeRejected
		 << " corruptAnimationTransactional=" << corruptAnimation.transactionalRollback
		 << " corruptAnimationErrorCategory=" << corruptAnimation.errorCategoryMatched
		 << " selfConsistentUnauthenticated=true externallyAuthenticated=0 "
		 << "preScaleConsumed=false product=false\n";

	return validColor && validNoColor && validTangentBoundary && legacyAbsent && legacyStatic && legacySkinned &&
				   skinnedBasisV15 && corruptBaselineIdentity && corruptFixtureManifest && corruptMutationIdentities &&
				   corruptModelBytesRejected && corruptModelTransactional && corruptModelErrorCategories &&
				   corruptSkeleton.decodeRejected && corruptSkeleton.transactionalRollback &&
				   corruptSkeleton.errorCategoryMatched && corruptAnimation.decodeRejected &&
				   corruptAnimation.transactionalRollback && corruptAnimation.errorCategoryMatched
			   ? 0
			   : 1;
}
