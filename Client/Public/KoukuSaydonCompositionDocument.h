#pragma once

#include "Client_StdDefines.h"

// 쿠크 패턴·시퀀스의 저작 자료형과 JSON 검증·로드·저장 문서 계약을 선언한다.

#include "KoukuSaydonDataFormat.h"

// 네 프로필의 읽기 전용 Action 참조 문서를 함께 보관하는 값 타입을 제공한다.
#include "KoukuSaydonAnimationActionDocument.h"

// 네 프로필의 액션 참조 문서와 기준 파일 원문을 짝지어 소유한다.

// 문서 ID·리소스 경로·상태 메시지와 원본 JSON 문자열을 소유한다.

// 문자열 검사 입력과 고정 표에서 돌려주는 문자열을 복사 없이 차용한다.

// 가변 길이 정의·배치·결과 목록을 각 문서 값 안에서 소유한다.

NS_BEGIN(Client)

// 네 프로필의 선택적 애니메이션 참조와 읽은 원본 bytes를 함께 보관한다.
// 참조 실패는 해당 프로필만 빈 값으로 남기며 조합 문서의 저장 권한과 분리한다.
// KoukuSaydonCompositionDocument.cpp의 CKoukuSaydonCompositionDocument::Reload_FromPath에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Animation.cpp의 KoukuWorkbenchAnimation::Find_Reference에서 매개변수로 받는다.
struct KOUKU_SAYDON_ACTION_REFERENCE_SET final
{
	// KOUKU_SAYDON_ACTION_REFERENCE_SET의 Documents·SourceBytes 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_ACTION_REFERENCE_SET&) const = default;
	array<KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT, 4u> Documents;
	array<string, 4u> SourceBytes;
};

