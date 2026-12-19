#pragma once

#include "Client_Defines.h"
#include "MapDataFormat.h"
#include "MapAssetManager.h"
#include "DeployPropRuntime.h"
#include "WorldSequenceDocument.h"

NS_BEGIN(Engine)
class CModel;
NS_END

NS_BEGIN(Client)

class CMapAssetCatalog;

class CWorldSequenceToolPanel final
{
private:
	// WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Apply_Preview에서 baseline·placementId 값을 읽는다.
	struct PREVIEW_TARGET
	{
		uint64_t placementId = 0;
		MAP_PLACEMENT_RECORD baseline;
		bool_t runtimeVisible = true;
	};

	// WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Apply_Preview에서 runtimePlacementId 값을 읽는다.
	struct PREVIEW_DEPLOY_TARGET
	{
		uint64_t runtimePlacementId = 0;
	};

public:
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (placementPath에 descriptor.sourcePlacements 전달)
	bool_t Load_Area(
		const std::filesystem::path& path,
		const std::filesystem::path& placementPath,
		const string& areaId,
		const CMapAssetCatalog& catalog,
		const vector<MAP_PLACEMENT_RECORD>& placements,
		const CDeployPropRuntime& deployRuntime,
		string& outStatus);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	bool_t Save(
		const CMapAssetCatalog& catalog,
		const vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		const CDeployPropRuntime& deployRuntime,
		string& outStatus);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	// m_Document.Validate에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Validate(
		const CMapAssetCatalog& catalog,
		const vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		const CDeployPropRuntime& deployRuntime,
		string& outStatus) const;
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_Placements
	bool_t Matches_LinkedSourceBaseline(string& outStatus) const;
	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_PlacementsAndWorldSequences
	void Adopt_VerifiedLinkedSourceBaseline(CWorldSequenceToolPanel& verified) noexcept;

	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_PlacementsAndWorldSequences
	// m_Document.Is_Equivalent에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Has_SameDocument(const CWorldSequenceToolPanel& other) const
	{
		return m_Document.Is_Equivalent(other.m_Document);
	}

	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Update(
		f32_t timeDelta,
		bool_t isPanelActive,
		uint32_t authoringLevelIndex,
		const CMapAssetCatalog& catalog,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		CDeployPropRuntime& deployRuntime);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldSequencePanel
	void Render(
		bool_t isMapAuthoringLevel,
		uint32_t authoringLevelIndex,
		const CMapAssetCatalog& catalog,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		uint64_t& selectedPlacementId,
		CDeployPropRuntime& deployRuntime);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::SetOpen
	void Stop_AndRestore(
		uint32_t authoringLevelIndex,
		const CMapAssetCatalog& catalog,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		CDeployPropRuntime& deployRuntime);
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Handle_LevelTransition
	void Reset();

	/* Stable instance IDs an authored trigger may start, in document order. */
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
	vector<string> Get_InstanceIds() const;

	// 소유 객체의 m_Document에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Debug_SequenceViewer(MapTool.cpp)
	const CWorldSequenceDocument& Get_Document() const
	{
		return m_Document;
	}

	/* The Map Tool cutscene editor edits this same draft, so an Area has one
	   World document and one dirty flag no matter which panel changed it. */
	// 소유 객체의 m_Document에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 직접 호출 · CMapTool::Render_CutsceneActorSection(MapTool_CameraShots.cpp)
	CWorldSequenceDocument& Get_MutableDocument() noexcept;

	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CutsceneActorSection
	// 외부 편집기에서 시퀀스 문서를 수정한 사실을 패널의 미저장 상태에 반영한다.
	void Mark_ExternalEdit();

	// 소유 객체의 m_Path에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const std::filesystem::path& Get_Path() const noexcept
	{
		return m_Path;
	}

	/* Sequence-only save for a caller that owns a paired transaction. The file
	   must still hold the bytes loaded or last saved here, and the baseline
	   follows the bytes this call wrote. */
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Save_CutsceneAuthoring
	bool_t Matches_SequenceBaseline(string& outStatus) const;
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Save_CutsceneAuthoring
	bool_t Save_SequenceChecked(
		const CMapAssetCatalog& catalog,
		const vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		const CDeployPropRuntime& deployRuntime,
		string& outStatus);

	/* A paired save that restored the file bytes hands the old baseline and
	   dirty state back, so the draft is not reported as saved. */
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Save_CutsceneAuthoring
	// m_bSequenceBaselineExists 값을 인자 outExists에 기록한다.
	void Get_SequenceBaseline(bool_t& outExists, string& outBytes) const;

	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Save_CutsceneAuthoring
	// bytes의 내용을 m_SequenceBaselineBytes로 이동해 보관한다.
	void Restore_SequenceBaseline(bool_t exists, string bytes, bool_t dirty);

	// 호출 위치 · MapTool.cpp의 CMapTool::Debug_SequenceViewer
	// id 값을 m_SelectedInstanceId에 기록한다. 입력 id를 m_Document.Find_Instance에 전달한다.
	bool_t Select_Instance(const string& id);

	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	// 현재 m_bDirty 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Dirty() const noexcept
	{
		return m_bDirty;
	}

	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_Placements
	// 월드 시퀀스 문서의 Area ID가 비어 있지 않아야 도구 패널을 준비된 상태로 간주한다.
	bool_t Is_Ready() const noexcept
	{
		return !m_Document.Get_AreaId().empty();
	}

	// 대표 호출 위치 · MapTool.cpp의 CMapTool::SetOpen
	// 현재 m_bPreviewActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_PreviewActive() const noexcept
	{
		return m_bPreviewActive;
	}

	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Render_ModeBar(MapTool.cpp)
	const string& Get_Status() const noexcept
	{
		return m_Status;
	}

	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldSequencePanel
	// 전체 저장의 성공 여부에 맞는 접두어를 붙이고 세부 결과와 함께 시퀀스 패널의 상태 문구를 갱신한다.
	void Report_SaveAllResult(bool_t succeeded, const string& status);

	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldSequencePanel
	// 전체 새로 읽기의 성공 여부에 맞는 접두어를 붙이고 세부 결과와 함께 시퀀스 패널의 상태 문구를 갱신한다.
	void Report_ReloadAllResult(bool_t succeeded, const string& status);

	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_PlacementsAndWorldSequences
	// true 값을 m_bDirty에 기록한다.
	void Restore_DirtyAfterFailedTransaction() noexcept;

	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldSequencePanel
	// false 값을 m_bSaveAllRequested에 기록한다.
	bool_t Consume_SaveAllRequest() noexcept;

	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldSequencePanel
	// false 값을 m_bReloadAllRequested에 기록한다.
	bool_t Consume_ReloadAllRequest() noexcept;

