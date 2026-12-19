#include "DeployPropCatalog.h"
#include "Client_StdDefines.h"
#include "Loading_MapCatalog.h"
#include "RuntimeAssetRoot.h"

static constexpr const char* CATALOG_MAGIC = "LOSTARK_DEPLOY_PROP_CATALOG";
static constexpr const char* PLACEMENT_MAGIC = "LOSTARK_DEPLOY_PROP_PLACEMENTS";
/* Keep the historical name as the v2 compatibility marker because the
   Valtan extraction contract audits that exact admission boundary. */
static constexpr uint32_t CATALOG_FORMAT_VERSION = 2;
static constexpr uint32_t CATALOG_FORMAT_VERSION_V2 = CATALOG_FORMAT_VERSION;
static constexpr uint32_t CATALOG_FORMAT_VERSION_V3 = 3;
static constexpr uint32_t PLACEMENT_FORMAT_VERSION_V1 = 1;
static constexpr uint32_t PLACEMENT_FORMAT_VERSION_V2 = 2;
static constexpr uint32_t MAX_ASSET_COUNT = 64;
static constexpr uint32_t MAX_PLACEMENT_COUNT = 4096;

// 호출 위치 · CDeployPropCatalog::Load
// 대상 경로를 기준 루트에 대한 상대 경로로 바꾼 뒤 루트 밖으로 나가는 구성요소인지 판정한다.
static bool_t IsInsideRoot(const std::filesystem::path& root, const std::filesystem::path& candidate)
{
	error_code error;
	const std::filesystem::path relative = std::filesystem::relative(candidate, root, error);

	if (error || relative.empty() || relative.is_absolute())
	{
		return false;
	}

	const auto first = relative.begin();

	return first != relative.end() && *first != L"..";
}

// 호출 위치 · Validate_Placement
// row.position.x, row.position.y, row.position.z, quaternionLength 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t IsFinite(const DEPLOY_PROP_PLACEMENT& row)
{
	const f32_t quaternionLength = XMVectorGetX(XMVector4Length(XMLoadFloat4(&row.rotationQuaternion)));

	return std::isfinite(row.position.x) && std::isfinite(row.position.y) && std::isfinite(row.position.z) &&
		   std::isfinite(quaternionLength) && quaternionLength > 0.000001f && std::isfinite(row.uniformScale) &&
		   row.uniformScale > 0.000001f;
}

// 호출 위치 · Validate_Placement
// assets에서 id 값이 assetId와 일치하는 항목을 찾는다.
static bool_t Is_KnownAsset(const vector<DEPLOY_PROP_ASSET_ENTRY>& assets, const string& assetId)
{
	return assets.end() != std::find_if(
							   assets.begin(),
							   assets.end(),
							   [&](const DEPLOY_PROP_ASSET_ENTRY& asset)
							   {
								   return asset.id == assetId;
							   });
}

// 호출 위치 · CDeployPropCatalog::Load
// role.size() 값이 256u 초과인 경우 false를 반환한다. role에 size를 전달한다.
static bool_t Is_ValidAnimationRole(const string& role)
{
	if (role.size() > 256u)
	{
		return false;
	}

	return role.end() == std::find_if(
							 role.begin(),
							 role.end(),
							 [](const unsigned char value)
							 {
								 return value < 0x20u;
							 });
}

// 대표 호출 위치 · CDeployPropCatalog::Load
// 0u 등의 값을 대응하는 항목과 비교한다.
static bool_t Validate_Placement(const DEPLOY_PROP_PLACEMENT& row, const vector<DEPLOY_PROP_ASSET_ENTRY>& assets)
{
	// 판단 1. 모두 일치해야 true다.
	if (0u == row.runtimePlacementId || row.sourcePlacementId.empty() || !Is_KnownAsset(assets, row.assetId) ||
		!IsFinite(row))
	{
		return false;
	}

	if (DEPLOY_PROP_PLACEMENT_PROVENANCE::SOURCE_EXACT == row.provenance)
	{
		return 0u != row.deployActorId && 0u != row.propDefinitionId;
	}

	if (DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED != row.provenance)
	{
		return false;
	}

	/* Project-authored rows cannot impersonate source evidence. Their stable
	   runtime/source IDs are project IDs and every extractor-only field stays
	   zero until a real source row is imported. */
	return 0u == row.deployActorId && 0u == row.propDefinitionId && 0u == row.stateOffActionId &&
		   0u == row.triggerBinaryOccurrenceCount;
}

