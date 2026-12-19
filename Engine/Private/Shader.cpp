// Effect와 공유 바인딩 상태를 소유하는 CShader 구현이다.
#include "Shader.h"
#include "Engine_StdDefines.h"
#include <format>
// variant가 처리할 프로그램 ID 범위와 지원 여부의 정본을 가져온다.
#include "SourceCharacterProgramRegistry.h"
//렌더링 품질 설정 구조체를 사용한다.
#include "Engine_RenderTypes.h"
// CSO에서 Effect 생성, 변수 접근과 pass 적용에 필요한 Fx11 구현 인터페이스다.
#include "Fx11/d3dx11effect.h"
// 현재 품질 설정과 profiler를 조회한다. 품질의 저작값을 여기서 변경하거나 저장하지 않는다.
#include "GameInstance.h"
// CSO 읽기·Effect 생성·바인딩·레이아웃 준비의 CPU 구간을 측정한다.
#include "Profiler.h"
// 현재 HDR 출력 참여 여부를 확인하여 bloom 공통 상수를 연결한다.
#include "Render_OutputContract.h"

// 경로/진단 문자열, signature·입력 바이트 비교와 할당 실패 처리를 사용한다.
// 진단 HRESULT와 프로그램 그룹 suffix를 고정 폭 wide 문자열에 작성한다.
#include <cwchar>
// 변수 이름·입력 signature·마지막 설정 바이트를 비교하고 값 캐시를 복사한다.
#include <cstring>
// 명시적으로 처리하는 할당 실패를 E_OUTOFMEMORY로 변환한다.
#include <new>

static constexpr uint64_t MaxCompiledEffectBytes = 256ull * 1024ull * 1024ull;
static constexpr uint32_t MaxCompiledEffectPasses = 1024u;
// owner와 독립 leaf까지만 허용한다. 실패 반환에서도 현재 thread의 깊이를 복원한다.
static thread_local uint32_t ShaderLoadDepth = 0u;
// 주요 사용 위치 · Shader.cpp의 CShader::Initialize_Prototype
// 스레드별 ShaderLoadDepth를 생성과 소멸에서 짝지어 변경한다. 하위 프로그램을 읽은 뒤 이전 로드 깊이로 복귀한다.
struct SHADER_LOAD_SCOPE final
{
	// 셰이더 로드 블록에 들어올 때 현재 스레드의 ShaderLoadDepth를 증가시켜 중첩 로드를 나타낸다.
	// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype에서 SHADER_LOAD_SCOPE 인스턴스를 생성한다.
	SHADER_LOAD_SCOPE()
	{
		++ShaderLoadDepth;
	}
	// 셰이더 로드 블록을 빠져나올 때 깊이를 한 단계 줄인다. 실패에 따른 조기 반환도 같은 복구 경로를 지난다.
	// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype에서 생성한 지역 SHADER_LOAD_SCOPE의 범위를 벗어나면 소멸자가 호출된다.
	~SHADER_LOAD_SCOPE()
	{
		--ShaderLoadDepth;
	}
};

// 경로 해석 없이 같은 stem의 자식 이름만 허용한다. SourceGroup은 고정 registry의 소유다.
// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype
static bool Is_SafeLeafSuffix(const string& suffix)
{
	// 판단 1. pass가 참조하는 효과 이름의 접미사는 문자·숫자·밑줄만 허용하고 예약한 SourceGroup 이름은 제외한다. 잘못된 이름이 다른 셰이더 선택 경로로 해석되지 않게 한다.
	if (suffix.empty() || suffix.size() > 64u || 0 == _strnicmp(suffix.c_str(), "SourceGroup", 11u))
	{
		return false;
	}

	for (const char token : suffix)
	{
		if (!((token >= 'A' && token <= 'Z') || (token >= 'a' && token <= 'z') || (token >= '0' && token <= '9') ||
			  token == '_'))
		{
			return false;
		}
	}

	return true;
}

// 호출자가 bad_alloc을 처리한다. 존재하는 annotation은 빈 문자열·배열·다른 타입을 허용하지 않는다.
// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype
static HRESULT Read_LeafAnnotation(ID3DX11EffectPass* pass, const char* name, string& value)
{
	auto* annotation = pass->GetAnnotationByName(name);

	// 판단 1. 선택 annotation이 없는 pass는 그대로 허용한다. annotation이 실제로 존재할 때만 타입을 검사해 잘못된 선언을 누락과 구분한다.
	if (!annotation || !annotation->IsValid())
	{
		return S_OK;
	}

	D3DX11_EFFECT_TYPE_DESC type{};
	const char* text = nullptr;
	auto* stringValue = annotation->AsString();

	if (FAILED(annotation->GetType()->GetDesc(&type)) || type.Type != D3D_SVT_STRING || type.Elements != 0u ||
		!stringValue || !stringValue->IsValid() || FAILED(stringValue->GetString(&text)) || !text || !text[0])
	{
		return E_FAIL;
	}

	value = text;

	return S_OK;
}

// decimal uint32만 읽는다. 음수·공백·overflow는 잘린 값으로 바꾸지 않고 실패한다.
// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype
static bool Read_LeafRangeNumber(const string& text, size_t& cursor, uint32_t& value)
{
	// 판단 1. decimal uint32만 읽는다. 음수·공백·overflow는 잘린 값으로 바꾸지 않고 실패한다.
	if (cursor >= text.size() || text[cursor] < '0' || text[cursor] > '9')
	{
		return false;
	}

	value = 0u;

	while (cursor < text.size() && text[cursor] >= '0' && text[cursor] <= '9')
	{
		const uint32_t digit = static_cast<uint32_t>(text[cursor] - '0');

		if (value > (UINT32_MAX - digit) / 10u)
		{
			return false;
		}

		value = value * 10u + digit;
		++cursor;
	}

	return true;
}

// 논리 shader 경로의 파일 이름을 EXE 디렉터리의 .cso로 연결한다. 원본 HLSL을 실행 중 컴파일하지 않는다.
// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype
static HRESULT Resolve_CompiledEffectPath(const wchar_t* pLogicalPath, wstring& CompiledPath)
{
	// 판단 1. 논리 shader 경로의 파일 이름을 EXE 디렉터리의 .cso로 연결한다.
	if (nullptr == pLogicalPath || L'\0' == pLogicalPath[0])
	{
		return E_INVALIDARG;
	}

	wchar_t ModuleBuffer[32768]{};
	const DWORD ModuleLength = GetModuleFileNameW(nullptr, ModuleBuffer, static_cast<DWORD>(_countof(ModuleBuffer)));

	if (0 == ModuleLength || ModuleLength >= _countof(ModuleBuffer))
	{
		return HRESULT_FROM_WIN32(0 != GetLastError() ? GetLastError() : ERROR_INSUFFICIENT_BUFFER);
	}

	const wstring ModulePath(ModuleBuffer, ModuleLength);
	const size_t ModuleSeparator = ModulePath.find_last_of(L"\\/");

	if (wstring::npos == ModuleSeparator)
	{
		return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
	}

	const wstring LogicalPath = pLogicalPath;
	const size_t LogicalSeparator = LogicalPath.find_last_of(L"\\/");
	const size_t FileNameStart = wstring::npos == LogicalSeparator ? 0u : LogicalSeparator + 1u;
	const size_t Extension = LogicalPath.find_last_of(L'.');

	if (FileNameStart >= LogicalPath.size() || std::wstring::npos == Extension || Extension <= FileNameStart)
	{
		return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
	}

	CompiledPath.assign(ModulePath, 0u, ModuleSeparator + 1u);
	CompiledPath.append(LogicalPath, FileNameStart, Extension - FileNameStart);
	CompiledPath += L".cso";

	return S_OK;
}