private:
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Load_Area
	static WORLD_SEQUENCE_PLACEMENT_MAP Collect_Placements(
		const CMapAssetCatalog& catalog, const vector<MAP_PLACEMENT_RECORD>& placements);
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Save
	static WORLD_SEQUENCE_PLACEMENT_MAP Collect_Placements(
		const CMapAssetCatalog& catalog, const vector<MAP_RUNTIME_PLACED_ENTRY>& placements);
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Save
	static WORLD_SEQUENCE_DEPLOY_MAP Collect_DeployPlacements(const CDeployPropRuntime& deployRuntime);
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Begin_Preview
	static bool_t Try_ParseTargetId(const WORLD_SEQUENCE_BINDING& binding, uint64_t& outTargetId);
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Begin_Preview (반환값을 entry에 저장)
	static MAP_RUNTIME_PLACED_ENTRY* Find_Placement(vector<MAP_RUNTIME_PLACED_ENTRY>& placements, uint64_t placementId);
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Apply_Preview (반환값을 track에 저장)
	static const WORLD_SEQUENCE_TRACK* Find_Track(const WORLD_SEQUENCE_TEMPLATE& sequence, const string& slotId);
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Apply_Preview (반환값을 key에 저장)
	static WORLD_SEQUENCE_TRANSFORM_KEY Sample_Track(
		const WORLD_SEQUENCE_TEMPLATE& sequence, const WORLD_SEQUENCE_TRACK& track, f32_t timeMs);

	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_Playback
	void Release_PreviewTargets(CDeployPropRuntime& deployRuntime);

	bool_t Begin_Preview(
		uint32_t authoringLevelIndex,
		const CMapAssetCatalog& catalog,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		CDeployPropRuntime& deployRuntime);
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Update
	bool_t Apply_Preview(
		uint32_t authoringLevelIndex,
		const CMapAssetCatalog& catalog,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		CDeployPropRuntime& deployRuntime);
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Apply_Preview
	bool_t Apply_RuntimeRecord(
		uint32_t authoringLevelIndex,
		const CMapAssetCatalog& catalog,
		MAP_RUNTIME_PLACED_ENTRY& entry,
		const MAP_PLACEMENT_RECORD& record);

	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_DocumentToolbar
	void Create_Template();
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_DocumentToolbar
	void Create_AnimationTemplate(CDeployPropRuntime& deployRuntime);
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_TemplateEditor
	void Duplicate_SelectedTemplate();
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_TemplateEditor
	void Delete_SelectedTemplate();
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_TemplateEditor
	void Apply_SelectedTemplate(
		const CMapAssetCatalog& catalog, const vector<MAP_RUNTIME_PLACED_ENTRY>& placements, uint64_t placementId);
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_TemplateEditor
	void Apply_SelectedAnimationTemplate(CDeployPropRuntime& deployRuntime);
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_TemplateEditor
	void Delete_SelectedInstance();
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Create_Template
	void Mark_Dirty();
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Create_Template
	string Allocate_TemplateId() const;
	// 대표 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Apply_SelectedTemplate (templateId에 selected->sequenceId 전달)
	string Allocate_InstanceId(const string& templateId) const;

	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render
	void Render_DocumentToolbar(
		uint32_t authoringLevelIndex,
		const CMapAssetCatalog& catalog,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		CDeployPropRuntime& deployRuntime);
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render
	void Render_TemplateList();
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render
	void Render_InstanceList();
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render
	void Render_ObjectBrowser(
		const CMapAssetCatalog& catalog,
		const vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		uint64_t& selectedPlacementId);
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render
	void Render_DeployBrowser(CDeployPropRuntime& deployRuntime);
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render
	void Render_TemplateEditor(
		uint32_t authoringLevelIndex,
		const CMapAssetCatalog& catalog,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		uint64_t selectedPlacementId,
		CDeployPropRuntime& deployRuntime);
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_TemplateEditor
	void Render_KeyEditor(WORLD_SEQUENCE_TEMPLATE& sequence);
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_TemplateEditor
	void Render_AnimationEditor(WORLD_SEQUENCE_TEMPLATE& sequence, CDeployPropRuntime& deployRuntime);
	// 호출 위치 · WorldSequenceToolPanel.cpp의 CWorldSequenceToolPanel::Render_TemplateEditor
	void Render_Playback(
		uint32_t authoringLevelIndex,
		const CMapAssetCatalog& catalog,
		vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
		CDeployPropRuntime& deployRuntime);