// 호출 위치 · CDeployPropCatalog::Save_Placements
// DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED 값이 provenance와 같은 경우 "PROJECT_AUTHORED"를 선택하고 그 밖에는 "SOURCE_EXACT"를 반환한다.
static const char* To_ProvenanceToken(const DEPLOY_PROP_PLACEMENT_PROVENANCE provenance)
{
	return DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED == provenance ? "PROJECT_AUTHORED" : "SOURCE_EXACT";
}

// 호출 위치 · CDeployPropCatalog::Load
// token의 "SOURCE_EXACT" 토큰을 DEPLOY_PROP_PLACEMENT_PROVENANCE::SOURCE_EXACT로 해석해 outProvenance에 기록한다. 알려지지 않은 토큰은 false다.
static bool_t Parse_ProvenanceToken(const string& token, DEPLOY_PROP_PLACEMENT_PROVENANCE& outProvenance)
{
	if ("SOURCE_EXACT" == token)
	{
		outProvenance = DEPLOY_PROP_PLACEMENT_PROVENANCE::SOURCE_EXACT;
		return true;
	}

	if ("PROJECT_AUTHORED" == token)
	{
		outProvenance = DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED;
		return true;
	}

	return false;
}

// 호출 위치 · CDeployPropCatalog::Save_Placements
// target에 “.tmp.” 표기를 결합해 파일 경로를 구성한다.
static std::filesystem::path Make_TemporaryPlacementPath(const std::filesystem::path& target)
{
	static atomic<uint64_t> serial = 0u;
	const uint64_t timestamp = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());

	return std::filesystem::path(
		target.wstring() + L".tmp." + std::to_wstring(timestamp) + L"." + std::to_wstring(++serial));
}

NS_BEGIN(Client)
// 대표 호출 위치 · DeployPropRuntime.cpp의 CDeployPropRuntime::Load_Area
// expectedAreaId가 비어 있는 경우 false를 반환한다. expectedAreaId를 Load에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CDeployPropCatalog::Load_Default(const string& expectedAreaId)
{
	// 판단 1. 빈 구역 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (expectedAreaId.empty())
	{
		m_Status = "DeployProp expected area is empty";
		return false;
	}

	const std::filesystem::path root = CMapAssetCatalog::Get_MapDataRoot();

	return Load(
		root / (std::filesystem::path(expectedAreaId).wstring() + L".deployassets"),
		root / (std::filesystem::path(expectedAreaId).wstring() + L".deployplacements"),
		expectedAreaId);
}

// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh
// catalogPath 경로를 바이너리 스트림 catalog으로 열어 읽는다. kind가 "STATIC"인 분기에서는 entry.kind에 DEPLOY_PROP_MODEL_KIND::STATIC를 기록한다.
bool_t CDeployPropCatalog::Load(
	const std::filesystem::path& catalogPath, const std::filesystem::path& placementPath, const string& expectedAreaId)
{
	m_bReady = false;
	m_PlacementPath.clear();
	ifstream catalog(catalogPath, std::ios::binary);
	string magic;
	string areaId;
	uint32_t catalogVersion = {};
	uint32_t assetCount = {};

	if (!catalog || !(catalog >> magic >> catalogVersion >> std::quoted(areaId) >> assetCount) ||
		magic != CATALOG_MAGIC ||
		(catalogVersion != CATALOG_FORMAT_VERSION_V2 && catalogVersion != CATALOG_FORMAT_VERSION_V3) ||
		areaId != expectedAreaId || 0 == assetCount || assetCount > MAX_ASSET_COUNT)
	{
		m_Status = "DeployProp catalog header is invalid";
		return false;
	}

	const std::filesystem::path assetRoot = CRuntimeAssetRoot::Get();

	vector<DEPLOY_PROP_ASSET_ENTRY> stagedAssets;
	unordered_set<string> assetIds;
	unordered_set<wstring> prototypeTags;
	stagedAssets.reserve(assetCount);

	for (uint32_t index = 0; index < assetCount; ++index)
	{
		string kind;
		string intactPath;
		string intactPrototype;
		string fracturedPath;
		string fracturedPrototype;
		uint32_t deferredEmissiveOverlay = {};
		DEPLOY_PROP_ASSET_ENTRY entry{};

		if (!(catalog >> std::quoted(entry.id) >> kind >> std::quoted(entry.label) >> std::quoted(intactPath) >>
			  std::quoted(intactPrototype) >> std::quoted(fracturedPath) >> std::quoted(fracturedPrototype) >>
			  entry.emissiveIntensity >> deferredEmissiveOverlay >> std::quoted(entry.evidence)))
		{
			m_Status = "DeployProp catalog row is truncated at " + std::to_string(index);
			return false;
		}

		if (CATALOG_FORMAT_VERSION_V3 == catalogVersion && !(catalog >> std::quoted(entry.animationRoles.intactClip) >>
															 std::quoted(entry.animationRoles.fracturedClip)))
		{
			m_Status = "DeployProp catalog animation roles are truncated at " + std::to_string(index);
			return false;
		}

		entry.strictAnimationRoles = CATALOG_FORMAT_VERSION_V3 == catalogVersion;

		if (kind == "STATIC")
		{
			entry.kind = DEPLOY_PROP_MODEL_KIND::STATIC;
		}
		else if (kind == "ANIM")
		{
			entry.kind = DEPLOY_PROP_MODEL_KIND::ANIM;

			if (CATALOG_FORMAT_VERSION_V2 == catalogVersion)
			{
				entry.animationRoles.intactClip = "on";
				entry.animationRoles.fracturedClip = "off";
			}
		}
		else
		{
			m_Status = "DeployProp catalog kind is invalid";
			return false;
		}

		entry.intactRelativePath = std::filesystem::path(intactPath).lexically_normal();
		entry.intactResolvedPath = CRuntimeAssetRoot::Resolve(entry.intactRelativePath);
		entry.intactPrototypeTag.assign(intactPrototype.begin(), intactPrototype.end());
		entry.fracturedRelativePath = std::filesystem::path(fracturedPath).lexically_normal();
		entry.fracturedPrototypeTag.assign(fracturedPrototype.begin(), fracturedPrototype.end());
		entry.deferredEmissiveOverlay = 0u != deferredEmissiveOverlay;

		if (!fracturedPath.empty())
		{
			entry.fracturedResolvedPath = CRuntimeAssetRoot::Resolve(entry.fracturedRelativePath);
		}

		// A STATIC prop may omit its fractured model when the authored mutation
		// ends at DESPAWNED, which is how the Valtan arena floor sectors are
		// authored. The pair stays all-or-nothing so a half-declared row can
		// never reach the runtime, and ANIM still refuses a fractured model.
		const bool_t declaresFractured = !fracturedPath.empty() || !fracturedPrototype.empty();
		const bool_t requiresFractured = entry.kind == DEPLOY_PROP_MODEL_KIND::STATIC && declaresFractured;

		// 판단 1. entry.emissiveIntensity가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		// 실패 조건 1. 배치 정의에는 원본 ID·표시 이름·근거와 자원 루트 안의 모델 경로가 필요하다.
		// 실패 조건 2. 파손 모델을 요구하는 경우에는 그 모델도 있어야 하고 원형 태그가 등록 목록에서 겹치지 않아야 한다.
		if (entry.id.empty() || entry.label.empty() || entry.evidence.empty() ||
			entry.intactRelativePath.is_absolute() || entry.intactRelativePath.extension() != L".wmodel" ||
			entry.intactPrototypeTag.empty() || !IsInsideRoot(assetRoot, entry.intactResolvedPath) ||
			!std::filesystem::is_regular_file(entry.intactResolvedPath) ||
			(requiresFractured &&
			 (entry.fracturedRelativePath.is_absolute() || entry.fracturedRelativePath.extension() != L".wmodel" ||
			  entry.fracturedPrototypeTag.empty() || !IsInsideRoot(assetRoot, entry.fracturedResolvedPath) ||
			  !std::filesystem::is_regular_file(entry.fracturedResolvedPath))) ||
			(declaresFractured && (fracturedPath.empty() || fracturedPrototype.empty())) ||
			(entry.kind == DEPLOY_PROP_MODEL_KIND::ANIM && declaresFractured) ||
			!std::isfinite(entry.emissiveIntensity) || entry.emissiveIntensity < 0.f || deferredEmissiveOverlay > 1u ||
			(entry.deferredEmissiveOverlay && entry.kind != DEPLOY_PROP_MODEL_KIND::STATIC) ||
			(entry.kind == DEPLOY_PROP_MODEL_KIND::STATIC &&
			 (!entry.animationRoles.intactClip.empty() || !entry.animationRoles.fracturedClip.empty())) ||
			!Is_ValidAnimationRole(entry.animationRoles.intactClip) ||
			!Is_ValidAnimationRole(entry.animationRoles.fracturedClip) || !assetIds.insert(entry.id).second ||
			!prototypeTags.insert(entry.intactPrototypeTag).second ||
			(requiresFractured && !prototypeTags.insert(entry.fracturedPrototypeTag).second))
		{
			m_Status = "DeployProp catalog validation failed for " + entry.id;
			return false;
		}

		stagedAssets.push_back(std::move(entry));
	}

	string trailing;

	if (catalog >> trailing)
	{
		m_Status = "DeployProp catalog contains trailing data";
		return false;
	}

	ifstream placements(placementPath, std::ios::binary);
	string placementAreaId;
	uint32_t placementVersion = {};
	uint32_t placementCount = {};

	if (!placements || !(placements >> magic >> placementVersion >> std::quoted(placementAreaId) >> placementCount) ||
		magic != PLACEMENT_MAGIC ||
		(placementVersion != PLACEMENT_FORMAT_VERSION_V1 && placementVersion != PLACEMENT_FORMAT_VERSION_V2) ||
		placementAreaId != areaId || placementCount > MAX_PLACEMENT_COUNT)
	{
		m_Status = "DeployProp placement header is invalid";
		return false;
	}

	vector<DEPLOY_PROP_PLACEMENT> stagedPlacements;
	unordered_set<uint64_t> runtimeIds;
	stagedPlacements.reserve(placementCount);

	for (uint32_t index = 0; index < placementCount; ++index)
	{
		DEPLOY_PROP_PLACEMENT row{};
		uint32_t destructible = {};

		if (!(placements >> row.runtimePlacementId >> row.deployActorId >> row.propDefinitionId >>
			  std::quoted(row.sourcePlacementId) >> std::quoted(row.assetId) >> row.position.x >> row.position.y >>
			  row.position.z >> row.rotationQuaternion.x >> row.rotationQuaternion.y >> row.rotationQuaternion.z >>
			  row.rotationQuaternion.w >> row.uniformScale >> destructible >> row.stateOffActionId >>
			  row.triggerBinaryOccurrenceCount))
		{
			m_Status = "DeployProp placement row is truncated at " + std::to_string(index);
			return false;
		}

		row.destructible = 0 != destructible;

		if (PLACEMENT_FORMAT_VERSION_V2 == placementVersion)
		{
			string provenance;

			if (!(placements >> provenance) || !Parse_ProvenanceToken(provenance, row.provenance))
			{
				m_Status = "DeployProp placement provenance is invalid at " + std::to_string(index);
				return false;
			}
		}
		else
		{
			row.provenance = DEPLOY_PROP_PLACEMENT_PROVENANCE::SOURCE_EXACT;
		}

		// 판단 2. runtimeIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (destructible > 1 || !Validate_Placement(row, stagedAssets) ||
			!runtimeIds.insert(row.runtimePlacementId).second)
		{
			m_Status = "DeployProp placement validation failed at " + std::to_string(index);
			return false;
		}

		stagedPlacements.push_back(std::move(row));
	}

	if (placements >> trailing)
	{
		m_Status = "DeployProp placements contain trailing data";
		return false;
	}

	m_Assets = std::move(stagedAssets);
	m_Placements = std::move(stagedPlacements);
	m_AreaId = std::move(areaId);
	m_PlacementPath = placementPath.lexically_normal();
	m_bReady = true;
	m_Status = "DeployProp ready: " + std::to_string(m_Assets.size()) + " assets, " +
			   std::to_string(m_Placements.size()) + " placements";

	return true;
}

