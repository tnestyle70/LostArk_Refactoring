#include "Material.h"
#include "Engine_StdDefines.h"
#include <bcrypt.h>
#include "Engine_RenderTypes.h"
#include "DirectXTK/DDSTextureLoader.h"
#include "DirectXTK/WICTextureLoader.h"
#include "BinaryAsset/ModelAssetData.h"
#include "Shader.h"
#include "GameInstance.h"
#include "Profiler.h"
#include <cwctype>
#include <cstring>

#pragma comment(lib, "bcrypt.lib")

#pragma pack(push, 1)

// 주요 사용 위치 · Material.cpp의 Load_TgaTexture
// LoadTgaTexture가 파일 앞부분에서 픽셀 크기·타입·원점 방향을 읽어 뒤따르는 픽셀 배열을 해석하는 데 사용한다.
struct TGA_HEADER
{
	uint8_t idLength;
	uint8_t colorMapType;
	uint8_t imageType;
	uint16_t colorMapFirst;
	uint16_t colorMapLength;
	uint8_t colorMapDepth;
	uint16_t xOrigin;
	uint16_t yOrigin;
	uint16_t width;
	uint16_t height;
	uint8_t bitsPerPixel;
	uint8_t descriptor;
};

#pragma pack(pop)

// 주요 사용 위치 · Material.cpp의 BuildRgbaMipChain
// BuildRgbaMipChain이 단계마다 폭·높이와 RGBA 바이트를 보관한다. LoadTgaTexture가 이 배열을 D3D 초기 서브리소스로 제출할 때까지 픽셀을 소유한다.
struct RGBA_MIP_LEVEL
{
	uint32_t width;
	uint32_t height;
	vector<uint8_t> pixels;
};

// 호출 위치 · Material.cpp의 Load_TgaTexture
// 기본 RGBA 픽셀에서 단계별 폭·높이에 맞춰 축소 픽셀을 생성한다. TGA 텍스처 생성이 이 밉 배열을 입력으로 쓴다.
static vector<RGBA_MIP_LEVEL> BuildRgbaMipChain(
	uint32_t width, uint32_t height, vector<uint8_t>&& rgba, bool_t isColorSlot)
{
	static const array<double, 256> srgbToLinear = []
	{
		array<double, 256> values{};

		for (size_t index = 0; index < values.size(); ++index)
		{
			const double value = static_cast<double>(index) / 255.0;
			values[index] = value <= 0.04045 ? value / 12.92 : pow((value + 0.055) / 1.055, 2.4);
		}

		return values;
	}();

	vector<RGBA_MIP_LEVEL> levels;
	// 판단 1. 디코딩한 픽셀 버퍼를 그대로 옮겨 첫 번째 밉 레벨의 모든 채널 값을 바이트 단위로 보존한다.
	levels.push_back({width, height, move(rgba)});

	while (levels.back().width > 1 || levels.back().height > 1)
	{
		const RGBA_MIP_LEVEL& source = levels.back();
		RGBA_MIP_LEVEL target{max(1u, source.width / 2), max(1u, source.height / 2), {}};
		target.pixels.resize(static_cast<size_t>(target.width) * target.height * 4);

		for (uint32_t y = 0; y < target.height; ++y)
		{
			const double top = static_cast<double>(y) * source.height / target.height;
			const double bottom = static_cast<double>(y + 1) * source.height / target.height;
			const uint32_t firstY = static_cast<uint32_t>(top);
			const uint32_t endY = min(source.height, static_cast<uint32_t>(ceil(bottom)));

			for (uint32_t x = 0; x < target.width; ++x)
			{
				const double left = static_cast<double>(x) * source.width / target.width;
				const double right = static_cast<double>(x + 1) * source.width / target.width;
				const uint32_t firstX = static_cast<uint32_t>(left);
				const uint32_t endX = min(source.width, static_cast<uint32_t>(ceil(right)));
				double sum[4]{};

				// 판단 1-1. 원본의 가로나 세로가 홀수여도 마지막 열과 행이 차지하는 면적만큼 평균에 반영한다.
				for (uint32_t sourceY = firstY; sourceY < endY; ++sourceY)
				{
					const double weightY =
						min(bottom, static_cast<double>(sourceY + 1)) - max(top, static_cast<double>(sourceY));

					for (uint32_t sourceX = firstX; sourceX < endX; ++sourceX)
					{
						const double weight = weightY * (min(right, static_cast<double>(sourceX + 1)) -
														 max(left, static_cast<double>(sourceX)));
						const size_t index = (static_cast<size_t>(sourceY) * source.width + sourceX) * 4;

						for (size_t channel = 0; channel < 4; ++channel)
						{
							const uint8_t value = source.pixels[index + channel];
							sum[channel] +=
								weight * ((isColorSlot && channel < 3) ? srgbToLinear[value]
																	   : static_cast<double>(value) / 255.0);
						}
					}
				}

				const double area = (right - left) * (bottom - top);
				const size_t index = (static_cast<size_t>(y) * target.width + x) * 4;

				for (size_t channel = 0; channel < 4; ++channel)
				{
					double value = clamp(sum[channel] / area, 0.0, 1.0);

					if (isColorSlot && channel < 3)
					{
						value = value <= 0.0031308 ? value * 12.92 : 1.055 * pow(value, 1.0 / 2.4) - 0.055;
					}

					target.pixels[index + channel] = static_cast<uint8_t>(clamp(lround(value * 255.0), 0l, 255l));
				}
			}
		}

		levels.push_back(move(target));
	}

	return levels;
}

// 호출 위치 · Material.cpp의 Load_Texture
// 원본 TGA 헤더·픽셀 배치를 검사해 RGBA 밉들을 구성하고 D3D 텍스처 뷰를 준비한다.
static HRESULT Load_TgaTexture(
	ComPtr<ID3D11Device> pDevice,
	const filesystem::path& path,
	bool_t isColorSlot,
	ComPtr<ID3D11ShaderResourceView>& pSRV)
{
	ifstream input(path, ios::binary);

	// 판단 1. 원본 TGA 헤더·픽셀 배치를 검사해 RGBA 밉들을 구성하고 D3D 텍스처 뷰를 준비한다.
	if (!input)
	{
		return E_FAIL;
	}

	const vector<uint8_t> bytes((istreambuf_iterator<char>(input)), istreambuf_iterator<char>());

	if (bytes.size() < sizeof(TGA_HEADER))
	{
		return E_FAIL;
	}

	TGA_HEADER header{};

	memcpy(&header, bytes.data(), sizeof(header));

	if (0 != header.colorMapType || (2 != header.imageType && 10 != header.imageType) ||
		(24 != header.bitsPerPixel && 32 != header.bitsPerPixel) || 0 == header.width || 0 == header.height)
	{
		return E_FAIL;
	}

	const size_t sourceStride = header.bitsPerPixel / 8;
	const size_t pixelCount = static_cast<size_t>(header.width) * header.height;
	vector<uint8_t> rgba(pixelCount * 4);
	size_t cursor = sizeof(TGA_HEADER) + header.idLength;
	size_t sourcePixel = 0;

	auto writePixel = [&](const uint8_t* source) -> bool_t
	{
		if (sourcePixel >= pixelCount)
		{
			return false;
		}

		const size_t sourceX = sourcePixel % header.width;
		const size_t sourceY = sourcePixel / header.width;
		const size_t targetX = (header.descriptor & 0x10) ? header.width - 1 - sourceX : sourceX;
		const size_t targetY = (header.descriptor & 0x20) ? sourceY : header.height - 1 - sourceY;
		const size_t target = (targetY * header.width + targetX) * 4;
		rgba[target + 0] = source[2];
		rgba[target + 1] = source[1];
		rgba[target + 2] = source[0];
		rgba[target + 3] = 4 == sourceStride ? source[3] : 255;
		++sourcePixel;
		return true;
	};

	if (2 == header.imageType)
	{
		// 판단 2. TGA의 압축 패킷을 풀 때 파일 바이트 수와 최종 픽셀 수는 서로 다르다. 출력 픽셀 수를 기준으로 패킷을 소비해 정해진 이미지 영역 안에서 끝낸다.
		while (sourcePixel < pixelCount)
		{
			if (cursor + sourceStride > bytes.size() || !writePixel(bytes.data() + cursor))
			{
				return E_FAIL;
			}

			cursor += sourceStride;
		}
	}
	else
	{
		while (sourcePixel < pixelCount)
		{
			if (cursor >= bytes.size())
			{
				return E_FAIL;
			}

			const uint8_t packet = bytes[cursor++];
			const size_t count = (packet & 0x7f) + 1;

			if (packet & 0x80)
			{
				if (cursor + sourceStride > bytes.size())
				{
					return E_FAIL;
				}

				const uint8_t* source = bytes.data() + cursor;
				cursor += sourceStride;

				for (size_t index = 0; index < count; ++index)
				{
					if (!writePixel(source))
					{
						return E_FAIL;
					}
				}
			}
			else
			{
				for (size_t index = 0; index < count; ++index)
				{
					if (cursor + sourceStride > bytes.size() || !writePixel(bytes.data() + cursor))
					{
						return E_FAIL;
					}

					cursor += sourceStride;
				}
			}
		}
	}

	const vector<RGBA_MIP_LEVEL> mipLevels = BuildRgbaMipChain(header.width, header.height, move(rgba), isColorSlot);
	vector<D3D11_SUBRESOURCE_DATA> initialData(mipLevels.size());

	for (size_t index = 0; index < mipLevels.size(); ++index)
	{
		initialData[index].pSysMem = mipLevels[index].pixels.data();
		initialData[index].SysMemPitch = mipLevels[index].width * 4;
	}

	D3D11_TEXTURE2D_DESC textureDesc{};
	textureDesc.Width = header.width;
	textureDesc.Height = header.height;
	textureDesc.MipLevels = static_cast<UINT>(mipLevels.size());
	textureDesc.ArraySize = 1;
	textureDesc.Format = isColorSlot ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
	textureDesc.SampleDesc.Count = 1;
	textureDesc.Usage = D3D11_USAGE_IMMUTABLE;
	textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

	ComPtr<ID3D11Texture2D> texture;

	if (FAILED(pDevice->CreateTexture2D(&textureDesc, initialData.data(), &texture)))
	{
		return E_FAIL;
	}

	return pDevice->CreateShaderResourceView(texture.Get(), nullptr, &pSRV);
}

/* 조명은 선형 공간에서 계산하므로 aiTextureType_DIFFUSE·EMISSIVE만 sRGB로 읽고, normal·specular·ORM·BASE_COLOR mask는 데이터 값으로 읽는다. 감마 인코딩은 후처리가 맡는다. */
// 호출 위치 · Material.cpp의 Add_Texture
static bool_t Is_ColorTextureSlot(aiTextureType type)
{
	return aiTextureType_DIFFUSE == type || aiTextureType_EMISSIVE == type;
}

// 호출 위치 · Material.cpp의 LoadSharedTexture
// 파일 형식과 색상 슬롯 여부에 맞춰 로더와 실효 색 공간을 정해 shader resource view를 생성한다.
static HRESULT Load_Texture(
	ComPtr<ID3D11Device> pDevice,
	const filesystem::path& path,
	bool_t isColorSlot,
	ComPtr<ID3D11ShaderResourceView>& pSRV,
	bool_t forceLinear = false)
{
	if (path.empty())
	{
		return E_FAIL;
	}

	wstring extension = path.extension().wstring();

	transform(extension.begin(), extension.end(), extension.begin(), towlower);

	// 판단 1. DDS는 저장한 밉과 포맷을 읽을 수 있는 전용 로더로 보낸다. 색 슬롯의 sRGB 처리와 선형 값 슬롯의 처리를 같은 텍스처로 혼동하지 않는다.
	if (L".dds" == extension)
	{
		return CreateDDSTextureFromFileEx(
			pDevice.Get(),
			path.c_str(),
			0,
			D3D11_USAGE_DEFAULT,
			D3D11_BIND_SHADER_RESOURCE,
			0,
			0,
			isColorSlot ? DDS_LOADER_FORCE_SRGB : (forceLinear ? DDS_LOADER_IGNORE_SRGB : DDS_LOADER_DEFAULT),
			nullptr,
			&pSRV);
	}

	if (L".tga" == extension)
	{
		return Load_TgaTexture(pDevice, path, isColorSlot, pSRV);
	}

	return CreateWICTextureFromFileEx(
		pDevice.Get(),
		path.c_str(),
		0,
		D3D11_USAGE_DEFAULT,
		D3D11_BIND_SHADER_RESOURCE,
		0,
		0,
		isColorSlot ? WIC_LOADER_FORCE_SRGB : (forceLinear ? WIC_LOADER_IGNORE_SRGB : WIC_LOADER_DEFAULT),
		nullptr,
		&pSRV);
}

// 최초 경로 요청의 실제 파일을 잠근 채 hash와 GPU upload를 수행한다.
// 같은 bytes를 가진 다른 경로가 잘못된 내용으로 게시된 cache를 공유하지 않도록 쓰기와 교체를 막는다.
// 주요 사용 위치 · Material.cpp의 HashTextureFile
struct TEXTURE_FILE_READ_SCOPE final
{
	TEXTURE_FILE_READ_SCOPE& operator=(const TEXTURE_FILE_READ_SCOPE&) = delete;
	HANDLE file = INVALID_HANDLE_VALUE;

public:
	TEXTURE_FILE_READ_SCOPE() = default;
	TEXTURE_FILE_READ_SCOPE(const TEXTURE_FILE_READ_SCOPE&) = delete;
	// 내용 해시와 업로드 사이에 파일이 바뀌지 않도록 잡은 Win32 파일 핸들을 범위 종료 시 닫는다.
	// 호출 위치 · Material.cpp의 LoadSharedTexture에서 생성한 지역 TEXTURE_FILE_READ_SCOPE의 범위를 벗어나면 소멸자가 호출된다.
	~TEXTURE_FILE_READ_SCOPE()
	{
		// 판단 1. 내용 해시와 업로드 사이에 파일이 바뀌지 않도록 잡은 Win32 파일 핸들을 범위 종료 시 닫는다.
		if (file != INVALID_HANDLE_VALUE)
		{
			CloseHandle(file);
		}
	}
};

// 대표 호출 위치 · Material.cpp의 HashTextureFile
// 현재 파일 크기·수정 시각을 예상값과 대조해 검증 이후 바뀐 입력은 재시도 대상으로 구별한다.
static HRESULT Check_TextureFileStamp(
	const filesystem::path& path, const uintmax_t expectedSize, const filesystem::file_time_type expectedModified)
{
	error_code error;
	const auto size = filesystem::file_size(path, error);

	// 판단 1. 현재 파일 크기·수정 시각을 예상값과 대조해 검증 이후 바뀐 입력은 재시도 대상으로 구별한다.
	if (error)
	{
		return HRESULT_FROM_WIN32(error.value());
	}

	const auto modified = filesystem::last_write_time(path, error);

	if (error)
	{
		return HRESULT_FROM_WIN32(error.value());
	}

	return size == expectedSize && modified == expectedModified ? S_OK : HRESULT_FROM_WIN32(ERROR_RETRY);
}

// 호출 위치 · Material.cpp의 LoadSharedTexture
// 텍스처 파일에서 내용 digest를 계산하고 입력이 검사 도중 바뀌었는지 확인해 공유 텍스처 키를 준비한다.
static HRESULT HashTextureFile(
	const filesystem::path& path,
	const uintmax_t expectedSize,
	const filesystem::file_time_type expectedModified,
	TEXTURE_FILE_READ_SCOPE& readScope,
	array<unsigned char, 32>& digest)
{
	readScope.file = CreateFileW(
		path.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
		nullptr);

	if (readScope.file == INVALID_HANDLE_VALUE)
	{
		return HRESULT_FROM_WIN32(GetLastError());
	}

	const HRESULT before = Check_TextureFileStamp(path, expectedSize, expectedModified);

	if (FAILED(before))
	{
		return before;
	}

	// 판단 1. HashTextureFile이 읽는 파일 하나의 BCrypt 핸들을 소유해 실패·예외 때도 해시와 알고리즘을 순서대로 닫는다.
	// 사용 위치 · Material.cpp의 HashTextureFile.
	struct HASH_SCOPE final
	{
		BCRYPT_ALG_HANDLE algorithm = nullptr;
		BCRYPT_HASH_HANDLE hash = nullptr;
		// 해시 계산 경로가 끝나면 BCrypt 해시 객체와 알고리즘 공급자를 역순으로 해제한다.
		// 호출 위치 · Material.cpp의 HashTextureFile에서 생성한 지역 HASH_SCOPE의 범위를 벗어나면 소멸자가 호출된다.
		~HASH_SCOPE()
		{
			// 판단 1. 해시 계산 경로가 끝나면 BCrypt 해시 객체와 알고리즘 공급자를 역순으로 해제한다.
			if (hash)
			{
				BCryptDestroyHash(hash);
			}

			if (algorithm)
			{
				BCryptCloseAlgorithmProvider(algorithm, 0);
			}
		}
	} hashScope;
	NTSTATUS status = BCryptOpenAlgorithmProvider(&hashScope.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0);

	if (status < 0)
	{
		return HRESULT_FROM_NT(status);
	}

	status = BCryptCreateHash(hashScope.algorithm, &hashScope.hash, nullptr, 0, nullptr, 0, 0);

	if (status < 0)
	{
		return HRESULT_FROM_NT(status);
	}

	// 판단 2. 전체 DDS/TGA를 한 번 더 메모리에 보유하지 않고 일정 크기 버퍼로 fingerprint를 계산한다.
	array<unsigned char, 64u * 1024u> buffer{};
	uintmax_t bytesRead = 0u;

	for (;;)
	{
		DWORD count = 0u;

		if (!ReadFile(readScope.file, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr))
		{
			return HRESULT_FROM_WIN32(GetLastError());
		}

		if (count == 0u)
		{
			break;
		}

		bytesRead += count;

		if (bytesRead > expectedSize)
		{
			return HRESULT_FROM_WIN32(ERROR_RETRY);
		}

		status = BCryptHashData(hashScope.hash, buffer.data(), count, 0);

		if (status < 0)
		{
			return HRESULT_FROM_NT(status);
		}
	}

	if (bytesRead != expectedSize)
	{
		return HRESULT_FROM_WIN32(ERROR_RETRY);
	}

	status = BCryptFinishHash(hashScope.hash, digest.data(), static_cast<ULONG>(digest.size()), 0);

	if (status < 0)
	{
		return HRESULT_FROM_NT(status);
	}

	return Check_TextureFileStamp(path, expectedSize, expectedModified);
}

