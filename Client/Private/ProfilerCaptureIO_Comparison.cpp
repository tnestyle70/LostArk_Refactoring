#include "ProfilerCaptureIO_Internal.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include <locale>

// 측정 창과 지원 여부를 함께 보존해 누락된 CPU·GPU 값을 0으로 집계하지 않는다.

NS_BEGIN(Client::ProfilerCaptureComparison)
using Client::FProfilerComparisonCapture;
using Client::FProfilerComparisonFrame;
using Client::FProfilerComparisonValue;
using Client::DATA_JSON_VALUE;

// 대표 호출 위치 · CProfilerCaptureIO::Build_Comparison
// 비교 프레임의 측정 키를 찾아 값을 기록하고 처음 보는 키는 비교용 항목을 생성한다.
void ComparisonAdd(FProfilerComparisonFrame& frame, const string& key, double value, bool valid = true)
{
	auto [it, inserted] = frame.Values.try_emplace(key, FProfilerComparisonValue{0.0, valid});
	it->second.Available = it->second.Available && valid && std::isfinite(value) && value >= 0.0;

	if (it->second.Available)
	{
		it->second.Value += value;
	}
}

// Sort by each thread's interval, not NameId or completion order. Only direct
// child intervals subtract from a parent; workers never subtract from main.
// 대표 호출 위치 · CProfilerCaptureIO::Build_Comparison
// CPU 계측 틱과 주파수로 구간별 실행 시간을 구성한다. 주파수가 없으면 CPU 구간·자체 시간의 관측 상태를 무효로 표시한다.
void ComparisonCpu(
	FProfilerComparisonFrame& target,
	const vector<Engine::FProfilerScopeSample>& scopes,
	const vector<string>& names,
	uint32_t mainThread,
	uint64_t frequency,
	uint64_t frameBegin,
	uint64_t frameEnd)
{
	if (!frequency)
	{
		target.CpuScopesKnown = target.CpuSelfKnown = false;
		return;
	}

	// Missing legacy bounds and cross-frame completion cannot prove that all
	// children are present in this frame. Inclusive observations remain valid.
	if (frameBegin == 0 || frameEnd < frameBegin)
	{
		target.CpuSelfKnown = false;
	}

	map<uint32_t, vector<const Engine::FProfilerScopeSample*>> threads;

	for (const auto& scope : scopes)
	{
		threads[scope.ThreadId].push_back(&scope);
	}

	for (auto& [thread, samples] : threads)
	{
		std::stable_sort(
			samples.begin(),
			samples.end(),
			[](const auto* a, const auto* b)
			{
				if (a->BeginTick != b->BeginTick)
				{
					return a->BeginTick < b->BeginTick;
				}

				if (a->EndTick != b->EndTick)
				{
					return a->EndTick > b->EndTick;
				}

				return a->Depth < b->Depth;
			});
		vector<size_t> stack;
		vector<double> self(samples.size());

		for (size_t i = 0; i < samples.size(); ++i)
		{
			const auto& s = *samples[i];

			if (s.BeginTick < frameBegin || s.EndTick > frameEnd)
			{
				target.CpuSelfKnown = false;
			}

			if (s.NameId >= names.size() || s.EndTick < s.BeginTick)
			{
				target.CpuSelfKnown = false;
				continue;
			}

			const double duration = double(s.EndTick - s.BeginTick) * 1000.0 / double(frequency);
			self[i] = duration;

			// 판단 1. stack에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
			while (!stack.empty() && samples[stack.back()]->Depth >= s.Depth)
			{
				// Siblings on one thread cannot overlap. A malformed depth
				// must not turn overlapping child time into a clamped zero self.
				if (s.BeginTick < samples[stack.back()]->EndTick)
				{
					target.CpuSelfKnown = false;
				}

				stack.pop_back();
			}

			// 판단 2. stack에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (!stack.empty())
			{
				const auto& parent = *samples[stack.back()];

				if (s.Depth == parent.Depth + 1 && s.BeginTick >= parent.BeginTick && s.EndTick <= parent.EndTick)
				{
					self[stack.back()] -= duration;
				}
				else
				{
					target.CpuSelfKnown = false;
				}
			}
			// The enclosing scope may legitimately finish in another frame.
			// Keep its inclusive observation, but this tree cannot prove self.
			else if (s.Depth != 0)
			{
				target.CpuSelfKnown = false;
			}

			stack.push_back(i);

			const string role = thread == mainThread ? "cpu.main.total::" : "cpu.worker.total::";

			ComparisonAdd(target, role + names[s.NameId], duration);
		}

		for (size_t i = 0; i < samples.size(); ++i)
		{
			// 판단 3. ->NameId를 names의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (samples[i]->NameId < names.size())
			{
				ComparisonAdd(
					target,
					string(thread == mainThread ? "cpu.main.self::" : "cpu.worker.self::") + names[samples[i]->NameId],
					(std::max)(0.0, self[i]),
					target.CpuSelfKnown);
			}
		}
	}

	if (!target.CpuSelfKnown)
	{
		for (auto& [key, value] : target.Values)
		{
			if (key.starts_with("cpu.") && key.find(".self::") != string::npos)
			{
				value.Available = false;
			}
		}
	}
}

// 비교 표본 배열을 시스템 로캘과 무관한 숫자 표기로 문자열화한다.
// 직접 호출 위치 · CProfilerCaptureIO::Build_Comparison(ProfilerCaptureIO_Comparison.cpp).
template <size_t N> string ComparisonArray(const array<float, N>& values)
{
	ostringstream stream;
	stream.imbue(std::locale::classic());
	stream << std::setprecision(9);

	for (size_t i = 0; i < N; ++i)
	{
		if (i)
		{
			stream << ", ";
		}

		stream << values[i];
	}

	return stream.str();
}

constexpr const char* ComparisonPipelineNames[] = {
	"iaVertices",
	"iaPrimitives",
	"vsInvocations",
	"gsInvocations",
	"gsPrimitives",
	"clipperInvocations",
	"clipperPrimitives",
	"psInvocations",
	"hsInvocations",
	"dsInvocations",
	"csInvocations"};
constexpr const char* ComparisonDrawNames[] = {
	"drawCalls", "instancedDrawCalls", "instances", "indices", "meshDrawCalls", "meshInstances", "meshIndices"};
