#include "StaticModelLowPoly.h"
#include "Engine_StdDefines.h"
#include "BinaryAsset/ModelDecoderRegistry.h"
#include "BinaryAsset/LowPolyModelBinary.h"
#include "BinaryAsset/BinaryReader.h"
#include "StaticModelLowPolyQuality.h"
#include "BinaryAsset/Winters/WFormatTypes.h"
#include "../ThirdPartyLib/meshoptimizer/meshoptimizer.h"
#include <bcrypt.h>
#include <cstring>
#include <numeric>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(Engine)

using namespace WintersFormat;

// Build가 전부 소유한 CPU 자료만 남긴다. UI 선택/CMesh/D3D/ImGui 포인터를 보관하지 않는다.
class CStaticModelLowPolyArtifact final
{
public:
	MODEL_ASSET_LOAD_DESC source;
	MODEL_ASSET_DATA expected;
	vector<uint8_t> bytes;
	string sourceSha256, outputSha256;
};

static constexpr uint64_t MaximumFileBytes = 128ull * 1024ull * 1024ull;
static constexpr uint64_t MaximumWorkingEstimateBytes = 512ull * 1024ull * 1024ull;
static constexpr size_t MaximumMeshVertices = 1024u * 1024u;
static constexpr size_t MaximumMeshIndices = 3u * 1024u * 1024u;

// 대표 호출 위치 · StaticModelLowPoly.cpp의 ReadBytes
// 저폴리 제작·저장 조건을 위반하면 전달받은 이유로 처리를 멈춰 불완전한 후보를 통과시키지 않는다.
static void Require(bool condition, const char* message)
{
	if (!condition)
	{
		throw runtime_error(message);
	}
}

// 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
// 선택적으로 전달된 atomic 취소 플래그를 읽는다. 플래그가 없는 호출은 계속 진행한다.
static bool Cancelled(const atomic_bool* cancel)
{
	return cancel && cancel->load(std::memory_order_acquire);
}

// 리소스 ID는 호출자가 준 경로를 유지하고 실제 I/O에만 Windows 확장 절대 경로를 쓴다.
// 모델 이름 뒤 임시 suffix가 붙으면 정상 설치된 260자 미만 원본도 MAX_PATH를 넘을 수 있다.
// 대표 호출 위치 · StaticModelLowPoly.cpp의 ReadBytes
static std::filesystem::path IoPath(const std::filesystem::path& path)
{
	return CBinaryReader::Win32IoPath(path);
}

// 대표 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
// 원본 사본의 검증·해시에 사용할 파일 내용을 바이트 배열로 읽는다.
static vector<uint8_t> ReadBytes(const std::filesystem::path& path)
{
	ifstream stream(IoPath(path), std::ios::binary | std::ios::ate);

	Require(bool(stream), "Cannot read the model file.");

	const std::streamoff length = stream.tellg();

	Require(length > 0 && uint64_t(length) <= MaximumFileBytes, "Model exceeds the 128 MiB authoring file limit.");
	vector<uint8_t> result(static_cast<size_t>(length));
	stream.seekg(0);
	Require(bool(stream.read(reinterpret_cast<char*>(result.data()), length)), "Model read was incomplete.");

	return result;
}

// 대표 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
// 입력 바이트 범위의 SHA-256을 계산해 원본·산출물의 내용이 바뀌었는지 대조할 digest를 반환한다.
static array<uint8_t, 32> Hash(span<const uint8_t> bytes)
{
	// 판단 1. Hash 호출 동안 BCrypt 알고리즘과 해시 핸들을 소유한다. 계산 중 실패해도 핸들을 역순으로 정리한다.
	// 사용 위치 · StaticModelLowPoly.cpp의 Hash.
	struct OWNER final
	{
		BCRYPT_ALG_HANDLE algorithm = nullptr;
		BCRYPT_HASH_HANDLE hash = nullptr;
		// 파일 해시 계산이 끝나거나 예외가 나면 생성된 BCrypt 해시와 알고리즘 핸들을 순서대로 닫는다.
		// 호출 위치 · StaticModelLowPoly.cpp의 Hash에서 생성한 지역 OWNER의 범위를 벗어나면 소멸자가 호출된다.
		~OWNER()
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
		"SHA256 initialization/update failed.");
	array<uint8_t, 32> digest{};

	Require(
		BCryptFinishHash(owner.hash, digest.data(), static_cast<ULONG>(digest.size()), 0u) >= 0,
		"SHA256 finish failed.");

	return digest;
}

// 대표 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
// 32바이트 digest를 16진 문자열로 바꿔 저장 기록과 진단에서 동일한 내용을 대조할 수 있게 한다.
static string Hex(const array<uint8_t, 32>& digest)
{
	constexpr char digits[] = "0123456789abcdef";
	string result;
	result.reserve(64u);

	// 판단 1. 32바이트 digest를 16진 문자열로 바꿔 저장 기록과 진단에서 동일한 내용을 대조할 수 있게 한다.
	for (uint8_t value : digest)
	{
		result += digits[value >> 4u];
		result += digits[value & 15u];
	}

	return result;
}

