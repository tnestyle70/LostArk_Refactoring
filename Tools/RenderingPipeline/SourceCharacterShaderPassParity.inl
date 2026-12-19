// 저장된 baseline/candidate FX만 읽는 WARP 검사다. Client 실행이나 GPU 시간 측정은 하지 않는다.
// CShader 변수 복사/Clone은 기존 All probe가 맡고, 여기서는 실제 pass의 컴파일 결과를 비교한다.
#include "Fx11/d3dx11effect.h"
#include "../Build/Tool_Defines.h"
#include <d3dcompiler.h>

NS_BEGIN(PassParity)
// 검사별 성공·실패를 누적해 하네스 종료 시 전체 결과를 판정하는 데 쓴다.
struct Counters
{
	uint32_t effects = 0, passes = 0, routed = 0, groupPasses = 0, unavailable = 0;
	uint32_t stageComparisons = 0, rawDifferences = 0, specialized = 0, dynamicStructural = 0, removedGroupFallback = 0;
};

// 호출 위치 · Load, PassCount. 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Check(bool condition, const string& where, const char* reason)
{
	if (!condition)
	{
		throw runtime_error(where + ": " + reason);
	}
}

// 호출 위치 · Run. 검사 조건 중 stream.good()가 참인지 확인해 이 경로의 회귀를 검출한다.
static ComPtr<ID3DX11Effect> Load(ID3D11Device* device, const filesystem::path& path)
{
	ifstream stream(path, ios::binary | ios::ate);
	Check(stream.good(), path.filename().string(), "FX file missing");
	const auto length = stream.tellg();
	Check(length > 0 && length <= 256 * 1024 * 1024, path.filename().string(), "invalid FX file length");
	vector<char> bytes(static_cast<size_t>(length));
	stream.seekg(0);
	stream.read(bytes.data(), static_cast<streamsize>(bytes.size()));
	Check(stream.good(), path.filename().string(), "FX file read failed");
	ComPtr<ID3DX11Effect> effect;
	Check(
		SUCCEEDED(D3DX11CreateEffectFromMemory(bytes.data(), bytes.size(), 0, device, &effect)),
		path.filename().string(),
		"FX11 creation failed");
	return effect;
}

// 호출 위치 · Run. 검사 조건 중 technique && technique->IsValid() && SUCCEEDED(technique->GetDesc(&desc))가 참인지 확인해 이 경로의 회귀를 검출한다.
static uint32_t PassCount(ID3DX11Effect* effect, const string& where)
{
	auto* technique = effect->GetTechniqueByIndex(0);
	D3DX11_TECHNIQUE_DESC desc{};
	Check(technique && technique->IsValid() && SUCCEEDED(technique->GetDesc(&desc)), where, "technique invalid");
	Check(desc.Passes > 0 && desc.Passes <= 1024, where, "pass count invalid");
	return desc.Passes;
}

// 호출 위치 · Run. 호출자에게 돌려주는 결과는 effect->GetTechniqueByIndex(0)->GetPassByIndex(index)이다.
static ID3DX11EffectPass* Pass(ID3DX11Effect* effect, uint32_t index)
{
	return effect->GetTechniqueByIndex(0)->GetPassByIndex(index);
}

// 호출 위치 · Run.
static int Policy(ID3DX11EffectPass* pass, const string& where)
{
	auto* annotation = pass->GetAnnotationByName("ProgramVariantPass");
	// 판단 1. 패스에 정책 주석이 없으면 기본 정책 번호 0으로 처리한다. 주석이 없는 과거 패스도 같은 비교 경로에 들어올 수 있다.
	if (!annotation || !annotation->IsValid())
	{
		return 0;
	}
	D3DX11_EFFECT_TYPE_DESC type{};
	int result = -1;
	Check(
		SUCCEEDED(annotation->GetType()->GetDesc(&type)) && type.Class == D3D_SVC_SCALAR && type.Type == D3D_SVT_INT &&
			!type.Elements && type.Rows == 1 && type.Columns == 1 &&
			SUCCEEDED(annotation->AsScalar()->GetInt(&result)) && result >= 0 && result <= 2,
		where,
		"invalid ProgramVariantPass");
	return result;
}