constexpr const char* ComparisonPassPipelineNames[] = {"psInvocations", "vsInvocations", "iaVertices", "iaPrimitives"};
// 대표 호출 위치 · CProfilerCaptureIO::Build_Comparison
// name의 접두사를 "texture"와 비교해 문자열을 분류한다.
bool ComparisonCounterMeasured(string_view name, const set<string>& textureProduced)
{
	if (name.starts_with("texture"))
	{
		return textureProduced.contains(string(name));
	}

	return name != "indirectDrawCalls" && name != "indirectIndexUpperBound";
}
const set<string> TextureCountersProduced{"textureRequests", "texturePathHits", "textureUniqueSrvs"};

// A malformed optional observation is an error; an absent observation stays absent.
// 대표 호출 위치 · CProfilerCaptureIO::Parse_Comparison
// 입력 JSON 값을 숫자 형식으로 읽는다.
double ComparisonNumber(const DATA_JSON_VALUE& value, double maximum = 9007199254740991.0, bool integer = false)
{
	if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() < 0.0 ||
		value.Get_Number() > maximum || (integer && std::floor(value.Get_Number()) != value.Get_Number()))
	{
		throw runtime_error("Capture contains an invalid or out-of-range number.");
	}

	return value.Get_Number();
}
// 호출 위치 · ProfilerCaptureComparison::ComparisonUInt
// 캡처 비교 JSON에서 필수 필드를 읽기 전용 참조로 반환한다.
const DATA_JSON_VALUE& ComparisonRequired(const DATA_JSON_VALUE& parent, const char* name)
{
	// 판단 1. 없으면 해당 이름을 포함한 오류를 낸다.
	const auto* value = parent.Find(name);

	if (!value)
	{
		throw runtime_error(string("Capture is missing required field: ") + name);
	}

	return *value;
}
// 대표 호출 위치 · CProfilerCaptureIO::Parse_Comparison
// 비교 캡처의 필수 숫자 필드를 확인해 부호 없는 정수로 읽는다.
uint64_t ComparisonUInt(const DATA_JSON_VALUE& parent, const char* name, uint64_t maximum = 9007199254740991ull)
{
	return static_cast<uint64_t>(ComparisonNumber(ComparisonRequired(parent, name), double(maximum), true));
}
// 대표 호출 위치 · CProfilerCaptureIO::Parse_Comparison
// 입력 JSON 값을 진릿값 형식으로 읽는다.
bool ComparisonBool(const DATA_JSON_VALUE& value)
{
	if (!value.Is_Boolean())
	{
		throw runtime_error("Capture contains a non-boolean flag.");
	}

	return value.Get_Boolean();
}
// 대표 호출 위치 · CProfilerCaptureIO::Parse_Comparison
// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다.
string ComparisonString(const DATA_JSON_VALUE& value, size_t limit = 512)
{
	if (!value.Is_String() || value.Get_String().size() > limit || value.Get_String().find('\0') != string::npos)
	{
		throw runtime_error("Capture contains an invalid or oversized string.");
	}

	const auto& text = value.Get_String();

	if (!text.empty() &&
		!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0))
	{
		throw runtime_error("Capture contains invalid UTF-8.");
	}

	return text;
}
// 대표 호출 위치 · CProfilerCaptureIO::Parse_Comparison
// 입력 검사를 통과하지 못하면 runtime_error를 던진다. 해당 분기의 진단 문구는 “Capture object has the wrong type.”다.
void ComparisonObject(const DATA_JSON_VALUE& value)
{
	if (!value.Is_Object())
	{
		throw runtime_error("Capture object has the wrong type.");
	}
}
// 호출 위치 · ProfilerCaptureComparison::ComparisonTextureCapabilities
// 입력 JSON 값을 배열 형식으로 읽는다.
const DATA_JSON_VALUE::ARRAY& ComparisonArrayValue(const DATA_JSON_VALUE& value, size_t limit)
{
	if (!value.Is_Array() || value.Get_Array().size() > limit)
	{
		throw runtime_error("Capture array has the wrong type or exceeds the limit.");
	}

	return value.Get_Array();
}
// 호출 위치 · CProfilerCaptureIO::Parse_Comparison
void ComparisonOptionalMetric(
	const DATA_JSON_VALUE& object,
	const char* field,
	FProfilerComparisonFrame& frame,
	const string& key,
	bool valid = true,
	bool integer = false)
{
	// 판단 1. 선택 지표가 있을 때만 정수 여부에 맞는 상한으로 수치를 검증하고, 지정한 유효 상태·키로 비교 프레임에 등록한다.
	if (const auto* value = object.Find(field))
	{
		ComparisonAdd(frame, key, ComparisonNumber(*value, integer ? 9007199254740991.0 : 3600000.0, integer), valid);
	}
}
// 대표 호출 위치 · CProfilerCaptureIO::Build_Comparison
// 프레임의 메모리 샘플을 비교 가능한 이름별 측정값으로 등록한다.
void ComparisonMemory(FProfilerComparisonFrame& frame)
{
	const auto& m = frame.Memory;
	const auto add = [&](const char* name, uint64_t value, bool valid)
	{
		ComparisonAdd(frame, string("memory::") + name, static_cast<double>(value), m.Sampled && valid);
	};

	add("privateCommitBytes", m.PrivateCommitBytes, m.ProcessValid);
	add("workingSetBytes", m.WorkingSetBytes, m.ProcessValid);
	add("peakWorkingSetBytes", m.PeakWorkingSetBytes, m.ProcessValid);
	add("peakPrivateCommitBytes", m.PeakPrivateCommitBytes, m.ProcessValid);
	add("systemCommitBytes", m.SystemCommitBytes, m.SystemValid);
	add("systemCommitLimitBytes", m.SystemCommitLimitBytes, m.SystemValid);
	add("systemAvailableBytes", m.SystemAvailableBytes, m.SystemValid);
	add("localUsageBytes", m.Local.CurrentUsageBytes, m.Local.Valid);
	add("localBudgetBytes", m.Local.BudgetBytes, m.Local.Valid);
	add("nonLocalUsageBytes", m.NonLocal.CurrentUsageBytes, m.NonLocal.Valid);
	add("nonLocalBudgetBytes", m.NonLocal.BudgetBytes, m.NonLocal.Valid);
}

