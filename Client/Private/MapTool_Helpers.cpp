#include "imgui.h"
#include "Client_StdDefines.h"
#include "MapTool_Internal.h"
#include "DataJson.h"
#include "MapStaticBatchObject.h"
#include "DestructionSimulationController.h"
#include "Model.h"
#include "ProjectDataRoot.h"
#include "Gameplay/WorldCollisionContract.h"
#include <cctype>
#include <cstring>

using namespace LostArk::Shared::WorldCollision;

NS_BEGIN(MapToolDetail)
/* Every march instance whose id starts with that prefix, in document
	   order. One wave is a rank across all nine corridor lanes. */
// instance.instanceId 항목을 ids 끝에 추가해 수집한 순서를 보존한다.
vector<string> Collect_CardMiroMarchInstanceIds(const CWorldSequenceDocument& document)
{
	const size_t prefixLength = strlen(CARDMIRO_MARCH_INSTANCE_PREFIX);
	vector<string> ids;

	// 판단 1. ids에 넣을 값은 document.Get_Instances()의 각 항목에서 가져온다.
	for (const WORLD_SEQUENCE_INSTANCE& instance : document.Get_Instances())
	{
		if (instance.instanceId.size() > prefixLength &&
			0 == instance.instanceId.compare(0, prefixLength, CARDMIRO_MARCH_INSTANCE_PREFIX))
		{
			ids.push_back(instance.instanceId);
		}
	}

	return ids;
}

// destination가 비어 있는 경우 false를 반환한다. outBackup.destination에 destination 값을 기록한다.
bool_t PrepareAuthoringBackup(
	const std::filesystem::path& destination, AUTHORING_FILE_BACKUP& outBackup, string& outStatus)
{
	if (destination.empty())
	{
		outStatus = "Linked authoring save has an empty destination";
		return false;
	}

	outBackup = {};
	outBackup.destination = destination;
	outBackup.backup = destination;
	outBackup.backup += L".world-sequence-transaction.bak";
	error_code error;
	const bool_t destinationExists = std::filesystem::exists(destination, error);

	if (error)
	{
		outStatus = "Could not inspect linked authoring destination";
		return false;
	}

	outBackup.hadOriginal = destinationExists && std::filesystem::is_regular_file(destination, error);

	if (error || (destinationExists && !outBackup.hadOriginal))
	{
		outStatus = "Linked authoring destination is not a regular file";
		return false;
	}

	// 판단 1. 연동 저장 전 파일이 없었다는 사실도 복구에 필요하다. 그 경우 이전 작업의 백업을 지우고, 실제 원본이 있는
	// 경우에만 현재 바이트를 백업한다.
	if (!outBackup.hadOriginal)
	{
		std::filesystem::remove(outBackup.backup, error);

		if (error)
		{
			outStatus = "Could not clear stale linked authoring backup";
			return false;
		}

		return true;
	}

	std::filesystem::copy_file(destination, outBackup.backup, std::filesystem::copy_options::overwrite_existing, error);

	if (error)
	{
		outStatus = "Could not create linked authoring rollback backup";
		return false;
	}

	return true;
}

// restore에 준비한 파일을 backup.destination 경로로 교체한다.
bool_t RestoreAuthoringBackup(const AUTHORING_FILE_BACKUP& backup)
{
	// 판단 1. 저장 전 파일이 있었으면 백업을 임시 경로로 복사해 원래 이름으로 교체한다. 새로 생긴 파일이면 정규 파일임을
	// 확인하고 지워 연동 저장 직전의 부재 상태를 복원한다.
	if (backup.hadOriginal)
	{
		error_code error;

		if (!std::filesystem::is_regular_file(backup.backup, error) || error)
		{
			return false;
		}

		std::filesystem::path restore = backup.destination;
		restore += L".world-sequence-restore.tmp";
		std::filesystem::copy_file(backup.backup, restore, std::filesystem::copy_options::overwrite_existing, error);

		if (error)
		{
			return false;
		}

		const bool_t committed = ReplaceFileW(
									 backup.destination.c_str(),
									 restore.c_str(),
									 nullptr,
									 REPLACEFILE_WRITE_THROUGH,
									 nullptr,
									 nullptr) ||
								 MoveFileExW(
									 restore.c_str(),
									 backup.destination.c_str(),
									 MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);

		if (!committed)
		{
			std::filesystem::remove(restore, error);
		}

		return committed;
	}

	error_code error;
	const bool_t destinationExists = std::filesystem::exists(backup.destination, error);

	if (error || (destinationExists && !std::filesystem::is_regular_file(backup.destination, error)) || error)
	{
		return false;
	}

	if (destinationExists)
	{
		std::filesystem::remove(backup.destination, error);
	}

	return !error;
}

