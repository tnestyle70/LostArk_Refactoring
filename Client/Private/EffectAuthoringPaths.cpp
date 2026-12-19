#include "EffectAuthoringPaths.h"
#include "Client_StdDefines.h"
#include "DataParser.h"

NS_BEGIN(EffectAuthoringPathsPrivate)
using PATH = std::filesystem::path;
using NAMES = map<string, string, std::less<>>;

// 파일 목록·자산 ID 색인과 이를 계산한 경로·수정 시각·크기를 함께 둔다. 색인이 현재 입력에서 나온 것인지 다시 확인하는 데 쓴다.
struct PATH_INDEX final
{
	PATH path;
	std::filesystem::file_time_type modified;
	std::uintmax_t size = 0;
	NAMES filenames;
	NAMES assetIds;
};

bool Valid_Stem(const string& value)
{
	return value.starts_with("effect.") && value.back() != '.' && value.find("..") == string::npos &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](char c)
			   {
				   return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
			   });
}

// 완전히 읽고 양방향 중복까지 확인한 사본만 교체한다. worker와 도구가 캐시 참조를 보관하지 않는다.
bool Read_Index(
	const PATH& path, const std::filesystem::file_time_type modified, std::uintmax_t size, PATH_INDEX& result)
{
	if (size > 4u * 1024u * 1024u)
	{
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), {}};
	Engine::DATA_JSON_VALUE root;
	string error;

	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (input.bad() || text.size() != size || !Engine::CDataParser::Parse(text, root, error) || !root.Is_Object() ||
		root.Get_Object().size() != 3u)
	{
		return false;
	}

	const auto* schema = root.Find("schema");
	const auto* version = root.Find("formatVersion");
	const auto* paths = root.Find("paths");

	if (!schema || !schema->Is_String() || schema->Get_String() != "lostark.effect-authoring-paths" || !version ||
		!version->Is_Number() || version->Get_Number() != 1 || !paths || !paths->Is_Object())
	{
		return false;
	}

	PATH_INDEX next{path, modified, size, {}, {}};

	for (const auto& [id, name] : paths->Get_Object())
	{
		// 판단 2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 name의 JSON 형식을 먼저 확인한다.
		if (!Valid_Stem(id) || !name.Is_String() || !Valid_Stem(name.Get_String()) || paths->Find(name.Get_String()) ||
			!next.assetIds.emplace(name.Get_String(), id).second)
		{
			return false;
		}

		next.filenames.emplace(id, name.Get_String());
	}

	result = std::move(next);

	return true;
}

string Lookup_AssetId(const PATH& directory, const string& stem, string* filename = nullptr)
{
	const PATH path = directory.parent_path() / "EffectAuthoringPaths.json";
	error_code error;
	const bool exists = std::filesystem::exists(path, error);

	if (error)
	{
		return {};
	}

	if (!exists)
	{
		if (filename)
		{
			*filename = stem;
		}

		return stem;
	}

	const auto modified = std::filesystem::last_write_time(path, error);

	if (error)
	{
		return {};
	}

	const auto size = std::filesystem::file_size(path, error);

	if (error)
	{
		return {};
	}

	static mutex lock;
	static PATH_INDEX index;
	lock_guard guard(lock);

	if ((index.path != path || index.modified != modified || index.size != size) &&
		!Read_Index(path, modified, size, index))
	{
		return {};
	}

	const auto previous = index.assetIds.find(stem);
	const auto& asset = previous == index.assetIds.end() ? stem : previous->second;

	if (filename)
	{
		// 판단 1. 파일 이름으로 들어오더라도 같은 인덱스 판본에서 저장 ID와 정방향 파일명을 함께 구한다.
		const auto current = index.filenames.find(asset);
		*filename = current == index.filenames.end() ? asset : current->second;
	}

	return asset;
}

string_view Suffix(const PATH& path)
{
	const auto& parent = path.parent_path();

	if (parent.parent_path().filename() == "Effects")
	{
		if (parent.filename() == "Authored")
		{
			return ".effect.json";
		}

		if (parent.filename() == "Sequences")
		{
			return ".effectsequence.json";
		}
	}

	return {};
}
NS_END

using namespace EffectAuthoringPathsPrivate;

NS_BEGIN(Client)
std::filesystem::path CEffectAuthoringPaths::Resolve(const std::filesystem::path& path)
{
	const auto suffix = Suffix(path);
	const auto file = path.filename().string();

	if (suffix.empty() || !file.ends_with(suffix))
	{
		return path;
	}

	const auto stem = file.substr(0, file.size() - suffix.size());
	string name;
	const auto asset = Lookup_AssetId(path.parent_path(), stem, &name);

	if (asset.empty())
	{
		return {};
	}

	if (name == asset)
	{
		return path;
	}

	const auto canonical = path.parent_path() / (name + string(suffix));
	const auto legacy = path.parent_path() / (asset + string(suffix));
	error_code error;
	const bool hasLegacy = std::filesystem::exists(legacy, error);

	if (error)
	{
		return {};
	}

	// 판단 1. 구 이름의 파일이 없으면 등록 경로를 쓴다. 옛 파일도 있으면 등록 파일과 함께 존재하는지 확인해 하나의 ID로 두 파일을 열지 않게 한다.
	if (!hasLegacy)
	{
		return canonical;
	}

	const bool hasCanonical = std::filesystem::exists(canonical, error);

	return error || hasCanonical ? std::filesystem::path{} : legacy;
}

string CEffectAuthoringPaths::Get_AssetId(const std::filesystem::path& path)
{
	const auto suffix = Suffix(path);
	const auto file = path.filename().string();

	if (suffix.empty() || !file.ends_with(suffix))
	{
		return {};
	}

	return Lookup_AssetId(path.parent_path(), file.substr(0, file.size() - suffix.size()));
}
NS_END
