#include "LightResourceCatalog.h"
#include "Client_StdDefines.h"
#include "ToolProcessRunner.h"
#include "Engine_RenderTypes.h"
#include "DataJson.h"
#include "KoukuSaydonCompositionDocument.h"
#include "Loading_MapCatalog.h"
#include "MapLightDocument.h"
#include "ProjectDataRoot.h"

// 대표 호출 위치 · CLightResourceCatalog::Delete
// path 경로를 바이너리 스트림 in으로 열어 읽는다.
static string Read(const std::filesystem::path& path)
{
	ifstream in(path, std::ios::binary);

	if (!in)
	{
		throw runtime_error("Cannot read light catalog: " + path.string());
	}

	ostringstream out;
	out << in.rdbuf();

	if (in.bad())
	{
		throw runtime_error("Light catalog read failed: " + path.string());
	}

	return out.str();
}
// 호출 위치 · Exact
// row에서 name 필드를 찾는다. 필수 필드가 빠지면 예외로 거부한다.
static const DATA_JSON_VALUE& Field(const DATA_JSON_VALUE& row, const char* name)
{
	const auto* value = row.Find(name);

	// 판단 1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
	if (!value)
	{
		throw runtime_error(string("Missing light field: ") + name);
	}

	return *value;
}
// 호출 위치 · Parse
// name로 지정한 JSON 값을 객체 형식으로 읽는다.
static void Exact(const DATA_JSON_VALUE& row, initializer_list<const char*> names)
{
	if (!row.Is_Object() || row.Get_Object().size() != names.size())
	{
		throw runtime_error("Light object has unexpected fields.");
	}

	for (const auto* name : names)
	{
		(void)Field(row, name);
	}
}
// 호출 위치 · Parse
// name로 지정한 JSON 값을 문자열 형식으로 읽는다.
static string Text(const DATA_JSON_VALUE& row, const char* name)
{
	const auto& v = Field(row, name);

	if (!v.Is_String())
	{
		throw runtime_error(string("Light text is invalid: ") + name);
	}

	return v.Get_String();
}
// 대표 호출 위치 · UInt
// name로 지정한 JSON 값을 숫자 형식으로 읽는다.
static double Number(const DATA_JSON_VALUE& row, const char* name, double lo, double hi)
{
	const auto& v = Field(row, name);

	if (!v.Is_Number() || !std::isfinite(v.Get_Number()) ||
		(hi > 100000.0 ? (v.Get_Number() < lo || v.Get_Number() > hi)
					   : (static_cast<float>(v.Get_Number()) < static_cast<float>(lo) ||
						  static_cast<float>(v.Get_Number()) > static_cast<float>(hi))))
	{
		throw runtime_error(string("Light number is invalid: ") + name);
	}

	return v.Get_Number();
}
// 호출 위치 · Parse
// n 값을 static_cast<uint32_t>에 전달해 호출자가 사용할 결과 형식으로 변환한다.
static uint32_t UInt(const DATA_JSON_VALUE& row, const char* name)
{
	const double n = Number(row, name, 1, 4294967294.0);

	if (std::floor(n) != n)
	{
		throw runtime_error(string("Light integer is invalid: ") + name);
	}

	return static_cast<uint32_t>(n);
}
// 호출 위치 · Parse
// name로 지정한 JSON 값을 숫자 형식으로 읽는다.
static void Vector(const DATA_JSON_VALUE& row, const char* name, float* out, size_t count)
{
	const auto& v = Field(row, name);

	if (!v.Is_Array() || v.Get_Array().size() != count)
	{
		throw runtime_error(string("Light vector is invalid: ") + name);
	}

	for (size_t i = 0; i < count; ++i)
	{
		const auto& n = v.Get_Array()[i];

		// 판단 1. 예정된 성분 수와 숫자 형식을 둘 다 만족해야 벡터가 된다. NaN이나 무한대는 이후 장면 계산에 전달하지 않는다.
		if (!n.Is_Number() || !std::isfinite(n.Get_Number()) || std::abs(n.Get_Number()) > 100000.)
		{
			throw runtime_error(string("Light vector component is invalid: ") + name);
		}

		out[i] = static_cast<float>(n.Get_Number());
	}
}
// 대표 호출 위치 · CLightResourceCatalog::Validate_Resource
// s의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool Stable(string_view s)
{
	return !s.empty() && s.size() <= 128 &&
		   std::all_of(
			   s.begin(),
			   s.end(),
			   [](unsigned char c)
			   {
				   return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
						  c == '_' || c == '-';
			   });
}
// 대표 호출 위치 · CLightResourceCatalog::Load_Authored
// bytes를 JSON 값 root으로 해석한다. 해석 오류는 error에 전달한다.
static void Parse(const string& bytes, vector<LIGHT_RESOURCE>& records, uint32_t& revision, uint32_t& ordinal)
{
	DATA_JSON_VALUE root;
	string error;

	// 판단 1. Exact도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 호출자에게 예외를 전달한다.
	if (!CDataJson::Parse(bytes, root, error))
	{
		throw runtime_error(error);
	}

	Exact(root, {"schema", "formatVersion", "revision", "nextLightResourceOrdinal", "lights"});

	if (Text(root, "schema") != "lostark.light-resources" || Number(root, "formatVersion", 1, 1) != 1)
	{
		throw runtime_error("Unsupported light resource catalog.");
	}

	revision = UInt(root, "revision");
	ordinal = UInt(root, "nextLightResourceOrdinal");

	const auto& rows = Field(root, "lights");

	// 판단 2. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!rows.Is_Array() || rows.Get_Array().size() > 4096)
	{
		throw runtime_error("Invalid light resource count.");
	}

	unordered_set<string> ids;
	vector<LIGHT_RESOURCE> staged;

	// 판단 3. rows.Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& row : rows.Get_Array())
	{
		Exact(
			row,
			{"lightResourceId",
			 "displayName",
			 "kind",
			 "defaultAnchorKind",
			 "localOffset",
			 "localRotationDegrees",
			 "rangeMeters",
			 "falloffExponent",
			 "innerConeDegrees",
			 "outerConeDegrees",
			 "color",
			 "brightness"});
		LIGHT_RESOURCE r;
		r.strLightResourceId = Text(row, "lightResourceId");
		r.strDisplayName = Text(row, "displayName");
		r.strDefaultAnchorKind = Text(row, "defaultAnchorKind");

		const auto kind = Text(row, "kind");

		if (kind == "POINT")
		{
			r.eType = LIGHT::POINT;
		}
		else if (kind == "SPOT")
		{
			r.eType = LIGHT::SPOT;
		}
		else if (kind == "DIRECTIONAL")
		{
			r.eType = LIGHT::DIRECTIONAL;
		}
		else
		{
			throw runtime_error("Unsupported light kind: " + kind);
		}

		Vector(row, "localOffset", &r.vLocalOffset.x, 3);
		Vector(row, "localRotationDegrees", &r.vLocalRotationDegrees.x, 3);
		Vector(row, "color", &r.vColor.x, 4);
		r.fRangeMeters = static_cast<float>(Number(row, "rangeMeters", 0, 1000));
		r.fFalloffExponent = static_cast<float>(Number(row, "falloffExponent", 0.01, 64));
		r.fInnerConeDegrees = static_cast<float>(Number(row, "innerConeDegrees", 0, 89.9));
		r.fOuterConeDegrees = static_cast<float>(Number(row, "outerConeDegrees", 0, 89.9));
		r.fBrightness = static_cast<float>(Number(row, "brightness", 0, 64));

		// 판단 3-1. ids.insert도 r를 사용하므로 먼저 Validate_Resource의 결과를 확인한다. 호출자에게 예외를 전달한다.
		if (!CLightResourceCatalog::Validate_Resource(r, error))
		{
			throw runtime_error(error);
		}

		// 판단 3-2. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
		if (!ids.insert(r.strLightResourceId).second)
		{
			throw runtime_error("Duplicate light resource: " + r.strLightResourceId);
		}

		const string prefix = "light.runtime.";

		if (r.strLightResourceId.starts_with(prefix))
		{
			const auto suffix = r.strLightResourceId.substr(prefix.size());

			if (suffix.empty() || suffix[0] == '0' ||
				!std::all_of(
					suffix.begin(),
					suffix.end(),
					[](char c)
					{
						return c >= '0' && c <= '9';
					}) ||
				std::stoull(suffix) >= ordinal)
			{
				throw runtime_error("Light resource ordinal exceeds nextLightResourceOrdinal.");
			}
		}

		staged.push_back(std::move(r));
	}

	records = std::move(staged);
}
// 호출 위치 · CLightResourceCatalog::Save_Authored
// 출력 문서에 schema, lostark.light-resources, formatVersion 등을 정본 키 이름으로 기록한다. 문자열의 특수 문자는 CDataJson::Escape로 처리한다.
static string Serialize(const vector<LIGHT_RESOURCE>& rows, uint32_t revision, uint32_t ordinal)
{
	ostringstream o;
	o << std::setprecision(9);
	o << "{\n  \"schema\": \"lostark.light-resources\",\n  \"formatVersion\": 1,\n  \"revision\": " << revision
	  << ",\n  \"nextLightResourceOrdinal\": " << ordinal << ",\n  \"lights\": [";

	for (size_t i = 0; i < rows.size(); ++i)
	{
		const auto& r = rows[i];
		o << (i ? ",\n" : "\n") << "    {\"lightResourceId\": \"" << CDataJson::Escape(r.strLightResourceId)
		  << "\", \"displayName\": \"" << CDataJson::Escape(r.strDisplayName) << "\", \"kind\": \""
		  << CLightResourceCatalog::Kind_Name(r.eType) << "\", \"defaultAnchorKind\": \"" << r.strDefaultAnchorKind
		  << "\", \"localOffset\": [" << r.vLocalOffset.x << "," << r.vLocalOffset.y << "," << r.vLocalOffset.z
		  << "], \"localRotationDegrees\": [" << r.vLocalRotationDegrees.x << "," << r.vLocalRotationDegrees.y << ","
		  << r.vLocalRotationDegrees.z << "], \"rangeMeters\": " << r.fRangeMeters
		  << ", \"falloffExponent\": " << r.fFalloffExponent << ", \"innerConeDegrees\": " << r.fInnerConeDegrees
		  << ", \"outerConeDegrees\": " << r.fOuterConeDegrees << ", \"color\": [" << r.vColor.x << "," << r.vColor.y
		  << "," << r.vColor.z << "," << r.vColor.w << "], \"brightness\": " << r.fBrightness << "}";
	}

	o << "\n  ]\n}\n";

	return o.str();
}