private:
	CWorldSequenceDocument m_Document;
	std::filesystem::path m_Path;
	std::filesystem::path m_PlacementPath;
	string m_PlacementBaselineBytes;
	string m_SequenceBaselineBytes;
	bool_t m_bSequenceBaselineExists = false;
	bool_t m_bDirty = false;
	bool_t m_bSaveAllRequested = false;
	bool_t m_bReloadAllRequested = false;
	string m_Status = "Select an Area to edit world sequences";
	string m_SelectedTemplateId;
	string m_SelectedInstanceId;
	size_t m_iSelectedTrack = 0;
	size_t m_iSelectedAnimationTrack = 0;
	size_t m_iSelectedKey = 0;
	char_t m_TemplateFilter[128]{};
	char_t m_InstanceFilter[128]{};
	char_t m_ObjectFilter[128]{};
	string m_CachedObjectFilter;
	size_t m_iCachedObjectPlacementCount = SIZE_MAX;
	uint64_t m_iCachedObjectFingerprint = 0;
	vector<size_t> m_FilteredObjectIndices;
	string m_RotationEditorKey;
	float3_t m_RotationEditorDegrees = {};
	uint64_t m_iSelectedDeployPlacementId = 0;

	bool_t m_bPreviewActive = false;
	bool_t m_bPlaying = false;
	bool_t m_bPreviewNeedsRefresh = false;
	bool_t m_bLoop = true;
	f32_t m_fPreviewTimeMs = 0.f;
	vector<PREVIEW_TARGET> m_PreviewTargets;
	vector<PREVIEW_DEPLOY_TARGET> m_PreviewDeployTargets;
	unordered_map<string, shared_ptr<Engine::CModel>> m_PreviewModels;
};

NS_END
