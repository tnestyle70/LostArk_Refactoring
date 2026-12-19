#include "Loading_MapCatalog.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "SourceCharacterMaterialParameters.h"
#include "RuntimeAssetRoot.h"
#include "RuntimeDocument.h"
#include "ProjectDataRoot.h"
#include <bcrypt.h>
#include <cctype>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(Client)
constexpr const char* CATALOG_MAGIC = "LOSTARK_MAP_ASSET_CATALOG";
constexpr uint32_t LEGACY_CATALOG_VERSION = 1;
constexpr uint32_t METADATA_CATALOG_VERSION = 2;
constexpr uint32_t RENDER_PROFILE_CATALOG_VERSION = 3;
constexpr uint32_t OPACITY_SHAPING_CATALOG_VERSION = 4;
constexpr uint32_t MATERIAL_REFERENCE_CATALOG_VERSION = 5;
constexpr uint32_t CATALOG_VERSION = MATERIAL_REFERENCE_CATALOG_VERSION;
constexpr uint32_t MAX_ASSET_COUNT = 2048;
constexpr const char* SHARD_SET_MAGIC = "LOSTARK_MAP_SHARD_SET";
constexpr uint32_t SHARD_SET_VERSION = 1;
constexpr uint32_t MAX_SHARD_COUNT = 64;
constexpr uint32_t MAX_TOTAL_ASSET_COUNT = 32768;
constexpr uint32_t MAX_SHARD_PLACEMENT_COUNT = 65536;
constexpr size_t MAX_GROUP_ID_LENGTH = 64;
constexpr size_t MAX_GROUP_LABEL_LENGTH = 128;
constexpr size_t MAX_EVIDENCE_LENGTH = 512;
constexpr size_t MAX_SHARD_FILENAME_LENGTH = 260;
/* One landscape component spans 39.68 world units and its baked atlas
   maps to that footprint, so world height must advance the substituted
   texture axis at the same rate the authored UV advances across it. */
constexpr float LANDSCAPE_TRIPLANAR_HEIGHT_SCALE = 1.f / 39.68f;

/* Hash the loaded bytes once; editor binding hashes only a bounded stream.
   Comparing with a later published file would miss an in-memory runtime
   whose material document has since been replaced. */
class MAP_DOCUMENT_HASH final
{
public:
	// 대표 호출 위치 · HashDocumentFile
	// 유효한 해시 핸들과 ULONG 범위의 크기를 확인한 뒤 바이트 묶음을 BCrypt 해시에 추가한다.
	bool Add(const char* bytes, size_t size)
	{
		return m_Hash && size <= (numeric_limits<ULONG>::max)() &&
			   0 <= BCryptHashData(
						m_Hash,
						reinterpret_cast<PUCHAR>(const_cast<char*>(bytes)),
						static_cast<ULONG>(size),
						0u);
	}
	// 대표 호출 위치 · HashDocumentFile
	// 맵 카탈로그에서 누적한 해시를 고정 크기 digest 배열에 마감한다. 핸들이 없거나 Windows 해시 API가 실패하면 false다.
	bool Finish(array<unsigned char, 32>& digest)
	{
		return m_Hash && 0 <= BCryptFinishHash(m_Hash, digest.data(), static_cast<ULONG>(digest.size()), 0u);
	}

private:
	BCRYPT_ALG_HANDLE m_Algorithm = nullptr;
	BCRYPT_HASH_HANDLE m_Hash = nullptr;

public:
	// 맵 문서 식별에 사용할 SHA-256 알고리즘 공급자를 연 뒤 성공한 경우 해시 객체를 생성한다.
	MAP_DOCUMENT_HASH()
	{
		if (0 <= BCryptOpenAlgorithmProvider(&m_Algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u))
		{
			BCryptCreateHash(m_Algorithm, &m_Hash, nullptr, 0u, nullptr, 0u, 0u);
		}
	}
	// 객체의 수명이 끝날 때 m_Hash에 BCryptDestroyHash 적용, m_Algorithm에 BCryptCloseAlgorithmProvider 적용으로 획득한 자원을 정리한다.
	~MAP_DOCUMENT_HASH()
	{
		if (m_Hash)
		{
			BCryptDestroyHash(m_Hash);
		}

		if (m_Algorithm)
		{
			BCryptCloseAlgorithmProvider(m_Algorithm, 0u);
		}
	}
};

// 변환 전에 원본 바이트로 지문을 구해 큰 입력 버퍼를 먼저 해제한다.
static bool HashDocumentBytes(const string& bytes, array<unsigned char, 32>& digest)
{
	MAP_DOCUMENT_HASH hash;

	return hash.Add(bytes.data(), bytes.size()) && hash.Finish(digest);
}

// 호출 위치 · CMapAssetCatalog::Bind_RuntimeView
// path가 비어 있는 경우 true를 반환한다. hash.Add에 buffer.data()를 인자로 전달한다.
static bool HashDocumentFile(const std::filesystem::path& path, array<unsigned char, 32>& digest)
{
	digest = {};

	// 판단 1. path에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (path.empty())
	{
		return true;
	}

	error_code error;
	const auto size = std::filesystem::file_size(path, error);

	if (error || size > 128u * 1024u * 1024u)
	{
		return false;
	}

	const auto modified = std::filesystem::last_write_time(path, error);

	if (error)
	{
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		return false;
	}

	MAP_DOCUMENT_HASH hash;
	array<char, 64u * 1024u> buffer{};
	uintmax_t read = 0u;

	while (input)
	{
		input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));

		const auto count = input.gcount();

		if (count > 0 && !hash.Add(buffer.data(), static_cast<size_t>(count)))
		{
			return false;
		}

		read += static_cast<uintmax_t>(count);

		if (read > size)
		{
			return false;
		}
	}

	if (!input.eof() || input.bad() || read != size || std::filesystem::file_size(path, error) != size || error ||
		std::filesystem::last_write_time(path, error) != modified || error)
	{
		return false;
	}

	return hash.Finish(digest);
}

// Loading_MapCatalog.cpp의 CMapAssetCatalog::Load에서 evidence·groupId 필드에 값을 기록한다.
// Loading_MapCatalog.cpp의 CMapAssetCatalog::Load에서 defaultScale·evidence 값을 읽는다.
struct PARSED_MAP_ASSET_ROW
{
	string id;
	string label;
	string modelPath;
	string prototypeTag;
	float3_t defaultScale = float3_t(1.f, 1.f, 1.f);
	string anchor;
	string groupId;
	string groupLabel;
	string evidence;
	string renderMode = "Opaque";
	string cullMode = "Back";
	MAP_ASSET_RENDER_PROFILE renderProfile;
};

// Loading_MapCatalog.cpp의 IsInsideRoot에서 pathsInsideRoot 값을 읽는다.
struct MAP_PATH_VALIDATION_CACHE final
{
	std::filesystem::path resourceRoot;
	unordered_map<std::filesystem::path, std::filesystem::path> resolvedPaths;
	unordered_map<std::filesystem::path, unordered_set<std::filesystem::path>> pathsInsideRoot;
	unordered_set<std::filesystem::path> regularFiles;
};

static thread_local MAP_PATH_VALIDATION_CACHE* g_MapPathValidationCache = nullptr;

// 한 번의 맵 로드에서 조각과 재질이 같은 리소스 루트를 사용한다.
// 다른 스레드나 다음 로드는 각자 새 루트와 검증 캐시를 만든다.
class CMapPathValidationScope final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CMapPathValidationScope& operator=(const CMapPathValidationScope&) = delete;

private:
	MAP_PATH_VALIDATION_CACHE m_Cache;
	MAP_PATH_VALIDATION_CACHE* m_Previous;

public:
	// 바깥 범위에 경로 검증 캐시가 없을 때만 현재 범위의 캐시를 설치해 중첩 검사가 기존 캐시를 공유하도록 한다.
	CMapPathValidationScope() : m_Previous(g_MapPathValidationCache)
	{
		if (!m_Previous)
		{
			m_Cache.resourceRoot = CRuntimeAssetRoot::Get();
			g_MapPathValidationCache = &m_Cache;
		}
	}
	// 맵 경로 검증 범위를 벗어나면 진입 전 캐시 포인터로 복구한다.
	~CMapPathValidationScope()
	{
		g_MapPathValidationCache = m_Previous;
	}
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CMapPathValidationScope(const CMapPathValidationScope&) = delete;
};

// 대표 호출 위치 · CMapAssetCatalog::Load (relativePath에 entry.modelRelativePath 전달)
// relativePath를 키로 paths에서 대응 항목을 찾는다.
static std::filesystem::path Resolve_RuntimePath(const std::filesystem::path& relativePath)
{
	// 판단 1. g_MapPathValidationCache의 멤버 resolvedPaths에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!g_MapPathValidationCache)
	{
		return CRuntimeAssetRoot::Resolve(relativePath);
	}

	auto& paths = g_MapPathValidationCache->resolvedPaths;
	const auto found = paths.find(relativePath);

	// 판단 2. found가 paths의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (found != paths.end())
	{
		return found->second;
	}

	const auto resolved = CRuntimeAssetRoot::Resolve(relativePath);

	if (!resolved.empty())
	{
		paths.emplace(relativePath, resolved);
	}

	return resolved;
}

// 대표 호출 위치 · CMapAssetCatalog::Parse_MaterialOverrides (path에 material.staticShadowPath 전달)
// 경로 검증 캐시를 우선 조회하고 필요한 경우에만 실제 일반 파일인지 확인한다.
static bool_t Is_RegularFile(const std::filesystem::path& path, error_code& error)
{
	if (g_MapPathValidationCache && g_MapPathValidationCache->regularFiles.contains(path))
	{
		error.clear();
		return true;
	}

	const bool_t regular = std::filesystem::is_regular_file(path, error);

	if (regular && !error && g_MapPathValidationCache)
	{
		g_MapPathValidationCache->regularFiles.insert(path);
	}

	return regular;
}

// 대표 호출 위치 · CMapAssetCatalog::Load (candidate에 entry.resolvedModelPath 전달)
static bool_t IsInsideRoot(const std::filesystem::path& root, const std::filesystem::path& candidate)
{
	// 판단 1. 이미 계산한 루트 포함 여부를 검증 캐시에서 재사용하고 없으면 실제 경로 관계를 조사한다.
	if (g_MapPathValidationCache)
	{
		const auto found = g_MapPathValidationCache->pathsInsideRoot.find(root);

		if (found != g_MapPathValidationCache->pathsInsideRoot.end() && found->second.contains(candidate))
		{
			return true;
		}
	}

	error_code error;
	const std::filesystem::path relative = std::filesystem::relative(candidate, root, error);

	if (error || relative.empty() || relative.is_absolute())
	{
		return false;
	}

	const auto first = relative.begin();
	const bool_t inside = first != relative.end() && *first != L"..";

	if (inside && g_MapPathValidationCache)
	{
		g_MapPathValidationCache->pathsInsideRoot[root].insert(candidate);
	}

	return inside;
}

// 텍스처마다 실행 경로와 환경 변수를 다시 조회하지 않고 현재 로드의 루트 경계를 검사한다.
static bool_t Is_InsideResourceRoot(const std::filesystem::path& candidate)
{
	if (g_MapPathValidationCache)
	{
		return IsInsideRoot(g_MapPathValidationCache->resourceRoot, candidate);
	}

	return IsInsideRoot(CRuntimeAssetRoot::Get(), candidate);
}

// 호출 위치 · CMapAssetCatalog::Load (scale에 entry.defaultScale 전달)
// scale.x, scale.y, scale.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t Is_ValidScale(const float3_t& scale)
{
	return std::isfinite(scale.x) && std::isfinite(scale.y) && std::isfinite(scale.z) && scale.x > 0.f &&
		   scale.y > 0.f && scale.z > 0.f;
}

// 대표 호출 위치 · CMapAssetCatalog::Load
// groupId가 비어 있는 경우 또는 groupId.size() 값이 MAX_GROUP_ID_LENGTH 초과인 경우 false를 반환한다. groupId의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool_t Is_ValidGroupId(const string& groupId)
{
	if (groupId.empty() || groupId.size() > MAX_GROUP_ID_LENGTH)
	{
		return false;
	}

	return std::all_of(
		groupId.begin(),
		groupId.end(),
		[](const char value)
		{
			const unsigned char character = static_cast<unsigned char>(value);

			return 0 != std::isalnum(character) || value == '_' || value == '-' || value == '.';
		});
}

// 대표 호출 위치 · CMapAssetCatalog::Load (text에 entry.groupLabel 전달)
// text가 비어 있는 경우 또는 text.size() 값이 maximumLength 초과인 경우 false를 반환한다. text의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
static bool_t Is_ValidDisplayText(const string& text, const size_t maximumLength)
{
	if (text.empty() || text.size() > maximumLength)
	{
		return false;
	}

	return std::none_of(
		text.begin(),
		text.end(),
		[](const char value)
		{
			return 0 != std::iscntrl(static_cast<unsigned char>(value));
		});
}

// 호출 위치 · CMapAssetCatalog::Load (profile에 entry.renderProfile 전달)
// uvScale.x, uvScale.y, profile.opacity 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
static bool_t Is_ValidRenderProfile(const MAP_ASSET_RENDER_PROFILE& profile)
{
	const auto finite = [](const float value)
	{
		return std::isfinite(value);
	};

	return finite(profile.uvScale.x) && finite(profile.uvScale.y) && profile.uvScale.x > 0.f &&
		   profile.uvScale.y > 0.f && finite(profile.uvSpeed.x) && finite(profile.uvSpeed.y) &&
		   finite(profile.opacity) && profile.opacity >= 0.f && profile.opacity <= 1.f &&
		   finite(profile.opacityPower) && profile.opacityPower >= 0.01f && profile.opacityPower <= 64.f &&
		   finite(profile.emissiveIntensity) && profile.emissiveIntensity >= 0.f && finite(profile.specularIntensity) &&
		   profile.specularIntensity >= 0.f && finite(profile.specularPower) && profile.specularPower >= 1.f &&
		   finite(profile.triplanarHeightScale) && profile.triplanarHeightScale >= 0.f && finite(profile.colorTint.x) &&
		   finite(profile.colorTint.y) && finite(profile.colorTint.z) && finite(profile.colorTint.w) &&
		   profile.colorTint.x >= 0.f && profile.colorTint.y >= 0.f && profile.colorTint.z >= 0.f &&
		   profile.colorTint.w >= 0.f;
}

// 대표 호출 위치 · CMapAssetCatalog::Load
// 허용 길이 안의 단일 상대 파일명만 받는다. 절대·부모·디렉터리 경로를 거절하고 지정 확장자 조건을 검사한다.
static bool_t Is_SafeRelativeFilename(const string& value, const std::filesystem::path& requiredExtension)
{
	if (value.empty() || value.size() > MAX_SHARD_FILENAME_LENGTH || string::npos != value.find('/') ||
		string::npos != value.find('\\'))
	{
		return false;
	}

	const std::filesystem::path path(value);

	return !path.empty() && !path.is_absolute() && !path.has_root_path() && !path.has_parent_path() &&
		   path == path.filename() && path != std::filesystem::path(".") && path != std::filesystem::path("..") &&
		   path.extension() == requiredExtension;
}

// 대표 호출 위치 · CMapAssetCatalog::Bind_RuntimeView (lhs에 live->renderProfile 전달)
// renderMode, cullMode, opacity, opacityPower 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool_t EqualRenderProfile(const MAP_ASSET_RENDER_PROFILE& lhs, const MAP_ASSET_RENDER_PROFILE& rhs)
{
	return lhs.renderMode == rhs.renderMode && lhs.cullMode == rhs.cullMode && lhs.uvScale.x == rhs.uvScale.x &&
		   lhs.uvScale.y == rhs.uvScale.y && lhs.uvSpeed.x == rhs.uvSpeed.x && lhs.uvSpeed.y == rhs.uvSpeed.y &&
		   lhs.opacity == rhs.opacity && lhs.opacityPower == rhs.opacityPower &&
		   lhs.emissiveIntensity == rhs.emissiveIntensity && lhs.specularIntensity == rhs.specularIntensity &&
		   lhs.specularPower == rhs.specularPower && lhs.colorTint.x == rhs.colorTint.x &&
		   lhs.colorTint.y == rhs.colorTint.y && lhs.colorTint.z == rhs.colorTint.z &&
		   lhs.colorTint.w == rhs.colorTint.w;
}

// 호출 위치 · CMapAssetCatalog::Bind_RuntimeView (rhs에 live->second 전달)
// x, y, z, w 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool EqualWaterProfile(const MAP_ASSET_WATER_PROFILE& lhs, const MAP_ASSET_WATER_PROFILE& rhs)
{
	const auto equalVector = [](const float4_t& a, const float4_t& b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
	};

	return lhs.materialName == rhs.materialName && lhs.detailNormalTexture == rhs.detailNormalTexture &&
		   lhs.reflectionTexture == rhs.reflectionTexture && lhs.foamTexture == rhs.foamTexture &&
		   lhs.opacity == rhs.opacity && lhs.opacityPower == rhs.opacityPower &&
		   lhs.fresnelIntensity == rhs.fresnelIntensity && lhs.fresnelPower == rhs.fresnelPower &&
		   lhs.screenDistortionIntensity == rhs.screenDistortionIntensity &&
		   lhs.normalIntensity == rhs.normalIntensity && lhs.detailNormalIntensity == rhs.detailNormalIntensity &&
		   lhs.normalDistortionIntensity == rhs.normalDistortionIntensity &&
		   lhs.reflectionIntensity == rhs.reflectionIntensity && lhs.reflectionUv == rhs.reflectionUv &&
		   lhs.depthBias == rhs.depthBias && lhs.diffuseTiling == rhs.diffuseTiling &&
		   equalVector(lhs.diffuseColor, rhs.diffuseColor) && equalVector(lhs.reflectionColor, rhs.reflectionColor) &&
		   equalVector(lhs.normalTilingPanning, rhs.normalTilingPanning) &&
		   equalVector(lhs.detailNormalTilingPanning, rhs.detailNormalTilingPanning) &&
		   equalVector(lhs.reflectionTilingPanning, rhs.reflectionTilingPanning);
}

// 호출 위치 · CMapAssetCatalog::Load_AreaStaged
// id, label, groupId, groupLabel 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool_t EqualAssetEntry(const MAP_ASSET_ENTRY& lhs, const MAP_ASSET_ENTRY& rhs)
{
	return lhs.id == rhs.id && lhs.label == rhs.label && lhs.groupId == rhs.groupId &&
		   lhs.groupLabel == rhs.groupLabel && lhs.evidence == rhs.evidence &&
		   lhs.modelRelativePath == rhs.modelRelativePath && lhs.resolvedModelPath == rhs.resolvedModelPath &&
		   lhs.prototypeTag == rhs.prototypeTag && lhs.defaultScale.x == rhs.defaultScale.x &&
		   lhs.defaultScale.y == rhs.defaultScale.y && lhs.defaultScale.z == rhs.defaultScale.z &&
		   lhs.anchor == rhs.anchor && EqualRenderProfile(lhs.renderProfile, rhs.renderProfile);
}

// 기본 Area 선택 문서에서 선택 ID를 구하고 그 Area의 에셋 카탈로그를 로드한다.
bool_t CMapAssetCatalog::Load_Default()
{
	const std::filesystem::path selectionPath = Get_AreaSelectionPath();
	ifstream input(selectionPath, std::ios::binary);
	string magic;
	string selectedAreaId;
	uint32_t version = {};

	if (!input || !(input >> magic >> version >> std::quoted(selectedAreaId)) ||
		magic != "LOSTARK_MAP_AREA_SELECTION" || version != 1 || !Is_ValidGroupId(selectedAreaId))
	{
		m_Status = "Active map area selection is invalid: " + selectionPath.string();
		return false;
	}

	string trailing;

	if (input >> trailing)
	{
		m_Status = "Active map area selection has trailing data";
		return false;
	}

	return Load_Area(selectedAreaId);
}

// staged에 준비한 전체 상태를 마지막에 현재 객체로 이동해 반영한다.
bool_t CMapAssetCatalog::Load_Area(const string& areaId)
{
	CMapPathValidationScope pathValidation;
	CMapAssetCatalog staged;

	if (!staged.Load_AreaStaged(areaId) || !staged.Resolve_MaterialDocumentPath() || !staged.Load_MaterialOverrides())
	{
		m_Status = staged.Get_Status();
		return false;
	}

	*this = std::move(staged);

	return true;
}

bool_t CMapAssetCatalog::Load_Source(
	const std::filesystem::path& catalogPath,
	const std::filesystem::path& placementPath,
	const string& expectedAreaId,
	const std::filesystem::path& materialsPath)
{
	return Load_SourceInternal(catalogPath, placementPath, expectedAreaId, materialsPath, true);
}

bool_t CMapAssetCatalog::Load_SourceMetadata(
	const std::filesystem::path& catalogPath,
	const std::filesystem::path& placementPath,
	const string& expectedAreaId,
	const std::filesystem::path& materialsPath)
{
	return Load_SourceInternal(catalogPath, placementPath, expectedAreaId, materialsPath, false);
}