// 저작 트랜잭션의 보관용 백업 파일을 정리한다. 원본이 아닌 backup.backup 경로만 제거한다.
void DiscardAuthoringBackup(const AUTHORING_FILE_BACKUP& backup)
{
	error_code error;
	std::filesystem::remove(backup.backup, error);
}

// 시퀀스 파일 경로에 트랜잭션 표식 접미사를 붙여 같은 저작 교체 작업의 마커 경로를 만든다.
std::filesystem::path GetAuthoringTransactionMarker(const std::filesystem::path& sequencePath)
{
	std::filesystem::path marker = sequencePath;
	marker += L".world-sequence-transaction.pending";

	return marker;
}

// 변경 내용을 temporary 임시 파일에 쓴 뒤 marker 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t WriteAuthoringTransactionMarker(
	const AUTHORING_FILE_BACKUP& placementBackup, const AUTHORING_FILE_BACKUP& sequenceBackup, string& outStatus)
{
	const std::filesystem::path marker = GetAuthoringTransactionMarker(sequenceBackup.destination);
	std::filesystem::path temporary = marker;
	temporary += L".tmp";
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create linked authoring transaction marker";
		return false;
	}

	output << "lostark-world-sequence-transaction-v1\n"
		   << "mapHadOriginal=" << (placementBackup.hadOriginal ? 1 : 0) << "\n"
		   << "sequenceHadOriginal=" << (sequenceBackup.hadOriginal ? 1 : 0) << "\n";
	output.flush();
	bool_t written = output.good();
	output.close();
	written = written && !output.fail();

	// 판단 1. 복구할 때는 배치·시퀀스 원본이 각각 있었는지 알아야 한다. 이 정보가 모두 기록된 파일만 복구 표식으로
	// 교체해 일부만 쓴 표식이 남는 일을 막는다.
	if (!written || !MoveFileExW(temporary.c_str(), marker.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		error_code error;
		std::filesystem::remove(temporary, error);
		outStatus = "Could not commit linked authoring transaction marker";
		return false;
	}

	return true;
}

// removed가 참이고 error가 거짓일 때만 true다.
bool_t ClearAuthoringTransactionMarker(const std::filesystem::path& sequencePath)
{
	error_code error;
	const bool_t removed = std::filesystem::remove(GetAuthoringTransactionMarker(sequencePath), error);

	return removed && !error;
}