// offset에서 필요한 구조체 크기만큼 남아 있는지 확인한 뒤 파일의 값을 로컬 객체로 복사한다.
// 호출 위치 · StaticModelLowPoly.cpp의 Read_Layout.
template <class T> static T Read(span<const uint8_t> data, size_t offset)
{
	Require(offset <= data.size() && sizeof(T) <= data.size() - offset, "Truncated WModel structure.");
	T result{};
	std::memcpy(&result, data.data() + offset, sizeof(T));

	return result;
}

// 주요 사용 위치 · StaticModelLowPoly.cpp의 Read_Layout
// 원본 파일과 메시 섹션 헤더, 파일 내 범위를 함께 보관한다. 단순화할 입력 메시를 읽고 기존 데이터 배치를 검증할 때 사용한다.
struct SOURCE_LAYOUT final
{
	FILE_HEADER outer{}, meshFile{};
	MODEL_META_HEADER model{};
	array<MODEL_SECTION_DESC, 2> sections{};
	uint32_t meshSection = 0u;
	MESH_META_HEADER mesh{};
	vector<SUBMESH_DESC> rows;
	span<const uint8_t> meshBytes, vertexBytes;
	MESH_GEOMETRY_METADATA_V1 metadata{};
	bool hasMetadata = false;
};

// 제품 decoder 성공 뒤 생성기가 지원하는 원본 정적 container를 좁혀 검증한다.
// 이 offset 표는 원본 읽기에만 쓰며 새 순차 binary에 복사하지 않는다.
// 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
static SOURCE_LAYOUT Read_Layout(span<const uint8_t> bytes, const MODEL_ASSET_DATA& asset)
{
	SOURCE_LAYOUT result;
	result.outer = Read<FILE_HEADER>(bytes, 0u);
	result.model = Read<MODEL_META_HEADER>(bytes, sizeof(FILE_HEADER));
	Require(
		!asset.hasSkeleton && asset.animations.empty() && result.model.sectionCount == 2u &&
			result.model.animationCount == 0u && result.model.flags == 0u &&
			(result.outer.versionMinor == 0u || result.outer.versionMinor == 1u || result.outer.versionMinor == 2u ||
			 result.outer.versionMinor == 4u),
		"Only static WModel 1.0/1.1/1.2/1.4 packages with mesh and material sections are supported.");
	size_t expected = sizeof(MODEL_META_HEADER) + 2u * sizeof(MODEL_SECTION_DESC);
	bool meshFound = false, materialFound = false;

	// 판단 1. 제품 decoder 성공 뒤 생성기가 지원하는 원본 정적 container를 좁혀 검증한다.
	for (size_t sectionIndex = 0u; sectionIndex < result.sections.size(); ++sectionIndex)
	{
		auto& section = result.sections[sectionIndex];
		section = Read<MODEL_SECTION_DESC>(
			bytes,
			sizeof(FILE_HEADER) + sizeof(MODEL_META_HEADER) + sectionIndex * sizeof(MODEL_SECTION_DESC));
		Require(
			section.offset == expected && section.size != 0u && section.offset <= result.outer.contentSize &&
				section.size <= result.outer.contentSize - section.offset,
			"Non-canonical WModel section ranges.");
		expected += static_cast<size_t>(section.size);

		if (section.type == static_cast<uint32_t>(MODEL_SECTION_TYPE::MESH))
		{
			Require(!meshFound, "Duplicate mesh section.");
			meshFound = true;
			result.meshSection = static_cast<uint32_t>(sectionIndex);
			result.meshBytes = bytes.subspan(
				sizeof(FILE_HEADER) + static_cast<size_t>(section.offset),
				static_cast<size_t>(section.size));
		}
		else
		{
			Require(
				section.type == static_cast<uint32_t>(MODEL_SECTION_TYPE::MATERIAL) && !materialFound,
				"Unsupported or duplicate WModel section.");
			materialFound = true;
		}
	}

	Require(meshFound && materialFound && expected == result.outer.contentSize, "Unexpected WModel trailing data.");
	result.meshFile = Read<FILE_HEADER>(result.meshBytes, 0u);
	result.mesh = Read<MESH_META_HEADER>(result.meshBytes, sizeof(FILE_HEADER));
	Require(
		result.meshFile.versionMinor == result.outer.versionMinor && result.mesh.boneCount == 0u &&
			result.mesh.submeshCount == asset.meshes.size(),
		"Unsupported static WMSH layout.");

	const size_t tableEnd =
		sizeof(FILE_HEADER) + sizeof(MESH_META_HEADER) + size_t(result.mesh.submeshCount) * sizeof(SUBMESH_DESC);
	const uint64_t vertexBytes = uint64_t(result.mesh.totalVertexCount) * result.mesh.vertexStride;
	const uint64_t indexBytes = uint64_t(result.mesh.totalIndexCount) * result.mesh.indexStride;
	const uint64_t boundsBytes =
		result.mesh.hasBounding ? uint64_t(result.mesh.submeshCount) * sizeof(MESH_BOUNDS_V1) : 0u;

	Require(
		tableEnd <= result.meshBytes.size() &&
			vertexBytes + indexBytes + boundsBytes <= result.meshBytes.size() - tableEnd,
		"WMSH payload ranges overflow.");
	result.vertexBytes = result.meshBytes.subspan(tableEnd, static_cast<size_t>(vertexBytes));
	uint64_t vertexEnd = 0u, indexEnd = 0u;

	for (uint32_t meshIndex = 0u; meshIndex < result.mesh.submeshCount; ++meshIndex)
	{
		const auto row = Read<SUBMESH_DESC>(
			result.meshBytes,
			sizeof(FILE_HEADER) + sizeof(MESH_META_HEADER) + size_t(meshIndex) * sizeof(SUBMESH_DESC));
		const auto& mesh = asset.meshes[meshIndex];

		Require(
			row.vertexOffset == vertexEnd && row.indexOffset == indexEnd && row.vertexCount == mesh.vertices.size() &&
				row.indexCount == mesh.indices.size() && row.materialIndex == mesh.materialIndex &&
				mesh.vertexKind == MODEL_VERTEX_KIND::STATIC,
			"Non-canonical WMSH mesh ranges or decoder mismatch.");
		vertexEnd += uint64_t(row.vertexCount) * result.mesh.vertexStride;
		indexEnd += uint64_t(row.indexCount) * result.mesh.indexStride;
		result.rows.push_back(row);
	}

	Require(vertexEnd == vertexBytes && indexEnd == indexBytes, "WMSH aggregate range mismatch.");

	const size_t payloadEnd = tableEnd + static_cast<size_t>(vertexBytes + indexBytes + boundsBytes);
	result.hasMetadata = result.outer.versionMinor != 0u;
	Require(
		result.meshBytes.size() - payloadEnd == (result.hasMetadata ? sizeof(result.metadata) : 0u),
		"Unsupported WMSH metadata tail.");

	if (result.hasMetadata)
	{
		result.metadata = Read<MESH_GEOMETRY_METADATA_V1>(result.meshBytes, payloadEnd);
	}

	return result;
}