// m_Data->waterProfiles.size() 값이 runtime->waterProfiles.size()와 다른 경우 false를 반환한다. runtimeCatalog에서 asset.id에 대응하는 항목을 찾는다.
bool_t CMapAssetCatalog::Bind_RuntimeView(const CMapAssetCatalog& runtimeCatalog)
{
	const auto& runtime = runtimeCatalog.m_RuntimeData ? runtimeCatalog.m_RuntimeData : runtimeCatalog.m_Data;

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!Is_Ready() || !runtimeCatalog.Is_Ready() || m_AreaId != runtimeCatalog.m_AreaId || !runtime ||
		!runtime->materialPayloadReady || m_Data->entries.size() != runtime->entries.size())
	{
		m_Status = "Runtime/source catalog identity is not ready or differs";
		return false;
	}

	for (const auto& asset : m_Data->entries)
	{
		const auto* live = runtimeCatalog.Find(asset.id);

		// 판단 2. live의 멤버 second에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!live || live->prototypeTag.empty() ||
			live->resolvedModelPath.lexically_normal() != asset.resolvedModelPath.lexically_normal() ||
			live->defaultScale.x != asset.defaultScale.x || live->defaultScale.y != asset.defaultScale.y ||
			live->defaultScale.z != asset.defaultScale.z || live->anchor != asset.anchor ||
			!EqualRenderProfile(live->renderProfile, asset.renderProfile) ||
			live->renderProfile.triplanarHeightScale != asset.renderProfile.triplanarHeightScale)
		{
			m_Status = "Runtime/source model or render identity differs: " + asset.id;
			return false;
		}
	}

	array<unsigned char, 32> digest{};

	if (!HashDocumentFile(m_MaterialDocumentPath, digest) || digest != runtime->materialDigest)
	{
		m_Status = "Source materials differ from the loaded runtime; publish and re-enter before editing";
		return false;
	}

	// Water is already a small validated typed document. Its publisher may
	// reformat JSON, so compare consumed values rather than serialized bytes.
	if (m_Data->waterProfiles.size() != runtime->waterProfiles.size())
	{
		m_Status = "Source water identities differ from the loaded runtime";
		return false;
	}

	for (const auto& [id, water] : m_Data->waterProfiles)
	{
		const auto live = runtime->waterProfiles.find(id);

		if (live == runtime->waterProfiles.end() || !EqualWaterProfile(water, live->second))
		{
			m_Status = "Source water inputs differ from the loaded runtime: " + id;
			return false;
		}
	}

	// One immutable owner, no JSON DOM or material vectors copied by the editor.
	m_RuntimeData = runtime;

	return true;
}

// m_RuntimeData && m_RuntimeData == (runtimeCatalog.m_RuntimeData 조건을 만족하는 경우 runtimeCatalog.m_RuntimeData를 반환한다. 그 밖에는 runtimeCatalog.m_Data)를 반환한다.
bool_t CMapAssetCatalog::Is_RuntimeViewOf(const CMapAssetCatalog& runtimeCatalog) const
{
	return m_RuntimeData &&
		   m_RuntimeData == (runtimeCatalog.m_RuntimeData ? runtimeCatalog.m_RuntimeData : runtimeCatalog.m_Data);
}

// path 경로를 바이너리 스트림 input으로 열어 읽는다. row.anchor가 "Origin"인 분기에서는 entry.anchor에 MAP_ASSET_ANCHOR::ORIGIN를 기록한다.
bool_t CMapAssetCatalog::Load(const std::filesystem::path& path, const string& expectedAreaId)
{
	CMapPathValidationScope pathValidation;
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		m_Status = "Catalog missing: " + path.string();
		return false;
	}

	string magic;
	uint32_t version = {};
	uint32_t count = {};
	string stagedAreaId;

	if (!(input >> magic >> version >> std::quoted(stagedAreaId) >> count) || magic != CATALOG_MAGIC ||
		(version < LEGACY_CATALOG_VERSION || version > CATALOG_VERSION) || stagedAreaId.empty() ||
		(!expectedAreaId.empty() && stagedAreaId != expectedAreaId) || 0 == count || count > MAX_ASSET_COUNT)
	{
		m_Status = "Catalog header is invalid";
		return false;
	}

	string stagedMaterialFilename;

	if (version >= MATERIAL_REFERENCE_CATALOG_VERSION &&
		(!(input >> std::quoted(stagedMaterialFilename)) ||
		 !Is_SafeRelativeFilename(stagedMaterialFilename, L".json") ||
		 stagedMaterialFilename != stagedAreaId + ".mapmaterials.json"))
	{
		m_Status = "Catalog material document reference is invalid";
		return false;
	}

	vector<PARSED_MAP_ASSET_ROW> parsedRows;
	parsedRows.reserve(count);

	for (uint32_t index = 0; index < count; ++index)
	{
		PARSED_MAP_ASSET_ROW row{};

		if (!(input >> std::quoted(row.id) >> std::quoted(row.label) >> std::quoted(row.modelPath) >>
			  std::quoted(row.prototypeTag) >> row.defaultScale.x >> row.defaultScale.y >> row.defaultScale.z >>
			  row.anchor))
		{
			m_Status = "Catalog row is truncated at index " + std::to_string(index);
			return false;
		}

		if (version >= METADATA_CATALOG_VERSION)
		{
			if (!(input >> std::quoted(row.groupId) >> std::quoted(row.groupLabel) >> std::quoted(row.evidence)))
			{
				m_Status = "Catalog metadata is truncated at index " + std::to_string(index);
				return false;
			}
		}
		else
		{
			row.groupId = "legacy";
			row.groupLabel = "Legacy Catalog";
			row.evidence = "catalog-v1";
		}

		if (version >= RENDER_PROFILE_CATALOG_VERSION)
		{
			if (!(input >> row.renderMode >> row.cullMode >> row.renderProfile.uvScale.x >>
				  row.renderProfile.uvScale.y >> row.renderProfile.uvSpeed.x >> row.renderProfile.uvSpeed.y >>
				  row.renderProfile.opacity >> row.renderProfile.emissiveIntensity >>
				  row.renderProfile.specularIntensity >> row.renderProfile.specularPower >>
				  row.renderProfile.colorTint.x >> row.renderProfile.colorTint.y >> row.renderProfile.colorTint.z >>
				  row.renderProfile.colorTint.w))
			{
				m_Status = "Catalog render profile is truncated at index " + std::to_string(index);
				return false;
			}

			if (version >= OPACITY_SHAPING_CATALOG_VERSION && !(input >> row.renderProfile.opacityPower))
			{
				m_Status = "Catalog opacity shaping is truncated at index " + std::to_string(index);
				return false;
			}
		}

		parsedRows.push_back(std::move(row));
	}

	string trailing;

	if (input >> trailing)
	{
		m_Status = "Catalog contains unexpected trailing data";
		return false;
	}

	const std::filesystem::path assetRoot = CRuntimeAssetRoot::Get();

	if (assetRoot.empty() || !std::filesystem::exists(assetRoot))
	{
		m_Status = "LostArk runtime asset root is missing";
		return false;
	}

	unordered_set<string> ids;
	unordered_set<wstring> prototypeTags;
	vector<MAP_ASSET_ENTRY> stagedEntries;
	stagedEntries.reserve(count);

	for (uint32_t index = 0; index < count; ++index)
	{
		const PARSED_MAP_ASSET_ROW& row = parsedRows[index];
		MAP_ASSET_ENTRY entry{};
		entry.id = row.id;
		entry.label = row.label;
		entry.groupId = row.groupId;
		entry.groupLabel = row.groupLabel;
		entry.evidence = row.evidence;
		entry.defaultScale = row.defaultScale;
		entry.renderProfile = row.renderProfile;
		entry.modelRelativePath = std::filesystem::path(row.modelPath).lexically_normal();
		entry.resolvedModelPath = Resolve_RuntimePath(entry.modelRelativePath);
		entry.prototypeTag.assign(row.prototypeTag.begin(), row.prototypeTag.end());

		if (row.anchor == "Origin")
		{
			entry.anchor = MAP_ASSET_ANCHOR::ORIGIN;
		}
		else if (row.anchor == "BottomCenter")
		{
			entry.anchor = MAP_ASSET_ANCHOR::BOTTOM_CENTER;
		}
		else
		{
			m_Status = "Unknown placement anchor for " + entry.id;
			return false;
		}

		if (row.renderMode == "Opaque")
		{
			entry.renderProfile.renderMode = MAP_ASSET_RENDER_MODE::DEFERRED;
		}
		else if (row.renderMode == "Alpha")
		{
			entry.renderProfile.renderMode = MAP_ASSET_RENDER_MODE::TRANSLUCENT;
		}
		else if (row.renderMode == "Sky")
		{
			entry.renderProfile.renderMode = MAP_ASSET_RENDER_MODE::BACKGROUND;
		}
		else if (row.renderMode == "Additive")
		{
			entry.renderProfile.renderMode = MAP_ASSET_RENDER_MODE::ADDITIVE;
		}
		else if (row.renderMode == "Water")
		{
			entry.renderProfile.renderMode = MAP_ASSET_RENDER_MODE::WATER;
		}
		else
		{
			m_Status = "Unknown render mode for " + entry.id;
			return false;
		}

		if (row.cullMode == "Back")
		{
			entry.renderProfile.cullMode = MAP_ASSET_CULL_MODE::CULL_BACK;
		}
		else if (row.cullMode == "Front")
		{
			entry.renderProfile.cullMode = MAP_ASSET_CULL_MODE::CULL_FRONT;
		}
		else if (row.cullMode == "None")
		{
			entry.renderProfile.cullMode = MAP_ASSET_CULL_MODE::TWO_SIDED;
		}
		else
		{
			m_Status = "Unknown cull mode for " + entry.id;
			return false;
		}

		/* The landscape group is the only catalog kind whose mesh is a
		   heightfield with authored top-down UV, so it is also the only one
		   whose cliff faces need the substituted height axis. */
		if ("landscape" == entry.groupId)
		{
			entry.renderProfile.triplanarHeightScale = LANDSCAPE_TRIPLANAR_HEIGHT_SCALE;
		}

		// 판단 1. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 판단 1-1. 카탈로그 항목의 표시 이름·그룹·근거와 ID/원형 태그의 고유성을 확인한다.
		// 모델 경로가 허용 루트 안의 실제 파일일 때만 그 항목을 수용한다.
		if (entry.id.empty() || entry.label.empty() || entry.prototypeTag.empty() || !Is_ValidGroupId(entry.groupId) ||
			!Is_ValidDisplayText(entry.groupLabel, MAX_GROUP_LABEL_LENGTH) ||
			!Is_ValidDisplayText(entry.evidence, MAX_EVIDENCE_LENGTH) || entry.modelRelativePath.is_absolute() ||
			entry.modelRelativePath.extension() != L".wmodel" || !Is_ValidScale(entry.defaultScale) ||
			!Is_ValidRenderProfile(entry.renderProfile) || !ids.insert(entry.id).second ||
			!prototypeTags.insert(entry.prototypeTag).second || !IsInsideRoot(assetRoot, entry.resolvedModelPath) ||
			!std::filesystem::exists(entry.resolvedModelPath))
		{
			m_Status = "Catalog validation failed for " + entry.id;
			return false;
		}

		stagedEntries.push_back(std::move(entry));
	}

	unordered_map<string, size_t> stagedLookup;
	stagedLookup.reserve(stagedEntries.size());

	for (size_t index = 0; index < stagedEntries.size(); ++index)
	{
		stagedLookup.emplace(stagedEntries[index].id, index);
	}

	m_Data = std::make_shared<CATALOG_DATA>();
	m_RuntimeData.reset();
	m_Data->entries = std::move(stagedEntries);
	m_Data->entryLookup = std::move(stagedLookup);
	m_Shards.clear();
	m_MaterialDocumentFilename = std::move(stagedMaterialFilename);
	m_AreaId = std::move(stagedAreaId);
	m_CatalogPath = path;
	m_PlacementPath = path.parent_path() / (std::filesystem::path(m_AreaId).wstring() + L".mapplacements");
	m_bSharded = false;
	m_bReady = true;
	m_Status = "Catalog ready (v" + std::to_string(version) + "): " + std::to_string(m_Data->entries.size());

	return true;
}

// m_RuntimeData에 보관한 참조를 해제한다. runtimeCatalog에서 asset.id에 대응하는 항목을 찾는다.
bool_t CMapAssetCatalog::Bind_RuntimePrototypes(const CMapAssetCatalog& runtimeCatalog)
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!Is_Ready() || !runtimeCatalog.Is_Ready() || m_AreaId != runtimeCatalog.m_AreaId)
	{
		m_Status = "Runtime prototype binding requires the same ready Area";
		return false;
	}

	// Validate every identity before changing any tag. Never strip a prefix and guess.
	for (const auto& asset : m_Data->entries)
	{
		const auto* live = runtimeCatalog.Find(asset.id);

		if (!live || live->prototypeTag.empty() ||
			live->resolvedModelPath.lexically_normal() != asset.resolvedModelPath.lexically_normal())
		{
			m_Status = "Runtime/source model identity differs: " + asset.id;
			return false;
		}
	}

	if (m_Data.use_count() != 1)
	{
		m_Data = std::make_shared<CATALOG_DATA>(*m_Data);
	}

	m_RuntimeData.reset();

	for (auto& asset : m_Data->entries)
	{
		asset.prototypeTag = runtimeCatalog.Find(asset.id)->prototypeTag;
	}

	return true;
}

// 직접 호출 · CMapPlacementDocument::Read(Loading_MapPlacement.cpp)
// sourcePlacementId를 키로 data->placementLighting에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const MAP_PLACEMENT_LIGHTING* CMapAssetCatalog::Find_PlacementLighting(const string& sourcePlacementId) const
{
	const auto& data = m_RuntimeData ? m_RuntimeData : m_Data;
	const auto found = data->placementLighting.find(sourcePlacementId);

	return found == data->placementLighting.end() ? nullptr : &found->second;
}

// 직접 호출 · CMapPlacementDocument::Read(Loading_MapPlacement.cpp)
// sourcePlacementId를 키로 data->placementWind에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const MAP_PLACEMENT_WIND* CMapAssetCatalog::Find_PlacementWind(const string& sourcePlacementId) const
{
	const auto& data = m_RuntimeData ? m_RuntimeData : m_Data;
	const auto found = data->placementWind.find(sourcePlacementId);

	return found == data->placementWind.end() ? nullptr : &found->second;
}

// 호출 위치 · CMapAssetCatalog::Parse_MaterialOverrides
// assetId를 키로 m_Data->entryLookup에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const MAP_ASSET_ENTRY* CMapAssetCatalog::Find(const string& assetId) const
{
	const auto source = m_Data->entryLookup.find(assetId);

	// 판단 1. m_Data->entryLookup의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 nullptr를 반환한다.
	if (source == m_Data->entryLookup.end())
	{
		return nullptr;
	}

	const auto& data = m_RuntimeData ? m_RuntimeData : m_Data;
	const auto iter = data->entryLookup.find(assetId);

	return iter == data->entryLookup.end() || iter->second >= data->entries.size() ? nullptr
																				   : &data->entries[iter->second];
}

// 직접 호출 · CLevel_Development::Initialize(Level_Development.cpp)
// assetId를 키로 data->waterProfiles에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const MAP_ASSET_WATER_PROFILE* CMapAssetCatalog::Find_Water(const string& assetId) const
{
	const auto& data = m_RuntimeData ? m_RuntimeData : m_Data;
	const auto iter = data->waterProfiles.find(assetId);

	return iter == data->waterProfiles.end() ? nullptr : &iter->second;
}

// row의 "assetId", "bakedLighting" 필드를 읽는다. 해석된 값은 out에 기록한다.
bool_t CMapAssetCatalog::Parse_ModelSurface(
	const DATA_JSON_VALUE& row, Engine::MODEL_MATERIAL_OVERRIDE& out, string& status)
{
	const auto* asset = row.Find("assetId");

	if (!row.Is_Object() || !asset || !asset->Is_String() || asset->Get_String().empty() || row.Find("bakedLighting"))
	{
		status = "Actor surface requires a model identity and cannot own placement lighting.";
		return false;
	}

	CMapAssetCatalog staged;
	staged.m_AreaId = "actor.materials";
	MAP_ASSET_ENTRY entry{};
	entry.id = asset->Get_String();
	staged.m_Data->entryLookup.emplace(entry.id, 0u);
	staged.m_Data->entries.push_back(std::move(entry));

	const auto document = DATA_JSON_VALUE::Object(
		{{"schema", DATA_JSON_VALUE::String("lostark.map-materials")},
		 {"formatVersion", DATA_JSON_VALUE::Number(2.0)},
		 {"areaId", DATA_JSON_VALUE::String(staged.m_AreaId)},
		 {"materials", DATA_JSON_VALUE::Array({row})}});

	// 판단 1. 지도 표면 한 행을 임시 문서에서 기존 재질 reader로 읽는다. 허용된 렌더 모드인지까지 확인한 뒤에만 해당 모델의 표면으로 채택한다.
	if (!staged.Parse_MaterialOverrides(document) || staged.m_Data->entries[0].materialOverrides.size() != 1u)
	{
		status = staged.Get_Status();
		return false;
	}

	const auto& material = staged.m_Data->entries[0].materialOverrides.front();

	if ((material.surface.renderMode != Engine::MODEL_SURFACE_RENDER_MODE::DEFERRED &&
		 material.surface.renderMode != Engine::MODEL_SURFACE_RENDER_MODE::INHERIT) ||
		(material.surface.cullMode != Engine::MODEL_SURFACE_CULL_MODE::CULL_BACK &&
		 material.surface.cullMode != Engine::MODEL_SURFACE_CULL_MODE::INHERIT))
	{
		status = "Actor static surfaces currently require a deferred render mode.";
		return false;
	}

	out = material;
	status.clear();

	return true;
}

// std::filesystem::exists(adjacentRoot) 조건이 맞는 경우 adjacentRoot.lexically_normal()를 반환한다.
std::filesystem::path CMapAssetCatalog::Get_MapDataRoot()
{
	wchar_t modulePath[32768]{};
	const DWORD length = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(std::size(modulePath)));

	if (0 == length || length >= std::size(modulePath))
	{
		return {};
	}

	const std::filesystem::path moduleDirectory = std::filesystem::path(modulePath).parent_path();
	const std::filesystem::path adjacentRoot = moduleDirectory / L"DataFiles" / L"Map";

	// 판단 1. 실행 파일 옆 설치 데이터부터 확인하고 상위 폴더 개발 배치도 검사한다. 둘 다 아직 없으면 호출자가 사용할 설치 기준 경로를 돌려준다.
	if (std::filesystem::exists(adjacentRoot))
	{
		return adjacentRoot.lexically_normal();
	}

	const std::filesystem::path parentRoot = moduleDirectory.parent_path() / L"DataFiles" / L"Map";

	if (std::filesystem::exists(parentRoot))
	{
		return parentRoot.lexically_normal();
	}

	return adjacentRoot.lexically_normal();
}

std::filesystem::path CMapAssetCatalog::Get_MapAuthoringRoot()
{
	return CProjectDataRoot::Resolve(L"Maps");
}

// 유효한 Area ID에서 저작용 mapplacements 경로를 구성한다. ID 규칙을 어기면 빈 경로를 반환한다.
std::filesystem::path CMapAssetCatalog::Get_AuthoringPlacementPath(const string& areaId)
{
	if (!Is_ValidGroupId(areaId))
	{
		return {};
	}

	const std::filesystem::path areaPath(areaId);

	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Maps/Authoring") / areaPath / (areaPath.wstring() + L".mapplacements"));
}

// Get_MapAuthoringRoot() / L"Editor" / L"ACTIVE.maparea" 경로를 조합해 호출 측이 사용할 파일 위치를 반환한다.
std::filesystem::path CMapAssetCatalog::Get_AreaSelectionPath()
{
	return Get_MapAuthoringRoot() / L"Editor" / L"ACTIVE.maparea";
}