// RestoreAuthoringBackup에 placementBackup를 인자로 전달한다.
bool_t RecoverAuthoringTransactionUnderLock(
	const std::filesystem::path& placementPath, const std::filesystem::path& sequencePath, string& outStatus)
{
	const std::filesystem::path marker = GetAuthoringTransactionMarker(sequencePath);
	error_code error;

	if (!std::filesystem::exists(marker, error))
	{
		if (error)
		{
			outStatus = "Could not inspect linked authoring transaction marker";
			return false;
		}

		return true;
	}

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!std::filesystem::is_regular_file(marker, error) || error)
	{
		outStatus = "Linked authoring transaction marker is invalid";
		return false;
	}

	constexpr uintmax_t MAX_TRANSACTION_MARKER_BYTES = 512u;
	const uintmax_t markerBytes = std::filesystem::file_size(marker, error);

	if (error || markerBytes > MAX_TRANSACTION_MARKER_BYTES)
	{
		outStatus = error ? "Could not inspect linked authoring transaction marker size"
						  : "Linked authoring transaction marker exceeds its bounded read limit";
		return false;
	}

	ifstream input(marker, std::ios::binary);
	string markerText(static_cast<size_t>(markerBytes), '\0');

	if (!markerText.empty())
	{
		input.read(markerText.data(), static_cast<std::streamsize>(markerText.size()));
	}

	if (!input || input.bad() || input.gcount() != static_cast<std::streamsize>(markerText.size()) ||
		std::char_traits<char_t>::eof() != input.peek())
	{
		outStatus = "Linked authoring transaction marker changed or failed while reading";
		return false;
	}

	istringstream markerInput(markerText);
	string header;
	string mapFlag;
	string sequenceFlag;
	string extra;

	if (!std::getline(markerInput, header) || !std::getline(markerInput, mapFlag) ||
		!std::getline(markerInput, sequenceFlag) || std::getline(markerInput, extra) ||
		header != "lostark-world-sequence-transaction-v1" ||
		(mapFlag != "mapHadOriginal=0" && mapFlag != "mapHadOriginal=1") ||
		(sequenceFlag != "sequenceHadOriginal=0" && sequenceFlag != "sequenceHadOriginal=1"))
	{
		outStatus = "Linked authoring transaction marker content is invalid";
		return false;
	}

	AUTHORING_FILE_BACKUP placementBackup;
	placementBackup.destination = placementPath;
	placementBackup.backup = placementPath;
	placementBackup.backup += L".world-sequence-transaction.bak";
	placementBackup.hadOriginal = mapFlag.back() == '1';
	AUTHORING_FILE_BACKUP sequenceBackup;
	sequenceBackup.destination = sequencePath;
	sequenceBackup.backup = sequencePath;
	sequenceBackup.backup += L".world-sequence-transaction.bak";
	sequenceBackup.hadOriginal = sequenceFlag.back() == '1';

	const bool_t mapRestored = RestoreAuthoringBackup(placementBackup);
	const bool_t sequenceRestored = RestoreAuthoringBackup(sequenceBackup);

	if (!mapRestored || !sequenceRestored)
	{
		outStatus = "Linked authoring recovery is blocked; preserve backups " +
					placementBackup.backup.filename().string() + " and " + sequenceBackup.backup.filename().string();
		return false;
	}

	if (!ClearAuthoringTransactionMarker(sequencePath))
	{
		outStatus = "Linked authoring recovery restored files but could not clear marker";
		return false;
	}

	DiscardAuthoringBackup(placementBackup);
	DiscardAuthoringBackup(sequenceBackup);
	outStatus = "Recovered an interrupted linked map/sequence save";

	return true;
}

bool_t AreExactlySamePlacementRecords(
	const vector<MAP_PLACEMENT_RECORD>& expected, const vector<MAP_PLACEMENT_RECORD>& actual)
{
	// 판단 1. expected.size() 값이 actual.size()와 다른 경우 false를 반환한다.
	if (expected.size() != actual.size())
	{
		return false;
	}

	const auto sameFloat = [](const f32_t left, const f32_t right)
	{
		return left == right;
	};

	for (size_t index = 0u; index < expected.size(); ++index)
	{
		const MAP_PLACEMENT_RECORD& left = expected[index];
		const MAP_PLACEMENT_RECORD& right = actual[index];

		// 변경 판정 1. 같은 배치 ID라도 원본·레벨·좌표 출처가 다르면 동일 레코드로 재사용할 수 없다.
		// 변경 판정 2. 좌표와 부호 있는 축별 배율까지 같아야 저장된 배치와 같다고 판정한다.
		if (left.placementId != right.placementId || left.sourcePlacementId != right.sourcePlacementId ||
			left.sourceLevel != right.sourceLevel || left.transformSource != right.transformSource ||
			left.assetId != right.assetId || left.visible != right.visible ||
			!sameFloat(left.position.x, right.position.x) || !sameFloat(left.position.y, right.position.y) ||
			!sameFloat(left.position.z, right.position.z) ||
			!sameFloat(left.rotationQuaternion.x, right.rotationQuaternion.x) ||
			!sameFloat(left.rotationQuaternion.y, right.rotationQuaternion.y) ||
			!sameFloat(left.rotationQuaternion.z, right.rotationQuaternion.z) ||
			!sameFloat(left.rotationQuaternion.w, right.rotationQuaternion.w) ||
			!sameFloat(left.signedScale.x, right.signedScale.x) ||
			!sameFloat(left.signedScale.y, right.signedScale.y) || !sameFloat(left.signedScale.z, right.signedScale.z))
		{
			return false;
		}
	}

	return true;
}