// 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
// 단순화 결과 메시의 실제 정점 범위를 측정해 저장할 경계 정보를 만든다.
static MESH_BOUNDS_V1 Bounds(const MODEL_MESH_DATA& mesh)
{
	Require(!mesh.vertices.empty(), "A compact mesh cannot be empty.");
	MESH_BOUNDS_V1 result{};
	const auto& first = mesh.vertices.front().vPosition;
	result.minimum[0] = result.maximum[0] = first.x;
	result.minimum[1] = result.maximum[1] = first.y;
	result.minimum[2] = result.maximum[2] = first.z;

	// 판단 1. 단순화 결과 메시의 실제 정점 범위를 측정해 저장할 경계 정보를 만든다.
	for (const auto& vertex : mesh.vertices)
	{
		const float lanes[3] = {vertex.vPosition.x, vertex.vPosition.y, vertex.vPosition.z};

		for (size_t axis = 0u; axis < 3u; ++axis)
		{
			result.minimum[axis] = (std::min)(result.minimum[axis], lanes[axis]);
			result.maximum[axis] = (std::max)(result.maximum[axis], lanes[axis]);
		}
	}

	for (size_t axis = 0u; axis < 3u; ++axis)
	{
		result.center[axis] = float((double(result.minimum[axis]) + result.maximum[axis]) * .5);
	}

	double radiusSquared = 0.;

	for (const auto& vertex : mesh.vertices)
	{
		const double x = double(vertex.vPosition.x) - result.center[0];
		const double y = double(vertex.vPosition.y) - result.center[1];
		const double z = double(vertex.vPosition.z) - result.center[2];
		radiusSquared = (std::max)(radiusSquared, x * x + y * y + z * z);
	}

	result.radius = float(std::sqrt(radiusSquared));
	Require(std::isfinite(result.radius), "Compact bounds overflow.");

	return result;
}

