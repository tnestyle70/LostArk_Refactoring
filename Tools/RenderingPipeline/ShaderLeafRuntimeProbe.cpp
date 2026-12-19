// 실제 후보 CShader를 창 없이 검사한다. 제품 CSO·DLL·설정은 변경하지 않는다.
#include "Shader.h"
#include "../Build/Tool_Defines.h"
#include "SourceCharacterProgramRegistry.h"
#include "Engine_VertexTypes.h"
#include "Fx11/d3dx11effect.h"
#include <d3dcompiler.h>
#include <psapi.h>

using namespace Engine;
namespace fs = filesystem;

// 호출 위치 · PrivateBytes, Compile. 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(bool condition, const char* message)
{
	if (!condition)
	{
		throw runtime_error(message);
	}
}

// 호출 위치 · wmain. 호출자에게 돌려주는 결과는 memory.PrivateUsage이다.
static uint64_t PrivateBytes()
{
	PROCESS_MEMORY_COUNTERS_EX memory{};

	Require(
		GetProcessMemoryInfo(
			GetCurrentProcess(),
			reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),
			sizeof(memory)) != FALSE,
		"GetProcessMemoryInfo failed");

	return memory.PrivateUsage;
}

// 입력은 test EXE 옆에서 만든 fixture뿐이다. FXC의 제품 빌드와 분리된 작은 D3DCompile이다.
// 호출 위치 · wmain. 검사 조건 중 sourceFile.good() && bytecode.good()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Compile(const fs::path& directory, const string& name, const string& source)
{
	ComPtr<ID3DBlob> code, errors;
	const HRESULT result = D3DCompile(
		source.data(),
		source.size(),
		name.c_str(),
		nullptr,
		nullptr,
		"main",
		"fx_5_0",
		D3DCOMPILE_OPTIMIZATION_LEVEL1,
		0u,
		&code,
		&errors);

	if (FAILED(result))
	{
		// 판단 1. 컴파일러가 원인 버퍼를 남겼을 때는 그 바이트를 오류 출력에 보존한다. 소스 진단과 셰이더 실행 단계의 실패를 구별할 수 있다.
		if (errors)
		{
			std::fwrite(errors->GetBufferPointer(), 1u, errors->GetBufferSize(), stderr);
		}

		throw runtime_error("synthetic FX compile failed: " + name);
	}

	ofstream sourceFile(directory / (name + ".hlsl"), ios::binary);
	sourceFile.write(source.data(), static_cast<streamsize>(source.size()));
	ofstream bytecode(directory / (name + ".cso"), ios::binary);
	bytecode.write(static_cast<const char*>(code->GetBufferPointer()), static_cast<streamsize>(code->GetBufferSize()));
	Require(sourceFile.good() && bytecode.good(), "fixture file write failed");
}

// 호출 위치 · wmain. 호출자에게 돌려주는 결과는 text.str()이다.
static string Effect(
	const string& annotation,
	bool pixel,
	float route = 0.f,
	const string& rawType = "float4",
	const string& passName = "Main",
	bool differentIA = false)
{
	ostringstream text;
	// 판단 1. 입력 레이아웃 차이를 시험하는 표본만 position의 성분 수와 참조식을 바꿔 서로 다른 정점 입력 선언을 만든다.
	text
		<< rawType
		<< " g_Raw = 0;\n"
		   "matrix g_Matrix; matrix g_BoneMatrices[512];\n"
		   "uint g_BoneIndex = 511; uint g_RowIndex = 0; uint g_SourceCharacterProgram = 0;\n"
		   "Texture2D g_Texture; Texture2D g_Textures[2];\n"
		   "SamplerState SurfaceAnisotropicSampler { Filter=ANISOTROPIC; MaxAnisotropy=8; AddressU=Wrap; AddressV=Mirror; AddressW=Clamp; MinLOD=0; MaxLOD=10; };\n"
		   "struct Input { "
		<< (differentIA ? "float4" : "float3")
		<< " position:POSITION; };\n"
		   "float4 VS(Input input):SV_POSITION { return "
		<< (differentIA ? "input.position" : "float4(input.position,1)")
		<< "; }\n"
		   "float4 PS():SV_TARGET { return "
		<< (rawType == "float4" ? "g_Raw" : "float4(g_Raw,0,0)")
		<< " + g_Matrix[g_RowIndex] + g_BoneMatrices[g_BoneIndex][0]"
		   " + g_Texture.SampleLevel(SurfaceAnisotropicSampler,float2(.5,.5),0)"
		   " + 2*g_Textures[0].SampleLevel(SurfaceAnisotropicSampler,float2(.5,.5),0)"
		   " + 4*g_Textures[1].SampleLevel(SurfaceAnisotropicSampler,float2(.5,.5),0)"
		   " + float4("
		<< route
		<< ",0,0,0); }\n"
		   "RasterizerState RS { FillMode=Solid; CullMode=None; };\n"
		   "DepthStencilState DS { DepthEnable=false; DepthWriteMask=Zero; StencilEnable=false; };\n"
		   "BlendState BS { BlendEnable[0]=false; RenderTargetWriteMask[0]=15; };\n"
		   "technique11 DefaultTechnique { pass "
		<< passName << " " << annotation
		<< " {\n"
		   "SetRasterizerState(RS); SetDepthStencilState(DS,0); SetBlendState(BS,float4(0,0,0,0),0xffffffff);\n"
		   "VertexShader=compile vs_5_0 VS(); GeometryShader=NULL; PixelShader="
		<< (pixel ? "compile ps_5_0 PS()" : "NULL") << "; } }\n";

	return text.str();
}