NS_BEGIN(Client)
// 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Initialize
// 입력 status를 Reload_Runtime에 전달한다.
bool_t CLightResourceCatalog::Load_Runtime(string& status)
{
	if (!Reload_Runtime(status))
	{
		return false;
	}

	string authorStatus;

	if (!m_AuthoredReady && !Load_Authored(authorStatus))
	{
		m_Authored = m_Runtime;
		Rebuild_ResourceView();
		status += " Authoring unavailable: " + authorStatus;
	}

	return true;
}

// 대표 호출 위치 · CLightResourceCatalog::Load_Runtime
// rows의 내용을 m_Runtime로 이동해 보관한다. Refresh_MapResources에 m_MapAreaId, mapStatus를 인자로 전달한다.
bool_t CLightResourceCatalog::Reload_Runtime(string& status)
{
	try
	{
		vector<LIGHT_RESOURCE> rows;
		uint32_t rev = 1, next = 1;

		Parse(
			Read(CMapAssetCatalog::Get_MapDataRoot().parent_path() / L"Rendering/LightResources.runtime.json"),
			rows,
			rev,
			next);
		m_Runtime = std::move(rows);
		status = "Light runtime reloaded: " + std::to_string(m_Runtime.size());

		// 판단 1. 맵에 연결된 자원이 있는 경우에만 해당 영역을 다시 읽는다. 빈 영역 ID로 맵 리소스를 교체하지 않는다.
		if (!m_MapAreaId.empty())
		{
			string mapStatus;

			if (!Refresh_MapResources(m_MapAreaId, mapStatus))
			{
				status += " " + mapStatus;
			}
		}

		return true;
	}
	catch (const exception& e)
	{
		status = e.what();
		return false;
	}
}

