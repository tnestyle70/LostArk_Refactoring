#include "GpuSceneVisibility.h"
#include "Engine_StdDefines.h"
#include "CameraFrustum.h"
#include <cstring>

using Microsoft::WRL::ComPtr;

using namespace DirectX;
NS_BEGIN(Engine)

using Clock = std::chrono::steady_clock;
// begin부터 지금까지의 CPU 경과 시간을 밀리초로 바꿔 가시성 준비 통계에 사용한다.
// 호출 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Prepare_Frame, GpuSceneVisibility.cpp의 CGpuSceneVisibility::Dispatch.
static double Milliseconds(Clock::time_point begin)
{
	return std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
}
// 미리 컴파일한 바이트코드를 읽고 device에서 컴퓨트 셰이더를 생성한다. 실패한 단계의 HRESULT를 호출자에게 돌려준다.
// 호출 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Initialize, GpuSceneVisibility.cpp의 CGpuVisibilityHiZ::Initialize.
static HRESULT Load_Compute(
	ID3D11Device* device, const wchar_t* directory, const wchar_t* name, ComPtr<ID3D11ComputeShader>& output)
{
	try
	{
		std::filesystem::path path;

		// 판단 1. 미리 컴파일한 바이트코드를 읽고 device에서 컴퓨트 셰이더를 생성한다. 실패한 단계의 HRESULT를 호출자에게 돌려준다.
		if (directory)
		{
			path = directory;
		}
		else
		{
			HMODULE module = nullptr;

			if (!GetModuleHandleExW(
					GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
					reinterpret_cast<LPCWSTR>(&Load_Compute),
					&module))
			{
				return HRESULT_FROM_WIN32(GetLastError());
			}

			wchar_t full[32768]{};
			const auto length = GetModuleFileNameW(module, full, static_cast<DWORD>(std::size(full)));

			if (!length || length >= std::size(full))
			{
				return E_FAIL;
			}

			path = std::filesystem::path(full).parent_path();
		}

		path /= name;
		ifstream input(path, std::ios::binary | std::ios::ate);

		if (!input)
		{
			return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
		}

		const auto size = input.tellg();

		if (size <= 0 || size > 4 * 1024 * 1024)
		{
			return E_INVALIDARG;
		}

		vector<char> bytes(static_cast<size_t>(size));
		input.seekg(0);

		if (!input.read(bytes.data(), size))
		{
			return E_FAIL;
		}

		return device->CreateComputeShader(bytes.data(), bytes.size(), nullptr, &output);
	}
	catch (...)
	{
		return E_OUTOFMEMORY;
	}
}
// 요청된 크기와 바인딩·stride 등으로 GPU 버퍼를 만들고 초기 데이터가 있으면 생성 시 전달한다.
// 호출 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Initialize, GpuSceneVisibility.cpp의 CGpuSceneVisibility::Stage.
static HRESULT Buffer(
	ID3D11Device* device,
	uint32_t bytes,
	uint32_t binds,
	uint32_t misc,
	uint32_t stride,
	const void* data,
	ComPtr<ID3D11Buffer>& output)
{
	// 판단 1. 요청된 크기와 바인딩·stride 등으로 GPU 버퍼를 만들고 초기 데이터가 있으면 생성 시 전달한다.
	D3D11_BUFFER_DESC desc{};
	desc.ByteWidth = bytes;
	desc.BindFlags = binds;
	desc.MiscFlags = misc;
	desc.StructureByteStride = stride;
	desc.Usage = D3D11_USAGE_DEFAULT;
	D3D11_SUBRESOURCE_DATA initial{};
	initial.pSysMem = data;

	return device->CreateBuffer(&desc, data ? &initial : nullptr, &output);
}
// 컴퓨트 셰이더에서 버퍼의 원소를 읽을 수 있도록 지정 개수에 맞는 SRV를 만든다.
// 호출 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Stage.
static HRESULT BufferSRV(
	ID3D11Device* device, ID3D11Buffer* buffer, uint32_t count, bool raw, ComPtr<ID3D11ShaderResourceView>& output)
{
	// 판단 1. 컴퓨트 셰이더에서 버퍼의 원소를 읽을 수 있도록 지정 개수에 맞는 SRV를 만든다.
	D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
	desc.Format = raw ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_UNKNOWN;
	desc.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
	desc.BufferEx.NumElements = count;
	desc.BufferEx.Flags = raw ? D3D11_BUFFEREX_SRV_FLAG_RAW : 0;

	return device->CreateShaderResourceView(buffer, &desc, &output);
}
// 가시성 출력이나 간접 인자를 셰이더가 기록할 수 있도록 버퍼의 쓰기 뷰를 준비한다.
// 호출 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Stage.
static HRESULT BufferUAV(
	ID3D11Device* device, ID3D11Buffer* buffer, uint32_t bytes, ComPtr<ID3D11UnorderedAccessView>& output)
{
	D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};
	desc.Format = DXGI_FORMAT_R32_TYPELESS;
	desc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
	desc.Buffer.NumElements = bytes / 4;
	desc.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;

	return device->CreateUnorderedAccessView(buffer, &desc, &output);
}
// FrameConstants가 카메라 행렬·절두체와 인스턴스 수를 채운 뒤 Dispatch가 컴퓨트 셰이더의 상수 버퍼로 전달한다.
// 사용 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Prepare_Frame, GpuSceneVisibility.cpp의 CGpuSceneVisibility::Dispatch
struct FRAME_CONSTANTS final
{
	XMFLOAT4X4 View{}, Projection{};
	XMFLOAT4 Planes[6]{}, CameraNear{}, ViewportPolicy{};
	uint32_t Counts[4]{}, Flags[4]{};
	// CPU의 canonical view와 같은 표현/반경 상계를 shader에 전달한다.
	XMFLOAT4 AuthoredView{};
};
static_assert(sizeof(FRAME_CONSTANTS) == 304);
static_assert(offsetof(FRAME_CONSTANTS, AuthoredView) == 288);
// StructuredBuffer는 HLSL SourceInstance와 같은 88-byte stride/필드 위치를 사용한다.
static_assert(sizeof(CGpuSceneVisibility::SOURCE_INSTANCE) == 88);
static_assert(offsetof(CGpuSceneVisibility::SOURCE_INSTANCE, WorldErrors) == 40);
static_assert(offsetof(CGpuSceneVisibility::SOURCE_INSTANCE, Flags) == 76);
static_assert(offsetof(CGpuSceneVisibility::SOURCE_INSTANCE, AuthoredMinDistance) == 80);
static_assert(offsetof(CGpuSceneVisibility::SOURCE_INSTANCE, AuthoredSphereRadius) == 84);
// 프레임 행렬·화면 정책·수량을 GPU 상수 구조로 변환하고 절두체 평면을 셰이더가 사용하는 방향과 순서에 맞춘다.
// 호출 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Prepare_Frame, GpuSceneVisibility.cpp의 CGpuSceneVisibility::Dispatch.
static bool FrameConstants(const CGpuSceneVisibility::FRAME& frame, FRAME_CONSTANTS& output)
{
	if (!frame.FrameId || !frame.Width || !frame.Height || frame.Width > 16384 || frame.Height > 16384 ||
		!std::isfinite(frame.PixelError) || frame.PixelError <= 0 || frame.PixelError > 1 ||
		!std::isfinite(frame.DistanceScale) || frame.DistanceScale <= 0)
	{
		return false;
	}

	const float* view = &frame.View._11;
	const float* projection = &frame.Projection._11;

	for (uint32_t i = 0; i < 16; ++i)
	{
		if (!std::isfinite(view[i]) || !std::isfinite(projection[i]))
		{
			return false;
		}
	}

	if (!std::isfinite(frame.Camera.x) || !std::isfinite(frame.Camera.y) || !std::isfinite(frame.Camera.z))
	{
		return false;
	}

	// 표준 LH perspective만 허용한다. 다른 projection은 기존 CPU 경로가 책임진다.
	const auto& p = frame.Projection;

	if (p._11 <= 0 || p._22 <= 0 || p._33 <= 1 || p._43 >= 0 || std::abs(p._34 - 1) > 1e-5f ||
		std::abs(p._44) > 1e-5f ||
		std::abs(p._12) + std::abs(p._13) + std::abs(p._14) + std::abs(p._21) + std::abs(p._23) + std::abs(p._24) +
				std::abs(p._31) + std::abs(p._32) + std::abs(p._41) + std::abs(p._42) >
			1e-5f)
	{
		return false;
	}

	const auto& v = frame.View;

	if (std::abs(v._14) + std::abs(v._24) + std::abs(v._34) + std::abs(v._44 - 1) > 1e-4f)
	{
		return false;
	}

	const XMVECTOR axes[3]{
		XMVectorSet(v._11, v._12, v._13, 0),
		XMVectorSet(v._21, v._22, v._23, 0),
		XMVectorSet(v._31, v._32, v._33, 0)};

	for (uint32_t a = 0; a < 3; ++a)
	{
		for (uint32_t b = a; b < 3; ++b)
		{
			if (std::abs(XMVectorGetX(XMVector3Dot(axes[a], axes[b])) - (a == b ? 1.f : 0.f)) > 1e-3f)
			{
				return false;
			}
		}
	}

	const auto& planes = Read_CameraFrustumPlanes(v, p);

	if (planes.Failure)
	{
		return false;
	}

	// 판단 1. HLSL의 안쪽 양수·왼쪽부터 시작하는 슬롯 순서로 변환한다.
	for (size_t i = 0; i < planes.Outward.size(); ++i)
	{
		const size_t source = i ^ 1u;
		const double length = planes.NormalLengths[source];

		// 판단 2. 길이가 지나치게 작거나 제곱을 float에 담을 수 없는 평면은 정상적인 거리 비교가 불가능하다. GPU로 보내기 전에 그 프레임 상수를 거절한다.
		if (length < 1e-8f || length * length > (numeric_limits<float>::max)())
		{
			return false;
		}

		const auto& plane = planes.Outward[source];
		output.Planes[i] = XMFLOAT4(-plane.x, -plane.y, -plane.z, -plane.w);
	}

	XMFLOAT4X4 canonical{};
	double maximum = 0.;

	if (std::abs(double(v._44) - 1.) <= 32. * numeric_limits<float>::epsilon() && v._14 == 0.f && v._24 == 0.f &&
		v._34 == 0.f)
	{
		for (size_t row = 0; row < 4; ++row)
		{
			for (size_t column = 0; column < 4; ++column)
			{
				canonical.m[row][column] = static_cast<float>(double(v.m[row][column]) / v._44);
			}
		}

		for (size_t i = 0; i < 3; ++i)
		{
			double sum = 0.;

			for (size_t j = 0; j < 3; ++j)
			{
				double dot = 0.;

				for (size_t k = 0; k < 3; ++k)
				{
					dot += double(canonical.m[i][k]) * canonical.m[j][k];
				}

				sum += std::abs(dot);
			}

			maximum = (std::max)(maximum, sum);
		}

		const float scale = std::nextafter(static_cast<float>(std::sqrt(maximum)), (numeric_limits<float>::infinity)());

		if (std::isfinite(scale) && scale > 0.f)
		{
			output.AuthoredView = XMFLOAT4(1.f / v._44, scale, 1.f, 0.f);
		}
	}

	output.View = v;
	output.Projection = p;
	output.CameraNear = XMFLOAT4(frame.Camera.x, frame.Camera.y, frame.Camera.z, -p._43 / p._33);
	output.ViewportPolicy = XMFLOAT4(
		static_cast<float>(frame.Width),
		static_cast<float>(frame.Height),
		frame.PixelError,
		frame.DistanceScale);
	output.Flags[0] = frame.DistanceEnabled;
	output.Flags[1] = frame.MeshLodEnabled;
	output.Flags[3] = frame.FrustumEnabled;

	return true;
}
// compute 단계의 읽기·쓰기 뷰와 셰이더 연결을 풀어 다음 패스가 동일 버퍼를 다른 용도로 바인딩할 수 있게 한다.
// 호출 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Dispatch, GpuSceneVisibility.cpp의 CGpuVisibilityHiZ::End_Depth.
static void Clear_Compute(ID3D11DeviceContext* context)
{
	ID3D11ShaderResourceView* srvs[5]{};
	ID3D11UnorderedAccessView* uavs[2]{};
	ID3D11Buffer* cb = nullptr;
	context->CSSetShaderResources(0, 5, srvs);
	context->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
	context->CSSetConstantBuffers(0, 1, &cb);
	context->CSSetShader(nullptr, nullptr, 0);
}