// 같은 원본 vertex 번호는 한 번만 복사한다. 위치·UV·법선과 원본 COLOR0 값을 바꾸지 않는다.
// submesh/material 경계를 넘지 않으며 새 vertex 번호만 compact IB로 치환한다.
// 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
static void Compact(MODEL_MESH_DATA& mesh, const vector<uint32_t>& selected)
{
	MODEL_MESH_DATA compact = mesh;
	compact.vertices.clear();
	compact.tangentHandedness.clear();
	compact.color0Rgba8.clear();
	compact.indices.clear();
	compact.embeddedBounds = {};
	vector<uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
	compact.indices.reserve(selected.size());

	for (uint32_t sourceIndex : selected)
	{
		Require(sourceIndex < mesh.vertices.size(), "Simplifier returned an invalid vertex index.");

		if (remap[sourceIndex] == UINT32_MAX)
		{
			remap[sourceIndex] = static_cast<uint32_t>(compact.vertices.size());
			compact.vertices.push_back(mesh.vertices[sourceIndex]);

			if (!mesh.tangentHandedness.empty())
			{
				compact.tangentHandedness.push_back(mesh.tangentHandedness[sourceIndex]);
			}

			if (mesh.hasColor0)
			{
				// 판단 1. WModel reader는 COLOR0를 side 배열에 둔다. CMesh가 GPU 정점에 넣는 같은 값을
				// 순차 binary의 packed 정점에도 복사한다. 채널이 없으면 원본 packed 값을 보존한다.
				compact.vertices.back().color0Rgba8 = mesh.color0Rgba8[sourceIndex];
				compact.color0Rgba8.push_back(mesh.color0Rgba8[sourceIndex]);
			}
		}

		compact.indices.push_back(remap[sourceIndex]);
	}

	mesh = std::move(compact);
}

// 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Build
// 원본 인덱스에서 목표 비율과 허용 오차를 만족할 후보 삼각형 목록을 만들고 속성 품질을 확인한다.
static vector<uint32_t> Simplify(
	const MODEL_MESH_DATA& mesh,
	const STATIC_MODEL_LOW_POLY_OPTIONS& options,
	STATIC_MODEL_LOW_POLY_MESH_REPORT& report,
	const atomic_bool* cancel)
{
	Require(
		!mesh.vertices.empty() && !mesh.indices.empty() && mesh.indices.size() % 3u == 0u &&
			mesh.vertices.size() <= MaximumMeshVertices && mesh.indices.size() <= MaximumMeshIndices,
		"Mesh is empty, non-triangular, or exceeds the authoring size bound.");
	Require(
		(!mesh.hasColor0 || mesh.color0Rgba8.size() == mesh.vertices.size()) &&
			(mesh.tangentHandedness.empty() || mesh.tangentHandedness.size() == mesh.vertices.size()),
		"Source vertex side channels are inconsistent.");
	report.sourceVertexCount = static_cast<uint32_t>(mesh.vertices.size());
	report.sourceIndexCount = static_cast<uint32_t>(mesh.indices.size());
	report.targetIndexCount =
		static_cast<uint32_t>((std::max)(3.0, std::floor(double(mesh.indices.size()) * options.targetRatio / 3.) * 3.));
	constexpr size_t attributeCount = 19u;

	// 판단 1. 저작용 오차를 명시적으로 받는다. 과거 보호 preview의 UV100/고정 .004 제한을 재포장하지 않는다.
	// UV seam은 기본 simplifier topology 규칙으로 보존하고 Permissive는 사용하지 않는다.
	// 열린 외곽의 모든 정점을 고정하면 P06은 오차를 크게 늘려도 index가 약50% 남았다.
	// 외곽은 일반 edge collapse에 맡기고 2% 초기 오차/normal/UV/color 비용으로 제한한다.
	// 이 오차는 화면 품질 보증이 아니며 원본/후보 미리보기와 실제 미달 수치를 함께 제공한다.
	constexpr array<float, attributeCount>
		weights{1.f, 1.f, 1.f, .25f, .25f, .25f, .25f, .25f, .25f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f};
	vector<array<float, attributeCount>> attributes(mesh.vertices.size());

	for (size_t index = 0u; index < mesh.vertices.size(); ++index)
	{
		const auto& v = mesh.vertices[index];
		const uint32_t color = mesh.hasColor0 ? mesh.color0Rgba8[index] : 0xffffffffu;
		attributes[index] = {
			v.vNormal.x,
			v.vNormal.y,
			v.vNormal.z,
			v.vTangent.x,
			v.vTangent.y,
			v.vTangent.z,
			v.vBinormal.x,
			v.vBinormal.y,
			v.vBinormal.z,
			v.vTexcoord.x,
			v.vTexcoord.y,
			v.vTexcoord1.x,
			v.vTexcoord1.y,
			v.vTexcoord2.x,
			v.vTexcoord2.y,
			float(color & 255u) / 255.f,
			float((color >> 8u) & 255u) / 255.f,
			float((color >> 16u) & 255u) / 255.f,
			float((color >> 24u) & 255u) / 255.f};
		Require(
			std::isfinite(v.vPosition.x) && std::isfinite(v.vPosition.y) && std::isfinite(v.vPosition.z) &&
				std::all_of(
					attributes[index].begin(),
					attributes[index].end(),
					[](float value)
					{
						return std::isfinite(value);
					}),
			"Source geometry has non-finite channels.");
	}

	Require(
		std::all_of(
			mesh.indices.begin(),
			mesh.indices.end(),
			[&](uint32_t value)
			{
				return value < mesh.vertices.size();
			}),
		"Source index exceeds its mesh.");

	// 판단 2. 참조 BVH/UV incident는 네 번의 제한된 재시도 전체에서 재사용한다.
	// 새 면의 방향·보간·미분이나 대응이 불확실하면 원본 index를 반환하고 byte/재질은 그대로 둔다.
	StaticLowPolyQuality::REFERENCE quality(mesh, options.maxRelativeError, cancel);

	if (!quality.Ready())
	{
		report.relativeError = 0.f;
		report.status = "quality-v1:source-fallback:source-quality-budget-or-invalid";
		return mesh.indices;
	}

	vector<uint32_t> selected(mesh.indices.size());
	const array<float, 4> retries{
		options.targetRatio,
		(std::max)(options.targetRatio, .25f),
		(std::max)(options.targetRatio, .5f),
		(std::max)(options.targetRatio, .75f)};
	string lastReason;
	float previousRatio = -1.f;

	for (size_t attempt = 0u; attempt < retries.size(); ++attempt)
	{
		if (StaticLowPolyQuality::Cancelled(cancel))
		{
			return mesh.indices;
		}

		const float ratio = retries[attempt];

		if (ratio <= previousRatio)
		{
			continue;
		}

		previousRatio = ratio;

		const size_t target =
			static_cast<size_t>((std::max)(3.0, std::floor(double(mesh.indices.size()) * ratio / 3.) * 3.));

		selected.resize(mesh.indices.size());

		const float errorLimit = options.maxRelativeError * std::pow(.5f, static_cast<float>(attempt));
		const size_t count = meshopt_simplifyWithAttributes(
			selected.data(),
			mesh.indices.data(),
			mesh.indices.size(),
			&mesh.vertices.front().vPosition.x,
			mesh.vertices.size(),
			sizeof(VTXMESH),
			attributes.front().data(),
			sizeof(attributes.front()),
			weights.data(),
			attributeCount,
			nullptr,
			target,
			errorLimit,
			0u,
			&report.relativeError);

		Require(
			count != 0u && count <= mesh.indices.size() && count % 3u == 0u && std::isfinite(report.relativeError) &&
				report.relativeError >= 0.f,
			"Simplifier produced an invalid result.");
		selected.resize(count);

		if (quality.Accept(selected, lastReason))
		{
			report.status = count >= mesh.indices.size() ? "quality-v1:no-reduction"
							: attempt == 0u              ? "quality-v1:accepted"
														 : "quality-v1:retry-accepted";
			return selected;
		}
	}

	report.relativeError = 0.f;
	report.status = "quality-v1:source-fallback:" + lastReason;

	return mesh.indices;
}