// 호출 위치 · CMapAssetCatalog::Load_Source
// staged에 준비한 전체 상태를 마지막에 현재 객체로 이동해 반영한다.
bool_t CMapAssetCatalog::Load_SourceInternal(
	const std::filesystem::path& catalogPath,
	const std::filesystem::path& placementPath,
	const string& expectedAreaId,
	const std::filesystem::path& materialsPath,
	const bool_t loadMaterials)
{
	CMapPathValidationScope pathValidation;
	const std::filesystem::path normalizedCatalog = catalogPath.lexically_normal();
	const std::filesystem::path normalizedPlacements = placementPath.lexically_normal();

	if (normalizedCatalog.empty() || normalizedCatalog.is_relative() || normalizedPlacements.empty() ||
		normalizedPlacements.is_relative() ||
		(normalizedCatalog.extension() != L".mapassets" && normalizedCatalog.extension() != L".mapset") ||
		normalizedPlacements.extension() != L".mapplacements")
	{
		m_Status = "Authoring source paths are invalid";
		return false;
	}

	CMapAssetCatalog staged;
	staged.m_SourceCatalogOverride = normalizedCatalog;
	staged.m_SourcePlacementOverride = normalizedPlacements;
	staged.m_SourceMaterialOverride = materialsPath.lexically_normal();

	// 판단 1. wstring도 expectedAreaId를 사용하므로 먼저 Load_AreaStaged의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!staged.Load_AreaStaged(expectedAreaId) || !staged.Resolve_MaterialDocumentPath() ||
		(loadMaterials && !staged.Load_MaterialOverrides()))
	{
		m_Status = staged.Get_Status();
		return false;
	}

	const wstring authoringNamespace = L"MapEditorArea:" + wstring(expectedAreaId.begin(), expectedAreaId.end()) + L":";

	for (MAP_ASSET_ENTRY& entry : staged.m_Data->entries)
	{
		entry.prototypeTag = authoringNamespace + entry.prototypeTag;
	}

	*this = std::move(staged);

	return true;
}

// shardSetPath 경로를 바이너리 스트림 shardInput으로 열어 읽는다.
bool_t CMapAssetCatalog::Load_AreaStaged(const string& areaId)
{
	CMapPathValidationScope pathValidation;

	if (!Is_ValidGroupId(areaId))
	{
		m_Status = "Map area ID is invalid: " + areaId;
		return false;
	}

	const string selectedAreaId = areaId;

	const bool_t hasSourceOverride = !m_SourceCatalogOverride.empty();
	const std::filesystem::path mapRoot = hasSourceOverride ? m_SourceCatalogOverride.parent_path() : Get_MapDataRoot();
	const std::filesystem::path shardSetPath =
		hasSourceOverride && m_SourceCatalogOverride.extension() == L".mapset"
			? m_SourceCatalogOverride
			: mapRoot / (std::filesystem::path(selectedAreaId).wstring() + L".mapset");
	error_code shardSetError;
	const bool_t hasShardSet = hasSourceOverride ? m_SourceCatalogOverride.extension() == L".mapset"
												 : std::filesystem::exists(shardSetPath, shardSetError);

	if (shardSetError)
	{
		m_Status = "Could not inspect map shard set: " + shardSetPath.string();
		return false;
	}

	if (hasShardSet)
	{
		ifstream shardInput(shardSetPath, std::ios::binary);
		string shardMagic;
		string shardSceneId;
		uint32_t shardVersion = {};
		uint32_t shardCount = {};

		if (!shardInput || !(shardInput >> shardMagic >> shardVersion >> std::quoted(shardSceneId) >> shardCount) ||
			shardMagic != SHARD_SET_MAGIC || shardVersion != SHARD_SET_VERSION || shardSceneId != selectedAreaId ||
			0 == shardCount || shardCount > MAX_SHARD_COUNT)
		{
			m_Status = "Map shard set header is invalid: " + shardSetPath.string();
			return false;
		}

		vector<MAP_ASSET_SHARD> stagedShards;
		stagedShards.reserve(shardCount);
		unordered_set<string> shardIds;
		unordered_set<string> catalogFilenames;
		unordered_set<string> placementFilenames;
		uint32_t declaredAssetTotal = {};

		for (uint32_t index = 0; index < shardCount; ++index)
		{
			string shardId;
			string catalogFilename;
			string placementFilename;
			MAP_ASSET_SHARD shard{};

			if (!(shardInput >> std::quoted(shardId) >> std::quoted(catalogFilename) >>
				  std::quoted(placementFilename) >> shard.assetCount >> shard.placementCount))
			{
				m_Status = "Map shard row is truncated at index " + std::to_string(index);
				return false;
			}

			// 판단 1. shardIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			// 판단 1-1. 샤드 이름과 카탈로그·배치 파일은 안전한 상대 경로여야 한다.
			// 자산/배치 개수 제한과 ID·파일 이름의 중복까지 확인해 다른 샤드 문서를 덮지 않는다.
			if (!Is_ValidGroupId(shardId) ||
				!Is_SafeRelativeFilename(catalogFilename, std::filesystem::path(L".mapassets")) ||
				!Is_SafeRelativeFilename(placementFilename, std::filesystem::path(L".mapplacements")) ||
				0 == shard.assetCount || shard.assetCount > MAX_ASSET_COUNT ||
				shard.placementCount > MAX_SHARD_PLACEMENT_COUNT || !shardIds.insert(shardId).second ||
				!catalogFilenames.insert(catalogFilename).second ||
				!placementFilenames.insert(placementFilename).second)
			{
				m_Status = "Map shard row is invalid at index " + std::to_string(index);
				return false;
			}

			if (declaredAssetTotal > MAX_TOTAL_ASSET_COUNT - shard.assetCount)
			{
				m_Status = "Map shard set exceeds the total asset limit";
				return false;
			}

			declaredAssetTotal += shard.assetCount;

			shard.shardId = std::move(shardId);
			shard.catalogPath = (mapRoot / catalogFilename).lexically_normal();
			shard.placementPath = (mapRoot / placementFilename).lexically_normal();

			if (!IsInsideRoot(mapRoot, shard.catalogPath) || !IsInsideRoot(mapRoot, shard.placementPath))
			{
				m_Status = "Map shard path escapes the map data root at index " + std::to_string(index);
				return false;
			}

			stagedShards.push_back(std::move(shard));
		}

		string shardTrailing;

		if (shardInput >> shardTrailing)
		{
			m_Status = "Map shard set contains unexpected trailing data";
			return false;
		}

		string stagedMaterialFilename;
		bool_t hasMaterialDeclaration = false;
		vector<MAP_ASSET_ENTRY> stagedEntries;
		unordered_map<string, size_t> stagedLookup;
		unordered_map<wstring, string> prototypeOwners;
		stagedEntries.reserve(declaredAssetTotal);
		stagedLookup.reserve(declaredAssetTotal);
		prototypeOwners.reserve(declaredAssetTotal);

		// 판단 2. stagedEntries에 넣을 값은 stagedShards의 각 항목에서 가져온다.
		for (const MAP_ASSET_SHARD& shard : stagedShards)
		{
			CMapAssetCatalog child;

			if (!child.Load(shard.catalogPath, selectedAreaId))
			{
				m_Status = "Map shard " + shard.shardId + " failed: " + child.Get_Status();
				return false;
			}

			if (!hasMaterialDeclaration)
			{
				stagedMaterialFilename = child.m_MaterialDocumentFilename;
				hasMaterialDeclaration = true;
			}
			else if (stagedMaterialFilename != child.m_MaterialDocumentFilename)
			{
				m_Status = "Map shards disagree on their required material document: " + shard.shardId;
				return false;
			}

			if (child.Get_Entries().size() != shard.assetCount)
			{
				m_Status = "Map shard asset count mismatch: " + shard.shardId;
				return false;
			}

			// 판단 2-1. stagedEntries에 넣을 값은 child.Get_Entries()의 각 항목에서 가져온다.
			for (const MAP_ASSET_ENTRY& entry : child.Get_Entries())
			{
				const auto existing = stagedLookup.find(entry.id);

				// 판단 2-1-1. existing가 stagedLookup의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
				if (existing != stagedLookup.end())
				{
					if (!EqualAssetEntry(stagedEntries[existing->second], entry))
					{
						m_Status = "Conflicting duplicate asset definition: " + entry.id;
						return false;
					}

					continue;
				}

				const auto prototype = prototypeOwners.find(entry.prototypeTag);

				if (prototype != prototypeOwners.end())
				{
					m_Status = "Prototype tag collision between " + prototype->second + " and " + entry.id;
					return false;
				}

				if (stagedEntries.size() >= MAX_TOTAL_ASSET_COUNT)
				{
					m_Status = "Map shard set exceeds the total asset limit";
					return false;
				}

				prototypeOwners.emplace(entry.prototypeTag, entry.id);
				stagedLookup.emplace(entry.id, stagedEntries.size());
				stagedEntries.push_back(entry);
			}
		}

		m_Data->entries = std::move(stagedEntries);
		m_Data->entryLookup = std::move(stagedLookup);
		m_Shards = std::move(stagedShards);
		m_MaterialDocumentFilename = std::move(stagedMaterialFilename);
		m_AreaId = std::move(selectedAreaId);
		m_CatalogPath = shardSetPath;
		m_PlacementPath = hasSourceOverride ? m_SourcePlacementOverride : std::filesystem::path{};
		m_bSharded = true;
		m_bReady = true;

		// 판단 3. Load_WaterPresentation도 m_AreaId를 사용하므로 먼저 Load_WaterPresentation의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!Load_WaterPresentation(m_AreaId))
		{
			m_bReady = false;
			return false;
		}

		m_Status = "Shard set ready: " + std::to_string(m_Shards.size()) + " shards / " +
				   std::to_string(m_Data->entries.size()) + " assets";
		return true;
	}

	const std::filesystem::path catalogPath =
		hasSourceOverride ? m_SourceCatalogOverride
						  : mapRoot / (std::filesystem::path(selectedAreaId).wstring() + L".mapassets");

	if (!Load(catalogPath, selectedAreaId))
	{
		return false;
	}

	m_CatalogPath = catalogPath;
	m_PlacementPath = hasSourceOverride
						  ? m_SourcePlacementOverride
						  : mapRoot / (std::filesystem::path(selectedAreaId).wstring() + L".mapplacements");

	if (!Load_WaterPresentation(m_AreaId))
	{
		m_bReady = false;
		return false;
	}

	return true;
}

bool_t CMapAssetCatalog::Resolve_MaterialDocumentPath()
{
	m_MaterialDocumentPath.clear();

	// 판단 1. 카탈로그는 원문 파일명을 기록한다. 제품은 게시된 바이너리만, 저작 도구는 지정된 원문만 검사한다.
	if (!m_SourceCatalogOverride.empty())
	{
		const std::filesystem::path expected =
			(Get_MapAuthoringRoot() / L"Authoring" / m_AreaId / (m_AreaId + ".mapmaterials.json")).lexically_normal();

		if (m_SourceMaterialOverride.empty())
		{
			error_code error;

			if (!m_MaterialDocumentFilename.empty() || std::filesystem::exists(expected, error) || error)
			{
				m_Status = "Map material authoring source has no explicit declaration: " + expected.string();
				return false;
			}

			return true;
		}

		if (m_SourceMaterialOverride.is_relative() || m_SourceMaterialOverride != expected)
		{
			m_Status = "Map material authoring path is not canonical: " + m_SourceMaterialOverride.string();
			return false;
		}

		m_MaterialDocumentPath = m_SourceMaterialOverride;
	}
	else if (!m_MaterialDocumentFilename.empty())
	{
		m_MaterialDocumentPath = m_CatalogPath.parent_path() / m_MaterialDocumentFilename;
		m_MaterialDocumentPath += L".lbin";
	}

	if (m_MaterialDocumentPath.empty())
	{
		return true;
	}

	error_code error;

	if (!Is_RegularFile(m_MaterialDocumentPath, error) || error)
	{
		m_Status = m_SourceCatalogOverride.empty() ? "Published map material binary is missing: "
												   : "Map material authoring document is missing: ";
		m_Status += m_MaterialDocumentPath.string();
		return false;
	}

	return true;
}

// 모든 행이 검증된 뒤에만 재질과 원문 지문을 확정한다. 제품에서 손상된 게시본을 원문으로 대체하지 않는다.
bool_t CMapAssetCatalog::Load_MaterialOverrides()
{
	if (m_MaterialDocumentPath.empty())
	{
		m_Data->materialPayloadReady = true;
		return true;
	}

	// 베른처럼 조명과 바람을 포함하는 재질 문서에만 큰 입력 한도를 적용한다.
	DATA_JSON_PARSE_LIMITS materialLimits;
	materialLimits.iMaximumBytes = 128u * 1024u * 1024u;
	materialLimits.iMaximumValues = 8'000'000u;

	array<unsigned char, 32> digest{};
	DATA_JSON_VALUE root;
	CRuntimeDocument document;
	const bool loadBinary = m_SourceCatalogOverride.empty();

	if (loadBinary)
	{
		if (!document.Open_Map(m_MaterialDocumentPath, materialLimits, root, digest))
		{
			m_Status = "Invalid map material binary (LADOC001 header, size, SHA-256 or data): " +
					   m_MaterialDocumentPath.string();
			return false;
		}
	}
	else
	{
		ifstream input(m_MaterialDocumentPath, std::ios::binary | std::ios::ate);
		const std::streamoff byteCount = input.tellg();

		if (byteCount <= 0 || static_cast<uint64_t>(byteCount) > materialLimits.iMaximumBytes)
		{
			m_Status = "Map material document is missing, empty or too large";
			return false;
		}

		string text(static_cast<size_t>(byteCount), '\0');
		input.seekg(0);

		if (!input.read(text.data(), static_cast<std::streamsize>(byteCount)) ||
			input.peek() != std::char_traits<char>::eof() || input.bad())
		{
			m_Status = "Map material document read failed or size changed";
			return false;
		}

		if (!HashDocumentBytes(text, digest))
		{
			m_Status = "Could not fingerprint the loaded map material document";
			return false;
		}

		string error;

		// 판단 1. Parse_MaterialOverrides도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CDataJson::Parse(text, root, error, materialLimits) || !root.Is_Object())
		{
			m_Status = "Map material document parse failed: " + error;
			return false;
		}
	}

	// 판단 2. 바이너리는 한 행씩 복원하고 저작 원문은 이미 읽은 배열을 같은 재질 검사기에 전달한다.
	if (!Parse_MaterialOverrides(root, loadBinary ? &document : nullptr))
	{
		if (loadBinary)
		{
			m_Status = "Invalid map material binary rows: " + m_MaterialDocumentPath.string() + " / " + m_Status;
		}

		return false;
	}

	m_Data->materialDigest = digest;
	m_Data->materialPayloadReady = true;

	return true;
}

// 고정 필드는 매 행마다 해시 테이블을 만들지 않고 키 수와 필수 키를 대조한다.
static bool_t Has_ExactFields(const DATA_JSON_VALUE& value, initializer_list<string_view> fields)
{
	if (!value.Is_Object() || value.Get_Object().size() != fields.size())
	{
		return false;
	}

	// 판단 1. fields의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto field : fields)
	{
		if (!value.Find(field))
		{
			return false;
		}
	}

	return true;
}

static bool_t Has_ExactFields(const DATA_JSON_VALUE& value, const unordered_set<string>& fields)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Object() || value.Get_Object().size() != fields.size())
	{
		return false;
	}

	// 판단 2. value.Get_Object()의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& field : value.Get_Object())
	{
		if (!fields.contains(field.first))
		{
			return false;
		}
	}

	return true;
}

// 공통 속성의 값은 재질 루프에서 따로 검사한다. 원본에서 키를 지우지 않고 계열별 필수 키를 센다.
static bool_t Has_MaterialFields(
	const DATA_JSON_VALUE& row, const unordered_set<string>& required, initializer_list<string_view> optional = {})
{
	size_t requiredCount = 0;

	// 판단 1. 순회 중 조건을 만족한 항목은 false로 반환한다. 항목을 찾지 못했을 때 호출자가 받는 값은 requiredCount == required.size()이다.
	for (const auto& field : row.Get_Object())
	{
		const auto& name = field.first;

		if (name == "renderMode" || name == "cullMode" || name == "foliageWind")
		{
			continue;
		}

		if (required.contains(name))
		{
			++requiredCount;
			continue;
		}

		if (std::find(optional.begin(), optional.end(), name) == optional.end())
		{
			return false;
		}
	}

	return requiredCount == required.size();
}

// staticShadow는 이 중첩 객체에서만 허용하고 내부 필드는 별도로 검증한다.
static bool_t Has_BakedLightingFields(const DATA_JSON_VALUE& baked)
{
	if (baked.Find("staticShadow"))
	{
		return Has_ExactFields(baked, {"averageTexture", "directionalTexture", "colorSpace", "staticShadow"});
	}

	return Has_ExactFields(baked, {"averageTexture", "directionalTexture", "colorSpace"});
}

// 두 형식이 같은 재질 검사를 통과하도록 행의 공급 방법만 분리한다.
// JSON은 원본 트리를 참조하고 바이너리는 다음 행을 읽을 때 이전 행을 해제한다.
class CMapMaterialRows final
{
public:
	bool Open(const DATA_JSON_VALUE* pArray, size_t maximum)
	{
		if (m_pDocument)
		{
			return m_pDocument->Read_RowCount(maximum, m_Count, m_Present);
		}

		m_Present = pArray != nullptr;

		if (!m_Present)
		{
			return true;
		}

		// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pArray의 JSON 형식을 먼저 확인한다.
		if (!pArray->Is_Array())
		{
			return false;
		}

		m_pRows = &pArray->Get_Array();
		m_Count = m_pRows->size();

		return m_Count <= maximum;
	}

	bool Is_Present() const
	{
		return m_Present;
	}
	size_t Get_Count() const
	{
		return m_Count;
	}

	const DATA_JSON_VALUE* Read_Row(size_t index)
	{
		if (index >= m_Count)
		{
			return nullptr;
		}

		if (m_pRows)
		{
			return &(*m_pRows)[index];
		}

		return m_pDocument->Read_Row(m_Row) ? &m_Row : nullptr;
	}

private:
	CRuntimeDocument* m_pDocument = nullptr;
	const DATA_JSON_VALUE::ARRAY* m_pRows = nullptr;
	DATA_JSON_VALUE m_Row;
	size_t m_Count = 0;
	bool m_Present = false;

public:
	explicit CMapMaterialRows(CRuntimeDocument* pDocument) : m_pDocument(pDocument)
	{
	}
};

