#include "RenderingProfileService.h"
#include "Client_StdDefines.h"
#include "ToolProcessRunner.h"
#include "Engine_RenderTypes.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "MapLightPresentationRuntime.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "UserSettingsDocument.h"
#include <locale>

#ifdef _DEBUG
// 호출 위치 · CRenderingProfileService::Save_Authored
// 렌더링 설정 값을 프로필 문서에 사용할 JSON 표현으로 구성한다.
static string RenderingJson(const DATA_JSON_VALUE& value)
{
	// 판단 1. 렌더 설정의 실수는 시스템의 숫자 표기와 무관하게 소수점과 유효숫자 17자리로 쓴다. 배열·객체에서도 같은
	// 규칙을 재귀적으로 적용하고 문자열과 키는 JSON 이스케이프를 거친다.
	ostringstream out;
	out.imbue(locale::classic());
	out << setprecision(17);

	const auto write = [&](const auto& self, const DATA_JSON_VALUE& item) -> void
	{
		switch (item.Get_Type())
		{
		case DATA_JSON_TYPE::NULL_VALUE:
			out << "null";
			break;
		case DATA_JSON_TYPE::BOOLEAN:
			out << (item.Get_Boolean() ? "true" : "false");
			break;
		case DATA_JSON_TYPE::NUMBER:
			out << item.Get_Number();
			break;
		case DATA_JSON_TYPE::STRING:
			out << '\"' << CDataJson::Escape(item.Get_String()) << '\"';
			break;
		case DATA_JSON_TYPE::ARRAY:
			out << '[';
			for (size_t i = 0; i < item.Get_Array().size(); ++i)
			{
				if (i)
				{
					out << ',';
				}

				self(self, item.Get_Array()[i]);
			}
			out << ']';
			break;
		case DATA_JSON_TYPE::OBJECT:
			out << '{';
			{
				bool first = true;

				for (const auto& [key, child] : item.Get_Object())
				{
					if (!first)
					{
						out << ',';
					}

					first = false;
					out << '\"' << CDataJson::Escape(key) << "\":";
					self(self, child);
				}
			}
			out << '}';
			break;
		}
	};

	write(write, value);

	return out.str();
}

// Save only the user's changed fields onto the latest authoring catalog.
// Profile/region arrays merge by stable ID; scalar arrays remain one field.
// 호출 위치 · CRenderingProfileService::Save_Authored
// name로 지정한 JSON 값을 문자열 형식으로 읽는다. 해석된 결과는 out에 기록한다.
static bool MergeRendering(
	const DATA_JSON_VALUE* baseline,
	const DATA_JSON_VALUE* draft,
	const DATA_JSON_VALUE* latest,
	DATA_JSON_VALUE& out,
	bool& present,
	string& status,
	const string& path = "$",
	const string& field = {})
{
	const auto equal = [](const auto* a, const auto* b)
	{
		return (!a || !b) ? a == b : RenderingJson(*a) == RenderingJson(*b);
	};
	const auto use = [&](const auto* value)
	{
		present = value != nullptr;

		if (value)
		{
			out = *value;
		}

		return true;
	};

	if (equal(baseline, draft))
	{
		return use(latest);
	}

	if (equal(baseline, latest) || equal(draft, latest))
	{
		return use(draft);
	}

	// 판단 1. baseline의 JSON 태그를 검사한 뒤 Get_Object로 값을 읽는다.
	if (baseline && draft && latest && baseline->Is_Object() && draft->Is_Object() && latest->Is_Object())
	{
		auto fields = latest->Get_Object();
		set<string> names;

		for (const auto* value : {baseline, draft})
		{
			for (const auto& [name, child] : value->Get_Object())
			{
				names.insert(name);
			}
		}

		for (const auto& name : names)
		{
			DATA_JSON_VALUE merged;
			bool keep = false;

			if (!MergeRendering(
					baseline->Find(name),
					draft->Find(name),
					latest->Find(name),
					merged,
					keep,
					status,
					path + "/" + name,
					name))
			{
				return false;
			}

			if (keep)
			{
				fields[name] = move(merged);
			}
			else
			{
				fields.erase(name);
			}
		}

		out = DATA_JSON_VALUE::Object(move(fields), latest->Get_ObjectInsertionOrder());
		present = true;
		return true;
	}

	const char* identity = field == "profiles" ? "profileId" : field == "environmentRegions" ? "regionId" : nullptr;

	if (identity && baseline && draft && latest && baseline->Is_Array() && draft->Is_Array() && latest->Is_Array())
	{
		DATA_JSON_VALUE indexed[3];
		size_t index = 0;

		for (const auto* value : {baseline, draft, latest})
		{
			DATA_JSON_VALUE::OBJECT rows;

			for (const auto& row : value->Get_Array())
			{
				const auto* id = row.Find(identity);

				// 판단 2. rows의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!id || !id->Is_String() || !rows.emplace(id->Get_String(), row).second)
				{
					status = "Rendering Save rejected duplicate or absent stable identity: " + path;
					return false;
				}
			}

			indexed[index++] = DATA_JSON_VALUE::Object(move(rows));
		}

		DATA_JSON_VALUE merged;
		bool keep = false;

		if (!MergeRendering(&indexed[0], &indexed[1], &indexed[2], merged, keep, status, path))
		{
			return false;
		}

		DATA_JSON_VALUE::ARRAY rows;
		set<string> written;

		// 판단 3. rows에 넣을 값은 {latest, draft}의 각 항목에서 가져온다.
		for (const auto* value : {latest, draft})
		{
			for (const auto& row : value->Get_Array())
			{
				const auto& id = row.Find(identity)->Get_String();

				if (const auto* item = merged.Find(id); item && written.insert(id).second)
				{
					rows.push_back(*item);
				}
			}
		}

		out = DATA_JSON_VALUE::Array(move(rows));
		present = true;
		return true;
	}

	status = "Rendering Save conflict at " + path + ". Latest file and current draft preserved.";

	return false;
}

// 호출 위치 · CRenderingProfileService::Save_Authored
// input가 참이고 bytes.empty()가 거짓일 때만 true다.
static bool Read_RenderingBytes(const filesystem::path& path, string& bytes)
{
	ifstream input(path, ios::binary);
	bytes.assign(istreambuf_iterator<char>(input), {});

	return input && !bytes.empty();
}
#endif

static constexpr size_t MAXIMUM_PROFILE_COUNT = 32u;

// 호출 위치 · Find_RuntimeCatalog
// 실행 파일의 디렉터리를 구해 인접한 설치 데이터에서 렌더링 프로필을 탐색하게 한다.
static filesystem::path Get_ModuleDirectory()
{
	wchar_t modulePath[32768]{};

	const DWORD length = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(size(modulePath)));

	return 0u == length || length >= size(modulePath) ? filesystem::path{} : filesystem::path(modulePath).parent_path();
}

// 대표 호출 위치 · CRenderingProfileService::Load_Runtime
static filesystem::path Find_RuntimeCatalog()
{
	// 판단 1. 실행 모듈 인접·상위 디렉터리의 설치 경로를 검사해 사용할 런타임 렌더링 카탈로그를 선택한다.
	const filesystem::path module = Get_ModuleDirectory();

	const filesystem::path adjacent = module / L"DataFiles" / L"Rendering" / L"RenderingProfiles.runtime.json";

	if (filesystem::is_regular_file(adjacent))
	{
		return adjacent;
	}

	const filesystem::path parent =
		module.parent_path() / L"DataFiles" / L"Rendering" / L"RenderingProfiles.runtime.json";

	return filesystem::is_regular_file(parent) ? parent : adjacent;
}

// 대표 호출 위치 · Read_Float
// pValue가 유효한 경우 그리고 pValue->Get_Type() 값이 eType와 같은 경우 pValue를 반환한다. 그 밖에는 nullptr를 반환한다.
static const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char_t* pName, const DATA_JSON_TYPE eType)
{
	const DATA_JSON_VALUE* pValue = object.Find(pName);

	return nullptr != pValue && pValue->Get_Type() == eType ? pValue : nullptr;
}

// 대표 호출 위치 · ReadSourcePostProcess
static bool_t Has_ExactFields(
	const DATA_JSON_VALUE& object,
	initializer_list<const char_t*> fields,
	initializer_list<const char_t*> optionalFields = {})
{
	// 판단 1. fields의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
	const size_t expectedCount = fields.size() + count_if(
													 optionalFields.begin(),
													 optionalFields.end(),
													 [&object](const char_t* name)
													 {
														 return nullptr != object.Find(name);
													 });

	if (!object.Is_Object() || object.Get_Object().size() != expectedCount)
	{
		return false;
	}

	return all_of(
		fields.begin(),
		fields.end(),
		[&object](const char_t* pField)
		{
			return nullptr != object.Find(pField);
		});
}

// 대표 호출 위치 · CRenderingProfileService::Parse_Catalog
// 렌더링 프로필 식별자가 1~128자이고 영문·숫자·점·하이픈·밑줄만 포함하는지 검사한다.
static bool_t Is_StableId(const string& value)
{
	return !value.empty() && value.size() <= 128u &&
		   all_of(
			   value.begin(),
			   value.end(),
			   [](const char_t character)
			   {
				   return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
						  (character >= '0' && character <= '9') || '.' == character || '-' == character ||
						  '_' == character;
			   });
}

// 대표 호출 위치 · ReadSourceLut
// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다.
static bool_t Is_EnvironmentAssetId(const string& value)
{
	// 판단 1. 환경 텍스처 ID는 리소스 기준 UTF-8 상대 경로이며 확장자는 .dds다. 절대 경로, 현재·상위 디렉터리
	// 성분, 구분자 역슬래시는 실제 파일 조회 전에 걸러 낸다.
	if (value.empty() || value.size() > 1024u || value.front() == '/' || value.find('\\') != string::npos ||
		value.find(':') != string::npos ||
		any_of(
			value.begin(),
			value.end(),
			[](unsigned char c)
			{
				return c < 32u;
			}))
	{
		return false;
	}

	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0) <=
		0)
	{
		return false;
	}

	const filesystem::path path(u8string(value.begin(), value.end()));

	for (const auto& part : path)
	{
		if (part == ".." || part == ".")
		{
			return false;
		}
	}

	return !path.has_root_path() && path.extension() == L".dds";
}

// 대표 호출 위치 · CRenderingProfileService::Parse_Catalog
// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다.
static bool_t Is_DisplayName(const string& value)
{
	return value.empty() || (value.size() <= 256u && value.find('\0') == string::npos &&
							 MultiByteToWideChar(
								 CP_UTF8,
								 MB_ERR_INVALID_CHARS,
								 value.data(),
								 static_cast<int>(value.size()),
								 nullptr,
								 0) > 0);
}

// 대표 호출 위치 · ReadSourcePostProcess
// object에서 pName로 지정한 필드를 숫자 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
static bool_t Read_Float(
	const DATA_JSON_VALUE& object, const char_t* pName, const f32_t minimum, const f32_t maximum, f32_t& outValue)
{
	const DATA_JSON_VALUE* pValue = Required(object, pName, DATA_JSON_TYPE::NUMBER);

	// 판단 1. pValue의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || !isfinite(pValue->Get_Number()) || !isfinite(static_cast<f32_t>(pValue->Get_Number())) ||
		static_cast<f32_t>(pValue->Get_Number()) < minimum || static_cast<f32_t>(pValue->Get_Number()) > maximum)
	{
		return false;
	}

	outValue = static_cast<f32_t>(pValue->Get_Number());

	return true;
}

// 대표 호출 위치 · CRenderingProfileService::Parse_Catalog
// object에서 pName로 지정한 필드를 배열 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
static bool_t Read_Float4(const DATA_JSON_VALUE& object, const char_t* pName, float4_t& outValue)
{
	const DATA_JSON_VALUE* pValue = Required(object, pName, DATA_JSON_TYPE::ARRAY);

	// 판단 1. pValue의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || 4u != pValue->Get_Array().size())
	{
		return false;
	}

	f32_t values[4]{};

	for (size_t index = 0u; index < size(values); ++index)
	{
		const DATA_JSON_VALUE& item = pValue->Get_Array()[index];

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 item의 JSON 형식을 먼저 확인한다.
		if (!item.Is_Number() || !isfinite(item.Get_Number()) || item.Get_Number() < -64.0 || item.Get_Number() > 64.0)
		{
			return false;
		}

		values[index] = static_cast<f32_t>(item.Get_Number());
	}

	outValue = float4_t(values[0], values[1], values[2], values[3]);

	return true;
}

// 대표 호출 위치 · ReadSourcePostProcess
// object에서 pName로 지정한 필드를 배열 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
static bool_t Read_Float3(const DATA_JSON_VALUE& object, const char_t* pName, float3_t& outValue)
{
	const DATA_JSON_VALUE* pValue = Required(object, pName, DATA_JSON_TYPE::ARRAY);

	// 판단 1. pValue의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValue || 3u != pValue->Get_Array().size())
	{
		return false;
	}

	f32_t values[3]{};

	for (size_t index = 0u; index < size(values); ++index)
	{
		const DATA_JSON_VALUE& item = pValue->Get_Array()[index];

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 item의 JSON 형식을 먼저 확인한다.
		if (!item.Is_Number() || !isfinite(item.Get_Number()) || item.Get_Number() < -100000.0 ||
			item.Get_Number() > 100000.0)
		{
			return false;
		}

		values[index] = static_cast<f32_t>(item.Get_Number());
	}

	outValue = float3_t(values[0], values[1], values[2]);

	return true;
}

// 대표 호출 위치 · Is_ValidColor
// value가 유한한 경우 그리고 value 값이 minimum 이상인 경우 그리고 value 값이 maximum 이하인 경우 true를 반환한다.
static bool_t Is_FiniteRange(const f32_t value, const f32_t minimum, const f32_t maximum)
{
	return isfinite(value) && value >= minimum && value <= maximum;
}

// 대표 호출 위치 · CRenderingProfileService::Parse_Catalog
// value.w, 0.f, 1.f를 Is_FiniteRange에 넘긴다.
static bool_t Is_ValidColor(const float4_t& value)
{
	return Is_FiniteRange(value.x, 0.f, 64.f) && Is_FiniteRange(value.y, 0.f, 64.f) &&
		   Is_FiniteRange(value.z, 0.f, 64.f) && Is_FiniteRange(value.w, 0.f, 1.f);
}

// 대표 호출 위치 · CRenderingProfileService::Parse_Catalog
// value.z, 0.f, 1.f를 Is_FiniteRange에 넘긴다.
static bool_t Is_ValidBloomTint(const float4_t& value)
{
	return Is_FiniteRange(value.x, 0.f, 1.f) && Is_FiniteRange(value.y, 0.f, 1.f) &&
		   Is_FiniteRange(value.z, 0.f, 1.f) && value.w == 1.f;
}

// 대표 호출 위치 · ReadSourcePostProcess
// source.fDesaturation, 0.f, 1.f를 Is_FiniteRange에 넘긴다.
static bool_t ValidSourcePostProcess(const SOURCE_POST_PROCESS_SETTINGS& source)
{
	const auto vectorInRange = [](const float3_t& v, float minimum, float maximum)
	{
		return Is_FiniteRange(v.x, minimum, maximum) && Is_FiniteRange(v.y, minimum, maximum) &&
			   Is_FiniteRange(v.z, minimum, maximum);
	};

	return Is_FiniteRange(source.fToneScale, .000001f, 64.f) && Is_FiniteRange(source.fToneRange, .000001f, 128.f) &&
		   Is_FiniteRange(source.fToneToe, 0.f, 1.f) && Is_FiniteRange(source.fDesaturation, 0.f, 1.f) &&
		   vectorInRange(source.vHighlights, .000001f, 64.f) && vectorInRange(source.vMidtones, .000001f, 64.f) &&
		   vectorInRange(source.vShadows, -64.f, 64.f) && vectorInRange(source.vColorize, 0.f, 64.f) &&
		   (source.LutLayers.empty() ||
			(source.LutLayers.size() == 1u && source.LutLayers[0].fWeight == 1.f && source.LutLayers[0].pLut &&
			 Is_EnvironmentAssetId(source.LutLayers[0].pLut->strAssetId)));
}

// 호출 위치 · ReadSourcePostProcess
// 입력 assetId로 임시 결과 lut를 구성한다. 검증에 성공했을 때 완성한 값을 output로 옮긴다.
static bool_t ReadSourceLut(const string& assetId, shared_ptr<const SOURCE_COLOR_GRADING_LUT>& output)
{
	if (!Is_EnvironmentAssetId(assetId))
	{
		return false;
	}

	const auto path = CRuntimeAssetRoot::Resolve(filesystem::path(u8string(assetId.begin(), assetId.end())));

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		return false;
	}

	ifstream input(path, ios::binary);
	array<uint32_t, 32u> header{};

	if (!input.read(reinterpret_cast<char*>(header.data()), sizeof(header)) || header[0] != 0x20534444u ||
		header[1] != 124u || header[3] != 16u || header[4] != 256u || header[6] > 1u || header[7] > 1u ||
		header[19] != 32u || header[28] != 0u)
	{
		return false;
	}

	bool bgra = false;

	if (header[21] == 0x30315844u)
	{
		array<uint32_t, 5u> dx10{};

		if (!input.read(reinterpret_cast<char*>(dx10.data()), sizeof(dx10)) || (dx10[0] != 87u && dx10[0] != 28u) ||
			dx10[1] != 3u || dx10[2] != 0u || dx10[3] != 1u)
		{
			return false;
		}

		bgra = dx10[0] == 87u;
	}
	else
	{
		if (header[21] != 0u || (header[20] & 0x40u) == 0u || header[22] != 32u || header[24] != 0x0000ff00u ||
			header[26] != 0xff000000u)
		{
			return false;
		}

		bgra = header[23] == 0x00ff0000u && header[25] == 0x000000ffu;

		if (!bgra && !(header[23] == 0x000000ffu && header[25] == 0x00ff0000u))
		{
			return false;
		}
	}

	array<unsigned char, 16384u> pixels{};

	if (!input.read(reinterpret_cast<char*>(pixels.data()), pixels.size()) || input.peek() != EOF)
	{
		return false;
	}

	auto lut = make_shared<SOURCE_COLOR_GRADING_LUT>();
	lut->strAssetId = assetId;

	for (size_t index = 0u; index < lut->Pixels.size(); ++index)
	{
		const auto* p = pixels.data() + index * 4u;
		lut->Pixels[index] = float4_t(p[bgra ? 2u : 0u] / 255.f, p[1] / 255.f, p[bgra ? 0u : 2u] / 255.f, p[3] / 255.f);
	}

	output = move(lut);

	return true;
}

// 대표 호출 위치 · CRenderingProfileService::Parse_Catalog
// object에서 "toneCurve" 필드를 문자열로 요구한다. 같은 문서에 필요한 "colorGradingLut"도 각 필드 형식에 맞춰 읽는다.
static bool_t ReadSourcePostProcess(const DATA_JSON_VALUE& object, SOURCE_POST_PROCESS_SETTINGS& output, string& status)
{
	const auto* enabled = Required(object, "enabled", DATA_JSON_TYPE::BOOLEAN);
	const auto* curve = Required(object, "toneCurve", DATA_JSON_TYPE::STRING);
	const auto* lut = Required(object, "colorGradingLut", DATA_JSON_TYPE::STRING);
	SOURCE_POST_PROCESS_SETTINGS staged;

	// 판단 1. enabled의 멤버 Get_Boolean에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Has_ExactFields(
			object,
			{"enabled",
			 "toneCurve",
			 "toneScale",
			 "toneRange",
			 "toneToe",
			 "highlights",
			 "midtones",
			 "shadows",
			 "colorize",
			 "desaturation",
			 "colorGradingLut"}) ||
		!enabled || !curve || curve->Get_String() != "UE3_CUSTOMIZABLE" || !lut ||
		!Read_Float(object, "toneScale", .000001f, 64.f, staged.fToneScale) ||
		!Read_Float(object, "toneRange", .000001f, 128.f, staged.fToneRange) ||
		!Read_Float(object, "toneToe", 0.f, 1.f, staged.fToneToe) ||
		!Read_Float(object, "desaturation", 0.f, 1.f, staged.fDesaturation) ||
		!Read_Float3(object, "highlights", staged.vHighlights) || !Read_Float3(object, "midtones", staged.vMidtones) ||
		!Read_Float3(object, "shadows", staged.vShadows) || !Read_Float3(object, "colorize", staged.vColorize))
	{
		status = "Invalid sourcePostProcess curve or grading values.";
		return false;
	}

	staged.bEnabled = enabled->Get_Boolean();

	if (!lut->Get_String().empty())
	{
		shared_ptr<const SOURCE_COLOR_GRADING_LUT> texture;

		if (!ReadSourceLut(lut->Get_String(), texture))
		{
			status = "Source color grading requires a Resources-relative linear 256x16 RGBA8/BGRA8 DDS: " +
					 lut->Get_String();
			return false;
		}

		staged.LutLayers.push_back({move(texture), 1.f});
	}

	if (!ValidSourcePostProcess(staged))
	{
		status = "Source grading values are out of range.";
		return false;
	}

	output = move(staged);

	return true;
}

// 호출 위치 · CRenderingProfileService::Apply_CameraRegionEnvironment
// result에 fToneScale, fToneRange, fToneToe 값을 모아 결과로 반환한다.
static SOURCE_POST_PROCESS_SETTINGS Blend_SourcePostProcess(
	const SOURCE_POST_PROCESS_SETTINGS& from, const SOURCE_POST_PROCESS_SETTINGS& target, float blend)
{
	auto result = target;
	const auto mix = [blend](float a, float b)
	{
		return a + (b - a) * blend;
	};
	const auto vectorMix = [&mix](const float3_t& a, const float3_t& b)
	{
		return float3_t(mix(a.x, b.x), mix(a.y, b.y), mix(a.z, b.z));
	};

	result.fToneScale = mix(from.fToneScale, target.fToneScale);
	result.fToneRange = mix(from.fToneRange, target.fToneRange);
	result.fToneToe = mix(from.fToneToe, target.fToneToe);
	result.fDesaturation = mix(from.fDesaturation, target.fDesaturation);
	result.vHighlights = vectorMix(from.vHighlights, target.vHighlights);
	result.vMidtones = vectorMix(from.vMidtones, target.vMidtones);
	result.vShadows = vectorMix(from.vShadows, target.vShadows);
	result.vColorize = vectorMix(from.vColorize, target.vColorize);
	// 판단 1. 출발 LUT에는 1-blend, 목표 LUT에는 blend만큼 가중치를 준다. 같은 자산 ID의 기여분은
	// 합산하고, LUT가 없는 기본 색만 남으면 빈 목록으로 돌려 기본 처리가 이어지게 한다.
	result.LutLayers.clear();

	const auto append = [&result](const SOURCE_POST_PROCESS_SETTINGS& settings, float weight)
	{
		const auto add = [&result](const shared_ptr<const SOURCE_COLOR_GRADING_LUT>& lut, float contribution)
		{
			if (contribution <= 0.f)
			{
				return;
			}

			for (auto& layer : result.LutLayers)
			{
				if ((!layer.pLut && !lut) || (layer.pLut && lut && layer.pLut->strAssetId == lut->strAssetId))
				{
					layer.fWeight += contribution;
					return;
				}
			}

			result.LutLayers.push_back({lut, contribution});
		};

		if (settings.LutLayers.empty())
		{
			add(nullptr, weight);
		}
		else
		{
			for (const auto& layer : settings.LutLayers)
			{
				add(layer.pLut, weight * layer.fWeight);
			}
		}
	};

	append(from, 1.f - blend);
	append(target, blend);

	if (result.LutLayers.size() == 1u && !result.LutLayers[0].pLut)
	{
		result.LutLayers.clear();
	}

	return result;
}