// 호출 위치 · StaticModelLowPoly.cpp의 Validate_Decoded
// 두 재질이 가리키는 텍스처 경로를 대조해 인코딩·재디코딩 과정에서 바인딩이 달라졌는지 검사한다.
static bool SameTexturePaths(const MODEL_MATERIAL_DATA& a, const MODEL_MATERIAL_DATA& b)
{
	// 판단 1. 두 재질이 가리키는 텍스처 경로를 대조해 인코딩·재디코딩 과정에서 바인딩이 달라졌는지 검사한다.
	for (size_t index = 0u; index < a.sourceCharacterTextures.size(); ++index)
	{
		if (a.sourceCharacterTextures[index].path != b.sourceCharacterTextures[index].path)
		{
			return false;
		}
	}

	return a.diffusePath == b.diffusePath && a.normalPath == b.normalPath && a.specularPath == b.specularPath &&
		   a.emissivePath == b.emissivePath && a.opacityPath == b.opacityPath && a.ormPath == b.ormPath &&
		   a.metallicPath == b.metallicPath && a.roughnessPath == b.roughnessPath &&
		   a.ambientOcclusionPath == b.ambientOcclusionPath && a.colorMaskPath == b.colorMaskPath &&
		   a.surfaceSpecularPath == b.surfaceSpecularPath && a.reflectionPath == b.reflectionPath &&
		   a.surfaceDiffusePath == b.surfaceDiffusePath && a.surfaceNormalPath == b.surfaceNormalPath &&
		   a.overlayDiffusePath == b.overlayDiffusePath && a.overlayNormalPath == b.overlayNormalPath &&
		   a.detailNormalPath == b.detailNormalPath && a.surfaceORMPath == b.surfaceORMPath &&
		   a.sourceFoliageMaskPath == b.sourceFoliageMaskPath && a.sourceSpecialMaskPath == b.sourceSpecialMaskPath &&
		   a.sourceBlendDiffuseGPath == b.sourceBlendDiffuseGPath &&
		   a.sourceBlendDiffuseBPath == b.sourceBlendDiffuseBPath &&
		   a.sourceBlendNormalGPath == b.sourceBlendNormalGPath &&
		   a.sourceBlendNormalBPath == b.sourceBlendNormalBPath && a.surfaceEmissivePath == b.surfaceEmissivePath &&
		   a.bakedAveragePath == b.bakedAveragePath && a.bakedDirectionalPath == b.bakedDirectionalPath &&
		   a.staticShadowPath == b.staticShadowPath && a.environmentCubePath == b.environmentCubePath &&
		   a.environmentBRDFPath == b.environmentBRDFPath && a.sourceIndirectCubePath == b.sourceIndirectCubePath &&
		   a.sourceIndirectBRDFPath == b.sourceIndirectBRDFPath &&
		   a.sourceLandscapeTextures.diffuse == b.sourceLandscapeTextures.diffuse &&
		   a.sourceLandscapeTextures.normal == b.sourceLandscapeTextures.normal &&
		   a.sourceLandscapeTextures.weightmaps == b.sourceLandscapeTextures.weightmaps &&
		   a.sourceLandscapeTextures.heightmap == b.sourceLandscapeTextures.heightmap;
}