// 대표 호출 위치 · Material.cpp의 Add_Texture
// 파일 내용·장치·실효 로더 조건이 같은 재질 입력을 공유한다. 키별 로드를 직렬화하고 살아 있는 뷰만 재사용한다.
static HRESULT LoadSharedTexture(
	ComPtr<ID3D11Device> device,
	vector<shared_ptr<ComPtr<ID3D11ShaderResourceView>>>& owners,
	const filesystem::path& path,
	bool_t srgb,
	ComPtr<ID3D11ShaderResourceView>& view,
	bool_t forceLinear = false)
{
	auto* profiler = CGameInstance::Get().Get_Profiler();

	if (profiler)
	{
		profiler->Add_Counter(Engine::EProfilerCounter::TextureRequests);
	}

	if (path.empty())
	{
		return E_INVALIDARG;
	}

	error_code error;
	const auto size = filesystem::file_size(path, error);

	if (error)
	{
		return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
	}

	const auto modified = filesystem::last_write_time(path, error);

	if (error)
	{
		return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
	}

	wstring normalized = path.lexically_normal().wstring();
	std::transform(normalized.begin(), normalized.end(), normalized.begin(), towlower);

	// 판단 1. sRGB 강제 로드는 forceLinear를 소비하지 않는다. 기존 색 공간 구분과 file stamp는 유지한다.
	const bool_t effectiveForceLinear = forceLinear && !srgb;
	const wstring deviceAndOptions = std::to_wstring(reinterpret_cast<uintptr_t>(device.Get())) + L":" +
									 std::to_wstring(srgb) + L":" + std::to_wstring(effectiveForceLinear) + L":";
	const wstring key = deviceAndOptions + normalized + L":" + std::to_wstring(size) + L":" +
						std::to_wstring(modified.time_since_epoch().count());
	// LoadSharedTexture에서 같은 키의 업로드를 mutex로 직렬화한다. 뷰를 약한 참조로만 캐시해 재질이 모두 사라지면 텍스처 수명도 끝날 수 있다.
	// 사용 위치 · Material.cpp의 LoadSharedTexture
	struct TEXTURE_LOAD_ENTRY final
	{
		mutex loadMutex;
		weak_ptr<ComPtr<ID3D11ShaderResourceView>> texture;
	};
	using TEXTURE_CACHE = unordered_map<wstring, shared_ptr<TEXTURE_LOAD_ENTRY>>;
	static mutex cacheMutex;
	static TEXTURE_CACHE pathCache;
	static TEXTURE_CACHE contentCache;
	static size_t pathInsertions = 0u;
	static size_t contentInsertions = 0u;

	// 두 table의 구조 변경만 잠근다. 파일 hash와 GPU 생성은 해당 entry 잠금 아래에서 진행한다.
	const auto findEntry =
		[&](TEXTURE_CACHE& cache, size_t& insertions, const wstring& cacheKey) -> shared_ptr<TEXTURE_LOAD_ENTRY>
	{
		lock_guard<mutex> lock(cacheMutex);
		const auto found = cache.find(cacheKey);

		if (found != cache.end())
		{
			return found->second;
		}

		if ((++insertions % 256u) == 0u)
		{
			std::erase_if(
				cache,
				[](const auto& pair)
				{
					if (pair.second.use_count() != 1)
					{
						return false;
					}

					unique_lock<mutex> idleLock(pair.second->loadMutex, std::try_to_lock);

					return idleLock.owns_lock() && pair.second->texture.expired();
				});
		}

		auto entry = std::make_shared<TEXTURE_LOAD_ENTRY>();
		cache.emplace(cacheKey, entry);
		return entry;
	};
	shared_ptr<TEXTURE_LOAD_ENTRY> pathEntry;
	{
		// Engine::CProfilerScope lookupScope(CGameInstance::Get().Get_Profiler(), "Texture.Cache.Lookup");
		pathEntry = findEntry(pathCache, pathInsertions, key);
	}
	unique_lock<mutex> pathLock;
	{
		// Engine::CProfilerScope waitScope(CGameInstance::Get().Get_Profiler(), "Texture.Cache.SameKeyWait");
		pathLock = unique_lock<mutex>(pathEntry->loadMutex);
	}
	auto shared = pathEntry->texture.lock();

	if (!shared)
	{
		TEXTURE_FILE_READ_SCOPE readScope;
		array<unsigned char, 32> digest{};
		HRESULT result = HashTextureFile(path, size, modified, readScope, digest);

		if (FAILED(result))
		{
			return result;
		}

		wstring extension = path.extension().wstring();
		std::transform(extension.begin(), extension.end(), extension.begin(), towlower);
		wstring contentKey = deviceAndOptions + extension + L":";
		constexpr wchar_t hex[] = L"0123456789abcdef";

		for (const unsigned char byte : digest)
		{
			contentKey.push_back(hex[byte >> 4]);
			contentKey.push_back(hex[byte & 15u]);
		}

		auto contentEntry = findEntry(contentCache, contentInsertions, contentKey);
		unique_lock<mutex> contentLock(contentEntry->loadMutex);
		shared = contentEntry->texture.lock();

		const bool_t contentHit = static_cast<bool_t>(shared);

		if (!shared)
		{
			// Engine::CProfilerScope loadScope(CGameInstance::Get().Get_Profiler(), "Texture.Load.FileAndUpload");
			shared = std::make_shared<ComPtr<ID3D11ShaderResourceView>>();
			result = Load_Texture(device, path, srgb, *shared, forceLinear);

			if (FAILED(result))
			{
				return result;
			}
		}

		// 판단 2. readScope가 쓰기와 파일 교체를 막은 상태에서 다시 확인한 뒤 두 cache에 함께 게시한다.
		// 실패는 이전 성공 자원과 호출자의 view를 건드리지 않으며 다음 요청이 재시도할 수 있다.
		result = Check_TextureFileStamp(path, size, modified);

		if (FAILED(result))
		{
			return result;
		}

		contentEntry->texture = shared;
		pathEntry->texture = shared;

		if (profiler)
		{
			profiler->Add_Counter(
				contentHit ? Engine::EProfilerCounter::TextureContentHits
						   : Engine::EProfilerCounter::TextureUniqueSrvs);
		}
	}
	else if (profiler)
	{
		profiler->Add_Counter(Engine::EProfilerCounter::TexturePathHits);
	}

	view = *shared;
	owners.push_back(std::move(shared));

	return S_OK;
}

// 호출 위치 · Material.cpp의 CMaterial::Initialize
// 텍스처 경로에서 공유 가능한 GPU 뷰를 얻어 해당 재질 슬롯에 보관하고 생성 실패를 호출자에게 전달한다.
static HRESULT Add_Texture(
	ComPtr<ID3D11Device> pDevice,
	vector<shared_ptr<ComPtr<ID3D11ShaderResourceView>>>& owners,
	const filesystem::path& path,
	aiTextureType type,
	vector<ComPtr<ID3D11ShaderResourceView>> (&textures)[AI_TEXTURE_TYPE_MAX])
{
	// 판단 1. 텍스처 경로에서 공유 가능한 GPU 뷰를 얻어 해당 재질 슬롯에 보관하고 생성 실패를 호출자에게 전달한다.
	if (path.empty())
	{
		return S_OK;
	}

	ComPtr<ID3D11ShaderResourceView> resource;
	const HRESULT result = LoadSharedTexture(pDevice, owners, path, Is_ColorTextureSlot(type), resource);

	if (FAILED(result))
	{
		wstring message = L"[CMaterial] Texture load failed: ";
		message += path.wstring();
		message += L"\n";
		OutputDebugStringW(message.c_str());
		return result;
	}

	textures[type].push_back(resource);

	return S_OK;
}

// 호출 위치 · Material.cpp의 CMaterial::Initialize
// 단색 픽셀과 형식·장치에 대응하는 기본 뷰를 준비해 텍스처가 필요한 재질 슬롯에 공급한다.
static HRESULT Add_SolidTexture(
	ComPtr<ID3D11Device> pDevice,
	vector<shared_ptr<ComPtr<ID3D11ShaderResourceView>>>& owners,
	uint32_t rgba,
	aiTextureType type,
	vector<ComPtr<ID3D11ShaderResourceView>> (&textures)[AI_TEXTURE_TYPE_MAX])
{
	if (!pDevice)
	{
		return E_INVALIDARG;
	}

	// 판단 1. 모델의 빈 재질 슬롯마다 같은 1px 자원을 만들면 드라이버와 캡처 도구의 자원 추적 비용이 누적된다.
	// 기존 UNORM 형식과 RGBA는 유지하고 같은 device의 불변 자원만 공유한다. 실제 수명은 재질이 소유한다.
	using SOLID_TEXTURE_KEY = std::pair<uintptr_t, uint32_t>;
	static mutex cacheMutex;
	static map<SOLID_TEXTURE_KEY, weak_ptr<ComPtr<ID3D11ShaderResourceView>>> cache;
	const SOLID_TEXTURE_KEY key{reinterpret_cast<uintptr_t>(pDevice.Get()), rgba};
	shared_ptr<ComPtr<ID3D11ShaderResourceView>> shared;
	{
		// 1px 생성까지 잠가 병렬 모델 준비도 같은 자원을 중복 생성하지 않게 한다.
		lock_guard<mutex> lock(cacheMutex);
		const auto found = cache.find(key);

		if (found != cache.end())
		{
			shared = found->second.lock();
		}

		if (!shared)
		{
			std::erase_if(
				cache,
				[](const auto& entry)
				{
					return entry.second.expired();
				});
			D3D11_TEXTURE2D_DESC textureDesc{};
			textureDesc.Width = 1;
			textureDesc.Height = 1;
			textureDesc.MipLevels = 1;
			textureDesc.ArraySize = 1;
			textureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			textureDesc.SampleDesc.Count = 1;
			textureDesc.Usage = D3D11_USAGE_IMMUTABLE;
			textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			D3D11_SUBRESOURCE_DATA initialData{};
			initialData.pSysMem = &rgba;
			initialData.SysMemPitch = sizeof(rgba);
			ComPtr<ID3D11Texture2D> texture;
			const HRESULT textureResult = pDevice->CreateTexture2D(&textureDesc, &initialData, &texture);

			if (FAILED(textureResult))
			{
				return textureResult;
			}

			shared = std::make_shared<ComPtr<ID3D11ShaderResourceView>>();

			const HRESULT viewResult =
				pDevice->CreateShaderResourceView(texture.Get(), nullptr, shared->GetAddressOf());

			if (FAILED(viewResult))
			{
				return viewResult;
			}

			// 판단 1-1. 실패 자원은 cache에 넣지 않으므로 뒤의 정상 요청이 다시 생성할 수 있다.
			cache.emplace(key, shared);
		}
	}
	owners.push_back(shared);
	textures[type].push_back(*shared);

	return S_OK;
}

