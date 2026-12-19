// 호출자가 사용하는 경로 조회 계약과 Windows·Engine 공통 타입을 가져온다.
#include "ProjectDataRoot.h"
#include "Client_StdDefines.h"
#include "DataJson.h"

// Windows 경로 구성 요소를 대소문자 구분 없이 비교할 때 사용한다.
#include <cwctype>

// 호출 위치 · CProjectDataRoot::Get
static filesystem::path ReadEnvironmentPath(const wchar_t* pName)
{
	// 판단 1. 루트 선택 함수가 환경 변수의 경로를 읽는다. 비어 있거나 버퍼보다 긴 값은 빈 경로로 거부한다.
	wchar_t value[32768]{};
	const DWORD length = GetEnvironmentVariableW(pName, value, static_cast<DWORD>(std::size(value)));

	if (0 == length || length >= std::size(value))
	{
		return {};
	}

	return filesystem::path(value).lexically_normal();
}

// 현재 작업 디렉터리와 무관하게 실행 파일 위치를 기준으로 배포 폴더를 찾는다.
// 호출 위치 · CProjectDataRoot::Get
static filesystem::path GetModuleDirectory()
{
	// 판단 1. API 실패는 빈 경로다.
	wchar_t modulePath[32768]{};
	const DWORD length = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(std::size(modulePath)));

	if (0 == length || length >= std::size(modulePath))
	{
		return {};
	}

	return filesystem::path(modulePath).parent_path();
}

// 호출 위치 · CProjectDataRoot::Resolve
static filesystem::path Canonicalize(const filesystem::path& path)
{
	// 판단 1. 존재하는 경로를 우선 정규화하고, 실패하면 절대 경로의 어휘 정규화로 새 문서 경로도 처리한다.
	error_code error;
	filesystem::path resolved = filesystem::weakly_canonical(path, error);

	if (!error)
	{
		return resolved;
	}

	error.clear();
	resolved = filesystem::absolute(path, error);

	return error ? filesystem::path{} : resolved.lexically_normal();
}

// 경로 요소를 대소문자 구분 없이 비교한다.
// 호출 위치 · Is_Descendant
static bool_t EqualComponent(const filesystem::path& left, const filesystem::path& right)
{
	// 판단 1. 같은 접두사의 다른 디렉터리를 허용하지 않도록 요소별로 검사한다.
	const wstring leftValue = left.native();
	const wstring rightValue = right.native();

	if (leftValue.size() != rightValue.size())
	{
		return false;
	}

	for (size_t index = 0; index < leftValue.size(); ++index)
	{
		if (towlower(leftValue[index]) != towlower(rightValue[index]))
		{
			return false;
		}
	}

	return true;
}

// 후보가 root의 모든 요소를 공유하는 자손인지 검사한다. root 자체를 파일 대상으로 반환하지 않는다.
// 호출 위치 · CProjectDataRoot::Resolve
static bool_t Is_Descendant(const filesystem::path& root, const filesystem::path& candidate)
{
	auto rootIterator = root.begin();
	auto candidateIterator = candidate.begin();

	for (; rootIterator != root.end(); ++rootIterator, ++candidateIterator)
	{
		if (candidateIterator == candidate.end() || !EqualComponent(*rootIterator, *candidateIterator))
		{
			return false;
		}
	}

	return candidateIterator != candidate.end();
}