// Stage에서 준비한 인스턴스·bin 입력, 활성 마스크와 간접 드로우 출력의 COM 참조를 소유한다. Dispatch가 쓴 결과를 같은 프레임의 Get_Draw에서 빌린다.
// 사용 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::CGpuSceneVisibility, GpuSceneVisibility.cpp의 CGpuSceneVisibility::Stage.
struct CGpuSceneVisibility::IMPL final
{
	ComPtr<ID3D11Device> Device;
	ComPtr<ID3D11DeviceContext> Context;
	ComPtr<ID3D11ComputeShader> Shader;
	ComPtr<ID3D11Buffer> Source, Payload, Bins, Active, Output, Args, ArgsTemplate, Constants;
	ComPtr<ID3D11ShaderResourceView> SourceSRV, PayloadSRV, BinsSRV, ActiveSRV;
	ComPtr<ID3D11UnorderedAccessView> OutputUAV, ArgsUAV;
	vector<uint32_t> Offsets;
	// immediate context 소유 스레드에서만 접근하며 Active GPU buffer와 같은 값을 보존한다.
	// Stage가 크기를 확정하므로 프레임별 변경 복사는 추가 할당 없이 수행한다.
	vector<uint32_t> ActiveMask;
	// 프레임 통계와 독립인 mirror의 활성 lane 수다. 같은 mask는 개수도 재사용한다.
	uint32_t CachedActiveSources = 0u;
	uint32_t Count = 0, Stride = 0, ActiveCount = 0;
	uint64_t PreparedFrame = 0, ReadyFrame = 0;
	FRAME_CONSTANTS FrameConstants{};
	function<HRESULT(const FRAME&)> Prepare;
	STATISTICS Stats{};
};
// GPU 가시성 인스턴스마다 구현 상태를 만들고 인수로 받은 장치와 컨텍스트를 저장한다. 가시성 버퍼·셰이더는 해당 준비 단계에서 채운다.
// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Create에서 CGpuSceneVisibility 인스턴스를 생성한다.
CGpuSceneVisibility::CGpuSceneVisibility(ID3D11Device* device, ID3D11DeviceContext* context)
	: m_Impl(std::make_unique<IMPL>())
{
	m_Impl->Device = device;
	m_Impl->Context = context;
}
CGpuSceneVisibility::~CGpuSceneVisibility() = default;
// 전달된 D3D 장치·컨텍스트에 필요한 compute 셰이더와 초기 자원을 준비한다. 완성된 내부 상태를 이후 Stage 또는 깊이 패스에서 사용한다.
// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Create.
HRESULT CGpuSceneVisibility::Initialize(const wchar_t* directory)
{
	auto& s = *m_Impl;

	// 판단 1. 전달된 D3D 장치·컨텍스트에 필요한 compute 셰이더와 초기 자원을 준비한다. 완성된 내부 상태를 이후 Stage 또는 깊이 패스에서 사용한다.
	if (!s.Device || !s.Context || s.Device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0 ||
		s.Context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)
	{
		return E_NOINTERFACE;
	}

	HRESULT result = Load_Compute(s.Device.Get(), directory, L"Shader_GpuSceneVisibility.cso", s.Shader);

	if (FAILED(result))
	{
		return result;
	}

	return Buffer(s.Device.Get(), sizeof(FRAME_CONSTANTS), D3D11_BIND_CONSTANT_BUFFER, 0, 0, nullptr, s.Constants);
}
// 원본 인스턴스와 bin 범위를 확인하고 GPU 입력·결과·간접 인자 버퍼를 준비해 완성된 배치로 교체한다.
// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Build_Resident.
HRESULT CGpuSceneVisibility::Stage(
	span<const SOURCE_INSTANCE> instances,
	span<const uint8_t> payload,
	span<const DRAW_BIN> bins,
	uint32_t activeSourceCount,
	uint32_t stride)
{
	auto& s = *m_Impl;

	if (!s.Shader || !s.Constants || instances.empty() || bins.empty() || !activeSourceCount ||
		activeSourceCount > 65535u * 64u || !stride || stride % 4 || stride > 2048 || instances.size() > 65535u * 64u ||
		bins.size() > 1000000u || payload.size() != instances.size() * stride || payload.size() > UINT32_MAX)
	{
		return E_INVALIDARG;
	}

	try
	{
		IMPL staged;
		staged.Count = static_cast<uint32_t>(instances.size());
		staged.Stride = stride;
		staged.ActiveCount = activeSourceCount;
		vector<array<uint32_t, 4>> binData(bins.size());
		vector<array<uint32_t, 5>> args(bins.size());
		vector<uint32_t> counts(bins.size()), active(activeSourceCount, 1u);

		for (const auto& source : instances)
		{
			const auto& sphere = source.WorldSphere;

			if (!std::isfinite(sphere.x) || !std::isfinite(sphere.y) || !std::isfinite(sphere.z) ||
				!std::isfinite(sphere.w) || sphere.w < 0 || !std::isfinite(source.DistanceLimit) ||
				source.DistanceLimit < 0 || !std::isfinite(source.MaximumPixels) || source.MaximumPixels < 0 ||
				source.ActiveSource >= activeSourceCount || source.LodBins[0] >= bins.size())
			{
				return E_INVALIDARG;
			}

			if (!std::isfinite(source.AuthoredMinDistance) || source.AuthoredMinDistance < 0.f ||
				!std::isfinite(source.AuthoredSphereRadius) || source.AuthoredSphereRadius < 0.f ||
				((source.Flags & 4u) &&
				 (!(source.AuthoredMinDistance > 0.f) || !(source.AuthoredSphereRadius > 0.f) ||
				  source.AuthoredSphereRadius > sphere.w || source.LodBins[CoarseLodLevel] >= bins.size() ||
				  source.LodBins[0] == source.LodBins[CoarseLodLevel] || (source.Flags & 2u))))
			{
				return E_INVALIDARG;
			}

			for (uint32_t lod = 0; lod < LodCount; ++lod)
			{
				const uint32_t bin = source.LodBins[lod];

				if (!std::isfinite(source.WorldErrors[lod]) || source.WorldErrors[lod] < 0)
				{
					return E_INVALIDARG;
				}

				if (bin == InvalidBin)
				{
					continue;
				}

				if (bin >= bins.size())
				{
					return E_INVALIDARG;
				}

				// 판단 1. 같은 source가 중복 후보를 가져도 한 bin에 최대 한 번만 들어간다.
				bool duplicate = false;

				for (uint32_t prior = 0; prior < lod; ++prior)
				{
					duplicate |= source.LodBins[prior] == bin;
				}

				// 판단 2. 한 원본의 여러 LOD가 같은 출력 bin을 가리킬 수 있다. 필요한 인스턴스 수를 셀 때 같은 bin을 두 번 예약하지 않는다.
				if (!duplicate)
				{
					++counts[bin];
				}
			}
		}

		uint64_t capacity = 0;
		staged.Offsets.reserve(bins.size());

		for (size_t i = 0; i < bins.size(); ++i)
		{
			if (!bins[i].IndexCount || !bins[i].Capacity || counts[i] > bins[i].Capacity)
			{
				return E_INVALIDARG;
			}

			staged.Offsets.push_back(static_cast<uint32_t>(capacity * stride));
			binData[i] = {static_cast<uint32_t>(capacity), bins[i].Capacity, 0u, 0u};
			args[i] = {bins[i].IndexCount, 0u, bins[i].FirstIndex, static_cast<uint32_t>(bins[i].BaseVertex), 0u};
			capacity += bins[i].Capacity;

			if (capacity * stride > 512ull * 1024 * 1024)
			{
				return E_INVALIDARG;
			}
		}

		HRESULT hr = S_OK;
#define GPU_BUFFER(call)                                                                                               \
	do                                                                                                                 \
	{                                                                                                                  \
		hr = (call);                                                                                                   \
		if (FAILED(hr))                                                                                                \
			return hr;                                                                                                 \
	} while (false)
		GPU_BUFFER(Buffer(
			s.Device.Get(),
			static_cast<uint32_t>(instances.size_bytes()),
			D3D11_BIND_SHADER_RESOURCE,
			D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
			sizeof(SOURCE_INSTANCE),
			instances.data(),
			staged.Source));
		GPU_BUFFER(BufferSRV(s.Device.Get(), staged.Source.Get(), staged.Count, false, staged.SourceSRV));
		GPU_BUFFER(Buffer(
			s.Device.Get(),
			static_cast<uint32_t>(payload.size()),
			D3D11_BIND_SHADER_RESOURCE,
			D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS,
			0,
			payload.data(),
			staged.Payload));
		GPU_BUFFER(BufferSRV(
			s.Device.Get(),
			staged.Payload.Get(),
			static_cast<uint32_t>(payload.size() / 4),
			true,
			staged.PayloadSRV));
		GPU_BUFFER(Buffer(
			s.Device.Get(),
			static_cast<uint32_t>(binData.size() * 16),
			D3D11_BIND_SHADER_RESOURCE,
			D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
			16,
			binData.data(),
			staged.Bins));
		GPU_BUFFER(
			BufferSRV(s.Device.Get(), staged.Bins.Get(), static_cast<uint32_t>(bins.size()), false, staged.BinsSRV));
		GPU_BUFFER(Buffer(
			s.Device.Get(),
			activeSourceCount * 4,
			D3D11_BIND_SHADER_RESOURCE,
			D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
			4,
			active.data(),
			staged.Active));
		GPU_BUFFER(BufferSRV(s.Device.Get(), staged.Active.Get(), activeSourceCount, false, staged.ActiveSRV));

		const uint32_t outputBytes = static_cast<uint32_t>(capacity * stride),
					   argumentBytes = static_cast<uint32_t>(bins.size() * 20);

		GPU_BUFFER(Buffer(
			s.Device.Get(),
			outputBytes,
			D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_UNORDERED_ACCESS,
			D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS,
			0,
			nullptr,
			staged.Output));
		GPU_BUFFER(BufferUAV(s.Device.Get(), staged.Output.Get(), outputBytes, staged.OutputUAV));
		GPU_BUFFER(Buffer(
			s.Device.Get(),
			argumentBytes,
			D3D11_BIND_UNORDERED_ACCESS,
			D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS | D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS,
			0,
			args.data(),
			staged.Args));
		GPU_BUFFER(BufferUAV(s.Device.Get(), staged.Args.Get(), argumentBytes, staged.ArgsUAV));
		GPU_BUFFER(Buffer(s.Device.Get(), argumentBytes, 0, 0, 0, args.data(), staged.ArgsTemplate));
#undef GPU_BUFFER
		staged.Device = s.Device;
		staged.Context = s.Context;
		staged.Shader = s.Shader;
		staged.Constants = s.Constants;
		// 초기 GPU mask도 모두 1이다. 모든 GPU 할당 성공 뒤 함께 교체해 첫 동일 입력도 재사용한다.
		staged.ActiveMask = std::move(active);
		staged.CachedActiveSources = activeSourceCount;
		staged.Prepare = std::move(s.Prepare);
		s = std::move(staged);
		return S_OK;
	}
	catch (...)
	{
		return E_OUTOFMEMORY;
	}
}
// 스테이징한 원본·출력 버퍼와 활성 상태를 정리해 다음 장면의 인스턴스와 섞이지 않게 한다.
// 호출 위치 · 자체 C++에 Clear 동명 호출이 있으나 CGpuSceneVisibility::Clear 구현으로 이어지는 수신 객체·오버로드는 확인되지 않았다.
void CGpuSceneVisibility::Clear() noexcept
{
	auto& s = *m_Impl;
	s.Source.Reset();
	s.Payload.Reset();
	s.Bins.Reset();
	s.Active.Reset();
	s.Output.Reset();
	s.Args.Reset();
	s.ArgsTemplate.Reset();
	s.SourceSRV.Reset();
	s.PayloadSRV.Reset();
	s.BinsSRV.Reset();
	s.ActiveSRV.Reset();
	s.OutputUAV.Reset();
	s.ArgsUAV.Reset();
	// GPU resident를 버릴 때 이 변경으로 추가한 CPU mirror 용량도 함께 반환한다.
	vector<uint32_t>{}.swap(s.ActiveMask);
	s.CachedActiveSources = 0u;
	s.Offsets.clear();
	s.Count = s.ActiveCount = s.Stride = 0;
	s.Stats = {};
	s.PreparedFrame = s.ReadyFrame = 0;
}
// CPU의 원본 활성 마스크를 GPU 입력에 반영한다. 같은 마스크는 보관한 사본으로 판단해 불필요한 갱신을 줄인다.
// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Prepare_Frame
HRESULT CGpuSceneVisibility::Set_ActiveSources(span<const uint32_t> active, uint32_t activeOwnerCount)
{
	auto& s = *m_Impl;

	if (!s.Active || active.size() != s.ActiveCount)
	{
		return E_INVALIDARG;
	}

	const bool activeMaskChanged = std::memcmp(s.ActiveMask.data(), active.data(), active.size_bytes()) != 0;

	// 판단 1. 같은 mask의 활성 수는 이미 검증한 mirror와 같으므로 count_if 재순회도 생략한다.
	const uint32_t activeSources = activeMaskChanged ? static_cast<uint32_t>(std::count_if(
														   active.begin(),
														   active.end(),
														   [](uint32_t value)
														   {
															   return value != 0;
														   }))
													 : s.CachedActiveSources;

	// 판단 2. 하나의 instance가 여러 mesh lane을 켜도 HiZ 비용 판단에서는 한 번만 센다.
	// 검증을 upload보다 먼저 끝내 잘못된 집계가 기존 active buffer나 통계를 바꾸지 못하게 한다.
	const uint32_t activeOwners = activeOwnerCount == UINT32_MAX ? activeSources : activeOwnerCount;

	if (activeOwners > activeSources)
	{
		return E_INVALIDARG;
	}

	// 판단 3. owner 집계는 프레임마다 달라질 수 있지만 GPU는 lane mask만 소비한다.
	// 전체 값이 같을 때만 업로드를 생략하며 같은 개수의 다른 가시 집합은 반드시 반영한다.
	if (activeMaskChanged)
	{
		s.Context->UpdateSubresource(s.Active.Get(), 0, nullptr, active.data(), 0, 0);
		std::copy(active.begin(), active.end(), s.ActiveMask.begin());
		s.CachedActiveSources = activeSources;
		s.Stats.UploadBytes += static_cast<uint32_t>(active.size_bytes());
	}

	// Prepare_Frame의 통계 초기화 뒤 cache hit도 현재 owner/lane 수를 다시 게시한다.
	s.Stats.ActiveSources = activeSources;
	s.Stats.ActiveOwners = activeOwners;

	return S_OK;
}
// 프레임별 가시성 준비 때 실행할 콜백을 보관해 장면 소유자가 활성 원본들을 제출할 수 있게 한다.
// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Create
void CGpuSceneVisibility::Set_FramePrepareCallback(function<HRESULT(const FRAME&)> callback)
{
	m_Impl->Prepare = std::move(callback);
}
// 등록된 준비 콜백과 프레임 정보를 사용해 이번 Dispatch가 읽을 활성 상태를 준비한다.
// 호출 위치 · Renderer.cpp의 CRenderer::Prepare_GpuSceneVisibility가 등록된 가시성 장면에 이번 프레임의 입력을 전달한다.
HRESULT CGpuSceneVisibility::Prepare_Frame(const FRAME& frame)
{
	auto& s = *m_Impl;
	const auto begin = Clock::now();

	Invalidate_Frame();
	s.Stats = {};
	s.Stats.FrameId = frame.FrameId;
	FRAME_CONSTANTS prepared{};

	// 판단 1. 현재 프레임의 상수와 계산 셰이더가 함께 준비됐을 때만 GPU 가시성 경로를 시도한다. 준비되지 않은 경우는 실패와 구분해 S_FALSE로 알린다.
	if (!s.Shader || !FrameConstants(frame, prepared))
	{
		return S_FALSE;
	}

	HRESULT hr = S_OK;

	try
	{
		if (s.Prepare)
		{
			hr = s.Prepare(frame);
		}
	}
	catch (...)
	{
		hr = E_FAIL;
	}

	s.Stats.PrepareCpuMs = Milliseconds(begin);

	if (hr != S_OK || !s.Count || !s.Output)
	{
		return hr == S_OK ? S_FALSE : hr;
	}

	s.FrameConstants = prepared;
	s.PreparedFrame = frame.FrameId;
	s.Stats.FrameId = frame.FrameId;
	s.Stats.SourceInstances = s.Count;
	s.Stats.Bins = static_cast<uint32_t>(s.Offsets.size());

	return S_OK;
}
// 현재 프레임의 카메라·활성 인스턴스를 컴퓨트 셰이더에 전달해 bin별 출력과 간접 드로우 인자를 생성한다.
// 호출 위치 · Renderer.cpp의 CRenderer::Prepare_GpuSceneVisibility가 가시성 장면에 깊이 계층과 프레임 입력을 전달해 디스패치한다.
HRESULT CGpuSceneVisibility::Dispatch(const FRAME& frame, ID3D11ShaderResourceView* hiZ, uint32_t mipCount)
{
	auto& s = *m_Impl;
	const auto begin = Clock::now();
	s.ReadyFrame = 0;
	s.Stats.Ready = false;
	FRAME_CONSTANTS constants{};

	// 판단 1. 준비할 때의 프레임 ID와 상수가 현재 제출과 일치해야 같은 가시 목록의 입력이다. 지난 프레임 카메라로 간접 그리기 인수를 만들지 않는다.
	if (s.PreparedFrame != frame.FrameId || !frame.FrameId || !s.Count || !FrameConstants(frame, constants) ||
		std::memcmp(&constants, &s.FrameConstants, sizeof(constants)) != 0)
	{
		return S_FALSE;
	}

	const bool useHiZ = frame.HiZEnabled && hiZ && mipCount > 0;
	constants.Counts[0] = s.Count;
	constants.Counts[1] = s.Stride;
	constants.Counts[2] = static_cast<uint32_t>(s.Offsets.size());
	constants.Counts[3] = useHiZ ? mipCount : 0;
	constants.Flags[2] = useHiZ;

	// 이전 draw의 IA 참조를 끊고 UAV를 바인딩한다. Dispatch 뒤에는 반드시 반대로 정리한다.
	ID3D11Buffer* nullVB = nullptr;
	const UINT zero = 0;
	s.Context->IASetVertexBuffers(1, 1, &nullVB, &zero, &zero);
	s.Context->CopyResource(s.Args.Get(), s.ArgsTemplate.Get());
	s.Context->UpdateSubresource(s.Constants.Get(), 0, nullptr, &constants, 0, 0);
	ID3D11ShaderResourceView*
		srvs[]{s.SourceSRV.Get(), s.PayloadSRV.Get(), s.ActiveSRV.Get(), s.BinsSRV.Get(), useHiZ ? hiZ : nullptr};
	ID3D11UnorderedAccessView* uavs[]{s.OutputUAV.Get(), s.ArgsUAV.Get()};
	ID3D11Buffer* cb = s.Constants.Get();
	s.Context->CSSetShader(s.Shader.Get(), nullptr, 0);
	s.Context->CSSetConstantBuffers(0, 1, &cb);
	s.Context->CSSetShaderResources(0, 5, srvs);
	s.Context->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
	s.Context->Dispatch((s.Count + 63) / 64, 1, 1);
	Clear_Compute(s.Context.Get());

	const HRESULT removed = s.Device->GetDeviceRemovedReason();

	if (FAILED(removed))
	{
		return removed;
	}

	s.ReadyFrame = frame.FrameId;
	s.Stats.Ready = true;
	s.Stats.Dispatches = 1;
	s.Stats.UsedHiZ = useHiZ;
	s.Stats.UploadBytes += sizeof(constants);
	s.Stats.DispatchCpuMs = Milliseconds(begin);

	return S_OK;
}
// 이전 프레임 가시성 결과의 유효 상태를 지워 낡은 간접 인자를 새 프레임에 재사용하지 않게 한다.
// 호출 위치 · GpuSceneVisibility.cpp의 CGpuSceneVisibility::Prepare_Frame
void CGpuSceneVisibility::Invalidate_Frame() noexcept
{
	m_Impl->PreparedFrame = m_Impl->ReadyFrame = 0;
	m_Impl->Stats.Ready = false;
}
// 지정 bin과 프레임에서 실행 가능한 결과만 인스턴스·간접 인자 버퍼와 오프셋으로 반환한다.
// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Is_Ready, MapGpuScene.cpp의 CMapGpuScene::Try_Render
bool CGpuSceneVisibility::Get_Draw(uint32_t bin, uint64_t frameId, DRAW_OUTPUT& output) const noexcept
{
	output = {};

	const auto& s = *m_Impl;

	// 판단 1. 요청한 프레임과 bin에 해당하는 GPU 결과가 완료된 경우만 간접 그리기 버퍼를 넘긴다. 준비되지 않은 결과는 출력에 기록하지 않는다.
	if (!frameId || frameId != s.ReadyFrame || bin >= s.Offsets.size())
	{
		return false;
	}

	output.InstanceBuffer = s.Output.Get();
	output.Arguments = s.Args.Get();
	output.Stride = s.Stride;
	output.InstanceByteOffset = s.Offsets[bin];
	output.ArgumentByteOffset = bin * 20;

	return true;
}
// 가시성 인스턴스가 보관한 최근 프레임 통계의 참조를 돌려준다. 장면 객체가 소멸하면 참조도 무효가 된다.
// 호출 위치 · Renderer.cpp의 CRenderer::Prepare_GpuSceneVisibility가 동일 장면의 처리 통계를 수집한다.
const CGpuSceneVisibility::STATISTICS& CGpuSceneVisibility::Get_Statistics() const noexcept
{
	return m_Impl->Stats;
}

