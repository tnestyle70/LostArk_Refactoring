#pragma once

#include "DataJsonFwd.h"
#include "Client_StdDefines.h"
#include "MapTool.h"
#include "ProjectDataRoot.h"
#include "DestructionSimulationController.h"

NS_BEGIN(Client)
struct FMapStaticInstance;
NS_END

NS_BEGIN(MapToolDetail)

constexpr const char* KOUKU_AREA_ID = "LV_LUT_MIDNIGHTC_ED";
/* build_arena_rise.py splits the 430 visible arena placements into
	   32-track templates. Every instance has to start on the same frame; their
	   own startDelayMs staggers the rise from the floor upward. */
constexpr uint32_t KOUKU_ARENA_RISE_INSTANCE_COUNT = 14u;
/* Instances converted straight from the original UE3 Matinee source are
	   named after the sequence they came from, so the whole import plays by
	   walking the document instead of a hand written list. */
constexpr const char* KOUKU_ORIGINAL_INSTANCE_PREFIX = "world.sequence.instance.original_";
/* Every imported Mario stage sequence shares this prefix, so the loop
	   picks them up from the document rather than a list that would fall
	   behind the next import. */
constexpr const char* KOUKU_MARIO_INSTANCE_PREFIX = "world.sequence.instance.mario_";
/* The card maze march states, in the order the Setos leave:
	   3->9, 6->12, 9->3, 12->6 o'clock. Every corridor lane carries its own
	   instance under this prefix, so one wave is the whole rank instead of a
	   single Seto, and a new lane needs no list here. */
constexpr const char* CARDMIRO_MARCH_INSTANCE_PREFIX = "cardmiro.march.instance.";
/* Every march instance whose id starts with that prefix, in document
	   order. One wave is a rank across all nine corridor lanes. */
// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_CardMiroMarch (반환값을 marchIds에 저장)
vector<string> Collect_CardMiroMarchInstanceIds(const CWorldSequenceDocument& document);

/* Rewind this far before the authored end. One slow frame is well
	   inside it, which is what keeps an instance from ever finishing. */
constexpr f32_t KOUKU_MARIO_LOOP_REWIND_MARGIN_MS = 120.f;
/* The pop-up book. Its unfold clip runs 2370ms; the arena instances start
	   with it and hold their folded pose until each group is due. */
constexpr const char* KOUKU_BOOK_INSTANCE_ID = "world.sequence.instance.book_open";
/* Deploy placement 7: the one book, at the original's own pose and scale.
	   The arena no longer carries a second copy. */
constexpr uint64_t KOUKU_BOOK_PLACEMENT_ID = 7ull;
/* The cutscene set is authored hidden and shown only while the unfold
	   runs; hand-authored arena placements start at the end of the range. */
constexpr uint64_t KOUKU_CUTSCENE_SET_FIRST_ID = 41ull;
constexpr uint64_t KOUKU_CUTSCENE_SET_END_ID = 300ull;
/* The reference holds the finished miniature inside the book for a camera
	   push-in before it cuts to the arena. The book leaves this long after the
	   last arena_rise instance has settled, whatever the sheet timing is. */
constexpr f32_t KOUKU_BOOK_HOLD_AFTER_ARENA_MS = 1500.f;
/* One slow frame of cutscene time; a stall longer than this is a load
	   hitch, not elapsed animation. */
constexpr f32_t KOUKU_CUTSCENE_MAX_STEP_SECONDS = 0.1f;
// MapTool_Helpers.cpp의 MapToolDetail::PrepareAuthoringBackup에서 backup·destination 필드에 값을 기록한다.
// MapTool_Helpers.cpp의 MapToolDetail::RestoreAuthoringBackup에서 destination 값을 읽는다.
struct AUTHORING_FILE_BACKUP
{
	std::filesystem::path destination;
	std::filesystem::path backup;
	bool_t hadOriginal = false;
};

class SCOPED_AUTHORING_SAVE_LOCK final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	SCOPED_AUTHORING_SAVE_LOCK& operator=(const SCOPED_AUTHORING_SAVE_LOCK&) = delete;

	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_Placements
	// INVALID_HANDLE_VALUE 값이 m_Handle와 다른 경우 또는 sequencePath가 비어 있는 경우 false를 반환한다. CreateFileW에 lockPath.c_str(), 0, nullptr를 인자로 전달한다.
	bool_t Acquire(const std::filesystem::path& sequencePath, string& outStatus)
	{
		// 판단 1. m_Handle 갱신에 필요한 m_Handle의 조건을 먼저 확인한다. INVALID_HANDLE_VALUE != m_Handle ||
		// sequencePath.empty()인 경우에는 false를 반환한다.
		if (INVALID_HANDLE_VALUE != m_Handle || sequencePath.empty())
		{
			outStatus = "Linked authoring save lock path is invalid";
			return false;
		}
		std::filesystem::path lockPath = sequencePath;
		lockPath += L".linked-save.lock";
		m_Handle = CreateFileW(
			lockPath.c_str(),
			GENERIC_READ | GENERIC_WRITE | DELETE,
			0,
			nullptr,
			OPEN_ALWAYS,
			FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
			nullptr);
		if (INVALID_HANDLE_VALUE == m_Handle)
		{
			const DWORD error = GetLastError();
			if (ERROR_SHARING_VIOLATION == error || ERROR_LOCK_VIOLATION == error)
			{
				outStatus = "This Area is being loaded or saved by another MapTool process";
			}
			else
			{
				outStatus = "Could not open Area authoring lock " + lockPath.filename().string() + " (Windows error " +
							std::to_string(error) + ")";
			}
			return false;
		}
		return true;
	}

