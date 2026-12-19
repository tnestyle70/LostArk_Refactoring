#include "Loading_MapLowPoly.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "Model.h"
#include "RuntimeAssetRoot.h"
#ifdef _DEBUG
#include "StaticModelLowPoly.h"
#endif
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(Client)
namespace fs = std::filesystem;
constexpr uintmax_t MaximumRecipeBytes = 64u * 1024u;
constexpr uintmax_t MaximumModelBytes = 1024ull * 1024ull * 1024ull;

// 저장 ID는 일반 Resources 상대 경로다. lock/tmp/backup의 긴 이름은 실제 I/O에서만
// 확장 절대 경로로 열어 Client manifest와 OS의 long-path 설정에 의존하지 않는다.
// 대표 호출 위치 · HashFile
static fs::path IoPath(const fs::path& path)
{
	auto absolute = fs::absolute(path).lexically_normal();
	absolute.make_preferred();

	const auto& value = absolute.native();

	if (value.rfind(L"\\\\?\\", 0u) == 0u)
	{
		return absolute;
	}

	if (value.rfind(L"\\\\", 0u) == 0u)
	{
		return fs::path(L"\\\\?\\UNC\\" + value.substr(2u));
	}

	return fs::path(L"\\\\?\\" + value);
}

// 호출 위치 · ResourcePath
// value.rfind(L"\\\\?\\", 0u) == 0u 조건이 맞는 경우 fs::path(value.substr(4u))를 반환한다.
static fs::path LogicalPath(const fs::path& path)
{
	const auto& value = path.native();

	if (value.rfind(L"\\\\?\\UNC\\", 0u) == 0u)
	{
		return fs::path(L"\\\\" + value.substr(8u));
	}

	if (value.rfind(L"\\\\?\\", 0u) == 0u)
	{
		return fs::path(value.substr(4u));
	}

	return path;
}

// 대표 호출 위치 · CMapModelLowPolyStore::Read
// source에 “.lowpoly.json” 표기를 결합해 파일 경로를 구성한다.
static fs::path RecipePath(const fs::path& source)
{
	fs::path result = source;
	result += L".lowpoly.json";

	return result;
}

// Resources 상대 ID와 실제 경로를 함께 검증한다. junction도 canonical root 밖으로 나갈 수 없다.
// 대표 호출 위치 · Parse_Recipe
static bool ResourcePath(const fs::path& path, fs::path& relative, bool lowPolyTarget = false)
{
	error_code error;
	const fs::path root = LogicalPath(fs::weakly_canonical(IoPath(CRuntimeAssetRoot::Get()), error));

	if (error || root.empty())
	{
		return false;
	}

	const fs::path value = LogicalPath(fs::weakly_canonical(IoPath(path), error));

	if (error || !value.is_absolute())
	{
		return false;
	}

	relative = value.lexically_relative(root);

	if (relative.empty() || relative.is_absolute())
	{
		return false;
	}

	for (const auto& part : relative)
	{
		// 판단 1. 원본과 저폴리 후보를 실제 리소스 루트 기준으로 되짚는다. 상위 이동이 없고 대상에 허용된 확장자인 경우만 모델 자산으로 인정한다.
		if (part == L"..")
		{
			return false;
		}
	}

	// 원본은 WModel만 허용하고 후보만 새 순차 binary와 기존 저장본을 함께 읽는다.
	return value.extension() == L".wmodel" || (lowPolyTarget && value.extension() == L".lowpolybin");
}