// 1바이트 이상 256 MiB 이하의 CSO를 소유 byte 배열로 읽는다. 파일 핸들은 모든 명시적 반환 경로에서 닫는다.
// 호출자는 HRESULT가 성공한 경우에만 Bytecode를 사용하며 iByteCount는 진단용으로 실패 때도 남을 수 있다.
// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype
static HRESULT Read_CompiledEffect(const std::wstring& CompiledPath, std::vector<uint8_t>& Bytecode)
{
	Bytecode.clear();

	const HANDLE FileHandle = CreateFileW(
		CompiledPath.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
		nullptr);

	// 판단 1. 1바이트 이상 256 MiB 이하의 CSO를 소유 byte 배열로 읽는다. 파일 핸들은 모든 명시적 반환 경로에서 닫는다. 호출자는 HRESULT가 성공한 경우에만 Bytecode를 사용하며 iByteCount는 진단용으로 실패 때도 남을 수 있다.
	if (INVALID_HANDLE_VALUE == FileHandle)
	{
		return HRESULT_FROM_WIN32(GetLastError());
	}

	LARGE_INTEGER FileSize{};

	if (FALSE == GetFileSizeEx(FileHandle, &FileSize))
	{
		const HRESULT Result = HRESULT_FROM_WIN32(GetLastError());

		CloseHandle(FileHandle);
		return Result;
	}

	if (FileSize.QuadPart <= 0)
	{
		CloseHandle(FileHandle);
		return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
	}

	if (static_cast<uint64_t>(FileSize.QuadPart) > MaxCompiledEffectBytes)
	{
		CloseHandle(FileHandle);
		return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
	}

	try
	{
		Bytecode.resize(static_cast<size_t>(FileSize.QuadPart));
	}
	catch (const std::bad_alloc&)
	{
		CloseHandle(FileHandle);
		return E_OUTOFMEMORY;
	}

	DWORD BytesRead = 0u;
	const BOOL ReadSucceeded =
		ReadFile(FileHandle, Bytecode.data(), static_cast<DWORD>(Bytecode.size()), &BytesRead, nullptr);
	const DWORD ReadError = FALSE == ReadSucceeded ? GetLastError() : ERROR_SUCCESS;

	CloseHandle(FileHandle);

	if (FALSE == ReadSucceeded)
	{
		Bytecode.clear();
		return HRESULT_FROM_WIN32(ReadError);
	}

	if (BytesRead != Bytecode.size())
	{
		Bytecode.clear();
		return HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);
	}

	return S_OK;
}

NS_BEGIN(Engine)

// 기본 FX와 프로그램 그룹 FX 사이의 변수 대응 및 마지막 복사 revision을 공유 소유한다.
// 사용 위치 · Shader.cpp의 CShader::Initialize_Prototype, Shader.cpp의 CShader::Stage_ProgramVariants.
struct CShader::PROGRAM_VARIANTS final
{
	// source/destination은 각각 고정된 Effect 바인딩 테이블을 차용한다.
	// Resources는 GetResourceArray가 늘린 참조를 전송 직후 반환하는 임시 공간이다.
	// 주요 사용 위치 · Shader.cpp의 CShader::Stage_ProgramVariants
	struct VARIABLE_COPY final
	{
		VARIABLE_BINDING* pSource = nullptr;
		VARIABLE_BINDING* pDestination = nullptr;
		uint64_t iCopiedRevision = 0u;
		vector<uint8_t> Bytes;
		vector<ID3D11ShaderResourceView*> Resources;
	};
	// 주요 사용 위치 · Shader.cpp의 CShader::Stage_ProgramVariants
	// 독립적으로 로드한 셰이더와 적용할 프로그램 번호 범위·leaf 이름을 연결한다. 현재 pass의 선택값이 이 범위에 들 때 해당 셰이더를 쓴다.
	struct VARIANT final
	{
		uint32_t iFirstProgram = 0u;
		uint32_t iLastProgram = 0u;
		string strLeafSuffix;
		shared_ptr<CShader> pShader;
		vector<VARIABLE_COPY> Variables;
		uint64_t iCopiedRevision = 0u;
	};
	VARIABLE_BINDING* pProgram = nullptr;
	vector<VARIANT> Variants;
	// 주요 사용 위치 · Shader.cpp의 CShader::Stage_ProgramVariants
	// pass 선택값의 닫힌 구간과 사용할 variant 인덱스를 연결한다. 실행 중 원본 suffix 문자열을 다시 해석할 필요가 없다.
	struct RANGE_ROUTE final
	{
		uint32_t iFirst = 0u;
		uint32_t iLast = 0u;
		uint32_t iVariant = UINT32_MAX;
	};
	// pass 하나의 기본 variant와 선택 변수, 값의 구간별 경로를 보관한다. Apply_ProgramVariant가 그 프레임에 적용할 셰이더를 결정한다.
	// 사용 위치 · Shader.cpp의 CShader::Stage_ProgramVariants가 PassRoutes를 준비하고 CShader::Begin이 패스의 효과 위치를 조회한다.
	struct PASS_ROUTE final
	{
		uint32_t iDefaultVariant = UINT32_MAX;
		VARIABLE_BINDING* pSelector = nullptr; // owner EFFECT_BINDINGS 수명 안에서만 차용한다.
		vector<RANGE_ROUTE> Ranges;
	};
	vector<PASS_ROUTE> PassRoutes;
};

// 기반 컴포넌트에 장치/context 참조를 전달한다. 실제 FX 준비는 Initialize_Prototype에서 수행한다.
// 호출 위치 · Shader.cpp의 CShader::Create에서 CShader 인스턴스를 생성한다.
CShader::CShader(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext) : CComponent{pDevice, pContext}
{
}

// 기본 복사는 Effect, 입력 레이아웃과 모든 공유 캐시의 수명을 함께 늘린다.
CShader::CShader(const CShader& shader) = default;

CShader& CShader::operator=(const CShader& shader) = default;

// CUI_Sprite는 색과 채움 비율처럼 복사할 길이가 정해진 값을 넘긴다.
// 작은 값은 마지막으로 성공한 바이트를 저장해 같은 입력을 다시 쓸 필요가 있는지 확인한다.
HRESULT CShader::Bind_RawValue(const char_t* pConstantName, const void* pData, uint32_t iLength)
{
	VARIABLE_BINDING* pBinding = Find_Variable(pConstantName);

	// 판단 1. 이 Effect에서 찾지 못한 이름에는 기록할 수 없다.
	if (nullptr == pBinding)
	{
		return E_FAIL;
	}

	const bool cacheable = pData && iLength > 0u && iLength <= sizeof(pBinding->LastValue);

	// 판단 2. 종류와 길이까지 같을 때만 이전 바이트를 비교한다.
	if (cacheable && pBinding->eLastValueKind == VARIABLE_BINDING::VALUE_KIND::RAW &&
		pBinding->iLastValueBytes == iLength && 0 == std::memcmp(pBinding->LastValue, pData, iLength))
	{
		return S_OK;
	}

	pBinding->eLastValueKind = VARIABLE_BINDING::VALUE_KIND::NONE;

	const HRESULT result = pBinding->pVariable->SetRawValue(pData, 0, iLength);

	// 판단 3. 기록에 실패하면 방금 무효화한 캐시를 복구하지 않는다.
	// 별도 프로그램은 성공한 변경 번호만 보고 Apply_ShaderVariant에서 값을 복사한다.
	if (FAILED(result))
	{
		return result;
	}

	pBinding->iRevision = ++m_pBindings->iRevision;

	if (cacheable)
	{
		std::memcpy(pBinding->LastValue, pData, iLength);
		pBinding->iLastValueBytes = iLength;
		pBinding->eLastValueKind = VARIABLE_BINDING::VALUE_KIND::RAW;
	}

	return result;
}

