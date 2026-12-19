#pragma once

#include "BossTimelineSelection.h"
#include "KoukuBossProductIndex.h"

// 쿠크 보스 도구의 게시 패턴 목록·Pattern Flow 편집 상태와 서버 재생 준비·요청 계약을 선언한다.

#include "Client_Defines.h"
#include "KoukuSaydonCompositionDocument.h"
#include "GameplayDataRevision.h"

NS_BEGIN(Client)
struct KOUKU_SAYDON_PATTERN_FLOW_ENTRY;
struct KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT;
struct KOUKU_DRAFT_PLAY_REQUEST;
struct KOUKU_SAYDON_DRAFT_PRODUCT;
/* 쿠크 서버 재생과 순서가 있는 Pattern Flow 편집을 담당한다. 패턴·번들
	   정의는 Composition에 남고 흐름은 해당 고정 ID만 참조한다. */
class CKoukuSaydonBossTool final
{
public:
	using PRODUCT_STAGE = KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_STAGE;
	using PRODUCT_PATTERN = KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_PATTERN;
	using PRODUCT_FOLDER = KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_FOLDER;
	using PRODUCT_BUNDLE_MEMBER = KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE_MEMBER;
	using PRODUCT_BUNDLE = KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE;
public:
	// CKoukuSaydonBossTool의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CActionWorkbenchSessions::Ensure_KoukuBoss(ActionWorkbenchSessions.cpp)에서 이 형식의 소유 객체를 생성한다.
	CKoukuSaydonBossTool() = default;