NS_BEGIN(Engine)
// 호출 위치 · Material.cpp의 CMaterial::Create
// Create가 넘긴 장치와 컨텍스트를 보관해 뒤이은 Initialize와 렌더 시 텍스처 준비·바인딩에 사용한다.
CMaterial::CMaterial(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pDevice{pDevice}, m_pContext{pContext}
{
}

// 모델이 마지막 재질 참조를 놓으면 이 재질이 가진 텍스처·오버라이드와 장치 참조도 함께 정리된다.
// 호출 위치 · Material.cpp의 CMaterial::Create에서 만든 CMaterial의 소유 수명이 끝날 때 C++ 해제 경로가 소멸자를 호출한다.
CMaterial::~CMaterial()
{
}

// 대표 호출 위치 · Material.cpp의 CMaterial::Initialize
// AI 텍스처 종류와 슬롯 인덱스가 보관한 배열에 존재하는지 확인한다.
bool_t CMaterial::Has_Texture(aiTextureType eType, uint32_t iTextureIndex) const
{
	return eType < AI_TEXTURE_TYPE_MAX && iTextureIndex < m_Textures[eType].size();
}

// 호출 위치 · Material.cpp의 CMaterial::Create
// 원본 재질 설명과 모델 경로를 이용해 표면 파라미터·텍스처 슬롯을 준비한다. 생성 실패는 팩토리가 후보를 폐기하도록 전달한다.
HRESULT CMaterial::Initialize(const aiMaterial* pAIMaterial, const char_t* pModelFilePath)
{
	aiString materialName;

	// 판단 1. 원본 재질 설명과 모델 경로를 이용해 표면 파라미터·텍스처 슬롯을 준비한다. 생성 실패는 팩토리가 후보를 폐기하도록 전달한다.
	if (AI_SUCCESS == pAIMaterial->Get(AI_MATKEY_NAME, materialName))
	{
		m_strName = materialName.C_Str();
	}

	char_t szDrive[MAX_PATH] = {};
	char_t szDir[MAX_PATH] = {};

	_splitpath_s(pModelFilePath, szDrive, MAX_PATH, szDir, MAX_PATH, nullptr, 0, nullptr, 0);

	for (uint32_t i = 0; i < AI_TEXTURE_TYPE_MAX; i++)
	{
		uint32_t iNumTextures = pAIMaterial->GetTextureCount(static_cast<aiTextureType>(i));

		m_Textures[i].reserve(iNumTextures);

		for (uint32_t j = 0; j < iNumTextures; j++)
		{
			ComPtr<ID3D11ShaderResourceView> pSRV = {nullptr};

			aiString strTextureFilePath = {};

			if (FAILED(pAIMaterial->GetTexture(static_cast<aiTextureType>(i), j, &strTextureFilePath)))
			{
				return E_FAIL;
			}

			char_t szFileName[MAX_PATH] = {};
			char_t szEXT[MAX_PATH] = {};

			_splitpath_s(strTextureFilePath.C_Str(), nullptr, 0, nullptr, 0, szFileName, MAX_PATH, szEXT, MAX_PATH);

			char_t szFullPath[MAX_PATH] = {};

			strcpy_s(szFullPath, szDrive);
			strcat_s(szFullPath, szDir);
			strcat_s(szFullPath, szFileName);
			strcat_s(szFullPath, szEXT);

			tchar_t szTextureFilePath[MAX_PATH] = {};

			MultiByteToWideChar(CP_ACP, 0, szFullPath, strlen(szFullPath), szTextureFilePath, MAX_PATH);

			HRESULT hr = {};

			if (false == strcmp(szEXT, ".dds"))
			{
				hr = CreateDDSTextureFromFile(m_pDevice.Get(), szTextureFilePath, nullptr, &pSRV);
			}
			else if (false == strcmp(szEXT, ".tga"))
			{
				hr = E_FAIL;
			}
			else
			{
				hr = CreateWICTextureFromFile(m_pDevice.Get(), szTextureFilePath, nullptr, &pSRV);
			}

			m_Textures[i].push_back(pSRV);
		}
	}

	return S_OK;
}

// 호출 위치 · Material.cpp의 CMaterial::Create
// 원본 재질 설명과 모델 경로를 이용해 표면 파라미터·텍스처 슬롯을 준비한다. 생성 실패는 팩토리가 후보를 폐기하도록 전달한다.
HRESULT CMaterial::Initialize(const MODEL_MATERIAL_DATA& material)
{
	m_strName = material.name;
	m_iNameHash = material.nameHash;
	m_iDiffuseMirrorU = material.diffuseMirrorU ? 1u : 0u;

	const filesystem::path& compatibleDiffusePath =
		material.diffusePath.empty() ? material.emissivePath : material.diffusePath;

	if (compatibleDiffusePath.empty())
	{
		if (FAILED(Add_SolidTexture(m_pDevice, m_SharedTextureViews, 0xff4d4d4d, aiTextureType_DIFFUSE, m_Textures)))
		{
			return E_FAIL;
		}
	}
	else if (
		FAILED(Add_Texture(m_pDevice, m_SharedTextureViews, compatibleDiffusePath, aiTextureType_DIFFUSE, m_Textures)))
	{
		return E_FAIL;
	}

	// 판단 1-1. 법선·반사광·발광·불투명도와 PBR 채널은 서로 다른 재질 슬롯에 들어간다.
	// 앞선 텍스처 준비가 실패하면 뒤 슬롯을 채우지 않고 재질 초기화를 중단한다.
	if (FAILED(Add_Texture(m_pDevice, m_SharedTextureViews, material.normalPath, aiTextureType_NORMALS, m_Textures)) ||
		FAILED(
			Add_Texture(m_pDevice, m_SharedTextureViews, material.specularPath, aiTextureType_SPECULAR, m_Textures)) ||
		FAILED(
			Add_Texture(m_pDevice, m_SharedTextureViews, material.emissivePath, aiTextureType_EMISSIVE, m_Textures)) ||
		FAILED(Add_Texture(m_pDevice, m_SharedTextureViews, material.opacityPath, aiTextureType_OPACITY, m_Textures)) ||
		FAILED(Add_Texture(m_pDevice, m_SharedTextureViews, material.ormPath, aiTextureType_UNKNOWN, m_Textures)) ||
		FAILED(
			Add_Texture(m_pDevice, m_SharedTextureViews, material.metallicPath, aiTextureType_METALNESS, m_Textures)) ||
		FAILED(Add_Texture(
			m_pDevice,
			m_SharedTextureViews,
			material.roughnessPath,
			aiTextureType_DIFFUSE_ROUGHNESS,
			m_Textures)) ||
		FAILED(Add_Texture(
			m_pDevice,
			m_SharedTextureViews,
			material.ambientOcclusionPath,
			aiTextureType_AMBIENT_OCCLUSION,
			m_Textures)))
	{
		return E_FAIL;
	}

	/* 색상 mask는 데이터다. IsColorTextureSlot에 없는 BASE_COLOR 슬롯은 sRGB 변환 없이 읽는다. */
	if (FAILED(
			Add_Texture(m_pDevice, m_SharedTextureViews, material.colorMaskPath, aiTextureType_BASE_COLOR, m_Textures)))
	{
		return E_FAIL;
	}

	m_ColorTint = material.colorTint;
	m_ColorTint.isEnabled = material.colorTint.isEnabled && Has_Texture(aiTextureType_BASE_COLOR);
	m_ColorTint.isHairMask = !material.colorMaskPath.empty() && material.colorMaskPath == material.diffusePath;
	m_AuthoredColorTint = m_ColorTint;
	m_Surface = material.surface;

	// 판단 1. low proxy 패키지의 원본 파일 freshness는 BG/overlay의 재질 입력을 모두 추적한다.
	// 경로 수집은 원본 재질 적격 승인이 아니므로 Can_BakeStaticProxy의 엄격 BG 조건은 유지한다.
	if (m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED ||
		m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE)
	{
		for (const auto* path :
			 {&material.diffusePath,
			  &material.normalPath,
			  &material.specularPath,
			  &material.emissivePath,
			  &material.surfaceDiffusePath,
			  &material.surfaceNormalPath,
			  &material.surfaceSpecularPath,
			  &material.detailNormalPath,
			  &material.overlayDiffusePath,
			  &material.overlayNormalPath,
			  &material.surfaceEmissivePath,
			  &material.bakedAveragePath,
			  &material.bakedDirectionalPath,
			  &material.staticShadowPath})
		{
			if (path->empty())
			{
				continue;
			}

			const auto normalized = path->lexically_normal();

			if (std::find(m_StaticProxySourcePaths.begin(), m_StaticProxySourcePaths.end(), normalized) ==
				m_StaticProxySourcePaths.end())
			{
				STATIC_PROXY_FILE_STAMP stamp;
				error_code error;
				stamp.size = filesystem::file_size(normalized, error);

				if (!error)
				{
					stamp.modified = filesystem::last_write_time(normalized, error);
					stamp.valid = !error;
				}

				m_StaticProxySourcePaths.push_back(normalized);
				m_StaticProxySourceStamps.push_back(stamp);
			}
		}
	}

	if (m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_LANDSCAPE_OPAQUE)
	{
		const auto& source = m_Surface.sourceLandscape;
		const auto& paths = material.sourceLandscapeTextures;

		if (!source.Has_ValidInputs() || (m_Surface.hasStaticShadow && !m_Surface.hasBakedLighting) ||
			m_Surface.hasEnvironmentCube || m_Surface.hasSourceIndirect || m_Surface.hasEmissive)
		{
			return E_INVALIDARG;
		}

		const auto load = [&](bool required,
							  const filesystem::path& path,
							  bool srgb,
							  ComPtr<ID3D11ShaderResourceView>& texture) -> HRESULT
		{
			if (!required)
			{
				return path.empty() ? S_OK : E_INVALIDARG;
			}

			if (path.empty() || FAILED(LoadSharedTexture(m_pDevice, m_SharedTextureViews, path, srgb, texture, true)))
			{
				return E_FAIL;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
			texture->GetDesc(&desc);
			return desc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D ? S_OK : E_INVALIDARG;
		};

		for (uint32_t i = 0u; i < SOURCE_LANDSCAPE_LAYER_COUNT; ++i)
		{
			if (FAILED(load(
					(source.layerMask & (1u << i)) != 0u,
					paths.diffuse[i],
					source.diffuseSRGB[i],
					m_SourceLandscapeDiffuse[i])) ||
				FAILED(load((source.normalMask & (1u << i)) != 0u, paths.normal[i], false, m_SourceLandscapeNormal[i])))
			{
				return E_FAIL;
			}

			// 판단 2. 기존 진단용 diffuse view를 유지하고, painted 계산에는 아래에서 선택한 전체 layer를 전달한다.
			if (!m_SurfaceDiffuse && m_SourceLandscapeDiffuse[i])
			{
				m_SurfaceDiffuse = m_SourceLandscapeDiffuse[i];
			}
		}

		for (uint32_t i = 0u; i < SOURCE_LANDSCAPE_WEIGHTMAP_COUNT; ++i)
		{
			if (FAILED(load(i < source.weightmapCount, paths.weightmaps[i], false, m_SourceLandscapeWeights[i])))
			{
				return E_FAIL;
			}
		}

		if (FAILED(load(true, paths.heightmap, false, m_SourceLandscapeHeight)) ||
			FAILED(load(
				m_Surface.hasBakedLighting,
				material.bakedAveragePath,
				m_Surface.bakedLightingSRGB,
				m_BakedAverage)) ||
			FAILED(load(
				m_Surface.hasBakedLighting,
				material.bakedDirectionalPath,
				m_Surface.bakedLightingSRGB,
				m_BakedDirectional)) ||
			FAILED(load(m_Surface.hasStaticShadow, material.staticShadowPath, false, m_StaticShadow)))
		{
			return E_FAIL;
		}

		if (m_Surface.hasStaticShadow)
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC shadow{};

			m_StaticShadow->GetDesc(&shadow);

			if (shadow.Format != DXGI_FORMAT_R8_UNORM)
			{
				return E_INVALIDARG;
			}
		}

		return S_OK;
	}

	if (m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		const auto mask = m_Surface.sourceCharacter.baseTextureMask | m_Surface.sourceCharacter.lightTextureMask;

		for (uint32_t index = 0u; index < SOURCE_CHARACTER_TEXTURE_COUNT; ++index)
		{
			if ((mask & (1u << index)) == 0u)
			{
				continue;
			}

			const auto& input = material.sourceCharacterTextures[index];

			if (FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					input.path,
					input.srgb,
					m_SourceCharacterTextures[index],
					true)))
			{
				return E_FAIL;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC desc{};

			m_SourceCharacterTextures[index]->GetDesc(&desc);

			if (desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
			{
				return E_INVALIDARG;
			}
		}

		if (m_Surface.hasStaticShadow)
		{
			if (FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.staticShadowPath,
					false,
					m_StaticShadow,
					true)))
			{
				return E_FAIL;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC shadow{};

			m_StaticShadow->GetDesc(&shadow);

			if (shadow.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || shadow.Format != DXGI_FORMAT_R8_UNORM)
			{
				return E_INVALIDARG;
			}
		}

		if (m_Surface.hasBakedLighting)
		{
			const uint32_t program = m_Surface.sourceCharacter.program;
			const bool supportsBaked =
				(program >= 80u && program <= 83u) ||
				(program >= 40u && program <= 63u && program != 47u && program != 53u && program != 55u) ||
				program == 209u || program == 210u || (program >= 214u && program <= 234u) || program == 237u ||
				(program >= 1100u && program <= 1166u) || (program >= 1400u && program <= 1413u);

			if (!supportsBaked ||
				FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.bakedAveragePath,
					m_Surface.bakedLightingSRGB,
					m_BakedAverage,
					true)) ||
				FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.bakedDirectionalPath,
					m_Surface.bakedLightingSRGB,
					m_BakedDirectional,
					true)))
			{
				return E_FAIL;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC average{}, directional{};

			m_BakedAverage->GetDesc(&average);
			m_BakedDirectional->GetDesc(&directional);

			if (average.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D ||
				directional.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
			{
				return E_INVALIDARG;
			}
		}

		m_AuthoredSourceCharacter = m_Surface.sourceCharacter;
		return S_OK;
	}

	if (m_Surface.hasEmissive)
	{
		if ((m_Surface.family != MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::PBR_OPAQUE &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED) ||
			FAILED(LoadSharedTexture(
				m_pDevice,
				m_SharedTextureViews,
				material.surfaceEmissivePath,
				m_Surface.emissiveSRGB,
				m_SurfaceEmissive,
				true)))
		{
			OutputDebugStringA(("[CMaterial] Source emissive input load failed: " + m_strName + "\n").c_str());
			return E_FAIL;
		}

		D3D11_SHADER_RESOURCE_VIEW_DESC emissive{};

		m_SurfaceEmissive->GetDesc(&emissive);

		if (emissive.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
		{
			return E_INVALIDARG;
		}
	}

	if (MODEL_SURFACE_FAMILY::LEGACY != m_Surface.family)
	{
		const bool sourceSpecial = m_Surface.family >= MODEL_SURFACE_FAMILY::SOURCE_SNOWICE_OPAQUE &&
								   m_Surface.family <= MODEL_SURFACE_FAMILY::SOURCE_WET_OPAQUE;
		const auto& diffuse = material.surfaceDiffusePath.empty() ? material.diffusePath : material.surfaceDiffusePath;

		// 판단 2-1. 확산 텍스처는 모든 대상에 필요하다.
		// 원본 overlay·배경·풀·특수 재질을 제외한 경로에서만 반사를 요구하며, PBR 이외에는 법선 경로도 필요하다.
		// 필요한 공유 뷰를 못 만들면 재질 이름을 남긴다.
		if (diffuse.empty() ||
			(m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED && !sourceSpecial &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::PBR_OPAQUE &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE && material.normalPath.empty()) ||
			(m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED && !sourceSpecial &&
			 material.reflectionPath.empty()) ||
			// 경로 조건을 통과하고 나서야 공유 텍스처를 읽는다.
			// 확산 뷰가 실패하면 선택적인 반사 뷰 로드는 호출되지 않는다.
			FAILED(LoadSharedTexture(
				m_pDevice,
				m_SharedTextureViews,
				diffuse,
				m_Surface.diffuseSRGB,
				m_SurfaceDiffuse,
				true)) ||
			(m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED &&
			 m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED && !sourceSpecial &&
			 FAILED(LoadSharedTexture(
				 m_pDevice,
				 m_SharedTextureViews,
				 material.reflectionPath,
				 m_Surface.reflectionSRGB,
				 m_SurfaceReflection,
				 true))))
		{
			OutputDebugStringA(("[CMaterial] Source surface texture load failed: " + m_strName + "\n").c_str());
			return E_FAIL;
		}

		if (m_Surface.family == MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE ||
			m_Surface.family == MODEL_SURFACE_FAMILY::PBR_OPAQUE)
		{
			if (FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.surfaceNormalPath,
					false,
					m_SurfaceNormal,
					true)) ||
				FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.detailNormalPath,
					false,
					m_SurfaceDetailNormal,
					true)) ||
				FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.surfaceORMPath,
					m_Surface.ormSRGB,
					m_SurfaceORM,
					true)))
			{
				OutputDebugStringA(("[CMaterial] PBR input load failed: " + m_strName + "\n").c_str());
				return E_FAIL;
			}
		}

		if (m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED ||
			m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED)
		{
			const uint32_t flags = m_Surface.sourceFoliageFlags;

			if (((flags & 1u) && FAILED(LoadSharedTexture(
									 m_pDevice,
									 m_SharedTextureViews,
									 material.surfaceNormalPath,
									 false,
									 m_SurfaceNormal,
									 true))) ||
				((flags & 8u) && FAILED(LoadSharedTexture(
									 m_pDevice,
									 m_SharedTextureViews,
									 material.surfaceSpecularPath,
									 m_Surface.specularSRGB,
									 m_SurfaceSpecular,
									 true))) ||
				(m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED && FAILED(LoadSharedTexture(
																						m_pDevice,
																						m_SharedTextureViews,
																						material.sourceFoliageMaskPath,
																						m_Surface.sourceFoliageMaskSRGB,
																						m_SourceFoliageMask,
																						true))))
			{
				return E_FAIL;
			}

			for (const auto& texture : {m_SurfaceDiffuse, m_SurfaceNormal, m_SurfaceSpecular, m_SourceFoliageMask})
			{
				if (!texture)
				{
					continue;
				}

				D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
				texture->GetDesc(&desc);

				if (desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
				{
					return E_INVALIDARG;
				}
			}
		}

		if (sourceSpecial)
		{
			const auto& special = m_Surface.sourceSpecial;
			const bool ice = m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_SNOWICE_OPAQUE;
			const bool blend = m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_VERTEXBLEND_OPAQUE;
			const auto load = [&](bool required,
								  const filesystem::path& path,
								  bool srgb,
								  ComPtr<ID3D11ShaderResourceView>& texture) -> HRESULT
			{
				if (!required)
				{
					return S_OK;
				}

				const auto hr = LoadSharedTexture(m_pDevice, m_SharedTextureViews, path, srgb, texture, true);

				if (FAILED(hr))
				{
					return hr;
				}

				D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
				texture->GetDesc(&desc);
				return desc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D ? S_OK : E_INVALIDARG;
			};

			// 판단 2-2. 표면 법선은 항상 읽는다.
			// 블렌드·얼음 여부와 채널 비트에 따라 반사/반짝임, 세부 법선, 오버레이와 G/B 층을 선택하고 필요한 텍스처 하나라도 실패하면 초기화를 멈춘다.
			if (FAILED(load(true, material.surfaceNormalPath, false, m_SurfaceNormal)) ||
				FAILED(load(!blend, material.reflectionPath, m_Surface.reflectionSRGB, m_SurfaceReflection)) ||
				FAILED(load(
					!blend && (!ice || (special.flags & 2u)),
					material.surfaceSpecularPath,
					m_Surface.specularSRGB,
					m_SurfaceSpecular)) ||
				FAILED(load(
					blend || (ice && (special.flags & 1u)),
					material.detailNormalPath,
					false,
					m_SurfaceDetailNormal)) ||
				FAILED(load(blend, material.overlayDiffusePath, m_Surface.overlaySRGB, m_SurfaceOverlayDiffuse)) ||
				FAILED(load(blend, material.overlayNormalPath, false, m_SurfaceOverlayNormal)) ||
				FAILED(load(ice, material.sourceSpecialMaskPath, special.maskSRGB, m_SourceSpecialMask)) ||
				FAILED(load(
					blend && (special.flags & 1u),
					material.sourceBlendDiffuseGPath,
					special.blendGSRGB,
					m_SourceBlendDiffuseG)) ||
				FAILED(load(
					blend && (special.flags & 1u),
					material.sourceBlendNormalGPath,
					false,
					m_SourceBlendNormalG)) ||
				FAILED(load(
					blend && (special.flags & 2u),
					material.sourceBlendDiffuseBPath,
					special.blendBSRGB,
					m_SourceBlendDiffuseB)) ||
				FAILED(
					load(blend && (special.flags & 2u), material.sourceBlendNormalBPath, false, m_SourceBlendNormalB)))
			{
				return E_FAIL;
			}
		}

		if (m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED)
		{
			const uint32_t flags = m_Surface.sourceBgFlags;

			if ((flags & 32768u) && FAILED(LoadSharedTexture(
										m_pDevice,
										m_SharedTextureViews,
										material.detailNormalPath,
										false,
										m_SurfaceDetailNormal,
										true)))
			{
				return E_FAIL;
			}

			if (((flags & 1u) && FAILED(LoadSharedTexture(
									 m_pDevice,
									 m_SharedTextureViews,
									 material.surfaceNormalPath,
									 false,
									 m_SurfaceNormal,
									 true))) ||
				((flags & 8u) && FAILED(LoadSharedTexture(
									 m_pDevice,
									 m_SharedTextureViews,
									 material.surfaceSpecularPath,
									 m_Surface.specularSRGB,
									 m_SurfaceSpecular,
									 true))) ||
				((flags & 16u) && FAILED(LoadSharedTexture(
									  m_pDevice,
									  m_SharedTextureViews,
									  material.reflectionPath,
									  m_Surface.reflectionSRGB,
									  m_SurfaceReflection,
									  true))))
			{
				return E_FAIL;
			}
		}

		if (m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_SPECULAR_OPAQUE && (FAILED(LoadSharedTexture(
																					 m_pDevice,
																					 m_SharedTextureViews,
																					 material.surfaceNormalPath,
																					 false,
																					 m_SurfaceNormal,
																					 true)) ||
																				 FAILED(LoadSharedTexture(
																					 m_pDevice,
																					 m_SharedTextureViews,
																					 material.surfaceSpecularPath,
																					 m_Surface.specularSRGB,
																					 m_SurfaceSpecular,
																					 true))))
		{
			OutputDebugStringA(("[CMaterial] Source opaque inputs failed: " + m_strName + "\n").c_str());
			return E_FAIL;
		}

		if (m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_OVERLAY_OPAQUE)
		{
			if (m_Surface.overlaySeparateSpecular && FAILED(LoadSharedTexture(
														 m_pDevice,
														 m_SharedTextureViews,
														 material.surfaceSpecularPath,
														 m_Surface.specularSRGB,
														 m_SurfaceSpecular,
														 true)))
			{
				return E_FAIL;
			}

			if (((m_Surface.sourceOverlayFlags & 1u) != 0u && FAILED(LoadSharedTexture(
																  m_pDevice,
																  m_SharedTextureViews,
																  material.surfaceNormalPath,
																  false,
																  m_SurfaceNormal,
																  true))) ||
				FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.overlayDiffusePath,
					m_Surface.overlaySRGB,
					m_SurfaceOverlayDiffuse,
					true)) ||
				((m_Surface.sourceOverlayFlags & 2u) != 0u && FAILED(LoadSharedTexture(
																  m_pDevice,
																  m_SharedTextureViews,
																  material.overlayNormalPath,
																  false,
																  m_SurfaceOverlayNormal,
																  true))) ||
				((m_Surface.sourceOverlayFlags & 32u) != 0u && FAILED(LoadSharedTexture(
																   m_pDevice,
																   m_SharedTextureViews,
																   material.detailNormalPath,
																   false,
																   m_SurfaceDetailNormal,
																   true))))
			{
				return E_FAIL;
			}

			for (const auto& input :
				 {m_SurfaceDiffuse, m_SurfaceNormal, m_SurfaceOverlayDiffuse, m_SurfaceOverlayNormal})
			{
				if (!input)
				{
					continue;
				}

				D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
				input->GetDesc(&desc);

				if (desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
				{
					return E_INVALIDARG;
				}
			}
		}

		if (m_Surface.hasStaticShadow)
		{
			if (FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.staticShadowPath,
					false,
					m_StaticShadow,
					true)))
			{
				return E_FAIL;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC shadow{};

			m_StaticShadow->GetDesc(&shadow);

			if (shadow.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || shadow.Format != DXGI_FORMAT_R8_UNORM)
			{
				return E_INVALIDARG;
			}
		}

		if (m_Surface.hasBakedLighting)
		{
			if (FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.bakedAveragePath,
					m_Surface.bakedLightingSRGB,
					m_BakedAverage,
					true)) ||
				FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.bakedDirectionalPath,
					m_Surface.bakedLightingSRGB,
					m_BakedDirectional,
					true)))
			{
				return E_FAIL;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC average{}, directional{};

			m_BakedAverage->GetDesc(&average);
			m_BakedDirectional->GetDesc(&directional);

			if (average.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D ||
				directional.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
			{
				return E_INVALIDARG;
			}
		}

		// 재질이 지정한 저장 cube와 2D BRDF lookup을 linear SRV로 읽는다. native 경로의 별도 lookup은 R16G16_UNORM인지 검사한다.
		// 이 초기화는 적분표나 cube mip을 생성하지 않는다. 샘플 좌표·RGBM 복호화는 MapMaterialSurface가 담당한다.
		if (m_Surface.hasEnvironmentCube)
		{
			if (FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.environmentCubePath,
					false,
					m_EnvironmentCube,
					true)) ||
				FAILED(LoadSharedTexture(
					m_pDevice,
					m_SharedTextureViews,
					material.environmentBRDFPath,
					false,
					m_EnvironmentBRDF,
					true)))
			{
				return E_FAIL;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC cube{};

			m_EnvironmentCube->GetDesc(&cube);
			D3D11_SHADER_RESOURCE_VIEW_DESC brdf{};

			m_EnvironmentBRDF->GetDesc(&brdf);

			if (cube.ViewDimension != D3D11_SRV_DIMENSION_TEXTURECUBE ||
				brdf.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
			{
				return E_INVALIDARG;
			}

			if (m_Surface.hasSourceIndirect)
			{
				if (FAILED(LoadSharedTexture(
						m_pDevice,
						m_SharedTextureViews,
						material.sourceIndirectBRDFPath,
						false,
						m_SourceIndirectBRDF,
						true)) ||
					FAILED(LoadSharedTexture(
						m_pDevice,
						m_SharedTextureViews,
						material.sourceIndirectCubePath,
						false,
						m_SourceIndirectCube,
						true)))
				{
					return E_FAIL;
				}

				D3D11_SHADER_RESOURCE_VIEW_DESC sourceCube{};

				m_SourceIndirectCube->GetDesc(&sourceCube);

				if (sourceCube.ViewDimension != D3D11_SRV_DIMENSION_TEXTURECUBE)
				{
					return E_INVALIDARG;
				}

				D3D11_SHADER_RESOURCE_VIEW_DESC sourceBRDF{};

				m_SourceIndirectBRDF->GetDesc(&sourceBRDF);

				if (sourceBRDF.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D ||
					sourceBRDF.Format != DXGI_FORMAT_R16G16_UNORM)
				{
					return E_INVALIDARG;
				}
			}
		}

		if (MODEL_SURFACE_FAMILY::SPECULAR_TEXTURE_REFLECTION == m_Surface.family && FAILED(LoadSharedTexture(
																						 m_pDevice,
																						 m_SharedTextureViews,
																						 material.specularPath,
																						 m_Surface.specularSRGB,
																						 m_SurfaceSpecular,
																						 true)))
		{
			OutputDebugStringA(("[CMaterial] Source specular load failed: " + m_strName + "\n").c_str());
			return E_FAIL;
		}
	}

	return S_OK;
}
NS_END