// 두 레코드 배열의 길이와 내용을 비교해 저폴리 파일 왕복 후 보존해야 할 입력이 같은지 확인한다.
// 호출 위치 · StaticModelLowPoly.cpp의 Validate_Decoded
template <class T> static bool SameRecords(const vector<T>& a, const vector<T>& b)
{
	return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

// 호출 위치 · StaticModelLowPoly.cpp의 CStaticModelLowPoly::Save
// 저장 후보를 다시 읽은 actual과 expected의 메시·재질·기하 값을 대조해 파일로 내보내기 전에 왕복 결과를 검증한다.
static void Validate_Decoded(const MODEL_ASSET_DATA& actual, const MODEL_ASSET_DATA& expected)
{
	Require(
		!actual.hasSkeleton && actual.animations.empty() && actual.meshes.size() == expected.meshes.size() &&
			actual.materials.size() == expected.materials.size(),
		"Low-poly binary decode changed the model structure.");

	// 판단 1. 저장 후보를 다시 읽은 actual과 expected의 메시·재질·기하 값을 대조해 파일로 내보내기 전에 왕복 결과를 검증한다.
	for (size_t index = 0u; index < expected.meshes.size(); ++index)
	{
		const auto& a = actual.meshes[index];
		const auto& e = expected.meshes[index];

		Require(
			a.name == e.name && a.materialIndex == e.materialIndex && a.vertexKind == e.vertexKind &&
				a.hasColor0 == e.hasColor0 && a.hasTexcoord1 == e.hasTexcoord1 && a.hasTexcoord2 == e.hasTexcoord2 &&
				SameRecords(a.vertices, e.vertices) && a.indices == e.indices &&
				a.tangentHandedness == e.tangentHandedness && a.color0Rgba8 == e.color0Rgba8,
			"Low-poly binary decode did not preserve the compact source records/indices.");

		const auto& bounds = a.embeddedBounds;
		const auto& expectedBounds = e.embeddedBounds;

		Require(
			bounds.present == expectedBounds.present && bounds.minimum.x == expectedBounds.minimum.x &&
				bounds.minimum.y == expectedBounds.minimum.y && bounds.minimum.z == expectedBounds.minimum.z &&
				bounds.maximum.x == expectedBounds.maximum.x && bounds.maximum.y == expectedBounds.maximum.y &&
				bounds.maximum.z == expectedBounds.maximum.z && bounds.center.x == expectedBounds.center.x &&
				bounds.center.y == expectedBounds.center.y && bounds.center.z == expectedBounds.center.z &&
				bounds.radius == expectedBounds.radius,
			"Low-poly binary decode changed compact mesh bounds.");
	}

	for (size_t index = 0u; index < expected.materials.size(); ++index)
	{
		Require(
			SameTexturePaths(actual.materials[index], expected.materials[index]),
			"Output location changes a material texture path; choose a path preserving the source resource references.");
	}
}

// 호출 위치 · MapModelLowPolyService.cpp의 Generate
// 원본을 디코딩하고 메시별 단순화와 품질 검사를 수행해 보고서·저장용 artifact를 함께 준비한다. 취소 요청은 작업 중간에 확인한다.
HRESULT CStaticModelLowPoly::Build(
	const MODEL_ASSET_LOAD_DESC& source,
	const STATIC_MODEL_LOW_POLY_OPTIONS& options,
	const atomic_bool* cancel,
	STATIC_MODEL_LOW_POLY_RESULT& result,
	string& error)
{
	error.clear();

	if (!source.meshPath.is_absolute() || source.meshPath.extension() != L".wmodel" ||
		!source.assetRoot.is_absolute() || !std::isfinite(options.targetRatio) || options.targetRatio <= 0.f ||
		options.targetRatio >= 1.f || !std::isfinite(options.maxRelativeError) || options.maxRelativeError < 0.f ||
		options.maxRelativeError > 1.f)
	{
		error = "Absolute WModel source/resource paths and finite ratio/error within the supported range are required.";
		return E_INVALIDARG;
	}

	if (Cancelled(cancel))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	try
	{
		const auto sourceBytes = ReadBytes(source.meshPath);
		auto artifact = std::make_shared<CStaticModelLowPolyArtifact>();
		artifact->source = source;
		artifact->sourceSha256 = Hex(Hash(sourceBytes));

		if (!CModelDecoderRegistry::Get().Decode(source, artifact->expected))
		{
			throw runtime_error(CModelDecoderRegistry::Get().Get_LastReport().error);
		}

		if (Cancelled(cancel))
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		(void)Read_Layout(sourceBytes, artifact->expected);

		// worker 한 개의 파일 복사·CPU geometry·단순화 임시 자료를 보수적으로 추정한다.
		// 실제 RSS 보증값은 아니며 지나치게 큰 저작 작업을 시작하지 않게 하는 admission 상한이다.
		uint64_t totalSourceVertices = 0u, totalSourceIndices = 0u, largestVertices = 0u, largestIndices = 0u;

		for (const auto& mesh : artifact->expected.meshes)
		{
			totalSourceVertices += mesh.vertices.size();
			totalSourceIndices += mesh.indices.size();
			largestVertices = (std::max)(largestVertices, uint64_t(mesh.vertices.size()));
			largestIndices = (std::max)(largestIndices, uint64_t(mesh.indices.size()));
		}

		const uint64_t workingEstimate = uint64_t(sourceBytes.size()) * 8u + totalSourceVertices * 128u +
										 totalSourceIndices * 16u + largestVertices * 528u + largestIndices * 128u +
										 (std::min)(largestIndices / 3u, uint64_t(131072u)) * 768u;

		Require(
			workingEstimate <= MaximumWorkingEstimateBytes,
			"Model exceeds the 512 MiB authoring working-memory estimate; split this asset before generation.");
		STATIC_MODEL_LOW_POLY_RESULT staged;
		auto& report = staged.report;
		report.options = options;
		report.sourceSha256 = artifact->sourceSha256;

		for (uint32_t meshIndex = 0u; meshIndex < artifact->expected.meshes.size(); ++meshIndex)
		{
			if (Cancelled(cancel))
			{
				return HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}

			auto& mesh = artifact->expected.meshes[meshIndex];
			STATIC_MODEL_LOW_POLY_MESH_REPORT meshReport;
			meshReport.meshIndex = meshIndex;
			meshReport.materialIndex = mesh.materialIndex;

			const auto selected = Simplify(mesh, options, meshReport, cancel);

			if (Cancelled(cancel))
			{
				return HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}

			Compact(mesh, selected);

			const auto bounds = Bounds(mesh);
			// 기존 CModel이 검증하고 소비하는 bounds를 축약 정점에서 다시 만든다.
			mesh.embeddedBounds.present = true;
			mesh.embeddedBounds.minimum = {bounds.minimum[0], bounds.minimum[1], bounds.minimum[2]};
			mesh.embeddedBounds.maximum = {bounds.maximum[0], bounds.maximum[1], bounds.maximum[2]};
			mesh.embeddedBounds.center = {bounds.center[0], bounds.center[1], bounds.center[2]};
			mesh.embeddedBounds.radius = bounds.radius;
			meshReport.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
			meshReport.indexCount = static_cast<uint32_t>(mesh.indices.size());
			meshReport.targetReached = meshReport.indexCount <= meshReport.targetIndexCount;
			meshReport.reduced = meshReport.vertexCount < meshReport.sourceVertexCount ||
								 meshReport.indexCount < meshReport.sourceIndexCount;
			// Simplify가 확정한 품질 세대와 retry/fallback 사유는 기존 공개 status 필드로 전달한다.
			Require(meshReport.status.starts_with("quality-v1:"), "Low-poly quality policy was not applied.");
			report.sourceVertexCount += meshReport.sourceVertexCount;
			report.sourceIndexCount += meshReport.sourceIndexCount;
			report.vertexCount += meshReport.vertexCount;
			report.indexCount += meshReport.indexCount;
			report.targetIndexCount += meshReport.targetIndexCount;
			report.meshes.push_back(std::move(meshReport));
		}

		// 판단 1. compact 모델의 재질·mesh·빈 bone/animation 순서로 저장한다. WModel의 section offset이나
		// 원본 payload digest를 새 geometry로 재사용하지 않고 codec이 실제 binary evidence를 만든다.
		if (!CLowPolyModelBinary::Encode(source, artifact->expected, artifact->bytes, error))
		{
			throw runtime_error(error);
		}

		Require(
			!artifact->bytes.empty() && artifact->bytes.size() <= MaximumFileBytes,
			"Low-poly binary exceeds the 128 MiB authoring file bound.");
		artifact->outputSha256 = Hex(Hash(artifact->bytes));
		Require(
			Hex(Hash(ReadBytes(source.meshPath))) == artifact->sourceSha256,
			"Source WModel changed during generation.");

		if (Cancelled(cancel))
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		report.outputSha256 = artifact->outputSha256;
		report.targetReached = report.indexCount <= report.targetIndexCount;
		report.reduced = report.vertexCount < report.sourceVertexCount || report.indexCount < report.sourceIndexCount;
		report.vertexChannelsPreserved = true;
		report.materialSectionPreserved = true;
		staged.artifact = std::move(artifact);
		result = std::move(staged);
		return S_OK;
	}
	catch (const std::bad_alloc&)
	{
		error = "CPU memory allocation failed.";
		return E_OUTOFMEMORY;
	}
	catch (const exception& failure)
	{
		error = failure.what();
		return E_FAIL;
	}
}

// 호출 위치 · MapModelLowPolyService.cpp의 Generate
// Build가 준비한 artifact와 저장 요청을 확인해 파생 파일을 기록한다. 입력 원본과 저장 결과는 별도 경로로 다룬다.
HRESULT CStaticModelLowPoly::Save(
	const STATIC_MODEL_LOW_POLY_RESULT& result, const std::filesystem::path& output, string& error)
{
	error.clear();

	if (!result.artifact || !output.is_absolute() || output.extension() != L".lowpolybin")
	{
		error = "A completed result and absolute .lowpolybin output path are required.";
		return E_INVALIDARG;
	}

	std::filesystem::path temporary;
	bool ownsTemporary = false;

	try
	{
		const auto& artifact = *result.artifact;

		Require(
			output.lexically_normal() != artifact.source.meshPath.lexically_normal(),
			"The original WModel cannot be overwritten.");
		Require(
			Hex(Hash(ReadBytes(artifact.source.meshPath))) == artifact.sourceSha256,
			"Source WModel changed after generation; generate again before saving.");
		std::filesystem::create_directories(IoPath(output.parent_path()));
		static std::atomic_uint64_t serial{0u};
		temporary = output;
		temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(++serial) + L".tmp";

		// CREATE_NEW는 다른 저장 작업의 임시 파일을 건드리지 않는다. immutable 목적 파일도 아래에서 덮어쓰지 않는다.
		HANDLE handle = CreateFileW(
			IoPath(temporary).c_str(),
			GENERIC_WRITE,
			0u,
			nullptr,
			CREATE_NEW,
			FILE_ATTRIBUTE_NORMAL,
			nullptr);

		Require(handle != INVALID_HANDLE_VALUE, "Could not create an exclusive temporary low-poly binary.");
		ownsTemporary = true;
		DWORD written = 0u;
		const BOOL wrote =
			WriteFile(handle, artifact.bytes.data(), static_cast<DWORD>(artifact.bytes.size()), &written, nullptr);
		const BOOL flushed = wrote && written == artifact.bytes.size() ? FlushFileBuffers(handle) : FALSE;

		CloseHandle(handle);
		Require(wrote && written == artifact.bytes.size() && flushed, "Temporary low-poly binary write/flush failed.");
		Require(Hex(Hash(ReadBytes(temporary))) == artifact.outputSha256, "Temporary low-poly binary hash mismatch.");
		MODEL_ASSET_LOAD_DESC load = artifact.source;
		load.meshPath = temporary;
		MODEL_ASSET_DATA decoded;

		if (!CModelDecoderRegistry::Get().Decode(load, decoded))
		{
			throw runtime_error(CModelDecoderRegistry::Get().Get_LastReport().error);
		}

		Validate_Decoded(decoded, artifact.expected);

		// 판단 1. 원본 descriptor로 다시 쓰면 provenance도 같은 입력이다. 모든 재질 primitive와 geometry의
		// canonical bytes를 비교하므로 일부 texture 경로만 같은 손상도 저장 성공으로 처리하지 않는다.
		vector<uint8_t> reopened;

		if (!CLowPolyModelBinary::Encode(artifact.source, decoded, reopened, error))
		{
			throw runtime_error(error);
		}

		Require(reopened == artifact.bytes, "Low-poly binary re-encode changed geometry or material values.");
		Require(
			Hex(Hash(ReadBytes(artifact.source.meshPath))) == artifact.sourceSha256,
			"Source WModel changed during save validation.");

		if (std::filesystem::exists(IoPath(output)))
		{
			Require(
				Hex(Hash(ReadBytes(output))) == artifact.outputSha256,
				"Destination already contains a different file; immutable output was not overwritten.");
			std::filesystem::remove(IoPath(temporary));
			return S_FALSE;
		}

		Require(
			MoveFileExW(IoPath(temporary).c_str(), IoPath(output).c_str(), MOVEFILE_WRITE_THROUGH) != FALSE,
			"Immutable low-poly binary commit failed; destination was not overwritten.");
		return S_OK;
	}
	catch (const std::bad_alloc&)
	{
		error = "CPU memory allocation failed.";
	}
	catch (const exception& failure)
	{
		error = failure.what();
	}

	if (ownsTemporary && !temporary.empty())
	{
		error_code ignored;
		std::filesystem::remove(IoPath(temporary), ignored);
	}

	return E_FAIL;
}

NS_END