// 대표 호출 위치 · Write_SourcePostProcess
// value를 CDataJson::Escape로 이스케이프한 뒤 양쪽에 큰따옴표를 붙여 JSON 문자열 리터럴을 만든다.
static string Quote(const string_view value)
{
	return "\"" + CDataJson::Escape(value) + "\"";
}

// 대표 호출 위치 · Write_Quality
// value.x, value.y, value.z 값을 출력 스트림에 기록해 해당 자료의 저장 표현을 구성한다.
static void Write_Float4(ostringstream& output, const float4_t& value)
{
	output << '[' << value.x << ", " << value.y << ", " << value.z << ", " << value.w << ']';
}

// 대표 호출 위치 · Write_SourcePostProcess
// value.x, value.y, value.z 값을 출력 스트림에 기록해 해당 자료의 저장 표현을 구성한다.
static void Write_Float3(ostringstream& output, const float3_t& value)
{
	output << '[' << value.x << ", " << value.y << ", " << value.z << ']';
}

// 대표 호출 위치 · Write_Quality
// 출력 문서에 enabled, toneCurve, UE3_CUSTOMIZABLE 등을 정본 키 이름으로 기록한다.
static void Write_SourcePostProcess(ostringstream& output, const SOURCE_POST_PROCESS_SETTINGS& source)
{
	output << "{\"enabled\": " << (source.bEnabled ? "true" : "false") << ", \"toneCurve\": \"UE3_CUSTOMIZABLE\"";
	output << ", \"toneScale\": " << source.fToneScale << ", \"toneRange\": " << source.fToneRange
		   << ", \"toneToe\": " << source.fToneToe;
	output << ", \"highlights\": ";
	Write_Float3(output, source.vHighlights);
	output << ", \"midtones\": ";
	Write_Float3(output, source.vMidtones);
	output << ", \"shadows\": ";
	Write_Float3(output, source.vShadows);
	output << ", \"colorize\": ";
	Write_Float3(output, source.vColorize);
	output << ", \"desaturation\": " << source.fDesaturation << ", \"colorGradingLut\": ";
	output << Quote(
				  source.LutLayers.empty() || !source.LutLayers[0].pLut ? string{}
																		: source.LutLayers[0].pLut->strAssetId)
		   << "}";
}

// 호출 위치 · CRenderingProfileService::Serialize_Catalog
// 출력 문서에 ssaoEnabled, ssaoRadius, ssaoBias 등을 정본 키 이름으로 기록한다.
static void Write_Quality(ostringstream& output, const RENDER_QUALITY_SETTINGS& quality)
{
	output << "{";
	output << "\"ssaoEnabled\": " << (quality.bSSAOEnabled ? "true" : "false");
	output << ", \"ssaoRadius\": " << quality.fSSAORadius;
	output << ", \"ssaoBias\": " << quality.fSSAOBias;
	output << ", \"ssaoIntensity\": " << quality.fSSAOIntensity;
	output << ", \"ssaoPower\": " << quality.fSSAOPower;
	output << ", \"ssaoDistanceFade\": " << quality.fSSAODistanceFade;
	output << ", \"bloomEnabled\": " << (quality.bBloomEnabled ? "true" : "false");
	output << ", \"bloomThreshold\": " << quality.fBloomThreshold;
	output << ", \"bloomSoftKnee\": " << quality.fBloomSoftKnee;
	output << ", \"bloomIntensity\": " << quality.fBloomIntensity;
	output << ", \"bloomScatter\": " << quality.fBloomScatter;
	output << ", \"exposure\": " << quality.fExposure;
	output << ", \"whitePoint\": " << quality.fWhitePoint;
	output << ", \"gamma\": " << quality.fGamma;
	output << ", \"fxaaEnabled\": " << (quality.bFXAAEnabled ? "true" : "false");
	output << ", \"fxaaSubpixel\": " << quality.fFXAASubpixel;
	output << ", \"fxaaEdgeThreshold\": " << quality.fFXAAEdgeThreshold;
	output << ", \"fxaaEdgeThresholdMin\": " << quality.fFXAAEdgeThresholdMin;
	output << ", \"colorAdjustment\": {\"bloomTint\": ";
	Write_Float4(output, quality.vBloomTint);
	output << ", \"desaturation\": " << quality.fSceneDesaturation << "}";

	if (quality.SourcePostProcess.bEnabled || !quality.SourcePostProcess.LutLayers.empty())
	{
		output << ", \"sourcePostProcess\": ";
		Write_SourcePostProcess(output, quality.SourcePostProcess);
	}

	output << "}";
}

// 호출 위치 · CRenderingProfileService::Commit_Resolved
static bool_t Build_ShadowDesc(const SCENE_RENDERING_PROFILE& Profile, SHADOW_LIGHT_DESC& OutDesc)
{
	OutDesc = {};
	//매개변수로 받은 Rendering Profile에 저장된 ShadowSettings를 사용한다.
	OutDesc.Settings = Profile.ShadowSettings;

	if (!Profile.ShadowSettings.bEnabled)
	{
		return true;
	}

	const float3_t direction(Profile.Light.vDirection.x, Profile.Light.vDirection.y, Profile.Light.vDirection.z);

	const f32_t lengthSquared = direction.x * direction.x + direction.y * direction.y + direction.z * direction.z;

	// 판단 1. 거리 유효성 검사
	if (!isfinite(lengthSquared) || lengthSquared <= 0.000001f || !isfinite(Profile.fShadowDistance) ||
		Profile.fShadowDistance <= 0.f)
	{
		return false;
	}

	//반대 길이?
	const f32_t inverseLength = 1.f / sqrt(lengthSquared);

	OutDesc.vAt = float4_t(Profile.vShadowFocus.x, Profile.vShadowFocus.y, Profile.vShadowFocus.z, 1.f);

	OutDesc.vEye = float4_t(
		Profile.vShadowFocus.x - direction.x * inverseLength * Profile.fShadowDistance,
		Profile.vShadowFocus.y - direction.y * inverseLength * Profile.fShadowDistance,
		Profile.vShadowFocus.z - direction.z * inverseLength * Profile.fShadowDistance,
		1.f);

	return true;
}

NS_BEGIN(Client)

void CRenderingProfileService::Clear_ComparisonOptions()
{
	m_ComparisonOptions = {};
}

// 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Initialize
// staged의 내용을 m_Catalog로 이동해 보관한다.
bool_t CRenderingProfileService::Load_Runtime(string& strOutStatus)
{
	CATALOG staged;

	// 판단 1. m_Catalog 갱신에 필요한 staged의 조건을 먼저 확인한다. !Parse_Catalog(Find_RuntimeCatalog(), staged,
	// strOutStatus)인 경우에는 false를 반환한다.
	if (!Parse_Catalog(Find_RuntimeCatalog(), staged, strOutStatus))
	{
		return false;
	}

	m_Catalog = move(staged);
#ifdef _DEBUG
	m_SavedCatalog = m_Catalog;
#endif
	m_strActiveProfileId.clear();
	m_strLevelQualityProfileId.clear();
	strOutStatus = "Rendering runtime catalog loaded.";

	return true;
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// staged.Profiles.end() 값이 profile와 같은 경우 false를 반환한다. staged의 내용을 m_Catalog로 이동해 보관한다. 입력 strOutStatus와 effective, true를 Commit_Resolved에 전달한다.
bool_t CRenderingProfileService::Reload_Runtime(string& strOutStatus)
{
	CATALOG staged;

	if (!Parse_Catalog(Find_RuntimeCatalog(), staged, strOutStatus))
	{
		return false;
	}

	if (m_strActiveProfileId.empty())
	{
		m_Catalog = move(staged);
#ifdef _DEBUG
		m_SavedCatalog = m_Catalog;
#endif
		strOutStatus = "Rendering runtime catalog reloaded.";
		return true;
	}

	const auto profile = staged.Profiles.find(m_strActiveProfileId);

	// 판단 1. staged.Profiles의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (staged.Profiles.end() == profile)
	{
		strOutStatus = "Reload rejected: active scene profile is missing.";
		return false;
	}

	const auto owner = staged.Profiles.find(m_strLevelQualityProfileId);

	if (!m_strLevelQualityProfileId.empty() && owner == staged.Profiles.end())
	{
		strOutStatus = "Reload rejected: Level quality profile is missing.";
		return false;
	}

	const auto& levelQuality = owner != staged.Profiles.end() && owner->second.bHasQualityOverride
								   ? owner->second.QualityOverride
								   : staged.GlobalQuality;
	RENDER_QUALITY_SETTINGS effective{};

	if (!Resolve_EffectiveQuality(levelQuality, profile->second, effective, strOutStatus) ||
		!Commit_Resolved(profile->second, effective, strOutStatus, true))
	{
		return false;
	}

	m_Catalog = move(staged);
#ifdef _DEBUG
	m_SavedCatalog = m_Catalog;
#endif
	m_EffectiveQuality = effective;
	strOutStatus = "Runtime catalog reloaded and active scene reapplied.";

	return true;
}

// 대표 호출 위치 · MergeExperimentBase
static void MergeExperimentMaterial(
	RENDERING_EXPERIMENT_MASK fields,
	const MATERIAL_RENDER_SETTINGS& base,
	MATERIAL_RENDER_SETTINGS& current,
	const MATERIAL_RENDER_SETTINGS& applied,
	bool normalized)
{
	using F = RENDERING_EXPERIMENT_FIELD;

	if (fields & RenderingExperimentBit(F::SOURCE_MATERIALS))
	{
		current.bUseSourceMaterials = base.bUseSourceMaterials;
	}

	const auto pbrMask = RenderingExperimentRange(
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::PBR_DIFFUSE),
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::ROUGHNESS_OFFSET) + 1u) |
						 RenderingExperimentRange(
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::MAP_RNM_STRENGTH),
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_NORMAL_STRENGTH) + 1u);

	if (!(fields & pbrMask))
	{
		return;
	}

	// A different routing owner supersedes the experiment. Otherwise restore
	// selected inputs plus only normalization values that nobody changed.
	// 판단 1. current.MapPBR.bEnabled 값이 applied.MapPBR.bEnabled와 다른 경우 또는 current.MapPBR.iLevel 값이 applied.MapPBR.iLevel와 다른 경우 이 단계에서 반환한다. current.MapPBR.bEnabled에 base.MapPBR.bEnabled 값을 기록한다.
	if (current.MapPBR.bEnabled != applied.MapPBR.bEnabled || current.MapPBR.iLevel != applied.MapPBR.iLevel)
	{
		return;
	}

	const auto copy = [&](F field, auto& target, const auto& value, const auto& last)
	{
		if ((fields & RenderingExperimentBit(field)) || (normalized && target == last))
		{
			target = value;
		}
	};

	current.MapPBR.bEnabled = base.MapPBR.bEnabled;
	current.MapPBR.iLevel = base.MapPBR.iLevel;
	copy(
		F::PBR_DIFFUSE,
		current.MapPBR.vContributionScale.x,
		base.MapPBR.vContributionScale.x,
		applied.MapPBR.vContributionScale.x);
	copy(
		F::PBR_SPECULAR,
		current.MapPBR.vContributionScale.y,
		base.MapPBR.vContributionScale.y,
		applied.MapPBR.vContributionScale.y);
	copy(
		F::PBR_BAKED,
		current.MapPBR.vContributionScale.z,
		base.MapPBR.vContributionScale.z,
		applied.MapPBR.vContributionScale.z);
	copy(
		F::PBR_ENVIRONMENT,
		current.MapPBR.vContributionScale.w,
		base.MapPBR.vContributionScale.w,
		applied.MapPBR.vContributionScale.w);
	copy(
		F::PBR_CUBE,
		current.MapPBR.fCubeDiffuseScale,
		base.MapPBR.fCubeDiffuseScale,
		applied.MapPBR.fCubeDiffuseScale);
	copy(
		F::NORMAL_STRENGTH,
		current.MapPBR.vSurfaceParameters.x,
		base.MapPBR.vSurfaceParameters.x,
		applied.MapPBR.vSurfaceParameters.x);
	copy(
		F::ROUGHNESS_OFFSET,
		current.MapPBR.vSurfaceParameters.y,
		base.MapPBR.vSurfaceParameters.y,
		applied.MapPBR.vSurfaceParameters.y);
	copy(
		F::SOURCE_NORMAL_STRENGTH,
		current.MapPBR.fSourceNormalScale,
		base.MapPBR.fSourceNormalScale,
		applied.MapPBR.fSourceNormalScale);
	copy(
		F::MAP_RNM_STRENGTH,
		current.MapPBR.vLightingComparison.x,
		base.MapPBR.vLightingComparison.x,
		applied.MapPBR.vLightingComparison.x);
	copy(
		F::PBR_SH_BLEND,
		current.MapPBR.vLightingComparison.y,
		base.MapPBR.vLightingComparison.y,
		applied.MapPBR.vLightingComparison.y);
	copy(
		F::PBR_BRDF_BLEND,
		current.MapPBR.vLightingComparison.z,
		base.MapPBR.vLightingComparison.z,
		applied.MapPBR.vLightingComparison.z);
	copy(
		F::PBR_HEMISPHERE_STRENGTH,
		current.MapPBR.vLightingComparison.w,
		base.MapPBR.vLightingComparison.w,
		applied.MapPBR.vLightingComparison.w);

	if (normalized && current.MapPBR.vSurfaceParameters.z == applied.MapPBR.vSurfaceParameters.z)
	{
		current.MapPBR.vSurfaceParameters.z = base.MapPBR.vSurfaceParameters.z;
	}

	if (normalized && current.MapPBR.vSurfaceParameters.w == applied.MapPBR.vSurfaceParameters.w)
	{
		current.MapPBR.vSurfaceParameters.w = base.MapPBR.vSurfaceParameters.w;
	}
}

// 호출 위치 · MergeExperimentBase
static void MergeExperimentShadowAux(
	const SHADOW_LIGHT_DESC& base, const SHADOW_LIGHT_DESC& applied, SHADOW_LIGHT_DESC& current)
{
	// 판단 1. current.Settings.bEnabled 값이 applied.Settings.bEnabled와 다른 경우 이 단계에서 반환한다.
	if (current.Settings.bEnabled != applied.Settings.bEnabled)
	{
		return;
	}

	// CShadow normalizes an OFF descriptor to defaults. Undo only those
	// auxiliary values that still match our last actual renderer result.
	const auto copy = [](auto& target, const auto& original, const auto& last)
	{
		if (target == last)
		{
			target = original;
		}
	};
	const auto vector = [&](auto& target, const auto& original, const auto& last)
	{
		copy(target.x, original.x, last.x);
		copy(target.y, original.y, last.y);
		copy(target.z, original.z, last.z);
		copy(target.w, original.w, last.w);
	};

	vector(current.vEye, base.vEye, applied.vEye);
	vector(current.vAt, base.vAt, applied.vAt);
	auto& s = current.Settings;
	const auto& b = base.Settings;
	const auto& a = applied.Settings;

	copy(s.fOrthographicWidth, b.fOrthographicWidth, a.fOrthographicWidth);
	copy(s.fOrthographicHeight, b.fOrthographicHeight, a.fOrthographicHeight);
	copy(s.fNear, b.fNear, a.fNear);
	copy(s.fFar, b.fFar, a.fFar);
	copy(s.fDepthBias, b.fDepthBias, a.fDepthBias);
	copy(s.fNormalBias, b.fNormalBias, a.fNormalBias);
	copy(s.fStrength, b.fStrength, a.fStrength);
	copy(s.fDynamicBakedStrength, b.fDynamicBakedStrength, a.fDynamicBakedStrength);
}

// 호출 위치 · CRenderingProfileService::Restore_ExperimentPreview
static void MergeExperimentBase(
	RENDERING_EXPERIMENT_MASK fields,
	const RENDER_QUALITY_SETTINGS& bq,
	const SHADOW_LIGHT_DESC& bs,
	const HEIGHT_FOG_SETTINGS& bf,
	const MATERIAL_RENDER_SETTINGS& bm,
	RENDER_QUALITY_SETTINGS& q,
	SHADOW_LIGHT_DESC& shadow,
	HEIGHT_FOG_SETTINGS& fog,
	MATERIAL_RENDER_SETTINGS& material,
	const MATERIAL_RENDER_SETTINGS& appliedMaterial,
	bool normalized,
	const SHADOW_LIGHT_DESC& appliedShadow,
	bool shadowNormalized)
{
	using F = RENDERING_EXPERIMENT_FIELD;
	const auto copy = [&](F field, auto& target, const auto& value)
	{
		if (fields & RenderingExperimentBit(field))
		{
			target = value;
		}
	};

	copy(F::SSAO_ENABLED, q.bSSAOEnabled, bq.bSSAOEnabled);
	copy(F::SSAO_RADIUS, q.fSSAORadius, bq.fSSAORadius);
	copy(F::SSAO_BIAS, q.fSSAOBias, bq.fSSAOBias);
	copy(F::SSAO_INTENSITY, q.fSSAOIntensity, bq.fSSAOIntensity);
	copy(F::SSAO_POWER, q.fSSAOPower, bq.fSSAOPower);
	copy(F::SSAO_FADE, q.fSSAODistanceFade, bq.fSSAODistanceFade);
	copy(F::BLOOM_ENABLED, q.bBloomEnabled, bq.bBloomEnabled);
	copy(F::BLOOM_THRESHOLD, q.fBloomThreshold, bq.fBloomThreshold);
	copy(F::BLOOM_KNEE, q.fBloomSoftKnee, bq.fBloomSoftKnee);
	copy(F::BLOOM_INTENSITY, q.fBloomIntensity, bq.fBloomIntensity);
	copy(F::BLOOM_SCATTER, q.fBloomScatter, bq.fBloomScatter);
	copy(F::FXAA_ENABLED, q.bFXAAEnabled, bq.bFXAAEnabled);
	copy(F::FXAA_BLEND, q.fFXAASubpixel, bq.fFXAASubpixel);
	copy(F::FXAA_EDGE, q.fFXAAEdgeThreshold, bq.fFXAAEdgeThreshold);
	copy(F::FXAA_EDGE_MIN, q.fFXAAEdgeThresholdMin, bq.fFXAAEdgeThresholdMin);
	copy(F::EXPOSURE, q.fExposure, bq.fExposure);
	copy(F::GAMMA, q.fGamma, bq.fGamma);
	copy(F::DESATURATION, q.fSceneDesaturation, bq.fSceneDesaturation);
	copy(F::SSAO_SAMPLES, q.iSSAOSampleCount, bq.iSSAOSampleCount);
	copy(F::SSGI_ENABLED, q.bSSGIEnabled, bq.bSSGIEnabled);
	copy(F::SSGI_HALF_RESOLUTION, q.bSSGIHalfResolution, bq.bSSGIHalfResolution);
	copy(F::SSGI_STRENGTH, q.fSSGIStrength, bq.fSSGIStrength);
	copy(F::SSGI_RADIUS, q.fSSGIRadius, bq.fSSGIRadius);
	copy(F::SSGI_SAMPLES, q.iSSGISampleCount, bq.iSSGISampleCount);
	copy(F::SSR_ENABLED, q.bSSREnabled, bq.bSSREnabled);
	copy(F::SSR_STRENGTH, q.fSSRStrength, bq.fSSRStrength);
	copy(F::SSR_DISTANCE, q.fSSRMaxDistance, bq.fSSRMaxDistance);
	copy(F::SSR_THICKNESS, q.fSSRThickness, bq.fSSRThickness);
	copy(F::SSR_STEPS, q.iSSRStepCount, bq.iSSRStepCount);
	copy(F::TEXTURE_MIN_MIP, q.iTextureMinMip, bq.iTextureMinMip);
	copy(F::HORIZON_AO_ENABLED, q.bHorizonAOEnabled, bq.bHorizonAOEnabled);
	copy(F::SSR_REFINEMENT_ENABLED, q.bSSRRefinementEnabled, bq.bSSRRefinementEnabled);
	copy(F::SSR_ROUGHNESS_FILTER_ENABLED, q.bSSRRoughnessFilterEnabled, bq.bSSRRoughnessFilterEnabled);
	copy(F::DOF_ENABLED, q.bDepthOfFieldEnabled, bq.bDepthOfFieldEnabled);
	copy(F::DOF_FOCUS_DISTANCE, q.fDepthOfFieldFocusDistance, bq.fDepthOfFieldFocusDistance);
	copy(F::DOF_FOCUS_RANGE, q.fDepthOfFieldFocusRange, bq.fDepthOfFieldFocusRange);
	copy(F::DOF_MAX_BLUR, q.fDepthOfFieldMaxBlurPixels, bq.fDepthOfFieldMaxBlurPixels);
	copy(F::CAMERA_MOTION_BLUR_ENABLED, q.bCameraMotionBlurEnabled, bq.bCameraMotionBlurEnabled);
	copy(F::CAMERA_MOTION_BLUR_SHUTTER, q.fCameraMotionBlurShutterFraction, bq.fCameraMotionBlurShutterFraction);
	copy(F::CAMERA_MOTION_BLUR_MAX_PIXELS, q.fCameraMotionBlurMaxPixels, bq.fCameraMotionBlurMaxPixels);
	copy(F::LUT_ENABLED, q.SourcePostProcess.LutLayers, bq.SourcePostProcess.LutLayers);
	copy(F::SOURCE_POST_PROCESS, q.SourcePostProcess.bEnabled, bq.SourcePostProcess.bEnabled);
	// 판단 1. Tone 실험의 세 숫자만 복원해 같은 SourcePostProcess의 LUT와 grading 입력을 보존한다.
	copy(F::SOURCE_TONE_SCALE, q.SourcePostProcess.fToneScale, bq.SourcePostProcess.fToneScale);
	copy(F::SOURCE_TONE_RANGE, q.SourcePostProcess.fToneRange, bq.SourcePostProcess.fToneRange);
	copy(F::SOURCE_TONE_TOE, q.SourcePostProcess.fToneToe, bq.SourcePostProcess.fToneToe);

	if (shadowNormalized)
	{
		MergeExperimentShadowAux(bs, appliedShadow, shadow);
	}

	copy(F::SHADOW_ENABLED, shadow.Settings.bEnabled, bs.Settings.bEnabled);
	copy(F::SHADOW_STRENGTH, shadow.Settings.fStrength, bs.Settings.fStrength);
	copy(F::PCF_RADIUS, shadow.Settings.iPCFFilterRadius, bs.Settings.iPCFFilterRadius);
	copy(F::FOG_ENABLED, fog.bEnabled, bf.bEnabled);
	copy(F::FOG_DENSITY, fog.fDensity, bf.fDensity);
	MergeExperimentMaterial(fields, bm, material, appliedMaterial, normalized);
}