/* slot과 index 쌍을 하나의 조회 key로 묶는다. */
// 대표 호출 위치 · Material.cpp의 CMaterial::Set_TextureOverride
static constexpr uint32_t Texture_OverrideKey(const aiTextureType eType, const uint32_t iTextureIndex)
{
	return (static_cast<uint32_t>(eType) << 8) | (iTextureIndex & 0xFFu);
}

NS_BEGIN(Engine)
// 호출 위치 · Model.cpp의 CModel::Bind_Material
// 요청한 텍스처 종류·슬롯에서 override를 우선 확인한 뒤 실제 뷰를 shader의 지정 변수에 연결한다.
HRESULT CMaterial::Bind_Material(
	shared_ptr<class CShader> pShader, const char_t* pConstantName, aiTextureType eType, uint32_t iTextureIndex)
{
	// 판단 1. 요청한 텍스처 종류·슬롯에서 override를 우선 확인한 뒤 실제 뷰를 shader의 지정 변수에 연결한다.
	if (eType >= AI_TEXTURE_TYPE_MAX)
	{
		return E_FAIL;
	}

	/* 원본에 비어 있던 슬롯에도 override를 허용해 decal이 없던 얼굴에 새 decal을 적용한다. */
	if (const auto found = m_TextureOverrides.find(Texture_OverrideKey(eType, iTextureIndex));
		found != m_TextureOverrides.end())
	{
		if (aiTextureType_DIFFUSE == eType)
		{
			const uint32_t disabled = 0u;
			pShader->Bind_RawValue("g_SurfaceProgram", &disabled, sizeof(disabled));
			pShader->Bind_RawValue("g_HasSurfaceDefinition", &disabled, sizeof(disabled));
		}

		return pShader->Bind_Texture(pConstantName, found->second);
	}

	if (iTextureIndex >= m_Textures[eType].size())
	{
		return E_FAIL;
	}

	if (aiTextureType_DIFFUSE == eType)
	{
		/* 공유 shader에 이전 surface program이 남지 않게 초기화한다. 해당 선택 변수가 없는 shader는 설정을 거부한다. */
		const uint32_t disabled = 0u;
		pShader->Bind_RawValue("g_SurfaceProgram", &disabled, sizeof(disabled));
		pShader->Bind_RawValue("g_SourceCharacterProgram", &disabled, sizeof(disabled));
		pShader->Bind_RawValue("g_SourceCharacterRow", &disabled, sizeof(disabled));
		pShader->Bind_RawValue("g_HasSurfaceDefinition", &disabled, sizeof(disabled));
		pShader->Bind_RawValue("g_HasSurfaceEmissive", &disabled, sizeof(disabled));
		pShader->Bind_RawValue("g_DiffuseMirrorU", &m_iDiffuseMirrorU, sizeof(m_iDiffuseMirrorU));
	}

	return pShader->Bind_Texture(pConstantName, m_Textures[eType][iTextureIndex]);
}

// 호출 위치 · Model.cpp의 CModel::Override_MaterialTexture
// 텍스처 종류·슬롯을 키로 실행 중 덮어쓰기를 설정해 원본 배열을 고치지 않고 이후 바인딩을 바꾼다.
void CMaterial::Set_TextureOverride(
	const aiTextureType eType, const uint32_t iTextureIndex, ComPtr<ID3D11ShaderResourceView> pTexture)
{
	if (eType >= AI_TEXTURE_TYPE_MAX)
	{
		return;
	}

	const uint32_t key = Texture_OverrideKey(eType, iTextureIndex);

	// 판단 1. 빈 텍스처는 덮어쓰기 항목을 지우라는 요청이다. 다음 재질 바인딩이 원래 슬롯의 자원을 다시 선택할 수 있도록 키를 제거한다.
	if (nullptr == pTexture)
	{
		m_TextureOverrides.erase(key);
	}
	else
	{
		m_TextureOverrides[key] = pTexture;
	}
}

// 호출 위치 · Model.cpp의 CModel::Clear_MaterialTextureOverrides
// 실행 중 대체 텍스처 맵을 비워 이후 Bind_Material이 원본 슬롯을 다시 사용하게 한다.
void CMaterial::Clear_TextureOverrides()
{
	m_TextureOverrides.clear();
}

// 호출 위치 · Model.cpp의 CModel::Override_MaterialDyeColor
// 염색을 지원하는 재질에서 지정한 색을 현재 tint 상태로 적용해 다음 표면 렌더에 전달한다.
void CMaterial::Set_DyeColorOverride(const float4_t& vDiffuse, const float4_t& vRegionA)
{
	// 판단 1. 염색을 지원하는 재질에서만 기본색과 영역색을 함께 바꾼다. 미지원 재질은 넘어온 색이 기존 표면색을 덮지 않게 그대로 둔다.
	if (!m_ColorTint.isEnabled)
	{
		return;
	}

	m_ColorTint.vDiffuse = vDiffuse;
	m_ColorTint.vRegionA = vRegionA;
}

// 호출 위치 · Model.cpp의 CModel::Clear_MaterialDyeColorOverrides
// 실행 중 tint를 저작 당시의 m_AuthoredColorTint로 복원한다.
void CMaterial::Clear_DyeColorOverride()
{
	m_ColorTint = m_AuthoredColorTint;
}

// 호출 위치 · Model.cpp의 CModel::Override_MaterialDyeTwoTone
// 헤어 마스크용 재질인지 확인하고 두 가지 색과 관련 파라미터를 다음 염색 패스에 사용할 상태로 저장한다.
void CMaterial::Set_DyeTwoTone(const f32_t fStrength, const f32_t fRange)
{
	// 판단 1. 머리 마스크를 사용하는 염색 슬롯에서만 투톤 값을 반영한다. 비유한 강도나 범위는 셰이더에 흘려보내지 않고 정해진 범위로 제한한다.
	if (!m_ColorTint.isEnabled || !m_ColorTint.isHairMask)
	{
		return;
	}

	m_ColorTint.vDiffuse.w = isfinite(fStrength) ? max(0.f, min(1.f, fStrength)) : 0.f;
	m_ColorTint.vRegionA.w = isfinite(fRange) ? max(0.f, min(1.f, fRange)) : 0.f;
}

// 호출 위치 · Model.cpp의 CModel::Override_SourceCharacterConstants
// 프로그램이 허용하는 캐릭터 상수 입력을 확인해 지정 행 또는 성분을 런타임 재질 상태에 적용한다.
bool_t CMaterial::Set_SourceCharacterConstants(const MODEL_SOURCE_CHARACTER_PARAMETERS& parameters)
{
	// 판단 1. 현재 재질이 소비하는 프로그램에 맞는 상수 묶음인지 검사한다. 잘못된 값을 일부만 적용하면 같은 재질의 패스마다 다른 결과를 볼 수 있으므로 검사 후에 반영한다.
	if (!Has_SourceCharacterProgram() || parameters.program != m_Surface.sourceCharacter.program ||
		parameters.baseTextureMask != m_Surface.sourceCharacter.baseTextureMask ||
		parameters.lightTextureMask != m_Surface.sourceCharacter.lightTextureMask)
	{
		return false;
	}

	/* loader와 같은 범위로 제한해 편집 중 NaN이 조명 행 전체로 전파되지 않게 한다. */
	for (const auto* constants : {&parameters.baseConstants, &parameters.lightConstants})
	{
		for (const auto& value : *constants)
		{
			for (const f32_t scalar : {value.x, value.y, value.z, value.w})
			{
				if (!std::isfinite(scalar) || std::abs(scalar) > 1000000.f)
				{
					return false;
				}
			}
		}
	}

	m_Surface.sourceCharacter = parameters;

	return true;
}

// 호출 위치 · Model.cpp의 CModel::Override_SourceCharacterTexture
// 원본 캐릭터 프로그램의 입력 위치에 대응하는 대체 텍스처를 보관해 다음 패스에서 선택한다.
bool_t CMaterial::Set_SourceCharacterTextureOverride(
	const uint32_t iRegister, ComPtr<ID3D11ShaderResourceView> pTexture)
{
	const uint32_t mask = m_Surface.sourceCharacter.baseTextureMask | m_Surface.sourceCharacter.lightTextureMask;

	// 판단 1. 캐릭터 원본 프로그램과 레지스터 범위를 확인한 뒤 교체한다. 빈 입력은 자리를 차지하는 텍스처가 아니라 해당 레지스터의 덮어쓰기를 해제하는 요청이다.
	if (!Has_SourceCharacterProgram() || iRegister >= SOURCE_CHARACTER_TEXTURE_COUNT ||
		0u == (mask & (1u << iRegister)))
	{
		return false;
	}

	if (nullptr == pTexture)
	{
		m_SourceCharacterTextureOverrides.erase(iRegister);
	}
	else
	{
		m_SourceCharacterTextureOverrides[iRegister] = pTexture;
	}

	return true;
}

// 호출 위치 · Model.cpp의 CModel::Clear_SourceCharacterOverrides
// 캐릭터용 대체 텍스처와 수정한 상수를 정리해 기존 저작 입력으로 되돌린다.
void CMaterial::Clear_SourceCharacterOverrides()
{
	m_SourceCharacterTextureOverrides.clear();

	// 판단 1. 실행 중 덮어쓴 텍스처 참조를 지운 뒤 원본 캐릭터 프로그램을 쓰는 재질만 저작 시 상수로 돌린다. 다른 재질 계열에 캐릭터 기본값을 씌우지 않는다.
	if (Has_SourceCharacterProgram())
	{
		m_Surface.sourceCharacter = m_AuthoredSourceCharacter;
	}
}
NS_END

// 렌더 스레드의 실제 mesh draw가 등록한다. 조명 누적이 끝날 때까지 공유 참조로 재질을 유지한다.
static thread_local vector<shared_ptr<CMaterial>> g_SourceCharacterFrame;
// 주요 사용 위치 · Material.cpp의 CMaterial::Bind_SourceCharacter
// 캐릭터 재질 주소를 현재 프레임의 입력 행 번호에 연결한다. 공유 참조로 행의 재질을 살려 두고 Reset_SourceCharacterFrame에서 테이블을 비운다.
struct SOURCE_CHARACTER_ROW final
{
	// CModel의 쓰기 시 복제 경로가 공유하는 별칭도 살아 있게 보관한다.
	shared_ptr<CMaterial> Material;
	uint32_t Row;
};
static thread_local unordered_map<const CMaterial*, SOURCE_CHARACTER_ROW> g_SourceCharacterRows;
// 행 번호는 R32_FLOAT depth target에 저장한다. 양의 정수는 2^24까지 정확히 표현된다.
static constexpr uint32_t SOURCE_CHARACTER_MAX_EXACT_ROW = 1u << numeric_limits<float>::digits;
static_assert(numeric_limits<float>::is_iec559 && numeric_limits<float>::digits == 24);
static thread_local float g_SourceCharacterTime = 0.f;

NS_BEGIN(Engine)
// 대표 호출 위치 · Renderer.cpp의 CRenderer::Draw
// 스레드별 캐릭터 재질 행 테이블을 비우고 새 프레임의 표시 시각을 저장해 이전 프레임의 행을 재사용하지 않게 한다.
void CMaterial::Reset_SourceCharacterFrame(float presentationTime)
{
	g_SourceCharacterRows.clear();
	g_SourceCharacterFrame.clear();
	g_SourceCharacterTime = presentationTime;
}

// 호출 위치 · Renderer.cpp의 CRenderer::Render_Lights
// 현재 스레드의 이번 프레임에 등록한 캐릭터 재질 행 개수를 반환한다.
uint32_t CMaterial::Get_SourceCharacterFrameCount()
{
	return static_cast<uint32_t>(g_SourceCharacterFrame.size());
}
NS_END

