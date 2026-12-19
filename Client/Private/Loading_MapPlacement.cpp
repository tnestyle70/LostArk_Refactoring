#include "Loading_MapPlacement.h"
#include "Client_StdDefines.h"
#include "Loading_MapCatalog.h"
#include <cctype>

static constexpr const char* PLACEMENT_MAGIC = "LOSTARK_MAP_PLACEMENTS";
static constexpr uint32_t LEGACY_PLACEMENT_VERSION = 1;
static constexpr uint32_t PLACEMENT_VERSION = 2;

// 호출 위치 · CMapPlacementDocument::Write
// temporary에 준비한 파일을 destination 경로로 교체한다.
static bool_t CommitTemporaryFile(const std::filesystem::path& destination, const std::filesystem::path& temporary)
{
	error_code existsError;

	if (std::filesystem::exists(destination, existsError) &&
		ReplaceFileW(destination.c_str(), temporary.c_str(), nullptr, REPLACEFILE_WRITE_THROUGH, nullptr, nullptr))
	{
		return true;
	}

	return MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

// 대표 호출 위치 · CMapPlacementDocument::Read
// length가 유한하지 않은 경우 또는 length 값이 0.000001f 미만인 경우 false를 반환한다.
static bool_t Normalize_Quaternion(MAP_PLACEMENT_RECORD& record)
{
	const vector_t value = XMLoadFloat4(&record.rotationQuaternion);
	const float length = XMVectorGetX(XMVector4Length(value));

	// 판단 1. length가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(length) || length < 0.000001f)
	{
		return false;
	}

	/* A saved quaternion is parsed again during linked-save verification.
	   Re-normalizing an already-unit float quaternion is not bitwise
	   idempotent, so the second parse could differ by one ULP and reject a
	   valid save. Preserve values already inside the unit tolerance while
	   still canonicalizing genuinely non-unit authoring input. */
	constexpr float UNIT_QUATERNION_TOLERANCE = 0.0001f;
	vector_t normalized = std::abs(length - 1.f) <= UNIT_QUATERNION_TOLERANCE ? value : XMQuaternionNormalize(value);

	if (XMVectorGetW(normalized) < 0.f)
	{
		normalized = XMVectorNegate(normalized);
	}

	XMStoreFloat4(&record.rotationQuaternion, normalized);

	return true;
}

NS_BEGIN(Client)
// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh
// 입력 path로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 outRecords로 옮긴다.
bool_t CMapPlacementDocument::Read(
	const std::filesystem::path& path,
	const CMapAssetCatalog& catalog,
	vector<MAP_PLACEMENT_RECORD>& outRecords,
	string& outStatus)
{
	error_code existsError;

	if (!std::filesystem::exists(path, existsError))
	{
		outRecords.clear();
		outStatus = "No placement file; starting with an empty map";
		return true;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		outStatus = "Could not open placement file: " + path.string();
		return false;
	}

	string magic;
	string areaId;
	uint32_t version = {};
	uint32_t count = {};

	if (!(input >> magic >> version >> std::quoted(areaId) >> count) || magic != PLACEMENT_MAGIC ||
		(version != LEGACY_PLACEMENT_VERSION && version != PLACEMENT_VERSION) || areaId != catalog.Get_AreaId() ||
		count > MAX_PLACEMENT_COUNT)
	{
		outStatus = "Placement header is invalid or belongs to another area";
		return false;
	}

	vector<MAP_PLACEMENT_RECORD> staged;
	unordered_set<uint64_t> runtimeIds;
	unordered_set<string> sourceIds;
	staged.reserve(count);

	for (uint32_t index = 0; index < count; ++index)
	{
		MAP_PLACEMENT_RECORD record{};
		int32_t visible = {};

		if (version == LEGACY_PLACEMENT_VERSION)
		{
			float3_t legacyRotation{};

			if (!(input >> record.placementId >> std::quoted(record.assetId) >> record.position.x >>
				  record.position.y >> record.position.z >> legacyRotation.x >> legacyRotation.y >> legacyRotation.z >>
				  record.signedScale.x >> record.signedScale.y >> record.signedScale.z >> visible))
			{
				outStatus = "Legacy placement row is truncated at index " + std::to_string(index);
				return false;
			}

			record.sourcePlacementId = "legacy:" + std::to_string(record.placementId);
			record.sourceLevel = "LEGACY";
			record.transformSource = "legacy";
			XMStoreFloat4(
				&record.rotationQuaternion,
				XMQuaternionRotationRollPitchYaw(
					XMConvertToRadians(legacyRotation.x),
					XMConvertToRadians(legacyRotation.y),
					XMConvertToRadians(legacyRotation.z)));
		}
		else
		{
			// 판단 1-1. 배치 v2 한 행에는 원본·레벨·변환 출처·자산 ID, 위치·쿼터니언·부호 있는 배율과 가시성이 들어간다.
			// 읽다 끊기면 행 번호를 반환해 불완전한 위치를 만들지 않는다.
			if (!(input >> record.placementId >> std::quoted(record.sourcePlacementId) >>
				  std::quoted(record.sourceLevel) >> std::quoted(record.transformSource) >>
				  std::quoted(record.assetId) >> record.position.x >> record.position.y >> record.position.z >>
				  record.rotationQuaternion.x >> record.rotationQuaternion.y >> record.rotationQuaternion.z >>
				  record.rotationQuaternion.w >> record.signedScale.x >> record.signedScale.y >> record.signedScale.z >>
				  visible))
			{
				outStatus = "Placement v2 row is truncated at index " + std::to_string(index);
				return false;
			}
		}

		record.visible = 0 != visible;

		// 판단 1. runtimeIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Normalize_Quaternion(record) || !Is_Valid(record, catalog) ||
			!runtimeIds.insert(record.placementId).second || !sourceIds.insert(record.sourcePlacementId).second)
		{
			outStatus = "Placement validation failed at index " + std::to_string(index);
			return false;
		}

		const auto* lighting = catalog.Find_PlacementLighting(record.sourcePlacementId);

		if (lighting)
		{
			if (lighting->assetId != record.assetId)
			{
				outStatus = "Placement lighting asset mismatch: " + record.sourcePlacementId;
				return false;
			}

			record.bakedLighting = lighting->inputs;
		}

		if (const auto* wind = catalog.Find_PlacementWind(record.sourcePlacementId))
		{
			if (wind->assetId != record.assetId)
			{
				outStatus = "Placement wind asset mismatch: " + record.sourcePlacementId;
				return false;
			}

			record.sourceWind = wind->inputs;
		}

		staged.push_back(std::move(record));
	}

	string trailing;

	if (input >> trailing)
	{
		outStatus = "Placement file contains unexpected trailing data";
		return false;
	}

	outRecords = std::move(staged);
	outStatus = "Placement document v" + std::to_string(version) + " validated: " + std::to_string(outRecords.size());

	return true;
}

// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_Placements
// records.size() 값이 MAX_PLACEMENT_COUNT 초과인 경우 또는 areaId 값이 catalog.Get_AreaId()와 다른 경우 false를 반환한다. 입력 path와 temporary를 CommitTemporaryFile에 전달한다.
bool_t CMapPlacementDocument::Write(
	const std::filesystem::path& path,
	const string& areaId,
	const vector<MAP_PLACEMENT_RECORD>& records,
	const CMapAssetCatalog& catalog,
	string& outStatus,
	vector<MAP_PLACEMENT_RECORD>* outStoredRecords,
	const string* expectedPreviousBytes)
{
	if (records.size() > MAX_PLACEMENT_COUNT || areaId != catalog.Get_AreaId())
	{
		outStatus = "Placement save header is invalid";
		return false;
	}

	vector<MAP_PLACEMENT_RECORD> normalized = records;
	unordered_set<uint64_t> runtimeIds;
	unordered_set<string> sourceIds;

	for (MAP_PLACEMENT_RECORD& record : normalized)
	{
		// 판단 1. runtimeIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Normalize_Quaternion(record) || !Is_Valid(record, catalog) ||
			!runtimeIds.insert(record.placementId).second || !sourceIds.insert(record.sourcePlacementId).second)
		{
			outStatus = "Save aborted: duplicate ID or invalid placement";
			return false;
		}
	}

	error_code directoryError;
	std::filesystem::create_directories(path.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create placement directory";
		return false;
	}

	static LONG temporarySerial = 0;
	const std::filesystem::path temporary = path.wstring() + L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." +
											std::to_wstring(InterlockedIncrement(&temporarySerial));
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create temporary placement file";
		return false;
	}

	output << PLACEMENT_MAGIC << ' ' << PLACEMENT_VERSION << ' ' << std::quoted(areaId) << ' ' << normalized.size()
		   << '\n';
	output << std::setprecision(9);

	for (const MAP_PLACEMENT_RECORD& record : normalized)
	{
		output << record.placementId << ' ' << std::quoted(record.sourcePlacementId) << ' '
			   << std::quoted(record.sourceLevel) << ' ' << std::quoted(record.transformSource) << ' '
			   << std::quoted(record.assetId) << ' ' << record.position.x << ' ' << record.position.y << ' '
			   << record.position.z << ' ' << record.rotationQuaternion.x << ' ' << record.rotationQuaternion.y << ' '
			   << record.rotationQuaternion.z << ' ' << record.rotationQuaternion.w << ' ' << record.signedScale.x
			   << ' ' << record.signedScale.y << ' ' << record.signedScale.z << ' ' << (record.visible ? 1 : 0) << '\n';
	}

	output.flush();

	const bool_t wroteSuccessfully = output.good();
	output.close();

	if (wroteSuccessfully && nullptr != expectedPreviousBytes)
	{
		ifstream current(path, std::ios::binary);
		const string currentBytes{std::istreambuf_iterator<char>(current), std::istreambuf_iterator<char>()};

		if (!current || current.bad() || currentBytes != *expectedPreviousBytes)
		{
			error_code removeError;
			std::filesystem::remove(temporary, removeError);
			outStatus = "Save conflict: source changed before atomic replacement. Draft preserved.";
			return false;
		}
	}

	if (!wroteSuccessfully || !CommitTemporaryFile(path, temporary))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		outStatus = "Failed to commit placement file atomically";
		return false;
	}

	outStatus = "Saved placement document v2: " + std::to_string(normalized.size());

	if (nullptr != outStoredRecords)
	{
		*outStoredRecords = std::move(normalized);
	}

	return true;
}