static constexpr size_t OptimizationFirst = static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::OPT_FRUSTUM);
static constexpr size_t OptimizationEnd = static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::OPT_PARTICLE_WORKERS) + 1u;
static constexpr auto OptimizationMask = RenderingExperimentRange(OptimizationFirst, OptimizationEnd);

// 대표 호출 위치 · CRenderingProfileService::Read_ExperimentValues
// 렌더 최적화 설정의 개별 옵션을 벤치마크에서 비교 가능한 필드별 값으로 옮긴다.
static RENDERING_EXPERIMENT_VALUES Read_OptimizationValues(
	const RENDER_OPTIMIZATION_SETTINGS& render, const MAP_VISIBILITY_SETTINGS& visibility)
{
	RENDERING_EXPERIMENT_VALUES result;
	using F = RENDERING_EXPERIMENT_FIELD;
	const auto set = [&](F field, bool value)
	{
		result.values[static_cast<size_t>(field)] = double(value);
	};

	set(F::OPT_FRUSTUM, render.FrustumEnabled);
	set(F::OPT_OCCLUSION, visibility.OcclusionEnabled);
	set(F::OPT_DISTANCE, visibility.DistanceEnabled);
	set(F::OPT_MESH_LOD, render.MeshLodEnabled);
	set(F::OPT_MAP_INSTANCING, render.MapInstancingEnabled);
	set(F::OPT_IDENTICAL_BATCH, render.IdenticalBatchEnabled);
	set(F::OPT_LIGHTING_BANK, render.LightingBankEnabled);
	set(F::OPT_SHADOW_CACHE, render.StaticShadowCacheEnabled);
	set(F::OPT_NPC_POSE_REUSE, render.NpcPoseReuseEnabled);
	set(F::OPT_PARTICLE_ROOT_CACHE, render.ParticleRootCacheEnabled);
	set(F::OPT_MAP_WORKERS, visibility.ParallelPreparationEnabled);
	set(F::OPT_PARTICLE_WORKERS, render.ParticleWorkersEnabled);

	return result;
}

// 대표 호출 위치 · CRenderingProfileService::Apply_OptimizationPreview
// game.Apply_RenderOptimizationSettings에 render를 인자로 전달한다.
static bool CommitOptimizationValues(
	const RENDERING_EXPERIMENT_VALUES& values, RENDERING_EXPERIMENT_MASK fields, string& status)
{
	// 판단 1. changed에 target != value 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
	if (!fields)
	{
		return true;
	}

	auto& game = CGameInstance::Get();

	const auto oldRender = game.Get_RenderOptimizationSettings();
	const auto oldVisibility = game.Get_MapVisibilitySettings();
	auto render = oldRender;
	auto visibility = oldVisibility;
	bool renderChanged = false, visibilityChanged = false;
	using F = RENDERING_EXPERIMENT_FIELD;
	const auto copy = [&](F field, bool_t& target, bool& changed)
	{
		if (!(fields & RenderingExperimentBit(field)))
		{
			return;
		}

		const bool_t value = values.values[static_cast<size_t>(field)] != 0;
		changed |= target != value;
		target = value;
	};

	copy(F::OPT_FRUSTUM, render.FrustumEnabled, renderChanged);
	copy(F::OPT_OCCLUSION, visibility.OcclusionEnabled, visibilityChanged);
	copy(F::OPT_DISTANCE, visibility.DistanceEnabled, visibilityChanged);
	copy(F::OPT_MESH_LOD, render.MeshLodEnabled, renderChanged);
	copy(F::OPT_MAP_INSTANCING, render.MapInstancingEnabled, renderChanged);
	copy(F::OPT_IDENTICAL_BATCH, render.IdenticalBatchEnabled, renderChanged);
	copy(F::OPT_LIGHTING_BANK, render.LightingBankEnabled, renderChanged);
	copy(F::OPT_SHADOW_CACHE, render.StaticShadowCacheEnabled, renderChanged);
	copy(F::OPT_NPC_POSE_REUSE, render.NpcPoseReuseEnabled, renderChanged);
	copy(F::OPT_PARTICLE_ROOT_CACHE, render.ParticleRootCacheEnabled, renderChanged);
	copy(F::OPT_MAP_WORKERS, visibility.ParallelPreparationEnabled, visibilityChanged);
	copy(F::OPT_PARTICLE_WORKERS, render.ParticleWorkersEnabled, renderChanged);

	if (renderChanged && FAILED(game.Apply_RenderOptimizationSettings(render)))
	{
		status = "Optimization change rejected; previous settings retained.";
		return false;
	}

	if (visibilityChanged && FAILED(game.Apply_MapVisibilitySettings(visibility)))
	{
		const bool restored = !renderChanged || SUCCEEDED(game.Apply_RenderOptimizationSettings(oldRender));
		status = restored ? "Visibility change rejected; optimization change rolled back."
						  : "Visibility change rejected and optimization rollback failed; restore is still required.";
		return false;
	}

	return true;
}

// 대표 호출 위치 · CRenderingProfileService::Set_ExperimentPreview
static string ExperimentVideoIdentity()
{
	// 판단 1. 사용자 비디오 설정을 정해진 순서·형식으로 직렬화해 실험 조건이 같은지 비교할 식별 문자열을 만든다.
	const auto& settings = CUserSettings::Get().Get_Settings();

	ostringstream stream;
	stream.imbue(locale::classic());
	stream << setprecision(9);
	stream << settings.Display.width << ' ' << settings.Display.height << ' '
		   << static_cast<int>(settings.Display.mode);

	for (const auto& [name, value] : settings.Values)
	{
		stream << ' ' << quoted(name) << ' ' << value;
	}

	return stream.str();
}

// 호출 위치 · CRenderingProfileService::Validate_ExperimentValues
// 렌더링 실험에서 조정·비교하는 각 필드의 키와 표시 메타데이터 목록을 반환한다.
const array<RENDERING_EXPERIMENT_FIELD_INFO, RENDERING_EXPERIMENT_FIELD_COUNT>& CRenderingProfileService::
	Experiment_Fields()
{
	static const array<RENDERING_EXPERIMENT_FIELD_INFO, RENDERING_EXPERIMENT_FIELD_COUNT> fields{
		{{"quality.ssao.enabled", 0, 1, 1, true},
		 {"quality.ssao.radius", .01, 8, .01, false},
		 {"quality.ssao.bias", 0, 1, .001, false},
		 {"quality.ssao.intensity", 0, 4, .01, false},
		 {"quality.ssao.power", .1, 8, .01, false},
		 {"quality.ssao.fade", 1, 1000, .25, false},
		 {"quality.bloom.enabled", 0, 1, 1, true},
		 {"quality.bloom.threshold", 0, 64, .01, false},
		 {"quality.bloom.knee", 0, 1, .01, false},
		 {"quality.bloom.intensity", 0, 16, .01, false},
		 {"quality.bloom.scatter", .25, 4, .01, false},
		 {"quality.fxaa.enabled", 0, 1, 1, true},
		 {"quality.fxaa.blend", 0, 1, .01, false},
		 {"quality.fxaa.edge", .0312, .333, .001, false},
		 {"quality.fxaa.edgeMin", .0156, .0833, .001, false},
		 {"quality.exposure", .01, 32, .01, false},
		 {"quality.gamma", 1, 3, .005, false},
		 {"shadow.enabled", 0, 1, 1, true},
		 {"shadow.strength", 0, 1, .01, false},
		 {"fog.enabled", 0, 1, 1, true},
		 {"fog.density", 0, 10, .001, false},
		 {"quality.lut.enabled", 0, 1, 1, true},
		 {"quality.desaturation", 0, 1, .01, false},
		 {"quality.ssao.samples", 4, 12, 4, false},
		 {"shadow.pcfRadius", 0, 2, 1, false},
		 {"material.pbr.diffuse", 0, 4, .01, false},
		 {"material.pbr.specular", 0, 4, .01, false},
		 {"material.pbr.baked", 0, 4, .01, false},
		 {"material.pbr.environment", 0, 4, .01, false},
		 {"material.pbr.cube", 0, 4, .01, false},
		 {"material.pbr.normal", 0, 4, .01, false},
		 {"material.pbr.roughnessOffset", -1, 1, .01, false},
		 {"quality.ssgi.enabled", 0, 1, 1, true},
		 {"quality.ssgi.strength", 0, 2, .01, false},
		 {"quality.ssgi.radius", .1, 20, .05, false},
		 {"quality.ssgi.samples", 4, 16, 4, false},
		 {"quality.ssr.enabled", 0, 1, 1, true},
		 {"quality.ssr.strength", 0, 2, .01, false},
		 {"quality.ssr.distance", .1, 100, .1, false},
		 {"quality.ssr.thickness", .01, 2, .01, false},
		 {"quality.ssr.steps", 16, 64, 16, false},
		 {"environment.sourcePbrIndirect.enabled", 0, 1, 1, true},
		 {"quality.sourcePostProcess.enabled", 0, 1, 1, true},
		 {"material.sourceMaterials.enabled", 0, 1, 1, true},
		 {"quality.ssgi.halfResolution", 0, 1, 1, true},
		 {"quality.texture.minMip", 0, 3, 1, false},
		 {"quality.ao.horizonEnabled", 0, 1, 1, true},
		 {"quality.ssr.refinementEnabled", 0, 1, 1, true},
		 {"quality.ssr.roughnessFilterEnabled", 0, 1, 1, true},
		 {"optimization.frustum.enabled", 0, 1, 1, true},
		 {"optimization.occlusion.enabled", 0, 1, 1, true},
		 {"optimization.distance.enabled", 0, 1, 1, true},
		 {"optimization.meshLod.enabled", 0, 1, 1, true},
		 {"optimization.mapInstancing.enabled", 0, 1, 1, true},
		 {"optimization.identicalBatch.enabled", 0, 1, 1, true},
		 {"optimization.lightingBank.enabled", 0, 1, 1, true},
		 {"optimization.staticShadowCache.enabled", 0, 1, 1, true},
		 {"optimization.npcPoseReuse.enabled", 0, 1, 1, true},
		 {"optimization.particleRootCache.enabled", 0, 1, 1, true},
		 {"optimization.mapWorkers.enabled", 0, 1, 1, true},
		 {"optimization.particleWorkers.enabled", 0, 1, 1, true},
		 {"quality.dof.enabled", 0, 1, 1, true},
		 {"quality.dof.focusDistance", 0.1, 1000, 0.1, false},
		 {"quality.dof.focusRange", 0.1, 1000, 0.1, false},
		 {"quality.dof.maxBlurPixels", 0, 32, 0.25, false},
		 {"quality.cameraMotionBlur.enabled", 0, 1, 1, true},
		 {"quality.cameraMotionBlur.shutterFraction", 0, 1, 0.01, false},
		 {"quality.cameraMotionBlur.maxPixels", 0, 64, 0.25, false},
		 {"quality.sourcePostProcess.toneScale", 0.000001, 64, 0.01, false},
		 {"quality.sourcePostProcess.toneRange", 0.000001, 128, 0.01, false},
		 {"quality.sourcePostProcess.toneToe", 0, 1, 0.01, false},
		 {"material.map.rnmStrength", 0, 4, 0.01, false},
		 {"material.pbr.shBlend", 0, 1, 0.01, false},
		 {"material.pbr.brdfBlend", 0, 1, 0.01, false},
		 {"material.pbr.hemisphereStrength", 0, 4, 0.01, false},
		 {"material.source.normalStrength", 0, 4, 0.01, false}}};

	return fields;
}

// 대표 호출 위치 · RenderingBenchmark.cpp의 ComparisonConditions
RENDERING_EXPERIMENT_VALUES CRenderingProfileService::Read_ExperimentValues()
{
	const auto& game = CGameInstance::Get();

	const auto& q = game.Get_RenderQualitySettings();
	const auto& s = game.Get_ShadowLightDesc().Settings;
	const auto& f = game.Get_HeightFogSettings();
	const auto& material = game.Get_MaterialRenderSettings();
	const auto p =
		material.MapPBR.Is_Active(game.Get_CurrentLevelID()) ? material.MapPBR : MAP_PBR_COMPARISON_SETTINGS{};
	RENDERING_EXPERIMENT_VALUES result;
	result.values = {
		{double(q.bSSAOEnabled),
		 q.fSSAORadius,
		 q.fSSAOBias,
		 q.fSSAOIntensity,
		 q.fSSAOPower,
		 q.fSSAODistanceFade,
		 double(q.bBloomEnabled),
		 q.fBloomThreshold,
		 q.fBloomSoftKnee,
		 q.fBloomIntensity,
		 q.fBloomScatter,
		 double(q.bFXAAEnabled),
		 q.fFXAASubpixel,
		 q.fFXAAEdgeThreshold,
		 q.fFXAAEdgeThresholdMin,
		 q.fExposure,
		 q.fGamma,
		 double(s.bEnabled),
		 s.fStrength,
		 double(f.bEnabled),
		 f.fDensity,
		 double(!q.SourcePostProcess.LutLayers.empty()),
		 q.fSceneDesaturation,
		 double(q.iSSAOSampleCount),
		 double(s.iPCFFilterRadius),
		 p.vContributionScale.x,
		 p.vContributionScale.y,
		 p.vContributionScale.z,
		 p.vContributionScale.w,
		 p.fCubeDiffuseScale,
		 p.vSurfaceParameters.x,
		 p.vSurfaceParameters.y,
		 double(q.bSSGIEnabled),
		 q.fSSGIStrength,
		 q.fSSGIRadius,
		 double(q.iSSGISampleCount),
		 double(q.bSSREnabled),
		 q.fSSRStrength,
		 q.fSSRMaxDistance,
		 q.fSSRThickness,
		 double(q.iSSRStepCount),
		 double(game.Get_RenderEnvironment().bUseSourcePBRIndirect),
		 double(q.SourcePostProcess.bEnabled),
		 double(material.bUseSourceMaterials),
		 double(q.bSSGIHalfResolution),
		 double(q.iTextureMinMip),
		 double(q.bHorizonAOEnabled),
		 double(q.bSSRRefinementEnabled),
		 double(q.bSSRRoughnessFilterEnabled)}};
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::DOF_ENABLED)] = double(q.bDepthOfFieldEnabled);
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::DOF_FOCUS_DISTANCE)] =
		double(q.fDepthOfFieldFocusDistance);
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::DOF_FOCUS_RANGE)] = double(q.fDepthOfFieldFocusRange);
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::DOF_MAX_BLUR)] = double(q.fDepthOfFieldMaxBlurPixels);
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::CAMERA_MOTION_BLUR_ENABLED)] =
		double(q.bCameraMotionBlurEnabled);
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::CAMERA_MOTION_BLUR_SHUTTER)] =
		double(q.fCameraMotionBlurShutterFraction);
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::CAMERA_MOTION_BLUR_MAX_PIXELS)] =
		double(q.fCameraMotionBlurMaxPixels);
	// UI의 A/B와 기록은 저작값 대신 현재 렌더러가 소비하는 source tone 입력을 읽는다.
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_TONE_SCALE)] =
		double(q.SourcePostProcess.fToneScale);
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_TONE_RANGE)] =
		double(q.SourcePostProcess.fToneRange);
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_TONE_TOE)] =
		double(q.SourcePostProcess.fToneToe);
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::MAP_RNM_STRENGTH)] = p.vLightingComparison.x;
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::PBR_SH_BLEND)] = p.vLightingComparison.y;
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::PBR_BRDF_BLEND)] = p.vLightingComparison.z;
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::PBR_HEMISPHERE_STRENGTH)] = p.vLightingComparison.w;
	result.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_NORMAL_STRENGTH)] = p.fSourceNormalScale;

	const auto optimization =
		Read_OptimizationValues(game.Get_RenderOptimizationSettings(), game.Get_MapVisibilitySettings());

	for (size_t i = OptimizationFirst; i < OptimizationEnd; ++i)
	{
		result.values[i] = optimization.values[i];
	}

	return result;
}

// 대표 호출 위치 · RenderingBenchmark.cpp의 BuildTechniquePair
// 입력 숫자를 내림값과 비교해 소수 부분이 있는지 확인한다. 정수 조건을 통과한 값만 이후 처리에 사용한다.
bool_t CRenderingProfileService::Validate_ExperimentValues(const RENDERING_EXPERIMENT_VALUES& values, string& status)
{
	const auto& fields = Experiment_Fields();

	for (size_t i = 0; i < fields.size(); ++i)
	{
		const auto value = values.values[i];
		const auto& field = fields[i];

		// The public limits are floats; compare at the same precision as renderer validation.
		// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!isfinite(value) || static_cast<float>(value) < static_cast<float>(field.minimum) ||
			static_cast<float>(value) > static_cast<float>(field.maximum) ||
			(field.boolean && value != 0.0 && value != 1.0))
		{
			status = string("Invalid experiment value: ") + field.id;
			return false;
		}
	}

	const auto value = [&](RENDERING_EXPERIMENT_FIELD f)
	{
		return values.values[static_cast<size_t>(f)];
	};
	const double minMip = value(RENDERING_EXPERIMENT_FIELD::TEXTURE_MIN_MIP);

	if (std::floor(minMip) != minMip)
	{
		status = "Texture minimum mip must be an integer in 0..3.";
		return false;
	}

	const double samples = value(RENDERING_EXPERIMENT_FIELD::SSAO_SAMPLES),
				 radius = value(RENDERING_EXPERIMENT_FIELD::PCF_RADIUS);

	if ((samples != 4 && samples != 8 && samples != 12) || (radius != 0 && radius != 1 && radius != 2))
	{
		status = "SSAO samples must be 4/8/12 and PCF radius must be 0/1/2.";
		return false;
	}

	const double giSamples = value(RENDERING_EXPERIMENT_FIELD::SSGI_SAMPLES),
				 ssrSteps = value(RENDERING_EXPERIMENT_FIELD::SSR_STEPS);

	if ((giSamples != 4 && giSamples != 8 && giSamples != 16) || (ssrSteps != 16 && ssrSteps != 32 && ssrSteps != 64))
	{
		status = "SSGI samples must be 4/8/16 and SSR steps must be 16/32/64.";
		return false;
	}

	if (value(RENDERING_EXPERIMENT_FIELD::SSAO_BIAS) >= value(RENDERING_EXPERIMENT_FIELD::SSAO_RADIUS) ||
		value(RENDERING_EXPERIMENT_FIELD::SSAO_FADE) < value(RENDERING_EXPERIMENT_FIELD::SSAO_RADIUS))
	{
		status = "SSAO requires bias < radius <= distance fade.";
		return false;
	}

	return true;
}

// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Prepare_Recipe
// Validate_ExperimentValues(values, status) 검사를 통과하지 못한 경우 false를 반환한다. values 값을 m_ExperimentValues에 기록한다. 입력 values와 status를 Validate_ExperimentValues에 전달한다.
bool_t CRenderingProfileService::Set_ExperimentPreview(
	const RENDERING_EXPERIMENT_VALUES& values, RENDERING_EXPERIMENT_MASK fields, string& status)
{
	constexpr auto validMask = RenderingExperimentAllFields();

	if (fields & ~validMask)
	{
		status = "Unknown experiment field mask.";
		return false;
	}

	// 판단 1. RenderingExperimentRange 호출은 Validate_ExperimentValues 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을
	// 모두 끝낸 것으로 처리할 수 없다.
	if (!Validate_ExperimentValues(values, status))
	{
		return false;
	}

	if ((fields & RenderingExperimentBit(RENDERING_EXPERIMENT_FIELD::SHADOW_STRENGTH)) &&
		values.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SHADOW_ENABLED)] == 0 &&
		static_cast<float>(values.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SHADOW_STRENGTH)]) !=
			SHADOW_SETTINGS{}.fStrength)
	{
		status = "Shadow OFF normalizes strength; enable shadows to compare a nondefault strength.";
		return false;
	}

	if (!Get_ActiveProfile() || !Is_EnvironmentSettled())
	{
		status = "Wait for an active scene and its region transition to settle.";
		return false;
	}

	const auto pbrMask = RenderingExperimentRange(
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::PBR_DIFFUSE),
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::ROUGHNESS_OFFSET) + 1u) |
						 RenderingExperimentRange(
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::MAP_RNM_STRENGTH),
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_NORMAL_STRENGTH) + 1u);

	// A stage may explicitly select the fallback while staging dormant PBR inputs.
	// Without that selector, inspect the underlying owner rather than our prior preview.
	const bool sourceMaterials =
		(m_bExperimentApplied ? m_ExperimentBaseMaterial : CGameInstance::Get().Get_MaterialRenderSettings())
			.bUseSourceMaterials;

	if ((fields & (pbrMask | RenderingExperimentBit(RENDERING_EXPERIMENT_FIELD::SOURCE_PBR_INDIRECT))) &&
		!(fields & RenderingExperimentBit(RENDERING_EXPERIMENT_FIELD::SOURCE_MATERIALS)) && !sourceMaterials)
	{
		status = "PBR contribution and source indirect comparison require recovered source materials.";
		return false;
	}

	if ((fields & RenderingExperimentBit(RENDERING_EXPERIMENT_FIELD::LUT_ENABLED)) &&
		values.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::LUT_ENABLED)] != 0)
	{
		const auto& source =
			(m_bExperimentApplied ? m_ExperimentBaseQuality : CGameInstance::Get().Get_RenderQualitySettings())
				.SourcePostProcess;

		const bool sourceEnabled =
			(fields & RenderingExperimentBit(RENDERING_EXPERIMENT_FIELD::SOURCE_POST_PROCESS))
				? values.values[static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_POST_PROCESS)] != 0
				: source.bEnabled;

		if (!sourceEnabled || source.LutLayers.empty())
		{
			status = "LUT ON is unsupported: this scene has no enabled authored LUT input.";
			return false;
		}
	}

	if (!m_bExperimentActive)
	{
		m_iExperimentProfileGeneration = m_iProfileGeneration;
		m_iExperimentLevel = CGameInstance::Get().Get_CurrentLevelID();
		m_strExperimentRegion = m_strAppliedEnvironmentRegion;
		m_strExperimentVideo = ExperimentVideoIdentity();
		m_ExperimentBaseShadow = CGameInstance::Get().Get_ShadowLightDesc();
	}

	m_ExperimentValues = values;
	m_iExperimentFields = fields;
	m_bExperimentActive = true;
	++m_iExperimentGeneration;
	m_strExperimentStatus = status = "Session values staged for the next complete frame. Authored data is unchanged.";

	return true;
}

// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Cancel_Capture
// m_iExperimentFields를 0로 되돌린다.
bool_t CRenderingProfileService::Clear_ExperimentPreview(string& status)
{
	// 판단 1. 실험과 최적화 미리보기의 원래 설정을 모두 복구한 뒤에만 실험 종료를 기록한다. 실패하면 여기서 활성 표시와
	// 세대를 지우지 않아 다시 복구할 수 있다.
	if (!Restore_ExperimentPreview(status) || !Restore_OptimizationPreview(status))
	{
		return false;
	}

	if (m_bExperimentActive)
	{
		++m_iExperimentGeneration;
	}

	m_bExperimentActive = false;
	m_iExperimentFields = 0;
	status = m_strExperimentStatus = "Session experiment ended; underlying scene restored.";

	return true;
}

bool_t CRenderingProfileService::Set_ComparisonOptions(const RENDERING_COMPARISON_OPTIONS& options)
{
	// 판단 1. 노출 배율을 포함한 비교 옵션의 허용 범위를 검증한 뒤에만 현재 비교 설정을 교체한다.
	if (!Is_FiniteRange(options.fExposureMultiplier, 0.5f, 2.f))
	{
		return false;
	}

	m_ComparisonOptions = options;

	return true;
}

