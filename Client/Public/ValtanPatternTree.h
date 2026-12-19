#pragma once

#include "Client_StdDefines.h"
#include "DataJsonFwd.h"

// 발탄 gameplay·표현 문서를 결합한 편집 뷰와 원본 읽기·검증·패턴 경로 조회 인터페이스를 선언한다.

#include "ValtanDataFormat.h"

NS_BEGIN(Client)

// 발탄 패널의 저장 분류값을 표시용 이름으로 바꾼다. 나머지 문자열은 호출자가 유지하는 원본을 차용한다.
inline const char* Get_ValtanPatternModeLabel(const string& mode) noexcept
{
	// 판단 1. 저장된 AUDITION_ONLY와 MANUAL_SERVER_AUDITION은 화면에서 각각 테스트 전용과
	// 수동 서버 테스트로 표시한다. 새 모드가 들어와도 원래 이름은 확인할 수 있다.
	if (mode == "AUDITION_ONLY")
	{
		return "TEST_ONLY";
	}
	if (mode == "MANUAL_SERVER_AUDITION")
	{
		return "MANUAL_SERVER_TEST";
	}
	return mode.c_str();
}

// PatternTree와 EncounterPatternReference의 선택적 attackContacts를 Shared 값으로 읽는다.
// 누락은 목록을 비우고 성공하며 잘못된 명시 값은 기존 contacts를 보존한다.
// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (contacts에 Stage.AttackContacts 전달)
// hits의 값을 출력 참조 contacts로 옮긴다.
bool Parse_ValtanStageAttackContacts(
	const DATA_JSON_VALUE* value, vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>& contacts);
// BalanceTool이 contact 배열을 저장할 때 사용하는 JSON 문자열 생성이다.
// 입력 값의 의미 검증이나 디스크 저장은 수행하지 않으므로 호출자가 검증된 목록을 전달해야 한다.
// 호출 위치 · BalanceTool.cpp의 CBalanceTool::BuildValtanDraftPatch (contacts에 stage.AttackContacts 전달)
string Serialize_ValtanStageAttackContacts(const vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>& contacts);