// 호출 위치 · Leaf, SelectorLeaves.
static string Annotation(ID3DX11EffectPass* pass, const char* name, const string& where)
{
	auto* annotation = pass->GetAnnotationByName(name);
	// 판단 1. 요청한 주석이 패스에 없으면 빈 문자열을 반환해 선택적인 leaf나 selector 정보의 부재를 표시한다.
	if (!annotation || !annotation->IsValid())
	{
		return {};
	}
	D3DX11_EFFECT_TYPE_DESC type{};
	const char* value = nullptr;
	Check(
		SUCCEEDED(annotation->GetType()->GetDesc(&type)) && type.Type == D3D_SVT_STRING && !type.Elements &&
			SUCCEEDED(annotation->AsString()->GetString(&value)) && value && value[0],
		where,
		"invalid string annotation");
	return value;
}

// 호출 위치 · Leaf, SelectorLeaves. 검사 조건 중 !suffix.empty() && suffix.size() <= 64 && _strnicmp(suffix.c_str(), "SourceGroup", 11) != 0가 참인지 확인해 이 경로의 회귀를 검출한다.
static void SafeSuffix(const string& suffix, const string& where)
{
	Check(
		!suffix.empty() && suffix.size() <= 64 && _strnicmp(suffix.c_str(), "SourceGroup", 11) != 0,
		where,
		"unsafe ShaderLeaf suffix");
	// 판단 1. 접미사는 파생 셰이더 이름의 일부가 된다. 영문·숫자·밑줄만 허용해 참조 이름에서 구분자나 경로가 생기지 않게 한다.
	for (const char c : suffix)
	{
		Check(
			(c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_',
			where,
			"unsafe ShaderLeaf character");
	}
}

// 호출 위치 · SelectorLeaves, Run. 호출자에게 돌려주는 결과는 suffix이다.
static string Leaf(ID3DX11EffectPass* pass, const string& where)
{
	const auto suffix = Annotation(pass, "ShaderLeaf", where);
	// 판단 1. 기본 leaf는 접미사가 없다. 이름이 붙은 파생본만 접미사 문법을 확인한 뒤 실제 바이트코드 이름을 만든다.
	if (!suffix.empty())
	{
		SafeSuffix(suffix, where);
	}
	return suffix;
}

// 숫자 draw 동등성은 별도 검증이다. 여기서는 모든 selector branch의 저장된 reference를 빠짐없이 비교한다.
// 호출 위치 · Run. 검사 조건 중 selector.empty() == ranges.empty()가 참인지 확인해 이 경로의 회귀를 검출한다.
static vector<string> SelectorLeaves(ID3DX11Effect* owner, ID3DX11EffectPass* pass, const string& where)
{
	const auto selector = Annotation(pass, "ShaderLeafSelector", where);
	const auto ranges = Annotation(pass, "ShaderLeafRanges", where);
	Check(selector.empty() == ranges.empty(), where, "selector/ranges must be paired");
	// 판단 1. selector가 없는 패스에는 펼쳐 확인할 분기 참조가 없다. 선언된 selector만 범위별 leaf 목록으로 해석한다.
	if (selector.empty())
	{
		return {};
	}
	Check(!Leaf(pass, where).empty(), where, "selector needs default leaf");
	Check(selector.size() <= 128 && !(selector[0] >= '0' && selector[0] <= '9'), where, "invalid selector name");
	for (const char c : selector)
	{
		Check(
			(c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_',
			where,
			"invalid selector name");
	}
	auto* variable = owner->GetVariableByName(selector.c_str());
	D3DX11_EFFECT_TYPE_DESC type{};
	Check(
		variable && variable->IsValid() && SUCCEEDED(variable->GetType()->GetDesc(&type)) &&
			type.Class == D3D_SVC_SCALAR && type.Type == D3D_SVT_UINT && !type.Elements && type.Rows == 1 &&
			type.Columns == 1 && type.UnpackedSize == 4,
		where,
		"selector must be scalar uint");
	size_t cursor = 0;
	const auto number = [&]() -> uint32_t
	{
		Check(cursor < ranges.size() && ranges[cursor] >= '0' && ranges[cursor] <= '9', where, "invalid range number");
		uint32_t value = 0;
		while (cursor < ranges.size() && ranges[cursor] >= '0' && ranges[cursor] <= '9')
		{
			const auto digit = static_cast<uint32_t>(ranges[cursor++] - '0');
			Check(value <= (UINT32_MAX - digit) / 10, where, "range uint overflow");
			value = value * 10 + digit;
		}
		return value;
	};
	vector<string> result;
	uint32_t previous = 0;
	while (cursor < ranges.size())
	{
		Check(result.size() < 64, where, "too many selector ranges");
		const auto first = number();
		Check(cursor < ranges.size() && ranges[cursor++] == '-', where, "range needs dash");
		const auto last = number();
		Check(
			first <= last && (result.empty() || first > previous) && cursor < ranges.size() && ranges[cursor++] == '=',
			where,
			"range order/overlap invalid");
		previous = last;
		const auto end = ranges.find(';', cursor);
		const auto suffix = ranges.substr(cursor, end == string::npos ? end : end - cursor);
		SafeSuffix(suffix, where);
		result.push_back(suffix);
		if (end == string::npos)
		{
			break;
		}
		cursor = end + 1;
		Check(cursor < ranges.size(), where, "trailing range separator");
	}
	return result;
}

// 호출 위치 · Compare, Run. 검사 조건 중 SUCCEEDED(a->GetDesc(&x)) && SUCCEEDED(b->GetDesc(&y))가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Identity(ID3DX11EffectPass* a, ID3DX11EffectPass* b, const string& where)
{
	D3DX11_PASS_DESC x{}, y{};
	Check(SUCCEEDED(a->GetDesc(&x)) && SUCCEEDED(b->GetDesc(&y)), where, "pass descriptor unavailable");
	Check(x.Name && y.Name && std::strcmp(x.Name, y.Name) == 0, where, "pass name/index changed");
	Check(
		x.IAInputSignatureSize && x.IAInputSignatureSize == y.IAInputSignatureSize && x.pIAInputSignature &&
			y.pIAInputSignature && std::memcmp(x.pIAInputSignature, y.pIAInputSignature, x.IAInputSignatureSize) == 0,
		where,
		"IA signature changed");
}

// debug/path/private metadata만 제거한다. 리소스 register와 입출력 signature/reflection은 남긴다.
// 실패하면 동등성을 선언하지 않고 해당 pass/stage를 실패로 돌려준다.
// 호출 위치 · Shader. 호출자에게 돌려주는 결과는 result이다.
static ComPtr<ID3DBlob> Normalize(const D3DX11_EFFECT_SHADER_DESC& desc, const string& where)
{
	ComPtr<ID3DBlob> result;
	Check(
		desc.pBytecode && desc.BytecodeLength &&
			SUCCEEDED(D3DStripShader(
				desc.pBytecode,
				desc.BytecodeLength,
				D3DCOMPILER_STRIP_DEBUG_INFO | D3DCOMPILER_STRIP_TEST_BLOBS | D3DCOMPILER_STRIP_PRIVATE_DATA,
				&result)),
		where,
		"shader normalization failed");
	return result;
}

// 호출 위치 · Compare, Run. 검사 조건 중 validA == validB가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Shader(
	const D3DX11_PASS_SHADER_DESC& a, const D3DX11_PASS_SHADER_DESC& b, const string& where, Counters& counts)
{
	++counts.stageComparisons;
	const bool validA = a.pShaderVariable && a.pShaderVariable->IsValid();
	const bool validB = b.pShaderVariable && b.pShaderVariable->IsValid();
	Check(validA == validB, where, "shader assignment/inheritance changed");
	// 판단 1. 앞에서 양쪽 셰이더의 유무를 비교했으므로 둘 다 없으면 바이트코드를 대조할 대상도 없다. 있는 단계에서만 이후 속성을 비교한다.
	if (!validA)
	{
		return;
	}
	D3DX11_EFFECT_SHADER_DESC x{}, y{};
	Check(
		SUCCEEDED(a.pShaderVariable->GetShaderDesc(a.ShaderIndex, &x)) &&
			SUCCEEDED(b.pShaderVariable->GetShaderDesc(b.ShaderIndex, &y)),
		where,
		"shader descriptor failed");
	Check((x.BytecodeLength == 0) == (y.BytecodeLength == 0), where, "NULL shader changed");
	if (!x.BytecodeLength)
	{
		return;
	}
	if (x.BytecodeLength != y.BytecodeLength || std::memcmp(x.pBytecode, y.pBytecode, x.BytecodeLength) != 0)
	{
		++counts.rawDifferences;
	}
	auto nx = Normalize(x, where);
	auto ny = Normalize(y, where);
	Check(
		nx->GetBufferSize() == ny->GetBufferSize() &&
			std::memcmp(nx->GetBufferPointer(), ny->GetBufferPointer(), nx->GetBufferSize()) == 0,
		where,
		"normalized DXBC differs (no semantic equivalence claimed)");
	Check(x.RasterizedStream == y.RasterizedStream, where, "GS rasterized stream changed");
	for (size_t i = 0; i < D3D11_SO_STREAM_COUNT; ++i)
	{
		Check(
			(x.SODecls[i] == nullptr) == (y.SODecls[i] == nullptr) &&
				(!x.SODecls[i] || std::strcmp(x.SODecls[i], y.SODecls[i]) == 0),
			where,
			"GS stream output changed");
	}
}

// 검사 코드의 AppliedState에서 같은 값으로 묶이는 blend, depth, raster를 이 형식으로 전달한다.
struct State
{
	ComPtr<ID3D11BlendState> blend;
	ComPtr<ID3D11DepthStencilState> depth;
	ComPtr<ID3D11RasterizerState> raster;
	FLOAT factors[4]{};
	UINT sample = 0, stencil = 0;
};

// 호출 위치 · States. 검사 조건 중 SUCCEEDED(pass->Apply(0, context))가 참인지 확인해 이 경로의 회귀를 검출한다.
static State AppliedState(ID3D11DeviceContext* context, ID3DX11EffectPass* pass, const string& where)
{
	// 초기값을 같게 만들고 Apply 결과를 읽는다. 상속 여부는 아래 state mask로 별도 검사한다.
	context->ClearState();
	Check(SUCCEEDED(pass->Apply(0, context)), where, "pass Apply failed");
	State state;
	context->OMGetBlendState(&state.blend, state.factors, &state.sample);
	context->OMGetDepthStencilState(&state.depth, &state.stencil);
	context->RSGetState(&state.raster);
	return state;
}

// 호출 위치 · States.
static bool StencilFace(const D3D11_DEPTH_STENCILOP_DESC& a, const D3D11_DEPTH_STENCILOP_DESC& b)
{
	return a.StencilFailOp == b.StencilFailOp && a.StencilDepthFailOp == b.StencilDepthFailOp &&
		   a.StencilPassOp == b.StencilPassOp && a.StencilFunc == b.StencilFunc;
}

// 호출 위치 · Compare, Run. 검사 조건 중 SUCCEEDED(a->ComputeStateBlockMask(&ma)) && SUCCEEDED(b->ComputeStateBlockMask(&mb))가 참인지 확인해 이 경로의 회귀를 검출한다.
static void States(ID3D11DeviceContext* context, ID3DX11EffectPass* a, ID3DX11EffectPass* b, const string& where)
{
	D3DX11_STATE_BLOCK_MASK ma{}, mb{};
	Check(
		SUCCEEDED(a->ComputeStateBlockMask(&ma)) && SUCCEEDED(b->ComputeStateBlockMask(&mb)),
		where,
		"state mask failed");
	Check(
		ma.OMBlendState == mb.OMBlendState && ma.OMDepthStencilState == mb.OMDepthStencilState &&
			ma.RSRasterizerState == mb.RSRasterizerState && ma.VS == mb.VS && ma.PS == mb.PS && ma.GS == mb.GS &&
			ma.HS == mb.HS && ma.DS == mb.DS && ma.CS == mb.CS,
		where,
		"state assignment/inheritance mask changed");
	const auto x = AppliedState(context, a, where);
	const auto y = AppliedState(context, b, where);
	Check(
		bool(x.blend) == bool(y.blend) && bool(x.depth) == bool(y.depth) && bool(x.raster) == bool(y.raster),
		where,
		"NULL/default state changed");
	Check(
		x.sample == y.sample && x.stencil == y.stencil && std::memcmp(x.factors, y.factors, sizeof(x.factors)) == 0,
		where,
		"blend factor/sample/stencil changed");
	if (x.blend)
	{
		D3D11_BLEND_DESC p{}, q{};
		x.blend->GetDesc(&p);
		y.blend->GetDesc(&q);
		Check(
			p.AlphaToCoverageEnable == q.AlphaToCoverageEnable && p.IndependentBlendEnable == q.IndependentBlendEnable,
			where,
			"blend header changed");
		// 판단 1. 블렌드 상태는 여러 렌더 대상마다 다를 수 있다. 각 슬롯의 인자와 쓰기 마스크를 비교해야 패스 교체 뒤의 픽셀 동등성을 확인할 수 있다.
		for (size_t i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i)
		{
			const auto& r = p.RenderTarget[i];
			const auto& s = q.RenderTarget[i];
			Check(
				r.BlendEnable == s.BlendEnable && r.SrcBlend == s.SrcBlend && r.DestBlend == s.DestBlend &&
					r.BlendOp == s.BlendOp && r.SrcBlendAlpha == s.SrcBlendAlpha &&
					r.DestBlendAlpha == s.DestBlendAlpha && r.BlendOpAlpha == s.BlendOpAlpha &&
					r.RenderTargetWriteMask == s.RenderTargetWriteMask,
				where,
				"render target blend changed");
		}
	}
	if (x.depth)
	{
		D3D11_DEPTH_STENCIL_DESC p{}, q{};
		x.depth->GetDesc(&p);
		y.depth->GetDesc(&q);
		Check(
			p.DepthEnable == q.DepthEnable && p.DepthWriteMask == q.DepthWriteMask && p.DepthFunc == q.DepthFunc &&
				p.StencilEnable == q.StencilEnable && p.StencilReadMask == q.StencilReadMask &&
				p.StencilWriteMask == q.StencilWriteMask && StencilFace(p.FrontFace, q.FrontFace) &&
				StencilFace(p.BackFace, q.BackFace),
			where,
			"depth/stencil state changed");
	}
	if (x.raster)
	{
		D3D11_RASTERIZER_DESC p{}, q{};
		x.raster->GetDesc(&p);
		y.raster->GetDesc(&q);
		Check(
			p.FillMode == q.FillMode && p.CullMode == q.CullMode &&
				p.FrontCounterClockwise == q.FrontCounterClockwise && p.DepthBias == q.DepthBias &&
				p.DepthBiasClamp == q.DepthBiasClamp && p.SlopeScaledDepthBias == q.SlopeScaledDepthBias &&
				p.DepthClipEnable == q.DepthClipEnable && p.ScissorEnable == q.ScissorEnable &&
				p.MultisampleEnable == q.MultisampleEnable && p.AntialiasedLineEnable == q.AntialiasedLineEnable,
			where,
			"rasterizer state changed");
	}
}

// 호출 위치 · Run. 검사 조건 중 SUCCEEDED(a->GetVertexShaderDesc(&x)) && SUCCEEDED(b->GetVertexShaderDesc(&y))가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Compare(
	ID3D11DeviceContext* context, ID3DX11EffectPass* a, ID3DX11EffectPass* b, const string& where, Counters& counts)
{
	Identity(a, b, where);
	D3DX11_PASS_SHADER_DESC x{}, y{};
	Check(
		SUCCEEDED(a->GetVertexShaderDesc(&x)) && SUCCEEDED(b->GetVertexShaderDesc(&y)),
		where,
		"VS pass descriptor failed");
	Shader(x, y, where + "/VS", counts);
	Check(
		SUCCEEDED(a->GetPixelShaderDesc(&x)) && SUCCEEDED(b->GetPixelShaderDesc(&y)),
		where,
		"PS pass descriptor failed");
	Shader(x, y, where + "/PS", counts);
	Check(
		SUCCEEDED(a->GetGeometryShaderDesc(&x)) && SUCCEEDED(b->GetGeometryShaderDesc(&y)),
		where,
		"GS pass descriptor failed");
	Shader(x, y, where + "/GS", counts);
	// 판단 1. 현재 세 owner에는 HS/DS/CS가 없다. 이후 추가되면 비교 누락으로 통과시키지 않는다.
	for (auto* pass : {a, b})
	{
		D3DX11_STATE_BLOCK_MASK mask{};
		Check(SUCCEEDED(pass->ComputeStateBlockMask(&mask)), where, "stage mask failed");
		Check(!mask.HS && !mask.DS && !mask.CS, where, "HS/DS/CS requires explicit parity support");
	}
	States(context, a, b, where);
	++counts.passes;
}