// 배치할 두 NPC 몸체의 지면 기준 중심 높이와 반높이를 비교해 수직 구간이 겹치는지 검사한다.
bool_t NpcBatchBodiesOverlapVertically(const f32_t leftGroundY, const f32_t rightGroundY)
{
	const f32_t leftCenterY = leftGroundY + PLAYER_CENTER_OFFSET_Y;
	const f32_t rightCenterY = rightGroundY + PLAYER_CENTER_OFFSET_Y;

	return std::abs(leftCenterY - rightCenterY) <= PLAYER_HALF_EXTENT_Y * 2.f;
}

// NPC 몸체와 월드 충돌 상자의 수직 구간을 비교해 배치 후보가 충돌 높이에 걸리는지 확인한다.
bool_t NpcBatchBodyOverlapsCollisionHeight(const f32_t groundY, const WORLD_GAMEPLAY_PLACEMENT& collisionBox)
{
	const f32_t centerY = groundY + PLAYER_CENTER_OFFSET_Y;

	return std::abs(centerY - collisionBox.position.y) <= collisionBox.halfExtents.y + PLAYER_HALF_EXTENT_Y;
}

// value.x, value.y, value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t IsFinite(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

// value.x, value.y, value.z, value.w 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t IsFiniteQuaternion(const float4_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
}

/* Animated Prop authoring edits a whole placement pose in degrees and
	   stores the normalized quaternion the Deploy placement row owns. The
	   World Sequence panel keeps its own equivalent for keyframe offsets. */
// 회전 쿼터니언을 행렬로 변환한다. 계산 입력은 XMLoadFloat4(&value)이다.
float3_t DeployQuaternionToEulerDegrees(const float4_t& value)
{
	/* Exact inverse of XMQuaternionRotationRollPitchYaw (M = Mz*Mx*My,
		   row-vector). Yaw and roll use atan2 so Y keeps the full +-180
		   range; only pitch stays asin-limited to +-90. */
	constexpr f32_t radiansToDegrees = 180.f / DirectX::XM_PI;
	float4x4_t rotation{};

	XMStoreFloat4x4(&rotation, XMMatrixRotationQuaternion(XMLoadFloat4(&value)));

	const f32_t sinPitch = (std::max)(-1.f, (std::min)(1.f, -rotation._32));
	const f32_t pitch = std::asin(sinPitch);
	f32_t yaw = 0.f;
	f32_t roll = 0.f;

	if (std::abs(sinPitch) < 0.99999f)
	{
		yaw = std::atan2(rotation._31, rotation._33);
		roll = std::atan2(rotation._12, rotation._22);
	}
	else
	{
		yaw = std::atan2(-rotation._13, rotation._11);
	}

	return float3_t(pitch * radiansToDegrees, yaw * radiansToDegrees, roll * radiansToDegrees);
}

// 배치 도구에서 입력한 오일러 각도를 도에서 라디안으로 변환한 뒤 런타임 회전용 쿼터니언을 만든다.
float4_t DeployEulerDegreesToQuaternion(const float3_t& value)
{
	constexpr f32_t degreesToRadians = DirectX::XM_PI / 180.f;
	vector_t quaternion = XMQuaternionRotationRollPitchYaw(
		value.x * degreesToRadians,
		value.y * degreesToRadians,
		value.z * degreesToRadians);

	quaternion = XMQuaternionNormalize(quaternion);

	if (XMVectorGetW(quaternion) < 0.f)
	{
		quaternion = XMVectorNegate(quaternion);
	}

	float4_t result{};

	XMStoreFloat4(&result, quaternion);

	return result;
}

// 직전 편집 항목에 마우스가 잠시 머문 경우에만 전달된 설명을 툴팁으로 표시한다.
void ShowAuthoringHelp(const char_t* text)
{
	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
	{
		ImGui::SetTooltip("%s", text);
	}
}

// 애니메이션 배치물의 이름·식별자를 대소문자 구분 없이 검색어와 대조한다. 빈 필터는 모든 항목을 통과시킨다.
bool_t MatchesAnimatedPropFilter(const string& label, const string& assetId, const char_t* filter)
{
	if (nullptr == filter || '\0' == *filter)
	{
		return true;
	}

	const auto lowered = [](string value)
	{
		std::transform(
			value.begin(),
			value.end(),
			value.begin(),
			[](const unsigned char character)
			{
				return static_cast<char_t>(std::tolower(character));
			});
		return value;
	};
	const string needle = lowered(filter);

	return string::npos != lowered(label).find(needle) || string::npos != lowered(assetId).find(needle);
}