// 깊이 텍스처와 밉별 읽기·쓰기 뷰, 복사·축소 셰이더를 한 객체가 소유한다. End_Depth가 피라미드를 완성한 뒤 가시성 패스가 샘플링한다.
// 사용 위치 · GpuSceneVisibility.cpp의 CGpuVisibilityHiZ 생성자가 상태를 소유하고 Begin_Depth와 End_Depth가 깊이 피라미드를 갱신한다.
struct CGpuVisibilityHiZ::IMPL final
{
	ComPtr<ID3D11Device> Device;
	ComPtr<ID3D11DeviceContext> Context;
	ComPtr<ID3D11ComputeShader> Copy, Reduce;
	ComPtr<ID3D11Texture2D> Depth, Pyramid;
	ComPtr<ID3D11DepthStencilView> DSV, SavedDSV;
	ComPtr<ID3D11ShaderResourceView> DepthSRV, PyramidSRV;
	vector<ComPtr<ID3D11ShaderResourceView>> MipSRVs;
	vector<ComPtr<ID3D11UnorderedAccessView>> MipUAVs;
	array<ComPtr<ID3D11RenderTargetView>, 8> SavedRTVs;
	D3D11_VIEWPORT SavedViewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
	uint32_t SavedViewportCount = 0, Width = 0, Height = 0, PaddedWidth = 0, PaddedHeight = 0;
	bool InDepth = false, Ready = false;
};
// 깊이 피라미드 전용 구현 상태를 만들고 장치·컨텍스트를 연결한다. 해상도에 따른 텍스처는 별도 준비 단계가 관리한다.
// 호출 위치 · Renderer.cpp의 CRenderer::Prepare_GpuSceneVisibility에서 CGpuVisibilityHiZ 인스턴스를 생성한다.
CGpuVisibilityHiZ::CGpuVisibilityHiZ(ID3D11Device* device, ID3D11DeviceContext* context)
	: m_Impl(std::make_unique<IMPL>())
{
	m_Impl->Device = device;
	m_Impl->Context = context;
}