// 호출 위치 · CProfilerCaptureIO::Parse_Comparison
// source에서 "memory", "frameEndTick" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
void ComparisonReadMemory(const DATA_JSON_VALUE& source, FProfilerComparisonFrame& frame)
{
	const auto* memory = source.Find("memory");

	if (!memory)
	{
		return; // Legacy captures have no OS observation, not zero memory.
	}

	ComparisonObject(*memory);
	auto& m = frame.Memory;
	frame.MemoryKnown = true;
	m.Sampled = ComparisonBool(ComparisonRequired(*memory, "sampled"));
	m.SampleFrameNumber = ComparisonUInt(*memory, "sampleFrameNumber");
	m.SampleTick = ComparisonUInt(*memory, "sampleTick");
	m.AgeMs = ComparisonNumber(ComparisonRequired(*memory, "ageMs"));
	m.ProcessId = static_cast<uint32_t>(ComparisonUInt(*memory, "processId", UINT32_MAX));
	m.ProcessValid = ComparisonBool(ComparisonRequired(*memory, "processValid"));
	m.PrivateCommitBytes = ComparisonUInt(*memory, "privateCommitBytes");
	m.WorkingSetBytes = ComparisonUInt(*memory, "workingSetBytes");
	m.PeakWorkingSetBytes = ComparisonUInt(*memory, "peakWorkingSetBytes");
	m.PeakPrivateCommitBytes = ComparisonUInt(*memory, "peakPrivateCommitBytes");
	m.SystemValid = ComparisonBool(ComparisonRequired(*memory, "systemValid"));
	m.SystemCommitBytes = ComparisonUInt(*memory, "systemCommitBytes");
	m.SystemCommitLimitBytes = ComparisonUInt(*memory, "systemCommitLimitBytes");
	m.SystemAvailableBytes = ComparisonUInt(*memory, "systemAvailableBytes");
	m.AdapterIdentityValid = ComparisonBool(ComparisonRequired(*memory, "adapterIdentityValid"));
	m.AdapterLuidLow = static_cast<uint32_t>(ComparisonUInt(*memory, "adapterLuidLow", UINT32_MAX));

	const auto& high = ComparisonRequired(*memory, "adapterLuidHigh");

	// 판단 1. 뒤의 JSON 접근은 숫자 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!high.Is_Number() || !std::isfinite(high.Get_Number()) || std::floor(high.Get_Number()) != high.Get_Number() ||
		high.Get_Number() < INT32_MIN || high.Get_Number() > INT32_MAX)
	{
		throw runtime_error("Capture adapter LUID high part is invalid.");
	}

	m.AdapterLuidHigh = static_cast<int32_t>(high.Get_Number());
	m.AdapterNodeIndex = static_cast<uint32_t>(ComparisonUInt(*memory, "adapterNodeIndex", 0));

	const auto segment = [&](const char* name, Engine::FProfilerMemorySegment& value)
	{
		const auto& object = ComparisonRequired(*memory, name);

		ComparisonObject(object);
		value.Valid = ComparisonBool(ComparisonRequired(object, "valid"));
		value.CurrentUsageBytes = ComparisonUInt(object, "currentUsageBytes");
		value.BudgetBytes = ComparisonUInt(object, "budgetBytes");
	};

	segment("local", m.Local);
	segment("nonLocal", m.NonLocal);

	const uint64_t frameEnd = source.Find("frameEndTick") ? ComparisonUInt(source, "frameEndTick") : 0;

	if (!ProfilerCaptureJson::ValidMemory(m, frame.Number, frameEnd))
	{
		throw runtime_error("Capture memory observation has inconsistent validity or sample bounds.");
	}

	ComparisonMemory(frame);
}

// 호출 위치 · CProfilerCaptureIO::Parse_Comparison
// root에서 "measurementSemantics" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
set<string> ComparisonTextureCapabilities(const DATA_JSON_VALUE& root)
{
	set<string> produced;
	const auto* semantics = root.Find("measurementSemantics");

	// 판단 1. semantics의 멤버 Find에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!semantics)
	{
		return produced;
	}

	ComparisonObject(*semantics);

	const auto* texture = semantics->Find("textureCache");

	if (!texture)
	{
		return produced;
	}

	ComparisonObject(*texture);

	const bool known = ComparisonString(ComparisonRequired(*texture, "producerScope")) == "CMaterial.LoadSharedTexture";
	set<string> seen;

	for (const auto& value : ComparisonArrayValue(ComparisonRequired(*texture, "countersProduced"), 32))
	{
		const auto name = ComparisonString(value);

		// 판단 2. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
		if (!seen.insert(name).second)
		{
			throw runtime_error("Capture repeats a texture producer capability.");
		}

		if (known && TextureCountersProduced.contains(name))
		{
			produced.insert(name);
		}
	}

	return produced;
}