string Editor_AreaShortName(const string& areaId)
{
	// 판단 1. "LV_BER_BERNCASTLE" == areaId 조건이 맞는 경우 "bern"를 반환한다.
	if ("LV_BER_BERNCASTLE" == areaId)
	{
		return "bern";
	}

	if ("LV_LUT_HEARTRB_ED" == areaId)
	{
		return "valtan";
	}

	if ("LV_DEV_TRAINING_GROUND" == areaId)
	{
		return "training";
	}

	if ("LV_LOBBY_CLASSSELECT_SL00" == areaId)
	{
		return "character-select";
	}

	string lowered;

	for (const char character : areaId)
	{
		lowered += static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
	}

	return lowered;
}

// NPC 원형 ID의 문자를 정규화해 배치 편집기에서 쓸 원형 토큰을 구성한다.
string Editor_NpcArchetypeToken(const string& archetypeId)
{
	string token;
	token.reserve(archetypeId.size());

	for (const char_t character : archetypeId)
	{
		token += static_cast<char_t>(std::tolower(static_cast<unsigned char>(character)));
	}

	// 판단 1. 배치 ID의 NPC 종류 부분을 만들 때는 대소문자를 통일하고 맨 앞의 npc_만 뺀다. 이름 중간에 같은
	// 글자가 있어도 ID에서 사라지지 않는다.
	if (0 == token.rfind("npc_", 0))
	{
		token.erase(0, 4);
	}

	return token;
}

// 0u 값이 hash와 같은 경우 1u를 반환한다. 그 밖에는 hash를 반환한다.
uint32_t Editor_StableSeed(const string& value)
{
	uint32_t hash = 2166136261u;

	for (const unsigned char character : value)
	{
		hash ^= character;
		hash *= 16777619u;
	}

	return 0u == hash ? 1u : hash;
}

// 편집 대상들의 각 축 좌표로 중앙 표시 프레임을 계산해 유효한 중심과 반지름을 함께 출력한다.
bool_t TryBuildCentralEditorFrame(const vector<float3_t>& positions, float3_t& outCenter, f32_t& outRadius)
{
	vector<f32_t> xValues;
	vector<f32_t> yValues;
	vector<f32_t> zValues;
	xValues.reserve(positions.size());
	yValues.reserve(positions.size());
	zValues.reserve(positions.size());

	// 판단 1. xValues에 넣을 값은 positions의 각 항목에서 가져온다.
	for (const float3_t& position : positions)
	{
		if (!IsFinite(position))
		{
			continue;
		}

		xValues.push_back(position.x);
		yValues.push_back(position.y);
		zValues.push_back(position.z);
	}

	// 판단 2. xValues에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (xValues.empty())
	{
		return false;
	}

	std::sort(xValues.begin(), xValues.end());
	std::sort(yValues.begin(), yValues.end());
	std::sort(zValues.begin(), zValues.end());

	const auto sampleQuantile = [](const vector<f32_t>& values, f32_t quantile)
	{
		const size_t index = static_cast<size_t>((values.size() - 1) * quantile + 0.5f);

		return values[index];
	};

	const float3_t center(
		sampleQuantile(xValues, 0.50f),
		sampleQuantile(yValues, 0.50f),
		sampleQuantile(zValues, 0.50f));
	const f32_t centralSpanX = sampleQuantile(xValues, 0.95f) - sampleQuantile(xValues, 0.05f);
	const f32_t centralSpanZ = sampleQuantile(zValues, 0.95f) - sampleQuantile(zValues, 0.05f);
	const f32_t radius = (std::max)(75.f, (std::max)(centralSpanX, centralSpanZ) * 0.35f);

	// 판단 3. radius가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!IsFinite(center) || !std::isfinite(radius) || radius <= 0.f)
	{
		return false;
	}

	outCenter = center;
	outRadius = radius;

	return true;
}

/* Frames every enabled player spawn the Area declares. It used to take a
	preferred placement id, but no authored document has ever carried the two
	ids the caller asked for, so that lookup always fell through to whichever
	spawn happened to come first and the named branches were dead weight. The
	spawn set is the stable authoring focus: it is what the Area declares as
	the playable entry, and it cannot be dragged away by backdrop meshes. */
