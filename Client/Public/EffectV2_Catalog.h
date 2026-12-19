#pragma once

#include "Client_Defines.h"
#include "EffectV2_Document.h"

NS_BEGIN(Client)

/* Cheap authoring tree row. A nonempty status belongs only to this file;
   loading the selected closure is the separate strict admission boundary. */
// EffectV2_Catalog.cpp의 CEffectV2Catalog::Read_Inventory에서 지역 선언에 쓰는 형식이다.
struct EFFECT_V2_RESOURCE_SUMMARY final
{
	EFFECT_V2_RESOURCE_KIND eKind = EFFECT_V2_RESOURCE_KIND::LEAF;
	string strResourceId;
	string strDisplayName;
	string strCategory;
	uint32_t iDurationMs = 3000u;
	string strStatus;
};

/* Raw resource identity captured by the explicit catalog Reload boundary.
   A Composition draft may later reference any admitted leaf/group, so the
   snapshot retains the whole valid catalog and filters the exact candidate
   closure only when Save is prepared. */
// EffectV2_Catalog.cpp의 Stage_Groups에서 지역 선언에 쓰는 형식이다.
struct EFFECT_V2_RESOURCE_READ_ROW final
{
	EFFECT_V2_RESOURCE_KIND eKind = EFFECT_V2_RESOURCE_KIND::LEAF;
	string strResourceId;
	string strRepositoryPath;
	string strSha256;
};

/* Immutable authoring view used by tools after an explicit catalog reload.
   Consumers retain the shared snapshot for the whole UI operation; no query
   below touches the filesystem or the runtime's lazy playback caches. */
class EFFECT_V2_CATALOG_SNAPSHOT final
{
public:
	// 대표 호출 위치 · EffectV2_Catalog.cpp의 CEffectV2Catalog::Reload_BossValtan
	uint64_t Get_Revision() const noexcept;
	// 대표 호출 위치 · EffectV2_Runtime.cpp의 CEffectV2Runtime::Play_Group
	bool_t Is_Ready() const noexcept;
	const vector<EFFECT_V2_DOCUMENT>& Get_Documents() const noexcept;
	const vector<EFFECT_V2_GROUP>& Get_Groups() const noexcept;
	const vector<EFFECT_V2_BINDING>& Get_BossValtanBindings() const noexcept;
	const vector<string>& Get_Diagnostics() const noexcept;
	bool_t Has_IsolatedItems() const noexcept;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Delete_SelectedStage
	bool_t Can_MutateBossValtanBindings() const noexcept;
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Stage_Row (strEffectId에 row.key.strStableId 전달)
	const EFFECT_V2_DOCUMENT* Find_Document(string_view strEffectId) const noexcept;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Group_ChildEndMs (strGroupId에 Child.strResourceId 전달)
	const EFFECT_V2_GROUP* Find_Group(string_view strGroupId) const noexcept;

private:
	friend class CEffectV2Catalog;

	uint64_t m_iRevision = 0u;
	vector<EFFECT_V2_DOCUMENT> m_Documents;
	vector<EFFECT_V2_GROUP> m_Groups;
	vector<EFFECT_V2_BINDING> m_BossValtanBindings;
	vector<EFFECT_V2_RESOURCE_READ_ROW> m_ResourceReadRows;
	vector<string> m_Diagnostics;
	/* The canonical v2 bindings owner is admitted as one strict document.
	   False is retained as a compatibility guard for snapshots created before
	   that admission completes; a partially parsed bindings source is never
	   committed. */
	bool_t m_bBossValtanBindingsComplete = true;
};

/* Stable authoring identity for one Server-stage Effect V2 binding. Existing
   rows are addressed only by formatVersion 2 bindingId. The remaining fields
   carry the typed scope/resource request used when appending a new row. */
// EffectV2_Catalog.cpp의 CEffectV2Catalog::Stage_MoveBossValtanBinding에서 지역 선언에 쓰고, Matches_StageBindingKey에서 매개변수로 받는다.
struct EFFECT_V2_STAGE_BINDING_KEY final
{
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Delete_SelectedStage
	static EFFECT_V2_STAGE_BINDING_KEY From_Binding(const EFFECT_V2_BINDING& Binding);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Delete_SelectedTimelineBox (반환값을 Key에 저장)
	// From_Binding에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static EFFECT_V2_STAGE_BINDING_KEY From_StageBinding(const EFFECT_V2_BINDING& Binding);