// 같은 단일 행렬의 중복 setter를 줄인다. 입력 좌표계·전치는 호출자가 준비하며 성공 후에만 캐시를 저장한다.
// 대표 호출 위치 · Navigation.cpp의 CNavigation::Render, PartObject.cpp의 CPartObject::Bind_WorldMatrix
HRESULT CShader::Bind_Matrix(const char_t* pConstantName, const float4x4_t* pMatrix)
{
	VARIABLE_BINDING* pBinding = Find_Variable(pConstantName);

	// 판단 1. 같은 이름이 있어도 행렬로 쓸 수 없는 변수라면 중단한다.
	if (nullptr == pBinding || nullptr == pBinding->pMatrix)
	{
		return E_FAIL;
	}

	// 판단 2. 마지막 입력이 같은 단일 행렬이어야 SetMatrix를 생략할 수 있다.
	if (pMatrix && pBinding->eLastValueKind == VARIABLE_BINDING::VALUE_KIND::MATRIX &&
		0 == std::memcmp(pBinding->LastValue, pMatrix, sizeof(*pMatrix)))
	{
		return S_OK;
	}

	pBinding->eLastValueKind = VARIABLE_BINDING::VALUE_KIND::NONE;

	const HRESULT result = pBinding->pMatrix->SetMatrix(reinterpret_cast<const float_t*>(pMatrix));

	// 판단 3. 다른 프로그램에 전파할 번호와 다음 비교에 쓸 값은 성공한 뒤에만 바꾼다.
	if (FAILED(result))
	{
		return result;
	}

	pBinding->iRevision = ++m_pBindings->iRevision;

	if (pMatrix)
	{
		std::memcpy(pBinding->LastValue, pMatrix, sizeof(*pMatrix));
		pBinding->iLastValueBytes = sizeof(*pMatrix);
		pBinding->eLastValueKind = VARIABLE_BINDING::VALUE_KIND::MATRIX;
	}

	return result;
}

// 배열 설정은 단일 값 캐시를 무효화한다. 성공 revision을 통해 다음 프로그램 그룹 적용에도 전달한다.
// 대표 호출 위치 · Model.cpp의 CModel::Bind_BoneMatrices, SkeletalAfterimage.cpp의 CSkeletalAfterimage::Render
HRESULT CShader::Bind_Matrices(const char_t* pConstantName, const float4x4_t* pMatrices, uint32_t iNumMatrices)
{
	VARIABLE_BINDING* pBinding = Find_Variable(pConstantName);

	// 판단 1. 행렬 변수에만 연속된 본 행렬을 쓸 수 있다.
	if (nullptr == pBinding || nullptr == pBinding->pMatrix)
	{
		return E_FAIL;
	}

	pBinding->eLastValueKind = VARIABLE_BINDING::VALUE_KIND::NONE;

	const HRESULT result =
		pBinding->pMatrix->SetMatrixArray(reinterpret_cast<const float_t*>(pMatrices), 0, iNumMatrices);

	// 판단 2. 전체 배열은 단일 행렬과 비교할 수 없다. 성공한 변경 번호만 남긴다.
	if (SUCCEEDED(result))
	{
		pBinding->iRevision = ++m_pBindings->iRevision;
	}

	return result;
}

// CTexture 또는 CUI_Sprite가 고른 SRV를 FX11 변수에 연결한다.
// pResource는 초기화 때 Effect에서 얻은 변수이고 pSRV는 이번에 그 변수가 읽을 이미지의 뷰다.
HRESULT CShader::Bind_Texture(const char_t* pConstantName, const ComPtr<ID3D11ShaderResourceView>& pSRV)
{
	VARIABLE_BINDING* pBinding = Find_Variable(pConstantName);

	// 판단 1. 이름을 찾았어도 AsShaderResource로 얻은 유효한 변수가 있어야 한다.
	if (nullptr == pBinding || nullptr == pBinding->pResource)
	{
		return E_FAIL;
	}

	// 판단 2. 같은 뷰를 이미 연결했다면 SetResource만 생략한다.
	// nullptr로 해제한 기록과 아직 기록이 없는 상태를 구별하려면 성공 여부도 필요하다.
	if (pBinding->bHasLastResource && pBinding->pLastResource == pSRV.Get())
	{
		return S_OK;
	}

	pBinding->bHasLastResource = false;

	const HRESULT result = pBinding->pResource->SetResource(pSRV.Get());

	// 판단 3. 실패하면 다음 호출에서 다시 시도한다. 성공하면 Effect가 SRV를 참조하는
	// 동안만 비교에 쓸 주소를 남긴다. 이 주소로 별도의 COM 참조를 취득하지 않는다.
	if (FAILED(result))
	{
		return result;
	}

	pBinding->iRevision = ++m_pBindings->iRevision;
	pBinding->pLastResource = pSRV.Get();
	pBinding->bHasLastResource = true;

	return result;
}

// 배열 setter는 단일 SRV 캐시를 무효화하고 성공한 변경만 revision에 반영한다.
// 대표 호출 위치 · Material.cpp의 CMaterial::Bind_StaticLightingBank, Renderer.cpp의 CRenderer::Stage_SourceGradingLut
HRESULT CShader::Bind_Textures(const char_t* pConstantName, ID3D11ShaderResourceView** ppSRV, uint32_t iNumSRVs)
{
	VARIABLE_BINDING* pBinding = Find_Variable(pConstantName);

	// 판단 1. 단일 SRV와 마찬가지로 이 변수에 리소스를 쓸 수 있어야 한다.
	if (nullptr == pBinding || nullptr == pBinding->pResource)
	{
		return E_FAIL;
	}

	pBinding->bHasLastResource = false;

	const HRESULT result = pBinding->pResource->SetResourceArray(ppSRV, 0, iNumSRVs);

	// 판단 2. 이후 한 장만 바인딩할 때는 다시 연결해야 한다. 배열 변경 번호만 기록한다.
	if (SUCCEEDED(result))
	{
		pBinding->iRevision = ++m_pBindings->iRevision;
	}

	return result;
}