	// 소유 객체의 m_ProductFolders에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<PRODUCT_FOLDER>& Get_ProductFolders() const
	{
		return m_ProductFolders;
	}
	// 소유 객체의 m_ProductBundles에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuCompletePlayPanel::Render(KoukuCompletePlayPanel.cpp)
	const vector<PRODUCT_BUNDLE>& Get_ProductBundles() const
	{
		return m_ProductBundles;
	}
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_ServerPlayRequests
	bool Play_Draft(KOUKU_DRAFT_PLAY_REQUEST request, string& status);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_ServerPlayRequests
	bool Play_BundleById(string_view bundleId, uint32_t expectedSourceRevision, string& status);
	// F1 목록에서 클릭한 시점의 최신 게시 revision을 확인한다.
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Play_SavedPatternById(string_view patternId, string& status);
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Play_SavedBundleById(string_view bundleId, string& status);

	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_KoukuBoss
	// 대기 중인 타임라인 요청을 반환하는 동시에 내부 optional을 비워 한 번만 열도록 한다.
	optional<BOSS_TIMELINE_SELECTION> Consume_TimelineOpenRequest()
	{
		return std::exchange(m_TimelineRequest, nullopt);
	}
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_KoukuBoss
	// 타임라인 열기 작업의 처리 결과를 보스 도구의 표시 상태에 반영한다.
	void Set_TimelineOpenStatus(string status)
	{
		m_strStatus = std::move(status);
	}
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render
	void Open();
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Update_Preparation
	void Update();
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render (반환값을 preparing에 저장)
	// m_PlayPreparation.has_value에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Is_PlayPreparationPending() const noexcept
	{
		return m_PlayPreparation.has_value();
	}
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Cancel_PlayPreparation(string& status);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_KoukuBoss
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Open() const noexcept
	{
		return m_bOpen;
	}
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_KoukuBoss
	void Render();
	// F1 공용 트리의 선택 종류는 0 없음, 1 폴더, 2 번들, 3 패턴, 4 빙고 Flow Parent다.
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_PatternTree (uiId에 member.strMemberId 전달)
	void Render_PatternTreeEntry(
		const PRODUCT_PATTERN& pattern,
		const string& uiId,
		const KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT& test,
		int& selectionKind,
		string& selectedId) const;
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Render_PatternTree(string_view gateId, int& selectionKind, string& selectedId) const;
	bool Reload(string& outStatus);
	// 대표 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Execute (patternId에 row.id 전달)
	bool Play_PatternById(string_view patternId, uint32_t expectedSourceRevision, string& outStatus);
	/* Start Full Pattern은 게시된 Play All 순서를 서버에서 실행한다. */
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_Play
	bool Play_All(string& outStatus);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_All
	bool Play_CompositionAll(string_view gateId, string& status);
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Prepare_Gate
	bool Validate_PatternFlow(string_view gateId, string& status);
	// MainApp이 현재 Flow 사본과 게시된 패턴 revision을 받아 기존 raid 준비를 소유한다.
	// 콜백은 main thread에서만 호출하며 도구보다 오래 사는 MainApp을 차용한다.
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Configure_BossPlayback
	void Set_PatternFlowPreviewAdmission(
		function<bool(const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW&, uint32_t, string&)> callback)
	{
		m_PatternFlowPreviewAdmission = std::move(callback);
	}
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_BattlePatterns
	bool Play_DraftPatternFlow(string_view gateId, string& status);
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Configure_BossPlayback
	// Complete Play 실행 가능 여부를 확인할 외부 승인 콜백을 보관한다.
	void Set_CompletePlayAdmission(function<bool(string_view, string&)> callback)
	{
		m_CompletePlayAdmission = std::move(callback);
	}
	// MainApp이 소유한 전체 레이드 준비·실행 수명을 조회하고 같은 취소 경계로 중지한다.
	// UI는 별도 raid 명령이나 socket을 만들지 않으며 callback은 MainApp보다 먼저 폐기된다.
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Configure_BossPlayback
	void Set_CompletePlayControl(function<void()> stop, function<bool()> active, function<string()> status = {})
	{
		m_CompletePlayStop = std::move(stop);
		m_CompletePlayActive = std::move(active);
		m_CompletePlayStatus = std::move(status);
	}
	// Complete Play는 진입 승인 때의 revision을 고정한다. 일반 F1 재생은 현재 저장 revision을 사용한다.
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Play_PatternFlow(string_view gateId, string& status, uint32_t expectedSourceRevision = 0u);
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW* Get_SavedFlow(string_view gateId) const;
	// 저장된 HP 그룹 제목은 목록 전개만 지원한다. 빙고는 전체 흐름을 재생 가능한 Parent로도 제공한다.
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Render_SavedPatternFlow(string_view gateId, int& selectionKind, string& selectedId) const;
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	bool Request_PublishSavedPatterns(string& status);
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_KoukuPublish
	// 편집기에서 제출한 게시 요청을 한 번 꺼내 처리 쪽에 넘긴다.
	bool Consume_PublishRequest()
	{
		const bool requested = m_bPublishRequested;
		m_bPublishRequested = false;
		return requested;
	}
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_KoukuPublish
	// 보스 도구를 사용하는 쪽에서 표시할 상태 설명을 갱신한다.
	void Set_Status(string status)
	{
		m_strStatus = std::move(status);
	}
	/* F1 허브의 쿠크세이튼 Complete Play 목록에 읽기 전용
		데이터를 제공한다. 재로드·선택·서버 재생은 이 도구가 단독 소유한다. */
	bool Has_SavedComposition() const noexcept
	{
		return m_bHasSavedComposition;
	}
	// 소유 객체의 m_ProductPatterns에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuCompletePlayPanel::Render(KoukuCompletePlayPanel.cpp)
	const vector<PRODUCT_PATTERN>& Get_ProductPatterns() const noexcept
	{
		return m_ProductPatterns;
	}
	// 소유 객체의 m_PlayAllPatternIds에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuRaidPlaybackSession::Begin_FlowPreview(KoukuRaidPlaybackSession.cpp)
	const vector<string>& Get_PlayAllPatternIds() const noexcept
	{
		return m_PlayAllPatternIds;
	}
	// 대표 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Execute
	// 이 객체에 저장된 m_iSourceRevision 값을 반환한다.
	uint32_t Get_SourceRevision() const noexcept
	{
		return m_iSourceRevision;
	}
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuCompletePlayPanel::Render(KoukuCompletePlayPanel.cpp)
	const string& Get_Status() const noexcept
	{
		return m_strStatus;
	}

private:
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render
	void Render_Timeline();
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render
	void Render_Document(string_view gateId);
	optional<BOSS_TIMELINE_SELECTION> m_TimelineRequest;

	// KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Prepare_ServerPlay에서 지역 선언에 쓰는 형식이다.
	struct PLAY_PREPARATION final
	{
		vector<string> TargetPlacementIds, PatternIds, BundleIds;
		bool bPreparingResources = false;
		shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> Draft;
		LostArk::Shared::GameplayDataRevision GameplayRevision;
		uint32_t iSourceRevision = 0u;
		uint64_t iWorldGeneration = 0u;
		uint64_t iDeadlineMilliseconds = 0u;
		uint32_t iGateGeneration = 0u;
		uint32_t iPreviousRequestSequence = 0u;
		size_t iGateIndex = 0u;
		function<bool(string&)> Submit;
	};
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_Draft
	// draft의 iSourceRevision 값을 입력으로 사용한다.
	bool Prepare_ServerPlay(
		string_view gateId,
		vector<string> targets,
		vector<string> patternIds,
		vector<string> bundleIds,
		function<bool(string&)> submit,
		string& status,
		shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft = {});
	optional<PLAY_PREPARATION> m_PlayPreparation;
	function<bool(string_view, string&)> m_CompletePlayAdmission;
	function<bool(const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW&, uint32_t, string&)> m_PatternFlowPreviewAdmission;
	function<void()> m_CompletePlayStop;
	function<bool()> m_CompletePlayActive;
	// MainApp이 갱신한 준비·승인·중지 결과를 값으로 조회한다. UI는 별도 실행 상태를 소유하지 않는다.
	function<string()> m_CompletePlayStatus;