// 대표 호출 위치 · CLightResourceCatalog::Load_Runtime
// rows의 내용을 m_Authored로 이동해 보관한다. CProjectDataRoot::Resolve에 L"Rendering/Authored/LightResources.json"를 인자로 전달한다.
bool_t CLightResourceCatalog::Load_Authored(string& status)
{
	try
	{
		const auto bytes = Read(CProjectDataRoot::Resolve(L"Rendering/Authored/LightResources.json"));
		vector<LIGHT_RESOURCE> rows;
		uint32_t rev = 1, next = 1;

		Parse(bytes, rows, rev, next);
		m_Authored = std::move(rows);
		m_Revision = rev;
		m_NextOrdinal = next;
		m_SourceBytes = bytes;
		m_AuthoredReady = true;
		Rebuild_ResourceView();
		status = "Light authoring loaded.";
		return true;
	}
	catch (const exception& e)
	{
		status = e.what();
		return false;
	}
}

// 제작용과 게시용의 같은 조명 필드를 리소스 목록에 노출한다.
static vector<LIGHT_RESOURCE> Collect_MapLights(const CMapLightDocument& document)
{
	vector<LIGHT_RESOURCE> rows;
	rows.reserve(document.Get_Lights().size());

	// 판단 1. rows에 넣을 값은 document.Get_Lights()의 각 항목에서 가져온다.
	for (const auto& light : document.Get_Lights())
	{
		LIGHT_RESOURCE row;
		row.strLightResourceId = light.lightId;
		row.strDisplayName = light.displayName;
		row.strDefaultAnchorKind = "MAP";
		row.eType = light.kind;
		row.vLocalOffset = light.position;
		row.vLocalRotationDegrees = light.rotationDegrees;
		row.fRangeMeters = light.radiusMeters;
		row.fFalloffExponent = light.falloffExponent;
		row.fInnerConeDegrees = light.innerConeDegrees;
		row.fOuterConeDegrees = light.outerConeDegrees;
		row.vColor = light.color;
		row.fBrightness = light.brightness;
		rows.push_back(std::move(row));
	}

	return rows;
}