// 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Update_CameraEnvironment
// status를 Apply_ExperimentPreview에 넘긴다.
bool_t CRenderingProfileService::Apply_CameraEnvironment(
	f32_t deltaSeconds,
	string& status,
	const bool_t suppressFog,
	const LIGHT_DESC* directionalOverride,
	const f32_t directionalBrightnessMultiplier,
	const float4_t* directionalColor,
	const PRESENTATION_FOG_TUNING* fogTuning)
{
	if (!Restore_ExperimentPreview(status))
	{
		return false;
	}

	// 판단 1. Apply_ExperimentPreview 호출은 Apply_CameraEnvironmentBase 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을
	// 모두 끝낸 것으로 처리할 수 없다.
	if (!Apply_CameraEnvironmentBase(
			deltaSeconds,
			status,
			suppressFog,
			directionalOverride,
			directionalBrightnessMultiplier,
			directionalColor,
			fogTuning))
	{
		return false;
	}

	return Apply_ExperimentPreview(status);
}

// 대표 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Apply_LevelRequest
// strProfileId를 키로 m_Catalog.Profiles에서 대응 항목을 찾는다.
bool_t CRenderingProfileService::Has_Profile(const string_view strProfileId) const
{
	return m_Catalog.Profiles.end() != m_Catalog.Profiles.find(strProfileId);
}

// 호출 위치 · CRenderingProfileService::Apply_CameraEnvironment
// directionalColor의 w·x·y 값을 입력으로 사용한다.
bool_t CRenderingProfileService::Apply_CameraEnvironmentBase(
	f32_t deltaSeconds,
	string& status,
	const bool_t suppressFog,
	const LIGHT_DESC* directionalOverride,
	const f32_t directionalBrightnessMultiplier,
	const float4_t* directionalColor,
	const PRESENTATION_FOG_TUNING* fogTuning)
{
	// Region transitions must sample the underlying scene, never last frame's
	// cinematic light/fog. Ending or cancelling a shot restores that same scene.
	if (!Restore_PresentationEnvironment(status) || !Apply_CameraRegionEnvironment(deltaSeconds, status))
	{
		return false;
	}

	// 판단 1. directionalBrightnessMultiplier가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(directionalBrightnessMultiplier) || directionalBrightnessMultiplier < 0.f ||
		directionalBrightnessMultiplier > 16.f)
	{
		status = "Presentation directional brightness is invalid.";
		return false;
	}

	if (directionalColor && (!std::isfinite(directionalColor->x) || !std::isfinite(directionalColor->y) ||
							 !std::isfinite(directionalColor->z) || !std::isfinite(directionalColor->w) ||
							 directionalColor->w < 0.f || directionalColor->w > 1.f))
	{
		status = "Presentation directional color is invalid.";
		return false;
	}

	const bool colorOverride = directionalColor && directionalColor->w > 0.f;

	if (!Get_ActiveProfile() || (!suppressFog && !directionalOverride && !colorOverride &&
								 directionalBrightnessMultiplier == 1.f && !m_ComparisonOptions.bActive))
	{
		return true;
	}

	auto& game = CGameInstance::Get();

	const auto fog = game.Get_HeightFogSettings();
	const auto& lights = game.Get_SceneLights();
	const bool_t compareLight = m_ComparisonOptions.bActive && !m_ComparisonOptions.bDirectionalEnabled;
	const bool_t overrideLight =
		directionalOverride || compareLight || colorOverride || directionalBrightnessMultiplier != 1.f;

	if (overrideLight && lights.size() != 1u)
	{
		status = "Presentation directional override requires one scene light.";
		return false;
	}

	auto presentationFog = fog;

	if (nullptr == fogTuning || !(fogTuning->fDensityScale > 0.f))
	{
		presentationFog.bEnabled = false;
	}
	else
	{
		// A tuned owner keeps the authored fog and only thins it, so the distance still
		// reads as air instead of cutting to a hard edge where the override begins.
		presentationFog.fDensity = fog.fDensity * fogTuning->fDensityScale;

		if (fogTuning->fStartDistanceMeters >= 0.f)
		{
			presentationFog.fStartDistance = fogTuning->fStartDistanceMeters;
		}

		if (fogTuning->fMaximumOpacity >= 0.f)
		{
			presentationFog.fMaximumOpacity = fogTuning->fMaximumOpacity;
		}

		if (!std::isfinite(presentationFog.fDensity) || !std::isfinite(presentationFog.fStartDistance) ||
			!std::isfinite(presentationFog.fMaximumOpacity))
		{
			status = "Presentation fog tuning is not finite; current scene preserved.";
			return false;
		}
	}

	if (suppressFog && FAILED(game.Apply_HeightFog(presentationFog)))
	{
		status = "Presentation fog override rejected; current scene preserved.";
		return false;
	}

	const auto light = overrideLight ? lights.front() : LIGHT_DESC{};
	auto desiredLight = directionalOverride ? *directionalOverride : light;

	if (colorOverride)
	{
		const float weight = directionalColor->w;

		for (float4_t* color : {&desiredLight.vDiffuse, &desiredLight.vSpecular})
		{
			color->x += (directionalColor->x - color->x) * weight;
			color->y += (directionalColor->y - color->y) * weight;
			color->z += (directionalColor->z - color->z) * weight;
		}
	}

	// The documented PROJECT_ADAPTER uses a unit scene-light baseline.
	// Restore_PresentationEnvironment above prevents per-frame compounding.
	desiredLight.vDiffuse.x *= directionalBrightnessMultiplier;
	desiredLight.vDiffuse.y *= directionalBrightnessMultiplier;
	desiredLight.vDiffuse.z *= directionalBrightnessMultiplier;
	desiredLight.vSpecular.x *= directionalBrightnessMultiplier;
	desiredLight.vSpecular.y *= directionalBrightnessMultiplier;
	desiredLight.vSpecular.z *= directionalBrightnessMultiplier;

	if (compareLight)
	{
		desiredLight.vDiffuse = {0.f, 0.f, 0.f, desiredLight.vDiffuse.w};
		desiredLight.vSpecular = {0.f, 0.f, 0.f, desiredLight.vSpecular.w};
	}

	if (overrideLight && FAILED(game.Add_Light(desiredLight)))
	{
		if (suppressFog)
		{
			game.Apply_HeightFog(fog);
		}

		status = "Presentation directional override rejected; current scene preserved.";
		return false;
	}

	const auto quality = game.Get_RenderQualitySettings();

	if (m_ComparisonOptions.bActive)
	{
		auto compared = quality;
		compared.fExposure = std::clamp(quality.fExposure * m_ComparisonOptions.fExposureMultiplier, 0.01f, 32.f);
		// FXAA is authored scene quality, including Mario's OFF override.
		// A comparison left open in another scene cannot replace that owner.
		compared.bFXAAEnabled = quality.bFXAAEnabled;
		compared.bBloomEnabled = m_ComparisonOptions.bBloomEnabled;

		if (!m_ComparisonOptions.bLutEnabled)
		{
			compared.SourcePostProcess.LutLayers.clear();
		}

		if (FAILED(game.Apply_RenderQualitySettings(compared)))
		{
			if (suppressFog)
			{
				game.Apply_HeightFog(fog);
			}

			if (overrideLight)
			{
				game.Add_Light(light);
			}

			status = "Rendering comparison rejected; authored scene preserved.";
			return false;
		}
	}

	m_PresentationBaseQuality = quality;
	m_bPresentationQualityOverride = m_ComparisonOptions.bActive;
	m_PresentationBaseFog = fog;
	m_PresentationBaseLight = light;
	m_bPresentationFogOverride = suppressFog;
	m_bPresentationLightOverride = overrideLight;

	return true;
}

// 대표 호출 위치 · CRenderingProfileService::Apply_CameraEnvironment
// m_bExperimentApplied 조건이 꺼진 경우 true를 반환한다. false 값을 m_bExperimentApplied에 기록한다. game.Apply_RenderQualitySettings에 restoredQuality를 인자로 전달한다.
bool_t CRenderingProfileService::Restore_ExperimentPreview(string& status)
{
	if (!m_bExperimentApplied)
	{
		return true;
	}

	auto& game = CGameInstance::Get();

	const auto quality = game.Get_RenderQualitySettings();
	const auto shadow = game.Get_ShadowLightDesc();
	const auto fog = game.Get_HeightFogSettings();
	const auto material = game.Get_MaterialRenderSettings();
	auto restoredQuality = quality;
	auto restoredShadow = shadow;
	auto restoredFog = fog;
	auto restoredMaterial = material;

	MergeExperimentBase(
		m_iExperimentAppliedFields,
		m_ExperimentBaseQuality,
		m_ExperimentBaseShadow,
		m_ExperimentBaseFog,
		m_ExperimentBaseMaterial,
		restoredQuality,
		restoredShadow,
		restoredFog,
		restoredMaterial,
		m_ExperimentAppliedMaterial,
		m_bExperimentNormalizedPbr,
		m_ExperimentAppliedShadow,
		m_bExperimentNormalizedShadow);

	// 판단 1. m_bExperimentApplied 갱신은 Apply_RenderQualitySettings 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두
	// 끝낸 것으로 처리할 수 없다.
	if (FAILED(game.Apply_RenderQualitySettings(restoredQuality)) || FAILED(game.Apply_Shadow_Light(restoredShadow)) ||
		FAILED(game.Apply_HeightFog(restoredFog)) || FAILED(game.Apply_MaterialRenderSettings(restoredMaterial)))
	{
		game.Apply_RenderQualitySettings(quality);
		game.Apply_Shadow_Light(shadow);
		game.Apply_HeightFog(fog);
		game.Apply_MaterialRenderSettings(material);
		status = m_strExperimentStatus = "Experiment restore failed; current renderer state retained.";
		return false;
	}

	if (m_iExperimentAppliedFields & RenderingExperimentBit(RENDERING_EXPERIMENT_FIELD::SOURCE_PBR_INDIRECT))
	{
		// Restore only our selector; current cube resources, SH and scene tuning
		// may have been updated by another owner since this frame began.
		auto environment = game.Get_RenderEnvironment();
		environment.bUseSourcePBRIndirect = m_bExperimentBaseSourcePBRIndirect;
		game.Commit_RenderEnvironment(environment);
	}

	m_bExperimentApplied = false;
	m_iExperimentAppliedFields = 0;

	return true;
}

// 호출 위치 · CRenderingProfileService::Apply_CameraEnvironment
bool_t CRenderingProfileService::Apply_ExperimentPreview(string& status)
{
	if (!m_bExperimentActive)
	{
		return Restore_OptimizationPreview(status);
	}

	if (m_iExperimentProfileGeneration != m_iProfileGeneration ||
		m_iExperimentLevel != CGameInstance::Get().Get_CurrentLevelID() ||
		m_strExperimentRegion != m_strAppliedEnvironmentRegion || m_strExperimentVideo != ExperimentVideoIdentity())
	{
		if (!Clear_ExperimentPreview(status))
		{
			return false;
		}

		m_strExperimentStatus = "Scene, region or user settings changed; experiment released.";
		return true;
	}

	// 판단 1. m_ExperimentBaseQuality 갱신은 Apply_OptimizationPreview 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두
	// 끝낸 것으로 처리할 수 없다.
	if (!Apply_OptimizationPreview(status))
	{
		return false;
	}

	if (!m_bExperimentActive)
	{
		return true;
	}

	// A flags-only comparison never applies quality/shadow/fog setters. This
	// preserves caches and avoids adding unrelated work to measured frames.
	if (!(m_iExperimentFields & ~OptimizationMask))
	{
		return true;
	}

	auto& game = CGameInstance::Get();

	m_ExperimentBaseQuality = game.Get_RenderQualitySettings();
	m_ExperimentBaseShadow = game.Get_ShadowLightDesc();
	m_ExperimentBaseFog = game.Get_HeightFogSettings();
	m_ExperimentBaseMaterial = game.Get_MaterialRenderSettings();

	auto q = m_ExperimentBaseQuality;
	auto s = m_ExperimentBaseShadow;
	auto f = m_ExperimentBaseFog;
	auto material = m_ExperimentBaseMaterial;
	auto environment = game.Get_RenderEnvironment();

	m_bExperimentBaseSourcePBRIndirect = environment.bUseSourcePBRIndirect;
	using F = RENDERING_EXPERIMENT_FIELD;
	const auto apply = [&](F field, auto& target)
	{
		if (m_iExperimentFields & RenderingExperimentBit(field))
		{
			target = static_cast<std::remove_reference_t<decltype(target)>>(
				m_ExperimentValues.values[static_cast<size_t>(field)]);
		}
	};

	apply(F::SSAO_ENABLED, q.bSSAOEnabled);
	apply(F::SSAO_RADIUS, q.fSSAORadius);
	apply(F::SSAO_BIAS, q.fSSAOBias);
	apply(F::SSAO_INTENSITY, q.fSSAOIntensity);
	apply(F::SSAO_POWER, q.fSSAOPower);
	apply(F::SSAO_FADE, q.fSSAODistanceFade);
	apply(F::BLOOM_ENABLED, q.bBloomEnabled);
	apply(F::BLOOM_THRESHOLD, q.fBloomThreshold);
	apply(F::BLOOM_KNEE, q.fBloomSoftKnee);
	apply(F::BLOOM_INTENSITY, q.fBloomIntensity);
	apply(F::BLOOM_SCATTER, q.fBloomScatter);
	apply(F::FXAA_ENABLED, q.bFXAAEnabled);
	apply(F::FXAA_BLEND, q.fFXAASubpixel);
	apply(F::FXAA_EDGE, q.fFXAAEdgeThreshold);
	apply(F::FXAA_EDGE_MIN, q.fFXAAEdgeThresholdMin);
	apply(F::EXPOSURE, q.fExposure);
	apply(F::GAMMA, q.fGamma);
	apply(F::SHADOW_ENABLED, s.Settings.bEnabled);
	apply(F::SHADOW_STRENGTH, s.Settings.fStrength);
	apply(F::SSAO_SAMPLES, q.iSSAOSampleCount);
	apply(F::PCF_RADIUS, s.Settings.iPCFFilterRadius);
	apply(F::SSGI_ENABLED, q.bSSGIEnabled);
	apply(F::SSGI_HALF_RESOLUTION, q.bSSGIHalfResolution);
	apply(F::SSGI_STRENGTH, q.fSSGIStrength);
	apply(F::SSGI_RADIUS, q.fSSGIRadius);
	apply(F::SSGI_SAMPLES, q.iSSGISampleCount);
	apply(F::SSR_ENABLED, q.bSSREnabled);
	apply(F::SSR_STRENGTH, q.fSSRStrength);
	apply(F::SSR_DISTANCE, q.fSSRMaxDistance);
	apply(F::SSR_THICKNESS, q.fSSRThickness);
	apply(F::SSR_STEPS, q.iSSRStepCount);
	apply(F::TEXTURE_MIN_MIP, q.iTextureMinMip);
	apply(F::HORIZON_AO_ENABLED, q.bHorizonAOEnabled);
	apply(F::SSR_REFINEMENT_ENABLED, q.bSSRRefinementEnabled);
	apply(F::SSR_ROUGHNESS_FILTER_ENABLED, q.bSSRRoughnessFilterEnabled);
	apply(F::DOF_ENABLED, q.bDepthOfFieldEnabled);
	apply(F::DOF_FOCUS_DISTANCE, q.fDepthOfFieldFocusDistance);
	apply(F::DOF_FOCUS_RANGE, q.fDepthOfFieldFocusRange);
	apply(F::DOF_MAX_BLUR, q.fDepthOfFieldMaxBlurPixels);
	apply(F::CAMERA_MOTION_BLUR_ENABLED, q.bCameraMotionBlurEnabled);
	apply(F::CAMERA_MOTION_BLUR_SHUTTER, q.fCameraMotionBlurShutterFraction);
	apply(F::CAMERA_MOTION_BLUR_MAX_PIXELS, q.fCameraMotionBlurMaxPixels);
	apply(F::FOG_ENABLED, f.bEnabled);
	apply(F::FOG_DENSITY, f.fDensity);
	apply(F::DESATURATION, q.fSceneDesaturation);
	apply(F::SOURCE_POST_PROCESS, q.SourcePostProcess.bEnabled);
	// 기존 Renderer의 PackSourceToneCurve와 tone pass가 다음 완성 프레임에서 이 입력을 소비한다.
	apply(F::SOURCE_TONE_SCALE, q.SourcePostProcess.fToneScale);
	apply(F::SOURCE_TONE_RANGE, q.SourcePostProcess.fToneRange);
	apply(F::SOURCE_TONE_TOE, q.SourcePostProcess.fToneToe);
	apply(F::SOURCE_PBR_INDIRECT, environment.bUseSourcePBRIndirect);
	apply(F::SOURCE_MATERIALS, material.bUseSourceMaterials);

	if ((m_iExperimentFields & RenderingExperimentBit(F::LUT_ENABLED)) &&
		!m_ExperimentValues.values[static_cast<size_t>(F::LUT_ENABLED)])
	{
		q.SourcePostProcess.LutLayers.clear();
	}

	const auto pbrMask = RenderingExperimentRange(
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::PBR_DIFFUSE),
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::ROUGHNESS_OFFSET) + 1u) |
						 RenderingExperimentRange(
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::MAP_RNM_STRENGTH),
							 static_cast<size_t>(RENDERING_EXPERIMENT_FIELD::SOURCE_NORMAL_STRENGTH) + 1u);

	if (m_iExperimentFields & pbrMask)
	{
		if (!material.MapPBR.Is_Active(game.Get_CurrentLevelID()))
		{
			material.MapPBR = {};
		}

		material.MapPBR.bEnabled = true;
		material.MapPBR.iLevel = game.Get_CurrentLevelID();
		auto& p = material.MapPBR;

		apply(F::PBR_DIFFUSE, p.vContributionScale.x);
		apply(F::PBR_SPECULAR, p.vContributionScale.y);
		apply(F::PBR_BAKED, p.vContributionScale.z);
		apply(F::PBR_ENVIRONMENT, p.vContributionScale.w);
		apply(F::PBR_CUBE, p.fCubeDiffuseScale);
		apply(F::NORMAL_STRENGTH, p.vSurfaceParameters.x);
		apply(F::ROUGHNESS_OFFSET, p.vSurfaceParameters.y);
		apply(F::SOURCE_NORMAL_STRENGTH, p.fSourceNormalScale);
		apply(F::MAP_RNM_STRENGTH, p.vLightingComparison.x);
		apply(F::PBR_SH_BLEND, p.vLightingComparison.y);
		apply(F::PBR_BRDF_BLEND, p.vLightingComparison.z);
		apply(F::PBR_HEMISPHERE_STRENGTH, p.vLightingComparison.w);
	}

	// Record the base first so any later failure rolls back all successful steps.
	m_bExperimentApplied = true;
	m_iExperimentAppliedFields = m_iExperimentFields & ~OptimizationMask;
	m_ExperimentAppliedMaterial = material;
	m_ExperimentAppliedShadow = s;
	m_bExperimentNormalizedShadow =
		!s.Settings.bEnabled &&
		(m_iExperimentFields & (RenderingExperimentBit(F::SHADOW_ENABLED) | RenderingExperimentBit(F::SHADOW_STRENGTH) |
								RenderingExperimentBit(F::PCF_RADIUS)));

	if (m_bExperimentNormalizedShadow)
	{
		m_ExperimentAppliedShadow = {};
		m_ExperimentAppliedShadow.Settings.iPCFFilterRadius = s.Settings.iPCFFilterRadius;
	}

	m_bExperimentNormalizedPbr =
		(m_iExperimentFields & pbrMask) && !m_ExperimentBaseMaterial.MapPBR.Is_Active(game.Get_CurrentLevelID());

	if (FAILED(game.Apply_RenderQualitySettings(q)) || FAILED(game.Apply_Shadow_Light(s)) ||
		FAILED(game.Apply_HeightFog(f)) || FAILED(game.Apply_MaterialRenderSettings(material)))
	{
		string restoreStatus;
		const bool restored = Clear_ExperimentPreview(restoreStatus);
		status = m_strExperimentStatus = restored ? "Experiment rejected; previous scene restored." : restoreStatus;
		return false;
	}

	// This existing commit cannot reject. Publish the selector only after all
	// fallible renderer changes have succeeded, keeping rollback atomic.
	if (m_iExperimentFields & RenderingExperimentBit(F::SOURCE_PBR_INDIRECT))
	{
		game.Commit_RenderEnvironment(environment);
	}

	return true;
}

// 호출 위치 · CRenderingProfileService::Apply_ExperimentPreview
// 입력 status와 next를 CommitOptimizationValues에 전달한다.
bool_t CRenderingProfileService::Apply_OptimizationPreview(string& status)
{
	const auto& game = CGameInstance::Get();

	const auto current =
		Read_OptimizationValues(game.Get_RenderOptimizationSettings(), game.Get_MapVisibilitySettings());

	for (size_t i = OptimizationFirst; i < OptimizationEnd; ++i)
	{
		if ((m_iOptimizationOwnedFields & (RenderingExperimentBit(static_cast<RENDERING_EXPERIMENT_FIELD>(i)))) &&
			current.values[i] != m_OptimizationLastApplied.values[i])
		{
			if (!Clear_ExperimentPreview(status))
			{
				return false;
			}

			status = m_strExperimentStatus =
				"Optimization changed by another owner; comparison released and newer values preserved.";
			return true;
		}
	}

	const auto nextFields = m_iExperimentFields & OptimizationMask;
	auto base = m_OptimizationBase;
	auto next = current;

	for (size_t i = OptimizationFirst; i < OptimizationEnd; ++i)
	{
		const auto bit = RenderingExperimentBit(static_cast<RENDERING_EXPERIMENT_FIELD>(i));

		// 판단 1. m_iOptimizationOwnedFields에 nextFields 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
		if (nextFields & bit)
		{
			if (!(m_iOptimizationOwnedFields & bit))
			{
				base.values[i] = current.values[i];
			}

			next.values[i] = m_ExperimentValues.values[i];
		}
		else if (m_iOptimizationOwnedFields & bit)
		{
			next.values[i] = base.values[i];
		}
	}

	if (!CommitOptimizationValues(next, m_iOptimizationOwnedFields | nextFields, status))
	{
		// Retain a restore receipt even if the second setter AND rollback fail.
		// Unchanged newly owned fields simply restore to their identical base.
		m_OptimizationBase = base;
		m_OptimizationLastApplied =
			Read_OptimizationValues(game.Get_RenderOptimizationSettings(), game.Get_MapVisibilitySettings());
		m_iOptimizationOwnedFields |= nextFields;
		m_strExperimentStatus = status;
		return false;
	}

	m_OptimizationBase = base;
	m_OptimizationLastApplied = next;
	m_iOptimizationOwnedFields = nextFields;

	return true;
}

