#include "Effect_Playback_Internal.h"
#include "Client_StdDefines.h"
#include "RuntimeAssetRoot.h"
#include <cstring>

// 준비 단계에서 벡터장 파일을 읽고 입자 갱신 중에는 메모리에 있는 격자만 보간한다.

NS_BEGIN(Client::EffectPlaybackDetail)

// Effect_Particle_VectorField.cpp의 Load_VectorFieldFromDisk에서 iSizeX·iSizeY 값을 읽는다.
struct VECTOR_FIELD_HEADER final
{
	char Magic[4]{};
	uint32_t iVersion = 0u;
	uint32_t iSizeX = 0u;
	uint32_t iSizeY = 0u;
	uint32_t iSizeZ = 0u;
	uint32_t iSampleCount = 0u;
};

std::atomic_uint64_t g_iVectorFieldDiskLoadCount{0u};
// 호출 위치 · CEffectPlayback::Prepare_DocumentResources (반환값을 Field에 저장)
// Path 경로를 바이너리 스트림 Input으로 열어 읽는다.
shared_ptr<const SOURCE_VECTOR_FIELD> Load_VectorFieldFromDisk(const string_view AssetId)
{
	if (AssetId.empty() || !AssetId.starts_with("Effect/") || AssetId.find("..") != string_view::npos ||
		!AssetId.ends_with(".wvectorfield"))
	{
		return nullptr;
	}

	const string Key(AssetId);
	const std::filesystem::path Path = Client::CRuntimeAssetRoot::Resolve(std::filesystem::path(Key));
	g_iVectorFieldDiskLoadCount.fetch_add(1u, std::memory_order_relaxed);
	ifstream Input(Path, std::ios::binary | std::ios::ate);

	if (!Input)
	{
		return nullptr;
	}

	const std::streamsize iFileSize = Input.tellg();
	Input.seekg(0, std::ios::beg);
	VECTOR_FIELD_HEADER Header{};

	if (iFileSize < static_cast<std::streamsize>(sizeof(Header)) ||
		!Input.read(reinterpret_cast<char*>(&Header), sizeof(Header)) || 0 != std::memcmp(Header.Magic, "WVF1", 4u) ||
		1u != Header.iVersion || 0u == Header.iSizeX || 0u == Header.iSizeY || 0u == Header.iSizeZ ||
		Header.iSampleCount != Header.iSizeX * Header.iSizeY * Header.iSizeZ)
	{
		return nullptr;
	}

	const uint64_t iExpected = sizeof(Header) + static_cast<uint64_t>(Header.iSampleCount) * sizeof(float3_t);

	if (static_cast<uint64_t>(iFileSize) != iExpected)
	{
		return nullptr;
	}

	auto Field = std::make_shared<SOURCE_VECTOR_FIELD>();
	Field->iSizeX = Header.iSizeX;
	Field->iSizeY = Header.iSizeY;
	Field->iSizeZ = Header.iSizeZ;
	Field->Samples.resize(Header.iSampleCount);

	if (!Input.read(
			reinterpret_cast<char*>(Field->Samples.data()),
			static_cast<std::streamsize>(Header.iSampleCount * sizeof(float3_t))))
	{
		return nullptr;
	}

	for (const float3_t& Value : Field->Samples)
	{
		// 판단 1. Value.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(Value.x) || !std::isfinite(Value.y) || !std::isfinite(Value.z))
		{
			return nullptr;
		}
	}

	return Field;
}

static uint32_t Resolve_Index(f32_t Value, uint32_t iSize, bool_t bTile)
{
	if (bTile)
	{
		Value -= std::floor(Value / static_cast<f32_t>(iSize)) * static_cast<f32_t>(iSize);
	}

	return static_cast<uint32_t>(std::clamp(Value, 0.f, static_cast<f32_t>(iSize - 1u)));
}

static const float3_t& Get_FieldSample(const SOURCE_VECTOR_FIELD& Field, uint32_t X, uint32_t Y, uint32_t Z)
{
	return Field.Samples[X + Field.iSizeX * (Y + Field.iSizeY * Z)];
}

// 호출 위치 · CEffectPlayback::Apply_SourceUpdateModules
// Add3에 Index0를 인자로 전달한다.
float3_t Sample_VectorField(const SOURCE_VECTOR_FIELD& Field, const float3_t& UV, const float3_t& Tiling)
{
	const float3_t Size(
		static_cast<f32_t>(Field.iSizeX),
		static_cast<f32_t>(Field.iSizeY),
		static_cast<f32_t>(Field.iSizeZ));
	float3_t SamplePosition(UV.x * Size.x - 0.5f, UV.y * Size.y - 0.5f, UV.z * Size.z - 0.5f);
	float3_t Index0(std::floor(SamplePosition.x), std::floor(SamplePosition.y), std::floor(SamplePosition.z));
	float3_t Index1 = Add3(Index0, float3_t(1.f, 1.f, 1.f));
	const float3_t Fraction = Subtract3(SamplePosition, Index0);

	const uint32_t X0 = Resolve_Index(Index0.x, Field.iSizeX, Tiling.x > 0.f);
	const uint32_t X1 = Resolve_Index(Index1.x, Field.iSizeX, Tiling.x > 0.f);
	const uint32_t Y0 = Resolve_Index(Index0.y, Field.iSizeY, Tiling.y > 0.f);
	const uint32_t Y1 = Resolve_Index(Index1.y, Field.iSizeY, Tiling.y > 0.f);
	const uint32_t Z0 = Resolve_Index(Index0.z, Field.iSizeZ, Tiling.z > 0.f);
	const uint32_t Z1 = Resolve_Index(Index1.z, Field.iSizeZ, Tiling.z > 0.f);

	const float3_t V00 = Lerp3(Get_FieldSample(Field, X0, Y0, Z0), Get_FieldSample(Field, X1, Y0, Z0), Fraction.x);
	const float3_t V10 = Lerp3(Get_FieldSample(Field, X0, Y1, Z0), Get_FieldSample(Field, X1, Y1, Z0), Fraction.x);
	const float3_t V01 = Lerp3(Get_FieldSample(Field, X0, Y0, Z1), Get_FieldSample(Field, X1, Y0, Z1), Fraction.x);
	const float3_t V11 = Lerp3(Get_FieldSample(Field, X0, Y1, Z1), Get_FieldSample(Field, X1, Y1, Z1), Fraction.x);

	return Lerp3(Lerp3(V00, V10, Fraction.y), Lerp3(V01, V11, Fraction.y), Fraction.z);
}

NS_END

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// std::memory_order_relaxed를 g_iVectorFieldDiskLoadCount의 load에 넘겨 그 결과를 반환한다.
uint64_t CEffectPlayback::Get_VectorFieldDiskLoadCount()
{
	return g_iVectorFieldDiskLoadCount.load(std::memory_order_relaxed);
}

NS_END