// 세 배열은 에셋 재질, 배치 바람, 배치 조명 순으로 읽고 검증이 끝난 뒤 한 번에 반영한다.
bool_t CMapAssetCatalog::Parse_MaterialOverrides(const DATA_JSON_VALUE& root, CRuntimeDocument* pDocument)
{
	CMapPathValidationScope pathValidation;
	const auto readString = [](const DATA_JSON_VALUE& value, const char* key, string& result)
	{
		const auto* item = value.Find(key);

		// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 item의 JSON 형식을 먼저 확인한다.
		if (!item || !item->Is_String() || item->Get_String().empty())
		{
			return false;
		}

		result = item->Get_String();
		return true;
	};
	const auto readNumber = [](const DATA_JSON_VALUE& value, const char* key, float& result)
	{
		const auto* item = value.Find(key);

		if (!item || !item->Is_Number() || !std::isfinite(item->Get_Number()) || item->Get_Number() < 0.0 ||
			item->Get_Number() > (numeric_limits<float>::max)())
		{
			return false;
		}

		result = static_cast<float>(item->Get_Number());
		return std::isfinite(result);
	};
	const auto readColor = [](const DATA_JSON_VALUE& value, const char* key, float4_t& result)
	{
		const auto* item = value.Find(key);

		if (!item || !item->Is_Array() || item->Get_Array().size() != 4u)
		{
			return false;
		}

		float components[4]{};

		for (size_t index = 0; index < 4u; ++index)
		{
			const auto& component = item->Get_Array()[index];

			if (!component.Is_Number() || !std::isfinite(component.Get_Number()) || component.Get_Number() < 0.0 ||
				component.Get_Number() > (numeric_limits<float>::max)())
			{
				return false;
			}

			components[index] = static_cast<float>(component.Get_Number());

			if (!std::isfinite(components[index]))
			{
				return false;
			}
		}

		result = float4_t(components[0], components[1], components[2], components[3]);
		return true;
	};
	string schema;
	string areaId;
	const auto* version = root.Find("formatVersion");
	CMapMaterialRows materialRows(pDocument);
	CMapMaterialRows windRows(pDocument);
	CMapMaterialRows lightRows(pDocument);
	unordered_set<string> rootFields = {"schema", "formatVersion", "areaId"};

	if (!pDocument)
	{
		rootFields.insert("materials");

		if (root.Find("placementLighting"))
		{
			rootFields.insert("placementLighting");
		}

		if (root.Find("placementWind"))
		{
			rootFields.insert("placementWind");
		}
	}

	// 판단 2. version의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Has_ExactFields(root, rootFields) || !readString(root, "schema", schema) ||
		schema != "lostark.map-materials" || !version || !version->Is_Number() ||
		(version->Get_Number() != 1.0 && version->Get_Number() != 2.0) || !readString(root, "areaId", areaId) ||
		areaId != m_AreaId || !materialRows.Open(root.Find("materials"), MAX_TOTAL_ASSET_COUNT) ||
		!materialRows.Get_Count())
	{
		m_Status = "Map material document header is invalid";
		return false;
	}

	unordered_map<string, vector<Engine::MODEL_MATERIAL_OVERRIDE>> staged;
	unordered_set<string> keys;
	staged.reserve(materialRows.Get_Count());
	keys.reserve(materialRows.Get_Count());

	for (size_t index = 0; index < materialRows.Get_Count(); ++index)
	{
		const auto* pRow = materialRows.Read_Row(index);

		// 판단 3. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!pRow || !pRow->Is_Object())
		{
			m_Status = "Map material row must be an object";
			return false;
		}

		const auto& row = *pRow;
		const auto* sourceWind = row.Find("foliageWind");
		const auto* sourceBaked = row.Find("bakedLighting");
		const auto* sourceShadow = sourceBaked ? sourceBaked->Find("staticShadow") : nullptr;
		string assetId, family, sourceMaterial, reflectionTexture;
		Engine::MODEL_MATERIAL_OVERRIDE material;

		if (!readString(row, "assetId", assetId) || !readString(row, "materialName", material.materialName) ||
			!readString(row, "family", family) || !readString(row, "sourceMaterial", sourceMaterial) ||
			!Is_ValidDisplayText(material.materialName, 63u) ||
			!Is_ValidDisplayText(sourceMaterial, MAX_EVIDENCE_LENGTH) || !Find(assetId) ||
			!keys.insert(assetId + "\n" + material.materialName).second)
		{
			m_Status = "Map material identity is invalid, duplicate, or unknown: " + assetId;
			return false;
		}

		if (sourceShadow)
		{
			string texture, lightGuid, basis;
			float width = 0.f, exponent = 0.f, channel = 0.f;

			if (!Has_ExactFields(
					*sourceShadow,
					{"texture", "lightGuid", "penumbraWidth", "penumbraBasis", "shadowExponent", "lightChannel"}) ||
				!readString(*sourceShadow, "texture", texture) || !readString(*sourceShadow, "lightGuid", lightGuid) ||
				!readString(*sourceShadow, "penumbraBasis", basis) || basis != "PROJECT_ADAPTER" ||
				!readNumber(*sourceShadow, "penumbraWidth", width) || width <= 0.f || width > 1.f ||
				!std::isfinite(1.f / width) || !readNumber(*sourceShadow, "shadowExponent", exponent) ||
				exponent <= 0.f || exponent > 128.f || !readNumber(*sourceShadow, "lightChannel", channel) ||
				channel < 1.f || channel > 15.f || floorf(channel) != channel || lightGuid.size() != 32u ||
				!std::all_of(
					lightGuid.begin(),
					lightGuid.end(),
					[](char c)
					{
						return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
					}))
			{
				m_Status = "Invalid static shadow transfer or source GUID: " + assetId;
				return false;
			}

			const std::filesystem::path relative(texture);
			error_code shadowError;
			material.staticShadowPath = Resolve_RuntimePath(relative);

			if (relative.is_absolute() || relative.has_root_path() || texture.find(':') != string::npos ||
				relative.extension() != L".dds" || material.staticShadowPath.empty() ||
				!Is_InsideResourceRoot(material.staticShadowPath) ||
				!Is_RegularFile(material.staticShadowPath, shadowError) || shadowError)
			{
				m_Status = "Invalid static shadow texture: " + assetId;
				return false;
			}

			material.surface.hasStaticShadow = true;
			material.surface.staticShadowChannel = static_cast<uint32_t>(channel);
			// Source PS consumes this bias/scale/exponent form. Width and center
			// are explicitly PROJECT_ADAPTER while source CPU setup is unknown.
			material.surface.staticShadowTransfer = float4_t(width * 0.5f - 0.5f, 1.f / width, exponent, 0.f);
		}

		auto renderMode = Engine::MODEL_SURFACE_RENDER_MODE::INHERIT;
		auto cullMode = Engine::MODEL_SURFACE_CULL_MODE::INHERIT;

		if (const auto* mode = row.Find("renderMode"))
		{
			if (version->Get_Number() != 2.0 || !mode->Is_String() || family == "diffuse-sampler")
			{
				m_Status = "Invalid per-material render mode: " + assetId;
				return false;
			}

			const auto& name = mode->Get_String();

			if (name == "deferred")
			{
				renderMode = Engine::MODEL_SURFACE_RENDER_MODE::DEFERRED;
			}
			else if (name == "translucent")
			{
				renderMode = Engine::MODEL_SURFACE_RENDER_MODE::TRANSLUCENT;
			}
			else if (name == "background")
			{
				renderMode = Engine::MODEL_SURFACE_RENDER_MODE::BACKGROUND;
			}
			else if (name == "additive")
			{
				renderMode = Engine::MODEL_SURFACE_RENDER_MODE::ADDITIVE;
			}
			else if (name == "water")
			{
				renderMode = Engine::MODEL_SURFACE_RENDER_MODE::WATER;
			}
			else
			{
				m_Status = "Unknown per-material render mode: " + name;
				return false;
			}
		}

		if (const auto* mode = row.Find("cullMode"))
		{
			if (version->Get_Number() != 2.0 || !mode->Is_String() || family == "diffuse-sampler")
			{
				m_Status = "Invalid per-material cull mode: " + assetId;
				return false;
			}

			const auto& name = mode->Get_String();

			if (name == "back")
			{
				cullMode = Engine::MODEL_SURFACE_CULL_MODE::CULL_BACK;
			}
			else if (name == "front")
			{
				cullMode = Engine::MODEL_SURFACE_CULL_MODE::CULL_FRONT;
			}
			else if (name == "none")
			{
				cullMode = Engine::MODEL_SURFACE_CULL_MODE::TWO_SIDED;
			}
			else
			{
				m_Status = "Unknown per-material cull mode: " + name;
				return false;
			}
		}

		material.surface.renderMode = renderMode;
		material.surface.cullMode = cullMode;

		if (const auto* wind = sourceWind)
		{
			auto& surface = material.surface;
			const auto reject = [&](const char* reason)
			{
				m_Status = "Invalid source wind: " + assetId + "/" + reason;
				return false;
			};

			if (family != "bg-source-foliage-masked" && family != "bg-source-grass-masked" &&
				!family.starts_with("source."))
			{
				return reject("unsupported wind surface");
			}

			if (!Has_ExactFields(
					*wind,
					{"program",
					 "localCenter",
					 "localBounds",
					 "actorPositionSourceCm",
					 "windDirectionSpeedSource",
					 "playerPositionSource",
					 "scalarRows"}))
			{
				return reject("wind fields");
			}

			string program;

			if (!readString(*wind, "program", program))
			{
				return reject("wind program");
			}

			if (program == "UE3_FOLIAGE_VS_E4FE")
			{
				surface.sourceFoliageWindProgram = 1u;
			}
			else if (program == "UE3_FOLIAGE_VS_A1C6")
			{
				surface.sourceFoliageWindProgram = 2u;
			}
			else if (program == "UE3_FOLIAGE_VS_1C39")
			{
				surface.sourceFoliageWindProgram = 3u;
			}
			else if (program == "UE3_FOLIAGE_VS_098C")
			{
				surface.sourceFoliageWindProgram = 4u;
			}
			else
			{
				return reject("wind program");
			}

			if (family == "bg-source-grass-masked" && surface.sourceFoliageWindProgram == 1u)
			{
				return reject("wind family");
			}

			const auto vector = [](const DATA_JSON_VALUE* value, float4_t& result)
			{
				if (!value || !value->Is_Array() || value->Get_Array().size() != 4u)
				{
					return false;
				}

				float values[4]{};

				for (size_t i = 0; i < 4u; ++i)
				{
					const auto& item = value->Get_Array()[i];

					if (!item.Is_Number() || !std::isfinite(item.Get_Number()) || std::abs(item.Get_Number()) > 1e8)
					{
						return false;
					}

					values[i] = static_cast<float>(item.Get_Number());
				}

				result = float4_t(values[0], values[1], values[2], values[3]);
				return true;
			};

			if (!vector(wind->Find("localCenter"), surface.sourceFoliageWindLocalCenter) ||
				!vector(wind->Find("localBounds"), surface.sourceFoliageWindLocalBounds) ||
				!vector(wind->Find("actorPositionSourceCm"), surface.sourceFoliageWindActorPosition) ||
				!vector(wind->Find("windDirectionSpeedSource"), surface.sourceFoliageWindDirectionSpeed) ||
				!vector(wind->Find("playerPositionSource"), surface.sourceFoliageWindPlayerPosition))
			{
				return reject("wind vectors");
			}

			const auto* scalars = wind->Find("scalarRows");

			if (!scalars || !scalars->Is_Array() || scalars->Get_Array().size() != 4u)
			{
				return reject("wind scalar rows");
			}

			for (size_t i = 0; i < 4u; ++i)
			{
				if (!vector(&scalars->Get_Array()[i], surface.sourceFoliageWindScalars[i]))
				{
					return reject("wind scalar value");
				}
			}

			const auto& bounds = surface.sourceFoliageWindLocalBounds;
			const auto& direction = surface.sourceFoliageWindDirectionSpeed;

			if (surface.sourceFoliageWindLocalCenter.w != 1.f || surface.sourceFoliageWindActorPosition.w != 0.f ||
				bounds.x < 0.f || bounds.y < 0.f || bounds.z < 0.f || bounds.w <= 0.f || bounds.x > 1e5f ||
				bounds.y > 1e5f || bounds.z > 1e5f || bounds.w > 1e5f || direction.w < 0.f ||
				(direction.x == 0.f && direction.y == 0.f && direction.z == 0.f) ||
				!surface.Has_ValidSourceFoliageWindProgramInputs())
			{
				return reject("wind bounds or native scene-wind contract");
			}

			surface.sourceFoliageWind = true;
		}

		if (family == "diffuse-sampler")
		{
			string addressU, sourceTexture;

			if (!Has_MaterialFields(
					row,
					{"assetId", "materialName", "sourceMaterial", "family", "sourceTexture", "addressU"}) ||
				!readString(row, "addressU", addressU) || (addressU != "WRAP" && addressU != "MIRROR") ||
				!readString(row, "sourceTexture", sourceTexture) ||
				!Is_ValidDisplayText(sourceTexture, MAX_EVIDENCE_LENGTH))
			{
				m_Status = "Invalid map diffuse sampler: " + assetId + "/" + material.materialName;
				return false;
			}

			material.hasDiffuseAddressU = true;
			material.diffuseMirrorU = addressU == "MIRROR";
			staged[assetId].push_back(std::move(material));
			continue;
		}

		if (family == "bg-source-landscape-opaque")
		{
			const auto reject = [&](const char* reason)
			{
				m_Status =
					"Invalid source landscape material: " + assetId + "/" + material.materialName + " / " + reason;
				return false;
			};
			const auto* inputs = row.Find("sourceLandscape");
			const auto* casts = row.Find("castsShadow");
			unordered_set<string> fields =
				{"assetId", "materialName", "sourceMaterial", "family", "castsShadow", "sourceLandscape"};

			if (sourceBaked)
			{
				fields.insert("bakedLighting");
			}

			if (version->Get_Number() != 2.0 || !Has_MaterialFields(row, fields) || !inputs ||
				!Has_ExactFields(
					*inputs,
					{"grid", "weightmapScaleBias", "heightmapScaleBias", "weightmaps", "heightmapTexture", "layers"}) ||
				!casts || !casts->Is_Boolean() || sourceWind ||
				(renderMode != MODEL_SURFACE_RENDER_MODE::INHERIT && renderMode != MODEL_SURFACE_RENDER_MODE::DEFERRED))
			{
				return reject("fields or draw policy");
			}

			auto& surface = material.surface;
			auto& source = surface.sourceLandscape;
			auto& paths = material.sourceLandscapeTextures;
			surface.family = MODEL_SURFACE_FAMILY::SOURCE_LANDSCAPE_OPAQUE;
			surface.castsShadow = casts->Get_Boolean();

			const auto vector = [](const DATA_JSON_VALUE& owner, const char* name, float4_t& output)
			{
				const auto* value = owner.Find(name);

				if (!value || !value->Is_Array() || value->Get_Array().size() != 4u)
				{
					return false;
				}

				float result[4]{};

				for (size_t i = 0u; i < 4u; ++i)
				{
					const auto& item = value->Get_Array()[i];

					if (!item.Is_Number() || !std::isfinite(item.Get_Number()) || std::abs(item.Get_Number()) > 1e6)
					{
						return false;
					}

					const string field(name);

					if (((field == "grid" && i < 2u) || field == "weight") &&
						std::floor(item.Get_Number()) != item.Get_Number())
					{
						return false;
					}

					if (((field == "uv" && i >= 2u) || (field == "factors" && i == 3u)) && item.Get_Number() != 0.0)
					{
						return false;
					}

					result[i] = static_cast<float>(item.Get_Number());
				}

				output = float4_t(result[0], result[1], result[2], result[3]);
				return true;
			};
			const auto texture = [&](const DATA_JSON_VALUE* value, std::filesystem::path& output)
			{
				if (!value || !value->Is_String() || value->Get_String().empty())
				{
					return false;
				}

				const auto& name = value->Get_String();
				const std::filesystem::path relative(name);
				error_code error;
				output = Resolve_RuntimePath(relative);
				return !relative.is_absolute() && !relative.has_root_path() && name.find(':') == string::npos &&
					   std::none_of(
						   relative.begin(),
						   relative.end(),
						   [](const std::filesystem::path& part)
						   {
							   return part == "..";
						   }) &&
					   relative.extension() == L".dds" && !output.empty() && Is_InsideResourceRoot(output) &&
					   Is_RegularFile(output, error) && !error;
			};

			if (!vector(*inputs, "grid", source.grid) ||
				!vector(*inputs, "weightmapScaleBias", source.weightmapScaleBias) ||
				!vector(*inputs, "heightmapScaleBias", source.heightmapScaleBias) ||
				!texture(inputs->Find("heightmapTexture"), paths.heightmap))
			{
				return reject("grid or height input");
			}

			const auto* weights = inputs->Find("weightmaps");
			const auto* layers = inputs->Find("layers");

			if (!weights || !weights->Is_Array() || weights->Get_Array().empty() ||
				weights->Get_Array().size() > SOURCE_LANDSCAPE_WEIGHTMAP_COUNT || !layers || !layers->Is_Array() ||
				layers->Get_Array().empty() || layers->Get_Array().size() > SOURCE_LANDSCAPE_LAYER_COUNT)
			{
				return reject("bounded input counts");
			}

			source.weightmapCount = static_cast<uint32_t>(weights->Get_Array().size());

			for (size_t i = 0u; i < weights->Get_Array().size(); ++i)
			{
				if (!texture(&weights->Get_Array()[i], paths.weightmaps[i]))
				{
					return reject("weight texture");
				}
			}

			for (const auto& layer : layers->Get_Array())
			{
				unordered_set<string> fields = {
					"layerIndex",
					"uv",
					"diffuse",
					"specular",
					"factors",
					"weight",
					"diffuseTexture",
					"diffuseColorSpace"};
				const auto* normal = layer.Find("normalTexture");

				if (normal)
				{
					fields.insert("normalTexture");
				}

				const auto* index = layer.Find("layerIndex");
				string space;

				if (!Has_ExactFields(layer, fields) || !index || !index->Is_Number() ||
					!std::isfinite(index->Get_Number()) || index->Get_Number() < 0.0 ||
					index->Get_Number() >= SOURCE_LANDSCAPE_LAYER_COUNT ||
					std::floor(index->Get_Number()) != index->Get_Number() ||
					!readString(layer, "diffuseColorSpace", space) || (space != "srgb" && space != "linear"))
				{
					return reject("layer identity or fields");
				}

				const auto i = static_cast<uint32_t>(index->Get_Number());

				if (source.layerMask & (1u << i))
				{
					return reject("duplicate layer");
				}

				source.layerMask |= 1u << i;
				source.diffuseSRGB[i] = space == "srgb";

				if (!vector(layer, "uv", source.uv[i]) || !vector(layer, "diffuse", source.diffuse[i]) ||
					!vector(layer, "specular", source.specular[i]) || !vector(layer, "factors", source.factors[i]) ||
					!vector(layer, "weight", source.weight[i]) ||
					!texture(layer.Find("diffuseTexture"), paths.diffuse[i]))
				{
					return reject("layer values or diffuse texture");
				}

				if (normal)
				{
					if (!texture(normal, paths.normal[i]))
					{
						return reject("normal texture");
					}

					source.normalMask |= 1u << i;
				}
			}

			if (!source.Has_ValidInputs())
			{
				return reject("grid, layer bounds, normal selection, or weight allocation");
			}

			if (const auto* baked = row.Find("bakedLighting"))
			{
				string space;

				if (!Has_BakedLightingFields(*baked) || !readString(*baked, "colorSpace", space) ||
					(space != "linear" && space != "srgb") ||
					!texture(baked->Find("averageTexture"), material.bakedAveragePath) ||
					!texture(baked->Find("directionalTexture"), material.bakedDirectionalPath))
				{
					return reject("baked lighting");
				}

				surface.hasBakedLighting = true;
				surface.bakedLightingSRGB = space == "srgb";
			}

			staged[assetId].push_back(std::move(material));
			continue;
		}

		if (family.starts_with("source."))
		{
			const auto reject = [&](const char* reason)
			{
				m_Status = "Map native material " + assetId + "/" + material.materialName + ": " + reason;
				return false;
			};
			const auto* parameters = row.Find("parameters");
			const auto* textures = row.Find("textures");
			SourceCharacterMaterial::PARAMETER_VALUES values;
			unordered_set<string> nativeFields =
				{"assetId", "materialName", "sourceMaterial", "family", "parameters", "textures"};

			if (row.Find("bakedLighting"))
			{
				nativeFields.insert("bakedLighting");
			}

			if (version->Get_Number() != 2.0 || !Has_MaterialFields(row, nativeFields) || !parameters || !textures ||
				!textures->Is_Array() || !SourceCharacterMaterial::Read(*parameters, values) ||
				!SourceCharacterMaterial::Configure(family, values, material.surface.sourceCharacter))
			{
				return reject("invalid native program inputs");
			}

			material.surface.family = Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER;

			if (material.surface.sourceFoliageWind &&
				(material.surface.sourceCharacter.program < 1100u || material.surface.sourceCharacter.program > 1166u))
			{
				return reject("native wind program is not a reviewed static-map cohort");
			}

			const uint32_t required =
				material.surface.sourceCharacter.baseTextureMask | material.surface.sourceCharacter.lightTextureMask;
			const bool texturelessHelper = family == "source.map.black.v1" || family == "source.map.shadow-modulate.v1";

			if (texturelessHelper != (required == 0u) || (texturelessHelper && !textures->Get_Array().empty()))
			{
				return reject("invalid textureless native helper");
			}

			uint32_t supplied = 0u;

			for (const auto& texture : textures->Get_Array())
			{
				const auto* index = texture.Find("expressionIndex");
				string asset, space;

				if (!Has_ExactFields(texture, {"expressionIndex", "assetId", "colorSpace"}) || !index ||
					!index->Is_Number() || index->Get_Number() < 0.0 ||
					index->Get_Number() >= Engine::SOURCE_CHARACTER_TEXTURE_COUNT ||
					std::floor(index->Get_Number()) != index->Get_Number() || !readString(texture, "assetId", asset) ||
					!readString(texture, "colorSpace", space) || (space != "linear" && space != "srgb"))
				{
					return reject("invalid native texture entry");
				}

				const uint32_t slot = static_cast<uint32_t>(index->Get_Number());

				if ((supplied & (1u << slot)) != 0u || (required & (1u << slot)) == 0u)
				{
					return reject("duplicate or unused native texture");
				}

				const std::filesystem::path relative(asset);
				const auto path = Resolve_RuntimePath(relative);
				error_code ec;

				if (relative.is_absolute() || relative.has_root_path() || asset.find(':') != string::npos ||
					relative.extension() != L".dds" || path.empty() || !Is_InsideResourceRoot(path) ||
					!Is_RegularFile(path, ec) || ec)
				{
					return reject("missing or unsafe native texture");
				}

				material.sourceCharacterTextures[slot].path = path;
				material.sourceCharacterTextures[slot].srgb = space == "srgb";
				supplied |= 1u << slot;
			}

			if (supplied != required)
			{
				return reject("missing selected native texture");
			}

			if (const auto* baked = row.Find("bakedLighting"))
			{
				const auto program = material.surface.sourceCharacter.program;
				string space;
				const bool supportsBaked =
					(program >= 80u && program <= 83u) ||
					(program >= 40u && program <= 63u && program != 47u && program != 53u && program != 55u) ||
					program == 209u || program == 210u || (program >= 214u && program <= 234u) || program == 237u ||
					(program >= 1100u && program <= 1166u) || (program >= 1400u && program <= 1413u);

				if (!supportsBaked || !Has_BakedLightingFields(*baked) || !readString(*baked, "colorSpace", space) ||
					(space != "linear" && space != "srgb"))
				{
					return reject("unsupported native baked lighting");
				}

				const auto texture = [&](const char* key, std::filesystem::path& output)
				{
					string value;

					if (!readString(*baked, key, value))
					{
						return false;
					}

					const std::filesystem::path relative(value);
					error_code ec;
					output = Resolve_RuntimePath(relative);
					return !relative.is_absolute() && !relative.has_root_path() && value.find(':') == string::npos &&
						   relative.extension() == L".dds" && !output.empty() && Is_InsideResourceRoot(output) &&
						   Is_RegularFile(output, ec) && !ec;
				};

				if (!texture("averageTexture", material.bakedAveragePath) ||
					!texture("directionalTexture", material.bakedDirectionalPath))
				{
					return reject("invalid native lightmap texture");
				}

				material.surface.hasBakedLighting = true;
				material.surface.bakedLightingSRGB = space == "srgb";
			}

			staged[assetId].push_back(std::move(material));
			continue;
		}

		if (family == "bg_base_opa_overlay")
		{
			auto& surface = material.surface;
			surface.family = Engine::MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE;

			const auto reject = [&](const char* reason)
			{
				m_Status = "Map source overlay " + assetId + "/" + material.materialName + ": " + reason;
				return false;
			};
			unordered_set<string> fields = {
				"assetId",
				"materialName",
				"sourceMaterial",
				"family",
				"textureColorSpace",
				"diffuseBrightness",
				"diffuseSaturation",
				"normalIntensity",
				"specularIntensity",
				"specularPower",
				"diffuseColor",
				"specularColor",
				"overlayColor",
				"overlayTiling",
				"overlayNormalIntensity",
				"overlaySharpness",
				"overlayBrightness",
				"overlaySaturation",
				"overlaySpecularIntensity",
				"castsShadow",
				"diffuseTexture",
				"normalTexture",
				"overlayDiffuseTexture",
				"overlayNormalTexture"};

			if (const auto* flags = row.Find("sourceOverlayFlags"))
			{
				if (!flags->Is_Number() || flags->Get_Number() < 0 || flags->Get_Number() > 2047 ||
					std::floor(flags->Get_Number()) != flags->Get_Number())
				{
					return reject("invalid overlay flags");
				}

				surface.sourceOverlayFlags = static_cast<uint32_t>(flags->Get_Number());
				fields.insert("sourceOverlayFlags");

				if ((surface.sourceOverlayFlags & 1u) == 0u)
				{
					fields.erase("normalTexture");
				}

				if ((surface.sourceOverlayFlags & 2u) == 0u)
				{
					fields.erase("overlayNormalTexture");
				}
			}

			for (const char* optional :
				 {"uvTiling",
				  "specularTexture",
				  "bakedLighting",
				  "sourceDirection",
				  "sourceUV",
				  "detailNormalTexture",
				  "detailNormalIntensity",
				  "detailNormalTiling",
				  "sourceSubspecular",
				  "sourceSpecularSaturation",
				  "sourceBump",
				  "emissive"})
			{
				if (row.Find(optional))
				{
					fields.insert(optional);
				}
			}

			if (version->Get_Number() != 2.0 || !Has_MaterialFields(row, fields))
			{
				return reject("invalid fields or version");
			}

			const pair<const char*, float*> scalars[] = {
				{"diffuseBrightness", &surface.diffuseBrightness},
				{"diffuseSaturation", &surface.diffuseSaturation},
				{"normalIntensity", &surface.normalIntensity},
				{"specularIntensity", &surface.specularIntensity},
				{"specularPower", &surface.specularPower},
				{"overlayTiling", &surface.overlayTiling},
				{"overlayNormalIntensity", &surface.overlayNormalIntensity},
				{"overlaySharpness", &surface.overlaySharpness},
				{"overlayBrightness", &surface.overlayBrightness},
				{"overlaySaturation", &surface.overlaySaturation},
				{"overlaySpecularIntensity", &surface.overlaySpecularIntensity}};

			for (const auto& value : scalars)
			{
				if (!readNumber(row, value.first, *value.second))
				{
					return reject(value.first);
				}
			}

			if (surface.specularPower < 0.f || surface.overlayTiling <= 0.f ||
				!readColor(row, "diffuseColor", surface.diffuseColor) ||
				!readColor(row, "specularColor", surface.specularColor) ||
				!readColor(row, "overlayColor", surface.overlayColor))
			{
				return reject("invalid surface values");
			}

			const auto* shadow = row.Find("castsShadow");

			if (!shadow || !shadow->Is_Boolean())
			{
				return reject("invalid castsShadow");
			}

			surface.castsShadow = shadow->Get_Boolean();

			const auto* spaces = row.Find("textureColorSpace");
			unordered_set<string> colorFields = {"diffuse", "normal", "overlayDiffuse", "overlayNormal"};

			if (row.Find("specularTexture"))
			{
				colorFields.insert("specular");
			}

			if (!spaces || !Has_ExactFields(*spaces, colorFields))
			{
				return reject("invalid color spaces");
			}

			for (const char* key : {"diffuse", "normal", "overlayDiffuse", "overlayNormal"})
			{
				string value;

				if (!readString(*spaces, key, value) || (value != "srgb" && value != "linear"))
				{
					return reject(key);
				}

				const string slot(key);

				if ((slot == "normal" || slot == "overlayNormal") && value != "linear")
				{
					return reject("normal must be linear");
				}

				if (slot == "diffuse")
				{
					surface.diffuseSRGB = value == "srgb";
				}

				if (slot == "overlayDiffuse")
				{
					surface.overlaySRGB = value == "srgb";
				}
			}

			const auto texture = [&](const DATA_JSON_VALUE& object, const char* key, std::filesystem::path& output)
			{
				string value;

				if (!readString(object, key, value))
				{
					return false;
				}

				const std::filesystem::path relative(value);
				error_code ec;
				output = Resolve_RuntimePath(relative);
				return !relative.is_absolute() && !relative.has_root_path() && value.find(':') == string::npos &&
					   relative.extension() == L".dds" && !output.empty() && Is_InsideResourceRoot(output) &&
					   Is_RegularFile(output, ec) && !ec;
			};

			if (!texture(row, "diffuseTexture", material.surfaceDiffusePath) ||
				((surface.sourceOverlayFlags & 1u) != 0u &&
				 !texture(row, "normalTexture", material.surfaceNormalPath)) ||
				!texture(row, "overlayDiffuseTexture", material.overlayDiffusePath) ||
				((surface.sourceOverlayFlags & 2u) != 0u &&
				 !texture(row, "overlayNormalTexture", material.overlayNormalPath)))
			{
				return reject("missing or invalid texture");
			}

			for (const auto& entry :
				 {pair<const char*, float4_t*>{"sourceDirection", &surface.sourceOverlayDirection},
				  {"sourceUV", &surface.sourceBgUV},
				  {"sourceBump", &surface.sourceBgBump}})
			{
				const auto* vector = row.Find(entry.first);

				// 판단 4. vector의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (!vector)
				{
					continue;
				}

				if (!vector->Is_Array() || vector->Get_Array().size() != 4u)
				{
					return reject("invalid overlay vector");
				}

				float* out = &entry.second->x;

				for (size_t i = 0; i < 4u; ++i)
				{
					const auto& c = vector->Get_Array()[i];

					if (!c.Is_Number() || !std::isfinite(c.Get_Number()) || std::abs(c.Get_Number()) > 1000000.0)
					{
						return reject("invalid overlay vector component");
					}

					out[i] = static_cast<float>(c.Get_Number());
				}
			}

			const bool hasBump = (surface.sourceOverlayFlags & 512u) != 0u;

			if (hasBump != (row.Find("sourceBump") != nullptr))
			{
				return reject("inconsistent overlay bump branch");
			}

			if (const auto* subspecular = row.Find("sourceSubspecular"))
			{
				if (!subspecular->Is_Array() || subspecular->Get_Array().size() != 2u)
				{
					return reject("invalid overlay subspecular");
				}

				float* components = &surface.sourceBgSubspecular.x;

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& value = subspecular->Get_Array()[i];

					if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() < 0.0 ||
						value.Get_Number() > 1000000.0)
					{
						return reject("invalid overlay subspecular component");
					}

					components[i] = static_cast<float>(value.Get_Number());
				}
			}

			if (row.Find("sourceSpecularSaturation") &&
				(!readNumber(row, "sourceSpecularSaturation", surface.sourceBgSpecularSaturation) ||
				 surface.sourceBgSpecularSaturation > 1000000.f))
			{
				return reject("invalid overlay specular saturation");
			}

			const bool hasDetail = (surface.sourceOverlayFlags & 32u) != 0u;

			if (hasDetail != (row.Find("detailNormalTexture") != nullptr) ||
				hasDetail != (row.Find("detailNormalIntensity") != nullptr) ||
				hasDetail != (row.Find("detailNormalTiling") != nullptr))
			{
				return reject("inconsistent overlay detail branch");
			}

			if (hasDetail && (!texture(row, "detailNormalTexture", material.detailNormalPath) ||
							  !readNumber(row, "detailNormalIntensity", surface.detailNormalIntensity) ||
							  !readNumber(row, "detailNormalTiling", surface.detailNormalTiling)))
			{
				return reject("invalid overlay detail normal");
			}

			if (const auto* baked = row.Find("bakedLighting"))
			{
				string space;

				if (!Has_BakedLightingFields(*baked) || !readString(*baked, "colorSpace", space) ||
					(space != "linear" && space != "srgb") ||
					!texture(*baked, "averageTexture", material.bakedAveragePath) ||
					!texture(*baked, "directionalTexture", material.bakedDirectionalPath))
				{
					return reject("invalid baked lighting");
				}

				surface.hasBakedLighting = true;
				surface.bakedLightingSRGB = space == "srgb";
			}

			if (const auto* uv = row.Find("uvTiling"))
			{
				if (!uv->Is_Array() || uv->Get_Array().size() != 2u)
				{
					return reject("invalid overlay UV tiling");
				}

				float components[2]{};

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& c = uv->Get_Array()[i];

					if (!c.Is_Number() || !std::isfinite(c.Get_Number()) || c.Get_Number() <= 0.0 ||
						c.Get_Number() > (numeric_limits<float>::max)())
					{
						return reject("invalid overlay UV component");
					}

					components[i] = static_cast<float>(c.Get_Number());
				}

				surface.uvTiling = float2_t(components[0], components[1]);
			}

			if (row.Find("specularTexture"))
			{
				string color;

				if (!readString(*spaces, "specular", color) || (color != "srgb" && color != "linear") ||
					!texture(row, "specularTexture", material.surfaceSpecularPath))
				{
					return reject("invalid overlay specular");
				}

				surface.overlaySeparateSpecular = true;
				surface.specularSRGB = color == "srgb";
			}

			if (const auto* emissive = row.Find("emissive"))
			{
				string colorSpace;
				const auto* flicker = emissive->Find("flicker");
				const auto* tiling = emissive->Find("uvTiling");

				// 판단 4-1. 발광 재질은 색·세기와 텍스처 색 공간, 깜박임 속도와 두 축 타일 값을 읽는다.
				// 필드나 배열 모양이 잘못되면 추가 위상값을 읽기 전에 거절한다.
				if (!Has_ExactFields(
						*emissive,
						{"texture", "color", "intensity", "uvTiling", "colorSpace", "flicker"}) ||
					!texture(*emissive, "texture", material.surfaceEmissivePath) ||
					!readColor(*emissive, "color", surface.emissiveColor) ||
					!readNumber(*emissive, "intensity", surface.emissiveIntensity) ||
					!readString(*emissive, "colorSpace", colorSpace) ||
					(colorSpace != "linear" && colorSpace != "srgb") || !flicker ||
					!Has_ExactFields(*flicker, {"minimum", "speed", "phaseOffset"}) ||
					!readNumber(*flicker, "minimum", surface.emissiveFlickerMinimum) ||
					!readNumber(*flicker, "speed", surface.emissiveFlickerSpeed) || !tiling || !tiling->Is_Array() ||
					tiling->Get_Array().size() != 2u)
				{
					return reject("invalid source emissive inputs");
				}

				const auto* phase = flicker->Find("phaseOffset");

				if (!phase || !phase->Is_Number() || !std::isfinite(phase->Get_Number()) ||
					std::abs(phase->Get_Number()) > (numeric_limits<float>::max)())
				{
					return reject("invalid emissive phase");
				}

				surface.emissivePhaseOffset = static_cast<float>(phase->Get_Number());
				float components[2]{};

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& component = tiling->Get_Array()[i];

					if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
						component.Get_Number() <= 0.0 || component.Get_Number() > (numeric_limits<float>::max)())
					{
						return reject("invalid emissive UV tiling");
					}

					components[i] = static_cast<float>(component.Get_Number());
				}

				surface.emissiveUVTiling = float2_t(components[0], components[1]);
				surface.emissiveSRGB = colorSpace == "srgb";

				// This overlay permutation has a constant emission multiplier.
				if (surface.emissiveFlickerMinimum != 0.f || surface.emissiveFlickerSpeed != 0.f ||
					surface.emissivePhaseOffset != 0.f)
				{
					return reject("unsupported overlay emissive flicker");
				}

				surface.hasEmissive = true;
			}

			staged[assetId].push_back(std::move(material));
			continue;
		}

		if (family == "bg-source-snowice-opaque" || family == "bg-source-vertexblend-opaque" ||
			family == "bg-source-wet-opaque")
		{
			auto& surface = material.surface;
			auto& special = surface.sourceSpecial;
			const bool ice = family == "bg-source-snowice-opaque";
			const bool blend = family == "bg-source-vertexblend-opaque";
			surface.family = ice     ? MODEL_SURFACE_FAMILY::SOURCE_SNOWICE_OPAQUE
							 : blend ? MODEL_SURFACE_FAMILY::SOURCE_VERTEXBLEND_OPAQUE
									 : MODEL_SURFACE_FAMILY::SOURCE_WET_OPAQUE;

			const auto reject = [&](const char* reason)
			{
				m_Status = "Invalid source special material: " + assetId + "/" + material.materialName + " / " + reason;
				return false;
			};
			unordered_set<string> fields = {
				"assetId",
				"materialName",
				"sourceMaterial",
				"family",
				"textureColorSpace",
				"castsShadow",
				"diffuseColor",
				"specularColor",
				"reflectionColor",
				"normalIntensity",
				"diffuseBrightness",
				"specularIntensity",
				"specularPower",
				"uvTiling",
				"detailNormalIntensity",
				"detailNormalTiling",
				"diffuseTexture",
				"normalTexture"};

			if (ice || blend)
			{
				const auto* flags = row.Find("sourceSpecialFlags");

				if (!flags || !flags->Is_Number() || flags->Get_Number() < 0 || flags->Get_Number() > 3 ||
					std::floor(flags->Get_Number()) != flags->Get_Number())
				{
					return reject("flags");
				}

				special.flags = static_cast<uint32_t>(flags->Get_Number());
				fields.insert("sourceSpecialFlags");
			}

			if (ice)
			{
				for (const char* key :
					 {"sourceNormalTiling",
					  "sourceIceCoreColor",
					  "sourceIceOuterColor",
					  "sourceIceBlend",
					  "sourceIceBumpOffset"})
				{
					fields.insert(key);
				}
			}
			else if (blend)
			{
				for (const char* key :
					 {"sourceBlendDiffuse",
					  "sourceBlendSpecular",
					  "sourceBlendLayers",
					  "sourceBlendSharpness",
					  "sourceRimlight"})
				{
					fields.insert(key);
				}
			}
			else
			{
				for (const char* key : {"sourceNormalTiling", "sourceWetParameters", "sourceWetSpecularPower"})
				{
					fields.insert(key);
				}
			}

			// CMapAssetCatalog::Parse_MaterialOverrides의 textures에서 key, space를 함께 보관한다.
			struct SpecialTexture
			{
				const char* key;
				const char* space;
				std::filesystem::path* path;
				bool_t* srgb;
				bool required;
			};
			const SpecialTexture textures[] = {
				{"diffuseTexture", "diffuse", &material.surfaceDiffusePath, &surface.diffuseSRGB, true},
				{"normalTexture", "normal", &material.surfaceNormalPath, nullptr, true},
				{"specularTexture",
				 "specular",
				 &material.surfaceSpecularPath,
				 &surface.specularSRGB,
				 !blend && (!ice || (special.flags & 2u))},
				{"reflectionTexture", "reflection", &material.reflectionPath, &surface.reflectionSRGB, !blend},
				{"detailNormalTexture",
				 "detailNormal",
				 &material.detailNormalPath,
				 nullptr,
				 blend || (ice && (special.flags & 1u))},
				{"specialMaskTexture", "specialMask", &material.sourceSpecialMaskPath, &special.maskSRGB, ice},
				{"overlayDiffuseTexture", "overlay", &material.overlayDiffusePath, &surface.overlaySRGB, blend},
				{"overlayNormalTexture", "overlayNormal", &material.overlayNormalPath, nullptr, blend},
				{"blendDiffuseGTexture",
				 "blendG",
				 &material.sourceBlendDiffuseGPath,
				 &special.blendGSRGB,
				 blend && (special.flags & 1u)},
				{"blendNormalGTexture",
				 "blendGNormal",
				 &material.sourceBlendNormalGPath,
				 nullptr,
				 blend && (special.flags & 1u)},
				{"blendDiffuseBTexture",
				 "blendB",
				 &material.sourceBlendDiffuseBPath,
				 &special.blendBSRGB,
				 blend && (special.flags & 2u)},
				{"blendNormalBTexture",
				 "blendBNormal",
				 &material.sourceBlendNormalBPath,
				 nullptr,
				 blend && (special.flags & 2u)}};
			unordered_set<string> spaceFields;

			for (const auto& texture : textures)
			{
				if (texture.required)
				{
					fields.insert(texture.key);
					spaceFields.insert(texture.space);
				}
			}

			if (row.Find("bakedLighting"))
			{
				fields.insert("bakedLighting");
			}

			if (version->Get_Number() != 2.0 || !Has_MaterialFields(row, fields))
			{
				return reject("fields or version");
			}

			const auto* spaces = row.Find("textureColorSpace");

			if (!spaces || !Has_ExactFields(*spaces, spaceFields))
			{
				return reject("color space fields");
			}

			const auto texturePath = [&](const DATA_JSON_VALUE& owner, const char* key, std::filesystem::path& output)
			{
				string name;

				if (!readString(owner, key, name))
				{
					return false;
				}

				const std::filesystem::path relative(name);
				error_code ec;
				output = Resolve_RuntimePath(relative);
				return !relative.is_absolute() && !relative.has_root_path() && name.find(':') == string::npos &&
					   relative.extension() == L".dds" && !output.empty() && Is_InsideResourceRoot(output) &&
					   Is_RegularFile(output, ec) && !ec;
			};

			for (const auto& texture : textures)
			{
				if (!texture.required)
				{
					continue;
				}

				string color;

				if (!texturePath(row, texture.key, *texture.path) || !readString(*spaces, texture.space, color) ||
					(color != "srgb" && color != "linear") || (!texture.srgb && color != "linear"))
				{
					return reject(texture.key);
				}

				if (texture.srgb)
				{
					*texture.srgb = color == "srgb";
				}
			}

			for (const auto& pair :
				 {pair<const char*, float*>{"normalIntensity", &surface.normalIntensity},
				  {"diffuseBrightness", &surface.diffuseBrightness},
				  {"specularIntensity", &surface.specularIntensity},
				  {"specularPower", &surface.specularPower},
				  {"detailNormalIntensity", &surface.detailNormalIntensity},
				  {"detailNormalTiling", &surface.detailNormalTiling}})
			{
				if (!readNumber(row, pair.first, *pair.second))
				{
					return reject(pair.first);
				}
			}

			for (const auto& pair :
				 {pair<const char*, float4_t*>{"diffuseColor", &surface.diffuseColor},
				  {"specularColor", &surface.specularColor},
				  {"reflectionColor", &surface.reflectionColor}})
			{
				if (!readColor(row, pair.first, *pair.second))
				{
					return reject(pair.first);
				}
			}

			const auto* uv = row.Find("uvTiling");

			if (!uv || !uv->Is_Array() || uv->Get_Array().size() != 2u)
			{
				return reject("UV tiling");
			}

			for (size_t i = 0; i < 2u; ++i)
			{
				const auto& value = uv->Get_Array()[i];

				if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() <= 0.0 ||
					value.Get_Number() > 1000000.0)
				{
					return reject("UV value");
				}

				(&surface.uvTiling.x)[i] = static_cast<float>(value.Get_Number());
			}

			const auto* casts = row.Find("castsShadow");

			if (!casts || !casts->Is_Boolean() || surface.detailNormalTiling <= 0.f)
			{
				return reject("shadow or detail UV");
			}

			surface.castsShadow = casts->Get_Boolean();

			if (!blend && (!readNumber(row, "sourceNormalTiling", special.normalTiling) || special.normalTiling <= 0.f))
			{
				return reject("normal tiling");
			}

			if (ice)
			{
				if (!readColor(row, "sourceIceCoreColor", special.iceCoreColor) ||
					!readColor(row, "sourceIceOuterColor", special.iceOuterColor) ||
					!readColor(row, "sourceIceBlend", special.iceBlend))
				{
					return reject("ice vectors");
				}

				const auto* offset = row.Find("sourceIceBumpOffset");

				if (!offset || !offset->Is_Number() || !std::isfinite(offset->Get_Number()) ||
					std::abs(offset->Get_Number()) > 1000000.0)
				{
					return reject("ice offset");
				}

				special.iceBumpOffset = static_cast<float>(offset->Get_Number());
			}
			else if (blend)
			{
				if (!readNumber(row, "sourceBlendSharpness", special.blendSharpness) ||
					!readColor(row, "sourceRimlight", surface.sourceBgRimlight))
				{
					return reject("blend sharpness or rim");
				}

				for (const auto& pair :
					 {pair<const char*, array<float4_t, 4>*>{"sourceBlendDiffuse", &special.blendDiffuse},
					  {"sourceBlendSpecular", &special.blendSpecular},
					  {"sourceBlendLayers", &special.blendLayers}})
				{
					const auto* layers = row.Find(pair.first);

					if (!layers || !layers->Is_Array() || layers->Get_Array().size() != 4u)
					{
						return reject(pair.first);
					}

					for (size_t i = 0; i < 4u; ++i)
					{
						const auto& layer = layers->Get_Array()[i];

						if (!layer.Is_Array() || layer.Get_Array().size() != 4u)
						{
							return reject("blend layer arity");
						}

						for (size_t j = 0; j < 4u; ++j)
						{
							const auto& value = layer.Get_Array()[j];

							if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() < 0.0 ||
								value.Get_Number() > 1000000.0)
							{
								return reject("blend layer value");
							}

							(&(*pair.second)[i].x)[j] = static_cast<float>(value.Get_Number());
						}
					}
				}

				for (size_t i = 0; i < 4u; ++i)
				{
					if ((i < 2u || (special.flags & (1u << (i - 2u)))) &&
						(special.blendLayers[i].x <= 0.f || special.blendLayers[i].y <= 0.f))
					{
						return reject("blend layer UV");
					}
				}
			}
			else if (
				!readColor(row, "sourceWetParameters", special.wetParameters) ||
				!readNumber(row, "sourceWetSpecularPower", special.wetSpecularPower))
			{
				return reject("wet values");
			}

			if (const auto* baked = row.Find("bakedLighting"))
			{
				string space;

				if (!Has_BakedLightingFields(*baked) || !readString(*baked, "colorSpace", space) ||
					(space != "linear" && space != "srgb") ||
					!texturePath(*baked, "averageTexture", material.bakedAveragePath) ||
					!texturePath(*baked, "directionalTexture", material.bakedDirectionalPath))
				{
					return reject("baked lighting");
				}

				surface.hasBakedLighting = true;
				surface.bakedLightingSRGB = space == "srgb";
			}

			staged[assetId].push_back(std::move(material));
			continue;
		}

		if (family == "bg-source-foliage-masked" || family == "bg-source-grass-masked")
		{
			auto& surface = material.surface;
			const bool grass = family == "bg-source-grass-masked";
			surface.family = grass ? Engine::MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED
								   : Engine::MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED;

			const auto reject = [&](const char* reason)
			{
				m_Status = "Invalid source foliage material: " + assetId + "/" + material.materialName + " / " + reason;
				return false;
			};
			static const unordered_set<string> fields = {
				"assetId",
				"materialName",
				"sourceMaterial",
				"family",
				"sourceFlags",
				"transmissionColor",
				"diffuseBrightness",
				"normalIntensity",
				"specularIntensity",
				"specularPower",
				"diffuseSaturation",
				"diffuseColor",
				"specularColor",
				"castsShadow",
				"diffuseTexture",
				"textureColorSpace"};

			if (version->Get_Number() != 2.0 ||
				!Has_MaterialFields(
					row,
					fields,
					{"normalTexture", "specularTexture", "maskTexture", "emissive", "bakedLighting"}))
			{
				return reject("fields");
			}

			const auto* flags = row.Find("sourceFlags");

			if (!flags || !flags->Is_Number() || flags->Get_Number() < 0.0 || flags->Get_Number() > 127.0 ||
				std::floor(flags->Get_Number()) != flags->Get_Number())
			{
				return reject("flags");
			}

			surface.sourceFoliageFlags = static_cast<uint32_t>(flags->Get_Number());

			if ((surface.sourceFoliageFlags & 8u) && !(surface.sourceFoliageFlags & 4u))
			{
				return reject("specular branch");
			}

			for (const auto& pair :
				 {pair<const char*, float*>("diffuseBrightness", &surface.diffuseBrightness),
				  {"normalIntensity", &surface.normalIntensity},
				  {"specularIntensity", &surface.specularIntensity},
				  {"specularPower", &surface.specularPower},
				  {"diffuseSaturation", &surface.diffuseSaturation}})
			{
				if (!readNumber(row, pair.first, *pair.second))
				{
					return reject(pair.first);
				}
			}

			if (!readColor(row, "diffuseColor", surface.diffuseColor) ||
				!readColor(row, "specularColor", surface.specularColor) ||
				!readColor(row, "transmissionColor", surface.sourceFoliageTransmission))
			{
				return reject("colors");
			}

			const auto* shadow = row.Find("castsShadow");

			if (!shadow || !shadow->Is_Boolean())
			{
				return reject("shadow");
			}

			surface.castsShadow = shadow->Get_Boolean();

			const auto* spaces = row.Find("textureColorSpace");

			if (!spaces || !Has_ExactFields(*spaces, {"diffuse", "normal", "specular", "mask"}))
			{
				return reject("color spaces");
			}

			for (const auto& pair :
				 {pair<const char*, bool_t*>("diffuse", &surface.diffuseSRGB),
				  {"specular", &surface.specularSRGB},
				  {"mask", &surface.sourceFoliageMaskSRGB}})
			{
				string name;

				if (!readString(*spaces, pair.first, name) || (name != "srgb" && name != "linear"))
				{
					return reject(pair.first);
				}

				*pair.second = name == "srgb";
			}

			string normalSpace;

			if (!readString(*spaces, "normal", normalSpace) || normalSpace != "linear")
			{
				return reject("normal space");
			}

			const auto texture = [&](const DATA_JSON_VALUE& object, const char* key, std::filesystem::path& output)
			{
				string value;

				if (!readString(object, key, value))
				{
					return false;
				}

				const std::filesystem::path relative(value);
				error_code ec;
				output = Resolve_RuntimePath(relative);
				return !relative.is_absolute() && !relative.has_root_path() && value.find(':') == string::npos &&
					   relative.extension() == L".dds" && !output.empty() && Is_InsideResourceRoot(output) &&
					   Is_RegularFile(output, ec) && !ec;
			};

			if (!texture(row, "diffuseTexture", material.surfaceDiffusePath) ||
				((surface.sourceFoliageFlags & 1u) && !texture(row, "normalTexture", material.surfaceNormalPath)) ||
				((surface.sourceFoliageFlags & 8u) && !texture(row, "specularTexture", material.surfaceSpecularPath)) ||
				(!grass && !texture(row, "maskTexture", material.sourceFoliageMaskPath)))
			{
				return reject("selected textures");
			}

			if (const auto* baked = row.Find("bakedLighting"))
			{
				string space;

				if (!Has_BakedLightingFields(*baked) || !readString(*baked, "colorSpace", space) ||
					(space != "linear" && space != "srgb") ||
					!texture(*baked, "averageTexture", material.bakedAveragePath) ||
					!texture(*baked, "directionalTexture", material.bakedDirectionalPath))
				{
					return reject("baked lighting");
				}

				surface.hasBakedLighting = true;
				surface.bakedLightingSRGB = space == "srgb";
			}

			if (const auto* emissive = row.Find("emissive"))
			{
				const auto* flicker = emissive->Find("flicker");
				const auto* tiling = emissive->Find("uvTiling");
				string space;

				if (!(surface.sourceFoliageFlags & 32u) ||
					!Has_ExactFields(
						*emissive,
						{"texture", "color", "intensity", "uvTiling", "colorSpace", "flicker"}) ||
					!texture(*emissive, "texture", material.surfaceEmissivePath) ||
					!readColor(*emissive, "color", surface.emissiveColor) ||
					!readNumber(*emissive, "intensity", surface.emissiveIntensity) ||
					!readString(*emissive, "colorSpace", space) || (space != "srgb" && space != "linear") || !flicker ||
					!Has_ExactFields(*flicker, {"minimum", "speed", "phaseOffset"}) ||
					!readNumber(*flicker, "minimum", surface.emissiveFlickerMinimum) ||
					!readNumber(*flicker, "speed", surface.emissiveFlickerSpeed) || !tiling || !tiling->Is_Array() ||
					tiling->Get_Array().size() != 2u)
				{
					return reject("emissive");
				}

				const auto* phase = flicker->Find("phaseOffset");

				if (!phase || !phase->Is_Number() || !std::isfinite(phase->Get_Number()) ||
					std::abs(phase->Get_Number()) > 1000000.0)
				{
					return reject("emissive phase");
				}

				surface.emissivePhaseOffset = static_cast<float>(phase->Get_Number());
				float components[2]{};

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& value = tiling->Get_Array()[i];

					if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() <= 0.0 ||
						value.Get_Number() > 1000000.0)
					{
						return reject("emissive tiling");
					}

					components[i] = static_cast<float>(value.Get_Number());
				}

				surface.emissiveUVTiling = float2_t(components[0], components[1]);
				surface.emissiveSRGB = space == "srgb";
				surface.hasEmissive = true;
			}
			else if (surface.sourceFoliageFlags & 32u)
			{
				return reject("missing emissive");
			}

			staged[assetId].push_back(std::move(material));
			continue;
		}

		if (family == "bg-source-opaque-masked")
		{
			auto& surface = material.surface;
			surface.family = Engine::MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED;

			const auto reject = [&](const char* reason)
			{
				m_Status = "Map source BG " + assetId + "/" + material.materialName + ": " + reason;
				return false;
			};
			static const unordered_set<string> fields = {
				"assetId",
				"materialName",
				"sourceMaterial",
				"family",
				"textureColorSpace",
				"diffuseBrightness",
				"normalIntensity",
				"specularIntensity",
				"specularPower",
				"reflectionIntensity",
				"reflectionContrast",
				"reflectionTiling",
				"diffuseSaturation",
				"diffuseColor",
				"specularColor",
				"reflectionColor",
				"uvTiling",
				"reflectionOriginOffset",
				"castsShadow",
				"diffuseTexture",
				"sourceFlags",
				"sourceBump",
				"sourceUV",
				"flickerMode",
				"addressU"};

			if (version->Get_Number() != 2.0 || !Has_MaterialFields(
													row,
													fields,
													{"normalTexture",
													 "specularTexture",
													 "reflectionTexture",
													 "bakedLighting",
													 "emissive",
													 "detailNormalTexture",
													 "detailNormalIntensity",
													 "detailNormalTiling",
													 "sourceSubspecular",
													 "sourceRimlight",
													 "sourceSpecularSaturation",
													 "sourcePanning"}))
			{
				return reject("invalid fields or version");
			}

			const auto* flags = row.Find("sourceFlags");
			const auto* mode = row.Find("flickerMode");

			if (!flags || !flags->Is_Number() || flags->Get_Number() < 0.0 || flags->Get_Number() > 65535.0 ||
				std::floor(flags->Get_Number()) != flags->Get_Number() || !mode || !mode->Is_Number() ||
				mode->Get_Number() < 0.0 || mode->Get_Number() > 2.0 ||
				std::floor(mode->Get_Number()) != mode->Get_Number())
			{
				return reject("invalid BG flags or flicker mode");
			}

			surface.sourceBgFlags = static_cast<uint32_t>(flags->Get_Number());
			surface.sourceBgFlicker = static_cast<uint32_t>(mode->Get_Number());

			if ((surface.sourceBgFlags & 32u) && !(surface.sourceBgFlags & 16u))
			{
				return reject("inconsistent BG flags");
			}

			for (const auto& vector :
				 {pair<const char*, float4_t*>("sourceBump", &surface.sourceBgBump),
				  pair<const char*, float4_t*>("sourceUV", &surface.sourceBgUV)})
			{
				const auto* value = row.Find(vector.first);

				if (!value || !value->Is_Array() || value->Get_Array().size() != 4u)
				{
					return reject(vector.first);
				}

				float components[4]{};

				for (size_t i = 0; i < 4u; ++i)
				{
					const auto& c = value->Get_Array()[i];

					if (!c.Is_Number() || !std::isfinite(c.Get_Number()) ||
						std::abs(c.Get_Number()) > (numeric_limits<float>::max)())
					{
						return reject(vector.first);
					}

					components[i] = static_cast<float>(c.Get_Number());
				}

				*vector.second = float4_t(components[0], components[1], components[2], components[3]);
			}

			if (std::abs(
					surface.sourceBgUV.x * surface.sourceBgUV.x + surface.sourceBgUV.y * surface.sourceBgUV.y - 1.f) >
				0.0001f)
			{
				return reject("source UV rotation must be unit length");
			}

			string address;

			if (!readString(row, "addressU", address) || (address != "WRAP" && address != "MIRROR"))
			{
				return reject("invalid source addressU");
			}

			material.diffuseMirrorU = address == "MIRROR";

			const pair<const char*, float*> scalars[] = {
				{"diffuseBrightness", &surface.diffuseBrightness},
				{"normalIntensity", &surface.normalIntensity},
				{"specularIntensity", &surface.specularIntensity},
				{"specularPower", &surface.specularPower},
				{"reflectionIntensity", &surface.reflectionIntensity},
				{"reflectionContrast", &surface.reflectionContrast},
				{"reflectionTiling", &surface.reflectionTiling},
				{"diffuseSaturation", &surface.diffuseSaturation}};

			for (const auto& value : scalars)
			{
				if (string(value.first) == "normalIntensity")
				{
					const auto* number = row.Find(value.first);

					if (!number || !number->Is_Number() || !std::isfinite(number->Get_Number()) ||
						std::abs(number->Get_Number()) > (numeric_limits<float>::max)())
					{
						return reject(value.first);
					}

					*value.second = static_cast<float>(number->Get_Number());
				}
				else if (!readNumber(row, value.first, *value.second))
				{
					return reject(value.first);
				}
			}

			if (surface.specularPower < 0.f || surface.reflectionTiling <= 0.f ||
				!readColor(row, "diffuseColor", surface.diffuseColor) ||
				!readColor(row, "specularColor", surface.specularColor) ||
				!readColor(row, "reflectionColor", surface.reflectionColor))
			{
				return reject("invalid surface values");
			}

			const auto* shadow = row.Find("castsShadow");

			if (!shadow || !shadow->Is_Boolean())
			{
				return reject("invalid castsShadow");
			}

			surface.castsShadow = shadow->Get_Boolean();

			const pair<const char*, float2_t*> vectors[] = {
				{"uvTiling", &surface.uvTiling},
				{"reflectionOriginOffset", &surface.reflectionOriginOffset}};

			for (const auto& vector : vectors)
			{
				const auto* value = row.Find(vector.first);

				if (!value || !value->Is_Array() || value->Get_Array().size() != 2u)
				{
					return reject(vector.first);
				}

				float components[2]{};

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& component = value->Get_Array()[i];

					if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
						std::abs(component.Get_Number()) > (numeric_limits<float>::max)())
					{
						return reject(vector.first);
					}

					components[i] = static_cast<float>(component.Get_Number());
				}

				*vector.second = float2_t(components[0], components[1]);
			}

			for (const auto& vector :
				 {pair<const char*, float2_t*>{"sourceSubspecular", &surface.sourceBgSubspecular},
				  {"sourcePanning", &surface.sourceBgPanning}})
			{
				const auto* value = row.Find(vector.first);

				if (!value)
				{
					continue;
				}

				if (!value->Is_Array() || value->Get_Array().size() != 2u)
				{
					return reject(vector.first);
				}

				float* components = &vector.second->x;

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& c = value->Get_Array()[i];

					if (!c.Is_Number() || !std::isfinite(c.Get_Number()) || std::abs(c.Get_Number()) > 1000000.0 ||
						(string(vector.first) == "sourceSubspecular" && c.Get_Number() < 0.0))
					{
						return reject(vector.first);
					}

					components[i] = static_cast<float>(c.Get_Number());
				}
			}

			if ((surface.sourceBgFlags & 8u) && !(surface.sourceBgFlags & 4u) && surface.sourceBgSubspecular.x <= 0.f)
			{
				return reject("specular texture has no selected source branch");
			}

			if (row.Find("sourceRimlight") && !readColor(row, "sourceRimlight", surface.sourceBgRimlight))
			{
				return reject("invalid source rimlight");
			}

			if (row.Find("sourceSpecularSaturation") &&
				!readNumber(row, "sourceSpecularSaturation", surface.sourceBgSpecularSaturation))
			{
				return reject("invalid source specular saturation");
			}

			const auto* spaces = row.Find("textureColorSpace");

			if (!spaces || !Has_ExactFields(*spaces, {"diffuse", "normal", "specular", "reflection"}))
			{
				return reject("invalid color spaces");
			}

			for (const char* key : {"diffuse", "normal", "specular", "reflection"})
			{
				string value;

				if (!readString(*spaces, key, value) || (value != "srgb" && value != "linear"))
				{
					return reject(key);
				}

				const string slot(key);

				if (slot == "normal" && value != "linear")
				{
					return reject("normal must be linear");
				}

				if (slot == "diffuse")
				{
					surface.diffuseSRGB = value == "srgb";
				}
				else if (slot == "specular")
				{
					surface.specularSRGB = value == "srgb";
				}
				else if (slot == "reflection")
				{
					surface.reflectionSRGB = value == "srgb";
				}
			}

			const auto texture = [&](const DATA_JSON_VALUE& object, const char* key, std::filesystem::path& output)
			{
				string value;

				if (!readString(object, key, value))
				{
					return false;
				}

				const std::filesystem::path relative(value);
				error_code ec;
				output = Resolve_RuntimePath(relative);
				return !relative.is_absolute() && !relative.has_root_path() && value.find(':') == string::npos &&
					   relative.extension() == L".dds" && !output.empty() && Is_InsideResourceRoot(output) &&
					   Is_RegularFile(output, ec) && !ec;
			};

			if (!texture(row, "diffuseTexture", material.surfaceDiffusePath) ||
				((surface.sourceBgFlags & 1u) && !texture(row, "normalTexture", material.surfaceNormalPath)) ||
				((surface.sourceBgFlags & 8u) && !texture(row, "specularTexture", material.surfaceSpecularPath)) ||
				((surface.sourceBgFlags & 16u) && !texture(row, "reflectionTexture", material.reflectionPath)))
			{
				return reject("missing selected source texture");
			}

			if ((surface.sourceBgFlags & 32768u) != 0u &&
				(!texture(row, "detailNormalTexture", material.detailNormalPath) ||
				 !readNumber(row, "detailNormalIntensity", surface.detailNormalIntensity) ||
				 !readNumber(row, "detailNormalTiling", surface.detailNormalTiling)))
			{
				return reject("detail normal");
			}

			if (const auto* baked = row.Find("bakedLighting"))
			{
				string space;

				if (!Has_BakedLightingFields(*baked) || !readString(*baked, "colorSpace", space) ||
					(space != "linear" && space != "srgb") ||
					!texture(*baked, "averageTexture", material.bakedAveragePath) ||
					!texture(*baked, "directionalTexture", material.bakedDirectionalPath))
				{
					return reject("invalid baked lighting");
				}

				surface.hasBakedLighting = true;
				surface.bakedLightingSRGB = space == "srgb";
			}

			if (const auto* emissive = row.Find("emissive"))
			{
				string colorSpace;
				const auto* flicker = emissive->Find("flicker");
				const auto* tiling = emissive->Find("uvTiling");

				// 판단 4-2. 이 재질 변형도 발광 텍스처의 색 공간과 색·세기, 깜박임 속도 및 2축 타일링을 함께 요구한다.
				// 일부 값만 읽힌 경우 다음 위상 설정을 적용하지 않는다.
				if (!Has_ExactFields(
						*emissive,
						{"texture", "color", "intensity", "uvTiling", "colorSpace", "flicker"}) ||
					!texture(*emissive, "texture", material.surfaceEmissivePath) ||
					!readColor(*emissive, "color", surface.emissiveColor) ||
					!readNumber(*emissive, "intensity", surface.emissiveIntensity) ||
					!readString(*emissive, "colorSpace", colorSpace) ||
					(colorSpace != "linear" && colorSpace != "srgb") || !flicker ||
					!Has_ExactFields(*flicker, {"minimum", "speed", "phaseOffset"}) ||
					!readNumber(*flicker, "minimum", surface.emissiveFlickerMinimum) ||
					!readNumber(*flicker, "speed", surface.emissiveFlickerSpeed) || !tiling || !tiling->Is_Array() ||
					tiling->Get_Array().size() != 2u)
				{
					return reject("invalid source emissive inputs");
				}

				const auto* phase = flicker->Find("phaseOffset");

				if (!phase || !phase->Is_Number() || !std::isfinite(phase->Get_Number()) ||
					std::abs(phase->Get_Number()) > (numeric_limits<float>::max)())
				{
					return reject("invalid emissive phase");
				}

				surface.emissivePhaseOffset = static_cast<float>(phase->Get_Number());
				float components[2]{};

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& component = tiling->Get_Array()[i];

					if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
						component.Get_Number() <= 0.0 || component.Get_Number() > (numeric_limits<float>::max)())
					{
						return reject("invalid emissive UV tiling");
					}

					components[i] = static_cast<float>(component.Get_Number());
				}

				surface.emissiveUVTiling = float2_t(components[0], components[1]);
				surface.emissiveSRGB = colorSpace == "srgb";
				surface.hasEmissive = true;
			}

			staged[assetId].push_back(std::move(material));
			continue;
		}

		if (!readString(row, "reflectionTexture", reflectionTexture))
		{
			m_Status = "Map material reflection texture is missing: " + assetId;
			return false;
		}

		if (family == "bg_seamless-specular_opa")
		{
			auto& surface = material.surface;
			surface.family = Engine::MODEL_SURFACE_FAMILY::SOURCE_SPECULAR_OPAQUE;

			const auto reject = [&](const char* reason)
			{
				m_Status = "Map source specular " + assetId + "/" + material.materialName + ": " + reason;
				return false;
			};
			unordered_set<string> fields = {
				"assetId",           "materialName",           "sourceMaterial",     "family",
				"textureColorSpace", "diffuseBrightness",      "normalIntensity",    "specularIntensity",
				"specularPower",     "reflectionIntensity",    "reflectionContrast", "reflectionTiling",
				"diffuseSaturation", "diffuseColor",           "specularColor",      "reflectionColor",
				"uvTiling",          "reflectionOriginOffset", "castsShadow",        "diffuseTexture",
				"normalTexture",     "specularTexture",        "reflectionTexture"};

			if (row.Find("bakedLighting"))
			{
				fields.insert("bakedLighting");
			}

			if (version->Get_Number() != 2.0 || !Has_MaterialFields(row, fields))
			{
				return reject("invalid fields or version");
			}

			const pair<const char*, float*> scalars[] = {
				{"diffuseBrightness", &surface.diffuseBrightness},
				{"normalIntensity", &surface.normalIntensity},
				{"specularIntensity", &surface.specularIntensity},
				{"specularPower", &surface.specularPower},
				{"reflectionIntensity", &surface.reflectionIntensity},
				{"reflectionContrast", &surface.reflectionContrast},
				{"reflectionTiling", &surface.reflectionTiling},
				{"diffuseSaturation", &surface.diffuseSaturation}};

			for (const auto& value : scalars)
			{
				if (!readNumber(row, value.first, *value.second))
				{
					return reject(value.first);
				}
			}

			if (surface.specularPower < 1.f || surface.reflectionTiling <= 0.f ||
				!readColor(row, "diffuseColor", surface.diffuseColor) ||
				!readColor(row, "specularColor", surface.specularColor) ||
				!readColor(row, "reflectionColor", surface.reflectionColor))
			{
				return reject("invalid surface values");
			}

			const auto* shadow = row.Find("castsShadow");

			if (!shadow || !shadow->Is_Boolean())
			{
				return reject("invalid castsShadow");
			}

			surface.castsShadow = shadow->Get_Boolean();

			const pair<const char*, float2_t*> vectors[] = {
				{"uvTiling", &surface.uvTiling},
				{"reflectionOriginOffset", &surface.reflectionOriginOffset}};

			for (const auto& vector : vectors)
			{
				const auto* value = row.Find(vector.first);

				if (!value || !value->Is_Array() || value->Get_Array().size() != 2u)
				{
					return reject(vector.first);
				}

				float components[2]{};

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& component = value->Get_Array()[i];

					if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
						std::abs(component.Get_Number()) > (numeric_limits<float>::max)())
					{
						return reject(vector.first);
					}

					components[i] = static_cast<float>(component.Get_Number());
				}

				*vector.second = float2_t(components[0], components[1]);
			}

			if (surface.uvTiling.x <= 0.f || surface.uvTiling.y <= 0.f)
			{
				return reject("non-positive UV tiling");
			}

			const auto* spaces = row.Find("textureColorSpace");

			if (!spaces || !Has_ExactFields(*spaces, {"diffuse", "normal", "specular", "reflection"}))
			{
				return reject("invalid color spaces");
			}

			for (const char* key : {"diffuse", "normal", "specular", "reflection"})
			{
				string value;

				if (!readString(*spaces, key, value) || (value != "srgb" && value != "linear"))
				{
					return reject(key);
				}

				const string slot(key);

				if (slot == "normal" && value != "linear")
				{
					return reject("normal must be linear");
				}

				if (slot == "diffuse")
				{
					surface.diffuseSRGB = value == "srgb";
				}
				else if (slot == "specular")
				{
					surface.specularSRGB = value == "srgb";
				}
				else if (slot == "reflection")
				{
					surface.reflectionSRGB = value == "srgb";
				}
			}

			const auto texture = [&](const DATA_JSON_VALUE& object, const char* key, std::filesystem::path& output)
			{
				string value;

				if (!readString(object, key, value))
				{
					return false;
				}

				const std::filesystem::path relative(value);
				error_code ec;
				output = Resolve_RuntimePath(relative);
				return !relative.is_absolute() && !relative.has_root_path() && value.find(':') == string::npos &&
					   relative.extension() == L".dds" && !output.empty() && Is_InsideResourceRoot(output) &&
					   Is_RegularFile(output, ec) && !ec;
			};

			if (!texture(row, "diffuseTexture", material.surfaceDiffusePath) ||
				!texture(row, "normalTexture", material.surfaceNormalPath) ||
				!texture(row, "specularTexture", material.surfaceSpecularPath) ||
				!texture(row, "reflectionTexture", material.reflectionPath))
			{
				return reject("missing or invalid texture");
			}

			if (const auto* baked = row.Find("bakedLighting"))
			{
				string space;

				if (!Has_BakedLightingFields(*baked) || !readString(*baked, "colorSpace", space) ||
					(space != "linear" && space != "srgb") ||
					!texture(*baked, "averageTexture", material.bakedAveragePath) ||
					!texture(*baked, "directionalTexture", material.bakedDirectionalPath))
				{
					return reject("invalid baked lighting");
				}

				surface.hasBakedLighting = true;
				surface.bakedLightingSRGB = space == "srgb";
			}

			staged[assetId].push_back(std::move(material));
			continue;
		}

		if (family == "bg_base_pbr_seamless_opa" || family == "bg_base_pbr_opa" || family == "bg_base_pbr_msk")
		{
			auto& pbr = material.surface;
			pbr.pbrAlphaMasked = family == "bg_base_pbr_msk";
			pbr.family = family == "bg_base_pbr_seamless_opa" ? Engine::MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE
															  : Engine::MODEL_SURFACE_FAMILY::PBR_OPAQUE;

			const auto reject = [&](const string& reason)
			{
				m_Status = "Map PBR material " + assetId + "/" + material.materialName + ": " + reason;
				return false;
			};
			unordered_set<string> pbrFields = {
				"assetId",
				"materialName",
				"sourceMaterial",
				"family",
				"textureColorSpace",
				"diffuseColor",
				"reflectionColor",
				"uvTiling",
				"reflectionOriginOffset",
				"diffuseBrightness",
				"normalIntensity",
				"reflectionIntensity",
				"reflectionContrast",
				"reflectionTiling",
				"diffuseSaturation",
				"detailNormalIntensity",
				"detailNormalTiling",
				"metallicIntensity",
				"metallicPower",
				"roughnessIntensity",
				"roughnessPower",
				"aoIntensity",
				"aoPower",
				"specularPBRIntensity",
				"nonmetallicBrightness",
				"metallicBrightness",
				"minimumRoughness",
				"vertexAlpha",
				"uvFixedNormal",
				"useWorldReflection",
				"castsShadow",
				"diffuseTexture",
				"normalTexture",
				"detailNormalTexture",
				"ormTexture",
				"reflectionTexture"};

			if (row.Find("bakedLighting"))
			{
				pbrFields.insert("bakedLighting");
			}

			if (row.Find("environment"))
			{
				pbrFields.insert("environment");
			}

			if (row.Find("emissive"))
			{
				pbrFields.insert("emissive");
			}

			if (version->Get_Number() != 2.0 || !Has_MaterialFields(row, pbrFields))
			{
				return reject("invalid version or fields");
			}

			const pair<const char*, float*> numbers[] = {
				{"diffuseBrightness", &pbr.diffuseBrightness},
				{"normalIntensity", &pbr.normalIntensity},
				{"reflectionIntensity", &pbr.reflectionIntensity},
				{"reflectionContrast", &pbr.reflectionContrast},
				{"reflectionTiling", &pbr.reflectionTiling},
				{"diffuseSaturation", &pbr.diffuseSaturation},
				{"detailNormalIntensity", &pbr.detailNormalIntensity},
				{"detailNormalTiling", &pbr.detailNormalTiling},
				{"metallicIntensity", &pbr.metallicIntensity},
				{"metallicPower", &pbr.metallicPower},
				{"roughnessIntensity", &pbr.roughnessIntensity},
				{"roughnessPower", &pbr.roughnessPower},
				{"aoIntensity", &pbr.aoIntensity},
				{"aoPower", &pbr.aoPower},
				{"specularPBRIntensity", &pbr.specularPBRIntensity},
				{"nonmetallicBrightness", &pbr.nonmetallicBrightness},
				{"metallicBrightness", &pbr.metallicBrightness},
				{"minimumRoughness", &pbr.minimumRoughness},
				{"vertexAlpha", &pbr.vertexAlpha},
			};

			for (const auto& number : numbers)
			{
				if (!readNumber(row, number.first, *number.second))
				{
					return reject(number.first);
				}
			}

			if (pbr.minimumRoughness <= 0.f || pbr.minimumRoughness > 1.f || pbr.vertexAlpha > 1.f ||
				pbr.detailNormalTiling <= 0.f || pbr.reflectionTiling <= 0.f ||
				!readColor(row, "diffuseColor", pbr.diffuseColor) ||
				!readColor(row, "reflectionColor", pbr.reflectionColor))
			{
				return reject("invalid scalar bounds or colors");
			}

			const pair<const char*, bool_t*> switches[] = {
				{"uvFixedNormal", &pbr.uvFixedNormal},
				{"useWorldReflection", &pbr.useWorldReflection},
				{"castsShadow", &pbr.castsShadow},
			};

			for (const auto& flag : switches)
			{
				const auto* value = row.Find(flag.first);

				if (!value || !value->Is_Boolean())
				{
					return reject(flag.first);
				}

				*flag.second = value->Get_Boolean();
			}

			const pair<const char*, float2_t*> vectors[] = {
				{"uvTiling", &pbr.uvTiling},
				{"reflectionOriginOffset", &pbr.reflectionOriginOffset}};

			for (const auto& vector : vectors)
			{
				const auto* value = row.Find(vector.first);

				if (!value || !value->Is_Array() || value->Get_Array().size() != 2u)
				{
					return reject(vector.first);
				}

				float components[2]{};

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& component = value->Get_Array()[i];

					if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
						std::abs(component.Get_Number()) > (numeric_limits<float>::max)())
					{
						return reject(vector.first);
					}

					components[i] = static_cast<float>(component.Get_Number());
				}

				*vector.second = float2_t(components[0], components[1]);
			}

			if (pbr.uvTiling.x <= 0.f || pbr.uvTiling.y <= 0.f)
			{
				return reject("non-positive UV tiling");
			}

			const auto* spaces = row.Find("textureColorSpace");

			if (!spaces || !Has_ExactFields(*spaces, {"diffuse", "normal", "detailNormal", "reflection", "orm"}))
			{
				return reject("invalid texture color spaces");
			}

			for (const char* key : {"diffuse", "normal", "detailNormal", "reflection", "orm"})
			{
				string value;

				if (!readString(*spaces, key, value) || (value != "srgb" && value != "linear"))
				{
					return reject(key);
				}

				const string slot(key);

				if ((slot == "normal" || slot == "detailNormal") && value != "linear")
				{
					return reject("normal must be linear");
				}

				if (slot == "diffuse")
				{
					pbr.diffuseSRGB = value == "srgb";
				}
				else if (slot == "reflection")
				{
					pbr.reflectionSRGB = value == "srgb";
				}
				else if (slot == "orm")
				{
					pbr.ormSRGB = value == "srgb";
				}
			}

			const pair<const char*, std::filesystem::path*> textures[] = {
				{"diffuseTexture", &material.surfaceDiffusePath},
				{"normalTexture", &material.surfaceNormalPath},
				{"detailNormalTexture", &material.detailNormalPath},
				{"ormTexture", &material.surfaceORMPath},
				{"reflectionTexture", &material.reflectionPath},
			};

			for (const auto& texture : textures)
			{
				string value;

				if (!readString(row, texture.first, value))
				{
					return reject(texture.first);
				}

				const std::filesystem::path relative(value);
				error_code ec;
				*texture.second = Resolve_RuntimePath(relative);

				if (relative.is_absolute() || relative.has_root_path() || value.find(':') != string::npos ||
					relative.extension() != L".dds" || texture.second->empty() ||
					!Is_InsideResourceRoot(*texture.second) || !Is_RegularFile(*texture.second, ec) || ec)
				{
					return reject(texture.first);
				}
			}

			const auto lightingTexture =
				[&](const DATA_JSON_VALUE& object, const char* field, std::filesystem::path& result)
			{
				string value;

				if (!readString(object, field, value))
				{
					return false;
				}

				const std::filesystem::path relative(value);
				error_code ec;
				result = Resolve_RuntimePath(relative);
				return !relative.is_absolute() && !relative.has_root_path() && value.find(':') == string::npos &&
					   relative.extension() == L".dds" && !result.empty() && Is_InsideResourceRoot(result) &&
					   Is_RegularFile(result, ec) && !ec;
			};

			if (const auto* baked = row.Find("bakedLighting"))
			{
				string space;

				if (!Has_BakedLightingFields(*baked) || !readString(*baked, "colorSpace", space) ||
					(space != "linear" && space != "srgb") ||
					!lightingTexture(*baked, "averageTexture", material.bakedAveragePath) ||
					!lightingTexture(*baked, "directionalTexture", material.bakedDirectionalPath))
				{
					return reject("invalid baked lighting texture inputs");
				}

				pbr.hasBakedLighting = true;
				pbr.bakedLightingSRGB = space == "srgb";
			}

			if (const auto* emissive = row.Find("emissive"))
			{
				string colorSpace;
				const auto* flicker = emissive->Find("flicker");
				const auto* tiling = emissive->Find("uvTiling");

				// 판단 4-1. PBR 발광은 조명 텍스처·색·색 공간, 깜박임 최소/속도와 두 축의 UV 반복값을 같은 자료에서 읽는다.
				// 잘못된 구조에는 위상 보정을 적용하지 않는다.
				if (!Has_ExactFields(
						*emissive,
						{"texture", "color", "intensity", "uvTiling", "colorSpace", "flicker"}) ||
					!lightingTexture(*emissive, "texture", material.surfaceEmissivePath) ||
					!readColor(*emissive, "color", pbr.emissiveColor) ||
					!readNumber(*emissive, "intensity", pbr.emissiveIntensity) ||
					!readString(*emissive, "colorSpace", colorSpace) ||
					(colorSpace != "linear" && colorSpace != "srgb") || !flicker ||
					!(Has_ExactFields(*flicker, {"minimum", "speed", "phaseOffset"}) ||
					  Has_ExactFields(*flicker, {"minimum", "speed", "phaseOffset", "mode"})) ||
					!readNumber(*flicker, "minimum", pbr.emissiveFlickerMinimum) || pbr.emissiveFlickerMinimum > 1.f ||
					!readNumber(*flicker, "speed", pbr.emissiveFlickerSpeed) || !tiling || !tiling->Is_Array() ||
					tiling->Get_Array().size() != 2u)
				{
					return reject("invalid source emissive inputs");
				}

				const auto* phase = flicker->Find("phaseOffset");

				if (!phase || !phase->Is_Number() || !std::isfinite(phase->Get_Number()) ||
					std::abs(phase->Get_Number()) > (numeric_limits<float>::max)())
				{
					return reject("invalid emissive phase");
				}

				pbr.emissivePhaseOffset = static_cast<float>(phase->Get_Number());

				// PBR zero-initialized/old descriptors keep the historical nested flicker.
				// Value 3 is PBR-only steady emission; BG values 0/1/2 are unchanged.
				if (flicker->Find("mode"))
				{
					string mode;

					if (!readString(*flicker, "mode", mode) || (mode != "none" && mode != "nested"))
					{
						return reject("invalid PBR emissive mode");
					}

					if (mode == "none")
					{
						if (pbr.emissiveFlickerMinimum != 0.f || pbr.emissiveFlickerSpeed != 0.f ||
							pbr.emissivePhaseOffset != 0.f)
						{
							return reject("steady PBR emissive has phase inputs");
						}

						pbr.sourceBgFlicker = 3u;
					}
				}

				float components[2]{};

				for (size_t i = 0; i < 2u; ++i)
				{
					const auto& component = tiling->Get_Array()[i];

					if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
						component.Get_Number() <= 0.0 || component.Get_Number() > (numeric_limits<float>::max)())
					{
						return reject("invalid emissive UV tiling");
					}

					components[i] = static_cast<float>(component.Get_Number());
				}

				pbr.emissiveUVTiling = float2_t(components[0], components[1]);
				pbr.emissiveSRGB = colorSpace == "srgb";
				pbr.hasEmissive = true;
			}

			if (const auto* environment = row.Find("environment"))
			{
				unordered_set<string> environmentFields = {"cubeTexture", "brdfTexture", "color", "rotation"};

				if (environment->Find("sourceIndirect"))
				{
					environmentFields.insert("sourceIndirect");
				}

				if (environment->Find("legacyEnabled"))
				{
					environmentFields.insert("legacyEnabled");
				}

				if (!Has_ExactFields(*environment, environmentFields) ||
					!lightingTexture(*environment, "cubeTexture", material.environmentCubePath) ||
					!lightingTexture(*environment, "brdfTexture", material.environmentBRDFPath) ||
					!readColor(*environment, "color", pbr.environmentColor))
				{
					return reject("invalid environment cube inputs");
				}

				const auto* rotation = environment->Find("rotation");

				if (!rotation || !rotation->Is_Array() || rotation->Get_Array().size() != 2u)
				{
					return reject("invalid environment rotation");
				}

				float components[2]{};

				for (size_t i = 0; i < 2; ++i)
				{
					const auto& component = rotation->Get_Array()[i];

					if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
						std::abs(component.Get_Number()) > 1.0)
					{
						return reject("invalid environment rotation component");
					}

					components[i] = static_cast<float>(component.Get_Number());
				}

				if (std::abs(components[0] * components[0] + components[1] * components[1] - 1.f) > 0.0001f)
				{
					return reject("environment rotation must be unit length");
				}

				pbr.environmentRotation = float2_t(components[0], components[1]);
				pbr.hasEnvironmentCube = true;

				if (const auto* legacy = environment->Find("legacyEnabled"))
				{
					if (!legacy->Is_Boolean())
					{
						return reject("invalid environment legacyEnabled");
					}

					pbr.environmentLegacyEnabled = legacy->Get_Boolean();

					if (!pbr.environmentLegacyEnabled && !environment->Find("sourceIndirect"))
					{
						return reject("disabled legacy environment requires source indirect inputs");
					}
				}

				if (const auto* indirect = environment->Find("sourceIndirect"))
				{
					string model;

					if (!Has_ExactFields(
							*indirect,
							{"model",
							 "cubeTexture",
							 "brdfTexture",
							 "color",
							 "rotation",
							 "packedSH",
							 "upperSkyColor",
							 "lowerSkyColor",
							 "ambientAndSkyFactor"}) ||
						!readString(*indirect, "model", model) || model != "UE3_NATIVE_PBR" ||
						!lightingTexture(*indirect, "cubeTexture", material.sourceIndirectCubePath) ||
						!lightingTexture(*indirect, "brdfTexture", material.sourceIndirectBRDFPath) ||
						!readColor(*indirect, "color", pbr.sourceIndirectColor))
					{
						return reject("invalid source indirect model, textures, color or fields");
					}

					const auto readComponents =
						[](const DATA_JSON_VALUE* value, size_t count, double minimum, double maximum, float* result)
					{
						if (!value || !value->Is_Array() || value->Get_Array().size() != count)
						{
							return false;
						}

						for (size_t i = 0u; i < count; ++i)
						{
							const auto& component = value->Get_Array()[i];

							if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
								component.Get_Number() < minimum || component.Get_Number() > maximum)
							{
								return false;
							}

							result[i] = static_cast<float>(component.Get_Number());
						}

						return true;
					};
					float nativeRotation[2]{};

					if (!readComponents(indirect->Find("rotation"), 2u, -1.0, 1.0, nativeRotation) ||
						std::abs(nativeRotation[0] * nativeRotation[0] + nativeRotation[1] * nativeRotation[1] - 1.f) >
							0.0001f)
					{
						return reject("invalid source indirect rotation");
					}

					pbr.sourceIndirectRotation = float2_t(nativeRotation[0], nativeRotation[1]);

					const auto* packedSH = indirect->Find("packedSH");

					if (!packedSH || !packedSH->Is_Array() ||
						packedSH->Get_Array().size() != pbr.sourceIndirectSH.size())
					{
						return reject("invalid source indirect SH row count");
					}

					for (size_t rowIndex = 0u; rowIndex < pbr.sourceIndirectSH.size(); ++rowIndex)
					{
						float values[4]{};

						if (!readComponents(&packedSH->Get_Array()[rowIndex], 4u, -64.0, 64.0, values))
						{
							return reject("invalid source indirect SH component");
						}

						pbr.sourceIndirectSH[rowIndex] = float4_t(values[0], values[1], values[2], values[3]);
					}

					if (packedSH->Get_Array()[6].Get_Array()[3].Get_Number() != 1.0)
					{
						return reject("source indirect SH reserved w must be one");
					}

					float upper[3]{}, lower[3]{}, ambient[4]{};

					if (!readComponents(indirect->Find("upperSkyColor"), 3u, 0.0, 64.0, upper) ||
						!readComponents(indirect->Find("lowerSkyColor"), 3u, 0.0, 64.0, lower) ||
						!readComponents(indirect->Find("ambientAndSkyFactor"), 4u, 0.0, 64.0, ambient) ||
						indirect->Find("ambientAndSkyFactor")->Get_Array()[3].Get_Number() > 4.0)
					{
						return reject("invalid source indirect sky or ambient factor");
					}

					pbr.sourceUpperSkyColor = float3_t(upper[0], upper[1], upper[2]);
					pbr.sourceLowerSkyColor = float3_t(lower[0], lower[1], lower[2]);
					pbr.sourceAmbientAndSkyFactor = float4_t(ambient[0], ambient[1], ambient[2], ambient[3]);
					pbr.hasSourceIndirect = true;
				}
			}

			staged[assetId].push_back(std::move(material));
			continue;
		}

		unordered_set<string> fields = {
			"assetId",
			"materialName",
			"sourceMaterial",
			"family",
			"diffuseBrightness",
			"normalIntensity",
			"specularIntensity",
			"specularPower",
			"reflectionIntensity",
			"reflectionContrast",
			"diffuseColor",
			"specularColor",
			"reflectionColor",
			"reflectionTexture",
			"textureColorSpace"};
		auto& surface = material.surface;

		if (family == "bg_seamless-specular_msk")
		{
			surface.family = Engine::MODEL_SURFACE_FAMILY::SPECULAR_TEXTURE_REFLECTION;
			fields.insert("reflectionTiling");

			if (!readNumber(row, "reflectionTiling", surface.reflectionTiling) || surface.reflectionTiling <= 0.f)
			{
				m_Status = "Map material reflection tiling is invalid: " + assetId;
				return false;
			}
		}
		else if (family == "bg_base_msk")
		{
			surface.family = Engine::MODEL_SURFACE_FAMILY::DIFFUSE_SPECULAR_REFLECTION;
			fields.insert("diffuseSaturation");

			if (!readNumber(row, "diffuseSaturation", surface.diffuseSaturation))
			{
				m_Status = "Map material diffuse saturation is invalid: " + assetId;
				return false;
			}
		}
		else
		{
			m_Status = "Map material family is unsupported: " + family;
			return false;
		}

		// 판단 4-2. 재질 행에 지정한 필드만 있어야 하며 법선·반사광·반사 강도와 대비·색을 실제 자료형으로 읽어야 한다.
		// 실패하면 해당 자산 ID를 남겨 잘못된 덮어쓰기를 식별한다.
		if (!Has_MaterialFields(row, fields) || !readNumber(row, "diffuseBrightness", surface.diffuseBrightness) ||
			!readNumber(row, "normalIntensity", surface.normalIntensity) ||
			!readNumber(row, "specularIntensity", surface.specularIntensity) ||
			!readNumber(row, "specularPower", surface.specularPower) || surface.specularPower < 1.f ||
			!readNumber(row, "reflectionIntensity", surface.reflectionIntensity) ||
			!readNumber(row, "reflectionContrast", surface.reflectionContrast) ||
			!readColor(row, "diffuseColor", surface.diffuseColor) ||
			!readColor(row, "specularColor", surface.specularColor) ||
			!readColor(row, "reflectionColor", surface.reflectionColor))
		{
			m_Status = "Map material fields or numeric inputs are invalid: " + assetId;
			return false;
		}

		const auto* colorSpace = row.Find("textureColorSpace");

		if (!colorSpace || !Has_ExactFields(*colorSpace, {"diffuse", "specular", "reflection"}))
		{
			m_Status = "Map material texture color spaces are invalid: " + assetId;
			return false;
		}

		const auto readColorSpace = [&readString, &colorSpace](const char* key, bool_t& result)
		{
			string value;

			if (!readString(*colorSpace, key, value) || (value != "srgb" && value != "linear"))
			{
				return false;
			}

			result = value == "srgb";
			return true;
		};
		const std::filesystem::path relative(reflectionTexture);
		error_code reflectionError;
		material.reflectionPath = Resolve_RuntimePath(relative);

		if (!readColorSpace("diffuse", surface.diffuseSRGB) || !readColorSpace("specular", surface.specularSRGB) ||
			!readColorSpace("reflection", surface.reflectionSRGB) || relative.is_absolute() ||
			relative.has_root_path() || reflectionTexture.find(':') != string::npos ||
			relative.extension() != L".dds" || material.reflectionPath.empty() ||
			!Is_InsideResourceRoot(material.reflectionPath) ||
			!Is_RegularFile(material.reflectionPath, reflectionError) || reflectionError)
		{
			m_Status = "Map material reflection path or color space is invalid: " + assetId;
			return false;
		}

		staged[assetId].push_back(std::move(material));
	}

	unordered_map<string, MAP_PLACEMENT_WIND> stagedWind;

	if (!windRows.Open(root.Find("placementWind"), 65536u) || (windRows.Is_Present() && version->Get_Number() != 2.0))
	{
		m_Status = "Invalid map material placementWind array";
		return false;
	}

	if (windRows.Is_Present())
	{
		stagedWind.reserve(windRows.Get_Count());

		for (size_t index = 0; index < windRows.Get_Count(); ++index)
		{
			const auto* pRow = windRows.Read_Row(index);

			if (!pRow)
			{
				return false;
			}

			const auto& row = *pRow;
			MAP_PLACEMENT_WIND wind;
			string sourceId;
			const auto readVector = [&](const char* name, float* values, size_t count)
			{
				const auto* vector = row.Find(name);

				if (!vector || !vector->Is_Array() || vector->Get_Array().size() != count)
				{
					return false;
				}

				for (size_t i = 0; i < count; ++i)
				{
					const auto& value = vector->Get_Array()[i];

					if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || std::abs(value.Get_Number()) > 1e8)
					{
						return false;
					}

					values[i] = static_cast<float>(value.Get_Number());
				}

				return true;
			};
			float owner[3]{}, bounds[4]{};

			if (!Has_ExactFields(
					row,
					{"sourcePlacementId", "assetId", "actorPositionSourceCm", "objectDimensionsAndRadiusSourceCm"}) ||
				!readString(row, "sourcePlacementId", sourceId) ||
				!Is_ValidDisplayText(sourceId, MAX_EVIDENCE_LENGTH) || !readString(row, "assetId", wind.assetId) ||
				!staged.contains(wind.assetId) || !readVector("actorPositionSourceCm", owner, 3) ||
				!readVector("objectDimensionsAndRadiusSourceCm", bounds, 4) || bounds[0] < 0.f || bounds[1] < 0.f ||
				bounds[2] < 0.f || bounds[3] <= 0.f)
			{
				m_Status = "Invalid placement wind inputs: " + sourceId;
				return false;
			}

			const auto& materials = staged.at(wind.assetId);

			if (std::none_of(
					materials.begin(),
					materials.end(),
					[](const auto& material)
					{
						return material.surface.sourceFoliageWind;
					}))
			{
				m_Status = "Placement wind has no source-wind material: " + sourceId;
				return false;
			}

			wind.inputs.actorPositionSourceCm = float4_t(owner[0], owner[1], owner[2], 1.f);
			wind.inputs.objectDimensionsAndRadiusSourceCm = float4_t(bounds[0], bounds[1], bounds[2], bounds[3]);

			// 판단 5. stagedWind의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!stagedWind.emplace(sourceId, std::move(wind)).second)
			{
				m_Status = "Duplicate placement wind source ID: " + sourceId;
				return false;
			}
		}
	}

	unordered_map<string, MAP_PLACEMENT_LIGHTING> stagedLighting;

	if (!lightRows.Open(root.Find("placementLighting"), 65536u) ||
		(lightRows.Is_Present() && version->Get_Number() != 2.0))
	{
		m_Status = "Invalid map material placementLighting array";
		return false;
	}

	if (lightRows.Is_Present())
	{
		stagedLighting.reserve(lightRows.Get_Count());

		for (size_t index = 0; index < lightRows.Get_Count(); ++index)
		{
			const auto* pRow = lightRows.Read_Row(index);

			if (!pRow)
			{
				return false;
			}

			const auto& row = *pRow;
			MAP_PLACEMENT_LIGHTING lighting;
			string sourceId;
			const auto readVector = [&](const char* name, float* values, size_t count)
			{
				const auto* vector = row.Find(name);

				if (!vector || !vector->Is_Array() || vector->Get_Array().size() != count)
				{
					return false;
				}

				for (size_t i = 0; i < count; ++i)
				{
					const auto& value = vector->Get_Array()[i];

					if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() < 0.0 ||
						value.Get_Number() > (numeric_limits<float>::max)())
					{
						return false;
					}

					values[i] = static_cast<float>(value.Get_Number());
				}

				return true;
			};
			float scale[2]{}, bias[2]{}, average[3]{}, directional[3]{};
			const bool hasShadowScale = row.Find("shadowCoordinateScale") != nullptr;
			const bool hasShadowBias = row.Find("shadowCoordinateBias") != nullptr;

			// 먼저 필수 키 이름을 확인해 오타를 값 범위 오류와 구별한다.
			const size_t fieldCount = 6u + hasShadowScale + hasShadowBias;

			if (!row.Is_Object() || row.Get_Object().size() != fieldCount || !row.Find("sourcePlacementId") ||
				!row.Find("assetId") || !row.Find("coordinateScale") || !row.Find("coordinateBias") ||
				!row.Find("averageScale") || !row.Find("directionalScale") ||
				!readString(row, "sourcePlacementId", sourceId) ||
				!Is_ValidDisplayText(sourceId, MAX_EVIDENCE_LENGTH) || !readString(row, "assetId", lighting.assetId) ||
				!staged.contains(lighting.assetId) || !readVector("coordinateScale", scale, 2) ||
				!readVector("coordinateBias", bias, 2) || !readVector("averageScale", average, 3) ||
				!readVector("directionalScale", directional, 3) || scale[0] <= 0.f || scale[1] <= 0.f ||
				scale[0] + bias[0] > 1.00001f || scale[1] + bias[1] > 1.00001f)
			{
				m_Status = "Invalid placement lighting row: " + sourceId;
				return false;
			}

			const auto& materials = staged.at(lighting.assetId);

			if (std::none_of(
					materials.begin(),
					materials.end(),
					[](const auto& material)
					{
						return material.surface.hasBakedLighting;
					}))
			{
				m_Status = "Placement lighting has no baked material: " + sourceId;
				return false;
			}

			const bool materialHasShadow = std::any_of(
				materials.begin(),
				materials.end(),
				[](const auto& material)
				{
					return material.surface.hasStaticShadow;
				});
			float shadowScale[2]{}, shadowBias[2]{};

			if (hasShadowScale != hasShadowBias || materialHasShadow != hasShadowScale ||
				(hasShadowScale && (!readVector("shadowCoordinateScale", shadowScale, 2) ||
									!readVector("shadowCoordinateBias", shadowBias, 2) || shadowScale[0] <= 0.f ||
									shadowScale[1] <= 0.f || shadowScale[0] + shadowBias[0] > 1.00001f ||
									shadowScale[1] + shadowBias[1] > 1.00001f)))
			{
				m_Status = "Invalid static shadow placement coordinates: " + sourceId;
				return false;
			}

			lighting.inputs.shadowScaleBias = float4_t(shadowScale[0], shadowScale[1], shadowBias[0], shadowBias[1]);
			lighting.inputs.scaleBias = float4_t(scale[0], scale[1], bias[0], bias[1]);
			lighting.inputs.averageScale = float4_t(average[0], average[1], average[2], 1.f);
			lighting.inputs.directionalScale = float4_t(directional[0], directional[1], directional[2], 0.f);

			if (!stagedLighting.emplace(sourceId, std::move(lighting)).second)
			{
				m_Status = "Duplicate placement lighting source ID: " + sourceId;
				return false;
			}
		}
	}

	if (pDocument && !pDocument->Is_Complete())
	{
		return false;
	}

	for (auto& entry : m_Data->entries)
	{
		const auto found = staged.find(entry.id);

		// 판단 6. found가 staged의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (found != staged.end())
		{
			// A mixed model queues shadows if any slot can cast; each draw still
			// checks its own immutable material policy.
			entry.renderProfile.castsShadow = std::any_of(
				found->second.begin(),
				found->second.end(),
				[](const auto& row)
				{
					return row.hasDiffuseAddressU || row.surface.castsShadow;
				});
			entry.materialOverrides = std::move(found->second);
		}
	}

	m_Data->placementLighting = std::move(stagedLighting);
	m_Data->placementWind = std::move(stagedWind);

	return true;
}