// 호출 위치 · CProfilerCaptureIO::Parse_Comparison
// root에서 "metadata" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
void ComparisonMetadata(const DATA_JSON_VALUE& root, FProfilerComparisonCapture& capture)
{
	const auto* metadata = root.Find("metadata");

	// 판단 1. metadata의 멤버 Find에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!metadata)
	{
		return;
	}

	ComparisonObject(*metadata);
	constexpr const char* fields[] = {
		"sampledAtExport",
		"runtimeContextValid",
		"buildConfiguration",
		"adapter",
		"deviceCreationFlags",
		"d3dDebugLayer",
		"debuggerAttached",
		"logicalProcessors",
		"clientWindowForeground",
		"foregroundWindowOwnedByProcess",
		"windowMinimized",
		"configuredForegroundFpsLimit",
		"configuredBackgroundFpsLimit",
		"effectiveFpsLimit",
		"levelId",
		"viewport",
		"cameraPosition",
		"viewMatrix",
		"projectionMatrix",
		"shadowEnabled",
		"shadowWidthHeightStrength",
		"ssaoEnabled",
		"bloomEnabled",
		"fxaaEnabled"};

	for (const auto* field : fields)
	{
		const auto* value = metadata->Find(field);

		if (!value)
		{
			continue;
		}

		const string_view key(field);
		const bool stringField = key == "buildConfiguration" || key == "adapter";
		const bool arrayField = key == "viewport" || key == "cameraPosition" || key == "viewMatrix" ||
								key == "projectionMatrix" || key == "shadowWidthHeightStrength";
		const bool integerField = key == "deviceCreationFlags" || key == "logicalProcessors" || key == "levelId" ||
								  key == "configuredForegroundFpsLimit" || key == "configuredBackgroundFpsLimit" ||
								  key == "effectiveFpsLimit";

		if ((stringField && !value->Is_String()) || (arrayField && !value->Is_Array()) ||
			(integerField && !value->Is_Number()) ||
			(!stringField && !arrayField && !integerField && !value->Is_Boolean()))
		{
			throw runtime_error("Capture metadata has the wrong field type.");
		}

		ostringstream text;
		text.imbue(std::locale::classic());
		text << std::setprecision(9);

		if (value->Is_String())
		{
			text << ComparisonString(*value, 1024);
		}
		// 판단 2. value의 JSON 태그를 검사한 뒤 Get_Boolean로 값을 읽는다.
		else if (value->Is_Boolean())
		{
			text << (value->Get_Boolean() ? "true" : "false");
		}
		else if (value->Is_Number())
		{
			text << ComparisonNumber(*value, UINT32_MAX, true);
		}
		else if (value->Is_Array())
		{
			const auto& array = ComparisonArrayValue(*value, 16);
			const size_t expected = string_view(field) == "viewport"                    ? 2
									: string_view(field) == "cameraPosition"            ? 4
									: string_view(field) == "shadowWidthHeightStrength" ? 3
																						: 16;

			if (array.size() != expected)
			{
				throw runtime_error("Capture metadata array has the wrong size.");
			}

			for (size_t i = 0; i < array.size(); ++i)
			{
				if (!array[i].Is_Number() || !std::isfinite(array[i].Get_Number()) ||
					std::abs(array[i].Get_Number()) > 1.0e12)
				{
					throw runtime_error("Capture metadata contains an invalid number.");
				}

				if (i)
				{
					text << ", ";
				}

				text << array[i].Get_Number();
			}
		}
		else
		{
			throw runtime_error("Capture metadata has the wrong type.");
		}

		capture.Conditions[field] = text.str();
	}

	const auto valid = capture.Conditions.find("runtimeContextValid");

	for (const auto* group : {"renderingOptions", "renderingAssets"})
	{
		if (const auto* values = metadata->Find(group))
		{
			ComparisonObject(*values);

			if (values->Get_Object().size() > 256)
			{
				throw runtime_error("Too many rendering context fields.");
			}

			for (const auto& [key, value] : values->Get_Object())
			{
				if (key.empty() || key.size() > 128 || key.find('\0') != string::npos)
				{
					throw runtime_error("Rendering context key is invalid.");
				}

				string text;

				if (string_view(group) == "renderingAssets")
				{
					text = ComparisonString(value, 2048);
				}
				else
				{
					if (!value.Is_Number() || !std::isfinite(value.Get_Number()) ||
						std::abs(value.Get_Number()) > 1.0e12)
					{
						throw runtime_error("Rendering context value is invalid.");
					}

					ostringstream number;
					number.imbue(std::locale::classic());
					number << std::setprecision(9) << value.Get_Number();
					text = number.str();
				}

				if (valid != capture.Conditions.end() && valid->second == "true")
				{
					capture.Conditions[string(group) + "." + key] = std::move(text);
				}
			}
		}
	}

	if (valid == capture.Conditions.end() || valid->second != "true")
	{
		for (const auto* field :
			 {"levelId",
			  "viewport",
			  "cameraPosition",
			  "viewMatrix",
			  "projectionMatrix",
			  "shadowEnabled",
			  "shadowWidthHeightStrength",
			  "ssaoEnabled",
			  "bloomEnabled",
			  "fxaaEnabled",
			  "clientWindowForeground",
			  "foregroundWindowOwnedByProcess",
			  "windowMinimized",
			  "configuredForegroundFpsLimit",
			  "configuredBackgroundFpsLimit",
			  "effectiveFpsLimit"})
		{
			capture.Conditions.erase(field);
		}
	}
}
NS_END

using namespace Client::ProfilerCaptureComparison;