// CUI_Sprite::Render는 버퍼와 변수를 준비한 뒤 이 함수를 호출한다.
// 일반 UI는 아래의 입력 레이아웃과 Apply까지 진행한다. 별도 프로그램은 선택된 셰이더의 Begin으로 이어진다.
HRESULT CShader::Begin(uint32_t iPassIndex)
{
	if (nullptr == m_pBindings || iPassIndex >= m_iNumPasses)
	{
		return E_FAIL;
	}

	const auto passPolicy = m_pBindings->PassPolicies[iPassIndex];

	// 판단 1. 직접 로드한 프로그램 그룹에서 native PS가 제외된 기본 FX 전용 pass는
	// 사용할 수 없으므로 성공으로 처리하지 않는다.
	if (passPolicy == PROGRAM_PASS_POLICY::UNAVAILABLE)
	{
		return E_FAIL;
	}

	// 판단 2. HDR 출력은 현재 장면의 bloom 추출 곡선을 공유한다. g_fEffectBloomIntensity는
	// 개별 이펙트 소유자가 설정하도록 두어 다른 스킬의 강도 값에 개입하지 않는다.
	if (CRenderOutputContract::Get_Active() != RENDER_OUTPUT_CONTRACT::NONE &&
		nullptr != Find_Variable("g_fEffectBloomThreshold"))
	{
		const auto& quality = CGameInstance::Get().Get_RenderQualitySettings();

		if (FAILED(
				Bind_RawValue("g_fSceneBloomIntensity", &quality.fBloomIntensity, sizeof(quality.fBloomIntensity))) ||
			FAILED(
				Bind_RawValue("g_fEffectBloomThreshold", &quality.fBloomThreshold, sizeof(quality.fBloomThreshold))) ||
			FAILED(Bind_RawValue("g_fEffectBloomSoftKnee", &quality.fBloomSoftKnee, sizeof(quality.fBloomSoftKnee))))
		{
			return E_FAIL;
		}
	}

	if (m_pProgramVariants && m_pProgramVariants->pProgram && passPolicy != PROGRAM_PASS_POLICY::BASE)
	{
		uint32_t program = 0u;

		if (FAILED(m_pProgramVariants->pProgram->pVariable->GetRawValue(&program, 0u, sizeof(program))))
		{
			return E_FAIL;
		}

		// 판단 3. forward 전용 맵/탈것 프로그램은 기존의 독립 평가 경로를 유지한다.
		if (program != 0u && !(program >= 33u && program <= 65u) && program != 209u)
		{
			return Apply_ProgramVariant(program, iPassIndex);
		}
	}

	// 판단 3-1. 패스에 지정된 기본 프로그램에서 시작해 선택값이 속한 첫 구간으로 교체한다.
	if (m_pProgramVariants && iPassIndex < m_pProgramVariants->PassRoutes.size())
	{
		const auto& route = m_pProgramVariants->PassRoutes[iPassIndex];
		uint32_t selected = route.iDefaultVariant;

		if (route.pSelector)
		{
			uint32_t value = 0u;

			if (FAILED(route.pSelector->pVariable->GetRawValue(&value, 0u, sizeof(value))))
			{
				return E_FAIL;
			}

			for (const auto& range : route.Ranges)
			{
				if (value < range.iFirst)
				{
					break;
				}

				if (value <= range.iLast)
				{
					selected = range.iVariant;
					break;
				}
			}
		}

		if (selected != UINT32_MAX)
		{
			return Apply_ShaderVariant(selected, iPassIndex);
		}
	}

	if (!m_pBindings->TextureQualitySamplers.empty())
	{
		uint32_t minMip = CGameInstance::Get().Get_TextureMinMip();

		if (minMip != 0u)
		{
			D3DX11_PASS_DESC pass{};

			if (FAILED(m_pBindings->Passes[iPassIndex]->GetDesc(&pass)))
			{
				return E_FAIL;
			}

			// 판단 4. 모델 이펙트는 재질 surface와 FX/LinearSampler를 공유하지만 native pass에서는
			// 기존 wrap/clamp/장면 읽기 계약을 함께 유지한다. 일반 재질과 masked shadow는
			// 선택한 surface 품질을 계속 사용한다.
			if (pass.Name && 0 == std::strncmp(pass.Name, "EffectModelCueNative", 20u))
			{
				minMip = 0u;
			}
		}

		const HRESULT qualityResult = Apply_TextureQuality(minMip);

		if (FAILED(qualityResult))
		{
			return qualityResult;
		}
	}

	// Bind_Resources가 정한 정점 간격 안에서 각 필드를 어떻게 읽을지 지정한다.
	// Apply가 현재 context에 패스 상태를 적용하면 CVIBuffer::Render가 그리기를 제출할 수 있다.
	m_pContext->IASetInputLayout(m_InputLayouts[iPassIndex].Get());

	return m_pBindings->Passes[iPassIndex]->Apply(0, m_pContext.Get());
}

// 기본 owner의 source group과 pass leaf를 기존 CShader로 준비한다. 전부 검증하기 전에는 출력을 교체하지 않는다.
// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype
HRESULT CShader::Stage_ProgramVariants(
	const tchar_t* pShaderFilePath,
	const D3D11_INPUT_ELEMENT_DESC* pElements,
	uint32_t iNumElements,
	const shared_ptr<EFFECT_BINDINGS>& pBindings,
	shared_ptr<PROGRAM_VARIANTS>& pVariants)
{
	const wstring path = pShaderFilePath;
	const size_t separator = path.find_last_of(L"\\/");
	const wstring filename = path.substr(separator == wstring::npos ? 0u : separator + 1u);
	const bool sourceOwner = 0 == _wcsicmp(filename.c_str(), L"Shader_VtxAnimMeshBinary.hlsl") ||
							 0 == _wcsicmp(filename.c_str(), L"Shader_VtxMeshBinary.hlsl") ||
							 0 == _wcsicmp(filename.c_str(), L"Shader_Deferred.hlsl");
	const bool hasLeaf = std::any_of(
		pBindings->PassLeafSuffixes.begin(),
		pBindings->PassLeafSuffixes.end(),
		[](const string& suffix)
		{
			return !suffix.empty();
		});

	if (!sourceOwner && !hasLeaf)
	{
		return S_OK;
	}

	if (ShaderLoadDepth != 1u || path.size() < 5u || 0 != _wcsicmp(path.c_str() + path.size() - 5u, L".hlsl"))
	{
		return E_FAIL;
	}

	try
	{
		auto staged = std::make_shared<PROGRAM_VARIANTS>();
		staged->PassRoutes.resize(pBindings->Passes.size());

		// 판단 1. 같은 논리 pass index는 모든 독립 FX에서 같은 이름과 IA signature를 유지한다.
		const auto validatePasses = [&](const shared_ptr<CShader>& shader) -> HRESULT
		{
			if (!shader || shader->m_iNumPasses != pBindings->Passes.size() || shader->m_pProgramVariants)
			{
				return E_FAIL;
			}

			for (size_t pass = 0u; pass < pBindings->Passes.size(); ++pass)
			{
				D3DX11_PASS_DESC source{}, destination{};

				if (FAILED(pBindings->Passes[pass]->GetDesc(&source)) ||
					FAILED(shader->m_pBindings->Passes[pass]->GetDesc(&destination)) || !source.Name ||
					!destination.Name || 0 != std::strcmp(source.Name, destination.Name) || !source.pIAInputSignature ||
					!destination.pIAInputSignature || !source.IAInputSignatureSize ||
					source.IAInputSignatureSize != destination.IAInputSignatureSize ||
					0 != std::memcmp(
							 source.pIAInputSignature,
							 destination.pIAInputSignature,
							 source.IAInputSignatureSize))
				{
					return E_FAIL;
				}
			}

			return S_OK;
		};
		const auto prepareCopies = [&](PROGRAM_VARIANTS::VARIANT& variant, bool sourceGroup) -> HRESULT
		{
			// 판단 1-1. 기존 group은 owner 전체 ABI를 유지한다. leaf는 자신이 요구하는 caller 입력만 검사한다.
			auto& variables = sourceGroup ? pBindings->Variables : variant.pShader->m_pBindings->Variables;
			variant.Variables.reserve(variables.size() / 2u);

			for (auto& required : variables)
			{
				if (!required.pVariable)
				{
					continue;
				}

				D3DX11_EFFECT_TYPE_DESC requiredType{};

				if (FAILED(required.pVariable->GetType()->GetDesc(&requiredType)))
				{
					return E_FAIL;
				}

				if (!required.pResource && requiredType.Class == D3D_SVC_OBJECT)
				{
					continue;
				}

				VARIABLE_BINDING* source = sourceGroup ? &required : nullptr;
				VARIABLE_BINDING* destination =
					sourceGroup ? variant.pShader->Find_Variable(required.strName.c_str()) : &required;

				if (!sourceGroup)
				{
					for (auto& owner : pBindings->Variables)
					{
						if (owner.pVariable && owner.strName == required.strName)
						{
							source = &owner;
							break;
						}
					}
				}

				D3DX11_EFFECT_TYPE_DESC sourceType{}, destinationType{};

				if (!source || !destination || FAILED(source->pVariable->GetType()->GetDesc(&sourceType)) ||
					FAILED(destination->pVariable->GetType()->GetDesc(&destinationType)) ||
					sourceType.Class != destinationType.Class || sourceType.Type != destinationType.Type ||
					sourceType.Elements != destinationType.Elements || sourceType.Rows != destinationType.Rows ||
					sourceType.Columns != destinationType.Columns || sourceType.Members != destinationType.Members ||
					sourceType.UnpackedSize != destinationType.UnpackedSize ||
					(source->pResource != nullptr) != (destination->pResource != nullptr))
				{
					return E_FAIL;
				}

				PROGRAM_VARIANTS::VARIABLE_COPY copy;
				copy.pSource = source;
				copy.pDestination = destination;

				if (source->pResource)
				{
					copy.Resources.resize(std::max(1u, sourceType.Elements));
				}
				else
				{
					copy.Bytes.resize(sourceType.UnpackedSize);
				}

				variant.Variables.push_back(std::move(copy));
			}

			return S_OK;
		};

		if (sourceOwner)
		{
			for (auto& variable : pBindings->Variables)
			{
				if (variable.strName == "g_SourceCharacterProgram")
				{
					staged->pProgram = &variable;
				}
			}

			if (!staged->pProgram)
			{
				return E_FAIL;
			}

			staged->Variants.reserve(std::size(SourceCharacterProgramGroups));

			for (const auto& range : SourceCharacterProgramGroups)
			{
				const wstring variantPath =
					format(L"{}_SourceGroup{:03}.hlsl", path.substr(0u, path.size() - 5u), range.first);
				PROGRAM_VARIANTS::VARIANT variant;
				variant.iFirstProgram = range.first;
				variant.iLastProgram = range.last;
				variant.pShader = CShader::Create(m_pDevice, m_pContext, variantPath.c_str(), pElements, iNumElements);

				if (FAILED(validatePasses(variant.pShader)))
				{
					return E_FAIL;
				}

				for (size_t pass = 0u; pass < pBindings->Passes.size(); ++pass)
				{
					const auto ownerPolicy = pBindings->PassPolicies[pass];
					const auto groupPolicy = variant.pShader->m_pBindings->PassPolicies[pass];

					if ((ownerPolicy == PROGRAM_PASS_POLICY::BASE && groupPolicy != PROGRAM_PASS_POLICY::UNAVAILABLE) ||
						(ownerPolicy == PROGRAM_PASS_POLICY::VARIANT && groupPolicy != PROGRAM_PASS_POLICY::VARIANT) ||
						ownerPolicy == PROGRAM_PASS_POLICY::UNAVAILABLE)
					{
						return E_FAIL;
					}
				}

				if (FAILED(prepareCopies(variant, true)))
				{
					return E_FAIL;
				}

				staged->Variants.push_back(std::move(variant));
			}
		}

		// 기본 leaf와 selector override는 suffix 캐시·ABI 검사·입력 복사를 재사용한다.
		const auto stageLeaf = [&](const string& suffix, size_t pass, uint32_t& index) -> HRESULT
		{
			index = UINT32_MAX;

			for (uint32_t candidate = 0u; candidate < staged->Variants.size(); ++candidate)
			{
				if (0 == _stricmp(staged->Variants[candidate].strLeafSuffix.c_str(), suffix.c_str()))
				{
					index = candidate;
					break;
				}
			}

			if (index == UINT32_MAX)
			{
				PROGRAM_VARIANTS::VARIANT variant;
				variant.strLeafSuffix = suffix;

				const wstring leafPath =
					path.substr(0u, path.size() - 5u) + L"_" + wstring(suffix.begin(), suffix.end()) + L".hlsl";

				variant.pShader = CShader::Create(m_pDevice, m_pContext, leafPath.c_str(), pElements, iNumElements);

				if (FAILED(validatePasses(variant.pShader)) || FAILED(prepareCopies(variant, false)))
				{
					return E_FAIL;
				}

				index = static_cast<uint32_t>(staged->Variants.size());
				staged->Variants.push_back(std::move(variant));
			}

			return staged->Variants[index].pShader->m_pBindings->PassPolicies[pass] == PROGRAM_PASS_POLICY::UNAVAILABLE
					   ? E_FAIL
					   : S_OK;
		};

		for (size_t pass = 0u; pass < pBindings->PassLeafSuffixes.size(); ++pass)
		{
			const auto& suffix = pBindings->PassLeafSuffixes[pass];

			if (suffix.empty())
			{
				continue;
			}

			auto& route = staged->PassRoutes[pass];

			if (FAILED(stageLeaf(suffix, pass, route.iDefaultVariant)))
			{
				return E_FAIL;
			}

			const auto& selector = pBindings->PassLeafSelectors[pass];

			if (selector.empty())
			{
				continue;
			}

			for (auto& owner : pBindings->Variables)
			{
				if (owner.pVariable && owner.strName == selector)
				{
					route.pSelector = &owner;
					break;
				}
			}

			D3DX11_EFFECT_TYPE_DESC type{};

			if (!route.pSelector || route.pSelector->pResource ||
				FAILED(route.pSelector->pVariable->GetType()->GetDesc(&type)) || type.Class != D3D_SVC_SCALAR ||
				type.Type != D3D_SVT_UINT || type.Elements != 0u || type.Rows != 1u || type.Columns != 1u ||
				type.UnpackedSize != sizeof(uint32_t))
			{
				return E_FAIL;
			}

			for (const auto& range : pBindings->PassLeafRanges[pass])
			{
				PROGRAM_VARIANTS::RANGE_ROUTE destination;
				destination.iFirst = range.iFirst;
				destination.iLast = range.iLast;

				if (FAILED(stageLeaf(range.strSuffix, pass, destination.iVariant)))
				{
					return E_FAIL;
				}

				route.Ranges.push_back(destination);
			}
		}

		pVariants = std::move(staged);
	}
	catch (const std::bad_alloc&)
	{
		return E_OUTOFMEMORY;
	}

	return S_OK;
}