// 활성 상태이고 좌표가 유효한 플레이어 스폰을 모아 미리보기의 중심과 거리 범위를 계산한다.
bool_t TryBuildGameplaySpawnFrame(const CWorldGameplayDocument& document, float3_t& outCenter, f32_t& outRadius)
{
	float3_t minimum{};
	float3_t maximum{};
	bool_t hasSpawn = false;

	// 판단 1. document.Get_Placements()에는 개별 적용 대상이 들어 있다. minimum.x 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const WORLD_GAMEPLAY_PLACEMENT& placement : document.Get_Placements())
	{
		if (WORLD_PLACEMENT_KIND::PLAYER_SPAWN != placement.eKind || !placement.isEnabled ||
			!IsFinite(placement.position))
		{
			continue;
		}

		if (!hasSpawn)
		{
			minimum = placement.position;
			maximum = placement.position;
			hasSpawn = true;
			continue;
		}

		minimum.x = (std::min)(minimum.x, placement.position.x);
		minimum.y = (std::min)(minimum.y, placement.position.y);
		minimum.z = (std::min)(minimum.z, placement.position.z);
		maximum.x = (std::max)(maximum.x, placement.position.x);
		maximum.y = (std::max)(maximum.y, placement.position.y);
		maximum.z = (std::max)(maximum.z, placement.position.z);
	}

	if (!hasSpawn)
	{
		return false;
	}

	outCenter =
		float3_t((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f, (minimum.z + maximum.z) * 0.5f);
	outRadius = (std::max)(35.f, (std::max)(maximum.x - minimum.x, maximum.z - minimum.z) * 0.75f);

	return true;
}

// 베른 성 Area에서 배치 레코드의 에셋이 카탈로그의 landscape 그룹에 속하는지 검사한다.
bool_t IsBernLandscapePlacement(const CMapAssetCatalog& catalog, const MAP_PLACEMENT_RECORD& record)
{
	if ("LV_BER_BERNCASTLE" != catalog.Get_AreaId())
	{
		return false;
	}

	const MAP_ASSET_ENTRY* asset = catalog.Find(record.assetId);

	return nullptr != asset && asset->groupId == "landscape";
}

bool_t IsBatchEligible(const MAP_ASSET_ENTRY& asset)
{
	return CMapAssetManager::Is_BatchEligible(asset);
}

HRESULT BuildStaticInstance(
	const MAP_ASSET_ENTRY& asset,
	const shared_ptr<CModel>& model,
	const MAP_PLACEMENT_RECORD& record,
	FMapStaticInstance& outInstance)
{
	return CMapAssetManager::Build_StaticInstance(asset, model, record, outInstance);
}

bool_t MatchesFilter(const string& text, const char* pFilter)
{
	// 판단 1. 편집기 검색 대상과 입력 필터를 같은 대소문자 기준으로 맞춰 부분 일치를 검사한다.
	if (nullptr == pFilter || '\0' == *pFilter)
	{
		return true;
	}

	string haystack = text;
	string needle = pFilter;
	std::transform(
		haystack.begin(),
		haystack.end(),
		haystack.begin(),
		[](unsigned char value)
		{
			return static_cast<char>(std::tolower(value));
		});
	std::transform(
		needle.begin(),
		needle.end(),
		needle.begin(),
		[](unsigned char value)
		{
			return static_cast<char>(std::tolower(value));
		});

	return string::npos != haystack.find(needle);
}

// 입력 바이트를 현재 해시 값과 XOR한 뒤 FNV 소수를 곱해 다음 바이트에 이어 쓸 해시 상태를 갱신한다.
uint64_t HashStableAuthoringId(const string& value)
{
	uint64_t hash = 14695981039346656037ull;

	for (const unsigned char character : value)
	{
		hash ^= static_cast<uint64_t>(character);
		hash *= 1099511628211ull;
	}

	return hash;
}

// 정수 식별값을 0으로 채운 16자리 16진 문자열로 바꿔 저장·표시 키의 형식을 유지한다.
string ToStableHex(const uint64_t value)
{
	ostringstream output;
	output << std::hex << std::setfill('0') << std::setw(16) << value;

	return output.str();
}

// 내비게이션 편집값의 절대 차이가 0.000001 이하이면 같은 실수값으로 처리한다.
bool_t IsSameNavigationFloat(f32_t left, f32_t right)
{
	return std::fabs(left - right) <= 0.000001f;
}

// Area ID, 격자 크기와 원점 등의 내비게이션 식별값을 비교해 두 문서가 같은 격자를 다루는지 확인한다.
bool_t HasSameNavigationGridIdentity(const NAVGRID_AUTHORING_DESC& left, const NAVGRID_AUTHORING_DESC& right)
{
	return left.areaId == right.areaId && left.width == right.width && left.height == right.height &&
		   IsSameNavigationFloat(left.cellSize, right.cellSize) && IsSameNavigationFloat(left.originX, right.originX) &&
		   IsSameNavigationFloat(left.originZ, right.originZ);
}

// 두 경로의 점·상위 경로와 구분 성분을 어휘적으로 정규화한 뒤 비교해 같은 내비게이션 경로 표기인지 판단한다.
bool_t HasSameNavigationPath(const std::filesystem::path& left, const std::filesystem::path& right)
{
	return left.lexically_normal() == right.lexically_normal();
}

// path 경로를 바이너리 스트림 input으로 열어 읽는다.
bool_t ReadTextFile(const std::filesystem::path& path, string& outText)
{
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		return false;
	}

	outText.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());

	return input.good() || input.eof();
}