private:
	HANDLE m_Handle = INVALID_HANDLE_VALUE;

public:
	// MapToolDetail::SCOPED_AUTHORING_SAVE_LOCK의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	SCOPED_AUTHORING_SAVE_LOCK() = default;
	// 객체의 수명이 끝날 때 m_Handle에 CloseHandle 적용으로 획득한 자원을 정리한다.
	~SCOPED_AUTHORING_SAVE_LOCK()
	{
		if (INVALID_HANDLE_VALUE != m_Handle)
		{
			CloseHandle(m_Handle);
		}
	}
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	SCOPED_AUTHORING_SAVE_LOCK(const SCOPED_AUTHORING_SAVE_LOCK&) = delete;
};

// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Save_CutsceneAuthoring (destination에 descriptor->cameraShotDocument 전달)
bool_t PrepareAuthoringBackup(
	const std::filesystem::path& destination, AUTHORING_FILE_BACKUP& outBackup, string& outStatus);

// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Save_CutsceneAuthoring
bool_t RestoreAuthoringBackup(const AUTHORING_FILE_BACKUP& backup);

// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Save_CutsceneAuthoring
void DiscardAuthoringBackup(const AUTHORING_FILE_BACKUP& backup);

// 대표 호출 위치 · MapTool_Helpers.cpp의 MapToolDetail::WriteAuthoringTransactionMarker (sequencePath에 sequenceBackup.destination 전달)
std::filesystem::path GetAuthoringTransactionMarker(const std::filesystem::path& sequencePath);

// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_PlacementsAndWorldSequences
bool_t WriteAuthoringTransactionMarker(
	const AUTHORING_FILE_BACKUP& placementBackup, const AUTHORING_FILE_BACKUP& sequenceBackup, string& outStatus);

// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_PlacementsAndWorldSequences
bool_t ClearAuthoringTransactionMarker(const std::filesystem::path& sequencePath);

// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (placementPath에 descriptor.sourcePlacements 전달)
bool_t RecoverAuthoringTransactionUnderLock(
	const std::filesystem::path& placementPath, const std::filesystem::path& sequencePath, string& outStatus);

// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_Placements
bool_t AreExactlySamePlacementRecords(
	const vector<MAP_PLACEMENT_RECORD>& expected, const vector<MAP_PLACEMENT_RECORD>& actual);

/* How long one frame may spend admitting map model prototypes while an
	   Area switch is in flight. Bern is 1003 prototypes over 1.8 GB, so the
	   editor spreads that work instead of stalling inside a single frame. */
constexpr std::chrono::milliseconds EDITOR_AREA_ADMISSION_FRAME_BUDGET{8};

// 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch (leftGroundY에 candidate.y 전달)
bool_t NpcBatchBodiesOverlapVertically(const f32_t leftGroundY, const f32_t rightGroundY);

// 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch (groundY에 candidate.y 전달)
bool_t NpcBatchBodyOverlapsCollisionHeight(const f32_t groundY, const WORLD_GAMEPLAY_PLACEMENT& collisionBox);

// 대표 호출 위치 · MapTool_Helpers.cpp의 MapToolDetail::TryBuildGameplaySpawnFrame (value에 placement.position 전달)
bool_t IsFinite(const float3_t& value);

// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Apply_AnimatedPropTransform
bool_t IsFiniteQuaternion(const float4_t& value);

/* Animated Prop authoring edits a whole placement pose in degrees and
	   stores the normalized quaternion the Deploy placement row owns. The
	   World Sequence panel keeps its own equivalent for keyframe offsets. */
// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
float3_t DeployQuaternionToEulerDegrees(const float4_t& value);

// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
float4_t DeployEulerDegreesToQuaternion(const float3_t& value);

// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_AnimatedPropsAuthoring
void ShowAuthoringHelp(const char_t* text);

// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_AnimatedPropsAuthoring (assetId에 asset.id 전달)
bool_t MatchesAnimatedPropFilter(const string& label, const string& assetId, const char_t* filter);

// 대표 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
string Editor_AreaShortName(const string& areaId);

// 대표 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
string Editor_NpcArchetypeToken(const string& archetypeId);

// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Try_PlaceWorldGameplay (value에 placement.placementId 전달)
uint32_t Editor_StableSeed(const string& value);