bool_t CLightResourceCatalog::Refresh_RuntimeMapResources(const string& areaId, string& status)
{
	// 판단 1. Get_MapDataRoot 호출에 필요한 areaId의 조건을 먼저 확인한다. !Stable(areaId)인 경우에는 false를 반환한다.
	if (!Stable(areaId))
	{
		status = "Map resource Area ID is invalid.";
		return false;
	}

	CMapLightDocument runtime;
	const auto path = CMapAssetCatalog::Get_MapDataRoot() / (areaId + ".maplights.json");

	// 판단 2. m_MapAssetManager 갱신은 Load_Product 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!runtime.Load_Product(path, areaId, status))
	{
		return false;
	}

	if (runtime.Get_FormatVersion() != 2)
	{
		status = "Imported map lights are not reusable authored resources.";
		return false;
	}

	m_MapAssetManager = Collect_MapLights(runtime);

	if (m_MapAreaId != areaId)
	{
		m_MapAuthored = m_MapAssetManager;
	}

	m_MapAreaId = areaId;
	Rebuild_ResourceView();
	status = "Product map lights refreshed.";

	return true;
}

// 렌더링 도구가 요청할 때만 별도 저작본을 읽는다. 미게시 값은 실행용 목록에 덮어쓰지 않는다.
bool_t CLightResourceCatalog::Refresh_MapResources(const string& areaId, string& status)
{
	// 판단 1. m_MapAuthored 갱신에 필요한 areaId의 조건을 먼저 확인한다. !Refresh_RuntimeMapResources(areaId, status)인
	// 경우에는 false를 반환한다.
	if (!Refresh_RuntimeMapResources(areaId, status))
	{
		return false;
	}

	const auto path = CProjectDataRoot::Get() / L"Maps/Authoring" / areaId / (areaId + ".maplights.json");

	CMapLightDocument source;
	string sourceStatus;

	if (!source.Load(path, areaId, sourceStatus) || source.Get_FormatVersion() != 2)
	{
		status += " Source unavailable: " + sourceStatus;
		return true;
	}

	m_MapAuthored = Collect_MapLights(source);
	Rebuild_ResourceView();
	status = "Map light resources refreshed.";

	return true;
}

// 대표 호출 위치 · CLightResourceCatalog::Create
// m_ResourceView에서 strLightResourceId 값이 id와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const LIGHT_RESOURCE* CLightResourceCatalog::Find_Resource(string_view id) const
{
	const auto it = std::find_if(
		m_ResourceView.begin(),
		m_ResourceView.end(),
		[id](const auto& r)
		{
			return r.strLightResourceId == id;
		});

	return it == m_ResourceView.end() ? nullptr : &*it;
}

// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_FearPresentation
// m_Runtime를 순회해 조건에 맞는 항목의 &row를 반환한다. 찾지 못하면 nullptr다.
const LIGHT_RESOURCE* CLightResourceCatalog::Find_RuntimeResource(string_view id) const
{
	// 판단 1. m_Runtime에서 id에 대응하는 항목을 찾기 위해 row를 하나씩 대조한다.
	for (const auto& row : m_Runtime)
	{
		if (row.strLightResourceId == id)
		{
			return &row;
		}
	}

	for (const auto& row : m_MapAssetManager)
	{
		if (row.strLightResourceId == id)
		{
			return &row;
		}
	}

	return nullptr;
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightingWorkbench
// m_MapAuthored의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
bool_t CLightResourceCatalog::Is_MapResource(string_view id) const
{
	return std::any_of(
		m_MapAuthored.begin(),
		m_MapAuthored.end(),
		[id](const auto& r)
		{
			return r.strLightResourceId == id;
		});
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// 입력 r와 status를 Validate_Resource에 전달한다.
bool_t CLightResourceCatalog::Update(const LIGHT_RESOURCE& r, string& status)
{
	if (!m_AuthoredReady || !Validate_Resource(r, status))
	{
		return false;
	}

	// 판단 1. 같은 조명 리소스 ID가 이미 있는지 확인해 갱신 대상과 신규 항목을 구별한다. 하나의 저장 ID가 두 리소스를 가리키지 않게 한다.
	for (auto& existing : m_Authored)
	{
		if (existing.strLightResourceId == r.strLightResourceId)
		{
			existing = r;
			Rebuild_ResourceView();
			status = "Light draft updated.";
			return true;
		}
	}

	status = "Light resource is missing: " + r.strLightResourceId;

	return false;
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// Read(path)를 JSON 값 root으로 해석한다. 결과의 "presentationResources" 필드를 확인한다.
bool_t CLightResourceCatalog::Delete(string_view id, string& status)
{
	if (!m_AuthoredReady)
	{
		status = "Light authoring is not loaded.";
		return false;
	}

	const auto it = std::find_if(
		m_Authored.begin(),
		m_Authored.end(),
		[id](const auto& r)
		{
			return r.strLightResourceId == id;
		});

	// 판단 1. m_Authored의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (it == m_Authored.end())
	{
		status = "Light resource is missing.";
		return false;
	}

	try
	{
		const auto path = CProjectDataRoot::Resolve(L"KoukuSaydon/KoukuSaydonComposition.json");
		DATA_JSON_VALUE root;
		string error;
		string bytes;

		if (!CKoukuSaydonCompositionDocument::Read_Source(path, bytes, error) || !CDataJson::Parse(bytes, root, error))
		{
			status = "Cannot verify composition light references: " + error;
			return false;
		}

		const auto* rows = root.Find("presentationResources");

		// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 rows의 JSON 형식을 먼저 확인한다.
		if (rows && !rows->Is_Array())
		{
			status = "Composition resources are invalid; light preserved.";
			return false;
		}

		// 판단 3. rows->Get_Array()에서 id에 대응하는 항목을 찾기 위해 row를 하나씩 대조한다.
		if (rows)
		{
			for (const auto& row : rows->Get_Array())
			{
				const auto* asset = row.Find("assetId");

				if (asset && asset->Is_String() && asset->Get_String() == id)
				{
					status = "Light is referenced by Composition; remove its reference first.";
					return false;
				}
			}
		}
	}
	catch (const exception& e)
	{
		status = e.what();
		return false;
	}

	m_Authored.erase(it);
	Rebuild_ResourceView();
	status = "Light deleted from draft.";

	return true;
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// 변경 내용을 temp 임시 파일에 쓴 뒤 path 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t CLightResourceCatalog::Save_Authored(string& status)
{
	// 판단 1. Resolve 호출에 필요한 m_Revision의 조건을 먼저 확인한다. !m_AuthoredReady||m_Revision>=UINT32_MAX-1인 경우에는
	// false를 반환한다.
	if (!m_AuthoredReady || m_Revision >= UINT32_MAX - 1)
	{
		status = "Light authoring cannot be saved.";
		return false;
	}

	const auto path = CProjectDataRoot::Resolve(L"Rendering/Authored/LightResources.json");
	auto temp = path;
	temp += L".lighting-" + std::to_wstring(GetCurrentProcessId()) + L".tmp";

	try
	{
		const auto bytes = Serialize(m_Authored, m_Revision + 1, m_NextOrdinal);
		vector<LIGHT_RESOURCE> verified;
		uint32_t rev = 1, next = 1;

		Parse(bytes, verified, rev, next);

		if (Read(path) != m_SourceBytes)
		{
			status = "Light source changed on disk. Reload before saving; draft preserved.";
			return false;
		}

		{
			ofstream out(temp, std::ios::binary | std::ios::trunc);
			out << bytes;

			if (!out)
			{
				throw runtime_error("Cannot stage light source.");
			}
		}
		Parse(Read(temp), verified, rev, next);

		if (Read(path) != m_SourceBytes)
		{
			throw runtime_error("Light source changed during save; draft preserved.");
		}

		if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			throw runtime_error("Cannot replace light source.");
		}

		m_SourceBytes = bytes;
		m_Revision = rev;
		status = "Light resources saved at revision " + std::to_string(rev) + ". Publish to update Product.";
		return true;
	}
	catch (const exception& e)
	{
		error_code ec;
		std::filesystem::remove(temp, ec);
		status = e.what();
		return false;
	}
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// Run_Publisher에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CLightResourceCatalog::Publish_Runtime(string& status) const
{
	return Run_Publisher(L"Tools/RenderingPipeline/Publish-LightResources.ps1", L"-Mode Publish", status);
}

// 대표 호출 위치 · Parse
// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다.
bool_t CLightResourceCatalog::Validate_Resource(const LIGHT_RESOURCE& r, string& status)
{
	const auto finite = [](float n, float a, float b)
	{
		return std::isfinite(n) && n >= a && n <= b;
	};

	// 판단 1. Parse에서 이 반환값을 받으면 staged.push_back 단계에 들어가기 전에 반환한다.
	if (!Stable(r.strLightResourceId) || r.strDisplayName.empty() || r.strDisplayName.size() > 256 ||
		MultiByteToWideChar(
			CP_UTF8,
			MB_ERR_INVALID_CHARS,
			r.strDisplayName.data(),
			static_cast<int>(r.strDisplayName.size()),
			nullptr,
			0) == 0 ||
		(r.strDefaultAnchorKind != "MAP" && r.strDefaultAnchorKind != "PLAYER" && r.strDefaultAnchorKind != "BOSS") ||
		!finite(r.fBrightness, 0, 64) || !finite(r.fFalloffExponent, 0.01f, 64))
	{
		status = "Invalid light identity, anchor, brightness or falloff: " + r.strLightResourceId;
		return false;
	}

	for (float v :
		 {r.vLocalOffset.x,
		  r.vLocalOffset.y,
		  r.vLocalOffset.z,
		  r.vLocalRotationDegrees.x,
		  r.vLocalRotationDegrees.y,
		  r.vLocalRotationDegrees.z})
	{
		if (!finite(v, -100000, 100000))
		{
			status = "Invalid light transform: " + r.strLightResourceId;
			return false;
		}
	}

	for (float v : {r.vColor.x, r.vColor.y, r.vColor.z, r.vColor.w})
	{
		if (!finite(v, 0, 1))
		{
			status = "Invalid light color: " + r.strLightResourceId;
			return false;
		}
	}

	if ((r.eType != LIGHT::POINT && r.eType != LIGHT::SPOT && r.eType != LIGHT::DIRECTIONAL) ||
		!finite(r.fRangeMeters, r.eType == LIGHT::DIRECTIONAL ? 0.f : 0.01f, 1000) ||
		!finite(r.fInnerConeDegrees, 0, 89.9f) || !finite(r.fOuterConeDegrees, 0, 89.9f) ||
		(r.eType == LIGHT::SPOT && (r.fInnerConeDegrees <= 0 || r.fInnerConeDegrees > r.fOuterConeDegrees)) ||
		(r.eType != LIGHT::SPOT && (r.fInnerConeDegrees != 0 || r.fOuterConeDegrees != 0)) ||
		(r.eType == LIGHT::DIRECTIONAL &&
		 (r.fRangeMeters != 0 || r.vLocalOffset.x != 0 || r.vLocalOffset.y != 0 || r.vLocalOffset.z != 0)))
	{
		status = "Invalid light type, range or cone: " + r.strLightResourceId;
		return false;
	}

	return true;
}

// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// Validate_Resource에서 r, status를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CLightResourceCatalog::Try_BuildLightDesc(
	const LIGHT_RESOURCE& r, const float4x4_t& pivot, f32_t multiplier, LIGHT_DESC& out, string& status)
{
	// 판단 1. multiplier가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Validate_Resource(r, status) || !std::isfinite(multiplier) || multiplier < 0 || multiplier > 64)
	{
		return false;
	}

	const float* values = &pivot._11;

	for (size_t i = 0; i < 16; ++i)
	{
		if (!std::isfinite(values[i]))
		{
			status = "Light anchor contains a non-finite value.";
			return false;
		}
	}

	matrix_t basis = XMLoadFloat4x4(&pivot);

	for (size_t i = 0; i < 3; ++i)
	{
		const float lengthSquared = XMVectorGetX(XMVector3LengthSq(basis.r[i]));

		if (!std::isfinite(lengthSquared) || lengthSquared < 0.000001f)
		{
			status = "Light anchor has an invalid axis.";
			return false;
		}

		basis.r[i] = XMVector3Normalize(basis.r[i]);
	}

	const matrix_t local = XMMatrixRotationRollPitchYaw(
							   XMConvertToRadians(r.vLocalRotationDegrees.x),
							   XMConvertToRadians(r.vLocalRotationDegrees.y),
							   XMConvertToRadians(r.vLocalRotationDegrees.z)) *
						   XMMatrixTranslation(r.vLocalOffset.x, r.vLocalOffset.y, r.vLocalOffset.z) * basis;
	LIGHT_DESC light{};
	light.eType = r.eType;
	XMStoreFloat4(&light.vPosition, XMVectorSetW(local.r[3], 1.f));
	XMStoreFloat4(&light.vDirection, XMVectorSetW(XMVector3Normalize(local.r[2]), 0.f));
	light.fRange = r.fRangeMeters;
	light.fFalloffExponent = r.fFalloffExponent;
	light.vDiffuse = {
		r.vColor.x * r.fBrightness * multiplier,
		r.vColor.y * r.fBrightness * multiplier,
		r.vColor.z * r.fBrightness * multiplier,
		1.f};
	light.vAmbient = {0, 0, 0, 0};
	light.vSpecular = {0, 0, 0, 0};
	light.fSpotInnerCos = std::cos(XMConvertToRadians(r.fInnerConeDegrees));
	light.fSpotOuterCos = std::cos(XMConvertToRadians(r.fOuterConeDegrees));

	for (float value :
		 {light.vPosition.x,
		  light.vPosition.y,
		  light.vPosition.z,
		  light.vDirection.x,
		  light.vDirection.y,
		  light.vDirection.z,
		  light.vDiffuse.x,
		  light.vDiffuse.y,
		  light.vDiffuse.z})
	{
		if (!std::isfinite(value))
		{
			status = "Resolved light transform/color is not finite.";
			return false;
		}
	}

	// 판단 2. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
	if (XMVectorGetX(XMVector3LengthSq(XMLoadFloat4(&light.vDirection))) < 0.000001f)
	{
		status = "Resolved light direction is zero.";
		return false;
	}

	out = light;

	return true;
}

// 호출 위치 · CKoukuSaydonPresentationPlayer::Collect_FrameLights(KoukuSaydonPresentationPlayer.cpp)
// resource.vLocalRotationDegrees.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool_t CLightResourceCatalog::Try_BuildAnchoredLightDesc(
	const LIGHT_RESOURCE& resource,
	const string_view anchorKind,
	const float4x4_t& pivot,
	const f32_t anchorHeight,
	const f32_t multiplier,
	LIGHT_DESC& out,
	string& status)
{
	if (anchorKind != "MAP" && anchorKind != "BOSS" && anchorKind != "PLAYER" && anchorKind != "WORLD")
	{
		status = "Light requires a MAP, BOSS, PLAYER or WORLD anchor.";
		return false;
	}

	if (anchorKind == "MAP" || resource.strDefaultAnchorKind != "MAP" || resource.eType == LIGHT::DIRECTIONAL)
	{
		return Try_BuildLightDesc(resource, pivot, multiplier, out, status);
	}

	// 판단 1. anchorHeight가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Validate_Resource(resource, status) || !std::isfinite(anchorHeight))
	{
		if (!std::isfinite(anchorHeight))
		{
			status = "Map light target height is not finite.";
		}

		return false;
	}

	auto anchored = resource;
	const float height = resource.vLocalOffset.y - anchorHeight;
	anchored.vLocalOffset = {0.f, height, 0.f};

	// 판단 2. LIGHT::SPOT 상태에 들어온 경우의 동작은 XMMatrixRotationRollPitchYaw 호출로 처리한다.
	if (resource.eType == LIGHT::SPOT)
	{
		const matrix_t rotation = XMMatrixRotationRollPitchYaw(
			XMConvertToRadians(resource.vLocalRotationDegrees.x),
			XMConvertToRadians(resource.vLocalRotationDegrees.y),
			XMConvertToRadians(resource.vLocalRotationDegrees.z));
		const vector_t direction = XMVector3Normalize(rotation.r[2]);
		const float vertical = XMVectorGetY(direction);
		const float distance = std::abs(vertical) > 0.000001f ? -height / vertical : -1.f;

		// 판단 2-1. distance가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(distance) || distance <= 0.f || distance > resource.fRangeMeters)
		{
			status = "Map spotlight center ray cannot reach this actor height within its saved range.";
			return false;
		}

		XMStoreFloat3(&anchored.vLocalOffset, XMVectorScale(direction, -distance));
	}

	return Try_BuildLightDesc(anchored, pivot, multiplier, out, status);
}

// 대표 호출 위치 · Serialize
// type의 LIGHT::DIRECTIONAL 분기는 "DIRECTIONAL"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char* CLightResourceCatalog::Kind_Name(LIGHT type)
{
	// 판단 1. type의 각 값에 대응하는 문자열을 여기서 선택한다. LIGHT::DIRECTIONAL에는 "DIRECTIONAL"이 대응한다.
	switch (type)
	{
	case LIGHT::DIRECTIONAL:
		return "DIRECTIONAL";
	case LIGHT::POINT:
		return "POINT";
	case LIGHT::SPOT:
		return "SPOT";
	default:
		return "INVALID";
	}
}

// 대표 호출 위치 · CLightResourceCatalog::Publish_Runtime
bool_t CLightResourceCatalog::Run_Publisher(
	const std::filesystem::path& relativeScript, const wstring& arguments, string& status)
{
	// 판단 1. 조명 게시기를 실행해 제한 시간 안에 끝났는지 확인하고 종료 코드 또는 대기 시간 초과를 상태로 반환한다.
	const auto root = CProjectDataRoot::Get().parent_path();

	const auto script = root / relativeScript;

	if (!std::filesystem::is_regular_file(script))
	{
		status = "Light publisher is missing.";
		return false;
	}

	wstring command =
		L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + script.wstring() + L"\" " + arguments;
	const auto process = Client::CToolProcessRunner{}.Start(command, root.c_str());

	if (!process.hProcess)
	{
		status = "Cannot start light publisher.";
		return false;
	}

	const DWORD wait = WaitForSingleObject(process.hProcess, 60000);
	DWORD code = 1;
	const bool ok = wait == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &code) && code == 0;

	CloseHandle(process.hProcess);
	status =
		ok ? "Light publish completed. Reload Runtime to apply."
		: wait == WAIT_TIMEOUT
			? "Publisher is still running; runtime was not reloaded. Wait for its completion before publishing again."
			: "Light publish failed: " + std::to_string(code);

	return ok;
}

// 대표 호출 위치 · CLightResourceCatalog::Create
// 공통 저작 조명 목록을 복사한 뒤 맵 전용 저작 조명을 이어 붙여 소비자에게 보여 줄 통합 리소스 목록을 다시 만든다.
void CLightResourceCatalog::Rebuild_ResourceView()
{
	m_ResourceView = m_Authored;
	m_ResourceView.insert(m_ResourceView.end(), m_MapAuthored.begin(), m_MapAuthored.end());
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightingWorkbench
// Validate_Resource(r,status) 검사를 통과하지 못한 경우 또는 Find_Resource(r.strLightResourceId) 검사를 통과한 경우 false를 반환한다. r.strLightResourceId 값을 인자 id에 기록한다.
bool_t CLightResourceCatalog::Create(const string& name, const string& anchor, LIGHT type, string& id, string& status)
{
	if (!m_AuthoredReady || m_Authored.size() >= 4096 || m_NextOrdinal >= UINT32_MAX - 1)
	{
		status = "Light authoring is unavailable or full.";
		return false;
	}

	LIGHT_RESOURCE r;
	r.strLightResourceId = "light.runtime." + std::to_string(m_NextOrdinal);
	r.strDisplayName = name;
	r.strDefaultAnchorKind = anchor;
	r.eType = type;

	if (type != LIGHT::SPOT)
	{
		r.fInnerConeDegrees = 0;
		r.fOuterConeDegrees = 0;
	}

	if (type == LIGHT::DIRECTIONAL)
	{
		r.vLocalOffset = {0, 0, 0};
		r.fRangeMeters = 0;
	}

	// 판단 1. m_Authored.push_back 호출에 필요한 strLightResourceId의 조건을 먼저 확인한다.
	// !Validate_Resource(r,status)||Find_Resource(r.strLightResourceId)인 경우에는 false를 반환한다.
	if (!Validate_Resource(r, status) || Find_Resource(r.strLightResourceId))
	{
		return false;
	}

	id = r.strLightResourceId;
	m_Authored.push_back(std::move(r));
	++m_NextOrdinal;
	Rebuild_ResourceView();
	status = "Light created.";

	return true;
}
NS_END