// 대표 호출 위치 · CRenderingProfileService::Apply_ExperimentPreview
bool_t CRenderingProfileService::Restore_OptimizationPreview(string& status)
{
	if (!m_iOptimizationOwnedFields)
	{
		return true;
	}

	const auto& game = CGameInstance::Get();

	auto restored = Read_OptimizationValues(game.Get_RenderOptimizationSettings(), game.Get_MapVisibilitySettings());

	for (size_t i = OptimizationFirst; i < OptimizationEnd; ++i)
	{
		// A different owner can change an option during the experiment. Never
		// overwrite that newer value while restoring the fields still ours.
		// 판단 1. m_iOptimizationOwnedFields 조건이 꺼진 경우 true를 반환한다. 입력 status와 restored, m_iOptimizationOwnedFields를 CommitOptimizationValues에 전달한다.
		if ((m_iOptimizationOwnedFields & (RenderingExperimentBit(static_cast<RENDERING_EXPERIMENT_FIELD>(i)))) &&
			restored.values[i] == m_OptimizationLastApplied.values[i])
		{
			restored.values[i] = m_OptimizationBase.values[i];
		}
	}

	if (!CommitOptimizationValues(restored, m_iOptimizationOwnedFields, status))
	{
		m_strExperimentStatus = status;
		return false;
	}

	m_iOptimizationOwnedFields = 0;

	return true;
}

// 호출 위치 · CRenderingProfileService::Commit_Resolved
// m_iExperimentFields를 0로 되돌린다.
void CRenderingProfileService::Release_ExperimentForProfileCommit()
{
	// Profile commit already transactionally replaced quality/shadow/fog and
	// merged only experiment-owned material fields into the latest material.
	m_bExperimentActive = m_bExperimentApplied = false;
	m_iExperimentAppliedFields = m_iExperimentFields = 0;
	++m_iProfileGeneration;
	++m_iExperimentGeneration;
	string restoreStatus;

	if (!Restore_OptimizationPreview(restoreStatus))
	{
		// Keep owned fields for a later retry; the successfully committed new
		// profile must not be undone by a stale quality overlay.
		m_strExperimentStatus = "Scene owner changed; optimization restore pending: " + restoreStatus;
		return;
	}

	m_strExperimentStatus = "Scene owner changed; the new profile remains active.";
}

// 호출 위치 · CRenderingProfileService::Apply_CameraEnvironmentBase
// 해당 검증에서 처리를 중단할 때 status에 “Environment frame delta is invalid; existing scene preserved.”를 기록하고 해당 요청을 종료한다.
bool_t CRenderingProfileService::Apply_CameraRegionEnvironment(f32_t deltaSeconds, string& status)
{
	const auto* profile = Get_ActiveProfile();

	// 판단 1. profile의 멤버 EnvironmentRegions에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!profile || profile->EnvironmentRegions.empty())
	{
		return true;
	}

	if (!Is_FiniteRange(deltaSeconds, 0.f, 60.f))
	{
		status = "Environment frame delta is invalid; existing scene preserved.";
		return false;
	}

	const auto* camera = CGameInstance::Get().Get_CamPosition();

	// 판단 2. camera->x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!camera || !isfinite(camera->x) || !isfinite(camera->y) || !isfinite(camera->z))
	{
		status = "Environment region camera is invalid; existing scene preserved.";
		return false;
	}

	const SCENE_ENVIRONMENT_REGION* selected = nullptr;
	float selectedVolume = FLT_MAX;

	for (const auto& region : profile->EnvironmentRegions)
	{
		const auto& a = region.vBoundsMinimum;
		const auto& b = region.vBoundsMaximum;

		if (camera->x < a.x || camera->x > b.x || camera->y < a.y || camera->y > b.y || camera->z < a.z ||
			camera->z > b.z)
		{
			continue;
		}

		if (any_of(
				region.Planes.begin(),
				region.Planes.end(),
				[camera](const auto& p)
				{
					return p.x * camera->x + p.y * camera->y + p.z * camera->z + p.w > .001f;
				}))
		{
			continue;
		}

		const float volume = (b.x - a.x) * (b.y - a.y) * (b.z - a.z);

		if (!selected || region.fPriority > selected->fPriority ||
			(region.fPriority == selected->fPriority && volume < selectedVolume))
		{
			selected = &region;
			selectedVolume = volume;
		}
	}

	const string regionId = profile->strProfileId + ":" + (selected ? selected->strRegionId : "base");
	const auto previousFog = CGameInstance::Get().Get_HeightFogSettings();

	const auto previousQuality = CGameInstance::Get().Get_RenderQualitySettings();

	const auto& lights = CGameInstance::Get().Get_SceneLights();

	const bool changedRegion = regionId != m_strAppliedEnvironmentRegion;

	if (!changedRegion && m_fEnvironmentElapsed >= m_fEnvironmentDuration)
	{
		return true;
	}

	// Stage transition state as well as GPU inputs: a rejected frame must retry
	// from the same committed source and elapsed time.
	const auto fromFog = changedRegion ? previousFog : m_EnvironmentFogFrom;
	const auto fromLight = changedRegion ? (lights.empty() ? profile->Light : lights.front()) : m_EnvironmentLightFrom;
	const auto fromQuality = changedRegion ? previousQuality : m_EnvironmentQualityFrom;
	const float duration =
		changedRegion ? (selected ? selected->fBlendTimeIn : m_fEnvironmentExitDuration) : m_fEnvironmentDuration;
	const float elapsed = min(duration, (changedRegion ? 0.f : m_fEnvironmentElapsed) + deltaSeconds);
	const float blend = duration > 0.f ? elapsed / duration : 1.f;
	const auto mix = [blend](float a, float b)
	{
		return a + (b - a) * blend;
	};
	const auto mixColor = [&mix](const float4_t& a, const float4_t& b)
	{
		return float4_t(mix(a.x, b.x), mix(a.y, b.y), mix(a.z, b.z), mix(a.w, b.w));
	};
	auto fog = selected ? selected->Fog : profile->Fog;
	// The authored scene switch gates region fog without replacing its values.
	// Re-enabling the profile resolves the same region density and height.
	fog.bEnabled = profile->Fog.bEnabled && fog.bEnabled;

	const auto& from = fromFog;
	fog.vColor = mixColor(from.vColor, fog.vColor);
	fog.vInscatteringColor = mixColor(from.vInscatteringColor, fog.vInscatteringColor);
	fog.fDensity = mix(from.fDensity, fog.fDensity);
	fog.fHeightFalloff = mix(from.fHeightFalloff, fog.fHeightFalloff);
	fog.fTopHeight = mix(from.fTopHeight, fog.fTopHeight);
	fog.fStartDistance = mix(from.fStartDistance, fog.fStartDistance);
	fog.fMaximumOpacity = mix(from.fMaximumOpacity, fog.fMaximumOpacity);
	fog.vFogLightDirection.w = mix(from.vFogLightDirection.w, fog.vFogLightDirection.w);

	auto light = profile->Light;

	if (selected)
	{
		light.vDiffuse = selected->vDirectionalColor;
		light.vAmbient = selected->vAmbientColor;

		if (selected->bHasReceiver)
		{
			light.eReceiver = selected->eReceiver;
		}

		if (selected->bHasSourceCharacterAmbient)
		{
			light.vSourceCharacterAmbient = selected->vSourceCharacterAmbient;
		}

		if (selected->bHasSpecularColor)
		{
			light.vSpecular = selected->vSpecularColor;
		}
	}

	light.vDiffuse = mixColor(fromLight.vDiffuse, light.vDiffuse);
	light.vAmbient = mixColor(fromLight.vAmbient, light.vAmbient);
	light.vSourceCharacterAmbient = mixColor(fromLight.vSourceCharacterAmbient, light.vSourceCharacterAmbient);
	light.vSpecular = mixColor(fromLight.vSpecular, light.vSpecular);

	// Regions can retain a complete authored quality baseline, then apply their
	// source postprocess inputs. Leaving a region resolves from the active
	// profile again, so repeated transitions never accumulate adjustments.
	const bool hasRegionPostProcess = any_of(
		profile->EnvironmentRegions.begin(),
		profile->EnvironmentRegions.end(),
		[](const auto& region)
		{
			return region.bHasPostProcess || region.bHasQualityOverride;
		});
	const bool hasRegionQuality = any_of(
		profile->EnvironmentRegions.begin(),
		profile->EnvironmentRegions.end(),
		[](const auto& region)
		{
			return region.bHasQualityOverride;
		});
	auto quality = m_EffectiveQuality;

	if (selected && selected->bHasQualityOverride)
	{
		quality = selected->QualityOverride;
		quality.fExposure *= profile->fExposureMultiplier;
		quality.fBloomIntensity *= profile->fBloomIntensityMultiplier;
		CUserSettings::Get().Apply_Video(quality);
	}

	if (selected && selected->bHasPostProcess)
	{
		quality.fBloomThreshold = selected->fBloomThreshold;
		quality.fBloomIntensity = selected->fBloomIntensity * profile->fBloomIntensityMultiplier;
		quality.vBloomTint = selected->vBloomTint;
		quality.fSceneDesaturation = selected->fSceneDesaturation;

		if (selected->bHasSourcePostProcess)
		{
			quality.SourcePostProcess = selected->SourcePostProcess;
		}
	}

	if (hasRegionQuality)
	{
		quality.fExposure = mix(fromQuality.fExposure, quality.fExposure);
		quality.fGamma = mix(fromQuality.fGamma, quality.fGamma);
		quality.fWhitePoint = mix(fromQuality.fWhitePoint, quality.fWhitePoint);
	}

	quality.fBloomThreshold = mix(fromQuality.fBloomThreshold, quality.fBloomThreshold);
	quality.fBloomIntensity = mix(fromQuality.fBloomIntensity, quality.fBloomIntensity);
	quality.vBloomTint = mixColor(fromQuality.vBloomTint, quality.vBloomTint);
	quality.fSceneDesaturation = mix(fromQuality.fSceneDesaturation, quality.fSceneDesaturation);
	quality.SourcePostProcess =
		Blend_SourcePostProcess(fromQuality.SourcePostProcess, quality.SourcePostProcess, blend);

	if (hasRegionPostProcess && FAILED(CGameInstance::Get().Apply_RenderQualitySettings(quality)))
	{
		status = "Environment region postprocess rejected; existing scene preserved.";
		return false;
	}

	if (FAILED(CGameInstance::Get().Apply_HeightFog(fog)))
	{
		if (hasRegionPostProcess)
		{
			CGameInstance::Get().Apply_RenderQualitySettings(previousQuality);
		}

		status = "Environment region fog rejected; existing scene preserved.";
		return false;
	}

	if (FAILED(CGameInstance::Get().Add_Light(light)))
	{
		CGameInstance::Get().Apply_HeightFog(previousFog);

		if (hasRegionPostProcess)
		{
			CGameInstance::Get().Apply_RenderQualitySettings(previousQuality);
		}

		status = "Environment region light rejected; existing scene preserved.";
		return false;
	}

	m_EnvironmentFogFrom = fromFog;
	m_EnvironmentLightFrom = fromLight;
	m_EnvironmentQualityFrom = fromQuality;
	m_fEnvironmentDuration = duration;

	if (changedRegion)
	{
		m_fEnvironmentExitDuration = selected ? selected->fBlendTimeOut : 1.f;
	}

	m_strAppliedEnvironmentRegion = regionId;
	m_fEnvironmentElapsed = elapsed;

	return true;
}

// 호출 위치 · CRenderingProfileService::Apply_CameraEnvironmentBase
// false 값을 m_bPresentationQualityOverride에 기록한다. game.Apply_RenderQualitySettings에 m_PresentationBaseQuality를 인자로 전달한다.
bool_t CRenderingProfileService::Restore_PresentationEnvironment(string& status)
{
	auto& game = CGameInstance::Get();

	const auto previousFog = game.Get_HeightFogSettings();
	const auto previousQuality = game.Get_RenderQualitySettings();

	// 판단 1. m_bPresentationFogOverride 갱신은 Apply_RenderQualitySettings 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두
	// 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (m_bPresentationQualityOverride && FAILED(game.Apply_RenderQualitySettings(m_PresentationBaseQuality)))
	{
		status = "Presentation quality restore rejected; current scene preserved.";
		return false;
	}

	// 판단 2. m_bPresentationFogOverride 갱신에 필요한 m_bPresentationFogOverride의 조건을 먼저 확인한다.
	// m_bPresentationFogOverride && FAILED(game.Apply_HeightFog(m_PresentationBaseFog))인 경우에는 false를
	// 반환한다.
	if (m_bPresentationFogOverride && FAILED(game.Apply_HeightFog(m_PresentationBaseFog)))
	{
		if (m_bPresentationQualityOverride)
		{
			game.Apply_RenderQualitySettings(previousQuality);
		}

		status = "Presentation fog restore rejected; current scene preserved.";
		return false;
	}

	if (m_bPresentationLightOverride && FAILED(game.Add_Light(m_PresentationBaseLight)))
	{
		if (m_bPresentationFogOverride)
		{
			game.Apply_HeightFog(previousFog);
		}

		if (m_bPresentationQualityOverride)
		{
			game.Apply_RenderQualitySettings(previousQuality);
		}

		status = "Presentation light restore rejected; current scene preserved.";
		return false;
	}

	m_bPresentationFogOverride = m_bPresentationLightOverride = m_bPresentationQualityOverride = false;

	return true;
}

// 호출 위치 · CRenderingProfileService::Activate_Profile
// m_strLevelQualityProfileId를 Get_ProfileQuality에 전달해 얻은 결과를 반환한다.
const RENDER_QUALITY_SETTINGS& CRenderingProfileService::Get_ActiveLevelQuality() const
{
	return Get_ProfileQuality(m_strLevelQualityProfileId);
}

vector<string> CRenderingProfileService::Collect_ProfileIds() const
{
	vector<string> ids;

	// 판단 1. m_Catalog.Profiles에는 개별 적용 대상이 들어 있다. ids.push_back 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& [id, profile] : m_Catalog.Profiles)
	{
		ids.push_back(id);
	}

	return ids;
}

// 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Apply_LevelRequest
bool_t CRenderingProfileService::Activate_LevelProfile(string_view strProfileId, string& strOutStatus)
{
	// 판단 1. 요청한 레벨 품질 프로필을 활성화하고 적용 실패 시 이전 소유 프로필 상태를 복구하는 경로를 처리한다.
	const string previousOwner = m_strLevelQualityProfileId;

	m_strLevelQualityProfileId = string(strProfileId);

	if (Activate_Profile(strProfileId, strOutStatus))
	{
		Clear_ComparisonOptions();
		return true;
	}

	m_strLevelQualityProfileId = previousOwner;

	return false;
}

// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// m_Catalog.Profiles.end() 값이 profile와 같은 경우 false를 반환한다. 입력 strOutStatus와 effective를 Commit_Resolved에 전달한다.
bool_t CRenderingProfileService::Activate_Profile(const string_view strProfileId, string& strOutStatus)
{
	const auto profile = m_Catalog.Profiles.find(strProfileId);

	// 판단 1. m_Catalog.Profiles의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (m_Catalog.Profiles.end() == profile)
	{
		strOutStatus = "Unknown scene rendering profile: " + string(strProfileId);
		return false;
	}

	RENDER_QUALITY_SETTINGS effective{};

	if (!Resolve_EffectiveQuality(Get_ActiveLevelQuality(), profile->second, effective, strOutStatus) ||
		!Commit_Resolved(profile->second, effective, strOutStatus))
	{
		return false;
	}

	m_strActiveProfileId = profile->first;
	m_EffectiveQuality = effective;
	strOutStatus = "Activated scene rendering profile: " + profile->first;

	return true;
}

// 대표 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Open
// m_strActiveProfileId를 키로 m_Catalog.Profiles에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const SCENE_RENDERING_PROFILE* CRenderingProfileService::Get_ActiveProfile() const
{
	const auto profile = m_Catalog.Profiles.find(m_strActiveProfileId);

	return m_Catalog.Profiles.end() == profile ? nullptr : &profile->second;
}

// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// m_Catalog.Profiles에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const SCENE_RENDERING_PROFILE* CRenderingProfileService::Find_Profile(string_view id) const
{
	const auto it = m_Catalog.Profiles.find(id);

	return it == m_Catalog.Profiles.end() ? nullptr : &it->second;
}