bool_t TryBuildCentralEditorFrame(const vector<float3_t>& positions, float3_t& outCenter, f32_t& outRadius);

/* Frames every enabled player spawn the Area declares. It used to take a
	preferred placement id, but no authored document has ever carried the two
	ids the caller asked for, so that lookup always fell through to whichever
	spawn happened to come first and the named branches were dead weight. The
	spawn set is the stable authoring focus: it is what the Area declares as
	the playable entry, and it cannot be dragged away by backdrop meshes. */
// 호출 위치 · MapTool_Area.cpp의 CMapTool::Focus_ActiveEditorAreaCamera
bool_t TryBuildGameplaySpawnFrame(const CWorldGameplayDocument& document, float3_t& outCenter, f32_t& outRadius);

// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Set_EnvironmentPhase
bool_t IsBernLandscapePlacement(const CMapAssetCatalog& catalog, const MAP_PLACEMENT_RECORD& record);

// 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Collect_NavigationBakePlacements
// CMapAssetManager::Is_BatchEligible에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t IsBatchEligible(const MAP_ASSET_ENTRY& asset);

// 대표 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Collect_NavigationBakePlacements (model에 model->second 전달)
// CMapAssetManager::Build_StaticInstance에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
HRESULT BuildStaticInstance(
	const MAP_ASSET_ENTRY& asset,
	const shared_ptr<CModel>& model,
	const MAP_PLACEMENT_RECORD& record,
	FMapStaticInstance& outInstance);

// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimpleWallList (text에 entry.placement.assetId 전달)
bool_t MatchesFilter(const string& text, const char* pFilter);

// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Apply_SimpleDestructionAuthoring
uint64_t HashStableAuthoringId(const string& value);

// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Apply_SimpleDestructionAuthoring (반환값을 groupHash에 저장)
string ToStableHex(const uint64_t value);

// 호출 위치 · MapTool_Helpers.cpp의 MapToolDetail::HasSameNavigationGridIdentity (left에 left.cellSize 전달)
bool_t IsSameNavigationFloat(f32_t left, f32_t right);

bool_t HasSameNavigationGridIdentity(const NAVGRID_AUTHORING_DESC& left, const NAVGRID_AUTHORING_DESC& right);

// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
bool_t HasSameNavigationPath(const std::filesystem::path& left, const std::filesystem::path& right);

/* Distinct from the product level and the cinematic owners so an editor
	   preview never collides with a shipped override. */
constexpr uint64_t CAMERA_SHOT_PREVIEW_OWNER_ID = 0x4D54434D53485450ull;
constexpr string_view MARIO_SEQUENCE_ROOT = "world.sequence.instance.mario_";

// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Load_CameraShots (path에 descriptor.cameraShotDocument 전달)
bool_t ReadTextFile(const std::filesystem::path& path, string& outText);

// 호출 위치 · MapTool_Area.cpp의 CMapTool::Load_EditorAreaRegistry
bool_t ReadRequiredString(const Client::DATA_JSON_VALUE& object, const char_t* pName, string& outValue);

/* is_regular_file reports a missing file through the error_code, so a
	   bare "if (error)" cannot separate an absent optional document from a
	   real inspection failure. Only the latter may abort a load. */
// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
bool_t IsFileInspectionFailure(const std::error_code& error);

// 호출 위치 · MapTool_Area.cpp의 CMapTool::Load_EditorAreaRegistry
std::filesystem::path ResolveDataCatalogPath(const string& value);

// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationTimeline (state에 snapshot.eState 전달)
const char_t* SimulationPlaybackStateLabel(const DESTRUCTION_SIMULATION_PLAYBACK_STATE state);

// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail (state에 selectedFragment->eState 전달)
const char_t* SimulationElementStateLabel(const DESTRUCTION_SIMULATION_ELEMENT_STATE state);

/* Two co-located Deploy walls that share every authored simulation value are
	   one wall to the author. They stay two document elements because an element
	   owns exactly one source placement, but the outliner, the authoring panel and
	   the Solo scope treat them as a single emitter. Profiles whose emitters were
	   tuned apart (the 3705102 wall ring) stay split, so a linked Apply can never
	   overwrite a direction the author set per wall. */
// 호출 위치 · MapTool_Helpers.cpp의 MapToolDetail::AreEmittersAuthoredAsOneWall
bool_t HasSharedEmitterAuthoring(
	const Client::DESTRUCTION_SIMULATION_ELEMENT& left, const Client::DESTRUCTION_SIMULATION_ELEMENT& right);

// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail (반환값을 linkedEmitters에 저장)
bool_t AreEmittersAuthoredAsOneWall(const Client::DESTRUCTION_SIMULATION_PROFILE& profile);

// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationTimeline (scope에 snapshot.eScope 전달)
const char_t* SimulationScopeLabel(const DESTRUCTION_SIMULATION_SCOPE scope);

// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail
bool_t NormalizeSimulationDirection(float3_t& direction);

NS_END
using namespace MapToolDetail;