// source selector는 기존 지원 범위를 유지하고 일반 pass leaf와 같은 복사 경로를 사용한다.
// 호출 위치 · Shader.cpp의 CShader::Begin
HRESULT CShader::Apply_ProgramVariant(uint32_t iProgram, uint32_t iPassIndex)
{
	// 판단 1. source selector는 기존 지원 범위를 유지하고 일반 pass leaf와 같은 복사 경로를 사용한다.
	if (!m_pProgramVariants || !Is_SourceCharacterProgramSupported(iProgram))
	{
		return E_INVALIDARG;
	}

	for (uint32_t index = 0u; index < m_pProgramVariants->Variants.size(); ++index)
	{
		const auto& variant = m_pProgramVariants->Variants[index];

		if (variant.iFirstProgram != 0u && iProgram >= variant.iFirstProgram && iProgram <= variant.iLastProgram)
		{
			return Apply_ShaderVariant(index, iPassIndex);
		}
	}

	return E_INVALIDARG;
}

// 선택된 독립 FX에 변경된 입력만 복사한다. 실패하면 draw를 제출하지 않고 다음 호출이 미완료 복사를 다시 시도한다.
// 호출 위치 · Shader.cpp의 CShader::Apply_ProgramVariant
HRESULT CShader::Apply_ShaderVariant(uint32_t iVariantIndex, uint32_t iPassIndex)
{
	// 판단 1. 선택된 독립 FX에 변경된 입력만 복사한다. 실패하면 draw를 제출하지 않고 다음 호출이 미완료 복사를 다시 시도한다.
	if (!m_pProgramVariants || iVariantIndex >= m_pProgramVariants->Variants.size())
	{
		return E_INVALIDARG;
	}

	auto& variant = m_pProgramVariants->Variants[iVariantIndex];

	if (variant.iCopiedRevision == m_pBindings->iRevision)
	{
		return variant.pShader->Begin(iPassIndex);
	}

	auto* copies = variant.Variables.data();

	for (size_t variableIndex = 0u; variableIndex < variant.Variables.size(); ++variableIndex)
	{
		auto& copy = copies[variableIndex];

		if (copy.iCopiedRevision == copy.pSource->iRevision)
		{
			continue;
		}

		HRESULT result = S_OK;

		// SRV는 Effect API가 취득한 참조를 전송 후 해제한다. 일반 상수는 준비한 byte 배열을 거쳐 복사한다.
		if (!copy.Resources.empty())
		{
			const uint32_t count = static_cast<uint32_t>(copy.Resources.size());
			result = copy.pSource->pResource->GetResourceArray(copy.Resources.data(), 0u, count);

			if (SUCCEEDED(result))
			{
				result = copy.pDestination->pResource->SetResourceArray(copy.Resources.data(), 0u, count);
			}

			for (auto*& resource : copy.Resources)
			{
				if (resource)
				{
					resource->Release();
				}

				resource = nullptr;
			}

			copy.pDestination->bHasLastResource = false;
		}
		else if (!copy.Bytes.empty())
		{
			const uint32_t count = static_cast<uint32_t>(copy.Bytes.size());
			result = copy.pSource->pVariable->GetRawValue(copy.Bytes.data(), 0u, count);

			if (SUCCEEDED(result))
			{
				result = copy.pDestination->pVariable->SetRawValue(copy.Bytes.data(), 0u, count);
			}

			copy.pDestination->eLastValueKind = VARIABLE_BINDING::VALUE_KIND::NONE;
		}

		if (FAILED(result))
		{
			return result;
		}

		copy.iCopiedRevision = copy.pSource->iRevision;
	}

	variant.iCopiedRevision = m_pBindings->iRevision;

	return variant.pShader->Begin(iPassIndex);
}