// Client의 SourceCharacterMaterialParameters_Generated.inl이 pack한 이름 있는 normal
// 상수의 ABI 위치다. skin의 사전 곱은 한 번만 조절하며 tint/roughness/UV는 건드리지 않는다.
// 표는 program 순서다. 기본 배율 1에서는 호출하지 않아 복사·검색 비용을 만들지 않는다.
// 호출 위치 · Material.cpp의 CMaterial::Bind_SourceCharacterInputs
static void Apply_SourceNormalComparison(
	const uint32_t program,
	const bool lightPass,
	const float scale,
	array<float4_t, SOURCE_CHARACTER_CONSTANT_COUNT>& constants)
{
	// 캐릭터 프로그램별 상수 행 번호와 성분 수, 조명 경로 사용 여부를 한 항목으로 묶어 해당 재질 입력의 적용 위치를 결정한다.
	// 사용 위치 · Material.cpp의 Apply_SourceNormalComparison.
	struct SLOT
	{
		uint32_t program;
		uint8_t row, components;
		bool light;
	};
	static constexpr SLOT slots[] = {
		{1u, 17u, 9u, false},     {1u, 14u, 9u, true},     {2u, 19u, 1u, false},    {2u, 15u, 1u, true},
		{3u, 18u, 1u, false},     {3u, 15u, 1u, true},     {4u, 27u, 12u, false},   {4u, 24u, 12u, true},
		{8u, 18u, 1u, false},     {8u, 13u, 1u, true},     {9u, 19u, 1u, false},    {9u, 14u, 1u, true},
		{10u, 18u, 1u, false},    {10u, 14u, 1u, true},    {11u, 19u, 9u, false},   {11u, 16u, 9u, true},
		{13u, 20u, 1u, false},    {13u, 15u, 1u, true},    {14u, 21u, 1u, false},   {14u, 15u, 1u, true},
		{15u, 21u, 9u, false},    {15u, 18u, 9u, true},    {16u, 20u, 1u, false},   {16u, 16u, 1u, true},
		{17u, 19u, 1u, false},    {17u, 15u, 1u, true},    {21u, 19u, 1u, false},   {21u, 12u, 1u, true},
		{23u, 23u, 1u, false},    {23u, 16u, 1u, true},    {24u, 20u, 1u, false},   {24u, 15u, 1u, true},
		{25u, 21u, 1u, false},    {25u, 16u, 1u, true},    {26u, 17u, 1u, false},   {26u, 12u, 1u, true},
		{27u, 22u, 1u, false},    {27u, 16u, 1u, true},    {28u, 20u, 1u, false},   {28u, 13u, 1u, true},
		{29u, 17u, 1u, false},    {29u, 12u, 1u, true},    {30u, 17u, 1u, false},   {30u, 12u, 1u, true},
		{31u, 18u, 9u, false},    {31u, 14u, 9u, true},    {32u, 17u, 1u, false},   {32u, 12u, 1u, true},
		{85u, 22u, 1u, false},    {85u, 15u, 1u, true},    {86u, 19u, 1u, false},   {86u, 13u, 1u, true},
		{87u, 31u, 1u, false},    {87u, 27u, 1u, true},    {88u, 13u, 1u, false},   {88u, 7u, 1u, true},
		{89u, 21u, 1u, false},    {89u, 13u, 1u, true},    {90u, 19u, 9u, false},   {90u, 16u, 9u, true},
		{91u, 18u, 1u, false},    {91u, 14u, 1u, true},    {94u, 17u, 1u, false},   {94u, 14u, 1u, true},
		{95u, 19u, 1u, false},    {95u, 14u, 1u, true},    {96u, 18u, 1u, false},   {96u, 13u, 1u, true},
		{97u, 17u, 1u, false},    {97u, 10u, 1u, true},    {98u, 13u, 1u, false},   {98u, 10u, 1u, true},
		{100u, 17u, 1u, false},   {100u, 13u, 1u, true},   {101u, 19u, 1u, false},  {101u, 13u, 1u, true},
		{102u, 23u, 1u, false},   {102u, 13u, 1u, true},   {103u, 23u, 1u, false},  {103u, 13u, 1u, true},
		{104u, 19u, 1u, false},   {104u, 13u, 1u, true},   {105u, 23u, 1u, false},  {105u, 13u, 1u, true},
		{106u, 19u, 1u, false},   {106u, 10u, 1u, true},   {107u, 23u, 1u, false},  {107u, 13u, 1u, true},
		{108u, 18u, 1u, false},   {108u, 10u, 1u, true},   {110u, 16u, 1u, false},  {110u, 11u, 1u, true},
		{111u, 16u, 1u, false},   {111u, 11u, 1u, true},   {112u, 20u, 9u, false},  {112u, 17u, 9u, true},
		{162u, 20u, 9u, false},   {162u, 17u, 9u, true},   {163u, 22u, 9u, false},  {163u, 17u, 9u, true},
		{164u, 20u, 9u, false},   {164u, 17u, 9u, true},   {165u, 19u, 9u, false},  {165u, 16u, 9u, true},
		{173u, 22u, 1u, false},   {173u, 16u, 1u, true},   {174u, 17u, 1u, false},  {174u, 13u, 1u, true},
		{175u, 22u, 9u, false},   {175u, 17u, 9u, true},   {176u, 23u, 9u, false},  {176u, 18u, 9u, true},
		{177u, 29u, 9u, false},   {177u, 24u, 9u, true},   {178u, 28u, 9u, false},  {178u, 25u, 9u, true},
		{180u, 17u, 1u, false},   {180u, 14u, 1u, true},   {181u, 20u, 1u, false},  {181u, 15u, 1u, true},
		{183u, 16u, 1u, false},   {183u, 13u, 1u, true},   {184u, 21u, 1u, false},  {184u, 14u, 1u, true},
		{185u, 20u, 1u, false},   {185u, 14u, 1u, true},   {186u, 16u, 1u, false},  {186u, 13u, 1u, true},
		{187u, 14u, 1u, false},   {187u, 11u, 1u, true},   {188u, 21u, 1u, false},  {188u, 14u, 1u, true},
		{189u, 18u, 1u, false},   {189u, 13u, 1u, true},   {190u, 17u, 1u, false},  {190u, 14u, 1u, true},
		{191u, 26u, 1u, false},   {191u, 22u, 1u, true},   {193u, 22u, 1u, false},  {193u, 16u, 1u, true},
		{194u, 21u, 1u, false},   {194u, 15u, 1u, true},   {195u, 16u, 1u, false},  {195u, 11u, 1u, true},
		{196u, 19u, 1u, false},   {196u, 15u, 1u, true},   {197u, 21u, 1u, false},  {197u, 15u, 1u, true},
		{198u, 19u, 1u, false},   {198u, 14u, 1u, true},   {199u, 18u, 1u, false},  {199u, 13u, 1u, true},
		{200u, 27u, 12u, false},  {200u, 24u, 12u, true},  {210u, 16u, 1u, false},  {210u, 10u, 1u, true},
		{211u, 15u, 1u, false},   {211u, 12u, 1u, true},   {214u, 7u, 8u, false},   {214u, 8u, 2u, false},
		{214u, 6u, 8u, true},     {214u, 7u, 2u, true},    {215u, 4u, 1u, false},   {215u, 3u, 1u, true},
		{216u, 8u, 5u, false},    {216u, 9u, 1u, false},   {216u, 7u, 5u, true},    {216u, 8u, 1u, true},
		{217u, 8u, 5u, false},    {217u, 9u, 1u, false},   {217u, 7u, 5u, true},    {217u, 8u, 1u, true},
		{218u, 6u, 5u, false},    {218u, 7u, 1u, false},   {218u, 5u, 5u, true},    {218u, 6u, 1u, true},
		{219u, 9u, 8u, false},    {219u, 10u, 2u, false},  {219u, 6u, 8u, true},    {219u, 7u, 2u, true},
		{220u, 6u, 5u, false},    {220u, 5u, 5u, true},    {221u, 6u, 5u, false},   {221u, 5u, 5u, true},
		{222u, 3u, 1u, false},    {222u, 2u, 1u, true},    {224u, 5u, 1u, false},   {224u, 2u, 1u, true},
		{225u, 7u, 8u, false},    {225u, 4u, 8u, true},    {226u, 5u, 1u, false},   {226u, 2u, 1u, true},
		{227u, 8u, 8u, false},    {227u, 9u, 2u, false},   {227u, 7u, 8u, true},    {227u, 8u, 2u, true},
		{228u, 7u, 5u, false},    {228u, 8u, 1u, false},   {228u, 6u, 5u, true},    {228u, 7u, 1u, true},
		{229u, 7u, 5u, false},    {229u, 6u, 5u, true},    {230u, 8u, 8u, false},   {230u, 9u, 2u, false},
		{230u, 7u, 8u, true},     {230u, 8u, 2u, true},    {231u, 9u, 8u, false},   {231u, 10u, 2u, false},
		{231u, 8u, 8u, true},     {231u, 9u, 2u, true},    {232u, 8u, 5u, false},   {232u, 5u, 5u, true},
		{233u, 9u, 8u, false},    {233u, 6u, 8u, true},    {234u, 7u, 1u, false},   {234u, 6u, 1u, true},
		{235u, 23u, 1u, false},   {235u, 13u, 1u, true},   {236u, 19u, 1u, false},  {236u, 13u, 1u, true},
		{237u, 7u, 2u, false},    {237u, 6u, 2u, true},    {238u, 19u, 1u, false},  {238u, 12u, 1u, true},
		{703u, 18u, 1u, false},   {703u, 12u, 1u, true},   {800u, 20u, 1u, false},  {800u, 12u, 1u, true},
		{901u, 15u, 1u, false},   {901u, 12u, 1u, true},   {902u, 17u, 1u, false},  {902u, 13u, 1u, true},
		{903u, 17u, 1u, false},   {903u, 11u, 1u, true},   {905u, 17u, 9u, false},  {905u, 14u, 9u, true},
		{907u, 22u, 1u, false},   {907u, 18u, 1u, true},   {908u, 20u, 9u, false},  {908u, 17u, 9u, true},
		{909u, 25u, 1u, false},   {909u, 21u, 1u, true},   {910u, 17u, 1u, false},  {910u, 13u, 1u, true},
		{912u, 16u, 1u, false},   {912u, 12u, 1u, true},   {913u, 14u, 9u, false},  {913u, 11u, 9u, true},
		{914u, 19u, 1u, false},   {914u, 15u, 1u, true},   {915u, 18u, 1u, false},  {915u, 14u, 1u, true},
		{1100u, 4u, 1u, false},   {1100u, 4u, 1u, true},   {1101u, 4u, 1u, false},  {1101u, 4u, 1u, true},
		{1102u, 5u, 1u, false},   {1102u, 5u, 1u, true},   {1103u, 9u, 1u, false},  {1103u, 9u, 1u, true},
		{1104u, 7u, 8u, false},   {1104u, 7u, 8u, true},   {1105u, 5u, 1u, false},  {1105u, 5u, 1u, true},
		{1106u, 5u, 1u, false},   {1106u, 5u, 1u, true},   {1107u, 5u, 1u, false},  {1107u, 5u, 1u, true},
		{1108u, 7u, 1u, false},   {1108u, 7u, 1u, true},   {1109u, 5u, 1u, false},  {1109u, 5u, 1u, true},
		{1110u, 3u, 5u, false},   {1110u, 3u, 5u, true},   {1111u, 4u, 1u, false},  {1111u, 4u, 1u, true},
		{1113u, 10u, 10u, false}, {1113u, 10u, 10u, true}, {1117u, 3u, 1u, false},  {1117u, 3u, 1u, true},
		{1118u, 5u, 1u, false},   {1118u, 6u, 2u, false},  {1118u, 5u, 1u, true},   {1118u, 6u, 2u, true},
		{1119u, 7u, 1u, false},   {1119u, 7u, 1u, true},   {1120u, 4u, 5u, false},  {1120u, 5u, 1u, false},
		{1120u, 4u, 5u, true},    {1120u, 5u, 1u, true},   {1121u, 5u, 5u, false},  {1121u, 6u, 1u, false},
		{1121u, 5u, 5u, true},    {1121u, 6u, 1u, true},   {1122u, 9u, 5u, false},  {1122u, 9u, 5u, true},
		{1123u, 9u, 5u, false},   {1123u, 10u, 1u, false}, {1123u, 9u, 5u, true},   {1123u, 10u, 1u, true},
		{1124u, 4u, 5u, false},   {1124u, 5u, 1u, false},  {1124u, 4u, 5u, true},   {1124u, 5u, 1u, true},
		{1125u, 5u, 5u, false},   {1125u, 6u, 1u, false},  {1125u, 5u, 5u, true},   {1125u, 6u, 1u, true},
		{1126u, 8u, 8u, false},   {1126u, 8u, 8u, true},   {1127u, 7u, 8u, false},  {1127u, 7u, 8u, true},
		{1128u, 6u, 5u, false},   {1128u, 6u, 5u, true},   {1129u, 6u, 1u, false},  {1129u, 6u, 1u, true},
		{1130u, 6u, 5u, false},   {1130u, 6u, 5u, true},   {1131u, 8u, 5u, false},  {1131u, 8u, 5u, true},
		{1132u, 11u, 5u, false},  {1132u, 11u, 5u, true},  {1133u, 5u, 5u, false},  {1133u, 6u, 1u, false},
		{1133u, 5u, 5u, true},    {1133u, 6u, 1u, true},   {1134u, 5u, 1u, false},  {1134u, 5u, 1u, true},
		{1135u, 4u, 1u, false},   {1135u, 4u, 1u, true},   {1136u, 5u, 5u, false},  {1136u, 5u, 5u, true},
		{1137u, 4u, 1u, false},   {1137u, 4u, 1u, true},   {1138u, 5u, 1u, false},  {1138u, 5u, 1u, true},
		{1139u, 4u, 1u, false},   {1139u, 4u, 1u, true},   {1140u, 7u, 1u, false},  {1140u, 7u, 1u, true},
		{1141u, 7u, 1u, false},   {1141u, 7u, 1u, true},   {1142u, 7u, 1u, false},  {1142u, 7u, 1u, true},
		{1143u, 5u, 1u, false},   {1143u, 5u, 1u, true},   {1144u, 8u, 1u, false},  {1144u, 8u, 1u, true},
		{1145u, 5u, 5u, false},   {1145u, 5u, 5u, true},   {1146u, 4u, 1u, false},  {1146u, 4u, 1u, true},
		{1147u, 6u, 8u, false},   {1147u, 7u, 10u, false}, {1147u, 6u, 8u, true},   {1147u, 7u, 10u, true},
		{1148u, 8u, 5u, false},   {1148u, 8u, 5u, true},   {1149u, 8u, 8u, false},  {1149u, 8u, 8u, true},
		{1150u, 6u, 1u, false},   {1150u, 6u, 1u, true},   {1151u, 15u, 5u, false}, {1151u, 17u, 14u, false},
		{1151u, 18u, 2u, false},  {1151u, 15u, 5u, true},  {1151u, 17u, 14u, true}, {1151u, 18u, 2u, true},
		{1152u, 4u, 1u, false},   {1152u, 4u, 1u, true},   {1153u, 6u, 8u, false},  {1153u, 6u, 8u, true},
		{1154u, 6u, 8u, false},   {1154u, 7u, 2u, false},  {1154u, 6u, 8u, true},   {1154u, 7u, 2u, true},
		{1155u, 6u, 8u, false},   {1155u, 7u, 10u, false}, {1155u, 6u, 8u, true},   {1155u, 7u, 10u, true},
		{1158u, 11u, 1u, false},  {1158u, 11u, 1u, true},  {1159u, 4u, 5u, false},  {1159u, 4u, 5u, true},
		{1160u, 9u, 4u, false},   {1160u, 9u, 4u, true},   {1161u, 10u, 5u, false}, {1161u, 10u, 5u, true},
		{1162u, 5u, 5u, false},   {1162u, 5u, 5u, true},   {1163u, 6u, 8u, false},  {1163u, 7u, 2u, false},
		{1163u, 6u, 8u, true},    {1163u, 7u, 2u, true},   {1164u, 4u, 1u, false},  {1164u, 4u, 1u, true},
		{1166u, 4u, 8u, false},   {1166u, 4u, 8u, true},   {1400u, 3u, 1u, false},  {1400u, 3u, 1u, true},
		{1401u, 3u, 1u, false},   {1401u, 3u, 1u, true},   {1402u, 3u, 1u, false},  {1402u, 3u, 1u, true},
		{1403u, 6u, 1u, false},   {1403u, 6u, 1u, true},   {1404u, 3u, 1u, false},  {1404u, 3u, 1u, true},
		{1406u, 4u, 1u, false},   {1406u, 4u, 1u, true},   {1408u, 3u, 1u, false},  {1408u, 3u, 1u, true},
		{1409u, 4u, 1u, false},   {1409u, 4u, 1u, true},   {1410u, 6u, 10u, false}, {1410u, 6u, 10u, true},
		{1411u, 4u, 1u, false},   {1411u, 4u, 1u, true},   {1412u, 5u, 1u, false},  {1412u, 5u, 1u, true},
		{1413u, 4u, 5u, false},   {1413u, 4u, 5u, true},   {1504u, 3u, 1u, false},  {1504u, 3u, 1u, true},
		{1509u, 12u, 2u, false},  {1509u, 12u, 2u, true},  {1514u, 4u, 1u, false},  {1514u, 4u, 1u, true},
		{1518u, 15u, 1u, false},  {1518u, 15u, 1u, true},  {1521u, 5u, 1u, false},  {1521u, 5u, 1u, true},
		{1522u, 5u, 1u, false},   {1522u, 5u, 1u, true},   {1523u, 10u, 3u, false}, {1523u, 10u, 3u, true},
		{1526u, 18u, 1u, false},  {1526u, 14u, 1u, true},  {1527u, 17u, 1u, false}, {1527u, 12u, 1u, true},
		{1528u, 18u, 1u, false},  {1528u, 13u, 1u, true},  {1531u, 4u, 1u, false},  {1531u, 3u, 1u, true},
	};
	auto it = std::lower_bound(
		std::begin(slots),
		std::end(slots),
		program,
		[](const SLOT& slot, uint32_t value)
		{
			return slot.program < value;
		});

	// 판단 1. Client의 SourceCharacterMaterialParameters_Generated.inl이 pack한 이름 있는 normal 상수의 ABI 위치다. skin의 사전 곱은 한 번만 조절하며 tint/roughness/UV는 건드리지 않는다.
	for (; it != std::end(slots) && it->program == program; ++it)
	{
		if (it->light != lightPass)
		{
			continue;
		}

		auto& value = constants[it->row];

		if (it->components & 1u)
		{
			value.x *= scale;
		}

		if (it->components & 2u)
		{
			value.y *= scale;
		}

		if (it->components & 4u)
		{
			value.z *= scale;
		}

		if (it->components & 8u)
		{
			value.w *= scale;
		}
	}
}