// 저장 대상으로 지정한 m_PlacementPath가 있어야 배치 문서를 쓴다. 경로가 비면 상태에 원인을 남기고 실패한다.
bool_t CDeployPropCatalog::Save_Placements()
{
	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (m_PlacementPath.empty())
	{
		m_Status = "DeployProp placement save path is empty";
		return false;
	}

	return Save_Placements(m_PlacementPath);
}

// 변경 내용을 temporary 임시 파일에 쓴 뒤 placementPath 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t CDeployPropCatalog::Save_Placements(const std::filesystem::path& placementPath)
{
	if (!m_bReady || m_AreaId.empty() || placementPath.empty() || m_Placements.size() > MAX_PLACEMENT_COUNT)
	{
		m_Status = "DeployProp placement save input is invalid";
		return false;
	}

	unordered_set<uint64_t> runtimeIds;
	runtimeIds.reserve(m_Placements.size());

	for (const DEPLOY_PROP_PLACEMENT& row : m_Placements)
	{
		// 판단 1. runtimeIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Validate_Placement(row, m_Assets) || !runtimeIds.insert(row.runtimePlacementId).second)
		{
			m_Status = "DeployProp placement save validation failed";
			return false;
		}
	}

	error_code error;
	const std::filesystem::path parent = placementPath.parent_path();

	if (!parent.empty())
	{
		std::filesystem::create_directories(parent, error);

		if (error)
		{
			m_Status = "DeployProp placement directory could not be created";
			return false;
		}
	}

	const std::filesystem::path temporary = Make_TemporaryPlacementPath(placementPath);
	{
		ofstream output(temporary, std::ios::binary | std::ios::trunc);

		if (!output)
		{
			m_Status = "DeployProp temporary placement file could not be opened";
			return false;
		}

		output << PLACEMENT_MAGIC << ' ' << PLACEMENT_FORMAT_VERSION_V2 << ' ' << std::quoted(m_AreaId) << ' '
			   << m_Placements.size() << '\n';
		output << std::setprecision(numeric_limits<f32_t>::max_digits10);

		for (const DEPLOY_PROP_PLACEMENT& row : m_Placements)
		{
			output << row.runtimePlacementId << ' ' << row.deployActorId << ' ' << row.propDefinitionId << ' '
				   << std::quoted(row.sourcePlacementId) << ' ' << std::quoted(row.assetId) << ' ' << row.position.x
				   << ' ' << row.position.y << ' ' << row.position.z << ' ' << row.rotationQuaternion.x << ' '
				   << row.rotationQuaternion.y << ' ' << row.rotationQuaternion.z << ' ' << row.rotationQuaternion.w
				   << ' ' << row.uniformScale << ' ' << (row.destructible ? 1u : 0u) << ' ' << row.stateOffActionId
				   << ' ' << row.triggerBinaryOccurrenceCount << ' ' << To_ProvenanceToken(row.provenance) << '\n';
		}

		output.flush();

		if (!output)
		{
			output.close();
			std::filesystem::remove(temporary, error);
			m_Status = "DeployProp temporary placement write failed";
			return false;
		}
	}

	if (!MoveFileExW(temporary.c_str(), placementPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		std::filesystem::remove(temporary, error);
		m_Status = "DeployProp atomic placement replace failed";
		return false;
	}

	m_PlacementPath = placementPath.lexically_normal();
	m_Status = "DeployProp placements saved atomically: " + std::to_string(m_Placements.size());

	return true;
}

// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PlaceSelectedDeploy
// placement를 m_Placements의 끝에 추가한다. placement 항목을 m_Placements 끝에 추가해 수집한 순서를 보존한다.
bool_t CDeployPropCatalog::Add_ProjectAuthoredPlacement(DEPLOY_PROP_PLACEMENT placement)
{
	if (!m_bReady || m_Placements.size() >= MAX_PLACEMENT_COUNT || 0u == placement.runtimePlacementId)
	{
		m_Status = "DeployProp project placement add input is invalid";
		return false;
	}

	placement.provenance = DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED;

	if (placement.sourcePlacementId.empty())
	{
		placement.sourcePlacementId = "project." + std::to_string(placement.runtimePlacementId);
	}

	// 판단 1. m_Placements.push_back 호출은 Validate_Placement 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!Validate_Placement(placement, m_Assets) || m_Placements.end() != std::find_if(
																			  m_Placements.begin(),
																			  m_Placements.end(),
																			  [&](const DEPLOY_PROP_PLACEMENT& row)
																			  {
																				  return row.runtimePlacementId ==
																						 placement.runtimePlacementId;
																			  }))
	{
		m_Status = "DeployProp project placement add validation failed";
		return false;
	}

	m_Placements.push_back(std::move(placement));
	m_Status = "DeployProp project placement added";

	return true;
}

// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Apply_AnimatedPropTransform
// m_Placements에서 runtimePlacementId 값이 placement.runtimePlacementId와 일치하는 항목을 찾는다.
bool_t CDeployPropCatalog::Update_ProjectAuthoredPlacement(const DEPLOY_PROP_PLACEMENT& placement)
{
	if (!m_bReady || DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED != placement.provenance ||
		!Validate_Placement(placement, m_Assets))
	{
		m_Status = "DeployProp project placement update input is invalid";
		return false;
	}

	const auto iter = std::find_if(
		m_Placements.begin(),
		m_Placements.end(),
		[&](const DEPLOY_PROP_PLACEMENT& row)
		{
			return row.runtimePlacementId == placement.runtimePlacementId;
		});

	// 판단 1. m_Placements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (iter == m_Placements.end() || DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED != iter->provenance ||
		iter->sourcePlacementId != placement.sourcePlacementId)
	{
		m_Status = "DeployProp project placement update target is immutable";
		return false;
	}

	*iter = placement;
	m_Status = "DeployProp project placement updated";

	return true;
}

// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Remove_SelectedAnimatedProp
// m_bReady 조건이 꺼진 경우 또는 0u 값이 runtimePlacementId와 같은 경우 false를 반환한다. m_Placements에서 iter에 해당하는 항목을 제거한다.
bool_t CDeployPropCatalog::Remove_ProjectAuthoredPlacement(const uint64_t runtimePlacementId)
{
	// 판단 1. m_Placements.erase 호출에 필요한 runtimePlacementId의 조건을 먼저 확인한다. !m_bReady || 0u ==
	// runtimePlacementId인 경우에는 false를 반환한다.
	if (!m_bReady || 0u == runtimePlacementId)
	{
		m_Status = "DeployProp project placement remove input is invalid";
		return false;
	}

	const auto iter = std::find_if(
		m_Placements.begin(),
		m_Placements.end(),
		[&](const DEPLOY_PROP_PLACEMENT& row)
		{
			return row.runtimePlacementId == runtimePlacementId;
		});

	if (iter == m_Placements.end() || DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED != iter->provenance)
	{
		m_Status = "DeployProp project placement remove target is immutable";
		return false;
	}

	m_Placements.erase(iter);
	m_Status = "DeployProp project placement removed";

	return true;
}

// 대표 호출 위치 · DeployPropRuntime.cpp의 CDeployPropRuntime::Load
// m_Assets에서 id 값이 assetId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const DEPLOY_PROP_ASSET_ENTRY* CDeployPropCatalog::Find(const string& assetId) const
{
	const auto iter = std::find_if(
		m_Assets.begin(),
		m_Assets.end(),
		[&](const DEPLOY_PROP_ASSET_ENTRY& entry)
		{
			return entry.id == assetId;
		});

	return iter == m_Assets.end() ? nullptr : &*iter;
}
NS_END
