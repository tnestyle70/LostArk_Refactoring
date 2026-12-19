#include "AreaLightAuthoringSession.h"
#include "Client_StdDefines.h"
#include "LightResourceCatalog.h"
#include "ProjectDataRoot.h"
#include "Loading_MapCatalog.h"
#include "DataJson.h"
#include "KoukuSaydonCompositionDocument.h"

// 대표 호출 위치 · CAreaLightAuthoringSession::Open
// path 경로를 바이너리 스트림 in으로 열어 읽는다.
static string ReadMapLightSource(const std::filesystem::path& path)
{
	ifstream in(path, std::ios::binary);

	if (!in)
	{
		throw runtime_error("Cannot read map lights: " + path.string());
	}

	ostringstream out;
	out << in.rdbuf();

	if (in.bad())
	{
		throw runtime_error("Cannot read complete map lights.");
	}

	return out.str();
}
NS_BEGIN(Client)
// 대표 호출 위치 · CAreaLightAuthoringSession::Reload
// staged의 내용을 m_Document로 이동해 보관한다. areaId의 원소 중 모든 원소가 조건을 충족하는지 검사한다.

bool_t CAreaLightAuthoringSession::Open(const string& areaId, string& status)
{
	if (areaId.empty() || !std::all_of(
							  areaId.begin(),
							  areaId.end(),
							  [](char c)
							  {
								  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
										 c == '_';
							  }))
	{
		status = "Map light Area ID is invalid.";
		return false;
	}

	const auto path = CProjectDataRoot::Get() / L"Maps/Authoring" / std::filesystem::path(areaId) /
					  std::filesystem::path(areaId + ".maplights.json");

	try
	{
		const auto bytes = ReadMapLightSource(path);
		CMapLightDocument staged;

		// 판단 1. m_Path 갱신에 필요한 staged의 조건을 먼저 확인한다. !staged.Parse(bytes,areaId,status)인 경우에는 false를 반환한다.
		if (!staged.Parse(bytes, areaId, status))
		{
			return false;
		}

		auto preview = std::make_shared<CMapLightPresentationRuntime>();

		if (!preview->Replace_Document(staged))
		{
			status = preview->Get_Status();
			return false;
		}

		m_Path = path;
		m_SourceBytes = bytes;
		m_Document = std::move(staged);
		m_Preview = std::move(preview);
		return true;
	}
	catch (const exception& e)
	{
		status = e.what();
		return false;
	}
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// area, status를 Open에 넘긴다.
bool_t CAreaLightAuthoringSession::Reload(string& status)
{
	const auto area = Get_AreaId();

	return Open(area, status);
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// it 값이 rows.end()와 같은 경우 false를 반환한다. m_Document.Get_NextLightOrdinal(), status를 Commit에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CAreaLightAuthoringSession::Update(const MAP_POINT_LIGHT_RECORD& r, string& status)
{
	auto rows = m_Document.Get_Lights();
	const auto it = std::find_if(
		rows.begin(),
		rows.end(),
		[&r](const auto& row)
		{
			return row.lightId == r.lightId;
		});

	// 판단 1. rows의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (it == rows.end())
	{
		status = "Map light is missing.";
		return false;
	}

	*it = r;

	return Commit(std::move(rows), m_Document.Get_NextLightOrdinal(), status);
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// 저장된 쿠크 저작 세대를 JSON 값 composition으로 해석한다. 결과의 "presentationResources" 필드를 확인한다.
bool_t CAreaLightAuthoringSession::Delete(const string& id, string& status)
{
	try
	{
		DATA_JSON_VALUE composition;
		string error;
		const auto path = CProjectDataRoot::Resolve(L"KoukuSaydon/KoukuSaydonComposition.json");
		string bytes;

		if (!CKoukuSaydonCompositionDocument::Read_Source(path, bytes, error) ||
			!CDataJson::Parse(bytes, composition, error))
		{
			status = "Cannot verify Composition references; map light preserved: " + error;
			return false;
		}

		const auto* resources = composition.Find("presentationResources");

		// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 resources의 JSON 형식을 먼저 확인한다.
		if (resources && !resources->Is_Array())
		{
			status = "Composition resources are invalid; map light preserved.";
			return false;
		}

		// 판단 2. resources->Get_Array()에서 id에 대응하는 항목을 찾기 위해 row를 하나씩 대조한다.
		if (resources)
		{
			for (const auto& row : resources->Get_Array())
			{
				const auto* asset = row.Find("assetId");

				if (asset && asset->Is_String() && asset->Get_String() == id)
				{
					status = "Map light is referenced by Composition; remove that reference before deleting.";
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

	auto rows = m_Document.Get_Lights();
	const auto it = std::find_if(
		rows.begin(),
		rows.end(),
		[&id](const auto& row)
		{
			return row.lightId == id;
		});

	// 판단 3. rows의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (it == rows.end())
	{
		status = "Map light is missing.";
		return false;
	}

	rows.erase(it);

	return Commit(std::move(rows), m_Document.Get_NextLightOrdinal(), status);
}

// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// 변경 내용을 temp 임시 파일에 쓴 뒤 m_Path 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t CAreaLightAuthoringSession::Save_Authored(string& status)
{
	if (!Is_Open() || Is_ReadOnly())
	{
		status = "Imported map lights are read-only.";
		return false;
	}

	auto temp = m_Path;
	temp += L".lighting-" + std::to_wstring(GetCurrentProcessId()) + L".tmp";

	try
	{
		const auto bytes = m_Document.Serialize();
		CMapLightDocument verified;

		// 판단 1. m_SourceBytes 갱신은 Parse 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (!verified.Parse(bytes, Get_AreaId(), status))
		{
			return false;
		}

		// 판단 2. m_SourceBytes 갱신에 필요한 m_Path의 조건을 먼저 확인한다. ReadMapLightSource(m_Path)!=m_SourceBytes인 경우에는
		// false를 반환한다.
		if (ReadMapLightSource(m_Path) != m_SourceBytes)
		{
			status = "Map light source changed on disk; draft preserved. Reload first.";
			return false;
		}

		{
			ofstream out(temp, std::ios::binary | std::ios::trunc);
			out << bytes;

			if (!out)
			{
				throw runtime_error("Map light staging write failed.");
			}
		}

		if (!verified.Load(temp, Get_AreaId(), status))
		{
			throw runtime_error(status);
		}

		if (ReadMapLightSource(m_Path) != m_SourceBytes)
		{
			throw runtime_error("Map light source changed during save; draft preserved.");
		}

		if (!MoveFileExW(temp.c_str(), m_Path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			throw runtime_error("Map light atomic save failed.");
		}

		m_SourceBytes = bytes;
		status = "Map lights saved. Publish then Reload Runtime to apply.";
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

// 대표 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightDetail
// Is_Open 검사를 통과하지 못한 경우 또는 Is_ReadOnly 검사를 통과한 경우 false를 반환한다.
bool_t CAreaLightAuthoringSession::Publish_Runtime(string& status) const
{
	if (!Is_Open() || Is_ReadOnly())
	{
		status = "Map light source is not writable.";
		return false;
	}

	const wstring area(Get_AreaId().begin(), Get_AreaId().end());

	return CLightResourceCatalog::Run_Publisher(
		L"Tools/MapPipeline/Publish-MapAuthoring.ps1",
		L"-AreaId " + area + L" -Scope Lights -Mode Publish",
		status);
}

// 대표 호출 위치 · CAreaLightAuthoringSession::Create
// staged의 내용을 m_Document로 이동해 보관한다.
bool_t CAreaLightAuthoringSession::Commit(vector<MAP_POINT_LIGHT_RECORD> rows, uint32_t next, string& status)
{
	CMapLightDocument staged = m_Document;

	// 판단 1. m_Document 갱신에 필요한 staged의 조건을 먼저 확인한다. !staged.Replace_Authored(rows,next,status)인 경우에는
	// false를 반환한다.
	if (!staged.Replace_Authored(rows, next, status))
	{
		return false;
	}

	if (!m_Preview || !m_Preview->Replace_Document(staged))
	{
		status = "Map light preview is unavailable.";
		return false;
	}

	m_Document = std::move(staged);
	status = "Map light draft updated.";

	return true;
}

// 호출 위치 · RenderingWorkbench_Lighting.cpp의 CRenderingWorkbench::RenderLightingWorkbench
// r.lightId 값을 인자 outId에 기록한다.
bool_t CAreaLightAuthoringSession::Create(
	const string& name, LIGHT type, const float3_t& pos, string& outId, string& status)
{
	// 판단 1. Get_Lights 호출에 필요한 m_Document의 조건을 먼저 확인한다.
	// !Is_Open()||Is_ReadOnly()||m_Document.Get_NextLightOrdinal()>=UINT32_MAX-1인 경우에는 false를 반환한다.
	if (!Is_Open() || Is_ReadOnly() || m_Document.Get_NextLightOrdinal() >= UINT32_MAX - 1)
	{
		status = "Map light source is not writable.";
		return false;
	}

	auto rows = m_Document.Get_Lights();
	MAP_POINT_LIGHT_RECORD r;
	r.lightId = "light." + Get_AreaId() + "." + std::to_string(m_Document.Get_NextLightOrdinal());
	r.displayName = name;
	r.kind = type;
	r.position = pos;
	r.radiusMeters = 16;
	r.falloffExponent = 2;
	r.brightness = 4;

	if (type == LIGHT::SPOT)
	{
		r.rotationDegrees = {90, 0, 0};
		r.innerConeDegrees = 12;
		r.outerConeDegrees = 26;
	}
	else if (type == LIGHT::DIRECTIONAL)
	{
		r.position = {0, 0, 0};
		r.rotationDegrees = {90, 0, 0};
		r.radiusMeters = 0;
	}

	rows.push_back(r);

	if (!Commit(std::move(rows), m_Document.Get_NextLightOrdinal() + 1, status))
	{
		return false;
	}

	outId = r.lightId;

	return true;
}
NS_END