// 검증된 저작 패턴을 공통 도구의 재생 목록으로 분류한다. legacy Product 전용 행은 제외한다.
// 내용이 없는 수동 저작 행은 목록에서 제외될 수 있으며 각 vector의 크기는 고정 제한이 아니다.
// ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph에서 지역 선언에 쓰고, ValtanPatternTree.cpp의 CValtanPatternTree::Build_PlayablePatternInventory에서 매개변수로 받는다.
struct VALTAN_TOOL_TEST_INVENTORY final
{
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	// 핵심·애니메이터·파생 패턴 ID 목록의 크기를 더해 전체 패턴 수를 구한다.
	size_t Get_PatternCount() const
	{
		return CorePatternIds.size() + AnimatorPatternIds.size() + DerivedPatternIds.size();
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_LiveSummary
	bool_t Contains(const string& strPatternId) const;
	vector<string> CorePatternIds;
	vector<string> AnimatorPatternIds;
	vector<string> DerivedPatternIds;
};

// 공용 읽기 진입과 엄격한 결합의 실패 이유다. 진단 문장과 별개로 재시도 정책을 선택한다.
// STALE_PROJECTION은 writer의 재투영이 필요하며 reader가 자동으로 Product를 수정하지 않는다.
enum class VALTAN_CANONICAL_READ_FAILURE_KIND : uint8_t
{
	NONE,
	WRITER_BUSY,
	WRITER_RECOVERY_REQUIRED,
	ADMISSION_IO,
	ADMISSION_STATE_INVALID,
	GENERATION_CHANGED,
	SOURCE_INVALID,
	PRODUCT_INVALID,
	STALE_PROJECTION,
	END
};

// BalanceTool.cpp의 CBalanceTool::Reload에서 지역 선언에 쓰고, ValtanPatternTree.cpp의 CValtanPatternTree::Load에서 매개변수로 받는다.
struct VALTAN_CANONICAL_READ_DIAGNOSTIC final
{
	// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_WhileAdmitted
	// 정본 읽기 실패 종류를 NONE으로 되돌리고 진단 문구와 거부됐던 패턴·단계 ID를 비운다.
	void Clear()
	{
		eFailure = VALTAN_CANONICAL_READ_FAILURE_KIND::NONE;
		strStatus.clear();
		strRejectedPatternId.clear();
		strRejectedStageId.clear();
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	// 작성 중이거나 읽기 도중 세대가 바뀐 경우 등 자동 재시도가 허용되는 정본 읽기 실패인지 검사한다.
	bool_t Is_AutomaticRetryable() const
	{
		return VALTAN_CANONICAL_READ_FAILURE_KIND::WRITER_BUSY == eFailure ||
			   VALTAN_CANONICAL_READ_FAILURE_KIND::GENERATION_CHANGED == eFailure;
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	// 읽기 실패가 오래된 제품 투영에서 발생해 최신 게시 자료를 준비해야 하는지 판정한다.
	bool_t Requires_ProductProjection() const
	{
		return VALTAN_CANONICAL_READ_FAILURE_KIND::STALE_PROJECTION == eFailure;
	}
	static constexpr string_view PRODUCT_PROJECTION_COMMAND =
		"powershell -ExecutionPolicy Bypass -File "
		"Tools/ValtanPipeline/Project-ValtanPatternMaster.ps1 -Mode PublishV2";

	VALTAN_CANONICAL_READ_FAILURE_KIND eFailure = VALTAN_CANONICAL_READ_FAILURE_KIND::NONE;
	string strStatus;
	// 실패를 특정 stable 소유자에 귀속할 수 있을 때 채우는 진단 ID다.
	// 이 필드 자체가 해당 패턴의 편집 또는 재생을 허용하지는 않는다.
	string strRejectedPatternId;
	string strRejectedStageId;
};

// Create/Project writer와 같은 create-pattern.lock의 byte 0을 공유 모드로 보유한다.
// 첫 파일 읽기부터 최종 검증까지 유지하면 이 잠금 계약을 지키는 writer와 읽기가 섞이지 않는다.
// active-generation journal이 남으면 writer의 복구를 기다리며 reader가 복구하지 않는다.
// Win32 잠금 구현은 CPP에 숨기고 이 객체의 소멸자가 해제한다.
class CValtanCanonicalProductReadAdmission final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CValtanCanonicalProductReadAdmission& operator=(const CValtanCanonicalProductReadAdmission&) = delete;
	// CValtanCanonicalProductReadAdmission의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CBalanceTool::TryLaunch_ValtanSaveReloadManifest(BalanceTool.cpp), CValtanPresentationGenerationReadAdmission::Acquire_PackagedBaselineFromRoot(Loading_BossValtanGeneration.cpp)에서 이 형식의 소유 객체를 생성한다.
	CValtanCanonicalProductReadAdmission() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CValtanCanonicalProductReadAdmission(const CValtanCanonicalProductReadAdmission&) = delete;
	~CValtanCanonicalProductReadAdmission();

	// 읽기 잠금과 journal 검사에 성공하면 불투명 상태의 소유권을 이 객체로 넘긴다.
	// 이미 획득한 객체의 재획득은 실패하며 기존 잠금을 보존한다. 파일 잠금 대기는 즉시 실패 방식이다.
	// 호출 위치 · ValtanCanonicalGraphContractTests.cpp의 VerifyCanonicalProductReadAdmissionExcludesWriter
	bool_t Acquire(string& strOutStatus);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
	bool_t Acquire(VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic);
	// WRITER_BUSY와 GENERATION_CHANGED를 자동 재시도 가능한 이유로 분류한다.
	// 복구 journal이나 원본 재투영 실패를 이 함수가 직접 복구하지는 않는다.
	static bool_t Is_TransientFailure(VALTAN_CANONICAL_READ_FAILURE_KIND eFailure);
	// 호출자가 임시 결합 결과를 반영하기 전에 journal 부재를 다시 확인한다.
	// 이 함수는 호출자의 캐시를 변경하지 않으며 이전 결과 보존은 호출자의 stage/commit 경계가 책임진다.
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	bool_t Validate_StillCurrent(string& strOutStatus) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
	bool_t Validate_StillCurrent(VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
	// 유효한 내부 읽기 상태를 보유해 세대 승인이 확보되어 있는지 확인한다.
	bool_t Is_Acquired() const
	{
		return nullptr != m_pState;
	}

private:
	// 이 객체가 단독 소유하는 CPP 내부 상태다. 소멸 시 delete와 함께 파일 잠금 및 handle을 해제한다.
	// 별도 thread 동기화는 제공하지 않으므로 동일 객체의 Acquire와 소멸을 동시에 호출하지 않는다.
	void* m_pState = nullptr;

};

// Valtan의 물리 저작 원본과 Encounter, animation binding 및 Effect cue를 결합하는 도구용 경계다.
// Load 계열은 임시 뷰를 검증한 뒤 출력에 반영한다. 저작 JSON이나 Product를 게시하지 않는다.
// BalanceTool, ValtanActionWorkbench, ValtanBossTool과 Effect/Animation 도구가 소비한다.
class CValtanPatternTree final
{
public:
	// 탐색기 갱신 때 원본 clip 메타데이터를 읽는다. 실패하면 기존 OutIndex를 유지한다.
	// 순수 matcher는 action 또는 cue 연결과 정확한 clip 이름 일치를 함께 요구한다.
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_OpenValtanStandaloneEffect
	// Staged의 값을 출력 참조 OutIndex로 옮긴다.
	static bool_t Load_FullRestoreSourceClips(
		const std::filesystem::path& Path,
		VALTAN_FULL_RESTORE_CLIP_INDEX& OutIndex,
		string& strOutStatus,
		bool_t bUseAuthoredPreview = false);
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Render_ValtanPatternNode
	static bool_t Matches_FullRestoreSource(
		const VALTAN_PATTERN_VIEW& Pattern,
		const string& strEffectAssetId,
		const VALTAN_FULL_RESTORE_CLIP_INDEX& Index);

	// Effect 선택기와 제목에서 사용하는 표시 이름만 구성한다.
	// stable ID, 저장 문서 이름과 재생 소유권은 변경하지 않는다.
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_SemanticValtanEffects
	static void Build_EffectResourceDisplayLabels(
		VALTAN_PATTERN_TREE_VIEW& View,
		const unordered_map<string, string>& SavedNames,
		const VALTAN_FULL_RESTORE_CLIP_INDEX& SourceClips);
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 EffectToolDetail::FriendlyDocumentLabel (strSavedName에 Document.strDisplayName 전달)
	static string Describe_EffectResource(
		const VALTAN_PATTERN_TREE_VIEW& View,
		const string& strEffectAssetId,
		const string& strSavedName,
		const VALTAN_FULL_RESTORE_CLIP_INDEX& Index);

	// Product와의 값 일치를 요구하지 않는 원본 목록 로드다. split schema와 identity를 검증한다.
	// 실제 리소스와 재생 준비 검증은 Preview/Publish의 책임이며 실패하면 기존 OutView를 유지한다.
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
	// Staged의 값을 출력 참조 OutView로 옮긴다.
	static bool_t Load_Authoring_WhileAdmitted(
		const CValtanCanonicalProductReadAdmission& Admission, VALTAN_PATTERN_TREE_VIEW& OutView, string& strOutStatus);

	// 단독 읽기용 진입점이다. 자체 admission을 잡고 엄격하게 결합한 뒤 성공한 출력만 교체한다.
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Reload_ValtanPatternMaster
	static bool_t Load(VALTAN_PATTERN_TREE_VIEW& OutView, string& strOutStatus);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Reload_ValtanTree
	static bool_t Load(VALTAN_PATTERN_TREE_VIEW& OutView, VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic);
	// 여러 문서를 묶어 읽는 호출자가 이미 가진 admission을 사용한다.
	// 동일 byte 잠금을 중복 획득하지 않고 결합 전후의 journal 상태를 확인한다.
	static bool_t Load_WhileAdmitted(
		const CValtanCanonicalProductReadAdmission& Admission, VALTAN_PATTERN_TREE_VIEW& OutView, string& strOutStatus);
	// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load
	// StagedView의 값을 출력 참조 OutView로 옮긴다.
	static bool_t Load_WhileAdmitted(
		const CValtanCanonicalProductReadAdmission& Admission,
		VALTAN_PATTERN_TREE_VIEW& OutView,
		VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic);
	// 저작 경로에는 절대 경로를 전달할 수 있다. actor와 전투 오브젝트 연결은 현재 Product에서 읽는다.
	// 정책에 따라 원본 값까지 일치시킬지 저장한 원본 snapshot을 덮어쓸지 결정한다.
	// 보충: 복원 정책의 덮어쓰기 대상은 현재 Product로 만든 임시 메모리 뷰다.
	// 읽은 원본 gameplay 값을 그 뷰에 반영하며 snapshot 파일이나 Product 파일을 저장하지 않는다.
	// 이 overload는 admission을 자체 획득하지 않으므로 필요한 잠금은 호출자가 보유해야 한다.
	// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_WhileAdmitted
	// Staged의 값을 출력 참조 OutView로 옮긴다.
	static bool_t Load_FromAuthoringPaths(
		const std::filesystem::path& GameplayPath,
		const std::filesystem::path& PresentationPath,
		VALTAN_PATTERN_TREE_VIEW& OutView,
		string& strOutStatus,
		VALTAN_PATTERN_TREE_LOAD_POLICY ePolicy,
		VALTAN_CANONICAL_READ_DIAGNOSTIC* pOutDiagnostic = nullptr);
	// Boss Tool, All Effects와 Next가 공유하는 재생 identity 목록을 만든다.
	// stage와 수동 시험 메타데이터의 양쪽 소유 관계를 확인하며 실패하면 기존 목록을 유지한다.
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	// Staged의 값을 출력 참조 OutInventory로 옮긴다.
	static bool_t Build_PlayablePatternInventory(
		const VALTAN_PATTERN_TREE_VIEW& View, VALTAN_TOOL_TEST_INVENTORY& OutInventory, string& strOutError);
	// 같은 재생 목록을 원본 sequence index와 stable ID 순으로 정렬한다. 실패하면 기존 출력을 유지한다.
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	// StagedIds의 값을 출력 참조 OutPatternIds로 옮긴다.
	static bool_t Build_NextPatternInventory(
		const VALTAN_PATTERN_TREE_VIEW& View, vector<string>& OutPatternIds, string& strOutError);
	// All Effects와 Boss Tool에서 공용으로 표시할 identity 및 clip 시간 설명이다.
	// 표시 이름의 원본 소유권을 바꾸거나 이 문자열로 런타임 명령을 만들지 않는다.
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSlotList
	static string Build_PatternIdentitySummary(const VALTAN_PATTERN_VIEW& Pattern);
	// effect.valtan.<pattern-slug>.<stage-slug> 형태의 fallback ID를 만든다.
	// Tools/EffectPipeline/build_valtan_stage_effects.py와 같은 이름 규칙을 따른다.
	// 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths (strPatternActionId에 Pattern.strActionId 전달)
	static string Build_StageEffectAssetId(const string& strPatternActionId, const VALTAN_STAGE_VIEW& Stage);
	// action ID를 따라 선택한 미리보기 분기 경로를 만든다. 분기가 없는 stage만 다음 순번으로 이어진다.
	// 반환 포인터는 Pattern.Stages를 차용하므로 원본 vector 변경이나 파괴 뒤에는 사용할 수 없다.
	// 검증 실패 시 기존 OutStages를 유지하며 다른 패턴으로의 분기에서는 현재 경로를 끝낸다.
	// 대표 호출 위치 · ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Build_Timeline (ePath에 VALTAN_PATTERN_PREVIEW_PATH::NORMAL 전달)
	static bool_t Build_PreviewStagePath(
		const VALTAN_PATTERN_VIEW& Pattern,
		VALTAN_PATTERN_PREVIEW_PATH ePath,
		vector<const VALTAN_STAGE_VIEW*>& OutStages,
		string& strOutStatus);
};

NS_END