	// 목록 편집 중에만 쓰는 값 사본이다. 저장 시 원래 그룹의 첫·끝 stable entry ID로 되돌린다.
	// KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Read_BattleSections에서 참조하는 자료형이다.
	struct KOUKU_BATTLE_SECTION final
	{
		// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_BattlePatterns
		// 인벤토리 행이 그룹이면 그룹 ID, 아니면 첫 항목의 ID를 선택 키로 사용한다.
		string Id() const
		{
			return Group ? Group->strGroupId : Entries.front().strEntryId;
		}
		optional<Client::KOUKU_SAYDON_COMPOSITION_FLOW_GROUP> Group;
		vector<Client::KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY> Entries;
	};
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_DraftPatternFlow
	// sections의 값을 출력 참조 output로 옮긴다.
	static bool Read_BattleSections(
		const Client::KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, vector<KOUKU_BATTLE_SECTION>& output, string& error);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_DraftPatternFlow
	// candidate의 값을 출력 참조 flow로 옮긴다.
	static bool Write_BattleSections(
		Client::KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow,
		const vector<KOUKU_BATTLE_SECTION>& sections,
		string& error);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_PatternList
	static uint32_t Pattern_DurationMs(const Client::CKoukuSaydonBossTool::PRODUCT_PATTERN& pattern);
	// 준비 도중에도 원래 관문·revision과 서버 응답을 확인한 뒤 한 번만 제출한다.
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Update
	void Update_PlayPreparation();
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Update_PlayPreparation
	void Fail_PlayPreparation(const string& reason);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render
	void Render_Play(const KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT& test);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render
	void Render_PatternList(string_view gateId, const KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT& test);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_Play
	bool Play_Selected(string& outStatus);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_PatternById
	bool Play_LoadedPatternById(string_view patternId, string& status);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_BundleById
	bool Play_LoadedBundleById(string_view bundleId, string& status);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_PatternFlow (loopStartEntryId에 flow.strLoopStartEntryId 전달)
	bool Play_LoadedFlow(
		string_view gateId,
		const vector<KOUKU_SAYDON_PATTERN_FLOW_ENTRY>& entries,
		string& status,
		string_view loopStartEntryId = {});
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Reload
	void Normalize_Selection();
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_Play (반환값을 selectedPattern에 저장)
	const PRODUCT_PATTERN* Find_SelectedPattern() const;
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_Play (반환값을 selectedBundle에 저장)
	const PRODUCT_BUNDLE* Find_SelectedBundle() const;
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Reload
	bool Load_PatternFlows(string& status);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_BattlePatterns
	bool Save_PatternFlows(string& status);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_PatternFlow
	bool Prepare_PatternFlow(string_view gateId, KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, string& status);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_Document
	void Render_PatternFlowEditor(string_view gateId);
	// 같은 Flow draft를 구간별 목록으로 편집하고 값 사본만 MainApp의 preview admission에 전달한다.
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render
	void Render_BattlePatterns(string_view gateId);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_DraftPatternFlow (반환값을 source에 저장)
	KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW* Find_DraftFlow(string_view gateId);
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Prepare_PatternFlow (반환값을 name에 저장)
	string Describe_FlowEntry(
		const KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY& entry, string_view gateId, string& error) const;

private:
	vector<PRODUCT_FOLDER> m_ProductFolders;
	vector<PRODUCT_BUNDLE> m_ProductBundles;
	vector<PRODUCT_PATTERN> m_ProductPatterns;
	vector<string> m_PlayAllPatternIds;
	CKoukuSaydonCompositionDocument m_FlowDocument;
	vector<KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW> m_FlowDraft;
	string m_strSelectedFlowEntryId;
	bool m_bFlowDirty = false;
	bool m_bPublishRequested = false;
	int m_iFlowAddKind = 0;
	// Append popup의 대상 구간 stable ID다. 새 구간은 빈 ID와 종류로 구분한다.
	string m_strBattleAppendSectionId;
	bool m_bBattleAppendNewSection = false;
	bool m_bBattleAppendRepeat = false;
	int m_iBattleAppendKind = 0;
	string m_strSelectedInventoryId;
	int m_iSelectedInventoryKind = 0;
	int m_iSelectedGate = 0;
	string m_strStatus;
	string m_strProductLoadError;
	string m_strFlowLoadError;
	uint32_t m_iSourceRevision = 0u;
	bool m_bOpen = true;
	bool m_bLoadAttempted = false;
	bool m_bReplayGate3OnEncore = true;
	bool m_bHasSavedComposition = false;

};
NS_END