// 호출 위치 · wmain.
static string Leaf(const string& suffix)
{
	return "< int ProgramVariantPass=1; string ShaderLeaf=\"" + suffix + "\"; >";
}

class Fixture final
{
public:
	// 호출자에게 돌려주는 결과는 CShader::Create(device,context,path.c_str(),&element,1u)이다.
	unique_ptr<CShader> Load(const string& name)
	{
		const auto path = (directory / (name + ".hlsl")).wstring();

		return CShader::Create(device, context, path.c_str(), &element, 1u);
	}

	// 정해진 행·텍스처를 셰이더 변수에 바인딩해 뒤의 draw가 같은 시험 입력을 쓰게 한다.
	void Bind(CShader& shader, uint32_t selector = 0u)
	{
		const uint32_t last = 511u, row = 0u;
		ID3D11ShaderResourceView* array[]{textures[1].Get(), textures[2].Get()};

		Require(
			SUCCEEDED(shader.Bind_RawValue("g_Raw", &raw, sizeof(raw))) &&
				SUCCEEDED(shader.Bind_Matrix("g_Matrix", &matrix)) &&
				SUCCEEDED(shader.Bind_Matrices("g_BoneMatrices", bones.data(), uint32_t(bones.size()))) &&
				SUCCEEDED(shader.Bind_RawValue("g_BoneIndex", &last, sizeof(last))) &&
				SUCCEEDED(shader.Bind_RawValue("g_RowIndex", &row, sizeof(row))) &&
				SUCCEEDED(shader.Bind_RawValue("g_SourceCharacterProgram", &selector, sizeof(selector))) &&
				SUCCEEDED(shader.Bind_Texture("g_Texture", textures[0])) &&
				SUCCEEDED(shader.Bind_Textures("g_Textures", array, 2u)),
			"fixture bind failed");
	}

	// 검사 조건 중 SUCCEEDED(shader.Begin(0u))가 참인지 확인해 이 경로의 회귀를 검출한다.
	array<float, 4> Draw(CShader& shader)
	{
		ID3D11RenderTargetView* view = rtv.Get();
		context->OMSetRenderTargets(1u, &view, nullptr);

		const float clear[4]{};
		context->ClearRenderTargetView(view, clear);
		ID3D11Buffer* vertex = vertices.Get();
		const UINT stride = 12u, offset = 0u;
		context->IASetVertexBuffers(0u, 1u, &vertex, &stride, &offset);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

		const D3D11_VIEWPORT viewport{0, 0, 1, 1, 0, 1};
		context->RSSetViewports(1u, &viewport);
		Require(SUCCEEDED(shader.Begin(0u)), "Begin failed");
		context->Draw(3u, 0u);
		context->CopyResource(staging.Get(), target.Get());
		D3D11_MAPPED_SUBRESOURCE mapped{};

		Require(SUCCEEDED(context->Map(staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped)), "pixel readback failed");
		array<float, 4> output;
		std::memcpy(output.data(), mapped.pData, sizeof(output));
		context->Unmap(staging.Get(), 0u);

		return output;
	}