// JSON 항목에서 문자열 값을 읽어 outValue에 기록한다.
bool_t ReadRequiredString(const Client::DATA_JSON_VALUE& object, const char_t* pName, string& outValue)
{
	const Client::DATA_JSON_VALUE* value = object.Find(pName);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String() || value->Get_String().empty())
	{
		return false;
	}

	outValue = value->Get_String();

	return true;
}

/* is_regular_file reports a missing file through the error_code, so a
	   bare "if (error)" cannot separate an absent optional document from a
	   real inspection failure. Only the latter may abort a load. */
// 파일이 없다는 결과와 그 밖의 조회 오류를 구분해 실제 검사 실패만 오류로 보고한다.
bool_t IsFileInspectionFailure(const error_code& error)
{
	return error && error != std::errc::no_such_file_or_directory;
}

// relative를 CProjectDataRoot::Resolve에 전달하고 이 단계의 결과를 호출자에게 반환한다.
std::filesystem::path ResolveDataCatalogPath(const string& value)
{
	const std::filesystem::path serialized(value);

	if (serialized.empty() || serialized.is_absolute() || serialized.has_root_path())
	{
		return {};
	}

	auto part = serialized.begin();

	// 판단 1. serialized의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (part == serialized.end() || *part != L"Data")
	{
		return {};
	}

	std::filesystem::path relative;

	for (++part; part != serialized.end(); ++part)
	{
		relative /= *part;
	}

	return CProjectDataRoot::Resolve(relative);
}

// 직접 호출 · CMapTool::Render_DestructionSimulationTimeline(MapTool_DestructionPanels.cpp)
// state의 DESTRUCTION_SIMULATION_PLAYBACK_STATE::STOPPED 분기는 "STOPPED"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char_t* SimulationPlaybackStateLabel(const DESTRUCTION_SIMULATION_PLAYBACK_STATE state)
{
	switch (state)
	{
	case DESTRUCTION_SIMULATION_PLAYBACK_STATE::STOPPED:
		return "STOPPED";
	case DESTRUCTION_SIMULATION_PLAYBACK_STATE::PLAYING:
		return "PLAYING";
	case DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED:
		return "PAUSED";
	case DESTRUCTION_SIMULATION_PLAYBACK_STATE::FINISHED:
		return "FINISHED";
	case DESTRUCTION_SIMULATION_PLAYBACK_STATE::END:
	default:
		return "INVALID";
	}
}