	string strBindingId;
	string strResourceId;
	bool_t bGroup = false;
	string strPatternId;
	string strStageId;
	string strActionId;
	uint32_t iStartMs = 0u;
};

/* Main-thread authoring catalog. Reload_BossValtan is the explicit full-read
   boundary; typed binding mutations are the only write boundary. Each source
   item remains strict. Malformed leaf/group files may be isolated, but the
   canonical BOSS_VALTAN binding document is admitted only as one complete
   formatVersion 2 owner. Any binding read/parse/cross-reference failure
   preserves the previous snapshot revision. */
class CEffectV2Catalog final
{
private:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CEffectV2Catalog& operator=(const CEffectV2Catalog&) = delete;
	CEffectV2Catalog();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CEffectV2Catalog(const CEffectV2Catalog&) = delete;

public:
	static CEffectV2Catalog& Get();

	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Reload
	// Rows의 값을 출력 참조 OutRows로 옮긴다.
	bool_t Read_Inventory(vector<EFFECT_V2_RESOURCE_SUMMARY>& OutRows, string& strOutError) const;
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Stage_Row (strResourceId에 row.key.strStableId 전달)
	bool_t Load_ResourceSnapshot(
		EFFECT_V2_RESOURCE_KIND eKind,
		const string& strResourceId,
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>& pOutSnapshot,
		string& strOutError) const;
	/* Unsaved documents use the same runtime snapshot as saved resources.
	   Failure does not touch the caller's last good snapshot or global bindings. */
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Play
	bool_t Create_ResourceSnapshot(
		const vector<EFFECT_V2_DOCUMENT>& Documents,
		const vector<EFFECT_V2_GROUP>& Groups,
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>& pOutSnapshot,
		string& strOutError) const;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Play_GroupPreview
	bool_t Reload_BossValtan(string& strOutError);
	// 대표 호출 위치 · EffectV2_Catalog.cpp의 CEffectV2Catalog::Reload_BossValtan
	bool_t Reload_BossValtanRuntime(string& strOutError);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_PrepareCompletePlayResources (반환값을 snapshot에 저장)
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> Get_RuntimeSnapshot() const;
	/* Explicit Workbench navigation boundary.  Unlike ordinary Reload, this
	   typed command may replace an unsaved BOSS_VALTAN binding draft after the
	   user chooses Discard; staging failure preserves the previous snapshot. */
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Discard_CompositionDraftsAndReload
	bool_t Discard_BossValtanBindingDraftAndReload(string& strOutError);
	/* Action Composition stages V2 bindings in the immutable catalog snapshot
	   so the Sequencer and local preview see the draft immediately, but the
	   typed owner is not written until the Workbench's single Save transaction
	   commits Pattern, Sound and V2 together. There is deliberately no public
	   immediate-write API for the BOSS_VALTAN owner. */
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_AppendedEffect
	bool_t Stage_AppendBossValtanStageBinding(
		const string& strResourceId,
		bool_t bGroup,
		const string& strPatternId,
		const string& strStageId,
		const string& strActionId,
		uint32_t iStartMs,
		string& strOutError);
	// Value snapshots are validated as one candidate. IDs are allocated only in
	// that candidate; a rejected later row leaves the entire draft unchanged.
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedPresentationBoxes (Sources에 draft.v2Bindings 전달)
	// created의 값을 출력 참조 OutBindingIds로 옮긴다.
	bool_t Stage_AppendBossValtanBindings(
		const vector<EFFECT_V2_BINDING>& Sources, vector<string>& OutBindingIds, string& strOutError);
	// In-memory owner transaction; callbacks may invoke the existing staged mutations.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Restore_EditHistory 내부 람다
	bool_t Restore_BossValtanBindingHistory(const vector<EFFECT_V2_BINDING>& bindings, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Delete_SelectedStages (반환값을 applied에 저장)
	bool_t Apply_BossValtanBindingDraftTransaction(const function<bool_t(string&)>& Mutation, string& strOutError);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Delete_SelectedStage 내부 람다
	bool_t Stage_RemoveBossValtanBindings(const vector<EFFECT_V2_STAGE_BINDING_KEY>& Keys, string& strOutError);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_TimelineGroupEdit
	// Mutate_BossValtanStageBinding에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Stage_RemoveBossValtanStageBinding(const EFFECT_V2_STAGE_BINDING_KEY& Key, string& strOutError);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Duplicate_SelectedTimelineBox
	// Mutate_BossValtanStageBinding에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Stage_DuplicateBossValtanStageBinding(
		const EFFECT_V2_STAGE_BINDING_KEY& SourceKey, uint32_t iDuplicateStartMs, string& strOutError);
	// Mutate_BossValtanStageBinding에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Stage_UpdateBossValtanStageBindingStart(
		const EFFECT_V2_STAGE_BINDING_KEY& SourceKey, uint32_t iNewStartMs, string& strOutError);
	/* Replace the editable typed payload of one binding. Identity, owning
	   Pattern/Stage/action and resource stay fixed; the usual snapshot/CAS
	   transaction rejects invalid payloads without changing the current draft. */
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool_t Stage_UpdateBossValtanBinding(const EFFECT_V2_BINDING& Candidate, string& strOutError);
	/* Move one exact binding within its Pattern. Resource, clock policy, anchor,
	   transform and stop policy are copied from the current row, never replaced. */
	// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionMove (strTargetStageId에 Candidate.strStageId 전달)
	bool_t Stage_MoveBossValtanBinding(
		const EFFECT_V2_STAGE_BINDING_KEY& SourceKey,
		const string& strTargetStageId,
		const string& strTargetActionId,
		const string& strTargetClipOccurrenceId,
		uint32_t iTargetStartMs,
		string& strOutError);
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	bool_t Prepare_BossValtanBindingDraftSave(
		string& strOutBaselineBytes,
		string& strOutCandidateBytes,
		string& strOutResourceReadSetBytes,
		uint64_t& iOutDraftRevision,
		bool_t& bOutDirty,
		string& strOutError) const;
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Accept_PendingSaveOwners (iExpectedDraftRevision에 m_Publish.effectV2.generation 전달)
	bool_t Accept_BossValtanBindingDraftSave(
		uint64_t iExpectedDraftRevision, const string& strExpectedCandidateBytes, string& strOutError);
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload (반환값을 bSaveEffectV2에 저장)
	bool_t Has_BossValtanBindingDraft() const;
	// 대표 호출 위치 · EffectV2_Catalog.cpp의 CEffectV2Catalog::Get_Revision (반환값을 pSnapshot에 저장)
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> Get_Snapshot() const;
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	uint64_t Get_Revision() const;