// COM/스마트 포인터 멤버가 수명을 정리한다. 공유 Clone이 남으면 그 Effect도 유지된다.
// 호출 위치 · Shader.cpp의 CShader::Create에서 만든 CShader의 소유 수명이 끝날 때 C++ 해제 경로가 소멸자를 호출한다.
CShader::~CShader()
{
}

// Create가 호출하는 준비/검증/교체 경계다. 임시 Effect와 캐시를 완성하기 전에는 기존 멤버를 교체하지 않는다.
// 호출 위치 · Shader.cpp의 CShader::Create.
HRESULT CShader::Initialize_Prototype(
	const tchar_t* pShaderFilePath, const D3D11_INPUT_ELEMENT_DESC* pElements, uint32_t iNumElements)
{
	CProfiler* const pProfiler = CGameInstance::Get().Get_Profiler();

	// CProfilerScope loadScope(pProfiler, "Shader.Load");
	wstring CompiledPath;

	if (ShaderLoadDepth >= 2u)
	{
		return E_FAIL;
	}

	SHADER_LOAD_SCOPE loadDepth;

	if (nullptr == m_pDevice || nullptr == pElements || 0u == iNumElements)
	{
		return E_INVALIDARG;
	}

	// 판단 1. 실행 파일 기준으로 CSO를 읽고 Fx11 Effect를 만든다. 실패 단계와 경로는 같은 진단 경로로 보고한다.
	HRESULT Result = Resolve_CompiledEffectPath(pShaderFilePath, CompiledPath);

	if (FAILED(Result))
	{
		return Result;
	}

	vector<uint8_t> Bytecode;
	{
		// CProfilerScope scope(pProfiler, "Shader.ReadBytecode");
		Result = Read_CompiledEffect(CompiledPath, Bytecode);
	}

	if (FAILED(Result))
	{
		return Result;
	}

	ComPtr<ID3DX11Effect> Effect;
	{
		// CProfilerScope scope(pProfiler, "Shader.CreateEffect");
		Result =
			D3DX11CreateEffectFromMemory(Bytecode.data(), Bytecode.size(), 0u, m_pDevice.Get(), Effect.GetAddressOf());
	}

	if (FAILED(Result) || nullptr == Effect || !Effect->IsValid())
	{
		return FAILED(Result) ? Result : E_FAIL;
	}

	// 첫 technique과 pass 개수의 유효성을 확인한 뒤 공유 변수 테이블을 구성한다.
	D3DX11_EFFECT_DESC EffectDesc{};
	Result = Effect->GetDesc(&EffectDesc);

	if (FAILED(Result) || 0u == EffectDesc.Techniques)
	{
		return FAILED(Result) ? Result : E_FAIL;
	}

	ID3DX11EffectTechnique* pTechnique = Effect->GetTechniqueByIndex(0u);

	if (nullptr == pTechnique || !pTechnique->IsValid())
	{
		return E_FAIL;
	}

	D3DX11_TECHNIQUE_DESC TechniqueDesc{};
	Result = pTechnique->GetDesc(&TechniqueDesc);

	if (FAILED(Result) || 0u == TechniqueDesc.Passes || TechniqueDesc.Passes > MaxCompiledEffectPasses)
	{
		return FAILED(Result) ? Result : E_FAIL;
	}

	// 이 Prototype의 입력 요소는 고정되어 있다. pass의 입력 signature 바이트가 같으면
	// 동일한 불변 D3D 입력 레이아웃을 공유할 수 있다.
	// 사용 위치 · Shader.cpp의 CShader::Initialize_Prototype
	struct INPUT_SIGNATURE_LAYOUT final
	{
		const void* pBytes = nullptr;
		size_t iByteCount = 0u;
		size_t iLayoutIndex = 0u;
	};
	vector<INPUT_SIGNATURE_LAYOUT> UniqueInputSignatures;
	vector<ComPtr<ID3D11InputLayout>> InputLayouts;
	shared_ptr<EFFECT_BINDINGS> Bindings;

	try
	{
		// CProfilerScope scope(pProfiler, "Shader.BuildBindings");
		UniqueInputSignatures.reserve(TechniqueDesc.Passes);
		InputLayouts.reserve(TechniqueDesc.Passes);
		Bindings = std::make_shared<EFFECT_BINDINGS>();
		Bindings->Passes.reserve(TechniqueDesc.Passes);
		Bindings->PassPolicies.reserve(TechniqueDesc.Passes);
		Bindings->PassLeafSuffixes.reserve(TechniqueDesc.Passes);

		// 판단 2. 해시 mask로 순환할 수 있도록 2의 거듭제곱 용량을 고른다. 등록 변수 수의 두 배 이상을 확보해 빈 슬롯을 남긴다.
		size_t VariableCapacity = 2u;

		while (VariableCapacity < static_cast<size_t>(EffectDesc.GlobalVariables) * 2u)
		{
			VariableCapacity *= 2u;
		}

		Bindings->Variables.resize(VariableCapacity);
		Bindings->iVariableMask = VariableCapacity - 1u;

		for (uint32_t i = 0u; i < EffectDesc.GlobalVariables; ++i)
		{
			ID3DX11EffectVariable* pIndexedVariable = Effect->GetVariableByIndex(i);

			if (nullptr == pIndexedVariable || !pIndexedVariable->IsValid())
			{
				return E_FAIL;
			}

			D3DX11_EFFECT_VARIABLE_DESC VariableDesc{};
			Result = pIndexedVariable->GetDesc(&VariableDesc);

			if (FAILED(Result))
			{
				return Result;
			}

			if (nullptr == VariableDesc.Name || '\0' == VariableDesc.Name[0])
			{
				continue;
			}

			// 판단 2-1. Fx11의 이름 조회 우선순위를 포함해 공개 이름을 한 번 해석한다.
			// 이후 렌더링은 이 Effect별 고정 테이블에서 변수 핸들을 찾는다.
			ID3DX11EffectVariable* pVariable = Effect->GetVariableByName(VariableDesc.Name);

			if (nullptr == pVariable || !pVariable->IsValid())
			{
				return E_FAIL;
			}

			const uint64_t NameHash = Hash_VariableName(VariableDesc.Name);
			size_t Slot = static_cast<size_t>(NameHash) & Bindings->iVariableMask;

			while (nullptr != Bindings->Variables[Slot].pVariable &&
				   std::strcmp(Bindings->Variables[Slot].strName.c_str(), VariableDesc.Name) != 0)
			{
				Slot = (Slot + 1u) & Bindings->iVariableMask;
			}

			VARIABLE_BINDING& Binding = Bindings->Variables[Slot];

			if (nullptr != Binding.pVariable)
			{
				continue;
			}

			Binding.strName = VariableDesc.Name;
			Binding.iNameHash = NameHash;
			Binding.pVariable = pVariable;

			// 같은 변수에서 행렬용과 SRV용 접근자를 구해 둔다. FX11은 맞지 않는 형식에
			// 무효한 객체를 줄 수 있어 IsValid까지 확인한 뒤 바인딩 단계에 nullptr로 알린다.
			Binding.pMatrix = pVariable->AsMatrix();

			if (nullptr != Binding.pMatrix && !Binding.pMatrix->IsValid())
			{
				Binding.pMatrix = nullptr;
			}

			Binding.pResource = pVariable->AsShaderResource();

			if (nullptr != Binding.pResource && !Binding.pResource->IsValid())
			{
				Binding.pResource = nullptr;
			}
		}
	}
	catch (const std::bad_alloc&)
	{
		return E_OUTOFMEMORY;
	}

	{
		// CProfilerScope scope(pProfiler, "Shader.CreateInputLayouts");
		for (uint32_t i = 0u; i < TechniqueDesc.Passes; ++i)
		{
			ID3DX11EffectPass* pPass = pTechnique->GetPassByIndex(i);

			if (nullptr == pPass || !pPass->IsValid())
			{
				return E_FAIL;
			}

			D3DX11_PASS_DESC PassDesc{};
			Result = pPass->GetDesc(&PassDesc);

			if (FAILED(Result))
			{
				return Result;
			}

			if (nullptr == PassDesc.pIAInputSignature || 0u == PassDesc.IAInputSignatureSize)
			{
				return E_FAIL;
			}

			// 판단 3. annotation이 있으면 기본 FX 전용/variant/사용 불가 중 하나로 검증한다.
			PROGRAM_PASS_POLICY policy = PROGRAM_PASS_POLICY::VARIANT;
			auto* annotation = pPass->GetAnnotationByName("ProgramVariantPass");

			if (annotation && annotation->IsValid())
			{
				D3DX11_EFFECT_TYPE_DESC type{};
				int value = -1;
				auto* scalar = annotation->AsScalar();

				if (FAILED(annotation->GetType()->GetDesc(&type)) || type.Class != D3D_SVC_SCALAR ||
					type.Type != D3D_SVT_INT || type.Elements != 0u || type.Rows != 1u || type.Columns != 1u ||
					nullptr == scalar || !scalar->IsValid() || FAILED(scalar->GetInt(&value)) || value < 0 ||
					value > static_cast<int>(PROGRAM_PASS_POLICY::UNAVAILABLE))
				{
					return E_FAIL;
				}

				policy = static_cast<PROGRAM_PASS_POLICY>(value);
			}

			Bindings->PassPolicies.push_back(policy);

			// selector 범위는 기본 leaf를 보완한다. 자식 annotation은 재귀·순환 전에 거부한다.
			try
			{
				string leafSuffix, selector, ranges;

				if (FAILED(Read_LeafAnnotation(pPass, "ShaderLeaf", leafSuffix)) ||
					FAILED(Read_LeafAnnotation(pPass, "ShaderLeafSelector", selector)) ||
					FAILED(Read_LeafAnnotation(pPass, "ShaderLeafRanges", ranges)))
				{
					return E_FAIL;
				}

				if ((!leafSuffix.empty() || !selector.empty() || !ranges.empty()) &&
					(ShaderLoadDepth != 1u || policy == PROGRAM_PASS_POLICY::UNAVAILABLE))
				{
					return E_FAIL;
				}

				if ((!leafSuffix.empty() && !Is_SafeLeafSuffix(leafSuffix)) || (selector.empty() != ranges.empty()) ||
					(!selector.empty() && leafSuffix.empty()))
				{
					return E_FAIL;
				}

				if (!selector.empty())
				{
					if (selector.size() > 128u || (selector[0] >= '0' && selector[0] <= '9'))
					{
						return E_FAIL;
					}

					for (const char token : selector)
					{
						if (!((token >= 'A' && token <= 'Z') || (token >= 'a' && token <= 'z') ||
							  (token >= '0' && token <= '9') || token == '_'))
						{
							return E_FAIL;
						}
					}
				}

				vector<LEAF_RANGE> parsed;
				size_t cursor = 0u;

				while (cursor < ranges.size())
				{
					LEAF_RANGE range;

					if (parsed.size() >= 64u || !Read_LeafRangeNumber(ranges, cursor, range.iFirst) ||
						cursor >= ranges.size() || ranges[cursor++] != '-' ||
						!Read_LeafRangeNumber(ranges, cursor, range.iLast) || cursor >= ranges.size() ||
						ranges[cursor++] != '=' || range.iFirst > range.iLast ||
						(!parsed.empty() && range.iFirst <= parsed.back().iLast))
					{
						return E_FAIL;
					}

					const size_t end = ranges.find(';', cursor);
					range.strSuffix = ranges.substr(cursor, end == string::npos ? end : end - cursor);

					if (!Is_SafeLeafSuffix(range.strSuffix))
					{
						return E_FAIL;
					}

					parsed.push_back(std::move(range));

					if (end == string::npos)
					{
						break;
					}

					cursor = end + 1u;

					if (cursor == ranges.size())
					{
						return E_FAIL;
					}
				}

				Bindings->PassLeafSuffixes.push_back(std::move(leafSuffix));
				Bindings->PassLeafSelectors.push_back(std::move(selector));
				Bindings->PassLeafRanges.push_back(std::move(parsed));
			}
			catch (const std::bad_alloc&)
			{
				return E_OUTOFMEMORY;
			}

			// 동일한 정점 입력을 쓰는 패스는 레이아웃을 공유한다. 바이트 수가 다른 서명은 비교하지 않는다.
			size_t layoutIndex = InputLayouts.size();

			for (const auto& signature : UniqueInputSignatures)
			{
				if (signature.iByteCount == PassDesc.IAInputSignatureSize &&
					0 == std::memcmp(signature.pBytes, PassDesc.pIAInputSignature, signature.iByteCount))
				{
					layoutIndex = signature.iLayoutIndex;
					break;
				}
			}

			if (layoutIndex < InputLayouts.size())
			{
				InputLayouts.push_back(InputLayouts[layoutIndex]);
				Bindings->Passes.push_back(pPass);
				continue;
			}

			ComPtr<ID3D11InputLayout> InputLayout;
			Result = m_pDevice->CreateInputLayout(
				pElements,
				iNumElements,
				PassDesc.pIAInputSignature,
				PassDesc.IAInputSignatureSize,
				InputLayout.GetAddressOf());

			if (FAILED(Result) || nullptr == InputLayout)
			{
				return FAILED(Result) ? Result : E_FAIL;
			}

			UniqueInputSignatures.push_back(
				{PassDesc.pIAInputSignature, PassDesc.IAInputSignatureSize, InputLayouts.size()});
			InputLayouts.push_back(std::move(InputLayout));
			Bindings->Passes.push_back(pPass);
		}
	}

	// 판단 4. 입력 레이아웃 검증 이후 품질 sampler와 프로그램 그룹까지 준비해야 적용 가능한 Prototype이 된다.
	Result = Stage_TextureQualitySamplers(Effect.Get(), *Bindings);

	if (FAILED(Result))
	{
		return Result;
	}

	shared_ptr<PROGRAM_VARIANTS> ProgramVariants;
	Result = Stage_ProgramVariants(pShaderFilePath, pElements, iNumElements, Bindings, ProgramVariants);

	if (FAILED(Result))
	{
		return Result;
	}

	// 판단 5. 검증이 끝난 소유 자원을 한 객체에 연결한다. 이전 멤버는 이 지점 전의 실패에서는 보존된다.
	m_pEffect = std::move(Effect);
	m_InputLayouts = std::move(InputLayouts);
	m_pBindings = std::move(Bindings);
	m_pProgramVariants = std::move(ProgramVariants);
	m_iNumPasses = TechniqueDesc.Passes;

	return S_OK;
}