// 대표 호출 위치 · CharacterSelectShowcase.cpp의 Read_Config
// 배치의 에셋 ID가 카탈로그에 있고 위치·회전·배율 벡터가 유한한지 확인한다.
bool_t CMapPlacementDocument::Is_Valid(const MAP_PLACEMENT_RECORD& record, const CMapAssetCatalog& catalog)
{
	const auto finite3 = [](const float3_t& value)
	{
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	};
	const auto validToken = [](const string& value, size_t maximum)
	{
		return !value.empty() && value.size() <= maximum &&
			   std::all_of(
				   value.begin(),
				   value.end(),
				   [](unsigned char character)
				   {
					   return 0 != std::isalnum(character) || character == '_' || character == '-' || character == '.';
				   });
	};
	const auto validSourceId = [](const string& value)
	{
		return !value.empty() && value.size() <= 256 &&
			   std::none_of(
				   value.begin(),
				   value.end(),
				   [](unsigned char character)
				   {
					   return 0 != std::iscntrl(character);
				   });
	};
	const float quaternionLength = std::sqrt(
		record.rotationQuaternion.x * record.rotationQuaternion.x +
		record.rotationQuaternion.y * record.rotationQuaternion.y +
		record.rotationQuaternion.z * record.rotationQuaternion.z +
		record.rotationQuaternion.w * record.rotationQuaternion.w);
	const bool_t importedSource = record.transformSource == "actor" || record.transformSource == "component";
	const bool_t editorSource =
		record.transformSource == "editor" || record.transformSource == "legacy" || record.transformSource == "overlay";
	const bool_t validIdDomain = (importedSource && 0 != (record.placementId & 0x8000000000000000ull)) ||
								 (editorSource && record.placementId <= MAX_EDITOR_PLACEMENT_ID);

	return 0 != record.placementId && validSourceId(record.sourcePlacementId) && validToken(record.sourceLevel, 128) &&
		   validToken(record.transformSource, 32) && validIdDomain && !record.assetId.empty() &&
		   nullptr != catalog.Find(record.assetId) && finite3(record.position) && finite3(record.signedScale) &&
		   std::isfinite(record.rotationQuaternion.x) && std::isfinite(record.rotationQuaternion.y) &&
		   std::isfinite(record.rotationQuaternion.z) && std::isfinite(record.rotationQuaternion.w) &&
		   quaternionLength >= 0.000001f && std::abs(record.signedScale.x) >= 0.000001f &&
		   std::abs(record.signedScale.y) >= 0.000001f && std::abs(record.signedScale.z) >= 0.000001f;
}
NS_END