NS_BEGIN(Client)
// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Comparison
// result에 Label, Source 값을 모아 결과로 반환한다.
Client::FProfilerComparisonCapture CProfilerCaptureIO::Build_Comparison(
	const Engine::FProfilerCaptureSnapshot& snapshot, const FProfilerCaptureContext& context, string label)
{
	FProfilerComparisonCapture result;
	result.Label = std::move(label);
	result.Source = "session";
	auto& c = result.Conditions;
	c["sampledAtExport"] = "true";
	c["runtimeContextValid"] = context.Valid ? "true" : "false";
#ifdef _DEBUG
	c["buildConfiguration"] = "Debug";
#else
	c["buildConfiguration"] = "Release";
#endif
	c["debuggerAttached"] = IsDebuggerPresent() ? "true" : "false";
	c["adapter"] = context.Adapter;
	c["deviceCreationFlags"] = std::to_string(context.DeviceCreationFlags);
	c["d3dDebugLayer"] = context.DeviceCreationFlags & D3D11_CREATE_DEVICE_DEBUG ? "true" : "false";

	if (context.Valid)
	{
		for (const auto& [key, value] : context.RenderingOptions)
		{
			// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(value))
			{
				continue;
			}

			ostringstream number;
			number.imbue(std::locale::classic());
			number << std::setprecision(9) << value;
			c["renderingOptions." + key] = number.str();
		}

		for (const auto& [key, value] : context.RenderingAssets)
		{
			c["renderingAssets." + key] = value;
		}

		c["levelId"] = std::to_string(context.LevelId);
		c["viewport"] = ComparisonArray(context.Viewport);
		c["cameraPosition"] = ComparisonArray(context.CameraPosition);
		c["viewMatrix"] = ComparisonArray(context.ViewMatrix);
		c["projectionMatrix"] = ComparisonArray(context.ProjectionMatrix);
		c["shadowWidthHeightStrength"] =
			ComparisonArray(array{context.ShadowWidth, context.ShadowHeight, context.ShadowStrength});
		c["shadowEnabled"] = context.ShadowEnabled ? "true" : "false";
		c["ssaoEnabled"] = context.SSAOEnabled ? "true" : "false";
		c["bloomEnabled"] = context.BloomEnabled ? "true" : "false";
		c["fxaaEnabled"] = context.FXAAEnabled ? "true" : "false";
		c["clientWindowForeground"] = context.ClientWindowForeground ? "true" : "false";
		c["foregroundWindowOwnedByProcess"] = context.ProcessForeground ? "true" : "false";
		c["windowMinimized"] = context.WindowMinimized ? "true" : "false";
		c["configuredForegroundFpsLimit"] = std::to_string(context.ForegroundFpsLimit);
		c["configuredBackgroundFpsLimit"] = std::to_string(context.BackgroundFpsLimit);
		c["effectiveFpsLimit"] = std::to_string(context.EffectiveFpsLimit);
	}

	const auto counterNames = ProfilerCaptureJson::Counter_Names();
	result.Frames.reserve(snapshot.Frames.size());

	// 판단 2. frame.MeshDraws에 넣을 값은 snapshot.Frames의 각 항목에서 가져온다.
	for (const auto& source : snapshot.Frames)
	{
		FProfilerComparisonFrame frame;
		frame.Number = source.FrameNumber;
		frame.MemoryKnown = true;
		frame.Memory = source.Memory;
		ComparisonMemory(frame);
		frame.CpuScopesKnown = snapshot.TicksPerSecond != 0;
		frame.CpuSelfKnown = frame.CpuScopesKnown && source.DroppedCpuScopes == 0;
		frame.DetailKnown = true;
		frame.Detailed = source.DetailedCpuScopes;
		frame.GpuStatus = source.GpuStatus;
		frame.GpuValid = source.GpuValid;
		frame.MeshDrawsKnown = source.DetailedCpuScopes;
		frame.DroppedMeshDraws = source.DroppedMeshDraws;

		// 판단 2-1. frame.MeshDraws에 넣을 값은 source.MeshDraws의 각 항목에서 가져온다.
		for (const auto& draw : source.MeshDraws)
		{
			FProfilerComparisonMeshDraw item;

			// 판단 2-1-1. draw.PassNameId를 snapshot.ScopeNames의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (draw.PassNameId < snapshot.ScopeNames.size())
			{
				item.Pass = snapshot.ScopeNames[draw.PassNameId];
			}

			if (draw.MeshNameId < snapshot.ScopeNames.size())
			{
				item.Mesh = snapshot.ScopeNames[draw.MeshNameId];
			}

			item.VertexCount = draw.VertexCount;
			item.IndexCount = draw.IndexCount;
			item.Instances = draw.Instances;
			item.MaterialSlot = draw.MaterialSlot;
			frame.MeshDraws.push_back(std::move(item));
		}

		frame.GpuComplete = source.GpuValid && source.GpuScopesSupported && source.DroppedGpuScopes == 0;
		ComparisonAdd(frame, "frame::cpu", source.CpuFrameMs);
		ComparisonAdd(frame, "frame::interval", source.FrameIntervalMs, source.FrameIntervalMs > 0.0);
		ComparisonAdd(frame, "frame::gap", source.FrameGapMs, source.FrameIntervalMs > 0.0);
		ComparisonAdd(frame, "frame::previousCpu", source.PreviousCpuFrameMs, source.FrameIntervalMs > 0.0);
		ComparisonAdd(frame, "frame::gpu", source.GpuFrameMs, source.GpuValid);

		for (size_t i = 0; i < source.CpuWork.size(); ++i)
		{
			const string name = Engine::CProfiler::Get_WorkName(static_cast<Engine::EProfilerWork>(i));

			ComparisonAdd(frame, "work.time::" + name, source.CpuWork[i].CpuMs);
			ComparisonAdd(frame, "work.calls::" + name, double(source.CpuWork[i].Calls));
		}

		const auto& animation = source.Animation;
		const bool completeAnimation = animation.DroppedSamples == 0;

		ComparisonAdd(frame, "animation.time::cpuMs", animation.CpuMs, completeAnimation);
		ComparisonAdd(frame, "animation.time::notSubmittedCpuMs", animation.NotSubmittedCpuMs, completeAnimation);
		ComparisonAdd(frame, "animation.count::updateCalls", double(animation.UpdateCalls), completeAnimation);
		ComparisonAdd(frame, "animation.count::updatedModels", double(animation.UpdatedModels), completeAnimation);
		ComparisonAdd(
			frame,
			"animation.count::submittedUpdatedModels",
			double(animation.SubmittedUpdatedModels),
			completeAnimation);
		ComparisonAdd(
			frame,
			"animation.count::notSubmittedUpdatedModels",
			double(animation.NotSubmittedUpdatedModels),
			completeAnimation);
		ComparisonAdd(frame, "animation.count::droppedSamples", double(animation.DroppedSamples));
		ComparisonCpu(
			frame,
			source.CpuScopes,
			snapshot.ScopeNames,
			snapshot.MainThreadId,
			snapshot.TicksPerSecond,
			source.FrameBeginTick,
			source.FrameEndTick);

		for (size_t i = 0; i < counterNames.size(); ++i)
		{
			ComparisonAdd(
				frame,
				string("counter::") + counterNames[i],
				double(source.Counters[i]),
				ComparisonCounterMeasured(counterNames[i], TextureCountersProduced));
		}

		const auto& p = source.Pipeline;
		const uint64_t pipeline[] = {
			p.IAVertices,
			p.IAPrimitives,
			p.VSInvocations,
			p.GSInvocations,
			p.GSPrimitives,
			p.CInvocations,
			p.CPrimitives,
			p.PSInvocations,
			p.HSInvocations,
			p.DSInvocations,
			p.CSInvocations};

		for (size_t i = 0; i < std::size(pipeline); ++i)
		{
			ComparisonAdd(
				frame,
				string("pipeline::") + ComparisonPipelineNames[i],
				double(pipeline[i]),
				source.GpuValid);
		}

		for (const auto& s : source.GpuScopes)
		{
			// 판단 2-2. s.NameId를 snapshot.ScopeNames의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (s.NameId >= snapshot.ScopeNames.size())
			{
				continue;
			}

			const auto& name = snapshot.ScopeNames[s.NameId];

			ComparisonAdd(frame, "gpu.total::" + name, s.DurationMs, frame.GpuComplete);
			ComparisonAdd(frame, "gpu.self::" + name, s.SelfMs, frame.GpuComplete);

			const uint64_t draw[] = {
				s.Draw.DrawCalls,
				s.Draw.InstancedDrawCalls,
				s.Draw.Instances,
				s.Draw.Indices,
				s.Draw.MeshDrawCalls,
				s.Draw.MeshInstances,
				s.Draw.MeshIndices};

			for (size_t i = 0; i < std::size(draw); ++i)
			{
				ComparisonAdd(
					frame,
					string("gpu.draw.") + ComparisonDrawNames[i] + "::" + name,
					double(draw[i]),
					frame.GpuComplete);
			}

			const uint64_t pass[] = {s.PSInvocations, s.VSInvocations, s.IAVertices, s.IAPrimitives};

			for (size_t i = 0; i < std::size(pass); ++i)
			{
				ComparisonAdd(
					frame,
					string("gpu.pipeline.") + ComparisonPassPipelineNames[i] + "::" + name,
					double(pass[i]),
					frame.GpuComplete && s.PipelineValid);
			}
		}

		result.Frames.push_back(std::move(frame));
	}

	return result;
}