// Clone 초기화 훅이다. 현재 복사된 Effect 공유 상태 외의 인스턴스 입력은 없다.
// 호출 위치 · Shader.cpp의 CShader::Clone.
HRESULT CShader::Initialize(void* pArg)
{
	return S_OK;
}

// 초기화가 호출한다. 지정한 surface sampler의 기존 MinLOD/MaxLOD 범위 안에서 품질 후보를 준비한다.
// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype
HRESULT CShader::Stage_TextureQualitySamplers(ID3DX11Effect* pEffect, EFFECT_BINDINGS& bindings)
{
	// 기존 shader 계약에서 surface 입력으로 지정한 sampler만 품질 후보를 만든다.
	// BRDF 표나 roughness cube를 읽는 lightmap/lookup sampler의 상태는 유지한다.
	constexpr const char* names[] = {
		"MaterialAnisotropicSampler",
		"SurfaceAnisotropicSampler",
		"SurfaceMirrorUSampler",
		"SurfaceMirrorVSampler",
		"SurfaceMirrorUVSampler",
		"SourceCharacterSampler",
		"SourceCharacterStampSampler",
		"SourceMapMonsterStateSampler",
		"SourceMapSkyCloudSampler",
		"LinearSampler"};
	auto* const surfaceVariable = pEffect->GetVariableByName("SurfaceAnisotropicSampler");
	const bool surface = surfaceVariable && surfaceVariable->IsValid();

	try
	{
		for (const char* name : names)
		{
			// 판단 1. 인스턴싱 surface pass만 LinearSampler를 이 품질 계약에 포함한다.
			// 같은 이름을 쓰는 UI와 deferred 후처리는 자체 sampler 상태를 유지한다.
			if (0 == std::strcmp(name, "LinearSampler") && !surface)
			{
				continue;
			}

			auto* variable = pEffect->GetVariableByName(name);

			if (!variable || !variable->IsValid())
			{
				continue;
			}

			auto* sampler = variable->AsSampler();
			D3DX11_EFFECT_TYPE_DESC type{};

			if (!sampler || !sampler->IsValid() || FAILED(variable->GetType()->GetDesc(&type)) || type.Elements != 0u)
			{
				return E_FAIL;
			}

			TEXTURE_QUALITY_SAMPLER staged;
			staged.pVariable = sampler;
			HRESULT result = sampler->GetSampler(0u, staged.Levels[0].GetAddressOf());

			if (FAILED(result) || !staged.Levels[0])
			{
				return FAILED(result) ? result : E_FAIL;
			}

			D3D11_SAMPLER_DESC original{};
			staged.Levels[0]->GetDesc(&original);

			for (uint32_t mip = 1u; mip < 4u; ++mip)
			{
				auto desc = original;
				desc.MinLOD = std::min(desc.MaxLOD, std::max(desc.MinLOD, static_cast<float>(mip)));
				result = m_pDevice->CreateSamplerState(&desc, staged.Levels[mip].GetAddressOf());

				if (FAILED(result))
				{
					return result;
				}
			}

			bindings.TextureQualitySamplers.push_back(std::move(staged));
		}
	}
	catch (const std::bad_alloc&)
	{
		return E_OUTOFMEMORY;
	}

	return S_OK;
}