// 조합 문서의 읽기, 검증과 원자적 저장을 담당한다. Workbench의 미저장 draft는 별도 소유다.
// 애니메이션 참조는 리소스 탐색을 돕는 선택 입력이며 참조 로드 실패가 패턴 목록과 조합 저장을 막지는 않는다.
class CKoukuSaydonCompositionDocument final
{
public:
	// CKoukuSaydonCompositionDocument의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CKoukuArenaDebugPanel::Render_Sight(RaidArenaControls.cpp)에서 이 형식의 소유 객체를 생성한다.
	CKoukuSaydonCompositionDocument() = default;
	explicit CKoukuSaydonCompositionDocument(std::filesystem::path path);

public:
	// 재생부가 배치 경과 시간과 속도를 원본 클립 시각 ms로 바꿀 때 사용한다.
	// 반복이면 구간 안에서 순환하고 아니면 끝에 고정한다. 유효하지 않은 입력은 false이며 출력은 보존한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Sample_SourceBones (sourceStartMs에 animation->iSourceStartMs 전달)
	static bool_t Try_SampleAnimationSourceMs(
		uint32_t sourceStartMs,
		uint32_t sourceEndMs,
		double elapsedMs,
		double playRate,
		double nativeDurationMs,
		bool_t loop,
		double& outSourceMs);
	// 타임라인 편집이 애니메이션 상자의 앞 또는 뒤 경계를 deltaMs만큼 조정한다.
	// 원본 클립 범위와 단계 길이에 맞춰 임시 복사본을 검증한 뒤 적용하며 실패하면 occurrence를 보존한다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Resolve_CompositionBoxChange (deltaMs에 drag.iDeltaMs 전달)
	// staged의 값을 출력 참조 occurrence로 옮긴다.
	static bool_t Trim_AnimationWindow(
		KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence,
		int64_t deltaMs,
		bool_t front,
		uint32_t stageDurationMs,
		uint32_t nativeDurationMs);
	// 기본 패턴 저작 JSON 경로를 프로젝트 Data 루트에서 구한다. 이 함수 자체는 파일을 읽거나 게시하지 않는다.
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh
	// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static std::filesystem::path Resolve_Path();
	// 미리보기와 참조 검사도 편집자가 열어 둔 초안 대신 디스크에 저장된 현재 세대를 읽는다.
	static bool_t Read_Source(const std::filesystem::path& path, string& outText, string& outStatus);
	static std::filesystem::path Source_Target(const std::filesystem::path& path);
	// 월드 도구가 기존 다중 파일 롤백을 사용할 수 있도록 준비된 세대의 포인터만 돌려준다.
	bool_t Stage_LinkedSave(const string& serialized, const string& before, string& after, string& status) const;
	// 별도 시퀀스 저작 문서 경로다. 제품 패턴 publisher의 입력 정본과 구분한다.
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh
	// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static std::filesystem::path Resolve_SequencePath();
	// 저작 문서가 지원하는 고정 프로필 목록에 있는지 검사한다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Is_AppendAdmitted (profileId에 source.strProfileId 전달)
	static bool_t Is_KnownProfile(string_view profileId);
	// UTF-8 자막의 길이와 금지 제어 문자, 태그 구분 문자를 검사한다. 개행은 허용한다.
	// 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape (text에 row.strSubtitleText 전달)
	static bool_t Is_ValidSubtitleText(string_view text);
	// 지원하는 네 관문 ID 중 하나인지 검사한다.
	// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape (gateId에 pattern.strGateId 전달)
	static bool_t Is_KnownGate(string_view gateId);
	// 관문과 actor 조합에 대응하는 보스 placement ID를 고정 표에서 차용한다. 대응 항목이 없으면 빈 view다.
	// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape (gateId에 pattern.strGateId 전달)
	static string_view Resolve_DefaultPlacementId(string_view gateId, string_view actorProfileId);
	// placement ID에 대응하는 archetype ID를 고정 표에서 차용한다. 모르는 ID이면 빈 view다.
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_PatternFlow (placementId에 entry.strBossPlacementId 전달)
	static string_view Resolve_BossArchetypeId(string_view placementId);
	// placement ID에 대응하는 actor 프로필을 고정 표에서 차용한다. 모르는 ID이면 빈 view다.
	// 대표 호출 위치 · EffectCompositionModelPreview.cpp의 Read_ModelProjection (placementId에 pattern.strTargetBossPlacementId 전달)
	static string_view Resolve_ActorProfileForPlacement(string_view placementId);
	// 원본 프로필 07은 actor 05를 공유한다. 모르는 프로필이면 빈 view를 반환한다.
	// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape (sourceProfileId에 pattern.strActorProfileId 전달)
	static string_view Resolve_ActorProfileId(string_view sourceProfileId);
	// Reload와 저장 검증이 호출한다. JSON을 임시 문서로 읽고 구조 검증이 끝난 뒤 outDocument를 교체한다.
	// 실패하면 기존 출력 문서를 보존한다. 격리 가능한 오류 패턴 등의 행은 원본 JSON과 오류를 함께 유지한다.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source (text에 write.after 전달)
	// CKoukuCompositionParser::Parse_Document에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Parse_Text(string_view text, KOUKU_SAYDON_COMPOSITION_DOCUMENT& outDocument, string& outStatus);
	// 각 프로필의 참조 문서를 별도로 읽는다. 실패한 프로필은 빈 값과 상태 메시지로 남긴다.
	// 부분 참조 결과를 outReferences에 교체하고 true를 반환하므로 true가 모든 참조 로드 성공을 뜻하지는 않는다.
	// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 CKoukuSaydonCompositionDocument::Reload_FromPath
	// staged의 값을 출력 참조 outReferences로 옮긴다.
	static bool_t Load_ImmutableActionReferences(KOUKU_SAYDON_ACTION_REFERENCE_SET& outReferences, string& outStatus);
	// 방향 분신의 자식 패턴에서 허용한 접촉 판정, 피해 결과와 짧은 방향 전환만 사용하는지 검사한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonPolicy
	static bool_t Validate_CrossDirectionChildLogic(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& child,
		string& outStatus);
	// Summon 또는 기존 Logic으로 표현한 방향 분신 구간을 공통 실행 구간으로 해석한다.
	// 자식 패턴과 시간 충돌까지 검증하며 실패하면 outWindows를 보존한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	static bool_t Try_ResolveCrossDirectionWindows(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		vector<KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW>& outWindows,
		string& outStatus);
	// 소환 자식이 같은 actor와 관문의 독립적인 패턴인지 검사한다. 중첩 소환과 공유 상태 제어는 제한한다.
	// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape (targetPatternId에 spawn.strPatternId 전달)
	static bool_t Validate_SummonPatternTarget(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& owner,
		string_view targetPatternId,
		string& outStatus);
	// 빙고 보스용 유한 부모와 자식을 검사하고 활성 BINGO_DETONATION trigger가 전체에서 정확히 하나인지 확인한다.
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Prepare_PatternFlow (patternId에 found->strBingoSpecialPatternId 전달)
	static bool_t Validate_BingoSpecialPatternTarget(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, string_view patternId, string& outStatus);
	// 편집 가능한 문서 범위를 검사한다. 현재 구현은 선택적 references를 검사 조건에 사용하지 않는다.
	// 이 성공은 Server 게시와 실제 전투 실행 성공을 대신하지 않는다.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
	static bool_t Validate(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_ACTION_REFERENCE_SET& references,
		string& outStatus);
	// 원본을 변경하지 않고 실행용 문서 복사본을 만든다. 일반 자식 펼치기 분기에서는 occurrence별 Logic 정의와 참조 ID도 확장한다.
	// 파생 ID와 빈 구간을 채우는 idle 단계는 저작 데이터가 아니므로 이 결과를 원본으로 저장하지 않는다.
	// localPreview는 순차 자식의 저작 window를 로컬 표현용으로 펼친다. 기본값은 Server의 자식 예약 계약을 유지한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Helpers.cpp의 KoukuWorkbenchHelpers::Follows_ServerClock
	// staged의 값을 출력 참조 outDocument로 옮긴다.
	static bool_t Try_ExpandPatternDocument(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& source,
		string_view patternId,
		KOUKU_SAYDON_COMPOSITION_DOCUMENT& outDocument,
		string& outStatus,
		bool_t localPreview = false);
	// 패턴의 ANIMATION_BLEND Logic 구간과 연속 포즈 소유자를 연결한다. 모호하거나 겹치는 전환은 거절한다.
	// 성공한 정렬 결과만 outWindows에 교체하므로 실패하면 기존 출력을 보존한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview (outWindows에 member.pattern.AnimationBlendWindows 전달)
	// staged의 값을 출력 참조 outWindows로 옮긴다.
	static bool_t Try_ResolveAnimationBlendWindows(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW>& outWindows,
		string& outStatus);
	// 저작 문서의 JSON 문자열을 만든다. 디스크 저장이나 Server 게시를 하지 않으며 검증은 호출자가 수행한다.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
	// CKoukuCompositionParser::Write_Document에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static string Serialize(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);

	// 저장된 경로가 있으면 그 경로, 없으면 기본 경로로 Reload_FromPath를 호출한다.
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh
	bool_t Reload(string& outStatus);
	// 경로 계약, 읽기, 파싱과 검증이 성공하면 LastGood, 참조, 기준 bytes와 generation을 함께 갱신한다.
	// 실패하면 LastGood과 기존 경로를 보존하되 Fresh를 false로 만들고 오류 상태를 갱신한다.
	// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 CKoukuSaydonCompositionDocument::Reload
	bool_t Reload_FromPath(const std::filesystem::path& path, string& outStatus);
	// candidate는 로드한 revision을 유지해야 한다. 파일 잠금 아래 최신 디스크와 LastGood을 대조한다.
	// stable ID와 필드가 독립적인 변경만 병합하며 실제 충돌은 디스크와 draft를 보존하고 거절한다.
	// 최신 revision을 증가시키고 교체 직전 bytes를 다시 비교한다. 원자적 교체와 재열기가 성공해야 LastGood을 갱신한다.
	// 교체 성공 뒤 재열기에 실패할 수 있으므로 false가 항상 디스크 무변경을 뜻하지는 않는다.
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Save_PatternFlows
	bool_t Save_Atomic(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& candidate, string& outStatus);

	// 성공적으로 읽거나 저장한 문서가 있는지 확인한다. Fresh와 달리 최근 실패 이후에도 true일 수 있다.
	// 대표 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Get_SavedFlow
	bool_t Has_LastGood() const noexcept
	{
		return m_bHasLastGood;
	}
	// 마지막 Reload 또는 Save에서 확인한 상태다. 매 조회마다 디스크 변경을 감시하는 함수는 아니다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_Toolbar
	bool_t Is_Fresh() const noexcept
	{
		return m_bFresh;
	}
	// Reload 또는 저장 후 재열기가 성공할 때 증가하는 메모리 세대다. JSON revision과 구분한다.
	uint64_t Get_Generation() const noexcept
	{
		return m_iGeneration;
	}
	// 아래 const 참조 조회는 문서 객체의 멤버를 차용한다. 이후 Reload나 Save가 해당 내용을 교체할 수 있다.
	const std::filesystem::path& Get_Path() const noexcept
	{
		return m_Path;
	}
	// 소유 객체의 m_LastGood에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool_V2::Ensure_KoukuComposition(Effect_Tool_V2.cpp)
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Get_LastGood() const
	{
		return m_LastGood;
	}
	// 소유 객체의 m_References에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuSaydonActionWorkbench::Reload(KoukuSaydonActionWorkbench_Document.cpp)
	const KOUKU_SAYDON_ACTION_REFERENCE_SET& Get_References() const
	{
		return m_References;
	}
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_Status() const noexcept
	{
		return m_strStatus;
	}

private:
	// 문서 객체가 마지막 정상 문서, 선택적 참조와 디스크 비교용 bytes를 소유한다.
	// Workbench draft와 분리하여 검증 실패와 동시 저장 충돌에서 마지막 정상 문서를 보존한다.
	std::filesystem::path m_Path;
	KOUKU_SAYDON_COMPOSITION_DOCUMENT m_LastGood;
	KOUKU_SAYDON_ACTION_REFERENCE_SET m_References;
	string m_strBaselineSourceBytes;
	string m_strStatus;
	uint64_t m_iGeneration = 0u;
	bool_t m_bHasLastGood = false;
	bool_t m_bFresh = false;
	bool_t m_bSplitSource = false;

};
NS_END