// 호출 위치 · ProfilerCaptureIO_Files.cpp의 CProfilerCaptureIO::Load_Comparison
// bytes를 JSON 값 root으로 해석한다. 해석 오류는 parseError에 전달한다.
bool_t CProfilerCaptureIO::Parse_Comparison(string_view bytes, FProfilerComparisonCapture& out, string* error)
{
	try
	{
		DATA_JSON_VALUE root;
		string parseError;
		DATA_JSON_PARSE_LIMITS limits;
		limits.iMaximumBytes = MAX_COMPARISON_BYTES;
		limits.iMaximumDepth = 24;
		limits.iMaximumValues = 1500000;

		// 판단 1. ComparisonObject도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CDataJson::Parse(bytes, root, parseError, limits))
		{
			ProfilerCaptureJson::SetError(error, "Cannot parse capture: " + parseError);
			return false;
		}

		ComparisonObject(root);

		const auto schema = ComparisonString(ComparisonRequired(root, "schema"));

		if (schema != "LostArkProfilerCapture.v1" && schema != "LostArkProfilerCapture.v2" &&
			schema != "LostArkProfilerCapture.v3")
		{
			throw runtime_error("Unsupported profiler capture schema.");
		}

		FProfilerComparisonCapture staged;
		staged.Source = schema;
		ComparisonMetadata(root, staged);

		const auto textureProduced = ComparisonTextureCapabilities(root);
		vector<string> names;

		for (const auto& name : ComparisonArrayValue(ComparisonRequired(root, "scopeNames"), 16384))
		{
			names.push_back(ComparisonString(name));
		}

		const auto mainThread = static_cast<uint32_t>(ComparisonUInt(root, "mainThreadId", UINT32_MAX));
		const auto frequency = ComparisonUInt(root, "ticksPerSecond", 1000000000000ull);

		if (!frequency)
		{
			throw runtime_error("Capture clock frequency must be positive.");
		}

		const auto& frames =
			ComparisonArrayValue(ComparisonRequired(root, "frames"), Engine::CProfiler::MAX_HISTORY_FRAMES);

		if (frames.empty())
		{
			throw runtime_error("Capture has no completed frames.");
		}

		size_t scopeBudget = 0;

		for (const auto& source : frames)
		{
			ComparisonObject(source);
			FProfilerComparisonFrame frame;
			frame.Number = ComparisonUInt(source, "frameNumber");

			const uint64_t frameBegin = source.Find("frameBeginTick") ? ComparisonUInt(source, "frameBeginTick") : 0;
			const uint64_t frameEnd = source.Find("frameEndTick") ? ComparisonUInt(source, "frameEndTick") : 0;

			if (source.Find("frameBeginTick") && source.Find("frameEndTick") && frameEnd < frameBegin)
			{
				throw runtime_error("Capture frame bounds are reversed.");
			}

			ComparisonReadMemory(source, frame);

			if (!staged.Frames.empty() && staged.Frames.back().Number >= frame.Number)
			{
				throw runtime_error("Capture frame numbers must increase strictly.");
			}

			ComparisonAdd(frame, "frame::cpu", ComparisonNumber(ComparisonRequired(source, "cpuFrameMs"), 3600000.0));
			ComparisonOptionalMetric(source, "frameIntervalMs", frame, "frame::interval");

			if (auto it = frame.Values.find("frame::interval"); it != frame.Values.end() && it->second.Value <= 0.0)
			{
				it->second.Available = false;
			}

			const bool intervalKnown =
				frame.Values.contains("frame::interval") && frame.Values.at("frame::interval").Available;

			ComparisonOptionalMetric(source, "frameGapMs", frame, "frame::gap", intervalKnown);
			ComparisonOptionalMetric(source, "previousCpuFrameMs", frame, "frame::previousCpu", intervalKnown);

			if (const auto* work = source.Find("cpuWork"))
			{
				set<string> seen;

				for (const auto& item : ComparisonArrayValue(*work, 256))
				{
					ComparisonObject(item);

					const auto name = ComparisonString(ComparisonRequired(item, "name"));

					// 판단 2. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
					if (!seen.insert(name).second)
					{
						throw runtime_error("Capture repeats a fixed CPU work category.");
					}

					ComparisonOptionalMetric(item, "cpuMs", frame, "work.time::" + name);
					ComparisonOptionalMetric(item, "calls", frame, "work.calls::" + name, true, true);
				}
			}

			if (const auto* animation = source.Find("animation"))
			{
				ComparisonObject(*animation);

				const auto* dropped = animation->Find("droppedSamples");
				const bool complete = dropped && ComparisonNumber(*dropped, 9007199254740991.0, true) == 0;

				for (const auto* field : {"cpuMs", "notSubmittedCpuMs"})
				{
					ComparisonOptionalMetric(*animation, field, frame, string("animation.time::") + field, complete);
				}

				for (const auto* field :
					 {"updateCalls",
					  "updatedModels",
					  "submittedUpdatedModels",
					  "notSubmittedUpdatedModels",
					  "droppedSamples"})
				{
					ComparisonOptionalMetric(
						*animation,
						field,
						frame,
						string("animation.count::") + field,
						string_view(field) == "droppedSamples" || complete,
						true);
				}
			}

			if (const auto* detail = source.Find("detailedCpuScopes"))
			{
				frame.DetailKnown = true;
				frame.Detailed = ComparisonBool(*detail);
			}

			if (const auto* drop = source.Find("droppedMeshDraws"))
			{
				frame.DroppedMeshDraws = static_cast<uint64_t>(ComparisonNumber(*drop, 9007199254740991.0, true));
			}

			if (const auto* draws = source.Find("meshDraws"))
			{
				frame.MeshDrawsKnown = frame.DetailKnown && frame.Detailed && source.Find("droppedMeshDraws");

				for (const auto& draw : ComparisonArrayValue(*draws, Engine::CProfiler::MAX_MESH_DRAWS_PER_FRAME))
				{
					ComparisonObject(draw);
					FProfilerComparisonMeshDraw item;
					const auto pass = ComparisonUInt(draw, "passNameId", UINT32_MAX);
					const auto mesh = ComparisonUInt(draw, "meshNameId", UINT32_MAX);

					// 판단 3. mesh를 names의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
					if (mesh >= names.size() || (pass != UINT32_MAX && pass >= names.size()))
					{
						throw runtime_error("Mesh draw display name is out of range.");
					}

					if (pass != UINT32_MAX)
					{
						item.Pass = names[static_cast<size_t>(pass)];
					}

					item.Mesh = names[static_cast<size_t>(mesh)];
					item.VertexCount = static_cast<uint32_t>(ComparisonUInt(draw, "vertexCount", UINT32_MAX));
					item.IndexCount = static_cast<uint32_t>(ComparisonUInt(draw, "indexCount", UINT32_MAX));
					item.Instances = static_cast<uint32_t>(ComparisonUInt(draw, "instances", UINT32_MAX));
					item.MaterialSlot = static_cast<uint32_t>(ComparisonUInt(draw, "materialSlot", UINT32_MAX));
					frame.MeshDraws.push_back(std::move(item));
				}
			}

			if (const auto* drop = source.Find("droppedCpuScopes"))
			{
				frame.CpuSelfKnown = ComparisonNumber(*drop, 9007199254740991.0, true) == 0;
			}

			if (const auto* valid = source.Find("gpuValid"))
			{
				frame.GpuValid = ComparisonBool(*valid);
			}

			if (const auto* status = source.Find("gpuStatus"))
			{
				const auto text = ComparisonString(*status);
				bool found = false;

				for (const auto state :
					 {Engine::EProfilerGpuFrameStatus::Unsupported,
					  Engine::EProfilerGpuFrameStatus::Pending,
					  Engine::EProfilerGpuFrameStatus::Valid,
					  Engine::EProfilerGpuFrameStatus::Disjoint,
					  Engine::EProfilerGpuFrameStatus::Dropped,
					  Engine::EProfilerGpuFrameStatus::Error})
				{
					if (text == ProfilerCaptureJson::GpuStatusName(state))
					{
						frame.GpuStatus = state;
						found = true;
						break;
					}
				}

				if (!found || (frame.GpuValid != (frame.GpuStatus == Engine::EProfilerGpuFrameStatus::Valid)))
				{
					throw runtime_error("Capture GPU validity and status disagree.");
				}
			}
			else if (frame.GpuValid)
			{
				frame.GpuStatus = Engine::EProfilerGpuFrameStatus::Valid;
			}

			bool supported = false, undropped = false;

			if (const auto* value = source.Find("gpuScopesSupported"))
			{
				supported = ComparisonBool(*value);
			}

			if (const auto* value = source.Find("droppedGpuScopes"))
			{
				undropped = ComparisonNumber(*value, UINT32_MAX, true) == 0;
			}

			frame.GpuComplete = frame.GpuValid && supported && undropped && source.Find("gpuScopes");
			ComparisonOptionalMetric(source, "gpuFrameMs", frame, "frame::gpu", frame.GpuValid);

			if (const auto* scopes = source.Find("cpuScopes"))
			{
				frame.CpuScopesKnown = true;
				vector<Engine::FProfilerScopeSample> samples;

				// 판단 4. samples에 넣을 값은 ComparisonArrayValue(*scopes, 32768)의 각 항목에서 가져온다.
				for (const auto& s : ComparisonArrayValue(*scopes, 32768))
				{
					if (++scopeBudget > 150000)
					{
						throw runtime_error("Capture has too many scope samples for comparison.");
					}

					ComparisonObject(s);
					Engine::FProfilerScopeSample sample;
					sample.NameId =
						static_cast<uint32_t>(ComparisonUInt(s, "nameId", names.empty() ? 0 : names.size() - 1));

					if (sample.NameId >= names.size())
					{
						throw runtime_error("Capture scope name is out of range.");
					}

					sample.ThreadId = static_cast<uint32_t>(ComparisonUInt(s, "threadId", UINT32_MAX));
					sample.Depth = static_cast<uint32_t>(ComparisonUInt(s, "depth", 1024));
					sample.BeginTick = ComparisonUInt(s, "beginTick");
					sample.EndTick = ComparisonUInt(s, "endTick");

					// 판단 4-1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
					if (sample.EndTick < sample.BeginTick ||
						double(sample.EndTick - sample.BeginTick) / double(frequency) > 3600.0)
					{
						throw runtime_error("Capture CPU scope has an invalid interval.");
					}

					samples.push_back(sample);
				}

				ComparisonCpu(frame, samples, names, mainThread, frequency, frameBegin, frameEnd);
			}
			else
			{
				frame.CpuSelfKnown = false;
			}

			for (const auto* group : {"counters", "pipeline"})
			{
				if (const auto* values = source.Find(group))
				{
					ComparisonObject(*values);

					const bool isCounter = string_view(group) == "counters";

					if (isCounter)
					{
						for (const auto* name : ProfilerCaptureJson::Counter_Names())
						{
							ComparisonOptionalMetric(
								*values,
								name,
								frame,
								string("counter::") + name,
								ComparisonCounterMeasured(name, textureProduced),
								true);
						}
					}
					else
					{
						for (const auto* name : ComparisonPipelineNames)
						{
							ComparisonOptionalMetric(
								*values,
								name,
								frame,
								string("pipeline::") + name,
								frame.GpuValid,
								true);
						}
					}
				}
			}

			if (const auto* scopes = source.Find("gpuScopes"))
			{
				for (const auto& s : ComparisonArrayValue(*scopes, 2048))
				{
					if (++scopeBudget > 150000)
					{
						throw runtime_error("Capture has too many scope samples for comparison.");
					}

					ComparisonObject(s);

					const auto id = ComparisonUInt(s, "nameId", names.empty() ? 0 : names.size() - 1);

					if (id >= names.size())
					{
						throw runtime_error("Capture GPU scope name is out of range.");
					}

					const auto& name = names[static_cast<size_t>(id)];

					if (const auto* depth = s.Find("depth"))
					{
						ComparisonNumber(*depth, 1024, true);
					}

					const auto* begin = s.Find("beginMs");
					const auto* end = s.Find("endMs");

					if (begin)
					{
						ComparisonNumber(*begin, 3600000.0);
					}

					if (end)
					{
						ComparisonNumber(*end, 3600000.0);
					}

					if (begin && end && end->Get_Number() < begin->Get_Number())
					{
						throw runtime_error("Capture GPU scope has reversed bounds.");
					}

					const auto* duration = s.Find("durationMs");
					const auto* self = s.Find("selfMs");

					if (duration)
					{
						ComparisonNumber(*duration, 3600000.0);
					}

					if (self)
					{
						ComparisonNumber(*self, 3600000.0);
					}

					if (duration && self && self->Get_Number() > duration->Get_Number() + 0.00001)
					{
						throw runtime_error("Capture GPU self time exceeds its inclusive interval.");
					}

					for (const auto* field : {"durationMs", "selfMs"})
					{
						if (!s.Find(field))
						{
							ComparisonAdd(
								frame,
								string(field == string_view("durationMs") ? "gpu.total::" : "gpu.self::") + name,
								0.0,
								false);
						}
					}

					ComparisonOptionalMetric(s, "durationMs", frame, "gpu.total::" + name, frame.GpuComplete);
					ComparisonOptionalMetric(s, "selfMs", frame, "gpu.self::" + name, frame.GpuComplete);

					const auto* draw = s.Find("draw");

					if (draw)
					{
						ComparisonObject(*draw);
					}

					for (const auto* field : ComparisonDrawNames)
					{
						if (draw && draw->Find(field))
						{
							ComparisonOptionalMetric(
								*draw,
								field,
								frame,
								string("gpu.draw.") + field + "::" + name,
								frame.GpuComplete,
								true);
						}
						else
						{
							ComparisonAdd(frame, string("gpu.draw.") + field + "::" + name, 0.0, false);
						}
					}

					bool pipelineValid = false;

					if (const auto* valid = s.Find("pipelineValid"))
					{
						pipelineValid = ComparisonBool(*valid);
					}

					for (const auto* field : ComparisonPassPipelineNames)
					{
						if (s.Find(field))
						{
							ComparisonOptionalMetric(
								s,
								field,
								frame,
								string("gpu.pipeline.") + field + "::" + name,
								frame.GpuComplete && pipelineValid,
								true);
						}
						else
						{
							ComparisonAdd(frame, string("gpu.pipeline.") + field + "::" + name, 0.0, false);
						}
					}
				}
			}

			staged.Frames.push_back(std::move(frame));
		}

		out = std::move(staged);

		if (error)
		{
			error->clear();
		}

		return true;
	}
	catch (const exception& exception)
	{
		ProfilerCaptureJson::SetError(error, string("Cannot import capture: ") + exception.what());
		return false;
	}
}

// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Comparison
// key의 접두사를 "memory::"와 비교해 문자열을 분류한다.
map<string, Client::FProfilerComparisonMean> CProfilerCaptureIO::Compare_Means(
	const FProfilerComparisonCapture& capture)
{
	map<string, FProfilerComparisonMean> result;

	for (const auto& frame : capture.Frames)
	{
		for (const auto& [key, value] : frame.Values)
		{
			result.try_emplace(key);
		}
	}

	for (auto& [key, mean] : result)
	{
		set<tuple<uint32_t, uint64_t, uint64_t>> memoryObservations;
		const bool memoryMetric = key.starts_with("memory::");
		const bool cpu = key.starts_with("cpu.");
		const bool cpuSelf = cpu && key.find(".self::") != string::npos;
		const bool gpuPass = key.starts_with("gpu.");
		const bool gpuFrame = key == "frame::gpu" || key.starts_with("pipeline::");

		for (const auto& frame : capture.Frames)
		{
			if ((gpuPass && !frame.GpuComplete) || (gpuFrame && !frame.GpuValid))
			{
				continue;
			}

			const auto it = frame.Values.find(key);

			// First captured interval has no predecessor and is excluded, not zero.
			// 판단 1. frame.Values의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if ((key == "frame::interval" || key == "frame::gap" || key == "frame::previousCpu") &&
				it != frame.Values.end() && !it->second.Available)
			{
				continue;
			}

			// Reusing a 1 Hz observation for many render frames must not weight
			// the average toward the periods with higher render FPS.
			if (memoryMetric && frame.MemoryKnown && frame.Memory.Sampled &&
				!memoryObservations
					 .emplace(frame.Memory.ProcessId, frame.Memory.SampleTick, frame.Memory.SampleFrameNumber)
					 .second)
			{
				continue;
			}

			++mean.Expected;

			if (cpu && (!frame.CpuScopesKnown || (cpuSelf && !frame.CpuSelfKnown)))
			{
				continue;
			}

			// 판단 2. it가 frame.Values의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (it != frame.Values.end())
			{
				if (it->second.Available)
				{
					mean.Value += it->second.Value;
					++mean.Samples;
				}
			}
			else if ((cpu && frame.DetailKnown && frame.Detailed && frame.CpuSelfKnown) || gpuPass)
			{
				// Missing field on an observed pass is unmeasured. Only an entirely
				// absent pass in a complete GPU frame has observed zero workload.
				const auto separator = key.find("::");
				const auto name = key.substr(separator + 2);

				if (cpu || !frame.Values.contains("gpu.total::" + name))
				{
					++mean.Samples;
				}
			}
		}

		mean.Available = mean.Expected > 0 && mean.Samples == mean.Expected;

		if (mean.Samples)
		{
			mean.Value /= double(mean.Samples);
		}
	}

	return result;
}
NS_END