// Begin이 현재 품질을 공유 Effect에 적용한다. 이미 같은 단계면 생략하고 모든 setter 성공 후 적용 단계를 갱신한다.
// 호출 위치 · Shader.cpp의 CShader::Begin
HRESULT CShader::Apply_TextureQuality(uint32_t iMinMip)
{
	if (iMinMip >= 4u)
	{
		return E_INVALIDARG;
	}

	auto& bindings = *m_pBindings;

	if (bindings.iAppliedTextureMinMip == iMinMip)
	{
		return S_OK;
	}

	for (size_t i = 0u; i < bindings.TextureQualitySamplers.size(); ++i)
	{
		auto& sampler = bindings.TextureQualitySamplers[i];
		const HRESULT result = sampler.pVariable->SetSampler(0u, sampler.Levels[iMinMip].Get());

		if (FAILED(result))
		{
			// 판단 1. 아직 draw를 제출하지 않았으므로 건드린 sampler를 이전 공유 상태로 돌린다.
			// 복구 SetSampler의 결과는 별도로 전파하지 않고 최초 실패를 반환한다.
			for (size_t rollback = 0u; rollback <= i; ++rollback)
			{
				auto& previous = bindings.TextureQualitySamplers[rollback];
				previous.pVariable->SetSampler(0u, previous.Levels[bindings.iAppliedTextureMinMip].Get());
			}

			return result;
		}
	}

	bindings.iAppliedTextureMinMip = iMinMip;

	return S_OK;
}

// Bind_RawValue, Bind_Matrix와 Bind_Texture가 공유하는 조회 경로다.
// 반환한 포인터는 이 Effect가 가진 고정 테이블 안의 한 칸이다.
CShader::VARIABLE_BINDING* CShader::Find_Variable(const char_t* pConstantName) const
{
	EFFECT_BINDINGS* pBindings = m_pBindings.get();

	// 판단 1. 이름이나 테이블이 없으면 읽을 칸도 없다.
	if (nullptr == pBindings || nullptr == pConstantName || '\0' == pConstantName[0])
	{
		return nullptr;
	}

	const uint64_t NameHash = Hash_VariableName(pConstantName);
	size_t Slot = static_cast<size_t>(NameHash) & pBindings->iVariableMask;

	// 판단 2. 해시가 같아도 다른 이름일 수 있다. 등록 순서대로 다음 칸을 검사하고 빈 칸에서 끝낸다.
	VARIABLE_BINDING* pVariables = pBindings->Variables.data();

	while (nullptr != pVariables[Slot].pVariable)
	{
		if (pVariables[Slot].iNameHash == NameHash && std::strcmp(pVariables[Slot].strName.c_str(), pConstantName) == 0)
		{
			return &pVariables[Slot];
		}

		Slot = (Slot + 1u) & pBindings->iVariableMask;
	}

	return nullptr;
}

// 이름의 unsigned byte에 FNV-1a 계산을 적용한다. nullptr/종료 문자 검증은 호출 경계에서 맡는다.
// 호출 위치 · Shader.cpp의 CShader::Initialize_Prototype, Shader.cpp의 CShader::Find_Variable
uint64_t CShader::Hash_VariableName(const char_t* pConstantName) noexcept
{
	uint64_t Hash = 14695981039346656037ull;

	// 판단 1. 이름의 unsigned byte에 FNV-1a 계산을 적용한다. nullptr/종료 문자 검증은 호출 경계에서 맡는다.
	for (; '\0' != *pConstantName; ++pConstantName)
	{
		Hash ^= static_cast<unsigned char>(*pConstantName);
		Hash *= 1099511628211ull;
	}

	return Hash;
}

// Prototype 등록이 사용할 소유 객체를 만든다. 초기화 실패는 로그를 남기고 임시 객체를 해제한다.
// 호출 위치 · Navigation.cpp의 CNavigation::Initialize_Prototype
unique_ptr<CShader> CShader::Create(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const tchar_t* pShaderFilePath,
	const D3D11_INPUT_ELEMENT_DESC* pElements,
	uint32_t iNumElements)
{
	auto pInstance = unique_ptr<CShader>(new CShader(pDevice, pContext));

	// 판단 1. Prototype 등록이 사용할 소유 객체를 만든다. 초기화 실패는 로그를 남기고 임시 객체를 해제한다.
	if (FAILED(pInstance->Initialize_Prototype(pShaderFilePath, pElements, iNumElements)))
	{
		return nullptr;
	}

	return pInstance;
}

// 복사된 컴포넌트를 shared_ptr로 반환한다. Effect와 캐시는 원본 및 다른 Clone과 공유된다.
// 호출 위치 · Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 저장한 원형의 가상 Clone을 호출한다. 태그가 셰이더 원형을 가리키면 이 구현을 사용한다.
shared_ptr<CPrototype> CShader::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CShader>(new CShader(*this));

	// 판단 1. 효과의 원형을 복사한 뒤 실행 인스턴스 준비 결과를 확인한다. 준비가 실패한 셰이더를 넘겨 나중에 렌더 패스 바인딩에서 다른 원인으로 보이지 않게 한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		return nullptr;
	}

	return pInstance;
}

NS_END