// 호출 위치 · CRenderingProfileService::Get_ActiveLevelQuality
// profile && profile->bHasQualityOverride 조건을 만족하는 경우 profile->QualityOverride를 반환한다. 그 밖에는 m_Catalog.GlobalQuality를 반환한다.
const RENDER_QUALITY_SETTINGS& CRenderingProfileService::Get_ProfileQuality(string_view id) const
{
	const auto* profile = Find_Profile(id);

	return profile && profile->bHasQualityOverride ? profile->QualityOverride : m_Catalog.GlobalQuality;
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// Has_Profile(profile.strProfileId) 검사를 통과하지 못한 경우 false를 반환한다. 입력 profile와 status를 Apply_ActiveProfile에 전달한다.
bool_t CRenderingProfileService::Update_Profile(const SCENE_RENDERING_PROFILE& profile, string& status)
{
	if (!Has_Profile(profile.strProfileId))
	{
		status = "Unknown selected profile.";
		return false;
	}

	if (profile.strProfileId == m_strActiveProfileId)
	{
		return Apply_ActiveProfile(profile, status);
	}

	RENDER_QUALITY_SETTINGS effective{};

	// 판단 1. Resolve_EffectiveQuality도 effective를 사용하므로 먼저 Resolve_EffectiveQuality의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Resolve_EffectiveQuality(m_Catalog.GlobalQuality, profile, effective, status))
	{
		return false;
	}

	if (profile.strProfileId == m_strLevelQualityProfileId)
	{
		const auto* active = Get_ActiveProfile();
		const auto& quality = profile.bHasQualityOverride ? profile.QualityOverride : m_Catalog.GlobalQuality;

		if (active && (!Resolve_EffectiveQuality(quality, *active, effective, status) ||
					   !Commit_Resolved(*active, effective, status)))
		{
			return false;
		}

		m_EffectiveQuality = effective;
	}

	m_Catalog.Profiles[profile.strProfileId] = profile;
	status = "Selected profile updated: " + profile.strProfileId;

	return true;
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightingWorkbench
// Is_DisplayName(copy.strDisplayName) 검사를 통과하지 못한 경우 false를 반환한다. m_Catalog.Profiles에 copy.strProfileId를 첫 인자로 넘겨 항목을 생성한다. 입력 sourceId를 Find_Profile에 전달한다.
bool_t CRenderingProfileService::Duplicate_Profile(
	string_view sourceId, string_view newId, string& status, string_view displayName)
{
	const auto* source = Find_Profile(sourceId);

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!source || !Is_StableId(string(newId)) || Has_Profile(newId) ||
		m_Catalog.Profiles.size() >= MAXIMUM_PROFILE_COUNT)
	{
		status = "Duplicate requires an existing source and a unique stable profile ID (maximum 32).";
		return false;
	}

	SCENE_RENDERING_PROFILE copy = *source;
	copy.strProfileId = string(newId);
	copy.strDisplayName = string(displayName);

	if (!Is_DisplayName(copy.strDisplayName))
	{
		status = "Display name must contain at most 256 valid UTF-8 bytes without NUL.";
		return false;
	}

	// A new scene mood inherits the owning Level quality instead of freezing its current base.
	copy.bHasQualityOverride = false;
	m_Catalog.Profiles.emplace(copy.strProfileId, copy);
	status = "Profile duplicated: " + copy.strProfileId;

	return true;
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// it 값이 m_Catalog.Profiles.end()와 같은 경우 false를 반환한다. m_Catalog.Profiles에서 it에 해당하는 항목을 제거한다.
bool_t CRenderingProfileService::Delete_Profile(string_view id, string& status)
{
	static constexpr const char* required[] = {
		"scene.loading.neutral.v1",
		"scene.lobby.neutral.v1",
		"scene.character-select.warm-high-key.v1",
		"scene.bern.neutral-day.v1",
		"scene.valtan.cool-low-key.v1",
		"scene.development.neutral.v1",
		"scene.koukusaydon.g1.base.v1",
		"scene.maharaka.source-day.v1"};

	if (id == m_strActiveProfileId || id == m_strLevelQualityProfileId ||
		find(begin(required), end(required), id) != end(required) ||
		find(m_ProtectedProfileIds.begin(), m_ProtectedProfileIds.end(), id) != m_ProtectedProfileIds.end())
	{
		status = "The active, Level base, or Composition-referenced profile cannot be deleted.";
		return false;
	}

	const auto it = m_Catalog.Profiles.find(id);

	// 판단 1. m_Catalog.Profiles의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (it == m_Catalog.Profiles.end())
	{
		status = "Unknown profile.";
		return false;
	}

	m_Catalog.Profiles.erase(it);
	status = "Profile deleted from authoring; Save and Publish to persist.";

	return true;
}

// 호출 위치 · CompositionResourceInventory.cpp의 CompositionResourceInventory::Refresh_Presentation
// ids를 m_ProtectedProfileIds에 저장해 이 객체의 다음 처리에서도 사용한다.
void CRenderingProfileService::Protect_ProfileIds(const vector<string>& ids)
{
	m_ProtectedProfileIds = ids;
}

// Validate_GlobalQuality에서 Quality, strOutStatus를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CRenderingProfileService::Apply_GlobalQuality(const RENDER_QUALITY_SETTINGS& Quality, string& strOutStatus)
{
	// 판단 1. Apply_RenderQualitySettings도 Quality를 사용하므로 먼저 Validate_GlobalQuality의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Validate_GlobalQuality(Quality, strOutStatus))
	{
		return false;
	}

	const SCENE_RENDERING_PROFILE* pProfile = Get_ActiveProfile();

	if (nullptr == pProfile)
	{
		if (FAILED(CGameInstance::Get().Apply_RenderQualitySettings(Quality)))
		{
			strOutStatus = "Global rendering settings were rejected; active state preserved.";
			return false;
		}

		m_Catalog.GlobalQuality = Quality;
		m_EffectiveQuality = Quality;
		strOutStatus = "Global technical quality applied.";
		return true;
	}

	RENDER_QUALITY_SETTINGS effective{};

	if (!Resolve_EffectiveQuality(
			(Find_Profile(m_strLevelQualityProfileId) && Find_Profile(m_strLevelQualityProfileId)->bHasQualityOverride
				 ? Get_ActiveLevelQuality()
				 : Quality),
			*pProfile,
			effective,
			strOutStatus) ||
		!Commit_Resolved(*pProfile, effective, strOutStatus))
	{
		return false;
	}

	m_Catalog.GlobalQuality = Quality;
	m_EffectiveQuality = effective;
	strOutStatus = "Global technical quality applied without scene multiplier drift.";

	return true;
}

// 호출 위치 · CRenderingProfileService::Update_Profile
// 입력 Profile와 effective, strOutStatus를 Commit_Resolved에 전달한다.
bool_t CRenderingProfileService::Apply_ActiveProfile(const SCENE_RENDERING_PROFILE& Profile, string& strOutStatus)
{
	// 판단 1. Commit_Resolved도 Profile를 사용하므로 먼저 Validate_Profile의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (Profile.strProfileId != m_strActiveProfileId || !Validate_Profile(Profile, strOutStatus))
	{
		if (Profile.strProfileId != m_strActiveProfileId)
		{
			strOutStatus = "Active profile ID cannot be renamed by the workbench.";
		}

		return false;
	}

	RENDER_QUALITY_SETTINGS effective{};

	if (!Resolve_EffectiveQuality(Get_ActiveLevelQuality(), Profile, effective, strOutStatus) ||
		!Commit_Resolved(Profile, effective, strOutStatus))
	{
		return false;
	}

	m_Catalog.Profiles[Profile.strProfileId] = Profile;
	m_EffectiveQuality = effective;
	strOutStatus = "Active scene profile applied.";

	return true;
}

// 대표 호출 위치 · CRenderingProfileService::Load_Runtime
// root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "revision", "globalQuality"도 각 필드 형식에 맞춰 읽는다.
bool_t CRenderingProfileService::Parse_Catalog(const filesystem::path& Path, CATALOG& OutCatalog, string& strOutStatus)
{
	ifstream input(Path, ios::binary);

	if (!input)
	{
		strOutStatus = "Rendering profile catalog is missing: " + Path.string();
		return false;
	}

	const string text{istreambuf_iterator<char>(input), istreambuf_iterator<char>()};
	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Has_ExactFields도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError))
	{
		strOutStatus = "Rendering profile JSON rejected: " + parseError;
		return false;
	}

	if (!Has_ExactFields(root, {"schema", "formatVersion", "revision", "globalQuality", "profiles"}))
	{
		strOutStatus = "Rendering profile root has missing or unsupported fields.";
		return false;
	}

	const DATA_JSON_VALUE* pSchema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pVersion = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* pRevision = Required(root, "revision", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* pGlobal = Required(root, "globalQuality", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* pProfiles = Required(root, "profiles", DATA_JSON_TYPE::ARRAY);

	if (nullptr == pSchema || "lostark.rendering-profiles" != pSchema->Get_String() || nullptr == pVersion ||
		1.0 != pVersion->Get_Number() || nullptr == pRevision || !isfinite(pRevision->Get_Number()) ||
		pRevision->Get_Number() != floor(pRevision->Get_Number()) || pRevision->Get_Number() < 1.0 ||
		pRevision->Get_Number() > static_cast<double>(UINT32_MAX) || nullptr == pGlobal || nullptr == pProfiles ||
		pProfiles->Get_Array().empty() || pProfiles->Get_Array().size() > MAXIMUM_PROFILE_COUNT)
	{
		strOutStatus = "Rendering profile schema/version/revision/count is invalid.";
		return false;
	}

	CATALOG staged;
	staged.iRevision = static_cast<uint32_t>(pRevision->Get_Number());

	if (!Parse_Quality(*pGlobal, staged.GlobalQuality, strOutStatus))
	{
		return false;
	}

	// 판단 2. pProfiles->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : pProfiles->Get_Array())
	{
		if (!Has_ExactFields(
				value,
				{"profileId", "exposureMultiplier", "bloomIntensityMultiplier", "light", "shadow", "fog"},
				{"displayName", "qualityOverride", "mapLightIntensityMultiplier", "environment", "environmentRegions"}))
		{
			strOutStatus = "Scene profile has missing or unsupported fields.";
			return false;
		}

		const DATA_JSON_VALUE* pId = Required(value, "profileId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pLight = Required(value, "light", DATA_JSON_TYPE::OBJECT);
		const DATA_JSON_VALUE* pShadow = Required(value, "shadow", DATA_JSON_TYPE::OBJECT);
		const DATA_JSON_VALUE* pFog = Required(value, "fog", DATA_JSON_TYPE::OBJECT);
		SCENE_RENDERING_PROFILE profile;

		if (const DATA_JSON_VALUE* environment = value.Find("environment"))
		{
			const auto* cube = Required(*environment, "cubeTexture", DATA_JSON_TYPE::STRING);

			// 판단 2-1. cube의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!Has_ExactFields(
					*environment,
					{"cubeTexture", "color", "rotationIntensity"},
					{"cubeDiffuse", "useSourcePBRIndirect"}) ||
				!cube || !Is_EnvironmentAssetId(cube->Get_String()) ||
				!Read_Float4(*environment, "color", profile.vEnvironmentColor) ||
				!Read_Float4(*environment, "rotationIntensity", profile.vEnvironmentRotationIntensity))
			{
				strOutStatus = "Scene environment requires a relative DDS cube, color and rotationIntensity.";
				return false;
			}

			profile.strEnvironmentCubeAssetId = cube->Get_String();

			if (environment->Find("useSourcePBRIndirect"))
			{
				const auto* sourceIndirect = Required(*environment, "useSourcePBRIndirect", DATA_JSON_TYPE::BOOLEAN);

				// 판단 2-2. sourceIndirect의 멤버 Get_Boolean에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
				if (!sourceIndirect)
				{
					strOutStatus = "useSourcePBRIndirect must be a boolean.";
					return false;
				}

				profile.bHasSourcePBRIndirect = true;
				profile.bUseSourcePBRIndirect = sourceIndirect->Get_Boolean();
			}

			if (const auto* diffuse = environment->Find("cubeDiffuse"))
			{
				const auto* model = Required(*diffuse, "model", DATA_JSON_TYPE::STRING);
				const auto* rows = Required(*diffuse, "packedSH", DATA_JSON_TYPE::ARRAY);

				if (!Has_ExactFields(*diffuse, {"model", "intensity", "packedSH"}) || !model ||
					model->Get_String() != "RGBM6_LAMBERT_SH3" || !rows ||
					rows->Get_Array().size() != profile.EnvironmentDiffuseSH.size() ||
					!Read_Float(*diffuse, "intensity", 0.f, 4.f, profile.fEnvironmentDiffuseIntensity))
				{
					strOutStatus =
						"cubeDiffuse requires RGBM6_LAMBERT_SH3, finite intensity [0,4] and seven packed SH rows.";
					return false;
				}

				for (size_t rowIndex = 0u; rowIndex < profile.EnvironmentDiffuseSH.size(); ++rowIndex)
				{
					const auto& row = rows->Get_Array()[rowIndex];

					// 판단 2-3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 row의 JSON 형식을 먼저 확인한다.
					if (!row.Is_Array() || row.Get_Array().size() != 4u)
					{
						strOutStatus = "cubeDiffuse packedSH requires seven float4 rows.";
						return false;
					}

					f32_t components[4]{};

					for (size_t component = 0u; component < size(components); ++component)
					{
						const auto& number = row.Get_Array()[component];

						if (!number.Is_Number() || !isfinite(number.Get_Number()) || number.Get_Number() < -64.0 ||
							number.Get_Number() > 64.0 ||
							(rowIndex == 6u && component == 3u && number.Get_Number() != 0.0))
						{
							strOutStatus = "cubeDiffuse packedSH must be finite in [-64,64] with final reserved w=0.";
							return false;
						}

						components[component] = static_cast<f32_t>(number.Get_Number());
					}

					profile.EnvironmentDiffuseSH[rowIndex] =
						float4_t(components[0], components[1], components[2], components[3]);
				}

				profile.bHasEnvironmentDiffuse = true;
			}
		}

		if (value.Find("mapLightIntensityMultiplier") &&
			!Read_Float(value, "mapLightIntensityMultiplier", 0.f, 4.f, profile.fMapLightIntensityMultiplier))
		{
			strOutStatus = "Scene profile mapLightIntensityMultiplier must be a finite number in [0, 4].";
			return false;
		}

		if (const DATA_JSON_VALUE* pQuality = value.Find("qualityOverride"))
		{
			if (!Parse_Quality(*pQuality, profile.QualityOverride, strOutStatus))
			{
				return false;
			}

			profile.bHasQualityOverride = true;
		}

		// 실패 조건 1. 프로필의 조명 ID와 필수 하위 객체가 있어야 한다.
		// 실패 조건 2. 안개 등 하위 설정이 정확한 필드 구조를 갖추었는지 확인한 뒤 세부 수치를 읽는다.
		if (nullptr == pId || nullptr == pLight || nullptr == pShadow || nullptr == pFog ||
			!Has_ExactFields(
				*pLight,
				{"type", "direction", "diffuse", "ambient", "specular"},
				{"sourceCharacterAmbient", "receiver"}) ||
			!Has_ExactFields(
				*pShadow,
				{"enabled",
				 "focus",
				 "distance",
				 "orthographicWidth",
				 "orthographicHeight",
				 "near",
				 "far",
				 "depthBias",
				 "normalBias",
				 "strength"},
				{"dynamicBakedStrength"}) ||
			!Has_ExactFields(
				*pFog,
				{"enabled",
				 "color",
				 "density",
				 "heightFalloff",
				 "topHeight",
				 "startDistance",
				 "maximumOpacity",
				 "driftSpeed",
				 "driftHeightAmplitude",
				 "driftDensityAmplitude",
				 "coveragePercent",
				 "windDirectionX",
				 "windDirectionZ",
				 "windSpeed",
				 "patchScale",
				 "patchSoftness"},
				{"sourceExponential"}))
		{
			strOutStatus = "Scene profile light contract is invalid.";
			return false;
		}

		if (const auto* receiver = pLight->Find("receiver"))
		{
			if (!receiver->Is_String())
			{
				strOutStatus = "Scene light receiver is invalid.";
				return false;
			}

			const auto& name = receiver->Get_String();

			if (name == "ALL")
			{
				profile.Light.eReceiver = LIGHT_RECEIVER::ALL;
			}
			else if (name == "SOURCE_CHARACTER")
			{
				profile.Light.eReceiver = LIGHT_RECEIVER::SOURCE_CHARACTER;
			}
			else if (name == "UNBAKED")
			{
				profile.Light.eReceiver = LIGHT_RECEIVER::UNBAKED;
			}
			else
			{
				strOutStatus = "Scene light receiver is invalid.";
				return false;
			}
		}

		if (pLight->Find("sourceCharacterAmbient") &&
			!Read_Float4(*pLight, "sourceCharacterAmbient", profile.Light.vSourceCharacterAmbient))
		{
			strOutStatus = "Invalid source-character ambient colour.";
			return false;
		}

		profile.strProfileId = pId->Get_String();

		if (const DATA_JSON_VALUE* name = value.Find("displayName"))
		{
			if (!name->Is_String() || name->Get_String().empty() || !Is_DisplayName(name->Get_String()))
			{
				strOutStatus = "Scene profile displayName must contain 1 to 256 valid UTF-8 bytes without NUL.";
				return false;
			}

			profile.strDisplayName = name->Get_String();
		}

		const DATA_JSON_VALUE* pType = Required(*pLight, "type", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pShadowEnabled = Required(*pShadow, "enabled", DATA_JSON_TYPE::BOOLEAN);
		const DATA_JSON_VALUE* pFogEnabled = Required(*pFog, "enabled", DATA_JSON_TYPE::BOOLEAN);

		// 실패 조건 1. 조명 종류·방향·색 등 렌더 입력은 올바른 타입과 수치 범위를 만족해야 한다.
		// 실패 조건 2. 관련 배율·안개 보정값까지 유효해야 하나의 장면 프로필로 채택한다.
		if (nullptr == pType || "directional" != pType->Get_String() || nullptr == pShadowEnabled ||
			!Read_Float(value, "exposureMultiplier", 0.1f, 4.f, profile.fExposureMultiplier) ||
			!Read_Float(value, "bloomIntensityMultiplier", 0.f, 4.f, profile.fBloomIntensityMultiplier) ||
			!Read_Float4(*pLight, "direction", profile.Light.vDirection) ||
			!Read_Float4(*pLight, "diffuse", profile.Light.vDiffuse) ||
			!Read_Float4(*pLight, "ambient", profile.Light.vAmbient) ||
			!Read_Float4(*pLight, "specular", profile.Light.vSpecular) ||
			!Read_Float3(*pShadow, "focus", profile.vShadowFocus) ||
			!Read_Float(*pShadow, "distance", 0.1f, 100000.f, profile.fShadowDistance) ||
			!Read_Float(*pShadow, "orthographicWidth", 0.1f, 10000.f, profile.ShadowSettings.fOrthographicWidth) ||
			!Read_Float(*pShadow, "orthographicHeight", 0.1f, 10000.f, profile.ShadowSettings.fOrthographicHeight) ||
			!Read_Float(*pShadow, "near", 0.0001f, 100000.f, profile.ShadowSettings.fNear) ||
			!Read_Float(*pShadow, "far", 0.0001f, 100000.f, profile.ShadowSettings.fFar) ||
			!Read_Float(*pShadow, "depthBias", 0.f, 0.05f, profile.ShadowSettings.fDepthBias) ||
			!Read_Float(*pShadow, "normalBias", 0.f, 10.f, profile.ShadowSettings.fNormalBias) ||
			!Read_Float(*pShadow, "strength", 0.f, 1.f, profile.ShadowSettings.fStrength) ||
			(pShadow->Find("dynamicBakedStrength") &&
			 !Read_Float(*pShadow, "dynamicBakedStrength", 0.f, 1.f, profile.ShadowSettings.fDynamicBakedStrength)) ||
			nullptr == pFogEnabled || !Read_Float4(*pFog, "color", profile.Fog.vColor) ||
			!Read_Float(*pFog, "density", 0.f, 8.f, profile.Fog.fDensity) ||
			!Read_Float(*pFog, "heightFalloff", 0.0001f, 4.f, profile.Fog.fHeightFalloff) ||
			!Read_Float(*pFog, "topHeight", -10000.f, 10000.f, profile.Fog.fTopHeight) ||
			!Read_Float(*pFog, "startDistance", 0.f, 100000.f, profile.Fog.fStartDistance) ||
			!Read_Float(*pFog, "maximumOpacity", 0.f, 1.f, profile.Fog.fMaximumOpacity) ||
			!Read_Float(*pFog, "driftSpeed", 0.f, 8.f, profile.Fog.fDriftSpeed) ||
			!Read_Float(*pFog, "driftHeightAmplitude", 0.f, 1000.f, profile.Fog.fDriftHeightAmplitude) ||
			!Read_Float(*pFog, "driftDensityAmplitude", 0.f, 8.f, profile.Fog.fDriftDensityAmplitude) ||
			!Read_Float(*pFog, "coveragePercent", 0.f, 1.f, profile.Fog.fCoveragePercent) ||
			!Read_Float(*pFog, "windDirectionX", -1.f, 1.f, profile.Fog.fWindDirectionX) ||
			!Read_Float(*pFog, "windDirectionZ", -1.f, 1.f, profile.Fog.fWindDirectionZ) ||
			!Read_Float(*pFog, "windSpeed", 0.f, 200.f, profile.Fog.fWindSpeed) ||
			!Read_Float(*pFog, "patchScale", 0.0001f, 1.f, profile.Fog.fPatchScale) ||
			!Read_Float(*pFog, "patchSoftness", 0.001f, 0.5f, profile.Fog.fPatchSoftness))
		{
			strOutStatus = "Scene profile contains an invalid light or multiplier.";
			return false;
		}

		profile.Light.eType = LIGHT::DIRECTIONAL;
		profile.Light.fRange = 1.f;
		profile.ShadowSettings.bEnabled = pShadowEnabled->Get_Boolean();
		profile.Fog.bEnabled = pFogEnabled->Get_Boolean();

		if (const auto* source = pFog->Find("sourceExponential"))
		{
			if (!Has_ExactFields(*source, {"inscatteringColor", "lightDirection"}) ||
				!Read_Float4(*source, "inscatteringColor", profile.Fog.vInscatteringColor) ||
				!Read_Float4(*source, "lightDirection", profile.Fog.vFogLightDirection))
			{
				strOutStatus = "Invalid source exponential fog parameters.";
				return false;
			}

			profile.Fog.bSourceExponential = true;
		}

		if (const auto* regions = value.Find("environmentRegions"))
		{
			if (!regions->Is_Array() || regions->Get_Array().empty() || regions->Get_Array().size() > 64u)
			{
				strOutStatus = "Environment regions require 1 to 64 convex volumes.";
				return false;
			}

			set<string> regionIds;

			// 판단 2-4. regions->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
			for (const auto& row : regions->Get_Array())
			{
				SCENE_ENVIRONMENT_REGION region;
				region.Fog = profile.Fog;

				const auto* id = Required(row, "regionId", DATA_JSON_TYPE::STRING);
				const auto* planes = Required(row, "planes", DATA_JSON_TYPE::ARRAY);
				const auto* fog = Required(row, "fog", DATA_JSON_TYPE::OBJECT);

				// 판단 2-4-1. regionIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				// 실패 조건 1. 환경 볼륨에는 어느 영역을 가리키는지와 공간 범위를 식별할 필드가 필요하다.
				// 실패 조건 2. 해당 볼륨의 안개·조명 벡터도 모두 읽어야 일관된 지역 설정이 된다.
				if (!Has_ExactFields(
						row,
						{"regionId",
						 "boundsMinimum",
						 "boundsMaximum",
						 "planes",
						 "fog",
						 "directionalColor",
						 "ambientColor",
						 "blendTimeIn",
						 "blendTimeOut"},
						{"priority",
						 "postProcess",
						 "qualityOverride",
						 "specularColor",
						 "sourceCharacterAmbient",
						 "receiver"}) ||
					!id || !Is_StableId(id->Get_String()) || !regionIds.insert(id->Get_String()).second ||
					!Read_Float3(row, "boundsMinimum", region.vBoundsMinimum) ||
					!Read_Float3(row, "boundsMaximum", region.vBoundsMaximum) ||
					!Read_Float4(row, "directionalColor", region.vDirectionalColor) ||
					!Read_Float4(row, "ambientColor", region.vAmbientColor) ||
					!Read_Float(row, "blendTimeIn", 0.f, 60.f, region.fBlendTimeIn) ||
					!Read_Float(row, "blendTimeOut", 0.f, 60.f, region.fBlendTimeOut) || !planes ||
					planes->Get_Array().size() < 4u || planes->Get_Array().size() > 64u || !fog ||
					!Has_ExactFields(
						*fog,
						{"density",
						 "heightFalloff",
						 "topHeight",
						 "startDistance",
						 "maximumOpacity",
						 "color",
						 "inscatteringColor",
						 "lightDirection"}) ||
					!Read_Float(*fog, "density", 0.f, 8.f, region.Fog.fDensity) ||
					!Read_Float(*fog, "heightFalloff", .0001f, 4.f, region.Fog.fHeightFalloff) ||
					!Read_Float(*fog, "topHeight", -10000.f, 10000.f, region.Fog.fTopHeight) ||
					!Read_Float(*fog, "startDistance", 0.f, 100000.f, region.Fog.fStartDistance) ||
					!Read_Float(*fog, "maximumOpacity", 0.f, 1.f, region.Fog.fMaximumOpacity) ||
					!Read_Float4(*fog, "color", region.Fog.vColor) ||
					!Read_Float4(*fog, "inscatteringColor", region.Fog.vInscatteringColor) ||
					!Read_Float4(*fog, "lightDirection", region.Fog.vFogLightDirection))
				{
					strOutStatus = "Invalid source environment volume or fog.";
					return false;
				}

				if (row.Find("priority") && !Read_Float(row, "priority", -100000.f, 100000.f, region.fPriority))
				{
					strOutStatus = "Invalid environment region priority.";
					return false;
				}

				if (const auto* receiver = row.Find("receiver"))
				{
					// 판단 2-4-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 receiver의 JSON 형식을 먼저 확인한다.
					if (!receiver->Is_String())
					{
						strOutStatus = "Environment region receiver is invalid.";
						return false;
					}

					const auto& name = receiver->Get_String();

					if (name == "ALL")
					{
						region.eReceiver = LIGHT_RECEIVER::ALL;
					}
					else if (name == "SOURCE_CHARACTER")
					{
						region.eReceiver = LIGHT_RECEIVER::SOURCE_CHARACTER;
					}
					else if (name == "UNBAKED")
					{
						region.eReceiver = LIGHT_RECEIVER::UNBAKED;
					}
					else
					{
						strOutStatus = "Environment region receiver is invalid.";
						return false;
					}

					region.bHasReceiver = true;
				}

				if (row.Find("sourceCharacterAmbient"))
				{
					if (!Read_Float4(row, "sourceCharacterAmbient", region.vSourceCharacterAmbient))
					{
						strOutStatus = "Invalid environment region source-character ambient.";
						return false;
					}

					region.bHasSourceCharacterAmbient = true;
				}

				if (row.Find("specularColor"))
				{
					if (!Read_Float4(row, "specularColor", region.vSpecularColor) ||
						!Is_ValidColor(region.vSpecularColor))
					{
						strOutStatus = "Invalid environment region specular colour.";
						return false;
					}

					region.bHasSpecularColor = true;
				}

				if (const auto* quality = row.Find("qualityOverride"))
				{
					if (!Parse_Quality(*quality, region.QualityOverride, strOutStatus))
					{
						return false;
					}

					region.bHasQualityOverride = true;
				}

				if (const auto* postProcess = row.Find("postProcess"))
				{
					if (!Has_ExactFields(
							*postProcess,
							{"bloomThreshold", "bloomIntensity", "bloomTint", "desaturation"},
							{"sourcePostProcess"}) ||
						!Read_Float(*postProcess, "bloomThreshold", 0.f, 64.f, region.fBloomThreshold) ||
						!Read_Float(*postProcess, "bloomIntensity", 0.f, 16.f, region.fBloomIntensity) ||
						!Read_Float4(*postProcess, "bloomTint", region.vBloomTint) ||
						!Is_ValidBloomTint(region.vBloomTint) ||
						!Read_Float(*postProcess, "desaturation", 0.f, 1.f, region.fSceneDesaturation))
					{
						strOutStatus = "Invalid environment region postprocess.";
						return false;
					}

					if (const auto* source = postProcess->Find("sourcePostProcess"))
					{
						if (!ReadSourcePostProcess(*source, region.SourcePostProcess, strOutStatus))
						{
							return false;
						}

						region.bHasSourcePostProcess = true;
					}

					region.bHasPostProcess = true;
				}

				region.strRegionId = id->Get_String();
				region.Fog.bEnabled = true;
				region.Fog.bSourceExponential = true;

				// 판단 2-4-3. region.Planes에 넣을 값은 planes->Get_Array()의 각 항목에서 가져온다.
				for (const auto& plane : planes->Get_Array())
				{
					// 판단 2-4-3-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 plane의 JSON 형식을 먼저 확인한다.
					if (!plane.Is_Array() || plane.Get_Array().size() != 4u)
					{
						strOutStatus = "Environment plane requires four finite numbers.";
						return false;
					}

					float values[4]{};

					for (size_t axis = 0u; axis < 4u; ++axis)
					{
						const auto& number = plane.Get_Array()[axis];

						if (!number.Is_Number() || !isfinite(number.Get_Number()) || abs(number.Get_Number()) > 100000.)
						{
							strOutStatus = "Invalid environment plane coordinate.";
							return false;
						}

						values[axis] = static_cast<float>(number.Get_Number());
					}

					if (abs(values[0] * values[0] + values[1] * values[1] + values[2] * values[2] - 1.f) > .001f)
					{
						strOutStatus = "Environment plane normal must be a unit vector.";
						return false;
					}

					region.Planes.emplace_back(values[0], values[1], values[2], values[3]);
				}

				profile.EnvironmentRegions.push_back(move(region));
			}
		}

		// 판단 2-5. Resolve_EffectiveQuality도 profile를 사용하므로 먼저 Validate_Profile의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!Validate_Profile(profile, strOutStatus))
		{
			return false;
		}

		RENDER_QUALITY_SETTINGS effective{};

		if (!Resolve_EffectiveQuality(staged.GlobalQuality, profile, effective, strOutStatus))
		{
			return false;
		}

		// 판단 2-6. staged.Profiles의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!staged.Profiles.emplace(profile.strProfileId, profile).second)
		{
			strOutStatus = "Duplicate scene profile ID: " + profile.strProfileId;
			return false;
		}
	}

	OutCatalog = move(staged);

	return true;
}

// 전역·장면·지역의 quality 블록은 같은 설정 형식을 쓴다. 호출자는 카탈로그 후보에 읽고
// 파싱과 전체 검증을 모두 마친 후보만 채택하므로 중간 실패가 활성 렌더 설정에 전파되지 않는다.
// 호출 위치 · CRenderingProfileService::Parse_Catalog
bool_t CRenderingProfileService::Parse_Quality(
	const DATA_JSON_VALUE& value, RENDER_QUALITY_SETTINGS& quality, string& status)
{
	if (!Has_ExactFields(
			value,
			{"ssaoEnabled",
			 "ssaoRadius",
			 "ssaoBias",
			 "ssaoIntensity",
			 "ssaoPower",
			 "ssaoDistanceFade",
			 "bloomEnabled",
			 "bloomThreshold",
			 "bloomSoftKnee",
			 "bloomIntensity",
			 "bloomScatter",
			 "exposure",
			 "whitePoint",
			 "gamma",
			 "fxaaEnabled",
			 "fxaaSubpixel",
			 "fxaaEdgeThreshold",
			 "fxaaEdgeThresholdMin"},
			{"colorAdjustment", "sourcePostProcess"}))
	{
		status = "globalQuality has missing or unsupported fields.";
		return false;
	}

	const DATA_JSON_VALUE* ssaoEnabled = Required(value, "ssaoEnabled", DATA_JSON_TYPE::BOOLEAN);
	const DATA_JSON_VALUE* bloomEnabled = Required(value, "bloomEnabled", DATA_JSON_TYPE::BOOLEAN);
	const DATA_JSON_VALUE* fxaaEnabled = Required(value, "fxaaEnabled", DATA_JSON_TYPE::BOOLEAN);

	// 판단 1. ssaoEnabled의 멤버 Get_Boolean에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!ssaoEnabled || !bloomEnabled || !fxaaEnabled)
	{
		status = "globalQuality contains an invalid value.";
		return false;
	}

	// 각 행은 JSON 수치 하나의 허용 범위와 그 값을 받을 렌더 설정을 연결한다.
	// Read_Float는 렌더러가 쓰는 float로 변환한 값에 같은 범위를 적용한다.
	struct QUALITY_NUMBER
	{
		const char_t* name;
		f32_t minimum;
		f32_t maximum;
		f32_t& destination;
	};
	const QUALITY_NUMBER numbers[] = {
		{"ssaoRadius", 0.01f, 8.f, quality.fSSAORadius},
		{"ssaoBias", 0.f, 1.f, quality.fSSAOBias},
		{"ssaoIntensity", 0.f, 4.f, quality.fSSAOIntensity},
		{"ssaoPower", 0.1f, 8.f, quality.fSSAOPower},
		{"ssaoDistanceFade", 1.f, 1000.f, quality.fSSAODistanceFade},

		{"bloomThreshold", 0.f, 64.f, quality.fBloomThreshold},
		{"bloomSoftKnee", 0.f, 1.f, quality.fBloomSoftKnee},
		{"bloomIntensity", 0.f, 16.f, quality.fBloomIntensity},
		{"bloomScatter", 0.25f, 4.f, quality.fBloomScatter},

		{"exposure", 0.01f, 32.f, quality.fExposure},
		{"whitePoint", 1.f, 64.f, quality.fWhitePoint},
		{"gamma", 1.f, 3.f, quality.fGamma},

		{"fxaaSubpixel", 0.f, 1.f, quality.fFXAASubpixel},
		{"fxaaEdgeThreshold", 0.0312f, 0.333f, quality.fFXAAEdgeThreshold},
		{"fxaaEdgeThresholdMin", 0.0156f, 0.0833f, quality.fFXAAEdgeThresholdMin}};

	for (const QUALITY_NUMBER& number : numbers)
	{
		if (!Read_Float(value, number.name, number.minimum, number.maximum, number.destination))
		{
			status = "globalQuality contains an invalid value.";
			return false;
		}
	}

	quality.bSSAOEnabled = ssaoEnabled->Get_Boolean();
	quality.bBloomEnabled = bloomEnabled->Get_Boolean();
	quality.bFXAAEnabled = fxaaEnabled->Get_Boolean();

	// 선택 항목이 없는 이전 문서는 흰색 Bloom tint와 채도 감소 0을 사용한다.
	quality.vBloomTint = float4_t(1.f, 1.f, 1.f, 1.f);
	quality.fSceneDesaturation = 0.f;

	if (const auto* adjustment = value.Find("colorAdjustment"))
	{
		if (!Has_ExactFields(*adjustment, {"bloomTint", "desaturation"}) ||
			!Read_Float4(*adjustment, "bloomTint", quality.vBloomTint) || !Is_ValidBloomTint(quality.vBloomTint) ||
			!Read_Float(*adjustment, "desaturation", 0.f, 1.f, quality.fSceneDesaturation))
		{
			status = "Quality colorAdjustment requires normalized bloomTint and desaturation.";
			return false;
		}
	}

	quality.SourcePostProcess = {};

	if (const auto* source = value.Find("sourcePostProcess"))
	{
		if (!ReadSourcePostProcess(*source, quality.SourcePostProcess, status))
		{
			return false;
		}
	}

	return Validate_GlobalQuality(quality, status);
}

// 대표 호출 위치 · CRenderingProfileService::Parse_Quality
bool_t CRenderingProfileService::Validate_GlobalQuality(const RENDER_QUALITY_SETTINGS& Quality, string& strOutStatus)
{
	// 판단 1. 후처리 설정과 SSAO 등 전역 품질 수치가 허용 범위에 속하는지 확인한다.
	const bool_t valid =
		ValidSourcePostProcess(Quality.SourcePostProcess) && Is_FiniteRange(Quality.fSSAORadius, 0.01f, 8.f) &&
		Is_FiniteRange(Quality.fSSAOBias, 0.f, 1.f) && Is_FiniteRange(Quality.fSSAOIntensity, 0.f, 4.f) &&
		Is_FiniteRange(Quality.fSSAOPower, 0.1f, 8.f) && Is_FiniteRange(Quality.fSSAODistanceFade, 1.f, 1000.f) &&
		Quality.fSSAOBias < Quality.fSSAORadius && Quality.fSSAODistanceFade >= Quality.fSSAORadius &&
		Is_FiniteRange(Quality.fBloomThreshold, 0.f, 64.f) && Is_FiniteRange(Quality.fBloomSoftKnee, 0.f, 1.f) &&
		Is_FiniteRange(Quality.fBloomIntensity, 0.f, 16.f) && Is_ValidBloomTint(Quality.vBloomTint) &&
		Is_FiniteRange(Quality.fSceneDesaturation, 0.f, 1.f) && Is_FiniteRange(Quality.fBloomScatter, 0.25f, 4.f) &&
		Is_FiniteRange(Quality.fExposure, 0.01f, 32.f) && Is_FiniteRange(Quality.fWhitePoint, 1.f, 64.f) &&
		Is_FiniteRange(Quality.fGamma, 1.f, 3.f) && Is_FiniteRange(Quality.fFXAASubpixel, 0.f, 1.f) &&
		Is_FiniteRange(Quality.fFXAAEdgeThreshold, 0.0312f, 0.333f) &&
		Is_FiniteRange(Quality.fFXAAEdgeThresholdMin, 0.0156f, 0.0833f);

	if (!valid)
	{
		strOutStatus = "Global technical quality is non-finite or out of range.";
	}

	return valid;
}

// 대표 호출 위치 · CRenderingProfileService::Parse_Catalog
// Profile.EnvironmentRegions.size() 값이 64u 초과인 경우 false를 반환한다. 입력 strOutStatus와 region.QualityOverride를 Validate_GlobalQuality에 전달한다.
bool_t CRenderingProfileService::Validate_Profile(const SCENE_RENDERING_PROFILE& Profile, string& strOutStatus)
{
	const auto validSourceFog = [](const HEIGHT_FOG_SETTINGS& fog)
	{
		const auto& d = fog.vFogLightDirection;

		return Is_ValidColor(fog.vColor) && Is_ValidColor(fog.vInscatteringColor) && Is_FiniteRange(d.x, -1.f, 1.f) &&
			   Is_FiniteRange(d.y, -1.f, 1.f) && Is_FiniteRange(d.z, -1.f, 1.f) && Is_FiniteRange(d.w, -1.f, 1.f) &&
			   abs(d.x * d.x + d.y * d.y + d.z * d.z - 1.f) <= .001f;
	};
	const auto validCharacterAmbient = [](const float4_t& value)
	{
		return Is_FiniteRange(value.x, 0.f, 64.f) && Is_FiniteRange(value.y, 0.f, 64.f) &&
			   Is_FiniteRange(value.z, 0.f, 64.f) && value.w == 0.f;
	};

	if (Profile.Light.eReceiver != LIGHT_RECEIVER::ALL && Profile.Light.eReceiver != LIGHT_RECEIVER::SOURCE_CHARACTER &&
		Profile.Light.eReceiver != LIGHT_RECEIVER::UNBAKED)
	{
		strOutStatus = "Scene light receiver is invalid.";
		return false;
	}

	if (!validCharacterAmbient(Profile.Light.vSourceCharacterAmbient))
	{
		strOutStatus = "Invalid source-character ambient colour.";
		return false;
	}

	if (Profile.Fog.bSourceExponential && !validSourceFog(Profile.Fog))
	{
		strOutStatus = "Invalid source fog colour or light direction.";
		return false;
	}

	if (Profile.EnvironmentRegions.size() > 64u)
	{
		strOutStatus = "Too many environment regions.";
		return false;
	}

	set<string> regionIds;

	for (const auto& region : Profile.EnvironmentRegions)
	{
		const auto& a = region.vBoundsMinimum;
		const auto& b = region.vBoundsMaximum;

		// 판단 1. regionIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 실패 조건 1. 환경 영역의 안정적인 ID와 공간 범위·렌더 수치가 유효해야 한다.
		// 실패 조건 2. 안개 관련 범위까지 일관되어야 카메라 위치에 따라 쓸 지역 프로필로 승인한다.
		if (!Is_StableId(region.strRegionId) || !regionIds.insert(region.strRegionId).second ||
			!Is_FiniteRange(a.x, -100000.f, 100000.f) || !Is_FiniteRange(a.y, -100000.f, 100000.f) ||
			!Is_FiniteRange(a.z, -100000.f, 100000.f) || !Is_FiniteRange(b.x, -100000.f, 100000.f) ||
			!Is_FiniteRange(b.y, -100000.f, 100000.f) || !Is_FiniteRange(b.z, -100000.f, 100000.f) || a.x >= b.x ||
			a.y >= b.y || a.z >= b.z || region.Planes.size() < 4u || region.Planes.size() > 64u ||
			!validSourceFog(region.Fog) || !Is_ValidColor(region.vDirectionalColor) ||
			!Is_ValidColor(region.vAmbientColor) || !Is_FiniteRange(region.fBlendTimeIn, 0.f, 60.f) ||
			!Is_FiniteRange(region.fBlendTimeOut, 0.f, 60.f) || !Is_FiniteRange(region.Fog.fDensity, 0.f, 8.f) ||
			!Is_FiniteRange(region.Fog.fHeightFalloff, .0001f, 4.f) ||
			!Is_FiniteRange(region.Fog.fTopHeight, -10000.f, 10000.f) ||
			!Is_FiniteRange(region.Fog.fStartDistance, 0.f, 100000.f) ||
			!Is_FiniteRange(region.Fog.fMaximumOpacity, 0.f, 1.f))
		{
			strOutStatus = "Invalid source environment region.";
			return false;
		}

		if (region.bHasReceiver && region.eReceiver != LIGHT_RECEIVER::ALL &&
			region.eReceiver != LIGHT_RECEIVER::SOURCE_CHARACTER && region.eReceiver != LIGHT_RECEIVER::UNBAKED)
		{
			strOutStatus = "Environment region receiver is invalid.";
			return false;
		}

		if (region.bHasSourceCharacterAmbient && !validCharacterAmbient(region.vSourceCharacterAmbient))
		{
			strOutStatus = "Invalid environment region source-character ambient.";
			return false;
		}

		if (region.bHasSpecularColor && !Is_ValidColor(region.vSpecularColor))
		{
			strOutStatus = "Invalid environment region specular colour.";
			return false;
		}

		if (region.bHasQualityOverride &&
			(!Validate_GlobalQuality(region.QualityOverride, strOutStatus) ||
			 !Is_FiniteRange(region.QualityOverride.fExposure * Profile.fExposureMultiplier, .01f, 32.f) ||
			 !Is_FiniteRange(region.QualityOverride.fBloomIntensity * Profile.fBloomIntensityMultiplier, 0.f, 16.f)))
		{
			strOutStatus = "Invalid environment region quality override.";
			return false;
		}

		if (!Is_FiniteRange(region.fPriority, -100000.f, 100000.f) ||
			(region.bHasSourcePostProcess &&
			 (!region.bHasPostProcess || !ValidSourcePostProcess(region.SourcePostProcess))) ||
			(region.bHasPostProcess &&
			 (!Is_FiniteRange(region.fBloomThreshold, 0.f, 64.f) ||
			  !Is_FiniteRange(region.fBloomIntensity, 0.f, 16.f) ||
			  !Is_FiniteRange(region.fBloomIntensity * Profile.fBloomIntensityMultiplier, 0.f, 16.f) ||
			  !Is_ValidBloomTint(region.vBloomTint) || !Is_FiniteRange(region.fSceneDesaturation, 0.f, 1.f))))
		{
			strOutStatus = "Invalid environment region priority or postprocess.";
			return false;
		}

		for (const auto& plane : region.Planes)
		{
			// 판단 2. plane.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!Is_FiniteRange(plane.w, -100000.f, 100000.f) || !isfinite(plane.x) || !isfinite(plane.y) ||
				!isfinite(plane.z) || abs(plane.x * plane.x + plane.y * plane.y + plane.z * plane.z - 1.f) > .001f)
			{
				strOutStatus = "Invalid source environment plane.";
				return false;
			}
		}
	}

	if (Profile.bHasSourcePBRIndirect && Profile.strEnvironmentCubeAssetId.empty())
	{
		strOutStatus = "Source PBR indirect requires an environment cube.";
		return false;
	}

	if (Profile.bUseSourcePBRIndirect && !Profile.bHasSourcePBRIndirect)
	{
		strOutStatus = "Source PBR indirect requires its presence flag.";
		return false;
	}

	const auto& color = Profile.vEnvironmentColor;
	const auto& rotation = Profile.vEnvironmentRotationIntensity;

	if ((!Profile.strEnvironmentCubeAssetId.empty() && !Is_EnvironmentAssetId(Profile.strEnvironmentCubeAssetId)) ||
		!Is_FiniteRange(color.x, 0.f, 64.f) || !Is_FiniteRange(color.y, 0.f, 64.f) ||
		!Is_FiniteRange(color.z, 0.f, 64.f) || !Is_FiniteRange(color.w, 0.f, 64.f) ||
		!Is_FiniteRange(rotation.x, -1.f, 1.f) || !Is_FiniteRange(rotation.y, -1.f, 1.f) ||
		!Is_FiniteRange(rotation.z, 0.f, 64.f) || !Is_FiniteRange(rotation.w, 0.f, 0.f) ||
		abs(rotation.x * rotation.x + rotation.y * rotation.y - 1.f) > .001f)
	{
		strOutStatus = "Scene environment color/rotation/intensity is invalid.";
		return false;
	}

	if (!Is_FiniteRange(Profile.fEnvironmentDiffuseIntensity, 0.f, 4.f) ||
		(Profile.bHasEnvironmentDiffuse && Profile.strEnvironmentCubeAssetId.empty()) ||
		(!Profile.bHasEnvironmentDiffuse && Profile.fEnvironmentDiffuseIntensity != 0.f))
	{
		strOutStatus = "cubeDiffuse requires an environment cube and finite intensity [0,4].";
		return false;
	}

	for (size_t rowIndex = 0u; rowIndex < Profile.EnvironmentDiffuseSH.size(); ++rowIndex)
	{
		const auto& row = Profile.EnvironmentDiffuseSH[rowIndex];

		if (!Is_FiniteRange(row.x, -64.f, 64.f) || !Is_FiniteRange(row.y, -64.f, 64.f) ||
			!Is_FiniteRange(row.z, -64.f, 64.f) || !Is_FiniteRange(row.w, -64.f, 64.f) ||
			(rowIndex == 6u && row.w != 0.f) ||
			(!Profile.bHasEnvironmentDiffuse && (row.x != 0.f || row.y != 0.f || row.z != 0.f || row.w != 0.f)))
		{
			strOutStatus = "cubeDiffuse packedSH is invalid or lacks its presence flag.";
			return false;
		}
	}

	const float4_t& direction = Profile.Light.vDirection;
	const SHADOW_SETTINGS& shadow = Profile.ShadowSettings;
	const bool_t valid =
		Is_StableId(Profile.strProfileId) && Is_DisplayName(Profile.strDisplayName) &&
		LIGHT::DIRECTIONAL == Profile.Light.eType && Is_FiniteRange(direction.x, -64.f, 64.f) &&
		Is_FiniteRange(direction.y, -64.f, 64.f) && Is_FiniteRange(direction.z, -64.f, 64.f) &&
		direction.x * direction.x + direction.y * direction.y + direction.z * direction.z > 0.000001f &&
		Is_ValidColor(Profile.Light.vDiffuse) && Is_ValidColor(Profile.Light.vAmbient) &&
		Is_ValidColor(Profile.Light.vSpecular) && Is_FiniteRange(Profile.fExposureMultiplier, 0.1f, 4.f) &&
		Is_FiniteRange(Profile.fBloomIntensityMultiplier, 0.f, 4.f) &&
		Is_FiniteRange(Profile.fMapLightIntensityMultiplier, 0.f, 4.f) &&
		Is_FiniteRange(Profile.vShadowFocus.x, -100000.f, 100000.f) &&
		Is_FiniteRange(Profile.vShadowFocus.y, -100000.f, 100000.f) &&
		Is_FiniteRange(Profile.vShadowFocus.z, -100000.f, 100000.f) &&
		Is_FiniteRange(Profile.fShadowDistance, 0.1f, 100000.f) &&
		Is_FiniteRange(shadow.fOrthographicWidth, 0.1f, 10000.f) &&
		Is_FiniteRange(shadow.fOrthographicHeight, 0.1f, 10000.f) && Is_FiniteRange(shadow.fNear, 0.0001f, 100000.f) &&
		Is_FiniteRange(shadow.fFar, 0.0001f, 100000.f) && shadow.fFar > shadow.fNear &&
		Is_FiniteRange(shadow.fDepthBias, 0.f, 0.05f) && Is_FiniteRange(shadow.fNormalBias, 0.f, 10.f) &&
		Is_FiniteRange(shadow.fStrength, 0.f, 1.f) && Is_FiniteRange(shadow.fDynamicBakedStrength, 0.f, 1.f);

	if (!valid)
	{
		strOutStatus = "Scene profile ID/light/multiplier/shadow is invalid.";
	}

	return valid;
}

// 대표 호출 위치 · CRenderingProfileService::Parse_Catalog
bool_t CRenderingProfileService::Resolve_EffectiveQuality(
	const RENDER_QUALITY_SETTINGS& GlobalQuality,
	const SCENE_RENDERING_PROFILE& Profile,
	RENDER_QUALITY_SETTINGS& OutEffective,
	string& strOutStatus)
{
	// 판단 1. OutEffective 갱신은 Validate_GlobalQuality 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (!Validate_GlobalQuality(GlobalQuality, strOutStatus) || !Validate_Profile(Profile, strOutStatus))
	{
		return false;
	}

	// 장면에 별도 quality 블록이 있으면 그 블록 전체를 선택하고, 없으면 전역 설정을 사용한다.
	const RENDER_QUALITY_SETTINGS& sceneQuality = Profile.bHasQualityOverride ? Profile.QualityOverride : GlobalQuality;

	if (!Validate_GlobalQuality(sceneQuality, strOutStatus))
	{
		return false;
	}

	OutEffective = sceneQuality;
	OutEffective.fExposure *= Profile.fExposureMultiplier;
	OutEffective.fBloomIntensity *= Profile.fBloomIntensityMultiplier;

	// 레벨이 바뀌어도 플레이어가 지정한 밝기와 효과 사용 여부가 유지되도록 마지막에 적용한다.
	CUserSettings::Get().Apply_Video(OutEffective);

	if (!Validate_GlobalQuality(OutEffective, strOutStatus))
	{
		strOutStatus = "Global quality multiplied by the scene profile is out of range.";
		return false;
	}

	return true;
}

// 대표 호출 위치 · CRenderingProfileService::Reload_Runtime
// false 값을 m_bPresentationQualityOverride에 기록한다. CMapLightPresentationRuntime::Commit_SceneIntensityMultiplier에 Profile.fMapLightIntensityMultiplier를 인자로 전달한다.
bool_t CRenderingProfileService::Commit_Resolved(
	const SCENE_RENDERING_PROFILE& Profile,
	const RENDER_QUALITY_SETTINGS& Effective,
	string& strOutStatus,
	bool_t forceReloadEnvironment)
{
	RENDER_ENVIRONMENT_STATE stagedEnvironment;
	filesystem::path cubePath;

	if (!Profile.strEnvironmentCubeAssetId.empty())
	{
		const u8string utf8AssetId(Profile.strEnvironmentCubeAssetId.begin(), Profile.strEnvironmentCubeAssetId.end());
		cubePath = CRuntimeAssetRoot::Resolve(filesystem::path(utf8AssetId));

		// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (cubePath.empty())
		{
			strOutStatus = "Scene environment path escapes Resources; active state preserved.";
			return false;
		}
	}

	if (FAILED(
			CGameInstance::Get().Stage_RenderEnvironment(
				cubePath.wstring(),
				Profile.vEnvironmentColor,
				Profile.vEnvironmentRotationIntensity,
				stagedEnvironment,
				forceReloadEnvironment)))
	{
		strOutStatus = "Scene environment RGBM DDS cube rejected: " + Profile.strEnvironmentCubeAssetId +
					   "; active state preserved.";
		return false;
	}

	stagedEnvironment.vDiffuseSH = Profile.EnvironmentDiffuseSH;
	stagedEnvironment.fDiffuseIntensity = Profile.fEnvironmentDiffuseIntensity;
	stagedEnvironment.bUseSourcePBRIndirect = Profile.bUseSourcePBRIndirect;

	const RENDER_QUALITY_SETTINGS previous = CGameInstance::Get().Get_RenderQualitySettings();

	const SHADOW_LIGHT_DESC previousShadow = CGameInstance::Get().Get_ShadowLightDesc();

	const HEIGHT_FOG_SETTINGS previousFog = CGameInstance::Get().Get_HeightFogSettings();

	const auto previousMaterial = CGameInstance::Get().Get_MaterialRenderSettings();

	auto stagedMaterial = previousMaterial;

	if (m_bExperimentApplied)
	{
		MergeExperimentMaterial(
			m_iExperimentAppliedFields,
			m_ExperimentBaseMaterial,
			stagedMaterial,
			m_ExperimentAppliedMaterial,
			m_bExperimentNormalizedPbr);
	}

	SHADOW_LIGHT_DESC stagedShadow{};

	// 판단 2. Apply_Shadow_Light도 stagedShadow를 사용하므로 먼저 Build_ShadowDesc의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Build_ShadowDesc(Profile, stagedShadow))
	{
		strOutStatus = "Scene shadow direction could not be resolved.";
		return false;
	}

	if (FAILED(CGameInstance::Get().Apply_RenderQualitySettings(Effective)))
	{
		strOutStatus = "Renderer rejected the staged effective quality; active state preserved.";
		return false;
	}

	if (FAILED(CGameInstance::Get().Apply_Shadow_Light(stagedShadow)))
	{
		CGameInstance::Get().Apply_RenderQualitySettings(previous);
		strOutStatus = "Shadow service rejected the staged scene shadow; active state preserved.";
		return false;
	}

	/* Fog is committed before the light so a rejected fog value leaves the
	   previously active scene completely untouched. */
	if (FAILED(CGameInstance::Get().Apply_HeightFog(Profile.Fog)))
	{
		CGameInstance::Get().Apply_Shadow_Light(previousShadow);
		CGameInstance::Get().Apply_RenderQualitySettings(previous);
		strOutStatus = "Renderer rejected the staged height fog; active state preserved.";
		return false;
	}

	if (m_bExperimentApplied && FAILED(CGameInstance::Get().Apply_MaterialRenderSettings(stagedMaterial)))
	{
		CGameInstance::Get().Apply_HeightFog(previousFog);
		CGameInstance::Get().Apply_Shadow_Light(previousShadow);
		CGameInstance::Get().Apply_RenderQualitySettings(previous);
		strOutStatus = "Experiment material restore rejected; previous scene preserved.";
		return false;
	}

	// 판단 3. CGameInstance::Get의 성공을 전제로 Release_ExperimentForProfileCommit이 이어진다. 실패 경로에서는 false를 반환해
	// 후속 단계를 중단한다.
	if (FAILED(CGameInstance::Get().Add_Light(Profile.Light)))
	{
		if (m_bExperimentApplied)
		{
			CGameInstance::Get().Apply_MaterialRenderSettings(previousMaterial);
		}

		CGameInstance::Get().Apply_HeightFog(previousFog);
		CGameInstance::Get().Apply_Shadow_Light(previousShadow);
		CGameInstance::Get().Apply_RenderQualitySettings(previous);
		strOutStatus = "Light manager rejected the staged scene light; active state preserved.";
		return false;
	}

	// A committed profile owns the new scene; an old shot may not restore over it.
	Release_ExperimentForProfileCommit();
	m_bPresentationFogOverride = m_bPresentationLightOverride = m_bPresentationQualityOverride = false;
	m_strAppliedEnvironmentRegion.clear();
	CGameInstance::Get().Commit_RenderEnvironment(stagedEnvironment);
	CMapLightPresentationRuntime::Commit_SceneIntensityMultiplier(Profile.fMapLightIntensityMultiplier);

	return true;
}

#ifdef _DEBUG
// 호출 위치 · CRenderingProfileService::Save_Authored
// 출력 문서에 schema, lostark.rendering-profiles, formatVersion 등을 정본 키 이름으로 기록한다.
string CRenderingProfileService::Serialize_Catalog(const CATALOG& Catalog)
{
	ostringstream output;
	output << setprecision(9);
	output << "{\n"
			  "  \"schema\": \"lostark.rendering-profiles\",\n"
			  "  \"formatVersion\": 1,\n"
			  "  \"revision\": "
		   << Catalog.iRevision
		   << ",\n"
			  "  \"globalQuality\": {\n"
			  "    \"ssaoEnabled\": "
		   << (Catalog.GlobalQuality.bSSAOEnabled ? "true" : "false")
		   << ",\n"
			  "    \"ssaoRadius\": "
		   << Catalog.GlobalQuality.fSSAORadius
		   << ",\n"
			  "    \"ssaoBias\": "
		   << Catalog.GlobalQuality.fSSAOBias
		   << ",\n"
			  "    \"ssaoIntensity\": "
		   << Catalog.GlobalQuality.fSSAOIntensity
		   << ",\n"
			  "    \"ssaoPower\": "
		   << Catalog.GlobalQuality.fSSAOPower
		   << ",\n"
			  "    \"ssaoDistanceFade\": "
		   << Catalog.GlobalQuality.fSSAODistanceFade
		   << ",\n"
			  "    \"bloomEnabled\": "
		   << (Catalog.GlobalQuality.bBloomEnabled ? "true" : "false")
		   << ",\n"
			  "    \"bloomThreshold\": "
		   << Catalog.GlobalQuality.fBloomThreshold
		   << ",\n"
			  "    \"bloomSoftKnee\": "
		   << Catalog.GlobalQuality.fBloomSoftKnee
		   << ",\n"
			  "    \"bloomIntensity\": "
		   << Catalog.GlobalQuality.fBloomIntensity
		   << ",\n"
			  "    \"bloomScatter\": "
		   << Catalog.GlobalQuality.fBloomScatter
		   << ",\n"
			  "    \"exposure\": "
		   << Catalog.GlobalQuality.fExposure
		   << ",\n"
			  "    \"whitePoint\": "
		   << Catalog.GlobalQuality.fWhitePoint
		   << ",\n"
			  "    \"gamma\": "
		   << Catalog.GlobalQuality.fGamma
		   << ",\n"
			  "    \"fxaaEnabled\": "
		   << (Catalog.GlobalQuality.bFXAAEnabled ? "true" : "false")
		   << ",\n"
			  "    \"fxaaSubpixel\": "
		   << Catalog.GlobalQuality.fFXAASubpixel
		   << ",\n"
			  "    \"fxaaEdgeThreshold\": "
		   << Catalog.GlobalQuality.fFXAAEdgeThreshold
		   << ",\n"
			  "    \"fxaaEdgeThresholdMin\": "
		   << Catalog.GlobalQuality.fFXAAEdgeThresholdMin
		   << ",\n"
			  "    \"colorAdjustment\": {\"bloomTint\": ";
	Write_Float4(output, Catalog.GlobalQuality.vBloomTint);
	output << ", \"desaturation\": " << Catalog.GlobalQuality.fSceneDesaturation << "}";

	if (Catalog.GlobalQuality.SourcePostProcess.bEnabled || !Catalog.GlobalQuality.SourcePostProcess.LutLayers.empty())
	{
		output << ",\n    \"sourcePostProcess\": ";
		Write_SourcePostProcess(output, Catalog.GlobalQuality.SourcePostProcess);
	}

	output << "\n  },\n"
			  "  \"profiles\": [\n";
	size_t index = 0u;

	// 판단 1. Catalog.Profiles의 각 [profileId, profile]를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
	for (const auto& [profileId, profile] : Catalog.Profiles)
	{
		output << "    {\n";

		if (profile.bHasQualityOverride)
		{
			output << "      \"qualityOverride\": ";
			Write_Quality(output, profile.QualityOverride);
			output << ",\n";
		}

		if (!profile.strEnvironmentCubeAssetId.empty())
		{
			output << "      \"environment\": {\n        \"cubeTexture\": " << Quote(profile.strEnvironmentCubeAssetId)
				   << ",\n        \"color\": ";
			Write_Float4(output, profile.vEnvironmentColor);
			output << ",\n        \"rotationIntensity\": ";
			Write_Float4(output, profile.vEnvironmentRotationIntensity);

			if (profile.bHasSourcePBRIndirect)
			{
				output << ",\n        \"useSourcePBRIndirect\": " << (profile.bUseSourcePBRIndirect ? "true" : "false");
			}

			if (profile.bHasEnvironmentDiffuse)
			{
				output << ",\n        \"cubeDiffuse\": {\"model\": \"RGBM6_LAMBERT_SH3\", \"intensity\": "
					   << profile.fEnvironmentDiffuseIntensity << ", \"packedSH\": [";

				for (size_t rowIndex = 0u; rowIndex < profile.EnvironmentDiffuseSH.size(); ++rowIndex)
				{
					if (rowIndex != 0u)
					{
						output << ", ";
					}

					Write_Float4(output, profile.EnvironmentDiffuseSH[rowIndex]);
				}

				output << "]}";
			}

			output << "\n      },\n";
		}

		if (!profile.strDisplayName.empty())
		{
			output << "      \"displayName\": " << Quote(profile.strDisplayName) << ",\n";
		}

		output << "      \"profileId\": " << Quote(profileId)
			   << ",\n"
				  "      \"exposureMultiplier\": "
			   << profile.fExposureMultiplier
			   << ",\n"
				  "      \"bloomIntensityMultiplier\": "
			   << profile.fBloomIntensityMultiplier
			   << ",\n"
				  "      \"mapLightIntensityMultiplier\": "
			   << profile.fMapLightIntensityMultiplier
			   << ",\n"
				  "      \"light\": {\n"
				  "        \"type\": \"directional\",\n"
				  "        \"direction\": ";
		Write_Float4(output, profile.Light.vDirection);
		output << ",\n        \"diffuse\": ";
		Write_Float4(output, profile.Light.vDiffuse);
		output << ",\n        \"ambient\": ";
		Write_Float4(output, profile.Light.vAmbient);
		output << ",\n        \"specular\": ";
		Write_Float4(output, profile.Light.vSpecular);

		if (profile.Light.eReceiver != LIGHT_RECEIVER::ALL)
		{
			output << ",\n        \"receiver\": \""
				   << (profile.Light.eReceiver == LIGHT_RECEIVER::SOURCE_CHARACTER ? "SOURCE_CHARACTER" : "UNBAKED")
				   << "\"";
		}

		const auto& characterAmbient = profile.Light.vSourceCharacterAmbient;

		if (characterAmbient.x != 0.f || characterAmbient.y != 0.f || characterAmbient.z != 0.f)
		{
			output << ",\n        \"sourceCharacterAmbient\": ";
			Write_Float4(output, characterAmbient);
		}

		output << "\n      },\n"
				  "      \"shadow\": {\n"
				  "        \"enabled\": "
			   << (profile.ShadowSettings.bEnabled ? "true" : "false")
			   << ",\n"
				  "        \"focus\": ";
		Write_Float3(output, profile.vShadowFocus);
		output << ",\n"
				  "        \"distance\": "
			   << profile.fShadowDistance
			   << ",\n"
				  "        \"orthographicWidth\": "
			   << profile.ShadowSettings.fOrthographicWidth
			   << ",\n"
				  "        \"orthographicHeight\": "
			   << profile.ShadowSettings.fOrthographicHeight
			   << ",\n"
				  "        \"near\": "
			   << profile.ShadowSettings.fNear
			   << ",\n"
				  "        \"far\": "
			   << profile.ShadowSettings.fFar
			   << ",\n"
				  "        \"depthBias\": "
			   << profile.ShadowSettings.fDepthBias
			   << ",\n"
				  "        \"normalBias\": "
			   << profile.ShadowSettings.fNormalBias
			   << ",\n"
				  "        \"strength\": "
			   << profile.ShadowSettings.fStrength
			   << ",\n"
				  "        \"dynamicBakedStrength\": "
			   << profile.ShadowSettings.fDynamicBakedStrength
			   << "\n"
				  "      },\n"
				  "      \"fog\": {\n"
				  "        \"enabled\": "
			   << (profile.Fog.bEnabled ? "true" : "false")
			   << ",\n"
				  "        \"color\": ";
		Write_Float4(output, profile.Fog.vColor);
		output << ",\n"
				  "        \"density\": "
			   << profile.Fog.fDensity
			   << ",\n"
				  "        \"heightFalloff\": "
			   << profile.Fog.fHeightFalloff
			   << ",\n"
				  "        \"topHeight\": "
			   << profile.Fog.fTopHeight
			   << ",\n"
				  "        \"startDistance\": "
			   << profile.Fog.fStartDistance
			   << ",\n"
				  "        \"maximumOpacity\": "
			   << profile.Fog.fMaximumOpacity
			   << ",\n"
				  "        \"driftSpeed\": "
			   << profile.Fog.fDriftSpeed
			   << ",\n"
				  "        \"driftHeightAmplitude\": "
			   << profile.Fog.fDriftHeightAmplitude
			   << ",\n"
				  "        \"driftDensityAmplitude\": "
			   << profile.Fog.fDriftDensityAmplitude
			   << ",\n"
				  "        \"coveragePercent\": "
			   << profile.Fog.fCoveragePercent
			   << ",\n"
				  "        \"windDirectionX\": "
			   << profile.Fog.fWindDirectionX
			   << ",\n"
				  "        \"windDirectionZ\": "
			   << profile.Fog.fWindDirectionZ
			   << ",\n"
				  "        \"windSpeed\": "
			   << profile.Fog.fWindSpeed
			   << ",\n"
				  "        \"patchScale\": "
			   << profile.Fog.fPatchScale
			   << ",\n"
				  "        \"patchSoftness\": "
			   << profile.Fog.fPatchSoftness;

		if (profile.Fog.bSourceExponential)
		{
			output << ",\n        \"sourceExponential\": {\"inscatteringColor\": ";
			Write_Float4(output, profile.Fog.vInscatteringColor);
			output << ", \"lightDirection\": ";
			Write_Float4(output, profile.Fog.vFogLightDirection);
			output << "}";
		}

		output << "\n      }";

		if (!profile.EnvironmentRegions.empty())
		{
			output << ",\n      \"environmentRegions\": [";
			size_t regionIndex = 0;

			// 판단 1-1. profile.EnvironmentRegions의 각 region를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
			for (const auto& region : profile.EnvironmentRegions)
			{
				output << "\n        {\"regionId\": " << Quote(region.strRegionId) << ", \"boundsMinimum\": ";
				Write_Float3(output, region.vBoundsMinimum);
				output << ", \"boundsMaximum\": ";
				Write_Float3(output, region.vBoundsMaximum);
				output << ", \"planes\": [";

				for (size_t n = 0; n < region.Planes.size(); ++n)
				{
					if (n)
					{
						output << ", ";
					}

					Write_Float4(output, region.Planes[n]);
				}

				output << "], \"directionalColor\": ";
				Write_Float4(output, region.vDirectionalColor);
				output << ", \"ambientColor\": ";
				Write_Float4(output, region.vAmbientColor);
				output << ", \"blendTimeIn\": " << region.fBlendTimeIn
					   << ", \"blendTimeOut\": " << region.fBlendTimeOut;
				output << ", \"priority\": " << region.fPriority;

				if (region.bHasReceiver)
				{
					output << ", \"receiver\": \""
						   << (region.eReceiver == LIGHT_RECEIVER::ALL                ? "ALL"
							   : region.eReceiver == LIGHT_RECEIVER::SOURCE_CHARACTER ? "SOURCE_CHARACTER"
																					  : "UNBAKED")
						   << "\"";
				}

				if (region.bHasSourceCharacterAmbient)
				{
					output << ", \"sourceCharacterAmbient\": ";
					Write_Float4(output, region.vSourceCharacterAmbient);
				}

				if (region.bHasSpecularColor)
				{
					output << ", \"specularColor\": ";
					Write_Float4(output, region.vSpecularColor);
				}

				if (region.bHasQualityOverride)
				{
					output << ", \"qualityOverride\": ";
					Write_Quality(output, region.QualityOverride);
				}

				if (region.bHasPostProcess)
				{
					output << ", \"postProcess\": {\"bloomThreshold\": " << region.fBloomThreshold
						   << ", \"bloomIntensity\": " << region.fBloomIntensity << ", \"bloomTint\": ";
					Write_Float4(output, region.vBloomTint);
					output << ", \"desaturation\": " << region.fSceneDesaturation;

					if (region.bHasSourcePostProcess)
					{
						output << ", \"sourcePostProcess\": ";
						Write_SourcePostProcess(output, region.SourcePostProcess);
					}

					output << "}";
				}

				const auto& fog = region.Fog;
				output << ", \"fog\": {\"density\": " << fog.fDensity << ", \"heightFalloff\": " << fog.fHeightFalloff
					   << ", \"topHeight\": " << fog.fTopHeight << ", \"startDistance\": " << fog.fStartDistance
					   << ", \"maximumOpacity\": " << fog.fMaximumOpacity << ", \"color\": ";
				Write_Float4(output, fog.vColor);
				output << ", \"inscatteringColor\": ";
				Write_Float4(output, fog.vInscatteringColor);
				output << ", \"lightDirection\": ";
				Write_Float4(output, fog.vFogLightDirection);
				output << "}}" << (++regionIndex == profile.EnvironmentRegions.size() ? "" : ",");
			}

			output << "\n      ]";
		}

		output << "\n    }" << (++index == Catalog.Profiles.size() ? "\n" : ",\n");
	}

	output << "  ]\n}\n";

	return output.str();
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// temporary에 준비한 파일을 path 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
bool_t CRenderingProfileService::Save_Authored(string& strOutStatus)
{
	const filesystem::path path = CProjectDataRoot::Resolve(L"Rendering/Authored/RenderingProfiles.json");

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		strOutStatus = "Authored rendering profile path is outside Data.";
		return false;
	}

	// 성공한 Win32 핸들을 보관하고 범위를 벗어날 때 CloseHandle로 회수한다. 조기 반환에서도 같은 소멸 경로를 거친다.
	struct WriterLock final
	{
		HANDLE handle = INVALID_HANDLE_VALUE;
		// 객체의 수명이 끝날 때 handle에 CloseHandle 적용으로 획득한 자원을 정리한다.
		~WriterLock()
		{
			if (handle != INVALID_HANDLE_VALUE)
			{
				CloseHandle(handle);
			}
		}
	} lock;
	const auto lockPath = path.wstring() + L".writer.lock";
	lock.handle = CreateFileW(
		lockPath.c_str(),
		GENERIC_READ | GENERIC_WRITE,
		0,
		nullptr,
		CREATE_NEW,
		FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
		nullptr);

	if (lock.handle == INVALID_HANDLE_VALUE)
	{
		strOutStatus = "Rendering Save is already running. Current draft preserved; retry when it finishes.";
		return false;
	}

	string latestBytes;
	CATALOG latest;

	if (path.empty() || !Read_RenderingBytes(path, latestBytes) || !Parse_Catalog(path, latest, strOutStatus))
	{
		strOutStatus = "Rendering authoring source is unavailable; current draft preserved. " + strOutStatus;
		return false;
	}

	if (latest.iRevision == UINT32_MAX)
	{
		strOutStatus = "Rendering profile revision cannot be incremented.";
		return false;
	}

	auto draft = m_Catalog;
	auto baseline = m_SavedCatalog;
	// Revision belongs to the commit, never to field conflict detection.
	draft.iRevision = baseline.iRevision = latest.iRevision;
	DATA_JSON_VALUE baseJson, draftJson, latestJson, merged;
	bool present = false;

	if (!CDataJson::Parse(Serialize_Catalog(baseline), baseJson, strOutStatus) ||
		!CDataJson::Parse(Serialize_Catalog(draft), draftJson, strOutStatus) ||
		!CDataJson::Parse(Serialize_Catalog(latest), latestJson, strOutStatus) ||
		!MergeRendering(&baseJson, &draftJson, &latestJson, merged, present, strOutStatus))
	{
		return false;
	}

	auto fields = merged.Get_Object();
	fields["revision"] = DATA_JSON_VALUE::Number(latest.iRevision + 1u);
	merged = DATA_JSON_VALUE::Object(move(fields));

	const wstring suffix = L".rendering-" + to_wstring(GetCurrentProcessId()) + L"-" + to_wstring(GetTickCount64());
	const filesystem::path temporary = path.wstring() + suffix + L".stage";
	const filesystem::path backup = path.wstring() + suffix + L".backup";
	error_code error;
	const auto write = [&](const string& bytes)
	{
		ofstream output(temporary, ios::binary | ios::trunc);
		output.write(bytes.data(), static_cast<streamsize>(bytes.size()));
		output.flush();
		return static_cast<bool>(output);
	};

	if (!write(RenderingJson(merged)))
	{
		strOutStatus = "Could not stage rendering source; current file and draft preserved.";
		return false;
	}

	CATALOG roundTrip;

	// 판단 2. filesystem::remove도 temporary를 사용하므로 먼저 Parse_Catalog의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Parse_Catalog(temporary, roundTrip, strOutStatus) || !write(Serialize_Catalog(roundTrip)))
	{
		filesystem::remove(temporary, error);
		return false;
	}

	string currentBytes;

	if (!Read_RenderingBytes(path, currentBytes) || currentBytes != latestBytes)
	{
		filesystem::remove(temporary, error);
		strOutStatus = "Rendering source changed during Save. Current file and draft preserved; retry Save.";
		return false;
	}

	if (!ReplaceFileW(
			path.c_str(),
			temporary.c_str(),
			backup.c_str(),
			REPLACEFILE_IGNORE_MERGE_ERRORS,
			nullptr,
			nullptr))
	{
		filesystem::remove(temporary, error);
		strOutStatus = "Could not atomically replace rendering source. Current draft preserved.";
		return false;
	}

	filesystem::remove(backup, error);
	m_Catalog = move(roundTrip);
	m_SavedCatalog = m_Catalog;
	strOutStatus = "Authored rendering profiles saved at revision " + to_string(m_Catalog.iRevision) +
				   ". Unrelated saved edits preserved; Publish applies this source.";

	return true;
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// 렌더링 프로필 게시 프로세스를 실행해 제한 시간과 종료 코드를 검사한다.
bool_t CRenderingProfileService::Publish_Runtime(string& strOutStatus) const
{
	// 판단 1. 시간 초과·실행 실패·게시 실패를 구분해 strOutStatus에 전달한다.
	const filesystem::path projectRoot = CProjectDataRoot::Get().parent_path();

	const filesystem::path script = projectRoot / L"Tools" / L"RenderingPipeline" / L"Publish-RenderingProfiles.ps1";

	if (!filesystem::is_regular_file(script))
	{
		strOutStatus = "Rendering profile publisher is missing.";
		return false;
	}

	wstring command =
		L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + script.wstring() + L"\" -Mode Publish";
	const auto process = Client::CToolProcessRunner{}.Start(command, projectRoot.c_str());

	if (!process.hProcess)
	{
		strOutStatus = "Could not start the rendering profile publisher.";
		return false;
	}

	const DWORD wait = WaitForSingleObject(process.hProcess, 120000u);

	if (WAIT_TIMEOUT == wait)
	{
		TerminateProcess(process.hProcess, 124u);
		WaitForSingleObject(process.hProcess, 5000u);
		CloseHandle(process.hProcess);
		strOutStatus = "Rendering publisher timed out and its owned process was terminated.";
		return false;
	}

	DWORD exitCode = 1u;
	const bool_t succeeded = WAIT_OBJECT_0 == wait && GetExitCodeProcess(process.hProcess, &exitCode) && 0u == exitCode;

	CloseHandle(process.hProcess);
	strOutStatus = succeeded ? "Rendering runtime profile published."
							 : "Rendering publisher failed with exit code " + to_string(exitCode) + ".";

	return succeeded;
}
#endif

NS_END