// 직접 호출 · CMapTool::Render_DestructionSimulationDetail(MapTool_DestructionPanels.cpp)
// state의 DESTRUCTION_SIMULATION_ELEMENT_STATE::WAITING 분기는 "WAITING"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char_t* SimulationElementStateLabel(const DESTRUCTION_SIMULATION_ELEMENT_STATE state)
{
	switch (state)
	{
	case DESTRUCTION_SIMULATION_ELEMENT_STATE::WAITING:
		return "WAITING";
	case DESTRUCTION_SIMULATION_ELEMENT_STATE::ACTIVE:
		return "ACTIVE";
	case DESTRUCTION_SIMULATION_ELEMENT_STATE::EXPIRED:
		return "EXPIRED";
	case DESTRUCTION_SIMULATION_ELEMENT_STATE::FILTERED:
		return "FILTERED";
	case DESTRUCTION_SIMULATION_ELEMENT_STATE::END:
	default:
		return "INVALID";
	}
}

/* Two co-located Deploy walls that share every authored simulation value are
	   one wall to the author. They stay two document elements because an element
	   owns exactly one source placement, but the outliner, the authoring panel and
	   the Solo scope treat them as a single emitter. Profiles whose emitters were
	   tuned apart (the 3705102 wall ring) stay split, so a linked Apply can never
	   overwrite a direction the author set per wall. */
// x, y, z 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t HasSharedEmitterAuthoring(
	const Client::DESTRUCTION_SIMULATION_ELEMENT& left, const Client::DESTRUCTION_SIMULATION_ELEMENT& right)
{
	return left.vSpawnOffset.x == right.vSpawnOffset.x && left.vSpawnOffset.y == right.vSpawnOffset.y &&
		   left.vSpawnOffset.z == right.vSpawnOffset.z && left.vDirection.x == right.vDirection.x &&
		   left.vDirection.y == right.vDirection.y && left.vDirection.z == right.vDirection.z &&
		   left.fSpeedMetersPerSecond == right.fSpeedMetersPerSecond && left.fGravityScale == right.fGravityScale &&
		   left.fLifetimeSeconds == right.fLifetimeSeconds && left.Trigger.eKind == right.Trigger.eKind &&
		   left.Trigger.fTimeSeconds == right.Trigger.fTimeSeconds &&
		   left.Trigger.receiverCollisionId == right.Trigger.receiverCollisionId;
}

// 2u 값이 profile.Elements.size() 초과인 경우 false를 반환한다.
bool_t AreEmittersAuthoredAsOneWall(const Client::DESTRUCTION_SIMULATION_PROFILE& profile)
{
	if (2u > profile.Elements.size())
	{
		return false;
	}

	// 판단 1. 벽 하나로 편집하려면 방출기가 적어도 두 개이고 나머지 모두가 첫 요소와 같은 공용 저작 설정을 가져야 한다.
	// 하나라도 값이 다르면 묶음 편집 대상으로 취급하지 않는다.
	for (size_t index = 1u; index < profile.Elements.size(); ++index)
	{
		if (!HasSharedEmitterAuthoring(profile.Elements[0], profile.Elements[index]))
		{
			return false;
		}
	}

	return true;
}

// 직접 호출 · CMapTool::Render_DestructionSimulationTimeline(MapTool_DestructionPanels.cpp)
// scope의 DESTRUCTION_SIMULATION_SCOPE::ALL_DEBRIS 분기는 "ALL FRAGMENTS"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char_t* SimulationScopeLabel(const DESTRUCTION_SIMULATION_SCOPE scope)
{
	switch (scope)
	{
	case DESTRUCTION_SIMULATION_SCOPE::ALL_DEBRIS:
		return "ALL FRAGMENTS";
	case DESTRUCTION_SIMULATION_SCOPE::SOLO_SELECTED:
		return "SOLO EMITTER";
	case DESTRUCTION_SIMULATION_SCOPE::SOLO_FRAGMENT:
		return "SOLO FRAGMENT";
	case DESTRUCTION_SIMULATION_SCOPE::END:
	default:
		return "INVALID";
	}
}

// lengthSquared가 유한하지 않은 경우 또는 lengthSquared 값이 0.000001f 이하인 경우 false를 반환한다.
bool_t NormalizeSimulationDirection(float3_t& direction)
{
	const f32_t lengthSquared = direction.x * direction.x + direction.y * direction.y + direction.z * direction.z;

	// 판단 1. lengthSquared가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(lengthSquared) || lengthSquared <= 0.000001f)
	{
		return false;
	}

	const f32_t inverseLength = 1.f / std::sqrt(lengthSquared);
	direction.x *= inverseLength;
	direction.y *= inverseLength;
	direction.z *= inverseLength;

	return true;
}
NS_END