private:

	enum class BOSS_VALTAN_BINDING_MUTATION : uint8_t
	{
		APPEND_BINDING,
		REMOVE_BINDING,
		DUPLICATE_BINDING,
		UPDATE_BINDING_START
	};

	// 대표 호출 위치 · EffectV2_Catalog.cpp의 CEffectV2Catalog::Stage_MoveBossValtanBinding
	bool_t Commit_BossValtanBindingsLocked(
		vector<EFFECT_V2_BINDING> CandidateBindings, const char* pOperation, string& strOutError);
	// 대표 호출 위치 · EffectV2_Catalog.cpp의 CEffectV2Catalog::Stage_RemoveBossValtanStageBinding (iTargetStartMs에 Key.iStartMs 전달)
	bool_t Mutate_BossValtanStageBinding(
		const EFFECT_V2_STAGE_BINDING_KEY& SourceKey,
		uint32_t iTargetStartMs,
		BOSS_VALTAN_BINDING_MUTATION eMutation,
		string& strOutError);

private:
	mutable recursive_mutex m_SnapshotMutex;
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> m_pSnapshot;
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> m_pRuntimeSnapshot;
	string m_strBossValtanBindingDraftBaselineBytes;
	bool_t m_bBossValtanBindingDraftDirty = false;

};

NS_END