NS_BEGIN(Engine)
// 호출 위치 · Model.cpp의 CModel::Bind_SourceSpecialSurface
// 원본 특수 표면의 종류·마스크·텍스처에 맞는 입력을 바인딩해 해당 표면 프로그램에서 읽게 한다.
HRESULT CMaterial::Bind_SourceSpecialSurface(shared_ptr<CShader> shader)
{
	// 판단 1. 특수 표면 중 이 셰이더가 처리하는 계열인지 먼저 확인한다. 눈·얼음·물기 전용 상수가 일반 표면에 잘못 전달되는 것을 막는다.
	if (!shader || m_Surface.family < MODEL_SURFACE_FAMILY::SOURCE_SNOWICE_OPAQUE ||
		m_Surface.family > MODEL_SURFACE_FAMILY::SOURCE_WET_OPAQUE)
	{
		return E_INVALIDARG;
	}

	const auto& special = m_Surface.sourceSpecial;
	const bool ice = m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_SNOWICE_OPAQUE;
	const bool blend = m_Surface.family == MODEL_SURFACE_FAMILY::SOURCE_VERTEXBLEND_OPAQUE;

	if (FAILED(shader->Bind_RawValue("g_SourceSpecialFlags", &special.flags, sizeof(special.flags))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue("g_SourceNormalTiling", &special.normalTiling, sizeof(special.normalTiling))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue("g_SourceIceCoreColor", &special.iceCoreColor, sizeof(special.iceCoreColor))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue("g_SourceIceOuterColor", &special.iceOuterColor, sizeof(special.iceOuterColor))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue("g_SourceIceBlend", &special.iceBlend, sizeof(special.iceBlend))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue("g_SourceIceBumpOffset", &special.iceBumpOffset, sizeof(special.iceBumpOffset))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue("g_SourceWetParameters", &special.wetParameters, sizeof(special.wetParameters))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue(
			"g_SourceWetSpecularPower",
			&special.wetSpecularPower,
			sizeof(special.wetSpecularPower))))
	{
		return E_FAIL;
	}

	if (FAILED(
			shader->Bind_RawValue("g_SourceBlendSharpness", &special.blendSharpness, sizeof(special.blendSharpness))))
	{
		return E_FAIL;
	}

	if (FAILED(
			shader->Bind_RawValue("g_SourceBlendDiffuse", special.blendDiffuse.data(), sizeof(special.blendDiffuse))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue(
			"g_SourceBlendSpecular",
			special.blendSpecular.data(),
			sizeof(special.blendSpecular))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue("g_SourceBlendLayers", special.blendLayers.data(), sizeof(special.blendLayers))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue("g_SurfaceUVTiling", &m_Surface.uvTiling, sizeof(m_Surface.uvTiling))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue(
			"g_SurfaceDetailNormalIntensity",
			&m_Surface.detailNormalIntensity,
			sizeof(m_Surface.detailNormalIntensity))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue(
			"g_SurfaceDetailNormalTiling",
			&m_Surface.detailNormalTiling,
			sizeof(m_Surface.detailNormalTiling))))
	{
		return E_FAIL;
	}

	if (FAILED(shader->Bind_RawValue(
			"g_SourceBgRimlight",
			&m_Surface.sourceBgRimlight,
			sizeof(m_Surface.sourceBgRimlight))))
	{
		return E_FAIL;
	}

	// 판단 1-1. 반사·스페큘러·세부 법선과 오버레이를 먼저 바인딩하고, 얼음/블렌드 플래그가 요구할 때 해당 마스크와 G/B 층을 건넨다.
	// 중간 실패 시 뒤 슬롯을 바인딩하지 않는다.
	if (FAILED(shader->Bind_Texture("g_NormalTexture", m_SurfaceNormal)) ||
		(!blend && FAILED(shader->Bind_Texture("g_ReflectionTexture", m_SurfaceReflection))) ||
		(!blend && (!ice || (special.flags & 2u)) &&
		 FAILED(shader->Bind_Texture("g_SpecularTexture", m_SurfaceSpecular))) ||
		((blend || (ice && (special.flags & 1u))) &&
		 FAILED(shader->Bind_Texture("g_DetailNormalTexture", m_SurfaceDetailNormal))) ||
		(blend && (FAILED(shader->Bind_Texture("g_SurfaceOverlayDiffuseTexture", m_SurfaceOverlayDiffuse)) ||
				   FAILED(shader->Bind_Texture("g_SurfaceOverlayNormalTexture", m_SurfaceOverlayNormal)))) ||
		(ice && FAILED(shader->Bind_Texture("g_SourceSpecialMaskTexture", m_SourceSpecialMask))) ||
		(blend && (special.flags & 1u) &&
		 (FAILED(shader->Bind_Texture("g_SourceBlendDiffuseGTexture", m_SourceBlendDiffuseG)) ||
		  FAILED(shader->Bind_Texture("g_SourceBlendNormalGTexture", m_SourceBlendNormalG)))) ||
		(blend && (special.flags & 2u) &&
		 (FAILED(shader->Bind_Texture("g_SourceBlendDiffuseBTexture", m_SourceBlendDiffuseB)) ||
		  FAILED(shader->Bind_Texture("g_SourceBlendNormalBTexture", m_SourceBlendNormalB)))))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Bind_SourceLandscapeSurface
// 지형 레이어·가중치·높이맵을 원본 지형 셰이더 입력에 연결하고 누락된 필수 바인딩을 실패로 전달한다.
HRESULT CMaterial::Bind_SourceLandscapeSurface(shared_ptr<CShader> shader)
{
	// 판단 1. 지형 레이어·가중치·높이맵을 원본 지형 셰이더 입력에 연결하고 누락된 필수 바인딩을 실패로 전달한다.
	if (!shader || m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_LANDSCAPE_OPAQUE)
	{
		return E_INVALIDARG;
	}

	const auto& source = m_Surface.sourceLandscape;

	for (const auto& pair :
		 {pair<const char*, const uint32_t*>("g_SourceLandscapeLayerMask", &source.layerMask),
		  {"g_SourceLandscapeNormalMask", &source.normalMask},
		  {"g_SourceLandscapeWeightmapCount", &source.weightmapCount}})
	{
		if (FAILED(shader->Bind_RawValue(pair.first, pair.second, sizeof(uint32_t))))
		{
			return E_FAIL;
		}
	}

	for (const auto& pair :
		 {pair<const char*, const float4_t*>("g_SourceLandscapeGrid", &source.grid),
		  {"g_SourceLandscapeWeightmapScaleBias", &source.weightmapScaleBias},
		  {"g_SourceLandscapeHeightmapScaleBias", &source.heightmapScaleBias}})
	{
		if (FAILED(shader->Bind_RawValue(pair.first, pair.second, sizeof(float4_t))))
		{
			return E_FAIL;
		}
	}

	const pair<const char*, const array<float4_t, SOURCE_LANDSCAPE_LAYER_COUNT>*> arrays[] = {
		{"g_SourceLandscapeUV", &source.uv},
		{"g_SourceLandscapeDiffuse", &source.diffuse},
		{"g_SourceLandscapeSpecular", &source.specular},
		{"g_SourceLandscapeFactors", &source.factors},
		{"g_SourceLandscapeWeight", &source.weight}};

	for (const auto& pair : arrays)
	{
		if (FAILED(shader->Bind_RawValue(pair.first, pair.second->data(), sizeof(*pair.second))))
		{
			return E_FAIL;
		}
	}

	for (uint32_t i = 0u; i < SOURCE_LANDSCAPE_LAYER_COUNT; ++i)
	{
		// 판단 2. 지형이 실제로 사용하는 레이어만 텍스처 슬롯에 연결한다. 비활성 레이어의 누락이 화면 전체의 재질 바인딩 실패가 되지 않는다.
		if ((source.layerMask & (1u << i)) && FAILED(shader->Bind_Texture(
												  ("g_SourceLandscapeLayerDiffuse" + std::to_string(i)).c_str(),
												  m_SourceLandscapeDiffuse[i])))
		{
			return E_FAIL;
		}

		if ((source.normalMask & (1u << i)) && FAILED(shader->Bind_Texture(
												   ("g_SourceLandscapeLayerNormal" + std::to_string(i)).c_str(),
												   m_SourceLandscapeNormal[i])))
		{
			return E_FAIL;
		}
	}

	for (uint32_t i = 0u; i < source.weightmapCount; ++i)
	{
		if (FAILED(shader->Bind_Texture(
				("g_SourceLandscapeWeightmap" + std::to_string(i)).c_str(),
				m_SourceLandscapeWeights[i])))
		{
			return E_FAIL;
		}
	}

	return shader->Bind_Texture("g_SourceLandscapeHeightmap", m_SourceLandscapeHeight);
}

// 대표 호출 위치 · Material.cpp의 CMaterial::Bind_SourceCharacterInputs
// 재질이 제공하는 정적 그림자 입력과 셰이더 변수를 연결해 해당 표면의 조명 패스에서 사용하게 한다.
HRESULT CMaterial::Bind_StaticShadow(shared_ptr<CShader> shader)
{
	// 판단 1. 재질이 제공하는 정적 그림자 입력과 셰이더 변수를 연결해 해당 표면의 조명 패스에서 사용하게 한다.
	if (!shader)
	{
		return E_INVALIDARG;
	}

	const uint32_t enabled = m_Surface.hasStaticShadow ? 1u : 0u;

	if (FAILED(shader->Bind_RawValue("g_HasStaticShadow", &enabled, sizeof(enabled))) ||
		FAILED(shader->Bind_RawValue(
			"g_StaticShadowChannel",
			&m_Surface.staticShadowChannel,
			sizeof(m_Surface.staticShadowChannel))) ||
		FAILED(shader->Bind_RawValue(
			"g_StaticShadowTransfer",
			&m_Surface.staticShadowTransfer,
			sizeof(m_Surface.staticShadowTransfer))) ||
		(enabled && FAILED(shader->Bind_Texture("g_StaticShadowTexture", m_StaticShadow))))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Bind_SourceCharacter
// 캐릭터 표면의 프로그램·재질 입력을 바인딩하고 이번 프레임 조명 계산에서 같은 재질을 찾을 수 있게 행을 연결한다.
HRESULT CMaterial::Bind_SourceCharacter(shared_ptr<CShader> shader)
{
	// 판단 1. 캐릭터 표면의 프로그램·재질 입력을 바인딩하고 이번 프레임 조명 계산에서 같은 재질을 찾을 수 있게 행을 연결한다.
	if (m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		return S_FALSE;
	}

	const uint32_t program = m_Surface.sourceCharacter.program;

	if ((program >= 33u && program <= 65u) || program == 209u || (program >= 224u && program <= 226u) ||
		program == 237u)
	{
		return Bind_SourceCharacterInputs(shader, false, 0u);
	}

	const auto found = g_SourceCharacterRows.find(this);

	if (found != g_SourceCharacterRows.end())
	{
		return Bind_SourceCharacterInputs(shader, false, found->second.Row);
	}

	// deferred 행은 조명 입력을 식별한다. base pass는 각 재질의 상수·텍스처를 별도로 바인딩한다.
	const auto sameLightInputs = [&](const CMaterial& other)
	{
		const auto& source = m_Surface.sourceCharacter;
		const auto& candidate = other.m_Surface.sourceCharacter;

		if (source.program != candidate.program || source.lightTextureMask != candidate.lightTextureMask ||
			m_Surface.hasBakedLighting != other.m_Surface.hasBakedLighting ||
			0 != std::memcmp(
					 source.lightConstants.data(),
					 candidate.lightConstants.data(),
					 sizeof(source.lightConstants)))
		{
			return false;
		}

		for (uint32_t index = 0u; index < SOURCE_CHARACTER_TEXTURE_COUNT; ++index)
		{
			if ((source.lightTextureMask & (1u << index)) == 0u)
			{
				continue;
			}

			const auto repainted = m_SourceCharacterTextureOverrides.find(index);
			const auto otherRepainted = other.m_SourceCharacterTextureOverrides.find(index);
			const auto* texture = repainted != m_SourceCharacterTextureOverrides.end()
									  ? repainted->second.Get()
									  : m_SourceCharacterTextures[index].Get();
			const auto* otherTexture = otherRepainted != other.m_SourceCharacterTextureOverrides.end()
										   ? otherRepainted->second.Get()
										   : other.m_SourceCharacterTextures[index].Get();

			if (texture != otherTexture)
			{
				return false;
			}
		}

		return true;
	};

	for (size_t index = 0u; index < g_SourceCharacterFrame.size(); ++index)
	{
		// 판단 2. 조명과 텍스처 입력이 같은 경우만 다른 프레임 행을 재사용한다. 같은 프로그램 ID라도 염색이나 광원 입력이 달라진 재질은 분리해야 한다.
		if (!sameLightInputs(*g_SourceCharacterFrame[index]))
		{
			continue;
		}

		const uint32_t row = static_cast<uint32_t>(index) + 1u;
		const HRESULT result = Bind_SourceCharacterInputs(shader, false, row);

		if (SUCCEEDED(result))
		{
			g_SourceCharacterRows.emplace(this, SOURCE_CHARACTER_ROW{shared_from_this(), row});
		}

		return result;
	}

	if (g_SourceCharacterFrame.size() >= SOURCE_CHARACTER_MAX_EXACT_ROW)
	{
		return E_BOUNDS;
	}

	// 행 ID는 이 프레임의 렌더링에만 쓰는 인덱스다. 에셋 ID로 직렬화하지 않는다.
	const uint32_t row = static_cast<uint32_t>(g_SourceCharacterFrame.size()) + 1u;
	const HRESULT result = Bind_SourceCharacterInputs(shader, false, row);

	if (FAILED(result))
	{
		return result;
	}

	g_SourceCharacterFrame.push_back(shared_from_this());
	g_SourceCharacterRows.emplace(this, SOURCE_CHARACTER_ROW{shared_from_this(), row});

	return S_OK;
}

// 호출 위치 · Model.cpp의 CModel::Bind_SourceCharacterForwardLight
// 전방 조명 패스용 캐릭터 입력을 준비한다. 프레임 테이블 인덱스로 다시 찾는 지연 조명 경로와 바인딩 방식이 다르다.
HRESULT CMaterial::Bind_SourceCharacterForwardLight(shared_ptr<CShader> shader)
{
	if (m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		return E_INVALIDARG;
	}

	return Bind_SourceCharacterInputs(shader, true, 0u);
}

// 호출 위치 · Renderer.cpp의 CRenderer::Render_Lights
// 현재 프레임 테이블의 재질 행을 찾아 해당 조명 입력을 셰이더에 넘긴다. 범위를 벗어난 인덱스는 사용할 수 없다.
HRESULT CMaterial::Bind_SourceCharacterLight(shared_ptr<CShader> shader, uint32_t index)
{
	if (index >= g_SourceCharacterFrame.size())
	{
		return E_INVALIDARG;
	}

	return g_SourceCharacterFrame[index]->Bind_SourceCharacterInputs(shader, true, index + 1u);
}

// 저장 descriptor의 program·상수·texture register와 현재 scene cube를 해당 pass에 연결한다. 일부 map/native 표면도 같은 SourceCharacter ABI를 쓴다.
// 대표 호출 위치 · Material.cpp의 CMaterial::Bind_SourceCharacter
HRESULT CMaterial::Bind_SourceCharacterInputs(shared_ptr<CShader> shader, bool lightPass, uint32_t row)
{
	if (!shader)
	{
		return E_INVALIDARG;
	}

	const auto& source = m_Surface.sourceCharacter;
	const auto& game = CGameInstance::Get();

	const auto& comparison = game.Get_MaterialRenderSettings().MapPBR;
	const float normalScale = comparison.Is_Active(game.Get_CurrentLevelID()) ? comparison.fSourceNormalScale : 1.f;
	const uint32_t hasBaked = m_Surface.hasBakedLighting ? 1u : 0u;

	if (FAILED(shader->Bind_RawValue("g_SourceMapMonsterBakedEnabled", &hasBaked, sizeof(hasBaked))))
	{
		return E_FAIL;
	}

	if (!lightPass)
	{
		if (((source.program >= 80u && source.program <= 83u) || (source.program >= 214u && source.program <= 234u) ||
			 source.program == 237u) &&
			FAILED(Bind_StaticShadow(shader)))
		{
			return E_FAIL;
		}

		// 판단 1. 베이크 조명 사용 표시가 선 재질만 해당 텍스처를 요구한다. 실시간 조명만 쓰는 캐릭터가 베이크 입력 누락으로 실패하지 않게 한다.
		if (hasBaked && (FAILED(shader->Bind_Texture("g_SourceMapMonsterAverageTexture", m_BakedAverage)) ||
						 FAILED(shader->Bind_Texture("g_SourceMapMonsterDirectionalTexture", m_BakedDirectional))))
		{
			return E_FAIL;
		}

		const auto environment = CGameInstance::Get().Get_RenderEnvironment();

		const uint32_t enabled = environment.pCube ? 1u : 0u;

		if (FAILED(shader->Bind_RawValue("g_SourceCharacterEnvironmentEnabled", &enabled, sizeof(enabled))) ||
			FAILED(shader->Bind_RawValue("g_SourceCharacterEnvironmentColor", &environment.vColor, sizeof(float4_t))) ||
			FAILED(shader->Bind_RawValue(
				"g_SourceCharacterEnvironmentRotation",
				&environment.vRotationIntensity,
				sizeof(float4_t))) ||
			FAILED(shader->Bind_Texture("g_SourceCharacterEnvironmentCube", environment.pCube)))
		{
			return E_FAIL;
		}
	}

	const bool forward = (source.program >= 38u && source.program <= 63u) || source.program == 209u ||
						 (source.program >= 224u && source.program <= 226u) || source.program == 237u;

	if (!lightPass && forward)
	{
		if (normalScale == 1.f)
		{
			if (FAILED(shader->Bind_RawValue(
					"g_SourceCharacterLightConstants",
					source.lightConstants.data(),
					sizeof(source.lightConstants))))
			{
				return E_FAIL;
			}
		}
		else
		{
			auto forwardConstants = source.lightConstants;

			Apply_SourceNormalComparison(source.program, true, normalScale, forwardConstants);

			if (FAILED(shader->Bind_RawValue(
					"g_SourceCharacterLightConstants",
					forwardConstants.data(),
					sizeof(forwardConstants))))
			{
				return E_FAIL;
			}
		}
	}

	const auto& authoredConstants = lightPass ? source.lightConstants : source.baseConstants;

	// 판단 2. 바인딩 복사본만 변경한다. 실패해도 모델·외형·cue가 소유한 원래 상수는 그대로다.
	array<float4_t, SOURCE_CHARACTER_CONSTANT_COUNT> comparisonConstants;

	if (normalScale != 1.f)
	{
		comparisonConstants = authoredConstants;
		Apply_SourceNormalComparison(source.program, lightPass, normalScale, comparisonConstants);
	}

	const auto& constants = normalScale == 1.f ? authoredConstants : comparisonConstants;
	const uint32_t mask =
		lightPass ? source.lightTextureMask : source.baseTextureMask | (forward ? source.lightTextureMask : 0u);

	if (FAILED(shader->Bind_RawValue("g_SourceCharacterTime", &g_SourceCharacterTime, sizeof(g_SourceCharacterTime))) ||
		FAILED(shader->Bind_RawValue("g_SourceCharacterProgram", &source.program, sizeof(source.program))) ||
		FAILED(shader->Bind_RawValue("g_SourceCharacterRow", &row, sizeof(row))) ||
		FAILED(shader->Bind_RawValue(
			lightPass ? "g_SourceCharacterLightConstants" : "g_SourceCharacterBaseConstants",
			constants.data(),
			sizeof(constants))))
	{
		return E_FAIL;
	}

	static constexpr const char_t* textureNames[] = {
		"g_SourceCharacterTexture0",
		"g_SourceCharacterTexture1",
		"g_SourceCharacterTexture2",
		"g_SourceCharacterTexture3",
		"g_SourceCharacterTexture4",
		"g_SourceCharacterTexture5",
		"g_SourceCharacterTexture6",
		"g_SourceCharacterTexture7",
		"g_SourceCharacterTexture8",
		"g_SourceCharacterTexture9",
		"g_SourceCharacterTexture10",
		"g_SourceCharacterTexture11",
		"g_SourceCharacterTexture12",
		"g_SourceCharacterTexture13",
		"g_SourceCharacterTexture14",
		"g_SourceCharacterTexture15"};
	static_assert(std::size(textureNames) == SOURCE_CHARACTER_TEXTURE_COUNT);

	for (uint32_t index = 0u; index < SOURCE_CHARACTER_TEXTURE_COUNT; ++index)
	{
		if ((mask & (1u << index)) == 0u)
		{
			continue;
		}

		/* 생성 화면의 선택은 복제본 register에 적용하고 저작 원본 view는 보존한다. */
		const auto repainted = m_SourceCharacterTextureOverrides.find(index);

		if (FAILED(shader->Bind_Texture(
				textureNames[index],
				repainted != m_SourceCharacterTextureOverrides.end() ? repainted->second
																	 : m_SourceCharacterTextures[index])))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}
NS_END

// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith.
template <class T> static bool SameStaticLightingValue(const T& a, const T& b)
{
	return a == b;
}
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith.
static bool SameStaticLightingValue(const float2_t& a, const float2_t& b)
{
	return a.x == b.x && a.y == b.y;
}
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith.
static bool SameStaticLightingValue(const float3_t& a, const float3_t& b)
{
	return a.x == b.x && a.y == b.y && a.z == b.z;
}
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
static bool SameStaticLightingValue(const float4_t& a, const float4_t& b)
{
	return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith.
template <class T, size_t N> static bool SameStaticLightingValue(const array<T, N>& a, const array<T, N>& b)
{
	for (size_t i = 0u; i < N; ++i)
	{
		if (!SameStaticLightingValue(a[i], b[i]))
		{
			return false;
		}
	}

	return true;
}
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith.
template <class T, size_t N> static bool SameStaticLightingValue(const T (&a)[N], const T (&b)[N])
{
	for (size_t i = 0u; i < N; ++i)
	{
		if (!SameStaticLightingValue(a[i], b[i]))
		{
			return false;
		}
	}

	return true;
}
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
static bool SameStaticLightingValue(const MODEL_COLOR_TINT& a, const MODEL_COLOR_TINT& b)
{
	return SameStaticLightingValue(a.isEnabled, b.isEnabled) && SameStaticLightingValue(a.isHairMask, b.isHairMask) &&
		   SameStaticLightingValue(a.vDiffuse, b.vDiffuse) && SameStaticLightingValue(a.vRegionA, b.vRegionA) &&
		   SameStaticLightingValue(a.vRegionB, b.vRegionB) && SameStaticLightingValue(a.vRegionC, b.vRegionC);
}
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith.
static bool SameStaticLightingValue(
	const MODEL_SOURCE_CHARACTER_PARAMETERS& a, const MODEL_SOURCE_CHARACTER_PARAMETERS& b)
{
	return SameStaticLightingValue(a.program, b.program) &&
		   SameStaticLightingValue(a.baseTextureMask, b.baseTextureMask) &&
		   SameStaticLightingValue(a.lightTextureMask, b.lightTextureMask) &&
		   SameStaticLightingValue(a.requiredExtraUVMask, b.requiredExtraUVMask) &&
		   SameStaticLightingValue(a.baseConstants, b.baseConstants) &&
		   SameStaticLightingValue(a.lightConstants, b.lightConstants);
}
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith.
static bool SameStaticLightingValue(const MODEL_SOURCE_SPECIAL_PARAMETERS& a, const MODEL_SOURCE_SPECIAL_PARAMETERS& b)
{
	return SameStaticLightingValue(a.flags, b.flags) && SameStaticLightingValue(a.normalTiling, b.normalTiling) &&
		   SameStaticLightingValue(a.iceCoreColor, b.iceCoreColor) &&
		   SameStaticLightingValue(a.iceOuterColor, b.iceOuterColor) &&
		   SameStaticLightingValue(a.iceBlend, b.iceBlend) &&
		   SameStaticLightingValue(a.iceBumpOffset, b.iceBumpOffset) &&
		   SameStaticLightingValue(a.wetParameters, b.wetParameters) &&
		   SameStaticLightingValue(a.wetSpecularPower, b.wetSpecularPower) &&
		   SameStaticLightingValue(a.blendDiffuse, b.blendDiffuse) &&
		   SameStaticLightingValue(a.blendSpecular, b.blendSpecular) &&
		   SameStaticLightingValue(a.blendLayers, b.blendLayers) &&
		   SameStaticLightingValue(a.blendSharpness, b.blendSharpness) &&
		   SameStaticLightingValue(a.maskSRGB, b.maskSRGB) && SameStaticLightingValue(a.blendGSRGB, b.blendGSRGB) &&
		   SameStaticLightingValue(a.blendBSRGB, b.blendBSRGB);
}
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith.
static bool SameStaticLightingValue(
	const MODEL_SOURCE_LANDSCAPE_PARAMETERS& a, const MODEL_SOURCE_LANDSCAPE_PARAMETERS& b)
{
	return SameStaticLightingValue(a.layerMask, b.layerMask) && SameStaticLightingValue(a.normalMask, b.normalMask) &&
		   SameStaticLightingValue(a.weightmapCount, b.weightmapCount) && SameStaticLightingValue(a.grid, b.grid) &&
		   SameStaticLightingValue(a.weightmapScaleBias, b.weightmapScaleBias) &&
		   SameStaticLightingValue(a.heightmapScaleBias, b.heightmapScaleBias) && SameStaticLightingValue(a.uv, b.uv) &&
		   SameStaticLightingValue(a.diffuse, b.diffuse) && SameStaticLightingValue(a.specular, b.specular) &&
		   SameStaticLightingValue(a.factors, b.factors) && SameStaticLightingValue(a.weight, b.weight) &&
		   SameStaticLightingValue(a.diffuseSRGB, b.diffuseSRGB);
}
// 호출 위치 · Material.cpp의 CMaterial::Can_BatchStaticLightingWith
// 정적 조명 배칭을 결정할 때 두 재질 입력의 실제 채널 값을 비교한다. 이 값이 다르면 같은 셰이더 상수로 묶을 근거가 없다.
static bool SameStaticLightingValue(const MODEL_SURFACE_PARAMETERS& a, const MODEL_SURFACE_PARAMETERS& b)
{
	return SameStaticLightingValue(a.renderMode, b.renderMode) && SameStaticLightingValue(a.cullMode, b.cullMode) &&
		   SameStaticLightingValue(a.family, b.family) && SameStaticLightingValue(a.pbrAlphaMasked, b.pbrAlphaMasked) &&
		   SameStaticLightingValue(a.sourceCharacter, b.sourceCharacter) &&
		   SameStaticLightingValue(a.sourceBgFlags, b.sourceBgFlags) &&
		   SameStaticLightingValue(a.sourceBgUnlit, b.sourceBgUnlit) &&
		   SameStaticLightingValue(a.sourceBgBump, b.sourceBgBump) &&
		   SameStaticLightingValue(a.sourceBgUV, b.sourceBgUV) &&
		   SameStaticLightingValue(a.sourceBgFlicker, b.sourceBgFlicker) &&
		   SameStaticLightingValue(a.sourceBgSubspecular, b.sourceBgSubspecular) &&
		   SameStaticLightingValue(a.sourceBgRimlight, b.sourceBgRimlight) &&
		   SameStaticLightingValue(a.sourceBgSpecularSaturation, b.sourceBgSpecularSaturation) &&
		   SameStaticLightingValue(a.sourceBgPanning, b.sourceBgPanning) &&
		   SameStaticLightingValue(a.sourceSpecial, b.sourceSpecial) &&
		   SameStaticLightingValue(a.sourceLandscape, b.sourceLandscape) &&
		   SameStaticLightingValue(a.sourceFoliageFlags, b.sourceFoliageFlags) &&
		   SameStaticLightingValue(a.sourceFoliageTransmission, b.sourceFoliageTransmission) &&
		   SameStaticLightingValue(a.sourceFoliageMaskSRGB, b.sourceFoliageMaskSRGB) &&
		   SameStaticLightingValue(a.sourceFoliageWind, b.sourceFoliageWind) &&
		   SameStaticLightingValue(a.sourceFoliageWindProgram, b.sourceFoliageWindProgram) &&
		   SameStaticLightingValue(a.sourceFoliageWindLocalCenter, b.sourceFoliageWindLocalCenter) &&
		   SameStaticLightingValue(a.sourceFoliageWindLocalBounds, b.sourceFoliageWindLocalBounds) &&
		   SameStaticLightingValue(a.sourceFoliageWindActorPosition, b.sourceFoliageWindActorPosition) &&
		   SameStaticLightingValue(a.sourceFoliageWindDirectionSpeed, b.sourceFoliageWindDirectionSpeed) &&
		   SameStaticLightingValue(a.sourceFoliageWindPlayerPosition, b.sourceFoliageWindPlayerPosition) &&
		   SameStaticLightingValue(a.sourceFoliageWindScalars, b.sourceFoliageWindScalars) &&
		   SameStaticLightingValue(a.overlayColor, b.overlayColor) &&
		   SameStaticLightingValue(a.overlayTiling, b.overlayTiling) &&
		   SameStaticLightingValue(a.overlayNormalIntensity, b.overlayNormalIntensity) &&
		   SameStaticLightingValue(a.overlaySharpness, b.overlaySharpness) &&
		   SameStaticLightingValue(a.overlayBrightness, b.overlayBrightness) &&
		   SameStaticLightingValue(a.overlaySaturation, b.overlaySaturation) &&
		   SameStaticLightingValue(a.overlaySpecularIntensity, b.overlaySpecularIntensity) &&
		   SameStaticLightingValue(a.overlaySRGB, b.overlaySRGB) &&
		   SameStaticLightingValue(a.overlaySeparateSpecular, b.overlaySeparateSpecular) &&
		   SameStaticLightingValue(a.sourceOverlayFlags, b.sourceOverlayFlags) &&
		   SameStaticLightingValue(a.sourceOverlayDirection, b.sourceOverlayDirection) &&
		   SameStaticLightingValue(a.diffuseBrightness, b.diffuseBrightness) &&
		   SameStaticLightingValue(a.normalIntensity, b.normalIntensity) &&
		   SameStaticLightingValue(a.specularIntensity, b.specularIntensity) &&
		   SameStaticLightingValue(a.specularPower, b.specularPower) &&
		   SameStaticLightingValue(a.reflectionIntensity, b.reflectionIntensity) &&
		   SameStaticLightingValue(a.reflectionContrast, b.reflectionContrast) &&
		   SameStaticLightingValue(a.reflectionTiling, b.reflectionTiling) &&
		   SameStaticLightingValue(a.diffuseSaturation, b.diffuseSaturation) &&
		   SameStaticLightingValue(a.diffuseColor, b.diffuseColor) &&
		   SameStaticLightingValue(a.specularColor, b.specularColor) &&
		   SameStaticLightingValue(a.reflectionColor, b.reflectionColor) &&
		   SameStaticLightingValue(a.diffuseSRGB, b.diffuseSRGB) &&
		   SameStaticLightingValue(a.specularSRGB, b.specularSRGB) &&
		   SameStaticLightingValue(a.reflectionSRGB, b.reflectionSRGB) &&
		   SameStaticLightingValue(a.ormSRGB, b.ormSRGB) && SameStaticLightingValue(a.castsShadow, b.castsShadow) &&
		   SameStaticLightingValue(a.hasEmissive, b.hasEmissive) &&
		   SameStaticLightingValue(a.emissiveColor, b.emissiveColor) &&
		   SameStaticLightingValue(a.emissiveIntensity, b.emissiveIntensity) &&
		   SameStaticLightingValue(a.emissiveUVTiling, b.emissiveUVTiling) &&
		   SameStaticLightingValue(a.emissiveFlickerMinimum, b.emissiveFlickerMinimum) &&
		   SameStaticLightingValue(a.emissiveFlickerSpeed, b.emissiveFlickerSpeed) &&
		   SameStaticLightingValue(a.emissivePhaseOffset, b.emissivePhaseOffset) &&
		   SameStaticLightingValue(a.emissiveSRGB, b.emissiveSRGB) && SameStaticLightingValue(a.uvTiling, b.uvTiling) &&
		   SameStaticLightingValue(a.uvFixedNormal, b.uvFixedNormal) &&
		   SameStaticLightingValue(a.useWorldReflection, b.useWorldReflection) &&
		   SameStaticLightingValue(a.detailNormalIntensity, b.detailNormalIntensity) &&
		   SameStaticLightingValue(a.detailNormalTiling, b.detailNormalTiling) &&
		   SameStaticLightingValue(a.metallicIntensity, b.metallicIntensity) &&
		   SameStaticLightingValue(a.metallicPower, b.metallicPower) &&
		   SameStaticLightingValue(a.roughnessIntensity, b.roughnessIntensity) &&
		   SameStaticLightingValue(a.roughnessPower, b.roughnessPower) &&
		   SameStaticLightingValue(a.aoIntensity, b.aoIntensity) && SameStaticLightingValue(a.aoPower, b.aoPower) &&
		   SameStaticLightingValue(a.specularPBRIntensity, b.specularPBRIntensity) &&
		   SameStaticLightingValue(a.nonmetallicBrightness, b.nonmetallicBrightness) &&
		   SameStaticLightingValue(a.metallicBrightness, b.metallicBrightness) &&
		   SameStaticLightingValue(a.minimumRoughness, b.minimumRoughness) &&
		   SameStaticLightingValue(a.reflectionOriginOffset, b.reflectionOriginOffset) &&
		   SameStaticLightingValue(a.vertexAlpha, b.vertexAlpha) &&
		   SameStaticLightingValue(a.hasBakedLighting, b.hasBakedLighting) &&
		   SameStaticLightingValue(a.bakedLightingSRGB, b.bakedLightingSRGB) &&
		   SameStaticLightingValue(a.hasStaticShadow, b.hasStaticShadow) &&
		   SameStaticLightingValue(a.staticShadowChannel, b.staticShadowChannel) &&
		   SameStaticLightingValue(a.staticShadowTransfer, b.staticShadowTransfer) &&
		   SameStaticLightingValue(a.hasEnvironmentCube, b.hasEnvironmentCube) &&
		   SameStaticLightingValue(a.environmentColor, b.environmentColor) &&
		   SameStaticLightingValue(a.environmentRotation, b.environmentRotation) &&
		   SameStaticLightingValue(a.environmentLegacyEnabled, b.environmentLegacyEnabled) &&
		   SameStaticLightingValue(a.hasSourceIndirect, b.hasSourceIndirect) &&
		   SameStaticLightingValue(a.sourceIndirectSH, b.sourceIndirectSH) &&
		   SameStaticLightingValue(a.sourceIndirectColor, b.sourceIndirectColor) &&
		   SameStaticLightingValue(a.sourceIndirectRotation, b.sourceIndirectRotation) &&
		   SameStaticLightingValue(a.sourceUpperSkyColor, b.sourceUpperSkyColor) &&
		   SameStaticLightingValue(a.sourceLowerSkyColor, b.sourceLowerSkyColor) &&
		   SameStaticLightingValue(a.sourceAmbientAndSkyFactor, b.sourceAmbientAndSkyFactor);
}

NS_BEGIN(Engine)
// 호출 위치 · Model.cpp의 CModel::Bind_SurfaceTexture
// 표면 슬롯의 실제 뷰를 찾아 지정 셰이더 상수에 묶는다. 없는 슬롯이나 사용할 수 없는 뷰는 실패 처리한다.
HRESULT CMaterial::Bind_SurfaceTexture(shared_ptr<CShader> pShader, const char_t* pConstantName, aiTextureType eType)
{
	if (nullptr == pShader || nullptr == pConstantName)
	{
		return E_INVALIDARG;
	}

	if (eType == aiTextureType_DIFFUSE)
	{
		const uint32_t zero = 0u;

		for (const auto* name : {"g_SourceCharacterProgram", "g_SourceCharacterRow"})
		{
			(void)pShader->Bind_RawValue(name, &zero, sizeof(zero));
		}
	}

	const ComPtr<ID3D11ShaderResourceView>* texture = nullptr;

	/* surface program도 같은 타입의 slot 0을 읽으므로 하나의 override를 두 경로에 적용한다. */
	if (const auto found = m_TextureOverrides.find(Texture_OverrideKey(eType, 0u)); found != m_TextureOverrides.end())
	{
		return pShader->Bind_Texture(pConstantName, found->second);
	}

	switch (eType)
	{
	case aiTextureType_DIFFUSE:
		texture = std::addressof(m_SurfaceDiffuse);
		break;
	case aiTextureType_SPECULAR:
		texture = std::addressof(m_SurfaceSpecular);
		break;
	case aiTextureType_REFLECTION:
		texture = std::addressof(m_SurfaceReflection);
		break;
	case aiTextureType_NORMALS:
		texture = std::addressof(m_SurfaceNormal);
		break;
	case aiTextureType_HEIGHT:
		texture = std::addressof(m_SurfaceDetailNormal);
		break;
	case aiTextureType_UNKNOWN:
		texture = std::addressof(m_SurfaceORM);
		break;
	case aiTextureType_EMISSIVE:
		texture = std::addressof(m_SurfaceEmissive);
		break;
	case aiTextureType_TRANSMISSION:
		texture = std::addressof(m_SourceFoliageMask);
		break;
	// surface 전용 역할이며 기존 color-mask 텍스처 배열과 구분한다.
	case aiTextureType_BASE_COLOR:
		texture = std::addressof(m_SurfaceOverlayDiffuse);
		break;
	case aiTextureType_NORMAL_CAMERA:
		texture = std::addressof(m_SurfaceOverlayNormal);
		break;
	default:
		return E_INVALIDARG;
	}

	// 판단 1. 재질이 소유한 SRV를 호출 중 차용한다. ComPtr::operator&의 소유 참조 초기화를 피하려고 std::addressof로 C++ 객체 주소를 얻는다.
	return texture && *texture ? pShader->Bind_Texture(pConstantName, *texture) : E_FAIL;
}

// 표면의 baked texture와 환경 cube/BRDF 쌍을 바인딩한다. native 간접광은 재질 지원과 scene 선택이 모두 참일 때 쓰며 이전 쌍도 별도 보존한다.
// 호출 위치 · Model.cpp의 CModel::Bind_SurfaceLighting
HRESULT CMaterial::Bind_SurfaceLighting(shared_ptr<CShader> shader)
{
	// 판단 1. 표면의 baked texture와 환경 cube/BRDF 쌍을 바인딩한다. native 간접광은 재질 지원과 scene 선택이 모두 참일 때 쓰며 이전 쌍도 별도 보존한다.
	if (!shader)
	{
		return E_INVALIDARG;
	}

	if (FAILED(Bind_StaticShadow(shader)))
	{
		return E_FAIL;
	}

	if (m_Surface.hasBakedLighting && (FAILED(shader->Bind_Texture("g_BakedAverageTexture", m_BakedAverage)) ||
									   FAILED(shader->Bind_Texture("g_BakedDirectionalTexture", m_BakedDirectional))))
	{
		return E_FAIL;
	}

	const bool sourceIndirect =
		m_Surface.hasSourceIndirect && CGameInstance::Get().Get_RenderEnvironment().bUseSourcePBRIndirect;

	const auto& lookup = sourceIndirect ? m_SourceIndirectBRDF : m_EnvironmentBRDF;
	const auto& cube = sourceIndirect ? m_SourceIndirectCube : m_EnvironmentCube;

	if (m_Surface.hasEnvironmentCube && (m_Surface.environmentLegacyEnabled || sourceIndirect) &&
		(FAILED(shader->Bind_Texture("g_EnvironmentCubeTexture", cube)) ||
		 FAILED(shader->Bind_Texture("g_EnvironmentBRDFLookupTexture", lookup))))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 대표 호출 위치 · Material.cpp의 CMaterial::Bind_StaticLightingBank
// 두 재질의 원본 표면·염색·텍스처 대체 등 조명에 영향을 주는 상태를 비교해 공통 배치 가능 여부를 정한다.
bool_t CMaterial::Can_BatchStaticLightingWith(const CMaterial& other, bool_t staticCluster) const
{
	if (m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED ||
		other.m_Surface.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED || !m_TextureOverrides.empty() ||
		!other.m_TextureOverrides.empty() || !m_SourceCharacterTextureOverrides.empty() ||
		!other.m_SourceCharacterTextureOverrides.empty())
	{
		return false;
	}

	const auto validLighting = [](const CMaterial& material)
	{
		return (!material.m_Surface.hasBakedLighting || (material.m_BakedAverage && material.m_BakedDirectional)) &&
			   (!material.m_Surface.hasStaticShadow || material.m_StaticShadow);
	};

	if (!validLighting(*this) || !validLighting(other))
	{
		return false;
	}

	if (this == &other && !staticCluster)
	{
		return true;
	}

	if (m_pDevice != other.m_pDevice || m_pContext != other.m_pContext ||
		m_iDiffuseMirrorU != other.m_iDiffuseMirrorU || !SameStaticLightingValue(m_Surface, other.m_Surface) ||
		!SameStaticLightingValue(m_ColorTint, other.m_ColorTint) ||
		!SameStaticLightingValue(m_vDiffuseTint, other.m_vDiffuseTint))
	{
		return false;
	}

	// 판단 1. cluster source-BG는 기존 reset 뒤 typed 표면 텍스처를 바인딩한다. 미사용 WModel fallback은 읽지 않으며 cluster 허용에는 불투명 typed diffuse도 필요하다.
	if (staticCluster && ((m_Surface.sourceBgFlags & 64u) != 0u || !m_SurfaceDiffuse || !other.m_SurfaceDiffuse ||
						  m_Textures[aiTextureType_DIFFUSE].empty() || other.m_Textures[aiTextureType_DIFFUSE].empty()))
	{
		return false;
	}

	for (size_t type = 0u; !staticCluster && type < AI_TEXTURE_TYPE_MAX; ++type)
	{
		if (m_Textures[type].size() != other.m_Textures[type].size())
		{
			return false;
		}

		for (size_t slot = 0u; slot < m_Textures[type].size(); ++slot)
		{
			if (m_Textures[type][slot] != other.m_Textures[type][slot])
			{
				return false;
			}
		}
	}

	const auto textures = [](const CMaterial& material)
	{
		return array<ID3D11ShaderResourceView*, 20>{
			material.m_SurfaceDiffuse.Get(),        material.m_SurfaceSpecular.Get(),
			material.m_SurfaceReflection.Get(),     material.m_SurfaceNormal.Get(),
			material.m_SurfaceOverlayDiffuse.Get(), material.m_SurfaceOverlayNormal.Get(),
			material.m_SurfaceDetailNormal.Get(),   material.m_SurfaceORM.Get(),
			material.m_SourceFoliageMask.Get(),     material.m_SourceSpecialMask.Get(),
			material.m_SourceLandscapeHeight.Get(), material.m_SourceBlendDiffuseG.Get(),
			material.m_SourceBlendDiffuseB.Get(),   material.m_SourceBlendNormalG.Get(),
			material.m_SourceBlendNormalB.Get(),    material.m_SurfaceEmissive.Get(),
			material.m_EnvironmentCube.Get(),       material.m_EnvironmentBRDF.Get(),
			material.m_SourceIndirectBRDF.Get(),    material.m_SourceIndirectCube.Get()};
	};

	if (textures(*this) != textures(other) || m_SourceCharacterTextures != other.m_SourceCharacterTextures ||
		m_SourceLandscapeDiffuse != other.m_SourceLandscapeDiffuse ||
		m_SourceLandscapeNormal != other.m_SourceLandscapeNormal ||
		m_SourceLandscapeWeights != other.m_SourceLandscapeWeights)
	{
		return false;
	}

	return true;
}

// 대표 호출 위치 · Model.cpp의 CModel::Has_SameStaticLightingTextures
// 두 재질이 같은 baked 조명과 정적 그림자 텍스처를 참조하는지 확인해 공통 바인딩 적격성을 판정한다.
bool_t CMaterial::Has_SameStaticLightingTextures(const CMaterial& other) const
{
	return m_BakedAverage == other.m_BakedAverage && m_BakedDirectional == other.m_BakedDirectional &&
		   m_StaticShadow == other.m_StaticShadow;
}

// 호출 위치 · Model_StaticProxy.inl의 CModel::Can_BakeStaticProxy
// 현재 표면과 텍스처가 지원하는 프록시 베이크 조건을 충족하는지 검사한다.
bool_t CMaterial::Can_BakeStaticProxy() const
{
	const auto& s = m_Surface;

	// 판단 1-1. 정적 프록시는 지정한 지연 렌더 배경 재질만 표현한다.
	// 개별 틴트·텍스처 교체, 바람·패닝·깜박임처럼 시간에 따라 달라지는 값 또는 누락된 구운 조명·그림자가 있으면 실시간 경로를 유지한다.
	if (s.family != MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED || s.sourceBgUnlit ||
		(s.renderMode != MODEL_SURFACE_RENDER_MODE::INHERIT && s.renderMode != MODEL_SURFACE_RENDER_MODE::DEFERRED) ||
		!m_TextureOverrides.empty() || !m_SourceCharacterTextureOverrides.empty() || m_ColorTint.isEnabled ||
		m_vDiffuseTint.x != 1.f || m_vDiffuseTint.y != 1.f || m_vDiffuseTint.z != 1.f || m_vDiffuseTint.w != 1.f ||
		m_StaticProxySourcePaths.empty() || !m_SurfaceDiffuse || Has_Texture(aiTextureType_OPACITY) ||
		s.sourceFoliageWind || (s.sourceBgFlags & (2u | 16u | 64u)) != 0u || s.sourceBgPanning.x != 0.f ||
		s.sourceBgPanning.y != 0.f || s.sourceBgSubspecular.x != 0.f || s.sourceBgRimlight.x != 0.f ||
		s.sourceBgRimlight.y != 0.f || s.sourceBgRimlight.z != 0.f ||
		(s.hasEmissive && s.emissiveIntensity != 0.f && s.sourceBgFlicker != 0u && s.emissiveFlickerSpeed != 0.f) ||
		(s.hasBakedLighting && (!m_BakedAverage || !m_BakedDirectional)) || (s.hasStaticShadow && !m_StaticShadow))
	{
		return false;
	}

	// 판단 1. R11G11B10은 양의 HDR 간접광을 담는다. 채도 외삽으로 음수가 생길 수 있는 원본 재질은 실시간 계산을 유지한다.
	if (!std::isfinite(s.diffuseSaturation) || s.diffuseSaturation < 0.f || s.diffuseSaturation > 1.f ||
		!std::isfinite(s.diffuseBrightness) || s.diffuseBrightness < 0.f || !std::isfinite(s.specularPower) ||
		s.specularPower < 0.f || s.specularPower > 65504.f || !std::isfinite(s.emissiveIntensity) ||
		s.emissiveIntensity < 0.f)
	{
		return false;
	}

	for (const float value :
		 {s.diffuseColor.x,
		  s.diffuseColor.y,
		  s.diffuseColor.z,
		  s.emissiveColor.x,
		  s.emissiveColor.y,
		  s.emissiveColor.z})
	{
		if (!std::isfinite(value) || value < 0.f)
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · Model_StaticProxy.inl의 CModel::Validate_StaticProxySourceFiles
// 기록한 원본 파일 크기와 수정 시각을 다시 확인해 준비 뒤 바뀐 텍스처를 예전 프록시 입력으로 승인하지 않는다.
bool_t CMaterial::Validate_StaticProxySourceFiles() const
{
	// 판단 1. 기록한 원본 파일 크기와 수정 시각을 다시 확인해 준비 뒤 바뀐 텍스처를 예전 프록시 입력으로 승인하지 않는다.
	if (m_StaticProxySourcePaths.empty() || m_StaticProxySourcePaths.size() != m_StaticProxySourceStamps.size())
	{
		return false;
	}

	for (size_t i = 0u; i < m_StaticProxySourcePaths.size(); ++i)
	{
		const auto& stamp = m_StaticProxySourceStamps[i];

		if (!stamp.valid)
		{
			return false;
		}

		error_code error;
		const auto size = filesystem::file_size(m_StaticProxySourcePaths[i], error);

		if (error || size != stamp.size)
		{
			return false;
		}

		const auto modified = filesystem::last_write_time(m_StaticProxySourcePaths[i], error);

		if (error || modified != stamp.modified)
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Model.cpp의 CModel::Bind_StaticLightingBank
// 한 드로우로 묶은 재질들의 조명 뷰를 bank 순서에 맞춰 바인딩해 인스턴스가 자기 조명 행을 선택하도록 한다.
HRESULT CMaterial::Bind_StaticLightingBank(
	const shared_ptr<CShader>& shader, span<const CMaterial* const> materials, bool_t staticCluster) const
{
	if (!shader || materials.size() < 2u || materials.size() > 8u || materials.front() != this)
	{
		return E_INVALIDARG;
	}

	array<ID3D11ShaderResourceView*, 8> average{}, directional{}, shadow{};

	for (size_t i = 0u; i < materials.size(); ++i)
	{
		const auto* material = materials[i];

		// 판단 1. 같은 뱅크에 들어갈 각 재질이 묶음 바인딩과 호환되는지 검사한다. 호환되지 않는 재질 하나 때문에 다른 메시가 잘못된 조명 슬롯을 읽지 않게 한다.
		if (!material || !Can_BatchStaticLightingWith(*material, staticCluster))
		{
			return E_INVALIDARG;
		}

		average[i] = material->m_Surface.hasBakedLighting ? material->m_BakedAverage.Get() : nullptr;
		directional[i] = material->m_Surface.hasBakedLighting ? material->m_BakedDirectional.Get() : nullptr;
		shadow[i] = material->m_Surface.hasStaticShadow ? material->m_StaticShadow.Get() : nullptr;
	}

	const uint32_t disabled = 0u;

	if (FAILED(shader->Bind_RawValue("g_MapLightingBankSize", &disabled, sizeof(disabled))))
	{
		return E_FAIL;
	}

	// 판단 2. 짧은 prefix pass에만 3슬롯 배열을 사용하고 일반·8슬롯 pass의 바인딩 범위는 유지한다.
	const bool smallBank = !staticCluster && materials.size() < 4u;
	const uint32_t capacity = smallBank ? 3u : 8u;

	if (FAILED(shader->Bind_Textures(
			smallBank ? "g_MapBakedAverageSmallBank" : "g_MapBakedAverageBank",
			average.data(),
			capacity)) ||
		FAILED(shader->Bind_Textures(
			smallBank ? "g_MapBakedDirectionalSmallBank" : "g_MapBakedDirectionalBank",
			directional.data(),
			capacity)) ||
		FAILED(shader->Bind_Textures(
			smallBank ? "g_MapStaticShadowSmallBank" : "g_MapStaticShadowBank",
			shadow.data(),
			capacity)))
	{
		return E_FAIL;
	}

	const uint32_t count = static_cast<uint32_t>(materials.size());
	const HRESULT result = shader->Bind_RawValue("g_MapLightingBankSize", &count, sizeof(count));

	if (FAILED(result))
	{
		(void)shader->Bind_RawValue("g_MapLightingBankSize", &disabled, sizeof(disabled));
	}

	return result;
}

// 호출 위치 · Model.cpp의 CModel::Ready_Materials
// Assimp 재질과 원본 모델 경로로 텍스처 경로를 해석하고 초기화에 성공한 CMaterial만 공유 소유권으로 넘긴다.
shared_ptr<CMaterial> CMaterial::Create(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const aiMaterial* pAIMaterial,
	const char_t* pModelFilePath)
{
	auto pInstance = shared_ptr<CMaterial>(new CMaterial(pDevice, pContext));

	// 판단 1. Assimp 재질과 원본 모델 경로로 텍스처 경로를 해석하고 초기화에 성공한 CMaterial만 공유 소유권으로 넘긴다.
	if (FAILED(pInstance->Initialize(pAIMaterial, pModelFilePath)))
	{
		OutputDebugStringA("[CMaterial] Assimp material initialization failed.\n");
		return nullptr;
	}

	return pInstance;
}

// 호출 위치 · Model.cpp의 CModel::Ready_Materials
// 바이너리 로더가 읽은 MODEL_MATERIAL_DATA로 재질을 준비한다. Initialize 실패 시 부분 인스턴스를 놓고 nullptr를 돌려준다.
shared_ptr<CMaterial> CMaterial::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const MODEL_MATERIAL_DATA& material)
{
	auto pInstance = shared_ptr<CMaterial>(new CMaterial(pDevice, pContext));

	// 판단 1. 바이너리 로더가 읽은 MODEL_MATERIAL_DATA로 재질을 준비한다. Initialize 실패 시 부분 인스턴스를 놓고 nullptr를 돌려준다.
	if (FAILED(pInstance->Initialize(material)))
	{
		OutputDebugStringA("[CMaterial] Binary material initialization failed.\n");
		return nullptr;
	}

	return pInstance;
}
NS_END