// 대표 호출 위치 · CMapModelLowPolyStore::Read
// IoPath 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool ReadBytes(const fs::path& path, string& bytes)
{
	error_code error;
	const uintmax_t size = fs::file_size(IoPath(path), error);

	if (error || size > MaximumRecipeBytes)
	{
		return false;
	}

	ifstream input(IoPath(path), std::ios::binary);

	if (!input)
	{
		return false;
	}

	string staged((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

	// 판단 1. 읽을 수 있는 레시피의 최대 크기를 먼저 제한한다. 스트림 오류나 실제 길이 차이가 있으면 기존 출력 대신 임시 사본을 폐기한다.
	if (input.bad() || staged.size() != size)
	{
		return false;
	}

	bytes.swap(staged);

	return true;
}

// 대표 호출 위치 · CMapModelLowPolyStore::Read
// 입력 바이트를 Windows 암호 공급자에 넘겨 SHA-256 값을 누적한다. BCryptFinishHash로 최종 다이제스트를 얻는다.
static bool HashFile(const fs::path& path, string& output)
{
	error_code error;
	const uintmax_t expected = fs::file_size(IoPath(path), error);

	if (error || expected > MaximumModelBytes)
	{
		return false;
	}

	// HashFile의 hash에서 algorithm, value를 함께 보관한다.
	struct HASH final
	{
		BCRYPT_ALG_HANDLE algorithm = nullptr;
		BCRYPT_HASH_HANDLE value = nullptr;
		// 객체의 수명이 끝날 때 value에 BCryptDestroyHash 적용, algorithm에 BCryptCloseAlgorithmProvider 적용으로 획득한 자원을 정리한다.
		~HASH()
		{
			if (value)
			{
				BCryptDestroyHash(value);
			}

			if (algorithm)
			{
				BCryptCloseAlgorithmProvider(algorithm, 0u);
			}
		}
	} hash;

	if (BCryptOpenAlgorithmProvider(&hash.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) < 0 ||
		BCryptCreateHash(hash.algorithm, &hash.value, nullptr, 0u, nullptr, 0u, 0u) < 0)
	{
		return false;
	}

	ifstream input(IoPath(path), std::ios::binary);

	if (!input)
	{
		return false;
	}

	array<char, 65536> buffer{};
	uintmax_t total = 0u;

	while (input)
	{
		input.read(buffer.data(), buffer.size());

		const auto count = input.gcount();

		if (count <= 0)
		{
			break;
		}

		total += static_cast<uintmax_t>(count);

		if (total > expected ||
			BCryptHashData(hash.value, reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(count), 0u) < 0)
		{
			return false;
		}
	}

	array<unsigned char, 32> digest{};

	if (input.bad() || total != expected ||
		BCryptFinishHash(hash.value, digest.data(), static_cast<ULONG>(digest.size()), 0u) < 0)
	{
		return false;
	}

	constexpr char Hex[] = "0123456789abcdef";
	string text;
	text.reserve(64u);

	// 판단 1. text에 넣을 값은 digest의 각 항목에서 가져온다.
	for (unsigned char value : digest)
	{
		text.push_back(Hex[value >> 4u]);
		text.push_back(Hex[value & 15u]);
	}

	output.swap(text);

	return true;
}

// 대표 호출 위치 · Parse_Recipe
// text.size() 값이 64u와 다른 경우 false를 반환한다. text에 size를 전달한다.
static bool HashText(const string& text)
{
	if (text.size() != 64u)
	{
		return false;
	}

	for (char value : text)
	{
		if (!((value >= '0' && value <= '9') || (value >= 'a' && value <= 'f')))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · Parse_Recipe
// JSON 항목에서 문자열 값을 읽어 value에 기록한다.
static bool ReadText(const DATA_JSON_VALUE& root, const char* name, string& value)
{
	const auto* field = root.Find(name);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 field의 JSON 형식을 먼저 확인한다.
	if (!field || !field->Is_String())
	{
		return false;
	}

	value = field->Get_String();

	return true;
}

// 대표 호출 위치 · CMapModelLowPolyStore::Read
// bytes에서 schemaVersion, distanceMeters 등의 값을 staged에 준비한다. 검증에 성공했을 때 완성한 값을 output로 옮긴다.
static bool Parse_Recipe(const string& bytes, const fs::path& source, MAP_MODEL_LOW_POLY_POLICY& output, string& error)
{
	DATA_JSON_VALUE root;
	DATA_JSON_PARSE_LIMITS limits;
	limits.iMaximumBytes = MaximumRecipeBytes;
	limits.iMaximumDepth = 8u;
	limits.iMaximumValues = 256u;

	// 판단 1. ReadText도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(bytes, root, error, limits) || !root.Is_Object())
	{
		return false;
	}

	const auto* schema = root.Find("schemaVersion");
	const auto* distance = root.Find("distanceMeters");
	string mode, sourceId, lowId;
	MAP_MODEL_LOW_POLY_POLICY staged;

	if (!schema || !schema->Is_Number() || schema->Get_Number() != 1. || !ReadText(root, "mode", mode) ||
		mode != "distance" || !ReadText(root, "sourceModel", sourceId) || !ReadText(root, "lowPolyModel", lowId) ||
		!ReadText(root, "sourceSha256", staged.sourceSha256) ||
		!ReadText(root, "lowPolySha256", staged.lowPolySha256) || !HashText(staged.sourceSha256) ||
		!HashText(staged.lowPolySha256) || !distance || !distance->Is_Number() ||
		!std::isfinite(distance->Get_Number()) || distance->Get_Number() < 1. || distance->Get_Number() > 1000.)
	{
		error = "Invalid model low-poly recipe fields.";
		return false;
	}

	staged.sourceModel = CRuntimeAssetRoot::Resolve(fs::path(std::u8string(sourceId.begin(), sourceId.end())));
	staged.lowPolyModel = CRuntimeAssetRoot::Resolve(fs::path(std::u8string(lowId.begin(), lowId.end())));
	fs::path relativeSource, relativeLow, actualSource;

	if (!ResourcePath(staged.sourceModel, relativeSource) || !ResourcePath(staged.lowPolyModel, relativeLow, true) ||
		!ResourcePath(source, actualSource) || relativeSource != actualSource || relativeSource == relativeLow)
	{
		error = "Low-poly recipe has an invalid source or target resource path.";
		return false;
	}

	staged.distanceMeters = static_cast<float>(distance->Get_Number());
	output = std::move(staged);

	return true;
}

// 호출 위치 · CMapModelLowPolyStore::Create_Model
// 저폴리 후보를 쓰지 못해 원본으로 돌아간 경우 원본 경로와 이유를 포함한 메시지를 Windows 디버그 출력에 보낸다.
static void Diagnostic(const fs::path& source, const string& reason)
{
	const string message = "[MapLowPoly] original fallback: " + source.string() + ": " + reason + "\n";

	OutputDebugStringA(message.c_str());
}

// 같은 schema의 다른 메타데이터를 저장하면서 버리지 않는다. 편집 필드만 병합한다.
// 호출 위치 · CMapModelLowPolyStore::Save
static void WriteJson(std::ostream& stream, const DATA_JSON_VALUE& value)
{
	switch (value.Get_Type())
	{
	case DATA_JSON_TYPE::NULL_VALUE:
		stream << "null";
		break;
	case DATA_JSON_TYPE::BOOLEAN:
		stream << (value.Get_Boolean() ? "true" : "false");
		break;
	case DATA_JSON_TYPE::NUMBER:
		stream << std::setprecision(17) << value.Get_Number();
		break;
	case DATA_JSON_TYPE::STRING:
		stream << '\"' << CDataJson::Escape(value.Get_String()) << '\"';
		break;
	case DATA_JSON_TYPE::ARRAY:
	{
		stream << '[';
		bool first = true;

		for (const auto& item : value.Get_Array())
		{
			if (!first)
			{
				stream << ',';
			}

			WriteJson(stream, item);
			first = false;
		}

		stream << ']';
		break;
	}
	case DATA_JSON_TYPE::OBJECT:
	{
		stream << '{';
		bool first = true;

		for (const auto& [key, item] : value.Get_Object())
		{
			if (!first)
			{
				stream << ',';
			}

			stream << '\"' << CDataJson::Escape(key) << "\":";
			WriteJson(stream, item);
			first = false;
		}

		stream << '}';
		break;
	}
	}
}

// 호출 위치 · MapTool_Area.cpp의 CMapTool::Admit_AuthoringPrototype
unique_ptr<Engine::CModel> CMapModelLowPolyStore::Create_Model(
	ComPtr<ID3D11Device> device,
	ComPtr<ID3D11DeviceContext> context,
	const Engine::MODEL_ASSET_LOAD_DESC& source,
	fmatrix_t preTransform)
{
	MAP_MODEL_LOW_POLY_POLICY policy;
	string error;
	const HRESULT policyResult = Read(source.meshPath, policy, error);

	if (policyResult == S_OK)
	{
		// 판단 1. 저작 완료된 모델에 런타임 simplification을 다시 수행하지 않는다.
		// 두 모델이 전부 준비돼야 연결하며 실패한 부분 후보는 prototype에 게시하지 않는다.
		Engine::MODEL_ASSET_LOAD_DESC originalDesc = source;
		originalDesc.prepareStaticMeshLod = false;
		Engine::MODEL_ASSET_LOAD_DESC lowDesc = originalDesc;
		lowDesc.meshPath = policy.lowPolyModel;

		auto original = Engine::CModel::Create(device, context, MODEL::NONANIM, originalDesc, preTransform);
		auto low = Engine::CModel::Create(device, context, MODEL::NONANIM, lowDesc, preTransform);

		if (original && low &&
			original
				->Attach_AuthoredStaticLod(shared_ptr<Engine::CModel>(std::move(low)), policy.distanceMeters, error))
		{
			return original;
		}

		if (error.empty())
		{
			error = "Could not prepare both near/far model resources.";
		}

		Diagnostic(source.meshPath, error);
	}
	else if (FAILED(policyResult))
	{
		Diagnostic(source.meshPath, error);
	}

	return Engine::CModel::Create(device, context, MODEL::NONANIM, source, preTransform);
}

// 호출 위치 · CMapModelLowPolyStore::Create_Model
HRESULT CMapModelLowPolyStore::Read(
	const std::filesystem::path& source, MAP_MODEL_LOW_POLY_POLICY& policy, string& error)
{
	try
	{
		fs::path sourceId;

		if (!ResourcePath(source, sourceId))
		{
			error = "Source model is outside Resources or is not a WModel.";
			return E_INVALIDARG;
		}

		error_code fileError;
		const fs::path recipe = RecipePath(source);
		const bool exists = fs::exists(IoPath(recipe), fileError);

		if (fileError)
		{
			error = fileError.message();
			return E_FAIL;
		}

		if (!exists)
		{
			return S_FALSE;
		}

		string bytes;
		MAP_MODEL_LOW_POLY_POLICY staged;

		// 판단 1. HashFile도 staged를 사용하므로 먼저 ParseRecipe의 결과를 확인한다. 이 경우에는 E_FAIL를 반환한다.
		if (!ReadBytes(recipe, bytes) || !Parse_Recipe(bytes, source, staged, error))
		{
			if (error.empty())
			{
				error = "Could not read the model low-poly recipe.";
			}

			return E_FAIL;
		}

		string hash;

		if (!HashFile(source, hash) || hash != staged.sourceSha256 || !HashFile(staged.lowPolyModel, hash) ||
			hash != staged.lowPolySha256)
		{
			error = "Source or low-poly model hash changed; original model retained.";
			return E_FAIL;
		}

		policy = std::move(staged);
		return S_OK;
	}
	catch (const exception& exception)
	{
		error = exception.what();
		return E_FAIL;
	}
}
NS_END

#ifdef _DEBUG
NS_BEGIN(Client)

// 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Get_WorldCandidates
HRESULT CMapModelLowPolyStore::Check_CandidateIdentity(
	const std::filesystem::path& source,
	const std::filesystem::path& lowPoly,
	const string& sourceSha256,
	const string& lowPolySha256,
	string& error)
{
	error.clear();

	try
	{
		fs::path sourceId, lowId;

		if (!ResourcePath(source, sourceId) || !ResourcePath(lowPoly, lowId, true) || sourceId == lowId ||
			!HashText(sourceSha256) || !HashText(lowPolySha256))
		{
			error = "Candidate identity paths or hashes are invalid.";
			return E_INVALIDARG;
		}

		string hash;

		// 판단 1. 원본·저폴리 리소스 경로와 실제 파일의 해시를 각각 후보 기록에 대조한다. 다른 모델 빌드에 속한 후보가 현재 자산의 대체물로 쓰이지 않게 한다.
		if (!HashFile(source, hash) || hash != sourceSha256 || !HashFile(lowPoly, hash) || hash != lowPolySha256)
		{
			error = "Source or candidate file changed since generation. Generate again before comparison.";
			return HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH);
		}

		return S_OK;
	}
	catch (const std::exception& exception)
	{
		error = exception.what();
		return E_FAIL;
	}
}

// 대표 호출 위치 · CMapModelLowPolyStore::Save
HRESULT CMapModelLowPolyStore::Read_Baseline(
	const std::filesystem::path& source, string& bytes, bool& exists, string& error)
{
	try
	{
		fs::path relative;

		if (!ResourcePath(source, relative))
		{
			error = "Invalid source model path.";
			return E_INVALIDARG;
		}

		error_code fileError;
		const fs::path recipe = RecipePath(source);
		exists = fs::exists(IoPath(recipe), fileError);

		if (fileError)
		{
			error = fileError.message();
			return E_FAIL;
		}

		bytes.clear();

		// 판단 1. 원본 리소스 경로를 확인하고 이미 레시피가 있을 때만 현재 바이트를 기준 사본으로 읽는다. 파일 상태를 확인하지 못하면 저장 기준을 임의로 만들지 않는다.
		if (exists && !ReadBytes(recipe, bytes))
		{
			error = "Could not read existing low-poly settings.";
			return E_FAIL;
		}

		return S_OK;
	}
	catch (const std::exception& exception)
	{
		error = exception.what();
		return E_FAIL;
	}
}

// 호출 위치 · MapModelLowPolyService.cpp의 CMapModelLowPolyService::Save_AndApply
HRESULT CMapModelLowPolyStore::Save(
	const std::filesystem::path& source,
	const std::filesystem::path& lowPoly,
	const Engine::STATIC_MODEL_LOW_POLY_REPORT& report,
	const float distanceMeters,
	const string& baseline,
	const bool baselineExists,
	string& error)
{
	fs::path temporary;

	try
	{
		fs::path sourceId, lowId;

		// 판단 1. distanceMeters가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!ResourcePath(source, sourceId) || !ResourcePath(lowPoly, lowId, true) || sourceId == lowId ||
			!std::isfinite(distanceMeters) || distanceMeters < 1.f || distanceMeters > 1000.f || !report.reduced ||
			!report.vertexChannelsPreserved || !report.materialSectionPreserved || !HashText(report.sourceSha256) ||
			!HashText(report.outputSha256))
		{
			error = "Only a reduced, validated static model can be saved as an authored LOD.";
			return E_INVALIDARG;
		}

		string hash;

		if (!HashFile(source, hash) || hash != report.sourceSha256 || !HashFile(lowPoly, hash) ||
			hash != report.outputSha256)
		{
			error = "Source or candidate changed after generation. Generate again.";
			return E_FAIL;
		}

		const fs::path destination = RecipePath(source);
		fs::path lockPath = destination;
		lockPath += L".lock";

		// 성공한 Win32 핸들을 보관하고 범위를 벗어날 때 CloseHandle로 회수한다. 조기 반환에서도 같은 소멸 경로를 거친다.
		struct LOCK final
		{
			HANDLE handle = INVALID_HANDLE_VALUE;
			// 객체의 수명이 끝날 때 handle에 CloseHandle 적용으로 획득한 자원을 정리한다.
			~LOCK()
			{
				if (handle != INVALID_HANDLE_VALUE)
				{
					CloseHandle(handle);
				}
			}
		} lock;

		lock.handle = CreateFileW(
			IoPath(lockPath).c_str(),
			GENERIC_READ | GENERIC_WRITE,
			0u,
			nullptr,
			OPEN_ALWAYS,
			FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
			nullptr);

		if (lock.handle == INVALID_HANDLE_VALUE)
		{
			error = "Another model save is in progress. Previous recipe retained.";
			return E_FAIL;
		}

		string current;
		bool exists = false;

		if (FAILED(Read_Baseline(source, current, exists, error)) || exists != baselineExists || current != baseline)
		{
			error = "Saved model settings changed during editing. Previous recipe retained; select and generate again.";
			return E_FAIL;
		}

		if (exists)
		{
			MAP_MODEL_LOW_POLY_POLICY previous;

			if (!Parse_Recipe(current, source, previous, error))
			{
				return E_FAIL;
			}
		}

		const auto utf8 = [](const fs::path& path)
		{
			const auto bytes = path.generic_u8string();

			return string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
		};
		ostringstream stream;
		stream << std::setprecision(9) << "{\n  \"schemaVersion\": 1,\n  \"mode\": \"distance\",\n"
			   << "  \"sourceModel\": \"" << CDataJson::Escape(utf8(sourceId)) << "\",\n"
			   << "  \"lowPolyModel\": \"" << CDataJson::Escape(utf8(lowId)) << "\",\n"
			   << "  \"sourceSha256\": \"" << report.sourceSha256 << "\",\n"
			   << "  \"lowPolySha256\": \"" << report.outputSha256 << "\",\n"
			   << "  \"distanceMeters\": " << distanceMeters << ",\n"
			   << "  \"targetIndexRatio\": " << report.options.targetRatio << ",\n"
			   << "  \"sourceVertices\": " << report.sourceVertexCount << ",\n"
			   << "  \"sourceIndices\": " << report.sourceIndexCount << ",\n"
			   << "  \"lowPolyVertices\": " << report.vertexCount << ",\n"
			   << "  \"lowPolyIndices\": " << report.indexCount << "\n}\n";
		string bytes = stream.str();

		if (exists)
		{
			DATA_JSON_VALUE previous, replacement;

			// 판단 2. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 previous의 JSON 형식을 먼저 확인한다.
			if (!CDataJson::Parse(current, previous, error) || !previous.Is_Object() ||
				!CDataJson::Parse(bytes, replacement, error) || !replacement.Is_Object())
			{
				return E_FAIL;
			}

			DATA_JSON_VALUE::OBJECT merged = previous.Get_Object();

			for (const auto& [key, value] : replacement.Get_Object())
			{
				merged[key] = value;
			}

			ostringstream preserved;

			WriteJson(preserved, DATA_JSON_VALUE::Object(std::move(merged)));
			bytes = preserved.str() + "\n";
		}

		MAP_MODEL_LOW_POLY_POLICY staged;

		// 판단 3. WriteFile도 bytes를 사용하므로 먼저 ParseRecipe의 결과를 확인한다. 이 경우에는 E_FAIL를 반환한다.
		if (!Parse_Recipe(bytes, source, staged, error))
		{
			return E_FAIL;
		}

		const wstring suffix = L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
		temporary = destination;
		temporary += suffix + L".tmp";
		HANDLE file = CreateFileW(
			IoPath(temporary).c_str(),
			GENERIC_WRITE,
			0u,
			nullptr,
			CREATE_NEW,
			FILE_ATTRIBUTE_NORMAL,
			nullptr);

		if (file == INVALID_HANDLE_VALUE)
		{
			temporary.clear();
			error = "Could not stage the model recipe.";
			return E_FAIL;
		}

		DWORD written = 0u;
		const bool wrote = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
						   written == bytes.size() && FlushFileBuffers(file);

		CloseHandle(file);

		if (!wrote)
		{
			error = "Could not write the model recipe.";
			throw runtime_error(error);
		}

		string reopened;

		if (!ReadBytes(temporary, reopened) || reopened != bytes ||
			FAILED(Read_Baseline(source, current, exists, error)) || exists != baselineExists || current != baseline)
		{
			throw runtime_error("Model settings changed immediately before save; previous recipe retained.");
		}

		// 최종 교체 직전 원본과 후보도 다시 확인한다. 동시 재변환된 모델에 낡은 정책을 연결하지 않는다.
		if (!HashFile(source, hash) || hash != report.sourceSha256 || !HashFile(lowPoly, hash) ||
			hash != report.outputSha256)
		{
			throw runtime_error("Source or candidate changed immediately before save; previous recipe retained.");
		}

		fs::path backup = destination;
		backup += suffix + L".bak";

		const BOOL committed =
			exists ? ReplaceFileW(
						 IoPath(destination).c_str(),
						 IoPath(temporary).c_str(),
						 IoPath(backup).c_str(),
						 0u,
						 nullptr,
						 nullptr)
				   : MoveFileExW(IoPath(temporary).c_str(), IoPath(destination).c_str(), MOVEFILE_WRITE_THROUGH);

		if (!committed)
		{
			throw runtime_error("Atomic model recipe save failed; previous recipe retained.");
		}

		temporary.clear();
		error.clear();
		return S_OK;
	}
	catch (const std::exception& exception)
	{
		if (!temporary.empty())
		{
			error_code ignored;
			fs::remove(IoPath(temporary), ignored);
		}

		error = exception.what();
		return E_FAIL;
	}
}

NS_END
#endif