// 제품은 게시된 물 레이어만 읽는다. 저작 도구는 원문을 읽고 동일한 물 속성 검사를 거친다.
bool_t CMapAssetCatalog::Load_WaterPresentation(const string& areaId)
{
	m_Data->waterProfiles.clear();

	const bool loadBinary = m_SourceCatalogOverride.empty();
	const auto directory = loadBinary ? Get_MapDataRoot() : Get_MapAuthoringRoot() / L"Authoring" / areaId;
	const auto logicalPath = directory / (areaId + ".mapwater.json");
	const auto documentPath = loadBinary ? CRuntimeDocument::Get_MapLayerPath(logicalPath) : logicalPath;

	error_code error;
	const bool exists = std::filesystem::exists(documentPath, error);

	if (error)
	{
		m_Status = "Cannot check map water document: " + documentPath.string();
		return false;
	}

	if (!exists)
	{
		// 물을 그리는 자산이 없는 맵은 별도 문서를 게시하지 않아도 된다.
		for (const auto& entry : m_Data->entries)
		{
			if (entry.renderProfile.renderMode == MAP_ASSET_RENDER_MODE::WATER)
			{
				m_Status = "Map water document is missing for a WATER asset: " + documentPath.string();
				return false;
			}
		}

		return true;
	}

	DATA_JSON_VALUE root;

	if (loadBinary)
	{
		// 판단 1. CDataJson::Parse도 root를 사용하므로 먼저 Load_MapLayer의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CRuntimeDocument::Load_MapLayer(logicalPath, root))
		{
			m_Status = "Invalid map water binary: " + documentPath.string();
			return false;
		}
	}
	else
	{
		ifstream input(documentPath, std::ios::binary);

		if (!input)
		{
			m_Status = "Map water document could not be opened: " + documentPath.string();
			return false;
		}

		const string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
		string parseError;

		// 판단 2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!CDataJson::Parse(text, root, parseError) || !root.Is_Object())
		{
			m_Status = "Map water document parse failed: " + parseError;
			return false;
		}
	}

	const auto readNumber = [](const DATA_JSON_VALUE& owner, const char* key, float& outValue)
	{
		const DATA_JSON_VALUE* value = owner.Find(key);

		// 판단 3. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
		if (nullptr == value || !value->Is_Number() || !std::isfinite(value->Get_Number()))
		{
			return false;
		}

		outValue = static_cast<float>(value->Get_Number());
		return true;
	};
	const auto readString = [](const DATA_JSON_VALUE& owner, const char* key, string& outValue)
	{
		const DATA_JSON_VALUE* value = owner.Find(key);

		if (nullptr == value || !value->Is_String())
		{
			return false;
		}

		outValue = value->Get_String();
		return true;
	};
	const auto readVector = [](const DATA_JSON_VALUE& owner, const char* key, float4_t& outValue)
	{
		const DATA_JSON_VALUE* value = owner.Find(key);

		if (nullptr == value || !value->Is_Array() || 4u != value->Get_Array().size())
		{
			return false;
		}

		float components[4]{};

		for (size_t index = 0; index < 4u; ++index)
		{
			const DATA_JSON_VALUE& component = value->Get_Array()[index];

			if (!component.Is_Number() || !std::isfinite(component.Get_Number()))
			{
				return false;
			}

			components[index] = static_cast<float>(component.Get_Number());
		}

		outValue = float4_t(components[0], components[1], components[2], components[3]);
		return true;
	};

	string schema;
	string documentAreaId;
	const DATA_JSON_VALUE* version = root.Find("formatVersion");
	const DATA_JSON_VALUE* waters = root.Find("waters");

	if (!readString(root, "schema", schema) || schema != "lostark.map-water-presentation" || nullptr == version ||
		!version->Is_Number() || 1.0 != version->Get_Number() || !readString(root, "areaId", documentAreaId) ||
		documentAreaId != areaId || nullptr == waters || !waters->Is_Array() || waters->Get_Array().size() > 64u)
	{
		m_Status = "Map water document header is invalid: " + documentPath.string();
		return false;
	}

	unordered_map<string, MAP_ASSET_WATER_PROFILE> staged;

	// 판단 4. waters->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& row : waters->Get_Array())
	{
		if (!row.Is_Object())
		{
			m_Status = "Map water row is not an object";
			return false;
		}

		string assetId;
		MAP_ASSET_WATER_PROFILE profile{};

		// 판단 4-1. 물 표현은 재질·반사·거품 텍스처와 투명도·프레넬, 왜곡·법선 세기를 사용한다.
		// 반사색과 각 UV 타일링·패닝을 함께 읽지 못하면 그 물 문서를 거절한다.
		if (!readString(row, "assetId", assetId) || assetId.empty() ||
			!readString(row, "materialName", profile.materialName) || profile.materialName.empty() ||
			!readString(row, "detailNormalTexture", profile.detailNormalTexture) ||
			!readString(row, "reflectionTexture", profile.reflectionTexture) ||
			!readString(row, "foamTexture", profile.foamTexture) || !readNumber(row, "opacity", profile.opacity) ||
			!readNumber(row, "opacityPower", profile.opacityPower) ||
			!readNumber(row, "fresnelIntensity", profile.fresnelIntensity) ||
			!readNumber(row, "fresnelPower", profile.fresnelPower) ||
			!readNumber(row, "screenDistortionIntensity", profile.screenDistortionIntensity) ||
			!readNumber(row, "normalIntensity", profile.normalIntensity) ||
			!readNumber(row, "detailNormalIntensity", profile.detailNormalIntensity) ||
			!readNumber(row, "normalDistortionIntensity", profile.normalDistortionIntensity) ||
			!readNumber(row, "reflectionIntensity", profile.reflectionIntensity) ||
			!readNumber(row, "reflectionUv", profile.reflectionUv) ||
			!readNumber(row, "depthBias", profile.depthBias) ||
			!readNumber(row, "diffuseTiling", profile.diffuseTiling) ||
			!readVector(row, "diffuseColor", profile.diffuseColor) ||
			!readVector(row, "reflectionColor", profile.reflectionColor) ||
			!readVector(row, "normalTilingPanning", profile.normalTilingPanning) ||
			!readVector(row, "detailNormalTilingPanning", profile.detailNormalTilingPanning) ||
			!readVector(row, "reflectionTilingPanning", profile.reflectionTilingPanning))
		{
			m_Status = "Map water row is invalid in " + documentPath.string();
			return false;
		}

		// 판단 4-1. staged의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!staged.emplace(assetId, std::move(profile)).second)
		{
			m_Status = "Duplicate map water asset row: " + assetId;
			return false;
		}
	}

	/* Both directions, so neither a water asset without parameters nor a row
	   whose asset was never switched to WATER can pass unnoticed. */
	for (const MAP_ASSET_ENTRY& entry : m_Data->entries)
	{
		const bool_t isWater = MAP_ASSET_RENDER_MODE::WATER == entry.renderProfile.renderMode;
		const bool_t hasRow = staged.find(entry.id) != staged.end();

		if (isWater != hasRow && (isWater || hasRow))
		{
			m_Status = isWater ? "WATER asset has no map water row: " + entry.id
							   : "Map water row is not a WATER asset: " + entry.id;
			return false;
		}
	}

	m_Data->waterProfiles = std::move(staged);

	return true;
}
NS_END