// 호출 위치 · SourceCharacterShaderVariantProbe.cpp의 wmain. 검사 조건 중 PassCount(owner.Get(), ownerName) == passCount가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Run(
	ID3D11Device* device,
	ID3D11DeviceContext* context,
	const filesystem::path& baseline,
	const filesystem::path& candidate,
	const filesystem::path& specializedBaseline = {})
{
	Counters counts;
	for (const auto* stem : {"Shader_VtxAnimMeshBinary", "Shader_VtxMeshBinary", "Shader_Deferred"})
	{
		const string ownerName = string(stem) + ".cso";
		auto before = Load(device, baseline / ownerName);
		auto owner = Load(device, candidate / ownerName);
		counts.effects += 2;
		const auto passCount = PassCount(before.Get(), ownerName);
		Check(PassCount(owner.Get(), ownerName) == passCount, ownerName, "owner pass count changed");
		map<string, ComPtr<ID3DX11Effect>> leaves, references;
		const auto leafPass = [&](const string& suffix, uint32_t index, const string& where)
		{
			auto found = leaves.find(suffix);
			// 판단 1. 같은 셰이더 조각이 아직 로드되지 않았을 때만 후보 CSO를 읽어 패스를 검사한다. 여러 조합에서 재사용하는 조각을 새 로드로 중복 집계하지 않는다.
			if (found == leaves.end())
			{
				auto leaf = Load(device, candidate / (string(stem) + "_" + suffix + ".cso"));
				++counts.effects;
				Check(PassCount(leaf.Get(), where) == passCount, where, "leaf pass count changed");
				for (uint32_t p = 0; p < passCount; ++p)
				{
					auto* child = Pass(leaf.Get(), p);
					Identity(Pass(owner.Get(), p), child, where + "/leaf/" + to_string(p));
					Check(
						Leaf(child, where).empty() && Annotation(child, "ShaderLeafSelector", where).empty() &&
							Annotation(child, "ShaderLeafRanges", where).empty(),
						where,
						"nested leaf rejected");
				}
				found = leaves.emplace(suffix, std::move(leaf)).first;
			}
			auto* selected = Pass(found->second.Get(), index);
			Check(Policy(selected, where) != 2, where, "selected leaf pass unavailable");
			return selected;
		};
		const auto compareSpecialized = [&](const string& suffix, uint32_t index, const string& where)
		{
			Check(
				!specializedBaseline.empty(),
				where,
				"specialized leaf requires explicit original-source reference directory");
			auto* selected = leafPass(suffix, index, where);
			auto found = references.find(suffix);
			if (found == references.end())
			{
				auto reference = Load(device, specializedBaseline / (string(stem) + "_" + suffix + ".cso"));
				++counts.effects;
				Check(PassCount(reference.Get(), where) == passCount, where, "reference pass count changed");
				found = references.emplace(suffix, std::move(reference)).first;
			}
			Compare(
				context,
				Pass(found->second.Get(), index),
				selected,
				where + "/same-ID-reference/" + suffix,
				counts);
			++counts.specialized;
			auto* dynamic = Pass(before.Get(), index);
			Identity(dynamic, selected, where);
			D3DX11_PASS_SHADER_DESC x{}, y{};
			Check(
				SUCCEEDED(dynamic->GetVertexShaderDesc(&x)) && SUCCEEDED(selected->GetVertexShaderDesc(&y)),
				where,
				"VS descriptor failed");
			Shader(x, y, where + "/dynamic/VS", counts);
			Check(
				SUCCEEDED(dynamic->GetGeometryShaderDesc(&x)) && SUCCEEDED(selected->GetGeometryShaderDesc(&y)),
				where,
				"GS descriptor failed");
			Shader(x, y, where + "/dynamic/GS", counts);
			States(context, dynamic, selected, where + "/dynamic");
			++counts.dynamicStructural;
		};
		for (uint32_t index = 0; index < passCount; ++index)
		{
			const string where = ownerName + "/" + to_string(index);
			auto* original = Pass(before.Get(), index);
			auto* selected = Pass(owner.Get(), index);
			Identity(original, selected, where + "/owner");
			Check(Policy(selected, where) != 2, where, "owner pass unexpectedly unavailable");
			const auto suffix = Leaf(selected, where);
			const auto alternatives = SelectorLeaves(owner.Get(), selected, where);
			if (!alternatives.empty())
			{
				compareSpecialized(suffix, index, where);
				for (const auto& alternative : alternatives)
				{
					compareSpecialized(alternative, index, where);
				}
				++counts.routed;
			}
			else
			{
				if (!suffix.empty())
				{
					selected = leafPass(suffix, index, where);
					++counts.routed;
				}
				Compare(context, original, selected, where, counts);
			}
		}
		uint32_t groupCount = 0;
		const string prefix = string(stem) + "_SourceGroup";
		for (const auto& file : filesystem::directory_iterator(baseline))
		{
			const auto name = file.path().filename().string();
			if (name.rfind(prefix, 0) != 0 || file.path().extension() != ".cso")
			{
				continue;
			}
			++groupCount;
			auto a = Load(device, file.path());
			auto b = Load(device, candidate / name);
			counts.effects += 2;
			Check(
				PassCount(a.Get(), name) == passCount && PassCount(b.Get(), name) == passCount,
				name,
				"group pass count changed");
			for (uint32_t index = 0; index < passCount; ++index)
			{
				const string where = name + "/" + to_string(index);
				auto* x = Pass(a.Get(), index);
				auto* y = Pass(b.Get(), index);
				Identity(x, y, where);
				Check(
					Leaf(y, where).empty() && Annotation(y, "ShaderLeafSelector", where).empty() &&
						Annotation(y, "ShaderLeafRanges", where).empty(),
					where,
					"group contains nested leaf");
				if (Policy(y, where) == 2)
				{
					Check(Policy(Pass(owner.Get(), index), where) == 1, where, "group unavailable without BASE owner");
					D3DX11_PASS_SHADER_DESC ps{};
					D3DX11_EFFECT_SHADER_DESC desc{};
					Check(
						SUCCEEDED(y->GetPixelShaderDesc(&ps)) && ps.pShaderVariable && ps.pShaderVariable->IsValid() &&
							SUCCEEDED(ps.pShaderVariable->GetShaderDesc(ps.ShaderIndex, &desc)) && !desc.BytecodeLength,
						where,
						"unavailable group must explicitly bind NULL PS");
					// 판단 2. 새로 제거한 group body가 원래 owner와 정말 같았는지도 확인한다.
					// program 의존 PS를 BASE로 잘못 바꿔도 default owner 비교만 통과하는 빈틈을 막는다.
					if (Policy(x, where) != 2)
					{
						Compare(
							context,
							x,
							Pass(before.Get(), index),
							where + "/removed-group-original-fallback",
							counts);
						++counts.removedGroupFallback;
					}
					++counts.unavailable;
					continue;
				}
				Check(Policy(x, where) == Policy(y, where), where, "unexpected group policy change");
				Compare(context, x, y, where, counts);
				++counts.groupPasses;
			}
		}
		Check(groupCount == 28, ownerName, "baseline must contain exactly 28 SourceGroup files");
	}
	context->ClearState();
	std::printf(
		"{\"passParity\":true,\"effectsLoaded\":%u,\"passesCompared\":%u,\"routedOwnerPasses\":%u,"
		"\"activeGroupPasses\":%u,\"unavailableGroupPassesExcluded\":%u,\"stageComparisons\":%u,"
		"\"removedGroupOriginalFallbackProofs\":%u,\"specializedReferencePasses\":%u,\"dynamicStructureOnlyPasses\":%u,\"dynamicSpecializedPSNumericEquivalenceTested\":false,"
		"\"rawBytecodeDifferences\":%u,\"normalizedBytecodeEqual\":true,\"omDepthRasterStateEqual\":true,\"windowsCreated\":0}\n",
		counts.effects,
		counts.passes,
		counts.routed,
		counts.groupPasses,
		counts.unavailable,
		counts.stageComparisons,
		counts.removedGroupFallback,
		counts.specialized,
		counts.dynamicStructural,
		counts.rawDifferences);
}
NS_END