	// 검사 조건 중 found가 참인지 확인해 이 경로의 회귀를 검출한다.
	D3D11_SAMPLER_DESC Sampler()
	{
		ID3D11SamplerState* samplers[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT]{};
		context->PSGetSamplers(0u, UINT(std::size(samplers)), samplers);
		D3D11_SAMPLER_DESC result{};
		bool found = false;

		// 판단 1. 비어 있는 샘플러 슬롯은 설정 근거가 없다. 바인딩된 샘플러의 상태를 읽고 조회로 얻은 인터페이스 참조는 각각 돌려준다.
		for (auto* sampler : samplers)
		{
			if (sampler)
			{
				if (!found)
				{
					sampler->GetDesc(&result);
					found = true;
				}

				sampler->Release();
			}
		}

		Require(found, "PS sampler missing");

		return result;
	}
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> context;
	ComPtr<ID3D11Texture2D> target, staging;
	ComPtr<ID3D11RenderTargetView> rtv;
	ComPtr<ID3D11Buffer> vertices;
	array<ComPtr<ID3D11ShaderResourceView>, 3> textures;
	D3D11_INPUT_ELEMENT_DESC element{
		"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, 0u, D3D11_INPUT_PER_VERTEX_DATA, 0u};
	float4x4_t matrix{};
	array<float4x4_t, 512> bones{};
	float4_t raw{1.f, 2.f, 3.f, 4.f};
	fs::path directory;

public:
	// 검사 조건 중 SUCCEEDED(device->CreateTexture2D(&td,nullptr,&staging))가 참인지 확인해 이 경로의 회귀를 검출한다.
	explicit Fixture(fs::path path) : directory(std::move(path))
	{
		D3D_FEATURE_LEVEL feature{};

		Require(
			SUCCEEDED(D3D11CreateDevice(
				nullptr,
				D3D_DRIVER_TYPE_WARP,
				nullptr,
				0u,
				nullptr,
				0u,
				D3D11_SDK_VERSION,
				&device,
				&feature,
				&context)),
			"headless WARP creation failed");
		D3D11_TEXTURE2D_DESC td{};
		td.Width = td.Height = td.MipLevels = td.ArraySize = 1u;
		td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
		td.SampleDesc.Count = 1u;
		td.BindFlags = D3D11_BIND_RENDER_TARGET;
		Require(
			SUCCEEDED(device->CreateTexture2D(&td, nullptr, &target)) &&
				SUCCEEDED(device->CreateRenderTargetView(target.Get(), nullptr, &rtv)),
			"target creation failed");
		td.BindFlags = 0u;
		td.Usage = D3D11_USAGE_STAGING;
		td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		Require(SUCCEEDED(device->CreateTexture2D(&td, nullptr, &staging)), "staging creation failed");

		const float positions[]{-1.f, -1.f, .5f, -1.f, 3.f, .5f, 3.f, -1.f, .5f};
		D3D11_BUFFER_DESC vb{};
		vb.ByteWidth = sizeof(positions);
		vb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		D3D11_SUBRESOURCE_DATA data{positions, 0u, 0u};

		Require(SUCCEEDED(device->CreateBuffer(&vb, &data, &vertices)), "vertex creation failed");

		for (size_t i = 0u; i < textures.size(); ++i)
		{
			td.Usage = D3D11_USAGE_DEFAULT;
			td.CPUAccessFlags = 0u;
			td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

			const float values[]{float(i + 1u) * .25f, float(i + 1u) * .5f, float(i + 1u) * .75f, float(i + 1u)};
			D3D11_SUBRESOURCE_DATA textureData{values, 16u, 0u};
			ComPtr<ID3D11Texture2D> texture;

			Require(
				SUCCEEDED(device->CreateTexture2D(&td, &textureData, &texture)) &&
					SUCCEEDED(device->CreateShaderResourceView(texture.Get(), nullptr, &textures[i])),
				"SRV creation failed");
		}

		// 비대칭 값을 사용해 전치와 배열 끝부분의 누락을 수치로 구별한다.
		// 판단 1. 행과 열마다 다른 값을 채워 행렬이 전치되거나 상수 위치가 어긋난 경우 출력값에서 드러나게 한다.
		for (uint32_t row = 0; row < 4u; ++row)
		{
			for (uint32_t col = 0; col < 4u; ++col)
			{
				matrix.m[row][col] = float(row * 4u + col + 11u);
			}
		}

		for (uint32_t bone = 0; bone < 512u; ++bone)
		{
			for (uint32_t row = 0; row < 4u; ++row)
			{
				for (uint32_t col = 0; col < 4u; ++col)
				{
					bones[bone].m[row][col] = float(bone * 16u + row * 4u + col + 101u) * .125f;
				}
			}
		}
	}
};

// 호출 위치 · wmain.
static void Equal(const array<float, 4>& first, const array<float, 4>& second, float route = 0.f)
{
	for (size_t component = 0; component < 4u; ++component)
	{
		// 판단 1. 경로를 구분하는 오프셋은 첫 성분에만 적용한다. 나머지 성분까지 달라지면 경로 표시 외의 수치가 바뀐 것이다.
		Require(
			std::abs(first[component] + (component == 0u ? route : 0.f) - second[component]) < .001f,
			"numeric route/raw/matrix/bone/SRV mismatch");
	}
}

// 호출 위치 · wmain.
template <class Function> static double Measure(uint32_t iterations, Function function)
{
	// 판단 1. 처음 몇 차례 실행은 예열에 쓰고 그다음 반복만 측정해 최초 초기화 비용이 경로 간 비교에 섞이지 않게 한다.
	for (uint32_t i = 0; i < 16u; ++i)
	{
		function(i);
	}

	const auto begin = chrono::steady_clock::now();

	for (uint32_t i = 0; i < iterations; ++i)
	{
		function(i);
	}

	return chrono::duration<double, micro>(chrono::steady_clock::now() - begin).count() / iterations;
}

// 제품 owner의 실제 ABI를 검사하는 별도 모드다. fixture 수치와 혼합하지 않고 draw 없이
// 모든 pass/selector/source-group의 Begin 및 직접 child의 UNAVAILABLE 거절만 확인한다.
// 호출 위치 · wmain. 검사 조건 중 !supported.empty()가 참인지 확인해 이 경로의 회귀를 검출한다.
static int ProductionProbe(const fs::path& directory)
{
	Fixture fixture(directory);
	// 검사 코드의 ProductionProbe에서 같은 값으로 묶이는 elementCount를 이 형식으로 전달한다.
	struct Owner
	{
		const char* name;
		const D3D11_INPUT_ELEMENT_DESC* elements;
		uint32_t elementCount;
	};
	const Owner owners[]{
		{"Shader_Deferred", VTXTEX::Elements, VTXTEX::iNumElements},
		{"Shader_VtxMeshBinary", VTXMESH::Elements, VTXMESH::iNumElements},
		{"Shader_VtxAnimMeshBinary", VTXANIMMESH::Elements, VTXANIMMESH::iNumElements}};
	uint32_t totalBegin = 0u, totalRejected = 0u, totalChildren = 0u, totalUnsupported = 0u;

	// 판단 1. 제품 셰이더의 소유자별로 바이트코드를 읽고 반영된 프로그램을 비교한다. 한 그룹의 반사 결과만으로 전체 계열을 대표하지 않는다.
	for (const auto& owner : owners)
	{
		const auto reflect = [&](const string& stem)
		{
			ifstream input(directory / (stem + ".cso"), ios::binary);

			Require(input.good(), "production CSO missing");

			const vector<char> bytes((istreambuf_iterator<char>(input)), {});
			ComPtr<ID3DX11Effect> effect;

			Require(
				SUCCEEDED(D3DX11CreateEffectFromMemory(bytes.data(), bytes.size(), 0u, fixture.device.Get(), &effect)),
				"production FX reflection load failed");
			return effect;
		};
		auto reflected = reflect(owner.name);
		auto* technique = reflected->GetTechniqueByName("DefaultTechnique");
		D3DX11_TECHNIQUE_DESC techniqueDesc{};

		Require(SUCCEEDED(technique->GetDesc(&techniqueDesc)), "production technique missing");
		map<string, set<uint32_t>> selectors;
		set<string> childStems;
		vector<int> ownerPolicies;

		for (const auto& group : SourceCharacterProgramGroups)
		{
			char suffix[40]{};
			std::snprintf(suffix, sizeof(suffix), "_SourceGroup%03u", group.first);
			childStems.insert(string(owner.name) + suffix);
		}

		for (uint32_t pass = 0u; pass < techniqueDesc.Passes; ++pass)
		{
			auto* p = technique->GetPassByIndex(pass);
			int policy = 0;
			auto* policyAnnotation = p->GetAnnotationByName("ProgramVariantPass");

			if (policyAnnotation->IsValid())
			{
				Require(SUCCEEDED(policyAnnotation->AsScalar()->GetInt(&policy)), "owner policy unreadable");
			}

			ownerPolicies.push_back(policy);

			const char* leaf = nullptr;

			if (SUCCEEDED(p->GetAnnotationByName("ShaderLeaf")->AsString()->GetString(&leaf)) && leaf && *leaf)
			{
				childStems.insert(string(owner.name) + "_" + leaf);
			}

			const char* variable = nullptr;
			const char* ranges = nullptr;

			if (FAILED(p->GetAnnotationByName("ShaderLeafSelector")->AsString()->GetString(&variable)) || !variable ||
				!*variable)
			{
				continue;
			}

			Require(
				SUCCEEDED(p->GetAnnotationByName("ShaderLeafRanges")->AsString()->GetString(&ranges)) && ranges,
				"selector ranges missing");
			istringstream list(ranges);
			string item;

			while (std::getline(list, item, ';'))
			{
				const auto dash = item.find('-'), equal = item.find('=');

				Require(dash != string::npos && equal != string::npos && dash < equal, "selector ranges malformed");
				selectors[variable].insert(static_cast<uint32_t>(std::stoul(item.substr(0u, dash))));
				selectors[variable].insert(
					static_cast<uint32_t>(std::stoul(item.substr(dash + 1u, equal - dash - 1u))));
				childStems.insert(string(owner.name) + "_" + item.substr(equal + 1u));
			}
		}

		reflected.Reset();

		const auto shaderPath = (directory / (string(owner.name) + ".hlsl")).wstring();
		const auto before = chrono::steady_clock::now();
		auto shader =
			CShader::Create(fixture.device, fixture.context, shaderPath.c_str(), owner.elements, owner.elementCount);

		if (!shader)
		{
			throw runtime_error(string(owner.name) + ": actual owner Create failed");
		}

		const double loadMs = chrono::duration<double, milli>(chrono::steady_clock::now() - before).count();
		const auto bind = [&](const string& variable, uint32_t value)
		{
			if (FAILED(shader->Bind_RawValue(variable.c_str(), &value, sizeof(value))))
			{
				throw runtime_error(string(owner.name) + ": bind " + variable + " failed");
			}
		};
		uint32_t ownerBegins = 0u, unsupportedRejected = 0u;
		const auto allPasses = [&](const string& scenario, bool unsupported = false)
		{
			for (uint32_t pass = 0u; pass < techniqueDesc.Passes; ++pass)
			{
				const bool expectedFailure = unsupported && ownerPolicies[pass] != 1;

				if (FAILED(shader->Begin(pass)) != expectedFailure)
				{
					throw runtime_error(
						string(owner.name) + ": " + scenario + " Begin pass " + to_string(pass) +
						" disagrees with policy");
				}

				if (expectedFailure)
				{
					++unsupportedRejected;
				}
				else
				{
					++ownerBegins;
				}
			}
		};

		bind("g_SourceCharacterProgram", 0u);
		allPasses("default");

		for (const auto& group : SourceCharacterProgramGroups)
		{
			// 그룹은 컴파일 묶음이다. 그 안의 실제 등록 ID 양끝만 성공해야 한다.
			set<uint32_t> supported;

			for (uint32_t value = group.first; value <= group.last; ++value)
			{
				if (Is_SourceCharacterProgramSupported(value))
				{
					supported.insert(value);
				}
			}

			Require(!supported.empty(), "source group contains no registered program");

			for (uint32_t value : {*supported.begin(), *supported.rbegin()})
			{
				bind("g_SourceCharacterProgram", value);
				allPasses("source " + to_string(value));
			}
		}

		bind("g_SourceCharacterProgram", UINT32_MAX);
		allPasses("unsupported program", true);
		bind("g_SourceCharacterProgram", 0u);

		for (const auto& [variable, values] : selectors)
		{
			for (uint32_t value : values)
			{
				bind(variable, value);
				allPasses(variable + "=" + to_string(value));
			}

			bind(variable, 0u);
		}

		shader.reset();
		uint32_t rejected = 0u, childBegins = 0u;

		for (const auto& stem : childStems)
		{
			auto effect = reflect(stem);
			auto* childTechnique = effect->GetTechniqueByName("DefaultTechnique");
			D3DX11_TECHNIQUE_DESC childDesc{};

			Require(
				SUCCEEDED(childTechnique->GetDesc(&childDesc)) && childDesc.Passes == techniqueDesc.Passes,
				"child pass count mismatch");

			const auto childPath = (directory / (stem + ".hlsl")).wstring();
			auto child =
				CShader::Create(fixture.device, fixture.context, childPath.c_str(), owner.elements, owner.elementCount);

			if (!child)
			{
				throw runtime_error(stem + ": direct child Create failed");
			}

			for (uint32_t pass = 0u; pass < childDesc.Passes; ++pass)
			{
				int policy = 0;
				auto* annotation = childTechnique->GetPassByIndex(pass)->GetAnnotationByName("ProgramVariantPass");

				if (annotation->IsValid())
				{
					Require(SUCCEEDED(annotation->AsScalar()->GetInt(&policy)), "child policy unreadable");
				}

				const HRESULT result = child->Begin(pass);

				if ((policy == 2) != FAILED(result))
				{
					throw runtime_error(stem + ": direct pass policy mismatch at " + to_string(pass));
				}

				if (policy == 2)
				{
					++rejected;
				}
				else
				{
					++childBegins;
				}
			}
		}

		totalBegin += ownerBegins + childBegins;
		totalRejected += rejected;
		totalChildren += static_cast<uint32_t>(childStems.size());
		totalUnsupported += unsupportedRejected;
		std::printf(
			"{\"productionOwner\":{\"name\":\"%s\",\"passed\":true,\"passCount\":%u,\"stagedChildCount\":%u,\"ownerBeginCount\":%u,\"directChildBeginCount\":%u,\"unavailableRejectedCount\":%u,\"unsupportedProgramRejectedCount\":%u,\"ownerLoadMs\":%.6f}}\n",
			owner.name,
			techniqueDesc.Passes,
			static_cast<uint32_t>(childStems.size()),
			ownerBegins,
			childBegins,
			rejected,
			unsupportedRejected,
			loadMs);
		std::fflush(stdout);
	}

	std::printf(
		"{\"shaderLeafProduction\":{\"passed\":true,\"ownerCount\":3,\"stagedChildCount\":%u,\"successfulBeginCount\":%u,\"unavailableRejectedCount\":%u,\"unsupportedProgramRejectedCount\":%u,\"limits\":\"Actual CShader and full supplied CSOs; headless WARP Create/Begin only, no draw, scene pixels, GPU cost or visual equivalence claim. Reflection effects are loaded before owner timing.\"}}\n",
		totalChildren,
		totalBegin,
		totalRejected,
		totalUnsupported);

	return 0;
}

// 명령줄에서 프로그램을 시작할 때 CRT가 호출하며 실행 결과를 종료 코드로 돌려준다.
int wmain(int argc, wchar_t** argv)
{
	try
	{
		Require(
			argc == 2 || (argc == 3 && 0 == std::wcscmp(argv[2], L"--production")),
			"expected isolated fixture directory [--production]");

		const fs::path directory = fs::absolute(argv[1]);
		wchar_t module[MAX_PATH]{};

		Require(GetModuleFileNameW(nullptr, module, MAX_PATH) != 0u, "module path failed");
		Require(fs::equivalent(directory, fs::path(module).parent_path()), "fixtures must be beside this isolated EXE");

		// 판단 1. 제품 바이트코드 위치를 받은 실행은 해당 파일의 반사 검증으로 들어간다. 자체 생성 표본의 결과와 구분한다.
		if (argc == 3)
		{
			return ProductionProbe(directory);
		}

		const string direct = Effect("< int ProgramVariantPass=1; >", true);
		const string owner = Effect(Leaf("Main"), false);

		Compile(directory, "SyntheticDirect", direct);
		Compile(directory, "SyntheticLeaf", owner);
		Compile(directory, "SyntheticLeaf_Main", direct);
		Fixture fixture(directory);
		auto baseline = fixture.Load("SyntheticDirect");
		auto routed = fixture.Load("SyntheticLeaf");

		Require(baseline && routed, "initial shader load failed");
		fixture.Bind(*baseline);
		fixture.Bind(*routed);

		const auto expected = fixture.Draw(*baseline);
		const auto baselineSampler = fixture.Sampler();

		Equal(expected, fixture.Draw(*routed));

		const auto routedSampler = fixture.Sampler();

		Require(
			0 == std::memcmp(&baselineSampler, &routedSampler, sizeof(baselineSampler)),
			"default quality sampler changed");
		Require(
			baselineSampler.MinLOD == 0.f && baselineSampler.MaxAnisotropy == 8u &&
				baselineSampler.AddressV == D3D11_TEXTURE_ADDRESS_MIRROR,
			"unexpected original sampler descriptor");

		// direct와 leaf의 상호 비교뿐 아니라 setter에 전달한 입력 자체와도 비교한다.
		const array<float, 4> inputExpected{
			fixture.raw.x + fixture.matrix.m[0][0] + fixture.bones[511].m[0][0] + 4.25f,
			fixture.raw.y + fixture.matrix.m[0][1] + fixture.bones[511].m[0][1] + 8.5f,
			fixture.raw.z + fixture.matrix.m[0][2] + fixture.bones[511].m[0][2] + 12.75f,
			fixture.raw.w + fixture.matrix.m[0][3] + fixture.bones[511].m[0][3] + 17.f};

		Equal(inputExpected, expected);

		auto clone = std::dynamic_pointer_cast<CShader>(routed->Clone(nullptr));

		Require(clone != nullptr, "Clone failed");
		fixture.raw.x = 9.f;
		fixture.Bind(*clone);
		Equal(fixture.Draw(*clone), fixture.Draw(*routed));

		auto cloneExpected = inputExpected;
		cloneExpected[0] += 8.f;
		Equal(cloneExpected, fixture.Draw(*routed));
		fixture.raw.x = 1.f;
		fixture.Bind(*baseline);
		fixture.Bind(*routed);

		// 슬롯별 가중치가 달라 texture를 교환해도 동일합이 되는 허점을 피한다.
		// 단일 SRV와 배열을 차례로 교체해 최초 복사 이후 revision 전달을 확인한다.
		const auto oldSingle = fixture.textures[0];
		fixture.textures[0] = fixture.textures[2];
		fixture.Bind(*baseline);
		fixture.Bind(*routed);
		Equal(fixture.Draw(*baseline), fixture.Draw(*routed));

		auto singleExpected = inputExpected;

		for (size_t channel = 0u; channel < 4u; ++channel)
		{
			singleExpected[channel] += float(channel + 1u) * .5f;
		}

		Equal(singleExpected, fixture.Draw(*routed));
		fixture.textures[0] = oldSingle;
		std::swap(fixture.textures[1], fixture.textures[2]);
		fixture.Bind(*baseline);
		fixture.Bind(*routed);
		Equal(fixture.Draw(*baseline), fixture.Draw(*routed));

		auto arrayExpected = inputExpected;

		for (size_t channel = 0u; channel < 4u; ++channel)
		{
			arrayExpected[channel] -= float(channel + 1u) * .5f;
		}

		Equal(arrayExpected, fixture.Draw(*routed));
		std::swap(fixture.textures[1], fixture.textures[2]);
		fixture.Bind(*baseline);
		fixture.Bind(*routed);

		uint32_t rejected = 0u;
		const auto reject = [&](const char* name, const string& parent, const string& child, bool writeChild = true)
		{
			Compile(directory, name, parent);

			if (writeChild)
			{
				Compile(directory, string(name) + "_Main", child);
			}

			Require(!fixture.Load(name), "invalid fixture unexpectedly accepted");
			++rejected;
		};

		reject("Missing", Effect(Leaf("Absent"), false), direct, false);
		Compile(directory, "Escape", direct);
		fs::create_directories(directory / "Path_Sub");
		reject("Path", Effect(Leaf("Sub/../Escape"), false), direct, false);
		Compile(directory, "Reserved_SourceGroup001", direct);
		reject("Reserved", Effect(Leaf("SourceGroup001"), false), direct, false);
		Compile(directory, "Cycle_Main_Main", direct);
		reject("Cycle", owner, Effect(Leaf("Main"), false));
		reject("Type", owner, Effect("< int ProgramVariantPass=1; >", true, 0.f, "float2"));
		reject("Name", owner, Effect("< int ProgramVariantPass=1; >", true, 0.f, "float4", "Other"));
		reject("IA", owner, Effect("< int ProgramVariantPass=1; >", true, 0.f, "float4", "Main", true));
		reject("Unavailable", owner, Effect("< int ProgramVariantPass=2; >", true));
		// 재초기화 실패 뒤에도 기존 Effect·leaf·입력을 보존하고 같은 draw를 수행해야 한다.
		Compile(directory, "SyntheticLeaf", Effect(Leaf("Missing"), false));

		const auto rollbackPath = (directory / "SyntheticLeaf.hlsl").wstring();

		Require(
			FAILED(routed->Initialize_Prototype(rollbackPath.c_str(), &fixture.element, 1u)),
			"rollback fixture accepted");
		Equal(expected, fixture.Draw(*routed));
		Compile(directory, "SyntheticLeaf", owner);
		++rejected;

		// selector의 범위 양 끝과 간격, default, uint 최대값을 실제 draw로 확인한다.
		uint32_t selectorDraws = 0u;
		const string selectorAnnotation =
			"< int ProgramVariantPass=1; string ShaderLeaf=\"Main\"; string ShaderLeafSelector=\"g_SourceCharacterProgram\"; "
			"string ShaderLeafRanges=\"33-37=Forward033;39-43=Forward038\"; >";

		Compile(directory, "Selector", Effect(selectorAnnotation, false));
		Compile(directory, "Selector_Main", direct);
		Compile(directory, "Selector_Forward033", Effect("< int ProgramVariantPass=1; >", true, 100.f));
		Compile(directory, "Selector_Forward038", Effect("< int ProgramVariantPass=1; >", true, 200.f));

		auto selector = fixture.Load("Selector");

		Require(selector != nullptr, "selector load failed");

		for (uint32_t value : {0u, 32u, 33u, 37u, 38u, 39u, 43u, 44u, UINT32_MAX})
		{
			fixture.Bind(*selector, value);
			Equal(
				expected,
				fixture.Draw(*selector),
				value >= 33u && value <= 37u   ? 100.f
				: value >= 39u && value <= 43u ? 200.f
											   : 0.f);
			++selectorDraws;
		}

		const auto rejectSelector =
			[&](const char* name, const string& annotation, const string& customParent = string())
		{
			Compile(directory, string(name) + "_Forward033", direct);
			Compile(directory, string(name) + "_Forward038", direct);
			reject(name, customParent.empty() ? Effect(annotation, false) : customParent, direct);
		};
		string overlap = selectorAnnotation;
		overlap.replace(overlap.find("39-43"), 5u, "37-43");
		rejectSelector("SelectorOverlap", overlap);
		string overflow = selectorAnnotation;
		overflow.replace(overflow.find("39-43"), 5u, "39-4294967296");
		rejectSelector("SelectorOverflow", overflow);
		string descending = selectorAnnotation;
		descending.replace(descending.find("33-37"), 5u, "37-33");
		rejectSelector("SelectorDescending", descending);
		string malformed = selectorAnnotation;
		malformed.replace(malformed.find("33-37"), 5u, "33:37");
		rejectSelector("SelectorMalformed", malformed);
		string badType = Effect(selectorAnnotation, false);
		const string uintSelector = "uint g_SourceCharacterProgram = 0";
		badType.replace(badType.find(uintSelector), uintSelector.size(), "float g_SourceCharacterProgram = 0");

		// child ABI도 float로 맞춰서 거절 사유가 selector UINT 계약인지 분리한다.
		string floatChild = direct;
		floatChild.replace(floatChild.find(uintSelector), uintSelector.size(), "float g_SourceCharacterProgram = 0");
		Compile(directory, "SelectorType_Forward033", floatChild);
		Compile(directory, "SelectorType_Forward038", floatChild);
		reject("SelectorType", badType, floatChild);

		const auto rangeAnnotation = [](const string& ranges, int policy = 1)
		{
			return "< int ProgramVariantPass=" + to_string(policy) +
				   "; string ShaderLeaf=\"Main\"; string ShaderLeafSelector=\"g_SourceCharacterProgram\"; string ShaderLeafRanges=\"" +
				   ranges + "\"; >";
		};
		string sixtyFour;

		for (uint32_t value = 0u; value < 64u; ++value)
		{
			if (value)
			{
				sixtyFour += ';';
			}

			sixtyFour += to_string(value) + "-" + to_string(value) + "=Forward033";
		}

		Compile(directory, "Selector64", Effect(rangeAnnotation(sixtyFour), false));
		Compile(directory, "Selector64_Main", direct);
		Compile(directory, "Selector64_Forward033", Effect("< int ProgramVariantPass=1; >", true, 100.f));

		auto sixtyFourShader = fixture.Load("Selector64");

		Require(sixtyFourShader != nullptr, "64 ranges rejected");
		fixture.Bind(*sixtyFourShader, 63u);
		Equal(expected, fixture.Draw(*sixtyFourShader), 100.f);
		++selectorDraws;
		fixture.Bind(*sixtyFourShader, 64u);
		Equal(expected, fixture.Draw(*sixtyFourShader));
		++selectorDraws;
		rejectSelector("Selector65", rangeAnnotation(sixtyFour + ";64-64=Forward033"));
		rejectSelector("SelectorEmpty", rangeAnnotation(""));
		Compile(directory, "SelectorMax", Effect(rangeAnnotation("4294967295-4294967295=Forward033"), false));
		Compile(directory, "SelectorMax_Main", direct);
		Compile(directory, "SelectorMax_Forward033", Effect("< int ProgramVariantPass=1; >", true, 100.f));

		auto maxShader = fixture.Load("SelectorMax");

		Require(maxShader != nullptr, "UINT32_MAX endpoint rejected");
		fixture.Bind(*maxShader, UINT32_MAX);
		Equal(expected, fixture.Draw(*maxShader), 100.f);
		++selectorDraws;

		// 기존 28개 SourceGroup이 selector보다 먼저 선택되는 실제 owner 이름을 사용한다.
		// 모든 fixture는 이 EXE의 out 디렉터리에만 있고 제품 owner 파일과 별개다.
		Compile(
			directory,
			"Shader_VtxMeshBinary",
			Effect(rangeAnnotation("33-37=Forward033;84-84=Forward033", 0), false));
		Compile(directory, "Shader_VtxMeshBinary_Main", direct);
		Compile(directory, "Shader_VtxMeshBinary_Forward033", Effect("< int ProgramVariantPass=1; >", true, 100.f));
		Compile(directory, "SyntheticSourceGroup", Effect("< int ProgramVariantPass=0; >", true, 500.f));

		for (const auto& range : SourceCharacterProgramGroups)
		{
			char name[100]{};
			std::snprintf(name, sizeof(name), "Shader_VtxMeshBinary_SourceGroup%03u.cso", range.first);
			fs::copy_file(
				directory / "SyntheticSourceGroup.cso",
				directory / name,
				fs::copy_options::overwrite_existing);
		}

		auto sourceOwner = fixture.Load("Shader_VtxMeshBinary");

		Require(sourceOwner != nullptr, "source owner fixture failed");
		fixture.Bind(*sourceOwner, 84u);
		Equal(expected, fixture.Draw(*sourceOwner), 500.f);
		++selectorDraws;
		fixture.Bind(*sourceOwner, 33u);
		Equal(expected, fixture.Draw(*sourceOwner), 100.f);
		++selectorDraws;
		fixture.Bind(*sourceOwner, 0u);
		Equal(expected, fixture.Draw(*sourceOwner));
		++selectorDraws;

		fixture.Bind(*baseline);
		fixture.Bind(*routed);

		const double directBegin = Measure(
			1000u,
			[&](uint32_t)
			{
				Require(SUCCEEDED(baseline->Begin(0u)), "direct timing Begin");
			});
		const double leafBegin = Measure(
			1000u,
			[&](uint32_t)
			{
				Require(SUCCEEDED(routed->Begin(0u)), "leaf timing Begin");
			});
		const auto changed = [&](CShader& shader, uint32_t iteration)
		{
			fixture.raw.x = float(iteration % 17u);
			fixture.matrix.m[0][1] = float(iteration % 19u);
			fixture.bones[511].m[0][2] = float(iteration % 23u);
			fixture.Bind(shader);
			Require(SUCCEEDED(shader.Begin(0u)), "changed timing Begin");
		};
		const double directChanged = Measure(
			1000u,
			[&](uint32_t i)
			{
				changed(*baseline, i);
			});
		const double leafChanged = Measure(
			1000u,
			[&](uint32_t i)
			{
				changed(*routed, i);
			});
		const double directLoad = Measure(
			16u,
			[&](uint32_t)
			{
				Require(fixture.Load("SyntheticDirect") != nullptr, "direct load timing");
			});
		const double leafLoad = Measure(
			16u,
			[&](uint32_t)
			{
				Require(fixture.Load("SyntheticLeaf") != nullptr, "leaf load timing");
			});
		const uint64_t memoryBefore = PrivateBytes();
		vector<unique_ptr<CShader>> retained;

		for (uint32_t i = 0; i < 32u; ++i)
		{
			retained.push_back(fixture.Load("SyntheticDirect"));
		}

		const uint64_t memoryDirect = PrivateBytes();
		retained.clear();

		const uint64_t memoryAfterDirectRelease = PrivateBytes();

		for (uint32_t i = 0; i < 32u; ++i)
		{
			retained.push_back(fixture.Load("SyntheticLeaf"));
		}

		const uint64_t memoryLeaf = PrivateBytes();

		// 측정 규모를 함께 기록한다. 제품의 여러 leaf가 보관하는 copy buffer나 VRAM의 추정치가 아니다.
		constexpr uint64_t callerNumericSetterBytes =
			sizeof(float4_t) + sizeof(float4x4_t) + 512u * sizeof(float4x4_t) + 3u * sizeof(uint32_t);

		std::printf(
			"{\"shaderLeafRuntime\":{\"passed\":true,\"rejectedFixtures\":%u,\"selectorDraws\":%u,"
			"\"benchmarkOwnerEffectCount\":1,\"benchmarkLeafCount\":1,\"callerNumericSetterBytesPerBind\":%llu,\"callerSrvCountPerBind\":3,\"boneMatrixCount\":512,"
			"\"directBeginUs\":%.6f,\"leafBeginUs\":%.6f,\"directChangedSettersBeginUs\":%.6f,\"leafChangedSettersBeginUs\":%.6f,"
			"\"directWarmLoadMs\":%.6f,\"leafWarmLoadMs\":%.6f,\"directCsoBytes\":%llu,\"ownerLeafCsoBytes\":%llu,"
			"\"processPrivateBytesBefore\":%llu,\"processPrivateBytesDirect32\":%llu,\"processPrivateBytesAfterDirectRelease\":%llu,\"processPrivateBytesLeaf32\":%llu,"
			"\"limits\":\"Synthetic WARP one-pixel numeric readback and CPU wall-time; load cache warm; private bytes are ordered process observations, not per-effect VRAM or scene FPS. No Client or UI.\"}}\n",
			rejected,
			selectorDraws,
			static_cast<unsigned long long>(callerNumericSetterBytes),
			directBegin,
			leafBegin,
			directChanged,
			leafChanged,
			directLoad / 1000.,
			leafLoad / 1000.,
			static_cast<unsigned long long>(fs::file_size(directory / "SyntheticDirect.cso")),
			static_cast<unsigned long long>(
				fs::file_size(directory / "SyntheticLeaf.cso") + fs::file_size(directory / "SyntheticLeaf_Main.cso")),
			static_cast<unsigned long long>(memoryBefore),
			static_cast<unsigned long long>(memoryDirect),
			static_cast<unsigned long long>(memoryAfterDirectRelease),
			static_cast<unsigned long long>(memoryLeaf));
		return 0;
	}
	catch (const exception& error)
	{
		std::fprintf(stderr, "FAIL: %s\n", error.what());
		return 1;
	}
}