NS_BEGIN(Client)
// MapTool 저장과 게시가 같은 실명 폴더를 사용한다. 원본 지형과 배포 데이터는 경로를 바꾸지 않는다.
static filesystem::path Resolve_MapAuthoringPath(const filesystem::path& root, const filesystem::path& relativePath)
{
	const auto parent = relativePath.parent_path();
	const auto file = relativePath.filename();
	const wstring name = file.wstring();
	const auto dot = name.find(L'.');
	const wstring suffix = dot == wstring::npos ? wstring{} : name.substr(dot);
	filesystem::path child;
	wstring area;

	if (parent.parent_path() == L"Worlds" && (suffix == L".world.json" || name == L"StageMarkers.json"))
	{
		area = parent.filename().wstring();
		child = L"World" / file;
	}
	else if (
		parent == L"Navigation" && (file.extension() == L".navpaint" || file.extension() == L".navblockers" ||
									file.extension() == L".navregions" || suffix == L".navgrid.json"))
	{
		area = name.substr(0, name.find(L'.'));

		const auto extension = file.extension().wstring();
		const auto region = file.stem().wstring().substr(area.size());
		wstring leaf;

		if (suffix == L".navgrid.json")
		{
			leaf = L"Grid.navgrid.json";
		}
		else if (extension == L".navpaint")
		{
			leaf = L"Paint" + region + extension;
		}
		else if (extension == L".navblockers")
		{
			leaf = L"Blockers" + region + extension;
		}
		else
		{
			leaf = L"Regions" + region + extension;
		}

		child = filesystem::path(L"Navigation") / leaf;
	}
	else if (
		parent.parent_path() == L"Maps/Authoring" &&
		(suffix == L".mapplacements" || suffix == L".worldsequences.json") &&
		name == parent.filename().wstring() + suffix)
	{
		area = parent.filename().wstring();
		child = L"Placements/Scene" / file;
	}
	else
	{
		return relativePath;
	}

	// 목록이 없는 독립 검사 프로젝트는 기존 경로를 쓴다. 손상된 목록은 저장 대상이 될 수 없다.
	if (area.empty() ||
		area.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != wstring::npos)
	{
		return {};
	}

	const auto catalog = root / L"Catalog/Maps.json";
	error_code ec;

	if (!filesystem::exists(catalog, ec))
	{
		if (ec)
		{
			return {};
		}

		const auto maps = root / L"Maps";

		if (!filesystem::exists(maps, ec))
		{
			return ec ? filesystem::path{} : relativePath;
		}

		filesystem::directory_iterator it(maps, ec);

		for (; !ec && it != filesystem::directory_iterator{}; it.increment(ec))
		{
			if (it->is_directory(ec) && filesystem::exists(it->path() / L"Map.json", ec))
			{
				return {};
			}

			if (ec)
			{
				return {};
			}
		}

		return ec ? filesystem::path{} : relativePath;
	}

	ifstream input(catalog, std::ios::binary);
	const string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	DATA_JSON_VALUE routes;
	string error;

	if (input.bad() || !CDataJson::Parse(text, routes, error))
	{
		return {};
	}

	const auto* schema = routes.Find("schema");
	const auto* version = routes.Find("formatVersion");
	const auto* areas = routes.Find("areas");
	const auto* entry = areas ? areas->Find(filesystem::path(area).string()) : nullptr;
	const auto* folder = entry ? entry->Find("folder") : nullptr;

	if (!schema || !schema->Is_String() || schema->Get_String() != "lostark.map-folders" || !version ||
		!version->Is_Number() || version->Get_Number() != 1.0 || !folder || !folder->Is_String())
	{
		return {};
	}

	const string& alias = folder->Get_String();
	const string letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

	if (alias.empty() || letters.find(alias.front()) == string::npos ||
		alias.find_first_not_of(letters + "0123456789_") != string::npos)
	{
		return {};
	}

	if (child.parent_path() == L"Placements/Scene")
	{
		child = child.parent_path() / (filesystem::path(alias).wstring() + suffix);
	}

	const auto target = filesystem::path(L"Maps") / alias / child;

	// 기존 파일을 옮긴 맵에서 일부가 사라져도 구형 원본으로 저장 경로를 되돌리지 않는다.
	if (!filesystem::is_regular_file(root / L"Maps" / alias / L"Map.json", ec))
	{
		return {};
	}

	if (filesystem::exists(root / relativePath, ec) && !filesystem::is_regular_file(root / target, ec))
	{
		return {};
	}

	if (ec)
	{
		return {};
	}

	return target;
}

// 저작 문서 소비자가 Data 정본을 찾는다.
// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
filesystem::path CProjectDataRoot::Get()
{
	// 판단 1. 명시 환경 변수를 우선하고 실행 파일부터 상위 폴더를 탐색한다.
	const filesystem::path configured = ReadEnvironmentPath(L"LOSTARK_PROJECT_DATA_ROOT");

	if (!configured.empty())
	{
		return configured;
	}

	// 현재 작업 디렉터리 변화에 영향받지 않으며, 파일시스템 루트에서 탐색을 끝낸다.
	for (filesystem::path current = GetModuleDirectory(); !current.empty(); current = current.parent_path())
	{
		const filesystem::path candidate = current / L"Data";

		if (filesystem::is_directory(candidate))
		{
			return candidate.lexically_normal();
		}

		if (current == current.root_path())
		{
			break;
		}
	}

	// 탐색에 실패하면 기존 Client/Bin 배치 기준의 후보를 반환한다. 이 경로의 존재는 보장하지 않는다.
	return GetModuleDirectory().parent_path().parent_path().parent_path() / L"Data";
}

// 호출자가 넘긴 Data 상대 경로를 정규화하고 자손 여부를 확인한다.
// 실패하면 빈 경로를 반환하며 실제 문서 읽기·쓰기와 오류 표시는 호출자에게 남긴다.
// 대표 호출 위치 · BalanceTool.cpp의 ReadJson
filesystem::path CProjectDataRoot::Resolve(const filesystem::path& relativePath)
{
	if (relativePath.empty() || relativePath.is_absolute() || relativePath.has_root_path())
	{
		return {};
	}

	// 결합 전후를 모두 정규화하여 .. 또는 실제 경로 해석으로 Data 밖에 도달하는 입력을 거부한다.
	const filesystem::path root = Canonicalize(Get());
	const auto selected = Resolve_MapAuthoringPath(root, relativePath);

	if (selected.empty())
	{
		return {};
	}

	const filesystem::path candidate = Canonicalize(root / selected);

	// 판단 1. 입력 root.empty() || candidate.empty() || !Is_Descendant(root, candidate)에 대응하는 반환값은 {}이다. 이
	// 조건을 통과하지 않은 입력에는 candidate를 사용한다.
	if (root.empty() || candidate.empty() || !Is_Descendant(root, candidate))
	{
		return {};
	}

	return candidate;
}
NS_END
