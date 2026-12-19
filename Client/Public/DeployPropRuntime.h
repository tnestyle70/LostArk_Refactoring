#pragma once

#include "Client_Defines.h"
#include "DeployPropCatalog.h"
#include "DeployPropObject.h"

NS_BEGIN(Client)

// MapTool_Placements.cpp의 CMapTool::Apply_AnimatedPropTransform에서 지역 선언에 쓰고, MapTool_DestructionAuthoring.cpp의 CMapTool::Select_DestructionWall에서 매개변수로 받는다.
struct DEPLOY_RUNTIME_ENTRY
{
	DEPLOY_PROP_PLACEMENT placement;
	shared_ptr<CDeployPropObject> object;
};

#ifdef _DEBUG
// WorldSceneTool.cpp의 CWorldSceneTool::Select_Deploy에서 지역 선언에 쓰고, CWorldSceneTool::Complete_DeployPick에서 매개변수로 받는다.
struct DEPLOY_WORLD_MESH_PICK
{
	uint64_t runtimePlacementId = 0u;
	uint32_t meshIndex = 0u;
	float3_t hitPosition{};
	string areaId, sourcePlacementId, assetId, modelAssetId, materialName;
	DEPLOY_PROP_MODEL_KIND modelKind = DEPLOY_PROP_MODEL_KIND::STATIC;
	DEPLOY_PROP_STATE state = DEPLOY_PROP_STATE::INTACT;
};
#endif

class CDeployPropRuntime final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CDeployPropRuntime& operator=(const CDeployPropRuntime&) = delete;
	CDeployPropRuntime& operator=(CDeployPropRuntime&& other) noexcept;

	/* Admits the shared DeployProp game object prototype and, for an Area, the
	   deploy models Load_Area later clones. The product loader stages these on
	   its worker thread; an Area whose loader contract keeps deploy out of that
	   bundle calls the same entry point so admission stays one implementation
	   rather than a second runtime path. */
	// 호출 위치 · Loader.cpp의 CLoader::Ready_DeployPropCore
	static bool_t Ensure_ObjectPrototype(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t levelIndex, string& outStatus);
	// 호출 위치 · Loader.cpp의 CLoader::Ready_DeployPropArea
	static bool_t Ensure_AreaPrototypes(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint32_t levelIndex,
		const string& areaId,
		string& outStatus,
		const atomic_bool* cancellation = nullptr,
		// Loader가 실패 전 작업·자산을 보관하도록 위험 호출 직전에 동기 통지한다.
		// 문자열 포인터는 callback 동안만 유효하며 소비자가 저장할 때 복사한다.
		const function<void(const char_t*, const char_t*, const wchar_t*)>& onOperation = nullptr,
		// 호출 동안만 빌리는 출력이다. false이면 이 호출이 실제로 확인한 실패·취소 코드를 반환한다.
		// 호출 뒤 취소 flag를 다시 읽어 이미 발생한 자원 실패를 취소로 바꾸지 않도록 한다.
		HRESULT* pFailureResult = nullptr);

	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize (areaId에 pEntry->pMapAreaId 전달)
	bool_t Load_Area(uint32_t levelIndex, const string& areaId);
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Stage_DeployProps
	bool_t Load(uint32_t levelIndex, CDeployPropCatalog catalog);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize 내부 람다
	bool_t Try_PickMovementSurface(
		const float3_t& rayOrigin, const float3_t& rayDirection, f32_t maxDistance, float3_t& outPosition) const;
#ifdef _DEBUG
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldMeshInspectionInput
	bool_t Try_PickInspectionSurface(
		const float3_t& rayOrigin, const float3_t& rayDirection, DEPLOY_WORLD_MESH_PICK& outSelection) const;
#endif
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	void Clear();
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Handle_LevelTransition
	void Reset_ClearedLevelTracking();

	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Restore_DestructionPreview (runtimePlacementId에 previous.first 전달)
	bool_t Set_State(uint64_t runtimePlacementId, DEPLOY_PROP_STATE state);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
	bool_t Set_States(const vector<pair<uint64_t, DEPLOY_PROP_STATE>>& placementStates);
	using DEPLOY_SURFACE_PRESENTATION_UPDATE = pair<uint64_t, DEPLOY_SURFACE_PRESENTATION_PACKET>;
	// 대표 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Commit_StagedDocument
	bool_t Set_SurfacePresentations(const vector<DEPLOY_SURFACE_PRESENTATION_UPDATE>& updates);
	// 대표 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Validate_AndStageSurfacePackets (runtimePlacementId에 owner.placementId 전달)
	bool_t Get_SurfacePresentation(uint64_t runtimePlacementId, DEPLOY_SURFACE_PRESENTATION_PACKET& outPacket) const;
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Set_DeployPhase
	bool_t Set_State_All(DEPLOY_PROP_STATE state);
	/* Applies a presentation-only camera inspection overlay to one exact,
	   stable set of Deploy placement IDs. It never changes Deploy state. */
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Refresh_CameraPreviewSurroundings
	bool_t Set_CameraPreviewSuppressed(const vector<uint64_t>& placementIds, bool_t suppressed);
	/* Snapshot of this Level's stable Deploy placement IDs.  Consumers use this
	   only to build a fully validated presentation-only selection. */
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Refresh_CameraPreviewSurroundings
	void Collect_PlacementIds(vector<uint64_t>& outPlacementIds) const;
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Validate_Stage (runtimePlacementId에 element.sourceRuntimePlacementId 전달)
	shared_ptr<CDeployPropObject> Find(uint64_t runtimePlacementId) const;

	// 소유 객체의 m_Catalog에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapEffectPlayer::Commit_StagedDocument(MapEffectPlayer.cpp)
	const CDeployPropCatalog& Get_Catalog() const
	{
		return m_Catalog;
	}
	// 소유 객체의 m_Entries에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Find_Entry(DestructionSimulationDocument.cpp)
	const vector<DEPLOY_RUNTIME_ENTRY>& Get_Entries() const
	{
		return m_Entries;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_KoukuSaydonArena::Debug_BeginCompositionWorldPreview(Level_KoukuSaydonArena.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PickDeployProp
	// 현재 보관 중인 레벨 인덱스가 유효한 배치 레벨 범위면 배치 런타임이 로드된 상태로 본다.
	bool_t Is_Loaded() const
	{
		return m_iLevelIndex < ETOUI(LEVEL::END);
	}

private:
	static void Remove_Entries(uint32_t levelIndex, vector<DEPLOY_RUNTIME_ENTRY>& entries);
	void Move_From(CDeployPropRuntime&& other) noexcept;

private:
	uint32_t m_iLevelIndex = ETOUI(LEVEL::END);
	CDeployPropCatalog m_Catalog;
	vector<DEPLOY_RUNTIME_ENTRY> m_Entries;
	unordered_map<uint64_t, size_t> m_EntryIndex;
	string m_Status = "DeployProp runtime not loaded";

public:
	// CDeployPropRuntime의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CDeployPropRuntime() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CDeployPropRuntime(const CDeployPropRuntime&) = delete;
	CDeployPropRuntime(CDeployPropRuntime&& other) noexcept;
	~CDeployPropRuntime();
};

NS_END