CGpuVisibilityHiZ::~CGpuVisibilityHiZ() = default;

// Hi-Z 입력용 깊이 타깃을 준비해 현재 화면 크기에서 가림 지오메트리를 그릴 수 있게 한다.
// 호출 위치 · Renderer.cpp의 CRenderer::Prepare_GpuSceneVisibility
HRESULT CGpuVisibilityHiZ::Begin_Depth(uint32_t width, uint32_t height)
{
	auto& s = *m_Impl;
	s.Ready = false;

	if (!s.Copy || !s.Reduce || s.InDepth || !width || !height || width > 16384 || height > 16384)
	{
		return E_INVALIDARG;
	}

	// 판단 1. 뷰포트 크기가 바뀐 프레임만 새 깊이 피라미드를 준비한다. 기존 크기의 밉으로 가시성을 평가하지 않도록 새 자원을 임시 상태에 만든다.
	if (s.Width != width || s.Height != height)
	{
		IMPL staged;
		staged.Width = width;
		staged.Height = height;
		staged.PaddedWidth = staged.PaddedHeight = 1;

		while (staged.PaddedWidth < width)
		{
			staged.PaddedWidth *= 2;
		}

		while (staged.PaddedHeight < height)
		{
			staged.PaddedHeight *= 2;
		}

		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = width;
		desc.Height = height;
		desc.MipLevels = desc.ArraySize = 1;
		desc.SampleDesc.Count = 1;
		desc.Format = DXGI_FORMAT_R32_TYPELESS;
		desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
		HRESULT hr = s.Device->CreateTexture2D(&desc, nullptr, &staged.Depth);

		if (FAILED(hr))
		{
			return hr;
		}

		D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
		dsv.Format = DXGI_FORMAT_D32_FLOAT;
		dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
		hr = s.Device->CreateDepthStencilView(staged.Depth.Get(), &dsv, &staged.DSV);

		if (FAILED(hr))
		{
			return hr;
		}

		D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
		srv.Format = DXGI_FORMAT_R32_FLOAT;
		srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srv.Texture2D.MipLevels = 1;
		hr = s.Device->CreateShaderResourceView(staged.Depth.Get(), &srv, &staged.DepthSRV);

		if (FAILED(hr))
		{
			return hr;
		}

		desc.Width = staged.PaddedWidth;
		desc.Height = staged.PaddedHeight;
		desc.MipLevels = 1;

		for (uint32_t size = std::max(desc.Width, desc.Height); size > 1; size /= 2)
		{
			++desc.MipLevels;
		}

		desc.Format = DXGI_FORMAT_R32_FLOAT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		hr = s.Device->CreateTexture2D(&desc, nullptr, &staged.Pyramid);

		if (FAILED(hr))
		{
			return hr;
		}

		srv.Texture2D.MipLevels = desc.MipLevels;
		hr = s.Device->CreateShaderResourceView(staged.Pyramid.Get(), &srv, &staged.PyramidSRV);

		if (FAILED(hr))
		{
			return hr;
		}

		staged.MipSRVs.resize(desc.MipLevels);
		staged.MipUAVs.resize(desc.MipLevels);

		// 판단 2. 크기가 다른 밉마다 읽거나 쓸 뷰를 각각 준비한다. 깊이 축소 단계가 바로 이전 크기의 결과를 읽을 수 있게 한다.
		for (uint32_t mip = 0; mip < desc.MipLevels; ++mip)
		{
			srv.Texture2D.MostDetailedMip = mip;
			srv.Texture2D.MipLevels = 1;
			hr = s.Device->CreateShaderResourceView(staged.Pyramid.Get(), &srv, &staged.MipSRVs[mip]);

			if (FAILED(hr))
			{
				return hr;
			}

			D3D11_UNORDERED_ACCESS_VIEW_DESC uav{};
			uav.Format = DXGI_FORMAT_R32_FLOAT;
			uav.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
			uav.Texture2D.MipSlice = mip;
			hr = s.Device->CreateUnorderedAccessView(staged.Pyramid.Get(), &uav, &staged.MipUAVs[mip]);

			if (FAILED(hr))
			{
				return hr;
			}
		}

		staged.Device = s.Device;
		staged.Context = s.Context;
		staged.Copy = s.Copy;
		staged.Reduce = s.Reduce;
		s = std::move(staged);
	}

	ID3D11RenderTargetView* rtvs[8]{};
	s.Context->OMGetRenderTargets(8, rtvs, &s.SavedDSV);

	for (uint32_t i = 0; i < 8; ++i)
	{
		s.SavedRTVs[i].Attach(rtvs[i]);
	}

	s.SavedViewportCount = static_cast<uint32_t>(std::size(s.SavedViewports));
	s.Context->RSGetViewports(&s.SavedViewportCount, s.SavedViewports);
	s.Context->ClearDepthStencilView(s.DSV.Get(), D3D11_CLEAR_DEPTH, 1.f, 0);
	s.Context->OMSetRenderTargets(0, nullptr, s.DSV.Get());

	const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
	s.Context->RSSetViewports(1, &viewport);
	s.InDepth = true;

	return S_OK;
}
// 깊이 입력을 읽기 뷰로 전환하고 compute 단계에서 밉별로 축소해 가림 판정이 사용할 깊이 피라미드를 완성한다.
// 호출 위치 · Renderer.cpp의 CRenderer::Prepare_GpuSceneVisibility
HRESULT CGpuVisibilityHiZ::End_Depth(bool validContributors)
{
	auto& s = *m_Impl;

	if (!s.InDepth)
	{
		return E_UNEXPECTED;
	}

	// 판단 1. DSV를 해제한 뒤에만 같은 깊이를 SRV로 읽는다. 기존 MRT와 viewport는 항상 복원한다.
	ID3D11RenderTargetView* rtvs[8]{};

	for (uint32_t i = 0; i < 8; ++i)
	{
		rtvs[i] = s.SavedRTVs[i].Get();
	}

	s.Context->OMSetRenderTargets(8, rtvs, s.SavedDSV.Get());
	s.Context->RSSetViewports(s.SavedViewportCount, s.SavedViewports);

	for (auto& rtv : s.SavedRTVs)
	{
		rtv.Reset();
	}

	s.SavedDSV.Reset();
	s.InDepth = false;
	s.Ready = false;

	if (!validContributors)
	{
		return S_FALSE;
	}

	for (uint32_t mip = 0; mip < s.MipUAVs.size(); ++mip)
	{
		ID3D11ShaderResourceView* srv = mip == 0 ? s.DepthSRV.Get() : s.MipSRVs[mip - 1].Get();
		ID3D11UnorderedAccessView* uav = s.MipUAVs[mip].Get();
		s.Context->CSSetShader(mip == 0 ? s.Copy.Get() : s.Reduce.Get(), nullptr, 0);
		s.Context->CSSetShaderResources(0, 1, &srv);
		s.Context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
		s.Context->Dispatch(
			(std::max(1u, s.PaddedWidth >> mip) + 7) / 8,
			(std::max(1u, s.PaddedHeight >> mip) + 7) / 8,
			1);
		Clear_Compute(s.Context.Get());
	}

	const HRESULT removed = s.Device->GetDeviceRemovedReason();

	if (FAILED(removed))
	{
		return removed;
	}

	s.Ready = true;

	return S_OK;
}
// 현재 Hi-Z 피라미드를 다음 가시성 패스에서 샘플링할 셰이더 리소스 뷰를 반환한다.
// 호출 위치 · Renderer.cpp의 CRenderer::Append_RenderTargetViews, Renderer.cpp의 CRenderer::Prepare_GpuSceneVisibility.
ID3D11ShaderResourceView* CGpuVisibilityHiZ::Get_SRV() const noexcept
{
	return m_Impl->Ready ? m_Impl->PyramidSRV.Get() : nullptr;
}
// 가시성 셰이더가 접근할 수 있는 현재 Hi-Z 피라미드의 밉 수를 반환한다.
// 호출 위치 · Renderer.cpp의 CRenderer::Prepare_GpuSceneVisibility
uint32_t CGpuVisibilityHiZ::Get_MipCount() const noexcept
{
	return m_Impl->Ready ? static_cast<uint32_t>(m_Impl->MipUAVs.size()) : 0;
}
// 전달된 D3D 장치·컨텍스트에 필요한 compute 셰이더와 초기 자원을 준비한다. 완성된 내부 상태를 이후 Stage 또는 깊이 패스에서 사용한다.
// 호출 위치 · Renderer.cpp의 CRenderer::Prepare_GpuSceneVisibility가 새 CGpuVisibilityHiZ 후보를 만들고 Initialize 성공 후에만 m_GpuHiZ에 보관한다.
HRESULT CGpuVisibilityHiZ::Initialize(const wchar_t* directory)
{
	auto& s = *m_Impl;

	// 판단 1. 전달된 D3D 장치·컨텍스트에 필요한 compute 셰이더와 초기 자원을 준비한다. 완성된 내부 상태를 이후 Stage 또는 깊이 패스에서 사용한다.
	if (!s.Device || !s.Context || s.Device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0)
	{
		return E_NOINTERFACE;
	}

	HRESULT hr = Load_Compute(s.Device.Get(), directory, L"Shader_GpuHiZCopy.cso", s.Copy);

	if (FAILED(hr))
	{
		return hr;
	}

	return Load_Compute(s.Device.Get(), directory, L"Shader_GpuHiZReduce.cso", s.Reduce);
}
NS_END
